// bg_flame.c — fractal flames (Draves & Reckase's algorithm, as Apophysis renders them) for the
// background's fractal layers: the "export a few fractals, stack them, airbrush them in" step of
// the Metalheart workflow.
//
// A flame is 2-4 random affine maps, each followed by a weighted mix of one or two nonlinear
// variations (sinusoidal, spherical, swirl, horseshoe, polar, handkerchief, heart, disc, spiral,
// hyperbolic), optionally with rotational symmetry (Apophysis's "symmetry": extra pure-rotation
// maps by multiples of 2 pi / k, which give mandala-like flames). The chaos game plots its
// attractor into a histogram whose log density, gamma corrected, gives the wispy filaments; the
// colour coordinate carried along the orbit is a second channel.
//
// Random flames are often a dot or a smear, so bg_flame_find keeps a candidate only when a quick
// low-resolution render covers a sensible fraction of the frame, and fixes its framing then.
// bg_flame_render can drift every affine coefficient sinusoidally about its found value: small
// drifts keep the flame recognisable while it morphs (the renderer calls it from a worker thread).
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "bg.h"

typedef struct Rng { u32 s; } Rng;
static f32 rf(Rng *r)
{
    r->s ^= r->s << 13, r->s ^= r->s >> 17, r->s ^= r->s << 5;
    return (f32)(r->s & 0xffffff) / 16777216.0F;
}

static void variations(const BgXf *x, f32 px, f32 py, f32 *ox, f32 *oy)
{
    f32 r2 = px * px + py * py + 1e-9F, r = sqrtf(r2), th = atan2f(px, py);
    f32 X = 0, Y = 0, w;
    if ((w = x->var[0])) X += w * px, Y += w * py;
    if ((w = x->var[1])) X += w * sinf(px), Y += w * sinf(py);
    if ((w = x->var[2])) X += w * px / r2, Y += w * py / r2;
    if ((w = x->var[3])) { f32 s = sinf(r2), c = cosf(r2); X += w * (px * s - py * c), Y += w * (px * c + py * s); }
    if ((w = x->var[4])) X += w * (px - py) * (px + py) / r, Y += w * 2.0F * px * py / r;
    if ((w = x->var[5])) X += w * th / 3.14159265F, Y += w * (r - 1.0F);
    if ((w = x->var[6])) X += w * r * sinf(th + r), Y += w * r * cosf(th - r);
    if ((w = x->var[7])) X += w * r * sinf(th * r), Y -= w * r * cosf(th * r);
    if ((w = x->var[8])) { f32 k = th / 3.14159265F; X += w * k * sinf(3.14159265F * r), Y += w * k * cosf(3.14159265F * r); }
    if ((w = x->var[9])) X += w * (cosf(th) + sinf(r)) / r, Y += w * (sinf(th) - cosf(r)) / r;
    if ((w = x->var[10])) X += w * sinf(th) / r, Y += w * r * cosf(th);
    *ox = X, *oy = Y;
}

static void random_flame(Rng *r, BgFlame *f, s32 sym)
{
    memset(f, 0, sizeof *f);
    f->n = 2 + (s32)(rf(r) * 3);
    f->sym = sym;
    for (s32 i = 0; i < f->n; i++) {
        BgXf *x = &f->xf[i];
        x->c0[0] = rf(r) * 2 - 1, x->c0[1] = rf(r) * 2 - 1, x->c0[2] = rf(r) * 2 - 1;
        x->c0[3] = rf(r) * 2 - 1, x->c0[4] = rf(r) * 2 - 1, x->c0[5] = rf(r) * 2 - 1;
        for (s32 k = 0; k < 6; k++) x->ph[k] = rf(r) * 6.2831853F, x->om[k] = 0.5F + rf(r) * 0.9F;
        x->w = 0.2F + rf(r);
        x->col = f->n > 1 ? (f32)i / (f32)(f->n - 1) : 0.5F;
        s32 v1 = (s32)(rf(r) * BG_NVAR), v2 = (s32)(rf(r) * BG_NVAR);
        f32 m = rf(r);
        x->var[v1] += m, x->var[v2] += 1.0F - m;
        f->wsum += x->w;
    }
}

// The orbit. With `hist` it plots into it (size x size, framing from f); without, it fills `probe`
// with up to `np` raw points. `c` are the (possibly drifted) affine coefficients.
typedef struct Orbit { f32 c[4][6]; } Orbit;
static s32 run(const BgFlame *f, const Orbit *o, Rng *r, s32 iters, u32 *hist, f32 *colsum, s32 size, f32 *probe, s32 np)
{
    f32 x = rf(r) * 2 - 1, y = rf(r) * 2 - 1, c = 0.5F;
    const f32 psym = f->sym > 1 ? 0.5F : 0.0F;   // share of steps that are a symmetry rotation
    s32 got = 0;
    for (s32 it = 0; it < iters; it++) {
        if (psym > 0.0F && rf(r) < psym) {
            f32 a = 6.2831853F * (f32)(1 + (s32)(rf(r) * (f32)(f->sym - 1))) / (f32)f->sym, ca = cosf(a), sa = sinf(a);
            f32 nx = ca * x - sa * y;
            y = sa * x + ca * y, x = nx;
        } else {
            f32 pick = rf(r) * f->wsum;
            s32 k = 0;
            while (k < f->n - 1 && (pick -= f->xf[k].w) > 0) k++;
            const f32 *a = o->c[k];
            f32 ax = a[0] * x + a[1] * y + a[2], ay = a[3] * x + a[4] * y + a[5];
            variations(&f->xf[k], ax, ay, &x, &y);
            c = (c + f->xf[k].col) * 0.5F;
        }
        if (!isfinite(x) || !isfinite(y) || fabsf(x) > 1e6F || fabsf(y) > 1e6F) {
            if (!hist) return -1;
            x = rf(r) * 2 - 1, y = rf(r) * 2 - 1;
            continue;
        }
        if (it < 20) continue;
        if (!hist) {
            if (got < np) probe[2 * got] = x, probe[2 * got + 1] = y, got++;
            continue;
        }
        s32 px = (s32)(((x - f->cx) / f->span + 0.5F) * (f32)size), py = (s32)(((y - f->cy) / f->span + 0.5F) * (f32)size);
        if (px < 0 || py < 0 || px >= size || py >= size) continue;
        hist[py * size + px]++, colsum[py * size + px] += c;
    }
    return got;
}

static void orbit_at(const BgFlame *f, f32 t, f32 amp, Orbit *o)
{
    for (s32 i = 0; i < f->n; i++)
        for (s32 k = 0; k < 6; k++) o->c[i][k] = f->xf[i].c0[k] + (amp > 0.0F ? amp * 0.3F * sinf(t * f->xf[i].om[k] + f->xf[i].ph[k]) : 0.0F);
}

static int cmp_f32(const void *a, const void *b)
{
    f32 x = *(const f32 *)a, y = *(const f32 *)b;
    return (x > y) - (x < y);
}

bool bg_flame_find(u32 seed, s32 sym, BgFlame *out)
{
    enum { NP = 4096, PS = 128 };
    static f32 probe[2 * NP], xs[NP], ys[NP];
    static u32 hist[PS * PS];
    static f32 colsum[PS * PS];
    for (s32 attempt = 0; attempt < 48; attempt++) {
        Rng r = { seed * 2654435761u + (u32)attempt * 97u + 1u };
        if (!r.s) r.s = 1;
        BgFlame f;
        random_flame(&r, &f, sym);
        Orbit o;
        orbit_at(&f, 0, 0, &o);
        s32 np = run(&f, &o, &r, NP + 20, NULL, NULL, 0, probe, NP);
        if (np < NP / 2) continue;
        for (s32 i = 0; i < np; i++) xs[i] = probe[2 * i], ys[i] = probe[2 * i + 1];
        qsort(xs, (size_t)np, sizeof *xs, cmp_f32);
        qsort(ys, (size_t)np, sizeof *ys, cmp_f32);
        f32 x0 = xs[np / 100], x1 = xs[np - 1 - np / 100], y0 = ys[np / 100], y1 = ys[np - 1 - np / 100];
        f.span = fmaxf(x1 - x0, y1 - y0) * 1.1F, f.cx = (x0 + x1) * 0.5F, f.cy = (y0 + y1) * 0.5F;
        if (f.sym > 1) {   // symmetric about the origin: frame it there, by radius
            for (s32 i = 0; i < np; i++) xs[i] = sqrtf(probe[2 * i] * probe[2 * i] + probe[2 * i + 1] * probe[2 * i + 1]);
            qsort(xs, (size_t)np, sizeof *xs, cmp_f32);
            f.span = 2.2F * xs[np - 1 - np / 100], f.cx = f.cy = 0.0F;
        }
        if (!(f.span > 1e-4F) || !isfinite(f.span)) continue;
        memset(hist, 0, sizeof hist);
        run(&f, &o, &r, PS * PS * 8, hist, colsum, PS, NULL, 0);
        u32 hit = 0;
        for (s32 i = 0; i < PS * PS; i++) hit += hist[i] > 0;
        f32 cover = (f32)hit / (f32)(PS * PS);
        if (cover < 0.08F || cover > 0.75F) continue;
        *out = f;
        return true;
    }
    memset(out, 0, sizeof *out);
    return false;
}

void bg_flame_render(const BgFlame *f, f32 t, f32 amp, s32 size, s32 per_px, f32 *out)
{
    const size_t n = (size_t)size * size;
    if (!f->n) {
        memset(out, 0, n * 2 * sizeof *out);
        return;
    }
    u32 *hist = calloc(n, sizeof *hist);
    f32 *colsum = calloc(n, sizeof *colsum);
    Orbit o;
    orbit_at(f, t, amp, &o);
    Rng r = { 0x9e3779b9u ^ (u32)(t * 1000.0F) };
    if (!r.s) r.s = 1;
    run(f, &o, &r, (s32)(n * (size_t)per_px), hist, colsum, size, NULL, 0);
    u32 mx = 0;
    for (size_t i = 0; i < n; i++) mx = hist[i] > mx ? hist[i] : mx;
    f32 lmax = logf(1.0F + (f32)(mx > 1 ? mx : 1));
    for (size_t i = 0; i < n; i++) {
        out[2 * i] = hist[i] ? powf(logf(1.0F + (f32)hist[i]) / lmax, 1.0F / 2.2F) : 0.0F;
        out[2 * i + 1] = hist[i] ? colsum[i] / (f32)hist[i] : 0.0F;
    }
    free(hist), free(colsum);
}
