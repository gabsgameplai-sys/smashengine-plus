// frontend_ultimate — Ultimate through the frontend session (FRONTEND §3.8 M6f): the game picker, an
// Ultimate match through the Sim API and its MatchAssets, the results screen, all rolling back.
//
//   frontend_ultimate [--rom ROM] [--iso MELEE_ISO] [--brawl-iso BRAWL_ISO] [--sm4sh-wua WUA] [--ult-arc ARC]
//                     [--roster] [--trace NAME] [--bench] [--stages] [--stagebx] [--stagemesh [ID]]
//
// Content: every game whose data opens (SKIP without data.arc). Script (as frontend_sm4sh's):
//   character select: P1 and P2 join; P1 picks Ultimate on its game picker (a tab click), P2 stays on
//   the content's first game and both lock Fox: with another game present the screen must refuse to
//   start a mixed-game match; P2 takes Ultimate too, P1 locks Fox, P2 Mario, on Final Destination (the
//   only Ultimate stage offered), and starts.
//   match: Fox dashes at Mario and attacks (jabs, a forward smash on the C-stick, a grab and a back
//   throw), Mario shields (the analog trigger) and attacks back; then Fox runs off the stage every
//   stock (Ultimate's own KO check puts him in Dead, then the stock rules count the stock and respawn
//   him) while Mario waits; the game ends and the results screen opens.
// Checks:
//   1. the mixed-game refusal (off since M7b, where mixes run: frontend_xgame; css_phase never READY, the banner) and its end once both pick Ultimate;
//   2. the match binds two Ultimate fighters (Entity.game, their kinds) on Final Destination; hits land;
//      the 1v1 damage multiplier is on (1.2: two players, items off, as the sim decides at the start);
//   3. results: Mario 1st, Fox 2nd with four falls, every fall a KO credited to the other port or a
//      self-destruct, the kill-frame scene (kf_check.h), START accepted from
//      RESULTS_GENERIC_START_TICK on;
//   4. a restore of tick t-K and a resim gives identical session bytes, sim checksums and draw lists
//      at every tick; negative control: a flipped input bit diverges;
//
// --roster instead runs every playable Ultimate fighter of the manifest (whatever its status) through
// a scripted mirror match on Final Destination through the Sim API: movement, jumps, the attacks the
// module simulates (ult_attack.c), a grab and throw, shield, dodges, getting hit, a KO and respawn,
// with a restore and resim every 23 ticks; it prints one line per fighter for data/fighters.toml's
// `status`. Exit 0 unless a fighter fails to load or diverges on resim.
// --stages is the stage smoke test (no trace, no script): for each stage of MATCH_ULT_STAGES, Cloud and Fox stand
// neutral for 900 ticks from the stage's spawns; it asserts nobody is KO'd or leaves the blast zone, both
// reach the ground and none sits below the stage's lowest floor line, every position stays finite, the sim
// raised no warning, and a restore + resim every 37 ticks gives the same checksum. One line per stage.
// --stagebx is the Brawl / Smash 4 stages' Ultimate versions' check (PB-U-STGBX): per stage the lvd's counts, spawns on floors, a 1200-tick
// match saved and replayed (the tilt and the moving parts are functions of the tick and the seed), and Lylat's tilt range.
// --stagemesh [ID] checks every normal-form stage's collision against the model sets drawn (STAGE-ULT 2026-12-23; see stage_mesh below).
// --bench times world_step for a Fox-Mario match (per tick, and a rollback frame: restore + 9 steps
// + 9 saves) and prints the snapshot sizes.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "bot.h"
#include "fsession.h"
#include "ui/results_pool.h"
#include "lap_check.h"
#include "kf_check.h"
#include "gamedata.h"
#include "ult_fighters.h"
#include "ult_game.h"
#include "ult_stage.h"
#include "ult_model.h"
#include "sm_env.h"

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

static s32 s_game_t = -1;     // P2's tab click lands (its game becomes Smash 4)
static s32 s_start_t = -1;
static s32 s_match_t = -1;
static s32 s_results_t = -1;
static bool s_mixed_refused, s_bf_seen;
static s32 s_mixed_t;
#define WALKING(a) (ult_cext(a)->status == UST_WALK)

static s32 kind_of(const char *name)
{
    for (s32 i = 0; i < ULT_NKINDS; i++)
        if (!strcmp(kUltKindNames[i], name)) return i;
    return -1;
}
static const char *st_name(s32 s) { const char *n = ult_status_label(s); return n ? n : "?"; }

static double now_ms(void)
{
    struct timespec ts;
    timespec_get(&ts, TIME_UTC);
    return (double)ts.tv_sec * 1e3 + (double)ts.tv_nsec * 1e-6;
}

static const MatchAssets *get_assets(void *user, const MatchKey *k)
{
    AssetEntry *e = asset_cache_get((AssetCache *)user, k, false);
    return e ? e->assets : NULL;
}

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

static bool click(const FSession *s, s32 p, UiRect r, bool edge, PadFrame *in)
{
    steer(s, p, r, &in[p]);
    if (inside(s, p, r) && edge) {
        in[p].buttons = PAD_A;
        return true;
    }
    return false;
}

static void script(const FSession *s, s32 t, PadFrame *in)
{
    memset(in, 0, sizeof(PadFrame) * SESSION_MAX_PLAYERS);
    const MenuState *m = &s->st.menus;
    const SessionContent *c = s->content;
    bool edge = (t & 1) == 0;
    bool other_game = false;   // (mixed picks run since M7b: frontend_xgame checks the mix rules)
    if (s->st.phase == SESSION_CSS) {
        if (!m->active[0]) { if (edge) in[0].buttons = PAD_A; return; }
        if (!m->active[1]) { if (edge) in[1].buttons = PAD_START; return; }
        // (the merged layout's game picker; a slices cell picks its game: FRONTEND §3.13)
        if (m->game[0] != MGAME_ULTIMATE && !session_css_slices(c)) { click(s, 0, css_game_tab_rect(m, c, 0, MGAME_ULTIMATE), edge, in); return; }
        s32 fox = session_cell_find_in(c, "fox", MGAME_ULTIMATE), mario = session_cell_find_in(c, "mario", MGAME_ULTIMATE);
        if (!m->ready[0]) click(s, 0, css_cell_aim(&s->st.menus, c, 0, fox), edge, in);
        if (other_game && m->game[1] != MGAME_ULTIMATE && !s_mixed_refused) {
            if (!m->ready[1]) click(s, 1, css_cell_aim(&s->st.menus, c, 1, fox), edge, in);
            else if (m->ready[0]) {
                s_mixed_refused = true;
                s_mixed_t = t;
            }
            return;
        }
        if (s_mixed_refused && t < s_mixed_t + 40) {
            if (edge) in[0].buttons = PAD_START;
            return;
        }
        if (m->game[1] != MGAME_ULTIMATE && (m->ready[1] || !session_css_slices(c))) {
            if (m->ready[1]) { if (edge) in[1].buttons = PAD_B; return; }
            click(s, 1, css_game_tab_rect(m, c, 1, MGAME_ULTIMATE), edge, in);
            return;
        }
        if (s_game_t < 0) s_game_t = t;
        if (!m->ready[1]) {
            click(s, 1, css_cell_aim(&s->st.menus, c, 1, mario), edge, in);
            return;
        }
        if (!m->ready[0]) return;
        if (m->css_phase == CSS_READY && edge) {
            in[0].buttons = PAD_START;
            if (s_start_t < 0) s_start_t = t;
        }
        return;
    }
    if (s->st.phase == SESSION_STAGE) { // the stage select: its picker picks Final Destination (the one stage offered)
        s32 pk = s->st.party.picker, fd = bot_stage_index(c, MGAME_ULTIMATE, 0);
        s_bf_seen = true;
        if (pk >= 0) click(s, pk, stagesel_cell_rect(&s->st, c, fd), edge, in);
        return;
    }
    if (s->st.phase == SESSION_MATCH) {
        const World *w = &s->sim.world;
        s32 u = (s32)(s->st.tick - s->st.phase_tick);
        if (u < 700 && w->nentities >= 2) { // the fight: Fox acts from Wait, one move at a time
            f32 dx = w->entities[1].posture.pos.x - w->entities[0].posture.pos.x;
            s8 toward = dx > 0 ? 127 : -127;
            s32 s0 = ult_cext(&w->entities[0])->status;
            static s32 act, next_act;   // the script's own progress (it runs on the plain run only)
            if (u == 0) act = 0, next_act = 0;
            if (s0 == UST_CATCH_WAIT) {
                in[0].sx = (s8)-toward;                                             // a back throw
            } else if (s0 == UST_WAIT || s0 == UST_WALK) {
                if (dx > 12.0F || dx < -12.0F) in[0].sx = (s8)(toward / 2);         // walk up (a dash would make the dash attack)
                else if (s0 == UST_WAIT && u >= next_act) {
                    s32 k = act++ % 6;
                    if (k < 3) in[0].buttons = PAD_A;                                // jabs
                    else if (k == 3) in[0].cx = toward;                              // a forward smash (C-stick)
                    else in[0].buttons = PAD_Z;                                      // a grab
                    next_act = u + 25;
                }
            }
            if (u % 450 > 110 && u % 450 < 125) in[1].r = 200;                       // Mario shields (analog; once in 450 ticks: the shield's re-entry lock now runs out, 42b, so a shield every 150 ticks kept the dummy alive past the match)
            else if (u % 90 == 45 || u % 90 == 47) in[1].buttons = PAD_A;
        } else { // Fox runs off the stage every stock, away from Mario (who may stand at the edge he runs for: the shield works for good since 42a, so he no longer ends the fight somewhere else)
            bool have = w->nentities >= 2;
            in[0].sx = (s8)(have && w->entities[1].posture.pos.x > w->entities[0].posture.pos.x ? -127 : 127);
        }
        return;
    }
    if (s->st.phase == SESSION_RESULTS && s_results_t >= 0) {
        u32 rt = s->st.timer;
        if (rt == 40 || rt == RESULTS_GENERIC_START_TICK + 3) in[1].buttons = PAD_START;
    }
}

static KfWatch s_kf;   // (the kill frames, kf_check.h)

static void step(FSession *s, s32 t, s32 flip)
{
    PadFrame in[SESSION_MAX_PLAYERS];
    memcpy(in, s_in[t], sizeof in);
    if (t == flip) in[0].buttons ^= PAD_X;
    MatchKey k;
    if (fsession_pending_key(s, &k)) asset_cache_get(&s_cache, &k, true);
    fsession_step(s, in);
    lap_push(s);   // (the victory lap: the survivors past the blast line, lap_check.h)
}

// --- roster sweep ------------------------------------------------------------------------------------

typedef struct Sweep {
    bool loaded, finite, resim_ok;
    f32 moved, max_y;
    s32 air_ticks, statuses, hits_dealt, hits_taken, falls, stuck, stuck_status, nbones;
    bool jab, smash, grab_tried, grabbed, thrown, shielded, dodged;
    u32 moves;   // bit per move reached: tilt s/hi/lw, smash s/hi/lw, dash attack, aerial, landing lag, roll, air dodge
    double build_ms;
} Sweep;

static bool finite3(Vec3 v)
{
    f32 a[3] = { v.x, v.y, v.z };
    for (int i = 0; i < 3; i++)
        if (a[i] != a[i] || a[i] > 1e6F || a[i] < -1e6F) return false;
    return true;
}

// Player 0's pads for tick u of the mirror match (player 1 the dummy's). Sticks at 120, the module's
// full tilt (its axis byte / 120); walks at half.
static void sweep_pads(const World *w, s32 u, SmPad *p)
{
    memset(p, 0, sizeof(SmPad) * 2);
    if (w->nentities < 2) return;
    const Entity *a = &w->entities[0], *b = &w->entities[1];
    // Chase the dummy, but not off Final Destination (its edges are at +-86.9; nothing grabs a ledge).
    f32 bx = b->posture.pos.x < -76.0F ? -76.0F : b->posture.pos.x > 76.0F ? 76.0F : b->posture.pos.x;
    f32 dx = bx - a->posture.pos.x;
    s8 toward = dx > 0 ? 120 : -120;
    bool edge = (u & 1) == 0;
    if (u < 60) p[0].sx = (s8)(toward / 2);                        // walk
    else if (u < 90) p[0].sx = toward;                             // dash, run
    else if (u < 94) p[0].buttons = SM_PAD_X;                      // jump
    else if (u >= 110 && u < 113) p[0].buttons = SM_PAD_X;         // double jump
    else if (u >= 130 && u < 136) p[0].sy = -120;                  // fast fall
    else if (u >= 150 && u < 1450) {
        s32 m = (u - 150) / 100 % 13, k = (u - 150) % 100;
        if (m == 12) m = 5;   // a second grab
        f32 near = m == 5 ? 3.0F : m == 9 ? 30.0F : 8.0F, adx = dx < 0.0F ? -dx : dx;
        if (k < 46) {
            if (adx > near) p[0].sx = adx > near + 20.0F ? toward : (s8)(toward / 2);
            if (adx > near + 20.0F && WALKING(a)) p[0].sx = 0;   // let go a tick: the next push is a flick (a dash)
        } else if (k >= 46 && k < 48) {
            if ((dx > 0.0F) != (a->posture.facing > 0)) p[0].sx = (s8)(toward / 2);
        } else if (k >= 50) {   // (after the approach's run brake)
            s32 j = k - 50;
            switch (m) {
            case 0: if (j < 20 && edge && j % 6 == 0) p[0].buttons = SM_PAD_A; break;                      // jabs
            case 1: if (j < 3) p[0].sx = (s8)(toward / 2), p[0].buttons = j == 0 ? SM_PAD_A : 0; break;   // forward tilt
            case 2: if (j < 8) p[0].sy = -90, p[0].buttons = j == 5 ? SM_PAD_A : 0; break;                // down tilt
            case 3: if (j < 3) p[0].cx = toward; break;                                                   // forward smash (C-stick)
            case 4: if (j < 3) p[0].cy = 120; break;                                                      // up smash (C-stick)
            case 5:                                                                                       // grab, pummel, throw
                if (j < 3) p[0].buttons = SM_PAD_Z;
                else if (j == 15 || j == 21) p[0].buttons = SM_PAD_A;
                else if (j >= 30 && j < 34) p[0].sx = (s8)-toward;
                break;
            case 6: if (j < 3) p[0].buttons = SM_PAD_X; else if (j >= 7 && j < 9) p[0].buttons = SM_PAD_A; break;   // aerial
            case 7: if (j < 30) p[0].buttons = SM_PAD_L, p[0].l = 255; break;                             // shield
            case 8:                                                                                       // spot dodge, then a roll
                if (j < 3) p[0].buttons = SM_PAD_R, p[0].r = 255;
                else if (j < 5) p[0].buttons = SM_PAD_R, p[0].r = 255, p[0].sy = -120;
                else if (j >= 30 && j < 33) p[0].buttons = SM_PAD_R, p[0].r = 255;
                else if (j >= 33 && j < 35) p[0].buttons = SM_PAD_R, p[0].r = 255, p[0].sx = toward;
                break;
            case 9: if (j < 12) p[0].sx = toward; if (j == 10) p[0].buttons = SM_PAD_A; break;            // dash attack
            case 10: if (j < 3) p[0].cy = -120; break;                                                    // down smash (C-stick)
            case 11: if (j < 3) p[0].sy = 50, p[0].buttons = j == 0 ? SM_PAD_A : 0; break;                // up tilt
            }
        }
        // the dummy attacks during the ground attacks' segments only (a grab or an aerial it would interrupt)
        bool dummy_acts = m != 5 && m != 6;
        if (dummy_acts && (u % 70 == 20 || u % 70 == 22)) p[1].buttons = SM_PAD_A;
        if (dummy_acts && u % 140 == 115) p[1].buttons = SM_PAD_A, p[1].sx = (s8)(dx > 0 ? -toward / 2 : toward / 2);   // a forward tilt (a fighter may lack the jab)
        if (u % 300 > 240 && u % 300 < 270) p[1].buttons = SM_PAD_R, p[1].r = 255;
    } else if (u >= 1450) {
        p[0].sx = 127;
    }
}

static const char *s_trace_name;

static int roster_sweep(void)
{
    int bad = 0, n = 0;
    printf("%-13s %-10s %6s %5s %5s %4s %4s %4s %4s %-10s %4s %4s %4s %4s %4s %4s %9s %5s %4s\n", "fighter", "status", "build", "bones",
           "moved", "air", "stat", "jab", "smsh", "moves", "hit", "took", "grab", "thrw", "shld", "KO", "stuck", "resim", "fin");
    for (s32 kind = 0; kind < ULT_NKINDS; kind++) {
        const char *name = kUltKindNames[kind];
        s32 fi = manifest_find_kind(&s_manifest, MGAME_ULTIMATE, name);
        if (fi < 0 || !s_manifest.f[fi].playable) continue;
        if (s_trace_name && strcmp(s_trace_name, name)) continue;
        n++;
        Sweep r;
        memset(&r, 0, sizeof r);
        MatchKey k;
        memset(&k, 0, sizeof k);
        k.stage_game = SM_GAME_ULTIMATE;
        k.stage = 0;
        k.nchars = 1;
        k.games[0] = SM_GAME_ULTIMATE;
        k.kinds[0] = kind;
        for (s32 q = 1; q < MATCH_KEY_CHARS; q++) k.kinds[q] = -1;
        AssetCache cache;
        asset_cache_init(&cache, true);
        AssetEntry *e = asset_cache_get(&cache, &k, true);
        r.loaded = e != NULL;
        r.build_ms = cache.last_build_ms;
        const char *status = kManifestStatusNames[s_manifest.f[fi].status[MGAME_ULTIMATE]];
        if (!r.loaded) {
            printf("%-13s %-10s LOAD FAILED\n", name, status[0] ? status : "-");
            bad++;
            asset_cache_free(&cache);
            continue;
        }
        static Sim sim, tmp;
        sim_init(&sim, e->assets, 99, 4);
        sim_init(&tmp, e->assets, 99, 4);
        CharId chr = (CharId)asset_char_for(e->assets, SM_GAME_ULTIMATE, kind);
        r.nbones = ((const UltChar *)e->assets->chars[chr])->skel.njoints;
        SimSlot slots[2] = { { chr, 0 }, { chr, 1 } };
        sim_start_match(&sim, slots, 2);
        sim_rules_enable(&sim, 2);
        size_t sz = sim_state_size(&sim);
        u8 *ring[K + 1];
        for (s32 q = 0; q <= K; q++) ring[q] = malloc(sz);
        static SmPad pads[2300][2];
        u8 seen[0x200];
        memset(seen, 0, sizeof seen);
        r.finite = r.resim_ok = true;
        f32 x0 = sim.world.entities[0].posture.pos.x;
        s32 run_status = -1, run = 0;
        const s32 T = 2200;
        for (s32 u = 0; u < T; u++) {
            sim_save(&sim, ring[u % (K + 1)]);
            sweep_pads(&sim.world, u, pads[u]);
            u16 kos0 = sim.world.rules.kos[0];
            sim_step_pads(&sim, pads[u], 2);
            const World *w = &sim.world;
            if (w->rules.kos[0] > kos0) r.falls++;
            for (s32 q = 0; q < w->nentities; q++) {
                const Entity *en = &w->entities[q];
                if (en->kind == SM_KIND_FIGHTER && !finite3(en->posture.pos)) r.finite = false;
            }
            const Entity *a = &w->entities[0];
            if (s_trace_name && w->nentities > 1)
                printf("  %4d pad %4d %4d %04x | %-12s f%-5.1f (%7.2f %7.2f) | %-12s (%7.2f %7.2f) %5.1f%%\n", (int)u, pads[u][0].sx,
                       pads[u][0].sy, pads[u][0].buttons, st_name(ult_cext(a)->status),
                       (double)ult_cext(a)->frame, (double)a->posture.pos.x, (double)a->posture.pos.y,
                       st_name(ult_cext(&w->entities[1])->status),
                       (double)w->entities[1].posture.pos.x, (double)w->entities[1].posture.pos.y, (double)w->entities[1].fighter.percent);
            if (a->kind == SM_KIND_FIGHTER) {
                const UltExt *x = ult_cext(a);
                if (x->status >= 0 && x->status < (s32)sizeof seen) seen[x->status] = 1;
                f32 d = a->posture.pos.x - x0;
                if (u < 150 && (d > r.moved || -d > r.moved)) r.moved = d > 0 ? d : -d;
                if (a->situation == SM_AIR && u < 150) r.air_ticks++;
                if (x->status == UST_ATTACK) r.jab = true;
                if (x->status == UST_ATTACK_S4 || x->status == UST_ATTACK_S4_START) r.smash = true;
                if (x->status == UST_CATCH) r.grab_tried = true;
                if (x->status == UST_CATCH_PULL || x->status == UST_CATCH_WAIT) r.grabbed = true;
                if (x->status == UST_THROW) r.thrown = true;
                if (x->status == UST_GUARD || x->status == UST_GUARD_ON) r.shielded = true;
                if (x->status == UST_ESCAPE) r.dodged = true;
                static const s32 kMoves[] = { UST_ATTACK_S3, UST_ATTACK_HI3, UST_ATTACK_LW3, UST_ATTACK_S4, UST_ATTACK_HI4,
                                              UST_ATTACK_LW4, UST_ATTACK_DASH, UST_ATTACK_AIR, UST_LANDING_ATTACK_AIR, UST_ESCAPE_F };
                for (u32 q = 0; q < SM_ARRAY_COUNT(kMoves); q++)
                    if (x->status == kMoves[q] || (kMoves[q] == UST_ESCAPE_F && x->status == UST_ESCAPE_B)) r.moves |= 1u << q;
                run = x->status == run_status ? run + 1 : 1;
                run_status = x->status;
                if (u >= 150 && u < 1450 && x->status != UST_WAIT && run > r.stuck) r.stuck = run, r.stuck_status = x->status;
            }
            for (u32 h = 0; h < w->hitlog.n; h++) {
                const HitEvent *ev = &w->hitlog.ev[h];
                if (ev->kind != SM_HEV_DAMAGE) continue;
                if (ev->attacker == 0) r.hits_dealt++;
                if (ev->victim == 0) r.hits_taken++;
            }
            if (u >= K && u % 23 == 0) {
                sim_load(&tmp, ring[(u + 1 - K) % (K + 1)]);
                for (s32 v = u + 1 - K; v <= u; v++) sim_step_pads(&tmp, pads[v], 2);
                if (sim_checksum(&tmp) != sim_checksum(&sim)) r.resim_ok = false;
            }
        }
        for (s32 q = 0; q < 0x200; q++) r.statuses += seen[q];
        for (s32 q = 0; q <= K; q++) free(ring[q]);
        char stuck[24];
        snprintf(stuck, sizeof stuck, "%d@%s", (int)r.stuck, st_name(r.stuck_status));
        char warn[160] = "";
        for (u32 q = 0, at = 0; q < sim.nwarned && at + 12 < sizeof warn; q++)
            at += (u32)snprintf(warn + at, sizeof warn - at, " %x", sim.warned[q]);
        char mv[12];
        for (int q = 0; q < 10; q++) mv[q] = (r.moves >> q) & 1 ? "shlSHLdaxr"[q] : '.';
        mv[10] = 0;
        printf("%-13s %-10s %4.0fms %5d %5.1f %4d %4d %4s %4s %-10s %4d %4d %4s %4s %4s %4d %9s %5s %4s%s\n", name, status[0] ? status : "-",
               r.build_ms, (int)r.nbones, (double)r.moved, (int)r.air_ticks, (int)r.statuses, r.jab ? "yes" : "no", r.smash ? "yes" : "no", mv,
               (int)r.hits_dealt, (int)r.hits_taken, r.grabbed ? "yes" : r.grab_tried ? "miss" : "no", r.thrown ? "yes" : "no",
               r.shielded ? (r.dodged ? "y+d" : "yes") : "no", (int)r.falls, stuck, r.resim_ok ? "ok" : "DIFF", r.finite ? "yes" : "NO",
               warn);
        fflush(stdout);
        if (!r.resim_ok || !r.finite) bad++;
        asset_cache_free(&cache);
    }
    printf("%d fighters, %d failed to load or diverged\n", n, bad);
    return bad != 0;
}

// --- stage smoke test ---------------------------------------------------------------------------------

static int stage_smoke(void)
{
    int bad = 0;
    s32 kc = kind_of("cloud"), kf = kind_of("fox");
    if (kc < 0 || kf < 0) {
        printf("FAIL: cloud/fox kinds missing\n");
        return 1;
    }
    printf("%-14s %6s %5s %5s %-9s %-9s %s\n", "stage", "build", "kos", "grnd", "p0 end", "p1 end", "result");
    for (s32 si = 0; si < MATCH_ULT_STAGES; si++) {
        MatchKey k;
        memset(&k, 0, sizeof k);
        k.stage_game = SM_GAME_ULTIMATE;
        k.stage = si;
        k.nchars = 2;
        k.games[0] = k.games[1] = SM_GAME_ULTIMATE;
        k.kinds[0] = kc, k.kinds[1] = kf;
        for (s32 q = 2; q < MATCH_KEY_CHARS; q++) k.kinds[q] = -1;
        AssetCache cache;
        asset_cache_init(&cache, true);
        AssetEntry *e = asset_cache_get(&cache, &k, true);
        const char *nm = match_ult_stage(si);
        if (!e) {
            printf("%-14s LOAD FAILED\n", nm);
            bad++;
            asset_cache_free(&cache);
            continue;
        }
        static Sim sim, tmp;
        sim_init(&sim, e->assets, 99, 4);
        sim_init(&tmp, e->assets, 99, 4);
        SimSlot slots[2] = { { (CharId)asset_char_for(e->assets, SM_GAME_ULTIMATE, kc), 0 },
                             { (CharId)asset_char_for(e->assets, SM_GAME_ULTIMATE, kf), 1 } };
        sim_start_match(&sim, slots, 2);
        sim_rules_enable(&sim, 2);
        sim_countdown_enable(&sim);   // as the session starts a match: the entrances and the countdown, input from GO on
        const Stage *st = world_stage(&sim.world);
        f32 low = 1e9F;
        for (s32 i = 0; st && i < st->nverts; i++) low = st->verts[i].pos.y < low ? st->verts[i].pos.y : low;
        size_t sz = sim_state_size(&sim);
        u8 *ring[K + 1];
        for (s32 q = 0; q <= K; q++) ring[q] = malloc(sz);
        SmPad pads[2];
        memset(pads, 0, sizeof pads);
        bool finite = true, resim = true, ground[2] = { false, false }, below = false, out = false;
        const s32 T = 900;
        s32 first_bad = -1;
        for (s32 u = 0; u < T; u++) {
            sim_save(&sim, ring[u % (K + 1)]);
            sim_step_pads(&sim, pads, 2);
            const World *w = &sim.world;
            if (getenv("SM_STAGES_TRACE") && !strcmp(getenv("SM_STAGES_TRACE"), nm) && u < 400 && (u % 4 == 0 || (u > 56 && u < 70)))
                printf("  t%-4d P0 %-14s f%-5.1f (%7.2f %7.2f) sit %d line %d | P1 %-14s (%7.2f %7.2f)\n", (int)u, st_name(ult_cext(&w->entities[0])->status),
                       (double)ult_cext(&w->entities[0])->frame, (double)w->entities[0].posture.pos.x, (double)w->entities[0].posture.pos.y,
                       (int)w->entities[0].situation, (int)w->entities[0].coll.floor_line, st_name(ult_cext(&w->entities[1])->status),
                       (double)w->entities[1].posture.pos.x, (double)w->entities[1].posture.pos.y);
            for (s32 q = 0; q < 2 && q < w->nentities; q++) {
                const Entity *en = &w->entities[q];
                if (!finite3(en->posture.pos)) finite = false;
                if (en->situation == SM_GROUND) ground[q] = true;
                if (en->posture.pos.y < low - 5.0F && st && !below) below = true, first_bad = first_bad < 0 ? u : first_bad;
                if (st && (en->posture.pos.x < st->blast.left || en->posture.pos.x > st->blast.right || en->posture.pos.y < st->blast.bottom) && !out)
                    out = true, first_bad = first_bad < 0 ? u : first_bad;
            }
            if (u >= K && u % 37 == 0) {
                sim_load(&tmp, ring[(u + 1 - K) % (K + 1)]);
                for (s32 v = u + 1 - K; v <= u; v++) sim_step_pads(&tmp, pads, 2);
                if (sim_checksum(&tmp) != sim_checksum(&sim)) resim = false;
            }
        }
        for (s32 q = 0; q <= K; q++) free(ring[q]);
        const World *w = &sim.world;
        s32 kos = w->rules.kos[0] + w->rules.kos[1];
        // moving collision (ult_stage_dyn.c): the objects that left their starting place must still be where the floor query finds them
        s32 moved = 0, lost = 0;
        Stage swv = world_stage_view(w);
        const Stage *sw = world_assets(w)->stage_game ? &swv : NULL;
        for (s32 o = 0; sw && o < w->stage.nobjects; o++) {
            const StageObject *so = &w->stage.obj[o], *s0 = &e->assets->stage.objects[o];
            if (so->offset.x == s0->offset.x && so->offset.y == s0->offset.y) continue;
            moved++;
            for (s32 l = 0; l < sw->nlines; l++) {
                if (sw->lines[l].object != o || sw->lines[l].kind != SM_LINE_FLOOR) continue;
                Vec2 a = stage_line_p0(sw, l), b = stage_line_p1(sw, l), m = { (a.x + b.x) * 0.5F, (a.y + b.y) * 0.5F + 2.0F };
                f32 d;
                s32 fl = env_floor_below(w, m, &d);
                if (fl != l || d > -1.0F || d < -3.0F) {   // (the distance is the floor's height minus the probe's)
                    lost++;
                    if (getenv("SM_STAGES_DEBUG"))
                        printf("  line %d obj %d: (%.2f,%.2f)-(%.2f,%.2f) probe (%.2f,%.2f) -> line %d dist %.2f\n", (int)l, (int)o, (double)a.x, (double)a.y,
                               (double)b.x, (double)b.y, (double)m.x, (double)m.y, (int)fl, (double)d);
                }
            }
        }
        // a fighter set down on the first moving floor stays on it for 120 ticks (the platform's carry: ult_stage_step writes the objects' vel)
        s32 rode = -1;
        for (s32 l = 0; sw && l < sw->nlines && rode < 0; l++) {
            const StageObject *so = &w->stage.obj[sw->lines[l].object], *s0 = &e->assets->stage.objects[sw->lines[l].object];
            if (sw->lines[l].kind != SM_LINE_FLOOR || (so->vel.x == 0.0F && so->vel.y == 0.0F) || (so->offset.x == s0->offset.x && so->offset.y == s0->offset.y)) continue;
            Vec2 a = stage_line_p0(sw, l), b = stage_line_p1(sw, l);
            if ((b.x > a.x ? b.x - a.x : a.x - b.x) < 5.0F) continue;   // (a platform's apex line, 0.15 wide: Peach's Castle's triangles, nothing to stand on)
            Entity *en = &sim.world.entities[0];
            en->posture.pos.x = (a.x + b.x) * 0.5F, en->posture.pos.y = a.y + 0.01F;
            en->coll.floor_line = l;
            en->coll.ignore_line = -1;
            for (s32 u = 0; u < 120; u++) sim_step_pads(&sim, pads, 2);
            rode = en->situation == SM_GROUND && en->coll.floor_line == l;
            if (!rode) printf("  ride on line %d failed: situation %d floor %d pos (%.1f, %.1f)\n", (int)l, (int)en->situation, (int)en->coll.floor_line, (double)en->posture.pos.x, (double)en->posture.pos.y);
        }
        bool ok = kos == 0 && ground[0] && ground[1] && !below && !out && finite && resim && sim.nwarned == 0 && !lost && rode != 0;
        printf("%-14s %4.0fms %5d %2d,%-2d (%6.1f,%5.1f) (%6.1f,%5.1f) %s%s%s%s%s%s%s%s moved %d\n", nm, cache.last_build_ms, (int)kos, ground[0], ground[1],
               (double)w->entities[0].posture.pos.x, (double)w->entities[0].posture.pos.y, (double)w->entities[1].posture.pos.x,
               (double)w->entities[1].posture.pos.y, ok ? "ok" : "FAIL", kos ? " ko" : "", below || out ? " fell" : "",
               resim ? "" : " resim-diff", lost ? " moving-floor-lost" : "", rode == 0 ? " ride-failed" : rode == 1 ? " rides" : "", sim.nwarned ? " warned" : "", finite ? "" : " nonfinite", (int)moved);
        if (first_bad >= 0) printf("  first fell tick %d\n", (int)first_bad);
        if (!ok) bad++;
        fflush(stdout);
        asset_cache_free(&cache);
    }
    printf("%d stages failed\n", bad);
    return bad != 0;
}

// --- the Brawl / Smash 4 stages' Ultimate versions (PB-U-STGBX, research/ultimate/stages.md) -----------------

// What each stage's lvd holds (ultimatetool stage <id>): own lines, ledge vertices, spawn and respawn points, objects, the blast zone
// (left, right, top, bottom). The ids are match_ult_stage's.
static const struct { const char *id; s32 lines, ledges, spawns, respawns, objects; f32 blast[4]; } kBxStages[] = {
    { "lylat", 21, 2, 8, 8, 4, { -230.0F, 230.0F, 180.0F, -125.0F } },
    { "yoshis_island", 24, 4, 8, 8, 4, { -220.0F, 220.0F, 180.0F, -125.0F } },
    { "warioware", 11, 2, 8, 8, 5, { -180.0F, 180.0F, 210.0F, -95.0F } },
    { "flatzonex", 16, 0, 8, 8, 14, { -150.0F, 150.0F, 140.0F, -110.0F } },
    { "boxing", 24, 0, 8, 8, 6, { -255.0F, 255.0F, 210.0F, -65.0F } },
};

static bool near_f(f32 a, f32 b) { return a - b < 0.01F && b - a < 0.01F; }

static int stage_bx(void)
{
    int bad = 0;
    s32 kc = kind_of("mario"), kf = kind_of("fox");
    if (kc < 0 || kf < 0) {
        printf("FAIL: mario/fox kinds missing\n");
        return 1;
    }
    for (u32 q = 0; q < SM_ARRAY_COUNT(kBxStages); q++) {
        s32 si = -1;
        for (s32 i = 0; i < MATCH_ULT_STAGES; i++)
            if (!strcmp(match_ult_stage(i), kBxStages[q].id)) si = i;
        MatchKey k;
        memset(&k, 0, sizeof k);
        k.stage_game = SM_GAME_ULTIMATE;
        k.stage = si;
        k.nchars = 2;
        k.games[0] = k.games[1] = SM_GAME_ULTIMATE;
        k.kinds[0] = kc, k.kinds[1] = kf;
        for (s32 i = 2; i < MATCH_KEY_CHARS; i++) k.kinds[i] = -1;
        AssetCache cache;
        asset_cache_init(&cache, true);
        AssetEntry *e = si >= 0 ? asset_cache_get(&cache, &k, true) : NULL;
        if (!e) {
            printf("%-14s LOAD FAILED\n", kBxStages[q].id);
            bad++;
            continue;
        }
        const Stage *st = &e->assets->stage;
        s32 nl = stage_nlines_own(st), ledges = 0, spawns = 0, respawns = 0;
        for (s32 i = 0; i < st->nverts; i++) ledges += (st->verts[i].flags & (SM_SURF_LEDGE_L | SM_SURF_LEDGE_R)) != 0;
        for (s32 i = 0; i < st->npoints; i++) {
            spawns += st->points[i].kind == SM_POINT_SPAWN;
            respawns += st->points[i].kind == SM_POINT_RESPAWN;
        }
        bool ok = nl == kBxStages[q].lines && ledges == kBxStages[q].ledges && spawns == kBxStages[q].spawns && respawns == kBxStages[q].respawns &&
                  st->nobjects == kBxStages[q].objects && near_f(st->blast.left, kBxStages[q].blast[0]) && near_f(st->blast.right, kBxStages[q].blast[1]) &&
                  near_f(st->blast.top, kBxStages[q].blast[2]) && near_f(st->blast.bottom, kBxStages[q].blast[3]);
        // the parts the recordings placed (ult_stage_dyn.c kGimmickOff / kFixedAt, claims ult.stage.gimmick-parts-off, ult.stage.dyn-static-offset,
        // ult.stage.boxing-light): Yoshi's Island's high platform raised 25.07 and its lifts off, Flat Zone X's steps off, Boxing Ring's light at 108.22
        bool parts = true;
        if (!strcmp(kBxStages[q].id, "yoshis_island"))
            parts = near_f(st->objects[1].offset.y, 25.0664F) && (st->objects[2].flags & SM_OBJ_OFF) && (st->objects[3].flags & SM_OBJ_OFF);
        if (!strcmp(kBxStages[q].id, "flatzonex"))
            for (s32 o = 0; o < 9; o++) parts = parts && (st->objects[o].flags & SM_OBJ_OFF);
        if (!strcmp(kBxStages[q].id, "boxing")) parts = near_f(st->objects[5].offset.y, 108.224F);
        // each of the four first spawns stands on or just above a floor of the stage (the lvd's own places): a floor under it within 3 units
        s32 floorless = 0;
        for (s32 i = 0; i < st->npoints; i++) {
            if (st->points[i].kind != SM_POINT_SPAWN || st->points[i].index > 3) continue;
            bool under = false;
            for (s32 l = 0; l < nl && !under; l++) {
                if (st->lines[l].kind != SM_LINE_FLOOR) continue;
                for (s32 v = st->lines[l].v0; v + 1 < st->lines[l].v0 + st->lines[l].nverts && !under; v++) {
                    Vec2 a = stage_obj_point(&st->objects[st->lines[l].object], st->verts[v].pos), b = stage_obj_point(&st->objects[st->lines[l].object], st->verts[v + 1].pos);
                    f32 x0 = a.x < b.x ? a.x : b.x, x1 = a.x < b.x ? b.x : a.x;
                    if (st->points[i].pos.x < x0 - 0.01F || st->points[i].pos.x > x1 + 0.01F || x1 - x0 < 0.001F) continue;
                    f32 y = a.y + (b.y - a.y) * (st->points[i].pos.x - a.x) / (b.x - a.x);
                    under = st->points[i].pos.y - y > -0.05F && st->points[i].pos.y - y < 3.0F;
                }
            }
            floorless += !under;
        }
        // a match of 1200 ticks: saved and replayed every 37 ticks must reach the same state (the tilt and every moving part are
        // functions of the tick and the seed), nobody KO'd on the stage's own, and Lylat's roll stays level for its first ticks and within +-8.5 degrees
        static Sim sim, tmp;
        sim_init(&sim, e->assets, 77, 4);
        sim_init(&tmp, e->assets, 77, 4);
        SimSlot slots[2] = { { (CharId)asset_char_for(e->assets, SM_GAME_ULTIMATE, kc), 0 }, { (CharId)asset_char_for(e->assets, SM_GAME_ULTIMATE, kf), 1 } };
        sim_start_match(&sim, slots, 2);
        sim_rules_enable(&sim, 2);
        sim_countdown_enable(&sim);
        size_t sz = sim_state_size(&sim);
        u8 *ring[K + 1];
        for (s32 i = 0; i <= K; i++) ring[i] = malloc(sz);
        SmPad pads[2];
        memset(pads, 0, sizeof pads);
        bool resim = true, level0 = true, range = true, moved_ok = true;
        f32 tmax = 0.0F;
        s32 rot_ticks = 0;
        for (s32 u = 0; u < 1200; u++) {
            sim_save(&sim, ring[u % (K + 1)]);
            sim_step_pads(&sim, pads, 2);
            const World *w = &sim.world;
            if (!strcmp(kBxStages[q].id, "lylat")) {
                f32 deg = ult_stage_tilt_deg(w, (u32)w->tick), s = w->stage.obj[3].lin[2], c = w->stage.obj[3].lin[0] + 1.0F;
                f32 a = deg < 0.0F ? -deg : deg;
                tmax = a > tmax ? a : tmax;
                if (a > 8.6F) range = false;
                if (w->tick < 100 && (s != 0.0F || c != 1.0F)) level0 = false;
                if (s != 0.0F) rot_ticks++;
                // the object's turn is the angle's sine (the small angle's radian to within 1e-3 of it)
                // (the stage's step ran on this tick or the one before: either tick's angle)
                f32 r0 = deg * 0.017453292F, r1 = ult_stage_tilt_deg(w, (u32)w->tick - 1u) * 0.017453292F;
                f32 d0 = s - r0, d1 = s - r1;
                if ((d0 > 1e-3F || d0 < -1e-3F) && (d1 > 1e-3F || d1 < -1e-3F)) moved_ok = false;
            }
            if (u >= K && u % 37 == 0) {
                sim_load(&tmp, ring[(u + 1 - K) % (K + 1)]);
                for (s32 v = u + 1 - K; v <= u; v++) sim_step_pads(&tmp, pads, 2);
                if (sim_checksum(&tmp) != sim_checksum(&sim)) resim = false;
            }
        }
        for (s32 i = 0; i <= K; i++) free(ring[i]);
        s32 kos = sim.world.rules.kos[0] + sim.world.rules.kos[1];
        bool is_ly = !strcmp(kBxStages[q].id, "lylat");
        bool good = ok && parts && !floorless && resim && !kos && (!is_ly || (level0 && range && moved_ok && rot_ticks > 200));
        printf("%-14s lines %2d ledge verts %d spawns %d respawns %d objects %2d blast %s (%.4f %.4f %.4f %.4f) spawns-on-floor %s resim %s%s tilt max %.2f (%d ticks%s%s%s) %s\n", kBxStages[q].id, (int)nl,
               (int)ledges, (int)spawns, (int)respawns, (int)st->nobjects, ok ? "ok" : "WRONG", (double)st->blast.left, (double)st->blast.right, (double)st->blast.top, (double)st->blast.bottom, floorless ? "NO" : "yes", resim ? "ok" : "DIFF", kos ? " KO" : "",
               (double)tmax, (int)rot_ticks, is_ly && !level0 ? ", not level at the start" : "", is_ly && !range ? ", out of range" : "",
               is_ly && !moved_ok ? ", object turn off" : "", good ? "ok" : "FAIL");
        if (!good) bad++;
        fflush(stdout);
        asset_cache_free(&cache);
    }
    printf("%d stages failed\n", bad);
    return bad != 0;
}

// --- the stages' collision against their models (STAGE-ULT 2026-12-23) -------------------------------------------------------------------------
// --stagemesh [ID]: for every normal-form stage the app offers (or one), the collision the sim stands on against the model sets the app draws, at
// match ticks 0, 150, .. 1200 (the sim's object states after each step; the sets at the renderer's frame for that tick, the moving collision's sets on
// its clock: ult_stage_dyn_sets). Three faults (the 2026-12-23 playtest's): a floor where nothing is drawn (Kalos's other rooms' collisions in the
// hall; a moving platform's collision away from its model: Smashville's 67 frames ahead), and a spawn with no floor under it (Fountain of Dreams'
// main body read as ceilings). A floor is sampled every 1.5 units (0.5 in from its ends); a sample is drawn when a triangle of a near set (its z
// range within +-STAGEMESH_Z of the play plane; the far sets are the backdrop) lies within STAGEMESH_D of it in x, y. An object fails when under
// half its samples are drawn at any tick checked; a stage fails when any object or spawn does. Heuristic: geometry drawn but not solid (a
// backdrop's floor in front of the play plane) is not flagged, and a cut-out card counts as drawn.
#define STAGEMESH_Z 30.0F
#define STAGEMESH_D 2.0F
typedef struct MeshTri { f32 x[3], y[3]; } MeshTri;

static f32 seg_dist2(f32 px, f32 py, f32 ax, f32 ay, f32 bx, f32 by)
{
    f32 dx = bx - ax, dy = by - ay, l = dx * dx + dy * dy, t = l > 0.0F ? ((px - ax) * dx + (py - ay) * dy) / l : 0.0F;
    t = t < 0.0F ? 0.0F : t > 1.0F ? 1.0F : t;
    f32 ex = ax + t * dx - px, ey = ay + t * dy - py;
    return ex * ex + ey * ey;
}

static bool tri_near(const MeshTri *t, f32 x, f32 y, f32 d)
{
    f32 c0 = (t->x[1] - t->x[0]) * (y - t->y[0]) - (t->y[1] - t->y[0]) * (x - t->x[0]);
    f32 c1 = (t->x[2] - t->x[1]) * (y - t->y[1]) - (t->y[2] - t->y[1]) * (x - t->x[1]);
    f32 c2 = (t->x[0] - t->x[2]) * (y - t->y[2]) - (t->y[0] - t->y[2]) * (x - t->x[2]);
    if ((c0 >= 0.0F && c1 >= 0.0F && c2 >= 0.0F) || (c0 <= 0.0F && c1 <= 0.0F && c2 <= 0.0F)) return true;
    f32 d2 = d * d;
    return seg_dist2(x, y, t->x[0], t->y[0], t->x[1], t->y[1]) <= d2 || seg_dist2(x, y, t->x[1], t->y[1], t->x[2], t->y[2]) <= d2 ||
           seg_dist2(x, y, t->x[2], t->y[2], t->x[0], t->y[0]) <= d2;
}

// The near sets' triangles at match tick `tick` (projected on x, y), as the renderer poses them (models.c ult_stage_draw).
static u32 stage_tris(const UltStageModel *sm, Mat43 *const *rest, u32 tick, const StageObject *roll, MeshTri **out, u32 *cap)
{
    u32 n = 0;
    const UltStageAnim *sa = &sm->anim;
    for (u32 k = 0; k < sm->nsets; k++) {
        if (sm->far[k] & 1) continue;   // (the backdrop drawn first without depth; bit 1 alone is a near set drawn early)
        const UltModel *um = &sm->set[k];
        const Mat43 *pal = rest[k];
        if (sa->pal[k] && sa->pframes[k]) {
            u32 fr = tick % sa->pframes[k];
            if (sa->held[k]) fr = (u32)sa->hold[k] < sa->pframes[k] ? (u32)sa->hold[k] : sa->pframes[k] - 1;
            if (sa->dyn[k] && sa->pframes[k] > 1 && !getenv("SM_STAGEMESH_NOCLOCK")) fr =   // ($SM_STAGEMESH_NOCLOCK: the renderer before 2026-12-23, the negative control)
                (u32)(((u64)tick + (u64)(u32)sa->dyn_phase) % (u64)(sa->pframes[k] - 1));
            pal = sa->pal[k] + (size_t)fr * sa->pslots[k];
        }
        if (sa->mirror[k]) continue;   // (a reflection under a water plane)
        const f32 sx = sa->shift_set[k] ? sa->shift[k][0] : 0.0F, sy = sa->shift_set[k] ? sa->shift[k][1] : 0.0F;   // (models.c ult_tilt_pal)
        const f32 rs = sa->tilt[k] && roll ? roll->lin[2] : 0.0F, rc = sa->tilt[k] && roll ? roll->lin[0] + 1.0F : 1.0F;
        for (u32 d = 0; d < um->rm.nd; d++) {
            const RmDraw *dr = &um->rm.d[d];
            for (u32 i = dr->first; i + 2 < dr->first + dr->count; i += 3) {
                Vec3 w[3];
                f32 zlo = 1e30F, zhi = -1e30F;
                for (int j = 0; j < 3; j++) {
                    const RmVertex *v = &um->rm.v[i + (u32)j];
                    w[j] = mat43_apply(&pal[v->bone], v3(v->pos[0], v->pos[1], v->pos[2]));
                    zlo = w[j].z < zlo ? w[j].z : zlo, zhi = w[j].z > zhi ? w[j].z : zhi;
                }
                if (getenv("SM_STAGEMESH_TRIS")) {   // research: the triangles over x = $SM_STAGEMESH_TRIS
                    const f32 qx = (f32)atof(getenv("SM_STAGEMESH_TRIS"));
                    f32 xl = w[0].x < w[1].x ? w[0].x : w[1].x, xh = w[0].x > w[1].x ? w[0].x : w[1].x;
                    xl = w[2].x < xl ? w[2].x : xl, xh = w[2].x > xh ? w[2].x : xh;
                    if (tick == 0 && xl <= qx && xh >= qx)
                        printf("  TRI set %u y %.1f %.1f %.1f z %.1f .. %.1f\n", k, (double)w[0].y, (double)w[1].y, (double)w[2].y, (double)zlo, (double)zhi);
                }
                if (zlo > STAGEMESH_Z || zhi < -STAGEMESH_Z) continue;
                if (n == *cap) *out = realloc(*out, sizeof **out * (*cap = *cap ? *cap * 2 : 4096));
                for (int j = 0; j < 3; j++) (*out)[n].x[j] = rc * w[j].x - rs * w[j].y + sx, (*out)[n].y[j] = rs * w[j].x + rc * w[j].y + sy;
                n++;
            }
        }
    }
    return n;
}

static int stage_mesh(const char *only)
{
    int bad = 0, ran = 0;
    s32 kc = kind_of("mario"), kf = kind_of("fox");
    MeshTri *tris = NULL;
    u32 tcap = 0;
    for (s32 si = 0; si < MATCH_ULT_STAGES; si++) {
        const char *id = match_ult_stage(si);
        if (strchr(id, ':') || (only && strcmp(only, id))) continue;
        MatchKey k;
        memset(&k, 0, sizeof k);
        k.stage_game = SM_GAME_ULTIMATE;
        k.stage = si;
        k.nchars = 2;
        k.games[0] = k.games[1] = SM_GAME_ULTIMATE;
        k.kinds[0] = kc, k.kinds[1] = kf;
        for (s32 i = 2; i < MATCH_KEY_CHARS; i++) k.kinds[i] = -1;
        AssetCache cache;
        asset_cache_init(&cache, true);
        AssetEntry *e = asset_cache_get(&cache, &k, true);
        UltStageModel *sm = calloc(1, sizeof *sm);
        char err[256];
        if (!e || !ult_stage_model_load(sm, id, err, sizeof err)) {
            printf("%-14s SKIP (%s)\n", id, e ? err : "no assets");
            free(sm);
            asset_cache_free(&cache);
            continue;
        }
        ran++;
        if (getenv("SM_STAGEMESH_LOG"))
            for (u32 q = 0; q < sm->nsets; q++) {
                const UltModel *um = &sm->set[q];
                printf("  set %u %s far %u bounds (%.0f %.0f %.0f) .. (%.0f %.0f %.0f) anim %u dyn %u\n", q, um->dir, sm->far[q], (double)um->bmin.x, (double)um->bmin.y, (double)um->bmin.z,
                       (double)um->bmax.x, (double)um->bmax.y, (double)um->bmax.z, sm->anim.pframes[q], sm->anim.dyn[q]);
            }
        Mat43 *rest[16] = { 0 };
        for (u32 q = 0; q < sm->nsets; q++) {
            const UltModel *um = &sm->set[q];
            RmMtx34 *rw = malloc(sizeof *rw * (um->nbones ? um->nbones : 1));
            ult_model_rest_world(um, rw);
            rest[q] = malloc(sizeof *rest[q] * (um->skin.nslots ? um->skin.nslots : 1));
            ult_model_palette(um, rw, rest[q]);
            free(rw);
        }
        const Stage *st = &e->assets->stage;
        const s32 nl = stage_nlines_own(st);
        static Sim sim;
        sim_init(&sim, e->assets, 77, 4);
        SimSlot slots[2] = { { (CharId)asset_char_for(e->assets, SM_GAME_ULTIMATE, kc), 0 }, { (CharId)asset_char_for(e->assets, SM_GAME_ULTIMATE, kf), 1 } };
        sim_start_match(&sim, slots, 2);
        SmPad pads[2];
        memset(pads, 0, sizeof pads);
        f32 worst[SM_MAX_STAGE_OBJECTS];
        s32 worst_tick[SM_MAX_STAGE_OBJECTS];
        for (s32 o = 0; o < SM_MAX_STAGE_OBJECTS; o++) worst[o] = 2.0F, worst_tick[o] = -1;
        s32 floorless = 0, nspawn = 0;
        char spawn_note[160] = "";
        for (s32 u = 0; u <= 1200; u++) {
            sim_step_pads(&sim, pads, 2);
            if (u % 150) continue;
            const World *w = &sim.world;
            const u32 mt = w->tick ? (u32)w->tick - 1u : 0u;   // (the renderer's tick for the state after this step)
            if (getenv("SM_STAGEMESH_LOG"))
                for (s32 o = 0; o < st->nobjects; o++)
                    if (st->objects[o].binding >= 0) printf("  tick %u obj %d offset (%.2f, %.2f)\n", mt, (int)o, (double)w->stage.obj[o].offset.x, (double)w->stage.obj[o].offset.y);
            u32 nt = stage_tris(sm, rest, mt, w->stage.nobjects > 3 ? &w->stage.obj[3] : NULL, &tris, &tcap);
            f32 cov[SM_MAX_STAGE_OBJECTS], tot[SM_MAX_STAGE_OBJECTS];
            memset(cov, 0, sizeof cov), memset(tot, 0, sizeof tot);
            for (s32 l = 0; l < nl; l++) {
                const s32 ob = st->lines[l].object;
                if (st->lines[l].kind != SM_LINE_FLOOR || ob < 0 || ob >= SM_MAX_STAGE_OBJECTS || (w->stage.obj[ob].flags & SM_OBJ_OFF)) continue;
                for (s32 v = st->lines[l].v0; v + 1 < st->lines[l].v0 + st->lines[l].nverts; v++) {
                    Vec2 a = stage_obj_point(&w->stage.obj[ob], st->verts[v].pos), b = stage_obj_point(&w->stage.obj[ob], st->verts[v + 1].pos);
                    f32 dx = b.x - a.x, dy = b.y - a.y, len = dx * dx + dy * dy;
                    len = len > 0.0F ? sm_sqrtf(len) : 0.0F;
                    if (len < 1.0F) continue;
                    for (f32 t = 0.5F; t <= len - 0.5F; t += 1.5F) {
                        f32 x = a.x + dx * t / len, y = a.y + dy * t / len;
                        if (x < st->camera.left || x > st->camera.right || y > st->camera.top || y < st->camera.bottom) continue;   // (outside the camera region: where the fighters play)
                        bool hit = false;
                        for (u32 i = 0; i < nt && !hit; i++) hit = tri_near(&tris[i], x, y, STAGEMESH_D);
                        tot[ob] += 1.0F, cov[ob] += hit ? 1.0F : 0.0F;
                        if (!hit && getenv("SM_STAGEMESH_LOG")) printf("  tick %u obj %d line %d: (%.1f, %.1f) not drawn\n", mt, (int)ob, (int)l, (double)x, (double)y);
                    }
                }
            }
            for (s32 o = 0; o < st->nobjects && o < SM_MAX_STAGE_OBJECTS; o++)
                if (tot[o] > 0.0F && cov[o] / tot[o] < worst[o]) worst[o] = cov[o] / tot[o], worst_tick[o] = (s32)mt;
            if (u == 0) {   // the four first spawns: a floor that is on, under each within 3 units
                for (s32 i = 0; i < st->npoints; i++) {
                    if (st->points[i].kind != SM_POINT_SPAWN || st->points[i].index > 3) continue;
                    nspawn++;
                    bool under = false;
                    for (s32 l = 0; l < nl && !under; l++) {
                        const s32 ob = st->lines[l].object;
                        if (st->lines[l].kind != SM_LINE_FLOOR || (w->stage.obj[ob].flags & SM_OBJ_OFF)) continue;
                        for (s32 v = st->lines[l].v0; v + 1 < st->lines[l].v0 + st->lines[l].nverts && !under; v++) {
                            Vec2 a = stage_obj_point(&w->stage.obj[ob], st->verts[v].pos), b = stage_obj_point(&w->stage.obj[ob], st->verts[v + 1].pos);
                            f32 x0 = a.x < b.x ? a.x : b.x, x1 = a.x < b.x ? b.x : a.x;
                            if (st->points[i].pos.x < x0 - 0.01F || st->points[i].pos.x > x1 + 0.01F || x1 - x0 < 0.001F) continue;
                            f32 y = a.y + (b.y - a.y) * (st->points[i].pos.x - a.x) / (b.x - a.x);
                            under = st->points[i].pos.y - y > -1.0F && st->points[i].pos.y - y < 10.0F;   // (Fountain of Dreams' spawn 2 is 0.57 under its floor, Peach's Castle's 6.5 over theirs: the fighters drop at the entry)
                        }
                    }
                    if (!under) {
                        floorless++;
                        size_t L = strlen(spawn_note);
                        snprintf(spawn_note + L, sizeof spawn_note - L, " %d(%.1f,%.1f)", (int)st->points[i].index, (double)st->points[i].pos.x, (double)st->points[i].pos.y);
                    }
                }
            }
        }
        char objs[512] = "";
        s32 nbad = 0;
        for (s32 o = 0; o < st->nobjects && o < SM_MAX_STAGE_OBJECTS; o++) {
            if (worst_tick[o] < 0) continue;
            size_t L = strlen(objs);
            const bool fail = worst[o] < 0.5F;
            nbad += fail;
            snprintf(objs + L, sizeof objs - L, " %d:%.0f%%%s", (int)o, (double)(worst[o] * 100.0F), fail ? "!" : "");
            if (fail) {
                L = strlen(objs);
                snprintf(objs + L, sizeof objs - L, "@%d", (int)worst_tick[o]);
            }
        }
        // Known faults, recorded (research/ultimate/stages.md "STAGE-ULT (2026-12-23)"): Boxing Ring (out of the stage select's rotation) draws no ring canvas
        // and no hanging light where its floors are
        const bool known = !strcmp(id, "boxing");
        const bool good = !nbad && !floorless;
        printf("%-14s floors drawn (worst over ticks 0..1200, per object):%s; spawns on a floor %d/%d%s%s %s\n", id, objs, (int)(nspawn - floorless), (int)nspawn,
               floorless ? ", none under:" : "", spawn_note, good ? "ok" : known ? "KNOWN" : "FAIL");
        fflush(stdout);
        bad += !good && !known;
        for (u32 q = 0; q < sm->nsets; q++) free(rest[q]);
        ult_stage_model_free(sm);
        free(sm);
        asset_cache_free(&cache);
    }
    free(tris);
    printf("%d of %d stages failed\n", bad, ran);
    return bad != 0;
}

// --- bench ----------------------------------------------------------------------------------------------

static int bench(void)
{
    MatchKey k;
    memset(&k, 0, sizeof k);
    k.stage_game = SM_GAME_ULTIMATE;
    k.nchars = 2;
    k.games[0] = k.games[1] = SM_GAME_ULTIMATE;
    k.kinds[0] = kind_of("fox");
    k.kinds[1] = kind_of("mario");
    k.kinds[2] = k.kinds[3] = -1;
    AssetCache cache;
    asset_cache_init(&cache, true);
    double t0 = now_ms();
    AssetEntry *e = asset_cache_get(&cache, &k, true);
    double build = now_ms() - t0;
    if (!e) {
        printf("FAIL: no assets\n");
        return 1;
    }
    static Sim sim;
    sim_init(&sim, e->assets, 7, FSESSION_ENTITY_CAP);
    SimSlot slots[2] = { { (CharId)asset_char_for(e->assets, SM_GAME_ULTIMATE, k.kinds[0]), 0 },
                         { (CharId)asset_char_for(e->assets, SM_GAME_ULTIMATE, k.kinds[1]), 1 } };
    sim_start_match(&sim, slots, 2);
    sim_rules_enable(&sim, 4);
    size_t sz = sim_state_size(&sim);
    u8 *ring[10];
    for (int i = 0; i < 10; i++) ring[i] = malloc(sz);
    static SmPad pads[3000][2];
    const s32 T = 3000;
    double worst = 0.0, total = 0.0;
    for (s32 u = 0; u < T; u++) {
        sweep_pads(&sim.world, 150 + u % 1000, pads[u]);
        double a = now_ms();
        sim_step_pads(&sim, pads[u], 2);
        double d = now_ms() - a;
        total += d;
        if (d > worst) worst = d;
        sim_save(&sim, ring[u % 10]);
    }
    // A rollback frame at the prediction cap: restore, then 9 steps each followed by a save.
    double rb_worst = 0.0, rb_total = 0.0;
    s32 nrb = 0;
    for (s32 u = 20; u < T; u += 37) {
        double a = now_ms();
        sim_load(&sim, ring[(u - 9) % 10]);
        for (s32 v = u - 8; v <= u; v++) {
            sim_step_pads(&sim, pads[v], 2);
            sim_save(&sim, ring[v % 10]);
        }
        double d = now_ms() - a;
        rb_total += d;
        nrb++;
        if (d > rb_worst) rb_worst = d;
    }
    printf("bench: assets %.0f ms; world_step %.3f ms mean, %.3f ms worst over %d ticks; "
           "rollback frame (restore + 9 steps + 9 saves) %.2f ms mean, %.2f ms worst; sim snapshot %zu B, session snapshot %zu B\n",
           build, total / T, worst, (int)T, rb_total / nrb, rb_worst, sz, fsession_state_size());
    for (int i = 0; i < 10; i++) free(ring[i]);
    asset_cache_free(&cache);
    return 0;
}

int main(int argc, char **argv)
{
    GameDataPaths paths = { { 0 } };
    bool roster = false, do_bench = false, do_stages = false, do_stagebx = false, do_stagemesh = false;
    const char *mesh_only = NULL;
    for (int i = 1; i < argc; i++) {
        if (gamedata_arg(&paths, argc, argv, &i)) continue;
        if (!strcmp(argv[i], "--roster")) roster = true;
        if (!strcmp(argv[i], "--bench")) do_bench = true;
        if (!strcmp(argv[i], "--stages")) do_stages = true;
        if (!strcmp(argv[i], "--stagebx")) do_stagebx = true;
        if (!strcmp(argv[i], "--stagemesh")) {
            do_stagemesh = true;
            if (i + 1 < argc && argv[i + 1][0] != '-') mesh_only = argv[++i];
        }
        if (!strcmp(argv[i], "--trace") && i + 1 < argc) roster = true, s_trace_name = argv[++i];
    }
    u32 games = gamedata_open(&paths, roster || do_bench || do_stages || do_stagebx || do_stagemesh ? 1u << MGAME_ULTIMATE : GAMEDATA_ALL_GAMES);
    if (!(games & (1u << MGAME_ULTIMATE))) {
        printf("SKIP: no Ultimate data.arc\n");
        return 0;
    }
    char err[256];
    if (manifest_load(&s_manifest, SM_SOURCE_DIR "/data/fighters.toml", err, sizeof err)) {
        printf("FAIL: manifest: %s\n", err);
        return 1;
    }
    if (roster) return roster_sweep();
    if (do_bench) return bench();
    if (do_stages) return stage_smoke();
    if (do_stagebx) return stage_bx();
    if (do_stagemesh) return stage_mesh(mesh_only);
    if (session_content_load(&s_content, &s_manifest, games, err, sizeof err) || !(s_content.games & (1u << MGAME_ULTIMATE))) {
        printf("FAIL: content: %s\n", err);
        return 1;
    }
    bool other_game = false;   // (mixed picks run since M7b: frontend_xgame checks the mix rules)
    s_content.flags |= SESSION_CONTENT_NO_COUNTDOWN;   // (scripted tick by tick from the match's first)
    asset_cache_init(&s_cache, true);
    FSessionAssets fa = { get_assets, &s_cache };
    size_t n = fsession_state_size();
    for (s32 i = 0; i <= K; i++) s_ring[i] = malloc(n);
    s_a = malloc(n);
    s_b = malloc(n);
    kf_watch_init(&s_kf);
    fsession_init(&s_run, &s_content, fa, 4242);
    fsession_init(&s_tmp, &s_content, fa, 4242);

    int fails = 0, resim_bad = 0, compared_sim = 0, hits = 0, models_seen = 0, mixed_ticks = 0, mixed_ready = 0;
    f32 one_on_one = -1.0F;
    s32 n_game = 0, kinds[2] = { -1, -1 };
    bool back_to_css = false, flipped_checked = false, fd = false, smashed = false, grabbed = false, shielded = false;
    s32 early_start = -1, back_t = -1;
    s32 t = 0;
    for (; t < MAX_TICKS && !back_to_css; t++) {
        fsession_save(&s_run, s_ring[t % (K + 1)]);
        script(&s_run, t, s_in[t]);
        step(&s_run, t, -1);
        lap_watch(&s_lap, &s_run);
        s_dl = s_run.dl;
        const FsState *st = &s_run.st;
        if (s_mixed_refused && st->phase == SESSION_CSS && st->menus.game[1] != MGAME_ULTIMATE && st->menus.ready[1]) {
            mixed_ticks++;
            mixed_ready += st->menus.css_phase != CSS_SELECT || !css_mixed(&st->menus, &s_content);
        }
        if (s_match_t < 0 && st->phase == SESSION_MATCH) {
            s_match_t = t;
            const World *w = &s_run.sim.world;
            for (s32 i = 0; i < w->nentities && i < 2; i++) {
                n_game += w->entities[i].game == SM_GAME_ULTIMATE;
                if (i == 0) one_on_one = 0.0F;
                kinds[i] = entity_char(w, &w->entities[i])->kind;
            }
            fd = s_bf_seen && s_content.stages[st->desc.stage].game == MGAME_ULTIMATE &&
                 !strcmp(match_ult_stage(s_content.stages[st->desc.stage].gkind), "fd");
        }
        if (st->phase == SESSION_MATCH) {
            const World *w = &s_run.sim.world;
            if (one_on_one == 0.0F && t > s_match_t) one_on_one = ult_damage_taken_mul(w);   // decided on the first step
            for (u32 i = 0; i < w->hitlog.n; i++) hits += w->hitlog.ev[i].kind == SM_HEV_DAMAGE;
            if (w->nentities >= 2 && w->entities[0].kind == SM_KIND_FIGHTER) {
                s32 s0 = ult_cext(&w->entities[0])->status, s1 = ult_cext(&w->entities[1])->status;
                if (getenv("ULT_TEST_VERBOSE"))
                    printf("  %d: in %d %d %d %04x | %s (%.1f) | %s (%.1f)\n", (int)t, s_in[t][0].sx, s_in[t][0].cx, s_in[t][0].cy,
                           s_in[t][0].buttons, st_name(s0), (double)w->entities[0].posture.pos.x,
                           st_name(s1), (double)w->entities[1].posture.pos.x);
                smashed |= s0 == UST_ATTACK_S4_START || s0 == UST_ATTACK_S4;
                grabbed |= s0 == UST_CATCH_WAIT || s0 == UST_THROW;
                shielded |= s1 == UST_GUARD || s1 == UST_GUARD_ON;
            }
        }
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
    printf("content: games %x, %d cells (%d columns), %d roster entries, %d stages\n", s_content.games, (int)s_content.ncells,
           (int)s_content.css_cols, (int)s_content.nroster, (int)s_content.nstages);
    printf("css: mixed refused for %d ticks (%d armed), both Ultimate at %d, start at %d; match at %d: %d Ultimate fighters (kinds %d, %d)%s, "
           "%d hits, smash %d, grab %d, shield %d\n",
           mixed_ticks, mixed_ready, (int)s_game_t, (int)s_start_t, (int)s_match_t, (int)n_game, (int)kinds[0], (int)kinds[1],
           fd ? " on Final Destination " : "", hits, smashed, grabbed, shielded);
    printf("results at %d: places %u/%u, falls %u/%u, sds %u/%u, kos %u/%u, winner P%u; %d ticks with the kill-frame scene; back at %d\n",
           (int)s_results_t, ms->place[0], ms->place[1], ms->falls[0], ms->falls[1], ms->sds[0], ms->sds[1], ms->kos[0], ms->kos[1],
           (unsigned)ms->winner + 1, models_seen, (int)back_t);
    if (other_game && (mixed_ticks < 10 || mixed_ready)) {
        printf("FAIL: the mixed-game pick was not refused\n");
        fails++;
    }
    if (s_match_t < 0 || n_game != 2 || kinds[0] != kind_of("fox") || kinds[1] != kind_of("mario") || !fd) {
        printf("FAIL: the match is not Fox vs Mario on Final Destination\n");
        fails++;
    }
    printf("1v1 damage multiplier: %.2f\n", (double)one_on_one);
    if (one_on_one != 1.2F) {
        printf("FAIL: the 1v1 multiplier isn't 1.2 in a two-player, items-off match\n");
        fails++;
    }
    if (!hits || !smashed || !grabbed || !shielded) {
        printf("FAIL: the fight lacks hits, a forward smash, a grab or a shield\n");
        fails++;
    }
    if (s_results_t < 0 || ms->place[0] != 1 || ms->place[1] != 0 || ms->winner != 1 || ms->falls[0] != FSESSION_STOCKS ||
        ms->falls[1] >= FSESSION_STOCKS || ms->kos[1] + ms->sds[0] != ms->falls[0] || ms->kos[0] + ms->sds[1] != ms->falls[1]) {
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
