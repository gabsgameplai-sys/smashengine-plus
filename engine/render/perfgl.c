// perfgl.c — the governor's GL parts: frame GPU time, the scaled scene, the probe (perfgl.h).
#include "perfgl.h"

#include <SDL3/SDL.h>
#include <stdio.h>
#include <string.h>

#include "gfx.h"
#include "gfx_gl.h"
#ifdef SM_GPU
#include "gfx_gpu.h"
#include "gfx_gpu2d.h"
#endif

// ============================================================================ the frame's GPU time =================================

#define RING 4   // frames in flight before a frame's two timestamps are read

static struct {
    bool made, failed;
    GLuint q[RING][2];
    bool pending[RING];
    u32 cur;
    bool open;
    f32 last_ms;
} T = { .last_ms = -1.0F };

void perfgl_frame_begin(void)
{
    if (!gfx_backend_is_gl() || T.failed) return;
    if (!T.made) {
        glGenQueries(RING * 2, &T.q[0][0]);
        T.made = true;
        if (glGetError() != GL_NO_ERROR) {
            T.failed = true;
            return;
        }
    }
    const u32 i = T.cur;
    if (T.pending[i]) {   // (this slot's last frame: read it if done, else drop it; never wait)
        GLint ok = 0;
        glGetQueryObjectiv(T.q[i][1], GL_QUERY_RESULT_AVAILABLE, &ok);
        if (ok) {
            GLuint64 a = 0, b = 0;
            glGetQueryObjectui64v(T.q[i][0], GL_QUERY_RESULT, &a);
            glGetQueryObjectui64v(T.q[i][1], GL_QUERY_RESULT, &b);
            if (b >= a) T.last_ms = (f32)((f64)(b - a) * 1e-6);
        }
        T.pending[i] = false;
    }
    glQueryCounter(T.q[i][0], GL_TIMESTAMP);
    T.open = true;
}

void perfgl_frame_end(void)
{
    if (!T.open) return;
    glQueryCounter(T.q[T.cur][1], GL_TIMESTAMP);
    T.pending[T.cur] = true;
    T.cur = (T.cur + 1) % RING;
    T.open = false;
}

f32 perfgl_gpu_ms(void) { return gfx_backend_is_gl() ? T.last_ms : -1.0F; }

// ============================================================================ the scaled scene =====================================

static struct {
    GLuint fbo, col, dep;
    u32 w, h;
    GLuint prev;
    bool open;
} S;

bool perfgl_scene_begin(u32 w, u32 h, f32 r, f32 g, f32 b)
{
    if (!gfx_backend_is_gl() || !w || !h || S.open) return false;
    if (!S.fbo || S.w != w || S.h != h) {
        if (!S.fbo) glGenFramebuffers(1, &S.fbo), glGenRenderbuffers(1, &S.col), glGenRenderbuffers(1, &S.dep);
        // (as the headless offscreen screen, gfx_gl.c gl_set_offscreen: no alpha, so destination alpha reads 1 as the window's does)
        glBindRenderbuffer(GL_RENDERBUFFER, S.col);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_RGB8, (GLsizei)w, (GLsizei)h);
        glBindRenderbuffer(GL_RENDERBUFFER, S.dep);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, (GLsizei)w, (GLsizei)h);
        glBindRenderbuffer(GL_RENDERBUFFER, 0);
        glBindFramebuffer(GL_FRAMEBUFFER, S.fbo);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, S.col);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, S.dep);
        const GLenum st = glCheckFramebufferStatus(GL_FRAMEBUFFER);
        glBindFramebuffer(GL_FRAMEBUFFER, gfx_gl_screen_fbo);
        if (st != GL_FRAMEBUFFER_COMPLETE) {
            SDL_Log("perfgl: scene target %ux%u incomplete", w, h);
            glDeleteFramebuffers(1, &S.fbo);
            glDeleteRenderbuffers(1, &S.col);
            glDeleteRenderbuffers(1, &S.dep);
            S.fbo = S.col = S.dep = 0, S.w = S.h = 0;
            return false;
        }
        S.w = w, S.h = h;
    }
    S.prev = gfx_gl_screen_fbo;
    gfx_gl_screen_fbo = S.fbo;
    glBindFramebuffer(GL_FRAMEBUFFER, S.fbo);
    glDisable(GL_SCISSOR_TEST);
    glViewport(0, 0, (GLsizei)w, (GLsizei)h);
    glClearColor(r, g, b, 1.0F);
    glDepthMask(GL_TRUE);
    glClearDepth(1.0);
    glClearStencil(0);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    S.open = true;
    return true;
}

void perfgl_scene_end(u32 full_w, u32 full_h)
{
    if (!S.open) return;
    S.open = false;
    gfx_gl_screen_fbo = S.prev;
    glDisable(GL_SCISSOR_TEST);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, S.fbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, S.prev);
    glBlitFramebuffer(0, 0, (GLint)S.w, (GLint)S.h, 0, 0, (GLint)full_w, (GLint)full_h, GL_COLOR_BUFFER_BIT, GL_LINEAR);
    glBindFramebuffer(GL_FRAMEBUFFER, S.prev);
    glViewport(0, 0, (GLsizei)full_w, (GLsizei)full_h);
}

bool perfgl_scene_open(void) { return S.open; }

// ============================================================================ the probe ============================================

// A fragment shader of fixed cost (a few dozen dependent ALU steps and two texture reads a pixel), blended over the target: about
// what a lit, textured stage pixel costs. The submission half draws one small triangle per draw with its own uniform.
static const char *const kProbeSrc =
    "#ifdef VERTEX\n"
    "uniform vec4 u_r;\n"
    "out vec2 v_uv;\n"
    "void main() { vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2)); v_uv = p;\n"
    "  gl_Position = vec4(u_r.xy + (p * 2.0 - 1.0) * u_r.zw, 0.0, 1.0); }\n"
    "#endif\n"
    "#ifdef FRAGMENT\n"
    "in vec2 v_uv;\n"
    "uniform sampler2D u_t;\n"
    "uniform float u_k;\n"
    "layout(location = 0) out vec4 o;\n"
    "void main() {\n"
    "  vec3 c = vec3(v_uv, u_k);\n"
    "  for (int i = 0; i < 16; i++) c = fract(c * 1.37 + c.yzx * c.zxy + vec3(0.13, 0.29, 0.41));\n"
    "  c += texture(u_t, v_uv * 3.0 + c.xy * 0.1).rgb + texture(u_t, v_uv.yx * 2.0).rgb;\n"
    "  o = vec4(c * 0.25, 0.5);\n"
    "}\n"
    "#endif\n";

static const char *s_renderer;

#ifdef SM_GPU
// The probe on SDL_GPU: the same body (the dialect gives the loose uniforms a block per stage), the same two workloads into a
// 1280 x 720 RGBA8 target on a command buffer of its own, each timed from its recording to its fence (as glFinish bounds GL's).
static bool probe_gpu(f32 *fill_ms, f32 *submit_ms)
{
    GfxDevice *g = gfx_gpu_current();
    if (!g) return false;
    SDL_GPUDevice *dev = gfx_gpu_device(g);
    GfxProgram *prog = NULL;
    if (!gpu2d_compile(g, kProbeSrc, "perf probe", &prog)) return false;
    enum { W = 1280, H = 720, TS = 256 };
    static u8 texels[TS * TS * 4];
    for (u32 i = 0; i < TS * TS * 4; i++) texels[i] = (u8)((i * 2654435761u) >> 24);
    SDL_GPUTextureCreateInfo ti;
    SDL_zero(ti);
    ti.type = SDL_GPU_TEXTURETYPE_2D, ti.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, ti.layer_count_or_depth = 1, ti.num_levels = 1;
    ti.width = TS, ti.height = TS, ti.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    SDL_GPUTexture *tex = SDL_CreateGPUTexture(dev, &ti);
    ti.width = W, ti.height = H, ti.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
    SDL_GPUTexture *col = SDL_CreateGPUTexture(dev, &ti);
    SDL_GPUTextureRegion reg = { .texture = tex, .w = TS, .h = TS, .d = 1 };
    GfxVertexLayout lay;
    SDL_zero(lay);
    GfxState st = gpu2d_state(SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREFORMAT_INVALID, GFX_PRIM_TRIANGLES, G2D_ALPHA);
    SDL_GPUGraphicsPipeline *pl = tex && col ? gfx_pipeline_get_sync(gfx_gpu_pipelines(g), prog, &lay, &st) : NULL;
    const int slot = gfx_program_sampler(prog, GFX_STAGE_FRAGMENT, "u_t");
    bool ok = pl && slot >= 0 && gfx_gpu_upload_texture_now(g, &reg, texels, sizeof texels);
    f64 best_fill = 1e9, best_sub = 1e9;
    for (int run = 0; run < 4 && ok; run++) {   // (the first run warms the driver: it isn't counted)
        u64 t[3];
        for (int part = 0; part < 2 && ok; part++) {
            t[part] = SDL_GetTicksNS();
            SDL_GPUCommandBuffer *cb = SDL_AcquireGPUCommandBuffer(dev);
            SDL_GPUColorTargetInfo ct;
            SDL_zero(ct);
            ct.texture = col, ct.load_op = part ? SDL_GPU_LOADOP_LOAD : SDL_GPU_LOADOP_CLEAR, ct.store_op = SDL_GPU_STOREOP_STORE;
            ct.clear_color.a = 1.0F;
            SDL_GPURenderPass *rp = cb ? SDL_BeginGPURenderPass(cb, &ct, 1, NULL) : NULL;
            if (!rp) {
                if (cb) SDL_CancelGPUCommandBuffer(cb);
                ok = false;
                break;
            }
            SDL_BindGPUGraphicsPipeline(rp, pl);
            SDL_GPUTextureSamplerBinding tb = { tex, gfx_gpu_sampler(g, true, false, true) };
            SDL_BindGPUFragmentSamplers(rp, (Uint32)slot, &tb, 1);
            Gpu2DBlocks u;
            gpu2d_blocks_init(&u);
            const int n = part ? PERFGL_PROBE_DRAWS : PERFGL_PROBE_PASSES;
            for (int d = 0; d < n; d++) {
                const f32 r[4] = { part ? (f32)(d % 50) / 25.0F - 1.0F : 0.0F, part ? (f32)(d / 50 % 50) / 25.0F - 1.0F : 0.0F,
                                   part ? 0.004F : 1.0F, part ? 0.004F : 1.0F };
                const f32 k = part ? (f32)d : (f32)d * 0.125F;
                gpu2d_set(&u, prog, GFX_STAGE_VERTEX, "u_r", r, 16);
                gpu2d_set(&u, prog, GFX_STAGE_FRAGMENT, "u_k", &k, 4);
                gpu2d_push(cb, prog, &u);
                SDL_DrawGPUPrimitives(rp, 3, 1, 0, 0);
            }
            SDL_EndGPURenderPass(rp);
            SDL_GPUFence *f = SDL_SubmitGPUCommandBufferAndAcquireFence(cb);
            if (!f) {
                ok = false;
                break;
            }
            SDL_WaitForGPUFences(dev, true, &f, 1);
            SDL_ReleaseGPUFence(dev, f);
        }
        t[2] = SDL_GetTicksNS();
        if (ok && run) {
            const f64 fl = (f64)(t[1] - t[0]) * 1e-6, sb = (f64)(t[2] - t[1]) * 1e-6;
            if (fl < best_fill) best_fill = fl;
            if (sb < best_sub) best_sub = sb;
        }
    }
    if (ok) *fill_ms = (f32)best_fill, *submit_ms = (f32)best_sub;
    if (tex) SDL_ReleaseGPUTexture(dev, tex);
    if (col) SDL_ReleaseGPUTexture(dev, col);
    gfx_program_destroy(dev, prog);
    return ok;
}

// The SDL_GPU device as "SDL_GPU <driver> | <device> | <driver version>" (SDL's properties: a new GPU or driver probes again).
static const char *renderer_gpu(void)
{
    GfxDevice *g = gfx_gpu_current();
    return g ? gfx_gpu_renderer_string(g) : "sdl_gpu";
}
#endif

const char *perfgl_renderer(void)
{
    static char buf[256];
#ifdef SM_GPU
    if (!gfx_backend_is_gl()) return renderer_gpu();
#endif
    if (!gfx_backend_is_gl()) return "";
    if (!s_renderer) {
        const char *r = (const char *)glGetString(GL_RENDERER), *v = (const char *)glGetString(GL_VERSION);
        snprintf(buf, sizeof buf, "%s | %s", r ? r : "?", v ? v : "?");
        for (char *p = buf; *p; p++)
            if (*p == '\n' || *p == '\r' || *p == '=') *p = ' ';
        s_renderer = buf;
    }
    return s_renderer;
}

bool perfgl_probe(f32 *fill_ms, f32 *submit_ms)
{
    *fill_ms = *submit_ms = -1.0F;
#ifdef SM_GPU
    if (!gfx_backend_is_gl()) return probe_gpu(fill_ms, submit_ms);
#endif
    if (!gfx_backend_is_gl()) return false;
    GLuint prog = gfx_gl_program(kProbeSrc, "perfgl probe");
    if (!prog) return false;
    enum { W = 1280, H = 720, TS = 256 };
    GLint prev_vao = 0, prev_vp[4];
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &prev_vao);
    glGetIntegerv(GL_VIEWPORT, prev_vp);
    GLuint vao, tex, fbo, col;
    glGenVertexArrays(1, &vao);
    glGenTextures(1, &tex);
    glGenTextures(1, &col);
    glGenFramebuffers(1, &fbo);
    static u8 texels[TS * TS * 4];
    for (u32 i = 0; i < TS * TS * 4; i++) texels[i] = (u8)((i * 2654435761u) >> 24);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, TS, TS, 0, GL_RGBA, GL_UNSIGNED_BYTE, texels);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glBindTexture(GL_TEXTURE_2D, col);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, W, H, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, col, 0);
    bool ok = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    if (ok) {
        glViewport(0, 0, W, H);
        glDisable(GL_SCISSOR_TEST);
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_CULL_FACE);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glUseProgram(prog);
        glBindVertexArray(vao);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, tex);
        glUniform1i(glGetUniformLocation(prog, "u_t"), 0);
        const GLint ur = glGetUniformLocation(prog, "u_r"), uk = glGetUniformLocation(prog, "u_k");
        f64 best_fill = 1e9, best_sub = 1e9;
        for (int run = 0; run < 4; run++) {   // (the first run warms the driver: it isn't counted)
            glClearColor(0.0F, 0.0F, 0.0F, 1.0F);
            glClear(GL_COLOR_BUFFER_BIT);
            glFinish();
            u64 t0 = SDL_GetTicksNS();
            glUniform4f(ur, 0.0F, 0.0F, 1.0F, 1.0F);
            for (int p = 0; p < PERFGL_PROBE_PASSES; p++) {
                glUniform1f(uk, (f32)p * 0.125F);
                glDrawArrays(GL_TRIANGLES, 0, 3);
            }
            glFinish();
            u64 t1 = SDL_GetTicksNS();
            for (int d = 0; d < PERFGL_PROBE_DRAWS; d++) {
                const f32 x = (f32)(d % 50) / 25.0F - 1.0F, y = (f32)(d / 50 % 50) / 25.0F - 1.0F;
                glUniform4f(ur, x, y, 0.004F, 0.004F);
                glUniform1f(uk, (f32)d);
                glDrawArrays(GL_TRIANGLES, 0, 3);
            }
            glFinish();
            u64 t2 = SDL_GetTicksNS();
            if (run) {
                const f64 f = (f64)(t1 - t0) * 1e-6, s = (f64)(t2 - t1) * 1e-6;
                if (f < best_fill) best_fill = f;
                if (s < best_sub) best_sub = s;
            }
        }
        *fill_ms = (f32)best_fill, *submit_ms = (f32)best_sub;
        glDisable(GL_BLEND);
        glUseProgram(0);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, gfx_gl_screen_fbo);
    glBindVertexArray((GLuint)prev_vao);
    glBindTexture(GL_TEXTURE_2D, 0);
    glViewport(prev_vp[0], prev_vp[1], prev_vp[2], prev_vp[3]);
    glDeleteFramebuffers(1, &fbo);
    glDeleteTextures(1, &col);
    glDeleteTextures(1, &tex);
    glDeleteVertexArrays(1, &vao);
    glDeleteProgram(prog);
    return ok;
}
