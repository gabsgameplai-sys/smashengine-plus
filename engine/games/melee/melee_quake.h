// melee_quake.h — Melee's camera quake (ref: cm/camera.c:Camera_RequestQuake, gr/grlib.c:grLib_801C9CEC), presentation side.
//
// What the game does: a request for a quake kind (Small, Medium, Large; the stage's looping one is not used by
// fighters) creates a one-shot animation object from the stage file's `quake_model_set` (a DynamicModelDesc: a joint
// and four animations, Loop, Small, Medium, Large). Each frame it plays one frame of the animation and hands the root
// joint's translation X and Y to the camera (Camera_SetQuakeOffset); Camera_ApplyQuake turns the last one set into a
// translation of the camera's eye and interest. Here the animation's translation tracks are sampled once per frame
// into a table, so a quake is a frame counter over it.
//
// Render-side only (library meleefx): nothing here is sim state.
#pragma once
#include "sm_data.h"
#include "sm_types.h"

#define MELEE_QUAKE_MAX_FRAMES 96

typedef struct MeleeQuakeTrack {
    u16 n;                                  // frames; 0: the stage has no such quake
    f32 x[MELEE_QUAKE_MAX_FRAMES], y[MELEE_QUAKE_MAX_FRAMES];   // the root joint's translation at frame i
} MeleeQuakeTrack;

// CmQuakeKind (cm/forward.h)
enum { MELEE_QUAKE_LOOP = 1, MELEE_QUAKE_SMALL = 2, MELEE_QUAKE_MEDIUM = 3, MELEE_QUAKE_LARGE = 4 };

// The animation of `kind` (MELEE_QUAKE_SMALL..LARGE) of the DynamicModelDesc at `set` in `a`, sampled each frame from 0
// to its end frame. False (n = 0) when the set or the animation isn't there.
bool melee_quake_track(const DataArena *a, DataAddr set, s32 kind, MeleeQuakeTrack *out);

// Camera_ApplyQuake: the translation of the eye and the interest (world units, x right, y up) a quake offset (the sum
// of the quakes' joint translations) makes, for a camera `z_pos` from the stage's plane with vertical field of view
// `fov_deg`, on a stage whose camera zooms between `zoom_min` and `zoom_max`. `scale` is Camera_SetQuakeScale's (1
// in a versus match). The 1P zoom factor (x2BC) is 1 outside the single-player modes.
void melee_quake_translation(f32 off_x, f32 off_y, f32 scale, f32 z_pos, f32 fov_deg, f32 zoom_min, f32 zoom_max, f32 out[2]);
