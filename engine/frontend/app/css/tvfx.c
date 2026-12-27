// tvfx.c — the bad-signal TV look's parameters (tvfx.h). Presentation only.
#include "tvfx.h"

#include <math.h>
#include <string.h>

static u32 h32(u32 x)   // (a 32-bit integer hash: lowbias32)
{
    x ^= x >> 16, x *= 0x7FEB352Du;
    x ^= x >> 15, x *= 0x846CA68Bu;
    x ^= x >> 16;
    return x;
}
static u32 h2(u32 a, u32 b) { return h32(a * 0x9E3779B9u ^ h32(b + 0x632BE5ABu)); }
static f32 u01(u32 h) { return (f32)(h >> 8) * (1.0F / 16777216.0F); }   // [0, 1)

void tvfx_at(TvFx *fx, f32 amount, f64 time, u32 salt)
{
    memset(fx, 0, sizeof *fx);
    const f32 a = amount < 0.0F ? 0.0F : amount > 1.0F ? 1.0F : amount;
    fx->amount = a;
    if (time < 0.0) time = 0.0;
    const u32 q = (u32)(time * 30.0);   // (30 Hz ticks: the picture's holds are counted in these)
    if (a <= 0.001F) {
        fx->frame = (u32)(time * 240.0);   // clean: a new picture every frame drawn
        return;
    }
    // choppy: windows of 8 ticks, each with its own hold (2..9 ticks at full strength: about 3 to 15 pictures a second, often frozen)
    const u32 w = q >> 3, j = q & 7u, hold = 1u + (u32)((f32)(1u + h2(w, salt) % 8u) * a + 0.5F);
    fx->frame = w * 8u + j / hold;
    // the bands' shifts: a jitter new 24 times a second, a wobble, and tears (runs of bands slipped sideways), two chances 8 times a second;
    // some bands show rows from above or below their own (lift)
    const u32 g = (u32)(time * 24.0), g8 = (u32)(time * 8.0);
    const f32 tt = (f32)(time - (f64)(u32)(time / 64.0) * 64.0);   // (the wobble's clock, kept small for f32)
    for (s32 b = 0; b < TVFX_BANDS; b++) {
        fx->shift[b] = (u01(h2(g * 131u + (u32)b, salt)) - 0.5F) * 0.05F * a + 0.022F * a * sinf((f32)b * 0.45F + tt * 9.0F);
        const u32 hs = h2(g * 977u + (u32)b, salt ^ 0x5A5Au);
        fx->shade[b] = (u01(hs) - 0.5F) * 0.12F * a;
        if (hs % 29u == 0u) fx->shade[b] = -0.28F * a;   // (a dropout)
        const u32 hl = h2(g8 * 389u + (u32)b / 3u, salt ^ 0x11F7u);   // (in runs of three bands)
        if (u01(hl) < 0.35F * a) fx->lift[b] = (u01(h32(hl)) - 0.5F) * 0.5F * a;
    }
    for (u32 k = 0; k < 2u; k++) {
        const u32 ht = h2(g8 * 2u + k, salt ^ 0x7E57u);
        if (u01(ht) >= 0.9F * a) continue;
        const s32 b0 = (s32)(h32(ht) % TVFX_BANDS), len = 2 + (s32)(h32(ht ^ 1u) % 9u);
        const f32 mag = (0.08F + 0.24F * u01(h32(ht ^ 2u))) * a * ((ht & 1u) ? 1.0F : -1.0F);
        for (s32 kk = 0; kk < len && b0 + kk < TVFX_BANDS; kk++) fx->shift[b0 + kk] += mag * (1.0F - 0.6F * (f32)kk / (f32)len);   // (full at the top, tapering)
    }
    // the vertical slip: a roll every few beats, sometimes a long one (the picture's hold lost)
    const f64 r3 = time * 3.0;
    const u32 hr = h2((u32)r3, salt ^ 0x0B0Bu);
    if (hr % 3u == 0u) fx->roll = (hr % 2u ? 0.35F : 0.10F) * a * (1.0F - (f32)(r3 - (f64)(u32)r3));
    // the hum bar, scanlines and static; the grey
    const f64 by = time * 0.4;
    fx->bar_y = (f32)(by - (f64)(u32)by) * 1.4F - 0.2F, fx->bar_h = 0.22F, fx->bar_a = 0.08F * a;
    fx->noise = 0.36F * a;
    fx->scan = 0.20F * a;
    fx->quiet = a;
    fx->seed = h2(q, salt ^ 0x51A7u);
}
