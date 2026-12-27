// bg_hud.c — the background's HUD garnish, the flat graphic layer every inspiration piece lays over
// its render: hairlines across the frame, circuit traces with 45-degree bends ending in rings,
// quartered crosshair targets, dot-matrix and rounded-square blocks, bracketed frames, a wireframe
// "eye" ellipse, code text that flickers, bar readouts, a faint grid. Laid out from the seed (so a
// preset keeps its layout), `hud_amt` decides how much of it appears, and it drifts and blinks a
// little. Drawn with draw.c, in pixels.
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "bg.h"
#include "css_int.h"

static u32 s_r;
static f32 rf(void)
{
    s_r ^= s_r << 13, s_r ^= s_r >> 17, s_r ^= s_r << 5;
    return (f32)(s_r & 0xffffff) / 16777216.0F;
}

static void seg(f32 x0, f32 y0, f32 x1, f32 y1, f32 t, u32 c)
{
    f32 dx = x1 - x0, dy = y1 - y0, l = sqrtf(dx * dx + dy * dy);
    if (l < 1e-3F) return;
    f32 nx = -dy / l * t * 0.5F, ny = dx / l * t * 0.5F;
    dr_tri(x0 + nx, y0 + ny, x1 + nx, y1 + ny, x1 - nx, y1 - ny, c);
    dr_tri(x0 + nx, y0 + ny, x1 - nx, y1 - ny, x0 - nx, y0 - ny, c);
}

static void ellipse(f32 cx, f32 cy, f32 rx, f32 ry, f32 t, u32 c)
{
    f32 xy[2 * 64];
    for (s32 i = 0; i < 64; i++) xy[2 * i] = cx + rx * cosf((f32)i * 0.0981748F), xy[2 * i + 1] = cy + ry * sinf((f32)i * 0.0981748F);
    dr_outline(xy, 64, t, c);
}

static void pie(f32 cx, f32 cy, f32 r, f32 a0, f32 a1, u32 c)
{
    const s32 n = 12;
    for (s32 i = 0; i < n; i++) {
        f32 a = a0 + (a1 - a0) * (f32)i / (f32)n, b = a0 + (a1 - a0) * (f32)(i + 1) / (f32)n;
        dr_tri(cx, cy, cx + r * cosf(a), cy + r * sinf(a), cx + r * cosf(b), cy + r * sinf(b), c);
    }
}

static u32 col(const f32 *c, f32 a)
{
    f32 k = a < 0 ? 0 : a > 1 ? 1 : a;
    return rgba((u32)(c[0] * 255 + 0.5F), (u32)(c[1] * 255 + 0.5F), (u32)(c[2] * 255 + 0.5F), (u32)(k * 255 + 0.5F));
}

static const char *const kWords[] = { "ENTRY_", "CODENAME:", "ANNIHILATE", "SOURCE", "DEVELOP:MENTAL", "INCREMENTAL", "PHANTOM.WING",
                                      "RE-INSTALL", "YOUR MIND", "NEO_VANDAL", "SYS.CORE", "OVERDRIVE", "HEART//METAL", "SIGNAL" };

void bg_hud(const BgParams *p, f32 time, f32 W, f32 H)
{
    if (p->hud_amt <= 0.0F || p->hud_alpha <= 0.0F) return;
    const f32 u = H / 1080.0F, A = p->hud_alpha, amt = p->hud_amt, t = time * p->speed;
    const u32 c1 = col(p->hud, A), c05 = col(p->hud, A * 0.5F), c02 = col(p->hud, A * 0.2F), ca = col(p->accent, A);
    s_r = (u32)p->seed * 2246822519u + 77u;
    if (!s_r) s_r = 1;
    char buf[64];

    // faint grid
    if (amt > 0.55F) {
        f32 g = 64.0F * u, ox = fmodf(t * 3.0F * u, g);
        u32 cg = col(p->hud, A * 0.07F * (amt - 0.55F) / 0.45F);
        for (f32 x = -ox; x < W; x += g) seg(x, 0, x, H, 1.0F, cg);
        for (f32 y = 0; y < H; y += g) seg(0, y, W, y, 1.0F, cg);
    }
    // hairlines across the frame, broken here and there, with ticks
    s32 nl = (s32)(2 + amt * 5);
    for (s32 i = 0; i < nl; i++) {
        f32 y = H * (0.08F + 0.84F * rf()), gx = W * rf(), gw = W * 0.15F * rf();
        seg(0, y, gx, y, 1.0F * u, c05);
        seg(gx + gw, y, W, y, 1.0F * u, c05);
        for (s32 k = 0; k < 3; k++) {
            f32 x = W * rf();
            seg(x, y - 3 * u, x, y + 3 * u, 1.0F * u, c1);
        }
    }
    if (rf() < amt) {
        f32 x = W * (0.45F + 0.3F * rf());
        seg(x, 0, x, H, 1.0F * u, c02);
    }
    // circuit traces
    s32 nt = (s32)(1 + amt * 3);
    for (s32 i = 0; i < nt; i++) {
        bool left = rf() < 0.5F;
        f32 y = H * (0.1F + 0.8F * rf()), x = left ? 0 : W, dir = left ? 1.0F : -1.0F;
        f32 run = W * (0.1F + 0.2F * rf()), diag = H * (0.05F + 0.12F * rf()) * (rf() < 0.5F ? -1 : 1), run2 = W * (0.05F + 0.15F * rf());
        f32 x1 = x + dir * run, x2 = x1 + dir * fabsf(diag), y2 = y + diag, x3 = x2 + dir * run2;
        seg(x, y, x1, y, 1.2F * u, c1), seg(x1, y, x2, y2, 1.2F * u, c1), seg(x2, y2, x3, y2, 1.2F * u, c1);
        dr_ring(x3, y2, 4.0F * u, 1.2F * u, c1);
        f32 blink = 0.5F + 0.5F * sinf(t * 2.0F + (f32)i * 2.1F);
        dr_disc(x3, y2, 2.0F * u, col(p->accent, A * blink));
    }
    // quartered crosshair targets in some corners
    for (s32 k = 0; k < 4; k++) {
        if (rf() > amt) continue;
        f32 x = (k & 1) ? W - 42 * u : 42 * u, y = (k & 2) ? H - 42 * u : 42 * u, r = 16 * u;
        dr_ring(x, y, r, 1.2F * u, c1);
        seg(x - r * 1.3F, y, x + r * 1.3F, y, 1.0F * u, c1), seg(x, y - r * 1.3F, x, y + r * 1.3F, 1.0F * u, c1);
        pie(x, y, r * 0.7F, 0.0F, 1.5708F, c1), pie(x, y, r * 0.7F, 3.1416F, 4.7124F, c1);
    }
    // the wireframe eye
    if (rf() < amt) {
        f32 x = W * (0.08F + 0.2F * rf()), y = H * (0.07F + 0.1F * rf()), rx = 110 * u, ry = 34 * u;
        ellipse(x, y, rx, ry, 1.2F * u, c1), ellipse(x, y, rx * 0.45F, ry, 1.2F * u, c1), ellipse(x, y, rx * 0.12F, ry, 1.0F * u, c05);
        seg(x - rx, y, x + rx, y, 1.0F * u, c05), seg(x, y - ry, x, y + ry, 1.0F * u, c05);
    }
    // dot matrix
    if (rf() < amt) {
        f32 x0 = W * (0.05F + 0.3F * rf()), y0 = H * (0.6F + 0.25F * rf()), s = 9 * u, g = 26 * u;
        for (s32 j = 0; j < 5; j++)
            for (s32 i = 0; i < 9; i++) {
                f32 w = 0.25F + 0.75F * (0.5F + 0.5F * sinf(t * 1.2F - (f32)i * 0.5F + (f32)j * 0.9F));
                dr_rect(x0 + (f32)i * g, y0 + (f32)j * g, s, s, col(p->accent, A * 0.6F * w));
            }
    }
    // rounded-square block
    if (rf() < amt * 0.8F) {
        f32 x0 = W * (0.72F + 0.2F * rf()), y0 = H * (0.55F + 0.25F * rf()), s = 34 * u, g = 44 * u;
        for (s32 j = 0; j < 4; j++)
            for (s32 i = 0; i < 2; i++) {
                f32 x = x0 + (f32)i * g, y = y0 + (f32)j * g, r = 6 * u;
                dr_rect(x + r, y, s - 2 * r, s, c1), dr_rect(x, y + r, s, s - 2 * r, c1);
                dr_disc(x + r, y + r, r, c1), dr_disc(x + s - r, y + r, r, c1), dr_disc(x + r, y + s - r, r, c1), dr_disc(x + s - r, y + s - r, r, c1);
            }
    }
    // brackets round a region
    if (rf() < amt) {
        f32 x = W * (0.3F + 0.4F * rf()), y = H * (0.3F + 0.4F * rf()), w = 140 * u * (0.6F + rf()), h = w * 0.9F, k = 16 * u;
        f32 cx[4] = { x, x + w, x, x + w }, cy[4] = { y, y, y + h, y + h };
        for (s32 i = 0; i < 4; i++) {
            f32 sx = i & 1 ? -1.0F : 1.0F, sy = i & 2 ? -1.0F : 1.0F;
            seg(cx[i], cy[i], cx[i] + sx * k, cy[i], 2.0F * u, c1), seg(cx[i], cy[i], cx[i], cy[i] + sy * k, 2.0F * u, c1);
        }
    }
    // code text
    s32 nb = (s32)(1 + amt * 2.5F);
    for (s32 b = 0; b < nb; b++) {
        f32 x = W * (0.55F + 0.35F * rf()), y = H * (0.1F + 0.6F * rf()), th = 9 * u;
        s32 lines = 3 + (s32)(rf() * 5);
        const char *w = kWords[(s32)(rf() * (f32)(sizeof kWords / sizeof kWords[0]))];
        snprintf(buf, sizeof buf, "%s%03d //", w, (s32)(rf() * 999));
        dr_text(x, y, th * 1.5F, c1, buf);
        u32 flick = (u32)(t * 6.0F);
        for (s32 l = 0; l < lines; l++) {
            u32 h = (u32)(rf() * 4e9F) ^ (l == 1 ? flick * 2654435761u : 0);
            snprintf(buf, sizeof buf, "%08X%04u", h, (h >> 7) % 10000);
            dr_text(x + 6 * u, y + th * 2.2F + (f32)l * th * 1.5F, th, l == 0 ? ca : c05, buf);
        }
    }
    // bar readouts
    if (rf() < amt) {
        f32 x = W * (0.2F + 0.4F * rf()), y = H * (0.78F + 0.12F * rf()), bw = 220 * u, bh = 12 * u;
        for (s32 i = 0; i < 3; i++) {
            f32 v = 0.3F + 0.6F * (0.5F + 0.5F * sinf(t * 0.4F + (f32)i * 2.0F));
            dr_frame(x, y + (f32)i * bh * 2.0F, bw, bh, 1.0F * u, c05);
            dr_rect(x + 2 * u, y + (f32)i * bh * 2.0F + 2 * u, (bw - 4 * u) * v, bh - 4 * u, c05);
            snprintf(buf, sizeof buf, "%d%%", (s32)(v * 100));
            dr_text(x + bw + 10 * u, y + (f32)i * bh * 2.0F + 1 * u, bh * 0.85F, c1, buf);
        }
    }
    dr_flush();
}
