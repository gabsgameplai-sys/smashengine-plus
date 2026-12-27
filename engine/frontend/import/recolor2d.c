// recolor2d.c — the theme costume's 2D art (recolor2d.h; FRONTEND §3.18). Presentation code: libm is fine here.
#include "recolor2d.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define RC2_MAGIC 0x4D324352u   // "RC2M"
#define PI_F 3.14159265F

// --- OKLab ------------------------------------------------------------------------------------------

static f32 srgb_to_lin(f32 c) { return c <= 0.04045F ? c / 12.92F : powf((c + 0.055F) / 1.055F, 2.4F); }
static f32 lin_to_srgb(f32 c)
{
    c = c < 0.0F ? 0.0F : c > 1.0F ? 1.0F : c;
    return c <= 0.0031308F ? c * 12.92F : 1.055F * powf(c, 1.0F / 2.4F) - 0.055F;
}

// sRGB byte -> linear, filled once per call that needs it (cheap: 256 entries).
typedef struct Lut { f32 v[256]; } Lut;
static void lut_fill(Lut *l)
{
    for (int i = 0; i < 256; i++) l->v[i] = srgb_to_lin((f32)i / 255.0F);
}

static void lin_to_oklab(f32 r, f32 g, f32 b, f32 *lab)
{
    f32 l = 0.4122214708F * r + 0.5363325363F * g + 0.0514459929F * b;
    f32 m = 0.2119034982F * r + 0.6806995451F * g + 0.1073969566F * b;
    f32 s = 0.0883024619F * r + 0.2817188376F * g + 0.6299787005F * b;
    l = cbrtf(l), m = cbrtf(m), s = cbrtf(s);
    lab[0] = 0.2104542553F * l + 0.7936177850F * m - 0.0040720468F * s;
    lab[1] = 1.9779984951F * l - 2.4285922050F * m + 0.4505937099F * s;
    lab[2] = 0.0259040371F * l + 0.7827717662F * m - 0.8086757660F * s;
}

static void oklab_to_lin(const f32 *lab, f32 *rgb)
{
    f32 l = lab[0] + 0.3963377774F * lab[1] + 0.2158037573F * lab[2];
    f32 m = lab[0] - 0.1055613458F * lab[1] - 0.0638541728F * lab[2];
    f32 s = lab[0] - 0.0894841775F * lab[1] - 1.2914855480F * lab[2];
    l = l * l * l, m = m * m * m, s = s * s * s;
    rgb[0] = 4.0767416621F * l - 3.3077115913F * m + 0.2309699292F * s;
    rgb[1] = -1.2684380046F * l + 2.6097574011F * m - 0.3413193665F * s;
    rgb[2] = -0.0041960863F * l - 0.7034186147F * m + 1.7076127010F * s;
}

static u8 to_byte(f32 v)
{
    v = v * 255.0F + 0.5F;
    return (u8)(v < 0.0F ? 0.0F : v > 255.0F ? 255.0F : v);
}

void rc2_srgb_to_oklab(const u8 rgb[3], f32 lab[3])
{
    lin_to_oklab(srgb_to_lin((f32)rgb[0] / 255.0F), srgb_to_lin((f32)rgb[1] / 255.0F), srgb_to_lin((f32)rgb[2] / 255.0F), lab);
}

void rc2_oklab_to_srgb(const f32 lab[3], u8 rgb[3])
{
    f32 l[3];
    oklab_to_lin(lab, l);
    for (int c = 0; c < 3; c++) rgb[c] = to_byte(lin_to_srgb(l[c]));
}

// Signed difference a - b of two hues (degrees), in [-180, 180).
static f32 hue_diff(f32 a, f32 b)
{
    f32 d = fmodf(a - b + 180.0F, 360.0F);
    if (d < 0.0F) d += 360.0F;
    return d - 180.0F;
}
static f32 hue_of(f32 a, f32 b)
{
    f32 h = atan2f(b, a) * (180.0F / PI_F);
    return h < 0.0F ? h + 360.0F : h;
}
static f32 wrap360(f32 h)
{
    h = fmodf(h, 360.0F);
    return h < 0.0F ? h + 360.0F : h;
}

bool rc2_parse_hex(const char *s, u8 rgb[3])
{
    if (!s || s[0] != '#' || strlen(s) != 7) return false;
    for (int i = 0; i < 3; i++) {
        int v = 0;
        for (int k = 0; k < 2; k++) {
            char ch = s[1 + 2 * i + k];
            int d = ch >= '0' && ch <= '9' ? ch - '0' : ch >= 'a' && ch <= 'f' ? ch - 'a' + 10 : ch >= 'A' && ch <= 'F' ? ch - 'A' + 10 : -1;
            if (d < 0) return false;
            v = v * 16 + d;
        }
        rgb[i] = (u8)v;
    }
    return true;
}

const char *rc2_method_name(u8 method)
{
    return method == RC2_SWAPS ? "swaps" : method == RC2_TINT ? "tint" : "none";
}

// --- learning ---------------------------------------------------------------------------------------

void rc2_model_free(Rc2Model *m)
{
    if (!m) return;
    free(m->group);
    memset(m, 0, sizeof *m);
}

// Each group's mean lightness, chroma and hue (circular) and area share in costume 0, from its OKLab.
static void group_stats(Rc2Model *m, const f32 *lab0)
{
    f64 sl[RC2_K] = { 0 }, sc[RC2_K] = { 0 }, ss[RC2_K] = { 0 }, sco[RC2_K] = { 0 };
    u32 cnt[RC2_K] = { 0 }, total = 0;
    size_t n = (size_t)m->w * m->h;
    for (size_t i = 0; i < n; i++) {
        u8 g = m->group[i];
        if (g >= RC2_K) continue;
        const f32 *p = lab0 + i * 3;
        f32 c = sqrtf(p[1] * p[1] + p[2] * p[2]);
        sl[g] += p[0], sc[g] += c;
        if (c > 1e-6F) ss[g] += p[2] / c, sco[g] += p[1] / c;
        cnt[g]++, total++;
    }
    for (int g = 0; g < RC2_K; g++) {
        if (!cnt[g]) {
            m->L[g] = m->C[g] = m->H[g] = m->share[g] = 0.0F;
            continue;
        }
        m->L[g] = (f32)(sl[g] / cnt[g]);
        m->C[g] = (f32)(sc[g] / cnt[g]);
        m->H[g] = hue_of((f32)sco[g], (f32)ss[g]);
        m->share[g] = (f32)cnt[g] / (f32)total;
    }
}

static f32 dist2(const f32 *a, const f32 *b, int d)
{
    f32 s = 0.0F;
    for (int k = 0; k < d; k++) s += (a[k] - b[k]) * (a[k] - b[k]);
    return s;
}

bool rc2_learn(const RmImage *imgs, s32 n, Rc2Model *out)
{
    memset(out, 0, sizeof *out);
    if (n < 1 || !imgs[0].rgba || !imgs[0].w || !imgs[0].h) return false;
    const RmImage *c0 = &imgs[0];
    const u32 W = c0->w, H = c0->h;
    const size_t N = (size_t)W * H;
    out->w = (u16)W, out->h = (u16)H;
    out->ncostumes = (u8)(n > 255 ? 255 : n);
    out->group = malloc(N);
    if (!out->group) return false;
    memset(out->group, 0xFF, N);
    size_t sil = 0;
    for (size_t i = 0; i < N; i++) sil += c0->rgba[i * 4 + 3] > 127;
    if (!sil) return true;   // RC2_NONE: nothing to recolour
    // the palette swaps: costume 0's size and silhouette
    s32 al[256], na = 0;
    al[na++] = 0;
    for (s32 k = 1; k < n && na < 256; k++) {
        const RmImage *im = &imgs[k];
        if (!im->rgba || im->w != W || im->h != H) continue;
        size_t inter = 0, uni = 0;
        for (size_t i = 0; i < N; i++) {
            bool a = c0->rgba[i * 4 + 3] > 127, b = im->rgba[i * 4 + 3] > 127;
            inter += a && b, uni += a || b;
        }
        if (uni && (f32)inter / (f32)uni > RC2_SWAP_IOU) al[na++] = k;
    }
    out->nswaps = (u8)(na - 1);
    Lut lut;
    lut_fill(&lut);
    // OKLab of every aligned costume's pixels in costume 0's silhouette
    f32 *lab = malloc(sizeof(f32) * 3 * N * (size_t)na);
    if (!lab) {
        rc2_model_free(out);
        return false;
    }
    for (s32 k = 0; k < na; k++) {
        const u8 *px = imgs[al[k]].rgba;
        f32 *o = lab + (size_t)k * N * 3;
        for (size_t i = 0; i < N; i++) {
            if (c0->rgba[i * 4 + 3] <= 127) {
                o[i * 3] = o[i * 3 + 1] = o[i * 3 + 2] = 0.0F;
                continue;
            }
            lin_to_oklab(lut.v[px[i * 4]], lut.v[px[i * 4 + 1]], lut.v[px[i * 4 + 2]], o + i * 3);
        }
    }
    // the mask: pixels at least two swaps change (one, with a single swap)
    s32 need = na - 1 < 2 ? 1 : 2;
    size_t nm = 0;
    u32 *mi = NULL;
    if (na > 1) {
        mi = malloc(sizeof *mi * sil);
        for (size_t i = 0; mi && i < N; i++) {
            if (c0->rgba[i * 4 + 3] <= 127) continue;
            s32 ch = 0;
            const f32 *p0 = lab + i * 3;
            for (s32 k = 1; k < na; k++) {
                const f32 *pk = lab + ((size_t)k * N + i) * 3;
                if (dist2(p0, pk, 3) > RC2_CHANGE * RC2_CHANGE) ch++;
            }
            if (ch >= need) mi[nm++] = (u32)i;
        }
    }
    out->mask_share = (f32)nm / (f32)sil;
    if (na > 1 && out->mask_share >= RC2_MIN_MASK && nm >= RC2_K * 10) {
        out->method = RC2_SWAPS;
        // k-means over (a, b) in every swap, on a strided sample, then every masked pixel to its nearest centre
        const int D = 2 * na > 64 ? 64 : 2 * na;
        size_t ns = nm < 6000 ? nm : 6000;
        f32 *feat = malloc(sizeof(f32) * (size_t)D * ns), cent[RC2_K][64], sum[RC2_K][64];
        u32 *lbl = malloc(sizeof *lbl * ns);
        if (!feat || !lbl) {
            free(feat), free(lbl), free(mi), free(lab);
            rc2_model_free(out);
            return false;
        }
        for (size_t s = 0; s < ns; s++) {
            size_t i = mi[s * nm / ns];
            for (int d = 0; d < D; d++) feat[s * (size_t)D + (size_t)d] = lab[((size_t)(d / 2) * N + i) * 3 + 1 + (size_t)(d & 1)];
        }
        // farthest-first seeds (deterministic): the sample's middle, then the farthest from those so far
        memcpy(cent[0], feat + (ns / 2) * (size_t)D, sizeof(f32) * (size_t)D);
        for (int c = 1; c < RC2_K; c++) {
            f32 best = -1.0F;
            size_t bi = 0;
            for (size_t s = 0; s < ns; s++) {
                f32 dm = 1e30F;
                for (int j = 0; j < c; j++) {
                    f32 d = dist2(feat + s * (size_t)D, cent[j], D);
                    if (d < dm) dm = d;
                }
                if (dm > best) best = dm, bi = s;
            }
            memcpy(cent[c], feat + bi * (size_t)D, sizeof(f32) * (size_t)D);
        }
        for (int it = 0; it < 25; it++) {
            u32 cnt[RC2_K] = { 0 };
            memset(sum, 0, sizeof sum);
            for (size_t s = 0; s < ns; s++) {
                f32 dm = 1e30F;
                u32 b = 0;
                for (int j = 0; j < RC2_K; j++) {
                    f32 d = dist2(feat + s * (size_t)D, cent[j], D);
                    if (d < dm) dm = d, b = (u32)j;
                }
                lbl[s] = b, cnt[b]++;
                for (int d = 0; d < D; d++) sum[b][d] += feat[s * (size_t)D + (size_t)d];
            }
            for (int j = 0; j < RC2_K; j++)
                if (cnt[j])
                    for (int d = 0; d < D; d++) cent[j][d] = sum[j][d] / (f32)cnt[j];
        }
        // centres within 0.05 of each other in every swap are one part split by its shading: merged
        u8 same[RC2_K];
        for (int j = 0; j < RC2_K; j++) {
            same[j] = (u8)j;
            for (int i2 = 0; i2 < j && same[j] == j; i2++) {
                bool near = true;
                for (int k = 0; k < na && near; k++) {
                    f32 da = cent[j][2 * k] - cent[i2][2 * k], db = cent[j][2 * k + 1] - cent[i2][2 * k + 1];
                    if (2 * k + 1 < D && da * da + db * db > 0.05F * 0.05F) near = false;
                }
                if (near) same[j] = same[i2];
            }
        }
        u32 cnt[RC2_K] = { 0 };
        f32 fv[64];
        for (size_t s = 0; s < nm; s++) {
            size_t i = mi[s];
            for (int d = 0; d < D; d++) fv[d] = lab[((size_t)(d / 2) * N + i) * 3 + 1 + (size_t)(d & 1)];
            f32 dm = 1e30F;
            u32 b = 0;
            for (int j = 0; j < RC2_K; j++) {
                f32 d = dist2(fv, cent[j], D);
                if (d < dm) dm = d, b = (u32)j;
            }
            b = same[b];
            out->group[i] = (u8)b, cnt[b]++;
        }
        // ranked by area: 0 the largest (ties by index)
        u8 rank[RC2_K], order[RC2_K];
        for (int j = 0; j < RC2_K; j++) order[j] = (u8)j;
        for (int a = 1; a < RC2_K; a++)
            for (int b = a; b > 0 && cnt[order[b]] > cnt[order[b - 1]]; b--) {
                u8 t = order[b];
                order[b] = order[b - 1], order[b - 1] = t;
            }
        for (int j = 0; j < RC2_K; j++) rank[order[j]] = (u8)j;
        out->ngroups = 0;
        for (int j = 0; j < RC2_K; j++) out->ngroups += cnt[j] > 0;
        for (size_t s = 0; s < nm; s++) out->group[mi[s]] = rank[out->group[mi[s]]];
        free(feat), free(lbl);
    } else if (sil < N - N / 32) {
        // RC2_TINT: no mask to learn; the silhouette is one group
        out->method = RC2_TINT;
        out->ngroups = 1;
        for (size_t i = 0; i < N; i++)
            if (c0->rgba[i * 4 + 3] > 127) out->group[i] = 0;
    } else {
        out->method = RC2_NONE;   // opaque art (its own background) and no swaps: left alone
    }
    if (out->method != RC2_NONE) group_stats(out, lab);
    free(mi), free(lab);
    return true;
}

// --- the plan (A2) ----------------------------------------------------------------------------------

#define FAMILY 30.0F    // degrees: a group this close in hue to the main one turns with it
#define HARMONY 25.0F   // degrees: a group this close to a harmonious hue for the target keeps its own

void rc2_plan(const Rc2Model *m, const u8 rgb[3], Rc2Plan *out)
{
    memset(out, 0, sizeof *out);
    f32 t[3];
    rc2_srgb_to_oklab(rgb, t);
    out->target_l = t[0], out->target_c = sqrtf(t[1] * t[1] + t[2] * t[2]), out->target_h = hue_of(t[1], t[2]);
    out->method = m ? m->method : RC2_NONE;
    if (!m || m->method == RC2_NONE) return;
    const f32 th = out->target_h;
    if (m->method == RC2_TINT) {
        out->on[0] = true;
        out->hue[0] = th, out->cscale[0] = 1.0F;
        return;
    }
    bool neutral_target = out->target_c < 0.03F;   // a grey, black or white theme: the costume's colours fade
    s32 main = -1;
    for (int g = 0; g < RC2_K && main < 0; g++)
        if (m->share[g] > 0.0F && m->C[g] >= RC2_NEUTRAL) main = g;
    if (main < 0) return;
    const f32 rot = hue_diff(th, m->H[main]);
    const f32 anchors[6] = { th, th + 35.0F, th - 35.0F, th + 180.0F, th + 150.0F, th - 150.0F };
    for (int g = 0; g < RC2_K; g++) {
        if (m->share[g] <= 0.0F || m->C[g] < RC2_NEUTRAL) continue;
        out->on[g] = true;
        out->cscale[g] = 1.0F;
        if (neutral_target) {
            out->hue[g] = m->H[g], out->cscale[g] = 0.25F;
        } else if (g == main) {
            out->hue[g] = wrap360(th);
            out->cscale[g] = m->C[g] < 0.09F ? 0.09F / (m->C[g] > 1e-3F ? m->C[g] : 1e-3F) : 1.0F;
        } else if (fabsf(hue_diff(m->H[g], m->H[main])) < FAMILY) {
            out->hue[g] = wrap360(m->H[g] + rot);
        } else {
            f32 near = anchors[0], nd = 1e9F;
            for (int a = 0; a < 6; a++) {
                f32 d = fabsf(hue_diff(m->H[g], anchors[a]));
                if (d < nd) nd = d, near = anchors[a];
            }
            out->hue[g] = nd < HARMONY ? m->H[g] : wrap360(near);
        }
    }
}

// --- applying ---------------------------------------------------------------------------------------

typedef struct Xf { f32 cs, sn; bool on; } Xf;   // per group: (a, b) turned and scaled

static void plan_xf(const Rc2Model *m, const Rc2Plan *p, Xf *xf)
{
    for (int g = 0; g < RC2_K; g++) {
        f32 d = p->on[g] ? hue_diff(p->hue[g], m->H[g]) * (PI_F / 180.0F) : 0.0F;
        xf[g].on = p->on[g];
        xf[g].cs = cosf(d) * p->cscale[g], xf[g].sn = sinf(d) * p->cscale[g];
    }
}

// One straight sRGB pixel of group g recoloured in place.
static void recolor_px(const Rc2Plan *p, const Xf *xf, const Lut *lut, u8 g, u8 *px)
{
    if (g >= RC2_K || !xf[g].on) return;
    f32 lab[3], rgb[3];
    lin_to_oklab(lut->v[px[0]], lut->v[px[1]], lut->v[px[2]], lab);
    if (p->method == RC2_TINT) {
        // the chromatic pixels lean toward the target hue (60% of the way), chroma kept; neutrals and skin tones stay
        f32 c = sqrtf(lab[1] * lab[1] + lab[2] * lab[2]);
        if (c < RC2_NEUTRAL * 0.75F) return;
        f32 h = hue_of(lab[1], lab[2]), w = c < RC2_NEUTRAL * 1.5F ? (c - RC2_NEUTRAL * 0.75F) / (RC2_NEUTRAL * 0.75F) : 1.0F;
        // skin tones stay (no mask says where skin is: a light, moderately chromatic orange is taken for it)
        if (h > 25.0F && h < 85.0F && c < 0.13F && lab[0] > 0.45F) return;
        f32 nh = (h + 0.6F * w * hue_diff(p->target_h, h)) * (PI_F / 180.0F);
        lab[1] = c * cosf(nh), lab[2] = c * sinf(nh);
    } else {
        f32 a = lab[1], b = lab[2];
        lab[1] = xf[g].cs * a - xf[g].sn * b;
        lab[2] = xf[g].sn * a + xf[g].cs * b;
        lab[0] += p->dl[g];
    }
    oklab_to_lin(lab, rgb);
    for (int c = 0; c < 3; c++) px[c] = to_byte(lin_to_srgb(rgb[c]));
}

bool rc2_apply(const Rc2Model *m, const Rc2Plan *p, const RmImage *src, RmImage *out)
{
    memset(out, 0, sizeof *out);
    if (!m || !src || !src->rgba || src->w != m->w || src->h != m->h || !m->group) return false;
    size_t N = (size_t)src->w * src->h;
    out->w = src->w, out->h = src->h;
    out->rgba = malloc(N * 4);
    if (!out->rgba) return false;
    memcpy(out->rgba, src->rgba, N * 4);
    Xf xf[RC2_K];
    plan_xf(m, p, xf);
    Lut lut;
    lut_fill(&lut);
    for (size_t i = 0; i < N; i++)
        if (out->rgba[i * 4 + 3]) recolor_px(p, xf, &lut, m->group[i], out->rgba + i * 4);
    return true;
}

bool rc2_apply_crop(const Rc2Model *m, const Rc2Plan *p, const RmImage *src, bool premul, f32 x0, f32 y0, f32 x1, f32 y1, bool flip,
                    RmImage *out)
{
    memset(out, 0, sizeof *out);
    if (!m || !m->group || !src || !src->rgba || !src->w || !src->h) return false;
    size_t N = (size_t)src->w * src->h;
    out->w = src->w, out->h = src->h;
    out->rgba = malloc(N * 4);
    if (!out->rgba) return false;
    Xf xf[RC2_K];
    plan_xf(m, p, xf);
    Lut lut;
    lut_fill(&lut);
    for (u32 y = 0; y < src->h; y++)
        for (u32 x = 0; x < src->w; x++) {
            size_t i = (size_t)y * src->w + x;
            u8 *o = out->rgba + i * 4;
            memcpy(o, src->rgba + i * 4, 4);
            if (!o[3]) continue;
            if (premul)
                for (int c = 0; c < 3; c++) {
                    u32 v = ((u32)o[c] * 255u + o[3] / 2u) / o[3];
                    o[c] = (u8)(v > 255u ? 255u : v);
                }
            f32 u = ((f32)x + 0.5F) / (f32)src->w, v = ((f32)y + 0.5F) / (f32)src->h;
            if (flip) u = 1.0F - u;
            s32 cx = (s32)floorf((x0 + u * (x1 - x0)) * (f32)m->w), cy = (s32)floorf((y0 + v * (y1 - y0)) * (f32)m->h);
            if (cx < 0 || cy < 0 || cx >= (s32)m->w || cy >= (s32)m->h) continue;
            recolor_px(p, xf, &lut, m->group[(size_t)cy * m->w + (size_t)cx], o);
        }
    return true;
}

// --- the cache entry --------------------------------------------------------------------------------

void rc2_model_encode(SmWriter *w, const Rc2Model *m)
{
    sm_put_u32(w, RC2_MAGIC);
    sm_put_u32(w, RC2_VERSION);
    sm_put_u16(w, m->w), sm_put_u16(w, m->h);
    sm_put_u8(w, m->method), sm_put_u8(w, m->nswaps), sm_put_u8(w, m->ncostumes), sm_put_u8(w, m->ngroups);
    for (int g = 0; g < RC2_K; g++) sm_put_f32(w, m->L[g]), sm_put_f32(w, m->C[g]), sm_put_f32(w, m->H[g]), sm_put_f32(w, m->share[g]);
    sm_put_f32(w, m->mask_share);
    // the group map in runs: (u8 value, u16 length)
    size_t N = (size_t)m->w * m->h, i = 0;
    while (i < N) {
        u8 v = m->group[i];
        size_t r = 1;
        while (i + r < N && m->group[i + r] == v && r < 65535) r++;
        sm_put_u8(w, v), sm_put_u16(w, (u16)r);
        i += r;
    }
}

bool rc2_model_decode(const u8 *b, size_t n, Rc2Model *m)
{
    memset(m, 0, sizeof *m);
    SmReader r = { b, n, 0, false };
    if (sm_get_u32(&r) != RC2_MAGIC || sm_get_u32(&r) != RC2_VERSION) return false;
    m->w = sm_get_u16(&r), m->h = sm_get_u16(&r);
    m->method = sm_get_u8(&r), m->nswaps = sm_get_u8(&r), m->ncostumes = sm_get_u8(&r), m->ngroups = sm_get_u8(&r);
    for (int g = 0; g < RC2_K; g++) m->L[g] = sm_get_f32(&r), m->C[g] = sm_get_f32(&r), m->H[g] = sm_get_f32(&r), m->share[g] = sm_get_f32(&r);
    m->mask_share = sm_get_f32(&r);
    size_t N = (size_t)m->w * m->h;
    if (r.bad || !N || m->method > RC2_TINT || m->ngroups > RC2_K) return false;
    m->group = malloc(N);
    if (!m->group) return false;
    size_t i = 0;
    while (i < N && !r.bad) {
        u8 v = sm_get_u8(&r);
        size_t run = sm_get_u16(&r);
        if (r.bad || !run || i + run > N || (v >= RC2_K && v != 0xFF)) break;
        memset(m->group + i, v, run);
        i += run;
    }
    if (r.bad || i != N || r.pos != r.len) {
        rc2_model_free(m);
        return false;
    }
    return true;
}
