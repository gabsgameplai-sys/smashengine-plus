// frontend_playertag — the rule for the player's tag over a fighter (playertag.h), in every game with data: Mario alone on the
// game's default stage, as the frontend starts a match (sim_start_match, sim_rules_enable, sim_countdown_enable).
//   - no tag before the staggered entrance has begun, none in the game's entrance states (SSB64's Entry and Appear, Melee's
//     Entry / EntryStart / EntryEnd, Brawl's, Smash 4's and Ultimate's Entry), and the entrance is seen at all;
//   - the tag shows once the fighter stands after the entrance (by GO + 30);
//   - walked off the stage's right edge and held down: no tag while the game has it dead (its Dead states, and Smash 4's and
//     Ultimate's Standby), a stock is lost, and the tag is back once it has revived (within 20 seconds of the KO);
//   - no tag while the body is hidden (player_body_hidden): Meta Knight's Dimensional Cape (Brawl, Smash 4, Ultimate), Sheik's
//     Vanish (Melee, Smash 4, Ultimate), and the body is hidden for some ticks at all;
//   - a companion body (the Ice Climbers' Nana, Rosalina's Luma) never has a tag; the leader does.
// SKIPs (passes) a game without data.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "assetcache.h"
#include "fsession.h"
#include "gamedata.h"
#include "manifest.h"
#include "playertag.h"
#include "sm_player.h"
#include "sm_split.h"
#include "sm_start.h"

static Manifest s_manifest;
static SessionContent s_content;
static int s_fail;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); s_fail++; } } while (0)

static MatchAssets *build_named(s32 mgame, const char *name, s32 *kind_out)
{
    s32 cell = session_cell_find_in(&s_content, name, mgame);
    s32 r = cell >= 0 ? s_content.cells[cell].entry[mgame] : -1;
    s32 si = s_content.default_stage[mgame];
    if (r < 0 || !s_content.roster[r].ok || si < 0) return NULL;
    MatchKey k;
    memset(&k, 0, sizeof k);
    k.stage_game = fsession_sm_game(mgame);
    k.stage = s_content.stages[si].gkind;
    for (s32 i = 0; i < MATCH_KEY_CHARS; i++) k.kinds[i] = -1;
    k.games[0] = fsession_sm_game(mgame);
    k.kinds[k.nchars++] = s_content.roster[r].kind;
    // the other bodies the fighter's game gives it (Nana, Luma: sim_start_match spawns them)
    const GameModule *gm = fsession_game_module(mgame);
    SmBodySpec b[SM_PLAYER_BODIES];
    u32 nb = gm && gm->bodies ? gm->bodies(s_content.roster[r].kind, b, SM_PLAYER_BODIES - 1) : 0;
    for (u32 j = 0; j < nb && k.nchars < MATCH_KEY_CHARS; j++) k.games[k.nchars] = fsession_sm_game(mgame), k.kinds[k.nchars++] = b[j].kind;
    char err[256];
    u64 hash;
    double ms;
    MatchAssets *a = asset_cache_build_detached(&k, &hash, &ms, err, sizeof err);
    if (!a) printf("  (no assets: %s)\n", err);
    *kind_out = s_content.roster[r].kind;
    return a;
}
static MatchAssets *build(s32 mgame, s32 *kind_out) { return build_named(mgame, "mario", kind_out); }

static void check_game(const char *label, s32 mgame)
{
    s32 kind;
    MatchAssets *a = build(mgame, &kind);
    if (!a) {
        printf("SKIP %s: no Mario or stage\n", label);
        return;
    }
    static Sim sim;
    sim_init(&sim, a, 7, SM_MAX_ENTITIES);
    SimSlot slot = { (CharId)asset_char_for(a, fsession_sm_game(mgame), kind), 0 };
    CHECK(sim_start_match(&sim, &slot, 1), "%s: spawn", label);
    sim_rules_enable(&sim, 4);
    sim_countdown_enable(&sim);
    World *w = &sim.world;
    const Entity *e = &w->entities[0];
    const u32 go = w->go_tick;
    // 1. the entrance
    u32 entry_ticks = 0, shown_in_entry = 0;
    SmPad pad;
    memset(&pad, 0, sizeof pad);
    while (w->tick < go + 30) {
        const u8 c = split_class(w, e);
        const bool shown = player_tag_shown(w, e);
        if (c == SM_SC_ENTRY || sm_entry_pending(w, e)) {
            entry_ticks++;
            if (shown) shown_in_entry++;
        }
        sim_step_pads(&sim, &pad, 1);
    }
    CHECK(entry_ticks >= 30, "%s: the entrance seen (%u ticks)", label, entry_ticks);
    CHECK(shown_in_entry == 0, "%s: no tag in the entrance (%u of %u ticks showed one)", label, shown_in_entry, entry_ticks);
    CHECK(player_tag_shown(w, e), "%s: the tag shows after the entrance (state %d, class %s)", label, (int)e->sm.id,
          split_class_name(split_class(w, e)));
    // 2. a KO: off the right edge, then down
    const s32 stocks0 = w->rules.stocks[0];
    u32 dead_ticks = 0, shown_dead = 0, ko_tick = 0, back_tick = 0;
    for (u32 n = 0; n < 3000 && !back_tick; n++) {
        memset(&pad, 0, sizeof pad);
        pad.sx = 127;
        if (n > 120) pad.sy = -128;   // (well past the edge by then: down, so no ledge and a fast fall)
        if (ko_tick) memset(&pad, 0, sizeof pad);
        sim_step_pads(&sim, &pad, 1);
        const u8 c = split_class(w, e);
        const bool shown = player_tag_shown(w, e);
        if (c == SM_SC_DEAD) {
            dead_ticks++;
            if (shown) shown_dead++;
            if (!ko_tick) ko_tick = w->tick;
        } else if (ko_tick && w->rules.stocks[0] < stocks0 && c != SM_SC_REVIVE && shown) {
            back_tick = w->tick;
        }
        if (ko_tick && w->tick > ko_tick + 1200) break;
    }
    CHECK(ko_tick, "%s: a KO off the edge (state %d at (%.0f, %.0f))", label, (int)e->sm.id, (double)e->posture.pos.x,
          (double)e->posture.pos.y);
    CHECK(shown_dead == 0, "%s: no tag while KO'd (%u of %u ticks showed one)", label, shown_dead, dead_ticks);
    CHECK(w->rules.stocks[0] == stocks0 - 1, "%s: a stock lost (%d -> %d)", label, stocks0, w->rules.stocks[0]);
    CHECK(back_tick, "%s: the tag is back after the revival (state %d, class %s)", label, (int)e->sm.id,
          split_class_name(split_class(w, e)));
    printf("  %-9s entrance %3u ticks, KO at %u, dead %u ticks, tag back at %u\n", label, entry_ticks, ko_tick, dead_ticks,
           back_tick);
    match_assets_free(a);
    free(a);
}

// A started match of `name` alone (the frontend's start), stood until GO + 30. NULL: no data.
static MatchAssets *start_named(Sim *sim, s32 mgame, const char *name)
{
    s32 kind;
    MatchAssets *a = build_named(mgame, name, &kind);
    if (!a) return NULL;
    sim_init(sim, a, 7, SM_MAX_ENTITIES);
    SimSlot slot = { (CharId)asset_char_for(a, fsession_sm_game(mgame), kind), 0 };
    if (!sim_start_match(sim, &slot, 1)) {
        match_assets_free(a);
        free(a);
        return NULL;
    }
    sim_rules_enable(sim, 4);
    sim_countdown_enable(sim);
    SmPad pad;
    memset(&pad, 0, sizeof pad);
    while (sim->world.tick < sim->world.go_tick + 30) sim_step_pads(sim, &pad, 1);
    return a;
}

// The body hidden by a special (stick `sy` with B for a tick, then hands off): hidden for a while, and no tag the whole time.
static void check_hidden(const char *label, s32 mgame, const char *name, s8 sy)
{
    static Sim sim;
    MatchAssets *a = start_named(&sim, mgame, name);
    if (!a) {
        printf("SKIP %s %s: no fighter or stage\n", label, name);
        return;
    }
    World *w = &sim.world;
    const Entity *e = player_active_c(w, 0);
    u32 hidden = 0, shown_hidden = 0, shown_before = player_tag_shown(w, e);
    for (u32 n = 0; n < 150; n++) {
        SmPad pad;
        memset(&pad, 0, sizeof pad);
        if (n < 2) pad.sy = sy, pad.buttons = SM_PAD_B;
        sim_step_pads(&sim, &pad, 1);
        e = player_active_c(w, 0);
        if (player_body_hidden(w, e)) {
            hidden++;
            if (player_tag_shown(w, e)) shown_hidden++;
        }
    }
    CHECK(shown_before, "%s %s: the tag shows before the special", label, name);
    CHECK(hidden >= 3, "%s %s: the special hides the body (%u ticks)", label, name, hidden);
    CHECK(shown_hidden == 0, "%s %s: no tag while the body is hidden (%u of %u ticks showed one)", label, name, shown_hidden, hidden);
    printf("  %-9s %-12s body hidden %u ticks, tag shown in %u of them\n", label, name, hidden, shown_hidden);
    match_assets_free(a);
    free(a);
}

// The companion bodies (Nana, Luma): never a tag; the leader has one.
static void check_companion(const char *label, s32 mgame, const char *name)
{
    static Sim sim;
    MatchAssets *a = start_named(&sim, mgame, name);
    if (!a) {
        printf("SKIP %s %s: no fighter or stage\n", label, name);
        return;
    }
    World *w = &sim.world;
    u32 others = 0, shown = 0, lead_shown = 0;
    for (u32 n = 0; n < 120; n++) {
        SmPad pad;
        memset(&pad, 0, sizeof pad);
        sim_step_pads(&sim, &pad, 1);
        for (s32 i = 0; i < w->nentities; i++) {
            const Entity *e = &w->entities[i];
            if (e->kind != SM_KIND_FIGHTER || e->fighter.port != 0) continue;
            if (player_is_active(w, e)) { lead_shown += player_tag_shown(w, e); continue; }
            others++;
            if (player_tag_shown(w, e)) shown++;
        }
    }
    CHECK(others > 0, "%s %s: the companion is in play", label, name);
    CHECK(shown == 0, "%s %s: no tag over the companion (%u of %u ticks showed one)", label, name, shown, others);
    CHECK(lead_shown == 120, "%s %s: the leader's tag shows (%u of 120 ticks)", label, name, lead_shown);
    printf("  %-9s %-12s companion in play %u ticks, tagged %u\n", label, name, others, shown);
    match_assets_free(a);
    free(a);
}

int main(int argc, char **argv)
{
    GameDataPaths paths = { { 0 } };
    for (int i = 1; i < argc; i++) (void)gamedata_arg(&paths, argc, argv, &i);
    u32 have = gamedata_open(&paths, GAMEDATA_ALL_GAMES);
    char err[256];
    if (!have) {
        printf("SKIP: no game's data\nfrontend_playertag: ok\n");
        return 0;
    }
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
        check_game(kGames[i].name, kGames[i].g);
    }
    static const struct { s32 g; const char *label, *name; s8 sy; } kHide[] = {
        { MGAME_MELEE, "Melee", "sheik", 127 }, { MGAME_BRAWL, "Brawl", "meta_knight", -127 },
        { MGAME_SM4SH, "Smash 4", "meta_knight", -127 }, { MGAME_SM4SH, "Smash 4", "sheik", 127 },
        { MGAME_ULTIMATE, "Ultimate", "meta_knight", -127 }, { MGAME_ULTIMATE, "Ultimate", "sheik", 127 },
    };
    for (u32 i = 0; i < SM_ARRAY_COUNT(kHide); i++)
        if (have & (1u << kHide[i].g)) check_hidden(kHide[i].label, kHide[i].g, kHide[i].name, kHide[i].sy);
    static const struct { s32 g; const char *label, *name; } kComp[] = {
        { MGAME_MELEE, "Melee", "ice_climbers" }, { MGAME_BRAWL, "Brawl", "ice_climbers" }, { MGAME_SM4SH, "Smash 4", "rosalina" },
        { MGAME_ULTIMATE, "Ultimate", "ice_climbers" }, { MGAME_ULTIMATE, "Ultimate", "rosalina" },
    };
    for (u32 i = 0; i < SM_ARRAY_COUNT(kComp); i++)
        if (have & (1u << kComp[i].g)) check_companion(kComp[i].label, kComp[i].g, kComp[i].name);
    if (s_fail) {
        printf("frontend_playertag: %d failure(s)\n", s_fail);
        return 1;
    }
    printf("frontend_playertag: ok\n");
    return 0;
}
