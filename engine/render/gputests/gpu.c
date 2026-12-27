// gpu.c — the SDL_GPU backend end to end, headless (engine/render/gfx_gpu.c, gfx_shader.c, gfx_pipeline.c):
//   * a device with no window, an RGBA8 target, a GLSL body compiled by gfx_shader (the dialect rewrite, glslang, SPIRV-Cross),
//     a textured quad drawn and read back with EXACT pixel comparison;
//   * blend factors and ops (a multiply with separate alpha factors, a reverse subtract), depth test, depth bias, a pass that
//     loads what an earlier one stored;
//   * the upload ring's budget, the screen's clear colour, async compile + async pipeline, the shader disk cache (second
//     compile is a hit and faster), the optimiser on and off.
// SKIPs (exit 77) when there is no SDL_GPU device (no Metal, no video driver). Usage: gfx_gpu [cache-dir] [--bench dir]
// (--bench: compile every *.glsl in dir with the optimiser off and on and print the sizes and times; not part of ctest).
#ifndef SM_GPU
#include <stdio.h>
int main(void)
{
    printf("gfx_gpu: SM_GPU is off; skipped\n");
    return 77;
}
#else
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gfx.h"
#include "gfx_gpu.h"
#include "gfx_pipeline.h"
#include "gfx_shader.h"
#include "sm_cache.h"

static int g_fail;
#define CHECK(c)                                                                \
    do {                                                                        \
        if (!(c)) {                                                             \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);                 \
            g_fail++;                                                           \
        }                                                                       \
    } while (0)


// One body, both stages: a strip of four vertices from gl_VertexID covering the target at depth u_z, a texture times a tint.
static const char *kQuad =
    "uniform sampler2D u_tex;\n"
    "uniform vec4 u_tint;\n"
    "uniform float u_z;\n"
    "#ifdef VERTEX\n"
    "out vec2 v_uv;\n"
    "void main() {\n"
    "    vec2 p = vec2(float(gl_VertexID & 1), float((gl_VertexID >> 1) & 1));\n"
    "    v_uv = p;\n"
    "    gl_Position = vec4(p * 2.0 - 1.0, u_z, 1.0);\n"
    "}\n"
    "#endif\n"
    "#ifdef FRAGMENT\n"
    "in vec2 v_uv;\n"
    "out vec4 o_col;\n"
    "void main() { o_col = texture(u_tex, vec2(v_uv.x, 1.0 - v_uv.y)) * u_tint; }\n"
    "#endif\n";

enum { W = 64, H = 64 };

typedef struct Ctx {
    GfxDevice *dev;
    SDL_GPUDevice *gd;
    GfxProgram *prog;
    GfxPipelineCache *pc;
    SDL_GPUSampler *smp;
    SDL_GPUTexture *quad_tex, *white_tex;
} Ctx;

static void px(const u8 *img, int x, int y, u8 out[4]) { memcpy(out, img + ((size_t)y * W + x) * 4, 4); }

static bool all_pixels(const u8 *img, int x0, int y0, int x1, int y1, const u8 want[4])
{
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++) {
            u8 p[4];
            px(img, x, y, p);
            if (memcmp(p, want, 4)) {
                printf("  pixel (%d,%d) = %u,%u,%u,%u, wanted %u,%u,%u,%u\n", x, y, p[0], p[1], p[2], p[3], want[0], want[1], want[2], want[3]);
                return false;
            }
        }
    return true;
}

static SDL_GPUTexture *make_tex(Ctx *c, int w, int h, const u8 *rgba)
{
    SDL_GPUTextureCreateInfo ci;
    SDL_zero(ci);
    ci.type = SDL_GPU_TEXTURETYPE_2D;
    ci.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    ci.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    ci.width = (Uint32)w, ci.height = (Uint32)h, ci.layer_count_or_depth = 1, ci.num_levels = 1;
    SDL_GPUTexture *t = SDL_CreateGPUTexture(c->gd, &ci);
    SDL_GPUTextureRegion r;
    SDL_zero(r);
    r.texture = t, r.w = (Uint32)w, r.h = (Uint32)h, r.d = 1;
    CHECK(gfx_gpu_upload_texture(c->dev, &r, rgba, (size_t)w * h * 4));
    return t;
}

// Fill a std140 block image from the reflection: member `name` gets `data`.
static void put(u8 *blk, const GfxProgram *p, GfxStage s, const char *name, const void *data, size_t n)
{
    const GfxUniformMember *m = gfx_program_uniform(p, s, name);
    CHECK(m != NULL);
    if (m && m->offset + n <= p->info[s].uniform_size) memcpy(blk + m->offset, data, n);
}

// One draw of the quad into the open pass.
static void draw_quad(Ctx *c, SDL_GPUGraphicsPipeline *pipe, SDL_GPUTexture *tex, const f32 tint[4], f32 z)
{
    SDL_GPURenderPass *rp = gfx_gpu_pass(c->dev);
    SDL_GPUCommandBuffer *cb = gfx_gpu_cmdbuf(c->dev);
    SDL_BindGPUGraphicsPipeline(rp, pipe);
    int slot = gfx_program_sampler(c->prog, GFX_STAGE_FRAGMENT, "u_tex");
    CHECK(slot >= 0);
    SDL_GPUTextureSamplerBinding tb = { tex, c->smp };
    SDL_BindGPUFragmentSamplers(rp, (Uint32)slot, &tb, 1);
    for (int s = 0; s < GFX_STAGE_COUNT; s++) {
        u8 blk[256];
        memset(blk, 0, sizeof blk);
        CHECK(c->prog->info[s].uniform_size <= sizeof blk);
        put(blk, c->prog, (GfxStage)s, "u_tint", tint, 16);
        put(blk, c->prog, (GfxStage)s, "u_z", &z, 4);
        if (s == GFX_STAGE_VERTEX) SDL_PushGPUVertexUniformData(cb, 0, blk, c->prog->info[s].uniform_size);
        else SDL_PushGPUFragmentUniformData(cb, 0, blk, c->prog->info[s].uniform_size);
    }
    SDL_DrawGPUPrimitives(rp, 4, 1, 0, 0);
}

static GfxPassDesc pass_to(GfxTarget *t, GfxLoadOp col, GfxLoadOp dep, f32 r, f32 g, f32 b, f32 a)
{
    GfxPassDesc d = gfx_pass_clear(t, r, g, b, a);
    d.color_load = col, d.depth_load = dep;
    return d;
}

static SDL_GPUGraphicsPipeline *pipe_for(Ctx *c, const GfxState *st)
{
    GfxState s = *st;
    s.prim = GFX_PRIM_TRIANGLE_STRIP;   // (the quad is four vertices in a strip)
    SDL_GPUGraphicsPipeline *p = gfx_pipeline_get_sync(c->pc, c->prog, NULL, &s);
    CHECK(p != NULL);
    return p;
}

static void test_quad_and_blend(Ctx *c)
{
    GfxTarget *t = gfx_target_create(c->dev, W, H, GFX_FMT_RGBA8, true);
    CHECK(t != NULL);
    if (!t) return;
    SDL_GPUTextureFormat cf = gfx_gpu_target_format(t);
    static u8 img[W * H * 4];
    const f32 one[4] = { 1, 1, 1, 1 };
    const u8 red[4] = { 255, 0, 0, 255 }, green[4] = { 0, 255, 0, 255 }, blue[4] = { 0, 0, 255, 255 }, yellow[4] = { 255, 255, 0, 255 };

    // 1. opaque textured quad: the 2x2 texture's four texels fill the four quadrants, top row first
    GfxState st = gfx_state_default(cf);
    GfxPassDesc pd = pass_to(t, GFX_LOAD_CLEAR, GFX_LOAD_CLEAR, 0, 0, 0, 1);
    pd.no_depth = true;
    CHECK(gfx_pass_begin(c->dev, &pd));
    draw_quad(c, pipe_for(c, &st), c->quad_tex, one, 0.5F);
    gfx_pass_end(c->dev);
    CHECK(gfx_target_read(c->dev, t, img));
    CHECK(all_pixels(img, 0, 0, 32, 32, red));
    CHECK(all_pixels(img, 32, 0, 64, 32, green));
    CHECK(all_pixels(img, 0, 32, 32, 64, blue));
    CHECK(all_pixels(img, 32, 32, 64, 64, yellow));

    // 2. blend: colour = src * dst (DST_COLOR, ZERO), alpha = src + dst (ONE, ONE) over a (200,100,50,100) clear
    st = gfx_state_default(cf);
    st.blend = true;
    st.src_color = GFX_BF_DST_COLOR, st.dst_color = GFX_BF_ZERO, st.color_op = GFX_BO_ADD;
    st.src_alpha = GFX_BF_ONE, st.dst_alpha = GFX_BF_ONE, st.alpha_op = GFX_BO_ADD;
    const f32 tint_a[4] = { 1, 1, 1, 50.0F / 255.0F };
    pd = pass_to(t, GFX_LOAD_CLEAR, GFX_LOAD_CLEAR, 200.0F / 255, 100.0F / 255, 50.0F / 255, 100.0F / 255);
    pd.no_depth = true;
    CHECK(gfx_pass_begin(c->dev, &pd));
    draw_quad(c, pipe_for(c, &st), c->quad_tex, tint_a, 0.5F);
    gfx_pass_end(c->dev);
    CHECK(gfx_target_read(c->dev, t, img));
    const u8 m_red[4] = { 200, 0, 0, 150 }, m_green[4] = { 0, 100, 0, 150 }, m_blue[4] = { 0, 0, 50, 150 }, m_yellow[4] = { 200, 100, 0, 150 };
    CHECK(all_pixels(img, 0, 0, 32, 32, m_red));
    CHECK(all_pixels(img, 32, 0, 64, 32, m_green));
    CHECK(all_pixels(img, 0, 32, 32, 64, m_blue));
    CHECK(all_pixels(img, 32, 32, 64, 64, m_yellow));

    // 3. reverse subtract (dst - src) with ONE, ONE; the alpha keeps dst (ZERO, ONE)
    st.color_op = GFX_BO_REVERSE_SUBTRACT;
    st.src_color = GFX_BF_ONE, st.dst_color = GFX_BF_ONE;
    st.src_alpha = GFX_BF_ZERO, st.dst_alpha = GFX_BF_ONE, st.alpha_op = GFX_BO_ADD;
    CHECK(gfx_pass_begin(c->dev, &pd));
    draw_quad(c, pipe_for(c, &st), c->quad_tex, one, 0.5F);
    gfx_pass_end(c->dev);
    CHECK(gfx_target_read(c->dev, t, img));
    const u8 r_red[4] = { 0, 100, 50, 100 }, r_green[4] = { 200, 0, 50, 100 }, r_blue[4] = { 200, 100, 0, 100 }, r_yellow[4] = { 0, 0, 50, 100 };
    CHECK(all_pixels(img, 0, 0, 32, 32, r_red));
    CHECK(all_pixels(img, 32, 0, 64, 32, r_green));
    CHECK(all_pixels(img, 0, 32, 32, 64, r_blue));
    CHECK(all_pixels(img, 32, 32, 64, 64, r_yellow));

    // 4. depth test: red at z 0.5, then blue FARTHER (rejected), then green NEARER (passes)
    st = gfx_state_default(cf);
    st.depth_test = st.depth_write = true;
    st.depth_func = GFX_CMP_LESS;
    st.depth_format = gfx_gpu_depth_format();
    const f32 f_red[4] = { 1, 0, 0, 1 }, f_green[4] = { 0, 1, 0, 1 }, f_blue[4] = { 0, 0, 1, 1 };
    pd = pass_to(t, GFX_LOAD_CLEAR, GFX_LOAD_CLEAR, 0, 0, 0, 1);
    pd.keep_depth = true;
    CHECK(gfx_pass_begin(c->dev, &pd));
    SDL_GPUGraphicsPipeline *dp = pipe_for(c, &st);
    draw_quad(c, dp, c->white_tex, f_red, 0.5F);
    draw_quad(c, dp, c->white_tex, f_blue, 0.7F);
    gfx_pass_end(c->dev);
    CHECK(gfx_target_read(c->dev, t, img));
    CHECK(all_pixels(img, 0, 0, W, H, red));

    // 5. a later pass LOADs colour and depth: green at z 0.3 passes, blue at z 0.4 does not
    pd = pass_to(t, GFX_LOAD_LOAD, GFX_LOAD_LOAD, 0, 0, 0, 1);
    CHECK(gfx_pass_begin(c->dev, &pd));
    draw_quad(c, dp, c->white_tex, f_green, 0.3F);
    draw_quad(c, dp, c->white_tex, f_blue, 0.4F);
    gfx_pass_end(c->dev);
    CHECK(gfx_target_read(c->dev, t, img));
    CHECK(all_pixels(img, 0, 0, W, H, green));

    // 6. depth bias: coplanar (equal z) fails LESS; with glPolygonOffset-style bias (-1 slope, -2 units) it passes
    pd = pass_to(t, GFX_LOAD_CLEAR, GFX_LOAD_CLEAR, 0, 0, 0, 1);
    pd.keep_depth = true;
    CHECK(gfx_pass_begin(c->dev, &pd));
    draw_quad(c, dp, c->white_tex, f_red, 0.5F);
    draw_quad(c, dp, c->white_tex, f_blue, 0.5F);   // same depth, no bias: rejected
    gfx_pass_end(c->dev);
    CHECK(gfx_target_read(c->dev, t, img));
    CHECK(all_pixels(img, 0, 0, W, H, red));
    GfxState bs = st;
    bs.depth_bias = true, bs.bias_slope = -1.0F, bs.bias_constant = -2.0F;
    pd = pass_to(t, GFX_LOAD_LOAD, GFX_LOAD_LOAD, 0, 0, 0, 1);
    CHECK(gfx_pass_begin(c->dev, &pd));
    draw_quad(c, pipe_for(c, &bs), c->white_tex, f_green, 0.5F);   // biased toward the viewer: passes
    gfx_pass_end(c->dev);
    CHECK(gfx_target_read(c->dev, t, img));
    CHECK(all_pixels(img, 0, 0, W, H, green));

    // 7. float targets round-trip
    GfxTarget *ft = gfx_target_create(c->dev, 8, 8, GFX_FMT_RGBA32F, false);
    CHECK(ft != NULL);
    if (ft) {
        pd = pass_to(ft, GFX_LOAD_CLEAR, GFX_LOAD_DONT_CARE, 0.25F, 0.5F, 2.0F, 1.0F);
        CHECK(gfx_pass_begin(c->dev, &pd));
        gfx_pass_end(c->dev);
        f32 fp[8 * 8 * 4];
        CHECK(gfx_target_read(c->dev, ft, fp));
        CHECK(fp[0] == 0.25F && fp[1] == 0.5F && fp[2] == 2.0F && fp[3] == 1.0F && fp[8 * 8 * 4 - 1] == 1.0F);
        gfx_target_destroy(c->dev, ft);
    }
    gfx_target_destroy(c->dev, t);
}

static void test_screen_clear(Ctx *c)
{
    // A frame that draws nothing still shows the clear colour; the screen's read-back is RGBA8 top-down.
    u32 w, h;
    CHECK(gfx_frame_begin(c->dev, &w, &h) == GFX_FRAME_OK);
    CHECK(w == 96 && h == 48);
    gfx_clear(0.5F, 0.25F, 1.0F);
    static u8 img[96 * 48 * 4];
    CHECK(gfx_read_pixels(c->dev, w, h, img));
    int bad = 0;
    for (u32 i = 0; i < w * h; i++)
        if (img[i * 4] != 128 || img[i * 4 + 1] != 64 || img[i * 4 + 2] != 255 || img[i * 4 + 3] != 255) bad++;
    CHECK(bad == 0);
    gfx_frame_submit(c->dev);
    // and a screen pass that clears only part of the frame's work: the first pass clears with gfx_clear's colour
    CHECK(gfx_frame_begin(c->dev, &w, &h) == GFX_FRAME_OK);
    gfx_clear(0.0F, 1.0F, 0.0F);
    GfxPassDesc pd;
    memset(&pd, 0, sizeof pd);   // (all zero: load colour and depth)
    CHECK(gfx_pass_begin(c->dev, &pd));
    gfx_pass_end(c->dev);
    CHECK(gfx_read_pixels(c->dev, w, h, img));
    CHECK(img[0] == 0 && img[1] == 255 && img[2] == 0 && img[(size_t)w * h * 4 - 3] == 255);
    gfx_frame_submit(c->dev);
}

static void test_upload_budget(Ctx *c)
{
    u32 w, h;
    CHECK(gfx_frame_begin(c->dev, &w, &h) == GFX_FRAME_OK);
    u32 cap = gfx_gpu_upload_remaining(c->dev);
    CHECK(cap == (1u << 20));   // (SM_GFX_UPLOAD_MB=1, set by main)
    static u8 blob[600 * 1024];
    SDL_GPUBufferCreateInfo bi = { SDL_GPU_BUFFERUSAGE_VERTEX, sizeof blob, 0 };
    SDL_GPUBuffer *buf = SDL_CreateGPUBuffer(c->gd, &bi);
    CHECK(buf != NULL);
    CHECK(gfx_gpu_upload_buffer(c->dev, buf, 0, blob, sizeof blob));
    CHECK(!gfx_gpu_upload_buffer(c->dev, buf, 0, blob, sizeof blob));   // 1.2 MB in a 1 MB slot: over budget, nothing copied
    CHECK(gfx_gpu_upload_remaining(c->dev) < 500 * 1024);
    gfx_frame_submit(c->dev);
    CHECK(gfx_frame_begin(c->dev, &w, &h) == GFX_FRAME_OK);   // the next frame has a fresh slot
    CHECK(gfx_gpu_upload_remaining(c->dev) == cap);
    CHECK(gfx_gpu_upload_buffer(c->dev, buf, 0, blob, sizeof blob));
    gfx_frame_submit(c->dev);
    SDL_ReleaseGPUBuffer(c->gd, buf);
}

static void test_cache_and_async(Ctx *c)
{
    // the same body again: both stages come from the disk cache, and the front end is faster
    GfxShaderDesc d = { kQuad, NULL, "quad again", GFX_OPT_ON };
    GfxProgram *p2 = NULL;
    CHECK(gfx_shader_compile(c->gd, &d, &p2));
    if (p2) {
        printf("  optimised, second compile: cache hit vs/fs %d/%d, front end %.2f ms (first: %.2f ms)\n", p2->cache_hit[0], p2->cache_hit[1],
               p2->front_ms, c->prog->front_ms);
        CHECK(p2->cache_hit[0] && p2->cache_hit[1]);
        CHECK(!c->prog->cache_hit[0] && !c->prog->cache_hit[1]);
        CHECK(p2->front_ms < c->prog->front_ms);
        CHECK(p2->key == c->prog->key);
        gfx_program_destroy(c->gd, p2);
    }
    // another variant (defines) is another key: a miss, with the process warm now (glslang's start-up is behind us), and
    // its own second compile is a hit that is faster than that miss
    d.defines = "#define UNUSED 1\n";
    CHECK(gfx_shader_compile(c->gd, &d, &p2));
    f64 miss_ms = 0;
    if (p2) {
        CHECK(!p2->cache_hit[0] && p2->key != c->prog->key);
        miss_ms = p2->front_ms;
        gfx_program_destroy(c->gd, p2);
    }
    CHECK(gfx_shader_compile(c->gd, &d, &p2));
    if (p2) {
        printf("  variant: miss front end %.2f ms, then hit %.2f ms\n", miss_ms, p2->front_ms);
        CHECK(p2->cache_hit[0] && p2->cache_hit[1] && p2->front_ms < miss_ms);
        gfx_program_destroy(c->gd, p2);
    }
    // async: queued, polled until done; then its pipeline is built off the main thread
    d.defines = "#define SPEC 1\n";
    d.what = "quad async";
    GfxShaderJob *j = gfx_shader_compile_async(c->gd, &d);
    CHECK(j != NULL);
    int r = 0, polls = 0;
    GfxProgram *ap = NULL;
    while (j && !(r = gfx_shader_job_poll(j, &ap)) && polls < 20000) SDL_Delay(1), polls++;
    CHECK(r == 1 && ap != NULL);
    if (ap) {
        GfxState st = gfx_state_default(SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM);
        SDL_GPUGraphicsPipeline *pl = gfx_pipeline_get(c->pc, ap, NULL, &st);
        CHECK(pl == NULL);   // a miss: queued
        for (polls = 0; !pl && polls < 20000; polls++) SDL_Delay(1), pl = gfx_pipeline_get(c->pc, ap, NULL, &st);
        CHECK(pl != NULL);
        CHECK(gfx_pipeline_get(c->pc, ap, NULL, &st) == pl);   // and now a hit
        gfx_program_destroy(c->gd, ap);
    }
    // a broken body fails cleanly (and says why in the log)
    GfxShaderDesc bad = { "#ifdef VERTEX\nvoid main() { nonsense }\n#endif\n#ifdef FRAGMENT\nvoid main() {}\n#endif\n", NULL, "broken", GFX_OPT_OFF };
    GfxProgram *bp = NULL;
    CHECK(!gfx_shader_compile(c->gd, &bad, &bp));
}

static int s_miss_hook_calls;
static void miss_hook(const char *what, f64 stall_ms)
{
    (void)what, (void)stall_ms;
    s_miss_hook_calls++;
}

typedef struct BenchCtx {
    Ctx *c;
} BenchCtx;

static SDL_EnumerationResult bench_one(void *ud, const char *dirname, const char *fname)
{
    BenchCtx *b = ud;
    size_t n = strlen(fname);
    if (n < 6 || strcmp(fname + n - 5, ".glsl")) return SDL_ENUM_CONTINUE;
    char path[1024];
    snprintf(path, sizeof path, "%s%s", dirname, fname);
    size_t len = 0;
    char *src = SDL_LoadFile(path, &len);
    if (!src) return SDL_ENUM_CONTINUE;
    for (int opt = 0; opt < 2; opt++) {
        GfxShaderDesc d = { src, NULL, fname, opt ? GFX_OPT_ON : GFX_OPT_OFF };
        GfxProgram *p = NULL;
        if (gfx_shader_compile(b->c->gd, &d, &p)) {
            printf("  %-24s opt=%d  front %7.2f ms  MSL %6.2f ms  SDL_CreateGPUShader %7.2f ms  total %7.2f ms  fs samplers %u\n", fname, opt,
                   p->front_ms, p->msl_ms, p->create_ms, p->front_ms + p->msl_ms + p->create_ms, p->info[GFX_STAGE_FRAGMENT].num_samplers);
            gfx_program_destroy(b->c->gd, p);
        } else {
            printf("  %-24s opt=%d  FAILED\n", fname, opt);
        }
    }
    SDL_free(src);
    return SDL_ENUM_CONTINUE;
}

// Every *.glsl body in `dir` compiled with the optimiser off and on; SM_GFX_MSL_NONCE=n makes Metal's own cache miss.
static void bench(Ctx *c, const char *dir)
{
    BenchCtx b = { c };
    SDL_EnumerateDirectory(dir, bench_one, &b);
}

static void rm_file(const char *path, const char *rel, u64 size, f64 mtime, void *user)
{
    (void)rel, (void)size, (void)mtime, (void)user;
    SDL_RemovePath(path);
}

// The test's cache entries live under its own directory (sm_cache_set_root): remove them again.
static void cache_cleanup(const char *root)
{
    sm_cache_walk("", rm_file, NULL);
    char p[600];
    snprintf(p, sizeof p, "%s/gpu/spv", root), SDL_RemovePath(p);
    snprintf(p, sizeof p, "%s/gpu", root), SDL_RemovePath(p);
    SDL_RemovePath(root);
}

int main(int argc, char **argv)
{
    static char cache[512];
    snprintf(cache, sizeof cache, "%s/p%d", argc > 1 && argv[1][0] != '-' ? argv[1] : "/tmp/smashengine/gpu1/gfx_gpu_cache", (int)SDL_GetTicks());
    sm_cache_set_root(cache);
    sm_cache_set_enabled(true);
    SDL_setenv_unsafe("SM_GFX", "gpu", 1);
    SDL_setenv_unsafe("SM_GFX_UPLOAD_MB", "1", 1);
    SDL_setenv_unsafe("SDL_AUDIO_DRIVER", "dummy", 1);
    gfx_backend_select_from_env();
    if (gfx_backend_is_gl()) {
        printf("gfx_gpu: the gpu backend is not built in; skipped\n");
        return 77;
    }
    gfx_headless_hints();
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        printf("gfx_gpu: no video subsystem (%s); skipped\n", SDL_GetError());
        return 77;
    }
    Ctx c;
    memset(&c, 0, sizeof c);
    c.dev = gfx_device_create(NULL, false);
    if (!c.dev) {
        printf("gfx_gpu: no SDL_GPU device (%s); skipped\n", SDL_GetError());
        SDL_Quit();
        return 77;
    }
    printf("gfx_gpu: %s\n", gfx_device_driver(c.dev));
    c.gd = gfx_gpu_device(c.dev);
    CHECK(gfx_set_offscreen(c.dev, 96, 48));
    c.pc = gfx_pipeline_cache_create(c.gd);
    gfx_set_miss_hook(miss_hook);

    GfxShaderDesc d = { kQuad, NULL, "quad", GFX_OPT_ON };
    CHECK(gfx_shader_compile(c.gd, &d, &c.prog));
    if (!c.prog) return 1;
    printf("  first compile: front end %.2f ms, MSL %.2f ms, SDL_CreateGPUShader %.2f ms; vertex block %u B, fragment block %u B, fs sampler u_tex at slot %d, vs samplers %u\n",
           c.prog->front_ms, c.prog->msl_ms, c.prog->create_ms, c.prog->info[0].uniform_size, c.prog->info[1].uniform_size,
           gfx_program_sampler(c.prog, GFX_STAGE_FRAGMENT, "u_tex"), c.prog->info[0].num_samplers);
    CHECK(c.prog->info[GFX_STAGE_VERTEX].num_samplers == 0);   // (declared in the shared source, never read by the vertex stage)
    CHECK(gfx_program_sampler(c.prog, GFX_STAGE_FRAGMENT, "u_tex") == 0);
    CHECK(gfx_program_uniform(c.prog, GFX_STAGE_FRAGMENT, "u_tint") != NULL && gfx_program_uniform(c.prog, GFX_STAGE_FRAGMENT, "u_tint")->size == 16);

    SDL_GPUSamplerCreateInfo si;
    SDL_zero(si);
    si.min_filter = si.mag_filter = SDL_GPU_FILTER_NEAREST;
    si.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
    si.address_mode_u = si.address_mode_v = si.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    c.smp = SDL_CreateGPUSampler(c.gd, &si);
    const u8 quad[16] = { 255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 0, 255 };
    const u8 white[4] = { 255, 255, 255, 255 };
    c.quad_tex = make_tex(&c, 2, 2, quad);
    c.white_tex = make_tex(&c, 1, 1, white);

    test_quad_and_blend(&c);
    CHECK(s_miss_hook_calls > 0);   // the sync pipeline gets reported as misses
    test_screen_clear(&c);
    test_upload_budget(&c);
    test_cache_and_async(&c);
    for (int i = 1; i + 1 < argc; i++)
        if (!strcmp(argv[i], "--bench")) bench(&c, argv[i + 1]);

    SDL_ReleaseGPUSampler(c.gd, c.smp);
    SDL_ReleaseGPUTexture(c.gd, c.quad_tex);
    SDL_ReleaseGPUTexture(c.gd, c.white_tex);
    gfx_pipeline_cache_destroy(c.pc);
    gfx_program_destroy(c.gd, c.prog);
    gfx_shader_shutdown();
    gfx_device_destroy(c.dev);
    cache_cleanup(cache);
    SDL_Quit();
    if (g_fail) {
        printf("gfx_gpu: %d check(s) failed\n", g_fail);
        return 1;
    }
    printf("gfx_gpu: ok\n");
    return 0;
}
#endif
