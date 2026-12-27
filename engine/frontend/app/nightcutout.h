// nightcutout.h — the night victory screen's CUTOUT variation (NV_CUTOUT; nightex.h): a few STILLS of the match, each a frozen moment (the
// scenes' picks from the match log, nightscene_window: the hit's impact, a KO's launch after it) shown for a couple of seconds and cut between,
// each from its own dynamic camera (a low hero angle, a high one, dutch tilts, a close one on the victim; seeded from the session). The stage
// renders as it normally looks; the fighters (the fighters-only pass as a position mask) are laid over it as flat paper cutouts: one
// construction-paper colour a player with grain and fibres, banded paper-layer shading, a white cut border, a drop shadow onto the photo.
// Replayed from the match log (nightrec.h), like the flat view. Presentation only.
#pragma once
#include "camera.h"
#include "fsession.h"
#include "models.h"

#ifdef __cplusplus
extern "C" {
#endif

enum { NCT_PAL_PORT, NCT_PAL_POSTER, NCT_PALS };

typedef struct NctConfig {
    s32 count;        // stills (at most; the match may give fewer)
    s32 hold;         // results ticks each is shown
    s32 pal;          // NCT_PAL_*
    f32 border;       // the white cut border's width (pixels of a 720-high frame)
    f32 shadow;       // the drop shadow's strength (0..1)
    f32 grain;        // the paper's grain and fibres (0..1)
    f32 dutch;        // the largest camera roll (degrees)
    f32 boil;         // stop-motion wobble of the cut edge (pixels of 720; 0: still)
    f32 shade;        // the paper-layer shading's depth (0: perfectly flat colour)
} NctConfig;

NctConfig *nightcutout_config(void);
void nightcutout_defaults(NctConfig *c);
void nightcutout_restart(void);   // a setting changed: plan the stills again

// The cuts: results tick at which still i begins (the one place a beat sync can snap them, nightbeat); the stills are cut_start(i) .. cut_start(i+1).
u32 nightcutout_cut_start(s32 i);

// A hit picked for another close-up (the wire close-up, nightwcu.h): its World tick, the attacker's and the victim's ports (-1: the fighters all), how many
// hits there were to pick from. The camera round the pair: see nightcutout.c.
typedef struct NctHit { u32 tick; s32 attacker, victim, of; } NctHit;
bool nightcutout_body(const World *w, s32 port, f32 out[3]);   // a fighter's middle (the stage's units); false: none, or past the blast lines
void nightcutout_closeup_camera(const World *w, const NctHit *hit, const FSession *s, f32 aspect, f32 yaw_deg, f32 tilt_deg, f32 tight, f32 yaw_add, f32 dist_mul, CameraPersp *cam, f32 focus[3]);

#ifdef __cplusplus
}
#endif
