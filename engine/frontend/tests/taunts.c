// frontend_taunts — the taunts in each game, through the Sim API as the frontend runs a match (SKIPs a
// game without its data): Mario alone on the game's default stage presses the game's taunt input and
// must enter the game's taunt status and emit its sound events; the modern games' side and down taunts
// too. Per game:
//   SSB64    D-pad up (the N64 pad's L in our GameCube mapping): Appeal (189)
//   Melee    D-pad up: AppealSR / AppealSL (264 / 265)
//   Brawl    D-pad up / side / down: Appeal (0x10C), its action script picking the subaction
//   Smash 4  D-pad up / side / down: Appeal (0x14D), AppealHiR / SR / LwR (L by the facing)
//   Ultimate D-pad up / side / down: FIGHTER_STATUS_KIND_APPEAL (0x1D7), appeal_hi_r ...
// Also: a restore and resim across the taunt gives the same checksum; Melee's and Brawl's Ice Climbers:
// Nana taunts after Popo (her follow plays his input back).
// And the results screen's sandbox special case (GameModule.results_cancel, frontend/resactor.c): mid-taunt, a cancel leaves the taunt for the game's
// Wait through the game's own status change and cuts the taunt's sounds off (a stop event, no sound after it); with a stick held down it goes on into
// the real Squat and stands up again when the stick returns; another taunt after a cancel starts from Wait; and without the hook (a match) nothing
// the player presses cuts a taunt: it plays to its end.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "assetcache.h"
#include "fsession.h"
#include "gamedata.h"
#include "manifest.h"
#include "sm_split.h"

static Manifest s_manifest;
static SessionContent s_content;
static int s_fail;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); s_fail++; } } while (0)

typedef struct Game {
    s32 mgame;
    const char *name;
    s32 taunt[2];      // the taunt status ids
    bool three;        // up, side and down
} Game;

static const Game kGames[] = {
    { MGAME_SSB64, "SSB64", { 189, -1 }, false },     { MGAME_MELEE, "Melee", { 264, 265 }, false },
    { MGAME_BRAWL, "Brawl", { 0x10C, -1 }, true },    { MGAME_SM4SH, "Smash 4", { 0x14D, -1 }, true },
    { MGAME_ULTIMATE, "Ultimate", { 0x1D7, -1 }, true },
};

static u32 s_plays, s_stops;
static void sink(void *u, const SimEvent *ev)
{
    (void)u;
    if (ev->kind == 0x101 || ev->kind == 0x10001) s_stops++;   // (the games' sound stops: SSB64_EV_SFX_STOP, MELEE_EV_SFX_STOP, S4_EV_SE_STOP, ULT_EV_SE_STOP, Brawl's)
    // the sound plays of each game (ssb64_sound.h, melee_sound.h, sm4sh_sound.h, ult_sound.h: 0x100; Brawl's
    // BRAWL_EV_SFX / _VOICE and its raw 0A xx)
    if (ev->kind == 0x100 || ev->kind == 0x10000 || ev->kind == 0x10002 || (ev->kind >= 0x0A00 && ev->kind <= 0x0A0A && ev->kind != 0x0A03))
        s_plays++;
}

static bool in_taunt(const Game *g, const Entity *e) { return e->sm.id == g->taunt[0] || e->sm.id == g->taunt[1]; }

// A match of `fighter` alone on the game's default stage, standing: the Sim, its assets.
static MatchAssets *start(const Game *g, const char *fighter, Sim *sim)
{
    s32 cell = session_cell_find_in(&s_content, fighter, g->mgame);
    s32 r = cell >= 0 ? s_content.cells[cell].entry[g->mgame] : -1;
    if (r < 0 || !s_content.roster[r].ok) return NULL;
    s32 kind = s_content.roster[r].kind;
    MatchKey k;
    memset(&k, 0, sizeof k);
    s32 si = s_content.default_stage[g->mgame];
    k.stage_game = fsession_sm_game(g->mgame);
    k.stage = si >= 0 ? s_content.stages[si].gkind : 0;
    for (s32 i = 0; i < MATCH_KEY_CHARS; i++) k.kinds[i] = -1;
    k.games[0] = fsession_sm_game(g->mgame);
    k.kinds[k.nchars++] = kind;
    const GameModule *gm = fsession_game_module(g->mgame);
    SmBodySpec b[SM_PLAYER_BODIES];
    u32 nb = gm && gm->bodies ? gm->bodies(kind, b, SM_PLAYER_BODIES - 1) : 0;
    for (u32 j = 0; j < nb && k.nchars < MATCH_KEY_CHARS; j++) {
        k.games[k.nchars] = fsession_sm_game(g->mgame);
        k.kinds[k.nchars++] = b[j].kind;
    }
    char err[256];
    u64 hash;
    double ms;
    MatchAssets *a = asset_cache_build_detached(&k, &hash, &ms, err, sizeof err);
    if (!a) {
        printf("FAIL: %s %s assets: %s\n", g->name, fighter, err);
        s_fail++;
        return NULL;
    }
    sim_init(sim, a, 3, SM_MAX_ENTITIES);
    SimSlot slot = { (CharId)asset_char_for(a, fsession_sm_game(g->mgame), kind), 0 };
    sim_start_match(sim, &slot, 1);
    sim_rules_enable(sim, 99);
    sim->events = (SimEventSink){ sink, NULL };
    SmPad idle;
    memset(&idle, 0, sizeof idle);
    for (s32 u = 0; u < 150; u++) sim_step_pads(sim, &idle, 1);
    return a;
}


// One step with a pad: stick down (crouch), a button, a D-pad press.
static void step_pad(Sim *sim, s8 sy, u16 buttons)
{
    SmPad p;
    memset(&p, 0, sizeof p);
    p.sy = sy, p.buttons = buttons;
    sim_step_pads(sim, &p, 1);
}

// The results sandbox's taunt cancel on the game's real Mario (see the header comment).
static void check_cancel(const Game *g)
{
    static Sim sim;
    MatchAssets *a = start(g, "mario", &sim);
    if (!a) return;
    const GameModule *gm = entity_game(&sim.world, &sim.world.entities[0]);
    CHECK(gm && gm->results_cancel, "%s: the game has the sandbox's taunt cancel", g->name);
    if (!gm || !gm->results_cancel) {
        match_assets_free(a);
        free(a);
        return;
    }
    size_t sz = sim_state_size(&sim);
    u8 *snap = malloc(sz);
    sim_save(&sim, snap);
    u64 sum1 = 0;
    static const s32 kModes[5] = { 0, 1, 2, 3, 1 };   // 0 the control (no hook), 1 into Wait, 2 into crouch, 3 another taunt, 1 again (the determinism twin)
    for (s32 mi = 0; mi < 5; mi++) {
        const s32 variant = kModes[mi];
        sim_load(&sim, snap);
        s_plays = s_stops = 0;
        Entity *e = &sim.world.entities[0];
        step_pad(&sim, 0, SM_PAD_DU), step_pad(&sim, 0, SM_PAD_DU);
        for (s32 u = 0; u < 12; u++) step_pad(&sim, 0, 0);
        CHECK(split_class(&sim.world, e) == SM_SC_TAUNT, "%s: in the taunt before the cancel", g->name);
        const u32 plays_at_cancel = s_plays;
        CHECK(plays_at_cancel > 0, "%s: the taunt has made its sounds by then", g->name);
        if (variant == 0) {   // no hook: stick down and every button held through the taunt: it plays on
            for (s32 u = 0; u < 8; u++) step_pad(&sim, -128, SM_PAD_A | SM_PAD_B | SM_PAD_X | SM_PAD_Z | SM_PAD_L | SM_PAD_DU);
            CHECK(split_class(&sim.world, e) == SM_SC_TAUNT, "%s: without the hook nothing cancels a taunt", g->name);
            continue;
        }
        const u32 stops0 = s_stops;
        gm->results_cancel(&sim.world, e);
        // (SSB64 stops the handles a fighter holds; a taunt whose sound is a fire-and-forget one holds none, so there is nothing to stop and no event)
        CHECK(s_stops > stops0 || g->mgame == MGAME_SSB64, "%s: the cancel cuts the taunt's sounds off (a stop event)", g->name);
        if (variant == 3) {   // another taunt straight after: from Wait, a fresh one
            step_pad(&sim, 0, SM_PAD_DU), step_pad(&sim, 0, SM_PAD_DU);
            bool again = false;
            for (s32 u = 0; u < 40; u++) step_pad(&sim, 0, 0), again |= split_class(&sim.world, e) == SM_SC_TAUNT;
            CHECK(again && s_plays > plays_at_cancel, "%s: a taunt after a cancel starts again, with its sounds", g->name);
            continue;
        }
        const s8 sy = variant == 2 ? -128 : 0;
        bool squat = false, wait = false;
        for (s32 u = 0; u < 40; u++) {
            step_pad(&sim, sy, 0);
            const u8 c = split_class(&sim.world, e);
            squat |= c == SM_SC_SQUAT;
            wait |= c == SM_SC_WAIT;
        }
        if (variant == 1) {   // (a crouch has its own sounds)
            CHECK(s_plays == plays_at_cancel, "%s: no taunt sound after the cancel", g->name);
            CHECK(wait && !squat && split_class(&sim.world, e) == SM_SC_WAIT, "%s: a cancel with nothing held lands in the game's Wait", g->name);
            if (!sum1) sum1 = sim_checksum(&sim);
            else CHECK(sim_checksum(&sim) == sum1, "%s: the same cancel from the same snapshot resimulates identically", g->name);
        } else {
            CHECK(squat, "%s: a cancel with the stick down goes on into the game's Squat", g->name);
            for (s32 u = 0; u < 60; u++) step_pad(&sim, 0, 0);
            CHECK(split_class(&sim.world, e) == SM_SC_WAIT, "%s: the stick back, the crouch ends in Wait", g->name);
        }
        printf("  %-8s cancel %s: %s\n", g->name, variant == 1 ? "into Wait" : "into crouch", variant == 1 ? "Wait" : "Squat, then Wait");
    }
    CHECK(sum1 != 0, "%s: the cancel ran", g->name);
    free(snap);
    match_assets_free(a);
    free(a);
}

static void check_game(const Game *g)
{
    static Sim sim, tmp;
    MatchAssets *a = start(g, "mario", &sim);
    if (!a) {
        printf("SKIP %s: no Mario\n", g->name);
        return;
    }
    size_t sz = sim_state_size(&sim);
    u8 *snap = malloc(sz);
    sim_save(&sim, snap);
    static const u16 kButton[3] = { SM_PAD_DU, SM_PAD_DR, SM_PAD_DD };
    static const char *const kWhich[3] = { "up", "side", "down" };
    for (s32 t = 0; t < (g->three ? 3 : 1); t++) {
        sim_load(&sim, snap);
        s_plays = 0;
        bool entered = false, back = false;
        u64 sum_mid = 0;
        for (s32 u = 0; u < 300; u++) {
            SmPad p;
            memset(&p, 0, sizeof p);
            if (u < 2) p.buttons = kButton[t];
            sim_step_pads(&sim, &p, 1);
            const Entity *e = &sim.world.entities[0];
            if (in_taunt(g, e)) entered = true;
            else if (entered) back = true;
            if (u == 40) sum_mid = sim_checksum(&sim);
        }
        printf("  %-8s %-4s taunt: %s, %u sound plays%s\n", g->name, kWhich[t], entered ? "entered" : "NOT ENTERED", s_plays,
               back ? ", back to standing" : "");
        CHECK(entered, "%s: the %s taunt's status", g->name, kWhich[t]);
        CHECK(s_plays > 0, "%s: the %s taunt's sounds", g->name, kWhich[t]);
        CHECK(back, "%s: the %s taunt ends", g->name, kWhich[t]);
        // rollback: the same steps from the snapshot again give the same state
        sim_init(&tmp, a, 3, SM_MAX_ENTITIES);
        sim_load(&tmp, snap);
        for (s32 u = 0; u <= 40; u++) {
            SmPad p;
            memset(&p, 0, sizeof p);
            if (u < 2) p.buttons = kButton[t];
            sim_step_pads(&tmp, &p, 1);
        }
        CHECK(sim_checksum(&tmp) == sum_mid, "%s: the %s taunt resimulates identically", g->name, kWhich[t]);
    }
    free(snap);
    match_assets_free(a);
    free(a);
    // Ice Climbers: Nana taunts after Popo (Melee's Nana queue, Brawl's generic follow)
    if (g->mgame != MGAME_MELEE && g->mgame != MGAME_BRAWL) return;
    a = start(g, "ice_climbers", &sim);
    if (!a) return;
    bool popo = false, nana = false;
    for (s32 u = 0; u < 200; u++) {
        SmPad p;
        memset(&p, 0, sizeof p);
        if (u < 2) p.buttons = SM_PAD_DU;
        sim_step_pads(&sim, &p, 1);
        for (s32 i = 0; i < sim.world.nentities; i++) {
            const Entity *e = &sim.world.entities[i];
            if (e->kind != SM_KIND_FIGHTER || !in_taunt(g, e)) continue;
            if (e->fighter.role == 0) popo = true;
            else nana = true;
        }
    }
    printf("  %-8s Ice Climbers: Popo %s, Nana %s\n", g->name, popo ? "taunts" : "doesn't", nana ? "taunts" : "doesn't");
    CHECK(popo && nana, "%s: both climbers taunt", g->name);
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
        check_cancel(&kGames[i]);
    }
    if (s_fail) {
        printf("frontend_taunts: %d failure(s)\n", s_fail);
        return 1;
    }
    printf("frontend_taunts: ok\n");
    return 0;
}
