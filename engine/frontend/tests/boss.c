// frontend_boss — Master Hand and Crazy Hand (engine/games/melee/melee_ft_masterhand.c, melee_ft_crazyhand.c, research/melee/boss.md) in matches of
// every game, headless.
//
//   frontend_boss [GAMEDATA_USAGE]
//
// For a fighter of each game (SSB64, Melee, Brawl, Smash 4, Ultimate) with the boss on Melee's Final Destination (MatchKey.boss, melee_boss_start):
//   hurt   the boss's attacks (its own decision code and the subaction scripts' hitboxes) damage the fighter, standing in the open;
//   hit    the fighter's jabs, standing under the boss's resting place, take hit points off it (no reaction: no_kb);
//   resim  a restore-and-resim of 300 ticks mid-fight is byte-identical at every tick;
// with Master Hand (`--boss melee:masterhand`), with both hands (`melee:hands`: Crazy Hand comes when Master Hand is at half and joins the checks:
// it hurts the fighter as well, and the resim covers both) and, for Melee's Fox, with Crazy Hand alone (`melee:crazyhand`).
// SKIPs (passes) without Melee's data and one more game's.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "assetcache.h"
#include "brawl_fighters.h"
#include "gamedata.h"
#include "melee_ft_masterhand.h"
#include "melee_game.h"
#undef ATTR
#include "sm4sh_fighters.h"
#include "sm_sim.h"
#include "ssb64_game.h"
#include "ssb64_stage.h"
#undef ATTR
#include "ult_fighters.h"
#include "ult_game.h"
#include "ult_status.h"

static int s_fail;
#define CHECK(c, ...)                                                                                              \
    do {                                                                                                           \
        if (!(c)) {                                                                                                \
            s_fail++;                                                                                              \
            printf("FAIL: ");                                                                                      \
            printf(__VA_ARGS__);                                                                                   \
            printf("\n");                                                                                          \
        }                                                                                                          \
    } while (0)

typedef struct Ftr { s32 game, kind; const char *name; } Ftr;
static Sim s_sim;
static SmPad s_pad[4];

static u32 mgame_of(s32 game)
{
    switch (game) {
    case SM_GAME_SSB64: return MGAME_SSB64;
    case SM_GAME_MELEE: return MGAME_MELEE;
    case SM_GAME_BRAWL: return MGAME_BRAWL;
    case SM_GAME_SM4SH: return MGAME_SM4SH;
    default: return MGAME_ULTIMATE;
    }
}

static Entity *fighter(void)
{
    World *w = &s_sim.world;
    for (s32 i = 0; i < w->nentities; i++)
        if (w->entities[i].kind == SM_KIND_FIGHTER && w->entities[i].fighter.port == 0) return &w->entities[i];
    return NULL;
}
static void step(s32 n)
{
    for (s32 i = 0; i < n; i++) sim_step_pads(&s_sim, s_pad, 4);
}

static void row(Ftr f, s32 boss)
{
    MatchKey k;
    memset(&k, 0, sizeof k);
    k.stage_game = SM_GAME_MELEE;
    k.stage = 0;
    for (s32 i = 0; i < MATCH_KEY_CHARS; i++) k.kinds[i] = -1;
    k.games[0] = f.game, k.kinds[0] = f.kind, k.nchars = 1;
    k.boss = boss;
    const char *bname = boss == MELEE_BOSS_HANDS + 1 ? "hands" : boss == MELEE_FT_CRAZYHAND + 1 ? "crazyhand" : "masterhand";
    char err[256];
    u64 hash;
    double ms;
    MatchAssets *a = asset_cache_build_detached(&k, &hash, &ms, err, sizeof err);
    if (!a) {
        printf("  %s: no assets (%s)\n", f.name, err);
        return;
    }
    s32 c = asset_char_for(a, f.game, f.kind), bk[2], nb = melee_boss_kinds(boss, bk);
    CharId bc[2] = { 0, 0 };
    bool have = c >= 0 && nb > 0;
    for (s32 b = 0; b < nb; b++) {
        s32 x = asset_char_for(a, SM_GAME_MELEE, bk[b]);
        have &= x >= 0;
        bc[b] = (CharId)(x < 0 ? 0 : x);
    }
    CHECK(have, "%s: character missing from the assets", f.name);
    if (!have) return;
    sim_init(&s_sim, a, 1, SM_MAX_ENTITIES);
    SimSlot sl[1] = { { (CharId)c, 0 } };
    CHECK(sim_start_match(&s_sim, sl, 1), "%s: no start", f.name);
    sim_rules_enable(&s_sim, 3);   // (the stock rules: the boss's Jet leaves the blast zone and must not be KO'd)
    Entity *boss_e = melee_boss_start(&s_sim.world, boss, bc, 2, 0);
    CHECK(boss_e != NULL, "%s: no boss", f.name);
    if (!boss_e) return;
    bool two = boss == MELEE_BOSS_HANDS + 1;
    memset(s_pad, 0, sizeof s_pad);
    step(200);
    f32 p0 = fighter()->fighter.percent;
    s32 hp0 = melee_boss_hp(&s_sim.world, NULL);
    CHECK(hp0 == 300, "%s: stamina %d, not the Normal level's 300", f.name, (int)hp0);
    Entity *crazy = melee_boss_hand(&s_sim.world, MELEE_FT_CRAZYHAND);
    if (two) {   // Crazy Hand comes when Master Hand is at half: hurt it so
        CHECK(crazy && crazy->kind == SM_KIND_DORMANT, "%s: Crazy Hand is in play from the start", f.name);
        boss_e->fighter.percent = 151.0F;
        step(2);
        CHECK(crazy && crazy->kind == SM_KIND_FIGHTER, "%s: Crazy Hand did not come at half", f.name);
        CHECK(melee_boss_hand_hp(&s_sim.world, MELEE_FT_CRAZYHAND, NULL) == 300, "%s: Crazy Hand's stamina", f.name);
        p0 = fighter()->fighter.percent;
    }
    if (getenv("KBP")) {
        f32 pct = (f32)atof(getenv("KBP"));
        World *w = &s_sim.world;
        Entity *fi = fighter();
        Entity fox0 = *fi;
        s32 fi_idx = (s32)(fi - w->entities);
        int hit = 0;
        for (int t = 0; t < 25000; t++) {
            step(1);
            fi = &w->entities[fi_idx];
            if (hit || (t > 0 && fi->sm.id != fox0.sm.id)) { *fi = fox0; hit = 0; }
            for (u32 i = 0; i < w->hitlog.n; i++) {
                HitEvent *e = &w->hitlog.ev[i];
                if (e->kind != SM_HEV_DAMAGE || e->attacker < 0 || &w->entities[e->attacker] != boss_e) continue;
                hit = 1;
                printf("%s t=%d st=%d dmg=%.2f kb=%.2f ang=%.0f launch=(%.2f,%.2f)\n", f.name, t, (int)boss_e->sm.id, e->damage, e->knockback, e->launch_angle, e->launch.x, e->launch.y);
            }
            fi->fighter.percent = pct;
        }
        return;
    }
    // hurt: the fighter stands still while the hand goes through its entry and attacks
    bool hurt = false;
    s32 attacks = 0, last = -1;
    for (s32 t = 0; t < 4000 && !(hurt && attacks >= 3); t++) {
        step(1);
        Entity *fi = fighter();
        if (!fi) {   // (knocked out)
            hurt = true;
            break;
        }
        hurt = hurt || fi->fighter.percent > p0;
        if (boss_e->sm.id != last && boss_e->sm.id > MS_COUNT + 2 && boss_e->sm.id != 389 && boss_e->sm.id != 390 && boss_e->sm.id != 341 && boss_e->sm.id != 342) attacks++;
        last = boss_e->sm.id;
        if (fi->fighter.percent > 120.0F) break;
    }
    CHECK(hurt, "%s: the boss never hurt the fighter", f.name);
    // resim from mid-fight
    size_t n = sim_state_size(&s_sim);
    u8 *snap = malloc(n);
    sim_save(&s_sim, snap);
    u64 sums[300];
    for (s32 t = 0; t < 300; t++) step(1), sums[t] = sim_checksum(&s_sim);
    sim_load(&s_sim, snap);
    s32 bad = -1;
    for (s32 t = 0; t < 300 && bad < 0; t++) {
        step(1);
        if (sim_checksum(&s_sim) != sums[t]) bad = t;
    }
    CHECK(bad < 0, "%s: the resim differs at tick %d", f.name, (int)bad);
    free(snap);
    // hit: the jabs reach it (the fighter walks under its waiting place and jabs)
    s32 hp1 = melee_boss_hp(&s_sim.world, NULL);
    bool hit = false, ko = false;
    s32 gone = 0;
    for (s32 t = 0; t < (two ? 9000 : 3000) && !hit && !ko; t++) {
        Entity *fi = s_sim.world.rules.out[0] ? NULL : fighter();   // (out: a game with GameModule.last_stock_ending keeps the body in Standby)
        if (!fi) {   // (knocked off the stage by the hands, which launch hard at any percent: the stock rules take it from there)
            ko = ++gone > 600;
            step(1);
            continue;
        }
        gone = 0;
        if (two) fi->fighter.percent = 0.0F;
        f32 dx = boss_e->posture.pos.x - fi->posture.pos.x * xg_unit_ratio(&s_sim.world, fi, boss_e);
        memset(s_pad, 0, sizeof s_pad);
        if (dx > 12.0F || dx < -12.0F) s_pad[0].sx = dx > 0 ? 90 : -90;
        else s_pad[0].buttons = (t % 12) < 2 ? SM_PAD_A : 0;
        step(1);
        hit = melee_boss_hp(&s_sim.world, NULL) < hp1;
    }
    CHECK(boss_e->kind == SM_KIND_FIGHTER, "%s: the boss left play", f.name);
    CHECK(hit || ko, "%s: the fighter never took hit points off the boss", f.name);
    printf("  %-16s %-10s hurt %s (%d attacks), jabs %s (stamina %d), resim %s\n", f.name, bname, hurt ? "yes" : "NO", (int)attacks, hit ? "yes" : ko ? "(knocked out)" : "NO",
           (int)melee_boss_hp(&s_sim.world, NULL), bad < 0 ? "identical" : "DIFFERS");
    match_assets_free(a);
    free(a);
}

int main(int argc, char **argv)
{
    GameDataPaths gp;
    memset(&gp, 0, sizeof gp);
    for (int i = 1; i < argc; i++) gamedata_arg(&gp, argc, argv, &i);
    u32 all = (1u << MGAME_SSB64) | (1u << MGAME_MELEE) | (1u << MGAME_BRAWL) | (1u << MGAME_SM4SH) | (1u << MGAME_ULTIMATE);
    u32 have = gamedata_open(&gp, all);
    if (!(have & (1u << MGAME_MELEE))) {
        printf("SKIP (Melee's data is needed)\n");
        return 0;
    }
    Ftr fs[5] = { { SM_GAME_SSB64, 0, "ssb64:mario" }, { SM_GAME_MELEE, -1, "melee:fox" }, { SM_GAME_BRAWL, 0, "brawl:mario" },
                  { SM_GAME_SM4SH, 1, "sm4sh:mario" }, { SM_GAME_ULTIMATE, 0, "ultimate:mario" } };
    fs[1].kind = melee_kind_from_name("fox");
    for (s32 k = 0; k < SM_ARRAY_COUNT(kSSB64Chars); k++)
        if (!strcmp(kSSB64Chars[k].name, "mario")) fs[0].kind = k;
    for (s32 k = 0; k < BRAWL_NFIGHTERS; k++)
        if (!strcmp(kBrawlFighters[k].name, "mario")) fs[2].kind = kBrawlFighters[k].kind;
    for (s32 k = 0; k < SM4SH_NKINDS_V117; k++)
        if (!strcmp(kSm4shKindNamesV117[k], "mario")) fs[3].kind = k;
    for (s32 k = 0; k < ULT_NKINDS; k++)
        if (!strcmp(kUltKindNames[k], "mario")) fs[4].kind = k;
    for (u32 fi = 0; fi < 5; fi++)
        if (have & (1u << mgame_of(fs[fi].game))) row(fs[fi], MELEE_FT_MASTERHAND + 1), row(fs[fi], MELEE_BOSS_HANDS + 1);
    row(fs[1], MELEE_FT_CRAZYHAND + 1);
    printf(s_fail ? "FAIL (%d)\n" : "PASS\n", s_fail);
    return s_fail ? 1 : 0;
}
