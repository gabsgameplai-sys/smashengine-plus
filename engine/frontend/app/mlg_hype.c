// mlg_hype.c — see mlg_hype.h.
#include "mlg_hype.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "backdrop_pics.h"
#include "camera.h"
#include "credits.h"
#include "css/css_int.h"
#include "gfx.h"
#include "mesh.h"
#include "rmodel.h"
#include "tri2d.h"
#include "ui/mlgcine.h"
#include "ui_render.h"

// ---- the look (the tunables) ----
#define PIC_SLOTS 7            // pictures on screen at once
#define PIC_BEATS 2.0F         // a slot shows one picture this many beats
#define MARK_RATE 24.0F        // hit markers a second (MARK_RATE_HOT after the hit lands)
#define MARK_RATE_HOT 34.0F
#define MARK_BURST 18          // markers at the hit
#define MARK_H 0.12F           // a marker's height, of the screen's
#define WORD_LIFE 1.7F         // beats a word stays
#define PI_F 3.14159265F

static const char *const kWords[] = {
    "OOOOHHHHHH", "GET REKT", "REKT", "OH BABY A TRIPLE", "WOMBO COMBO", "360 NO SCOPE", "SHREKT", "GIT GUD", "OH MY GOD", "WOW",
    "420 BLAZE IT", "MOM GET THE CAMERA", "QUICKSCOPED", "SO PRO", "ILLUMINATI CONFIRMED", "SKILLZ", "OHHHHHH", "DESTROYED", "MLG PRO",
    "SMOKE WEED EVERYDAY", "HEADSHOT", "NOSCOPED",
};
#define NWORDS ((s32)(sizeof kWords / sizeof kWords[0]))

static struct {
    BdPics pics;
    bool loaded;
    MeshImage *mark, *white;
    bool white_tried;
    u32 mark_serial;
    f32 mark_aspect;
    bool credited;
    Tri2dVert v[6 * 256];
} H;

static u32 hash32(u32 x)
{
    x ^= x >> 16, x *= 0x7feb352dU, x ^= x >> 15, x *= 0x846ca68bU, x ^= x >> 16;
    return x;
}
static f32 rnd(u32 seed, u32 a, u32 b) { return (f32)(hash32(seed ^ hash32(a * 0x9E3779B1U ^ hash32(b + 0x7F4A7C15U))) >> 8) / (f32)(1u << 24); }
static f32 clamp01(f32 x) { return x < 0.0F ? 0.0F : x > 1.0F ? 1.0F : x; }

static void hue_rgb(f32 h, f32 *r, f32 *g, f32 *b)
{
    h -= floorf(h);
    *r = clamp01(fabsf(h * 6.0F - 3.0F) - 1.0F), *g = clamp01(2.0F - fabsf(h * 6.0F - 2.0F)), *b = clamp01(2.0F - fabsf(h * 6.0F - 4.0F));
}

static void credit_anton(void)
{
    if (H.credited) return;
    H.credited = true;
    CreditCard c;
    memset(&c, 0, sizeof c);
    snprintf(c.title, sizeof c.title, "Anton (typeface)");
    snprintf(c.author, sizeof c.author, "Vernon Adams, The Anton Project Authors");
    snprintf(c.url[c.nurl++], CREDIT_URL, "https://github.com/googlefonts/AntonFont");
    snprintf(c.licence, sizeof c.licence, "SIL Open Font License 1.1");
    snprintf(c.notes, sizeof c.notes, "The MLG final blow's words, on a machine without Impact.");
    credit_push("font", "anton", &c);
}

// ---- the pictures ----
static void pictures(const MlgHype *h, f32 A, f32 bt)
{
    if (!H.loaded) H.loaded = true, bdp_load(&H.pics, "mlg", "mlg hype", true);
    const s32 n = H.pics.n;
    if (!n) return;
    const u32 tick = (u32)(h->t * 60.0F), sd = h->seed;
    const f32 ph = bt - floorf(bt), pulse = expf(-ph * 8.0F);
    for (s32 k = 0; k < PIC_SLOTS; k++) {
        const f32 eb = bt / PIC_BEATS + (f32)k * 0.37F;
        if (eb < 0.0F) continue;
        const u32 e = (u32)eb;
        const f32 age = (eb - (f32)e) * PIC_BEATS * MLG_BEAT_PERIOD;   // seconds since this picture came in
        const BdPic *pc = &H.pics.pic[hash32(sd ^ (u32)k * 977u ^ e * 7919u) % (u32)n];
        if (!pc->img) continue;
        const f32 bx = (-0.88F + 1.76F * rnd(sd, 10u + (u32)k, e)) * A, by = -0.78F + 1.56F * rnd(sd, 30u + (u32)k, e);
        const f32 hh0 = 0.09F + 0.12F * rnd(sd, 50u + (u32)k, e), ang0 = (rnd(sd, 70u + (u32)k, e) - 0.5F) * 0.8F;
        const f32 jx = (rnd(tick, 90u + (u32)k, e) - 0.5F) * 0.06F, jy = (rnd(tick, 110u + (u32)k, e) - 0.5F) * 0.06F, ja = (rnd(tick, 130u + (u32)k, e) - 0.5F) * 0.22F;
        const f32 pop = age < 0.07F ? age / 0.07F * 1.3F : 1.0F + 0.3F * expf(-(age - 0.07F) * 20.0F);
        const f32 hh = hh0 * pop * (1.0F + 0.22F * pulse) * h->scale, hw = hh * pc->aspect;
        const f32 flip = rnd(tick / 3u, 150u + (u32)k, e) < 0.12F ? -1.0F : 1.0F;   // (now and then mirrored for a few ticks)
        f32 uv[4];
        bdp_frame_uv(pc, (f64)h->t, rnd(sd, 170u + (u32)k, 0), uv);
        const f32 mul[4] = { 1.0F, 1.0F, 1.0F, 0.95F * clamp01(h->k * 1.5F) };
        bdp_quad(H.v, bx + jx, by + jy, hw, hh, ang0 + ja, flip, A, uv, mul);
        tri2d_draw(pc->img, H.v, 6, TRI2D_ALPHA);
    }
}

// ---- the hit markers ----
static u32 marker_at(const MlgHype *h, f32 A, f32 fx, f32 fy, bool fok, u32 i, f32 born, bool burst, u32 nv)
{
    f32 sc, al;
    packplay_marker_look((h->t - born) * 60.0F, &sc, &al);
    if (sc <= 0.0F || al <= 0.0F || nv + 6 > sizeof H.v / sizeof H.v[0]) return nv;
    const u32 sd = h->seed ^ (burst ? 0xB0B0u : 0u);
    f32 x, y;
    if (fok && (burst || rnd(sd, 200, i) < 0.6F)) {
        const f32 r = (burst ? 0.45F : 0.38F) * sqrtf(rnd(sd, 201, i)), a = rnd(sd, 202, i) * 2.0F * PI_F;
        x = fx + cosf(a) * r, y = fy + sinf(a) * r * 0.8F;
    } else {
        x = (-0.92F + 1.84F * rnd(sd, 203, i)) * A, y = -0.88F + 1.76F * rnd(sd, 204, i);
    }
    const f32 hh = 0.5F * MARK_H * (0.7F + 0.9F * rnd(sd, 205, i)) * (burst ? 1.4F : 1.0F) * sc * 2.0F * h->scale, hw = hh * H.mark_aspect;
    const f32 uv[4] = { 0, 0, 1, 1 }, mul[4] = { 1, 1, 1, al * clamp01(h->k * 1.5F) };
    bdp_quad(&H.v[nv], x, y, hw, hh, (rnd(sd, 206, i) - 0.5F) * 0.5F, 1.0F, A, uv, mul);
    return nv + 6;
}

static void markers(const MlgHype *h, PackPlayer *pp, f32 A, f32 fx, f32 fy, bool fok)
{
    const u8 *px;
    u32 w, ht, serial;
    if (!packplay_marker_image(pp, &px, &w, &ht, &serial) || !w || !ht) return;
    if (!H.mark || H.mark_serial != serial) H.mark = mesh_image_update(H.mark, px, w, ht), H.mark_serial = serial, H.mark_aspect = (f32)w / (f32)ht;
    if (!H.mark) return;
    u32 nv = 0;
    const f32 life = 14.0F / 60.0F;
    // the stream: one marker a 1/rate, each at its own place a little after its slot's start (a hotter rate once the hit has landed)
    for (s32 hot = 0; hot < 2; hot++) {
        const f32 rate = hot ? MARK_RATE_HOT : MARK_RATE, from = hot ? h->hit_t : 0.0F, to = hot ? 1e9F : h->hit_t;
        const f32 t0 = fmaxf(from, h->t - life), t1 = fminf(to, h->t);
        if (t1 < t0) continue;
        for (s32 i = (s32)floorf(t0 * rate) - 1; i <= (s32)floorf(t1 * rate); i++) {
            if (i < 0) continue;
            const f32 born = ((f32)i + rnd(h->seed, 210u + (u32)hot, (u32)i)) / rate;
            if (born < from || born >= to || born > h->t) continue;
            nv = marker_at(h, A, fx, fy, fok, (u32)i * 2u + (u32)hot, born, false, nv);
        }
    }
    // the burst as the hit lands
    if (h->t >= h->hit_t && h->t < h->hit_t + 0.4F)
        for (s32 j = 0; j < (h->scope ? MARK_BURST * 3 / 2 : MARK_BURST); j++) nv = marker_at(h, A, fx, fy, fok, (u32)j, h->hit_t + 0.012F * (f32)j, true, nv);
    if (nv) tri2d_draw(H.mark, H.v, nv, TRI2D_ALPHA);
}

// ---- the quickscope's reticle (the best of the moments) ----
static bool white_up(void)
{
    if (H.white) return true;
    if (H.white_tried) return false;
    H.white_tried = true;
    u8 px[4] = { 255, 255, 255, 255 };
    RmImage im = { 1, 1, px };
    H.white = mesh_image_upload(&im, false, false);
    return H.white != NULL;
}

// A line from (ax, ay) to (bx, by), width wd (my units: screen heights, y up).
static u32 seg(u32 nv, f32 A, f32 ax, f32 ay, f32 bx, f32 by, f32 wd, const f32 mul[4])
{
    if (nv + 6 > sizeof H.v / sizeof H.v[0]) return nv;
    const f32 dx = bx - ax, dy = by - ay, l = sqrtf(dx * dx + dy * dy);
    if (l < 1e-5F) return nv;
    static const f32 uv[4] = { 0, 0, 1, 1 };
    bdp_quad(&H.v[nv], (ax + bx) * 0.5F, (ay + by) * 0.5F, l * 0.5F, wd * 0.5F, atan2f(dy, dx), 1.0F, A, uv, mul);
    return nv + 6;
}

// The scope closing on the victim over the last 0.35 s before the hit (from twice its size, turning), snapping on it as the hit lands, flashing and swelling
// away over 0.45 s: a ring, four hairs with a gap, a dot; black-edged red.
static void reticle(const MlgHype *h, f32 A, f32 fx, f32 fy, bool fok)
{
    const f32 a = h->t - h->hit_t;
    if (!h->scope || a < -0.35F || a > 0.45F || !white_up()) return;
    const f32 cx = fok ? fx : 0.0F, cy = fok ? fy : 0.0F;
    const f32 in = clamp01((a + 0.35F) / 0.35F), out = clamp01(a / 0.45F);
    const f32 R = 0.30F * (a < 0.0F ? 1.0F + 1.2F * (1.0F - in) * (1.0F - in) : 1.0F + 0.5F * out * out) * h->scale;
    const f32 rot = a < 0.0F ? (1.0F - in) * (1.0F - in) * 1.6F : 0.0F;
    const f32 al = clamp01(h->k * 1.5F) * (a < 0.0F ? clamp01(in * 3.0F) : 1.0F - out);
    const f32 flash = a >= 0.0F ? expf(-a * 14.0F) : 0.0F;
    const f32 edge[4] = { 0.0F, 0.0F, 0.0F, 0.85F * al }, red[4] = { 1.0F, 0.12F + 0.88F * flash, 0.10F + 0.9F * flash, al };
    for (s32 pass = 0; pass < 2; pass++) {
        const f32 *c = pass ? red : edge, wd = (pass ? 0.010F : 0.020F) * h->scale;
        u32 nv = 0;
        const s32 N = 48;
        for (s32 i = 0; i < N; i++) {
            const f32 a0 = 2.0F * PI_F * (f32)i / (f32)N, a1 = 2.0F * PI_F * (f32)(i + 1) / (f32)N;
            nv = seg(nv, A, cx + cosf(a0) * R, cy + sinf(a0) * R, cx + cosf(a1) * R, cy + sinf(a1) * R, wd, c);
        }
        for (s32 i = 0; i < 4; i++) {
            const f32 an = rot + (f32)i * PI_F * 0.5F, ux = cosf(an), uy = sinf(an);
            nv = seg(nv, A, cx + ux * R * 0.22F, cy + uy * R * 0.22F, cx + ux * R * 1.25F, cy + uy * R * 1.25F, wd, c);
        }
        nv = seg(nv, A, cx - wd, cy, cx + wd, cy, wd * 2.0F, c);
        if (nv) tri2d_draw(H.white, H.v, nv, TRI2D_ALPHA);
    }
}

// ---- the words ----
// One word, letter by letter in the rainbow (each letter its own hue, the whole turning and jumping a step a tick), black-edged, about its middle (pixels).
static void word_draw(s32 face, const char *s, f32 cx, f32 cy, f32 cap, f32 ang, f32 hue, f32 alpha)
{
    const f32 W = tx_measure(face, cap, s);
    const f32 ux = cosf(ang), uy = sinf(ang), nx = -uy, ny = ux;
    const f32 x0 = cx - ux * W * 0.5F - nx * cap * 0.5F, y0 = cy - uy * W * 0.5F - ny * cap * 0.5F;
    const u8 a8 = (u8)(255.0F * clamp01(alpha));
    for (s32 pass = 0; pass < 2; pass++) {
        f32 pen = 0.0F;
        s32 li = 0;
        for (const char *p = s; *p; p++, li++) {
            const char ch[2] = { *p, 0 };
            const f32 adv = tx_measure(face, cap, ch);
            const f32 x = x0 + ux * pen, y = y0 + uy * pen;
            if (*p != ' ') {
                if (pass == 0) {   // the edge: the letter in black, pushed round it
                    const f32 o = cap * 0.07F;
                    for (s32 k = 0; k < 8; k++) {
                        const f32 a = (f32)k * PI_F / 4.0F;
                        tx_text_face_rot(face, x + cosf(a) * o, y + sinf(a) * o, cap, ui_rgba(0, 0, 0, a8), ch, ang);
                    }
                } else {
                    f32 r, g, b;
                    hue_rgb(hue + 0.085F * (f32)li, &r, &g, &b);
                    tx_text_face_rot(face, x, y, cap, ui_rgba((u8)(255.0F * (0.25F + 0.75F * r)), (u8)(255.0F * (0.25F + 0.75F * g)), (u8)(255.0F * (0.25F + 0.75F * b)), a8), ch, ang);
                }
            }
            pen += adv;
        }
    }
}

static void words(const MlgHype *h, u32 W, u32 Hh, f32 A, f32 bt, f32 fx, f32 fy, bool fok)
{
    if (!tx_ready()) return;
    bool sys = false;
    const s32 face = tx_impact_face(&sys);
    if (face != 3 && !sys) credit_anton();
    const u32 tick = (u32)(h->t * 60.0F), sd = h->seed;
    const f32 hue0 = h->t * 2.6F + (f32)(tick % 7u) * 0.143F;   // (turning, and a jump each tick: the flashing)
    const f32 fw = (f32)W, fh = (f32)Hh;
    // (my units -> pixels: x in screen heights from the middle, y up)
    #define PX(X) ((X) / A * 0.5F * fw + 0.5F * fw)
    #define PY(Y) (0.5F * fh - (Y) * 0.5F * fh)
    // a word on each beat, staying WORD_LIFE beats
    for (s32 b = (s32)floorf(bt - WORD_LIFE); b <= (s32)floorf(bt); b++) {
        if (b < 0) continue;
        const f32 age = (bt - (f32)b) * MLG_BEAT_PERIOD;
        if (age < 0.0F || age > WORD_LIFE * MLG_BEAT_PERIOD) continue;
        const char *wd = kWords[1 + hash32(sd ^ (u32)b * 0x51ED27u) % (u32)(NWORDS - 1)];
        const f32 x = (-0.62F + 1.24F * rnd(sd, 300, (u32)b)) * A, y = -0.72F + 1.44F * rnd(sd, 301, (u32)b);
        const f32 cap = fh * (0.065F + 0.06F * rnd(sd, 302, (u32)b)) * (1.0F + 0.9F * expf(-age * 22.0F)) * h->scale;
        const f32 ang = (rnd(sd, 303, (u32)b) - 0.5F) * 0.6F + (rnd(tick, 304, (u32)b) - 0.5F) * 0.06F;
        const f32 jx = (rnd(tick, 305, (u32)b) - 0.5F) * 0.012F * fh, jy = (rnd(tick, 306, (u32)b) - 0.5F) * 0.012F * fh;
        const f32 fade = clamp01((WORD_LIFE * MLG_BEAT_PERIOD - age) / 0.08F);
        word_draw(face, wd, PX(x) + jx, PY(y) + jy, cap, ang, hue0 + 0.31F * (f32)b, fade * h->k);
    }
    // the hit: its word, huge, over the victim: OOOOHHHHHH for a KO (the final blow's too), a combo's WOMBO COMBO (three hits: OH BABY A TRIPLE), a single hit's OH MY GOD
    const char *bw = h->kind == MLG_HYPE_COMBO ? (h->nhits == 3 ? "OH BABY A TRIPLE" : "WOMBO COMBO") : h->kind == MLG_HYPE_HIT ? "OH MY GOD" : kWords[0];
    const struct { const char *s; f32 at, life, cap; } big[1] = { { bw, h->hit_t, 1.45F, 0.13F } };
    for (s32 i = 0; i < 1; i++) {
        const f32 age = h->t - big[i].at;
        if (age < 0.0F || age > big[i].life) continue;
        const f32 cap = fh * big[i].cap * (1.0F + 0.6F * expf(-age * 16.0F)) * (1.0F + 0.05F * sinf(h->t * 50.0F)) * h->scale;
        f32 x = 0.0F, y = 0.25F;
        if (i == 0 && fok) x = fx * 0.5F, y = fy * 0.5F + 0.3F;
        const f32 jx = (rnd(tick, 320u + (u32)i, 0) - 0.5F) * 0.02F * fh, jy = (rnd(tick, 321u + (u32)i, 0) - 0.5F) * 0.02F * fh;
        word_draw(face, big[i].s, PX(x) + jx, PY(y) + jy, cap, (rnd(tick, 322u + (u32)i, 0) - 0.5F) * 0.12F - 0.08F, hue0 * 1.7F, clamp01((big[i].life - age) / 0.15F) * h->k);
    }
    #undef PX
    #undef PY
    gfx_overlay_state();
    tx_flush(fw, fh);
}

void mlg_hype_draw(const MlgHype *h, PackPlayer *pp, const f32 *view_proj, Vec2 cc, Vec2 ch, f32 unit_scale, u32 fb_w, u32 fb_h)
{
    if (!h || h->k <= 0.0F || h->scale <= 0.0F || !fb_w || !fb_h) return;
    const f32 A = (f32)fb_w / (f32)fb_h;
    const f32 bt = h->t / MLG_BEAT_PERIOD;   // (the replay's cut is on a beat: the beats from it)
    // the victim on the screen (my units: screen heights from the middle, y up)
    f32 fx = 0.0F, fy = 0.0F;
    bool fok = false;
    if (h->focus_ok) {
        f32 x0, y0, x1, y1;
        ui_render_visible(fb_w, fb_h, &x0, &y0, &x1, &y1);
        const Vec2 p = { h->fx * unit_scale, h->fy * unit_scale };
        const Vec2 u = view_proj ? camera_world_to_ui_vp(view_proj, fb_w, fb_h, p) : camera_world_to_ui(cc, ch, fb_w, fb_h, p);
        if (x1 > x0 && y1 > y0) {
            fx = ((u.x - x0) / (x1 - x0) * 2.0F - 1.0F) * A, fy = 1.0F - (u.y - y0) / (y1 - y0) * 2.0F;
            fok = fx > -1.2F * A && fx < 1.2F * A && fy > -1.2F && fy < 1.2F;
        }
    }
    gfx_overlay_state();
    pictures(h, A, bt);
    if (pp) markers(h, pp, A, fx, fy, fok);
    reticle(h, A, fx, fy, fok);
    words(h, fb_w, fb_h, A, bt, fx, fy, fok);
}

