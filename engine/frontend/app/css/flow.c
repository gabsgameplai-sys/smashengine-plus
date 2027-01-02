// flow.c — the character select's in/out transition as a precomputed timeline (ported from the former cssmock mockup;
// research/ui/css_prototypes/hexflow.html). Local presentation.
//
// Every lattice point is carried by an incompressible flow on the torus (the velocity comes from a
// stream function, so cells keep their area and their Voronoi diagram never opens a gap): horizontal
// bands that slide and wrap, vertical columns the same way, and a few drifting swirls. The timeline
// runs from u = 0 (the grid at rest, every slot empty) to u = 1 (the grid at rest, characters in
// place); "in" plays it forwards and "out" backwards, so out is exactly in reversed.
//
//   TRANS_REWIND  flow forwards for the first half, then retrace the same path home: points keep
//                 their identity, the turnaround is a visible stop-and-reverse.
//   TRANS_SETTLE  the torus is wide enough (layout.c) that every character starts on its own cell
//                 out of sight in the band round the screen (the free off-screen cell nearest its
//                 slot), opaque, while the screen shows only empty cells. The flow ramps up and
//                 decays; from u = 0.15 each character eases towards its slot while the flow carries
//                 it, so they stream on screen, and the empty points, matched then to the remaining
//                 slots (greedy, nearest first), ease out of their way, all in step so the screen
//                 stays evenly filled while they cross; exact by 0.9.
//
// Each point's landing time (uland) is when it last comes within LAND_NEAR cells of its slot; the
// character appears from then on (the landing style is main.c's). Under TRANS_REWIND every point
// decelerates into its slot together, so its landings bunch near the end whatever the threshold.
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "css_int.h"

#define STEPS_PER_S 120.0F
#define U_FIGHTERS 0.15F
#define U_HOME 0.45F
#define U_DONE 0.9F

typedef struct Mode { f32 kx, ky, a, ph, w; } Mode;
typedef struct FlowParams { f32 band, nband, sharp, col, swirl; } FlowParams;

static Mode s_modes[6];
static bool s_modes_ready;

static void seed_modes(void)
{
    u32 seed = 7;
    for (s32 i = 0; i < 6; i++) {
        f32 r[6];
        for (s32 k = 0; k < 6; k++) seed = (u32)(((u64)seed * 16807u) % 2147483647u), r[k] = (f32)seed / 2147483647.0F;
        f32 kx = 1.0F + floorf(r[0] * 2.0F), ky = 1.0F + floorf(r[1] * 2.0F);
        s_modes[i] = (Mode){ r[2] < 0.5F ? kx : -kx, ky, 0.5F + r[3], r[4] * 6.283185F, 0.2F + r[5] * 0.4F };
    }
    s_modes_ready = true;
}

static FlowParams mix_params(s32 mix)
{
    switch (mix) {
    case MIX_BANDS: return (FlowParams){ 1.6F, 3, 5, 0, 0 };
    case MIX_COLUMNS_SWIRL: return (FlowParams){ 0, 3, 5, 1.4F, 0.5F };
    case MIX_ALL: return (FlowParams){ 1.2F, 3, 5, 1.0F, 0.7F };
    case MIX_SWIRL: return (FlowParams){ 0, 3, 5, 0, 1.6F };
    default: return (FlowParams){ 1.4F, 3, 5, 0, 0.5F };
    }
}

static void vel(const Grid *g, const FlowParams *fp, f32 x, f32 y, f32 t, f32 *pu, f32 *pv)
{
    const f32 tx = (x - g->X0) / g->Lx * 6.283185F, ty = (y - g->Y0) / g->Ly * 6.283185F;
    f32 u = 0.0F, v = 0.0F;
    if (fp->band > 0.0F) {   // a square wave in y from odd harmonics: whole rows slide and wrap
        for (f32 h = 1.0F; h <= fp->sharp; h += 2.0F) u += (4.0F / ((f32)M_PI * h)) * sinf(h * (fp->nband * ty + 0.35F * t));
        u *= fp->band * g->R * 2.4F;
    }
    if (fp->col > 0.0F) {
        f32 c = 0.0F;
        for (f32 h = 1.0F; h <= fp->sharp; h += 2.0F) c += (4.0F / ((f32)M_PI * h)) * sinf(h * (2.0F * tx - 0.3F * t));
        v += c * fp->col * g->R * 2.4F;
    }
    if (fp->swirl > 0.0F) {   // low Fourier modes of the stream function drifting in phase
        for (s32 i = 0; i < 6; i++) {
            const Mode *m = &s_modes[i];
            f32 sn = sinf(m->kx * tx + m->ky * ty + m->ph + m->w * t) * m->a * fp->swirl * g->R * 0.55F;
            u += -sn * m->ky;
            v += sn * m->kx * (g->Ly / g->Lx);
        }
    }
    *pu = u, *pv = v;
}

static void rk2(const Grid *g, const FlowParams *fp, f32 *xy, s32 n, f32 t, f32 h)
{
    for (s32 q = 0; q < n; q++) {
        f32 x = xy[2 * q], y = xy[2 * q + 1], u1, v1, u2, v2;
        vel(g, fp, x, y, t, &u1, &v1);
        vel(g, fp, x + u1 * h * 0.5F, y + v1 * h * 0.5F, t + h * 0.5F, &u2, &v2);
        xy[2 * q] = x + u2 * h, xy[2 * q + 1] = y + v2 * h;
    }
}

static inline f32 torus_d(f32 d, f32 L) { return d - L * roundf(d / L); }
static inline f32 smooth(f32 x) { x = x < 0 ? 0 : x > 1 ? 1 : x; return x * x * (3.0F - 2.0F * x); }

// TRANS_SETTLE's flow speed over the timeline: up fast, hold, die away by u = 0.85.
static f32 envelope(f32 u)
{
    if (u < 0.2F) return smooth(u / 0.2F);
    if (u < U_HOME) return 1.0F;
    return 1.0F - smooth((u - U_HOME) / 0.4F);
}

typedef struct Pair { f32 d; s32 q, s; } Pair;
static int cmp_pair(const void *a, const void *b)
{
    f32 x = ((const Pair *)a)->d, y = ((const Pair *)b)->d;
    return (x > y) - (x < y);
}

// Match the points still without a home (home[q] < 0, at xy) to the free slots (point_of[s] < 0),
// nearest pairs first.
static void assign_homes(Flow *f, const Grid *g, const f32 *xy)
{
    const s32 n = g->n;
    const f32 cut = 3.0F * g->R, cut2 = cut * cut;
    s32 cap = n * 32, np = 0;
    Pair *pr = malloc((size_t)cap * sizeof *pr);
    for (s32 q = 0; q < n; q++) {
        if (f->home[q] >= 0) continue;
        for (s32 s = 0; s < n; s++) {
            if (f->point_of[s] >= 0) continue;
            f32 dx = torus_d(g->s[s].x - xy[2 * q], g->Lx), dy = torus_d(g->s[s].y - xy[2 * q + 1], g->Ly), d = dx * dx + dy * dy;
            if (d >= cut2) continue;
            if (np == cap) cap *= 2, pr = realloc(pr, (size_t)cap * sizeof *pr);
            pr[np++] = (Pair){ d, q, s };
        }
    }
    qsort(pr, (size_t)np, sizeof *pr, cmp_pair);
    for (s32 k = 0; k < np; k++)
        if (f->home[pr[k].q] < 0 && f->point_of[pr[k].s] < 0) f->home[pr[k].q] = pr[k].s, f->point_of[pr[k].s] = pr[k].q;
    free(pr);
    // The few left over (rare): nearest free slot, whatever the distance.
    for (s32 q = 0; q < n; q++) {
        if (f->home[q] >= 0) continue;
        s32 best = -1;
        f32 bd = 1e30F;
        for (s32 s = 0; s < n; s++) {
            if (f->point_of[s] >= 0) continue;
            f32 dx = torus_d(g->s[s].x - xy[2 * q], g->Lx), dy = torus_d(g->s[s].y - xy[2 * q + 1], g->Ly), d = dx * dx + dy * dy;
            if (d < bd) bd = d, best = s;
        }
        f->home[q] = best, f->point_of[best] = q;
    }
}

void flow_free(Flow *f)
{
    free(f->P), free(f->uland), free(f->home), free(f->point_of), free(f->fighter_of);
    memset(f, 0, sizeof *f);
}

static u64 fnv(u64 h, const void *p, size_t len)
{
    const unsigned char *b = (const unsigned char *)p;
    for (size_t i = 0; i < len; i++) h = (h ^ b[i]) * 0x100000001b3ull;
    return h;
}

// Everything flow_build reads: the points' homes, the torus, the characters' slots and the transition's parameters.
static u64 flow_key(const Grid *g, const Params *p)
{
    const f32 dims[9] = { g->W, g->H, g->R, g->X0, g->Y0, g->Lx, g->Ly, p->flow, p->dur };
    const s32 ints[4] = { g->n, g->ncell, p->trans, p->mix };
    u64 h = fnv(0xcbf29ce484222325ull, dims, sizeof dims);
    h = fnv(h, ints, sizeof ints);
    for (s32 q = 0; q < g->n; q++) h = fnv(h, &g->s[q].x, sizeof g->s[q].x), h = fnv(h, &g->s[q].y, sizeof g->s[q].y);
    if (g->ncell > 0) h = fnv(h, g->slot_of, (size_t)g->ncell * sizeof g->slot_of[0]);
    return h ? h : 1;
}

void flow_build(Flow *f, const Grid *g, const Params *p)
{
    // The same inputs again (the select screen back after a match with the same players, the same window): the timeline is a pure
    // function of them, so the one built last time is kept. Building it is 20 ms on an M5 and 50-90 ms on a Windows PC, all in one frame:
    // the select screen's first after a match (research/perf/rollback_pacing.md "WIN-CSSBACK").
    const u64 key = flow_key(g, p);
    if (f->P && f->key == key) {
        f->build_ms = 0.0F;
        return;
    }
    clock_t c0 = clock();
    if (!s_modes_ready) seed_modes();
    flow_free(f);
    f->key = key;
    const s32 n = g->n;
    s32 K = (s32)(p->dur * STEPS_PER_S + 0.5F);
    if (K < 8) K = 8;
    K += K & 1;
    f->n = n, f->K = K;
    f->P = malloc((size_t)(K + 1) * (size_t)n * 2 * sizeof *f->P);
    f->uland = malloc((size_t)n * sizeof *f->uland);
    f->home = malloc((size_t)n * sizeof *f->home);
    f->point_of = malloc((size_t)n * sizeof *f->point_of);
    f->fighter_of = malloc((size_t)n * sizeof *f->fighter_of);
    for (s32 q = 0; q < n; q++) f->fighter_of[q] = -1;
    const FlowParams fp = mix_params(p->mix);
    f32 *pos = malloc((size_t)n * 2 * sizeof *pos);
    for (s32 q = 0; q < n; q++) pos[2 * q] = g->s[q].x, pos[2 * q + 1] = g->s[q].y;
    memcpy(f->P, pos, (size_t)n * 2 * sizeof *pos);

    if (p->trans == TRANS_REWIND) {
        // Flow time s(u) = S (1 - cos 2 pi u) / 2: out to S at the midpoint and back, at rest at both ends.
        f32 s_prev = 0.0F;
        for (s32 k = 1; k <= K / 2; k++) {
            f32 s = p->flow * (1.0F - cosf(6.283185F * (f32)k / (f32)K)) * 0.5F, ds = s - s_prev;
            s32 nsub = (s32)ceilf(ds * STEPS_PER_S);
            if (nsub < 1) nsub = 1;
            for (s32 i = 0; i < nsub; i++) rk2(g, &fp, pos, n, s_prev + ds * (f32)i / (f32)nsub, ds / (f32)nsub);
            memcpy(f->P + (size_t)k * n * 2, pos, (size_t)n * 2 * sizeof *pos);
            s_prev = s;
        }
        for (s32 k = K / 2 + 1; k <= K; k++) memcpy(f->P + (size_t)k * n * 2, f->P + (size_t)(K - k) * n * 2, (size_t)n * 2 * sizeof *pos);
        for (s32 q = 0; q < n; q++) f->home[q] = q, f->point_of[q] = q;
        f->u_ident = 0.0F;
    } else {
        f32 integral = 0.0F;
        for (s32 k = 0; k < K; k++) integral += envelope(((f32)k + 0.5F) / (f32)K) / (f32)K;
        f32 tau = 0.0F;
        bool homed = false, fhomed = false;
        f32 *win = malloc((size_t)n * sizeof *win), *ustart = malloc((size_t)n * sizeof *ustart);
        for (s32 q = 0; q < n; q++) f->home[q] = -1, f->point_of[q] = -1, ustart[q] = U_FIGHTERS, win[q] = 1.0F;
        // Each character's point: the free off-screen cell nearest its slot (greedy, nearest pairs first).
        {
            const f32 R = g->R;
            s32 cap = 1024, np = 0;
            Pair *pr = malloc((size_t)cap * sizeof *pr);
            for (s32 c = 0; c < n; c++) {
                const Slot *o = &g->s[c];
                if (o->x > -1.05F * R && o->x < g->W + 1.05F * R && o->y > -1.05F * R && o->y < g->H + 1.05F * R) continue;
                for (s32 ft = 0; ft < g->ncell; ft++) {
                    s32 hs = g->slot_of[ft];
                    if (hs < 0) continue;
                    f32 dx = o->x - g->s[hs].x, dy = o->y - g->s[hs].y;
                    if (np == cap) cap *= 2, pr = realloc(pr, (size_t)cap * sizeof *pr);
                    pr[np++] = (Pair){ dx * dx + dy * dy, ft, c };
                }
            }
            qsort(pr, (size_t)np, sizeof *pr, cmp_pair);
            bool done[CSS_LAT_CELLS] = { 0 };
            for (s32 k = 0; k < np; k++) {
                s32 ft = pr[k].q, c = pr[k].s;
                if (done[ft] || f->fighter_of[c] >= 0) continue;
                done[ft] = true;
                f->fighter_of[c] = ft, f->home[c] = g->slot_of[ft], f->point_of[g->slot_of[ft]] = c, ustart[c] = U_FIGHTERS;
            }
            free(pr);
        }
        for (s32 k = 1; k <= K; k++) {
            f32 um = ((f32)k - 0.5F) / (f32)K, u = (f32)k / (f32)K;
            f32 dtau = envelope(um) * p->flow / integral / (f32)K;
            if (dtau > 0.0F) rk2(g, &fp, pos, n, tau, dtau);
            tau += dtau;
            f32 *out = f->P + (size_t)k * n * 2;
            // Easing windows, when a group starts homing: longer the farther the point has to go.
            // everything starts homing together (the empty points make room while the characters
            // come in); both groups are matched and timed at the same moment
            bool now_f = !fhomed && u >= U_FIGHTERS, now_e = now_f;
            if (now_f || now_e) {
                f32 *w = malloc((size_t)n * 2 * sizeof *w);
                for (s32 q = 0; q < n; q++)
                    w[2 * q] = g->X0 + fmodf(fmodf(pos[2 * q] - g->X0, g->Lx) + g->Lx, g->Lx),
                    w[2 * q + 1] = g->Y0 + fmodf(fmodf(pos[2 * q + 1] - g->Y0, g->Ly) + g->Ly, g->Ly);
                if (now_e) assign_homes(f, g, w);
                f32 dmax = 1e-3F;
                for (s32 q = 0; q < n; q++) {
                    const Slot *s = &g->s[f->home[q]];
                    f32 dx = torus_d(s->x - w[2 * q], g->Lx), dy = torus_d(s->y - w[2 * q + 1], g->Ly);
                    win[q] = sqrtf(dx * dx + dy * dy);
                    if (win[q] > dmax) dmax = win[q];
                }
                // the same window for every point: they all travel in step, so while characters and
                // empty cells cross, the screen stays evenly filled (staggering them by distance
                // lets the near empties clear out long before the far characters arrive)
                for (s32 q = 0; q < n; q++) win[q] = U_DONE - ustart[q];
                (void)dmax;
                free(w);
                fhomed |= now_f, homed |= now_e;
            }
            for (s32 q = 0; q < n; q++) {
                f32 x = pos[2 * q], y = pos[2 * q + 1];
                if (f->home[q] >= 0 && (f->fighter_of[q] >= 0 ? fhomed : homed)) {
                    const Slot *s = &g->s[f->home[q]];
                    f32 h = smooth((u - ustart[q]) / win[q]);
                    x += h * torus_d(s->x - x, g->Lx), y += h * torus_d(s->y - y, g->Ly);
                }
                out[2 * q] = x, out[2 * q + 1] = y;
            }
        }
        free(ustart);
        f->u_ident = U_FIGHTERS;
        free(win);
    }
    free(pos);

    const f32 near = p->trans == TRANS_REWIND ? 0.9F : 0.5F, near2 = near * near * g->R * g->R;
    for (s32 q = 0; q < n; q++) {
        const Slot *s = &g->s[f->home[q]];
        f32 ul = 0.0F;
        for (s32 k = K; k >= 0; k--) {
            const f32 *P = f->P + (size_t)k * n * 2 + 2 * q;
            f32 dx = torus_d(P[0] - s->x, g->Lx), dy = torus_d(P[1] - s->y, g->Ly);
            if (dx * dx + dy * dy >= near2) { ul = (f32)(k + 1) / (f32)K; break; }
        }
        f->uland[q] = ul > f->u_ident ? ul : f->u_ident;
    }
    f->build_ms = (f32)(clock() - c0) * 1000.0F / (f32)CLOCKS_PER_SEC;
}

void flow_sample(const Flow *f, const Grid *g, f32 u, f32 *xy)
{
    f32 x = u * (f32)f->K;
    s32 k = (s32)floorf(x);
    if (k < 0) k = 0;
    if (k > f->K - 1) k = f->K - 1;
    f32 t = x - (f32)k;
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    const f32 *a = f->P + (size_t)k * f->n * 2, *b = a + f->n * 2;
    for (s32 q = 0; q < f->n; q++) {
        f32 px = a[2 * q] + (b[2 * q] - a[2 * q]) * t, py = a[2 * q + 1] + (b[2 * q + 1] - a[2 * q + 1]) * t;
        xy[2 * q] = g->X0 + fmodf(fmodf(px - g->X0, g->Lx) + g->Lx, g->Lx);
        xy[2 * q + 1] = g->Y0 + fmodf(fmodf(py - g->Y0, g->Ly) + g->Ly, g->Ly);
    }
}
