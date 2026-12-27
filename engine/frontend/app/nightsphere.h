// nightsphere.h — the night victory screen's light sphere (FRONTEND §3.10 "Light sphere"; nightsphere.cpp): the picture's pose with a glowing sphere at the
// fighters' midpoint, a point light at its centre with hard shadows, and everything the light doesn't reach black. It lives in the picture's pipeline
// (nightpic.cpp builds the shot, one image per pose) and uses no match log. Presentation only.
#pragma once
#include "fsession.h"
#include "models.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct NightSphereCfg {
    f32 radius;      // the sphere's radius, a fraction of the camera's distance from it
    f32 intensity;   // the light's strength
    f32 col[3];      // its colour
    f32 reach;       // the distance (a fraction of the camera's) where the light has fallen to a half
    bool shafts;     // the light's rays through the air, cut by the fighters
    f32 shaft_dens;  // their strength
} NightSphereCfg;

NightSphereCfg *nightsphere_config(void);   // (the studio edits it in place; call nightsphere_touch after)
void nightsphere_defaults(NightSphereCfg *c);
void nightsphere_touch(void);               // a change: the shots built so far are stale
u32 nightsphere_version(void);

// The shot of World tick `tick` (killframe.h src; attacker and victim as models_kf_sample takes them, t the results tick) as the light sphere's picture:
// w x h RGBA8 into rgba (top row first). False: not ready (the fighters' models or the stage still load; force_stage draws without a stage).
bool nightsphere_shot(Models *m, const FSession *s, s32 src, u32 tick, s32 attacker, s32 victim, u32 t, u32 w, u32 h, bool force_stage, u8 *rgba);
void nightsphere_shutdown(void);

#ifdef __cplusplus
}
#endif
