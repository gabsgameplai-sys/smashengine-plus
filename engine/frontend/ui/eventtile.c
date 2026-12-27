// eventtile.c — see eventtile.h.
#include "eventtile.h"

#include <stdio.h>
#include <string.h>

#include "sevent.h"

// One round of it, in ticks: the Random tile, a flicker, the silhouette, a flicker back. The flickers change every STEP ticks, so the
// tile never flashes more than about three times a second.
#define ROUND 200u
#define IN_AT 70u
#define ON_AT 102u
#define OFF_AT 168u
#define STEP 8u

// the "challenger approaching" screen's own colours (research/brawl/challenger.md)
#define RED ui_rgba(143, 0, 0, 255)
#define DARK_RED ui_rgba(86, 0, 0, 255)
#define AMBER ui_rgba(255, 172, 0, 255)

static u32 mix(u32 a, u32 b)
{
    u32 x = a * 0x9E3779B1u ^ b * 0x85EBCA77u;
    x ^= x >> 15, x *= 0x2C1B3C6Du, x ^= x >> 12;
    return x;
}

EventGlitch eventtile_glitch(const FsState *st)
{
    EventGlitch g = { false, "RANDOM" };
    const s32 e = st->party.event;
    if (e <= SEVENT_NONE || e >= SEVENT_COUNT) return g;
    const u32 t = (u32)((st->tick - st->phase_tick) % ROUND), k = (u32)(st->tick / STEP);
    if (t < IN_AT) return g;
    const bool flicker = t < ON_AT || t >= OFF_AT;
    g.on = flicker ? ((t - IN_AT) / STEP) & 1u : true;
    if (!flicker) {
        snprintf(g.label, sizeof g.label, "%s", kSpecialEvents[e].label);
        return g;
    }
    static const char kNoise[] = "#?!%&X*";
    for (u32 i = 0; g.label[i]; i++)
        if (mix(k, i) % 3u == 0) g.label[i] = kNoise[mix(k, i + 17u) % (sizeof kNoise - 1)];
    return g;
}

static void disc(UiDrawList *dl, f32 cx, f32 cy, f32 r, u32 c)
{
    static const f32 kSin[25] = { 0.0F, 0.258819F, 0.5F, 0.707107F, 0.866025F, 0.965926F, 1.0F, 0.965926F, 0.866025F, 0.707107F, 0.5F, 0.258819F, 0.0F,
                                  -0.258819F, -0.5F, -0.707107F, -0.866025F, -0.965926F, -1.0F, -0.965926F, -0.866025F, -0.707107F, -0.5F, -0.258819F, 0.0F };
    for (s32 i = 0; i < 24; i++) uidl_tri(dl, cx, cy, cx + r * kSin[(i + 6) % 24], cy + r * kSin[i], cx + r * kSin[(i + 7) % 24], cy + r * kSin[i + 1], c, 0);
}

EventGlitch eventtile_draw(const FsState *st, UiDrawList *dl, UiRect r)
{
    const EventGlitch g = eventtile_glitch(st);
    const s32 e = st->party.event;
    if (e <= SEVENT_NONE || e >= SEVENT_COUNT) return g;
    const u32 t = (u32)((st->tick - st->phase_tick) % ROUND), k = (u32)(st->tick / STEP);
    if (t < IN_AT) return g;
    const bool flicker = t < ON_AT || t >= OFF_AT;
    if (g.on) {
        uidl_rect(dl, r.x, r.y, r.w, r.h, ui_rgba(0, 0, 0, 255));
        disc(dl, r.x + r.w * 0.5F, r.y + r.h * 0.5F, r.h * 0.46F, RED);
        // his silhouette in slices: thrown sideways while it flickers, one or two of them now and then while it holds
        const f32 s = r.h * 0.98F, bh = s / (f32)UI_EVENT_BANDS, x0 = r.x + (r.w - s) * 0.5F, y0 = r.y + (r.h - s) * 0.5F, room = (r.w - s) * 0.5F;
        for (s32 pass = 0; pass < 2; pass++)
            for (s32 b = 0; b < UI_EVENT_BANDS; b++) {
                const u32 h = mix(k, (u32)b + 101u);
                f32 dx = flicker ? ((f32)(h % 17u) - 8.0F) / 8.0F * r.h * 0.16F : h % 9u == 0 ? ((f32)(h / 9u % 9u) - 4.0F) / 4.0F * r.h * 0.10F : 0.0F;
                if (!pass) dx += r.h * 0.03F;   // (the screen's own offset copy behind the black one)
                dx = dx > room ? room : dx < -room ? -room : dx;
                uidl_image(dl, x0 + dx, y0 + bh * (f32)b + (pass ? 0.0F : r.h * 0.015F), s, bh, UI_IMG_EVENT(e, b + 1), pass ? ui_rgba(0, 0, 0, 255) : DARK_RED, 0);
            }
    }
    if (flicker)   // torn lines over either picture
        for (u32 i = 0; i < 3; i++) {
            const u32 h = mix(k, i + 300u);
            const f32 w = r.w * (0.25F + (f32)(h % 50u) * 0.01F), x = r.x + (r.w - w) * (f32)(h / 50u % 100u) * 0.01F, y = r.y + r.h * (0.04F + (f32)(h / 5000u % 90u) * 0.01F);
            uidl_rect(dl, x, y, w, r.h * 0.025F, i ? RED : AMBER);
        }
    return g;
}
