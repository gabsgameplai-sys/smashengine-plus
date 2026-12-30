// frontend_idlewait — the idle animations' rule in the games that have one (Brawl, Smash 4, Ultimate; SSB64 and Melee have a
// single Wait): Fox and Mario each stand untouched for three minutes on their game's default stage, as the frontend starts a
// match, and every end of the plain wait's loop is counted with what plays next.
//   - a variant (Wait2, Wait3, ...) is followed by the plain wait again, never by a variant (the games' traces: Smash 4's
//     idle_wait_fox_mario and 1583 other Fox recordings, Ultimate's 3318; Brawl's switch only draws while the base plays);
//   - the share of the plain wait's loop ends that start a variant is the game's (claims brawl.rng.idle-motion,
//     sm4sh.rng.wait-motion, ult.rng.wait-motion), within the binomial spread of the count.
// SKIPs (passes) a game without data. `--verbose` prints every change of the idle motion.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "assetcache.h"
#include "brawl_game.h"
#include "fsession.h"
#include "gamedata.h"
#include "manifest.h"
#include "sm4sh_game.h"
#include "ult_game.h"
#include "ult_hash.h"
#include "ult_status.h"

static Manifest s_manifest;
static SessionContent s_content;
static int s_fail;
static bool s_verbose;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); s_fail++; } } while (0)

static MatchAssets *build(s32 mgame, const char *name, s32 *kind_out)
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
    char err[256];
    u64 hash;
    double ms;
    MatchAssets *a = asset_cache_build_detached(&k, &hash, &ms, err, sizeof err);
    if (!a) printf("  (no assets: %s)\n", err);
    *kind_out = s_content.roster[r].kind;
    return a;
}

// The fighter's idle state now: in its game's Wait status, the motion (an id comparable within the game) and its frame.
static bool idle_motion(const World *w, const Entity *e, u64 *motion, f32 *frame)
{
    switch (e->game) {
    case SM_GAME_BRAWL: {
        const BrawlExt *x = brawl_cext(e);
        *motion = (u64)(s64)x->motion, *frame = x->frame;
        return x->status == BST_WAIT;
    }
    case SM_GAME_SM4SH: {
        const Sm4shExt *x = sm4sh_cext(e);
        *motion = (u64)(s64)x->motion, *frame = x->frame;
        return x->status == S4ST_WAIT;
    }
    case SM_GAME_ULTIMATE: {
        const UltExt *x = ult_cext(e);
        const UltMotionDef *m = ult_motion_def(w, e, x->motion);
        *motion = m ? m->kind : 0, *frame = x->frame;
        return x->status == UST_WAIT;
    }
    default: return false;
    }
}

// The game's share of the plain wait's loop ends that start a variant, per fighter (the measured rule; see the claims above).
typedef struct { s32 mgame; const char *fighter; f32 share; } Want;
static const Want kWant[] = {
    // Brawl: Wait1's own switch (brawl_psa.c decide_switch) against the fighter's table; the Dolphin traces' share (Fox 1540 of
    // 5393 loop ends, Mario 144 of 514; Fox's table Wait1 70 / Wait2 15 / Wait3 15, claim brawl.rng.idle-motion)
    { MGAME_BRAWL, "fox", 0.29F }, { MGAME_BRAWL, "mario", 0.28F },
    // Smash 4: the Cemu recording idle_wait_fox_mario (Fox 25 of 54, Mario 27 of 85), the tables' 0.50 and 0.30
    { MGAME_SM4SH, "fox", 0.46F }, { MGAME_SM4SH, "mario", 0.32F },
    // Ultimate: the Switch traces (Fox 5925 of 11525, Mario 1085 of 3249), wait_anim_table's 0.50 and 0.30
    { MGAME_ULTIMATE, "fox", 0.51F }, { MGAME_ULTIMATE, "mario", 0.33F },
};

static void check_fighter(const char *label, const Want *wt)
{
    s32 kind;
    MatchAssets *a = build(wt->mgame, wt->fighter, &kind);
    if (!a) {
        printf("SKIP %s %s: no fighter or stage\n", label, wt->fighter);
        return;
    }
    static Sim sim;
    sim_init(&sim, a, 11, SM_MAX_ENTITIES);
    SimSlot slot = { (CharId)asset_char_for(a, fsession_sm_game(wt->mgame), kind), 0 };
    CHECK(sim_start_match(&sim, &slot, 1), "%s %s: spawn", label, wt->fighter);
    sim_rules_enable(&sim, 4);
    sim_countdown_enable(&sim);
    World *w = &sim.world;
    const Entity *e = &w->entities[0];
    SmPad pad;
    memset(&pad, 0, sizeof pad);
    while (w->tick < w->go_tick + 30) sim_step_pads(&sim, &pad, 1);
    const u32 ticks = 3u * 60u * 60u;
    // the plain wait: Brawl's subaction 0 (Wait1), Smash 4's motion kind 0 (Wait1), Ultimate's "wait"
    const u64 base = wt->mgame == MGAME_ULTIMATE ? ult_hash40("wait") : 0;
    u64 prev = 0;
    f32 prev_frame = 0.0F;
    bool was_idle = false;
    u32 loops = 0, variants = 0, chains = 0, idle_ticks = 0, variant_ticks = 0;
    for (u32 n = 0; n < ticks; n++) {
        sim_step_pads(&sim, &pad, 1);
        u64 mo;
        f32 fr;
        const bool idle = idle_motion(w, e, &mo, &fr);
        if (!idle) {
            was_idle = false;
            continue;
        }
        idle_ticks++;
        if (mo != base) variant_ticks++;
        if (was_idle && (mo != prev || fr + 0.5F < prev_frame)) {   // a motion's end: another motion, or the same one again
            if (prev == base) {
                loops++;
                if (mo != base) variants++;
            } else if (mo != base) {
                chains++;
            }
            if (s_verbose && mo != prev) printf("    t%u %llx -> %llx\n", w->tick, (unsigned long long)prev, (unsigned long long)mo);
        }
        prev = mo, prev_frame = fr, was_idle = true;
    }
    const f32 share = loops ? (f32)variants / (f32)loops : 0.0F;
    printf("  %-9s %-6s idle %u of %u ticks (%.0f%% in a variant), %u plain loop ends, %u started a variant (%.2f), %u variant -> variant\n",
           label, wt->fighter, idle_ticks, ticks, idle_ticks ? 100.0 * variant_ticks / idle_ticks : 0.0, loops, variants, (double)share, chains);
    CHECK(idle_ticks > ticks * 9u / 10u, "%s %s: stands idle (%u of %u ticks in Wait)", label, wt->fighter, idle_ticks, ticks);
    CHECK(loops >= 20, "%s %s: the plain wait loops (%u ends)", label, wt->fighter, loops);
    CHECK(chains == 0, "%s %s: a variant goes back to the plain wait (%u went to another variant)", label, wt->fighter, chains);
    if (wt->share >= 0.0F && loops) {
        // four standard deviations of the binomial count
        const f32 sd = sqrtf(wt->share * (1.0F - wt->share) / (f32)loops);
        CHECK(fabsf(share - wt->share) <= 4.0F * sd + 0.02F, "%s %s: %.2f of the plain wait's loop ends start a variant, the game's %.2f (+- %.2f)",
              label, wt->fighter, (double)share, (double)wt->share, (double)(4.0F * sd + 0.02F));
    }
    match_assets_free(a);
    free(a);
}

int main(int argc, char **argv)
{
    GameDataPaths paths = { { 0 } };
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--verbose")) s_verbose = true;
        else (void)gamedata_arg(&paths, argc, argv, &i);
    }
    u32 have = gamedata_open(&paths, GAMEDATA_ALL_GAMES);
    char err[256];
    if (!have) {
        printf("SKIP: no game's data\nfrontend_idlewait: ok\n");
        return 0;
    }
    if (manifest_load(&s_manifest, SM_SOURCE_DIR "/data/fighters.toml", err, sizeof err) ||
        session_content_load(&s_content, &s_manifest, have, err, sizeof err)) {
        printf("FAIL: content: %s\n", err);
        return 1;
    }
    for (u32 i = 0; i < SM_ARRAY_COUNT(kWant); i++) {
        const s32 g = kWant[i].mgame;
        const char *label = g == MGAME_BRAWL ? "Brawl" : g == MGAME_SM4SH ? "Smash 4" : "Ultimate";
        if (!(have & (1u << g))) {
            printf("SKIP %s: no data\n", label);
            continue;
        }
        check_fighter(label, &kWant[i]);
    }
    if (s_fail) {
        printf("frontend_idlewait: %d failure(s)\n", s_fail);
        return 1;
    }
    printf("frontend_idlewait: ok\n");
    return 0;
}
