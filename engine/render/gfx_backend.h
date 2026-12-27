// gfx_backend.h — what a gfx backend implements (gfx.c dispatches to it). Internal: only gfx.c, gfx_gl.c and gfx_gpu.c
// include it; everything else talks to gfx.h.
#pragma once
#include "gfx.h"

typedef struct GfxBackendOps {
    const char *name;   // "gl" / "gpu"
    // before the device exists (no GfxDevice yet)
    void (*pre_window_setup)(void);
    SDL_WindowFlags (*window_flags)(void);
    void (*headless_hints)(void);
    GfxDevice *(*device_create)(SDL_Window *win, bool vsync);
    void (*clear)(f32 r, f32 g, f32 b);
    // per device (dev->ops is this table)
    void (*device_destroy)(GfxDevice *dev);
    const char *(*device_driver)(GfxDevice *dev);
    bool (*set_offscreen)(GfxDevice *dev, u32 w, u32 h);
    void (*set_vsync)(GfxDevice *dev, bool on);
    void *(*native_context)(GfxDevice *dev);
    GfxFrameResult (*frame_begin)(GfxDevice *dev, u32 *w, u32 *h);
    void (*frame_submit)(GfxDevice *dev);
    void (*set_gpu_sync)(GfxDevice *dev, bool on);
    void (*set_frame_limiter)(GfxDevice *dev, bool on);
    void (*last_submit)(const GfxDevice *dev, u64 *swap_ns, u64 *sync_ns);
    u64 (*last_pace)(const GfxDevice *dev);
    bool (*read_pixels)(GfxDevice *dev, u32 w, u32 h, void *rgba);
    GfxTarget *(*target_create)(GfxDevice *dev, u32 w, u32 h, GfxFormat fmt, bool depth);
    void (*target_destroy)(GfxDevice *dev, GfxTarget *t);
    GfxTarget *(*screen_target)(GfxDevice *dev);
    void (*target_size)(const GfxTarget *t, u32 *w, u32 *h);
    bool (*target_read)(GfxDevice *dev, GfxTarget *t, void *dst);
    bool (*pass_begin)(GfxDevice *dev, const GfxPassDesc *pd);
    void (*pass_end)(GfxDevice *dev);
    // optional (NULL: unsupported): with vsync on, swap every n-th refresh (gfx_set_swap_interval)
    bool (*set_swap_interval)(GfxDevice *dev, s32 n);
} GfxBackendOps;

// Every backend's device starts with this, so gfx.c can find the table from any GfxDevice*.
struct GfxDevice {
    const GfxBackendOps *ops;
};

extern const GfxBackendOps gfx_gl_ops;
#ifdef SM_GPU
extern const GfxBackendOps gfx_gpu_ops;
#endif
