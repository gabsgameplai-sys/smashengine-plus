// ult_math.c — see ult_math.h.
#include "ult_math.h"

void ult_sincos(f32 x, f32 *s, f32 *c)
{
    f32 k = x * 0.636619772367581343F;
    if (!(k < 8388608.0F && k > -8388608.0F)) k = 0.0F;
    s32 q = (s32)(k + (k >= 0.0F ? 0.5F : -0.5F));
    f32 r = (x - ((f32)q * 1.57079625129699707F)) - ((f32)q * 7.54978995489188216e-8F);
    f32 r2 = r * r;
    f32 sr = r + ((r * r2) * (-1.66666667e-1F + (r2 * (8.33333333e-3F + (r2 * (-1.98412698e-4F + (r2 * 2.75573192e-6F)))))));
    f32 cr = 1.0F + (r2 * (-0.5F + (r2 * (4.16666667e-2F + (r2 * (-1.38888889e-3F + (r2 * 2.48015873e-5F)))))));
    switch (q & 3) {
    case 0: *s = sr, *c = cr; break;
    case 1: *s = cr, *c = -sr; break;
    case 2: *s = -sr, *c = -cr; break;
    default: *s = -cr, *c = sr; break;
    }
}

// atan on [0, 1] (t = min/max): the Cephes single-precision reduction around tan(pi/8) and its
// polynomial.
static f32 atan01(f32 t)
{
    f32 y = 0.0F;
    if (t > 0.414213562373095F) {   // tan(pi/8)
        t = (t - 1.0F) / (t + 1.0F);
        y = 0.785398163397448F;
    }
    f32 z = t * t;
    return y + (((((8.05374449538e-2F * z) - 1.38776856032e-1F) * z + 1.99777106478e-1F) * z - 3.33329491539e-1F) * z * t + t);
}

f32 ult_atan2(f32 y, f32 x)
{
    if (x == 0.0F && y == 0.0F) return 0.0F;
    f32 ax = x < 0.0F ? -x : x, ay = y < 0.0F ? -y : y;
    f32 a = ay <= ax ? atan01(ay / ax) : (ULT_PI * 0.5F) - atan01(ax / ay);
    if (x < 0.0F) a = ULT_PI - a;
    return y < 0.0F ? -a : a;
}
