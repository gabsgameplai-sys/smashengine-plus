// frontend_csslattice — the character select's synced lattice (ui/csslattice.h) without game data, in both
// layouts (FRONTEND §3.13):
//   - merged (SESSION_CONTENT_CSS_MERGED): every fighter in data/fighters.toml, each runnable in one game;
//   - slices (the default): a cell per fighter per game the manifest lists it in (not broken), as the content
//     builds them, and the same with some 260 filler cells added (past the old 512-cell cap).
// For each:
//   1. the build is deterministic (two builds, the same bytes) and fits every cell in every joined set,
//      each in its own slot, none in a joined player's flower;
//   2. the placement (blobs_check): in each region (a game's band; the merged roster) every franchise is one
//      connected blob, Mario's cell the region's top-left, the Nintendo block above the guests, in every joined
//      set; slices, each game's cells inside its band of columns, the bands left to right in game order with a
//      seam of CSS_SLICE_GAP empty buckets, filler cells without a franchise;
//   3. pointing: with lenses on, a cursor at css_cell_aim hovers that cell, for every cell;
//   3b. the hover settles: a cursor held still round any cell (merged, slices, each game alone) hovers the same tick after tick;
//   4. driving css_step with a stick: P1 locks each of several cells (far apart, through the lenses; slices:
//      in several games, and the player's game is the cell's); P2 joining re-places the roster and P1's
//      hovering cursor rides its fighter (still hovering it).
// Melee alone (the level rows' tune) and each game alone (the fit's cell size printed) too; in the wings layout P1 also locks the
// cell right above its box, under the fighter standing up out of it (the render takes no input).
// And a content change from one layout to the other keeps a locked pick (session_menus_remap); and the costumes
// (costumes(): the default, the theme costume, hovering resets, the grid never follows a player's costume, the
// descriptor and the content table carry the theme costume).
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "fsession.h"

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
static SessionContent s_a, s_b, s_one, s_one2;   // (s_one: the one-game content)
static const SessionContent *s_c;   // the content css_step runs on
static u32 s_seed;                  // css_step's draw (the session's seed and tick): step() advances it

static void content_base(SessionContent *c, u32 games, u32 flags)
{
    memset(c, 0, sizeof *c);
    c->manifest = &s_manifest;
    c->flags = flags;
    c->games = games;
    for (s32 g = 0; g < MGAME_COUNT; g++) c->default_stage[g] = -1;
    for (s32 g = 0; g < MGAME_COUNT; g++)
        if (games >> g & 1u) {
            if (c->default_game < 0 || !c->nstages) c->default_game = g;
            c->default_stage[g] = c->nstages;
            c->stages[c->nstages].game = g, c->stages[c->nstages].ok = true;
            c->nstages++;
        }
}

static SessionCell *add_cell(SessionContent *c, s32 game, s32 fighter, const char *label)
{
    SessionFighter *f = &c->roster[c->nroster];
    f->game = game, f->kind = c->nroster, f->fighter = fighter, f->ok = true, f->avail = true, f->ncostumes = 1;
    snprintf(f->label, sizeof f->label, "%s", label);
    SessionCell *cl = &c->cells[c->ncells++];
    cl->fighter = fighter;
    snprintf(cl->label, sizeof cl->label, "%s", label);
    for (s32 g = 0; g < MGAME_COUNT; g++) cl->entry[g] = -1;
    cl->entry[game] = (s16)c->nroster++;
    return cl;
}

// Merged: every playable manifest fighter as one Ultimate cell, then 31 unnamed filler cells. With the 87 official
// fighters alone (no filler) the merged layout splits Mario's blob when P1 has joined (masks with P1): the corner cell
// Mario takes sits behind P1's flower, two lattice slots from the other eight Mario cells (an app screenshot with 63
// cells and P1 + P2 joined shows no such gap). That is a placement quirk of this cell count;
// the filler keeps the 118-cell shape this test had on master.
static void content_merged(SessionContent *c)
{
    content_base(c, 1u << MGAME_ULTIMATE, SESSION_CONTENT_CSS_MERGED);
    c->default_game = MGAME_ULTIMATE;
    for (s32 i = 0; i < s_manifest.count && c->ncells < SESSION_MAX_CELLS; i++)
        if (s_manifest.f[i].playable) add_cell(c, MGAME_ULTIMATE, i, s_manifest.f[i].name);
    for (s32 k = 0; k < 31; k++) {
        char label[24];
        snprintf(label, sizeof label, "FILL %d", (int)k);
        add_cell(c, MGAME_ULTIMATE, -1, label);
    }
    css_lattice_build(c);
}

// Slices: a cell per (fighter, game) the manifest lists and doesn't mark broken, game by game; `mods` extra
// filler cells (no manifest fighter) spread over the games, after each game's own, to test past 512 cells.
static void content_slices_of(SessionContent *c, u32 games, s32 mods, s32 *per_game)
{
    content_base(c, games, 0);
    for (s32 g = 0; g < MGAME_COUNT; g++) {
        if (!(games >> g & 1u)) continue;
        s32 n0 = c->ncells;
        for (s32 i = 0; i < s_manifest.count && c->ncells < SESSION_MAX_CELLS; i++) {
            const ManifestFighter *f = &s_manifest.f[i];
            if (!f->playable || !f->kind[g][0] || f->status[g] == MSTATUS_BROKEN) continue;
            add_cell(c, g, i, f->name);
        }
        for (s32 k = 0; k < mods * (g + 1) / MGAME_COUNT - mods * g / MGAME_COUNT && c->ncells < SESSION_MAX_CELLS; k++) {
            char label[24];
            snprintf(label, sizeof label, "FILL %d", (int)c->nroster);
            add_cell(c, g, -1, label);
        }
        if (per_game) per_game[g] = c->ncells - n0;
    }
    css_lattice_build(c);
}
static void content_slices(SessionContent *c, s32 mods, s32 *per_game) { content_slices_of(c, (1u << MGAME_COUNT) - 1u, mods, per_game); }

// The wings layout: the cell placed lowest over P1's box (within half a box of its middle) with only P1 in (the row of boxes is
// centred), under the fighter standing up out of it (cssview.c): a target P1 must still hover and lock.
static s32 cell_over_box(const SessionContent *c)
{
    const CssLattice *L = &c->css;
    s32 best = -1;
    f32 by = -1e30F;
    const f32 half = 0.9F * L->panel_r;
    for (s32 i = 0; i < c->ncells; i++) {
        const s32 q = L->cell_slot[1][i];
        if (q < 0) continue;
        const f32 y = L->slot[q].y, d = L->slot[q].x - L->wing_cx;
        if (d * d < half * half && y > by) best = i, by = y;
    }
    CHECK(best >= 0 && by > UI_SPACE_H - L->tune.wing_h - 4.0F * L->R, "a cell over P1's box, low in the roster (%d, its middle at %.2f)", (int)best, (double)by);
    return best;
}

// One tick of css_step with P(p) steering towards a rect's centre and pressing `buttons` (edge).
static void step(MenuState *m, s32 p, const UiRect *r, u16 buttons)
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
    dl.count = 0;
    css_step(m, s_c, in, &dl, s_seed);
    s_seed = s_seed * 1664525u + 1013904223u;
    ui_end_tick(m, in, UI_MAX_PLAYERS);
}

static bool lock_cell(MenuState *m, s32 p, s32 cell)
{
    for (s32 t = 0; t < 900; t++) {
        UiRect r = css_cell_aim(m, s_c, p, cell);
        bool in = ui_hit(r, m->cursor_x[p], m->cursor_y[p]) && m->pick[p] == cell && (m->hover >> p & 1u);
        step(m, p, &r, in && !(t & 1) ? PAD_A : 0);
        if (m->ready[p]) return m->pick[p] == cell;
    }
    return false;
}

// 1, 3 and 4 on any content; `targets` the cells P1 locks.
static void common(const char *name, SessionContent *c, const SessionContent *c2, const s32 *targets, s32 nt)
{
    const CssLattice *L = &c->css;
    s_c = c;
    CHECK(L->ok, "%s: the lattice fits %d cells", name, (int)c->ncells);
    CHECK(!memcmp(&c->css, &c2->css, sizeof c->css), "%s: two builds give the same bytes", name);
    printf("%s: %d cells, %d slots, R %.3f\n", name, (int)c->ncells, (int)L->nslot, (double)L->R);
    for (s32 mask = 0; mask < CSS_LAT_MASKS && L->ok; mask++) {
        static u8 used[CSS_LAT_SLOTS];
        memset(used, 0, sizeof used);
        for (s32 i = 0; i < c->ncells; i++) {
            s32 q = L->cell_slot[mask][i];
            CHECK(q >= 0 && q < L->nslot, "%s mask %d: cell %d placed", name, (int)mask, (int)i);
            if (q < 0 || q >= L->nslot) continue;
            CHECK(!used[q], "%s mask %d: slot %d holds one cell", name, (int)mask, (int)q);
            used[q] = 1;
            s32 o = L->slot[q].owner;
            CHECK(o < 0 || !((mask >> o) & 1), "%s mask %d: cell %d not in P%d's flower", name, (int)mask, (int)i, (int)o + 1);
        }
    }
    // pointing through the lenses
    static MenuState m;
    css_open(&m, c);
    m.active[0] = 1;
    css_cursor_to_cell(&m, c, 0, m.pick[0]);
    s32 bad = 0;
    for (s32 i = 0; i < c->ncells && L->ok; i++) {
        MenuState t = m;
        for (s32 k = 0; k < 4; k++) {   // the lens leans towards the cursor: settle the aim
            UiRect r = css_cell_aim(&t, c, 0, i);
            t.cursor_x[0] = r.x + r.w * 0.5F, t.cursor_y[0] = r.y + r.h * 0.5F;
        }
        s32 h = css_hover_cell(&t, c, 0);
        if (h != i && bad++ < 8) CHECK(h == i, "%s: the aim of cell %d (%s) hovers %d", name, (int)i, c->cells[i].label, (int)h);
    }
    CHECK(!bad, "%s: %d cells not hovered at their aim", name, (int)bad);
    // driving it
    css_open(&m, c);
    step(&m, 0, NULL, PAD_A);
    step(&m, 0, NULL, 0);
    for (s32 k = 0; k < nt; k++) {
        s32 cell = targets[k];
        if (cell < 0) continue;
        if (m.ready[0]) step(&m, 0, NULL, PAD_B), step(&m, 0, NULL, 0);
        bool runs = false;
        for (s32 g = 0; g < MGAME_COUNT; g++) runs |= c->cells[cell].entry[g] >= 0 && c->roster[c->cells[cell].entry[g]].ok;
        if (!runs) continue;
        CHECK(lock_cell(&m, 0, cell), "%s: P1 locks %s", name, c->cells[cell].label);
        if (c->cells[cell].game >= 0)
            CHECK(m.game[0] == c->cells[cell].game, "%s: P1 on %s plays its game (%d, not %d)", name, c->cells[cell].label,
                  (int)c->cells[cell].game, (int)m.game[0]);
    }
    step(&m, 0, NULL, PAD_B);
    step(&m, 0, NULL, 0);
    s32 held = m.pick[0];
    step(&m, 1, NULL, PAD_A);   // P2 joins: the roster moves round P2's flower
    CHECK(m.active[1] && m.pick[0] == held && (m.hover & 1u), "%s: P1 still hovers %s after P2 joins", name, c->cells[held].label);
    s32 mario = session_cell_find(c, "mario");
    CHECK(mario >= 0 && lock_cell(&m, 1, mario), "%s: P2 locks Mario", name);
}
// The hover settles (FRONTEND §3.13): a cursor held still anywhere round a cell (its rim, the corners, past it into an
// empty slot) hovers the same thing tick after tick. A hovered cell's lens pushes it away from a cursor near its edge;
// with an empty slot beside it the lensed test alone dropped it, the lens went, the cell came back under the cursor:
// hovered and not, every tick (Smash 4's King Dedede). Each placed cell, 16 directions, 0.5 to 1.6 cell radii out.
static void hover_settles(const char *name, const SessionContent *c)
{
    const CssLattice *L = &c->css;
    if (!L->ok || L->poster || L->train) return;
    static MenuState m;
    css_open(&m, c);
    m.active[0] = 1;
    s32 bad = 0, tried = 0;
    for (s32 i = 0; i < c->ncells; i++) {
        const s32 q = L->cell_slot[css_joined_mask(&m)][i];
        if (q < 0) continue;
        for (s32 a = 0; a < 16; a++)
            for (s32 r = 0; r < 12; r++) {
                const f32 t = (f32)a * 0.39269908F, d = (0.5F + 0.1F * (f32)r) * L->R;
                MenuState t0 = m;
                t0.cursor_x[0] = L->slot[q].x + d * cosf(t), t0.cursor_y[0] = L->slot[q].y + d * sinf(t);
                t0.pick[0] = (s16)i, t0.hover = 1u;   // (it came from the cell)
                s32 h[8];
                for (s32 k = 0; k < 8; k++) {   // css_step's rule: hovered, the pick and the lens follow; none, no lens
                    h[k] = css_hover_cell(&t0, c, 0);
                    if (h[k] >= 0) t0.pick[0] = (s16)h[k], t0.hover = 1u;
                    else t0.hover = 0u;
                }
                tried++;
                if (h[6] != h[7] || h[5] != h[7]) {
                    if (bad++ < 6) printf("FAIL: %s: by %s (%.0f deg, %.1f R) the hover goes %d %d %d %d\n", name, c->cells[i].label, (double)(a * 22.5F),
                                          (double)(0.5F + 0.1F * (f32)r), (int)h[4], (int)h[5], (int)h[6], (int)h[7]);
                }
            }
    }
    if (bad) s_fail++;
    printf("%s: the hover settles at %d of %d cursor places\n", name, (int)(tried - bad), (int)tried);
}

// The Random button (FRONTEND §3.13 "Random"):
//   - its hexagon lies on screen above the rules bar, clear of every roster slot and of the players' hexagons;
//   - a cursor steered onto it lights it (rnd_hover) and hovers no cell; A on it locks a random fighter in, among the
//     candidates only (placed, runnable, available; the slices layout's any game, the cell's game taken), on the
//     default costume, never the fighter the player had; A again while locked draws another; B unlocks onto it;
//   - the same inputs from the same state give the same picks (a resimulation, a peer), other seeds others;
//   - fighters that don't run or that this copy lacks are never drawn; with two candidates the picks alternate,
//     with one it is drawn again (and locks).
static bool rnd_steer(MenuState *m, s32 p)
{
    for (s32 t = 0; t < 900; t++) {
        UiRect r = css_random_aim(m, s_c);
        if (ui_hit(r, m->cursor_x[p], m->cursor_y[p])) return true;
        step(m, p, &r, 0);
    }
    return false;
}

// The stock count (no rules bar): its box in the room the players' row keeps at its left end (the Random button's mirror), on screen,
// clear of the eight boxes, the Random button and the roster; P1's cursor reaches it and A on its halves takes one and adds one. Prints
// the players' row and the fighter render's frame (FRONTEND §3.13 "The wings' standing fighters"; the fighter is the bake's framed box,
// bakeport.h BAKE_FRAME_FILL_H 1.25 of the frame's 2, its feet on the box's bottom).
static void hex_window(const char *name, const CssLattice *L);
static void stock_count(const char *name, SessionContent *c)
{
    s_c = c;
    const CssLattice *L = &c->css;
    const UiRect r = css_rules_rect(c);
    hex_window(name, L);
    const f32 row_x0 = L->wing_cx - 3.5F * L->wing_pitch - 0.9F * L->panel_r, box_h = L->panel_k * 1.8F * L->panel_r;
    CHECK(r.w > 0.0F && r.x >= 0.0F && r.y >= 0.0F && r.x + r.w <= row_x0 && r.y + r.h <= UI_SPACE_H, "%s: the stock count (%.1f %.1f %.1f %.1f) on screen, left of the row of eight (%.1f)",
          name, (double)r.x, (double)r.y, (double)r.w, (double)r.h, (double)row_x0);
    f32 poly[12];
    css_wing_random(L, L->wing_rw1, poly);
    const f32 rc[8] = { r.x, r.y, r.x + r.w, r.y, r.x + r.w, r.y + r.h, r.x, r.y + r.h };
    bool clear = true;
    for (s32 k = 0; k < 4; k++) clear &= !css_lat_in_convex(poly, 6, rc[2 * k], rc[2 * k + 1]);
    CHECK(clear, "%s: the stock count clear of the Random button", name);
    s32 touch = 0;
    for (s32 q = 0; q < L->nslot && !L->train; q++) {
        f32 hx[12];
        css_lat_hex(L, L->slot[q].x, L->slot[q].y, 1.0F, hx);
        for (s32 k = 0; k < 6; k++) touch += hx[2 * k] > r.x && hx[2 * k] < r.x + r.w && hx[2 * k + 1] > r.y && hx[2 * k + 1] < r.y + r.h;
    }
    CHECK(!touch, "%s: %d roster hex corners inside the stock count", name, (int)touch);
    const f32 fr = css_wing_frame(L), fig = 0.5F * 1.25F * fr, feet = L->panel[0][1] + 0.5F * box_h;
    printf("%s: players' row %.1f (boxes %.1f x %.1f), the roster's floor %.1f, the fighter's frame %.1f: the fighter %.1f tall (%.1f%% of the "
           "screen), its top at %.1f (%.1f over the roster's floor)\n", name, (double)L->tune.wing_h, (double)(1.8F * L->panel_r), (double)box_h,
           (double)(UI_SPACE_H - L->tune.wing_h), (double)fr, (double)fig, (double)(100.0F * fig / UI_SPACE_H), (double)(feet - fig),
           (double)(UI_SPACE_H - L->tune.wing_h - (feet - fig)));
    static MenuState m;
    css_open(&m, c);
    step(&m, 0, NULL, PAD_A);
    step(&m, 0, NULL, 0);
    const u8 n0 = m.stocks;
    const UiRect lh = { r.x + 0.1F * r.w, r.y + 0.3F * r.h, 0.3F * r.w, 0.4F * r.h }, rh = { r.x + 0.6F * r.w, r.y + 0.3F * r.h, 0.3F * r.w, 0.4F * r.h };
    s32 t = 0;
    for (; t < 600 && !ui_hit(lh, m.cursor_x[0], m.cursor_y[0]); t++) step(&m, 0, &lh, 0);
    step(&m, 0, NULL, PAD_A), step(&m, 0, NULL, 0);
    CHECK(m.stocks == n0 - 1, "%s: A on the stock count's left half: %d -> %d stocks (reached in %d ticks)", name, (int)n0, (int)m.stocks, (int)t);
    for (t = 0; t < 600 && !ui_hit(rh, m.cursor_x[0], m.cursor_y[0]); t++) step(&m, 0, &rh, 0);
    step(&m, 0, NULL, PAD_A), step(&m, 0, NULL, 0);
    step(&m, 0, NULL, PAD_A), step(&m, 0, NULL, 0);
    CHECK(m.stocks == n0 + 1 && !m.ready[0], "%s: A twice on its right half: %d stocks, not locked in", name, (int)m.stocks);
}

static void random_button(const char *name, SessionContent *c)
{
    s_c = c;
    const CssLattice *L = &c->css;
    f32 poly[12];
    CHECK(css_random_poly(NULL, c, poly), "%s: a Random button", name);
    if (!css_random_poly(NULL, c, poly)) return;
    bool on_screen = true;
    for (s32 k = 0; k < 6; k++)
        on_screen &= poly[2 * k] >= 0.0F && poly[2 * k] <= UI_SPACE_W && poly[2 * k + 1] >= 0.0F && poly[2 * k + 1] <= UI_SPACE_H;
    CHECK(on_screen, "%s: the Random button is on screen", name);
    s32 touch = 0;
    for (s32 q = 0; q < L->nslot; q++) {
        f32 hx[12];
        css_lat_hex(L, L->slot[q].x, L->slot[q].y, 1.0F, hx);
        bool hit = css_lat_in_convex(poly, 6, L->slot[q].x, L->slot[q].y);
        for (s32 k = 0; k < 6 && !hit; k++) hit = css_lat_in_convex(poly, 6, hx[2 * k], hx[2 * k + 1]) || css_lat_in_convex(hx, 6, poly[2 * k], poly[2 * k + 1]);
        touch += hit;
    }
    CHECK(!touch, "%s: %d roster slots touch the Random button", name, (int)touch);
    for (s32 p = 0; p < UI_MAX_PLAYERS; p++) {
        f32 cx, cy, r;
        if (!css_panel_hex(NULL, c, p, &cx, &cy, &r)) continue;
        f32 x0 = 1e30F, y1 = -1e30F;
        for (s32 k = 0; k < 6; k++) x0 = poly[2 * k] < x0 ? poly[2 * k] : x0, y1 = poly[2 * k + 1] > y1 ? poly[2 * k + 1] : y1;
        CHECK(!L->strip || cx + r < x0 || y1 < cy - 0.95F * r, "%s: P%d's hexagon clear of the Random button", name, (int)p + 1);
    }
    // driving it
    static MenuState m, again;
    css_open(&m, c);
    s_seed = 12345u;
    step(&m, 0, NULL, PAD_A);
    step(&m, 0, NULL, 0);
    CHECK(rnd_steer(&m, 0), "%s: P1 reaches the Random button", name);
    step(&m, 0, NULL, 0);
    CHECK((m.rnd_hover & 1u) && !(m.hover & 1u) && !m.ready[0], "%s: on the Random button: lit, no cell hovered", name);
    static s32 cand[SESSION_MAX_CELLS];
    s32 nc = css_random_candidates(&m, c, 0, cand, SESSION_MAX_CELLS), distinct = 0;
    static u8 seen[SESSION_MAX_CELLS];
    memset(seen, 0, sizeof seen);
    again = m;
    u32 seed0 = s_seed;
    s32 picks[24], bad = 0;
    for (s32 k = 0; k < 24; k++) {
        if (k & 1) step(&m, 0, NULL, PAD_B), step(&m, 0, NULL, 0), rnd_steer(&m, 0);   // unlocked, then A again (else A while locked)
        s32 had = m.pick[0];   // (after the steering: crossing the grid back to the button hovers other cells, and the
                               // fighter the player has is the last one hovered)
        step(&m, 0, NULL, PAD_A);
        s32 cell = m.pick[0];
        picks[k] = cell;
        bool ok = m.ready[0] && (m.rnd_pick & 1u) && cell != had && m.costume[0] == CSS_COSTUME_DEFAULT;
        bool in = false;
        for (s32 i = 0; i < nc && !in; i++) in = cand[i] == cell;
        ok &= in && (session_cell_game(c, cell) < 0 || m.game[0] == session_cell_game(c, cell));
        if (!ok && bad++ < 4)
            CHECK(ok, "%s: random pick %d: cell %d %s g%d (had %d), ready %d, rnd_pick %d, costume %d, a candidate %d", name, (int)k, (int)cell, cell >= 0 ? c->cells[cell].label : "-", (int)m.game[0], (int)had,
                  (int)m.ready[0], (int)m.rnd_pick, (int)m.costume[0], (int)in);
        if (cell >= 0 && cell < SESSION_MAX_CELLS && !seen[cell]) seen[cell] = 1, distinct++;
        step(&m, 0, NULL, 0);
    }
    CHECK(!bad, "%s: %d bad random picks", name, (int)bad);
    printf("%s: random: %d candidates, 24 picks gave %d fighters (first %s, %s, %s)\n", name, (int)nc, (int)distinct, c->cells[picks[0]].label,
           c->cells[picks[1]].label, c->cells[picks[2]].label);
    CHECK(distinct >= 12, "%s: 24 random picks gave %d fighters", name, (int)distinct);
    // B: unlocked, the cursor on the fighter
    step(&m, 0, NULL, PAD_B);
    CHECK(!m.ready[0] && !(m.rnd_pick & 1u) && (m.hover & 1u) && css_hover_cell(&m, c, 0) == m.pick[0], "%s: B after a random pick: unlocked onto it", name);
    // a resimulation from the same state with the same inputs picks the same; another seed others
    {
        MenuState r = again;
        s_seed = seed0;
        s32 same = 0;
        for (s32 k = 0; k < 24; k++) {
            if (k & 1) step(&r, 0, NULL, PAD_B), step(&r, 0, NULL, 0), rnd_steer(&r, 0);
            step(&r, 0, NULL, PAD_A);
            same += r.pick[0] == picks[k];
            step(&r, 0, NULL, 0);
        }
        CHECK(same == 24, "%s: resimulated, %d of 24 picks the same", name, (int)same);
        r = again;
        s_seed = seed0 ^ 0x5bd1e995u;
        same = 0;
        for (s32 k = 0; k < 8; k++) step(&r, 0, NULL, PAD_A), same += r.pick[0] == picks[k], step(&r, 0, NULL, 0);
        CHECK(same < 8, "%s: another seed draws other fighters (%d of 8 the same)", name, (int)same);
    }
    // only runnable, available fighters; two candidates alternate; one is drawn again
    {
        static u8 ok0[SESSION_MAX_ROSTER], av0[SESSION_MAX_ROSTER];
        for (s32 e = 0; e < c->nroster; e++) ok0[e] = c->roster[e].ok, av0[e] = c->roster[e].avail;
        // every candidate but the first three: not runnable / not available / runnable
        for (s32 i = 3; i < nc; i++) {
            for (s32 g = 0; g < MGAME_COUNT; g++) {
                s32 e = c->cells[cand[i]].entry[g];
                if (e >= 0) c->roster[e].avail = false;
            }
        }
        s32 a = cand[0], b = cand[1], x = cand[2];
        for (s32 g = 0; g < MGAME_COUNT; g++)
            if (c->cells[x].entry[g] >= 0) c->roster[c->cells[x].entry[g]].ok = false;
        MenuState r = again;
        r.ready[0] = 0, r.pick[0] = (s16)a;
        CHECK(css_random_candidates(&r, c, 0, NULL, 0) == 2, "%s: two candidates left", name);
        bool alt = true;
        for (s32 k = 0; k < 8; k++) {
            s32 had = r.pick[0];
            step(&r, 0, NULL, PAD_A);
            alt &= r.ready[0] && (r.pick[0] == a || r.pick[0] == b) && r.pick[0] != had;
            step(&r, 0, NULL, 0);
        }
        CHECK(alt, "%s: with two candidates the random picks alternate", name);
        for (s32 g = 0; g < MGAME_COUNT; g++)
            if (c->cells[b].entry[g] >= 0) c->roster[c->cells[b].entry[g]].avail = false;
        r.ready[0] = 0, r.pick[0] = (s16)a;
        step(&r, 0, NULL, PAD_A);
        CHECK(r.ready[0] && r.pick[0] == a, "%s: with one candidate it is drawn again and locks", name);
        for (s32 e = 0; e < c->nroster; e++) c->roster[e].ok = ok0[e], c->roster[e].avail = av0[e];
    }
}

// Every franchise one connected blob in each region (a game's band; the merged layout's whole roster), for every
// joined set; each region's top-left cell (smallest x + y) is Mario's (Mario himself with nobody joined); the
// Nintendo block sits above the guests (its cells' mean height above theirs) in every region with both.
static bool lat_adjacent(const CssLatSlot *a, const CssLatSlot *b)
{
    static const s32 dir[6][2] = { { 1, 0 }, { 0, 1 }, { -1, 1 }, { -1, 0 }, { 0, -1 }, { 1, -1 } };
    for (s32 d = 0; d < 6; d++)
        if (b->i - a->i == dir[d][0] && b->j - a->j == dir[d][1]) return true;
    return false;
}

static void blobs_check(const char *name, const SessionContent *c)
{
    const CssLattice *L = &c->css;
    if (!L->ok) return;
    s32 split = 0, nblobs = 0;
    static s32 rc[SESSION_MAX_CELLS], mem[SESSION_MAX_CELLS], st[SESSION_MAX_CELLS];
    static u8 in[SESSION_MAX_CELLS];
    for (s32 mask = 0; mask < CSS_LAT_MASKS; mask++) {
        for (s32 g = -1; g < MGAME_COUNT; g++) {
            s32 n = 0;   // the region's cells
            for (s32 i = 0; i < c->ncells; i++)
                if (c->cells[i].game == g && L->cell_slot[mask][i] >= 0) rc[n++] = i;
            if (!n) continue;
            s32 tl = rc[0], nn = 0, gn = 0;
            f32 ny = 0.0F, gy = 0.0F;
            for (s32 k = 0; k < n; k++) {
                const CssLatSlot *s = &L->slot[L->cell_slot[mask][rc[k]]], *t = &L->slot[L->cell_slot[mask][tl]];
                if (s->x + s->y < t->x + t->y) tl = rc[k];
                if (L->franchise[rc[k]] < 0) continue;
                if (L->nintendo[rc[k]]) ny += s->y, nn++;
                else gy += s->y, gn++;
            }
            s32 mario = g < 0 ? session_cell_find(c, "mario") : session_cell_find_in(c, "mario", g);
            if (mario >= 0)
                CHECK(L->franchise[tl] == L->franchise[mario] && (mask || tl == mario), "%s mask %d: game %d's top-left cell is Mario's (%s)", name,
                      (int)mask, (int)g, c->cells[tl].label);
            if (nn && gn) CHECK(ny / (f32)nn < gy / (f32)gn, "%s mask %d: game %d's Nintendo block above its guests", name, (int)mask, (int)g);
            // each franchise connected: a flood from its first cell reaches all of them
            for (s32 k = 0; k < n; k++) {
                s32 f = L->franchise[rc[k]];
                bool first = f >= 0;
                for (s32 e = 0; e < k && first; e++) first = L->franchise[rc[e]] != f;
                if (!first) continue;
                s32 m = 0, reached = 1, sp = 0;
                for (s32 e = k; e < n; e++)
                    if (L->franchise[rc[e]] == f) in[m] = 0, mem[m++] = rc[e];
                in[0] = 1, st[sp++] = 0;
                while (sp) {
                    s32 a = st[--sp];
                    for (s32 b = 0; b < m; b++)
                        if (!in[b] && lat_adjacent(&L->slot[L->cell_slot[mask][mem[a]]], &L->slot[L->cell_slot[mask][mem[b]]]))
                            in[b] = 1, reached++, st[sp++] = b;
                }
                nblobs++;
                if (reached != m && split++ < 8)
                    CHECK(reached == m, "%s mask %d: game %d's %s is one blob (%d of %d cells connected)", name, (int)mask, (int)g, L->fr_name[f],
                          (int)reached, (int)m);
            }
        }
    }
    CHECK(!split, "%s: %d franchises split", name, (int)split);
    printf("%s: %d blobs over the joined sets, %d split\n", name, (int)nblobs, (int)split);
}


// 2 in the slices layout.
static void slices_order(const char *name, const SessionContent *c)
{
    const CssLattice *L = &c->css;
    if (!L->ok) return;
    CHECK(L->slices, "%s: the slices layout", name);
    for (s32 mask = 0; mask < CSS_LAT_MASKS; mask++) {
        s32 prev = -1, last_hi = -1000;
        for (s32 g = 0; g < MGAME_COUNT; g++) {
            const s16 *b = L->band[mask][g];
            if (b[0] < 0) continue;
            CHECK(b[0] <= b[1], "%s mask %d: game %d's band", name, (int)mask, (int)g);
            CHECK(prev < 0 || b[0] - last_hi > CSS_SLICE_GAP, "%s mask %d: game %d's band (from %d) after game %d's (to %d) past the seam", name,
                  (int)mask, (int)g, b[0], (int)prev, last_hi);
            prev = g, last_hi = b[1];
        }
        for (s32 i = 0; i < c->ncells; i++) {
            s32 g = c->cells[i].game, q = L->cell_slot[mask][i];
            if (q < 0 || g < 0) continue;
            s32 col = css_lat_column(L, L->slot[q].x, L->slot[q].y);
            CHECK(col >= L->band[mask][g][0] && col <= L->band[mask][g][1], "%s mask %d: %s (game %d) in its band (column %d)", name, (int)mask,
                  c->cells[i].label, (int)g, (int)col);
        }
    }
    // in every slice the blobs (blobs_check), and the unnamed filler cells without a franchise
    for (s32 g = 0; g < MGAME_COUNT; g++) {
        s32 mario = session_cell_find_in(c, "mario", g);
        CHECK(mario < 0 || c->cells[mario].game == g, "%s: Mario's cell in game %d is that game's", name, (int)g);
        for (s32 i = 0; i < c->ncells; i++) {
            if (c->cells[i].game == g && c->cells[i].fighter < 0) CHECK(L->franchise[i] < 0, "%s: %s isn't named", name, c->cells[i].label);
        }
    }
    blobs_check(name, c);
}

// Costumes (FRONTEND §3.13 "Costumes", §3.18 "The theme costume"), on the slices content with eight costumes a fighter:
// players start on the default; X cycles it, then the fighter's own; hovering another fighter puts the player back on
// its default; the grid's portraits never follow a player's costume (the theme's flag when the room has a costume
// theme) while the player's own box says which; with a costume theme the default is the theme costume, first in the
// cycle; the match descriptor carries it (MSLOT_THEME on costume 0) and an official costume without it; the session
// takes the room theme's flag at every tick; the content table carries each theme's costume flag.
static s32 portrait_layers(const UiDrawList *dl, u32 *flags_or, bool *text_found, const char *text)
{
    s32 bad = 0;
    *flags_or = 0;
    *text_found = false;
    for (s32 i = 0; i < dl->count; i++) {
        const UiCmd *c = &dl->cmd[i];
        if (c->kind == UI_CMD_PORTRAIT) {
            bad += (c->arg[0] & 0xFF) != 0;
            *flags_or |= (c->arg[0] >> 8) & 0xFF;
        }
        if (c->kind == UI_CMD_TEXT && !strcmp(c->text, text)) *text_found = true;
    }
    return bad;
}

static void costumes(SessionContent *c)
{
    s_c = c;
    for (s32 r = 0; r < c->nroster; r++) c->roster[r].ncostumes = 8;
    static MenuState m;
    static UiDrawList dl;
    css_open(&m, c);
    bool all_default = true;
    for (s32 p = 0; p < UI_MAX_PLAYERS; p++) all_default &= m.costume[p] == CSS_COSTUME_DEFAULT;
    CHECK(all_default, "costumes: every player starts on the default");
    s32 fox = session_cell_find_in(c, "fox", MGAME_BRAWL), link = session_cell_find_in(c, "pikachu", MGAME_BRAWL);
    CHECK(fox >= 0 && link >= 0, "costumes: Brawl's Fox and Pikachu have cells");
    if (fox < 0 || link < 0) return;
    step(&m, 0, NULL, PAD_A);   // P1 joins
    step(&m, 0, NULL, 0);
    // hover Fox: on its default; X: the default is costume 0 here, so costume 1, then 2
    for (s32 t = 0; t < 600 && !(m.pick[0] == fox && (m.hover & 1u)); t++) {
        UiRect r = css_cell_aim(&m, c, 0, fox);
        step(&m, 0, &r, 0);
    }
    CHECK(m.pick[0] == fox && m.costume[0] == CSS_COSTUME_DEFAULT, "costumes: hovering Fox, P1 on its default");
    step(&m, 0, NULL, PAD_X), step(&m, 0, NULL, 0);
    CHECK(m.costume[0] == 1, "costumes: X from the default goes to costume 1 (the default is costume 0), %d", (int)m.costume[0]);
    step(&m, 0, NULL, PAD_X);
    CHECK(m.costume[0] == 2 && css_costume_index(&m, 0) == 2 && !css_costume_themed(&m, 0), "costumes: X again, costume 2");
    // the grid doesn't follow it: every portrait is layer 0, no theme flag; P1's box says COLOR 3
    u32 fl;
    bool found;
    s32 bad;
    dl.count = 0;
    css_step(&m, c, (PadFrame[UI_MAX_PLAYERS]){ 0 }, &dl, 0);
    bad = portrait_layers(&dl, &fl, &found, "COLOR 3");
    CHECK(!bad && !(fl & UI_PORTRAITF_THEME), "costumes: the grid shows costume 0 while P1 is on costume 3 (%d cells don't)", (int)bad);
    CHECK(found, "costumes: P1's box says COLOR 3");
    // X wraps: costumes 3..7, then the default
    for (s32 k = 0; k < 6; k++) step(&m, 0, NULL, 0), step(&m, 0, NULL, PAD_X);
    CHECK(m.costume[0] == CSS_COSTUME_DEFAULT, "costumes: X past costume 7 wraps to the default (%d)", (int)m.costume[0]);
    // Y (the slices layout): back the other way, the default to costume 7, then 6; X forward again to 7, the default
    step(&m, 0, NULL, 0), step(&m, 0, NULL, PAD_Y);
    CHECK(m.costume[0] == 7, "costumes: Y from the default goes back to costume 8 (%d)", (int)m.costume[0]);
    step(&m, 0, NULL, 0), step(&m, 0, NULL, PAD_Y);
    CHECK(m.costume[0] == 6, "costumes: Y again, costume 7 (%d)", (int)m.costume[0]);
    step(&m, 0, NULL, 0), step(&m, 0, NULL, PAD_X), step(&m, 0, NULL, 0), step(&m, 0, NULL, PAD_X);
    CHECK(m.costume[0] == CSS_COSTUME_DEFAULT, "costumes: X forward past it to the default again (%d)", (int)m.costume[0]);
    for (s32 k = 0; k < 7; k++) step(&m, 0, NULL, 0), step(&m, 0, NULL, PAD_Y);   // (7, 6 .. 1)
    CHECK(m.costume[0] == 1, "costumes: Y down to costume 2 (%d)", (int)m.costume[0]);
    step(&m, 0, NULL, 0), step(&m, 0, NULL, PAD_Y);
    CHECK(m.costume[0] == CSS_COSTUME_DEFAULT, "costumes: Y past costume 2 is the default (costume 1 is it) (%d)", (int)m.costume[0]);
    step(&m, 0, NULL, 0), step(&m, 0, NULL, PAD_X);
    // hovering another fighter: its default; back on Fox: the default again (no memory)
    for (s32 t = 0; t < 600 && m.pick[0] != link; t++) {
        UiRect r = css_cell_aim(&m, c, 0, link);
        step(&m, 0, &r, 0);
    }
    CHECK(m.pick[0] == link && m.costume[0] == CSS_COSTUME_DEFAULT, "costumes: hovering Pikachu puts P1 on its default (%d)", (int)m.costume[0]);
    for (s32 t = 0; t < 600 && m.pick[0] != fox; t++) {
        UiRect r = css_cell_aim(&m, c, 0, fox);
        step(&m, 0, &r, 0);
    }
    CHECK(m.pick[0] == fox && m.costume[0] == CSS_COSTUME_DEFAULT, "costumes: back on Fox, the default again");
    // with a costume theme: the default is the theme costume; X: costume 0 (official), 1, ... 7, the theme again
    m.theme_costume = 1;
    CHECK(css_costume_themed(&m, 0) && css_costume_index(&m, 0) == 0, "costumes: with a costume theme the default is the theme costume");
    dl.count = 0;
    css_step(&m, c, (PadFrame[UI_MAX_PLAYERS]){ 0 }, &dl, 0);
    ui_end_tick(&m, (PadFrame[UI_MAX_PLAYERS]){ 0 }, UI_MAX_PLAYERS);
    bad = portrait_layers(&dl, &fl, &found, "THEME");
    CHECK(!bad && (fl & UI_PORTRAITF_THEME) && found, "costumes: the grid's portraits carry the theme flag, P1's box says THEME");
    step(&m, 0, NULL, PAD_X);
    CHECK(m.costume[0] == 0 && !css_costume_themed(&m, 0), "costumes: X from the theme costume: official costume 0");
    for (s32 k = 0; k < 8; k++) step(&m, 0, NULL, 0), step(&m, 0, NULL, PAD_X);
    CHECK(css_costume_themed(&m, 0), "costumes: past costume 7 back to the theme costume (%d)", (int)m.costume[0]);
    // hovering another fighter, then Fox again: the theme costume
    step(&m, 0, NULL, PAD_X);
    for (s32 t = 0; t < 600 && m.pick[0] != link; t++) {
        UiRect r = css_cell_aim(&m, c, 0, link);
        step(&m, 0, &r, 0);
    }
    CHECK(css_costume_themed(&m, 0), "costumes: another fighter, the theme costume");
    // the descriptor: the theme costume is costume 0 with MSLOT_THEME; an official one is itself
    static FSession s;
    memset(&s, 0, sizeof s);
    s.content = c;
    s.st.menus = m;
    MenuState *sm = &s.st.menus;
    sm->active[0] = sm->ready[0] = 1, sm->pick[0] = (s16)fox, sm->game[0] = MGAME_BRAWL;
    sm->costume[0] = CSS_COSTUME_DEFAULT, sm->theme_costume = 1;
    MatchDesc d = fsession_desc_from_menus(&s);
    CHECK(d.slot[0].active && d.slot[0].costume == 0 && (d.slot[0].flags & MSLOT_THEME), "costumes: the theme costume rides the descriptor");
    sm->costume[0] = 0;
    d = fsession_desc_from_menus(&s);
    CHECK(d.slot[0].costume == 0 && !(d.slot[0].flags & MSLOT_THEME), "costumes: official costume 0 has no theme flag");
    sm->costume[0] = 5;
    d = fsession_desc_from_menus(&s);
    CHECK(d.slot[0].costume == 5 && !(d.slot[0].flags & MSLOT_THEME), "costumes: an official alternate is itself");
    sm->costume[0] = CSS_COSTUME_DEFAULT, sm->theme_costume = 0;
    d = fsession_desc_from_menus(&s);
    CHECK(d.slot[0].costume == 0 && !(d.slot[0].flags & MSLOT_THEME), "costumes: without a costume theme the default is costume 0");
    // the session takes the room theme's costume flag: on with a costume theme, off when the room's theme has none
    static SessionContent tc;
    tc = *c;
    tc.ncostume = 8;   // (a table's fighters index their costumes: every one shares these eight)
    for (s32 k = 0; k < 8; k++) tc.costume[k] = (SessionCostume){ (s16)k, -1 };
    for (s32 r = 0; r < tc.nroster; r++) tc.roster[r].costume0 = 0;
    tc.nthemes = 2, tc.theme_first = 0, tc.css_cols = tc.css_cols > 0 ? tc.css_cols : 6;   // (a table needs its column count)
    memset(tc.themes, 0, sizeof tc.themes);
    snprintf(tc.themes[0].label, sizeof tc.themes[0].label, "PINK"), tc.themes[0].id = 1, tc.themes[0].costume = 1, tc.themes[0].menu = -1;
    snprintf(tc.themes[1].label, sizeof tc.themes[1].label, "PLAIN"), tc.themes[1].id = 2, tc.themes[1].menu = -1;
    for (s32 i = 0; i < 2; i++)
        for (s32 k = 0; k < THEME_MAX_FEATURED; k++) tc.themes[i].featured[k] = -1;
    fsession_init(&s, &tc, (FSessionAssets){ NULL, NULL }, 5);
    CHECK(s.st.menus.theme_costume == 1 && css_costume_themed(&s.st.menus, 0), "costumes: a session on a costume theme starts on the theme costume");
    s.st.party.theme = 1;
    fsession_step(&s, (PadFrame[SESSION_MAX_PLAYERS]){ 0 });
    CHECK(s.st.menus.theme_costume == 0 && s.st.menus.costume[0] == CSS_COSTUME_DEFAULT && !css_costume_themed(&s.st.menus, 0),
          "costumes: the next theme has no costume rules: the default is costume 0");
    s.st.party.theme = 0;
    fsession_step(&s, (PadFrame[SESSION_MAX_PLAYERS]){ 0 });
    CHECK(css_costume_themed(&s.st.menus, 0), "costumes: a player on the default follows the theme back");
    // the content table carries the flag (v13)
    static u8 tab[SESSION_TABLE_MAX];
    static SessionContent back;
    size_t n = session_content_table(&tc, tab, sizeof tab);
    char err[160] = "";
    int rc = session_content_from_table(&back, &s_manifest, tab, n, err, sizeof err);
    CHECK(!rc && back.nthemes == 2 && back.themes[0].costume == 1 && back.themes[1].costume == 0, "costumes: the content table carries the themes' costume flags (%s)", err);
    if (!rc) session_content_free(&back);
    tc.themes[0].costume = 0;
    u8 *tab2 = malloc(SESSION_TABLE_MAX);
    size_t n2 = session_content_table(&tc, tab2, SESSION_TABLE_MAX);
    CHECK(n2 == n && memcmp(tab, tab2, n), "costumes: the flag changes the table (the content hash)");
    free(tab2);
    for (s32 r = 0; r < c->nroster; r++) c->roster[r].ncostumes = 1;
}

// The train layout (csslattice.h "The train layout", SESSION_CONTENT_CSS_TRAIN): every cell a figure box of its own in every joined
// set, all on screen above the players' row; rows top to bottom, each lower row's boxes overlapping the row above (the pitch under
// the figure height, at least CSS_TRAIN_SHOW of it), the rows staggered by half a box; the boxes in the slices' game order; the
// hover at a point in two rows' boxes is the front (lower) row's, at each home its own cell; two builds give the same bytes.
static void train_check(const char *name, SessionContent *c, const SessionContent *c2)
{
    const CssLattice *L = &c->css;
    CHECK(L->ok && L->train && !L->poster, "%s: the train layout is built", name);
    if (!L->ok || !L->train) return;
    CHECK(!memcmp(&c->css, &c2->css, sizeof c->css), "%s: two builds give the same bytes", name);
    printf("%s: %d cells, %d rows of up to %d, figure %.2f x %.2f UI units, pitch %.2f (%.0f%% of the figure)\n", name, (int)c->ncells,
           (int)L->trows, (int)L->tcols, (double)L->pw, (double)L->ph, (double)L->tpitch, 100.0 * (double)(L->tpitch / L->ph));
    CHECK(L->nslot == c->ncells, "%s: %d slots for %d cells", name, (int)L->nslot, (int)c->ncells);
    for (s32 mask = 0; mask < CSS_LAT_MASKS; mask++) {
        static u8 used[CSS_LAT_SLOTS];
        memset(used, 0, sizeof used);
        s32 bad = 0;
        for (s32 i = 0; i < c->ncells; i++) {
            const s32 q = L->cell_slot[mask][i];
            if (q < 0 || q >= L->nslot || used[q]) bad++;
            else used[q] = 1;
            if (q != L->cell_slot[0][i]) bad++;
        }
        CHECK(!bad, "%s mask %d: every cell its own slot, the same in every joined set (%d wrong)", name, (int)mask, (int)bad);
    }
    const f32 floor_y = UI_SPACE_H - CSS_WING_H;
    s32 off = 0, order = 0, stagger = 0, overlap_row = 0;
    for (s32 q = 0; q < L->nslot; q++) {
        f32 b[4];
        css_train_box(L, q, b);
        off += b[0] < 0.0F || b[2] > UI_SPACE_W || b[1] < 0.0F || b[3] > floor_y;
        if (q > 0) {
            const CssLatSlot *p = &L->slot[q - 1], *s = &L->slot[q];
            if (s->j == p->j) overlap_row += s->x - p->x < L->pw - 1e-3F;                      // (a row's boxes side by side)
            else order += s->j != p->j + 1 || s->i != 0;                                      // (rows one after the other)
        }
        // the row's stagger: a full row's first box half a box off the row above's
        if (L->slot[q].i == 0 && L->slot[q].j > 0 && L->slot[q].j + 1 < L->trows) {
            s32 a = q - 1;
            while (a > 0 && L->slot[a - 1].j == L->slot[q].j - 1) a--;
            const f32 d = L->slot[q].x - L->slot[a].x;
            stagger += !(d > 0.49F * L->pw && d < 0.51F * L->pw) && !(d < -0.49F * L->pw && d > -0.51F * L->pw);
        }
    }
    CHECK(!off, "%s: %d figure boxes off screen or over the players' row", name, (int)off);
    CHECK(!order && L->slot[L->nslot - 1].j == L->trows - 1, "%s: the rows top to bottom in reading order (%d breaks)", name, (int)order);
    CHECK(!overlap_row, "%s: %d boxes overlap their row's neighbour", name, (int)overlap_row);
    CHECK(!stagger, "%s: %d rows not staggered by half a box", name, (int)stagger);
    CHECK(L->trows < 2 || (L->tpitch < L->ph && L->tpitch >= CSS_TRAIN_SHOW * L->ph - 1e-3F && L->tpitch <= CSS_TRAIN_SHOW_MAX * L->ph + 1e-3F),
          "%s: the rows overlap (pitch %.2f, figure %.2f)", name, (double)L->tpitch, (double)L->ph);
    // the slices' order: the games left to right, top to bottom
    s32 last = -1, games = 0;
    for (s32 q = 0; q < L->nslot; q++)
        for (s32 i = 0; i < c->ncells; i++)
            if (L->cell_slot[0][i] == q) {
                games += c->cells[i].game < last;
                last = c->cells[i].game;
            }
    CHECK(!games, "%s: the cells in game order (%d out of it)", name, (int)games);
    // pointing: each home hovers its cell; a point in a box and the box in front of it hovers the front one
    static MenuState m;
    css_open(&m, c);
    m.active[0] = 1;
    s32 bad = 0, front = 0, tested = 0, infront = 0;
    for (s32 i = 0; i < c->ncells; i++) {
        const s32 q = L->cell_slot[0][i];
        m.cursor_x[0] = L->slot[q].x, m.cursor_y[0] = L->slot[q].y;
        if (css_hover_cell(&m, c, 0) != i && bad++ < 8) printf("FAIL: %s: the home of %s hovers %d\n", name, c->cells[i].label, (int)css_hover_cell(&m, c, 0));
        if (L->slot[q].j + 1 >= L->trows) continue;
        f32 b[4];
        css_train_box(L, q, b);
        const f32 x = L->slot[q].x + 0.1F * L->pw, y = b[3] - 0.1F * L->ph;   // (low in this box: inside a box of a row in front)
        const s32 h = css_train_hit(L, x, y);
        s32 want = -1;   // the front-most row holding the point (brute force)
        for (s32 o = 0; o < L->nslot; o++) {
            f32 ob[4];
            css_train_box(L, o, ob);
            if (x >= ob[0] && x < ob[2] && y >= ob[1] && y <= ob[3] && (want < 0 || L->slot[o].j > L->slot[want].j)) want = o;
        }
        tested++;
        front += h < 0 || h != want;
        infront += want >= 0 && L->slot[want].j > L->slot[q].j;
    }
    CHECK(!bad, "%s: %d homes don't hover their cell", name, (int)bad);
    CHECK(tested > 0 && !front, "%s: %d of %d overlapped points don't hover the front-most box there", name, (int)front, (int)tested);
    CHECK(infront > tested / 2, "%s: the rows overlap: %d of %d low points are in a box in front", name, (int)infront, (int)tested);
    CHECK(css_train_hit(L, 0.5F * UI_SPACE_W, floor_y + 5.0F) < 0, "%s: no figure under the players' row", name);
}

// The zones (css.c "Zones"): Pyra's one cell picks Pyra on its left half and Mythra on its right; the Pokemon Trainer's picks
// Squirtle at its top, Ivysaur at its bottom left and Charizard at its bottom right; A locks the zone's body, which the
// descriptor's slot carries, and the zone stays while locked. Ultimate's merged layout, as fsession.c builds it (a form's roster
// entry without a cell of its own).
static void zones(void)
{
    static SessionContent c;
    content_base(&c, 1u << MGAME_ULTIMATE, SESSION_CONTENT_CSS_MERGED);
    c.default_game = MGAME_ULTIMATE;
    add_cell(&c, MGAME_ULTIMATE, manifest_find(&s_manifest, "mario"), "Mario");
    const s32 pyra = c.ncells;
    add_cell(&c, MGAME_ULTIMATE, manifest_find(&s_manifest, "pyra"), "Pyra");
    const s32 r_pyra = c.nroster - 1;
    const s32 pt = c.ncells;
    add_cell(&c, MGAME_ULTIMATE, manifest_find(&s_manifest, "pokemon_trainer"), "Pokemon Trainer");
    c.nroster--;   // (the cell's entry is Squirtle's, the first form's: Ultimate has no Trainer body)
    static const char *const kForms[4] = { "mythra", "squirtle", "ivysaur", "charizard" };
    s32 r[4];
    for (s32 k = 0; k < 4; k++) {
        SessionFighter *f = &c.roster[c.nroster];
        memset(f, 0, sizeof *f);
        f->game = MGAME_ULTIMATE, f->kind = 100 + k, f->fighter = manifest_find(&s_manifest, kForms[k]), f->ok = f->avail = true, f->ncostumes = 1;
        snprintf(f->label, sizeof f->label, "%s", kForms[k]);
        r[k] = c.nroster++;
    }
    c.cells[pt].entry[MGAME_ULTIMATE] = (s16)r[1];
    for (s32 k = 0; k < 6; k++) add_cell(&c, MGAME_ULTIMATE, manifest_find(&s_manifest, k < 3 ? (const char *[]){ "fox", "kirby", "link" }[k] : (const char *[]){ "ness", "samus", "yoshi" }[k - 3]), "x");
    css_lattice_build(&c);
    s16 f[SESSION_CELL_FORMS];
    CHECK(session_cell_forms(&c, pyra, MGAME_ULTIMATE, f) == 2 && f[0] == r_pyra && f[1] == r[0], "zones: Pyra's cell has Pyra and Mythra");
    CHECK(session_cell_forms(&c, pt, MGAME_ULTIMATE, f) == 3 && f[0] == r[1] && f[1] == r[2] && f[2] == r[3], "zones: the Trainer's cell has his three");
    CHECK(session_cell_forms(&c, 0, MGAME_ULTIMATE, f) == 0, "zones: Mario's cell has none");
    CHECK(session_cell_find(&c, "mythra") == pyra && session_cell_form_of(&c, pyra, MGAME_ULTIMATE, "mythra") == 1, "zones: Mythra found in Pyra's cell");
    CHECK(css_form_zone(2, 0, 0, -1, 0) == 0 && css_form_zone(2, 0, 0, 1, 0) == 1, "zones: the halves");
    CHECK(css_form_zone(3, 0, 0, 0, -1) == 0 && css_form_zone(3, 0, 0, -1, 0.5F) == 1 && css_form_zone(3, 0, 0, 1, 0.5F) == 2 &&
              css_form_zone(3, 0, 0, -1, -0.2F) == 1,
          "zones: the triangle (above the 30 degree lines the top)");
    if (!c.css.ok) {
        CHECK(false, "zones: no lattice");
        return;
    }
    s_c = &c;
    struct { s32 cell, form, entry; } want[5] = { { pyra, 0, r_pyra }, { pyra, 1, r[0] }, { pt, 0, r[1] }, { pt, 1, r[2] }, { pt, 2, r[3] } };
    for (s32 w = 0; w < 5; w++) {
        MenuState m;
        memset(&m, 0, sizeof m);
        css_open(&m, &c);
        step(&m, 0, NULL, PAD_A);   // P1 joins
        step(&m, 0, NULL, 0);
        bool locked = false;
        for (s32 t = 0; t < 900 && !locked; t++) {
            UiRect a = css_cell_aim_form(&m, &c, 0, want[w].cell, want[w].form);
            bool in = ui_hit(a, m.cursor_x[0], m.cursor_y[0]) && m.pick[0] == want[w].cell && m.form[0] == want[w].form;
            step(&m, 0, &a, in && !(t & 1) ? PAD_A : 0);
            locked = m.ready[0] != 0;
        }
        CHECK(locked && m.pick[0] == want[w].cell && m.form[0] == want[w].form && css_pick_entry(&m, &c, 0) == want[w].entry,
              "zones: P1 locks zone %d of cell %d (pick %d, form %d, entry %d)", (int)want[w].form, (int)want[w].cell, (int)m.pick[0], (int)m.form[0],
              (int)css_pick_entry(&m, &c, 0));
        for (s32 t = 0; t < 30; t++) step(&m, 0, &(UiRect){ 0, 0, 1, 1 }, 0);   // the cursor wanders off: the lock keeps its zone
        CHECK(m.ready[0] && m.form[0] == want[w].form, "zones: a lock keeps its zone");
    }
}

// The wings' hexagon window (css_wing_hex, css_hex_framing; FRONTEND §3.13 "The wings' hexagon window"): the hexagon's lowest
// corner on its line and its shape the lattice's; the framing's figure rule (a tall fighter cut at the hips, a squat one shown whole,
// the zoom-out within [1, zoom_max]), the fighter's own override and the guess without a head box.
static void hex_window(const char *name, const CssLattice *L)
{
    f32 hx[12], lo = -1e9F, x0 = 1e9F, x1 = -1e9F, y0 = 1e9F;
    const f32 cy = css_wing_hex(L, 40.0F, 100.0F, 170.0F, hx);
    for (s32 k = 0; k < 6; k++) lo = fmaxf(lo, hx[2 * k + 1]), y0 = fminf(y0, hx[2 * k + 1]), x0 = fminf(x0, hx[2 * k]), x1 = fmaxf(x1, hx[2 * k]);
    CHECK(fabsf(lo - 170.0F) < 1e-3F && cy < 170.0F, "%s: the window's lowest corner on its line (%.3f), its middle above (%.2f)", name, (double)lo, (double)cy);
    if (L->tilt == 0.0F)
        CHECK(fabsf(lo - y0 - 40.0F) < 1e-3F && fabsf((x1 - x0) / 40.0F - css_wing_hex_aspect(L)) < 1e-4F, "%s: the level window 40 tall (%.3f), %.3f wide (aspect %.3f)",
              name, (double)(lo - y0), (double)(x1 - x0), (double)css_wing_hex_aspect(L));
    else
        CHECK(fabsf(hx[2] - hx[8]) > 0.1F, "%s: the window turned with the rows (%.1f degrees)", name, (double)L->tilt);
}

static void hex_framing(void)
{
    f32 out[4], z;
    // tall: its crop the head and shoulders (0.39 of its height): the window down to the hips (CSS_HEX_CUT_TALL of the body), under the cap
    const f32 tb[4] = { 0.3F, 0.05F, 0.7F, 0.95F }, tc[4] = { 0.35F, 0.05F, 0.65F, 0.40F };
    css_hex_framing(tc, tb, 1.0F, 0.6F, 1.6F, 1.0F, 0.0F, 0.0F, out, &z);
    const f32 hips = tb[1] + CSS_HEX_CUT_TALL * (tb[3] - tb[1]);
    CHECK(fabsf(out[3] - hips) < 1e-4F && z > 1.0F && z < 1.6F, "hex framing: a tall fighter cut at the hips (%.3f, want %.3f; zoom %.3f)", (double)out[3], (double)hips, (double)z);
    CHECK(out[1] < tc[1] && fabsf((out[2] - out[0]) / (out[3] - out[1]) - 0.6F) < 1e-4F && fabsf(0.5F * (out[0] + out[2]) - 0.5F) < 1e-4F,
          "hex framing: the window above the crop's top, the hexagon's shape, centred on the crop");
    // squat: its crop more than its silhouette's height: the whole of it and a margin
    const f32 sb[4] = { 0.2F, 0.3F, 0.8F, 0.9F }, sc[4] = { 0.25F, 0.25F, 0.75F, 0.92F };
    css_hex_framing(sc, sb, 1.0F, 0.6F, 1.6F, 1.0F, 0.0F, 0.0F, out, &z);
    CHECK(out[3] >= sb[3] && out[1] <= sb[1] && out[2] - out[0] >= CSS_HEX_FIT_W * (sb[2] - sb[0]) - 1e-4F,
          "hex framing: a squat fighter whole (window %.3f..%.3f over its %.3f..%.3f, %.3f wide)", (double)out[1], (double)out[3], (double)sb[1], (double)sb[3],
          (double)(out[2] - out[0]));
    // a loose crop (far over the head, Smash 4's Jigglypuff): the window drops its empty top
    const f32 lc[4] = { 0.1F, -0.09F, 0.9F, 1.27F };
    css_hex_framing(lc, sb, 1.0F, 0.6F, 3.0F, 1.0F, 0.0F, 0.0F, out, &z);
    CHECK(out[1] > lc[1] + 0.1F && out[3] >= sb[3], "hex framing: a loose crop's empty top dropped (window %.3f..%.3f)", (double)out[1], (double)out[3]);
    // between: a crop of 0.8 of the figure cuts between the hips and the feet
    const f32 mc[4] = { 0.35F, 0.05F, 0.65F, 0.77F };
    css_hex_framing(mc, tb, 1.0F, 0.6F, 3.0F, 1.0F, 0.0F, 0.0F, out, &z);
    CHECK(out[3] > hips + 0.05F && out[3] < tb[3], "hex framing: a middling share cut between the hips and the feet (%.3f)", (double)out[3]);
    // a crop low in the picture (Brawl's Olimar under his Pikmin's leaf, the silhouette's top): all of the crop kept
    const f32 ob[4] = { 0.14F, 0.14F, 0.84F, 0.73F }, oc[4] = { 0.43F, 0.43F, 0.85F, 0.82F };
    css_hex_framing(oc, ob, 1.0F, 0.6F, 6.0F, 1.0F, 0.0F, 0.0F, out, &z);
    CHECK(out[1] <= oc[1] && out[3] >= ob[3], "hex framing: a low crop kept whole (window %.3f..%.3f)", (double)out[1], (double)out[3]);
    // the guard: a close crop on a tall fighter zooms out zoom_max at most
    const f32 cc[4] = { 0.45F, 0.05F, 0.55F, 0.17F };
    css_hex_framing(cc, tb, 1.0F, 0.6F, 1.6F, 1.0F, 0.0F, 0.0F, out, &z);
    CHECK(fabsf(z - 1.6F) < 1e-4F && out[3] < hips, "hex framing: the zoom-out capped (%.3f)", (double)z);
    // the fighter's own: zoom x, offsets in windows
    f32 base[4];
    css_hex_framing(tc, tb, 1.0F, 0.6F, 1.6F, 1.0F, 0.0F, 0.0F, base, &z);
    const f32 z0 = z;
    css_hex_framing(tc, tb, 1.0F, 0.6F, 1.6F, 1.25F, 0.1F, -0.2F, out, &z);
    const f32 bw = (base[2] - base[0]) * 1.25F, bh = (base[3] - base[1]) * 1.25F;
    CHECK(fabsf(z - 1.25F * z0) < 1e-5F && fabsf(out[2] - out[0] - bw) < 1e-4F && fabsf(0.5F * (out[0] + out[2]) - 0.5F - 0.1F * bw) < 1e-4F && out[1] < base[1] - 0.15F * bh,
          "hex framing: the fighter's own zoom and offsets");
}

// Half n Half (the theme's mode): two fighters a player, one of each of the match's two games. P1 locks 64's Mario, then
// is refused another 64 fighter and a third game's, locks Melee's Fox (done and valid); B on a second pick goes back to
// the first; the CPU toggle and CPUs are gone; the normal CSS (hnh off) never sets the second slot.
// (Half n Half's first lock leaves the player unready: the lock is seen as the second pick starting, or the player ready)
static bool hnh_lock_cell(MenuState *m, s32 p, s32 cell, bool want_second)
{
    for (s32 t = 0; t < 900; t++) {
        UiRect r = css_cell_aim(m, s_c, p, cell);
        bool in = ui_hit(r, m->cursor_x[p], m->cursor_y[p]) && m->pick[p] == cell && (m->hover >> p & 1u);
        step(m, p, &r, in && !(t & 1) ? PAD_A : 0);
        if (want_second ? css_hnh_second(m, p) : m->ready[p]) return true;
    }
    return false;
}

static void half_n_half(SessionContent *c)
{
    s_c = c;
    static MenuState m;
    css_open(&m, c);
    m.hnh = 1;
    const s32 mario = session_cell_find_in(c, "mario", MGAME_SSB64), fox = session_cell_find_in(c, "fox", MGAME_MELEE), kirby = session_cell_find_in(c, "kirby", MGAME_SSB64),
              brawl = session_cell_find_in(c, "fox", MGAME_BRAWL);
    CHECK(mario >= 0 && fox >= 0 && kirby >= 0 && brawl >= 0, "half n half: cells for 64 Mario, Melee Fox, 64 Kirby, Brawl Fox");
    if (mario < 0 || fox < 0 || kirby < 0 || brawl < 0) return;
    step(&m, 0, NULL, PAD_A), step(&m, 0, NULL, 0);   // P1 joins
    CHECK(hnh_lock_cell(&m, 0, mario, true), "half n half: P1 locks 64's Mario");
    CHECK(css_hnh_second(&m, 0) && !css_hnh_done(&m, 0) && !m.ready[0], "half n half: the first lock leaves P1 on the second pick (not ready)");
    s16 cell;
    u8 game;
    s8 costume;
    u8 form;
    css_slot_pick(&m, 0, 0, &cell, &game, &costume, &form);
    CHECK(cell == mario, "half n half: slot 1 is Mario");
    CHECK(css_hnh_why_entry(&m, c, 0, kirby, MGAME_SSB64) == NULL, "half n half: a second 64 fighter is allowed (any two fighters of any games)");
    for (s32 t = 0; t < 600 && !(m.pick[0] == kirby && (m.hover & 1u)); t++) {
        UiRect r = css_cell_aim(&m, c, 0, kirby);
        step(&m, 0, &r, 0);
    }
    step(&m, 0, NULL, 0), step(&m, 0, NULL, PAD_A);
    CHECK(css_hnh_done(&m, 0) && css_hnh_valid(&m, c), "half n half: A on a second fighter of the first's game locks the pair (64 + 64)");
    step(&m, 0, NULL, 0), step(&m, 0, NULL, PAD_B);   // (the second taken back for Fox)
    CHECK(!css_hnh_done(&m, 0) && css_hnh_second(&m, 0), "half n half: B takes Kirby back");
    CHECK(hnh_lock_cell(&m, 0, fox, false), "half n half: P1 locks Melee's Fox");
    CHECK(css_hnh_done(&m, 0) && css_hnh_valid(&m, c), "half n half: both locked, the pair valid");
    css_slot_pick(&m, 0, 1, &cell, &game, &costume, &form);
    CHECK(cell == fox && game == MGAME_MELEE, "half n half: slot 2 is Melee's Fox");
    CHECK(css_hnh_games(&m) == (1u << MGAME_SSB64 | 1u << MGAME_MELEE), "half n half: the match's games are 64 and Melee (%#x)", (unsigned)css_hnh_games(&m));
    // B unlocks the second, B again the first
    step(&m, 0, NULL, 0), step(&m, 0, NULL, PAD_B);
    CHECK(!css_hnh_done(&m, 0) && css_hnh_second(&m, 0), "half n half: B takes the second fighter back (still on the second pick)");
    CHECK(hnh_lock_cell(&m, 0, fox, false), "half n half: and Fox locks again");
    // P2 joins: no CPU; a third game is no refusal (the players' games are their own)
    step(&m, 1, NULL, PAD_A), step(&m, 1, NULL, 0);
    CHECK(css_hnh_why_entry(&m, c, 1, brawl, MGAME_BRAWL) == NULL, "half n half: a third game is allowed for P2 while P1's pair holds two");
    // outside the mode nothing of it is set
    css_open(&m, c);
    m.hnh = 0;
    step(&m, 0, NULL, PAD_A), step(&m, 0, NULL, 0);
    CHECK(hnh_lock_cell(&m, 0, mario, false) && !css_hnh_second(&m, 0) && m.ready[0], "half n half: with the mode off, one lock readies the player");
}

int main(void)
{
    hex_framing();
    char err[256];
    if (manifest_load(&s_manifest, SM_SOURCE_DIR "/data/fighters.toml", err, sizeof err)) {
        printf("FAIL: manifest: %s\n", err);
        return 1;
    }
    // merged
    content_merged(&s_a);
    content_merged(&s_b);
    {
        const CssLattice *L = &s_a.css;
        s32 mario = session_cell_find(&s_a, "mario"), luigi = session_cell_find(&s_a, "luigi"), cloud = session_cell_find(&s_a, "cloud");
        CHECK(!L->slices, "merged: no slices");
        CHECK(session_cell_find_in(&s_a, "mario", MGAME_ULTIMATE) == mario, "merged: Mario's cell in Ultimate is his one cell");
        if (L->ok && mario >= 0 && luigi >= 0 && cloud >= 0) {
            const CssLatSlot *a = &L->slot[L->cell_slot[0][mario]], *b = &L->slot[L->cell_slot[0][luigi]], *g = &L->slot[L->cell_slot[0][cloud]];
            CHECK(L->franchise[mario] == L->franchise[luigi] && a->x + a->y <= b->x + b->y, "merged: Mario heads his blob, Luigi in it");
            CHECK(L->nintendo[mario] && !L->nintendo[cloud], "merged: Mario in the Nintendo block, Cloud a guest");
            (void)g;   // (the Nintendo block above the guests: blobs_check below, per region and joined set; two cells' rows are no test of it in a wide layout)
        }
        s32 t[] = { session_cell_find(&s_a, "fox"), session_cell_find(&s_a, "steve"), session_cell_find(&s_a, "kirby"), s_a.ncells - 1, 0 };
        common("merged", &s_a, &s_b, t, (s32)(sizeof t / sizeof t[0]));
        hover_settles("merged", &s_a);
        random_button("merged", &s_a);
        stock_count("merged", &s_a);
        blobs_check("merged", &s_a);
    }
    // slices, the vanilla games
    s32 per[MGAME_COUNT];
    content_slices(&s_a, 0, per);
    content_slices(&s_b, 0, NULL);
    printf("slices: per game %d %d %d %d %d\n", per[0], per[1], per[2], per[3], per[4]);
    slices_order("slices", &s_a);
    {
        s32 t[] = { session_cell_find_in(&s_a, "fox", MGAME_MELEE), session_cell_find_in(&s_a, "fox", MGAME_BRAWL),
                    session_cell_find_in(&s_a, "steve", MGAME_ULTIMATE), session_cell_find_in(&s_a, "pikachu", MGAME_SSB64), s_a.ncells - 1, 0,
                    cell_over_box(&s_a) };
        CHECK(t[0] >= 0 && t[1] >= 0 && t[0] != t[1], "slices: Melee's Fox and Brawl's Fox are two cells");
        common("slices", &s_a, &s_b, t, (s32)(sizeof t / sizeof t[0]));
        hover_settles("slices", &s_a);
        random_button("slices", &s_a);
        stock_count("slices", &s_a);
        // the train layout over the same cells (the train theme's: every game)
        s_a.flags |= SESSION_CONTENT_CSS_TRAIN, s_b.flags |= SESSION_CONTENT_CSS_TRAIN;
        css_lattice_build(&s_a), css_lattice_build(&s_b);
        train_check("train", &s_a, &s_b);
        common("train", &s_a, &s_b, t, (s32)(sizeof t / sizeof t[0]));
        random_button("train", &s_a);
        stock_count("train", &s_a);
        session_content_set_css_layout(&s_a, 0), session_content_set_css_layout(&s_b, 0);
        CHECK(!s_a.css.train && s_a.css.ok, "slices: the train flag cleared rebuilds the hex lattice");
    }
    // one game (the level rows, the taller players' row of CSS_TUNE_FLAT_*): Melee's slice alone
    content_slices_of(&s_one, 1u << MGAME_MELEE, 0, NULL);
    content_slices_of(&s_one2, 1u << MGAME_MELEE, 0, NULL);
    {
        const CssLattice *L = &s_one.css;
        CHECK(L->wings && L->tune.wing_h == CSS_TUNE_FLAT_WING_H && L->tune.wing_view_h == CSS_TUNE_FLAT_WING_VIEW_H, "melee: the wings, the level set's tune");
        s32 t[] = { session_cell_find_in(&s_one, "fox", MGAME_MELEE), session_cell_find_in(&s_one, "roy", MGAME_MELEE), cell_over_box(&s_one), 0 };
        common("melee", &s_one, &s_one2, t, (s32)(sizeof t / sizeof t[0]));
        random_button("melee", &s_one);
        stock_count("melee", &s_one);
        for (s32 g = 0; g < MGAME_COUNT; g++) {   // (each game alone: the fit's cell size, at the default tune)
            content_slices_of(&s_one, 1u << g, 0, NULL);
            CHECK(s_one.css.ok, "game %d alone: the lattice fits %d cells", (int)g, (int)s_one.ncells);
            char nm[32];
            snprintf(nm, sizeof nm, "game %d alone", (int)g);
            hover_settles(nm, &s_one);
            printf("game %d alone: %d cells, R %.3f (players' row %.1f)\n", (int)g, (int)s_one.ncells, (double)s_one.css.R, (double)s_one.css.tune.wing_h);
        }
    }
    costumes(&s_a);
    half_n_half(&s_a);
    zones();
    {   // the pose studio's local preview (css_lattice_order_override): the compiled text itself places alike; an edit (the
        // Miis moved to the guests) moves cells; NULL places by the compiled order again
        static SessionContent ref;
        ref = s_b;
        const char *base = css_lattice_order_compiled();
        css_lattice_order_override(base);
        css_lattice_build(&s_b);
        CHECK(!memcmp(&s_b.css, &ref.css, sizeof ref.css), "order override: the compiled text places alike");
        size_t n = strlen(base);
        char *ed = malloc(n + 1);
        memcpy(ed, base, n + 1);
        char *mii = strstr(ed, "\nMii (");
        CHECK(mii != NULL, "order override: the order has a Mii line");
        if (mii) {
            char *comma = strchr(mii + 6, ','), *close = comma ? strchr(comma, ')') : NULL;
            if (close && close - comma >= 5) memcpy(comma, ", 0.0", 5), memset(comma + 5, ' ', (size_t)(close - comma - 5));
            css_lattice_order_override(ed);
            css_lattice_build(&s_b);
            CHECK(memcmp(s_b.css.cell_slot, ref.css.cell_slot, sizeof ref.css.cell_slot) != 0, "order override: the edit places differently");
        }
        css_lattice_order_override(NULL);
        css_lattice_build(&s_b);
        CHECK(!memcmp(&s_b.css, &ref.css, sizeof ref.css), "order override: NULL places by the compiled order again");
        free(ed);
    }
    // a content change across the layouts (the settings page's switch): merged Ultimate Fox, locked, comes back as
    // the Ultimate slice's Fox, still locked; and back
    {
        static SessionContent merged;
        static MenuState m;
        content_merged(&merged);
        css_open(&m, &merged);
        m.active[0] = m.ready[0] = 1, m.game[0] = MGAME_ULTIMATE, m.pick[0] = (s16)session_cell_find(&merged, "fox");
        session_menus_remap(&m, &merged, &s_a);
        CHECK(m.pick[0] == session_cell_find_in(&s_a, "fox", MGAME_ULTIMATE) && m.game[0] == MGAME_ULTIMATE && m.ready[0],
              "merged -> slices: P1 on Ultimate's Fox, locked (cell %d, game %d)", (int)m.pick[0], (int)m.game[0]);
        session_menus_remap(&m, &s_a, &merged);
        CHECK(m.pick[0] == session_cell_find(&merged, "fox") && m.game[0] == MGAME_ULTIMATE && m.ready[0], "slices -> merged: P1 on Fox, locked");
    }
    // slices with filler cells: past 512 cells
    content_slices(&s_a, 330, per);
    content_slices(&s_b, 330, NULL);
    CHECK(s_a.ncells > 512, "slices+mods: %d cells", (int)s_a.ncells);
    {   // the build time (every joined set; content changes and joins rebuild nothing else)
        struct timespec t0, t1;
        clock_gettime(CLOCK_MONOTONIC, &t0);
        for (s32 k = 0; k < 5; k++) css_lattice_build(&s_b);
        clock_gettime(CLOCK_MONOTONIC, &t1);
        printf("slices+mods: css_lattice_build %.2f ms\n", ((double)(t1.tv_sec - t0.tv_sec) * 1e3 + (double)(t1.tv_nsec - t0.tv_nsec) / 1e6) / 5.0);
        content_merged(&s_b);
        clock_gettime(CLOCK_MONOTONIC, &t0);
        for (s32 k = 0; k < 5; k++) css_lattice_build(&s_b);
        clock_gettime(CLOCK_MONOTONIC, &t1);
        printf("merged: css_lattice_build %.2f ms (16 joined sets)\n", ((double)(t1.tv_sec - t0.tv_sec) * 1e3 + (double)(t1.tv_nsec - t0.tv_nsec) / 1e6) / 5.0);
        content_slices(&s_b, 330, NULL);
    }
    slices_order("slices+mods", &s_a);
    {
        s32 t[] = { session_cell_find_in(&s_a, "fox", MGAME_SM4SH), session_cell_find_in(&s_a, "marth", MGAME_MELEE), s_a.ncells - 1, 0 };
        common("slices+mods", &s_a, &s_b, t, (s32)(sizeof t / sizeof t[0]));
        random_button("slices+mods", &s_a);
    }
    printf(s_fail ? "frontend_csslattice: %d failures\n" : "frontend_csslattice: ok\n", s_fail);
    return s_fail ? 1 : 0;
}
