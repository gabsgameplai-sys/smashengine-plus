// stagesel.c — the stage select, after the character select (FRONTEND §3.10, research/ui/party_flow.md):
// a synced surface (ui.h rules: immediate mode inside the tick, state only in FsState.stagesel,
// FsState.party and MenuState, a draw list).
//
// Two layouts (a content rule): the tabs (the default; below, "the tabs": one tab per game, its stages as large tiles, L / R or the tab
// bar to change tab) and, with SESSION_CONTENT_SSS_CLASSIC, the earlier one described here.
//
// One player picks: the picker, drawn when the screen opens (party_draw: the session's seed and match
// count, port order among the joined players). Everyone else watches its cursor. Left, a close-up of the
// stage under the cursor (the last stage when none) and its title; right, the room theme's featured
// stages and a Random tile on top, every other offered stage below (css_stage_offered: every game's, whatever the
// roster), in pages with arrows.
//
// The art is each game's own stage-select art (UI_IMG_STAGE for the close-up, UI_IMG_STAGE_THUMB on the
// tiles; FRONTEND §3.12 "Stage art"), imported off the main thread by the app: what this draws first is the
// placeholder (a card in the game's colour with the stage's initials), and the art covers it once it
// resolves (UI_IMGF_BACKDROP), cropped to the rect (UI_IMGF_COVER). A stage without art keeps the card. The
// draw list only names the art: it stays a pure function of the synced state.
//
// Controls, the picker's: the stick or D-pad moves the cursor, A picks the stage (or pages, or the Random
// tile's stage) under it, B goes back to the character select (everyone's fighters stay locked). The pick
// opens the stage-track popup (party.c) or, with nothing to choose, LOADING. While the room is still
// loading the screen (the barrier), it shows but takes no input.
#include <stdio.h>
#include <string.h>

#include "eventtile.h"
#include "../fsession.h"

#define TILE_GAP 3.0F
#define RIGHT_X 138.0F
#define RIGHT_W 176.0F
#define FEAT_COLS 4
#define FEAT_MAX 7          // featured tiles shown (the Random tile takes the eighth place)
#define REST_COLS 3
#define TILE_H 17.0F
#define ARROW_Y 150.0F

typedef struct Layout {
    s32 nfeat, feat[FEAT_MAX];          // featured stages shown (content index), in the theme's order
    s32 nrest, rest[SESSION_MAX_STAGES];// the other offered stages, content order
    s32 per_page, pages;
    f32 feat_y, rest_y;
    bool themed;
} Layout;

static bool offered(const FsState *st, const SessionContent *c, s32 i)
{
    return i >= 0 && i < c->nstages && css_stage_offered(&st->menus, c, i);
}

// --- the tabs (the default layout; SESSION_CONTENT_SSS_CLASSIC: the earlier one below) -------------------------------------------------
//
// One tab per game of the room (2026-12-20, the player's playtest: "instead of the multi stack ... tabs of each game for its stages"; the
// stacks' grid of 2026-12-10 is gone, SessionContent.stacks still rides the picks and keeps its stages in the content). A tab holds the
// stages of its game the match can be played on (css_stage_offered, and that load), in the content's order (each game's own), as 16:9 tiles
// as large as the tab's count lets them be, Random last (it picks among the tab's stages). The tab bar at the bottom right: an L chip, a chip
// per game (a game with no stage this match can be played on is dim and skipped; since 2026-12-20 every game's tab is live whatever the
// roster, a stage of another game than the fighters' making the match a cross-game one), an R chip. The screen opens on P1's game's tab
// (lead_game). The picker's L / R, or A on a chip, changes the tab; PartyState.page holds the tab's game. The app swipes the tiles across (main.c).

#define GRID_X 6.0F
#define GRID_Y 13.0F
#define GRID_W 308.0F
#define GRID_H 150.0F
#define GRID_GAP 4.0F
#define GRID_TILES (SESSION_MAX_STAGES + 1)
#define TAB_Y 167.0F       // the tab bar: its top, its chips' height, the right end
#define TAB_H 8.0F
#define TAB_X1 314.0F
#define TAB_GAP 1.2F

static bool classic(const SessionContent *c) { return (c->flags & SESSION_CONTENT_SSS_CLASSIC) != 0; }

static bool tab_stage(const FsState *st, const SessionContent *c, s32 g, s32 i)   // stage i is a tile of game g's tab
{
    return c->stages[i].game == g && offered(st, c, i) && c->stages[i].ok;
}

static bool tab_live(const FsState *st, const SessionContent *c, s32 g)   // the tab has a stage
{
    for (s32 i = 0; i < c->nstages; i++)
        if (tab_stage(st, c, g, i)) return true;
    return false;
}

static bool tab_shown(const SessionContent *c, s32 g)   // a chip in the bar: a game of the room with stages
{
    if (!(c->games & (1u << g))) return false;
    for (s32 i = 0; i < c->nstages; i++)
        if (c->stages[i].game == g) return true;
    return false;
}

// The tab shown: PartyState.page's game when it has a stage, else the first that has (-1: none).
static s32 tab_now(const FsState *st, const SessionContent *c)
{
    const s32 g = st->party.page;
    if (g < MGAME_COUNT && tab_live(st, c, g)) return g;
    for (s32 k = 0; k < MGAME_COUNT; k++)
        if (tab_live(st, c, k)) return k;
    return -1;
}

static s32 tab_step(const FsState *st, const SessionContent *c, s32 dir)   // the next live tab that way (wrapping), the same when alone
{
    const s32 g = tab_now(st, c);
    if (g < 0) return -1;
    for (s32 k = 1; k <= MGAME_COUNT; k++) {
        const s32 h = ((g + dir * k) % MGAME_COUNT + MGAME_COUNT) % MGAME_COUNT;
        if (tab_live(st, c, h)) return h;
    }
    return g;
}

static const char *game_chip(s32 g)   // (the tab bar's chips: short)
{
    static const char *const k[MGAME_COUNT] = { "64", "MELEE", "BRAWL", "SMASH 4", "ULTIMATE" };
    return g >= 0 && g < MGAME_COUNT ? k[g] : "?";
}

#define TAB_TH 3.4F   // the chips' text height
static f32 chip_w(const char *s) { return uidl_text_w(s, TAB_TH) * 1.1F + 4.0F; }

// The tab bar's chips, right to left from TAB_X1: R, the games (the last game rightmost), L. `which`: -1 L, -2 R, else a game. Empty: not shown.
static UiRect tab_rect(const SessionContent *c, s32 which)
{
    f32 x = TAB_X1 - chip_w("R");
    if (which == -2) return (UiRect){ x, TAB_Y, chip_w("R"), TAB_H };
    for (s32 g = MGAME_COUNT - 1; g >= 0; g--) {
        if (!tab_shown(c, g)) continue;
        const f32 w = chip_w(game_chip(g));
        x -= w + TAB_GAP;
        if (which == g) return (UiRect){ x, TAB_Y, w, TAB_H };
    }
    if (which != -1) return (UiRect){ 0, 0, 0, 0 };
    x -= chip_w("L") + TAB_GAP;
    return (UiRect){ x, TAB_Y, chip_w("L"), TAB_H };
}

typedef struct Grid {
    s32 game;                    // the tab's game (-1: none)
    s32 n;                       // stage tiles (the Random tile is tile n)
    s16 pick[GRID_TILES];        // each tile's stage
    s32 cols, rows;
    f32 x0, y0, w, h;            // the first tile's corner, a tile's size
} Grid;

static Grid grid(const FsState *st, const SessionContent *c)
{
    Grid G;
    memset(&G, 0, sizeof G);
    G.game = tab_now(st, c);
    for (s32 i = 0; G.game >= 0 && i < c->nstages && G.n < GRID_TILES - 1; i++)
        if (tab_stage(st, c, G.game, i)) G.pick[G.n++] = (s16)i;
    const s32 tiles = G.n + 1;
    G.cols = 1, G.rows = tiles;
    for (s32 cols = 1; cols <= tiles; cols++) {   // the column count whose tiles come out largest
        s32 rows = (tiles + cols - 1) / cols;
        f32 w = (GRID_W - (f32)(cols - 1) * GRID_GAP) / (f32)cols, h = (GRID_H - (f32)(rows - 1) * GRID_GAP) / (f32)rows;
        if (w * 9.0F > h * 16.0F) w = h * 16.0F / 9.0F;
        if (w > G.w + 0.01F) G.w = w, G.h = w * 9.0F / 16.0F, G.cols = cols, G.rows = rows;
    }
    G.x0 = GRID_X + (GRID_W - ((f32)G.cols * G.w + (f32)(G.cols - 1) * GRID_GAP)) * 0.5F;
    G.y0 = GRID_Y + (GRID_H - ((f32)G.rows * G.h + (f32)(G.rows - 1) * GRID_GAP)) * 0.5F;
    return G;
}

static UiRect grid_rect(const Grid *G, s32 t)   // tile t (n: the Random tile); the last row centred
{
    s32 row = t / G->cols, col = t % G->cols, in_row = G->n + 1 - row * G->cols;
    if (in_row > G->cols) in_row = G->cols;
    f32 x = G->x0 + ((f32)(G->cols - in_row) * (G->w + GRID_GAP)) * 0.5F;
    UiRect r = { x + (f32)col * (G->w + GRID_GAP), G->y0 + (f32)row * (G->h + GRID_GAP), G->w, G->h };
    return r;
}

static s32 grid_tile_of(const Grid *G, s32 stage)   // the tile of `stage` on the tab shown, -1 none
{
    for (s32 t = 0; t < G->n; t++)
        if (G->pick[t] == stage) return t;
    return -1;
}

static s32 grid_at(const Grid *G, f32 x, f32 y)   // the tile under the cursor (n: Random), -1 none
{
    for (s32 t = 0; t <= G->n; t++)
        if (ui_hit(grid_rect(G, t), x, y)) return t;
    return -1;
}

// --- the earlier layout (SESSION_CONTENT_SSS_CLASSIC) ----------------------------------------------------------------------------------

static Layout layout(const FsState *st, const SessionContent *c)
{
    Layout L;
    memset(&L, 0, sizeof L);
    const SessionTheme *t = party_theme(st, c);
    L.themed = t != NULL;
    for (s32 k = 0; t && k < t->nfeatured && L.nfeat < FEAT_MAX; k++) {
        s32 i = t->featured[k];
        bool dup = false;
        for (s32 j = 0; j < L.nfeat; j++) dup |= L.feat[j] == i;
        if (!dup && offered(st, c, i) && c->stages[i].ok) L.feat[L.nfeat++] = i;
    }
    for (s32 i = 0; i < c->nstages; i++) {
        bool feat = false;
        for (s32 j = 0; j < L.nfeat; j++) feat |= L.feat[j] == i;
        if (!feat && offered(st, c, i)) L.rest[L.nrest++] = i;
    }
    s32 frows = (L.nfeat + 1 + FEAT_COLS - 1) / FEAT_COLS;   // + the Random tile
    L.feat_y = 26.0F;
    L.rest_y = L.feat_y + (f32)frows * (TILE_H + TILE_GAP) + 8.0F;
    s32 rows = (s32)((ARROW_Y - 2.0F - L.rest_y) / (TILE_H + TILE_GAP));
    if (rows < 1) rows = 1;
    L.per_page = rows * REST_COLS;
    L.pages = L.nrest ? (L.nrest + L.per_page - 1) / L.per_page : 1;
    return L;
}

static f32 tile_w(s32 cols) { return (RIGHT_W - (f32)(cols - 1) * TILE_GAP) / (f32)cols; }

static UiRect feat_rect(const Layout *L, s32 k)
{
    f32 w = tile_w(FEAT_COLS);
    UiRect r = { RIGHT_X + (f32)(k % FEAT_COLS) * (w + TILE_GAP), L->feat_y + (f32)(k / FEAT_COLS) * (TILE_H + TILE_GAP), w, TILE_H };
    return r;
}

static UiRect rest_rect(const Layout *L, s32 slot)   // slot on the page
{
    f32 w = tile_w(REST_COLS);
    UiRect r = { RIGHT_X + (f32)(slot % REST_COLS) * (w + TILE_GAP), L->rest_y + (f32)(slot / REST_COLS) * (TILE_H + TILE_GAP), w, TILE_H };
    return r;
}

static s32 page_now(const FsState *st, const Layout *L) { return st->party.page < L->pages ? st->party.page : 0; }

static UiRect classic_arrow_rect(s32 dir)
{
    UiRect r = { dir < 0 ? RIGHT_X : RIGHT_X + RIGHT_W - 22.0F, ARROW_Y, 22.0F, 11.0F };
    return r;
}

UiRect stagesel_arrow_rect(const FsState *st, const SessionContent *c, s32 dir)
{
    (void)st;
    return classic(c) ? classic_arrow_rect(dir) : tab_rect(c, dir < 0 ? -1 : -2);
}

s32 stagesel_tile_rects(const FsState *st, const SessionContent *c, UiRect *out, s32 max)
{
    if (classic(c) || max <= 0) return 0;
    const Grid G = grid(st, c);
    const s32 pk = st->party.picker;
    const s32 at = pk >= 0 ? grid_at(&G, st->menus.cursor_x[pk], st->menus.cursor_y[pk]) : -1;
    s32 n = 0;
    for (s32 t = 0; t <= G.n && n < max; t++) {
        UiRect r = grid_rect(&G, t);
        const f32 gx = (t == at ? r.w * 0.04F : 0.0F) + 0.6F, gy = (t == at ? r.h * 0.04F : 0.0F) + 0.6F;   // (emit_grid's hovered tile; its frame)
        out[n++] = (UiRect){ r.x - gx, r.y - gy, r.w + 2.0F * gx, r.h + 2.0F * gy };
    }
    return n;
}

UiRect stagesel_random_rect(const FsState *st, const SessionContent *c)
{
    if (!classic(c)) {
        Grid G = grid(st, c);
        return grid_rect(&G, G.n);
    }
    Layout L = layout(st, c);
    return feat_rect(&L, L.nfeat);
}

s32 stagesel_page_of(const FsState *st, const SessionContent *c, s32 stage)
{
    if (!classic(c))   // (its game's tab, when it is a tile there)
        return stage >= 0 && stage < c->nstages && tab_stage(st, c, c->stages[stage].game, stage) ? c->stages[stage].game : -1;
    Layout L = layout(st, c);
    for (s32 k = 0; k < L.nfeat; k++)
        if (L.feat[k] == stage) return page_now(st, &L);   // (featured stages show on every page)
    for (s32 k = 0; k < L.nrest; k++)
        if (L.rest[k] == stage) return k / L.per_page;
    return -1;
}

UiRect stagesel_cell_rect(const FsState *st, const SessionContent *c, s32 stage)
{
    UiRect none = { 0, 0, 0, 0 };
    if (!classic(c)) {   // its tile on the tab shown
        Grid G = grid(st, c);
        s32 t = grid_tile_of(&G, stage);
        return t >= 0 ? grid_rect(&G, t) : none;
    }
    Layout L = layout(st, c);
    for (s32 k = 0; k < L.nfeat; k++)
        if (L.feat[k] == stage) return feat_rect(&L, k);
    s32 pg = page_now(st, &L);
    for (s32 k = pg * L.per_page; k < L.nrest && k < (pg + 1) * L.per_page; k++)
        if (L.rest[k] == stage) return rest_rect(&L, k - pg * L.per_page);
    return none;
}

s32 stagesel_random_stage(const FsState *st, const SessionContent *c)
{
    if (!classic(c)) {   // one of the tab's stages
        Grid G = grid(st, c);
        return G.n ? G.pick[party_hash(st, 2u) % (u32)G.n] : -1;
    }
    Layout L = layout(st, c);
    s32 pool[SESSION_MAX_STAGES + FEAT_MAX], n = 0;
    for (s32 k = 0; k < L.nfeat; k++) pool[n++] = L.feat[k];
    for (s32 k = 0; k < L.nrest; k++)
        if (c->stages[L.rest[k]].ok) pool[n++] = L.rest[k];
    return n ? pool[party_hash(st, 2u) % (u32)n] : -1;
}

// What the cursor is on: a stage (>= 0), the Random tile (-2), an arrow (-3 back, -4 on), nothing (-1).
// (the tabs: AT_PREV / AT_NEXT the L and R chips, AT_TAB(g) a game's chip)
enum { AT_NONE = -1, AT_RANDOM = -2, AT_PREV = -3, AT_NEXT = -4 };
#define AT_TAB(g) (-10 - (s32)(g))

// The page before / after (dir -1 / +1), wrapping: the classic layout's pages (L given), the tabs' next live game (L NULL).
static void page_step(FsState *st, const SessionContent *c, const Layout *L, s32 dir)
{
    if (L) {
        if (L->pages > 1) st->party.page = (u8)((page_now(st, L) + L->pages + dir) % L->pages);
        return;
    }
    const s32 g = tab_step(st, c, dir);
    if (g >= 0) st->party.page = (u8)g;
}
static s32 at_cursor(const FsState *st, const SessionContent *c, const Layout *L, f32 x, f32 y)
{
    for (s32 k = 0; k < L->nfeat; k++)
        if (ui_hit(feat_rect(L, k), x, y)) return L->feat[k];
    if (ui_hit(feat_rect(L, L->nfeat), x, y)) return AT_RANDOM;
    s32 pg = page_now(st, L);
    for (s32 k = pg * L->per_page; k < L->nrest && k < (pg + 1) * L->per_page; k++)
        if (ui_hit(rest_rect(L, k - pg * L->per_page), x, y)) return L->rest[k];
    if (L->pages > 1 && ui_hit(classic_arrow_rect(-1), x, y)) return AT_PREV;
    if (L->pages > 1 && ui_hit(classic_arrow_rect(1), x, y)) return AT_NEXT;
    return AT_NONE;
}

// The tab the screen opens on (2026-12-20, the player: "it defaults to p1's game's page"): the game of player 1's fighter (Half n Half:
// its first), else the lowest joined port's; nobody joined, the match game's. Every stage is offered whatever the roster
// (css_stage_offered), so this is only where the picker starts.
static s32 lead_game(const MenuState *m, const SessionContent *c)
{
    for (s32 p = 0; p < SESSION_MAX_PLAYERS; p++) {
        if (!m->active[p]) continue;
        s16 cell;
        u8 game, form;
        s8 cs;
        css_slot_pick(m, p, 0, &cell, &game, &cs, &form);
        return game;
    }
    return css_match_game(m, c);
}

void stagesel_open(FsState *st, const SessionContent *c)
{
    MenuState *m = &st->menus;
    PartyState *pa = &st->party;
    for (s32 p = 0; p < SESSION_MAX_PLAYERS; p++) st->stagesel.pick[p] = -1, st->stagesel.locked[p] = 0;
    st->stagesel.swipe = 0;
    st->stagesel.stage1 = st->stagesel.stage2 = -1, st->stagesel.second = 0;
    memset(st->stagesel._pad, 0, sizeof st->stagesel._pad);
    pa->picker = (s8)party_draw(st);
    pa->page = 0;
    if (!classic(c)) {   // P1's game's tab (else the first live one); the cursor on the last stage's tile when it is there (else the first)
        const bool last = offered(st, c, m->stage) && c->stages[m->stage].ok;
        const s32 lg = lead_game(m, c);
        pa->page = (u8)(lg >= 0 && lg < MGAME_COUNT ? lg : 0);
        Grid G = grid(st, c);
        pa->page = (u8)(G.game >= 0 ? G.game : 0);
        s32 t = last ? grid_tile_of(&G, m->stage) : -1;
        if (t < 0 && G.n) t = 0;
        if (pa->picker < 0) return;
        st->stagesel.pick[pa->picker] = (s16)(t >= 0 ? G.pick[t] : -1);
        if (t >= 0) {
            UiRect r = grid_rect(&G, t);
            m->cursor_x[pa->picker] = r.x + r.w * 0.5F;
            m->cursor_y[pa->picker] = r.y + r.h * 0.5F;
        }
        return;
    }
    Layout L = layout(st, c);
    s32 start = offered(st, c, m->stage) && c->stages[m->stage].ok ? m->stage : -1;
    for (s32 k = 0; k < L.nfeat && start < 0; k++) start = L.feat[k];
    for (s32 k = 0; k < L.nrest && start < 0; k++)
        if (c->stages[L.rest[k]].ok) start = L.rest[k];
    if (start >= 0) {
        s32 pg = stagesel_page_of(st, c, start);
        pa->page = (u8)(pg > 0 ? pg : 0);
    }
    if (pa->picker < 0) return;
    st->stagesel.pick[pa->picker] = (s16)start;
    UiRect r = stagesel_cell_rect(st, c, start);
    if (r.w > 0.0F) {
        m->cursor_x[pa->picker] = r.x + r.w * 0.5F;
        m->cursor_y[pa->picker] = r.y + r.h * 0.5F;
    }
}

// --- the draw ----------------------------------------------------------------------------------------

// The stage select's text is in the app's faces (the text hook; the stroke font where there is none): presentation only, fitted
// from an estimate of a face's width (about uidl_text_w's per capital; Michroma, the title face, is wider), so no renderer is asked.
static void ptxt(UiDrawList *dl, f32 x, f32 y, f32 h, u32 col, const char *s) { uidl_text_face(dl, UI_FACE_BODY, x, y, h, col, s); }
static void ptxt_title(UiDrawList *dl, f32 x, f32 y, f32 h, u32 col, const char *s) { uidl_text_face(dl, UI_FACE_TITLE, x, y, h, col, s); }
static void text_fit_face(UiDrawList *dl, u32 face, f32 wk, f32 x, f32 y, f32 w, f32 h_max, u32 col, const char *s)
{
    f32 h = h_max, tw = uidl_text_w(s, 1.0F) * wk;
    if (tw * h > w && tw > 0.0F) h = w / tw;
    uidl_text_face(dl, face, x, y + (h_max - h) * 0.5F, h, col, s);
}
static void text_fit(UiDrawList *dl, f32 x, f32 y, f32 w, f32 h_max, u32 col, const char *s)
{
    text_fit_face(dl, UI_FACE_BODY, 1.0F, x, y, w, h_max, col, s);
}

// The theme's background, as the synced screens draw it (the character select's is the CSS agent's).
static void backdrop(const FsState *st, const SessionContent *c, UiDrawList *dl)
{
    const SessionTheme *t = party_theme(st, c);
    u8 bg = t ? t->bg : THEME_BG_DEFAULT;
    uidl_rect(dl, -200.0F, -100.0F, UI_SPACE_W + 400.0F, UI_SPACE_H + 200.0F, ui_rgba(14, 16, 26, 255));
    if (bg == THEME_BG_RAINBOW) {
        static const u8 k[7][3] = { { 120, 30, 50 }, { 120, 70, 20 }, { 110, 100, 20 }, { 30, 90, 40 }, { 20, 60, 110 }, { 50, 30, 110 }, { 90, 30, 100 } };
        for (s32 i = 0; i < 7; i++) {
            f32 x = -60.0F + (f32)i * 66.0F;
            for (s32 j = 0; j < 12; j++)   // a slanted band: each stripe offset by its row
                uidl_rect(dl, x + (f32)j * 6.0F, (f32)j * 15.0F, 66.0F, 15.0F, ui_rgba(k[i][0], k[i][1], k[i][2], 255));
        }
        uidl_rect(dl, -200.0F, -100.0F, UI_SPACE_W + 400.0F, UI_SPACE_H + 200.0F, ui_rgba(10, 10, 18, 120));
    } else if (bg == THEME_BG_NIGHT) {
        for (s32 j = 0; j < 9; j++) uidl_rect(dl, -200.0F, (f32)j * 20.0F, UI_SPACE_W + 400.0F, 20.0F, ui_rgba((u8)(8 + j), (u8)(10 + 2 * j), (u8)(30 + 5 * j), 255));
        for (s32 i = 0; i < 40; i++) {
            u32 h = (u32)i * 2654435761u;
            uidl_rect(dl, (f32)(h % 320u), (f32)((h >> 9) % 120u), 0.8F, 0.8F, ui_rgba(220, 220, 255, 200));
        }
    } else if (bg == THEME_BG_SUNSET) {
        for (s32 j = 0; j < 9; j++) uidl_rect(dl, -200.0F, (f32)j * 20.0F, UI_SPACE_W + 400.0F, 20.0F, ui_rgba((u8)(90 - 6 * j), (u8)(40 + 2 * j), (u8)(50 + 6 * j), 255));
    } else if (bg == THEME_BG_GRID) {
        for (s32 i = 0; i <= 16; i++) uidl_line(dl, (f32)i * 20.0F, 0.0F, (f32)i * 20.0F, UI_SPACE_H, ui_rgba(40, 70, 60, 255));
        for (s32 j = 0; j <= 9; j++) uidl_line(dl, 0.0F, (f32)j * 20.0F, UI_SPACE_W, (f32)j * 20.0F, ui_rgba(40, 70, 60, 255));
    }
}

static u32 game_color(s32 g)
{
    static const u32 k[MGAME_COUNT] = { 0xFF3C8CE0u, 0xFFD06040u, 0xFF6050B0u, 0xFF2080F0u, 0xFF30D0F0u };
    return g >= 0 && g < MGAME_COUNT ? k[g] : 0xFF808080u;
}

static u32 scale_rgb(u32 c, u32 num, u32 den, u8 a)
{
    return ui_rgba((u8)((c & 0xFFu) * num / den), (u8)(((c >> 8) & 0xFFu) * num / den), (u8)(((c >> 16) & 0xFFu) * num / den), a);
}

// A label's initials ("DREAM LAND" -> "DL"), the placeholder's big letters.
static void initials(const char *l, char big[3])
{
    big[0] = l[0], big[1] = big[2] = 0;
    for (const char *p = l + 1; *p && !big[1]; p++)
        if (p[-1] == ' ' && *p != ' ') big[1] = *p;
}

// A plain tile (the page arrows).
static void tile(UiDrawList *dl, UiRect r, const char *lab, bool hot, bool ok, bool star, u32 accent)
{
    uidl_rect(dl, r.x, r.y, r.w, r.h, !ok ? ui_rgba(22, 22, 30, 235) : hot ? ui_rgba(58, 64, 98, 245) : ui_rgba(30, 32, 50, 235));
    uidl_rect(dl, r.x, r.y, 1.2F, r.h, accent);
    uidl_border(dl, r.x, r.y, r.w, r.h, hot ? ui_rgba(255, 214, 110, 255) : ui_rgba(84, 88, 124, 255));
    if (star) ptxt(dl, r.x + r.w - 4.0F, r.y + 0.8F, 3.0F, ui_rgba(255, 214, 110, 255), "*");
    text_fit(dl, r.x + 2.5F, r.y + r.h * 0.5F - 2.2F, r.w - 5.0F, 4.4F, ok ? ui_rgba(228, 228, 240, 255) : ui_rgba(70, 70, 84, 255), lab);
}

#define LABEL_H 5.6F   // a stage tile's label strip, along its bottom

// A stage's tile: the placeholder (the game's colour, the initials) under its thumbnail, the label on a
// strip along the bottom, the game's colour down the left edge. `img` 0: no art to ask for.
static void stage_tile(UiDrawList *dl, UiRect r, const char *lab, const char *name, u32 img, bool hot, bool ok, bool star,
                       u32 accent)
{
    uidl_rect(dl, r.x, r.y, r.w, r.h, ok ? scale_rgb(accent, 1, 4, 255) : ui_rgba(22, 22, 30, 255));
    char big[3];
    initials(name, big);
    f32 bh = r.h - LABEL_H - 3.0F;
    ptxt(dl, r.x + (r.w - uidl_text_w(big, bh)) * 0.5F, r.y + 1.5F, bh, ui_rgba(255, 255, 255, ok ? 48 : 20), big);
    if (img) {
        u32 tint = !ok ? ui_rgba(80, 80, 88, 255) : hot ? ui_rgba(255, 255, 255, 255) : ui_rgba(196, 196, 206, 255);
        uidl_image_backdrop_f(dl, r.x, r.y, r.w, r.h, img, tint, ui_rgba(12, 12, 18, 255), UI_IMGF_COVER);
    }
    uidl_rect(dl, r.x, r.y + r.h - LABEL_H, r.w, LABEL_H, ui_rgba(8, 9, 16, hot ? 220 : 200));
    uidl_rect(dl, r.x, r.y, 1.2F, r.h, accent);
    text_fit(dl, r.x + 2.4F, r.y + r.h - LABEL_H + 1.0F, r.w - 4.0F, 3.6F, ok ? ui_rgba(232, 232, 244, 255) : ui_rgba(90, 90, 104, 255), lab);
    if (star) {
        uidl_rect(dl, r.x + r.w - 4.6F, r.y, 4.6F, 4.4F, ui_rgba(8, 9, 16, 200));
        ptxt(dl, r.x + r.w - 3.8F, r.y + 0.7F, 3.0F, ui_rgba(255, 214, 110, 255), "*");
    }
    if (hot) {   // (two outlines: a thicker frame on the one under the cursor)
        uidl_border(dl, r.x, r.y, r.w, r.h, ui_rgba(255, 214, 110, 255));
        uidl_border(dl, r.x + 0.5F, r.y + 0.5F, r.w - 1.0F, r.h - 1.0F, ui_rgba(255, 214, 110, 255));
    } else {
        uidl_border(dl, r.x, r.y, r.w, r.h, ui_rgba(84, 88, 124, 255));
    }
}

// The Random tile's look, drawn: a striped card with a big yellow "?", the same for every game (the games' own Random art is
// not shown since 2026-12-21: one look across the tabs).
static void random_card(UiDrawList *dl, UiRect r, f32 qh, f32 label_h)
{
    uidl_rect(dl, r.x, r.y, r.w, r.h, ui_rgba(40, 32, 14, 255));
    for (f32 x = r.x - r.h; x < r.x + r.w; x += 5.0F) {   // diagonal stripes, clipped to the card by hand
        f32 x0 = x, y0 = r.y + r.h, x1 = x + r.h, y1 = r.y;
        if (x0 < r.x) y0 -= r.x - x0, x0 = r.x;
        if (x1 > r.x + r.w) y1 += x1 - (r.x + r.w), x1 = r.x + r.w;
        if (x1 > x0) uidl_line(dl, x0, y0, x1, y1, ui_rgba(90, 70, 26, 255));
    }
    ptxt(dl, r.x + (r.w - uidl_text_w("?", qh)) * 0.5F, r.y + (r.h - label_h - qh) * 0.5F + 0.5F, qh, ui_rgba(255, 214, 110, 230), "?");
}

static void random_tile(const FsState *st, UiDrawList *dl, UiRect r, bool hot)
{
    random_card(dl, r, r.h - LABEL_H - 3.0F, LABEL_H);
    const EventGlitch eg = eventtile_draw(st, dl, (UiRect){ r.x, r.y, r.w, r.h - LABEL_H });   // (nothing, unless it is a special event: sevent.h)
    uidl_rect(dl, r.x, r.y + r.h - LABEL_H, r.w, LABEL_H, ui_rgba(8, 9, 16, 210));
    uidl_rect(dl, r.x, r.y, 1.2F, r.h, ui_rgba(255, 214, 110, 255));
    text_fit(dl, r.x + 2.4F, r.y + r.h - LABEL_H + 1.0F, r.w - 4.0F, 3.6F, ui_rgba(255, 228, 160, 255), eg.label);
    uidl_border(dl, r.x, r.y, r.w, r.h, hot ? ui_rgba(255, 214, 110, 255) : ui_rgba(84, 88, 124, 255));
    if (hot) uidl_border(dl, r.x + 0.5F, r.y + 0.5F, r.w - 1.0F, r.h - 1.0F, ui_rgba(255, 214, 110, 255));
}

// The close-up: the stage's art over its placeholder card (the game's colour, the initials); the Random
// card when the cursor is on the Random tile (`random` -1; -2 not on it).
static void closeup(const FsState *st, const SessionContent *c, s32 stage, s32 random, UiDrawList *dl)
{
    const UiRect r = { 6.0F, 20.0F, 126.0F, 96.0F };
    uidl_rect(dl, r.x - 1.5F, r.y - 1.5F, r.w + 3.0F, r.h + 3.0F, ui_rgba(84, 88, 124, 255));
    bool rnd = random != -2;
    bool have = !rnd && stage >= 0 && stage < c->nstages;
    s32 g = have ? c->stages[stage].game : rnd ? random : -1;
    u32 gc = rnd ? ui_rgba(255, 214, 110, 255) : game_color(g);
    uidl_rect(dl, r.x, r.y, r.w, r.h, ui_rgba(24, 26, 40, 255));
    if (rnd) {
        random_card(dl, r, 40.0F, 0.0F);
        (void)eventtile_draw(st, dl, r);
    } else if (have) {   // the placeholder card (also what shows until the art resolves)
        for (s32 j = 0; j < 8; j++)
            uidl_rect(dl, r.x, r.y + (f32)j * r.h / 8.0F, r.w, r.h / 8.0F + 0.2F, scale_rgb(gc, (u32)(4 + j), 22u, 255));
        char big[3];
        initials(c->stages[stage].label, big);
        f32 bh = 34.0F;
        ptxt(dl, r.x + (r.w - uidl_text_w(big, bh)) * 0.5F, r.y + (r.h - bh) * 0.5F, bh, ui_rgba(255, 255, 255, 60), big);
        u32 tint = c->stages[stage].ok ? 0xFFFFFFFFu : ui_rgba(110, 110, 120, 255);
        uidl_image_backdrop_f(dl, r.x, r.y, r.w, r.h, UI_IMG_STAGE(g, c->stages[stage].gkind), tint, ui_rgba(12, 12, 18, 255), UI_IMGF_COVER);
    }
    char title[48], sub[48];
    snprintf(title, sizeof title, "%s", rnd ? eventtile_glitch(st).label : have ? c->stages[stage].label : "?");
    snprintf(sub, sizeof sub, "%s%s", rnd ? "A STAGE AT RANDOM" : have ? session_game_label(g) : "", have && !c->stages[stage].ok ? "  (DOES NOT LOAD)" : "");
    text_fit_face(dl, UI_FACE_TITLE, 1.6F, r.x, r.y + r.h + 4.0F, r.w, 7.0F, ui_rgba(240, 240, 250, 255), title);
    uidl_rect(dl, r.x, r.y + r.h + 14.0F, 8.0F, 3.0F, gc);
    ptxt(dl, r.x + 10.0F, r.y + r.h + 13.5F, 4.0F, ui_rgba(170, 172, 196, 255), sub);
}

static void emit_grid(const FsState *st, const SessionContent *c, bool barrier, UiDrawList *dl);

// Half n Half: the two stages picked so far as two chips at the top right (1 the left half, 2 the right), the one being picked lit in the
// picker's colour, the first with a "B: UNDO" under it once it is kept; in the grid layout the first's tile carries a "1".
static void hnh_chips(const FsState *st, const SessionContent *c, UiDrawList *dl, const Grid *G);

static void emit(const FsState *st, const SessionContent *c, bool barrier, UiDrawList *dl)
{
    if (!classic(c)) {
        emit_grid(st, c, barrier, dl);
        return;
    }
    const MenuState *m = &st->menus;
    const PartyState *pa = &st->party;
    Layout L = layout(st, c);
    const u32 text = ui_rgba(232, 232, 244, 255), dim = ui_rgba(150, 152, 178, 255);
    const s32 b0 = dl->count;   // (the list may hold the select screen's commands from this tick: the screen's own start here)
    backdrop(st, c, dl);
    uidl_group(dl, b0, UI_GRP_BACKDROP);
    s32 g0 = dl->count;
    ptxt_title(dl, 6.0F, 4.6F, 6.0F, text, "STAGE SELECT");
    s32 pk = pa->picker;
    char who[48];
    if (m->hnh && pk >= 0) snprintf(who, sizeof who, "P%d PICKS STAGE %d OF 2", (int)pk + 1, st->stagesel.second ? 2 : 1);
    else snprintf(who, sizeof who, pk >= 0 ? "P%d PICKS" : "NOBODY TO PICK", (int)pk + 1);
    ptxt(dl, 6.0F + uidl_text_w("STAGE SELECT", 6.0F) * 1.6F + 5.0F, 7.0F, 4.5F, pk >= 0 ? ui_player_color(pk) : dim, who);
    const SessionTheme *t = party_theme(st, c);
    if (t) {
        char th[48];
        snprintf(th, sizeof th, "THEME  %s", t->label);
        text_fit(dl, 6.0F, 13.2F, 126.0F, 3.4F, dim, th);
    }
    // the stage under the picker's cursor (or its last), close up
    s32 hover = pk >= 0 ? st->stagesel.pick[pk] : -1;
    if (hover < 0) hover = m->stage;
    bool on_random = pk >= 0 && !barrier && ui_hit(feat_rect(&L, L.nfeat), m->cursor_x[pk], m->cursor_y[pk]);
    closeup(st, c, hover, on_random ? -1 : -2, dl);
    // the fighters coming, one line under the close-up
    f32 fx = 6.0F;
    for (s32 p = 0; p < SESSION_MAX_PLAYERS; p++) {
        if (!st->desc.slot[p].active || !m->active[p]) continue;
        char b[40];
        snprintf(b, sizeof b, mslot_cpu(&st->desc.slot[p]) ? "CPU%d %s" : "P%d %s", (int)p + 1,
                 session_slot_label(c, &st->desc.slot[p]));
        f32 w = uidl_text_w(b, 3.2F);
        if (fx + w > 132.0F) break;
        ptxt(dl, fx, 142.0F, 3.2F, ui_player_color(p), b);
        fx += w + 4.0F;
    }
    uidl_group(dl, g0, UI_GRP_LEFT);
    g0 = dl->count;
    // right: featured + Random, then the rest of the page
    bool mix = false;
    s32 mg = css_match_game(m, c);
    for (s32 k = 0; k < L.nrest; k++) mix |= c->stages[L.rest[k]].game != mg;
    ptxt(dl, RIGHT_X, L.feat_y - 5.5F, 3.6F, dim, L.nfeat ? "FEATURED" : "STAGES");
    f32 cx = pk >= 0 ? m->cursor_x[pk] : -100.0F, cy = pk >= 0 ? m->cursor_y[pk] : -100.0F;
    for (s32 k = 0; k <= L.nfeat; k++) {
        UiRect r = feat_rect(&L, k);
        bool hot = ui_hit(r, cx, cy) && !barrier;
        if (k == L.nfeat) {
            random_tile(st, dl, r, hot);
            continue;
        }
        s32 i = L.feat[k];
        char lab[40];
        snprintf(lab, sizeof lab, mix ? "%s %s" : "%s%s", mix ? session_game_label(c->stages[i].game) : "", c->stages[i].label);
        stage_tile(dl, r, lab, c->stages[i].label, UI_IMG_STAGE_THUMB(c->stages[i].game, c->stages[i].gkind), hot, c->stages[i].ok, true,
                   game_color(c->stages[i].game));
    }
    char hdr[48];
    s32 pg = page_now(st, &L);
    snprintf(hdr, sizeof hdr, L.nfeat ? "ALL STAGES" : "%s", mix ? "MIXED MATCH" : session_game_label(mg));
    if (L.nfeat) ptxt(dl, RIGHT_X, L.rest_y - 5.5F, 3.6F, dim, hdr);
    for (s32 k = pg * L.per_page; k < L.nrest && k < (pg + 1) * L.per_page; k++) {
        s32 i = L.rest[k];
        UiRect r = rest_rect(&L, k - pg * L.per_page);
        char lab[40];
        snprintf(lab, sizeof lab, mix ? "%s %s" : "%s%s", mix ? session_game_label(c->stages[i].game) : "", c->stages[i].label);
        stage_tile(dl, r, lab, c->stages[i].label, UI_IMG_STAGE_THUMB(c->stages[i].game, c->stages[i].gkind), ui_hit(r, cx, cy) && !barrier,
                   c->stages[i].ok, false, game_color(c->stages[i].game));
    }
    if (L.pages > 1) {
        for (s32 d = -1; d <= 1; d += 2) {
            UiRect r = classic_arrow_rect(d);
            tile(dl, r, d < 0 ? " <" : " >", ui_hit(r, cx, cy) && !barrier, true, false, dim);
        }
        char pt[16];
        snprintf(pt, sizeof pt, "%d / %d", (int)pg + 1, (int)L.pages);
        ptxt(dl, RIGHT_X + (RIGHT_W - uidl_text_w(pt, 4.0F)) * 0.5F, ARROW_Y + 3.5F, 4.0F, dim, pt);
    }
    uidl_group(dl, g0, UI_GRP_RIGHT);
    g0 = dl->count;
    char hint[64];
    if (pk >= 0 && m->hnh) snprintf(hint, sizeof hint, st->stagesel.second ? "P%d: A PICK STAGE 2   B UNDO STAGE 1" : "P%d: A PICK STAGE 1   B BACK", (int)pk + 1);
    else if (pk >= 0) snprintf(hint, sizeof hint, "P%d: A PICK   B BACK.  THE OTHERS WATCH", (int)pk + 1);
    else snprintf(hint, sizeof hint, "NOBODY TO PICK");
    hnh_chips(st, c, dl, NULL);
    ptxt(dl, (UI_SPACE_W - uidl_text_w(hint, 3.4F)) * 0.5F, 168.0F, 3.4F, dim, hint);
    uidl_group(dl, g0, UI_GRP_FADE);
    // (a barrier's "WAITING FOR" is not drawn here: the debug-font line flashed under the select screen's flow)
    // the picker's cursor on top
    if (pk >= 0 && m->active[pk]) {
        f32 x = m->cursor_x[pk], y = m->cursor_y[pk];
        u32 pc = ui_player_color(pk);
        uidl_line(dl, x, y, x + 3.0F, y + 8.0F, pc);
        uidl_line(dl, x, y, x + 8.0F, y + 3.0F, pc);
        uidl_line(dl, x + 3.0F, y + 8.0F, x + 8.0F, y + 3.0F, pc);
        char tag[4] = { 'P', (char)('1' + pk), 0, 0 };
        ptxt(dl, x + 7.0F, y + 7.0F, 4.0F, pc, tag);
    }
}

// --- the tabs, drawn -------------------------------------------------------------------------------------------------------------------

static const char *game_name(s32 g)   // (the top line's)
{
    static const char *const k[MGAME_COUNT] = { "SMASH 64", "MELEE", "BRAWL", "SMASH 4", "ULTIMATE" };
    return g >= 0 && g < MGAME_COUNT ? k[g] : "?";
}

static f32 label_h(UiRect r) { return r.h * 0.17F < 3.4F ? 3.4F : r.h * 0.17F > 7.0F ? 7.0F : r.h * 0.17F; }

// A stage's tile: the picture (the placeholder, the thumbnail, the render, each covering the last once it resolves), the label on a dark band
// along the bottom, the theme's star. (No game colour on it since 2026-12-20: "remove the color bars".)
static void grid_tile(const SessionContent *c, UiDrawList *dl, s32 v, UiRect r, bool hot, bool star)
{
    const SessionStage *ps = &c->stages[v];
    const u32 gc = game_color(ps->game);
    for (s32 j = 0; j < 8; j++)   // the placeholder: the game's colour, dark, and the initials
        uidl_rect(dl, r.x, r.y + (f32)j * r.h / 8.0F, r.w, r.h / 8.0F + 0.1F, scale_rgb(gc, (u32)(3 + j), 24u, 255));
    char big[3];
    initials(ps->label, big);
    const f32 bh = r.h * 0.5F;
    ptxt(dl, r.x + (r.w - uidl_text_w(big, bh)) * 0.5F, r.y + (r.h - bh) * 0.42F, bh, ui_rgba(255, 255, 255, 40), big);
    const u32 tint = hot ? 0xFFFFFFFFu : ui_rgba(214, 214, 222, 255);
    uidl_image_backdrop_f(dl, r.x, r.y, r.w, r.h, UI_IMG_STAGE_THUMB(ps->game, ps->gkind), tint, ui_rgba(12, 12, 18, 255), UI_IMGF_COVER);
    uidl_image_backdrop_f(dl, r.x, r.y, r.w, r.h, UI_IMG_STAGE_RENDER(ps->game, ps->gkind), tint, ui_rgba(12, 12, 18, 255), UI_IMGF_COVER);
    const f32 lh = label_h(r), th = lh * 0.68F;
    uidl_rect(dl, r.x, r.y + r.h - lh, r.w, lh, ui_rgba(8, 9, 16, hot ? 225 : 200));
    text_fit_face(dl, UI_FACE_TITLE, 1.45F, r.x + lh * 0.45F, r.y + r.h - lh + (lh - th) * 0.5F, r.w - lh * 0.9F, th,
                  hot ? ui_rgba(255, 236, 170, 255) : ui_rgba(236, 236, 246, 255), ps->label);
    if (star) {
        const f32 s = lh * 0.8F;
        uidl_rect(dl, r.x + r.w - s * 1.3F, r.y, s * 1.3F, s, ui_rgba(8, 9, 16, 210));
        ptxt(dl, r.x + r.w - s * 1.05F, r.y + s * 0.12F, s * 0.8F, ui_rgba(255, 214, 110, 255), "*");
    }
    if (hot) uidl_border_w(dl, r.x - 0.4F, r.y - 0.4F, r.w + 0.8F, r.h + 0.8F, ui_rgba(255, 214, 110, 255), 1.0F);
    else uidl_border(dl, r.x, r.y, r.w, r.h, ui_rgba(84, 88, 124, 255));
}

static void grid_random_tile(const FsState *st, UiDrawList *dl, UiRect r, bool hot)
{
    const f32 lh = label_h(r), th = lh * 0.68F;
    random_card(dl, r, (r.h - lh) * 0.7F, lh);
    const EventGlitch eg = eventtile_draw(st, dl, (UiRect){ r.x, r.y, r.w, r.h - lh });   // (nothing, unless it is a special event: sevent.h)
    uidl_rect(dl, r.x, r.y + r.h - lh, r.w, lh, ui_rgba(8, 9, 16, 215));
    text_fit_face(dl, UI_FACE_TITLE, 1.45F, r.x + lh * 0.45F, r.y + r.h - lh + (lh - th) * 0.5F, r.w - lh * 0.9F, th,
                  eg.on ? ui_rgba(255, 120, 110, 255) : ui_rgba(255, 228, 160, 255), eg.label);
    if (hot) uidl_border_w(dl, r.x - 0.4F, r.y - 0.4F, r.w + 0.8F, r.h + 0.8F, ui_rgba(255, 214, 110, 255), 1.0F);
    else uidl_border(dl, r.x, r.y, r.w, r.h, ui_rgba(84, 88, 124, 255));
}

static bool grid_featured(const SessionTheme *t, const Grid *G, s32 tile)
{
    for (s32 f = 0; t && f < t->nfeatured; f++)
        if (t->featured[f] >= 0 && t->featured[f] == G->pick[tile]) return true;
    return false;
}

// The tab bar: L, the games' chips (the one shown lit, a game without a stage dim), R. `cx, cy`: the picker's cursor (the chip under it lit).
static void tab_bar(const FsState *st, const SessionContent *c, UiDrawList *dl, s32 now, f32 cx, f32 cy)
{
    for (s32 w = -2; w < MGAME_COUNT; w++) {
        const UiRect r = tab_rect(c, w);
        if (r.w <= 0.0F) continue;
        const bool hot = ui_hit(r, cx, cy), arrow = w < 0, on = w == now, live = arrow || tab_live(st, c, w);
        const char *lab = w == -1 ? "L" : w == -2 ? "R" : game_chip(w);
        const u32 bg = on ? ui_rgba(255, 214, 110, 255) : hot && live ? ui_rgba(58, 64, 98, 245) : ui_rgba(20, 22, 36, 225);
        uidl_rect(dl, r.x, r.y, r.w, r.h, bg);
        uidl_border(dl, r.x, r.y, r.w, r.h, hot && live ? ui_rgba(255, 214, 110, 255) : ui_rgba(84, 88, 124, 255));
        const u32 tc = on ? ui_rgba(20, 20, 30, 255) : !live ? ui_rgba(80, 82, 100, 255) : arrow ? ui_rgba(170, 172, 196, 255) : ui_rgba(232, 232, 244, 255);
        ptxt(dl, r.x + (r.w - uidl_text_w(lab, TAB_TH) * 1.1F) * 0.5F, r.y + (r.h - TAB_TH) * 0.5F, TAB_TH, tc, lab);
    }
}

static void hnh_chips(const FsState *st, const SessionContent *c, UiDrawList *dl, const Grid *G)
{
    const MenuState *m = &st->menus;
    if (!m->hnh) return;
    const s32 pk = st->party.picker;
    const u32 pc = pk >= 0 ? ui_player_color(pk) : ui_rgba(150, 152, 178, 255), dim = ui_rgba(150, 152, 178, 255), text = ui_rgba(232, 232, 244, 255);
    const bool second = st->stagesel.second != 0;
    const f32 cw = 72.0F, ch = 5.2F, y = 9.6F;   // (a row under the title line)
    for (s32 k = 0; k < 2; k++) {
        const f32 x = 6.0F + (f32)k * (cw + 3.0F);
        const bool live = (k == 0) != second;   // (the one being picked now)
        const s32 sg = k == 0 ? (second ? st->stagesel.stage1 : -1) : st->stagesel.stage2;
        uidl_rect(dl, x, y, cw, ch, live ? (pc & 0x00FFFFFFu) | 0x66000000u : ui_rgba(20, 22, 36, 200));
        uidl_rect(dl, x, y, 1.0F, ch, live ? pc : dim);
        char nm[48];
        const char *side = k == 0 ? "LEFT" : "RIGHT";
        if (sg >= 0 && sg < c->nstages) snprintf(nm, sizeof nm, "%d %s: %s", (int)k + 1, side, c->stages[sg].label);
        else snprintf(nm, sizeof nm, live ? "%d %s: PICKING" : "%d %s", (int)k + 1, side);
        text_fit(dl, x + 2.4F, y + 0.7F, cw - 3.4F, 3.6F, sg >= 0 ? text : live ? pc : dim, nm);
    }
    if (G && st->stagesel.stage1 >= 0 && second) {   // the first stage's tile: its badge, in the tile's top right corner
        const s32 t = grid_tile_of(G, st->stagesel.stage1);
        if (t >= 0) {
            const UiRect r = grid_rect(G, t);
            uidl_rect(dl, r.x + r.w - 9.0F, r.y + 1.5F, 7.5F, 7.5F, ui_rgba(255, 214, 110, 255));
            ptxt_title(dl, r.x + r.w - 7.4F, r.y + 2.2F, 4.6F, ui_rgba(20, 20, 30, 255), "1");
        }
    }
}

// Groups (the app's transitions, main.c stage_present): the backdrop; LEFT the top line; RIGHT the tiles (what a tab swap swipes across);
// FADE the bottom line and the tab bar; the cursor last, plain.
static void emit_grid(const FsState *st, const SessionContent *c, bool barrier, UiDrawList *dl)
{
    const MenuState *m = &st->menus;
    const PartyState *pa = &st->party;
    const Grid G = grid(st, c);
    const u32 text = ui_rgba(232, 232, 244, 255), dim = ui_rgba(150, 152, 178, 255);
    const s32 b0 = dl->count;
    backdrop(st, c, dl);
    uidl_group(dl, b0, UI_GRP_BACKDROP);
    s32 g0 = dl->count;
    // the top line: the title, who picks, the theme; on the right the stage under the cursor and its game
    ptxt_title(dl, 6.0F, 3.6F, 5.0F, text, "STAGE SELECT");
    const s32 pk = pa->picker;
    char who[48];
    if (m->hnh && pk >= 0) snprintf(who, sizeof who, "P%d PICKS STAGE %d OF 2", (int)pk + 1, st->stagesel.second ? 2 : 1);
    else snprintf(who, sizeof who, pk >= 0 ? "P%d PICKS" : "NOBODY TO PICK", (int)pk + 1);
    f32 x = 6.0F + uidl_text_w("STAGE SELECT", 5.0F) * 1.6F + 4.0F;
    ptxt(dl, x, 5.0F, 3.8F, pk >= 0 ? ui_player_color(pk) : dim, who);
    x += uidl_text_w(who, 3.8F) + 6.0F;
    const SessionTheme *t = party_theme(st, c);
    const f32 cx = pk >= 0 && !barrier ? m->cursor_x[pk] : -100.0F, cy = pk >= 0 && !barrier ? m->cursor_y[pk] : -100.0F;
    const s32 at = grid_at(&G, cx, cy);
    if (at >= 0) {   // (the right end of the line is the app's: its F1 / F3 hints)
        char name[64];
        if (at == G.n) snprintf(name, sizeof name, "%s", eventtile_glitch(st).label);
        else snprintf(name, sizeof name, "%s  -  %s", c->stages[G.pick[at]].label, game_name(c->stages[G.pick[at]].game));
        text_fit_face(dl, UI_FACE_TITLE, 1.45F, x, 4.4F, 220.0F - x, 4.6F, ui_rgba(255, 236, 170, 255), name);
    } else if (t) {
        char th[48];
        snprintf(th, sizeof th, "THEME  %s", t->label);
        text_fit(dl, x, 5.0F, 220.0F - x, 3.6F, dim, th);
    }
    uidl_group(dl, g0, UI_GRP_LEFT);
    g0 = dl->count;
    // the tiles (the one under the cursor last, so its frame is on top)
    for (s32 tt = 0; tt <= G.n; tt++) {
        if (tt == at) continue;
        const UiRect r = grid_rect(&G, tt);
        if (tt == G.n) grid_random_tile(st, dl, r, false);
        else grid_tile(c, dl, G.pick[tt], r, false, grid_featured(t, &G, tt));
    }
    if (at >= 0) {   // the hovered tile, a little larger
        UiRect r = grid_rect(&G, at);
        const f32 gx = r.w * 0.04F, gy = r.h * 0.04F;
        r.x -= gx, r.y -= gy, r.w += 2.0F * gx, r.h += 2.0F * gy;
        if (at == G.n) grid_random_tile(st, dl, r, true);
        else grid_tile(c, dl, G.pick[at], r, true, grid_featured(t, &G, at));
    }
    uidl_group(dl, g0, UI_GRP_RIGHT);
    g0 = dl->count;
    // the bottom line: the fighters coming, the controls, the tab bar
    f32 fx = 6.0F;
    for (s32 p = 0; p < SESSION_MAX_PLAYERS; p++) {
        if (!st->desc.slot[p].active || !m->active[p]) continue;
        char b[40];
        snprintf(b, sizeof b, mslot_cpu(&st->desc.slot[p]) ? "CPU%d %s" : "P%d %s", (int)p + 1, session_slot_label(c, &st->desc.slot[p]));
        f32 w = uidl_text_w(b, 3.2F);
        if (fx + w > 110.0F) break;
        ptxt(dl, fx, 169.5F, 3.2F, ui_player_color(p), b);
        fx += w + 4.0F;
    }
    char hint[64];
    if (pk >= 0 && m->hnh) snprintf(hint, sizeof hint, st->stagesel.second ? "P%d: A PICK STAGE 2   B UNDO STAGE 1" : "P%d: A PICK STAGE 1   B BACK", (int)pk + 1);
    else if (pk >= 0) snprintf(hint, sizeof hint, "P%d: A PICK   B BACK   L R GAME", (int)pk + 1);
    else snprintf(hint, sizeof hint, "NOBODY TO PICK");
    const f32 tab_x0 = tab_rect(c, -1).x;
    ptxt(dl, tab_x0 - 5.0F - uidl_text_w(hint, 3.2F), 169.5F, 3.2F, dim, hint);
    tab_bar(st, c, dl, G.game, cx, cy);
    hnh_chips(st, c, dl, &G);
    uidl_group(dl, g0, UI_GRP_FADE);
    if (pk >= 0 && m->active[pk]) {   // the picker's cursor on top
        const f32 px = m->cursor_x[pk], py = m->cursor_y[pk];
        const u32 pc = ui_player_color(pk);
        uidl_line(dl, px, py, px + 3.0F, py + 8.0F, pc);
        uidl_line(dl, px, py, px + 8.0F, py + 3.0F, pc);
        uidl_line(dl, px + 3.0F, py + 8.0F, px + 8.0F, py + 3.0F, pc);
        char tag[4] = { 'P', (char)('1' + pk), 0, 0 };
        ptxt(dl, px + 7.0F, py + 7.0F, 4.0F, pc, tag);
    }
}

s32 stagesel_step(FsState *st, const SessionContent *c, const PadFrame *in, bool barrier, UiDrawList *dl)
{
    MenuState *m = &st->menus;
    PartyState *pa = &st->party;
    const bool cl = classic(c);
    Layout L;
    Grid G;
    if (cl) L = layout(st, c);
    else G = grid(st, c);
    s32 joined = 0;
    for (s32 p = 0; p < SESSION_MAX_PLAYERS; p++) joined += m->active[p] != 0;
    if (!joined || (cl ? L.nfeat == 0 && L.nrest == 0 : G.n == 0)) { // everyone left (or nothing to offer): back to the character select
        st->phase = SESSION_CSS;
        m->css_phase = CSS_SELECT;
        emit(st, c, barrier, dl);
        return -1;
    }
    if (pa->picker < 0 || !m->active[pa->picker]) { // (the picker left: party_player_left drew another)
        pa->picker = (s8)party_draw(st);
        if (pa->picker >= 0) st->stagesel.pick[pa->picker] = m->stage;
    }
    s32 pk = pa->picker, picked = -1;
    const u8 page0 = pa->page;
    if (st->stagesel.swipe) st->stagesel.swipe--;
    if (!barrier && pk >= 0) {
        u16 pr = ui_pressed(m, in, pk);
        ui_move_cursor(m, in, pk);
        s32 at = AT_NONE;
        if (cl) at = at_cursor(st, c, &L, m->cursor_x[pk], m->cursor_y[pk]);
        else {
            const s32 t = grid_at(&G, m->cursor_x[pk], m->cursor_y[pk]);
            at = t < 0 ? AT_NONE : t == G.n ? AT_RANDOM : G.pick[t];
            for (s32 w = -2; w < MGAME_COUNT && at == AT_NONE; w++)   // the tab bar's chips
                if (ui_hit(tab_rect(c, w), m->cursor_x[pk], m->cursor_y[pk])) at = w == -1 ? AT_PREV : w == -2 ? AT_NEXT : AT_TAB(w);
        }
        if (at >= 0) st->stagesel.pick[pk] = (s16)at;
        if (pr & PAD_A) {
            if (at >= 0 && c->stages[at].ok) picked = at;
            else if (at == AT_RANDOM) {
                if (pa->event) {   // not a stage: the event's screen (sevent.h)
                    st->stagesel.locked[pk] = 1;
                    emit(st, c, barrier, dl);
                    return STAGESEL_EVENT;
                }
                picked = stagesel_random_stage(st, c);
            }
            else if (at == AT_PREV || at == AT_NEXT) page_step(st, c, cl ? &L : NULL, at == AT_PREV ? -1 : 1);
            else if (at <= AT_TAB(0) && tab_live(st, c, AT_TAB(0) - at)) pa->page = (u8)(AT_TAB(0) - at);
        } else if (pr & (PAD_L | PAD_R)) {   // L / R: the page (the tab) before / after
            page_step(st, c, cl ? &L : NULL, (pr & PAD_L) ? -1 : 1);
        } else if ((pr & PAD_B) && m->hnh && st->stagesel.second) {   // Half n Half: the first stage taken back
            st->stagesel.stage1 = -1, st->stagesel.second = 0;
        } else if (pr & PAD_B) { // back out: everyone returns to the character select, still locked
            st->phase = SESSION_CSS;
            m->css_phase = CSS_READY;
            emit(st, c, barrier, dl);
            return -1;
        }
        if (picked >= 0 && m->hnh && !st->stagesel.second) {   // Half n Half: the first stage is kept, the second is picked next
            st->stagesel.stage1 = (s16)picked, st->stagesel.second = 1;
            picked = -1;
        } else if (picked >= 0) {
            if (m->hnh) st->stagesel.stage2 = (s16)picked;
            st->stagesel.pick[pk] = (s16)picked;
            st->stagesel.locked[pk] = 1;
        }
    }
    if (pa->page != page0) st->stagesel.swipe = STAGESEL_SWIPE_TICKS;   // (a tab swap: the swipe, silent but for its first tick)
    emit(st, c, barrier, dl);
    return picked;
}
