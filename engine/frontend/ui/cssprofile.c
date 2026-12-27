// cssprofile.c — the profile layout: geometry, lists and the draw (cssprofile.h). The step that drives it is css.c's (it shares the lock rules).
#include "cssprofile.h"

#include <stdio.h>
#include <string.h>

#include "../fsession.h"

// ---- geometry ----

void css_profile_split(s32 njoined, s32 idx, f32 out[4])
{
    const s32 n = njoined < 1 ? 1 : njoined;
    const s32 k = idx < 0 ? 0 : idx >= n ? n - 1 : idx;
    const f32 w = (UI_SPACE_W - 2.0F * CSSP_MARGIN - (f32)(n - 1) * CSSP_MARGIN) / (f32)n;
    out[0] = CSSP_MARGIN + (f32)k * (w + CSSP_MARGIN), out[1] = CSSP_MARGIN, out[2] = w, out[3] = UI_SPACE_H - 2.0F * CSSP_MARGIN;
}

static f32 clampf(f32 v, f32 lo, f32 hi) { return v < lo ? lo : v > hi ? hi : v; }

void css_profile_layout(const f32 box[4], CssProfileLay *o)
{
    memset(o, 0, sizeof *o);
    memcpy(o->box, box, sizeof o->box);
    const f32 x = box[0], y = box[1], w = box[2], h = box[3];
    o->head_h = 11.0F, o->foot_h = 31.0F;
    const f32 gw = clampf(0.085F * w, 11.0F, 17.0F), fw = clampf(0.10F * w, 13.0F, 20.0F), gap = 0.8F, in = 1.5F;
    const f32 ly = y + o->head_h, lh = h - o->head_h - o->foot_h;
    o->games[0] = x + in, o->games[1] = ly, o->games[2] = gw, o->games[3] = lh;
    o->fighters[0] = x + in + gw + gap, o->fighters[1] = ly, o->fighters[2] = fw, o->fighters[3] = lh;
    const f32 lr = o->fighters[0] + fw + in;   // (the lists' right edge)
    o->model[0] = lr, o->model[1] = y + o->head_h, o->model[2] = x + w - lr, o->model[3] = h - o->head_h - o->foot_h;   // (between the head and the foot: the upper body fills it)
    o->row_h = fw * 1.05F;   // (a portrait icon a row)
    o->grow = w > 150.0F ? 8.0F : 6.5F;
    s32 nv = (s32)(lh / o->row_h), gv = (s32)(lh / o->grow);
    if (!(nv & 1)) nv--;
    if (!(gv & 1)) gv--;
    o->nvis = nv < 1 ? 1 : nv, o->gnvis = gv < 1 ? 1 : gv;
}

// ---- the lists ----

s32 css_profile_games(const SessionContent *c, s32 out[])
{
    s32 n = 0;
    for (s32 g = 0; g < MGAME_COUNT; g++)
        if (c->games & (1u << g)) out[n++] = g;
    return n;
}

s32 css_profile_fighters(const SessionContent *c, s32 game, s16 *out, s32 max)
{
    const CssLattice *L = &c->css;
    s32 n = 0;
    if (L->ok && L->train && L->nslot > 0 && L->nslot <= CSS_LAT_SLOTS) {   // the slices' order: the train layout's slots, one per cell
        s16 at[CSS_LAT_SLOTS];
        for (s32 q = 0; q < L->nslot; q++) at[q] = -1;
        for (s32 i = 0; i < c->ncells; i++) {
            const s32 q = L->cell_slot[0][i];
            if (session_cell_game(c, i) == game && q >= 0 && q < L->nslot) at[q] = (s16)i;
        }
        for (s32 q = 0; q < L->nslot && n < max; q++)
            if (at[q] >= 0) out[n++] = at[q];
        return n;
    }
    for (s32 i = 0; i < c->ncells && n < max; i++)
        if (session_cell_game(c, i) == game) out[n++] = (s16)i;
    return n;
}

s32 css_profile_index(const s16 *list, s32 n, s32 cell)
{
    for (s32 i = 0; i < n; i++)
        if (list[i] == cell) return i;
    return -1;
}

s32 css_profile_row(s32 n, s32 sel, s32 nvis, s32 k)
{
    const s32 i = sel - nvis / 2 + k;
    if (k < 0 || k >= nvis || n <= 0) return -1;
    if (n >= nvis) return ((i % n) + n) % n;   // (a list that fills the rows runs round: the ends join, as the steps do)
    return i >= 0 && i < n ? i : -1;
}

s32 css_profile_wrap(s32 n, s32 sel, s32 dir)
{
    if (n <= 0) return -1;
    s32 s = sel + dir;
    if (s < 0) s = n - 1;
    if (s >= n) s = 0;
    return s;
}

s32 css_profile_nav(f32 *hold, f32 axis)
{
    const f32 a = axis < 0.0F ? -axis : axis;
    if (a < CSSP_STICK_ON) {
        *hold = 0.0F;
        return 0;
    }
    const s32 d = axis < 0.0F ? -1 : 1;
    const f32 h = *hold;
    if (h == 0.0F || (h > 0.0F) != (d > 0)) {   // a fresh press, or the other way round
        *hold = (f32)d * 1.0F;
        return d;
    }
    f32 t = (h < 0.0F ? -h : h) + 1.0F;
    s32 step = 0;
    if (t >= CSSP_NAV_FIRST) step = d, t = CSSP_NAV_FIRST - CSSP_NAV_REPEAT;
    *hold = (f32)d * t;
    return step;
}

// ---- the draw ----

static u32 with_alpha(u32 c, u32 a) { return (c & 0x00FFFFFFu) | (a << 24); }
// A player's colour dimmed to k / 255 of its brightness, opaque.
static u32 dim(u32 c, u32 k)
{
    const u32 r = (c & 0xFF) * k / 255u, g = ((c >> 8) & 0xFF) * k / 255u, b = ((c >> 16) & 0xFF) * k / 255u;
    return ui_rgba(r, g, b, 255);
}

static const char *game_name(s32 g)
{
    static const char *const k[MGAME_COUNT] = { "64", "MEL", "BRL", "S4", "ULT" };
    return g >= 0 && g < MGAME_COUNT ? k[g] : "?";
}
static const char *game_full(s32 g)
{
    static const char *const k[MGAME_COUNT] = { "SMASH 64", "MELEE", "BRAWL", "SMASH 4", "ULTIMATE" };
    return g >= 0 && g < MGAME_COUNT ? k[g] : "?";
}
static const char *game_title(s32 g)
{
    static const char *const k[MGAME_COUNT] = { "SUPER SMASH BROS.", "SUPER SMASH BROS. MELEE", "SUPER SMASH BROS. BRAWL", "SUPER SMASH BROS. FOR WII U", "SUPER SMASH BROS. ULTIMATE" };
    return g >= 0 && g < MGAME_COUNT ? k[g] : "";
}

// Text left-aligned in a width, shrunk to fit (the faces' widths estimated: a capital is about FW of its height wide, the title face wider).
static void text_l(UiDrawList *dl, u32 face, f32 x, f32 y, f32 w, f32 h, u32 col, const char *s)
{
    const f32 fw = face == UI_FACE_TITLE ? 1.6F : 1.1F, tw = fw * (f32)strlen(s);
    if (tw * h > w && tw > 0.0F) h = w / tw;
    uidl_text_face(dl, face, x, y, h, col, s);
}
static void text_c(UiDrawList *dl, u32 face, f32 x, f32 y, f32 w, f32 h, u32 col, const char *s)
{
    const f32 fw = face == UI_FACE_TITLE ? 1.6F : 1.1F, tw = fw * (f32)strlen(s);
    if (tw * h > w && tw > 0.0F) h = w / tw;
    uidl_text_face(dl, face, x + (w - tw * h) * 0.5F, y, h, col, s);
}

// The portrait art of a fighter (the same ids the select's cells use).
static u32 art_id(s32 game, s32 kind)
{
    switch (game) {
    case MGAME_SSB64: return UI_IMG_PORTRAIT(kind);
    case MGAME_MELEE: return UI_IMG_MELEE_PORTRAIT(kind);
    case MGAME_BRAWL: return UI_IMG_BRAWL_PORTRAIT(kind);
    case MGAME_SM4SH: return UI_IMG_SM4SH_ICON(kind, 0);
    case MGAME_ULTIMATE: return UI_IMG_ULT_ICON(kind, 0);
    default: return 0;
    }
}

// One list: its rows, the selection in the middle row. label != NULL: short text rows (the games); else a portrait icon per row (cells[i], in `game`).
static void emit_list(UiDrawList *dl, const SessionContent *c, const f32 r[4], f32 row_h, s32 nvis, s32 n, s32 sel, bool focus, u32 pc, const char *const *label,
                      const s16 *cells, s32 game)
{
    uidl_rect(dl, r[0], r[1], r[2], r[3], ui_rgba(8, 9, 14, focus ? 215 : 170));
    const f32 mid_y = r[1] + 0.5F * (r[3] - (f32)nvis * row_h);   // (the rows centred in the list's height)
    for (s32 k = 0; k < nvis; k++) {
        const s32 i = css_profile_row(n, sel, nvis, k);
        if (i < 0) continue;
        const f32 y = mid_y + (f32)k * row_h;
        const s32 away = k > nvis / 2 ? k - nvis / 2 : nvis / 2 - k;
        const bool on = i == sel;
        const u32 a = on ? 255u : (u32)(215 - 38 * away < 70 ? 70 : 215 - 38 * away);
        if (label) {
            u32 col = on ? (focus ? ui_rgba(255, 255, 255, 255) : ui_rgba(215, 215, 225, 255)) : ui_rgba(225, 226, 238, 255);
            if (on) {
                uidl_rect(dl, r[0] + 0.5F, y, r[2] - 1.0F, row_h, focus ? dim(pc, 170) : dim(pc, 70));
                uidl_border(dl, r[0] + 0.5F, y, r[2] - 1.0F, row_h, focus ? pc : dim(pc, 150));
            }
            const f32 th = row_h * 0.55F;
            text_c(dl, UI_FACE_BODY, r[0] + 0.8F, y + 0.5F * (row_h - th), r[2] - 1.6F, th, with_alpha(col, a), label[i]);
        } else {
            const s32 e = session_cell_entry(c, cells[i], game);
            const SessionFighter *f = e >= 0 ? &c->roster[e] : NULL;
            const bool ok = f && f->ok && f->avail;
            const f32 in = 0.8F, ix = r[0] + in, iy = y + in, iw = r[2] - 2.0F * in, ih = row_h - 2.0F * in;
            const u32 bg = ui_rgba(22, 23, 32, 255);
            const u32 id = f ? art_id(game, f->kind) : 0;
            uidl_rect(dl, ix, iy, iw, ih, bg);
            if (id) uidl_image_backdrop(dl, ix, iy, iw, ih, id, ok ? ui_rgba(255, 255, 255, a) : ui_rgba(90, 90, 90, a), bg);
            if (on) uidl_border_w(dl, ix, iy, iw, ih, focus ? pc : dim(pc, 150), focus ? 1.4F : 1.0F);
        }
    }
    uidl_border(dl, r[0], r[1], r[2], r[3], focus ? with_alpha(pc, 255) : ui_rgba(60, 62, 84, 255));
}

static void emit_box(const MenuState *m, const SessionContent *c, UiDrawList *dl, s32 p, const f32 box[4])
{
    CssProfileLay L;
    css_profile_layout(box, &L);
    const u32 pc = ui_player_color(p), white = ui_rgba(240, 241, 250, 255), faint = ui_rgba(150, 152, 172, 255);
    // the ground: the player's colour sinking to near black, lit from the model's side
    uidl_quad(dl, box[0] + 0.5F * box[2], box[1] + 0.5F * box[3], box[2], box[3], 0.0F, dim(pc, 62), ui_rgba(9, 10, 15, 255));
    const s32 g = m->game[p];
    const s32 cell = m->pick[p];
    const s32 e = cell >= 0 && cell < c->ncells ? session_cell_entry(c, cell, g) : -1;
    const SessionFighter *f = e >= 0 ? &c->roster[e] : NULL;
    // the live model, in profile and waist up, over the ground
    if (f) {
        const u32 flags = css_costume_themed(m, p) ? (u32)UI_MODELF_THEME << 24 : 0u;
        uidl_model(dl, L.model[0], L.model[1], L.model[2], L.model[3], UI_MODEL_PROFILE_FIGHTER,
                   (u32)(f->kind & 0xFF) | (u32)css_costume_index(m, p) << 8 | (u32)p << 16 | flags, (u32)g, 0u);
    }
    // a veil down the lists' side and along the head and foot, so the text reads over any fighter
    uidl_rect(dl, box[0], box[1], L.model[0] - box[0], box[3], ui_rgba(0, 0, 0, 90));
    uidl_rect(dl, L.model[0], box[1], L.model[2], L.head_h, ui_rgba(0, 0, 0, 110));
    uidl_rect(dl, box[0], box[1] + box[3] - L.foot_h, box[2], L.foot_h, ui_rgba(0, 0, 0, 165));

    // the head: the port tag, the game's title
    char buf[64];
    snprintf(buf, sizeof buf, css_is_cpu(m, p) ? "P%d CPU" : "P%d", (int)p + 1);
    uidl_text_face(dl, UI_FACE_TITLE, box[0] + 2.5F, box[1] + 2.0F, 6.0F, pc, buf);
    text_l(dl, UI_FACE_BODY, box[0] + 2.0F + 1.6F * 6.0F * (f32)strlen(buf) + 3.0F, box[1] + 3.6F, box[2] - 14.0F - 1.6F * 6.0F * (f32)strlen(buf), 3.8F, faint, game_title(g));

    // the lists
    s32 games[MGAME_COUNT];
    const s32 ng = css_profile_games(c, games);
    const char *glabel[MGAME_COUNT];
    for (s32 i = 0; i < ng; i++) glabel[i] = game_name(games[i]);
    s32 gsel = 0;
    for (s32 i = 0; i < ng; i++)
        if (games[i] == g) gsel = i;
    const bool gfocus = (m->prof_focus >> p & 1u) != 0;
    emit_list(dl, c, L.games, L.grow, L.gnvis, ng, gsel, gfocus, pc, glabel, NULL, 0);
    static s16 cells[SESSION_MAX_CELLS];   // (the draw runs on one thread, once a tick or frame)
    const s32 nf = css_profile_fighters(c, g, cells, SESSION_MAX_CELLS);
    const s32 fsel = css_profile_index(cells, nf, cell);
    emit_list(dl, c, L.fighters, L.row_h, L.nvis, nf, fsel < 0 ? 0 : fsel, !gfocus, pc, NULL, cells, g);

    // the foot: the fighter's name, its game, its costume, and the lock
    const f32 fy = box[1] + box[3] - L.foot_h, fx = box[0] + 2.5F, fw = box[2] - 5.0F;
    const char *name = f ? session_costume_label(c, e, css_costume_index(m, p)) : cell >= 0 && cell < c->ncells ? c->cells[cell].label : "?";
    const f32 nh = box[2] > 150.0F ? 9.0F : 7.0F;
    text_l(dl, UI_FACE_TITLE, fx, fy + 1.5F, fw, nh, f && f->ok ? white : faint, name);
    const s32 nc = f && f->ncostumes ? f->ncostumes : 1;
    if (css_costume_themed(m, p)) snprintf(buf, sizeof buf, "%s   THEME COLOR", game_full(g));
    else snprintf(buf, sizeof buf, "%s   COLOR %d / %d", game_full(g), (int)css_costume_index(m, p) + 1, (int)nc);
    text_l(dl, UI_FACE_BODY, fx, fy + 1.5F + nh + 1.2F, fw, 3.6F, faint, buf);
    if (m->ready[p]) {   // locked: a band across the foot
        const f32 by = fy + L.foot_h - 6.0F - 7.0F;   // (clear of the screen's bottom edge: the debug line lives there)
        uidl_rect(dl, box[0], by, box[2], 7.0F, dim(pc, 200));
        text_c(dl, UI_FACE_TITLE, box[0], by + 1.2F, box[2], 4.6F, ui_rgba(255, 255, 255, 255), (m->css_phase == CSS_READY || m->css_phase == CSS_START) ? "READY   PRESS START" : "READY");
    } else if (f && !f->ok) {
        text_l(dl, UI_FACE_BODY, fx, fy + L.foot_h - 6.0F - 5.2F, fw, 3.4F, ui_rgba(240, 150, 110, 255), "NOT AVAILABLE");
    } else {
        text_l(dl, UI_FACE_BODY, fx, fy + L.foot_h - 6.0F - 5.2F, fw, 3.2F, ui_rgba(190, 192, 210, 255), "A LOCK   B BACK   X COLOR   < > LIST");
    }
    uidl_border_w(dl, box[0], box[1], box[2], box[3], m->ready[p] ? pc : dim(pc, 170), m->ready[p] ? 1.6F : 1.0F);
}

void css_profile_emit(const MenuState *m, const SessionContent *c, UiDrawList *dl)
{
    uidl_rect(dl, -200.0F, -100.0F, UI_SPACE_W + 400.0F, UI_SPACE_H + 200.0F, ui_rgba(9, 10, 15, 255));
    s32 nj = 0;
    for (s32 p = 0; p < UI_MAX_PLAYERS; p++) nj += m->active[p] != 0;
    if (!nj) {   // nobody yet: the prompt
        const char *t = "PRESS A OR START TO JOIN";
        uidl_text_face(dl, UI_FACE_TITLE, 0.5F * (UI_SPACE_W - 1.35F * 8.0F * (f32)strlen(t)), 0.5F * UI_SPACE_H - 4.0F, 8.0F, ui_rgba(235, 235, 245, 255), t);
        return;
    }
    s32 idx = 0;
    for (s32 p = 0; p < UI_MAX_PLAYERS; p++) {
        if (!m->active[p]) continue;
        f32 box[4];
        css_profile_split(nj, idx++, box);
        emit_box(m, c, dl, p, box);
    }
    if (css_mixed(m, c)) {
        const char *t = "THIS MIX ISN'T SUPPORTED";
        uidl_rect(dl, 0.0F, 80.0F, UI_SPACE_W, 12.0F, ui_rgba(120, 80, 20, 235));
        uidl_text_face(dl, UI_FACE_BODY, 0.5F * (UI_SPACE_W - 1.02F * 5.0F * (f32)strlen(t)), 83.0F, 5.0F, ui_rgba(235, 235, 245, 255), t);
    }
}
