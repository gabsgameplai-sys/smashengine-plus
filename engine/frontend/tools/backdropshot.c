// backdropshot — render the games' menu backdrops (engine/frontend/app/backdrop.h) to PNGs without a window, for
// comparing them with the games' own frames. Headless: a hidden window that is never shown or activated, every frame
// drawn into an offscreen framebuffer.
//
//   backdropshot [IMAGE FLAGS] --list
//   backdropshot [IMAGE FLAGS] --backdrop ID [--size WxH] (--shot-at T,T,... | --frames F,F,...) --out DIR
//   backdropshot [IMAGE FLAGS] --test ID [--still]
//
// IMAGE FLAGS name the user's game images as everywhere (gamedata.h: --iso, --brawl-iso, ...; else the environment
// and the defaults). --shot-at takes seconds since the backdrop's creation, --frames the game's 60 Hz frames (t = F /
// 60); each picture goes to DIR/<id>_<frame>.png (the id's ':' as '_', the frame to two decimals when it isn't whole).
// The default size is 640x480, the GameCube's frame. The graphics backend is GL unless $SM_GFX names one (gl or gpu, the app's default).
//
// --ult-smash-pose FILE (ultimate:smash_tri only): the triangles of one recorded game frame instead of the emitter's, a line of 13
// numbers each (the model-view's three rows and the pane alpha 0..1: research/ui_backdrops.md, the Eden draw log's constant
// buffers), for drawing the frame a screenshot of the game shows.
//
// --ult KEY=VALUE,... (ultimate:smash_tri only): the knobs of the character select panel's "Ultimate triangles" group (on, top, bot,
// white, black as #rrggbb, bright, alpha, speed, spin, drift, size, density, spread, fov).
//
// --test (ctest): creates the backdrop from the image (exit 77, a skip, when the image or its data isn't there), draws
// it at a few times and checks that a picture isn't one flat colour, that the same t gives the same pixels (drawn
// again after other times), and that it changes over time (not with --still: a backdrop the game never moves, SSB64's
// stone wallpaper). Writes nothing.
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "backdrop.h"
#include "backdrop_ult_smash.h"
#include "css/bg.h"
#include "gamedata.h"
#include "gfx.h"
#include "mesh.h"
#include "rm_png.h"
#include "trophy_brawl.h"
#include "trophy_providers.h"
#include "trophy_sm4sh.h"

#define MAX_SHOTS 256

static GfxDevice *s_dev;
static u32 s_w = 640, s_h = 480;

static void die(const char *m)
{
    fprintf(stderr, "backdropshot: %s\n", m);
    exit(1);
}

static bool gfx_up(void)
{
    if (SDL_getenv("SM_GFX")) gfx_backend_select_from_env();   // (GL unless $SM_GFX names a backend)
    gfx_headless_hints();
    if (!SDL_Init(SDL_INIT_VIDEO)) return false;
    gfx_pre_window_setup();
    SDL_Window *win = SDL_CreateWindow("backdropshot", (int)s_w, (int)s_h, gfx_window_flags() | SDL_WINDOW_HIDDEN);
    if (!win) return false;
    s_dev = gfx_device_create(win, false);
    return s_dev && gfx_set_offscreen(s_dev, s_w, s_h) && mesh_init();
}

// --own-mask: the backdrop draws only inside its game's own mask (the grid-inside flames: PB-BD-SM4SH / PB-BD-ULT);
// --bg R,G,B: the clear colour behind it (0..1, default black).
static bool s_own_mask;
static bool s_still;   // --still: --test expects the same picture at every time
static f32 s_bg[3];
static BackdropLook s_look;   // --look BR,BG,BB,IR,IG,IB,GAIN: the backdrop's colour look (backdrop.h)
static UltSmashParams s_ult;   // --ult KEY=VALUE,...: the Smash triangles' knobs (backdrop_ult_smash.h)
static bool s_have_ult;
static BackdropBrawl s_brawl;   // --preset: its bb_* fields
static bool s_brawl_set;
static f32 *s_pose;   // --ult-smash-pose: 13 numbers a triangle
static u32 s_npose;

// The backdrop at time t into px (top row first, s_w * s_h * 4). False without a frame.
static bool render(const BackdropDesc *d, Backdrop *b, f64 t, u8 *px)
{
    u32 fw, fh;
    if (gfx_frame_begin(s_dev, &fw, &fh) != GFX_FRAME_OK || fw != s_w || fh != s_h) return false;
    gfx_clear(s_bg[0], s_bg[1], s_bg[2]);
    if (s_pose && !strcmp(d->id, "ultimate:smash_tri")) backdrop_ult_smash_pose(b, s_pose, s_npose);
    if (!strcmp(d->id, "ultimate:smash_tri")) backdrop_ult_smash_set_params(b, s_have_ult ? &s_ult : NULL);
    d->step(b, t);
    backdrop_set_look(d, b, &s_look);
    if (s_brawl_set) backdrop_set_brawl(d, b, &s_brawl);
    const bool pass = !gfx_backend_is_gl();   // (the gpu backend draws inside a pass: the screen's, cleared)
    GfxPassDesc pd = gfx_pass_clear(NULL, s_bg[0], s_bg[1], s_bg[2], 1.0F);
    if (pass && !gfx_pass_begin(s_dev, &pd)) return false;
    d->draw(b, 0, 0, (s32)fw, (s32)fh, 0, s_own_mask);
    if (pass) gfx_pass_end(s_dev);
    bool ok = gfx_read_pixels(s_dev, fw, fh, px);
    gfx_frame_submit(s_dev);
    mesh_frame_end();
    for (size_t i = 0; ok && i < (size_t)fw * fh; i++) px[i * 4 + 3] = 255;
    return ok;
}

static u32 parse_list(const char *s, f64 scale, f64 *out)
{
    u32 n = 0;
    while (s && *s && n < MAX_SHOTS) {
        char *end;
        f64 v = strtod(s, &end);
        if (end == s) die("bad time list");
        out[n++] = v * scale;
        s = *end == ',' ? end + 1 : end;
    }
    return n;
}

static int test(const BackdropDesc *d, Backdrop *b)
{
    const f64 ts[] = { 0.0, 1.5, 4.0, 1.5 };
    size_t n = (size_t)s_w * s_h * 4;
    u8 *px[4];
    for (int i = 0; i < 4; i++) {
        px[i] = malloc(n);
        if (!render(d, b, ts[i], px[i])) die("no frame");
    }
    int fails = 0;
    for (int i = 0; i < 3; i++) {
        size_t differ = 0;
        for (size_t p = 4; p < n; p += 4) differ += memcmp(px[i] + p, px[i], 3) != 0;
        if (differ < (size_t)s_w * s_h / 100) {
            fprintf(stderr, "backdropshot: %s at t=%.2f: one flat colour (%zu pixels differ)\n", d->id, ts[i], differ);
            fails++;
        }
    }
    if (memcmp(px[1], px[3], n)) {
        fprintf(stderr, "backdropshot: %s: t=1.5 drawn twice gave different pixels\n", d->id);
        fails++;
    }
    if (s_still && (memcmp(px[0], px[1], n) || memcmp(px[1], px[2], n))) {
        fprintf(stderr, "backdropshot: %s: a still backdrop changed over time\n", d->id);
        fails++;
    }
    if (!s_still && !memcmp(px[0], px[1], n) && !memcmp(px[1], px[2], n)) {
        fprintf(stderr, "backdropshot: %s: the same picture at t=0, 1.5 and 4\n", d->id);
        fails++;
    }
    for (int i = 0; i < 4; i++) free(px[i]);
    printf("backdropshot: %s %s\n", d->id, fails ? "FAILED" : s_still ? "ok (non-empty, deterministic, still)" : "ok (non-empty, deterministic, animated)");
    return fails ? 1 : 0;
}

// --ult on=1,top=#rrggbb,bot=#..,white=#..,black=#..,bright=,alpha=,speed=,spin=,drift=,size=,density=,spread=,fov=
static void parse_ult(char *arg)
{
    s_ult = (UltSmashParams){ .bright = 1, .alpha = 1, .speed = 1, .spin = 1, .drift = 1, .size = 1, .density = 1, .spread = 1, .fov = 45 };
    s_have_ult = true;
    for (char *tok = strtok(arg, ","); tok; tok = strtok(NULL, ",")) {
        char *eq = strchr(tok, '=');
        if (!eq) die("bad --ult (KEY=VALUE,...)");
        *eq++ = 0;
        f32 *c = NULL;
        if (!strcmp(tok, "top")) c = s_ult.top;
        else if (!strcmp(tok, "bot")) c = s_ult.bot;
        else if (!strcmp(tok, "white")) c = s_ult.white;
        else if (!strcmp(tok, "black")) c = s_ult.black;
        if (c) {
            const u32 v = (u32)strtoul(*eq == '#' ? eq + 1 : eq, NULL, 16);
            c[0] = (f32)((v >> 16) & 255) / 255.0F, c[1] = (f32)((v >> 8) & 255) / 255.0F, c[2] = (f32)(v & 255) / 255.0F;
            continue;
        }
        const f32 v = (f32)atof(eq);
        if (!strcmp(tok, "on")) s_ult.on = v > 0.5F;
        else if (!strcmp(tok, "bright")) s_ult.bright = v;
        else if (!strcmp(tok, "alpha")) s_ult.alpha = v;
        else if (!strcmp(tok, "speed")) s_ult.speed = v;
        else if (!strcmp(tok, "spin")) s_ult.spin = v;
        else if (!strcmp(tok, "drift")) s_ult.drift = v;
        else if (!strcmp(tok, "size")) s_ult.size = v;
        else if (!strcmp(tok, "density")) s_ult.density = v;
        else if (!strcmp(tok, "spread")) s_ult.spread = v;
        else if (!strcmp(tok, "fov")) s_ult.fov = v;
        else die("unknown --ult key");
    }
}

int main(int argc, char **argv)
{
    GameDataPaths paths;
    memset(&paths, 0, sizeof paths);
    const char *id = NULL, *out = NULL;
    f64 times[MAX_SHOTS];
    u32 ntimes = 0;
    bool list = false, testing = false;
    for (int i = 1; i < argc; i++) {
        if (gamedata_arg(&paths, argc, argv, &i)) continue;
        if (!strcmp(argv[i], "--list")) list = true;
        else if (!strcmp(argv[i], "--backdrop") && i + 1 < argc) id = argv[++i];
        else if (!strcmp(argv[i], "--test") && i + 1 < argc) id = argv[++i], testing = true;
        else if (!strcmp(argv[i], "--out") && i + 1 < argc) out = argv[++i];
        else if (!strcmp(argv[i], "--own-mask")) s_own_mask = true;
        else if (!strcmp(argv[i], "--look") && i + 1 < argc)
            s_look.on = sscanf(argv[++i], "%f,%f,%f,%f,%f,%f,%f", &s_look.base[0], &s_look.base[1], &s_look.base[2], &s_look.ink[0], &s_look.ink[1],
                               &s_look.ink[2], &s_look.gain) == 7;
        else if (!strcmp(argv[i], "--ult") && i + 1 < argc) parse_ult(argv[++i]);
        else if (!strcmp(argv[i], "--preset") && i + 1 < argc) {   // a css_bg preset (name, or a path with a slash): its bd_* look and bb_* settings
            BgParams *bp = calloc(1, sizeof *bp);
            bg_params_default(bp);
            if (!bp || !bg_preset_load(bp, argv[++i])) die("cannot load the --preset");
            s_look.on = bp->bd_on > 0.5F;
            memcpy(s_look.base, bp->bd_base, sizeof s_look.base), memcpy(s_look.ink, bp->bd_ink, sizeof s_look.ink), s_look.gain = bp->bd_gain;
            bg_params_brawl(bp, &s_brawl), s_brawl_set = true;
            free(bp);
        } else if (!strcmp(argv[i], "--still")) s_still = true;
        else if (!strcmp(argv[i], "--ult-smash-pose") && i + 1 < argc) {
            FILE *pf = fopen(argv[++i], "r");
            if (!pf) die("cannot read the --ult-smash-pose file");
            u32 n = 0, cap = 0;
            f32 v;
            while (fscanf(pf, "%f", &v) == 1) {
                if (n == cap) s_pose = realloc(s_pose, (cap = cap ? cap * 2 : 4096) * sizeof *s_pose);
                s_pose[n++] = v;
            }
            fclose(pf);
            s_npose = n / 13;
        } else if (!strcmp(argv[i], "--bg") && i + 1 < argc) sscanf(argv[++i], "%f,%f,%f", &s_bg[0], &s_bg[1], &s_bg[2]);
        else if (!strcmp(argv[i], "--shot-at") && i + 1 < argc) ntimes = parse_list(argv[++i], 1.0, times);
        else if (!strcmp(argv[i], "--frames") && i + 1 < argc) ntimes = parse_list(argv[++i], 1.0 / 60.0, times);
        else if (!strcmp(argv[i], "--size") && i + 1 < argc) {
            if (sscanf(argv[++i], "%ux%u", &s_w, &s_h) != 2 || !s_w || !s_h) die("bad --size");
        } else {
            fprintf(stderr, "usage: backdropshot " GAMEDATA_USAGE " (--list | --test ID |\n"
                            "       --backdrop ID [--size WxH] [--ult-smash-pose FILE] (--shot-at T,... | --frames F,...) --out DIR)\n");
            return 2;
        }
    }
    if (list) {
        for (int i = 0; i < backdrop_count(); i++) printf("%-22s %s\n", backdrop_at(i)->id, backdrop_at(i)->title);
        return 0;
    }
    const BackdropDesc *d = id ? backdrop_find(id) : NULL;
    if (!d) die(id ? "no such backdrop (--list)" : "no --backdrop or --test");
    if (!testing && (!out || !ntimes)) die("--backdrop needs --out and --shot-at or --frames");
    if (d->game >= 0 && !gamedata_open(&paths, 1u << d->game)) {   // (game -1: a backdrop of no game's, mlg:rain)
        if (testing) {
            printf("backdropshot: SKIP %s: its game's image isn't there\n", d->id);
            return 77;
        }
        die("the game's image didn't open");
    }
    if (!gfx_up()) die("no headless graphics device");
    trophy_melee_register();   // (the trophy rains draw through the games' trophy providers, trophy.h)
    trophy_brawl_register();
    trophy_sm4sh_register();
    char err[256] = "";
    Backdrop *b = d->create(err, sizeof err);
    if (!b) {
        if (testing) {
            printf("backdropshot: SKIP %s: %s\n", d->id, err);
            return 77;
        }
        fprintf(stderr, "backdropshot: %s: %s\n", d->id, err);
        return 1;
    }
    mesh_programs_pump(60000.0);   // every specialised program built first: each frame drawn the same way
    int rc = 0;
    if (testing) rc = test(d, b);
    else {
        u8 *px = malloc((size_t)s_w * s_h * 4);
        char name[64];
        snprintf(name, sizeof name, "%s", d->id);
        for (char *c = name; *c; c++)
            if (*c == ':') *c = '_';
        for (u32 i = 0; i < ntimes; i++) {
            if (!render(d, b, times[i], px)) die("no frame");
            f64 f = times[i] * 60.0, whole = (f64)(long)(f + 0.5);
            char path[1024];
            if (f - whole < 1e-6 && whole - f < 1e-6) snprintf(path, sizeof path, "%s/%s_%ld.png", out, name, (long)whole);
            else snprintf(path, sizeof path, "%s/%s_%.2f.png", out, name, f);
            if (!rm_write_png(path, px, s_w, s_h)) die("cannot write a PNG");
            printf("%s\n", path);
        }
        free(px);
    }
    d->destroy(b);
    trophy_sm4sh_shutdown();
    gamedata_close();
    return rc;
}
