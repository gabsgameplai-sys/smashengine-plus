// backdrop_mask.c — see backdrop_mask.h.
#include "backdrop_mask.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "mesh.h"
#include "tri2d.h"

#define MW 240          // the mask's width in texels (its height by the screen's aspect)
#define MH_MAX 240
#define FADE 0.3F       // seconds the strength takes from 0 to 1 and back
#define WANT_FRAMES 8   // frames after a backdrop's apply that the layout stays wanted
#define LIVE_FRAMES 3   // frames after a layout that it counts as on screen

static struct {
    f32 sw, sh;                  // the select screen's size the cells came in
    int mw, mh;
    f32 m[MW * MH_MAX];          // the mask, 0..1 (the cells grown), then blurred in place by finish()
    f32 tmp[MW * MH_MAX];
    f32 rsum;                    // the cells' radii (texels), summed
    int ncell;
    u32 frame;                   // apply calls
    u32 idle;                    // wanted() asks since the last apply
    u32 layout_frame;            // frame the last layout ended in
    bool have_layout, ready;     // ready: m is blurred for the style asked
    f32 pad, soft;               // the style of the last apply (the layout is built with it)
    f32 strength;
    u64 last_ns;                 // the last apply's clock (the fade runs on it)
    MeshImage *tint, *grey, *white, *black;
    u8 px[MW * MH_MAX * 4];
} B;

static f32 env_f(const char *k, f32 def)
{
    const char *v = getenv(k);
    return v ? (f32)atof(v) : def;
}

// (asked once a frame by the select screen: a backdrop's apply resets the count)
bool bgmask_wanted(void) { return B.idle++ < WANT_FRAMES; }

void bgmask_begin(f32 sw, f32 sh)
{
    if (sw < 1.0F || sh < 1.0F) return;
    B.sw = sw, B.sh = sh;
    B.mw = MW;
    B.mh = (int)((f32)MW * sh / sw + 0.5F);
    if (B.mh < 1) B.mh = 1;
    if (B.mh > MH_MAX) B.mh = MH_MAX;
    memset(B.m, 0, sizeof(f32) * (size_t)B.mw * (size_t)B.mh);
    B.rsum = 0.0F, B.ncell = 0, B.ready = false;
}

// Fill the polygon (texel coordinates, even-odd by scanlines) with 1.
static void fill(const f32 *p, int n)
{
    f32 y0 = 1e9F, y1 = -1e9F;
    for (int i = 0; i < n; i++) y0 = fminf(y0, p[2 * i + 1]), y1 = fmaxf(y1, p[2 * i + 1]);
    for (int y = (int)floorf(y0); y <= (int)ceilf(y1); y++) {
        if (y < 0 || y >= B.mh) continue;
        const f32 sy = (f32)y + 0.5F;
        f32 xs[72];
        int nx = 0;
        for (int i = 0; i < n && nx < 70; i++) {
            const f32 ax = p[2 * i], ay = p[2 * i + 1], bx = p[2 * ((i + 1) % n)], by = p[2 * ((i + 1) % n) + 1];
            if ((ay <= sy) == (by <= sy)) continue;
            xs[nx++] = ax + (sy - ay) / (by - ay) * (bx - ax);
        }
        for (int a = 1; a < nx; a++)
            for (int b = a; b > 0 && xs[b] < xs[b - 1]; b--) {
                const f32 t = xs[b];
                xs[b] = xs[b - 1], xs[b - 1] = t;
            }
        for (int k = 0; k + 1 < nx; k += 2) {
            int xa = (int)ceilf(xs[k] - 0.5F), xb = (int)floorf(xs[k + 1] - 0.5F);
            if (xa < 0) xa = 0;
            if (xb >= B.mw) xb = B.mw - 1;
            for (int x = xa; x <= xb; x++) B.m[y * B.mw + x] = 1.0F;
        }
    }
}

void bgmask_cell(const f32 *poly, s32 n)
{
    if (n < 3 || n > 64 || B.mw <= 0) return;
    const f32 kx = (f32)B.mw / B.sw, ky = (f32)B.mh / B.sh;
    f32 cx = 0.0F, cy = 0.0F, q[128], r = 0.0F;
    for (int i = 0; i < n; i++) cx += poly[2 * i] * kx, cy += poly[2 * i + 1] * ky;
    cx /= (f32)n, cy /= (f32)n;
    for (int i = 0; i < n; i++) r += hypotf(poly[2 * i] * kx - cx, poly[2 * i + 1] * ky - cy);
    r /= (f32)n;
    const f32 g = 1.0F + B.pad;   // the cell grown about its middle
    for (int i = 0; i < n; i++) q[2 * i] = cx + (poly[2 * i] * kx - cx) * g, q[2 * i + 1] = cy + (poly[2 * i + 1] * ky - cy) * g;
    fill(q, n);
    B.rsum += r, B.ncell++;
}

// One box blur of radius r texels along x (horizontal) or y, edges clamped (outside the screen is empty).
static void box(const f32 *in, f32 *out, int r, bool horiz)
{
    const int len = horiz ? B.mw : B.mh, lines = horiz ? B.mh : B.mw, stride = horiz ? 1 : B.mw, step = horiz ? B.mw : 1;
    const f32 inv = 1.0F / (f32)(2 * r + 1);
    for (int l = 0; l < lines; l++) {
        const f32 *s = in + l * step;
        f32 *d = out + l * step;
        f32 acc = 0.0F;
        for (int i = -r; i <= r; i++) acc += (i >= 0 && i < len) ? s[i * stride] : 0.0F;
        for (int i = 0; i < len; i++) {
            d[i * stride] = acc * inv;
            const int a = i + r + 1, b = i - r;
            acc += (a < len ? s[a * stride] : 0.0F) - (b >= 0 ? s[b * stride] : 0.0F);
        }
    }
}

void bgmask_end(void)
{
    if (B.mw <= 0 || !B.ncell) return;
    // the soft edge: two box blurs each way (a smooth falloff) of `soft` cell radii
    const f32 rad = B.rsum / (f32)B.ncell * B.soft;
    const int r = (int)(rad * 0.5F + 0.5F);
    if (r >= 1) {
        for (int pass = 0; pass < 2; pass++) {
            box(B.m, B.tmp, r, true);
            box(B.tmp, B.m, r, false);
        }
    }
    B.ready = true, B.have_layout = true, B.layout_frame = B.frame;
}

static MeshImage *image_of(MeshImage *im, const u8 *rgba)
{
    if (im) return mesh_image_update(im, rgba, (u32)B.mw, (u32)B.mh);
    RmImage ri = { (u32)B.mw, (u32)B.mh, (u8 *)rgba };
    return mesh_image_upload(&ri, true, false);
}

static f32 lerp(f32 a, f32 b, f32 t) { return a + (b - a) * t; }

// The frame's step shared by both ways of drawing: the fade, and (unless debugging) the two overlay textures. Returns false when there is
// nothing to draw. *s_out: the strength, *contrast/*tint: the style's amounts after $SM_BGMASK_* overrides.
static bool prepare(const BgMaskStyle *st, f32 *s_out, f32 *contrast_out, f32 *tint_out, bool *debug_out)
{
    B.frame++;
    B.idle = 0;
    B.pad = env_f("SM_BGMASK_PAD", st->pad);
    B.soft = env_f("SM_BGMASK_SOFT", st->soft);
    const f32 contrast = env_f("SM_BGMASK_CONTRAST", st->contrast), tint = env_f("SM_BGMASK_TINT", st->tint);
    const bool live = B.have_layout && B.frame - B.layout_frame <= LIVE_FRAMES && !getenv("SM_BGMASK_OFF");
    const u64 now = SDL_GetTicksNS();
    f32 dt = B.last_ns ? (f32)(now - B.last_ns) * 1e-9F : 0.0F;
    B.last_ns = now;
    dt = fminf(dt, 0.1F);   // (a stall doesn't jump the fade)
    if (getenv("SM_BGMASK_FORCE")) B.strength = live ? 1.0F : 0.0F;   // (captures: no fade)
    else B.strength = fminf(fmaxf(B.strength + (live ? 1.0F : -1.0F) * dt / FADE, 0.0F), 1.0F);
    const bool debug = getenv("SM_BGMASK_DEBUG") != NULL;
    *s_out = B.strength, *contrast_out = contrast, *tint_out = tint, *debug_out = debug;
    return !(B.strength <= 0.0F || !B.have_layout || (!debug && contrast <= 0.0F && tint <= 0.0F));
}

// The overlays' textures: the background's colour by row (alpha: the mask), and the grey of its luminance (grey, for the contrast one).
static void make_overlays(const BgMaskStyle *st)
{
    u8 px2[MW * MH_MAX * 4];
    for (int y = 0; y < B.mh; y++) {
        const f32 t = B.mh > 1 ? (f32)y / (f32)(B.mh - 1) : 0.0F;
        f32 c[3];
        for (int k = 0; k < 3; k++) c[k] = lerp(st->top[k], st->bottom[k], t);
        const f32 lum = 0.2126F * c[0] + 0.7152F * c[1] + 0.0722F * c[2];
        for (int x = 0; x < B.mw; x++) {
            const int i = y * B.mw + x;
            const u8 a = (u8)(fminf(B.m[i], 1.0F) * 255.0F + 0.5F);
            for (int k = 0; k < 3; k++) B.px[4 * i + k] = (u8)(c[k] * 255.0F + 0.5F), px2[4 * i + k] = (u8)(lum * 255.0F + 0.5F);
            B.px[4 * i + 3] = px2[4 * i + 3] = a;
        }
    }
    B.grey = image_of(B.grey, px2);
    B.tint = image_of(B.tint, B.px);
}

static void draw_debug(f32 s)
{
    const f32 clip[4] = { -1, 1, 1, -1 }, uv[4] = { 0, 0, 1, 1 };
    const int n = B.mw * B.mh;
    for (int i = 0; i < n; i++) B.px[4 * i] = B.px[4 * i + 1] = B.px[4 * i + 2] = 255, B.px[4 * i + 3] = (u8)(B.m[i] * s * 255.0F + 0.5F);
    B.white = image_of(B.white, B.px);
    const f32 black[4] = { 0, 0, 0, 1 }, white[4] = { 1, 1, 1, 1 };
    if (!B.black) {
        const u8 bk[4] = { 0, 0, 0, 255 };
        RmImage ri = { 1, 1, (u8 *)bk };
        B.black = mesh_image_upload(&ri, true, false);
    }
    mesh_image_draw(B.black, clip, uv, black);
    mesh_image_draw(B.white, clip, uv, white);
}

void bgmask_apply(const BgMaskStyle *st)
{
    f32 s, contrast, tint;
    bool debug;
    if (!prepare(st, &s, &contrast, &tint, &debug)) return;
    if (debug) {
        draw_debug(s);
        return;
    }
    const f32 clip[4] = { -1, 1, 1, -1 }, uv[4] = { 0, 0, 1, 1 };
    make_overlays(st);
    mesh_set_image_over_depth(true);   // the overlays land only on what the backdrop's models drew: the background shows through unchanged
    if (contrast > 0.0F) {
        const f32 tn[4] = { 1, 1, 1, fminf(contrast, 1.0F) * s };
        mesh_image_draw(B.grey, clip, uv, tn);
    }
    if (tint > 0.0F) {
        const f32 tn[4] = { 1, 1, 1, fminf(tint, 1.0F) * s };
        mesh_image_draw(B.tint, clip, uv, tn);
    }
    mesh_set_image_over_depth(false);
}

static struct { f32 contrast, tint, s; bool on, debug; } Q;

bool bgmask_quads_begin(const BgMaskStyle *st)
{
    Q.on = prepare(st, &Q.s, &Q.contrast, &Q.tint, &Q.debug);
    if (Q.on && !Q.debug) make_overlays(st);
    return Q.on && !Q.debug;
}

void bgmask_quads_cover(const Tri2dVert *v, u32 n, f32 alpha)
{
    if (!Q.on || Q.debug || n < 3 || n > 48) return;
    Tri2dVert w[48];
    for (u32 pass = 0; pass < 2; pass++) {
        const f32 amt = pass == 0 ? Q.contrast : Q.tint;
        if (amt <= 0.0F) continue;
        for (u32 i = 0; i < n; i++) {   // (the mask's uv is the screen position)
            w[i] = v[i];
            w[i].u = v[i].x * 0.5F + 0.5F, w[i].v = 0.5F - v[i].y * 0.5F;
            w[i].mul[0] = w[i].mul[1] = w[i].mul[2] = 1.0F, w[i].mul[3] = fminf(amt, 1.0F) * Q.s * alpha;
            w[i].add[0] = w[i].add[1] = w[i].add[2] = w[i].add[3] = 0.0F;
        }
        tri2d_draw(pass == 0 ? B.grey : B.tint, w, n, TRI2D_ALPHA);
    }
}

void bgmask_quads_end(void)
{
    if (Q.on && Q.debug) draw_debug(Q.s);   // $SM_BGMASK_DEBUG: the mask alone, over everything drawn
    Q.on = false;
}

void bgmask_shutdown(void)
{
    if (B.tint) mesh_image_destroy(B.tint);
    if (B.grey) mesh_image_destroy(B.grey);
    if (B.white) mesh_image_destroy(B.white);
    if (B.black) mesh_image_destroy(B.black);
    B.tint = B.grey = B.white = B.black = NULL;
}
