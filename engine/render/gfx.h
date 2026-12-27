// gfx.h — the graphics backend seam (slosh src/gfx.c, FRONTEND §3.4).
//
// A thin seam, not an abstraction: it unifies only what the frame loop touches (device, frame
// begin/submit, the clear, a readback) and, since the SDL_GPU port (docs/sdl_gpu_port.md), the
// minimum a renderer needs to be written once per backend: render targets and passes. Each render
// consumer is split by FILE into a shared half (geometry, batches: ddraw.c, ui_render.c) and a
// backend half (ddraw_gl.c, ui_render_gl.c, later ddraw_gpu.c ...).
//
// Two backends live in one binary, chosen at start by SM_GFX=gl|gpu (gfx_backend_select_from_env; the
// default is gl, and a tool that never calls it stays on gl):
//   gl   GL 3.3 core / GLES 3.0 (gfx_gl.c). The existing renderers call GL directly; nothing below is
//        required of them.
//   gpu  SDL_GPU: Metal, D3D12, Vulkan (gfx_gpu.c; built when CMake finds glslang and SPIRV-Cross, SM_GPU).
//        Its backend halves use gfx_gpu.h (the command buffer, the open render pass, uploads) and
//        gfx_shader.h / gfx_pipeline.h (GLSL -> SPIR-V -> MSL, pipelines). Only files of the gpu backend
//        include those.
// A renderer with only a GL half guards its entry points with gfx_gl_guard("name") (true: go on; false:
// the gpu backend has no port of it yet, logged once) so the app never calls GL without a context.
//
// The frame loop (engine/frontend/app/main.c) stays free of platform #ifdefs: the branch lives
// in the backend files, once.
//
// Threads. Everything here is for the render (main) thread. The shader and pipeline compilers of the
// gpu backend run on worker threads of their own (gfx_shader.h).
//
// Frames and passes (the gpu backend's rules; the gl backend simply binds framebuffers):
//   gfx_frame_begin ... gfx_frame_submit bracket a frame. gfx_clear sets the screen's clear colour: the
//   gpu backend applies it as the load op of the screen's first pass (or a clear-only pass at submit), the
//   gl backend clears at once.
//   gfx_pass_begin(desc) ... gfx_pass_end draw into a target (desc.target NULL: the screen). One pass is
//   open at a time. Draws, binds and state live inside a pass; copies and uploads (gfx_gpu_upload_*) can't
//   be recorded while one is open, so the gpu backend queues them and records them in front of the next
//   pass. A pass may be opened only inside a frame (between begin and submit) for the screen; a target
//   other than the screen may also be rendered to outside a frame (bakes, thumbnails).
//   Orientation: gfx_read_pixels and gfx_target_read return rows TOP FIRST on both backends. The gl backend
//   draws with GL's bottom-left origin and clip z of -1..1; the gpu backend's are top-left and 0..1, so
//   a renderer written for the gpu backend flips what it samples out of a target (docs/sdl_gpu_spike.md Q6).
#pragma once
#include <SDL3/SDL.h>

#include "sm_types.h"

typedef struct GfxDevice GfxDevice;
typedef struct GfxTarget GfxTarget;

typedef enum GfxFrameResult {
    GFX_FRAME_OK,      // draw the frame
    GFX_FRAME_SKIP,    // nothing presentable (minimized / occluded): skip drawing, not an error
    GFX_FRAME_FAIL,    // the device is gone
} GfxFrameResult;

// ---- backend choice ---------------------------------------------------------------------------------
// Reads $SM_GFX ("gl" or "gpu"; unset or anything else is the default: gpu where built, else gl; since 2026-10-21). "gpu" in a build without SM_GPU logs "not built"
// and stays on gl. Call once, before gfx_pre_window_setup.
void gfx_backend_select_from_env(void);
// The default (SM_GFX unset, or not gl|gpu) is gpu where built: such a choice may fall back to gl if the SDL_GPU device can't be
// created (no Metal/Vulkan/D3D12 device). The app then calls gfx_backend_force_gl() and makes its window and device again.
bool gfx_backend_is_auto(void);
void gfx_backend_force_gl(void);
// The same, with the reason gfx_backend_reason gives (a string that outlives the run, e.g. a static buffer).
void gfx_backend_force_gl_because(const char *why);
// The gpu backend's device was lost this run (a GPU hang or reset: gfx_gpu.h): what failed and SDL's error; NULL otherwise and on gl.
const char *gfx_device_lost(void);
const char *gfx_backend_name(void);   // "gl" or "gpu"
const char *gfx_backend_reason(void); // why it is this one: "the default", "SM_GFX=gl", "the fallback: no SDL_GPU device here", ...
extern bool gfx_gl_active;            // true on the gl backend (gfx.c); the helpers below read it
static inline bool gfx_backend_is_gl(void) { return gfx_gl_active; }
bool gfx_gl_guard_skip(const char *what);   // (the slow half of gfx_gl_guard: logs once per `what`, returns false)
// For a GL-only entry point (an init or a draw): true on the gl backend; on another, false and, the first time per
// `what`, "gpu backend: <what> not ported yet" in the log. One load and a branch on gl: fine in a per-frame call.
static inline bool gfx_gl_guard(const char *what) { return gfx_gl_active || gfx_gl_guard_skip(what); }

// The state an overlay draw wants (alpha blending on, depth and culling off): set by the gl backend's renderers per draw; a
// no-op on the gpu backend, whose pipelines carry their state. For app code that draws through a renderer seam but must not
// include GL headers (engine/frontend/app/uitext.c).
void gfx_overlay_state(void);

// ---- device and frame -------------------------------------------------------------------------------
// Before SDL_CreateWindow: context attributes. Then the flags the window needs.
void gfx_pre_window_setup(void);
SDL_WindowFlags gfx_window_flags(void);

// Headless runs (screenshots, bakes; FRONTEND §3.5 "Headless runs"): before SDL_Init, the hints that keep the app from
// activating (macOS: a background app, no Dock icon, never frontmost; windows not activated when shown); create the
// window with SDL_WINDOW_HIDDEN; then gfx_set_offscreen draws every frame into an offscreen framebuffer of the given
// size (the window's would-be drawable) and gfx_read_pixels reads it back. A hidden window's own framebuffer is undefined
// on macOS, so a headless frame never touches it; nothing is presented. (The gpu backend doesn't even claim the window
// for its device in a headless run, and `win` may be NULL then.)
void gfx_headless_hints(void);
bool gfx_set_offscreen(GfxDevice *dev, u32 w, u32 h);

GfxDevice *gfx_device_create(SDL_Window *win, bool vsync);
void gfx_device_destroy(GfxDevice *dev);
const char *gfx_device_driver(GfxDevice *dev);
void gfx_set_vsync(GfxDevice *dev, bool on);
// With vsync on, present every n-th refresh (n >= 1; a lower frame rate locked to the display: the frame loop's FRAME RATE, perfgov.h).
// False when the backend or the driver can't (the gpu backend; a GL driver without the swap control); the interval is then 1.
bool gfx_set_swap_interval(GfxDevice *dev, s32 n);
void *gfx_native_context(GfxDevice *dev);  // SDL_GLContext for the ImGui GL3 backend (NULL on the gpu backend)

// Begin a frame: *w,*h get the drawable size in pixels. On OK the viewport is set (gl) / the screen target is ready (gpu).
GfxFrameResult gfx_frame_begin(GfxDevice *dev, u32 *w, u32 *h);
void gfx_clear(f32 r, f32 g, f32 b);
void gfx_frame_submit(GfxDevice *dev);
// Low latency: after each swap, wait until the GPU has finished the frame (glFinish; on Windows a fence
// on the frame's work), so the driver never queues frames ahead of the display and the next frame's
// input is read as late as the display allows (FRONTEND §3.9). The gpu backend waits for the frame's fence.
void gfx_set_gpu_sync(GfxDevice *dev, bool on);
// Windows, with vsync: after the swap, sleep to the next refresh boundary (FRONTEND §3.9, "Windows"), as
// the swap there doesn't wait for the display. On by default; no effect on other platforms (and, so far,
// none on the gpu backend: FRONTEND "SDL_GPU backend, phase 1").
void gfx_set_frame_limiter(GfxDevice *dev, bool on);
// The last submit's swap call and GPU wait, in ns (latency logging), and the frame limiter's sleep.
// (gpu backend: swap_ns includes the wait for the next swapchain image, which happens in gfx_frame_begin.)
void gfx_last_submit(const GfxDevice *dev, u64 *swap_ns, u64 *sync_ns);
u64 gfx_last_pace(const GfxDevice *dev);

// Read the frame just drawn (before submit) as top-down RGBA8, w*h*4 bytes. The gpu backend can read only an
// offscreen (headless) screen; a live swapchain image can't be read back (returns false).
bool gfx_read_pixels(GfxDevice *dev, u32 w, u32 h, void *rgba);

// ---- notes for the app's stutter log -----------------------------------------------------------------
// engine/render may not call engine/frontend (stutter_note), so the app installs a hook. The gpu backend calls it as
// "pipeline miss <what>" with the ms the calling thread stalled (0: the build went to a worker) whenever a pipeline was
// not ready at its first use. Any thread. stutter_note(const char *, f64) fits.
typedef void (*GfxNoteFn)(const char *what, f64 ms);
void gfx_set_miss_hook(GfxNoteFn fn);
void gfx_miss_notify(const char *what, f64 ms);

// ---- targets and passes -----------------------------------------------------------------------------
typedef enum GfxFormat {
    GFX_FMT_RGBA8,     // 4 bytes a pixel
    GFX_FMT_RGBA16F,   // 8 bytes: four IEEE halves
    GFX_FMT_RGBA32F,   // 16 bytes: four f32
} GfxFormat;

typedef enum GfxLoadOp {
    GFX_LOAD_LOAD,        // keep what the target holds (zero value: a zeroed GfxPassDesc loads)
    GFX_LOAD_CLEAR,
    GFX_LOAD_DONT_CARE,   // contents undefined, every pixel will be written
} GfxLoadOp;

typedef struct GfxPassDesc {
    GfxTarget *target;       // NULL: the screen
    GfxLoadOp color_load;
    f32 clear_color[4];
    GfxLoadOp depth_load;    // ignored when the target has no depth or no_depth is set
    f32 clear_depth;         // 1.0 is "far"
    bool no_depth;           // a colour-only pass over a target that has depth (Dear ImGui's pipelines have none)
    bool keep_depth;         // store the depth (a later pass loads it); otherwise it is discarded at the pass's end
} GfxPassDesc;

// A pass that clears colour (and depth to 1) and keeps nothing of the depth. `target` NULL: the screen.
static inline GfxPassDesc gfx_pass_clear(GfxTarget *target, f32 r, f32 g, f32 b, f32 a)
{
    GfxPassDesc d = { target, GFX_LOAD_CLEAR, { r, g, b, a }, GFX_LOAD_CLEAR, 1.0F, false, false };
    return d;
}

// An offscreen colour target with optional depth (gpu: D32F; gl: 24 bits). The colour can be sampled later
// (gfx_gpu_target_texture / gfx_gl_target_texture) and read back. Sizes are in pixels.
GfxTarget *gfx_target_create(GfxDevice *dev, u32 w, u32 h, GfxFormat fmt, bool depth);
void gfx_target_destroy(GfxDevice *dev, GfxTarget *t);
GfxTarget *gfx_screen_target(GfxDevice *dev);   // the frame's: owned by the device, never destroyed
void gfx_target_size(const GfxTarget *t, u32 *w, u32 *h);
// The colour as rows TOP FIRST, w*h*bytes-per-pixel of its format (RGBA16F: raw halves). Blocks until the GPU has
// finished everything drawn to it. False on failure.
bool gfx_target_read(GfxDevice *dev, GfxTarget *t, void *dst);
// False (logged) if a pass is already open, the target is unusable, or the screen has no frame.
bool gfx_pass_begin(GfxDevice *dev, const GfxPassDesc *pd);
void gfx_pass_end(GfxDevice *dev);
