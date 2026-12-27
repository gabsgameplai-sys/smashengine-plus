// frontend_laststock — the last stock's KO through FSession as the app runs a match (GameModule.last_stock_ending), per game with its data:
// Mario vs Mario with one stock each, P2 dropped below the blast zone after GO.
//   Smash 4 / Ultimate: the KO puts P2 out at once (MatchRules.out, the stats' elimination order) but its body stays in the game's own flow, Dead then
//             Standby, never revived (through the victory lap too); GAME! (the decision: the GAME timer starts) comes when the game shows its sign:
//             Ultimate on the step that writes the first Standby record, 1 tick after the KO's (ge_place: Dead at 201, GAME! zooming in at 202);
//             Smash 4 on the step that writes Standby frame 14, 15 ticks after the KO's (the game's sign about 15 frames after the Dead record, its
//             10-frame freeze counted; tests/sm4sh/stock_last_fall). Then the lap, the handoff (the loser's body put away) and the results with P1 the winner
//             (claims ult.rules.game-sequence, sm4sh.rules.last-stock-end).
//   SSB64 / Melee / Brawl: unchanged, the body leaves the match at the KO and the game is decided on that tick.
// Then, for Smash 4 (Ultimate's finish camera is off since 2026-12-24; its checks stay for a better one), the final blow (ui/vtrans.h VTC_*): P1's forward smash (the C-stick) on P2 at 300%, the game's own KO check at the
// hit (GameModule.ko_predict) starts the stage game's close-up on the hit's step: Ultimate's finish camera steps the sim on the game's records
// (ge_hit: 8 at full pace, 5 at an eighth, the cut, 2 at a quarter), GAME! comes up under it, and the lap after the decision has no full-pace
// records left (the sign was up 16 ticks); Smash 4's zoom keeps the pace. Without the close-up (the placement above) Ultimate's lap runs its 16
// full-pace records first (ge_place 203 .. 218), then the 25 at a quarter.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "assetcache.h"
#include "sm_kopredict.h"
#include "sm_sim.h"
#include "fsession.h"
#include "gamedata.h"
#include "manifest.h"
#include "sm_player.h"
#include "ui/mlgcine.h"

static Manifest s_manifest;
static SessionContent s_content;
static AssetCache s_cache;
static int s_fail;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); s_fail++; } } while (0)

// wait: ticks from the KO's to the decision; end: the match end's presentation (ui/vtrans.h VTE_*, day: the stage game's own for Smash 4 and
// Ultimate); lap: the sim steps of the victory lap (the engine's every lap tick; Ultimate's 16 records at full pace, then 25 at a quarter pace;
// Smash 4's 10-frame freeze, 11 records, then 19 at a quarter pace: Standby frames 15 .. 44); closeup: the final blow's (VTC_*)
typedef struct Game { s32 mgame; const char *name; s32 wait; u32 end; s32 lap; u32 closeup; } Game;
static const Game kGames[] = { { MGAME_SSB64, "SSB64", 0, VTE_ENGINE, (s32)VT_LAP_END, VTC_NONE }, { MGAME_MELEE, "Melee", 0, VTE_ENGINE, (s32)VT_LAP_END, VTC_NONE },
                               { MGAME_BRAWL, "Brawl", 0, VTE_ENGINE, (s32)VT_LAP_END, VTC_NONE }, { MGAME_SM4SH, "Smash 4", 15, VTE_SM4SH, 30, VTC_SM4SH },
                               { MGAME_ULTIMATE, "Ultimate", 1, VTE_ULT, 16 + 25, VTC_NONE } };   // (its finish camera is off: vtrans.c, 2026-12-24)

static const MatchAssets *get_assets(void *user, const MatchKey *k)
{
    AssetEntry *e = asset_cache_get((AssetCache *)user, k, false);
    return e ? e->assets : NULL;
}

static PadFrame s_p1;   // P1's pad on the next steps (the final blow's smash)

static void step(FSession *fs)
{
    MatchKey k;
    if (fsession_pending_key(fs, &k)) asset_cache_get(&s_cache, &k, true);
    PadFrame in[SESSION_MAX_PLAYERS];
    memset(in, 0, sizeof in);
    in[0] = s_p1;
    for (s32 p = 0; p < SESSION_MAX_PLAYERS; p++)
        if (fsession_barrier_waiting(fs)) in[p] = pad_sys(PAD_SYS_READY);
    fsession_step(fs, in);
}

// A Mario (P1) vs `victim` (P2) match on content stage `stage` (-1: the game's default), `stocks` each, in play; cpu: both CPU players at that level.
static FSession *build_match(const Game *g, const char *victim, s32 stage, s32 stocks, s32 cpu)
{
    FSession *fs = calloc(1, sizeof *fs);
    fsession_init(fs, &s_content, (FSessionAssets){ get_assets, &s_cache }, 91);
    fsession_set_room(fs, 3u);
    MenuState *m = &fs->st.menus;
    const char *ids[2] = { "mario", victim };
    for (s32 p = 0; p < 2; p++) m->active[p] = m->ready[p] = 1, m->pick[p] = (s16)session_cell_find_in(&s_content, ids[p], g->mgame), m->game[p] = (s8)g->mgame;
    m->stage = (s8)(stage >= 0 ? stage : s_content.default_stage[g->mgame]);
    MatchDesc d = fsession_desc_from_menus(fs);
    d.stocks = (u8)stocks;
    if (cpu)
        for (s32 p = 0; p < 2; p++) d.slot[p].flags |= (u8)(MSLOT_CPU | (u32)cpu << 4);
    fsession_start_loading(fs, &d);
    for (s32 i = 0; i < 900 && !(fs->st.phase == SESSION_MATCH && fs->st.timer == 0 && fs->sim.world.game_status == SM_GS_PLAY); i++) step(fs);
    for (s32 i = 0; i < 30; i++) step(fs);
    if (!(fs->st.phase == SESSION_MATCH && fs->sim.world.rules.enabled && fs->sim.world.game_status == SM_GS_PLAY)) {   // (the match did not start: the cache or the content)
        printf("  %s: the match of %s on stage %d did not start (phase %d)\n", g->name, victim, (int)stage, (int)fs->st.phase);
        free(fs);
        return NULL;
    }
    return fs;
}

// The asset cache holds 8 entries and keeps each for 600 ticks of use: a sweep over many stages empties it between matches.
static void cache_reset(void)
{
    asset_cache_free(&s_cache);
    asset_cache_init(&s_cache, true);
}

// A one-stock Mario vs Mario on the game's default stage, in play.
static FSession *one_stock(const Game *g)
{
    FSession *fs = build_match(g, "mario", -1, 1, 0);
    const World *w = &fs->sim.world;
    CHECK(fs->st.phase == SESSION_MATCH && w->rules.enabled && w->rules.stocks[1] == 1, "%s: a one-stock match in play (phase %d, stocks %d)", g->name, (int)fs->st.phase, (int)w->rules.stocks[1]);
    return fs;
}

static void check_game(const Game *g)
{
    FSession *fs = one_stock(g);
    const World *w = &fs->sim.world;
    sim_place_fighter(&fs->sim, 1, 0.0F, -100000.0F, 1);   // (far below every game's blast zone: the KO within a few ticks)
    s32 ko = -1, decided = -1, standby_ok = 1, kept = 1;
    for (s32 i = 0; i < 200 && decided < 0; i++) {
        step(fs);
        if (ko < 0 && w->rules.out[1]) ko = (s32)w->tick;
        if (ko >= 0 && fs->st.timer == 0) {   // (out, not yet decided: the body is in its game's flow, never revived)
            const Entity *e = player_active_c(w, 1);
            kept &= e && e->kind == SM_KIND_FIGHTER;
            const GameModule *gm = e && e->kind == SM_KIND_FIGHTER ? entity_game(w, e) : NULL;
            standby_ok &= gm && gm->last_stock_ending && gm->last_stock_ending(w, e);
        }
        if (fs->st.timer > 0) decided = (s32)w->tick;
    }
    printf("  %-8s KO tick %d, decided tick %d (%+d)\n", g->name, (int)ko, (int)decided, (int)(decided - ko));
    CHECK(ko >= 0 && decided >= 0, "%s: the KO and the decision", g->name);
    CHECK(decided - ko == g->wait, "%s: decided %d ticks after the KO (want %d)", g->name, (int)(decided - ko), (int)g->wait);
    CHECK(fs->st.stats.nout == 1 && fs->st.stats.out_order[1] == 1, "%s: P2 out first", g->name);
    if (g->wait > 0) {
        CHECK(kept && standby_ok, "%s: the loser's body stayed in its last-stock flow until the decision", g->name);
        const Entity *e = player_active_c(w, 1);
        CHECK(e && e->kind == SM_KIND_FIGHTER && !w->rules.stocks[1], "%s: still in the World at the decision, no stocks", g->name);
    } else {
        const Entity *e = player_active_c(w, 1);
        CHECK(!e || e->kind == SM_KIND_NONE, "%s: the loser's body left at the KO", g->name);
    }
    CHECK(fs->st.end_kind == g->end, "%s: the match end's kind %d (want %d)", g->name, (int)fs->st.end_kind, (int)g->end);
    CHECK(!fs->st.closeup && !fs->st.end_lead && fs->st.end_full == (g->end == VTE_ULT ? VTE_ULT_FULL : 0u), "%s: no close-up before a placement KO, the sign at the decision (full %u)",
          g->name, (unsigned)fs->st.end_full);
    const u32 lap_end = vtrans_end_lap_end(fs->st.end_kind, fs->st.end_full), ticks = FSESSION_GAME_TICKS_OF(&fs->st);
    s32 lap_steps = -1, opened = -1;
    const Entity *kept_e = player_active_c(w, 1);
    const Vec3 at = kept_e ? kept_e->posture.pos : (Vec3){ 0 };
    s32 moved = 0;
    for (s32 i = 0; i < (s32)ticks + 30; i++) {
        step(fs);
        if (lap_steps < 0 && fs->st.phase == SESSION_MATCH && fs->st.timer == lap_end + 1u) lap_steps = (s32)w->tick - decided;
        if (opened < 0 && fs->st.phase == SESSION_RESULTS) opened = i + 1;   // (the GAME! timer of the step that opened the results)
        // (the lap: a kept loser stays where its KO left it, in Standby: no revival platform)
        const Entity *e = player_active_c(w, 1);
        if (g->wait > 0 && !w->rules.results && e && e->kind == SM_KIND_FIGHTER && (e->posture.pos.x != at.x || e->posture.pos.y != at.y)) moved++;
    }
    CHECK(!moved, "%s: the loser's body moved during the lap (%d ticks): revived?", g->name, (int)moved);
    CHECK(lap_steps == g->lap, "%s: the victory lap stepped the sim %d times (want %d)", g->name, (int)lap_steps, (int)g->lap);
    CHECK(opened == (s32)ticks + 1, "%s: the results opened after GAME! timer %d (want %u)", g->name, (int)opened, (unsigned)ticks + 1u);
    CHECK(fs->st.phase == SESSION_RESULTS && fs->st.stats.winner == 0, "%s: the results, P1 the winner (phase %d)", g->name, (int)fs->st.phase);
    const Entity *lose = player_active_c(w, 1);
    CHECK(!lose || lose->kind == SM_KIND_NONE, "%s: the loser's body is put away in the results", g->name);
    free(fs);
}

// The final blow: P1's forward smash on P2 at 300% from close by; the close-up from the hit's step, the sim's records under it, the decision
// and the lap after it.
static void check_hit(const Game *g)
{
    FSession *fs = one_stock(g);
    const World *w = &fs->sim.world;
    // the same smash at 0%: a hit that does not KO, no close-up
    sim_place_fighter(&fs->sim, 0, -10.0F, 0.0F, 1);
    sim_place_fighter(&fs->sim, 1, 0.0F, 0.0F, -1);
    for (s32 i = 0; i < 20; i++) step(fs);
    s32 hits = 0, ups = 0;
    for (s32 i = 0; i < 90; i++) {
        s_p1 = (PadFrame){ 0 };
        if (i < 3) s_p1.cx = 127;
        step(fs);
        for (u32 k = 0; k < w->hitlog.n; k++) hits += w->hitlog.ev[k].kind == SM_HEV_DAMAGE && w->hitlog.ev[k].victim >= 0 && player_active_c(w, 1) == &w->entities[w->hitlog.ev[k].victim];
        ups += fs->st.closeup != 0;
    }
    s_p1 = (PadFrame){ 0 };
    CHECK(hits > 0 && !ups && !w->rules.out[1], "%s: a smash at 0%% hits (%d) with no close-up (%d ticks)", g->name, (int)hits, (int)ups);
    sim_place_fighter(&fs->sim, 0, -10.0F, 0.0F, 1);
    sim_place_fighter(&fs->sim, 1, 0.0F, 0.0F, -1);
    Entity *v = (Entity *)player_active_c(w, 1);
    if (v) v->fighter.percent = 300.0F;
    for (s32 i = 0; i < 20; i++) step(fs);
    s_p1 = (PadFrame){ 0 };
    s_p1.cx = 127;   // (the C-stick forward: the forward smash)
    s32 hit = -1, sim_hit = -1, decided = -1, steps = 0, sign_at = -1, missed = 0, predicted = -1, ko = -1, stop = 0;
    u32 kind = VTC_NONE;
    for (s32 i = 0; i < 400 && decided < 0; i++) {
        if (i == 3) s_p1 = (PadFrame){ 0 };
        const u32 t0 = w->tick;
        step(fs);
        if (hit >= 0) {
            steps += w->tick != t0;
            const u32 c = (u32)(i - hit);   // (the close-up's tick of this step)
            if (kind == VTC_ULT && c <= VTC_ULT_LEN) missed += vtrans_closeup_steps(kind, c) != (w->tick != t0);
            if (sign_at < 0 && fsession_end_sign_timer(&fs->st)) sign_at = (s32)c;
        }
        if (hit < 0 && fs->st.closeup) {
            hit = i, sim_hit = (s32)w->tick, kind = fs->st.closeup_kind, stop = fs->st.closeup_stop;
            const Entity *e = player_active_c(w, 1);
            const GameModule *gm = e ? entity_game(w, e) : NULL;
            predicted = gm && gm->ko_predict ? gm->ko_predict(w, e) : -1;
        }
        if (ko < 0 && w->rules.out[1]) ko = (s32)w->tick;
        if (fs->st.timer > 0) decided = i;
    }
    s_p1 = (PadFrame){ 0 };
    printf("  %-8s final blow: close-up kind %u at tick %d, decided %d steps later (%d sim steps), GAME! at close-up tick %d, lead %u, full %u\n", g->name,
           (unsigned)kind, (int)sim_hit, (int)(decided - hit), (int)steps, (int)sign_at, (unsigned)fs->st.end_lead, (unsigned)fs->st.end_full);
    printf("  %-8s the KO check: the exit %d frames after the stop of %d, the KO at tick %d (%+d after the hit)\n", g->name, (int)predicted, (int)stop, (int)ko,
           (int)(ko - sim_hit));
    CHECK(hit >= 0 && kind == g->closeup, "%s: the close-up at the hit (kind %u, want %u)", g->name, (unsigned)kind, (unsigned)g->closeup);
    CHECK(predicted > 0 && ko > sim_hit && ko - sim_hit - stop >= predicted - 2 && ko - sim_hit - stop <= predicted + 2,
          "%s: the predicted exit (%d frames after the stop) within 2 of the KO's (%d)", g->name, (int)predicted, (int)(ko - sim_hit - stop));
    CHECK(decided > hit, "%s: the KO decided the match after the close-up's start", g->name);
    CHECK(!missed, "%s: the sim stepped on the close-up's schedule (%d ticks off)", g->name, (int)missed);
    if (g->closeup == VTC_ULT) {
        CHECK(sign_at == (s32)VTC_ULT_SIGN, "%s: GAME! up under the close-up at its tick %d (want %u)", g->name, (int)sign_at, (unsigned)VTC_ULT_SIGN);
        CHECK(decided - hit > (s32)VTC_ULT_LEN && fs->st.end_lead == (u32)(decided - hit) - VTC_ULT_SIGN && fs->st.end_full == vtrans_end_full(VTE_ULT, fs->st.end_lead),
              "%s: the sign's lead at the decision %u (%d ticks after the hit), its full-pace records %u", g->name, (unsigned)fs->st.end_lead, (int)(decided - hit),
              (unsigned)fs->st.end_full);
    } else {
        CHECK(steps == decided - hit && !fs->st.end_lead, "%s: no slow motion, the sign after the KO (%d steps in %d ticks)", g->name, (int)steps, (int)(decided - hit));
    }
    CHECK(!fs->st.closeup && fs->st.closeup_kind == VTC_NONE, "%s: the close-up over at the decision", g->name);
    s32 lap = 0, opened = -1;
    const u32 ticks = FSESSION_GAME_TICKS_OF(&fs->st);
    for (s32 i = 0; i < (s32)ticks + 30 && opened < 0; i++) {
        const u32 t0 = w->tick;
        const bool lapping = fs->st.timer <= vtrans_end_lap_end(fs->st.end_kind, fs->st.end_full);
        step(fs);
        lap += lapping && w->tick != t0;
        if (fs->st.phase == SESSION_RESULTS) opened = i + 1;
    }
    CHECK(lap == 25 + (s32)fs->st.end_full + (g->closeup == VTC_SM4SH ? 5 : 0), "%s: the lap after the close-up stepped %d times (want %d)", g->name, (int)lap,
          25 + (int)fs->st.end_full + (g->closeup == VTC_SM4SH ? 5 : 0));
    CHECK(opened == (s32)ticks + 1 && fs->st.stats.winner == 0, "%s: the results after GAME! timer %d (want %u), P1 the winner", g->name, (int)opened, (unsigned)ticks + 1u);
    free(fs);
}


// The MLG cinematic (ui/mlgcine.h) in every game: forced by $SM_MLG=2 (any hit on the last stock's victim, whatever the game's KO prediction). The sim's schedule
// (the stop's records, none to the resume, then every tick), no pause through it, a rollback across the trigger (the snapshot before the hit: the close-up gone,
// the same hit again at the same tick), a decision during it marks the match (cine_end), and a hit that never KOs gives up.
static void check_mlg(const Game *g)
{
    setenv("SM_MLG", "2", 1);
    FSession *fs = one_stock(g);
    const World *w = &fs->sim.world;
    sim_place_fighter(&fs->sim, 0, -10.0F, 0.0F, 1);
    sim_place_fighter(&fs->sim, 1, 0.0F, 0.0F, -1);
    Entity *v = (Entity *)player_active_c(w, 1);
    if (v) v->fighter.percent = 300.0F;
    for (s32 i = 0; i < 20; i++) step(fs);
    void *snap = malloc(fsession_state_size());
    s32 hit_i = -1, resumed = 0, bad_sched = 0, paused = 0, first_c = 0;
    u32 stop = 0, hit_tick = 0, tick_at_cut = 0;
    s32 i = 0;
    for (; i < 3000 && fs->st.timer == 0; i++) {
        if (hit_i < 0 && i < 40) fsession_save(fs, snap);   // (the last snapshot before the hit's step)
        s_p1 = (PadFrame){ 0 };
        if (i < 3) s_p1.cx = 127;
        if (hit_i >= 0 && fs->st.closeup && fs->st.closeup < mlgcine_start(MLG_RESUME)) s_p1.buttons = PAD_START;   // (a pause press through the cinematic)
        const u32 t0 = w->tick;
        step(fs);
        if (hit_i < 0 && fs->st.closeup) hit_i = i, hit_tick = w->tick, stop = fs->st.closeup_stop, first_c = (s32)fs->st.closeup;
        else if (hit_i >= 0 && fs->st.closeup) {
            const u32 c = fs->st.closeup - 1u;   // (this tick's: the step before the counter moved is c - 1)
            bad_sched += (w->tick != t0) != mlgcine_steps(c, stop);
            if (c == mlgcine_start(MLG_STILLS)) tick_at_cut = w->tick;
            if (c == mlgcine_start(MLG_RESUME) - 1u) CHECK(w->tick == tick_at_cut, "%s: nothing stepped from the cut to the resume", g->name);
            resumed += c >= mlgcine_start(MLG_RESUME);
        }
        paused += fs->st.menus.paused != 0;
    }
    s_p1 = (PadFrame){ 0 };
    CHECK(hit_i >= 0 && first_c == 1, "%s: the MLG close-up started at the hit (tick %u, counter %d)", g->name, hit_tick, first_c);
    CHECK(!bad_sched, "%s: the sim followed mlgcine_steps (%d ticks off)", g->name, (int)bad_sched);
    CHECK(!paused, "%s: a pause press opened the menu %d times during the cinematic", g->name, (int)paused);
    CHECK(resumed > 0 && fs->st.timer > 0 && fs->st.cine_end, "%s: decided after the resume with cine_end set (resumed %d, timer %u, cine_end %u)", g->name, (int)resumed,
          (unsigned)fs->st.timer, (unsigned)fs->st.cine_end);
    // the rollback: the snapshot from before the hit; the close-up is gone, and the same pad gives the same hit on the same tick
    fsession_load(fs, snap);
    CHECK(!fs->st.closeup && !fs->st.cine_end, "%s: the rollback dropped the cinematic", g->name);
    s32 again = -1;
    for (s32 k = 0; k < 60 && again < 0; k++) {
        s_p1 = (PadFrame){ 0 };
        step(fs);
        if (fs->st.closeup) again = (s32)w->tick;
    }
    CHECK(again == (s32)hit_tick, "%s: the hit again after the rollback (tick %d, first %u)", g->name, (int)again, hit_tick);
    free(snap);
    free(fs);
    // a give-up: the same hit, but the victim has a stock more once the cinematic runs (the prediction was wrong): it runs its length and the match goes on
    fs = one_stock(g);
    w = &fs->sim.world;
    sim_place_fighter(&fs->sim, 0, -10.0F, 0.0F, 1);
    sim_place_fighter(&fs->sim, 1, 0.0F, 0.0F, -1);
    if ((v = (Entity *)player_active_c(w, 1))) v->fighter.percent = 300.0F;
    for (s32 k = 0; k < 20; k++) step(fs);
    s32 started = -1, cleared = -1;
    for (s32 k = 0; k < 4000 && cleared < 0; k++) {
        s_p1 = (PadFrame){ 0 };
        if (k < 3) s_p1.cx = 127;
        step(fs);
        if (started < 0 && fs->st.closeup) started = k, ((World *)w)->rules.stocks[1] = 2;
        else if (started >= 0 && !fs->st.closeup) cleared = k;
    }
    s_p1 = (PadFrame){ 0 };
    CHECK(started >= 0 && cleared > started + (s32)mlgcine_start(MLG_RESUME) && fs->st.timer == 0 && !fs->st.cine_end,
          "%s: a hit that never KOs: the cinematic gave up after %d ticks, the match goes on", g->name, (int)(cleared - started));
    free(fs);
    unsetenv("SM_MLG");
}


// --- the rewind: a final blow nobody predicted (ui/mlgcine.h "the rewind") -----------------------------------------------------------------------
// $SM_MLG=3: the cinematic's rewind alone. P1 hits P2 (no KO: 0%), `gap` ticks later P2 is put far below the stage (a KO with no hit in it: a self-destruct, as
// far as the sim knows); the cinematic must start at the KO when the hit was at most MLG_REWIND_TICKS ago, hold the sim at the KO through it, and leave
// the decision where it would have been (the same World tick, the same results) as the same match without the cinematic.
typedef struct RwRun {
    bool cine, froze;                // the rewind started; the World did not move through the hold
    u32 hit_tick, ko_world, ko_session, hold, dec_world, dec_session, hit_stop, cine_end;
    s32 kos[2], stocks[2];
    u32 held;                        // the ticks the sim held
} RwRun;

static void rw_setup(const Game *g, FSession **out)
{
    FSession *fs = one_stock(g);
    sim_place_fighter(&fs->sim, 0, -10.0F, 0.0F, 1);
    sim_place_fighter(&fs->sim, 1, 0.0F, 0.0F, -1);
    for (s32 i = 0; i < 20; i++) step(fs);
    *out = fs;
}

// Plays one match to its decision. snap_ko / snap_mid (optional, state-sized): the state before the KO's step and half way through the hold; end (optional): the
// state at the decision.
static void rw_play(FSession *fs, s32 gap, RwRun *r, void *snap_ko, void *snap_mid, void *end, bool lock_other)
{
    World *w = &fs->sim.world;
    memset(r, 0, sizeof *r);
    r->froze = true;
    u32 tele = 0, frozen_at = 0;
    for (s32 i = 0; i < 6000 && fs->st.timer == 0; i++) {
        s_p1 = (PadFrame){ 0 };
        if (gap >= 0 && i < 3 && !fs->st.hit_tick[1]) s_p1.cx = 127;   // (a replay from a snapshot after the hit sends the neutral pad)
        if (!tele && ((gap >= 0 && fs->st.hit_tick[1] && w->tick == fs->st.hit_tick[1] + (u32)gap) || (gap < 0 && i == 5))) {
            tele = w->tick;
            sim_place_fighter(&fs->sim, 1, 0.0F, -100000.0F, 1);
            if (gap >= 0) r->hit_tick = fs->st.hit_tick[1], r->hit_stop = fs->st.hit_stop[1];
        }
        if (snap_ko && tele && !r->cine && !r->ko_session) {   // (the last state before the KO's step: kept every tick until the KO)
            fsession_save(fs, snap_ko);
        }
        const u32 t0 = w->tick;
        const bool was_held = fs->st.closeup_rw && fs->st.closeup <= fs->st.closeup_rw;
        step(fs);
        if (!r->cine && fs->st.closeup_rw) {
            r->cine = true, r->ko_world = w->tick, r->ko_session = (u32)fs->st.tick, r->hold = fs->st.closeup_rw;
            frozen_at = w->tick;
        } else if (r->cine && was_held) {
            r->held++;
            if (w->tick != frozen_at || w->tick != t0) r->froze = false;
            if (snap_mid && r->held == r->hold / 2) fsession_save(fs, snap_mid);
        }
        (void)lock_other;
    }
    r->dec_world = w->tick, r->dec_session = (u32)fs->st.tick, r->cine_end = fs->st.cine_end;
    for (s32 p = 0; p < 2; p++) r->kos[p] = w->rules.kos[p], r->stocks[p] = w->rules.stocks[p];
    if (end) fsession_save(fs, end);
    s_p1 = (PadFrame){ 0 };
}

static void check_rewind(const Game *g)
{
    unsetenv("SM_MLG");
    FSession *fs;
    RwRun plain, r100, r200, rself;
    // the same match without the cinematic: the reference
    rw_setup(g, &fs);
    {   // (a rollback across the KO without the cinematic: the sim's own, the baseline of the rewind's)
        void *sk = malloc(fsession_state_size());
        rw_play(fs, 100, &plain, sk, NULL, NULL, false);
        const u64 s0 = fsession_checksum(fs);
        fsession_load(fs, sk);
        RwRun again;
        rw_play(fs, 100, &again, NULL, NULL, NULL, false);
        if (getenv("RWDBG")) printf("    plain rollback sum %d\n", (int)(s0 == fsession_checksum(fs)));
        free(sk);
        free(fs);
        rw_setup(g, &fs);
        rw_play(fs, 100, &plain, NULL, NULL, NULL, false);
    }
    CHECK(!plain.cine && fs->st.timer > 0 && plain.hit_tick, "%s: rewind reference: the hit landed (tick %u) and the match was decided", g->name, plain.hit_tick);
    free(fs);
    setenv("SM_MLG", "3", 1);
    const size_t sz = fsession_state_size();
    void *snap_ko = malloc(sz), *snap_mid = malloc(sz), *end_a = malloc(sz), *end_b = malloc(sz);
    rw_setup(g, &fs);
    rw_play(fs, 100, &r100, snap_ko, snap_mid, end_a, false);
    const u64 sum_a = fsession_checksum(fs);
    CHECK(r100.cine && r100.froze && r100.held == r100.hold, "%s: a KO 100 ticks after the hit starts the rewind and the sim holds through it (cine %d, held %u of %u, froze %d)", g->name,
          (int)r100.cine, r100.held, r100.hold, (int)r100.froze);
    CHECK(r100.dec_world == plain.dec_world && r100.kos[0] == plain.kos[0] && r100.kos[1] == plain.kos[1] && r100.stocks[1] == plain.stocks[1],
          "%s: the decision's World tick and the kills equal the same match's without the cinematic (%u vs %u, kos %d/%d vs %d/%d)", g->name, r100.dec_world, plain.dec_world, r100.kos[0],
          r100.kos[1], plain.kos[0], plain.kos[1]);
    CHECK(r100.cine_end && r100.dec_session > plain.dec_session + r100.hold - 2u, "%s: cine_end set; the decision came after the hold (+%u session ticks of %u)", g->name,
          r100.dec_session - plain.dec_session, r100.hold);
    CHECK(r100.hit_tick && r100.ko_world - r100.hit_tick >= 99u && mlgcine_rw_hold(r100.ko_world - r100.hit_tick, r100.hit_stop) == r100.hold,
          "%s: the hold is mlgcine_rw_hold(d, stop) (hold %u, d %u, stop %u)", g->name, r100.hold, r100.ko_world - r100.hit_tick, r100.hit_stop);
    // rollback across the KO and inside the hold. Inside: the same state at the decision. Across the KO: the sim's own rollback of a placed-out fighter already differs
    // from the live run in 2 bytes of the World in four games (the plain run too: not the rewind's), so the rewind is held to the same answer on every replay
    // and to the FsState, the tick and the results of the live run.
    u64 first_sum = 0;
    for (s32 k = 0; k < 3; k++) {
        fsession_load(fs, k == 1 ? snap_mid : snap_ko);
        RwRun again;
        rw_play(fs, 100, &again, NULL, NULL, end_b, false);
        const u64 sum = fsession_checksum(fs);
        if (k == 0) first_sum = sum;
        const bool same = k == 1 ? sum_a == sum && !memcmp(end_a, end_b, sz) : !memcmp(end_a, end_b, sizeof(FsState)) && (k == 0 || sum == first_sum);
        CHECK(same && again.dec_world == r100.dec_world && again.hold == r100.hold && again.cine,
              "%s: a rollback %s the hold gives the same decision (World %u vs %u)", g->name, k == 1 ? "inside" : "across the KO to before", again.dec_world, r100.dec_world);
    }
    // a save and load in mid cinematic is the same thing; a prefix of the cinematic on its own: the counters, in the state
    CHECK(!fs->st.closeup_rw, "%s: decided: the close-up is cleared", g->name);
    free(fs);
    // a KO 200 ticks after the hit, and a self-destruct: the normal ending
    rw_setup(g, &fs);
    rw_play(fs, (s32)MLG_REWIND_TICKS + 40, &r200, NULL, NULL, NULL, false);
    CHECK(!r200.cine && !r200.cine_end && fs->st.timer > 0, "%s: a KO %u ticks after the hit: no cinematic (cine %d, cine_end %u)", g->name, (unsigned)MLG_REWIND_TICKS + 40u, (int)r200.cine, r200.cine_end);
    free(fs);
    rw_setup(g, &fs);
    rw_play(fs, -1, &rself, NULL, NULL, NULL, false);
    CHECK(!rself.cine && !rself.cine_end && fs->st.timer > 0, "%s: a self-destruct: no cinematic (cine %d)", g->name, (int)rself.cine);
    free(fs);
    // two sessions in lockstep: the same pads, the same state every tick of the hold (the peers need no log: it is presentation)
    FSession *a, *b;
    rw_setup(g, &a);
    rw_setup(g, &b);
    void *ba = malloc(sz), *bb = malloc(sz);
    s32 diff = 0, ticks = 0;
    bool tele = false;
    for (s32 i = 0; i < 6000 && a->st.timer == 0; i++) {
        PadFrame in[SESSION_MAX_PLAYERS];
        memset(in, 0, sizeof in);
        if (i < 3) in[0].cx = 127;
        if (!tele && a->st.hit_tick[1] && a->sim.world.tick == a->st.hit_tick[1] + 100u) {
            tele = true;
            sim_place_fighter(&a->sim, 1, 0.0F, -100000.0F, 1);
            sim_place_fighter(&b->sim, 1, 0.0F, -100000.0F, 1);
        }
        fsession_step(a, in);
        fsession_step(b, in);
        fsession_save(a, ba);
        fsession_save(b, bb);
        diff += fsession_checksum(a) != fsession_checksum(b);
        ticks++;
    }
    CHECK(!diff && a->st.cine_end && b->st.cine_end, "%s: two sessions in lockstep stayed in sync through the rewind (%d of %d ticks differ)", g->name, (int)diff, (int)ticks);
    free(a), free(b), free(ba), free(bb), free(snap_ko), free(snap_mid), free(end_a), free(end_b);
    unsetenv("SM_MLG");
    printf("  %-8s rewind: the KO %u World ticks after the hit (stop %u); hold %u ticks; decision at World tick %u (reference %u), session ticks +%u\n", g->name, r100.ko_world - r100.hit_tick,
           r100.hit_stop, r100.hold, r100.dec_world, plain.dec_world, r100.dec_session - plain.dec_session);
}

// The rewind's timeline functions: the hold ends when the copy reaches the KO, and never before the cinematic's resume.
static void check_rewind_clock(void)
{
    s32 bad = 0;
    for (u32 stop = 0; stop < 40; stop += 3)
        for (u32 d = 0; d < 200; d += 7) {
            const u32 ct = mlgcine_rw_hold(d, stop);   // (the drawn tick after the last held one: the cinematic's own, there is no intro)
            bad += ct < mlgcine_start(MLG_RESUME) || mlgcine_replayed(ct, stop, d) != d || (ct > mlgcine_start(MLG_RESUME) && mlgcine_replayed(ct - 1u, stop, d) >= d);
        }
    CHECK(!bad, "the rewind clock: the hold ends on the tick the copy reaches the KO (%d off)", (int)bad);
}

// --- GameModule.ko_predict against the sim (SSB64, Melee, Brawl: sm_kopredict.h) -------------------------------------------------------
// Scripted hits (P1 Mario, a range of attacks, damages, positions, victims of three weights, stages) from one saved state, each flown on
// twice after the hit's step: with every pad neutral (the prediction's own assumption: it must agree to the tick) and with a survivor
// (the victim DIs toward the stage's centre, jumps, air dodges, techs and uses its up special on a timer: an adversary of the cinematic's
// false positives, not a bound on what a player does).
typedef struct KoMove { const char *name; f32 ax, ay, vy; s8 sx, sy, cx, cy; u16 buttons; s32 hold; s32 flip; } KoMove;
static const KoMove kMoves[] = {
    { "fsmash", -10, 0, 0, 0, 0, 127, 0, 0, 3, 0 },     { "usmash", -4, 0, 0, 0, 0, 0, 127, 0, 3, 0 },    { "dsmash", -8, 0, 0, 0, 0, 0, -128, 0, 3, 0 },
    { "nair", -8, 28, 26, 0, 0, 0, 0, PAD_A, 6, 0 },   { "fair", -14, 28, 26, 127, 0, 0, 0, PAD_A, 6, 0 }, { "bair", 14, 28, 26, -127, 0, 0, 0, PAD_A, 6, 0 },
    { "uair", -3, 20, 42, 0, 127, 0, 0, PAD_A, 6, 0 }, { "dair", 0, 60, 30, 0, -128, 0, 0, PAD_A, 6, 0 },
};

typedef struct KoStats {
    s32 late[3], pred_max, not_started, ko_acted, trials, hits, pred, ko_n, ko_s;           // hits: trials where the victim was hit; pred: predicted; ko_n / ko_s: it KO'd (neutral / survivor)
    s32 tp_n, fp_n, fn_n, tn_n, tp_s, fp_s, fn_s, tn_s, tick_off, hash_bad;
    s32 why[SIM_KO_REASONS], fn_why[SIM_KO_REASONS];
    f64 us_sum, us_max;
} KoStats;

static f64 now_us(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (f64)t.tv_sec * 1e6 + (f64)t.tv_nsec * 1e-3;
}

static PadFrame survivor_pad(const World *w, s32 k)
{
    PadFrame p = { 0 };
    const Entity *v = player_active_c(w, 1);
    if (!v || v->kind != SM_KIND_FIGHTER) return p;
    p.sx = (s8)(v->posture.pos.x > 0.0F ? -127 : 127);
    p.sy = 60;
    if (k % 8 == 0) p.buttons |= PAD_X;
    if (k % 7 == 3) p.buttons |= PAD_L | PAD_Z, p.l = 255;
    if (k % 30 == 20) p.buttons |= PAD_B, p.sy = 127;
    return p;
}

// From the hit's step (state in `buf`): neutral or survivor, until the victim loses a stock or 450 ticks. The tick of the KO after the hit, -1 for none.
static s32 fly_on(FSession *fs, const void *buf, s32 mode, s32 acted, u16 kos0)
{
    sim_load(&fs->sim, buf);
    World *w = &fs->sim.world;
    for (s32 k = 1; k <= 450; k++) {
        PadFrame in[SESSION_MAX_PLAYERS];
        memset(in, 0, sizeof in);
        if (mode == 1) in[1] = survivor_pad(w, k);
        if (mode == 2 && acted >= 0 && k > acted) *(SmPad *)&in[1] = sim_ko_recovery_pad(w, player_active_c(w, 1), k - acted);
        sim_step_pads(&fs->sim, (const SmPad *)in, SM_MAX_PORTS);
        if (w->rules.kos[1] != kos0) return k;
    }
    return -1;
}

static void ko_trial(FSession *fs, const void *base, void *buf, const KoMove *mv, f32 pct, f32 x, KoStats *st)
{
    World *w = &fs->sim.world;
    sim_load(&fs->sim, base);
    sim_place_fighter(&fs->sim, 0, x + mv->ax, mv->ay, 1);
    sim_place_fighter(&fs->sim, 1, x, mv->vy, -1);
    Entity *v = (Entity *)player_active_c(w, 1);
    if (!v) return;
    v->fighter.percent = pct;
    st->trials++;
    const u16 kos0 = w->rules.kos[1];
    const s32 vi = entity_index(w, v);
    s32 hit = -1;
    for (s32 i = 0; i < 100 && hit < 0; i++) {
        PadFrame in[SESSION_MAX_PLAYERS];
        memset(in, 0, sizeof in);
        if (i < mv->hold) in[0] = (PadFrame){ mv->sx, mv->sy, mv->cx, mv->cy, 0, 0, mv->buttons };
        sim_step_pads(&fs->sim, (const SmPad *)in, SM_MAX_PORTS);
        bool got = false;
        for (u32 k = 0; k < w->hitlog.n; k++) got |= w->hitlog.ev[k].kind == SM_HEV_DAMAGE && w->hitlog.ev[k].victim == vi;
        if (got) hit = i;
    }
    if (hit < 0 || w->rules.kos[1] != kos0) return;
    st->hits++;
    const size_t n = sim_state_size(&fs->sim);
    sim_save(&fs->sim, buf);
    const u64 h0 = sim_checksum(&fs->sim);
    const Entity *vc = &w->entities[vi];
    const GameModule *gm = entity_game(w, vc);
    const f64 t0 = now_us();
    const s32 pred = gm && gm->ko_predict ? gm->ko_predict(w, vc) : -1;
    const f64 dt = now_us() - t0;
    const s32 why = sim_ko_why();
    st->hash_bad += sim_checksum(&fs->sim) != h0;
    st->us_sum += dt;
    if (dt > st->us_max) st->us_max = dt;
    s32 stop = 0;
    for (u32 k = 0; k < w->hitlog.n; k++)
        if (w->hitlog.ev[k].kind == SM_HEV_DAMAGE && w->hitlog.ev[k].victim == vi) stop = w->hitlog.ev[k].hitlag > 0 ? w->hitlog.ev[k].hitlag : 0, k = w->hitlog.n;
    const s32 acted = sim_ko_acted_at();
    const s32 kn = fly_on(fs, buf, 0, -1, kos0), ks = fly_on(fs, buf, 1, -1, kos0), kp = pred >= 0 ? fly_on(fs, buf, 2, acted, kos0) : -1;
    (void)n;
    st->pred += pred >= 0;
    st->late[0] += pred > 60, st->late[1] += pred > 90, st->late[2] += pred > 120;
    if (pred > st->pred_max) st->pred_max = pred;
    st->why[why]++;
    st->ko_n += kn >= 0, st->ko_s += ks >= 0;
    if (pred >= 0) {
        st->tp_n += kn >= 0, st->fp_n += kn < 0, st->tp_s += ks >= 0, st->fp_s += ks < 0;
        st->tick_off += kp < 0 || kp - stop != pred;
        st->ko_acted += acted >= 0;
    } else {
        st->fn_n += kn >= 0, st->tn_n += kn < 0, st->fn_s += ks >= 0, st->tn_s += ks < 0;
        if (kn >= 0) st->fn_why[why]++;
    }
}

static const char *const kWhy[SIM_KO_REASONS] = { "-", "ko", "not stunned", "acted first", "touched the stage", "no ko in time", "body gone" };

static void ko_sweep(const Game *g, bool full)
{
    static const char *const kVictims[] = { "kirby", "mario", "donkey_kong" };
    static const f32 kQuick[] = { 60, 140, 220, 320 }, kFull[] = { 20, 60, 100, 140, 180, 240, 300, 400 };
    const f32 *pcts = full ? kFull : kQuick;
    const s32 npct = full ? 8 : 4, nvic = full ? 3 : 1;
    s32 stages[3] = { -1, -1, -1 }, ns = 0;
    stages[ns++] = s_content.default_stage[g->mgame];
    for (s32 i = 0; full && i < s_content.nstages && ns < 3; i++)
        if (s_content.stages[i].game == g->mgame && s_content.stages[i].ok && i != stages[0] && (ns == 1 || (i - stages[ns - 1]) > 3)) stages[ns++] = i;
    KoStats st;
    memset(&st, 0, sizeof st);
    for (s32 vi = 0; vi < nvic; vi++) {
        const char *vid = full ? kVictims[vi] : "mario";
        if (session_cell_find_in(&s_content, vid, g->mgame) < 0) continue;
        for (s32 si = 0; si < ns; si++) {
            FSession *fs = build_match(g, vid, stages[si], 9, 0);
            if (!fs) {
                st.not_started++;
                cache_reset();
                continue;
            }
            void *base = malloc(sim_state_size(&fs->sim)), *buf = malloc(sim_state_size(&fs->sim));
            sim_save(&fs->sim, base);
            for (u32 m = 0; m < SM_ARRAY_COUNT(kMoves); m++)
                for (s32 p = 0; p < npct; p++)
                    for (s32 xi = 0; xi < (full ? 2 : 1); xi++) ko_trial(fs, base, buf, &kMoves[m], pcts[p], xi ? 70.0F : 0.0F, &st);
            free(base);
            free(buf);
            free(fs);
            cache_reset();
        }
    }
    printf("  %-8s ko_predict sweep: %d trials, %d hits, %d predicted; mean %.0f us, max %.0f us per call\n", g->name, st.trials, st.hits, st.pred, st.hits ? st.us_sum / st.hits : 0.0,
           st.us_max);
    printf("  %-8s   vs the neutral flight (no pad at all): predicted/KO %d, predicted/lives %d, missed KO %d, none/lives %d; tick differs from the scratch's own policy %d, state touched by the call %d\n", g->name, st.tp_n, st.fp_n,
           st.fn_n, st.tn_n, st.tick_off, st.hash_bad);
    printf("  %-8s   vs the survivor: predicted/KO %d, predicted/lives %d, missed KO %d, none/lives %d\n", g->name, st.tp_s, st.fp_s, st.fn_s, st.tn_s);
    printf("  %-8s   predicted exits later than 60 / 90 / 120 frames after the stop: %d / %d / %d (latest %d)\n", g->name, st.late[0], st.late[1], st.late[2], st.pred_max);
    printf("  %-8s   predicted after the victim could act (a recovery tried and failed): %d\n", g->name, st.ko_acted);
    printf("  %-8s   answers:", g->name);
    for (s32 i = 1; i < SIM_KO_REASONS; i++) printf(" %s %d", kWhy[i], st.why[i]);
    printf(";  missed KOs by reason:");
    for (s32 i = 1; i < SIM_KO_REASONS; i++) printf(" %s %d", kWhy[i], st.fn_why[i]);
    printf("\n");
    printf("  %-8s   trials planned %d, hit %d, whiffed or KO'd before the hit %d, matches not started %d\n", g->name, st.trials, st.hits, st.trials - st.hits, st.not_started);
    CHECK(st.hits > 0 && !st.not_started, "%s: the scripted hits connect, every match starts", g->name);
    CHECK(!st.hash_bad, "%s: ko_predict changed the World (%d times)", g->name, (int)st.hash_bad);
    CHECK(!st.tick_off, "%s: the prediction and the neutral flight agree (%d, %d)", g->name, (int)st.fp_n, (int)st.tick_off);
    CHECK(st.pred > 0, "%s: some hit is predicted to KO", g->name);
}

// CPU vs CPU matches (three stocks each): every hit on a victim is run through ko_predict at its step; a stock lost is "the final blow" of the
// last hit before it. Reported: stock-losing hits and how many were predicted (with the predicted tick right), predictions the victim survived.
static void fp_dbg(const Game *g, const void *pv, const World *w, s32 p)
{
    if (!getenv("KODBG")) return;
    const s32 *q = (const s32 *)pv;
    const f32 *f = (const f32 *)((const char *)pv + 4 * sizeof(s32));
    const Entity *v = player_active_c(w, p);
    printf("    FP %s: hit tick %d stop %d predicted %d after %d at (%.0f, %.0f) %.0f%%; now tick %d at (%.0f, %.0f) situation %d\n", g->name, q[0], q[2], q[1], q[3], f[0], f[1], f[2], (int)w->tick,
           v ? v->posture.pos.x : 0.0F, v ? v->posture.pos.y : 0.0F, v ? (int)v->situation : -1);
}

static void ko_cpu(const Game *g, s32 matches)
{
    s32 kos = 0, kos_pred = 0, pred = 0, fp = 0, wrong_tick = 0, hits = 0, last_hits = 0, last_pred = 0, last_old = 0, last_none = 0, matches_pred = 0, matches_rw = 0, matches_none = 0, ended = 0;
    f64 us = 0;
    s32 miss_why[SIM_KO_REASONS] = { 0 }, npred[2] = { 0, 0 }, ok_after[2] = { 0, 0 }, last_ok_after[2] = { 0, 0 }, fp_after[2] = { 0, 0 };
    for (s32 mt = 0; mt < matches; mt++) {
        static const char *const kVic[] = { "mario", "kirby", "donkey_kong" };
        FSession *fs = build_match(g, kVic[mt % 3], -1, 1, 5 + mt % 5);
        if (!fs) continue;
        World *w = &fs->sim.world;
        typedef struct Pend { s32 tick, pred, stop, after; f32 x, y, pct; s32 why; } Pend;   // after: the flight had the victim able to act before the KO
        Pend pend[2] = { { -1, -1, 0, 0, 0, 0, 0, 0 }, { -1, -1, 0, 0, 0, 0, 0, 0 } };   // each port's latest hit (tick, predicted, stop)
        u16 kos0[2] = { w->rules.kos[0], w->rules.kos[1] };
        for (s32 i = 0; i < 20000 && fs->st.phase == SESSION_MATCH && !w->rules.results; i++) {
            step(fs);
            for (u32 k = 0; k < w->hitlog.n; k++) {
                const HitEvent *ev = &w->hitlog.ev[k];
                if (ev->kind != SM_HEV_DAMAGE || ev->victim < 0 || ev->victim >= w->nentities) continue;
                const Entity *v = &w->entities[ev->victim];
                const s32 p = v->fighter.port;
                if (v->kind != SM_KIND_FIGHTER || p < 0 || p > 1) continue;
                const GameModule *gm = entity_game(w, v);
                const f64 t0 = now_us();
                const s32 pr = gm && gm->ko_predict ? gm->ko_predict(w, v) : -1;
                us += now_us() - t0;
                hits++;
                if (pend[p].tick >= 0 && pend[p].pred >= 0 && (s32)w->tick > pend[p].tick + pend[p].stop + pend[p].pred + 3) fp++, fp_after[pend[p].after]++;   // (a later hit: the old one's exit time passed)
                pend[p] = (Pend){ (s32)w->tick, pr, ev->hitlag > 0 ? ev->hitlag : 0, pr >= 0 && sim_ko_acted_at() >= 0, v->posture.pos.x, v->posture.pos.y, v->fighter.percent, sim_ko_why() };
                pred += pr >= 0;
                npred[pend[p].after] += pr >= 0;
            }
            for (s32 p = 0; p < 2; p++) {
                if (w->rules.kos[p] == kos0[p]) continue;
                kos0[p] = w->rules.kos[p];
                kos++;
                const bool last = w->rules.stocks[p] <= 0;
                last_hits += last;
                const bool ok = pend[p].tick >= 0 && pend[p].pred >= 0;
                if (last) {   // the rewind's share (the match's deciding KO): no prediction, but a hit within MLG_REWIND_TICKS
                    if (!ok && pend[p].tick >= 0 && (u32)((s32)w->tick - pend[p].tick) <= MLG_REWIND_TICKS) matches_rw++;
                    else if (!ok && pend[p].tick >= 0) last_old++, matches_none++;
                    else if (!ok) last_none++, matches_none++;
                    else matches_pred++;
                    ended++;
                }
                miss_why[pend[p].tick >= 0 ? pend[p].why : 0] += !ok && last;
                if (ok) {
                    kos_pred++, last_pred += last;
                    ok_after[pend[p].after]++, last_ok_after[pend[p].after] += last;
                    const s32 d = (s32)w->tick - pend[p].tick - pend[p].stop - pend[p].pred;
                    wrong_tick += d < -1 || d > 1;
                }
                pend[p].tick = -1;
            }
            for (s32 p = 0; p < 2; p++)
                if (pend[p].tick >= 0 && pend[p].pred >= 0 && (s32)w->tick == pend[p].tick + pend[p].stop + pend[p].pred + 4) fp_dbg(g, &pend[p], w, p);
            // a prediction whose time has passed with no KO from that hit: a false positive (the victim lived)
            for (s32 p = 0; p < 2; p++)
                if (pend[p].tick >= 0 && pend[p].pred >= 0 && (s32)w->tick > pend[p].tick + pend[p].stop + pend[p].pred + 90) fp++, fp_after[pend[p].after]++, pend[p].tick = -1;
        }
        free(fs);
        cache_reset();
    }
    printf("  %-8s CPU matches %d: %d hits (%.0f us a call), %d predicted; stocks lost %d, whose last hit was predicted %d (the last stock: %d of %d); predicted but the victim lived (no KO within 90 ticks of the predicted exit, or a later hit came after it) %d; the KO came more than 1 tick from the predicted one: %d\n",
           g->name, (int)matches, hits, hits ? us / hits : 0.0, pred, kos, kos_pred, last_pred, last_hits, fp, wrong_tick);
    printf("  %-8s   matches ended by a KO: %d; with the cinematic predicted %d, by the rewind (no prediction, the last hit within %u ticks) %d, neither %d (the last hit longer ago %d, never hit %d)\n", g->name, ended,
           matches_pred, (unsigned)MLG_REWIND_TICKS, matches_rw, matches_none, last_old, last_none);
    printf("  %-8s   last-stock KOs not predicted, by what the last hit's flight answered (0: no hit seen):", g->name);
    for (s32 i = 0; i < SIM_KO_REASONS; i++) printf(" %s %d", i ? kWhy[i] : "none", miss_why[i]);
    printf("\n");
    printf("  %-8s   predicted inside the hitstun: %d (stock lost %d, last stock %d, lived %d); after the victim could act: %d (stock lost %d, last stock %d, lived %d)\n", g->name, npred[0],
           ok_after[0], last_ok_after[0], fp_after[0], npred[1], ok_after[1], last_ok_after[1], fp_after[1]);
}

int main(int argc, char **argv)
{
    GameDataPaths paths = { { 0 } };
    bool sweep_full = false;
    s32 cpu_matches = 0;
    s32 only = -1;   // --ko-only <game id>: just that game's predictor checks (MGAME_*), for the long sweeps
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--ko-sweep")) sweep_full = true;
        else if (!strcmp(argv[i], "--ko-only") && i + 1 < argc) only = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--ko-cpu") && i + 1 < argc) cpu_matches = atoi(argv[++i]);
        else (void)gamedata_arg(&paths, argc, argv, &i);
    }
    u32 want = (1u << MGAME_SSB64) | (1u << MGAME_MELEE) | (1u << MGAME_BRAWL) | (1u << MGAME_SM4SH) | (1u << MGAME_ULTIMATE);
    u32 have = gamedata_open(&paths, want);
    char err[256];
    if (!have) {
        printf("SKIP: no game's data\n");
        return 0;
    }
    if (manifest_load(&s_manifest, SM_SOURCE_DIR "/data/fighters.toml", err, sizeof err) || session_content_load(&s_content, &s_manifest, have, err, sizeof err)) {
        printf("FAIL: content: %s\n", err);
        return 1;
    }
    asset_cache_init(&s_cache, true);
    check_rewind_clock();
    for (u32 i = 0; i < SM_ARRAY_COUNT(kGames); i++) {
        if (!(have & (1u << kGames[i].mgame)) || session_cell_find_in(&s_content, "mario", kGames[i].mgame) < 0) {
            printf("SKIP %s: no data\n", kGames[i].name);
            continue;
        }
        if (only >= 0 && kGames[i].mgame != only) continue;
        if (only < 0) check_game(&kGames[i]);
        if (only < 0 && kGames[i].closeup != VTC_NONE) check_hit(&kGames[i]);
        if (only < 0) check_mlg(&kGames[i]);
        if (only < 0) check_rewind(&kGames[i]);
        if (kGames[i].mgame == MGAME_SSB64 || kGames[i].mgame == MGAME_MELEE || kGames[i].mgame == MGAME_BRAWL) ko_sweep(&kGames[i], sweep_full);
        if (cpu_matches) ko_cpu(&kGames[i], cpu_matches);
    }
    asset_cache_free(&s_cache);
    if (s_fail) {
        printf("frontend_laststock: %d failure(s)\n", s_fail);
        return 1;
    }
    printf("frontend_laststock: ok\n");
    return 0;
}
