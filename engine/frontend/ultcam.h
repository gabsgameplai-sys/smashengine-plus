// ultcam.h — Ultimate's match camera's inputs from a World and the stage's files (FRONTEND §3.5).
//
// The camera is Brawl's controller (engine/render/brawl_camera.h, claim ult.camera.brawl-controller): the same subject box,
// distance, tilt, yaw and smoothing, with Ultimate's stage parameters and its 16:9 framing. This fills it:
//   - the stage: the LVD's camera range and blast zone (the World's stage) and the stage's .stprm (stage/<folder>/<form>/param:
//     normal_camera_fov, normal_camera_min_distance / max_distance, normal_camera_vertical_angle, swing_rate_x / y,
//     normal_camera_center_x / y / z, camera_offset_y_*), read once per stage through the import loader (ult_cam_stage_params);
//   - the subjects: each Ultimate fighter's fighter_param camera_range_front / back / up / down / center_y, mirrored with its
//     facing, placed at its camera centre (center_y above the feet: the bubble scales up / down about it, claim
//     ult.camera.subject-centre); a fighter that is down (Dead, Standby) leaves its KO subject where it was lost, which in Rebirth eases to the
//     revival point (claim ult.camera.ko-subject, as Brawl's brawl.camera.ko-subject).
//
// Presentation, never sim: it reads the World and keeps its own memory (UltCamFeed) outside it; nothing here is snapshotted.
#pragma once
#include "brawl_camera.h"
#include "sm_sim.h"

// A stage's camera parameters (.stprm), degrees. ok: read from the stage's file (else Final Destination's, the defaults).
typedef struct UltCamStageParams {
    bool ok;
    f32 fov, min_dist, max_dist, tilt_deg, swing_x, swing_y, centre[3];
    f32 off_y[4];   // camera_offset_y_min_distance, _min, _max_distance, _max (claim ult.camera.offset-y)
} UltCamStageParams;

// The parameters of Ultimate stage `stage_id` (a match id: "fd", "smashville:battle", ...), cached per stage. Without the
// import loader (tools, tests) or the file, Final Destination's (fov 30, 83..1000, -5 degrees, swing 0.1 / 0).
void ult_cam_stage_params(const char *stage_id, UltCamStageParams *out);

// The controller's stage block for World `w` on an Ultimate stage (false on another game's stage).
bool ult_cam_stage(const World *w, const UltCamStageParams *sp, BrawlCamStage *out);

#define ULT_CAM_FIGHTERS 16  // port + 8 x partner
typedef struct UltCamSlot {
    bool seen;
    Vec2 ko;             // the KO subject's place
} UltCamSlot;
typedef struct UltCamFeed { UltCamSlot f[ULT_CAM_FIGHTERS]; } UltCamFeed;
void ult_cam_feed_reset(UltCamFeed *f);
// The Ultimate fighters' subjects this tick (ids 0..15 up, 16..31 the KO subjects), after the sim's tick.
s32 ult_cam_subjects(const World *w, UltCamFeed *feed, BrawlCamSubject *out, s32 max);
