// roster_spin.h — the roster wall's figure drawer (backdrop_roster_spin.c: theme.toml `background = "roster_spin:ssb64"`).
// The backdrop lives with the other backdrops (no models code there: backdropshot and the tests link without it), so the app
// hands it the one call it needs: draw a fighter of the game at a place in the current viewport. Presentation only.
#pragma once
#include "sm_types.h"

// One copy of a fighter: turned yaw_deg about its vertical axis, its body centred at (cx, cy), in fractions of the viewport's height (x right,
// y up, 0 the middle).
typedef struct RosterSpinPlace {
    f32 yaw_deg, cx, cy;
} RosterSpinPlace;

#define ROSTER_SPIN_MAX_PLACES 160   // the most places one fighter is drawn at

// Draw fighter `kind` (the game's own number) in its wait motion at `frames` (60 per second), `height` tall (a fraction of the viewport's height;
// aspect is the viewport's w / h), at each of the n places. The fighter is posed once and drawn n times. false: not drawable yet (still importing).
typedef bool (*RosterSpinFigure)(void *ctx, s32 game, s32 kind, f32 frames, f32 aspect, f32 height, const RosterSpinPlace *at, s32 n);

// A fighter's standing height in its select-screen pose, in the game's own units (the same for every fighter, so heights compare); false while
// it imports.
typedef bool (*RosterSpinHeight)(void *ctx, s32 game, s32 kind, f32 *h);

// The app's, once its models exist (NULL, NULL: none; the backdrop then can't be made and the caller's own background shows).
void roster_spin_set_figure(RosterSpinFigure fn, RosterSpinHeight height, void *ctx);
