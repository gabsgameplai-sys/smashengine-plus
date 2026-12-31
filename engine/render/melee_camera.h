// melee_camera.h — Melee's in-match camera, as presentation (FRONTEND §3.5: each game's real
// camera is a tier-2 item). Reimplemented from the decomp as a specification:
//   - each fighter's camera box (CmSubject): ft/ftcamera.c ftCamera_UpdateCameraBox, 80076064
//     (the snap at Fighter_Spawn), 80076320 (a star KO's box at the top blast line), and the
//     Dead/Rebirth/Sleep/Kirby-throw exceptions of the motion states' cam_cb;
//   - the standard mode's update, once a game tick: cm/camera.c Camera_8002B3D4 (ext easing
//     Camera_800293E0, the framed box Camera_8002958C, target fov, the target eye and interest
//     Camera_80029CF8 with its pitch/yaw tilt, the clamp to the stage's camera bounds
//     Camera_8002A768, then the interest's and the eye's smoothing Camera_80029AAC / 80029C88);
//   - the snap at match start (Camera_8002F3AC).
// Stage objects' subjects come as fixed boxes (MCAM_BOX_FIXED: Poke Floats' balloons, grPura_80212CD4),
// and a stage's fixed camera (grGroundParam x4C: Camera_SetModeToFixed, Camera_8002DDC4) replaces the
// standard mode. Quakes (Camera_ApplyQuake's translation) are the frontend's (melee_quake.h, melee_vfx.c: the offset;
// mcam_quake_depth: the depth it scales by). Left out (research/melee/divergences.toml melee.camera.*): the pause, the other fixed uses, 1P-zoom (x2BC) and debug modes, the fighter-z check,
// items' subjects.
//
// Not sim: it never reads or writes a World. Inputs are plain values (melee_camera_feed in the
// frontend fills them from a World; the check tool from a trace), so it runs headless. Math is f32
// with libm (render-side), deterministic on one machine, never in a snapshot.
#pragma once
#include "sm_types.h"

#define MCAM_FIGHTER_SUBJECTS 18  // a fighter body's subject: port + 8 x its body index (0..15), then the Classic bosses' two (16 / 17: ftCamera_UpdateCameraBox of the hands)
#define MCAM_MAX_SUBJECTS 43      // then the stage's (Poke Floats: 25)

// The stage's camera info (StageInfo.cam_info after Ground_801C0800, Ground_801C39C0), world units.
typedef struct MeleeCamStage {
    f32 left, right, top, bottom;   // Stage_GetCamBounds*Offset (absolute: bounds + offset)
    Vec2 centre;                    // Stage_UnkSetVec3TCam_Offset (cam_x_offset, cam_y_offset)
    f32 blast_top;                  // Stage_GetBlastZoneTopOffset (absolute)
    f32 floor;                      // stage_info.x724 (Ground_801C4368), -10000 but on Brinstar
    f32 fov;                        // grGroundParam x8 -> cam_vertical_tilt -> cm_803BCCA0.x40 (gmvs.c)
    f32 pan_deg;                    // x14 -> cam_pan_degrees
    f32 yaw_k, pitch_k;             // x1C -> cam_info.x20, x18 -> cam_info.x24
    f32 track_ratio, fixed_zoom, track_smooth;   // x20, x24, x28
    f32 zoom_min, zoom_max;         // xC cam_zoom_rate, x10 cam_max_depth
    bool fixed;                     // x4C: a fixed camera (Camera_SetModeToFixed; Poke Floats)
    Vec3 fixed_eye;                 // x50..x58 fixed_cam_pos
    f32 fixed_fov, fixed_vert, fixed_horz;   // x5C, x60, x64 (degrees)
} MeleeCamStage;

// What a fighter's motion state does to its camera box this tick (its cam_cb).
typedef enum MeleeCamBox {
    MCAM_BOX_NONE,     // no fighter in this slot: its subject is freed (Camera_800290D4)
    MCAM_BOX_OFF,      // Sleep: the subject is inactive (ftCo_800BFD04) and not updated
    MCAM_BOX_KEEP,     // DeadLeft/Right/Down/Up (an empty cam_cb), Kirby's ThrowHi pair: unchanged
    MCAM_BOX_FOLLOW,   // ftCamera_UpdateCameraBox: on the fighter, extents from its facing
    MCAM_BOX_STAR,     // DeadUpStar, DeadUpFall: ftCamera_80076320 (the box at the top blast line)
    MCAM_BOX_AT,       // Rebirth: ftCo_Rebirth_Cam puts the box at `pos` (the platform's end point)
    MCAM_BOX_FIXED,    // a stage object's subject: at `pos`, extents data[0..3] (left, right, up, down), set
                       // with no easing when it's made (`spawn`), active while data[4] != 0
} MeleeCamBox;

// One fighter's input for a tick.
typedef struct MeleeCamFighter {
    u8 box;            // MeleeCamBox
    bool spawn;        // Fighter_Spawn ran this tick (the match start, a revival): ftCamera_80076064
    Vec2 pos;          // Fighter.cur_pos (MCAM_BOX_AT: the platform's end point, ftCo_Rebirth_Cam)
    f32 facing;        // Fighter.facing_dir
    f32 scale;         // Fighter.x34_scale.y (the player's model scale: 1 in VS)
    f32 data[6];       // ftData.x3C: y offset, front, back, up, down, forward (before scale)
} MeleeCamFighter;

typedef struct MeleeCamSubject {
    bool used, active;
    Vec2 pos;
    f32 ext[5], target[5];   // CmSubjectExtents: left, right (h), up, down, forward (v)
} MeleeCamSubject;

// CameraTransformState
typedef struct MeleeCamXform {
    Vec3 interest, target_interest, eye, target_eye;
    f32 fov, target_fov;
} MeleeCamXform;

typedef struct MeleeCamBounds { f32 x_min, y_min, x_max, y_max; s32 n; } MeleeCamBounds;

typedef struct MeleeCam {
    MeleeCamXform t;
    MeleeCamSubject sub[MCAM_MAX_SUBJECTS];
    MeleeCamBounds bounds;   // the last update's framed box (debug drawing)
    bool started;            // the match-start snap ran
} MeleeCam;

// Camera_Init's transform (the scene's CObj desc: eye (0, 40.24, 300.24), interest (0, 10, 0), fov 30).
void mcam_init(MeleeCam *c);
// The match-start snap (Camera_8002F3AC) from the fighters as they spawned, before tick 0.
void mcam_start(MeleeCam *c, const MeleeCamStage *st, const MeleeCamFighter *f, s32 n);
// A stage with a fixed camera (MeleeCamStage.fixed) is looked at from there instead (Camera_8002DDC4); the
// subjects are kept but don't move it.
// One game tick, after the fighters (their procCamera runs before the camera's proc, both at
// priority 18). f[i] is subject slot i (a stable per-fighter index), n <= MCAM_MAX_SUBJECTS. A
// first call without mcam_start snaps from this tick's inputs (a tick late: the smoothing hides it
// within a few ticks).
void mcam_step(MeleeCam *c, const MeleeCamStage *st, const MeleeCamFighter *f, s32 n);
// The depth Camera_ApplyQuake scales a quake's offset by (the bounds' z_pos of the last step: Camera_80029BC4), for
// melee_quake_translation (melee_quake.h).
f32 mcam_quake_depth(const MeleeCam *c, const MeleeCamStage *st);

// Framing constants (cm_803BCCA0, the scene CObj's aspect), for tools.
#define MCAM_ASPECT 1.2173333F
