// brawl_trail.c — the weapon-trail strip (brawl_trail.h).
#include "brawl_trail.h"

#include <math.h>

#define BT_MAX_ST 640

static void sub3(const f32 *a, const f32 *b, f32 *o) { o[0] = a[0] - b[0], o[1] = a[1] - b[1], o[2] = a[2] - b[2]; }
static f32 dot3(const f32 *a, const f32 *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

// The angle between the two samples' blade axes (edge point 2 - edge point 1), in radians.
// ref: create_new_seg2's opening and renderXlu's per-sample angle (acos of the normalised dot, clamped)
f32 brawl_trail_angle(const BrawlTrailPt *a, const BrawlTrailPt *b)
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
u32 brawl_trail_subdiv(f32 angle)
{
    return angle < 0.049087387F ? 0 : angle < 0.09817477F ? 1 : angle < 0.19634955F ? 3 : angle < 0.3926991F ? 7 : 15;
}

// ref: tag_TraceBuf::create_new_seg2: the midpoint of the arc a point swings between two samples. With the half angle h between the
// blade axes, an edge point at chord c from its older self lies on a circle of radius r = c / (2 sin h); the chord's midpoint is pushed
// out along the mean blade axis by r (1 - cos h). Below |h| <= 0.001 it is the plain average.
BrawlTrailPt brawl_trail_mid(const BrawlTrailPt *a, const BrawlTrailPt *b, f32 angle)
{
    BrawlTrailPt m;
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

typedef struct Station {
    BrawlTrailPt p;
    f32 pos;   // 0 at the newest sample, the segment count at the oldest
} Station;

// Midpoints between a and b (depth levels deep), in order from a to b, appended after the stations so far.
static void subdivide(Station *st, u32 *n, const BrawlTrailPt *a, const BrawlTrailPt *b, f32 pa, f32 pb, u32 depth, f32 angle)
{
    if (!depth || *n >= BT_MAX_ST - 1) return;
    BrawlTrailPt m = brawl_trail_mid(a, b, angle);
    f32 pm = 0.5F * (pa + pb);
    subdivide(st, n, a, &m, pa, pm, depth - 1, brawl_trail_angle(a, &m));
    if (*n < BT_MAX_ST) st[(*n)++] = (Station){ m, pm };
    subdivide(st, n, &m, b, pm, pb, depth - 1, brawl_trail_angle(&m, b));
}

static void put(VfxVert *v, const f32 p[3], f32 u, f32 t, u8 c)
{
    v->pos[0] = p[0], v->pos[1] = p[1], v->pos[2] = p[2];
    v->uv[0] = u, v->uv[1] = t;
    v->prim[0] = v->prim[1] = v->prim[2] = v->prim[3] = c;
    v->env[0] = v->env[1] = v->env[2] = v->env[3] = 0;
}

u32 brawl_trail_tris(const BrawlTrailPt *pts, u32 n, f32 fade, VfxVert *out, u32 cap)
{
    if (n < 2) return 0;
    static Station st[BT_MAX_ST];   // (presentation runs on one thread)
    u32 ns = 0;
    f32 total = (f32)(n - 1);
    for (u32 j = 0; j + 1 < n && ns < BT_MAX_ST - 17; j++) {
        st[ns++] = (Station){ pts[j], (f32)j };
        f32 ang = brawl_trail_angle(&pts[j], &pts[j + 1]);
        u32 m = brawl_trail_subdiv(ang);
        u32 depth = m == 1 ? 1 : m == 3 ? 2 : m == 7 ? 3 : m == 15 ? 4 : 0;
        subdivide(st, &ns, &pts[j], &pts[j + 1], (f32)j, (f32)(j + 1), depth, ang);
    }
    st[ns++] = (Station){ pts[n - 1], total };
    // ref: set_vtx: every channel is fade * (edge colour from the head blended to the tail), the edge colours all 255 (probe)
    f32 fc = fade < 0.0F ? 0.0F : fade > 1.0F ? 1.0F : fade;
    u8 c = (u8)(fc * 255.0F);
    u32 w = 0;
    for (u32 i = 0; i + 1 < ns; i++) {
        if (w + 6 > cap) break;
        const Station *a = &st[i], *b = &st[i + 1];
        f32 ua = 1.0F - a->pos / total, ub = 1.0F - b->pos / total;
        VfxVert *v = out + w;
        put(&v[0], a->p.p[0], ua, 1.0F, c);
        put(&v[1], a->p.p[1], ua, 0.0F, c);
        put(&v[2], b->p.p[0], ub, 1.0F, c);
        put(&v[3], a->p.p[1], ua, 0.0F, c);
        put(&v[4], b->p.p[1], ub, 0.0F, c);
        put(&v[5], b->p.p[0], ub, 1.0F, c);
        w += 6;
    }
    return w;
}

// ---- the tube (PSA 11 04)

#define TUBE_MAX_SIDES 16
typedef struct TubeStation {
    f32 p[3], x[3], z[3], r;   // centre, the ring's two axes (unit), radius
    f32 pos;
} TubeStation;

static void tube_frame(const BrawlTrailPt *pt, const f32 *dir, TubeStation *s)
{
    f32 b[3], d[3] = { dir[0], dir[1], dir[2] };
    sub3(pt->p[1], pt->p[0], b);
    s->r = sqrtf(dot3(b, b));
    f32 dd = sqrtf(dot3(d, d));
    if (dd < 1e-6F) d[0] = 0.0F, d[1] = 0.0F, d[2] = 1.0F, dd = 1.0F;
    for (int k = 0; k < 3; k++) d[k] /= dd;
    f32 bd = dot3(b, d), z[3];
    for (int k = 0; k < 3; k++) z[k] = b[k] - bd * d[k];
    f32 zl = sqrtf(dot3(z, z));
    if (zl < 1e-6F) {   // the blade lies along the axis: any perpendicular
        z[0] = fabsf(d[0]) < 0.9F ? 1.0F : 0.0F, z[1] = fabsf(d[0]) < 0.9F ? 0.0F : 1.0F, z[2] = 0.0F;
        f32 t = dot3(z, d);
        for (int k = 0; k < 3; k++) z[k] -= t * d[k];
        zl = sqrtf(dot3(z, z));
    }
    for (int k = 0; k < 3; k++) s->z[k] = z[k] / zl, s->p[k] = pt->p[0][k];
    s->x[0] = d[1] * s->z[2] - d[2] * s->z[1];
    s->x[1] = d[2] * s->z[0] - d[0] * s->z[2];
    s->x[2] = d[0] * s->z[1] - d[1] * s->z[0];
}

static void tube_lerp(const TubeStation *a, const TubeStation *b, f32 t, f32 pos, TubeStation *o)
{
    for (int k = 0; k < 3; k++) {
        o->p[k] = a->p[k] + (b->p[k] - a->p[k]) * t;
        o->x[k] = a->x[k] + (b->x[k] - a->x[k]) * t;
        o->z[k] = a->z[k] + (b->z[k] - a->z[k]) * t;
    }
    f32 xl = sqrtf(dot3(o->x, o->x)), zl = sqrtf(dot3(o->z, o->z));
    for (int k = 0; k < 3; k++) {
        if (xl > 1e-6F) o->x[k] /= xl;
        if (zl > 1e-6F) o->z[k] /= zl;
    }
    o->r = a->r + (b->r - a->r) * t;
    o->pos = pos;
}

u32 brawl_trail_tube_tris(const BrawlTrailPt *pts, const f32 (*dir)[3], u32 n, f32 fade, u32 sides, f32 vrep, VfxVert *out, u32 cap)
{
    if (n < 2 || sides < 3 || sides > TUBE_MAX_SIDES) return 0;
    static TubeStation st[BT_MAX_ST];   // (presentation runs on one thread)
    u32 ns = 0;
    f32 total = (f32)(n - 1);
    for (u32 j = 0; j + 1 < n && ns < BT_MAX_ST - 17; j++) {
        TubeStation a, b;
        tube_frame(&pts[j], dir[j], &a), tube_frame(&pts[j + 1], dir[j + 1], &b);
        a.pos = (f32)j, b.pos = (f32)(j + 1);
        st[ns++] = a;
        u32 m = brawl_trail_subdiv(brawl_trail_angle(&pts[j], &pts[j + 1]));
        for (u32 i = 0; i < m; i++) {
            f32 e = (f32)(i + 1) / (f32)(m + 1);
            tube_lerp(&a, &b, e, (f32)j + e, &st[ns++]);
        }
    }
    tube_frame(&pts[n - 1], dir[n - 1], &st[ns]);
    st[ns++].pos = total;
    f32 fc = fade < 0.0F ? 0.0F : fade > 1.0F ? 1.0F : fade;
    u8 c = (u8)(fc * 255.0F);
    f32 sn[TUBE_MAX_SIDES + 1], cs[TUBE_MAX_SIDES + 1];
    for (u32 s = 0; s <= sides; s++) sn[s] = sinf(6.2831855F * (f32)s / (f32)sides), cs[s] = cosf(6.2831855F * (f32)s / (f32)sides);
    u32 w = 0;
    for (u32 i = 0; i + 1 < ns; i++) {
        const TubeStation *a = &st[i], *b = &st[i + 1];
        f32 ua = 1.0F - a->pos / total, ub = 1.0F - b->pos / total;
        for (u32 s = 0; s < sides; s++) {
            if (w + 6 > cap) return w;
            f32 v0 = vrep * (f32)s / (f32)sides, v1 = vrep * (f32)(s + 1) / (f32)sides;
            f32 q[4][3];
            const TubeStation *e[4] = { a, a, b, b };
            u32 si[4] = { s, s + 1, s, s + 1 };
            for (int k = 0; k < 4; k++)
                for (int r = 0; r < 3; r++) q[k][r] = e[k]->p[r] + e[k]->r * (sn[si[k]] * e[k]->x[r] + cs[si[k]] * e[k]->z[r]);
            VfxVert *v = out + w;
            put(&v[0], q[0], ua, v0, c);
            put(&v[1], q[1], ua, v1, c);
            put(&v[2], q[2], ub, v0, c);
            put(&v[3], q[1], ua, v1, c);
            put(&v[4], q[3], ub, v1, c);
            put(&v[5], q[2], ub, v0, c);
            w += 6;
        }
    }
    return w;
}
