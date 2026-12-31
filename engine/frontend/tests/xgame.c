// frontend_xgame — a mixed-game match through the frontend session (FRONTEND §3.7, research/crossgame.md
// §6, §10 - §12, M7a to M7c): SSB64's Fox against Ultimate's Mario on Brawl's Battlefield (the nearest games
// the content has when some are missing), from the select screen to the results screen, rolling back.
//
//   frontend_xgame [GAMEDATA_USAGE]
//
// Content: every game whose data opens (SKIP without Brawl's disc, the stage, and two other games of the
// five). Games: P1 SSB64 (else Melee, else Smash 4), P2 Ultimate (else Smash 4, else Melee). Script:
//   character select: P1 and P2 join; P1 picks its game on its game picker and locks Fox. P2
//   takes its game and locks Mario: the strip lists every game's mixed-match stages. P1 steps xgame.hitlag to LONGER, xgame.ledge_trump to
//   EXCLUSIVE, xgame.size to NORMALISED and xgame.grab_priority twice (HIT WINS), picks Brawl's
//   Battlefield on the mixed strip and starts.
//   match: in turns of 600 ticks both close in and attack each other (jabs, forward smashes, tilts), grab
//   (pummelling, throwing, mashing when held) and shoot from a distance, until hits have crossed the
//   boundary both ways and a grab, a throw and an article's hit have (M7c), then P1 runs off the stage every
//   stock while P2 waits; the game ends and the results screen opens (Brawl's, the stage's game).
// Checks:
//   1. the mix (READY; the strip is exactly the mixed-match stages, from several games); the
//      rules as pure checks too (any two of the five games' picks are hosted, any of
//      the games' stages with the others' fighters accepted, a one-game roster offered every game's stages);
//   2. the toggles: MenuState.xg -> MatchDesc.xg -> World.rules.xg_* (all four);
//   3. the match binds P1's Fox and P2's Mario (Entity.game, kinds) on Brawl's Battlefield, with a stage
//      view for each fighter's game that isn't Brawl's (SSB64's: scaled, xgame.size NORMALISED's); hits
//      cross the boundary (HitEvent.xg >= 0 between the two games) both ways; a grab and a throw across it,
//      an article's hit across it (M7c); no item entity ever spawns (items are off in mixed matches, §9
//      decision 6);
//   4. results: P2 1st, P1 2nd with four falls; the kill-frame scene (kf_check.h: its poses' bytes the same after every resim); START
//      from the screen's first tick;
//   5. a restore of tick t-K and a resim gives identical session bytes, sim checksums and draw lists
//      at every tick; negative control: a flipped stick diverges.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bot.h"
#include "brawl_game.h"
#include "fsession.h"
#include "kf_check.h"
#include "ui/results_pool.h"
#include "gamedata.h"
#include "melee_game.h"
#include "sm_xhit.h"

#define K 7
#define MAX_TICKS 14000

static Manifest s_manifest;
static SessionContent s_content;
static AssetCache s_cache;
static FSession s_run, s_tmp;
static u8 *s_ring[K + 1];
static u8 *s_a, *s_b;
static UiDrawList s_dl;
static PadFrame s_in[MAX_TICKS][SESSION_MAX_PLAYERS];

// The match's picks (ManifestGame), found at start.
static s32 s_g1 = -1, s_g2 = -1, s_bf = -1;   // P1's and P2's games, Brawl's Battlefield (strip index)
// Script milestones, found as the plain run goes (the resim replays the same frames by tick).
static s32 s_mixed_t = -1;     // both locked on the running mix
static s32 s_start_t = -1, s_match_t = -1, s_results_t = -1;
static s32 s_x12, s_x21;       // hits across the boundary: P1's game on P2's, P2's on P1's
static s32 s_grabs, s_throws, s_pummels, s_proj;   // across the boundary (M7c): grabs, throws, pummels, article hits
static bool s_rules_done;

static const MatchAssets *get_assets(void *user, const MatchKey *k)
{
    AssetEntry *e = asset_cache_get((AssetCache *)user, k, false);
    return e ? e->assets : NULL;
}

static void steer(const FSession *s, s32 p, UiRect r, PadFrame *f)
{
    f32 dx = r.x + r.w * 0.5F - s->st.menus.cursor_x[p], dy = r.y + r.h * 0.5F - s->st.menus.cursor_y[p];
    f->sx = (s8)(dx > 8.0F ? 127 : dx < -8.0F ? -127 : dx > 0.6F ? 55 : dx < -0.6F ? -55 : 0);
    f->sy = (s8)(dy > 8.0F ? -127 : dy < -8.0F ? 127 : dy > 0.6F ? -55 : dy < -0.6F ? 55 : 0);
}

static bool inside(const FSession *s, s32 p, UiRect r)
{
    f32 ix = r.h < 4.0F ? 0.3F : 1.0F;   // a rule toggle is 3.3 units tall
    f32 iw = r.w < 6.0F ? 0.3F : 1.0F;   // a mixed strip's stage is narrow
    return ui_hit((UiRect){ r.x + iw, r.y + ix, r.w - 2.0F * iw, r.h - 2.0F * ix }, s->st.menus.cursor_x[p], s->st.menus.cursor_y[p]);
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

// Canonical x of a fighter (its own game's units times its scale in this match).
static f32 canon_x(const World *w, const Entity *e) { return e->posture.pos.x * sm_game_scale(world_assets(w), e->game, w->rules.xg_size); }

static bool runs(const SessionContent *c, s32 cell, s32 game)
{
    s32 e = session_cell_entry(c, cell, game);
    return cell >= 0 && e >= 0 && c->roster[e].ok;
}

static const u8 kXgWant[CSS_XG_RULES] = { SM_XG_HITLAG_LONGER, SM_XG_TRUMP_EXCLUSIVE, SM_XG_SIZE_NORMALISED, SM_XG_GRAB_HIT_WINS };

static void script(const FSession *s, s32 t, PadFrame *in)
{
    memset(in, 0, sizeof(PadFrame) * SESSION_MAX_PLAYERS);
    const MenuState *m = &s->st.menus;
    const SessionContent *c = s->content;
    bool edge = (t & 1) == 0;
    if (s->st.phase == SESSION_CSS) {
        if (!m->active[0]) { if (edge) in[0].buttons = PAD_A; return; }
        if (!m->active[1]) { if (edge) in[1].buttons = PAD_START; return; }
        s32 fox = session_cell_find_in(c, "fox", s_g1), mario = session_cell_find_in(c, "mario", s_g2);
        // (the merged layout's game picker; a slices cell picks its game: FRONTEND §3.13)
        bool sl = session_css_slices(c);
        if (m->game[0] != s_g1 && !sl) { click(s, 0, css_game_tab_rect(m, c, 0, s_g1), edge, in); return; }
        if (!m->ready[0]) { click(s, 0, css_cell_aim(&s->st.menus, c, 0, fox), edge, in); return; }
        if (m->game[1] != s_g2 && (m->ready[1] || !sl)) {
            if (m->ready[1]) { if (edge) in[1].buttons = PAD_B; return; }
            click(s, 1, css_game_tab_rect(m, c, 1, s_g2), edge, in);
            return;
        }
        if (!m->ready[1]) { click(s, 1, css_cell_aim(&s->st.menus, c, 1, mario), edge, in); return; }
        // The rules, each to its non-default option (GRAB two steps: HIT WINS).
        for (s32 r = 0; r < CSS_XG_RULES; r++)
            if (m->xg[r] != kXgWant[r]) { click(s, 0, css_xg_rect(c, r), edge, in); return; }
        if (m->css_phase == CSS_READY && edge) in[0].buttons = PAD_START;
        return;
    }
    if (s->st.phase == SESSION_STAGE) { // the picker picks Brawl's Battlefield (a mixed-match stage)
        s32 pk = s->st.party.picker;
        UiRect r = stagesel_cell_rect(&s->st, c, s_bf);
        if (r.w <= 0.0F) {   // on another page of the strip (every stage hosts a mix: research/crossgame.md §17)
            s32 pg = stagesel_page_of(&s->st, c, s_bf);
            r = stagesel_arrow_rect(&s->st, c, pg >= 0 && pg < (s32)s->st.party.page ? -1 : 1);
        }
        if (pk >= 0) click(s, pk, r, edge, in);
        return;
    }
    if (s->st.phase == SESSION_MATCH) {
        const World *w = &s->sim.world;
        s32 u = (s32)(s->st.tick - s->st.phase_tick);
        if (w->nentities < 2) return;
        bool fighting = u < 9000 && (s_x12 < 3 || s_x21 < 3 || !s_grabs || !s_throws || !s_proj);
        for (s32 p = 0; p < 2 && fighting; p++) {
            const Entity *me = &w->entities[p], *them = &w->entities[p ^ 1];
            f32 mx = canon_x(w, me), dx = canon_x(w, them) - mx;
            s8 toward = dx > 0 ? 127 : -127;
            s32 k = (u + p * 45) % 90;
            PadFrame *f = &in[p];
            // M7c: in turn, 600 ticks of blows, then grabs (a pummel, a throw), then shots from a distance
            s32 mode = (u / 600) % 3;
            if (xg_held_by(w, me) >= 0) {   // held across games: mash now and then
                if ((u % 9) == 0) f->buttons = PAD_B;
                continue;
            }
            if (xg_holding(w, me) >= 0) {   // holding: a pummel, then a throw toward the centre
                if ((u % 30) < 12) f->buttons = (u16)((u % 30) == 0 ? PAD_A : 0);
                else f->sx = mx > 0 ? -127 : 127;
                continue;
            }
            // shots fly level: a shooter or a target on a platform (Battlefield's, above the floor) taps down through it, or the shots
            // pass over or under (2026-12-30: with Smash 4's Mario for Ultimate's, no article hit in the whole match)
            const bool raised = me->posture.pos.y * sm_game_scale(world_assets(w), me->game, w->rules.xg_size) > 12.0F;
            if (mx > 55.0F || mx < -55.0F) f->sx = mx > 0 ? -127 : 127;   // back in
            else if (mode == 2 && raised) f->sy = (s8)((u % 12) < 2 ? -127 : 0);
            else if (mode == 1 && (dx > 9.0F || dx < -9.0F)) f->sx = toward;
            else if (mode == 1 && (dx > 0) != (me->posture.facing > 0)) f->sx = (s8)(toward / 2);
            else if (mode == 1) f->buttons = (u16)((u % 20) == 0 ? PAD_Z : (u % 20) == 1 ? (PAD_Z | PAD_A) : 0);   // grab
            else if (mode == 2 && p == (u / 1800) % 2 && (dx < 30.0F && dx > -30.0F)) f->sx = (s8)(-toward);   // keep a distance
            else if (mode == 2 && (dx > 0) != (me->posture.facing > 0)) f->sx = (s8)(toward / 2);
            else if (mode == 2) f->buttons = (u16)((u % 30) < 2 ? PAD_B : 0);                                // a shot
            else if (dx > 12.0F || dx < -12.0F) f->sx = toward;
            else if (k < 30) f->buttons = (u16)((u & 7) == 0 ? PAD_A : 0);          // jabs
            else if (k < 33) f->cx = toward;                                        // forward smash
            else if (k >= 45 && k < 48) f->sx = (s8)(toward / 2), f->buttons = PAD_A; // forward tilt
            else if (k >= 60 && k < 62) f->buttons = PAD_Z;                         // a grab
            else if ((dx > 0) != (me->posture.facing > 0)) f->sx = (s8)(toward / 3);
            // Ultimate reads a stick through the game's curve (140 a / 127 - 11 bytes, claim ult.input.stick-curve): the script's partial tilts are the bytes it was written for
            if (me->game == SM_GAME_ULTIMATE && f->sx != 0 && f->sx > -120 && f->sx < 120)
                f->sx = (s8)(f->sx > 0 ? ((f->sx + 11) * 127 + 70) / 140 : -(((-f->sx + 11) * 127 + 70) / 140));
        }
        if (!fighting) in[0].sx = 127;   // P1 runs off the right side every stock
        return;
    }
    if (s->st.phase == SESSION_RESULTS && s_results_t >= 0) {
        u32 rt = s->st.timer;
        if (rt == 40) in[1].buttons = PAD_START;
    }
}

static KfWatch s_kf;   // (the kill frames, kf_check.h)

static void step(FSession *s, s32 t, s32 flip)
{
    PadFrame in[SESSION_MAX_PLAYERS];
    memcpy(in, s_in[t], sizeof in);
    if (t == flip)   // a different stick for both players (DI or SDI in hitlag, a move otherwise)
        for (s32 p = 0; p < 2; p++) in[p].sx = (s8)(in[p].sx > 0 ? -127 : 127);
    MatchKey k;
    if (fsession_pending_key(s, &k)) asset_cache_get(&s_cache, &k, true);
    fsession_step(s, in);
}

static int check(bool ok, const char *what)
{
    if (!ok) printf("FAIL: %s\n", what);
    return !ok;
}


int main(int argc, char **argv)
{
    GameDataPaths paths = { { 0 } };
    for (int i = 1; i < argc; i++) (void)gamedata_arg(&paths, argc, argv, &i);
    u32 games = gamedata_open(&paths, GAMEDATA_ALL_GAMES);
    char err[256];
    if (!(games & (1u << MGAME_BRAWL))) {
        printf("SKIP: needs the Brawl disc (the stage)\n");
        return 0;
    }
    if (manifest_load(&s_manifest, SM_SOURCE_DIR "/data/fighters.toml", err, sizeof err)) {
        printf("FAIL: manifest: %s\n", err);
        return 1;
    }
    if (session_content_load(&s_content, &s_manifest, games, err, sizeof err)) {
        printf("FAIL: content: %s\n", err);
        return 1;
    }
    s_content.flags |= SESSION_CONTENT_XG_BAR;   // (the rules' toggles, off the bar by default)
    const SessionContent *c = &s_content;
    static const s32 kP1[] = { MGAME_SSB64, MGAME_MELEE, MGAME_SM4SH }, kP2[] = { MGAME_ULTIMATE, MGAME_SM4SH, MGAME_MELEE };
    for (u32 i = 0; i < 3 && s_g1 < 0; i++)
        if ((c->games & (1u << kP1[i])) && runs(c, session_cell_find_in(c, "fox", kP1[i]), kP1[i])) s_g1 = kP1[i];
    for (u32 i = 0; i < 3 && s_g2 < 0; i++)
        if (kP2[i] != s_g1 && (c->games & (1u << kP2[i])) && runs(c, session_cell_find_in(c, "mario", kP2[i]), kP2[i])) s_g2 = kP2[i];
    for (s32 i = 0; i < c->nstages && s_bf < 0; i++)
        if (c->stages[i].game == MGAME_BRAWL && c->stages[i].ok && !strcmp(match_brawl_stage(c->stages[i].gkind), "BATTLEFIELD")) s_bf = i;
    if (s_g1 < 0 || s_g2 < 0 || s_bf < 0) {
        printf("SKIP: needs two of SSB64 / Melee / Smash 4 / Ultimate besides Brawl (P1 %d, P2 %d, stage %d)\n", (int)s_g1, (int)s_g2,
               (int)s_bf);
        return 0;
    }
    int fails = 0;

    // The rules as pure checks (no session): any two of the five games are hosted; any game's stage takes the others' fighters.
    {
        MenuState m;
        memset(&m, 0, sizeof m);
        m.active[0] = m.active[1] = 1;
        m.stage = (s16)s_bf;
        static const s32 kFive[] = { MGAME_SSB64, MGAME_MELEE, MGAME_BRAWL, MGAME_SM4SH, MGAME_ULTIMATE };
        s32 pairs = 0, hosted = 0;
        for (u32 a = 0; a < 5; a++)
            for (u32 b = 0; b < 5; b++) {
                if (a == b || !(c->games & (1u << kFive[a])) || !(c->games & (1u << kFive[b]))) continue;
                m.game[0] = (u8)kFive[a], m.game[1] = (u8)kFive[b];
                pairs++;
                hosted += !css_mixed(&m, c) && css_host_game(&m, c) == MGAME_BRAWL && css_match_game(&m, c) == MGAME_BRAWL;
            }
        fails += check(pairs > 0 && hosted == pairs, "a pair of the five games isn't hosted on Brawl's Battlefield");
        MatchKey k;
        memset(&k, 0, sizeof k);
        k.nchars = 2, k.games[0] = SM_GAME_SSB64, k.games[1] = SM_GAME_ULTIMATE;
        for (s32 g = SM_GAME_SSB64; g <= SM_GAME_ULTIMATE; g++) {
            k.stage_game = (GameId)g;
            fails += check(match_key_mixed_ok(&k), "one of the five games' stages refuses the others' fighters");
        }
        // No stage restriction by the roster (2026-12-20): a one-game roster is offered every game's playable stage (not the
        // event-only ones), and one on another game's stage is a mix the engine builds (its key passes match_key_mixed_ok).
        s32 missing = 0, foreign = 0;
        for (u32 a = 0; a < 5; a++) {
            if (!(c->games & (1u << kFive[a]))) continue;
            m.game[0] = m.game[1] = (u8)kFive[a];
            m.stage = -1;
            for (s32 i = 0; i < c->nstages; i++) {
                if (!c->stages[i].ok || session_stage_event_only(&c->stages[i])) continue;
                missing += !css_stage_offered(&m, c, i);
                if (c->stages[i].game == kFive[a]) continue;
                foreign++;
                MatchKey fk;
                memset(&fk, 0, sizeof fk);
                fk.nchars = 2, fk.games[0] = fk.games[1] = fsession_sm_game(kFive[a]);
                fk.stage_game = fsession_sm_game(c->stages[i].game);
                missing += !match_key_mixed_ok(&fk);
            }
        }
        fails += check(foreign > 0 && missing == 0, "a one-game roster isn't offered (or can't play) another game's stage");
    }

    asset_cache_init(&s_cache, true);
    FSessionAssets fa = { get_assets, &s_cache };
    size_t n = fsession_state_size();
    for (s32 i = 0; i <= K; i++) s_ring[i] = malloc(n);
    s_a = malloc(n);
    s_b = malloc(n);
    s_content.flags |= SESSION_CONTENT_NO_COUNTDOWN;   // (scripted tick by tick from the match's first)
    kf_watch_init(&s_kf);
    fsession_init(&s_run, c, fa, 777);
    fsession_init(&s_tmp, c, fa, 777);

    int resim_bad = 0, compared_sim = 0, mixed_ticks = 0, mixed_armed = 0, strip_bad = 0,
        strip_games = 0, items = 0, scenes_seen = 0;
    bool back_to_css = false, flipped_checked = false, bound = false, views = false;
    s32 early_start = -1, back_t = -1, kinds[2] = { -1, -1 }, games_of[2] = { -1, -1 };
    MatchDesc desc;
    memset(&desc, 0, sizeof desc);
    MatchRules rules;
    memset(&rules, 0, sizeof rules);
    s32 t = 0;
    for (; t < MAX_TICKS && !back_to_css; t++) {
        fsession_save(&s_run, s_ring[t % (K + 1)]);
        script(&s_run, t, s_in[t]);
        step(&s_run, t, -1);
        s_dl = s_run.dl;
        const FsState *st = &s_run.st;
        const MenuState *m = &st->menus;
        if (st->phase == SESSION_CSS && m->ready[0] && m->ready[1]) {
            if (m->game[0] == s_g1 && m->game[1] == s_g2) {
                if (s_mixed_t < 0) s_mixed_t = t;
                mixed_ticks++;
                mixed_armed += m->css_phase != CSS_SELECT;
                // the strip: several games' stages, all of them hosting mixed matches (Brawl's Battlefield and,
                // since research/crossgame.md §17, Melee's Pokemon Stadium and Poke Floats among them)
                u32 seen = 0;
                for (s32 i = 0; i < c->nstages; i++) {
                    bool on = css_stage_offered(m, c, i);
                    if (on) seen |= 1u << c->stages[i].game;
                    const char *nm = c->stages[i].game == MGAME_MELEE ? match_melee_stage(c->stages[i].gkind) : NULL;
                    bool want = nm && (!strcmp(nm, "pstadium") || !strcmp(nm, "pura"));
                                        strip_bad += want && !on;
                    strip_bad += i == s_bf && !on;
                }
                strip_games = 0;
                for (s32 g = 0; g < MGAME_COUNT; g++) strip_games += (seen >> g) & 1u;
                s_rules_done = !memcmp(m->xg, kXgWant, sizeof kXgWant);
            }
        }
        if (st->phase == SESSION_LOADING && s_start_t < 0) s_start_t = t, desc = st->desc;
        if (s_match_t < 0 && st->phase == SESSION_MATCH) {
            s_match_t = t;
            const World *w = &s_run.sim.world;
            rules = w->rules;
            for (s32 i = 0; i < w->nentities && i < 2; i++) {
                games_of[i] = w->entities[i].game;
                kinds[i] = entity_char(w, &w->entities[i])->kind;
            }
            const MatchAssets *as = world_assets(w);
            const SessionStage *ss = &c->stages[st->desc.stage];
            bound = as && as->stage_game == SM_GAME_BRAWL && ss->game == MGAME_BRAWL && !strcmp(match_brawl_stage(ss->gkind), "BATTLEFIELD");
            // a stage view per other game; SSB64's scaled by its units, larger still under NORMALISED
            views = true;
            for (s32 i = 0; i < 2; i++) {
                const StageView *v = world_view_for(w, (GameId)games_of[i]);
                f32 want = sm_game_scale(as, SM_GAME_BRAWL, w->rules.xg_size) / sm_game_scale(as, (GameId)games_of[i], w->rules.xg_size);
                views &= v != NULL && v->k == want && (games_of[i] != SM_GAME_SSB64 || (v->k > 20.0F && v->k < 30.0F));
            }
        }
        if (st->phase == SESSION_MATCH) {
            const World *w = &s_run.sim.world;
            for (u32 i = 0; i < w->hitlog.n; i++) {
                const HitEvent *ev = &w->hitlog.ev[i];
                if (ev->kind != SM_HEV_HIT || ev->xg < 0 || ev->attacker < 0 || ev->victim < 0 || ev->attacker >= w->nentities ||
                    ev->victim >= w->nentities)
                    continue;
                s32 ga = w->entities[ev->attacker].game, gv = w->entities[ev->victim].game;
                s_x12 += ga == games_of[0] && gv == games_of[1];
                s_x21 += ga == games_of[1] && gv == games_of[0];
            }
            for (s32 i = 0; i < w->nentities; i++) items += w->entities[i].kind == SM_KIND_ITEM;
            // grabs, throws, pummels and articles' hits across the boundary (M7c)
            for (u32 i = 0; i < w->hitlog.n; i++) {
                const HitEvent *ev = &w->hitlog.ev[i];
                const XHit *x = xg_get(w, ev->xg);
                if (ev->kind == SM_HEV_GRAB && ev->attacker >= 0 && ev->victim >= 0 && w->entities[ev->attacker].game != w->entities[ev->victim].game)
                    s_grabs++;
                if (ev->kind == SM_HEV_HIT && x && (x->flags & XHF_ARTICLE) && ev->victim >= 0 && x->game != w->entities[ev->victim].game) s_proj++;
            }
            for (u32 i = 0; i < w->xhits.n; i++) {
                const XHit *x = &w->xhits.h[i];
                if (x->flags & XHF_THROW) s_throws++;
                else if (x->contact == SM_XC_HIT && x->target >= 0 && x->target < w->nentities && xg_held_by(w, &w->entities[x->target]) == x->attacker)
                    s_pummels++;
            }
        }
        if (st->phase == SESSION_RESULTS && s_results_t < 0) s_results_t = t;
        if (st->phase == SESSION_RESULTS) {
            s32 mine = 0;
            for (s32 i = 0; i < s_dl.count; i++)
                if (s_dl.cmd[i].kind == UI_CMD_MODEL && s_dl.cmd[i].id == UI_MODEL_KILL_FRAME) mine++;
            scenes_seen += mine == 1;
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
        // the negative control, once the fight has crossed the boundary
        if (!flipped_checked && st->phase == SESSION_MATCH && s_x12 + s_x21 > 0) {
            flipped_checked = true;
            fsession_load(&s_tmp, s_ring[u0 % (K + 1)]);
            for (s32 u = u0; u <= t; u++) step(&s_tmp, u, u0 + 1);
            fails += check(fsession_checksum(&s_tmp) != fsession_checksum(&s_run) && sim_checksum(&s_tmp.sim) != sim_checksum(&s_run.sim),
                           "negative control: a flipped input did not change the session");
        }
    }
    if (resim_bad) fails++;
    const MatchStats *ms = &s_run.st.stats;
    const char *g1 = session_game_label(s_g1), *g2 = session_game_label(s_g2);
    printf("css: %s + %s locked at %d, %d ticks (%d armed; strip of %d games, %d errors), rules %s, start at %d\n", g1, g2, (int)s_mixed_t,
           mixed_ticks, mixed_armed, strip_games, strip_bad, s_rules_done ? "set" : "NOT SET", (int)s_start_t);
    printf("desc: stage game %u, xg %u/%u/%u/%u; World.rules.xg %u/%u/%u/%u\n", desc.stage_game, desc.xg[0], desc.xg[1], desc.xg[2],
           desc.xg[3], rules.xg_hitlag, rules.xg_ledge_trump, rules.xg_size, rules.xg_grab_priority);
    printf("match at %d: games %d/%d, kinds %d/%d%s%s; cross-game hits: %s on %s %d, %s on %s %d; item entities %d\n", (int)s_match_t,
           (int)games_of[0], (int)games_of[1], (int)kinds[0], (int)kinds[1], bound ? " on Brawl's Battlefield" : "",
           views ? " (stage views ok)" : "", g1, g2, s_x12, g2, g1, s_x21, items);
    printf("across the boundary (M7c): %d grabs, %d throws, %d pummels, %d articles' hits\n", s_grabs, s_throws, s_pummels, s_proj);
    printf("results at %d: places %u/%u, falls %u/%u, sds %u/%u, kos %u/%u, winner P%u; %d ticks with the kill-frame scene; back at %d\n",
           (int)s_results_t, ms->place[0], ms->place[1], ms->falls[0], ms->falls[1], ms->sds[0], ms->sds[1], ms->kos[0], ms->kos[1],
           (unsigned)ms->winner + 1, scenes_seen, (int)back_t);
    fails += check(s_mixed_t >= 0 && mixed_armed > 0 && !strip_bad && strip_games >= 2, "the mix was not armed on the mixed strip");
    fails += check(desc.stage_game == MGAME_BRAWL && !memcmp(desc.xg, kXgWant, sizeof kXgWant), "the descriptor's cross-game rules");
    fails += check(rules.xg_hitlag == SM_XG_HITLAG_LONGER && rules.xg_grab_priority == SM_XG_GRAB_HIT_WINS &&
                       rules.xg_ledge_trump == SM_XG_TRUMP_EXCLUSIVE && rules.xg_size == SM_XG_SIZE_NORMALISED && rules.enabled,
                   "World.rules' cross-game rules");
    s32 k1 = session_cell_entry(c, session_cell_find_in(c, "fox", s_g1), s_g1), k2 = session_cell_entry(c, session_cell_find_in(c, "mario", s_g2), s_g2);
    fails += check(bound && views && games_of[0] == fsession_sm_game(s_g1) && games_of[1] == fsession_sm_game(s_g2) && k1 >= 0 &&
                       kinds[0] == c->roster[k1].kind && k2 >= 0 && kinds[1] == c->roster[k2].kind,
                   "the match is not P1's Fox vs P2's Mario on Brawl's Battlefield with its stage views");
    fails += check(s_x12 > 0 && s_x21 > 0, "hits did not cross the boundary both ways");
    fails += check(items == 0, "an item entity spawned in a mixed match");
    fails += check(s_grabs > 0 && s_throws > 0, "no grab and throw across the boundary");
    fails += check(s_proj > 0, "no article hit across the boundary");
    fails += check(s_results_t >= 0 && ms->place[0] == 1 && ms->place[1] == 0 && ms->winner == 1 && ms->falls[0] == FSESSION_STOCKS &&
                       ms->falls[1] < FSESSION_STOCKS,
                   "results data");
    fails += check(scenes_seen > 0, "no kill-frame scene on the results");
    fails += kf_report(&s_kf);
    fails += check(back_to_css && early_start >= 0 && back_t - s_results_t == 41,
                   "START on the results screen (40 ticks in: back to the select screen on its tick)");
    fails += check(flipped_checked, "the negative control never ran");
    printf(fails ? "FAIL\n" : "ok (%d resims of %d ticks, %d with sim_checksum; state %zu B)\n", t - K + 1, K, compared_sim, n);
    for (s32 i = 0; i <= K; i++) free(s_ring[i]);
    free(s_a);
    free(s_b);
    asset_cache_free(&s_cache);
    gamedata_close();
    return fails != 0;
}
