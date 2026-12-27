// nightant.h — the ant's view's settings (nightant.c; the studio's panel in bumperstudio.cpp saves them as the "ant_" keys of victory_studio.toml).
#pragma once
#include "sm_types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct NaConfig {
    f32 slowmo;    // World ticks per results tick (0.35: slow motion)
    f32 fovy;      // the lens, degrees (vertical)
    f32 height;    // the camera's height over the main floor, in percent of the stage's width (the floor camera, tilt 0)
    f32 tilt;      // > 0: the camera under the fighters, its line of sight at most this many degrees off straight up (leaning to the front);
                   // 0 (the default): the floor camera at the front looking up at them. Off by default: with the stage drawn, a steep line of sight
                   // puts the eye under the main floor (its underside fills the view) or, held over it, inside the grounded fighters (2026-12-21)
} NaConfig;

NaConfig *nightant_config(void);
void nightant_defaults(NaConfig *c);

#ifdef __cplusplus
}
#endif
