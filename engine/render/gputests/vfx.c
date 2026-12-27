// vfx.c — the effects pass on the SDL_GPU backend, headless (docs/sdl_gpu_port.md phase 3): every blend against a known background,
// the GX alpha test, depth test pass / fail against a depth buffer the test fills, ZWRITE without ZTEST writing nothing (GL's rule), a
// pass without a depth attachment, the second-texture mask, the frame-buffer refraction (one copy for several ops; the warp's
// direction), a texture's wrap, and a pass split (a second vfx_gpu_draw's vertex write) keeping colour and depth. Exact pixels (blend
// maths by hand). SKIPs (77) without an SDL_GPU device.
#ifndef SM_GPU
#include <stdio.h>
int main(void)
{
    printf("gfx_vfx: SM_GPU is off; skipped\n");
    return 77;
}
#else
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gfx.h"
#include "gfx_gpu.h"
#include "sm_cache.h"
#include "vfx_gpu.h"

static int g_fail;
#define CHECK(c)                                                                \
    do {                                                                        \
        if (!(c)) {                                                             \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);                 \
            g_fail++;                                                           \
        }                                                                       \
    } while (0)

enum { W = 64, H = 64 };
static GfxDevice *g_dev;
static GfxTarget *g_tgt;
static u8 g_img[W * H * 4];
static const u8 BG[4] = { 102, 153, 204, 255 };   // 0.4, 0.6, 0.8

static bool px_is(int x, int y, int r, int g, int b, int tol)
{
    const u8 *p = g_img + ((size_t)y * W + x) * 4;
    if (abs(p[0] - r) <= tol && abs(p[1] - g) <= tol && abs(p[2] - b) <= tol) return true;
    printf("  pixel (%d,%d) = %u,%u,%u, wanted %d,%d,%d (+-%d)\n", x, y, p[0], p[1], p[2], r, g, b, tol);
    return false;
}

static bool rgn(int x0, int y0, int x1, int y1, int r, int g, int b, int tol)
{
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++)
            if (!px_is(x, y, r, g, b, tol)) return false;
    return true;
}

// ---- building lists in clip space (an identity view_proj: GL clip z -1..1) -------------------------------------

static VfxView g_view;

static void add_rect(VfxDrawList *dl, const VfxState *st, int x0, int y0, int x1, int y1, f32 z, const u8 prim[4], const u8 env[4],
                     f32 u1, f32 v1)
{
    f32 l = (f32)x0 / W * 2.0F - 1.0F, r = (f32)x1 / W * 2.0F - 1.0F;
    f32 t = 1.0F - (f32)y0 / H * 2.0F, b = 1.0F - (f32)y1 / H * 2.0F;
    f32 p[4][3] = { { l, t, z }, { r, t, z }, { r, b, z }, { l, b, z } };
    f32 uv[4][2] = { { 0, 0 }, { u1, 0 }, { u1, v1 }, { 0, v1 } };
    u8 pr[4][4], en[4][4];
    for (int i = 0; i < 4; i++) memcpy(pr[i], prim, 4), memcpy(en[i], env, 4);
    if (st->flags & (VFX_FB | VFX_MASK)) {
        vfx_dl_quad3(dl, st, p, uv, uv, uv, pr, en);
    } else {
        vfx_dl_quad(dl, st, p, uv, pr, en);
    }
}

static VfxState mk(u8 blend, u8 flags)
{
    VfxState s = vfx_state_default();
    s.blend = blend;
    s.flags = flags;
    return s;
}

static const u8 BLACK0[4] = { 0, 0, 0, 0 };

// One frame into g_tgt: clear to BG (+ depth 1), `fn` draws, read back.
static void frame(bool depth_in_pass, void (*fn)(void))
{
    u32 w, h;
    CHECK(gfx_frame_begin(g_dev, &w, &h) == GFX_FRAME_OK);
    gfx_clear(0.0F, 0.0F, 0.0F);
    GfxPassDesc pd = gfx_pass_clear(g_tgt, 0.4F, 0.6F, 0.8F, 1.0F);
    pd.keep_depth = true;
    pd.no_depth = !depth_in_pass;
    CHECK(gfx_pass_begin(g_dev, &pd));
    fn();
    gfx_pass_end(g_dev);
    CHECK(gfx_target_read(g_dev, g_tgt, g_img));
    gfx_frame_submit(g_dev);
}

static void draw(VfxDrawList *dl)
{
    vfx_gpu_draw(dl, &g_view, NULL);
    vfx_dl_free(dl);
    memset(dl, 0, sizeof *dl);
}

// ---- tests -----------------------------------------------------------------------------------------------------

static void scene_blends(void)
{
    VfxDrawList dl = { 0 };
    // four columns of 16 px: alpha, add, subtract, alpha with a half alpha-tested away
    const u8 a_prim[4] = { 255, 0, 0, 128 }, add_prim[4] = { 100, 50, 0, 128 }, sub_prim[4] = { 50, 60, 70, 255 };
    VfxState s = mk(VFX_BLEND_ALPHA, 0);
    add_rect(&dl, &s, 0, 0, 16, 64, 0.0F, a_prim, BLACK0, 1, 1);
    s = mk(VFX_BLEND_ADD, 0);
    add_rect(&dl, &s, 16, 0, 32, 64, 0.0F, add_prim, BLACK0, 1, 1);
    s = mk(VFX_BLEND_SUB, 0);
    add_rect(&dl, &s, 32, 0, 48, 64, 0.0F, sub_prim, BLACK0, 1, 1);
    // the GX alpha test: pass = (a > 128) and always: a quad of alpha 100 vanishes, one of 200 draws
    s = mk(VFX_BLEND_ALPHA, 0);
    s.cmp0 = VFX_CMP_GREATER, s.ref0 = 128;
    const u8 lo[4] = { 0, 255, 0, 100 }, hi[4] = { 0, 255, 0, 255 };
    add_rect(&dl, &s, 48, 0, 64, 32, 0.0F, lo, BLACK0, 1, 1);
    add_rect(&dl, &s, 48, 32, 64, 64, 0.0F, hi, BLACK0, 1, 1);
    draw(&dl);
}

static void test_blends(void)
{
    frame(true, scene_blends);
    // alpha 128/255 of red over (102,153,204)
    CHECK(rgn(1, 1, 15, 63, 179, 76, 102, 2));
    // add: + prim * 128/255
    CHECK(rgn(17, 1, 31, 63, 152, 178, 204, 2));
    // subtract: dst - src, the alpha ignored
    CHECK(rgn(33, 1, 47, 63, 52, 93, 134, 1));
    // alpha test
    CHECK(rgn(49, 1, 63, 31, BG[0], BG[1], BG[2], 0));
    CHECK(rgn(49, 33, 63, 63, 0, 255, 0, 0));
    // the destination alpha stays 255
    CHECK(g_img[(10 * W + 5) * 4 + 3] == 255);
}

static void scene_depth(void)
{
    VfxDrawList dl = { 0 };
    const u8 green[4] = { 0, 255, 0, 255 }, red[4] = { 255, 0, 0, 255 }, blue[4] = { 0, 0, 255, 255 };
    const u8 magenta[4] = { 255, 0, 255, 255 }, cyan[4] = { 0, 255, 255, 255 }, yellow[4] = { 255, 255, 0, 255 };
    VfxState zw = mk(VFX_BLEND_ALPHA, VFX_ZTEST | VFX_ZWRITE), zt = mk(VFX_BLEND_ALPHA, VFX_ZTEST), w_only = mk(VFX_BLEND_ALPHA, VFX_ZWRITE);
    // region A (0,0)-(32,32): green writes depth 0.5; red behind it (z +0.5 -> depth 0.75) fails; blue in front (-0.5 -> 0.25) passes
    add_rect(&dl, &zw, 0, 0, 32, 32, 0.0F, green, BLACK0, 1, 1);
    add_rect(&dl, &zt, 0, 0, 32, 32, 0.5F, red, BLACK0, 1, 1);
    // region B (32,0)-(64,32): the same depth again: LEQUAL passes a tie
    add_rect(&dl, &zw, 32, 0, 64, 32, 0.0F, green, BLACK0, 1, 1);
    add_rect(&dl, &zt, 32, 0, 64, 32, 0.0F, yellow, BLACK0, 1, 1);   // equal depth: LEQUAL passes
    draw(&dl);
    // (a second list: its vertex write splits the pass; colour and depth must survive it)
    add_rect(&dl, &zt, 0, 0, 32, 32, 0.5F, red, BLACK0, 1, 1);        // still behind the first list's green: fails
    add_rect(&dl, &zt, 8, 8, 24, 24, -0.5F, blue, BLACK0, 1, 1);       // in front: passes
    // region C (0,32)-(32,64): ZWRITE without ZTEST writes no depth (GL's rule): magenta, then a far cyan with the test passes over it
    add_rect(&dl, &w_only, 0, 32, 32, 64, -0.5F, magenta, BLACK0, 1, 1);
    add_rect(&dl, &zt, 0, 32, 32, 64, 0.5F, cyan, BLACK0, 1, 1);
    draw(&dl);
}

static void test_depth(void)
{
    frame(true, scene_depth);
    CHECK(rgn(1, 1, 7, 31, 0, 255, 0, 0));       // green; red failed the test (also in the second list: the depth survived the split)
    CHECK(rgn(25, 1, 31, 31, 0, 255, 0, 0));
    CHECK(rgn(1, 1, 31, 7, 0, 255, 0, 0));
    CHECK(rgn(9, 9, 23, 23, 0, 0, 255, 0));      // blue in front passed after the split
    CHECK(rgn(33, 1, 63, 31, 255, 255, 0, 0));   // LEQUAL: an equal depth passes
    CHECK(rgn(1, 33, 31, 63, 0, 255, 255, 0));   // cyan passed: the magenta write-only op wrote no depth
}

static void scene_nodepth(void)
{
    VfxDrawList dl = { 0 };
    const u8 green[4] = { 0, 255, 0, 255 }, red[4] = { 255, 0, 0, 255 };
    VfxState zw = mk(VFX_BLEND_ALPHA, VFX_ZTEST | VFX_ZWRITE);
    add_rect(&dl, &zw, 0, 0, 32, 32, 0.0F, green, BLACK0, 1, 1);
    add_rect(&dl, &zw, 0, 0, 32, 32, 0.5F, red, BLACK0, 1, 1);   // no depth attachment in the pass: nothing to test, the later op wins
    draw(&dl);
}

static void test_no_depth_pass(void)
{
    frame(false, scene_nodepth);
    CHECK(rgn(1, 1, 31, 31, 255, 0, 0, 0));
}

// 2x1 textures
static u32 tex2x1(const u8 a[4], const u8 b[4])
{
    u8 px[8];
    memcpy(px, a, 4), memcpy(px + 4, b, 4);
    return vfx_gpu_gpu().tex_create(NULL, px, 2, 1, false);
}

static u32 s_tex_colour, s_tex_mask, s_tex_warp_x, s_tex_warp_y, s_tex_one;

static void scene_mask(void)
{
    VfxDrawList dl = { 0 };
    const u8 white[4] = { 255, 255, 255, 255 };
    // colour texture: left red, right blue; mask: left 255, right 0 (its intensity is the alpha): the right half is not drawn
    VfxState s = mk(VFX_BLEND_ALPHA, VFX_MASK | VFX_NEAREST);
    s.tex = s_tex_colour, s.tex2 = s_tex_mask;
    add_rect(&dl, &s, 0, 0, 32, 32, 0.0F, white, BLACK0, 1, 1);
    // the same with a mirrored s: u in 0..2 shows red, blue, then (mirrored) blue, red
    s = mk(VFX_BLEND_ALPHA, VFX_NEAREST | VFX_MIRROR_S);
    s.tex = s_tex_colour;
    add_rect(&dl, &s, 0, 32, 64, 64, 0.0F, white, BLACK0, 2, 1);
    // repeat: u in 0..2 shows red, blue, red, blue
    s = mk(VFX_BLEND_ALPHA, VFX_NEAREST | VFX_REPEAT);
    s.tex = s_tex_colour;
    add_rect(&dl, &s, 32, 0, 64, 32, 0.0F, white, BLACK0, 2, 1);
    draw(&dl);
}

static void test_mask_and_wrap(void)
{
    frame(true, scene_mask);
    CHECK(rgn(1, 1, 8, 31, 255, 0, 0, 0));                            // masked: left half red (the mask is sampled linearly: clear of its edge)
    CHECK(rgn(24, 1, 31, 31, BG[0], BG[1], BG[2], 0));                // right half masked away
    // mirrored s over 64 px, u 0..2: [0,16) red, [16,32) blue, [32,48) blue, [48,64) red
    CHECK(rgn(1, 33, 15, 63, 255, 0, 0, 0) && rgn(17, 33, 31, 63, 0, 0, 255, 0));
    CHECK(rgn(33, 33, 47, 63, 0, 0, 255, 0) && rgn(49, 33, 63, 63, 255, 0, 0, 0));
    // repeat over 32 px, u 0..2: red [32,40), blue [40,48), red [48,56), blue [56,64)
    CHECK(rgn(33, 1, 39, 31, 255, 0, 0, 0) && rgn(41, 1, 47, 31, 0, 0, 255, 0));
    CHECK(rgn(49, 1, 55, 31, 255, 0, 0, 0) && rgn(57, 1, 63, 31, 0, 0, 255, 0));
}

static void scene_fb(void)
{
    VfxDrawList dl = { 0 };
    const u8 red[4] = { 255, 0, 0, 255 }, blue[4] = { 0, 0, 255, 255 }, green[4] = { 0, 255, 0, 255 }, yellow[4] = { 255, 255, 0, 255 };
    const u8 white[4] = { 255, 255, 255, 255 };
    VfxState o = mk(VFX_BLEND_ALPHA, 0);
    // the scene: top half red | blue, bottom half green over yellow
    add_rect(&dl, &o, 0, 0, 32, 32, 0.0F, red, BLACK0, 1, 1);
    add_rect(&dl, &o, 32, 0, 64, 32, 0.0F, blue, BLACK0, 1, 1);
    add_rect(&dl, &o, 0, 32, 64, 48, 0.0F, green, BLACK0, 1, 1);
    add_rect(&dl, &o, 0, 48, 64, 64, 0.0F, yellow, BLACK0, 1, 1);
    // two refractions (one frame-buffer copy for both): the warp texture's red channel 1.0 moves the sample by +fb_k/2 of the width
    // (8 px of 64) to the right, its green channel 1.0 by 8 px DOWN the picture
    VfxState f = mk(VFX_BLEND_ALPHA, VFX_FB);
    f.tex2 = s_tex_one, f.tex3 = s_tex_warp_x, f.fb_k = 0.25F;
    add_rect(&dl, &f, 16, 0, 48, 32, 0.0F, white, BLACK0, 1, 1);
    f.tex3 = s_tex_warp_y;
    add_rect(&dl, &f, 0, 32, 16, 64, 0.0F, white, BLACK0, 1, 1);
    draw(&dl);
}

static void test_fb(void)
{
    vfx_gpu_stats();
    u32 c0 = vfx_gpu_stats().fb_copies;
    frame(true, scene_fb);
    CHECK(vfx_gpu_stats().fb_copies == c0 + 1);   // one copy for both ops
    CHECK(vfx_gpu_stats().skip_fb == 0);
    // op 1 over x 16..48: the output at x shows the scene at x + 8: red up to x = 23, blue from 24
    CHECK(rgn(17, 1, 23, 31, 255, 0, 0, 0));
    CHECK(rgn(25, 1, 47, 31, 0, 0, 255, 0));
    CHECK(rgn(1, 1, 15, 31, 255, 0, 0, 0));       // outside the op: the scene itself
    // op 2 over x 0..16, rows 32..64: the output at row y shows the scene at row y + 8: green while y + 8 < 48 (y < 40), then yellow
    CHECK(rgn(1, 33, 15, 39, 0, 255, 0, 0));
    CHECK(rgn(1, 41, 15, 63, 255, 255, 0, 0));
    CHECK(rgn(20, 33, 63, 47, 0, 255, 0, 0));     // beside the op the scene is untouched
}

// VFX_PROG_TEV (Brawl's 3-stage particles): stage 0 PREV = C0 (prim), stage 1 C2 = C1 (prim2), stage 2 colour (PREV + C2) / 2 and alpha
// PREV + C2 clamped; no textures (white). Left half: prim red 200 / prim2 blue 200, alphas 128 each (sum 1: opaque purple); right half: a
// one-stage program (PREV = C0 alone) with alpha 128 over the background
static void scene_tev(void)
{
    VfxDrawList dl = { 0 };
    VfxState s = mk(VFX_BLEND_ALPHA, 0);
    s.prog = VFX_PROG_TEV;
    s.tev_src = 1u | 3u << 4 | 0u << 8 | 1u << 12 | 2u << 16 | 3u << 20 | 4u << 24;   // C0 prim, C1 prim2, C2 none, K0..K3 prim env prim2 env2
    const u32 clamp = 1u << 5;
    s.tev[0][0] = 14u | 2u << 4 | 8u << 8 | 15u << 12 | 7u << 16 | 1u << 20 | 4u << 24 | 7u << 28;   // mix(K, C0, texc); A0 x texa
    s.tev[0][1] = clamp | 0u << 6 | 13u << 8 | 29u << 16;
    s.tev[1][0] = 14u | 4u << 4 | 8u << 8 | 15u << 12 | 7u << 16 | 2u << 20 | 4u << 24 | 7u << 28;   // mix(K, C1, texc); A1 x texa -> C2
    s.tev[1][1] = clamp | 3u << 6 | 15u << 8 | 31u << 16;
    s.tev[2][0] = 0u | 6u << 4 | 13u << 8 | 15u << 12 | 0u << 16 | 7u << 20 | 7u << 24 | 3u << 28;   // mix(PREV, C2, 1/2); PREV + C2.a
    s.tev[2][1] = clamp | 0u << 6 | 4u << 8 | 4u << 16;
    s.tev_n = 3;
    f32 p[4][3] = { { -1, 1, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { -1, -1, 0 } }, uv[4][2] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 } };
    const u8 col[4][4] = { { 200, 0, 0, 128 }, { 0, 0, 0, 0 }, { 0, 0, 200, 128 }, { 0, 0, 0, 0 } };
    vfx_dl_quad_tev(&dl, &s, p, uv, uv, col);
    s.tev_n = 1;
    f32 q[4][3] = { { 0, 1, 0 }, { 1, 1, 0 }, { 1, -1, 0 }, { 0, -1, 0 } };
    vfx_dl_quad_tev(&dl, &s, q, uv, uv, col);
    draw(&dl);
}

static void test_tev(void)
{
    frame(false, scene_tev);
    CHECK(rgn(1, 1, 31, 63, 100, 0, 100, 3));
    CHECK(rgn(33, 1, 63, 63, 151, 76, 102, 4));   // 200 x 0.5 + (102, 153, 204) x 0.5
}

static void test_stats(void)
{
    VfxGpuStats s = vfx_gpu_stats();
    CHECK(s.skip_pipeline == 0 && s.skip_texture == 0 && s.skip_fb == 0 && s.skip_stream == 0);
    CHECK(vfx_gpu_variant_count() == 60u *   // 5 programs (plain, mask, fb, eft, tev) x 3 blends x 4 depth states
           (gfx_gpu_screen_format(g_dev) == SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM ? 1u : 2u));
}

int main(int argc, char **argv)
{
    static char cache[512];
    snprintf(cache, sizeof cache, "%s/q%d", argc > 1 ? argv[1] : "/tmp/smashengine/gpu3/vfx_cache", (int)SDL_GetTicks());
    sm_cache_set_root(cache);
    sm_cache_set_enabled(true);
    SDL_setenv_unsafe("SM_GFX", "gpu", 1);
    SDL_setenv_unsafe("SDL_AUDIO_DRIVER", "dummy", 1);
    gfx_backend_select_from_env();
    if (gfx_backend_is_gl()) {
        printf("gfx_vfx: the gpu backend is not built in; skipped\n");
        return 77;
    }
    gfx_headless_hints();
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        printf("gfx_vfx: no video subsystem (%s); skipped\n", SDL_GetError());
        return 77;
    }
    g_dev = gfx_device_create(NULL, false);
    if (!g_dev) {
        printf("gfx_vfx: no SDL_GPU device (%s); skipped\n", SDL_GetError());
        SDL_Quit();
        return 77;
    }
    printf("gfx_vfx: %s\n", gfx_device_driver(g_dev));
    CHECK(gfx_set_offscreen(g_dev, W, H));
    g_tgt = gfx_target_create(g_dev, W, H, GFX_FMT_RGBA8, true);
    CHECK(g_tgt != NULL);
    CHECK(vfx_gpu_init());
    printf("gfx_vfx: %u pipelines at init\n", vfx_gpu_variant_count());
    for (int i = 0; i < 16; i++) g_view.view_proj[i] = (i % 5 == 0) ? 1.0F : 0.0F;   // identity
    g_view.fb_w = W, g_view.fb_h = H;
    {
        const u8 red[4] = { 255, 0, 0, 255 }, blue[4] = { 0, 0, 255, 255 }, on[4] = { 255, 255, 255, 255 }, off[4] = { 0, 0, 0, 255 };
        s_tex_colour = tex2x1(red, blue);
        s_tex_mask = tex2x1(on, off);
        const u8 wx[4] = { 255, 128, 128, 255 }, wy[4] = { 128, 255, 128, 255 };   // 128 -> 0.502: a 0.002 bias is under the sampling's 1/64 steps
        s_tex_warp_x = tex2x1(wx, wx);
        s_tex_warp_y = tex2x1(wy, wy);
        s_tex_one = tex2x1(on, on);
        CHECK(s_tex_colour && s_tex_mask && s_tex_warp_x && s_tex_warp_y && s_tex_one);
    }
    test_blends();
    test_depth();
    test_no_depth_pass();
    test_mask_and_wrap();
    test_fb();
    test_tev();
    test_stats();
    vfx_gpu_shutdown();
    gfx_target_destroy(g_dev, g_tgt);
    gfx_device_destroy(g_dev);
    SDL_Quit();
    printf(g_fail ? "gfx_vfx: %d FAILED\n" : "gfx_vfx: all passed\n", g_fail);
    return g_fail ? 1 : 0;
}
#endif
