// melee_dyn.c — see melee_dyn.h.
#include "melee_dyn.h"

#include "melee_env.h"
#include "melee_game.h"
#include "melee_ground.h"
#include "melee_math.h"
#include "sm_assets.h"
#include "sm_be.h"
#include "sm_sim.h"

#include <stdio.h>
#include <string.h>

// --- data ---------------------------------------------------------------------------------------

// ftData.x2C -> sets, links and colliders, up to the caller's budgets (ref: ftdynamics.c:ftCo_8009CF84).
bool melee_dyn_parse(const DataArena *a, u32 x2c, MeleeDynParse *o)
{
    o->nsets = o->nlinks = o->ncoll = 0;
    o->has_trees = false;
    o->raw_links = 0;
    if (!x2c) return true;
    const u8 *dy = data_ptr(a, x2c);
    s32 nsets = be_s32(dy + 0x0);
    DataAddr bones = be_u32(dy + 0x4);
    s32 ncoll = be_s32(dy + 0x8);
    DataAddr coll = be_u32(dy + 0xC);
    o->has_trees = be_u32(dy + 0x10) != 0;
    o->x10 = be_u32(dy + 0x10);
    u32 nl = 0;
    bool ok = true;
    for (s32 i = 0; i < nsets && i < MELEE_DYN_SETS && bones; i++) {
        const u8 *b = data_ptr(a, bones + (u32)i * 0x18);
        MeleeDynSetDesc *s = &o->set[o->nsets];
        s32 count = be_s32(b + 0x8);
        if (count > 0) o->raw_links += (u32)count;
        if (!ok) continue;
        if (count <= 0 || nl + (u32)count > o->max_links) {
            if (o->warn) fprintf(stderr, "melee: dynamics chain %d (%d joints) over the link budget\n", i, count);
            ok = false;
            continue;
        }
        s->joint = (s16)be_s32(b + 0x0);
        s->count = (u8)count;
        s->link0 = (u8)nl;
        s->stiff_mul = be_f32(b + 0xC);
        s->grav = be_f32(b + 0x14);
        DataAddr links = be_u32(b + 0x4);
        for (s32 k = 0; k < count; k++, nl++) {
            MeleeDynLinkDesc *l = &o->link[nl];
            if (!links) continue;
            const u8 *p = data_ptr(a, links + (u32)k * 0x3C);
            l->stiff = be_f32(p + 0x0);
            l->conv = be_f32(p + 0x4);
            l->rot = v3(be_f32(p + 0x8), be_f32(p + 0xC), be_f32(p + 0x10));
            l->max_dev = be_f32(p + 0x18);
            l->damp = be_f32(p + 0x34);
            l->max_angle = be_f32(p + 0x38);
        }
        o->nsets++;
    }
    o->nlinks = (u8)nl;
    for (s32 i = 0; i < ncoll && i < MELEE_DYN_COLLIDERS && coll; i++) {
        const u8 *c = data_ptr(a, coll + (u32)i * 0x14);
        o->coll[i].joint = (s16)be_s32(c + 0x0);
        o->coll[i].off = v3(be_f32(c + 0x4), be_f32(c + 0x8), be_f32(c + 0xC));
        o->coll[i].radius = be_f32(c + 0x10);
        o->ncoll++;
    }
    return true;
}

void melee_dyn_load(const DataArena *a, u32 x2c, MeleeDynDesc *d)
{
    memset(d, 0, sizeof *d);
    if (!x2c) return;
    MeleeDynParse o;
    o.set = d->set;
    o.link = d->link;
    o.coll = d->coll;
    o.max_links = MELEE_DYN_LINKS;
    o.warn = true;
    melee_dyn_parse(a, x2c, &o);
    d->nsets = o.nsets;
    d->ncoll = o.ncoll;
    d->has_trees = o.has_trees;
    d->nlinks = o.nlinks;
}

static void put_v3(SmWriter *wr, Vec3 v)
{
    sm_put_f32(wr, v.x);
    sm_put_f32(wr, v.y);
    sm_put_f32(wr, v.z);
}

void melee_dyn_save(const MeleeDynDesc *d, SmWriter *wr)
{
    sm_put_u8(wr, d->nsets);
    sm_put_u8(wr, d->ncoll);
    sm_put_u8(wr, d->has_trees);
    sm_put_u8(wr, d->nlinks);
    for (u32 i = 0; i < d->nsets; i++) {
        const MeleeDynSetDesc *s = &d->set[i];
        sm_put_u16(wr, (u16)s->joint);
        sm_put_u8(wr, s->count);
        sm_put_u8(wr, s->link0);
        sm_put_f32(wr, s->stiff_mul);
        sm_put_f32(wr, s->grav);
    }
    for (u32 i = 0; i < d->nlinks; i++) {
        const MeleeDynLinkDesc *l = &d->link[i];
        sm_put_f32(wr, l->stiff);
        sm_put_f32(wr, l->conv);
        put_v3(wr, l->rot);
        sm_put_f32(wr, l->max_dev);
        sm_put_f32(wr, l->damp);
        sm_put_f32(wr, l->max_angle);
    }
    for (u32 i = 0; i < d->ncoll; i++) {
        sm_put_u16(wr, (u16)d->coll[i].joint);
        put_v3(wr, d->coll[i].off);
        sm_put_f32(wr, d->coll[i].radius);
    }
}

// --- vector and matrix helpers (lbvector.c, quatlib.c, dolphin mtx.c) --------------------------

typedef f32 Mtx34[3][4];
typedef struct { f32 x, y, z, w; } Quat;

// ref: lbvector.c:lbvector_sin / lbvector_cos (the quintic the chain's Euler matrices use)
// The range test and the shift are the C source's double arithmetic (M_PI, M_TAU): a quarter
// turn's cosine lands just past pi and wraps, which flips the sign of its small remainder.
static f32 qsin(f32 a)
{
    if ((f64)a > MELEE_PI) a = (f32)((f64)a - 2.0 * MELEE_PI);
    else if ((f64)a < -MELEE_PI) a = (f32)((f64)a + 2.0 * MELEE_PI);
    return 0.9878619909286499F * a - 0.15527099370956421F * a * a * a + 0.0056429998949170113F * a * a * a * a * a;
}
static f32 qcos(f32 a) { return qsin((f32)((f64)a + MELEE_PI_2)); }

static f32 vlen(Vec3 v) { return melee_sqrtf(v.x * v.x + v.y * v.y + v.z * v.z); }

// ref: lbvector.c:lbVector_Normalize
static f32 vnorm(Vec3 *v)
{
    f32 len = vlen(*v);
    if (len == 0.0F) return 0.0F;
    f32 inv = 1.0F / len;
    v->x *= inv;
    v->y *= inv;
    v->z *= inv;
    return len;
}

// ref: lbvector.c:lbVector_Angle
static f32 vangle(Vec3 a, Vec3 b)
{
    f32 ll = vlen(a) * vlen(b);
    if (ll > 1e-10F) {
        f32 c = (a.x * b.x + a.y * b.y + a.z * b.z) / ll;
        if (c > 1.0F) c = 1.0F;
        if (c < -1.0F) c = -1.0F;
        return melee_acosf(c);
    }
    return 0.0F;
}

// ref: dolphin PSVECCrossProduct
static Vec3 vcross(Vec3 a, Vec3 b) { return v3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x); }

// ref: lbvector.c:lbVector_RotateAboutUnitAxis
static void vrotate(Vec3 *v, Vec3 ax, f32 angle)
{
    f32 lyz = melee_sqrtf(ax.y * ax.y + ax.z * ax.z);
    f32 s = qsin(angle), c = qcos(angle);
    f32 uy = 0.0F, uz = 0.0F, x, y, z;
    if (lyz > 1e-10F) {
        uy = ax.z / lyz;
        uz = ax.y / lyz;
        x = v->x;
        y = v->y * uy - v->z * uz;
        z = v->y * uz + v->z * uy;
    } else {
        x = v->x;
        y = v->y;
        z = v->z;
    }
    f32 x2 = x * lyz - z * ax.x;
    f32 z2 = x * ax.x + z * lyz;
    f32 x3 = x2 * c - y * s;
    f32 y3 = x2 * s + y * c;
    x = x3 * lyz + z2 * ax.x;
    y = y3;
    z = -x3 * ax.x + z2 * lyz;
    if (lyz > 1e-10F) {
        v->x = x;
        v->y = y * uy + z * uz;
        v->z = -y * uz + z * uy;
    } else {
        *v = v3(x, y, z);
    }
}

// ref: lbvector.c:lbVector_CreateEulerMatrix
static void mtx_euler(Mtx34 m, Vec3 r)
{
    f32 sx = qsin(r.x), cx = qcos(r.x), sy = qsin(r.y), cy = qcos(r.y), sz = qsin(r.z), cz = qcos(r.z);
    f32 sxsy = sx * sy, cxsy = cx * sy;
    m[0][0] = cy * cz;
    m[1][0] = cy * sz;
    m[2][0] = -sy;
    m[0][1] = cz * sxsy - cx * sz;
    m[1][1] = sz * sxsy + cx * cz;
    m[2][1] = sx * cy;
    m[0][2] = cz * cxsy + sx * sz;
    m[1][2] = sz * cxsy - sx * cz;
    m[2][2] = cx * cy;
    m[0][3] = m[1][3] = m[2][3] = 0.0F;
}

static void mtx_trans(Mtx34 m, Vec3 t)
{
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 4; c++) m[r][c] = r == c ? 1.0F : 0.0F;
    m[0][3] = t.x;
    m[1][3] = t.y;
    m[2][3] = t.z;
}

static void mtx_scale(Mtx34 m, Vec3 s)
{
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 4; c++) m[r][c] = 0.0F;
    m[0][0] = s.x;
    m[1][1] = s.y;
    m[2][2] = s.z;
}

// ref: dolphin mtx.c:C_MTXConcat
static void mtx_concat(Mtx34 a, Mtx34 b, Mtx34 ab)
{
    Mtx34 m;
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 4; c++) {
            f32 v = a[r][0] * b[0][c] + a[r][1] * b[1][c] + a[r][2] * b[2][c];
            m[r][c] = c == 3 ? v + a[r][3] : v;
        }
    memcpy(ab, m, sizeof m);
}

static void mtx_copy(Mtx34 d, const f32 (*s)[4]) { memcpy(d, s, sizeof(Mtx34)); }

// ref: dolphin mtx.c:C_MTXMultVec
static Vec3 mtx_point(Mtx34 m, Vec3 p)
{
    return v3(((m[0][0] * p.x + m[0][1] * p.y) + m[0][2] * p.z) + m[0][3],
              ((m[1][0] * p.x + m[1][1] * p.y) + m[1][2] * p.z) + m[1][3],
              ((m[2][0] * p.x + m[2][1] * p.y) + m[2][2] * p.z) + m[2][3]);
}

// ref: dolphin mtx.c:C_MTXTranspose (the translation column comes out zero)
static void mtx_transpose(Mtx34 s, Mtx34 d)
{
    Mtx34 m;
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 3; c++) m[r][c] = s[c][r];
    m[0][3] = m[1][3] = m[2][3] = 0.0F;
    memcpy(d, m, sizeof m);
}

// ref: dolphin mtx.c:C_MTXQuat
static void mtx_quat(Mtx34 m, Quat q)
{
    f32 s = 2.0F / ((q.x * q.x) + (q.y * q.y) + (q.z * q.z) + (q.w * q.w));
    f32 xs = q.x * s, ys = q.y * s, zs = q.z * s;
    f32 wx = q.w * xs, wy = q.w * ys, wz = q.w * zs;
    f32 xx = q.x * xs, xy = q.x * ys, xz = q.x * zs;
    f32 yy = q.y * ys, yz = q.y * zs, zz = q.z * zs;
    m[0][0] = 1.0F - (yy + zz); m[0][1] = xy - wz; m[0][2] = xz + wy; m[0][3] = 0.0F;
    m[1][0] = xy + wz; m[1][1] = 1.0F - (xx + zz); m[1][2] = yz - wx; m[1][3] = 0.0F;
    m[2][0] = xz - wy; m[2][1] = yz + wx; m[2][2] = 1.0F - (xx + yy); m[2][3] = 0.0F;
}

// ref: quatlib.c:HSD_QuatLib_8037ECE0 (axis-angle)
static bool quat_axis(Vec3 ax, f32 angle, Quat *q)
{
    f32 len = vlen(ax);
    if (sm_absf(len) < 1.1754944E-38F) return false;
    f32 inv = 1.0F / len, h = 0.5F * angle;
    q->w = melee_cosf(h);
    f32 s = melee_sinf(h);
    q->x = s * (inv * ax.x);
    q->y = s * (inv * ax.y);
    q->z = s * (inv * ax.z);
    return true;
}

// ref: quatlib.c:EulerToQuat
static Quat quat_euler(Vec3 e)
{
    f32 cx = melee_cosf(0.5F * e.x), cy = melee_cosf(0.5F * e.y), cz = melee_cosf(0.5F * e.z);
    f32 sx = melee_sinf(0.5F * e.x), sy = melee_sinf(0.5F * e.y), sz = melee_sinf(0.5F * e.z);
    f32 ss = sy * sz, cc = cy * cz;
    return (Quat){ sx * cc - cx * ss, cz * (cx * sy) + sz * (sx * cy), sz * (cx * cy) - cz * (sx * sy), cx * cc + sx * ss };
}

// ref: quatlib.c:HSD_QuatLib_8037EC4C (p * q)
static Quat quat_mul(Quat p, Quat q)
{
    return (Quat){ q.w * p.x + p.w * q.x + (p.y * q.z - q.y * p.z), q.w * p.y + p.w * q.y + (q.x * p.z - p.x * q.z),
                   q.w * p.z + p.w * q.z + (p.x * q.y - q.x * p.y), p.w * q.w - (p.z * q.z + (p.x * q.x + p.y * q.y)) };
}

// ref: quatlib.c:HSD_QuatLib_8037EB28 (rotation matrix to Euler XYZ)
static Vec3 mtx_to_euler(Mtx34 m)
{
    f32 len = melee_sqrtf(m[0][0] * m[0][0] + m[1][0] * m[1][0]);
    if (len > 1e-05F) return v3(melee_atan2f(m[2][1], m[2][2]), melee_atan2f(-m[2][0], len), melee_atan2f(m[1][0], m[0][0]));
    return v3(melee_atan2f(-m[1][2], m[1][1]), melee_atan2f(-m[2][0], len), 0.0F);
}

// ref: lbcollision.c:lbColl_80005C44 (does segment a-b pass within r0 + r1 of c?)
static bool seg_sphere(Vec3 a, Vec3 b, Vec3 c, f32 r0, f32 r1)
{
    f32 r = r0 + r1;
    if (a.x > b.x ? (a.x + r < c.x || b.x - r > c.x) : (a.x - r > c.x || b.x + r < c.x)) return false;
    if (a.y > b.y ? (a.y + r < c.y || b.y - r > c.y) : (a.y - r > c.y || b.y + r < c.y)) return false;
    if (a.z > b.z ? (a.z + r < c.z || b.z - r > c.z) : (a.z - r > c.z || b.z + r < c.z)) return false;
    Vec3 d1 = v3(b.x - a.x, b.y - a.y, b.z - a.z);
    Vec3 d2 = v3(a.x - c.x, a.y - c.y, a.z - c.z);
    f32 dd = d1.x * d1.x + d1.y * d1.y + d1.z * d1.z;
    f32 dt = d1.x * d2.x + d1.y * d2.y + d1.z * d2.z;
    f32 s = 0.0F;
    if (!(dd < 0.00001F && dd > -0.00001F)) {
        s = -dt / dd;
        if (s > 1.0F) s = 1.0F;
        else if (s < 0.0F) s = 0.0F;
    }
    Vec3 p = v3(d1.x * s + a.x - c.x, d1.y * s + a.y - c.y, d1.z * s + a.z - c.z);
    return !(r * r < p.x * p.x + p.y * p.y + p.z * p.z);
}

// ref: mplib.c:mpLineIntersection — segment b crossing line a from its left (a floor's top: a0 -> a1
// in the line's stored order) side, within 0.1 of the half-planes, the crossing clamped to a's ends.
// The game works in double; f32 here (divergence melee.float.floor-normal's kind).
static bool line_cross(f32 a0x, f32 a0y, f32 a1x, f32 a1y, f32 b0x, f32 b0y, f32 b1x, f32 b1y, Vec2 *out)
{
    if (a0x <= a1x) {
        if ((b0x < a0x && b1x < a0x) || (a1x < b0x && a1x < b1x)) return false;
    } else if ((b0x < a1x && b1x < a1x) || (a0x < b0x && a0x < b1x)) {
        return false;
    }
    if (a0y <= a1y) {
        if ((b0y < a0y && b1y < a0y) || (a1y < b0y && a1y < b1y)) return false;
    } else if ((b0y < a1y && b1y < a1y) || (a0y < b0y && a0y < b1y)) {
        return false;
    }
    f32 ah = a1y - a0y, aw = a1x - a0x, d0x = b0x - a0x, d0y = b0y - a0y;
    f32 hs0 = (aw * d0y) - (ah * d0x);
    bool b1_below = false, b2_above = false;
    if (hs0 < 0.0F) {
        if (hs0 < -0.1F) return false;
        b1_below = true;
    }
    f32 d1x = b1x - a1x, d1y = b1y - a1y;
    f32 hs1 = (aw * d1y) - (ah * d1x);
    if (hs1 > 0.0F) {
        if (hs1 > 0.1F) return false;
        b2_above = true;
    }
    if (hs0 == 0.0F && hs1 == 0.0F) return false;
    f32 det = (d0x * d1y) - (d0y * d1x);
    if (det < hs0) {
        if (det < hs1) return false;
    } else if (det > hs0) {
        if (det > hs1) return false;
    }
    f32 bw = b1x - b0x, bh = b1y - b0y;
    if ((bw == 0.0F && bh == 0.0F) || (b1_below && b2_above) || (hs0 >= 0.0F && b2_above)) return false;
    f32 area = (bw * ah) - (bh * aw);
    if (!(sm_absf(area) > 0.0001F)) return false;
    f32 t = ((bw * d0y) - (bh * d0x)) / area;
    if (t > 0.0F) *out = t < 1.0F ? (Vec2){ (aw * t) + a0x, (ah * t) + a0y } : (Vec2){ a1x, a1y };
    else *out = (Vec2){ a0x, a0y };
    return true;
}

// ref: mplib.c:mpLineIntersectionH — a level line, crossed going down
static bool line_cross_h(f32 a0x, f32 a0y, f32 a1x, f32 b0x, f32 b0y, f32 b1x, f32 b1y, Vec2 *out)
{
    f32 mn, mx;
    if (a0x < a1x) {
        if ((b0x < a0x && b1x < a0x) || (a1x < b0x && a1x < b1x)) return false;
        if (b0y - a0y < -0.0001F || b1y - a0y > 0.0001F) return false;
        mn = a0x;
        mx = a1x;
    } else {
        if ((b0x < a1x && b1x < a1x) || (a0x < b0x && a0x < b1x)) return false;
        if (b1y - a0y < -0.0001F || b0y - a0y > 0.0001F) return false;
        mn = a1x;
        mx = a0x;
    }
    f32 dby = b1y - b0y, dbx = b1x - b0x;
    if (sm_absf(dby) < 0.0001F) return false;
    f32 nx = dbx / dby * (a0y - b0y) + b0x;
    if (nx - mn < 0.0F) {
        if (nx - mn < -0.1F) return false;
        nx = mn;
    }
    if (nx - mx > 0.0F) {
        if (nx - mx > 0.1F) return false;
        nx = mx;
    }
    *out = (Vec2){ nx, a0y };
    return true;
}

// The floor crossing on segment a-b nearest a (ref: mplib.c:mpCheckFloor with y_offset 0.1, the
// enabled floors in their stored vertex order, each end pushed a unit further along the line where
// another line joins it: mpLib_8004ED5C).
static bool floor_cross_line(const World *w, f32 ax, f32 ay, f32 bx, f32 by, Vec2 *out, s32 *line)
{
    if (!world_stage(w)) return false;
    Stage st = world_stage_view(w);
    bool hit = false;
    f32 best = 3.4e38F;
    for (s32 l = 0; l < st.nlines; l++) {
        if (st.lines[l].kind != SM_LINE_FLOOR || !stage_line_on(&st, l)) continue;
        for (s32 s = 0; s < stage_line_nsegs(&st, l); s++) {
            Vec2 u = stage_line_vert(&st, l, s), v = stage_line_vert(&st, l, s + 1);
            bool pv = melee_line_link_v(w, &st, l, false) != -1, nx = melee_line_link_v(w, &st, l, true) != -1;
            if (pv || nx) {
                f32 dist = melee_sqrtf((u.x - v.x) * (u.x - v.x) + (u.y - v.y) * (u.y - v.y));
                Vec2 u0 = u;
                if (pv && dist > 0.001F) u = (Vec2){ u.x + (u.x - v.x) / dist, u.y + (u.y - v.y) / dist };
                if (nx && dist > 0.001F) v = (Vec2){ v.x + (v.x - u0.x) / dist, v.y + (v.y - u0.y) / dist };
            }
            u.y += 0.1F;
            v.y += 0.1F;
            Vec2 q;
            bool ok = sm_absf(u.y - v.y) > 0.0001F ? line_cross(u.x, u.y, v.x, v.y, ax, ay, bx, by, &q)
                                                    : ay >= by && line_cross_h(u.x, u.y, v.x, ax, ay, bx, by, &q);
            if (!ok) continue;
            f32 d2 = (q.x - ax) * (q.x - ax) + (q.y - ay) * (q.y - ay);
            if (best > d2) {
                best = d2;
                *out = q;
                if (line) *line = l;
                hit = true;
            }
        }
    }
    return hit;
}

static bool floor_cross(const World *w, f32 ax, f32 ay, f32 bx, f32 by, Vec2 *out)
{
    return floor_cross_line(w, ax, ay, bx, by, out, NULL);
}

bool melee_check_floor(const World *w, f32 ax, f32 ay, f32 bx, f32 by, Vec2 *out, s32 *line)
{
    return floor_cross_line(w, ax, ay, bx, by, out, line);
}

// --- setup and switching -------------------------------------------------------------------------

static Vec3 bone_rot(const BonePose *b) { return v3(b->r[0], b->r[1], b->r[2]); }

// ref: lb_00F9.c:lb_8000FD48, lb_80011710: one chain's links from the pose's world matrices `m`
void melee_dyn_set_init(const BonePose *pose, const MeleeMtx *m, const MeleeDynSetDesc *s, MeleeDynLink *lk)
{
    for (u32 k = 0; k < s->count; k++) {
        MeleeDynLink *l = &lk[k];
        u16 j = (u16)(s->joint + (s16)k);
        l->pos = v3(m[j].m[0][3], m[j].m[1][3], m[j].m[2][3]);
        l->axis = v3(1.0F, 0.0F, 0.0F);
        l->angvel = 0.0F;
        l->length = 0.0F;
        l->dom = 0;
        if (k + 1 < s->count) {
            u16 n = (u16)(j + 1);
            Vec3 np = v3(m[n].m[0][3], m[n].m[1][3], m[n].m[2][3]);
            f32 dx = l->pos.x - np.x, dy2 = l->pos.y - np.y, dz = l->pos.z - np.z;
            f32 d2 = dz * dz + (dx * dx + dy2 * dy2);
            l->length = d2 > 0.0F ? melee_sqrtf(d2) : d2;
            Vec3 t = pose[n].t;
            f32 tx = sm_absf(t.x), ty = sm_absf(t.y), tz = sm_absf(t.z);
            l->dom = tz > ty ? (tz > tx ? -1 : 0) : (ty > tx ? 1 : 0);
        }
        l->grav = l->length != 0.0F ? s->grav / l->length : 0.0F;
    }
}

void melee_dyn_init(World *w, Entity *e)
{
    const MeleeChar *c = melee_char(w, e);
    const MeleeDynDesc *d = &c->dyn;
    MeleeDyn *dy = &melee_ext(e)->dyn;
    memset(dy, 0, sizeof *dy);
    if (!d->nsets) return;
    MeleeMtx m[SM_MAX_BONES];
    mskel_world_all(&c->skel, e->pose.bone, m);
    // ref: lb_00F9.c:lb_8000FD48, lb_80011710
    for (u32 i = 0; i < d->nsets; i++) {
        const MeleeDynSetDesc *s = &d->set[i];
        melee_dyn_set_init(e->pose.bone, m, s, &dy->link[s->link0]);
        for (u32 k = 0; k < s->count; k++) {
            u16 j = (u16)(s->joint + (s16)k);
            dy->seen[s->link0 + k] = dy->link[s->link0 + k].pos;
            // ref: ftdynamics.c:ftCo_8009CB40(fp, i, 1, NULL): dynamics on, quaternion flag off
            e->pose.bone[j].flags = (e->pose.bone[j].flags | MELEE_BONE_DYN) & ~(u32)SM_BONE_QUAT;
            e->pose.target[j].flags |= MELEE_BONE_DYN;
        }
        dy->first[i] = 0;
    }
    // which links each hurtbox's bone hangs from
    for (u32 h = 0; h < c->nhurt && h < 15; h++) {
        for (s32 j = c->hurt[h].joint; j >= 0 && j < c->skel.njoints; j = c->skel.parent[j])
            for (u32 i = 0; i < d->nsets; i++) {
                const MeleeDynSetDesc *s = &d->set[i];
                if (j >= s->joint && j < s->joint + s->count) dy->hurt_links[h] |= (u16)(1u << (s->link0 + (u32)(j - s->joint)));
            }
    }
}

static void see_link(World *w, Entity *e, u32 i, u32 k)
{
    const MeleeChar *c = melee_char(w, e);
    const MeleeDynSetDesc *s = &c->dyn.set[i];
    MeleeMtx m;
    melee_joint_mtx(w, e, s->joint + (s16)k, &m);
    melee_ext(e)->dyn.seen[s->link0 + k] = v3(m.m[0][3], m.m[1][3], m.m[2][3]);
}

void melee_dyn_frame_end(World *w, Entity *e)
{
    const MeleeDynDesc *d = &melee_char(w, e)->dyn;
    for (u32 i = 0; i < d->nsets; i++)
        for (u32 k = 0; k < d->set[i].count; k++) see_link(w, e, i, k);
}

void melee_dyn_hurt_seen(World *w, Entity *e, u32 h)
{
    const MeleeDynDesc *d = &melee_char(w, e)->dyn;
    u16 mask = h < 15 ? melee_ext(e)->dyn.hurt_links[h] : 0;
    for (u32 i = 0; mask && i < d->nsets; i++)
        for (u32 k = 0; k < d->set[i].count; k++)
            if (mask & (1u << (d->set[i].link0 + k))) see_link(w, e, i, k);
}

// ref: ftdynamics.c:ftCo_8009CB40 with arg3 = NULL: every joint of chain i on or off.
static void chain_set(World *w, Entity *e, u32 i, bool on)
{
    const MeleeChar *c = melee_char(w, e);
    const MeleeDynSetDesc *s = &c->dyn.set[i];
    MeleeDyn *dy = &melee_ext(e)->dyn;
    dy->first[i] = on ? 0 : MELEE_DYN_OFF;
    for (u32 k = 0; k < s->count; k++) {
        u16 j = (u16)(s->joint + (s16)k);
        BonePose *b = &e->pose.bone[j];
        if (on && !(b->flags & MELEE_BONE_DYN)) {
            // ftCo_8009CB40_inline: restart from where the joint's matrix last put it
            MeleeDynLink *l = &dy->link[s->link0 + k];
            l->pos = dy->seen[s->link0 + k];
            l->angvel = 0.0F;
            b->t = c->skel.rest_translate[j];
            b->s = c->skel.rest_scale[j];
        }
        if (on) {
            b->flags = (b->flags | MELEE_BONE_DYN) & ~(u32)SM_BONE_QUAT;
            e->pose.target[j].flags |= MELEE_BONE_DYN;
        } else {
            b->flags &= ~(u32)MELEE_BONE_DYN;
            e->pose.target[j].flags &= ~(u32)MELEE_BONE_DYN;
        }
    }
}

// Animation flag bits (Fighter.x594, big-endian bitfield order).
#define ANIM_DYN_OFF (1u << 28)      // x594_b3: the animation drives the chains
#define ANIM_DYN_TREES (1u << 27)    // x594_b4: per-chain trees (ftData.x2C->x10)

void melee_dyn_motion(World *w, Entity *e)
{
    const MeleeChar *c = melee_char(w, e);
    const MeleeExt *x = melee_cext(e);
    if (!c->dyn.nsets || x->anim_id < 0) return;
    bool on;
    if (x->anim_flags & ANIM_DYN_TREES) {
        // ref: ftCo_8009E7B4: with no tree table every chain goes animation-driven; the per-chain
        // trees themselves are not modelled.
        if (c->dyn.has_trees && sim_warn_once(w, MELEE_WARN_FEATURE | MELEE_FEATURE_DYN_TREES))
            fprintf(stderr, "melee: bone dynamics trees (x594_b4) not modelled\n");
        on = false;
    } else {
        on = !(x->anim_flags & ANIM_DYN_OFF);
    }
    for (u32 i = 0; i < c->dyn.nsets; i++) chain_set(w, e, i, on);
}

// ref: ftdynamics.c:ftCo_8009E140(fp, 0): every chain goes animation-driven (not Kirby's; Jigglypuff's first only)
void melee_dyn_off(World *w, Entity *e)
{
    s32 kind = melee_char(w, e)->base.kind;
    if (kind == 4) return;   // MELEE_FT_KIRBY
    u32 n = melee_char(w, e)->dyn.nsets;
    if (kind == 15 && n > 1) n = 1;   // MELEE_FT_PURIN
    for (u32 i = 0; i < n; i++) chain_set(w, e, i, false);
}

// --- the step -------------------------------------------------------------------------------------

typedef MeleeDynCollider Collider;

// --- winds (ref: lb_00F9.c lb_800100B0, lb_800101C8, lb_800115F4) --------------------------------

// The wind pools: each Melee fighter's own (MeleeDyn.wind, MELEE_DYN_WINDS) and each Melee item's (MeleeItem.wind, one); NULL past
// the last. *n is the pool's size.
static MeleeWind *wind_pool(const World *w, s32 *i, int *n)
{
    for (; *i < w->nentities; (*i)++) {
        Entity *e = (Entity *)&w->entities[*i];
        if (e->game != SM_GAME_MELEE) continue;
        if (e->kind == SM_KIND_FIGHTER) return *n = MELEE_DYN_WINDS, melee_ext(e)->dyn.wind;
        if (e->kind == SM_KIND_ARTICLE) return *n = 1, &melee_item(e)->wind;
    }
    return NULL;
}
#define FOR_WIND_POOLS(w, pool, n) for (s32 pi_ = 0; ((pool) = wind_pool((w), &pi_, &(n))) != NULL; pi_++)

void melee_dyn_wind_point(World *w, Entity *e, Vec3 pos, s32 count, f32 scale, f32 decay, f32 angle)
{
    // an item's wind is kept with the item (the game's list is one for every maker)
    int n = e->kind == SM_KIND_FIGHTER ? MELEE_DYN_WINDS : 1;
    MeleeWind *pool = e->kind == SM_KIND_FIGHTER ? melee_ext(e)->dyn.wind : &melee_item(e)->wind;
    MeleeWind *wd = NULL;
    for (int i = 0; i < n && !wd; i++)
        if (!pool[i].kind) wd = &pool[i];
    if (!wd) {   // the pool is full: the oldest of ours goes (the game's pool is 8, shared)
        wd = &pool[0];
        for (int i = 1; i < n; i++)
            if (pool[i].seq < wd->seq) wd = &pool[i];
    }
    memset(wd, 0, sizeof *wd);
    wd->kind = 2;
    wd->prio = 0x64;
    wd->pos = pos;
    wd->scale = scale;
    wd->decay = decay;
    wd->count = count;
    wd->angle_f = angle;
    wd->box[0] = -10000.0F;
    wd->box[1] = 10000.0F;
    wd->box[2] = 10000.0F;
    wd->box[3] = -10000.0F;
    wd->seq = melee_world(w)->wind_seq++;
}

void melee_dyn_wind_update(World *w)
{
    MeleeWind *pool;
    int n;
    FOR_WIND_POOLS(w, pool, n) {
        for (int k = 0; k < n; k++) {
            MeleeWind *wd = &pool[k];
            if (!wd->kind) continue;
            wd->scale -= wd->decay;
            if ((f64)wd->scale < 0.0) wd->scale = 0.0F;
            if (wd->count > 0) wd->count--;
            wd->angle_i++;
            if (wd->count == 0) memset(wd, 0, sizeof *wd);
        }
    }
}

static bool any_wind(const World *w)
{
    MeleeWind *pool;
    int n;
    FOR_WIND_POOLS(w, pool, n) {
        for (int k = 0; k < n; k++)
            if (pool[k].kind) return true;
    }
    return false;
}

static f32 vnorm(Vec3 *v);

bool melee_dyn_any_wind(const World *w) { return any_wind(w); }

// ref: lb_00F9.c:lb_800101C8 — the winds' force at p, newest first: its direction in *out, its size
// returned
static f32 wind_force(const World *w, Vec3 p, Vec3 *out)
{
    *out = v3(0.0F, 0.0F, 0.0F);
    u32 last = 0xFFFFFFFFu;
    for (;;) {
        const MeleeWind *best = NULL;   // the newest wind older than the last one summed
        MeleeWind *pool;
        int n;
        FOR_WIND_POOLS(w, pool, n) {
            for (int k = 0; k < n; k++) {
                const MeleeWind *wd = &pool[k];
                if (wd->kind && wd->seq < last && (!best || wd->seq > best->seq)) best = wd;
            }
        }
        if (!best) break;
        last = best->seq;
        f32 s0 = (f32)(0.5 * (f64)best->scale * (1.0 + (f64)melee_cosf((f32)best->angle_i * best->angle_f)));
        if (best->kind == 1) {
            if (p.x > best->box[0] && p.x < best->box[2] && p.y < best->box[1] && p.y > best->box[3]) {
                out->x += best->pos.x * s0;
                out->y += best->pos.y * s0;
                out->z += best->pos.z * s0;
            }
        } else {
            Vec3 d = v3(p.x - best->pos.x, p.y - best->pos.y, p.z - best->pos.z);
            f32 f = (f32)(0.05 * (f64)vnorm(&d));
            if ((f64)f < 1.0) f = 1.0F;
            f32 s1 = (f32)(1.0 / (f64)(f * f));
            out->x += s1 * (d.x * s0);
            out->y += s1 * (d.y * s0);
            out->z += s1 * (d.z * s0);
        }
    }
    return vnorm(out);
}

// ref: lb_00F9.c:lb_8001044C (no wind: lb_804D63B0 is empty)
// `e` is the sim's fighter whose pose `bone` is (the thrown constraint applies to its joint
// matrices), NULL for the render's own copy of a pose (melee_hair.c).
void melee_dyn_chain(const World *w, const Entity *e, const Skeleton *sk, BonePose *pose, const MeleeDynSetDesc *s,
                     const MeleeDynLinkDesc *ld, MeleeDynLink *lk, u32 first, const Collider *coll, u32 ncoll,
                     bool ground_check, u32 first_active, bool winds)
{
    if (first > 0xFF || first >= s->count) return;
    u16 j = (u16)(s->joint + (s16)first);
    Mtx34 parent, tmp, bone, cons, trans, scale;
    s16 pj = sk->parent[j];
    if (pj >= 0) {
        MeleeMtx pm;
        if (e) melee_joint_mtx(w, e, pj, &pm);
        else mskel_world_mtx(sk, pose, (u16)pj, &pm);
        mtx_copy(parent, pm.m);
    } else {
        mtx_trans(parent, v3(0.0F, 0.0F, 0.0F));
    }
    bool on_ground = false;
    u32 k = first;
    for (; k + 1 < s->count; k++, j++) {
        BonePose *b = &pose[j];
        MeleeDynLink *cur = &lk[k], *next = &lk[k + 1];
        const MeleeDynLinkDesc *p = &ld[k];
        Vec3 child_t = pose[j + 1].t;
        f32 angle_diff, force_mag = 0.0F;

        mtx_trans(trans, b->t);
        mtx_concat(parent, trans, bone);
        mtx_euler(tmp, p->rot);
        mtx_concat(bone, tmp, cons);
        mtx_euler(tmp, bone_rot(b));
        mtx_concat(bone, tmp, bone);
        mtx_scale(scale, b->s);
        mtx_concat(bone, scale, bone);
        mtx_concat(cons, scale, cons);
        cur->pos = v3(bone[0][3], bone[1][3], bone[2][3]);

        Vec3 natural = mtx_point(cons, child_t);
        natural = v3(natural.x - cur->pos.x, natural.y - cur->pos.y, natural.z - cur->pos.z);
        Vec3 current = mtx_point(bone, child_t);
        current = v3(current.x - cur->pos.x, current.y - cur->pos.y, current.z - cur->pos.z);
        Vec3 link = v3(next->pos.x - cur->pos.x, next->pos.y - cur->pos.y, next->pos.z - cur->pos.z);
        vnorm(&natural);
        vnorm(&current);
        vnorm(&link);
        Vec3 saved = link;

        // stiffness: toward the animated direction
        if (p->stiff * s->stiff_mul < 1.0F) {
            f32 a = sm_absf(vangle(link, current));
            if (a != 0.0F) {
                Vec3 ax = vcross(link, current);
                vnorm(&ax);
                vrotate(&link, ax, a * (f32)(1.0 - (f64)(p->stiff * s->stiff_mul)));
            }
        }
        // gravity
        {
            Vec3 g = v3(0.0F, -1.0F, 0.0F);
            f32 a = vangle(link, g);
            if (a != 0.0F) {
                f32 rot = sm_absf(cur->grav * melee_sinf(a));
                Vec3 ax = vcross(link, g);
                vnorm(&ax);
                vrotate(&link, ax, rot);
            }
        }
        // the winds' force, from the first active link on (on the next joint's last position)
        if (winds && first_active <= k) {
            Vec3 fd;
            force_mag = wind_force(w, next->pos, &fd);
            f32 a = vangle(link, fd);
            if (a != 0.0F) {
                f32 rot = sm_absf((force_mag * melee_sinf(a)) / cur->length);
                Vec3 ax = vcross(link, fd);
                vnorm(&ax);
                vrotate(&link, ax, rot);
            }
        }
        // angular velocity
        if (cur->angvel != 0.0F) vrotate(&link, cur->axis, cur->angvel);
        // per-frame swing limit
        if (force_mag < cur->grav * cur->length) {
            Vec3 cl = saved;
            if (vangle(cl, link) > p->max_angle) {
                Vec3 ax = vcross(cl, link);
                vnorm(&ax);
                vrotate(&cl, ax, p->max_angle);
                link = cl;
            }
        }
        // convergence
        if (p->conv > 0.0F) {
            if (vangle(natural, link) < p->conv) {
                link = natural;
            } else {
                Vec3 ax = vcross(link, natural);
                vnorm(&ax);
                vrotate(&link, ax, p->conv);
            }
        }
        // deviation limit
        {
            f32 dev = vangle(natural, link);
            if (dev > p->max_dev) {
                Vec3 ax = vcross(link, natural);
                vnorm(&ax);
                vrotate(&link, ax, dev - p->max_dev);
            }
        }
        // colliders
        if (ncoll) {
            vnorm(&link);
            for (u32 ci = 0; ci < ncoll; ci++) {
                Vec3 nb = v3(link.x * cur->length + cur->pos.x, link.y * cur->length + cur->pos.y,
                             link.z * cur->length + cur->pos.z);
                Vec3 cd = v3(coll[ci].pos.x - cur->pos.x, coll[ci].pos.y - cur->pos.y, coll[ci].pos.z - cur->pos.z);
                f32 dist = melee_sqrtf(cd.z * cd.z + (cd.x * cd.x + cd.y * cd.y));
                if (dist > coll[ci].radius && seg_sphere(cur->pos, nb, coll[ci].pos, 0.1F, coll[ci].radius)) {
                    f32 ca = vangle(cd, link);
                    if (ca != 0.0F) {
                        f32 ar = (f32)(0.1 + (f64)coll[ci].radius);
                        f32 side = melee_sqrtf(dist * dist - ar * ar);
                        f32 av = sm_absf(melee_atan2f(ar, side)) - ca;
                        if (av > 0.0F) {
                            Vec3 ax = vcross(cd, link);
                            vnorm(&ax);
                            vrotate(&link, ax, av);
                        }
                    }
                }
            }
        }
        // the floor
        if (ground_check) {
            vnorm(&link);
            Vec2 fp;
            Vec3 g = v3(0.0F, -1.0F, 0.0F);
            if (on_ground) {
                f32 ex = link.x * cur->length + cur->pos.x, ey = link.y * cur->length + cur->pos.y;
                bool hit = floor_cross(w, ex, (f32)(1.0 + (f64)ey), ex, (f32)((f64)ey - 1.0), &fp);
                Vec3 ax = vcross(g, link);
                vnorm(&ax);
                vrotate(&g, ax, 1.5707964F);
                link = g;
                on_ground = hit;
            } else if (floor_cross(w, cur->pos.x, (f32)(1.0 + (f64)cur->pos.y), cur->pos.x, cur->pos.y, &fp)) {
                Vec3 ax = vcross(g, link);
                vnorm(&ax);
                vrotate(&g, ax, 1.5707964F);
                on_ground = true;
                link = g;
            } else {
                f32 ex = link.x * cur->length + cur->pos.x, ey = link.y * cur->length + cur->pos.y;
                if (floor_cross(w, cur->pos.x, cur->pos.y, ex, ey, &fp)) {
                    f32 hd = sm_absf(cur->pos.y - fp.y);
                    f32 hz = melee_sqrtf(-(hd * hd - cur->length * cur->length));
                    f32 ga = sm_absf(melee_atan2f(hz, hd));
                    Vec3 ax = vcross(g, link);
                    vnorm(&ax);
                    vrotate(&g, ax, ga);
                    on_ground = true;
                    link = g;
                } else {
                    on_ground = false;
                }
            }
        }
        // the turn from the current direction, and the next frame's angular velocity
        angle_diff = vangle(current, link);
        Vec3 rax = vcross(current, link);
        vnorm(&rax);
        {
            Vec3 adj = current;
            vrotate(&adj, rax, angle_diff);
            link = adj;
        }
        cur->angvel = on_ground ? 0.0F : vangle(saved, link);
        if (sm_absf(cur->angvel) > 0.0F) {
            cur->axis = vcross(saved, link);
            vnorm(&cur->axis);
        }
        if (cur->angvel != 0.0F) {
            f32 av = cur->angvel;
            if (av > p->damp) cur->angvel = av - p->damp;
            else if (av < -p->damp) cur->angvel = av + p->damp;
            else cur->angvel = 0.0F;
        }
        // write the turn into the joint's rotation
        if (!(angle_diff < 0.00001F && angle_diff > -0.00001F)) {
            mtx_transpose(parent, bone);
            Vec3 la = mtx_point(bone, rax);
            bool zero = !(la.x >= 0.00001F || la.x <= -0.00001F || la.y >= 0.00001F || la.y <= -0.00001F ||
                          la.z >= 0.00001F || la.z <= -0.00001F);
            Quat aq;
            if (!zero && quat_axis(la, angle_diff, &aq)) {
                Quat rq = quat_mul(aq, quat_euler(bone_rot(b)));
                mtx_quat(bone, rq);
                Vec3 r = mtx_to_euler(bone);
                b->r[0] = r.x;
                b->r[1] = r.y;
                b->r[2] = r.z;
                b->flags &= ~(u32)SM_BONE_QUAT;
            }
        }
        // settle the dominant axis
        if (cur->dom == -1) b->r[2] *= 0.9F;
        else if (cur->dom == 0) b->r[0] *= 0.9F;
        else b->r[1] *= 0.9F;
        // the next joint's parent
        mtx_concat(parent, trans, parent);
        mtx_euler(tmp, bone_rot(b));
        mtx_concat(parent, tmp, parent);
        mtx_concat(parent, scale, parent);
    }
    // the tail joint's world position
    const BonePose *b = &pose[j];
    mtx_trans(tmp, b->t);
    mtx_concat(parent, tmp, parent);
    mtx_euler(tmp, bone_rot(b));
    mtx_concat(parent, tmp, parent);
    mtx_scale(tmp, b->s);
    mtx_concat(parent, tmp, parent);
    lk[k].pos = v3(parent[0][3], parent[1][3], parent[2][3]);
}

// ref: ftdynamics.c:ftCo_8009DD94 (not Peach, Mewtwo, Bowser: their first-link and ground rules
// differ; not Flat Zone's squash)
void melee_dyn_step(World *w, Entity *e)
{
    const MeleeChar *c = melee_char(w, e);
    const MeleeDynDesc *d = &c->dyn;
    if (!d->nsets) return;
    MeleeDyn *dy = &melee_ext(e)->dyn;
    bool ground_check = e->situation == SM_GROUND;   // x34_scale.y is 1: no scaling items
    // ref: ftcoll.c:ftColl_8007AF60
    Collider coll[MELEE_DYN_COLLIDERS];
    for (u32 i = 0; i < d->ncoll; i++) {
        MeleeMtx m;
        melee_joint_mtx(w, e, d->coll[i].joint, &m);
        coll[i].pos = mskel_mtx_point(&m, d->coll[i].off);
        coll[i].radius = d->coll[i].radius;
    }
    // ref: ftdynamics.c: the winds act from link 3 on Peach's chains (all but her last) and 8 on
    // Mewtwo's, from the first elsewhere
    s32 kind = melee_char(w, e)->base.kind;
    bool winds = any_wind(w);
    for (u32 i = 0; i < d->nsets; i++) {
        u32 fa = kind == 9 ? (i + 1 < d->nsets ? 3u : 0u) : kind == 16 ? 8u : 0u;
        melee_dyn_chain(w, e, &c->skel, e->pose.bone, &d->set[i], &d->link[d->set[i].link0], &dy->link[d->set[i].link0],
                        dy->first[i], coll, d->ncoll, ground_check, fa, winds);
    }
}

// --- leg IK (Fighter_procIK) ---------------------------------------------------------------------

// ref: dolphin mtx.c:C_MTXRotAxisRad (the axis normalized first)
static void mtx_rot_axis(Mtx34 m, Vec3 ax, f32 rad)
{
    vnorm(&ax);
    f32 s = melee_sinf(rad), c = melee_cosf(rad), t = 1.0F - c;
    f32 x = ax.x, y = ax.y, z = ax.z, xx = x * x, yy = y * y, zz = z * z, xy = x * y, xz = x * z, yz = y * z;
    m[0][0] = t * xx + c;
    m[0][1] = t * xy - s * z;
    m[0][2] = t * xz + s * y;
    m[1][0] = t * xy + s * z;
    m[1][1] = t * yy + c;
    m[1][2] = t * yz - s * x;
    m[2][0] = t * xz - s * y;
    m[2][1] = t * yz + s * x;
    m[2][2] = t * zz + c;
    m[0][3] = m[1][3] = m[2][3] = 0.0F;
}

// ref: mtx.c:HSD_MkRotationMtx (Euler XYZ, the MSL sinf / cosf)
static void mtx_rot_euler(Mtx34 m, Vec3 r)
{
    f32 sx = melee_sinf(r.x), cx = melee_cosf(r.x), sy = melee_sinf(r.y), cy = melee_cosf(r.y);
    f32 sz = melee_sinf(r.z), cz = melee_cosf(r.z);
    m[0][0] = cy * cz;
    m[1][0] = cy * sz;
    m[2][0] = -sy;
    m[0][1] = cz * (sx * sy) - cx * sz;
    m[1][1] = sz * (sx * sy) + cx * cz;
    m[2][1] = cy * sx;
    m[0][2] = cz * (cx * sy) + sx * sz;
    m[1][2] = sz * (cx * sy) - sx * cz;
    m[2][2] = cy * cx;
    m[0][3] = m[1][3] = m[2][3] = 0.0F;
}

// ref: quatlib.c:MatToQuat (the columns' scale divided out); q = (x, y, z, w)
static void mtx_to_quat_r(Mtx34 m, f32 *q)
{
    static const int nxt[3] = { 1, 2, 0 };
    f32 len[3];
    for (int c = 0; c < 3; c++) len[c] = sm_sqrtf(m[0][c] * m[0][c] + m[1][c] * m[1][c] + m[2][c] * m[2][c]);
    f32 s = m[0][0] / len[0] + m[1][1] / len[1] + m[2][2] / len[2];
    if (s > 0.0F) {
        s = sm_sqrtf(1.0F + s);
        q[3] = 0.5F * s;
        f32 sc = 0.5F / s;
        q[0] = sc * ((m[2][1] / len[1]) - (m[1][2] / len[2]));
        q[1] = sc * ((m[0][2] / len[2]) - (m[2][0] / len[0]));
        q[2] = sc * ((m[1][0] / len[0]) - (m[0][1] / len[1]));
        return;
    }
    int i = 0;
    if (m[1][1] / len[1] > m[0][0] / len[0]) i = 1;
    if (m[2][2] / len[2] > m[i][i] / len[i]) i = 2;
    int j = nxt[i], k = nxt[j];
    s = sm_sqrtf(1.0F + (((m[i][i] / len[i]) - (m[j][j] / len[j])) - (m[k][k] / len[k])));
    f32 sc = 0.5F / s, q3[3];
    q3[i] = 0.5F * s;
    q[3] = sc * ((m[k][j] / len[j]) - (m[j][k] / len[k]));
    q3[j] = sc * ((m[j][i] / len[i]) + (m[i][j] / len[j]));
    q3[k] = sc * ((m[k][i] / len[i]) + (m[i][k] / len[k]));
    q[0] = q3[0];
    q[1] = q3[1];
    q[2] = q3[2];
}

static Vec3 joint_pos(const World *w, const Entity *e, s32 j)
{
    MeleeMtx m;
    melee_joint_mtx(w, e, j, &m);
    return v3(m.m[0][3], m.m[1][3], m.m[2][3]);
}

// ref: lb_020A.c:fn_8002113C — the joint turned by -angle about a world axis, taken into the joint's own
// frame through its world rotation (fn_80020AEC; the columns' scale drops out of the normalized axis)
static void ik_turn(const World *w, Entity *e, s32 j, Vec3 axis, f32 angle)
{
    BonePose *b = &e->pose.bone[j];
    MeleeMtx m;
    melee_joint_mtx(w, e, j, &m);
    Vec3 col[3];
    for (int c = 0; c < 3; c++) {
        col[c] = v3(m.m[0][c], m.m[1][c], m.m[2][c]);
        vnorm(&col[c]);
    }
    Vec3 local = v3(col[0].x * axis.x + col[0].y * axis.y + col[0].z * axis.z,
                    col[1].x * axis.x + col[1].y * axis.y + col[1].z * axis.z,
                    col[2].x * axis.x + col[2].y * axis.y + col[2].z * axis.z);
    Mtx34 rot, cur, res;
    mtx_rot_axis(rot, local, -angle);
    if (b->flags & SM_BONE_QUAT) {   // (a joint mid-blend holds a quaternion)
        mtx_quat(cur, (Quat){ b->r[0], b->r[1], b->r[2], b->r[3] });
        mtx_concat(cur, rot, res);
        mtx_to_quat_r(res, b->r);
        return;
    }
    mtx_rot_euler(cur, bone_rot(b));
    mtx_concat(cur, rot, res);
    Vec3 r = mtx_to_euler(res);
    b->r[0] = r.x;
    b->r[1] = r.y;
    b->r[2] = r.z;
}

// ref: lb_020A.c:lbBgFlash_80021410 — the two-bone solve: hip `j0` and knee `j1` turned about the knee's
// z axis so the ankle reaches p4; p0..p2 the hip, knee and ankle, p3 the ankle at the leg's length
static void ik_solve(const World *w, Entity *e, s32 j0, s32 j1, Vec3 p0, Vec3 p1, Vec3 p2, Vec3 p3, Vec3 p4)
{
    MeleeMtx m1;
    melee_joint_mtx(w, e, j1, &m1);
    Vec3 ax = v3(m1.m[0][2], m1.m[1][2], m1.m[2][2]);
    vnorm(&ax);
    // p4, p0 and p1 onto the plane through the knee across its axis
    f32 dot = -((ax.z * p1.z) + ((ax.x * p1.x) + (ax.y * p1.y)));
    f32 d = -(dot + ((p4.z * ax.z) + ((p4.x * ax.x) + (p4.y * ax.y))));
    p4 = v3((d * ax.x) + p4.x, (d * ax.y) + p4.y, (d * ax.z) + p4.z);
    d = -(dot + ((p0.z * ax.z) + ((p0.x * ax.x) + (p0.y * ax.y))));
    p0 = v3((d * ax.x) + p0.x, (d * ax.y) + p0.y, (d * ax.z) + p0.z);
    d = -(dot + ((p1.z * ax.z) + ((p1.x * ax.x) + (p1.y * ax.y))));
    p1 = v3((d * ax.x) + p1.x, (d * ax.y) + p1.y, (d * ax.z) + p1.z);

    Vec3 hip_knee = v3(p1.x - p0.x, p1.y - p0.y, p1.z - p0.z);
    f32 angle1 = vangle(v3(p4.x - p0.x, p4.y - p0.y, p4.z - p0.z), hip_knee);
    f32 angle2 = (f32)(MELEE_PI - (f64)vangle(v3(p2.x - p1.x, p2.y - p1.y, p2.z - p1.z), hip_knee));
    f32 dx = p0.x - p4.x, dy = p0.y - p4.y, dz = p0.z - p4.z;
    f32 len_ab = melee_sqrtf((dz * dz) + ((dx * dx) + (dy * dy)));
    dx = p0.x - p1.x, dy = p0.y - p1.y, dz = p0.z - p1.z;
    f32 len_bc = melee_sqrtf((dz * dz) + ((dx * dx) + (dy * dy)));
    dx = p1.x - p3.x, dy = p1.y - p3.y, dz = p1.z - p3.z;
    f32 len_ac = melee_sqrtf((dz * dz) + ((dx * dx) + (dy * dy)));
    // a reach past 10/11 of the leg is eased toward its full length
    f32 sum = (10.0F * (len_bc + len_ac)) / 11.0F;
    f32 sp = sum * (sum * sum);
    for (int i = 0; i < 8; i++) sp = sum * sp;
    f32 lp = len_ab * (len_ab * (len_ab * len_ab));
    for (int i = 0; i < 5; i++) lp = len_ab * lp;
    f32 last = len_ab * lp;
    if (len_ab > sum) len_ab = ((11.0F * sum) / 10.0F) + (-sp / (10.0F * last));
    f32 a2 = len_bc * len_bc, b2 = len_ab * len_ab, c2 = len_ac * len_ac, two_a = 2.0F * len_bc;
    f32 cos1 = ((a2 + b2) - c2) / (two_a * len_ab);
    f32 cos2 = ((a2 + c2) - b2) / (two_a * len_ac);
    cos1 = cos1 > 1.0F ? 1.0F : cos1 < -1.0F ? -1.0F : cos1;
    cos2 = cos2 > 1.0F ? 1.0F : cos2 < -1.0F ? -1.0F : cos2;
    f32 acos1 = melee_acosf(cos1), acos2 = melee_acosf(cos2);
    f64 rem = MELEE_PI - (f64)acos2;
    if (rem < 0.1745329201221466) {   // the knee stays 10 degrees short of straight
        f32 ratio = (f32)((rem < 0.0 ? -rem : rem) / 0.1745329201221466);
        acos2 = (f32)(2.9670597334676465 + (f64)(f32)((f64)ratio * ((f64)acos2 - 2.9670597334676465)));
    }
    ik_turn(w, e, j0, ax, acos1 - angle1);
    ik_turn(w, e, j1, ax, acos2 - angle2);
}

// ref: lb_020A.c:lbBgFlash_80020E38 — the foot turned about its z axis toward the floor's normal (Euler joints)
static void ik_foot(const World *w, Entity *e, s32 j, Vec3 n, f32 max_angle, f32 min_angle)
{
    if ((n.x * n.x) + (n.y * n.y) + (n.z * n.z) == 0.0F) return;
    MeleeMtx m;
    melee_joint_mtx(w, e, j, &m);
    f32 zx = m.m[0][2], zy = m.m[1][2], zz = m.m[2][2];
    f32 mag = melee_sqrtf((zz * zz) + ((zx * zx) + (zy * zy)));
    if (mag == 0.0F) return;
    f32 a = melee_atan2f(-n.x * (zz / mag), n.y);
    if (a > max_angle) a = max_angle;
    if (a < -min_angle) a = -min_angle;
    BonePose *b = &e->pose.bone[j];
    if (b->flags & SM_BONE_QUAT) {   // PSMTXQuat, MTXRotRad 'z', MatToQuat
        Mtx34 qm, rz, res;
        mtx_quat(qm, (Quat){ b->r[0], b->r[1], b->r[2], b->r[3] });
        mtx_rot_axis(rz, v3(0.0F, 0.0F, 1.0F), a);
        mtx_concat(qm, rz, res);
        mtx_to_quat_r(res, b->r);
        return;
    }
    b->r[2] = a + b->r[2];
}

// ref: mplib.c:mpLib_8004DD90_Floor — the floor's height under p.x less p.y (+0.0001), walking on to the
// neighbouring floors; false past the chain's end by more than 0.1
static bool ik_floor(const World *w, const Stage *st, s32 line, Vec3 p, f32 *dy, Vec3 *normal)
{
    s32 dir = 0;
    f32 x = p.x;
    Vec2 a = stage_line_p0(st, line), b = stage_line_p1(st, line);
    for (s32 guard = 0; guard < 256; guard++) {
        a = stage_line_p0(st, line);
        b = stage_line_p1(st, line);
        x = p.x;
        if (x < a.x) {
            if (dir == 1) {
                x = a.x;
                break;
            }
            s32 nl = melee_line_link_v(w, st, line, false);
            if (nl == -1 || st->lines[nl].kind != SM_LINE_FLOOR) {
                if ((f64)(x - a.x) < -0.1) return false;
                x = a.x;
                break;
            }
            line = nl;
            dir = -1;
        } else if (x > b.x) {
            if (dir == -1) {
                x = b.x;
                break;
            }
            s32 nl = melee_line_link_v(w, st, line, true);
            if (nl == -1 || st->lines[nl].kind != SM_LINE_FLOOR) {
                if ((f64)(x - b.x) > 0.1) return false;
                x = b.x;
                break;
            }
            line = nl;   // (the game leaves dir as it was here)
        } else {
            break;
        }
    }
    *dy = (f32)((f64)((b.y - a.y) * (x - a.x) / (b.x - a.x) + a.y - p.y) + 0.0001);
    *normal = v3(-(b.y - a.y), b.x - a.x, 0.0F);
    vnorm(normal);
    return true;
}

// ref: ft_0899.c:fn_8008998C — the ankle's target moved by the floor's height under it relative to the
// fighter's root, at most 0.45 of its horizontal distance from the root; false when it stays put
static bool ik_target(const World *w, const Entity *e, Vec3 *p4, Vec3 *normal)
{
    *normal = v3(0.0F, 0.0F, 0.0F);
    if (!world_stage(w)) return false;
    Stage st = world_stage_view(w);
    s32 line = e->coll.floor_line;
    if (line < 0 || line >= st.nlines) return false;
    Vec3 root = e->pose.bone[0].t;
    f32 fy, dy;
    if (ik_floor(w, &st, line, *p4, &fy, normal)) {
        dy = (p4->y + fy) - root.y;
    } else {
        Vec2 edge;
        if (!melee_env_floor_edge(w, e, false, &edge)) return false;
        if (p4->x > edge.x && !melee_env_floor_edge(w, e, true, &edge)) return false;
        dy = edge.y - root.y;
    }
    if (sm_absf(dy) < 0.0001F) return false;
    if (p4->x != root.x) {
        f32 dx = p4->x - root.x, slope = dy / dx;
        if (slope > 0.45F) dy = 0.45F * dx;
        else if (slope < -0.45F) dy = -0.45F * dx;
    } else {
        dy = 0.0F;
    }
    p4->y += dy;
    return true;
}

void melee_leg_ik_restore(Entity *e)
{
    MeleeExt *x = melee_ext(e);
    if (!x->ik_saved) return;
    for (u32 leg = 0; leg < 2; leg++) {
        if (!(x->ik_saved & (1u << leg))) continue;
        for (u32 k = 0; k < 3; k++) memcpy(e->pose.bone[x->ik_joint[leg][k]].r, x->ik_rot[leg][k], sizeof x->ik_rot[leg][k]);
    }
    x->ik_saved = 0;
}

static f32 line_angle_normal(const Stage *st, s32 l, f32 facing)
{
    Vec2 a = stage_line_p0(st, l), b = stage_line_p1(st, l);
    Vec3 n = v3(-(b.y - a.y), b.x - a.x, 0.0F);   // mpLineGetNormal
    vnorm(&n);
    return facing * melee_atan2f(n.x, n.y);
}

// ref: ft_0899.c:ft_80089B08's bit 4 — TopN turned about x by the floor's angle (a floor line under 5 long takes its
// neighbouring floors' mean when that differs by more than 10 degrees), at most ftCommonData.x804 degrees
static void slope_tilt(World *w, Entity *e)
{
    if (!world_stage(w)) return;
    Stage st = world_stage_view(w);
    s32 l = e->coll.floor_line;
    if (l < 0 || l >= st.nlines) return;
    f32 facing = (f32)e->posture.facing;
    f32 angle = facing * melee_atan2f(e->coll.floor_normal.x, e->coll.floor_normal.y);
    Vec2 a = stage_line_p0(&st, l), b = stage_line_p1(&st, l);
    f32 dy = b.y - a.y, dx = b.x - a.x;
    f32 len = melee_sqrtf(dx * dx + dy * dy);
    if (len < 5.0F) {
        f32 adj = 0.0F;
        s32 nl = melee_line_link_v(w, &st, l, true), pl = melee_line_link_v(w, &st, l, false);
        if (nl != -1 && st.lines[nl].kind == SM_LINE_FLOOR) adj = line_angle_normal(&st, nl, facing);
        if (pl != -1 && st.lines[pl].kind == SM_LINE_FLOOR) adj = 0.5F * (line_angle_normal(&st, pl, facing) + adj);
        if (sm_absf(adj - angle) > 0.17453292F) angle = adj;
    }
    f32 mx = 0.017453292F * CD(w, x804);
    if (angle > mx) angle = mx;
    else if (angle < -mx) angle = -mx;
    e->pose.bone[0].r[0] = angle;   // ftPartSetRotX(fp, 0, angle)
}

static void legs(World *w, Entity *e);

// ref: ft_0899.c:ft_80089B08 (db_804D4AF8, the debug menu's IK switch, is on by default)
void melee_leg_ik(World *w, Entity *e)
{
    MeleeExt *x = melee_ext(e);
    melee_leg_ik_restore(e);
    if (x->h.in_hitlag || e->situation != SM_GROUND) return;
    if (x->ik_flags & 3) legs(w, e);
    if (x->ik_flags & 4) slope_tilt(w, e);
}

static void legs(World *w, Entity *e)
{
    MeleeExt *x = melee_ext(e);
    const MeleeChar *c = melee_char(w, e);
    if (!c->leg_ik) return;
    const u8 *ik = data_ptr(world_data(w, SM_GAME_MELEE), c->leg_ik);
    f32 len1 = be_f32(ik + 0xC) + be_f32(ik + 0x18);   // (x34_scale.y is 1: no scaling items)
    // bit 2: the joints x58.x0 / x8 / x10; then bit 1: x1 / x9 / x11
    for (u32 leg = 0; leg < 2; leg++) {
        if (!(x->ik_flags & (leg == 0 ? 2u : 1u))) continue;
        s32 j0 = be_u8(ik + 0x0 + leg), j1 = be_u8(ik + 0x8 + leg), j2 = be_u8(ik + 0x10 + leg);
        if (j0 >= c->skel.njoints || j1 >= c->skel.njoints || j2 >= c->skel.njoints) continue;
        Vec3 p0 = joint_pos(w, e, j0), p1 = joint_pos(w, e, j1), p2 = joint_pos(w, e, j2);
        Vec3 p3 = v3(p2.x - p1.x, p2.y - p1.y, p2.z - p1.z);
        vnorm(&p3);
        p3 = v3(p3.x * len1 + p1.x, p3.y * len1 + p1.y, p3.z * len1 + p1.z);
        s32 js[3] = { j0, j1, j2 };
        for (u32 k = 0; k < 3; k++) {
            x->ik_joint[leg][k] = (u8)js[k];
            memcpy(x->ik_rot[leg][k], e->pose.bone[js[k]].r, sizeof x->ik_rot[leg][k]);
        }
        x->ik_saved |= (u8)(1u << leg);
        Vec3 p4 = p3, n;
        if (ik_target(w, e, &p4, &n)) ik_solve(w, e, j0, j1, p0, p1, p2, p3, p4);
        ik_foot(w, e, j2, n, 0.34906584F, 0.34906584F);
    }
}
