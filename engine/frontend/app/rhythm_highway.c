// rhythm_highway.c — see rhythm_highway.h. Moved out of timingtest.c (2026-12-20, UI-RHYTHMCHART) so the Rhythm Game mode draws the
// rhythm studio preview's highway; at the play layout (k = 1) it draws exactly what timingtest.c drew.
#include "rhythm_highway.h"

#include "uishape.h"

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
// middle, the round side out). (2026-12-05, the player's: "maybe they're X Y L R silhouettes instead of boxes")
// Each face is ONE translucent shape (engine/render/uishape.h): watertight triangles that never overlap, its silhouette feathered, a rim a band
// touching the fill (its colour the rim's over the fill's, ui_over) rather than lines stacked on it. Until 2026-12-28 (RH-OPACITY) the faces
// were overlapping wedges drawn twice and rings of line segments: fine while opaque, but a fading note (a hit's flash, a miss) and the
// half-alpha rims and stick gates showed dots at every joint, spokes and seams where the pieces blended twice.
#define FACE_N 24   // a round face's points (each is two to six draw-list commands: UI_DL_MAX bounds a frame's)

// A round face: the fill out to the rim, the rim (rgba `rim`, drawn over the fill) a band of width lw inside the radius r, feathered outside.
static void face_disc(UiDrawList *dl, f32 cx, f32 cy, f32 r, u32 fill, u32 rim, f32 lw)
{
    f32 in[2 * FACE_N], out[2 * FACE_N];
    uis_circle(out, FACE_N, cx, cy, r, 0.0F);
    if (!rim || lw <= 0.0F) { uidl_fan(dl, cx, cy, out, FACE_N, fill, UIS_FEATHER); return; }
    uis_circle(in, FACE_N, cx, cy, r - lw, 0.0F);
    uidl_fan(dl, cx, cy, in, FACE_N, fill, 0.0F);
    uidl_band(dl, in, out, FACE_N, true, ui_over(rim, fill), 0.0F, UIS_FEATHER);
}

static void note_bean(UiDrawList *dl, f32 cx, f32 cy, f32 h, f32 dir, u32 fill, u32 edge, f32 lw)
{
    // an arc band about a centre rm behind the note (dir: the angle the band's middle faces), its ends capped by half circles: one strip from
    // one cap's tip round to the other's (the inner side's points facing the outer side's), the outer side's rim a band inside it
    const f32 ri = 0.75F * h, ro = 2.15F * h, rm = 0.5F * (ri + ro), cap = 0.5F * (ro - ri), span = 0.6F;
    const f32 ox = cx - cosf(dir) * rm, oy = cy - sinf(dir) * rm;
    enum { NA = 10, NC = 5, N = NA + 1 + 2 * NC };
    f32 in[2 * N], mid[2 * N], out[2 * N];
    s32 n = 0;
    for (s32 e = 0; e < 2; e++)
        for (s32 k = 0; k < (e ? NC : NC + NA + 1); k++) {
            f32 t, phi = 0.0F;
            if (!e && k < NC) t = dir - span, phi = 1.5707964F * (f32)(NC - k) / (f32)NC;   // (the first cap, from its tip)
            else if (!e) t = dir - span + 2.0F * span * (f32)(k - NC) / (f32)NA;         // (the arc)
            else t = dir + span, phi = 1.5707964F * (f32)(k + 1) / (f32)NC;              // (the second cap, to its tip)
            const f32 ux = cosf(t), uy = sinf(t), ex = ox + ux * rm, ey = oy + uy * rm;
            const f32 sg = (!e && k < NC) ? -1.0F : 1.0F, tx = -uy * sg, ty = ux * sg;   // (beyond the end: the tangent outward)
            const f32 c = cosf(phi), s = sinf(phi);
            in[2 * n] = ex + cap * (-c * ux + s * tx), in[2 * n + 1] = ey + cap * (-c * uy + s * ty);
            out[2 * n] = ex + cap * (c * ux + s * tx), out[2 * n + 1] = ey + cap * (c * uy + s * ty);
            const f32 dx = in[2 * n] - out[2 * n], dy = in[2 * n + 1] - out[2 * n + 1], d = sqrtf(dx * dx + dy * dy);
            const f32 w = d > 1e-6F ? fminf(0.5F, lw / d) : 0.0F;   // (the rim: lw in from the outer side, at most half the band, to nothing at the tips)
            mid[2 * n] = out[2 * n] + dx * w, mid[2 * n + 1] = out[2 * n + 1] + dy * w;
            n++;
        }
    uidl_band(dl, in, mid, n, false, fill, UIS_FEATHER, 0.0F);
    uidl_band(dl, mid, out, n, false, ui_over(edge, fill), 0.0F, UIS_FEATHER);
}

static void note_trigger(UiDrawList *dl, f32 cx, f32 cy, f32 h, f32 side, u32 fill, u32 edge, f32 lw)
{
    // side -1: L (round on the left), +1: R; a 2.6h x 1.8h tab, its inner side flat: one polygon (the flat side's corners, the half circle)
    const f32 hh = 0.9F * h, w = 1.3F * h, rc = hh;
    const f32 fx = cx - side * w, rx = cx + side * (w - rc);   // (the flat side's x, the round side's centre)
    enum { NR = 16 };
    f32 p[2 * (NR + 3)];
    s32 n = 0;
    p[2 * n] = fx, p[2 * n + 1] = cy + hh, n++;
    p[2 * n] = fx, p[2 * n + 1] = cy - hh, n++;
    for (s32 k = 0; k <= NR; k++) {   // (from the top round the outer side to the bottom)
        const f32 t = -1.5707964F + 3.1415927F * (f32)k / (f32)NR;
        p[2 * n] = rx + side * cosf(t) * rc, p[2 * n + 1] = cy + sinf(t) * rc, n++;
    }
    uidl_fan(dl, 0.5F * (fx + rx), cy, p, n, fill, UIS_FEATHER);
    uidl_line_w(dl, fminf(fx, rx), cy - hh, fmaxf(fx, rx), cy - hh, edge, lw);   // (the top edge, lit: one line)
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
    switch (nt->lane) {   // (the rims sit where the old line rings' outer halves ended: radius r + lw / 2)
    case TTL_A: face_disc(dl, cx, cy, 1.2F * h + 0.5F * lw, fill, edge, lw); ts = h * 1.35F; break;
    case TTL_B: face_disc(dl, cx, cy, 0.95F * h + 0.5F * lw, fill, edge, lw); ts = h * 1.1F; break;
    case TTL_X: note_bean(dl, cx, cy, h, 0.0F, fill, edge, lw); break;
    case TTL_Y: note_bean(dl, cx, cy, h, -1.5707964F, fill, edge, lw); break;
    case TTL_L: case TTL_R: note_trigger(dl, cx, cy, h, nt->lane == TTL_L ? -1.0F : 1.0F, fill, edge, lw); break;
    case TTL_DPAD: {   // (a plus: its arms 0.8h wide, 2.4h across, one polygon; the three top edges lit; no letter)
        const f32 aw = 0.4F * h, al = 1.2F * h;
        const f32 p[24] = { cx - aw, cy - al, cx + aw, cy - al, cx + aw, cy - aw, cx + al, cy - aw, cx + al, cy + aw, cx + aw, cy + aw,
                            cx + aw, cy + al, cx - aw, cy + al, cx - aw, cy + aw, cx - al, cy + aw, cx - al, cy - aw, cx - aw, cy - aw };
        uidl_fan(dl, cx, cy, p, 12, fill, UIS_FEATHER);
        uidl_line_w(dl, cx - aw, cy - al, cx + aw, cy - al, edge, lw);
        uidl_line_w(dl, cx - al, cy - aw, cx - aw, cy - aw, edge, lw);
        uidl_line_w(dl, cx + aw, cy - aw, cx + al, cy - aw, edge, lw);
        ts = 0.0F;
        break;
    }
    case TTL_STICK: case TTL_CSTICK: {   // (the gate: an octagon, flats facing the axes, a band round the cap; its outline a ring; the cap: a circle)
        const f32 gr = 1.25F * h, cr = 0.8F * h, ap = gr * 0.9238795F;   // (the octagon's circumradius, the cap's radius, the octagon's apothem)
        const f32 rt = cs ? 0.6F * k : lw;   // (the outline's width)
        const u32 gate = ui_rgba(r, g, b, cs ? (u8)(a / 4) : (u8)(a / 2)), line = cs ? fill : edge, capc = cs ? ui_rgba(r, g, b, (u8)(a * 3 / 5)) : fill;
        f32 cap[2 * FACE_N], g0[2 * FACE_N], g1[2 * FACE_N];
        f32 cap1[2 * FACE_N];   // (the cap's edge blends into the gate across the fringe: cap | fringe | gate)
        uis_circle(cap, FACE_N, cx, cy, cr - 0.5F * UIS_FEATHER, 0.0F);
        uis_circle(cap1, FACE_N, cx, cy, cr + 0.5F * UIS_FEATHER, 0.0F);
        for (s32 q = 0; q < FACE_N; q++) {   // (the octagon at the circle's angles, and outset by the outline's width: g0 | g1)
            const f32 t = 6.2831855F * (f32)q / (f32)FACE_N, rel = fmodf(t + 0.3926991F, 0.7853982F) - 0.3926991F;   // (its angle off the nearest flat's middle)
            const f32 c = cosf(t), sn = sinf(t), cr0 = cosf(rel);
            const f32 r0 = (ap - 0.5F * rt) / cr0, r1 = (ap + 0.5F * rt) / cr0;
            g0[2 * q] = cx + c * r0, g0[2 * q + 1] = cy + sn * r0;
            g1[2 * q] = cx + c * r1, g1[2 * q + 1] = cy + sn * r1;
        }
        uis_fringe2(dl, cap, cap1, FACE_N, true, capc, gate);
        uidl_fan(dl, cx, cy, cap, FACE_N, capc, 0.0F);
        uidl_band(dl, cap1, g0, FACE_N, true, gate, 0.0F, 0.0F);
        uidl_band(dl, g0, g1, FACE_N, true, line, 0.0F, UIS_FEATHER);   // (the outline: beside the gate, not over it)
        if (cs) ink = ui_rgba(255, 255, 255, a);
        break;
    }
    default:   // Z: a box (its border outside it, four rects that don't overlap)
        uidl_rect(dl, cx - h, cy - h, h * 2.0F, h * 2.0F, fill);
        uidl_border_w(dl, cx - h, cy - h, h * 2.0F, h * 2.0F, edge, 0.4F * k);
        break;
    }
    if (stick && nt->dirs) {   // four-way: an arrow along one axis (horizontal when the note has left or right); both ways on it: a double arrow
        const bool hz = (nt->dirs & (TT_DIR_L | TT_DIR_R)) != 0;
        const bool pos = hz ? (nt->dirs & TT_DIR_R) != 0 : (nt->dirs & TT_DIR_D) != 0, neg = hz ? (nt->dirs & TT_DIR_L) != 0 : (nt->dirs & TT_DIR_U) != 0;
        const f32 ax = hz ? 1.0F : 0.0F, ay = hz ? 0.0F : 1.0F, px = -ay, py = ax, L = h * 0.7F;   // (the head's tip L out; its half-width 0.72 L)
        const bool both = pos && neg;
        const f32 vx = pos ? ax : -ax, vy = pos ? ay : -ay, sw = h * 0.15F;
        // One polygon, so a faded arrow has no darker joint: a single arrow's stem runs back L from the head's base (0.1 L behind the
        // middle); a double arrow is two heads base to base on a short stem.
        const f32 hb = both ? 0.15F * L : -0.1F * L;   // (the head's base along the axis)
        f32 p[2 * 10];
        s32 n = 0;
#define PT(u, w) (p[2 * n] = cx + vx * (u) + px * (w), p[2 * n + 1] = cy + vy * (u) + py * (w), n++)
        if (both) {
            PT(L, 0.0F), PT(hb, 0.72F * L), PT(hb, sw), PT(-hb, sw), PT(-hb, 0.72F * L), PT(-L, 0.0F), PT(-hb, -0.72F * L), PT(-hb, -sw), PT(hb, -sw), PT(hb, -0.72F * L);
        } else {
            PT(L, 0.0F), PT(hb, 0.72F * L), PT(hb, sw), PT(-L, sw), PT(-L, -sw), PT(hb, -sw), PT(hb, -0.72F * L);
        }
#undef PT
        const f32 fc = both ? 0.0F : hb + 0.05F * L;   // (the fan's centre: every point of the outline in sight, none of its edges through it)
        uidl_fan(dl, cx + vx * fc, cy + vy * fc, p, n, ink, UIS_FEATHER);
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
        // (the tail, its glow and its end mark side by side, none over another: a translucent tail has no darker band where they met)
        const bool cap = x1 < X1 - 2.0F * k;
        const f32 xe = cap ? x1 - 0.5F * k : x1;
        const u32 tc = bad ? ui_rgba(140, 80, 85, a) : ui_rgba(r, g, b, a);
        if (xe > x0) {
            if (bad) uidl_rect(dl, x0, y - th * 0.5F, xe - x0, th, tc);
            else {
                const u32 lit = ui_rgba(held ? (u8)((r + 255) / 2) : r, held ? (u8)((g + 255) / 2) : g, held ? (u8)((b + 255) / 2) : b, a);
                if (held) {   // (lit: a glow round it, above and below the tail; the tail as it looks over the glow)
                    const u32 glow = ui_rgba(r, g, b, 60);
                    uidl_rect(dl, x0, y - th * 0.5F - 0.7F * k, xe - x0, 0.7F * k, glow);
                    uidl_rect(dl, x0, y + th * 0.5F, xe - x0, 0.7F * k, glow);
                    uidl_rect(dl, x0, y - th * 0.5F, xe - x0, th, ui_over(lit, glow));
                } else uidl_rect(dl, x0, y - th * 0.5F, xe - x0, th, lit);
            }
        }
        if (cap) uidl_rect(dl, x1 - 0.5F * k, y - HW_BOX * k * 0.8F, 1.0F * k, HW_BOX * k * 1.6F, tc);   // its end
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
            if (nview > 1 && views[v].ring) {   // (whose hit: a ring in the player's colour, wider for each port after the first)
                enum { NR = 20 };   // (a thin ring: fewer points than a face)
                f32 rp[2 * NR];
                uis_circle(rp, NR, HIT, y, HW_BOX * k * (1.45F + 0.3F * (f32)v) * grow, 0.0F);
                uidl_ring(dl, HIT, y, rp, NR, 0.5F * k, (views[v].ring & 0x00FFFFFFu) | ((u32)a << 24), UIS_FEATHER);
            }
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
