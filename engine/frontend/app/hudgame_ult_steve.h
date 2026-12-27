// hudgame_ult_steve.h — Steve's material gauge on his Ultimate damage panel (hudgame_ult_steve.c), drawn by hudgame_ult.c.
#pragma once
#include "lytplay.h"
#include "sm_world.h"

typedef struct UltSteveGauge UltSteveGauge;

// Draw the gauge of the body `e` (nothing unless it is Steve) on its panel: `panel` is the panel's layout, placed at `pl`
// (lytplay_draw_place's place) in the viewport (x, y, vw, vh); `arc` / `narc` the info layout.arc (loaded into *g on first
// use); `t` the World's tick (the flashes and blinks); `out` dims it as the panel. Render thread, the mesh pass up.
void ult_steve_gauge_draw(UltSteveGauge **g, const u8 *arc, u32 narc, const World *w, const Entity *e, s32 port, bool out,
                          const UlLayout *panel, const LytPlace *pl, u32 t, s32 x, s32 y, s32 vw, s32 vh);
void ult_steve_gauge_destroy(UltSteveGauge *g);
