// brawl_ground.c — see brawl_ground.h.
#include "brawl_ground.h"
#include "brawl_gimmick.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "brawl_anim.h"
#include "brawl_arc.h"
#include "brawl_brres.h"
#include "brawl_damage.h"
#include "brawl_game.h"
#include "brawl_math.h"
#include "brawl_skel.h"
#include "brawl_sound.h"
#include "sm_be.h"
#include "sm_cache.h"
#include "sm_sim.h"

s32 brawl_gr_kind(const char *stage)
{
    if (!stage) return BRAWL_GR_NONE;
    if (!strcmp(stage, "DOLPIC")) return BRAWL_GR_DOLPIC;
    if (!strcmp(stage, "MANSION")) return BRAWL_GR_MANSION;
    if (!strcmp(stage, "PICTCHAT_en")) return BRAWL_GR_PICTCHAT;
    if (!strcmp(stage, "adv/420101")) return BRAWL_GR_TABUU;
    return BRAWL_GR_NONE;
}

// --- the stage's files ---------------------------------------------------------------------------------------------
// STG<name>.PAC's own archive (child type 1 index 1): its children by type and index, decompressed copies.
#define GR_MAX_CHILD 96
typedef struct GrFiles {
    u32 n;
    u8 type[GR_MAX_CHILD];
    s32 index[GR_MAX_CHILD];
    u8 *buf[GR_MAX_CHILD];
    u32 size[GR_MAX_CHILD];
} GrFiles;

static bool gr_files_load(const BrawlFs *fs, const char *stage, GrFiles *g)
{
    memset(g, 0, sizeof *g);
    char path[128];
    snprintf(path, sizeof path, "stage/melee/STG%s.PAC", stage);
    u32 n;
    u8 *file = brawl_fs_read(fs, path, &n);
    if (!file) return false;
    BrawlArc top;
    if (!brawl_arc_parse(file, n, &top)) {
        free(file);
        return false;
    }
    for (u32 i = 0; i < top.nchildren; i++) {
        if (top.child[i].type != 1 || top.child[i].index != 1) continue;
        u8 *owned = NULL;
        u32 sz;
        const u8 *b = brawl_arc_child_bytes(&top, i, &sz, &owned);
        BrawlArc in;
        if (b && sz >= 4 && !memcmp(b, "ARC", 3) && brawl_arc_parse(b, sz, &in)) {
            for (u32 j = 0; j < in.nchildren && g->n < GR_MAX_CHILD; j++) {
                u8 *o2 = NULL;
                u32 s2;
                const u8 *c = brawl_arc_child_bytes(&in, j, &s2, &o2);
                if (c) {
                    g->type[g->n] = (u8)in.child[j].type;
                    g->index[g->n] = in.child[j].index;
                    g->buf[g->n] = malloc(s2 ? s2 : 1);
                    memcpy(g->buf[g->n], c, s2);
                    g->size[g->n++] = s2;
                }
                free(o2);
            }
            brawl_arc_free(&in);
        }
        free(owned);
        break;
    }
    brawl_arc_free(&top);
    free(file);
    return g->n > 0;
}

static void gr_files_free(GrFiles *g)
{
    for (u32 i = 0; i < g->n; i++) free(g->buf[i]);
    memset(g, 0, sizeof *g);
}

static const u8 *gr_child(const GrFiles *g, u8 type, s32 index, u32 *size)
{
    for (u32 i = 0; i < g->n; i++)
        if (g->type[i] == type && g->index[i] == index) {
            if (size) *size = g->size[i];
            return g->buf[i];
        }
    return NULL;
}

// The collision objects as brawl_stage_load numbers them (brawl_stage.c add_collision): every collision set (type 1,
// recognised by its header) in the archive's order, its objects, then one object for its planes outside any object.
// Each object's model name; returns the count.
static bool is_coll(const u8 *d, u32 n)
{
    if (n < 0x28) return false;
    s32 np = be_s16(d), npl = be_s16(d + 2), nob = be_s16(d + 4);
    u32 po = be_u32(d + 8), plo = be_u32(d + 12), oo = be_u32(d + 16);
    return np >= 0 && npl >= 0 && nob >= 0 && po == 0x28 && plo == po + 8u * (u32)np && oo == plo + 16u * (u32)npl &&
           oo + 0x6Cu * (u32)nob <= n;
}

#define GR_MAX_OBJ 128
typedef struct GrObjs { s32 n; char model[GR_MAX_OBJ][33]; s16 set[GR_MAX_OBJ]; s16 local[GR_MAX_OBJ]; } GrObjs;

static void gr_objects(const GrFiles *g, GrObjs *o)
{
    memset(o, 0, sizeof *o);
    for (u32 i = 0; i < g->n; i++) {
        const u8 *d = g->buf[i];
        if (g->type[i] != 1 || !is_coll(d, g->size[i])) continue;
        s32 npl = be_s16(d + 2), nob = be_s16(d + 4);
        const u8 *pls = d + be_u32(d + 12), *obs = d + be_u32(d + 16);
        for (s32 k = 0; k < nob && o->n < GR_MAX_OBJ; k++) {
            memcpy(o->model[o->n], obs + 0x6C * k + 0x2C, 32);
            o->set[o->n] = (s16)g->index[i], o->local[o->n] = (s16)k;
            o->n++;
        }
        bool loose = false;
        for (s32 p = 0; p < npl; p++) {
            if (!(be_u16(pls + 16 * p + 12) & 0x10)) continue;   // (a plane not kept makes no line)
            bool in = false;
            for (s32 k = 0; k < nob && !in; k++) {
                s32 first = be_s16(obs + 0x6C * k), cnt = be_s16(obs + 0x6C * k + 2);
                in = p >= first && p < first + cnt;
            }
            loose = loose || !in;
        }
        if (loose && o->n < GR_MAX_OBJ) o->model[o->n][0] = 0, o->set[o->n] = (s16)g->index[i], o->local[o->n] = -1, o->n++;
    }
}

static s32 gr_find_obj(const GrObjs *o, const char *model)
{
    for (s32 i = 0; i < o->n; i++)
        if (!strcmp(o->model[i], model)) return i;
    return -1;
}

static s32 gr_find_set(const GrObjs *o, s16 set)
{
    for (s32 i = 0; i < o->n; i++)
        if (o->set[i] == set) return i;
    return -1;
}

// A 2D affine (world = L p + t) of a posed bone (Mat43 columns as rows: brawl_stage.c aff_of).
typedef struct GrAff { f32 l[4], t[2]; } GrAff;
static GrAff gr_aff(const Mat43 *m) { return (GrAff){ { m->m[0][0], m->m[1][0], m->m[0][1], m->m[1][1] }, { m->m[3][0], m->m[3][1] } }; }

static bool gr_inverse(const GrAff *a, GrAff *out)
{
    f32 det = a->l[0] * a->l[3] - a->l[1] * a->l[2];
    if (det == 0.0F) return false;
    out->l[0] = a->l[3] / det, out->l[1] = -a->l[1] / det, out->l[2] = -a->l[2] / det, out->l[3] = a->l[0] / det;
    out->t[0] = -(out->l[0] * a->t[0] + out->l[1] * a->t[1]);
    out->t[1] = -(out->l[2] * a->t[0] + out->l[3] * a->t[1]);
    return true;
}

static GrAff gr_mul(const GrAff *a, const GrAff *b)   // a after b
{
    GrAff r;
    r.l[0] = a->l[0] * b->l[0] + a->l[1] * b->l[2], r.l[1] = a->l[0] * b->l[1] + a->l[1] * b->l[3];
    r.l[2] = a->l[2] * b->l[0] + a->l[3] * b->l[2], r.l[3] = a->l[2] * b->l[1] + a->l[3] * b->l[3];
    r.t[0] = a->l[0] * b->t[0] + a->l[1] * b->t[1] + a->t[0];
    r.t[1] = a->l[2] * b->t[0] + a->l[3] * b->t[1] + a->t[1];
    return r;
}

// The rest placement brawl_stage.c gives a bone-bound collision object (bound_matrix: the T*Rz*Ry*Rx*S chain of the
// model's own SRTs up to its root), as a 2D affine.
static GrAff gr_loader_rest(const BrawlSkeleton *sk, s32 b)
{
    Mat43 m = { { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 }, { 0, 0, 0 } } };
    for (s32 q = b, guard = 0; q >= 0 && (u32)q < sk->nbones && guard < 64; q = sk->bone[q].parent, guard++) {
        const BrawlBone *bb = &sk->bone[q];
        f32 r[3] = { bb->rot_deg.x * (BRAWL_PI / 180.0F), bb->rot_deg.y * (BRAWL_PI / 180.0F), bb->rot_deg.z * (BRAWL_PI / 180.0F) };
        Mat43 local, acc;
        brawl_mtx_srt(&local, bb->scale, r, bb->trans);
        mat43_mul(&acc, &local, &m);
        m = acc;
    }
    return gr_aff(&m);
}

// |v| from |v|^2 the module's way (d2 * rsqrt(d2), 0 below FLT_MIN): f32 Newton steps, no libm.
static f32 gr_len(f32 d2)
{
    if (!(d2 > 1.1754944e-38F)) return 0.0F;
    f32 r = 1.0F;
    while (r * r * d2 > 2.0F) r *= 0.5F;   // (r*r*d2 in [0.5, 2]: the Newton step converges)
    while (r * r * d2 < 0.5F) r *= 2.0F;
    for (int it = 0; it < 8; it++) r = r * (1.5F - 0.5F * d2 * r * r);
    return d2 * r;
}

// A posed bone of the town as its collision is placed: at the node's position, at its axes' lengths, without its turn. The probe:
// at the stops (where the town turns about the vertical axis only) the fighters stand on the floors at 0.9 their size across, not
// at the turn's projection (0.9 cos 40 at location 2), and during a flight the stop coming in or left behind never sweeps across
// the platforms however the town turns (claim brawl.stage.dolpic-stop-collision).
static GrAff gr_aff_flat(const Mat43 *m)
{
    f32 l0 = gr_len(m->m[0][0] * m->m[0][0] + m->m[0][1] * m->m[0][1] + m->m[0][2] * m->m[0][2]);
    f32 l1 = gr_len(m->m[1][0] * m->m[1][0] + m->m[1][1] * m->m[1][1] + m->m[1][2] * m->m[1][2]);
    return (GrAff){ { l0, 0.0F, 0.0F, l1 }, { m->m[3][0], m->m[3][1] } };
}

// An object transform (sm_stage.h: world = base + lin * base + offset) as 6 floats: offset x, y, then lin[4].
static void gr_xf_of(const GrAff *a, f32 *x)
{
    x[0] = a->t[0], x[1] = a->t[1];
    x[2] = a->l[0] - 1.0F, x[3] = a->l[1], x[4] = a->l[2], x[5] = a->l[3] - 1.0F;
    for (int q = 2; q < 6; q++)
        if (x[q] < 1e-6F && x[q] > -1e-6F) x[q] = 0.0F;   // (a pure translation stays one)
}

// =====================================================================================================================
// Delfino Plaza (st_dolpic.rel, module 46 in our dumps; research/brawl/stages.md "Delfino Plaza").
// =====================================================================================================================

#define DOL_LEGS 16
#define DOL_STOPS 10          // stop k (1..9) is location k + 1, its collision set 49 + k bound to RantouPoint(k + 1)
#define DOL_ASH 11            // the platforms' grounds: Dodai1, A2, A3, B2, B3, C2, C3, C4, D2, D3, D4
#define DOL_LEG_FRAMES 1201   // the town's CHR0s are 1200 frames; it holds the last one at the stop
#define DOL_DIST_FRAMES 601   // the stop left behind stays 600 frames (stDolpic vf26c: 0x748 = 600)
#define DOL_PREROLL 3         // the module's updates before tick 0's step (its timer is 2217 as tick 0 starts: 2220 set 3 updates before)

// The legs (the town's CHR0 k, the module's scene anim k): from location a to b (StgDolpic_Chikei__Cam<a>_<b>).
static const u8 kDolLeg[DOL_LEGS][2] = { { 1, 2 }, { 1, 3 }, { 2, 4 }, { 2, 5 }, { 3, 5 }, { 3, 6 }, { 4, 7 }, { 5, 7 },
                                          { 5, 8 }, { 6, 8 }, { 7, 9 }, { 7, 10 }, { 8, 9 }, { 8, 10 }, { 9, 1 }, { 10, 1 } };
// The platforms' grounds (stDolpic vf228 2..12): their collision object's model, their layout (0 the floating platform
// Dodai1, 1..4 the soft platforms A..D: the layout byte stage+0x1f5+layout) and the model drawn.
static const struct { const char *coll, *model; u8 layout; } kDolAsh[DOL_ASH] = {
    { "gr2_StgDolpicAshiba_Dodai1", "gr2_StgDolpicAshiba_Dodai1", 0 },
    { "gr2_StgDolpicAshibaA_ashibaA2", "gr2_StgDolpicAshibaA_ashibaA2", 1 },
    { "gr2_StgDolpicAshibaA_ashibaA3", "gr2_StgDolpicAshibaA_ashibaA3", 1 },
    { "gr2_StgDolpicAshibaB_ashibaB2", "gr2_StgDolpicAshibaB_ashibaB2", 2 },
    { "gr2_StgDolpicAshibaB_ashibaB3", "gr2_StgDolpicAshibaB_ashibaB3", 2 },
    { "gr2_StgDolpicAshibaC_ashibaC2", "gr2_StgDolpicAshibaC_ashibaC2", 3 },
    { "gr2_StgDolpicAshibaC_ashibaC3", "gr2_StgDolpicAshibaC_ashibaC3", 3 },
    { "gr2_StgDolpicAshibaC_ashibaC4", "gr2_StgDolpicAshibaC_ashibaC4", 3 },
    { "gr2_StgDolpicAshibaD_ashibaD2", "gr2_StgDolpicAshibaD_ashibaD2", 4 },
    { "gr2_StgDolpicAshibaD_ashibaD3", "gr2_StgDolpicAshibaD_ashibaD3", 4 },
    { "gr2_StgDolpicAshibaD_ashibaD4", "gr2_StgDolpicAshibaD_ashibaD4", 4 },
};

// Descriptor words (BGD_*), after BGD_KIND.
enum {
    BGD_KIND,
    DGD_FLY, DGD_PROB, DGD_STAY, DGD_FADE, DGD_RISE,   // STDT +0x00, +0x08, +0x0C, +0x10, +0x14 (f32 bits)
    DGD_LAYOUT,                                        // .. +10: STDT +0x18..+0x21, the layout of each stop's state (stDolpic vf248)
    DGD_ASH = DGD_LAYOUT + 10,                         // .. + DOL_ASH: each platform ground's collision object, -1 none
    DGD_STOP = DGD_ASH + DOL_ASH,                      // .. + DOL_STOPS: stop k's collision object (k 0 unused), -1 none
    DGD_ASH_XF = DGD_STOP + DOL_STOPS,                 // .. + DOL_ASH: the DataAddr of each platform's 6 floats: its placement (an object transform) before its rise
    DGD_LEG = DGD_ASH_XF + DOL_ASH,                    // .. + DOL_LEGS: the DataAddr of the leg's DOL_LEG_FRAMES x 6 floats: the town's motion relative to its rest pose
    DGD_DIST = DGD_LEG + DOL_LEGS,                     // .. + DOL_LEGS: the DataAddr of DOL_DIST_FRAMES x 6 floats: the stop left behind (the leg's start), 0 none
    DGD_WORDS = DGD_DIST + DOL_LEGS,
};

// The sim state (StageState.game).
typedef struct DolAsh {
    u8 sub, seen, coll, _pad;  // ground +0x150 (its step), +0x178 (the layout byte last seen), collision on
    f32 remain;                // +0x154: frames left of the rise / sink
    f32 frame, stored;         // the Fade colour animation's frame and +0x184 (its frame the step before)
    f32 rate;                  // its rate (+1 fading out, -1 fading in)
    f32 p;                     // +0x17C: the rise / sink's progress
    f32 y;                     // +0x168: the ground's offset
} DolAsh;
typedef struct BrawlGrDolpic {
    u32 kind;
    u8 init, state, anim, cur_layout;   // stage +0x1D8, +0x1D9, +0x1F4
    u8 layout[5];                       // +0x1F5..: per layout 0 appear, 1 shown, 2 sink, 3 hidden
    u8 junction[4];                     // +0x1E0..: the last pick at each junction
    u8 stop, prev, hide, _pad;          // +0x744, +0x745; hide: the town's HideAREA03 / 08 / 10 hidden (bits 0..2)
    u16 coll_on, _pad2;                 // stop k's collision on (bit k; the module's grCollision enable flags)
    f32 timer, delay;                   // +0x1DC, +0x748
    f32 anim_frame;                     // the town's CHR0 frame (its leg is `anim`)
    f32 factor;                         // +0x1E4: the floating platform's rise (the stage positions' blend)
    DolAsh ash[DOL_ASH];
} BrawlGrDolpic;
_Static_assert(sizeof(BrawlGrDolpic) <= SM_STAGE_GAME_BYTES, "BrawlGrDolpic too big for StageState.game");

// --- build ---

typedef struct DolBuild { const BrawlFs *fs; } DolBuild;

// Cached: the STDT words, the objects, then per stop its inverse rest, per leg its frames and its start stop's distances.
#define DOL_CACHE_VERSION 7u

static bool dol_bake(void *user, SmWriter *w, char *err, size_t errlen)
{
    DolBuild *b = user;
    GrFiles g;
    if (!gr_files_load(b->fs, "DOLPIC", &g)) return snprintf(err, errlen, "STGDOLPIC.PAC unreadable"), false;
    u32 ssz, csz;
    const u8 *stdt = gr_child(&g, 1, 20, &ssz);
    const u8 *chk = gr_child(&g, 2, 0, &csz);
    BrawlBres br;
    BrawlSkeleton sk;
    if (!stdt || ssz < 0x14 + 0x22 || memcmp(stdt, "STDT", 4) || !chk || !brawl_bres_open(&br, chk, csz) ||
        !brawl_skeleton_load(&br, "StgDolpic_Chikei", &sk)) {
        gr_files_free(&g);
        return snprintf(err, errlen, "Delfino: no STDT or town model"), false;
    }
    const u8 *p = stdt + 0x14;   // (the STDT header: "STDT", count, 8 bytes, the entry offset 0x14)
    sm_put_f32(w, be_f32(p)), sm_put_f32(w, be_f32(p + 8)), sm_put_f32(w, be_f32(p + 0xC)), sm_put_f32(w, be_f32(p + 0x10));
    sm_put_f32(w, be_f32(p + 0x14));
    for (int k = 0; k < 10; k++) sm_put_u32(w, p[0x18 + k]);
    GrObjs ob;
    gr_objects(&g, &ob);
    for (int i = 0; i < DOL_ASH; i++) sm_put_u32(w, (u32)gr_find_obj(&ob, kDolAsh[i].coll));
    sm_put_u32(w, (u32)-1);
    for (int k = 1; k < DOL_STOPS; k++) sm_put_u32(w, (u32)gr_find_set(&ob, (s16)(49 + k)));
    // Each platform's collision bone as its Fly animation's first frame holds it (the module leaves it there: the
    // probe's fighters stand 0.13 below the soft platforms' rest), relative to the rest placement the loader gave it.
    for (int i = 0; i < DOL_ASH; i++) {
        GrAff rel = { { 1, 0, 0, 1 }, { 0, 0 } };
        for (u32 c = 0; c < g.n; c++) {
            BrawlBres ab;
            BrawlSkeleton ask;
            u32 cs;
            if (g.type[c] != 2 || !brawl_bres_open(&ab, g.buf[c], g.size[c]) || !brawl_bres_find(&ab, "3DModels(NW4R)", kDolAsh[i].model, &cs))
                continue;
            if (!brawl_skeleton_load(&ab, kDolAsh[i].model, &ask)) break;
            const u8 *chr = brawl_bres_file(&ab, "AnmChr(NW4R)", 0, NULL, &cs);
            BrawlClipInfo ci;
            const Clip *cl = chr ? brawl_clip_load(&ab, chr, cs, &ask, &ci) : NULL;
            s32 bn = (s32)ask.nbones - 1;   // (the collision's bone: the model's last, named after it without "gr2_")
            s32 named = brawl_skeleton_find(&ask, kDolAsh[i].model + 4);
            if (named >= 0) bn = named;
            if (cl && bn >= 0 && ask.nbones <= SM_MAX_BONES) {
                Skeleton ac = brawl_skeleton_core(&ask);
                Mat43 ap[SM_MAX_BONES];
                brawl_skel_pose_clip(&ac, cl, 0.0F, -1, false, NULL, ap);
                GrAff a = gr_aff(&ap[bn]), r0 = gr_loader_rest(&ask, bn), rinv;
                if (gr_inverse(&r0, &rinv)) rel = gr_mul(&a, &rinv);
                free((void *)ac.parent), free((void *)ac.rest_translate), free((void *)ac.rest_rotate), free((void *)ac.rest_scale);
            }
            if (cl) brawl_clip_free(cl);
            brawl_skeleton_free(&ask);
            break;
        }
        f32 x[6];
        gr_xf_of(&rel, x);
        for (int q = 0; q < 6; q++) sm_put_f32(w, x[q]);
    }
    // The town: the module draws it at 0.9 its size (grDolpicMainBg vt+0x1CC, 0x8115A50C: the model's scale times the
    // constant at r3-0x3020; the probe's node matrices, stage+0x41C, are the CHR0's pose times 0.9).
    const f32 kTown = 0.9F;
    Skeleton core = brawl_skeleton_core(&sk);
    Mat43 *pose = malloc(sizeof *pose * (sk.nbones ? sk.nbones : 1));
    s32 bone[DOL_STOPS + 1];
    for (int k = 0; k <= DOL_STOPS; k++) {
        char nm[48];
        snprintf(nm, sizeof nm, "StgDolpic_RantouPoint%02d", k);
        bone[k] = brawl_skeleton_find(&sk, nm);
    }
    bool ok = true;
    for (int L = 0; L < DOL_LEGS && ok; L++) {
        char nm[64];
        snprintf(nm, sizeof nm, "StgDolpic_Chikei__Cam%d_%d", kDolLeg[L][0], kDolLeg[L][1]);
        u32 cs;
        const u8 *chr = brawl_bres_find(&br, "AnmChr(NW4R)", nm, &cs);
        BrawlClipInfo ci;
        const Clip *cl = chr ? brawl_clip_load(&br, chr, cs, &sk, &ci) : NULL;
        if (!cl) {
            snprintf(err, errlen, "Delfino: no %s", nm);
            ok = false;
            break;
        }
        // The stops share one parent whose children keep their rest: the motion relative to the rest placement is the
        // same for all of them (the destination's is measured; the legs back to location 1, which have none, use location 2's).
        s32 dst = kDolLeg[L][1] >= 2 ? kDolLeg[L][1] : 2, src = kDolLeg[L][0];
        GrAff r0 = gr_loader_rest(&sk, bone[dst]), rinv;
        gr_inverse(&r0, &rinv);
        for (u32 f = 0; f < DOL_LEG_FRAMES; f++) {
            brawl_skel_pose_clip(&core, cl, (f32)f, -1, false, NULL, pose);
            GrAff a = gr_aff_flat(&pose[bone[dst] >= 0 ? bone[dst] : 0]);
            for (int q = 0; q < 4; q++) a.l[q] *= kTown;
            a.t[0] *= kTown, a.t[1] *= kTown;
            GrAff rel = gr_mul(&a, &rinv);
            f32 x[6];
            gr_xf_of(&rel, x);
            for (int q = 0; q < 6; q++) sm_put_f32(w, x[q]);
        }
        sm_put_u32(w, src >= 2 ? 1u : 0u);
        // The stop left behind (stDolpic vf258, 0x81159294) for the leg's first 600 frames: its collision joints take the
        // module's own matrix (stage+0x714: trans(0, -f31) * scale(stage+0x74C, 0.9 in the probe's dump)) instead of their
        // node's, so it stays at the origin at the town's size and sinks by its node's distance from the origin (f31 =
        // |its stage+0x41C matrix's translation|) as the town flies off.
        GrAff s0 = gr_loader_rest(&sk, bone[src >= 2 ? src : 2]), sinv;
        gr_inverse(&s0, &sinv);
        for (u32 f = 0; src >= 2 && f < DOL_DIST_FRAMES; f++) {
            brawl_skel_pose_clip(&core, cl, (f32)f, -1, false, NULL, pose);
            const Mat43 *m = &pose[bone[src] >= 0 ? bone[src] : 0];
            f32 x = kTown * m->m[3][0], y = kTown * m->m[3][1], z = kTown * m->m[3][2];
            GrAff a = { { kTown, 0.0F, 0.0F, kTown }, { 0.0F, -gr_len(x * x + y * y + z * z) } };
            GrAff rel = gr_mul(&a, &sinv);
            f32 xf[6];
            gr_xf_of(&rel, xf);
            for (int q = 0; q < 6; q++) sm_put_f32(w, xf[q]);
        }
        brawl_clip_free(cl);
    }
    free(pose);
    free((void *)core.parent);
    free((void *)core.rest_translate);
    free((void *)core.rest_rotate);
    free((void *)core.rest_scale);
    brawl_skeleton_free(&sk);
    gr_files_free(&g);
    return ok;
}

static DataAddr dol_build(const BrawlFs *fs, Stage *st, DataArena *ar)
{
    u64 source = brawl_fs_source(fs);
    DolBuild b = { fs };
    u8 *bytes = NULL;
    size_t len = 0;
    char err[160];
    if (source && sm_cache_enabled()) {
        SmCacheKey k = { "brawl", "ground", "DOLPIC", source, DOL_CACHE_VERSION };
        if (!sm_cache_get_or_build(&k, dol_bake, &b, &bytes, &len, NULL, err, sizeof err)) {
            fprintf(stderr, "brawl: %s\n", err);
            return 0;
        }
    } else {
        SmWriter w = { 0 };
        if (!dol_bake(&b, &w, err, sizeof err)) {
            free(w.buf);
            fprintf(stderr, "brawl: %s\n", err);
            return 0;
        }
        bytes = w.buf, len = w.len;
    }
    SmReader r = { bytes, len, 0, false };
    u8 desc[4 * DGD_WORDS];
    memset(desc, 0, sizeof desc);
    be_w32(desc, BRAWL_GR_DOLPIC);
    for (int i = DGD_FLY; i < DGD_ASH_XF; i++) be_w32(desc + 4 * i, sm_get_u32(&r));
    for (int i = 0; i < DOL_ASH; i++) {
        u8 x[24];
        for (int q = 0; q < 6; q++) be_w32(x + 4 * q, sm_get_u32(&r));
        be_w32(desc + 4 * (DGD_ASH_XF + i), data_arena_add(ar, x, sizeof x));
    }
    u8 *fr = malloc(24u * DOL_LEG_FRAMES);
    for (int L = 0; L < DOL_LEGS && !r.bad; L++) {
        for (u32 q = 0; q < 6u * DOL_LEG_FRAMES; q++) be_w32(fr + 4 * q, sm_get_u32(&r));
        be_w32(desc + 4 * (DGD_LEG + L), data_arena_add(ar, fr, 24u * DOL_LEG_FRAMES));
        if (sm_get_u32(&r)) {
            for (u32 q = 0; q < 6u * DOL_DIST_FRAMES; q++) be_w32(fr + 4 * q, sm_get_u32(&r));
            be_w32(desc + 4 * (DGD_DIST + L), data_arena_add(ar, fr, 24u * DOL_DIST_FRAMES));
        }
    }
    free(fr);
    bool ok = !r.bad && r.pos == r.len;
    free(bytes);
    if (!ok) return 0;
    // the start: the floating platform and layout A up, the rest down and off; the stops off (the step places them)
    for (int i = 0; i < DOL_ASH; i++) {
        s32 o = (s32)be_u32(desc + 4 * (DGD_ASH + i));
        if (o < 0 || o >= st->nobjects) continue;
        const u8 *x = data_ptr(ar, (DataAddr)be_u32(desc + 4 * (DGD_ASH_XF + i)));
        StageObject *so = &st->objects[o];
        so->offset = (Vec2){ be_f32(x), be_f32(x + 4) };
        for (int c = 0; c < 4; c++) so->lin[c] = be_f32(x + 8 + 4 * c);
        if (kDolAsh[i].layout <= 1) continue;
        so->flags |= SM_OBJ_OFF;
        so->offset.y -= be_f32(desc + 4 * DGD_RISE);
    }
    for (int k = 1; k < DOL_STOPS; k++) {
        s32 o = (s32)be_u32(desc + 4 * (DGD_STOP + k));
        if (o >= 0 && o < st->nobjects) st->objects[o].flags |= SM_OBJ_OFF;
    }
    return data_arena_add(ar, desc, sizeof desc);
}

// --- step ---

static f32 dw(const u8 *d, int i) { return be_f32(d + 4 * i); }
static s32 di(const u8 *d, int i) { return (s32)be_u32(d + 4 * i); }

// nw4r SinFIdx of a quarter turn's fraction, the module's quantised way: (int)(16384 p) / 256 (stDolpic vf24c, the platforms' step)
static f32 dol_sin(f32 p) { return brawl_sin_fidx(0.00390625F * (f32)(s32)(16384.0F * p)); }

static f32 dol_randf(World *w)
{
    f32 r = (f32)((rng_gameplay(w, -1, "dolpic_route", 0) & 0x7FFFFFFFu) >> 8) * (1.0F / 8388608.0F);
    return r;
}

// The next leg at a junction (stDolpic vf244, 0x81157CB4): the junction's last pick j: a draw under the stage's probability
// repeats it, else the other; no pick yet: even odds. (The draw is made whichever way.)
static u8 dol_pick(World *w, const u8 *d, u8 j, u8 ja, u8 sa, u8 sb)
{
    f32 r = dol_randf(w), pr = dw(d, DGD_PROB);
    if (j == ja) return r < pr ? sa : sb;
    if (j == ja + 1) return r < pr ? sb : sa;
    return r < 0.5F ? sa : sb;
}

static void dol_next(World *w, const u8 *d, BrawlGrDolpic *s)
{
    switch (s->state) {
    case 0: s->state = dol_randf(w) < 0.5F ? 1 : 3; break;
    case 2: s->state = dol_pick(w, d, s->junction[1], 4, 5, 7); break;
    case 4: s->state = dol_pick(w, d, s->junction[1], 5, 9, 11); break;
    case 6: dol_randf(w), s->state = 13; break;
    case 8: case 10: s->state = dol_pick(w, d, s->junction[2], 7, 15, 17); break;
    case 12: dol_randf(w), s->state = 19; break;
    case 14: case 16: s->state = dol_pick(w, d, s->junction[3], 9, 21, 23); break;
    case 18: case 20: s->state = dol_pick(w, d, s->junction[3], 9, 25, 27); break;
    case 22: case 26: dol_randf(w), s->state = 29; break;
    case 24: case 28: dol_randf(w), s->state = 31; break;
    case 30: case 32: s->state = dol_pick(w, d, s->junction[0], 2, 1, 3); break;
    default: break;
    }
}

// stDolpic vf26c (0x81159F40): a stop's collision on (it waits for the stop left behind to go) or the stop left (it stays 600
// frames); stop 0: every stop off.
static void dol_stop(BrawlGrDolpic *s, u8 k, bool on, u8 *coll_on)
{
    if (k == 0) {
        for (int i = 0; i < DOL_STOPS; i++) coll_on[i] = on;
        s->stop = 0;
        return;
    }
    if (on) {
        if (!s->prev) coll_on[k] = 1;
        s->stop = k;
    } else {
        s->prev = s->stop, s->delay = 600.0F, s->stop = 0;
    }
}

// The odd states start a leg (stDolpic vf240 0x81156F38): the junction's pick, the town's leg, the state waiting at its
// end, the stop it arrives at (0: the legs back to the start, which have none).
static const struct { u8 j, jv, leg, next, stop; } kDolOdd[16] = {
    { 0, 2, 0, 2, 1 },   { 0, 3, 1, 4, 2 },   { 1, 4, 2, 6, 3 },   { 1, 5, 3, 8, 4 },   { 1, 5, 4, 10, 4 },  { 1, 6, 5, 12, 5 },
    { 2, 7, 6, 14, 6 },  { 2, 7, 7, 16, 6 },  { 2, 8, 8, 18, 7 },  { 2, 8, 9, 20, 7 },  { 3, 9, 10, 22, 8 }, { 3, 10, 11, 24, 9 },
    { 3, 9, 12, 26, 8 }, { 3, 10, 13, 28, 9 }, { 9, 0, 14, 30, 0 }, { 9, 0, 15, 32, 0 },
};
// The stop each even state waits at (vf26c(k, 0) when it ends; 0 every stop off).
static const u8 kDolEvenStop[17] = { 0, 1, 2, 3, 4, 4, 5, 6, 6, 7, 7, 8, 9, 8, 9, 0, 0 };
// The layout transition each even state runs (stDolpic vf248 0x811580C8: the STDT byte, whether the platforms rise at its
// start and sink at its end; the legs back to the start keep them up).
static const struct { u8 byte, rise, sink; } kDolEvenLayout[17] = {
    { 0, 0, 0 }, { 0, 0, 1 }, { 0, 0, 1 }, { 1, 1, 1 }, { 1, 1, 1 }, { 2, 1, 1 }, { 2, 1, 1 }, { 3, 1, 1 }, { 4, 1, 1 },
    { 4, 1, 1 }, { 5, 1, 1 }, { 6, 1, 1 }, { 6, 1, 1 }, { 7, 1, 1 }, { 7, 1, 1 }, { 8, 1, 0 }, { 9, 1, 0 },
};

// stDolpic vf24c (0x811582BC): the platforms rise in the leg's first `fade` frames and sink as it arrives.
static void dol_layouts(const u8 *d, BrawlGrDolpic *s)
{
    u8 e = s->state / 2;
    if (s->state & 1 || s->state == 0 || e > 16) return;
    u8 lay = (u8)di(d, DGD_LAYOUT + kDolEvenLayout[e].byte);
    bool rise = kDolEvenLayout[e].rise, sink = kDolEvenLayout[e].sink;
    u8 r25 = s->cur_layout != 5 ? s->cur_layout : lay;
    if (r25 > 4) r25 = 4;
    f32 fly = dw(d, DGD_FLY), stay = dw(d, DGD_STAY), fade = dw(d, DGD_FADE), T = s->timer;
    if (T > fly + stay - fade) {   // phase 1
        if (rise) s->layout[0] = 0, s->layout[r25] = 0;
        s->cur_layout = r25;
    } else if (T > fly + fade) {   // 2: flying (the HideAREA nodes the stop hid come back)
        s->cur_layout = r25;
        if (s->state == 10 || s->state == 12) s->hide &= (u8)~1u;
        if (s->state == 26 || s->state == 28) s->hide &= (u8)~2u;
        if (s->state == 32) s->hide &= (u8)~4u;
    } else if (T > fly) {          // 3: arriving
        if (sink) s->layout[0] = 2, s->layout[r25] = 2;
        if (s->state == 4) s->hide |= 1;
        if (s->state == 18 || s->state == 20) s->hide |= 2;
        if (s->state == 24 || s->state == 28) s->hide |= 4;
    } else if (sink) {             // 4: at the stop
        s->cur_layout = 5;
    }
}

// One platform ground's step (grDolpicAshiba vf1d0, 0x8115B6DC): it rises (its Fade played backwards from its end, the
// collision on) or sinks (Fade forwards, the collision off when it ends) by a sine over `fade` frames; the floating
// platform's ends also end its layout byte's transition (0 -> 1, 2 -> 3).
static void dol_ash_step(const u8 *d, BrawlGrDolpic *s, int i)
{
    DolAsh *a = &s->ash[i];
    f32 fade = dw(d, DGD_FADE), rise = dw(d, DGD_RISE);
    const f32 kFadeFrames = 120.0F;   // the Fade CLR0s' length
    bool dodai = kDolAsh[i].layout == 0;
    u8 *lb = &s->layout[kDolAsh[i].layout];
    a->remain = a->remain - 1.0F < 0.0F ? 0.0F : a->remain - 1.0F;
    if (a->rate != 0.0F) {   // the colour animation's frame (it loops)
        a->frame += a->rate;
        if (a->frame < 0.0F) a->frame += kFadeFrames;
        if (a->frame > kFadeFrames) a->frame -= kFadeFrames;
    }
    if (*lb != a->seen) a->sub = 0;
    a->seen = *lb;
    f32 sv;
    switch (*lb) {
    case 0:
        if (a->sub == 0) {
            a->frame = kFadeFrames, a->rate = -1.0F, a->stored = kFadeFrames;
            a->remain = fade, a->sub = 1;
        } else if (a->sub == 1) {
            if (a->frame > a->stored) a->rate = 0.0F, a->sub = 3;
            else a->coll = 1, a->stored = a->frame;
        } else if (dodai && a->p == 1.0F) {
            *lb = 1;
        }
        a->p = 1.0F - a->remain / fade;
        if (a->p < 0.0F) a->p = 0.0F;
        if (a->p > 1.0F) a->p = 1.0F;
        sv = dol_sin(a->p);
        a->y = -rise + rise * sv;
        if (dodai) s->factor = sv;
        break;
    case 1:
        if (a->sub == 0) a->rate = 0.0F, a->sub = 1;
        if (dodai) s->factor = 1.0F;
        break;
    case 2:
        if (a->sub == 0) {
            a->frame = 0.0F, a->rate = 1.0F, a->stored = 0.0F;
            a->remain = fade, a->sub = 1;
        } else if (a->sub == 1) {
            if (a->frame >= kFadeFrames) a->rate = 0.0F, a->coll = 0, a->sub = 3;
        } else if (dodai && a->p == 1.0F) {
            *lb = 3;
        }
        a->p = 1.0F - a->remain / fade;
        if (a->p < 0.0F) a->p = 0.0F;
        if (a->p > 1.0F) a->p = 1.0F;
        sv = dol_sin(a->p);
        a->y = -rise * sv;
        if (dodai) s->factor = 1.0F - sv;
        break;
    default:
        if (a->sub == 0) a->rate = 0.0F, a->coll = 0, a->sub = 1, a->y = -rise;
        break;
    }
}

static void dol_logic(World *w, const u8 *d, BrawlGrDolpic *s, u8 *coll_on)
{
    // stDolpic vf240: the state machine on its timer
    s->timer = s->timer - 1.0F < 0.0F ? 0.0F : s->timer - 1.0F;
    if (s->state & 1) {
        const u8 *o = &kDolOdd[s->state / 2].j;
        if (o[0] < 4) s->junction[o[0]] = o[1];
        s->anim = o[2], s->anim_frame = 0.0F;
        s->state = o[3];
        if (o[4]) dol_stop(s, o[4], true, coll_on);
    } else if (s->state <= 32 && s->timer == 0.0F) {
        s->timer = dw(d, DGD_STAY) + dw(d, DGD_FLY);
        u8 k = kDolEvenStop[s->state / 2];
        dol_next(w, d, s);
        dol_stop(s, k, false, coll_on);   // (vf26c(0, 0) leaves the stop left behind as it is)
    }
    dol_layouts(d, s);   // vf248
    // vf254: the stop left behind goes when its 600 frames are up; the waiting stop comes on then
    s->delay = s->delay - 1.0F < 0.0F ? 0.0F : s->delay - 1.0F;
    if (s->stop < DOL_STOPS && s->prev && s->delay == 0.0F) {
        coll_on[s->prev] = 0;
        if (s->stop) coll_on[s->stop] = 1;
        s->prev = 0;
    }
    for (int i = 0; i < DOL_ASH; i++) dol_ash_step(d, s, i);
    s->anim_frame += 1.0F;   // the town's CHR0 (Ground::processAnim, after the stage's update)
}

static void dol_place(World *w, const DataArena *ar, const u8 *d, const BrawlGrDolpic *s, const u8 *coll_on)
{
    StageObject *ob = w->stage.obj;
    s32 n = w->stage.nobjects;
    for (int i = 0; i < DOL_ASH; i++) {
        s32 o = di(d, DGD_ASH + i);
        if (o < 0 || o >= n) continue;
        const u8 *x = data_ptr(ar, (DataAddr)di(d, DGD_ASH_XF + i));
        Vec2 prev = ob[o].offset;
        ob[o].offset = (Vec2){ be_f32(x), be_f32(x + 4) + s->ash[i].y };
        for (int c = 0; c < 4; c++) ob[o].lin[c] = be_f32(x + 8 + 4 * c);
        ob[o].vel = (Vec2){ ob[o].offset.x - prev.x, ob[o].offset.y - prev.y };
        ob[o].flags = s->ash[i].coll ? ob[o].flags & ~(u32)SM_OBJ_OFF : ob[o].flags | SM_OBJ_OFF;
    }
    u32 f = s->anim_frame < 0.0F ? 0u : (u32)s->anim_frame;
    if (f >= DOL_LEG_FRAMES) f = DOL_LEG_FRAMES - 1;
    const u8 *leg = data_ptr(ar, (DataAddr)di(d, DGD_LEG + s->anim)) + 24u * f;
    DataAddr dist = (DataAddr)di(d, DGD_DIST + s->anim);
    for (int k = 1; k < DOL_STOPS; k++) {
        s32 o = di(d, DGD_STOP + k);
        if (o < 0 || o >= n) continue;
        StageObject *so = &ob[o];
        Vec2 before = so->offset;
        if (!coll_on[k]) {
            so->flags |= SM_OBJ_OFF;
            so->vel = (Vec2){ 0, 0 };
            continue;
        }
        const bool was_off = (so->flags & SM_OBJ_OFF) != 0;
        so->flags &= ~(u32)SM_OBJ_OFF;
        const u8 *x = leg;
        if (k == s->prev && s->stop != k && dist && kDolLeg[s->anim][0] == k + 1)   // the stop left behind, once the next leg runs (its own node, sinking: stDolpic vf258)
            x = data_ptr(ar, dist) + 24u * (f < DOL_DIST_FRAMES ? f : DOL_DIST_FRAMES - 1);
        so->offset = (Vec2){ be_f32(x), be_f32(x + 4) };
        for (int c = 0; c < 4; c++) so->lin[c] = be_f32(x + 8 + 4 * c);
        // (a stop whose collision comes on this tick appears where it is: no move from the place it was left at when it went off. The
        // test read the flag after clearing it, so the stop coming on had a speed of up to 280 a tick (stop 3: 135, 243) and another game's
        // fighter, whose env meets a floor by its carry (sm_env.c remap_carry), was taken up onto it as it passed: fuzz, moving family,
        // Melee fighters at Delfino's stop carried 76 units up)
        so->vel = was_off ? (Vec2){ 0.0F, 0.0F } : (Vec2){ so->offset.x - before.x, so->offset.y - before.y };
    }
}

static void dol_step(World *w, const u8 *d)
{
    const DataArena *ar = world_data(w, SM_GAME_BRAWL);
    BrawlGrDolpic *s = (BrawlGrDolpic *)w->stage.game;
    u8 coll_on[DOL_STOPS];
    for (int k = 0; k < DOL_STOPS; k++) coll_on[k] = (s->coll_on >> k) & 1;
    int runs = 1;
    if (!s->init) {
        memset(s, 0, sizeof *s);
        s->kind = BRAWL_GR_DOLPIC;
        s->init = 1;
        s->anim = 16, s->cur_layout = 5;
        s->layout[0] = s->layout[1] = 1;
        s->layout[2] = s->layout[3] = s->layout[4] = 3;
        for (int i = 0; i < DOL_ASH; i++) {
            DolAsh *a = &s->ash[i];
            a->seen = 3, a->sub = 1;
            a->y = kDolAsh[i].layout <= 1 ? 0.0F : -dw(d, DGD_RISE);
            a->coll = kDolAsh[i].layout <= 1;
            if (kDolAsh[i].layout <= 1) a->seen = 1;
        }
        s->factor = 1.0F;
        runs = 1 + DOL_PREROLL;
    }
    for (int r = 0; r < runs; r++) dol_logic(w, d, s, coll_on);
    if (s->anim >= DOL_LEGS) s->anim = 0;
    s->coll_on = 0;
    for (int k = 0; k < DOL_STOPS; k++) s->coll_on |= (u16)(coll_on[k] ? 1u << k : 0u);
    dol_place(w, ar, d, s, coll_on);
}

static void dol_pose(const World *w, const u8 *d, BrawlGrPose *out)
{
    (void)d;
    const BrawlGrDolpic *s = (const BrawlGrDolpic *)w->stage.game;
    if (!s->init) return;
    BrawlGrPoseModel *m = &out->m[out->n++];
    memset(m, 0, sizeof *m);
    snprintf(m->model, sizeof m->model, "StgDolpic_Chikei");
    u32 leg = s->anim < DOL_LEGS ? s->anim : 0;
    snprintf(m->clip, sizeof m->clip, "StgDolpic_Chikei__Cam%d_%d", kDolLeg[leg][0], kDolLeg[leg][1]);
    f32 f = s->anim_frame;
    m->clip_frame = f > (f32)(DOL_LEG_FRAMES - 1) ? (f32)(DOL_LEG_FRAMES - 1) : f;
    m->scale = 0.9F;   // (grDolpicMainBg draws the town at 0.9 its size: brawl_ground.c dol_bake)
    snprintf(out->scene, sizeof out->scene, "StgDolpicScn%d_%d", kDolLeg[leg][0], kDolLeg[leg][1]);
    out->scene_frame = m->clip_frame;
    for (int i = 0; i < DOL_ASH && out->n < BRAWL_GR_POSE_MODELS; i++) {
        const DolAsh *a = &s->ash[i];
        m = &out->m[out->n++];
        memset(m, 0, sizeof *m);
        snprintf(m->model, sizeof m->model, "%s", kDolAsh[i].model);
        m->offset = (Vec3){ 0.0F, a->y, 0.0F };
        m->mat_frame_set = true;
        m->mat_frame = a->rate != 0.0F ? a->frame : 0.0F;
        m->hidden = !a->coll && a->rate == 0.0F && (a->seen == 2 || a->seen == 3);
    }
    // the props the town carries (the module places them at its nodes: stDolpic vf22c..vf234)
    static const struct { const char *model, *bone; } kFollow[] = {
        { "StgDolpic_Bell1", "StgDolpic_Bell1Position" }, { "StgDolpic_Bell2", "StgDolpic_Bell2Position" },
        { "StgDolpic_Shine", "StgDolpic_ShinePosition" }, { "gr2_StgDolpic_Suimen", "StgDolpic_suimenPosition" },
    };
    for (size_t i = 0; i < SM_ARRAY_COUNT(kFollow) && out->n < BRAWL_GR_POSE_MODELS; i++) {
        m = &out->m[out->n++];
        memset(m, 0, sizeof *m);
        snprintf(m->model, sizeof m->model, "%s", kFollow[i].model);
        snprintf(m->follow_model, sizeof m->follow_model, "StgDolpic_Chikei");
        snprintf(m->follow_bone, sizeof m->follow_bone, "%s", kFollow[i].bone);
    }
    static const char *const kHide[3] = { "StgDolpic_HideAREA03", "StgDolpic_HideAREA08", "StgDolpic_HideAREA10" };
    for (int k = 0; k < 3; k++)
        if (s->hide & (1u << k)) snprintf(out->hide_bone[out->nhide++], sizeof out->hide_bone[0], "%s", kHide[k]);
}

// =====================================================================================================================
// Luigi's Mansion (st_mansion.rel, module 47) and PictoChat (st_pictchat.rel, module 73): their hazards are off (the
// research/brawl/stages.md sections say what they would do). The mansion stands whole: its pillars don't take hits, it
// never breaks or rebuilds (stMansion's grMansionPillar*, grMansionL/R_Up/Down, grMansion*Break), so the collapsed
// models are hidden and every collision object stays at rest. PictoChat is its base floor alone: no drawing is chosen
// (stPictchat vf244's cycle of 27 drawings, the grPictchatPict / Attack / Spring / Ladder grounds), so every drawing's
// collision object is off and its model hidden.
// =====================================================================================================================

// A descriptor of the kind word alone (the stages whose logic is the render side's).
static DataAddr gr_kind_only(DataArena *ar, s32 kind)
{
    u8 w[4];
    be_w32(w, (u32)kind);
    return data_arena_add(ar, w, sizeof w);
}

// PictoChat: the drawings' collision objects (each bound to a StgPictchat00P<nnn> model) start off.
static DataAddr pict_build(const BrawlFs *fs, Stage *st, DataArena *ar)
{
    GrFiles g;
    if (!gr_files_load(fs, "PICTCHAT_en", &g)) return 0;
    GrObjs ob;
    gr_objects(&g, &ob);
    for (s32 i = 0; i < ob.n && i < st->nobjects; i++)
        if (!strncmp(ob.model[i], "StgPictchat00P", 14)) st->objects[i].flags |= SM_OBJ_OFF;
    gr_files_free(&g);
    return gr_kind_only(ar, BRAWL_GR_PICTCHAT);
}

static void gr_hide(BrawlGrPose *out, const char *model)
{
    if (out->n >= BRAWL_GR_POSE_MODELS) return;
    BrawlGrPoseModel *m = &out->m[out->n++];
    memset(m, 0, sizeof *m);
    snprintf(m->model, sizeof m->model, "%s", model);
    m->hidden = true;
}

static void mansion_pose(const World *w, BrawlGrPose *out)
{
    // the front wall that fades in front of the fighters (grMansionFront: its flash is brawl_gimmick.c's; the model stays hidden)
    gr_hide(out, "StgManshon00Front");
    // the rooms, their rubble and the four pillars: brawl_gimmick.c's state (the pillars are one model drawn four times)
    brawl_gimmick_pose_mansion(w, out);
}

static void pict_pose(BrawlGrPose *out) { gr_hide(out, "StgPictchat00P*"); }   // (every drawing: a name prefix)

DataAddr brawl_gr_build(const BrawlFs *fs, const char *stage, Stage *st, DataArena *ar)
{
    switch (brawl_gr_kind(stage)) {
    case BRAWL_GR_DOLPIC: return dol_build(fs, st, ar);
    case BRAWL_GR_MANSION: return gr_kind_only(ar, BRAWL_GR_MANSION);
    case BRAWL_GR_PICTCHAT: return pict_build(fs, st, ar);
    case BRAWL_GR_TABUU: return gr_kind_only(ar, BRAWL_GR_TABUU);
    default: return 0;
    }
}

void brawl_gr_step(World *w)
{
    const MatchAssets *a = world_assets(w);
    DataAddr g = a->game_words[SM_GAME_BRAWL][BRAWL_WORD_GROUND];
    if (!g) return;
    const u8 *d = data_ptr(world_data(w, SM_GAME_BRAWL), g);
    switch (be_u32(d)) {
    case BRAWL_GR_DOLPIC: dol_step(w, d); break;
    default: break;
    }
}

s32 brawl_gr_world_kind(const World *w)
{
    const MatchAssets *a = world_assets(w);
    if (a->stage_game != SM_GAME_BRAWL) return BRAWL_GR_NONE;
    DataAddr g = a->game_words[SM_GAME_BRAWL][BRAWL_WORD_GROUND];
    return g ? (s32)be_u32(data_ptr(world_data(w, SM_GAME_BRAWL), g)) : BRAWL_GR_NONE;
}

bool brawl_gr_pose(const World *w, BrawlGrPose *out)
{
    memset(out, 0, sizeof *out);
    const MatchAssets *a = world_assets(w);
    if (a->stage_game != SM_GAME_BRAWL) return false;
    DataAddr g = a->game_words[SM_GAME_BRAWL][BRAWL_WORD_GROUND];
    if (!g) return brawl_gimmick_pose_greenhill(w, out) || brawl_gimmick_pose_plankton(w, out) || brawl_gimmick_pose_starfox(w, out);   // (stages whose gimmicks alone pose models: Green Hill's post and runners, Hanenbow's creatures, Lylat's background)
    const u8 *d = data_ptr(world_data(w, SM_GAME_BRAWL), g);
    switch (be_u32(d)) {
    case BRAWL_GR_DOLPIC: dol_pose(w, d, out); return true;
    case BRAWL_GR_MANSION: mansion_pose(w, out); return true;
    case BRAWL_GR_PICTCHAT: pict_pose(out); return true;
    default: return false;
    }
}
