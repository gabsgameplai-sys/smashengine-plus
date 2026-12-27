// rhythm_highway.c — see rhythm_highway.h. Moved out of timingtest.c (2026-12-20, UI-RHYTHMCHART) so the Rhythm Game mode draws the
// rhythm studio preview's highway; at the play layout (k = 1) it draws exactly what timingtest.c drew.
#include "rhythm_highway.h"

#include <math.h>
#include <stdio.h>

#define TT_LOOKAHEAD 126   // the play layout's lookahead in ticks (2.1 s at regular speed)

static const struct { const char *name; u8 r, g, b; } kLane[TTL_COUNT] = {
    { "A", 80, 220, 110 }, { "B", 235, 80, 80 }, { "X", 235, 235, 242 }, { "Y", 200, 205, 220 }, { "L", 90, 150, 255 }, { "R", 120, 185, 255 },
    { "Z", 185, 100, 240 }, { "STICK", 150, 150, 150 }, { "C-STICK", 245, 150, 60 }, { "D-PAD", 160, 200, 190 },
};
const u8 rhw_judge_rgb[TTJ_COUNT][3] = { { 255, 255, 255 }, { 255, 224, 90 }, { 110, 235, 130 }, { 110, 200, 255 }, { 240, 90, 90 } };
#define kJudgeCol rhw_judge_rgb

// Text in the app's UI faces (the CSS's: Orbitron for the body, Michroma for titles; uidl.h UI_FACE_*), widths estimated as rhgame_ui.c's are
// (no renderer is asked: about a capital's height a character for the body face, 1.4 of it for the title face). Until 2026-12-23 (RH-UI) the
// highway drew in the stroke font, the renderer's fallback.
static void ftext(UiDrawList *dl, u32 face, f32 x, f32 y, f32 h, u32 c, const char *s) { uidl_text_face(dl, face, x, y, h, c, s); }
static f32 ftw(u32 face, const char *s, f32 h) { return uidl_text_w_est(s, h) * (face == UI_FACE_TITLE ? 1.40F : 1.02F); }

#define HW_BOX 3.3F   // half-size of a note's box at the play layout's row (7)
// A lane's row on the highway: the lane order, except Y above X (Y sits higher on the controller; 2026-12-05, the player's). Display only:
// the lanes' numbers in charts, takes and the judge are unchanged.
static inline s32 hw_row(s32 lane) { return lane == TTL_X ? TTL_Y : lane == TTL_Y ? TTL_X : lane; }

RhwLayout rhw_layout_play(void)
{
    const RhwLayout L = { 4.0F, 316.0F, 110.0F, 7.0F, 30.0F, 66.0F, (f32)TT_LOOKAHEAD, true, false };
    return L;
}

static inline f32 unit(const RhwLayout *L) { return L->row / 7.0F; }

f32 rhw_speed(const RhwLayout *L) { return (L->x1 - 8.0F * unit(L) - L->hit) / L->lookahead; }   // a note enters at the right edge `lookahead` ticks early

f64 rhw_span(const RhwLayout *L, f64 *ahead)
{
    const f32 sp = rhw_speed(L);
    *ahead = (L->x1 - L->hit) / sp;
    return (L->hit - L->x0 - L->label_w) / sp;
}

// The GameCube's own button shapes for the lanes that look alike as boxes (X / Y: white / grey; L / R: two blues): X a bean standing on the
// right of A, curved round it (concave to the left), Y a bean lying over it (concave downward), L and R the triggers (a flat side toward the
// middle, the round side out). Filled as triangles (UI_CMD_TRI), the outline in `edge`. (2026-12-05, the player's: "maybe they're X Y L R
// silhouettes instead of boxes")
static void note_fan(UiDrawList *dl, f32 x, f32 y, f32 r, f32 a0, f32 a1, s32 n, u32 fill)
{
    // a filled arc from a0 to a1 (radians); each wedge overlaps its neighbours by a third of a step so no seam shows between them
    const f32 st = (a1 - a0) / (f32)n, ov = st * 0.35F;
    for (s32 k = 0; k < n; k++) {
        const f32 t0 = a0 + st * (f32)k - (k ? ov : 0.0F), t1 = a0 + st * (f32)(k + 1) + (k + 1 < n ? ov : 0.0F);
        uidl_tri(dl, x, y, x + cosf(t0) * r, y + sinf(t0) * r, x + cosf(t1) * r, y + sinf(t1) * r, fill, 0);
    }
}

static void note_bean(UiDrawList *dl, f32 cx, f32 cy, f32 h, f32 dir, u32 fill, u32 edge, f32 lw)
{
    // an arc band about a centre rm behind the note (dir: the angle the band's middle faces), its ends capped by half circles; its quads
    // overlap a little (no seams)
    const f32 ri = 0.75F * h, ro = 2.15F * h, rm = 0.5F * (ri + ro), cap = 0.5F * (ro - ri), span = 0.6F;
    const f32 ox = cx - cosf(dir) * rm, oy = cy - sinf(dir) * rm;
    enum { N = 8 };
    const f32 st = 2.0F * span / (f32)N;
    for (s32 pass = 0; pass < 2; pass++)   // (twice: the second covers the first's soft triangle edges, which showed as faint seams)
    for (s32 k = 0; k < N; k++) {
        const f32 t0 = dir - span + st * ((f32)k - (k ? 0.35F : 0.0F)), t1 = dir - span + st * ((f32)(k + 1) + (k + 1 < N ? 0.35F : 0.0F));
        const f32 c0 = cosf(t0), s0 = sinf(t0), c1 = cosf(t1), s1 = sinf(t1);
        uidl_tri(dl, ox + c0 * ri, oy + s0 * ri, ox + c0 * ro, oy + s0 * ro, ox + c1 * ro, oy + s1 * ro, fill, 0);
        uidl_tri(dl, ox + c0 * (ri - 0.05F * h), oy + s0 * (ri - 0.05F * h), ox + c1 * (ro + 0.05F * h), oy + s1 * (ro + 0.05F * h),
                 ox + c1 * ri, oy + s1 * ri, fill, 0);
    }
    for (s32 e = 0; e < 2; e++) {   // the round ends
        const f32 t = e ? dir + span : dir - span, ex = ox + cosf(t) * rm, ey = oy + sinf(t) * rm, out = e ? t + 1.5707964F : t - 1.5707964F;
        note_fan(dl, ex, ey, cap, out - 1.6F, out + 1.6F, 6, fill);
        note_fan(dl, ex, ey, cap, out - 1.6F, out + 1.6F, 6, fill);
    }
    for (s32 k = 0; k < N; k++) {   // (the outer rim, lit)
        const f32 t0 = dir - span + st * (f32)k, t1 = t0 + st;
        uidl_line_w(dl, ox + cosf(t0) * ro, oy + sinf(t0) * ro, ox + cosf(t1) * ro, oy + sinf(t1) * ro, edge, lw);
    }
}

static void note_trigger(UiDrawList *dl, f32 cx, f32 cy, f32 h, f32 side, u32 fill, u32 edge, f32 lw)
{
    // side -1: L (round on the left), +1: R; a 2.6h x 1.8h tab, its inner side flat
    const f32 hh = 0.9F * h, w = 1.3F * h, rc = hh;
    const f32 fx = cx - side * w, rx = cx + side * (w - rc);   // (the flat side's x, the round side's centre)
    const f32 x0 = side < 0.0F ? rx - 0.05F * h : fx, x1 = side < 0.0F ? fx : rx + 0.05F * h;
    uidl_rect(dl, x0, cy - hh, x1 - x0, hh * 2.0F, fill);
    note_fan(dl, rx, cy, rc, side < 0.0F ? 1.5707964F : -1.5707964F, side < 0.0F ? 4.712389F : 1.5707964F, 8, fill);
    uidl_line_w(dl, x0, cy - hh, x1, cy - hh, edge, lw);
}

static void note_disc(UiDrawList *dl, f32 x, f32 y, f32 r, u32 fill)
{
    note_fan(dl, x, y, r, 0.0F, 6.2831855F, 16, fill);
    note_fan(dl, x, y, r, 0.0F, 6.2831855F, 16, fill);   // (twice: no seams, as note_bean)
}

static void note_ring(UiDrawList *dl, f32 x, f32 y, f32 r, s32 n, f32 rot, u32 c, f32 t)
{
    for (s32 k = 0; k < n; k++) {
        const f32 a0 = rot + 6.2831855F * (f32)k / (f32)n, a1 = rot + 6.2831855F * (f32)(k + 1) / (f32)n;
        uidl_line_w(dl, x + cosf(a0) * r, y + sinf(a0) * r, x + cosf(a1) * r, y + sinf(a1) * r, c, t);
    }
}

// A note's face: the GameCube's own shape for its button, so lanes of like colours still tell apart (2026-12-05, the player's): A a large
// circle, B a smaller one, X / Y the beans, L / R the triggers, Z a box (the Z button is a bar), the D-pad a plus, each stick its octagonal gate
// with the stick's round cap in it. A dark glyph on it: the letter, or for the sticks an arrow in the pressed direction (a double arrow when the
// note has both ways on one axis); the C-stick's gate is outlined, its cap marked C. `s` scales it (a hit's flash), `a` is the alpha, `k` the
// layout's unit (line widths).
static void draw_note_face(UiDrawList *dl, f32 cx, f32 cy, f32 s, f32 k, const TtNote *nt, u8 r, u8 g, u8 b, u8 a, bool dim)
{
    const f32 h = HW_BOX * k * s;
    const bool cs = nt->lane == TTL_CSTICK, stick = nt->lane == TTL_STICK || cs;
    const u32 fill = ui_rgba(r, g, b, a), edge = ui_rgba(255, 255, 255, (u8)(a / 2));
    const f32 lw = 0.35F * k;
    u32 ink = dim ? ui_rgba(255, 220, 220, a) : ui_rgba(12, 14, 24, a);
    f32 ts = h * 1.15F;   // (the letter's size)
    switch (nt->lane) {
    case TTL_A: note_disc(dl, cx, cy, 1.2F * h, fill); note_ring(dl, cx, cy, 1.2F * h, 16, 0.0F, edge, lw); ts = h * 1.35F; break;
    case TTL_B: note_disc(dl, cx, cy, 0.95F * h, fill); note_ring(dl, cx, cy, 0.95F * h, 16, 0.0F, edge, lw); ts = h * 1.1F; break;
    case TTL_X: note_bean(dl, cx, cy, h, 0.0F, fill, edge, lw); break;
    case TTL_Y: note_bean(dl, cx, cy, h, -1.5707964F, fill, edge, lw); break;
    case TTL_L: case TTL_R: note_trigger(dl, cx, cy, h, nt->lane == TTL_L ? -1.0F : 1.0F, fill, edge, lw); break;
    case TTL_DPAD: {   // (a plus: its arms 0.8h wide, 2.4h across; no letter)
        const f32 aw = 0.4F * h, al = 1.2F * h;
        uidl_rect(dl, cx - al, cy - aw, al * 2.0F, aw * 2.0F, fill);
        uidl_rect(dl, cx - aw, cy - al, aw * 2.0F, al * 2.0F, fill);
        uidl_line_w(dl, cx - aw, cy - al, cx + aw, cy - al, edge, lw);
        uidl_line_w(dl, cx - al, cy - aw, cx - aw, cy - aw, edge, lw);
        uidl_line_w(dl, cx + aw, cy - aw, cx + al, cy - aw, edge, lw);
        ts = 0.0F;
        break;
    }
    case TTL_STICK: case TTL_CSTICK: {   // (the gate: an octagon, flats facing the axes; the cap: a circle in it)
        const f32 gr = 1.25F * h, rot = 0.3926991F;
        for (s32 pass = 0; pass < 2; pass++)
            for (s32 q = 0; q < 8; q++) {
                const f32 a0 = rot + 0.7853982F * (f32)q - 0.02F, a1 = rot + 0.7853982F * (f32)(q + 1) + 0.02F;
                uidl_tri(dl, cx, cy, cx + cosf(a0) * gr, cy + sinf(a0) * gr, cx + cosf(a1) * gr, cy + sinf(a1) * gr,
                         ui_rgba(r, g, b, cs ? (u8)(a / 4) : (u8)(a / 2)), 0);
            }
        note_ring(dl, cx, cy, gr, 8, rot, cs ? fill : edge, cs ? 0.6F * k : lw);
        note_disc(dl, cx, cy, 0.8F * h, cs ? ui_rgba(r, g, b, (u8)(a * 3 / 5)) : fill);
        if (cs) ink = ui_rgba(255, 255, 255, a);
        break;
    }
    default:   // Z: a box
        uidl_rect(dl, cx - h, cy - h, h * 2.0F, h * 2.0F, fill);
        uidl_border_w(dl, cx - h, cy - h, h * 2.0F, h * 2.0F, edge, 0.4F * k);
        break;
    }
    if (stick && nt->dirs) {   // four-way: an arrow along one axis (horizontal when the note has left or right); both ways on it: a double arrow
        const bool hz = (nt->dirs & (TT_DIR_L | TT_DIR_R)) != 0;
        const bool pos = hz ? (nt->dirs & TT_DIR_R) != 0 : (nt->dirs & TT_DIR_D) != 0, neg = hz ? (nt->dirs & TT_DIR_L) != 0 : (nt->dirs & TT_DIR_U) != 0;
        const f32 ax = hz ? 1.0F : 0.0F, ay = hz ? 0.0F : 1.0F, px = -ay, py = ax, L = h * 0.7F;   // (the head's tip L out; its half-width 0.72 L)
        const bool both = pos && neg;
        const f32 vx = pos ? ax : -ax, vy = pos ? ay : -ay;
        const f32 back = both ? 0.1F : 1.0F;   // (a single arrow's stem runs back L; a double one's heads meet the stem in the middle)
        uidl_line_w(dl, cx - vx * L * back, cy - vy * L * back, cx + vx * L * 0.1F, cy + vy * L * 0.1F, ink, h * 0.3F);
        for (s32 q = 0; q < (both ? 2 : 1); q++) {
            const f32 sx = q ? -vx : vx, sy = q ? -vy : vy;
            uidl_tri(dl, cx + sx * L, cy + sy * L, cx - sx * L * 0.1F * (both ? -1.0F : 1.0F) + px * L * 0.72F, cy - sy * L * 0.1F * (both ? -1.0F : 1.0F) + py * L * 0.72F,
                     cx - sx * L * 0.1F * (both ? -1.0F : 1.0F) - px * L * 0.72F, cy - sy * L * 0.1F * (both ? -1.0F : 1.0F) - py * L * 0.72F, ink, ink);
        }
        if (both) uidl_line_w(dl, cx - vx * L * 0.15F, cy - vy * L * 0.15F, cx + vx * L * 0.15F, cy + vy * L * 0.15F, ink, h * 0.3F);
        if (cs) ftext(dl, UI_FACE_TITLE, cx - 1.25F * h + 0.3F * k, cy - 1.25F * h, 2.0F * s * k, ink, "C");
        return;
    }
    if (stick) {   // (no direction: the stick's cap alone, the C-stick's marked C)
        if (cs) ftext(dl, UI_FACE_TITLE, cx - ftw(UI_FACE_TITLE, "C", ts * 0.8F) * 0.5F, cy - ts * 0.4F, ts * 0.8F, ink, "C");
        return;
    }
    if (ts > 0.0F) {
        char ch[2] = { nt->label[0], 0 };
        ts *= 0.8F;   // (the title face's capitals fill more of their height than the stroke font's did)
        ftext(dl, UI_FACE_TITLE, cx - ftw(UI_FACE_TITLE, ch, ts) * 0.5F, cy - ts * 0.5F, ts, ink, ch);
    }
}

// The hold state shown for note i: the furthest along of the views (ON, then WAIT, then DONE / AUTO, then BROKEN / DROPPED); NULL: a tap.
static const TtHold *shown_hold(const RhwView *v, s32 nv, s32 i)
{
    static const u8 rank[] = { [TT_HOLD_NONE] = 0, [TT_HOLD_WAIT] = 4, [TT_HOLD_ON] = 5, [TT_HOLD_DONE] = 3, [TT_HOLD_AUTO] = 3,
                               [TT_HOLD_BROKEN] = 2, [TT_HOLD_DROPPED] = 1 };
    const TtHold *best = NULL;
    for (s32 k = 0; k < nv; k++) {
        if (!v[k].holds) continue;
        const TtHold *h = &v[k].holds[i];
        if (h->state == TT_HOLD_NONE || h->state > TT_HOLD_DROPPED) continue;
        if (!best || rank[h->state] > rank[best->state]) best = h;
    }
    return best;
}

void rhw_draw(UiDrawList *dl, const RhwLayout *L, const RhwView *views, s32 nview, f64 now_f, s32 now, const f64 *grid, const u8 *bar, s32 ngrid)
{
    const f32 k = unit(L), sp = rhw_speed(L), ROW = L->row, X0 = L->x0, X1 = L->x1, Y0 = L->y0, HIT = L->hit, NX = L->x0 + L->label_w;
    const f32 h = ROW * (f32)TTL_COUNT;
    const bool ov = L->overlay;
    if (ov) {   // over a match: a light veil, darker under the names and in a band round the hit line (the flashes read on any stage)
        uidl_rect(dl, X0, Y0, X1 - X0, h, ui_rgba(8, 10, 22, 56));
        uidl_rect(dl, X0, Y0, NX - X0, h, ui_rgba(8, 10, 22, 120));
        uidl_rect(dl, HIT - HW_BOX * k * 1.7F, Y0, HW_BOX * k * 3.4F, h, ui_rgba(8, 10, 22, 70));
    } else uidl_rect(dl, X0, Y0, X1 - X0, h, ui_rgba(8, 10, 22, 175));
    const f32 nh = (ov ? 2.6F : 3.0F) * k;   // (the lanes' names: the body face's capitals)
    for (s32 l = 0; l < TTL_COUNT; l++) {
        const f32 y = Y0 + (f32)hw_row(l) * ROW;
        if (hw_row(l) & 1) uidl_rect(dl, X0, y, X1 - X0, ROW, ui_rgba(255, 255, 255, ov ? 9 : 12));
        uidl_rect(dl, X0, y + ROW * 0.5F - 0.15F * k, X1 - X0, 0.3F * k, ui_rgba(kLane[l].r, kLane[l].g, kLane[l].b, ov ? 70 : 45));
        ftext(dl, UI_FACE_BODY, X0 + 1.5F * k, y + ROW * 0.5F - nh * 0.5F, nh, ui_rgba(kLane[l].r, kLane[l].g, kLane[l].b, 235), kLane[l].name);
    }
    for (s32 i = 0; grid && i < ngrid; i++) {   // the beat map's lines (bars brighter)
        const f32 x = HIT + (f32)(grid[i] - now_f) * sp;
        if (x < NX || x > X1) continue;
        const bool b = bar && bar[i];
        uidl_rect(dl, x - (b ? 0.25F : 0.15F) * k, Y0, (b ? 0.5F : 0.3F) * k, h, ui_rgba(200, 210, 255, b ? 110 : 45));
    }
    if (nview <= 0 || !views[0].j) {   // (nobody judged: the lanes and the line alone)
        uidl_rect(dl, HIT - 0.6F * k, Y0 - 1.0F * k, 1.2F * k, h + 2.0F * k, ui_rgba(255, 255, 255, 230));
        return;
    }
    const TtJudge *j0 = views[0].j;
    s32 n = j0->n;
    for (s32 v = 1; v < nview; v++)
        if (views[v].j && views[v].j->n < n) n = views[v].j->n;
    for (s32 i = 0; i < n; i++) {   // the hold notes' tails, under the notes: head to end
        const TtHold *hd = shown_hold(views, nview, i);
        if (!hd) continue;
        const TtNote *nt = &j0->notes[i];
        const bool held = hd->state == TT_HOLD_ON, bad = hd->state == TT_HOLD_BROKEN || hd->state == TT_HOLD_DROPPED;
        if ((hd->state == TT_HOLD_DONE || hd->state == TT_HOLD_AUTO) && now - hd->rel_at > 12) continue;   // (let go: it fades out)
        f32 x0 = HIT + (f32)((f64)nt->tick - now_f) * sp, x1 = HIT + (f32)((f64)hd->end - now_f) * sp;
        if (held || hd->state == TT_HOLD_DONE || hd->state == TT_HOLD_AUTO) x0 = HIT;   // (being held: eaten at the hit line)
        if (x0 < NX) x0 = NX;
        if (x1 > X1 - 2.0F * k) x1 = X1 - 2.0F * k;
        if (x1 <= x0) continue;
        const f32 y = Y0 + (f32)hw_row(nt->lane) * ROW + ROW * 0.5F;
        const u8 r = kLane[nt->lane].r, g = kLane[nt->lane].g, b = kLane[nt->lane].b;
        u8 a = held ? 235 : bad ? 120 : 130;
        if (hd->state == TT_HOLD_DONE || hd->state == TT_HOLD_AUTO) a = (u8)(200 - (now - hd->rel_at) * 15);
        const f32 th = (held ? 2.6F : 1.9F) * k;
        if (bad) uidl_rect(dl, x0, y - th * 0.5F, x1 - x0, th, ui_rgba(140, 80, 85, a));
        else {
            if (held) uidl_rect(dl, x0, y - th * 0.5F - 0.7F * k, x1 - x0, th + 1.4F * k, ui_rgba(r, g, b, 60));   // (lit: a glow round it)
            uidl_rect(dl, x0, y - th * 0.5F, x1 - x0, th, ui_rgba(held ? (u8)((r + 255) / 2) : r, held ? (u8)((g + 255) / 2) : g, held ? (u8)((b + 255) / 2) : b, a));
        }
        if (x1 < X1 - 2.0F * k) uidl_rect(dl, x1 - 0.5F * k, y - HW_BOX * k * 0.8F, 1.0F * k, HW_BOX * k * 1.6F, bad ? ui_rgba(140, 80, 85, a) : ui_rgba(r, g, b, a));   // its end
    }
    uidl_rect(dl, HIT - 0.6F * k, Y0 - 1.0F * k, 1.2F * k, h + 2.0F * k, ui_rgba(255, 255, 255, 230));   // the hit line
    for (s32 i = 0; i < n; i++) {
        const TtNote *nt = &j0->notes[i];
        const f32 y = Y0 + (f32)hw_row(nt->lane) * ROW + ROW * 0.5F;
        const f32 x = HIT + (f32)((f64)nt->tick - now_f) * sp;
        if (x > X1 + 8.0F * k) break;   // (the notes are in tick order: the rest are further off)
        const u8 r = kLane[nt->lane].r, g = kLane[nt->lane].g, b = kLane[nt->lane].b;
        bool open = false;   // some view hasn't judged it yet
        s32 miss_at = -1;    // the earliest view's miss
        for (s32 v = 0; v < nview; v++) {
            const TtNote *vn = &views[v].j->notes[i];
            if (vn->judgment == TTJ_NONE) open = true;
            else if (vn->judgment == TTJ_MISS && (miss_at < 0 || vn->judged_at < miss_at)) miss_at = vn->judged_at;
        }
        if (open) {
            if (x >= NX && x <= X1 - 2.0F * k) draw_note_face(dl, x, y, 1.0F, k, nt, r, g, b, 255, false);
        } else if (miss_at >= 0) {   // a miss keeps going past the line, dark red, fading
            const s32 age = now - miss_at;
            if (age <= 40 && x >= NX) draw_note_face(dl, x, y, 1.0F, k, nt, 150, 40, 40, (u8)(220 - age * 4), true);
        }
        for (s32 v = 0; v < nview; v++) {   // a hit flashes on the line and fades (each view's)
            const TtNote *vn = &views[v].j->notes[i];
            if (vn->judgment == TTJ_NONE || vn->judgment == TTJ_MISS) continue;
            const s32 age = now - vn->judged_at;
            if (age > 18 || age < 0) continue;
            const f32 grow = 1.0F + (f32)age * 0.09F;
            const u8 a = (u8)(255 - age * 13);
            draw_note_face(dl, HIT, y, grow, k, nt, kJudgeCol[vn->judgment][0], kJudgeCol[vn->judgment][1], kJudgeCol[vn->judgment][2], a, false);
            if (nview > 1 && views[v].ring)   // (whose hit: a ring in the player's colour, wider for each port after the first)
                note_ring(dl, HIT, y, HW_BOX * k * (1.45F + 0.3F * (f32)v) * grow, 16, 0.0F, (views[v].ring & 0x00FFFFFFu) | ((u32)a << 24), 0.5F * k);
        }
    }
    const RhwView *v0 = &views[0];
    const TtJudge *j = v0->j;
    if (L->stats && v0->holds && v0->last_rel >= 0 && v0->last_rel < j->n) {   // the latest hold's release: right of the press popup, its judgment
        const TtHold *hd = &v0->holds[v0->last_rel];
        const s32 age = now - hd->rel_at;
        if (age >= 0 && age < 45 && hd->state >= TT_HOLD_DONE && hd->state <= TT_HOLD_BROKEN) {
            const u8 a = age < 30 ? 255 : (u8)(255 - (age - 30) * 17);
            char rb[48];
            if (hd->stick) snprintf(rb, sizeof rb, hd->state == TT_HOLD_BROKEN ? "STICK HOLD BROKEN %+.0fF" : "STICK HOLD KEPT", (double)hd->rel_off);
            else if (hd->state == TT_HOLD_BROKEN) snprintf(rb, sizeof rb, "HOLD BROKEN %+.0fF", (double)hd->rel_off);
            else if (hd->state == TT_HOLD_AUTO) snprintf(rb, sizeof rb, "HOLD %s", timingtest_judgment_name(hd->rel));
            else snprintf(rb, sizeof rb, "RELEASE %s %+.0fF", timingtest_judgment_name(hd->rel), (double)hd->rel_off);
            const u8 q = hd->rel < TTJ_COUNT ? hd->rel : TTJ_MISS;
            ftext(dl, UI_FACE_BODY, HIT + 22.0F * k, Y0 - 4.6F * k, 2.6F * k, ui_rgba(kJudgeCol[q][0], kJudgeCol[q][1], kJudgeCol[q][2], a), rb);
        }
    }
    for (s32 v = 0; v < nview; v++) {   // an extra press: a small grey tick on its lane
        const TtJudge *j = views[v].j;
        const s32 age = now - j->extra_tick;
        if (age >= 0 && age < 14)
            uidl_rect(dl, HIT - 1.5F * k, Y0 + (f32)hw_row(j->extra_lane) * ROW + ROW * 0.5F - 1.0F * k, 3.0F * k, 2.0F * k,
                      ui_rgba(190, 190, 200, (u8)(200 - age * 14)));
    }
    if (!L->stats) return;
    char buf[96];
    snprintf(buf, sizeof buf, "COMBO %d", (int)j->combo);
    ftext(dl, UI_FACE_TITLE, X0 + 1.0F * k, Y0 - 5.6F * k, 3.8F * k, j->combo >= 10 ? ui_rgba(255, 224, 90, 255) : ui_rgba(215, 220, 235, 255), buf);
    snprintf(buf, sizeof buf, "SCORE %.0f   ACC %.1f%%   %d / %d", j->score, timingtest_accuracy(j), (int)j->judged, (int)j->n);
    ftext(dl, UI_FACE_BODY, X1 - 1.0F * k - ftw(UI_FACE_BODY, buf, 3.0F * k), Y0 - 5.0F * k, 3.0F * k, ui_rgba(190, 200, 225, 255), buf);
    // the judgment popup: the latest note, above the hit line, with its early / late tag under it
    if (j->last_note >= 0 && now - j->last_tick < 45) {
        const TtNote *nt = &j->notes[j->last_note];
        const s32 age = now - j->last_tick;
        const u8 a = age < 30 ? 255 : (u8)(255 - (age - 30) * 17);
        const char *nm = timingtest_judgment_name(nt->judgment);
        const f32 sz = (nt->judgment == TTJ_EXCELLENT ? 4.6F : 4.2F) * k;
        const f32 y = Y0 - sz - 5.6F * k - (age < 6 ? (f32)(6 - age) * 0.3F * k : 0.0F);
        ftext(dl, UI_FACE_TITLE, HIT - ftw(UI_FACE_TITLE, nm, sz) * 0.5F, y, sz, ui_rgba(kJudgeCol[nt->judgment][0], kJudgeCol[nt->judgment][1], kJudgeCol[nt->judgment][2], a), nm);
        if (nt->off != 0.0F || nt->judgment != TTJ_MISS) {
            snprintf(buf, sizeof buf, "%s %+.0fF", nt->off < -0.5F ? "EARLY" : nt->off > 0.5F ? "LATE" : "ON TIME", (double)nt->off);
            ftext(dl, UI_FACE_BODY, HIT - ftw(UI_FACE_BODY, buf, 2.6F * k) * 0.5F, Y0 - 4.4F * k, 2.6F * k, ui_rgba(200, 205, 225, a), buf);
        }
    }
}
