// m64offscreen.c: a windowless video extension for m64probe (--offscreen), macOS only.
//
// The core's own video extension (SDL) opens a window for the video plugin's GL context. This one gives GLideN64 a CGL
// context with no drawable and a framebuffer object as its "default framebuffer" (VidExt_GL_GetDefaultFramebuffer), so
// the plugin renders, presents and reads its screenshots exactly as it would into a window, with no window at all.
// Installed with CoreOverrideVidExt before the video plugin is attached.
#include "m64offscreen.h"

#ifdef __APPLE__
#define GL_SILENCE_DEPRECATION
#include <OpenGL/OpenGL.h>
#include <OpenGL/gl3.h>
#include <dlfcn.h>
#include <stdio.h>

static CGLContextObj s_ctx;
static GLuint s_fbo, s_rb[2];
static int s_w, s_h;
static int s_attr[32];   // the plugin's requested attributes, given back by GetAttr
static void *s_gl;

static m64p_error os_init(void) { return M64ERR_SUCCESS; }
static m64p_error os_init_mode(m64p_render_mode mode) { return mode == M64P_RENDER_OPENGL ? M64ERR_SUCCESS : M64ERR_UNSUPPORTED; }

static void fbo_free(void)
{
    if (s_fbo) glDeleteFramebuffers(1, &s_fbo), s_fbo = 0;
    if (s_rb[0]) glDeleteRenderbuffers(2, s_rb), s_rb[0] = s_rb[1] = 0;
}

static m64p_error fbo_make(int w, int h)
{
    fbo_free();
    s_w = w, s_h = h;
    glGenRenderbuffers(2, s_rb);
    glBindRenderbuffer(GL_RENDERBUFFER, s_rb[0]);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, w, h);
    glBindRenderbuffer(GL_RENDERBUFFER, s_rb[1]);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, w, h);
    glGenFramebuffers(1, &s_fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, s_fbo);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, s_rb[0]);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, s_rb[1]);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        fprintf(stderr, "m64probe: --offscreen: the framebuffer is incomplete\n");
        return M64ERR_SYSTEM_FAIL;
    }
    glViewport(0, 0, w, h);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    return M64ERR_SUCCESS;
}

static m64p_error os_set_mode(int w, int h, int bpp, int mode, int flags)
{
    (void)bpp, (void)mode, (void)flags;
    if (!s_ctx) {
        CGLPixelFormatAttribute a[] = { kCGLPFAOpenGLProfile, (CGLPixelFormatAttribute)kCGLOGLPVersion_3_2_Core, kCGLPFAAccelerated,
                                        kCGLPFAColorSize, 24, kCGLPFAAlphaSize, 8, kCGLPFADepthSize, 24, kCGLPFAStencilSize, 8,
                                        (CGLPixelFormatAttribute)0 };
        CGLPixelFormatObj pf = NULL;
        GLint n = 0;
        if (CGLChoosePixelFormat(a, &pf, &n) != kCGLNoError || !pf) {
            fprintf(stderr, "m64probe: --offscreen: no CGL pixel format\n");
            return M64ERR_SYSTEM_FAIL;
        }
        CGLError e = CGLCreateContext(pf, NULL, &s_ctx);
        CGLDestroyPixelFormat(pf);
        if (e != kCGLNoError) {
            fprintf(stderr, "m64probe: --offscreen: CGLCreateContext failed (%d)\n", (int)e);
            return M64ERR_SYSTEM_FAIL;
        }
    }
    CGLSetCurrentContext(s_ctx);
    return fbo_make(w, h);
}

static m64p_error os_set_mode_rate(int w, int h, int rate, int bpp, int mode, int flags)
{
    (void)rate;
    return os_set_mode(w, h, bpp, mode, flags);
}

static m64p_error os_quit(void)
{
    if (s_ctx) {
        CGLSetCurrentContext(s_ctx);
        fbo_free();
        CGLSetCurrentContext(NULL);
        CGLDestroyContext(s_ctx);
        s_ctx = NULL;
    }
    return M64ERR_SUCCESS;
}

static m64p_error os_list_modes(m64p_2d_size *s, int *n) { (void)s, *n = 0; return M64ERR_UNSUPPORTED; }
static m64p_error os_list_rates(m64p_2d_size s, int *n, int *r) { (void)s, (void)r, *n = 0; return M64ERR_UNSUPPORTED; }

static m64p_function os_get_proc(const char *name)
{
    if (!s_gl) s_gl = dlopen("/System/Library/Frameworks/OpenGL.framework/OpenGL", RTLD_LAZY | RTLD_LOCAL);
    return s_gl ? (m64p_function)dlsym(s_gl, name) : NULL;
}

static m64p_error os_set_attr(m64p_GLattr a, int v)
{
    if ((unsigned)a < sizeof s_attr / sizeof s_attr[0]) s_attr[a] = v;
    return M64ERR_SUCCESS;
}

static m64p_error os_get_attr(m64p_GLattr a, int *v)
{
    switch (a) {
    case M64P_GL_CONTEXT_MAJOR_VERSION: *v = 3; return M64ERR_SUCCESS;
    case M64P_GL_CONTEXT_MINOR_VERSION: *v = 3; return M64ERR_SUCCESS;
    case M64P_GL_CONTEXT_PROFILE_MASK: *v = M64P_GL_CONTEXT_PROFILE_CORE; return M64ERR_SUCCESS;
    default:
        if ((unsigned)a < sizeof s_attr / sizeof s_attr[0]) { *v = s_attr[a]; return M64ERR_SUCCESS; }
        return M64ERR_INPUT_INVALID;
    }
}

static m64p_error os_swap(void)
{
    glFlush();
    return M64ERR_SUCCESS;
}

static m64p_error os_caption(const char *t) { (void)t; return M64ERR_SUCCESS; }
static m64p_error os_toggle_fs(void) { return M64ERR_SUCCESS; }

static m64p_error os_resize(int w, int h)
{
    if (!s_ctx) return M64ERR_NOT_INIT;
    if (w == s_w && h == s_h) return M64ERR_SUCCESS;
    CGLSetCurrentContext(s_ctx);
    return fbo_make(w, h);
}

static uint32_t os_default_fb(void) { return s_fbo; }
static m64p_error os_vk_surface(void **s, void *i) { (void)s, (void)i; return M64ERR_UNSUPPORTED; }
static m64p_error os_vk_ext(const char **e[], uint32_t *n) { (void)e, *n = 0; return M64ERR_UNSUPPORTED; }

int m64_offscreen_install(ptr_CoreOverrideVidExt override)
{
    static m64p_video_extension_functions f = {
        17, os_init, os_quit, os_list_modes, os_list_rates, os_set_mode, os_set_mode_rate, os_get_proc, os_set_attr, os_get_attr,
        os_swap, os_caption, os_toggle_fs, os_resize, os_default_fb, os_init_mode, os_vk_surface, os_vk_ext,
    };
    return override && override(&f) == M64ERR_SUCCESS;
}

#else

int m64_offscreen_install(ptr_CoreOverrideVidExt override)
{
    (void)override;
    return 0;
}

#endif
