// hudgame_ult_meters.h — the fighters' meters on their Ultimate damage panels (hudgame_ult_meters.c), drawn by hudgame_ult.c:
// Little Mac's KO Meter, Cloud's Limit Gauge, Joker's Rebellion Gauge, Inkling's ink tank, Robin's tome / Levin Sword uses, Shulk's
// Monado Art, Hero's MP gauge and command window, Sora's spell list. Steve's gauge is hudgame_ult_steve.c.
#pragma once
#include "lytplay.h"
#include "sm_world.h"

typedef struct UltMeters UltMeters;

// Draw the meter of the body `e` (nothing for a fighter without one) on its panel: `panel` is the panel's layout, placed at
// `pl` (lytplay_draw_place's place) in the viewport (x, y, vw, vh); `arc` / `narc` the info layout.arc (each meter's layout
// loaded into *m on first use); `costume` the slot's costume (Inkling's ink colour); `t` the World's tick (the loops and
// flashes); `out` dims it as the panel. Render thread, the mesh pass up; reads the World, never writes it.
void ult_meters_draw(UltMeters **m, const u8 *arc, u32 narc, const World *w, const Entity *e, s32 port, s32 costume, bool out,
                     const UlLayout *panel, const LytPlace *pl, u32 t, s32 x, s32 y, s32 vw, s32 vh);
void ult_meters_destroy(UltMeters *m);
// Terry's GO! on his panel (the panel's own dolly_onoff group, which hudgame_ult.c plays): the frame of its dolly_anim loop, -1
// hidden. Reads FIGHTER_DOLLY_INSTANCE_WORK_ID_FLAG_ENABLE_SUPER_SPECIAL (on from 100 percent).
s32 ult_meters_go(UltMeters **m, const World *w, const Entity *e, s32 port, u32 t);
