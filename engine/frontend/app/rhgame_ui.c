// rhgame_ui.c — the Rhythm Game's screens as draw lists (rhgame.h): the song select, the in-match overlay, the results. UI units (320 x 180),
// text in the app's faces (widths estimated as the stage select's are: no renderer is asked). Presentation only.
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "rhgame.h"
#include "rhythm_highway.h"

#define COL(r, g, b, a) ui_rgba((u8)(r), (u8)(g), (u8)(b), (u8)(a))

static f32 clampf(f32 v, f32 lo, f32 hi) { return v < lo ? lo : v > hi ? hi : v; }

static void put(UiDrawList *dl, u32 face, f32 x, f32 y, f32 h, u32 c, const char *s) { uidl_text_face(dl, face, x, y, h, c, s); }

// A face's width estimate, measured off a capture: about a capital's height for the body face, 1.4 of it for the title face (both wide, geometric faces).
// (by code point: a song's name may be Japanese, from the text layer's fallback font)
static f32 tw(u32 face, const char *s, f32 h) { return uidl_text_w_est(s, h) * (face == UI_FACE_TITLE ? 1.40F : 1.02F); }

// `s` fitted to `w`: the height shrinks (to 50 % of `*h` at most), then the text is clipped with ".." (whole code points).
static void fit(char *out, size_t n, u32 face, const char *s, f32 w, f32 *h)
{
    snprintf(out, n, "%s", s);
    const f32 want = tw(face, out, *h);
    if (want > w && want > 0.0F) *h = *h * (w / want > 0.5F ? w / want : 0.5F);
    size_t len = strlen(out);
    while (len > 2 && tw(face, out, *h) > w) {
        do len--;
        while (len > 0 && ((u8)out[len] & 0xC0) == 0x80);
        if (len < 2) break;
        if (len + 2 < n) out[len] = '.', out[len + 1] = '.', out[len + 2] = 0;
    }
}

static void centred(UiDrawList *dl, u32 face, f32 cx, f32 y, f32 h, u32 c, const char *s) { put(dl, face, cx - tw(face, s, h) * 0.5F, y, h, c, s); }

static u32 hash_str(const char *s)
{
    u32 h = 2166136261u;
    for (; *s; s++) h = (h ^ (u8)*s) * 16777619u;
    return h;
}

// A track's colour from its key: a hue round the wheel at a fixed lightness (so every cover is readable under white text).
static void track_rgb(const char *key, f32 shade, u8 out[3])
{
    const f32 hue = (f32)(hash_str(key) % 360u) / 60.0F;
    const f32 c = 0.78F * shade, x = c * (1.0F - fabsf(fmodf(hue, 2.0F) - 1.0F)), m = 0.20F * shade;
    f32 r = 0, g = 0, b = 0;
    const s32 k = (s32)hue;
    if (k == 0) r = c, g = x;
    else if (k == 1) r = x, g = c;
    else if (k == 2) g = c, b = x;
    else if (k == 3) g = x, b = c;
    else if (k == 4) r = x, b = c;
    else r = c, b = x;
    out[0] = (u8)((r + m) * 255.0F), out[1] = (u8)((g + m) * 255.0F), out[2] = (u8)((b + m) * 255.0F);
}

static void rot_point(f32 cx, f32 cy, f32 lx, f32 ly, f32 deg, f32 *x, f32 *y)
{
    const f32 a = deg * 0.0174533F, c = cosf(a), s = sinf(a);
    *x = cx + lx * c - ly * s;
    *y = cy + lx * s + ly * c;
}

static void diamond(UiDrawList *dl, f32 cx, f32 cy, f32 r, u32 col)
{
    uidl_quad(dl, cx, cy, r * 1.4F, r * 1.4F, 45.0F, col, col);
}

static void stars(UiDrawList *dl, f32 x, f32 y, s32 n, f32 r)
{
    for (s32 i = 0; i < 5; i++) diamond(dl, x + (f32)i * r * 2.6F, y, r, i < n ? COL(255, 214, 74, 255) : COL(255, 255, 255, 40));
}

static void ms_text(char *out, size_t n, s32 ms)
{
    const s32 s = ms / 1000;
    snprintf(out, n, "%d:%02d", s / 60, s % 60);
}

// --- the song select -------------------------------------------------------------------------------------------------

// A cover's placeholder letters: two Latin letters or digits of the title, or its first kana / kanji alone.
static void initials(const char *title, char ini[8])
{
    memset(ini, 0, 8);
    s32 k = 0, nb = 0;
    for (const char *p = title; *p && k < 2; p++) {
        const u8 ch = (u8)*p;
        if ((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9')) ini[nb++] = (char)(ch >= 'a' && ch <= 'z' ? ch - 32 : ch), k++;
        else if (ch >= 0xE3 && ch <= 0xEF && !k && (u8)p[1] >= 0x80 && (u8)p[2] >= 0x80) {   // U+3000..U+FFFF: one wide character
            memcpy(ini, p, 3);
            break;
        }
    }
}

static void card(UiDrawList *dl, const RhgTrack *t, s32 idx, f32 offset, s32 n, bool sel, u32 tick)
{
    const RhgCard c = rhgsel_card(offset, n);
    if (c.alpha <= 0.01F) return;
    const u32 grp = UI_GRP_RIGHT;
    u8 a_rgb[3], b_rgb[3];
    track_rgb(t->key, sel ? 1.0F : 0.62F, a_rgb);
    track_rgb(t->key, sel ? 0.45F : 0.30F, b_rgb);
    const u8 al = (u8)(c.alpha * (sel ? 245.0F : 215.0F));
    const s32 from = dl->count;
    uidl_quad_soft(dl, c.x + 1.5F, c.y + 2.5F, c.w, c.h, c.deg, 3.0F, COL(0, 0, 0, (u8)(c.alpha * 90.0F)));   // the shadow
    uidl_quad(dl, c.x, c.y, c.w, c.h, c.deg, COL(a_rgb[0], a_rgb[1], a_rgb[2], al), COL(b_rgb[0], b_rgb[1], b_rgb[2], al));
    f32 ax, ay;   // the accent bar on the card's left edge
    rot_point(c.x, c.y, -c.w * 0.5F + 1.2F, 0.0F, c.deg, &ax, &ay);
    uidl_quad(dl, ax, ay, 2.4F, c.h, c.deg, COL(255, 255, 255, (u8)(c.alpha * (sel ? 255.0F : 120.0F))), COL(255, 255, 255, (u8)(c.alpha * (sel ? 255.0F : 120.0F))));
    // the selected card's thumbnail (2026-12-26): the track's picture in a square at its left end, over a placeholder of its colour and
    // initials (the picture is an image command: upright, so only the selected card, which sits level, has one)
    const f32 ts = sel ? c.h - 6.0F : 0.0F, tl = sel ? ts + 4.0F : 0.0F;   // (its side, and how far the text moves right for it)
    f32 tx, ty;
    if (sel) {
        f32 qx, qy;
        rot_point(c.x, c.y, -c.w * 0.5F + 4.2F + ts * 0.5F, 0.0F, c.deg, &qx, &qy);
        uidl_quad(dl, qx, qy, ts, ts, c.deg, COL(b_rgb[0], b_rgb[1], b_rgb[2], al), COL(b_rgb[0] / 2, b_rgb[1] / 2, b_rgb[2] / 2, al));
        char ini[8];
        initials(t->title, ini);
        const f32 ih = ts * 0.34F, iw = tw(UI_FACE_TITLE, ini, ih);
        rot_point(c.x, c.y, -c.w * 0.5F + 4.2F + ts * 0.5F - iw * 0.5F, -ih * 0.5F, c.deg, &tx, &ty);
        uidl_text_face_rot(dl, UI_FACE_TITLE, tx, ty, ih, COL(255, 255, 255, (u8)(c.alpha * 200.0F)), ini, c.deg);
        if (t->art_path[0]) uidl_image(dl, qx - ts * 0.5F, qy - ts * 0.5F, ts, ts, UI_IMG_APP_PIC((u32)idx), COL(255, 255, 255, (u8)(c.alpha * 255.0F)), UI_IMGF_COVER);
        uidl_border_w(dl, qx - ts * 0.5F, qy - ts * 0.5F, ts, ts, COL(255, 255, 255, (u8)(c.alpha * 90.0F)), 0.4F);
    }
    f32 th = (sel ? 6.6F : 5.0F * c.scale / 0.885F), ah;
    char buf[64];
    fit(buf, sizeof buf, UI_FACE_BODY, t->title, c.w - 14.0F - tl, &th);
    ah = th * 0.62F;
    rot_point(c.x, c.y, -c.w * 0.5F + 6.0F + tl, sel ? -c.h * 0.40F : -th * 0.80F, c.deg, &tx, &ty);
    uidl_text_face_rot(dl, UI_FACE_BODY, tx, ty, th, COL(255, 255, 255, (u8)(c.alpha * 255.0F)), buf, c.deg);
    fit(buf, sizeof buf, UI_FACE_BODY, t->artist, c.w - 14.0F - tl, &ah);
    rot_point(c.x, c.y, -c.w * 0.5F + 6.0F + tl, sel ? c.h * 0.08F : th * 0.32F, c.deg, &tx, &ty);
    uidl_text_face_rot(dl, UI_FACE_BODY, tx, ty, ah, COL(255, 255, 255, (u8)(c.alpha * 180.0F)), buf, c.deg);
    if (sel) {   // the selected card carries its numbers and difficulty
        snprintf(buf, sizeof buf, "%d NOTES", (int)t->notes);
        rot_point(c.x, c.y, -c.w * 0.5F + 6.0F + tl, c.h * 0.30F, c.deg, &tx, &ty);
        uidl_text_face_rot(dl, UI_FACE_BODY, tx, ty, 3.6F, COL(255, 255, 255, 200), buf, c.deg);
        const f32 ph = 0.5F + 0.5F * sinf((f32)tick * 0.12F);   // a bar of light along its foot
        uidl_quad(dl, c.x, c.y + c.h * 0.5F - 0.5F, c.w * (0.3F + 0.6F * ph), 0.7F, c.deg, COL(255, 255, 255, 150), COL(255, 255, 255, 150));
    }
    for (s32 i = from; i < dl->count; i++) dl->cmd[i].grp = grp;
}

static void select_left(UiDrawList *dl, const RhgTrack *t, s32 idx, bool previewing, u32 tick)
{
    const s32 from = dl->count;
    const f32 X = 10.0F, Y = 24.0F, S = 70.0F;
    u8 a[3], b[3];
    track_rgb(t->key, 1.0F, a);
    track_rgb(t->key, 0.40F, b);
    uidl_quad_soft(dl, X + S * 0.5F + 1.5F, Y + S * 0.5F + 3.0F, S, S, 0.0F, 4.0F, COL(0, 0, 0, 130));
    uidl_quad(dl, X + S * 0.5F, Y + S * 0.5F, S, S, 0.0F, COL(a[0], a[1], a[2], 255), COL(b[0], b[1], b[2], 255));
    // the cover: the track's picture (rhg_track_art; 2026-12-26) over the placeholder, the initials and the beat's rings (a "disc"), which
    // is all there is until it decodes, or when the track has none
    char ini[8];
    initials(t->title, ini);
    for (s32 r = 0; r < 3; r++) {
        const f32 ph = fmodf((f32)tick * 0.012F + (f32)r * 0.33F, 1.0F);
        const f32 d = S * (0.30F + 0.62F * ph);
        uidl_border_w(dl, X + S * 0.5F - d * 0.5F, Y + S * 0.5F - d * 0.5F, d, d, COL(255, 255, 255, (u8)(110.0F * (1.0F - ph))), 0.6F);
    }
    centred(dl, UI_FACE_TITLE, X + S * 0.5F, Y + S * 0.5F - 6.0F, 12.0F, COL(255, 255, 255, 235), ini);
    if (t->art_path[0]) {
        uidl_image(dl, X, Y, S, S, UI_IMG_APP_PIC((u32)idx), COL(255, 255, 255, 255), UI_IMGF_COVER);
        uidl_border_w(dl, X, Y, S, S, COL(255, 255, 255, 70), 0.5F);
    }
    if (previewing && t->art_path[0]) {   // (a beat ring along the picture's edge while it plays: the disc's rings, kept outside it)
        const f32 ph = fmodf((f32)tick * 0.012F, 1.0F), g = 1.0F + 3.0F * ph;
        uidl_border_w(dl, X - g, Y - g, S + 2.0F * g, S + 2.0F * g, COL(255, 255, 255, (u8)(90.0F * (1.0F - ph))), 0.5F);
    }
    // the numbers beside the cover
    const f32 NX = X + S + 6.0F;
    char v[32], buf[96];
    struct { const char *k; char v[24]; } row[4];
    if (t->bpm > 0.0F) snprintf(row[0].v, sizeof row[0].v, "%.0f", (double)t->bpm);
    else snprintf(row[0].v, sizeof row[0].v, "--");
    ms_text(v, sizeof v, t->length_ms);
    snprintf(row[1].v, sizeof row[1].v, "%s", v);
    snprintf(row[2].v, sizeof row[2].v, "%d", (int)t->notes);
    snprintf(row[3].v, sizeof row[3].v, "%.1f/S", (double)t->density);
    row[0].k = "BPM", row[1].k = "LENGTH", row[2].k = "NOTES", row[3].k = "DENSITY";
    for (s32 i = 0; i < 4; i++) {
        const f32 y = Y - 1.0F + (f32)i * 17.6F;
        put(dl, UI_FACE_BODY, NX, y, 3.2F, COL(255, 255, 255, 120), row[i].k);
        put(dl, UI_FACE_TITLE, NX, y + 4.0F, 5.4F, COL(255, 255, 255, 245), row[i].v);
    }
    // the title, the artist
    f32 th = 8.0F, ah = 5.0F;
    fit(buf, sizeof buf, UI_FACE_BODY, t->title, 132.0F, &th);
    put(dl, UI_FACE_BODY, X, Y + S + 6.0F + (8.0F - th) * 0.5F, th, COL(255, 255, 255, 255), buf);
    fit(buf, sizeof buf, UI_FACE_BODY, t->artist, 132.0F, &ah);
    put(dl, UI_FACE_BODY, X, Y + S + 17.5F, ah, COL(255, 255, 255, 170), buf);
    put(dl, UI_FACE_BODY, X, Y + S + 27.0F, 3.2F, COL(255, 255, 255, 120), "DIFFICULTY");
    stars(dl, X + 2.0F, Y + S + 36.0F, t->stars, 1.9F);
    // the preview's meter
    const f32 MY = Y + S + 42.0F;
    put(dl, UI_FACE_BODY, X, MY, 3.2F, COL(255, 255, 255, 120), previewing ? "PREVIEW" : "PREVIEW...");
    for (s32 i = 0; i < 16; i++) {
        const f32 h = previewing ? 1.2F + 5.0F * fabsf(sinf((f32)tick * 0.19F + (f32)i * 1.7F) * cosf((f32)tick * 0.07F + (f32)i * 0.9F)) : 0.9F;
        uidl_rect(dl, X + 38.0F + (f32)i * 3.0F, MY + 4.0F - h, 2.0F, h, COL(255, 255, 255, previewing ? 200 : 60));
    }
    for (s32 i = from; i < dl->count; i++) dl->cmd[i].grp = UI_GRP_LEFT;
}

void rhg_draw_select(UiDrawList *dl, const RhgTrackList *tracks, const RhgSel *s, bool previewing, const char *folder)
{
    // the screen's own background first: the app moves everything before it out of the way, and fades this when the character select's grid is behind
    uidl_rect(dl, -40.0F, -10.0F, 400.0F, 200.0F, COL(8, 8, 22, 232));
    dl->cmd[dl->count - 1].grp = UI_GRP_BACKDROP;
    // slanted light bars drifting across (the wheel's own light)
    for (s32 i = 0; i < 7; i++) {
        const f32 ph = fmodf((f32)s->tick * 0.0035F + (f32)i * 0.143F, 1.0F);
        const f32 x = -30.0F + ph * 400.0F;
        uidl_quad(dl, x, 90.0F, 14.0F + 6.0F * (f32)(i % 3), 300.0F, 24.0F, COL(120, 150, 255, 10), COL(120, 150, 255, 10));
    }
    uidl_rect(dl, 0.0F, 0.0F, 320.0F, 16.0F, COL(0, 0, 0, 140));
    put(dl, UI_FACE_TITLE, 10.0F, 4.0F, 6.0F, COL(255, 255, 255, 255), "RHYTHM GAME");
    put(dl, UI_FACE_BODY, 10.0F + tw(UI_FACE_TITLE, "RHYTHM GAME", 6.0F) + 6.0F, 6.2F, 4.0F, COL(255, 255, 255, 140), "SELECT A TRACK");
    uidl_rect(dl, 0.0F, 164.0F, 320.0F, 16.0F, COL(0, 0, 0, 150));
    if (tracks->n <= 0) {
        centred(dl, UI_FACE_TITLE, 160.0F, 66.0F, 10.0F, COL(255, 255, 255, 240), "NO TRACKS YET");
        centred(dl, UI_FACE_BODY, 160.0F, 84.0F, 4.6F, COL(255, 255, 255, 190), "A track is a song with a chart that has notes.");
        centred(dl, UI_FACE_BODY, 160.0F, 92.0F, 4.6F, COL(255, 255, 255, 190), "Make one in the rhythm studio:");
        centred(dl, UI_FACE_BODY, 160.0F, 100.0F, 4.6F, COL(255, 255, 255, 230), "smashengine --rhythm-studio");
        centred(dl, UI_FACE_BODY, 160.0F, 108.0F, 4.6F, COL(255, 255, 255, 190), "record the notes of a song, then save it.");
        char b[200];
        centred(dl, UI_FACE_BODY, 160.0F, 122.0F, 3.8F, COL(255, 255, 255, 110), "Charts live in the content folder's rhythm/");
        if (tracks->skipped_empty || tracks->skipped_nosong) {
            snprintf(b, sizeof b, "%d charts without notes, %d without a song", (int)tracks->skipped_empty, (int)tracks->skipped_nosong);
            centred(dl, UI_FACE_BODY, 160.0F, 130.0F, 3.8F, COL(255, 255, 255, 110), b);
        }
        (void)folder;
        put(dl, UI_FACE_BODY, 12.0F, 169.5F, 4.4F, COL(255, 255, 255, 200), "B  BACK");
        return;
    }
    // the wheel: the cards farthest from the middle first, so the selected one is on top
    const f32 base = (f32)lroundf(s->pos);
    const s32 reach = tracks->n >= 8 ? 4 : tracks->n / 2;
    for (s32 d = reach; d >= 0; d--)
        for (s32 sgn = 1; sgn >= -1; sgn -= 2) {
            if (d == 0 && sgn < 0) continue;
            const s32 k = d * sgn;
            if (tracks->n % 2 == 0 && d * 2 == tracks->n && sgn < 0) continue;   // (the ring's far side, once)
            const f32 off = base + (f32)k - s->pos;
            const s32 idx = ((s32)base + k) % tracks->n;
            const s32 ti = idx < 0 ? idx + tracks->n : idx;
            card(dl, &tracks->t[ti], ti, off, tracks->n, d == 0, s->tick);
        }
    select_left(dl, &tracks->t[s->sel], s->sel, previewing, s->tick);
    char b[40];
    snprintf(b, sizeof b, "%d / %d", (int)s->sel + 1, (int)tracks->n);
    put(dl, UI_FACE_BODY, 308.0F - tw(UI_FACE_BODY, b, 4.4F), 169.5F, 4.4F, COL(255, 255, 255, 200), b);
    put(dl, UI_FACE_BODY, 10.0F, 169.5F, 4.0F, COL(255, 255, 255, 200), "SPIN: WHEEL  DRAG  STICK  KEYS");
    put(dl, UI_FACE_BODY, 134.0F, 169.5F, 4.0F, COL(255, 255, 255, 230), "A  PLAY");
    put(dl, UI_FACE_BODY, 176.0F, 169.5F, 4.0F, COL(255, 255, 255, 230), "B  BACK");
}

// --- the match -------------------------------------------------------------------------------------------------------

static const u8 kPlayerRgb[RHG_PLAYERS][3] = { { 255, 90, 90 }, { 90, 150, 255 }, { 255, 214, 74 }, { 96, 232, 130 } };

// The screen's bands (UI units): the song's name and progress on top, a line for the mode's messages (the countdown, the contest's time, its
// banner, CRITICAL BLOW) under them, then the highway down to the players' strips over the HUD panels.
#define TOP_MSG_Y 12.2F      // the message line's top
#define HW_Y0 19.0F          // the highway's top
#define HW_ROW 10.0F         // a lane's height (ten: down to y 119)
#define STRIP_Y 121.0F       // the players' strips

// The highway: the rhythm studio preview's (rhythm_highway.h; the lanes as the GameCube's button shapes, the beat map's lines, hold tails,
// a hit's flash on the line, a miss carried on past it) over the whole screen, the match under it (2026-12-23, RH-UI, the player's "enlarge
// the track to cover the screen with the match underneath it": a see-through backing, RhwLayout.overlay), across the visible width
// [ux0, ux1]. One view a player on the chart (every player plays all of it): a note stays whole until every player has judged it, each
// player's hit flashes on the line (ringed in the player's colour when there are several), the scores and judgments stay by the HUD panels
// (rhg_draw_match).
static RhwLayout highway_layout(f32 ux0, f32 ux1)
{
    if (!(ux1 - ux0 > 100.0F)) ux0 = 0.0F, ux1 = 320.0F;
    const f32 k = HW_ROW / 7.0F, x0 = ux0 + 3.0F;
    const RhwLayout L = { x0, ux1 - 3.0F, HW_Y0, HW_ROW, 18.0F * k, x0 + 18.0F * k + 22.0F * k, 126.0F, false, true };
    return L;
}

static void highway(UiDrawList *dl, const RhgMatch *m, f32 ux0, f32 ux1)
{
    const RhwLayout L = highway_layout(ux0, ux1);
    RhwView v[RHG_PLAYERS];
    s32 nv = 0;
    for (s32 i = 0; i < RHG_PLAYERS; i++) {
        const RhgPlayer *p = &m->pl[i];
        if (!p->on || !p->play) continue;
        v[nv].j = &p->play->judge, v[nv].holds = p->play->hold, v[nv].last_rel = p->play->last_rel;
        v[nv++].ring = COL(kPlayerRgb[i][0], kPlayerRgb[i][1], kPlayerRgb[i][2], 255);
    }
    f64 gt[160], ahead;
    u8 gb[160];
    const f64 behind = rhw_span(&L, &ahead);
    const s32 ng = rh_beat_lines(m->chart, m->song_f - behind, m->song_f + ahead, gt, gb, 160);
    rhw_draw(dl, &L, v, nv, m->song_f, m->now, gt, gb, ng);
}

// A player's judgment popups (2026-12-23, RH-UI: about half their old size, 5.6 -> 3.0; kept right of the hit line's band, `min_x`).
static void popups(UiDrawList *dl, const RhgMatch *m, const RhgPlayer *p, f32 cx, f32 base_y, f32 min_x)
{
    const RhgPopup *q[6];
    const s32 n = rhg_player_popups(p, m->frame, q, 6);
    for (s32 k = n - 1; k >= 0; k--) {   // (oldest first: the newest is on top)
        const f32 age = (f32)(m->frame - q[k]->born);
        // The newest sits at the base; each older one is pushed up a row and, alternately, off to a side as it fades: they never share a row.
        const f32 life = age / (f32)RHG_POPUP_LIFE;
        const f32 push = (f32)k * 4.0F;
        const f32 side = ((q[k]->id & 1u) ? 1.0F : -1.0F) * (age * 0.12F + (f32)k * 1.2F);
        const f32 rise = age < 6.0F ? (6.0F - age) * 0.4F : 0.0F;   // (pops up into place)
        const f32 y = base_y - push + rise - life * 1.6F;
        const f32 grow = age < 5.0F ? 1.0F + (5.0F - age) * 0.06F : 1.0F;
        f32 al = age < 3.0F ? age / 3.0F : life > 0.62F ? clampf((1.0F - life) / 0.38F, 0.0F, 1.0F) : 1.0F;
        al *= 1.0F - 0.10F * (f32)k;
        u8 rgb[3];
        rhg_judgment_color(q[k]->judgment, rgb);
        const char *nm = rhg_judgment_name(q[k]->judgment);
        const f32 h = 3.0F * grow;
        const f32 shake = q[k]->judgment == TTJ_MISS && age < 8.0F ? sinf(age * 2.4F) * 0.7F : 0.0F;
        const f32 w = tw(UI_FACE_TITLE, nm, h);
        f32 x = cx + side + shake;
        if (x - w * 0.5F < min_x) x = min_x + w * 0.5F;
        put(dl, UI_FACE_TITLE, x - w * 0.5F + 0.35F, y + 0.35F, h, COL(0, 0, 0, (u8)(160.0F * al)), nm);
        put(dl, UI_FACE_TITLE, x - w * 0.5F, y, h, COL(rgb[0], rgb[1], rgb[2], (u8)(255.0F * al)), nm);
        if (q[k]->judgment != TTJ_EXCELLENT && fabsf(q[k]->off) > 0.01F && q[k]->judgment != TTJ_NONE) {   // early or late, small, beside it
            const char *el = q[k]->off < 0.0F ? "EARLY" : "LATE";
            put(dl, UI_FACE_BODY, x + w * 0.5F + 1.0F, y + 0.6F, 1.8F, COL(255, 255, 255, (u8)(170.0F * al)), el);
        }
    }
}

// Contest areas (research/ui/rhythm_fight.md §15): while one is under way, its name and the time to its finalize point; at that point a
// banner with the winner (or the draw, or the par cleared or missed) for RHG_BANNER_FRAMES; at the blow, CRITICAL BLOW.
// All of them on the message line between the progress bar and the highway (2026-12-23, RH-UI: about half their old size and off the middle
// of the screen, where the fighters are; `cx` the visible width's middle).
static void contest_banner(UiDrawList *dl, const RhgMatch *m, s32 humans, s32 area, f32 cx)
{
    char b[96];
    if (area >= 0) {
        const RhContest *a = &m->chart->contest[area];
        snprintf(b, sizeof b, "CONTEST %d   %.1f s", (int)area + 1, (double)((f64)a->finalize - m->song_f) / 60.0);
        centred(dl, UI_FACE_TITLE, cx, TOP_MSG_Y + 1.2F, 3.2F, COL(255, 150, 255, 235), b);
    }
    for (s32 k = 0; k < m->chart->ncontest; k++) {
        if (!m->area_done[k]) continue;
        const RhContest *a = &m->chart->contest[k];
        const s32 age = m->frame - m->area_frame[k];
        if (age >= 0 && age < RHG_BANNER_FRAMES && (m->area_winner[k] == RHG_TIE || m->song_f < (f64)a->blow)) {   // (until the blow, which has its own words)
            const s32 w = m->area_winner[k];
            const f32 al = age < 8 ? (f32)age / 8.0F : age > RHG_BANNER_FRAMES - 15 ? (f32)(RHG_BANNER_FRAMES - age) / 15.0F : 1.0F;
            if (w >= 0 && w < RHG_PLAYERS && humans == 1) snprintf(b, sizeof b, "PAR CLEARED  %.0f%%   P%d'S BLOW", (double)m->area_acc[k], (int)w + 1);
            else if (w >= 0 && w < RHG_PLAYERS) snprintf(b, sizeof b, "P%d WINS THE CONTEST%s", (int)w + 1, m->area_rule[k] == RHG_WIN_TIMING ? "  (TIMING)" : "");
            else if (w == RHG_HOUSE) snprintf(b, sizeof b, "UNDER PAR  %.0f%%   THE RIVAL'S BLOW", (double)m->area_acc[k]);
            else snprintf(b, sizeof b, "%s", m->area_rule[k] == RHG_WIN_EMPTY ? "NO NOTES PLAYED: NO BLOW" : "DRAW: NO CRITICAL BLOW");
            const u8 *pc = w >= 0 && w < RHG_PLAYERS ? kPlayerRgb[w] : (const u8 *)"\xff\xff\xff";
            const f32 bh = 3.4F, bw = tw(UI_FACE_TITLE, b, bh) + 12.0F;
            uidl_rect(dl, cx - bw * 0.5F, TOP_MSG_Y, bw, 6.0F, COL(20, 6, 30, (u8)(200.0F * al)));
            uidl_rect(dl, cx - bw * 0.5F, TOP_MSG_Y + 5.6F, bw, 0.4F, COL(pc[0], pc[1], pc[2], (u8)(255.0F * al)));
            centred(dl, UI_FACE_TITLE, cx, TOP_MSG_Y + 1.3F, bh, COL(255, 255, 255, (u8)(255.0F * al)), b);
        }
        const f64 since = m->song_f - (f64)a->blow;   // (the blow: a flash of the words on its tick)
        if (m->area_winner[k] != RHG_TIE && since >= 0.0 && since < 45.0) {
            const f32 al = since < 30.0 ? 1.0F : (f32)(45.0 - since) / 15.0F, sc = 1.0F + 0.25F * (f32)fmax(0.0, 1.0 - since / 6.0);
            const f32 bh = 4.4F * sc;
            centred(dl, UI_FACE_TITLE, cx + 0.35F, TOP_MSG_Y + 3.0F - bh * 0.5F + 0.35F, bh, COL(0, 0, 0, (u8)(150.0F * al)), a->ko ? "CRITICAL BLOW  K.O.!" : "CRITICAL BLOW!");
            centred(dl, UI_FACE_TITLE, cx, TOP_MSG_Y + 3.0F - bh * 0.5F, bh, COL(255, 236, 120, (u8)(255.0F * al)), a->ko ? "CRITICAL BLOW  K.O.!" : "CRITICAL BLOW!");
        }
    }
}

void rhg_draw_match(UiDrawList *dl, const RhgMatch *m, const f32 slot_x[RHG_PLAYERS], const char *const name[RHG_PLAYERS], f32 ui_x0, f32 ui_x1)
{
    if (!m) return;
    if (!(ui_x1 - ui_x0 > 100.0F)) ui_x0 = 0.0F, ui_x1 = 320.0F;
    const f32 mid = 0.5F * (ui_x0 + ui_x1);
    const RhwLayout L = highway_layout(ui_x0, ui_x1);
    s32 humans = 0, area = -1;
    for (s32 i = 0; i < RHG_PLAYERS; i++) humans += m->pl[i].on;
    for (s32 k = 0; k < m->chart->ncontest; k++)
        if (m->song_f >= (f64)m->chart->contest[k].start && m->song_f < (f64)m->chart->contest[k].finalize) area = k;
    // the song's name and its progress
    char b[160];
    snprintf(b, sizeof b, "%s", m->track.title);
    const f32 tx = L.x0 + L.label_w, pw = L.x1 - tx;   // (over the lanes, right of their names)
    put(dl, UI_FACE_BODY, tx, 3.0F, 4.2F, COL(255, 255, 255, 235), b);
    put(dl, UI_FACE_BODY, tx + 4.0F + tw(UI_FACE_BODY, b, 4.2F), 4.0F, 3.0F, COL(255, 255, 255, 140), m->track.artist);
    const f32 prog = clampf((f32)(m->song_f / (f64)m->end_tick), 0.0F, 1.0F);
    uidl_rect(dl, tx, 9.6F, pw, 1.0F, COL(255, 255, 255, 40));
    uidl_rect(dl, tx, 9.6F, pw * prog, 1.0F, COL(255, 214, 74, 230));
    highway(dl, m, ui_x0, ui_x1);
    if (m->song_f < 0.0) {   // the lead-in: the notes scroll in under a countdown (on the message line)
        // (before the song's clock starts song_f holds its "no clock yet" mark, -1e9 (rhgmode.c): no count then, not 16666667)
        if (m->song_f > -1e8) snprintf(b, sizeof b, "GET READY   %d", (int)ceil(-m->song_f / 60.0));
        else snprintf(b, sizeof b, "GET READY");
        centred(dl, UI_FACE_TITLE, mid, TOP_MSG_Y + 0.8F, 4.2F, COL(255, 224, 90, 255), b);
    }
    for (s32 i = 0; i < RHG_PLAYERS; i++) {
        const RhgPlayer *p = &m->pl[i];
        if (!p->on || slot_x[i] < 0.0F) continue;
        const f32 cx = slot_x[i];
        RhgReport r;
        rhg_player_report(p, &r);
        const u8 *pc = kPlayerRgb[i];
        // the strip above the HUD panel: the player's tag, score, combo and accuracy
        const f32 sy = STRIP_Y, sw = 58.0F;
        uidl_rect(dl, cx - sw * 0.5F, sy, sw, 12.5F, COL(6, 8, 20, 170));
        uidl_rect(dl, cx - sw * 0.5F, sy, 1.4F, 12.5F, COL(pc[0], pc[1], pc[2], 255));
        put(dl, UI_FACE_BODY, cx - sw * 0.5F + 3.0F, sy + 1.0F, 3.2F, COL(pc[0], pc[1], pc[2], 255), name && name[i] ? name[i] : "P");
        snprintf(b, sizeof b, "%.0f", r.score);
        put(dl, UI_FACE_TITLE, cx - sw * 0.5F + 3.0F, sy + 5.0F, 5.0F, COL(255, 255, 255, 255), b);
        if (r.combo >= 2) {
            snprintf(b, sizeof b, "x%d", (int)r.combo);
            const f32 hot = r.combo >= 10 ? 1.0F : 0.7F;
            put(dl, UI_FACE_TITLE, cx + sw * 0.5F - 2.0F - tw(UI_FACE_TITLE, b, 4.4F), sy + 1.0F, 4.4F, COL(255, (u8)(224.0F * hot + 30.0F), (u8)(90.0F * hot), 255), b);
        }
        if (r.judged > 0) {
            snprintf(b, sizeof b, "%.1f%%", r.accuracy);
            put(dl, UI_FACE_BODY, cx + sw * 0.5F - 2.0F - tw(UI_FACE_BODY, b, 3.2F), sy + 7.8F, 3.2F, COL(255, 255, 255, 170), b);
        }
        popups(dl, m, p, cx, sy - 4.4F, L.hit + 3.3F * L.row / 7.0F * 1.9F);
        if (area >= 0) {   // (a contest area under way: this player's points in it so far; one human: its accuracy against the par)
            RhgAreaScore as;
            rhg_area_score(p->play, m->chart, &m->chart->contest[area], (s32)floor(m->song_f), &as);
            if (humans == 1) snprintf(b, sizeof b, "AREA %.0f%%  PAR %.0f%%", rhg_area_accuracy(&as), (double)m->par);
            else snprintf(b, sizeof b, "AREA %.0f", as.points);
            uidl_rect(dl, cx - sw * 0.5F, sy + 13.0F, sw, 5.4F, COL(60, 20, 70, 190));
            put(dl, UI_FACE_BODY, cx - sw * 0.5F + 3.0F, sy + 13.6F, 3.4F, COL(255, 196, 255, 255), b);
        }
    }
    contest_banner(dl, m, humans, area, mid);
}

// --- the results -----------------------------------------------------------------------------------------------------

void rhg_draw_results(UiDrawList *dl, const RhgMatch *m, f32 t)
{
    if (!m) return;
    s32 order[RHG_PLAYERS];
    const s32 n = rhg_match_ranking(m, order);
    if (n <= 0) return;
    const f32 a = clampf(t, 0.0F, 1.0F);
    const f32 PW = n >= 4 ? 70.0F : n == 3 ? 82.0F : 96.0F, GAP = 6.0F, total = (f32)n * PW + (f32)(n - 1) * GAP;
    const f32 X0 = 160.0F - total * 0.5F, Y0 = 70.0F;
    uidl_rect(dl, 0.0F, Y0 - 14.0F, 320.0F, 110.0F, COL(4, 6, 16, (u8)(165.0F * a)));
    char b[96];
    snprintf(b, sizeof b, "%s", m->track.title);
    centred(dl, UI_FACE_TITLE, 160.0F, Y0 - 11.0F, 6.0F, COL(255, 255, 255, (u8)(255.0F * a)), b);
    snprintf(b, sizeof b, "%s   %d NOTES", m->track.artist, (int)m->track.notes);
    centred(dl, UI_FACE_BODY, 160.0F, Y0 - 3.8F, 3.4F, COL(255, 255, 255, (u8)(150.0F * a)), b);
    for (s32 k = 0; k < n; k++) {
        const RhgPlayer *p = &m->pl[order[k]];
        RhgReport r;
        rhg_player_report(p, &r);
        const f32 x = X0 + (f32)k * (PW + GAP), y = Y0 + 4.0F + (k == 0 ? 0.0F : 3.0F);
        const u8 *pc = kPlayerRgb[order[k]];
        uidl_rect(dl, x, y, PW, 84.0F, COL(10, 12, 30, (u8)(215.0F * a)));
        uidl_rect(dl, x, y, PW, 1.6F, COL(pc[0], pc[1], pc[2], (u8)(255.0F * a)));
        snprintf(b, sizeof b, "%s  P%d", k == 0 ? "1ST" : k == 1 ? "2ND" : k == 2 ? "3RD" : "4TH", (int)order[k] + 1);
        put(dl, UI_FACE_BODY, x + 4.0F, y + 3.6F, 3.8F, COL(pc[0], pc[1], pc[2], (u8)(255.0F * a)), b);
        snprintf(b, sizeof b, "%c", r.grade ? r.grade : 'D');
        const u32 gc = r.grade == 'S' ? COL(255, 214, 74, 255) : r.grade == 'A' ? COL(96, 232, 130, 255) : r.grade == 'B' ? COL(96, 176, 255, 255) : COL(220, 220, 230, 255);
        put(dl, UI_FACE_TITLE, x + PW - 4.0F - tw(UI_FACE_TITLE, b, 15.0F), y + 3.0F, 15.0F, (gc & 0x00FFFFFFu) | ((u32)(255.0F * a) << 24), b);
        snprintf(b, sizeof b, "%.0f", r.score);
        put(dl, UI_FACE_TITLE, x + 4.0F, y + 12.0F, 6.4F, COL(255, 255, 255, (u8)(255.0F * a)), b);
        put(dl, UI_FACE_BODY, x + 4.0F, y + 20.0F, 3.0F, COL(255, 255, 255, (u8)(120.0F * a)), "SCORE");
        snprintf(b, sizeof b, "%.1f%%  ACC", r.accuracy);
        put(dl, UI_FACE_BODY, x + 4.0F, y + 28.0F, 3.8F, COL(255, 255, 255, (u8)(220.0F * a)), b);
        snprintf(b, sizeof b, "%d  MAX COMBO", (int)r.max_combo);
        put(dl, UI_FACE_BODY, x + 4.0F, y + 34.0F, 3.8F, COL(255, 255, 255, (u8)(220.0F * a)), b);
        for (s32 j = TTJ_EXCELLENT; j <= TTJ_MISS; j++) {
            u8 rgb[3];
            rhg_judgment_color(j, rgb);
            const f32 ry = y + 44.0F + (f32)(j - 1) * 8.4F;
            put(dl, UI_FACE_BODY, x + 4.0F, ry, 3.6F, COL(rgb[0], rgb[1], rgb[2], (u8)(235.0F * a)), rhg_judgment_name(j));
            snprintf(b, sizeof b, "%d", (int)r.counts[j]);
            put(dl, UI_FACE_BODY, x + PW - 4.0F - tw(UI_FACE_BODY, b, 3.8F), ry, 3.8F, COL(255, 255, 255, (u8)(235.0F * a)), b);
        }
        if (r.extras > 0) {
            snprintf(b, sizeof b, "%d EXTRA PRESSES", (int)r.extras);
            put(dl, UI_FACE_BODY, x + 4.0F, y + 78.0F, 2.8F, COL(255, 255, 255, (u8)(110.0F * a)), b);
        }
    }
}
