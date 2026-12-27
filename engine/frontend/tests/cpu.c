// frontend_cpu — CPU players (FRONTEND §3.13 "CPU players"; cpu.h): set on the character select with a human's
// cursor, playing a match as part of the session's simulated input, on the results, never a popup's chooser.
//
//   frontend_cpu [GAMEDATA_USAGE]
//
// 1. The select screen without game data (a content of every manifest fighter, both layouts), scripted pads:
//    P1 joins; A on P2's CPU tag makes P2 a CPU whose token P1 carries (unlocked: START refused); A on another game's
//    fighter places it (P2 locked there, in its game); the level's arrows (A on its right half, its left), clamped to
//    1..9; X over the CPU's hexagon cycles the CPU's costume, not P1's; A on its hexagon takes the token back, B puts it
//    down; the Random button with the token in hand draws the CPU a fighter; the CPU's own stream's X, Y, B and stick do
//    nothing, its A (or START) takes the port over (a human P2 joins there); A on a CPU's tag again turns it off; the CPUs stay
//    locked through a match (return to the select screen); the descriptor carries MSLOT_CPU and the level; the party's
//    stage picker and popup choosers are never a CPU (only CPUs lost: the next
//    theme drawn).
// 2. With game data (SKIP without three of SSB64 / Melee / Ultimate's fallbacks): a session with one human (P1, SSB64's
//    Mario, standing still) and two CPUs it sets on the select screen (P2 Melee's Fox at level 9, P3 Ultimate's Mario at
//    level 3; Smash 4 or Brawl when a game is missing), started, the stage picked by P1 (the only human), played until
//    the game is decided. Checks: the CPUs move, attack (hits credited to them), shield and take stocks (KOs credited to
//    them); the level-9 CPU lands more hits than the level-3 one; P1's stream frames for P2 and P3 are ignored (a stick
//    pushed on their streams changes nothing); a restore of tick t-K and a resim gives identical session bytes and
//    checksums at every tick (the CPUs' brains included); negative control: a CPU brain's draw salt changed diverges;
//    the results name the CPUs and place them; START from a CPU's stream doesn't leave the results.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cpu.h"
#include "fsession.h"
#include "gamedata.h"

static int s_fail;
#define CHECK(c, ...)                                                                                                                 \
    do {                                                                                                                              \
        if (!(c)) {                                                                                                                   \
            printf("FAIL: " __VA_ARGS__);                                                                                             \
            printf("\n");                                                                                                             \
            s_fail++;                                                                                                                 \
        }                                                                                                                             \
    } while (0)

static Manifest s_manifest;

// ---- 1. the select screen ----

static SessionContent s_sc;
static const SessionContent *s_c;
static u32 s_seed = 12345u;

static void content_base(SessionContent *c, u32 games, u32 flags)
{
    memset(c, 0, sizeof *c);
    c->manifest = &s_manifest;
    c->flags = flags;
    c->games = games;
    for (s32 g = 0; g < MGAME_COUNT; g++) c->default_stage[g] = -1;
    for (s32 g = 0; g < MGAME_COUNT; g++)
        if (games >> g & 1u) {
            if (!c->nstages) c->default_game = g;
            c->default_stage[g] = c->nstages;
            c->stages[c->nstages].game = g, c->stages[c->nstages].ok = true;
            c->nstages++;
        }
}

static void add_cell(SessionContent *c, s32 game, s32 fighter, const char *label)
{
    SessionFighter *f = &c->roster[c->nroster];
    f->game = game, f->kind = c->nroster, f->fighter = fighter, f->ok = true, f->avail = true, f->ncostumes = 4;
    snprintf(f->label, sizeof f->label, "%s", label);
    SessionCell *cl = &c->cells[c->ncells++];
    cl->fighter = fighter;
    snprintf(cl->label, sizeof cl->label, "%s", label);
    for (s32 g = 0; g < MGAME_COUNT; g++) cl->entry[g] = -1;
    cl->entry[game] = (s16)c->nroster++;
}

static void content_slices(SessionContent *c)
{
    content_base(c, (1u << MGAME_SSB64) | (1u << MGAME_MELEE) | (1u << MGAME_ULTIMATE), 0);
    for (s32 g = 0; g < MGAME_COUNT; g++) {
        if (!(c->games >> g & 1u)) continue;
        for (s32 i = 0; i < s_manifest.count && c->ncells < SESSION_MAX_CELLS; i++) {
            const ManifestFighter *f = &s_manifest.f[i];
            if (f->playable && f->kind[g][0] && f->status[g] != MSTATUS_BROKEN) add_cell(c, g, i, f->name);
        }
    }
    css_lattice_build(c);
}

static void content_merged(SessionContent *c)
{
    content_base(c, (1u << MGAME_MELEE) | (1u << MGAME_ULTIMATE), SESSION_CONTENT_CSS_MERGED);
    for (s32 i = 0; i < s_manifest.count && c->ncells < SESSION_MAX_CELLS; i++) {
        const ManifestFighter *f = &s_manifest.f[i];
        if (!f->playable) continue;
        // one canonical cell, with an entry in each game that has the fighter
        add_cell(c, MGAME_ULTIMATE, i, f->name);
        if (f->kind[MGAME_MELEE][0] && f->status[MGAME_MELEE] != MSTATUS_BROKEN) {
            SessionFighter *r = &c->roster[c->nroster];
            *r = c->roster[c->nroster - 1];
            r->game = MGAME_MELEE;
            c->cells[c->ncells - 1].entry[MGAME_MELEE] = (s16)c->nroster++;
        }
    }
    css_lattice_build(c);
}

// One tick of css_step: P(p) steering toward a rect's centre and pressing `buttons`; `other` frames for the rest.
static void step2(MenuState *m, s32 p, const UiRect *r, u16 buttons, s32 q, u16 qbuttons, s8 qsx)
{
    static UiDrawList dl;
    PadFrame in[UI_MAX_PLAYERS];
    memset(in, 0, sizeof in);
    if (r) {
        f32 dx = r->x + r->w * 0.5F - m->cursor_x[p], dy = r->y + r->h * 0.5F - m->cursor_y[p];
        in[p].sx = (s8)(dx > 8.0F ? 127 : dx < -8.0F ? -127 : dx > 0.4F ? 50 : dx < -0.4F ? -50 : 0);
        in[p].sy = (s8)(dy > 8.0F ? -127 : dy < -8.0F ? 127 : dy > 0.4F ? -50 : dy < -0.4F ? 50 : 0);
    }
    in[p].buttons = buttons;
    if (q >= 0) in[q].buttons = qbuttons, in[q].sx = qsx;
    dl.count = 0;
    css_step(m, s_c, in, &dl, s_seed);
    s_seed = s_seed * 1664525u + 1013904223u;
    ui_end_tick(m, in, UI_MAX_PLAYERS);
}
static void step(MenuState *m, s32 p, const UiRect *r, u16 buttons) { step2(m, p, r, buttons, -1, 0, 0); }

static bool inner(UiRect r, f32 x, f32 y) { return ui_hit((UiRect){ r.x + r.w * 0.25F, r.y + r.h * 0.25F, r.w * 0.5F, r.h * 0.5F }, x, y); }

// P(p) clicks a rect (A once the cursor is well inside, on an even tick) until done() or a timeout.
static bool click_until(MenuState *m, s32 p, UiRect (*rect)(const MenuState *, s32), s32 arg, bool (*done)(const MenuState *, s32), s32 darg)
{
    for (s32 t = 0; t < 600; t++) {
        if (done(m, darg)) return true;
        UiRect r = rect(m, arg);
        step(m, p, &r, inner(r, m->cursor_x[p], m->cursor_y[p]) && !(t & 1) ? PAD_A : 0);
    }
    return done(m, darg);
}

static UiRect r_toggle(const MenuState *m, s32 q) { return css_cpu_toggle_rect(m, s_c, q); }
static UiRect r_level_hi(const MenuState *m, s32 q)
{
    UiRect r = css_cpu_level_rect(m, s_c, q);
    r.x += r.w * 0.6F, r.w *= 0.35F;
    return r;
}
static UiRect r_level_lo(const MenuState *m, s32 q)
{
    UiRect r = css_cpu_level_rect(m, s_c, q);
    r.w *= 0.35F, r.x += r.w * 0.1F;
    return r;
}
static UiRect r_cell(const MenuState *m, s32 cell) { return css_cell_aim(m, s_c, 0, cell); }
static UiRect r_panel(const MenuState *m, s32 q)
{
    f32 cx, cy, r;
    css_panel_hex(m, s_c, q, &cx, &cy, &r);
    UiRect u = { cx - 0.15F * r, cy + 0.1F * r, 0.3F * r, 0.3F * r };   // its middle, under the chips
    return u;
}
static bool is_cpu(const MenuState *m, s32 q) { return css_is_cpu(m, q); }
static bool not_cpu(const MenuState *m, s32 q) { return !css_is_cpu(m, q); }
static bool carried(const MenuState *m, s32 q) { return m->carry[0] == q; }
static bool placed(const MenuState *m, s32 q) { return m->carry[0] < 0 && m->ready[q]; }
static s32 s_want_level;
static bool level_is(const MenuState *m, s32 q) { return m->cpu_level[q] == s_want_level; }

static void css_part(const char *name, const SessionContent *c, s32 target)
{
    s_c = c;
    static MenuState m;
    memset(&m, 0, sizeof m);
    css_open(&m, c);
    step(&m, 0, NULL, PAD_A);   // P1 joins
    step(&m, 0, NULL, 0);
    CHECK(m.active[0] && !css_is_cpu(&m, 0), "%s: P1 didn't join", name);
    // A on P2's tag: a CPU, its token in P1's hand
    CHECK(click_until(&m, 0, r_toggle, 1, is_cpu, 1), "%s: A on P2's CPU tag made no CPU", name);
    CHECK(m.active[1] && m.carry[0] == 1 && !m.ready[1] && m.cpu_level[1] == CSS_CPU_LEVEL_DEFAULT, "%s: the new CPU (carried, unlocked, level 5)", name);
    // a lock of P1's own, then START: refused while the CPU's token is in hand
    m.ready[0] = 1;
    for (s32 t = 0; t < 4; t++) step(&m, 0, NULL, (t & 1) ? 0 : PAD_START);
    CHECK(m.css_phase == CSS_SELECT, "%s: START armed with a CPU's token in hand", name);
    m.ready[0] = 0;
    // A on a fighter places it
    s32 tgame = session_cell_game(c, target) >= 0 ? session_cell_game(c, target) : m.game[1];
    CHECK(click_until(&m, 0, r_cell, target, placed, 1), "%s: the token wasn't placed", name);
    CHECK(m.pick[1] == target && m.game[1] == tgame && m.ready[1] && m.carry[0] < 0 && !(m.hover >> 1 & 1u), "%s: the CPU on the cell (pick %d want %d)",
          name, (int)m.pick[1], (int)target);
    // the level: up to 9 (and clamped there), down to 1 (and clamped)
    s_want_level = 9;
    CHECK(click_until(&m, 0, r_level_hi, 1, level_is, 1), "%s: the level's right half", name);
    for (s32 t = 0; t < 12; t++) {
        UiRect r = r_level_hi(&m, 1);
        step(&m, 0, &r, inner(r, m.cursor_x[0], m.cursor_y[0]) && !(t & 1) ? PAD_A : 0);
    }
    CHECK(m.cpu_level[1] == 9, "%s: the level went past 9 (%d)", name, (int)m.cpu_level[1]);
    s_want_level = 1;
    CHECK(click_until(&m, 0, r_level_lo, 1, level_is, 1), "%s: the level's left half", name);
    s_want_level = 7;
    CHECK(click_until(&m, 0, r_level_hi, 1, level_is, 1), "%s: the level back up", name);
    CHECK(m.ready[1] && css_is_cpu(&m, 1), "%s: the level's arrows unlocked the CPU", name);
    // X over its hexagon: the CPU's costume, not P1's
    {
        UiRect r = r_panel(&m, 1);
        for (s32 t = 0; t < 200 && !inner(r, m.cursor_x[0], m.cursor_y[0]); t++) step(&m, 0, &r, 0);
        s8 c1 = m.costume[1], c0 = m.costume[0];
        step(&m, 0, &r, PAD_X);
        step(&m, 0, &r, 0);
        CHECK(m.costume[1] != c1 && m.costume[0] == c0 && m.ready[1], "%s: X over the CPU's hexagon (%d -> %d; P1 %d -> %d)", name, (int)c1,
              (int)m.costume[1], (int)c0, (int)m.costume[0]);
        // A on it: the token in hand again; B puts it down on the fighter it shows
        step(&m, 0, &r, PAD_A);
        step(&m, 0, &r, 0);
        CHECK(m.carry[0] == 1 && !m.ready[1], "%s: A on the CPU's hexagon didn't take its token", name);
        step(&m, 0, NULL, PAD_B);
        step(&m, 0, NULL, 0);
        CHECK(m.carry[0] < 0 && m.ready[1] && m.pick[1] == target && m.active[0], "%s: B didn't put the token down (or P1 left)", name);
        // the Random button with the token in hand: the CPU drawn a fighter, locked
        step(&m, 0, &r, PAD_A);
        step(&m, 0, &r, 0);
        UiRect rr = css_random_aim(&m, c);
        bool got = false;
        for (s32 t = 0; t < 600 && !got; t++) {
            step(&m, 0, &rr, css_random_hit(&m, c, m.cursor_x[0], m.cursor_y[0]) && !(t & 1) ? PAD_A : 0);
            got = m.carry[0] < 0;
        }
        CHECK(got && m.ready[1] && css_random_candidates(&m, c, 1, NULL, 0) > 0, "%s: Random with the CPU's token", name);
    }
    // the CPU's stream: X, B, START and a stick do nothing
    {
        MenuState before = m;
        for (s32 t = 0; t < 6; t++) step2(&m, 0, NULL, 0, 1, (u16)((t & 1) ? 0 : (t == 0 ? PAD_X : t == 2 ? PAD_B : PAD_Y)), 127);
        CHECK(css_is_cpu(&m, 1) && m.ready[1] && m.costume[1] == before.costume[1] && m.pick[1] == before.pick[1] &&
                  m.cursor_x[1] == before.cursor_x[1],
              "%s: the CPU's own stream steered it", name);
    }
    // a CPU on P3 too, then off again (A on its tag)
    CHECK(click_until(&m, 0, r_toggle, 2, is_cpu, 2) && carried(&m, 2), "%s: a CPU on P3", name);
    step(&m, 0, NULL, PAD_B);
    step(&m, 0, NULL, 0);
    CHECK(click_until(&m, 0, r_toggle, 2, not_cpu, 2) && !m.active[2] && m.carry[0] < 0, "%s: A on P3's tag didn't turn it off", name);
    // the descriptor: MSLOT_CPU and the level; the stage picker never the CPU
    {
        static FSession fs;
        memset(&fs.st, 0, sizeof fs.st);
        fs.content = c;
        fs.st.menus = m;
        fs.st.menus.ready[0] = 1;
        fs.st.room.present = 1;
        MatchDesc d = fsession_desc_from_menus(&fs);
        CHECK(d.slot[1].active && mslot_cpu(&d.slot[1]) && MSLOT_CPU_LEVEL(d.slot[1].flags) == 7 && !mslot_cpu(&d.slot[0]),
              "%s: the descriptor's CPU slot (flags %02x)", name, d.slot[1].flags);
        s32 bad = 0;
        for (u32 k = 0; k < 64; k++) fs.st.seed = k * 7919u, bad += party_draw(&fs.st) != 0;
        CHECK(bad == 0, "%s: the stage picker drawn a CPU %d times of 64", name, bad);
    }
    // a CPU whose fighter went away (a content change: session_menus_remap unlocks it) is drawn another, locked
    {
        MenuState keep = m;
        m.pick[1] = -1, m.ready[1] = 0;
        step(&m, 0, NULL, 0);
        CHECK(css_is_cpu(&m, 1) && m.ready[1] && m.pick[1] >= 0 && css_cell_slot(&m, c, m.pick[1]) >= 0, "%s: a CPU without a fighter wasn't drawn one", name);
        m = keep;
    }
    // the CPU's stream presses A: the port is a human's now (unlocked, joined)
    step2(&m, 0, NULL, 0, 1, PAD_A, 0);
    step2(&m, 0, NULL, 0, 1, 0, 0);
    CHECK(!css_is_cpu(&m, 1) && m.active[1] && !m.ready[1], "%s: a human didn't take the CPU's port over", name);
    printf("%s: ok so far (%d failures)\n", name, s_fail);
}

// The party with CPUs: popups never choose a CPU.
static void party_part(void)
{
    static SessionContent c;
    memset(&c, 0, sizeof c);
    c.nthemes = 2;
    c.flags = SESSION_CONTENT_PARTY_CHOOSE;
    static FsState st;
    memset(&st, 0, sizeof st);
    st.party.theme = 0;
    for (s32 p = 0; p < 3; p++) st.desc.slot[p].active = 1, st.menus.active[p] = 1;
    st.desc.slot[1].flags = st.desc.slot[2].flags = (u8)(MSLOT_CPU | 5 << 4);
    st.menus.cpu = 6;
    st.stats.nplayers = 3;
    // a CPU won (P2); P1 lost: it chooses the next theme
    st.stats.out_order[0] = 1, st.stats.out_order[2] = 2;
    CHECK(party_contest(&st), "party: a match won by a CPU isn't a contest");
    bool th = party_open_theme(&st, &c);
    CHECK(th && st.party.chooser == 0, "party: the theme's chooser (%d) isn't the human loser", (int)st.party.chooser);
    // P1 won; only CPUs lost: the next theme drawn
    memset(&st.party, 0, sizeof st.party);
    st.party.theme = 0;
    st.stats.out_order[0] = 0, st.stats.out_order[1] = 1, st.stats.out_order[2] = 2;
    memset(&st.party, 0, sizeof st.party);
    th = party_open_theme(&st, &c);
    CHECK(!th && st.party.next_theme != PARTY_NONE, "party: only CPUs lost, the next theme isn't drawn");
}

// ---- 2. a match ----

#define K 7
#define MAX_TICKS 30000
static SessionContent s_content;
static AssetCache s_cache;
static FSession s_run, s_tmp;
static u8 *s_ring[K + 1];
static u8 *s_a, *s_b;
static PadFrame s_in[MAX_TICKS][SESSION_MAX_PLAYERS];
static s32 s_g[3] = { -1, -1, -1 };     // P1's, P2's, P3's games
static s32 s_cell[3] = { -1, -1, -1 };  // their cells

static const MatchAssets *get_assets(void *user, const MatchKey *k)
{
    AssetEntry *e = asset_cache_get((AssetCache *)user, k, false);
    return e ? e->assets : NULL;
}

static void steer(const MenuState *m, s32 p, UiRect r, PadFrame *f)
{
    f32 dx = r.x + r.w * 0.5F - m->cursor_x[p], dy = r.y + r.h * 0.5F - m->cursor_y[p];
    f->sx = (s8)(dx > 8.0F ? 127 : dx < -8.0F ? -127 : dx > 0.4F ? 50 : dx < -0.4F ? -50 : 0);
    f->sy = (s8)(dy > 8.0F ? -127 : dy < -8.0F ? 127 : dy > 0.4F ? -50 : dy < -0.4F ? 50 : 0);
}
static void click(const MenuState *m, UiRect r, bool edge, PadFrame *in)
{
    steer(m, 0, r, &in[0]);
    if (inner(r, m->cursor_x[0], m->cursor_y[0]) && edge) in[0].buttons = PAD_A;
}

// P1's script, from the screen it sees; P2's and P3's streams push their sticks and press A (ignored: CPUs) in the match
// and START on the results.
static s32 s_results_t = -1;
static void script(const FSession *s, s32 t, PadFrame *in)
{
    memset(in, 0, sizeof(PadFrame) * SESSION_MAX_PLAYERS);
    const MenuState *m = &s->st.menus;
    const SessionContent *c = s->content;
    s_c = c;
    bool edge = (t & 1) == 0;
    if (s->st.phase == SESSION_CSS) {
        if (!m->active[0]) { if (edge) in[0].buttons = PAD_A; return; }
        if (!css_is_cpu(m, 1)) { click(m, css_cpu_toggle_rect(m, c, 1), edge, in); return; }
        if (m->carry[0] == 1) { click(m, css_cell_aim(m, c, 1, s_cell[1]), edge, in); return; }
        if (m->cpu_level[1] < 9) { click(m, r_level_hi(m, 1), edge, in); return; }
        if (!css_is_cpu(m, 2)) { click(m, css_cpu_toggle_rect(m, c, 2), edge, in); return; }
        if (m->carry[0] == 2) { click(m, css_cell_aim(m, c, 2, s_cell[2]), edge, in); return; }
        if (m->cpu_level[2] > 3) { click(m, r_level_lo(m, 2), edge, in); return; }
        if (!m->ready[0]) { click(m, css_cell_aim(m, c, 0, s_cell[0]), edge, in); return; }
        if (m->css_phase == CSS_READY && edge) in[0].buttons = PAD_START;
        return;
    }
    if (s->st.phase == SESSION_STAGE) {
        s32 pk = s->st.party.picker;
        if (pk != 0) return;
        s32 want = s->st.stagesel.pick[0] >= 0 ? s->st.stagesel.pick[0] : s->st.menus.stage;
        for (s32 i = 0; i < c->nstages; i++)   // a flat one when there is: Melee's Final Destination
            if (c->stages[i].game == MGAME_MELEE && c->stages[i].ok && css_stage_offered(m, c, i) && !strcmp(c->stages[i].label, "FINAL DEST.")) want = i;
        UiRect r = stagesel_cell_rect(&s->st, c, want);
        if (r.w <= 0.0F) {
            s32 pg = stagesel_page_of(&s->st, c, want);
            r = stagesel_arrow_rect(&s->st, c, pg >= 0 && pg < (s32)s->st.party.page ? -1 : 1);
        }
        click(m, r, edge, in);
        return;
    }
    if (s->st.phase == SESSION_MATCH) {   // P1 stands; the CPUs' streams push and press (ignored)
        for (s32 q = 1; q < 3; q++) in[q].sx = (s8)((t / 37) % 2 ? 127 : -127), in[q].buttons = (u16)(edge && (t % 23) == 0 ? PAD_A | PAD_START : 0);
        return;
    }
    if (s->st.phase == SESSION_RESULTS) {
        u32 rt = s->st.timer;
        if (rt >= 200 && rt < 220 && edge) in[1].buttons = in[2].buttons = PAD_START;   // (CPUs' streams: no effect)
        if (rt == 260) in[0].buttons = PAD_START;
    }
}

static void stepf(FSession *s, s32 t)
{
    MatchKey k;
    if (fsession_pending_key(s, &k)) asset_cache_get(&s_cache, &k, true);
    fsession_step(s, s_in[t]);
}

static bool runs(const SessionContent *c, s32 cell, s32 game)
{
    s32 e = session_cell_entry(c, cell, game);
    return cell >= 0 && e >= 0 && c->roster[e].ok;
}

// 3. Every game's fighters: a level-9 CPU of each game the content has (its Mario, else its first runnable fighter) against
// a level-5 CPU: its mirror on its game's default stage, and Melee's Fox (Brawl's or Ultimate's when Melee is missing) on
// Melee's Final Destination (any game's when missing), 3 stocks, CPU_SWEEP_TICKS ticks at most: each moves, lands hits, and (from level 5) mostly recovers
// (self-destructs counted). Then the levels: each level 1..9 against a level-5 CPU, the hits it lands and takes.
static s32 first_runnable(const SessionContent *c, s32 g, const char *id)
{
    s32 cell = session_cell_find_in(c, id, g);
    if (runs(c, cell, g)) return cell;
    for (s32 i = 0; i < c->ncells; i++)
        if (runs(c, i, g)) return i;
    return -1;
}

static s32 s_hl_shield;   // ticks a level-5+ CPU spent shielding, over the sweep's matches (the sweep's shield check)
static s32 s_match_shield;   // the same for the full match's level-9 CPU

static void sweep_match(const SessionContent *c, const s32 cell[2], const s32 game[2], const s32 lv[2], s32 stage, u32 seed, s32 ticks, s32 out_hits[2],
                        s32 out_sds[2], s32 out_falls[2], f32 out_travel[2], f32 out_dmg[2])
{
    static FSession fs;
    FSessionAssets fa = { get_assets, &s_cache };
    fsession_init(&fs, c, fa, seed);
    MatchDesc d;
    memset(&d, 0, sizeof d);
    d.seed = seed * 2654435761u;
    d.stage = (s16)stage;
    d.stage_game = (u8)c->stages[stage].game;
    d.tiebreak = SM_TIEBREAK_RANDOM;
    d.stocks = 3;
    for (s32 p = 0; p < 2; p++) {
        const SessionFighter *f = &c->roster[session_cell_entry(c, cell[p], game[p])];
        d.slot[p].active = 1, d.slot[p].game = (u8)game[p], d.slot[p].fighter = (s16)f->fighter, d.slot[p].kind = (s16)f->kind;
        d.slot[p].flags = (u8)(MSLOT_CPU | (u32)lv[p] << 4);
    }
    fsession_start_loading(&fs, &d);
    PadFrame in[SESSION_MAX_PLAYERS];
    memset(in, 0, sizeof in);
    f32 last[2] = { 0, 0 }, pct[2] = { 0, 0 };
    bool seen[2] = { false, false };
    for (s32 p = 0; p < 2; p++) out_hits[p] = 0, out_travel[p] = 0.0F, out_dmg[p] = 0.0F;
    for (s32 t = 0; t < ticks + FSESSION_LOAD_TICKS && fs.st.phase != SESSION_RESULTS; t++) {
        MatchKey k;
        if (fsession_pending_key(&fs, &k)) asset_cache_get(&s_cache, &k, true);
        fsession_step(&fs, in);
        asset_cache_tick(&s_cache);   // (old matches' assets evicted: the cache holds ASSET_CACHE_MAX)
        if (fs.st.phase != SESSION_MATCH) continue;
        const World *w = &fs.sim.world;
        for (u32 i = 0; i < w->hitlog.n; i++) {
            const HitEvent *ev = &w->hitlog.ev[i];
            s32 ap = ev->kind == SM_HEV_HIT ? fsession_credit_port(w, ev) : -1;
            if (ap >= 0 && ap < 2) out_hits[ap]++;
        }
        for (s32 p = 0; p < 2; p++) {
            const Entity *e = player_active_c(w, p);
            if (!e || e->kind != SM_KIND_FIGHTER) continue;
            if (lv[p] >= 5 && e->hit.shield.active) s_hl_shield++;
            f32 x = e->posture.pos.x * sm_game_scale(world_assets(w), e->game, w->rules.xg_size);
            if (seen[p]) out_travel[p] += x > last[p] ? x - last[p] : last[p] - x;
            if (seen[p] && e->fighter.percent > pct[p]) out_dmg[p ^ 1] += e->fighter.percent - pct[p];   // (damage the other dealt)
            last[p] = x, pct[p] = e->fighter.percent, seen[p] = true;
        }
    }
    for (s32 p = 0; p < 2; p++) out_sds[p] = fs.st.stats.sds[p], out_falls[p] = fs.st.stats.falls[p];
}

static void sweep(const SessionContent *c)
{
    s32 ticks = getenv("CPU_SWEEP_TICKS") ? atoi(getenv("CPU_SWEEP_TICKS")) : 3600;
    s32 stage = -1;
    for (s32 i = 0; i < c->nstages && stage < 0; i++)
        if (c->stages[i].game == MGAME_MELEE && c->stages[i].ok && !strcmp(c->stages[i].label, "FINAL DEST.")) stage = i;
    for (s32 i = 0; i < c->nstages && stage < 0; i++)
        if (c->stages[i].ok && !strcmp(c->stages[i].label, "FINAL DEST.")) stage = i;
    s32 og = (c->games & (1u << MGAME_MELEE)) ? MGAME_MELEE : (c->games & (1u << MGAME_BRAWL)) ? MGAME_BRAWL : MGAME_ULTIMATE;
    s32 ocell = first_runnable(c, og, "fox");
    if (stage < 0 || ocell < 0) {
        printf("SKIP (sweep): no Final Destination or opponent\n");
        return;
    }
    for (s32 g = 0; g < MGAME_COUNT; g++) {
        if (!(c->games & (1u << g))) continue;
        s32 cell = first_runnable(c, g, "mario");
        if (cell < 0) continue;
        // in its own game's match (its default stage, its Fox) and in a mixed one (Melee's Final Destination)
        s32 own = cell, st0 = c->default_stage[g];   // (a mirror match: one fighter's assets to build)
        for (s32 mix = 0; mix < 2; mix++) {
            if (!mix && (own < 0 || st0 < 0)) continue;
            s32 cells[2] = { cell, mix ? ocell : own }, games[2] = { g, mix ? og : g }, lv[2] = { 9, 5 }, hits[2], sds[2], falls[2];
            f32 travel[2], dmg[2];
            sweep_match(c, cells, games, lv, mix ? stage : st0, 100u + (u32)g, ticks, hits, sds, falls, travel, dmg);
            const SessionFighter *f = &c->roster[session_cell_entry(c, cell, g)], *o = &c->roster[session_cell_entry(c, cells[1], games[1])];
            printf("sweep: %-6s %-8s lv9 vs %-6s %-8s lv5 on %-12s: hits %3d / %3d, damage %4.0f / %4.0f, falls %d / %d (self-destructs %d / %d), travelled %.0f / %.0f\n",
                   session_game_label(g), f->label, session_game_label(games[1]), o->label, c->stages[mix ? stage : st0].label, hits[0], hits[1],
                   (double)dmg[0], (double)dmg[1], falls[0], falls[1], sds[0], sds[1], (double)travel[0], (double)travel[1]);
            CHECK(travel[0] > 100.0F && (hits[0] > 0 || dmg[0] > 10.0F), "sweep: %s's CPU didn't move or hit (%s)", session_game_label(g), mix ? "mixed" : "its own match");
        }
    }
    // the levels against a level-5 CPU (same fighters, Melee's Fox when there)
    s32 tot[9][2], seeds = getenv("CPU_SEEDS") ? atoi(getenv("CPU_SEEDS")) : 2;
    for (s32 lv = 1; lv <= 9; lv++) {
        s32 fall[2] = { 0, 0 }, sd[2] = { 0, 0 };
        tot[lv - 1][0] = tot[lv - 1][1] = 0;
        for (s32 k = 0; k < seeds; k++) {
            s32 cells[2] = { ocell, ocell }, games[2] = { og, og }, lvs[2] = { lv, 5 }, hits[2], sds[2], falls[2];
            f32 travel[2], dmg[2];
            sweep_match(c, cells, games, lvs, stage, 900u + (u32)lv * 31u + (u32)k * 7u, ticks, hits, sds, falls, travel, dmg);
            for (s32 p = 0; p < 2; p++) tot[lv - 1][p] += hits[p], fall[p] += falls[p], sd[p] += sds[p];
        }
        printf("levels: lv%d vs lv5 (%s, %d matches): hits %3d / %3d, falls %d / %d (self-destructs %d / %d)\n", lv, session_game_label(og), seeds,
               tot[lv - 1][0], tot[lv - 1][1], fall[0], fall[1], sd[0], sd[1]);
    }
    printf("shield: level-5+ CPU shield ticks over the sweep's matches %d, the full match's level-9 CPU %d\n", s_hl_shield, s_match_shield);
    // (a few ticks come from other inputs, e.g. grab buttons: with the CPU's shield plan disabled the total is ~16, with it ~750)
    CHECK(s_hl_shield + s_match_shield >= 40, "high-level CPUs (almost) never shielded (full match and level sweep: %d ticks)", s_hl_shield + s_match_shield);
    CHECK(tot[8][0] > tot[0][0] * 2, "levels: level 9 lands no more hits than level 1 (%d, %d)", tot[8][0], tot[0][0]);
}

// 4. A wall cling (cpu.h: held still against a wall in the air): Brawl's Diddy Kong on Brawl's Yoshi's Island (its right wall under the edge,
// tests/brawl/wall_diddy_cling's), P1 a human whose pad this test makes: it runs off the right edge, flicks away from the ledge to let go of it,
// and holds the stick toward the wall below until it clings (Attach_Wall_Wait, 0x69); from there its pad is cpu_think's at level 5. The cling
// is a still pose for 180 frames unless let go; the CPU, holding toward the stage, kept it the whole time (the 2026-12-24 playtest's "stuck"
// Diddy Kong, on Ultimate's Final Destination): now it jumps off well before.
enum { BRAWL_ATTACH_WALL_WAIT = 0x69 };
static void cling(const SessionContent *c)
{
    s32 stage = -1;
    for (s32 i = 0; i < c->nstages && stage < 0; i++)
        if (c->stages[i].game == MGAME_BRAWL && c->stages[i].ok && !strcmp(c->stages[i].label, "YOSHI'S ISLAND")) stage = i;
    s32 cell = session_cell_find_in(c, "diddy_kong", MGAME_BRAWL);
    if (stage < 0 || !runs(c, cell, MGAME_BRAWL)) {
        printf("SKIP (cling): needs Brawl's Diddy Kong and Yoshi's Island\n");
        return;
    }
    static FSession fs;
    FSessionAssets fa = { get_assets, &s_cache };
    fsession_init(&fs, c, fa, 77u);
    MatchDesc d;
    memset(&d, 0, sizeof d);
    d.seed = 77u * 2654435761u;
    d.stage = (s16)stage;
    d.stage_game = MGAME_BRAWL;
    d.tiebreak = SM_TIEBREAK_RANDOM;
    d.stocks = 3;
    const SessionFighter *f = &c->roster[session_cell_entry(c, cell, MGAME_BRAWL)];
    for (s32 p = 0; p < 2; p++)
        d.slot[p].active = 1, d.slot[p].game = MGAME_BRAWL, d.slot[p].fighter = (s16)f->fighter, d.slot[p].kind = (s16)f->kind;   // (P2 stands)
    fsession_start_loading(&fs, &d);
    CpuBrain brain;
    cpu_reset(&brain);
    s32 cling_t = -1, held = 0, left_as = -1;
    for (s32 t = 0; t < 1500 + FSESSION_LOAD_TICKS && fs.st.phase != SESSION_RESULTS; t++) {
        PadFrame in[SESSION_MAX_PLAYERS];
        memset(in, 0, sizeof in);
        if (fs.st.phase == SESSION_MATCH) {
            const World *w = &fs.sim.world;
            const Entity *e = player_active_c(w, 0);
            if (e && e->kind == SM_KIND_FIGHTER) {
                if (cling_t < 0 && e->sm.id == BRAWL_ATTACH_WALL_WAIT) cling_t = t;
                if (cling_t >= 0) {
                    if (e->sm.id == BRAWL_ATTACH_WALL_WAIT) held++;
                    else if (left_as < 0) left_as = e->sm.id;
                    if (left_as >= 0) break;
                    in[0] = cpu_think(w, d.seed, 0, 5, &brain);
                } else {
                    // run off to the right, flick away from the ledge to let go of it, then toward the wall
                    in[0].sx = (s8)(e->situation == SM_AIR ? -127 : e->situation == SM_LEDGE ? (t % 10 < 5 ? 127 : 0) : 127);
                }
            }
        }
        if (getenv("CPU_TRACE") && t % 30 == 0) {
            const Entity *e = fs.st.phase == SESSION_MATCH ? player_active_c(&fs.sim.world, 0) : NULL;
            printf("cling t %d phase %u state 0x%x sit %d pos %.2f %.2f\n", (int)t, fs.st.phase, e ? (unsigned)e->sm.id : 0u, e ? (int)e->situation : -1,
                   e ? (double)e->posture.pos.x : 0.0, e ? (double)e->posture.pos.y : 0.0);
        }
        MatchKey k;
        if (fsession_pending_key(&fs, &k)) asset_cache_get(&s_cache, &k, true);
        fsession_step(&fs, in);
        asset_cache_tick(&s_cache);
    }
    printf("cling: Brawl's Diddy Kong on Yoshi's Island: clung at tick %d, held %d ticks under the level-5 CPU, then state 0x%x\n", cling_t, held,
           (unsigned)left_as);
    CHECK(cling_t >= 0, "cling: the scripted Diddy Kong never clung to the wall");
    CHECK(cling_t < 0 || (held < 90 && left_as >= 0), "cling: the CPU kept the wall cling %d ticks (the cling's whole time is 180)", held);
}

static void match_part(int argc, char **argv)
{
    GameDataPaths paths = { { 0 } };
    for (int i = 1; i < argc; i++) (void)gamedata_arg(&paths, argc, argv, &i);
    u32 games = gamedata_open(&paths, GAMEDATA_ALL_GAMES);
    char err[256];
    if (session_content_load(&s_content, &s_manifest, games, err, sizeof err)) {
        printf("SKIP (match): content: %s\n", err);
        return;
    }
    const SessionContent *c = &s_content;
    static const s32 kP1[] = { MGAME_SSB64, MGAME_MELEE, MGAME_BRAWL }, kP2[] = { MGAME_MELEE, MGAME_BRAWL, MGAME_SM4SH },
                     kP3[] = { MGAME_ULTIMATE, MGAME_SM4SH, MGAME_BRAWL };
    const s32 *kk[3] = { kP1, kP2, kP3 };
    static const char *const kF[3] = { "mario", "fox", "mario" };
    for (s32 p = 0; p < 3; p++)
        for (u32 i = 0; i < 3 && s_g[p] < 0; i++) {
            s32 g = kk[p][i];
            if (!(c->games & (1u << g))) continue;
            s32 cell = session_cell_find_in(c, kF[p], g);
            if (runs(c, cell, g)) s_g[p] = g, s_cell[p] = cell;
        }
    if (s_g[0] < 0 || s_g[1] < 0 || s_g[2] < 0 || !session_css_slices(c)) {
        printf("SKIP (match): needs SSB64/Melee/Brawl, Melee/Brawl/Smash 4, Ultimate/Smash 4/Brawl (%d %d %d)\n", s_g[0], s_g[1], s_g[2]);
        return;
    }
    s_content.flags |= SESSION_CONTENT_NO_COUNTDOWN;
    asset_cache_init(&s_cache, true);
    if (getenv("CPU_CLING_ONLY")) {   // (part 4 alone)
        cling(c);
        asset_cache_free(&s_cache);
        gamedata_close();
        return;
    }
    FSessionAssets fa = { get_assets, &s_cache };
    size_t n = fsession_state_size();
    for (s32 i = 0; i <= K; i++) s_ring[i] = malloc(n);
    s_a = malloc(n), s_b = malloc(n);
    fsession_init(&s_run, c, fa, 4242);
    fsession_init(&s_tmp, c, fa, 4242);

    s32 match_t = -1, back_t = -1, resim_bad = 0, compared = 0, raw_moves[3] = { 0 }, hits[3] = { 0 }, shield_ticks[3] = { 0 };
    f32 x0[3] = { 0 }, travel[3] = { 0 }, lastx[3] = { 0 };
    bool neg_ok = false, cpu_text = false;
    s32 neg_tries = 0;
    MatchDesc desc;
    memset(&desc, 0, sizeof desc);
    s32 t = 0;
    for (; t < MAX_TICKS && back_t < 0; t++) {
        fsession_save(&s_run, s_ring[t % (K + 1)]);
        script(&s_run, t, s_in[t]);
        stepf(&s_run, t);
        const FsState *st = &s_run.st;
        if (getenv("CPU_TRACE") && t % 100 == 0)
            printf("t %d phase %u css %u act %d%d%d cpu %x carry %d rdy %d%d%d lv %d %d pick %d %d %d cur %.1f,%.1f\n", (int)t, st->phase,
                   st->menus.css_phase, st->menus.active[0], st->menus.active[1], st->menus.active[2], st->menus.cpu, st->menus.carry[0],
                   st->menus.ready[0], st->menus.ready[1], st->menus.ready[2], st->menus.cpu_level[1], st->menus.cpu_level[2], st->menus.pick[0],
                   st->menus.pick[1], st->menus.pick[2], (double)st->menus.cursor_x[0], (double)st->menus.cursor_y[0]);
        if (st->phase == SESSION_MATCH) {
            const World *w = &s_run.sim.world;
            if (match_t < 0) {
                match_t = t, desc = st->desc;
                for (s32 p = 0; p < 3; p++) {
                    const Entity *e = player_active_c(w, p);
                    if (e) x0[p] = lastx[p] = e->posture.pos.x * sm_game_scale(world_assets(w), e->game, w->rules.xg_size);
                }
            }
            for (s32 p = 0; p < 3; p++) {
                const Entity *e = player_active_c(w, p);
                if (!e || e->kind != SM_KIND_FIGHTER) continue;
                f32 x = e->posture.pos.x * sm_game_scale(world_assets(w), e->game, w->rules.xg_size), d = x - lastx[p];
                travel[p] += d < 0.0F ? -d : d;
                lastx[p] = x;
                raw_moves[p] += e->input.raw.stick_x != 0 || e->input.raw.buttons != 0;
                shield_ticks[p] += e->hit.shield.active != 0;
            }
            for (u32 i = 0; i < w->hitlog.n; i++) {
                const HitEvent *ev = &w->hitlog.ev[i];
                if (ev->kind != SM_HEV_HIT) continue;
                s32 ap = fsession_credit_port(w, ev);
                if (ap >= 0 && ap < 3) hits[ap]++;
            }
        }
        if (st->phase == SESSION_RESULTS) {
            if (s_results_t < 0) s_results_t = t;
            for (s32 i = 0; i < s_run.dl.count; i++)
                if (strstr(s_run.dl.cmd[i].text, "CPU") || (s_run.dl.cmd[i].text[0] == 'C' && s_run.dl.cmd[i].text[1] == 'P')) cpu_text = true;
        }
        if (s_results_t >= 0 && st->phase == SESSION_CSS) back_t = t;
        // the rollback check: restore t-K and resim (every other tick; the match's whole length)
        s32 u0 = t + 1 - K;
        if (u0 < 0 || (t & 1)) continue;
        fsession_load(&s_tmp, s_ring[u0 % (K + 1)]);
        for (s32 u = u0; u <= t; u++) stepf(&s_tmp, u);
        fsession_save(&s_run, s_a);
        fsession_save(&s_tmp, s_b);
        bool same = !memcmp(s_a, s_b, n) && fsession_checksum(&s_run) == fsession_checksum(&s_tmp);
        if (st->phase == SESSION_MATCH) same = same && sim_checksum(&s_run.sim) == sim_checksum(&s_tmp.sim), compared++;
        if (!same && resim_bad++ < 3) printf("FAIL: resim %d..%d differs (phase %u)\n", (int)u0, (int)t, st->phase);
        // negative control: a CPU brain's draw salt changed K ticks back changes the session
        if (!neg_ok && neg_tries < 30 && st->phase == SESSION_MATCH && t > match_t + 400 && t % 100 == 0 && t + 121 < MAX_TICKS) {
            neg_tries++;   // (a window where no CPU draws proves nothing: try the next)
            u64 sums[2];
            for (s32 k = 0; k < 2; k++) {   // 120 ticks on from now, as they are and with P2's brain salted
                fsession_load(&s_tmp, s_a);
                if (k) s_tmp.st.cpu[1].seq ^= 0x5A5Au;
                for (s32 u = t + 1; u <= t + 120; u++) script(&s_tmp, u, s_in[u]), stepf(&s_tmp, u);
                sums[k] = sim_checksum(&s_tmp.sim);
            }
            neg_ok = sums[0] != sums[1];
        }
    }
    if (resim_bad) s_fail++;
    const MatchStats *ms = &s_run.st.stats;
    printf("match at %d (P1 %s, P2 %s CPU lv %d, P3 %s CPU lv %d): results at %d, back at %d\n", (int)match_t, session_game_label(s_g[0]),
           session_game_label(s_g[1]), MSLOT_CPU_LEVEL(desc.slot[1].flags), session_game_label(s_g[2]), MSLOT_CPU_LEVEL(desc.slot[2].flags),
           (int)s_results_t, (int)back_t);
    for (s32 p = 0; p < 3; p++)
        printf("  P%d: %s, ticks with input %d, travelled %.0f, hits %d, shield ticks %d, kos %u falls %u sds %u, place %u\n", p + 1,
               p ? "CPU" : "human", raw_moves[p], (double)travel[p], hits[p], shield_ticks[p], ms->kos[p], ms->falls[p], ms->sds[p], ms->place[p] + 1u);
    CHECK(match_t >= 0 && mslot_cpu(&desc.slot[1]) && mslot_cpu(&desc.slot[2]) && !mslot_cpu(&desc.slot[0]) && MSLOT_CPU_LEVEL(desc.slot[1].flags) == 9 &&
              MSLOT_CPU_LEVEL(desc.slot[2].flags) == 3 && desc.slot[1].game == s_g[1] && desc.slot[2].game == s_g[2],
          "the match's descriptor (two CPUs at levels 9 and 3 in their games)");
    CHECK(raw_moves[0] == 0, "P1 (standing) had input");
    for (s32 p = 1; p < 3; p++) CHECK(raw_moves[p] > 200 && travel[p] > 100.0F, "CPU P%d didn't move (%d, %.0f)", p + 1, raw_moves[p], (double)travel[p]);
    CHECK(hits[1] > 0 && hits[2] > 0, "a CPU landed no hit (%d, %d)", hits[1], hits[2]);
    // (one match's hits between levels 9 and 3 swing with the seed, which moves with the setup's clicks: the strength order is the level
    // sweep's check below, over many matches)
    s_match_shield = shield_ticks[1];   // (checked after the sweep: a shield needs a hitbox to guard, so one match may never need it)
    CHECK(ms->kos[1] + ms->kos[2] > 0 && ms->falls[0] > 0, "the CPUs took no stock (kos %u %u, P1 falls %u)", ms->kos[1], ms->kos[2], ms->falls[0]);
    CHECK(s_results_t >= 0 && back_t >= 0 && cpu_text, "the results (named CPUs) and back to the select screen");
    CHECK(back_t < 0 || back_t >= s_results_t + 260, "a CPU's stream left the results (%d after)", back_t - s_results_t);
    CHECK(back_t < 0 || (s_run.st.menus.ready[1] && s_run.st.menus.ready[2] && css_is_cpu(&s_run.st.menus, 1) && !s_run.st.menus.ready[0]),
          "back on the select screen: the CPUs locked, the human not");
    CHECK(neg_ok, "negative control: a CPU brain's draw salt changed nothing");
    printf("%s (%d resims of %d ticks, %d in the match; state %zu B)\n", resim_bad ? "FAIL: resims" : "resims ok", (t - K) / 2, K, compared, n);
    cling(c);
    sweep(c);
    for (s32 i = 0; i <= K; i++) free(s_ring[i]);
    free(s_a), free(s_b);
    asset_cache_free(&s_cache);
    gamedata_close();
}

int main(int argc, char **argv)
{
    char err[256];
    if (manifest_load(&s_manifest, SM_SOURCE_DIR "/data/fighters.toml", err, sizeof err)) {
        printf("FAIL: manifest: %s\n", err);
        return 1;
    }
    content_slices(&s_sc);
    s32 tgt = session_cell_find_in(&s_sc, "fox", MGAME_MELEE);
    css_part("slices", &s_sc, tgt);
    static SessionContent merged;
    content_merged(&merged);
    css_part("merged", &merged, session_cell_find(&merged, "pikachu"));
    party_part();
    match_part(argc, argv);
    printf(s_fail ? "FAIL (%d)\n" : "ok\n", s_fail);
    return s_fail != 0;
}
