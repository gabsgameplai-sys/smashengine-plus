// gpu2d.c — the SDL_GPU backend's 2D renderers, headless (docs/sdl_gpu_port.md phase 2a): ui_render (rects, borders, lines, the
// stroke font, alpha blending over earlier lists in one pass, i.e. across the pass splits the vertex ring makes), a scissor set
// after a stream write, ddraw's lines, and imgarray (RGBA8 and BC3 arrays: a crossfade and the image's orientation), compared
// against exact expected pixels (blend maths by hand; BC3 with a small tolerance). The text path (text_gpu.c) lives in the app
// and is covered by the shell screenshots' A/B. SKIPs (77) without an SDL_GPU device.
#ifndef SM_GPU
#include <stdio.h>
int main(void)
{
    printf("gfx_gpu2d: SM_GPU is off; skipped\n");
    return 77;
}
#else
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ddraw.h"
#include "gfx.h"
#include "gfx_gpu.h"
#include "gfx_gpu2d.h"
#include "gfx_shader.h"
#include "imgarray.h"
#include "sm_cache.h"
#include "ui_render.h"

static int g_fail;
#define CHECK(c)                                                                \
    do {                                                                        \
        if (!(c)) {                                                             \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);                 \
            g_fail++;                                                           \
        }                                                                       \
    } while (0)

enum { W = 640, H = 360 };   // 2 px per UI unit
static GfxDevice *g_dev;
static u8 g_img[W * H * 4];

static bool near_px(int x, int y, int r, int g, int b, int a, int tol)
{
    const u8 *p = g_img + ((size_t)y * W + x) * 4;
    return abs(p[0] - r) <= tol && abs(p[1] - g) <= tol && abs(p[2] - b) <= tol && abs(p[3] - a) <= tol;
}

static bool region(int x0, int y0, int x1, int y1, int r, int g, int b, int a, int tol)
{
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++)
            if (!near_px(x, y, r, g, b, a, tol)) {
                const u8 *p = g_img + ((size_t)y * W + x) * 4;
                printf("  pixel (%d,%d) = %u,%u,%u,%u, wanted %d,%d,%d,%d (+-%d)\n", x, y, p[0], p[1], p[2], p[3], r, g, b, a, tol);
                return false;
            }
    return true;
}

// One frame: black clear, the screen pass open, `draw` runs, the pass closes, the pixels are read.
static void frame(void (*draw)(void))
{
    u32 w, h;
    CHECK(gfx_frame_begin(g_dev, &w, &h) == GFX_FRAME_OK);
    gfx_clear(0.0F, 0.0F, 0.0F);
    GfxPassDesc pd = { 0 };
    pd.no_depth = true;
    CHECK(gfx_pass_begin(g_dev, &pd));
    draw();
    gfx_pass_end(g_dev);
    CHECK(gfx_read_pixels(g_dev, W, H, g_img));
    gfx_frame_submit(g_dev);
}

static UiDrawList s_dl;

static void draw_lists(void)
{
    // list 1: an opaque red rect, a half-transparent green one, a border, a line, stroke text
    s_dl.count = 0;
    uidl_rect(&s_dl, 10, 10, 20, 20, ui_rgba(255, 0, 0, 255));
    uidl_rect(&s_dl, 50, 10, 20, 20, ui_rgba(0, 255, 0, 128));
    uidl_border(&s_dl, 10, 60, 40, 20, ui_rgba(255, 255, 255, 255));
    uidl_line(&s_dl, 100, 100, 200, 100, ui_rgba(255, 255, 255, 255));
    uidl_text(&s_dl, 10, 150, 12, ui_rgba(255, 255, 255, 255), "HI");
    uidl_image(&s_dl, 220, 10, 20, 20, 1, ui_rgba(255, 255, 255, 255), 0);   // (no hook: skipped with one log line)
    ui_render_draw(&s_dl, W, H);
    // list 2, same pass: a half-transparent blue rect over the red one (the pass was split by list 1's stream write)
    s_dl.count = 0;
    uidl_rect(&s_dl, 20, 15, 20, 20, ui_rgba(0, 0, 255, 128));
    ui_render_draw(&s_dl, W, H);
}

static void test_ui_render(void)
{
    frame(draw_lists);
    CHECK(region(22, 22, 38, 28, 255, 0, 0, 255, 0));          // red, above the blue rect (UI y 15..35 = px 30..70)
    CHECK(region(104, 22, 136, 58, 0, 128, 0, 255, 1));        // green at 128/255 over black; alpha 128 + 255 * 127/255
    CHECK(region(45, 35, 55, 55, 127, 0, 128, 255, 1));        // blue(128) over red: half and half
    CHECK(region(42, 62, 78, 68, 0, 0, 128, 255, 1));          // blue over black, below the red
    CHECK(near_px(40, 119, 255, 255, 255, 255, 0));            // the border's top edge (0.7 UI units = 1.4 px thick)
    CHECK(near_px(40, 140, 0, 0, 0, 255, 0));                  // its inside stays clear
    CHECK(near_px(300, 199, 255, 255, 255, 255, 0) && near_px(300, 200, 255, 255, 255, 255, 0));   // the line, 1.4 px at y = 200
    CHECK(near_px(300, 190, 0, 0, 0, 255, 0) && near_px(300, 210, 0, 0, 0, 255, 0));
    int lit = 0;
    for (int y = 296; y < 330; y++)
        for (int x = 18; x < 70; x++)
            if (g_img[((size_t)y * W + x) * 4] > 128) lit++;
    CHECK(lit > 30);                                           // the stroke text "HI" drew something
    CHECK(region(440, 20, 480, 60, 0, 0, 0, 255, 0));          // the image command drew nothing
}

// ---- a scissor set after a stream write (the write splits the pass and drops what was set on it) ----------------------
static GfxProgram *s_prog;
static GfxVertexLayout s_lay;

static void draw_scissor(void)
{
    const UiVert v[6] = { { -1, -1, 0xFF0000FFu }, { 1, -1, 0xFF0000FFu }, { 1, 1, 0xFF0000FFu },
                          { -1, -1, 0xFF0000FFu }, { 1, 1, 0xFF0000FFu }, { -1, 1, 0xFF0000FFu } };   // red, full screen, clip space
    SDL_GPUBufferBinding vb;
    CHECK(gfx_gpu_stream_write(g_dev, v, sizeof v, &vb));
    SDL_GPURenderPass *rp = gfx_gpu_pass(g_dev);
    SDL_GPUGraphicsPipeline *pl = gpu2d_pipeline(g_dev, s_prog, &s_lay, GFX_PRIM_TRIANGLES, G2D_ALPHA);
    CHECK(pl != NULL);
    if (!pl) return;
    const f32 xf[4] = { 1, 1, 0, 0 };
    Gpu2DBlocks u;
    gpu2d_blocks_init(&u);
    gpu2d_set(&u, s_prog, GFX_STAGE_VERTEX, "u_xform", xf, 16);
    SDL_BindGPUGraphicsPipeline(rp, pl);
    SDL_BindGPUVertexBuffers(rp, 0, &vb, 1);
    SDL_Rect sc = { 100, 50, 200, 100 };   // top-left origin
    SDL_SetGPUScissor(rp, &sc);
    gpu2d_push(gfx_gpu_cmdbuf(g_dev), s_prog, &u);
    SDL_DrawGPUPrimitives(rp, 6, 1, 0, 0);
}

static void test_scissor(void)
{
    gpu2d_warm(g_dev, s_prog, &s_lay, GFX_PRIM_TRIANGLES, 1u << G2D_ALPHA);
    frame(draw_scissor);
    CHECK(region(100, 50, 300, 150, 255, 0, 0, 255, 0));
    CHECK(region(0, 0, W, 50, 0, 0, 0, 255, 0));
    CHECK(region(0, 150, W, H, 0, 0, 0, 255, 0));
    CHECK(region(0, 50, 100, 150, 0, 0, 0, 255, 0));
    CHECK(region(300, 50, W, 150, 0, 0, 0, 255, 0));
}

// ---- ddraw -------------------------------------------------------------------------------------------------------------
static void draw_lines(void)
{
    ddraw_begin();
    ddraw_line((Vec2){ -1.0F, 0.0F }, (Vec2){ 1.0F, 0.0F }, dd_rgba(255, 255, 255, 255));   // across the middle
    ddraw_line((Vec2){ 0.5F, -1.0F }, (Vec2){ 0.5F, 1.0F }, dd_rgba(255, 0, 0, 255));       // a vertical, three quarters across
    ddraw_flush((Vec2){ 0, 0 }, (Vec2){ 1, 1 });
}

static void test_ddraw(void)
{
    frame(draw_lines);
    bool white = near_px(100, 179, 255, 255, 255, 255, 0) || near_px(100, 180, 255, 255, 255, 255, 0);
    CHECK(white);
    CHECK(near_px(100, 100, 0, 0, 0, 255, 0) && near_px(100, 260, 0, 0, 0, 255, 0));
    bool red = near_px(479, 90, 255, 0, 0, 255, 0) || near_px(480, 90, 255, 0, 0, 255, 0);
    CHECK(red);
}

// ---- imgarray ----------------------------------------------------------------------------------------------------------
static ImgArray *s_arr;
static ImgArrayDraw s_ad;

static void draw_array(void) { imgarray_draw(s_arr, &s_ad); }

static void test_imgarray(bool bc3)
{
    if (bc3) unsetenv("SM_NO_S3TC");
    else setenv("SM_NO_S3TC", "1", 1);
    s_arr = imgarray_create(16, 16, 3);
    CHECK(s_arr != NULL);
    if (!s_arr) return;
    CHECK(imgarray_compressed(s_arr) == bc3 || bc3);   // (BC3 only where the device takes it)
    u8 lay[16 * 16 * 4];
    for (int i = 0; i < 16 * 16; i++) lay[i * 4] = 255, lay[i * 4 + 1] = 0, lay[i * 4 + 2] = 0, lay[i * 4 + 3] = 255;   // red
    imgarray_set_layer(s_arr, 0, lay);
    for (int i = 0; i < 16 * 16; i++) lay[i * 4] = 0, lay[i * 4 + 2] = 255;   // blue
    imgarray_set_layer(s_arr, 1, lay);
    for (int y = 0; y < 16; y++)   // top half green, bottom half red (premultiplied opaque)
        for (int x = 0; x < 16; x++) {
            u8 *p = lay + ((size_t)y * 16 + x) * 4;
            p[0] = y < 8 ? 0 : 255, p[1] = y < 8 ? 255 : 0, p[2] = 0, p[3] = 255;
        }
    imgarray_set_layer(s_arr, 2, lay);
    const int tol = bc3 ? 8 : 1;
    memset(&s_ad, 0, sizeof s_ad);
    s_ad.clip[0] = -1, s_ad.clip[1] = 1, s_ad.clip[2] = 1, s_ad.clip[3] = -1;   // the whole screen, top-left first
    s_ad.uv[2] = s_ad.uv[3] = 1;
    s_ad.tint[0] = s_ad.tint[1] = s_ad.tint[2] = s_ad.tint[3] = 1;
    // a crossfade of red and blue, half way
    s_ad.layer_a = 0, s_ad.layer_b = 1, s_ad.mix = 0.5F;
    frame(draw_array);
    CHECK(region(10, 10, W - 10, H - 10, 127, 0, 128, 255, tol + 1));
    // layer 2 alone: green on top, red below (the image's first row is the top of the quad)
    s_ad.layer_a = s_ad.layer_b = 2, s_ad.mix = 0;
    frame(draw_array);
    CHECK(region(10, 10, W - 10, 150, 0, 255, 0, 255, tol));
    CHECK(region(10, 210, W - 10, H - 10, 255, 0, 0, 255, tol));
    // a half tint (straight 0.5 -> premultiplied 0.25, alpha 0.5) over a blue backdrop: (64,0,128,255)
    s_ad.layer_a = s_ad.layer_b = 0;
    s_ad.tint[0] = s_ad.tint[1] = s_ad.tint[2] = s_ad.tint[3] = 0.5F;
    s_ad.backdrop[2] = 1, s_ad.backdrop[3] = 1;
    frame(draw_array);
    CHECK(region(10, 10, W - 10, H - 10, 64, 0, 128, 255, tol + 1));
    imgarray_destroy(s_arr);
    printf("  imgarray %s done\n", bc3 ? "bc3 (where the device takes it)" : "rgba8");
}

// ---- main --------------------------------------------------------------------------------------------------------------
static void rm_file(const char *path, const char *rel, u64 size, f64 mtime, void *user)
{
    (void)rel, (void)size, (void)mtime, (void)user;
    SDL_RemovePath(path);
}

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
    snprintf(cache, sizeof cache, "%s/q%d", argc > 1 ? argv[1] : "/tmp/smashengine/gpu2a/gpu2d_cache", (int)SDL_GetTicks());
    sm_cache_set_root(cache);
    sm_cache_set_enabled(true);
    SDL_setenv_unsafe("SM_GFX", "gpu", 1);
    SDL_setenv_unsafe("SDL_AUDIO_DRIVER", "dummy", 1);
    gfx_backend_select_from_env();
    if (gfx_backend_is_gl()) {
        printf("gfx_gpu2d: the gpu backend is not built in; skipped\n");
        return 77;
    }
    gfx_headless_hints();
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        printf("gfx_gpu2d: no video subsystem (%s); skipped\n", SDL_GetError());
        return 77;
    }
    g_dev = gfx_device_create(NULL, false);
    if (!g_dev) {
        printf("gfx_gpu2d: no SDL_GPU device (%s); skipped\n", SDL_GetError());
        SDL_Quit();
        return 77;
    }
    printf("gfx_gpu2d: %s\n", gfx_device_driver(g_dev));
    CHECK(gfx_set_offscreen(g_dev, W, H));
    CHECK(ui_render_init());
    CHECK(ddraw_init());

    // the scissor test's own program: ui_render's body
    CHECK(gpu2d_compile(g_dev, ui_render_glsl, "scissor-test", &s_prog));
    s_lay.nbuffers = 1, s_lay.buffer[0].pitch = sizeof(UiVert), s_lay.nattrs = 2;
    s_lay.attr[0].location = 0, s_lay.attr[0].offset = 0, s_lay.attr[0].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
    s_lay.attr[1].location = 1, s_lay.attr[1].offset = 8, s_lay.attr[1].format = SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM;

    test_ui_render();
    test_scissor();
    test_ddraw();
    test_imgarray(false);
    test_imgarray(true);

    gfx_program_destroy(gfx_gpu_device(g_dev), s_prog);
    ddraw_shutdown();
    ui_render_shutdown();
    gfx_shader_shutdown();
    gfx_device_destroy(g_dev);
    cache_cleanup(cache);
    SDL_Quit();
    if (g_fail) {
        printf("gfx_gpu2d: %d check(s) failed\n", g_fail);
        return 1;
    }
    printf("gfx_gpu2d: ok\n");
    return 0;
}
#endif
