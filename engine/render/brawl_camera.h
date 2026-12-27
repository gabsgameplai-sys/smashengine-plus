// brawl_camera.h — Brawl's in-match camera, as presentation (FRONTEND §3.5: each game's real camera is a tier-2 item).
//
// A reimplementation, from the game's code and a recording of it (research/brawl/claims.toml brawl.camera.*), of what
// cmAIController::update (0x8009FE4C) does once a game tick in a VS match (CameraController mode 2):
//   - the camera subjects (cmSubject: one per active fighter, with its extents, eased by cmSubject::shiftRange);
//   - cmCameraParam::getViewRangeNormal (0x800A2D38): the box all subjects occupy, clamped into the stage's camera limits
//     (CamLimit bones), grown with the extra room for fighters that are priority 3 (the sides of the picture);
//   - cmCameraParam::getDistNormal (0x800A323C) and cmAIController::getEyeAtTargetNormal (0x800A1B50): the distance that
//     fits the box (width over the 7/8 of the widescreen aspect the game frames for, height), clamped by the stage's
//     min / max distance, with the tilt (getYAngle 0x800A1470) and yaw (getXZAngle 0x800A164C) the stage's factors give;
//   - cmAIController::correctRangeEyeAt (0x800A1E94): the view's quad on the z = 0 plane moved back inside the camera
//     limits (for the target) and inside the blast zone (for the current camera);
//   - the smoothing, cmAIController::getAtShiftNormal (0x800A19B4) and getEyeShiftNormal (0x800A1754): the interest
//     follows by a rate that grows with the box size, the eye by 0.15 a tick (slower while the box shrinks).
// Left out (research/brawl/divergences.toml brawl.camera.*): the entrance and results cameras, the zoom-ins (final smash,
// KO), per-stage cameras (moving limits, fixed cameras, zoom areas), the quake (the frontend adds it), 4:3 mode.
//
// Ultimate's match camera is this controller too (claim ult.camera.brawl-controller; engine/frontend/ultcam.h fills the
// stage from the stage's .stprm and LVD): the same rules and rates with the stage's own parameters, framed for 16:9
// (`aspect`), the target's view kept whole inside the camera range (`range_fx`, `range_fy` 1), and the eye's x and y always
// following at the full rate (`eye_xy_full`: only the zoom-in slows), a camera at rest settling (`zoom_still`: a zoom-in after it
// starts at the settled rate, not the 30 ticks' ramp), and the view raised when the box is framed by its width (`off_y`, `off_k`:
// the stage's camera_offset_y_*, claim ult.camera.offset-y).
//
// Not sim: it never reads a World; inputs are plain values (brawl_cam.h fills them from a World), so it runs headless.
// Math is f32 with libm (render-side), deterministic on one machine, never in a snapshot.
#pragma once
#include "sm_types.h"

#define BCAM_MAX_SUBJECTS 16

// The stage's camera block (CameraController +0x84 .. +0xC0 and the ranges at +0x148 / +0x158), game units.
typedef struct BrawlCamStage {
    f32 range[4];      // the camera limits: left, right, top, bottom (CamLimit0N / 1N)
    f32 dead[4];       // the blast zone: left, right, top, bottom (Dead0N / Dead1N), the limit of the current view
    f32 min_dist;      // block +0x10: STPM +0x2C (Final Destination 83)
    f32 max_dist;      // block +0x14: STPM +0x30 (1000)
    f32 xz_k;          // block +0x18: STPM +0x40 (0.05): the yaw per unit the box's middle is off the centre
    f32 y_k;           // block +0x1C: STPM +0x3C (0.05): the tilt per unit the box is high
    f32 centre[3];     // block +0x20..+0x28 (0): the centre the yaw and tilt measure from
    f32 tilt;          // block +0x2C: radians, STPM +0x34 degrees (-5)
    f32 fov;           // block +0x30: radians, STPM +0x28 degrees (30)
    f32 time_scale;    // block +0x34: STPM +0x4C (1): the smoothing's tick length
    f32 bubble;        // block +0x38: STPM +0x44 (1): scales the fighters' extents
    // the other games' variants (0 / false: Brawl's): the aspect framed for (BCAM_ASPECT), the target view's share of the camera
    // range it keeps inside (BCAM_FRAME_X / Y), and the eye's x and y following at the full rate while it zooms in or rests
    f32 aspect, range_fx, range_fy;
    bool eye_xy_full;
    f32 zoom_still;    // a distance target nearer than this counts as zooming in (a camera at rest goes on to settled)
    // the vertical offset when the box is framed by its width (Ultimate's .stprm camera_offset_y_*; off_k 0: none): the target
    // view rises by off_k x offset x d x tan(fov / 2), offset eased from off_y[1] at distance off_y[0] to off_y[3] at off_y[2]
    f32 off_y[4], off_k;
} BrawlCamStage;

// One shown subject (a fighter whose camera is on): position and target extents (cm +0x10/+0x14, +0x3C..+0x48).
typedef struct BrawlCamSubject {
    u32 id;            // stable while it exists (the state of its eased extents is kept under it)
    Vec2 pos;
    f32 left, right, top, bottom;   // relative to pos, signed (left, bottom < 0)
} BrawlCamSubject;

typedef struct BrawlCamPose { Vec3 eye, at; f32 fovy_deg; } BrawlCamPose;

typedef struct BrawlCam {
    bool init;
    f32 at[3], eye[3], fov;            // the current camera (cmCameraParam +0x00, +0x18, +0x30; degrees)
    s32 shift_state, shift_count;      // getEyeShiftNormal's state machine (0 settled, 1 zooming out / still, 2 zooming in)
    struct { u32 id; bool used, seen; f32 cur[4]; } sub[BCAM_MAX_SUBJECTS];   // the eased extents
    // the last tick's intermediate results, for the checks
    f32 box[4];                        // the subjects' box: min x, min y, max x, max y
    f32 at_target[3], eye_target[3];
    s32 nshown;
} BrawlCam;

// The aspect the game frames for in widescreen (gfCamera +0xE4 of the main camera: 16:9 times 0.97443), and the factors
// getEyeAtTargetNormal gets (x 7/8: the picture holds a margin at the sides; y 1).
#define BCAM_ASPECT 1.7323233F
#define BCAM_FRAME_X 0.875F
#define BCAM_FRAME_Y 1.0F
// Ultimate's off_k (claim ult.camera.offset-y: fitted, Final Destination, Pokemon Stadium 2, Battlefield)
#define BCAM_ULT_OFFSET_K 0.0017074F
// Smash 4's off_k (claim sm4sh.camera.offset-y: fitted, Final Destination's rests)
#define BCAM_SM4_OFFSET_K 0.0015F

void brawl_cam_reset(BrawlCam *c);
// One game tick. `snap`: the camera isn't running yet (before the match's GO: the entrance cameras), so it sits on its
// target; the extents of subjects are set whole.
void brawl_cam_step(BrawlCam *c, const BrawlCamStage *st, const BrawlCamSubject *sub, s32 n, bool snap);
BrawlCamPose brawl_cam_pose(const BrawlCam *c);

// --- the entrance camera (stOperatorAppearanceFighter, 0x8094D178..; claim brawl.entry.camera) ---------------------------------
// Before the VS camera runs (BRAWL_CAM_START_TICK) the match-start operator moves the camera itself, a pure function of the tick:
//   - its shots: one per player in port order (the player's start position + 10 up: the interest; the eye 10 above that and 140 in
//     front), then the stage-start view (calcStageStartCamPosTarget: the VS camera's first target, `overview` here). With three or
//     four players, 30 % of matches drop one or two of the visits (a shot repeats the one before or after it: startAppearance);
//   - each new shot while players are still coming in has a 20 % chance of going straight to the overview, for good;
//   - a shot moves along a cubic Bezier from where the camera is: to a player in 5 ticks (the control points all on the target: a
//     fast start), to the overview in 30 (an ease in and out); then holds 25 / 35 / 75 / 205 ticks (4 / 3 / 2 / 1 players); the
//     first shot waits 55 ticks before its (still) move and its hold counts twice as fast once it has arrived (isAppearance);
//   - the players come in on the same clock (processBegin, the table at 0x80ADABE0): GameModule.entry_delay's schedule
//     (brawl_game.c entry_delay).
// Ticks are the match's (0 = the first fighter's first traced frame; its entrance began on tick -1). The random draws are a
// hash of `seed` (the game's randf() is not reproduced: presentation; every peer draws the same).
#define BCAM_ENTRY_MAX 8
typedef struct BrawlEntryCam {
    s32 n;                          // players
    f32 point[BCAM_ENTRY_MAX][3];   // each one's start position (its feet), in port order
    BrawlCamPose overview;          // the stage-start camera: the VS camera's first target
    f32 fovy_deg;                   // the stage's field of view
    u32 seed;                       // the match's (the random draws)
} BrawlEntryCam;
BrawlCamPose brawl_entry_cam(const BrawlEntryCam *in, s32 tick);
