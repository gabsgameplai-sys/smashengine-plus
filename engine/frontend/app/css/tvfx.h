// tvfx.h — the bad-signal TV look (2026-12-20, the player's playtest: "make it distorted and choppy until you hover over it"; the
// stage select "has the same distorted tv effect and clears up showing the stages and text"). One effect, two users: the character
// select's TV (the Random button's channel, cssview.c draw_random) while no cursor is on it, and the stage select's pop-in and -out
// (cssview_tv_layer). Presentation only, local: nothing here is synced.
//
// tvfx_at is a pure function of (amount, time, salt): what a picture looks like through the bad signal at that moment. The drawing is
// cssview.c's tv_draw: the picture cut into TVFX_BANDS horizontal bands, each shifted sideways (jitter, a tear that slips a run of bands,
// a slow wobble), the whole picture slipping vertically now and then, a rolling hum bar, scanlines and static over it, and the picture
// itself held for a few frames at a time (choppy: a new picture only when `frame` changes). 2026-12-20 (the player: "make the distortion more
// drastic on the tv to the point where its hard to tell what is on screen, but make it low contrast and very hue desaturated as well to not be
// too visually distracting"): heavier tears and jitter, bands whose rows slip out of place, longer holds, rolls, more static; and `quiet`,
// the picture drawn grey and flat (cssview.c tv_quiet), so the whole sits quietly.
#pragma once
#include "sm_types.h"

#define TVFX_BANDS 32

typedef struct TvFx {
    f32 amount;               // 0 clean .. 1 the whole distortion
    u32 frame;                // the held picture: take a new one only when this changes (every call at amount 0)
    f32 shift[TVFX_BANDS];    // each band's sideways shift, in picture widths (+ right), bands top to bottom
    f32 shade[TVFX_BANDS];    // each band's brightness change, -1..1 (drawn as a black or white veil of that strength)
    f32 lift[TVFX_BANDS];     // each band's picture slipped up or down inside it, in picture heights (+ down): rows out of place
    f32 roll;                 // the picture's vertical slip, in picture heights (+ down)
    f32 bar_y, bar_h, bar_a;  // the rolling hum bar: its centre (0 top .. 1 bottom), height (picture heights) and opacity
    f32 noise;                // the static's opacity
    f32 quiet;                // how far the picture is greyed and its contrast flattened (0 its own colours .. 1 a faint grey)
    f32 scan;                 // the scanlines' darkness (0 none)
    u32 seed;                 // the static's pattern
} TvFx;

// The look at `time` (seconds, any clock that runs on) for `amount` (clamped to 0..1). `salt` keeps two pictures on one clock apart.
void tvfx_at(TvFx *fx, f32 amount, f64 time, u32 salt);
