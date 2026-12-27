// charge_shake.c — the held smash's drawn shake (ult_bodyfx.c ult_charge_shake, claim ult.vfx.charge-shake): none on the hold's first frame and from
// the charge's max on, the same offsets for the same tick and port, and the fitted size per frame (about 0.45 rms early, 0.1 .. 0.2 mid-charge,
// about 0.5 near the max; mv_cstick_hold_mario).
#include "../ult_bodyfx.c"   // (presentation code, in ultimaterender: the one function is tested on its own)

#include <math.h>
#include <stdio.h>

static int fails;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static double rms_over(u32 f0, u32 f1)
{
    double s = 0.0;
    int n = 0;
    for (u64 tick = 1000; tick < 1400; tick++)
        for (u32 f = f0; f <= f1; f++) {
            f32 o[2];
            if (!ult_charge_shake(f, 60.0F, tick * 61u + f, 0, o)) continue;
            s += (double)o[0] * o[0] + (double)o[1] * o[1];
            n += 2;
        }
    return n ? sqrt(s / n) : 0.0;
}

int main(void)
{
    f32 a[2], b[2];
    CHECK(!ult_charge_shake(0, 60.0F, 500, 0, a));    // the hold's first frame
    CHECK(!ult_charge_shake(60, 60.0F, 500, 0, a));   // the charge's max: still from here on
    CHECK(!ult_charge_shake(130, 60.0F, 500, 0, a));
    CHECK(!ult_charge_shake(5, 0.0F, 500, 0, a));     // no hold length: nothing
    CHECK(ult_charge_shake(5, 60.0F, 500, 1, a) && ult_charge_shake(5, 60.0F, 500, 1, b) && a[0] == b[0] && a[1] == b[1]);   // deterministic
    CHECK(ult_charge_shake(5, 60.0F, 501, 1, b) && (a[0] != b[0] || a[1] != b[1]));                                          // a new vector each tick
    double early = rms_over(1, 8), mid = rms_over(10, 30), late = rms_over(50, 59);
    CHECK(early > 0.35 && early < 0.55);
    CHECK(mid > 0.08 && mid < 0.25);
    CHECK(late > 0.35 && late < 0.6);
    for (u32 f = 1; f < 60; f++)   // never past the fitted bound
        for (u64 t = 0; t < 50; t++)
            if (ult_charge_shake(f, 60.0F, t, 2, a)) CHECK(fabsf(a[0]) <= 0.9F && fabsf(a[1]) <= 0.9F);
    if (!fails) printf("charge_shake: ok\n");
    return fails ? 1 : 0;
}
