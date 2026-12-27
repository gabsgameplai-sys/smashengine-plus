// sm4sh_stage_dyn.c — Smash 4 normal-form stages' moving collision (see sm4sh_stage.h; research/sm4sh/stages.md
// "stage_normal", claim sm4sh.stage.dynamic-collision).
//
// A dynamic collision (flags[1]) names in its subname the model set it rides ("dyr_MovePlate_01"). When that set has an
// animation of its own name (animation/<set>/<set>.omo, the clip the renderer plays at the stage clock), the bone resting
// nearest the collision's start point carries it:
//   world(p) = M(frame) * M(rest)^-1 * (p + start)      (p: the lvd vertex, local to the start point when use_start)
// evaluated at load time (importer side, once per match) for every frame of the loop and stored as a StageObject transform
// (lin, offset) per frame in the match's data arena; sm4sh_stage_step only picks the frame from the tick, so the moving
// parts are a pure function of the tick and need nothing in the snapshot beyond World.stage. The arithmetic is f32
// multiplies and adds (quaternions straight to matrices, no libm).
// Sets with no clip of their own name (Midgar's ring: its clips are the summons' and Stay; Wuhu Island's platform: one clip
// per leg of the tour) stay at their rest place, which sm4sh_stage_load already set.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm4sh_anim.h"
#include "sm4sh_item.h"
#include "sm4sh_stage.h"
#include "sm_be.h"
#include "sm_data.h"
#include "sm_sim.h"

typedef struct Aff { f32 m[3][4]; } Aff;

static Aff aff_id(void)
{
    Aff a;
    memset(&a, 0, sizeof a);
    a.m[0][0] = a.m[1][1] = a.m[2][2] = 1.0F;
    return a;
}

static Aff aff_mul(const Aff *a, const Aff *b)
{
    Aff o;
    for (int r = 0; r < 3; r++) {
        for (int c = 0; c < 3; c++) o.m[r][c] = a->m[r][0] * b->m[0][c] + a->m[r][1] * b->m[1][c] + a->m[r][2] * b->m[2][c];
        o.m[r][3] = a->m[r][0] * b->m[0][3] + a->m[r][1] * b->m[1][3] + a->m[r][2] * b->m[2][3] + a->m[r][3];
    }
    return o;
}

// T * R(q) * S
static Aff aff_trs(Vec3 t, const f32 q[4], Vec3 s)
{
    f32 x = q[0], y = q[1], z = q[2], w = q[3];
    f32 n = x * x + y * y + z * z + w * w;
    f32 k = n > 0.0F ? 2.0F / n : 0.0F;
    f32 xx = x * x * k, yy = y * y * k, zz = z * z * k, xy = x * y * k, xz = x * z * k, yz = y * z * k, wx = w * x * k, wy = w * y * k, wz = w * z * k;
    Aff a;
    a.m[0][0] = (1.0F - yy - zz) * s.x, a.m[0][1] = (xy - wz) * s.y, a.m[0][2] = (xz + wy) * s.z, a.m[0][3] = t.x;
    a.m[1][0] = (xy + wz) * s.x, a.m[1][1] = (1.0F - xx - zz) * s.y, a.m[1][2] = (yz - wx) * s.z, a.m[1][3] = t.y;
    a.m[2][0] = (xz - wy) * s.x, a.m[2][1] = (yz + wx) * s.y, a.m[2][2] = (1.0F - xx - yy) * s.z, a.m[2][3] = t.z;
    return a;
}

static bool aff_inv(const Aff *a, Aff *o)
{
    const f32(*m)[4] = a->m;
    f32 c00 = m[1][1] * m[2][2] - m[1][2] * m[2][1], c01 = m[1][2] * m[2][0] - m[1][0] * m[2][2], c02 = m[1][0] * m[2][1] - m[1][1] * m[2][0];
    f32 det = m[0][0] * c00 + m[0][1] * c01 + m[0][2] * c02;
    if (det > -1e-12F && det < 1e-12F) return false;
    f32 id = 1.0F / det;
    o->m[0][0] = c00 * id;
    o->m[0][1] = (m[0][2] * m[2][1] - m[0][1] * m[2][2]) * id;
    o->m[0][2] = (m[0][1] * m[1][2] - m[0][2] * m[1][1]) * id;
    o->m[1][0] = c01 * id;
    o->m[1][1] = (m[0][0] * m[2][2] - m[0][2] * m[2][0]) * id;
    o->m[1][2] = (m[0][2] * m[1][0] - m[0][0] * m[1][2]) * id;
    o->m[2][0] = c02 * id;
    o->m[2][1] = (m[0][1] * m[2][0] - m[0][0] * m[2][1]) * id;
    o->m[2][2] = (m[0][0] * m[1][1] - m[0][1] * m[1][0]) * id;
    for (int r = 0; r < 3; r++) o->m[r][3] = -(o->m[r][0] * m[0][3] + o->m[r][1] * m[1][3] + o->m[r][2] * m[2][3]);
    return true;
}

typedef struct SetAnim { Sm4shSkeleton sk; const Clip *clip; bool have_sk, stay; } SetAnim;

static void set_free(SetAnim *s)
{
    if (s->clip) sm4sh_clip_free(s->clip);
    if (s->have_sk) sm4sh_skeleton_free(&s->sk);
    memset(s, 0, sizeof *s);
}

static bool set_load(Sm4shFs *fs, const char *folder, const char *set, SetAnim *s)
{
    memset(s, 0, sizeof *s);
    char path[256];
    u32 n;
    snprintf(path, sizeof path, "stage/melee/%s/model/%s/model.vbn", folder, set);
    u8 *b = sm4sh_fs_read(fs, path, &n);
    if (!b) return false;
    s->have_sk = sm4sh_skeleton_load(b, n, &s->sk);
    free(b);
    if (!s->have_sk) return false;
    snprintf(path, sizeof path, "stage/melee/%s/animation/%s/%s.omo", folder, set, set);
    b = sm4sh_fs_read(fs, path, &n);
    if (!b) {   // no clip of its own name: its resting pose, "<set>_Stay" (Midgar's ring, which holds the platforms where the game has them)
        snprintf(path, sizeof path, "stage/melee/%s/animation/%s/%s_Stay.omo", folder, set, set);
        b = sm4sh_fs_read(fs, path, &n);
        s->stay = b != NULL;
    }
    if (b) s->clip = sm4sh_clip_load(b, n, &s->sk, set, true, NULL);
    free(b);
    return true;
}

// A bone's world transform at a frame (frame < 0: the rest pose).
static Aff bone_world(const SetAnim *s, s32 bone, s32 frame)
{
    BonePose pose[SM_MAX_BONES];
    u16 nb = (u16)(s->sk.nbones < SM_MAX_BONES ? s->sk.nbones : SM_MAX_BONES);
    anim_pose_rest(&s->sk.core, pose);
    if (frame >= 0 && s->clip) anim_pose_apply(s->clip, (f32)frame, pose, nb);
    s32 chain[64];
    int depth = 0;
    for (s32 j = bone; j >= 0 && j < nb && depth < 64; j = s->sk.bone[j].parent) chain[depth++] = j;
    Aff w = aff_id();
    for (int d = depth - 1; d >= 0; d--) {
        const BonePose *bp = &pose[chain[d]];
        f32 q[4];
        if (bp->flags & SM_BONE_QUAT) memcpy(q, bp->r, sizeof q);
        else anim_euler_to_quat(bp->r, q);
        Aff l = aff_trs(bp->t, q, bp->s);
        w = aff_mul(&w, &l);
    }
    return w;
}

static void put_be(u8 *p, u32 u) { p[0] = (u8)(u >> 24), p[1] = (u8)(u >> 16), p[2] = (u8)(u >> 8), p[3] = (u8)u; }
static void put_bef(u8 *p, f32 v)
{
    u32 u;
    memcpy(&u, &v, 4);
    put_be(p, u);
}

// The spawn and respawn points standing on an object's floors (over one, at most 3 above it) move with it from `was` to `now`.
static void stand_move(Stage *st, s32 object, Vec2 was, Vec2 now)
{
    if (was.x == now.x && was.y == now.y) return;
    for (s32 i = 0; i < st->npoints; i++) {
        StagePoint *pt = &st->points[i];
        if (pt->kind != SM_POINT_SPAWN && pt->kind != SM_POINT_RESPAWN) continue;
        for (s32 l = 0; l < st->nlines; l++) {
            if (st->lines[l].object != object || st->lines[l].kind != SM_LINE_FLOOR) continue;
            Vec2 a = st->verts[st->lines[l].v0].pos, b = st->verts[st->lines[l].v0 + 1].pos;
            a.x += was.x, a.y += was.y, b.x += was.x, b.y += was.y;
            f32 lo = a.x < b.x ? a.x : b.x, hi = a.x < b.x ? b.x : a.x;
            if (pt->pos.x < lo || pt->pos.x > hi || hi - lo < 1e-3F) continue;
            f32 fy = a.y + (b.y - a.y) * (pt->pos.x - a.x) / (b.x - a.x);
            if (pt->pos.y < fy - 0.05F || pt->pos.y > fy + 3.0F) continue;
            pt->pos.x += now.x - was.x, pt->pos.y += now.y - was.y;
            break;
        }
    }
}

#define DYN_MAGIC 0x53344459u   // "S4DY"
#define DYN_HDR 16u

bool sm4sh_stage_dyn_build(Sm4shFs *fs, const char *folder, const Sm4shStageInfo *info, Stage *st, DataArena *arena, u32 *word,
                           u32 *nmoving)
{
    *word = 0;
    if (nmoving) *nmoving = 0;
    if (!fs || !info || !strncmp(folder, "end/", 4)) return false;
    u8 *blob = NULL;
    size_t blen = DYN_HDR, bcap = 0;
    u32 nanim = 0;
    for (u32 i = 0; i < info->ncols; i++) {
        const __typeof__(info->col[0]) *c = &info->col[i];
        if (!c->dynamic || strncmp(c->set, "dyr_", 4) || c->object < 0 || c->object >= st->nobjects) continue;
        SetAnim s;
        char set[0x41];   // "dyr_ring_set__Bone04__": the set and an instance
        snprintf(set, sizeof set, "%s", c->set);
        char *inst = strstr(set, "__");
        if (inst) *inst = 0;
        if (!set_load(fs, folder, set, &s)) continue;
        u32 nf = s.clip && s.clip->length >= 1.0F ? (u32)s.clip->length : 0;   // the loop's period (the end frame)
        Vec3 off = c->use_start ? c->start : v3(0, 0, 0);
        s32 bone = c->bone[0] ? sm4sh_skeleton_find(&s.sk, c->bone) : -1;   // the base's bone, else the one resting nearest the start point
        if (s.stay && s.clip && bone >= 0) {   // a resting pose: the collision (and what stands on it) placed once
            Aff rest = bone_world(&s, bone, -1), rinv, w = bone_world(&s, bone, 0);
            if (aff_inv(&rest, &rinv)) {
                Aff a = aff_mul(&w, &rinv);
                StageObject *so = &st->objects[c->object];
                Vec2 was = so->offset;
                so->lin[0] = a.m[0][0] - 1.0F, so->lin[1] = a.m[0][1], so->lin[2] = a.m[1][0], so->lin[3] = a.m[1][1] - 1.0F;
                so->offset.x = a.m[0][0] * off.x + a.m[0][1] * off.y + a.m[0][2] * off.z + a.m[0][3];
                so->offset.y = a.m[1][0] * off.x + a.m[1][1] * off.y + a.m[1][2] * off.z + a.m[1][3];
                stand_move(st, c->object, was, so->offset);
            }
            set_free(&s);
            continue;
        }
        if (nf < 2 || s.stay) {
            set_free(&s);
            continue;
        }
        f32 best = 1e30F;
        s32 nearest = -1;
        for (u32 j = 0; bone < 0 && j < s.sk.nbones && j < SM_MAX_BONES; j++) {
            Aff w = bone_world(&s, (s32)j, -1);
            f32 dx = w.m[0][3] - off.x, dy = w.m[1][3] - off.y, d = dx * dx + dy * dy;
            if (d < best - 1e-6F) best = d, nearest = (s32)j;
        }
        if (bone < 0) bone = nearest;
        Aff rest = bone_world(&s, bone, -1), rinv;
        if (bone < 0 || !aff_inv(&rest, &rinv)) {
            set_free(&s);
            continue;
        }
        size_t need = blen + 16 + (size_t)nf * 24;
        if (need > bcap) {
            bcap = need * 2;
            blob = realloc(blob, bcap);
        }
        u8 *p = blob + blen;
        put_be(p, (u32)c->object), put_be(p + 4, nf), put_be(p + 8, (u32)bone), put_be(p + 12, 0);
        bool moves = false;
        for (u32 f = 0; f < nf; f++) {
            Aff w = bone_world(&s, bone, (s32)f), a = aff_mul(&w, &rinv);
            f32 o[6];
            o[0] = a.m[0][0] - 1.0F, o[1] = a.m[0][1], o[2] = a.m[1][0], o[3] = a.m[1][1] - 1.0F;
            o[4] = a.m[0][0] * off.x + a.m[0][1] * off.y + a.m[0][2] * off.z + a.m[0][3];
            o[5] = a.m[1][0] * off.x + a.m[1][1] * off.y + a.m[1][2] * off.z + a.m[1][3];
            for (int k = 0; k < 6; k++) put_bef(p + 16 + (size_t)f * 24 + (size_t)k * 4, o[k]);
            if (f == 0) {   // the match's start state
                StageObject *so = &st->objects[c->object];
                so->offset = (Vec2){ o[4], o[5] };
                memcpy(so->lin, o, 4 * sizeof(f32));
            } else if (memcmp(p + 16 + (size_t)f * 24, p + 16, 24)) {
                moves = true;
            }
        }
        set_free(&s);
        if (!moves) continue;   // (a clip that leaves the bone where it rests: the start state above is all)
        blen = need;
        nanim++;
    }
    if (!nanim) {
        free(blob);
        return false;
    }
    put_be(blob, DYN_MAGIC), put_be(blob + 4, nanim), put_be(blob + 8, (u32)blen), put_be(blob + 12, 0);
    data_arena_init(arena, (u32)blen + 64);
    *word = data_arena_add(arena, blob, (u32)blen);
    free(blob);
    if (nmoving) *nmoving = nanim;
    return *word != 0;
}

void sm4sh_stage_step(World *w)
{
    sm4sh_item_spawner(w);   // (the match's item switch: sm4sh_item.c)
    u32 addr = world_assets(w)->game_words[SM_GAME_SM4SH][SM4SH_WORD_STAGE_DYN];
    if (!addr) return;
    const u8 *p = data_ptr(world_data(w, SM_GAME_SM4SH), addr);
    if (!p || be_u32(p) != DYN_MAGIC) return;
    u32 n = be_u32(p + 4), at = DYN_HDR;
    for (u32 i = 0; i < n; i++) {
        u32 obj = be_u32(p + at), nf = be_u32(p + at + 4);
        const u8 *fr = p + at + 16;
        at += 16 + nf * 24;
        if (obj >= (u32)w->stage.nobjects || nf < 2) continue;
        const u8 *q = fr + (size_t)((u64)w->tick % nf) * 24;
        StageObject *so = &w->stage.obj[obj];
        Vec2 off = { be_f32(q + 16), be_f32(q + 20) };
        so->vel = (Vec2){ off.x - so->offset.x, off.y - so->offset.y };
        so->offset = off;
        for (int k = 0; k < 4; k++) so->lin[k] = be_f32(q + (size_t)k * 4);
    }
}
