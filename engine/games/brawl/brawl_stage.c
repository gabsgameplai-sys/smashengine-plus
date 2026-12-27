// brawl_stage.c — see brawl_stage.h.
#include "brawl_stage.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "brawl_anim.h"
#include "brawl_arc.h"
#include "brawl_brres.h"
#include "brawl_math.h"
#include "brawl_skel.h"
#include "sm_be.h"
#include "sm_cache.h"

enum { T_FLOOR = 1, T_CEIL = 2, T_RWALL = 4, T_LWALL = 8, T_CHARACTERS = 0x10 };
enum { M_DROP = 0x01, M_ROTATING = 0x04, M_SUPERSOFT = 0x08, M_LEDGE_L = 0x20, M_LEDGE_R = 0x40, M_NO_WJ = 0x80 };

static bool is_collision(const u8 *d, u32 n)
{
    if (n < 0x28) return false;
    s32 np = be_s16(d), npl = be_s16(d + 2), nob = be_s16(d + 4);
    u32 po = be_u32(d + 8), plo = be_u32(d + 12), oo = be_u32(d + 16);
    return np >= 0 && npl >= 0 && nob >= 0 && po == 0x28 && plo == po + 8u * (u32)np && oo == plo + 16u * (u32)npl &&
           oo + 0x6Cu * (u32)nob <= n;
}

// Kind from direction: a segment's outward normal is its direction rotated +90 degrees (Brawl stores
// floors left to right, right walls top to bottom: the solid side is to the segment's right).
static int kind_from_geometry(Vec2 a, Vec2 b)
{
    f32 dx = b.x - a.x, dy = b.y - a.y;
    f32 nx = -dy, ny = dx;   // (dx, dy) rotated by +90 degrees: left-to-right floors get +y
    f32 ax = nx < 0 ? -nx : nx, ay = ny < 0 ? -ny : ny;
    if (ay >= ax) return ny > 0 ? SM_LINE_FLOOR : SM_LINE_CEIL;
    return nx > 0 ? SM_LINE_RWALL : SM_LINE_LWALL;
}

// What the files don't say, per stage (the name as on the disc, matched as a prefix): read off the Dolphin
// probe. The frame Smashville's platform animation is at on world tick 0 (tests/brawl/stage_village: the
// probe's ground movement energy is the CHR0's displacement at frame (tick + 303) mod 1199, over two
// loops, with any seed; claim brawl.stage.village-platform). WarioWare's collision set 3 (bound to the
// "nodeIndex" model: a floor from -230 to 230 at the main floor's height) is off in normal play: the
// probe's Fox runs off the main floor's right edge and falls through where it would be (claim
// brawl.stage.madein-collision); the microgames that switch it on aren't simulated.
static const struct { const char *stage; u32 phase; } kMotionPhase[] = { { "VILLAGE", 303 } };
static const struct { const char *stage; s16 index; } kSkipCollision[] = { { "MADEIN", 3 } };

static bool stage_is(const char *name, const char *prefix) { return !strncmp(name, prefix, strlen(prefix)); }

void brawl_stage_path(const char *name, char *out, size_t n)
{
    const size_t k = strlen(BRAWL_STAGE_ADV_PREFIX);
    if (!strncmp(name, BRAWL_STAGE_ADV_PREFIX, k)) snprintf(out, n, "stage/adventure/%s.pac", name + k);
    else snprintf(out, n, "stage/melee/STG%s.PAC", name);
}

u32 brawl_stage_clock0(const char *name)
{
    for (size_t q = 0; name && q < SM_ARRAY_COUNT(kMotionPhase); q++)
        if (stage_is(name, kMotionPhase[q].stage)) return kMotionPhase[q].phase;
    return 0;
}

typedef struct Grow { Stage *st; s32 capv, capl, capo, capp; const char *name; BrawlStageMotions *mo; } Grow;

// The stage's models (every BRRES in its ARCs), for placing bone-bound collision objects.
#define MAX_STAGE_BRRES 64
typedef struct Models { u8 *buf[MAX_STAGE_BRRES]; u32 size[MAX_STAGE_BRRES]; s32 n; } Models;

// A collision object bound to a model's bone keeps its points in that bone's space: the rest-pose
// world matrix of the bone (the T*Rz*Ry*Rx*S chain from the model's root, brawl_mtx_srt) places
// them. The object names the model (0x2C) and the bone (0x4C); its s16 at 0x2A is the bone's index.
// Static geometry only: nothing animates the bone, so a moving part sits where the model's rest pose
// puts it (claim brawl.stage.bound-objects).
static bool bound_matrix(const Models *ms, const u8 *o, Mat43 *out)
{
    char model[33], bone[33];
    memcpy(model, o + 0x2C, 32);
    memcpy(bone, o + 0x4C, 32);
    model[32] = bone[32] = 0;
    for (s32 k = 0; k < ms->n; k++) {
        BrawlBres br;
        BrawlSkeleton sk;
        u32 sz;
        if (!brawl_bres_open(&br, ms->buf[k], ms->size[k]) || !brawl_bres_find(&br, "3DModels(NW4R)", model, &sz)) continue;
        if (!brawl_skeleton_load(&br, model, &sk)) continue;
        s32 b = brawl_skeleton_find(&sk, bone);
        if (b < 0) b = be_s16(o + 0x2A);
        bool ok = b >= 0 && (u32)b < sk.nbones;
        Mat43 m = { { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 }, { 0, 0, 0 } } };
        for (s32 q = b, guard = 0; ok && q >= 0 && (u32)q < sk.nbones && guard < 64; q = sk.bone[q].parent, guard++) {
            const BrawlBone *bb = &sk.bone[q];
            f32 r[3] = { bb->rot_deg.x * (BRAWL_PI / 180.0F), bb->rot_deg.y * (BRAWL_PI / 180.0F), bb->rot_deg.z * (BRAWL_PI / 180.0F) };
            Mat43 local, acc;
            brawl_mtx_srt(&local, bb->scale, r, bb->trans);
            mat43_mul(&acc, &local, &m);   // parents apply after their children
            m = acc;
        }
        brawl_skeleton_free(&sk);
        if (ok) {
            *out = m;
            return true;
        }
    }
    return false;
}

// A bone's placement of its local (x, y, 0) points: world = L * p + t (L row-major).
typedef struct Aff2 { f32 l[4]; Vec2 t; } Aff2;
static Aff2 aff_of(const Mat43 *m) { return (Aff2){ { m->m[0][0], m->m[1][0], m->m[0][1], m->m[1][1] }, { m->m[3][0], m->m[3][1] } }; }

// The motion of a bound object whose model has a looping CHR0 of its own name: the bone's world
// transform at each whole frame of the loop (brawl_skel_pose_clip, as the stage's model is drawn),
// relative to `rest` (the placement its points were given): world = R * rest_world + offset, with
// R = L(f) L0^-1 and offset = t(f) - R t0. False if there is none or the bone doesn't move.
static bool bake_motion(const Models *ms, const u8 *o, const Mat43 *rest, BrawlStageMotion *out)
{
    char model[33], bone[33];
    memcpy(model, o + 0x2C, 32);
    memcpy(bone, o + 0x4C, 32);
    model[32] = bone[32] = 0;
    Aff2 r = aff_of(rest);
    f32 det = r.l[0] * r.l[3] - r.l[1] * r.l[2];
    if (det == 0.0F) return false;
    const f32 inv[4] = { r.l[3] / det, -r.l[1] / det, -r.l[2] / det, r.l[0] / det };
    for (s32 k = 0; k < ms->n; k++) {
        BrawlBres br;
        BrawlSkeleton sk;
        u32 sz, cs;
        if (!brawl_bres_open(&br, ms->buf[k], ms->size[k]) || !brawl_bres_find(&br, "3DModels(NW4R)", model, &sz)) continue;
        const u8 *chr = brawl_bres_find(&br, "AnmChr(NW4R)", model, &cs);
        if (!chr || !brawl_skeleton_load(&br, model, &sk)) return false;
        s32 b = brawl_skeleton_find(&sk, bone);
        if (b < 0) b = be_s16(o + 0x2A);
        BrawlClipInfo ci;
        const Clip *cl = b >= 0 && (u32)b < sk.nbones && sk.nbones <= SM_MAX_BONES ? brawl_clip_load(&br, chr, cs, &sk, &ci) : NULL;
        bool moves = false;
        if (cl && cl->loops && ci.frames >= 2) {
            Skeleton core = brawl_skeleton_core(&sk);
            u32 n = ci.frames;
            f32 *xf = malloc(sizeof *xf * 6u * n);
            Mat43 *pose = malloc(sizeof *pose * SM_MAX_BONES);
            const f32 I[4] = { 1.0F, 0.0F, 0.0F, 1.0F };
            for (u32 f = 0; f < n; f++) {
                brawl_skel_pose_clip(&core, cl, (f32)f, -1, false, NULL, pose);
                Aff2 a = aff_of(&pose[b]);
                f32 R[4] = { a.l[0] * inv[0] + a.l[1] * inv[2], a.l[0] * inv[1] + a.l[1] * inv[3],
                             a.l[2] * inv[0] + a.l[3] * inv[2], a.l[2] * inv[1] + a.l[3] * inv[3] };
                // the linear part it has at rest (a part that only translates): exactly the identity, so
                // the object stays a pure translation (sm_stage.h)
                bool same = true;
                for (int q = 0; q < 4; q++) same = same && R[q] - I[q] < 1e-5F && I[q] - R[q] < 1e-5F;
                if (same) memcpy(R, I, sizeof R);
                f32 *x = xf + 6u * f;
                x[0] = a.t.x - (R[0] * r.t.x + R[1] * r.t.y);
                x[1] = a.t.y - (R[2] * r.t.x + R[3] * r.t.y);
                x[2] = R[0] - 1.0F, x[3] = R[1], x[4] = R[2], x[5] = R[3] - 1.0F;
                for (int q = 0; q < 6; q++) moves = moves || x[q] > 1e-4F || x[q] < -1e-4F;
            }
            free(pose);
            free((void *)core.parent);
            free((void *)core.rest_translate);
            free((void *)core.rest_rotate);
            free((void *)core.rest_scale);
            if (moves) out->period = n, out->xf = xf;
            else free(xf);
        }
        if (cl) brawl_clip_free(cl);
        brawl_skeleton_free(&sk);
        return moves;
    }
    return false;
}

static void *grow(void *p, s32 *cap, s32 need, size_t sz)
{
    if (need <= *cap) return p;
    while (*cap < need) *cap = *cap ? *cap * 2 : 64;
    return realloc(p, sz * (size_t)*cap);
}

static void add_collision(Grow *g, const u8 *d, const Models *ms, BrawlStageInfo *info)
{
    Stage *st = g->st;
    s32 np = be_s16(d), npl = be_s16(d + 2), nob = be_s16(d + 4);
    const u8 *pts = d + be_u32(d + 8), *pls = d + be_u32(d + 12), *obs = d + be_u32(d + 16);
    s32 line0 = st->nlines, obj0 = st->nobjects;
    info->npoints += (u32)np, info->nplanes += (u32)npl, info->nobjects += (u32)nob;
    // Objects first, so each line can name its object.
    st->objects = grow(st->objects, &g->capo, st->nobjects + nob + 1, sizeof *st->objects);
    Mat43 *place = calloc((size_t)nob + 1, sizeof *place);
    bool *placed = calloc((size_t)nob + 1, sizeof *placed);
    for (s32 i = 0; i < nob; i++) {
        const u8 *o = obs + 0x6C * i;
        StageObject *so = &st->objects[st->nobjects++];
        memset(so, 0, sizeof *so);
        so->binding = -1;
        if (o[0x4C]) {
            so->binding = be_s16(o + 0x2A);
            if (st->nobjects - 1 < 32) {
                memcpy(info->obj_model[st->nobjects - 1], o + 0x2C, 32);
                memcpy(info->obj_bone[st->nobjects - 1], o + 0x4C, 32);
            }
            info->bound_objects++;
            placed[i] = bound_matrix(ms, o, &place[i]);
            if (!placed[i]) info->unplaced_objects++;
            if (placed[i] && st->nobjects - 1 < 32) {
                const Mat43 *m = &place[i];
                f32 *pl = info->obj_place[st->nobjects - 1];
                pl[0] = m->m[0][0], pl[1] = m->m[1][0], pl[2] = m->m[0][1], pl[3] = m->m[1][1], pl[4] = m->m[3][0], pl[5] = m->m[3][1];
            }
            BrawlStageMotion m = { st->nobjects - 1, 0, 0, NULL };
            if (placed[i] && g->mo && g->mo->n < BRAWL_STAGE_MAX_MOTIONS && bake_motion(ms, o, &place[i], &m)) {
                for (size_t q = 0; q < SM_ARRAY_COUNT(kMotionPhase); q++)
                    if (stage_is(g->name, kMotionPhase[q].stage)) m.phase = kMotionPhase[q].phase % m.period;
                g->mo->m[g->mo->n++] = m;
                info->moving_objects++;
            }
        }
    }
    // Planes not covered by any object go to a static object of their own. Only planes that collide
    // with characters (type 0x10) become lines: the others are for items, Pokemon Trainer (0x40,
    // Smashville's and Lylat's background floors) or Bucculus alone (claim brawl.fmt.coll). Line
    // ids keep the stored order of the planes kept.
    s32 loose = -1;
    s32 *line_of = malloc(sizeof *line_of * (size_t)(npl + 1));
    for (s32 i = 0, k = line0; i < npl; i++) line_of[i] = (be_u16(pls + 16 * i + 12) & T_CHARACTERS) ? k++ : -1;
    st->verts = grow(st->verts, &g->capv, st->nverts + 2 * npl, sizeof *st->verts);
    st->lines = grow(st->lines, &g->capl, st->nlines + npl, sizeof *st->lines);
    for (s32 i = 0; i < npl; i++) {
        const u8 *p = pls + 16 * i;
        s32 p1 = be_s16(p), p2 = be_s16(p + 2), l1 = be_s16(p + 4), l2 = be_s16(p + 6);
        u16 type = be_u16(p + 12);
        if (line_of[i] < 0) {
            info->skipped_planes++;
            continue;
        }
        u8 mflags = p[14], mat = p[15];
        Vec2 a = { 0, 0 }, b = { 0, 0 };
        if (p1 >= 0 && p1 < np) a = (Vec2){ be_f32(pts + 8 * p1), be_f32(pts + 8 * p1 + 4) };
        if (p2 >= 0 && p2 < np) b = (Vec2){ be_f32(pts + 8 * p2), be_f32(pts + 8 * p2 + 4) };
        s32 obj = -1;
        for (s32 k = 0; k < nob; k++) {
            const u8 *o = obs + 0x6C * k;
            s32 first = be_s16(o), cnt = be_s16(o + 2);
            if (i >= first && i < first + cnt) { obj = k; break; }
        }
        if (obj >= 0 && placed[obj]) {
            Vec3 wa = mat43_apply(&place[obj], v3(a.x, a.y, 0.0F)), wb = mat43_apply(&place[obj], v3(b.x, b.y, 0.0F));
            a = (Vec2){ wa.x, wa.y };
            b = (Vec2){ wb.x, wb.y };
        }
        int geo = kind_from_geometry(a, b), kind;
        switch (type & 0xF) {
        case T_FLOOR: kind = SM_LINE_FLOOR; break;
        case T_CEIL: kind = SM_LINE_CEIL; break;
        case T_RWALL: kind = SM_LINE_RWALL; break;
        case T_LWALL: kind = SM_LINE_LWALL; break;
        default: kind = -1; break;
        }
        if (kind < 0 || (mflags & M_ROTATING)) { info->typeless++; kind = geo; }
        else if (kind != geo) info->kind_mismatch++;
        u32 surf = 0;
        if (mflags & M_DROP) surf |= SM_SURF_PASS;
        if (mflags & M_LEDGE_L) surf |= SM_SURF_LEDGE_L;
        if (mflags & M_LEDGE_R) surf |= SM_SURF_LEDGE_R;
        if (mflags & M_NO_WJ) surf |= SM_SURF_NO_WALLJUMP;
        if (mflags & M_SUPERSOFT) surf |= SM_SURF_SUPERSOFT;
        StageVertex *v = &st->verts[st->nverts];
        v[0] = (StageVertex){ a, surf, mat, (u32)type | (u32)mflags << 16 };
        v[1] = (StageVertex){ b, 0, mat, (u32)type | (u32)mflags << 16 };
        StageLine *ln = &st->lines[st->nlines];
        memset(ln, 0, sizeof *ln);
        ln->v0 = st->nverts;
        ln->nverts = 2;
        ln->kind = (u8)kind;
        // Which stored end is the low one (floor/ceiling: left; wall: bottom)?
        bool horiz = kind == SM_LINE_FLOOR || kind == SM_LINE_CEIL;
        bool p1_low = horiz ? a.x <= b.x : a.y <= b.y;
        s32 lo = p1_low ? l1 : l2, hi = p1_low ? l2 : l1;
        ln->prev = lo >= 0 && lo < npl ? line_of[lo] : -1;
        ln->next = hi >= 0 && hi < npl ? line_of[hi] : -1;
        ln->object = obj >= 0 ? obj0 + obj : -1;
        if (ln->object < 0) {
            if (loose < 0) {
                st->objects[st->nobjects] = (StageObject){ .binding = -1 };
                loose = st->nobjects++;
            }
            ln->object = loose;
        }
        st->nverts += 2;
        st->nlines++;
    }
    free(place);
    free(placed);
    free(line_of);
}

static void add_positions(Grow *g, const BrawlSkeleton *sk, BrawlStageInfo *info)
{
    Stage *st = g->st;
    Vec2 dead0 = { 0 }, dead1 = { 0 }, cam0 = { 0 }, cam1 = { 0 };
    int nd = 0, nc = 0;
    for (u32 i = 0; i < sk->nbones; i++) {
        const BrawlBone *b = &sk->bone[i];
        if (!b->name[0]) continue;
        // World position: the translations down the parent chain. The position models seen carry
        // no rotation or scale on these bones (counted in info->rotated_positions otherwise).
        Vec3 p = b->trans;
        for (s32 q = b->parent, guard = 0; q >= 0 && (u32)q < sk->nbones && guard < 64; q = sk->bone[q].parent, guard++) {
            const BrawlBone *pb = &sk->bone[q];
            p = v3_add(p, pb->trans);
            if (pb->rot_deg.x != 0 || pb->rot_deg.y != 0 || pb->rot_deg.z != 0 || pb->scale.x != 1 || pb->scale.y != 1 ||
                pb->scale.z != 1)
                info->rotated_positions++;
        }
        if (!strcmp(b->name, "Dead0N")) { dead0 = (Vec2){ p.x, p.y }; nd |= 1; continue; }
        if (!strcmp(b->name, "Dead1N")) { dead1 = (Vec2){ p.x, p.y }; nd |= 2; continue; }
        if (!strcmp(b->name, "CamLimit0N")) { cam0 = (Vec2){ p.x, p.y }; nc |= 1; continue; }
        if (!strcmp(b->name, "CamLimit1N")) { cam1 = (Vec2){ p.x, p.y }; nc |= 2; continue; }
        // Positions come as <Name>N / <Name>E bone pairs at the same place; keep the N bones.
        size_t len = strlen(b->name);
        if (len < 2 || b->name[len - 1] != 'N') continue;
        StagePoint pt = { p, SM_POINT_OTHER, -1, (s32)i };
        int n;
        if (sscanf(b->name, "PokeTrainer%dN", &n) == 1) pt.index = n, pt.game_kind = BRAWL_PT_START | n;   // (where player n's Trainer stands at the start)
        if (sscanf(b->name, "Player%d", &n) == 1) pt.kind = SM_POINT_SPAWN, pt.index = n;
        else if (sscanf(b->name, "Rebirth%d", &n) == 1) pt.kind = SM_POINT_RESPAWN, pt.index = n;
        else if (!strncmp(b->name, "Item", 4)) pt.kind = SM_POINT_ITEM;
        else if (i == 0 || b->parent < 0) continue;   // the model's root node
        st->points = grow(st->points, &g->capp, st->npoints + 1, sizeof *st->points);
        if (st->npoints < 64) strncpy(info->point_name[st->npoints], b->name, sizeof info->point_name[0] - 1);
        st->points[st->npoints++] = pt;
    }
    info->have_positions = true;
    if (nd == 3) {
        info->have_blast = true;
        st->blast = (StageRect){ dead0.x < dead1.x ? dead0.x : dead1.x, dead0.x < dead1.x ? dead1.x : dead0.x,
                                 dead0.y > dead1.y ? dead0.y : dead1.y, dead0.y > dead1.y ? dead1.y : dead0.y };
    }
    if (nc == 3) {
        info->have_camera = true;
        st->camera = (StageRect){ cam0.x < cam1.x ? cam0.x : cam1.x, cam0.x < cam1.x ? cam1.x : cam0.x,
                                  cam0.y > cam1.y ? cam0.y : cam1.y, cam0.y > cam1.y ? cam1.y : cam0.y };
    }
}

// The Pokemon Trainer's area model (the stage's type 2 index 101: nodes PokeTrainer<area><0|E|N>): where the Trainers wander, as points
// (game_kind BRAWL_PT_AREA | area << 4 | end; the walking range of the area is between its two end points; z the line's depth).
// ref: stage.o Stage::getPokeTrainerPos (a pair of positions per area), claim brawl.pokemon.trainer-area
static void add_trainer_areas(Grow *g, const BrawlSkeleton *sk)
{
    Stage *st = g->st;
    for (u32 i = 0; i < sk->nbones; i++) {
        const BrawlBone *b = &sk->bone[i];
        int area;
        char end;
        if (sscanf(b->name, "PokeTrainer%1d%c", &area, &end) != 2 || (end != 'N' && end != 'E')) continue;
        Vec3 p = b->trans;
        for (s32 q = b->parent, guard = 0; q >= 0 && (u32)q < sk->nbones && guard < 64; q = sk->bone[q].parent, guard++) p = v3_add(p, sk->bone[q].trans);
        st->points = grow(st->points, &g->capp, st->npoints + 1, sizeof *st->points);
        st->points[st->npoints++] = (StagePoint){ p, SM_POINT_OTHER, area, BRAWL_PT_AREA | (area << 4) | (end == 'E' ? 1 : 0) };   // (N: the west end, E: the east end; 00 is the model's root)
    }
}

// The position model's BRRES: one holding a model named "stagePosition".
static bool is_position_model(const u8 *c, u32 size)
{
    BrawlBres br;
    u32 sz;
    return brawl_bres_open(&br, c, size) && brawl_bres_find(&br, "3DModels(NW4R)", "stagePosition", &sz);
}

static bool stage_load_disc(const BrawlFs *fs, const char *name, Stage *out, BrawlStageInfo *info, BrawlStageMotions *mo)
{
    BrawlStageInfo scratch;
    if (!info) info = &scratch;
    memset(info, 0, sizeof *info);
    memset(out, 0, sizeof *out);
    BrawlStageMotions local;   // (baked either way: info->moving_objects counts them)
    bool own_mo = !mo;
    if (own_mo) mo = &local;
    memset(mo, 0, sizeof *mo);
    brawl_stage_path(name, info->path, sizeof info->path);
    u32 n;
    u8 *file = brawl_fs_read(fs, info->path, &n);
    if (!file) return false;
    BrawlArc top;
    if (!brawl_arc_parse(file, n, &top)) { free(file); return false; }
    Grow g = { out, 0, 0, 0, 0, name, mo };
    out->game = "brawl";
    // Every nested ARC is searched: collision data (type 1, recognized by its header), the position
    // model (the "stagePosition" BRRES, else type 2 index 100) and every model (type 2), which bone-bound
    // collision objects name. Models are gathered first so the collision can be placed by them.
    Models ms;
    memset(&ms, 0, sizeof ms);
    u8 *coll[16];
    u32 ncoll = 0;
    const u8 *pos100 = NULL, *posnamed = NULL, *pos101 = NULL;
    u32 pos100_size = 0, posnamed_size = 0, pos101_size = 0;
    for (u32 i = 0; i < top.nchildren; i++) {
        u8 *owned;
        u32 sz;
        const u8 *b = brawl_arc_child_bytes(&top, i, &sz, &owned);
        BrawlArc in;
        if (b && sz >= 4 && !memcmp(b, "ARC", 4) && brawl_arc_parse(b, sz, &in)) {
            for (u32 j = 0; j < in.nchildren; j++) {
                u8 *o2;
                u32 s2;
                const u8 *c = brawl_arc_child_bytes(&in, j, &s2, &o2);
                if (!c) continue;
                if (s2 >= 0x14 && !memcmp(c, "STPM", 4) && be_u32(c + 4) >= 1 && !info->have_stpm_cam) {
                    // STPM {"STPM", u32 count, 8 bytes, u32 offsets[count]}: the first entry's camera floats
                    u32 e = be_u32(c + 0x10);
                    if ((u64)e + 0x28 + 4 * 13 <= s2) {
                        for (int k = 0; k < 13; k++) info->stpm_cam[k] = be_f32(c + e + 0x28 + 4 * k);
                        info->have_stpm_cam = true;
                    }
                }
                if (s2 >= 0x14 && !memcmp(c, "STDT", 4) && in.child[j].type == 1 && !info->nstdt) {
                    u32 d0 = be_u32(c + 0x10);
                    for (u32 q = d0; q + 4 <= s2 && info->nstdt < SM_ARRAY_COUNT(info->stdt); q += 4) info->stdt[info->nstdt++] = be_u32(c + q);
                }
                if (s2 >= 0x10 && !memcmp(c, "TBRM", 4) && in.child[j].type == 1 && !info->ntbrm) {
                    info->ntbrm = s2 < sizeof info->tbrm ? s2 : (u32)sizeof info->tbrm;
                    memcpy(info->tbrm, c, info->ntbrm);
                }
                if (s2 >= 0x90 && !memcmp(c, "SCLA", 4) && info->nmatfx == 0) {
                    // SCLA {"SCLA", u32 count, 8 bytes, u32 offsets[count]}; entry (0x54): s32 material id, f32 friction (soGroundShapeImpl::
                    // updateDownMaterialInfo 0x80739834), u32, then three groups of 0x18 bytes
                    // {u8 keep-script-effect flag, 3 bytes, u32 effect id, 4 u32 (sounds)}: the by-material effect of PSA 11 1A, 1B, 1C.
                    // ref: soEffectModuleImpl::notifyEventAnimCmd 0x807A552C (types 26-28: [set+0x10] / [set+0x28] / [set+0x40], flags +0xc / +0x24 / +0x3c)
                    u32 cnt = be_u32(c + 4);
                    for (u32 q = 0; q < cnt && info->nmatfx < SM_ARRAY_COUNT(info->matfx); q++) {
                        u32 e = be_u32(c + 0x10 + 4 * q);
                        if ((u64)e + 0x54 > s2) break;
                        struct BrawlMatFx *m = &info->matfx[info->nmatfx++];
                        m->id = (s32)be_u32(c + e);
                        m->friction = be_f32(c + e + 4);
                        for (int k = 0; k < 3; k++) m->keep[k] = c[e + 0xc + 0x18 * k], m->eff[k] = be_u32(c + e + 0x10 + 0x18 * k);
                    }
                }
                if (in.child[j].type == 1 && is_collision(c, s2) && ncoll < SM_ARRAY_COUNT(coll)) {
                    bool skip = false;
                    for (size_t q = 0; q < SM_ARRAY_COUNT(kSkipCollision); q++)
                        skip = skip || (stage_is(name, kSkipCollision[q].stage) && in.child[j].index == kSkipCollision[q].index);
                    if (skip) {
                        info->skipped_collisions++;
                    } else {
                        coll[ncoll] = malloc(s2);
                        memcpy(coll[ncoll], c, s2);
                        ncoll++;
                    }
                } else if (in.child[j].type == 2 && s2 >= 4 && !memcmp(c, "bres", 4)) {
                    if (ms.n < MAX_STAGE_BRRES) {
                        ms.buf[ms.n] = malloc(s2);
                        memcpy(ms.buf[ms.n], c, s2);
                        ms.size[ms.n++] = s2;
                        if (in.child[j].index == 100 && !pos100) pos100 = ms.buf[ms.n - 1], pos100_size = s2;
                        if (in.child[j].index == 101 && !pos101) pos101 = ms.buf[ms.n - 1], pos101_size = s2;
                        if (!posnamed && is_position_model(c, s2)) posnamed = ms.buf[ms.n - 1], posnamed_size = s2;
                    }
                }
                free(o2);
            }
            brawl_arc_free(&in);
        }
        free(owned);
    }
    const u8 *pos = posnamed ? posnamed : pos100;
    if (pos) {
        BrawlBres br;
        BrawlSkeleton sk;
        if (brawl_bres_open(&br, pos, posnamed ? posnamed_size : pos100_size) && brawl_skeleton_load(&br, NULL, &sk)) {
            add_positions(&g, &sk, info);
            brawl_skeleton_free(&sk);
        }
    }
    if (pos101) {
        BrawlBres br;
        BrawlSkeleton sk;
        if (brawl_bres_open(&br, pos101, pos101_size) && brawl_skeleton_load(&br, NULL, &sk)) {
            add_trainer_areas(&g, &sk);
            brawl_skeleton_free(&sk);
        }
    }
    for (u32 k = 0; k < ncoll; k++) {
        add_collision(&g, coll[k], &ms, info);
        info->ncollisions++;
        free(coll[k]);
    }
    for (s32 k = 0; k < ms.n; k++) free(ms.buf[k]);
    brawl_arc_free(&top);
    free(file);
    if (!out->nlines) {
        brawl_stage_free(out);
        brawl_stage_motions_free(mo);
        return false;
    }
    // Collision extent.
    for (s32 i = 0; i < out->nverts; i++) {
        Vec2 p = out->verts[i].pos;
        if (i == 0 || p.x < out->bounds.left) out->bounds.left = p.x;
        if (i == 0 || p.x > out->bounds.right) out->bounds.right = p.x;
        if (i == 0 || p.y > out->bounds.top) out->bounds.top = p.y;
        if (i == 0 || p.y < out->bounds.bottom) out->bounds.bottom = p.y;
    }
    stage_finalize(out);
    if (own_mo) brawl_stage_motions_free(mo);
    return true;
}

// --- the import cache ---------------------------------------------------------------------------------
// A stage's collision is a few KB, parsed out of a STG*.PAC of megabytes (models included, several
// of its children compressed), so it is cached whole: the Stage in the MatchAssets format
// (sm_stage_save), the BrawlStageInfo as bytes, then the motions (count; each object, period, phase and
// its period x 6 floats). Bump STAGE_CACHE_VERSION when any of them changes.
// 2: the motions, the "stagePosition" model, per-stage collision sets left out.
// 3: the STPM camera parameters (BrawlStageInfo.stpm_cam).
// 4: the Pokemon Trainer's start points and area end points (BRAWL_PT_*).
#define STAGE_CACHE_VERSION 5u

typedef struct StageBuild { const BrawlFs *fs; const char *name; } StageBuild;

static bool build_stage(void *user, SmWriter *w, char *err, size_t errlen)
{
    StageBuild *b = user;
    Stage st;
    BrawlStageInfo info;
    BrawlStageMotions mo;
    if (!stage_load_disc(b->fs, b->name, &st, &info, &mo)) {
        snprintf(err, errlen, "stage %s unreadable", b->name);
        return false;
    }
    sm_put_u32(w, (u32)sizeof info);
    sm_put_bytes(w, &info, sizeof info);
    sm_stage_save(w, &st);
    sm_put_u32(w, mo.n);
    for (u32 i = 0; i < mo.n; i++) {
        sm_put_u32(w, (u32)mo.m[i].object);
        sm_put_u32(w, mo.m[i].period);
        sm_put_u32(w, mo.m[i].phase);
        for (u32 k = 0; k < 6u * mo.m[i].period; k++) sm_put_f32(w, mo.m[i].xf[k]);
    }
    brawl_stage_free(&st);
    brawl_stage_motions_free(&mo);
    return true;
}

static bool read_motions(SmReader *r, BrawlStageMotions *mo)
{
    u32 n = sm_get_u32(r);
    if (r->bad || n > BRAWL_STAGE_MAX_MOTIONS) return false;
    for (u32 i = 0; i < n; i++) {
        BrawlStageMotion m = { 0, 0, 0, NULL };
        m.object = (s32)sm_get_u32(r);
        m.period = sm_get_u32(r);
        m.phase = sm_get_u32(r);
        if (r->bad || !m.period || m.period > 1u << 20 || r->len - r->pos < 24u * (size_t)m.period) return false;
        if (mo) m.xf = malloc(sizeof *m.xf * 6u * m.period);
        for (u32 k = 0; k < 6u * m.period; k++) {
            f32 v = sm_get_f32(r);
            if (mo) m.xf[k] = v;
        }
        if (mo) mo->m[mo->n++] = m;
    }
    return !r->bad;
}

bool brawl_stage_load_motions(const BrawlFs *fs, const char *name, Stage *out, BrawlStageInfo *info, BrawlStageMotions *motions)
{
    if (motions) memset(motions, 0, sizeof *motions);
    u64 source = brawl_fs_source(fs);
    if (!source || !sm_cache_enabled()) return stage_load_disc(fs, name, out, info, motions);
    SmCacheKey k = { "brawl", "stage", name, sm_cache_mix(source, sizeof(BrawlStageInfo)), STAGE_CACHE_VERSION };
    StageBuild b = { fs, name };
    u8 *bytes;
    size_t len;
    char err[128];
    if (!sm_cache_get_or_build(&k, build_stage, &b, &bytes, &len, NULL, err, sizeof err)) return false;
    SmReader r = { bytes, len, 0, false };
    BrawlStageInfo scratch;
    if (!info) info = &scratch;
    bool ok = sm_get_u32(&r) == sizeof *info;
    if (ok) sm_get_bytes(&r, info, sizeof *info);
    ok = ok && !r.bad && sm_stage_load(&r, out);
    ok = ok && read_motions(&r, motions) && r.pos == r.len;
    free(bytes);
    if (!ok) {
        // Unreadable after its checksum passed: another build's layout. Drop it and read the disc.
        brawl_stage_motions_free(motions);
        sm_cache_remove(&k);
        return stage_load_disc(fs, name, out, info, motions);
    }
    out->game = "brawl";
    return true;
}

bool brawl_stage_load(const BrawlFs *fs, const char *name, Stage *out, BrawlStageInfo *info)
{
    return brawl_stage_load_motions(fs, name, out, info, NULL);
}

void brawl_stage_motions_free(BrawlStageMotions *m)
{
    if (!m) return;
    for (u32 i = 0; i < m->n; i++) free(m->m[i].xf);
    memset(m, 0, sizeof *m);
}

void brawl_stage_free(Stage *st)
{
    free(st->verts);
    free(st->lines);
    free(st->objects);
    free(st->points);
    memset(st, 0, sizeof *st);
}
