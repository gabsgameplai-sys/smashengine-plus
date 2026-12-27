// simbench — the sims' per-tick cost and snapshot cost, headless (research/perf/ultimate_sim.md).
//
//   simbench [GAMEDATA_USAGE] --game GAME --stage NAME --fighters F1,F2[,F3,F4] [--ticks T] [--seed S] [--level L] [--reps R]
//            [--rollout K] [--ticks-out FILE] [--no-fold]
//
// One match of 2-4 CPU players (engine/frontend/cpu.c at --level, 9 by default) on the stage, stepped --ticks ticks (3600 by
// default) with the stock rules on (99 stocks). Timed apart: the sim's steps (sim_step_pads), the CPUs' thinking, and at the end
// the snapshot's save, load and checksum (--reps times each, 200 by default). --rollout K also plays the planner's pattern
// (rhythmfight.c): from the end state, load the snapshot and step K ticks, --reps times, and reports a rollout tick's cost.
//
// The fold of every tick's sim_checksum is printed too (and each tick's with --ticks-out), so two builds can be shown to compute
// the same match: an optimisation must leave it unchanged.
//
// Output: one JSON line. Nothing is drawn or played.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <time.h>

#include "assetcache.h"
#include "brawl_fighters.h"
#include "brawl_game.h"
#include "cpu.h"
#include "fsession.h"
#include "fuzz_adapt.h"
#include "gamedata.h"
#include "manifest.h"
#include "melee_game.h"
#undef ATTR
#include "sm4sh_fighters.h"
#include "sm4sh_game.h"
#include "ssb64_game.h"
#include "ssb64_stage.h"
#undef ATTR
#include "ult_fighters.h"
#include "ult_game.h"
#include "ult_lua.h"

#define NP 4

static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1e3 + (double)ts.tv_nsec * 1e-6;
}

static s32 game_by_name(const char *n)
{
    for (s32 g = 1; g < SM_GAME_COUNT; g++)
        if (fuzz_adapter((GameId)g) && !strcmp(fuzz_adapter((GameId)g)->name, n)) return g;
    return -1;
}

static s32 kind_of(s32 game, const char *f)
{
    switch (game) {
    case SM_GAME_MELEE: return melee_kind_from_name(f);
    case SM_GAME_BRAWL:
        if (!strcmp(f, "poketrainer")) f = "pokezenigame";
        for (s32 k = 0; k < BRAWL_NFIGHTERS; k++)
            if (!strcmp(kBrawlFighters[k].name, f)) return kBrawlFighters[k].kind;
        return -1;
    case SM_GAME_SSB64:
        for (s32 k = 0; k < SM_ARRAY_COUNT(kSSB64Chars); k++)
            if (!strcmp(kSSB64Chars[k].name, f)) return k;
        return -1;
    case SM_GAME_SM4SH:
        for (s32 k = 0; k < SM4SH_NKINDS_V117; k++)
            if (!strcmp(kSm4shKindNamesV117[k], f)) return k;
        return -1;
    case SM_GAME_ULTIMATE:
        for (s32 k = 0; k < ULT_NKINDS; k++)
            if (!strcmp(kUltKindNames[k], f)) return k;
        return -1;
    default: return -1;
    }
}

static const char *const kSSB64GrNames[] = { "castle", "sector", "jungle", "zebes", "hyrule", "yoster", "pupupu", "yamabuki", "inishie" };

static s32 stage_of(s32 game, const char *name)
{
    switch (game) {
    case SM_GAME_SSB64:
        for (s32 i = 0; i < SM_ARRAY_COUNT(kSSB64GrNames); i++)
            if (!strcmp(kSSB64GrNames[i], name)) return SSB64_GR_CASTLE + i;
        return -1;
    case SM_GAME_MELEE:
        for (s32 i = 0; i < MATCH_MELEE_STAGES; i++)
            if (!strcmp(match_melee_stage(i), name)) return i;
        return -1;
    case SM_GAME_BRAWL:
        for (s32 i = 0; i < MATCH_BRAWL_STAGES; i++)
            if (!strcmp(match_brawl_stage(i), name)) return i;
        return -1;
    case SM_GAME_SM4SH:
        for (s32 i = 0; i < MATCH_SM4SH_STAGES; i++)
            if (!strcmp(match_sm4sh_stage(i), name)) return i;
        return -1;
    case SM_GAME_ULTIMATE:
        for (s32 i = 0; i < MATCH_ULT_STAGES; i++)
            if (!strcmp(match_ult_stage(i), name)) return i;
        return -1;
    default: return -1;
    }
}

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

static const GameModule *module_of(s32 game)
{
    switch (game) {
    case SM_GAME_SSB64: return &kSSB64Game;
    case SM_GAME_MELEE: return &kMeleeGame;
    case SM_GAME_BRAWL: return &kBrawlGame;
    case SM_GAME_SM4SH: return &kSm4shGame;
    case SM_GAME_ULTIMATE: return &kUltGame;
    default: return NULL;
    }
}

static Sim S;
static CpuBrain s_brain[NP];

static void cpu_pads(World *w, u32 seed, s32 np, s32 level, SmPad *pads)
{
    for (s32 p = 0; p < np; p++) {
        PadFrame f = cpu_think(w, seed, p, level, &s_brain[p]);
        memcpy(&pads[p], &f, sizeof pads[p]);
    }
}

int main(int argc, char **argv)
{
    GameDataPaths gp = { { 0 } };
    const char *gname = NULL, *sname = NULL, *flist = NULL, *ticks_out = NULL;
    long ticks = 3600, reps = 200, rollout = 0;
    u32 seed = 1;
    s32 level = 9;
    bool no_fold = false;   // (--no-fold: no checksum a tick, for counting the steps' instructions alone)
    for (int i = 1; i < argc; i++) {
        if (gamedata_arg(&gp, argc, argv, &i)) continue;
        if (!strcmp(argv[i], "--game") && i + 1 < argc) gname = argv[++i];
        else if (!strcmp(argv[i], "--stage") && i + 1 < argc) sname = argv[++i];
        else if (!strcmp(argv[i], "--fighters") && i + 1 < argc) flist = argv[++i];
        else if (!strcmp(argv[i], "--ticks") && i + 1 < argc) ticks = atol(argv[++i]);
        else if (!strcmp(argv[i], "--seed") && i + 1 < argc) seed = (u32)atol(argv[++i]);
        else if (!strcmp(argv[i], "--level") && i + 1 < argc) level = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--reps") && i + 1 < argc) reps = atol(argv[++i]);
        else if (!strcmp(argv[i], "--rollout") && i + 1 < argc) rollout = atol(argv[++i]);
        else if (!strcmp(argv[i], "--ticks-out") && i + 1 < argc) ticks_out = argv[++i];
        else if (!strcmp(argv[i], "--no-fold")) no_fold = true;
        else {
            fprintf(stderr, "usage: simbench " GAMEDATA_USAGE " --game GAME --stage NAME --fighters F1,F2[,F3,F4] [--ticks T] [--seed S] [--level L] [--reps R] "
                            "[--rollout K] [--ticks-out FILE] [--no-fold]\n");
            return 2;
        }
    }
    const s32 game = gname ? game_by_name(gname) : -1;
    if (game <= 0 || !sname || !flist) {
        fprintf(stderr, "simbench: --game, --stage and --fighters are needed\n");
        return 2;
    }
    char fbuf[256], fname[NP][32];
    s32 kind[NP], np = 0;
    snprintf(fbuf, sizeof fbuf, "%s", flist);
    for (char *sv = NULL, *tk = strtok_r(fbuf, ",", &sv); tk && np < NP; tk = strtok_r(NULL, ",", &sv)) {
        snprintf(fname[np], sizeof fname[np], "%s", tk);
        if ((kind[np] = kind_of(game, tk)) < 0) {
            fprintf(stderr, "simbench: no fighter %s in %s\n", tk, gname);
            return 2;
        }
        np++;
    }
    if (np < 2) {
        fprintf(stderr, "simbench: 2 to 4 fighters\n");
        return 2;
    }
    const s32 stage = stage_of(game, sname);
    if (stage < 0) {
        fprintf(stderr, "simbench: no stage %s in %s\n", sname, gname);
        return 2;
    }
    const u32 want = 1u << mgame_of(game);
    if ((gamedata_open(&gp, want) & want) != want) {
        fprintf(stderr, "simbench: SKIP (no game data for %s)\n", gname);
        return 77;
    }
    MatchKey k;
    memset(&k, 0, sizeof k);
    k.stage_game = game;
    k.stage = stage;
    for (s32 i = 0; i < MATCH_KEY_CHARS; i++) k.kinds[i] = -1;
    const GameModule *gm = module_of(game);
    for (s32 p = 0; p < np; p++) {
        s32 kinds[SM_PLAYER_BODIES], nk = 0;
        kinds[nk++] = kind[p];
        SmBodySpec b[SM_PLAYER_BODIES];
        const u32 nb = gm && gm->bodies ? gm->bodies(kind[p], b, SM_PLAYER_BODIES - 1) : 0;
        for (u32 j = 0; j < nb; j++) kinds[nk++] = b[j].kind;
        for (s32 i = 0; i < nk; i++) {
            bool have = false;
            for (s32 j = 0; j < k.nchars; j++) have |= k.games[j] == game && k.kinds[j] == kinds[i];
            if (have || k.nchars >= MATCH_KEY_CHARS) continue;
            k.games[k.nchars] = game;
            k.kinds[k.nchars++] = kinds[i];
        }
    }
    char err[256];
    u64 hash = 0;
    double asset_ms = 0;
    MatchAssets *A = asset_cache_build_detached(&k, &hash, &asset_ms, err, sizeof err);
    if (!A) {
        fprintf(stderr, "simbench: assets: %s\n", err);
        return 1;
    }
    sim_init(&S, A, seed, SM_MAX_ENTITIES);
    SimSlot slots[NP];
    for (s32 p = 0; p < np; p++) {
        const s32 chr = asset_char_for(A, game, kind[p]);
        if (chr < 0) {
            fprintf(stderr, "simbench: fighter %s isn't in the assets\n", fname[p]);
            return 1;
        }
        slots[p] = (SimSlot){ (CharId)chr, p };
    }
    if (!sim_start_match(&S, slots, np)) {
        fprintf(stderr, "simbench: the match didn't start\n");
        return 1;
    }
    sim_rules_enable(&S, 99);
    for (s32 p = 0; p < np; p++) cpu_reset(&s_brain[p]);
    FILE *tf = ticks_out ? fopen(ticks_out, "w") : NULL;
    SmPad pads[NP];
    double step_ms = 0, cpu_ms = 0, worst = 0;
    long worst_t = -1;
    u64 fold = 0xcbf29ce484222325ull;
    const long brk = getenv("SIMBENCH_TRAP_AT") ? atol(getenv("SIMBENCH_TRAP_AT")) : -1;   // (a debugger's stop before that tick)
    for (long t = 0; t < ticks; t++) {
#ifdef SIGTRAP
        if (t == brk) raise(SIGTRAP);
#else
        (void)brk;
#endif
        const double t0 = now_ms();
        cpu_pads(&S.world, seed, np, level, pads);
        const double t1 = now_ms();
        sim_step_pads(&S, pads, np);
        const double t2 = now_ms();
        cpu_ms += t1 - t0;
        step_ms += t2 - t1;
        if (t2 - t1 > worst) worst = t2 - t1, worst_t = t;
        if (no_fold) continue;
        const u64 c = sim_checksum(&S);
        fold = (fold ^ c) * 0x100000001b3ull;
        if (tf) fprintf(tf, "%ld %016llx\n", t, (unsigned long long)c);
    }
    if (tf) fclose(tf);
    // the snapshot: its size and the save / load / checksum of the end state
    const size_t sz = sim_state_size(&S);
    u8 *buf = malloc(SIM_STATE_MAX);
    double t0 = now_ms();
    for (long r = 0; r < reps; r++) sim_save(&S, buf);
    const double save_us = (now_ms() - t0) * 1e3 / (double)reps;
    t0 = now_ms();
    for (long r = 0; r < reps; r++) sim_load(&S, buf);
    const double load_us = (now_ms() - t0) * 1e3 / (double)reps;
    t0 = now_ms();
    u64 cs = 0;
    for (long r = 0; r < reps; r++) cs ^= sim_checksum(&S) + (u64)r;
    if (cs == 1) fputc(0, stderr);   // (keeps the loop)
    const double sum_us = (now_ms() - t0) * 1e3 / (double)reps;
    double ro_ms = 0;
    u64 ro_fold = 0;
    if (rollout > 0) {   // the planner's pattern: load the base, step K ticks on the CPUs' pads, again
        CpuBrain b0[NP];
        memcpy(b0, s_brain, sizeof b0);
        t0 = now_ms();
        for (long r = 0; r < reps; r++) {
            sim_load(&S, buf);
            memcpy(s_brain, b0, sizeof b0);
            for (long t = 0; t < rollout; t++) {
                cpu_pads(&S.world, seed + (u32)r, np, level, pads);
                sim_step_pads(&S, pads, np);
            }
            ro_fold = (ro_fold ^ sim_checksum(&S)) * 0x100000001b3ull;
        }
        ro_ms = now_ms() - t0;
        sim_load(&S, buf);
    }
    printf("{\"game\":\"%s\",\"stage\":\"%s\",\"fighters\":\"%s\",\"ticks\":%ld,\"entities\":%d,\"assets_ms\":%.0f,\"step_ms\":%.1f,\"ticks_per_s\":%.0f,"
           "\"us_per_tick\":%.1f,\"worst_tick_ms\":%.2f,\"worst_tick\":%ld,\"cpu_ms\":%.1f,\"state_bytes\":%zu,\"save_us\":%.2f,\"load_us\":%.2f,\"checksum_us\":%.2f",
           gname, sname, flist, ticks, S.world.nentities, asset_ms, step_ms, ticks / (step_ms * 1e-3), step_ms * 1e3 / (double)ticks, worst, worst_t, cpu_ms, sz, save_us,
           load_us, sum_us);
    if (rollout > 0)
        printf(",\"rollout\":%ld,\"rollout_us_per_tick\":%.1f,\"rollout_fold\":\"%016llx\"", rollout, ro_ms * 1e3 / (double)(rollout * reps), (unsigned long long)ro_fold);
    printf(",\"stocks_lost\":[");
    for (s32 p = 0; p < np; p++) {
        const Entity *e = player_active_c(&S.world, p);
        printf("%s[%d,%.0f]", p ? "," : "", 99 - S.world.rules.stocks[p], e ? (double)e->fighter.percent : -1.0);
    }
    printf("],\"fold\":\"%016llx\"}\n", (unsigned long long)fold);
    if (game == SM_GAME_ULTIMATE && getenv("ULT_LUA_STATS")) ult_lua_stats_print(stderr, ticks);   // (the interpreter's statistics, ULT_LUA_STATS=1)
    free(buf);
    return 0;
}
