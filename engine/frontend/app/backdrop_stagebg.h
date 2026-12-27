// backdrop_stagebg.h — a game's stage background alone, drawn for a backdrop (one path for every game: backdrop_trophy_rain.c's
// Final Destination behind Melee's and Brawl's trophies). Backdrops are linked into tools and tests without models.c, so the app hands
// this one callback (main.c, models_draw_stage_bg) and a backdrop asks for the picture through it.
//
// Presentation only: render thread, a current GL context with the mesh pass up.
#pragma once
#include <stdbool.h>
#include "sm_types.h"

// Draw game g's stage background into the current viewport (aspect w / h) at `frames` (60 Hz): true when drawn (the target cleared to the
// stage's colour first); false while it imports, or when the game has none (the caller draws its own ground).
typedef bool (*StageBgDraw)(void *ctx, s32 game, f32 frames, f32 aspect);
void stagebg_set(StageBgDraw fn, void *ctx);

// `frames` is the backdrop's clock in 60 Hz frames; stagebg_draw scales it by the game's speed (Brawl 0.1, others 1; $SM_STAGEBG_SPEED).
// Does game g have a stage background to draw (Melee, Brawl) and a drawer set?
bool stagebg_available(s32 game);
bool stagebg_draw(s32 game, f32 frames, f32 aspect);
// Game g's background speed (x its 60 Hz clock; Brawl's default 0.1) and the second of its own clock it starts at (Brawl's default 60: its clouds in view; others 0): the character select
// panel's "Brawl trophy background" sliders (css_bg sb_*). $SM_STAGEBG_SPEED overrides the speed.
void stagebg_tune(s32 game, f32 speed, f32 start_s);
