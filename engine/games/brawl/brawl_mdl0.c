// brawl_mdl0.c — see brawl_mdl0.h. Render-side: libm allowed, never read by the sim.
#include "brawl_mdl0.h"
#include "sm_envonce.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gxtex.h"
#include "sm_be.h"
#include "sm_hit.h"

// --- bounds and dictionaries ---------------------------------------------------------------------

static bool in(const BrawlBres *b, const u8 *p, u32 n)
{
    return p && p >= b->p && p <= b->p + b->size && n <= (u32)(b->p + b->size - p);
}

// Entry i (1-based) of the ResDic at `dict`: its name and data (NULL if out of bounds).
static bool dict_entry(const BrawlBres *b, const u8 *dict, u32 i, const char **name, const u8 **data)
{
    if (!in(b, dict, 8) || i > be_u32(dict + 4) || !in(b, dict + 8 + 16 * i, 16)) return false;
    const u8 *e = dict + 8 + 16 * i;
    s32 ns = be_s32(e + 8), ds = be_s32(e + 12);
    *name = (ns && in(b, dict + ns, 1)) ? (const char *)dict + ns : "";
    *data = (ds && in(b, dict + ds, 4)) ? dict + ds : NULL;
    return true;
}

static u32 dict_count(const BrawlBres *b, const u8 *dict) { return in(b, dict, 8) ? be_u32(dict + 4) : 0; }

static const u8 *rel(const BrawlBres *b, const u8 *base, s32 off, u32 n)
{
    if (!off) return NULL;
    const u8 *p = base + off;
    return in(b, p, n) ? p : NULL;
}

static const char *str_at(const BrawlBres *b, const u8 *base, s32 off)
{
    const u8 *p = rel(b, base, off, 1);
    return p ? (const char *)p : "";
}

// --- animation values (ref: ogws g3d_resanm.h/.cpp) --------------------------------------------------

f32 brawl_anm_frame(f32 frame, u32 frames, bool loop)
{
    f32 n = (f32)frames;
    if (frames == 0) return 0.0F;
    if (loop) {
        f32 t = fmodf(frame, n);
        return t < 0.0F ? t + n : t;
    }
    return frame < 0.0F ? 0.0F : frame > n ? n : frame;
}

// GetResKeyFrameAnmResult: Hermite between the key frames around `frame`, the end values held.
f32 brawl_anm_value(const BrawlBres *f, const u8 *field, bool constant, f32 frame)
{
    if (!in(f, field, 4)) return 0.0F;
    if (constant) return be_f32(field);
    const u8 *k = rel(f, field, be_s32(field), 8);
    u32 n = k ? be_u16(k) : 0;
    if (!n || !in(f, k + 8, 12 * n)) return 0.0F;
    const u8 *key = k + 8;
    if (frame <= be_f32(key)) return be_f32(key + 4);
    if (frame >= be_f32(key + 12 * (n - 1))) return be_f32(key + 12 * (n - 1) + 4);
    u32 i = 0;
    while (i + 1 < n && be_f32(key + 12 * (i + 1)) <= frame) i++;
    const u8 *l = key + 12 * i, *r = l + 12;
    f32 v0 = be_f32(l + 4), t0 = be_f32(l + 8), v1 = be_f32(r + 4), t1 = be_f32(r + 8);
    f32 p = frame - be_f32(l), d = be_f32(r) - be_f32(l);
    if (d <= 0.0F || p <= 0.0F) return v0;
    f32 sN = p / d, s1 = sN - 1.0F;   // HermiteInterpolation
    return v0 + sN * (sN * ((2.0F * sN - 3.0F) * (v0 - v1))) + p * s1 * (s1 * t0 + sN * t1);
}

// GetResColorAnmResult: one RGBA a frame, lerped between whole frames.
u32 brawl_anm_color(const BrawlBres *f, const u8 *field, bool constant, f32 frame)
{
    if (!in(f, field, 4)) return 0;
    if (constant) return be_u32(field);
    if (frame < 0.0F) frame = 0.0F;
    u32 i = (u32)frame;
    f32 fr = frame - (f32)i;
    const u8 *c = rel(f, field, be_s32(field), 4 * (i + 2));
    if (!c) c = rel(f, field, be_s32(field), 4 * (i + 1)), fr = 0.0F;
    if (!c) return 0;
    u32 a = be_u32(c + 4 * i);
    if (fr <= 0.0F) return a;
    u32 b = be_u32(c + 4 * (i + 1)), o = 0;
    for (int k = 0; k < 4; k++) {
        s32 x = (s32)((a >> (24 - 8 * k)) & 255), y = (s32)((b >> (24 - 8 * k)) & 255);
        o |= (u32)(x + (s32)((f32)(y - x) * fr)) << (24 - 8 * k);
    }
    return o;
}

// --- textures ------------------------------------------------------------------------------------

void brawl_texlib_add(BrawlTexLib *l, const BrawlBres *b)
{
    if (l->n < BRAWL_TEXLIB_MAX) l->b[l->n++] = *b;
}

bool brawl_tex0_decode(const u8 *t, u32 size, const u8 *p, u32 psize, RmImage *out)
{
    u32 got;
    return brawl_tex0_decode_chain(t, size, p, psize, 1, out, &got);
}

bool brawl_tex0_decode_chain(const u8 *t, u32 size, const u8 *p, u32 psize, u32 max_levels, RmImage *out, u32 *levels)
{
    memset(out, 0, sizeof *out);
    *levels = 0;
    // ref: BrawlCrate BrawlLib/SSBB/Types/TEX0.cs (TEX0v1/v3): 0x10 data offset, 0x18 has palette,
    // 0x1C u16 width, height, 0x20 format, 0x24 levels; PLT0: 0x10 data offset, 0x18 format,
    // 0x1C u16 entries (claim brawl.model.tex0)
    if (size < 0x40 || memcmp(t, "TEX0", 4)) return false;
    u32 off = be_u32(t + 0x10), w = be_u16(t + 0x1C), h = be_u16(t + 0x1E), fmt = be_u32(t + 0x20);
    if (!w || !h || off >= size) return false;
    const u8 *tl = NULL;
    u32 tfmt = 0, tn = 0;
    if (gxtex_indexed(fmt) && p && psize >= 0x40 && !memcmp(p, "PLT0", 4)) {
        u32 po = be_u32(p + 0x10);
        tfmt = be_u32(p + 0x18);
        tn = be_u16(p + 0x1C);
        if (po < psize && (size_t)po + 2u * tn <= psize) tl = p + po;
        else tn = 0;
    }
    // the levels: TEX0's count (0x24), level 0 and its mips one after another (claim brawl.model.tex0-mips)
    u32 nl = be_u32(t + 0x24);
    if (!nl || nl > rm_max_levels(w, h)) nl = nl ? rm_max_levels(w, h) : 1;
    if (nl > max_levels) nl = max_levels ? max_levels : 1;
    u8 *rgba = gxtex_decode_chain(t + off, size - off, fmt, w, h, tl, tfmt, tn, nl, levels);
    if (!rgba) return false;
    out->w = (u16)w;
    out->h = (u16)h;
    out->rgba = rgba;
    return true;
}

// $SM_NO_MIPS: level 0 alone, as before the chains were read (comparisons)
static bool no_mips(void)
{
    static int v = -1;
    if (v < 0) v = SM_ENV_ONCE("SM_NO_MIPS") ? 1 : 0;
    return v != 0;
}

static const u8 *lib_find(const BrawlTexLib *l, const char *folder, const char *name, u32 *size)
{
    for (u32 i = 0; i < l->n; i++) {
        const u8 *f = brawl_bres_find(&l->b[i], folder, name, size);
        if (f) return f;
    }
    return NULL;
}

bool brawl_texlib_image(const BrawlTexLib *l, const char *tex, const char *plt, RmImage *out)
{
    u32 ts = 0, ps = 0;
    const u8 *t = lib_find(l, "Textures(NW4R)", tex, &ts);
    if (!t) {
        memset(out, 0, sizeof *out);
        return false;
    }
    const u8 *p = lib_find(l, "Palettes(NW4R)", plt && plt[0] ? plt : tex, &ps);
    return brawl_tex0_decode(t, ts, p, ps, out);
}

// --- matrices ------------------------------------------------------------------------------------

static void mtx_identity(RmMtx34 *m)
{
    memset(m, 0, sizeof *m);
    m->m[0][0] = m->m[1][1] = m->m[2][2] = 1.0F;
}

static void read_mtx(const u8 *p, RmMtx34 *m)
{
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 4; c++) m->m[r][c] = be_f32(p + 4 * (r * 4 + c));
}

// --- open ----------------------------------------------------------------------------------------

// Section dictionary offsets (ref: ogws g3d_resmdl.h ResMdlData; v10+ insert the fur arrays).
enum { SEC_CODE, SEC_NODE, SEC_POS, SEC_NRM, SEC_CLR, SEC_UV, SEC_MAT, SEC_TEV, SEC_SHP, SEC_COUNT };
static const u8 *section(const BrawlMdl *md, int s)
{
    static const u8 k9[SEC_COUNT] = { 0x10, 0x14, 0x18, 0x1C, 0x20, 0x24, 0x28, 0x2C, 0x30 };
    static const u8 k10[SEC_COUNT] = { 0x10, 0x14, 0x18, 0x1C, 0x20, 0x24, 0x30, 0x34, 0x38 };
    u32 o = md->version >= 10 ? k10[s] : k9[s];
    return rel(&md->file, md->m, be_s32(md->m + o), 8);
}

static const u8 *code(const BrawlMdl *md, const char *name)
{
    const u8 *d = section(md, SEC_CODE);
    u32 n = dict_count(&md->file, d);
    for (u32 i = 1; i <= n; i++) {
        const char *nm;
        const u8 *p;
        if (dict_entry(&md->file, d, i, &nm, &p) && p && !strcmp(nm, name)) return p;
    }
    return NULL;
}

// The i-th resource (by its id field at +idoff, else dictionary order) of a section.
static const u8 *by_id(const BrawlMdl *md, int sec, u32 id, u32 idoff)
{
    const u8 *d = section(md, sec);
    u32 n = dict_count(&md->file, d);
    const u8 *nth = NULL;
    for (u32 i = 1; i <= n; i++) {
        const char *nm;
        const u8 *p;
        if (!dict_entry(&md->file, d, i, &nm, &p) || !p || !in(&md->file, p, idoff + 4)) continue;
        if (be_u32(p + idoff) == id) return p;
        if (i == id + 1) nth = p;
    }
    return nth;
}

bool brawl_mdl_open(BrawlMdl *md, const BrawlBres *file, const u8 *m, u32 size, char *err, size_t errlen)
{
    memset(md, 0, sizeof *md);
    md->file = *file;
    md->m = m;
    md->msize = size;
    if (!in(file, m, 0x50) || memcmp(m, "MDL0", 4)) {
        snprintf(err, errlen, "not an MDL0");
        return false;
    }
    md->version = be_u32(m + 8);
    if (md->version < 8 || md->version > 11) {
        snprintf(err, errlen, "MDL0 version %u", md->version);
        return false;
    }
    u32 name_off = md->version == 10 ? 0x44 : md->version == 11 ? 0x48 : 0x3C;
    snprintf(md->name, sizeof md->name, "%s", str_at(file, m, be_s32(m + name_off)));
    // Nodes, by node id.
    const u8 *nd = section(md, SEC_NODE);
    u32 nn = dict_count(file, nd), maxid = 0;
    for (u32 i = 1; i <= nn; i++) {
        const char *nm;
        const u8 *p;
        if (dict_entry(file, nd, i, &nm, &p) && p && in(file, p, 0xD0) && be_u32(p + 0xC) + 1 > maxid)
            maxid = be_u32(p + 0xC) + 1;
    }
    if (!maxid || maxid > 4096) {
        snprintf(err, errlen, "no nodes");
        return false;
    }
    md->nbones = maxid;
    md->bone = calloc(maxid, sizeof *md->bone);
    const u8 **addr = calloc(maxid, sizeof *addr);
    for (u32 i = 0; i < maxid; i++) {
        md->bone[i].parent = -1;
        md->bone[i].bbref = -1;
        md->bone[i].mtx = -1;
        mtx_identity(&md->bone[i].bind);
        mtx_identity(&md->bone[i].inv);
    }
    for (u32 i = 1; i <= nn; i++) {
        const char *nm;
        const u8 *p;
        if (!dict_entry(file, nd, i, &nm, &p) || !p || !in(file, p, 0xD0)) continue;
        u32 id = be_u32(p + 0xC);
        BrawlMdlBone *b = &md->bone[id];
        addr[id] = p;
        snprintf(b->name, sizeof b->name, "%s", nm);
        b->mtx = (s32)be_u32(p + 0x10);
        b->flags = be_u32(p + 0x14);
        b->bbmode = be_u32(p + 0x18);
        b->bbref = (b->flags & 0x400) ? (s32)be_u32(p + 0x1C) : -1;
        b->s = (Vec3){ be_f32(p + 0x20), be_f32(p + 0x24), be_f32(p + 0x28) };
        b->r_deg = (Vec3){ be_f32(p + 0x2C), be_f32(p + 0x30), be_f32(p + 0x34) };
        b->t = (Vec3){ be_f32(p + 0x38), be_f32(p + 0x3C), be_f32(p + 0x40) };
        read_mtx(p + 0x70, &b->bind);
        read_mtx(p + 0xA0, &b->inv);
    }
    for (u32 i = 0; i < maxid; i++) {
        if (!addr[i]) continue;
        s32 po = be_s32(addr[i] + 0x5C);
        if (!po) continue;
        for (u32 j = 0; j < maxid; j++)
            if (addr[j] == addr[i] + po) {
                md->bone[i].parent = (s32)j;
                break;
            }
    }
    free(addr);
    // Matrix ids: the node table in the model info (ref: ogws ResMdlInfoData, toMtxIDToNodeID).
    const u8 *info = m + (md->version == 10 ? 0x48 : md->version == 11 ? 0x4C : 0x40);
    const u8 *tab = in(file, info, 0x28) ? rel(file, info, be_s32(info + 0x24), 4) : NULL;
    u32 nm = tab ? be_u32(tab) : 0;
    if (nm > 8192 || (tab && !in(file, tab, 4 + 4 * nm))) nm = 0;
    for (u32 i = 0; i < md->nbones; i++)
        if (md->bone[i].mtx >= 0 && (u32)md->bone[i].mtx + 1 > nm) nm = (u32)md->bone[i].mtx + 1;
    md->nmtx = nm;
    md->mtx_node = malloc(sizeof *md->mtx_node * (nm ? nm : 1));
    md->mtx_slot = malloc(sizeof *md->mtx_slot * (nm ? nm : 1));
    for (u32 i = 0; i < nm; i++) {
        md->mtx_node[i] = tab && i < be_u32(tab) ? be_s32(tab + 4 + 4 * i) : -1;
        md->mtx_slot[i] = -1;
    }
    for (u32 i = 0; i < md->nbones; i++)
        if (md->bone[i].mtx >= 0 && md->mtx_node[md->bone[i].mtx] < 0) md->mtx_node[md->bone[i].mtx] = (s32)i;
    rm_skin_init(&md->skin, md->nbones);
    for (u32 i = 0; i < md->nbones; i++) md->skin.inv_bind[i] = md->bone[i].inv;
    // Node matrices first: a rigid slot per node (not every one is used; unused slots cost nothing).
    for (u32 i = 0; i < nm; i++) {
        s32 n = md->mtx_node[i];
        if (n < 0 || (u32)n >= md->nbones) continue;
        RmInfl one = { (u16)n, 0, 0, 1.0F };
        md->mtx_slot[i] = rm_skin_slot(&md->skin, &one, 1);
    }
    // Blends (ref: ogws g3d_calcworld.cpp:CalcSkinning; opcodes g3d_rescommon.h ResByteCodeData).
    const u8 *mix = code(md, "NodeMix");
    for (const u8 *p = mix; p && in(file, p, 1);) {
        u8 op = p[0];
        if (op == 1) break;
        if (op == 0) { p++; continue; }
        if (op == 3 && in(file, p, 4)) {
            u32 target = be_u16(p + 1), n = p[3];
            if (!in(file, p + 4, 6 * n)) break;
            RmInfl infl[64];
            u32 k = 0;
            for (u32 j = 0; j < n; j++) {
                u32 id = be_u16(p + 4 + 6 * j);
                f32 w = be_f32(p + 4 + 6 * j + 2);
                s32 node = id < nm ? md->mtx_node[id] : -1;
                if (node < 0 || (u32)node >= md->nbones || k >= 64) continue;
                infl[k++] = (RmInfl){ (u16)node, 1, 0, w };
            }
            if (k > md->st.max_infl) md->st.max_infl = k;
            if (k && target < nm) md->mtx_slot[target] = rm_skin_slot(&md->skin, infl, k);
            p += 4 + 6 * n;
            continue;
        }
        if (op == 5 || op == 2 || op == 6) { p += 5; continue; }   // EVPMTX, CALC, MTXDUP
        break;
    }
    // Draw lists.
    for (int x = 0; x < 2; x++) {
        const u8 *p = code(md, x ? "DrawXlu" : "DrawOpa");
        while (p && in(file, p, 8) && p[0] == 4) {
            md->draw = realloc(md->draw, sizeof *md->draw * (md->ndraws + 1));
            BrawlMdlDraw *d = &md->draw[md->ndraws++];
            memset(d, 0, sizeof *d);
            d->mat = be_u16(p + 1);
            d->shp = be_u16(p + 3);
            d->vis = be_u16(p + 5);
            d->prio = p[7];
            d->xlu = (u8)x;
            d->part = -1;
            p += 8;
        }
    }
    md->bmin = (Vec3){ 1e30F, 1e30F, 1e30F };
    md->bmax = (Vec3){ -1e30F, -1e30F, -1e30F };
    return true;
}

void brawl_mdl_close(BrawlMdl *md)
{
    free(md->bone);
    free(md->mtx_node);
    free(md->mtx_slot);
    free(md->draw);
    free(md->texname);
    rm_skin_free(&md->skin);
    memset(md, 0, sizeof *md);
}

s32 brawl_mdl_find_bone(const BrawlMdl *md, const char *name)
{
    for (u32 i = 0; i < md->nbones; i++)
        if (!strcmp(md->bone[i].name, name)) return (s32)i;
    return -1;
}

void brawl_mdl_palette(const BrawlMdl *md, const RmMtx34 *world, Mat43 *pal) { rm_skin_palette(&md->skin, world, pal); }

// Billboard nodes (ref: ogws g3d_calcview.cpp Calc_BILLBOARD_*): applied to the node's own matrix after the whole skeleton is placed (children
// keep the parent's unturned one). The node faces the camera, its y axis the model's up projected on the view (modes 1..4), or turns
// about its own y axis toward the view (5, 6). `view` world -> eye, `cam` its inverse (3 x 4, translation in column 3). Effect models (brawl_vfx.c) and articles (the
// fireballs' flame discs: claim brawl.art.billboard).
// 3x4 affine matrices (rows, translation in column 3): o = a b, and the inverse.
static void mt34_mul(f32 o[3][4], const f32 a[3][4], const f32 b[3][4])
{
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 4; c++) o[r][c] = a[r][0] * b[0][c] + a[r][1] * b[1][c] + a[r][2] * b[2][c] + (c == 3 ? a[r][3] : 0.0F);
}

static bool mt34_inv(f32 o[3][4], const f32 m[3][4])
{
    f32 c00 = m[1][1] * m[2][2] - m[1][2] * m[2][1], c01 = m[1][2] * m[2][0] - m[1][0] * m[2][2], c02 = m[1][0] * m[2][1] - m[1][1] * m[2][0];
    f32 det = m[0][0] * c00 + m[0][1] * c01 + m[0][2] * c02;
    if (det > -1e-12F && det < 1e-12F) return false;
    f32 k = 1.0F / det;
    o[0][0] = c00 * k, o[0][1] = (m[0][2] * m[2][1] - m[0][1] * m[2][2]) * k, o[0][2] = (m[0][1] * m[1][2] - m[0][2] * m[1][1]) * k;
    o[1][0] = c01 * k, o[1][1] = (m[0][0] * m[2][2] - m[0][2] * m[2][0]) * k, o[1][2] = (m[0][2] * m[1][0] - m[0][0] * m[1][2]) * k;
    o[2][0] = c02 * k, o[2][1] = (m[0][1] * m[2][0] - m[0][0] * m[2][1]) * k, o[2][2] = (m[0][0] * m[1][1] - m[0][1] * m[1][0]) * k;
    for (int r = 0; r < 3; r++) o[r][3] = -(o[r][0] * m[0][3] + o[r][1] * m[1][3] + o[r][2] * m[2][3]);
    return true;
}

void brawl_mdl_billboard(const BrawlMdl *md, RmMtx34 *world, u32 nb, const f32 view[3][4], const f32 cam[3][4])
{
    bool any = false;
    for (u32 i = 0; i < nb && i < md->nbones && !any; i++) any = md->bone[i].bbmode >= 1 && md->bone[i].bbmode <= 6;
    if (!any) return;
    static RmMtx34 bbw[512];   // (render thread)
    if (nb > 512) nb = 512;
    memcpy(bbw, world, sizeof(RmMtx34) * nb);
    for (u32 i = 0; i < nb && i < md->nbones; i++) {
        u32 bb = md->bone[i].bbmode;
        if (!bb || bb > 6) continue;
        f32 vm[3][4];
        for (int r = 0; r < 3; r++)
            for (int c = 0; c < 4; c++) {
                f32 v = view[r][0] * bbw[i].m[0][c] + view[r][1] * bbw[i].m[1][c] + view[r][2] * bbw[i].m[2][c];
                if (c == 3) v += view[r][3];
                vm[r][c] = v;
            }
        f32 sx = sqrtf(vm[0][0] * vm[0][0] + vm[1][0] * vm[1][0] + vm[2][0] * vm[2][0]);
        f32 sy = sqrtf(vm[0][1] * vm[0][1] + vm[1][1] * vm[1][1] + vm[2][1] * vm[2][1]);
        f32 sz = sqrtf(vm[0][2] * vm[0][2] + vm[1][2] * vm[1][2] + vm[2][2] * vm[2][2]);
        f32 ux = vm[0][1], uy = vm[1][1], uz = 0.0F;
        f32 xx, xy, xz, yx, yy, yz, zx = 0.0F, zy = 0.0F, zz = 1.0F;
        if (bb == 5 || bb == 6) {
            // the y axis kept (normalised), the node turned about it toward the view: x = y x the eye's direction (5: the view's z, 6: from the
            // node to the eye), z = x x y. Pikachu's Thunder bolt (a 20-wide quad on a mode 6 node) turned edge-on by the article's facing
            // without it. ref: ogws g3d_calcview.cpp Calc_BILLBOARD_Y / Calc_BILLBOARD_PERSP_Y; claim brawl.art.billboard
            yx = vm[0][1], yy = vm[1][1], yz = vm[2][1];
            f32 yl = sqrtf(yx * yx + yy * yy + yz * yz);
            if (yl > 1e-6F) yx /= yl, yy /= yl, yz /= yl;
            else yx = 0.0F, yy = 1.0F, yz = 0.0F;
            f32 ex = 0.0F, ey = 0.0F, ez = 1.0F;
            if (bb == 6) {
                f32 l = sqrtf(vm[0][3] * vm[0][3] + vm[1][3] * vm[1][3] + vm[2][3] * vm[2][3]);
                if (l > 1e-6F) ex = -vm[0][3] / l, ey = -vm[1][3] / l, ez = -vm[2][3] / l;
            }
            xx = yy * ez - yz * ey, xy = yz * ex - yx * ez, xz = yx * ey - yy * ex;
            f32 xl = sqrtf(xx * xx + xy * xy + xz * xz);
            if (xl > 1e-6F) xx /= xl, xy /= xl, xz /= xl;
            else xx = 1.0F, xy = 0.0F, xz = 0.0F;
            zx = xy * yz - xz * yy, zy = xz * yx - xx * yz, zz = xx * yy - xy * yx;
        } else if (bb == 2 || bb == 4) {   // perspective: the z axis looks at the eye
            f32 l = sqrtf(vm[0][3] * vm[0][3] + vm[1][3] * vm[1][3] + vm[2][3] * vm[2][3]);
            if (l > 1e-6F) zx = -vm[0][3] / l, zy = -vm[1][3] / l, zz = -vm[2][3] / l;
            uz = vm[2][1];
            xx = uy * zz - uz * zy, xy = uz * zx - ux * zz, xz = ux * zy - uy * zx;
            f32 xl = sqrtf(xx * xx + xy * xy + xz * xz);
            if (xl > 1e-6F) xx /= xl, xy /= xl, xz /= xl;
            yx = zy * xz - zz * xy, yy = zz * xx - zx * xz, yz = zx * xy - zy * xx;
        } else {
            f32 l = sqrtf(ux * ux + uy * uy);
            if (l > 1e-6F) ux /= l, uy /= l;
            else ux = 0.0F, uy = 1.0F;
            yx = ux, yy = uy, yz = 0.0F;
            xx = uy, xy = -ux, xz = 0.0F;
        }
        // the new view rotation (columns x, y, z) times the scales, back to the world by the camera's rotation
        f32 nv[3][3] = { { xx * sx, yx * sy, zx * sz }, { xy * sx, yy * sy, zy * sz }, { xz * sx, yz * sy, zz * sz } };
        for (int r = 0; r < 3; r++)
            for (int c = 0; c < 3; c++) world[i].m[r][c] = cam[r][0] * nv[0][c] + cam[r][1] * nv[1][c] + cam[r][2] * nv[2][c];
    }
    // A node under a billboard (FLAG_BILLBOARD_PARENT) takes its billboard's turn: its matrix is the billboard's new one times the billboard's old one
    // inverted times its own (the billboard's turn carried down, the turn of what lies above the billboard dropped). Without it the spinning child of
    // Wolf's Reflector Start (ef_wolf model 0: bone 1 billboard, bone 2 its child) kept the turn of the node above. ref: ogws g3d_calcview.cpp
    // CalcView (pBbMtxArray, bbref_nodeid); claim brawl.model.billboard-parent
    for (u32 i = 0; i < nb && i < md->nbones; i++) {
        s32 ref = md->bone[i].bbref;
        if (md->bone[i].bbmode || ref < 0 || (u32)ref >= nb || !md->bone[ref].bbmode) continue;
        f32 inv[3][4], t[3][4];
        if (!mt34_inv(inv, bbw[ref].m)) continue;
        mt34_mul(t, inv, bbw[i].m);
        mt34_mul(world[i].m, world[ref].m, t);
    }
}

void brawl_mdl_rest_world(const BrawlMdl *md, RmMtx34 *world)
{
    for (u32 i = 0; i < md->nbones; i++) world[i] = md->bone[i].bind;
}

const char *brawl_mdl_material_name(const BrawlMdl *md, u32 mat)
{
    const u8 *p = by_id(md, SEC_MAT, mat, 0xC);
    return p ? str_at(&md->file, p, be_s32(p + 8)) : "";
}

// --- materials -----------------------------------------------------------------------------------

// GX register state from display lists (BP 0x61 with the 0xFE mask, CP 0x08, XF 0x10).
typedef struct GxRegs {
    u32 bp[256];
    u8 bp_set[256];
    u32 xf[0x60];      // XF 0x1000..0x105F
    u8 xf_set[0x60];
    u32 cp[256];
    u8 cp_set[256];
} GxRegs;

static void gx_run(GxRegs *g, const u8 *dl, u32 n)
{
    u32 mask = 0xFFFFFF;
    for (u32 pc = 0; pc < n;) {
        u8 op = dl[pc];
        if (op == 0x61 && pc + 5 <= n) {
            u32 reg = dl[pc + 1], v = ((u32)dl[pc + 2] << 16) | ((u32)dl[pc + 3] << 8) | dl[pc + 4];
            if (reg == 0xFE) {
                mask = v;
            } else {
                g->bp[reg] = (g->bp[reg] & ~mask) | (v & mask);
                g->bp_set[reg] = 1;
                mask = 0xFFFFFF;
            }
            pc += 5;
        } else if (op == 0x08 && pc + 6 <= n) {
            u8 reg = dl[pc + 1];
            g->cp[reg] = be_u32(dl + pc + 2);
            g->cp_set[reg] = 1;
            pc += 6;
        } else if (op == 0x10 && pc + 5 <= n) {
            u32 cnt = be_u16(dl + pc + 1) + 1u, addr = be_u16(dl + pc + 3);
            if (pc + 5 + 4 * cnt > n) break;
            for (u32 k = 0; k < cnt; k++) {
                u32 a = addr + k;
                if (a >= 0x1000 && a < 0x1060) {
                    g->xf[a - 0x1000] = be_u32(dl + pc + 5 + 4 * k);
                    g->xf_set[a - 0x1000] = 1;
                }
            }
            pc += 5 + 4 * cnt;
        } else {
            pc++;   // NOP padding (0x00) and anything else
        }
    }
}

// TEV colour register i (0 PREV, 1..3 C0..C2) or konst register i (BP 0xE0 + 2i, bit 23 = konst).
static void tev_reg(const GxRegs *g, int i, bool konst, u8 *o)
{
    // The TEV colour DL writes each register as ra then bg; a konst write sets bit 23 in both.
    // With both types sharing addresses, we keep the last of each type seen by scanning the DL
    // separately (tev_regs below); this reads the stored value.
    (void)konst;
    u32 ra = g->bp[0xE0 + 2 * i], bg = g->bp[0xE1 + 2 * i];
    s32 r = (s32)(ra & 0x7FF), a = (s32)((ra >> 12) & 0x7FF), b = (s32)(bg & 0x7FF), gg = (s32)((bg >> 12) & 0x7FF);
    // s11 values; konst are u8
    if (r & 0x400) r -= 0x800;
    if (a & 0x400) a -= 0x800;
    if (b & 0x400) b -= 0x800;
    if (gg & 0x400) gg -= 0x800;
    s32 v[4] = { r, gg, b, a };
    for (int k = 0; k < 4; k++) o[k] = (u8)(v[k] < 0 ? 0 : v[k] > 255 ? 255 : v[k]);
}

// Scan the material's TEV colour DL: colour registers and konst registers are distinguished by bit
// 23 of the ra/bg writes (ref: ogws ResTevColorDL; GX BP TEV_REGISTERL/H).
static void tev_colors(const u8 *dl, u32 n, u8 col[4][4], u8 kon[4][4], u8 have_col[4])
{
    GxRegs gc, gk;
    memset(&gc, 0, sizeof gc);
    memset(&gk, 0, sizeof gk);
    for (u32 pc = 0; pc + 5 <= n;) {
        if (dl[pc] != 0x61) { pc++; continue; }
        u32 reg = dl[pc + 1], v = ((u32)dl[pc + 2] << 16) | ((u32)dl[pc + 3] << 8) | dl[pc + 4];
        if (reg >= 0xE0 && reg <= 0xE7) {
            GxRegs *g = (v & 0x800000) ? &gk : &gc;
            g->bp[reg] = v;
            if (!(v & 0x800000)) have_col[(reg - 0xE0) / 2] = 1;
        }
        pc += 5;
    }
    for (int i = 0; i < 4; i++) {
        tev_reg(&gc, i, false, col[i]);
        tev_reg(&gk, i, true, kon[i]);
    }
}

// GX blend factors (GX_BL_*): 0 ZERO, 1 ONE, 2 SRCCLR (dst: DSTCLR for src), 3 INVSRCCLR, 4 SRCALPHA,
// 5 INVSRCALPHA, 6 DSTALPHA, 7 INVDSTALPHA.
static const u8 kBlendSrc[8] = { RM_BF_ZERO, RM_BF_ONE, RM_BF_DST_COLOR, RM_BF_INV_DST_COLOR, RM_BF_SRC_ALPHA,
                                 RM_BF_INV_SRC_ALPHA, RM_BF_DST_ALPHA, RM_BF_INV_DST_ALPHA };
static const u8 kBlendDst[8] = { RM_BF_ZERO, RM_BF_ONE, RM_BF_SRC_COLOR, RM_BF_INV_SRC_COLOR, RM_BF_SRC_ALPHA,
                                 RM_BF_INV_SRC_ALPHA, RM_BF_DST_ALPHA, RM_BF_INV_DST_ALPHA };

typedef struct StageBuild {
    RmDraw *d;
    s8 last[2][4];           // RmStage that last wrote the colour [0] / alpha [1] of PREV, C0, C1, C2 (-1: initial value)
    s8 cst[4];               // the constant stage of each register's initial value
    u8 init[4][4];           // initial register values
    s8 ras0;                 // stage folding the material colour into RAS0 (-1: none needed)
    s8 ras1;                 // the same for channel 1 (the specular: its material colour times the highlight)
    bool overflow;
} StageBuild;

static s32 push_stage(StageBuild *b)
{
    if (b->d->nstages >= RM_STAGES) {
        b->overflow = true;
        return -1;
    }
    RmStage *s = &b->d->stage[b->d->nstages];
    memset(s, 0, sizeof *s);
    s->map = -1;
    s->cclamp = s->aclamp = 1;
    for (int k = 0; k < 4; k++) s->cin[k] = s->ain[k] = RM_IN_ZERO;
    return b->d->nstages++;
}

// The stage holding register r's colour (alpha false) or alpha (alpha true): the last stage that wrote it, else a
// constant stage giving its initial value. A TEV stage may send its colour and its alpha to different registers
// (GX_SetTevColorOp / GX_SetTevAlphaOp each name their own), so the two are tracked apart (claim brawl.model.tev-split-dest).
static s32 reg_stage(StageBuild *b, int r, bool alpha)
{
    if (b->last[alpha][r] >= 0) return b->last[alpha][r];
    if (b->cst[r] >= 0) return b->cst[r];
    s32 s = push_stage(b);
    if (s < 0) return -1;
    RmStage *st = &b->d->stage[s];
    memcpy(st->k, b->init[r], 4);
    st->cin[3] = RM_IN_KC;
    st->ain[3] = RM_IN_KA;
    b->cst[r] = (s8)s;
    return s;
}

// Konst colour/alpha for a selection (GX_TEV_KCSEL_* / KASEL_*).
static f32 ksel_value(u32 sel, const u8 kon[4][4], int chan)
{
    if (sel < 8) return (f32)(8 - sel) / 8.0F;
    if (sel >= 12 && sel <= 15) return (f32)kon[sel - 12][chan] / 255.0F;   // rgb (chan 0..2)
    if (sel >= 16 && sel <= 31) {
        u32 k = (sel - 16) & 3, c = (sel - 16) >> 2;   // r g b a
        return (f32)kon[k][c] / 255.0F;
    }
    return 0.0F;
}

// The BRRES the model's animations live in (a stage model's own; a fighter's motion file).
static const BrawlBres *anm_bres(const BrawlMdl *md) { return md->anm_file.p ? &md->anm_file : &md->file; }
// The file animation `p` lives in: one of anm_more when it is inside one, else anm_bres
static const BrawlBres *anm_bres_for(const BrawlMdl *md, const u8 *p)
{
    for (int k = 0; k < 2; k++)
        if (md->anm_more[k].p && in(&md->anm_more[k], p, 4)) return &md->anm_more[k];
    return anm_bres(md);
}

// CLR0 material colours at a frame (ref: ogws g3d_resanmclr.h/.cpp ResAnmClr::GetAnmResult,
// g3d_anmclr.cpp: result = (material & mask) | animated): 0x10 material dictionary, 0x1C u16
// frames, 0x20 policy; each material: s32 name, u32 flags (2 bits per target: exists, constant),
// then per existing target {u32 mask, u32 constant colour or offset to one RGBA per frame}.
// Targets: 0 CLR0, 1 CLR1, 2 AMB0, 3 AMB1, 4..6 TEV0..2 (C0..C2), 7..10 TEVK0..3.
static u32 clr0_apply_one(const BrawlMdl *md, const u8 *c, f32 frame, const char *mat, u8 col[4][4], u8 kon[4][4], u8 matc[4])
{
    const BrawlBres *f = anm_bres_for(md, c);
    if (!c || !in(f, c, 0x24) || memcmp(c, "CLR0", 4)) return 0;
    const u8 *dict = rel(f, c, be_s32(c + 0x10), 8);
    u32 n = dict_count(f, dict), frames = be_u16(c + 0x1C), loop = be_u32(c + 0x20);
    s32 fr = (s32)floorf(frame);
    if (frames) {
        if (loop) fr = ((fr % (s32)frames) + (s32)frames) % (s32)frames;
        else fr = fr < 0 ? 0 : fr >= (s32)frames ? (s32)frames - 1 : fr;
    }
    for (u32 i = 1; i <= n; i++) {
        const char *nm;
        const u8 *p;
        if (SM_ENV_ONCE("SM_CLR0_DBG") && dict_entry(f, dict, i, &nm, &p) && p && in(f, p, 8)) fprintf(stderr, "clr0: entry %s flags %08x (asked %s)\n", nm, be_u32(p + 4), mat);
        if (!dict_entry(f, dict, i, &nm, &p) || !p || strcmp(nm, mat) || !in(f, p, 8)) continue;
        u32 flags = be_u32(p + 4), done = 0;
        const u8 *a = p + 8;
        for (int t = 0; t < 11; t++, flags >>= 2) {
            if (!(flags & 1)) continue;
            if (!in(f, a, 8)) break;
            u32 mask = be_u32(a), v;
            if (flags & 2) {
                v = be_u32(a + 4);
            } else {
                const u8 *fp = rel(f, a + 4, be_s32(a + 4), 4 * (u32)(fr + 1));
                v = fp ? be_u32(fp + 4 * (u32)fr) : 0;
            }
            a += 8;
            u8 *dst = t == 0 ? matc : t >= 4 && t <= 6 ? col[t - 3] : t >= 7 ? kon[t - 7] : NULL;
            if (!dst) continue;
            u32 o = (u32)dst[0] << 24 | (u32)dst[1] << 16 | (u32)dst[2] << 8 | dst[3];
            if (SM_ENV_ONCE("SM_CLR0_DBG") && !strcmp(mat, "genzan")) fprintf(stderr, "clr0: genzan target %d mask %08x v %08x old %08x frame %d\n", t, mask, v, o, fr);
            o = (o & mask) | (v & ~mask);
            dst[0] = (u8)(o >> 24), dst[1] = (u8)(o >> 16), dst[2] = (u8)(o >> 8), dst[3] = (u8)o;
            done++;
        }
        return done;
    }
    return 0;
}

// The CLR0 at clr_frame, then the second (clr0b) at its frame over it
static u32 clr0_apply(const BrawlMdl *md, const char *mat, u8 col[4][4], u8 kon[4][4], u8 matc[4])
{
    u32 n = md->clr0 ? clr0_apply_one(md, md->clr0, md->clr_frame, mat, col, kon, matc) : 0;
    return n + (md->clr0b ? clr0_apply_one(md, md->clr0b, md->clrb_frame, mat, col, kon, matc) : 0);
}

// A material's entry in an animation's material dictionary (CLR0/SRT0/PAT0 at 0x10), NULL if none.
static const u8 *anim_mat(const BrawlMdl *md, const u8 *anm, const char *mat)
{
    const BrawlBres *f = anm_bres_for(md, anm);
    if (!anm || !mat || !in(f, anm, 0x2C)) return NULL;
    const u8 *dict = rel(f, anm, be_s32(anm + 0x10), 8);
    u32 n = dict_count(f, dict);
    for (u32 i = 1; i <= n; i++) {
        const char *nm;
        const u8 *p;
        if (dict_entry(f, dict, i, &nm, &p) && p && !strcmp(nm, mat)) return p;
    }
    return NULL;
}

// SRT0 (revision 4; ref: ogws g3d_resanmtexsrt.h/.cpp: 0x1C u16 frames, 0x20 matrix mode, 0x24 policy;
// each material: s32 name, u32 flags (one bit per texture matrix: animated; ResAnmTexSrtMatData
// NUM_OF_FLAGS 1), u32 indirect flags, then an offset (from the material entry) per animated matrix to
// {u32 flags, ResAnmData...}). The
// texture matrix `tc`'s SRT at the frame into srt[5] (Su, Sv, R degrees, Tu, Tv); false if not animated.
static bool srt0_at(const BrawlMdl *md, const char *mat, int tc, f32 frame, f32 *srt)
{
    const u8 *a = md->srt0;
    const BrawlBres *f = anm_bres_for(md, a);
    if (!a || !in(f, a, 0x28) || memcmp(a, "SRT0", 4)) return false;
    const u8 *m = anim_mat(md, a, mat);
    if (!m || !in(f, m, 0xC)) return false;
    u32 flags = be_u32(m + 4), k = 0;
    for (int i = 0; i < tc; i++)
        if ((flags >> i) & 1) k++;
    if (!((flags >> tc) & 1)) return false;
    const u8 *op = m + 0xC + 4 * k;
    const u8 *t = in(f, op, 4) ? rel(f, m, be_s32(op), 4) : NULL;
    if (!t) return false;
    f32 fr = brawl_anm_frame(frame, be_u16(a + 0x1C), be_u32(a + 0x24) != 0);
    u32 tf = be_u32(t);
    const u8 *v = t + 4;
    srt[0] = srt[1] = 1.0F, srt[2] = srt[3] = srt[4] = 0.0F;
    if (!(tf & 2)) {   // scale
        srt[0] = brawl_anm_value(f, v, (tf & 0x20) != 0, fr), v += 4;
        if (tf & 0x10) srt[1] = srt[0];
        else srt[1] = brawl_anm_value(f, v, (tf & 0x40) != 0, fr), v += 4;
    }
    if (!(tf & 4)) srt[2] = brawl_anm_value(f, v, (tf & 0x80) != 0, fr), v += 4;   // rotation
    if (!(tf & 8)) {   // translation
        srt[3] = brawl_anm_value(f, v, (tf & 0x100) != 0, fr), v += 4;
        srt[4] = brawl_anm_value(f, v, (tf & 0x200) != 0, fr);
    }
    return true;
}

// PAT0 (revision 3; ref: ogws g3d_resanmtexpat.h/.cpp: 0x14 texture name array, 0x18 palette names,
// 0x2C u16 frames, u16 materials, u16 textures, u16 palettes, 0x34 policy; each material: s32 name,
// u32 flags (4 bits per texture map: exists, constant, texture, palette), then per animated map a
// constant (u16 texture, u16 palette) or an offset to {u16 n, f32 inv range, {f32 frame, u16 tex, u16
// plt}[n]} stepped). Map `mapid`'s texture (and palette) names at the frame; false if not animated.
static const char *pat0_name(const BrawlBres *f, const u8 *a, s32 arr_off, u32 idx, u32 count)
{
    const u8 *arr = rel(f, a, arr_off, 4 * (idx + 1));
    if (!arr || idx >= count) return NULL;
    return str_at(f, arr, be_s32(arr + 4 * idx));
}

static bool pat0_at(const BrawlMdl *md, const char *mat, int mapid, f32 frame, const char **tex, const char **plt)
{
    const BrawlBres *f = anm_bres(md);
    const u8 *a = md->pat0;
    if (!a || !in(f, a, 0x38) || memcmp(a, "PAT0", 4)) return false;
    const u8 *m = anim_mat(md, a, mat);
    if (!m || !in(f, m, 8)) return false;
    u32 flags = be_u32(m + 4), k = 0;
    for (int i = 0; i < mapid; i++)
        if ((flags >> (4 * i)) & 1) k++;
    u32 fl = (flags >> (4 * mapid)) & 15;
    if (!(fl & 1)) return false;
    const u8 *ad = m + 8 + 4 * k;
    if (!in(f, ad, 4)) return false;
    u32 ti, pi;
    if (fl & 2) {
        ti = be_u16(ad), pi = be_u16(ad + 2);
    } else {
        const u8 *kd = rel(f, m, be_s32(ad), 8);
        u32 n = kd ? be_u16(kd) : 0;
        if (!n || !in(f, kd + 8, 8 * n)) return false;
        f32 fr = brawl_anm_frame(frame, be_u16(a + 0x2C), be_u32(a + 0x34) != 0);
        u32 i = 0;
        while (i + 1 < n && be_f32(kd + 8 + 8 * (i + 1)) <= fr) i++;
        ti = be_u16(kd + 8 + 8 * i + 4), pi = be_u16(kd + 8 + 8 * i + 6);
    }
    *tex = (fl & 4) ? pat0_name(f, a, be_s32(a + 0x14), ti, be_u16(a + 0x30)) : NULL;
    *plt = (fl & 8) ? pat0_name(f, a, be_s32(a + 0x18), pi, be_u16(a + 0x32)) : NULL;
    return *tex != NULL;
}

bool brawl_mdl_pat0_texture(const BrawlMdl *md, const char *mat, int mapid, f32 frame, const char **tex, const char **plt)
{
    *tex = *plt = NULL;
    return pat0_at(md, mat, mapid, frame, tex, plt);
}

typedef struct MatInfo {
    const char *name;
    u8 ntexgen, nchan, ntev, nind;
    u32 cull;
    u32 xlu;
    u32 pe_blend, pe_z;   // BP 0x41 / 0x40 as the material's display list sets them (0 unset): the blend mode word, the z mode
    s8 lset, fog;
    s8 uvset[RM_MAPS];   // the shape's UV set (GX TEX0..7) each vertex UV slot (RmVertex uv0..uv3) carries, -1 none
    s8 ind_slot;         // the map slot of the indirect texture that moves the screen copy's coordinates (BrawlMdlDraw.ind_map - 1), -1 none
    f32 ind_m[6];        // its matrix in texels (BrawlMdlDraw.ind_m)
    s32 shadow_tex;      // the RmModel texture the stage's shadow texture replaces (BrawlMdlDraw.shadow_tex1 - 1), -1 none
} MatInfo;

// A material's user data entry `key` (ResMat::GetResUserData, a ResDic of entries {u32 size, s32 offset to the values, ...}): its
// first value (an s32) in *val. False when the material has no such entry. ref: stShadow::registGroundInfo @80933688 ("shadow",
// "shadow_collision_check").
static bool mat_user_int(const BrawlBres *f, const u8 *m, bool v10, const char *key, s32 *val)
{
    const s32 off = be_s32(m + (v10 ? 0x38 : 0x34));
    const u8 *ud = off ? rel(f, m, off, 8) : NULL;
    if (!ud) return false;
    const u8 *dic = rel(f, ud, 4, 8);
    if (!dic) return false;
    const u32 n = be_u32(dic + 4);
    for (u32 i = 1; i <= n && i < 256; i++) {
        const u8 *e = rel(f, dic, (s32)(8 + 16 * i), 16);
        if (!e) return false;
        const s32 so = be_s32(e + 8), dofs = be_s32(e + 12);
        if (!so || !dofs) continue;
        const char *nm = str_at(f, dic, so);
        if (!nm || strcmp(nm, key)) continue;
        const u8 *d = rel(f, dic, dofs, 8);
        const u8 *v = d ? rel(f, d, be_s32(d + 4), 4) : NULL;
        if (!v) return false;
        *val = be_s32(v);
        return true;
    }
    return false;
}

// The texture map slot (RmDraw map) for a (texmap, texcoord) pair; -1 when full.
typedef struct MapSlots { s8 texmap[RM_MAPS], texcoord[RM_MAPS]; u8 n; } MapSlots;

static s32 map_slot(MapSlots *ms, int texmap, int texcoord)
{
    for (int i = 0; i < ms->n; i++)
        if (ms->texmap[i] == texmap && ms->texcoord[i] == texcoord) return i;
    if (ms->n >= RM_MAPS) return -1;
    ms->texmap[ms->n] = (s8)texmap;
    ms->texcoord[ms->n] = (s8)texcoord;
    return ms->n++;
}

static u8 gx_wrap(u32 w) { return w == 0 ? RM_WRAP_CLAMP : w == 2 ? RM_WRAP_MIRROR : RM_WRAP_REPEAT; }

// Texture coordinate matrix of SRT set i (Maya mode; ref: ogws g3d_maya.cpp:MakeTexSrtMtx_SRT).
static void srt_matrix_v(const f32 *v, f32 *o)
{
    f32 su = v[0], sv = v[1], r = v[2] * 3.14159265F / 180.0F, tu = v[3], tv = v[4];
    f32 sn = sinf(r), cs = cosf(r);
    f32 sp = 0.5F * sn - 0.5F, cp = -0.5F * cs;
    o[0] = su * cs, o[1] = su * sn, o[2] = su * (cp - sp - tu);
    o[3] = -sv * sn, o[4] = sv * cs, o[5] = sv * (cp + sp + tv) + 1.0F;
}

static void srt_matrix(const u8 *srt, f32 *o)
{
    const f32 v[5] = { be_f32(srt), be_f32(srt + 4), be_f32(srt + 8), be_f32(srt + 12), be_f32(srt + 16) };
    srt_matrix_v(v, o);
}

// A texture by name through the library (the first file that has it); the key is the resources
// found, so same-named textures of different files (a stage's villagers) stay apart.
static s32 texture(BrawlMdl *md, RmModel *rm, const BrawlTexLib *tex, const char *tn, const char *pn)
{
    u32 ts = 0, ps = 0;
    const u8 *t = tex ? lib_find(tex, "Textures(NW4R)", tn, &ts) : NULL;
    const u8 *p = t ? lib_find(tex, "Palettes(NW4R)", pn && pn[0] ? pn : tn, &ps) : NULL;
    RmImage im;
    if (!t) {
        md->st.tex_missing++;
        return -1;
    }
    u32 key = rm_hash(0, &t, sizeof t);
    key = rm_hash(key, &p, sizeof p);
    s32 have = rm_find_texture(rm, key);
    if (have >= 0 || md->tex_frozen) return have;
    u32 nl = 1;
    if (!brawl_tex0_decode_chain(t, ts, p, ps, no_mips() ? 1 : 16, &im, &nl)) {
        md->st.tex_missing++;
        return -1;
    }
    md->st.textures++;
    s32 idx = rm_add_texture_levels(rm, key, im.w, im.h, nl, im.rgba);
    if (idx >= 0) {   // its name, for the texture labels
        if ((u32)idx >= md->ntexname) {
            u32 n = (u32)idx + 16;
            md->texname = realloc(md->texname, sizeof *md->texname * n);
            memset(md->texname + md->ntexname, 0, sizeof *md->texname * (n - md->ntexname));
            md->ntexname = n;
        }
        snprintf(md->texname[idx], sizeof md->texname[idx], "%s", tn);
    }
    return idx;
}

// Build a draw template from material `mat`, its animations (CLR0/SRT0/PAT0) at `frame`.
static bool build_material(BrawlMdl *md, RmModel *rm, const BrawlTexLib *tex, u32 mat, f32 frame, RmDraw *d, MatInfo *mi)
{
    const BrawlBres *f = &md->file;
    memset(d, 0, sizeof *d);
    for (int k = 0; k < RM_MAPS; k++) {
        d->tex[k] = -1;
        d->texmtx[k][0] = d->texmtx[k][4] = 1.0F;
    }
    d->flags = RM_STAGED | RM_ZTEST | RM_ZWRITE;
    memset(mi, 0, sizeof *mi);
    mi->shadow_tex = -1;
    const u8 *m = by_id(md, SEC_MAT, mat, 0xC);
    if (!m || !in(f, m, 0x418)) return false;
    mi->name = str_at(f, m, be_s32(m + 8));
    u32 mflag = be_u32(m + 0x10);
    mi->xlu = mflag >> 31;
    mi->ntexgen = m[0x14], mi->nchan = m[0x15], mi->ntev = m[0x16], mi->nind = m[0x17];
    mi->cull = be_u32(m + 0x18);
    mi->lset = (s8)m[0x1D], mi->fog = (s8)m[0x1E];   // ResMatMiscData light_set_idx, fog_idx
    bool v10 = md->version >= 10;
    s32 tev_off = be_s32(m + 0x28);
    u32 ntexref = be_u32(m + 0x2C);
    s32 texref_off = be_s32(m + 0x30);
    s32 dl_off = be_s32(m + (v10 ? 0x3C : 0x38));
    u32 base = v10 ? 0x1A8 : 0x1A4;   // ResTexSrtData (ogws ResMatData: 0x1A4 in v9)
    const u8 *srt = m + base, *chan = m + base + 0x248;
    // GX cull modes: 0 none, 1 front, 2 back, 3 all
    if (mi->cull == 1) d->flags |= RM_CULL_FRONT;
    else if (mi->cull == 2) d->flags |= RM_CULL_BACK;
    else if (mi->cull == 3) d->flags |= RM_CULL_FRONT | RM_CULL_BACK;
    // Display lists: pixel (0x20), TEV colours (0x80), indirect (0x40), texgen (0xA0).
    const u8 *dl = rel(f, m, dl_off, 0x180);
    GxRegs *g = calloc(1, sizeof *g);
    u8 col[4][4], kon[4][4], have_col[4] = { 0 };
    memset(col, 0, sizeof col);
    memset(kon, 0, sizeof kon);
    if (dl) {
        gx_run(g, dl, 0x20);
        tev_colors(dl + 0x20, 0x80, col, kon, have_col);
        gx_run(g, dl + 0xA0, 0x40);   // (the indirect matrices and scales: BP 0x06..0x0E, 0x25, 0x26)
        gx_run(g, dl + 0xE0, 0xA0);
    }
    const u8 *tv = rel(f, m, tev_off, 0x200);
    u8 ref_map[8];
    memset(ref_map, 0xFF, sizeof ref_map);
    if (tv) {
        // ref: ogws g3d_restev.h ResTevData: 0x0C nStages, 0x10 texCoordToTexMapID[8], DL at 0x20
        for (int k = 0; k < 8; k++) ref_map[k] = tv[0x10 + k];
        gx_run(g, tv + 0x20, 0x200 - 0x20);
        if (!mi->ntev) mi->ntev = tv[0xC];
    }
    // Pixel engine: alpha compare (BP 0xF3), z mode (0x40), blend (0x41).
    if (g->bp_set[0x40]) {
        u32 z = g->bp[0x40];
        mi->pe_z = z | 0x100000u;
        if (!(z & 1)) d->flags &= ~(u32)RM_ZTEST;
        if (!(z & 0x10)) d->flags &= ~(u32)RM_ZWRITE;
    }
    if (g->bp_set[0x41]) {
        u32 b = g->bp[0x41];
        mi->pe_blend = b | 0x1000000u;
        if (b & 1) {
            d->flags |= RM_BLEND;
            d->blend_src = kBlendSrc[(b >> 8) & 7];
            d->blend_dst = kBlendDst[(b >> 5) & 7];
            // ref: GX BP 0x41 bit 11 = GX_BM_SUBTRACT: dst - src, the factors unused (Dolphin: reverse subtract with one / one); the "genzan" materials of 14 effect models
            // (the shield bubble's dark disc, Firefox / Firebird, the Psi Magnets, ...). claim brawl.fx.model-subtract
            if (b & 0x800) d->flags |= RM_BLEND_SUB;
            if ((b & 0x800) && SM_ENV_ONCE("SM_MDL_NOSUB")) d->flags &= ~(u32)RM_BLEND_SUB, d->blend_src = RM_BF_ZERO, d->blend_dst = RM_BF_ONE;   // dev: hide subtract draws
        } else if (b & 2) {
            md->st.pe_approx++;                  // logic op
        }
    }
    if (g->bp_set[0xF3]) {
        u32 a = g->bp[0xF3];
        // comp0 ref0 op comp1 ref1 (GX_NEVER 0, LESS 1, EQUAL 2, LEQUAL 3, GREATER 4, NEQUAL 5, GEQUAL 6,
        // ALWAYS 7; op 0 AND, 1 OR). The forms "alpha > / >= ref" (with the other side always
        // passing under AND, or always failing under OR) become the alpha test; Maya's usual
        // GEQUAL ref AND LEQUAL 255 is one of them.
        u32 r[2] = { a & 0xFF, (a >> 8) & 0xFF }, c[2] = { (a >> 16) & 7, (a >> 19) & 7 }, op = (a >> 22) & 3;
        bool pass[2], fail[2];
        for (int k = 0; k < 2; k++) {
            pass[k] = c[k] == 7 || (c[k] == 6 && r[k] == 0) || (c[k] == 3 && r[k] == 255);
            fail[k] = c[k] == 0 || (c[k] == 1 && r[k] == 0) || (c[k] == 4 && r[k] == 255);
        }
        int test = -1;
        if (op == 0) test = pass[1] ? 0 : pass[0] ? 1 : -2;
        else if (op == 1) test = fail[1] ? 0 : fail[0] ? 1 : pass[0] || pass[1] ? -1 : -2;
        if (test >= 0 && pass[test]) test = -1;
        if (test >= 0 && (c[test] == 4 || c[test] == 6)) {
            d->flags |= RM_ALPHA_TEST;
            d->alpha_ref = c[test] == 4 ? ((f32)r[test] + 0.5F) / 255.0F : (f32)r[test] / 255.0F;
        } else if (test != -1) {
            md->st.pe_approx++;
        }
    }
    if ((d->flags & RM_BLEND) || mi->xlu) d->layer = 1;
    // GX writes depth by the z mode's update bit whatever the blend: Delfino's floating platform (blending, z update) keeps the sea
    // drawn after it off its rim and over its legs under the surface (claim brawl.model.xlu-zwrite)
    if (d->flags & RM_BLEND) d->flags |= RM_ZWRITE_BLEND;
    // Colour channel 0 (ref: ogws ResChanData; GX XF COLOR0CNTRL bits: 0 material source vertex,
    // 1 lighting, 6 ambient source vertex).
    u8 matc[4] = { 255, 255, 255, 255 }, ambc[4] = { 0, 0, 0, 255 };
    u32 ctrlc = 0, ctrla = 0;
    if (in(f, chan, 0x28)) {
        memcpy(matc, chan + 4, 4);
        memcpy(ambc, chan + 8, 4);
        ctrlc = be_u32(chan + 0xC);
        ctrla = be_u32(chan + 0x10);
    }
    f32 clr_keep = md->clr_frame;
    md->clr_frame = frame;
    clr0_apply(md, mi->name, col, kon, matc);
    md->clr_frame = clr_keep;
    if (md->tint_on && md->tint_mat && !strcmp(mi->name, md->tint_mat)) memcpy(col[1], md->tint[0], 4), memcpy(col[2], md->tint[1], 4);
    if (md->tint2_on && md->tint2_mat && !strcmp(mi->name, md->tint2_mat)) memcpy(col[1], md->tint2[0], 4), memcpy(col[2], md->tint2[1], 4);
    bool lit = (ctrlc & 2) != 0, vtx = (ctrlc & 1) != 0;
    if (!mi->nchan) lit = vtx = false;
    // An unlit channel whose colour is the register's but whose alpha is the vertex's (XF COLOR0CNTRL MATSRC register, ALPHA0CNTRL MATSRC vertex: ctrlc
    // 0x700, ctrla 0x701): the rasteriser still carries the vertex alpha. Read as white it was 1 everywhere: the Aura Sphere's 'ind' glow ring (vertex
    // alpha 255 at radius 3.5, 0 at the centre and the rim) drew as a hard disc. The vertex channel is taken and the colour folded back to the register
    // below (vtx_alpha_only). ref: GX XF 0x100E / 0x1010; claim brawl.model.alpha-chan-source
    const bool vtx_alpha_only = mi->nchan && !lit && !vtx && (ctrla & 1) && !(ctrla & 2);
    if (vtx_alpha_only) vtx = true;
    // GX: a lit channel is its material colour (the vertex colour with MATSRC vertex) times the clamped
    // ambient plus lights
    d->chan = lit ? (vtx ? RM_CHAN_LIT_VTX : RM_CHAN_LIT) : vtx ? RM_CHAN_VTX : RM_CHAN_WHITE;
    // Channel 0's ambient is the light set's ambient light times the material's (ref: ogws
    // g3d_state.cpp:LoadResMatChan): the view's ambient is the light set's.
    memcpy(d->amb, ambc, 4);
    if (mi->nchan >= 2 && in(f, chan + 0x14, 0x14) && (be_u32(chan + 0x14 + 0xC) & 2)) d->shininess = 16.0F;
    // Channel 1's material colour (register source) multiplies its highlight: Dedede's shrine adds 0x282828 x the specular to its texture, ours
    // added the full highlight and the whole platform drew white. ref: GX XF COLOR1CNTRL; claim brawl.model.spec-material
    u8 matc1[4] = { 255, 255, 255, 255 };
    bool fold1 = false;
    if (mi->nchan >= 2 && in(f, chan + 0x14, 0x14) && !(be_u32(chan + 0x14 + 0xC) & 1)) {
        memcpy(matc1, chan + 0x18, 4);
        fold1 = matc1[0] != 255 || matc1[1] != 255 || matc1[2] != 255;
    }
    // Texture references: map id -> texture, wrap, filter.
    s32 map_tex[8];
    u8 map_wrap[8][2], map_point[8], map_mip[8];
    s8 map_bias[8];
    for (int k = 0; k < 8; k++) map_tex[k] = -1, map_wrap[k][0] = map_wrap[k][1] = RM_WRAP_REPEAT, map_point[k] = 0, map_mip[k] = 0, map_bias[k] = 0;
    const u8 *tr = rel(f, m, texref_off, 0x34);
    for (u32 i = 0; tr && i < ntexref && i < 8; i++) {
        const u8 *e = tr + 0x34 * i;
        if (!in(f, e, 0x34)) break;
        // name offsets are relative to the entry (ogws ResTexPlttInfoData)
        const char *tn = str_at(f, e, be_s32(e));
        const char *pn = be_s32(e + 4) ? str_at(f, e, be_s32(e + 4)) : "";
        u32 mapid = be_u32(e + 0x10);
        if (mapid >= 8) continue;
        map_tex[mapid] = texture(md, rm, tex, tn, pn);
        if (SM_ENV_ONCE("SM_MAPDBG")) fprintf(stderr, "mat %s mapid %u tex %s plt %s wrap %u %u\n", mi->name, mapid, tn, pn, be_u32(e + 0x18), be_u32(e + 0x1C));
        map_wrap[mapid][0] = gx_wrap(be_u32(e + 0x18));
        map_wrap[mapid][1] = gx_wrap(be_u32(e + 0x1C));
        map_point[mapid] = be_u32(e + 0x24) == 0;   // mag filter GX_NEAR
        // min filter (GX_NEAR, GX_LINEAR, then NEAR_MIP_NEAR, LIN_MIP_NEAR, NEAR_MIP_LIN, LIN_MIP_LIN), LOD bias (f32), max anisotropy
        // (GX_ANISO_1, 2, 4) (ogws ResTexPlttInfoData; claim brawl.model.texref-lod)
        const u32 minf = be_u32(e + 0x20), an = be_u32(e + 0x2C);
        map_mip[mapid] = no_mips() ? RM_MIP_NONE : minf == 2 || minf == 3 ? RM_MIP_NEAREST : minf == 4 || minf == 5 ? RM_MIP_LINEAR : RM_MIP_NONE;
        if (map_mip[mapid] && an >= 1 && an <= 2) map_mip[mapid] |= (u8)(an << 4);
        const f32 lb = be_f32(e + 0x28) * 8.0F;
        map_bias[mapid] = (s8)(lb <= -127.0F ? -127 : lb >= 127.0F ? 127 : (s32)(lb < 0.0F ? lb - 0.5F : lb + 0.5F));
        const char *at, *ap;
        if (pat0_at(md, mi->name, (int)mapid, md->split_frames ? md->pat_frame : frame, &at, &ap)) {
            s32 t = texture(md, rm, tex, at, ap ? ap : "");
            if (t >= 0) map_tex[mapid] = t;
        }
    }
    // The stage program.
    StageBuild sb;
    memset(&sb, 0, sizeof sb);
    sb.d = d;
    for (int r = 0; r < 4; r++) sb.last[0][r] = sb.last[1][r] = sb.cst[r] = -1;
    memset(sb.init, 0, sizeof sb.init);
    for (int r = 1; r < 4; r++) memcpy(sb.init[r], col[r], 4);
    sb.ras0 = -1;
    sb.ras1 = -1;
    // Material colour folded into RAS0: lit/vertex/white times a register colour. The alpha has its own channel control
    // (XF ALPHA0CNTRL, ctrla) with its own material source: a register alpha replaces the vertex alpha even when the colour
    // is the vertex's (ctrlc MATSRC vertex), as the Subspace Emissary's swirls and clouds fade by their CLR0's register
    // alpha over vertex colours (ref: GX XF 0x100E/0x1010; claim brawl.model.alpha-chan-source).
    bool mat_reg = !vtx || vtx_alpha_only;   // GX: MATSRC register (a vertex source is the vertex colour, RM_CHAN_*_VTX)
    bool alpha_reg = !(ctrla & 1);
    if (SM_ENV_ONCE("SM_MDL_TEVDBG"))
        fprintf(stderr, "chandbg %s nchan %u ctrlc %x ctrla %x mat %u,%u,%u,%u amb %u,%u,%u,%u c0 %u,%u,%u,%u c1 %u,%u,%u,%u c2 %u,%u,%u,%u k0 %u,%u,%u,%u lset %d frame %.1f\n", mi->name, (unsigned)mi->nchan,
                (unsigned)ctrlc, (unsigned)ctrla, matc[0], matc[1], matc[2], matc[3], ambc[0], ambc[1], ambc[2], ambc[3], col[1][0], col[1][1], col[1][2], col[1][3], col[2][0], col[2][1], col[2][2],
                col[2][3], col[3][0], col[3][1], col[3][2], col[3][3], kon[0][0], kon[0][1], kon[0][2], kon[0][3], (int)mi->lset, (double)frame);
    bool fold =(mat_reg && (matc[0] != 255 || matc[1] != 255 || matc[2] != 255)) || (alpha_reg && (mat_reg || matc[3] != 255)) || vtx_alpha_only;
    MapSlots ms;
    memset(&ms, 0, sizeof ms);
    u32 ntev = mi->ntev ? mi->ntev : 1;
    if (ntev > 16) ntev = 16;
    // More texture layers than the draw has map slots (King Dedede's eyes: white, iris, highlight, lower lid, upper lid, closing lid; RM_MAPS 4): the slots go to
    // the first two layers (the eye's base) and the last two (the lids drawn over it), so the eyelids of his blinks, taunts and the overcharged Jet Hammer show; the
    // highlight and the lower lid between are the ones read as nothing (claim brawl.model.map-overflow; the playtest of 2026-12-03)
    {
        s8 pm[16], pc[16];
        int np = 0;
        for (u32 s = 0; s < ntev; s++) {
            u32 tref = g->bp[0x28 + s / 2] >> ((s & 1) ? 12 : 0);
            int tm = (int)(tref & 7), tc = (int)((tref >> 3) & 7);
            if (!((tref >> 6) & 1)) continue;
            bool seen = false;
            for (int i = 0; i < np; i++) seen |= pm[i] == tm && pc[i] == tc;
            if (!seen && np < 16) pm[np] = (s8)tm, pc[np] = (s8)tc, np++;
        }
        if (np > RM_MAPS) {
            const int head = RM_MAPS / 2;
            for (int i = 0; i < head; i++) map_slot(&ms, pm[i], pc[i]);
            for (int i = np - (RM_MAPS - head); i < np; i++) map_slot(&ms, pm[i], pc[i]);
        }
    }
    s32 last_si = -1;   // the last TEV stage's RmStage
    for (u32 s = 0; s < ntev; s++) {
        u32 tref = g->bp[0x28 + s / 2] >> ((s & 1) ? 12 : 0);
        u32 texmap = tref & 7, texcoord = (tref >> 3) & 7, tex_on = (tref >> 6) & 1, cchan = (tref >> 7) & 7;
        u32 ce = g->bp[0xC0 + 2 * s], ae = g->bp[0xC1 + 2 * s];
        u32 ksel = g->bp[0xF6 + s / 2];
        u32 kc = (ksel >> ((s & 1) ? 14 : 4)) & 31, ka = (ksel >> ((s & 1) ? 19 : 9)) & 31;
        // Swap tables (BP 0xF6 + 2n: r sel bits 0-1, g bits 2-3; 0xF7 + 2n: b, a): the texture's is applied (mod
        // shaders pick one channel of a mask texture with NW4R's tables 1-3, RRRA/GGGA/BBBA: claim
        // brawl.model.tev-swap); the rasterized colour's too where it is one channel of the unfolded channel 0 (ras_c: every colour channel
        // from one source, ras_a: the alpha's source; RM_IN_RAS0R..B: Nayru's Love's flares take their alpha from the vertex colour's red
        // by table 1 = RRRR, claim brawl.model.ras-swap); any other rasterized swap is approximated as identity (counted).
        u32 tswap = (ae >> 2) & 3, rswap = ae & 3;
        u32 tsw = (g->bp[0xF6 + 2 * tswap] & 15) | (g->bp[0xF7 + 2 * tswap] & 15) << 4;
        s32 ras_c = -1, ras_a = -1;   // (-1: as it is)
        if (rswap) {
            u32 r0 = g->bp[0xF6 + 2 * rswap] & 15, r1 = g->bp[0xF7 + 2 * rswap] & 15;
            u32 sr = r0 & 3, sg = r0 >> 2, sbl = r1 & 3, sa = r1 >> 2;
            bool one = !fold && cchan != 1 && cchan != 5 && cchan != 7;
            if (one && sr == sg && sg == sbl && sr < 3) ras_c = (s32)sr;
            if (one && sa < 3) ras_a = (s32)sa;
            if ((!(sr == 0 && sg == 1 && sbl == 2) && ras_c < 0) || (sa != 3 && ras_a < 0)) md->st.tev_swap++;        }
        if ((g->bp[0x10 + s] & 0x1FFFFF) != 0) md->st.tev_ind++;
        if (SM_ENV_ONCE("SM_MDL_TEVDBG")) fprintf(stderr, "tevdbg %s stage %u ce %06x ae %06x ksel %06x tref %06x ind %06x | indmtx0 %06x %06x %06x indimask %06x indcmd %06x\n", mi->name, s, ce, ae, ksel, tref, g->bp[0x10 + s], g->bp[0x06], g->bp[0x07], g->bp[0x08], g->bp[0x0F], g->bp[0x27]);
        s32 slot = -1;
        if (tex_on && texmap < 8) {
            slot = map_slot(&ms, (int)texmap, (int)texcoord);
            if (SM_ENV_ONCE("SM_MAPDBG")) fprintf(stderr, "mat %s stage %u texmap %u coord %u tex %d wrap %d,%d slot %d\n", mi->name, s, texmap, texcoord, (int)map_tex[texmap], map_wrap[texmap][0], map_wrap[texmap][1], (int)slot);
            if (slot < 0) md->st.map_overflow++;
        }
        // RAS0 with the material colour folded in, made once before the first use
        bool uses_ras = false;
        for (int k = 0; k < 4; k++) {
            u32 ci = (ce >> (12 - 4 * k)) & 15, ai = (ae >> (13 - 3 * k)) & 7;
            if (ci == 10 || ci == 11 || ai == 5) uses_ras = true;
        }
        if (uses_ras && fold && sb.ras0 < 0 && cchan != 1 && cchan != 5) {
            s32 fs = push_stage(&sb);
            if (fs >= 0) {
                RmStage *st = &d->stage[fs];
                for (int c = 0; c < 3; c++) st->k[c] = mat_reg ? matc[c] : 255;   // (a vertex colour stays as it is)
                st->k[3] = matc[3];
                st->cin[1] = RM_IN_RAS0C, st->cin[2] = RM_IN_KC;   // lerp(0, ras, k) = ras * k
                if (vtx_alpha_only) st->cin[1] = st->cin[2] = RM_IN_ZERO, st->cin[3] = RM_IN_KC;   // (the register's colour alone, the vertex's alpha)
                if (alpha_reg) st->ain[3] = RM_IN_KA;
                else st->ain[3] = RM_IN_RAS0A;
                sb.ras0 = (s8)fs;
            }
        }
        if (uses_ras && fold1 && sb.ras1 < 0 && (cchan == 1 || cchan == 5)) {
            s32 fs = push_stage(&sb);
            if (fs >= 0) {
                RmStage *st = &d->stage[fs];
                st->k[0] = matc1[0], st->k[1] = matc1[1], st->k[2] = matc1[2], st->k[3] = 255;
                st->cin[1] = RM_IN_RAS1C, st->cin[2] = RM_IN_KC;   // ras1 * k
                st->ain[3] = RM_IN_RAS1A;
                sb.ras1 = (s8)fs;
            }
        }
        // resolve inputs (the order matters: register constant stages are pushed first)
        u8 cin[4], ain[4];
        f32 kcol[3] = { 0, 0, 0 }, kalpha = 0.0F;
        for (int k = 0; k < 4; k++) {
            u32 ci = (ce >> (12 - 4 * k)) & 15;   // a (12-15), b (8-11), c (4-7), d (0-3)
            u8 code = RM_IN_ZERO;
            switch (ci) {
            case 0: case 2: case 4: case 6: {
                s32 st = reg_stage(&sb, (int)ci / 2, false);
                code = st >= 0 ? (u8)(RM_IN_STAGEC + st) : RM_IN_ZERO;
                break;
            }
            case 1: case 3: case 5: case 7: {
                s32 st = reg_stage(&sb, (int)ci / 2, true);
                code = st >= 0 ? (u8)(RM_IN_STAGEA + st) : RM_IN_ZERO;
                break;
            }
            case 8: code = RM_IN_TEXC; break;
            case 9: code = RM_IN_TEXA; break;
            case 10:
                code = (cchan == 1 || cchan == 5) ? (sb.ras1 >= 0 ? (u8)(RM_IN_STAGEC + sb.ras1) : RM_IN_RAS1C) : sb.ras0 >= 0 ? (u8)(RM_IN_STAGEC + sb.ras0) : RM_IN_RAS0C;
                if (ras_c >= 0) code = (u8)(RM_IN_RAS0R + ras_c);
                if (cchan == 7) code = RM_IN_ZERO;
                break;
            case 11:
                code = (cchan == 1 || cchan == 5) ? RM_IN_RAS1A : sb.ras0 >= 0 ? (u8)(RM_IN_STAGEA + sb.ras0) : RM_IN_RAS0A;
                if (ras_a >= 0) code = (u8)(RM_IN_RAS0R + ras_a);
                if (cchan == 7) code = RM_IN_ZERO;
                break;
            case 12: code = RM_IN_ONE; break;
            case 13: code = RM_IN_HALF; break;
            case 14:
                code = RM_IN_KC;
                for (int c = 0; c < 3; c++) kcol[c] = ksel_value(kc, kon, kc >= 12 && kc <= 15 ? c : 0);
                break;
            default: code = RM_IN_ZERO; break;
            }
            cin[k] = code;
            u32 ai = (ae >> (13 - 3 * k)) & 7;    // a (13-15), b (10-12), c (7-9), d (4-6)
            code = RM_IN_ZERO;
            switch (ai) {
            case 0: case 1: case 2: case 3: {
                s32 st = reg_stage(&sb, (int)ai, true);
                code = st >= 0 ? (u8)(RM_IN_STAGEA + st) : RM_IN_ZERO;
                break;
            }
            case 4: code = RM_IN_TEXA; break;
            case 5:
                code = (cchan == 1 || cchan == 5) ? RM_IN_RAS1A : sb.ras0 >= 0 ? (u8)(RM_IN_STAGEA + sb.ras0) : RM_IN_RAS0A;
                if (ras_a >= 0) code = (u8)(RM_IN_RAS0R + ras_a);
                if (cchan == 7) code = RM_IN_ZERO;
                break;
            case 6: {
                code = RM_IN_KA;
                u32 sel = ka;
                kalpha = sel < 8 ? (f32)(8 - sel) / 8.0F : ksel_value(sel, kon, 0);
                break;
            }
            default: code = RM_IN_ZERO; break;
            }
            ain[k] = code;
        }
        // A texture the draw has no map slot for (a layer beyond RM_MAPS 4: King Dedede's eyes have six, white / iris / high / lower / upper lid / close lid) reads as
        // nothing (colour 0, alpha 0), as a layer the lid does not cover: an unmapped stage reads white and covered the iris (claim brawl.model.map-overflow)
        if (tex_on && slot < 0)
            for (int k = 0; k < 4; k++) {
                if (cin[k] == RM_IN_TEXC || cin[k] == RM_IN_TEXA) cin[k] = RM_IN_ZERO;
                if (ain[k] == RM_IN_TEXA) ain[k] = RM_IN_ZERO;
            }
        s32 si = push_stage(&sb);
        if (si < 0) break;
        RmStage *st = &d->stage[si];
        memcpy(st->cin, cin, 4);
        memcpy(st->ain, ain, 4);
        st->map = (s8)(tex_on ? slot : -1);
        st->tswap = tex_on ? RM_SWAP(tsw & 3, (tsw >> 2) & 3, (tsw >> 4) & 3, (tsw >> 6) & 3) : 0;
        for (int c = 0; c < 3; c++) st->k[c] = (u8)(kcol[c] * 255.0F + 0.5F);
        st->k[3] = (u8)(kalpha * 255.0F + 0.5F);
        u32 cbias = (ce >> 16) & 3, abias = (ae >> 16) & 3;
        if (cbias == 3 || abias == 3) {
            md->st.tev_compare++;
            // compare mode: keep d (a pass-through)
            if (cbias == 3) st->cin[0] = st->cin[1] = st->cin[2] = RM_IN_ZERO, cbias = 0;
            if (abias == 3) st->ain[0] = st->ain[1] = st->ain[2] = RM_IN_ZERO, abias = 0;
        }
        st->cop = (u8)((ce >> 18) & 1), st->aop = (u8)((ae >> 18) & 1);
        st->cbias = (u8)cbias, st->abias = (u8)abias;
        st->cclamp = (u8)((ce >> 19) & 1), st->aclamp = (u8)((ae >> 19) & 1);
        st->cscale = (u8)((ce >> 20) & 3), st->ascale = (u8)((ae >> 20) & 3);
        // colour and alpha may go to different registers (mod shaders: a texture's colour into C1 while PREV keeps
        // the colour before it and takes this stage's alpha)
        sb.last[0][(ce >> 22) & 3] = (s8)si;
        sb.last[1][(ae >> 22) & 3] = (s8)si;
        if (s + 1 == ntev) last_si = si;
        md->st.tev_stages++;
    }
    // The output is PREV: if the last stage didn't write both its colour and its alpha, copy PREV. The last stage's own colour and
    // alpha go out whatever register they were written to (ref: Dolphin PixelShaderGen "the results of the last texenv stage are
    // put onto the screen, regardless of the used destination register"; the stages' MShadow1 writes its alpha to C1: claim
    // brawl.model.tev-last-dest)
    s32 out_c = sb.last[0][0], out_a = sb.last[1][0];
    if (ntev && last_si >= 0) out_c = out_a = last_si;
    if (!sb.overflow && d->nstages && (out_c >= 0 || out_a >= 0) && (out_c != (s32)d->nstages - 1 || out_a != (s32)d->nstages - 1)) {
        if (out_c < 0) out_c = reg_stage(&sb, 0, false);
        if (out_a < 0) out_a = reg_stage(&sb, 0, true);
        s32 si = out_c >= 0 && out_a >= 0 ? push_stage(&sb) : -1;
        if (si >= 0) {
            d->stage[si].cin[3] = (u8)(RM_IN_STAGEC + out_c);
            d->stage[si].ain[3] = (u8)(RM_IN_STAGEA + out_a);
        }
    }
    // The indirect stage that moves a stage's lookup of the screen copy "FB" (the Falcon Punch's eagle, Nayru's Love's crystal: a heat warp): its
    // texture is given a map slot of its own (no stage samples it; fb_pass in brawl_vfx.c reads it: BrawlMdlDraw.ind_map), and its matrix is kept in texels. GX: IND_CMD
    // (BP 0x10 + stage: bits 0-1 the indirect stage, 2-3 format, 4-6 bias, 9-12 matrix), IREF (BP 0x27: the stage's map and coordinate set),
    // IND_MTX (BP 0x06 + 3m: s.10 elements ma mb / mc md / me mf, a 6-bit exponent in their top bits, scale 2^(e - 17)). Only the 8-bit form with
    // all three components biased by -128 is read (ref: Dolphin PixelShaderGen: the components are the texel's a, b, g). claim brawl.fx.model-fb-warp
    mi->ind_slot = -1;
    memset(mi->ind_m, 0, sizeof mi->ind_m);
    for (u32 s = 0; s < ntev && mi->ind_slot < 0; s++) {
        u32 cmd = g->bp[0x10 + s], tref = g->bp[0x28 + s / 2] >> ((s & 1) ? 12 : 0);
        u32 mtx = (cmd >> 9) & 15, bt = cmd & 3, fmt = (cmd >> 2) & 3, bias = (cmd >> 4) & 7, texmap = tref & 7;
        if (!((tref >> 6) & 1) || mtx < 1 || mtx > 3 || fmt != 0 || bias != 7 || map_tex[texmap] < 0 || (u32)map_tex[texmap] >= md->ntexname ||
            strcmp(md->texname[map_tex[texmap]], "FB"))
            continue;
        u32 iref = g->bp[0x27] >> (6 * bt), itm = iref & 7, itc = (iref >> 3) & 7;
        if (map_tex[itm] < 0 || ms.n >= RM_MAPS) continue;
        const u32 *w = &g->bp[0x06 + 3 * (mtx - 1)];
        s32 e = (s32)(((w[0] >> 22) & 3) | ((w[1] >> 22) & 3) << 2 | ((w[2] >> 22) & 3) << 4) - 17;
        f32 k = ldexpf(1.0F / 1024.0F, e);
        for (int c = 0; c < 3; c++) {
            s32 lo = (s32)(w[c] & 0x7FF), hi = (s32)((w[c] >> 11) & 0x7FF);
            if (lo & 0x400) lo -= 0x800;
            if (hi & 0x400) hi -= 0x800;
            mi->ind_m[c] = (f32)lo * k, mi->ind_m[3 + c] = (f32)hi * k;   // (row s: ma mc me; row t: mb md mf)
        }
        mi->ind_slot = (s8)map_slot(&ms, (int)itm, (int)itc);
    }
    if (sb.overflow || !d->nstages) {
        md->st.stage_overflow += sb.overflow;
        // Fallback: the first texture modulated by channel 0.
        d->nstages = 1;
        RmStage *s = &d->stage[0];
        memset(s, 0, sizeof *s);
        s->map = ms.n ? 0 : -1;
        s->cin[0] = RM_IN_ZERO, s->cin[1] = RM_IN_TEXC, s->cin[2] = RM_IN_RAS0C, s->cin[3] = RM_IN_ZERO;
        s->ain[0] = RM_IN_ZERO, s->ain[1] = RM_IN_ZERO, s->ain[2] = RM_IN_ZERO, s->ain[3] = RM_IN_TEXA;
        s->cclamp = s->aclamp = 1;
        if (!ms.n) s->cin[1] = RM_IN_ONE, s->ain[3] = RM_IN_ONE;
    }
    // The vertex UV slots (claim brawl.model.texgen-uvsets; XF texgen source rows 5..12 = TEX0..7): sets 0
    // and 1 keep theirs, and a material reading more sets (the eyes: the eye, its white, pupil and highlight,
    // each its own set) has them in slots 2 and 3, then in slot 0 or 1 when no map reads that set.
    mi->uvset[0] = 0, mi->uvset[1] = 1, mi->uvset[2] = mi->uvset[3] = -1;
    {
        bool used[8] = { false };
        for (int i = 0; i < ms.n; i++) {
            u32 row = (g->xf[0x40 + ms.texcoord[i]] >> 7) & 31;
            if (row >= 5 && row <= 12) used[row - 5] = true;
        }
        for (int st = 2; st < 8; st++) {
            if (!used[st]) continue;
            int slot = mi->uvset[2] < 0 ? 2 : mi->uvset[3] < 0 ? 3 : !used[1] && mi->uvset[1] == 1 ? 1 : !used[0] && mi->uvset[0] == 0 ? 0 : -1;
            if (slot >= 0) mi->uvset[slot] = (s8)st;
        }
    }
    // Maps: texture, wrap, texgen from the texcoord's XF texgen register and SRT set.
    for (int i = 0; i < ms.n; i++) {
        int tm = ms.texmap[i], tc = ms.texcoord[i];
        d->tex[i] = map_tex[tm];
        d->wrap[i][0] = map_wrap[tm][0];
        d->wrap[i][1] = map_wrap[tm][1];
        if (map_point[tm]) d->flags |= RM_FILTER_POINT;
        d->mip[i] = map_mip[tm], d->lod_bias[i] = map_bias[tm];
        u32 tg = g->xf[0x40 + tc];
        u32 type = (tg >> 4) & 7, row = (tg >> 7) & 31;
        u8 mode = in(f, srt + 0xA8 + 0x34 * (u32)tc, 4) ? srt[0xA8 + 0x34 * tc + 2] : 0;
        if (SM_ENV_ONCE("SM_MDL_TEVDBG")) fprintf(stderr, "tgdbg %s map %d tm %d tc %d tg %06x type %u row %u mode %u tex %d uvset %d %d %d %d\n", mi->name, i, tm, tc, tg, type, row, mode, map_tex[tm], mi->uvset[0], mi->uvset[1], mi->uvset[2], mi->uvset[3]);
        if (mode == 1 || mode == 3 || mode == 4 || row == 1) {
            d->texgen[i] = RM_TG_SPHERE;   // environment maps (camera, light, specular)
        } else if (row >= 5 && row <= 12) {
            static const u8 kSlotTg[RM_MAPS] = { RM_TG_UV0, RM_TG_UV1, RM_TG_UV2, RM_TG_UV3 };
            int slot = 0;
            while (slot < RM_MAPS && mi->uvset[slot] != (s8)(row - 5)) slot++;
            if (slot == RM_MAPS) md->st.uv_overflow++, slot = 0;
            d->texgen[i] = kSlotTg[slot];
        } else {
            d->texgen[i] = RM_TG_UV0;
            if (type != 0 || row != 5) md->st.uv_overflow++;
        }
        f32 asrt[5];
        if (srt0_at(md, mi->name, tc, md->split_frames ? md->srt_frame : frame, asrt)) srt_matrix_v(asrt, d->texmtx[i]);
        else if (in(f, srt + 8 + 0x14 * (u32)tc, 0x14)) srt_matrix(srt + 8 + 0x14 * tc, d->texmtx[i]);
        (void)ref_map;
    }
    // A shadowed material (the stages' MShadow1: user data "shadow" names its texture map): the game copies the fighters' shadow
    // texture over that map's texture and projects it from the shadow camera (map mode 2, camera reference 7). Here the map is a
    // projected one (RM_TG_PROJ, clamped) and its texture is the one the frontend binds its shadow target to (BrawlStageModel.shadow_tex).
    // ref: stShadow::registGroundInfo @80933688, registShadowedMaterial @80933808; claim brawl.shadow.texture
    {
        s32 sm = -1;
        if (mat_user_int(f, m, v10, "shadow", &sm) && sm >= 0)
            for (int i = 0; i < ms.n; i++) {
                if (ms.texmap[i] != sm || d->tex[i] < 0) continue;
                d->texgen[i] = RM_TG_PROJ;
                d->wrap[i][0] = d->wrap[i][1] = RM_WRAP_CLAMP;
                d->flags |= RM_FILTER_POINT;   // (the frontend's shadow target is a float one: fetched unfiltered)
                mi->shadow_tex = d->tex[i];
            }
    }
    free(g);
    return true;
}

// --- shapes --------------------------------------------------------------------------------------

typedef struct VArr { const u8 *data; u32 cnt, type, frac, stride, num; } VArr;

static bool varr(BrawlMdl *md, int sec, s32 id, bool color, VArr *o)
{
    memset(o, 0, sizeof *o);
    if (id < 0) return false;
    const u8 *p = by_id(md, sec, (u32)id, 0x10);
    if (!p || !in(&md->file, p, 0x20)) return false;
    o->data = rel(&md->file, p, be_s32(p + 8), 1);
    o->cnt = be_u32(p + 0x14);
    o->type = be_u32(p + 0x18);
    if (color) {
        o->stride = p[0x1C];
        o->frac = 0;
    } else {
        o->frac = p[0x1C];
        o->stride = p[0x1D];
    }
    o->num = be_u16(p + 0x1E);
    return o->data != NULL;
}

// The morph target of position array `id`: the array whose name has "ShapeM" where this one has "BodyM" (see BrawlMdl.morph_w).
static bool morph_target(BrawlMdl *md, s32 id, VArr *o)
{
    memset(o, 0, sizeof *o);
    const u8 *d = section(md, SEC_POS);
    u32 n = dict_count(&md->file, d);
    char want[96] = "";
    for (u32 i = 1; i <= n; i++) {
        const char *nm;
        const u8 *p;
        if (!dict_entry(&md->file, d, i, &nm, &p) || !p || !in(&md->file, p, 0x14)) continue;
        if ((s32)be_u32(p + 0x10) != id) continue;
        const char *b = strstr(nm, "_BodyM__");
        if (!b || strlen(nm) >= sizeof want) return false;
        snprintf(want, sizeof want, "%.*s_ShapeM__%s", (int)(b - nm), nm, b + 8);
        break;
    }
    if (!want[0]) return false;
    for (u32 i = 1; i <= n; i++) {
        const char *nm;
        const u8 *p;
        if (dict_entry(&md->file, d, i, &nm, &p) && p && in(&md->file, p, 0x14) && !strcmp(nm, want)) return varr(md, SEC_POS, (s32)be_u32(p + 0x10), false, o);
    }
    return false;
}

static u32 comp_size(u32 t) { return t <= 1 ? 1 : t <= 3 ? 2 : 4; }

static f32 comp(const u8 *p, u32 t, u32 frac)
{
    f32 s = 1.0F / (f32)(1u << (frac & 31));
    switch (t) {
    case 0: return (f32)p[0] * s;
    case 1: return (f32)(s8)p[0] * s;
    case 2: return (f32)be_u16(p) * s;
    case 3: return (f32)(s16)be_u16(p) * s;
    default: return be_f32(p);
    }
}

static void color(const u8 *p, u32 t, u8 *o)
{
    switch (t) {
    case 0: {
        u32 v = be_u16(p);
        o[0] = (u8)(((v >> 11) & 31) * 255 / 31), o[1] = (u8)(((v >> 5) & 63) * 255 / 63), o[2] = (u8)((v & 31) * 255 / 31);
        o[3] = 255;
        break;
    }
    case 1: case 2: o[0] = p[0], o[1] = p[1], o[2] = p[2], o[3] = 255; break;
    case 3: {
        u32 v = be_u16(p);
        o[0] = (u8)(((v >> 12) & 15) * 17), o[1] = (u8)(((v >> 8) & 15) * 17), o[2] = (u8)(((v >> 4) & 15) * 17);
        o[3] = (u8)((v & 15) * 17);
        break;
    }
    case 4: {
        u32 v = ((u32)p[0] << 16) | ((u32)p[1] << 8) | p[2];
        o[0] = (u8)(((v >> 18) & 63) * 255 / 63), o[1] = (u8)(((v >> 12) & 63) * 255 / 63);
        o[2] = (u8)(((v >> 6) & 63) * 255 / 63), o[3] = (u8)((v & 63) * 255 / 63);
        break;
    }
    default: o[0] = p[0], o[1] = p[1], o[2] = p[2], o[3] = p[3]; break;
    }
}

static u32 color_size(u32 t)
{
    static const u8 k[6] = { 2, 3, 4, 2, 3, 4 };
    return t < 6 ? k[t] : 4;
}

typedef struct SVert { f32 pos[3], nrm[3], uv[RM_MAPS][2]; u8 col[4]; u16 slot; bool has_nrm, has_col; } SVert;

static void emit(BrawlMdl *md, RmModel *rm, const SVert *v[3], const RmMtx34 *rest_world)
{
    RmVertex *o = rm_push_verts(rm, 3);
    rm->d[rm->nd - 1].count += 3;
    // GX front faces wind the other way from the mesh pass's (as melee_hsd.c): reversed.
    static const int kOrder[3] = { 0, 2, 1 };
    for (int k = 0; k < 3; k++) {
        const SVert *s = v[kOrder[k]];
        memset(&o[k], 0, sizeof o[k]);
        memcpy(o[k].pos, s->pos, sizeof o[k].pos);
        for (int c = 0; c < 3; c++) {
            f32 n = s->nrm[c] * 127.0F;
            o[k].nrm[c] = (s8)(n > 127.0F ? 127 : n < -127.0F ? -127 : (s32)lrintf(n));
        }
        o[k].uv0[0] = s->uv[0][0], o[k].uv0[1] = s->uv[0][1];
        o[k].uv1[0] = s->uv[1][0], o[k].uv1[1] = s->uv[1][1];
        o[k].uv2[0] = s->uv[2][0], o[k].uv2[1] = s->uv[2][1];
        o[k].uv3[0] = s->uv[3][0], o[k].uv3[1] = s->uv[3][1];
        if (s->has_col) memcpy(o[k].color, s->col, 4);
        else o[k].color[0] = o[k].color[1] = o[k].color[2] = o[k].color[3] = 255;
        o[k].bone = s->slot;
        // model-space bounds at rest (the slot's rest matrix)
        if (rest_world) {
            const RmMtx34 *w = &rest_world[s->slot];
            f32 p[3];
            for (int r = 0; r < 3; r++) p[r] = w->m[r][0] * s->pos[0] + w->m[r][1] * s->pos[1] + w->m[r][2] * s->pos[2] + w->m[r][3];
            f32 *mn = &md->bmin.x, *mx = &md->bmax.x;
            for (int c = 0; c < 3; c++) {
                if (p[c] < mn[c]) mn[c] = p[c];
                if (p[c] > mx[c]) mx[c] = p[c];
            }
        }
    }
}

static u16 mtx_slot(BrawlMdl *md, s32 id)
{
    if (id >= 0 && (u32)id < md->nmtx && md->mtx_slot[id] >= 0) return (u16)md->mtx_slot[id];
    return 0;
}

// Decode shape `shp` into the current draw (appending triangles), UV set uvset[k] into vertex slot k.
static void import_shape(BrawlMdl *md, RmModel *rm, u32 shp, const RmMtx34 *rest_slots, const s8 uvset[RM_MAPS])
{
    const BrawlBres *f = &md->file;
    const u8 *s = by_id(md, SEC_SHP, shp, 0x3C);
    if (!s || !in(f, s, 0x68)) {
        md->st.bad_prims++;
        return;
    }
    md->st.shapes++;
    s32 cur = be_s32(s + 8);
    // pre-primitive DL: vertex descriptor and formats (CP 0x50, 0x60, 0x70..0x97)
    GxRegs *g = calloc(1, sizeof *g);
    const u8 *tag = s + 0x18;
    const u8 *pre = rel(f, tag, be_s32(tag + 8), be_u32(tag + 4));
    if (pre) gx_run(g, pre, be_u32(tag + 4));
    u32 vcd_lo = g->cp_set[0x50] ? g->cp[0x50] : be_u32(s + 0xC), vcd_hi = g->cp_set[0x60] ? g->cp[0x60] : be_u32(s + 0x10);
    const u8 *ptag = s + 0x24;
    u32 plen = be_u32(ptag + 4);
    const u8 *dl = rel(f, ptag, be_s32(ptag + 8), plen);
    if (!dl) {
        free(g);
        md->st.bad_prims++;
        return;
    }
    VArr pos, nrm, clr[2], uv[8];
    varr(md, SEC_POS, be_s16(s + 0x48), false, &pos);
    VArr pos2;
    bool morph = morph_target(md, be_s16(s + 0x48), &pos2) && pos2.num == pos.num;
    if (morph) md->has_morph = true;
    morph = morph && md->morph_w > 0.0F;
    varr(md, SEC_NRM, be_s16(s + 0x4A), false, &nrm);
    for (int k = 0; k < 2; k++) varr(md, SEC_CLR, be_s16(s + 0x4C + 2 * k), true, &clr[k]);
    for (int k = 0; k < 8; k++) varr(md, SEC_UV, be_s16(s + 0x50 + 2 * k), false, &uv[k]);
    bool rigid = cur >= 0;
    if (rigid) md->st.shp_rigid++;
    else md->st.shp_weighted++;
    s32 mem[10];   // XF matrix memory slot -> matrix id
    for (int k = 0; k < 10; k++) mem[k] = cur;
    // attribute kinds per stream position: 0 none, 1 direct, 2 index8, 3 index16
    u32 a_pnm = vcd_lo & 1, a_tmi[8];
    for (int k = 0; k < 8; k++) a_tmi[k] = (vcd_lo >> (1 + k)) & 1;
    u32 a_pos = (vcd_lo >> 9) & 3, a_nrm = (vcd_lo >> 11) & 3, a_clr[2] = { (vcd_lo >> 13) & 3, (vcd_lo >> 15) & 3 };
    u32 a_uv[8];
    for (int k = 0; k < 8; k++) a_uv[k] = (vcd_hi >> (2 * k)) & 3;
    SVert *vs = NULL;
    u32 capv = 0;
    for (u32 pc = 0; pc < plen;) {
        u8 op = dl[pc];
        if (op == 0x00) { pc++; continue; }
        if (op == 0x20 || op == 0x28 || op == 0x30 || op == 0x38) {
            if (pc + 5 > plen) break;
            u32 idx = be_u16(dl + pc + 1), v = be_u16(dl + pc + 3), addr = v & 0xFFF;
            if (op == 0x20 && addr % 12 == 0 && addr / 12 < 10) mem[addr / 12] = (s32)idx;   // position matrices
            pc += 5;
            continue;
        }
        if (op == 0x08) { pc += 6; continue; }
        if (op == 0x10) {
            if (pc + 5 > plen) break;
            pc += 5 + 4 * (be_u16(dl + pc + 1) + 1u);
            continue;
        }
        if (op == 0x61) { pc += 5; continue; }
        if (op == 0x48) { pc += 1; continue; }
        if ((op & 0x80) == 0) {
            md->st.bad_prims++;
            break;
        }
        u32 prim = op & 0xF8;
        if (pc + 3 > plen) break;
        u32 n = be_u16(dl + pc + 1);
        pc += 3;
        if (n > capv) {
            capv = n;
            vs = realloc(vs, sizeof *vs * capv);
        }
        bool ok = true;
        for (u32 i = 0; i < n && ok; i++) {
            SVert *o = &vs[i];
            memset(o, 0, sizeof *o);
            s32 mi = 0;
            if (a_pnm) {
                if (pc + 1 > plen) { ok = false; break; }
                mi = dl[pc++] / 3;
            }
            for (int k = 0; k < 8; k++)
                if (a_tmi[k]) pc++;
            o->slot = mtx_slot(md, mi < 10 ? mem[mi] : cur);
            // indexed attributes (direct ones are not used by NW4R shapes: counted and skipped)
            u32 kinds[1 + 1 + 2 + 8] = { a_pos, a_nrm, a_clr[0], a_clr[1], a_uv[0], a_uv[1], a_uv[2], a_uv[3],
                                          a_uv[4], a_uv[5], a_uv[6], a_uv[7] };
            for (int k = 0; k < 12 && ok; k++) {
                u32 kind = kinds[k];
                if (!kind) continue;
                if (kind == 1) {
                    md->st.bad_attrs++;
                    ok = false;
                    break;
                }
                u32 sz = kind == 2 ? 1 : 2;
                if (pc + sz > plen) { ok = false; break; }
                u32 idx = kind == 2 ? dl[pc] : be_u16(dl + pc);
                pc += sz;
                const VArr *a = k == 0 ? &pos : k == 1 ? &nrm : k < 4 ? &clr[k - 2] : &uv[k - 4];
                if (!a->data || idx >= a->num) { md->st.bad_attrs++; continue; }
                const u8 *src = a->data + (size_t)idx * a->stride;
                if (k == 0) {
                    u32 cs = comp_size(a->type);
                    if (!in(f, src, cs * 3)) { md->st.bad_attrs++; continue; }
                    o->pos[0] = comp(src, a->type, a->frac);
                    o->pos[1] = comp(src + cs, a->type, a->frac);
                    o->pos[2] = a->cnt ? comp(src + 2 * cs, a->type, a->frac) : 0.0F;
                    if (morph) {
                        const u8 *s2 = pos2.data + (size_t)idx * pos2.stride;
                        if (in(f, s2, cs * 3)) {
                            f32 t[3] = { comp(s2, pos2.type, pos2.frac), comp(s2 + cs, pos2.type, pos2.frac), pos2.cnt ? comp(s2 + 2 * cs, pos2.type, pos2.frac) : 0.0F };
                            for (int c = 0; c < 3; c++) o->pos[c] += md->morph_w * (t[c] - o->pos[c]);
                        }
                    }
                } else if (k == 1) {
                    u32 cs = comp_size(a->type);
                    if (!in(f, src, cs * 3)) { md->st.bad_attrs++; continue; }
                    u32 fr = a->type == 1 ? 6 : a->type == 3 ? 14 : a->frac;
                    for (int c = 0; c < 3; c++) o->nrm[c] = comp(src + cs * (u32)c, a->type, fr);
                    o->has_nrm = true;
                } else if (k < 4) {
                    if (!in(f, src, color_size(a->type))) { md->st.bad_attrs++; continue; }
                    if (k == 2) {
                        color(src, a->type, o->col);
                        o->has_col = true;
                    }
                } else {
                    u32 t = (u32)k - 4, cs = comp_size(a->type);
                    if (!in(f, src, cs * 2)) { md->st.bad_attrs++; continue; }
                    for (int sl = 0; sl < RM_MAPS; sl++)
                        if (uvset[sl] == (s8)t) {
                            o->uv[sl][0] = comp(src, a->type, a->frac);
                            o->uv[sl][1] = a->cnt ? comp(src + cs, a->type, a->frac) : 0.0F;
                        }
                }
            }
        }
        if (!ok) {
            md->st.bad_prims++;
            break;
        }
        const SVert *tri[3];
        switch (prim) {
        case 0x80: case 0x88:
            for (u32 i = 0; i + 3 < n; i += 4) {
                tri[0] = &vs[i], tri[1] = &vs[i + 1], tri[2] = &vs[i + 2];
                emit(md, rm, tri, rest_slots);
                tri[0] = &vs[i], tri[1] = &vs[i + 2], tri[2] = &vs[i + 3];
                emit(md, rm, tri, rest_slots);
            }
            break;
        case 0x90:
            for (u32 i = 0; i + 2 < n; i += 3) {
                tri[0] = &vs[i], tri[1] = &vs[i + 1], tri[2] = &vs[i + 2];
                emit(md, rm, tri, rest_slots);
            }
            break;
        case 0x98:
            for (u32 i = 0; i + 2 < n; i++) {
                if (i & 1) tri[0] = &vs[i + 1], tri[1] = &vs[i];
                else tri[0] = &vs[i], tri[1] = &vs[i + 1];
                tri[2] = &vs[i + 2];
                emit(md, rm, tri, rest_slots);
            }
            break;
        case 0xA0:
            for (u32 i = 1; i + 1 < n; i++) {
                tri[0] = &vs[0], tri[1] = &vs[i], tri[2] = &vs[i + 1];
                emit(md, rm, tri, rest_slots);
            }
            break;
        default: md->st.lines_points++; break;
        }
        md->st.verts += n;
    }
    free(vs);
    free(g);
}

bool brawl_mdl_import(BrawlMdl *md, RmModel *rm, const BrawlTexLib *tex)
{
    // Each palette slot's rest matrix, for the model-space bounds.
    RmMtx34 *rw = malloc(sizeof *rw * (md->nbones ? md->nbones : 1));
    brawl_mdl_rest_world(md, rw);
    Mat43 *pal = malloc(sizeof *pal * (md->skin.nslots ? md->skin.nslots : 1));
    rm_skin_palette(&md->skin, rw, pal);
    RmMtx34 *slots = malloc(sizeof *slots * (md->skin.nslots ? md->skin.nslots : 1));
    for (u32 i = 0; i < md->skin.nslots; i++)
        for (int r = 0; r < 3; r++)
            for (int c = 0; c < 4; c++) slots[i].m[r][c] = pal[i].m[c][r];
    for (u32 i = 0; i < md->ndraws; i++) {
        BrawlMdlDraw *dc = &md->draw[i];
        RmDraw tmpl;
        MatInfo mi;
        if (!build_material(md, rm, tex, dc->mat, md->clr_frame, &tmpl, &mi)) {
            dc->part = -1;
            continue;
        }
        dc->lset = mi.lset, dc->fog = mi.fog;
        snprintf(dc->mat_name, sizeof dc->mat_name, "%s", mi.name ? mi.name : "");
        dc->pe_blend = mi.pe_blend, dc->pe_z = mi.pe_z;
        dc->ind_map = (u8)(mi.ind_slot + 1);
        dc->shadow_tex1 = mi.shadow_tex + 1;
        memcpy(dc->ind_m, mi.ind_m, sizeof dc->ind_m);
        if (mi.fog >= 0) tmpl.flags |= RM_FOG;
        if (dc->xlu) tmpl.layer = 1;
        u32 part = rm_part_begin(rm);
        Vec3 omin = md->bmin, omax = md->bmax;
        md->bmin = (Vec3){ 1e30F, 1e30F, 1e30F };
        md->bmax = (Vec3){ -1e30F, -1e30F, -1e30F };
        RmDraw *d = rm_push_draw(rm);
        *d = tmpl;
        d->first = rm->nv;
        d->count = 0;
        u32 nv0 = rm->nv;
        import_shape(md, rm, dc->shp, slots, mi.uvset);
        md->st.tris += (rm->nv - nv0) / 3;
        rm_part_end(rm, part);
        if (rm->nd > rm->p[part].first_draw && rm->d[rm->nd - 1].count == 0) {
            rm->nd--;
            rm->p[part].ndraws--;
        }
        dc->part = rm->p[part].ndraws ? (s32)part : -1;
        dc->bmin = md->bmin, dc->bmax = md->bmax;
        for (int c = 0; c < 3; c++) {
            if ((&omin.x)[c] < (&md->bmin.x)[c]) (&md->bmin.x)[c] = (&omin.x)[c];
            if ((&omax.x)[c] > (&md->bmax.x)[c]) (&md->bmax.x)[c] = (&omax.x)[c];
        }
        md->st.draws++;
    }
    for (int c = 0; c < 3; c++) {
        (&rm->bmin.x)[c] = (&md->bmin.x)[c] < (&rm->bmin.x)[c] ? (&md->bmin.x)[c] : (&rm->bmin.x)[c];
        (&rm->bmax.x)[c] = (&md->bmax.x)[c] > (&rm->bmax.x)[c] ? (&md->bmax.x)[c] : (&rm->bmax.x)[c];
    }
    free(rw);
    free(pal);
    free(slots);
    return true;
}

// --- material animation --------------------------------------------------------------------------

bool brawl_mdl_material_animated(const BrawlMdl *md, u32 draw)
{
    if (draw >= md->ndraws) return false;
    const char *nm = brawl_mdl_material_name(md, md->draw[draw].mat);
    return anim_mat(md, md->clr0, nm) || anim_mat(md, md->clr0b, nm) || anim_mat(md, md->srt0, nm) || anim_mat(md, md->pat0, nm) || (md->tint_mat && !strcmp(nm, md->tint_mat)) || (md->tint2_mat && !strcmp(nm, md->tint2_mat));
}

bool brawl_mdl_material_at(BrawlMdl *md, RmModel *rm, const BrawlTexLib *tex, u32 draw, f32 frame, RmDraw *out)
{
    if (draw >= md->ndraws) return false;
    const BrawlMdlDraw *dc = &md->draw[draw];
    MatInfo mi;
    bool frozen = md->tex_frozen;
    md->tex_frozen = true;
    BrawlMdlStats keep = md->st;
    bool ok = build_material(md, rm, tex, dc->mat, frame, out, &mi);
    md->st = keep;
    md->tex_frozen = frozen;
    if (!ok) return false;
    if (dc->xlu) out->layer = 1;
    if (mi.fog >= 0) out->flags |= RM_FOG;
    return true;
}

void brawl_mdl_import_pat0_textures(BrawlMdl *md, RmModel *rm, const BrawlTexLib *tex)
{
    const BrawlBres *f = anm_bres(md);
    const u8 *a = md->pat0;
    if (!a || !in(f, a, 0x38) || memcmp(a, "PAT0", 4)) return;
    u32 nt = be_u16(a + 0x30), np = be_u16(a + 0x32);
    for (u32 i = 0; i < nt; i++) {
        const char *tn = pat0_name(f, a, be_s32(a + 0x14), i, nt);
        const char *pn = np ? pat0_name(f, a, be_s32(a + 0x18), i < np ? i : 0, np) : NULL;
        if (tn && tn[0]) texture(md, rm, tex, tn, pn ? pn : "");
    }
}

// VIS0 (ref: ogws g3d_resanmvis.h/.cpp: 0x10 node dictionary, 0x1C u16 frames, 0x20 policy; each
// node: s32 name, u32 flags (1 enable, 2 constant), then the frames' bits, MSB first).
void brawl_mdl_vis0_apply(const BrawlBres *b, const u8 *v, u32 size, const BrawlMdl *md, f32 frame, u8 *vis)
{
    if (size < 0x24 || memcmp(v, "VIS0", 4)) return;
    const u8 *end = v + size, *fend = b->p + b->size;
    const u8 *dict = v + be_s32(v + 0x10);
    if (dict < v || dict + 8 > end) return;
    u32 n = be_u32(dict + 4), frames = be_u16(v + 0x1C), loop = be_u32(v + 0x20);
    s32 f = (s32)floorf(frame);
    if (frames) {
        if (loop) f = ((f % (s32)frames) + (s32)frames) % (s32)frames;
        else f = f < 0 ? 0 : f >= (s32)frames ? (s32)frames - 1 : f;
    }
    for (u32 i = 1; i <= n; i++) {
        const u8 *e = dict + 8 + 16 * i;
        if (e + 16 > end) break;
        s32 no = be_s32(e + 8), dofs = be_s32(e + 12);
        const u8 *node = dict + dofs, *nm = dict + no;
        if (node < v || node + 8 > end || nm < b->p || nm >= fend) continue;
        s32 bone = brawl_mdl_find_bone(md, (const char *)nm);
        if (bone < 0) continue;
        u32 flags = be_u32(node + 4);
        bool on;
        if (flags & 2) {
            on = flags & 1;
        } else {
            const u8 *w = node + 8 + 4 * ((u32)f / 32);
            if (w + 4 > end) continue;
            on = (be_u32(w) & (0x80000000u >> ((u32)f % 32))) != 0;
        }
        vis[bone] = on;
    }
}
