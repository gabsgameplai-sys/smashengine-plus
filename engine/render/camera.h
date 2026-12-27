// camera.h — debug camera: an orthographic follow-fit of every fighter (slosh src/camera.c).
//
// Presentation only, never sim: it reads interpolated positions and the wall clock for damping.
// camera_frame is pure (no clock), so it can be tested headless. A game's own camera replaces it
// where one exists (FRONTEND §3.5): Melee's (melee_camera.h, matchcam.h) draws through CameraPersp below.
#pragma once
#include "sm_stage.h"

#define CAMERA_ASPECT (16.0F / 9.0F)

typedef struct CameraBox { f32 left, right, bottom, top; } CameraBox;   // canonical units

typedef struct Camera {
    Vec2 center, half;   // 16:9 content box
    bool init;           // first update snaps
} Camera;

typedef struct CameraParams {
    f32 margin;          // padding around the targets, fraction of the targets' height (>= min)
    f32 margin_min;      // canonical units
    f32 min_half_y;      // closest zoom
    f32 pan_tau, zoom_tau; // seconds
} CameraParams;

CameraParams camera_default_params(void);

// Pure: target boxes (n may be 0: frame the whole limit) -> 16:9 content box, kept inside limit.
void camera_frame(const CameraParams *p, const CameraBox *t, s32 n, CameraBox limit, Vec2 *center, Vec2 *half);
// Damp toward camera_frame's answer (framerate independent). dt in seconds.
void camera_update(Camera *cam, const CameraParams *p, const CameraBox *t, s32 n, CameraBox limit, f32 dt);
// Damp toward a box framed elsewhere (a game's own framing: ssb64cam.h), as camera_update does.
void camera_update_box(Camera *cam, const CameraParams *p, Vec2 center, Vec2 half, f32 dt);
// A 16:9 box made no bigger than the limit and slid inside it (camera_frame's last step).
void camera_fit_limit(CameraBox limit, Vec2 *center, Vec2 *half);
// The content box expanded to a window's aspect.
void camera_view(const Camera *cam, u32 fb_w, u32 fb_h, Vec2 *center, Vec2 *half);
// World (canonical) -> UI space (uidl.h), for HUD labels that follow a fighter. Uses the same
// aspect fit as ui_render, so labels land on the fighter at any window size.
Vec2 camera_world_to_ui(Vec2 center, Vec2 half, u32 fb_w, u32 fb_h, Vec2 p);

// --- a game's perspective match camera (Melee's: engine/render/melee_camera.h) ---------------------
// Eye and interest in the stage game's units; up is +y (HSD's CObj with no roll). The vertical fov
// is the game's and the width follows the window (the game frames for its own 4:3 CObj, so a wider
// window shows more at the sides). Planes: near 1, far 20000 (the game's 0.1 / 16384, near raised
// for depth precision).
// `up` (zero, the default of an initialiser that leaves it out: +y) rolls the view; camera_persp_matrices honours it (the MLG final blow's rumble).
typedef struct CameraPersp { Vec3 eye, at; f32 fovy_deg; Vec3 up; } CameraPersp;
// Its view and projection (column-major) for a window of this aspect, and the view-projection of
// canonical units (the stage game's units times unit_scale) for ddraw_flush_vp and the HUD.
void camera_persp_matrices(const CameraPersp *c, f32 aspect, f32 unit_scale, f32 view[16], f32 proj[16], f32 canon_vp[16]);
// World (canonical, z = 0) -> UI space through a view-projection, as camera_world_to_ui does for
// the orthographic camera.
Vec2 camera_world_to_ui_vp(const f32 view_proj[16], u32 fb_w, u32 fb_h, Vec2 p);
