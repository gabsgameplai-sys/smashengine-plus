// melee_hair.c — see melee_hair.h.
#include "melee_hair.h"

#include "melee_game.h"
#include "melee_hit.h"
#include "sm_assets.h"
#include "sm_be.h"
#include "sm_sim.h"

#include <stdlib.h>
#include <string.h>

#define FIRST_OFF 0xFFFF           // the motion has the chain animation-driven
#define BONE_DYN MELEE_BONE_DYN

// Fighter.x594 bits (big-endian bitfield order), as melee_dyn.c's
#define ANIM_DYN_OFF (1u << 28)    // x594_b3: the animation drives the chains
#define ANIM_DYN_TREES (1u << 27)  // x594_b4: per-chain first links (ftData.x2C->x10)

struct MeleeHairDesc {
    u8 nsets, ncoll, nlinks;
    MeleeDynSetDesc set[MELEE_HAIR_SETS];
    MeleeDynLinkDesc link[MELEE_HAIR_LINKS];
    MeleeDynCollDesc coll[MELEE_DYN_COLLIDERS];
    bool has_trees;
    s32 nactions;
    u16 *first;                    // [nactions][nsets]: the first simulated link of chain i in action a, or FIRST_OFF
};

struct MeleeHair {
    bool init;
    u32 tick;
    s32 chr;
    Vec3 root;                     // the root joint's position as of the last tick (a jump restarts the chains)
    u16 nj;
    u16 first[MELEE_HAIR_SETS];    // per chain: the first simulated link, FIRST_OFF = animation-driven
    bool affected[SM_MAX_BONES];   // chain joints and everything below them
    MeleeDynLink link[MELEE_HAIR_LINKS];
    Vec3 seen[MELEE_HAIR_LINKS];   // each link's joint position as of the last tick (a chain switching on restarts there)
    f32 rot[SM_MAX_BONES][3];      // the chains' joint rotations, kept between ticks
    bool has_prev;
    BonePose cur[SM_MAX_BONES], prev[SM_MAX_BONES];
};

// --- data ---------------------------------------------------------------------------------------

static bool in_arena(const DataArena *a, DataAddr v, u32 n) { return v >= a->base && v - a->base <= a->used && a->used - (v - a->base) >= n; }
static u32 rd32(const DataArena *a, DataAddr v) { return in_arena(a, v, 4) ? be_u32(data_ptr(a, v)) : 0; }

MeleeHairDesc *melee_hair_desc_load(const DataArena *a, DataAddr fd, s32 nactions)
{
    u32 x2c = rd32(a, fd + 0x2C);
    if (!x2c || !in_arena(a, x2c, 0x14)) return NULL;
    MeleeHairDesc *d = calloc(1, sizeof *d);
    MeleeDynParse o = { .set = d->set, .link = d->link, .coll = d->coll, .max_links = MELEE_HAIR_LINKS };
    melee_dyn_parse(a, x2c, &o);
    d->nsets = o.nsets;
    d->nlinks = o.nlinks;
    d->ncoll = o.ncoll;
    d->has_trees = o.has_trees;
    // What the sim leaves to us: chains over its budget, or motions with per-chain first links
    if (!d->nsets || (!d->has_trees && o.raw_links <= MELEE_DYN_LINKS)) {
        free(d);
        return NULL;
    }
    d->nactions = nactions;
    d->first = malloc(sizeof *d->first * (size_t)(nactions > 0 ? nactions : 1) * d->nsets);
    DataAddr x28 = rd32(a, fd + 0x10);   // ftData.x10: per action [blend frames, slot of the first-link table] (Fighter.x28)
    for (s32 i = 0; i < nactions; i++)
        for (u32 k = 0; k < d->nsets; k++) {
            u16 v = FIRST_OFF;
            if (o.x10 && x28 && in_arena(a, x28 + 2u * (u32)i + 1, 1)) {
                u32 slot = *data_ptr(a, x28 + 2u * (u32)i + 1);
                u32 tree = rd32(a, o.x10 + 4 * slot);   // ref: ftCo_8009E7B4: x10[slot][chain] is an index, not a pointer
                if (tree && in_arena(a, tree, 4 * d->nsets)) {
                    u32 f = rd32(a, tree + 4 * k);
                    if (f < d->set[k].count) v = (u16)f;
                }
            }
            d->first[(size_t)i * d->nsets + k] = v;
        }
    return d;
}

void melee_hair_desc_free(MeleeHairDesc *d)
{
    if (!d) return;
    free(d->first);
    free(d);
}

MeleeHair *melee_hair_new(void) { return calloc(1, sizeof(MeleeHair)); }
void melee_hair_free(MeleeHair *h) { free(h); }

// --- the step -----------------------------------------------------------------------------------

static Vec3 mpos(const MeleeMtx *m) { return v3(m->m[0][3], m->m[1][3], m->m[2][3]); }

// ref: ftdynamics.c:ftCo_8009E7B4: which chains run, from which link, in the fighter's motion (what the
// motion's flags say; a motion with the first-link flag and no table has every chain animation-driven)
static void motion_firsts(const MeleeHairDesc *d, const MeleeExt *x, u16 *first)
{
    for (u32 i = 0; i < d->nsets; i++) {
        u16 f = FIRST_OFF;
        if (x->anim_flags & ANIM_DYN_TREES) {
            if (x->anim_id >= 0 && x->anim_id < d->nactions) f = d->first[(size_t)x->anim_id * d->nsets + i];
        } else if (!(x->anim_flags & ANIM_DYN_OFF)) {
            f = 0;
        }
        first[i] = f;
    }
}

static void restart(MeleeHair *h, const MeleeHairDesc *d, const World *w, const Entity *e)
{
    const MeleeChar *c = melee_char(w, e);
    const Skeleton *sk = &c->skel;
    h->nj = sk->njoints < SM_MAX_BONES ? (u16)sk->njoints : (u16)SM_MAX_BONES;
    memset(h->affected, 0, sizeof h->affected);
    for (u32 i = 0; i < d->nsets; i++)
        for (u32 k = 0; k < d->set[i].count; k++) {
            u16 j = (u16)(d->set[i].joint + (s16)k);
            if (j < h->nj) h->affected[j] = true;
        }
    for (u16 j = 1; j < h->nj; j++)
        if (sk->parent[j] >= 0 && h->affected[sk->parent[j]]) h->affected[j] = true;   // a parent precedes its children
    const BonePose *pose = e->pose.bone;
    MeleeMtx m[SM_MAX_BONES];
    mskel_world_all(sk, pose, m);
    memset(h->link, 0, sizeof h->link);
    for (u32 i = 0; i < d->nsets; i++) {
        const MeleeDynSetDesc *s = &d->set[i];
        melee_dyn_set_init(pose, m, s, &h->link[s->link0]);
        for (u32 k = 0; k < s->count; k++) {
            u16 j = (u16)(s->joint + (s16)k);
            h->seen[s->link0 + k] = h->link[s->link0 + k].pos;
            for (int q = 0; q < 3; q++) h->rot[j][q] = pose[j].r[q];
        }
    }
    motion_firsts(d, melee_cext(e), h->first);
    memcpy(h->cur, pose, sizeof(BonePose) * h->nj);
    for (u32 i = 0; i < d->nsets; i++)   // the pose of the first frame: the chains at rest in their motion
        if (h->first[i] != FIRST_OFF)
            for (u32 k = h->first[i]; k < d->set[i].count; k++) {
                u16 j = (u16)(d->set[i].joint + (s16)k);
                h->cur[j].t = sk->rest_translate[j];
                h->cur[j].s = sk->rest_scale[j];
            }
    memcpy(h->prev, h->cur, sizeof h->cur);
    h->has_prev = false;
    h->root = mpos(&m[0]);
}

static void step(MeleeHair *h, const MeleeHairDesc *d, const World *w, const Entity *e)
{
    const MeleeChar *c = melee_char(w, e);
    const Skeleton *sk = &c->skel;
    const MeleeExt *x = melee_cext(e);
    BonePose *sc = h->cur;                     // becomes this tick's pose; the last one moves to prev
    memcpy(h->prev, h->cur, sizeof h->cur);
    h->has_prev = true;
    memcpy(sc, e->pose.bone, sizeof(BonePose) * h->nj);
    u16 first[MELEE_HAIR_SETS];
    motion_firsts(d, x, first);
    // chains switching on or changing their first link (ref: ftCo_8009CB40: the joints that start
    // simulating restart where their matrices put them, with no angular velocity, at rest translate and scale)
    for (u32 i = 0; i < d->nsets; i++) {
        const MeleeDynSetDesc *s = &d->set[i];
        for (u32 k = 0; k < s->count; k++) {
            u16 j = (u16)(s->joint + (s16)k);
            bool was = h->first[i] != FIRST_OFF && k >= h->first[i];
            bool now = first[i] != FIRST_OFF && k >= first[i];
            if (now && !was) {
                MeleeDynLink *l = &h->link[s->link0 + k];
                l->pos = h->seen[s->link0 + k];
                l->angvel = 0.0F;
                for (int q = 0; q < 3; q++) h->rot[j][q] = e->pose.bone[j].r[q];
            }
            if (now) {
                sc[j].t = sk->rest_translate[j];
                sc[j].s = sk->rest_scale[j];
                for (int q = 0; q < 3; q++) sc[j].r[q] = h->rot[j][q];
                sc[j].flags = (sc[j].flags | BONE_DYN) & ~(u32)SM_BONE_QUAT;
            } else {
                sc[j].flags &= ~(u32)BONE_DYN;
            }
        }
        h->first[i] = first[i];
    }
    if (!x->h.in_hitlag) {
        bool ground = e->situation == SM_GROUND;
        MeleeDynCollider coll[MELEE_DYN_COLLIDERS];
        for (u32 i = 0; i < d->ncoll; i++) {
            MeleeMtx m;
            mskel_world_mtx(sk, sc, (u16)d->coll[i].joint, &m);
            coll[i].pos = mskel_mtx_point(&m, d->coll[i].off);
            coll[i].radius = d->coll[i].radius;
        }
        s32 kind = c->base.kind;
        bool winds = melee_dyn_any_wind(w);
        for (u32 i = 0; i < d->nsets; i++) {
            u32 fa = kind == 9 ? (i + 1 < d->nsets ? 3u : 0u) : kind == 16 ? 8u : 0u;   // ref: melee_dyn_step
            if (first[i] == FIRST_OFF) continue;
            melee_dyn_chain(w, NULL, sk, sc, &d->set[i], &d->link[d->set[i].link0], &h->link[d->set[i].link0], first[i], coll,
                            d->ncoll, ground, fa, winds);
        }
    }
    MeleeMtx m[SM_MAX_BONES];
    mskel_world_all(sk, sc, m);
    for (u32 i = 0; i < d->nsets; i++)
        for (u32 k = 0; k < d->set[i].count; k++) {
            u16 j = (u16)(d->set[i].joint + (s16)k);
            h->seen[d->set[i].link0 + k] = mpos(&m[j]);
            if (first[i] != FIRST_OFF && k >= first[i])
                for (int q = 0; q < 3; q++) h->rot[j][q] = sc[j].r[q];
        }
    h->root = mpos(&m[0]);
}

bool melee_hair_update(MeleeHair *h, const MeleeHairDesc *d, const World *w, const Entity *e)
{
    const MeleeChar *c = melee_char(w, e);
    if (!d || !h || c->skel.njoints < 2) return false;
    s32 id = (s32)e->fighter.chr;
    MeleeMtx r0;
    mskel_world_mtx(&c->skel, e->pose.bone, 0, &r0);
    Vec3 rp = mpos(&r0);
    f32 dx = rp.x - h->root.x, dy = rp.y - h->root.y;
    if (!h->init || h->chr != id) {
        h->init = true;
        h->chr = id;
        restart(h, d, w, e);
        h->tick = w->tick;
        return true;
    }
    if (w->tick == h->tick) return true;
    if (w->tick < h->tick || w->tick > h->tick + 8 || dx * dx + dy * dy > 40.0F * 40.0F) {   // a rollback, a long skip, a respawn: start again
        restart(h, d, w, e);
    } else {
        for (u32 k = h->tick; k < w->tick; k++) step(h, d, w, e);   // (a few skipped frames step on the pose we have)
    }
    h->tick = w->tick;
    return true;
}

void melee_hair_apply(const MeleeHair *h, const Skeleton *sk, MeleeMtx *cur, MeleeMtx *old)
{
    MeleeMtx m[SM_MAX_BONES];
    if (cur) {
        mskel_world_all(sk, h->cur, m);
        for (u16 j = 0; j < h->nj; j++)
            if (h->affected[j]) cur[j] = m[j];
    }
    if (old) {
        mskel_world_all(sk, h->prev, m);
        for (u16 j = 0; j < h->nj; j++)
            if (h->affected[j]) old[j] = m[j];
    }
}

// --- a still pose's chains (the select screen, the baked portraits) -------------------------------

MeleeHairDesc *melee_hair_desc_load_pose(const DataArena *a, DataAddr fd)
{
    u32 x2c = rd32(a, fd + 0x2C);
    if (!x2c || !in_arena(a, x2c, 0x14)) return NULL;
    MeleeHairDesc *d = calloc(1, sizeof *d);
    MeleeDynParse o = { .set = d->set, .link = d->link, .coll = d->coll, .max_links = MELEE_HAIR_LINKS };
    melee_dyn_parse(a, x2c, &o);
    d->nsets = o.nsets, d->nlinks = o.nlinks, d->ncoll = o.ncoll, d->has_trees = o.has_trees;
    if (!d->nsets) {
        free(d);
        return NULL;
    }
    return d;
}

void melee_hair_settle(const MeleeHairDesc *d, const Skeleton *sk, BonePose *pose, u32 steps)
{
    if (!d || !sk || sk->njoints < 2) return;
    const u16 nj = sk->njoints < SM_MAX_BONES ? (u16)sk->njoints : (u16)SM_MAX_BONES;
    MeleeMtx m[SM_MAX_BONES];
    mskel_world_all(sk, pose, m);
    MeleeDynLink lk[MELEE_HAIR_LINKS];
    memset(lk, 0, sizeof lk);
    for (u32 i = 0; i < d->nsets; i++) {
        const MeleeDynSetDesc *s = &d->set[i];
        if (s->joint < 0 || (u32)s->joint + s->count > nj) return;
        melee_dyn_set_init(pose, m, s, &lk[s->link0]);
        // as a chain switching on (ref: ftCo_8009CB40): its joints at rest translate and scale, from where the animation left them
        for (u32 k = 0; k < s->count; k++) {
            const u16 j = (u16)(s->joint + (s16)k);
            pose[j].t = sk->rest_translate[j];
            pose[j].s = sk->rest_scale[j];
            pose[j].flags = (pose[j].flags | BONE_DYN) & ~(u32)SM_BONE_QUAT;
        }
    }
    for (u32 t = 0; t < steps; t++) {
        MeleeDynCollider coll[MELEE_DYN_COLLIDERS];
        for (u32 i = 0; i < d->ncoll; i++) {
            MeleeMtx cm;
            mskel_world_mtx(sk, pose, (u16)d->coll[i].joint, &cm);
            coll[i].pos = mskel_mtx_point(&cm, d->coll[i].off);
            coll[i].radius = d->coll[i].radius;
        }
        for (u32 i = 0; i < d->nsets; i++)
            melee_dyn_chain(NULL, NULL, sk, pose, &d->set[i], &d->link[d->set[i].link0], &lk[d->set[i].link0], 0, coll, d->ncoll, false, 0, false);
    }
}
