// ssb64cam.h — SSB64's in-match camera framing (FRONTEND §3.5), for an SSB64 stage: what gmCameraDefaultFuncCamera frames.
//
// The game's camera follows the fighters, not the stage: each fighter (its position + its cam_offset_y, held inside the stage's
// camera bounds) reserves 700 units behind it, 1000 in front and 700 up and down, times a zoom for the number of fighters (1.5 for
// one, 1.32 for two, 1.16 for three, 1 for four) and 0.75 more for a fighter idle 120 ticks; the box over all of them is seen
// through a 38 degree fov on a 300 x 220 viewport, no nearer than 2500 and no farther than 30000 (gmCameraUpdateInterests,
// gmCameraGetClampDimensionsMax). The engine's follow-all framing kept the whole stage in view instead, which on a big stage
// (Saffron City, Hyrule Castle) put a 1v1 far out.
//
// Presentation only, a pure function of the World shown (as entrycam.h): the box is the one the game's camera approaches; the
// frontend's camera damping (camera.h camera_update_box) approaches it. Not modelled: the camera's own rates (the eye 10 % and
// the distance 7.5 % of the way a tick, a zoom out at once), the eye's tilt toward the stage's centre (func_ovl2_8010C3C0) and
// the camera-following weapons; a 16:9 window shows more at the sides than the game's 4:3.
#pragma once
#include "sm_sim.h"

// The camera box (canonical units: the 16:9 content box's centre and half extents, as camera.h's) for World `w` between `prev`
// and it (alpha 0..1). False when the stage isn't SSB64's or no fighter is in play: use the follow-all framing.
bool ssb64cam_box(const World *w, const World *prev, f32 alpha, Vec2 *center, Vec2 *half);
