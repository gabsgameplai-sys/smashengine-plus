// frontend_brawl — Brawl through the frontend session (FRONTEND §3.8 M6b): the game picker, a Brawl
// match through the Sim API and its MatchAssets, the results screen, all rolling back.
//
//   frontend_brawl [--rom ROM] [--iso MELEE_ISO] [--brawl-iso BRAWL_ISO] [--roster]
//
// Content: every game whose data opens (SKIP without the Brawl disc). Script:
//   character select: P1 and P2 join; P1 picks Brawl on its game picker (a tab click), P2 stays on
//   the content's first game and both lock Fox: with another game present the screen must refuse to
//   start a mixed-game match; P2 takes Brawl too (a tab click), P1 locks Fox, P2 Marth, P1 picks
//   Battlefield, then Final Destination, and starts.
//   match: Fox dashes at Marth and attacks (jabs, a forward smash, a grab), Marth shields and
//   attacks back; then Fox runs off the stage every stock (Brawl's own KO check puts him in Dead,
//   then the stock rules count the stock and respawn him) while Marth waits; the game ends and the
//   results screen opens.
// Checks:
//   1. the mixed-game refusal (off since M7b, where mixes run: frontend_xgame; css_phase never READY, the banner) and its end once both pick Brawl;
//   2. the match binds two Brawl fighters (Entity.game, their ftKinds) on Final Destination, hits land;
//   3. results: Marth 1st, Fox 2nd with four falls, every fall a KO credited to the other port or a
//      self-destruct, the kill-frame scene (kf_check.h), START
//      from the screen's first tick;
//   4. a restore of tick t-K and a resim gives identical session bytes, sim checksums and draw lists
//      at every tick; negative control: a flipped input bit diverges;
//
// --roster instead runs every playable Brawl fighter of the manifest (whatever its status) through
// a scripted mirror match on Final Destination through the Sim API: movement, jumps, normals,
// smashes, an aerial, a grab and throw, shield, getting hit, a KO and respawn, with a restore and
// resim every 23 ticks; it prints one line per fighter (what it did, positions finite, rollback
// identity, the module's unimplemented events/requirements/statuses) for data/fighters.toml's
// `status`. Exit 0 unless a fighter fails to load or diverges on resim.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bot.h"
#include "brawl_damage.h"
#include "brawl_files.h"
#include "brawl_fighters.h"
#include "brawl_game.h"
#include "fsession.h"
#include "ui/results_pool.h"
#include "lap_check.h"
#include "kf_check.h"
#include "gamedata.h"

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
static s32 s_brawl_t = -1;    // P2's tab click lands (its game becomes Brawl)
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

// Click a rect with player p (true once the press went out).
static bool click(const FSession *s, s32 p, UiRect r, bool edge, PadFrame *in)
{
    steer(s, p, r, &in[p]);
    if (inside(s, p, r) && edge) {
        in[p].buttons = PAD_A;
        return true;
    }
    return false;
}

// The live script: decides this tick's pads from the plain run's state (then they are recorded).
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
        if (m->game[0] != MGAME_BRAWL && !session_css_slices(c)) { click(s, 0, css_game_tab_rect(m, c, 0, MGAME_BRAWL), edge, in); return; }
        s32 fox = session_cell_find_in(c, "fox", MGAME_BRAWL), marth = session_cell_find_in(c, "marth", MGAME_BRAWL);
        if (!m->ready[0]) click(s, 0, css_cell_aim(&s->st.menus, c, 0, fox), edge, in);
        if (other_game && m->game[1] != MGAME_BRAWL && !s_mixed_refused) {
            // P2 locks the other game's Fox: both locked, but on different games.
            if (!m->ready[1]) click(s, 1, css_cell_aim(&s->st.menus, c, 1, fox), edge, in);
            else if (m->ready[0]) {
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
        if (m->game[1] != MGAME_BRAWL && (m->ready[1] || !session_css_slices(c))) {
            if (m->ready[1]) { if (edge) in[1].buttons = PAD_B; return; }
            click(s, 1, css_game_tab_rect(m, c, 1, MGAME_BRAWL), edge, in);
            return;
        }
        if (s_brawl_t < 0) s_brawl_t = t;
        if (!m->ready[1]) {
            click(s, 1, css_cell_aim(&s->st.menus, c, 1, marth), edge, in);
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
        s32 bf = bot_stage_index(c, MGAME_BRAWL, 1), fd = bot_stage_index(c, MGAME_BRAWL, 0);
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
        // START 40 ticks into the screen (accepted from its first tick: frontend_skipresults has the exact ticks)
        u32 rt = s->st.timer;
        if (rt == 40) in[1].buttons = PAD_START;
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

// --- roster sweep ------------------------------------------------------------------------------------

typedef struct Sweep {
    bool loaded, finite, resim_ok;
    f32 moved, max_y;
    s32 air_ticks, statuses, hits_dealt, hits_taken, falls, stuck, stuck_status;
    bool grab_tried, grabbed, thrown, shielded;
    u32 warn_event, warn_req, warn_status, warn_other;
    double build_ms;
} Sweep;

static bool finite3(Vec3 v)
{
    f32 a[3] = { v.x, v.y, v.z };
    for (int i = 0; i < 3; i++)
        if (a[i] != a[i] || a[i] > 1e6F || a[i] < -1e6F) return false;
    return true;
}

// Player 0's pads for tick u of the mirror match (player 1 the dummy's): see the header.
static void sweep_pads(const World *w, s32 u, SmPad *p)
{
    memset(p, 0, sizeof(SmPad) * 2);
    if (w->nentities < 2) return;
    const Entity *a = &w->entities[0], *b = &w->entities[1];
    f32 dx = b->posture.pos.x - a->posture.pos.x;
    s8 toward = dx > 0 ? 127 : -127;
    bool edge = (u & 1) == 0;
    if (u < 60) p[0].sx = (s8)(toward / 3);                        // walk
    else if (u < 90) p[0].sx = toward;                             // dash, run
    else if (u < 94) p[0].buttons = SM_PAD_X;                      // jump
    else if (u >= 110 && u < 113) p[0].buttons = SM_PAD_X;         // double jump
    else if (u >= 130 && u < 136) p[0].sy = -127;                  // fast fall
    else if (u >= 150 && u < 1150) {
        s32 m = (u - 150) / 100, k = (u - 150) % 100;
        f32 near = m % 10 == 5 ? 6.0F : 7.0F, adx = dx < 0.0F ? -dx : dx;   // a grab from closer
        if (k < 30) {   // approach: run, then walk the last stretch
            if (adx > near) p[0].sx = adx > near + 20.0F ? toward : (s8)(toward / 3);
        } else if (k >= 32 && k < 34) {   // face the dummy
            if ((dx > 0.0F) != (a->posture.facing > 0)) p[0].sx = (s8)(toward / 2);
        } else if (k >= 40) {
            s32 j = k - 40;
            switch (m % 10) {
            case 0: if (j < 20 && edge && j % 6 == 0) p[0].buttons = SM_PAD_A; break;                      // jabs
            case 1: if (j < 3) p[0].sx = (s8)(toward / 2), p[0].buttons = SM_PAD_A; break;                // forward tilt
            case 2: if (j < 6) p[0].sy = -100, p[0].buttons = j >= 3 ? SM_PAD_A : 0; break;               // down tilt
            case 3: if (j < 3) p[0].cx = toward; break;                                                   // forward smash
            case 4: if (j < 3) p[0].cy = -127; break;                                                     // down smash
            case 5:                                                                                       // grab, pummel, throw
                if (j < 3) p[0].buttons = SM_PAD_Z;
                else if (j == 15 || j == 21) p[0].buttons = SM_PAD_A;
                else if (j >= 30 && j < 34) p[0].sx = (s8)-toward;
                break;
            case 6: if (j < 3) p[0].buttons = SM_PAD_X; else if (j >= 7 && j < 9) p[0].buttons = SM_PAD_A; break;   // aerial
            case 7: if (j < 30) p[0].buttons = SM_PAD_L, p[0].l = 255; break;                             // shield
            case 8: if (j < 4) p[0].sx = toward; else if (j < 6) p[0].sx = toward, p[0].buttons = SM_PAD_A; break;   // dash attack
            case 9: if (j < 3) p[0].buttons = SM_PAD_B; break;                                            // neutral special
            }
        }
        // The dummy jabs now and then (so player 0 is hit) and shields some.
        if (u % 70 == 20 || u % 70 == 22) p[1].buttons = SM_PAD_A;
        if (u % 300 > 240 && u % 300 < 270) p[1].buttons = SM_PAD_R, p[1].r = 255;
    } else if (u >= 1150) {
        p[0].sx = 127;   // off the right side, every stock
    }
}

static const char *s_trace_name;   // --trace NAME: print that fighter's statuses per tick

static int roster_sweep(void)
{
    int bad = 0, n = 0;
    printf("%-15s %-10s %6s %5s %4s %4s %4s %4s %4s %4s %4s %4s %4s %5s %4s %s\n", "fighter", "status", "build", "moved", "air", "stat",
           "hit", "took", "grab", "thrw", "shld", "KO", "stuck", "resim", "fin",
           "unimplemented events/reqs/statuses/other; the statuses");
    for (s32 i = 0; i < BRAWL_NTOTALFIGHTERS; i++) {
        const BrawlFighterFiles *ff = brawl_fighter_at(i);
        if (ff->mod && !brawl_fighter_available(ff)) continue;
        const char *only = getenv("SM_BRAWL_ONLY");
        if (only && *only && !brawl_name_eq_ci(only, ff->name)) continue;
        s32 fi = manifest_find_kind(&s_manifest, MGAME_BRAWL, ff->name);
        if (fi < 0 || !s_manifest.f[fi].playable) continue;
        n++;
        Sweep r;
        memset(&r, 0, sizeof r);
        MatchKey k;
        memset(&k, 0, sizeof k);
        k.stage_game = SM_GAME_BRAWL;
        k.stage = 0;
        k.nchars = 1;
        k.games[0] = SM_GAME_BRAWL;
        k.kinds[0] = ff->kind;
        for (s32 q = 1; q < MATCH_KEY_CHARS; q++) k.kinds[q] = -1;
        AssetCache cache;
        asset_cache_init(&cache, true);
        AssetEntry *e = asset_cache_get(&cache, &k, true);
        r.loaded = e != NULL;
        r.build_ms = cache.last_build_ms;
        const char *status = kManifestStatusNames[s_manifest.f[fi].status[MGAME_BRAWL]];
        if (!r.loaded) {
            printf("%-15s %-10s LOAD FAILED\n", ff->name, status[0] ? status : "-");
            bad++;
            asset_cache_free(&cache);
            continue;
        }
        static Sim sim, tmp;
        sim_init(&sim, e->assets, 99, 4);
        sim_init(&tmp, e->assets, 99, 4);
        CharId chr = (CharId)asset_char_for(e->assets, SM_GAME_BRAWL, ff->kind);
        SimSlot slots[2] = { { chr, 0 }, { chr, 1 } };
        sim_start_match(&sim, slots, 2);
        sim_rules_enable(&sim, 2);
        size_t sz = sim_state_size(&sim);
        u8 *ring[K + 1];
        for (s32 q = 0; q <= K; q++) ring[q] = malloc(sz);
        static SmPad pads[1600][2];
        u8 seen[0x200];
        memset(seen, 0, sizeof seen);
        r.finite = r.resim_ok = true;
        f32 x0 = sim.world.entities[0].posture.pos.x;
        u8 out0 = 0;
        s32 run_status = -1, run = 0;
        const s32 T = 1500;
        for (s32 u = 0; u < T; u++) {
            sim_save(&sim, ring[u % (K + 1)]);
            sweep_pads(&sim.world, u, pads[u]);
            u16 kos0 = sim.world.rules.kos[0];
            sim_step_pads(&sim, pads[u], 2);
            const World *w = &sim.world;
            if (w->rules.kos[0] > kos0) r.falls++;
            if (w->rules.out[0]) out0 = 1;
            for (s32 q = 0; q < w->nentities; q++) {
                const Entity *en = &w->entities[q];
                if (en->kind != SM_KIND_FIGHTER) continue;
                if (!finite3(en->posture.pos)) r.finite = false;
            }
            const Entity *a = &w->entities[0];
            if (s_trace_name && !strcmp(s_trace_name, ff->name) && w->nentities > 1)
                printf("  %4d pad %4d %4d %04x | %3X f%-3u (%7.2f %7.2f) | %3X f%-3u (%7.2f %7.2f)\n", (int)u, pads[u][0].sx, pads[u][0].sy,
                       pads[u][0].buttons, brawl_cext(a)->status, a->sm.frame, (double)a->posture.pos.x, (double)a->posture.pos.y,
                       brawl_cext(&w->entities[1])->status, w->entities[1].sm.frame, (double)w->entities[1].posture.pos.x,
                       (double)w->entities[1].posture.pos.y);
            if (a->kind == SM_KIND_FIGHTER) {
                const BrawlExt *x = brawl_cext(a);
                if (x->status >= 0 && x->status < (s32)sizeof seen) seen[x->status] = 1;
                f32 d = a->posture.pos.x - x0;
                if (u < 150 && (d > r.moved || -d > r.moved)) r.moved = d > 0 ? d : -d;
                if (a->situation == SM_AIR && u < 150) r.air_ticks++;
                if (x->status == BST_CATCH) r.grab_tried = true;
                if (x->status == BST_CATCH_PULL || x->status == BST_CATCH_WAIT) r.grabbed = true;
                if (x->status == BST_THROW) r.thrown = true;
                if (x->status == BST_GUARD || x->status == BST_GUARD_ON) r.shielded = true;
                // The longest stay in one status other than Wait while the script plays (stuck?).
                run = x->status == run_status ? run + 1 : 1;
                run_status = x->status;
                if (u >= 150 && u < 1150 && x->status != BST_WAIT && run > r.stuck) r.stuck = run, r.stuck_status = x->status;
            }
            for (u32 h = 0; h < w->hitlog.n; h++) {
                const HitEvent *ev = &w->hitlog.ev[h];
                if (ev->kind != SM_HEV_DAMAGE) continue;
                if (ev->attacker == 0) r.hits_dealt++;
                if (ev->victim == 0) r.hits_taken++;
            }
            // Restore K ticks back and resim now and then: the checksum must come out the same.
            if (u >= K && u % 23 == 0) {
                sim_load(&tmp, ring[(u + 1 - K) % (K + 1)]);
                for (s32 v = u + 1 - K; v <= u; v++) sim_step_pads(&tmp, pads[v], 2);
                if (sim_checksum(&tmp) != sim_checksum(&sim)) r.resim_ok = false;
            }
        }
        for (s32 q = 0; q < 0x200; q++) r.statuses += seen[q];
        (void)out0;
        for (u32 q = 0; q < sim.nwarned; q++) {
            u32 cat = sim.warned[q] >> 24;
            if (cat == 5) r.warn_event++;
            else if (cat == 6) r.warn_req++;
            else if (cat == 4) r.warn_status++;
            else r.warn_other++;
        }
        for (s32 q = 0; q <= K; q++) free(ring[q]);
        char unimpl[256] = "";
        for (u32 q = 0, at = 0; q < sim.nwarned && at + 8 < sizeof unimpl; q++)
            if (sim.warned[q] >> 24 == 4) at += (u32)snprintf(unimpl + at, sizeof unimpl - at, " %X", sim.warned[q] & 0xFFFFFFu);
        char stuck[24];
        snprintf(stuck, sizeof stuck, "%d@%X", (int)r.stuck, (unsigned)r.stuck_status);
        printf("%-15s %-10s %4.0fms %5.1f %4d %4d %4d %4d %4s %4s %4s %4d %9s %5s %4s %u/%u/%u/%u;%s\n", ff->name,
               status[0] ? status : "-", r.build_ms, (double)r.moved, (int)r.air_ticks, (int)r.statuses, (int)r.hits_dealt,
               (int)r.hits_taken, r.grabbed ? "yes" : r.grab_tried ? "miss" : "no", r.thrown ? "yes" : "no", r.shielded ? "yes" : "no",
               (int)r.falls, stuck, r.resim_ok ? "ok" : "DIFF", r.finite ? "yes" : "NO", r.warn_event, r.warn_req, r.warn_status,
               r.warn_other, unimpl);
        fflush(stdout);
        if (!r.resim_ok || !r.finite) bad++;
        asset_cache_free(&cache);
    }
    printf("%d fighters, %d failed to load or diverged\n", n, bad);
    return bad != 0;
}


// --- the PB-B-STG2A stages (--stages2a): Delfino Plaza, Luigi's Mansion, PictoChat -------------------------------------
// Each loads through the asset cache as a match does: its collision counts, blast zone, four spawns standing on a floor,
// the parts the logic starts off (brawl_ground.c), then a match (Fox and Marth, the pads at rest) checked at a few ticks
// against the probe's values and saved / replayed every 37 ticks with the moving parts running (byte-identical).
static bool near2(f32 a, f32 b, f32 e) { return a - b < e && b - a < e; }

static int stages_2a(void)
{
    static const struct { const char *name; s32 lines, ledges, spawns, objects; f32 blast[4]; } kSt[] = {
        { "DOLPIC", 170, 10, 4, 20, { -220.0F, 220.0F, 180.0F, -115.0F } },
        { "MANSION", 48, 2, 4, 8, { -260.0F, 260.0F, 200.0F, -115.0F } },
        { "PICTCHAT_en", 357, 2, 4, 87, { -235.0F, 235.0F, 185.0F, -120.0F } },
    };
    s32 kf = -1, km = -1;
    for (s32 f = 0; f < BRAWL_NFIGHTERS; f++) {
        if (!strcmp(kBrawlFighters[f].name, "fox")) kf = kBrawlFighters[f].kind;
        if (!strcmp(kBrawlFighters[f].name, "marth")) km = kBrawlFighters[f].kind;
    }
    int bad = 0;
    for (u32 q = 0; q < SM_ARRAY_COUNT(kSt); q++) {
        s32 si = -1;
        for (s32 i = 0; i < MATCH_BRAWL_STAGES; i++)
            if (!strcmp(match_brawl_stage(i), kSt[q].name)) si = i;
        MatchKey k;
        memset(&k, 0, sizeof k);
        k.stage_game = SM_GAME_BRAWL;
        k.stage = si;
        k.nchars = 2;
        k.games[0] = k.games[1] = SM_GAME_BRAWL;
        k.kinds[0] = kf, k.kinds[1] = km;
        for (s32 i = 2; i < MATCH_KEY_CHARS; i++) k.kinds[i] = -1;
        AssetCache cache;
        asset_cache_init(&cache, true);
        AssetEntry *e = si >= 0 && kf >= 0 && km >= 0 ? asset_cache_get(&cache, &k, true) : NULL;
        if (!e) {
            printf("%-12s LOAD FAILED\n", kSt[q].name);
            bad++;
            continue;
        }
        const Stage *st = &e->assets->stage;
        s32 nl = stage_nlines_own(st), ledges = 0, spawns = 0, off = 0;
        for (s32 i = 0; i < st->nverts; i++) ledges += (st->verts[i].flags & (SM_SURF_LEDGE_L | SM_SURF_LEDGE_R)) != 0;
        for (s32 i = 0; i < st->npoints; i++) spawns += st->points[i].kind == SM_POINT_SPAWN && st->points[i].index < 4;
        for (s32 i = 0; i < st->nobjects; i++) off += (st->objects[i].flags & SM_OBJ_OFF) != 0;
        bool counts = nl == kSt[q].lines && ledges == kSt[q].ledges && spawns == kSt[q].spawns && st->nobjects == kSt[q].objects &&
                      near2(st->blast.left, kSt[q].blast[0], 0.01F) && near2(st->blast.right, kSt[q].blast[1], 0.01F) &&
                      near2(st->blast.top, kSt[q].blast[2], 0.01F) && near2(st->blast.bottom, kSt[q].blast[3], 0.01F);
        // the parts off at the start: Delfino's soft platforms B..D (8 objects) and its 9 stops; PictoChat's 85 drawings; the mansion none
        s32 want_off = !strcmp(kSt[q].name, "DOLPIC") ? 17 : !strcmp(kSt[q].name, "PICTCHAT_en") ? 85 : 0;
        bool parts = off == want_off;
        // every spawn on a floor that is on (within 3 units above it)
        s32 floorless = 0;
        for (s32 i = 0; i < st->npoints; i++) {
            if (st->points[i].kind != SM_POINT_SPAWN || st->points[i].index > 3) continue;
            bool under = false;
            for (s32 l = 0; l < nl && !under; l++) {
                const StageObject *o = &st->objects[st->lines[l].object];
                if (st->lines[l].kind != SM_LINE_FLOOR || (o->flags & SM_OBJ_OFF)) continue;
                Vec2 a = stage_obj_point(o, st->verts[st->lines[l].v0].pos), b = stage_obj_point(o, st->verts[st->lines[l].v0 + 1].pos);
                f32 x0 = a.x < b.x ? a.x : b.x, x1 = a.x < b.x ? b.x : a.x;
                if (st->points[i].pos.x < x0 - 0.01F || st->points[i].pos.x > x1 + 0.01F || x1 - x0 < 0.001F) continue;
                f32 y = a.y + (b.y - a.y) * (st->points[i].pos.x - a.x) / (b.x - a.x);
                under = st->points[i].pos.y - y > -0.05F && st->points[i].pos.y - y < 3.0F;
            }
            floorless += !under;
        }
        // the match: saved and replayed every 37 ticks; Delfino's platform at the probe's places (stage_dolpic: the fighters stand
        // on it at y 0.01 until the sink, 1.55 below that at tick 960; its collision gone by tick 1080, the first stop's on)
        static Sim sim, tmp;
        sim_init(&sim, e->assets, 77, 4);
        sim_init(&tmp, e->assets, 77, 4);
        SimSlot slots[2] = { { (CharId)asset_char_for(e->assets, SM_GAME_BRAWL, kf), 0 }, { (CharId)asset_char_for(e->assets, SM_GAME_BRAWL, km), 1 } };
        sim_start_match(&sim, slots, 2);
        sim_rules_enable(&sim, 2);
        size_t sz = sim_state_size(&sim);
        u8 *ring[K + 1];
        for (s32 i = 0; i <= K; i++) ring[i] = malloc(sz);
        SmPad pads[2];
        memset(pads, 0, sizeof pads);
        bool resim = true, moving = true;
        bool dol = !strcmp(kSt[q].name, "DOLPIC");
        for (s32 u = 0; u < 1300; u++) {
            sim_save(&sim, ring[u % (K + 1)]);
            sim_step_pads(&sim, pads, 2);
            const World *w = &sim.world;
            if (dol && (w->tick == 300 || w->tick == 961 || w->tick == 1100)) {   // (w->tick has counted the step: 961 is the trace's tick 960)
                // (objects: 0 the floating platform, 3 a soft platform of layout B, 11..19 the stops; the first leg's stop is on whichever leg)
                const StageObject *d0 = &w->stage.obj[0], *b2 = &w->stage.obj[3];
                s32 stops_on = 0;
                for (s32 o = 11; o < 20; o++) stops_on += !(w->stage.obj[o].flags & SM_OBJ_OFF);
                if (w->tick == 300) moving = moving && d0->offset.y == 0.0F && !(d0->flags & SM_OBJ_OFF) && (b2->flags & SM_OBJ_OFF) && stops_on == 1;
                if (w->tick == 961) moving = moving && near2(d0->offset.y, -1.56F, 0.05F) && !(d0->flags & SM_OBJ_OFF);
                if (w->tick == 1100) moving = moving && (d0->flags & SM_OBJ_OFF) && stops_on == 1;
                if (!moving) printf("  tick %u: platform y %.3f flags %x, soft B flags %x, stops on %d\n", w->tick, (double)d0->offset.y, d0->flags, b2->flags, (int)stops_on);
            }
            if (u >= K && u % 37 == 0) {
                sim_load(&tmp, ring[(u + 1 - K) % (K + 1)]);
                for (s32 v = u + 1 - K; v <= u; v++) sim_step_pads(&tmp, pads, 2);
                if (sim_checksum(&tmp) != sim_checksum(&sim)) resim = false;
            }
        }
        for (s32 i = 0; i <= K; i++) free(ring[i]);
        bool good = counts && parts && !floorless && resim && moving;
        printf("%-12s lines %3d ledge verts %d spawns %d objects %2d (%d off) blast (%.1f %.1f %.1f %.1f) %s spawns-on-floor %s resim %s moving parts %s %s\n",
               kSt[q].name, (int)nl, (int)ledges, (int)spawns, (int)st->nobjects, (int)off, (double)st->blast.left, (double)st->blast.right,
               (double)st->blast.top, (double)st->blast.bottom, counts && parts ? "ok" : "WRONG", floorless ? "NO" : "yes", resim ? "ok" : "DIFF",
               moving ? "ok" : "WRONG", good ? "ok" : "FAIL");
        if (!good) bad++;
        fflush(stdout);
        asset_cache_free(&cache);
    }
    printf("%d stages failed\n", bad);
    return bad != 0;
}

int main(int argc, char **argv)
{
    GameDataPaths paths = { { 0 } };
    bool roster = false, stages2a = false;
    for (int i = 1; i < argc; i++) {
        if (gamedata_arg(&paths, argc, argv, &i)) continue;
        if (!strcmp(argv[i], "--roster")) roster = true;
        if (!strcmp(argv[i], "--stages2a")) stages2a = true;
        if (!strcmp(argv[i], "--trace") && i + 1 < argc) roster = true, s_trace_name = argv[++i];
    }
    u32 games = gamedata_open(&paths, roster || stages2a ? 1u << MGAME_BRAWL : GAMEDATA_ALL_GAMES);
    if (!(games & (1u << MGAME_BRAWL))) {
        printf("SKIP: no Brawl disc\n");
        return 0;
    }
    char err[256];
    if (manifest_load(&s_manifest, SM_SOURCE_DIR "/data/fighters.toml", err, sizeof err)) {
        printf("FAIL: manifest: %s\n", err);
        return 1;
    }
    if (roster) return roster_sweep();
    if (stages2a) return stages_2a();
    if (session_content_load(&s_content, &s_manifest, games, err, sizeof err) || !(s_content.games & (1u << MGAME_BRAWL))) {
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
    s32 n_brawl = 0, kinds[2] = { -1, -1 };
    bool back_to_css = false, flipped_checked = false, fd = false;
    s32 early_start = -1, back_t = -1;
    s32 t = 0;
    for (; t < MAX_TICKS && !back_to_css; t++) {
        fsession_save(&s_run, s_ring[t % (K + 1)]); // state before tick t
        script(&s_run, t, s_in[t]);
        step(&s_run, t, -1);
        lap_watch(&s_lap, &s_run);
        s_dl = s_run.dl;
        const FsState *st = &s_run.st;
        if (s_mixed_refused && st->phase == SESSION_CSS && st->menus.game[1] != MGAME_BRAWL && st->menus.ready[1]) {
            mixed_ticks++;
            mixed_ready += st->menus.css_phase != CSS_SELECT || !css_mixed(&st->menus, &s_content);
        }
        if (s_match_t < 0 && st->phase == SESSION_MATCH) {
            s_match_t = t;
            const World *w = &s_run.sim.world;
            for (s32 i = 0; i < w->nentities && i < 2; i++) {
                n_brawl += w->entities[i].game == SM_GAME_BRAWL;
                kinds[i] = entity_char(w, &w->entities[i])->kind;
            }
            fd = s_bf_seen && s_content.stages[st->desc.stage].game == MGAME_BRAWL &&
                 !strcmp(match_brawl_stage(s_content.stages[st->desc.stage].gkind), "FINAL");
        }
        if (st->phase == SESSION_MATCH)
            for (u32 i = 0; i < s_run.sim.world.hitlog.n; i++) hits += s_run.sim.world.hitlog.ev[i].kind == SM_HEV_DAMAGE;
        if (st->phase == SESSION_RESULTS && s_results_t < 0) s_results_t = t;
        if (st->phase == SESSION_RESULTS) {
            s32 k = 0;
            for (s32 i = 0; i < s_dl.count; i++) k += s_dl.cmd[i].kind == UI_CMD_MODEL && s_dl.cmd[i].id == UI_MODEL_KILL_FRAME;
            models_seen += k == 1;
            kf_results(&s_kf, &s_run, &s_dl);
            if (st->timer == 40 && early_start < 0) early_start = t;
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
    printf("css: mixed refused for %d ticks (%d armed), both Brawl at %d, start at %d; match at %d: %d Brawl fighters (ftKinds %d, %d)%s, "
           "%d hits\n",
           mixed_ticks, mixed_ready, (int)s_brawl_t, (int)s_start_t, (int)s_match_t, (int)n_brawl, (int)kinds[0], (int)kinds[1],
           fd ? " on Final Destination (Battlefield picked on the way)" : "", hits);
    printf("results at %d: places %u/%u, falls %u/%u, sds %u/%u, kos %u/%u, winner P%u; %d ticks with the kill-frame scene; back at %d\n",
           (int)s_results_t, ms->place[0], ms->place[1], ms->falls[0], ms->falls[1], ms->sds[0], ms->sds[1], ms->kos[0], ms->kos[1],
           (unsigned)ms->winner + 1, models_seen, (int)back_t);
    if (other_game && (mixed_ticks < 10 || mixed_ready)) {
        printf("FAIL: the mixed-game pick was not refused\n");
        fails++;
    }
    if (s_match_t < 0 || n_brawl != 2 || kinds[0] != brawl_kind_from_name("fox") || kinds[1] != brawl_kind_from_name("marth") || !fd) {
        printf("FAIL: the match is not Fox vs Marth on Final Destination\n");
        fails++;
    }
    if (!hits) {
        printf("FAIL: no hit landed\n");
        fails++;
    }
    // Fox falls four times; Marth may be knocked out by Fox's smashes on the way. Every fall is a KO
    // credited to the other port or a self-destruct.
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
    if (!back_to_css || early_start < 0 || back_t - s_results_t != 41) {
        printf("FAIL: START on the results screen (40 ticks in: back to the select screen on its tick)\n");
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
