// backdrop_mlg.h — a camera for the MLG theme's backdrop (backdrop_mlg.c), for the trickshot's spinning world (app/mlg_trick.c).
//
// Without one (the default) the backdrop is the flat picture it has always been. With one the rainbow's spiral sits at one direction in the sky
// (the "front"), the rest of the sky continues the rainbow without a seam, and the raining pictures hang on a cylinder round the camera; the
// camera's turn from the front then sweeps all of it past, with a directional blur along the sweep. A pure function of what is set here and
// the time given to themebd_draw. Presentation only; set before the draw, cleared (NULL) after it so the other callers see the flat one.
#pragma once
#include "sm_types.h"

typedef struct MlgSky {
    f32 yaw, pitch, roll;   // radians: the camera's turn away from the front (0, 0, 0: looking at the spiral, level)
    f32 fov_deg;            // vertical field of view of the view being drawn behind
    f32 span;               // radians of yaw the exposure sweeps (the blur's length; 0: none)
    f32 rise;               // the same in the picture's height (cylinder units: 1 = the cylinder's radius), for a fall
    f32 rain_t;             // the pictures' own clock (seconds; they fall as it grows, rise as it shrinks)
    f32 push, blast_x, blast_y;   // a blast at (x, y) on the screen (in half screen heights, y up): the pictures are blown away from it by `push` (screen heights)
} MlgSky;

void backdrop_mlg_set_sky(const MlgSky *sky);   // NULL: the flat backdrop again
