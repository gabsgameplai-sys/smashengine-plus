// perfgl.h — the GL backend's parts of the performance governor (frontend/app/perfgov.h; research/perf/auto_settings.md): the
// frame's GPU time from timestamp queries, the match scene drawn at a lower resolution and scaled up, and the first launch's probe.
//
// Presentation only: nothing here reads or writes the session, so the sim, its replays and netplay never depend on it. Every
// function is a no-op (or returns false / < 0) on the SDL_GPU backend.
#pragma once
#include "sm_types.h"

// The frame's GPU timeline from perfgl_frame_begin to perfgl_frame_end (GL_TIMESTAMP queries on a ring, read back a few frames
// later, so it never waits on the GPU). It is the GPU's busy time, or the time it waited for this frame's commands when the
// frame is bound by the CPU's submission: the frame's cost without the swap's wait for the display.
void perfgl_frame_begin(void);
void perfgl_frame_end(void);
// The newest completed frame's GPU ms (< 0: none yet, or not on gl).
f32 perfgl_gpu_ms(void);

// The scene at a lower resolution: begin makes a w x h target (made or resized as needed) "the screen" (gfx_gl_screen_fbo),
// binds it with its viewport and clears it (colour r, g, b; depth 1; stencil 0). end scales it into the real screen, bilinear,
// full_w x full_h, and makes that the screen again. begin false: not on gl or no target (draw as usual and skip end).
bool perfgl_scene_begin(u32 w, u32 h, f32 r, f32 g, f32 b);
void perfgl_scene_end(u32 full_w, u32 full_h);
// Is a scaled scene open (between a true perfgl_scene_begin and its end)?
bool perfgl_scene_open(void);

// The probe (a fraction of a second, nothing shown): a fill workload (PERFGL_PROBE_PASSES full-screen passes of a shader of fixed
// cost into a 1280 x 720 target, blended) and a submission one (PERFGL_PROBE_DRAWS small draws, each with its own uniform), each
// timed to completion, the best of three. False: not on gl.
#define PERFGL_PROBE_PASSES 8
#define PERFGL_PROBE_DRAWS 3000
bool perfgl_probe(f32 *fill_ms, f32 *submit_ms);
// The GL renderer and version strings as one ("" off gl): the probe is run again when it changes (a new GPU or driver).
const char *perfgl_renderer(void);
