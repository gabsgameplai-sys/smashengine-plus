// brawl_ptcl.c — Brawl's particle system, presentation side (see brawl_ptcl.h).
#include "brawl_ptcl.h"
#include "sm_envonce.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BP_FX 96
#define BP_EM 512
#define BP_PM 512
// The particle managers one emitter holds (nw4r::ef::Emitter keeps them in an unbounded list; find_pm reuses them as the game does, so this is
// only a bound on the pool)
#define BP_EM_PMS 32
#define BP_PT 8192
#define BP_QUEUE 128
#define BP_PI 3.14159265358979F

// --- small matrix library (3x4, translation in column 3: the GameCube's Mtx) -----------------------------------

typedef struct Mt { f32 m[3][4]; } Mt;
typedef struct V3 { f32 x, y, z; } V3;

static Mt mt_ident(void)
{
    Mt r;
    memset(&r, 0, sizeof r);
    r.m[0][0] = r.m[1][1] = r.m[2][2] = 1.0F;
    return r;
}

static Mt mt_mul(const Mt *a, const Mt *b)
{
    Mt r;
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 4; j++) {
            f32 s = a->m[i][0] * b->m[0][j] + a->m[i][1] * b->m[1][j] + a->m[i][2] * b->m[2][j];
            if (j == 3) s += a->m[i][3];
            r.m[i][j] = s;
        }
    }
    return r;
}

static Mt mt_inv(const Mt *a)
{
    f32 A = a->m[0][0], B = a->m[0][1], C = a->m[0][2], D = a->m[1][0], E = a->m[1][1], F = a->m[1][2], G = a->m[2][0],
        H = a->m[2][1], I = a->m[2][2];
    f32 c0 = E * I - F * H, c1 = -(D * I - F * G), c2 = D * H - E * G;
    f32 det = A * c0 + B * c1 + C * c2;
    Mt r = mt_ident();
    if (fabsf(det) < 1e-20F) return r;
    f32 id = 1.0F / det;
    f32 i3[3][3] = { { c0 * id, -(B * I - C * H) * id, (B * F - C * E) * id },
                     { c1 * id, (A * I - C * G) * id, -(A * F - C * D) * id },
                     { c2 * id, -(A * H - B * G) * id, (A * E - B * D) * id } };
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++) r.m[i][j] = i3[i][j];
        r.m[i][3] = -(i3[i][0] * a->m[0][3] + i3[i][1] * a->m[1][3] + i3[i][2] * a->m[2][3]);
    }
    return r;
}

static V3 mt_pt(const Mt *m, V3 v)
{
    return (V3){ m->m[0][0] * v.x + m->m[0][1] * v.y + m->m[0][2] * v.z + m->m[0][3],
                 m->m[1][0] * v.x + m->m[1][1] * v.y + m->m[1][2] * v.z + m->m[1][3],
                 m->m[2][0] * v.x + m->m[2][1] * v.y + m->m[2][2] * v.z + m->m[2][3] };
}

static V3 mt_dir(const Mt *m, V3 v)
{
    return (V3){ m->m[0][0] * v.x + m->m[0][1] * v.y + m->m[0][2] * v.z, m->m[1][0] * v.x + m->m[1][1] * v.y + m->m[1][2] * v.z,
                 m->m[2][0] * v.x + m->m[2][1] * v.y + m->m[2][2] * v.z };
}

// Rz * Ry * Rx (nw4r MTX34RotXYZRad)
static Mt mt_rotxyz(f32 x, f32 y, f32 z)
{
    f32 sx = sinf(x), cx = cosf(x), sy = sinf(y), cy = cosf(y), sz = sinf(z), cz = cosf(z);
    Mt r;
    r.m[0][0] = cy * cz, r.m[0][1] = sx * sy * cz - cx * sz, r.m[0][2] = cx * sy * cz + sx * sz, r.m[0][3] = 0;
    r.m[1][0] = cy * sz, r.m[1][1] = sx * sy * sz + cx * cz, r.m[1][2] = cx * sy * sz - sx * cz, r.m[1][3] = 0;
    r.m[2][0] = -sy, r.m[2][1] = cy * sx, r.m[2][2] = cx * cy, r.m[2][3] = 0;
    return r;
}

static void mt_scale_cols(Mt *m, V3 s)
{
    for (int i = 0; i < 3; i++) m->m[i][0] *= s.x, m->m[i][1] *= s.y, m->m[i][2] *= s.z;
}

// nw4r MTX34Trans: the matrix times a translation (the offset in the matrix's own frame)
static void mt_trans(Mt *m, V3 t)
{
    for (int i = 0; i < 3; i++) m->m[i][3] += m->m[i][0] * t.x + m->m[i][1] * t.y + m->m[i][2] * t.z;
}

static void mt_notrans(Mt *m) { m->m[0][3] = m->m[1][3] = m->m[2][3] = 0.0F; }

static V3 v3_(f32 x, f32 y, f32 z) { return (V3){ x, y, z }; }
static V3 v_add(V3 a, V3 b) { return v3_(a.x + b.x, a.y + b.y, a.z + b.z); }
static V3 v_sub(V3 a, V3 b) { return v3_(a.x - b.x, a.y - b.y, a.z - b.z); }
static V3 v_scale(V3 a, f32 s) { return v3_(a.x * s, a.y * s, a.z * s); }
static f32 v_dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static V3 v_cross(V3 a, V3 b) { return v3_(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x); }
static f32 v_len(V3 a) { return sqrtf(v_dot(a, a)); }
// normalise; false (and v unchanged) when it's too short
static bool v_norm(V3 *v)
{
    f32 l2 = v_dot(*v, *v);
    if (l2 < 1.1920929e-07F) return false;
    f32 il = 1.0F / sqrtf(l2);
    *v = v_scale(*v, il);
    return true;
}
static V3 mt_col(const Mt *m, int c) { return v3_(m->m[0][c], m->m[1][c], m->m[2][c]); }

// Euler angles of a rotation matrix (the inverse of mt_rotxyz); the scale is divided out.
static V3 mt_euler(const Mt *m)
{
    V3 c0 = mt_col(m, 0), c1 = mt_col(m, 1), c2 = mt_col(m, 2);
    v_norm(&c0), v_norm(&c1), v_norm(&c2);
    f32 sy = -c0.z;
    if (sy > 1.0F) sy = 1.0F;
    if (sy < -1.0F) sy = -1.0F;
    f32 y = asinf(sy), x, z;
    if (fabsf(sy) < 0.99999F) {
        x = atan2f(c1.z, c2.z);
        z = atan2f(c0.y, c0.x);
    } else {
        x = atan2f(-c2.y, c1.y);
        z = 0.0F;
    }
    return v3_(x, y, z);
}

// --- random -----------------------------------------------------------------------------------------------

typedef struct Rng { u32 s; } Rng;
// ref: nw4r::ef::EmitterForm::CalcLife and the emitter's other draws: the MSVC LCG (state * 0x343fd + 0x269ec3), the value being the state's
// high 16 bits (/65536 for a fraction). The emitter's state starts from the resource's 16-bit seed (+0x90), or from the next value of the effect
// system's global generator when that is 0 (Emitter::InitializeDatas), so two emitters of one effect never repeat each other's draws.
static u32 rng_u(Rng *r)
{
    r->s = r->s * 0x343fdu + 0x269ec3u;
    return r->s >> 16;
}
static f32 rng_f(Rng *r) { return (f32)rng_u(r) * (1.0F / 65536.0F); }

// --- instances --------------------------------------------------------------------------------------------

enum { EV_WAIT, EV_DONE };
enum { LS_FREE, LS_ACTIVE, LS_WAIT };   // active; retired but the particles live on

enum {
    CF_SYNC_LIFE = 1, CF_HIDE = 2, CF_MAX_LIFE = 4, CF_PTCL_SCALE = 0x20, CF_PTCL_ROT = 0x40, CF_EMIT_SCALE = 0x80,
    CF_EMIT_ROT = 0x100, CF_NO_CALC = 0x200,
};
enum { EF_8 = 1 << 8, EF_15 = 1 << 15, EF_16 = 1 << 16, EF_17 = 1 << 17, EF_18 = 1 << 18, EF_24 = 1 << 24, EF_SAME = 1 << 25, EF_26 = 1 << 26 };

typedef struct Inherit { s16 speed; u8 scale, alpha, color, weight, type, flag; } Inherit;

typedef struct Pt {
    bool used;
    s32 pm, next, prev;
    u32 serial;
    u8 col[2][2][4];
    f32 size[2], scale[2], rot[3];
    f32 tscale[3][2], trot[3], ttrans[3][2];
    s32 tex[3];
    const BrfFile *texf[3];
    u16 twrap;
    u8 trev, acref[2], rotoff[3];
    s8 flick;
    f32 vel[3], pos[3], ppos[3], mom;
    f32 prev_axis[3];
    f32 next_axis[3];   // the width axis the last draw found (drawn from prev_axis), taken as prev_axis by the particle's next step: a draw changes nothing
    bool has_next;
    u16 tick, life, seed, calc_remain;
    u8 eval;
} Pt;

typedef struct Pm {
    bool used;
    u8 life, flag, weight;
    s8 inh_t;
    s32 em, res;
    const BrfFile *file;
    s32 head, tail;
    u32 count;
    Mt mtx;
    bool dirty;
    u32 serial;
} Pm;

typedef struct Em {
    bool used;
    u8 life, eval;
    s32 fx, parent;
    const BrfFile *file;
    s32 res;
    const BrfEmitter *r;
    u32 tick;
    u16 wait_time, interval_wait, calc_remain;
    u32 com_flags, emit_flags;
    u16 emit_span;
    f32 ratio, rnd_ratio, interval_rnd, emit_count;
    u16 emit_interval, emit_div;
    bool first;
    V3 translate, scale, rotate;
    u8 inherit;   // 1 scale, 2 rotation
    s8 inh_t;
    f32 vel_radial, vel_y, vel_rand, vel_normal, vel_diff_normal, vel_spec, vel_diff_spec;
    V3 vel_dir;
    s8 vel_init_rnd, vel_mom_rnd;
    f32 params[6];
    Rng rng;
    u16 seed;
    Mt mtx;
    bool dirty;
    s32 ref;       // the particle whose inherit settings apply
    u32 ref_serial;
    Inherit inh;
    s32 pms[BP_EM_PMS];
    u8 npms;
} Em;

typedef struct Fx {
    bool used;
    u16 gen;
    Mt root;
    u32 serial;
    u32 seed;
    bool paused;   // not stepped (an attached effect while its owner is in hitlag)
    bool hidden;   // stepped but not drawn (an effect on an item that is not shown: Link's held bomb in the bow's statuses)
} Fx;

typedef struct Queue { bool emitter; Inherit st; s32 ptcl; u32 serial; const BrfFile *file; s32 res; u16 calc_remain; s32 em; } Queue;

struct BpSys {
    Fx fx[BP_FX];
    Em em[BP_EM];
    Pm pm[BP_PM];
    Pt pt[BP_PT];
    Queue q[BP_QUEUE];
    u32 nq, nfx, nem, nptcl;
    u32 serial;
    Mt cam;          // eye -> world
    Rng rng;
    bool remain;
};

BpSys *bp_create(void)
{
    BpSys *s = calloc(1, sizeof *s);
    s->cam = mt_ident();
    s->rng.s = 0x2545F491u;
    return s;
}

void bp_destroy(BpSys *s) { free(s); }

u32 bp_live(const BpSys *s) { return s->nfx; }
u32 bp_particles(const BpSys *s) { return s->nptcl; }

// --- accessors for the EmitterDesc / particle parameters --------------------------------------------------------

#define D32(e, o) brf_u32((e)->desc + (o))
#define DF(e, o) brf_f32((e)->desc + (o))

// --- animation curves -------------------------------------------------------------------------------------------

typedef struct CT { u32 frame, rep; f32 t; } CT;   // the curve's position: whole frame, loop count, fraction

// Where a curve is at `tick` of a `life`-tick span (nw4r::ef::AnimCurveExecute*'s time: loops, turns, fitting).
static CT curve_time(const BrfCurve *c, u32 tick, u32 life)
{
    CT r = { 0, 0, 0.0F };
    u32 L = c->frames;
    // The float and colour curves run over frames 0..L-1; the texture and child curves over 0..L (the time clamps at the length itself:
    // AnimCurveExecuteTexture / Child, lifted from the game)
    bool full = c->type == 4 || c->type == 5;
    bool inf = (c->proc & 0x20) != 0, turn = (c->proc & 0x40) != 0, fit = (c->proc & 0x80) != 0;
    u32 N = c->loops;
    if (L == 0 || (L == 1 && !full)) return r;
    u32 P = full && !(c->proc & 0x40) ? L : L - 1;
    f32 ft;   // the position in frames, as a float
    if (!inf && N <= 1) {
        if (!fit) ft = tick >= P ? (f32)P : (f32)tick;
        else {
            ft = life > 1 ? (f32)tick * (f32)P / (f32)(life - 1) : 0.0F;
            if (ft > (f32)P) ft = (f32)P;
        }
        r.frame = (u32)ft, r.t = ft - (f32)r.frame;
        return r;
    }
    if (fit && life > 1) ft = (f32)tick * ((inf ? 1.0F : (f32)N) * (f32)P / (f32)(life - 1));
    else ft = (f32)tick;
    u32 whole = (u32)ft;
    u32 cyc = whole / P;
    f32 within = ft - (f32)(cyc * P);
    if (!inf && cyc >= N) {
        r.rep = N - 1;
        r.frame = turn && (N & 1) == 0 ? 0 : P;
        return r;
    }
    r.rep = cyc;
    if (turn && (cyc & 1)) within = (f32)P - within;
    r.frame = (u32)within;
    r.t = within - (f32)r.frame;
    return r;
}

// the key index at or before frame f (binary search over the sorted frames), -1 before the first key
static s32 key_at(const BrfCurve *c, u32 f)
{
    s32 lo = 0, hi = (s32)c->nkeys - 1, ans = -1;
    while (lo <= hi) {
        s32 mid = (lo + hi) / 2;
        u32 kf = brf_u16(c->keys + (u32)mid * c->stride);
        if (kf <= f) ans = mid, lo = mid + 1;
        else hi = mid - 1;
    }
    return ans;
}

// A random 32-bit value for a key (stable per particle and curve: the library hashes them, not a state)
static u32 key_hash(u16 pseed, const BrfCurve *c, u32 rep, u16 kidx)
{
    // the sum's bytes are then folded from the low end, big-endian b0..b3: b2 ^= b3, b1 ^= b2, b0 ^= b1 (each with the new value).
    // ref: nw4r::ef AnimCurveExecuteF32 (0x80168660..0x801686dc), the same in AnimCurveExecuteU8 / Rotate (claim brawl.fx.curve-random)
    u32 h = (u32)pseed * 0x3f81f635u + (u32)c->seed * 0x30a74193u + rep * 0x7b929u + (u32)kidx * 0x371097e7u + 0x4bf53u;
    u32 b3 = h & 0xffu, b2 = ((h >> 8) & 0xffu) ^ b3, b1 = ((h >> 16) & 0xffu) ^ b2, b0 = (h >> 24) ^ b1;
    return b0 << 24 | b1 << 16 | b2 << 8 | b3;
}

static f32 interp(u8 mode, f32 a, f32 b, f32 t)
{
    switch (mode & 3) {
    case 0: return a + t * (b - a);
    case 1:
        if (mode == 1) return a + t * (t * ((3.0F - 2.0F * t) * (b - a)));
        {
            f32 f7 = (mode >> 2) & 1 ? 1.5F : 0.0F, f8 = (mode >> 3) & 1 ? 1.5F : 0.0F;
            return a + t * (b - a) * (f8 + (t * (t * (f8 + f7 - 2.0F)) + t * (3.0F + (-2.0F * f8 - f7))));
        }
    case 2: return a;
    default: return 0.0F;
    }
}

// The value of channel slot `ch` (the n-th enabled channel) of key k: its stored float, or the random one.
// `rbase`: for a random key the entry's channel values, the state advanced per channel (unless SYNC).
typedef struct KeyVals { f32 v[8]; } KeyVals;

static void key_floats(const BrfCurve *c, u32 k, u16 pseed, u32 rep, KeyVals *out)
{
    const u8 *key = c->keys + k * c->stride;
    u8 flag = key[2];
    u32 n = 0;
    if (!flag) {
        for (u32 b = 0; b < 8; b++)
            if (c->enable & (1u << b)) out->v[b] = brf_f32(key + 12 + 4 * n++);
        return;
    }
    u16 idx = brf_u16(key + 12);
    u32 h = key_hash(pseed, c, rep, idx), st;
    const u8 *ent = NULL;
    if (c->type == 6) {
        // a rotation's range / random entries are 28 bytes: {base, range} for x, y and z, then a byte that, when set, negates all three on a coin
        // flip (the random's bit 16); x, y and z are always read. ref: nw4r::ef AnimCurveExecuteRotate (0x80169130; claim brawl.fx.rotate-curve).
        // Read as {base, range} x channels (24 bytes) every entry after the first came out shifted: PK Flash's ring turned by ~1e6 radians
        if (flag & 2) {
            if (!c->nrnd) return;
            ent = c->rnd + ((h >> 16) % c->nrnd) * 28u;
            st = h * 0x343fdu + 0x269ec3u;
        } else {
            if (idx >= c->nrange) return;
            ent = c->range + (u32)idx * 28u;
            st = h;
        }
        bool neg = false;
        if (ent[0x18]) {
            neg = (st & 0x10000u) == 0;
            st = st * 0x343fdu + 0x269ec3u;
        }
        for (u32 b = 0; b < 3; b++) {
            f32 v = brf_f32(ent + 8 * b) + brf_f32(ent + 8 * b + 4) * (f32)(st >> 16);
            out->v[b] = neg ? -v : v;
            if (!(c->proc & 4)) st = st * 0x343fdu + 0x269ec3u;
        }
        return;
    }
    u32 esz = (u32)c->top * 8;
    if (flag & 2) {
        if (!c->nrnd) return;
        u32 sel = (h >> 16) % c->nrnd;
        ent = c->rnd + sel * esz;
        st = h * 0x343fdu + 0x269ec3u;
    } else {
        if (idx >= c->nrange) return;
        ent = c->range + (u32)idx * esz;
        st = h;
    }
    // the first channel takes the state as it is (a range key: the hash itself); no step before the loop
    for (u32 b = 0; b < 8; b++) {
        if (!(c->enable & (1u << b))) continue;
        out->v[b] = brf_f32(ent + 8 * n) + brf_f32(ent + 8 * n + 4) * (f32)(st >> 16);
        n++;
        if (!(c->proc & 4)) st = st * 0x343fdu + 0x269ec3u;
    }
}

// Evaluate a float curve (type 3 / 6) at (tick, life) into out[channel]; false when it has nothing to say.
static bool curve_f32(const BrfCurve *c, u32 tick, u32 life, u16 pseed, f32 *out)
{
    if (!c->nkeys) return false;
    CT t = curve_time(c, tick, life);
    s32 k = key_at(c, t.frame);
    if (k < 0) k = 0;
    KeyVals a, b;
    memset(&a, 0, sizeof a), memset(&b, 0, sizeof b);
    key_floats(c, (u32)k, pseed, t.rep, &a);
    u32 kf = brf_u16(c->keys + (u32)k * c->stride);
    s32 k2 = k + 1 < (s32)c->nkeys ? k + 1 : -1;
    f32 tt = 0.0F;
    if (k2 >= 0 && !(t.frame == kf && t.t == 0.0F)) {
        u32 kf2 = brf_u16(c->keys + (u32)k2 * c->stride);
        if (kf2 > kf) tt = ((f32)(t.frame - kf) + t.t) / (f32)(kf2 - kf);
        key_floats(c, (u32)k2, pseed, t.rep, &b);
    } else {
        k2 = -1;
    }
    const u8 *key = c->keys + (u32)k * c->stride;
    for (u32 ch = 0; ch < 8; ch++) {
        if (!(c->enable & (1u << ch))) continue;
        out[ch] = k2 < 0 ? a.v[ch] : interp(key[4 + ch], a.v[ch], b.v[ch], tt);
    }
    return true;
}

// 8-bit channels (colours, alpha, alpha-compare references)
static bool curve_u8(const BrfCurve *c, u32 tick, u32 life, u16 pseed, u8 *out)
{
    if (!c->nkeys) return false;
    CT t = curve_time(c, tick, life);
    s32 k = key_at(c, t.frame);
    if (k < 0) k = 0;
    s32 k2 = k + 1 < (s32)c->nkeys ? k + 1 : -1;
    f32 va[8], vb[8];
    memset(va, 0, sizeof va), memset(vb, 0, sizeof vb);
    for (int pass = 0; pass < 2; pass++) {
        s32 kk = pass ? k2 : k;
        if (kk < 0) continue;
        const u8 *key = c->keys + (u32)kk * c->stride;
        f32 *dst = pass ? vb : va;
        u32 n = 0;
        if (!key[2]) {
            for (u32 b = 0; b < 8; b++)
                if (c->enable & (1u << b)) dst[b] = key[12 + n++];
            continue;
        }
        u16 idx = brf_u16(key + 12);
        u32 h = key_hash(pseed, c, t.rep, idx), st;
        const u8 *ent;
        u32 esz = (u32)c->top * 2;
        if (key[2] & 2) {
            if (!c->nrnd) continue;
            ent = c->rnd + ((h >> 16) % c->nrnd) * esz;
            st = h * 0x343fdu + 0x269ec3u;
        } else {
            if (idx >= c->nrange) continue;
            ent = c->range + (u32)idx * esz;
            st = h;
        }
        for (u32 b = 0; b < 8; b++) {
            if (!(c->enable & (1u << b))) continue;
            // base + range x (s16)random / 0x8000 in integers, the range unsigned (lbz) and the quotient truncated toward zero
            s32 v = (s32)ent[2 * n] + ((s32)ent[2 * n + 1] * (s32)(s16)(st >> 16)) / 32768;
            dst[b] = (f32)(v < 0 ? 0 : v > 255 ? 255 : v);
            n++;
            if (!(c->proc & 4)) st = st * 0x343fdu + 0x269ec3u;
        }
    }
    u32 kf = brf_u16(c->keys + (u32)k * c->stride);
    f32 tt = 0.0F;
    if (k2 >= 0) {
        u32 kf2 = brf_u16(c->keys + (u32)k2 * c->stride);
        if (kf2 > kf && !(t.frame == kf && t.t == 0.0F)) tt = ((f32)(t.frame - kf) + t.t) / (f32)(kf2 - kf);
        else k2 = -1;
    }
    const u8 *key = c->keys + (u32)k * c->stride;
    for (u32 ch = 0; ch < 8; ch++) {
        if (!(c->enable & (1u << ch))) continue;
        f32 v = k2 < 0 ? va[ch] : interp(key[4 + ch], va[ch], vb[ch], tt);
        out[ch] = (u8)(v < 0 ? 0 : v > 255 ? 255 : v + 0.5F);
    }
    return true;
}

// --- matrices of the emitters and particle managers -------------------------------------------------------------------

static void em_set_dirty(BpSys *s, s32 ei);

static Mt restruct(const Mt *orig, bool iscale, bool irot, s8 itrans)
{
    if (iscale && irot && itrans == 100) return *orig;
    Mt r = mt_ident();
    if (!iscale && !irot && itrans == 0) return r;
    if (itrans) {
        f32 k = (f32)itrans / 100.0F;
        r.m[0][3] = orig->m[0][3] * k, r.m[1][3] = orig->m[1][3] * k, r.m[2][3] = orig->m[2][3] * k;
    }
    V3 sc = v3_(v_len(mt_col(orig, 0)), v_len(mt_col(orig, 1)), v_len(mt_col(orig, 2)));
    if (irot) {
        Mt rot = *orig;
        mt_notrans(&rot);
        for (int c = 0; c < 3; c++) {
            f32 l = c == 0 ? sc.x : c == 1 ? sc.y : sc.z;
            if (l > 1e-12F)
                for (int i = 0; i < 3; i++) rot.m[i][c] /= l;
        }
        Mt t = r;
        r = mt_mul(&t, &rot);
    }
    if (iscale) mt_scale_cols(&r, sc);
    return r;
}

static Mt em_global(BpSys *s, s32 ei)
{
    Em *e = &s->em[ei];
    if (e->dirty) {
        Mt m;
        if (e->parent < 0) m = s->fx[e->fx].root;
        else {
            Mt orig = em_global(s, e->parent);
            m = restruct(&orig, e->inherit & 1, e->inherit & 2, e->inh_t);
        }
        mt_trans(&m, e->translate);
        Mt rot = mt_rotxyz(e->rotate.x, e->rotate.y, e->rotate.z);
        m = mt_mul(&m, &rot);
        mt_scale_cols(&m, e->scale);
        e->mtx = m;
        e->dirty = false;
    }
    return e->mtx;
}

static Mt pm_global(BpSys *s, s32 pi)
{
    Pm *p = &s->pm[pi];
    if (p->dirty) {
        Mt orig = em_global(s, p->em);
        p->mtx = restruct(&orig, p->flag & 1, p->flag & 2, p->inh_t);
        p->dirty = false;
    }
    return p->mtx;
}

static void pm_dirty_all(BpSys *s, s32 ei)
{
    Em *e = &s->em[ei];
    for (u32 i = 0; i < e->npms; i++) s->pm[e->pms[i]].dirty = true;
}

static void em_set_dirty(BpSys *s, s32 ei)
{
    s->em[ei].dirty = true;
    pm_dirty_all(s, ei);
    for (s32 i = 0; i < BP_EM; i++) {
        Em *o = &s->em[i];
        if (!o->used || o->dirty || o->fx != s->em[ei].fx) continue;
        for (s32 p = o->parent; p >= 0; p = s->em[p].parent)
            if (p == ei) {
                o->dirty = true;
                pm_dirty_all(s, i);
                break;
            }
    }
}

// --- pools ------------------------------------------------------------------------------------------------------

static s32 alloc_em(BpSys *s)
{
    for (s32 i = 0; i < BP_EM; i++)
        if (!s->em[i].used) {
            memset(&s->em[i], 0, sizeof s->em[i]);
            s->em[i].used = true;
            s->nem++;
            return i;
        }
    return -1;
}

static s32 alloc_pm(BpSys *s)
{
    for (s32 i = 0; i < BP_PM; i++)
        if (!s->pm[i].used) {
            memset(&s->pm[i], 0, sizeof s->pm[i]);
            s->pm[i].used = true;
            s->pm[i].head = s->pm[i].tail = -1;
            s->pm[i].serial = ++s->serial;
            return i;
        }
    return -1;
}

static s32 alloc_pt(BpSys *s)
{
    for (s32 i = 0; i < BP_PT; i++)
        if (!s->pt[i].used) {
            memset(&s->pt[i], 0, sizeof s->pt[i]);
            s->pt[i].used = true;
            s->pt[i].serial = ++s->serial;
            s->nptcl++;
            return i;
        }
    return -1;
}

static void pt_free(BpSys *s, s32 pi)
{
    Pt *p = &s->pt[pi];
    Pm *m = &s->pm[p->pm];
    if (p->prev >= 0) s->pt[p->prev].next = p->next;
    else m->head = p->next;
    if (p->next >= 0) s->pt[p->next].prev = p->prev;
    else m->tail = p->prev;
    m->count--;
    p->used = false;
    s->nptcl--;
}

static void pm_free(BpSys *s, s32 mi)
{
    Pm *m = &s->pm[mi];
    while (m->head >= 0) pt_free(s, m->head);
    Em *e = &s->em[m->em];
    for (u32 i = 0; i < e->npms; i++)
        if (e->pms[i] == mi) {
            e->pms[i] = e->pms[--e->npms];
            break;
        }
    m->used = false;
}

// --- emitters ---------------------------------------------------------------------------------------------------

static void em_init_datas(BpSys *s, Em *e, const BrfFile *f, s32 res, u32 seed_mix)
{
    const BrfEmitter *r = &f->em[res];
    e->file = f, e->res = res, e->r = r;
    e->life = LS_ACTIVE, e->eval = EV_WAIT, e->tick = 0;
    e->com_flags = D32(r, 0), e->emit_flags = D32(r, 4);
    e->emit_span = brf_u16(r->desc + 8);
    e->calc_remain = brf_u16(r->desc + 0x16);
    e->wait_time = brf_u16(r->desc + 0x14);
    e->interval_wait = 0;
    e->ratio = DF(r, 0x10);
    e->rnd_ratio = (f32)(s8)r->desc[0xf] / 100.0F;
    e->emit_interval = brf_u16(r->desc + 0x18);
    e->interval_rnd = (f32)(s8)r->desc[0xe] / 100.0F;
    e->emit_div = brf_u16(r->desc + 0x34);
    e->emit_count = 0.0F;
    e->first = true;
    e->translate = v3_(DF(r, 0x78), DF(r, 0x7c), DF(r, 0x80));
    e->scale = v3_(DF(r, 0x60), DF(r, 0x64), DF(r, 0x68));
    e->rotate = v3_(DF(r, 0x6c), DF(r, 0x70), DF(r, 0x74));
    e->inherit = 3, e->inh_t = 100;
    e->vel_init_rnd = (s8)r->desc[0x36], e->vel_mom_rnd = (s8)r->desc[0x37];
    e->vel_radial = DF(r, 0x38), e->vel_y = DF(r, 0x3c), e->vel_rand = DF(r, 0x40), e->vel_normal = DF(r, 0x44);
    e->vel_diff_normal = DF(r, 0x48), e->vel_spec = DF(r, 0x4c), e->vel_diff_spec = DF(r, 0x50);
    e->vel_dir = v3_(DF(r, 0x54), DF(r, 0x58), DF(r, 0x5c));
    for (int i = 0; i < 6; i++) e->params[i] = DF(r, 0x1c + 4 * i);
    if (SM_ENV_ONCE("SM_PTCL_EMLOG"))   // dev: an emitter's shape, emission and velocity settings as it starts
        fprintf(stderr, "ptclem: %s flags %08x/%08x span %u ratio %.2f interval %u div %u params %.2f %.2f %.2f %.2f %.2f %.2f vel radial %.3f y %.3f rand %.3f normal %.3f "
                "diffn %.3f spec %.3f diffs %.3f dir %.2f %.2f %.2f rnd %d/%d scale %.2f %.2f %.2f rot %.2f %.2f %.2f trans %.2f %.2f %.2f seed %04x\n", r->name, (unsigned)e->com_flags,
                (unsigned)e->emit_flags, e->emit_span, (double)e->ratio, e->emit_interval, e->emit_div, (double)e->params[0], (double)e->params[1], (double)e->params[2],
                (double)e->params[3], (double)e->params[4], (double)e->params[5], (double)e->vel_radial, (double)e->vel_y, (double)e->vel_rand, (double)e->vel_normal,
                (double)e->vel_diff_normal, (double)e->vel_spec, (double)e->vel_diff_spec, (double)e->vel_dir.x, (double)e->vel_dir.y, (double)e->vel_dir.z, (int)e->vel_init_rnd,
                (int)e->vel_mom_rnd, (double)e->scale.x, (double)e->scale.y, (double)e->scale.z, (double)e->rotate.x, (double)e->rotate.y, (double)e->rotate.z,
                (double)e->translate.x, (double)e->translate.y, (double)e->translate.z, brf_u16(r->desc + 0x88));
    for (int i = 0; SM_ENV_ONCE("SM_PTCL_EMLOG") && i < r->nptcl; i++) {   // (and its particles' curves: type, kind, keys, the field info's first words)
        const BrfCurve *c = &r->ptcl[i];
        fprintf(stderr, "ptclem:   curve %d%s type %u kind %u proc %x enable %x keys %u frames %u info %u:", i, i < r->nptcl_init ? " (init)" : "", c->type, c->kind, c->proc, c->enable, c->nkeys, c->frames, c->info_size);
        for (u32 k = 0; c->info && k + 4 <= c->info_size && k < 0x18; k += 4) fprintf(stderr, " %08x", brf_u32(c->info + k));
        for (u32 k = 0; c->type == 3 && k < c->nkeys && k < 16; k++) {   // (the float keys: frame, random flag, the first value)
            const u8 *ky = c->keys + k * c->stride;
            fprintf(stderr, " | key f%u fl %u m %u v %.4f", brf_u16(ky), ky[2], ky[4], (double)brf_f32(ky + 12));
        }
        for (u32 k = 0; c->type == 3 && k < c->nrange && k < 2; k++)   // (range entries: {base, range x 65536} per channel)
            fprintf(stderr, " | range%u %.4f %.4f", k, (double)brf_f32(c->range + k * c->top * 8u), (double)(brf_f32(c->range + k * c->top * 8u + 4) * 65536.0F));
        for (u32 k = 0; c->type == 3 && k < c->nrnd && k < 2; k++)
            fprintf(stderr, " | rnd%u %.4f %.4f", k, (double)brf_f32(c->rnd + k * c->top * 8u), (double)(brf_f32(c->rnd + k * c->top * 8u + 4) * 65536.0F));
        for (u32 k = 0; c->type == 0 && k < c->nkeys && k < 6; k++) {   // (8-bit keys: frame, random flag, interpolation, the first channels)
            const u8 *ky = c->keys + k * c->stride;
            fprintf(stderr, " | key f%u fl %u m %u v %u,%u,%u", brf_u16(ky), ky[2], ky[4], ky[12], ky[13], ky[14]);
        }
        for (u32 k = 0; c->type == 4 && k < c->nkeys && k < 8; k++) {   // (texture keys: frame, random flag, the u16 at +12, and the curve's names)
            const u8 *ky = c->keys + k * c->stride;
            fprintf(stderr, " | key f%u fl %u v %u", brf_u16(ky), ky[2], brf_u16(ky + 12));
        }
        for (u32 k = 0; c->type == 4 && k < c->nnames; k++) fprintf(stderr, " | name %s", c->names[k]);
        for (u32 k = 0; c->type == 5 && k < c->nkeys && k < 24; k++) {   // (children: frame, name, emitter or particle, inherit bytes)
            const u8 *ky = c->keys + k * c->stride;
            u16 ni = brf_u16(ky + 20);
            fprintf(stderr, " | f%u %s%s", brf_u16(ky), ni < c->nnames && c->name[ni] >= 0 ? f->em[c->name[ni]].name : "?", ky[18] ? " em" : "");
        }
        fputc('\n', stderr);
    }
    // ref: nw4r::ef::Emitter::InitializeDatas: seed = the resource's low 16 bits at +0x90 (desc +0x88), 0 = the next draw of the global generator
    u32 seed = brf_u16(r->desc + 0x88);
    if (!seed) seed = rng_u(&s->rng);
    (void)seed_mix;
    e->seed = (u16)seed;
    e->rng.s = seed;
    e->dirty = true;
    e->ref = -1;
    e->parent = -1;
}

static s32 pm_new(BpSys *s, s32 ei, const BrfFile *f, s32 res, u8 flag, s8 inh_t, u8 weight)
{
    Em *e = &s->em[ei];
    if (e->npms >= BP_EM_PMS) return -1;
    s32 pi = alloc_pm(s);
    if (pi < 0) return -1;
    Pm *p = &s->pm[pi];
    p->em = ei, p->file = f, p->res = res, p->life = LS_ACTIVE, p->flag = flag, p->inh_t = inh_t, p->weight = weight;
    p->dirty = true;
    e->pms[e->npms++] = pi;
    return pi;
}

// An effect's emitter with its own particle manager (nw4r::ef::Emitter::Initialize).
static s32 em_create(BpSys *s, s32 fx, const BrfFile *f, s32 res, u8 weight, u16 calc_remain)
{
    s32 ei = alloc_em(s);
    if (ei < 0) return -1;
    Em *e = &s->em[ei];
    e->fx = fx;
    em_init_datas(s, e, f, res, s->fx[fx].seed + (u32)ei * 977u + (u32)s->serial * 31u);
    u32 cf = e->com_flags;
    u8 flag = (u8)((cf & CF_PTCL_SCALE ? 1 : 0) | (cf & CF_PTCL_ROT ? 2 : 0));
    if (pm_new(s, ei, f, res, flag, (s8)f->em[res].desc[0x1a], weight) < 0) {
        e->used = false;
        s->nem--;
        return -1;
    }
    e->calc_remain += calc_remain;
    return ei;
}

static void em_retire_pms(BpSys *s, s32 ei, bool kill_particles)
{
    Em *e = &s->em[ei];
    for (u32 i = 0; i < e->npms; i++) {
        Pm *p = &s->pm[e->pms[i]];
        if (p->life == LS_ACTIVE) p->life = LS_WAIT;
        if (kill_particles)
            while (p->head >= 0) pt_free(s, p->head);
    }
}

static void em_retire(BpSys *s, s32 ei, bool now)
{
    Em *e = &s->em[ei];
    if (e->life != LS_ACTIVE) return;
    e->life = LS_WAIT;
    bool sync = (e->com_flags & CF_SYNC_LIFE) != 0 || now;
    em_retire_pms(s, ei, sync);
    if (sync) {   // the emitters it spawned go with it
        for (s32 i = 0; i < BP_EM; i++) {
            Em *o = &s->em[i];
            if (!o->used || o->fx != e->fx || i == ei || o->life != LS_ACTIVE) continue;
            for (s32 p = o->parent; p >= 0; p = s->em[p].parent)
                if (p == ei) {
                    o->life = LS_WAIT;
                    em_retire_pms(s, i, true);
                    break;
                }
        }
    }
}

// --- particles ------------------------------------------------------------------------------------------------------

static u8 rad_u8(f32 rad)
{
    f32 v = ceilf(rad / BP_PI * 128.0F - 0.5F);
    return (u8)((int)v % 256);
}

static f32 u8_rad(u8 v) { return (f32)v * (BP_PI / 128.0F); }

static void pt_params(BpSys *s, Pt *p, const BrfEmitter *r, Em *e)
{
    const u8 *d = r->pdesc;
    for (int i = 0; i < 2; i++)
        for (int j = 0; j < 2; j++) memcpy(p->col[i][j], d + 4 * (i * 2 + j), 4);
    p->size[0] = brf_f32(d + 0x10), p->size[1] = brf_f32(d + 0x14);
    p->scale[0] = brf_f32(d + 0x18), p->scale[1] = brf_f32(d + 0x1c);
    for (int i = 0; i < 3; i++) p->rot[i] = brf_f32(d + 0x20 + 4 * i);
    for (int i = 0; i < 3; i++) {
        p->tscale[i][0] = brf_f32(d + 0x2c + 8 * i), p->tscale[i][1] = brf_f32(d + 0x30 + 8 * i);
        p->trot[i] = brf_f32(d + 0x44 + 4 * i);
        p->ttrans[i][0] = brf_f32(d + 0x50 + 8 * i), p->ttrans[i][1] = brf_f32(d + 0x54 + 8 * i);
        p->tex[i] = r->tex[i];
        p->texf[i] = r->texf[i];
    }
    p->twrap = brf_u16(d + 0x74);
    p->trev = d[0x76];
    p->acref[0] = d[0x77], p->acref[1] = d[0x78];
    for (int i = 0; i < 3; i++) {
        f32 rad = brf_f32(d + 0x7c + 4 * i);
        u8 rr = d[0x79 + i];
        if (rr > 0) rad += (f32)rr * (rad * (2.0F * rng_f(&e->rng) - 1.0F)) / 100.0F;
        p->rotoff[i] = rad_u8(rad);
    }
}

static f32 pt_size_x(const Pt *p) { return p->size[0] * p->scale[0]; }
static f32 pt_size_y(const Pt *p, u16 dflags)
{
    switch (dflags & 0x6000) {
    case 0x4000: return p->size[1] * p->scale[0];
    case 0x2000: return p->size[0] * p->scale[1];
    case 0x6000: return p->size[0] * p->scale[0];
    default: return p->size[1] * p->scale[1];
    }
}

// Create a particle in manager pi (nw4r::ef::ParticleManager::CreateParticle / Particle::Initialize)
static s32 pt_create(BpSys *s, s32 pi, u16 life, V3 pos, V3 vel, const Mt *space, f32 mom, const Inherit *st, s32 ref, u32 ref_serial,
                     u16 calc_remain)
{
    Pm *m = &s->pm[pi];
    Em *e = &s->em[m->em];
    s32 ti = alloc_pt(s);
    if (ti < 0) return -1;
    Pt *p = &s->pt[ti];
    const BrfEmitter *r = &m->file->em[m->res];
    pt_params(s, p, r, e);
    if (life == 0) life = 1;
    p->pm = pi, p->life = life, p->tick = 0, p->eval = EV_WAIT, p->calc_remain = calc_remain;
    p->mom = mom;
    p->seed = (u16)rng_u(&e->rng);
    p->flick = (s8)((int)(rng_u(&e->rng) % 254) - 127);
    if (space) {
        pos = mt_pt(space, pos);
        vel = mt_dir(space, vel);
    }
    p->pos[0] = pos.x, p->pos[1] = pos.y, p->pos[2] = pos.z;
    p->ppos[0] = pos.x, p->ppos[1] = pos.y, p->ppos[2] = pos.z;
    p->vel[0] = vel.x, p->vel[1] = vel.y, p->vel[2] = vel.z;
    p->prev_axis[0] = 2.0F, p->prev_axis[1] = p->prev_axis[2] = 0.0F, p->has_next = false;
    // inherit settings from the particle that made this one
    if (st && ref >= 0 && s->pt[ref].used && s->pt[ref].serial == ref_serial) {
        const Pt *rp = &s->pt[ref];
        if (st->speed) {
            Mt rg = pm_global(s, rp->pm);
            mt_notrans(&rg);
            V3 gs = mt_dir(&rg, v3_(rp->vel[0], rp->vel[1], rp->vel[2]));
            Mt mg = pm_global(s, pi);
            mt_notrans(&mg);
            Mt inv = mt_inv(&mg);
            gs = mt_dir(&inv, gs);
            f32 k = (f32)st->speed * 0.01F;
            p->vel[0] += gs.x * k, p->vel[1] += gs.y * k, p->vel[2] += gs.z * k;
        }
        if (st->scale) {
            p->size[0] = (f32)st->scale * pt_size_x(rp) * 0.01F;
            u16 df = brf_u16(brf_draw(s->pm[rp->pm].file->em + s->pm[rp->pm].res) + 0);
            p->size[1] = (f32)st->scale * pt_size_y(rp, df) * 0.01F;
        }
        if (st->alpha)
            for (int i = 0; i < 2; i++)
                for (int j = 0; j < 2; j++) p->col[i][j][3] = (u8)((int)st->alpha * rp->col[i][j][3] / 100);
        if (st->color)
            for (int i = 0; i < 2; i++)
                for (int j = 0; j < 2; j++)
                    for (int c = 0; c < 3; c++) p->col[i][j][c] = (u8)((int)st->color * rp->col[i][j][c] / 100);
        if (st->flag & 2)
            for (int i = 0; i < 3; i++) p->rotoff[i] = rad_u8(rp->rot[i] + u8_rad(rp->rotoff[i]));
    }
    // append to the manager (creation order)
    p->prev = m->tail, p->next = -1;
    if (m->tail >= 0) s->pt[m->tail].next = ti;
    else m->head = ti;
    m->tail = ti;
    m->count++;
    return ti;
}

// --- emitter shapes ---------------------------------------------------------------------------------------------------

static void calc_velocity(Em *e, V3 *vel, V3 normal, V3 from_origin, V3 from_y)
{
    *vel = e->vel_radial != 0.0F ? v_scale(from_origin, e->vel_radial) : v3_(0, 0, 0);
    if (e->vel_y != 0.0F) *vel = v_add(*vel, v_scale(from_y, e->vel_y));
    if (e->vel_rand != 0.0F) {
        f32 rx = rng_f(&e->rng) * BP_PI * 2, ry = rng_f(&e->rng) * BP_PI * 2, rz = rng_f(&e->rng) * BP_PI * 2;
        f32 sr = sinf(rx), cr = cosf(rx), sp = sinf(ry), cp = cosf(ry), sh = sinf(rz), ch = cosf(rz);
        vel->x += (cr * sp * ch + sr * sh) * e->vel_rand;
        vel->y += (cr * sp * sh - sr * ch) * e->vel_rand;
        vel->z += e->vel_rand * cr * cp;
    }
    if (e->vel_normal != 0.0F) *vel = v_add(*vel, v_scale(normal, e->vel_normal));
    if (e->vel_spec != 0.0F) {
        if (e->vel_diff_spec == 0.0F) {
            Mt m = mt_rotxyz(e->vel_dir.x, e->vel_dir.y, e->vel_dir.z);
            V3 v = mt_dir(&m, v3_(0, 1, 0));
            *vel = v_add(*vel, v_scale(v, e->vel_spec));
        } else {
            Mt m = mt_rotxyz(rng_f(&e->rng) * e->vel_diff_spec, rng_f(&e->rng) * BP_PI * 2, 0.0F);
            Mt base = mt_rotxyz(e->vel_dir.x, e->vel_dir.y, e->vel_dir.z);
            m = mt_mul(&base, &m);
            vel->x += m.m[0][1] * e->vel_spec, vel->y += m.m[1][1] * e->vel_spec, vel->z += m.m[2][1] * e->vel_spec;
        }
    }
    if (e->vel_init_rnd != 0) {
        f32 k = 1.0F - (f32)e->vel_init_rnd * 0.01F * (rng_f(&e->rng) * 2.0F - 1.0F);
        *vel = v_scale(*vel, k);
    }
}

static u16 calc_life(u16 life, f32 life_rnd, Em *e)
{
    u16 nl = life;
    if (life_rnd != 0.0F) {
        f32 rnd = (f32)life * rng_f(&e->rng) * life_rnd;
        if ((f32)nl - rnd < 1.0F) nl = 1;
        else if ((f32)nl - rnd > 65535.0F) nl = 65535;
        else nl = (u16)(nl - (u16)rnd);
    }
    return nl;
}

typedef struct Em2 { s32 pi; const Mt *space; u16 life; f32 life_rnd; u32 flags; const f32 *pr; } Em2;

static void emit_one(BpSys *s, Em *e, const Em2 *c, V3 pos, V3 normal, V3 from_origin, V3 from_y)
{
    V3 vel;
    calc_velocity(e, &vel, normal, from_origin, from_y);
    f32 mom = 1.0F + (f32)e->vel_mom_rnd * 0.01F * rng_f(&e->rng);
    pt_create(s, c->pi, calc_life(c->life, c->life_rnd, e), pos, vel, c->space, mom, &e->inh, e->ref, e->ref_serial, e->calc_remain);
}

static void form_point(BpSys *s, Em *e, const Em2 *c, int count)
{
    for (int i = 0; i < count; i++) {
        V3 normal;
        f32 rx = rng_f(&e->rng) * 2.0F - 1.0F;
        normal.x = rx >= 0.0F ? (0.66F + 0.34F * rx) * rx : (0.66F - 0.34F * rx) * rx;
        f32 rad = sqrtf(1.0F - normal.x * normal.x);
        rx = rng_f(&e->rng) * BP_PI * 2;
        normal.y = cosf(rx) * rad, normal.z = sinf(rx) * rad;
        V3 fy = v3_(normal.x, 0.0F, normal.z);
        v_norm(&fy);
        emit_one(s, e, c, v3_(0, 0, 0), normal, normal, fy);
    }
}

static void form_disc(BpSys *s, Em *e, const Em2 *c, int count)
{
    const f32 *p = c->pr;
    f32 sx = fabsf(p[0]) > 1.1920929e-07F ? p[0] : 1.1920929e-07F, sz;
    if (c->flags & EF_SAME) sz = sx;
    else sz = fabsf(p[4]) > 1.1920929e-07F ? p[4] : 1.1920929e-07F;
    f32 aoff = (c->flags & EF_18) ? p[2] : rng_f(&e->rng) * BP_PI * 2;
    f32 angle = 0.0F, dangle = 0.0F;
    if (c->flags & EF_17) {
        f32 f = fmodf(p[3] - p[2], BP_PI * 2);
        f32 div = (f32)e->emit_div;
        if (f < 1.917476e-4F || f > 2 * 3.1414969F) dangle = div > 0 ? (p[3] - p[2]) / div : 0.0F;
        else dangle = div > 1 ? (p[3] - p[2]) / (div - 1.0F) : 0.0F;
    }
    for (int i = 0; i < count; i++) {
        f32 dist = rng_f(&e->rng), inner = p[1] / 100.0F;
        if (c->flags & EF_24) dist = sqrtf(dist + inner * inner * (1.0F - dist));
        else dist = dist + inner * (1.0F - dist);
        if (!(c->flags & EF_17)) angle = (p[3] - p[2]) * rng_f(&e->rng);
        f32 sa = sinf(aoff + angle), ca = cosf(aoff + angle);
        V3 fy = v3_(sa, 0.0F, -ca);
        V3 pos = v3_(fy.x * dist * sx, 0.0F, fy.z * dist * sz);
        V3 normal = v3_(0, 1, 0);
        if (e->vel_diff_normal != 0.0F) {
            f32 cone = dist * e->vel_diff_normal;
            normal = v3_(sinf(cone) * sa, cosf(cone), sinf(cone) * -ca);
        }
        emit_one(s, e, c, pos, normal, fy, fy);
        if (c->flags & EF_17) angle += dangle;
    }
}

static void form_line(BpSys *s, Em *e, const Em2 *c, int count)
{
    const f32 *p = c->pr;
    for (int i = 0; i < count; i++) {
        f32 fpos;
        if (!(c->flags & EF_17)) fpos = rng_f(&e->rng);
        else fpos = count > 1 ? (f32)i / (f32)(count - 1) : 0.0F;
        if (c->flags & EF_26) fpos -= 0.5F;
        fpos *= p[0];
        f32 sx = sinf(p[1]), cx = cosf(p[1]), sy = sinf(p[2]), cy = cosf(p[2]), sz = sinf(p[3]), cz = cosf(p[3]);
        V3 pos = v3_((cx * cz * sy + sx * sz) * fpos, (-cz * sx + cx * sy * sz) * fpos, (cx * cy) * fpos);
        emit_one(s, e, c, pos, v3_(0, 1, 0), pos, v3_(pos.x, 0, pos.z));
    }
}

static void form_sphere(BpSys *s, Em *e, const Em2 *c, int count)
{
    const f32 *p = c->pr;
    f32 inner = p[1] / 100.0F;
    f32 sx = fabsf(p[0]) > 1.1920929e-07F ? p[0] : 1.1920929e-07F, sy, sz;
    if (c->flags & EF_SAME) sy = sz = sx;
    else {
        sy = fabsf(p[4]) > 1.1920929e-07F ? p[4] : 1.1920929e-07F;
        sz = fabsf(p[5]) > 1.1920929e-07F ? p[5] : 1.1920929e-07F;
    }
    f32 start = p[2];
    if (!(c->flags & EF_18)) start += rng_f(&e->rng) * BP_PI * 2;
    for (int i = 0; i < count; i++) {
        f32 dist = rng_f(&e->rng);
        if (c->flags & EF_24) {
            dist = 1.0F - dist * dist * dist;
            dist = dist + inner * (1.0F - dist);
        } else dist += inner * (1.0F - dist);
        f32 angle = (p[3] - p[2]) * rng_f(&e->rng) + start;
        f32 x = rng_f(&e->rng) * BP_PI + BP_PI / 2;
        V3 pos = v3_(sx * dist * -cosf(x) * sinf(angle), sy * dist * -sinf(x), sz * dist * cosf(x) * cosf(angle));
        V3 normal = pos;
        if (!v_norm(&normal)) normal = v3_(0, 0, 0);
        V3 fy = pos;
        fy.y = 0.0F;
        v_norm(&fy);
        emit_one(s, e, c, pos, normal, normal, fy);
    }
}

static void form_cylinder(BpSys *s, Em *e, const Em2 *c, int count)
{
    const f32 *p = c->pr;
    f32 sx = fabsf(p[0]) > 1.1920929e-07F ? p[0] : 1.1920929e-07F;
    f32 sy = fabsf(p[4]) > 1.1920929e-07F ? p[4] : 1.1920929e-07F, sz;
    if (c->flags & EF_SAME) sz = sx;
    else sz = fabsf(p[5]) > 1.1920929e-07F ? p[5] : 1.1920929e-07F;
    f32 aoff = (c->flags & EF_18) ? p[2] : rng_f(&e->rng) * BP_PI * 2;
    for (int i = 0; i < count; i++) {
        f32 dist = rng_f(&e->rng), inner = p[1] / 100.0F;
        if (c->flags & EF_24) dist = sqrtf(dist + inner * inner * (1.0F - dist));
        else dist += inner * (1.0F - dist);
        f32 angle = (p[3] - p[2]) * rng_f(&e->rng);
        f32 sa = sinf(aoff + angle), ca = cosf(aoff + angle);
        V3 fy = v3_(sa, 0.0F, -ca);
        V3 pos = v3_(fy.x * dist * sx, (rng_f(&e->rng) * 2.0F - 1.0F) * sy, fy.z * dist * sz);
        V3 normal = v3_(pos.x, 0.0F, pos.z);
        v_norm(&normal);
        V3 fo = pos;
        v_norm(&fo);
        emit_one(s, e, c, pos, normal, fo, fy);
    }
}

static void form_cube(BpSys *s, Em *e, const Em2 *c, int count)
{
    const f32 *p = c->pr;
    f32 ox = fmaxf(p[0], 1e-5F), oy = fmaxf(p[1], 1e-5F), oz = fmaxf(p[2], 1e-5F);
    f32 inner = p[3] == 0.0F ? 1e-5F : p[3] * 0.01F, irev = 1.0F - inner;
    for (int i = 0; i < count; i++) {
        f32 x, y, z;
        if (inner <= 1e-5F) {
            x = rng_f(&e->rng) * 2 - 1, y = rng_f(&e->rng) * 2 - 1, z = rng_f(&e->rng) * 2 - 1;
        } else if (inner >= 1.0F) {
            switch (rng_u(&e->rng) % 6) {
            case 0: x = rng_f(&e->rng) * 2 - 1, y = rng_f(&e->rng) * 2 - 1, z = 1; break;
            case 1: x = rng_f(&e->rng) * 2 - 1, y = rng_f(&e->rng) * 2 - 1, z = -1; break;
            case 2: x = rng_f(&e->rng) * 2 - 1, y = 1, z = rng_f(&e->rng) * 2 - 1; break;
            case 3: x = rng_f(&e->rng) * 2 - 1, y = -1, z = rng_f(&e->rng) * 2 - 1; break;
            case 4: x = 1, y = rng_f(&e->rng) * 2 - 1, z = rng_f(&e->rng) * 2 - 1; break;
            default: x = -1, y = rng_f(&e->rng) * 2 - 1, z = rng_f(&e->rng) * 2 - 1; break;
            }
        } else {
            f32 tb = ox * oy * irev * oz, fb = ox * oy * inner * oz * irev, lr = ox * irev * oy * inner * oz * inner;
            f32 f = rng_f(&e->rng) * (tb + fb + lr);
            if (f < tb) {
                x = rng_f(&e->rng) * 2 - 1;
                y = (rng_f(&e->rng) * 2 - 1) * irev;
                y = y >= 0 ? 1 - y : -1 - y;
                z = rng_f(&e->rng) * 2 - 1;
            } else if (f < tb + fb) {
                x = rng_f(&e->rng) * 2 - 1;
                y = (rng_f(&e->rng) * 2 - 1) * inner;
                z = (rng_f(&e->rng) * 2 - 1) * irev;
                z = z >= 0 ? 1 - z : -1 - z;
            } else {
                x = (rng_f(&e->rng) * 2 - 1) * irev;
                x = x >= 0 ? 1 - x : -1 - x;
                y = (rng_f(&e->rng) * 2 - 1) * inner;
                z = (rng_f(&e->rng) * 2 - 1) * inner;
            }
        }
        V3 normal = v3_(0, 0, 0);
        if (y >= 0 && y >= fabsf(x) && y >= fabsf(z)) normal.y = 1;
        else if (y < 0 && -y >= fabsf(x) && -y >= fabsf(z)) normal.y = -1;
        else if (x >= 0 && x >= fabsf(y) && x >= fabsf(z)) normal.x = 1;
        else if (x < 0 && -x >= fabsf(y) && -x >= fabsf(z)) normal.x = -1;
        else if (z >= 0) normal.z = 1;
        else normal.z = -1;
        V3 pos = v3_(x * ox, y * oy, z * oz);
        V3 fo = pos;
        if (v_dot(fo, fo) <= 1.1754944e-38F) fo = v3_(2 * rng_f(&e->rng) - 1, 2 * rng_f(&e->rng) - 1, 2 * rng_f(&e->rng) - 1);
        v_norm(&fo);
        V3 fy = pos;
        fy.y = 0;
        if (v_dot(fy, fy) <= 1.1754944e-38F) fy = v3_(2 * rng_f(&e->rng) - 1, 0, 2 * rng_f(&e->rng) - 1);
        v_norm(&fy);
        emit_one(s, e, c, pos, normal, fo, fy);
    }
}

static void emit_form(BpSys *s, Em *e, s32 pi, const Mt *space, int count)
{
    Em2 c = { pi, space, brf_u16(e->r->desc + 0xa), (f32)(s8)e->r->desc[0xc] / 100.0F, e->emit_flags, e->params };
    switch (e->emit_flags & 0xFF) {
    case 0: form_disc(s, e, &c, count); break;
    case 1: form_line(s, e, &c, count); break;
    case 5: form_cube(s, e, &c, count); break;
    case 7: form_cylinder(s, e, &c, count); break;
    case 8: form_sphere(s, e, &c, count); break;
    case 10:   // torus: as a disc
        form_disc(s, e, &c, count);
        break;
    default: form_point(s, e, &c, count); break;
    }
}

static void em_emission(BpSys *s, s32 ei, s32 pi, const Mt *space)
{
    Em *e = &s->em[ei];
    if (e->interval_wait > 0) {
        e->interval_wait--;
        return;
    }
    e->interval_wait = e->emit_interval;
    if (e->interval_rnd != 0.0F) {
        f32 add = ceilf((e->emit_interval * e->interval_rnd - 1.0F) * rng_f(&e->rng));
        if (add > 0) e->interval_wait += (u16)add;
    }
    if (e->emit_flags & EF_17) e->emit_count = (f32)e->emit_div;
    else {
        f32 count = e->ratio;
        if (e->rnd_ratio != 0.0F) count = e->ratio + e->ratio * e->rnd_ratio * (2.0F * rng_f(&e->rng) - 1.0F);
        e->emit_count += count;
        if (e->first && e->ratio != 0.0F && e->emit_count < 1.0F) e->emit_count = 1.0F;
    }
    if (e->emit_count >= 1.0F) {
        int n = (int)e->emit_count;
        emit_form(s, e, pi, space, n);
        e->emit_count -= (f32)n;
    }
    e->first = false;
}

// --- emitter curves ---------------------------------------------------------------------------------------------------

static void calc_billboard_em(BpSys *s, s32 ei);

static void em_calc_curves(BpSys *s, s32 ei)
{
    Em *e = &s->em[ei];
    const BrfEmitter *r = e->r;
    if (e->com_flags & CF_NO_CALC) return;
    if (e->life != LS_ACTIVE || e->eval != EV_WAIT || e->wait_time > 0) return;
    bool maxlife = (e->com_flags & CF_MAX_LIFE) != 0;
    if (!maxlife) {
        if (e->tick >= e->emit_span) {
            em_retire(s, ei, false);
            return;
        }
    } else if (e->tick == 0xFFFFFFFFu) {
        em_retire(s, ei, false);
        return;
    }
    u32 span = maxlife ? 0xFFFFFFFFu : e->emit_span;
    bool dirty = false;
    for (u32 i = e->tick == 0 ? 0 : r->nemit_init; i < r->nemit; i++) {
        const BrfCurve *c = &r->emit[i];
        if (c->proc & 8) continue;
        f32 v[8];
        memset(v, 0, sizeof v);
        if (c->type != 3) continue;
        bool is3 = c->enable == 7;
        switch (c->kind) {
        case 68:   // speed (radial)
            if (curve_f32(c, e->tick, span, e->seed, v)) e->vel_radial = v[0];
            break;
        case 69:
            if (curve_f32(c, e->tick, span, e->seed, v)) e->vel_y = v[0];
            break;
        case 70:
            if (curve_f32(c, e->tick, span, e->seed, v)) e->vel_rand = v[0];
            break;
        case 71:
            if (curve_f32(c, e->tick, span, e->seed, v)) e->vel_normal = v[0];
            break;
        case 72:
            if (curve_f32(c, e->tick, span, e->seed, v)) e->vel_spec = v[0];
            break;
        case 73:
            if (curve_f32(c, e->tick, span, e->seed, v)) e->ratio = v[0];
            break;
        case 64:
            if (curve_f32(c, e->tick, span, e->seed, v))
                for (int k = 0; k < 6; k++)
                    if (c->enable & (1u << k)) e->params[k] = v[k];
            break;
        case 65:
            if (is3 && curve_f32(c, e->tick, span, e->seed, v)) e->scale = v3_(v[0], v[1], v[2]), dirty = true;
            break;
        case 66:
            if (is3 && curve_f32(c, e->tick, span, e->seed, v)) e->rotate = v3_(v[0], v[1], v[2]), dirty = true;
            break;
        case 67:
            if (is3 && curve_f32(c, e->tick, span, e->seed, v)) e->translate = v3_(v[0], v[1], v[2]), dirty = true;
            break;
        default: break;
        }
    }
    if (dirty) em_set_dirty(s, ei);
}

// An emitter that turns to face the camera (emit flags 15/16: Fox's reflector shine)
static void calc_billboard_em(BpSys *s, s32 ei)
{
    Em *e = &s->em[ei];
    if (e->life == LS_FREE) return;
    if (!(e->emit_flags & (EF_15 | EF_16))) return;
    e->rotate = v3_(0, 0, 0);
    e->dirty = true;
    Mt glb = em_global(s, ei);
    Mt view = mt_inv(&s->cam);
    Mt mtx = mt_mul(&view, &glb);
    Mt tmp = mtx;
    f32 c0 = sqrtf(tmp.m[0][0] * tmp.m[0][0] + tmp.m[1][0] * tmp.m[1][0] + tmp.m[2][0] * tmp.m[2][0]);
    f32 c1 = sqrtf(tmp.m[0][1] * tmp.m[0][1] + tmp.m[1][1] * tmp.m[1][1] + tmp.m[2][1] * tmp.m[2][1]);
    f32 c2 = sqrtf(tmp.m[0][2] * tmp.m[0][2] + tmp.m[1][2] * tmp.m[1][2] + tmp.m[2][2] * tmp.m[2][2]);
    memset(&tmp, 0, sizeof tmp);
    tmp.m[0][0] = c0, tmp.m[1][1] = c1, tmp.m[2][2] = c2;
    if (e->emit_flags & EF_15) {
        Mt base = mt_rotxyz(BP_PI / 2.0F, 0.0F, 0.0F);
        tmp = mt_mul(&tmp, &base);
    }
    Mt inv = mt_inv(&mtx);
    mtx = mt_mul(&inv, &tmp);
    V3 sc = e->scale;
    if (fabsf(sc.x) > 1e-9F && fabsf(sc.y) > 1e-9F && fabsf(sc.z) > 1e-9F) {
        mt_scale_cols(&mtx, v3_(1.0F / sc.x, 1.0F / sc.y, 1.0F / sc.z));
        for (int i = 0; i < 3; i++)
            for (int j = 0; j < 4; j++) mtx.m[i][j] *= i == 0 ? sc.x : i == 1 ? sc.y : sc.z;
    }
    e->rotate = mt_euler(&mtx);
    em_set_dirty(s, ei);
}

// --- particle manager update ------------------------------------------------------------------------------------------

static void queue_child(BpSys *s, const BrfCurve *c, u32 k, s32 ti, s32 name_res)
{
    if (s->nq >= BP_QUEUE) return;
    const u8 *key = c->keys + k * c->stride;
    Queue *q = &s->q[s->nq++];
    q->st.speed = (s16)brf_u16(key + 12);
    q->st.scale = key[14], q->st.alpha = key[15], q->st.color = key[16], q->st.weight = key[17], q->st.type = key[18], q->st.flag = key[19];
    q->emitter = key[18] != 0;
    q->ptcl = ti, q->serial = s->pt[ti].serial;
    q->file = s->pm[s->pt[ti].pm].file;
    q->res = name_res;
    q->calc_remain = s->pt[ti].calc_remain;
}

// The particle fields (curve kinds 34 magnet, 35 newton, 36 vortex, 39 random; 32 gravity, 33 speed, 38 spin were done first). Each one's `info`
// block holds its parameters; a "frame" byte picks the space they are in (1 the emitter's axes, 0 the world's axes about the emitter's origin) and
// a "mode" byte whether the result is added to the velocity (0) or the position (1). ref: nw4r::ef::ParticleManager::Calc (lifted, Brawl rev 2),
// the switch on curve kind - 10 (cases 24 25 26 29), claim brawl.fx.fields.
typedef struct FieldCtx {
    Mt l2g;      // the particle manager's space to the world
    V3 eorg;     // the emitter's origin in the world
    u32 pidx;    // the particle (a stream for the random field)
} FieldCtx;
static FieldCtx g_fc;

static V3 field_pos(const FieldCtx *fc, bool emitter_frame, const Mt *l2e, V3 pos)
{
    if (emitter_frame) return mt_pt(l2e, pos);
    return v_sub(mt_pt(&fc->l2g, pos), fc->eorg);
}

// a force given in the field's frame, as a vector in the manager's space
static V3 field_dir(bool emitter_frame, const Mt *e2l, const Mt *g2l, V3 d) { return mt_dir(emitter_frame ? e2l : g2l, d); }

static void field_apply(u8 mode, V3 d, V3 *add_vel, V3 *add_pos)
{
    if (mode == 0) *add_vel = v_add(*add_vel, d);
    else *add_pos = v_add(*add_pos, d);
}

static void field_dir_basis(V3 y, V3 *x, V3 *z)
{
    V3 t = fabsf(y.y) < 0.99F ? v3_(0, 1, 0) : v3_(1, 0, 0);
    *x = v_cross(t, y);
    if (!v_norm(x)) *x = v3_(1, 0, 0);
    *z = v_cross(y, *x);
}

static void field_curve(Pt *p, const BrfCurve *c, u32 tick, u32 life, u16 seed, const Mt *e2l, const Mt *g2l, const Mt *l2e, V3 *add_vel, V3 *add_pos)
{
    const u8 *inf = c->info;
    f32 v[8] = { 0 };
    V3 pos = v3_(p->pos[0], p->pos[1], p->pos[2]);
    switch (c->kind) {
    case 34: {   // magnet: a constant pull toward a point: inf { power, target xyz, frame, mode }
        if (c->info_size < 0x12) return;
        v[0] = brf_f32(inf);
        if (!curve_f32(c, tick, life, seed, v)) return;
        bool ef = inf[0x10] != 0;
        V3 d = v_sub(v3_(brf_f32(inf + 4), brf_f32(inf + 8), brf_f32(inf + 0xc)), field_pos(&g_fc, ef, l2e, pos));
        if (!v_norm(&d)) return;
        field_apply(inf[0x11], field_dir(ef, e2l, g2l, v_scale(d, v[0])), add_vel, add_pos);
        break;
    }
    case 35: {   // newton: a pull toward a point, falling off with the square of the distance beyond a radius: inf { power, radius, target xyz, frame, mode }
        if (c->info_size < 0x16) return;
        v[0] = brf_f32(inf), v[1] = brf_f32(inf + 4);
        if (!curve_f32(c, tick, life, seed, v)) return;
        bool ef = inf[0x14] != 0;
        V3 d = v_sub(v3_(brf_f32(inf + 8), brf_f32(inf + 0xc), brf_f32(inf + 0x10)), field_pos(&g_fc, ef, l2e, pos));
        f32 d2 = v_dot(d, d);
        if (!v_norm(&d)) return;
        f32 k = v[0];
        if (d2 > v[1] * v[1]) k *= v[1] * v[1] / d2;
        field_apply(inf[0x15], field_dir(ef, e2l, g2l, v_scale(d, k)), add_vel, add_pos);
        break;
    }
    case 36: {   // vortex: a push around an axis, its speed from the inner to the outer value over a radius: inf { inner, outer, radius, axis euler xyz, frame, mode }
        if (c->info_size < 0x1a) return;
        v[0] = brf_f32(inf), v[1] = brf_f32(inf + 4), v[2] = brf_f32(inf + 8);
        if (!curve_f32(c, tick, life, seed, v)) return;
        bool ef = inf[0x18] != 0;
        Mt ar = mt_rotxyz(brf_f32(inf + 0xc), brf_f32(inf + 0x10), brf_f32(inf + 0x14));
        V3 axis = mt_dir(&ar, v3_(0, 1, 0));
        if (!v_norm(&axis)) return;
        V3 q = field_pos(&g_fc, ef, l2e, pos);
        V3 rad = v_sub(q, v_scale(axis, v_dot(q, axis)));
        f32 r2 = v_dot(rad, rad);
        if (r2 <= 0.0F || !v_norm(&rad)) return;
        f32 rr = v[2] * v[2], speed = v[1];
        if (r2 < rr) {
            f32 t = r2 / rr;
            speed = (1.0F - t) * v[0] + t * v[1];
        }
        field_apply(inf[0x19], field_dir(ef, e2l, g2l, v_scale(v_cross(rad, axis), speed)), add_vel, add_pos);
        break;
    }
    case 39: {   // random: a random push every interval + 1 ticks: inf { power, spread, interval u16, flags, mode }
        if (c->info_size < 0x0c) return;
        u16 interval = brf_u16(inf + 8);
        u8 flags = inf[0xa], mode = inf[0xb];
        if (tick == 0 || tick % (u32)(interval + 1) != 0) return;
        v[0] = brf_f32(inf);
        if (!curve_f32(c, tick, life, seed, v)) return;
        Rng r = { (u32)seed * 0x9E3779B1u ^ tick * 0x85EBCA6Bu ^ g_fc.pidx * 0xC2B2AE35u };
        rng_u(&r), rng_u(&r);
        V3 d;
        if (flags & 2) {   // three independent signed draws
            d = v3_(((f32)rng_u(&r) / 32768.0F - 1.0F) * v[0], ((f32)rng_u(&r) / 32768.0F - 1.0F) * v[0], ((f32)rng_u(&r) / 32768.0F - 1.0F) * v[0]);
        } else {   // along the particle's heading (its velocity, or up), within a cone of half-angle `spread`
            V3 y = v3_(p->vel[0], p->vel[1], p->vel[2]);
            if (!v_norm(&y)) y = v3_(0, 1, 0);
            V3 bx, bz;
            field_dir_basis(y, &bx, &bz);
            f32 spread = brf_f32(inf + 4), u1 = (f32)rng_u(&r) / 65535.0F, u2 = (f32)rng_u(&r) / 65535.0F;
            if (spread != 0.0F) {
                f32 az = 2.0F * BP_PI * u1, pol = u2 * spread;
                f32 sp = sinf(pol);
                d = v_add(v_add(v_scale(bx, sp * sinf(az)), v_scale(y, cosf(pol))), v_scale(bz, sp * cosf(az)));
                d = v_scale(d, v[0]);
            } else {
                d = v_scale(y, ((f32)rng_u(&r) / 32768.0F - 1.0F) * v[0]);
            }
        }
        field_apply(mode, d, add_vel, add_pos);
        break;
    }
    default: break;
    }
}

static void ptcl_curve(BpSys *s, Pt *p, s32 ti, const BrfCurve *c, u32 tick, u32 life, u16 seed, const Mt *e2l, const Mt *g2l, V3 *add_vel,
                       V3 *add_pos, const Mt *l2e, Pm *pm)
{
    u8 b[8];
    f32 v[8];
    switch (c->type) {
    case 0: {
        memset(b, 0, sizeof b);
        u8 *dst = NULL;
        switch (c->kind) {
        case 0: dst = p->col[0][0]; break;
        case 1: dst = &p->col[0][0][3]; break;
        case 2: dst = p->col[0][1]; break;
        case 3: dst = &p->col[0][1][3]; break;
        case 4: dst = p->col[1][0]; break;
        case 5: dst = &p->col[1][0][3]; break;
        case 6: dst = p->col[1][1]; break;
        case 7: dst = &p->col[1][1][3]; break;
        case 8: dst = &p->acref[0]; break;
        case 9: dst = &p->acref[1]; break;
        default: return;
        }
        u8 cur[8] = { dst[0], dst[1], dst[2], 0, 0, 0, 0, 0 };
        memcpy(b, cur, sizeof b);
        if (curve_u8(c, tick, life, seed, b))
            for (int ch = 0; ch < 8; ch++)
                if (c->enable & (1u << ch)) dst[ch] = b[ch];
        break;
    }
    case 3: {
        memset(v, 0, sizeof v);
        f32 *dst = NULL;
        switch (c->kind) {
        case 10: dst = p->size; break;
        case 11: dst = p->scale; break;
        case 17: dst = p->tscale[0]; break;
        case 18: dst = &p->trot[0]; break;
        case 19: dst = p->ttrans[0]; break;
        case 20: dst = p->tscale[1]; break;
        case 21: dst = &p->trot[1]; break;
        case 22: dst = p->ttrans[1]; break;
        case 23: dst = p->tscale[2]; break;
        case 24: dst = &p->trot[2]; break;
        case 25: dst = p->ttrans[2]; break;
        default: break;
        }
        if (dst) {
            f32 cur[8] = { dst[0], dst[1], 0, 0, 0, 0, 0, 0 };
            memcpy(v, cur, sizeof v);
            if (curve_f32(c, tick, life, seed, v))
                for (int ch = 0; ch < 2; ch++)
                    if (c->enable & (1u << ch)) dst[ch] = v[ch];
            return;
        }
        if (c->kind == 34 || c->kind == 35 || c->kind == 36 || c->kind == 39) {
            if (c->info) field_curve(p, c, tick, life, seed, e2l, g2l, l2e, add_vel, add_pos);
            return;
        }
        // speed (the field's factor, its info a single f32: 0.85 .. 1.05 in the files): the velocity scales by it, or by the curve's key, each tick.
        // It was dropped with the other fields' size test (0x14): every particle meant to slow down flew on at its first speed (Zelda's side smash
        // stars, the playtest of 2026-12-03). claim brawl.fx.speed-field
        if (c->kind == 33) {
            if (c->info_size < 4 || !c->info) return;
            v[0] = brf_f32(c->info);
            curve_f32(c, tick, life, seed, v);   // (a curve without keys: the factor as it is)
            *add_vel = v_add(*add_vel, v_scale(v3_(p->vel[0], p->vel[1], p->vel[2]), v[0] - 1.0F));
            return;
        }
        if (c->info_size < 0x14 || !c->info) return;
        const u8 *inf = c->info;
        if (c->kind == 32) {   // gravity: a direction (info +4) times the curve, in the world's or the emitter's frame
            v[0] = brf_f32(inf);
            if (!curve_f32(c, tick, life, seed, v)) return;
            V3 d = v3_(brf_f32(inf + 4) * v[0], brf_f32(inf + 8) * v[0], brf_f32(inf + 0xc) * v[0]);
            d = mt_dir(inf[0x10] ? e2l : g2l, d);
            if (inf[0x11] == 0) *add_vel = v_add(*add_vel, d);
            else *add_pos = v_add(*add_pos, d);
        } else if (c->kind == 38) {   // spin: the position turns about an axis through the emitter's origin
            v[0] = brf_f32(inf);
            if (!curve_f32(c, tick, life, seed, v)) return;
            f32 ang = v[0];
            Mt ar = mt_rotxyz(brf_f32(inf + 4), brf_f32(inf + 8), brf_f32(inf + 0xc));
            V3 axis = mt_dir(&ar, v3_(0, 1, 0));
            v_norm(&axis);
            V3 pe = mt_pt(l2e, v3_(p->pos[0], p->pos[1], p->pos[2]));
            // Rodrigues
            f32 ca = cosf(ang), sa = sinf(ang);
            V3 rot = v_add(v_add(v_scale(pe, ca), v_scale(v_cross(axis, pe), sa)), v_scale(axis, v_dot(axis, pe) * (1.0F - ca)));
            V3 delta = v_sub(rot, pe);
            delta = mt_dir(e2l, delta);
            if (!inf[0x10]) delta = mt_dir(e2l, delta);
            *add_pos = v_add(*add_pos, delta);
        }
        break;
    }
    case 6:
        if (c->kind == 12) {
            memset(v, 0, sizeof v);
            f32 cur[8] = { p->rot[0], p->rot[1], p->rot[2], 0, 0, 0, 0, 0 };
            memcpy(v, cur, sizeof v);
            if (curve_f32(c, tick, life, seed, v))
                for (int ch = 0; ch < 3; ch++)
                    if (c->enable & (1u << ch)) p->rot[ch] = v[ch];
        }
        break;
    case 4: {   // the flipbook: the texture of this frame
        if (!c->nkeys || c->kind < 14 || c->kind > 16) return;
        int layer = c->kind - 14;
        CT t = curve_time(c, tick, life);
        // texture keys step: the frame counts in whole steps over the loop length
        u32 f = t.frame;
        s32 k = key_at(c, f);
        if (k < 0) k = 0;
        const u8 *key = c->keys + (u32)k * c->stride;
        u8 wrap = key[12] & 15, rev = key[13] & 3;
        u16 name = brf_u16(key + 14);
        // a random key: its u16 at +12 picks a range entry (8 bytes: wrap, reverse, name, flip mode), or (flag 2) the hash picks an entry of the random
        // table (4 bytes: wrap, reverse, name); flip mode 1 / 2 / 3 draws the S / T / both reverse bits at random. ef_common's Poke Ball flash
        // and glow (MonsterballFlash, PtcCommonMonsterball) and many others flip their burst per particle. ref: nw4r::ef AnimCurveExecuteTexture
        // (0x8016a1b8), claim brawl.fx.tex-random-keys
        if (key[2]) {
            u16 idx = brf_u16(key + 12);
            u32 hr = key_hash(seed, c, t.rep, idx) >> 16;
            const u8 *ent = NULL;
            if (key[2] & 2) {
                if (c->nrnd) ent = c->rnd + (hr % c->nrnd) * 4u;
            } else if (idx < c->nrange) {
                ent = c->range + (u32)idx * 8u;
                u8 mode = ent[4];
                rev = ent[1] & 3;
                if (mode == 1) rev = (u8)((hr & 1) | (rev & 2));
                else if (mode == 2) rev = (u8)((hr & 2) | (rev & 1));
                else if (mode == 3) rev = (u8)(hr & 3);
                wrap = ent[0] & 15, name = brf_u16(ent + 2);
                ent = NULL;
            }
            if (ent) wrap = ent[0] & 15, rev = ent[1] & 3, name = brf_u16(ent + 2);
        }
        if (name < c->nnames) p->tex[layer] = c->name[name], p->texf[layer] = c->namef[name];
        // (a key whose wrap / reverse bytes are zero leaves the draw setting's: BombBMain, BombBFlash2 / 3 and others set mirror in the draw setting,
        // their flipbook keys carry zeros, and the game draws the quarter-image textures (ptc_cmn_ringB, ringD) mirrored; claim brawl.fx.tex-wrap-keys)
        if (wrap) p->twrap = (u16)((p->twrap & ~(15u << (layer * 4))) | (u32)wrap << (layer * 4));
        if (rev) p->trev = (u8)((p->trev & ~(3u << (layer * 2))) | (u32)rev << (layer * 2));
        break;
    }
    case 5: {   // children
        if (!c->nkeys) return;
        CT t0 = curve_time(c, tick, life), t1 = curve_time(c, tick + 1, life);
        u32 f0 = t0.frame, f1 = t1.frame;
        bool same_rep = t0.rep == t1.rep;
        for (u32 k = 0; k < c->nkeys; k++) {
            u32 kf = brf_u16(c->keys + k * c->stride);
            bool fire = false;
            if (same_rep) {
                if (f1 > f0) fire = kf >= f0 && kf < f1;
                else if (f1 < f0) fire = kf <= f0 && kf > f1;
                else fire = (tick == 0 || (c->frames <= 1)) && kf == f0 && (c->frames <= 1 ? tick == 0 : false);
            } else {
                fire = kf >= f0;
            }
            if (tick == 0 && kf == 0) fire = true;
            if (!fire) continue;
            const u8 *key = c->keys + k * c->stride;
            u16 ni = brf_u16(key + 20);
            if (ni >= c->nnames || c->name[ni] < 0) continue;
            queue_child(s, c, k, ti, c->name[ni]);
        }
        break;
    }
    default: break;
    }
    (void)pm;
}

static void pm_calc(BpSys *s, s32 pi)
{
    Pm *pm = &s->pm[pi];
    Em *em = &s->em[pm->em];
    const BrfEmitter *r = &pm->file->em[pm->res];
    if (pm->head < 0) return;
    Mt l2g = pm_global(s, pi);
    Mt g2l = mt_inv(&l2g);
    Mt e2g = em_global(s, pm->em);
    Mt e2l = mt_mul(&g2l, &e2g);
    Mt l2e = mt_inv(&e2l);
    g_fc.l2g = l2g, g_fc.eorg = v3_(e2g.m[0][3], e2g.m[1][3], e2g.m[2][3]);
    Mt g2l_nt = g2l;
    mt_notrans(&g2l_nt);
    Mt e2l_nt = e2l;
    mt_notrans(&e2l_nt);
    for (s32 ti = pm->head, nx; ti >= 0; ti = nx) {
        Pt *p = &s->pt[ti];
        nx = p->next;
        if (p->eval != EV_WAIT) continue;
        p->eval = EV_DONE;
        if (p->calc_remain) s->remain = true;
        p->ppos[0] = p->pos[0], p->ppos[1] = p->pos[1], p->ppos[2] = p->pos[2];
        if (p->life <= p->tick) {
            pt_free(s, ti);
            continue;
        }
        V3 add_vel = v3_(0, 0, 0), add_pos = v3_(0, 0, 0);
        g_fc.pidx = (u32)ti;
        for (u32 i = p->tick == 0 ? 0 : r->nptcl_init; i < r->nptcl; i++) {
            const BrfCurve *c = &r->ptcl[i];
            if (c->proc & 8) continue;
            if (p->tick != 0 && c->frames <= 1 && c->kind < 26) continue;
            u32 tick, life;
            u16 seed;
            if (c->proc & 0x10) {
                tick = em->tick;
                life = (em->com_flags & CF_MAX_LIFE) ? 0xFFFFFFFFu : em->emit_span;
                seed = em->seed;
            } else {
                tick = p->tick, life = p->life, seed = p->seed;
            }
            ptcl_curve(s, p, ti, c, tick, life, seed, &e2l_nt, &g2l_nt, &add_vel, &add_pos, &l2e, pm);
        }
        p->tick++;
        if (p->has_next) memcpy(p->prev_axis, p->next_axis, sizeof p->prev_axis), p->has_next = false;   // (the axis the frame drew with: DrawDirectional's +0xcc)
        p->vel[0] += add_vel.x, p->vel[1] += add_vel.y, p->vel[2] += add_vel.z;
        p->pos[0] += add_pos.x * p->mom + p->vel[0] * p->mom;
        p->pos[1] += add_pos.y * p->mom + p->vel[1] * p->mom;
        p->pos[2] += add_pos.z * p->mom + p->vel[2] * p->mom;
    }
}

// --- effect update -----------------------------------------------------------------------------------------------------

static void pm_begin_calc(BpSys *s, s32 pi, bool only_remain)
{
    Pm *pm = &s->pm[pi];
    for (s32 ti = pm->head; ti >= 0; ti = s->pt[ti].next) {
        Pt *p = &s->pt[ti];
        if (!only_remain || p->calc_remain) {
            if (p->calc_remain) p->calc_remain--;
            if (p->eval == EV_DONE) p->eval = EV_WAIT;
        }
    }
}

// A manager of the emitter for a child burst. Any of its managers matches, a retired one (the parent emitter's span over, its particles
// alive) too: the game walks the emitter's whole manager list on the resource, flags, inherit and weight, never its state.
// ref: nw4r::ef::Emitter::CreateEmitterTmp (0x80165768, the List_GetNext walk; claim brawl.fx.child-manager). Matching only active ones
// made a new manager for each burst once the parent's one-tick span ended, and the eighth refused the rest: Zelda's side smash lost its
// second flash (key frame 4) and most of its later stars
static s32 find_pm(BpSys *s, s32 ei, const BrfFile *f, s32 res, bool is, bool ir, s8 it, u8 weight)
{
    Em *e = &s->em[ei];
    for (u32 i = 0; i < e->npms; i++) {
        Pm *p = &s->pm[e->pms[i]];
        // (any life status: ref: nw4r::ef::Emitter::CreateEmitterTmp's search of the manager list compares the resource, the scale / rotation
        // inherit flags, the inherit timing and the weight only. Requiring an active manager opened a new one for every burst of a retired
        // emitter's particles; claims brawl.fx.child-managers, brawl.fx.child-manager; a freed slot is skipped)
        if (!p->used || p->file != f || p->res != res || p->life == LS_FREE) continue;
        if (((p->flag & 1) != 0) != is || ((p->flag & 2) != 0) != ir || p->inh_t != it || p->weight != weight) continue;
        return e->pms[i];
    }
    return -1;
}

// the temporary emitter of a child particle: one burst of the child's emission into a manager of the parent
static void create_emitter_tmp(BpSys *s, s32 parent, const Queue *q)
{
    Em *par = &s->em[parent];
    if (q->ptcl < 0 || !s->pt[q->ptcl].used || s->pt[q->ptcl].serial != q->serial) return;
    Pt *rp = &s->pt[q->ptcl];
    static Em tmp;   // (single-threaded presentation code; Em is large)
    memset(&tmp, 0, sizeof tmp);
    tmp.used = true;
    tmp.fx = par->fx;
    em_init_datas(s, &tmp, q->file, q->res, par->seed * 40503u + rp->seed);
    tmp.calc_remain += q->calc_remain;
    tmp.parent = parent;
    tmp.inherit = 3;
    tmp.inh_t = 100;
    const Inherit *st = &q->st;
    Em *e = &tmp;
    // The temporary emitter isn't in the pool, so its matrix helpers work on a pool slot: borrow a free one.
    s32 slot = alloc_em(s);
    if (slot < 0) return;
    s->em[slot] = tmp;
    s->em[slot].used = true;
    e = &s->em[slot];
    if ((st->flag & 1) && st->speed) {   // follow the particle's direction
        Mt tm = pm_global(s, rp->pm);
        mt_notrans(&tm);
        V3 dir = v3_(rp->pos[0] - rp->ppos[0], rp->pos[1] - rp->ppos[1], rp->pos[2] - rp->ppos[2]);
        dir = mt_dir(&tm, dir);
        if (v_norm(&dir)) {
            if (st->speed < 0) dir = v_scale(dir, -1.0F);
            // a rotation taking +Y to dir, then the emitter's own
            V3 up = fabsf(dir.y) < 0.999F ? v3_(0, 1, 0) : v3_(1, 0, 0);
            V3 x = v_cross(up, dir);
            v_norm(&x);
            V3 z = v_cross(x, dir);
            Mt dm = mt_ident();
            dm.m[0][0] = x.x, dm.m[1][0] = x.y, dm.m[2][0] = x.z;
            dm.m[0][1] = dir.x, dm.m[1][1] = dir.y, dm.m[2][1] = dir.z;
            dm.m[0][2] = z.x, dm.m[1][2] = z.y, dm.m[2][2] = z.z;
            Mt er = mt_rotxyz(e->rotate.x, e->rotate.y, e->rotate.z);
            dm = mt_mul(&dm, &er);
            e->rotate = mt_euler(&dm);
        }
    }
    // place it at the particle: translate = saved + (rot*scale * inverse(emitter global) * PM global * trans(pos) * inverse(rot*scale)).col3
    V3 save = e->translate;
    e->translate = v3_(0, 0, 0);
    e->dirty = true;
    Mt m = mt_rotxyz(e->rotate.x, e->rotate.y, e->rotate.z);
    mt_scale_cols(&m, e->scale);
    Mt tg = em_global(s, slot);
    Mt tgi = mt_inv(&tg);
    m = mt_mul(&m, &tgi);
    Mt pg = pm_global(s, rp->pm);
    m = mt_mul(&m, &pg);
    mt_trans(&m, v3_(rp->pos[0], rp->pos[1], rp->pos[2]));
    Mt t2 = mt_rotxyz(e->rotate.x, e->rotate.y, e->rotate.z);
    mt_scale_cols(&t2, e->scale);
    Mt t2i = mt_inv(&t2);
    m = mt_mul(&m, &t2i);
    e->translate = v3_(save.x + m.m[0][3], save.y + m.m[1][3], save.z + m.m[2][3]);
    e->dirty = true;
    // curves of the first tick, billboard
    em_calc_curves(s, slot);
    // find the manager
    const BrfEmitter *cr = e->r;
    bool is = (par->com_flags & CF_EMIT_SCALE) && (D32(cr, 0) & CF_PTCL_SCALE);
    bool ir = (par->com_flags & CF_EMIT_ROT) && (D32(cr, 0) & CF_PTCL_ROT);
    s8 pct = (s8)par->r->desc[0x1b], mpt = (s8)cr->desc[0x1a], it;
    if (pct == 0 || mpt == 0) it = 0;
    else if (pct == 100) it = mpt;
    else if (mpt == 100) it = pct;
    else it = (s8)(pct * mpt / 100);
    s32 pi = find_pm(s, parent, q->file, q->res, is, ir, it, st->weight);
    if (pi < 0) {
        pi = pm_new(s, parent, q->file, q->res, (u8)((is ? 1 : 0) | (ir ? 2 : 0)), it, st->weight);
        if (pi < 0) {
            s->em[slot].used = false;
            s->nem--;
            return;
        }
    }
    // inherit settings
    bool inh = st->speed || st->scale || st->alpha || st->color || (st->flag & 2);
    e->ref = inh ? q->ptcl : -1;
    e->ref_serial = inh ? q->serial : 0;
    e->inh = *st;
    // the burst
    Mt pmg = pm_global(s, pi);
    Mt pmi = mt_inv(&pmg);
    Mt eg = em_global(s, slot);
    Mt space = mt_mul(&pmi, &eg);
    em_emission(s, slot, pi, &space);
    e->parent = -1;
    // the slot is released (its particles' emitter is the parent's)
    s->em[slot].used = false;
    s->em[slot].npms = 0;
    s->nem--;
    if (par->life != LS_ACTIVE && s->pm[pi].life == LS_ACTIVE) s->pm[pi].life = LS_WAIT;
}

// a child emitter: a real one, parented to the emitter
static void create_emitter_child(BpSys *s, s32 parent, const Queue *q)
{
    if (q->ptcl < 0 || !s->pt[q->ptcl].used || s->pt[q->ptcl].serial != q->serial) return;
    Pt *rp = &s->pt[q->ptcl];
    Em *par = &s->em[parent];
    s32 ei = em_create(s, par->fx, q->file, q->res, q->st.weight, 0);
    if (ei < 0) return;
    Em *e = &s->em[ei];
    par = &s->em[parent];
    e->calc_remain += q->calc_remain;
    e->parent = parent;
    e->inherit = (u8)((par->com_flags & CF_EMIT_SCALE ? 1 : 0) | (par->com_flags & CF_EMIT_ROT ? 2 : 0));
    e->inh_t = (s8)par->r->desc[0x1b];
    V3 save = e->translate;
    e->translate = v3_(0, 0, 0);
    e->dirty = true;
    Mt m = mt_rotxyz(e->rotate.x, e->rotate.y, e->rotate.z);
    mt_scale_cols(&m, e->scale);
    Mt tg = em_global(s, ei);
    Mt tgi = mt_inv(&tg);
    m = mt_mul(&m, &tgi);
    Mt pg = pm_global(s, rp->pm);
    m = mt_mul(&m, &pg);
    mt_trans(&m, v3_(rp->pos[0], rp->pos[1], rp->pos[2]));
    Mt t2 = mt_rotxyz(e->rotate.x, e->rotate.y, e->rotate.z);
    mt_scale_cols(&t2, e->scale);
    Mt t2i = mt_inv(&t2);
    m = mt_mul(&m, &t2i);
    e->translate = v3_(save.x + m.m[0][3], save.y + m.m[1][3], save.z + m.m[2][3]);
    e->dirty = true;
    const Inherit *st = &q->st;
    if (st->speed || st->scale || st->alpha || st->color || (st->flag & 2)) {
        e->ref = q->ptcl, e->ref_serial = q->serial;
        e->inh = *st;
    }
}

static void exec_queue(BpSys *s)
{
    u32 n = s->nq;
    s->nq = 0;
    Queue local[BP_QUEUE];
    memcpy(local, s->q, n * sizeof local[0]);
    for (u32 i = 0; i < n; i++) {
        const Queue *q = &local[i];
        if (q->ptcl < 0 || !s->pt[q->ptcl].used || s->pt[q->ptcl].serial != q->serial) continue;
        s32 parent = s->pm[s->pt[q->ptcl].pm].em;
        if (SM_ENV_ONCE("SM_PTCL_LOG")) fprintf(stderr, "ptclq: %s from %s t %u inh sp %d sc %u a %u c %u w %u ty %u fl %x\n", q->file->em[q->res].name, s->em[parent].r->name, s->pt[q->ptcl].tick, q->st.speed, q->st.scale, q->st.alpha, q->st.color, q->st.weight, q->st.type, q->st.flag);   // (SM_PTCL_LOG: each child burst as it runs)
        if (q->emitter) create_emitter_child(s, parent, q);
        else create_emitter_tmp(s, parent, q);
    }
}

static void fx_calc(BpSys *s, s32 fx)
{
    s32 list[BP_EM];
    u32 n = 0;
    for (s32 i = 0; i < BP_EM; i++)
        if (s->em[i].used && s->em[i].fx == fx) list[n++] = i;
    for (u32 i = 0; i < n; i++) {
        Em *e = &s->em[list[i]];
        if (e->life != LS_FREE && e->eval == EV_DONE) e->eval = EV_WAIT;
        for (u32 k = 0; k < e->npms; k++) pm_begin_calc(s, e->pms[k], false);
    }
    s->remain = true;
    int guard = 0;
    while (s->remain && guard++ < 64) {
        s->remain = false;
        int inner = 0;
        while (inner++ < 16) {
            // the list can grow (child emitters): refresh it
            n = 0;
            for (s32 i = 0; i < BP_EM; i++)
                if (s->em[i].used && s->em[i].fx == fx) list[n++] = i;
            for (u32 i = 0; i < n; i++) em_calc_curves(s, list[i]);
            for (u32 i = 0; i < n; i++) calc_billboard_em(s, list[i]);
            for (u32 i = 0; i < n; i++) {
                Em *e = &s->em[list[i]];
                if (!e->used) continue;
                if (e->eval == EV_WAIT) e->tick++;
                for (u32 k = 0; k < e->npms; k++) pm_calc(s, e->pms[k]);
                if (e->eval == EV_WAIT) e->tick--;
            }
            for (u32 i = 0; i < n; i++) {
                Em *e = &s->em[list[i]];
                if (!e->used || (e->com_flags & CF_NO_CALC) || e->eval != EV_WAIT) continue;
                e->eval = EV_DONE;
                if (e->calc_remain > 0) s->remain = true;
                if (e->life == LS_ACTIVE) {
                    if (e->npms) {
                        Mt pmg = pm_global(s, e->pms[0]);
                        Mt pmi = mt_inv(&pmg);
                        Mt eg = em_global(s, list[i]);
                        Mt space = mt_mul(&pmi, &eg);
                        if (e->wait_time > 0) e->wait_time--;
                        else {
                            em_emission(s, list[i], e->pms[0], &space);
                            e->tick++;
                        }
                    }
                } else {
                    if (e->wait_time > 0) e->wait_time--;
                    else e->tick++;
                }
            }
            for (u32 i = 0; i < n; i++) {
                Em *e = &s->em[list[i]];
                if (!e->used) continue;
                for (u32 k = 0; k < e->npms; k++) pm_calc(s, e->pms[k]);
            }
            if (!s->nq) break;
            exec_queue(s);
        }
        if (s->remain) {
            for (u32 i = 0; i < n; i++) {
                Em *e = &s->em[list[i]];
                if (!e->used) continue;
                if (e->life == LS_ACTIVE && e->calc_remain) {
                    e->calc_remain--;
                    if (e->eval == EV_DONE) e->eval = EV_WAIT;
                }
                for (u32 k = 0; k < e->npms; k++) pm_begin_calc(s, e->pms[k], true);
            }
        }
    }
}

// free retired managers whose particles are gone, emitters with nothing left, and effects with no emitters
static void fx_sweep(BpSys *s)
{
    for (s32 i = 0; i < BP_PM; i++) {
        Pm *p = &s->pm[i];
        if (p->used && p->life == LS_WAIT && p->head < 0) pm_free(s, i);
    }
    for (s32 i = 0; i < BP_EM; i++) {
        Em *e = &s->em[i];
        bool held = false;   // a child emitter still places itself by this one (the library's reference count)
        for (s32 k = 0; k < BP_EM && e->used && e->life == LS_WAIT && e->npms == 0 && !held; k++)
            held = s->em[k].used && s->em[k].parent == i;
        if (e->used && e->life == LS_WAIT && e->npms == 0 && !held) {
            e->used = false;
            s->nem--;
        }
    }
    for (s32 f = 0; f < BP_FX; f++) {
        if (!s->fx[f].used) continue;
        bool any = false;
        for (s32 i = 0; i < BP_EM && !any; i++)
            if (s->em[i].used && s->em[i].fx == f) any = true;
        if (!any) {
            s->fx[f].used = false;
            s->fx[f].gen++;
            s->nfx--;
        }
    }
}

void bp_step(BpSys *s, const f32 inv_view[3][4])
{
    if (inv_view) memcpy(s->cam.m, inv_view, sizeof s->cam.m);
    for (s32 f = 0; f < BP_FX; f++)
        if (s->fx[f].used && !s->fx[f].paused) fx_calc(s, f);
    fx_sweep(s);
}

BpFx bp_spawn(BpSys *s, const BrfFile *file, s32 em, const f32 root[3][4], u32 seed, u32 age)
{
    if (!file || em < 0 || (u32)em >= file->nem) return -1;
    s32 f = -1;
    for (s32 i = 0; i < BP_FX; i++)
        if (!s->fx[i].used) {
            f = i;
            break;
        }
    if (f < 0) return -1;
    Fx *x = &s->fx[f];
    x->used = true;
    x->paused = false;
    x->hidden = false;
    memcpy(x->root.m, root, sizeof x->root.m);
    x->seed = seed ? seed : 1;
    s->rng.s += x->seed * 2654435761u;   // (the game's generator is advanced by every other consumer between two effects: mix the request in)
    s->nfx++;
    s32 ei = em_create(s, f, file, em, 128, 0);
    if (ei < 0) {
        x->used = false;
        x->gen++;
        s->nfx--;
        return -1;
    }
    BpFx h = (BpFx)((u32)x->gen << 16 | (u32)f);
    for (u32 i = 0; i < age && s->fx[f].used && s->fx[f].gen == x->gen; i++) {
        fx_calc(s, f);
        fx_sweep(s);
    }
    return h;
}

static Fx *fx_of(const BpSys *s, BpFx h)
{
    if (h < 0) return NULL;
    u32 slot = (u32)h & 0xFFFF;
    if (slot >= BP_FX) return NULL;
    Fx *x = (Fx *)&s->fx[slot];
    return x->used && x->gen == (u16)((u32)h >> 16) ? x : NULL;
}

bool bp_add_emitter(BpSys *s, BpFx fx, const BrfFile *file, s32 em)
{
    Fx *x = fx_of(s, fx);
    if (!x || !file || em < 0 || (u32)em >= file->nem) return false;
    return em_create(s, (s32)(x - s->fx), file, em, 128, 0) >= 0;
}

bool bp_alive(const BpSys *s, BpFx fx) { return fx_of(s, fx) != NULL; }

// An emitter of the effect has no end of its own (CF_MAX_LIFE: it emits until the effect is killed)
bool bp_endless(const BpSys *s, BpFx fx)
{
    const Fx *x = fx_of(s, fx);
    if (!x) return false;
    s32 f = (s32)(x - s->fx);
    for (s32 i = 0; i < BP_EM; i++)
        if (s->em[i].used && s->em[i].fx == f && (s->em[i].com_flags & CF_MAX_LIFE) && s->em[i].life == LS_ACTIVE) return true;
    return false;
}

void bp_set_paused(BpSys *s, BpFx fx, bool paused)
{
    Fx *x = fx_of(s, fx);
    if (x) x->paused = paused;
}

void bp_set_hidden(BpSys *s, BpFx fx, bool hidden)
{
    Fx *x = fx_of(s, fx);
    if (x) x->hidden = hidden;
}

void bp_set_root(BpSys *s, BpFx fx, const f32 root[3][4])
{
    Fx *x = fx_of(s, fx);
    if (!x) return;
    memcpy(x->root.m, root, sizeof x->root.m);
    s32 f = (s32)(x - s->fx);
    for (s32 i = 0; i < BP_EM; i++)
        if (s->em[i].used && s->em[i].fx == f && s->em[i].parent < 0) em_set_dirty(s, i);
}

void bp_kill(BpSys *s, BpFx fx, bool now)
{
    Fx *x = fx_of(s, fx);
    if (!x) return;
    s32 f = (s32)(x - s->fx);
    for (s32 i = 0; i < BP_EM; i++)
        if (s->em[i].used && s->em[i].fx == f) {
            if (now) {
                s->em[i].life = s->em[i].life == LS_ACTIVE ? LS_ACTIVE : s->em[i].life;
                em_retire(s, i, true);
                em_retire_pms(s, i, true);
            } else em_retire(s, i, false);
        }
    fx_sweep(s);
}

// --- drawing --------------------------------------------------------------------------------------------------------------

// GX TEV argument sources for one stage: constants (rgb) known per particle; texture handled by the caller.
typedef struct Reg { f32 c[4]; } Reg;

static void reg_from_input(u8 sel, const Pt *p, f32 out[4])
{
    switch (sel) {
    case 1: for (int i = 0; i < 4; i++) out[i] = p->col[0][0][i]; break;
    case 2: for (int i = 0; i < 4; i++) out[i] = p->col[0][1][i]; break;
    case 3: for (int i = 0; i < 4; i++) out[i] = p->col[1][0][i]; break;
    case 4: for (int i = 0; i < 4; i++) out[i] = p->col[1][1][i]; break;
    case 5: for (int i = 0; i < 4; i++) out[i] = (f32)p->col[0][0][i] * (f32)p->col[0][1][i] / 255.0F; break;
    case 6: for (int i = 0; i < 4; i++) out[i] = (f32)p->col[1][0][i] * (f32)p->col[1][1][i] / 255.0F; break;
    default: out[0] = out[1] = out[2] = out[3] = 0.0F; break;
    }
}

enum { SRC_CONST, SRC_TEX };

// A colour argument: its constant value, or SRC_TEX for the texture.
static int tev_color_arg(u8 arg, const u8 *ds, const f32 regs[3][4], const f32 kreg[4][4], f32 out[3])
{
    f32 *k;
    switch (arg) {
    case 2: case 4: case 6: k = (f32 *)regs[(arg - 2) / 2]; out[0] = k[0], out[1] = k[1], out[2] = k[2]; return SRC_CONST;
    case 3: case 5: case 7: k = (f32 *)regs[(arg - 3) / 2]; out[0] = out[1] = out[2] = k[3]; return SRC_CONST;
    case 8: return SRC_TEX;
    case 9: return SRC_TEX;
    case 10: case 12: out[0] = out[1] = out[2] = 255.0F; return SRC_CONST;
    case 11: out[0] = out[1] = out[2] = 255.0F; return SRC_CONST;
    case 13: out[0] = out[1] = out[2] = 128.0F; return SRC_CONST;
    case 14: {
        u8 sel = ds[0x50];
        if (sel >= 12 && sel <= 15) { k = (f32 *)kreg[sel - 12]; out[0] = k[0], out[1] = k[1], out[2] = k[2]; }
        else if (sel >= 16 && sel <= 19) { k = (f32 *)kreg[sel - 16]; out[0] = out[1] = out[2] = k[0]; }
        else if (sel >= 20 && sel <= 23) { k = (f32 *)kreg[sel - 20]; out[0] = out[1] = out[2] = k[1]; }
        else if (sel >= 24 && sel <= 27) { k = (f32 *)kreg[sel - 24]; out[0] = out[1] = out[2] = k[2]; }
        else if (sel >= 28 && sel <= 31) { k = (f32 *)kreg[sel - 28]; out[0] = out[1] = out[2] = k[3]; }
        else { f32 g = (f32)(8 - sel) * 32.0F; out[0] = out[1] = out[2] = g < 0 ? 0 : g; }
        return SRC_CONST;
    }
    default: out[0] = out[1] = out[2] = 0.0F; return SRC_CONST;   // zero, previous
    }
}

static int tev_alpha_arg(u8 arg, const u8 *ds, const f32 regs[3][4], const f32 kreg[4][4], f32 *out)
{
    switch (arg) {
    case 1: case 2: case 3: *out = regs[arg - 1][3]; return SRC_CONST;
    case 4: return SRC_TEX;
    case 5: *out = 255.0F; return SRC_CONST;
    case 6: {
        u8 sel = ds[0x54];
        if (sel >= 16 && sel <= 19) *out = kreg[sel - 16][0];
        else if (sel >= 20 && sel <= 23) *out = kreg[sel - 20][1];
        else if (sel >= 24 && sel <= 27) *out = kreg[sel - 24][2];
        else if (sel >= 28 && sel <= 31) *out = kreg[sel - 28][3];
        else *out = (f32)(8 - sel) * 32.0F;
        return SRC_CONST;
    }
    default: *out = 0.0F; return SRC_CONST;
    }
}

static u8 clamp8(f32 v) { return v < 0 ? 0 : v > 255 ? 255 : (u8)(v + 0.5F); }

// The colour the particle's first TEV stage makes: (prim, env) for mix(env, prim, tex) and whether the texture takes part.
static void tev_stage0(const u8 *ds, const Pt *p, u8 prim[4], u8 env[4], u8 flick_alpha)
{
    f32 regs[3][4], kreg[4][4];
    const u8 *ci = ds + 0x5c;
    for (int i = 0; i < 3; i++) reg_from_input(ci[1 + i], p, regs[i]);
    for (int i = 0; i < 4; i++) reg_from_input(ci[4 + i], p, kreg[i]);
    const u8 *ca = ds + 8, *aa = ds + 0x2c;
    f32 A[3], B[3], C[3], D[3];
    int sa = tev_color_arg(ca[0], ds, regs, kreg, A), sb = tev_color_arg(ca[1], ds, regs, kreg, B), sc = tev_color_arg(ca[2], ds, regs, kreg, C),
        sd = tev_color_arg(ca[3], ds, regs, kreg, D);
    f32 pr[3] = { 0, 0, 0 }, en[3] = { 0, 0, 0 };
    if (sc == SRC_TEX && sa == SRC_CONST && sb == SRC_CONST && sd == SRC_CONST) {   // D + (1-t) A + t B
        for (int i = 0; i < 3; i++) en[i] = A[i] + D[i], pr[i] = B[i] + D[i];
    } else if (sc == SRC_CONST && sa == SRC_CONST && sb == SRC_TEX && sd == SRC_CONST) {   // c * tex (+ (1-c) A + D)
        for (int i = 0; i < 3; i++) {
            f32 k = C[i] / 255.0F;
            en[i] = D[i] + (1.0F - k) * A[i];
            pr[i] = en[i] + k * 255.0F;
        }
    } else if (sa == SRC_CONST && sb == SRC_CONST && sc == SRC_CONST && sd == SRC_TEX) {   // tex + (1-c) A + c B: tex scaled
        for (int i = 0; i < 3; i++) {
            f32 k = C[i] / 255.0F, base = (1.0F - k) * A[i] + k * B[i];
            en[i] = base, pr[i] = base + 255.0F;
        }
    } else if (sa == SRC_CONST && sb == SRC_CONST && sc == SRC_CONST && sd == SRC_CONST) {
        for (int i = 0; i < 3; i++) {
            f32 k = C[i] / 255.0F, v = D[i] + (1.0F - k) * A[i] + k * B[i];
            en[i] = pr[i] = v;
        }
    } else {
        for (int i = 0; i < 3; i++) en[i] = 0, pr[i] = 255;
    }
    f32 aA, aB, aC, aD;
    int ta = tev_alpha_arg(aa[0], ds, regs, kreg, &aA), tb = tev_alpha_arg(aa[1], ds, regs, kreg, &aB), tc = tev_alpha_arg(aa[2], ds, regs, kreg, &aC),
        td = tev_alpha_arg(aa[3], ds, regs, kreg, &aD);
    f32 pa, ea;
    if (tc == SRC_TEX && ta == SRC_CONST && tb == SRC_CONST && td == SRC_CONST) ea = aA + aD, pa = aB + aD;
    else if (tc == SRC_CONST && ta == SRC_CONST && tb == SRC_TEX && td == SRC_CONST) {
        f32 k = aC / 255.0F;
        ea = aD + (1.0F - k) * aA;
        pa = ea + k * 255.0F;
    } else if (ta == SRC_CONST && tb == SRC_CONST && tc == SRC_CONST && td == SRC_TEX) {
        f32 k = aC / 255.0F, base = (1.0F - k) * aA + k * aB;
        ea = base, pa = base + 255.0F;
    } else if (ta == SRC_CONST && tb == SRC_CONST && tc == SRC_CONST && td == SRC_CONST) {
        f32 k = aC / 255.0F;
        ea = pa = aD + (1.0F - k) * aA + k * aB;
    } else ea = 0, pa = 255;
    if (flick_alpha != 255) {
        pa = (pa * flick_alpha + 128) / 256, ea = (ea * flick_alpha + 128) / 256;
    }
    for (int i = 0; i < 3; i++) prim[i] = clamp8(pr[i]), env[i] = clamp8(en[i]);
    prim[3] = clamp8(pa), env[3] = clamp8(ea);
}

// alpha flicker (Particle::Draw_GetColor)
static u8 flicker(const Pt *p, const u8 *ds)
{
    u8 type = ds[0x65];
    if (!type) return 255;
    u32 cycle0 = brf_u16(ds + 0x66);
    s32 rnd = p->flick;
    s32 cyc = (s32)cycle0 + (s32)cycle0 * rnd * (s32)ds[0x68] / 12700;
    u32 cycle = cyc < 1 ? 1 : cyc > 0xFFFF ? 0xFFFF : (u32)cyc;
    u32 pos = (u32)((int)p->tick - 1) % cycle;
    s32 amp = ds[0x69], alpha = 0;
    switch (type) {
    case 1:
        if (pos * 2 <= cycle) alpha = 128 - amp + amp * (s32)(pos * 4) / (s32)cycle;
        else alpha = 128 + amp * 3 - amp * (s32)pos * 4 / (s32)cycle;
        break;
    case 2: alpha = 128 + amp - amp * (s32)pos * 2 / (s32)cycle; break;
    case 3: alpha = 128 - amp + amp * (s32)(pos * 2) / (s32)cycle; break;
    case 4: alpha = pos * 2 <= cycle ? 128 + amp : 128 - amp; break;
    case 5: alpha = (s32)(128.0F + (f32)amp * sinf(2 * BP_PI * (f32)pos / (f32)cycle)); break;
    default: break;
    }
    return (u8)(alpha < 0 ? 0 : alpha > 255 ? 255 : alpha);
}

// The texture matrix of a layer: uv -> uv' (Particle texture transform, DrawStrategyImpl::_SetupTexture)
typedef struct TxM { f32 a, b, c, d, tx, ty; } TxM;   // u' = a u + b v + tx ; v' = c u + d v + ty

static TxM txm_compose(TxM f, TxM g)   // f applied after g
{
    TxM r;
    r.a = f.a * g.a + f.b * g.c, r.b = f.a * g.b + f.b * g.d;
    r.c = f.c * g.a + f.d * g.c, r.d = f.c * g.b + f.d * g.d;
    r.tx = f.a * g.tx + f.b * g.ty + f.tx, r.ty = f.c * g.tx + f.d * g.ty + f.ty;
    return r;
}

static TxM tex_matrix(const Pt *p, int layer)
{
    TxM m = { 1, 0, 0, 1, p->ttrans[layer][0], p->ttrans[layer][1] };   // translate
    if (p->trot[layer] != 0.0F) {
        TxM c1 = { 1, 0, 0, 1, -0.5F, -0.5F }, c2 = { 1, 0, 0, 1, 0.5F, 0.5F };
        f32 cr = cosf(p->trot[layer]), sr = sinf(p->trot[layer]);
        TxM rot = { cr, -sr, sr, cr, 0, 0 };
        m = txm_compose(c1, m);
        m = txm_compose(rot, m);
        m = txm_compose(c2, m);
    }
    TxM c1 = { 1, 0, 0, 1, -0.5F, -0.5F }, sc = { p->tscale[layer][0], 0, 0, p->tscale[layer][1], 0, 0 }, c2 = { 1, 0, 0, 1, 0.5F, 0.5F };
    m = txm_compose(c1, m);
    m = txm_compose(sc, m);
    m = txm_compose(c2, m);
    // mirror / reverse
    u8 wrap = (u8)((p->twrap >> (layer * 4)) & 15), rev = (u8)((p->trev >> (layer * 2)) & 3);
    f32 sS = (wrap & 3) == 2 ? 2.0F : 1.0F, sT = ((wrap >> 2) & 3) == 2 ? 2.0F : 1.0F;
    f32 tS = 0, tT = 0;
    if (rev & 1) sS = -sS, tS = (wrap & 3) == 2 ? 2.0F : 1.0F;
    if (rev & 2) sT = -sT, tT = ((wrap >> 2) & 3) == 2 ? 2.0F : 1.0F;
    TxM fin = { sS, 0, 0, sT, tS, tT };
    return txm_compose(fin, m);
}

static void tex_uv(const TxM *m, f32 u, f32 v, f32 out[2])
{
    out[0] = m->a * u + m->b * v + m->tx;
    out[1] = m->c * u + m->d * v + m->ty;
}

typedef struct DrawCtx {
    BpSys *s;
    const VfxView *view;
    VfxDrawList *dl;
    BpTexFn tex_gpu;
    void *user;
    u8 tevcol[4][4];   // a VFX_PROG_TEV particle's colours: layer 1 first / second, layer 2 first / second (flicker applied)
    V3 emitter_z;      // the drawn manager's emitter z axis in the manager's space, normalised (a directional quad's fallback width axis)
} DrawCtx;

// A draw setting of two or more TEV stages runs as the renderer's TEV program (VFX_PROG_TEV, vfx_draw.h), stage for stage: the 3-stage
// smoke of every landing and dash (LandingSmoke1, HSmokeA1 ...) adds its second texture's alpha (stage 1 into C2, stage 2 PREV + C2),
// Wario's bike smoke, Lucario's Aura Sphere, Samus's Charge Shot ball. One-stage settings stay folded into prim / env (tev_stage0).
// ref: nw4r::ef DrawStrategyImpl::InitTev (stage count +5, colour in +8, alpha in +0x2c, op +0x18 for colour AND alpha (the alpha op
// bytes at +0x3c are never read), konst selects +0x50 / +0x54, identity swap tables; stage 0 samples texture 1, later stages texture 2
// (InitTexture: the texgen after texture 1's)); DrawStrategyImpl::_SetupTevReg (the registers' colour inputs +0x5d..+0x63);
// claim brawl.fx.ptcl-tev-stages
static void tev_program(const u8 *ds, VfxState *st)
{
    const u8 *ci = ds + 0x5c;
    u8 src[7] = { 0 };
    for (int r = 0; r < 3; r++) {   // _SetupTevReg's two passes; its second test reads C1's input for every register (+0x5e), as the game's does
        if (ci[1 + r] == 1) src[r] = 1;
        if (ci[2] == 2) src[r] = 2;
    }
    for (int r = 0; r < 3; r++) {
        if (ci[1 + r] == 3) src[r] = 3;
        if (ci[2] == 4) src[r] = 4;
    }
    for (int r = 0; r < 3; r++)
        if (ci[1 + r] == 5 || ci[1 + r] == 6) src[r] = ci[1 + r];   // (the products: reg_from_input's)
    for (int k = 0; k < 4; k++) src[3 + k] = ci[4 + k] <= 6 ? ci[4 + k] : 0;
    st->tev_src = 0;
    for (int i = 0; i < 7; i++) st->tev_src |= (u32)src[i] << (4 * i);
    u8 n = ds[5] > 4 ? 4 : ds[5];
    st->tev_n = n;
    for (int q = 0; q < n; q++) {
        const u8 *ca = ds + 8 + 4 * q, *aa = ds + 0x2c + 4 * q, *op = ds + 0x18 + 5 * q;
        st->tev[q][0] = (u32)(ca[0] & 15) | (u32)(ca[1] & 15) << 4 | (u32)(ca[2] & 15) << 8 | (u32)(ca[3] & 15) << 12 | (u32)(aa[0] & 15) << 16 |
                        (u32)(aa[1] & 15) << 20 | (u32)(aa[2] & 15) << 24 | (u32)(aa[3] & 15) << 28;
        // (GX's compare ops, 8 and up, are in no Brawl effect file: run as add)
        st->tev[q][1] = (u32)(op[0] == 1) | (u32)(op[1] & 3) << 1 | (u32)(op[2] & 3) << 3 | (u32)(op[3] & 1) << 5 | (u32)(op[4] & 3) << 6 |
                        (u32)(ds[0x50 + q] & 31) << 8 | (u32)(ds[0x54 + q] & 31) << 16;
    }
}

// The warp of a refraction in screen widths per (warp texel - 0.5) and unit of the draw setting's indirect matrix (x 2^exponent): measured against
// the game's frames (DamageShien in Flame Choke, claim brawl.fx.fb-particles).
static const f32 kFbWarp = 0.04F;

static VfxState state_for(const BrfFile *file, const u8 *ds, const Pt *p, BpTexFn tex_gpu, void *user, bool *has_tex)
{
    VfxState st = vfx_state_default();
    u16 fl = brf_u16(ds);
    st.flags = 0;
    if (fl & 1) st.flags |= VFX_ZTEST;
    if (fl & 2) st.flags |= VFX_ZWRITE;
    u8 bs = ds[0x59], bd = ds[0x5a];
    // ref: nw4r::ef BlendMode { type (+0x58: 1 blend, 3 subtract), src, dst }: type 3 is GX_BM_SUBTRACT (dst - src, the factors unused): the hit sparks' dark
    // halo layers ("DarkFlash", 35 emitters); claim brawl.fx.subtract-blend
    st.blend = ds[0x58] == 3 ? VFX_BLEND_SUB : (bd == 1 && bs == 4) || (bs == 1 && bd == 1) ? VFX_BLEND_ADD : VFX_BLEND_ALPHA;
    st.cmp0 = ds[2] & 7, st.cmp1 = ds[3] & 7, st.op = ds[4] & 3, st.ref0 = p->acref[0], st.ref1 = p->acref[1];
    *has_tex = false;
    if ((fl & 0x10) && p->tex[0] >= 0 && tex_gpu) {
        st.tex = tex_gpu(user, p->texf[0] ? p->texf[0] : file, (u32)p->tex[0]);
        *has_tex = st.tex != 0;
        // a particle that samples the frame buffer (its first texture is the 16x16 placeholder "FB": the game copies the screen into it, a refraction
        // such as ef_common 82 DamageShien): the renderer's VFX_FB op. Texture 2 is the shape (its alpha), texture 3 the indirect warp.
        // ref: nw4r::ef DrawStrategyImpl::InitTev / SetupGP with an indirect stage (the draw setting's +0x84 matrix and +0x9c exponent), claim brawl.fx.fb-particles
        if (*has_tex && !strcmp((p->texf[0] ? p->texf[0] : file)->tex[p->tex[0]].name, "FB")) {
            u32 t2 = (fl & 0x20) && p->tex[1] >= 0 && tex_gpu ? tex_gpu(user, p->texf[1] ? p->texf[1] : file, (u32)p->tex[1]) : 0;
            u32 t3 = (fl & 0x40) && p->tex[2] >= 0 && tex_gpu ? tex_gpu(user, p->texf[2] ? p->texf[2] : file, (u32)p->tex[2]) : 0;
            // (a stripe (type 4) of this kind, Squirtle's Waterfall column TakinoboriMain, came out as a flat tinted rectangle with hard edges over the backdrop; the game's
            // frames show no such block, only the streaks of its other emitters: not drawn until the stripe's refraction is read; divergence brawl.squirtle.waterfall-fb)
            if (!t2 || !t3 || ds[0xa0] == 4 || SM_ENV_ONCE("SM_PTCL_NOFB")) *has_tex = false, st.tex = 0;
            else {
                st.tex = 0, st.tex2 = t2, st.tex3 = t3, st.flags |= VFX_FB;
                st.fb_k = brf_f32(ds + 0x84) * ldexpf(1.0F, (s8)ds[0x9c]) * kFbWarp;
            }
        }
        // a colour texture with no alpha of its own and a second texture: the second is the alpha (Samus's Charge Shot ball: C8 + I8)
        if (*has_tex && !(st.flags & VFX_FB) && (fl & 0x20) && p->tex[1] >= 0 && tex_gpu) {
            BrfTex *t0 = (BrfTex *)&(p->texf[0] ? p->texf[0] : file)->tex[p->tex[0]];
            if (!t0->opaque) {
                t0->opaque = 1;
                for (u32 i = 0; t0->rgba && i < (u32)t0->w * t0->h; i++)
                    if (t0->rgba[4 * i + 3] != 255) t0->opaque = 2;
            }
            u32 t2 = t0->opaque == 1 ? tex_gpu(user, p->texf[1] ? p->texf[1] : file, (u32)p->tex[1]) : 0;
            if (t2) st.tex2 = t2, st.flags |= VFX_MASK;
        }
        u8 wrap = (u8)(p->twrap & 15);
        if ((wrap & 3) == 2) st.flags |= VFX_MIRROR_S;
        if (((wrap >> 2) & 3) == 2) st.flags |= VFX_MIRROR_T;
        if ((wrap & 3) == 1 && ((wrap >> 2) & 3) == 1) st.flags |= VFX_REPEAT;
    }
    if (ds[5] >= 2 && !(st.flags & VFX_FB)) {
        bool fbtex = p->tex[0] >= 0 && !strcmp((p->texf[0] ? p->texf[0] : file)->tex[p->tex[0]].name, "FB");
        if (!fbtex) {
            st.flags &= (u8)~VFX_MASK;
            st.tex2 = 0;
            st.prog = VFX_PROG_TEV;
            tev_program(ds, &st);
            if ((fl & 0x20) && p->tex[1] >= 0 && tex_gpu) st.tex2 = tex_gpu(user, p->texf[1] ? p->texf[1] : file, (u32)p->tex[1]);
            u8 w2 = (u8)((p->twrap >> 4) & 15);
            st.tev_wrap2 = (u8)(((w2 & 3) == 3 ? 0 : w2 & 3) | (((w2 >> 2) & 3) == 3 ? 0 : (w2 >> 2) & 3) << 2);
        }
    }
    return st;
}

static void emit_quad(DrawCtx *c, const VfxState *st, const V3 corner[4], const Pt *p, bool has_tex, const u8 prim[4], const u8 env[4])
{
    static const f32 kUV[4][2] = { { 0, 1 }, { 0, 0 }, { 1, 0 }, { 1, 1 } };
    f32 pos[4][3], uv[4][2];
    u8 pr[4][4], en[4][4];
    TxM tm = tex_matrix(p, 0);
    for (int i = 0; i < 4; i++) {
        pos[i][0] = corner[i].x, pos[i][1] = corner[i].y, pos[i][2] = corner[i].z;
        if (has_tex) tex_uv(&tm, kUV[i][0], kUV[i][1], uv[i]);
        else uv[i][0] = kUV[i][0], uv[i][1] = kUV[i][1];
        memcpy(pr[i], prim, 4);
        memcpy(en[i], env, 4);
    }
    if (st->prog == VFX_PROG_TEV) {
        f32 uv2[4][2];
        TxM t2 = tex_matrix(p, 1);
        for (int i = 0; i < 4; i++) tex_uv(&t2, kUV[i][0], kUV[i][1], uv2[i]);
        vfx_dl_quad_tev(c->dl, st, pos, uv, uv2, (const u8(*)[4])c->tevcol);
        return;
    }
    if (st->flags & (VFX_FB | VFX_MASK)) {
        f32 uv2[4][2], uv3[4][2];
        TxM t2 = tex_matrix(p, 1), t3 = tex_matrix(p, 2);
        for (int i = 0; i < 4; i++) tex_uv(&t2, kUV[i][0], kUV[i][1], uv2[i]), tex_uv(&t3, kUV[i][0], kUV[i][1], uv3[i]);
        vfx_dl_quad3(c->dl, st, pos, uv, uv2, uv3, pr, en);
        return;
    }
    vfx_dl_quad(c->dl, st, pos, uv, pr, en);
}

static Mt cam_mtx(const VfxView *v)
{
    Mt m;
    memcpy(m.m, v->inv_view, sizeof m.m);
    return m;
}

static void rot_axes(const Pt *p, u8 axis, f32 rx, f32 ry, f32 rz, Mt *out)
{
    (void)p;
    switch (axis) {
    case 0: *out = mt_rotxyz(rx, 0, 0); break;
    case 1: *out = mt_rotxyz(0, ry, 0); break;
    case 2: *out = mt_rotxyz(0, 0, rz); break;
    default: *out = mt_rotxyz(rx, ry, rz); break;
    }
}

static void pt_rotation(const Pt *p, f32 r[3])
{
    for (int i = 0; i < 3; i++) r[i] = p->rot[i] + (p->rotoff[i] > 0 ? u8_rad(p->rotoff[i]) : 0.0F);
}

// SM_PTCL_SKIP=a,b: leave out the emitters whose name contains one of these; SM_PTCL_ONLY=a,b: draw only those; SM_PTCL_LOG=1: one line per
// drawn particle (bisecting a wrong-looking layer by emitter and texture name, effects-lessons "dust" / "ptcl").
static bool dbg_match(const char *list, const char *name)
{
    char buf[256];
    snprintf(buf, sizeof buf, "%s", list);
    for (char *t = strtok(buf, ","); t; t = strtok(NULL, ","))
        if (strstr(name, t)) return true;
    return false;
}

static bool dbg_skip(const char *name)
{
    static int init;
    static const char *skip, *only;
    if (!init) init = 1, skip = SM_ENV_ONCE("SM_PTCL_SKIP"), only = SM_ENV_ONCE("SM_PTCL_ONLY");
    if (skip && dbg_match(skip, name)) return true;
    if (only && !dbg_match(only, name)) return true;
    return false;
}

static void draw_particle(DrawCtx *c, s32 pi, const Pt *p, const Mt *pmg, const Mt *view, const Mt *cam, const Mt *pmv, V3 emitter_y_pm, V3 emitter_pos_pm,
                          const Pm *pm, const Pt *older)
{
    const BrfEmitter *r = &pm->file->em[pm->res];
    const u8 *ds = brf_draw(r);
    u16 dflags = brf_u16(ds);
    if (dbg_skip(r->name)) return;
    u8 ptype = ds[0xa0], assist = ds[0xa1], dir = ds[0xa2], axis = ds[0xa3];
    f32 sx = pt_size_x(p), sy = pt_size_y(p, dflags);
    if (sx < 1.1920929e-07F || sy < 1.1920929e-07F) return;
    bool has_tex;
    VfxState st = state_for(pm->file, ds, p, c->tex_gpu, c->user, &has_tex);
    if ((dflags & 0x10) && !has_tex) return;   // a texture we couldn't make
    u8 prim[4], env[4], fa = flicker(p, ds);
    tev_stage0(ds, p, prim, env, fa);
    if (st.prog == VFX_PROG_TEV) {   // the four colours as Draw_GetColor hands them to _SetupTevReg: the flicker scales each alpha
        for (int l = 0; l < 2; l++)
            for (int k = 0; k < 2; k++) {
                memcpy(c->tevcol[2 * l + k], p->col[l][k], 4);
                if (fa != 255) c->tevcol[2 * l + k][3] = (u8)((p->col[l][k][3] * fa + 128) >> 8);
            }
        if (!c->tevcol[0][3] && !c->tevcol[1][3] && !c->tevcol[2][3] && !c->tevcol[3][3]) return;
    } else if (prim[3] == 0 && env[3] == 0) return;
    if (SM_ENV_ONCE("SM_PTCL_TEVLOG") && p->tick <= 1) {   // dev: the draw setting's whole TEV program (stages, ops, colour inputs), once per particle
        fprintf(stderr, "ptcltev: %s ntev %u flags %04x blend %02x%02x%02x%02x cin %02x %02x %02x %02x %02x %02x %02x %02x ksel %u %u %u %u/%u %u %u %u", r->name, ds[5], dflags, ds[0x58], ds[0x59], ds[0x5a], ds[0x5b], ds[0x5c], ds[0x5d], ds[0x5e],
                ds[0x5f], ds[0x60], ds[0x61], ds[0x62], ds[0x63], ds[0x50], ds[0x51], ds[0x52], ds[0x53], ds[0x54], ds[0x55], ds[0x56], ds[0x57]);
        for (int q = 0; q < 4; q++)
            fprintf(stderr, " | s%d c %u %u %u %u op %u %u %u %u %u a %u %u %u %u op %u %u %u %u %u", q, ds[8 + 4 * q], ds[9 + 4 * q], ds[10 + 4 * q], ds[11 + 4 * q], ds[0x18 + 5 * q], ds[0x19 + 5 * q],
                    ds[0x1a + 5 * q], ds[0x1b + 5 * q], ds[0x1c + 5 * q], ds[0x2c + 4 * q], ds[0x2d + 4 * q], ds[0x2e + 4 * q], ds[0x2f + 4 * q], ds[0x3c + 5 * q], ds[0x3d + 5 * q], ds[0x3e + 5 * q],
                    ds[0x3f + 5 * q], ds[0x40 + 5 * q]);
        fprintf(stderr, " | col %u,%u,%u,%u %u,%u,%u,%u %u,%u,%u,%u %u,%u,%u,%u\n", p->col[0][0][0], p->col[0][0][1], p->col[0][0][2], p->col[0][0][3], p->col[0][1][0], p->col[0][1][1], p->col[0][1][2],
                p->col[0][1][3], p->col[1][0][0], p->col[1][0][1], p->col[1][0][2], p->col[1][0][3], p->col[1][1][0], p->col[1][1][1], p->col[1][1][2], p->col[1][1][3]);
    }
    if (SM_ENV_ONCE("SM_PTCL_LOG"))
        fprintf(stderr, "ptcl: %s t %u/%u seed %04x type %u/%u tex %s size %.2f,%.2f blend %u/%u cmp %u %u op %u ref %u %u prim %u,%u,%u,%u env %u,%u,%u,%u wrap %x rev %x ts %.2f,%.2f tt %.2f,%.2f rot %.2f\n", r->name, p->tick, p->life, p->seed, ptype, assist, p->tex[0] >= 0 ? (p->texf[0] ? p->texf[0] : pm->file)->tex[p->tex[0]].name : "-", sx, sy, ds[0x59],
                ds[0x5a], st.cmp0, st.cmp1, st.op, st.ref0, st.ref1, prim[0], prim[1], prim[2], prim[3], env[0], env[1], env[2], env[3], p->twrap & 15, p->trev, p->tscale[0][0], p->tscale[0][1], p->ttrans[0][0], p->ttrans[0][1], p->trot[0]);
    f32 rot[3];
    pt_rotation(p, rot);
    if (SM_ENV_ONCE("SM_PTCL_LOG"))
        fprintf(stderr, "ptclrot: %s rot %.3f %.3f %.3f manager x %.2f %.2f %.2f y %.2f %.2f %.2f z %.2f %.2f %.2f\n", r->name, (double)rot[0], (double)rot[1], (double)rot[2],
                (double)pmg->m[0][0], (double)pmg->m[1][0], (double)pmg->m[2][0], (double)pmg->m[0][1], (double)pmg->m[1][1], (double)pmg->m[2][1], (double)pmg->m[0][2],
                (double)pmg->m[1][2], (double)pmg->m[2][2]);
    f32 px = (f32)(s8)ds[0x9d] / 100.0F, py = (f32)(s8)ds[0x9e] / 100.0F;
    V3 pos = v3_(p->pos[0], p->pos[1], p->pos[2]);
    V3 corner[4];
    (void)pi;
    (void)view;
    if (ptype == 3 && assist != 2) {   // billboard (normal and Y: the camera-facing quad)
        V3 pv = mt_pt(pmg, pos);
        // PM scale
        f32 vx = v_len(mt_col(pmg, 0)), vy = v_len(mt_col(pmg, 1));
        V3 right = v3_(cam->m[0][0], cam->m[1][0], cam->m[2][0]), up = v3_(cam->m[0][1], cam->m[1][1], cam->m[2][1]);
        f32 cr = cosf(-rot[2]), sr = sinf(-rot[2]);
        f32 cr_sx = cr * sx, sr_sx = sr * sx, cr_sy = cr * sy, sr_sy = sr * sy;
        f32 exp0 = (px - cr_sx * px) - sr_sy * py, exp1 = (py + sr_sx * px) - cr_sy * py;
        V3 p0 = v_add(pv, v_add(v_scale(right, vx * exp0), v_scale(up, -vy * exp1)));
        V3 d0 = v_add(v_scale(right, vx * (cr_sx - sr_sy)), v_scale(up, vy * (sr_sx + cr_sy)));
        V3 d1 = v_add(v_scale(right, vx * (cr_sx + sr_sy)), v_scale(up, vy * (sr_sx - cr_sy)));
        corner[0] = v_sub(p0, d0), corner[1] = v_sub(p0, d1), corner[2] = v_add(p0, d0), corner[3] = v_add(p0, d1);
        emit_quad(c, &st, corner, p, has_tex, prim, env);
        return;
    }
    // the direction particles are aligned with ("ahead", in the manager's space)
    V3 ahead = v3_(0, 1, 0);
    V3 vel_dir = v3_(p->pos[0] - p->ppos[0], p->pos[1] - p->ppos[1], p->pos[2] - p->ppos[2]);
    switch (dir) {
    case 0:
        if (v_norm(&vel_dir)) ahead = vel_dir;
        else ahead = emitter_y_pm;
        break;
    case 1: {
        V3 d = v_sub(pos, emitter_pos_pm);
        ahead = v_norm(&d) ? d : emitter_y_pm;
        break;
    }
    case 2: ahead = emitter_y_pm; break;
    case 3: case 6: {
        V3 d = older ? v_sub(v3_(older->pos[0], older->pos[1], older->pos[2]), pos) : v_sub(pos, emitter_pos_pm);
        ahead = v_norm(&d) ? d : emitter_y_pm;
        break;
    }
    case 5: ahead = v3_(0, 1, 0); {
        Mt inv = mt_inv(pmg);
        mt_notrans(&inv);
        V3 w = mt_dir(&inv, v3_(0, 1, 0));
        if (v_norm(&w)) ahead = w;
        break;
    }
    default: ahead = emitter_y_pm; break;
    }
    (void)pmv;
    if (ptype == 3 && assist == 2) {   // directional billboard: the screen-projected direction
        Mt vp = mt_mul(view, pmg);
        V3 a = mt_dir(&vp, ahead);
        f32 l = sqrtf(a.x * a.x + a.y * a.y);
        f32 dx = 0, dy = 1;
        if (l > 1.1920929e-07F) dx = a.x / l, dy = a.y / l;
        V3 pv = mt_pt(&vp, pos);
        f32 vx = v_len(mt_col(&vp, 0)), vy = v_len(mt_col(&vp, 1));
        f32 f21 = 1.0F;
        if (ds[0xa4]) {
            f32 sp = v_len(vel_dir);
            f21 = 1.0F + 0.5F * sp / sy;
        }
        // width along the perpendicular of the projected direction, length along it
        V3 e0 = v3_(dy * vx * sx, -dx * vx * sx, 0), e1 = v3_(dx * vy * sy * f21, dy * vy * sy * f21, 0);
        V3 shift = v3_(-(dx * vy) * sy * (px * 0 + py), 0, 0);
        (void)shift;
        V3 pc = v3_(pv.x - dy * vx * sx * px - dx * vy * sy * f21 * py, pv.y + dx * vx * sx * px - dy * vy * sy * f21 * py, pv.z);
        V3 q[4] = { v_sub(v_sub(pc, e0), e1), v_add(v_sub(pc, e0), e1), v_add(v_add(pc, e0), e1), v_sub(v_add(pc, e0), e1) };
        // (e0 is the width, e1 the length: the texture's v runs along the length)
        for (int i = 0; i < 4; i++) {
            V3 w = mt_pt(cam, q[i]);
            corner[i] = w;
        }
        emit_quad(c, &st, corner, p, has_tex, prim, env);
        return;
    }
    if (ptype == 4) {
        bool bb = (ds[0xa6] & 3) == 1;
        Mt rm;
        rot_axes(p, axis, rot[0], rot[1], rot[2], &rm);
        f32 f21 = 1.0F;
        if (ds[0xa4]) f21 = 1.0F + 0.5F * v_len(vel_dir) / sy;
        if (bb) {   // directional pivot: the quad's width faces the screen
            Mt vp = mt_mul(view, pmg);
            V3 a = mt_dir(&vp, ahead);
            V3 yv = a;
            v_norm(&yv);
            V3 xv = v3_(a.y, -a.x, 0.0F);
            V3 zv;
            if (v_norm(&xv)) {
                zv = v3_(-a.x * a.z, -a.y * a.z, a.x * a.x + a.y * a.y);
            } else {
                xv = v_cross(a, v3_(p->prev_axis[0] > 1.0F ? 1.0F : p->prev_axis[0], p->prev_axis[1], p->prev_axis[2]));
                if (!v_norm(&xv)) xv = v3_(1, 0, 0);
                zv = v_cross(xv, a);
            }
            v_norm(&zv);
            V3 sc = v3_(v_len(mt_col(&vp, 0)), v_len(mt_col(&vp, 1)), v_len(mt_col(&vp, 2)));
            V3 pv = mt_pt(&vp, pos);
            V3 lx = mt_dir(&rm, v3_(sx, 0, 0)), ly = mt_dir(&rm, v3_(0, sy * f21, 0));
            V3 off = v3_(-px * sx, -py * sy * f21, 0);
            V3 offr = mt_dir(&rm, off);
            V3 q[4];
            f32 sgn[4][2] = { { -1, -1 }, { -1, 1 }, { 1, 1 }, { 1, -1 } };
            for (int i = 0; i < 4; i++) {
                V3 loc = v_add(v_add(v_scale(lx, sgn[i][0]), v_scale(ly, sgn[i][1])), offr);
                V3 vv = v_add(v_add(v_scale(xv, loc.x * sc.x), v_scale(yv, loc.y * sc.y)), v_scale(zv, loc.z * sc.z));
                q[i] = v_add(pv, vv);
                corner[i] = mt_pt(cam, q[i]);
            }
            emit_quad(c, &st, corner, p, has_tex, prim, env);
            return;
        }
        // flat directional quad: Y along ahead, the previous axis keeps the width direction steady. A new particle's previous axis is the
        // emitter's y axis in the manager's space; where ahead runs along it, z is the emitter's z axis. Before, a new particle took x
        // (or y) instead of the emitter's y: Poke Ball shards flying out level stood up as fins where the game's lie flat.
        // ref: nw4r::ef DrawDirectionalStrategy::DrawDirectional (0x80178870: 0x80178a4c..0x80178aec, the emitter's matrix in the
        // manager's space, its y column into a particle's +0xcc while that is still 2, its normalised z column the fallback); claim brawl.fx.dir-prev-axis
        V3 prev = v3_(p->prev_axis[0], p->prev_axis[1], p->prev_axis[2]);
        if (prev.x > 1.0F) prev = emitter_y_pm;
        V3 zax = v_cross(prev, ahead);
        if (!v_norm(&zax)) zax = c->emitter_z;
        V3 xax = v_cross(ahead, zax);
        // remember the width axis for the next frame: the game's draw writes it once a frame; ours draws as often as the screen asks (a
        // paused match's frames, a faster display), so the particle's next step takes it (next_axis) and every draw between draws the same
        Pt *wp = (Pt *)p;
        wp->next_axis[0] = xax.x, wp->next_axis[1] = xax.y, wp->next_axis[2] = xax.z, wp->has_next = true;
        bool xz = ds[0xa5] != 0;
        V3 lx = mt_dir(&rm, v3_(sx, 0, 0)), ly = mt_dir(&rm, v3_(0, sy * f21, 0));
        f32 sgn[4][2] = { { -1, -1 }, { -1, 1 }, { 1, 1 }, { 1, -1 } };
        for (int i = 0; i < 4; i++) {
            V3 loc = v_add(v_scale(lx, sgn[i][0]), v_scale(ly, sgn[i][1]));
            loc.x -= px * sx, loc.y -= py * sy * f21;
            V3 w;
            if (!xz) w = v_add(v_add(v_scale(xax, loc.x), v_scale(ahead, loc.y)), v_scale(zax, loc.z));
            else w = v_add(v_add(v_scale(xax, loc.x), v_scale(zax, loc.y)), v_scale(ahead, loc.z));
            corner[i] = mt_pt(pmg, v_add(pos, w));
        }
        emit_quad(c, &st, corner, p, has_tex, prim, env);
        if (assist == 1) {   // crossed: a second quad
            for (int i = 0; i < 4; i++) {
                V3 loc = v_add(v_scale(lx, sgn[i][0]), v_scale(ly, sgn[i][1]));
                V3 w = v_add(v_add(v_scale(zax, loc.x), v_scale(ahead, loc.y)), v_scale(xax, loc.z));
                corner[i] = mt_pt(pmg, v_add(pos, w));
            }
            emit_quad(c, &st, corner, p, has_tex, prim, env);
        }
        return;
    }
    // free quad (and any other type): a quad rotated in the manager's space
    Mt rm;
    rot_axes(p, 3, rot[0], rot[1], rot[2], &rm);
    f32 sgn[4][2] = { { -1, -1 }, { -1, 1 }, { 1, 1 }, { 1, -1 } };
    for (int i = 0; i < 4; i++) {
        V3 loc = v3_(sgn[i][0] * sx - px * sx, sgn[i][1] * sy - py * sy, 0);
        V3 w = mt_dir(&rm, loc);
        corner[i] = mt_pt(pmg, v_add(pos, w));
    }
    emit_quad(c, &st, corner, p, has_tex, prim, env);
    if (assist == 1) {
        for (int i = 0; i < 4; i++) {
            V3 loc = v3_(0, sgn[i][1] * sy, sgn[i][0] * sx);
            V3 w = mt_dir(&rm, loc);
            corner[i] = mt_pt(pmg, v_add(pos, w));
        }
        emit_quad(c, &st, corner, p, has_tex, prim, env);
    }
}

void bp_draw(BpSys *s, const VfxView *view, VfxDrawList *dl, BpTexFn tex_gpu, void *user)
{
    DrawCtx c = { s, view, dl, tex_gpu, user };
    if (SM_ENV_ONCE("SM_PTCL_LOG")) fprintf(stderr, "ptcl: --- frame\n");
    Mt cam = cam_mtx(view), vm;
    memcpy(vm.m, view->view, sizeof vm.m);
    for (s32 f = 0; f < BP_FX; f++) {
        if (!s->fx[f].used || s->fx[f].hidden) continue;
        s32 order[BP_PM];
        u32 n = 0;
        for (s32 i = 0; i < BP_PM; i++)
            if (s->pm[i].used && s->em[s->pm[i].em].fx == f && s->pm[i].head >= 0) order[n++] = i;
        // by weight, then creation
        for (u32 a = 1; a < n; a++) {
            s32 k = order[a];
            u32 b = a;
            while (b > 0 && (s->pm[order[b - 1]].weight > s->pm[k].weight ||
                             (s->pm[order[b - 1]].weight == s->pm[k].weight && s->pm[order[b - 1]].serial > s->pm[k].serial))) {
                order[b] = order[b - 1];
                b--;
            }
            order[b] = k;
        }
        for (u32 a = 0; a < n; a++) {
            s32 pi = order[a];
            Pm *pm = &s->pm[pi];
            Em *em = &s->em[pm->em];
            const BrfEmitter *r = &pm->file->em[pm->res];
            const u8 *ds = brf_draw(r);
            u16 dfl = brf_u16(ds);
            if ((dfl & 0x400) || (em->com_flags & CF_HIDE)) continue;
            Mt pmg = pm_global(s, pi);
            Mt pminv = mt_inv(&pmg);
            Mt eg = em_global(s, pm->em);
            V3 ey = mt_dir(&pminv, mt_col(&eg, 1));
            c.emitter_z = mt_dir(&pminv, mt_col(&eg, 2));
            if (!v_norm(&c.emitter_z)) c.emitter_z = v3_(0, 0, 1);
            if (!v_norm(&ey)) ey = v3_(0, 1, 0);
            V3 ep = mt_pt(&pminv, v3_(eg.m[0][3], eg.m[1][3], eg.m[2][3]));
            Mt pmv = mt_mul(&vm, &pmg);
            if (dfl & 0x800) {   // youngest first
                for (s32 ti = pm->tail; ti >= 0; ti = s->pt[ti].prev) draw_particle(&c, pi, &s->pt[ti], &pmg, &vm, &cam, &pmv, ey, ep, pm, s->pt[ti].prev >= 0 ? &s->pt[s->pt[ti].prev] : NULL);
            } else {
                for (s32 ti = pm->head; ti >= 0; ti = s->pt[ti].next) draw_particle(&c, pi, &s->pt[ti], &pmg, &vm, &cam, &pmv, ey, ep, pm, s->pt[ti].next >= 0 ? &s->pt[s->pt[ti].next] : NULL);
            }
        }
    }
}
