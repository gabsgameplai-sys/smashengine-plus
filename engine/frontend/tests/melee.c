// frontend_melee — Melee through the frontend session (FRONTEND §3.8 M6): the game picker, a Melee
// match through the Sim API and its MatchAssets, the results screen, all rolling back.
//
//   frontend_melee [--rom smash_64.z64] [--iso melee.iso]
//
// Content: every game whose data opens (SKIP without the Melee disc). Script:
//   character select: P1 and P2 join; P1 picks Melee on its game picker (Y), P2 stays on SSB64 (with
//   the ROM) and both lock: the screen must refuse to start a mixed-game match; P2 takes Melee
//   too (a tab click), P1 locks Fox, P2 Marth, P1 picks Battlefield, then Final Destination, and
//   starts.
//   match: Fox dashes at Marth and attacks (jabs, a forward smash, a grab), Marth shields and
//   attacks back; then Fox runs off the stage every stock (Melee's own blast zone check, then the
//   stock rules' respawn) while Marth waits; the game ends and the results screen opens.
// Checks:
//   1. the mixed-game refusal (off since M7b, where mixes run: frontend_xgame; css_phase never READY, the banner) and its end once both pick Melee;
//   2. the match binds two Melee fighters (Entity.game, their kinds) on Final Destination, hits land;
//   3. results: Marth 1st, Fox 2nd with four falls, the kill-frame scene (kf_check.h), START
//      accepted from RESULTS_GENERIC_START_TICK on;
//   4. a restore of tick t-K and a resim gives identical session bytes, sim checksums and draw
//      lists at every tick; negative control: a flipped input bit diverges.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bot.h"
#include "fsession.h"
#include "ui/results_pool.h"
#include "lap_check.h"
#include "kf_check.h"
#include "gamedata.h"
#include "melee_game.h"

#define K 7
#define MAX_TICKS 9000

static Manifest s_manifest;
static SessionContent s_content;
static AssetCache s_cache;
static LapWatch s_lap;
static FSession s_run, s_tmp;
static u8 *s_ring[K + 1];
static u8 *s_a, *s_b;
static UiDrawList s_dl;

// Script milestones, found as the plain run goes (the resim replays the same frames by tick).
static s32 s_melee_t = -1;    // P2's tab click lands (its game becomes Melee)
static s32 s_start_t = -1;    // P1 presses START
static s32 s_match_t = -1;    // first match tick
static s32 s_results_t = -1;
static bool s_mixed_refused, s_bf_seen;
static s32 s_mixed_t;

static const MatchAssets *get_assets(void *user, const MatchKey *k)
{
    AssetEntry *e = asset_cache_get((AssetCache *)user, k, false);
    return e ? e->assets : NULL;
}

// The recorded pads: what the plain run sent each tick, replayed verbatim by every resim.
static PadFrame s_in[MAX_TICKS][SESSION_MAX_PLAYERS];

static void steer(const FSession *s, s32 p, UiRect r, PadFrame *f)
{
    f32 dx = r.x + r.w * 0.5F - s->st.menus.cursor_x[p], dy = r.y + r.h * 0.5F - s->st.menus.cursor_y[p];
    f->sx = (s8)(dx > 8.0F ? 127 : dx < -8.0F ? -127 : dx > 0.6F ? 55 : dx < -0.6F ? -55 : 0);
    f->sy = (s8)(dy > 8.0F ? -127 : dy < -8.0F ? 127 : dy > 0.6F ? -55 : dy < -0.6F ? 55 : 0);
}

static bool inside(const FSession *s, s32 p, UiRect r)
{
    return ui_hit((UiRect){ r.x + 1.0F, r.y + 1.0F, r.w - 2.0F, r.h - 2.0F }, s->st.menus.cursor_x[p], s->st.menus.cursor_y[p]);
}

// The live script: decides this tick's pads from the plain run's state (then they are recorded).
static void script(const FSession *s, s32 t, PadFrame *in)
{
    memset(in, 0, sizeof(PadFrame) * SESSION_MAX_PLAYERS);
    const MenuState *m = &s->st.menus;
    const SessionContent *c = s->content;
    bool edge = (t & 1) == 0;
    bool two_games = false;   // (mixed picks run since M7b: frontend_xgame checks the mix rules)
    if (s->st.phase == SESSION_CSS) {
        if (!m->active[0]) { if (edge) in[0].buttons = PAD_A; return; }
        if (!m->active[1]) { if (edge) in[1].buttons = PAD_START; return; }
        // (the merged layout's game picker; a slices cell picks its game: FRONTEND §3.13)
        if (m->game[0] != MGAME_MELEE && !session_css_slices(c)) { if (edge) in[0].buttons = PAD_Y; return; }
        s32 fox = session_cell_find_in(c, "fox", MGAME_MELEE), marth = session_cell_find_in(c, "marth", MGAME_MELEE);
        if (!m->ready[0]) {
            steer(s, 0, css_cell_aim(&s->st.menus, c, 0, fox), &in[0]);
            if (inside(s, 0, css_cell_aim(&s->st.menus, c, 0, fox)) && edge) in[0].buttons = PAD_A;
        }
        if (two_games && m->game[1] == MGAME_SSB64 && !s_mixed_refused) {
            // P2 locks SSB64's Fox: both locked, but on different games.
            if (!m->ready[1]) {
                steer(s, 1, css_cell_aim(&s->st.menus, c, 1, fox), &in[1]);
                if (inside(s, 1, css_cell_aim(&s->st.menus, c, 1, fox)) && edge) in[1].buttons = PAD_A;
            } else if (m->ready[0]) {
                s_mixed_refused = true;   // checked by the caller from here for a while
                s_mixed_t = t;
            }
            return;
        }
        // Both locked on different games: START must do nothing for a while.
        if (s_mixed_refused && t < s_mixed_t + 40) {
            if (edge) in[0].buttons = PAD_START;
            return;
        }
        if (m->game[1] != MGAME_MELEE && (m->ready[1] || !session_css_slices(c))) {
            if (m->ready[1]) { if (edge) in[1].buttons = PAD_B; return; }
            UiRect tab = css_game_tab_rect(m, c, 1, MGAME_MELEE);
            steer(s, 1, tab, &in[1]);
            if (inside(s, 1, tab) && edge) in[1].buttons = PAD_A;
            return;
        }
        if (s_melee_t < 0) s_melee_t = t;
        if (!m->ready[1]) {
            steer(s, 1, css_cell_aim(&s->st.menus, c, 1, marth), &in[1]);
            if (inside(s, 1, css_cell_aim(&s->st.menus, c, 1, marth)) && edge) in[1].buttons = PAD_A;
            return;
        }
        if (!m->ready[0]) return;
        if (m->css_phase == CSS_READY && edge) {
            in[0].buttons = PAD_START;
            if (s_start_t < 0) s_start_t = t;
        }
        return;
    }
    if (s->st.phase == SESSION_STAGE) { // the stage select: its picker hovers Battlefield, then picks Final Destination
        const StageSelState *ss = &s->st.stagesel;
        s32 pk = s->st.party.picker;
        s32 bf = bot_stage_index(c, MGAME_MELEE, 1), fd = bot_stage_index(c, MGAME_MELEE, 0);
        if (pk < 0) return;
        if (ss->pick[pk] == bf) s_bf_seen = true;
        UiRect r = stagesel_cell_rect(&s->st, c, s_bf_seen ? fd : bf);
        steer(s, pk, r, &in[pk]);
        if (s_bf_seen && inside(s, pk, r) && edge) in[pk].buttons = PAD_A;
        return;
    }
    if (s->st.phase == SESSION_MATCH) {
        const World *w = &s->sim.world;
        s32 u = (s32)(s->st.tick - s->st.phase_tick);
        if (u < 400 && w->nentities >= 2) { // the fight
            f32 dx = w->entities[1].posture.pos.x - w->entities[0].posture.pos.x;
            s8 toward = dx > 0 ? 127 : -127;
            s32 k = u % 100;
            if (dx > 14.0F || dx < -14.0F) in[0].sx = toward;
            else if (k < 30) in[0].buttons = (u16)((u & 7) == 0 ? PAD_A : 0);        // jabs
            else if (k < 34) in[0].cx = toward;                                     // forward smash
            else if (k > 70 && k < 73) in[0].buttons = PAD_Z;                        // grab
            else if (k > 80 && k < 84) in[0].sx = (s8)-toward;                       // (back throw)
            if (u % 150 > 110 && u % 150 < 125) in[1].r = 200, in[1].buttons = PAD_R;   // shield
            else if (u % 90 == 45 || u % 90 == 47) in[1].buttons = PAD_A;
        } else { // Fox runs off the right side every stock
            in[0].sx = 127;
        }
        return;
    }
    if (s->st.phase == SESSION_RESULTS && s_results_t >= 0) {
        // One START too early (ignored), one once accepted.
        u32 rt = s->st.timer;
        if (rt == 40 || rt == RESULTS_GENERIC_START_TICK + 3) in[1].buttons = PAD_START;
    }
}

static KfWatch s_kf;   // (the kill frames, kf_check.h)

static void step(FSession *s, s32 t, s32 flip)
{
    PadFrame in[SESSION_MAX_PLAYERS];
    memcpy(in, s_in[t], sizeof in);
    if (t == flip) in[0].buttons ^= PAD_X;   // a jump the plain run does not have (or one it lacks)
    MatchKey k;
    if (fsession_pending_key(s, &k)) asset_cache_get(&s_cache, &k, true);
    fsession_step(s, in);
    lap_push(s);   // (the victory lap: the survivors past the blast line, lap_check.h)
}

int main(int argc, char **argv)
{
    GameDataPaths paths = { { 0 } };
    for (int i = 1; i < argc; i++) gamedata_arg(&paths, argc, argv, &i);
    u32 games = gamedata_open(&paths, (1u << MGAME_SSB64) | (1u << MGAME_MELEE));
    if (!(games & (1u << MGAME_MELEE))) {
        printf("SKIP: no Melee disc\n");
        return 0;
    }
    char err[256];
    if (manifest_load(&s_manifest, SM_SOURCE_DIR "/data/fighters.toml", err, sizeof err)) {
        printf("FAIL: manifest: %s\n", err);
        return 1;
    }
    if (session_content_load(&s_content, &s_manifest, games, err, sizeof err) || !(s_content.games & (1u << MGAME_MELEE))) {
        printf("FAIL: content: %s\n", err);
        return 1;
    }
    bool two_games = false;   // (mixed picks run since M7b: frontend_xgame checks the mix rules)
    asset_cache_init(&s_cache, true);
    FSessionAssets fa = { get_assets, &s_cache };
    size_t n = fsession_state_size();
    for (s32 i = 0; i <= K; i++) s_ring[i] = malloc(n);
    s_a = malloc(n);
    s_b = malloc(n);
    s_content.flags |= SESSION_CONTENT_NO_COUNTDOWN;   // (scripted tick by tick from the match's first)
    kf_watch_init(&s_kf);
    fsession_init(&s_run, &s_content, fa, 4242);
    fsession_init(&s_tmp, &s_content, fa, 4242);

    int fails = 0, resim_bad = 0, compared_sim = 0, hits = 0, models_seen = 0, mixed_ticks = 0, mixed_ready = 0;
    s32 n_melee = 0, kinds[2] = { -1, -1 };
    bool back_to_css = false, flipped_checked = false, bf = false;
    s32 early_start = -1, back_t = -1;
    s32 t = 0;
    for (; t < MAX_TICKS && !back_to_css; t++) {
        fsession_save(&s_run, s_ring[t % (K + 1)]); // state before tick t
        script(&s_run, t, s_in[t]);
        step(&s_run, t, -1);
        lap_watch(&s_lap, &s_run);
        s_dl = s_run.dl;
        const FsState *st = &s_run.st;
        if (s_mixed_refused && st->phase == SESSION_CSS && st->menus.game[1] == MGAME_SSB64 && st->menus.ready[1]) {
            mixed_ticks++;
            mixed_ready += st->menus.css_phase != CSS_SELECT || !css_mixed(&st->menus, &s_content);
        }
        if (s_match_t < 0 && st->phase == SESSION_MATCH) {
            s_match_t = t;
            const World *w = &s_run.sim.world;
            for (s32 i = 0; i < w->nentities && i < 2; i++) {
                n_melee += w->entities[i].game == SM_GAME_MELEE;
                kinds[i] = entity_char(w, &w->entities[i])->kind;
            }
            bf = s_bf_seen && s_content.stages[st->desc.stage].game == MGAME_MELEE &&
                 !strcmp(match_melee_stage(s_content.stages[st->desc.stage].gkind), "last");
        }
        if (st->phase == SESSION_MATCH)
            for (u32 i = 0; i < s_run.sim.world.hitlog.n; i++) hits += s_run.sim.world.hitlog.ev[i].kind == SM_HEV_DAMAGE;
        if (st->phase == SESSION_RESULTS && s_results_t < 0) s_results_t = t;
        if (st->phase == SESSION_RESULTS) {
            s32 k = 0;
            for (s32 i = 0; i < s_dl.count; i++) k += s_dl.cmd[i].kind == UI_CMD_MODEL && s_dl.cmd[i].id == UI_MODEL_KILL_FRAME;
            models_seen += k == 1;
            kf_results(&s_kf, &s_run, &s_dl);
            if (st->timer == 41 && early_start < 0) early_start = t;
        }
        if (s_results_t >= 0 && st->phase == SESSION_CSS) back_to_css = true, back_t = t;
        s32 u0 = t + 1 - K;
        if (u0 < 0) continue;
        fsession_load(&s_tmp, s_ring[u0 % (K + 1)]);
        for (s32 u = u0; u <= t; u++) step(&s_tmp, u, -1);
        fsession_save(&s_run, s_a);
        fsession_save(&s_tmp, s_b);
        kf_compare(&s_kf, &s_run, &s_tmp);
        bool same = !memcmp(s_a, s_b, n) && fsession_checksum(&s_run) == fsession_checksum(&s_tmp) && !memcmp(&s_tmp.dl, &s_dl, sizeof s_dl);
        if (st->phase == SESSION_MATCH) {
            same = same && s_tmp.st.phase == SESSION_MATCH && sim_checksum(&s_run.sim) == sim_checksum(&s_tmp.sim);
            compared_sim++;
        }
        if (!same && resim_bad++ < 3) printf("FAIL: resim %d..%d differs (phase %u)\n", (int)u0, (int)t, st->phase);
        if (!flipped_checked && st->phase == SESSION_MATCH && s_match_t >= 0 && t > s_match_t + 60) {
            flipped_checked = true;
            fsession_load(&s_tmp, s_ring[u0 % (K + 1)]);
            for (s32 u = u0; u <= t; u++) step(&s_tmp, u, u0 + 1);
            if (fsession_checksum(&s_tmp) == fsession_checksum(&s_run) || sim_checksum(&s_tmp.sim) == sim_checksum(&s_run.sim)) {
                printf("FAIL: negative control: a flipped input did not change the session\n");
                fails++;
            }
        }
    }
    if (resim_bad) fails++;
    printf("victory lap: the latched result %s; the survivors past the blast line for %d lap ticks, never KO'd\n",
           s_lap.have && !s_lap.changes ? "stood" : "CHANGED", (int)s_lap.lap_ticks);
    if (!s_lap.have || s_lap.changes || !s_lap.pushed) {
        printf("FAIL: the victory lap (decided %d, changes %d, pushed %d)\n", (int)s_lap.have, (int)s_lap.changes, (int)s_lap.pushed);
        fails++;
    }
    const MatchStats *ms = &s_run.st.stats;
    printf("content: games %x, %d cells, %d roster entries, %d stages\n", s_content.games, (int)s_content.ncells,
           (int)s_content.nroster, (int)s_content.nstages);
    printf("css: mixed refused for %d ticks (%d armed), both Melee at %d, start at %d; match at %d: %d Melee fighters (kinds %d, %d)%s, "
           "%d hits\n",
           mixed_ticks, mixed_ready, (int)s_melee_t, (int)s_start_t, (int)s_match_t, (int)n_melee, (int)kinds[0], (int)kinds[1],
           bf ? " on Final Destination (Battlefield picked on the way)" : "", hits);
    printf("results at %d: places %u/%u, falls %u/%u, sds %u/%u, kos %u/%u, winner P%u; %d ticks with the kill-frame scene; back at %d\n",
           (int)s_results_t, ms->place[0], ms->place[1], ms->falls[0], ms->falls[1], ms->sds[0], ms->sds[1], ms->kos[0], ms->kos[1],
           (unsigned)ms->winner + 1, models_seen, (int)back_t);
    if (two_games && (mixed_ticks < 10 || mixed_ready)) {
        printf("FAIL: the mixed-game pick was not refused\n");
        fails++;
    }
    if (s_match_t < 0 || n_melee != 2 || kinds[0] != melee_kind_from_name("fox") || kinds[1] != melee_kind_from_name("marth") || !bf) {
        printf("FAIL: the match is not Fox vs Marth on Final Destination\n");
        fails++;
    }
    if (!hits) {
        printf("FAIL: no hit landed\n");
        fails++;
    }
    if (s_results_t < 0 || ms->place[0] != 1 || ms->place[1] != 0 || ms->winner != 1 || ms->falls[0] != FSESSION_STOCKS || ms->falls[1]) {
        printf("FAIL: results data\n");
        fails++;
    }
    if (!models_seen) {
        printf("FAIL: no kill-frame scene command on the results\n");
        fails++;
    }
    fails += kf_report(&s_kf);
    if (!back_to_css || early_start < 0 || back_t - s_results_t != RESULTS_GENERIC_START_TICK + 4) {
        printf("FAIL: START on the results screen (early one ignored, the accepted one returns on its tick)\n");
        fails++;
    }
    printf(fails ? "FAIL\n" : "ok (%d resims of %d ticks, %d with sim_checksum; state %zu B)\n", t - K + 1, K, compared_sim, n);
    for (s32 i = 0; i <= K; i++) free(s_ring[i]);
    free(s_a);
    free(s_b);
    asset_cache_free(&s_cache);
    gamedata_close();
    return fails != 0;
}
