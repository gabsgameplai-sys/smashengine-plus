// voronoi.c — Voronoi cells of the flowing points, on the torus.
//
// No Delaunay: each wanted cell is clipped directly from a big square by the bisectors of its
// neighbours, found ring by ring in a bucket grid (buckets about a cell wide, wrapping across the
// torus). After each ring, if the nearest unvisited bucket is farther than twice the cell's farthest
// corner, no remaining point can cut the cell and it is exact. The flow is area-preserving, so the
// points stay evenly spread and a cell needs one or two rings: ~30 half-plane clips per cell, O(n).
// Only the cells near the screen are asked for, and at rest the caller draws hexes and skips this.
#include <math.h>
#include <stdlib.h>

#include "css_int.h"

#define VOR_MAXV 64

void vor_free(Vor *v)
{
    free(v->head), free(v->next);
    v->head = v->next = NULL;
    v->cap = 0;
}

void vor_build(Vor *v, const f32 *xy, s32 n, f32 X0, f32 Y0, f32 Lx, f32 Ly, f32 R)
{
    s32 bx = (s32)(Lx / R), by = (s32)(Ly / R);
    if (bx < 1) bx = 1;
    if (by < 1) by = 1;
    if (bx * by > v->cap || !v->head) {
        free(v->head);
        v->cap = bx * by;
        v->head = malloc((size_t)v->cap * sizeof *v->head);
    }
    free(v->next);
    v->next = malloc((size_t)(n > 0 ? n : 1) * sizeof *v->next);
    v->bx = bx, v->by = by, v->cw = Lx / (f32)bx, v->ch = Ly / (f32)by;
    v->xy = xy, v->n = n, v->X0 = X0, v->Y0 = Y0, v->Lx = Lx, v->Ly = Ly;
    for (s32 i = 0; i < bx * by; i++) v->head[i] = -1;
    for (s32 q = 0; q < n; q++) {
        s32 cx = (s32)((xy[2 * q] - X0) / v->cw), cy = (s32)((xy[2 * q + 1] - Y0) / v->ch);
        cx = cx < 0 ? 0 : cx >= bx ? bx - 1 : cx;
        cy = cy < 0 ? 0 : cy >= by ? by - 1 : cy;
        v->next[q] = v->head[cx + cy * bx];
        v->head[cx + cy * bx] = q;
    }
}

// Keep the side n.z <= c of a convex polygon (Sutherland-Hodgman against one half-plane).
static s32 clip(const f32 *in, s32 n, f32 nx, f32 ny, f32 c, f32 *out)
{
    s32 m = 0;
    for (s32 i = 0; i < n; i++) {
        s32 j = i + 1 == n ? 0 : i + 1;
        f32 ax = in[2 * i], ay = in[2 * i + 1], bx = in[2 * j], by = in[2 * j + 1];
        f32 da = nx * ax + ny * ay - c, db = nx * bx + ny * by - c;
        if (da <= 0.0F && m < VOR_MAXV) out[2 * m] = ax, out[2 * m + 1] = ay, m++;
        if ((da <= 0.0F) != (db <= 0.0F) && m < VOR_MAXV) {
            f32 t = da / (da - db);
            out[2 * m] = ax + (bx - ax) * t, out[2 * m + 1] = ay + (by - ay) * t, m++;
        }
    }
    return m;
}

static inline s32 floordiv(s32 a, s32 b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }

s32 vor_cell(const Vor *v, s32 q, f32 *out, s32 maxv)
{
    static f32 A[2 * VOR_MAXV], B[2 * VOR_MAXV];
    const f32 qx = v->xy[2 * q], qy = v->xy[2 * q + 1];
    // Work relative to q, so the bisector constants stay small.
    const f32 half = 0.5F * (v->Lx < v->Ly ? v->Lx : v->Ly);
    f32 *cur = A, *tmp = B;
    s32 nv = 4;
    cur[0] = -half, cur[1] = -half, cur[2] = half, cur[3] = -half, cur[4] = half, cur[5] = half, cur[6] = -half, cur[7] = half;
    s32 cx = (s32)((qx - v->X0) / v->cw), cy = (s32)((qy - v->Y0) / v->ch);
    cx = cx < 0 ? 0 : cx >= v->bx ? v->bx - 1 : cx;
    cy = cy < 0 ? 0 : cy >= v->by ? v->by - 1 : cy;
    const f32 bmin = v->cw < v->ch ? v->cw : v->ch;
    const s32 rmax_ring = (v->bx < v->by ? v->bx : v->by) / 2;
    for (s32 r = 0; r <= rmax_ring; r++) {
        for (s32 dy = -r; dy <= r; dy++) {
            for (s32 dx = -r; dx <= r; dx++) {
                if (dx != -r && dx != r && dy != -r && dy != r) continue;   // ring only
                s32 gx = cx + dx, gy = cy + dy;
                s32 wx = floordiv(gx, v->bx), wy = floordiv(gy, v->by);
                f32 sx = (f32)wx * v->Lx, sy = (f32)wy * v->Ly;
                for (s32 p = v->head[(gx - wx * v->bx) + (gy - wy * v->by) * v->bx]; p >= 0; p = v->next[p]) {
                    if (p == q && wx == 0 && wy == 0) continue;
                    f32 nx = v->xy[2 * p] + sx - qx, ny = v->xy[2 * p + 1] + sy - qy, d2 = nx * nx + ny * ny;
                    if (d2 < 1e-6F) continue;
                    nv = clip(cur, nv, nx, ny, 0.5F * d2, tmp);
                    f32 *t = cur;
                    cur = tmp, tmp = t;
                    if (nv < 3) return 0;
                }
            }
        }
        f32 far2 = 0.0F;
        for (s32 i = 0; i < nv; i++) {
            f32 d2 = cur[2 * i] * cur[2 * i] + cur[2 * i + 1] * cur[2 * i + 1];
            if (d2 > far2) far2 = d2;
        }
        f32 reach = (f32)r * bmin;   // the nearest point of the next ring is at least this far
        if (reach * reach >= 4.0F * far2) break;
    }
    if (nv > maxv) nv = maxv;
    for (s32 i = 0; i < nv; i++) out[2 * i] = cur[2 * i] + qx, out[2 * i + 1] = cur[2 * i + 1] + qy;
    return nv;
}
