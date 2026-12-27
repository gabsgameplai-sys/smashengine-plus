// mesh.c — the model pass on the gpu backend, headless (docs/sdl_gpu_port.md phase 4): flat and textured N64 draws and a TEV stage program
// through the shared program (SM_MESH_UBER) and through the specialised one (same pixels), the GX blend factors, depth LEQUAL / GEQUAL
// ("behind"), culling, the decal bias, skinning by a palette, the float capture target and its readback, a target sampled by a model in a
// second pass (the flip rule), the shader cache hit of a second run, the shared program drawing before the specialised one is ready.
// Compared against exact expected pixels. SKIPs (77) without an SDL_GPU device.
#ifndef SM_GPU
#include <stdio.h>
int main(void)
{
    printf("gfx_gpu_mesh: SM_GPU is off; skipped\n");
    return 77;
}
#else
#include <SDL3/SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "gfx.h"
#include "gfx_gpu.h"
#include "mesh.h"
#include "sm_cache.h"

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

// One frame: black clear, the screen's pass open WITH depth (kept), `draw` runs, the pass closes, the pixels are read.
static void frame(void (*draw)(void))
{
    u32 w, h;
    CHECK(gfx_frame_begin(g_dev, &w, &h) == GFX_FRAME_OK);
    gfx_clear(0.0F, 0.0F, 0.0F);
    GfxPassDesc pd = { 0 };
    pd.depth_load = GFX_LOAD_CLEAR;
    pd.clear_depth = 1.0F;
    pd.keep_depth = true;
    CHECK(gfx_pass_begin(g_dev, &pd));
    draw();
    gfx_pass_end(g_dev);
    CHECK(gfx_read_pixels(g_dev, W, H, g_img));
    gfx_frame_submit(g_dev);
    mesh_frame_end();
}

// ---- models ----
static const Mat43 kIdent = { { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 }, { 0, 0, 0 } } };

static MeshView view(void)
{
    MeshView v;
    memset(&v, 0, sizeof v);
    for (int i = 0; i < 4; i++) v.view_proj[i * 5] = v.view[i * 5] = 1.0F;
    v.light_dir = (Vec3){ 0, 0, 1 };
    v.light_col[0] = v.light_col[1] = v.light_col[2] = 1.0F;
    v.ambient[0] = v.ambient[1] = v.ambient[2] = 1.0F;
    v.tint[0] = v.tint[1] = v.tint[2] = v.tint[3] = 1.0F;
    return v;
}

// A quad over [x0,x1] x [y0,y1] at depth z (clip space), counter-clockwise, uv (0,0) at its top-left corner.
static void quad(RmModel *m, f32 x0, f32 y0, f32 x1, f32 y1, f32 z, bool cw)
{
    RmVertex *v = rm_push_verts(m, 6);
    const f32 p[6][2] = { { x0, y0 }, { x1, y0 }, { x1, y1 }, { x0, y0 }, { x1, y1 }, { x0, y1 } };
    const f32 uv[6][2] = { { 0, 1 }, { 1, 1 }, { 1, 0 }, { 0, 1 }, { 1, 0 }, { 0, 0 } };   // (v = 0 at the TOP: y1)
    for (int i = 0; i < 6; i++) {
        int k = cw ? (i % 3 == 0 ? i : i % 3 == 1 ? i + 1 : i - 1) : i;   // (swap the 2nd and 3rd of each triangle: clockwise)
        memset(&v[i], 0, sizeof v[i]);
        v[i].pos[0] = p[k][0], v[i].pos[1] = p[k][1], v[i].pos[2] = z;
        v[i].uv0[0] = uv[k][0], v[i].uv0[1] = uv[k][1];
        v[i].color[0] = v[i].color[1] = v[i].color[2] = v[i].color[3] = 255;
    }
}

// A flat colour through the N64 combiner: (PRIM - 0) * 1 + 0 for colour and alpha.
static RmDraw *draw_prim(RmModel *m, u32 first, u32 flags, u8 r, u8 g, u8 b, u8 a)
{
    RmDraw *d = rm_push_draw(m);
    d->first = first, d->count = 6;
    d->flags = flags;
    for (int k = 0; k < RM_MAPS; k++) d->tex[k] = -1;
    const u8 c[4] = { 3, 7, 6, 7 };
    memcpy(d->cc[0].c, c, 4), memcpy(d->cc[0].a, c, 4);
    d->prim[0] = r, d->prim[1] = g, d->prim[2] = b, d->prim[3] = a;
    return d;
}

static MeshGpu *upload(RmModel *m)
{
    MeshGpu *g = mesh_upload(m);
    return g;
}

static void wait_pipelines(void)
{
    for (int i = 0; i < 4000 && mesh_programs_pending(); i++) {
        mesh_programs_pump(0.0);
        SDL_Delay(2);
    }
}

// ---- the scene of the exactness test: a 2x2 point-sampled texture (left) and a two-stage TEV material (right) ----
static MeshGpu *s_g;
static const u32 kAllParts[2] = { 0, 1 };

static void build_scene(void)
{
    RmModel m;
    rm_init(&m);
    u8 *tx = malloc(16);
    const u8 t[16] = { 255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 0, 255 };   // top row: red green; bottom: blue yellow
    memcpy(tx, t, 16);
    rm_add_texture(&m, 1, 2, 2, tx);
    u32 p = rm_part_begin(&m);
    quad(&m, -1, -1, 0, 1, 0.0F, false);
    RmDraw *d = draw_prim(&m, 0, RM_ZTEST | RM_ZWRITE | RM_FILTER_POINT, 0, 0, 0, 255);
    d->tex[0] = 0;
    const u8 c[4] = { 1, 7, 6, 7 };   // TEXEL0
    memcpy(d->cc[0].c, c, 4), memcpy(d->cc[0].a, c, 4);
    for (int k = 0; k < 2; k++) d->wrap[0][k] = RM_WRAP_CLAMP;
    rm_part_end(&m, p);
    p = rm_part_begin(&m);
    quad(&m, 0, -1, 1, 1, 0.0F, false);
    RmDraw *s = rm_push_draw(&m);
    s->first = 6, s->count = 6;
    s->flags = RM_ZTEST | RM_ZWRITE | RM_STAGED;
    for (int k = 0; k < RM_MAPS; k++) s->tex[k] = -1;
    s->nstages = 2;
    s->chan = RM_CHAN_WHITE;
    RmStage *s0 = &s->stage[0], *s1 = &s->stage[1];
    // stage 0: the constant (0.4, 0.6, 0.8, 0.5): d + mix(a, b, c) with a = 0, b = K, c = 1
    s0->cin[0] = RM_IN_ZERO, s0->cin[1] = RM_IN_KC, s0->cin[2] = RM_IN_ONE, s0->cin[3] = RM_IN_ZERO;
    s0->ain[0] = RM_IN_ZERO, s0->ain[1] = RM_IN_KA, s0->ain[2] = RM_IN_ONE, s0->ain[3] = RM_IN_ZERO;
    s0->map = -1;
    s0->k[0] = 102, s0->k[1] = 153, s0->k[2] = 204, s0->k[3] = 128;
    // stage 1: the previous stage's colour halved (scale 1/2) and its alpha as it is
    s1->cin[0] = RM_IN_ZERO, s1->cin[1] = RM_IN_STAGEC + 0, s1->cin[2] = RM_IN_ONE, s1->cin[3] = RM_IN_ZERO;
    s1->ain[0] = RM_IN_ZERO, s1->ain[1] = RM_IN_STAGEA + 0, s1->ain[2] = RM_IN_ONE, s1->ain[3] = RM_IN_ZERO;
    s1->cscale = RM_SCALE_HALF;
    s1->map = -1;
    rm_part_end(&m, p);
    s_g = upload(&m);
    rm_free(&m);
}

static void draw_scene(void)
{
    MeshView v = view();
    mesh_draw(s_g, kAllParts, 2, &kIdent, 1, &v);
}

static u8 s_ref[W * H * 4];

static void check_scene_pixels(const char *what)
{
    // left half x 0..31: the texture (top row red green, bottom blue yellow) point sampled: quadrants of the half
    bool ok = region(2, 2, 14, 30, 255, 0, 0, 255, 1) && region(18, 2, 30, 30, 0, 255, 0, 255, 1) &&
              region(2, 34, 14, 62, 0, 0, 255, 255, 1) && region(18, 34, 30, 62, 255, 255, 0, 255, 1);
    // right half: (0.2, 0.3, 0.4) from the halved constant (alpha 0.5 is the framebuffer's: the draw is opaque, blending off)
    ok = ok && region(34, 2, 62, 62, 51, 77, 102, 128, 1);
    if (!ok) printf("  (%s)\n", what);
    CHECK(ok);
}

// ---- tests ----

static void draw_blend(void)
{
    static const u32 all3[3] = { 0, 1, 2 };
    MeshView v = view();
    mesh_draw(s_g, all3, 3, &kIdent, 1, &v);
}

static void test_blend(void)
{
    RmModel m;
    rm_init(&m);
    u32 p = rm_part_begin(&m);
    quad(&m, -1, -1, 1, 1, 0.0F, false);
    draw_prim(&m, 0, RM_ZTEST | RM_ZWRITE, 255, 0, 0, 255);
    rm_part_end(&m, p);
    p = rm_part_begin(&m);   // a half-alpha green quad over the right half (the default factors: SRC_ALPHA, ONE_MINUS_SRC_ALPHA)
    quad(&m, 0, -1, 1, 1, -0.5F, false);
    draw_prim(&m, 6, RM_ZTEST | RM_BLEND, 0, 255, 0, 128);
    rm_part_end(&m, p);
    p = rm_part_begin(&m);   // ONE, ONE (additive blue): the lower left quarter
    quad(&m, -1, -1, 0, 0, -0.5F, false);
    RmDraw *a = draw_prim(&m, 12, RM_ZTEST | RM_BLEND, 0, 0, 255, 255);
    a->blend_src = RM_BF_ONE, a->blend_dst = RM_BF_ONE;
    rm_part_end(&m, p);
    s_g = upload(&m);
    rm_free(&m);
    wait_pipelines();
    for (int attempt = 0; attempt < 3; attempt++) {   // (a blend state the shared program had no pipeline for yet: its first frame may skip)
        frame(draw_blend);
        if (near_px(48, 10, 127, 128, 0, 255, 1) && near_px(10, 50, 255, 0, 255, 255, 0)) break;
        wait_pipelines();
    }
    CHECK(region(34, 2, 62, 62, 127, 128, 0, 255, 1));   // green at 128/255 over red
    CHECK(region(2, 2, 30, 30, 255, 0, 0, 255, 0));      // red alone
    CHECK(region(2, 34, 30, 62, 255, 0, 255, 255, 0));   // red + blue
    mesh_destroy(s_g);
    s_g = NULL;
}

static MeshGpu *s_a;
static MeshView s_v;

static void draw_depth_near_far(void)
{
    static const u32 p0[1] = { 0 }, p1[1] = { 1 };
    s_v = view();
    mesh_draw(s_a, p0, 1, &kIdent, 1, &s_v);   // near: green at z = -0.5 (depth 0.25)
    mesh_draw(s_a, p1, 1, &kIdent, 1, &s_v);   // far: red at z = +0.5: LEQUAL rejects it
    mesh_set_depth_behind(true);               // GEQUAL: now it passes (and a nearer one does not)
    static const u32 p2[1] = { 2 }, p3[1] = { 3 };
    mesh_draw(s_a, p2, 1, &kIdent, 1, &s_v);   // blue at z = +0.5 on the left half: passes where something nearer was drawn
    mesh_draw(s_a, p3, 1, &kIdent, 1, &s_v);   // white at z = -0.9: nearer than the green: fails
    mesh_set_depth_behind(false);
}

static void test_depth(void)
{
    RmModel m;
    rm_init(&m);
    const struct { f32 x0, x1, z; u8 r, g, b; } q[4] = { { -1, 0, -0.5F, 0, 255, 0 }, { -1, 1, 0.5F, 255, 0, 0 }, { -1, 0, 0.5F, 0, 0, 255 }, { -1, 1, -0.9F, 255, 255, 255 } };
    for (int i = 0; i < 4; i++) {
        u32 p = rm_part_begin(&m);
        quad(&m, q[i].x0, -1, q[i].x1, 1, q[i].z, false);
        draw_prim(&m, (u32)i * 6, RM_ZTEST | RM_ZWRITE, q[i].r, q[i].g, q[i].b, 255);
        rm_part_end(&m, p);
    }
    s_a = upload(&m);
    rm_free(&m);
    wait_pipelines();
    for (int attempt = 0; attempt < 3; attempt++) {   // (GEQUAL is a state nobody asked ahead: its first frame skips the draws, as a late key's do)
        frame(draw_depth_near_far);
        if (near_px(10, 10, 0, 0, 255, 255, 0)) break;
        wait_pipelines();
    }
    CHECK(region(2, 2, 30, 62, 0, 0, 255, 255, 0));    // left: green was drawn; the far red failed LEQUAL; the blue passed GEQUAL over it; the white failed GEQUAL
    CHECK(region(34, 2, 62, 62, 255, 0, 0, 255, 0));   // right: nothing near: the far red drew (it passed LEQUAL against the cleared depth)
    mesh_destroy(s_a);
    s_a = NULL;
}

static void draw_cull(void)
{
    s_v = view();
    static const u32 all[2] = { 0, 1 };
    mesh_draw(s_a, all, 2, &kIdent, 1, &s_v);
    s_v.mirror = true;   // a mirroring palette turns every front face over
    static const u32 p2[1] = { 2 };
    mesh_draw(s_a, p2, 1, &kIdent, 1, &s_v);
}

static void test_cull(void)
{
    RmModel m;
    rm_init(&m);
    u32 p = rm_part_begin(&m);   // 0: clockwise quad, back faces culled (left top): not drawn
    quad(&m, -1, 0, 0, 1, 0.0F, true);
    draw_prim(&m, 0, RM_ZTEST | RM_CULL_BACK, 255, 0, 0, 255);
    rm_part_end(&m, p);
    p = rm_part_begin(&m);       // 1: counter-clockwise quad, back faces culled (right top): drawn
    quad(&m, 0, 0, 1, 1, 0.0F, false);
    draw_prim(&m, 6, RM_ZTEST | RM_CULL_BACK, 0, 255, 0, 255);
    rm_part_end(&m, p);
    p = rm_part_begin(&m);       // 2: counter-clockwise quad, back faces culled, drawn with mirror: culled (right bottom)
    quad(&m, 0, -1, 1, 0, 0.0F, false);
    draw_prim(&m, 12, RM_ZTEST | RM_CULL_BACK, 255, 255, 0, 255);
    rm_part_end(&m, p);
    s_a = upload(&m);
    rm_free(&m);
    wait_pipelines();
    frame(draw_cull);
    CHECK(region(2, 2, 30, 30, 0, 0, 0, 255, 0));       // culled
    CHECK(region(34, 2, 62, 30, 0, 255, 0, 255, 0));    // drawn
    CHECK(region(34, 34, 62, 62, 0, 0, 0, 255, 0));     // culled by the mirror
    mesh_destroy(s_a);
    s_a = NULL;
}

static void draw_decal(void)
{
    s_v = view();
    static const u32 p0[1] = { 0 }, p1[1] = { 1 }, p2[1] = { 2 };
    mesh_draw(s_a, p0, 1, &kIdent, 1, &s_v);   // the surface: green
    mesh_draw(s_a, p1, 1, &kIdent, 1, &s_v);   // a quad one depth unit behind it, no offset: fails (left half)
    mesh_draw(s_a, p2, 1, &kIdent, 1, &s_v);   // the same behind it with RM_DECAL (right half): the polygon offset brings it in front
}

static void test_decal(void)
{
    RmModel m;
    rm_init(&m);
    u32 p = rm_part_begin(&m);
    quad(&m, -1, -1, 1, 1, 0.5F, false);
    draw_prim(&m, 0, RM_ZTEST | RM_ZWRITE, 0, 255, 0, 255);
    rm_part_end(&m, p);
    const f32 dz = 1.2e-7F;   // one unit of a 24-bit depth in clip z: more than nothing, less than the decal's two
    p = rm_part_begin(&m);
    quad(&m, -1, -1, 0, 1, 0.5F + dz, false);
    draw_prim(&m, 6, RM_ZTEST | RM_ZWRITE, 255, 0, 0, 255);
    rm_part_end(&m, p);
    p = rm_part_begin(&m);
    quad(&m, 0, -1, 1, 1, 0.5F + dz, false);
    draw_prim(&m, 12, RM_ZTEST | RM_ZWRITE | RM_DECAL, 255, 0, 0, 255);
    rm_part_end(&m, p);
    s_a = upload(&m);
    rm_free(&m);
    wait_pipelines();
    frame(draw_decal);
    CHECK(region(2, 2, 30, 62, 0, 255, 0, 255, 0));
    CHECK(region(34, 2, 62, 62, 255, 0, 0, 255, 0));
    mesh_destroy(s_a);
    s_a = NULL;
}

static void draw_skin(void)
{
    s_v = view();
    Mat43 pal[2];
    pal[0] = kIdent;
    pal[1] = kIdent;
    pal[1].m[3][0] = 1.0F;   // bone 1 moves everything +1 in x (a half of the screen's width)
    static const u32 all[1] = { 0 };
    mesh_draw(s_a, all, 1, pal, 2, &s_v);
}

static void test_skin(void)
{
    RmModel m;
    rm_init(&m);
    u32 p = rm_part_begin(&m);
    quad(&m, -1, -1, -0.5F, 1, 0.0F, false);   // bone 0: stays at x -1 .. -0.5
    for (u32 i = 0; i < 6; i++) m.v[i].bone = 0;
    quad(&m, -1, -1, -0.5F, 1, 0.0F, false);   // bone 1: x -1 .. -0.5 + 1 = 0 .. 0.5
    for (u32 i = 6; i < 12; i++) m.v[i].bone = 1;
    draw_prim(&m, 0, RM_ZTEST | RM_ZWRITE, 255, 128, 0, 255)->count = 12;
    rm_part_end(&m, p);
    s_a = upload(&m);
    rm_free(&m);
    wait_pipelines();
    frame(draw_skin);
    CHECK(region(2, 2, 14, 62, 255, 128, 0, 255, 0));   // bone 0's copy
    CHECK(region(34, 2, 46, 62, 255, 128, 0, 255, 0));  // bone 1's, moved by the palette
    CHECK(region(18, 2, 30, 62, 0, 0, 0, 255, 0));      // nothing between
    mesh_destroy(s_a);
    s_a = NULL;
}

// ---- the capture target and its readback, and a target sampled in a second pass ----
static MeshTarget *s_t;

static void draw_capture(void)
{
    s_v = view();
    mesh_target_begin(s_t, 0, 0, 0);
    mesh_set_capture(MESH_CAPTURE_POSITION);
    static const u32 all[1] = { 0 };
    mesh_draw(s_a, all, 1, &kIdent, 1, &s_v);
    mesh_set_capture(MESH_CAPTURE_OFF);
    mesh_target_end(s_t);
}

static void test_capture(void)
{
    RmModel m;
    rm_init(&m);
    u32 p = rm_part_begin(&m);
    quad(&m, -1, -1, 1, 1, 0.25F, false);
    draw_prim(&m, 0, RM_ZTEST | RM_ZWRITE, 255, 255, 255, 255);
    rm_part_end(&m, p);
    s_a = upload(&m);
    rm_free(&m);
    s_t = mesh_target_create_float(16, 16);
    CHECK(s_t != NULL);
    wait_pipelines();
    f32 px[16 * 16 * 4];
    bool got = false;
    for (int attempt = 0; attempt < 3 && !got; attempt++) {   // (the first attempt may meet a pipeline still building for the float format)
        frame(draw_capture);
        CHECK(mesh_target_read(s_t, px));
        got = px[3] == 1.0F;
        wait_pipelines();
    }
    // rows bottom-up (GL's): row r is y = -1 + (r + 0.5) / 8; column c is x = -1 + (c + 0.5) / 8; the eye position is the world one
    bool ok = got;
    for (int r = 0; ok && r < 16; r += 5)
        for (int c = 0; ok && c < 16; c += 5) {
            const f32 *q = px + ((size_t)r * 16 + (size_t)c) * 4;
            f32 ex = -1.0F + ((f32)c + 0.5F) / 8.0F, ey = -1.0F + ((f32)r + 0.5F) / 8.0F;
            if (fabsf(q[0] - ex) > 1e-3F || fabsf(q[1] - ey) > 1e-3F || fabsf(q[2] - 0.25F) > 1e-5F || q[3] != 1.0F) {
                printf("  capture (%d,%d) = %.4f %.4f %.4f %.1f, wanted %.4f %.4f 0.25 1\n", c, r, q[0], q[1], q[2], q[3], ex, ey);
                ok = false;
            }
        }
    CHECK(ok);
    mesh_target_destroy(s_t);
    s_t = NULL;
    mesh_destroy(s_a);
    s_a = NULL;
}

static void draw_sampled(void)
{
    s_v = view();
    // pass 1: into the target (cleared blue): a red quad over the lower half in GL's terms (clip y -1 .. 0)
    mesh_target_begin(s_t, 0, 0, 1);
    static const u32 p0[1] = { 0 }, p1[1] = { 1 };
    mesh_draw(s_a, p0, 1, &kIdent, 1, &s_v);
    mesh_target_end(s_t);
    // pass 2: the screen's, a quad textured by the target
    mesh_draw(s_a, p1, 1, &kIdent, 1, &s_v);
}

static void test_sampled_target(void)
{
    RmModel m;
    rm_init(&m);
    u8 *tx = calloc(4, 1);
    rm_add_texture(&m, 7, 1, 1, tx);
    u32 p = rm_part_begin(&m);
    quad(&m, -1, -1, 1, 0, 0.0F, false);
    draw_prim(&m, 0, RM_ZTEST | RM_ZWRITE, 255, 0, 0, 255);
    rm_part_end(&m, p);
    p = rm_part_begin(&m);
    quad(&m, -1, -1, 1, 1, 0.0F, false);
    RmDraw *d = draw_prim(&m, 6, RM_ZTEST | RM_ZWRITE, 0, 0, 0, 255);
    d->tex[0] = 0;
    const u8 c[4] = { 1, 7, 6, 7 };
    memcpy(d->cc[0].c, c, 4), memcpy(d->cc[0].a, c, 4);
    for (int k = 0; k < 2; k++) d->wrap[0][k] = RM_WRAP_CLAMP;
    d->flags |= RM_FILTER_POINT;
    rm_part_end(&m, p);
    s_a = upload(&m);
    rm_free(&m);
    s_t = mesh_target_create(32, 32);
    mesh_set_texture_target(s_a, 0, s_t);
    wait_pipelines();
    for (int attempt = 0; attempt < 3; attempt++) {   // (the flipped pass's pipelines may need a moment)
        frame(draw_sampled);
        if (near_px(32, 10, 255, 0, 0, 255, 0)) break;
        wait_pipelines();
    }
    // the target's v = 0 is its BOTTOM (GL): the model's uv (0, 0) is its top-left corner, so the top of the screen shows the target's bottom
    // half, which holds the red quad; the bottom of the screen shows the blue clear
    CHECK(region(4, 4, 60, 28, 255, 0, 0, 255, 0));
    CHECK(region(4, 36, 60, 60, 0, 0, 255, 255, 0));
    mesh_destroy(s_a);
    s_a = NULL;
    mesh_target_destroy(s_t);
    s_t = NULL;
}

// ---- the shared program before the specialised one is ready, then both ----
static void test_scene(bool uber)
{
    mesh_shutdown();
    if (uber) SDL_setenv_unsafe("SM_MESH_UBER", "1", 1);
    else SDL_unsetenv_unsafe("SM_MESH_UBER");
    CHECK(mesh_init());
    build_scene();
    if (!uber) {
        // before the build: the shared program draws it (the specialised one is a few ms to a few hundred behind)
        frame(draw_scene);
        check_scene_pixels("shared program, before the specialised one is built");
    }
    wait_pipelines();
    frame(draw_scene);
    check_scene_pixels(uber ? "shared program" : "specialised program");
    u32 n, failed;
    f64 ms;
    mesh_programs_stats(&n, &failed, &ms);
    CHECK(failed == 0);
    CHECK(uber ? n == 0 : n == 2);
    if (uber) memcpy(s_ref, g_img, sizeof s_ref);
    else CHECK(!memcmp(s_ref, g_img, sizeof s_ref));   // the same pixels through both
    mesh_destroy(s_g);
    s_g = NULL;
}

int main(int argc, char **argv)
{
    static char cache[512];
    setvbuf(stdout, NULL, _IONBF, 0);   // (a crash on another platform's driver still shows how far it got)
    snprintf(cache, sizeof cache, "%s/q%d", argc > 1 ? argv[1] : "/tmp/smashengine/gpu4/gpumesh_cache", (int)getpid());
    sm_cache_set_root(cache);
    sm_cache_set_enabled(true);
    SDL_setenv_unsafe("SM_GFX", "gpu", 1);
    SDL_setenv_unsafe("SDL_AUDIO_DRIVER", "dummy", 1);
    gfx_backend_select_from_env();
    if (gfx_backend_is_gl()) {
        printf("gfx_gpu_mesh: the gpu backend is not built in; skipped\n");
        return 77;
    }
    gfx_headless_hints();
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        printf("gfx_gpu_mesh: no video subsystem (%s); skipped\n", SDL_GetError());
        return 77;
    }
    g_dev = gfx_device_create(NULL, false);
    if (!g_dev) {
        printf("gfx_gpu_mesh: no SDL_GPU device (%s); skipped\n", SDL_GetError());
        SDL_Quit();
        return 77;
    }
    printf("gfx_gpu_mesh: %s\n", gfx_device_driver(g_dev));
    CHECK(gfx_set_offscreen(g_dev, W, H));
    SDL_setenv_unsafe("SM_MESH_UBER", "1", 1);
    CHECK(mesh_init());   // (the shared program only, first)
    mesh_shutdown();
    SDL_unsetenv_unsafe("SM_MESH_UBER");

    // 1. the same scene through the shared program and through the specialised one: exact pixels, and the same ones
    test_scene(true);
    SmCacheStats s0 = sm_cache_stats();
    test_scene(false);
    // 2. the specialised programs' SPIR-V was cached: a second run of the same scene reads it back instead of compiling
    SmCacheStats s1 = sm_cache_stats();
    test_scene(false);
    SmCacheStats s2 = sm_cache_stats();
    printf("gfx_gpu_mesh: shader cache: run 2 wrote %llu, run 3 hit %llu more and wrote %llu\n", (unsigned long long)(s1.writes - s0.writes),
           (unsigned long long)(s2.hits - s1.hits), (unsigned long long)(s2.writes - s1.writes));
    CHECK(s1.writes > s0.writes);
    CHECK(s2.hits > s1.hits);
    CHECK(s2.writes == s1.writes);
    // 3. state: blend factors, depth, cull, decal, skinning, the capture, a sampled target (the specialised programs, after a pump)
    mesh_shutdown();
    CHECK(mesh_init());
    test_blend();
    test_depth();
    test_cull();
    test_decal();
    test_skin();
    test_capture();
    test_sampled_target();
    mesh_shutdown();
    gfx_device_destroy(g_dev);
    SDL_Quit();
    printf("gfx_gpu_mesh: %s (%d failures)\n", g_fail ? "FAILED" : "ok", g_fail);
    return g_fail ? 1 : 0;
}
#endif
