// frontend_audio — sound under rollback through the real session: a Melee match (Fox against Fox on
// Final Destination) whose FSession feeds the audio layer's event queue (FSessionPresent -> au_fx)
// and Melee's adapter (melee_audio.c) on a headless mixer, as the app wires them (app/audio.c).
//
//   frontend_audio [--iso melee.iso]      (SKIPs, and passes, without the disc)
//
// Script: the match starts and both Foxes land. Then:
//   1. a mispredicted jump: P1's X is predicted at tick T (the jump's sound, id 74, starts: its
//      script plays it a few ticks into the jumpsquat), but the real input had none: the session
//      restores T and resimulates without it. The sound is cancelled (once), its voice fades out in
//      2 ms, and it never plays again;
//   2. negative control: a jump that was predicted right. A rollback to its tick (another input
//      arriving late) re-emits the same events: the jump's sound plays exactly once, is never
//      cancelled, and its voice plays on;
//   3. the sounds of a plain run (landing, the jump, footsteps and the stops of each state change)
//      reach the adapter, and every one of them becomes final once confirmed.
// The session's bytes don't depend on any of it: a second session without the hooks steps to the
// same checksum.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "au_fx.h"
#include "au_mix.h"
#include "fsession.h"
#include "gamedata.h"
#include "melee_audio.h"
#include "melee_game.h"
#include "melee_sound.h"
#include "melee_stage.h"

static Manifest s_manifest;
static SessionContent s_content;
static AssetCache s_cache;
static FSession s_run, s_bare;
static FxQueue s_fx;
static AuMixer s_mix;
static AuGame s_game;
static f32 s_buf[AU_RATE / 60 * 2 * 4];
static int s_fail;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); s_fail++; } } while (0)

// The adapter under a counter: spawns and cancels of the jump sound (id 74) by tick.
static int s_jump_spawn[4096], s_jump_cancel[4096];
static int s_spawned, s_finals;
static bool is_jump(const FxInst *fi) { return fi->ev.kind == MELEE_EV_SFX && fi->ev.args[MSFX_ID] == 74; }
static bool w_want(void *u, const SimEvent *ev) { (void)u; return s_game.want(s_game.self, ev); }
static void w_spawn(void *u, FxInst *fi)
{
    (void)u;
    s_spawned++;
    if (is_jump(fi) && fi->tick < 4096) s_jump_spawn[fi->tick]++;
    s_game.spawn(s_game.self, fi);
}
static void w_cancel(void *u, FxInst *fi)
{
    (void)u;
    if (is_jump(fi) && fi->tick < 4096) s_jump_cancel[fi->tick]++;
    s_game.cancel(s_game.self, fi);
}
static void w_final(void *u, FxInst *fi)
{
    (void)u;
    s_finals++;
    s_game.final(s_game.self, fi);
}

// FSessionPresent -> the queue
static void hk_begin(void *u, u64 t) { fx_step_begin(u, t); }
static void hk_event(void *u, const SimEvent *ev) { fx_event(u, ev); }
static void hk_end(void *u, u64 t) { fx_step_end(u, t); }
static void hk_loaded(void *u, u64 next) { fx_rollback(u, next); }

static const MatchAssets *get_assets(void *user, const MatchKey *k)
{
    AssetEntry *e = asset_cache_get((AssetCache *)user, k, false);
    return e ? e->assets : NULL;
}

static void step(FSession *s, u32 p1_buttons)
{
    PadFrame in[SESSION_MAX_PLAYERS];
    memset(in, 0, sizeof in);
    in[0].buttons = (u16)p1_buttons;
    MatchKey k;
    if (fsession_pending_key(s, &k)) asset_cache_get(&s_cache, &k, true);
    fsession_step(s, in);
}

// Render one tick's worth of audio (the adapter's scripts run on the mixer's AX frame).
static f32 render_tick(void)
{
    u32 n = AU_RATE / 60;
    au_mix_render(&s_mix, s_buf, n);
    f32 peak = 0.0F;
    for (u32 i = 0; i < 2 * n; i++) peak = s_buf[i] > peak ? s_buf[i] : -s_buf[i] > peak ? -s_buf[i] : peak;
    return peak;
}

int main(int argc, char **argv)
{
    GameDataPaths paths = { { 0 } };
    for (int i = 1; i < argc; i++) gamedata_arg(&paths, argc, argv, &i);
    u32 games = gamedata_open(&paths, 1u << MGAME_MELEE);
    if (!(games & (1u << MGAME_MELEE))) {
        printf("SKIP: no Melee disc\n");
        return 0;
    }
    char err[256];
    if (manifest_load(&s_manifest, SM_SOURCE_DIR "/data/fighters.toml", err, sizeof err) ||
        session_content_load(&s_content, &s_manifest, games, err, sizeof err)) {
        printf("FAIL: content: %s\n", err);
        return 1;
    }
    asset_cache_init(&s_cache, true);
    FSessionAssets fa = { get_assets, &s_cache };
    fsession_init(&s_run, &s_content, fa, 777);
    fsession_init(&s_bare, &s_content, fa, 777);
    // the --quick match: two Foxes on Melee's default stage (Final Destination)
    s32 g = MGAME_MELEE, cell = session_cell_find_in(&s_content, "fox", g);
    FSession *both[2] = { &s_run, &s_bare };
    for (int k = 0; k < 2; k++) {
        MenuState *m = &both[k]->st.menus;
        for (s32 i = 0; i < 2; i++) m->active[i] = m->ready[i] = 1, m->pick[i] = (s16)cell, m->game[i] = (u8)g;
        m->stage = (s16)s_content.default_stage[g];
        MatchDesc d = fsession_desc_from_menus(both[k]);
        fsession_start_loading(both[k], &d);
    }
    // the audio, wired as app/audio.c does
    au_mix_init(&s_mix);
    MeleeAudioSetup st = { melee_stage_name(s_content.stages[s_run.st.desc.stage].gkind), { -1, -1, -1, -1, -1, -1, -1, -1 }, 0 };
    for (s32 p = 0; p < 2; p++) st.fighter_kinds[st.nfighters++] = s_run.st.desc.slot[p].kind;
    MeleeAudio *ma = melee_audio_create(&s_mix, &st);
    CHECK(ma != NULL, "the Melee adapter");
    if (!ma) return 1;
    s_game = melee_audio_game(ma);
    FxHooks h = { NULL, w_want, w_spawn, w_cancel, w_final, NULL };
    fx_init(&s_fx, &h);
    s_run.present[FSESSION_PRESENT_AUDIO] = (FSessionPresent){ &s_fx, hk_begin, hk_event, hk_end, hk_loaded , NULL};

    size_t n = fsession_state_size();
    u8 *snap = malloc(n), *snap2 = malloc(n);
    // into the match, and 60 ticks for the Foxes to land
    while (s_run.st.phase != SESSION_MATCH && s_run.st.tick < 400) step(&s_run, 0), step(&s_bare, 0), render_tick();
    CHECK(s_run.st.phase == SESSION_MATCH, "the match started (tick %llu)", (unsigned long long)s_run.st.tick);
    for (int i = 0; i < 60; i++) step(&s_run, 0), step(&s_bare, 0), render_tick(), fx_finalize(&s_fx, s_run.st.tick);
    // wait for control (the match's GO: the sim ignores input before it); a jump every 40 ticks
    // until one sounds, to find where input starts to count (a plain, confirmed run)
    u64 go = 0;
    for (int tries = 0; tries < 12 && !go; tries++) {
        fsession_save(&s_run, snap);
        u64 t = s_run.st.tick;
        for (int i = 0; i < 40; i++) {
            step(&s_run, i == 0 ? PAD_X : 0);
            step(&s_bare, i == 0 ? PAD_X : 0);
            render_tick();
            fx_finalize(&s_fx, s_run.st.tick);
        }
        for (u64 k = t; k < t + 40 && k < 4096; k++)
            if (s_jump_spawn[k]) go = t;
    }
    CHECK(go != 0, "a jump sounds once the match lets input through");
    int plain_spawned = s_spawned;
    CHECK(plain_spawned > 5, "the plain run's sounds reached the adapter: %d", plain_spawned);
    CHECK(s_finals > 0, "and became final: %d", s_finals);
    for (int i = 0; i < 60; i++) step(&s_run, 0), step(&s_bare, 0), render_tick(), fx_finalize(&s_fx, s_run.st.tick);

    // 1. a mispredicted jump at T: X predicted, the truth has none
    u64 T = s_run.st.tick;
    fsession_save(&s_run, snap);
    for (int i = 0; i < 8; i++) step(&s_run, i == 0 ? PAD_X : 0), render_tick();   // predicted: no finalize
    u64 jt = 0;
    for (u64 k = T; k < T + 8; k++)
        if (s_jump_spawn[k]) jt = k;
    CHECK(jt != 0, "the predicted jump's sound started");
    s32 sounding_before = 0;
    for (u32 i = 0; i < AU_MAX_VOICES; i++) sounding_before += s_mix.v[i].active && !s_mix.v[i].releasing;
    fsession_load(&s_run, snap);   // the rollback: the truth arrived
    for (int i = 0; i < 8; i++) {
        step(&s_run, 0);
        step(&s_bare, 0);
    }
    CHECK(jt && s_jump_cancel[jt] == 1, "the mispredicted jump sound was cancelled once: %d", jt ? s_jump_cancel[jt] : -1);
    CHECK(jt && s_jump_spawn[jt] == 1, "and not played again: %d", jt ? s_jump_spawn[jt] : -1);
    // its voice fades within 2 ms: after 3 ms of audio the cancelled voices are gone
    s32 releasing = 0;
    for (u32 i = 0; i < AU_MAX_VOICES; i++) releasing += s_mix.v[i].active && s_mix.v[i].releasing;
    au_mix_render(&s_mix, s_buf, AU_RATE * 3 / 1000);
    s32 left = 0;
    for (u32 i = 0; i < AU_MAX_VOICES; i++) left += s_mix.v[i].active && s_mix.v[i].releasing && s_mix.v[i].env > 0.0F;
    CHECK(sounding_before > 0 && releasing > 0, "the cancel faded voices out (%d of %d)", releasing, sounding_before);
    CHECK(left == 0, "silent 3 ms after the cancel: %d still fading", left);
    for (int i = 0; i < 20; i++) render_tick(), fx_finalize(&s_fx, s_run.st.tick);

    // 2. negative control: a jump predicted right; a rollback to its tick re-emits the same events
    for (int i = 0; i < 40; i++) step(&s_run, 0), step(&s_bare, 0), render_tick(), fx_finalize(&s_fx, s_run.st.tick);
    u64 T2 = s_run.st.tick;
    fsession_save(&s_run, snap2);
    for (int i = 0; i < 8; i++) step(&s_run, i == 0 ? PAD_X : 0), render_tick();
    u64 jt2 = 0;
    for (u64 k = T2; k < T2 + 8; k++)
        if (s_jump_spawn[k]) jt2 = k;
    CHECK(jt2 != 0, "the jump's sound started");
    u64 again = s_fx.confirmed_again;
    fsession_load(&s_run, snap2);
    for (int i = 0; i < 8; i++) {
        step(&s_run, i == 0 ? PAD_X : 0);
        step(&s_bare, i == 0 ? PAD_X : 0);
    }
    CHECK(jt2 && s_jump_spawn[jt2] == 1, "the confirmed jump sound played exactly once: %d", jt2 ? s_jump_spawn[jt2] : -1);
    CHECK(jt2 && s_jump_cancel[jt2] == 0, "and was never cancelled: %d", jt2 ? s_jump_cancel[jt2] : -1);
    CHECK(s_fx.confirmed_again > again, "the resim re-confirmed its events (%llu -> %llu)", (unsigned long long)again,
          (unsigned long long)s_fx.confirmed_again);
    s32 sounding = 0;
    for (int i = 0; i < 3; i++) render_tick();
    for (u32 i = 0; i < AU_MAX_VOICES; i++) sounding += s_mix.v[i].active && !s_mix.v[i].releasing && s_mix.v[i].env > 0.5F;
    CHECK(sounding >= 1, "its voice plays on: %d voices", sounding);
    fx_finalize(&s_fx, s_run.st.tick);

    // the hooks changed nothing: the bare session (no audio) is at the same bytes
    CHECK(s_run.st.tick == s_bare.st.tick, "ticks %llu / %llu", (unsigned long long)s_run.st.tick, (unsigned long long)s_bare.st.tick);
    CHECK(fsession_checksum(&s_run) == fsession_checksum(&s_bare), "the audio hooks don't change the session");
    printf("frontend_audio: %d events spawned, %llu cancelled, %d final; mispredicted jump at %llu, confirmed one at %llu\n",
           s_spawned, (unsigned long long)s_fx.cancelled, s_finals, (unsigned long long)jt, (unsigned long long)jt2);
    melee_audio_destroy(ma);
    free(snap);
    free(snap2);
    if (s_fail) {
        printf("frontend_audio: %d failure(s)\n", s_fail);
        return 1;
    }
    printf("frontend_audio: ok\n");
    return 0;
}
