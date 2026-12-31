// melee_ground.c — see melee_ground.h.
#include "melee_ground.h"
#include "melee_itco.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "melee_anim.h"
#include "melee_effect.h"
#include "melee_game.h"
#include "melee_item.h"
#include "melee_script.h"
#include "melee_math.h"
#include "melee_skel.h"
#include "melee_sound.h"

#define JOBJ_INSTANCE 0x1000u
#define AOBJ_LOOP 0x20000000u
#define MAX_CHAIN 16
#define TRACK_LOOP 0x8000u   // AnimTrack.joint bit of a baked track: its AObj loops
#define CH_BRANCH 0x40       // a baked track's channel: HSD_A_J_BRANCH (jobj.c: > 0.5 shows the branch, else hides it)
#define JOBJ_HIDDEN 0x10u

// --- which stage joint places which collision joint ---------------------------------------------

// A collision joint bound to a map GObj's joint (GrJoint {x: collision joint, y: GObj, z: joint}),
// with the file whose map_head has that GObj (0: Gr<Xx>.dat, 1..4: MELEE_GD_EXTRA).
typedef struct Bind { s8 joint, gobj, jobj, dat; } Bind;

// ref: grizumi.c grIz_803E0D60
static const Bind kIzumi[] = { { 0, 3, 1, 0 }, { 1, 3, 2, 0 }, { 2, 3, 3, 0 } };
// ref: grlast.c grLast_804D4968 (bound, never moved)
static const Bind kLast[] = { { 0, 3, 0, 0 } };
// ref: GrSt.dat map_head, GObj 2's list (0, -1, 1): Randall
static const Bind kStory[] = { { 0, 2, 1, 0 } };
// ref: grpstadium.c grPs_803E1248, and GrPs3.dat's GObj 9 list (0, -1, 7): the windmill. The forms
// live in GrPs1 (fire, GObj 3), GrPs2 (grass, 4), GrPs3 (water, 9), GrPs4 (rock, 6); the neutral
// form (GObj 5) in GrPs.dat.
static const Bind kStadium[] = { { 1, 3, 0, 1 }, { 2, 3, 0, 1 }, { 3, 4, 0, 2 }, { 4, 5, 0, 0 },
                                 { 5, 6, 0, 4 }, { 7, 9, 0, 3 }, { 0, 9, 7, 3 } };

// ref: grkongo.c grKg_803E16E0: the trees' platforms on GObj 10 (the bridge), the logs' (GObjs 1, 2)
static const Bind kKongo[] = { { 2, 10, 19, 0 }, { 3, 10, 22, 0 }, { 5, 10, 43, 0 }, { 6, 10, 44, 0 },
                               { 0, 1, 0, 0 },   { 1, 2, 2, 0 } };
#define KG_BIND_LOGS 4   // kKongo[4..5]: placed by the logs' own logic (grKongo_801D6198), not every frame
// ref: GrPu.dat map_head, GObj 4's list: collision joint i follows its joint i + 1 (grpura.c: GObj 4 is
// Ground_InitMapCollAndAnim's; Ground_801C33C0(4, i))
static const Bind kPura[] = {
    { 0, 4, 1, 0 },   { 1, 4, 2, 0 },   { 2, 4, 3, 0 },   { 3, 4, 4, 0 },   { 4, 4, 5, 0 },   { 5, 4, 6, 0 },   { 6, 4, 7, 0 },
    { 7, 4, 8, 0 },   { 8, 4, 9, 0 },   { 9, 4, 10, 0 },  { 10, 4, 11, 0 }, { 11, 4, 12, 0 }, { 12, 4, 13, 0 }, { 13, 4, 14, 0 },
    { 14, 4, 15, 0 }, { 15, 4, 16, 0 }, { 16, 4, 17, 0 }, { 17, 4, 18, 0 }, { 18, 4, 19, 0 }, { 19, 4, 20, 0 }, { 20, 4, 21, 0 },
    { 21, 4, 22, 0 }, { 22, 4, 23, 0 }, { 23, 4, 24, 0 }, { 24, 4, 25, 0 }, { 25, 4, 26, 0 },
};

// ref: grcorneria.c grCn_803E1D38 (collision joint, GObj, joint): the Great Fox's two joints on its root; joints 0..2, 5..7
// are the Arwings' (GObjs 13..18, bare GObjs with no model in the file) and not placed here
static const Bind kCorneria[] = { { 3, 3, 0, 0 }, { 4, 3, 0, 0 }, { 0, 13, 0, 0 }, { 1, 14, 0, 0 }, { 2, 15, 0, 0 }, { 5, 16, 0, 0 },
                                  { 6, 17, 0, 0 }, { 7, 18, 0, 0 } };

static const Bind *binds(s32 kind, s32 *n)
{
    switch (kind) {
    case MELEE_GR_CORNERIA: *n = SM_ARRAY_COUNT(kCorneria); return kCorneria;
    case MELEE_GR_IZUMI: *n = SM_ARRAY_COUNT(kIzumi); return kIzumi;
    case MELEE_GR_STORY: *n = SM_ARRAY_COUNT(kStory); return kStory;
    case MELEE_GR_PSTADIUM: *n = SM_ARRAY_COUNT(kStadium); return kStadium;
    case MELEE_GR_LAST: *n = SM_ARRAY_COUNT(kLast); return kLast;
    case MELEE_GR_KONGO: *n = SM_ARRAY_COUNT(kKongo); return kKongo;
    case MELEE_GR_PURA: *n = SM_ARRAY_COUNT(kPura); return kPura;
    default: *n = 0; return NULL;
    }
}

// Chains baked besides the bound joints' (their animation ids follow the binds'): a GObj's joint under
// an animation set. Poke Floats: the balloon models' joints that place single vertices
// (grPu_803E6C0C: {vertex, GObj, joint}; the model's root stands where GObj 4's joint of its
// collision joint is, grPura_802125F0 / stageGObj2_GObjProc). Kongo Jungle: the floats' joint 2 (their
// position for grKongo_801D7F78) in each set they play.
typedef struct Extra { s16 vtx; s8 gobj; s8 jobj; s8 set; s8 coll; } Extra;   // coll: the GObj's collision joint
static const Extra kPuraVtx[] = {
    { 20, 2, 21, 0, 0 },   { 21, 2, 22, 0, 0 },   { 22, 2, 23, 0, 0 },   { 23, 2, 24, 0, 0 },   { 24, 2, 25, 0, 0 },
    { 25, 2, 26, 0, 0 },   { 26, 2, 27, 0, 0 },   { 39, 2, 28, 0, 0 },   { 284, 12, 21, 0, 9 }, { 285, 12, 23, 0, 9 },
    { 267, 12, 24, 0, 9 }, { 261, 12, 25, 0, 9 }, { 262, 12, 26, 0, 9 }, { 275, 12, 27, 0, 9 }, { 276, 12, 28, 0, 9 },
    { 277, 12, 29, 0, 9 }, { 269, 12, 30, 0, 9 }, { 270, 12, 31, 0, 9 }, { 272, 12, 32, 0, 9 }, { 286, 12, 33, 0, 9 },
    { 180, 8, 23, 0, 5 },  { 181, 8, 51, 0, 5 },  { 182, 8, 27, 0, 5 },  { 183, 8, 30, 0, 5 },  { 184, 8, 31, 0, 5 },
    { 513, 25, 10, 0, 24 }, { 514, 25, 13, 0, 24 }, { 520, 25, 16, 0, 24 }, { 521, 25, 19, 0, 24 }, { 522, 25, 22, 0, 24 },
    { 496, 25, 25, 0, 24 }, { 497, 25, 28, 0, 24 }, { 500, 25, 31, 0, 24 }, { 523, 25, 32, 0, 24 }, { 524, 25, 29, 0, 24 },
    { 527, 25, 26, 0, 24 }, { 528, 25, 23, 0, 24 }, { 525, 25, 20, 0, 24 }, { 526, 25, 17, 0, 24 }, { 494, 25, 14, 0, 24 },
    { 495, 25, 11, 0, 24 },
};
// ref: grkongo.c grKongo_801D7E78 (joint 2 of GObjs 1, 2, 7, 8, 9), grKongo_801D6198 (set 1: sinking)
static const Extra kKongoX[] = {
    { -1, 1, 2, 0, -1 }, { -1, 1, 2, 1, -1 }, { -1, 2, 2, 0, -1 }, { -1, 2, 2, 1, -1 },
    { -1, 7, 2, 0, -1 }, { -1, 8, 2, 0, -1 }, { -1, 9, 2, 0, -1 },
};
#define KG_X_FLOAT(map, set) ((map) == 1 ? (set) : (map) == 2 ? 2 + (set) : (map) + -3)   // kKongoX index
// ref: grgarden.c grGarden_80203250: the Klaptrap's joint 8 (its Yaku item's place) in animation set 0
static const Extra kGardenX[] = { { -1, 3, 8, 0, -1 } };
static const Extra *extras(s32 kind, s32 *n)
{
    switch (kind) {
    case MELEE_GR_GARDEN: *n = SM_ARRAY_COUNT(kGardenX); return kGardenX;
    case MELEE_GR_PURA: *n = SM_ARRAY_COUNT(kPuraVtx); return kPuraVtx;
    case MELEE_GR_KONGO: *n = SM_ARRAY_COUNT(kKongoX); return kKongoX;
    default: *n = 0; return NULL;
    }
}

bool melee_gr_vertex_placed(s32 kind, s32 vtx)
{
    if (kind != MELEE_GR_PURA) return false;
    for (s32 i = 0; i < SM_ARRAY_COUNT(kPuraVtx); i++)
        if (kPuraVtx[i].vtx == vtx) return true;
    return false;
}

// Pokemon Stadium: each form's map GObj and collision joints (grStadium_801D1840 fire: 1, 2;
// 801D1648 grass: 3; 801D1570 neutral: 4; 801D1720 rock: 5; 801D1A38 water: 7, the windmill 0 by
// its own flags).
static u32 ps_form_joints(s32 map)
{
    switch (map) {
    case 3: return (1u << 1) | (1u << 2);
    case 4: return 1u << 3;
    case 5: return 1u << 4;
    case 6: return 1u << 5;
    case 9: return 1u << 7;
    default: return 0;
    }
}
#define PS_MAIN_JOINT 6
#define PS_WINDMILL_JOINT 0

// --- the descriptor --------------------------------------------------------------------------

// Every stage has a descriptor (the trace export lists a static stage's bound joints too); the sim's
// logic sees it only for a stage that moves, so a static stage runs exactly as it always has.
static inline u32 gd(const u8 *d, int i) { return be_u32(d + 4 * i); }
static const u8 *gdesc_any(const World *w)
{
    DataAddr d = world_assets(w)->game_words[SM_GAME_MELEE][MELEE_WORD_STAGE];
    return d ? data_ptr(world_data(w, SM_GAME_MELEE), d) : NULL;
}
static const u8 *gdesc(const World *w)
{
    const u8 *d = gdesc_any(w);
    return d && melee_gr_moves((s32)gd(d, MELEE_GD_KIND)) ? d : NULL;
}
static inline f32 gdf(const u8 *d, int i) { return be_f32(d + 4 * i); }

static MeleeGrState *ground(World *w) { return (MeleeGrState *)w->stage.game; }

// --- HSD joints in the arena --------------------------------------------------------------------

// The map GObj's entry in a map_head (UnkStageDat_x8_t: joint +0, anim joints +4; 0x34 bytes).
static DataAddr gobj_entry(const DataArena *a, DataAddr map_head, s32 gobj)
{
    if (!map_head) return 0;
    const u8 *h = data_ptr(a, map_head);
    DataAddr ents = be_u32(h + 0x8);
    s32 n = be_s32(h + 0xC);
    if (!ents || gobj < 0 || gobj >= n) return 0;
    return ents + 0x34u * (u32)gobj;
}

typedef struct Chain {
    s32 n;                       // joints from the map's root (0) to the target (n - 1)
    DataAddr joint[MAX_CHAIN];   // HSD_Joint
    DataAddr anim[MAX_CHAIN];    // the matching HSD_AnimJoint of the GObj's animation set, or 0
    s16 idx[MAX_CHAIN];          // each one's depth-first index (Ground_801C3FA4's)
} Chain;

// Depth-first from `j` (with its animation tree `aj` alongside) to the joint numbered `target`,
// counting as Ground_801C3FA4 does (the map's root is 0; an instance's children are skipped).
static bool chain_walk(const DataArena *a, DataAddr j, DataAddr aj, s32 target, s32 *count, Chain *c, s32 depth)
{
    for (; j; j = be_u32(data_ptr(a, j) + 0xC), aj = aj ? be_u32(data_ptr(a, aj) + 0x4) : 0) {
        if (depth >= MAX_CHAIN) return false;
        c->joint[depth] = j;
        c->anim[depth] = aj;
        c->idx[depth] = (s16)*count;
        c->n = depth + 1;
        if ((*count)++ == target) return true;
        u32 flags = be_u32(data_ptr(a, j) + 0x4);
        DataAddr child = be_u32(data_ptr(a, j) + 0x8);
        if (child && !(flags & JOBJ_INSTANCE) &&
            chain_walk(a, child, aj ? be_u32(data_ptr(a, aj)) : 0, target, count, c, depth + 1))
            return true;
    }
    return false;
}

// The chain to joint `target` of a map GObj's entry, with the animation of set `set` alongside
// (grAnime_801C8138(gobj, map, set)).
static bool chain_find_set(const DataArena *a, DataAddr entry, s32 target, s32 set, Chain *c)
{
    memset(c, 0, sizeof *c);
    if (!entry) return false;
    const u8 *e = data_ptr(a, entry);
    DataAddr root = be_u32(e + 0x0), ajs = be_u32(e + 0x4);
    DataAddr aj = ajs ? be_u32(data_ptr(a, ajs + 4u * (u32)set)) : 0;
    s32 count = 0;
    return root && chain_walk(a, root, aj, target, &count, c, 0);
}
static bool chain_find(const DataArena *a, DataAddr entry, s32 target, Chain *c) { return chain_find_set(a, entry, target, 0, c); }

// The file (map_head) a bound joint's GObj lives in.
static DataAddr bind_map_head(const u8 *d, const Bind *b)
{
    return b->dat == 0 ? gd(d, MELEE_GD_MAPHEAD) : gd(d, MELEE_GD_EXTRA + b->dat - 1);
}

// --- the stage's own transforms -------------------------------------------------------------

// Per-frame overrides the stage logic puts on a chain: the GObj root's scale Y and translation Y
// (Pokemon Stadium's forms growing and shrinking) and translation X (Kongo Jungle's floats), and the
// target joint's translation Y (Fountain of Dreams' platforms) and rotation Z (the windmill); local
// rotations on any chain joint by its index (Kongo Jungle's planks and trees); or a root of its own
// with the map's root untranslated (a Poke Floats balloon model, grPura_802125F0: its root joint takes
// GObj 4's joint's transform, its first child's translation is cleared).
#define MAX_LOCALS 6
typedef struct Override {
    bool root_sy, root_ty, root_tx, ty, rz, uniform;   // uniform: the target's rest scale made uniform (its X)
    bool j0_tx;                                        // the map's first joint's translation X (the Klaptrap's lane)
    f32 root_sy_v, root_ty_v, root_tx_v, ty_v, rz_v, j0_tx_v;
    s32 nloc;
    MeleeGrLocal loc[MAX_LOCALS];
    const BonePose *root;
} Override;

static void bone_rest(const DataArena *a, DataAddr j, BonePose *b)
{
    const u8 *p = data_ptr(a, j);
    memset(b, 0, sizeof *b);
    b->r[0] = be_f32(p + 0x14);
    b->r[1] = be_f32(p + 0x18);
    b->r[2] = be_f32(p + 0x1C);
    b->s = v3(be_f32(p + 0x20), be_f32(p + 0x24), be_f32(p + 0x28));
    b->t = v3(be_f32(p + 0x2C), be_f32(p + 0x30), be_f32(p + 0x34));
    b->flags = (be_u32(p + 0x4) & MELEE_JOBJ_CLASSICAL_SCALE) ? MELEE_BONE_CLASSICAL : 0;
}

// The frame an AObj started at frame 0 with rate 1 shows after `n` HSD_JObjAnimAll steps (ref:
// aobj.c:HSD_AObjInterpretAnim: a loop rewinds to 0 by fmodf, otherwise it stops at the end).
static f32 aobj_frame(u32 n, f32 end, bool loop)
{
    f32 f = (f32)n;
    if (end <= 0.0F) return 0.0F;
    if (loop) {
        u32 e = (u32)end;
        if ((f32)e == end) return (f32)(n % e);
        while (f >= end) f -= end;
        return f;
    }
    return f < end ? f : end;
}

// The tracks of baked chain `bi` (they're stored in chain order).
static void clip_range(const Clip *clip, s32 bi, u16 *t0, u16 *t1)
{
    u16 lo = 0, hi = clip->ntracks;
    while (lo < hi) {
        u16 mid = (u16)((lo + hi) / 2);
        if ((s32)((clip->tracks[mid].joint & (u16)~TRACK_LOOP) / MAX_CHAIN) < bi) lo = (u16)(mid + 1);
        else hi = mid;
    }
    *t0 = lo;
    while (lo < clip->ntracks && (s32)((clip->tracks[lo].joint & (u16)~TRACK_LOOP) / MAX_CHAIN) == bi) lo++;
    *t1 = lo;
}

// World matrix of chain joint `upto` (the GObj's jobj) this frame: the GObj's root (the stage scale,
// Ground_GetStageGObj's get_jobj_inline), the chain's rest SRT, the baked animation (bind index
// `bi`) at `frame`, and the logic's overrides.
static void chain_mtx(const World *w, const DataArena *a, const Chain *c, s32 upto, f32 scale, const Override *o,
                      const Clip *clip, s32 bi, u32 frame, MeleeMtx *out)
{
    BonePose pose[MAX_CHAIN + 1];
    s16 parent[MAX_CHAIN + 1];
    (void)w;
    memset(&pose[0], 0, sizeof pose[0]);
    pose[0].s = v3(scale, scale, scale);
    if (o && o->root) pose[0] = *o->root;
    if (o && o->root_sy) pose[0].s.y = o->root_sy_v;
    if (o && o->root_ty) pose[0].t.y = o->root_ty_v;
    if (o && o->root_tx) pose[0].t.x = o->root_tx_v;
    parent[0] = -1;
    for (s32 k = 0; k <= upto; k++) {
        bone_rest(a, c->joint[k], &pose[k + 1]);
        parent[k + 1] = (s16)k;
    }
    if (o && o->root) pose[1].t = v3(0.0F, 0.0F, 0.0F);
    if (o && o->uniform) pose[upto + 1].s.y = pose[upto + 1].s.z = pose[upto + 1].s.x;
    if (clip) {
        u16 t0, t1;
        clip_range(clip, bi, &t0, &t1);
        for (u16 t = t0; t < t1; t++) {
            const AnimTrack *tr = &clip->tracks[t];
            u16 id = tr->joint & (u16)~TRACK_LOOP;
            if ((s32)(id % MAX_CHAIN) > upto) continue;
            f32 end = (f32)(tr->nseg - 1);
            f32 fr = aobj_frame(frame, end, (tr->joint & TRACK_LOOP) != 0);
            f32 v = anim_track_eval(tr, fr);
            BonePose *b = &pose[id % MAX_CHAIN + 1];
            switch (tr->channel) {
            case SM_CH_ROT_X: b->r[0] = v; break;
            case SM_CH_ROT_Y: b->r[1] = v; break;
            case SM_CH_ROT_Z: b->r[2] = v; break;
            case SM_CH_TRA_X: b->t.x = v; break;
            case SM_CH_TRA_Y: b->t.y = v; break;
            case SM_CH_TRA_Z: b->t.z = v; break;
            case SM_CH_SCA_X: b->s.x = v; break;
            case SM_CH_SCA_Y: b->s.y = v; break;
            case SM_CH_SCA_Z: b->s.z = v; break;
            default: break;
            }
        }
    }
    for (s32 i = 0; o && i < o->nloc; i++)
        for (s32 k = 0; k <= upto; k++) {
            if (c->idx[k] != o->loc[i].jobj) continue;
            if (o->loc[i].mask & MELEE_GR_LOCAL_RX) pose[k + 1].r[0] = o->loc[i].rx;
            if (o->loc[i].mask & MELEE_GR_LOCAL_RZ) pose[k + 1].r[2] = o->loc[i].rz;
        }
    if (o && o->j0_tx) pose[1].t.x = o->j0_tx_v;
    if (o && o->ty) pose[upto + 1].t.y = o->ty_v;
    if (o && o->rz) pose[upto + 1].r[2] = o->rz_v;
    Skeleton sk = { .njoints = (u16)(upto + 2), .parent = parent };
    MeleeMtx m[MAX_CHAIN + 1];
    mskel_world_all(&sk, pose, m);
    *out = m[upto + 1];
}

// Is chain joint `upto` hidden this frame (JOBJ_HIDDEN: its rest flags, then the BRANCH tracks down the
// chain, each setting or clearing it on its whole subtree, HSD_JObjAnimAll parent first)?
static bool chain_hidden(const DataArena *a, const Chain *c, s32 upto, const Clip *clip, s32 bi, u32 frame)
{
    bool hidden = (be_u32(data_ptr(a, c->joint[upto]) + 0x4) & JOBJ_HIDDEN) != 0;
    if (!clip) return hidden;
    u16 t0, t1;
    clip_range(clip, bi, &t0, &t1);
    s32 best = -1;
    for (u16 t = t0; t < t1; t++) {
        const AnimTrack *tr = &clip->tracks[t];
        s32 k = (s32)((tr->joint & (u16)~TRACK_LOOP) % MAX_CHAIN);
        if (tr->channel != CH_BRANCH || k > upto || k < best) continue;
        best = k;
        f32 fr = aobj_frame(frame, (f32)(tr->nseg - 1), (tr->joint & TRACK_LOOP) != 0);
        hidden = !(anim_track_eval(tr, fr) > 0.5F);
    }
    return hidden;
}

// A collision joint's StageObject transform from its GObj joint's matrix (mpLib_80055E9C): the
// vertices are placed from the dat's (stage-scaled) ones, so the matrix is divided by the scale.
// A matrix with equal diagonal scales is used as a scale and translation only, as the game does.
static void set_xf(StageObject *o, const MeleeMtx *mt, f32 scale)
{
    const f32(*m)[4] = mt->m;
    if (m[0][0] == m[1][1] && m[0][0] == m[2][2]) {
        f32 k = m[0][0] == scale ? 0.0F : m[0][0] / scale - 1.0F;
        o->lin[0] = k;
        o->lin[1] = 0.0F;
        o->lin[2] = 0.0F;
        o->lin[3] = k;
    } else {
        o->lin[0] = m[0][0] / scale - 1.0F;
        o->lin[1] = m[0][1] / scale;
        o->lin[2] = m[1][0] / scale;
        o->lin[3] = m[1][1] / scale - 1.0F;
    }
    Vec2 off = { m[0][3], m[1][3] };
    o->vel = (Vec2){ off.x - o->offset.x, off.y - o->offset.y };
    o->offset = off;
}

static inline f32 yaku_f(const World *w, u32 off)
{
    const u8 *d = gdesc(w);
    return be_f32(data_ptr(world_data(w, SM_GAME_MELEE), gd(d, MELEE_GD_YAKU)) + off);
}
static inline s32 yaku_i(const World *w, u32 off)
{
    const u8 *d = gdesc(w);
    return be_s32(data_ptr(world_data(w, SM_GAME_MELEE), gd(d, MELEE_GD_YAKU)) + off);
}

// --- RNG: the game's global HSD_Rand draws, by the function that makes them (meleesim feeds them) --

static s32 randi(World *w, const char *purpose, s32 n) { return n > 0 ? (s32)rng_gameplay(w, -1, purpose, (u32)n) : 0; }
static f32 randf(World *w, const char *purpose) { return (f32)rng_gameplay(w, -1, purpose, 65536u) / 65536.0F; }
// ref: gr/inlines.h rand_range / grpstadium.c randi_between_2
static s32 rand_range(World *w, const char *purpose, s32 a, s32 b)
{
    if (a > b) return b + randi(w, purpose, a - b);
    if (a < b) return a + randi(w, purpose, b - a);
    return a;
}

// --- joints on and off --------------------------------------------------------------------------

// mpJointListAdd / mpLib_80057BC0 (links change only at mpLib_800581DC / 80058560)
static void joint_set(World *w, s32 j, bool on)
{
    MeleeGrState *g = ground(w);
    if (on) g->joints_on |= 1u << j;
    else g->joints_on &= ~(1u << j);
    if (j < w->stage.nobjects) {
        if (on) w->stage.obj[j].flags &= ~(u32)SM_OBJ_OFF;
        else w->stage.obj[j].flags |= SM_OBJ_OFF;
    }
}
#define JOINT_ON(g, j) (((g)->joints_on >> (j)) & 1u)

// --- Fountain of Dreams (gr/grizumi.c) ----------------------------------------------------------

// yakumono_param (grIzumi_YakumonoParam)
enum { IZ_X0 = 0x0, IZ_X8 = 0x8, IZ_XC = 0xC, IZ_X18 = 0x18, IZ_X1C = 0x1C, IZ_X20 = 0x20, IZ_X24 = 0x24,
       IZ_X28 = 0x28, IZ_X2C = 0x2C, IZ_X30 = 0x30, IZ_X34 = 0x34, IZ_X38 = 0x38, IZ_X3C = 0x3C, IZ_X40 = 0x40,
       IZ_X44 = 0x44, IZ_X48 = 0x48, IZ_X4C = 0x4C, IZ_X50 = 0x50 };
#define IZ_RNG "izumi"   // grIzumi_801CC358's draws

// One pillar's frame (grIzumi_801CC358): p->ty is the platform's translation Y.
static void iz_pillar(World *w, MeleeIzPillar *p)
{
    bool moved = false;
    switch (p->state) {
    case 0:
        p->state = 1;
        p->timer = (s16)rand_range(w, IZ_RNG, (s32)yaku_f(w, IZ_X3C), (s32)yaku_f(w, IZ_X38));
        moved = true;
        break;
    case 1:
        if (p->timer-- < 0) {
            f32 x40 = yaku_f(w, IZ_X40), x44 = yaku_f(w, IZ_X44), x48 = yaku_f(w, IZ_X48);
            f32 f = randf(w, IZ_RNG) * (x40 + x44 + x48);
            f -= x40;
            if (f < 0.0F) {
                p->state = 2;
                p->target = -1.0F;
                break;
            }
            f -= x48;
            if (f < 0.0F) {
                f32 fff = randf(w, IZ_RNG);
                f32 ff = (yaku_f(w, IZ_X1C) - yaku_f(w, IZ_X18)) * fff + yaku_f(w, IZ_X18);
                p->state = 2;
                if (p->height < p->home) {
                    if (randf(w, IZ_RNG) < yaku_f(w, IZ_X30)) p->target -= ff;
                    else p->target += ff;
                } else if (p->height > p->home) {
                    if (randf(w, IZ_RNG) < yaku_f(w, IZ_X34)) p->target += ff;
                    else p->target -= ff;
                } else {
                    if (randf(w, IZ_RNG) < 0.5F) p->target += ff;
                    else p->target -= ff;
                }
                if (p->target > yaku_f(w, IZ_X20)) p->target = yaku_f(w, IZ_X20);
                else if (p->target < yaku_f(w, IZ_X24)) p->target = yaku_f(w, IZ_X24);
            } else {
                p->timer = (s16)rand_range(w, IZ_RNG, (s32)yaku_f(w, IZ_X3C), (s32)yaku_f(w, IZ_X38));
            }
        }
        break;
    case 2: {
        f32 f = p->target - p->height;
        if (f > 0.0F) {
            if (f < yaku_f(w, IZ_X28)) {
                p->height = p->target;
                p->state = 0;
            } else {
                p->height += yaku_f(w, IZ_X28);
            }
        } else if (f < 0.0F) {
            if (-f < yaku_f(w, IZ_X2C)) {
                p->height = p->target;
                p->state = p->height < yaku_f(w, IZ_X24) ? 3 : 0;
            } else {
                p->height -= yaku_f(w, IZ_X2C);
            }
        } else {
            p->state = 0;
        }
        moved = true;
        break;
    }
    case 3:
        // Sink under the water: the pillar hides and the platform goes to the pillar's root, less 1
        p->state = 4;
        p->timer = (s16)rand_range(w, IZ_RNG, (s32)yaku_f(w, IZ_X50), (s32)yaku_f(w, IZ_X4C));
        p->ty = p->root_y + -1.0F;
        break;
    case 4:
        if (p->timer-- < 0) {
            p->state = 2;
            p->target = p->home;
            moved = true;
        }
        break;
    }
    if (moved) p->ty = p->height;
}

// --- Pokemon Stadium (gr/grpstadium.c) ----------------------------------------------------------

// yakumono_param (grPStadium_YakumonoParam): s32 durations
enum { PS_X0 = 0x0, PS_X4 = 0x4, PS_X8 = 0x8, PS_XC = 0xC, PS_X10 = 0x10, PS_X14 = 0x14, PS_X18 = 0x18 };
// Frames the form's file takes to load (state 1). The game waits for the disc (lbFile_80016580);
// Dolphin's traces show 11 or 12 frames. meleesim feeds the traced count ("stage.ps_load").
#define PS_LOAD_FRAMES 11
#define PS_LINE_A 0x55   // the pit's walls under the main stage's inner ends, on while a form is swapped
#define PS_LINE_B 0x6F

static void ps_lines(World *w, bool on)
{
    const u8 *d = gdesc(w);
    s32 o = (s32)gd(d, MELEE_GD_LINE_OBJ);
    if (o < 0 || o >= w->stage.nobjects) return;
    if (on) w->stage.obj[o].flags &= ~(u32)SM_OBJ_OFF;
    else w->stage.obj[o].flags |= SM_OBJ_OFF;
}

static void ps_form_on(World *w, s32 map, bool on)
{
    u32 js = ps_form_joints(map);
    for (s32 j = 0; j < MELEE_GR_JOINTS; j++)
        if (js & (1u << j)) joint_set(w, j, on);
    if (map == 9 && !on) joint_set(w, PS_WINDMILL_JOINT, false);   // grStadium_801D1D84: its sub GObjs go too
}

// mpLib_80058560 (and mpLib_800581DC for one pair): the second link sets now join the enabled joints
static void ps_relink(World *w)
{
    MeleeGrState *g = ground(w);
    g->relink = g->joints_on;
}

// grStadium_801D4548: the controller, at priority 4 before the forms' own procs
static void ps_controller(World *w)
{
    MeleeGrState *g = ground(w);
    MeleePsState *s = &g->u.ps;
    f32 scale = gdf(gdesc(w), MELEE_GD_SCALE);
    switch (s->state) {
    case 0:
        if (s->timer-- < 0) {
            s16 kind;
            if (s->kind == 5) {
                static const s16 kinds[] = { 3, 4, 6, 9 };
                do {
                    kind = kinds[randi(w, "ps", 4)];
                } while (s->prev2 == kind);
            } else {
                kind = 5;
            }
            s->prev2 = s->prev;
            s->prev = s->kind;
            s->kind = kind;
            if (kind == 5) {
                s->state = 2;
                return;
            }
            s->load = 0;
            s->state = 1;
            return;
        }
        break;
    case 1: {
        // waitLoad: the file is read (lbFile_80016580's callback) some frames later
        s32 frames = PS_LOAD_FRAMES;
        oracle(w, NULL, "stage.ps_load", &frames, sizeof frames);
        if (++s->load >= frames) s->state = 2;
        break;
    }
    case 2:
        s->timer = 0;
        s->state = 3;   // the display counts down (grStadium_801D2528)
        return;
    case 3:
        if (s->timer++ > yaku_i(w, PS_X10)) {
            if (s->cur == 9) s->water_b1 = 1;   // the leaving form's xC4_b1
            s->state = 4;
            s->timer = 0;
            return;
        }
        break;
    case 4: {
        f32 sy = s->cur_sy - scale * (0.95F / (f32)yaku_i(w, PS_X14));
        f32 min = 0.05F * scale;
        if (sy > min) {
            s->cur_sy = sy;
        } else {
            s->cur_sy = 0.05F;
            if (s->timer++ > yaku_i(w, PS_X18)) {
                // the new form's GObj (its init: Ground_InitMapColl, mpJointListAdd)
                s->next = s->kind;
                ps_form_on(w, s->next, true);
                if (s->next == 9) {
                    joint_set(w, PS_WINDMILL_JOINT, false);   // grStadium_801D1A38: mpLib_80057BC0(0)
                    s->water_b0 = s->water_b1 = 0;
                    s->windmill = 0.0F;
                }
                s->next_sy = min;
                s->next_ty = -10.0F;
                s->timer = 0;
                s->state = 5;
                ps_lines(w, true);
            }
        }
        return;
    }
    case 5: {
        s->timer++;
        s32 frame = s->timer, total = yaku_i(w, PS_X14);
        if (frame <= total) {
            s->next_sy = (0.95F * (f32)frame / (f32)total + 0.05F) * scale;
            s32 half = total / 2;
            s->next_ty = frame < half ? -10.0F * scale * (1.0F - ((f32)frame / (f32)half)) : 0.0F;
            s32 half2 = total / 2;
            s->cur_ty = frame > half2 ? -10.0F * scale * (1.0F - ((f32)(total - frame) / (f32)(total - half2))) : 0.0F;
        } else {
            s->next_sy = scale;
            s->next_ty = 0.0F;
            s->state = 6;
            ps_form_on(w, s->cur, false);   // Ground_801C4A08: its end callback disables its joints
            s->cur = s->next;
            s->cur_sy = s->next_sy;
            s->cur_ty = s->next_ty;
            s->next = 0;
        }
        return;
    }
    case 6:
        if (s->cur == 9) s->water_b0 = 1;   // the new form's xC4_b0
        ps_relink(w);
        if (s->kind == 5) {
            s->timer = rand_range(w, "ps", yaku_i(w, PS_X0), yaku_i(w, PS_X4));
            ps_lines(w, false);
        } else {
            s->timer = rand_range(w, "ps", yaku_i(w, PS_X8), yaku_i(w, PS_XC));
        }
        s->state = 0;
        break;
    }
}

// grStadium_801D1B48: the water form's own proc (after the controller's)
static void ps_water(World *w)
{
    MeleePsState *s = &ground(w)->u.ps;
    if (s->cur != 9 && s->next != 9) return;
    s->windmill += -0.5F * (3.14159265358979323846F / 180.0F);   // MTXDegToRad(-0.5F)
    if (s->water_b0) {
        s->water_b0 = 0;
        joint_set(w, PS_WINDMILL_JOINT, true);
    }
    if (s->water_b1) {
        s->water_b1 = 0;
        joint_set(w, PS_WINDMILL_JOINT, false);
    }
}

// --- Kongo Jungle (gr/grkongo.c) -------------------------------------------------------------------
//
// GObj 10 is the bridge over the falls: 15 planks hanging from it (grKg_803E188C: joints 8, 9, 10,
// 0x17..0x20, 7, 0x2D) swing about X, and each plank's floor line (0x28 + 2 i; 0x27 and 0x45 with the
// end ones) rises by 37.8 tan(-angle): collision joint 4's lines, which nothing else places. A fighter
// landing on the bridge kicks the plank under it (fn_801D7700). The trees at the bridge's ends (joints
// 0xB and 0x21) lean with planks 2 and 12, and their platforms (collision joints 2, 3, 5, 6, bound to
// joints 19, 22, 43, 44 below them) tilt when a tree jerks (grKongo_801D77E0). Every 1200..2400 frames
// something comes down the falls (grKongo_801D7BBC): a log to stand on (GObjs 1, 2: collision joints 0,
// 1) or one that only drifts by (7, 8, 9). The barrel cannon (GObj 5) and the Klaptrap / item events are
// left out (research/melee/divergences.toml melee.kongo.*); their rolls are still drawn.

// yakumono_param (grKongo_YakumonoParam)
enum { KG_X0 = 0x0, KG_X4 = 0x4, KG_X8 = 0x8, KG_X10 = 0x10, KG_X18 = 0x18, KG_X1C = 0x1C, KG_X88 = 0x88,
       KG_X8C = 0x8C, KG_X90 = 0x90, KG_X94 = 0x94, KG_X98 = 0x98, KG_X9C = 0x9C, KG_XA0 = 0xA0, KG_XA4 = 0xA4,
       KG_XA8 = 0xA8, KG_XAC = 0xAC, KG_XB0 = 0xB0, KG_XB4 = 0xB4, KG_XB8 = 0xB8 };
#define KG_RNG "kongo"
#define KG_BRIDGE_JOINT 4
#define KG_LINE0 0x27            // the bridge's first line; 0x45 its last
#define KG_LINES 31
static f32 deg(f32 d) { return d * 0.017453292F; }   // MTXDegToRad
// grKg_803E188C: the planks' joints and rest angles (unk0, unk8)
static const s16 kKgPlankJoint[MELEE_KG_PLANKS] = { 8, 9, 10, 0x17, 0x18, 0x19, 0x1A, 0x1B, 0x1C, 0x1D, 0x1E, 0x1F, 0x20, 7, 0x2D };
static const f32 kKgPlankRest[MELEE_KG_PLANKS] = { 0.06981317F, 0.0F, -0.05235988F, -0.10471976F, -0.13962634F,
                                                   -0.15707964F, -0.20943952F, -0.23561944F, -0.18325958F, -0.1308997F,
                                                   -0.07853982F, -0.02617994F, 0.0F, 0.05235988F, 0.10471976F };
#define KG_TREE_L 0xB
#define KG_TREE_R 0x21

static f32 clamp_sym(f32 v, f32 lim) { return v > lim ? lim : v < -lim ? -lim : v; }   // Ground_ClampSymmetric
static f32 absf(f32 v) { return v < 0.0F ? -v : v; }

// grKongo_801D6AFC: the planks' swing
static void kg_planks(World *w, MeleeKgState *k)
{
    f32 lim = deg(yaku_f(w, KG_X94));
    for (s32 i = 0; i < MELEE_KG_PLANKS; i++) {
        f32 a = k->plank[i][0] - kKgPlankRest[i], b = a > lim ? -lim : a < -lim ? lim : 0.0F;
        k->plank[i][1] = 0.99F * (b + k->plank[i][1]);   // rad_compare_b (a double product in the game)
    }
    for (s32 i = 0; i < MELEE_KG_PLANKS; i++) k->plank[i][1] = clamp_sym(k->plank[i][1], deg(yaku_f(w, KG_X98)));
    for (s32 i = 0; i < MELEE_KG_PLANKS; i++) {
        k->plank[i][0] += k->plank[i][1];
        k->plank[i][0] = clamp_sym(k->plank[i][0], deg(yaku_f(w, KG_X90)));
    }
    f32 pull[MELEE_KG_PLANKS] = { 0 };
    f32 nl = deg(yaku_f(w, KG_X9C)), kc = yaku_f(w, KG_XA0);
    for (s32 i = 0; i < MELEE_KG_PLANKS; i++)
        for (s32 n = -1; n <= 1; n += 2) {
            if (i + n < 0 || i + n >= MELEE_KG_PLANKS) continue;
            f32 in = k->plank[i + n][0] - k->plank[i][0];
            if (in > nl) pull[i] += kc * (in - nl);
            else if (in < -nl) pull[i] += kc * (in + nl);
        }
    for (s32 i = 0; i < MELEE_KG_PLANKS; i++)
        if (pull[i] != 0.0F) k->plank[i][0] += pull[i];
}

// grKongo_801D7134 (after the swing): the lines' heights and the trees' lean
static void kg_bridge(World *w, MeleeKgState *k)
{
    kg_planks(w, k);
    for (s32 i = 0; i < MELEE_KG_PLANKS; i++) {
        f32 a = -k->plank[i][0];
        k->plank[i][2] = 37.8F * (melee_sinf(a) / melee_cosf(a));   // MSL tanf (a double product in the game)
    }
    for (s32 t = 0; t < 2; t++) {
        s32 i = t ? 12 : 2;
        k->rx[t] = k->plank[i][0] * (deg(yaku_f(w, KG_XA8)) / deg(yaku_f(w, KG_X90)) - 1.0F);
        // grKongo_calc_angle: the slope through the plank's neighbours
        f32 an = 0.7853982F * (0.5F * ((k->plank[i][2] - k->plank[i - 1][2]) / 6.0F + (k->plank[i + 1][2] - k->plank[i][2]) / 6.0F));
        an = clamp_sym(an, deg(yaku_f(w, KG_XAC)));
        f32 old = k->rz[t];
        k->rz[t] = an;
        if (absf(an - old) > deg(yaku_f(w, KG_XB0))) k->tilt[t][1] = -(an - old);
    }
}

// grKongo_801D77E0: the trees' platforms tilt back
static void kg_tilt(World *w, MeleeKgState *k)
{
    f32 st = deg(yaku_f(w, KG_XB4));
    for (s32 t = 0; t < 2; t++) {
        f32 *ang = &k->tilt[t][0], *vel = &k->tilt[t][1];
        if (*ang > 0.0F) *vel -= *vel > 0.0F ? st : st / 2.0F;
        else if (*ang < 0.0F) *vel += *vel < 0.0F ? st : st / 2.0F;
        *ang += *vel;
        f32 lim = 0.017453292F * (yaku_f(w, KG_XB8) - 0.017453292F * yaku_f(w, KG_XAC));
        if (*ang > lim) *ang = lim, *vel = 0.0F;
        else if (*ang < -lim) *ang = -lim, *vel = 0.0F;
        else if (absf(*ang) < st && absf(*vel) < st) *ang = *vel = 0.0F;
    }
}

// The locals the bridge's logic sets on GObj 10 (render side and the bound chains): the planks' X, the
// trees' X and Z, the platforms' Z (joints 0x13 and 0xD with the left tree's tilt, 0x2B and 0x28 with
// the right's).
static s32 kg_locals(const MeleeKgState *k, MeleeGrLocal *out, s32 max)
{
    s32 n = 0;
#define PUT(j, m, x, z) do { if (n < max) out[n++] = (MeleeGrLocal){ (s16)(j), (u8)(m), 0, (x), (z) }; } while (0)
    for (s32 i = 0; i < MELEE_KG_PLANKS; i++) PUT(kKgPlankJoint[i], MELEE_GR_LOCAL_RX, k->plank[i][0], 0.0F);
    PUT(KG_TREE_L, MELEE_GR_LOCAL_RX | MELEE_GR_LOCAL_RZ, k->rx[0], k->rz[0]);
    PUT(KG_TREE_R, MELEE_GR_LOCAL_RX | MELEE_GR_LOCAL_RZ, k->rx[1], k->rz[1]);
    PUT(0x13, MELEE_GR_LOCAL_RZ, 0.0F, k->tilt[0][0]);
    PUT(0xD, MELEE_GR_LOCAL_RZ, 0.0F, k->tilt[0][0]);
    PUT(0x2B, MELEE_GR_LOCAL_RZ, 0.0F, k->tilt[1][0]);
    PUT(0x28, MELEE_GR_LOCAL_RZ, 0.0F, k->tilt[1][0]);
#undef PUT
    return n;
}

static const Clip *stage_clip(const World *w);

// A float's chain (joint 2: grKongo_801D7E78; or its collision joint's) and its matrix at the float's
// animation frame now (its set's; a floating log holds the end of set 0).
static bool kg_float_mtx(const World *w, const MeleeKgFloat *f, bool coll, MeleeMtx *m)
{
    const u8 *d = gdesc(w);
    const DataArena *a = world_data(w, SM_GAME_MELEE);
    const MeleeGrState *g = melee_ground_c(w);
    s32 nb;
    const Bind *bs = binds(MELEE_GR_KONGO, &nb);
    s32 set = f->state == 2 ? 1 : 0;
    s32 bi, jobj;
    if (coll) {
        bi = KG_BIND_LOGS + (f->map == 1 ? 0 : 1);
        jobj = bs[bi].jobj;
        set = 0;
    } else {
        bi = nb + KG_X_FLOAT(f->map, set);
        jobj = 2;
    }
    Chain c;
    if (!chain_find_set(a, gobj_entry(a, gd(d, MELEE_GD_MAPHEAD), f->map), jobj, set, &c)) return false;
    Override o;
    memset(&o, 0, sizeof o);
    o.root_tx = true;
    o.root_tx_v = f->x;
    u32 fr = g->frame - f->t0;
    if (coll || (f->state == 1 && (f->map == 1 || f->map == 2))) fr = 0xFFFFFFu;   // held at the end of set 0
    chain_mtx(w, a, &c, c.n - 1, gdf(d, MELEE_GD_SCALE), &o, stage_clip(w), bi, fr, m);
    return true;
}

// The end frame of a float's set (its baked tracks' length; 0 none).
static u32 kg_float_end(const World *w, s32 map, s32 set)
{
    s32 nb;
    binds(MELEE_GR_KONGO, &nb);
    const Clip *clip = stage_clip(w);
    if (!clip) return 0;
    u16 t0, t1;
    clip_range(clip, nb + KG_X_FLOAT(map, set), &t0, &t1);
    u32 end = 0;
    for (u16 t = t0; t < t1; t++)
        if ((u32)(clip->tracks[t].nseg - 1) > end) end = (u32)(clip->tracks[t].nseg - 1);
    return end;
}

// grKongo_801D7F78: another float 100..150 behind this log and within 80 across sinks it
static bool kg_crowded(const World *w, const MeleeKgState *k, s32 me)
{
    MeleeMtx m1, m2;
    if (!kg_float_mtx(w, &k->f[me], false, &m1)) return false;
    for (s32 i = 0; i < MELEE_KG_FLOATS; i++) {
        if (i == me || !k->f[i].map || !kg_float_mtx(w, &k->f[i], false, &m2)) continue;
        f32 dz = m2.m[2][3] - m1.m[2][3];
        if (dz < -100.0F && dz > -150.0F) {
            f32 dx = m2.m[0][3] - m1.m[0][3];
            if (dx * dx < 6400.0F) return true;
        }
    }
    return false;
}

// A log's collision joint on (Ground_InitMapColl + Ground_UpdateMapColl + mpJointListAdd) or off
// (mpLib_80057BC0).
static void kg_log_joint(World *w, MeleeKgState *k, s32 me, bool on)
{
    MeleeKgFloat *f = &k->f[me];
    s32 j = f->map == 1 ? 0 : 1;
    if (on) {
        for (s32 i = 0; i < MELEE_KG_FLOATS; i++)
            if (k->f[i].map == f->map) k->f[i].owner = 0;
        f->owner = 1;
        MeleeMtx m;
        if (kg_float_mtx(w, f, true, &m)) set_xf(&w->stage.obj[j], &m, gdf(gdesc(w), MELEE_GD_SCALE));
        joint_set(w, j, true);
    } else if (f->owner) {
        // only the log that placed the joint last takes it away (melee.kongo.shared_log_joint)
        f->owner = 0;
        joint_set(w, j, false);
    }
}

// A float's proc: the logs' grKongo_801D6198, the others' grKongo_801D64BC
static void kg_float_step(World *w, MeleeKgState *k, s32 me)
{
    MeleeKgFloat *f = &k->f[me];
    u32 age = ground(w)->frame - f->t0;
    if (f->map != 1 && f->map != 2) {
        if (age >= kg_float_end(w, f->map, 0)) memset(f, 0, sizeof *f);
        return;
    }
    switch (f->state) {
    case 0:
        if (age >= kg_float_end(w, f->map, 0)) {
            f->state = 1;
            kg_log_joint(w, k, me, true);
        }
        break;
    case 1:
        f->age++;
        if (f->stood_prev == f->stood) f->stood = f->stood_prev = 0;
        else f->stood_prev = f->stood;
        if (f->stood > (s16)yaku_f(w, KG_X88) || f->age > (s16)yaku_f(w, KG_X8C) || kg_crowded(w, k, me)) {
            f->state = 2;
            f->t0 = ground(w)->frame;
            kg_log_joint(w, k, me, false);
        }
        break;
    case 2:
        if (age >= kg_float_end(w, f->map, 1)) memset(f, 0, sizeof *f);
        break;
    }
}

// grKongo_801D5340 for a float: grKongo_801D6074 (logs) / 801D637C (the others)
static void kg_float_make(World *w, MeleeKgState *k, s32 map)
{
    s32 me = -1;
    for (s32 i = 0; i < MELEE_KG_FLOATS && me < 0; i++)
        if (!k->f[i].map) me = i;
    f32 r = randf(w, map == 1 || map == 2 ? "kongo_log" : "kongo_float");   // grKongo_801D6074 / 801D637C
    if (me < 0) return;   // never in practice: a float lasts at most ~2300 frames
    MeleeKgFloat *f = &k->f[me];
    memset(f, 0, sizeof *f);
    f->map = (s8)map;
    f->t0 = ground(w)->frame;
    // the GObj ids the game compares as Gr_Kind_Test (1), Gr_Kind_Shrine (7), Gr_Kind_Zebes (8)
    f->x = map == 1 || map == 7 ? 45.0F * r + -15.0F : map == 8 ? 20.0F * r + -10.0F : 9.0F * r;
}

// grKongo_801D7BBC: what comes down the falls next (no items in a match here: the Box rolls are 0)
static void kg_spawner(World *w, MeleeKgState *k)
{
    if (k->timer > 0) k->timer--;
    if (k->timer != 0) return;   // -1 until GO
    f32 x8 = yaku_f(w, KG_X8), x10 = yaku_f(w, KG_X10), x18 = yaku_f(w, KG_X18);
    f32 roll = randf(w, KG_RNG) * (x10 * (1.0F - x18) + (x10 * x18 + (x8 + 0.0F)));
    k->timer = (s16)((yaku_f(w, KG_X4) - yaku_f(w, KG_X0)) * randf(w, KG_RNG) + yaku_f(w, KG_X0));
    s32 kind, map = 0;
    roll -= x8;
    if (roll < 0.0F) {
        kind = 1;
    } else {
        roll -= 0.0F;
        if (roll < 0.0F) {
            kind = 2;
        } else {
            roll -= x10 * x18;
            if (roll < 0.0F) {
                map = randi(w, KG_RNG, 2) != 0 ? 1 : 2;
                kind = 3;
            } else {
                roll -= x10 * (1.0F - x18);
                if (roll >= 0.0F) return;
                s32 r = randi(w, KG_RNG, 3);
                map = r == 0 ? 7 : r == 1 ? 8 : 9;
                kind = 3;
            }
        }
    }
    if (k->last == kind && randf(w, KG_RNG) > yaku_f(w, KG_X1C)) return;
    k->last = (s16)kind;
    // kinds 1 and 2 make GObj 11 (the Klaptrap and an item): left out
    if (kind == 3) kg_float_make(w, k, map);
}

// The bridge's lines (collision joint 4's dynamic lines, an object each): plank i's line and its
// vertices up by its height; a line between two planks slopes from one height to the other.
static void kg_lines(World *w, const MeleeKgState *k)
{
    const u8 *d = gdesc(w);
    const Stage *st = world_stage(w);
    s32 d0 = (s32)gd(d, MELEE_GD_DYN_START), dobj = (s32)gd(d, MELEE_GD_DYN_OBJ);
    for (s32 l = KG_LINE0; l < KG_LINE0 + KG_LINES; l++) {
        s32 m = l - KG_LINE0, i = (m - 1) / 2, ob = dobj + (l - d0);
        if (l < d0 || ob >= w->stage.nobjects) continue;
        f32 y0, y1;
        if (m == 0) y0 = y1 = k->plank[0][2];
        else if (m == KG_LINES - 1) y0 = y1 = k->plank[MELEE_KG_PLANKS - 1][2];
        else if (m & 1) y0 = y1 = k->plank[i][2];
        else y0 = k->plank[i][2], y1 = k->plank[i + 1][2];
        const StageLine *ln = &st->lines[l];
        Vec2 a0 = st->verts[ln->v0].pos, a1 = st->verts[ln->v0 + 1].pos;   // MapLine v0, v1
        StageObject *o = &w->stage.obj[ob];
        f32 kx = a1.x != a0.x ? (y1 - y0) / (a1.x - a0.x) : 0.0F;
        Vec2 off = { 0.0F, y0 - kx * a0.x };
        o->vel = (Vec2){ off.x - o->offset.x, off.y - o->offset.y };
        o->offset = off;
        o->lin[0] = o->lin[1] = o->lin[3] = 0.0F;
        o->lin[2] = kx;
    }
}

static void kg_init(World *w)
{
    MeleeKgState *k = &ground(w)->u.kg;
    memset(k, 0, sizeof *k);
    // grKongo_801D69B0: the planks at rest (their speeds kept from the last match on Kongo Jungle in the
    // game: zero here, melee.kongo.plank_speeds), a first swing (grKongo_801D7134 ignores its argument),
    // the tilt reset (801D77E0(gobj, 1)); the spawner waits for GO (xE4 -1)
    for (s32 i = 0; i < MELEE_KG_PLANKS; i++) k->plank[i][0] = kKgPlankRest[i];
    kg_bridge(w, k);
    memset(k->tilt, 0, sizeof k->tilt);
    k->timer = k->last = -1;
    joint_set(w, 0, false);   // grKongo_801D523C: mpLib_80057BC0(0), (1): the logs' joints wait for a log
    joint_set(w, 1, false);
}

static void kg_step(World *w)
{
    MeleeGrState *g = ground(w);
    MeleeKgState *k = &g->u.kg;
    // GO (Ground_801C10B8's fn_801D542C): the bridge reacts to landings and the spawner starts
    if (!g->hold && !k->live) {
        k->live = 1;
        f32 r = randf(w, "kongo_go");   // fn_801D542C
        k->timer = (s16)((yaku_f(w, KG_X4) - yaku_f(w, KG_X0)) * r + yaku_f(w, KG_X0));
    }
    kg_bridge(w, k);   // GObj 10's proc: grKongo_801D557C
    kg_tilt(w, k);
    kg_spawner(w, k);
    for (s32 i = 0; i < MELEE_KG_FLOATS; i++)   // the floats' procs, after GObj 10's
        if (k->f[i].map) kg_float_step(w, k, i);
}

// --- Corneria (gr/grcorneria.c) --------------------------------------------------------------------
//
// The Great Fox (map GObj 3) is the stage's one moving part in a match without Arwings: its root's translation is
// base (0, 250) plus an offset that random-walks after GO (grCorneria_801DD9A8 -> grCorneria_801E1970), and the collision
// joints 3 (the hull) and 4 (a short platform) follow it. The Arwings' platforms (joints 0..2, 5..7) are never switched on
// (mpLib_80057BC0 at load); the cannons, the Arwings and the Star Fox talk are left out (research/melee/divergences.toml
// melee.corneria.*).
enum { CN_X0 = 0x0, CN_X4 = 0x4, CN_X8 = 0x8, CN_XC = 0xC, CN_X10 = 0x10, CN_X14 = 0x14 };

static void cn_cannons_init(World *w, MeleeCnState *c);
static void cn_arwing_place(World *w);
static void obj_on(StageObject *o, bool on);
struct Bind;
static bool bind_override(const World *w, const struct Bind *b, Override *o);

static void cn_init(World *w)
{
    MeleeCnState *c = &ground(w)->u.cn;
    memset(c, 0, sizeof *c);
    c->bg[0].id = 8;   // grCorneria_801DD478 (GO) makes GObj 8 first; the city starts at x 0
    c->nbg = 1;
    // grCorneria_801DD350: mpLib_80057BC0 on the joints of the Arwings
    for (s32 j = 0; j < 8; j++)
        if (j != 3 && j != 4) joint_set(w, j, false);
    cn_cannons_init(w, &ground(w)->u.cn);
    // grCorneria_801DCCFC: the first flyby's countdown (x3C..x40; equal here, no draw)
    ground(w)->u.cn.aw_next = rand_range(w, "corneria_arwing_init0", (s32)yaku_f(w, 0x40), (s32)yaku_f(w, 0x3C));
}

// ref: grcorneria.c grCorneria_801E1970
static void cn_drift(World *w, MeleeCnState *c)
{
    if (c->timer <= 0) {
        f32 r = randf(w, "corneria_walk");
        c->timer = (s32)((yaku_f(w, CN_X4) - yaku_f(w, CN_X0)) * r + yaku_f(w, CN_X0));
        r = randf(w, "corneria_walk");
        c->acc[0] = yaku_f(w, CN_X8) * (2.0F * (r - 0.5F));
        r = randf(w, "corneria_walk");
        c->acc[1] = yaku_f(w, CN_X8) * (2.0F * (r - 0.5F));
    }
    c->timer--;
    c->vel[0] += c->acc[0];
    c->vel[1] += c->acc[1];
    f32 vmax = yaku_f(w, CN_XC);
    for (int i = 0; i < 2; i++) c->vel[i] = clamp_sym(c->vel[i], vmax);
    c->off[0] += c->vel[0];
    c->off[1] += c->vel[1];
    if (c->off[0] > yaku_f(w, CN_X10)) c->acc[0] = -yaku_f(w, CN_X8);
    else if (c->off[0] < -yaku_f(w, CN_X10)) c->acc[0] = yaku_f(w, CN_X8);
    if (c->off[1] > yaku_f(w, CN_X14)) c->acc[1] = -yaku_f(w, CN_X8);
    else if (c->off[1] < -yaku_f(w, CN_X14)) c->acc[1] = yaku_f(w, CN_X8);
}

// The background pieces' widths (3200 for the city and the forest, 4800 for the ocean, times the stage scale) and what comes
// after each: ref: grCorneria_801E03C8
static f32 cn_bg_width(const World *w, s32 id) { return (id == 4 ? 4800.0F : 3200.0F) * gdf(gdesc(w), MELEE_GD_SCALE); }
static s32 cn_bg_next(s32 id) { return id == 8 ? 9 : id == 9 ? 4 : 8; }

static void cn_bg(World *w, MeleeCnState *c)
{
    f32 speed = yaku_f(w, 0x88);   // x88
    for (s32 i = 0; i < c->nbg; i++) {
        c->bg[i].x += speed;   // HSD_JObjAddTranslationX
        f32 half = cn_bg_width(w, c->bg[i].id) / 2.0F;
        if (!c->bg[i].spawned) {
            if (c->bg[i].x >= half - 1400.0F) {
                s32 nid = cn_bg_next(c->bg[i].id);
                if (c->nbg < 4) {
                    c->bg[c->nbg].id = (s16)nid;
                    c->bg[c->nbg].x = c->bg[i].x - (half + cn_bg_width(w, nid) / 2.0F);
                    c->bg[c->nbg].spawned = 0;
                    c->nbg++;
                }
                c->bg[i].spawned = 1;
            }
        } else if (c->bg[i].x >= half + 1400.0F) {   // Ground_801C4A08: gone
            memmove(&c->bg[i], &c->bg[i + 1], (size_t)(c->nbg - i - 1) * sizeof c->bg[0]);
            c->nbg--;
            i--;
        }
    }
}

// --- the laser cannons (grCorneria_801E1348) ---------------------------------------------------------------------------------
//
// Two Yaku items (grMaterial_801C8CFC, GObj 3's joints 2 and 3) are the cannons: in state 2 the stage file's own script turns their
// damage hitboxes on along the barrels, and their hurtbox (a capsule 4..16 out along the joint's X, radius 4: grMaterial_801C8DE0)
// takes the fighters' hits unless the stage made them invulnerable (grMaterial_801C8E28; E08 makes them vulnerable again).

#define CN_JOINT_L 2   // the left cannon (z +9 in the ship's frame), fired from on odd shots
#define CN_JOINT_R 3

static Vec3 cn_root_point(const World *w, s32 joint, Vec3 off)
{
    const u8 *d = gdesc(w);
    const DataArena *a = world_data(w, SM_GAME_MELEE);
    Chain c;
    if (!chain_find(a, gobj_entry(a, gd(d, MELEE_GD_MAPHEAD), 3), joint, &c)) return off;
    Override o;
    static const s8 none[4] = { 0, 3, 0, 0 };   // (a Bind: the joint, the GObj, its joint, the file)
    bind_override(w, (const struct Bind *)none, &o);
    MeleeMtx m;
    chain_mtx(w, a, &c, c.n - 1, gdf(d, MELEE_GD_SCALE), &o, NULL, -1, 0, &m);
    return mskel_mtx_point(&m, off);
}

// lb_8000B1CC(GObj 3's root, offset): a point of the ship's frame in the world (the lasers' firing offsets)
Vec3 melee_ground_corneria_root_point(const World *w, Vec3 off) { return cn_root_point(w, 0, off); }

static Entity *cn_item(World *w, u32 h)
{
    Entity *it = h ? world_entity(w, (EntityHandle)(h - 1)) : NULL;
    return it && it->kind == SM_KIND_ARTICLE ? it : NULL;
}

// Item_80268E5C(cannon, state, ITEM_ANIM_UPDATE): 2 plays the stage's damage script, 0 nothing
static void cn_cannon_state(World *w, MeleeCnState *c, s32 state)
{
    ScriptId sc = (ScriptId)gd(gdesc(w), MELEE_GD_YAKU_SCRIPT);
    for (s32 i = 0; i < 2; i++) {
        Entity *it = cn_item(w, c->cn_item[i]);
        if (it) melee_item_stage_state(w, it, state, state == 2 ? sc : 0);
    }
}

// grMaterial_801C8E08 (vulnerable) / 801C8E28 (invulnerable): xD0C 0 / 2
static void cn_cannon_hurt(World *w, MeleeCnState *c, bool vulnerable)
{
    for (s32 i = 0; i < 2; i++) {
        Entity *it = cn_item(w, c->cn_item[i]);
        if (it) melee_item(it)->intangible = vulnerable ? 0 : 1;
    }
}

// the items ride their joints (it_2E6A_UnkMotion19_Phys: Item.pos = the joint's world position)
static void cn_cannon_follow(World *w, MeleeCnState *c)
{
    for (s32 i = 0; i < 2; i++) {
        Entity *it = cn_item(w, c->cn_item[i]);
        if (it) it->posture.pos = cn_root_point(w, i == 0 ? CN_JOINT_L : CN_JOINT_R, v3(0.0F, 0.0F, 0.0F));
    }
}

// ref: grCorneria_801DD674: the cannons' items (the left in state 0, the right in state 2: its arg2) and their hurtboxes
static void cn_cannons_init(World *w, MeleeCnState *c)
{
    for (s32 i = 0; i < 2; i++) {
        Entity *it = melee_item_stage_spawn(w, cn_root_point(w, i == 0 ? CN_JOINT_L : CN_JOINT_R, v3(0.0F, 0.0F, 0.0F)));
        if (!it) continue;
        melee_item(it)->article = MELEE_ART_CANNON;   // the hurtbox of grMaterial_801C8DE0 (melee_itemhit.c)
        melee_item_init_hurt(w, it);
        c->cn_item[i] = (u32)entity_handle(w, it) + 1;
        if (i == 1) melee_item_stage_state(w, it, 2, (ScriptId)gd(gdesc(w), MELEE_GD_YAKU_SCRIPT));
        else melee_item_stage_state(w, it, 0, 0);
    }
    c->cn_state = 0;
    c->cn_wait = c->cn_shots = c->cn_gap = 0;
    c->cn_hp = 0.0F;
}

// ref: grcorneria.c:fn_801E12D4 (the cannons' damage callback)
void melee_ground_cannon_damage(World *w, f32 damage)
{
    const u8 *d = gdesc(w);
    if (!d || gd(d, MELEE_GD_KIND) != MELEE_GR_CORNERIA) return;
    MeleeCnState *c = &ground(w)->u.cn;
    c->cn_hp += damage;
    if (c->cn_hp >= yaku_f(w, 0x38)) {
        c->cn_state = 4;
        cn_cannon_hurt(w, c, false);
    }
}

// ref: grcorneria.c:grCorneria_801E1348
static void cn_cannons(World *w, MeleeCnState *c)
{
    switch (c->cn_state) {
    case 0:
        if (c->cn_gap == 0) {
            if (randf(w, "corneria_cannon") <= yaku_f(w, 0x24)) {   // the heavy volley: one shot
                c->cn_type = 0;
                c->cn_shots = 1;
                c->cn_wait = (s32)yaku_f(w, 0x28);
                melee_sfx_stage(w, 0x55739);
            } else {                                                // the light one: a run of shots
                s32 n = rand_range(w, "corneria_cannon", (s32)yaku_f(w, 0x34), (s32)yaku_f(w, 0x30));
                c->cn_type = 1;
                c->cn_shots = (s8)n;
                c->cn_wait = (s32)yaku_f(w, 0x2C);
                melee_sfx_stage(w, 0x5573A);
            }
            // (grLib_801C9808(0xBC) on both barrels: the charge's particles: melee.corneria.presentation)
            cn_cannon_state(w, c, 2);
            cn_cannon_hurt(w, c, false);   // grMaterial_801C8E28
            c->cn_state = 1;
            return;
        }
        c->cn_gap--;
        return;
    case 1:
        if (c->cn_wait == 0) {
            cn_cannon_state(w, c, 0);
            c->cn_wait = (s32)yaku_f(w, 0x20);
            c->cn_state = 2;
            return;
        }
        c->cn_wait--;
        return;
    case 2: {
        // a fighter at the cannon's height (within 10) ends the wait
        Vec3 cp = cn_root_point(w, CN_JOINT_L, v3(0.0F, 0.0F, 0.0F));
        bool found = false;
        for (s32 i = 0; i < w->nentities && !found; i++) {
            const Entity *f = &w->entities[i];
            if (f->kind != SM_KIND_FIGHTER || f->game != SM_GAME_MELEE) continue;
            f32 dy = cp.y - f->posture.pos.y;
            found = (dy < 0.0F ? -dy : dy) <= 10.0F;
        }
        if (found) c->cn_wait = 0;
        if (c->cn_wait == 0) {
            c->cn_state = 3;
            cn_cannon_hurt(w, c, true);   // grMaterial_801C8E08
            return;
        }
        c->cn_wait--;
        return;
    }
    case 3:
        if (c->cn_shots != 0) {
            if (c->cn_gap == 0) {
                // the shot: from the ship's frame at (20 + grCn_803E1F70[1].x, 2 + .y, +-9), alternating the barrels
                static const f32 kP1x = -200.81F, kP1y = -20.1F;
                Vec3 off = v3(20.0F + kP1x, 2.0F + kP1y, c->cn_side != 0 ? 9.0F : -9.0F);
                // (grLib_801C9808(0xC0, the barrel's joint): the muzzle flash)
                melee_gr_cn_laser_spawn(w, off, c->cn_type);
                melee_sfx_stage(w, 0x55735);
                c->cn_side ^= 1;
                c->cn_gap = 10;
                c->cn_shots--;
                return;
            }
            c->cn_gap--;
            return;
        }
        {
            s32 range = (s32)yaku_f(w, 0x18);
            c->cn_gap = (s32)(yaku_f(w, 0x1C) + (f32)(range != 0 ? randi(w, "corneria_cannon", range) : 0));
        }
        c->cn_wait = 0;
        c->cn_state = 0;
        return;
    case 4:   // shot down: the guns explode (0xE3 on both joints), the quake, 0x76, the hull's gun joint (collision joint 4) goes
        melee_sfx_stage(w, 0x76);
        {
            Entity *key = cn_item(w, c->cn_item[0]);   // (the event's entity only keys it: the quake is the stage's own)
            if (key) melee_gfx_quake(w, key, 4);   // Camera_RequestQuake(QuakeKind_Large, the ship's centre)
        }
        // (JObj 6 hidden, 5 shown: the guns' model, render side; the explosions 0xE3: melee.corneria.presentation)
        joint_set(w, 4, false);   // mpLib_80057BC0(4)
        c->cn_state = 5;
        return;
    default:
        return;
    }
}

// --- the Arwings (grcorneria.c) ---------------------------------------------------------------------------------------------
//
// grCorneria_801DCE1C schedules a flyby: the countdown (yakumono_param x3C..x40 after GO), then a type (1..9 pass through the play field
// and carry a platform, 10..13 stay far behind it) and a group. One Arwing at a time (a versus match has one slot):
//  - map GObj 1 is its path: an animation set of a five-joint chain (the type's, kAwSet) whose joint 4 is where the Arwing is (x -z of
//    it, y, depth x), its root riding the ship's height and joint 1 dropped by 349; it ends when the animation does;
//  - map GObj 2 (group 4: GObj 10) is the Arwing itself: the position from the path, a maneuver every x68 frames (a roll: an animation
//    of its joint 1), its guns (joints 5..7), its dice for firing (a flyby's lasers);
//  - map GObjs 13..16 are a near Arwing's platform (collision joints 0, 1, 2, 5 by group): under it while it is in the play field
//    wings-level, gone when it isn't.
// Procs per frame, in the order the game runs them (the GObjs' creation order): the path, the Arwing, the platform.
// Not here: the lasers' items (melee.corneria.arwings), the models' look and the muzzle effects.

static const s8 kAwSet[14] = { -1, 0, 1, 2, 3, 4, 5, 6, 6, 6, 7, 8, 9, 10 };   // ref: grCn_803E2030: the path set of each type
static const s8 kAwJoint[5] = { 0, 0, 1, 2, 5 };                                 // ref: grCn_803E2190: the platform's collision joint by group
static const s8 kAwMan[6][2] = { { -1, -1 }, { 1, 0 }, { 2, 2 }, { 4, 4 }, { 5, 5 }, { -1, -1 } };   // ref: grCn_803E214C: the maneuvers' sets
static Vec3 aw_off(s32 type)   // ref: lbl_803E2068: what the path point is moved by, by type
{
    switch (type) {
    case 7: return v3(-40.0F, 10.0F, 0.0F);
    case 8: return v3(15.0F, 5.0F, 0.0F);
    case 9: return v3(190.0F, -10.0F, 0.0F);
    default: return v3(0.0F, 0.0F, 0.0F);
    }
}

// The kind of background piece at x (grCorneria_801E0A74): 8 the city, 9 the forest, 4 the ocean, or -1
static s32 aw_bg_kind(const World *w, f32 x)
{
    f32 sc = gdf(gdesc(w), MELEE_GD_SCALE);
    static const s8 order[3] = { 8, 9, 4 };
    for (s32 k = 0; k < 3; k++) {
        f32 px;
        if (!melee_ground_corneria_bg(w, order[k], &px)) continue;
        f32 half = (order[k] == 4 ? 4800.0F : 3200.0F) * sc / 2.0F;
        if (x > px - half && x < px + half) return order[k];
    }
    return -1;
}

// grCn_CheckFar: 1 unless the piece over the ship and the one 300 behind it are both the forest or the ocean
static bool aw_far(const World *w, f32 x)
{
    s32 k = aw_bg_kind(w, x);
    if (k == 4 || k == 9) {
        k = aw_bg_kind(w, x - 300.0F);
        if (k == 4 || k == 9) return false;
    }
    return true;
}

// An animation set's tracks of one AnimJoint at `frame` laid over a joint's pose (as melee_gr_cn_items.c's anim_pose)
static void aw_overlay(const DataArena *a, DataAddr aj, f32 frame, BonePose *p)
{
    DataAddr ad = be_u32(data_ptr(a, aj) + 8);
    if (!ad) return;
    const u8 *ao = data_ptr(a, ad);
    f32 end = be_f32(ao + 4);
    f32 fr = frame > end ? end : frame;
    for (DataAddr fo = be_u32(ao + 8); fo; fo = be_u32(data_ptr(a, fo))) {
        f32 v = 0.0F;
        if (!melee_fobj_eval(a, fo, fr, &v)) continue;
        switch (data_ptr(a, fo)[0xC]) {
        case 1: p->r[0] = v; break;
        case 2: p->r[1] = v; break;
        case 3: p->r[2] = v; break;
        case 5: p->t.x = v; break;
        case 6: p->t.y = v; break;
        case 7: p->t.z = v; break;
        case 8: p->s.x = v; break;
        case 9: p->s.y = v; break;
        case 10: p->s.z = v; break;
        default: break;
        }
    }
}

// The end frame of an animation set of a map GObj (its first AnimJoint with an AObj)
static f32 aw_set_end(const DataArena *a, DataAddr entry, s32 set)
{
    const u8 *e = data_ptr(a, entry);
    DataAddr ajs = be_u32(e + 4);
    DataAddr aj = ajs ? be_u32(data_ptr(a, ajs + 4u * (u32)set)) : 0;
    for (s32 guard = 0; aj && guard < 64; guard++) {
        DataAddr ad = be_u32(data_ptr(a, aj) + 8);
        if (ad) return be_f32(data_ptr(a, ad) + 4);
        DataAddr ch = be_u32(data_ptr(a, aj));
        aj = ch ? ch : be_u32(data_ptr(a, aj) + 4);
    }
    return 0.0F;
}

// The world matrix of joint `joint` of map GObj `gobj` under its animation set at `frame`, the GObj's outer joint scaled s and
// translated t; `j1_dy` is added to joint 1's translation Y (the path's -349)
static bool aw_chain(const World *w, s32 gobj, s32 set, f32 frame, Vec3 s, Vec3 t, Vec3 rot, f32 j1_dy, f32 j1_rz, s32 joint, MeleeMtx *out)
{
    const u8 *d = gdesc(w);
    const DataArena *a = world_data(w, SM_GAME_MELEE);
    Chain c;
    if (!chain_find_set(a, gobj_entry(a, gd(d, MELEE_GD_MAPHEAD), gobj), joint, set, &c)) return false;
    BonePose pose[MAX_CHAIN + 1];
    s16 parent[MAX_CHAIN + 1];
    memset(&pose[0], 0, sizeof pose[0]);
    pose[0].s = s;
    pose[0].t = t;
    pose[0].r[0] = rot.x, pose[0].r[1] = rot.y, pose[0].r[2] = rot.z;
    parent[0] = -1;
    for (s32 k = 0; k < c.n; k++) {
        bone_rest(a, c.joint[k], &pose[k + 1]);
        parent[k + 1] = (s16)k;
        if (c.anim[k] && frame >= 0.0F) aw_overlay(a, c.anim[k], frame, &pose[k + 1]);
        if (c.idx[k] == 1) pose[k + 1].t.y += j1_dy, pose[k + 1].r[2] = j1_rz != 0.0F ? j1_rz : pose[k + 1].r[2];
    }
    Skeleton sk = { .njoints = (u16)(c.n + 1), .parent = parent };
    MeleeMtx m[MAX_CHAIN + 1];
    mskel_world_all(&sk, pose, m);
    *out = m[c.n];
    return true;
}

// The path's joint 4 at `frame` of the type's set, the root riding the ship's height and joint 1 dropped by 349 (tweak), or the pose
// the animation alone gives (the Arwing's first frame reads it before the controller has run)
#define AW_END_OFS 0.0F   // (grAnime_801C83D0: the path has ended at its end frame; Dolphin: the platform goes 750 frames after it came, set 1)
static Vec3 aw_path_at(const World *w, const MeleeCnState *c, f32 frame, bool j1_drop)
{
    f32 sc = gdf(gdesc(w), MELEE_GD_SCALE);
    MeleeMtx m;
    if (!aw_chain(w, 1, kAwSet[c->aw_type], frame, v3(sc * yaku_f(w, 0x70), sc, sc), v3(0.0F, MELEE_CN_BASE_Y + c->off[1], 0.0F),
                  v3(0.0F, 0.0F, 0.0F), j1_drop ? -349.0F : 0.0F, 0.0F, 4, &m))
        return v3(0.0F, 0.0F, 0.0F);
    return v3(m.m[0][3], m.m[1][3], m.m[2][3]);
}

// joint 1's Z rotation of the Arwing's model (GObj 2, group 4's GObj 10) in a maneuver's animation set at `frame`: the roll
static f32 aw_roll_at(const World *w, s32 group, s32 set, f32 frame)
{
    const u8 *d = gdesc(w);
    const DataArena *a = world_data(w, SM_GAME_MELEE);
    Chain c;
    if (set < 0 || !chain_find_set(a, gobj_entry(a, gd(d, MELEE_GD_MAPHEAD), group == 4 ? 10 : 2), 1, set, &c)) return 0.0F;
    for (s32 k = 0; k < c.n; k++) {
        if (c.idx[k] != 1 || !c.anim[k]) continue;
        DataAddr ad = be_u32(data_ptr(a, c.anim[k]) + 8);
        if (!ad) return 0.0F;
        const u8 *ao = data_ptr(a, ad);
        f32 end = be_f32(ao + 4), fr = frame > end ? end : frame;
        for (DataAddr fo = be_u32(ao + 8); fo; fo = be_u32(data_ptr(a, fo))) {
            f32 v;
            if (data_ptr(a, fo)[0xC] == 3 && melee_fobj_eval(a, fo, fr, &v)) return v;
        }
    }
    return 0.0F;
}

// The Arwing's play-field position from the path point (grCorneria_801DED50 / 801DDE88): x from the ship's offset and the path's -z,
// y the path's (never under 100), z (the depth) the path's x
static Vec3 aw_field(const World *w, const MeleeCnState *c, Vec3 p)
{
    Vec3 o = aw_off(c->aw_type);
    Vec3 r = v3(c->off[0] + (-p.z + o.x), p.y + o.y, p.x + o.z);
    if (r.y <= 100.0F) r.y = 100.0F;
    (void)w;
    return r;
}

// grCorneria_801DEC08: outside the blast zones; grCorneria_801DEC94: in front of the play field and within 30 of one
static bool aw_outside(const World *w, Vec3 p)
{
    MeleeStageInfo si = melee_stage_info(w);
    return p.x > si.blast_right || p.x < si.blast_left || p.y > si.blast_top || p.y < si.blast_bottom;
}
static bool aw_edge(const World *w, Vec3 p)
{
    MeleeStageInfo si = melee_stage_info(w);
    return p.z > -30.0F && (p.x > si.blast_right - 30.0F || p.x < si.blast_left + 30.0F || p.y > si.blast_top - 30.0F || p.y < si.blast_bottom + 30.0F);
}

// grCorneria_801DD534(1): a flyby begins (its three GObjs' inits)
static void aw_spawn(World *w, MeleeCnState *c, s32 type, s32 group)
{
    c->aw_alive = 1;
    c->aw_type = (s8)type;
    c->aw_group = (s8)group;
    c->aw_ctl_new = 1;       // xD4: the path has not started
    c->aw_snd = 0;
    c->aw_st = 0;            // xF4, xF0
    c->aw_tick = 0;
    c->aw_plat = 0;
    c->aw_have_path = 0;
    if (type >= 1 && type <= 9) {   // grCorneria_801DE4C0: the platform's collision joint comes on (mpJointListAdd)
        c->aw_plat = 1;
        joint_set(w, kAwJoint[group], true);
        ground(w)->relink |= 1u << kAwJoint[group];
    }
    if (type != 10 && type != 11 && type != 12 && type != 13) c->aw_side = (s8)randi(w, "corneria_arwing_init", 2);   // x100 (GObj 2's init only: group 4's GObj 10 draws none)
    c->aw_wait = (s32)yaku_f(w, 0x68);   // xF8
}

static void aw_end(World *w, MeleeCnState *c)
{
    if (c->aw_plat) joint_set(w, kAwJoint[c->aw_group], false);
    c->aw_plat = 0;
    c->aw_alive = 0;
}

static void aw_schedule(World *w, MeleeCnState *c)
{
    if (c->aw_alive) {   // the countdown is redrawn every frame an Arwing is out
        c->aw_next = rand_range(w, "corneria_arwing", (s32)yaku_f(w, 0x48), (s32)yaku_f(w, 0x44));
        return;
    }
    if (--c->aw_next > 0) return;
    bool far = aw_far(w, c->off[0]);
    s32 type = c->aw_type;
    while (type == c->aw_type) {
        s32 n = far ? 9 : 13;
        type = (n ? randi(w, "corneria_arwing", n) : 0) + 1;
    }
    s32 group = c->aw_group == 4 ? 1 : (randf(w, "corneria_arwing") > yaku_f(w, 0x4C) ? 1 : 4);
    aw_spawn(w, c, type, group);
}

// grCorneria_801DE024: the path's controller
static void aw_controller(World *w, MeleeCnState *c, u32 frame)
{
    const u8 *d = gdesc(w);
    const DataArena *a = world_data(w, SM_GAME_MELEE);
    s32 set = kAwSet[c->aw_type];
    f32 sc = gdf(d, MELEE_GD_SCALE);
    Vec3 s = v3(sc * yaku_f(w, 0x70), sc, sc);
    (void)s;
    if (c->aw_ctl_new) {
        c->aw_ctl_new = 0;
        c->aw_t0 = frame;   // grAnime_801C8138: the path's animation starts at frame 0
        // (the tweaks of this call ran on the old pose: the animation's first frame replaces joint 1's, the root keeps the ship's height)
        c->aw_path = aw_path_at(w, c, 0.0F, false);
        c->aw_have_path = 1;
        return;
    }
    f32 fr = (f32)(frame - c->aw_t0);
    // the root rides the ship's height; joint 1 is dropped by 349 (HSD_JObjSetTranslateY after the animation's)
    c->aw_path = aw_path_at(w, c, fr, true);
    // the whoosh: 0x55730 as a near Arwing comes into the play field, 0x55732 as it leaves (801DDE88), the far ones' by x (801DE024)
    Vec3 p = aw_field(w, c, c->aw_path);
    if (c->aw_type <= 9) {
        if (c->aw_snd == 0 && !aw_outside(w, p)) { melee_sfx_stage(w, 0x55730); c->aw_snd = 1; }
        else if (c->aw_snd == 1 && !aw_edge(w, p)) c->aw_snd = 2;
        else if (c->aw_snd == 2 && aw_edge(w, p)) { melee_sfx_stage(w, 0x55732); c->aw_snd = 3; }
    } else {
        if (c->aw_snd == 0 && p.x > -10.0F && p.x < 2000.0F) { melee_sfx_stage(w, 0x55731); c->aw_snd = 1; }
        else if (c->aw_snd == 1 && (p.x < -10.0F || p.x > 2000.0F)) { melee_sfx_stage(w, 0x55732); c->aw_snd = 2; }
    }
    f32 end = aw_set_end(a, gobj_entry(a, gd(d, MELEE_GD_MAPHEAD), 1), set);
    if (fr + AW_END_OFS >= end) c->aw_alive = 0;   // grAnime_801C83D0: the path ended; the platform's proc sees it next frame
}

// grCorneria_801DED50: the Arwing
static void aw_arwing(World *w, MeleeCnState *c, u32 frame)
{
    if (!c->aw_alive) return;   // (the path ended: the Arwing's proc destroys it and its platform)
    bool near = c->aw_type <= 9;
    Vec3 p = aw_field(w, c, c->aw_path);
    int grp_off = c->aw_group == 4 ? 1 : 0;
    if (near) {
        if (c->aw_group == 4) c->aw_roll = 0.0F;
        if (c->aw_st == 0) {
            if (c->aw_wait <= 0) {
                c->aw_st = (s8)(randi(w, "corneria_arwing_ai", 5) + 1);
                c->aw_t0m = frame;   // grAnime_801C8098: the maneuver's animation starts
                c->aw_man = kAwMan[c->aw_st][grp_off];
            } else {
                c->aw_roll = 0.0F;
            }
            c->aw_wait--;
        } else if (c->aw_st <= 4) {
            const u8 *d = gdesc(w);
            const DataArena *a = world_data(w, SM_GAME_MELEE);
            f32 end = aw_set_end(a, gobj_entry(a, gd(d, MELEE_GD_MAPHEAD), c->aw_group == 4 ? 10 : 2), c->aw_man);
            if ((f32)(frame - c->aw_t0m) >= end) {
                c->aw_st = 0;
                c->aw_wait = (s32)yaku_f(w, 0x68);
            }
        }
    }
    // the roll (its model's joint 1) and the platform's translation (the Arwing's field position, placed by cn_arwing_place)
    if (near && c->aw_st > 0 && c->aw_man >= 0) c->aw_roll = aw_roll_at(w, c->aw_group, c->aw_man, (f32)(frame - c->aw_t0m));
    c->aw_pos = p;
    // the dice: every x74 frames a 1 in x78 to fire (801DED50)
    bool fire = false;
    if ((c->aw_tick % yaku_i(w, 0x74)) == 0) {
        s32 dv = randi(w, "corneria_arwing_ai", yaku_i(w, 0x78));
        fire = dv == 0;
    }
    if (near) {
        if (fire && !aw_outside(w, p)) {
            f32 ang = c->aw_roll;
            while (ang < -3.1415927F) ang += 2.0F * 3.1415927F;
            while (ang > 3.1415927F) ang -= 2.0F * 3.1415927F;
            f32 aa = ang < 0.0F ? -ang : ang;
            if (aa < 0.05235988F || aa > 3.0892327F) {
                melee_sfx_stage(w, 0x55733);
                // group 4's nose gun (joint 7) makes a single laser (type 2), the others' joint 5 a main laser with its two side ones
                if (grp_off == 1) melee_gr_cn_arwing_shot(w, 7, 2, yaku_f(w, 0x70));
                else melee_gr_cn_arwing_shot(w, 5, 0, yaku_f(w, 0x70));
            }
        }
    } else if (fire && 500.0F < p.x && p.x < 2000.0F) {
        // a far Arwing aims at a fighter: a player drawn, the next occupied slot (HSD_Randi(4), then Player_GetPlayerSlotType != NA)
        s32 player = randi(w, "corneria_arwing_ai", 4);
        (void)player;
        melee_sfx_stage(w, 0x55734);
        c->aw_side = (s8)((c->aw_side + 1) & 1);
    }
    c->aw_tick++;
}

// The platform's collision joint this frame (Ground_UpdateStarFoxArwingVisibility, HSD_JObjSetTranslate, Ground_UpdateMapColl): the
// Arwing's field position and the model's scale; hidden while the Arwing is out of the play field (|z| >= 10) or rolled past 60 degrees
static void cn_arwing_place(World *w)
{
    MeleeGrState *g = ground(w);
    MeleeCnState *c = &g->u.cn;
    if (!c->aw_plat) return;
    s32 j = kAwJoint[c->aw_group];
    if (j >= w->stage.nobjects) return;
    f32 sc = gdf(gdesc(w), MELEE_GD_SCALE), s = sc * yaku_f(w, 0x70);
    f32 z = c->aw_pos.z < 0.0F ? -c->aw_pos.z : c->aw_pos.z;
    f32 ang = c->aw_roll;
    while (ang < -3.1415927F) ang += 2.0F * 3.1415927F;
    while (ang > 3.1415927F) ang -= 2.0F * 3.1415927F;
    bool shown = z < 10.0F && (ang < 0.0F ? -ang : ang) < 1.0471976F;
    MeleeMtx m;
    memset(&m, 0, sizeof m);
    m.m[0][0] = m.m[1][1] = m.m[2][2] = s;
    m.m[0][3] = c->aw_pos.x, m.m[1][3] = c->aw_pos.y, m.m[2][3] = c->aw_pos.z;
    set_xf(&w->stage.obj[j], &m, sc);
    if (shown) g->hidden &= ~(1u << j);
    else g->hidden |= 1u << j;
    obj_on(&w->stage.obj[j], JOINT_ON(g, j) && shown);
}

// lb_8000B1CC(a gun joint of the Arwing's model (GObj 2, group 4: GObj 10)): its root at the Arwing's field position turned a quarter
// about Y, scaled, joint 1 rolled by the maneuver's angle
f32 melee_ground_scale(const World *w)
{
    const u8 *d = gdesc(w);
    return d ? gdf(d, MELEE_GD_SCALE) : 1.0F;
}

bool melee_ground_corneria_gun(const World *w, s32 joint, Vec3 *out)
{
    const u8 *d = gdesc(w);
    if (!d || gd(d, MELEE_GD_KIND) != MELEE_GR_CORNERIA) return false;
    const MeleeCnState *c = &melee_ground_c(w)->u.cn;
    if (!c->aw_alive) return false;
    f32 sc = gdf(d, MELEE_GD_SCALE) * yaku_f(w, 0x70);
    MeleeMtx m;
    if (!aw_chain(w, c->aw_group == 4 ? 10 : 2, 0, -1.0F, v3(sc, sc, sc), c->aw_pos, v3(0.0F, -1.5707964F, 0.0F), 0.0F, c->aw_roll, joint, &m)) return false;
    *out = v3(m.m[0][3], m.m[1][3], m.m[2][3]);
    return true;
}

// grCorneria_801DE568: the platform (a near Arwing's), as the stage's objects see it
static void aw_platform(World *w, MeleeCnState *c)
{
    if (c->aw_plat && !c->aw_alive) {   // the Arwing is gone: mpLib_80057BC0, Ground_801C4A08
        aw_end(w, c);
        return;
    }
}

static void aw_step(World *w, MeleeCnState *c, u32 frame)
{
    if (c->aw_alive) aw_controller(w, c, frame);   // (GObj 1 was made first: its proc runs before the Arwing's)
    aw_arwing(w, c, frame);
    aw_platform(w, c);
}

static void cn_step(World *w)
{
    MeleeGrState *g = ground(w);
    if (!g->hold) g->u.cn.live = 1;   // GO: grCorneria_801DD65C clears the proc's xC4_b0
    if (g->u.cn.live) {
        cn_drift(w, &g->u.cn);
        cn_bg(w, &g->u.cn);
        cn_cannons(w, &g->u.cn);
        aw_schedule(w, &g->u.cn);
        aw_step(w, &g->u.cn, g->frame);
    }
    cn_cannon_follow(w, &g->u.cn);
}

const MeleeArticle *melee_ground_article(const World *w, s32 n)
{
    const u8 *d = gdesc(w);
    if (!d || n < 0 || n >= MELEE_GR_ARTICLES || !gd(d, MELEE_GD_ARTICLES)) return NULL;
    const MeleeArticle *arts = (const MeleeArticle *)data_ptr(world_data(w, SM_GAME_MELEE), gd(d, MELEE_GD_ARTICLES));
    return arts[n].kind >= 0 ? &arts[n] : NULL;
}

s32 melee_ground_article_index(const World *w, s32 kind)
{
    for (s32 n = 0; n < MELEE_GR_ARTICLES; n++) {
        const MeleeArticle *a = melee_ground_article(w, n);
        if (a && a->kind == kind) return n;
    }
    return -1;
}

Vec2 melee_ground_range_offset(const World *w)
{
    const u8 *d = gdesc(w);
    if (!d || gd(d, MELEE_GD_KIND) != MELEE_GR_CORNERIA) return (Vec2){ 0.0F, 0.0F };
    const MeleeCnState *c = &melee_ground_c(w)->u.cn;
    return (Vec2){ c->off[0], c->off[1] };
}

bool melee_ground_corneria_bg(const World *w, s32 map_id, f32 *x)
{
    const u8 *d = gdesc(w);
    if (!d || gd(d, MELEE_GD_KIND) != MELEE_GR_CORNERIA) return false;
    const MeleeCnState *c = &melee_ground_c(w)->u.cn;
    for (s32 i = 0; i < c->nbg; i++)
        if (c->bg[i].id == map_id) {
            *x = c->bg[i].x;
            return true;
        }
    return false;
}

// --- Jungle Japes (gr/grgarden.c) --------------------------------------------------------------------
//
// No collision of the stage moves. Its parts: Cranky Kong's window (GObj 1) cycles four animation sets with random waits
// (grGarden_80203098), the Klaptrap (GObj 3) swims across the front every x10 + Randi(x14) frames, a lane drawn from x18..x1C, its
// hitbox (the Yaku item of grMaterial_801C8CFC, state 2's script from the stage file) on its joint 8 while it swims, with two
// chomping sounds (410001 at 38 and 148, 410002 at 110 and 210 frames in), and from GO the river carries a fighter under the
// water level (grGarden_8020349C): x4 a frame along x, a splash and 410000 where it crosses downward.
enum { GD_X0 = 0x0, GD_X4 = 0x4, GD_X8 = 0x8, GD_XC = 0xC, GD_X10 = 0x10, GD_X14 = 0x14, GD_X18 = 0x18, GD_X1C = 0x1C };
static const u16 kGdCrankyLen[4] = { 600, 89, 89, 89 };   // Cranky's sets' last frames; 0 and 2 loop (research/melee/claims.toml melee.garden.cranky)

static s32 gd_rand(World *w, const char *purpose, s32 n) { return n != 0 ? randi(w, purpose, n) : 0; }

static bool gd_klap_joint(const World *w, const MeleeGdState *s, Vec3 *out);

static void gd_init(World *w)
{
    MeleeGdState *s = &ground(w)->u.gd;
    memset(s, 0, sizeof *s);
    // grGarden_80203004 (GObj 1) and grGarden_802031A4 (GObj 3)
    s->cr_set = 0;
    s->cr_wait = (s16)(gd_rand(w, "garden_cranky_init", yaku_i(w, GD_X8)) + 1);
    s->kl_timer = (s16)(yaku_i(w, GD_X10) + gd_rand(w, "garden_klaptrap_init", yaku_i(w, GD_X14)));
    Vec3 p0 = v3(0.0F, 0.0F, 0.0F);
    gd_klap_joint(w, s, &p0);   // lb_8000B1CC(joint 8): the item starts where the model rests
    Entity *it = melee_item_stage_spawn(w, p0);
    if (it) {
        s->kl_item = (u32)entity_handle(w, it) + 1;
        melee_item_stage_state(w, it, 0, 0);
    }
    melee_sfx_stage(w, 410004);   // grGarden_80202B70: Ground_801C53EC(0x64194), except in sudden death (StartMeleeRules x6) and 1P's Japes (StKind 62)
}

// The Klaptrap's joint 8 this frame (lb_8000B1CC): the world matrix of the chain under animation set 0
static bool gd_klap_joint(const World *w, const MeleeGdState *s, Vec3 *out)
{
    const u8 *d = gdesc(w);
    const DataArena *a = world_data(w, SM_GAME_MELEE);
    Chain c;
    if (!chain_find_set(a, gobj_entry(a, gd(d, MELEE_GD_MAPHEAD), 3), 8, 0, &c)) return false;
    Override o;
    memset(&o, 0, sizeof o);
    o.j0_tx = true;
    o.j0_tx_v = s->kl_x;
    MeleeMtx m;
    chain_mtx(w, a, &c, c.n - 1, gdf(d, MELEE_GD_SCALE), &o, stage_clip(w), 0, melee_ground_c(w)->frame - s->kl_t0, &m);
    *out = v3(m.m[0][3], m.m[1][3], m.m[2][3]);
    return true;
}

static void gd_cranky(World *w, MeleeGdState *s, u32 frame)
{
    // grGarden_80203098: when the set's animation ended or looped round, count a wait down or go on to the next set
    u32 age = frame - s->cr_t0, len = kGdCrankyLen[s->cr_set];
    bool loop = s->cr_set == 0 || s->cr_set == 2;
    if (!(age > 0 && (loop ? age % len == 0 : age >= len))) return;
    if (s->cr_wait == 0) {
        s->cr_set = (s16)(s->cr_set + 1 > 3 ? 0 : s->cr_set + 1);
        if (s->cr_set == 0) s->cr_wait = (s16)(gd_rand(w, "garden_cranky", yaku_i(w, GD_X8)) + 1);
        else if (s->cr_set == 2) s->cr_wait = (s16)(gd_rand(w, "garden_cranky", yaku_i(w, GD_XC)) + 1);
        s->cr_t0 = frame;   // grAnime_801C8138(gobj, map_id, xC4)
    } else {
        s->cr_wait--;
    }
}

static void gd_klaptrap(World *w, MeleeGdState *s, u32 frame)
{
    Entity *it = s->kl_item ? world_entity(w, (EntityHandle)(s->kl_item - 1)) : NULL;
    if (it && it->kind != SM_KIND_ARTICLE) it = NULL;
    if (s->kl_state == 0) {
        if (s->kl_timer == 0) {
            ScriptId sc = (ScriptId)gd(gdesc(w), MELEE_GD_YAKU_SCRIPT);
            s->kl_t0 = frame;   // grAnime_801C8138(gobj, map_id, 0)
            f32 lo = yaku_f(w, GD_X18), hi = yaku_f(w, GD_X1C);
            s32 span = (s32)sm_absf(hi - lo);
            s->kl_x = lo + (f32)gd_rand(w, "garden_klaptrap", span);   // HSD_JObjSetTranslateX(joint 0)
            s->kl_timer = 0;
            s->kl_state = 1;
            Vec3 p;
            if (it && gd_klap_joint(w, s, &p)) it->posture.pos = it->posture.pos_prev = p;
            if (it) melee_item_stage_state(w, it, 2, sc);   // Item_80268E5C(item, 2, ITEM_ANIM_UPDATE)
        } else {
            s->kl_timer--;
        }
    } else {
        Vec3 p;
        if (it && gd_klap_joint(w, s, &p)) it->posture.pos = p;   // the item follows its joint (it_2E6A_UnkMotion19_Phys), the last frame too
        if (s->kl_timer == 38 || s->kl_timer == 148) melee_sfx_stage(w, 410001);
        else if (s->kl_timer == 110 || s->kl_timer == 210) melee_sfx_stage(w, 410002);
        if (frame - s->kl_t0 >= MELEE_GD_ANIM_KLAP_LEN) {   // grAnime_801C83D0: the animation ended
            if (it) melee_item_stage_state(w, it, 0, 0);
            s->kl_timer = (s16)(yaku_i(w, GD_X10) + gd_rand(w, "garden_klaptrap_wait", yaku_i(w, GD_X14)));
            s->kl_state = 0;
        }
        s->kl_timer++;
    }
}

static void gd_step(World *w)
{
    MeleeGrState *g = ground(w);
    MeleeGdState *s = &g->u.gd;
    if (!g->hold && !s->live) {   // GO: grGarden_80202C24 (the stage's sound) and the current's callback
        s->live = 1;
        melee_sfx_stage(w, 410003);
    }
    gd_cranky(w, s, g->frame);      // GObj 1's proc
    gd_klaptrap(w, s, g->frame);    // GObj 3's
}

void melee_ground_garden_cranky(const World *w, s32 *set, u32 *t0)
{
    const MeleeGdState *s = &melee_ground_c(w)->u.gd;
    *set = s->cr_set;
    *t0 = s->cr_t0;
}

bool melee_ground_garden_klaptrap(const World *w, u32 *t0, f32 *x)
{
    const u8 *d = gdesc(w);
    if (!d || gd(d, MELEE_GD_KIND) != MELEE_GR_GARDEN) return false;
    const MeleeGdState *s = &melee_ground_c(w)->u.gd;
    *t0 = s->kl_t0;
    *x = s->kl_x;
    return s->kl_state == 1;
}

// ref: grgarden.c grGarden_8020349C (the callback ftCo_800C06E8 registers at GO), ftcoll.c ftColl_GetWindOffsetVec
bool melee_ground_wind(const World *w, Vec3 pos, Vec3 pos_prev, Vec3 *push, bool *splash)
{
    const u8 *d = gdesc(w);
    if (!d || gd(d, MELEE_GD_KIND) != MELEE_GR_GARDEN || !melee_ground_c(w)->u.gd.live) return false;
    f32 level = yaku_f(w, GD_X0);
    if (!(pos.y < level)) return false;
    *splash = pos_prev.y > level;
    *push = v3(yaku_f(w, GD_X4), 0.0F, 0.0F);
    return true;
}

// --- Poke Floats (gr/grpura.c) ---------------------------------------------------------------------
//
// GObj 4's animation (12500 frames, looping) carries the 26 balloons along the course: collision joint
// i follows its joint i + 1, hidden with it (its BRANCH tracks). The balloons' models (GObjs 2..26) copy
// that joint's transform a frame late (their own procs run after GObj 4's), and 41 vertices are placed
// from their animated joints (grPura_80213030). Collision joint 24's lines are dynamic.

// A balloon model's root: GObj 4's joint `coll + 1` at `frame`, its rest scale uniform (grPura_802125F0).
static void pu_root(const World *w, s32 coll, u32 frame, BonePose *out)
{
    const u8 *d = gdesc(w);
    const DataArena *a = world_data(w, SM_GAME_MELEE);
    Chain c;
    memset(out, 0, sizeof *out);
    out->s = v3(1.0F, 1.0F, 1.0F);
    if (!chain_find(a, gobj_entry(a, gd(d, MELEE_GD_MAPHEAD), 4), coll + 1, &c)) return;
    bone_rest(a, c.joint[c.n - 1], out);
    out->s.y = out->s.z = out->s.x;
    const Clip *clip = stage_clip(w);
    if (!clip) return;
    u16 t0, t1;
    clip_range(clip, coll, &t0, &t1);
    for (u16 t = t0; t < t1; t++) {
        const AnimTrack *tr = &clip->tracks[t];
        if ((s32)((tr->joint & (u16)~TRACK_LOOP) % MAX_CHAIN) != c.n - 1) continue;
        f32 v = anim_track_eval(tr, aobj_frame(frame, (f32)(tr->nseg - 1), (tr->joint & TRACK_LOOP) != 0));
        switch (tr->channel) {
        case SM_CH_ROT_X: out->r[0] = v; break;
        case SM_CH_ROT_Y: out->r[1] = v; break;
        case SM_CH_ROT_Z: out->r[2] = v; break;
        case SM_CH_TRA_X: out->t.x = v; break;
        case SM_CH_TRA_Y: out->t.y = v; break;
        case SM_CH_TRA_Z: out->t.z = v; break;
        case SM_CH_SCA_X: out->s.x = v; break;
        case SM_CH_SCA_Y: out->s.y = v; break;
        case SM_CH_SCA_Z: out->s.z = v; break;
        default: break;
        }
    }
}

// The placed vertex `vtx` this frame (false: not one of grPu_803E6C0C's): its balloon model's joint,
// under the model's root as last frame's copy left it.
static bool pu_vertex(const World *w, s32 vtx, Vec2 *out)
{
    const u8 *d = gdesc(w);
    const DataArena *a = world_data(w, SM_GAME_MELEE);
    const MeleeGrState *g = melee_ground_c(w);
    s32 nb;
    binds(MELEE_GR_PURA, &nb);
    for (s32 i = 0; i < SM_ARRAY_COUNT(kPuraVtx); i++) {
        const Extra *x = &kPuraVtx[i];
        if (x->vtx != vtx) continue;
        Chain c;
        if (!chain_find(a, gobj_entry(a, gd(d, MELEE_GD_MAPHEAD), x->gobj), x->jobj, &c)) return false;
        BonePose root;
        pu_root(w, x->coll, g->frame ? g->frame - 1 : 0, &root);
        Override o;
        memset(&o, 0, sizeof o);
        o.root = &root;
        MeleeMtx m;
        chain_mtx(w, a, &c, c.n - 1, 1.0F, &o, stage_clip(w), nb + i, g->frame, &m);
        *out = (Vec2){ m.m[0][3], m.m[1][3] };
        return true;
    }
    return false;
}

// An object holding one line, placed so the line's ends land on `p0` (MapLine v0) and `p1`: a rotation
// and scale with a translation (what a line can be given by its two ends).
static void fit_line(StageObject *o, Vec2 a0, Vec2 a1, Vec2 p0, Vec2 p1)
{
    f32 dx = a1.x - a0.x, dy = a1.y - a0.y, ex = p1.x - p0.x, ey = p1.y - p0.y;
    f32 dd = dx * dx + dy * dy;
    f32 c = dd > 0.0F ? (dx * ex + dy * ey) / dd : 1.0F, s = dd > 0.0F ? (dx * ey - dy * ex) / dd : 0.0F;
    o->lin[0] = c - 1.0F;
    o->lin[1] = -s;
    o->lin[2] = s;
    o->lin[3] = c - 1.0F;
    Vec2 off = { p0.x - (c * a0.x - s * a0.y), p0.y - (s * a0.x + c * a0.y) };
    o->vel = (Vec2){ off.x - o->offset.x, off.y - o->offset.y };
    o->offset = off;
}

// The lines with an object of their own (the dynamic lines and the ones grPura_80213030 reaches into):
// each end where its joint puts it, or the placed vertex.
static void pu_lines(World *w)
{
    const u8 *d = gdesc(w);
    const DataArena *a = world_data(w, SM_GAME_MELEE);
    const Stage *st = world_stage(w);
    DataAddr mlines = be_u32(data_ptr(a, gd(d, MELEE_GD_COLL)) + 0x8);
    s32 dn = (s32)gd(d, MELEE_GD_DYN_COUNT), d0 = (s32)gd(d, MELEE_GD_DYN_START), dobj = (s32)gd(d, MELEE_GD_DYN_OBJ);
    s32 on = (s32)gd(d, MELEE_GD_OWN_COUNT), oobj = (s32)gd(d, MELEE_GD_OWN_OBJ);
    DataAddr olist = gd(d, MELEE_GD_OWN_LINES);
    for (s32 k = 0; k < dn + on; k++) {
        s32 l = k < dn ? d0 + k : be_u16(data_ptr(a, olist + 2u * (u32)(k - dn)));
        s32 ob = k < dn ? dobj + k : oobj + (k - dn);
        if (ob >= w->stage.nobjects || l >= st->nlines) continue;
        const StageLine *ln = &st->lines[l];
        const StageObject *jo = &w->stage.obj[w->stage.obj[ob].binding];
        const u8 *ml = data_ptr(a, mlines + 0x10u * (u32)l);
        Vec2 a0 = st->verts[ln->v0].pos, a1 = st->verts[ln->v0 + 1].pos;
        Vec2 p0, p1;
        if (!pu_vertex(w, be_u16(ml), &p0)) p0 = stage_obj_point(jo, a0);
        if (!pu_vertex(w, be_u16(ml + 2), &p1)) p1 = stage_obj_point(jo, a1);
        fit_line(&w->stage.obj[ob], a0, a1, p0, p1);
    }
}

// --- placing the collision joints -------------------------------------------------------------

// The overrides the logic puts on bound joint `b` this frame; false if its GObj doesn't exist now.
static bool bind_override(const World *w, const Bind *b, Override *o)
{
    const MeleeGrState *g = melee_ground_c(w);
    const u8 *d = gdesc(w);
    memset(o, 0, sizeof *o);
    switch (gd(d, MELEE_GD_KIND)) {
    case MELEE_GR_IZUMI:
        if (b->joint < 2) {
            o->ty = true;
            o->ty_v = g->u.iz[b->joint].ty;
        }
        return true;
    case MELEE_GR_PSTADIUM: {
        const MeleePsState *s = &g->u.ps;
        bool cur = b->gobj == s->cur, next = s->next && b->gobj == s->next;
        if (!cur && !next) return false;
        o->root_sy = o->root_ty = true;
        o->root_sy_v = next ? s->next_sy : s->cur_sy;
        o->root_ty_v = next ? s->next_ty : s->cur_ty;
        if (b->joint == PS_WINDMILL_JOINT) {
            o->rz = true;
            o->rz_v = s->windmill;
        }
        return true;
    }
    case MELEE_GR_KONGO: {
        if (b->gobj != 10) return false;   // the logs place theirs (kg_log_joint)
        // the locals on the platforms' chains: planks 10 / 0x20, the trees, the platforms 0x13 / 0x2B
        MeleeGrLocal all[MELEE_KG_PLANKS + 6];
        s32 n = kg_locals(&g->u.kg, all, SM_ARRAY_COUNT(all));
        for (s32 i = 0; i < n && o->nloc < MAX_LOCALS; i++)
            if (all[i].jobj == 10 || all[i].jobj == 0x20 || all[i].jobj == KG_TREE_L || all[i].jobj == KG_TREE_R ||
                all[i].jobj == 0x13 || all[i].jobj == 0x2B)
                o->loc[o->nloc++] = all[i];
        return true;
    }
    case MELEE_GR_PURA:
        o->uniform = true;   // grPura_802125F0
        return true;
    case MELEE_GR_CORNERIA:   // HSD_JObjSetTranslate(the GObj's root, base + offset) (grCorneria_801E1970)
        o->root_tx = o->root_ty = true;
        o->root_tx_v = g->u.cn.off[0];
        o->root_ty_v = MELEE_CN_BASE_Y + g->u.cn.off[1];
        return true;
    default:
        return true;
    }
}

static const Clip *stage_clip(const World *w)
{
    const u8 *d = gdesc(w);
    ClipId c = d ? gd(d, MELEE_GD_CLIP) : 0;
    return c ? world_clip(w, c) : NULL;
}

// mpJointUpdateDynamics' kind of a line from its ends (CollLine_Floor / Ceiling / RightWall / LeftWall)
static s32 dyn_kind(Vec2 p0, Vec2 p1)
{
    f32 dx = p1.x - p0.x, dy = p1.y - p0.y;
    if (dx > 0.0F) return dy / dx > 1.7320508F ? SM_LINE_LWALL : dy / dx < -1.7320508F ? SM_LINE_RWALL : SM_LINE_FLOOR;
    if (dx < 0.0F) return dy / dx > 0.5773503F ? SM_LINE_RWALL : dy / dx < -0.5773503F ? SM_LINE_LWALL : SM_LINE_CEIL;
    return dy > 0.0F ? SM_LINE_LWALL : SM_LINE_RWALL;
}

static void obj_on(StageObject *o, bool on)
{
    if (on) o->flags &= ~(u32)SM_OBJ_OFF;
    else o->flags |= SM_OBJ_OFF;
}

// Poke Floats: the hidden joints' lines go (mpJointHide), the dynamic lines and the ones with placed
// vertices take their ends. Joint 24's dynamic lines change kind with their slope in the game
// (mpLib_80055E24(0x18)); ours keep the kind they were loaded with and are off while their slope says
// another (melee.pura.dynamic_kind).
static void pu_place(World *w)
{
    const u8 *d = gdesc(w);
    MeleeGrState *g = ground(w);
    s32 dn = (s32)gd(d, MELEE_GD_DYN_COUNT), d0 = (s32)gd(d, MELEE_GD_DYN_START), dobj = (s32)gd(d, MELEE_GD_DYN_OBJ);
    s32 on = (s32)gd(d, MELEE_GD_OWN_COUNT), oobj = (s32)gd(d, MELEE_GD_OWN_OBJ);
    for (s32 k = 0; k < on && oobj + k < w->stage.nobjects; k++) {
        StageObject *o = &w->stage.obj[oobj + k];
        obj_on(o, JOINT_ON(g, o->binding) && !((g->hidden >> o->binding) & 1u));
    }
    pu_lines(w);
    Stage v = world_stage_view(w);
    for (s32 k = 0; k < dn && dobj + k < w->stage.nobjects; k++) {
        StageObject *o = &w->stage.obj[dobj + k];
        s32 j = o->binding, l = d0 + k;
        bool same = dyn_kind(stage_line_p0(&v, l), stage_line_p1(&v, l)) == v.lines[l].kind;
        obj_on(o, JOINT_ON(g, j) && !((g->hidden >> j) & 1u) && same);
    }
}

// Place every bound collision joint whose GObj exists (Ground_UpdateMapColl / mpLib_80055E9C).
static void place_joints(World *w)
{
    const u8 *d = gdesc(w);
    const DataArena *a = world_data(w, SM_GAME_MELEE);
    MeleeGrState *g = ground(w);
    f32 scale = gdf(d, MELEE_GD_SCALE);
    s32 kind = (s32)gd(d, MELEE_GD_KIND);
    s32 nb;
    const Bind *bs = binds(kind, &nb);
    const Clip *clip = stage_clip(w);
    for (s32 i = 0; i < nb; i++) {
        const Bind *b = &bs[i];
        Override o;
        if (!bind_override(w, b, &o)) continue;
        Chain c;
        if (!chain_find(a, gobj_entry(a, bind_map_head(d, b), b->gobj), b->jobj, &c)) continue;
        if (kind == MELEE_GR_PURA) {
            bool hid = chain_hidden(a, &c, c.n - 1, clip, i, g->frame);
            if (hid) g->hidden |= 1u << b->joint;
            else g->hidden &= ~(1u << b->joint);
            obj_on(&w->stage.obj[b->joint], JOINT_ON(g, b->joint) && !hid);
            if (hid) continue;   // a hidden joint isn't placed
        }
        MeleeMtx m;
        chain_mtx(w, a, &c, c.n - 1, scale, &o, clip, i, g->frame, &m);
        set_xf(&w->stage.obj[b->joint], &m, scale);
    }
    if (kind == MELEE_GR_PURA) {
        pu_place(w);
        return;
    }
    if (kind == MELEE_GR_CORNERIA) cn_arwing_place(w);
    if (kind == MELEE_GR_KONGO) kg_lines(w, &g->u.kg);
    // dynamic lines: their joint's transform; a floor only while their slope says so
    // (mpJointUpdateDynamics: lo_flags 0x400 lines are floors or off)
    s32 dn = (s32)gd(d, MELEE_GD_DYN_COUNT), d0 = (s32)gd(d, MELEE_GD_DYN_START), dobj = (s32)gd(d, MELEE_GD_DYN_OBJ);
    for (s32 k = 0; k < dn; k++) {
        s32 l = d0 + k, ob = dobj + k;
        if (ob >= w->stage.nobjects) break;
        StageObject *o = &w->stage.obj[ob];
        s32 j = o->binding;
        if (kind != MELEE_GR_KONGO) {   // Kongo Jungle's bridge lines are placed one by one (kg_lines)
            const StageObject *jo = &w->stage.obj[j];
            o->offset = jo->offset;
            o->vel = jo->vel;
            memcpy(o->lin, jo->lin, sizeof o->lin);
        }
        Stage v = world_stage_view(w);
        Vec2 p0 = stage_line_p0(&v, l), p1 = stage_line_p1(&v, l);
        f32 dx = p1.x - p0.x, dy = p1.y - p0.y;
        bool floor = dx > 0.0F && !(dy / dx > 1.7320508F) && !(dy / dx < -1.7320508F);
        bool on = JOINT_ON(g, j) && floor;
        if (on) o->flags &= ~(u32)SM_OBJ_OFF;
        else o->flags |= SM_OBJ_OFF;
    }
}

static void save_prev(World *w)
{
    MeleeGrState *g = ground(w);
    for (s32 j = 0; j < MELEE_GR_OBJS && j < w->stage.nobjects; j++) {
        g->prev[j].off = w->stage.obj[j].offset;
        memcpy(g->prev[j].lin, w->stage.obj[j].lin, sizeof g->prev[j].lin);
        if (w->stage.obj[j].flags & SM_OBJ_OFF) g->was_off[j / 32] |= 1u << (j % 32);
        else g->was_off[j / 32] &= ~(1u << (j % 32));
    }
}

// --- the stage's frame ----------------------------------------------------------------------------

static void init(World *w)
{
    MeleeGrState *g = ground(w);
    const u8 *d = gdesc(w);
    const DataArena *a = world_data(w, SM_GAME_MELEE);
    f32 scale = gdf(d, MELEE_GD_SCALE);
    for (s32 j = 0; j < MELEE_GR_JOINTS && j < (s32)gd(d, MELEE_GD_NJOINTS) && j < w->stage.nobjects; j++)
        if (!(w->stage.obj[j].flags & SM_OBJ_OFF)) g->joints_on |= 1u << j;
    switch (gd(d, MELEE_GD_KIND)) {
    case MELEE_GR_IZUMI: {
        // grIzumi_801CBE64: a pillar at GObj 3's joints 4 and 6 (their world position), heights x0 / x8;
        // grIzumi_801CCBDC runs the pillar's proc once
        Chain c;
        DataAddr ent = gobj_entry(a, gd(d, MELEE_GD_MAPHEAD), 3);
        for (int i = 0; i < 2; i++) {
            MeleeIzPillar *p = &g->u.iz[i];
            memset(p, 0, sizeof *p);
            if (chain_find(a, ent, i == 0 ? 4 : 6, &c)) {
                MeleeMtx m;
                chain_mtx(w, a, &c, c.n - 1, scale, NULL, NULL, -1, 0, &m);
                p->root_y = m.m[1][3];
            }
            p->height = p->target = yaku_f(w, i == 0 ? IZ_X0 : IZ_X8);
            p->home = yaku_f(w, IZ_XC);
            p->state = p->height < 0.0F ? 3 : 0;
            p->ty = p->height;
            iz_pillar(w, p);
        }
        break;
    }
    case MELEE_GR_PSTADIUM: {
        // grStadium_OnInit / grStadium_801D13E0: neutral (GObj 5), the rest off, 6 and 4 linked
        MeleePsState *s = &g->u.ps;
        memset(s, 0, sizeof *s);
        s->timer = rand_range(w, "ps_init", yaku_i(w, PS_X0), yaku_i(w, PS_X4));
        s->kind = 5;
        s->prev = s->prev2 = -1;
        s->cur = 5;
        s->cur_sy = scale;
        ps_lines(w, false);
        g->relink = (1u << PS_MAIN_JOINT) | (1u << 4);
        break;
    }
    case MELEE_GR_KONGO:
        kg_init(w);
        break;
    case MELEE_GR_CORNERIA:
        cn_init(w);
        break;
    case MELEE_GR_GARDEN:
        gd_init(w);
        break;
    default:
        break;
    }
    place_joints(w);
    save_prev(w);
    g->init = 1;
}

void melee_ground_hold(World *w, bool hold) { ground(w)->hold = hold ? 1 : 0; }

void melee_ground_step(World *w)
{
    // The random item spawner (itspawn.c:fn_8026C88C, a priority-0 proc of a GObj created at the scene's start): it runs before every
    // fighter and item proc, so an item it makes runs its whole first frame. Here it runs after the Act passes and the new item's two
    // are run at once (its proc 0 and 1), before the stage's own step and the Move pass.
    Entity *it = melee_itco_step(w);
    if (it) {
        melee_item_act_pass(w, it, 0);
        if (it->kind == SM_KIND_ARTICLE) melee_item_act_pass(w, it, 1);
    }
    if (w->tick == 0) melee_sfx_bgm_stage(w);   // (the stage's music when no Melee fighter came first to start it)
    const u8 *d = gdesc(w);
    if (!d) return;
    MeleeGrState *g = ground(w);
    if (!g->init) init(w);
    save_prev(w);
    g->frame++;   // Ground_801C1CD0 (priority 1): HSD_JObjAnimAll
    switch (gd(d, MELEE_GD_KIND)) {
    case MELEE_GR_IZUMI:
        for (int i = 0; i < 2; i++) iz_pillar(w, &g->u.iz[i]);   // the left pillar's proc first
        break;
    case MELEE_GR_PSTADIUM:
        if (!g->hold) g->u.ps.go = 1;   // fn_801D13C8 (GO) clears the controller's xC4_b0
        if (g->u.ps.go) ps_controller(w);
        ps_water(w);
        break;
    case MELEE_GR_KONGO:
        kg_step(w);
        break;
    case MELEE_GR_CORNERIA:
        cn_step(w);
        break;
    case MELEE_GR_GARDEN:
        gd_step(w);
        break;
    default:
        break;
    }
    place_joints(w);
    {
        // An object that comes on (a log floating, a balloon shown again, an Arwing flying in over Corneria) carries nothing
        // this frame: in the game the bodies far from it are outside its joint's bounding box (mpBoundingCheck2's TooFar), and
        // we don't keep those boxes (melee.ground.appear-carry). Every stage: on Corneria an Arwing's platform coming on ~565
        // frames after GO carried a fighter standing on the Great Fox 500 units up into the blast zone (tools/spawn_sweep.py)
        for (s32 o = 0; o < MELEE_GR_OBJS && o < w->stage.nobjects; o++)
            if (((g->was_off[o / 32] >> (o % 32)) & 1u) && !(w->stage.obj[o].flags & SM_OBJ_OFF)) {
                g->prev[o].off = w->stage.obj[o].offset;
                memcpy(g->prev[o].lin, w->stage.obj[o].lin, sizeof g->prev[o].lin);
            }
    }
}

void melee_ground_contact(World *w, s32 line, s32 kind, Vec2 pos)
{
    const u8 *d = gdesc(w);
    if (!d || gd(d, MELEE_GD_KIND) != MELEE_GR_KONGO || line < 0) return;
    MeleeKgState *k = &ground(w)->u.kg;
    s32 j = melee_line_joint(w, line);
    if (j == KG_BRIDGE_JOINT && kind == 1 && k->live) {
        // fn_801D7700: the plank under the landing, by x between the bridge's ends (vertices 0x1D and
        // 0x1A: line 0x27's v1 and line 0x44's v1; x never moves)
        const Stage *st = world_stage(w);
        f32 x1 = st->verts[st->lines[KG_LINE0].v0 + 1].pos.x, x2 = st->verts[st->lines[KG_LINE0 + KG_LINES - 2].v0 + 1].pos.x;
        f32 seg = (x2 - x1) / 15.0F;
        s32 i = (s32)((pos.x - x1) / seg);
        if (i < 0) i = 0;
        else if (i >= MELEE_KG_PLANKS) i = MELEE_KG_PLANKS - 1;
        k->plank[i][1] += 0.017453292F * yaku_f(w, KG_XA4);
    } else if ((j == 0 || j == 1) && kind == 2) {
        // fn_801D7E60: the log holding the joint counts the frame
        for (s32 i = 0; i < MELEE_KG_FLOATS; i++)
            if (k->f[i].map == (j == 0 ? 1 : 2) && k->f[i].owner && k->f[i].state == 1) k->f[i].stood = (s16)(k->f[i].stood_prev + 1);
    }
}

// --- links, the carry, lines' joints --------------------------------------------------------------

s32 melee_line_joint(const World *w, s32 line)
{
    const Stage *st = world_stage(w);
    if (!st || line < 0 || line >= st->nlines) return -1;
    return w->stage.obj[st->lines[line].object].binding;
}

// MapLine (coll_data lines, 0x10 bytes): v0, v1, prev_id0, next_id0, prev_id1, next_id1, flags
static const u8 *map_line(const World *w, const u8 *d, s32 line)
{
    const DataArena *a = world_data(w, SM_GAME_MELEE);
    return data_ptr(a, be_u32(data_ptr(a, gd(d, MELEE_GD_COLL)) + 0x8) + 0x10u * (u32)line);
}

// Is the line's first vertex (MapLine v0) its low end in the core's terms (melee_stage.c)?
static bool v0_low(const u8 *d, const Stage *st, s32 line)
{
    s32 d0 = d ? (s32)gd(d, MELEE_GD_DYN_START) : 0, dn = d ? (s32)gd(d, MELEE_GD_DYN_COUNT) : 0;
    if (line >= d0 && line < d0 + dn) return true;
    const StageLine *ln = &st->lines[line];
    Vec2 a = st->verts[ln->v0].pos, b = st->verts[ln->v0 + 1].pos;
    return ln->kind == SM_LINE_FLOOR || ln->kind == SM_LINE_CEIL ? a.x <= b.x : a.y <= b.y;
}

// The lines of collision joint j (MapJoint ranges[5]: floor, ceiling, right wall, left wall, dynamic).
static void joint_ranges(const World *w, const u8 *d, s32 j, s16 start[5], s16 count[5])
{
    const DataArena *a = world_data(w, SM_GAME_MELEE);
    const u8 *mj = data_ptr(a, be_u32(data_ptr(a, gd(d, MELEE_GD_COLL)) + 0x24) + 0x28u * (u32)j);
    for (int k = 0; k < 5; k++) {
        start[k] = be_s16(mj + 4 * k);
        count[k] = be_s16(mj + 4 * k + 2);
    }
}

s32 melee_line_link(const World *w, const Stage *st, s32 line, bool high)
{
    s32 id0 = high ? st->lines[line].next : st->lines[line].prev;
    const u8 *d = gdesc(w);
    if (!d || !stage_line_own(st, line)) return id0;   // a runtime piece's line (sm_piece.h): its own box's links
    bool at_v1 = high == v0_low(d, st, line);
    const u8 *ml = map_line(w, d, line);
    s32 id1 = be_s16(ml + (at_v1 ? 0xA : 0x8));
    // mpLib_800581DC: after a relink the joints it joined link where a line's end meets another's
    // opposite end (within 2 units on each axis)
    const MeleeGrState *g = melee_ground_c(w);
    s32 j = melee_line_joint(w, line);
    if (j >= 0 && j < 32 && ((g->relink >> j) & 1u)) {
        Vec2 e = at_v1 ? stage_line_p1(st, line) : stage_line_p0(st, line);
        for (s32 k = 0; k < MELEE_GR_JOINTS && k < (s32)gd(d, MELEE_GD_NJOINTS); k++) {
            if (k == j || !((g->relink >> k) & 1u)) continue;
            s16 rs[5], rc[5];
            joint_ranges(w, d, k, rs, rc);
            for (int r = 0; r < 5; r++)
                for (s32 l = rs[r]; l < rs[r] + rc[r]; l++) {
                    Vec2 o = at_v1 ? stage_line_p0(st, l) : stage_line_p1(st, l);
                    if (sm_absf(e.x - o.x) < 2.0F && sm_absf(e.y - o.y) < 2.0F) {
                        id1 = l;
                        goto found;
                    }
                }
        }
    }
found:
    // mpLineGetNext / mpLineGetPrev
    if (id1 >= 0 && id1 < st->nlines && stage_line_on(st, id1)) {
        Vec2 p = at_v1 ? stage_line_p1(st, line) : stage_line_p0(st, line);
        Vec2 q = at_v1 ? stage_line_p0(st, id1) : stage_line_p1(st, id1);
        f32 dx = p.x - q.x, dy = p.y - q.y;
        if (dx * dx + dy * dy < 4.0F) return id1;
    }
    return id0;
}

s32 melee_line_link_v(const World *w, const Stage *st, s32 line, bool at_v1)
{
    if (!stage_line_own(st, line)) return at_v1 ? st->lines[line].next : st->lines[line].prev;   // stored low end first
    return melee_line_link(w, st, line, at_v1 == v0_low(gdesc(w), st, line));
}

bool melee_ground_speed(const World *w, s32 line, Vec2 p, Vec2 *speed)
{
    const u8 *d = gdesc(w);
    const Stage *st0 = world_stage(w);
    if (st0 && line >= 0 && line < st0->nlines && !stage_line_own(st0, line)) {
        // a runtime piece (sm_piece.h, on any game's stage): its move this frame, as a translated line's
        Stage v = world_stage_view(w);
        if (!stage_line_on(&v, line)) return false;
        *speed = v.objects[v.lines[line].object].vel;
        return true;
    }
    // another game's stage: its moving floors by its own rule (sm_env.h env_floor_carry; before, none)
    if (!d && world_assets(w)->stage_game != SM_GAME_MELEE) return env_floor_carry(w, line, p, speed);
    if (!d || !st0 || line < 0 || line >= st0->nlines) return false;
    Stage st = world_stage_view(w);
    if (!stage_line_on(&st, line)) return false;
    s32 j = melee_line_joint(w, line);
    if (j < 0 || j >= MELEE_GR_JOINTS) {
        *speed = (Vec2){ 0.0F, 0.0F };
        return true;
    }
    // mpRemap2d: the point's place along the line last frame (x10/x14), then on the line now (by the
    // line's object: its joint's, or its own for a line placed alone)
    s32 ob = st0->lines[line].object;
    const MeleeGrXf *x = &melee_ground_c(w)->prev[ob < MELEE_GR_OBJS ? ob : j];
    StageObject po = { .offset = x->off };
    memcpy(po.lin, x->lin, sizeof po.lin);
    const StageLine *ln = &st.lines[line];
    Vec2 a0 = stage_obj_point(&po, st.verts[ln->v0].pos), a1 = stage_obj_point(&po, st.verts[ln->v0 + 1].pos);
    Vec2 b0 = stage_line_p0(&st, line), b1 = stage_line_p1(&st, line);
    f32 dx = a1.x - a0.x, dy = a1.y - a0.y;
    f32 fx = p.x - a0.x, fy = p.y - a0.y;
    f32 d2 = dy * dy + dx * dx;
    Vec2 out;
    if (sm_absf(d2) > 0.0001F) {
        f32 t = (dy * fy + dx * fx) / d2;
        if (t > 1.0F) t = 1.0F;
        else if (t < 0.0F) t = 0.0F;
        out.x = p.x + (1.0F - t) * (b0.x - a0.x) + t * (b1.x - a1.x);
        out.y = p.y + (1.0F - t) * (b0.y - a0.y) + t * (b1.y - a1.y);
    } else {
        out.x = p.x + (b0.x - a0.x) + (b1.x - a0.x);
        out.y = p.y + (b0.y - a0.y) + (b1.y - a0.y);
    }
    *speed = (Vec2){ out.x - p.x, out.y - p.y };
    return true;
}

Vec2 melee_line_remap(const World *w, const Stage *st, s32 line, Vec2 p)
{
    const u8 *d = gdesc(w);
    if (!d || !stage_line_own(st, line)) return p;
    s32 j = melee_line_joint(w, line);
    s32 nb, kind = (s32)gd(d, MELEE_GD_KIND);
    const Bind *bs = binds(kind, &nb);
    // Kongo Jungle's bridge (joint 4) is placed vertex by vertex: mpJointSetB10(4) marks it moving
    bool bound = kind == MELEE_GR_KONGO && j == KG_BRIDGE_JOINT;
    for (s32 i = 0; i < nb && !bound; i++) bound = bs[i].joint == j;
    Vec2 sp;
    if (!bound || !melee_ground_speed(w, line, p, &sp)) return p;
    return (Vec2){ p.x + sp.x, p.y + sp.y };
}

// --- the render side's view -----------------------------------------------------------------------

s32 melee_ground_gobj_state(const World *w, s32 map_id)
{
    const u8 *d = gdesc(w);
    if (d && gd(d, MELEE_GD_KIND) == MELEE_GR_CORNERIA) {
        f32 x;
        return (map_id == 8 || map_id == 9 || map_id == 4) && !melee_ground_corneria_bg(w, map_id, &x) ? -1 : 0;
    }
    if (!d || gd(d, MELEE_GD_KIND) != MELEE_GR_PSTADIUM) return 0;
    // Pokemon Stadium: the neutral form (5) and the transformations (3 fire, 4 grass, 6 rock, 9
    // water with its parts 7 and 8) exist while they're the current form or the one growing in
    const MeleePsState *s = &melee_ground_c(w)->u.ps;
    s32 form = map_id == 7 || map_id == 8 ? 9 : map_id;
    if (form != 3 && form != 4 && form != 5 && form != 6 && form != 9) return 0;
    return (s->cur == form || (s->next && s->next == form)) ? 1 : -1;
}

bool melee_ground_gobj_mtx(const World *w, s32 map_id, s32 jobj, f32 out[3][4])
{
    const u8 *d = gdesc(w);
    if (!d) return false;
    // Kongo Jungle's moving joints come as locals (melee_ground_gobj_locals), its floats as
    // melee_ground_floats; Poke Floats' balloons are drawn from GObj 4's animation, render side
    if (gd(d, MELEE_GD_KIND) == MELEE_GR_KONGO || gd(d, MELEE_GD_KIND) == MELEE_GR_PURA) return false;
    s32 nb;
    const Bind *bs = binds((s32)gd(d, MELEE_GD_KIND), &nb);
    const DataArena *a = world_data(w, SM_GAME_MELEE);
    f32 scale = gdf(d, MELEE_GD_SCALE);
    // the bound joint nearest above `jobj` (or itself) among the GObj's bindings
    s32 best = -1;
    Chain c, cb, cbest;
    for (s32 i = 0; i < nb; i++) {
        const Bind *b = &bs[i];
        if (b->gobj != map_id) continue;
        DataAddr ent = gobj_entry(a, bind_map_head(d, b), b->gobj);
        if (!chain_find(a, ent, jobj, &c) || !chain_find(a, ent, b->jobj, &cb)) continue;
        if (cb.n > c.n || cb.joint[cb.n - 1] != c.joint[cb.n - 1]) continue;   // not an ancestor
        if (best < 0 || cb.n > cbest.n) {
            best = i;
            cbest = cb;
        }
    }
    if (best < 0) return false;
    const Bind *b = &bs[best];
    Override o;
    if (!bind_override(w, b, &o)) return false;
    MeleeMtx m;
    chain_mtx(w, a, &cbest, cbest.n - 1, scale, &o, stage_clip(w), best, melee_ground_c(w)->frame, &m);
    // below the bound joint: the rest of the chain at rest (HSD_JObjMakeMatrix, one joint at a time)
    for (s32 k = cbest.n; k < c.n; k++) {
        BonePose bp[2];
        s16 par[2] = { -1, 0 };
        memset(bp, 0, sizeof bp);
        bp[0].s = v3(1.0F, 1.0F, 1.0F);
        bone_rest(a, c.joint[k], &bp[1]);
        Skeleton sk = { .njoints = 2, .parent = par };
        MeleeMtx lm[2], r;
        mskel_world_all(&sk, bp, lm);
        for (int row = 0; row < 3; row++)
            for (int col = 0; col < 4; col++)
                r.m[row][col] = m.m[row][0] * lm[1].m[0][col] + m.m[row][1] * lm[1].m[1][col] +
                                m.m[row][2] * lm[1].m[2][col] + (col == 3 ? m.m[row][3] : 0.0F);
        m = r;
    }
    memcpy(out, m.m, sizeof m.m);
    return true;
}

s32 melee_ground_gobj_locals(const World *w, s32 map_id, MeleeGrLocal *out, s32 max)
{
    const u8 *d = gdesc(w);
    if (!d || gd(d, MELEE_GD_KIND) != MELEE_GR_KONGO || map_id != 10) return 0;
    return kg_locals(&melee_ground_c(w)->u.kg, out, max);
}

s32 melee_ground_floats(const World *w, MeleeGrFloat *out, s32 max)
{
    const u8 *d = gdesc(w);
    if (!d || gd(d, MELEE_GD_KIND) != MELEE_GR_KONGO) return 0;
    const MeleeKgState *k = &melee_ground_c(w)->u.kg;
    s32 n = 0;
    for (s32 i = 0; i < MELEE_KG_FLOATS && n < max; i++) {
        const MeleeKgFloat *f = &k->f[i];
        if (!f->map) continue;
        bool log = f->map == 1 || f->map == 2;
        out[n++] = (MeleeGrFloat){ f->map, (s16)(log && f->state == 1 ? -1 : log && f->state == 2 ? 1 : 0), f->t0, f->x };
    }
    return n;
}

bool melee_ground_float_mtx(const World *w, s32 map, u32 t0, f32 out[3][4])
{
    const u8 *d = gdesc(w);
    if (!d || gd(d, MELEE_GD_KIND) != MELEE_GR_KONGO) return false;
    const MeleeKgState *k = &melee_ground_c(w)->u.kg;
    for (s32 i = 0; i < MELEE_KG_FLOATS; i++) {
        MeleeMtx m;
        if (k->f[i].map != map || k->f[i].t0 != t0 || !kg_float_mtx(w, &k->f[i], false, &m)) continue;
        memcpy(out, m.m, sizeof m.m);
        return true;
    }
    return false;
}

s32 melee_ground_cam_subjects(const World *w, Vec2 *pos, bool *active, s32 max)
{
    const u8 *d = gdesc(w);
    if (!d || gd(d, MELEE_GD_KIND) != MELEE_GR_PURA) return 0;
    const DataArena *a = world_data(w, SM_GAME_MELEE);
    const MeleeGrState *g = melee_ground_c(w);
    const Clip *clip = stage_clip(w);
    s32 n = 0;
    // grPura_80212EF4: GObj 4's joints 1..25 (the root's children, but the last), each the subject
    // of a balloon; joint i + 1 is bind i's
    for (s32 i = 0; i < MELEE_GR_CAM_SUBJECTS && n < max; i++, n++) {
        Chain c;
        pos[n] = (Vec2){ 0.0F, 0.0F };
        active[n] = false;
        if (!chain_find(a, gobj_entry(a, gd(d, MELEE_GD_MAPHEAD), 4), i + 1, &c)) continue;
        Override o;
        memset(&o, 0, sizeof o);
        o.uniform = true;
        MeleeMtx m;
        chain_mtx(w, a, &c, c.n - 1, gdf(d, MELEE_GD_SCALE), &o, clip, i, g->frame, &m);
        pos[n] = (Vec2){ m.m[0][3], m.m[1][3] };
        active[n] = !chain_hidden(a, &c, c.n - 1, clip, i, g->frame);
    }
    return n;
}

// --- match setup: the descriptor, the bound joints' animation baked ---------------------------------

// HSD_Spline (spline.h): type u8, numcv s16, tension, cv (Vec3[]), totalLength, segLength (f32[]),
// segPoly (f32[5][])
typedef struct Spline {
    const DataArena *a;
    u8 type;
    s16 numcv;
    f32 tension, total;
    DataAddr cv, seglen, segpoly;
} Spline;

static Vec3 spl_cv(const Spline *s, s32 i)
{
    const u8 *p = data_ptr(s->a, s->cv + 12u * (u32)i);
    return v3(be_f32(p), be_f32(p + 4), be_f32(p + 8));
}

// ref: spline.c:splArcLengthPolynomial
static f32 spl_poly(const Spline *s, s32 idx, f32 t)
{
    const u8 *c = data_ptr(s->a, s->segpoly + 20u * (u32)idx);
    f32 t2 = t * t, t3 = t2 * t, t4 = t3 * t;
    f32 r = (be_f32(c) * t4) + (be_f32(c + 4) * t3) + (be_f32(c + 8) * t2) + (be_f32(c + 12) * t) + be_f32(c + 16);
    if (r < 0.0F && r > -0.001F) r = 0.0F;
    return sm_sqrtf(r);
}

static f32 spl_seglen(const Spline *s, s32 i) { return be_f32(data_ptr(s->a, s->seglen + 4u * (u32)i)); }

// ref: spline.c:splArcLengthGetParameter
static f32 spl_param(const Spline *s, f32 u)
{
    if (u <= 0.0F) return 0.0F;
    if (u >= 1.0F) return 1.0F;
    s32 idx = 0;
    while (spl_seglen(s, idx + 1) < u) idx++;
    f32 l0 = spl_seglen(s, idx), l1 = spl_seglen(s, idx + 1);
    f32 result = 0.0F;
    if (s->type == 0) {
        result = (u - l0) / (l1 - l0);
    } else {
        f32 start = 0.0F, end = 1.0F;
        f32 left = s->total * (u - l0);
        while (sm_absf(start - end) >= 0.00001F) {
            result = (start + end) / 2.0F;
            f32 dx = (result - start) / 8.0F;
            f32 mid = 0.0F, t = start + dx;
            for (s32 i = 2; i <= 8; ++i) {
                mid += (!(i & 1) ? 4.0F : 2.0F) * spl_poly(s, idx, t);
                t += dx;
            }
            f32 simpson = dx * (mid + spl_poly(s, idx, start) + spl_poly(s, idx, result)) / 3.0F;
            if (left < 0.00001F + simpson) {
                end = result;
            } else {
                start = result;
                left -= simpson;
            }
        }
    }
    return (result + (f32)idx) / ((f32)s->numcv - 1.0F);
}

static Vec3 spl_mix(const Vec3 c[4], f32 b0, f32 b1, f32 b2, f32 b3)
{
    return v3((c[0].x * b0) + (c[1].x * b1) + (c[2].x * b2) + (c[3].x * b3),
              (c[0].y * b0) + (c[1].y * b1) + (c[2].y * b2) + (c[3].y * b3),
              (c[0].z * b0) + (c[1].z * b1) + (c[2].z * b2) + (c[3].z * b3));
}

// ref: spline.c:splGetSplinePoint (splGetBezierPoint, splGetBSplinePoint, splGetCardinalPoint)
static Vec3 spl_point(const Spline *s, f32 u)
{
    Vec3 c[4];
    if (u < 0.0F || u > 1.0F) return v3(0.0F, 0.0F, 0.0F);
    if (u < 1.0F) {
        f32 t = u * (f32)(s->numcv - 1);
        s16 idx = (s16)t;
        t = t - (f32)idx;
        switch (s->type) {
        case 0:
            c[0] = spl_cv(s, idx);
            c[1] = spl_cv(s, idx + 1);
            return v3((t * (c[1].x - c[0].x)) + c[0].x, (t * (c[1].y - c[0].y)) + c[0].y, (t * (c[1].z - c[0].z)) + c[0].z);
        case 1: {
            for (int k = 0; k < 4; k++) c[k] = spl_cv(s, idx * 3 + k);
            f32 u1 = 1.0F - t, u2 = t * t, u12 = u1 * u1;
            return spl_mix(c, u12 * u1, 3.0F * t * u12, 3.0F * u2 * u1, u2 * t);
        }
        case 2: {
            for (int k = 0; k < 4; k++) c[k] = spl_cv(s, idx + k);
            f32 u2 = t * t, u3 = u2 * t, u1 = 1.0F - t, k6 = 1.0F / 6.0F;
            return spl_mix(c, k6 * u1 * u1 * u1, k6 * (4.0F + (3.0F * u3 - 6.0F * u2)), k6 * (3.0F * (-u3 + u2 + t) + 1.0F),
                           k6 * u3);
        }
        case 3: {
            for (int k = 0; k < 4; k++) c[k] = spl_cv(s, idx + k);
            f32 u2 = t * t, u3 = u2 * t, te = s->tension;
            return spl_mix(c, te * (-u3 + 2.0F * u2 - t), ((2.0F - te) * u3) + ((te - 3.0F) * u2) + 1.0F,
                           ((te - 2.0F) * u3) + ((3.0F - (2.0F * te)) * u2) + (te * t), te * (u3 - u2));
        }
        default: return v3(0.0F, 0.0F, 0.0F);
        }
    }
    s32 idx = s->numcv - 1;
    switch (s->type) {
    case 0: return spl_cv(s, idx);
    case 1: return spl_cv(s, idx * 3);
    case 3: return spl_cv(s, idx + 1);
    default: {   // splGetBSplinePoint(&cv[idx] - 1, 1.0)
        for (int k = 0; k < 4; k++) c[k] = spl_cv(s, idx - 1 + k);
        f32 k6 = 1.0F / 6.0F;
        return spl_mix(c, 0.0F, k6 * (4.0F + (3.0F - 6.0F)), k6 * (3.0F * (-1.0F + 1.0F + 1.0F) + 1.0F), k6);
    }
    }
}

typedef struct TrackBuf { AnimTrack *t; u16 n, cap; } TrackBuf;

static void add_sampled(TrackBuf *tb, u16 joint, u8 ch, f32 *samples, u32 n)
{
    if (tb->n == tb->cap) {
        tb->cap = tb->cap ? (u16)(tb->cap * 2) : 8;
        tb->t = realloc(tb->t, sizeof *tb->t * tb->cap);
    }
    AnimTrack *t = &tb->t[tb->n++];
    memset(t, 0, sizeof *t);
    t->joint = joint;
    t->channel = ch;
    t->form = SM_TRACK_SAMPLED;
    t->nseg = (u16)n;
    t->sample = samples;
}

// The depth-first index (Ground_801C3FA4's) of the joint at `target` in a tree, -1 if absent.
static s32 joint_index(const DataArena *a, DataAddr j, DataAddr target, s32 *count)
{
    for (; j; j = be_u32(data_ptr(a, j) + 0xC)) {
        if (j == target) return *count;
        (*count)++;
        DataAddr child = be_u32(data_ptr(a, j) + 0x8);
        if (child && !(be_u32(data_ptr(a, j) + 0x4) & JOBJ_INSTANCE)) {
            s32 r = joint_index(a, child, target, count);
            if (r >= 0) return r;
        }
    }
    return -1;
}

// A chain joint's animation (AObjDesc: flags, end frame, FObjDescs, obj_id) sampled at every whole
// frame up to its end: the frames an AObj started at 0 with rate 1 shows. `c` is the chain from the
// GObj's root (in `entry`) and `k` this joint's place on it.
static void bake_joint(const DataArena *a, DataAddr entry, const Chain *c, s32 k, bool loop_forced, u16 id, TrackBuf *tb,
                       f32 *length, bool branch)
{
    DataAddr aj = c->anim[k];
    DataAddr ad = be_u32(data_ptr(a, aj) + 0x8);
    if (!ad) return;
    const u8 *ao = data_ptr(a, ad);
    u32 flags = be_u32(ao);
    f32 end = be_f32(ao + 0x4);
    DataAddr fo = be_u32(ao + 0x8), objid = be_u32(ao + 0xC);
    bool loop = loop_forced || (flags & AOBJ_LOOP);
    if (end <= 0.0F || end > 20000.0F) return;
    u32 n = (u32)end + 1u;
    if (end > *length) *length = end;
    u16 jid = (u16)(id | (loop ? TRACK_LOOP : 0));
    static const s8 kCh[11] = { -1, SM_CH_ROT_X, SM_CH_ROT_Y, SM_CH_ROT_Z, -1, SM_CH_TRA_X, SM_CH_TRA_Y,
                                SM_CH_TRA_Z, SM_CH_SCA_X, SM_CH_SCA_Y, SM_CH_SCA_Z };
    for (; fo; fo = be_u32(data_ptr(a, fo))) {
        u8 type = data_ptr(a, fo)[0xC];
        if (type == 4 && objid) {
            // HSD_A_J_PATH (jobj.c:JObjUpdateFunc): the joint's translation is the point at that
            // fraction of the arc length of the spline of the joint obj_id names (splArcLengthPoint)
            DataAddr sp = be_u32(data_ptr(a, objid) + 0x10);
            if (!sp) continue;
            const u8 *q = data_ptr(a, sp);
            Spline s = { .a = a, .type = q[0], .numcv = be_s16(q + 2), .tension = be_f32(q + 4), .cv = be_u32(q + 8),
                         .total = be_f32(q + 0xC), .seglen = be_u32(q + 0x10), .segpoly = be_u32(q + 0x14) };
            // HSD_JObjMakeMatrix: a path joint's world translation is the spline joint's world matrix
            // times the point; baked as the translation that gives it under the joint's parent (both
            // at rest, from the GObj's root)
            s32 cnt = 0, si = joint_index(a, be_u32(data_ptr(a, entry)), objid, &cnt);
            Chain sc;
            MeleeMtx ms, mp, mpi;
            if (si < 0 || !chain_find(a, entry, si, &sc)) continue;
            chain_mtx(NULL, a, &sc, sc.n - 1, 1.0F, NULL, NULL, -1, 0, &ms);
            if (k > 0) {
                chain_mtx(NULL, a, c, k - 1, 1.0F, NULL, NULL, -1, 0, &mp);
                mskel_mtx_inverse(&mp, &mpi);
            }
            f32 *xs = malloc(n * sizeof *xs), *ys = malloc(n * sizeof *ys), *zs = malloc(n * sizeof *zs);
            for (u32 f = 0; f < n; f++) {
                f32 u = 0.0F;
                melee_fobj_eval(a, fo, (f32)f, &u);
                if (u < 0.0F) u = 0.0F;
                if (u > 1.0F) u = 1.0F;
                Vec3 p = mskel_mtx_point(&ms, spl_point(&s, spl_param(&s, u)));
                if (k > 0) p = mskel_mtx_point(&mpi, p);
                xs[f] = p.x;
                ys[f] = p.y;
                zs[f] = p.z;
            }
            add_sampled(tb, jid, SM_CH_TRA_X, xs, n);
            add_sampled(tb, jid, SM_CH_TRA_Y, ys, n);
            add_sampled(tb, jid, SM_CH_TRA_Z, zs, n);
        } else if ((type < 11 && kCh[type] >= 0) || (type == 12 && branch)) {
            // (HSD_A_J_BRANCH, 12: only where the stage hides joints by it, Poke Floats)
            f32 *v = malloc(n * sizeof *v);
            for (u32 f = 0; f < n; f++) {
                v[f] = 0.0F;
                melee_fobj_eval(a, fo, (f32)f, &v[f]);
            }
            add_sampled(tb, jid, type == 12 ? (u8)CH_BRANCH : (u8)kCh[type], v, n);
        }
    }
}

DataAddr melee_ground_import(MatchAssets *ma, DataArena *arena, const MeleeStageSrc *src)
{
    u32 words[MELEE_GD_COUNT];
    memset(words, 0, sizeof words);
    union { f32 f; u32 u; } sc = { src->scale };
    words[MELEE_GD_KIND] = (u32)src->kind;
    words[MELEE_GD_SCALE] = sc.u;
    words[MELEE_GD_COLL] = src->coll;
    words[MELEE_GD_MAPHEAD] = src->map_head;
    words[MELEE_GD_YAKU] = src->yaku;
    words[MELEE_GD_NJOINTS] = (u32)src->njoints;
    words[MELEE_GD_DYN_START] = (u32)src->dyn_start;
    words[MELEE_GD_DYN_COUNT] = (u32)src->dyn_count;
    words[MELEE_GD_DYN_OBJ] = (u32)src->dyn_obj;
    words[MELEE_GD_LINE_OBJ] = (u32)src->line_obj;
    for (int i = 0; i < MELEE_GR_EXTRA_DATS; i++) words[MELEE_GD_EXTRA + i] = src->extra[i];
    words[MELEE_GD_OWN_OBJ] = (u32)src->own_obj;
    words[MELEE_GD_OWN_COUNT] = (u32)src->own_count;
    words[MELEE_GD_OWN_LINES] = src->own_lines;
    // The stage's Yaku item: ALDYakuAll[i] is state i's script (ground.c: the stage loader, i from 1); state 2 is the damage one
    if (src->yaku_all) {
        DataAddr sc = be_u32(data_ptr(arena, src->yaku_all) + 4u * 2u);
        if (sc && (src->kind == MELEE_GR_GARDEN || src->kind == MELEE_GR_CORNERIA))
            words[MELEE_GD_YAKU_SCRIPT] = match_assets_add_script(ma, melee_item_script_translate(arena, sc, "yaku", NULL));
    }

    // The stage's own item articles (ground.c: it_8026B40C over itemdata): Corneria's lasers. Kept as MeleeArticle records in the
    // arena, in itemdata order (the Arwings' laser, then the Great Fox's), found again by their kind (melee_ground_article_index)
    if (src->itemdata && src->kind == MELEE_GR_CORNERIA) {
        MeleeArticle arts[MELEE_GR_ARTICLES];
        s32 n = 0;
        for (; n < MELEE_GR_ARTICLES; n++) {
            DataAddr rec = be_u32(data_ptr(arena, src->itemdata) + 4u * (u32)n);
            if (!rec) break;
            s32 kind = (s32)be_u32(data_ptr(arena, rec));
            melee_article_load(arena, ma, be_u32(data_ptr(arena, rec) + 4), kind, melee_gr_item_name(kind), &arts[n]);
            // Item.scl: the stage's scale (it_802EAF34 / it_802EA... set ip->scl = Ground_801C0498 before the first state)
            arts[n].scl = kind == 235 ? src->scale : 1.0F;   // (the Arwing's laser sets its JObj's scale itself each frame: Ground scale * its Arwing's)
        }
        for (s32 k = n; k < MELEE_GR_ARTICLES; k++) memset(&arts[k], 0, sizeof arts[k]), arts[k].kind = -1;
        words[MELEE_GD_ARTICLES] = data_arena_add(arena, arts, sizeof arts);
    }

    // The bound joints' animation (each GObj's animation 0, as grAnime_801C8138 starts it; the
    // map_head's per-animation flag makes it loop)
    s32 nb;
    const Bind *bs = binds(src->kind, &nb);
    TrackBuf tb = { 0 };
    f32 length = 0.0F;
    for (s32 i = 0; i < nb; i++) {
        const Bind *b = &bs[i];
        DataAddr mh = b->dat == 0 ? src->map_head : src->extra[b->dat - 1];
        DataAddr ent = gobj_entry(arena, mh, b->gobj);
        Chain c;
        if (!chain_find(arena, ent, b->jobj, &c)) continue;
        DataAddr x28 = be_u32(data_ptr(arena, ent) + 0x28);
        bool loop = x28 && data_ptr(arena, x28)[0];
        for (s32 k = 0; k < c.n; k++)
            if (c.anim[k]) bake_joint(arena, ent, &c, k, loop, (u16)(i * MAX_CHAIN + k), &tb, &length, src->kind == MELEE_GR_PURA);
    }
    // the other chains the stage follows (extras), in their animation sets
    s32 nx;
    const Extra *xs = extras(src->kind, &nx);
    for (s32 i = 0; i < nx; i++) {
        const Extra *x = &xs[i];
        DataAddr ent = gobj_entry(arena, src->map_head, x->gobj);
        Chain c;
        if (!chain_find_set(arena, ent, x->jobj, x->set, &c)) continue;
        DataAddr x28 = be_u32(data_ptr(arena, ent) + 0x28);
        bool loop = x28 && data_ptr(arena, x28)[x->set];
        for (s32 k = 0; k < c.n; k++)
            if (c.anim[k]) bake_joint(arena, ent, &c, k, loop, (u16)((nb + i) * MAX_CHAIN + k), &tb, &length, false);
    }
    if (tb.n) {
        Clip *clip = calloc(1, sizeof *clip);
        clip->name = strdup("melee_stage");
        clip->length = length;
        clip->ntracks = tb.n;
        clip->tracks = tb.t;
        words[MELEE_GD_CLIP] = match_assets_add_clip(ma, clip);
    }
    u8 be[4 * MELEE_GD_COUNT];
    for (int i = 0; i < MELEE_GD_COUNT; i++) {
        be[4 * i] = (u8)(words[i] >> 24);
        be[4 * i + 1] = (u8)(words[i] >> 16);
        be[4 * i + 2] = (u8)(words[i] >> 8);
        be[4 * i + 3] = (u8)words[i];
    }
    return data_arena_add(arena, be, sizeof be);
}

// --- trace export (probes/TRACE.md §2.6, melee_probe.c dump_stage) --------------------------------

void melee_ground_trace(const World *w, FILE *o)
{
    const u8 *d = gdesc_any(w);
    if (!d) return;
    const MeleeGrState *g = melee_ground_c(w);
    const DataArena *a = world_data(w, SM_GAME_MELEE);
    Stage st = world_stage_view(w);
    s32 nb;
    const Bind *bs = binds((s32)gd(d, MELEE_GD_KIND), &nb);
    u32 on = 0;
    bool moves = melee_gr_moves((s32)gd(d, MELEE_GD_KIND));
    for (s32 i = 0; i < nb; i++)
        if (!moves || (JOINT_ON(g, bs[i].joint) && !((g->hidden >> bs[i].joint) & 1u)))
            on |= 1u << bs[i].joint;   // a static stage's are always on
    fprintf(o, ",\"stage\":{\"on\":%u,\"joints\":{", on);
    const Clip *clip = stage_clip(w);
    DataAddr coll = gd(d, MELEE_GD_COLL);
    DataAddr mlines = be_u32(data_ptr(a, coll) + 0x8);
    DataAddr mjoints = be_u32(data_ptr(a, coll) + 0x24);
    bool first = true;
    for (s32 j = 0; j < 32; j++) {
        if (!(on & (1u << j))) continue;
        fprintf(o, "%s\"%d\":{", first ? "" : ",", j);
        first = false;
        // the bound joint's own animation frame (its AObj's), where it has one
        s32 bi = -1;
        for (s32 i = 0; i < nb; i++)
            if (bs[i].joint == j) bi = i;
        bool framed = false;
        for (u16 t = 0; clip && bi >= 0 && t < clip->ntracks && !framed; t++) {
            const AnimTrack *tr = &clip->tracks[t];
            u16 id = tr->joint & (u16)~TRACK_LOOP;
            if (id / MAX_CHAIN != (u16)bi) continue;
            fprintf(o, "\"frame\":%.9g,", aobj_frame(g->frame, (f32)(tr->nseg - 1), (tr->joint & TRACK_LOOP) != 0));
            framed = true;
        }
        // its vertices in the dat's order (MapJoint vtx_start, vtx_count), from the lines using them
        const u8 *mj = data_ptr(a, mjoints + 0x28u * (u32)j);
        s32 v0 = be_s16(mj + 0x24), nv = be_s16(mj + 0x26);
        s16 rs[5], rc[5];
        joint_ranges(w, d, j, rs, rc);
        fputs("\"v\":[", o);
        for (s32 v = v0; v < v0 + nv; v++) {
            Vec2 p = { 0.0F, 0.0F };
            bool found = false;
            for (int r = 0; r < 5 && !found; r++)
                for (s32 l = rs[r]; l < rs[r] + rc[r] && !found; l++) {
                    const u8 *ml = data_ptr(a, mlines + 0x10u * (u32)l);
                    if (be_u16(ml) == (u16)v) { p = stage_line_vert(&st, l, 0); found = true; }
                    else if (be_u16(ml + 2) == (u16)v) { p = stage_line_vert(&st, l, 1); found = true; }
                }
            fprintf(o, "%s%.9g,%.9g", v > v0 ? "," : "", p.x, p.y);
        }
        fputs("]}", o);
    }
    fputc('}', o);
    switch (gd(d, MELEE_GD_KIND)) {
    case MELEE_GR_IZUMI:
        fputs(",\"iz\":[", o);
        for (int i = 0; i < 2; i++)
            fprintf(o, "%s{\"state\":%d,\"timer\":%d,\"height\":%.9g,\"target\":%.9g}", i ? "," : "", g->u.iz[i].state,
                    g->u.iz[i].timer, g->u.iz[i].height, g->u.iz[i].target);
        fputc(']', o);
        break;
    case MELEE_GR_PSTADIUM: {
        const MeleePsState *s = &g->u.ps;
        fprintf(o, ",\"ps\":{\"state\":%d,\"timer\":%d,\"kind\":%d,\"prev\":%d,\"prev2\":%d}", s->state, s->timer, s->kind,
                s->prev, s->prev2);
        break;
    }
    default:
        break;
    }
    fputc('}', o);
}
