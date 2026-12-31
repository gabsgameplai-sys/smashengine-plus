// ui_render.c — draw-list rasterizer, backend-independent half: the triangle batch, the stroke
// font and the draw-list walk (slosh src/ui_render.c). Render-side; libm allowed.
#include "ui_render.h"

#include "gfx.h"

#include <math.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

// The draw-list batch's shader body, shared by the gl and gpu halves (one source per renderer).
const char *const ui_render_glsl =
    "#ifdef VERTEX\n"
    "layout(location = 0) in vec2 a_pos;\n"
    "layout(location = 1) in vec4 a_col;\n"
    "uniform vec4 u_xform;\n" // xy = scale, zw = offset
    "out vec4 v_col;\n"
    "void main() {\n"
    "    gl_Position = vec4(a_pos * u_xform.xy + u_xform.zw, 0.0, 1.0);\n"
    "    v_col = a_col;\n"
    "}\n"
    "#endif\n"
    "#ifdef FRAGMENT\n"
    "in vec4 v_col;\n"
    "out vec4 o_col;\n"
    "void main() { o_col = v_col; }\n"
    "#endif\n";

#define UI_MAX_VERTS 131072
#define UI_BORDER_T 0.7F

// The backend halves (ui_render_gl.c / ui_render_gpu.c), chosen by the gfx backend.
bool ui_render_backend_init(void)
{
#ifdef SM_GPU
    if (!gfx_backend_is_gl()) return ui_render_gpu_init();
#endif
    return ui_render_gl_init();
}

void ui_render_backend_shutdown(void)
{
#ifdef SM_GPU
    if (!gfx_backend_is_gl()) return ui_render_gpu_shutdown();
#endif
    ui_render_gl_shutdown();
}

void ui_render_set_erase(bool on)
{
#ifdef SM_GPU
    if (!gfx_backend_is_gl()) ui_render_gpu_set_erase(on);
#else
    (void)on;
#endif
}

void ui_render_backend_draw(const UiVert *v, s32 count, const f32 xform[4])
{
#ifdef SM_GPU
    if (!gfx_backend_is_gl()) return ui_render_gpu_draw(v, count, xform);
#endif
    ui_render_gl_draw(v, count, xform);
}

static struct { bool ready; UiVert *cpu; s32 count; UiRenderHooks hooks; UiTextHook text; } s_ui;

void ui_render_set_text_hook(const UiTextHook *h)
{
    if (h) s_ui.text = *h;
    else memset(&s_ui.text, 0, sizeof s_ui.text);
}

f32 ui_text_w_face(u32 face, const char *s, f32 h)
{
    if (face && s_ui.text.width) return s_ui.text.width(s_ui.text.user, face, s, h);
    return uidl_text_w(s, h);
}

void ui_render_set_hooks(const UiRenderHooks *h)
{
    if (h) s_ui.hooks = *h;
    else memset(&s_ui.hooks, 0, sizeof s_ui.hooks);
}

bool ui_render_init(void)
{
    s_ui.cpu = malloc(UI_MAX_VERTS * sizeof *s_ui.cpu);
    if (!s_ui.cpu || !ui_render_backend_init()) {
        ui_render_shutdown();
        return false;
    }
    s_ui.ready = true;
    return true;
}

void ui_render_shutdown(void)
{
    if (s_ui.ready) ui_render_backend_shutdown();
    free(s_ui.cpu);
    s_ui.cpu = NULL;
    s_ui.ready = false;
}

static void tri(f32 x0, f32 y0, f32 x1, f32 y1, f32 x2, f32 y2, u32 c)
{
    if (s_ui.count + 3 > UI_MAX_VERTS) return;
    UiVert *v = &s_ui.cpu[s_ui.count];
    v[0] = (UiVert){ x0, y0, c };
    v[1] = (UiVert){ x1, y1, c };
    v[2] = (UiVert){ x2, y2, c };
    s_ui.count += 3;
}

static void rect(f32 x, f32 y, f32 w, f32 h, u32 c)
{
    tri(x, y, x + w, y, x + w, y + h, c);
    tri(x, y, x + w, y + h, x, y + h, c);
}

// The stroke width a command asks for (arg[0] as float bits, uidl_line_w), else the default.
static f32 stroke_of(const UiCmd *c)
{
    f32 t;
    memcpy(&t, &c->arg[0], sizeof t);
    return t > 0.0F && t < 8.0F ? t : UI_BORDER_T;
}

static void border(f32 x, f32 y, f32 w, f32 h, u32 c, f32 t)
{
    rect(x - t, y - t, w + 2.0F * t, t, c);
    rect(x - t, y + h, w + 2.0F * t, t, c);
    rect(x - t, y, t, h, c);
    rect(x + w, y, t, h, c);
}

// A thin quad along a segment, ends extended by half the thickness so strokes join cleanly.
static void seg(f32 ax, f32 ay, f32 bx, f32 by, f32 t, u32 c)
{
    f32 dx = bx - ax, dy = by - ay, len = sqrtf(dx * dx + dy * dy), ht = t * 0.5F, ux = 1.0F, uy = 0.0F;
    if (len >= 1e-6F) { ux = dx / len; uy = dy / len; }
    ax -= ux * ht; ay -= uy * ht;
    bx += ux * ht; by += uy * ht;
    f32 px = -uy * ht, py = ux * ht;
    tri(ax + px, ay + py, bx + px, by + py, bx - px, by - py, c);
    tri(ax + px, ay + py, bx - px, by - py, ax - px, ay - py, c);
}

// A turned, gradient or feathered quad (UI_CMD_QUAD): corners about the centre, clockwise on screen (+y down).
static f32 arg_f(u32 a)
{
    f32 f;
    memcpy(&f, &a, sizeof f);
    return f;
}
static void tric(f32 x0, f32 y0, u32 c0, f32 x1, f32 y1, u32 c1, f32 x2, f32 y2, u32 c2)
{
    if (s_ui.count + 3 > UI_MAX_VERTS) return;
    UiVert *v = &s_ui.cpu[s_ui.count];
    v[0] = (UiVert){ x0, y0, c0 }, v[1] = (UiVert){ x1, y1, c1 }, v[2] = (UiVert){ x2, y2, c2 };
    s_ui.count += 3;
}
static u32 with_alpha(u32 c, f32 k) { return (c & 0x00FFFFFFu) | (u32)((f32)(c >> 24) * k) << 24; }
static void quad(const UiCmd *c)
{
    const f32 deg = arg_f(c->arg[0]), r = deg * 0.017453292519943295F, cs = cosf(r), sn = sinf(r), hw = c->w * 0.5F, hh = c->h * 0.5F;
    if (c->arg[2] & UI_QUADF_FEATHER) {
        const f32 fw = arg_f(c->arg[1]);
        if (fw > 0.0F) {   // the ring: inner corner i, outer corner o (the rect grown by fw), the edge's trapezoid each
            const f32 ix[4] = { -hw, hw, hw, -hw }, iy[4] = { -hh, -hh, hh, hh };
            const f32 ox[4] = { -hw - fw, hw + fw, hw + fw, -hw - fw }, oy[4] = { -hh - fw, -hh - fw, hh + fw, hh + fw };
            const u32 clear = with_alpha(c->rgba, 0.0F);
            for (int i = 0; i < 4; i++) {
                const int j = (i + 1) & 3;
                const f32 ax = c->x + ix[i] * cs - iy[i] * sn, ay = c->y + ix[i] * sn + iy[i] * cs;
                const f32 bx = c->x + ix[j] * cs - iy[j] * sn, by = c->y + ix[j] * sn + iy[j] * cs;
                const f32 px = c->x + ox[i] * cs - oy[i] * sn, py = c->y + ox[i] * sn + oy[i] * cs;
                const f32 qx = c->x + ox[j] * cs - oy[j] * sn, qy = c->y + ox[j] * sn + oy[j] * cs;
                tric(ax, ay, c->rgba, bx, by, c->rgba, qx, qy, clear);
                tric(ax, ay, c->rgba, qx, qy, clear, px, py, clear);
            }
        }
    }
    const u32 top = c->rgba, bot = (c->arg[2] & UI_QUADF_GRAD) ? c->arg[1] : c->rgba;
    const f32 x[4] = { -hw, hw, hw, -hw }, y[4] = { -hh, -hh, hh, hh };
    f32 wx[4], wy[4];
    for (int i = 0; i < 4; i++) wx[i] = c->x + x[i] * cs - y[i] * sn, wy[i] = c->y + x[i] * sn + y[i] * cs;
    if (s_ui.count + 6 > UI_MAX_VERTS) return;
    UiVert *v = &s_ui.cpu[s_ui.count];
    v[0] = (UiVert){ wx[0], wy[0], top }, v[1] = (UiVert){ wx[1], wy[1], top }, v[2] = (UiVert){ wx[2], wy[2], bot };
    v[3] = (UiVert){ wx[0], wy[0], top }, v[4] = (UiVert){ wx[2], wy[2], bot }, v[5] = (UiVert){ wx[3], wy[3], bot };
    s_ui.count += 6;
}


// --- layers: strokes and fills drawn as ONE shape (UiCmd.id != 0 on consecutive UI_CMD_LINE / RECT / TRI commands of one colour) ---
// The icons (the controllers, the games' media) are many overlapping strokes. Drawn one by one with a translucent colour they
// double-blend where they cross (dots at the joints), and drawn as plain triangles their edges alias. A layer is rasterized once
// into a 16-sample-per-pixel coverage mask at the target's own resolution, the samples OR-ed together (the union of the strokes),
// then emitted as runs of equal coverage, each at colour alpha * coverage: opaque where it is covered, one fade for the whole icon.
#define LAYER_MAXPX (1 << 22)   // (4 Mpx, an 8 MB mask: a 12 cm disc on the games page at 5120 x 2880 is past 1 Mpx and fell back to beaded strokes)
#define LAYER_SS 16
#define LAYER_MAXRUNS 4096   // a row's most runs kept open for growing down (more: drawn a row at a time)
static u16 s_layer_mask[LAYER_MAXPX];

// $SM_UI_LAYERS=0 (development): draw layers as plain per-stroke triangles, as before, to compare.
static bool layers_on(void)
{
    static s32 v = -1;
    if (v < 0) v = getenv("SM_UI_LAYERS") && getenv("SM_UI_LAYERS")[0] == '0' ? 0 : 1;
    return v == 1;
}

static bool layer_member(const UiCmd *c, u32 id, u32 rgba)
{
    return c->id == id && c->rgba == rgba && (c->kind == UI_CMD_LINE || c->kind == UI_CMD_RECT || (c->kind == UI_CMD_TRI && !c->arg[2]));
}

static void layer_bounds(const UiCmd *c, f32 *x0, f32 *y0, f32 *x1, f32 *y1)
{
    if (c->kind == UI_CMD_RECT) { *x0 = c->x, *y0 = c->y, *x1 = c->x + c->w, *y1 = c->y + c->h; return; }
    if (c->kind == UI_CMD_LINE) {
        const f32 h = stroke_of(c) * 0.75F;   // (a corner of the extended rectangle is at most sqrt(2)/2 of the width away from the end)
        *x0 = fminf(c->x, c->w) - h, *x1 = fmaxf(c->x, c->w) + h, *y0 = fminf(c->y, c->h) - h, *y1 = fmaxf(c->y, c->h) + h;
        return;
    }
    const f32 tx = arg_f(c->arg[0]), ty = arg_f(c->arg[1]);
    *x0 = fminf(c->x, fminf(c->w, tx)), *x1 = fmaxf(c->x, fmaxf(c->w, tx)), *y0 = fminf(c->y, fminf(c->h, ty)), *y1 = fmaxf(c->y, fmaxf(c->h, ty));
}

// A layer's mask rect in pixels from its commands' bounds (x0..x1, y0..y1 in UI units): px0, py0 and the size W x H, clamped to the target.
static void layer_px(f32 bx0, f32 by0, f32 bx1, f32 by1, f32 ux0, f32 uy0, f32 s, u32 fb_w, u32 fb_h, s32 *opx0, s32 *opy0, s32 *W, s32 *H)
{
    s32 px0 = (s32)floorf((bx0 - ux0) * s) - 1, py0 = (s32)floorf((by0 - uy0) * s) - 1;
    s32 px1 = (s32)ceilf((bx1 - ux0) * s) + 1, py1 = (s32)ceilf((by1 - uy0) * s) + 1;
    if (px0 < 0) px0 = 0;
    if (py0 < 0) py0 = 0;
    if (px1 > (s32)fb_w) px1 = (s32)fb_w;
    if (py1 > (s32)fb_h) py1 = (s32)fb_h;
    *opx0 = px0, *opy0 = py0, *W = px1 - px0, *H = py1 - py0;
}

// Commands [i, j) of one layer that won't fit the mask whole: the first k > i from which the rest [k, j) does (layer_emit takes it), or j
// (none does: all drawn plainly). Each suffix's bounds once, from the end, instead of layer_emit trying every suffix in turn (quadratic: a
// big icon of a few thousand strokes was most of the games page's frame).
static s32 layer_fit_from(const UiCmd *cmd, s32 i, s32 j, f32 ux0, f32 uy0, f32 s, u32 fb_w, u32 fb_h)
{
    f32 bx0 = 1e9F, by0 = 1e9F, bx1 = -1e9F, by1 = -1e9F;
    s32 from = j;
    for (s32 k = j - 1; k > i; k--) {
        f32 a, b, c, d;
        layer_bounds(&cmd[k], &a, &b, &c, &d);
        bx0 = fminf(bx0, a), by0 = fminf(by0, b), bx1 = fmaxf(bx1, c), by1 = fmaxf(by1, d);
        s32 px0, py0, W, H;
        layer_px(bx0, by0, bx1, by1, ux0, uy0, s, fb_w, fb_h, &px0, &py0, &W, &H);
        if (W <= 0 || H <= 0 || (s64)W * H <= LAYER_MAXPX) from = k;   // (the bounds only grow toward i: once one doesn't fit, none before it does)
        else break;
    }
    return from;
}

// Rasterize and emit commands [i, j) of one layer; false when it does not fit the mask (the caller draws them plainly).
static bool layer_emit(const UiCmd *cmd, s32 i, s32 j, f32 ux0, f32 uy0, f32 s, u32 fb_w, u32 fb_h)
{
    f32 bx0 = 1e9F, by0 = 1e9F, bx1 = -1e9F, by1 = -1e9F;
    for (s32 k = i; k < j; k++) {
        f32 a, b, c, d;
        layer_bounds(&cmd[k], &a, &b, &c, &d);
        bx0 = fminf(bx0, a), by0 = fminf(by0, b), bx1 = fmaxf(bx1, c), by1 = fmaxf(by1, d);
    }
    s32 px0, py0, W, H;
    layer_px(bx0, by0, bx1, by1, ux0, uy0, s, fb_w, fb_h, &px0, &py0, &W, &H);
    if (W <= 0 || H <= 0) return true;   // (off screen)
    if ((s64)W * H > LAYER_MAXPX) return false;
    memset(s_layer_mask, 0, (size_t)W * (size_t)H * sizeof s_layer_mask[0]);
    f32 sxo[LAYER_SS], syo[LAYER_SS];
    for (s32 k = 0; k < LAYER_SS; k++) sxo[k] = ((f32)((k * 5) % LAYER_SS) + 0.5F) / (f32)LAYER_SS, syo[k] = ((f32)k + 0.5F) / (f32)LAYER_SS;
    const f32 inv = 1.0F / s;
    for (s32 k = i; k < j; k++) {
        const UiCmd *c = &cmd[k];
        f32 a, b, cc, d;
        layer_bounds(c, &a, &b, &cc, &d);
        s32 mx0 = (s32)floorf((a - ux0) * s) - px0, my0 = (s32)floorf((b - uy0) * s) - py0;
        s32 mx1 = (s32)ceilf((cc - ux0) * s) - px0, my1 = (s32)ceilf((d - uy0) * s) - py0;
        if (mx0 < 0) mx0 = 0;
        if (my0 < 0) my0 = 0;
        if (mx1 > W) mx1 = W;
        if (my1 > H) my1 = H;
        f32 ax = c->x, ay = c->y, ex = c->w, ey = c->h, ht = 0.0F, ux = 1.0F, uy = 0.0F, len = 0.0F, tx = 0.0F, ty = 0.0F, area = 0.0F;
        if (c->kind == UI_CMD_LINE) {
            ht = stroke_of(c) * 0.5F;
            len = sqrtf((ex - ax) * (ex - ax) + (ey - ay) * (ey - ay));
            if (len >= 1e-6F) ux = (ex - ax) / len, uy = (ey - ay) / len;
        } else if (c->kind == UI_CMD_TRI) {
            tx = arg_f(c->arg[0]), ty = arg_f(c->arg[1]);
            area = (ex - ax) * (ty - ay) - (ey - ay) * (tx - ax);
            if (area == 0.0F) continue;
        }
        for (s32 y = my0; y < my1; y++) {
            for (s32 x = mx0; x < mx1; x++) {
                const f32 fx = ux0 + (f32)(px0 + x) * inv, fy = uy0 + (f32)(py0 + y) * inv;
                if (c->kind == UI_CMD_LINE) {   // (skip a pixel whose centre is plainly outside the stroke)
                    const f32 qx = fx + 0.5F * inv - ax, qy = fy + 0.5F * inv - ay, al = qx * ux + qy * uy, pe = qx * -uy + qy * ux;
                    if (al < -ht - 1.5F * inv || al > len + ht + 1.5F * inv || fabsf(pe) > ht + 1.5F * inv) continue;
                }
                u16 m = 0;
                for (s32 q = 0; q < LAYER_SS; q++) {
                    const f32 sx = fx + sxo[q] * inv, sy = fy + syo[q] * inv;
                    bool in;
                    if (c->kind == UI_CMD_RECT) in = sx >= c->x && sx < c->x + c->w && sy >= c->y && sy < c->y + c->h;
                    else if (c->kind == UI_CMD_LINE) {
                        const f32 qx = sx - ax, qy = sy - ay, al = qx * ux + qy * uy, pe = -qx * uy + qy * ux;
                        in = al >= -ht && al <= len + ht && fabsf(pe) <= ht;
                    } else {
                        const f32 e0 = (ex - ax) * (sy - ay) - (ey - ay) * (sx - ax), e1 = (tx - ex) * (sy - ey) - (ty - ey) * (sx - ex),
                                  e2 = (ax - tx) * (sy - ty) - (ay - ty) * (sx - tx);
                        in = area > 0.0F ? (e0 >= 0.0F && e1 >= 0.0F && e2 >= 0.0F) : (e0 <= 0.0F && e1 <= 0.0F && e2 <= 0.0F);
                    }
                    if (in) m |= (u16)(1u << q);
                }
                s_layer_mask[(size_t)y * (size_t)W + (size_t)x] |= m;
            }
        }
    }
    // runs of equal alpha along a row, and a run the row below repeats exactly (same span, same alpha) grows down instead of starting
    // another rect: the vertex stream a frame of icons writes stays small (each rect is six vertices; the per-row runs doubled the shell's)
    const u32 base = cmd[i].rgba, a0 = base >> 24;
    static struct LayerRun { s32 x, e, y; u32 al; } s_run[2][LAYER_MAXRUNS];
    s32 nopen = 0;
    struct LayerRun *open = s_run[0], *next = s_run[1];
    for (s32 y = 0; y <= H; y++) {
        s32 nn = 0, k = 0, x = 0;
        while (y < H && x < W) {
            const u16 *row = &s_layer_mask[(size_t)y * (size_t)W];
            const u32 al = (a0 * (u32)__builtin_popcount(row[x]) + LAYER_SS / 2) / LAYER_SS;
            s32 e = x + 1;
            while (e < W && (a0 * (u32)__builtin_popcount(row[e]) + LAYER_SS / 2) / LAYER_SS == al) e++;
            if (al) {
                while (k < nopen && open[k].x < x) {   // (open runs this row does not continue: drawn now)
                    const struct LayerRun *r = &open[k++];
                    rect(ux0 + (f32)(px0 + r->x) * inv, uy0 + (f32)(py0 + r->y) * inv, (f32)(r->e - r->x) * inv, (f32)(y - r->y) * inv, (base & 0x00FFFFFFu) | (r->al << 24));
                }
                s32 y0 = y;
                if (k < nopen && open[k].x == x && open[k].e == e && open[k].al == al) y0 = open[k++].y;   // (the same run as the row above: it grows)
                if (nn < LAYER_MAXRUNS) next[nn++] = (struct LayerRun){ x, e, y0, al };
                else rect(ux0 + (f32)(px0 + x) * inv, uy0 + (f32)(py0 + y) * inv, (f32)(e - x) * inv, inv, (base & 0x00FFFFFFu) | (al << 24));
            }
            x = e;
        }
        for (; k < nopen; k++) {
            const struct LayerRun *r = &open[k];
            rect(ux0 + (f32)(px0 + r->x) * inv, uy0 + (f32)(py0 + r->y) * inv, (f32)(r->e - r->x) * inv, (f32)(y - r->y) * inv, (base & 0x00FFFFFFu) | (r->al << 24));
        }
        struct LayerRun *t = open;
        open = next, next = t, nopen = nn;
    }
    return true;
}

// The emitted runs of the layers drawn lately, kept by their commands (every byte that shapes them: kind, geometry, colour, id, args)
// and the target: a layer drawn again unchanged next frame (the shell's icons, still most of the time) copies its vertices instead of
// rasterizing its mask again. The same vertices either way, so the pixels are the same.
#define LAYER_CACHE_N 96
#define LAYER_CACHE_BYTES (8u << 20)
#define LAYER_KEY_BYTES offsetof(UiCmd, text)   // (text: not read for a layer's strokes)
typedef struct LayerCached { u64 h; s32 ncmd, nv; f32 ux0, uy0, s; u32 fb_w, fb_h, used; u8 *key; UiVert *v; } LayerCached;
static LayerCached s_lc[LAYER_CACHE_N];
static size_t s_lc_bytes;
static u32 s_lc_clock;

static bool layer_emit_cached(const UiCmd *cmd, s32 i, s32 j, f32 ux0, f32 uy0, f32 s, u32 fb_w, u32 fb_h)
{
    u64 h = 1469598103934665603ull ^ (u64)(j - i);
    for (s32 k = i; k < j; k++) {
        const u32 *w = (const u32 *)(const void *)&cmd[k];
        for (size_t q = 0; q < LAYER_KEY_BYTES / 4; q++) h = (h ^ w[q]) * 1099511628211ull;
    }
    const s32 n = j - i;
    LayerCached *lru = &s_lc[0];
    s_lc_clock++;
    for (s32 e = 0; e < LAYER_CACHE_N; e++) {
        LayerCached *c = &s_lc[e];
        if (c->key && c->h == h && c->ncmd == n && c->ux0 == ux0 && c->uy0 == uy0 && c->s == s && c->fb_w == fb_w && c->fb_h == fb_h) {
            bool same = true;
            for (s32 k = 0; k < n && same; k++) same = !memcmp(c->key + (size_t)k * LAYER_KEY_BYTES, &cmd[i + k], LAYER_KEY_BYTES);
            if (same && s_ui.count + c->nv <= UI_MAX_VERTS) {
                memcpy(&s_ui.cpu[s_ui.count], c->v, (size_t)c->nv * sizeof *c->v);
                s_ui.count += c->nv;
                c->used = s_lc_clock;
                return true;
            }
        }
        if (!lru->key) continue;
        if (!c->key || c->used < lru->used) lru = c;
    }
    const s32 start = s_ui.count;
    if (!layer_emit(cmd, i, j, ux0, uy0, s, fb_w, fb_h)) return false;
    const s32 nv = s_ui.count - start;
    const size_t bytes = (size_t)n * LAYER_KEY_BYTES + (size_t)nv * sizeof(UiVert);
    if (s_ui.count + 6 > UI_MAX_VERTS || bytes > LAYER_CACHE_BYTES / 4) return true;   // (a run may have been dropped at the end of the buffer; or too big to keep)
    while (s_lc_bytes + bytes > LAYER_CACHE_BYTES) {   // (room: the least recently drawn go first)
        LayerCached *old = NULL;
        for (s32 e = 0; e < LAYER_CACHE_N; e++)
            if (s_lc[e].key && (!old || s_lc[e].used < old->used)) old = &s_lc[e];
        if (!old) break;
        s_lc_bytes -= (size_t)old->ncmd * LAYER_KEY_BYTES + (size_t)old->nv * sizeof(UiVert);
        free(old->key);
        *old = (LayerCached){ 0 };
        if (!lru->key || old == lru) lru = old;
    }
    if (lru->key) {
        s_lc_bytes -= (size_t)lru->ncmd * LAYER_KEY_BYTES + (size_t)lru->nv * sizeof(UiVert);
        free(lru->key);
        *lru = (LayerCached){ 0 };
    }
    u8 *mem = malloc(bytes);
    if (!mem) return true;
    for (s32 k = 0; k < n; k++) memcpy(mem + (size_t)k * LAYER_KEY_BYTES, &cmd[i + k], LAYER_KEY_BYTES);
    UiVert *v = (UiVert *)(void *)(mem + (size_t)n * LAYER_KEY_BYTES);
    memcpy(v, &s_ui.cpu[start], (size_t)nv * sizeof *v);
    *lru = (LayerCached){ h, n, nv, ux0, uy0, s, fb_w, fb_h, s_lc_clock, mem, v };
    s_lc_bytes += bytes;
    return true;
}

// Stroke font on a 4x6 grid (+y down); each glyph is 4-digit segments "x0y0x1y1".
static const char *glyph(char c)
{
    if (c >= 'a' && c <= 'z') c = (char)(c - 32);
    switch (c) {
    case 'A': return "062020461434";
    case 'B': return "0006003030414142423333033344444545363606";
    case 'C': return "400000060646";
    case 'D': return "000600303042424444363606";
    case 'E': return "4000000606460333";
    case 'F': return "400000060333";
    case 'G': return "40000006064646434323";
    case 'H': return "000640460343";
    case 'I': return "103020261636";
    case 'J': return "4045453636161605";
    case 'K': return "000640030346";
    case 'L': return "00060646";
    case 'M': return "0600002323404046";
    case 'N': return "060000464640";
    case 'O': return "0040404646060600";
    case 'P': return "0600004040434303";
    case 'Q': return "00404046460606002446";
    case 'R': return "06000040404343032346";
    case 'S': return "40000003034343464606";
    case 'T': return "00402026";
    case 'U': return "000606464640";
    case 'V': return "00262640";
    case 'W': return "0016162323363640";
    case 'X': return "00464006";
    case 'Y': return "002340232326";
    case 'Z': return "004040060646";
    case '0': return "0040000640460646";
    case '1': return "202611201636";
    case '2': return "00404043430303060646";
    case '3': return "00404043034343460646";
    case '4': return "000303434046";
    case '5': return "40000003034343460646";
    case '6': return "40000006064646434303";
    case '7': return "00404026";
    case '8': return "00400006404606460343";
    case '9': return "00400003034340460646";
    case '-': return "1333";
    case '+': return "13332125";
    case '.': return "2526";
    case '_': return "0646";
    case ':': return "21222425";
    case '/': return "0640";
    case '[': return "301010161636";
    case ']': return "103030363616";
    case '=': return "02420444";
    case '%': return "064000101011110101003545454646363635";
    case '(': return "201111151526";
    case ')': return "203131353526";
    case ',': return "25262617";
    case '!': return "20242526";
    case '?': return "00404043432323242526";
    case '\'': return "2021";
    case '"': return "10113031";
    case '&': return "4602021010212104040606262643";
    case '#': return "1016303602420444";
    case '<': return "41030345";
    case '>': return "01434305";
    case '*': return "212502440442";
    case '|': return "2026";
    default: return "";
    }
}

// `deg`: clockwise on screen about (x, y) (UI_TEXTF_ROT; 0 for the level text every other surface draws); `sx`: the horizontal
// squeeze (UI_TEXTF_SX; 1 none).
static void text(f32 x, f32 y, f32 h, u32 c, const char *s, f32 deg, f32 sx)
{
    f32 sc = h * (1.0F / 6.0F), t = h * 0.14F, adv = h * UI_TEXT_ADVANCE * sx, ox = 0.0F;
    const f32 cs = deg != 0.0F ? cosf(deg * 0.017453292519943295F) : 1.0F, sn = deg != 0.0F ? sinf(deg * 0.017453292519943295F) : 0.0F;
    if (t < 0.35F) t = 0.35F;
#define TX(lx, ly) (x + (lx) * cs - (ly) * sn)
#define TY(lx, ly) (y + (lx) * sn + (ly) * cs)
    for (int i = 0; s[i]; i++) {
        const char *g = glyph(s[i]);
        for (int k = 0; g[k] && g[k + 1] && g[k + 2] && g[k + 3]; k += 4) {
            const f32 x0 = ox + (f32)(g[k] - '0') * sc * sx, y0 = (f32)(g[k + 1] - '0') * sc, x1 = ox + (f32)(g[k + 2] - '0') * sc * sx,
                      y1 = (f32)(g[k + 3] - '0') * sc;
            seg(TX(x0, y0), TY(x0, y0), TX(x1, y1), TY(x1, y1), t, c);
        }
        ox += adv;
    }
#undef TX
#undef TY
}

void ui_render_visible(u32 fb_w, u32 fb_h, f32 *x0, f32 *y0, f32 *x1, f32 *y1)
{
    f32 hx = UI_SPACE_W * 0.5F, hy = UI_SPACE_H * 0.5F, aspect = fb_h ? (f32)fb_w / (f32)fb_h : hx / hy;
    if (hx / hy > aspect) hy = hx / aspect;
    else hx = hy * aspect;
    *x0 = UI_SPACE_W * 0.5F - hx;
    *x1 = UI_SPACE_W * 0.5F + hx;
    *y0 = UI_SPACE_H * 0.5F - hy;
    *y1 = UI_SPACE_H * 0.5F + hy;
}

void ui_render_draw(const UiDrawList *dl, u32 fb_w, u32 fb_h)
{
    if (!s_ui.ready || !dl || !dl->count) return;
    // UI -> clip: clip = pos * scale + offset, with the y flip (UI +y is down).
    f32 x0, y0, x1, y1;
    ui_render_visible(fb_w, fb_h, &x0, &y0, &x1, &y1);
    f32 hx = (x1 - x0) * 0.5F, hy = (y1 - y0) * 0.5F;
    const f32 xform[4] = { 1.0F / hx, -1.0F / hy, -(UI_SPACE_W * 0.5F) / hx, (UI_SPACE_H * 0.5F) / hy };
    s_ui.count = 0;
    bool pend = false;   // face text queued in the hook, to be drawn before anything else
    s32 plain_to = -1;   // commands of a layer too big for the mask, drawn plainly up to here (the rest of it fits: layer_fit_from)
    for (s32 i = 0; i < dl->count; i++) {
        const UiCmd *c = &dl->cmd[i];
        const bool ft = c->kind == UI_CMD_TEXT && c->arg[0] && s_ui.text.text && s_ui.text.flush;
        if (pend && !ft) s_ui.text.flush(s_ui.text.user, fb_w, fb_h), pend = false;
        if (ft) {
            if (s_ui.count) ui_render_backend_draw(s_ui.cpu, s_ui.count, xform);
            s_ui.count = 0;
            s_ui.text.text(s_ui.text.user, c, xform, fb_w, fb_h);
            pend = true;
            continue;
        }
        if (i >= plain_to && c->id && layer_member(c, c->id, c->rgba) && fb_w && fb_h && layers_on()) {   // (a layer: strokes drawn as one shape, anti-aliased)
            s32 j = i + 1;
            while (j < dl->count && layer_member(&dl->cmd[j], c->id, c->rgba)) j++;
            const f32 sc = (f32)fb_w / (x1 - x0);
            if (layer_emit_cached(dl->cmd, i, j, x0, y0, sc, fb_w, fb_h)) { i = j - 1; continue; }
            plain_to = layer_fit_from(dl->cmd, i, j, x0, y0, sc, fb_w, fb_h);   // (this one and those up to plain_to plainly; the rest as one layer)
        }
        switch (c->kind) {
        case UI_CMD_RECT: rect(c->x, c->y, c->w, c->h, c->rgba); break;
        case UI_CMD_BORDER: border(c->x, c->y, c->w, c->h, c->rgba, stroke_of(c)); break;
        case UI_CMD_LINE: seg(c->x, c->y, c->w, c->h, stroke_of(c), c->rgba); break;
        case UI_CMD_TEXT: text(c->x, c->y, c->h, c->rgba, c->text, (c->arg[2] & UI_TEXTF_ROT) ? (f32)(s32)c->arg[1] * 0.1F : 0.0F, uidl_text_sx(c)); break;
        case UI_CMD_QUAD: quad(c); break;
        case UI_CMD_TRI: tric(c->x, c->y, c->rgba, c->w, c->h, c->arg[2] ? c->arg[2] : c->rgba, arg_f(c->arg[0]), arg_f(c->arg[1]), c->arg[2] ? c->arg[2] : c->rgba); break;
        case UI_CMD_IMAGE:
        case UI_CMD_MODEL:
        case UI_CMD_PORTRAIT:
            if (!(c->kind == UI_CMD_IMAGE ? (void *)s_ui.hooks.image : c->kind == UI_CMD_MODEL ? (void *)s_ui.hooks.model : (void *)s_ui.hooks.portrait)) {
                // (gpu backend, phase 2a: these are drawn by the mesh renderer through the app's hooks, not ported yet)
                static bool logged[3];
                const int k = c->kind == UI_CMD_IMAGE ? 0 : c->kind == UI_CMD_MODEL ? 1 : 2;
                if (!gfx_backend_is_gl() && !logged[k]) {
                    logged[k] = true;
                    SDL_Log("gpu backend: draw-list %s commands are skipped (their hook is the mesh renderer's, not ported yet)",
                            k == 0 ? "image" : k == 1 ? "model" : "portrait");
                }
                break;
            }
            if (s_ui.count) ui_render_backend_draw(s_ui.cpu, s_ui.count, xform);
            s_ui.count = 0;
            if (c->kind == UI_CMD_IMAGE) s_ui.hooks.image(s_ui.hooks.user, c, xform);
            else if (c->kind == UI_CMD_MODEL) s_ui.hooks.model(s_ui.hooks.user, c, xform, fb_w, fb_h);
            else s_ui.hooks.portrait(s_ui.hooks.user, c, xform);
            break;
        default: break;
        }
    }
    if (pend) s_ui.text.flush(s_ui.text.user, fb_w, fb_h);
    if (s_ui.count) ui_render_backend_draw(s_ui.cpu, s_ui.count, xform);
}
