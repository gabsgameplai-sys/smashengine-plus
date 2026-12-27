// The cinematic's song on the picture's clock (app/cinesync.h): steady under the jitter a healthy game has, back on time after a stall.
#include <stdio.h>

#include "../cinesync.h"

static int fails;
#define CHECK(c) do { if (!(c)) printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c), fails++; } while (0)

// `hz` frames a second for `secs`; the picture's clock in whole 1/60 s ticks, the queue's reading off by up to a device block; the picture loses `stall`
// seconds against the song at 2 s. Reports the largest speed change, the jumps and the true error at the end.
static void run(f64 hz, f64 secs, f64 start_err, f64 stall, f64 *bend, s32 *jumps, f64 *end)
{
    CineSync c = { 0 };
    f64 song = -start_err, t = 0.0;
    u32 r = 12345u;
    *bend = 0.0, *jumps = 0;
    const f64 dt = 1.0 / hz;
    for (; t < secs; t += dt) {
        const f64 pic = t - (t > 2.0 ? stall : 0.0);
        const f64 tick = (f64)(s64)(pic * 60.0) / 60.0;
        r = r * 1664525u + 1013904223u;
        const f64 block = ((f64)(r >> 16) / 65535.0 - 0.5) * 0.021;
        bool jump;
        const f32 v = cinesync_step(&c, tick + block - song, dt, &jump);
        if (jump) song = pic, (*jumps)++;
        const f64 b = v > 1.0F ? v - 1.0F : 1.0F - v;
        if (b > *bend) *bend = b;
        song += dt * (f64)v;
        *end = pic + dt - song;
    }
}

int main(void)
{
    f64 bend, end;
    s32 jumps;
    const f64 rates[] = { 60.0, 120.0, 144.0, 37.0 };
    for (u32 i = 0; i < 4; i++) {
        run(rates[i], 33.0, 0.0, 0.0, &bend, &jumps, &end);   // a healthy cinematic: never bent, never moved
        CHECK(bend == 0.0 && jumps == 0);
        CHECK(end < 0.03 && end > -0.03);
        run(rates[i], 33.0, 0.0, 0.08, &bend, &jumps, &end);   // 80 ms lost: slid back, at most 1 %
        CHECK(jumps == 0 && bend > 0.0 && bend <= 0.0101);
        CHECK(end < 0.035 && end > -0.035);
        run(rates[i], 33.0, 0.0, 1.5, &bend, &jumps, &end);   // a pause: one jump
        CHECK(jumps == 1 && end < 0.035 && end > -0.035);
    }
    printf("cinesync: %s\n", fails ? "FAILED" : "ok");
    return fails != 0;
}
