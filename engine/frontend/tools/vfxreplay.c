// vfxreplay — draw recorded effect draw lists (vfx_dump.h; the app writes them with SM_VFX_DUMP=dir) over a patterned background on
// whichever graphics backend SM_GFX picks (gl or gpu), headless, into an RGBA8 + depth target, and write PNGs: the two backends'
// effects pass compared on the same input (tools/pngdiff.py). Model ops are not in the dumps.
//
//   [SM_GFX=gpu] vfxreplay --out DIR [--size WxH] [--bg stripes|flat|none] [--repeat N] FILE.vfxd...
//
// DIR/<file stem>.png per dump. --repeat N draws each dump N times in N frames (a frame-loop soak: the gpu backend must log no pipeline
// misses or ring overflows after init). Default size: the dump's framebuffer size.
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gfx.h"
#include "rm_png.h"
#include "vfx_dump.h"
#include "vfx_gl.h"
#ifdef SM_GPU
#include "vfx_gpu.h"
#endif

static void die(const char *m)
{
    fprintf(stderr, "vfxreplay: %s\n", m);
    exit(1);
}

// A background with structure (so a refraction shows): a grid of cells with a colour gradient each and a bright diagonal, in clip space.
static void make_bg(VfxDrawList *dl)
{
    VfxState st = vfx_state_default();
    st.flags = 0;   // no depth test, no write
    const int nx = 16, ny = 9;
    for (int j = 0; j < ny; j++)
        for (int i = 0; i < nx; i++) {
            f32 x0 = -1.0F + 2.0F * (f32)i / nx, x1 = -1.0F + 2.0F * (f32)(i + 1) / nx;
            f32 y0 = 1.0F - 2.0F * (f32)j / ny, y1 = 1.0F - 2.0F * (f32)(j + 1) / ny;
            f32 p[4][3] = { { x0, y0, 0.9F }, { x1, y0, 0.9F }, { x1, y1, 0.9F }, { x0, y1, 0.9F } };
            f32 uv[4][2] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 } };
            bool odd = (i + j) & 1;
            u8 base = odd ? 70 : 150;
            u8 pr[4][4], en[4][4];
            for (int k = 0; k < 4; k++) {
                pr[k][0] = (u8)(base + (k == 1 || k == 2 ? 70 : 0));
                pr[k][1] = (u8)(base / 2 + (k >= 2 ? 90 : 0) + (i * 7) % 40);
                pr[k][2] = (u8)(odd ? 180 - (j * 11) % 60 : 60 + (j * 11) % 60);
                pr[k][3] = 255;
                memset(en[k], 0, 4);
            }
            vfx_dl_quad(dl, &st, p, uv, pr, en);
        }
}

// --synth: a scene of every op kind (no dump needed): blends over the background, a refraction with a warp texture, a mask, a mirrored wrap.
static void make_synth(VfxReplay *r, VfxGpu *gpu)
{
    memset(r, 0, sizeof *r);
    for (int i = 0; i < 16; i++) r->view.view_proj[i] = (i % 5 == 0) ? 1.0F : 0.0F;
    u8 col[16 * 16 * 4], mask[16 * 16 * 4], warp[16 * 16 * 4];
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++) {
            u8 *c = col + (y * 16 + x) * 4, *m = mask + (y * 16 + x) * 4, *w = warp + (y * 16 + x) * 4;
            c[0] = (u8)(x * 16), c[1] = (u8)(255 - y * 16), c[2] = 200, c[3] = 255;
            int dx = x - 8, dy = y - 8, d2 = dx * dx + dy * dy;
            m[0] = m[1] = m[2] = (u8)(d2 < 49 ? 255 - d2 * 4 : 0), m[3] = 255;
            w[0] = (u8)(128 + 120 * ((x & 3) - 1) / 2), w[1] = (u8)(128 + 120 * ((y & 3) - 1) / 2), w[2] = 128, w[3] = 255;
        }
    u32 tc = gpu->tex_create(gpu->user, col, 16, 16, false), tm = gpu->tex_create(gpu->user, mask, 16, 16, false),
        tw = gpu->tex_create(gpu->user, warp, 16, 16, false);
    VfxState st[8];
    u8 pr[4][4], en[4][4];
    const struct { f32 x0, y0, x1, y1; int kind; } q[] = {
        { -0.9F, 0.5F, -0.5F, 0.9F, 0 }, { -0.4F, 0.5F, 0.0F, 0.9F, 1 }, { 0.1F, 0.5F, 0.5F, 0.9F, 2 },  // alpha, add, subtract
        { -0.9F, -0.2F, -0.3F, 0.4F, 3 }, { -0.2F, -0.2F, 0.4F, 0.4F, 4 }, { 0.5F, -0.2F, 0.95F, 0.4F, 5 },   // mask, refraction, mirrored
        { -0.9F, -0.9F, 0.9F, -0.3F, 6 },   // a long refraction band
    };
    for (size_t i = 0; i < sizeof q / sizeof *q; i++) {
        VfxState s = vfx_state_default();
        s.flags = 0;
        u8 p[4] = { 255, 255, 255, 255 }, e[4] = { 0, 0, 0, 0 };
        f32 u1 = 1.0F;
        switch (q[i].kind) {
        case 0: s.blend = VFX_BLEND_ALPHA, p[0] = 255, p[1] = 80, p[2] = 0, p[3] = 150; break;
        case 1: s.blend = VFX_BLEND_ADD, p[0] = 120, p[1] = 60, p[2] = 200, p[3] = 200; break;
        case 2: s.blend = VFX_BLEND_SUB, p[0] = 90, p[1] = 60, p[2] = 30, p[3] = 255; break;
        case 3: s.flags = VFX_MASK, s.tex = tc, s.tex2 = tm; break;
        case 4: s.flags = VFX_FB, s.tex2 = tm, s.tex3 = tw, s.fb_k = 0.08F; break;
        case 5: s.flags = VFX_MIRROR_S | VFX_MIRROR_T, s.tex = tc, u1 = 2.0F; break;
        default: s.flags = VFX_FB, s.tex2 = tm, s.tex3 = tw, s.fb_k = 0.04F; break;
        }
        f32 pos[4][3] = { { q[i].x0, q[i].y1, 0 }, { q[i].x1, q[i].y1, 0 }, { q[i].x1, q[i].y0, 0 }, { q[i].x0, q[i].y0, 0 } };
        f32 uv[4][2] = { { 0, 0 }, { u1, 0 }, { u1, u1 }, { 0, u1 } };
        for (int k = 0; k < 4; k++) memcpy(pr[k], p, 4), memcpy(en[k], e, 4);
        if (s.flags & (VFX_FB | VFX_MASK)) vfx_dl_quad3(&r->dl, &s, pos, uv, uv, uv, pr, en);
        else vfx_dl_quad(&r->dl, &s, pos, uv, pr, en);
    }
    (void)st;
}

int main(int argc, char **argv)
{
    const char *outdir = NULL;
    u32 w = 0, h = 0, repeat = 1;
    const char *bg = "stripes";
    bool synth = false;
    const char *files[4096];
    int nf = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--out") && i + 1 < argc) outdir = argv[++i];
        else if (!strcmp(argv[i], "--size") && i + 1 < argc) sscanf(argv[++i], "%ux%u", &w, &h);
        else if (!strcmp(argv[i], "--bg") && i + 1 < argc) bg = argv[++i];
        else if (!strcmp(argv[i], "--synth")) synth = true, files[nf++] = "synth.vfxd";
        else if (!strcmp(argv[i], "--repeat") && i + 1 < argc) repeat = (u32)atoi(argv[++i]);
        else if (argv[i][0] != '-' && nf < 4096) files[nf++] = argv[i];
        else die("usage: vfxreplay --out DIR [--size WxH] [--bg stripes|flat|none] [--repeat N] FILE.vfxd...");
    }
    if (!outdir || !nf) die("--out and at least one dump file are required");
    gfx_backend_select_from_env();
    gfx_headless_hints();
    if (!SDL_Init(SDL_INIT_VIDEO)) die(SDL_GetError());
    if (!w) {
        VfxReplay first;
        if (synth) w = 1280, h = 720;
        else if (!vfx_replay_load(files[0], &first)) die("cannot read the first dump");
        else {
            w = first.view.fb_w ? first.view.fb_w : 1280, h = first.view.fb_h ? first.view.fb_h : 720;
            vfx_replay_free(&first);
        }
    }
    gfx_pre_window_setup();
    SDL_Window *win = SDL_CreateWindow("vfxreplay", (int)w, (int)h, gfx_window_flags() | SDL_WINDOW_HIDDEN);
    if (!win) die(SDL_GetError());
    GfxDevice *dev = gfx_device_create(win, false);
    if (!dev) die("no graphics device");
    if (!gfx_set_offscreen(dev, w, h)) die("no offscreen frame");
    const bool gl = gfx_backend_is_gl();
    VfxGpu gpu;
    memset(&gpu, 0, sizeof gpu);
    if (gl) {
        if (!vfx_gl_init()) die("vfx_gl_init failed");
        gpu = vfx_gl_gpu();
    } else {
#ifdef SM_GPU
        if (!vfx_gpu_init()) die("vfx_gpu_init failed");
        gpu = vfx_gpu_gpu();
#else
        die("the gpu backend is not built");
#endif
    }
    fprintf(stderr, "vfxreplay: backend %s, %ux%u\n", gfx_backend_name(), w, h);
    GfxTarget *tgt = gfx_target_create(dev, w, h, GFX_FMT_RGBA8, true);
    if (!tgt) die("no target");
    VfxDrawList bgl;
    memset(&bgl, 0, sizeof bgl);
    if (!strcmp(bg, "stripes")) make_bg(&bgl);
    VfxView ident;
    memset(&ident, 0, sizeof ident);
    for (int i = 0; i < 16; i++) ident.view_proj[i] = (i % 5 == 0) ? 1.0F : 0.0F;
    ident.fb_w = w, ident.fb_h = h;
    u8 *px = malloc((size_t)w * h * 4);
    for (int fi = 0; fi < nf; fi++) {
        VfxReplay r;
        if (synth) make_synth(&r, &gpu);
        else if (!vfx_replay_load(files[fi], &r)) {
            fprintf(stderr, "vfxreplay: cannot read %s\n", files[fi]);
            continue;
        }
        // the dump's textures through this backend; the ops name the recorder's handles
        for (u32 t = 0; t < r.ntex; t++) {
            u32 nh = r.tex[t].rgba && gpu.tex_create ? gpu.tex_create(gpu.user, r.tex[t].rgba, r.tex[t].w, r.tex[t].h, false) : 0;
            for (u32 o = 0; o < r.dl.nop; o++) {
                VfxState *s = &r.dl.op[o].st;
                if (s->tex == r.tex[t].handle) s->tex = nh | 0x80000000u;   // (marked: a new handle may equal another old one)
                if (s->tex2 == r.tex[t].handle) s->tex2 = nh | 0x80000000u;
                if (s->tex3 == r.tex[t].handle) s->tex3 = nh | 0x80000000u;
            }
        }
        for (u32 o = 0; o < r.dl.nop; o++) {
            VfxState *s = &r.dl.op[o].st;
            s->tex &= 0x7fffffffu, s->tex2 &= 0x7fffffffu, s->tex3 &= 0x7fffffffu;
        }
        for (u32 rep = 0; rep < repeat; rep++) {
            u32 fw, fh;
            if (gfx_frame_begin(dev, &fw, &fh) != GFX_FRAME_OK) die("no frame");
            gfx_clear(0.0F, 0.0F, 0.0F);
            GfxPassDesc pd = gfx_pass_clear(tgt, 0.25F, 0.25F, 0.3F, 1.0F);
            pd.keep_depth = true;
            if (!gfx_pass_begin(dev, &pd)) die("no pass");
            if (bgl.nop) {
                if (gl) vfx_gl_draw(&bgl, &ident, NULL);
#ifdef SM_GPU
                else vfx_gpu_draw(&bgl, &ident, NULL);
#endif
            }
            if (gl) vfx_gl_draw(&r.dl, &r.view, NULL);
#ifdef SM_GPU
            else vfx_gpu_draw(&r.dl, &r.view, NULL);
#endif
            gfx_pass_end(dev);
            if (rep + 1 == repeat) {
                if (!gfx_target_read(dev, tgt, px)) die("readback failed");
                for (size_t i = 0; i < (size_t)w * h; i++) px[i * 4 + 3] = 255;
                const char *base = strrchr(files[fi], '/');
                base = base ? base + 1 : files[fi];
                char name[1024];
                snprintf(name, sizeof name, "%s/%.*s.png", outdir, (int)strcspn(base, "."), base);
                if (!rm_write_png(name, px, w, h)) fprintf(stderr, "vfxreplay: cannot write %s\n", name);
            }
            gfx_frame_submit(dev);
        }
        fprintf(stderr, "vfxreplay: %s: %u verts, %u ops, %u textures\n", files[fi], r.dl.nv, r.dl.nop, r.ntex);
        vfx_replay_free(&r);   // (the backend's textures are left to its shutdown)
    }
    free(px);
    vfx_dl_free(&bgl);
    if (gl) vfx_gl_shutdown();
#ifdef SM_GPU
    else {
        VfxGpuStats st = vfx_gpu_stats();
        fprintf(stderr, "vfxreplay: gpu skips: pipeline %u, texture %u, fb %u, model %u, stream %u; fb copies %u\n", st.skip_pipeline,
                st.skip_texture, st.skip_fb, st.skip_model, st.skip_stream, st.fb_copies);
        vfx_gpu_shutdown();
    }
#endif
    gfx_target_destroy(dev, tgt);
    gfx_device_destroy(dev);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}
