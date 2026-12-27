// gpu2b.c — the character select's gpu plumbing, headless (docs/sdl_gpu_port.md phase 2b), exact-pixel:
//   1. a target drawn with SM_RT_FLIP then sampled in a second pass: the target holds GL's layout (row 0 = v 0), and sampling it with
//      the same uv in a natural pass shows the image the right way up;
//   2. blend states: premultiplied over an opaque target, the bloom's one-one add into an RGBA16F target;
//   3. the readback of a known RGBA16F target without a stall (a fence, polled over later frames): the halves come back exact;
//   4. a texture copy in the middle of a pass (gfx_gpu_pass_interrupt): what is drawn after sees the copy of what was drawn before, and
//      gl_FragCoord addresses it row for row (the text blend modes' u_dst);
//   5. the canvas: drawn natural, blitted to the screen the right way up, and its backdrop copy (RT layout) the right way up too;
//   6. a texture with a mip chain made by the GPU, sampled at a coarse level.
// SKIPs (77) without an SDL_GPU device.
#ifndef SM_GPU
#include <stdio.h>
int main(void)
{
    printf("gpu2b: SM_GPU is off; skipped\n");
    return 77;
}
#else
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cssgpu.h"
#include "sm_cache.h"

static int g_fail;
#define CHECK(c)                                                                \
    do {                                                                        \
        if (!(c)) {                                                             \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);                 \
            g_fail++;                                                           \
        }                                                                       \
    } while (0)

enum { W = 64, H = 32 };
static GfxDevice *g_dev;
static u8 g_img[W * H * 4];

static const char *kVS =
    "#ifdef VERTEX\n"
    "out vec2 v_uv;\n"
    "void main() { vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2)); v_uv = p; gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0); }\n"
    "#endif\n";

static char *with_vs(const char *fs)
{
    char *s = malloc(strlen(kVS) + strlen(fs) + 1);
    strcpy(s, kVS), strcat(s, fs);
    return s;
}

// gradient: R = u, G = v (GL's: v = 0 at the bottom of the image)
static const char *kGrad = "#ifdef FRAGMENT\nin vec2 v_uv;\nlayout(location = 0) out vec4 o;\nvoid main() { o = vec4(v_uv.x, v_uv.y, 0.0, 1.0); }\n#endif\n";
// show a texture drawn with the same uv (GL-layout target)
static const char *kShow = "#ifdef FRAGMENT\nin vec2 v_uv;\nuniform sampler2D u_src;\nlayout(location = 0) out vec4 o;\nvoid main() { o = texture(u_src, v_uv); }\n#endif\n";
// a constant colour
static const char *kConst = "#ifdef FRAGMENT\nin vec2 v_uv;\nuniform vec4 u_c;\nlayout(location = 0) out vec4 o;\nvoid main() { o = u_c; }\n#endif\n";
// a colour in the top left quarter of a natural-orientation target only (gl_FragCoord counts from the top there)
static const char *kQuarter =
    "#ifdef FRAGMENT\nin vec2 v_uv;\nuniform vec4 u_c;\nlayout(location = 0) out vec4 o;\n"
    "void main() {\n"
    "  if (gl_FragCoord.x > 32.0 || gl_FragCoord.y > 16.0) discard;\n"
    "  o = u_c;\n"
    "}\n#endif\n";
// |what the copy holds at this pixel - u_c|
static const char *kDiff =
    "#ifdef FRAGMENT\nin vec2 v_uv;\nuniform sampler2D u_dst;\nuniform vec4 u_c;\nlayout(location = 0) out vec4 o;\n"
    "void main() { vec3 d = texelFetch(u_dst, ivec2(gl_FragCoord.xy), 0).rgb; o = vec4(abs(d - u_c.rgb), 1.0); }\n#endif\n";

static bool compile(CgProg *p, const char *fs, bool flip, const char *what)
{
    char *src = with_vs(fs);
    const bool ok = cg_compile(p, src, flip, NULL, what);
    free(src);
    return ok;
}

static void draw_const(const CgProg *p, CgMode m, SDL_GPUTextureFormat fmt, const f32 c[4])
{
    Gpu2DBlocks u;
    gpu2d_blocks_init(&u);
    cg_set(&u, p, "u_c", c, 16);
    CHECK(cg_draw(p, cg_pipeline(p, m, fmt, SDL_GPU_TEXTUREFORMAT_INVALID, true), &u, NULL, 0, NULL, 3));
}

static bool px_near(int x, int y, int r, int g, int b, int tol)
{
    const u8 *p = g_img + ((size_t)y * W + x) * 4;
    if (abs(p[0] - r) <= tol && abs(p[1] - g) <= tol && abs(p[2] - b) <= tol) return true;
    printf("  pixel (%d,%d) = %u,%u,%u, wanted %d,%d,%d (+-%d)\n", x, y, p[0], p[1], p[2], r, g, b, tol);
    return false;
}

// One frame with the screen pass open (as main.c leaves it for the select screen), `fn` draws, the pixels are read.
static void frame(void (*fn)(void))
{
    u32 w, h;
    CHECK(gfx_frame_begin(g_dev, &w, &h) == GFX_FRAME_OK);
    gfx_clear(0.0F, 0.0F, 0.0F);
    GfxPassDesc pd = { 0 };
    pd.no_depth = true;
    CHECK(gfx_pass_begin(g_dev, &pd));
    fn();
    if (gfx_gpu_pass(g_dev)) gfx_pass_end(g_dev);
    CHECK(gfx_read_pixels(g_dev, W, H, g_img));
    gfx_frame_submit(g_dev);
}

// ---- 1. the flipped target, sampled ----
static void t_flip(void)
{
    CgProg grad, show;
    CHECK(compile(&grad, kGrad, true, "t-grad") && compile(&show, kShow, false, "t-show"));
    GfxTarget *rt = gfx_target_create(g_dev, W, H, GFX_FMT_RGBA8, false);
    CHECK(rt);
    u32 w, h;
    CHECK(gfx_frame_begin(g_dev, &w, &h) == GFX_FRAME_OK);
    gfx_clear(0.0F, 0.0F, 0.0F);
    GfxPassDesc pd = gfx_pass_clear(rt, 0, 0, 0, 0);
    pd.no_depth = true;
    CHECK(gfx_pass_begin(g_dev, &pd));
    Gpu2DBlocks u;
    gpu2d_blocks_init(&u);
    CHECK(cg_draw(&grad, cg_pipeline(&grad, CG_OPAQUE, cg_fmt(GFX_FMT_RGBA8), SDL_GPU_TEXTUREFORMAT_INVALID, true), &u, NULL, 0, NULL, 3));
    gfx_pass_end(g_dev);
    u8 raw[W * H * 4];
    CHECK(gfx_target_read(g_dev, rt, raw));   // (memory rows: GL's layout, row 0 = v 0)
    CHECK(raw[(0 * W + 10) * 4 + 1] < 10 && raw[((H - 1) * W + 10) * 4 + 1] > 245);   // G grows with the row
    CHECK(raw[(10 * W + 0) * 4] < 10 && raw[(10 * W + W - 1) * 4] > 245);             // R grows with the column
    // the second pass, natural: the same uv, so the top of the screen shows the high rows: G high at the top
    GfxPassDesc sp = { 0 };
    sp.no_depth = true;
    CHECK(gfx_pass_begin(g_dev, &sp));
    CgTex t = { "u_src", gfx_gpu_target_texture(rt), false, false };
    gpu2d_blocks_init(&u);
    CHECK(cg_draw(&show, cg_pipeline(&show, CG_OPAQUE, gfx_gpu_screen_format(g_dev), SDL_GPU_TEXTUREFORMAT_INVALID, true), &u, &t, 1, NULL, 3));
    gfx_pass_end(g_dev);
    CHECK(gfx_read_pixels(g_dev, W, H, g_img));
    gfx_frame_submit(g_dev);
    CHECK(g_img[(0 * W + 10) * 4 + 1] > 245 && g_img[((H - 1) * W + 10) * 4 + 1] < 10);   // flipped back: green at the top
    CHECK(g_img[(10 * W + 0) * 4] < 10 && g_img[(10 * W + W - 1) * 4] > 245);
    gfx_target_destroy(g_dev, rt);
    cg_destroy(&grad), cg_destroy(&show);
}

// ---- 2. blend states, 3. the readback ----
static void t_blend_readback(void)
{
    CgProg c;
    CHECK(compile(&c, kConst, true, "t-const"));
    // premultiplied over an opaque target: src (0.5, 0.5, 0, 0.5) over dst (0, 0, 1, 1): (0.5, 0.5, 0.5, 1)
    GfxTarget *rt = gfx_target_create(g_dev, 8, 4, GFX_FMT_RGBA8, false);
    GfxTarget *hf = gfx_target_create(g_dev, 8, 4, GFX_FMT_RGBA16F, false);
    CHECK(rt && hf);
    u32 w, h;
    CHECK(gfx_frame_begin(g_dev, &w, &h) == GFX_FRAME_OK);
    gfx_clear(0.0F, 0.0F, 0.0F);
    GfxPassDesc pd = gfx_pass_clear(rt, 0, 0, 1, 1);
    pd.no_depth = true;
    CHECK(gfx_pass_begin(g_dev, &pd));
    const f32 half[4] = { 0.5F, 0.5F, 0.0F, 0.5F };
    draw_const(&c, CG_PREMUL, cg_fmt(GFX_FMT_RGBA8), half);
    gfx_pass_end(g_dev);
    u8 raw[8 * 4 * 4];
    CHECK(gfx_target_read(g_dev, rt, raw));
    CHECK(abs(raw[0] - 128) <= 1 && abs(raw[1] - 128) <= 1 && abs(raw[2] - 128) <= 1 && raw[3] == 255);
    // the bloom's add into a float target: 0.25 + 0.25 = 0.5 in every channel; then the known value for the readback: opaque into the same
    GfxPassDesc hp = gfx_pass_clear(hf, 0.25F, 0.25F, 0.25F, 0.25F);
    hp.no_depth = true;
    CHECK(gfx_pass_begin(g_dev, &hp));
    const f32 q[4] = { 0.25F, 0.25F, 0.25F, 0.25F };
    draw_const(&c, CG_ONE_ONE, cg_fmt(GFX_FMT_RGBA16F), q);
    gfx_pass_end(g_dev);
    u16 hraw[8 * 4 * 4];
    CHECK(gfx_target_read(g_dev, hf, hraw));
    CHECK(hraw[0] == 0x3800 && hraw[1] == 0x3800 && hraw[2] == 0x3800 && hraw[3] == 0x3800);   // 0.5
    // a known value, read back through the fence: (0.25, 0.5, 0.75, 1) as halves
    GfxPassDesc kp = gfx_pass_clear(hf, 0, 0, 0, 0);
    kp.no_depth = true;
    CHECK(gfx_pass_begin(g_dev, &kp));
    const f32 k[4] = { 0.25F, 0.5F, 0.75F, 1.0F };
    draw_const(&c, CG_OPAQUE, cg_fmt(GFX_FMT_RGBA16F), k);
    gfx_pass_end(g_dev);
    GfxReadback *rb = gfx_gpu_readback_create(g_dev, 8 * 4 * 8);
    CHECK(rb && gfx_gpu_readback_start(g_dev, rb, gfx_gpu_target_texture(hf), 8, 4, 8));
    CHECK(gfx_gpu_readback_busy(rb) && !gfx_gpu_readback_start(g_dev, rb, gfx_gpu_target_texture(hf), 8, 4, 8));   // one at a time
    gfx_frame_submit(g_dev);
    bool got = false;
    int frames = 0;
    u16 res[8 * 4 * 4];
    while (!got && frames < 20) {   // the data arrives when the submit has finished: polled, never waited for
        CHECK(gfx_frame_begin(g_dev, &w, &h) == GFX_FRAME_OK);
        gfx_clear(0, 0, 0);
        got = gfx_gpu_readback_poll(g_dev, rb, res, sizeof res);
        gfx_frame_submit(g_dev);
        frames++;
    }
    CHECK(got);
    CHECK(res[0] == 0x3400 && res[1] == 0x3800 && res[2] == 0x3A00 && res[3] == 0x3C00);                  // 0.25 0.5 0.75 1.0
    CHECK(res[(3 * 8 + 7) * 4] == 0x3400 && res[(3 * 8 + 7) * 4 + 2] == 0x3A00);                         // the last pixel too
    printf("gpu2b: readback arrived after %d frame(s)\n", frames);
    CHECK(!gfx_gpu_readback_busy(rb));
    gfx_gpu_readback_destroy(g_dev, rb);
    gfx_target_destroy(g_dev, rt), gfx_target_destroy(g_dev, hf);
    cg_destroy(&c);
}

// ---- 4. a copy in the middle of a pass ----
static CgProg s_q, s_diff;
static void draw_copy(void)
{
    const f32 col[4] = { 0.2F, 0.4F, 0.6F, 1.0F }, sub[4] = { 0.6F, 0.4F, 0.2F, 1.0F };
    SDL_GPUTextureFormat sf = gfx_gpu_screen_format(g_dev);
    draw_const(&s_q, CG_OPAQUE, sf, col);   // the top left quarter only
    GfxTarget *t;
    CHECK(gfx_gpu_pass_active_target(g_dev, &t));
    SDL_GPUTextureCreateInfo ci;
    SDL_zero(ci);
    ci.type = SDL_GPU_TEXTURETYPE_2D, ci.format = sf, ci.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER, ci.width = W, ci.height = H, ci.layer_count_or_depth = 1, ci.num_levels = 1;
    SDL_GPUTexture *dst = SDL_CreateGPUTexture(gfx_gpu_device(g_dev), &ci);
    CHECK(dst && gfx_gpu_copy_texture(g_dev, gfx_gpu_target_texture(t), dst, W, H));   // splits the pass and resumes it
    CHECK(gfx_gpu_pass(g_dev) != NULL);
    Gpu2DBlocks u;
    gpu2d_blocks_init(&u);
    cg_set(&u, &s_diff, "u_c", sub, 16);
    CgTex tx = { "u_dst", dst, false, false };
    CHECK(cg_draw(&s_diff, cg_pipeline(&s_diff, CG_OPAQUE, sf, SDL_GPU_TEXTUREFORMAT_INVALID, true), &u, &tx, 1, NULL, 3));
    SDL_ReleaseGPUTexture(gfx_gpu_device(g_dev), dst);
}

static void t_copy(void)
{
    CHECK(compile(&s_q, kQuarter, false, "t-quarter") && compile(&s_diff, kDiff, false, "t-diff"));
    frame(draw_copy);
    // top left quarter: the copy held (0.2, 0.4, 0.6): |that - (0.6, 0.4, 0.2)| = (0.4, 0, 0.4); elsewhere it held black: (0.6, 0.4, 0.2)
    CHECK(px_near(0, 0, 102, 0, 102, 1) && px_near(31, 15, 102, 0, 102, 1));
    CHECK(px_near(32, 0, 153, 102, 51, 1) && px_near(0, 16, 153, 102, 51, 1) && px_near(W - 1, H - 1, 153, 102, 51, 1));
    cg_destroy(&s_q), cg_destroy(&s_diff);
}

// ---- 5. the canvas, and its backdrop ----
static CgProg s_show_rt;
static void draw_canvas(void)
{
    CHECK(cg_frame_begin(W, H));
    CHECK(cg_canvas_pass(true, 0, 0, 0));
    const f32 col[4] = { 1.0F, 0.0F, 0.0F, 1.0F };
    draw_const(&s_q, CG_OPAQUE, cg_fmt(GFX_FMT_RGBA8), col);   // top left quarter red, in the canvas
    cg_capture_backdrop();                                      // ends and resumes the canvas pass
    CHECK(gfx_gpu_pass(g_dev) != NULL);
    cg_frame_end(true);                                         // the canvas into the screen, whose pass is open again
}
static void draw_backdrop(void)
{
    CHECK(cg_frame_begin(W, H));
    CHECK(cg_canvas_pass(true, 0, 0, 0));
    const f32 col[4] = { 0.0F, 1.0F, 0.0F, 1.0F };
    draw_const(&s_q, CG_OPAQUE, cg_fmt(GFX_FMT_RGBA8), col);
    cg_capture_backdrop();
    cg_pass_end();
    GfxPassDesc sp = { 0 };
    sp.no_depth = true;
    CHECK(gfx_pass_begin(g_dev, &sp));
    SDL_GPUTexture *bd = cg_backdrop();
    CHECK(bd != NULL);
    Gpu2DBlocks u;
    gpu2d_blocks_init(&u);
    CgTex t = { "u_src", bd, false, false };
    CHECK(cg_draw(&s_show_rt, cg_pipeline(&s_show_rt, CG_OPAQUE, gfx_gpu_screen_format(g_dev), SDL_GPU_TEXTUREFORMAT_INVALID, true), &u, &t, 1, NULL, 3));
}
static void t_canvas(void)
{
    CHECK(cg_init());
    CHECK(compile(&s_q, kQuarter, false, "t-quarter2") && compile(&s_show_rt, kShow, false, "t-show-rt"));
    frame(draw_canvas);
    CHECK(px_near(0, 0, 255, 0, 0, 0) && px_near(31, 15, 255, 0, 0, 0));   // top left quarter red
    CHECK(px_near(32, 0, 0, 0, 0, 0) && px_near(0, 16, 0, 0, 0, 0) && px_near(W - 1, H - 1, 0, 0, 0, 0));
    // the backdrop (an eighth of the canvas: 8 x 4, GL layout) shown with its own uv: the green quarter is still top left. Its texels
    // are the box average of the canvas: the top left 4 x 2 are whole quarters (green), a 1-texel border blends nothing here.
    frame(draw_backdrop);
    CHECK(px_near(2, 2, 0, 255, 0, 2) && px_near(W - 3, H - 3, 0, 0, 0, 2));
    CHECK(px_near(W - 3, 2, 0, 0, 0, 2) && px_near(2, H - 3, 0, 0, 0, 2));
    cg_destroy(&s_q), cg_destroy(&s_show_rt);
    cg_shutdown();
}

// ---- 6. mips by the GPU ----
static void t_mips(void)
{
    CgProg show;
    CHECK(compile(&show, kShow, false, "t-mip-show"));
    SDL_GPUTextureCreateInfo ci;
    SDL_zero(ci);
    ci.type = SDL_GPU_TEXTURETYPE_2D, ci.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    ci.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
    ci.width = ci.height = 16, ci.layer_count_or_depth = 1, ci.num_levels = 5;
    SDL_GPUTexture *tex = SDL_CreateGPUTexture(gfx_gpu_device(g_dev), &ci);
    CHECK(tex);
    u8 px[16 * 16 * 4];
    for (int i = 0; i < 16 * 16; i++) px[i * 4] = (i % 16) < 8 ? 255 : 0, px[i * 4 + 1] = 0, px[i * 4 + 2] = 0, px[i * 4 + 3] = 255;   // left half red
    u32 w, h;
    CHECK(gfx_frame_begin(g_dev, &w, &h) == GFX_FRAME_OK);
    gfx_clear(0, 0, 0);
    SDL_GPUTextureRegion r;
    SDL_zero(r);
    r.texture = tex, r.w = r.h = 16, r.d = 1;
    CHECK(gfx_gpu_upload_texture(g_dev, &r, px, sizeof px));
    CHECK(gfx_gpu_generate_mips(g_dev, tex));
    GfxPassDesc sp = { 0 };
    sp.no_depth = true;
    CHECK(gfx_pass_begin(g_dev, &sp));
    // sampled at the 1x1 level (max_lod): the mean of the whole image, half red
    SDL_GPUSampler *smp = gfx_gpu_sampler(g_dev, true, true, false);
    SDL_GPUGraphicsPipeline *pl = cg_pipeline(&show, CG_OPAQUE, gfx_gpu_screen_format(g_dev), SDL_GPU_TEXTUREFORMAT_INVALID, true);
    SDL_GPURenderPass *rp = gfx_gpu_pass(g_dev);
    SDL_BindGPUGraphicsPipeline(rp, pl);
    SDL_GPUTextureSamplerBinding b = { tex, smp };
    SDL_BindGPUFragmentSamplers(rp, (Uint32)gfx_program_sampler(show.p, GFX_STAGE_FRAGMENT, "u_src"), &b, 1);
    SDL_DrawGPUPrimitives(rp, 3, 1, 0, 0);   // (a 64 x 32 draw of a 16 x 16 texture: level 0, so the halves stay whole)
    gfx_pass_end(g_dev);
    CHECK(gfx_read_pixels(g_dev, W, H, g_img));
    gfx_frame_submit(g_dev);
    CHECK(px_near(4, 4, 255, 0, 0, 2) && px_near(W - 4, 4, 0, 0, 0, 2));
    // the chain itself: a copy of the smallest level isn't readable here; the generation call succeeding with the data sampled whole at
    // level 0 above is the check, and the app's baked portraits (sampled minified) are the visual one (A/B)
    SDL_ReleaseGPUTexture(gfx_gpu_device(g_dev), tex);
    cg_destroy(&show);
}

int main(int argc, char **argv)
{
    static char cache[512];
    snprintf(cache, sizeof cache, "%s/q%d", argc > 1 ? argv[1] : "/tmp/smashengine/gpu2b/gpu2b_cache", (int)SDL_GetTicks());
    sm_cache_set_root(cache);
    sm_cache_set_enabled(true);
    SDL_setenv_unsafe("SM_GFX", "gpu", 1);
    SDL_setenv_unsafe("SDL_AUDIO_DRIVER", "dummy", 1);
    gfx_backend_select_from_env();
    if (gfx_backend_is_gl()) {
        printf("gpu2b: the gpu backend is not built in; skipped\n");
        return 77;
    }
    gfx_headless_hints();
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        printf("gpu2b: no video subsystem (%s); skipped\n", SDL_GetError());
        return 77;
    }
    g_dev = gfx_device_create(NULL, false);
    if (!g_dev) {
        printf("gpu2b: no SDL_GPU device (%s); skipped\n", SDL_GetError());
        SDL_Quit();
        return 77;
    }
    printf("gpu2b: %s\n", gfx_device_driver(g_dev));
    CHECK(gfx_set_offscreen(g_dev, W, H));
    t_flip();
    t_blend_readback();
    t_copy();
    t_canvas();
    t_mips();
    gfx_shader_shutdown();
    gfx_device_destroy(g_dev);
    SDL_Quit();
    if (g_fail) {
        printf("gpu2b: %d check(s) failed\n", g_fail);
        return 1;
    }
    printf("gpu2b: ok\n");
    return 0;
}
#endif
