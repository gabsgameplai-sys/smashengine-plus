// xgamesim_cam.c — xgamesim --camera: the match camera of a mixed match on every game's stage (research/crossgame.md §6.4, §22.4).
//
// For each stage game (SSB64's Dream Land, Melee's, Brawl's, Smash 4's and Ultimate's Final Destination) a match of its own Mario
// (port 1) and three other games' (ports 2-4), with no inputs, scripted by places (sim_place_body):
//   tick  60  the four spread over the stage's floor: left end, right end, the middle, a quarter in;
//   tick 240  port 4 (foreign) put in the air past the right ledge, falling: it is off to the side, then falls to its KO;
//   tick 600  port 2 (foreign) put past the side blast zone: its game KOs it, it revives on its own game's platform and drops;
//   tick 1200 port 1 (the stage game's own) put past the blast zone the same way: the native KO and revival;
//   to tick 1900.
// Each tick the camera the app draws for that stage game is stepped as the app steps it (matchcam.h for Melee, Brawl, Smash 4 and
// Ultimate; ssb64cam.h's framing through camera.h's damping for SSB64) and every
// fighter is projected through it (a 16:9 window). Checks, native and foreign fighters alike:
//   - a fighter in play (its game doesn't have it dead, inside the blast zone; reviving ones too) and inside the stage's camera
//     range, steadily for GRACE ticks (the cameras ease toward a fighter that was put elsewhere or revived), is in view;
//   - a KO'd fighter is in view again within GRACE + 60 ticks of its revival starting (the old bug: the camera kept to the
//     native fighter after a foreign one's KO);
//   - on the stage games whose cameras keep a KO'd fighter's subject (Melee, Brawl, Smash 4, Ultimate), the place it was lost stays in
//     view for KO_HOLD ticks after the KO.
// Each failure prints one line (-v: the first ticks out of view); --host GAME runs one stage game; --cam-csv DIR writes each
// host's ticks (the fighters' places and their points in the view) for plots.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gamedata.h"
#include "xgamesim_hits.h"

#ifdef XGAMESIM_CAMERA
#include "assetcache.h"
#include "camera.h"
#include "debug_world.h"
#include "matchcam.h"
#include "sm_split.h"
#include "ssb64cam.h"

#define CAM_TICKS 1900
#define GRACE 90           // ticks in play before a fighter must be in view
#define KO_HOLD 40         // ticks from a KO its place stays framed (the hosts that keep a KO subject)
#define NPORT 4
#define FB_W 1920u
#define FB_H 1080u

static const char *const kHostStage[SM_GAME_COUNT] = { NULL, "ssb64:pupupu", "melee:last", "brawl:FINAL", "sm4sh:End_f", "ultimate:fd" };
static const char *const kMario[SM_GAME_COUNT] = { NULL, "ssb64:mario", "melee:mario", "brawl:mario", "sm4sh:mario", "ultimate:mario" };
static const char *const kGameName[SM_GAME_COUNT] = { "?", "ssb64", "melee", "brawl", "sm4sh", "ultimate" };

static Sim s_sim;

static Entity *leader(World *w, s32 port)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if (e->kind == SM_KIND_FIGHTER && e->fighter.port == port && e->fighter.role == SM_BODY_LEADER) return e;
    }
    return NULL;
}

static u8 klass_of(const World *w, const Entity *e)
{
    const GameModule *g = entity_game(w, e);
    return g && g->split && g->split->klass ? g->split->klass(w, e) : SM_SC_COUNT;
}

// The stage's floors' extent (stage units) and their highest top.
static void floor_extent(const World *w, f32 *l, f32 *r, f32 *top)
{
    const Stage *st = world_stage(w);
    *l = 1e9F, *r = -1e9F, *top = -1e9F;
    for (s32 i = 0; i < stage_nlines_own(st); i++) {
        if (st->lines[i].kind != SM_LINE_FLOOR) continue;
        Vec2 a = stage_line_p0(st, i), b = stage_line_p1(st, i);
        *l = fminf(*l, fminf(a.x, b.x)), *r = fmaxf(*r, fmaxf(a.x, b.x));
        *top = fmaxf(*top, fmaxf(a.y, b.y));
    }
}

// Put port's fighter at (x, y) stage units (its own game's units for the place).
static bool place(World *w, s32 port, f32 x, f32 y, s32 facing)
{
    Entity *e = leader(w, port);
    if (!e) return false;
    const f32 k = sm_units_to_stage(world_assets(w), e->game, w->rules.xg_size);
    return sim_place_body(&s_sim, e, x / k, y / k, facing);
}

typedef struct HostCam {
    s32 game;
    MatchCam mc;
    Camera cam;
    CameraParams params;
} HostCam;

// The view this tick: a projection of canonical points to the window's -1..1 (ndc), as the app draws it.
typedef struct View {
    bool persp;
    f32 vp[16];        // persp: canonical -> clip
    Vec2 cc, ch;       // ortho: the view's centre and half extents (canonical)
} View;

static Vec2 project(const View *v, Vec2 p)
{
    if (!v->persp) return (Vec2){ (p.x - v->cc.x) / v->ch.x, (p.y - v->cc.y) / v->ch.y };
    const f32 *m = v->vp;
    f32 x = m[0] * p.x + m[4] * p.y + m[12], y = m[1] * p.x + m[5] * p.y + m[13], cw = m[3] * p.x + m[7] * p.y + m[15];
    if (cw <= 1e-6F) return (Vec2){ 9.0F, 9.0F };
    return (Vec2){ x / cw, y / cw };
}

// Step the host's camera from the World as the app does (main.c: matchcam_tick per displayed tick, a Smash 4 stage's folder given
// first; the SSB64 framing damped at 1/60 s a tick) and give the view.
static void cam_step(HostCam *h, const World *w, View *v)
{
    const MatchAssets *as = world_assets(w);
    const Stage *st = world_stage(w);
    const f32 sc = sm_game_scale(as, as->stage_game, w->rules.xg_size);
    memset(v, 0, sizeof *v);
    if (matchcam_tick(&h->mc, w)) {
        CameraPersp cp;
        memset(&cp, 0, sizeof cp);
        matchcam_view(&h->mc, 1.0F, &cp.eye, &cp.at, &cp.fovy_deg);
        f32 view[16], proj[16];
        camera_persp_matrices(&cp, (f32)FB_W / (f32)FB_H, sc, view, proj, v->vp);
        v->persp = true;
        return;
    }
    CameraBox t[SM_MAX_ENTITIES];
    s32 n = debug_camera_targets(w, NULL, 1.0F, t, SM_MAX_ENTITIES - 1);
    const StageRect *sb = &st->bounds;
    t[n++] = (CameraBox){ sb->left * sc, sb->right * sc, sb->bottom * sc, sb->top * sc };
    CameraBox lim = debug_camera_limit(st, sc);
    Vec2 c, hh;
    if (ssb64cam_box(w, NULL, 1.0F, &c, &hh)) {
        camera_fit_limit(lim, &c, &hh);
        camera_update_box(&h->cam, &h->params, c, hh, 1.0F / 60.0F);
    } else {
        camera_update(&h->cam, &h->params, t, n, lim, 1.0F / 60.0F);
    }
    camera_view(&h->cam, FB_W, FB_H, &v->cc, &v->ch);
}

typedef struct PortTrack {
    s32 run;            // ticks in play (and steady) so far
    Vec2 last;          // last tick's place (stage units)
    bool was_dead;
    s32 revive_tick;    // the tick its revival started (-1: none pending)
    s32 back_after;     // ticks from the revival's start to in view again (-1: not yet)
    s32 kos;
    s32 out_ticks;      // ticks it should have been in view and wasn't
    s32 first_out;
    f32 worst;          // the largest |ndc| it had while it had to be in view
    Vec2 lost;          // its last place in play (stage units): where a KO left it
    s32 ko_tick;        // the tick its last KO started (-1: none)
    s32 ko_out;         // ticks of the KO hold it wasn't in view
} PortTrack;

static int run_host(s32 host, GameDataPaths *gp, const char *csv_dir, bool verbose)
{
    (void)gp;
    // the fighters: the host's Mario, then three of the other games' (the one left out turns with the host)
    s32 games[NPORT], kinds[NPORT], np = 0;
    if (!xgamesim_fighter(kMario[host], &games[np], &kinds[np])) return 1;
    np++;
    for (s32 g = 1; g < SM_GAME_COUNT && np < NPORT; g++) {
        s32 other = (host + g - 1) % (SM_GAME_COUNT - 1) + 1;   // host+1, host+2, ... wrapping over 1..5
        if (other == host) continue;
        if (!xgamesim_fighter(kMario[other], &games[np], &kinds[np])) return 1;
        np++;
    }
    MatchKey key;
    memset(&key, 0, sizeof key);
    if (!xgamesim_stage(kHostStage[host], &key.stage_game, &key.stage)) return 1;
    for (s32 i = 0; i < MATCH_KEY_CHARS; i++) key.kinds[i] = -1;
    for (s32 i = 0; i < np; i++) key.games[key.nchars] = games[i], key.kinds[key.nchars++] = kinds[i];
    char err[256];
    u64 hash = 0;
    double ms = 0;
    MatchAssets *a = asset_cache_build_detached(&key, &hash, &ms, err, sizeof err);
    if (!a) {
        printf("camera: %s: no assets (%s)\n", kGameName[host], err);
        return 1;
    }
    sim_init(&s_sim, a, 1, SM_MAX_ENTITIES);
    SimSlot slots[NPORT];
    for (s32 i = 0; i < np; i++) slots[i] = (SimSlot){ (CharId)asset_char_for(a, games[i], kinds[i]), i };
    if (!sim_start_match(&s_sim, slots, np)) {
        printf("camera: %s: the match didn't start\n", kGameName[host]);
        return 1;
    }
    sim_rules_enable(&s_sim, 4);
    World *w = &s_sim.world;
    static HostCam h;
    memset(&h, 0, sizeof h);
    h.game = host;
    matchcam_reset(&h.mc);
    if (host == SM_GAME_SM4SH) matchcam_sm4sh_stage(&h.mc, strchr(kHostStage[host], ':') + 1);   // (as main.c: the stage's folder)
    h.params = camera_default_params();
    FILE *csv = NULL;
    if (csv_dir) {
        char path[512];
        snprintf(path, sizeof path, "%s/cam_%s.csv", csv_dir, kGameName[host]);
        csv = fopen(path, "w");
        if (csv) fprintf(csv, "tick,persp,l,r,b,t,p,game,x,y,klass,in_play,must,ndcx,ndcy\n");
    }
    const Stage *st = world_stage(w);
    const f32 sc = sm_game_scale(a, a->stage_game, w->rules.xg_size);
    f32 fl, fr, ftop;
    floor_extent(w, &fl, &fr, &ftop);
    PortTrack tr[NPORT];
    for (s32 p = 0; p < NPORT; p++) tr[p] = (PortTrack){ .revive_tick = -1, .back_after = -1, .first_out = -1, .ko_tick = -1 };
    // the games whose cameras keep a KO'd fighter's subject where it was lost until its revival (Melee's dead states' empty cam_cb,
    // Brawl's, Smash 4's and Ultimate's KO subjects); SSB64's framing drops it at once
    const bool ko_hold = host == SM_GAME_MELEE || host == SM_GAME_BRAWL || host == SM_GAME_SM4SH || host == SM_GAME_ULTIMATE;
    printf("camera: %s stage %s: %s(native)", kGameName[host], kHostStage[host], kMario[host]);
    for (s32 i = 1; i < np; i++) printf(" %s", kMario[games[i]]);
    printf("\n");
    int bad = 0;
    const SmPad idle[NPORT] = { { 0 } };
    for (s32 t = 0; t < CAM_TICKS; t++) {
        // the script's places, between ticks
        const f32 w_ = fr - fl, up = 10.0F / sc;   // (10 canonical units above the floors)
        bool placed[NPORT] = { false };
        if (t == 60) {
            const f32 fx[NPORT] = { 0.08F, 0.92F, 0.5F, 0.25F };
            for (s32 p = 0; p < np; p++) placed[p] = place(w, p, fl + w_ * fx[p], ftop + up, p == 1 ? -1 : 1);
        }
        if (t == 240 && np > 3) placed[3] = place(w, 3, fr + 0.35F * (st->blast.right - fr), ftop + 25.0F / sc, 1);
        if (t == 600) placed[1] = place(w, 1, st->blast.right + 20.0F / sc, ftop + up, 1);
        if (t == 1200) placed[0] = place(w, 0, st->blast.left - 20.0F / sc, ftop + up, -1);
        for (s32 p = 0; p < np; p++)
            if (placed[p]) tr[p].run = 0;
        sim_step_pads(&s_sim, idle, np);
        View v;
        cam_step(&h, w, &v);
        if (csv && !v.persp) {   // (the orthographic view's box; a perspective one's fighters have their ndc below)
            const Vec2 c0 = v.cc, c1 = v.ch;
            fprintf(csv, "%d,%d,%.2f,%.2f,%.2f,%.2f,-1,,,,,,,,\n", (int)t, (int)v.persp, (double)(c0.x - c1.x), (double)(c0.x + c1.x), (double)(c0.y - c1.y),
                    (double)(c0.y + c1.y));
        }
        for (s32 p = 0; p < np; p++) {
            Entity *e = leader(w, p);
            PortTrack *k = &tr[p];
            if (!e) {
                k->run = 0;
                continue;
            }
            const f32 ku = sm_units_to_stage(a, e->game, w->rules.xg_size);
            const Diamond *d = &e->coll.diamond;
            Vec2 sp = { e->posture.pos.x * ku, (e->posture.pos.y + 0.5F * (d->top + d->bottom)) * ku };   // stage units, the body's middle
            const u8 c = klass_of(w, e);
            const bool dead = c == SM_SC_DEAD;
            const bool in_blast = sp.x >= st->blast.left && sp.x <= st->blast.right && sp.y >= st->blast.bottom && sp.y <= st->blast.top;
            const bool in_cam = sp.x >= st->camera.left && sp.x <= st->camera.right && sp.y >= st->camera.bottom && sp.y <= st->camera.top;
            const bool in_play = !dead && in_blast;
            if (dead && !k->was_dead) k->kos++, k->revive_tick = -1, k->back_after = -1, k->ko_tick = t;
            if (!dead && k->was_dead) k->revive_tick = t;   // (out of its dead states: the revival)
            k->was_dead = dead;
            // a jump of the place (put elsewhere, revived) restarts the count
            const f32 jump = fabsf(sp.x - k->last.x) + fabsf(sp.y - k->last.y);
            if (!in_play || jump * sc > 40.0F) k->run = 0;
            else k->run++;
            k->last = sp;
            if (in_play) k->lost = sp;
            // the KO hold: for KO_HOLD ticks from the KO the place it was lost (inside the camera's range) stays in view, as the host
            // keeps its own fighters' (the KO's effects play there)
            if (ko_hold && k->ko_tick >= 0 && t - k->ko_tick < KO_HOLD && dead) {
                Vec2 q = { fminf(fmaxf(k->lost.x, st->camera.left), st->camera.right), fminf(fmaxf(k->lost.y, st->camera.bottom), st->camera.top) };
                Vec2 nq = project(&v, (Vec2){ q.x * sc, q.y * sc });
                if (fabsf(nq.x) > 1.02F || fabsf(nq.y) > 1.02F) {
                    if (verbose && !k->ko_out) printf("camera: %s: p%d %s's KO place (%.1f, %.1f) out of view %d ticks after the KO: ndc (%.2f, %.2f)\n", kGameName[host], (int)p + 1,
                                                      kGameName[e->game], (double)q.x, (double)q.y, (int)(t - k->ko_tick), (double)nq.x, (double)nq.y);
                    k->ko_out++;
                }
            }
            const Vec2 n = project(&v, (Vec2){ sp.x * sc, sp.y * sc });
            const bool in_view = fabsf(n.x) <= 1.0F && fabsf(n.y) <= 1.0F;
            if (k->revive_tick >= 0 && k->back_after < 0 && in_view) k->back_after = t - k->revive_tick;
            const bool must = in_play && in_cam && k->run >= GRACE;
            if (csv)
                fprintf(csv, "%d,%d,,,,,%d,%s,%.2f,%.2f,%d,%d,%d,%.3f,%.3f\n", (int)t, (int)v.persp, (int)p, kGameName[e->game], (double)(sp.x * sc), (double)(sp.y * sc),
                        (int)c, (int)in_play, (int)must, (double)n.x, (double)n.y);
            if (!must) continue;
            const f32 m = fmaxf(fabsf(n.x), fabsf(n.y));
            if (m > k->worst) k->worst = m;
            if (!in_view) {
                if (k->out_ticks == 0) k->first_out = t;
                k->out_ticks++;
                if (verbose && k->out_ticks <= 3)
                    printf("camera: %s: p%d %s out of view at tick %d: (%.1f, %.1f) ndc (%.2f, %.2f) class %d\n", kGameName[host], (int)p + 1, kGameName[e->game], (int)t,
                           (double)sp.x, (double)sp.y, (double)n.x, (double)n.y, (int)c);
            }
        }
    }
    if (csv) fclose(csv);
    for (s32 p = 0; p < np; p++) {
        const PortTrack *k = &tr[p];
        const bool native = games[p] == host;
        printf("camera: %s: p%d %-8s %s kos %d, revived in view after %d ticks, worst |ndc| %.2f, out of view %d ticks", kGameName[host], (int)p + 1, kGameName[games[p]],
               native ? "native " : "foreign", (int)k->kos, (int)k->back_after, (double)k->worst, (int)k->out_ticks);
        if (k->out_ticks) printf(" (from tick %d)", (int)k->first_out);
        if (ko_hold && k->kos) printf(", KO place out of view %d of the first %d ticks", (int)k->ko_out, KO_HOLD);
        // a KO'd fighter that revived must be framed again within the grace (the old bug: the camera kept to the native fighter)
        const bool late = k->kos > 0 && (k->back_after < 0 || k->back_after > GRACE + 60);
        const bool fail = k->out_ticks || late || k->ko_out;
        printf("%s\n", fail ? "  FAIL" : "");
        if (fail) bad++;
    }
    match_assets_free(a);
    free(a);
    return bad;
}

int xgamesim_cam_main(int argc, char **argv, GameDataPaths *gp)
{
    const char *csv_dir = NULL, *only = NULL;
    bool verbose = false;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--cam-csv") && i + 1 < argc) csv_dir = argv[++i];
        else if (!strcmp(argv[i], "--host") && i + 1 < argc) only = argv[++i];
        else if (!strcmp(argv[i], "-v")) verbose = true;
    }
    u32 every = 0;
    for (s32 g = 1; g < SM_GAME_COUNT; g++) every |= 1u << xgamesim_mgame(g);
    if ((gamedata_open(gp, every) & every) != every) {
        fprintf(stderr, "xgamesim: SKIP (the camera check needs every game's data)\n");
        return 77;
    }
    int bad = 0;
    for (s32 g = 1; g < SM_GAME_COUNT; g++) {
        if (only && strcmp(only, kGameName[g])) continue;
        bad += run_host(g, gp, csv_dir, verbose);
        fflush(stdout);
    }
    printf("camera: %s\n", bad ? "FAIL" : "pass");
    return bad ? 1 : 0;
}
#else
int xgamesim_cam_main(int argc, char **argv, GameDataPaths *gp)
{
    (void)argc, (void)argv, (void)gp;
    fprintf(stderr, "xgamesim: SKIP (--camera needs the frontend build: SM_FRONTEND)\n");
    return 77;
}
#endif
