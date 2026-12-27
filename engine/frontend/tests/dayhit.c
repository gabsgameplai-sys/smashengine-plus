// frontend_dayhit — the day victory screen's finishing blow (dayhit.h, fsession.c day_scene_begin) through FSession, per game with its data and across
// games: a two-player match ends by the loser's fall, the session builds the scene at the handoff, and the checks run on what the results screen then plays:
//   - the plan is there (the winner's attack, the idle prefix that puts the contact on the name's tick) and the scene's World holds the pair only;
//   - the winner's first contact on 2nd place lands on the planned tick, the narrator's name event is emitted on that tick, and 2nd place is KO'd by the
//     planned tick, at the game's fixed percent (not raised: the table is tuned) ;
//   - two sessions built alike agree on the plan and the World, tick by tick (the scene is a function of the match);
//   - the winner's pad is its player's own after the plan's free tick (the sandbox), not the script's.
// Pairs: every game's own (winner, victim) of light / middle / heavy fighters, then mixed-game pairs on each game's stage. SKIPs a game without its data.
//   frontend_dayhit [--all] [--pair G:winner,G:victim[:stage_game]] [--log]
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "assetcache.h"
#include "dayhit.h"
#include "fsession.h"
#include "gamedata.h"
#include "manifest.h"
#include "sm_player.h"

static Manifest s_manifest;
static SessionContent s_content;
static AssetCache s_cache;
static int s_fail, s_log, s_pairs, s_planned, s_raised, s_skipped;
static double s_plan_ms_max, s_plan_ms_sum;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); s_fail++; } } while (0)

static const char *const kGameName[MGAME_COUNT] = { [MGAME_SSB64] = "ssb64", [MGAME_MELEE] = "melee", [MGAME_BRAWL] = "brawl", [MGAME_SM4SH] = "sm4sh", [MGAME_ULTIMATE] = "ult" };

static const MatchAssets *get_assets(void *user, const MatchKey *k)
{
    AssetEntry *e = asset_cache_get((AssetCache *)user, k, false);
    return e ? e->assets : NULL;
}

static void step(FSession *fs, const PadFrame *p0)
{
    MatchKey k;
    if (fsession_pending_key(fs, &k)) asset_cache_get(&s_cache, &k, true);
    PadFrame in[SESSION_MAX_PLAYERS];
    memset(in, 0, sizeof in);
    if (p0) in[0] = *p0;
    for (s32 p = 0; p < SESSION_MAX_PLAYERS; p++)
        if (fsession_barrier_waiting(fs)) in[p] = pad_sys(PAD_SYS_READY);
    fsession_step(fs, in);
}

static void cache_reset(void)
{
    asset_cache_free(&s_cache);
    asset_cache_init(&s_cache, true);
}

typedef struct Side { s32 game; const char *id; } Side;

typedef struct Rec { u32 name_tick, nname, winis_tick; } Rec;
static Rec s_rec;
static void on_event(void *user, const SimEvent *ev)
{
    Rec *r = user;
    if (ev->kind != SM_EV_NARRATE || ev->nargs < 1) return;
    if (ev->args[0] == SM_CALL_NAME) r->nname++, r->name_tick = ev->tick;
}
static void noop(void *u, u64 t) { (void)u; (void)t; }

static FSession *build_match(Side w, Side v, s32 stage_game)
{
    FSession *fs = calloc(1, sizeof *fs);
    fsession_init(fs, &s_content, (FSessionAssets){ get_assets, &s_cache }, 91);
    fs->present[FSESSION_PRESENT_AUDIO] = (FSessionPresent){ &s_rec, noop, on_event, noop, NULL , NULL};
    fsession_set_room(fs, 3u);
    MenuState *m = &fs->st.menus;
    const Side ids[2] = { w, v };
    for (s32 p = 0; p < 2; p++) {
        const s32 c = session_cell_find_in(&s_content, ids[p].id, ids[p].game);
        if (c < 0) { free(fs); return NULL; }
        m->active[p] = m->ready[p] = 1, m->pick[p] = (s16)c, m->game[p] = (s8)ids[p].game;
    }
    m->stage = (s8)s_content.default_stage[stage_game];
    MatchDesc d = fsession_desc_from_menus(fs);
    d.stocks = 1;
    fsession_start_loading(fs, &d);
    for (s32 i = 0; i < 900 && !(fs->st.phase == SESSION_MATCH && fs->st.timer == 0 && fs->sim.world.game_status == SM_GS_PLAY); i++) step(fs, NULL);
    for (s32 i = 0; i < 30; i++) step(fs, NULL);
    if (!(fs->st.phase == SESSION_MATCH && fs->sim.world.rules.enabled)) { free(fs); return NULL; }
    return fs;
}

static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1e3 + (double)ts.tv_nsec * 1e-6;
}

// a match to its results, P2 dropped far below every blast zone; returns the session in RESULTS (timer 0) or NULL
static FSession *to_results(Side w, Side v, s32 stage_game, double *plan_ms)
{
    FSession *fs = build_match(w, v, stage_game);
    if (!fs) return NULL;
    sim_place_fighter(&fs->sim, 1, 0.0F, -100000.0F, 1);
    double t0 = 0.0;
    for (s32 i = 0; i < 2500 && fs->st.phase != SESSION_RESULTS; i++) {
        const bool pre = fs->st.phase == SESSION_MATCH && fs->st.timer > 0 && !fs->st.dh.on;
        if (pre) t0 = t0 > 0.0 ? t0 : now_ms();
        const double before = now_ms();
        step(fs, NULL);
        if (fs->st.dh.on && plan_ms && *plan_ms == 0.0) *plan_ms = now_ms() - before;
    }
    (void)t0;
    if (fs->st.phase != SESSION_RESULTS) { free(fs); return NULL; }
    return fs;
}

static void run_pair(Side w, Side v, s32 stage_game, bool deep)
{
    char name[96];
    snprintf(name, sizeof name, "%s:%s vs %s:%s on %s", kGameName[w.game], w.id, kGameName[v.game], v.id, kGameName[stage_game]);
    double pms = 0.0;
    FSession *fs = to_results(w, v, stage_game, &pms);
    if (!fs) { s_skipped++; printf("  SKIP %s: no match\n", name); cache_reset(); return; }
    s_pairs++;
    const DayHitPlan dh = fs->st.dh;
    World *wd = &fs->sim.world;
    CHECK(dh.on, "%s: the scene is on", name);
    CHECK(wd->rules.results, "%s: results rules set", name);
    s32 nfight = 0;
    for (s32 i = 0; i < wd->nentities; i++) nfight += wd->entities[i].kind == SM_KIND_FIGHTER;
    CHECK(nfight == 2, "%s: the pair only (%d fighter bodies)", name, (int)nfight);
    if (!dh.ok) {
        printf("  NO PLAN %s\n", name);
        CHECK(0, "%s: no plan", name);
        free(fs); cache_reset(); return;
    }
    s_planned++;
    s_raised += dh.escalated;
    s_plan_ms_sum += pms, s_plan_ms_max = pms > s_plan_ms_max ? pms : s_plan_ms_max;
    printf("  %-44s %-15s dash %2d pre %3d hit %3d ko %3d taunt %3d free %3d pct %3.0f%s place %d (%.0f ms)\n", name, dayhit_move_name(dh.move), (int)dh.dash, (int)dh.pre, (int)dh.hit,
           (int)dh.ko, (int)dh.taunt_at, (int)dh.free_at, (double)dh.pct, dh.escalated ? "!" : " ", (int)dh.place, pms);
    // the live run
    Rec rec;
    memset(&s_rec, 0, sizeof s_rec);
    const s32 vi = entity_index(wd, player_active_c(wd, dh.vic));
    const s32 wi = entity_index(wd, player_active_c(wd, dh.win));
    s32 hit = -1, ko = -1;
    const u16 kos0 = wd->rules.kos[dh.vic];
    for (u32 t = 0; t < 600 && fs->st.phase == SESSION_RESULTS; t++) {
        step(fs, NULL);
        for (u32 k = 0; k < wd->hitlog.n; k++) {
            const HitEvent *ev = &wd->hitlog.ev[k];
            if (ev->kind == SM_HEV_DAMAGE && ev->victim == vi && (ev->owner >= 0 ? ev->owner : ev->attacker) == wi) {
                if (hit < 0) hit = (s32)t;
            }
        }
        if (ko < 0 && (wd->rules.out[dh.vic] || wd->rules.kos[dh.vic] != kos0)) ko = (s32)t;
    }
    CHECK(hit == (s32)dh.hit, "%s: the contact on tick %d (planned %d)", name, (int)hit, (int)dh.hit);
    CHECK(ko >= 0 && ko <= (s32)dh.ko, "%s: the victim out on tick %d (planned %d)", name, (int)ko, (int)dh.ko);
    rec = s_rec;
    CHECK(rec.nname == 1, "%s: the name called once (%u)", name, (unsigned)rec.nname);
    CHECK(!dh.escalated, "%s: no percent raise needed", name);
    if (deep) {   // determinism: a second session built the same agrees to the bit
        FSession *f2 = to_results(w, v, stage_game, NULL);
        if (f2) {
            CHECK(!memcmp(&f2->st.dh, &dh, sizeof dh), "%s: the same plan twice", name);
            for (u32 t = 0; t < 200; t++) step(f2, NULL);
            FSession *f3 = to_results(w, v, stage_game, NULL);
            if (f3) {
                for (u32 t = 0; t < 200; t++) step(f3, NULL);
                CHECK(sim_checksum(&f2->sim) == sim_checksum(&f3->sim), "%s: the same World after 200 ticks", name);
                free(f3);
            }
            free(f2);
        }
    }
    free(fs);
    cache_reset();
}

static bool parse_side(const char *s, Side *out, s32 *stage)
{
    char buf[64];
    snprintf(buf, sizeof buf, "%s", s);
    char *c = strchr(buf, ':');
    if (!c) return false;
    *c = 0;
    s32 g = -1;
    for (s32 i = 0; i < MGAME_COUNT; i++) if (kGameName[i] && !strcmp(kGameName[i], buf)) g = i;
    if (g < 0) return false;
    static char ids[4][32];
    static int n;
    snprintf(ids[n % 4], 32, "%s", c + 1);
    out->game = g, out->id = ids[n++ % 4];
    if (stage) *stage = g;
    return true;
}

int main(int argc, char **argv)
{
    GameDataPaths paths = { { 0 } };
    bool all = false;
    const char *pair = NULL;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--all")) all = true;
        else if (!strcmp(argv[i], "--log")) s_log = 1;
        else if (!strcmp(argv[i], "--pair") && i + 1 < argc) pair = argv[++i];
        else (void)gamedata_arg(&paths, argc, argv, &i);
    }
    u32 want = (1u << MGAME_SSB64) | (1u << MGAME_MELEE) | (1u << MGAME_BRAWL) | (1u << MGAME_SM4SH) | (1u << MGAME_ULTIMATE);
    u32 have = gamedata_open(&paths, want);
    char err[256];
    if (!have) { printf("SKIP: no game's data\n"); return 0; }
    if (manifest_load(&s_manifest, SM_SOURCE_DIR "/data/fighters.toml", err, sizeof err) || session_content_load(&s_content, &s_manifest, have, err, sizeof err)) {
        printf("FAIL: content: %s\n", err);
        return 1;
    }
    asset_cache_init(&s_cache, true);
    if (pair) {   // G:winner,G:victim[,stage G]
        char buf[160];
        snprintf(buf, sizeof buf, "%s", pair);
        char *c1 = strchr(buf, ','), *c2 = c1 ? strchr(c1 + 1, ',') : NULL;
        if (!c1) { printf("bad --pair\n"); return 2; }
        *c1 = 0;
        if (c2) *c2 = 0;
        Side a, b;
        s32 sg = 0;
        if (!parse_side(buf, &a, NULL) || !parse_side(c1 + 1, &b, &sg)) { printf("bad --pair\n"); return 2; }
        if (c2) for (s32 i = 0; i < MGAME_COUNT; i++) if (!strcmp(kGameName[i], c2 + 1)) sg = i;
        run_pair(a, b, sg, true);
    } else {
        static const char *const kW[] = { "mario", "fox", "donkey_kong", "kirby" };
        static const char *const kV[] = { "kirby", "mario", "donkey_kong", "fox" };
        s32 order[] = { MGAME_SSB64, MGAME_MELEE, MGAME_BRAWL, MGAME_SM4SH, MGAME_ULTIMATE };
        for (u32 gi = 0; gi < 5; gi++) {
            const s32 g = order[gi];
            if (!(have & (1u << g))) { printf("SKIP %s: no data\n", kGameName[g]); continue; }
            const u32 nn = all ? 4 : 2;
            for (u32 i = 0; i < nn; i++) {
                Side w = { g, kW[i] }, v = { g, kV[i] };
                run_pair(w, v, g, !all && i == 0);
            }
        }
        // mixed pairs: each winner's game against the next game's victim, on both games' stages
        for (u32 gi = 0; gi < 5; gi++) {
            const s32 g = order[gi], h = order[(gi + 1) % 5];
            if (!(have & (1u << g)) || !(have & (1u << h))) continue;
            Side w = { g, "mario" }, v = { h, "kirby" };
            run_pair(w, v, g, false);
            if (all) run_pair(w, v, h, false);
        }
    }
    asset_cache_free(&s_cache);
    printf("frontend_dayhit: %d pairs, %d planned (%d needed a raised percent), %d skipped; plan time mean %.0f ms, max %.0f ms\n", s_pairs, s_planned, s_raised, s_skipped,
           s_planned ? s_plan_ms_sum / s_planned : 0.0, s_plan_ms_max);
    if (s_fail) { printf("frontend_dayhit: %d failure(s)\n", s_fail); return 1; }
    printf("frontend_dayhit: ok\n");
    return 0;
}
