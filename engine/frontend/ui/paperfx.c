// paperfx.c — the victory screen's paper and background (paperfx.h). UI code: no libm, no wall clock.
#include "paperfx.h"

#include <stdlib.h>
#include <string.h>

#define PF_PI 3.14159265F
#define PF_DEG 0.017453292F

static f32 absf(f32 v) { return v < 0.0F ? -v : v; }
static f32 clampf(f32 v, f32 lo, f32 hi) { return v < lo ? lo : v > hi ? hi : v; }
static f32 floorf_(f32 v)
{
    const s32 n = (s32)v;
    return (f32)(v < (f32)n ? n - 1 : n);
}
static f32 lerpf(f32 a, f32 b, f32 k) { return a + (b - a) * k; }

// sin by the parabola and its correction (max error ~0.001: a drawing's, not a measurement's); reduced to [-pi, pi] first.
f32 pf_sin(f32 x)
{
    const f32 tp = 6.2831853F;
    x -= tp * floorf_(x / tp + 0.5F);
    f32 y = 1.27323954F * x - 0.405284735F * x * absf(x);
    return 0.225F * (y * absf(y) - y) + y;
}
f32 pf_cos(f32 x) { return pf_sin(x + 1.57079633F); }
static f32 sind(f32 deg) { return pf_sin(deg * PF_DEG); }
static f32 cosd(f32 deg) { return pf_cos(deg * PF_DEG); }

// e^-x, x >= 0 (the reciprocal of the series; coarse for x past 4, which is as good as zero here).
static f32 expn(f32 x)
{
    x = clampf(x, 0.0F, 9.0F);
    const f32 x2 = x * x;
    return 1.0F / (1.0F + x + x2 * 0.5F + x2 * x * (1.0F / 6.0F) + x2 * x2 * (1.0F / 24.0F) + x2 * x2 * x * (1.0F / 120.0F) + x2 * x2 * x2 * (1.0F / 720.0F));
}

static f32 ease_out(f32 u) { u = clampf(u, 0.0F, 1.0F); return 1.0F - (1.0F - u) * (1.0F - u) * (1.0F - u); }
static f32 ease_back(f32 u, f32 c1)
{
    u = clampf(u, 0.0F, 1.0F);
    const f32 d = u - 1.0F;
    return 1.0F + (c1 + 1.0F) * d * d * d + c1 * d * d;
}

static u32 mix32(u32 h)
{
    h ^= h >> 16, h *= 0x7FEB352Du, h ^= h >> 15, h *= 0x846CA68Bu, h ^= h >> 16;
    return h;
}

u32 paper_seed(u32 session_seed, u32 match_count, u32 winner)
{
    return mix32(session_seed ^ mix32(match_count * 0x9E3779B1u + 0x51ED270Bu) ^ (winner + 1u) * 0x85EBCA6Bu);
}

static s32 env_int(const char *name, s32 lo, s32 hi, s32 dflt)
{
    const char *e = getenv(name);
    if (!e || !*e) return dflt;
    const s32 v = atoi(e);
    return v < lo || v > hi ? dflt : v;
}

static s32 s_anim_forced = -2;   // DEVELOPMENT ONLY: $SM_VICTORY_ANIM or paper_anim_force (this machine's own draw list; nothing synced or hashed)
void paper_anim_force(s32 anim) { s_anim_forced = anim >= 0 && anim < PAPER_ANIMS ? anim : -1; }
s32 paper_anim_of(u32 seed)
{
    if (s_anim_forced == -2) s_anim_forced = env_int("SM_VICTORY_ANIM", 0, PAPER_ANIMS - 1, -1);
    return s_anim_forced >= 0 ? s_anim_forced : (s32)(mix32(seed ^ 0xA17C0DEu) % PAPER_ANIMS);
}

f32 paper_tilt(u32 seed)
{
    const u32 h = mix32(seed ^ 0x7117u);
    const f32 mag = 1.3F + (f32)(h & 0xFFu) * (2.2F / 255.0F);   // never dead level: 1.3 .. 3.5 degrees
    return (h & 0x100u) ? mag : -mag;
}

static const char *const kAnimNames[PAPER_ANIMS] = { "drop", "spin-in", "pop", "slam", "flip", "unroll", "flutter", "swing" };
static const char *const kBgNames[PAPER_BGS] = { "rays", "checker", "stripes", "word rings", "halftone" };
const char *paper_anim_name(s32 a) { return a >= 0 && a < PAPER_ANIMS ? kAnimNames[a] : "?"; }
const char *paper_bg_name(s32 b) { return b >= 0 && b < PAPER_BGS ? kBgNames[b] : "?"; }

// --- the entrances ----------------------------------------------------------------------------------------------------
static const u32 kLand[PAPER_ANIMS] = { 47, 38, 36, 20, 44, 34, 62, 44 };
u32 paper_land_tick(s32 anim) { return anim >= 0 && anim < PAPER_ANIMS ? kLand[anim] : 40u; }

PaperPose paper_pose(s32 anim, u32 seed, u32 t)
{
    const f32 tt = (f32)t, tilt = paper_tilt(seed);
    PaperPose p = { PAPER_REST_X, PAPER_REST_Y, 1.0F, 1.0F, tilt, 0.0F, 1.0F };
    switch (anim) {
    case 0: {   // DROP: falls from above, bounces twice, settles
        if (tt < 22.0F) {
            const f32 u = tt / 22.0F;
            p.y = PAPER_REST_Y - 135.0F * (1.0F - u * u), p.lift = 1.0F - u * u, p.rot = tilt - 16.0F * (1.0F - u);
        } else if (tt < 37.0F) {
            const f32 b = (tt - 22.0F) / 15.0F, h = 16.0F * 4.0F * b * (1.0F - b);
            p.y = PAPER_REST_Y - h, p.lift = h / 40.0F, p.sy = 1.0F - 0.04F * expn((tt - 22.0F) * 0.9F);
        } else if (tt < 47.0F) {
            const f32 b = (tt - 37.0F) / 10.0F, h = 5.0F * 4.0F * b * (1.0F - b);
            p.y = PAPER_REST_Y - h, p.lift = h / 40.0F;
        }
        break;
    }
    case 1: {   // SPIN-IN: from the left edge, turning twice, decelerating, overshooting a little
        const f32 u = clampf(tt / 38.0F, 0.0F, 1.0F), e = ease_back(u, 1.2F), o = ease_out(u);
        p.x = PAPER_REST_X - 260.0F * (1.0F - e), p.rot = tilt + 720.0F * (1.0F - o);
        p.sx = p.sy = 0.7F + 0.3F * o, p.lift = 1.0F - u;
        break;
    }
    case 2: {   // POP: scales up past 1 and settles with a wobble
        const f32 u = clampf(tt / 12.0F, 0.0F, 1.0F), s = ease_back(u, 2.6F);
        const f32 extra = tt > 12.0F ? 0.04F * expn((tt - 12.0F) * 0.18F) * sind((tt - 12.0F) * 34.0F) : 0.0F;
        p.sx = p.sy = (s < 0.0F ? 0.0F : s) + extra;
        p.rot = tilt + 10.0F * expn(tt * 0.12F) * sind(tt * 23.0F);
        p.alpha = clampf(tt / 3.0F, 0.0F, 1.0F);
        p.lift = absf(p.sx - 1.0F) * 1.5F;
        break;
    }
    case 3: {   // SLAM: large, coming down fast; the shadow slams in and the paper shakes
        if (tt < 9.0F) {
            const f32 u = tt / 9.0F, u3 = u * u * u;
            p.sx = p.sy = 1.0F + 1.1F * (1.0F - u3), p.rot = tilt + 8.0F * (1.0F - u), p.lift = 1.0F - u3;
            p.alpha = clampf(tt / 4.0F, 0.0F, 1.0F);
        } else {
            const f32 k = expn((tt - 9.0F) * 0.28F);
            const u32 h = mix32(seed ^ t * 0x9E3779B1u);
            p.x += 5.0F * k * ((f32)(h & 0xFFu) / 127.5F - 1.0F), p.y += 5.0F * k * ((f32)((h >> 8) & 0xFFu) / 127.5F - 1.0F);
            p.sx = 1.0F + 0.06F * k, p.sy = 1.0F - 0.06F * k;
        }
        break;
    }
    case 4: {   // FLIP: turns about its vertical axis from its back (blank), rising toward the viewer in the middle
        const f32 u = clampf(tt / 44.0F, 0.0F, 1.0F), ang = 180.0F * (1.0F - ease_back(u, 1.2F));
        p.sx = cosd(ang), p.sy = 1.0F + 0.12F * sind(ang < 0.0F ? 0.0F : ang), p.lift = absf(sind(ang));
        break;
    }
    case 5: {   // UNROLL: hangs from its top edge and unrolls downward, with a little overshoot
        const f32 u = clampf(tt / 34.0F, 0.0F, 1.0F), s = ease_back(u, 1.9F);
        p.sy = s < 0.02F ? 0.02F : s;
        p.y = PAPER_REST_Y - PAPER_SHEET_H * 0.5F * (1.0F - p.sy);
        p.rot = tilt + 6.0F * (1.0F - u) * (1.0F - u), p.lift = 0.3F * (1.0F - u), p.alpha = clampf(tt / 4.0F, 0.0F, 1.0F);
        break;
    }
    case 6: {   // FLUTTER: falls like a leaf, swaying
        const f32 u = clampf(tt / 62.0F, 0.0F, 1.0F), e = 1.0F - (1.0F - u) * (1.0F - u), k = (1.0F - u) * (1.0F - u);
        p.y = PAPER_REST_Y - 135.0F * (1.0F - e), p.x = PAPER_REST_X + 80.0F * k * sind(tt * 11.5F);
        p.rot = tilt + 38.0F * k * sind(tt * 11.5F + 69.0F), p.lift = 1.0F - e;
        break;
    }
    default: {  // SWING: in from the right edge, hinged: the turn rings down
        const f32 u = clampf(tt / 30.0F, 0.0F, 1.0F);
        p.x = PAPER_REST_X + 300.0F * (1.0F - ease_out(u)), p.rot = tilt + 70.0F * expn(tt * 0.1F) * cosd(tt * 15.0F), p.lift = 1.0F - u;
        break;
    }
    }
    // idle: once it has come to rest it floats a little (eased in so nothing jumps)
    const f32 land = (f32)paper_land_tick(anim);
    if (tt > land) {
        const f32 r = clampf((tt - land) / 30.0F, 0.0F, 1.0F);
        p.y += r * 1.4F * sind(tt * 2.0F), p.rot += r * 0.7F * sind(tt * 1.55F + 57.0F);
    }
    return p;
}

// --- colours ------------------------------------------------------------------------------------------------------------
static u32 col(f32 r, f32 g, f32 b, f32 a)
{
    return ui_rgba((u8)clampf(r, 0.0F, 255.0F), (u8)clampf(g, 0.0F, 255.0F), (u8)clampf(b, 0.0F, 255.0F), (u8)clampf(a, 0.0F, 255.0F));
}
static f32 ch(u32 c, s32 i) { return (f32)((c >> (8 * i)) & 0xFFu); }
// a mixed with b by k (alpha from a)
static u32 mixc(u32 a, u32 b, f32 k)
{
    return col(lerpf(ch(a, 0), ch(b, 0), k), lerpf(ch(a, 1), ch(b, 1), k), lerpf(ch(a, 2), ch(b, 2), k), ch(a, 3));
}
static u32 mula(u32 c, f32 k) { return col(ch(c, 0), ch(c, 1), ch(c, 2), ch(c, 3) * k); }

// --- the background -------------------------------------------------------------------------------------------------------
#define BG_CX (UI_SPACE_W * 0.5F)
#define BG_CY (UI_SPACE_H * 0.5F)
#define BG_R 470.0F   // past the corners of the widest window the UI space is fitted to

static f32 bg_angle(s32 bg, u32 t) { return (bg == 1 ? 8.0F : bg == 2 ? 28.0F : 0.0F) + (f32)t * 0.07F; }

void paper_bg_emit(UiDrawList *dl, s32 bg, u32 t, u32 wc)
{
    const u32 base = mixc(wc, col(0, 0, 0, 255), 0.84F);
    const u32 light = mixc(wc, col(0, 0, 0, 255), 0.62F);
    uidl_rect(dl, -400.0F, -300.0F, UI_SPACE_W + 800.0F, UI_SPACE_H + 600.0F, base);
    const f32 a = bg_angle(bg, t);
    switch (bg) {
    default:
    case 0: {   // RAYS: a fan of wedges turning about the centre, a glow of the winner's colour behind the paper
        const s32 n = 24;
        for (s32 i = 0; i < n; i++) {
            const f32 a0 = a + (f32)i * (360.0F / (f32)n), a1 = a0 + 360.0F / (f32)n * 0.5F;
            uidl_tri(dl, BG_CX, BG_CY, BG_CX + BG_R * cosd(a0), BG_CY + BG_R * sind(a0), BG_CX + BG_R * cosd(a1), BG_CY + BG_R * sind(a1), light, 0);
        }
        const s32 m = 28;
        for (s32 i = 0; i < m; i++) {
            const f32 a0 = (f32)i * (360.0F / (f32)m), a1 = a0 + 360.0F / (f32)m, r = 150.0F;
            uidl_tri(dl, BG_CX, BG_CY, BG_CX + r * cosd(a0), BG_CY + r * sind(a0), BG_CX + r * cosd(a1), BG_CY + r * sind(a1), mula(wc, 0.42F),
                     mula(wc, 0.0F));
        }
        break;
    }
    case 1: {   // CHECKER: a turning checkerboard
        const f32 cs = cosd(a), sn = sind(a), cell = 22.0F;
        for (s32 gy = -16; gy <= 16; gy++)
            for (s32 gx = -16; gx <= 16; gx++) {
                if (((gx + gy) & 1) == 0) continue;
                const f32 lx = (f32)gx * cell, ly = (f32)gy * cell;
                uidl_quad(dl, BG_CX + lx * cs - ly * sn, BG_CY + lx * sn + ly * cs, cell, cell, a, light, light);
            }
        break;
    }
    case 2: {   // STRIPES: wide bands turning, a thin pair beside each
        const f32 cs = cosd(a), sn = sind(a);
        for (s32 i = -9; i <= 9; i++) {
            const f32 off = (f32)i * 58.0F;   // across the band's direction
            uidl_quad(dl, BG_CX - off * sn, BG_CY + off * cs, 1100.0F, 30.0F, a, light, light);
            uidl_quad(dl, BG_CX - (off + 40.0F) * sn, BG_CY + (off + 40.0F) * cs, 1100.0F, 4.0F, a, light, light);
        }
        break;
    }
    case 3: {   // WORD RINGS: the word around rings that turn against each other
        const u32 ink = mixc(wc, col(0, 0, 0, 255), 0.45F);
        for (s32 j = 0; j < 8; j++) {
            const f32 r = 62.0F + 40.0F * (f32)j, h = 7.0F, w = 6.0F * h;
            const s32 n = (s32)(2.0F * PF_PI * r / (w + 16.0F));
            const f32 spin = (j & 1 ? -1.0F : 1.0F) * (a * 1.3F) + (f32)j * 11.0F;
            for (s32 k = 0; k < n; k++) {
                const f32 th = spin + (f32)k * 360.0F / (f32)n, rot = th + 90.0F;
                const f32 px = BG_CX + r * cosd(th), py = BG_CY + r * sind(th);
                const f32 ox = -w * 0.5F * cosd(rot) + h * 0.5F * sind(rot), oy = -w * 0.5F * sind(rot) - h * 0.5F * cosd(rot);
                uidl_text_rot(dl, px + ox, py + oy, h, ink, "WINNER", rot);
            }
        }
        break;
    }
    case 4: {   // HALFTONE: a turning dot grid, the dots growing toward the edge
        const f32 cs = cosd(a), sn = sind(a), cell = 16.0F;
        for (s32 gy = -21; gy <= 21; gy++)
            for (s32 gx = -21; gx <= 21; gx++) {
                const f32 lx = (f32)gx * cell, ly = (f32)gy * cell, d2 = (f32)(gx * gx + gy * gy);
                if (d2 > 420.0F) continue;
                const f32 sz = 1.5F + 11.0F * clampf(d2 / 300.0F, 0.0F, 1.0F);
                uidl_quad(dl, BG_CX + lx * cs - ly * sn, BG_CY + lx * sn + ly * cs, sz, sz, a + 45.0F, light, light);
            }
        break;
    }
    }
}

// --- the sheet ----------------------------------------------------------------------------------------------------------------
void paper_still_rect(f32 *x, f32 *y, f32 *w, f32 *h)
{
    *x = PAPER_REST_X - PAPER_PIC_W * 0.5F, *y = PAPER_REST_Y + PAPER_PIC_DY - PAPER_PIC_H * 0.5F, *w = PAPER_PIC_W, *h = PAPER_PIC_H;
}

typedef struct PaperXf {
    f32 cx, cy, sx, sy, cs, sn;
} PaperXf;
// a point of the sheet's local space (units of the unscaled sheet, origin its centre) in the screen's
static void xf_pt(const PaperXf *xf, f32 lx, f32 ly, f32 *x, f32 *y)
{
    const f32 ux = lx * xf->sx, uy = ly * xf->sy;
    *x = xf->cx + ux * xf->cs - uy * xf->sn, *y = xf->cy + ux * xf->sn + uy * xf->cs;
}
// a quad of the sheet's local space: its centre and size
static void xf_quad(UiDrawList *dl, const PaperXf *xf, f32 deg, f32 lx, f32 ly, f32 w, f32 h, u32 top, u32 bot)
{
    f32 x, y;
    xf_pt(xf, lx, ly, &x, &y);
    uidl_quad(dl, x, y, w * absf(xf->sx), h * absf(xf->sy), deg, top, bot);
}
// text about its own top-left, centred (cx0, y0) on a sheet point, `h` tall in screen units
static void xf_text(UiDrawList *dl, const PaperXf *xf, f32 deg, f32 lx, f32 ly, f32 h, u32 c, const char *s)
{
    f32 x, y;
    xf_pt(xf, lx, ly, &x, &y);
    const f32 w = (f32)strlen(s) * h, cs = xf->cs, sn = xf->sn;
    uidl_text_rot(dl, x - 0.5F * w * cs + 0.5F * h * sn, y - 0.5F * w * sn - 0.5F * h * cs, h, c, s, deg);
}

static void picture(UiDrawList *dl, const PaperXf *xf, f32 deg, const PaperDesc *d, f32 fade)
{
    // PLACEHOLDER (the bumper studio's composite replaces this): a card in the winner's colour, a silhouette and the word.
    const u32 top = mixc(d->color, col(255, 255, 255, 255), 0.28F), bot = mixc(d->color, col(0, 0, 0, 255), 0.55F);
    xf_quad(dl, xf, deg, 0.0F, PAPER_PIC_DY, PAPER_PIC_W, PAPER_PIC_H, mula(top, fade), mula(bot, fade));
    const u32 sil = col(0, 0, 0, 70.0F * fade);
    const f32 hy = PAPER_PIC_DY - 6.0F;   // the head
    for (s32 i = 0; i < 32; i++) {
        const f32 a0 = (f32)i * 11.25F, a1 = a0 + 11.25F, r = 17.0F;
        f32 x0, y0, x1, y1, x2, y2;
        xf_pt(xf, 0.0F, hy, &x0, &y0), xf_pt(xf, r * cosd(a0), hy + r * sind(a0), &x1, &y1), xf_pt(xf, r * cosd(a1), hy + r * sind(a1), &x2, &y2);
        uidl_tri(dl, x0, y0, x1, y1, x2, y2, sil, 0);
    }
    xf_quad(dl, xf, deg, 0.0F, PAPER_PIC_DY + PAPER_PIC_H * 0.5F - 20.0F, 68.0F, 40.0F, sil, sil);   // the shoulders, flush with the picture's foot
    const f32 s = absf(xf->sx) < xf->sy ? absf(xf->sx) : xf->sy;
    if (s > 0.5F) {
        xf_text(dl, xf, deg, 0.0F, PAPER_PIC_DY + 26.0F, 6.0F * s, col(255, 255, 255, 230.0F * fade), "PLACEHOLDER");
    }
    if (d->shot) {   // the match's screenshot over the placeholder (the renderer's own frame of that tick; without one the placeholder shows)
        f32 x, y;
        xf_pt(xf, 0.0F, PAPER_PIC_DY, &x, &y);
        UiCmd *c = uidl_push(dl, UI_CMD_MODEL, x, y, PAPER_PIC_W * absf(xf->sx), PAPER_PIC_H * absf(xf->sy),
                             (u32)(u16)(s16)(deg * 10.0F) | (u32)(clampf(fade, 0.0F, 1.0F) * 255.0F) << 24);
        if (c) c->id = UI_MODEL_MATCH_SHOT, c->arg[0] = d->shot_tick;
    }
    if (s > 0.5F) {
        if (d->ko) {   // the frame's captions, small on the picture
            f32 x, y;
            xf_pt(xf, -PAPER_PIC_W * 0.5F + 3.0F, PAPER_PIC_DY - PAPER_PIC_H * 0.5F + 3.0F, &x, &y);
            uidl_text_rot(dl, x, y, 3.5F * s, col(255, 230, 90, 255.0F * fade), d->ko, deg);
        }
        if (d->who) {
            f32 h = 3.5F;
            const f32 n = (f32)strlen(d->who);
            if (n * h > PAPER_PIC_W - 8.0F) h = (PAPER_PIC_W - 8.0F) / n;
            f32 x, y;
            xf_pt(xf, PAPER_PIC_W * 0.5F - 3.0F, PAPER_PIC_DY + PAPER_PIC_H * 0.5F - 3.0F, &x, &y);
            const f32 hw = h * s, w = n * hw;   // right- and bottom-aligned in the sheet's turned axes
            uidl_text_rot(dl, x - w * xf->cs + hw * xf->sn, y - w * xf->sn - hw * xf->cs, hw, col(240, 240, 248, 255.0F * fade), d->who, deg);
        }
    }
}

void paper_emit(UiDrawList *dl, const PaperPose *p, const PaperDesc *d)
{
    if (p->alpha <= 0.0F) return;
    const f32 deg = p->rot, a = p->alpha;
    const PaperXf xf = { p->x, p->y, p->sx, p->sy, cosd(deg), sind(deg) };
    const f32 w = PAPER_SHEET_W * absf(p->sx), h = PAPER_SHEET_H * absf(p->sy);
    // the shadow: down and to the right, farther and softer the higher the sheet
    uidl_quad_soft(dl, p->x + 2.0F + 10.0F * p->lift, p->y + 3.0F + 14.0F * p->lift, w * 0.97F, h * 0.97F, deg, 4.0F + 9.0F * p->lift,
                   col(0, 0, 0, (115.0F - 55.0F * p->lift) * a));
    uidl_quad(dl, p->x, p->y, w + 1.4F, h + 1.4F, deg, col(120, 116, 108, 110.0F * a), col(120, 116, 108, 110.0F * a));   // the paper's edge
    const bool back = p->sx < 0.0F;
    uidl_quad(dl, p->x, p->y, w, h, deg, back ? col(224, 220, 210, 255.0F * a) : col(250, 247, 240, 255.0F * a),
              back ? col(214, 210, 200, 255.0F * a) : col(234, 230, 220, 255.0F * a));
    const f32 s = absf(p->sx) < p->sy ? absf(p->sx) : p->sy;
    if (back || s < 0.35F) return;
    picture(dl, &xf, deg, d, a);
    if (d->caption && d->stamp_t >= 0) {   // stamped on the caption strip: it comes in large and settles
        const f32 k = clampf((f32)d->stamp_t / 6.0F, 0.0F, 1.0F), pop = 1.0F + 0.6F * (1.0F - ease_out(k));
        const f32 n = (f32)strlen(d->caption);
        f32 ht = 7.0F;
        if (n * ht > PAPER_SHEET_W - 12.0F) ht = (PAPER_SHEET_W - 12.0F) / n;
        const u32 ink = mixc(d->color, col(0, 0, 0, 255), 0.4F);
        xf_text(dl, &xf, deg - 1.2F * (1.0F - k), 0.0F, PAPER_PIC_DY + PAPER_PIC_H * 0.5F + (PAPER_SHEET_H * 0.5F - (PAPER_PIC_DY + PAPER_PIC_H * 0.5F)) * 0.5F,
                ht * s * pop, mula(ink, clampf((f32)d->stamp_t / 3.0F, 0.0F, 1.0F) * a), d->caption);
    }
}
