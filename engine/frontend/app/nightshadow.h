// nightshadow.h — the night victory screen's SHADOW variation (NV_SHADOW; nightshadow.cpp): the picture's pose (the same KO scenes and frames
// nightpic.cpp picks), a point light in front of the fighters casting their shadow back along the floor, seen from straight above with the
// fighters themselves hidden: only the floor, the light's pool on it and the shadow. The shadow sits in the frame's centre, left or right third
// (picked per shot from the allowed ones). It lives in the picture's pipeline like the light sphere and uses no match log. Presentation only.
#pragma once
#include "fsession.h"
#include "models.h"

#ifdef __cplusplus
extern "C" {
#endif

enum { NSH_CENTER, NSH_LEFT, NSH_RIGHT, NSH_PLACES };

typedef struct NightShadowCfg {
    f32 light_h;       // the light's height above the floor, in the fighters' height
    f32 light_d;       // its distance in front of them, in the fighters' height
    f32 soft;          // the light's size (0: a point, a hard edge; larger: a wider penumbra away from the feet)
    f32 intensity;     // the light's strength
    f32 reach;         // the distance (in the fighters' height) where the light has fallen to a half
    f32 floor[3];      // the floor's colour
    f32 light_col[3];  // the light's colour
    f32 ambient;       // what the shadow keeps of the floor (0: black)
    f32 fill;          // the shadow's length, a fraction of the frame's height
    bool place[NSH_PLACES];   // the placements a shot may pick (none: centre)
} NightShadowCfg;

NightShadowCfg *nightshadow_config(void);   // (the studio edits it in place; call nightshadow_touch after)
void nightshadow_defaults(NightShadowCfg *c);
void nightshadow_touch(void);               // a change: the shots built so far are stale
u32 nightshadow_version(void);

// The shot of World tick `tick` (as nightsphere_shot takes it) as the shadow's picture: w x h RGBA8 into rgba (top row first). seed picks the
// placement. False: not ready (the fighters' models still load).
bool nightshadow_shot(Models *m, u32 seed, s32 src, u32 tick, s32 attacker, s32 victim, u32 t, u32 w, u32 h, u8 *rgba);
void nightshadow_shutdown(void);

#ifdef __cplusplus
}
#endif
