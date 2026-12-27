// brawl_wind.h — the wind areas the fighters' scripts open (PSA 14 07 Aesthetic Wind Effect), read off a World for the cloth.
//
// In the game a fighter's script makes an area of group 26 (soAreaModuleImpl::createWind) whose record goes into the stage's area
// list (stAreaManager::setWind); every frame ph2ndaryWorld::getWindArray collects the list's kind 12 / 13 records and
// setNodeWindArray pushes a cloth line's tip by the strongest one whose box holds the line's root (claim brawl.hair.wind). The
// wind ends at 14 04 Terminate Wind Effect or at the fighter's next status (soAreaModuleImpl::notifyEventChangeStatus ->
// eraseWind(-1)).
//
// The sim keeps no record of them: brawl_wind_areas derives them from the World as it is (the "other" thread of each fighter's
// running subaction, which already runs the commands: its program counter says which have run). It only reads; the cloth
// (brawl_hair.c, presentation) is its one user. Divergence brawl.hair.wind-subaction: a wind made in an earlier subaction of the
// same status is not seen.
#pragma once
#include "sm_types.h"

struct World;

typedef struct BrawlWindArea {
    f32 x0, y0, x1, y1;   // the box, world units (the area's +0x2c .. +0x38)
    f32 cx, cy;           // its centre (the radial wind's origin)
    f32 strength;         // record +0x04
    f32 angle;            // record +0x08: degrees, the facing already applied (atan2 of the turned vector); 361 = away from the centre
    f32 period;           // record +0x0c: the gust period in frames (1000 / 300 / 120.01: always on)
    f32 amp;              // record +0x10: the gust strength
    f32 falloff;          // record +0x14: the radial wind's growth per unit of distance
    s32 jitter;           // record +0x1c: 0..100, the random spread of the gusts (percent)
    u8 kind;              // 12 or 13
    s32 owner;            // the entity index of the fighter that made it
} BrawlWindArea;

#define BRAWL_WIND_MAX 8

// The wind areas open in `w` now (Brawl fighters only), at most `max`. Read-only.
u32 brawl_wind_areas(const struct World *w, BrawlWindArea *out, u32 max);
