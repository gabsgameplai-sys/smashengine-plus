// ult_mdl.c — see ult_mdl.h. Render-side; every read is bounds-checked against the file.
#include "ult_mdl.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static u16 le16(const u8 *p) { return (u16)(p[0] | p[1] << 8); }
static u32 le32(const u8 *p) { return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }
static u64 le64(const u8 *p) { return (u64)le32(p) | (u64)le32(p + 4) << 32; }
static f32 lef(const u8 *p) { u32 u = le32(p); f32 f; memcpy(&f, &u, 4); return f; }

typedef struct Ss { const u8 *d; u32 size; bool bad; } Ss;

static bool need(Ss *s, u64 at, u64 n)
{
    if (at + n > s->size) { s->bad = true; return false; }
    return true;
}

static u32 ptr(Ss *s, u32 at)
{
    if (!need(s, at, 8)) return 0;
    u64 v = le64(s->d + at);
    if (!v) return 0;
    if (at + v >= s->size) { s->bad = true; return 0; }
    return (u32)(at + v);
}

static u32 arr(Ss *s, u32 at, u32 elem, u32 *count)
{
    *count = 0;
    if (!need(s, at, 16)) return 0;
    u32 p = ptr(s, at);
    u64 n = le64(s->d + at + 8);
    if (!p || !n) return 0;
    if (n > (s->size - p) / (elem ? elem : 1)) { s->bad = true; return 0; }
    *count = (u32)n;
    return p;
}

// A string pointer into the file (NUL-terminated within it), "" when null or bad.
static const char *str(Ss *s, u32 at)
{
    u32 p = ptr(s, at);
    if (!p) return "";
    if (!memchr(s->d + p, 0, s->size - p)) { s->bad = true; return ""; }
    return (const char *)s->d + p;
}

bool ult_ssbh_check(const u8 *d, u32 size, const char *magic, u16 *major, u16 *minor)
{
    if (size < 0x20 || memcmp(d, "HBSS", 4) || memcmp(d + 0x10, magic, 4)) return false;
    *major = le16(d + 0x14);
    *minor = le16(d + 0x16);
    return true;
}

// --- stage lighting ----------------------------------------------------------------------------------

bool ult_lightset_parse(const u8 *d, u32 size, UltLightSet *out) { return ult_lightset_parse_at(d, size, 0, out); }

bool ult_lightset_parse_at(const u8 *d, u32 size, u32 frame, UltLightSet *out)
{
    memset(out, 0, sizeof *out);
    out->rim[0] = out->rim[1] = out->rim[2] = out->rim[3] = 1.0F;
    u16 ma, mi;
    if (!ult_ssbh_check(d, size, "MINA", &ma, &mi) || ma != 2) return false;
    Ss s = { d, size, false };
    u32 ng, groups = arr(&s, 0x28, 24, &ng);
    u32 bsize, buf = arr(&s, 0x38, 1, &bsize);
    f32 cf0 = 1.0F, cv0[3] = { 1, 1, 1 }, q[4] = { 0, 0, 0, 1 }, sq[4] = { 0, 0, 0, 1 };
    int sky_have = 0, stg_have = 0, fog_have = 0;
    f32 sf0 = 1.0F, sv0[3] = { 1, 1, 1 }, stq[4] = { 0, 0, 0, 1 };
    for (u32 g = 0; g < ng && !s.bad; g++) {
        u32 ge = groups + 24 * g;
        if (le64(d + ge) != 1) continue;   // transform group
        u32 nn, nodes = arr(&s, ge + 8, 24, &nn);
        for (u32 n = 0; n < nn && !s.bad; n++) {
            u32 ne = nodes + 24 * n;
            const char *node = str(&s, ne);
            bool chr = !strcmp(node, "LightChr"), scene = !strcmp(node, "sceneAttributesForShaderFX"), stg = !strcmp(node, "LightStg0");
            if (!chr && !scene && !stg) continue;
            u32 nt, tracks = arr(&s, ne + 8, 32, &nt);
            for (u32 t = 0; t < nt && !s.bad; t++) {
                u32 te = tracks + 32 * t;
                const char *tn = str(&s, te);
                u8 type = d[te + 8], comp = d[te + 9];
                u32 off = le32(d + te + 20);
                u64 tsz = le64(d + te + 24);
                if (comp == 4 || (u64)off + tsz > bsize) continue;   // (compressed tracks: not read)
                const u8 *v = d + buf + off;
                {   // one value per frame: the asked frame's (or the last)
                    const u64 el = type == 1 ? 44 : type == 9 ? 16 : type == 3 ? 4 : 0;
                    if (el && tsz >= el) {
                        const u64 nfr = tsz / el;
                        if (nfr > out->frames) out->frames = (u32)nfr;
                        v += el * (frame < nfr ? frame : nfr - 1);
                        tsz = el;
                    }
                }
                if ((scene && getenv("SM_ULT_SCENELOG")) && tsz >= 4) { fprintf(stderr, "SCENE %s.%s type %u", node, tn, type); for (u64 k = 0; k < tsz / 4 && k < 4; k++) fprintf(stderr, " %.5f", lef(v + 4 * k)); fprintf(stderr, "\n"); }
                if (stg && type == 3 && !strcmp(tn, "CustomFloat0") && tsz >= 4) sf0 = lef(v), stg_have |= 1;
                else if (stg && type == 9 && !strcmp(tn, "CustomVector0") && tsz >= 16) for (int k = 0; k < 3; k++) sv0[k] = lef(v + 4 * k);
                else if (stg && type == 1 && !strcmp(tn, "Transform") && tsz >= 44) {
                    for (int k = 0; k < 4; k++) stq[k] = lef(v + 12 + 4 * k);
                    stg_have |= 2;
                }
                else if (chr && type == 3 && !strcmp(tn, "CustomFloat0") && tsz >= 4) cf0 = lef(v);
                else if (chr && type == 9 && !strcmp(tn, "CustomVector0") && tsz >= 16) for (int k = 0; k < 3; k++) cv0[k] = lef(v + 4 * k);
                else if (chr && type == 1 && !strcmp(tn, "Transform") && tsz >= 44) {
                    for (int k = 0; k < 4; k++) q[k] = lef(v + 12 + 4 * k);
                    out->chr = true;
                } else if (scene && type == 9 && !strcmp(tn, "CustomVector8") && tsz >= 16) for (int k = 0; k < 4; k++) out->rim[k] = lef(v + 4 * k);
                else if (scene && type == 9 && !strcmp(tn, "CustomVector2") && tsz >= 16) for (int k = 0; k < 3; k++) out->sky_glow[k] = lef(v + 4 * k), sky_have |= 1;
                else if (scene && type == 9 && !strcmp(tn, "CustomVector1") && tsz >= 16) for (int k = 0; k < 3; k++) out->fog_col[k] = lef(v + 4 * k), fog_have |= 1;
                else if (scene && type == 9 && !strcmp(tn, "CustomVector13") && tsz >= 16) out->fog_near = lef(v), out->fog_far = lef(v + 4), out->fog_max = lef(v + 8), out->fog_b = lef(v + 12), fog_have |= 2;
                else if (scene && type == 9 && !strcmp(tn, "CustomVector3") && tsz >= 16) for (int k = 0; k < 4; k++) sq[k] = lef(v + 4 * k), sky_have |= 2;
                else if (scene && type == 9 && !strcmp(tn, "CustomVector10") && tsz >= 16) out->sky_exp = lef(v + 8), sky_have |= 4;
            }
        }
    }
    if (s.bad || !out->chr) return false;
    // rotate +z by the quaternion (x, y, z, w): the matrix's third column
    f32 x = q[0], y = q[1], z = q[2], w = q[3];
    out->chr_dir[0] = 2.0F * (x * z + w * y), out->chr_dir[1] = 2.0F * (y * z - w * x), out->chr_dir[2] = 1.0F - 2.0F * (x * x + y * y);
    for (int k = 0; k < 3; k++) out->chr_col[k] = cv0[k] * cf0;
    out->chr_str = cf0, out->stg_str = sf0;
    if (stg_have == 3) {   // LightStg0: the stage's own sun (the baked materials' direct light), the direction toward it
        out->stg = true;
        out->stg_dir[0] = 2.0F * (stq[0] * stq[2] + stq[3] * stq[1]), out->stg_dir[1] = 2.0F * (stq[1] * stq[2] - stq[3] * stq[0]);
        out->stg_dir[2] = 1.0F - 2.0F * (stq[0] * stq[0] + stq[1] * stq[1]);
        for (int k = 0; k < 3; k++) out->stg_col[k] = sv0[k] * sf0;
    }
    out->fog = fog_have == 3;
    if (sky_have == 7) {   // the sun: the dumped shader's c10[184..186] is minus the rotation of +z
        out->sky = true;
        out->sky_sun[0] = -2.0F * (sq[0] * sq[2] + sq[3] * sq[1]);
        out->sky_sun[1] = -2.0F * (sq[1] * sq[2] - sq[3] * sq[0]);
        out->sky_sun[2] = -(1.0F - 2.0F * (sq[0] * sq[0] + sq[1] * sq[1]));
    }
    return true;
}

bool ult_shpc_sample(const u8 *d, u32 size, f32 x, f32 y, f32 out[3][4])
{
    memset(out, 0, sizeof(f32) * 12);
    if (size < 0xF0 || memcmp(d, "SHAN", 4)) return false;
    u32 nx = le32(d + 0xA4), ny = le32(d + 0xA8), nz = le32(d + 0xAC), nc = le32(d + 0xE0), cnt = le32(d + 0xEC);
    f32 sx = lef(d + 0xB0), sy = lef(d + 0xB4), mx = lef(d + 0xC8), my = lef(d + 0xCC), lo = lef(d + 0xE4), sc = lef(d + 0xE8);
    if (!nx || !ny || !nz || nx > 256 || ny > 256 || nc != 12 || (u64)nx * ny * nz != cnt || sx <= 0.0F || sy <= 0.0F) return false;
    u32 base = (0xF0 + 2 * cnt + 3) & ~3u;
    f32 fx = (x - mx) / sx, fy = (y - my) / sy;
    fx = fx < 0.0F ? 0.0F : fx > (f32)(nx - 1) ? (f32)(nx - 1) : fx;
    fy = fy < 0.0F ? 0.0F : fy > (f32)(ny - 1) ? (f32)(ny - 1) : fy;
    u32 x0 = (u32)fx, y0 = (u32)fy, x1 = x0 + 1 < nx ? x0 + 1 : x0, y1 = y0 + 1 < ny ? y0 + 1 : y0;
    f32 tx = fx - (f32)x0, ty = fy - (f32)y0, wsum = 0.0F;
    const u32 cx[4] = { x0, x1, x0, x1 }, cy[4] = { y0, y0, y1, y1 };
    const f32 cw[4] = { (1 - tx) * (1 - ty), tx * (1 - ty), (1 - tx) * ty, tx * ty };
    for (int k = 0; k < 4; k++) {
        u32 cell = cy[k] * nx + cx[k];
        if (0xF0 + 2 * cell + 2 > size) return false;
        u32 pi = le16(d + 0xF0 + 2 * cell);
        if ((u64)base + 12 * (pi + 1) > size) return false;
        const u8 *b = d + base + 12 * pi;
        f32 c[12];
        for (int j = 0; j < 12; j++) c[j] = lo + sc * (f32)b[j];
        if (c[0] + c[4] + c[8] <= 0.05F) continue;   // a probe inside the geometry (black): left out
        for (int ch = 0; ch < 3; ch++) {
            const f32 *v = c + 4 * ch;
            out[ch][0] += cw[k] * -v[3], out[ch][1] += cw[k] * -v[1], out[ch][2] += cw[k] * v[2], out[ch][3] += cw[k] * v[0];
        }
        wsum += cw[k];
    }
    if (wsum <= 1e-4F) return false;
    for (int ch = 0; ch < 3; ch++)
        for (int j = 0; j < 4; j++) out[ch][j] /= wsum;
    return true;
}

u32 ult_shan_keys(const u8 *d, u32 size, f32 *t, f32 (*c)[12], u32 cap)
{
    if (size < 0x90 || memcmp(d, "SHAN", 4)) return 0;
    const u32 n = le32(d + 8);
    if (!n || n > cap || 0x80 + 8 * n > size) return 0;
    for (u32 k = 0; k < n; k++) {
        const u32 b = le32(d + 0x80 + 4 * n + 4 * k);
        if ((u64)b + 0x60 > size || memcmp(d + b, "TPCB", 4) || le32(d + b + 0x50) != 12) return 0;
        const u32 cnt = le32(d + b + 0x5C);
        const f32 lo = lef(d + b + 0x54), sc = lef(d + b + 0x58);
        const u32 base = (b + 0x60 + 2 * cnt + 3) & ~3u;
        if (!cnt || (u64)base + 12 > size) return 0;
        t[k] = (f32)le32(d + 0x80 + 4 * k);
        for (int ch = 0; ch < 3; ch++) {   // the stored (L0, L1 y, z, x) -> irradiance / pi in the vertex shader's order (x, y, z, constant)
            const u8 *v = d + base + 4 * ch;
            c[k][4 * ch + 0] = 0.325735F * (lo + sc * (f32)v[3]);
            c[k][4 * ch + 1] = 0.325735F * (lo + sc * (f32)v[1]);
            c[k][4 * ch + 2] = 0.325735F * (lo + sc * (f32)v[2]);
            c[k][4 * ch + 3] = 0.282095F * (lo + sc * (f32)v[0]);
        }
    }
    return n;
}

bool ult_lut_decode(const u8 *d, u32 size, u8 *rgb_out)
{
    if (size != 16384 + 0xB0 || memcmp(d + size - 8, " XET", 4)) return false;   // the payload, then the footer
    for (u32 z = 0; z < 16; z++)
        for (u32 y = 0; y < 16; y++)
            for (u32 x = 0; x < 16; x++) {
                u32 xb = x * 4;
                u32 a = (y / 8) * (16 * 512) + z * 512 + ((xb % 64) / 32) * 256 + ((y % 8) / 2) * 64 + ((xb % 32) / 16) * 32 +
                        (y % 2) * 16 + (xb % 16);
                u8 *o = rgb_out + ((z * 16 + y) * 16 + x) * 3;
                o[0] = d[a], o[1] = d[a + 1], o[2] = d[a + 2];
            }
    return true;
}

// --- MODL -------------------------------------------------------------------------------------------

bool ult_modl_parse(const u8 *d, u32 size, UltModl *out, char *err, size_t errlen)
{
    memset(out, 0, sizeof *out);
    u16 ma, mi;
    if (!ult_ssbh_check(d, size, "LDOM", &ma, &mi) || ma != 1 || mi != 7) {
        snprintf(err, errlen, "not a MODL 1.7");
        return false;
    }
    Ss s = { d, size, false };
    const u32 b = 0x18;
    out->skel = str(&s, b + 8);
    u32 nm, mp = arr(&s, b + 16, 8, &nm);
    for (u32 i = 0; i < nm && i < 4; i++) out->matl[out->nmatl++] = str(&s, mp + 8 * i);
    out->mesh = str(&s, b + 40);
    u32 ne, ep = arr(&s, b + 48, 24, &ne);
    out->e = calloc(ne ? ne : 1, sizeof *out->e);
    for (u32 i = 0; i < ne && !s.bad; i++) {
        u32 e = ep + 24 * i;
        out->e[i].mesh = str(&s, e);
        out->e[i].sub = (u32)le64(d + e + 8);
        out->e[i].mat = str(&s, e + 16);
    }
    out->n = ne;
    if (s.bad) {
        snprintf(err, errlen, "bad MODL pointers");
        ult_modl_free(out);
        return false;
    }
    return true;
}

void ult_modl_free(UltModl *m)
{
    free(m->e);
    memset(m, 0, sizeof *m);
}

// --- MESH -------------------------------------------------------------------------------------------

#define BOUNDS 100   // bounding sphere (16) + box (24) + oriented box (60)

bool ult_mesh_parse(const u8 *d, u32 size, UltMesh *out, char *err, size_t errlen)
{
    memset(out, 0, sizeof *out);
    u16 ma, mi;
    if (!ult_ssbh_check(d, size, "HSEM", &ma, &mi) || ma != 1 || mi != 10) {
        snprintf(err, errlen, "not a MESH 1.10 (%u.%u)", ma, mi);
        return false;
    }
    Ss s = { d, size, false };
    u32 at = 0x18 + 8 + BOUNDS + 4;
    u32 no, op = arr(&s, at, 208, &no);
    at += 16 + 16 + 8;   // objects, buffer sizes, index size
    u32 nvb, vbp = arr(&s, at, 16, &nvb);
    at += 16;
    u32 ibn = 0, ibp = arr(&s, at, 1, &ibn);
    at += 16;
    u32 nrg, rgp = arr(&s, at, 40, &nrg);
    if (s.bad) {
        snprintf(err, errlen, "bad MESH header");
        return false;
    }
    out->ib = d + ibp;
    out->ibsize = ibn;
    for (u32 i = 0; i < nvb && i < 4; i++) {
        u32 n, p = arr(&s, vbp + 16 * i, 1, &n);
        out->vb[i] = d + p;
        out->vbsize[i] = n;
    }
    out->nvb = nvb < 4 ? nvb : 4;
    out->nrig = nrg;
    out->rig = calloc(nrg ? nrg : 1, sizeof *out->rig);
    for (u32 r = 0; r < nrg && !s.bad; r++) {
        u32 g = rgp + 40 * r;
        UltMeshRig *rg = &out->rig[r];
        rg->name = str(&s, g);
        rg->sub = (u32)le64(d + g + 8);
        u32 nb, bp = arr(&s, g + 24, 24, &nb);
        rg->bone = calloc(nb ? nb : 1, sizeof *rg->bone);
        rg->nbones = nb;
        for (u32 k = 0; k < nb && !s.bad; k++) {
            u32 bb = bp + 24 * k, nw;
            rg->bone[k].bone = str(&s, bb);
            u32 wp = arr(&s, bb + 8, 1, &nw);
            rg->bone[k].w = d + wp;
            rg->bone[k].nw = nw / 6;
        }
    }
    out->nobj = no;
    out->obj = calloc(no ? no : 1, sizeof *out->obj);
    for (u32 i = 0; i < no && !s.bad; i++) {
        u32 o = op + 208 * i;
        UltMeshObj *m = &out->obj[i];
        m->name = str(&s, o);
        m->sub = (u32)le64(d + o + 8);
        m->parent = str(&s, o + 16);
        m->nverts = le32(d + o + 24);
        m->nidx = le32(d + o + 28);
        for (int k = 0; k < 4; k++) m->boff[k] = le32(d + o + 36 + 4 * k), m->stride[k] = le32(d + o + 52 + 4 * k);
        m->idx_off = le32(d + o + 68);
        m->idx32 = le32(d + o + 76);
        m->skinned = le32(d + o + 80);
        m->sort_bias = (s32)le32(d + o + 84);
        m->no_zwrite = d[o + 88];
        m->no_ztest = d[o + 89];
        u32 na, ap = arr(&s, o + 92 + BOUNDS, 48, &na);
        for (u32 k = 0; k < na && m->nattr < 16 && !s.bad; k++) {
            u32 a = ap + 48 * k;
            UltMeshAttr *t = &m->attr[m->nattr++];
            t->usage = le32(d + a);
            t->type = le32(d + a + 4);
            t->buf = le32(d + a + 8);
            t->off = le32(d + a + 12);
            u32 nn, np = arr(&s, a + 32, 8, &nn);
            t->name = nn ? str(&s, np) : str(&s, a + 24);
        }
        m->rig = -1;
        for (u32 r = 0; r < nrg; r++)
            if (out->rig[r].sub == m->sub && out->rig[r].nbones && !strcmp(out->rig[r].name, m->name)) { m->rig = (s32)r; break; }
    }
    if (s.bad) {
        snprintf(err, errlen, "bad MESH object/rigging arrays");
        ult_mesh_free(out);
        return false;
    }
    return true;
}

void ult_mesh_free(UltMesh *m)
{
    for (u32 r = 0; m->rig && r < m->nrig; r++) free(m->rig[r].bone);
    free(m->rig);
    free(m->obj);
    memset(m, 0, sizeof *m);
}

static f32 half(u16 h)
{
    u32 sgn = (u32)(h >> 15) << 31, e = (h >> 10) & 0x1F, m = h & 0x3FF, bits;
    if (e == 0) {
        if (!m) bits = sgn;
        else {   // subnormal: normalise
            e = 127 - 15 + 1;
            while (!(m & 0x400)) m <<= 1, e--;
            bits = sgn | e << 23 | (m & 0x3FF) << 13;
        }
    } else if (e == 31) {
        bits = sgn | 0xFFu << 23 | m << 13;
    } else {
        bits = sgn | (e + 127 - 15) << 23 | m << 13;
    }
    f32 f;
    memcpy(&f, &bits, 4);
    return f;
}

bool ult_mesh_attr(const UltMesh *m, const UltMeshObj *o, const UltMeshAttr *a, u32 v, f32 out[4])
{
    out[0] = out[1] = out[2] = 0.0F, out[3] = 1.0F;
    if (a->buf >= m->nvb || v >= o->nverts) return false;
    static const u8 kSize[9] = { 12, 0, 4, 0, 16, 8, 0, 8, 4 };
    if (a->type > 8 || !kSize[a->type]) return false;
    u64 at = (u64)o->boff[a->buf] + a->off + (u64)v * o->stride[a->buf];
    if (at + kSize[a->type] > m->vbsize[a->buf]) return false;
    const u8 *p = m->vb[a->buf] + at;
    switch (a->type) {
    case ULT_DT_F3: for (int k = 0; k < 3; k++) out[k] = lef(p + 4 * k); break;
    case ULT_DT_F4: for (int k = 0; k < 4; k++) out[k] = lef(p + 4 * k); break;
    case ULT_DT_F2: for (int k = 0; k < 2; k++) out[k] = lef(p + 4 * k); break;
    case ULT_DT_H4: for (int k = 0; k < 4; k++) out[k] = half(le16(p + 2 * k)); break;
    case ULT_DT_H2: for (int k = 0; k < 2; k++) out[k] = half(le16(p + 2 * k)); break;
    case ULT_DT_B4: for (int k = 0; k < 4; k++) out[k] = (f32)p[k] / 255.0F; break;
    default: return false;
    }
    return true;
}

const UltMeshAttr *ult_mesh_find_attr(const UltMeshObj *o, u32 usage, const char *name)
{
    for (u32 i = 0; i < o->nattr; i++)
        if (o->attr[i].usage == usage && (!name || !strcmp(o->attr[i].name, name))) return &o->attr[i];
    return NULL;
}

// --- MATL -------------------------------------------------------------------------------------------

bool ult_matl_parse(const u8 *d, u32 size, UltMatl *out, char *err, size_t errlen)
{
    memset(out, 0, sizeof *out);
    u16 ma, mi;
    if (!ult_ssbh_check(d, size, "LTAM", &ma, &mi) || ma != 1 || (mi != 6 && mi != 5)) {
        snprintf(err, errlen, "not a MATL 1.5/1.6");
        return false;
    }
    Ss s = { d, size, false };
    u32 ne, ep = arr(&s, 0x18, 32, &ne);
    out->m = calloc(ne ? ne : 1, sizeof *out->m);
    out->n = ne;
    for (u32 i = 0; i < ne && !s.bad; i++) {
        u32 e = ep + 32 * i;
        UltMatl1 *m = &out->m[i];
        m->label = str(&s, e);
        m->shader = str(&s, e + 24);
        m->cull = 0;
        u32 na, ap = arr(&s, e + 8, 24, &na);
        for (u32 k = 0; k < na && !s.bad; k++) {
            u32 a = ap + 24 * k;
            u32 id = (u32)le64(d + a);
            u32 vp = ptr(&s, a + 8);
            u32 ty = (u32)le64(d + a + 16);
            if (!vp) continue;
            s32 tex = id >= 92 && id <= 107 ? (s32)(id - 92) : id == 307 ? 16 : -1;
            s32 smp = id >= 108 && id <= 123 ? (s32)(id - 108) : -1;
            s32 vec = id >= 152 && id <= 171 ? (s32)(id - 152) : id >= 315 && id <= 342 ? (s32)(id - 315 + 20) : -1;
            s32 bo = id >= 232 && id <= 244 ? (s32)(id - 232) : -1;
            s32 fl = id >= 192 && id <= 211 ? (s32)(id - 192) : -1;
            if (ty == 11 && tex >= 0) {
                m->tex[tex] = str(&s, vp);
            } else if (ty == 14 && smp >= 0 && need(&s, vp, 24)) {
                m->smp[smp].wrap_s = (u8)le32(d + vp), m->smp[smp].wrap_t = (u8)le32(d + vp + 4);
                m->smp[smp].min = (u8)le32(d + vp + 12), m->smp[smp].mag = (u8)le32(d + vp + 16);
                if (need(&s, vp, 56)) {   // filtering, border colour (4 f32), 2 u32, lod bias, max anisotropy
                    m->smp[smp].filtering = (u8)le32(d + vp + 20);
                    m->smp[smp].lod_bias = lef(d + vp + 48);
                    m->smp[smp].aniso = (u8)le32(d + vp + 52);
                }
                if (getenv("SM_ULT_SMPLOG"))
                    fprintf(stderr, "SMP %s Sampler%d wrap %u %u min %u mag %u filt %u bias %g aniso %u\n", m->label, smp, m->smp[smp].wrap_s,
                            m->smp[smp].wrap_t, m->smp[smp].min, m->smp[smp].mag, m->smp[smp].filtering, (double)m->smp[smp].lod_bias, m->smp[smp].aniso);
            } else if (ty == 5 && vec >= 0 && need(&s, vp, 16)) {
                for (int c = 0; c < 4; c++) m->vec[vec][c] = lef(d + vp + 4 * c);
                m->has_vec |= 1ull << vec;
            } else if (ty == 2 && bo >= 0 && need(&s, vp, 4)) {
                m->bools[bo] = (u8)(le32(d + vp) != 0);
                m->has_bool |= 1ull << bo;
            } else if (ty == 1 && fl >= 0 && need(&s, vp, 4)) {
                m->floats[fl] = lef(d + vp);
                m->has_float |= 1ull << fl;
            } else if (ty == 17 && id == 280 && need(&s, vp, 28)) {
                for (int c = 0; c < 7; c++) m->blend[c] = le32(d + vp + 4 * c);
                m->has_blend = true;
            } else if (ty == 18 && id == 291 && need(&s, vp, 8)) {
                m->cull = le32(d + vp + (mi == 6 ? 4 : 0));
                m->has_raster = true;
            }
        }
    }
    if (s.bad) {
        snprintf(err, errlen, "bad MATL arrays");
        ult_matl_free(out);
        return false;
    }
    return true;
}

void ult_matl_free(UltMatl *m)
{
    free(m->m);
    memset(m, 0, sizeof *m);
}

const UltMatl1 *ult_matl_find(const UltMatl *m, const char *label)
{
    for (u32 i = 0; i < m->n; i++)
        if (!strcmp(m->m[i].label, label)) return &m->m[i];
    return NULL;
}

// --- MESHEX -----------------------------------------------------------------------------------------

bool ult_meshex_draw_flags(const u8 *d, u32 size, u32 n, u8 *draw)
{
    if (size < 0x34) return false;
    u32 count = le32(d + 8);
    u64 flags = le64(d + 0x28);
    if (count != n || flags + 2ull * n > size) return false;
    for (u32 i = 0; i < n; i++) draw[i] = (u8)(le16(d + flags + 2 * i) & 1);
    return true;
}

// --- visibility tracks --------------------------------------------------------------------------------

bool ult_vis_parse(const u8 *d, u32 size, UltVisAnim *out, char *err, size_t errlen)
{
    memset(out, 0, sizeof *out);
    u16 ma, mi;
    if (!ult_ssbh_check(d, size, "MINA", &ma, &mi) || ma != 2) {
        snprintf(err, errlen, "not a 2.x animation");
        return false;
    }
    Ss s = { d, size, false };
    out->final_frame = lef(d + 0x18);
    u32 ng, groups = arr(&s, 0x28, 24, &ng);
    u32 bsize, buf = arr(&s, 0x38, 1, &bsize);
    u32 cap = 0;
    for (u32 g = 0; g < ng && !s.bad; g++) {
        u32 ge = groups + 24 * g;
        if (le64(d + ge) != 2) continue;   // visibility
        u32 nn, nodes = arr(&s, ge + 8, 24, &nn);
        for (u32 n = 0; n < nn && !s.bad; n++) {
            u32 ne = nodes + 24 * n;
            const char *node = str(&s, ne);
            u32 nt, tracks = arr(&s, ne + 8, 32, &nt);
            if (!nt) continue;
            u32 te = tracks;   // the first track (a node carries one visibility track)
            u8 comp = d[te + 9];
            u32 frames = le32(d + te + 12), off = le32(d + te + 20);
            u64 tsz = le64(d + te + 24);
            if (!frames || frames > 100000 || (u64)off + tsz > bsize) { s.bad = true; break; }
            const u8 *td = d + buf + off;
            u8 *v = calloc(frames, 1);
            if (comp == 4) {
                // compressed: header, 16 bytes of (unused) compression, default, bit stream
                if (tsz < 16) { free(v); s.bad = true; break; }
                u32 bits = le16(td + 6), data = le32(td + 8), cnt = le32(td + 12);
                u8 dflt = le16(td + 4) < tsz ? td[le16(td + 4)] : 0;
                if (cnt < frames) frames = cnt ? cnt : frames;
                for (u32 f = 0; f < frames; f++) {
                    if (!bits) { v[f] = dflt != 0; continue; }
                    u64 bit = (u64)f * bits;
                    u64 byte = data + bit / 8;
                    v[f] = byte < tsz ? (td[byte] >> (bit % 8)) & 1 : 0;
                }
            } else {
                for (u32 f = 0; f < frames; f++) v[f] = f < tsz ? td[f] != 0 : (tsz ? td[tsz - 1] != 0 : 1);
            }
            if (out->n == cap) out->t = realloc(out->t, sizeof *out->t * (cap = cap ? cap * 2 : 32));
            UltVisTrack *t = &out->t[out->n++];
            snprintf(t->node, sizeof t->node, "%s", node);
            t->frames = frames;
            t->v = v;
        }
    }
    if (s.bad) {
        snprintf(err, errlen, "bad visibility group");
        ult_vis_free(out);
        return false;
    }
    return true;
}

void ult_vis_free(UltVisAnim *a)
{
    for (u32 i = 0; i < a->n; i++) free(a->t[i].v);
    free(a->t);
    memset(a, 0, sizeof *a);
}

bool ult_vis_at(const UltVisTrack *t, f32 frame)
{
    if (!t->frames) return true;
    u32 f = frame <= 0.0F ? 0 : (u32)frame;
    if (f >= t->frames) f = t->frames - 1;
    return t->v[f] != 0;
}

// --- material tracks ----------------------------------------------------------------------------------

bool ult_matanim_parse(const u8 *d, u32 size, UltMatAnim *out, char *err, size_t errlen)
{
    return ult_matanim_parse_vec(d, size, -1, out, err, errlen);
}

bool ult_matanim_parse_vec(const u8 *d, u32 size, s32 only, UltMatAnim *out, char *err, size_t errlen)
{
    memset(out, 0, sizeof *out);
    u16 ma, mi;
    if (!ult_ssbh_check(d, size, "MINA", &ma, &mi) || ma != 2) {
        snprintf(err, errlen, "not a 2.x animation");
        return false;
    }
    Ss s = { d, size, false };
    out->final_frame = lef(d + 0x18);
    u32 ng, groups = arr(&s, 0x28, 24, &ng);
    u32 bsize, buf = arr(&s, 0x38, 1, &bsize);
    u32 cap = 0;
    for (u32 g = 0; g < ng && !s.bad; g++) {
        u32 ge = groups + 24 * g;
        if (le64(d + ge) != 4) continue;   // material
        u32 nn, nodes = arr(&s, ge + 8, 24, &nn);
        for (u32 n = 0; n < nn && !s.bad; n++) {
            u32 ne = nodes + 24 * n;
            const char *node = str(&s, ne);
            u32 nt, tracks = arr(&s, ne + 8, 32, &nt);
            for (u32 t = 0; t < nt && !s.bad; t++) {
                u32 te = tracks + 32 * t;
                const char *tn = str(&s, te);
                if (s.bad) break;
                u8 comp = d[te + 9];
                u32 frames = le32(d + te + 12), off = le32(d + te + 20);
                u64 tsz = le64(d + te + 24);
                if (frames > 100000 || (u64)off + tsz > bsize) continue;
                const u8 *td = d + buf + off;
                // (ULT_MATANIM_SHADE: CustomBoolean1 / 3 too, as vec 1001 / 1003 with 0 / 1 in v[f][0]; the visibility tracks' encoding: comp 4 a bit
                //  per frame after the header's data offset, else a byte per frame)
                if (only == ULT_MATANIM_SHADE && !strncmp(tn, "CustomBoolean", 13) && (atoi(tn + 13) == 1 || atoi(tn + 13) == 3) && frames) {
                    f32 (*v)[4] = calloc(frames, sizeof *v);
                    if (comp == 4 && tsz >= 16) {
                        const u32 bits = le16(td + 6), data = le32(td + 8), cnt = le32(td + 12);
                        const u8 dflt = le16(td + 4) < tsz ? td[le16(td + 4)] : 0;
                        if (cnt && cnt < frames) frames = cnt;
                        for (u32 f = 0; f < frames; f++) {
                            const u64 bit = (u64)f * bits, byte = data + bit / 8;
                            v[f][0] = !bits ? (f32)(dflt != 0) : byte < tsz ? (f32)((td[byte] >> (bit % 8)) & 1) : 0.0F;
                        }
                    } else
                        for (u32 f = 0; f < frames; f++) v[f][0] = (f32)(f < tsz ? td[f] != 0 : tsz && td[tsz - 1] != 0);
                    if (out->n == cap) out->t = realloc(out->t, sizeof *out->t * (cap = cap ? cap * 2 : 8));
                    UltMatTrack *mt = &out->t[out->n++];
                    snprintf(mt->node, sizeof mt->node, "%s", node);
                    mt->vec = 1000u + (u32)atoi(tn + 13), mt->frames = frames, mt->v = v;
                    continue;
                }
                if (strncmp(tn, "CustomVector", 12)) continue;
                const s32 vec = atoi(tn + 12);
                if (only == ULT_MATANIM_SHADE ? (vec != 11 && vec != 30) || !frames : only >= 0 ? vec != only || !frames : frames <= 1) continue;
                f32 (*v)[4] = calloc(frames, sizeof *v);
                if (frames == 1 && comp == 5 && tsz >= 16) {   // (a constant: the motion's own value, kept when one vector is asked for)
                    for (u32 c = 0; c < 4; c++) v[0][c] = lef(td + 4 * c);
                } else if (comp == 4 && tsz >= 80) {
                    u32 bits = le16(td + 6), data = le32(td + 8), cnt = le32(td + 12);
                    if (cnt < frames) frames = cnt;
                    for (u32 f = 0; f < frames; f++) {
                        u64 pos = (u64)f * bits;
                        for (u32 c = 0; c < 4; c++) {
                            f32 mn = lef(td + 16 + 16 * c), mx = lef(td + 20 + 16 * c);
                            u32 nb = le32(td + 24 + 16 * c);
                            u64 val = 0;
                            for (u32 b = 0; b < nb && b < 32; b++) {
                                u64 p = pos + b, at = (u64)data + p / 8;
                                if (at < tsz) val |= (u64)((td[at] >> (p % 8)) & 1) << b;
                            }
                            pos += nb;
                            v[f][c] = nb ? (f32)((f64)mn + ((f64)mx - (f64)mn) * (f64)val / (f64)((1ull << nb) - 1)) : mn;
                        }
                    }
                } else if (comp == 1 && tsz >= (u64)frames * 16) {
                    for (u32 f = 0; f < frames; f++)
                        for (u32 c = 0; c < 4; c++) v[f][c] = lef(td + 16 * f + 4 * c);
                } else {
                    free(v);
                    continue;
                }
                if (out->n == cap) out->t = realloc(out->t, sizeof *out->t * (cap = cap ? cap * 2 : 8));
                UltMatTrack *mt = &out->t[out->n++];
                snprintf(mt->node, sizeof mt->node, "%s", node);
                mt->vec = (u32)vec;
                mt->frames = frames;
                mt->v = v;
            }
        }
    }
    if (s.bad) {
        snprintf(err, errlen, "bad material group");
        ult_matanim_free(out);
        return false;
    }
    return true;
}

void ult_matanim_free(UltMatAnim *a)
{
    for (u32 i = 0; i < a->n; i++) free(a->t[i].v);
    free(a->t);
    memset(a, 0, sizeof *a);
}

void ult_matanim_at(const UltMatTrack *t, f32 frame, f32 out[4])
{
    u32 f = frame <= 0.0F ? 0 : (u32)frame;
    f %= t->frames ? t->frames : 1;
    memcpy(out, t->v[f], 4 * sizeof(f32));
}

// --- HLPB ---------------------------------------------------------------------------------------------

bool ult_hlpb_parse(const u8 *d, u32 size, UltHlpb *out)
{
    memset(out, 0, sizeof *out);
    u16 ma, mi;
    if (!ult_ssbh_check(d, size, "BPLH", &ma, &mi) || ma != 1 || mi != 1) return false;
    Ss s = { d, size, false };
    const u32 b = 0x18;
    u32 na, ap = arr(&s, b, 144, &na), no, op = arr(&s, b + 16, 112, &no);
    if (s.bad) return false;
    out->c = calloc(na + no ? na + no : 1, sizeof *out->c);
    for (u32 i = 0; i < na && !s.bad; i++) {
        u32 e = ap + 144 * i;
        UltHlpbCon *c = &out->c[out->n++];
        c->aim = 1;
        c->source = str(&s, e + 8);    // aim bone 1: the bone aimed at
        c->target = str(&s, e + 40);   // target bone 1: the bone turned
        for (int k = 0; k < 3; k++) c->v[k] = lef(d + e + 64 + 4 * k);
    }
    for (u32 i = 0; i < no && !s.bad; i++) {
        u32 e = op + 112 * i;
        UltHlpbCon *c = &out->c[out->n++];
        c->source = str(&s, e + 24);
        c->target = str(&s, e + 32);
        for (int k = 0; k < 3; k++) c->v[k] = lef(d + e + 44 + 4 * k);
    }
    if (s.bad) {
        ult_hlpb_free(out);
        return false;
    }
    return true;
}

void ult_hlpb_free(UltHlpb *h)
{
    free(h->c);
    memset(h, 0, sizeof *h);
}
