// melee_hsd.c — see melee_hsd.h. Render-side: libm allowed, never linked into the sim.
#include "melee_hsd.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gxtex.h"
#include "melee_anim.h"
#include "melee_skel.h"
#include "sm_hit.h"

// ref: jobj.h JOBJ_*, pobj.h / forward.h POBJ_*, mobj.h RENDER_*, tobj.h TEX_*
#define JOBJ_SKELETON (1u << 0)
#define JOBJ_SKELETON_ROOT (1u << 1)
#define JOBJ_CLASSICAL_SCALE (1u << 3)
#define JOBJ_PTCL (1u << 5)
#define JOBJ_INSTANCE (1u << 12)
#define JOBJ_SPLINE (1u << 14)
#define POBJ_TYPE(f) (((f) >> 12) & 3)
enum { POBJ_SKIN = 0, POBJ_SHAPEANIM = 1, POBJ_ENVELOPE = 2 };
#define POBJ_CULLFRONT (1u << 14)
#define POBJ_CULLBACK (1u << 15)
#define RENDER_VERTEX (1u << 1)
#define RENDER_DIFFUSE (1u << 2)
#define RENDER_SPECULAR (1u << 3)
#define RENDER_SHADOW (1u << 26)
#define RENDER_ZMODE_ALWAYS (1u << 27)
#define RENDER_NO_ZUPDATE (1u << 29)
#define RENDER_XLU (1u << 30)
#define TEX_COORD(f) ((f) & 0xF)
enum { TEX_COORD_UV, TEX_COORD_REFLECTION, TEX_COORD_HILIGHT, TEX_COORD_SHADOW, TEX_COORD_TOON, TEX_COORD_GRADATION };
#define TEX_LIGHTMAP_DIFFUSE (1u << 4)
#define TEX_LIGHTMAP_SPECULAR (1u << 5)
#define TEX_LIGHTMAP_AMBIENT (1u << 6)
#define TEX_LIGHTMAP_EXT (1u << 7)
#define TEX_LIGHTMAP_SHADOW (1u << 8)
#define TEX_LIGHTMAP_MASK 0x1F0u
#define TEX_COLORMAP(f) (((f) >> 16) & 0xF)
#define TEX_ALPHAMAP(f) (((f) >> 20) & 0xF)
#define TEX_BUMP (1u << 24)
enum { CM_NONE, CM_ALPHA_MASK, CM_RGB_MASK, CM_BLEND, CM_MODULATE, CM_REPLACE, CM_PASS, CM_ADD, CM_SUB };
enum { AM_NONE, AM_ALPHA_MASK, AM_BLEND, AM_MODULATE, AM_REPLACE, AM_PASS, AM_ADD, AM_SUB };
#define TOBJ_TEVREG_ACTIVE_COLOR_TEV (1u << 30)
#define TOBJ_TEVREG_ACTIVE_ALPHA_TEV (1u << 31)
// GX vertex attributes (GXAttr) and types
enum { GX_VA_PNMTXIDX = 0, GX_VA_POS = 9, GX_VA_NRM = 10, GX_VA_CLR0 = 11, GX_VA_CLR1 = 12, GX_VA_TEX0 = 13,
       GX_VA_TEX7 = 20, GX_VA_NBT = 25, GX_VA_NULL = 0xFF };
enum { GX_NONE, GX_DIRECT, GX_INDEX8, GX_INDEX16 };
#define MAX_ATTRS 26

// --- safe reads ---------------------------------------------------------------------------------

static const u8 *P(const DataArena *a, DataAddr v, u32 n)
{
    if (v < a->base || v - a->base > a->used || a->used - (v - a->base) < n) return NULL;
    return a->mem + (v - a->base);
}
static u32 R32(const DataArena *a, DataAddr v)
{
    const u8 *p = P(a, v, 4);
    return p ? be_u32(p) : 0;
}
static f32 RF(const DataArena *a, DataAddr v)
{
    const u8 *p = P(a, v, 4);
    return p ? be_f32(p) : 0.0F;
}
static u16 R16(const DataArena *a, DataAddr v)
{
    const u8 *p = P(a, v, 2);
    return p ? be_u16(p) : 0;
}
static u8 R8(const DataArena *a, DataAddr v)
{
    const u8 *p = P(a, v, 1);
    return p ? *p : 0;
}

static void *grow(void *p, u32 *cap, u32 need, size_t elem)
{
    if (need <= *cap) return p;
    u32 c = *cap ? *cap : 32;
    while (c < need) c *= 2;
    void *q = realloc(p, elem * c);
    memset((u8 *)q + elem * *cap, 0, elem * (c - *cap));
    *cap = c;
    return q;
}

static void mtx_identity(RmMtx34 *m)
{
    memset(m, 0, sizeof *m);
    m->m[0][0] = m->m[1][1] = m->m[2][2] = 1.0F;
}
static void mtx_concat(const RmMtx34 *a, const RmMtx34 *b, RmMtx34 *out)
{
    RmMtx34 r;
    for (int i = 0; i < 3; i++)
        for (int c = 0; c < 4; c++)
            r.m[i][c] = a->m[i][0] * b->m[0][c] + a->m[i][1] * b->m[1][c] + a->m[i][2] * b->m[2][c] + (c == 3 ? a->m[i][3] : 0.0F);
    *out = r;
}
static void mtx_inverse(const RmMtx34 *src, RmMtx34 *dst)
{
    MeleeMtx s, d;
    memcpy(s.m, src->m, sizeof s.m);
    mskel_mtx_inverse(&s, &d);
    memcpy(dst->m, d.m, sizeof d.m);
}
static void mtx_point(const RmMtx34 *m, const f32 *p, f32 *o)
{
    f32 r[3];
    for (int i = 0; i < 3; i++) r[i] = m->m[i][0] * p[0] + m->m[i][1] * p[1] + m->m[i][2] * p[2] + m->m[i][3];
    memcpy(o, r, sizeof r);
}
static void mtx_dir(const RmMtx34 *m, const f32 *p, f32 *o)
{
    f32 r[3];
    for (int i = 0; i < 3; i++) r[i] = m->m[i][0] * p[0] + m->m[i][1] * p[1] + m->m[i][2] * p[2];
    memcpy(o, r, sizeof r);
}

// --- joint trees --------------------------------------------------------------------------------

typedef struct TreeBuild { HsdTree *t; u32 cap; const DataArena *a; } TreeBuild;

static void tree_walk(TreeBuild *b, DataAddr j, s16 parent, int depth)
{
    for (int guard = 0; j && guard < 4096 && depth < 256; guard++) {
        const u8 *p = P(b->a, j, 0x40);
        if (!p) return;
        HsdTree *t = b->t;
        u32 need = t->n + 1;
        if (need > b->cap) {
            u32 c = b->cap;
            t->desc = grow(t->desc, &c, need, sizeof *t->desc), c = b->cap;
            t->parent = grow(t->parent, &c, need, sizeof *t->parent), c = b->cap;
            t->flags = grow(t->flags, &c, need, sizeof *t->flags), c = b->cap;
            t->t = grow(t->t, &c, need, sizeof *t->t), c = b->cap;
            t->r = grow(t->r, &c, need, sizeof *t->r), c = b->cap;
            t->s = grow(t->s, &c, need, sizeof *t->s), c = b->cap;
            t->ib = grow(t->ib, &c, need, sizeof *t->ib), c = b->cap;
            t->has_ib = grow(t->has_ib, &c, need, sizeof *t->has_ib), c = b->cap;
            t->world = grow(t->world, &c, need, sizeof *t->world);
            b->cap = c;
        }
        u32 me = t->n++;
        t->desc[me] = j;
        t->parent[me] = parent;
        t->flags[me] = be_u32(p + 0x4);
        t->r[me] = (Vec3){ be_f32(p + 0x14), be_f32(p + 0x18), be_f32(p + 0x1C) };
        t->s[me] = (Vec3){ be_f32(p + 0x20), be_f32(p + 0x24), be_f32(p + 0x28) };
        t->t[me] = (Vec3){ be_f32(p + 0x2C), be_f32(p + 0x30), be_f32(p + 0x34) };
        mtx_identity(&t->ib[me]);
        DataAddr mtx = be_u32(p + 0x38);
        const u8 *mp = mtx ? P(b->a, mtx, 48) : NULL;
        if (mp) {
            for (int r = 0; r < 3; r++)
                for (int c = 0; c < 4; c++) t->ib[me].m[r][c] = be_f32(mp + 4 * (r * 4 + c));
            t->has_ib[me] = 1;
        }
        DataAddr child = be_u32(p + 0x8);
        if (child && !(t->flags[me] & JOBJ_INSTANCE)) tree_walk(b, child, (s16)me, depth + 1);
        j = be_u32(p + 0xC);
    }
}

bool hsd_tree_load(const DataArena *a, DataAddr root, HsdTree *t)
{
    memset(t, 0, sizeof *t);
    TreeBuild b = { t, 0, a };
    tree_walk(&b, root, -1, 0);
    if (!t->n) return false;
    hsd_tree_world(t);
    return true;
}

void hsd_tree_free(HsdTree *t)
{
    free(t->desc);
    free(t->parent);
    free(t->flags);
    free(t->t);
    free(t->r);
    free(t->s);
    free(t->ib);
    free(t->has_ib);
    free(t->world);
    memset(t, 0, sizeof *t);
}

s32 hsd_tree_find(const HsdTree *t, DataAddr desc)
{
    for (u32 i = 0; i < t->n; i++)
        if (t->desc[i] == desc) return (s32)i;
    return -1;
}

void hsd_tree_world(HsdTree *t)
{
    // The sim's HSD_JObjMakeMatrix arithmetic (melee_skel.c), joint by joint from the root.
    BonePose *bp = calloc(t->n, sizeof *bp);
    for (u32 j = 0; j < t->n; j++) {
        bp[j].t = t->t[j];
        bp[j].s = t->s[j];
        bp[j].r[0] = t->r[j].x, bp[j].r[1] = t->r[j].y, bp[j].r[2] = t->r[j].z;
        bp[j].flags = (t->flags[j] & JOBJ_CLASSICAL_SCALE) ? MELEE_BONE_CLASSICAL : 0;
    }
    Skeleton sk = { 0 };
    sk.njoints = (u16)(t->n > 0xFFFF ? 0xFFFF : t->n);
    sk.parent = t->parent;
    for (u32 j = 0; j < t->n; j++) {
        MeleeMtx m;
        mskel_world_mtx(&sk, bp, (u16)j, &m);
        memcpy(t->world[j].m, m.m, sizeof m.m);
    }
    free(bp);
}

// ref: jobj.c JObjUpdateFunc (HSD_A_J_ROTX..SCAZ = 1..3, 5..7, 8..10)
static void animjoint_walk(const DataArena *a, HsdTree *t, DataAddr aj, u32 *idx, f32 frame, int depth)
{
    for (int guard = 0; aj && guard < 4096 && depth < 256 && *idx < t->n; guard++) {
        u32 me = (*idx)++;
        DataAddr aobj = R32(a, aj + 0x8);
        DataAddr fo = aobj ? R32(a, aobj + 0x8) : 0;
        for (int g2 = 0; fo && g2 < 64; g2++, fo = R32(a, fo)) {
            u8 type = R8(a, fo + 0xC);
            f32 v;
            if (!melee_fobj_eval(a, fo, frame, &v)) continue;
            switch (type) {
            case 1: t->r[me].x = v; break;
            case 2: t->r[me].y = v; break;
            case 3: t->r[me].z = v; break;
            case 5: t->t[me].x = v; break;
            case 6: t->t[me].y = v; break;
            case 7: t->t[me].z = v; break;
            case 8: t->s[me].x = v; break;
            case 9: t->s[me].y = v; break;
            case 10: t->s[me].z = v; break;
            default: break;
            }
        }
        DataAddr child = R32(a, aj);
        if (child && !(t->flags[me] & JOBJ_INSTANCE)) animjoint_walk(a, t, child, idx, frame, depth + 1);
        aj = R32(a, aj + 0x4);
    }
}

void hsd_tree_animate(const DataArena *a, HsdTree *t, DataAddr animjoint, f32 frame)
{
    u32 idx = 0;
    if (animjoint) animjoint_walk(a, t, animjoint, &idx, frame, 0);
    hsd_tree_world(t);
}

// --- models: DObj index -------------------------------------------------------------------------

typedef struct DobjBuild { HsdModel *m; u32 cap; u32 j; } DobjBuild;

// Joints and the MatAnimJoint tree in step (HSD_JObjAddAnimAll's recursion).
static void dobj_walk(DobjBuild *b, DataAddr jd, DataAddr maj, int depth)
{
    const DataArena *a = b->m->a;
    for (int guard = 0; jd && guard < 4096 && depth < 256 && b->j < b->m->tree.n; guard++) {
        u32 me = b->j++;
        u32 flags = b->m->tree.flags[me];
        DataAddr ma = maj ? R32(a, maj + 0x8) : 0;   // HSD_MatAnimJoint.matanim
        if (!(flags & (JOBJ_PTCL | JOBJ_SPLINE))) {
            for (DataAddr d = R32(a, jd + 0x10); d && P(a, d, 16); d = R32(a, d + 0x4)) {
                HsdModel *m = b->m;
                u32 need = m->ndobj + 1;
                if (need > b->cap) {
                    u32 c = b->cap;
                    m->dobj = grow(m->dobj, &c, need, sizeof *m->dobj), c = b->cap;
                    m->djoint = grow(m->djoint, &c, need, sizeof *m->djoint), c = b->cap;
                    m->dmatanim = grow(m->dmatanim, &c, need, sizeof *m->dmatanim), c = b->cap;
                    m->dtobj0 = grow(m->dtobj0, &c, need, sizeof *m->dtobj0);
                    b->cap = c;
                }
                u32 k = m->ndobj++;
                m->dobj[k] = d;
                m->djoint[k] = (s16)me;
                m->dmatanim[k] = ma;
                m->dtobj0[k] = m->ntobj;
                DataAddr mobj = R32(a, d + 0x8);
                for (DataAddr t = mobj ? R32(a, mobj + 0x8) : 0; t && P(a, t, 0x5C); t = R32(a, t + 0x4)) m->ntobj++;
                if (ma) ma = R32(a, ma);   // MatAnim.next
            }
        }
        DataAddr child = R32(a, jd + 0x8);
        if (child && !(flags & JOBJ_INSTANCE)) dobj_walk(b, child, maj ? R32(a, maj) : 0, depth + 1);
        jd = R32(a, jd + 0xC);
        maj = maj ? R32(a, maj + 0x4) : 0;
    }
}

bool hsd_model_open(HsdModel *m, const DataArena *a, DataAddr joint_root, DataAddr matanim_root)
{
    memset(m, 0, sizeof *m);
    m->a = a;
    m->target_tex = -1;
    if (!hsd_tree_load(a, joint_root, &m->tree)) return false;
    DobjBuild b = { m, 0, 0 };
    dobj_walk(&b, joint_root, matanim_root, 0);
    rm_skin_init(&m->skin, m->tree.n);
    for (u32 j = 0; j < m->tree.n; j++) m->skin.inv_bind[j] = m->tree.ib[j];
    m->st.dobjs = m->ndobj;
    return true;
}

void hsd_model_close(HsdModel *m)
{
    hsd_tree_free(&m->tree);
    free(m->dobj);
    free(m->djoint);
    free(m->dmatanim);
    free(m->dtobj0);
    rm_skin_free(&m->skin);
    memset(m, 0, sizeof *m);
}

void hsd_model_palette(const HsdModel *m, const RmMtx34 *world, Mat43 *pal) { rm_skin_palette(&m->skin, world, pal); }

// --- images -------------------------------------------------------------------------------------

bool hsd_image_decode(const DataArena *a, DataAddr imagedesc, DataAddr tlutdesc, RmImage *out)
{
    u32 got;
    return hsd_image_decode_chain(a, imagedesc, tlutdesc, 1, out, &got);
}

// $SM_NO_MIPS: level 0 alone, as before the chains were read (comparisons)
static bool no_mips(void)
{
    static int v = -1;
    if (v < 0) v = getenv("SM_NO_MIPS") ? 1 : 0;
    return v != 0;
}

// The levels an image holds: level 0, and with its mipmap flag up to maxLOD more (ref: tobj.c:HSD_TObjSetupTextureCoordinates'
// GXInitTexObj(..., imagedesc->mipmap) and GXInitTexObjLOD(..., minLOD, maxLOD, ...)).
static u32 image_levels(const DataArena *a, DataAddr imagedesc)
{
    const u8 *id = P(a, imagedesc, 0x18);
    if (!id || !be_u32(id + 0xC)) return 1;
    const f32 mx = be_f32(id + 0x14);
    const u32 n = mx >= 1.0F && mx < 16.0F ? (u32)mx + 1 : 1;
    const u32 cap = rm_max_levels(be_u16(id + 4), be_u16(id + 6));
    return n < cap ? n : cap;
}

// What a map's minification needs of its image (tex_lod), read while the file is loaded: the textures' tables keep it per image.
typedef struct TexImg { u8 levels, indexed; } TexImg;
static void tex_img(const DataArena *a, DataAddr imagedesc, TexImg *out)
{
    const u8 *id = imagedesc ? P(a, imagedesc, 0x18) : NULL;
    out->levels = id ? (u8)image_levels(a, imagedesc) : 0;
    out->indexed = id && gxtex_indexed(be_u32(id + 8));
}

bool hsd_image_decode_chain(const DataArena *a, DataAddr imagedesc, DataAddr tlutdesc, u32 max_levels, RmImage *out, u32 *levels)
{
    memset(out, 0, sizeof *out);
    *levels = 0;
    const u8 *id = P(a, imagedesc, 0x18);
    if (!id) return false;
    DataAddr img = be_u32(id);
    u32 w = be_u16(id + 4), h = be_u16(id + 6), fmt = be_u32(id + 8);
    size_t need = gxtex_size(fmt, w, h);
    const u8 *src = P(a, img, (u32)need);
    if (!src || !need) return false;
    const u8 *lut = NULL;
    u32 lfmt = 0, ln = 0;
    if (gxtex_indexed(fmt)) {
        const u8 *td = P(a, tlutdesc, 0x10);
        if (td) {
            lfmt = be_u32(td + 4);
            ln = be_u16(td + 0xC);
            lut = P(a, be_u32(td), ln * 2);
        }
    }
    u32 nl = image_levels(a, imagedesc);
    if (nl > max_levels) nl = max_levels ? max_levels : 1;
    size_t chain = 0;
    for (u32 l = 0; l < nl; l++) chain += gxtex_size(fmt, rm_level_dim(w, l), rm_level_dim(h, l));
    const u8 *csrc = nl > 1 ? P(a, img, (u32)chain) : NULL;
    if (!csrc) nl = 1, chain = need, csrc = src;
    out->rgba = gxtex_decode_chain(csrc, chain, fmt, w, h, lut, lfmt, lut ? ln : 0, nl, levels);
    if (!out->rgba) return false;
    out->w = (u16)w;
    out->h = (u16)h;
    return true;
}

// --- materials ----------------------------------------------------------------------------------

// A TObj after the material animation: what TObjSetup would load.
typedef struct Tex {
    DataAddr desc;
    u32 flags;
    u32 src;                 // GXTexGenSrc (4 = TEX0 ...)
    Vec3 rot, scale, trans;
    u32 wrap_s, wrap_t;
    u8 rep_s, rep_t;
    f32 blending;
    u32 mag;
    DataAddr image, tlut;
    u32 lod_minf;            // HSD_TexLODDesc's minFilt, LODBias and max_anisotropy (TObjSetup's default GX_LIN_MIP_LIN without one),
    f32 lod_bias;            // read on load: a Tex outlives the file (HsdAnimLib.mat keeps copies after the arena is freed), so it
    u32 lod_aniso;           // holds values, never the arena or pointers into it
    s32 map;                 // texture map (GX_TEXMAPn), -1 dropped
    s32 rm_tex;              // RmModel texture index
    DataAddr tev;            // HSD_TObjTevDesc
    u32 id;                  // HSD_TObjDesc.id (GX_TEXMAPn): what a HSD_TexAnim is matched by
    u32 gi;                  // index in the MObj's TObj chain
    u8 tevd[0x20];           // a copy of the HSD_TObjTevDesc (the TEV colour tracks animate it)
    u8 has_tev;
} Tex;

#define MAX_TOBJ 8

// Material state after the material animation (HSD_MObj with its HSD_Material).
typedef struct Mat {
    u32 rendermode;
    u8 amb[4], dif[4], spec[4];
    f32 alpha, shininess;
    DataAddr pe;
    u8 ped[12];              // a copy of the HSD_PEDesc (the PE_REF tracks animate it)
    u8 has_pe;
    Tex tex[MAX_TOBJ];
    u32 ntex;
} Mat;

// ref: tobj.c:TObjUpdateFunc via its texture animation (HSD_TexAnim, matched by texmap id)
static void texanim_apply(const DataArena *a, DataAddr texanim, Tex *t, f32 frame)
{
    for (int g = 0; texanim && g < 64; g++, texanim = R32(a, texanim)) {
        if (R32(a, texanim + 0x4) != t->id) continue;   // ref: tobj.c:lookupTextureAnim
        DataAddr aobj = R32(a, texanim + 0x8);
        DataAddr imgtbl = R32(a, texanim + 0xC), tluttbl = R32(a, texanim + 0x10);
        u16 nimg = R16(a, texanim + 0x14), ntlut = R16(a, texanim + 0x16);
        DataAddr fo = aobj ? R32(a, aobj + 0x8) : 0;
        for (int g2 = 0; fo && g2 < 64; g2++, fo = R32(a, fo)) {
            u8 type = R8(a, fo + 0xC);
            f32 v;
            if (!melee_fobj_eval(a, fo, frame, &v)) continue;
            s32 n = (s32)v;
            switch (type) {
            case 1:   // HSD_A_T_TIMG
                if (n >= 0 && n < nimg && R32(a, imgtbl + 4u * (u32)n)) t->image = R32(a, imgtbl + 4u * (u32)n);
                break;
            case 10:  // HSD_A_T_TCLT
                if (n >= 0 && n < ntlut && R32(a, tluttbl + 4u * (u32)n)) t->tlut = R32(a, tluttbl + 4u * (u32)n);
                break;
            case 2: t->trans.x = v; break;
            case 3: t->trans.y = v; break;
            case 4: t->scale.x = v; break;
            case 5: t->scale.y = v; break;
            case 6: t->rot.x = v; break;
            case 7: t->rot.y = v; break;
            case 8: t->rot.z = v; break;
            case 9: case 24: t->blending = v; break;   // HSD_A_T_BLEND, HSD_A_T_TS_BLEND
            // ref: tobj.c:TObjUpdateFunc HSD_A_T_KONST_R..A, TEV0_R..A, TEV1_R..A: the TObj's TEV colours, (u8)(255 * v).
            // Effect models colour themselves this way (the entrance's 0x43E: its pink ring; common descs 4, 8, 0xF, 0x19,
            // 0x1A, 0x27, Fox's 0x48E, Roy's 0x511 / 0x512)
            case 12: case 13: case 14: case 15: case 16: case 17: case 18: case 19: case 20: case 21: case 22: case 23:
                if (t->has_tev) t->tevd[0x10 + (type - 12)] = (u8)(s32)(255.0F * v);
                break;
            default: break;
            }
        }
        return;
    }
}

// ref: mobj.c:MObjUpdateFunc
static void matanim_apply(const DataArena *a, DataAddr aobj, Mat *m, f32 frame)
{
    DataAddr fo = aobj ? R32(a, aobj + 0x8) : 0;
    for (int g = 0; fo && g < 64; g++, fo = R32(a, fo)) {
        u8 type = R8(a, fo + 0xC);
        f32 v;
        if (!melee_fobj_eval(a, fo, frame, &v)) continue;
        u8 b = (u8)(v < 0.0F ? 0.0F : v > 1.0F ? 255.0F : 255.0F * v);
        switch (type) {
        case 1: m->amb[0] = b; break;
        case 2: m->amb[1] = b; break;
        case 3: m->amb[2] = b; break;
        case 4: m->dif[0] = b; break;
        case 5: m->dif[1] = b; break;
        case 6: m->dif[2] = b; break;
        case 7: m->spec[0] = b; break;
        case 8: m->spec[1] = b; break;
        case 9: m->spec[2] = b; break;
        case 10: m->alpha = 1.0F - v; break;
        default: break;
        }
    }
}

static bool load_mat(HsdModel *hm, u32 di, DataAddr mobj, DataAddr matanim, f32 frame, const f32 *tobj_frame, u32 tobj0, Mat *m)
{
    const DataArena *a = hm->a;
    memset(m, 0, sizeof *m);
    const u8 *md = P(a, mobj, 0x18);
    if (!md) return false;
    m->rendermode = be_u32(md + 0x4);
    DataAddr mat = be_u32(md + 0xC);
    const u8 *mp = P(a, mat, 0x14);
    m->alpha = 1.0F;
    if (mp) {
        memcpy(m->amb, mp, 4);
        memcpy(m->dif, mp + 4, 4);
        memcpy(m->spec, mp + 8, 4);
        m->alpha = be_f32(mp + 0xC);
        m->shininess = be_f32(mp + 0x10);
    }
    if (hm->dif_override && (!hm->dif_only || (di < hm->ndobj && hm->dif_only[di]))) memcpy(m->dif, hm->dif, 4);
    m->pe = be_u32(md + 0x14);
    const u8 *pep = m->pe ? P(a, m->pe, 12) : NULL;
    if (pep) {
        memcpy(m->ped, pep, 12);
        m->has_pe = 1;
    }
    u32 nmap = 0, gi = 0;
    for (DataAddr t = be_u32(md + 0x8); t && P(a, t, 0x5C) && gi < 64; t = R32(a, t + 0x4), gi++) {
        hm->st.tobjs++;
        if (m->ntex >= MAX_TOBJ) {
            hm->st.tobj_dropped++;
            continue;
        }
        const u8 *td = P(a, t, 0x5C);
        Tex *x = &m->tex[m->ntex++];
        memset(x, 0, sizeof *x);
        x->desc = t;
        x->src = be_u32(td + 0xC);
        x->rot = (Vec3){ be_f32(td + 0x10), be_f32(td + 0x14), be_f32(td + 0x18) };
        x->scale = (Vec3){ be_f32(td + 0x1C), be_f32(td + 0x20), be_f32(td + 0x24) };
        x->trans = (Vec3){ be_f32(td + 0x28), be_f32(td + 0x2C), be_f32(td + 0x30) };
        x->wrap_s = be_u32(td + 0x34);
        x->wrap_t = be_u32(td + 0x38);
        x->rep_s = td[0x3C];
        x->rep_t = td[0x3D];
        x->flags = be_u32(td + 0x40);
        x->blending = be_f32(td + 0x44);
        x->mag = be_u32(td + 0x48);
        x->image = be_u32(td + 0x4C);
        x->tlut = be_u32(td + 0x50);
        const u8 *ld = P(a, be_u32(td + 0x54), 0x10);
        x->lod_minf = ld ? be_u32(ld) : 5;   // GX_LIN_MIP_LIN
        x->lod_bias = ld ? be_f32(ld + 4) : 0.0F;
        x->lod_aniso = ld ? be_u32(ld + 0xC) : 0;
        x->tev = be_u32(td + 0x58);
        x->id = be_u32(td + 0x8);
        x->gi = gi;
        const u8 *tvp = x->tev ? P(a, x->tev, 0x20) : NULL;
        if (tvp) {
            memcpy(x->tevd, tvp, 0x20);
            x->has_tev = 1;
        }
        x->map = -1;
        x->rm_tex = -1;
        if (hm->target_image && x->image == hm->target_image) {
            // Fountain of Dreams' water (grizumi.c:grIzumi_801CBE64): its reflection TObj is switched to
            // a projected shadow-style map (TEX_COORD_SHADOW | TEX_LIGHTMAP_SHADOW), clamped
            x->flags = (x->flags & ~0x1FFu) | 0x103u;
            x->src = 0;
            x->wrap_s = x->wrap_t = 0;
        }
        // ref: tobj.c:HSD_TObjAssignResources: toon (no toon image is set in Melee) and bump
        // textures take no normal map slot; the others take maps in order.
        if (TEX_COORD(x->flags) == TEX_COORD_TOON) continue;
        if (x->flags & TEX_BUMP) {
            hm->st.tobj_bump++;
            continue;
        }
        if (TEX_COORD(x->flags) == TEX_COORD_SHADOW || (x->flags & TEX_LIGHTMAP_SHADOW)) hm->st.tobj_shadow++;
        if (nmap < 8) x->map = (s32)nmap++;
        f32 fr = frame;
        if (tobj_frame && tobj_frame[tobj0 + gi] >= 0.0F) fr = tobj_frame[tobj0 + gi];
        if (matanim) texanim_apply(a, R32(a, matanim + 0x8), x, fr);
    }
    if (matanim) matanim_apply(a, R32(a, matanim + 0x4), m, frame);
    return true;
}

// --- the TEV expression (texp.c semantics) ------------------------------------------------------

enum { SRC_ZERO, SRC_ONE, SRC_HALF, SRC_TEX, SRC_RAS0, SRC_RAS1, SRC_CNST, SRC_NODE };
enum { SEL_RGB, SEL_A, SEL_X };
typedef struct Opnd { u8 src, sel; s8 node; u8 c[3]; u8 x; } Opnd;   // CNST: c (RGB) or x (X)
typedef struct TNode {
    s8 map;
    bool cset, aset;
    Opnd cin[4], ain[4];
    u8 cop, cbias, cscale, cclamp, aop, abias, ascale, aclamp;
} TNode;
typedef struct TExp { TNode n[RM_STAGES * 2]; s32 nn; bool overflow; } TExp;

static const Opnd kZero = { SRC_ZERO, SEL_RGB, -1, { 0 }, 0 };

static s32 tev_new(TExp *e, s32 map)
{
    if (e->nn >= (s32)(sizeof e->n / sizeof e->n[0])) {
        e->overflow = true;
        return e->nn - 1;
    }
    TNode *n = &e->n[e->nn];
    memset(n, 0, sizeof *n);
    n->map = (s8)map;
    n->cclamp = n->aclamp = 1;
    for (int i = 0; i < 4; i++) n->cin[i] = n->ain[i] = kZero;
    return e->nn++;
}
static Opnd node(s32 i, u8 sel) { Opnd o = { SRC_NODE, sel, (s8)i, { 0 }, 0 }; return o; }
static Opnd src(u8 s, u8 sel) { Opnd o = { s, sel, -1, { 0 }, 0 }; return o; }
static Opnd cnst_rgb(const u8 *c) { Opnd o = { SRC_CNST, SEL_RGB, -1, { c[0], c[1], c[2] }, 0 }; return o; }
static Opnd cnst_x(f32 v)
{
    Opnd o = { SRC_CNST, SEL_X, -1, { 0 }, (u8)(v <= 0.0F ? 0 : v >= 1.0F ? 255 : (u8)(v * 255.0F + 0.5F)) };
    return o;
}
static Opnd cnst_x8(u8 v) { Opnd o = { SRC_CNST, SEL_X, -1, { 0 }, v }; return o; }
static void color_in(TExp *e, s32 i, Opnd a, Opnd b, Opnd c, Opnd d, u8 op)
{
    TNode *n = &e->n[i];
    n->cin[0] = a, n->cin[1] = b, n->cin[2] = c, n->cin[3] = d;
    n->cop = op;
    n->cset = true;
}
static void alpha_in(TExp *e, s32 i, Opnd a, Opnd b, Opnd c, Opnd d, u8 op)
{
    TNode *n = &e->n[i];
    n->ain[0] = a, n->ain[1] = b, n->ain[2] = c, n->ain[3] = d;
    n->aop = op;
    n->aset = true;
}

// The value an expression names, as a colour operand with selection `sel` (HSD_TE_RGB/A/X).
typedef struct Val { u8 kind; s32 node; u8 c[3]; u8 x; } Val;   // kind: SRC_NODE, SRC_RAS0, SRC_CNST(rgb), 0xFE = scalar cnst
static Opnd as(Val v, u8 sel)
{
    if (v.kind == SRC_NODE) return node(v.node, sel);
    if (v.kind == SRC_RAS0) return src(SRC_RAS0, sel);
    if (v.kind == SRC_CNST) return cnst_rgb(v.c);
    return cnst_x8(v.x);
}
static Val vnode(s32 i) { Val v = { SRC_NODE, i, { 0 }, 0 }; return v; }

// ref: tobj.c:MakeColorGenTExp (a TObj's own TEV stage feeding its colour/alpha map operation)
static void colorgen(TExp *e, const Tex *t, Opnd *csrc, Opnd *asrc)
{
    if (!t->has_tev) return;
    const u8 *tv = t->tevd;
    u32 active = be_u32(tv + 0x1C);
    const u8 *konst = tv + 0x10, *tev0 = tv + 0x14, *tev1 = tv + 0x18;
    // An input code: GX_CC_* / GX_CA_* or the TOBJ_TEV_CC_* / TOBJ_TEV_CA_* extensions.
    Opnd cin[4], ain[4];
    for (int i = 0; i < 4; i++) {
        u8 c = tv[8 + i];
        Opnd o = kZero;
        switch (c) {
        case 15: o = kZero; break;                            // GX_CC_ZERO
        case 12: o = src(SRC_ONE, SEL_RGB); break;            // GX_CC_ONE
        case 13: o = src(SRC_HALF, SEL_RGB); break;           // GX_CC_HALF
        case 8: o = src(SRC_TEX, SEL_RGB); break;             // GX_CC_TEXC
        case 9: o = src(SRC_TEX, SEL_A); break;               // GX_CC_TEXA
        case 0x80: o = cnst_rgb(konst); break;
        case 0x81: o = cnst_x8(konst[0]); break;
        case 0x82: o = cnst_x8(konst[1]); break;
        case 0x83: o = cnst_x8(konst[2]); break;
        case 0x84: o = cnst_x8(konst[3]); break;
        case 0x85: case 0x86: case 0x87: case 0x88: {
            const u8 *r = (c <= 0x86) ? tev0 : tev1;
            s32 tmp = tev_new(e, -1);
            color_in(e, tmp, kZero, kZero, kZero, (c == 0x85 || c == 0x87) ? cnst_rgb(r) : cnst_x8(r[3]), RM_OP_ADD);
            o = node(tmp, SEL_RGB);
            break;
        }
        default: o = kZero; break;
        }
        cin[i] = o;
    }
    for (int i = 0; i < 4; i++) {
        u8 c = tv[12 + i];
        Opnd o = kZero;
        switch (c) {
        case 7: o = kZero; break;                             // GX_CA_ZERO
        case 4: o = src(SRC_TEX, SEL_A); break;               // GX_CA_TEXA
        case 0x40: o = cnst_x8(konst[0]); break;
        case 0x41: o = cnst_x8(konst[1]); break;
        case 0x42: o = cnst_x8(konst[2]); break;
        case 0x43: o = cnst_x8(konst[3]); break;
        case 0x44: case 0x45: {
            const u8 *r = c == 0x44 ? tev0 : tev1;
            s32 tmp = tev_new(e, -1);
            alpha_in(e, tmp, kZero, kZero, kZero, cnst_x8(r[3]), RM_OP_ADD);
            o = node(tmp, SEL_A);
            break;
        }
        default: o = kZero; break;
        }
        ain[i] = o;
    }
    // The stage after the constant stages its inputs read (a stage reads only earlier ones)
    s32 e0 = tev_new(e, t->map);
    if (active & TOBJ_TEVREG_ACTIVE_COLOR_TEV) {
        color_in(e, e0, cin[0], cin[1], cin[2], cin[3], tv[0] == 1 ? RM_OP_SUB : RM_OP_ADD);
        e->n[e0].cbias = tv[2], e->n[e0].cscale = tv[4], e->n[e0].cclamp = tv[6];
        *csrc = node(e0, SEL_RGB);
    }
    if (active & TOBJ_TEVREG_ACTIVE_ALPHA_TEV) {
        alpha_in(e, e0, ain[0], ain[1], ain[2], ain[3], tv[1] == 1 ? RM_OP_SUB : RM_OP_ADD);
        e->n[e0].abias = tv[3], e->n[e0].ascale = tv[5], e->n[e0].aclamp = tv[7];
        *asrc = node(e0, SEL_A);
    }
}

// ref: tobj.c:TObjMakeTExp
static void tobj_texp(TExp *e, const Tex *t, u32 lightmap_done, Val *c, Val *al)
{
    bool repeat = (lightmap_done & (t->flags & TEX_LIGHTMAP_MASK)) != 0;
    Opnd csrc = src(SRC_TEX, SEL_RGB), asrc = src(SRC_TEX, SEL_A);
    if (t->has_tev) colorgen(e, t, &csrc, &asrc);   // its stages come first: this one reads them
    s32 e0 = tev_new(e, t->map);
    Opnd cs_a = csrc;   // c_sel/c_src with HSD_TE_A selection
    cs_a.sel = SEL_A;
    Opnd as_ = asrc;
    switch (TEX_COLORMAP(t->flags)) {
    case CM_ALPHA_MASK: color_in(e, e0, as(*c, SEL_RGB), csrc, as_, kZero, RM_OP_ADD); break;
    case CM_RGB_MASK: color_in(e, e0, as(*c, SEL_RGB), csrc, csrc, kZero, RM_OP_ADD); break;
    case CM_BLEND: color_in(e, e0, as(*c, SEL_RGB), csrc, cnst_x(t->blending), kZero, RM_OP_ADD); break;
    case CM_MODULATE: color_in(e, e0, kZero, as(*c, SEL_RGB), csrc, kZero, RM_OP_ADD); break;
    case CM_REPLACE: color_in(e, e0, kZero, kZero, kZero, csrc, RM_OP_ADD); break;
    case CM_ADD: color_in(e, e0, csrc, kZero, kZero, as(*c, SEL_RGB), RM_OP_ADD); break;
    case CM_SUB: color_in(e, e0, csrc, kZero, kZero, as(*c, SEL_RGB), RM_OP_SUB); break;
    default: color_in(e, e0, kZero, kZero, kZero, as(*c, SEL_RGB), RM_OP_ADD); break;   // NONE, PASS
    }
    *c = vnode(e0);
    if (repeat) return;
    switch (TEX_ALPHAMAP(t->flags)) {
    case AM_ALPHA_MASK: alpha_in(e, e0, as(*al, SEL_A), as_, as_, kZero, RM_OP_ADD); break;
    case AM_BLEND: alpha_in(e, e0, as(*al, SEL_A), as_, cnst_x(t->blending), kZero, RM_OP_ADD); break;
    case AM_MODULATE: alpha_in(e, e0, kZero, as(*al, SEL_A), as_, kZero, RM_OP_ADD); break;
    case AM_REPLACE: alpha_in(e, e0, kZero, kZero, kZero, as_, RM_OP_ADD); break;
    case AM_ADD: alpha_in(e, e0, as_, kZero, kZero, as(*al, SEL_A), RM_OP_ADD); break;
    case AM_SUB: alpha_in(e, e0, as_, kZero, kZero, as(*al, SEL_A), RM_OP_SUB); break;
    default: alpha_in(e, e0, kZero, kZero, kZero, as(*al, SEL_A), RM_OP_ADD); break;
    }
    *al = vnode(e0);
    (void)cs_a;
}

// ref: mobj.c:MObjMakeTExp. Returns the node holding the final colour and alpha.
static s32 mobj_texp(TExp *e, const Mat *m)
{
    Val diff, alpha;
    s32 x;
    if (m->rendermode & RENDER_VERTEX) {
        x = tev_new(e, -1);
        color_in(e, x, kZero, kZero, kZero, src(SRC_RAS0, SEL_RGB), RM_OP_ADD);
        alpha_in(e, x, kZero, kZero, kZero, src(SRC_RAS0, SEL_A), RM_OP_ADD);
    } else {
        x = tev_new(e, -1);
        color_in(e, x, kZero, kZero, kZero, cnst_rgb(m->dif), RM_OP_ADD);
        alpha_in(e, x, kZero, kZero, kZero, cnst_x(m->alpha), RM_OP_ADD);
    }
    diff = alpha = vnode(x);
    u32 done = 0;
    for (u32 i = 0; i < m->ntex; i++) {
        const Tex *t = &m->tex[i];
        if ((t->flags & (TEX_LIGHTMAP_DIFFUSE | TEX_LIGHTMAP_AMBIENT)) && t->map >= 0) tobj_texp(e, t, done, &diff, &alpha);
    }
    done |= TEX_LIGHTMAP_DIFFUSE | TEX_LIGHTMAP_AMBIENT;
    if (m->rendermode & RENDER_DIFFUSE) {
        x = tev_new(e, -1);
        color_in(e, x, kZero, as(diff, SEL_RGB), src(SRC_RAS0, SEL_RGB), kZero, RM_OP_ADD);
        alpha_in(e, x, kZero, as(alpha, SEL_A), src(SRC_RAS0, SEL_A), kZero, RM_OP_ADD);
        diff = alpha = vnode(x);
    }
    if (m->rendermode & RENDER_SPECULAR) {
        x = tev_new(e, -1);
        color_in(e, x, kZero, kZero, kZero, cnst_rgb(m->spec), RM_OP_ADD);
        Val spec = vnode(x);
        for (u32 i = 0; i < m->ntex; i++) {
            const Tex *t = &m->tex[i];
            if ((t->flags & TEX_LIGHTMAP_SPECULAR) && t->map >= 0) tobj_texp(e, t, done, &spec, &alpha);
        }
        done |= TEX_LIGHTMAP_SPECULAR;
        x = tev_new(e, -1);
        color_in(e, x, kZero, as(spec, SEL_RGB), src(SRC_RAS1, SEL_RGB), kZero, RM_OP_ADD);
        spec = vnode(x);
        x = tev_new(e, -1);
        color_in(e, x, as(spec, SEL_RGB), kZero, kZero, as(diff, SEL_RGB), RM_OP_ADD);
        diff = vnode(x);
    }
    Val ext = diff;
    for (u32 i = 0; i < m->ntex; i++) {
        const Tex *t = &m->tex[i];
        if ((t->flags & TEX_LIGHTMAP_EXT) && t->map >= 0) tobj_texp(e, t, done, &ext, &alpha);
    }
    x = tev_new(e, -1);
    color_in(e, x, kZero, kZero, kZero, as(ext, SEL_RGB), RM_OP_ADD);
    alpha_in(e, x, kZero, kZero, kZero, as(alpha, SEL_A), RM_OP_ADD);
    // ref: tobj.c:TObjSetupTevModulateShadow: a shadow-mapped TObj multiplies the result (CPREV x TEXC)
    for (u32 i = 0; i < m->ntex; i++) {
        const Tex *t = &m->tex[i];
        if (t->map < 0 || TEX_COORD(t->flags) != TEX_COORD_SHADOW || !(t->flags & TEX_LIGHTMAP_SHADOW)) continue;
        s32 y = tev_new(e, t->map);
        color_in(e, y, kZero, node(x, SEL_RGB), src(SRC_TEX, SEL_RGB), kZero, RM_OP_ADD);
        alpha_in(e, y, kZero, kZero, kZero, node(x, SEL_A), RM_OP_ADD);
        x = y;
    }
    return x;
}

// Nodes -> RmStages. Constants go into each stage's k: a colour in rgb, scalars in a, then r, g, b.
static bool texp_to_stages(TExp *e, s32 final, RmDraw *d, HsdStats *st)
{
    (void)final;
    if (e->nn > RM_STAGES || e->overflow) {
        st->stage_overflow++;
        return false;
    }
    d->nstages = (u8)e->nn;
    for (s32 i = 0; i < e->nn; i++) {
        const TNode *n = &e->n[i];
        RmStage *s = &d->stage[i];
        memset(s, 0, sizeof *s);
        s->map = n->map;
        bool k_rgb = false, k_used[4] = { false };
        u8 kx_val[4];
        for (int pass = 0; pass < 2; pass++) {
            const Opnd *in = pass ? n->ain : n->cin;
            for (int k = 0; k < 4; k++) {
                const Opnd *o = &in[k];
                u8 code = RM_IN_ZERO;
                switch (o->src) {
                case SRC_ZERO: code = RM_IN_ZERO; break;
                case SRC_ONE: code = RM_IN_ONE; break;
                case SRC_HALF: code = RM_IN_HALF; break;
                case SRC_TEX: code = o->sel == SEL_RGB ? RM_IN_TEXC : RM_IN_TEXA; break;
                case SRC_RAS0: code = o->sel == SEL_RGB ? RM_IN_RAS0C : RM_IN_RAS0A; break;
                case SRC_RAS1: code = o->sel == SEL_RGB ? RM_IN_RAS1C : RM_IN_RAS1A; break;
                case SRC_NODE: code = (u8)((o->sel == SEL_RGB ? RM_IN_STAGEC : RM_IN_STAGEA) + o->node); break;
                case SRC_CNST:
                    if (o->sel == SEL_RGB && !pass) {
                        if (!k_rgb) {
                            s->k[0] = o->c[0], s->k[1] = o->c[1], s->k[2] = o->c[2];
                            k_rgb = true;
                            k_used[0] = k_used[1] = k_used[2] = true;
                        }
                        code = RM_IN_KC;
                    } else {
                        // A scalar: reuse a slot holding the same value, else take a free one.
                        static const u8 kslot[4] = { 3, 0, 1, 2 };
                        static const u8 kcode[4] = { RM_IN_KA, RM_IN_KR, RM_IN_KG, RM_IN_KB };
                        u8 v = o->sel == SEL_RGB ? o->c[0] : o->x;
                        int got = -1;
                        for (int q = 0; q < 4 && got < 0; q++)
                            if (k_used[kslot[q]] && !(k_rgb && kslot[q] < 3) && kx_val[kslot[q]] == v) got = q;
                        for (int q = 0; q < 4 && got < 0; q++)
                            if (!k_used[kslot[q]]) {
                                got = q;
                                k_used[kslot[q]] = true;
                                kx_val[kslot[q]] = v;
                                s->k[kslot[q]] = v;
                            }
                        if (got < 0) {
                            st->stage_overflow++;
                            code = RM_IN_ONE;
                        } else {
                            code = kcode[got];
                        }
                    }
                    break;
                }
                if (pass) s->ain[k] = code;
                else s->cin[k] = code;
            }
        }
        s->cop = n->cop, s->cbias = n->cbias, s->cscale = n->cscale, s->cclamp = n->cclamp;
        s->aop = n->aop, s->abias = n->abias, s->ascale = n->ascale, s->aclamp = n->aclamp;
        // GX_TB_* is ZERO, ADDHALF, SUBHALF; GX_CS_* is 1, 2, 4, DIVIDE_2: the same order as RM_*.
    }
    return true;
}

static u8 gx_wrap(u32 w) { return w == 0 ? RM_WRAP_CLAMP : w == 2 ? RM_WRAP_MIRROR : RM_WRAP_REPEAT; }

// ref: tobj.c:MakeTextureMtx — (s, t) = S * R * T * (u, v): scale repeat/scale, translate -trans
// (MIRROR in t shifts by one repeat).
static void tex_matrix(const Tex *t, f32 *out)
{
    f32 sx = fabsf(t->scale.x) < 1.1920929e-7F ? 0.0F : (f32)t->rep_s / t->scale.x;
    f32 sy = fabsf(t->scale.y) < 1.1920929e-7F ? 0.0F : (f32)t->rep_t / t->scale.y;
    f32 tx = -t->trans.x;
    f32 ty = -(t->trans.y + (t->wrap_t == 2 && sy != 0.0F ? 1.0F / sy : 0.0F));
    f32 rz = -t->rot.z, c = cosf(rz), s = sinf(rz);
    // R about z only (x/y rotations of a UV matrix are not used by the fighters and stages)
    out[0] = sx * c, out[1] = -sx * s, out[2] = sx * (c * tx - s * ty);
    out[3] = sy * s, out[4] = sy * c, out[5] = sy * (s * tx + c * ty);
}

typedef struct Upload { HsdModel *hm; RmModel *rm; } Upload;
static s32 tex_upload(void *u, const Tex *t, TexImg *info)
{
    HsdModel *hm = ((Upload *)u)->hm;
    RmModel *rm = ((Upload *)u)->rm;
    const DataArena *a = hm->a;
    tex_img(a, t->image, info);
    u32 key = rm_hash(0, &t->image, sizeof t->image);
    key = rm_hash(key, &t->tlut, sizeof t->tlut);
    s32 have = rm_find_texture(rm, key);
    if (have >= 0) return have;
    RmImage im;
    if (hm->target_image && t->image == hm->target_image) {
        // A render target drawn at run time (mesh_set_texture_target): a white stand-in until then
        u8 *px = malloc(4 * 4 * 4);
        memset(px, 0xFF, 4 * 4 * 4);
        info->levels = 1;   // (no chain: the stand-in, then the target)
        hm->target_tex = rm_add_texture(rm, key, 4, 4, px);
        return hm->target_tex;
    }
    if (hm->blank_image && t->image == hm->blank_image) {
        // A render target the game draws into at run time (not reproduced): black
        u8 *px = calloc(4 * 4 * 4, 1);
        for (int i = 0; i < 16; i++) px[i * 4 + 3] = 255;
        info->levels = 1;
        return rm_add_texture(rm, key, 4, 4, px);
    }
    u32 nl = 1;
    if (!hsd_image_decode_chain(a, t->image, t->tlut, no_mips() ? 1 : 16, &im, &nl)) {
        hm->st.bad_images++;
        return -1;
    }
    return rm_add_texture_levels(rm, key, im.w, im.h, nl, im.rgba);
}

// A map's minification across its image's mip chain (ref: tobj.c:HSD_TObjSetup): the TObj's HSD_TexLODDesc (minFilt, LODBias,
// bias_clamp, edgeLODEnable, max_anisotropy), else the default GX_LIN_MIP_LIN; an image without its mipmap flag keeps
// minFilt & 1 (no mips); a paletted image's LIN_MIP_LIN reads LIN_MIP_NEAR.
static void tex_lod(const Tex *t, const TexImg *im, u8 *mip, s8 *bias)
{
    *mip = RM_MIP_NONE, *bias = 0;
    if (no_mips() || im->levels < 2) return;
    u32 minf = t->lod_minf;
    const f32 lb0 = t->lod_bias;
    const u32 an = t->lod_aniso;
    if (im->indexed && minf == 5) minf = 3;
    *mip = minf == 2 || minf == 3 ? RM_MIP_NEAREST : minf == 4 || minf == 5 ? RM_MIP_LINEAR : RM_MIP_NONE;
    if (*mip && an >= 1 && an <= 2) *mip |= (u8)(an << 4);
    const f32 lb = lb0 * 8.0F;
    *bias = (s8)(lb <= -127.0F ? -127 : lb >= 127.0F ? 127 : (s32)(lb < 0.0F ? lb - 0.5F : lb + 0.5F));
}

// The draw template for a material: flags, textures, stage program, blending.
// A texture's RmModel index: decoded and added on import (tex_upload), looked up at run time; *im gets what its minification needs.
typedef s32 (*TexIndexFn)(void *u, const Tex *t, TexImg *im);

// One GX alpha compare (GX_NEVER..GX_ALWAYS = 0..7) against its reference, folded to ALWAYS (7) or NEVER (0)
// when no alpha 0..255 can change its answer; otherwise as it is.
static u8 alpha_cmp_fold(u8 comp, u8 ref)
{
    switch (comp) {
    case 1: return ref == 0 ? 0 : comp;     // LESS 0
    case 3: return ref == 255 ? 7 : comp;   // LEQUAL 255
    case 4: return ref == 255 ? 0 : comp;   // GREATER 255
    case 6: return ref == 0 ? 7 : comp;     // GEQUAL 0
    default: return comp;
    }
}

static bool build_draw(HsdStats *st, const Mat *m, RmDraw *d, TexIndexFn texidx, void *u)
{
    d->flags = RM_STAGED | RM_ZTEST | RM_ZWRITE;
    u32 rmode = m->rendermode;
    // ref: state.c:HSD_SetupChannelMode (rendermode & 7): 4 lit, 2 vertex colour, else white
    switch (rmode & 7) {
    case 4: d->chan = RM_CHAN_LIT; break;
    case 2: d->chan = RM_CHAN_VTX; break;
    default: d->chan = RM_CHAN_WHITE; break;
    }
    memcpy(d->amb, m->amb, 4);
    d->shininess = (rmode & RENDER_SPECULAR) ? (m->shininess > 0.0F ? m->shininess : 1.0F) : 0.0F;
    if (rmode & RENDER_SPECULAR) d->flags |= RM_GX_SPEC;   // HSD_SetMaterialShininess: GXInitLightShininess
    // ref: mobj.c:HSD_MObjSetup: a RENDER_SHADOW material takes the shadows' TObjs after its own (tobj_shadows: the fighters'
    // lbShadow textures, TObjSetupTevModulateShadow multiplies them in last); the frontend draws them as MeshView.shadow
    if (rmode & RENDER_SHADOW) d->flags |= RM_SHADOW_RECV;
    for (u32 i = 0; i < m->ntex; i++) {
        const Tex *t = &m->tex[i];
        if (t->map < 0) continue;
        if (t->map >= RM_MAPS) {
            st->tobj_dropped++;
            continue;
        }
        TexImg im = { 0, 0 };
        d->tex[t->map] = texidx(u, t, &im);
        d->wrap[t->map][0] = gx_wrap(t->wrap_s);
        d->wrap[t->map][1] = gx_wrap(t->wrap_t);
        u32 coord = TEX_COORD(t->flags);
        d->texgen[t->map] = coord == TEX_COORD_REFLECTION || coord == TEX_COORD_HILIGHT ? RM_TG_SPHERE
                            : coord == TEX_COORD_SHADOW                              ? RM_TG_PROJ
                            : t->src == 5                                            ? RM_TG_UV1
                                                                                     : RM_TG_UV0;
        tex_matrix(t, d->texmtx[t->map]);
        if (t->mag == 0) d->flags |= RM_FILTER_POINT;
        tex_lod(t, &im, &d->mip[t->map], &d->lod_bias[t->map]);
    }
    TExp e;
    memset(&e, 0, sizeof e);
    s32 fin = mobj_texp(&e, m);
    // Maps beyond RM_MAPS read white.
    for (s32 i = 0; i < e.nn; i++)
        if (e.n[i].map >= RM_MAPS) e.n[i].map = -1;
    if (!texp_to_stages(&e, fin, d, st)) {
        // Too long for the stage program: the first texture modulated by the lit diffuse.
        d->nstages = 1;
        RmStage *s = &d->stage[0];
        memset(s, 0, sizeof *s);
        s->map = d->tex[0] >= 0 ? 0 : -1;
        s->cin[0] = RM_IN_ZERO, s->cin[1] = RM_IN_TEXC, s->cin[2] = RM_IN_RAS0C, s->cin[3] = RM_IN_ZERO;
        s->ain[0] = RM_IN_ZERO, s->ain[1] = RM_IN_ZERO, s->ain[2] = RM_IN_ZERO, s->ain[3] = RM_IN_TEXA;
        s->cclamp = s->aclamp = 1;
    }
    // ref: state.c:HSD_SetupPEMode
    const u8 *pe = m->has_pe ? m->ped : NULL;
    if (pe) {
        u8 fl = pe[0], type = pe[4], sf = pe[5], df = pe[6];
        if (!(fl & 0x10)) d->flags &= ~(u32)RM_ZTEST;
        // z_comp (GX_NEVER..GX_ALWAYS): ALWAYS is no test; LESS/LEQUAL are the test as drawn
        if (pe[8] == 7) d->flags &= ~(u32)RM_ZTEST;
        if (!(fl & 0x20)) d->flags &= ~(u32)RM_ZWRITE;
        if (type == 1) {
            d->flags |= RM_BLEND;
            // GX_BL_*: ZERO ONE SRCCLR/DSTCLR INVSRCCLR/INVDSTCLR SRCALPHA INVSRCALPHA DSTALPHA INVDSTALPHA
            static const u8 ksrc[8] = { RM_BF_ZERO, RM_BF_ONE, RM_BF_DST_COLOR, RM_BF_INV_DST_COLOR, RM_BF_SRC_ALPHA,
                                        RM_BF_INV_SRC_ALPHA, RM_BF_DST_ALPHA, RM_BF_INV_DST_ALPHA };
            static const u8 kdst[8] = { RM_BF_ZERO, RM_BF_ONE, RM_BF_SRC_COLOR, RM_BF_INV_SRC_COLOR, RM_BF_SRC_ALPHA,
                                        RM_BF_INV_SRC_ALPHA, RM_BF_DST_ALPHA, RM_BF_INV_DST_ALPHA };
            d->blend_src = ksrc[sf & 7];
            d->blend_dst = kdst[df & 7];
        } else if (type != 0) {
            st->pe_approx++;
        }
        // Alpha compare: comp0 ref0 op comp1 ref1. The common "alpha > ref" forms become the test.
        // A compare against 0 or 255 that every alpha passes or fails (GEQUAL 0, LEQUAL 255, ...) is ALWAYS / NEVER:
        // Yoshi's Story's leaf cut-outs are "GEQUAL 0xE7 AND LEQUAL 0xFF", the second half always true.
        u8 c0 = alpha_cmp_fold(pe[9], pe[1]), r0 = pe[1], op = pe[10], c1 = alpha_cmp_fold(pe[11], pe[2]), r1 = pe[2];
        if ((c0 == 7 && op == 0) || (c0 == 0 && op == 1)) {   // (ALWAYS AND x, NEVER OR x: the test is the second slot's)
            u8 t = c0;
            c0 = c1, c1 = t, r0 = r1;
        }
        bool pass1 = c1 == 7, fail1 = c1 == 0;
        if ((c0 == 4 || c0 == 6) && ((op == 0 && pass1) || (op == 1 && fail1))) {
            d->flags |= RM_ALPHA_TEST;
            d->alpha_ref = c0 == 4 ? ((f32)r0 + 0.5F) / 255.0F : (f32)r0 / 255.0F;
        } else if (!(c0 == 7 && (op == 1 || pass1))) {
            st->pe_approx++;
        }
    } else {
        if (rmode & RENDER_XLU) d->flags |= RM_BLEND;
        if (rmode & RENDER_NO_ZUPDATE) d->flags &= ~(u32)RM_ZWRITE;
        if (rmode & RENDER_ZMODE_ALWAYS) d->flags &= ~(u32)RM_ZTEST;
        if (!(rmode & RENDER_NO_ZUPDATE) && (rmode & RENDER_XLU)) {
            d->flags |= RM_ALPHA_TEST;   // GX_GREATER 0
            d->alpha_ref = 0.5F / 255.0F;
        }
    }
    // The pass HSD draws it in (dobj.c:DObjLoad from the render mode's XLU / NO_ZUPDATE bits,
    // displayfunc.c:HSD_JObjDispDObj): opaque, TEXEDGE (translucent that updates Z), XLU
    u32 trsp = rmode & 0x60000000u;
    d->layer = trsp == 0x40000000u ? 2 : trsp == 0x60000000u ? 1 : (d->flags & RM_BLEND) ? 3 : 0;
    return true;
}

// --- geometry -----------------------------------------------------------------------------------

typedef struct VAttr { u32 attr, type, cnt, comp; u8 frac; u16 stride; DataAddr base; } VAttr;

static u32 comp_size(u32 comp) { return comp == 0 || comp == 1 ? 1 : comp == 2 || comp == 3 ? 2 : 4; }

static f32 read_comp(const u8 *p, u32 comp, u8 frac)
{
    f32 s = 1.0F / (f32)(1u << (frac & 31));
    switch (comp) {
    case 0: return (f32)p[0] * s;
    case 1: return (f32)(s8)p[0] * s;
    case 2: return (f32)be_u16(p) * s;
    case 3: return (f32)(s16)be_u16(p) * s;
    default: return be_f32(p);
    }
}

// Bytes one direct attribute takes in the display list.
static u32 direct_size(const VAttr *v)
{
    if (v->attr <= 8) return 1;   // matrix indices
    if (v->attr == GX_VA_POS) return comp_size(v->comp) * (v->cnt ? 3 : 2);
    if (v->attr == GX_VA_NRM || v->attr == GX_VA_NBT) return comp_size(v->comp) * (v->cnt ? 9 : 3);
    if (v->attr == GX_VA_CLR0 || v->attr == GX_VA_CLR1) {
        static const u8 k[6] = { 2, 3, 4, 2, 3, 4 };
        return v->comp < 6 ? k[v->comp] : 4;
    }
    if (v->attr >= GX_VA_TEX0 && v->attr <= GX_VA_TEX7) return comp_size(v->comp) * (v->cnt ? 2 : 1);
    return 0;
}

static void read_color(const u8 *p, u32 comp, u8 *o)
{
    switch (comp) {
    case 0: {   // RGB565
        u32 v = be_u16(p);
        o[0] = (u8)(((v >> 11) & 31) * 255 / 31), o[1] = (u8)(((v >> 5) & 63) * 255 / 63), o[2] = (u8)((v & 31) * 255 / 31);
        o[3] = 255;
        break;
    }
    case 1: case 2: o[0] = p[0], o[1] = p[1], o[2] = p[2], o[3] = 255; break;
    case 3: {   // RGBA4
        u32 v = be_u16(p);
        o[0] = (u8)(((v >> 12) & 15) * 17), o[1] = (u8)(((v >> 8) & 15) * 17), o[2] = (u8)(((v >> 4) & 15) * 17);
        o[3] = (u8)((v & 15) * 17);
        break;
    }
    case 4: {   // RGBA6
        u32 v = ((u32)p[0] << 16) | ((u32)p[1] << 8) | p[2];
        o[0] = (u8)(((v >> 18) & 63) * 255 / 63), o[1] = (u8)(((v >> 12) & 63) * 255 / 63);
        o[2] = (u8)(((v >> 6) & 63) * 255 / 63), o[3] = (u8)((v & 63) * 255 / 63);
        break;
    }
    default: o[0] = p[0], o[1] = p[1], o[2] = p[2], o[3] = p[3]; break;
    }
}

typedef struct DVert { f32 pos[3], nrm[3], uv[2][2]; u8 col[4]; u8 mtx; bool has_col, has_nrm; } DVert;

// Skinning of one PObj: the palette slot and optional rest transform per matrix index.
typedef struct PSkin { u16 slot[10]; RmMtx34 bake; bool baked; u16 fallback; } PSkin;

static void emit_tri(RmModel *rm, RmDraw **dp, const DVert *v[3], const PSkin *sk)
{
    RmVertex *o = rm_push_verts(rm, 3);
    RmDraw *d = &rm->d[rm->nd - 1];
    *dp = d;
    d->count += 3;
    // GX's front faces wind the other way from the mesh pass's (GL counter-clockwise in a y-up
    // window): emit each triangle reversed so HSD's cull modes keep their meaning.
    static const int kOrder[3] = { 0, 2, 1 };
    for (int k = 0; k < 3; k++) {
        const DVert *s = v[kOrder[k]];
        f32 p[3] = { s->pos[0], s->pos[1], s->pos[2] }, n[3] = { s->nrm[0], s->nrm[1], s->nrm[2] };
        if (sk->baked) {
            mtx_point(&sk->bake, p, p);
            mtx_dir(&sk->bake, n, n);
        }
        memcpy(o[k].pos, p, sizeof p);
        f32 l = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        if (l > 1e-12F)
            for (int c = 0; c < 3; c++) o[k].nrm[c] = (s8)lrintf(n[c] / l * 127.0F);
        else o[k].nrm[2] = 127;
        o[k].uv0[0] = s->uv[0][0], o[k].uv0[1] = s->uv[0][1];
        o[k].uv1[0] = s->uv[1][0], o[k].uv1[1] = s->uv[1][1];
        if (s->has_col) memcpy(o[k].color, s->col, 4);
        else o[k].color[0] = o[k].color[1] = o[k].color[2] = o[k].color[3] = 255;
        u32 mi = s->mtx / 3u;
        o[k].bone = mi < 10 ? sk->slot[mi] : sk->fallback;
        for (int c = 0; c < 3; c++) {
            f32 *mn = &rm->bmin.x, *mx = &rm->bmax.x;
            if (p[c] < mn[c]) mn[c] = p[c];
            if (p[c] > mx[c]) mx[c] = p[c];
        }
    }
}

// The rest `right` factor of _HSD_mkEnvelopeModelNodeMtx for DObjs on joint m (false: none).
// ref: displayfunc.c:_HSD_mkEnvelopeModelNodeMtx, HSD_JObjFindSkeleton
static bool envelope_right(const HsdTree *t, s32 m, RmMtx34 *out)
{
    if (t->flags[m] & JOBJ_SKELETON_ROOT) return false;
    s32 x = m;
    while (x >= 0 && !(t->flags[x] & (JOBJ_SKELETON | JOBJ_SKELETON_ROOT))) x = t->parent[x];
    if (x < 0) return false;
    RmMtx34 inv;
    if (x == m) {
        mtx_inverse(&t->ib[x], out);
    } else if (t->flags[x] & JOBJ_SKELETON_ROOT) {
        mtx_inverse(&t->world[x], &inv);
        mtx_concat(&inv, &t->world[m], out);
    } else {
        RmMtx34 n;
        mtx_concat(&t->world[x], &t->ib[x], &n);
        mtx_inverse(&n, &inv);
        mtx_concat(&inv, &t->world[m], out);
    }
    return true;
}

static void pobj_skin(HsdModel *hm, DataAddr pobj, u32 pflags, s32 owner, PSkin *sk)
{
    const DataArena *a = hm->a;
    RmInfl one = { (u16)owner, 0, 0, 1.0F };
    u16 owner_slot = rm_skin_slot(&hm->skin, &one, 1);
    for (int i = 0; i < 10; i++) sk->slot[i] = owner_slot;
    sk->fallback = owner_slot;
    sk->baked = false;
    u32 type = POBJ_TYPE(pflags);
    DataAddr u = R32(a, pobj + 0x14);
    if (type == POBJ_SHAPEANIM) {
        hm->st.pobj_shape++;
        return;
    }
    if (type == POBJ_SKIN) {
        if (!u) {
            hm->st.pobj_rigid++;
            return;
        }
        // ref: pobj.c:SetupSharedVtxModelMtx: PNMTX0 the joint, PNMTX1 u.jobj
        hm->st.pobj_shared++;
        s32 j1 = hsd_tree_find(&hm->tree, u);
        if (j1 >= 0) {
            RmInfl i1 = { (u16)j1, 0, 0, 1.0F };
            sk->slot[1] = rm_skin_slot(&hm->skin, &i1, 1);
        }
        return;
    }
    // ref: pobj.c:SetupEnvelopeModelMtx
    hm->st.pobj_env++;
    bool right = envelope_right(&hm->tree, owner, &sk->bake);
    if (right) {
        sk->baked = true;
        hm->st.env_baked_right++;
    }
    for (u32 e = 0; e < 10 && u; e++) {
        DataAddr ed = R32(a, u + 4 * e);
        if (!ed) break;
        RmInfl infl[16];
        u32 n = 0;
        for (u32 k = 0; k < 64; k++) {
            DataAddr jd = R32(a, ed + 8 * k);
            if (!jd) break;
            s32 j = hsd_tree_find(&hm->tree, jd);
            if (j < 0 || n >= 16) continue;
            infl[n++] = (RmInfl){ (u16)j, 1, 0, RF(a, ed + 8 * k + 4) };
        }
        if (!n) continue;
        if (n > hm->st.max_infl) hm->st.max_infl = n;
        if (n == 1 && infl[0].weight >= 1.0F - 1.1920929e-7F) {
            infl[0].weight = 1.0F;
            infl[0].inv_bind = right ? 1 : 0;
        }
        sk->slot[e] = rm_skin_slot(&hm->skin, infl, n);
    }
}

// An attribute's place in a display list's vertex (GX's order).
static u32 attr_order(u32 attr) { return attr == GX_VA_NBT ? GX_VA_NRM : attr; }

// Make the model's last draw the kind the next primitives need: a triangle draw (the pobj's cull bits) or a point
// draw (RM_POINT, never culled: each point is a camera-facing square the vertex stage expands). A draw that is still
// empty is converted in place; otherwise a copy starts a new run.
static RmDraw *draw_mode(RmModel *rm, bool point, u32 cull)
{
    RmDraw *d = &rm->d[rm->nd - 1];
    const u32 cullbits = RM_CULL_BACK | RM_CULL_FRONT;
    u32 want = point ? ((d->flags | RM_POINT) & ~cullbits)
                     : ((d->flags & ~(RM_POINT | cullbits)) | ((cull & POBJ_CULLBACK) ? RM_CULL_BACK : 0) | ((cull & POBJ_CULLFRONT) ? RM_CULL_FRONT : 0));
    if (want == d->flags) return d;
    if (d->count) {
        RmDraw c = *d;
        d = rm_push_draw(rm);
        *d = c;
        d->first = rm->nv;
        d->count = 0;
    }
    d->flags = want;
    return d;
}

// The GX points of draws first_draw.. drawn at `gx_size` (GXSetPointSize: 1/6 pixel; the importer draws 1 pixel, MELEE_POINT_SIZE_DEFAULT): what
// the code that draws the model sets as render state first (HSD_StateSetPointSize).
void hsd_points_size(RmModel *rm, u32 first_draw, u32 gx_size)
{
    for (u32 i = first_draw; i < rm->nd; i++) {
        const RmDraw *d = &rm->d[i];
        if (!(d->flags & RM_POINT)) continue;
        for (u32 k = 0; k < d->count; k++) rm->v[d->first + k].uv3[0] = (f32)gx_size / 12.0F;
    }
}

// A GX point as a square of two triangles at its position: the corner (-1 or 1 each way) in uv2 and the half side in
// pixels of GX's 640 x 480 frame buffer in uv3.x; the vertex stage offsets the clip position by that, so the point
// stays the same size on screen at any distance (the hardware's rasterised point). ref: GXSetPointSize
static void emit_point(RmModel *rm, const DVert *s, const PSkin *sk, f32 half_px)
{
    static const f32 kCorner[6][2] = { { -1, -1 }, { 1, -1 }, { 1, 1 }, { -1, -1 }, { 1, 1 }, { -1, 1 } };
    RmVertex *o = rm_push_verts(rm, 6);
    RmDraw *d = &rm->d[rm->nd - 1];
    d->count += 6;
    f32 p[3] = { s->pos[0], s->pos[1], s->pos[2] }, n[3] = { s->nrm[0], s->nrm[1], s->nrm[2] };
    if (sk->baked) {
        mtx_point(&sk->bake, p, p);
        mtx_dir(&sk->bake, n, n);
    }
    f32 nl = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    for (int k = 0; k < 6; k++) {
        memcpy(o[k].pos, p, sizeof p);
        if (nl > 1e-12F)
            for (int c = 0; c < 3; c++) o[k].nrm[c] = (s8)lrintf(n[c] / nl * 127.0F);
        else o[k].nrm[2] = 127;
        o[k].uv0[0] = s->uv[0][0], o[k].uv0[1] = s->uv[0][1];
        o[k].uv1[0] = s->uv[1][0], o[k].uv1[1] = s->uv[1][1];
        o[k].uv2[0] = kCorner[k][0], o[k].uv2[1] = kCorner[k][1];
        o[k].uv3[0] = half_px;
        if (s->has_col) memcpy(o[k].color, s->col, 4);
        else o[k].color[0] = o[k].color[1] = o[k].color[2] = o[k].color[3] = 255;
        u32 mi = s->mtx / 3u;
        o[k].bone = mi < 10 ? sk->slot[mi] : sk->fallback;
        for (int c = 0; c < 3; c++) {
            f32 *mn = &rm->bmin.x, *mx = &rm->bmax.x;
            if (p[c] < mn[c]) mn[c] = p[c];
            if (p[c] > mx[c]) mx[c] = p[c];
        }
    }
}

// Decode one PObj's display list into triangles appended to the current draw.
static void pobj_geometry(HsdModel *hm, RmModel *rm, DataAddr pobj, const PSkin *sk)
{
    const DataArena *a = hm->a;
    VAttr at[MAX_ATTRS];
    u32 nat = 0;
    for (DataAddr v = R32(a, pobj + 0x8); v && nat < MAX_ATTRS; v += 0x18) {
        const u8 *p = P(a, v, 0x18);
        if (!p || be_u32(p) == GX_VA_NULL) break;
        VAttr *x = &at[nat++];
        x->attr = be_u32(p), x->type = be_u32(p + 4), x->cnt = be_u32(p + 8), x->comp = be_u32(p + 12);
        x->frac = p[16];
        x->stride = be_u16(p + 18);
        x->base = be_u32(p + 20);
    }
    // GX sends attributes in GXAttr order, except that the normal, binormal and tangent (GX_VA_NBT, 25) come where
    // the normal (GX_VA_NRM, 10) would: after the position, before the colours and texture coordinates. Sorting NBT
    // by its own number read a bump-mapped mesh's normals from its texture index bytes (the entrance stand's).
    for (u32 i = 1; i < nat; i++)
        for (u32 k = i; k > 0 && attr_order(at[k - 1].attr) > attr_order(at[k].attr); k--) {
            VAttr t = at[k];
            at[k] = at[k - 1];
            at[k - 1] = t;
        }
    u32 ndisp = R16(a, pobj + 0xE) * 32u;
    const u8 *dl = P(a, R32(a, pobj + 0x10), ndisp);
    if (!dl) {
        hm->st.bad_prims++;
        return;
    }
    u32 pcull = R16(a, pobj + 0xC) & (POBJ_CULLFRONT | POBJ_CULLBACK);
    RmDraw *d = draw_mode(rm, false, pcull);
    DVert *vs = NULL;
    u32 capv = 0;
    u32 pc = 0;
    while (pc < ndisp) {
        u8 op = dl[pc++];
        if (op == 0) continue;                              // NOP (padding)
        if ((op & 0x80) == 0) {                             // non-primitive commands: stop (unused in HSD lists)
            hm->st.bad_prims++;
            break;
        }
        u32 prim = op & 0xF8;
        if (pc + 2 > ndisp) break;
        u32 n = be_u16(dl + pc);
        pc += 2;
        if (n > capv) {
            capv = n;
            vs = realloc(vs, sizeof *vs * capv);
        }
        bool ok = true;
        for (u32 i = 0; i < n && ok; i++) {
            DVert *o = &vs[i];
            memset(o, 0, sizeof *o);
            for (u32 k = 0; k < nat && ok; k++) {
                const VAttr *x = &at[k];
                const u8 *src;
                u32 sz = x->type == GX_DIRECT ? direct_size(x) : x->type == GX_INDEX8 ? 1 : x->type == GX_INDEX16 ? 2 : 0;
                if (pc + sz > ndisp) { ok = false; break; }
                if (x->type == GX_DIRECT) {
                    src = dl + pc;
                } else if (x->type == GX_INDEX8 || x->type == GX_INDEX16) {
                    u32 idx = x->type == GX_INDEX8 ? dl[pc] : be_u16(dl + pc);
                    src = P(a, x->base + idx * x->stride, direct_size(x));
                } else {
                    continue;
                }
                pc += sz;
                if (!src) { hm->st.bad_attrs++; continue; }
                if (x->attr == GX_VA_PNMTXIDX) {
                    o->mtx = src[0];
                } else if (x->attr == GX_VA_POS) {
                    u32 cs = comp_size(x->comp);
                    o->pos[0] = read_comp(src, x->comp, x->frac);
                    o->pos[1] = read_comp(src + cs, x->comp, x->frac);
                    o->pos[2] = x->cnt ? read_comp(src + 2 * cs, x->comp, x->frac) : 0.0F;
                } else if (x->attr == GX_VA_NRM || x->attr == GX_VA_NBT) {
                    u32 cs = comp_size(x->comp);
                    u8 fr = x->comp == 1 ? 6 : x->comp == 3 ? 14 : x->frac;
                    for (int c = 0; c < 3; c++) o->nrm[c] = read_comp(src + cs * (u32)c, x->comp, fr);
                    o->has_nrm = true;
                } else if (x->attr == GX_VA_CLR0) {
                    read_color(src, x->comp, o->col);
                    o->has_col = true;
                } else if (x->attr >= GX_VA_TEX0 && x->attr <= GX_VA_TEX0 + 1) {
                    u32 cs = comp_size(x->comp), t = x->attr - GX_VA_TEX0;
                    o->uv[t][0] = read_comp(src, x->comp, x->frac);
                    o->uv[t][1] = x->cnt ? read_comp(src + cs, x->comp, x->frac) : 0.0F;
                }
            }
        }
        if (!ok) {
            hm->st.bad_prims++;
            break;
        }
        const DVert *tri[3];
        d = draw_mode(rm, prim == 0xB8, pcull);
        switch (prim) {
        case 0x80:   // GX_QUADS
            for (u32 i = 0; i + 3 < n; i += 4) {
                tri[0] = &vs[i], tri[1] = &vs[i + 1], tri[2] = &vs[i + 2];
                emit_tri(rm, &d, tri, sk);
                tri[0] = &vs[i], tri[1] = &vs[i + 2], tri[2] = &vs[i + 3];
                emit_tri(rm, &d, tri, sk);
            }
            break;
        case 0x90:   // GX_TRIANGLES
            for (u32 i = 0; i + 2 < n; i += 3) {
                tri[0] = &vs[i], tri[1] = &vs[i + 1], tri[2] = &vs[i + 2];
                emit_tri(rm, &d, tri, sk);
            }
            break;
        case 0x98:   // GX_TRIANGLESTRIP
            for (u32 i = 0; i + 2 < n; i++) {
                if (i & 1) tri[0] = &vs[i + 1], tri[1] = &vs[i];
                else tri[0] = &vs[i], tri[1] = &vs[i + 1];
                tri[2] = &vs[i + 2];
                emit_tri(rm, &d, tri, sk);
            }
            break;
        case 0xA0:   // GX_TRIANGLEFAN
            for (u32 i = 1; i + 1 < n; i++) {
                tri[0] = &vs[0], tri[1] = &vs[i], tri[2] = &vs[i + 1];
                emit_tri(rm, &d, tri, sk);
            }
            break;
        case 0xB8: {   // GX_POINTS: the size is render state a stage's draw callback sets (hsd_points_size), not mesh data
            // ref: state.c:HSD_StateSetPointSize, grizumi.c:grIzumi_801CCB90 (18: 3 pixels). Size is in 1/6 pixel.
            f32 half = (f32)MELEE_POINT_SIZE_DEFAULT / 12.0F;
            for (u32 i = 0; i < n; i++) emit_point(rm, &vs[i], sk, half);
            hm->st.point_prims++;
            break;
        }
        default:     // lines
            hm->st.line_prims++;
            hm->st.bad_prims++;
            break;
        }
        hm->st.verts += n;
    }
    free(vs);
    (void)d;
}

s32 hsd_model_dobj(HsdModel *hm, u32 i, RmModel *rm, f32 frame, const f32 *tobj_frame)
{
    const DataArena *a = hm->a;
    if (i >= hm->ndobj) return -1;
    DataAddr dd = hm->dobj[i];
    s32 owner = hm->djoint[i];
    Mat m;
    if (!load_mat(hm, i, R32(a, dd + 0x8), hm->dmatanim[i], frame, tobj_frame, hm->dtobj0[i], &m)) return -1;
    RmDraw tmpl;
    memset(&tmpl, 0, sizeof tmpl);
    for (int k = 0; k < RM_MAPS; k++) {
        tmpl.tex[k] = -1;
        tmpl.texmtx[k][0] = tmpl.texmtx[k][4] = 1.0F;
    }
    Upload up = { hm, rm };
    build_draw(&hm->st, &m, &tmpl, tex_upload, &up);
    u32 part = rm_part_begin(rm);
    u32 tris0 = 0;
    for (u32 k = rm->p[part].first_draw; k < rm->nd; k++) tris0 += rm->d[k].count;
    s32 cur_cull = -1;
    for (DataAddr p = R32(a, dd + 0xC); p && P(a, p, 0x18); p = R32(a, p + 0x4)) {
        hm->st.pobjs++;
        u32 pf = R16(a, p + 0xC);
        u32 cull = pf & (POBJ_CULLFRONT | POBJ_CULLBACK);
        if (cull == (POBJ_CULLFRONT | POBJ_CULLBACK)) continue;   // ref: pobj.c:HSD_PObjDisp
        if ((s32)cull != cur_cull || rm->nd == rm->p[part].first_draw) {
            RmDraw *d = rm_push_draw(rm);
            *d = tmpl;
            d->first = rm->nv;
            d->count = 0;
            if (cull & POBJ_CULLBACK) d->flags |= RM_CULL_BACK;
            if (cull & POBJ_CULLFRONT) d->flags |= RM_CULL_FRONT;
            cur_cull = (s32)cull;
        }
        PSkin sk;
        pobj_skin(hm, p, pf, owner, &sk);
        u32 nv0 = rm->nv;
        pobj_geometry(hm, rm, p, &sk);
        hm->st.tris += (rm->nv - nv0) / 3;
    }
    rm_part_end(rm, part);
    // Drop empty draws at the end of the part.
    while (rm->nd > rm->p[part].first_draw && rm->d[rm->nd - 1].count == 0) rm->nd--, rm->p[part].ndraws--;
    (void)tris0;
    return rm->p[part].ndraws ? (s32)part : -1;
}

// --- animation (render side) ------------------------------------------------------------------------

#define JOBJ_HIDDEN (1u << 4)

typedef struct HTrack {
    AnimTrack tr;
    f32 t_first;              // no update before this frame (the FObj's startframe)
    u8 type;                  // HSD_A_J_* / HSD_A_M_* / HSD_A_T_*
} HTrack;

typedef struct HAObj {
    f32 end;                  // HSD_AObjDesc.end_frame
    u8 loop;                  // AOBJ_LOOP, or the anim set's loop flag
    u32 first, n;             // tracks
    u32 img0, nimg, tlut0, ntlut;   // a texture animation's image and TLUT tables (HsdAnimLib.addr)
} HAObj;

typedef struct TexKey { u32 key; s32 idx; TexImg im; } TexKey;   // (im: read on import, the arena is gone at run time)

struct HsdAnimLib {
    u32 nsets, njoints, ndobj, ntobj;
    s32 *jaobj;               // [nsets][njoints] joint AObj, -1 none
    s32 *maobj;               // [nsets][ndobj] material AObj
    s32 *taobj;               // [nsets][ntobj] texture AObj (global TObj numbering, HsdModel.dtobj0)
    HAObj *aobj;
    u32 naobj, capaobj;
    HTrack *trk;
    u32 ntrk, captrk;
    DataAddr *addr;           // image descs / TLUT descs of the texture animations
    u32 naddr, capaddr;
    Mat *mat;                 // [ndobj] each DObj's material at rest
    u8 *mat_ok;
    u16 *subtree;             // [njoints] joints in each joint's subtree (itself included)
    TexKey *tex;
    u32 ntex, captex;
    s32 *thash;               // open-addressed index into tex[] by key (-1 empty), thcap a power of two (0: none yet)
    u32 thcap;
    HsdStats st;
};

// The texture keys' index: a texture-animated model (IfAll's stock icons: every fighter's every costume) can name thousands of
// image / TLUT pairs, which a linear scan made quadratic (seconds) when added and slow when drawn.
static s32 tex_key_slot(const HsdAnimLib *l, u32 key)
{
    if (!l->thcap) return -1;
    for (u32 h = (key * 2654435761u) & (l->thcap - 1);; h = (h + 1) & (l->thcap - 1)) {
        s32 i = l->thash[h];
        if (i < 0 || l->tex[i].key == key) return (s32)h;
    }
}

static s32 tex_key_find(const HsdAnimLib *l, u32 key)
{
    s32 h = tex_key_slot(l, key);
    return h >= 0 && l->thash[h] >= 0 ? (s32)l->thash[h] : -1;   // (the entry's index in tex[])
}

static void tex_key_add(HsdAnimLib *l, u32 key, s32 idx, TexImg im)
{
    if (tex_key_find(l, key) >= 0) return;
    if ((l->ntex + 1) * 2 > l->thcap) {   // grow the index (load under a half) and re-place every key
        u32 cap = l->thcap ? l->thcap * 2 : 64;
        free(l->thash);
        l->thash = malloc(sizeof *l->thash * cap);
        for (u32 i = 0; i < cap; i++) l->thash[i] = -1;
        l->thcap = cap;
        for (u32 i = 0; i < l->ntex; i++) l->thash[tex_key_slot(l, l->tex[i].key)] = (s32)i;
    }
    l->tex = grow(l->tex, &l->captex, l->ntex + 1, sizeof *l->tex);
    l->tex[l->ntex] = (TexKey){ key, idx, im };
    l->thash[tex_key_slot(l, key)] = (s32)l->ntex;
    l->ntex++;
}

static u32 tex_key(DataAddr image, DataAddr tlut)
{
    u32 key = rm_hash(0, &image, sizeof image);
    return rm_hash(key, &tlut, sizeof tlut);
}

// The FObjs of an AObjDesc as tracks. Returns the AObj's index, -1 without tracks.
static s32 compile_aobj(HsdAnimLib *l, const DataArena *a, DataAddr ad, u8 force_loop)
{
    const u8 *p = P(a, ad, 0x10);
    if (!p) return -1;
    HAObj o;
    memset(&o, 0, sizeof o);
    o.end = be_f32(p + 4);
    o.loop = (u8)(((be_u32(p) & (1u << 29)) != 0) || force_loop);   // AOBJ_LOOP
    o.first = l->ntrk;
    for (DataAddr fo = be_u32(p + 8); fo && P(a, fo, 0x14) && o.n < 64; fo = R32(a, fo)) {
        HTrack t;
        memset(&t, 0, sizeof t);
        t.type = R8(a, fo + 0xC);
        if (!melee_fobj_compile(a, fo, &t.tr, &t.t_first)) continue;
        l->trk = grow(l->trk, &l->captrk, l->ntrk + 1, sizeof *l->trk);
        l->trk[l->ntrk++] = t;
        o.n++;
    }
    if (!o.n) return -1;
    l->aobj = grow(l->aobj, &l->capaobj, l->naobj + 1, sizeof *l->aobj);
    l->aobj[l->naobj] = o;
    return (s32)l->naobj++;
}

typedef struct AnimBuild { HsdAnimLib *l; HsdModel *m; RmModel *rm; u32 set; u8 loop; u32 j, d; } AnimBuild;

// A DObj's MatAnim (and its TObjs' TexAnims, matched by GX_TEXMAPn id) for one set.
static void compile_matanim(AnimBuild *b, u32 dobj, DataAddr ma)
{
    HsdAnimLib *l = b->l;
    const DataArena *a = b->m->a;
    l->maobj[b->set * l->ndobj + dobj] = compile_aobj(l, a, R32(a, ma + 0x4), b->loop);
    DataAddr mobj = R32(a, b->m->dobj[dobj] + 0x8);
    u32 gi = 0;
    for (DataAddr t = mobj ? R32(a, mobj + 0x8) : 0; t && P(a, t, 0x5C) && gi < 64; t = R32(a, t + 0x4), gi++) {
        u32 id = R32(a, t + 0x8), g = b->m->dtobj0[dobj] + gi;
        if (g >= l->ntobj) break;
        for (DataAddr ta = R32(a, ma + 0x8); ta && P(a, ta, 0x18); ta = R32(a, ta)) {
            if (R32(a, ta + 0x4) != id) continue;
            s32 ai = compile_aobj(l, a, R32(a, ta + 0x8), b->loop);
            if (ai < 0) break;
            HAObj *o = &l->aobj[ai];
            u16 nimg = R16(a, ta + 0x14), ntlut = R16(a, ta + 0x16);
            DataAddr imgtbl = R32(a, ta + 0xC), tluttbl = R32(a, ta + 0x10);
            o->img0 = l->naddr;
            for (u32 k = 0; k < nimg && k < 256; k++) {
                l->addr = grow(l->addr, &l->capaddr, l->naddr + 1, sizeof *l->addr);
                l->addr[l->naddr++] = R32(a, imgtbl + 4 * k);
                o->nimg++;
            }
            o->tlut0 = l->naddr;
            for (u32 k = 0; k < ntlut && k < 256; k++) {
                l->addr = grow(l->addr, &l->capaddr, l->naddr + 1, sizeof *l->addr);
                l->addr[l->naddr++] = R32(a, tluttbl + 4 * k);
                o->ntlut++;
            }
            // The images this TObj can show, each with the TLUT it shows with, decoded now. The TIMG and TCLT tracks are evaluated at the
            // same frame (texanim_apply), so the pairs are the ones their values make together: sampled at every whole frame of the
            // animation. (Every image with every TLUT was 130 x 130 = 16900 decodes for IfAll's stock icons, seconds at a match's start,
            // for 130 that can show.) Without both tracks, or past the cap, every pair as before.
            DataAddr base_img = R32(a, t + 0x4C), base_tlut = R32(a, t + 0x50);
            DataAddr aod = R32(a, ta + 0x8), timg = 0, tclt = 0;
            for (DataAddr fo = aod ? R32(a, aod + 0x8) : 0; fo && P(a, fo, 0x14); fo = R32(a, fo)) {
                if (R8(a, fo + 0xC) == 1) timg = fo;    // HSD_A_T_TIMG
                if (R8(a, fo + 0xC) == 10) tclt = fo;   // HSD_A_T_TCLT
            }
            f32 tend = aod && P(a, aod, 0x10) ? be_f32(P(a, aod, 0x10) + 4) : 0.0F;
            if (timg && tclt && tend >= 0.0F && tend <= 8192.0F) {
                for (u32 fr = 0; fr <= (u32)tend; fr++) {
                    f32 vi, vt;
                    DataAddr img = base_img, tl = base_tlut;
                    if (melee_fobj_eval(a, timg, (f32)fr, &vi) && (s32)vi >= 0 && (u32)(s32)vi < o->nimg && l->addr[o->img0 + (u32)(s32)vi])
                        img = l->addr[o->img0 + (u32)(s32)vi];
                    if (melee_fobj_eval(a, tclt, (f32)fr, &vt) && (s32)vt >= 0 && (u32)(s32)vt < o->ntlut && l->addr[o->tlut0 + (u32)(s32)vt])
                        tl = l->addr[o->tlut0 + (u32)(s32)vt];
                    if (!img || tex_key_find(l, tex_key(img, tl)) >= 0) continue;
                    Tex tx;
                    memset(&tx, 0, sizeof tx);
                    tx.image = img, tx.tlut = tl;
                    Upload up = { b->m, b->rm };
                    TexImg im;
                    s32 idx = tex_upload(&up, &tx, &im);
                    if (idx >= 0) tex_key_add(l, tex_key(img, tl), idx, im);
                }
                l->taobj[b->set * l->ntobj + g] = ai;
                break;
            }
            for (u32 i = 0; i <= o->nimg; i++) {
                DataAddr img = i < o->nimg ? l->addr[o->img0 + i] : base_img;
                if (!img) continue;
                for (u32 k = 0; k <= o->ntlut; k++) {
                    DataAddr tl = k < o->ntlut ? l->addr[o->tlut0 + k] : base_tlut;
                    if (tex_key_find(l, tex_key(img, tl)) >= 0) continue;   // (decoded already: another DObj, another set)
                    Tex tx;
                    memset(&tx, 0, sizeof tx);
                    tx.image = img, tx.tlut = tl;
                    Upload up = { b->m, b->rm };
                    TexImg im;
                    s32 idx = tex_upload(&up, &tx, &im);
                    if (idx >= 0) tex_key_add(l, tex_key(img, tl), idx, im);
                }
            }
            l->taobj[b->set * l->ntobj + g] = ai;
            break;
        }
    }
}

// The joint tree and the AnimJoint / MatAnimJoint trees in step (ref: jobj.c:HSD_JObjAddAnimAll).
static void compile_walk(AnimBuild *b, DataAddr jd, DataAddr aj, DataAddr maj, int depth)
{
    HsdAnimLib *l = b->l;
    const DataArena *a = b->m->a;
    for (int guard = 0; jd && guard < 4096 && depth < 256 && b->j < l->njoints; guard++) {
        u32 me = b->j++;
        u32 flags = b->m->tree.flags[me];
        if (aj) l->jaobj[b->set * l->njoints + me] = compile_aobj(l, a, R32(a, aj + 0x8), b->loop);
        DataAddr ma = maj ? R32(a, maj + 0x8) : 0;
        if (!(flags & (JOBJ_PTCL | JOBJ_SPLINE))) {
            for (DataAddr d = R32(a, jd + 0x10); d && P(a, d, 16) && b->d < l->ndobj; d = R32(a, d + 0x4)) {
                u32 k = b->d++;
                if (ma) {
                    compile_matanim(b, k, ma);
                    ma = R32(a, ma);
                }
            }
        }
        DataAddr child = R32(a, jd + 0x8);
        if (child && !(flags & JOBJ_INSTANCE)) compile_walk(b, child, aj ? R32(a, aj) : 0, maj ? R32(a, maj) : 0, depth + 1);
        jd = R32(a, jd + 0xC);
        aj = aj ? R32(a, aj + 0x4) : 0;
        maj = maj ? R32(a, maj + 0x4) : 0;
    }
}

HsdAnimLib *hsd_anim_compile(HsdModel *m, RmModel *rm, DataAddr joint_root, const DataAddr *animjoint,
                             const DataAddr *matanimjoint, const u8 *loop, u32 nsets)
{
    const DataArena *a = m->a;
    if (!a) return NULL;
    HsdAnimLib *l = calloc(1, sizeof *l);
    l->nsets = nsets;
    l->njoints = m->tree.n;
    l->ndobj = m->ndobj;
    l->ntobj = m->ntobj;
    size_t ns = nsets ? nsets : 1;
    l->jaobj = malloc(sizeof *l->jaobj * ns * (l->njoints ? l->njoints : 1));
    l->maobj = malloc(sizeof *l->maobj * ns * (l->ndobj ? l->ndobj : 1));
    l->taobj = malloc(sizeof *l->taobj * ns * (l->ntobj ? l->ntobj : 1));
    memset(l->jaobj, 0xFF, sizeof *l->jaobj * ns * (l->njoints ? l->njoints : 1));
    memset(l->maobj, 0xFF, sizeof *l->maobj * ns * (l->ndobj ? l->ndobj : 1));
    memset(l->taobj, 0xFF, sizeof *l->taobj * ns * (l->ntobj ? l->ntobj : 1));
    for (u32 s = 0; s < nsets; s++) {
        AnimBuild b = { l, m, rm, s, (u8)(loop && loop[s]), 0, 0 };
        compile_walk(&b, joint_root, animjoint ? animjoint[s] : 0, matanimjoint ? matanimjoint[s] : 0, 0);
    }
    // Each DObj's material at rest, and the textures it shows at rest.
    l->mat = calloc(l->ndobj ? l->ndobj : 1, sizeof *l->mat);
    l->mat_ok = calloc(l->ndobj ? l->ndobj : 1, 1);
    for (u32 i = 0; i < l->ndobj; i++) {
        if (!load_mat(m, i, R32(a, m->dobj[i] + 0x8), 0, 0.0F, NULL, m->dtobj0[i], &l->mat[i])) continue;
        l->mat_ok[i] = 1;
        for (u32 k = 0; k < l->mat[i].ntex; k++) {
            const Tex *t = &l->mat[i].tex[k];
            if (t->map < 0 || !t->image) continue;
            if (tex_key_find(l, tex_key(t->image, t->tlut)) >= 0) continue;
            Upload up = { m, rm };
            TexImg im;
            s32 idx = tex_upload(&up, t, &im);
            if (idx >= 0) tex_key_add(l, tex_key(t->image, t->tlut), idx, im);
        }
    }
    l->subtree = malloc(sizeof *l->subtree * (l->njoints ? l->njoints : 1));
    for (u32 j = 0; j < l->njoints; j++) l->subtree[j] = 1;
    for (s32 j = (s32)l->njoints - 1; j >= 0; j--) {
        s16 p = m->tree.parent[j];
        if (p >= 0) l->subtree[p] = (u16)(l->subtree[p] + l->subtree[j]);
    }
    return l;
}

static bool track_at(const HTrack *t, f32 f, f32 *v);

void hsd_anim_describe(const HsdAnimLib *l, const HsdModel *m, FILE *o)
{
    if (!l) return;
    for (u32 s = 0; s < l->nsets; s++) {
        u32 nj = 0, nm = 0, nt = 0, types[3][64] = { { 0 } };
        f32 endj = 0;
        for (u32 j = 0; j < l->njoints; j++) {
            s32 ai = l->jaobj[s * l->njoints + j];
            if (ai < 0) continue;
            nj++;
            if (l->aobj[ai].end > endj) endj = l->aobj[ai].end;
            for (u32 k = 0; k < l->aobj[ai].n; k++) types[0][l->trk[l->aobj[ai].first + k].type & 63]++;
        }
        for (u32 d = 0; d < l->ndobj; d++) {
            s32 ai = l->maobj[s * l->ndobj + d];
            if (ai < 0) continue;
            nm++;
            for (u32 k = 0; k < l->aobj[ai].n; k++) types[1][l->trk[l->aobj[ai].first + k].type & 63]++;
        }
        for (u32 t = 0; t < l->ntobj; t++) {
            s32 ai = l->taobj[s * l->ntobj + t];
            if (ai < 0) continue;
            nt++;
            for (u32 k = 0; k < l->aobj[ai].n; k++) types[2][l->trk[l->aobj[ai].first + k].type & 63]++;
        }
        fprintf(o, "  set %u: joint aobjs %u (end <= %.0f), mat %u, tex %u;", s, nj, (double)endj, nm, nt);
        static const char *const kn[3] = { "J", "M", "T" };
        for (int k = 0; k < 3; k++)
            for (int t = 0; t < 64; t++)
                if (types[k][t]) fprintf(o, " %s%d:%u", kn[k], t, types[k][t]);
        fputc('\n', o);
    }
    (void)m;
}

void hsd_anim_free(HsdAnimLib *l)
{
    if (!l) return;
    for (u32 i = 0; i < l->ntrk; i++) free((void *)l->trk[i].tr.seg);
    free(l->jaobj);
    free(l->maobj);
    free(l->taobj);
    free(l->aobj);
    free(l->trk);
    free(l->addr);
    free(l->mat);
    free(l->mat_ok);
    free(l->subtree);
    free(l->tex);
    free(l->thash);
    free(l);
}

u32 hsd_anim_subtree(const HsdAnimLib *l, u32 joint) { return l && joint < l->njoints ? l->subtree[joint] : 0; }

// The first AObj of a joint's subtree in a set (mask 1 joints, 2 materials), -1 none: what
// grAnime_801C8318 finds for the "ended" and frame queries.
static s32 first_aobj(const HsdAnimLib *l, const HsdModel *m, u32 set, u32 joint, u32 mask)
{
    if (!l || set >= l->nsets || joint >= l->njoints) return -1;
    for (u32 j = joint; j < joint + l->subtree[joint]; j++) {
        if ((mask & 1) && l->jaobj[set * l->njoints + j] >= 0) return l->jaobj[set * l->njoints + j];
        if (mask & 2)
            for (u32 d = 0; d < l->ndobj; d++)
                if ((u32)m->djoint[d] == j && l->maobj[set * l->ndobj + d] >= 0) return l->maobj[set * l->ndobj + d];
    }
    return -1;
}

f32 hsd_anim_end(const HsdAnimLib *l, const HsdModel *m, u32 set, u32 joint, u32 mask)
{
    s32 ai = first_aobj(l, m, set, joint, mask);
    return ai < 0 ? -1.0F : l->aobj[ai].end;
}

bool hsd_anim_loops(const HsdAnimLib *l, const HsdModel *m, u32 set, u32 joint, u32 mask)
{
    s32 ai = first_aobj(l, m, set, joint, mask);
    return ai >= 0 && l->aobj[ai].loop;
}

f32 hsd_anim_frame(const HsdAnimSlot *s, f32 end, bool loop, f32 clock, bool *ended)
{
    // ref: aobj.c:HSD_AObjInterpretAnim: the frame after (clock - t0) steps of `rate` from `start`;
    // a loop wraps to its rewind frame (0) by fmodf, otherwise the frame holds at the end.
    f32 f = s->start + (clock - s->t0) * s->rate;
    bool lp = s->loop >= 0 ? s->loop != 0 : loop;
    if (ended) *ended = false;
    if (f < 0.0F) f = 0.0F;
    if (end <= 0.0F) {
        if (ended) *ended = true;
        return 0.0F;
    }
    if (f >= end) {
        if (lp) {
            f = fmodf(f, end);
        } else {
            f = end;
            if (ended) *ended = true;
        }
    }
    return f;
}

// A track's value at `f` (the segment found by bisection; long stage tracks have a key a frame).
static bool track_at(const HTrack *t, f32 f, f32 *v)
{
    if (f < t->t_first || !t->tr.nseg) return false;
    u32 lo = 0, hi = t->tr.nseg - 1u;
    while (lo < hi) {
        u32 mid = (lo + hi + 1u) / 2u;
        if (t->tr.seg[mid].t_from <= f) lo = mid;
        else hi = mid - 1u;
    }
    AnimTrack sub = t->tr;
    sub.seg = t->tr.seg + lo;
    sub.nseg = (u16)(t->tr.nseg - lo);
    *v = anim_track_eval(&sub, f);
    return true;
}

void hsd_joint_base_rest(const HsdModel *m, HsdJointBase *b, u32 first, u32 n)
{
    const HsdTree *t = &m->tree;
    for (u32 j = first; j < first + n && j < t->n; j++) {
        b->t[j] = t->t[j], b->r[j] = t->r[j], b->s[j] = t->s[j];
        b->hidden[j] = (t->flags[j] & JOBJ_HIDDEN) != 0;
    }
}

void hsd_anim_pose(const HsdModel *m, const HsdAnimLib *l, const HsdAnimSlot *slot, const HsdJointBase *base, f32 clock,
                   HsdPose *p)
{
    const HsdTree *t = &m->tree;
    u32 n = t->n;
    for (u32 j = 0; j < n; j++) {
        if (base) {
            p->t[j] = base->t[j], p->r[j] = base->r[j], p->s[j] = base->s[j];
            p->hidden[j] = base->hidden[j];
        } else {
            p->t[j] = t->t[j], p->r[j] = t->r[j], p->s[j] = t->s[j];
            p->hidden[j] = (t->flags[j] & JOBJ_HIDDEN) != 0;
        }
    }
    for (u32 j = 0; l && slot && j < n; j++) {
        const HsdAnimSlot *s = &slot[j];
        if (s->set < 0 || (u32)s->set >= l->nsets || !(s->mask & 1)) continue;
        s32 ai = l->jaobj[(u32)s->set * l->njoints + j];
        if (ai < 0) continue;
        const HAObj *o = &l->aobj[ai];
        f32 f = hsd_anim_frame(s, o->end, o->loop != 0, clock, NULL);
        for (u32 k = 0; k < o->n; k++) {
            const HTrack *tk = &l->trk[o->first + k];
            f32 v;
            if (!track_at(tk, f, &v)) continue;
            // ref: jobj.c:JObjUpdateFunc
            switch (tk->type) {
            case 1: p->r[j].x = v; break;
            case 2: p->r[j].y = v; break;
            case 3: p->r[j].z = v; break;
            case 5: p->t[j].x = v; break;
            case 6: p->t[j].y = v; break;
            case 7: p->t[j].z = v; break;
            case 8: case 9: case 10: {
                if (fabsf(v) < 1e-3F) v = 1e-3F;
                if (tk->type == 8) p->s[j].x = v;
                else if (tk->type == 9) p->s[j].y = v;
                else p->s[j].z = v;
                break;
            }
            case 11: p->hidden[j] = v <= 0.5F; break;                            // NODE: this joint
            case 12:                                                              // BRANCH: its subtree
                for (u32 q = j; q < j + l->subtree[j] && q < n; q++) p->hidden[q] = v <= 0.5F;
                break;
            default: break;   // PATH (spline joints) and the game-callback tracks
            }
        }
    }
}

void hsd_pose_world(const HsdModel *m, HsdPose *p, Vec3 root_t, f32 root_scale)
{
    const HsdTree *t = &m->tree;
    u32 n = t->n;
    // World matrices under the root wrapper (Ground_GetStageGObj: a parent joint scaled by the
    // stage scale), in one pass: the wrapper is pose 0.
    p->bp[0] = (BonePose){ 0 };
    p->bp[0].t = root_t;
    p->bp[0].s = (Vec3){ root_scale, root_scale, root_scale };
    p->par[0] = -1;
    for (u32 j = 0; j < n; j++) {
        BonePose *b = &p->bp[j + 1];
        memset(b, 0, sizeof *b);
        b->t = p->t[j];
        b->s = p->s[j];
        b->r[0] = p->r[j].x, b->r[1] = p->r[j].y, b->r[2] = p->r[j].z;
        b->flags = (t->flags[j] & JOBJ_CLASSICAL_SCALE) ? MELEE_BONE_CLASSICAL : 0;
        p->par[j + 1] = (s16)(t->parent[j] + 1);
    }
    mskel_world_tree(p->par, p->bp, n + 1, p->mw, p->scl, p->has);
    for (u32 j = 0; j < n; j++) memcpy(p->world[j].m, p->mw[j + 1].m, sizeof p->world[j].m);
}

bool hsd_pose_init(HsdPose *p, u32 n)
{
    memset(p, 0, sizeof *p);
    p->n = n;
    p->t = malloc(sizeof *p->t * (n + 1));
    p->r = malloc(sizeof *p->r * (n + 1));
    p->s = malloc(sizeof *p->s * (n + 1));
    p->hidden = malloc(n + 1);
    p->world = malloc(sizeof *p->world * (n + 1));
    p->bp = malloc(sizeof *p->bp * (n + 1));
    p->par = malloc(sizeof *p->par * (n + 1));
    p->mw = malloc(sizeof *p->mw * (n + 1));
    p->scl = malloc(sizeof *p->scl * (n + 1));
    p->has = malloc(sizeof *p->has * (n + 1));
    return p->t && p->r && p->s && p->hidden && p->world && p->bp && p->par && p->mw && p->scl && p->has;
}

void hsd_pose_free(HsdPose *p)
{
    free(p->t);
    free(p->r);
    free(p->s);
    free(p->hidden);
    free(p->world);
    free(p->bp);
    free(p->par);
    free(p->mw);
    free(p->scl);
    free(p->has);
    memset(p, 0, sizeof *p);
}

static s32 tex_lookup(void *u, const Tex *t, TexImg *im)
{
    const HsdAnimLib *l = u;
    s32 i = tex_key_find(l, tex_key(t->image, t->tlut));
    if (i < 0) return -1;
    *im = l->tex[i].im;
    return l->tex[i].idx;
}

static u8 unit_u8(f32 v) { return (u8)(s32)(255.0F * v); }   // ref: mobj.c/tobj.c: (u8)(255 * v), wrapping

bool hsd_anim_material(const HsdModel *m, const HsdAnimLib *l, u32 dobj, const HsdAnimSlot *slot, f32 clock,
                       const HsdTint *tint, RmDraw *tmpl)
{
    return hsd_anim_material_dif(m, l, dobj, slot, clock, tint, NULL, tmpl);
}

bool hsd_anim_material_dif(const HsdModel *m, const HsdAnimLib *l, u32 dobj, const HsdAnimSlot *slot, f32 clock,
                           const HsdTint *tint, const u8 *dif, RmDraw *tmpl)
{
    if (!l || dobj >= l->ndobj || !l->mat_ok[dobj]) return false;
    bool tinted = (tint && tint->on) || dif;
    s32 set = slot && (slot->mask & 2) && slot->set >= 0 && (u32)slot->set < l->nsets ? slot->set : -1;
    s32 mai = set >= 0 ? l->maobj[(u32)set * l->ndobj + dobj] : -1;
    bool any = mai >= 0;
    const Mat *base = &l->mat[dobj];
    for (u32 k = 0; set >= 0 && k < base->ntex && !any; k++) {
        u32 g = m->dtobj0[dobj] + base->tex[k].gi;
        any = g < l->ntobj && l->taobj[(u32)set * l->ntobj + g] >= 0;
    }
    if (!any && !tinted) return false;
    Mat mt = *base;
    if (mai >= 0) {
        // ref: mobj.c:MObjUpdateFunc
        const HAObj *o = &l->aobj[mai];
        f32 f = hsd_anim_frame(slot, o->end, o->loop != 0, clock, NULL);
        for (u32 k = 0; k < o->n; k++) {
            const HTrack *tk = &l->trk[o->first + k];
            f32 v;
            if (!track_at(tk, f, &v)) continue;
            switch (tk->type) {
            case 1: case 2: case 3: mt.amb[tk->type - 1] = unit_u8(v); break;
            case 4: case 5: case 6: mt.dif[tk->type - 4] = unit_u8(v); break;
            case 7: case 8: case 9: mt.spec[tk->type - 7] = unit_u8(v); break;
            case 10: mt.alpha = 1.0F - v; break;
            case 11: case 12: case 13:
                if (mt.has_pe) mt.ped[tk->type - 10] = unit_u8(v);   // PE_REF0, PE_REF1, PE_DSTALPHA
                break;
            default: break;
            }
        }
    }
    if (dif) memcpy(mt.dif, dif, 3);   // (after the animation: the game writes it after HSD_JObjAnimAll)
    for (u32 k = 0; set >= 0 && k < mt.ntex; k++) {
        Tex *x = &mt.tex[k];
        u32 g = m->dtobj0[dobj] + x->gi;
        s32 ai = g < l->ntobj ? l->taobj[(u32)set * l->ntobj + g] : -1;
        if (ai < 0) continue;
        // ref: tobj.c:TObjUpdateFunc
        const HAObj *o = &l->aobj[ai];
        f32 f = hsd_anim_frame(slot, o->end, o->loop != 0, clock, NULL);
        for (u32 q = 0; q < o->n; q++) {
            const HTrack *tk = &l->trk[o->first + q];
            f32 v;
            if (!track_at(tk, f, &v)) continue;
            s32 n = (s32)v;
            switch (tk->type) {
            case 1: if (n >= 0 && (u32)n < o->nimg && l->addr[o->img0 + (u32)n]) x->image = l->addr[o->img0 + (u32)n]; break;
            case 10: if (n >= 0 && (u32)n < o->ntlut && l->addr[o->tlut0 + (u32)n]) x->tlut = l->addr[o->tlut0 + (u32)n]; break;
            case 2: x->trans.x = v; break;
            case 3: x->trans.y = v; break;
            case 4: x->scale.x = v; break;
            case 5: x->scale.y = v; break;
            case 6: x->rot.x = v; break;
            case 7: x->rot.y = v; break;
            case 8: x->rot.z = v; break;
            case 9: case 24: x->blending = v; break;
            case 12: case 13: case 14: case 15: x->tevd[0x10 + tk->type - 12] = unit_u8(v); break;   // KONST
            case 16: case 17: case 18: case 19: x->tevd[0x14 + tk->type - 16] = unit_u8(v); break;   // TEV0
            case 20: case 21: case 22: case 23: x->tevd[0x18 + tk->type - 20] = unit_u8(v); break;   // TEV1
            default: break;
            }
        }
    }
    memset(tmpl, 0, sizeof *tmpl);
    for (int k = 0; k < RM_MAPS; k++) {
        tmpl->tex[k] = -1;
        tmpl->texmtx[k][0] = tmpl->texmtx[k][4] = 1.0F;
    }
    HsdStats st;
    memset(&st, 0, sizeof st);
    build_draw(&st, &mt, tmpl, tex_lookup, (void *)l);
    if (tint && tint->on && tmpl->nstages + 2 <= RM_STAGES) {
        // ref: grmaterial.c:fn_801C8EF8: one more TEV stage after the material's, lerping the colour
        // toward the overlay's by its alpha, and the alpha times the GObj's fade.
        u32 prev = tmpl->nstages - 1u;
        RmStage *c = &tmpl->stage[tmpl->nstages++];
        memset(c, 0, sizeof *c);
        c->map = -1;
        c->cin[0] = (u8)(RM_IN_STAGEC + prev), c->cin[1] = RM_IN_KC, c->cin[2] = RM_IN_KA, c->cin[3] = RM_IN_ZERO;
        c->ain[0] = RM_IN_ZERO, c->ain[1] = RM_IN_ZERO, c->ain[2] = RM_IN_ZERO, c->ain[3] = (u8)(RM_IN_STAGEA + prev);
        c->cclamp = c->aclamp = 1;
        memcpy(c->k, tint->rgba, 4);
        if (!tint->color) c->k[3] = 0;
        RmStage *al = &tmpl->stage[tmpl->nstages++];
        memset(al, 0, sizeof *al);
        al->map = -1;
        al->cin[0] = RM_IN_ZERO, al->cin[1] = RM_IN_ZERO, al->cin[2] = RM_IN_ZERO, al->cin[3] = (u8)(RM_IN_STAGEC + prev + 1u);
        al->ain[0] = RM_IN_ZERO, al->ain[1] = (u8)(RM_IN_STAGEA + prev + 1u), al->ain[2] = RM_IN_KA, al->ain[3] = RM_IN_ZERO;
        al->cclamp = al->aclamp = 1;
        f32 fa = tint->alpha < 0.0F ? 0.0F : tint->alpha > 1.0F ? 1.0F : tint->alpha;
        al->k[3] = (u8)(fa * 255.0F + 0.5F);
        if (fa < 1.0F && !(tmpl->flags & RM_BLEND)) {
            tmpl->flags |= RM_BLEND;
            tmpl->blend_src = tmpl->blend_dst = RM_BF_DEFAULT;
            tmpl->layer = 1;
        }
    }
    return true;
}

// --- menu images --------------------------------------------------------------------------------

bool hsd_joint_image(const DataArena *a, DataAddr joint_root, DataAddr matanim_root, u32 joint, s32 nth, f32 frame,
                     RmImage *out)
{
    memset(out, 0, sizeof *out);
    HsdModel m;
    if (!hsd_model_open(&m, a, joint_root, matanim_root)) return false;
    bool ok = false;
    s32 k = -1;
    for (u32 i = 0; i < m.ndobj && !ok; i++) {
        if ((u32)m.djoint[i] != joint) continue;
        k++;
        if (nth >= 0 && k != nth) continue;
        Mat mat;
        if (!load_mat(&m, i, R32(a, m.dobj[i] + 0x8), m.dmatanim[i], frame, NULL, m.dtobj0[i], &mat)) continue;
        for (u32 t = 0; t < mat.ntex && !ok; t++) ok = hsd_image_decode(a, mat.tex[t].image, mat.tex[t].tlut, out);
    }
    hsd_model_close(&m);
    return ok;
}

// HSD's billboards (displayfunc.c mkBillBoardMtx and friends) on a joint's world matrix: turned in
// eye space, then back to world.
void hsd_billboard(const f32 view[3][4], const f32 inv_view[3][4], u32 mode, RmMtx34 *m)
{
    f32 e[3][4];   // view * m
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 4; c++)
            e[r][c] = view[r][0] * m->m[0][c] + view[r][1] * m->m[1][c] + view[r][2] * m->m[2][c] +
                      (c == 3 ? view[r][3] : 0.0F);
    f32 sx = sqrtf(e[0][0] * e[0][0] + e[1][0] * e[1][0] + e[2][0] * e[2][0]);
    f32 sy = sqrtf(e[0][1] * e[0][1] + e[1][1] * e[1][1] + e[2][1] * e[2][1]);
    f32 sz = sqrtf(e[0][2] * e[0][2] + e[1][2] * e[1][2] + e[2][2] * e[2][2]);
    Vec3 ax, ay, az;
    if (mode == 0x800) {   // RBILLBOARD: screen-aligned, keeps only its Z rotation (approximated by the eye's)
        f32 ang = atan2f(e[1][0], e[0][0]);
        ax = (Vec3){ cosf(ang), sinf(ang), 0 }, ay = (Vec3){ -sinf(ang), cosf(ang), 0 }, az = (Vec3){ 0, 0, 1 };
    } else if (mode == 0x400) {   // VBILLBOARD: keeps its y axis, faces the eye about it
        ay = (Vec3){ e[0][1] / (sy ? sy : 1), e[1][1] / (sy ? sy : 1), e[2][1] / (sy ? sy : 1) };
        ax = (Vec3){ ay.y * 1 - ay.z * 0, ay.z * 0 - ay.x * 1, 0 };   // ay x (0,0,1)
        f32 l = sqrtf(ax.x * ax.x + ax.y * ax.y + ax.z * ax.z);
        if (l > 0) ax.x /= l, ax.y /= l, ax.z /= l;
        az = (Vec3){ ax.y * ay.z - ax.z * ay.y, ax.z * ay.x - ax.x * ay.z, ax.x * ay.y - ax.y * ay.x };
    } else {   // BILLBOARD: its y axis's screen direction kept, facing the eye
        Vec3 y = { e[0][1], e[1][1], e[2][1] };
        ax = (Vec3){ y.y * 1 - y.z * 0, y.z * 0 - y.x * 1, y.x * 0 - y.y * 0 };   // y x (0,0,1)
        f32 l = sqrtf(ax.x * ax.x + ax.y * ax.y + ax.z * ax.z);
        if (l > 0) ax.x /= l, ax.y /= l, ax.z /= l;
        else ax = (Vec3){ 1, 0, 0 };
        az = (Vec3){ 0, 0, 1 };
        ay = (Vec3){ az.y * ax.z - az.z * ax.y, az.z * ax.x - az.x * ax.z, az.x * ax.y - az.y * ax.x };
    }
    f32 b[3][4] = { { ax.x * sx, ay.x * sy, az.x * sz, e[0][3] }, { ax.y * sx, ay.y * sy, az.y * sz, e[1][3] },
                    { ax.z * sx, ay.z * sy, az.z * sz, e[2][3] } };
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 4; c++)
            m->m[r][c] = inv_view[r][0] * b[0][c] + inv_view[r][1] * b[1][c] + inv_view[r][2] * b[2][c] +
                         (c == 3 ? inv_view[r][3] : 0.0F);
}

