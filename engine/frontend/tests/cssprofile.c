// frontend_cssprofile — the character select's profile layout (ui/cssprofile.h): the pure pieces (the per-player rectangle split, the box's
// inner layout, the list window and wrap, the stick-to-step repeat, the lists the content gives) and css_step driving it: every player's lists
// are their own (own game, own fighter, own focus), the lock and costume go through the same rules, the draw puts each player's model and
// lists inside that player's rectangle. Synthetic content (no game data).
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fsession.h"
#include "ui/cssprofile.h"

static int s_fail;
#define CHECK(c, ...)                                                                                                                 \
    do {                                                                                                                              \
        if (!(c)) {                                                                                                                   \
            printf("FAIL: " __VA_ARGS__);                                                                                             \
            printf("\n");                                                                                                             \
            s_fail++;                                                                                                                 \
        }                                                                                                                             \
    } while (0)

static SessionContent s_c;
static u32 s_seed;

static void add_cell(SessionContent *c, s32 game, const char *label, s32 ncostumes)
{
    SessionFighter *f = &c->roster[c->nroster];
    f->game = game, f->kind = c->nroster, f->fighter = -1, f->ok = true, f->avail = true, f->ncostumes = (u8)ncostumes;
    snprintf(f->label, sizeof f->label, "%s", label);
    SessionCell *cl = &c->cells[c->ncells++];
    cl->fighter = -1;
    snprintf(cl->label, sizeof cl->label, "%s", label);
    for (s32 g = 0; g < MGAME_COUNT; g++) cl->entry[g] = -1;
    cl->entry[game] = (s16)c->nroster++;
}

// Three games: 64 (5 fighters), Melee (7), Ultimate (30, more than a list shows); Mario and Fox in each of the first two.
static void content_make(SessionContent *c)
{
    memset(c, 0, sizeof *c);
    c->games = 1u << MGAME_SSB64 | 1u << MGAME_MELEE | 1u << MGAME_ULTIMATE;
    c->default_game = MGAME_SSB64;
    for (s32 g = 0; g < MGAME_COUNT; g++) c->default_stage[g] = -1;
    for (s32 g = 0; g < MGAME_COUNT; g++)
        if (c->games >> g & 1u) {
            c->default_stage[g] = c->nstages;
            c->stages[c->nstages].game = g, c->stages[c->nstages].ok = true;
            c->nstages++;
        }
    static const char *const a[] = { "MARIO", "FOX", "KIRBY", "NESS", "LINK" };
    static const char *const b[] = { "MARIO", "FOX", "FALCO", "MARTH", "PEACH", "ROY", "YOSHI" };
    for (s32 i = 0; i < 5; i++) add_cell(c, MGAME_SSB64, a[i], 4);
    for (s32 i = 0; i < 7; i++) add_cell(c, MGAME_MELEE, b[i], 4);
    for (s32 i = 0; i < 30; i++) {
        char l[24];
        snprintf(l, sizeof l, i == 0 ? "MARIO" : i == 1 ? "FOX" : "ULT %d", (int)i);
        add_cell(c, MGAME_ULTIMATE, l, 8);
    }
    css_lattice_build(c);
}

static s32 find_cell(const char *label, s32 game)
{
    for (s32 i = 0; i < s_c.ncells; i++)
        if (session_cell_game(&s_c, i) == game && !strcmp(s_c.cells[i].label, label)) return i;
    return -1;
}

static void tick(MenuState *m, const PadFrame *in)
{
    static UiDrawList dl;
    dl.count = 0;
    css_step(m, &s_c, in, &dl, s_seed);
    s_seed = s_seed * 1664525u + 1013904223u;
    ui_end_tick(m, in, UI_MAX_PLAYERS);
}
// One tap of a button set by port p (a tick pressed, a tick released).
static void tap(MenuState *m, s32 p, u16 buttons)
{
    PadFrame in[UI_MAX_PLAYERS];
    memset(in, 0, sizeof in);
    in[p].buttons = buttons;
    tick(m, in);
    memset(in, 0, sizeof in);
    tick(m, in);
}

static s32 nmodels(const UiDrawList *dl, s32 port, f32 out[4])
{
    s32 n = 0;
    for (s32 i = 0; i < dl->count; i++) {
        const UiCmd *c = &dl->cmd[i];
        if (c->kind == UI_CMD_MODEL && c->id == UI_MODEL_PROFILE_FIGHTER && (s32)((c->arg[0] >> 16) & 0xFF) == port) {
            n++;
            if (out) out[0] = c->x, out[1] = c->y, out[2] = c->w, out[3] = c->h;
        }
    }
    return n;
}

static void geometry(void)
{
    for (s32 n = 1; n <= 4; n++) {
        f32 prev_right = 0.0F;
        for (s32 k = 0; k < n; k++) {
            f32 b[4];
            css_profile_split(n, k, b);
            CHECK(b[0] >= CSSP_MARGIN - 1e-3F && b[0] + b[2] <= UI_SPACE_W - CSSP_MARGIN + 1e-3F && b[1] >= 0.0F && b[1] + b[3] <= UI_SPACE_H, "split %d/%d inside the screen", (int)k, (int)n);
            CHECK(k == 0 || b[0] >= prev_right + CSSP_MARGIN - 1e-3F, "split %d/%d clear of the one before", (int)k, (int)n);
            CHECK(b[3] > b[2] * 0.7F || n == 1, "split %d/%d is a tall box (%g x %g)", (int)k, (int)n, (double)b[2], (double)b[3]);
            prev_right = b[0] + b[2];
            CssProfileLay L;
            css_profile_layout(b, &L);
            CHECK(L.nvis % 2 == 1 && L.nvis >= 3, "layout %d/%d: an odd number of rows (%d)", (int)k, (int)n, (int)L.nvis);
            CHECK(L.games[0] >= b[0] && L.games[0] + L.games[2] <= L.fighters[0] + 1e-3F && L.fighters[0] + L.fighters[2] <= L.model[0] + 1e-3F,
                  "layout %d/%d: games, fighters, model left to right without overlap", (int)k, (int)n);
            CHECK(L.model[0] + L.model[2] <= b[0] + b[2] + 1e-3F && L.model[2] > 0.33F * b[2], "layout %d/%d: the model has a third of the box at least (%g of %g)", (int)k, (int)n, (double)L.model[2], (double)b[2]);
            CHECK(L.games[1] >= b[1] + L.head_h - 1e-3F && L.games[1] + L.games[3] <= b[1] + b[3] - L.foot_h + 1e-3F, "layout %d/%d: lists between head and foot", (int)k, (int)n);
            CHECK(L.nvis * L.row_h <= L.fighters[3] + 1e-3F && L.gnvis * L.grow <= L.games[3] + 1e-3F && L.gnvis % 2 == 1, "layout %d/%d: the rows fit their lists", (int)k, (int)n);
            CHECK(L.fighters[2] <= 0.16F * b[2] + 1.0F && L.model[2] > 0.55F * b[2], "layout %d/%d: slim bands, the model has over half the box (%g of %g)", (int)k, (int)n, (double)L.model[2], (double)b[2]);
        }
    }
    f32 b[4];
    css_profile_split(1, 0, b);
    CHECK(b[2] > UI_SPACE_W - 2.5F * CSSP_MARGIN, "one player: the whole width");
    f32 b2[4];
    css_profile_split(2, 0, b), css_profile_split(2, 1, b2);
    CHECK(fabsf(b[2] - b2[2]) < 1e-3F && b[0] < b2[0], "two players: equal columns left to right");
}

static void lists(void)
{
    // the window: the selection in the middle row, blanks past the ends
    for (s32 n = 1; n <= 12; n++)
        for (s32 sel = 0; sel < n; sel++) {
            const s32 nv = 5;
            CHECK(css_profile_row(n, sel, nv, nv / 2) == sel, "row: the middle row shows the selection (n %d sel %d)", (int)n, (int)sel);
            for (s32 k = 0; k < nv; k++) {
                const s32 i = css_profile_row(n, sel, nv, k), want = sel - 2 + k;
                CHECK(i == (n >= nv ? ((want % n) + n) % n : want >= 0 && want < n ? want : -1), "row: n %d sel %d row %d -> %d", (int)n, (int)sel, (int)k, (int)i);
            }
        }
    CHECK(css_profile_wrap(5, 4, 1) == 0 && css_profile_wrap(5, 0, -1) == 4 && css_profile_wrap(5, 2, 1) == 3 && css_profile_wrap(0, 0, 1) == -1, "wrap");
    // the stick as steps: one on the press, none held, a repeat after the delay and then at the repeat rate; reversal and release
    f32 h = 0.0F;
    s32 steps = 0, first = -1, second = -1, t = 0;
    for (; t < 80; t++) {
        const s32 s = css_profile_nav(&h, 1.0F);
        if (s) {
            steps += s;
            if (first < 0) first = t;
            else if (second < 0) second = t;
        }
    }
    CHECK(first == 0 && second > 0 && (f32)(second - first) >= CSSP_NAV_FIRST - 1.5F && (f32)(second - first) <= CSSP_NAV_FIRST + 1.5F, "nav: press at 0 (%d), first repeat after %d ticks", (int)first, (int)(second - first));
    CHECK(steps >= 2 + (80 - 18) / 7 - 1 && steps <= 2 + (80 - 18) / 6 + 1, "nav: %d steps in 80 ticks held", (int)steps);
    CHECK(css_profile_nav(&h, 0.2F) == 0 && h == 0.0F, "nav: inside the dead zone resets");
    CHECK(css_profile_nav(&h, -1.0F) == -1 && css_profile_nav(&h, -1.0F) == 0, "nav: a fresh press steps once");
    CHECK(css_profile_nav(&h, 1.0F) == 1, "nav: a reversal is a new press");
    // the lists the content gives
    s32 games[MGAME_COUNT];
    CHECK(css_profile_games(&s_c, games) == 3 && games[0] == MGAME_SSB64 && games[1] == MGAME_MELEE && games[2] == MGAME_ULTIMATE, "games: the content's three, in order");
    static s16 cells[SESSION_MAX_CELLS];
    CHECK(css_profile_fighters(&s_c, MGAME_SSB64, cells, SESSION_MAX_CELLS) == 5, "fighters: 64 has 5");
    CHECK(css_profile_fighters(&s_c, MGAME_MELEE, cells, SESSION_MAX_CELLS) == 7, "fighters: Melee has 7");
    const s32 nu = css_profile_fighters(&s_c, MGAME_ULTIMATE, cells, SESSION_MAX_CELLS);
    CHECK(nu == 30, "fighters: Ultimate has 30 (%d)", (int)nu);
    s32 bad = 0;
    for (s32 i = 0; i < nu; i++) bad += session_cell_game(&s_c, cells[i]) != MGAME_ULTIMATE || css_profile_index(cells, nu, cells[i]) != i;
    CHECK(!bad && css_profile_index(cells, nu, 0) < 0, "fighters: only Ultimate's cells, each found at its place");
    CHECK(s_c.css.ok && s_c.css.profile, "the lattice is built for the profile flag");
}

static void driving(void)
{
    static MenuState m;
    css_open(&m, &s_c);
    const s32 mario = find_cell("MARIO", MGAME_SSB64);
    CHECK(m.pick[0] == mario && m.game[0] == MGAME_SSB64, "open: on Mario in the first game");
    tap(&m, 0, PAD_A);   // P1 joins
    tap(&m, 1, PAD_A);   // P2 joins
    CHECK(m.active[0] && m.active[1] && !m.ready[0] && !m.ready[1], "both joined, neither locked (the join press is consumed)");
    static s16 cells[SESSION_MAX_CELLS];
    // P1 walks its fighters list down twice, P2 walks its GAMES list down once: independent
    tap(&m, 0, PAD_DDOWN), tap(&m, 0, PAD_DDOWN);
    CHECK(m.game[0] == MGAME_SSB64 && m.pick[0] == mario + 2 && m.game[1] == MGAME_SSB64 && m.pick[1] == mario, "P1 two down in its fighters list; P2 untouched");
    tap(&m, 1, PAD_DLEFT);
    CHECK((m.prof_focus & 2u) && !(m.prof_focus & 1u), "P2's focus is on its games list, P1's on its fighters");
    tap(&m, 1, PAD_DDOWN);
    CHECK(m.game[1] == MGAME_MELEE && !strcmp(s_c.cells[m.pick[1]].label, "MARIO"), "P2's games list: Melee next, the same fighter (Mario) there");
    CHECK(m.game[0] == MGAME_SSB64 && m.pick[0] == mario + 2, "P1 is where it was");
    tap(&m, 1, PAD_DDOWN);
    CHECK(m.game[1] == MGAME_ULTIMATE, "P2: Ultimate next");
    tap(&m, 1, PAD_DDOWN);
    CHECK(m.game[1] == MGAME_SSB64, "P2: the games list wraps");
    tap(&m, 1, PAD_DUP);
    CHECK(m.game[1] == MGAME_ULTIMATE, "P2: up wraps back");
    tap(&m, 1, PAD_DRIGHT);
    tap(&m, 1, PAD_DDOWN);
    CHECK(m.game[1] == MGAME_ULTIMATE && m.pick[1] == find_cell("FOX", MGAME_ULTIMATE), "P2: back to its fighters list, down one: Ultimate's Fox");
    // the stick does the same: a flick up
    {
        PadFrame in[UI_MAX_PLAYERS];
        memset(in, 0, sizeof in);
        in[1].sy = 127;
        tick(&m, in);
        memset(in, 0, sizeof in);
        tick(&m, in);
        CHECK(m.pick[1] == find_cell("MARIO", MGAME_ULTIMATE), "P2: the stick up is a step up");
    }
    // a held direction repeats (a long list scrolls); every player has the whole list
    {
        PadFrame in[UI_MAX_PLAYERS];
        memset(in, 0, sizeof in);
        in[1].buttons = PAD_DDOWN;
        for (s32 i = 0; i < 100; i++) tick(&m, in);
        memset(in, 0, sizeof in);
        tick(&m, in);
        const s32 nu = css_profile_fighters(&s_c, MGAME_ULTIMATE, cells, SESSION_MAX_CELLS);
        const s32 at = css_profile_index(cells, nu, m.pick[1]);
        CHECK(at >= 12 && m.game[1] == MGAME_ULTIMATE && m.pick[0] == mario + 2, "P2 held down: scrolled to %d of %d, P1 untouched", (int)at, (int)nu);
    }
    // locks: A locks only the pressing player; a locked player's lists don't move; B unlocks; X cycles the costume
    tap(&m, 0, PAD_A);
    CHECK(m.ready[0] && !m.ready[1], "P1 locks, P2 doesn't");
    const s32 p0 = m.pick[0];
    tap(&m, 0, PAD_DDOWN);
    CHECK(m.pick[0] == p0, "a locked player's list doesn't move");
    tap(&m, 0, PAD_X);
    CHECK(m.costume[0] == 1 || m.costume[0] == 0, "X changes the costume while locked (%d)", (int)m.costume[0]);
    tap(&m, 1, PAD_X);
    CHECK(m.costume[1] != CSS_COSTUME_DEFAULT && m.costume[0] != m.costume[1] + 5, "P2's costume is its own");
    tap(&m, 0, PAD_B);
    CHECK(!m.ready[0] && m.active[0], "B unlocks, the player stays");
    tap(&m, 0, PAD_DDOWN);
    CHECK(m.pick[0] != p0, "unlocked: the list moves again");
    tap(&m, 0, PAD_A), tap(&m, 1, PAD_A);
    CHECK(m.ready[0] && m.ready[1] && m.css_phase == CSS_READY, "both locked: ready to start");
    tap(&m, 0, PAD_START);
    CHECK(m.css_phase == CSS_START, "START arms the stage select (the same phase flow)");
    // the draw: each player's model and lists are in that player's rectangle, the models carry their game
    static UiDrawList dl;
    css_open(&m, &s_c);
    tap(&m, 0, PAD_A), tap(&m, 1, PAD_A);
    m.game[1] = MGAME_MELEE, m.pick[1] = (s16)find_cell("FOX", MGAME_MELEE);
    dl.count = 0;
    css_step(&m, &s_c, (PadFrame[UI_MAX_PLAYERS]){ 0 }, &dl, 1u);
    for (s32 p = 0; p < 2; p++) {
        f32 mr[4], box[4];
        css_profile_split(2, p, box);
        CHECK(nmodels(&dl, p, mr) == 1, "draw: one profile model for P%d", (int)p + 1);
        CHECK(mr[0] >= box[0] && mr[0] + mr[2] <= box[0] + box[2] + 1e-3F && mr[1] >= box[1] - 1e-3F && mr[1] + mr[3] <= box[1] + box[3] + 1e-3F, "draw: P%d's model inside P%d's rectangle", (int)p + 1, (int)p + 1);
        for (s32 i = 0; i < dl.count; i++)
            if (dl.cmd[i].kind == UI_CMD_MODEL && (s32)((dl.cmd[i].arg[0] >> 16) & 0xFF) == p) CHECK((s32)dl.cmd[i].arg[1] == (p ? MGAME_MELEE : MGAME_SSB64), "draw: P%d's model is its game's", (int)p + 1);
    }
    CHECK(nmodels(&dl, 2, NULL) == 0, "draw: no model for a port that hasn't joined");
    // one player: the whole width
    css_open(&m, &s_c);
    tap(&m, 2, PAD_A);
    dl.count = 0;
    css_step(&m, &s_c, (PadFrame[UI_MAX_PLAYERS]){ 0 }, &dl, 1u);
    f32 mr[4];
    CHECK(nmodels(&dl, 2, mr) == 1 && mr[0] + mr[2] > UI_SPACE_W - 3.0F, "draw: a single player's model reaches the screen's right edge");
    // deterministic: the same inputs, the same MenuState bytes
    static MenuState a, b;
    css_open(&a, &s_c), css_open(&b, &s_c);
    s_seed = 5;
    for (s32 i = 0; i < 60; i++) {
        PadFrame in[UI_MAX_PLAYERS];
        memset(in, 0, sizeof in);
        in[0].buttons = (u16)(i == 2 ? PAD_A : i % 7 == 0 ? PAD_DDOWN : 0), in[1].buttons = (u16)(i == 3 ? PAD_A : i % 11 == 0 ? PAD_DLEFT : 0), in[1].sy = (s8)(i % 5 ? 0 : 100);
        static UiDrawList d1, d2;
        d1.count = d2.count = 0;
        css_step(&a, &s_c, in, &d1, (u32)i), css_step(&b, &s_c, in, &d2, (u32)i);
        ui_end_tick(&a, in, UI_MAX_PLAYERS), ui_end_tick(&b, in, UI_MAX_PLAYERS);
    }
    CHECK(!memcmp(&a, &b, sizeof a), "two runs of the same inputs end in the same MenuState");
}

int main(void)
{
    content_make(&s_c);   // (flag set after: the build is the train slots' with the profile bit)
    s_c.flags = SESSION_CONTENT_CSS_PROFILE;
    css_lattice_build(&s_c);
    geometry();
    lists();
    driving();
    if (s_fail) {
        printf("frontend_cssprofile: %d failures\n", s_fail);
        return 1;
    }
    printf("frontend_cssprofile: ok\n");
    return 0;
}
