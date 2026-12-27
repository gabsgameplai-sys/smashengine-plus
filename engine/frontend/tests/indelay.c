// frontend_indelay — each player's input delay (SmInputOpts.delay, World.indelay; 2026-12-18) through the Sim API as the frontend
// runs a match (SKIPs a game without its data):
//   1. per game (SSB64, Melee, Brawl, Smash 4, Ultimate): Mario alone on the game's default stage. Right after the start, with
//      delay 6 and A held from the first tick, the fighter's raw input is the neutral pad's for 6 ticks and the held pad's from
//      the 7th. Then, standing, a press of A acts (the fighter's state first differs from a run without the press) exactly N
//      ticks later with delay N (3, 6, 10) than with 0.
//   2. a mixed match: Melee's Mario on port 1 at delay 0 and Ultimate's Mario on port 2 at delay 6 on Melee's default stage,
//      both pressing A on the same tick: port 1 acts on the same tick as with no delay anywhere, port 2 six ticks later.
//   3. rollback: a snapshot taken while port 2's press is still in its delay line, loaded into the same Sim and into a second
//      Sim on the same assets (sim_copy_context), resimulates to the same checksum; without the context (no delay bound) it
//      does not.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "assetcache.h"
#include "fsession.h"
#include "gamedata.h"
#include "manifest.h"

static Manifest s_manifest;
static SessionContent s_content;
static int s_fail;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); s_fail++; } } while (0)

typedef struct Game { s32 mgame; const char *name; } Game;
static const Game kGames[] = {
    { MGAME_SSB64, "SSB64" }, { MGAME_MELEE, "Melee" }, { MGAME_BRAWL, "Brawl" }, { MGAME_SM4SH, "Smash 4" }, { MGAME_ULTIMATE, "Ultimate" },
};

static s32 mario_kind(s32 mgame)
{
    s32 cell = session_cell_find_in(&s_content, "mario", mgame);
    s32 r = cell >= 0 ? s_content.cells[cell].entry[mgame] : -1;
    return r >= 0 && s_content.roster[r].ok ? s_content.roster[r].kind : -1;
}

// The assets of a match of Mario per game in `games` (one per port) on `stage_mgame`'s default stage.
static MatchAssets *assets_for(const s32 *games, s32 n, s32 stage_mgame)
{
    MatchKey k;
    memset(&k, 0, sizeof k);
    s32 si = s_content.default_stage[stage_mgame];
    k.stage_game = fsession_sm_game(stage_mgame);
    k.stage = si >= 0 ? s_content.stages[si].gkind : 0;
    for (s32 i = 0; i < MATCH_KEY_CHARS; i++) k.kinds[i] = -1;
    for (s32 i = 0; i < n; i++) {
        s32 kind = mario_kind(games[i]);
        if (kind < 0) return NULL;
        k.games[k.nchars] = fsession_sm_game(games[i]);
        k.kinds[k.nchars++] = kind;
    }
    char err[256];
    u64 hash;
    double ms;
    MatchAssets *a = asset_cache_build_detached(&k, &hash, &ms, err, sizeof err);
    if (!a) printf("FAIL: assets: %s\n", err), s_fail++;
    return a;
}

// A match on `a`: Mario per port, each port's delay, `idle` neutral ticks after the start.
static void start(Sim *sim, const MatchAssets *a, const s32 *games, const s32 *delay, s32 n, s32 idle)
{
    sim_init(sim, a, 3, SM_MAX_ENTITIES);
    SimSlot slot[2];
    for (s32 i = 0; i < n; i++) slot[i] = (SimSlot){ (CharId)asset_char_for(a, fsession_sm_game(games[i]), mario_kind(games[i])), i };
    sim_start_match(sim, slot, n);
    sim_rules_enable(sim, 99);
    for (s32 i = 0; i < n; i++) {
        SmInputOpts o;
        memset(&o, 0, sizeof o);
        o.delay = (u8)delay[i];
        sim_set_input_opts(sim, i, &o);
    }
    SmPad idle_pads[2];
    memset(idle_pads, 0, sizeof idle_pads);
    for (s32 u = 0; u < idle; u++) sim_step_pads(sim, idle_pads, n);
}

static Entity *port_fighter(Sim *sim, s32 port)
{
    for (s32 i = 0; i < sim->world.nentities; i++) {
        Entity *e = &sim->world.entities[i];
        if (e->kind == SM_KIND_FIGHTER && e->fighter.port == port && e->fighter.role != SM_BODY_PARTNER) return e;
    }
    return NULL;
}

#define RUN 60
#define IDLE 150
// Each port's state id per tick for RUN ticks after the idle, the ports in `press` pressing A on the run's ticks 0 and 1.
static void run_states(Sim *sim, s32 n, u32 press, s32 ids[2][RUN])
{
    for (s32 t = 0; t < RUN; t++) {
        SmPad p[2];
        memset(p, 0, sizeof p);
        for (s32 i = 0; i < n; i++)
            if ((press >> i & 1u) && t < 2) p[i].buttons = SM_PAD_A;
        sim_step_pads(sim, p, n);
        for (s32 i = 0; i < n; i++) {
            Entity *e = port_fighter(sim, i);
            ids[i][t] = e ? e->sm.id : -1;
        }
    }
}

// The first tick the run's state differs from the control's (-1 none).
static s32 first_diff(const s32 *a, const s32 *b)
{
    for (s32 t = 0; t < RUN; t++)
        if (a[t] != b[t]) return t;
    return -1;
}

static Sim s_sim, s_tmp;

static void check_game(const Game *g)
{
    const s32 games[1] = { g->mgame };
    MatchAssets *a = assets_for(games, 1, g->mgame);
    if (!a) {
        printf("SKIP %s: no Mario\n", g->name);
        return;
    }
    // the first ticks: neutral for `delay` ticks, then the pad held from the first
    {
        const s32 d[1] = { 6 };
        start(&s_sim, a, games, d, 1, 0);
        Entity *e = port_fighter(&s_sim, 0);
        const GameModule *gm = e ? entity_game(&s_sim.world, e) : NULL;
        InputRaw neutral_raw, held_raw;
        SmPad zero, held;
        memset(&zero, 0, sizeof zero), memset(&held, 0, sizeof held);
        held.buttons = SM_PAD_A, held.sx = 100;
        memset(&neutral_raw, 0, sizeof neutral_raw), memset(&held_raw, 0, sizeof held_raw);
        if (gm && gm->input_from_pad) gm->input_from_pad(&zero, sm_port_input_opts(&s_sim.world, 0), &neutral_raw), gm->input_from_pad(&held, sm_port_input_opts(&s_sim.world, 0), &held_raw);
        bool early = true, late = true;
        for (s32 t = 0; t < 10 && e; t++) {
            sim_step_pads(&s_sim, &held, 1);
            const bool is_neutral = !memcmp(&e->input.raw, &neutral_raw, sizeof neutral_raw), is_held = !memcmp(&e->input.raw, &held_raw, sizeof held_raw);
            if (t < 6) early &= is_neutral;
            else late &= is_held;
        }
        CHECK(e && gm && memcmp(&neutral_raw, &held_raw, sizeof held_raw), "%s: a fighter whose pad conversion tells A from neutral", g->name);
        CHECK(early && late, "%s: delay 6 from the start: neutral for 6 ticks, the held pad from the 7th", g->name);
    }
    // a press acts N ticks later with delay N
    static s32 ctl[2][RUN], run[2][RUN];
    const s32 d0[1] = { 0 };
    start(&s_sim, a, games, d0, 1, IDLE);
    run_states(&s_sim, 1, 0, ctl);
    start(&s_sim, a, games, d0, 1, IDLE);
    run_states(&s_sim, 1, 1, run);
    const s32 base = first_diff(run[0], ctl[0]);
    CHECK(base >= 0, "%s: A acts with no delay", g->name);
    static const s32 kDelays[3] = { 3, 6, 10 };
    char line[128];
    s32 at = snprintf(line, sizeof line, "  %-8s A acts on tick %d; delays", g->name, (int)base);
    for (s32 k = 0; k < 3 && base >= 0; k++) {
        const s32 dn[1] = { kDelays[k] };
        start(&s_sim, a, games, dn, 1, IDLE);
        run_states(&s_sim, 1, 0, ctl);   // (the control with the same delay: its idle is the same)
        start(&s_sim, a, games, dn, 1, IDLE);
        run_states(&s_sim, 1, 1, run);
        const s32 got = first_diff(run[0], ctl[0]);
        CHECK(got == base + kDelays[k], "%s: delay %d acts on tick %d (want %d)", g->name, (int)kDelays[k], (int)got, (int)(base + kDelays[k]));
        at += snprintf(line + at, sizeof line - (size_t)at, " %d: tick %d", (int)kDelays[k], (int)got);
    }
    printf("%s\n", line);
    match_assets_free(a);
    free(a);
}

static void check_mixed(void)
{
    const s32 games[2] = { MGAME_MELEE, MGAME_ULTIMATE };
    MatchAssets *a = assets_for(games, 2, MGAME_MELEE);
    if (!a) {
        printf("SKIP mixed: no Melee or Ultimate Mario\n");
        return;
    }
    static s32 ctl0[2][RUN], run0[2][RUN], ctl6[2][RUN], run6[2][RUN];
    const s32 none[2] = { 0, 0 }, mixed[2] = { 0, 6 };
    start(&s_sim, a, games, none, 2, IDLE), run_states(&s_sim, 2, 0, ctl0);
    start(&s_sim, a, games, none, 2, IDLE), run_states(&s_sim, 2, 3, run0);
    start(&s_sim, a, games, mixed, 2, IDLE), run_states(&s_sim, 2, 0, ctl6);
    start(&s_sim, a, games, mixed, 2, IDLE), run_states(&s_sim, 2, 3, run6);
    const s32 p1a = first_diff(run0[0], ctl0[0]), p2a = first_diff(run0[1], ctl0[1]);
    const s32 p1b = first_diff(run6[0], ctl6[0]), p2b = first_diff(run6[1], ctl6[1]);
    printf("  mixed    Melee P1 (delay 0): tick %d -> %d; Ultimate P2 (delay 6): tick %d -> %d\n", (int)p1a, (int)p1b, (int)p2a, (int)p2b);
    CHECK(p1a >= 0 && p2a >= 0, "mixed: both act with no delay");
    CHECK(p1b == p1a, "mixed: P1 at delay 0 acts on the same tick as with no delay anywhere");
    CHECK(p2b == p2a + 6, "mixed: P2 at delay 6 acts 6 ticks later");

    // rollback: a snapshot while P2's press is in its delay line
    start(&s_sim, a, games, mixed, 2, IDLE);
    const size_t sz = sim_state_size(&s_sim);
    u8 *snap = malloc(sz);
    SmPad press[2], idle[2];
    memset(press, 0, sizeof press), memset(idle, 0, sizeof idle);
    press[0].buttons = press[1].buttons = SM_PAD_A;
    sim_step_pads(&s_sim, press, 2), sim_step_pads(&s_sim, press, 2), sim_step_pads(&s_sim, idle, 2);
    sim_save(&s_sim, snap);
    for (s32 t = 0; t < 30; t++) sim_step_pads(&s_sim, idle, 2);
    const u64 want = sim_checksum(&s_sim);
    sim_load(&s_sim, snap);
    for (s32 t = 0; t < 30; t++) sim_step_pads(&s_sim, idle, 2);
    CHECK(sim_checksum(&s_sim) == want, "rollback: the same Sim from the snapshot resimulates to the same checksum");
    sim_init(&s_tmp, a, 3, SM_MAX_ENTITIES);
    sim_copy_context(&s_tmp, &s_sim);
    sim_load(&s_tmp, snap);
    for (s32 t = 0; t < 30; t++) sim_step_pads(&s_tmp, idle, 2);
    CHECK(sim_checksum(&s_tmp) == want, "rollback: another Sim with the context (sim_copy_context) gives the same checksum");
    Entity *e2 = port_fighter(&s_tmp, 1);
    sim_init(&s_tmp, a, 3, SM_MAX_ENTITIES);   // (no context: no delay bound, the press still in the line is never read)
    sim_load(&s_tmp, snap);
    for (s32 t = 0; t < 30; t++) sim_step_pads(&s_tmp, idle, 2);
    CHECK(e2 && sim_checksum(&s_tmp) != want, "negative control: without the delay bound the resim differs");
    free(snap);
    match_assets_free(a);
    free(a);
}

int main(int argc, char **argv)
{
    GameDataPaths paths = { { 0 } };
    for (int i = 1; i < argc; i++) (void)gamedata_arg(&paths, argc, argv, &i);
    u32 want = (1u << MGAME_SSB64) | (1u << MGAME_MELEE) | (1u << MGAME_BRAWL) | (1u << MGAME_SM4SH) | (1u << MGAME_ULTIMATE);
    u32 have = gamedata_open(&paths, want);
    char err[256];
    if (!have) {
        printf("SKIP: no game's data\n");
        return 0;
    }
    if (manifest_load(&s_manifest, SM_SOURCE_DIR "/data/fighters.toml", err, sizeof err) ||
        session_content_load(&s_content, &s_manifest, have, err, sizeof err)) {
        printf("FAIL: content: %s\n", err);
        return 1;
    }
    for (u32 i = 0; i < SM_ARRAY_COUNT(kGames); i++) {
        if (!(have & (1u << kGames[i].mgame))) {
            printf("SKIP %s: no data\n", kGames[i].name);
            continue;
        }
        check_game(&kGames[i]);
    }
    if ((have & (1u << MGAME_MELEE)) && (have & (1u << MGAME_ULTIMATE))) check_mixed();
    else printf("SKIP mixed: needs Melee and Ultimate\n");
    if (s_fail) {
        printf("frontend_indelay: %d failure(s)\n", s_fail);
        return 1;
    }
    printf("frontend_indelay: ok\n");
    return 0;
}
