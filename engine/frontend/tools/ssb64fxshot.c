// ssb64fxshot — an SSB64 scenario (tests/ssb64/*.txt) run exactly as ssb64sim runs it, drawn at chosen ticks
// with the game's own camera (the trace's "camera" record, probes/n64 ssb64_probe.c dump_camera), its stage
// and fighter models and its visual effects (engine/fx; ssb64_vfx.h, or the house effects), for a side-by-side
// look at the emulator's own frames (probes/n64 m64probe --frames, tools/ssb64fx_compare.sh). Opens a hidden
// window for the GL context.
//
//   ssb64fxshot --frames SPEC --frames-out DIR [--house] [--no-fx] [--log] [--no-png] -- SSB64SIM ARGS
//
// SPEC is a comma list of ticks, ranges and stepped ranges (200-235,250,300-360/4). DIR/tick_<T>.png is the
// frame drawn for the state after tick T (the probe's numbering: the trace's "tick"), 640x480 like the
// emulator's shots: the game draws a 300x220 picture centred in its 320x240 frame (the battle camera's
// viewport, ssb64_probe.c dump_camera), so ours is drawn 600x440 inside a black 20-pixel border, with the
// game's camera (eye, interest, fovy; aspect 300/220). SSB64SIM ARGS are ssb64sim's (--rom ROM --inputs
// SCRIPT --trace EXPECTED ...; its trace goes to --out or /dev/null). The effects' display clock steps
// once per tick, as the app's does. --house plays the house effects (vfx_house.h) for SSB64 instead of
// SSB64's own; with neither available, or --no-fx, none.
// Cost (SM_PERF's measure, per tick from GO on): the effects' CPU time each tick (the queue's step, the
// adapter's step and the draw list, built every tick), and the GL calls on the drawn ticks.
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "camera.h"
#include "gfx.h"
#include "mesh.h"
#include "models.h"
#include "rm_png.h"
#include "ssb64_game.h"
#include "ssb64_rom.h"
#include "ssb64_vfx.h"
#include "ssb64sim_embed.h"
#include "vfx_gl.h"
#include "vfx_house.h"

#define MAX_FRAMES 4096
#define OUT_W 640u
#define OUT_H 480u
#define PIC_W 600u   // the battle camera's viewport (vscale 600/4 x 2, 440/4 x 2 at 640x480)
#define PIC_H 440u

static struct {
    long want[MAX_FRAMES];
    int nwant;
    const char *out;
    bool no_fx, house, log, no_png;
    u64 cpu_ns, cpu_worst_ns, cpu_ticks;   // the effects' CPU time a tick (queue step + adapter step + draw list)
    u64 gl_ns, gl_worst_ns, gl_frames;     // the effects' GL calls a drawn frame
    u32 max_quads, max_live;
    u32 over1;
    SDL_Window *win;
    GfxDevice *gfx;
    Models *models;
    Vfx vfx;
    VfxHouse *house_fx;
    Ssb64Vfx *own;
    s32 gkind;
    MatchDesc desc;   // the fighters' kinds (costume 0, as the probe's VS setup leaves them) for models.c
    u32 shots;
    long go_tick;
} S;

static void die(const char *m)
{
    fprintf(stderr, "ssb64fxshot: %s\n", m);
    exit(1);
}

static void parse_frames(const char *spec)
{
    for (const char *p = spec; *p && S.nwant < MAX_FRAMES;) {
        char *e;
        long a = strtol(p, &e, 10), b = a, step = 1;
        if (e == p) break;
        if (*e == '-') b = strtol(e + 1, &e, 10);
        if (*e == '/') step = strtol(e + 1, &e, 10);
        if (step < 1) step = 1;
        for (long t = a; t <= b && S.nwant < MAX_FRAMES; t += step) S.want[S.nwant++] = t;
        p = *e == ',' ? e + 1 : e;
        if (*e && *e != ',') break;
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

// A hitbox element as SSB64 stores it -> the house's (effects.c house_element; claim ssb64.vfx.elements).
static u8 house_element(GameId g, u32 n)
{
    (void)g;
    return n == 1 ? VFXH_EL_FIRE : n == 2 ? VFXH_EL_ELEC : n == 3 ? VFXH_EL_SLASH : n == 4 ? VFXH_EL_COIN : n == 5 ? VFXH_EL_ICE : VFXH_EL_NORMAL;
}

static void setup(Sim *s, s32 gkind, const s32 *kinds, void *user)
{
    (void)user;
    if (!SDL_Init(SDL_INIT_VIDEO)) die(SDL_GetError());
    gfx_pre_window_setup();
    S.win = SDL_CreateWindow("ssb64fxshot", (int)PIC_W, (int)PIC_H, gfx_window_flags() | SDL_WINDOW_HIDDEN);
    if (!S.win) die(SDL_GetError());
    S.gfx = gfx_device_create(S.win, false);
    if (!S.gfx) die("no GL device");
    S.models = models_create(true);   // (ssb64sim opened the ROM)
    if (!vfx_gl_init()) die("the effects pass failed to initialise");
    vfx_init(&S.vfx);
    vfx_bind_world(&S.vfx, &s->world);
    S.gkind = gkind;
    S.go_tick = -1;
    for (int p = 0; p < 4 && p < SESSION_MAX_PLAYERS; p++)
        if (kinds[p] >= 0) S.desc.slot[p] = (MatchSlot){ .active = 1, .game = MGAME_SSB64, .fighter = -1, .kind = (s16)kinds[p] };
    VfxGpu gpu = vfx_gl_gpu();
    if (!S.no_fx && !S.house) {
        Ssb64VfxSetup st;
        memset(&st, 0, sizeof st);
        for (int i = 0; i < 8; i++) st.fighter_kinds[i] = -1;
        for (int p = 0; p < 4; p++)
            if (kinds[p] >= 0) st.fighter_kinds[st.nfighters++] = kinds[p];
        st.gkind = gkind;
        double t0 = (double)SDL_GetTicksNS();
        S.own = ssb64_vfx_create(&st, &gpu);
        fprintf(stderr, "ssb64fxshot: SSB64's effects %s (%.1f ms)\n", S.own ? "ready" : "unavailable: the house effects instead",
                ((double)SDL_GetTicksNS() - t0) * 1e-6);
        if (S.own) {
            VfxGame g = ssb64_vfx_game(S.own);
            vfx_set_game(&S.vfx, SM_GAME_SSB64, &g);
        }
    }
    if (!S.no_fx && !S.own) {
        VfxHouseSetup hs;
        memset(&hs, 0, sizeof hs);
        hs.games = 1u << SM_GAME_SSB64;
        hs.element = house_element;
        static const f32 kPort[4][3] = { { 1.0F, 0.3F, 0.25F }, { 0.3F, 0.55F, 1.0F }, { 1.0F, 0.85F, 0.25F }, { 0.35F, 0.95F, 0.4F } };
        memcpy(hs.port_rgb, kPort, sizeof kPort);
        S.house_fx = vfx_house_create(&hs, &gpu);
        VfxGame g = vfx_house_game(S.house_fx);
        vfx_set_game(&S.vfx, VFX_HOUSE_GAME, &g);
    }
    s->events = (SimEventSink){ hk_event, NULL };
    vfx_step_begin(&S.vfx, 0);
}

static f32 jnum(const Json *j, f32 d) { return j ? (f32)json_num(j, d) : d; }

// The trace's battle camera at this tick (TRACE.md §2.4; ssb64_probe.c dump_camera), false if absent.
static bool traced_camera(const Json *rec, CameraPersp *cp)
{
    const Json *c = rec ? json_get(rec, "camera") : NULL;
    if (!c) return false;
    const Json *e = json_get(c, "eye"), *i = json_get(c, "interest");
    if (!e || !i) return false;
    cp->eye = v3(jnum(json_at(e, 0), 0), jnum(json_at(e, 1), 0), jnum(json_at(e, 2), 0));
    cp->at = v3(jnum(json_at(i, 0), 0), jnum(json_at(i, 1), 0), jnum(json_at(i, 2), 0));
    cp->fovy_deg = jnum(json_get(c, "fov"), 38.0F);
    return true;
}

static void shoot(const World *w, long t, const Json *rec)
{
    u32 fw, fh;
    if (gfx_frame_begin(S.gfx, &fw, &fh) != GFX_FRAME_OK) {
        fprintf(stderr, "ssb64fxshot: tick %ld: no frame\n", t);
        return;
    }
    gfx_clear(0.0F, 0.0F, 0.0F);
    CameraPersp cp = { 0 };
    bool have = traced_camera(rec, &cp);
    f32 aspect = fh ? (f32)fw / (f32)fh : (f32)PIC_W / (f32)PIC_H;
    models_set_match_camera(S.models, have ? &cp : NULL, aspect);
    // without the game's camera: the stage's middle (Dream Land), roughly as the game frames it
    Vec2 cc = { 0.0F, 900.0F }, ch = { 3600.0F, 2640.0F };
    models_draw_world_ssb64(S.models, w, NULL, 1.0F, S.gkind, &S.desc, cc, ch, 1.0F, fw, fh);
    f32 view[16], proj[16];
    if (!models_scene_camera(S.models, view, proj)) return;
    VfxView v;
    vfx_view_from_gl(&v, view, proj, fw, fh);
    v.model_zbias = 6.0F;   // as effects.c sets it
    u64 t0 = SDL_GetTicksNS();
    const VfxDrawList *dl = vfx_draw(&S.vfx, w, &v);
    vfx_gl_draw(dl, &v, NULL);
    u64 dt = SDL_GetTicksNS() - t0;
    S.gl_ns += dt, S.gl_frames++;
    if (dt > S.gl_worst_ns) S.gl_worst_ns = dt;
    if (S.no_png) {
        gfx_frame_submit(S.gfx);
        return;
    }
    u8 *px = malloc((size_t)fw * fh * 4);
    if (gfx_read_pixels(S.gfx, fw, fh, px)) {
        // the 600x440 picture in the 640x480 frame (rows as gfx_read_pixels gives them: top first)
        u8 *img = calloc((size_t)OUT_W * OUT_H, 4);
        u32 ox = (OUT_W - fw) / 2, oy = (OUT_H - fh) / 2;
        for (u32 y = 0; y < fh && y + oy < OUT_H; y++)
            for (u32 x = 0; x < fw && x + ox < OUT_W; x++) memcpy(&img[((y + oy) * OUT_W + x + ox) * 4], &px[(y * fw + x) * 4], 4);
        for (size_t i = 0; i < (size_t)OUT_W * OUT_H; i++) img[i * 4 + 3] = 255;
        char path[1024];
        snprintf(path, sizeof path, "%s/tick_%ld.png", S.out, t);
        rm_write_png(path, img, OUT_W, OUT_H);
        free(img);
        S.shots++;
    }
    free(px);
    gfx_frame_submit(S.gfx);
    if (S.log) {
        VfxStats st = vfx_stats(&S.vfx);
        fprintf(stderr, "tick %ld: %llu events, %u live, %u quads, %u models%s\n", t, (unsigned long long)st.spawned, st.live,
                dl->quads, dl->models, have ? "" : " (no traced camera)");
    }
}

static void after_tick(const Sim *s, long t, const Json *rec, void *user)
{
    (void)user;
    const World *w = &s->world;
    if (S.go_tick < 0 && rec && json_num(json_get(rec, "game_status"), 0) != 0) S.go_tick = t;
    u64 t0 = SDL_GetTicksNS();
    if (S.house_fx) vfx_house_derive(S.house_fx, &S.vfx, w, (u64)t);
    vfx_step_end(&S.vfx, (u64)t);
    vfx_frame(&S.vfx, (u64)t + 1, (u64)t, w);
    // the draw list every tick, with the tick's traced camera (the cost measure; the picture is shoot's)
    CameraPersp cp = { 0 };
    if (!S.no_fx && traced_camera(rec, &cp)) {
        f32 view[16], proj[16], vp[16];
        camera_persp_matrices(&cp, (f32)PIC_W / (f32)PIC_H, 1.0F, view, proj, vp);
        VfxView v;
        vfx_view_from_gl(&v, view, proj, PIC_W, PIC_H);
        v.model_zbias = 6.0F;
        const VfxDrawList *dl = vfx_draw(&S.vfx, w, &v);
        if (dl->quads > S.max_quads) S.max_quads = dl->quads;
    }
    u64 dt = SDL_GetTicksNS() - t0;
    if (S.go_tick >= 0) {
        S.cpu_ns += dt, S.cpu_ticks++;
        if (dt > S.cpu_worst_ns) S.cpu_worst_ns = dt;
        S.over1 += dt > 1000000;
    }
    VfxStats lst = vfx_stats(&S.vfx);
    if (lst.live > S.max_live) S.max_live = lst.live;
    if (wanted(t)) shoot(w, t, rec);
    vfx_step_begin(&S.vfx, (u64)t + 1);
}

int main(int argc, char **argv)
{
    int i = 1;
    for (; i < argc; i++) {
        if (!strcmp(argv[i], "--")) {
            i++;
            break;
        }
        if (!strcmp(argv[i], "--frames") && i + 1 < argc) parse_frames(argv[++i]);
        else if (!strcmp(argv[i], "--frames-out") && i + 1 < argc) S.out = argv[++i];
        else if (!strcmp(argv[i], "--no-fx")) S.no_fx = true;
        else if (!strcmp(argv[i], "--house")) S.house = true;
        else if (!strcmp(argv[i], "--log")) S.log = true;
        else if (!strcmp(argv[i], "--no-png")) S.no_png = true;   // draw and time the frames, write nothing
        else die("usage: ssb64fxshot --frames SPEC --frames-out DIR [--house] [--no-fx] [--log] [--no-png] -- SSB64SIM ARGS");
    }
    if (!S.out || !S.nwant) die("--frames and --frames-out are required");
    // ssb64sim's arguments, with its trace output sent nowhere unless asked
    char **sargv = calloc((size_t)(argc - i + 4), sizeof *sargv);
    int sargc = 0;
    sargv[sargc++] = "ssb64sim";
    bool has_out = false;
    for (int k = i; k < argc; k++) {
        if (!strcmp(argv[k], "--out")) has_out = true;
        sargv[sargc++] = argv[k];
    }
    if (!has_out) sargv[sargc++] = "--out", sargv[sargc++] = "/dev/null";
    Ssb64simEmbed em = { setup, after_tick, NULL };
    int rc = ssb64sim_main(sargc, sargv, &em);
    VfxStats st = vfx_stats(&S.vfx);
    fprintf(stderr, "ssb64fxshot: %u frames to %s; %s effects; %llu effect events, %llu cancelled\n", S.shots, S.out,
            S.own ? "SSB64's" : S.house_fx ? "house" : "no", (unsigned long long)st.spawned, (unsigned long long)st.cancelled);
    if (S.cpu_ticks)
        fprintf(stderr, "ssb64fxshot: effects CPU a tick over %llu ticks from GO: mean %.4f ms, worst %.3f ms (%u over 1 ms); "
                "most %u quads, %u live\n", (unsigned long long)S.cpu_ticks, (double)S.cpu_ns * 1e-6 / (double)S.cpu_ticks,
                (double)S.cpu_worst_ns * 1e-6, S.over1, S.max_quads, S.max_live);
    if (S.gl_frames)
        fprintf(stderr, "ssb64fxshot: effects GL a drawn frame over %llu frames: mean %.3f ms, worst %.3f ms\n",
                (unsigned long long)S.gl_frames, (double)S.gl_ns * 1e-6 / (double)S.gl_frames, (double)S.gl_worst_ns * 1e-6);
    vfx_free(&S.vfx);
    vfx_gl_shutdown();
    models_destroy(S.models);
    gfx_device_destroy(S.gfx);
    SDL_DestroyWindow(S.win);
    SDL_Quit();
    free(sargv);
    return rc;
}
