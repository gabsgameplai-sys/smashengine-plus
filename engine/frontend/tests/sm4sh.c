// frontend_sm4sh — Smash 4 through the frontend session (FRONTEND §3.8 M6e): the game picker, a Smash 4
// match through the Sim API and its MatchAssets, the results screen, all rolling back.
//
//   frontend_sm4sh [--rom ROM] [--iso MELEE_ISO] [--brawl-iso BRAWL_ISO] [--sm4sh-wua WUA] [--roster]
//                  [--trace NAME] [--bench]
//
// Content: every game whose data opens (SKIP without the Smash 4 archive). Script:
//   character select: P1 and P2 join; P1 picks Smash 4 on its game picker (a tab click), P2 stays on
//   the content's first game and both lock Fox: with another game present the screen must refuse to
//   start a mixed-game match; P2 takes Smash 4 too (a tab click), P1 locks Fox, P2 Mario, P1 picks
//   Battlefield, then Final Destination, and starts.
//   match: Fox dashes at Mario and attacks (jabs, a forward smash on the C-stick, a grab and a back
//   throw), Mario shields (the analog trigger) and attacks back; then Fox runs off the stage every
//   stock (Smash 4's own KO check puts him in Dead, then the stock rules count the stock and respawn
//   him) while Mario waits; the game ends and the results screen opens.
// Checks:
//   1. the mixed-game refusal (off since M7b, where mixes run: frontend_xgame; css_phase never READY, the banner) and its end once both pick Smash 4;
//   2. the match binds two Smash 4 fighters (Entity.game, their kinds) on Final Destination; hits land;
//   3. results: Mario 1st, Fox 2nd with four falls, every fall a KO credited to the other port or a
//      self-destruct, the kill-frame scene (kf_check.h), START accepted from
//      RESULTS_GENERIC_START_TICK on;
//   4. a restore of tick t-K and a resim gives identical session bytes, sim checksums and draw lists
//      at every tick; negative control: a flipped input bit diverges;
//
// --roster instead runs every playable Smash 4 fighter of the manifest (whatever its status) through
// a scripted mirror match on Final Destination through the Sim API: movement, jumps, the attacks the
// module simulates (sm4sh_attack.c), a grab and throw, shield, a spot dodge, getting hit, a KO and
// respawn, with a restore and resim every 23 ticks; it prints one line per fighter for
// data/fighters.toml's `status`. Exit 0 unless a fighter fails to load or diverges on resim.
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
#include "sm4sh_fighters.h"
#include "sm4sh_game.h"
#include "sm4sh_hit.h"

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
#define WALKING(a) (sm4sh_cext(a)->status == S4ST_WALK)

static s32 kind_of(const char *name) { return sm4sh_kind_by_name(sm4sh_kinds_for(SM4SH_NKINDS_V117), name); }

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
        if (m->game[0] != MGAME_SM4SH && !session_css_slices(c)) { click(s, 0, css_game_tab_rect(m, c, 0, MGAME_SM4SH), edge, in); return; }
        s32 fox = session_cell_find_in(c, "fox", MGAME_SM4SH), mario = session_cell_find_in(c, "mario", MGAME_SM4SH);
        if (!m->ready[0]) click(s, 0, css_cell_aim(&s->st.menus, c, 0, fox), edge, in);
        if (other_game && m->game[1] != MGAME_SM4SH && !s_mixed_refused) {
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
        if (m->game[1] != MGAME_SM4SH && (m->ready[1] || !session_css_slices(c))) {
            if (m->ready[1]) { if (edge) in[1].buttons = PAD_B; return; }
            click(s, 1, css_game_tab_rect(m, c, 1, MGAME_SM4SH), edge, in);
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
    if (s->st.phase == SESSION_STAGE) { // the stage select: its picker hovers Battlefield, then picks Final Destination
        const StageSelState *ss = &s->st.stagesel;
        s32 pk = s->st.party.picker;
        s32 bf = bot_stage_index(c, MGAME_SM4SH, 1), fd = bot_stage_index(c, MGAME_SM4SH, 0);
        if (pk < 0) return;
        if (ss->pick[pk] == bf) s_bf_seen = true;
        UiRect r = stagesel_cell_rect(&s->st, c, s_bf_seen ? fd : bf);
        if (s_bf_seen) click(s, pk, r, edge, in);
        else steer(s, pk, r, &in[pk]);
        return;
    }
    if (s->st.phase == SESSION_MATCH) {
        const World *w = &s->sim.world;
        s32 u = (s32)(s->st.tick - s->st.phase_tick);
        if (u < 700 && w->nentities >= 2) { // the fight: Fox acts from Wait, one move at a time
            f32 dx = w->entities[1].posture.pos.x - w->entities[0].posture.pos.x;
            s8 toward = dx > 0 ? 127 : -127;
            s32 s0 = sm4sh_cext(&w->entities[0])->status;
            static s32 act, next_act;   // the script's own progress (it runs on the plain run only)
            if (u == 0) act = 0, next_act = 0;
            if (s0 == S4ST_CATCH_WAIT) {
                in[0].sx = (s8)-toward;                                             // a back throw
            } else if (s0 == S4ST_WAIT || s0 == S4ST_WALK) {
                if (dx > 12.0F || dx < -12.0F) in[0].sx = (s8)(toward / 2);         // walk up (a dash would make the dash attack)
                else if (s0 == S4ST_WAIT && u >= next_act) {
                    s32 k = act++ % 6;
                    // (the grab comes before the smash: the smash sends the dummy off the stage when it lands, and a dummy that
                    // hit-ignore (claim sm4sh.jostle.hit-ignore) lets Fox's lunge pass through is not on the floor for the next grab)
                    if (k < 3) in[0].buttons = PAD_A;                                // jabs
                    else if (k == 4) in[0].cx = toward;                              // a forward smash (C-stick)
                    else in[0].buttons = PAD_Z;                                      // a grab
                    next_act = u + 25;
                }
            }
            if (u % 150 > 110 && u % 150 < 125) in[1].r = 200;                       // Mario shields (analog)
            else if (u % 90 == 45 || u % 90 == 47) in[1].buttons = PAD_A;
        } else { // Fox runs off the right side every stock
            in[0].sx = 127;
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

// Player 0's pads for tick u of the mirror match (player 1 the dummy's). Sticks at the GC pad's full
// tilt (80, as the module reads a GameCube pad); walks at half.
static void sweep_pads(const World *w, s32 u, SmPad *p)
{
    memset(p, 0, sizeof(SmPad) * 2);
    if (w->nentities < 2) return;
    const Entity *a = &w->entities[0], *b = &w->entities[1];
    // Chase the dummy, but not off Final Destination (its edges are at +-86.9; nothing grabs a ledge).
    f32 bx = b->posture.pos.x < -76.0F ? -76.0F : b->posture.pos.x > 76.0F ? 76.0F : b->posture.pos.x;
    f32 dx = bx - a->posture.pos.x;
    s8 toward = dx > 0 ? 80 : -80;
    bool edge = (u & 1) == 0;
    if (u < 60) p[0].sx = (s8)(toward / 2);                        // walk
    else if (u < 90) p[0].sx = toward;                             // dash, run
    else if (u < 94) p[0].buttons = SM_PAD_X;                      // jump
    else if (u >= 110 && u < 113) p[0].buttons = SM_PAD_X;         // double jump
    else if (u >= 130 && u < 136) p[0].sy = -80;                   // fast fall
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
            case 2: if (j < 8) p[0].sy = -60, p[0].buttons = j == 5 ? SM_PAD_A : 0; break;                // down tilt
            case 3: if (j < 3) p[0].cx = toward; break;                                                   // forward smash (C-stick)
            case 4: if (j < 3) p[0].cy = 80; break;                                                       // up smash (C-stick)
            case 5:                                                                                       // grab, pummel, throw
                if (j < 3) p[0].buttons = SM_PAD_Z;
                else if (j == 15 || j == 21) p[0].buttons = SM_PAD_A;
                else if (j >= 30 && j < 34) p[0].sx = (s8)-toward;
                break;
            case 6: if (j < 3) p[0].buttons = SM_PAD_X; else if (j >= 7 && j < 9) p[0].buttons = SM_PAD_A; break;   // aerial
            case 7: if (j < 30) p[0].buttons = SM_PAD_L, p[0].l = 255; break;                             // shield
            case 8:                                                                                       // spot dodge, then a roll
                if (j < 3) p[0].buttons = SM_PAD_R, p[0].r = 255;
                else if (j < 5) p[0].buttons = SM_PAD_R, p[0].r = 255, p[0].sy = -80;
                else if (j >= 30 && j < 33) p[0].buttons = SM_PAD_R, p[0].r = 255;
                else if (j >= 33 && j < 35) p[0].buttons = SM_PAD_R, p[0].r = 255, p[0].sx = toward;
                break;
            case 9: if (j < 12) p[0].sx = toward; if (j == 10) p[0].buttons = SM_PAD_A; break;            // dash attack
            case 10: if (j < 3) p[0].cy = -80; break;                                                     // down smash (C-stick)
            case 11: if (j < 3) p[0].sy = 40, p[0].buttons = j == 0 ? SM_PAD_A : 0; break;                // up tilt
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
    for (s32 kind = 0; kind < SM4SH_NKINDS_V117; kind++) {
        const char *name = kSm4shKindNamesV117[kind];
        s32 fi = manifest_find_kind(&s_manifest, MGAME_SM4SH, name);
        if (fi < 0 || !s_manifest.f[fi].playable) continue;
        if (s_trace_name && strcmp(s_trace_name, name)) continue;
        n++;
        Sweep r;
        memset(&r, 0, sizeof r);
        MatchKey k;
        memset(&k, 0, sizeof k);
        k.stage_game = SM_GAME_SM4SH;
        k.stage = 0;
        k.nchars = 1;
        k.games[0] = SM_GAME_SM4SH;
        k.kinds[0] = kind;
        for (s32 q = 1; q < MATCH_KEY_CHARS; q++) k.kinds[q] = -1;
        AssetCache cache;
        asset_cache_init(&cache, true);
        AssetEntry *e = asset_cache_get(&cache, &k, true);
        r.loaded = e != NULL;
        r.build_ms = cache.last_build_ms;
        const char *status = kManifestStatusNames[s_manifest.f[fi].status[MGAME_SM4SH]];
        if (!r.loaded) {
            printf("%-13s %-10s LOAD FAILED\n", name, status[0] ? status : "-");
            bad++;
            asset_cache_free(&cache);
            continue;
        }
        static Sim sim, tmp;
        sim_init(&sim, e->assets, 99, 4);
        sim_init(&tmp, e->assets, 99, 4);
        CharId chr = (CharId)asset_char_for(e->assets, SM_GAME_SM4SH, kind);
        r.nbones = ((const Sm4shChar *)e->assets->chars[chr])->skel.njoints;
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
                       pads[u][0].sy, pads[u][0].buttons, sm4sh_status_name(sm4sh_cext(a)->status) ? sm4sh_status_name(sm4sh_cext(a)->status) : "?",
                       (double)sm4sh_cext(a)->frame, (double)a->posture.pos.x, (double)a->posture.pos.y,
                       sm4sh_status_name(sm4sh_cext(&w->entities[1])->status) ? sm4sh_status_name(sm4sh_cext(&w->entities[1])->status) : "?",
                       (double)w->entities[1].posture.pos.x, (double)w->entities[1].posture.pos.y, (double)w->entities[1].fighter.percent);
            if (a->kind == SM_KIND_FIGHTER) {
                const Sm4shExt *x = sm4sh_cext(a);
                if (x->status >= 0 && x->status < (s32)sizeof seen) seen[x->status] = 1;
                f32 d = a->posture.pos.x - x0;
                if (u < 150 && (d > r.moved || -d > r.moved)) r.moved = d > 0 ? d : -d;
                if (a->situation == SM_AIR && u < 150) r.air_ticks++;
                if (x->status == S4ST_ATTACK) r.jab = true;
                if (x->status == S4ST_ATTACK_S4 || x->status == S4ST_ATTACK_S4_START) r.smash = true;
                if (x->status == S4ST_CATCH) r.grab_tried = true;
                if (x->status == S4ST_CATCH_PULL || x->status == S4ST_CATCH_DASH_PULL || x->status == S4ST_CATCH_WAIT) r.grabbed = true;
                if (x->status == S4ST_THROW) r.thrown = true;
                if (x->status == S4ST_GUARD || x->status == S4ST_GUARD_ON) r.shielded = true;
                if (x->status == S4ST_ESCAPE) r.dodged = true;
                static const s32 kMoves[] = { S4ST_ATTACK_S3, S4ST_ATTACK_HI3, S4ST_ATTACK_LW3, S4ST_ATTACK_S4, S4ST_ATTACK_HI4,
                                              S4ST_ATTACK_LW4, S4ST_ATTACK_DASH, S4ST_ATTACK_AIR, S4ST_LANDING_ATTACK_AIR, S4ST_ESCAPE_F };
                for (u32 q = 0; q < SM_ARRAY_COUNT(kMoves); q++)
                    if (x->status == kMoves[q] || (kMoves[q] == S4ST_ESCAPE_F && x->status == S4ST_ESCAPE_B)) r.moves |= 1u << q;
                run = x->status == run_status ? run + 1 : 1;
                run_status = x->status;
                if (u >= 150 && u < 1450 && x->status != S4ST_WAIT && run > r.stuck) r.stuck = run, r.stuck_status = x->status;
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
        snprintf(stuck, sizeof stuck, "%d@%s", (int)r.stuck, sm4sh_status_name(r.stuck_status) ? sm4sh_status_name(r.stuck_status) : "?");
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

// --- bench ----------------------------------------------------------------------------------------------

static int bench(void)
{
    MatchKey k;
    memset(&k, 0, sizeof k);
    k.stage_game = SM_GAME_SM4SH;
    k.nchars = 2;
    k.games[0] = k.games[1] = SM_GAME_SM4SH;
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
    SimSlot slots[2] = { { (CharId)asset_char_for(e->assets, SM_GAME_SM4SH, k.kinds[0]), 0 },
                         { (CharId)asset_char_for(e->assets, SM_GAME_SM4SH, k.kinds[1]), 1 } };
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
    bool roster = false, do_bench = false;
    for (int i = 1; i < argc; i++) {
        if (gamedata_arg(&paths, argc, argv, &i)) continue;
        if (!strcmp(argv[i], "--roster")) roster = true;
        if (!strcmp(argv[i], "--bench")) do_bench = true;
        if (!strcmp(argv[i], "--trace") && i + 1 < argc) roster = true, s_trace_name = argv[++i];
    }
    u32 games = gamedata_open(&paths, roster || do_bench ? 1u << MGAME_SM4SH : GAMEDATA_ALL_GAMES);
    if (!(games & (1u << MGAME_SM4SH))) {
        printf("SKIP: no Smash 4 archive\n");
        return 0;
    }
    char err[256];
    if (manifest_load(&s_manifest, SM_SOURCE_DIR "/data/fighters.toml", err, sizeof err)) {
        printf("FAIL: manifest: %s\n", err);
        return 1;
    }
    if (roster) return roster_sweep();
    if (do_bench) return bench();
    if (session_content_load(&s_content, &s_manifest, games, err, sizeof err) || !(s_content.games & (1u << MGAME_SM4SH))) {
        printf("FAIL: content: %s\n", err);
        return 1;
    }
    bool other_game = false;   // (mixed picks run since M7b: frontend_xgame checks the mix rules)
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
        if (s_mixed_refused && st->phase == SESSION_CSS && st->menus.game[1] != MGAME_SM4SH && st->menus.ready[1]) {
            mixed_ticks++;
            mixed_ready += st->menus.css_phase != CSS_SELECT || !css_mixed(&st->menus, &s_content);
        }
        if (s_match_t < 0 && st->phase == SESSION_MATCH) {
            s_match_t = t;
            const World *w = &s_run.sim.world;
            for (s32 i = 0; i < w->nentities && i < 2; i++) {
                n_game += w->entities[i].game == SM_GAME_SM4SH;
                kinds[i] = entity_char(w, &w->entities[i])->kind;
            }
            fd = s_bf_seen && s_content.stages[st->desc.stage].game == MGAME_SM4SH &&
                 !strcmp(match_sm4sh_stage(s_content.stages[st->desc.stage].gkind), "End_f");
        }
        if (st->phase == SESSION_MATCH) {
            const World *w = &s_run.sim.world;
            for (u32 i = 0; i < w->hitlog.n; i++) hits += w->hitlog.ev[i].kind == SM_HEV_DAMAGE;
            if (w->nentities >= 2 && w->entities[0].kind == SM_KIND_FIGHTER) {
                s32 s0 = sm4sh_cext(&w->entities[0])->status, s1 = sm4sh_cext(&w->entities[1])->status;
                if (getenv("SM4SH_TEST_VERBOSE"))
                    printf("  %d: in %d %d %d %04x | %s (%.1f) | %s (%.1f)\n", (int)t, s_in[t][0].sx, s_in[t][0].cx, s_in[t][0].cy,
                           s_in[t][0].buttons, sm4sh_status_name(s0) ? sm4sh_status_name(s0) : "?", (double)w->entities[0].posture.pos.x,
                           sm4sh_status_name(s1) ? sm4sh_status_name(s1) : "?", (double)w->entities[1].posture.pos.x);
                smashed |= s0 == S4ST_ATTACK_S4_START || s0 == S4ST_ATTACK_S4;
                grabbed |= s0 == S4ST_CATCH_WAIT || s0 == S4ST_THROW;
                shielded |= s1 == S4ST_GUARD || s1 == S4ST_GUARD_ON;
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
    printf("css: mixed refused for %d ticks (%d armed), both Smash 4 at %d, start at %d; match at %d: %d Smash 4 fighters (kinds %d, %d)%s, "
           "%d hits, smash %d, grab %d, shield %d\n",
           mixed_ticks, mixed_ready, (int)s_game_t, (int)s_start_t, (int)s_match_t, (int)n_game, (int)kinds[0], (int)kinds[1],
           fd ? " on Final Destination (Battlefield picked on the way)" : "", hits, smashed, grabbed, shielded);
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
