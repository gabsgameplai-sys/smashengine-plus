// uishape.h — translucent shapes for UI draw lists drawn as ONE shape on the GPU: watertight triangles that never overlap, with a
// feathered (anti-aliased) silhouette. Header-only, on top of uidl.h.
//
// Why: a shape built from pieces that overlap (a fan whose wedges overlap to hide seams, a ring of line segments whose ends cross, a
// fill drawn twice) looks right while it is opaque, but with a colour alpha below 1 every overlap is blended twice: darker or brighter
// dots at the joints, spokes, seams. uidl_layer (uidl.h, ui_render.c "layers") fixes that by rasterizing strokes on the CPU, which is
// right for a few icons a frame but too slow and too many vertices for dozens of large shapes (the rhythm highway's notes). Here the
// shape is triangulated so each point is covered once: a fan from a centre (uidl_fan) or a strip between two polylines (uidl_band),
// whose neighbours share their vertices exactly, and the silhouette's edge is a thin strip that fades to clear across UIS_FEATHER units
// (half inside the edge, half outside). A shape of several colours (a fill and its rim) is built as pieces that touch along shared
// vertices instead of being stacked, the rim's colour pre-composited over the fill (ui_over), so the whole fades as one.
// Drawn by ui_render.c as plain triangles (UI_CMD_TRI with a second colour for the fringe), and by the rhythm studio's ImGui bridge
// (rhstudio.cpp uidl_imgui) the same way, with no extra anti-aliasing of its own.
#pragma once
#include <math.h>

#include "uidl.h"

#define UIS_FEATHER 0.16F   // the fringe's width (UI units: ~1 px at 1080p, 2 px at 4K)
#define UIS_MAXPTS 96       // the most points of one polyline

// `top` composited over `bot` (straight alpha both, the result straight): a rim's colour as it looks over the fill it replaces.
static inline u32 ui_over(u32 top, u32 bot)
{
    const f32 ta = (f32)(top >> 24) / 255.0F, ba = (f32)(bot >> 24) / 255.0F, a = ta + ba * (1.0F - ta);
    if (a <= 0.0F) return 0;
    u32 out = 0;
    for (s32 k = 0; k < 3; k++) {
        const f32 t = (f32)((top >> (8 * k)) & 0xFFu), b = (f32)((bot >> (8 * k)) & 0xFFu);
        const f32 v = (t * ta + b * ba * (1.0F - ta)) / a;
        out |= (u32)(v + 0.5F) << (8 * k);
    }
    return out | (u32)(a * 255.0F + 0.5F) << 24;
}

// The colour with alpha 0 (the fringe's outer edge); never 0 itself (uidl_tri's second colour 0 means "flat").
static inline u32 uis_clear(u32 c) { return (c & 0x00FFFFFFu) ? (c & 0x00FFFFFFu) : 1u; }

// n points on a circle, from angle a0 (radians), clockwise on screen.
static inline void uis_circle(f32 *p, s32 n, f32 cx, f32 cy, f32 r, f32 a0)
{
    for (s32 i = 0; i < n; i++) {
        const f32 t = a0 + 6.2831855F * (f32)i / (f32)n;
        p[2 * i] = cx + cosf(t) * r, p[2 * i + 1] = cy + sinf(t) * r;
    }
}

// The offset of vertex i of polyline p (n points, closed or not) by `d` along its normal, the side picked by `ref` (the normal points
// away from it: a centre, or the partner polyline's point i, or NULL refs for the per-edge partner direction `dir`). Mitred, at most 2d.
static inline void uis_offset(const f32 *p, s32 n, bool closed, s32 i, f32 d, const f32 *awayx, const f32 *awayy, f32 *ox, f32 *oy)
{
    f32 sx = 0.0F, sy = 0.0F;
    f32 ex[2] = { 0.0F, 0.0F }, ey[2] = { 0.0F, 0.0F };
    s32 ne = 0;
    for (s32 e = -1; e <= 0; e++) {   // the edges (i-1, i) and (i, i+1)
        s32 a = i + e, b = i + e + 1;
        if (closed) a = (a + n) % n, b = (b + n) % n;
        else if (a < 0 || b >= n) continue;
        f32 tx = p[2 * b] - p[2 * a], ty = p[2 * b + 1] - p[2 * a + 1];
        const f32 l = sqrtf(tx * tx + ty * ty);
        if (l < 1e-7F) continue;
        f32 nx = -ty / l, ny = tx / l;
        const f32 mx = 0.5F * (p[2 * a] + p[2 * b]), my = 0.5F * (p[2 * a + 1] + p[2 * b + 1]);
        const f32 ax = awayx[e + 1], ay = awayy[e + 1];   // (a point the normal points away from, for this edge)
        if ((mx - ax) * nx + (my - ay) * ny < 0.0F) nx = -nx, ny = -ny;
        ex[ne] = nx, ey[ne] = ny, ne++;
        sx += nx, sy += ny;
    }
    const f32 l = sqrtf(sx * sx + sy * sy);
    if (ne == 0 || l < 1e-7F) { *ox = p[2 * i], *oy = p[2 * i + 1]; return; }
    sx /= l, sy /= l;
    f32 c = sx * ex[0] + sy * ey[0];
    if (c < 0.5F) c = 0.5F;
    *ox = p[2 * i] + sx * d / c, *oy = p[2 * i + 1] + sy * d / c;
}

// The fringe between polylines in (colour c) and out (colour z: uis_clear(c) at a silhouette, the neighbour's colour at a boundary inside a
// shape, so two colours that meet there blend across it instead of stepping), n points.
static inline void uis_fringe2(UiDrawList *dl, const f32 *in, const f32 *out, s32 n, bool closed, u32 c, u32 z)
{
    if (!z) z = 1u;
    for (s32 i = 0; i < (closed ? n : n - 1); i++) {
        const s32 j = (i + 1) % n;
        uidl_tri(dl, in[2 * i], in[2 * i + 1], out[2 * i], out[2 * i + 1], out[2 * j], out[2 * j + 1], c, z);
        uidl_tri(dl, out[2 * j], out[2 * j + 1], in[2 * i], in[2 * i + 1], in[2 * j], in[2 * j + 1], z, c);
    }
}
static inline void uis_fringe(UiDrawList *dl, const f32 *in, const f32 *out, s32 n, bool closed, u32 c) { uis_fringe2(dl, in, out, n, closed, c, uis_clear(c)); }

// A closed polygon p (n points) star-shaped about (cx, cy), filled as a fan from that centre in colour c; fw > 0: its edge feathered over fw
// (fw 0: a hard edge, for a polygon whose edge another piece shares, a rim band).
static inline void uidl_fan(UiDrawList *dl, f32 cx, f32 cy, const f32 *p, s32 n, u32 c, f32 fw)
{
    if (n < 3 || n > UIS_MAXPTS || !(c >> 24)) return;
    f32 in[2 * UIS_MAXPTS], out[2 * UIS_MAXPTS];
    const f32 ax[2] = { cx, cx }, ay[2] = { cy, cy };
    for (s32 i = 0; i < n; i++) {
        if (fw > 0.0F) {
            uis_offset(p, n, true, i, -0.5F * fw, ax, ay, &in[2 * i], &in[2 * i + 1]);
            uis_offset(p, n, true, i, 0.5F * fw, ax, ay, &out[2 * i], &out[2 * i + 1]);
        } else in[2 * i] = p[2 * i], in[2 * i + 1] = p[2 * i + 1];
    }
    for (s32 i = 0; i < n; i++) {
        const s32 j = (i + 1) % n;
        uidl_tri(dl, cx, cy, in[2 * i], in[2 * i + 1], in[2 * j], in[2 * j + 1], c, 0);
    }
    if (fw > 0.0F) uis_fringe(dl, in, out, n, true, c);
}

// The strip between polylines a and b (n points each, a[i] facing b[i]; closed: a ring) in colour c; fa / fb > 0 feather a's / b's side over
// that width (the fringe outward, away from the other polyline). Ends of an open strip are not feathered (make them points: a[0] == b[0]).
static inline void uidl_band(UiDrawList *dl, const f32 *a, const f32 *b, s32 n, bool closed, u32 c, f32 fa, f32 fb)
{
    if (n < 2 || n > UIS_MAXPTS || !(c >> 24)) return;
    f32 ai[2 * UIS_MAXPTS], ao[2 * UIS_MAXPTS], bi[2 * UIS_MAXPTS], bo[2 * UIS_MAXPTS];
    for (s32 s = 0; s < 2; s++) {
        const f32 *p = s ? b : a, *q = s ? a : b, f = s ? fb : fa;
        f32 *pi = s ? bi : ai, *po = s ? bo : ao;
        for (s32 i = 0; i < n; i++) {
            if (!(f > 0.0F)) { pi[2 * i] = p[2 * i], pi[2 * i + 1] = p[2 * i + 1]; continue; }
            // (away from the partner polyline: each edge's partner edge's middle)
            f32 ax[2], ay[2];
            for (s32 e = -1; e <= 0; e++) {
                s32 u = i + e, v = i + e + 1;
                if (closed) u = (u + n) % n, v = (v + n) % n;
                else {
                    if (u < 0) u = 0;
                    if (v >= n) v = n - 1;
                }
                ax[e + 1] = 0.5F * (q[2 * u] + q[2 * v]), ay[e + 1] = 0.5F * (q[2 * u + 1] + q[2 * v + 1]);
            }
            uis_offset(p, n, closed, i, -0.5F * f, ax, ay, &pi[2 * i], &pi[2 * i + 1]);
            uis_offset(p, n, closed, i, 0.5F * f, ax, ay, &po[2 * i], &po[2 * i + 1]);
        }
    }
    for (s32 i = 0; i < n; i++) {   // (the inner edges: along the segment a[i] b[i], at most half of it, so the strip's quads only shrink: no fold at a
        // pointed end or where it is narrower than its fringes)
        const f32 dx = b[2 * i] - a[2 * i], dy = b[2 * i + 1] - a[2 * i + 1], w = sqrtf(dx * dx + dy * dy);
        const f32 ka = w > 1e-9F ? fminf(0.5F * fa, 0.5F * w) / w : 0.0F, kb = w > 1e-9F ? fminf(0.5F * fb, 0.5F * w) / w : 0.0F;
        if (fa > 0.0F) ai[2 * i] = a[2 * i] + dx * ka, ai[2 * i + 1] = a[2 * i + 1] + dy * ka;
        if (fb > 0.0F) bi[2 * i] = b[2 * i] - dx * kb, bi[2 * i + 1] = b[2 * i + 1] - dy * kb;
    }
    for (s32 i = 0; i < (closed ? n : n - 1); i++) {
        const s32 j = (i + 1) % n;
        uidl_tri(dl, ai[2 * i], ai[2 * i + 1], bi[2 * i], bi[2 * i + 1], bi[2 * j], bi[2 * j + 1], c, 0);
        uidl_tri(dl, ai[2 * i], ai[2 * i + 1], bi[2 * j], bi[2 * j + 1], ai[2 * j], ai[2 * j + 1], c, 0);
    }
    if (fa > 0.0F) uis_fringe(dl, ai, ao, n, closed, c);
    if (fb > 0.0F) uis_fringe(dl, bi, bo, n, closed, c);
}

// A closed outline (an octagon, a circle) as a ring of width t centred on it, feathered on both sides: the replacement for a ring of line
// segments (uidl_line_w), whose overlapping ends make dots when translucent. `p`: n points; (cx, cy): the inside.
static inline void uidl_ring(UiDrawList *dl, f32 cx, f32 cy, const f32 *p, s32 n, f32 t, u32 c, f32 fw)
{
    if (n < 3 || n > UIS_MAXPTS) return;
    f32 a[2 * UIS_MAXPTS], b[2 * UIS_MAXPTS];
    const f32 ax[2] = { cx, cx }, ay[2] = { cy, cy };
    for (s32 i = 0; i < n; i++) {
        uis_offset(p, n, true, i, -0.5F * t, ax, ay, &a[2 * i], &a[2 * i + 1]);
        uis_offset(p, n, true, i, 0.5F * t, ax, ay, &b[2 * i], &b[2 * i + 1]);
    }
    uidl_band(dl, a, b, n, true, c, fw, fw);
}
