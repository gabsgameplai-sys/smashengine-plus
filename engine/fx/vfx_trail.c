// vfx_trail.c — the sword-trail ribbon's bend between two samples (vfx_trail.h).
#include "vfx_trail.h"

#include <math.h>

static void sub3(const f32 *a, const f32 *b, f32 *o) { o[0] = a[0] - b[0], o[1] = a[1] - b[1], o[2] = a[2] - b[2]; }
static f32 dot3(const f32 *a, const f32 *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

// ref: create_new_seg2's opening and renderXlu's per-sample angle (acos of the normalised dot, clamped)
f32 vfx_trail_angle(const VfxTrailPt *a, const VfxTrailPt *b)
{
    f32 ua[3], ub[3];
    sub3(a->p[1], a->p[0], ua);
    sub3(b->p[1], b->p[0], ub);
    f32 q = dot3(ua, ua) * dot3(ub, ub);
    if (q == 0.0F) return 0.0F;
    f32 c = dot3(ua, ub) / sqrtf(q);
    c = c < -1.0F ? -1.0F : c > 1.0F ? 1.0F : c;
    return acosf(c);
}

// ref: ecTrace::renderXlu: the angle bands 0.049087387 (pi/64), pi/32, pi/16, pi/8
u32 vfx_trail_subdiv(f32 angle)
{
    return angle < 0.049087387F ? 0 : angle < 0.09817477F ? 1 : angle < 0.19634955F ? 3 : angle < 0.3926991F ? 7 : 15;
}

// ref: tag_TraceBuf::create_new_seg2: the midpoint of the arc a point swings between two samples. With the half angle h between the
// blade axes, an edge point at chord c from its older self lies on a circle of radius r = c / (2 sin h); the chord's midpoint is pushed
// out along the mean blade axis by r (1 - cos h). Below |h| <= 0.001 it is the plain average.
VfxTrailPt vfx_trail_mid(const VfxTrailPt *a, const VfxTrailPt *b, f32 angle)
{
    VfxTrailPt m;
    for (int e = 0; e < 2; e++)
        for (int k = 0; k < 3; k++) m.p[e][k] = 0.5F * (a->p[e][k] + b->p[e][k]);
    f32 h = angle * 0.5F;
    if (fabsf(h) <= 0.001F) return m;
    f32 ua[3], ub[3], d[3];
    sub3(a->p[1], a->p[0], ua);
    sub3(b->p[1], b->p[0], ub);
    // (the game's slerp of the two axes degenerates to a lerp for axes longer than 1)
    for (int k = 0; k < 3; k++) d[k] = 0.5F * (ua[k] + ub[k]);
    f32 dl = sqrtf(dot3(d, d));
    if (dl > 1.1754944e-38F)
        for (int k = 0; k < 3; k++) d[k] /= dl;
    f32 s = sinf(h), cs = cosf(h);
    for (int e = 0; e < 2; e++) {
        f32 c[3];
        sub3(b->p[e], a->p[e], c);
        f32 chord = sqrtf(dot3(c, c));
        f32 r = 0.5F * chord / s;
        f32 sag = r - r * cs;
        for (int k = 0; k < 3; k++) m.p[e][k] += d[k] * sag;
    }
    return m;
}

static void bend(const VfxTrailPt *a, const VfxTrailPt *b, f32 ta, f32 tb, u32 depth, f32 angle, VfxTrailPt *out, f32 *t, u32 *n, u32 cap)
{
    if (!depth || *n >= cap) return;
    VfxTrailPt m = vfx_trail_mid(a, b, angle);
    f32 tm = 0.5F * (ta + tb);
    bend(a, &m, ta, tm, depth - 1, vfx_trail_angle(a, &m), out, t, n, cap);
    if (*n < cap) out[*n] = m, t[*n] = tm, (*n)++;
    bend(&m, b, tm, tb, depth - 1, vfx_trail_angle(&m, b), out, t, n, cap);
}

u32 vfx_trail_bend(const VfxTrailPt *a, const VfxTrailPt *b, VfxTrailPt *out, f32 *t, u32 cap)
{
    f32 ang = vfx_trail_angle(a, b);
    u32 m = vfx_trail_subdiv(ang);
    u32 depth = m == 1 ? 1 : m == 3 ? 2 : m == 7 ? 3 : m == 15 ? 4 : 0, n = 0;
    bend(a, b, 0.0F, 1.0F, depth, ang, out, t, &n, cap);
    return n;
}
