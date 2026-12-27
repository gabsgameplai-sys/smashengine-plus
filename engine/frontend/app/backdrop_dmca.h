// backdrop_dmca.h — the Downward Spiral DMCA theme's picture schedule (backdrop_dmca.c), exposed for the test (tests/dmca_vortex.c): where every
// picture is at time t, as a pure function.
#pragma once
#include "sm_types.h"

typedef struct DmcaPic {
    s32 pic;          // index into the loaded pictures
    s64 spawn;        // the spawn number (the nth picture ever sent in)
    f32 x, y;         // centre, screen-height units (y up, the screen is 2 high and 2 * aspect wide, the hole at the origin of the vortex)
    f32 u;            // distance to the eye (the flow's radius)
    f32 w, h;         // half sizes before the stretch
    f32 ang;          // turn (radians)
    f32 stretch;      // 0..1: how far into the spaghettification
    f32 fade;         // 0..1 opacity
} DmcaPic;

// The pictures in flight at time t (seconds) for m pictures and a screen `aspect` wide, with `aspects[i]` the width / height of picture i;
// at most `max` of them in `out`, oldest (nearest the eye) first. Returns how many (on screen or not).
s32 dmca_schedule(f64 t, s32 m, const f32 *aspects, f32 aspect, DmcaPic *out, s32 max);
// The vortex's centre at time t (screen-height units).
void dmca_eye(f64 t, f32 *x, f32 *y);
// The spawn interval and a picture's life (seconds), for the test.
f32 dmca_spawn_interval(void);
f32 dmca_life(void);
// Seconds the schedule runs ahead of t = 0 (so the screen is full from the first frame).
f32 dmca_preroll(void);
