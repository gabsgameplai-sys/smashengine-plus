// trophyscreen.c — see trophyscreen.h. A page of the shell: immediate mode on its draw list, the 3D rectangle drawn
// after the list by trophyscreen_scene.
#include "trophyscreen.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "mesh.h"
#include "trophy.h"
#include "ui/ui.h"
#include "ui_render.h"

// --- palette and text (the shell's) -----------------------------------------------------------------------------------------

#define C_BG ui_rgba(12, 13, 20, 255)
#define C_PANEL ui_rgba(22, 24, 36, 240)
#define C_FRAME ui_rgba(78, 82, 120, 255)
#define C_BTN ui_rgba(34, 37, 56, 255)
#define C_BTN_FOCUS ui_rgba(60, 68, 110, 255)
#define C_TEXT ui_rgba(232, 232, 242, 255)
#define C_DIM ui_rgba(140, 142, 165, 255)
#define C_FAINT ui_rgba(80, 82, 98, 255)
#define C_ACCENT ui_rgba(255, 214, 110, 255)

static void txt_face(UiDrawList *dl, u32 face, f32 x, f32 y, f32 h, u32 col, const char *s)
{
    char piece[UI_TEXT_MAX];
    size_t n = strlen(s), k = UI_TEXT_MAX - 1;
    for (size_t at = 0; at < n; at += k) {   // (a text command holds UI_TEXT_MAX - 1 characters)
        snprintf(piece, sizeof piece, "%.*s", (int)k, s + at);
        uidl_text_face(dl, face, x, y, h, col, piece);
        x += ui_text_w_face(face, piece, h);
    }
}
static void txt(UiDrawList *dl, f32 x, f32 y, f32 h, u32 col, const char *s) { txt_face(dl, UI_FACE_BODY, x, y, h, col, s); }
static void title(UiDrawList *dl, f32 x, f32 y, f32 h, u32 col, const char *s) { txt_face(dl, UI_FACE_TITLE, x, y, h, col, s); }
static f32 txt_w(const char *s, f32 h) { return ui_text_w_face(UI_FACE_BODY, s, h); }

// A line fitted to a width: the height shrinks to fit.
static void txt_fit(UiDrawList *dl, u32 face, f32 x, f32 y, f32 w, f32 h, u32 col, const char *s)
{
    f32 tw = ui_text_w_face(face, s, h);
    if (tw > w && tw > 0.0F) h *= w / tw;
    txt_face(dl, face, x, y, h, col, s);
}

// Words wrapped to a width, from y down to ymax (paragraph breaks are '\n'); returns the y after the last line.
static f32 wrap(UiDrawList *dl, f32 x, f32 y, f32 w, f32 h, f32 lh, f32 ymax, u32 col, const char *s)
{
    char line[256];
    size_t nl = 0;
    line[0] = 0;
    const char *p = s;
    while (*p && y + lh <= ymax) {
        if (*p == '\n') {
            if (nl) txt(dl, x, y, h, col, line);
            y += nl ? lh * 1.5F : lh * 0.5F;
            nl = 0, line[0] = 0, p++;
            continue;
        }
        const char *e = p;
        while (*e && *e != ' ' && *e != '\n') e++;
        char word[96];
        size_t wl = (size_t)(e - p) < sizeof word - 1 ? (size_t)(e - p) : sizeof word - 1;
        memcpy(word, p, wl);
        word[wl] = 0;
        char trial[256];
        snprintf(trial, sizeof trial, "%s%s%s", line, nl ? " " : "", word);
        if (nl && txt_w(trial, h) > w) {
            txt(dl, x, y, h, col, line);
            y += lh;
            snprintf(line, sizeof line, "%s", word);
            nl = strlen(line);
        } else {
            snprintf(line, sizeof line, "%s", trial);
            nl = strlen(line);
        }
        p = e;
        while (*p == ' ') p++;
    }
    if (nl && y + lh <= ymax) {
        txt(dl, x, y, h, col, line);
        y += lh;
    }
    return y;
}

static void frame_rect(UiDrawList *dl, UiRect r, u32 fill, u32 border)
{
    uidl_rect(dl, r.x, r.y, r.w, r.h, fill);
    uidl_border(dl, r.x, r.y, r.w, r.h, border);
}

// --- state ------------------------------------------------------------------------------------------------------------------

static const char *const kGameLabel[MGAME_COUNT] = { "SUPER SMASH BROS.", "MELEE", "BRAWL", "SMASH 4", "ULTIMATE" };

#define RING 4
static struct {
    bool up, single;
    s32 games[MGAME_COUNT], ngames, gi;
    s32 sel[MGAME_COUNT], top[MGAME_COUNT];
    // the current game's names (the list), kept while it is the current one
    char (*names)[TROPHY_NAME_MAX];
    s32 nnames, names_game;
    // the trophy shown: its text and whether its model drew
    TrophyInfo cur;
    s32 cur_game, cur_idx;
    bool cur_loaded, cur_failed;
    // the models the provider holds (dropped oldest first)
    struct { s32 game, idx; } ring[RING];
    f32 fixed_yaw;
    u64 t0;
    f32 rect[4];   // the 3D rectangle in UI space
    bool rect_ok;
} S = { .fixed_yaw = -1.0F, .cur_game = -1, .cur_idx = -1, .names_game = -1 };

static void refresh_games(void)
{
    S.ngames = 0;
    for (s32 g = 0; g < MGAME_COUNT; g++)
        if (trophy_count(g) > 0) S.games[S.ngames++] = g;
    if (S.gi >= S.ngames) S.gi = 0;
}

static void ring_drop(s32 game, s32 idx)
{
    const TrophyProvider *p = trophy_provider(game);
    if (p && p->unload) p->unload(p->ctx, idx);
}

void trophyscreen_release(void)
{
    for (int i = 0; i < RING; i++) {
        if (S.ring[i].idx >= 0 || S.ring[i].game > 0) ring_drop(S.ring[i].game, S.ring[i].idx);
        S.ring[i].game = 0, S.ring[i].idx = -1;
    }
    free(S.names);
    S.names = NULL;
    S.nnames = 0;
    S.names_game = S.cur_game = S.cur_idx = -1;
    S.cur_loaded = false;
    S.up = false;
}

static void load_names(s32 game)
{
    if (S.names_game == game) return;
    free(S.names);
    S.nnames = trophy_count(game);
    S.names = calloc((size_t)(S.nnames ? S.nnames : 1), sizeof *S.names);
    for (s32 i = 0; i < S.nnames; i++) {
        TrophyInfo t;
        if (!trophy_info(game, i, &t)) continue;
        snprintf(S.names[i], sizeof S.names[i], "%s", t.name[0] ? t.name : t.id);
        // a run of trophies with one name (the fighters' three) are numbered
        s32 run = 1;
        size_t l = strlen(S.names[i]);
        for (s32 j = i - 1; j >= 0 && !strncmp(S.names[j], S.names[i], l) && (!S.names[j][l] || !strncmp(S.names[j] + l, " (", 2)); j--) run++;
        if (run > 1) {
            snprintf(S.names[i] + l, sizeof S.names[i] - l, " (%d)", (int)run);
        }
    }
    S.names_game = game;
}

// Make `idx` of `game` the shown trophy: its text, and its model through the provider (the last RING stay loaded).
static void show(s32 game, s32 idx)
{
    if (game == S.cur_game && idx == S.cur_idx) return;
    S.cur_game = game, S.cur_idx = idx;
    memset(&S.cur, 0, sizeof S.cur);
    trophy_info(game, idx, &S.cur);
    const TrophyProvider *p = trophy_provider(game);
    S.cur_loaded = S.cur_failed = false;
    if (!p || !p->load) return;
    bool held = false;
    for (int i = 0; i < RING; i++) held |= S.ring[i].idx == idx && S.ring[i].game == game;
    if (!held) {
        if (S.ring[RING - 1].idx >= 0) ring_drop(S.ring[RING - 1].game, S.ring[RING - 1].idx);
        memmove(&S.ring[1], &S.ring[0], sizeof S.ring[0] * (RING - 1));
        S.ring[0].game = game, S.ring[0].idx = idx;
    }
    S.cur_loaded = p->load(p->ctx, idx);
    S.cur_failed = !S.cur_loaded;
}

void trophyscreen_set_yaw(f32 deg) { S.fixed_yaw = deg < 0.0F ? -1.0F : deg * 3.14159265F / 180.0F; }

bool trophyscreen_open(Shell *sh, s32 game, const char *id, bool single)
{
    refresh_games();
    if (!S.ngames) return false;
    if (!S.up) {
        for (int i = 0; i < RING; i++) S.ring[i].idx = -1, S.ring[i].game = 0;
    }
    s32 gi = 0;
    if (game >= 0) {
        gi = -1;
        for (s32 i = 0; i < S.ngames; i++)
            if (S.games[i] == game) gi = i;
        if (gi < 0) return false;
    }
    S.gi = gi;
    S.single = single;
    s32 g = S.games[gi];
    if (id && id[0]) {
        s32 at = trophy_find(g, id);
        if (at < 0) {   // by number, or by name without the game's prefix and case
            char *end;
            long n = strtol(id, &end, 10);
            if (!*end && n >= 0 && n < trophy_count(g)) at = (s32)n;
        }
        if (at < 0) {
            TrophyInfo t;
            for (s32 i = 0; i < trophy_count(g) && at < 0; i++)
                if (trophy_info(g, i, &t) && (!strcasecmp(t.id, id) || !strcasecmp(t.name, id))) at = i;
        }
        if (at < 0) return false;
        S.sel[g] = at;
    }
    S.up = true;
    S.t0 = 0;
    shell_open(sh, SHELL_TROPHY);
    return true;
}

s32 trophyscreen_count(void) { return S.ngames ? trophy_count(S.games[S.gi]) : 0; }

void trophyscreen_select(s32 index)
{
    if (!S.ngames) return;
    s32 g = S.games[S.gi], n = trophy_count(g);
    S.sel[g] = index < 0 ? 0 : index >= n ? n - 1 : index;
}

bool trophyscreen_current(s32 *game, s32 *index, char *id, size_t n)
{
    if (S.cur_game < 0 || S.cur_idx < 0) return false;
    if (game) *game = S.cur_game;
    if (index) *index = S.cur_idx;
    if (id && n) snprintf(id, n, "%s", S.cur.id);
    return true;
}

// --- the page ---------------------------------------------------------------------------------------------------------------

#define ROW_H 7.0F

bool trophyscreen_page(Shell *sh, UiDrawList *dl, const f32 vis[4], u64 now_ns)
{
    S.rect_ok = false;
    if (!S.t0) S.t0 = now_ns;
    refresh_games();
    uidl_rect(dl, vis[0], vis[1], vis[2] - vis[0], vis[3] - vis[1], C_BG);
    title(dl, 8.0F, 6.0F, 7.0F, C_TEXT, "TROPHIES");
    UiRect back = { 270.0F, 5.0F, 42.0F, 9.0F };
    bool hover_back = ui_hit(back, sh->mx, sh->my);
    frame_rect(dl, back, hover_back ? C_BTN_FOCUS : C_BTN, hover_back ? C_ACCENT : C_FRAME);
    txt(dl, back.x + (back.w - txt_w("BACK", 3.6F)) * 0.5F, back.y + 2.6F, 3.6F, C_TEXT, "BACK");
    if ((sh->clicked && hover_back) || sh->back) return true;
    if (!S.ngames) {
        txt(dl, 8.0F, 24.0F, 3.6F, C_DIM, "NO TROPHIES: OPEN A GAME THAT HAS THEM (MELEE).");
        return false;
    }

    // input: up and down move through the list, left and right change the game (or page the list when there is one game)
    s32 g = S.games[S.gi];
    s32 n = trophy_count(g);
    if (!S.single && S.ngames > 1 && sh->nav_dx) {
        S.gi = (S.gi + (sh->nav_dx > 0 ? 1 : S.ngames - 1)) % S.ngames;
        g = S.games[S.gi];
        n = trophy_count(g);
    } else if (sh->nav_dx) S.sel[g] += sh->nav_dx * (S.single ? 1 : 10);
    S.sel[g] += sh->nav_dy;
    if (sh->wheel_up) S.sel[g] -= 3;
    if (sh->wheel_down) S.sel[g] += 3;
    if (n > 0) S.sel[g] = ((S.sel[g] % n) + n) % n;   // (the list wraps)
    s32 sel = S.sel[g];
    load_names(g);

    const f32 top_y = 22.0F, bottom_y = 167.0F;
    UiRect list = { 6.0F, top_y, 96.0F, bottom_y - top_y };
    UiRect box, text;
    if (S.single) {
        box = (UiRect){ 8.0F, top_y, 150.0F, bottom_y - top_y };
        text = (UiRect){ 166.0F, top_y, 146.0F, bottom_y - top_y };
    } else {
        box = (UiRect){ 106.0F, top_y, 118.0F, 124.0F };
        text = (UiRect){ 228.0F, top_y, 86.0F, bottom_y - top_y };
    }

    // the game's tab (the games with trophies, the current one lit)
    {
        f32 x = S.single ? 80.0F : 110.0F;
        if (!S.single)
            for (s32 i = 0; i < S.ngames; i++) {
                const char *lbl = kGameLabel[S.games[i]];
                f32 w = txt_w(lbl, 3.8F) + 6.0F;
                UiRect t = { x, 7.0F, w, 8.0F };
                bool on = i == S.gi;
                if (sh->clicked && ui_hit(t, sh->mx, sh->my)) S.gi = i;
                frame_rect(dl, t, on ? C_BTN_FOCUS : C_BTN, on ? C_ACCENT : C_FRAME);
                txt(dl, t.x + 3.0F, t.y + 2.2F, 3.8F, on ? C_ACCENT : C_DIM, lbl);
                x += w + 2.0F;
            }
        else txt(dl, x, 8.0F, 4.0F, C_DIM, kGameLabel[g]);
    }

    // the list
    if (!S.single) {
        frame_rect(dl, list, C_PANEL, C_FRAME);
        s32 rows = (s32)((list.h - 4.0F) / ROW_H);
        s32 *top = &S.top[g];
        if (sel < *top) *top = sel;
        if (sel >= *top + rows) *top = sel - rows + 1;
        if (*top > n - rows) *top = n - rows;
        if (*top < 0) *top = 0;
        for (s32 r = 0; r < rows && *top + r < n; r++) {
            s32 i = *top + r;
            UiRect row = { list.x + 2.0F, list.y + 2.0F + (f32)r * ROW_H, list.w - 6.0F, ROW_H - 0.6F };
            bool on = i == sel;
            if (sh->clicked && ui_hit(row, sh->mx, sh->my)) S.sel[g] = sel = i;
            if (on) frame_rect(dl, row, C_BTN_FOCUS, C_ACCENT);
            char num[8];
            snprintf(num, sizeof num, "%d", (int)i + 1);
            txt(dl, row.x + 1.5F, row.y + 1.7F, 3.4F, on ? C_ACCENT : C_FAINT, num);
            txt_fit(dl, UI_FACE_BODY, row.x + 12.0F, row.y + 1.5F, row.w - 14.0F, 3.6F, on ? C_TEXT : C_DIM, S.names[i]);
        }
        if (n > rows) {   // the scroll bar
            f32 th = list.h - 4.0F, kh = th * (f32)rows / (f32)n;
            uidl_rect(dl, list.x + list.w - 3.0F, list.y + 2.0F + th * (f32)*top / (f32)n, 1.2F, kh, C_FRAME);
        }
    }

    show(g, sel);   // (after the clicks above)

    // the stage: the 3D rectangle
    frame_rect(dl, box, ui_rgba(8, 8, 28, 255), C_FRAME);
    S.rect[0] = box.x + 1.0F, S.rect[1] = box.y + 1.0F, S.rect[2] = box.w - 2.0F, S.rect[3] = box.h - 2.0F;
    S.rect_ok = S.cur_loaded;
    if (S.cur_failed) txt(dl, box.x + 6.0F, box.y + box.h * 0.5F, 3.6F, C_DIM, "THIS TROPHY'S MODEL DID NOT LOAD");
    char pos[40];
    snprintf(pos, sizeof pos, "%d / %d", (int)sel + 1, (int)n);
    txt(dl, box.x + 2.0F, box.y + box.h + 3.0F, 3.4F, C_DIM, pos);
    if (!S.single) {
        const char *hint = S.ngames > 1 ? "UP DOWN: TROPHY   LEFT RIGHT: GAME   ESC: BACK" : "UP DOWN: TROPHY   LEFT RIGHT: 10   ESC: BACK";
        txt_fit(dl, UI_FACE_BODY, box.x, box.y + box.h + 9.0F, box.w, 3.0F, C_FAINT, hint);
    }

    // the text
    frame_rect(dl, text, C_PANEL, C_FRAME);
    f32 tx = text.x + 4.0F, tw = text.w - 8.0F, y = text.y + 4.0F;
    txt_fit(dl, UI_FACE_TITLE, tx, y, tw, 5.0F, C_ACCENT, S.cur.name[0] ? S.cur.name : S.cur.id);
    y += 8.5F;
    if (S.cur.series[0]) y = wrap(dl, tx, y, tw, 3.2F, 4.2F, text.y + text.h - 3.0F, C_DIM, S.cur.series) + 2.0F;
    uidl_rect(dl, tx, y - 0.5F, tw, 0.6F, C_FRAME);
    y += 3.0F;
    wrap(dl, tx, y, tw, 3.2F, 4.6F, text.y + text.h - 3.0F, C_TEXT, S.cur.desc);
    if (!S.cur.desc[0] && S.cur.id[0]) txt(dl, tx, y, 3.2F, C_FAINT, "(NO DESCRIPTION ON THIS DISC)");
    return false;
}

void trophyscreen_scene(u32 fb_w, u32 fb_h, const f32 vis[4])
{
    if (!S.up || !S.rect_ok || S.cur_game < 0) return;
    const TrophyProvider *p = trophy_provider(S.cur_game);
    if (!p || !p->draw) return;
    f32 sx = (f32)fb_w / (vis[2] - vis[0]), sy = (f32)fb_h / (vis[3] - vis[1]);
    s32 px = (s32)floorf((S.rect[0] - vis[0]) * sx), pw = (s32)ceilf(S.rect[2] * sx);
    s32 ph = (s32)ceilf(S.rect[3] * sy), py = (s32)fb_h - (s32)floorf((S.rect[1] - vis[1]) * sy) - ph;
    if (pw <= 0 || ph <= 0) return;
    TrophyView v;
    memset(&v, 0, sizeof v);
    // the figure (the trophy and its stand) `fit` = 1 high on y = 0 -- a provider that keeps the stand below y = 0 fits in the frame
    // too (it spans -0.3 .. 1.3) -- seen a little from above
    const f32 fovy = 28.0F, dist = 3.0F;
    f32 aspect = (f32)pw / (f32)ph;
    mesh_mat_perspective(v.proj, fovy, aspect, 0.2F, 40.0F);
    mesh_mat_lookat(v.view, (Vec3){ 0.0F, 0.95F, dist }, (Vec3){ 0.0F, 0.47F, 0.0F }, (Vec3){ 0, 1, 0 });
    if (S.fixed_yaw >= 0.0F) v.yaw = S.fixed_yaw;
    else v.yaw = 0.5F + (f32)((double)(SDL_GetTicksNS() - S.t0) * 1e-9 * 0.7);
    v.fit = 1.0F;
    v.stand = true;
    mesh_viewport(px, py, pw, ph, true);
    p->draw(p->ctx, S.cur_idx, &v);
    mesh_viewport_reset(fb_w, fb_h);
}
