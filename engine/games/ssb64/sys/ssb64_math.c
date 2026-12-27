// ssb64_math.c
// decomp: src/libultra/gu/sinf.c, src/libultra/gu/cosf.c, src/sys/utils.c, src/lb/lbcommon.c
#include "ssb64_math.h"

#include <string.h>

// --- libultra (guint.h) ---

#define ROUND(d) (int)(((d) >= 0.0) ? ((d) + 0.5) : ((d) - 0.5))

// libultra's constants (sinf.c/cosf.c, given there as {hi, lo} words), as exact hex literals.
static const f64 sP[5] = { 0x1.0000000000000p+0, -0x1.55554bc83656dp-3, 0x1.110ed3804c2a0p-7,
                           -0x1.9f6ffeea56814p-13, 0x1.5dbdf0e314bfep-19 };
static const f64 sRpi = 0x1.45f306dc9c883p-2;
static const f64 sPihi = 0x1.921fb50000000p+1;
static const f64 sPilo = 0x1.110b4611a6263p-25;

static f32 qnan_f(void)
{
    u32 bits = 0x7fbfffffu; // __libm_qnan_f on IRIX/libultra
    f32 f;
    memcpy(&f, &bits, 4);
    return f;
}

f32 __sinf(f32 x)
{
    f64 dx, xsq, poly, dn, result;
    int n, ix, xpt;

    memcpy(&ix, &x, 4);
    xpt = (ix >> 22) & 0x1ff;

    if (xpt < 0xff) {
        dx = x;
        if (xpt >= 0xe6) {
            xsq = dx * dx;
            poly = ((sP[4] * xsq + sP[3]) * xsq + sP[2]) * xsq + sP[1];
            result = dx + (dx * xsq) * poly;
            return (f32)result;
        }
        return x;
    }
    if (xpt < 0x136) {
        dx = x;
        dn = dx * sRpi;
        n = ROUND(dn);
        dn = n;
        dx = dx - dn * sPihi;
        dx = dx - dn * sPilo;
        xsq = dx * dx;
        poly = ((sP[4] * xsq + sP[3]) * xsq + sP[2]) * xsq + sP[1];
        result = dx + (dx * xsq) * poly;
        if ((n & 1) == 0) return (f32)result;
        return -(f32)result;
    }
    if (x != x) return qnan_f();
    return 0.0F;
}

f32 __cosf(f32 x)
{
    f32 absx;
    f64 dx, xsq, poly, dn, result;
    int n, ix, xpt;

    memcpy(&ix, &x, 4);
    xpt = (ix >> 22) & 0x1ff;

    if (xpt < 0x136) {
        absx = (x > 0) ? x : -x;
        dx = absx;
        dn = dx * sRpi + 0.5;
        n = ROUND(dn);
        dn = n;
        dn -= 0.5;
        dx = dx - dn * sPihi;
        dx = dx - dn * sPilo;
        xsq = dx * dx;
        poly = ((sP[4] * xsq + sP[3]) * xsq + sP[2]) * xsq + sP[1];
        result = dx + (dx * xsq) * poly;
        if ((n & 1) == 0) return (f32)result;
        return -(f32)result;
    }
    if (x != x) return qnan_f();
    return 0.0F;
}

// --- src/sys/utils.c ---

// Linear Congruential Generator based on values from Microsoft Visual/Quick C/C++

f32 syUtilsArcTan(f32 div)
{
    f32 calc_div;
    f32 result;
    s32 type;

    if (div == 0.0F) return 0.0F;
    else if (div > 1.0F) { div = 1.0F / div; type = 1; }
    else if (div < -1.0F) { div = 1.0F / div; type = 2; }
    else type = 0;

    calc_div = div * div;

    result =
        (calc_div
             / (calc_div
                    / (calc_div
                           / (calc_div
                                  / (calc_div / ((calc_div / -0.10810675F) + -44.57192F) + -0.1619081F)
                              + -15.774018F)
                       + -0.55556977F)
                + -3.000003F)
         + 1)
        * div;

    switch (type) {
    case 1: return M_DTOR_F(90) - result;
    case 2: return M_DTOR_F(-90) - result;
    default: return result;
    }
}

f32 syUtilsArcTan2(f32 y, f32 x)
{
    f32 div;
    s32 sign;

    if (x > 0.0F) {
        return syUtilsArcTan(y / x);
    } else if (x < 0.0F) {
        div = y / x;
        sign = ((y < 0.0F) ? -1 : 1);
        return (M_PI_F - syUtilsArcTan(ABSF(div))) * sign;
    } else if (y != 0.0F) {
        return ((y < 0.0F) ? -1 : 1) * (M_PI_F / 2.0F);
    } else return 0.0F;
}

f32 syUtilsArcSin(f32 x)
{
    if (x > 0.99999F) return M_PI_F / 2.0F;
    else if (x < -0.99999F) return -(M_PI_F / 2.0F);
    else return syUtilsArcTan(x / ssb64_sqrtf(1.0F - SQUARE(x)));
}

f32 syUtilsArcCos(f32 x)
{
    if (x > 0.99999F) return 0.0F;
    else if (x < -0.99999f) return M_PI_F;
    else return (M_PI_F / 2.0F) - syUtilsArcTan(x / ssb64_sqrtf(1.0F - SQUARE(x)));
}

// The LCG wraps in 32 bits on the N64. Signed overflow is UB in C, so step in u32.
// The game keeps the seed in a global (sSYUtilsRandomSeed); here the caller owns it, so no
// RNG state lives outside the World (ARCHITECTURE §2.1, §4.6).
static s32 rand_step(s32 *seed)
{
    s32 step = (s32)((u32)*seed * 214013u + 2531011u);
    *seed = step;
    return step;
}

// 0x80018910
u16 syUtilsRandUShort(s32 *seed)
{
    return (u16)(rand_step(seed) >> 16);
}


// --- src/lb/lbcommon.c ---

static const f32 dLBCommonSinLookup[] = {
#include "lbsintable.inc"
};

// 0x800C7840
f32 lbCommonSin(f32 angle)
{
    u16 index = ((s32)(angle * 651.8986206F)) & 0xFFF;
    f32 sin;

    if (index & 0x400) sin = dLBCommonSinLookup[0x3FF - (index & 0x3FF)];
    else sin = dLBCommonSinLookup[index & 0x3FF];

    return (index & 0x800) ? -sin : sin;
}

// 0x800C78B8
f32 lbCommonCos(f32 angle)
{
    u16 index = ((s32)((angle + F_CST_DTOR32(90.0F)) * 651.8986206F)) & 0xFFF;
    f32 cos;

    if (index & 0x400) cos = dLBCommonSinLookup[0x3FF - (index & 0x3FF)];
    else cos = dLBCommonSinLookup[index & 0x3FF];

    return (index & 0x800) ? -cos : cos;
}
