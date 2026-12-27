// frontend_countdown — the match start (sm_start.h): the countdown and the fighters' entrances, through the Sim API
// as the frontend runs a match (fsession.c begin_match: sim_start_match, sim_rules_enable, sim_countdown_enable).
//   1. Without game data: each game's countdown table is well formed (calls in order, GO's call at or after GO,
//      the narrator's calls named), sm_countdown_call_at shows what the HUD draws.
//   2. Per game with data (SKIP without): a fighter alone on the game's default stage, its pad held full right with
//      A and B from the first tick:
//        - World.go_tick is the game's GO; until then the fighter's input reads neutral every tick (the lock) and it
//          doesn't walk; within a second after GO it has moved right;
//        - it starts in its game's entrance where the game has one (Melee Entry, Brawl Entry, Smash 4 ENTRY,
//          Ultimate ENTRY) and stands by GO;
//        - the narrator's calls leave as SM_EV_NARRATE events of the stage's game, entity -1, on the table's ticks;
//        - a restore and resim across GO gives the same checksum and the same events.
//   3. Narrator selection by the stage's game: a Brawl fighter on Melee's stage (a mixed match) hears Melee's calls
//      on Melee's timing ("Ready" at 0, "GO!" at 95, control at 85) and still plays Brawl's own entrance; a Melee
//      fighter on Brawl's stage hears Brawl's 3-2-1 and gets control at Brawl's GO (211).
//   4. Without game data: the name calls (SM_CALL_NAME) map every select-screen fighter kind of each game to a clip
//      (ssb64_audio_name_fgm, melee_audio_name_id, brawl_audio_name_sound, sm4sh_audio_name_tone, ult_audio_name_label),
//      and only the kinds without one (bosses, Giga Bowser, Wario-Man, the Mii enemies...) map to none.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "assetcache.h"
#include "brawl_audio.h"
#include "brawl_fighters.h"
#include "melee_audio.h"
#include "melee_fighters.h"
#include "sm4sh_audio.h"
#include "sm4sh_fighters.h"
#include "ssb64_audio.h"
#include "ult_audio.h"
#include "ult_fighters.h"
#include "brawl_game.h"
#include "fsession.h"
#include "gamedata.h"
#include "manifest.h"
#include "melee_game.h"
#include "sm4sh_game.h"
#include "ult_game.h"

static Manifest s_manifest;
static SessionContent s_content;
static int s_fail;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); s_fail++; } } while (0)

typedef struct Ev { u32 tick, game, call; s32 entity; } Ev;
static Ev s_ev[64];
static u32 s_nev;
static void sink(void *u, const SimEvent *ev)
{
    (void)u;
    if (ev->kind != SM_EV_NARRATE || s_nev >= 64) return;
    s_ev[s_nev++] = (Ev){ ev->tick, (u32)ev->game, ev->args[0], ev->entity };
}

// --- 4. the name calls ---------------------------------------------------------------------------------------

static bool in_list(const char *k, const char *const *list)
{
    for (; *list; list++)
        if (!strcmp(k, *list)) return true;
    return false;
}

static void check_names(void)
{
    for (s32 k = 0; k < 12; k++) CHECK(ssb64_audio_name_fgm(k) >= 0, "SSB64 kind %d: a name", (int)k);
    CHECK(ssb64_audio_name_fgm(12) < 0, "SSB64: Master Hand has no name");
    static const char *const kMeleeNone[] = { "boy", "girl", "sandbag", "crazyhand", NULL };
    for (s32 k = 0; k < (s32)SM_ARRAY_COUNT(kMeleeFighters); k++)
        CHECK((melee_audio_name_id(k) >= 0) != in_list(kMeleeFighters[k].name, kMeleeNone), "Melee %s: name", kMeleeFighters[k].name);
    static const char *const kBrawlNone[] = { "gkoopa", "warioman", NULL };
    for (s32 i = 0; i < BRAWL_NFIGHTERS; i++)
        CHECK((brawl_audio_name_sound(kBrawlFighters[i].kind) != NULL) != in_list(kBrawlFighters[i].name, kBrawlNone),
              "Brawl %s: name", kBrawlFighters[i].name);
    static const char *const kSm4shNone[] = { "koopag", "warioman", "littlemacg", "lucariom", "miienemyf", "miienemys", "miienemyg", NULL };
    for (s32 k = 0; k < SM4SH_NKINDS_V117; k++) {
        const char *b, *t;
        CHECK(sm4sh_audio_name_tone(k, &b, &t) != in_list(kSm4shKindNamesV117[k], kSm4shNone), "Smash 4 %s: name", kSm4shKindNamesV117[k]);
    }
    static const char *const kUltNone[] = { "koopag", "miienemyf", "miienemys", "miienemyg", NULL };
    for (s32 k = 0; k < ULT_NKINDS; k++) {
        const char *b, *l;
        CHECK(ult_audio_name_label(k, &b, &l) != in_list(kUltKindNames[k], kUltNone), "Ultimate %s: name", kUltKindNames[k]);
    }
}

// --- 1. the tables -------------------------------------------------------------------------------------------

static void check_tables(void)
{
    for (s32 g = 0; g < SM_GAME_COUNT; g++) {
        const SmCountdown *cd = sm_countdown((GameId)g);
        CHECK(cd->ncalls > 0 && cd->ncalls <= SM_COUNTDOWN_CALLS, "game %d: calls", (int)g);
        CHECK(cd->go > 0 && cd->go_show > 0 && cd->ref, "game %d: GO and its source", (int)g);
        bool has_go = false;
        for (u32 i = 0; i < cd->ncalls; i++) {
            CHECK(cd->call[i] < SM_CALL_COUNT && kSmCallNames[cd->call[i]], "game %d: call %u named", (int)g, i);
            if (i) CHECK(cd->call_tick[i] > cd->call_tick[i - 1], "game %d: calls in order", (int)g);
            if (cd->call[i] == SM_CALL_GO) {
                has_go = true;
                CHECK(cd->call_tick[i] >= cd->go, "game %d: GO's call at or after GO", (int)g);
            } else {
                CHECK(cd->call_tick[i] < cd->go, "game %d: the calls before GO", (int)g);
            }
        }
        CHECK(has_go, "game %d: a GO call", (int)g);
        u32 age;
        CHECK(sm_countdown_call_at(cd, cd->go, &age) == SM_CALL_GO && age == 0, "game %d: GO! shows at GO", (int)g);
        CHECK(sm_countdown_call_at(cd, (u32)cd->go + cd->go_show, NULL) == SM_CALL_COUNT, "game %d: GO! goes", (int)g);
        CHECK(sm_countdown_call_at(cd, cd->call_tick[0], NULL) == (SmCall)cd->call[0], "game %d: the first call shows", (int)g);
    }
    // each game's own count: SSB64 3-2-1 at 210/270/330 and GO at 390 (ifcommon.c); Melee's Ready and GO at 85
    // (gmvs.c)
    CHECK(sm_countdown(SM_GAME_SSB64)->go == 390 && sm_countdown(SM_GAME_SSB64)->call_tick[0] == 210, "SSB64's countdown");
    CHECK(sm_countdown(SM_GAME_MELEE)->go == 85 && sm_countdown(SM_GAME_MELEE)->call[0] == SM_CALL_READY, "Melee's Ready-GO");
    printf("  tables ok\n");
}

// --- 2. and 3. a match -----------------------------------------------------------------------------------------

typedef struct Who { s32 mgame; const char *fighter; } Who;

// The roster entry of `fighter` in mgame, else the game's first playable one; -1 none.
static s32 roster_of(s32 mgame, const char *fighter)
{
    s32 cell = session_cell_find_in(&s_content, fighter, mgame);
    s32 r = cell >= 0 ? s_content.cells[cell].entry[mgame] : -1;
    if (r >= 0 && s_content.roster[r].ok) return r;
    for (s32 i = 0; i < s_content.nroster; i++)
        if (s_content.roster[i].game == mgame && s_content.roster[i].ok) return i;
    return -1;
}

static MatchAssets *build(s32 stage_mgame, s32 fighter_mgame, s32 *kind_out)
{
    s32 r = roster_of(fighter_mgame, "mario");
    s32 si = s_content.default_stage[stage_mgame];
    if (r < 0 || si < 0) return NULL;
    MatchKey k;
    memset(&k, 0, sizeof k);
    k.stage_game = fsession_sm_game(stage_mgame);
    k.stage = s_content.stages[si].gkind;
    for (s32 i = 0; i < MATCH_KEY_CHARS; i++) k.kinds[i] = -1;
    k.games[0] = fsession_sm_game(fighter_mgame);
    k.kinds[k.nchars++] = s_content.roster[r].kind;
    const GameModule *gm = fsession_game_module(fighter_mgame);
    SmBodySpec b[SM_PLAYER_BODIES];
    u32 nb = gm && gm->bodies ? gm->bodies(s_content.roster[r].kind, b, SM_PLAYER_BODIES - 1) : 0;
    for (u32 j = 0; j < nb && k.nchars < MATCH_KEY_CHARS; j++) k.games[k.nchars] = k.games[0], k.kinds[k.nchars++] = b[j].kind;
    if (stage_mgame != fighter_mgame && !match_key_mixed_ok(&k)) return NULL;
    char err[256];
    u64 hash;
    double ms;
    MatchAssets *a = asset_cache_build_detached(&k, &hash, &ms, err, sizeof err);
    if (!a) printf("  (no assets: %s)\n", err);
    *kind_out = s_content.roster[r].kind;
    return a;
}

// The fighter's game's entrance state, -1 for a game without one here.
static bool in_entry(const Entity *e)
{
    switch (e->game) {
    case SM_GAME_MELEE: return e->sm.id >= MS_ENTRY && e->sm.id <= MS_ENTRYEND;
    case SM_GAME_BRAWL: return brawl_cext(e)->status == BST_ENTRY;
    case SM_GAME_SM4SH: return sm4sh_cext(e)->status == S4ST_ENTRY;
    case SM_GAME_ULTIMATE: return ult_cext(e)->status == UST_ENTRY;
    default: return false;
    }
}
static bool has_entry(GameId g) { return g == SM_GAME_MELEE || g == SM_GAME_BRAWL || g == SM_GAME_SM4SH || g == SM_GAME_ULTIMATE; }

static void check_match(const char *label, s32 stage_mgame, s32 fighter_mgame)
{
    s32 kind;
    MatchAssets *a = build(stage_mgame, fighter_mgame, &kind);
    if (!a) {
        printf("SKIP %s: no fighter, stage or mix\n", label);
        return;
    }
    static Sim sim, tmp;
    sim_init(&sim, a, 7, SM_MAX_ENTITIES);
    SimSlot slot = { (CharId)asset_char_for(a, fsession_sm_game(fighter_mgame), kind), 0 };
    CHECK(sim_start_match(&sim, &slot, 1), "%s: spawn", label);
    sim_rules_enable(&sim, 4);
    sim_countdown_enable(&sim);
    sim.events = (SimEventSink){ sink, NULL };
    s_nev = 0;
    GameId sg = a->stage_game, fg = fsession_sm_game(fighter_mgame);
    const SmCountdown *cd = sm_countdown(sg);
    World *w = &sim.world;
    CHECK(w->go_tick == cd->go && w->game_status == SM_GS_COUNTDOWN, "%s: GO at %u (World %u)", label, cd->go, w->go_tick);
    const Entity *e = &w->entities[0];
    // (a game that staggers its players may start the first one a few ticks in: Smash 4 on 12, Ultimate on 4; unseen until then)
    u32 et = w->entry_tick[0];
    bool entered = et ? false : in_entry(e);
    if (et) CHECK(sm_entry_pending(w, e), "%s: waits unseen until its entrance on tick %u", label, et);
    SmPad held;
    memset(&held, 0, sizeof held);
    held.sx = 127;
    held.buttons = SM_PAD_A | SM_PAD_B;
    static const InputRaw zero;
    f32 x0 = e->posture.pos.x;
    bool locked = true, still = true;
    size_t sz = sim_state_size(&sim);
    u8 *snap = malloc(sz);
    u32 snap_tick = cd->go - 10, nev_at_snap = 0;
    u64 sum_after = 0;
    for (u32 t = 0; t < (u32)cd->go + 90; t++) {
        if (w->tick == snap_tick) sim_save(&sim, snap), nev_at_snap = s_nev;
        // held through the countdown; after GO let go, then a fresh push right
        SmPad p = held;
        if (w->tick >= cd->go) memset(&p, 0, sizeof p);
        if (w->tick >= (u32)cd->go + 3) p.sx = 127;
        sim_step_pads(&sim, &p, 1);
        if (et && w->tick == et + 1) entered = in_entry(e) && !sm_entry_pending(w, e);   // (the step that ran its entrance tick)
        if (w->tick <= cd->go) {   // (the step that ran tick go - 1 was the last locked one)
            locked &= !memcmp(&e->input.raw, &zero, sizeof zero);
            still &= e->posture.pos.x - x0 < 3.0F && x0 - e->posture.pos.x < 3.0F;
        }
        if (w->tick == (u32)cd->go + 30) sum_after = sim_checksum(&sim);
    }
    if (has_entry(fg)) CHECK(entered, "%s: starts in its entrance (state %d)", label, (int)e->sm.id);
    CHECK(locked, "%s: the input reads neutral until GO", label);
    CHECK(still, "%s: no walking before GO", label);
    CHECK(e->posture.pos.x > x0 + 5.0F, "%s: moves right after GO (%.1f -> %.1f)", label, (double)x0, (double)e->posture.pos.x);
    CHECK(w->game_status == SM_GS_PLAY, "%s: playing after GO", label);
    // the calls: the stage's game's, on the table's ticks
    CHECK(s_nev == cd->ncalls, "%s: %u calls (table %u)", label, s_nev, cd->ncalls);
    for (u32 i = 0; i < s_nev && i < cd->ncalls; i++) {
        CHECK(s_ev[i].game == (u32)sg && s_ev[i].entity == -1, "%s: call %u is the stage game's", label, i);
        CHECK(s_ev[i].tick == cd->call_tick[i] && s_ev[i].call == cd->call[i], "%s: call %u: %s at %u (table %s at %u)", label, i,
              kSmCallNames[s_ev[i].call], s_ev[i].tick, kSmCallNames[cd->call[i]], cd->call_tick[i]);
    }
    // rollback across GO: the same state and the same calls again
    u32 nev = s_nev;
    sim_init(&tmp, a, 7, SM_MAX_ENTITIES);
    sim_load(&tmp, snap);
    tmp.events = (SimEventSink){ sink, NULL };
    s_nev = nev_at_snap;
    while (tmp.world.tick < (u32)cd->go + 30) {
        SmPad p = held;
        if (tmp.world.tick >= cd->go) memset(&p, 0, sizeof p);
        if (tmp.world.tick >= (u32)cd->go + 3) p.sx = 127;
        sim_step_pads(&tmp, &p, 1);
    }
    CHECK(sim_checksum(&tmp) == sum_after, "%s: a resim across GO is identical", label);
    CHECK(s_nev == nev, "%s: the resim re-emits the same calls (%u, %u)", label, s_nev, nev);
    printf("  %-28s GO %3u, %u calls of %s, entrance %s, input locked %s\n", label, cd->go, nev,
           kManifestGameKeys[sg - 1], entered ? "yes" : "none", locked ? "until GO" : "NO");
    free(snap);
    match_assets_free(a);
    free(a);
}

// The staggered entrances (GameModule.entry_delay, World.entry_tick): `n` players of game `mgame` on its own stage begin their
// entrances on the game's ticks (`want`), each unseen (sm_entry_pending) and out of its entrance until then, in it after; a resim
// from a snapshot taken between two entrances is identical.
static void check_stagger(const char *label, s32 mgame, s32 n, const u32 *want)
{
    s32 kind;
    MatchAssets *a = build(mgame, mgame, &kind);
    if (!a) {
        printf("SKIP %s: no fighter or stage\n", label);
        return;
    }
    static Sim sim, tmp;
    sim_init(&sim, a, 7, SM_MAX_ENTITIES);
    SimSlot slots[4];
    for (s32 i = 0; i < n; i++) slots[i] = (SimSlot){ (CharId)asset_char_for(a, fsession_sm_game(mgame), kind), i };
    CHECK(sim_start_match(&sim, slots, n), "%s: spawn", label);
    sim_rules_enable(&sim, 4);
    sim_countdown_enable(&sim);
    World *w = &sim.world;
    const Entity *pe[4] = { 0 };
    for (s32 i = 0; i < w->nentities; i++)
        if (w->entities[i].kind == SM_KIND_FIGHTER && w->entities[i].fighter.role == SM_BODY_LEADER && w->entities[i].fighter.port < n)
            pe[w->entities[i].fighter.port] = &w->entities[i];
    for (s32 p = 0; p < n; p++) CHECK(pe[p] && w->entry_tick[p] == want[p], "%s: port %d's entrance on tick %u (want %u)", label, p, w->entry_tick[p], want[p]);
    size_t sz = sim_state_size(&sim);
    u8 *snap = malloc(sz);
    u32 snap_at = want[n - 1] > 1 ? want[n - 1] - 1 : 0;
    u64 sum = 0;
    bool ok = true;
    for (u32 t = 0; t < 200; t++) {
        if (w->tick == snap_at) sim_save(&sim, snap);
        for (s32 p = 0; p < n; p++) {
            if (!pe[p]) continue;
            bool pending = sm_entry_pending(w, pe[p]);
            if (pending != (want[p] && w->tick <= want[p])) ok = false;   // (the state of tick want is the one before its entrance step)
            if (w->tick > want[p] && w->tick < want[p] + 60 && !in_entry(pe[p])) ok = false;   // (in its entrance once begun)
            if (pending && in_entry(pe[p])) ok = false;
        }
        sim_step_pads(&sim, NULL, 0);
        if (w->tick == 150) sum = sim_checksum(&sim);
    }
    CHECK(ok, "%s: each player unseen until its tick, then in its entrance", label);
    sim_init(&tmp, a, 7, SM_MAX_ENTITIES);
    sim_load(&tmp, snap);
    while (tmp.world.tick < 150) sim_step_pads(&tmp, NULL, 0);
    CHECK(sim_checksum(&tmp) == sum, "%s: a resim across the last entrance is identical", label);
    printf("  %-28s entrances on", label);
    for (s32 p = 0; p < n; p++) printf(" %u", want[p]);
    printf("\n");
    free(snap);
    match_assets_free(a);
    free(a);
}

// The players' start points (GameModule.start_point / start_lr of the stage's game) on the game's default stage, n players over
// `seeds` match seeds: how often port 0 starts right of the centre, each start a different point, each player facing the nearest
// other one (every game's rule when the others stand apart: a 2-player Final Destination / Battlefield start).
static void check_starts(const char *label, s32 mgame, s32 n, u32 seeds, u32 want_right_lo, u32 want_right_hi)
{
    s32 kind;
    MatchAssets *a = build(mgame, mgame, &kind);
    if (!a) {
        printf("SKIP %s: no fighter or stage\n", label);
        return;
    }
    static Sim sim;
    u32 right = 0;
    bool distinct = true, facing = true;
    for (u32 seed = 1; seed <= seeds; seed++) {
        sim_init(&sim, a, seed, SM_MAX_ENTITIES);
        SimSlot slots[4];
        for (s32 i = 0; i < n; i++) slots[i] = (SimSlot){ (CharId)asset_char_for(a, fsession_sm_game(mgame), kind), i };
        CHECK(sim_start_match(&sim, slots, n), "%s: spawn", label);
        const World *w = &sim.world;
        const Entity *pe[4] = { 0 };
        for (s32 i = 0; i < w->nentities; i++)
            if (w->entities[i].kind == SM_KIND_FIGHTER && w->entities[i].fighter.role == SM_BODY_LEADER && w->entities[i].fighter.port < n)
                pe[w->entities[i].fighter.port] = &w->entities[i];
        if (!pe[0]) continue;
        right += pe[0]->posture.pos.x > 0.0F;
        for (s32 p = 0; p < n; p++)
            for (s32 q = p + 1; q < n; q++)
                if (pe[p] && pe[q] && pe[p]->posture.pos.x == pe[q]->posture.pos.x && pe[p]->posture.pos.y == pe[q]->posture.pos.y) distinct = false;
        if (n == 2 && pe[1]) facing = facing && pe[0]->posture.facing == (pe[1]->posture.pos.x > pe[0]->posture.pos.x ? 1 : -1);
    }
    CHECK(distinct, "%s: every player on a point of its own", label);
    CHECK(facing, "%s: each faces the other", label);
    CHECK(right >= want_right_lo && right <= want_right_hi, "%s: port 0 right of the centre in %u of %u seeds (want %u..%u)", label, right, seeds,
          want_right_lo, want_right_hi);
    printf("  %-28s port 0 on the right in %u of %u seeds\n", label, right, seeds);
    match_assets_free(a);
    free(a);
}

int main(int argc, char **argv)
{
    check_tables();
    check_names();
    GameDataPaths paths = { { 0 } };
    for (int i = 1; i < argc; i++) (void)gamedata_arg(&paths, argc, argv, &i);
    u32 have = gamedata_open(&paths, GAMEDATA_ALL_GAMES);
    char err[256];
    if (have) {
        if (manifest_load(&s_manifest, SM_SOURCE_DIR "/data/fighters.toml", err, sizeof err) ||
            session_content_load(&s_content, &s_manifest, have, err, sizeof err)) {
            printf("FAIL: content: %s\n", err);
            return 1;
        }
        static const struct { s32 g; const char *name; } kGames[] = {
            { MGAME_SSB64, "SSB64" }, { MGAME_MELEE, "Melee" }, { MGAME_BRAWL, "Brawl" },
            { MGAME_SM4SH, "Smash 4" }, { MGAME_ULTIMATE, "Ultimate" },
        };
        for (u32 i = 0; i < SM_ARRAY_COUNT(kGames); i++) {
            if (!(have & (1u << kGames[i].g))) {
                printf("SKIP %s: no data\n", kGames[i].name);
                continue;
            }
            check_match(kGames[i].name, kGames[i].g, kGames[i].g);
        }
        // the players one after another (Brawl's operator table; Smash 4 and Ultimate from their probe traces)
        static const u32 kBrawl4[] = { 0, 29, 59, 89 }, kBrawl3[] = { 0, 44, 89 }, kBrawl2[] = { 0, 89 };
        static const u32 kSm4sh2[] = { 12, 43 }, kSm4sh4[] = { 12, 43, 74, 105 }, kUlt2[] = { 4, 35 };
        if (have & (1u << MGAME_BRAWL)) {
            check_stagger("Brawl, 4 players", MGAME_BRAWL, 4, kBrawl4);
            check_stagger("Brawl, 3 players", MGAME_BRAWL, 3, kBrawl3);
            check_stagger("Brawl, 2 players", MGAME_BRAWL, 2, kBrawl2);
        }
        if (have & (1u << MGAME_SM4SH)) {
            check_stagger("Smash 4, 2 players", MGAME_SM4SH, 2, kSm4sh2);
            check_stagger("Smash 4, 4 players", MGAME_SM4SH, 4, kSm4sh4);
        }
        if (have & (1u << MGAME_ULTIMATE)) check_stagger("Ultimate, 2 players", MGAME_ULTIMATE, 2, kUlt2);
        // the start points: Brawl draws them (stMelee's shuffle: either side), Ultimate puts port 0 on the right, Melee and Smash 4
        // on the left (their traces)
        if (have & (1u << MGAME_BRAWL)) {
            check_starts("Brawl starts, 2 players", MGAME_BRAWL, 2, 40, 10, 30);
            check_starts("Brawl starts, 4 players", MGAME_BRAWL, 4, 40, 1, 39);
        }
        if (have & (1u << MGAME_ULTIMATE)) check_starts("Ultimate starts, 2 players", MGAME_ULTIMATE, 2, 4, 4, 4);
        if (have & (1u << MGAME_MELEE)) check_starts("Melee starts, 2 players", MGAME_MELEE, 2, 4, 0, 0);
        if (have & (1u << MGAME_SM4SH)) check_starts("Smash 4 starts, 2 players", MGAME_SM4SH, 2, 4, 0, 0);
        if ((have & (1u << MGAME_MELEE)) && (have & (1u << MGAME_BRAWL))) {
            check_match("Brawl fighter, Melee stage", MGAME_MELEE, MGAME_BRAWL);
            check_match("Melee fighter, Brawl stage", MGAME_BRAWL, MGAME_MELEE);
        } else {
            printf("SKIP the mixed matches: needs Melee and Brawl\n");
        }
    } else {
        printf("SKIP the matches: no game's data\n");
    }
    if (s_fail) {
        printf("frontend_countdown: %d failure(s)\n", s_fail);
        return 1;
    }
    printf("frontend_countdown: ok\n");
    return 0;
}
