// wiretrace.c — see wiretrace.h.
#include "wiretrace.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

static u32 wt_hash(u32 x)
{
    x ^= x >> 16, x *= 0x7feb352dU, x ^= x >> 15, x *= 0x846ca68bU, x ^= x >> 16;
    return x;
}
static f32 wt_rand(u32 *s)
{
    *s = wt_hash(*s + 0x9e3779b9U);
    return (f32)(*s >> 8) * (1.0F / 16777216.0F);
}
static f32 dot3(const f32 a[3], const f32 b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
static void cross3(const f32 a[3], const f32 b[3], f32 o[3])
{
    const f32 x = a[1] * b[2] - a[2] * b[1], y = a[2] * b[0] - a[0] * b[2], z = a[0] * b[1] - a[1] * b[0];
    o[0] = x, o[1] = y, o[2] = z;
}
static f32 norm3(f32 v[3])
{
    const f32 l = sqrtf(dot3(v, v));
    if (l > 1e-12F) v[0] /= l, v[1] /= l, v[2] /= l;
    return l;
}
static f32 dist3(const f32 a[3], const f32 b[3])
{
    const f32 d[3] = { a[0] - b[0], a[1] - b[1], a[2] - b[2] };
    return sqrtf(dot3(d, d));
}

// --- a hashed grid of points (cell coordinates kept per point, so a bucket shared by two cells is told apart) ------------------------------
typedef struct HGrid {
    f32 cell, o[3];
    u32 mask;
    s32 *head, *next;
    s32 (*ci)[3];
} HGrid;

static bool hg_init(HGrid *g, f32 cell, const f32 o[3], u32 n)
{
    u32 nb = 64;
    while (nb < 2u * n && nb < (1u << 22)) nb <<= 1;
    g->cell = cell, g->mask = nb - 1u;
    memcpy(g->o, o, sizeof g->o);
    g->head = malloc(sizeof(s32) * nb), g->next = malloc(sizeof(s32) * (n ? n : 1)), g->ci = malloc(sizeof(s32[3]) * (n ? n : 1));
    if (!g->head || !g->next || !g->ci) return false;
    for (u32 i = 0; i < nb; i++) g->head[i] = -1;
    return true;
}
static void hg_free(HGrid *g) { free(g->head), free(g->next), free(g->ci), memset(g, 0, sizeof *g); }
static void hg_cell(const HGrid *g, const f32 p[3], s32 c[3])
{
    for (s32 k = 0; k < 3; k++) c[k] = (s32)floorf((p[k] - g->o[k]) / g->cell);
}
static u32 hg_bucket(const HGrid *g, const s32 c[3]) { return wt_hash((u32)c[0] * 73856093U ^ (u32)c[1] * 19349663U ^ (u32)c[2] * 83492791U) & g->mask; }
static void hg_add(HGrid *g, s32 i, const f32 p[3])
{
    hg_cell(g, p, g->ci[i]);
    const u32 b = hg_bucket(g, g->ci[i]);
    g->next[i] = g->head[b], g->head[b] = i;
}

// --- the head and the hands, from the skeleton (the same reading as nightwcu.c's limb rule: the hips, the spine to the chest) ------------
// `axis`: the spine's direction (hips to chest) when there is one, else left as it was.
static s32 regions(const f32 (*jp)[3], const s16 *par, s32 n, f32 out[3][4], f32 axis[3])
{
    if (!jp || !par || n < 4) return 0;
    s32 *cnt = calloc((size_t)n, sizeof(s32)), *nsig = calloc((size_t)n, sizeof(s32));
    f32 *reach = calloc((size_t)n, sizeof(f32));
    s32 got = 0;
    if (!cnt || !nsig || !reach) goto done;
    f32 lo[3] = { 1e30F, 1e30F, 1e30F }, hi[3] = { -1e30F, -1e30F, -1e30F };
    for (s32 j = 0; j < n; j++)
        for (s32 k = 0; k < 3; k++) lo[k] = fminf(lo[k], jp[j][k]), hi[k] = fmaxf(hi[k], jp[j][k]);
    const f32 H = fmaxf(dist3(lo, hi), 1e-3F);
    for (s32 j = 0; j < n; j++)
        for (s32 a = par[j], g = 0; a >= 0 && a < n && g < n; a = par[a], g++) cnt[a]++, reach[a] = fmaxf(reach[a], dist3(jp[j], jp[a]));
#define SIG(j) (par[j] >= 0 && par[j] < n && reach[j] + dist3(jp[j], jp[par[j]]) >= 0.18F * H)
    for (s32 j = 0; j < n; j++)
        if (SIG(j)) nsig[par[j]]++;
    s32 hip = -1, bd = 1 << 30;
    for (s32 j = 0; j < n; j++) {
        if (nsig[j] < 2) continue;
        s32 d = 0;
        for (s32 a = par[j]; a >= 0 && a < n && d < n; a = par[a]) d++;
        if (d < bd) bd = d, hip = j;
    }
    if (hip < 0) goto done;
    s32 chest = hip;
    for (s32 g = 0; g < n; g++) {
        s32 next = -1;
        for (s32 j = 0; j < n; j++)
            if (par[j] == chest && SIG(j) && (next < 0 || cnt[j] > cnt[next])) next = j;
        if (next < 0) break;
        chest = next;
        if (nsig[chest] >= 2) break;
    }
    if (chest == hip) goto done;
    f32 up[3] = { jp[chest][0] - jp[hip][0], jp[chest][1] - jp[hip][1], jp[chest][2] - jp[hip][2] };
    if (norm3(up) < 1e-6F) up[0] = 0.0F, up[1] = 1.0F, up[2] = 0.0F;
    memcpy(axis, up, sizeof up);
    // the chest's significant children: the one most along the spine is the neck (the head beyond it), the two that reach farthest of the rest the arms
    s32 ch[16], nch = 0;
    f32 score[16];
    for (s32 j = 0; j < n && nch < 16; j++) {
        if (par[j] != chest || !SIG(j)) continue;
        f32 c[3] = { 0, 0, 0 };
        s32 m = 0;
        for (s32 i = 0; i < n; i++) {   // (the subtree's middle)
            s32 a = i, g = 0;
            while (a >= 0 && a < n && a != j && g < n) a = par[a], g++;
            if (a == j) c[0] += jp[i][0], c[1] += jp[i][1], c[2] += jp[i][2], m++;
        }
        for (s32 k = 0; k < 3; k++) c[k] = c[k] / (f32)(m ? m : 1) - jp[chest][k];
        norm3(c);
        ch[nch] = j, score[nch++] = dot3(c, up);
    }
    s32 head = -1;
    for (s32 i = 0; i < nch; i++)
        if (score[i] > 0.3F && (head < 0 || score[i] > score[head])) head = i;
    s32 arm[2] = { -1, -1 };
    for (s32 i = 0; i < nch; i++) {
        if (i == head) continue;
        const f32 r = reach[ch[i]];
        if (arm[0] < 0 || r > reach[ch[arm[0]]]) arm[1] = arm[0], arm[0] = i;
        else if (arm[1] < 0 || r > reach[ch[arm[1]]]) arm[1] = i;
    }
    const s32 pick[3] = { head, arm[0], arm[1] };
    for (s32 q = 0; q < 3; q++) {
        if (pick[q] < 0) continue;
        const s32 r = ch[pick[q]];
        f32 dmax = 0.0F;
        for (s32 i = 0; i < n; i++) {
            s32 a = i, g = 0;
            while (a >= 0 && a < n && a != r && g < n) a = par[a], g++;
            if (a == r) dmax = fmaxf(dmax, dist3(jp[i], jp[chest]));
        }
        const f32 from = dmax * (q == 0 ? 0.4F : 0.75F);   // (the head: beyond the neck's first part; a hand: the arm's last quarter)
        f32 c[3] = { 0, 0, 0 };
        s32 m = 0;
        for (s32 i = 0; i < n; i++) {
            s32 a = i, g = 0;
            while (a >= 0 && a < n && a != r && g < n) a = par[a], g++;
            if (a == r && dist3(jp[i], jp[chest]) >= from) c[0] += jp[i][0], c[1] += jp[i][1], c[2] += jp[i][2], m++;
        }
        if (!m) continue;
        for (s32 k = 0; k < 3; k++) c[k] /= (f32)m;
        f32 sp = 0.0F;
        for (s32 i = 0; i < n; i++) {
            s32 a = i, g = 0;
            while (a >= 0 && a < n && a != r && g < n) a = par[a], g++;
            if (a == r && dist3(jp[i], jp[chest]) >= from) sp = fmaxf(sp, dist3(jp[i], c));
        }
        f32 *o = out[got++];
        o[0] = c[0], o[1] = c[1], o[2] = c[2];
        o[3] = q == 0 ? fminf(fmaxf(sp + 0.05F * H, 0.08F * H), 0.30F * H) : fminf(fmaxf(sp + 0.04F * H, 0.06F * H), 0.18F * H);
    }
#undef SIG
done:
    free(cnt), free(nsig), free(reach);
    return got;
}

static f32 boost_at(const f32 p[3], const f32 (*rg)[4], s32 nr, f32 boost)
{
    f32 w = 0.0F;
    for (s32 i = 0; i < nr; i++) {
        const f32 d = dist3(p, rg[i]), r = rg[i][3];
        const f32 x = (1.25F * r - d) / (0.45F * r);   // (whole inside 0.8 r, none past 1.25 r)
        const f32 s = x <= 0.0F ? 0.0F : x >= 1.0F ? 1.0F : x * x * (3.0F - 2.0F * x);
        w = fmaxf(w, s);
    }
    return 1.0F + (boost - 1.0F) * w;
}

// The nearest bone segment's direction, the point on it nearest p and its length (none: up, the middle `mid` and 0).
static void nearest_bone(const f32 p[3], const f32 (*jp)[3], const s16 *par, s32 nj, f32 minlen, const f32 mid[3], f32 dir[3], f32 at[3], f32 *len)
{
    f32 bd = 1e30F;
    *len = 0.0F;
    dir[0] = 0.0F, dir[1] = 1.0F, dir[2] = 0.0F;
    memcpy(at, mid, sizeof(f32) * 3);
    for (s32 j = 0; j < nj; j++) {
        const s32 q = par[j];
        if (q < 0 || q >= nj) continue;
        f32 e[3] = { jp[j][0] - jp[q][0], jp[j][1] - jp[q][1], jp[j][2] - jp[q][2] };
        const f32 ee = dot3(e, e);
        if (ee < minlen * minlen) continue;
        const f32 r[3] = { p[0] - jp[q][0], p[1] - jp[q][1], p[2] - jp[q][2] };
        f32 t = dot3(r, e) / ee;
        t = t < 0.0F ? 0.0F : t > 1.0F ? 1.0F : t;
        const f32 c[3] = { jp[q][0] + e[0] * t, jp[q][1] + e[1] * t, jp[q][2] + e[2] * t };
        const f32 d = dist3(p, c);
        if (d < bd) {
            bd = d, *len = sqrtf(ee);
            memcpy(at, c, sizeof c);
            norm3(e);
            memcpy(dir, e, sizeof e);
        }
    }
}

typedef struct Seg { f32 c[3], L, d[3], ph; } Seg;

// The grid: cells `g` wide (grown while there would be more than 60000, or, with `fit` set, while the set would not fit in `cap`); a
// segment listed in every cell whose middle is within the margin `m` (front, back and the drift) plus the cell's half diagonal of it.
// Writes out->p, cells, texels and the most entries in a cell (the shader reads the first 96 of a cell).
static bool grid_write(const Seg *sg, u32 na, f32 g, f32 m, f32 *tex, u32 base, u32 cap, u32 fit, WtrSet *out)
{
    f32 glo[3] = { 1e30F, 1e30F, 1e30F }, ghi[3] = { -1e30F, -1e30F, -1e30F };
    for (u32 s = 0; s < na; s++)
        for (s32 k = 0; k < 3; k++) {
            const f32 e = fabsf(sg[s].d[k]) * sg[s].L + m;
            glo[k] = fminf(glo[k], sg[s].c[k] - e), ghi[k] = fmaxf(ghi[k], sg[s].c[k] + e);
        }
    for (u32 tries = 0;; tries++) {
        s32 dm[3];
        for (;;) {
            for (s32 k = 0; k < 3; k++) dm[k] = (s32)ceilf((ghi[k] - glo[k]) / g) + 1;
            if ((u64)dm[0] * (u64)dm[1] * (u64)dm[2] <= 60000u) break;
            g *= 1.25F;
        }
        const u32 ncell = (u32)(dm[0] * dm[1] * dm[2]);
        u32 *cnt = calloc(ncell, sizeof(u32)), *fill = calloc(ncell, sizeof(u32));
        if (!cnt || !fill) {
            free(cnt), free(fill);
            return false;
        }
        const f32 reach = m + 0.866F * g;
        u64 nent = 0;
        bool grow = false;
        for (s32 pass = 0; pass < 2 && !grow; pass++) {
            for (u32 s = 0; s < na; s++) {
                const Seg *o = &sg[s];
                s32 c0[3], c1[3];
                for (s32 k = 0; k < 3; k++) {
                    const f32 e = fabsf(o->d[k]) * o->L + m;
                    c0[k] = (s32)floorf((o->c[k] - e - glo[k]) / g), c1[k] = (s32)floorf((o->c[k] + e - glo[k]) / g);
                    c0[k] = c0[k] < 0 ? 0 : c0[k], c1[k] = c1[k] >= dm[k] ? dm[k] - 1 : c1[k];
                }
                for (s32 z = c0[2]; z <= c1[2]; z++)
                    for (s32 y = c0[1]; y <= c1[1]; y++)
                        for (s32 x = c0[0]; x <= c1[0]; x++) {
                            const f32 cc[3] = { glo[0] + ((f32)x + 0.5F) * g, glo[1] + ((f32)y + 0.5F) * g, glo[2] + ((f32)z + 0.5F) * g };
                            const f32 r[3] = { cc[0] - o->c[0], cc[1] - o->c[1], cc[2] - o->c[2] };
                            f32 t = dot3(r, o->d);
                            t = t < -o->L ? -o->L : t > o->L ? o->L : t;
                            const f32 q[3] = { o->c[0] + o->d[0] * t, o->c[1] + o->d[1] * t, o->c[2] + o->d[2] * t };
                            if (dist3(cc, q) > reach) continue;
                            const u32 ci = (u32)(x + dm[0] * (y + dm[1] * z));
                            if (pass == 0) {
                                cnt[ci]++, nent++;
                            } else {
                                const u32 at = fill[ci] + 2u * (--cnt[ci]);
                                f32 *a = tex + 4u * (size_t)at, *b = a + 4;
                                a[0] = o->c[0], a[1] = o->c[1], a[2] = o->c[2], a[3] = o->L;
                                b[0] = o->d[0], b[1] = o->d[1], b[2] = o->d[2], b[3] = o->ph;
                            }
                        }
            }
            if (pass == 0) {
                const u64 need = (u64)ncell + 2u * nent;
                if ((u64)base + need > (u64)cap) {
                    if (fit && tries < 12) grow = true;
                    else {
                        free(cnt), free(fill);
                        return false;
                    }
                    break;
                }
                u32 at = base + ncell, most = 0;
                for (u32 i = 0; i < ncell; i++) {
                    f32 *h = tex + 4u * (size_t)(base + i);
                    fill[i] = at;
                    h[0] = (f32)at, h[1] = (f32)cnt[i], h[2] = 0.0F, h[3] = 0.0F;
                    at += 2u * cnt[i];
                    most = cnt[i] > most ? cnt[i] : most;
                }
                out->texels = (u32)need, out->most = most;
            }
        }
        free(cnt), free(fill);
        if (grow) {
            g *= 1.25F;
            continue;
        }
        out->p[0] = glo[0], out->p[1] = glo[1], out->p[2] = glo[2], out->p[3] = g;
        out->p[4] = (f32)dm[0], out->p[5] = (f32)dm[1], out->p[6] = (f32)dm[2], out->p[7] = (f32)base;
        out->cells = ncell;
        return true;
    }
}

bool wiretrace_build(const f32 *tri, u32 ntri, const f32 (*jp)[3], const s16 *jpar, s32 nj, const WtrCfg *c, f32 *tex, u32 base, u32 cap,
                     WtrSet *out)
{
    memset(out, 0, sizeof *out);
    if (!tri || !ntri || !c || !tex || c->lines < 4.0F || base >= cap) return false;
    bool ok = false;
    f64 *cdf = malloc(sizeof(f64) * ntri);
    f32 (*cp)[3] = NULL, (*cn)[3] = NULL, *ar = NULL;
    s32 *acc = NULL;
    Seg *sg = NULL;
    HGrid ga, gc;
    memset(&ga, 0, sizeof ga), memset(&gc, 0, sizeof gc);
    if (!cdf) return false;
    // the triangles' areas (a cumulative table to draw points by area), the bounds
    f64 A = 0.0;
    f32 lo[3] = { 1e30F, 1e30F, 1e30F }, hi[3] = { -1e30F, -1e30F, -1e30F };
    f64 mid64[3] = { 0, 0, 0 };
    for (u32 i = 0; i < ntri; i++) {
        const f32 *t = tri + (size_t)i * 9u;
        bool fin = true;
        for (s32 k = 0; k < 9; k++) fin = fin && isfinite(t[k]) && fabsf(t[k]) < 1e7F;
        f32 a = 0.0F;
        if (fin) {
            const f32 e1[3] = { t[3] - t[0], t[4] - t[1], t[5] - t[2] }, e2[3] = { t[6] - t[0], t[7] - t[1], t[8] - t[2] };
            f32 x[3];
            cross3(e1, e2, x);
            a = 0.5F * sqrtf(dot3(x, x));
            for (s32 k = 0; k < 9; k++) lo[k % 3] = fminf(lo[k % 3], t[k]), hi[k % 3] = fmaxf(hi[k % 3], t[k]);
            for (s32 k = 0; k < 3; k++) mid64[k] += (f64)a * (t[k] + t[3 + k] + t[6 + k]) / 3.0;
        }
        A += (f64)a;
        cdf[i] = A;
    }
    if (!(A > 0.0)) goto done;
    const f32 mid[3] = { (f32)(mid64[0] / A), (f32)(mid64[1] / A), (f32)(mid64[2] / A) };
    const f32 boost = fmaxf(c->boost, 1.0F);
    f32 rg[3][4];
    f32 axis[3] = { 0.0F, 1.0F, 0.0F };
    const s32 nr0 = regions(jp, jpar, nj, rg, axis), nr = boost > 1.0F ? nr0 : 0;
    f32 jlo[3] = { 1e30F, 1e30F, 1e30F }, jhi[3] = { -1e30F, -1e30F, -1e30F };
    for (s32 j = 0; j < nj; j++)
        for (s32 k = 0; k < 3; k++) jlo[k] = fminf(jlo[k], jp[j][k]), jhi[k] = fmaxf(jhi[k], jp[j][k]);
    const f32 jsize = nj > 1 ? dist3(jlo, jhi) : dist3(lo, hi);
    // the candidates: points drawn by area, each with its triangle's normal
    const u32 M = (u32)fminf(fmaxf(c->lines * 14.0F, 256.0F), 40000.0F);
    cp = malloc(sizeof(f32[3]) * M), cn = malloc(sizeof(f32[3]) * M), ar = malloc(sizeof(f32) * M), acc = malloc(sizeof(s32) * M);
    if (!cp || !cn || !ar || !acc) goto done;
    u32 rs = wt_hash(c->seed * 2654435761U + 17U);
    for (u32 i = 0; i < M; i++) {
        const f64 u = (f64)wt_rand(&rs) * A;
        u32 a = 0, b = ntri - 1u;
        while (a < b) {
            const u32 m = (a + b) / 2u;
            if (cdf[m] < u) a = m + 1u;
            else b = m;
        }
        const f32 *t = tri + (size_t)a * 9u;
        f32 r1 = sqrtf(wt_rand(&rs)), r2 = wt_rand(&rs);
        const f32 w0 = 1.0F - r1, w1 = r1 * (1.0F - r2), w2 = r1 * r2;
        for (s32 k = 0; k < 3; k++) cp[i][k] = w0 * t[k] + w1 * t[3 + k] + w2 * t[6 + k];
        const f32 e1[3] = { t[3] - t[0], t[4] - t[1], t[5] - t[2] }, e2[3] = { t[6] - t[0], t[7] - t[1], t[8] - t[2] };
        cross3(e1, e2, cn[i]);
        if (norm3(cn[i]) <= 1e-12F) cn[i][0] = 0.0F, cn[i][1] = 1.0F, cn[i][2] = 0.0F;
    }
    // the Poisson-disc spacing: candidates taken in turn while none taken is nearer than the pair's mean radius (a region's radius over
    // the square root of its boost); the spacing is refit to the asked count (dart throwing takes about two thirds of a full packing)
    f32 rho = sqrtf((f32)A / c->lines) * 0.80F;
    u32 na = 0;
    for (s32 it = 0; it < 4; it++) {
        hg_free(&ga);
        if (!hg_init(&ga, rho, lo, M)) goto done;
        na = 0;
        for (u32 i = 0; i < M; i++) {
            const f32 r = rho / sqrtf(boost_at(cp[i], (const f32(*)[4])rg, nr, boost));
            s32 ce[3];
            hg_cell(&ga, cp[i], ce);
            bool near = false;
            for (s32 dz = -1; dz <= 1 && !near; dz++)
                for (s32 dy = -1; dy <= 1 && !near; dy++)
                    for (s32 dx = -1; dx <= 1 && !near; dx++) {
                        const s32 q[3] = { ce[0] + dx, ce[1] + dy, ce[2] + dz };
                        for (s32 k = ga.head[hg_bucket(&ga, q)]; k >= 0; k = ga.next[k]) {
                            if (ga.ci[k][0] != q[0] || ga.ci[k][1] != q[1] || ga.ci[k][2] != q[2]) continue;
                            const f32 rr = 0.5F * (r + ar[acc[k]]);
                            if (dist3(cp[i], cp[acc[k]]) < rr) { near = true; break; }
                        }
                    }
            if (near) continue;
            ar[i] = r, acc[na] = (s32)i;
            hg_add(&ga, (s32)na, cp[i]);
            na++;
        }
        const f32 want = c->lines;
        if (fabsf((f32)na - want) < 0.06F * want || it == 3) break;
        rho *= sqrtf((f32)na / want);
    }
    if (!na) goto done;
    // smoothed normals: the candidates within half a spacing that face the same way
    if (!hg_init(&gc, 0.5F * rho, lo, M)) goto done;
    for (u32 i = 0; i < M; i++) hg_add(&gc, (s32)i, cp[i]);
    sg = malloc(sizeof(Seg) * na);
    if (!sg) goto done;
    const f32 minbone = 0.02F * jsize;
    for (u32 s = 0; s < na; s++) {
        const s32 i = acc[s];
        const f32 *p = cp[i];
        const f32 rl = ar[i];
        f32 n[3] = { 0, 0, 0 };
        s32 ce[3];
        hg_cell(&gc, p, ce);
        for (s32 dz = -1; dz <= 1; dz++)
            for (s32 dy = -1; dy <= 1; dy++)
                for (s32 dx = -1; dx <= 1; dx++) {
                    const s32 q[3] = { ce[0] + dx, ce[1] + dy, ce[2] + dz };
                    for (s32 k = gc.head[hg_bucket(&gc, q)]; k >= 0; k = gc.next[k]) {
                        if (gc.ci[k][0] != q[0] || gc.ci[k][1] != q[1] || gc.ci[k][2] != q[2]) continue;
                        if (dot3(cn[k], cn[i]) > 0.3F && dist3(cp[k], p) < 0.5F * rho) n[0] += cn[k][0], n[1] += cn[k][1], n[2] += cn[k][2];
                    }
                }
        if (norm3(n) < 1e-6F) memcpy(n, cn[i], sizeof n);
        // outward: away from the nearest bone (the winding's sign is not trusted)
        f32 bdir[3], bat[3], blen;
        nearest_bone(p, jp, jpar, nj, minbone, mid, bdir, bat, &blen);
        const f32 ow[3] = { p[0] - bat[0], p[1] - bat[1], p[2] - bat[2] };
        if (dot3(n, ow) < 0.0F) n[0] = -n[0], n[1] = -n[1], n[2] = -n[2];
        {   // a bone short for how far the surface lies from it (a round body round a stub): its direction says little there, the spine's instead
            const f32 x = fminf(fmaxf((sqrtf(dot3(ow, ow)) / fmaxf(blen, 1e-6F) - 0.6F) / 0.8F, 0.0F), 1.0F), wb = x * x * (3.0F - 2.0F * x);
            const f32 sg = dot3(bdir, axis) < 0.0F ? -1.0F : 1.0F;
            for (s32 k = 0; k < 3; k++) bdir[k] = bdir[k] * (1.0F - wb) + axis[k] * sg * wb;
            if (norm3(bdir) < 1e-6F) memcpy(bdir, axis, sizeof bdir);
        }
        // the direction: along the bone (or across it), in the surface's plane, turned a little about the normal and out of the surface
        f32 ta[3] = { bdir[0] - n[0] * dot3(bdir, n), bdir[1] - n[1] * dot3(bdir, n), bdir[2] - n[2] * dot3(bdir, n) };
        if (norm3(ta) < 0.2F) {
            const f32 ax[3] = { fabsf(n[0]) < 0.8F ? 1.0F : 0.0F, fabsf(n[0]) < 0.8F ? 0.0F : 1.0F, 0.0F };
            cross3(n, ax, ta);
            norm3(ta);
        }
        u32 hs = wt_hash(c->seed ^ (u32)s * 0x9E3779B1U ^ 0x5bd1e995U);
        f32 d[3];
        if (wt_rand(&hs) < c->cross) cross3(n, ta, d);
        else memcpy(d, ta, sizeof d);
        {
            const f32 a = c->jit_ang * (2.0F * wt_rand(&hs) - 1.0F), ca = cosf(a), sa = sinf(a);
            f32 nd[3];
            cross3(n, d, nd);
            for (s32 k = 0; k < 3; k++) d[k] = d[k] * ca + nd[k] * sa;
            const f32 b = 0.2F * c->jit_ang * (2.0F * wt_rand(&hs) - 1.0F), cb = cosf(b), sb = sinf(b);
            for (s32 k = 0; k < 3; k++) d[k] = d[k] * cb + n[k] * sb;
            norm3(d);
        }
        const f32 off = rl * c->jit_pos * (1.25F * wt_rand(&hs) - 0.25F);
        Seg *o = &sg[s];
        for (s32 k = 0; k < 3; k++) o->c[k] = p[k] + n[k] * off, o->d[k] = d[k];
        o->L = c->len * rl * (0.75F + 0.5F * wt_rand(&hs));
        o->ph = wt_rand(&hs);
    }
    {
        const f32 front = c->front * rho, back = c->back * rho;
        const f32 m = fmaxf(front, back) + fmaxf(c->drift, 0.0F) * rho * 1.8F + 0.05F * rho;
        if (!grid_write(sg, na, rho, m, tex, base, cap, 0u, out)) goto done;
        out->front = front, out->back = back, out->spacing = rho, out->lines = na, out->regions = nr;
        ok = true;
    }
done:
    hg_free(&ga), hg_free(&gc);
    free(cdf), free(cp), free(cn), free(ar), free(acc), free(sg);
    return ok;
}

#ifndef WT_WELD
#define WT_WELD 2e-5F   // (the weld's reach, a share of the body's size)
#endif

// --- the walk -----------------------------------------------------------------------------------------------------------------------------
static int cmp_u64(const void *a, const void *b)
{
    const u64 x = *(const u64 *)a, y = *(const u64 *)b;
    return x < y ? -1 : x > y;
}
static u32 uf_find(u32 *p, u32 x)
{
    while (p[x] != x) p[x] = p[p[x]], x = p[x];
    return x;
}

bool wiretrace_walk(const f32 *tri, u32 ntri, const WtrWalkCfg *c, f32 *tex, u32 base, u32 cap, WtrSet *out)
{
    memset(out, 0, sizeof *out);
    if (!tri || !ntri || !c || !tex || base >= cap || ntri > (1u << 24)) return false;
    bool ok = false;
    const u32 np = 3u * ntri;
    u32 *wid = malloc(sizeof(u32) * np);
    f32 (*vp)[3] = malloc(sizeof(f32[3]) * np);
    u64 *key = malloc(sizeof(u64) * np);
    f64 *cdf = malloc(sizeof(f64) * ntri);
    u32 *off = NULL, *adj = NULL, *uf = NULL, *csz = NULL, *cand = NULL, *tk = NULL, *tpath = NULL, *tfrom = NULL;
    u8 *taken = NULL, *touched = NULL;
    f32 *mind = NULL;
    Seg *sg = NULL;
    HGrid gw;
    memset(&gw, 0, sizeof gw);
    if (!wid || !vp || !key || !cdf) goto done;
    // the bounds and the triangles' areas (a cumulative table: the first seed by area)
    f32 lo[3] = { 1e30F, 1e30F, 1e30F }, hi[3] = { -1e30F, -1e30F, -1e30F };
    f64 A = 0.0;
    for (u32 i = 0; i < ntri; i++) {
        const f32 *t = tri + (size_t)i * 9u;
        bool fin = true;
        for (s32 k = 0; k < 9; k++) fin = fin && isfinite(t[k]) && fabsf(t[k]) < 1e7F;
        f32 a = 0.0F;
        if (fin) {
            for (s32 k = 0; k < 9; k++) lo[k % 3] = fminf(lo[k % 3], t[k]), hi[k % 3] = fmaxf(hi[k % 3], t[k]);
            const f32 e1[3] = { t[3] - t[0], t[4] - t[1], t[5] - t[2] }, e2[3] = { t[6] - t[0], t[7] - t[1], t[8] - t[2] };
            f32 x[3];
            cross3(e1, e2, x);
            a = 0.5F * sqrtf(dot3(x, x));
        }
        A += (f64)a, cdf[i] = A;
    }
    if (!(A > 0.0)) goto done;
    // the weld: corners within eps of one another are one (eps a small share of the body's size)
    const f32 eps = fmaxf(dist3(lo, hi) * WT_WELD, 1e-6F);
    if (!hg_init(&gw, eps, lo, np)) goto done;
    u32 nv = 0;
    for (u32 i = 0; i < ntri; i++) {
        const f32 *t = tri + (size_t)i * 9u;
        const bool fin = cdf[i] > (i ? cdf[i - 1] : 0.0);   // (a triangle with area: finite and not degenerate)
        for (u32 q = 0; q < 3; q++) {
            const u32 pi = 3u * i + q;
            wid[pi] = 0xffffffffu;
            if (!fin) continue;
            const f32 *p = t + 3u * q;
            s32 ce[3];
            hg_cell(&gw, p, ce);
            for (s32 dz = -1; dz <= 1 && wid[pi] == 0xffffffffu; dz++)
                for (s32 dy = -1; dy <= 1 && wid[pi] == 0xffffffffu; dy++)
                    for (s32 dx = -1; dx <= 1 && wid[pi] == 0xffffffffu; dx++) {
                        const s32 qc[3] = { ce[0] + dx, ce[1] + dy, ce[2] + dz };
                        for (s32 k = gw.head[hg_bucket(&gw, qc)]; k >= 0; k = gw.next[k]) {
                            if (gw.ci[k][0] != qc[0] || gw.ci[k][1] != qc[1] || gw.ci[k][2] != qc[2]) continue;
                            if (dist3(vp[k], p) <= eps) { wid[pi] = (u32)k; break; }
                        }
                    }
            if (wid[pi] == 0xffffffffu) {
                memcpy(vp[nv], p, sizeof(f32) * 3);
                hg_add(&gw, (s32)nv, p);
                wid[pi] = nv++;
            }
        }
    }
    // the edges: each corner pair once (sorted keys), then each corner's edges
    u32 ne = 0;
    for (u32 i = 0; i < ntri; i++)
        for (u32 q = 0; q < 3; q++) {
            const u32 a = wid[3u * i + q], b = wid[3u * i + (q + 1u) % 3u];
            if (a == 0xffffffffu || b == 0xffffffffu || a == b) continue;
            key[ne++] = a < b ? (u64)a << 32 | b : (u64)b << 32 | a;
        }
    qsort(key, ne, sizeof(u64), cmp_u64);
    {
        u32 w = 0;
        for (u32 i = 0; i < ne; i++)
            if (!w || key[i] != key[w - 1]) key[w++] = key[i];
        ne = w;
    }
    if (ne < 2u) goto done;
#define EA(e) ((u32)(key[e] >> 32))
#define EB(e) ((u32)(key[e] & 0xffffffffu))
    off = calloc(nv + 1u, sizeof(u32)), adj = malloc(sizeof(u32) * 2u * ne), uf = malloc(sizeof(u32) * nv), csz = calloc(nv, sizeof(u32));
    taken = calloc(ne, 1), touched = calloc(nv, 1), cand = malloc(sizeof(u32) * nv), mind = malloc(sizeof(f32) * nv);
    if (!off || !adj || !uf || !csz || !taken || !touched || !cand || !mind) goto done;
    for (u32 e = 0; e < ne; e++) off[EA(e) + 1u]++, off[EB(e) + 1u]++;
    for (u32 v = 0; v < nv; v++) off[v + 1u] += off[v];
    {
        u32 *fl = malloc(sizeof(u32) * nv);
        if (!fl) goto done;
        memcpy(fl, off, sizeof(u32) * nv);
        for (u32 e = 0; e < ne; e++) adj[fl[EA(e)]++] = e, adj[fl[EB(e)]++] = e;
        free(fl);
    }
    // the parts (connected corners) and their edges: the seeds only on a part big enough to walk
    for (u32 v = 0; v < nv; v++) uf[v] = v;
    for (u32 e = 0; e < ne; e++) {
        const u32 a = uf_find(uf, EA(e)), b = uf_find(uf, EB(e));
        if (a != b) uf[a] = b;
    }
    u32 big = 0;
    for (u32 e = 0; e < ne; e++) { const u32 r = ++csz[uf_find(uf, EA(e))]; big = r > big ? r : big; }
    const u32 K = (u32)fminf(fmaxf(c->seeds, 1.0F), 64.0F);
    u32 budget = c->edges > 1.0F ? (u32)c->edges : (u32)(fmaxf(c->edges, 0.0F) * (f32)ne);
    if (c->edges <= 1.0F && c->max_edges >= 1.0F && (f32)budget > c->max_edges) budget = (u32)c->max_edges;
    budget = budget < 1u ? 1u : budget > ne ? ne : budget;
    const u32 need_part = (u32)fminf((f32)budget / (f32)K, 0.25F * (f32)big);
    u32 ncand = 0;
    for (u32 v = 0; v < nv; v++)
        if (off[v + 1u] > off[v] && csz[uf_find(uf, v)] >= need_part) cand[ncand++] = v;
    if (!ncand) goto done;
    // the seeds: the first a corner of a triangle drawn by area (on a big part), each next the candidate farthest from those taken
    u32 rs = wt_hash(c->seed * 2654435761U + 0x51ed27U);
    u32 seedv[64], ns = 0;
    {
        u32 first = cand[wt_hash(c->seed ^ 0xa5a5a5a5U) % ncand];
        for (s32 tries = 0; tries < 64; tries++) {
            const f64 u = (f64)wt_rand(&rs) * A;
            u32 a = 0, b = ntri - 1u;
            while (a < b) {
                const u32 m = (a + b) / 2u;
                if (cdf[m] < u) a = m + 1u;
                else b = m;
            }
            const u32 v = wid[3u * a + (u32)(wt_rand(&rs) * 2.999F)];
            if (v != 0xffffffffu && off[v + 1u] > off[v] && csz[uf_find(uf, v)] >= need_part) { first = v; break; }
        }
        seedv[ns++] = first;
        for (u32 i = 0; i < ncand; i++) mind[i] = dist3(vp[cand[i]], vp[first]);
        while (ns < K) {
            u32 bi = 0;
            for (u32 i = 1; i < ncand; i++)
                if (mind[i] > mind[bi]) bi = i;
            if (!(mind[bi] > 0.0F)) break;
            seedv[ns++] = cand[bi];
            for (u32 i = 0; i < ncand; i++) mind[i] = fminf(mind[i], dist3(vp[cand[i]], vp[cand[bi]]));
        }
    }
    // the walkers, in turns
    tk = malloc(sizeof(u32) * budget), tpath = malloc(sizeof(u32) * budget), tfrom = malloc(sizeof(u32) * budget);
    if (!tk || !tpath || !tfrom) goto done;
    struct { u32 v, path; f32 d[3]; bool on, moved; } wk[64];
    u32 npath = 0, nt = 0;
    for (u32 i = 0; i < ns; i++) wk[i].v = seedv[i], wk[i].path = npath++, wk[i].on = true, wk[i].moved = false, touched[seedv[i]] = 1;
    const f32 kappa = 10.0F * fminf(fmaxf(c->straight, 0.0F), 1.0F), plen = fmaxf(c->persist * dist3(lo, hi), 1e-6F);
    u32 cnd[256];
    f32 cw[256];
    for (bool any = true; any && nt < budget;) {
        any = false;
        for (u32 i = 0; i < ns && nt < budget; i++) {
            if (!wk[i].on) continue;
            const u32 v = wk[i].v;
            u32 nc = 0;
            f32 W = 0.0F;
            for (u32 j = off[v]; j < off[v + 1u] && nc < 256u; j++) {
                const u32 e = adj[j];
                if (taken[e]) continue;
                const u32 u = EA(e) == v ? EB(e) : EA(e);
                if (c->visits && touched[u] >= c->visits) continue;
                f32 d[3] = { vp[u][0] - vp[v][0], vp[u][1] - vp[v][1], vp[u][2] - vp[v][2] };
                norm3(d);
                f32 w = wk[i].moved ? expf(kappa * (dot3(d, wk[i].d) - 1.0F)) : 1.0F;
                u32 fr = 0;   // (a corner with no way on: a dead end, taken only when nothing else is left)
                for (u32 q = off[u]; q < off[u + 1u]; q++) fr += !taken[adj[q]] && adj[q] != e;
                if (!fr) w *= 0.02F;
                cnd[nc] = e, cw[nc++] = w, W += w;
            }
            if (!nc) {
                wk[i].on = false;
                if (c->jump) {   // (again from a corner no path has touched, on a big part, with a way on)
                    for (s32 tries = 0; tries < 256; tries++) {
                        const u32 u = cand[wt_hash(rs += 0x9e3779b9U) % ncand];
                        bool way = false;
                        for (u32 q = off[u]; q < off[u + 1u] && !way; q++) way = !taken[adj[q]];
                        if (touched[u] || !way) continue;
                        wk[i].v = u, wk[i].path = npath++, wk[i].on = true, wk[i].moved = false, touched[u] = 1;
                        break;
                    }
                }
                any = any || wk[i].on;
                continue;
            }
            f32 r = wt_rand(&rs) * W;
            u32 pick = nc - 1u;
            for (u32 q = 0; q < nc; q++)
                if ((r -= cw[q]) <= 0.0F) { pick = q; break; }
            const u32 e = cnd[pick], u = EA(e) == v ? EB(e) : EA(e);
            taken[e] = 1, touched[u] += touched[u] < 255u;
            tk[nt] = e, tpath[nt] = wk[i].path, tfrom[nt++] = v;
            f32 d[3] = { vp[u][0] - vp[v][0], vp[u][1] - vp[v][1], vp[u][2] - vp[v][2] };
            norm3(d);
            {   // the heading: the stroke's direction over the last `persist` of its length, not the last edge's (a fine mesh's short
                // edges would otherwise let it wander within a hand's width)
                const f32 el = dist3(vp[u], vp[v]), k = wk[i].moved ? fminf(el / plen, 1.0F) : 1.0F;
                for (s32 q = 0; q < 3; q++) wk[i].d[q] = wk[i].d[q] * (1.0F - k) + d[q] * k;
                if (norm3(wk[i].d) < 1e-6F) memcpy(wk[i].d, d, sizeof d);
            }
            wk[i].v = u, wk[i].moved = true, any = true;
        }
    }
    if (!nt) goto done;
    // the segments: each taken edge between its corners (moved by the jitter), a path's phase
    f64 sum = 0.0;
    for (u32 i = 0; i < nt; i++) sum += (f64)dist3(vp[EA(tk[i])], vp[EB(tk[i])]);
    const f32 rho = fmaxf((f32)(sum / (f64)nt), 1e-5F);
    sg = malloc(sizeof(Seg) * nt);
    if (!sg) goto done;
    for (u32 i = 0; i < nt; i++) {
        const u32 a = tfrom[i], b = EA(tk[i]) == a ? EB(tk[i]) : EA(tk[i]);
        f32 pa[3], pb[3];
        memcpy(pa, vp[a], sizeof pa), memcpy(pb, vp[b], sizeof pb);
        if (c->jitter > 0.0F)
            for (s32 s2 = 0; s2 < 2; s2++) {   // (by the corner, so the paths stay joined)
                u32 hs = wt_hash(c->seed ^ (s2 ? b : a) * 0x9E3779B1U ^ 0x2545f491U);
                f32 *p = s2 ? pb : pa;
                for (s32 k = 0; k < 3; k++) p[k] += c->jitter * rho * (2.0F * wt_rand(&hs) - 1.0F);
            }
        Seg *o = &sg[i];
        f32 d[3] = { pb[0] - pa[0], pb[1] - pa[1], pb[2] - pa[2] };
        o->L = 0.5F * norm3(d);
        for (s32 k = 0; k < 3; k++) o->c[k] = 0.5F * (pa[k] + pb[k]), o->d[k] = d[k];
        if (o->L <= 0.0F) o->d[0] = 0.0F, o->d[1] = 1.0F, o->d[2] = 0.0F;
        u32 hp = wt_hash(c->seed ^ tpath[i] * 0x85ebca6bU ^ 0x27d4eb2fU);
        o->ph = wt_rand(&hp);
    }
    {
        const f32 front = c->front * rho, back = c->back * rho;
        const f32 m = fmaxf(front, back) + fmaxf(c->drift, 0.0F) * rho * 1.8F + 0.05F * rho + c->jitter * rho;
        // the cells: from two mean edges wide down while a cell would list more than the shader reads (96; a dense part's many short
        // edges), as long as the set still fits; else the size with the fewest
        static const f32 kG[] = { 2.0F, 1.5F, 1.0F, 0.75F, 0.5F };
        s32 best = -1;
        u32 bmost = 0xffffffffu;
        for (s32 i = 0; i < (s32)(sizeof kG / sizeof kG[0]); i++) {
            if (!grid_write(sg, nt, kG[i] * rho, m, tex, base, cap, i == 0 ? 1u : 0u, out)) break;
            if (out->most < bmost) bmost = out->most, best = i;
            if (out->most <= 96u) break;
        }
        if (best < 0 || (bmost != out->most && !grid_write(sg, nt, kG[best] * rho, m, tex, base, cap, best == 0 ? 1u : 0u, out))) goto done;
        out->front = front, out->back = back, out->spacing = rho, out->lines = nt;
        out->paths = npath, out->edges = ne, out->verts = nv;
        ok = true;
    }
#undef EA
#undef EB
done:
    hg_free(&gw);
    free(wid), free(vp), free(key), free(cdf), free(off), free(adj), free(uf), free(csz), free(cand), free(tk), free(tpath), free(tfrom);
    free(taken), free(touched), free(mind), free(sg);
    return ok;
}
