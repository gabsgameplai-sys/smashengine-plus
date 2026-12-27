// pausecam.h — the pause camera (FRONTEND §3.10 "The pause menu"): while the match is paused the view leaves the match camera
// for one centred on a fighter (first the player who paused), which that player turns with the stick, zooms with X / Y,
// moves to the next or previous fighter with R / L and, in the games that have it, pans with the C-stick. Unpausing eases
// back to the match camera. One camera for every game; the games differ only in the numbers (PauseCamParams).
//
// The games (claims <game>.pause.camera):
//   SSB64     ifCommonBattlePauseUpdateInterface: the camera zooms on the pauser (gmCameraSetStatusPlayerZoom: its
//             closeup_camera_zoom, its cam_offset_y, 29 degree fov, 10 % of the way a tick); the stick turns it, 0.000333
//             rad a tick per stick unit (dead below 8), clamped to +-50 degrees across and +-20 up and down. No zoom, no other
//             fighter, no pan: ours adds the shared X / Y and L / R (the player's request) at SSB64's numbers.
//   Melee     Camera_SetUpPauseCamera / Camera_8002CB0C: the pauser's camera subject; the eye starts at (0, 5, 20) from it
//             (14 degrees above) at the stage's pausecam_zpos_init; the stick turns it ((distance x 0.025 + 0.2) a tick
//             along the sphere, dead below 0.125), clamped by the stage's cam_angle_up / down / left / right; X zooms out
//             and Y in ((distance x 0.05 + 1) a tick, held) between pausecam_zpos_min and max; L / R step to the previous /
//             next fighter in play (the view reset); eye and interest move half way a tick; fov 29.
//   Brawl     cmPhotoController (the pause is its photo mode): the main stick orbits (dead below 30 of 127), the C-stick or
//             the D-pad pans, X / Y zoom, eased 30 % a tick (lifted; its rates and limits are not read: Melee's numbers).
//   Smash 4,  the stage's pause_camera_* parameters (Ultimate's .stprm: Final Destination's 20..300, start 200, 25 up /
//   Ultimate  60 down / 70 across, fov 30; Smash 4's not read: Ultimate's). The game starts on the stage's pause centre;
//             ours starts on the pauser (the player's request) and keeps the stage view as one more stop on L / R.
//
// Ours turns freely (the player's request): the stick goes all the way round the centre and up or down to 85 degrees (short of
// the poles, where the view would flip); the games' angle limits above are kept in PauseCamParams but not applied.
//
// Sync. The camera's controls are UI state like the menu's row: MenuState.pcam_* (synced, rolled back, the same on every
// peer), stepped inside the paused tick from the owner's PadFrame only (pausecam_step, plain f32 arithmetic, no libm). The
// pose drawn is presentation (pausecam_view, then the app's easing per displayed frame), never snapshotted.
#pragma once
#include "camera.h"
#include "sm_sim.h"
#include "ui/ui.h"

#define PCAM_STAGE_VIEW (-2)   // MenuState.pcam_target: the match camera's own view as the centre (Brawl, Smash 4, Ultimate)
#define PCAM_NONE (-1)         //                        nobody to centre on: the match view, not turnable

typedef struct PauseCamParams {
    bool ok;
    GameId game;                   // the stage's game
    f32 dist_init, dist_min, dist_max;   // the eye's distance from the centre (stage units); dist_* scale with the fighter's for SSB64
    // The game's own orbit limits, recorded but not applied: ours turns all the way round and to 85 degrees above or below
    // (the player's request, 2026-12-21; pausecam.c PITCH_FREE).
    f32 yaw_left, yaw_right;       // degrees the eye may go round to its left (negative yaw) and right
    f32 pitch_up, pitch_down;      // degrees it may go below (looking up) and above (looking down) the centre's height
    f32 pitch0;                    // degrees above at the start
    f32 rot_k, rot_c;              // a tick at full stick: (distance x rot_k + rot_c) along the sphere (radians = rot_k + rot_c / distance)
    f32 zoom_k, zoom_c;            // a tick held: the distance changes by distance x zoom_k + zoom_c
    bool x_zooms_in;               // X brings the eye closer (Brawl's photo mode), else further (Melee's)
    f32 dead;                      // the stick's dead zone (fraction of full)
    f32 pan_speed, pan_max;        // C-stick pan (stage units a tick at full; 0 none) and its reach from the centre
    bool stage_view;               // L / R also stop on the match camera's own view (PCAM_STAGE_VIEW)
    f32 fov;                       // degrees
    f32 ease;                      // the view's share of the way to its target, a tick
    f32 ease_back;                 // after the pause: the share of the way back to the match camera, a tick
} PauseCamParams;

// The stage game's numbers for World `w` (Melee: the stage's own grGroundParam values), for the fighter of `target` (SSB64's
// distances are that fighter's closeup zoom). Pure: the step and the view read the same.
void pausecam_params(const World *w, s32 target, PauseCamParams *out);

// The pause opens (inside the tick): centred on `owner`'s fighter (else the first in play, else the stage view or none).
void pausecam_open(MenuState *m, const World *w, s32 owner);
// One paused tick of the owner's input: its frame and its press edges (ui_pressed). Reads the stick, the C-stick, L / R
// (press edges) and X / Y (held). D-pad, A, B, Z and START are the menu's.
void pausecam_step(MenuState *m, const World *w, const PadFrame *owner, u16 pressed);

// The view the controls ask for (stage units), between the last two shown ticks (alpha), given the match camera's view
// (`match`: its eye and interest are the stage view's centre and its starting direction). False with nothing to centre on.
bool pausecam_view(const MenuState *m, const World *w, f32 alpha, const CameraPersp *match, CameraPersp *out);

// The app's side: the drawn pose eased toward pausecam_view while paused and back to the match camera after it.
typedef struct PauseCamDraw {
    bool on;                       // a pose is being drawn (paused, or easing back)
    bool paused;                   // the last frame was paused
    CameraPersp cur;               // the pose drawn
    f32 back_ticks;                // the easing back's elapsed ticks
} PauseCamDraw;
// Once per drawn frame: `paused` the match's pause, `dt_ticks` the 60 Hz ticks since the last frame (the display clock), `match`
// the match camera's view this frame. True with the pose to draw in *out (the match camera's otherwise).
bool pausecam_frame(PauseCamDraw *d, const MenuState *m, const World *w, bool paused, f32 alpha, f32 dt_ticks, const CameraPersp *match,
                    CameraPersp *out);
