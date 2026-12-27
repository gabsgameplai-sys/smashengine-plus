// bg_geom.c — the background's geometry, built procedurally around the focus (the world origin).
//
//   Shards   tapered, bent, twisted prisms of a few sides with a jagged cross-section, radiating
//            from the core: mostly in a "fan" plane, the rest anywhere. Lengths follow a power law
//            (a few very long ones, many short). Flat shaded, so every facet catches its own light:
//            the sculpted-spikes look (spikes pulled out of a cube).
//   Needles  the same, three-sided and very thin; they glow (bloom), the burst's speed lines.
//   Core     a sphere with a lumpy surface and smooth "sculpted" lobes, smooth shaded: the
//            liquid-metal blob at the centre.
//   Ribbons  lofts ("bridge") between two offset copies of a swooping curve round the focus: an arc
//            that spirals in or out and bobs out of its plane, twisted about itself, tapered at both
//            ends, optionally split into parallel strands. Rebuilt every frame as they flow.
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "bg.h"

typedef struct V3 { f32 x, y, z; } V3;
static inline V3 vv3(f32 x, f32 y, f32 z) { return (V3){ x, y, z }; }
static inline V3 add(V3 a, V3 b) { return vv3(a.x + b.x, a.y + b.y, a.z + b.z); }
static inline V3 sub(V3 a, V3 b) { return vv3(a.x - b.x, a.y - b.y, a.z - b.z); }
static inline V3 mul(V3 a, f32 s) { return vv3(a.x * s, a.y * s, a.z * s); }
static inline f32 dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static inline V3 cross(V3 a, V3 b) { return vv3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x); }
static inline V3 norm(V3 a)
{
    f32 l = sqrtf(dot(a, a));
    return l > 1e-9F ? mul(a, 1.0F / l) : vv3(0, 1, 0);
}

static u32 s_rng;
static f32 rnd(void)
{
    s_rng ^= s_rng << 13, s_rng ^= s_rng >> 17, s_rng ^= s_rng << 5;
    return (f32)(s_rng & 0xffffff) / 16777216.0F;
}
static f32 gauss(void) { return (rnd() + rnd() + rnd() - 1.5F) * 1.4F; }
static V3 rnd_dir(void)
{
    f32 z = rnd() * 2.0F - 1.0F, a = rnd() * 6.2831853F, r = sqrtf(1.0F - z * z);
    return vv3(r * cosf(a), r * sinf(a), z);
}
static void basis(V3 n, V3 *u, V3 *v)
{
    V3 ref = fabsf(n.y) < 0.9F ? vv3(0, 1, 0) : vv3(1, 0, 0);
    *u = norm(cross(ref, n));
    *v = cross(n, *u);
}

// value noise for the core's surface
static f32 hash3(s32 x, s32 y, s32 z)
{
    u32 h = (u32)x * 374761393u + (u32)y * 668265263u + (u32)z * 2147483647u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return (f32)(h & 0xffff) / 65535.0F;
}
static f32 vnoise(V3 p)
{
    s32 ix = (s32)floorf(p.x), iy = (s32)floorf(p.y), iz = (s32)floorf(p.z);
    f32 fx = p.x - (f32)ix, fy = p.y - (f32)iy, fz = p.z - (f32)iz;
    fx = fx * fx * (3 - 2 * fx), fy = fy * fy * (3 - 2 * fy), fz = fz * fz * (3 - 2 * fz);
    f32 a = hash3(ix, iy, iz) + (hash3(ix + 1, iy, iz) - hash3(ix, iy, iz)) * fx;
    f32 b = hash3(ix, iy + 1, iz) + (hash3(ix + 1, iy + 1, iz) - hash3(ix, iy + 1, iz)) * fx;
    f32 c = hash3(ix, iy, iz + 1) + (hash3(ix + 1, iy, iz + 1) - hash3(ix, iy, iz + 1)) * fx;
    f32 d = hash3(ix, iy + 1, iz + 1) + (hash3(ix + 1, iy + 1, iz + 1) - hash3(ix, iy + 1, iz + 1)) * fx;
    f32 e = a + (b - a) * fy, f = c + (d - c) * fy;
    return e + (f - e) * fz;
}

typedef struct Buf { BgVert *v; s32 n, cap; } Buf;
static void push(Buf *b, V3 p, V3 n, V3 o, f32 phase, f32 kind, f32 across, f32 accent)
{
    if (b->n == b->cap) {
        b->cap = b->cap ? b->cap * 2 : 4096;
        b->v = realloc(b->v, (size_t)b->cap * sizeof *b->v);
    }
    b->v[b->n++] = (BgVert){ { p.x, p.y, p.z }, { n.x, n.y, n.z }, { o.x, o.y, o.z }, phase, kind, across, accent };
}
static void fan_basis(const BgParams *p, V3 *n, V3 *u, V3 *v)
{
    f32 t = p->fan_tilt * 0.0174533F, y = p->fan_yaw * 0.0174533F;
    *n = vv3(sinf(y) * cosf(t), sinf(t), cosf(y) * cosf(t));
    basis(*n, u, v);
}

#define RINGS 8
static void shard(Buf *b, const BgParams *p, V3 dir, bool needle)
{
    const s32 sides = needle ? 3 : p->spike_sides;
    f32 L = p->spike_len * (0.12F + 0.88F * powf(rnd(), p->spike_len_pow));
    f32 w = p->spike_width * (0.5F + rnd()) * (needle ? 0.18F : 1.0F) * (0.4F + 0.6F * L / p->spike_len);
    if (needle) L *= 1.35F;
    V3 bu, bv;
    basis(dir, &bu, &bv);
    f32 ba = rnd() * 6.2831853F, bend = p->spike_bend * gauss() * 0.5F;
    V3 bdir = add(mul(bu, cosf(ba)), mul(bv, sinf(ba)));
    f32 twist = p->spike_twist * gauss() * 0.5F, a0 = rnd() * 6.2831853F, phase = rnd() * 6.2831853F;
    f32 jag[8];
    for (s32 k = 0; k < sides; k++) jag[k] = 1.0F + p->spike_jag * (rnd() * 1.6F - 0.8F);
    V3 org = mul(dir, p->core_size * 0.55F);
    V3 ring[RINGS + 1][8];
    for (s32 r = 0; r <= RINGS; r++) {
        f32 t = (f32)r / RINGS;
        V3 c = add(org, add(mul(dir, L * t), mul(bdir, bend * L * t * t)));
        V3 T = norm(add(mul(dir, L), mul(bdir, 2.0F * bend * L * t)));
        V3 u, v;
        basis(T, &u, &v);
        f32 rad = w * powf(1.0F - t, 1.15F) * (r == 0 ? 1.0F : 1.0F);
        for (s32 k = 0; k < sides; k++) {
            f32 a = a0 + twist * t + (f32)k * 6.2831853F / (f32)sides;
            // spike_flat squashes the cross-section into a blade (needles stay round)
            ring[r][k] = add(c, mul(add(mul(u, cosf(a)), mul(v, sinf(a) * (needle ? 1.0F : 1.0F - p->spike_flat))), rad * jag[k]));
        }
    }
    f32 kind = needle ? 1.0F : 0.0F;
    for (s32 r = 0; r < RINGS; r++)
        for (s32 k = 0; k < sides; k++) {
            s32 k2 = (k + 1) % sides;
            V3 axis_pt = add(org, mul(dir, L * ((f32)r + 0.5F) / RINGS));   // for the outward test
            V3 a = ring[r][k], c = ring[r][k2], d = ring[r + 1][k2], e = ring[r + 1][k];
            V3 n = norm(cross(sub(c, a), sub(e, a)));
            if (dot(n, sub(a, axis_pt)) < 0) n = mul(n, -1);
            push(b, a, n, org, phase, kind, 0, 0), push(b, c, n, org, phase, kind, 0, 0), push(b, d, n, org, phase, kind, 0, 0);
            push(b, a, n, org, phase, kind, 0, 0), push(b, d, n, org, phase, kind, 0, 0), push(b, e, n, org, phase, kind, 0, 0);
        }
}

// The core: a cube-sphere displaced by noise and by smooth lobes pulled out along random directions.
static V3 core_point(const BgParams *p, V3 d, const V3 *lobes, const f32 *lobe_len, s32 nlobes)
{
    f32 r = 1.0F + 0.22F * (vnoise(mul(d, 2.3F)) - 0.5F) + 0.1F * (vnoise(mul(d, 5.1F)) - 0.5F);
    for (s32 i = 0; i < nlobes; i++) {
        f32 c = dot(d, lobes[i]);
        if (c > 0.0F) r += p->core_spikes * lobe_len[i] * powf(c, 28.0F);
    }
    return mul(d, r * p->core_size);
}

#define CORE_N 28
static void core(Buf *b, const BgParams *p)
{
    V3 lobes[24];
    f32 lobe_len[24];
    for (s32 i = 0; i < 24; i++) lobes[i] = rnd_dir(), lobe_len[i] = 0.3F + 1.2F * rnd() * rnd();
    static V3 P[CORE_N + 3][CORE_N + 3];
    static const V3 kFace[6][3] = {   // centre, u, v
        { { 1, 0, 0 }, { 0, 0, -1 }, { 0, 1, 0 } }, { { -1, 0, 0 }, { 0, 0, 1 }, { 0, 1, 0 } },
        { { 0, 1, 0 }, { 1, 0, 0 }, { 0, 0, -1 } }, { { 0, -1, 0 }, { 1, 0, 0 }, { 0, 0, 1 } },
        { { 0, 0, 1 }, { 1, 0, 0 }, { 0, 1, 0 } },  { { 0, 0, -1 }, { -1, 0, 0 }, { 0, 1, 0 } },
    };
    const V3 o = vv3(0, 0, 0);
    for (s32 f = 0; f < 6; f++) {
        for (s32 i = -1; i <= CORE_N + 1; i++)
            for (s32 j = -1; j <= CORE_N + 1; j++) {
                f32 a = (f32)i / CORE_N * 2 - 1, c = (f32)j / CORE_N * 2 - 1;
                V3 d = norm(add(kFace[f][0], add(mul(kFace[f][1], a), mul(kFace[f][2], c))));
                P[i + 1][j + 1] = core_point(p, d, lobes, lobe_len, 24);
            }
        for (s32 i = 0; i < CORE_N; i++)
            for (s32 j = 0; j < CORE_N; j++) {
                V3 q[4], n[4];
                s32 ii[4] = { i, i + 1, i + 1, i }, jj[4] = { j, j, j + 1, j + 1 };
                for (s32 k = 0; k < 4; k++) {
                    s32 x = ii[k] + 1, y = jj[k] + 1;
                    q[k] = P[x][y];
                    n[k] = norm(cross(sub(P[x + 1][y], P[x - 1][y]), sub(P[x][y + 1], P[x][y - 1])));
                    if (dot(n[k], q[k]) < 0) n[k] = mul(n[k], -1);
                }
                s32 idx[6] = { 0, 1, 2, 0, 2, 3 };
                for (s32 k = 0; k < 6; k++) push(b, q[idx[k]], n[idx[k]], o, 0, 2.0F, 0, 0);
            }
    }
}

s32 bg_geom_static(const BgParams *p, BgVert **out)
{
    Buf b = { 0 };
    s_rng = (u32)p->seed * 2654435761u + 12345u;
    if (!s_rng) s_rng = 1;
    V3 fn, fu, fv;
    fan_basis(p, &fn, &fu, &fv);
    for (s32 i = 0; i < p->spikes; i++) {
        V3 d;
        if (rnd() < p->fan) {
            f32 a = rnd() * 6.2831853F;
            d = norm(add(add(mul(fu, cosf(a)), mul(fv, sinf(a))), mul(fn, gauss() * p->fan_spread)));
        } else {
            d = rnd_dir();
        }
        shard(&b, p, d, rnd() < p->needles);
    }
    if (p->core_size > 0.01F) core(&b, p);
    *out = b.v;
    return b.n;
}

// ---- ribbons ----

#define RIB_SEG 120

s32 bg_geom_ribbon_cap(const BgParams *p) { return p->ribbons * p->strands * RIB_SEG * 6 + 6; }

s32 bg_geom_ribbons(const BgParams *p, f32 t, BgVert *out, s32 cap)
{
    Buf b = { out, 0, cap };
    s_rng = (u32)p->seed * 747796405u + 999u;
    if (!s_rng) s_rng = 1;
    V3 fn, fu, fv;
    fan_basis(p, &fn, &fu, &fv);
    for (s32 r = 0; r < p->ribbons; r++) {
        V3 n = norm(add(fn, mul(rnd_dir(), 0.9F))), u, v;
        basis(n, &u, &v);
        f32 R = p->rib_radius * (0.45F + rnd() * 1.1F), arc = p->rib_len * (0.6F + 0.8F * rnd());
        f32 w = p->rib_width * (0.4F + 1.2F * rnd()), curl = p->rib_curl * gauss() * 0.5F;
        f32 om = p->rib_speed * (0.5F + rnd()) * (rnd() < 0.5F ? -1.0F : 1.0F), a0 = rnd() * 6.2831853F + om * t;
        f32 bob = p->rib_height * gauss() * 0.5F, bobf = 1.0F + rnd() * 2.0F, ph = rnd() * 6.2831853F;
        f32 twist = p->rib_twist * gauss() * 0.5F, tw0 = rnd() * 6.2831853F;
        f32 accent = rnd() < p->rib_accent ? 1.0F : 0.0F;
        V3 off = mul(rnd_dir(), 0.3F * p->core_size);
        V3 C[RIB_SEG + 1], T[RIB_SEG + 1];
        bool swoop = rnd() < p->rib_swoop;
        // a swoop: a cubic from far out on one side, passing the focus at `miss`, out the other side
        f32 aout = a0 + 3.14159F * (0.55F + 0.5F * rnd()), miss = R * (0.15F + 0.5F * rnd());
        V3 P0 = add(mul(u, 2.2F * R * cosf(a0)), mul(v, 2.2F * R * sinf(a0)));
        V3 P3 = add(mul(u, 2.2F * R * cosf(aout)), mul(v, 2.2F * R * sinf(aout)));
        V3 side = norm(cross(n, sub(P3, P0)));
        V3 P1 = add(mul(P0, 0.25F), mul(side, miss + curl * R)), P2 = add(mul(P3, 0.25F), mul(side, miss - curl * R));
        for (s32 i = 0; i <= RIB_SEG; i++) {
            f32 s = (f32)i / RIB_SEG;
            f32 h = bob * R * sinf(s * 3.14159F * bobf + ph + t * om * 1.7F);
            V3 c;
            if (swoop) {
                f32 k = 1.0F - s;
                c = add(add(mul(P0, k * k * k), mul(P1, 3 * k * k * s)), add(mul(P2, 3 * k * s * s), mul(P3, s * s * s)));
            } else {
                f32 a = a0 + s * arc, rho = R * (1.0F + curl * (s - 0.5F));
                c = add(mul(u, rho * cosf(a)), mul(v, rho * sinf(a)));
            }
            C[i] = add(off, add(c, mul(n, h)));
        }
        for (s32 i = 0; i <= RIB_SEG; i++) T[i] = norm(sub(C[i < RIB_SEG ? i + 1 : i], C[i > 0 ? i - 1 : i]));
        const s32 ns = p->strands;
        const f32 gap = ns > 1 ? 0.18F : 0.0F;
        for (s32 k = 0; k < ns; k++) {
            f32 lo = -1.0F + 2.0F * (f32)k / (f32)ns, hi = -1.0F + 2.0F * (f32)(k + 1) / (f32)ns;
            f32 pad = (hi - lo) * gap * 0.5F;
            lo += pad, hi -= pad;
            for (s32 i = 0; i < RIB_SEG; i++) {
                V3 q[4], nn[4];
                f32 ac[4];
                for (s32 e = 0; e < 4; e++) {
                    s32 ii = i + (e == 1 || e == 2);
                    f32 s = (f32)ii / RIB_SEG, x = (e < 2) ? lo : hi;
                    f32 phi = tw0 + twist * s * 3.14159F + t * 0.2F;
                    V3 n0 = norm(sub(n, mul(T[ii], dot(n, T[ii])))), b0 = cross(T[ii], n0);
                    V3 W = add(mul(n0, cosf(phi)), mul(b0, sinf(phi)));
                    f32 width = w * powf(sinf(3.14159F * s), 0.6F);
                    q[e] = add(C[ii], mul(W, width * x));
                    nn[e] = norm(cross(T[ii], W));
                    ac[e] = (x - lo) / (hi - lo) * 2.0F - 1.0F;
                }
                s32 idx[6] = { 0, 1, 2, 0, 2, 3 };
                for (s32 m = 0; m < 6 && b.n < b.cap; m++) push(&b, q[idx[m]], nn[idx[m]], q[idx[m]], 0, 3.0F, ac[idx[m]], accent);
            }
        }
    }
    return b.n;
}
