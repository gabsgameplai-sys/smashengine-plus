// app_tvfx — the bad-signal TV look's parameters (css/tvfx.h): clean at amount 0, choppy and shifted at 1, a pure function of its inputs.
// Local presentation only: nothing here is sim or wire.
#include <stdio.h>
#include <string.h>

#include "tvfx.h"

static int s_fail;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); s_fail++; } } while (0)

int main(void)
{
    TvFx a, b;
    tvfx_at(&a, 0.0F, 12.345, 1u);
    f32 sum = 0.0F;
    for (int k = 0; k < TVFX_BANDS; k++) sum += (a.shift[k] < 0 ? -a.shift[k] : a.shift[k]) + (a.shade[k] < 0 ? -a.shade[k] : a.shade[k]);
    CHECK(sum == 0.0F && a.roll == 0.0F && a.noise == 0.0F && a.scan == 0.0F && a.bar_a == 0.0F && a.quiet == 0.0F, "amount 0: clean");
    tvfx_at(&b, 0.0F, 12.345 + 1.0 / 60.0, 1u);
    CHECK(a.frame != b.frame, "amount 0: a new picture every frame");

    tvfx_at(&a, 1.0F, 3.0, 7u);
    tvfx_at(&b, 1.0F, 3.0, 7u);
    CHECK(!memcmp(&a, &b, sizeof a), "a pure function of its inputs");
    CHECK(a.noise > 0.0F && a.scan > 0.0F, "amount 1: static and scanlines");
    // choppy: at 60 frames a second over 4 s the picture changes far fewer times than it is drawn, but still moves
    unsigned changes = 0, last = ~0u;
    f32 maxs = 0.0F;
    for (int f = 0; f < 240; f++) {
        TvFx x;
        tvfx_at(&x, 1.0F, 10.0 + f / 60.0, 7u);
        if (x.frame != last) changes++, last = x.frame;
        for (int k = 0; k < TVFX_BANDS; k++) maxs = x.shift[k] > maxs ? x.shift[k] : -x.shift[k] > maxs ? -x.shift[k] : maxs;
    }
    CHECK(changes >= 12 && changes <= 90, "amount 1: choppy (%u new pictures in 240 frames)", changes);
    CHECK(maxs > 0.05F && maxs < 0.75F, "amount 1: bands shifted hard, a tear under three quarters of the width (%.3f)", (double)maxs);
    printf(s_fail ? "FAIL (%d)\n" : "ok\n", s_fail);
    return s_fail != 0;
}
