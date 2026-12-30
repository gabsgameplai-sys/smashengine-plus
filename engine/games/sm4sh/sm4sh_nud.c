// sm4sh_nud.c — see sm4sh_nud.h. Render-side (sm4shrender), never linked into the sim.
#include "sm4sh_nud.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "rmodel.h"
#include "sm_be.h"

f32 sm4sh_half(u16 h)
{
    u32 s = (u32)(h >> 15) << 31, e = (h >> 10) & 31, m = h & 1023, u;
    if (e == 0) {
        if (!m) {
            u = s;
        } else {   // subnormal
            e = 127 - 15 + 1;
            while (!(m & 1024)) m <<= 1, e--;
            u = s | e << 23 | (m & 1023) << 13;
        }
    } else if (e == 31) {
        u = s | 0x7F800000u | m << 13;
    } else {
        u = s | (e + 127 - 15) << 23 | m << 13;
    }
    f32 f;
    memcpy(&f, &u, 4);
    return f;
}

static bool in(u32 n, u64 off, u64 len) { return off <= n && len <= n - off; }

static void cstr(const u8 *b, u32 n, u32 off, char *out, size_t outlen)
{
    size_t k = 0;
    while (off < n && b[off] && k + 1 < outlen) out[k++] = (char)b[off++];
    out[k] = 0;
}

// Bytes of a position(+normal) record (the vertex-add clump with bones, else the head of a vertex record).
static u32 pos_bytes(u8 nrm)
{
    switch (nrm) {
    case 0: return 16;
    case 1: return 32;
    case 2: return 64;
    case 3: return 64;
    case 6: return 20;
    case 7: return 36;
    default: return 0;
    }
}
static u32 bone_bytes(u8 bt) { return bt == 1 ? 32 : bt == 2 ? 16 : bt == 4 ? 8 : 0; }
static u32 colour_bytes(u8 ct) { return ct == 2 ? 4 : ct == 4 ? 8 : 0; }

static void read_pos(const u8 *p, u8 nrm, Sm4shNudVertex *v)
{
    for (int k = 0; k < 3; k++) v->pos[k] = be_f32(p + 4 * k);
    v->nrm[0] = v->nrm[2] = 0.0F, v->nrm[1] = 1.0F;
    if (nrm >= 1 && nrm <= 3) {
        for (int k = 0; k < 3; k++) v->nrm[k] = be_f32(p + 16 + 4 * k);
    } else if (nrm == 6 || nrm == 7) {
        for (int k = 0; k < 3; k++) v->nrm[k] = sm4sh_half(be_u16(p + 12 + 2 * k));
    }
}

static void read_bones(const u8 *p, u8 bt, Sm4shNudVertex *v)
{
    for (int k = 0; k < 4; k++) {
        if (bt == 1) v->bone[k] = (u16)be_u32(p + 4 * k), v->weight[k] = be_f32(p + 16 + 4 * k);
        else if (bt == 2) v->bone[k] = be_u16(p + 2 * k), v->weight[k] = sm4sh_half(be_u16(p + 8 + 2 * k));
        else if (bt == 4) v->bone[k] = p[k], v->weight[k] = (f32)p[4 + k] / 255.0F;
    }
}

static void read_colour_uv(const u8 *p, u8 ct, u32 nuv, Sm4shNudVertex *v)
{
    v->col[0] = v->col[1] = v->col[2] = v->col[3] = 0x7F;
    if (ct == 2) {
        memcpy(v->col, p, 4);
    } else if (ct == 4) {
        for (int k = 0; k < 4; k++) {
            f32 c = sm4sh_half(be_u16(p + 2 * k)) * 255.0F;
            v->col[k] = (u8)(c < 0.0F ? 0 : c > 255.0F ? 255 : c + 0.5F);
        }
    }
    p += colour_bytes(ct);
    for (u32 u = 0; u < nuv && u < 2; u++)
        for (int k = 0; k < 2; k++) v->uv[u][k] = sm4sh_half(be_u16(p + 4 * u + 2 * k));
}

static bool read_material(const u8 *b, u32 n, u32 off, u32 names, Sm4shNudMat *m)
{
    memset(m, 0, sizeof *m);
    if (!in(n, off, 0x20)) return false;
    const u8 *p = b + off;
    m->flags = be_u32(p);
    m->src_factor = be_u16(p + 8);
    u32 ntex = be_u16(p + 0xA);
    m->dst_factor = be_u16(p + 0xC);
    m->alpha_test = p[0xE];
    m->alpha_func = p[0xF];
    m->alpha_ref = be_u16(p + 0x10);
    m->cull = be_u16(p + 0x12);
    u32 at = off + 0x20;
    for (u32 t = 0; t < ntex; t++, at += 0x18) {
        if (!in(n, at, 0x18)) return false;
        const u8 *q = b + at;
        if (m->ntex < SM4SH_NUD_MAX_TEX) {
            Sm4shNudTex *x = &m->tex[m->ntex++];
            x->hash = be_u32(q);
            x->map_mode = be_u16(q + 0xA);
            x->wrap_s = q[0xC], x->wrap_t = q[0xD], x->min_filter = q[0xE], x->mag_filter = q[0xF];
            x->mip_detail = q[0x10];
        }
    }
    for (int guard = 0; guard < 256; guard++) {
        if (!in(n, at, 0x10)) return false;
        const u8 *q = b + at;
        u32 size = be_u32(q), name = be_u32(q + 4), cnt = q[0xB];
        if (m->nprops < SM4SH_NUD_MAX_PROPS) {
            Sm4shNudProp *pr = &m->prop[m->nprops++];
            cstr(b, n, names + name, pr->name, sizeof pr->name);
            pr->n = cnt;
            for (u32 k = 0; k < cnt && k < 4 && in(n, at + 0x10 + 4 * k, 4); k++) pr->v[k] = be_f32(q + 0x10 + 4 * k);
        }
        if (!size) break;
        at += size;
    }
    return true;
}

const Sm4shNudProp *sm4sh_nud_prop(const Sm4shNudMat *m, const char *name)
{
    for (u32 i = 0; i < m->nprops; i++)
        if (!strcmp(m->prop[i].name, name)) return &m->prop[i];
    return NULL;
}

static void push_tri(Sm4shNudPoly *p, u32 *cap, u16 a, u16 b, u16 c)
{
    if (a == b || b == c || a == c) return;   // degenerate (strip joins)
    if (a >= p->nverts || b >= p->nverts || c >= p->nverts) return;
    if (p->ntri == *cap) {
        *cap = *cap ? *cap * 2 : 256;
        p->tri = realloc(p->tri, sizeof *p->tri * *cap);
    }
    p->tri[p->ntri][0] = a, p->tri[p->ntri][1] = b, p->tri[p->ntri][2] = c;
    p->ntri++;
}

bool sm4sh_nud_parse(const u8 *b, u32 n, Sm4shNud *out, char *err, size_t errlen)
{
    memset(out, 0, sizeof *out);
#define FAIL(...) do { snprintf(err, errlen, __VA_ARGS__); sm4sh_nud_free(out); return false; } while (0)
    if (n < 0x30 || memcmp(b, "NDP3", 4)) FAIL("not an NDP3 NUD");
    u32 nmesh = be_u16(b + 0xA);
    out->nbones = be_u16(b + 0xE);
    u32 poly_clump = be_u32(b + 0x10) + 0x30, poly_size = be_u32(b + 0x14);
    u32 vert_clump = poly_clump + poly_size, vert_size = be_u32(b + 0x18);
    u32 vadd_clump = vert_clump + vert_size, vadd_size = be_u32(b + 0x1C);
    u32 names = vadd_clump + vadd_size;
    if (!in(n, poly_clump, poly_size) || !in(n, vert_clump, vert_size) || !in(n, vadd_clump, vadd_size)) FAIL("clumps out of the file");
    for (int k = 0; k < 4; k++) out->sphere[k] = be_f32(b + 0x20 + 4 * k);
    if (!in(n, 0x30, (u64)nmesh * 0x30)) FAIL("mesh table out of the file");
    out->mesh = calloc(nmesh ? nmesh : 1, sizeof *out->mesh);
    out->nmeshes = nmesh;
    for (u32 i = 0; i < nmesh; i++) {
        const u8 *e = b + 0x30 + 0x30 * i;
        Sm4shNudMesh *m = &out->mesh[i];
        for (int k = 0; k < 8; k++) m->sphere[k] = be_f32(e + 4 * k);
        cstr(b, n, names + be_u32(e + 0x20), m->name, sizeof m->name);
        m->bone_flag = be_u16(e + 0x26);
        m->single_bind = be_s16(e + 0x28);
        u32 np = be_u16(e + 0x2A), pd = be_u32(e + 0x2C);
        if (!in(n, pd, (u64)np * 0x30)) FAIL("mesh %u: polygon table out of the file", i);
        m->poly = calloc(np ? np : 1, sizeof *m->poly);
        m->npolys = np;
        for (u32 j = 0; j < np; j++) {
            const u8 *d = b + pd + 0x30 * j;
            Sm4shNudPoly *p = &m->poly[j];
            u32 ioff = be_u32(d) + poly_clump, voff = be_u32(d + 4) + vert_clump, aoff = be_u32(d + 8) + vadd_clump;
            p->nverts = be_u16(d + 0xC);
            p->vtype = d[0xE];
            p->uvtype = d[0xF];
            u32 nidx = be_u16(d + 0x20);
            p->prim = be_u16(d + 0x22);
            u8 nrm = p->vtype & 0xF, bt = p->vtype >> 4, ct = p->uvtype & 0xF;
            u32 nuv = p->uvtype >> 4;
            u32 pb = pos_bytes(nrm), bb = bone_bytes(bt), cb = colour_bytes(ct);
            if (!pb || (bt && !bb) || (ct && !cb)) {
                out->unknown_vtype++;
                continue;
            }
            p->v = calloc(p->nverts ? p->nverts : 1, sizeof *p->v);
            u32 uvrec = cb + 4 * nuv;
            if (bt) {
                if (!in(n, voff, (u64)p->nverts * uvrec) || !in(n, aoff, (u64)p->nverts * (pb + bb))) FAIL("%s: vertices out of the file", m->name);
                for (u32 k = 0; k < p->nverts; k++) {
                    read_colour_uv(b + voff + k * uvrec, ct, nuv, &p->v[k]);
                    const u8 *q = b + aoff + k * (pb + bb);
                    read_pos(q, nrm, &p->v[k]);
                    read_bones(q + pb, bt, &p->v[k]);
                }
            } else {
                u32 rec = pb + uvrec;
                if (!in(n, voff, (u64)p->nverts * rec)) FAIL("%s: vertices out of the file", m->name);
                for (u32 k = 0; k < p->nverts; k++) {
                    const u8 *q = b + voff + k * rec;
                    read_pos(q, nrm, &p->v[k]);
                    read_colour_uv(q + pb, ct, nuv, &p->v[k]);
                    p->v[k].bone[0] = m->single_bind >= 0 ? (u16)m->single_bind : 0;
                    p->v[k].weight[0] = 1.0F;
                }
            }
            if (!in(n, ioff, (u64)nidx * 2)) FAIL("%s: indices out of the file", m->name);
            u32 cap = 0;
            const u8 *ix = b + ioff;
            if ((p->prim >> 8) != 0x40 && (p->prim >> 8) != 0) out->unknown_prim++;
            if ((p->prim >> 8) != 0x40) {   // a strip
                u32 run = 0;
                u16 p2 = 0, p1 = 0;
                for (u32 k = 0; k < nidx; k++) {
                    u16 x = be_u16(ix + 2 * k);
                    if (x == 0xFFFF) {
                        run = 0;
                        continue;
                    }
                    if (run >= 2) {
                        if (run & 1) push_tri(p, &cap, p1, p2, x);
                        else push_tri(p, &cap, p2, p1, x);
                    }
                    p2 = p1, p1 = x;
                    run++;
                }
            } else {

                for (u32 k = 0; k + 2 < nidx; k += 3)
                    push_tri(p, &cap, be_u16(ix + 2 * k), be_u16(ix + 2 * k + 2), be_u16(ix + 2 * k + 4));
            }
            static const u32 kMatAt[4] = { 0x10, 0x14, 0x18, 0x1C };
            for (int k = 0; k < 4; k++) {
                u32 mo = be_u32(d + kMatAt[k]);
                if (!mo) break;
                if (read_material(b, n, mo, names, &p->mat[p->nmat])) p->nmat++;
            }
        }
    }
    return true;
#undef FAIL
}

void sm4sh_nud_free(Sm4shNud *nud)
{
    for (u32 i = 0; nud->mesh && i < nud->nmeshes; i++) {
        for (u32 j = 0; nud->mesh[i].poly && j < nud->mesh[i].npolys; j++) {
            free(nud->mesh[i].poly[j].v);
            free(nud->mesh[i].poly[j].tri);
        }
        free(nud->mesh[i].poly);
    }
    free(nud->mesh);
    memset(nud, 0, sizeof *nud);
}

// NTP3's nut_format as a GX2 format (linear), 0 unknown; *order: how the 32-bit texels' bytes are laid out (sm4sh_nut_order). The game's own
// NTP3 files (the fighters' sword trails, effect/common/trail) are big-endian and store formats 14 and 17 alike, each texel the word
// 0xAARRGGBB (bytes A, R, G, B). Read as R, G, B, A (14) and B, G, R, A (17) before, Toon Link's green Spin Attack trail drew lavender,
// Robin's yellow Levin trail white with a teal edge and Marth's crimson Dancing Blade lavender (Cemu frames of sp_toonlink_hi_air,
// nrm_reflet_air2, sp_marth_s_chain_n; the trail's fragment program adds the two textures' colours untinted). Claim sm4sh.fmt.ntp3-order.
static u32 ntp3_format(u8 f, u8 *order)
{
    *order = NUT_ORDER_RGBA;
    switch (f) {
    case 0: return GX2_FMT_BC1;
    case 1: return GX2_FMT_BC2;
    case 2: return GX2_FMT_BC3;
    case 8: return GX2_FMT_R5G6B5;
    case 14: *order = NUT_ORDER_ARGB; return GX2_FMT_R8G8B8A8;
    case 17: *order = NUT_ORDER_ARGB; return GX2_FMT_R8G8B8A8;   // (the table's "BGRA8": the same word read little-endian)
    case 21: return GX2_FMT_BC4;
    case 22: return GX2_FMT_BC5;
    default: return 0;
    }
}

// The decoded texels (read as R, G, B, A bytes) put into R, G, B, A order by the texture's byte order.
static void nut_reorder(const Sm4shNutTex *t, u8 *px, u32 n)
{
    if (t->bgra)
        for (u32 k = 0; k < n; k++) {
            const u8 r = px[4 * k];
            px[4 * k] = px[4 * k + 2], px[4 * k + 2] = r;
        }
    if (t->order == NUT_ORDER_ARGB)
        for (u32 k = 0; k < n; k++) {
            u8 *q = px + 4 * k;
            const u8 a = q[0];
            q[0] = q[1], q[1] = q[2], q[2] = q[3], q[3] = a;
        }
}

bool sm4sh_nut_parse(const u8 *b, u32 n, Sm4shNut *out, char *err, size_t errlen)
{
    memset(out, 0, sizeof *out);
    bool ntp3 = n >= 0x10 && !memcmp(b, "NTP3", 4);
    if (n < 0x10 || (memcmp(b, "NTWU", 4) && !ntp3)) {
        snprintf(err, errlen, "not an NTWU or NTP3 NUT");
        return false;
    }
    u32 cnt = be_u16(b + 6);
    out->tex = calloc(cnt ? cnt : 1, sizeof *out->tex);
    u32 at = 0x10;
    for (u32 i = 0; i < cnt; i++) {
        if (!in(n, at, 0x30)) break;
        const u8 *h = b + at;
        u32 hsize = be_u16(h + 0xC);
        if (hsize < 0x30 || !in(n, at, hsize)) break;
        Sm4shNutTex *t = &out->tex[out->ntex];
        memset(t, 0, sizeof *t);
        t->mips = h[0x11];
        t->nut_format = h[0x13];
        t->width = be_u16(h + 0x14);
        t->height = be_u16(h + 0x16);
        u32 img = be_u32(h + 0x20), gtx = be_u32(h + 0x28);
        for (u32 k = 0x30; k + 12 <= hsize; k += 4)
            if (!memcmp(h + k, "GIDX", 4)) {
                t->hash = be_u32(h + k + 8);
                break;
            }
        u32 base = at;
        at += hsize;
        if (ntp3) {   // linear data, no GX2 surface: one is made from the header
            u8 order;
            u32 fmt = ntp3_format(t->nut_format, &order);
            u32 mip0 = t->mips > 1 && in(n, (u64)base + 0x30, 4) ? be_u32(h + 0x30) : be_u32(h + 8);
            if (!fmt || !in(n, (u64)base + img, mip0)) continue;
            memset(&t->surf, 0, sizeof t->surf);
            t->surf.dim = 1, t->surf.width = t->width, t->surf.height = t->height, t->surf.depth = 1, t->surf.mips = 1;
            t->surf.format = fmt, t->surf.image_size = mip0, t->surf.tile_mode = 1;
            t->surf.pitch = gx2_format_is_bc(fmt) ? (t->width + 3u) / 4u : t->width;
            t->order = order;
            t->image = b + base + img;
            t->image_size = mip0;
            if (t->mips > 1 && t->mips <= 16 && in(n, (u64)base + 0x30, 4u * t->mips)) {
                u32 tot = 0;
                for (u32 l = 0; l < t->mips; l++) t->ntp3_sizes[l] = be_u32(h + 0x30 + 4 * l), tot += l ? t->ntp3_sizes[l] : 0;
                if (in(n, (u64)base + img + mip0, tot)) t->mip = b + base + img + mip0, t->mip_size = tot;
            }
            out->ntex++;
            continue;
        }
        if (!gtx || !in(n, (u64)base + gtx, GX2_SURFACE_BYTES) || !gx2_surface_read(b + base + gtx, GX2_SURFACE_BYTES, &t->surf)) continue;
        if (!in(n, (u64)base + img, t->surf.image_size)) continue;
        t->image = b + base + img;
        t->image_size = t->surf.image_size;
        const u32 mo = be_u32(h + 0x24);
        if (t->surf.mips > 1 && mo && t->surf.mip_size && in(n, (u64)base + mo, t->surf.mip_size)) t->mip = b + base + mo, t->mip_size = t->surf.mip_size;
        out->ntex++;
    }
    if (!out->ntex && cnt) {
        snprintf(err, errlen, "no readable texture of %u", cnt);
        return false;
    }
    return true;
}

void sm4sh_nut_free(Sm4shNut *nut)
{
    free(nut->tex);
    memset(nut, 0, sizeof *nut);
}

u8 *sm4sh_nut_decode(const Sm4shNut *nut, u32 i)
{
    if (i >= nut->ntex) return NULL;
    const Sm4shNutTex *t = &nut->tex[i];
    u8 *rgba = gx2_decode_rgba(&t->surf, t->image, t->image_size);
    if (rgba) nut_reorder(t, rgba, (u32)t->width * t->height);
    return rgba;
}

u8 *sm4sh_nut_decode_chain(const Sm4shNut *nut, u32 i, u32 max_levels, u32 *levels)
{
    *levels = 0;
    u8 *l0 = sm4sh_nut_decode(nut, i);
    if (!l0) return NULL;
    const Sm4shNutTex *t = &nut->tex[i];
    const u32 w = t->width, h = t->height;
    u32 want = t->mips > 1 ? t->mips : 1;
    if (want > max_levels) want = max_levels ? max_levels : 1;
    if (want > rm_max_levels(w, h)) want = rm_max_levels(w, h);
    if (want < 2 || !t->mip) {
        *levels = 1;
        return l0;
    }
    u8 *out = malloc(rm_chain_bytes(w, h, want));
    if (!out) {
        *levels = 1;
        return l0;
    }
    memcpy(out, l0, (size_t)w * h * 4);
    free(l0);
    u32 got = 1, at = 0;
    for (u32 l = 1; l < want; l++) {
        Gx2Surface ls;
        u32 off = 0, sz = 0;
        if (t->surf.tile_mode == 1 && !t->surf.swizzle && t->ntp3_sizes[l]) {   // NTP3: linear, one level after another
            ls = t->surf;
            ls.width = rm_level_dim(w, l), ls.height = rm_level_dim(h, l);
            ls.pitch = gx2_format_is_bc(ls.format) ? (ls.width + 3) / 4 : ls.width;
            off = at, sz = t->ntp3_sizes[l];
            at += sz;
        } else if (gx2_mip_level(&t->surf, l, &ls, &off)) {
            sz = off < t->mip_size ? t->mip_size - off : 0;
        } else {
            break;
        }
        if (off >= t->mip_size || !sz) break;
        if (sz > t->mip_size - off) sz = t->mip_size - off;
        u8 *px = gx2_decode_rgba(&ls, t->mip + off, sz);
        if (!px) break;
        nut_reorder(t, px, ls.width * ls.height);
        memcpy(out + rm_texture_level(w, h, l), px, (size_t)ls.width * ls.height * 4);
        free(px);
        got = l + 1;
    }
    *levels = got;
    return out;
}

s32 sm4sh_nut_find(const Sm4shNut *nut, u32 hash)
{
    for (u32 i = 0; i < nut->ntex; i++)
        if (nut->tex[i].hash == hash) return (s32)i;
    return -1;
}

// --- MTA visibility ---

// A property name's kind (Sm4shMtaTrack.kind), -1 for one the stages don't play.
static s32 mta_kind(const char *n)
{
    static const char *const kName[SM4SH_MTA_KINDS] = { "NU_colorSamplerUV", "NU_colorSampler2UV", "NU_normalSamplerAUV", "NU_finalColorGain",
                                                        "NU_effColorGain", "NU_effTransUV" };
    for (s32 k = 0; k < SM4SH_MTA_KINDS; k++)
        if (!strcmp(n, kName[k])) return k;
    return -1;
}

bool sm4sh_mta_parse(const u8 *b, u32 n, Sm4shMta *out)
{
    memset(out, 0, sizeof *out);
    if (n < 0x28 || memcmp(b, "MTA4", 4)) return false;
    out->frames = be_u32(b + 0x08);
    // the material entries' NU_colorSamplerUV tracks (the fighters'), and the stage kinds' tracks and texture patterns
    u32 nm = be_u32(b + 0x18), mo = be_u32(b + 0x1C), capt = 0, capp = 0;
    if (nm && nm <= 4096 && in(n, mo, (u64)nm * 4)) {
        out->uv = calloc(nm, sizeof *out->uv);
        for (u32 i = 0; i < nm; i++) {
            u32 e = be_u32(b + mo + 4 * i);
            if (!in(n, e, 0x20)) continue;
            u32 hash = be_u32(b + e + 4), np = be_u32(b + e + 8), pt = be_u32(b + e + 12);
            if (b[e + 16] && in(n, be_u32(b + e + 20), 4)) {   // a texture pattern: {first texture, key count, key offset, last frame}, keys {texture, frame}
                u32 rp = be_u32(b + be_u32(b + e + 20));
                if (in(n, rp, 16)) {
                    u32 nk = be_u32(b + rp + 4), ko = be_u32(b + rp + 8);
                    if (nk && nk <= 65536 && in(n, ko, (u64)nk * 8)) {
                        if (out->npat == capp) out->pat = realloc(out->pat, sizeof *out->pat * (capp = capp ? capp * 2 : 4));
                        Sm4shMtaPat *q = &out->pat[out->npat++];
                        q->hash = hash, q->tex0 = be_u32(b + rp), q->nkeys = nk, q->last = be_u32(b + rp + 12);
                        q->key = malloc(sizeof *q->key * nk);
                        for (u32 k = 0; k < nk; k++) q->key[k] = (Sm4shMtaPatKey){ be_u32(b + ko + 8 * k), be_u32(b + ko + 8 * k + 4) };
                    }
                }
            }
            if (np > 64 || !in(n, pt, (u64)np * 4)) continue;
            bool got_uv = false;
            for (u32 k = 0; k < np; k++) {
                u32 po = be_u32(b + pt + 4 * k);
                if (!in(n, po, 0x18)) continue;
                char pname[32];
                cstr(b, n, be_u32(b + po), pname, sizeof pname);
                u32 nval = be_u32(b + po + 8), nfr = be_u32(b + po + 12), d = be_u32(b + po + 20);
                if (nval != 4 || !nfr || nfr > 65536 || !in(n, d, (u64)nfr * 16)) continue;
                s32 kind = mta_kind(pname);
                if (kind >= 0) {
                    if (out->ntrack == capt) out->track = realloc(out->track, sizeof *out->track * (capt = capt ? capt * 2 : 16));
                    Sm4shMtaTrack *t = &out->track[out->ntrack++];
                    t->hash = hash, t->kind = (u8)kind, t->nframes = nfr;
                    t->v = malloc(sizeof *t->v * nfr);
                    for (u32 f = 0; f < nfr; f++)
                        for (int c = 0; c < 4; c++) t->v[f][c] = be_f32(b + d + 16 * f + 4 * (u32)c);
                }
                if (kind != 0 || got_uv) continue;
                got_uv = true;
                Sm4shMtaUv *u = &out->uv[out->nuv++];
                u->hash = hash;
                u->nframes = nfr;
                u->v = malloc(sizeof *u->v * nfr);
                for (u32 f = 0; f < nfr; f++)
                    for (int c = 0; c < 4; c++) u->v[f][c] = be_f32(b + d + 16 * f + 4 * (u32)c);
            }
        }
    }
    u32 nv = be_u32(b + 0x20), vo = be_u32(b + 0x24);
    if (!nv) return true;
    if (nv > 4096 || !in(n, vo, (u64)nv * 4)) {
        sm4sh_mta_free(out);
        return false;
    }
    out->vis = calloc(nv, sizeof *out->vis);
    for (u32 i = 0; i < nv; i++) {
        u32 e = be_u32(b + vo + 4 * i);
        if (!in(n, e, 12)) continue;
        u32 no = be_u32(b + e), d = be_u32(b + e + 8);
        if (!in(n, d, 12)) continue;
        u32 nk = be_u16(b + d + 6), ko = be_u32(b + d + 8);
        if (!nk || !in(n, ko, (u64)nk * 4)) continue;
        Sm4shMtaVis *v = &out->vis[out->nvis++];
        cstr(b, n, no, v->name, sizeof v->name);
        v->nkeys = nk;
        v->last = be_u32(b + d);
        v->key = malloc(sizeof *v->key * nk);
        for (u32 k = 0; k < nk; k++) v->key[k] = (Sm4shMtaKey){ be_u16(b + ko + 4 * k), (u8)(b[ko + 4 * k + 2] != 0) };
    }
    return true;
}

void sm4sh_mta_free(Sm4shMta *m)
{
    for (u32 i = 0; m->vis && i < m->nvis; i++) free(m->vis[i].key);
    free(m->vis);
    for (u32 i = 0; m->uv && i < m->nuv; i++) free(m->uv[i].v);
    free(m->uv);
    for (u32 i = 0; m->track && i < m->ntrack; i++) free(m->track[i].v);
    free(m->track);
    for (u32 i = 0; m->pat && i < m->npat; i++) free(m->pat[i].key);
    free(m->pat);
    memset(m, 0, sizeof *m);
}

// --- NHB helper-bone constraints ---

static u32 le_u32(const u8 *p) { return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }
static f32 le_f32(const u8 *p)
{
    u32 u = le_u32(p);
    f32 f;
    memcpy(&f, &u, 4);
    return f;
}

// The first reference to `list` among a block's {u16 index, u16 list} slots, -1 if none.
static s32 nhb_ref(const u8 *p, u32 nslots, u32 list)
{
    for (u32 k = 0; k < nslots; k++) {
        u32 v = le_u32(p + 4 * k);
        if (v != 0xFFFFFFFFu && (v >> 16) == list) return (s32)(v & 0xFFFF);
    }
    return -1;
}

bool sm4sh_nhb_parse(const u8 *b, u32 n, Sm4shNhb *out)
{
    memset(out, 0, sizeof *out);
    if (n < 0x24 || memcmp(b, " BHN", 4)) return false;
    u32 nent = le_u32(b + 0x14), nnodes = le_u32(b + 0x1c);
    if (nent > 4096 || nnodes > 4096) return false;
    // the entries, then the node table (a type 8 block of nnodes ids)
    u32 o = 0x24, ids = 0;
    for (u32 e = 0; e < nent && in(n, o, 12); e++) {
        u32 size = le_u32(b + o + 4);
        if (size < 12 || !in(n, o, size)) return false;
        o += size;
    }
    for (u32 p = o; in(n, p, 8) && !ids; p += 4)
        if (le_u32(b + p) == 8 + 4 * nnodes && le_u32(b + p + 4) == 8 && in(n, p, 8 + 4 * (u64)nnodes)) ids = p + 8;
    if (!ids) return false;
    out->c = calloc(nent ? nent : 1, sizeof *out->c);
    o = 0x24;
    for (u32 e = 0; e < nent; e++) {
        u32 size = le_u32(b + o + 4), end = o + size;
        const u8 *kind = NULL, *v7 = NULL, *r4 = NULL, *r5 = NULL;
        u32 n7 = 0, n4 = 0, n5 = 0;
        for (u32 p = o + 12; p + 8 <= end;) {
            u32 bs = le_u32(b + p);
            if (!bs) break;
            if (bs < 8 || p + bs > end) break;
            u32 bt = le_u32(b + p + 4), pl = bs - 8;
            const u8 *pay = b + p + 8;
            if (bt == 3 && pl >= 4) kind = pay;
            else if (bt == 7) v7 = pay, n7 = pl;
            else if (bt == 4) r4 = pay, n4 = pl / 4;
            else if (bt == 5) r5 = pay, n5 = pl / 4;
            p += bs;
        }
        o = end;
        u32 k = kind ? le_u32(kind) : 0;
        if (k != 1 && k != 2) {
            if (k != 3) out->other++;
            continue;
        }
        s32 src = -1, tgt = -1;
        if (k == 2) {   // orient: the source among the references, the target in block 5
            src = r4 ? nhb_ref(r4, n4 > 8 ? 8 : n4, 1) : -1;
            tgt = r5 ? nhb_ref(r5, n5, 1) : -1;
        } else if (r4 && n4 >= 2) {   // aim: the target, the bone aimed at, the up bone
            u32 a = le_u32(r4), b2 = le_u32(r4 + 4);
            if (a >> 16 == 1 && b2 >> 16 == 1) tgt = (s32)(a & 0xFFFF), src = (s32)(b2 & 0xFFFF);
        }
        if (src < 0 || tgt < 0 || (u32)src >= nnodes || (u32)tgt >= nnodes || !v7 || n7 < 28) {
            out->other++;
            continue;
        }
        Sm4shNhbCon *c = &out->c[out->n++];
        c->source_id = le_u32(b + ids + 4 * (u32)src);
        c->target_id = le_u32(b + ids + 4 * (u32)tgt);
        c->aim = k == 1;
        c->type = le_u32(v7);
        for (int q = 0; q < 3; q++) c->axes[q] = k == 1 ? (f32)(q == 0) : le_f32(v7 + 16 + 4 * q);
    }
    return true;
}

void sm4sh_nhb_free(Sm4shNhb *h)
{
    free(h->c);
    memset(h, 0, sizeof *h);
}
