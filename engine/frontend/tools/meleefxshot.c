// meleefxshot — a Melee scenario (tests/melee/*.txt) run exactly as meleesim runs it, drawn at chosen
// ticks with Melee's match camera, its models and its visual effects (engine/fx, melee_vfx.h), for a
// side-by-side look at the emulator's own frames (probes/dolphin/run_probe.py --frames). Opens a hidden
// window for the GL context.
//
//   meleefxshot --frames SPEC --frames-out DIR [--size WxH] [--no-fx] [--log] [--no-png] -- MELEESIM ARGS
//
// SPEC is a comma list of ticks and ranges (200-235,250). DIR/tick_<T>.png is the frame drawn for the
// state after tick T (the probe's numbering: the trace's "tick"), as the Dolphin capture names it.
// MELEESIM ARGS are meleesim's (--iso ISO --inputs SCRIPT --trace EXPECTED ...; its trace goes to
// --out or /dev/null). The effects' display clock steps once per tick, as the app's does.
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "camera.h"
#include "gfx.h"
#include "matchcam.h"
#include "melee_stage.h"
#include "melee_vfx.h"
#include "meleesim_embed.h"
#include "mesh.h"
#include "models.h"
#include "rm_png.h"
#include "vfx_gl.h"

#define MAX_FRAMES 4096

static struct {
    long want[MAX_FRAMES];
    int nwant;
    const char *out;
    u32 w, h;
    bool no_fx, log, no_png;
    u64 fx_ns, fx_worst_ns, fx_frames;   // the effects' CPU time a frame (step + draw list + GL calls)
    u32 max_quads, max_live;
    u64 step_ns;
    u32 over1, over4;   // frames over 1 ms and 4 ms
    SDL_Window *win;
    GfxDevice *gfx;
    Models *models;
    Vfx vfx;
    MatchCam cam;
    s32 stage_index;
    u32 shots;
} S;

// the fighters' colour animations (as the app: effects.c app_effects_overlay)
static bool fx_overlay(void *user, const World *w, s32 entity, struct MeshOverlay *out)
{
    (void)user;
    VfxOverlay o;
    if (!vfx_overlay(&S.vfx, w, entity, &o)) return false;
    memcpy(out->col, o.col, sizeof out->col);
    memcpy(out->add, o.add, sizeof out->add);
    memcpy(out->mul, o.mul, sizeof out->mul);
    out->dir = o.dir;
    return true;
}

static void die(const char *m)
{
    fprintf(stderr, "meleefxshot: %s\n", m);
    exit(1);
}

static void parse_frames(const char *spec)
{
    for (const char *p = spec; *p && S.nwant < MAX_FRAMES;) {
        char *e;
        long a = strtol(p, &e, 10), b = a;
        if (*e == '-') b = strtol(e + 1, &e, 10);
        for (long t = a; t <= b && S.nwant < MAX_FRAMES; t++) S.want[S.nwant++] = t;
        p = *e == ',' ? e + 1 : e;
        if (e == p && *p) break;
    }
}

static bool wanted(long t)
{
    for (int i = 0; i < S.nwant; i++)
        if (S.want[i] == t) return true;
    return false;
}

static void hk_event(void *u, const SimEvent *ev)
{
    (void)u;
    vfx_event(&S.vfx, ev);
}

static void setup(Sim *s, const char *stage, const s32 *kinds, void *user)
{
    (void)user;
    if (!SDL_Init(SDL_INIT_VIDEO)) die(SDL_GetError());
    gfx_pre_window_setup();
    S.win = SDL_CreateWindow("meleefxshot", (int)S.w, (int)S.h, gfx_window_flags() | SDL_WINDOW_HIDDEN);
    if (!S.win) die(SDL_GetError());
    S.gfx = gfx_device_create(S.win, false);
    if (!S.gfx) die("no GL device");
    S.models = models_create(false);
    models_set_overlay_source(S.models, fx_overlay, NULL);
    if (!vfx_gl_init()) die("the effects pass failed to initialise");
    vfx_init(&S.vfx);
    vfx_bind_world(&S.vfx, &s->world);
    S.stage_index = melee_stage_index(stage);
    if (!S.no_fx) {
        MeleeVfxSetup st;
        memset(&st, 0, sizeof st);
        for (int i = 0; i < 8; i++) st.fighter_kinds[i] = -1;
        for (int p = 0; p < 4; p++)
            if (kinds[p] >= 0) st.fighter_kinds[st.nfighters++] = kinds[p];
        st.stage = stage;
        VfxGpu gpu = vfx_gl_gpu();
        MeleeVfx *m = melee_vfx_create(&st, &gpu);
        if (!m) die("no Melee effect banks");
        VfxGame g = melee_vfx_game(m);
        vfx_set_game(&S.vfx, SM_GAME_MELEE, &g);
    }
    s->events = (SimEventSink){ hk_event, NULL };
    matchcam_reset(&S.cam);
    vfx_step_begin(&S.vfx, 0);
}

static void shoot(const World *w, long t, bool png)
{
    u32 fw, fh;
    if (gfx_frame_begin(S.gfx, &fw, &fh) != GFX_FRAME_OK) {
        fprintf(stderr, "meleefxshot: tick %ld: no frame\n", t);
        return;
    }
    gfx_clear(0.0F, 0.0F, 0.0F);
    CameraPersp cp = { 0 };
    matchcam_view(&S.cam, 1.0F, &cp.eye, &cp.at, &cp.fovy_deg);
    f32 aspect = fh ? (f32)fw / (f32)fh : 4.0F / 3.0F;
    {   // MFX_CLOSE="entity,distance,dy": a close-up on that entity (the effects' review shots)
        const char *cl = getenv("MFX_CLOSE");
        int ei = 0;
        float dist = 60.0F, dy = 10.0F;
        if (cl && sscanf(cl, "%d,%f,%f", &ei, &dist, &dy) >= 1 && ei >= 0 && ei < w->nentities) {
            const Entity *fe = &w->entities[ei];
            float zs = cp.eye.z < cp.at.z ? -1.0F : 1.0F;
            cp.at = (Vec3){ fe->posture.pos.x, fe->posture.pos.y + dy, cp.at.z };
            cp.eye = (Vec3){ cp.at.x, cp.at.y, cp.at.z + zs * dist };
            S.cam.active = true;
        }
    }
    models_set_match_camera(S.models, S.cam.active ? &cp : NULL, aspect);
    Vec2 cc = { 0, 0 }, ch = { 100, 75 };
    models_draw_world(S.models, w, NULL, 1.0F, S.stage_index, NULL, cc, ch, 1.0F, fw, fh);
    f32 view[16], proj[16], vp[16];
    camera_persp_matrices(&cp, aspect, 1.0F, view, proj, vp);
    VfxView v;
    vfx_view_from_gl(&v, view, proj, fw, fh);
    u64 t0 = SDL_GetTicksNS();
    const VfxDrawList *dl = vfx_draw(&S.vfx, w, &v);
    vfx_gl_draw(dl, &v, NULL);
    u64 dt = SDL_GetTicksNS() - t0 + S.step_ns;
    S.fx_ns += dt, S.fx_frames++;
    if (dt > S.fx_worst_ns) S.fx_worst_ns = dt;
    S.over1 += dt > 1000000, S.over4 += dt > 4000000;
    if (dl->quads > S.max_quads) S.max_quads = dl->quads;
    VfxStats lst = vfx_stats(&S.vfx);
    if (lst.live > S.max_live) S.max_live = lst.live;
    if (S.no_png || !png) {
        gfx_frame_submit(S.gfx);
        return;
    }
    u8 *px = malloc((size_t)fw * fh * 4);
    if (gfx_read_pixels(S.gfx, fw, fh, px)) {
        for (size_t i = 0; i < (size_t)fw * fh; i++) px[i * 4 + 3] = 255;
        char path[1024];
        snprintf(path, sizeof path, "%s/tick_%ld.png", S.out, t);
        rm_write_png(path, px, fw, fh);
        S.shots++;
    }
    free(px);
    gfx_frame_submit(S.gfx);
    if (S.log) {
        VfxStats st = vfx_stats(&S.vfx);
        fprintf(stderr, "tick %ld: %llu events, %u live, %u quads, %u models\n", t, (unsigned long long)st.spawned, st.live,
                dl->quads, dl->models);
    }
}

static void after_tick(const Sim *s, long t, void *user)
{
    (void)user;
    vfx_step_end(&S.vfx, (u64)t);
    matchcam_tick(&S.cam, &s->world);
    u64 t0 = SDL_GetTicksNS();
    vfx_frame(&S.vfx, (u64)t + 1, (u64)t, &s->world);
    S.step_ns = SDL_GetTicksNS() - t0;
    // MFX_WARM=1: every tick is drawn (the PNG only where asked), as the app does, for what the render keeps between
    // ticks (the hair and cape chains, melee_hair.h)
    if (wanted(t)) shoot(&s->world, t, true);
    else if (getenv("MFX_WARM")) shoot(&s->world, t, false);
    vfx_step_begin(&S.vfx, (u64)t + 1);
}

int main(int argc, char **argv)
{
    S.w = 640, S.h = 480;
    int i = 1;
    for (; i < argc; i++) {
        if (!strcmp(argv[i], "--")) {
            i++;
            break;
        }
        if (!strcmp(argv[i], "--frames") && i + 1 < argc) parse_frames(argv[++i]);
        else if (!strcmp(argv[i], "--frames-out") && i + 1 < argc) S.out = argv[++i];
        else if (!strcmp(argv[i], "--size") && i + 1 < argc) sscanf(argv[++i], "%ux%u", &S.w, &S.h);
        else if (!strcmp(argv[i], "--no-fx")) S.no_fx = true;
        else if (!strcmp(argv[i], "--log")) S.log = true;
        else if (!strcmp(argv[i], "--no-png")) S.no_png = true;   // draw and time the frames, write nothing
        else die("usage: meleefxshot --frames SPEC --frames-out DIR [--size WxH] [--no-fx] [--log] -- MELEESIM ARGS");
    }
    if (!S.out || !S.nwant) die("--frames and --frames-out are required");
    // meleesim's arguments, with its trace output sent nowhere unless asked
    char **sargv = calloc((size_t)(argc - i + 4), sizeof *sargv);
    int sargc = 0;
    sargv[sargc++] = "meleesim";
    bool has_out = false;
    for (int k = i; k < argc; k++) {
        if (!strcmp(argv[k], "--out")) has_out = true;
        sargv[sargc++] = argv[k];
    }
    if (!has_out) sargv[sargc++] = "--out", sargv[sargc++] = "/dev/null";
    MeleesimEmbed em = { setup, after_tick, NULL };
    int rc = meleesim_main(sargc, sargv, &em);
    VfxStats st = vfx_stats(&S.vfx);
    fprintf(stderr, "meleefxshot: %u frames to %s; %llu effect events, %llu cancelled\n", S.shots, S.out,
            (unsigned long long)st.spawned, (unsigned long long)st.cancelled);
    if (S.fx_frames)
        fprintf(stderr, "meleefxshot: effects CPU a frame over %llu frames: mean %.3f ms, worst %.3f ms (%u over 1 ms, %u over 4 ms); "
                "most %u quads, %u live\n", (unsigned long long)S.fx_frames, (double)S.fx_ns * 1e-6 / (double)S.fx_frames,
                (double)S.fx_worst_ns * 1e-6, S.over1, S.over4, S.max_quads, S.max_live);
    vfx_free(&S.vfx);
    vfx_gl_shutdown();
    models_destroy(S.models);
    gfx_device_destroy(S.gfx);
    SDL_DestroyWindow(S.win);
    SDL_Quit();
    free(sargv);
    return rc;
}
