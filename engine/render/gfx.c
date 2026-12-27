// gfx.c — the gfx seam's dispatcher: picks a backend (gfx_gl.c or gfx_gpu.c) and forwards the calls (gfx.h).
#include "gfx.h"
#include "gfx_backend.h"
#include "gfx_gl.h"

#include <string.h>

static const GfxBackendOps *g_ops = &gfx_gl_ops;
bool gfx_gl_active = true;

static bool g_auto;   // the backend was not asked for (SM_GFX unset): the default, which may fall back
static const char *g_why = "the default";   // why this backend (gfx_backend_reason)

void gfx_backend_select_from_env(void)
{
    const char *e = SDL_getenv("SM_GFX");
    g_ops = &gfx_gl_ops;
    gfx_gl_active = true;
    g_auto = false;
    g_why = "SM_GFX=gl";
    if (e && e[0] && !SDL_strcasecmp(e, "gl")) return;
    if (!e || !e[0] || !SDL_strcasecmp(e, "gpu")) {
#ifdef SM_GPU
        g_ops = &gfx_gpu_ops;
        gfx_gl_active = false;
        g_auto = !e || !e[0];
        g_why = g_auto ? "the default" : "SM_GFX=gpu";
#else
        g_why = "the SDL_GPU backend is not in this build";
        if (e && e[0]) SDL_Log("gfx: SM_GFX=gpu: the SDL_GPU backend is not built (CMake SM_GPU is OFF: glslang or SPIRV-Cross missing); using gl");
#endif
        return;
    }
    SDL_Log("gfx: SM_GFX=%s is not gl or gpu; using gpu where built, else gl", e);
#ifdef SM_GPU
    g_ops = &gfx_gpu_ops;
    gfx_gl_active = false;
    g_auto = true;
    g_why = "the default";
#else
    g_why = "the SDL_GPU backend is not in this build";
#endif
}

bool gfx_backend_is_auto(void) { return g_auto; }

void gfx_backend_force_gl(void)
{
    g_ops = &gfx_gl_ops;
    gfx_gl_active = true;
    g_auto = false;
    g_why = "the fallback: no SDL_GPU device here";
}

void gfx_backend_force_gl_because(const char *why)
{
    gfx_backend_force_gl();
    g_why = why;
}

const char *gfx_backend_reason(void) { return g_why; }

#ifdef SM_GPU
const char *gfx_gpu_lost_why(void);   // (gfx_gpu.c)
#endif

const char *gfx_device_lost(void)
{
#ifdef SM_GPU
    if (!gfx_gl_active) return gfx_gpu_lost_why();
#endif
    return NULL;
}

const char *gfx_backend_name(void) { return g_ops->name; }

bool gfx_gl_guard_skip(const char *what)
{
    enum { MAXSEEN = 48 };
    static const char *seen[MAXSEEN];   // (string literals: compared by content, remembered by pointer)
    static int nseen;
    for (int i = 0; i < nseen; i++)
        if (seen[i] == what || !strcmp(seen[i], what)) return false;
    if (nseen < MAXSEEN) seen[nseen++] = what;
    SDL_Log("gpu backend: %s not ported yet", what);
    return false;
}

void gfx_pre_window_setup(void) { g_ops->pre_window_setup(); }
SDL_WindowFlags gfx_window_flags(void) { return g_ops->window_flags(); }
void gfx_headless_hints(void) { g_ops->headless_hints(); }
GfxDevice *gfx_device_create(SDL_Window *win, bool vsync) { return g_ops->device_create(win, vsync); }
void gfx_clear(f32 r, f32 g, f32 b) { g_ops->clear(r, g, b); }

#define DEV_OPS(dev) ((dev)->ops)
bool gfx_set_offscreen(GfxDevice *dev, u32 w, u32 h) { return dev && w && h && DEV_OPS(dev)->set_offscreen(dev, w, h); }
void gfx_device_destroy(GfxDevice *dev)
{
    if (dev) DEV_OPS(dev)->device_destroy(dev);
}
const char *gfx_device_driver(GfxDevice *dev) { return DEV_OPS(dev)->device_driver(dev); }
void gfx_set_vsync(GfxDevice *dev, bool on) { DEV_OPS(dev)->set_vsync(dev, on); }
bool gfx_set_swap_interval(GfxDevice *dev, s32 n) { return DEV_OPS(dev)->set_swap_interval ? DEV_OPS(dev)->set_swap_interval(dev, n) : n <= 1; }
void *gfx_native_context(GfxDevice *dev) { return DEV_OPS(dev)->native_context(dev); }
GfxFrameResult gfx_frame_begin(GfxDevice *dev, u32 *w, u32 *h) { return DEV_OPS(dev)->frame_begin(dev, w, h); }
void gfx_frame_submit(GfxDevice *dev) { DEV_OPS(dev)->frame_submit(dev); }
void gfx_set_gpu_sync(GfxDevice *dev, bool on) { DEV_OPS(dev)->set_gpu_sync(dev, on); }
void gfx_set_frame_limiter(GfxDevice *dev, bool on) { DEV_OPS(dev)->set_frame_limiter(dev, on); }
void gfx_last_submit(const GfxDevice *dev, u64 *swap_ns, u64 *sync_ns) { DEV_OPS(dev)->last_submit(dev, swap_ns, sync_ns); }
u64 gfx_last_pace(const GfxDevice *dev) { return DEV_OPS(dev)->last_pace(dev); }
bool gfx_read_pixels(GfxDevice *dev, u32 w, u32 h, void *rgba)
{
    // (the gl backend reads the bound framebuffer even without a device: a tool with its own context)
    return dev ? DEV_OPS(dev)->read_pixels(dev, w, h, rgba) : gfx_gl_ops.read_pixels(NULL, w, h, rgba);
}

GfxTarget *gfx_target_create(GfxDevice *dev, u32 w, u32 h, GfxFormat fmt, bool depth)
{
    return dev && w && h ? DEV_OPS(dev)->target_create(dev, w, h, fmt, depth) : NULL;
}
void gfx_target_destroy(GfxDevice *dev, GfxTarget *t)
{
    if (dev && t) DEV_OPS(dev)->target_destroy(dev, t);
}
GfxTarget *gfx_screen_target(GfxDevice *dev) { return DEV_OPS(dev)->screen_target(dev); }
void gfx_target_size(const GfxTarget *t, u32 *w, u32 *h)
{
    // (both backends keep w, h first in their GfxTarget)
    g_ops->target_size(t, w, h);
}
bool gfx_target_read(GfxDevice *dev, GfxTarget *t, void *dst) { return dev && t && dst && DEV_OPS(dev)->target_read(dev, t, dst); }
bool gfx_pass_begin(GfxDevice *dev, const GfxPassDesc *pd) { return dev && pd && DEV_OPS(dev)->pass_begin(dev, pd); }
void gfx_pass_end(GfxDevice *dev) { DEV_OPS(dev)->pass_end(dev); }

static GfxNoteFn g_miss_hook;
void gfx_set_miss_hook(GfxNoteFn fn) { g_miss_hook = fn; }
void gfx_miss_notify(const char *what, f64 ms)
{
    GfxNoteFn fn = g_miss_hook;
    if (fn) fn(what, ms);
}

void gfx_overlay_state(void)
{
    if (gfx_gl_active) gfx_gl_overlay_state();
}
