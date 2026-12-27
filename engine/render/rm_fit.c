// rm_fit.c — see rm_fit.h. Render-side: libm allowed.
#include "rm_fit.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// --- float planes --------------------------------------------------------------------------------

// nc floats per pixel, row-major: premultiplied r, g, b, alpha, and for MASKED levels three more,
// the colour squared times alpha (r*r/a), so a weighted variance needs no division per pixel.
typedef struct Planes { u32 w, h, nc; f32 *p; } Planes;

static void planes_free(Planes *p)
{
    free(p->p);
    memset(p, 0, sizeof *p);
}

static Planes planes_of(const RmImage *im)
{
    Planes p = { im->w, im->h, 4, malloc((size_t)im->w * im->h * 4 * sizeof(f32)) };
    for (size_t i = 0; i < (size_t)im->w * im->h; i++) {
        const u8 *s = im->rgba + i * 4;
        f32 a = (f32)s[3] * (1.0F / 255.0F);
        p.p[i * 4 + 0] = (f32)s[0] * (1.0F / 255.0F) * a;
        p.p[i * 4 + 1] = (f32)s[1] * (1.0F / 255.0F) * a;
        p.p[i * 4 + 2] = (f32)s[2] * (1.0F / 255.0F) * a;
        p.p[i * 4 + 3] = a;
    }
    return p;
}

// One axis of a resample: output i takes n[i] source taps from first[i] on (weights w).
typedef struct Taps { s32 *first, *n; f32 *w; s32 stride; } Taps;

static void taps_free(Taps *t)
{
    free(t->first);
    free(t->n);
    free(t->w);
}

// Output i covers source [a + i*s, a + (i+1)*s) (s = (b - a) / out). Shrinking: a box over that span,
// each source pixel weighted by its overlap; growing: linear between the two nearest pixel centres.
// Taps outside [0, len) are dropped, so outside the source counts as zero. Mirrored: output i takes
// what out-1-i would.
static Taps taps_make(f32 a, f32 b, u32 out, u32 len, bool flip)
{
    f32 s = (b - a) / (f32)out;
    s32 stride = s > 1.0F ? (s32)ceilf(s) + 2 : 2;
    Taps t = { malloc(sizeof(s32) * out), malloc(sizeof(s32) * out), calloc((size_t)out * (size_t)stride, sizeof(f32)), stride };
    for (u32 o = 0; o < out; o++) {
        u32 i = flip ? out - 1 - o : o;
        f32 *w = t.w + (size_t)o * (size_t)stride;
        s32 k0, n = 0;
        if (s > 1.0F) {
            f32 lo = a + (f32)i * s, hi = lo + s;
            k0 = (s32)floorf(lo);
            for (s32 k = k0; (f32)k < hi && n < stride; k++, n++) {
                f32 ov = fminf(hi, (f32)(k + 1)) - fmaxf(lo, (f32)k);
                w[n] = k >= 0 && k < (s32)len && ov > 0.0F ? ov / s : 0.0F;
            }
        } else {
            f32 c = a + ((f32)i + 0.5F) * s - 0.5F;
            k0 = (s32)floorf(c);
            f32 f = c - (f32)k0;
            w[0] = k0 >= 0 && k0 < (s32)len ? 1.0F - f : 0.0F;
            w[1] = k0 + 1 >= 0 && k0 + 1 < (s32)len ? f : 0.0F;
            n = 2;
        }
        // keep the taps inside the source
        s32 lo = k0 < 0 ? -k0 : 0;
        s32 hi = k0 + n > (s32)len ? (s32)len - k0 : n;
        if (hi < lo) hi = lo;
        memmove(w, w + lo, sizeof(f32) * (size_t)(hi - lo));
        t.first[o] = k0 + lo;
        t.n[o] = hi - lo;
    }
    return t;
}

// The source rect [x0,x1) x [y0,y1) (source px) of `src` to ow x oh (4 channels).
static Planes resample(const Planes *src, f32 x0, f32 y0, f32 x1, f32 y1, bool flip, u32 ow, u32 oh)
{
    Planes out = { ow, oh, 4, calloc((size_t)ow * oh * 4, sizeof(f32)) };
    Taps tx = taps_make(x0, x1, ow, src->w, flip), ty = taps_make(y0, y1, oh, src->h, false);
    // the source rows any output row reads
    s32 rlo = (s32)src->h, rhi = 0;
    for (u32 j = 0; j < oh; j++)
        if (ty.n[j]) {
            if (ty.first[j] < rlo) rlo = ty.first[j];
            if (ty.first[j] + ty.n[j] > rhi) rhi = ty.first[j] + ty.n[j];
        }
    if (rhi > rlo) {
        f32 *mid = calloc((size_t)(rhi - rlo) * ow * 4, sizeof(f32));
        for (s32 r = rlo; r < rhi; r++) {
            const f32 *row = src->p + (size_t)r * src->w * src->nc;
            f32 *m = mid + (size_t)(r - rlo) * ow * 4;
            for (u32 i = 0; i < ow; i++) {
                const f32 *w = tx.w + (size_t)i * (size_t)tx.stride;
                f32 acc[4] = { 0, 0, 0, 0 };
                for (s32 k = 0; k < tx.n[i]; k++) {
                    const f32 *s = row + (size_t)(tx.first[i] + k) * src->nc;
                    for (int c = 0; c < 4; c++) acc[c] += s[c] * w[k];
                }
                memcpy(m + i * 4, acc, sizeof acc);
            }
        }
        for (u32 j = 0; j < oh; j++) {
            const f32 *w = ty.w + (size_t)j * (size_t)ty.stride;
            f32 *o = out.p + (size_t)j * ow * 4;
            for (s32 k = 0; k < ty.n[j]; k++) {
                const f32 *m = mid + (size_t)(ty.first[j] + k - rlo) * ow * 4;
                for (u32 i = 0; i < ow * 4; i++) o[i] += m[i] * w[k];
            }
        }
        free(mid);
    }
    taps_free(&tx);
    taps_free(&ty);
    return out;
}

// MASKED levels carry r*r/a per colour channel too.
static void add_squares(Planes *p)
{
    f32 *q = malloc((size_t)p->w * p->h * 7 * sizeof(f32));
    for (size_t i = 0; i < (size_t)p->w * p->h; i++) {
        const f32 *s = p->p + i * 4;
        f32 *d = q + i * 7;
        memcpy(d, s, 4 * sizeof(f32));
        f32 inv = s[3] > 1e-4F ? 1.0F / s[3] : 0.0F;
        for (int c = 0; c < 3; c++) d[4 + c] = s[c] * s[c] * inv;
    }
    free(p->p);
    p->p = q;
    p->nc = 7;
}

// --- scoring -------------------------------------------------------------------------------------

typedef struct Tmpl {
    Planes p;                 // tw x th, 4 channels
    s32 c0, c1;               // the channels compared: [0,4) ALPHA, [3,4) SILHOUETTE, [0,3) MASKED
    f64 st[4], den_t;         // ALPHA/SILHOUETTE: per channel sum, and the summed centred squares
    f32 *tsq;                 // MASKED: t*t per pixel and colour channel (3 per pixel)
} Tmpl;

static void tmpl_free(Tmpl *t)
{
    planes_free(&t->p);
    free(t->tsq);
    t->tsq = NULL;
}

static Tmpl tmpl_make(const Planes *src, u32 tw, u32 th, bool flip, RmFitMode mode)
{
    Tmpl t;
    memset(&t, 0, sizeof t);
    t.p = resample(src, 0.0F, 0.0F, (f32)src->w, (f32)src->h, flip, tw, th);
    t.c0 = mode == RM_FIT_MODE_SILHOUETTE ? 3 : 0;
    t.c1 = mode == RM_FIT_MODE_MASKED ? 3 : 4;
    size_t n = (size_t)tw * th;
    if (mode == RM_FIT_MODE_MASKED) {
        // an opaque template: its premultiplied colour is its colour
        t.tsq = malloc(n * 3 * sizeof(f32));
        for (size_t i = 0; i < n; i++)
            for (int c = 0; c < 3; c++) t.tsq[i * 3 + c] = t.p.p[i * 4 + c] * t.p.p[i * 4 + c];
    } else {
        f64 sq = 0.0;
        for (size_t i = 0; i < n; i++)
            for (s32 c = t.c0; c < t.c1; c++) {
                f64 v = t.p.p[i * 4 + c];
                t.st[c] += v;
                sq += v * v;
            }
        t.den_t = sq;
        for (s32 c = t.c0; c < t.c1; c++) t.den_t -= t.st[c] * t.st[c] / (f64)n;
    }
    return t;
}

// The template's top-left at (ox, oy) of level `l`. Outside the level the image is transparent.
static f32 score_at(const Planes *l, const Tmpl *t, s32 ox, s32 oy, RmFitMode mode, f32 *coverage)
{
    s32 tw = (s32)t->p.w, th = (s32)t->p.h;
    s32 i0 = ox < 0 ? -ox : 0, i1 = ox + tw > (s32)l->w ? (s32)l->w - ox : tw;
    s32 j0 = oy < 0 ? -oy : 0, j1 = oy + th > (s32)l->h ? (s32)l->h - oy : th;
    f64 n = (f64)tw * (f64)th;
    if (coverage) *coverage = 1.0F;
    if (mode == RM_FIT_MODE_MASKED) {
        // weight = the image's alpha: sums of a, a*t, pr (= a*r), a*t*t, pr*r (= a*r*r), t*pr
        f64 sw = 0, swt[3] = { 0 }, swr[3] = { 0 }, swtt[3] = { 0 }, swrr[3] = { 0 }, swtr[3] = { 0 };
        for (s32 j = j0; j < j1; j++) {
            const f32 *lr = l->p + ((size_t)(oy + j) * l->w + (size_t)(ox + i0)) * 7;
            const f32 *tr = t->p.p + ((size_t)j * (size_t)tw + (size_t)i0) * 4;
            const f32 *tq = t->tsq + ((size_t)j * (size_t)tw + (size_t)i0) * 3;
            f32 a_sum = 0, at[3] = { 0 }, ar[3] = { 0 }, att[3] = { 0 }, arr[3] = { 0 }, atr[3] = { 0 };
            for (s32 i = i0; i < i1; i++, lr += 7, tr += 4, tq += 3) {
                f32 a = lr[3];
                a_sum += a;
                for (int c = 0; c < 3; c++) {
                    at[c] += a * tr[c];
                    ar[c] += lr[c];
                    att[c] += a * tq[c];
                    arr[c] += lr[4 + c];
                    atr[c] += tr[c] * lr[c];
                }
            }
            sw += a_sum;
            for (int c = 0; c < 3; c++) swt[c] += at[c], swr[c] += ar[c], swtt[c] += att[c], swrr[c] += arr[c], swtr[c] += atr[c];
        }
        if (sw < 1e-3 * n) return -1.0F;
        f64 num = 0, dt = 0, dr = 0;
        for (int c = 0; c < 3; c++) {
            num += swtr[c] - swt[c] * swr[c] / sw;
            dt += swtt[c] - swt[c] * swt[c] / sw;
            dr += swrr[c] - swr[c] * swr[c] / sw;
        }
        if (dt <= 1e-9 || dr <= 1e-9) return -1.0F;
        f64 cov = sw / n, s = num / sqrt(dt * dr);
        if (coverage) *coverage = (f32)cov;
        return (f32)(s * (cov < 0.5 ? cov / 0.5 : 1.0));
    }
    f64 sr[4] = { 0 }, srr = 0, str = 0;
    s32 c0 = t->c0, c1 = t->c1;
    for (s32 j = j0; j < j1; j++) {
        const f32 *lr = l->p + ((size_t)(oy + j) * l->w + (size_t)(ox + i0)) * l->nc;
        const f32 *tr = t->p.p + ((size_t)j * (size_t)tw + (size_t)i0) * 4;
        f32 r4[4] = { 0 }, rr = 0, tr_ = 0;
        for (s32 i = i0; i < i1; i++, lr += l->nc, tr += 4)
            for (s32 c = c0; c < c1; c++) {
                f32 v = lr[c];
                r4[c] += v;
                rr += v * v;
                tr_ += tr[c] * v;
            }
        for (s32 c = c0; c < c1; c++) sr[c] += r4[c];
        srr += rr;
        str += tr_;
    }
    f64 num = str, dr = srr;
    for (s32 c = c0; c < c1; c++) {
        num -= t->st[c] * sr[c] / n;
        dr -= sr[c] * sr[c] / n;
    }
    if (t->den_t <= 1e-9 || dr <= 1e-9) return -1.0F;
    return (f32)(num / sqrt(t->den_t * dr));
}

// --- search --------------------------------------------------------------------------------------

#define MAX_LEVELS 8
#define TOPK 10
#define MIN_TW 10   // px: a scale is searched on the coarsest level where the template is at least this wide

typedef struct Cand { f32 score, rank, cov; s32 li, ox, oy, tw, th; bool flip; } Cand;

typedef struct Ctx {
    const Planes *lv;         // levels, finest first
    s32 nl;
    const Planes *tp;         // the template, native
    u32 img_w, img_h;         // the image, native
    RmFitMode mode;
} Ctx;

// A score's lower confidence bound: the correlation's Fisher z less one standard error, the sample
// being the independent pixels the placement compares (about one per 2x2 of the coarser of the
// template's and the image's native resolution there). A tiny placement correlates highly by chance
// (a few px of flat colour), so the ranking between candidates uses this; refinement uses the raw score.
static f32 rank_of(const Ctx *x, f32 r, s32 li, s32 tw, s32 th)
{
    const Planes *l = &x->lv[li];
    f64 nw = (f64)tw / l->w * x->img_w, nh = (f64)th / l->h * x->img_h;
    f64 n = nw * nh;
    if (n > (f64)x->tp->w * x->tp->h) n = (f64)x->tp->w * x->tp->h;
    n *= 0.25;
    f64 rc = r > 0.999 ? 0.999 : r < -0.999 ? -0.999 : r;
    return (f32)tanh(atanh(rc) - 1.0 / sqrt(n > 4.0 ? n - 3.0 : 1.0));
}

static RmFitRect cand_rect(const Ctx *x, const Cand *c)
{
    const Planes *l = &x->lv[c->li];
    return (RmFitRect){ (f32)c->ox / (f32)l->w, (f32)c->oy / (f32)l->h, (f32)(c->ox + c->tw) / (f32)l->w, (f32)(c->oy + c->th) / (f32)l->h };
}

static void sort_cands(Cand *top, s32 n)
{
    for (s32 i = 1; i < n; i++)
        for (s32 k = i; k > 0 && top[k].rank > top[k - 1].rank; k--) {
            Cand t = top[k];
            top[k] = top[k - 1];
            top[k - 1] = t;
        }
}

static void topk_push(const Ctx *x, Cand *top, s32 *n, Cand c)
{
    // a candidate close to a kept one (same mirror, centre within a third of its size, scale within
    // 20%) replaces it only if better
    RmFitRect a = cand_rect(x, &c);
    for (s32 i = 0; i < *n; i++) {
        RmFitRect b = cand_rect(x, &top[i]);
        f32 ratio = (a.x1 - a.x0) / (b.x1 - b.x0), bw = b.x1 - b.x0, bh = b.y1 - b.y0;
        if (top[i].flip == c.flip && ratio < 1.2F && ratio > 1.0F / 1.2F && fabsf(a.x0 + a.x1 - b.x0 - b.x1) * 1.5F < bw &&
            fabsf(a.y0 + a.y1 - b.y0 - b.y1) * 1.5F < bh) {
            if (c.rank > top[i].rank) top[i] = c;
            sort_cands(top, *n);
            return;
        }
    }
    if (*n < TOPK) top[(*n)++] = c;
    else if (c.rank > top[*n - 1].rank) top[*n - 1] = c;
    else return;
    sort_cands(top, *n);
}

static s32 th_of(s32 tw, const Planes *tp) { return (s32)lroundf((f32)tw * (f32)tp->h / (f32)tp->w); }

// Hill-climb one candidate on its level: scales tw*(1 + d*step) for d in [-ds, ds], offsets within
// +-dr of the centre-preserving one, until the best stays put.
static Cand refine(const Ctx *x, Cand c, f32 step, s32 ds, s32 dr)
{
    const Planes *l = &x->lv[c.li];
    c.score = c.rank = -2.0F;
    for (int iter = 0; iter < 8; iter++) {
        Cand best = c;
        s32 last_tw = -1;
        for (s32 d = -ds; d <= ds; d++) {
            s32 tw = (s32)lroundf((f32)c.tw * (1.0F + (f32)d * step));
            if (d != 0 && tw == c.tw) tw = c.tw + d;
            if (tw < 4 || tw == last_tw) continue;
            last_tw = tw;
            s32 th = th_of(tw, x->tp);
            if (th < 4) continue;
            Tmpl t = tmpl_make(x->tp, (u32)tw, (u32)th, c.flip, x->mode);
            f32 cx = (f32)c.ox + (f32)c.tw * 0.5F, cy = (f32)c.oy + (f32)c.th * 0.5F;
            s32 bx = (s32)lroundf(cx - (f32)tw * 0.5F), by = (s32)lroundf(cy - (f32)th * 0.5F);
            for (s32 dy = -dr; dy <= dr; dy++)
                for (s32 dx = -dr; dx <= dr; dx++) {
                    f32 cov;
                    f32 s = score_at(l, &t, bx + dx, by + dy, x->mode, &cov);
                    f32 rk = rank_of(x, s, c.li, tw, th);
                    if (rk > best.rank) best = (Cand){ s, rk, cov, c.li, bx + dx, by + dy, tw, th, c.flip };
                }
            tmpl_free(&t);
        }
        bool moved = best.tw != c.tw || best.ox != c.ox || best.oy != c.oy;
        c = best;
        if (!moved) break;
    }
    return c;
}

// The candidate on the next finer level (li - 1), centre and width scaled.
static Cand up(const Ctx *x, Cand c)
{
    const Planes *l = &x->lv[c.li - 1], *p = &x->lv[c.li];
    f32 fx = (f32)l->w / (f32)p->w, fy = (f32)l->h / (f32)p->h;
    s32 tw = (s32)lroundf((f32)c.tw * fx), th = th_of(tw, x->tp);
    c.ox = (s32)lroundf(((f32)c.ox + (f32)c.tw * 0.5F) * fx - (f32)tw * 0.5F);
    c.oy = (s32)lroundf(((f32)c.oy + (f32)c.th * 0.5F) * fy - (f32)th * 0.5F);
    c.tw = tw, c.th = th, c.li--;
    return c;
}

RmFitOptions rm_fit_options_default(void) { return (RmFitOptions){ 0.15F, 1.1F, true, RM_FIT_MODE_AUTO }; }

// AUTO: MASKED for a (nearly) opaque template, else ALPHA.
static RmFitMode mode_of(const RmImage *tmpl, RmFitMode mode)
{
    if (mode != RM_FIT_MODE_AUTO) return mode;
    size_t opaque = 0, n = (size_t)tmpl->w * tmpl->h;
    for (size_t i = 0; i < n; i++) opaque += tmpl->rgba[i * 4 + 3] >= 250;
    return opaque * 100 >= n * 98 ? RM_FIT_MODE_MASKED : RM_FIT_MODE_ALPHA;
}

// The image boxed to at most RM_FIT_FINE, then halved down to about RM_FIT_COARSE (at most max
// levels; max 1: the finest only). Returns the count.
static s32 levels(const RmImage *img, RmFitMode mode, Planes *lv, s32 max)
{
    Planes full = planes_of(img);
    s32 nl = 0;
    u32 big = img->w > img->h ? img->w : img->h;
    f32 d = big > RM_FIT_FINE ? (f32)RM_FIT_FINE : (f32)big;
    while (nl < max) {
        f32 f = d / (f32)big;
        u32 w = (u32)lroundf((f32)img->w * f), h = (u32)lroundf((f32)img->h * f);
        if (w < 4) w = 4;
        if (h < 4) h = 4;
        lv[nl] = resample(&full, 0.0F, 0.0F, (f32)img->w, (f32)img->h, false, w, h);
        if (mode == RM_FIT_MODE_MASKED) add_squares(&lv[nl]);
        nl++;
        if (d * 0.5F < (f32)RM_FIT_COARSE * 0.75F) break;
        d *= 0.5F;
    }
    planes_free(&full);
    return nl;
}

static void fit_out(const Ctx *x, const Cand *b, RmFit *out)
{
    out->r = cand_rect(x, b);
    out->flip = b->flip;
    out->score = b->score;
    out->coverage = x->mode == RM_FIT_MODE_MASKED ? b->cov : 1.0F;
    out->mode = x->mode;
}

bool rm_fit_refine(const RmImage *tmpl, const RmImage *img, RmFitRect start, bool flip, RmFitMode mode, RmFit *out)
{
    memset(out, 0, sizeof *out);
    out->score = -1.0F;
    if (!tmpl || !img || !tmpl->rgba || !img->rgba || tmpl->w < 4 || tmpl->h < 4 || img->w < 8 || img->h < 8) return false;
    mode = mode_of(tmpl, mode);
    Planes tp = planes_of(tmpl), l0;
    levels(img, mode, &l0, 1);
    Ctx x = { &l0, 1, &tp, img->w, img->h, mode };
    s32 tw = (s32)lroundf((start.x1 - start.x0) * (f32)l0.w);
    Cand c = { -2.0F, -2.0F, 0.0F, 0, (s32)lroundf(start.x0 * (f32)l0.w), (s32)lroundf(start.y0 * (f32)l0.h), tw, th_of(tw, &tp), flip };
    bool ok = c.tw >= 4 && c.th >= 4;
    if (ok) {
        c = refine(&x, c, 0.015F, 1, 2);
        c = refine(&x, c, 0.006F, 1, 1);
        ok = c.score > -1.0F;
        if (ok) fit_out(&x, &c, out);
    }
    planes_free(&l0);
    planes_free(&tp);
    return ok;
}

bool rm_fit_register(const RmImage *tmpl, const RmImage *img, const RmFitOptions *opt, RmFit *out)
{
    memset(out, 0, sizeof *out);
    out->score = -1.0F;
    if (!tmpl || !img || !tmpl->rgba || !img->rgba || tmpl->w < 4 || tmpl->h < 4 || img->w < 8 || img->h < 8) return false;
    RmFitOptions o = opt ? *opt : rm_fit_options_default();
    RmFitMode mode = mode_of(tmpl, o.mode);
    Planes tp = planes_of(tmpl), lv[MAX_LEVELS];
    s32 nl = levels(img, mode, lv, MAX_LEVELS);
    Ctx x = { lv, nl, &tp, img->w, img->h, mode };
    // search: each scale step on the coarsest level where the template is MIN_TW wide, every offset
    // (a stride of a tenth of the template on the finer ones; refinement covers the gaps)
    Cand top[TOPK];
    s32 ntop = 0;
    const f32 ratio = 1.07F;
    for (int flip = 0; flip <= (o.try_flip ? 1 : 0); flip++) {
        s32 last_tw = -1, last_li = -1;
        for (f32 frac = o.min_frac; frac <= o.max_frac * 1.0001F; frac *= ratio) {
            s32 li = nl - 1;
            while (li > 0 && frac * (f32)lv[li].w < (f32)MIN_TW) li--;
            const Planes *l = &lv[li];
            s32 tw = (s32)lroundf(frac * (f32)l->w), th = th_of(tw, &tp);
            if (tw < 4 || th < 4 || (tw == last_tw && li == last_li)) continue;
            last_tw = tw, last_li = li;
            if ((f32)th > (f32)l->h * 1.5F) continue;
            Tmpl t = tmpl_make(&tp, (u32)tw, (u32)th, flip != 0, mode);
            s32 mx = tw / 4, my = th / 4, st = li == nl - 1 ? 1 : (tw + 5) / 10;
            if (st < 1) st = 1;
            for (s32 oy = -my; oy <= (s32)l->h - th + my; oy += st)
                for (s32 ox = -mx; ox <= (s32)l->w - tw + mx; ox += st) {
                    f32 cov;
                    f32 s = score_at(l, &t, ox, oy, mode, &cov);
                    Cand c = { s, rank_of(&x, s, li, tw, th), cov, li, ox, oy, tw, th, flip != 0 };
                    if (ntop < TOPK || c.rank > top[ntop - 1].rank) topk_push(&x, top, &ntop, c);
                }
            tmpl_free(&t);
        }
    }
    // refine each candidate on its own level; the best few distinct ones up the pyramid, and a last
    // pass on the finest level
    Cand kept[TOPK];
    s32 nkept = 0;
    for (s32 k = 0; k < ntop; k++) {
        Cand c = refine(&x, top[k], 0.03F, 2, top[k].tw / 10 + 1);
        topk_push(&x, kept, &nkept, c);
    }
    ntop = nkept < 4 ? nkept : 4;
    for (s32 k = 0; k < ntop; k++) {
        Cand c = kept[k];
        while (c.li > 0) {
            c = up(&x, c);
            bool fine = lv[c.li].w > 150 || lv[c.li].h > 150;
            c = refine(&x, c, fine ? 0.015F : 0.03F, 1, fine ? 1 : 2);
        }
        top[k] = refine(&x, c, 0.006F, 1, 1);
    }
    sort_cands(top, ntop);
    bool ok = ntop > 0 && top[0].score > -1.0F;
    if (ok) fit_out(&x, &top[0], out);
    for (s32 i = 0; i < nl; i++) planes_free(&lv[i]);
    planes_free(&tp);
    return ok;
}

// --- rects ---------------------------------------------------------------------------------------

RmFitRect rm_fit_to_aspect(RmFitRect r, f32 aspect, u32 w, u32 h)
{
    f32 rw = (r.x1 - r.x0) * (f32)w, rh = (r.y1 - r.y0) * (f32)h;
    if (rw <= 0.0F || rh <= 0.0F || aspect <= 0.0F) return r;
    f32 a = rw / rh, cx = (r.x0 + r.x1) * 0.5F * (f32)w, cy = (r.y0 + r.y1) * 0.5F * (f32)h, top = r.y0 * (f32)h;
    f32 nw, nh, y0;
    if (a > aspect) { // too wide: taller, the top kept
        nh = rh * sqrtf(a / aspect);
        nw = nh * aspect;
        y0 = top;
    } else {
        nw = rw * sqrtf(aspect / a);
        nh = nw / aspect;
        y0 = cy - nh * 0.5F;
    }
    return (RmFitRect){ (cx - nw * 0.5F) / (f32)w, y0 / (f32)h, (cx + nw * 0.5F) / (f32)w, (y0 + nh) / (f32)h };
}

RmFitRect rm_fit_map(RmFitRect in, const RmFit *f)
{
    f32 u0 = f->flip ? 1.0F - in.x1 : in.x0, u1 = f->flip ? 1.0F - in.x0 : in.x1;
    f32 sx = f->r.x1 - f->r.x0, sy = f->r.y1 - f->r.y0;
    return (RmFitRect){ f->r.x0 + u0 * sx, f->r.y0 + in.y0 * sy, f->r.x0 + u1 * sx, f->r.y0 + in.y1 * sy };
}

bool rm_fit_alpha_bbox(const RmImage *img, RmFitRect *out)
{
    s32 x0 = img->w, y0 = img->h, x1 = -1, y1 = -1;
    for (s32 y = 0; y < img->h; y++)
        for (s32 x = 0; x < img->w; x++)
            if (img->rgba[((size_t)y * img->w + (size_t)x) * 4 + 3] > 127) {
                if (x < x0) x0 = x;
                if (x > x1) x1 = x;
                if (y < y0) y0 = y;
                if (y > y1) y1 = y;
            }
    if (x1 < 0) return false;
    *out = (RmFitRect){ (f32)x0 / (f32)img->w, (f32)y0 / (f32)img->h, (f32)(x1 + 1) / (f32)img->w, (f32)(y1 + 1) / (f32)img->h };
    return true;
}

f32 rm_fit_alpha_iou(const RmImage *a, const RmImage *b)
{
    if (!a->rgba || !b->rgba || a->w != b->w || a->h != b->h) return 0.0F;
    size_t in = 0, un = 0;
    for (size_t i = 0; i < (size_t)a->w * a->h; i++) {
        bool x = a->rgba[i * 4 + 3] > 127, y = b->rgba[i * 4 + 3] > 127;
        in += x && y;
        un += x || y;
    }
    return un ? (f32)in / (f32)un : 0.0F;
}

bool rm_fit_silhouette(const RmImage *img, RmFitRect *bbox, f32 *top)
{
    if (!rm_fit_alpha_bbox(img, bbox)) return false;
    // the first row at least a quarter as wide as the widest: a raised hand, an antenna or a gun
    // above the head doesn't count
    u32 *count = calloc(img->h, sizeof(u32)), max = 0;
    for (u32 y = 0; y < img->h; y++) {
        for (u32 x = 0; x < img->w; x++) count[y] += img->rgba[((size_t)y * img->w + x) * 4 + 3] > 127;
        if (count[y] > max) max = count[y];
    }
    u32 y = 0;
    while (y < img->h && count[y] * 4 < max) y++;
    free(count);
    *top = (f32)y / (f32)img->h;
    return true;
}

bool rm_fit_head_rect(const RmImage *img, f32 aspect, f32 h_frac, f32 top_frac, RmFitRect *out)
{
    RmFitRect bb;
    f32 top;
    if (!rm_fit_silhouette(img, &bb, &top)) return false;
    f32 W = (f32)img->w, H = (f32)img->h;
    f32 ch = (bb.y1 - top) * H * h_frac, cw = ch * aspect;
    f32 y0 = top * H + top_frac * ch;
    // the alpha centroid of the rows the rect spans
    s32 r0 = (s32)fmaxf(0.0F, y0), r1 = (s32)fminf(H, y0 + ch);
    f64 sa = 0, sx = 0;
    for (s32 y = r0; y < r1; y++)
        for (s32 x = 0; x < img->w; x++) {
            f64 a = img->rgba[((size_t)y * img->w + (size_t)x) * 4 + 3];
            sa += a;
            sx += a * ((f64)x + 0.5);
        }
    f32 cx = sa > 0 ? (f32)(sx / sa) : (bb.x0 + bb.x1) * 0.5F * W;
    *out = (RmFitRect){ (cx - cw * 0.5F) / W, y0 / H, (cx + cw * 0.5F) / W, (y0 + ch) / H };
    return true;
}

bool rm_fit_crop(const RmImage *src, RmFitRect r, bool flip, u32 ow, u32 oh, RmImage *out)
{
    memset(out, 0, sizeof *out);
    if (!src || !src->rgba || !src->w || !src->h || !ow || !oh) return false;
    Planes p = planes_of(src);
    Planes o = resample(&p, r.x0 * (f32)src->w, r.y0 * (f32)src->h, r.x1 * (f32)src->w, r.y1 * (f32)src->h, flip, ow, oh);
    planes_free(&p);
    out->w = (u16)ow;
    out->h = (u16)oh;
    out->rgba = malloc((size_t)ow * oh * 4);
    for (size_t i = 0; i < (size_t)ow * oh * 4; i++) {
        f32 v = o.p[i] * 255.0F + 0.5F;
        out->rgba[i] = (u8)(v < 0.0F ? 0.0F : v > 255.0F ? 255.0F : v);
    }
    // premultiplied: colour never above alpha after rounding
    for (size_t i = 0; i < (size_t)ow * oh; i++)
        for (int c = 0; c < 3; c++)
            if (out->rgba[i * 4 + c] > out->rgba[i * 4 + 3]) out->rgba[i * 4 + c] = out->rgba[i * 4 + 3];
    planes_free(&o);
    return true;
}
