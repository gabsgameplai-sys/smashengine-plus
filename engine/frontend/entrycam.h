// entrycam.h — the pre-match camera of the games whose match camera ours frames generically (SSB64, Smash 4, Ultimate; FRONTEND §3.10
// "The match start"): while the players come in one after another, the game's camera visits each, then goes back to the whole stage.
// (Brawl's runs in its own camera: brawl_camera.h brawl_entry_cam. Melee brings everyone in at once with no camera move.)
//
// Presentation, a pure function of the World shown and the framing the debug camera would use (so a rollback or a replay shows the
// same picture): the shots' targets and times come from the World (each fighter's place and its port's entrance tick); between
// shots the view approaches its target by the game's rate per tick, from the framing it started on.
//   SSB64     only with the focus variant 2 (ifCommonEntryFocusThread, a third of matches): 30 ticks after each fighter's Appear the
//             camera zooms on it (gmCameraSetStatusPlayerZoom: the fighter + its cam_offset_y, at its closeup_camera_zoom with a
//             28 degree fov, 10 % of the way a tick) until the next one's, the last one 60 ticks, then back to the default camera;
//   Smash 4   a close view of each player in turn (the eye 92 in front, the view 13 above the feet, 30 degrees: about 25 units
//   Ultimate  each way), 20 % of the way a tick, then back to the whole stage (claims sm4sh.entry.camera, ult.entry.camera).
#pragma once
#include "sm_sim.h"

// The camera box (canonical units: centre and half extents of the 16:9 content box, as camera.h's) on tick `t` (fractional:
// between two shown ticks) of World `w`, given the box the generic framing gives now (`base_c`, `base_h`). False when the World
// has no entrance camera running (no countdown, past it, another game's stage, SSB64's other variants): use the base box.
bool entrycam_box(const World *w, f32 t, Vec2 base_c, Vec2 base_h, Vec2 *c, Vec2 *h);

// An SSB64 fighter's close-up framing (FTAttributes cam_offset_y and closeup_camera_zoom, SSB64 units): gmCameraSetStatusPlayerZoom's,
// which the entrance and the pause (pausecam.h) zoom with. False for another game's fighter.
bool entrycam_ssb64_closeup(const World *w, const Entity *e, f32 *offset_y, f32 *zoom);
