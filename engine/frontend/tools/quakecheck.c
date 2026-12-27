// quakecheck — Melee's camera quake (melee_quake.h, melee_vfx.c) against a probe trace's camera translation
// (x.melee.translation: Camera_ApplyQuake's game_camera.translation, every tick).
//
//   quakecheck [--tol UNITS] [--shift TICKS] [-v] -- MELEESIM ARGS (--iso ISO --inputs SCRIPT --trace EXPECTED ...)
//   quakecheck [--tol UNITS] [-v] --scenario NAME [--feed-hits]   (tests/melee/NAME.txt against its trace in build-sim; SKIPs without them)
//
// The scenario is run exactly as meleesim runs it; each tick the sim's events go to the Melee effects adapter (headless, no
// GPU), its display clock steps as the app's does, and the quake offset it reports becomes a translation through the match
// camera's own depth and field of view (melee_quake_translation). A tick passes when ours is within --tol (default 0.02) of
// the traced translation on both axes (--shift moves the traced ticks against ours, for finding a timing offset). Exit 0
// when every tick passes and at least one traced translation was non-zero.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "matchcam.h"
#include "melee_effect.h"
#include "melee_game.h"
#include "melee_quake.h"
#include "melee_stage.h"
#include "melee_vfx.h"
#include "meleesim_embed.h"
#include "sm_imagepath.h"
#include "vfx.h"

#define MAX_TICKS 20000

static struct {
    f32 tr[MAX_TICKS][2];
    bool have[MAX_TICKS];
    long n;
    f32 tol;
    long shift;
    bool verbose;
    Vfx vfx;
    MatchCam cam;
    long bad, ticks, nonzero, ours_nonzero;
    long first_bad;
    f32 worst;
} S;

static void load_trace(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        printf("SKIP: no trace %s\n", path);
        exit(0);
    }
    size_t cap = 1u << 20, n = 0;
    char *buf = malloc(cap);
    int c;
    // one JSON object a line; the tick and the translation are found by their keys
    while ((c = fgetc(f)) != EOF) {
        if (n + 1 >= cap) buf = realloc(buf, cap *= 2);
        if (c != '\n') {
            buf[n++] = (char)c;
            continue;
        }
        buf[n] = 0;
        const char *tk = strstr(buf, "\"tick\":");
        const char *tr = strstr(buf, "\"translation\":[");
        if (tk && tr) {
            long t = strtol(tk + 7, NULL, 10);
            float a, b;
            if (t >= 0 && t < MAX_TICKS && sscanf(tr + 15, "%f,%f", &a, &b) == 2) {
                S.tr[t][0] = a, S.tr[t][1] = b, S.have[t] = true;
                if (t >= S.n) S.n = t + 1;
            }
        }
        n = 0;
    }
    free(buf);
    fclose(f);
}

static Sim *s_sim;

static void hk_event(void *u, const SimEvent *ev)
{
    (void)u;
    if (S.verbose) {
        const Entity *e = ev->entity >= 0 ? &s_sim->world.entities[ev->entity] : NULL;
        if (ev->kind == MELEE_EV_QUAKE && ev->nargs >= 1)
            printf("  event@%u: quake kind %u (entity %d, state %d, frame %.1f)\n", (unsigned)s_sim->world.tick, ev->args[0], (int)ev->entity, e ? e->sm.id : -1,
                   e && e->kind == SM_KIND_FIGHTER ? (double)melee_cext(e)->anim_frame : -1.0);
        else if (ev->kind == MELEE_CMD_GFX && ev->nargs >= 2 && (ev->args[1] >> 16) >= 0x513 && (ev->args[1] >> 16) <= 0x515)
            printf("  event@%u: script quake kind %u (entity %d, state %d, frame %.1f)\n", (unsigned)s_sim->world.tick, (ev->args[1] >> 16) - 0x513 + 2, (int)ev->entity,
                   e ? e->sm.id : -1, e && e->kind == SM_KIND_FIGHTER ? (double)melee_cext(e)->anim_frame : -1.0);
    }
    vfx_event(&S.vfx, ev);
}

static void setup(Sim *s, const char *stage, const s32 *kinds, void *user)
{
    (void)user;
    s_sim = s;
    vfx_init(&S.vfx);
    vfx_bind_world(&S.vfx, &s->world);
    MeleeVfxSetup st;
    memset(&st, 0, sizeof st);
    for (int i = 0; i < 8; i++) st.fighter_kinds[i] = -1;
    for (int p = 0; p < 4; p++)
        if (kinds[p] >= 0) st.fighter_kinds[st.nfighters++] = kinds[p];
    st.stage = stage;
    VfxGpu gpu;
    memset(&gpu, 0, sizeof gpu);
    MeleeVfx *m = melee_vfx_create(&st, &gpu);
    if (!m) {
        fprintf(stderr, "quakecheck: no Melee effect banks\n");
        exit(2);
    }
    VfxGame g = melee_vfx_game(m);
    vfx_set_game(&S.vfx, SM_GAME_MELEE, &g);
    s->events = (SimEventSink){ hk_event, NULL };
    matchcam_reset(&S.cam);
    vfx_step_begin(&S.vfx, 0);
}

static void after_tick(const Sim *s, long t, void *user)
{
    (void)user;
    vfx_step_end(&S.vfx, (u64)t);
    matchcam_tick(&S.cam, &s->world);
    vfx_frame(&S.vfx, (u64)t + 1, (u64)t, &s->world);
    f32 qo[2] = { 0, 0 }, ours[2] = { 0, 0 };
    if (vfx_camera_quake(&S.vfx, SM_GAME_MELEE, &s->world, qo) && S.cam.active && !S.cam.brawl) {
        melee_quake_translation(qo[0], qo[1], 1.0F, mcam_quake_depth(&S.cam.cam, &S.cam.stage), S.cam.cam.t.fov, S.cam.stage.zoom_min, S.cam.stage.zoom_max, ours);
    }
    if (S.verbose && t == 0)
        printf("camera: zoom %.2f .. %.2f, fov %.2f, aspect %.4f\n", (double)S.cam.stage.zoom_min, (double)S.cam.stage.zoom_max,
               (double)S.cam.cam.t.fov, (double)MCAM_ASPECT);
    long tt = t + S.shift;
    if (tt >= 0 && tt < S.n && S.have[tt]) {
        S.ticks++;
        f32 dx = ours[0] - S.tr[tt][0], dy = ours[1] - S.tr[tt][1];
        f32 d = fabsf(dx) > fabsf(dy) ? fabsf(dx) : fabsf(dy);
        if (S.tr[tt][0] != 0.0F || S.tr[tt][1] != 0.0F) S.nonzero++;
        if (ours[0] != 0.0F || ours[1] != 0.0F) S.ours_nonzero++;
        if (d > S.worst) S.worst = d;
        if (d > S.tol) {
            if (!S.bad) S.first_bad = t;
            S.bad++;
        }
        if (S.verbose && (ours[0] != 0.0F || ours[1] != 0.0F || S.tr[tt][0] != 0.0F || S.tr[tt][1] != 0.0F))
            printf("tick %ld: ours (%.4f, %.4f) game (%.4f, %.4f)%s\n", t, (double)ours[0], (double)ours[1], (double)S.tr[tt][0],
                   (double)S.tr[tt][1], d > S.tol ? "  DIFF" : "");
    }
    vfx_step_begin(&S.vfx, (u64)t + 1);
}

int main(int argc, char **argv)
{
    S.tol = 0.02F;
    const char *scenario = NULL;
    bool feed_hits = false;
    int i = 1;
    for (; i < argc; i++) {
        if (!strcmp(argv[i], "--")) {
            i++;
            break;
        }
        if (!strcmp(argv[i], "--tol") && i + 1 < argc) S.tol = (f32)atof(argv[++i]);
        else if (!strcmp(argv[i], "--shift") && i + 1 < argc) S.shift = atol(argv[++i]);
        else if (!strcmp(argv[i], "-v")) S.verbose = true;
        else if (!strcmp(argv[i], "--scenario") && i + 1 < argc) scenario = argv[++i];
        else if (!strcmp(argv[i], "--feed-hits")) feed_hits = true;
        else {
            fprintf(stderr, "usage: quakecheck [--tol UNITS] [--shift TICKS] [-v] [--scenario NAME [--feed-hits]] [-- MELEESIM ARGS]\n");
            return 2;
        }
    }
    char **sargv = calloc((size_t)(argc - i + 12), sizeof *sargv);
    int sargc = 0;
    sargv[sargc++] = "meleesim";
    bool has_out = false;
    char script[512], trace[512];
    if (scenario) {
        // tests/melee/NAME.txt against the trace of the main checkout's build-sim ($SM_TRACES), the disc from $MELEE_ISO
        const char *env = getenv("SM_TRACES");
        static const char *const kDirs[] = { "specials", "camera", "hits", "multibody", "stage", "projectiles", "ledge", "." };
        trace[0] = 0;
        for (size_t d = 0; d < sizeof kDirs / sizeof *kDirs && !trace[0]; d++) {
            char t[512];
            snprintf(t, sizeof t, "%s/melee/%s/%s.exp.jsonl", env ? env : SM_BUILD_SIM, kDirs[d], scenario);
            FILE *f = fopen(t, "rb");
            if (f) fclose(f), snprintf(trace, sizeof trace, "%s", t);
        }
        if (!trace[0]) return printf("SKIP: no trace of %s\n", scenario), 0;
        snprintf(script, sizeof script, "%s/tests/melee/%s.txt", SM_SOURCE_DIR, scenario);
        FILE *iso = fopen(SM_IMAGE_MELEE(), "rb");
        if (!iso) return printf("SKIP: no disc\n"), 0;
        fclose(iso);
        sargv[sargc++] = "--iso", sargv[sargc++] = (char *)SM_IMAGE_MELEE();
        sargv[sargc++] = "--inputs", sargv[sargc++] = script;
        sargv[sargc++] = "--trace", sargv[sargc++] = trace;
        if (feed_hits) sargv[sargc++] = "--feed", sargv[sargc++] = "hits";
        load_trace(trace);
    }
    for (int k = i; k < argc; k++) {
        if (!strcmp(argv[k], "--iso") && k + 1 < argc) {
            FILE *iso = fopen(argv[k + 1], "rb");
            if (!iso) return printf("SKIP: no disc %s\n", argv[k + 1]), 0;
            fclose(iso);
        }
        if (!strcmp(argv[k], "--out")) has_out = true;
        if (!strcmp(argv[k], "--trace") && k + 1 < argc) load_trace(argv[k + 1]);
        sargv[sargc++] = argv[k];
    }
    if (!has_out) sargv[sargc++] = "--out", sargv[sargc++] = "/dev/null";
    MeleesimEmbed em = { setup, after_tick, NULL };
    int rc = meleesim_main(sargc, sargv, &em);
    vfx_free(&S.vfx);
    free(sargv);
    printf("quakecheck: %ld ticks compared, %ld with a traced translation, %ld with ours; %ld off by more than %.3f (worst %.4f)%s\n",
           S.ticks, S.nonzero, S.ours_nonzero, S.bad, (double)S.tol, (double)S.worst,
           S.bad ? (S.first_bad >= 0 ? ", first at a tick above" : "") : "");
    if (S.bad) printf("quakecheck: first off tick %ld\n", S.first_bad);
    return rc || S.bad || !S.nonzero ? 1 : 0;
}
