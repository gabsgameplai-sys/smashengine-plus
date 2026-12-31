// sm4cam.h — Smash 4's match camera's inputs from a World and the stage's files (FRONTEND §3.5).
//
// The camera is Brawl's controller (engine/render/brawl_camera.h, claim sm4sh.camera.brawl-controller) with Brawl's own smoothing
// (the eye's x and y slowed while it zooms in, the 30-tick ramp of a zoom-in from rest), framed for 16:9 with the target's view kept
// whole inside the LVD camera range, and the view raised by the stage's vertical offset when the box is framed by its width (as
// Ultimate's, a smaller factor, BCAM_SM4_OFFSET_K: claim sm4sh.camera.offset-y). This fills it:
//   - the stage: the LVD's camera range and blast zone (the World's stage) and the stage's param/<Folder>_stprm.bin (field 6 fov,
//     7 / 8 min / max distance, 9 the tilt, 12 / 11 the yaw / tilt per unit, 42 .. 45 the vertical offset), read once per stage
//     through the import loader (sm4_cam_stage_params; claim sm4sh.camera.stage-params);
//   - the subjects: each Smash 4 fighter's fighter_param.bin fields 117 .. 121 (centre height, front, back, up, down: the same
//     numbers as Ultimate's camera_range_*), front / back mirrored with its facing, placed at its camera centre; a fighter that is
//     down (Dead, Standby) leaves its KO subject where it was lost, which in Rebirth eases to its platform's end point (claim
//     sm4sh.camera.ko-subject).
//
// Presentation, never sim: it reads the World and keeps its own memory (Sm4CamFeed) outside it; nothing here is snapshotted.
#pragma once
#include "brawl_camera.h"
#include "sm_sim.h"

// A stage's camera parameters (its _stprm.bin), degrees. ok: read from the stage's file (else Final Destination's, the defaults).
typedef struct Sm4CamStageParams {
    bool ok;
    f32 fov, min_dist, max_dist, tilt_deg, swing_x, swing_y, centre[3];
    f32 off_y[4];   // the vertical offset: min distance, offset there, max distance, offset there
} Sm4CamStageParams;

// The parameters of Smash 4 stage `folder` (a MatchKey stage name, assetcache.h match_sm4sh_stage: "End_f", "BattleField_f",
// "end/Gw3" for an Omega form), cached per stage. Without the import loader (tools, tests) or the file, Final Destination's.
void sm4_cam_stage_params(const char *folder, Sm4CamStageParams *out);

// The controller's stage block for World `w` on a Smash 4 stage (false on another game's stage).
bool sm4_cam_stage(const World *w, const Sm4CamStageParams *sp, BrawlCamStage *out);

#define SM4_CAM_FIGHTERS 16  // port + 8 x partner
typedef struct Sm4CamSlot {
    bool seen;
    Vec2 ko;             // the KO subject's place
} Sm4CamSlot;
typedef struct Sm4CamFeed { Sm4CamSlot f[SM4_CAM_FIGHTERS]; } Sm4CamFeed;
void sm4_cam_feed_reset(Sm4CamFeed *f);
// The Smash 4 fighters' subjects this tick (ids 0..15 up, 16..31 the KO subjects), after the sim's tick.
s32 sm4_cam_subjects(const World *w, Sm4CamFeed *feed, BrawlCamSubject *out, s32 max);
