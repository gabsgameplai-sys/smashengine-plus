// meleegfx — render a Melee probe scenario through the frontend's model pass with the game's match
// camera and its aspect (640x528, as Dolphin dumps the XFB), at chosen ticks, for side-by-side comparison with Dolphin's frames of the same scenario
// (probes/dolphin/run_probe.py --dump-frames; tools/melee_gfx_compare.py pairs and scores them).
//
//   meleegfx --shots T1,T2,... --out DIR [--prefix NAME] [--size WxH] [--visible] [--bench-from T] -- MELEESIM-ARGS...
//
// The sim is meleesim's own harness (meleesim.c built in, with its --iso/--inputs/--trace arguments):
// the fighters spawn where the trace has them, control unlocks at the traced match clock and the
// stage's GO-started logic waits for the traced GO, so tick t here is the probe's tick t. Every tick
// steps the match camera (matchcam.h) as the app does; at each shot tick the World is drawn at 4:3
// (the game's aspect) and written as DIR/NAME_<tick>.png. --bench-from T also draws every tick from T
// on and reports the draw's time to the GPU's finish (a one-pixel readback), mean and worst.
// Presentation only: nothing here feeds back into the sim.
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "camera.h"
#include "gfx.h"
#include "matchcam.h"
#include "mesh.h"
#include "models.h"
#include "rm_png.h"
#include "sm_sim.h"

// meleesim's harness, built in (MELEESIM_EMBED: meleesim_main, meleesim_embed.h) and each written tick calls
// meleegfx_tick.
struct Sim;
void meleegfx_tick(const struct Sim *s, long t);
#define MELEESIM_TICK_HOOK meleegfx_tick
#define MELEESIM_EMBED 1
#include "../../games/melee/meleesim.c"

#define MAX_SHOTS 256
static long s_shot[MAX_SHOTS];
static int s_nshot;
static const char *s_out, *s_prefix = "ours";
static GfxDevice *s_gfx;
static Models *s_models;
static MatchCam s_cam;
static f64 s_draw_ms, s_draw_max, s_bench_ms, s_bench_max;
static long s_ndraw, s_bench_from = -1, s_nbench;

static f64 now_ms(void) { return (f64)SDL_GetTicksNS() / 1e6; }

void meleegfx_tick(const Sim *s, long t)
{
    const World *w = &s->world;
    matchcam_tick(&s_cam, w);
    models_observe_melee_stage(s_models, w, melee_stage_index(s_stage));
    bool want = false;
    for (int i = 0; i < s_nshot; i++) want |= s_shot[i] == t;
    bool bench = s_bench_from >= 0 && t >= s_bench_from;
    if (!want && !bench) return;
    u32 fw, fh;
    if (gfx_frame_begin(s_gfx, &fw, &fh) != GFX_FRAME_OK) return;
    gfx_clear(0.0F, 0.0F, 0.0F);
    CameraPersp cp = { 0 };
    matchcam_view(&s_cam, 1.0F, &cp.eye, &cp.at, &cp.fovy_deg);
    models_set_match_camera(s_models, s_cam.active ? &cp : NULL, MCAM_ASPECT);   // the game's CObj aspect over 640x528
    const Stage *st = world_stage(w);
    Vec2 cc = { (st->camera.left + st->camera.right) * 0.5F, (st->camera.top + st->camera.bottom) * 0.5F };
    Vec2 ch = { (st->camera.right - st->camera.left) * 0.5F, (st->camera.top - st->camera.bottom) * 0.5F };
    f64 t0 = now_ms();
    models_draw_world(s_models, w, NULL, 1.0F, melee_stage_index(s_stage), NULL, cc, ch, 1.0F, fw, fh);
    f64 dt = now_ms() - t0;
    if (bench) {
        u8 one[4];
        gfx_read_pixels(s_gfx, 1, 1, one);   // waits for the GPU
        f64 bt = now_ms() - t0;
        s_bench_ms += bt;
        if (bt > s_bench_max) s_bench_max = bt;
        s_nbench++;
    }
    if (!want) {
        gfx_frame_submit(s_gfx);
        return;
    }
    s_draw_ms += dt;
    if (dt > s_draw_max) s_draw_max = dt;
    s_ndraw++;
    u8 *px = malloc((size_t)fw * fh * 4);
    if (gfx_read_pixels(s_gfx, fw, fh, px)) {
        for (size_t i = 0; i < (size_t)fw * fh; i++) px[i * 4 + 3] = 255;
        char path[1024];
        snprintf(path, sizeof path, "%s/%s_%05ld.png", s_out, s_prefix, t);
        rm_write_png(path, px, fw, fh);
        fprintf(stderr, "meleegfx: wrote %s (%ux%u, cam %s)\n", path, fw, fh, s_cam.active ? "game" : "debug");
    }
    free(px);
    gfx_frame_submit(s_gfx);
}

int main(int argc, char **argv)
{
    int w = 640, h = 528, split = argc;
    bool visible = false;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--")) {
            split = i;
            break;
        }
        if (!strcmp(argv[i], "--shots") && i + 1 < argc) {
            for (char *p = argv[++i]; *p && s_nshot < MAX_SHOTS;) {
                s_shot[s_nshot++] = strtol(p, &p, 10);
                if (*p == ',') p++;
            }
        } else if (!strcmp(argv[i], "--out") && i + 1 < argc) s_out = argv[++i];
        else if (!strcmp(argv[i], "--prefix") && i + 1 < argc) s_prefix = argv[++i];
        else if (!strcmp(argv[i], "--size") && i + 1 < argc) sscanf(argv[++i], "%dx%d", &w, &h);
        else if (!strcmp(argv[i], "--visible")) visible = true;
        else if (!strcmp(argv[i], "--bench-from") && i + 1 < argc) s_bench_from = atol(argv[++i]);
        else {
            fprintf(stderr, "usage: meleegfx --shots T1,T2,... --out DIR [--prefix NAME] [--size WxH] [--visible] -- MELEESIM-ARGS\n");
            return 2;
        }
    }
    if (!s_out || !s_nshot || split >= argc) {
        fprintf(stderr, "meleegfx: --shots, --out and the meleesim arguments after -- are required\n");
        return 2;
    }
    rm_mkdirs(s_out);
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    gfx_pre_window_setup();
    // The window's size in points; the drawable may be larger (a Retina display): the comparison
    // scales both pictures to one size.
    SDL_Window *win = SDL_CreateWindow("meleegfx", w, h, gfx_window_flags() | (visible ? 0 : SDL_WINDOW_HIDDEN));
    if (!win) {
        fprintf(stderr, "window: %s\n", SDL_GetError());
        return 1;
    }
    s_gfx = gfx_device_create(win, false);
    if (!s_gfx) return 1;
    s_models = models_create(false);
    if (!s_models) return 1;
    matchcam_reset(&s_cam);
    // meleesim's arguments: argv[0] then everything after "--"; its trace output goes nowhere.
    int n = argc - split;
    char **sub = calloc((size_t)n + 3, sizeof *sub);
    sub[0] = argv[0];
    for (int i = 1; i < n; i++) sub[i] = argv[split + i];
    sub[n] = "--out";
    sub[n + 1] = "/dev/null";
    int rc = meleesim_main(n + 2, sub, NULL);
    if (s_ndraw)
        fprintf(stderr, "meleegfx: %ld draws, mean %.2f ms, worst %.2f ms (CPU submit time)\n", s_ndraw, s_draw_ms / (f64)s_ndraw,
                s_draw_max);
    if (s_nbench)
        fprintf(stderr, "meleegfx: bench %ld frames, draw to GPU finish mean %.2f ms, worst %.2f ms\n", s_nbench,
                s_bench_ms / (f64)s_nbench, s_bench_max);
    free(sub);
    models_destroy(s_models);
    gfx_device_destroy(s_gfx);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return rc;
}
