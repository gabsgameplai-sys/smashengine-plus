// melee_math.c — see melee_math.h.
#include "melee_math.h"

#include <string.h>

static inline u32 fbits(f32 f) { u32 u; memcpy(&u, &f, 4); return u; }
static inline f32 bitsf(u32 u) { f32 f; memcpy(&f, &u, 4); return f; }

// ref: melee src/MSL/math_data.c
static const f32 kQuadrant[8] = { 0, 1, 1, 0, 0, -1, -1, 0 };
static const f32 kPoly[10] = {
    0.0000035287617F, 0.0000003089747F, -0.0003259365F, -0.00003657235F, 0.015854323F,
    0.0024903931F,    -0.30842513F,     -0.08074551F,   1.0F,            0.7853982F,
};
// ref: melee src/MSL/trigf.c tmp_float (4/π - 1 split in four parts)
static const f32 kFourOverPiM1[4] = { 0.25F, 0.0232393741608F, 1.70555722434e-7F, 1.86736494323e-11F };
#define EPSILON 3.45266983e-4F

// The game's (int) of a float: PowerPC fctiwz, which truncates and saturates (a NaN gives INT_MIN). C leaves an out-of-range
// conversion undefined (arm64 saturates with NaN 0, x86 gives INT_MIN for both signs): spelled out, so an argument past
// ±1.37e9 (|z| ≥ 2^31; no real angle) gives every platform the console's quadrant. Claim melee.math.trig-fctiwz.
static s32 ppc_fctiwz(f32 v)
{
    if (!(v == v) || v < -2147483648.0F) return (s32)0x80000000u;
    if (v >= 2147483648.0F) return 0x7FFFFFFF;
    return (s32)v;
}

// y = x·4/π − 2n, in units of π/4; n = the nearest even quadrant.
static f32 reduce(f32 x, s32 *quadrant)
{
    f32 z = (2.0F / (f32)MELEE_PI) * x;
    s32 n = (fbits(x) & 0x80000000u) ? ppc_fctiwz(z - 0.5F) : ppc_fctiwz(z + 0.5F);
    // n * 2 in 32 bits as the game's slwi wraps it (only past the saturation above)
    f32 y = x - (f32)(s32)((u32)n << 1) + kFourOverPiM1[0] * x + kFourOverPiM1[1] * x + kFourOverPiM1[2] * x +
            kFourOverPiM1[3] * x;
    *quadrant = n & 3;
    return y;
}

static f32 poly_even(f32 ysq)
{
    return (((kPoly[0] * ysq + kPoly[2]) * ysq + kPoly[4]) * ysq + kPoly[6]) * ysq + kPoly[8];
}

static f32 poly_odd(f32 ysq, f32 y)
{
    return ((((kPoly[1] * ysq + kPoly[3]) * ysq + kPoly[5]) * ysq + kPoly[7]) * ysq + kPoly[9]) * y;
}

// ref: melee src/MSL/trigf.c:sinf
f32 melee_sinf(f32 x)
{
    s32 n;
    f32 y = reduce(x, &n);
    if (sm_absf(y) < EPSILON) {
        n <<= 1;
        return kQuadrant[n] + (kQuadrant[n + 1] * y * kPoly[9]);
    }
    f32 ysq = y * y;
    if (n & 1) {
        n <<= 1;
        return poly_even(ysq) * kQuadrant[n];
    }
    n <<= 1;
    return poly_odd(ysq, y) * kQuadrant[n + 1];
}

// ref: melee src/MSL/trigf.c:cosf
f32 melee_cosf(f32 x)
{
    s32 n;
    f32 y = reduce(x, &n);
    if (sm_absf(y) < EPSILON) {
        n <<= 1;
        return kQuadrant[n + 1] - y * kQuadrant[n];
    }
    f32 ysq = y * y;
    if (n & 1) {
        n <<= 1;
        return -poly_odd(ysq, y) * kQuadrant[n];
    }
    n <<= 1;
    return poly_even(ysq) * kQuadrant[n + 1];
}

// ref: melee src/melee/lb/lbtrigf.c atanf_lookup (read with an offset of -1..4)
static const f32 kAtan[46] = {
    1.0F, -0.3333333134651184F, 0.1999988704919815F, -0.14281649887561798F, 0.11041180044412613F,
    -0.08459755778312683F, 0.04714243486523628F, 6.828420162200928F, 3.239828109741211F, 2.0F,
    1.4464620351791382F, 1.1715729236602783F, 1.039566159248352F, 7.1350000325764995e-06F,
    8.200000252145401e-07F, 0.0F, 6.299999881775875e-07F, 0.0F, 0.0F, 0.0F, 0.3926900029182434F,
    0.5890486240386963F, 0.7853981256484985F, 0.9817469716072083F, 1.1780970096588135F,
    1.3744460344314575F, 0.0F, 9.081698408408556e-06F, 2.3000000126671694e-08F, 6.30000016599297e-08F,
    7.040000014058023e-07F, 2.499999993688107e-07F, 7.900000014160469e-07F, 2.414212942123413F,
    1.4966057538986206F, 1.0F, 0.6681786179542542F, 0.4142135679721832F, 0.1989123672246933F,
    5.620000251838064e-07F, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F,
};

// ref: melee src/melee/lb/lbtrigf.c:atanf (the __MWERKS__ version). Its two __fnmsubs are
// written unfused here.
f32 melee_atanf(f32 x)
{
    const f32 silver = 2.4142136573791504F, silver_conj = 0.4142135679721832F;
    s32 idx = -1;
    bool big = false;
    u32 sign = fbits(x) & 0x80000000u;
    x = bitsf(fbits(x) & ~0x80000000u);
    u32 xb = fbits(x);
    f32 r;
    if (x >= silver) {
        big = true;
        r = 1.0F / x;
    } else if (silver_conj < x) {
        idx = 0;
        switch (xb & 0x7F800000u) {
        case 0x3F000000u:
            if (!((s32)xb < 0x3F08D5B9)) idx = 1;
            if (!((s32)xb < 0x3F521801)) idx += 1;
            break;
        case 0x3F800000u:
            idx = 2;
            if (!((s32)xb < 0x3F9BF7EC)) idx = 3;
            if (!((s32)xb < 0x3FEF789E)) idx += 1;
            break;
        case 0x40000000u:
            idx = 4;
            break;
        default:
            break;
        }
        f32 o39 = kAtan[idx + 39], o33 = kAtan[idx + 33];
        r = 1.0F / (o33 + (x + o39));
        r = (o33 - r * kAtan[idx + 7]) + (o39 - r * kAtan[idx + 13]);
    } else {
        r = x;
    }
    f32 rs = r * r;
    r = r * rs * (rs * (rs * (rs * (rs * (rs * kAtan[6] + kAtan[5]) + kAtan[4]) + kAtan[3]) + kAtan[2]) + kAtan[1]) + r;
    r += kAtan[idx + 27];
    r += kAtan[idx + 20];
    if (big) {
        r -= (f32)MELEE_PI_2;
        return sign ? r : -r;
    }
    return bitsf(fbits(r) | sign);
}

// ref: melee src/melee/lb/lbtrigf.c:atan2f
f32 melee_atan2f(f32 y, f32 x)
{
    u32 sx = fbits(x) & 0x80000000u, sy = fbits(y) & 0x80000000u;
    if (sx == sy) {
        if (sx) return x == -0.0F ? (f32)-MELEE_PI_2 : melee_atanf(y / x) - (f32)MELEE_PI;
        return x != 0.0F ? melee_atanf(y / x) : (f32)MELEE_PI_2;
    }
    if (x < 0.0F) return (f32)MELEE_PI + melee_atanf(y / x);
    if (x != 0.0F) return melee_atanf(y / x);
    return bitsf(sy + 0x3FC90FDBu);
}

// ref: melee src/melee/lb/lbtrigf.c:acosf. The game's 1/√ is frsqrte plus three Newton steps;
// the correctly rounded one is used here.
f32 melee_acosf(f32 x)
{
    f32 r = 1.0F - x * x;
    if (r > 0.0F) r = 1.0F / sm_sqrtf(r);
    else if (r != 0.0F) r = bitsf(0x7FC00000u);
    else r = bitsf(0x7F800000u);
    return (f32)MELEE_PI_2 - melee_atanf(x * r);
}
