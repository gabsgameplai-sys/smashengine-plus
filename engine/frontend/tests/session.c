// frontend_session — the synced session drives the character select through LOADING into a
// match, and a restore-and-resim reproduces the plain run byte for byte (FRONTEND §3.3, slosh's
// resim rule), through the same save/load/checksum a netplay session uses.
//
//   frontend_session [--rom smash_64.z64]
//
// Script: P1 and P2 join, P2 walks its cursor off Mario and back, both lock Mario, P1 starts; on the
// stage select both lock the stage their cursors open on (Dream Land); the session loads (the driver builds the match's assets outside the tick); then both fighters
// run, jump and fast-fall on Dream Land. Checks:
//   1. START latches the fighters and opens the stage select on its tick; the last lock enters
//      LOADING; the match binds FSESSION_LOAD_TICKS later, with two SSB64 Marios on Dream Land;
//   2. at every tick a restore of tick t-K (fsession_load of fsession_save's bytes) followed by a
//      resim gives the same snapshot bytes, the same fsession_checksum, the same sim_checksum and
//      the same synced draw list as the plain run;
//   3. negative control: a resim with one flipped input bit diverges;
//   4. the driver's gate: with the assets withheld, fsession_can_enter_match says hold on the
//      binding tick.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fsession.h"
#include "ssb64_rom.h"
#include "ssb64_stage.h"
#include "sm_imagepath.h"

#define TICKS 460
#define K 7
#define START_T 60
#define LOAD_T (START_T + 4)                      // both stage picks locked
#define MATCH_T (LOAD_T + FSESSION_LOAD_TICKS)    // first tick simulated as a match

static Manifest s_manifest;
static SessionContent s_content;
static AssetCache s_cache;
static FSession s_run, s_tmp;
static u8 *s_ring[K + 1];
static u8 *s_a, *s_b;
static UiDrawList s_dl;

static const MatchAssets *get_assets(void *user, const MatchKey *k)
{
    AssetEntry *e = asset_cache_get((AssetCache *)user, k, false);
    return e ? e->assets : NULL;
}

// What a driver does between ticks: make the pending match's assets present.
static void prepare(const FSession *s)
{
    MatchKey k;
    if (fsession_pending_key(s, &k)) asset_cache_get(&s_cache, &k, true);
}

static PadFrame script(s32 t, s32 port)
{
    PadFrame p;
    memset(&p, 0, sizeof p);
    s32 m = t - MATCH_T; // match time
    if (port == 0) {
        if (t == 2) p.buttons = PAD_A;                  // join
        if (t == 10) p.buttons = PAD_A;                 // lock Mario
        if (t == START_T) p.buttons = PAD_START;        // start
        if (t == START_T + 2) p.buttons = PAD_A;        // lock the stage select's first pick
        if (m > 20 && m < 80) p.sx = 127;               // dash / run right
        if (m >= 90 && m < 93) p.buttons = PAD_X;       // jump
        if (m >= 115 && m < 120) p.sy = -127;           // fast-fall
        if (m > 170 && m < 240) p.sx = -60;             // walk left
    } else if (port == 1) {
        if (t == 4) p.buttons = PAD_START;              // join
        if (t >= 12 && t < 22) p.sx = 127;              // cursor right, off Mario
        if (t >= 30 && t < 40) p.sx = -127;             // and back
        if (t == 45) p.buttons = PAD_A;                 // lock
        if (t == START_T + 4) p.buttons = PAD_A;        // lock the same stage
        if (m > 30 && m < 140) p.sx = -127;
        if (m == 60 || m == 100) p.buttons = PAD_CUP;   // jumps
    }
    return p;
}

static void inputs(s32 t, PadFrame *in, s32 flip_tick)
{
    for (s32 i = 0; i < SESSION_MAX_PLAYERS; i++) in[i] = script(t, i);
    if (t == flip_tick) in[0].sx = (s8)(in[0].sx ^ 0x80);   // (the sign bit, 127 -> -1: with P1 starting turned toward P2 (SSB64's rule) bit 6 made no difference)
}

static void step(FSession *s, s32 t, s32 flip)
{
    PadFrame in[SESSION_MAX_PLAYERS];
    inputs(t, in, flip);
    prepare(s);
    fsession_step(s, in);
}

int main(int argc, char **argv)
{
    const char *rom = SM_IMAGE_SSB64();
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--rom") && i + 1 < argc) rom = argv[++i];
    char err[256];
    if (ssb64_rom_open(rom, err, sizeof err)) {
        printf("SKIP: %s\n", err);
        return 0;
    }
    if (manifest_load(&s_manifest, SM_SOURCE_DIR "/data/fighters.toml", err, sizeof err)) printf("(no manifest: %s)\n", err);
    if (session_content_load_ssb64(&s_content, &s_manifest, err, sizeof err)) {
        printf("FAIL: %s\n", err);
        return 1;
    }
    asset_cache_init(&s_cache, true);
    FSessionAssets fa = { get_assets, &s_cache };
    size_t n = fsession_state_size();
    for (s32 i = 0; i <= K; i++) s_ring[i] = malloc(n);
    s_a = malloc(n);
    s_b = malloc(n);

    int fails = 0, resim_bad = 0;
    s_content.flags |= SESSION_CONTENT_NO_COUNTDOWN;   // (scripted tick by tick from the match's first)
    fsession_init(&s_run, &s_content, fa, 1234);
    fsession_init(&s_tmp, &s_content, fa, 1234);
    s32 stage_tick = -1, loading_tick = -1, match_tick = -1, match_n = 0, compared_sim = 0;
    Vec3 p1_start = { 0 };
    for (s32 t = 0; t < TICKS; t++) {
        fsession_save(&s_run, s_ring[t % (K + 1)]); // state before tick t
        step(&s_run, t, -1);
        s_dl = s_run.dl;
        if (stage_tick < 0 && s_run.st.phase == SESSION_STAGE) stage_tick = t;
        if (loading_tick < 0 && s_run.st.phase == SESSION_LOADING) loading_tick = t;
        if (match_tick < 0 && s_run.st.phase == SESSION_MATCH) {
            match_tick = t;
            match_n = s_run.sim.world.nentities;
            p1_start = s_run.sim.world.entities[0].posture.pos;
        }
        // 2. restore the state before tick t+1-K into a second session, resim through t, compare.
        s32 u0 = t + 1 - K;
        if (u0 >= 0) {
            fsession_load(&s_tmp, s_ring[u0 % (K + 1)]);
            for (s32 u = u0; u <= t; u++) step(&s_tmp, u, -1);
            fsession_save(&s_run, s_a);
            fsession_save(&s_tmp, s_b);
            bool same = !memcmp(s_a, s_b, n) && fsession_checksum(&s_run) == fsession_checksum(&s_tmp) &&
                        !memcmp(&s_tmp.dl, &s_dl, sizeof s_dl);
            if (s_run.st.phase == SESSION_MATCH) {
                same = same && s_tmp.st.phase == SESSION_MATCH && sim_checksum(&s_run.sim) == sim_checksum(&s_tmp.sim);
                compared_sim++;
            }
            if (!same && resim_bad++ < 3) printf("FAIL: resim %d..%d differs\n", (int)u0, (int)t);
            // 3. negative control: one flipped input bit during the match must show up.
            if (t == MATCH_T + 40) {
                fsession_load(&s_tmp, s_ring[u0 % (K + 1)]);
                for (s32 u = u0; u <= t; u++) step(&s_tmp, u, MATCH_T + 37);
                if (fsession_checksum(&s_tmp) == fsession_checksum(&s_run) || sim_checksum(&s_tmp.sim) == sim_checksum(&s_run.sim)) {
                    printf("FAIL: negative control: a flipped input did not change the session\n");
                    fails++;
                }
            }
        }
    }
    if (resim_bad) fails++;

    // 1. the handoff
    const MatchAssets *a = s_run.sim.assets;
    bool dream_land = a && a->stage_game == SM_GAME_SSB64 && s_content.stages[s_run.st.desc.stage].gkind == SSB64_GR_PUPUPU;
    if (stage_tick != START_T || loading_tick != LOAD_T || match_tick != MATCH_T || match_n != 2 || !dream_land) {
        printf("FAIL: stage select at tick %d, loading at tick %d, match at tick %d with %d entities\n", (int)stage_tick, (int)loading_tick,
               (int)match_tick, (int)match_n);
        fails++;
    }
    const World *wf = &s_run.sim.world;
    const StateDef *d0 = entity_state(wf, &wf->entities[0]), *d1 = entity_state(wf, &wf->entities[1]);
    printf("loading at tick %d, match at tick %d; end: P1 %s x=%.1f state=%s  P2 %s x=%.1f state=%s\n", (int)loading_tick,
           (int)match_tick, entity_char(wf, &wf->entities[0])->name, (double)wf->entities[0].posture.pos.x, d0 ? d0->name : "?",
           entity_char(wf, &wf->entities[1])->name, (double)wf->entities[1].posture.pos.x, d1 ? d1->name : "?");
    if (wf->entities[0].posture.pos.x == p1_start.x) {
        printf("FAIL: P1 never moved\n");
        fails++;
    }

    // 4. the gate: a session one tick before binding, with an empty asset source, must hold.
    AssetCache empty;
    asset_cache_init(&empty, false);
    FSession *g = calloc(1, sizeof *g);   // (zeroed: fsession_init re-inits, reading the old pose store and live resources)
    fsession_init(g, &s_content, (FSessionAssets){ get_assets, &empty }, 1234);
    MatchDesc d = s_run.st.desc;
    fsession_start_loading(g, &d);
    PadFrame none[SESSION_MAX_PLAYERS];
    memset(none, 0, sizeof none);
    while (g->st.timer > 1) fsession_step(g, none);
    bool held = !fsession_can_enter_match(g);
    MatchKey k;
    fsession_pending_key(g, &k);
    AssetEntry *e = asset_cache_get(&s_cache, &k, false);
    printf("gate: %s without assets; match assets hash %016llx (%u clips, %u scripts)\n", held ? "holds" : "DOES NOT HOLD",
           (unsigned long long)(e ? e->hash : 0), e ? e->assets->nclips - 1 : 0, e ? e->assets->nscripts - 1 : 0);
    if (!held) fails++;
    fsession_free(g);
    free(g);

    printf(fails ? "FAIL\n" : "ok (%d resims of %d ticks, %d with sim_checksum; state %zu B)\n", TICKS - K + 1, K, compared_sim, n);
    for (s32 i = 0; i <= K; i++) free(s_ring[i]);
    free(s_a);
    free(s_b);
    asset_cache_free(&s_cache);
    return fails != 0;
}
