// bot.c — see bot.h. Not sim code: it produces inputs, like a controller.
#include "bot.h"
#include "sevent.h"

#include <string.h>

#include "ui/results_pool.h"

// The ticks the bot watches the victory screen before its START (what the screens' START tick was until 2026-12-29: tests and tools time
// their checks over the results by it).
#define BOT_RESULTS_WATCH 90u

void bot_init(Bot *b, s32 stream)
{
    memset(b, 0, sizeof *b);
    b->stream = stream;
    b->fighter = "mario";
    b->game = -1;
    b->stage_game = -1;
    b->rounds = 2;
    b->stages[0] = -1; // the content's default stage
    b->nstages = 1;
    b->match_ticks = 600;
    b->costume = -1;
}

// Steer the cursor to a rect's centre; true once inside it.
static bool steer(const MenuState *m, s32 p, UiRect r, PadFrame *out)
{
    f32 tx = r.x + r.w * 0.5F, ty = r.y + r.h * 0.5F;
    f32 dx = tx - m->cursor_x[p], dy = ty - m->cursor_y[p];
    // Full speed when far, a crawl (about 0.75 units a tick) when near: under netplay the view lags
    // the stick by the input delay, and a fast approach would oscillate around the target. The
    // target is the rect's inner part (inset 3, less for a small rect such as a game tab), and the
    // cursor stops within half of it.
    f32 ix = r.w * 0.25F < 3.0F ? r.w * 0.25F : 3.0F, iy = r.h * 0.25F < 3.0F ? r.h * 0.25F : 3.0F;
    UiRect inner = { r.x + ix, r.y + iy, r.w - 2.0F * ix, r.h - 2.0F * iy };
    f32 nx = inner.w * 0.25F < 2.0F ? inner.w * 0.25F : 2.0F, ny = inner.h * 0.25F < 2.0F ? inner.h * 0.25F : 2.0F;
    // Within 4 units a slower crawl still (about 0.35 units a tick): a select screen with many cells has small
    // game tabs (6 games over a small hexagon: 2.4 units of inner rect), which the view's lag made the 0.75 crawl
    // overshoot back and forth forever.
    s32 sx = dx > 16.0F ? 127 : dx < -16.0F ? -127 : dx > 4.0F ? 55 : dx < -4.0F ? -55 : dx > nx ? 40 : dx < -nx ? -40 : 0;
    s32 sy = dy > 16.0F ? -127 : dy < -16.0F ? 127 : dy > 4.0F ? -55 : dy < -4.0F ? 55 : dy > ny ? -40 : dy < -ny ? 40 : 0; // UI +y is down
    out->sx = (s8)sx;
    out->sy = (s8)sy;
    return ui_hit(inner, m->cursor_x[p], m->cursor_y[p]);
}

// The in-match pattern, per stream and match tick: walks, dashes, jumps, drops (SSB64: C-up jumps,
// L shields, in either of its layouts). A Melee or Brawl fighter jumps with X and also attacks, grabs and shields, so the hit
// aspect runs under rollback too.
static void movement(s32 stream, s32 game, u64 t, PadFrame *f)
{
    u64 phase = t / (u64)(7 + stream * 4) + (u64)stream;
    f->sx = (s8)(phase % 4 == 0 ? 127 : phase % 4 == 1 ? -127 : phase % 4 == 2 ? 50 : 0);
    f->sy = (s8)(phase % 9 == 5 ? -127 : 0);
    if (game == MGAME_SSB64) {
        f->buttons = (u16)((phase % 5 == 2 ? PAD_CUP : 0) | (phase % 11 == 3 ? PAD_L : 0));
        return;
    }
    bool edge = (t & 1u) == 0;
    f->buttons = (u16)((phase % 5 == 2 ? PAD_X : 0) | (phase % 7 == 4 && edge ? PAD_A : 0) | (phase % 13 == 6 ? PAD_Z : 0));
    if (phase % 17 == 9) f->r = 200, f->buttons |= PAD_R;
    if (phase % 19 == 11) f->cx = (s8)(stream & 1 ? -127 : 127);
}

// The fight pattern (Bot.fight): walk at the nearest other player in play, and within reach, jab,
// tilt, smash, grab and shield in a 90-tick cycle; recover toward the stage's middle when off it.
// False when there is nobody to fight (the fixed pattern then plays).
// A fighter's position in canonical units (a mixed match: each game's own units times its scale).
static Vec2 canon(const World *w, const Entity *e)
{
    f32 k = sm_game_scale(world_assets(w), e->game, w->rules.xg_size);
    return (Vec2){ e->posture.pos.x * k, e->posture.pos.y * k };
}

static bool fight(const Bot *b, const World *w, u64 t, PadFrame *f)
{
    const Entity *me = NULL, *them = NULL;
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *e = &w->entities[i];
        if (e->kind != SM_KIND_FIGHTER || !fsession_player_entity(w, e)) continue;
        if (e->fighter.port == b->stream) me = e;
    }
    if (!me) return false;
    f32 best = 1e30F;
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *e = &w->entities[i];
        if (e->kind != SM_KIND_FIGHTER || !fsession_player_entity(w, e) || e->fighter.port == b->stream) continue;
        f32 d = canon(w, e).x - canon(w, me).x;
        d = d < 0.0F ? -d : d;
        if (d < best) best = d, them = e;
    }
    if (!them) return false;
    // (canonical units: a mixed match's fighters and stage each have their own game's)
    Vec2 mp = canon(w, me), tp = canon(w, them);
    f32 dx = tp.x - mp.x, dy = tp.y - mp.y;
    s8 toward = dx > 0.0F ? 127 : -127;
    const Stage *st = world_stage(w);
    const MatchAssets *as = world_assets(w);
    f32 ss = as->stage_game ? sm_game_scale(as, as->stage_game, w->rules.xg_size) : 1.0F;
    f32 edge = st ? (st->bounds.right - st->bounds.left) * 0.5F * ss - 10.0F : 60.0F;
    f32 mid = st ? (st->bounds.right + st->bounds.left) * 0.5F * ss : 0.0F;
    if (mp.x > mid + edge || mp.x < mid - edge) { // off (or near) the edge: back in
        f->sx = mp.x > mid ? -127 : 127;
        if (me->situation == SM_AIR && mp.y < 0.0F && (t % 20u) == 0) f->buttons = PAD_X;
        if (me->situation == SM_AIR && mp.y < -20.0F && (t % 40u) == 10) f->buttons = PAD_B, f->sy = 127;
        return true;
    }
    u64 k = (t + (u64)b->stream * 45u) % 90u;
    bool edge_t = (t & 1u) == 0;
    f32 adx = dx < 0.0F ? -dx : dx;
    // with specials (M7c): one tick in three hundred-tick stretches keeps a distance and shoots (neutral specials)
    if (b->specials && ((t / 200u) % 3u) == 2u && dy < 10.0F && dy > -10.0F) {
        if (adx < 25.0F) f->sx = (s8)(-toward);                                        // back off
        else if ((dx > 0.0F) != (me->posture.facing > 0)) f->sx = (s8)(toward / 3);    // face them
        else if ((t % 25u) < 2u) f->buttons = PAD_B;                                   // a shot
        return true;
    }
    if (adx > 14.0F || dy > 25.0F || dy < -25.0F) {
        // with specials too (a mixed match's projectiles, M7c): from a distance, facing them, a neutral special
        // now and then instead of walking in
        if (b->specials && adx < 60.0F && dy < 10.0F && dy > -10.0F && (t % 100u) < 2u && (dx > 0.0F) == (me->posture.facing > 0)) {
            f->buttons = PAD_B;
            return true;
        }
        // on another floor (a platform) near them, standing: drop through (a tap down) or jump up to it
        if (adx < 30.0F && dy < -25.0F && me->situation == SM_GROUND && them->situation == SM_GROUND) {
            if ((t % 16u) < 2u) f->sy = -127;
            return true;
        }
        if (adx < 30.0F && dy > 25.0F && me->situation == SM_GROUND && them->situation == SM_GROUND && (t % 30u) < 2u) f->buttons = PAD_X;
        f->sx = toward;
        return true;
    }
    if (k < 30) f->buttons = (u16)(edge_t && k % 6 == 0 ? PAD_A : 0);        // jabs
    else if (k < 33) f->cx = toward;                                           // forward smash
    else if (k >= 45 && k < 48) f->sx = (s8)(toward / 2), f->buttons = PAD_A;  // forward tilt
    else if (k >= 60 && k < 62) f->buttons = PAD_Z;                            // grab
    else if (k >= 70 && k < 85) f->r = 200, f->buttons = PAD_R;                // shield
    else if ((dx > 0.0F) != (me->posture.facing > 0)) f->sx = (s8)(toward / 3); // face them
    return true;
}

// Special moves, in a 240-tick cycle over the movement pattern. Each part starts after a stretch of
// standing still, so the fighter has landed and can act when the press comes (a special starts on
// the press, not on a held button): neutral B taps (Fox's and Falco's lasers, Sheik's quick
// needles), a held B let go (Sheik's full charge thrown), and for Fox and Falco a down B held a
// moment (the reflector, which turns the other's shots). Melee and SSB64 (whose Fox has both; its
// other fighters' specials aren't implemented yet, so they stand). True if it set the pad.
static bool specials(const Bot *b, u64 t, PadFrame *f)
{
    u64 k = (t + (u64)b->stream * 97u) % 240u;
    // down B held a moment: Fox's and Falco's reflector, the form swaps (Zelda and Sheik, the Pokemon
    // Trainer's Pokemon, Pyra and Mythra: ARCHITECTURE §2.9)
    static const char *const kDownB[] = { "fox", "falco", "zelda", "sheik", "pokemon_trainer", "squirtle", "ivysaur", "charizard", "pyra", "mythra" };
    bool reflector = false;
    for (u32 i = 0; b->fighter && i < SM_ARRAY_COUNT(kDownB); i++) reflector |= !strcmp(b->fighter, kDownB[i]);
    if (k >= 40 && k < 60) return true;                                   // stand
    if (k >= 60 && k < 120) {
        f->buttons = (u16)(k % 4 == 0 ? PAD_B : 0);
        return true;
    }
    if (k >= 120 && k < 130) return true;                                 // stand
    if (k >= 130 && k < 200) {
        f->buttons = PAD_B;
        return true;
    }
    if (reflector && k >= 200 && k < 230) {
        if (k >= 210) f->buttons = PAD_B, f->sy = (s8)(k == 210 ? -127 : 0);
        return true;
    }
    return false;
}

// A menu press, at most one per BOT_MENU_GAP frames (then released: every press is an edge).
#define BOT_MENU_GAP 20
static bool menu_press(Bot *b)
{
    if (b->menu_next && b->frame < b->menu_next) return false;
    b->menu_next = b->frame + BOT_MENU_GAP;
    return true;
}

// A popup (party.c): the chooser previews once (X) when asked, moves the cursor to its option (an edge a
// move, spaced like every menu press) and locks it with A; with popup_pick -1 it lets the timer choose.
static void popup(Bot *b, const FSession *fs, PadFrame *f)
{
    const PartyState *pa = &fs->st.party;
    if (pa->chooser != b->stream || pa->locked || b->popup_pick < 0) return;
    if (pa->timer + PARTY_GRACE_TICKS + 10 > PARTY_POPUP_TICKS) return;   // (its first ticks take no input)
    s32 want = pa->nopt ? b->popup_pick % pa->nopt : 0;
    if (b->popup_preview && pa->preview == 0) {
        if (menu_press(b)) f->buttons = PAD_X;
        return;
    }
    if (pa->cursor != want) {
        if (menu_press(b)) f->buttons = PAD_DDOWN;
        return;
    }
    if (menu_press(b)) f->buttons = PAD_A;
}

s32 bot_stage_index(const SessionContent *c, s32 game, s32 n)
{
    for (s32 i = 0, k = 0; i < c->nstages; i++)
        if (c->stages[i].game == game && k++ == n) return i;
    return -1;
}

bool bot_done(const Bot *b, const FSession *fs)
{
    return b->rounds > 0 && fs->st.match_count >= (u32)b->rounds && fs->st.phase == SESSION_CSS;
}

PadFrame bot_pad(Bot *b, const FSession *fs)
{
    PadFrame f;
    memset(&f, 0, sizeof f);
    b->frame++;
    bool edge = (b->frame & 1u) == 0; // press on even frames, release on odd: every press is an edge
    const MenuState *m = &fs->st.menus;
    const SessionContent *c = fs->content;
    s32 p = b->stream;
    if (p < 0 || p >= SESSION_MAX_PLAYERS || bot_done(b, fs)) return f;
    switch (fs->st.phase) {
    case SESSION_CSS: {
        // Menu presses are spaced (menu_press): under netplay the view lags a press by the input
        // delay and the round trip, and a repeated join A would land after the join and lock
        // whatever cell the cursor rests on.
        if (!m->active[p] || css_is_cpu(m, p)) {   // (a CPU on its port: A takes the port over)
            if (menu_press(b)) f.buttons = PAD_A;
            break;
        }
        const s32 sq = b->nseq > 0 ? (s32)(fs->st.match_count % (u32)b->nseq) : -1;   // (a sequence: this match's entry)
        const s32 bg = sq >= 0 ? b->seq_game[sq] : b->game;
        const char *const bf = sq >= 0 ? b->seq_fighter[sq] : b->fighter;
        s32 game = bg >= 0 && (c->games & (1u << bg)) ? bg : c->default_game;
        // CPU players to set (Bot.cpus): a token in hand is placed on cpu_fighter first; then A on the next port's CPU tag
        if (m->carry[p] >= 0 && css_is_cpu(m, m->carry[p])) {
            s32 q = m->carry[p];
            const char *id = b->cpu_fighter ? b->cpu_fighter : bf ? bf : "mario";
            s32 cc = session_cell_find_in(c, id, game);
            if (cc < 0) cc = session_cell_find(c, id);
            if (cc < 0) cc = 0;
            bool on = steer(m, p, css_cell_aim(m, c, q, cc), &f) && m->pick[q] == cc && (m->hover >> q & 1u);
            if (on && menu_press(b)) f.buttons = PAD_A;
            break;
        }
        bool adding = false;
        for (s32 q = 0; q < SESSION_MAX_PLAYERS && !adding; q++) {
            if (!(b->cpus >> q & 1u) || (b->cpus_added >> q & 1u) || q == p) continue;
            if (m->active[q]) {   // a CPU there now (or a human holds the port): done
                b->cpus_added |= (u8)(1u << q);
                continue;
            }
            if (steer(m, p, css_cpu_toggle_rect(m, c, q), &f) && menu_press(b)) f.buttons = PAD_A;
            adding = true;
        }
        if (adding) break;
        // the fighter's cell in that game (the slices layout: its game's slice; merged: its one cell)
        s32 cell = session_cell_find_in(c, bf ? bf : "mario", game);
        if (cell < 0) cell = session_cell_find(c, bf ? bf : "mario");
        if (cell < 0) cell = 0;
        // A lock on the wrong fighter or game (a stray press) is undone first.
        if (m->ready[p] && (m->game[p] != game || m->pick[p] != cell)) {
            if (menu_press(b)) f.buttons = PAD_B;
            break;
        }
        // The game picker first (a tab click is idempotent, so a lagging view can't overshoot). The slices
        // layout has none: hovering the cell picks its game.
        if (m->game[p] != game && !session_css_slices(c)) {
            if (steer(m, p, css_game_tab_rect(m, c, p, game), &f) && menu_press(b)) f.buttons = PAD_A;
            break;
        }
        if (!m->ready[p]) {
            bool on = steer(m, p, css_cell_aim(m, c, p, cell), &f) && m->pick[p] == cell && (m->hover >> p & 1u);
            // a costume asked for: X on the hovered fighter until it shows (FRONTEND §3.15)
            s32 e = session_cell_entry(c, cell, game);
            if (on && b->costume >= 0 && e >= 0 && b->costume < c->roster[e].ncostumes &&
                (css_costume_index(m, p) != b->costume || css_costume_themed(m, p))) {   // (an official costume: not the theme's)
                if (menu_press(b)) f.buttons = PAD_X;
                break;
            }
            if (on && b->frame >= b->hover_until && menu_press(b)) f.buttons = PAD_A;
            break;
        }
        if (p != 0) break;
        if (b->wait_room)   // (a CPU on a present stream's port: that player has yet to take it over)
            for (s32 q = 0; q < SESSION_MAX_PLAYERS; q++)
                if (((fs->st.room.present >> q) & 1u) && (!(m->active[q] && m->ready[q]) || css_is_cpu(m, q))) return f;
        if (m->css_phase == CSS_READY && menu_press(b)) f.buttons = PAD_START;
        break;
    }
    case SESSION_STAGE: {
        // The picker (drawn by the session) picks its round's stage; the others watch.
        const PartyState *pa = &fs->st.party;
        if (pa->popup != PARTY_POPUP_NONE) {
            popup(b, fs, &f);
            break;
        }
        if (!m->active[p] || fsession_barrier_waiting(fs) || pa->picker != p) break;
        s32 round = (s32)fs->st.match_count, mg = css_match_game(m, c);
        s32 sg = b->stage_game >= 0 && b->stage_game < MGAME_COUNT && (c->games & (1u << b->stage_game)) ? b->stage_game : mg;
        s32 want = bot_stage_index(c, sg, b->nstages > 0 ? b->stages[round % b->nstages] : -1);
        if (want < 0 || !c->stages[want].ok) want = c->default_stage[sg];
        if (!css_stage_offered(m, c, want)) want = fs->st.stagesel.pick[p];   // not offered (a mix: not a mixed stage)
        UiRect r = stagesel_cell_rect(&fs->st, c, want);
        if (r.w <= 0.0F) { // on another page or tab: the arrow toward it (on no tile at all, the tabs: the Random tile)
            s32 pg = stagesel_page_of(&fs->st, c, want);
            r = pg < 0 && !(c->flags & SESSION_CONTENT_SSS_CLASSIC) ? stagesel_random_rect(&fs->st, c)
                                                                    : stagesel_arrow_rect(&fs->st, c, pg >= 0 && pg < (s32)pa->page ? -1 : 1);
        }
        if (!steer(m, p, r, &f)) {
            b->stage_on = 0;
        } else {
            if (!b->stage_on) b->stage_on = b->frame;
            if (b->frame >= b->stage_on + b->stage_rest && menu_press(b)) f.buttons = PAD_A;
        }
        break;
    }
    case SESSION_EVENT:   // a special event's screen: the first player's bot ends it a little after it can be
        if (p == 0 && !fsession_barrier_waiting(fs) && fs->st.timer > SEVENT_LEAD + SEVENT_READ_AT + 40u && menu_press(b)) f.buttons = PAD_A;
        break;
    case SESSION_LOADING: b->start_sent = 0, b->stage_on = 0; break;
    case SESSION_RESULTS: // the next theme's popup, then START a moment in
        if (fs->st.party.popup != PARTY_POPUP_NONE) {
            popup(b, fs, &f);
            break;
        }
        // (a person watching the screen a moment: START is taken from its first tick, ResultsScreen.start_tick, but the bot waits BOT_RESULTS_WATCH)
        if (p == 0 && fs->st.timer >= results_pool_screen(&fs->st)->start_tick && fs->st.timer >= BOT_RESULTS_WATCH && edge) f.buttons = PAD_START;
        break;
    case SESSION_MATCH: {
        u64 t = fs->st.tick - fs->st.phase_tick;
        if (p == 0 && b->match_ticks && t >= b->match_ticks) {
            // One START, then Z once the pause shows (the view lags the press by the input delay);
            // a second START would unpause.
            if (m->paused) {
                if (edge) f.buttons = PAD_Z;
            } else if (!b->start_sent || b->frame - b->start_sent > 30) {
                f.buttons = PAD_START;
                b->start_sent = b->frame;
            }
            break;
        }
        b->start_sent = 0;
        const World *w = &fs->sim.world;
        s32 items = 0;
        for (s32 i = 0; i < w->nentities; i++) items += w->entities[i].kind == SM_KIND_ARTICLE;
        if (items > b->items_seen) b->items_seen = items;
        if (m->paused) break;
        s32 game = fsession_player_game(fs, p);
        bool sp = b->specials && (game == MGAME_MELEE || game == MGAME_SSB64 || game == MGAME_BRAWL ||
                                  game == MGAME_SM4SH || game == MGAME_ULTIMATE);   // (Smash 4's run on its MSC)
        // (SSB64 keeps its pattern in its own matches; in a mixed one it fights too)
        if (b->fight && (game != MGAME_SSB64 || match_assets_mixed(world_assets(w))) && fight(b, w, t, &f)) break;
        if (!(sp && specials(b, t, &f))) movement(p, game, t, &f);
        break;
    }
    }
    return f;
}
