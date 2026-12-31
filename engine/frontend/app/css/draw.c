// draw.c — the character select view's pixel-space triangles, portraits and text (css_int.h; ported
// from the former cssmock mockup), over engine/render's UI rasterizer.
//
// Triangles go straight to ui_render_backend_draw with a pixel transform; portraits through their own
// compositing shader; text through text.c (or, without the fonts, a UI draw list in the stroke font).
// dr_flush draws the triangles collected so far, then the portraits, then the text, so a layer's
// labels sit on its shapes.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gfx_gl.h"
#include "gpuprof.h"
#include "css_int.h"
#include "ui_render.h"
#include "draw_gpu.h"
#ifdef SM_GPU
#include "cssgpu.h"
#endif

#define DR_MAXV (1 << 19)
#define DR_CHUNK 131070   // ui_render_gl's buffer, in whole triangles

static UiVert s_v[DR_MAXV];
static s32 s_nv;
#define DR_MAXO (1 << 17)   // (the glass, the names' backing bands)
static UiVert s_o[DR_MAXO];   // over the portraits (dr_tri_over)
static s32 s_no;
static UiDrawList s_text;
static f32 s_W, s_H;

void dr_init(void)
{
    tx_init();
#ifdef SM_GPU
    if (!gfx_backend_is_gl()) dg_init();   // (the portrait pipelines now, not at the first portrait of a frame)
#endif
}

void dr_font(s32 face) { tx_font(face); }
void dr_font_look(s32 face) { tx_face(face); }
void dr_text_blend(s32 mode) { tx_blend(mode); }

void dr_text_rot(f32 x, f32 y, f32 h, u32 c, const char *s, f32 ang)
{
    if (tx_ready()) tx_text_rot(x, y, h, c, s, ang);
    else dr_text(x, y, h, c, s);
}

f32 dr_text_w(f32 h, const char *s) { return tx_ready() ? tx_width(h, s) : (f32)strlen(s) * h * UI_TEXT_ADVANCE; }

void dr_begin(f32 W, f32 H)
{
    s_W = W, s_H = H, s_nv = 0, s_no = 0, s_text.count = 0;
}

// The blend batch (dr_blend_begin): its triangles, kept apart from s_v until dr_blend_end.
#define DR_MAXB (1 << 16)
static UiVert s_b[DR_MAXB];
static s32 s_nb, s_bmode;   // s_bmode 0: no batch open

static inline void vtx(f32 x, f32 y, u32 c)
{
    if (s_bmode) {
        if (s_nb < DR_MAXB) s_b[s_nb++] = (UiVert){ x, y, c };
    } else if (s_nv < DR_MAXV) s_v[s_nv++] = (UiVert){ x, y, c };
}

void dr_tri(f32 x0, f32 y0, f32 x1, f32 y1, f32 x2, f32 y2, u32 c)
{
    if (s_bmode ? s_nb + 3 > DR_MAXB : s_nv + 3 > DR_MAXV) return;
    vtx(x0, y0, c), vtx(x1, y1, c), vtx(x2, y2, c);
}

void dr_tri3(f32 x0, f32 y0, u32 c0, f32 x1, f32 y1, u32 c1, f32 x2, f32 y2, u32 c2)
{
    if (s_bmode ? s_nb + 3 > DR_MAXB : s_nv + 3 > DR_MAXV) return;
    vtx(x0, y0, c0), vtx(x1, y1, c1), vtx(x2, y2, c2);
}

void dr_tri_over(f32 x0, f32 y0, u32 c0, f32 x1, f32 y1, u32 c1, f32 x2, f32 y2, u32 c2)
{
    if (s_no + 3 > DR_MAXO) return;
    s_o[s_no++] = (UiVert){ x0, y0, c0 }, s_o[s_no++] = (UiVert){ x1, y1, c1 }, s_o[s_no++] = (UiVert){ x2, y2, c2 };
}

void dr_poly(const f32 *xy, s32 n, u32 c)
{
    for (s32 i = 1; i + 1 < n; i++) dr_tri(xy[0], xy[1], xy[2 * i], xy[2 * i + 1], xy[2 * i + 2], xy[2 * i + 3], c);
}

// The outline's fade (dr_outline_fade): over each outline's own height, transparent from its top down to s_ofade of the way,
// then a linear ramp to its colour at the bottom; 0 none. The polygon is cut along its edges first so the ramp is exact.
static f32 s_ofade;
void dr_outline_fade(f32 cut) { s_ofade = cut < 0.0F ? 0.0F : cut > 0.95F ? 0.95F : cut; }

static u32 alpha_k(u32 c, f32 k) { return (c & 0x00FFFFFFu) | (u32)((f32)(c >> 24) * (k < 0.0F ? 0.0F : k > 1.0F ? 1.0F : k) + 0.5F) << 24; }

void dr_outline(const f32 *xy, s32 n, f32 t, u32 c)
{
    static f32 in[2 * 256], out[2 * 256], fine[2 * 256];
    if (n < 2 || n > 256) return;
    f32 fy0 = 0.0F, fk = 0.0F;
    if (s_ofade > 0.0F && 2 * n <= 256) {   // (each edge cut where it crosses the ramp's top: the alpha is linear in y on either side)
        f32 y0 = 1e30F, y1 = -1e30F;
        for (s32 i = 0; i < n; i++) y0 = xy[2 * i + 1] < y0 ? xy[2 * i + 1] : y0, y1 = xy[2 * i + 1] > y1 ? xy[2 * i + 1] : y1;
        if (y1 - y0 > 1e-3F) {
            fy0 = y0 + s_ofade * (y1 - y0), fk = 1.0F / ((1.0F - s_ofade) * (y1 - y0));
            s32 m = 0;
            for (s32 i = 0; i < n; i++) {
                const s32 j = (i + 1) % n;
                const f32 ax = xy[2 * i], ay = xy[2 * i + 1], bx = xy[2 * j], by = xy[2 * j + 1];
                fine[2 * m] = ax, fine[2 * m + 1] = ay, m++;
                if ((ay - fy0) * (by - fy0) < 0.0F) {
                    const f32 u = (fy0 - ay) / (by - ay);
                    fine[2 * m] = ax + (bx - ax) * u, fine[2 * m + 1] = fy0, m++;
                }
            }
            xy = fine, n = m;
        }
    }
    const f32 h = t * 0.5F;
    for (s32 i = 0; i < n; i++) {
        s32 a = (i + n - 1) % n, b = (i + 1) % n;
        f32 e0x = xy[2 * i] - xy[2 * a], e0y = xy[2 * i + 1] - xy[2 * a + 1];
        f32 e1x = xy[2 * b] - xy[2 * i], e1y = xy[2 * b + 1] - xy[2 * i + 1];
        f32 l0 = sqrtf(e0x * e0x + e0y * e0y), l1 = sqrtf(e1x * e1x + e1y * e1y);
        if (l0 < 1e-5F) e0x = e1x, e0y = e1y, l0 = l1;
        if (l1 < 1e-5F) e1x = e0x, e1y = e0y, l1 = l0;
        if (l0 < 1e-5F) l0 = l1 = 1.0F;
        f32 n0x = -e0y / l0, n0y = e0x / l0, n1x = -e1y / l1, n1y = e1x / l1;
        f32 mx = n0x + n1x, my = n0y + n1y, ml = sqrtf(mx * mx + my * my);
        if (ml < 1e-4F) mx = n1x, my = n1y;
        else mx /= ml, my /= ml;
        f32 d = mx * n1x + my * n1y;
        if (d < 0.35F) d = 0.35F;   // cap the miter at sharp corners
        f32 L = h / d;
        out[2 * i] = xy[2 * i] + mx * L, out[2 * i + 1] = xy[2 * i + 1] + my * L;
        in[2 * i] = xy[2 * i] - mx * L, in[2 * i + 1] = xy[2 * i + 1] - my * L;
    }
    if (fk > 0.0F) {   // the fade: each corner's colour by its height (vtx: a colour per vertex)
        for (s32 i = 0; i < n; i++) {
            s32 j = (i + 1) % n;
            if (s_nv + 6 > DR_MAXV) return;
            const u32 ci = alpha_k(c, (xy[2 * i + 1] - fy0) * fk), cj = alpha_k(c, (xy[2 * j + 1] - fy0) * fk);
            if (!(ci >> 24) && !(cj >> 24)) continue;
            vtx(out[2 * i], out[2 * i + 1], ci), vtx(out[2 * j], out[2 * j + 1], cj), vtx(in[2 * j], in[2 * j + 1], cj);
            vtx(out[2 * i], out[2 * i + 1], ci), vtx(in[2 * j], in[2 * j + 1], cj), vtx(in[2 * i], in[2 * i + 1], ci);
        }
        return;
    }
    for (s32 i = 0; i < n; i++) {
        s32 j = (i + 1) % n;
        dr_tri(out[2 * i], out[2 * i + 1], out[2 * j], out[2 * j + 1], in[2 * j], in[2 * j + 1], c);
        dr_tri(out[2 * i], out[2 * i + 1], in[2 * j], in[2 * j + 1], in[2 * i], in[2 * i + 1], c);
    }
}

void dr_rect(f32 x, f32 y, f32 w, f32 h, u32 c)
{
    dr_tri(x, y, x + w, y, x + w, y + h, c);
    dr_tri(x, y, x + w, y + h, x, y + h, c);
}

void dr_frame(f32 x, f32 y, f32 w, f32 h, f32 t, u32 c)
{
    dr_rect(x, y, w, t, c), dr_rect(x, y + h - t, w, t, c);
    dr_rect(x, y + t, t, h - 2 * t, c), dr_rect(x + w - t, y + t, t, h - 2 * t, c);
}

static s32 circle(f32 x, f32 y, f32 r, f32 *xy)
{
    s32 n = r < 6.0F ? 12 : r < 30.0F ? 24 : 48;
    for (s32 i = 0; i < n; i++) {
        f32 a = (f32)i * 6.283185F / (f32)n;
        xy[2 * i] = x + r * cosf(a), xy[2 * i + 1] = y + r * sinf(a);
    }
    return n;
}

void dr_disc(f32 x, f32 y, f32 r, u32 c)
{
    f32 xy[96];
    dr_poly(xy, circle(x, y, r, xy), c);
}

void dr_ring(f32 x, f32 y, f32 r, f32 t, u32 c)
{
    f32 xy[96];
    dr_outline(xy, circle(x, y, r, xy), t, c);
}

void dr_text(f32 x, f32 y, f32 h, u32 c, const char *s)
{
    if (tx_ready()) {
        tx_text(x, y, h, c, s);
        return;
    }
    f32 x0, y0, x1, y1;
    ui_render_visible((u32)s_W, (u32)s_H, &x0, &y0, &x1, &y1);
    const f32 k = (x1 - x0) / s_W;
    char buf[UI_TEXT_MAX];
    size_t n = strlen(s);
    for (size_t o = 0; o < n; o += UI_TEXT_MAX - 1) {
        size_t m = n - o < UI_TEXT_MAX - 1 ? n - o : UI_TEXT_MAX - 1;
        memcpy(buf, s + o, m);
        buf[m] = 0;
        uidl_text(&s_text, x0 + (x + (f32)o * h * UI_TEXT_ADVANCE) * k, y0 + y * k, h * k, c, buf);
    }
}

void dr_text_c(f32 cx, f32 y, f32 h, u32 c, const char *s)
{
    dr_text(cx - dr_text_w(h, s) * 0.5F, y, h, c, s);
}

// ---- portraits ----

// One vertex of a portrait fan: position, (s, t) across the art's rect (unclamped), the texture's
// uv rect and layer (flat), alpha, full colour (1) or the duotone (0), e: 1 at the fan's centre, 0 on
// the clip's edge (the rim light's and the inner shadow's cell edge).
#define DR_MAXPV (1 << 16)
static PVert s_pv[DR_MAXPV];
static s32 s_npv;
static DrTex s_ptex;                 // the batch's texture
static GLuint s_pprog[2], s_pvao, s_pvbo;   // [array]
static GLuint s_bd[3], s_bdfbo[3];   // the backdrop, halved three times (a blur for the rim light)
static s32 s_bdw, s_bdh;
static u32 s_target;
static DrComposite s_comp;

void dr_set_target(u32 fbo) { s_target = fbo; }

const char *const dr_portrait_glsl =
    "#ifdef VERTEX\n"
    "layout(location = 0) in vec2 a_pos;\n"
    "layout(location = 1) in vec2 a_st;\n"
    "layout(location = 2) in vec4 a_uv;\n"
    "layout(location = 3) in vec4 a_ext;   // layer, alpha, colour, e\n"
    "uniform vec4 u_xf;\n"
    "out vec2 v_st, v_pos;\n"
    "out float v_e;\n"
    "flat out vec4 v_uv;\n"
    "flat out vec3 v_lac;\n"
    "void main() { v_e = a_ext.w; v_st = a_st; v_uv = a_uv; v_lac = a_ext.xyz; v_pos = a_pos; gl_Position = vec4(a_pos * u_xf.xy + u_xf.zw, 0.0, 1.0); }\n"
    "#endif\n"
    "#ifdef FRAGMENT\n"
    "#if defined(SM_GPU_BACKEND) && !defined(SM_RT_FLIP)\n"
    "#define DFDY(x) (-dFdy(x))   // the canvas counts rows from the top: GL's y derivative is the other way\n"
    "#else\n"
    "#define DFDY(x) dFdy(x)\n"
    "#endif\n"
    "in vec2 v_st, v_pos;\n"
    "in float v_e;\n"
    "flat in vec4 v_uv;\n"
    "flat in vec3 v_lac;\n"
    "#ifdef ARRAY\n"
    "uniform highp sampler2DArray u_tex;\n"
    "vec4 T(vec2 uv, vec2 gx, vec2 gy) { return textureGrad(u_tex, vec3(uv, v_lac.x), gx, gy); }\n"
    "#else\n"
    "uniform sampler2D u_tex;\n"
    "vec4 T(vec2 uv, vec2 gx, vec2 gy) { return textureGrad(u_tex, uv, gx, gy); }\n"
    "#endif\n"
    "uniform sampler2D u_bd;\n"
    "uniform vec2 u_scr;             // the screen (px)\n"
    "uniform vec3 u_comp;            // rim, grade, duotone\n"
    "uniform vec3 u_dark, u_mid, u_bright;   // the palette's tritone\n"
    "uniform float u_bdon, u_premul;\n"
    "uniform vec4 u_levels;          // input black, input white, gamma\n"
    "uniform vec2 u_bc;              // brightness, contrast\n"
    "uniform vec3 u_ishadow;         // strength, width (px), tint\n"
    "uniform vec3 u_ishcol;          // the inner shadow's colour (the palette's darkest unless the look sets one)\n"
    "uniform vec4 u_shadow;          // the pop-out shadow: blur (px), drop x, drop y (px), unused\n"
    "uniform vec3 u_shcol;           // its colour\n"
    "uniform vec4 u_rimc;            // the tight contour round the silhouette: rgb, alpha (its width in u_shadow.w, px)\n"
    "layout(location = 0) out vec4 o;\n"
    "vec2 UV(vec2 st) { return mix(v_uv.xy, v_uv.zw, st); }\n"
    "float A(vec2 st, vec2 gx, vec2 gy) {\n"
    "  if (any(lessThan(st, vec2(0.0))) || any(greaterThan(st, vec2(1.0)))) return 0.0;\n"
    "  return T(UV(st), gx, gy).a;\n"
    "}\n"
    "vec3 tritone(float l) { return l < 0.5 ? mix(u_dark, u_mid, l * 2.0) : mix(u_mid, u_bright, l * 2.0 - 1.0); }\n"
    "void main() {\n"
    "  if (v_e < 2.5 && (any(lessThan(v_st, vec2(0.0))) || any(greaterThan(v_st, vec2(1.0))))) discard;   // outside the art: nothing (a shadow reaches past it)\n"
    "  vec2 dx = dFdx(v_st), dy = DFDY(v_st), gx = dFdx(UV(v_st)), gy = DFDY(UV(v_st));\n"
    "  if (v_e > 2.5) {   // a pop-out's shadow (dr_portrait_shadow): the picture's alpha blurred and dropped, in the shadow colour\n"
    "    vec2 c0 = v_st - dx * u_shadow.y - dy * u_shadow.z;\n"
    "    float sum = 2.0 * A(c0, gx, gy), tot = 2.0;\n"
    "    for (int j = 1; j <= 3; j++) {\n"
    "      int n = 6 * j;\n"
    "      float w = j == 1 ? 0.8 : j == 2 ? 0.45 : 0.15, rr = u_shadow.x * float(j) / 3.0;\n"
    "      for (int k = 0; k < n; k++) {\n"
    "        float a = (float(k) + 0.5 * float(j)) * 6.2831853 / float(n);\n"
    "        sum += w * A(c0 + (dx * cos(a) + dy * sin(a)) * rr, gx, gy);\n"
    "        tot += w;\n"
    "      }\n"
    "    }\n"
    "    float s = pow(clamp(sum / tot, 0.0, 1.0), 0.7) * v_lac.y;   // (the exponent fattens the falloff: the shadow reads at the art's edge)\n"
    "    float ol = 0.0;   // the tight contour: the silhouette grown u_shadow.w px (a 12-tap ring, the centre), not dropped\n"
    "    if (u_shadow.w > 0.0 && u_rimc.a > 0.0) {\n"
    "      ol = A(v_st, gx, gy);\n"
    "      for (int k = 0; k < 12; k++) {\n"
    "        float a = (float(k) + 0.5) * 0.5235988;\n"
    "        ol = max(ol, A(v_st + (dx * cos(a) + dy * sin(a)) * u_shadow.w, gx, gy));\n"
    "      }\n"
    "      ol = ol * u_rimc.a * v_lac.y;\n"
    "    }\n"
    "    o = vec4(u_rimc.rgb * ol + u_shcol * s * (1.0 - ol), ol + s * (1.0 - ol));\n"
    "    return;\n"
    "  }\n"
    "  vec4 c = T(UV(v_st), gx, gy);\n"
    "  vec3 col = u_premul > 0.5 ? (c.a > 1e-4 ? c.rgb / c.a : vec3(0.0)) : c.rgb;\n"
    "  col = pow(clamp((col - u_levels.x) / max(u_levels.y - u_levels.x, 1e-3), 0.0, 1.0), vec3(1.0 / u_levels.z));   // levels\n"
    "  col = clamp((col - 0.5) * u_bc.y + 0.5 + u_bc.x, 0.0, 1.0);   // contrast about mid grey, brightness\n"
    "  float l = dot(col, vec3(0.2126, 0.7152, 0.0722));\n"
    "  vec3 tone = tritone(smoothstep(0.02, 0.98, l));\n"
    "  col = mix(col, tone + (col - l) * 0.5, u_comp.y);           // graded onto the palette, some of its own colour kept\n"
    "  col = mix(col, tone, u_comp.z * (1.0 - v_lac.z));            // the duotone, but where the lens brings colour\n"
    "  if (u_ishadow.x > 0.0) {   // the inner shadow: inside the silhouette's edge and the cell's, u_ishadow.y px deep\n"
    "    float r = u_ishadow.y, sum = 0.0;\n"
    "    for (int j = 1; j <= 3; j++)\n"
    "      for (int k = 0; k < 8; k++) {\n"
    "        float a = float(k) * 0.785398 + float(j) * 0.39;\n"
    "        sum += A(v_st + (dx * cos(a) + dy * sin(a)) * r * float(j) / 3.0, gx, gy);\n"
    "      }\n"
    "    float inner = clamp(1.0 - sum / 24.0, 0.0, 1.0);\n"
    "    float cell = v_e > 1.5 ? 0.0 : 1.0 - smoothstep(0.0, r * fwidth(v_e), v_e);\n"   // (e 2: open edges, dr_portrait_open)
    "    float sh = max(inner, cell) * u_ishadow.x;\n"
    "    col = mix(col, u_ishcol * u_ishadow.z, sh);\n"
    "  }\n"
    "  if (u_comp.x > 0.0 && u_bdon > 0.5) {   // the rim: the silhouette's inner edge, lit by the blurred background behind it\n"
    "    const float r = 2.5;   // px\n"
    "    float an = min(min(A(v_st + dx * r, gx, gy), A(v_st - dx * r, gx, gy)), min(A(v_st + dy * r, gx, gy), A(v_st - dy * r, gx, gy)));\n"
    "    float edge = v_e > 1.5 ? 0.0 : 1.0 - smoothstep(0.0, 3.0 * fwidth(v_e), v_e);\n"
    "    float rim = max(clamp(c.a - an, 0.0, 1.0), edge * c.a);\n"
    "    vec3 bd = texture(u_bd, vec2(v_pos.x / u_scr.x, 1.0 - v_pos.y / u_scr.y)).rgb;\n"
    "    float bl = max(bd.r, max(bd.g, bd.b));\n"
    "    vec3 hue = bd / max(bl, 0.02);\n"
    "    col += hue * rim * u_comp.x * (0.35 + 1.5 * bl);\n"
    "  }\n"
    "  float cov = 1.0;\n"
    "  if (v_lac.z < -0.5) {   // a cell window (dr_window_quad): the polygon's edge anti-aliased, e running 1 at the fan's middle to 0 on the edge (px from it = e / |grad e|)\n"
    "    cov = clamp(v_e / max(length(vec2(dFdx(v_e), DFDY(v_e))), 1e-6), 0.0, 1.0);\n"
    "  }\n"
    "  o = vec4(col * c.a, c.a) * (v_lac.y * cov);   // premultiplied\n"
    "}\n"
    "#endif\n";

static bool portraits_init(void)
{
#ifdef SM_GPU
    if (!gfx_backend_is_gl()) return dg_init();
#endif
    if (s_pprog[0]) return true;
    s_pprog[0] = gfx_gl_program(dr_portrait_glsl, "css portraits");
    size_t n = strlen(dr_portrait_glsl) + 32;
    char *src = malloc(n);
    snprintf(src, n, "#define ARRAY 1\n%s", dr_portrait_glsl);
    s_pprog[1] = gfx_gl_program(src, "css portraits (array)");
    free(src);
    glGenVertexArrays(1, &s_pvao);
    glGenBuffers(1, &s_pvbo);
    glBindVertexArray(s_pvao);
    glBindBuffer(GL_ARRAY_BUFFER, s_pvbo);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(PVert), (void *)0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(PVert), (void *)(2 * sizeof(f32)));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, sizeof(PVert), (void *)(4 * sizeof(f32)));
    glEnableVertexAttribArray(3);
    glVertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, sizeof(PVert), (void *)(8 * sizeof(f32)));
    glBindVertexArray(0);
    return s_pprog[0] && s_pprog[1];
}

static void flush_portraits(void);
static void flush_under_portraits(void);

// The same with the picture turned: its axes along (ca, sa) and the perpendicular, its middle at (cx, cy), w along the first.
void dr_portrait_rot(const DrTex *t, const f32 *xy, s32 n, f32 cx, f32 cy, f32 w, f32 h, f32 ca, f32 sa, f32 alpha, f32 colour);
static bool s_open;   // dr_portrait_open
static bool s_shadow;   // dr_portrait_shadow
void dr_portrait_open(bool on) { s_open = on; }
void dr_portrait_shadow(bool on) { s_shadow = on; }

void dr_portrait(const DrTex *t, const f32 *xy, s32 n, f32 cx, f32 cy, f32 w, f32 h, f32 alpha, f32 colour)
{
    dr_portrait_rot(t, xy, n, cx, cy, w, h, 1.0F, 0.0F, alpha, colour);
}

void dr_portrait_rot(const DrTex *t, const f32 *xy, s32 n, f32 cx, f32 cy, f32 w, f32 h, f32 ca, f32 sa, f32 alpha, f32 colour)
{
    if (!t || !t->tex || n < 3 || !portraits_init()) return;
    if (s_npv && (s_ptex.tex != t->tex || s_ptex.array != t->array || s_ptex.premul != t->premul)) flush_under_portraits();
    if (s_npv + 3 * n > DR_MAXPV) return;
    s_ptex = *t;
    PVert p[128], m;
    memset(&m, 0, sizeof m);
    if (n > 128) n = 128;
    for (s32 i = 0; i < n; i++) {
        const f32 dx = xy[2 * i] - cx, dy = xy[2 * i + 1] - cy;
        f32 s = (dx * ca + dy * sa) / w + 0.5F, tt = (dy * ca - dx * sa) / h + 0.5F;
        p[i] = (PVert){ xy[2 * i], xy[2 * i + 1], s, tt, t->uv[0], t->uv[1], t->uv[2], t->uv[3], t->layer, alpha, colour, s_shadow ? 3.0F : s_open ? 2.0F : 0.0F };
        m.x += xy[2 * i] / (f32)n, m.y += xy[2 * i + 1] / (f32)n;
    }
    if (s_open || s_shadow) {   // (open edges take no edge term: a fan from the first point, n - 2 triangles, the points exactly as given)
        for (s32 i = 1; i + 1 < n; i++) s_pv[s_npv++] = p[0], s_pv[s_npv++] = p[i], s_pv[s_npv++] = p[i + 1];
        return;
    }
    // a fan from the middle, whose e runs 1 there to 0 on the edge
    m = (PVert){ m.x, m.y, ((m.x - cx) * ca + (m.y - cy) * sa) / w + 0.5F, ((m.y - cy) * ca - (m.x - cx) * sa) / h + 0.5F, t->uv[0], t->uv[1], t->uv[2], t->uv[3], t->layer, alpha, colour, s_open ? 2.0F : 1.0F };
    for (s32 i = 0; i < n; i++) s_pv[s_npv++] = m, s_pv[s_npv++] = p[i], s_pv[s_npv++] = p[(i + 1) % n];
}

// ---- the names' cut-out bands ----
// The frame's background, whole (dr_capture_bg_full, taken before the cells), and quads cut out of everything drawn so far: they show it
// again, plain (no composite), so a band reads as a window onto the background through the portraits, pop-outs and their shadows.
static DrTex s_bgf;
static GLuint s_bgf_tex, s_bgf_fbo;
static s32 s_bgf_w, s_bgf_h;
static DrComposite s_cutsave;
static bool s_cut_open;

bool dr_capture_bg_full(u32 src_fbo, s32 W, s32 H)
{
    s_bgf.tex = 0;
#ifdef SM_GPU
    if (!gfx_backend_is_gl()) {
        (void)src_fbo, (void)W, (void)H;
        SDL_GPUTexture *t = cg_capture_bg_full(0);
        s_bgf = (DrTex){ (uintptr_t)t, false, false, 0.0F, { 0.0F, 0.0F, 1.0F, 1.0F } };
        return t != NULL;
    }
#endif
    if (W != s_bgf_w || H != s_bgf_h || !s_bgf_tex) {
        if (!s_bgf_tex) glGenTextures(1, &s_bgf_tex), glGenFramebuffers(1, &s_bgf_fbo);
        glBindTexture(GL_TEXTURE_2D, s_bgf_tex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, W, H, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glBindTexture(GL_TEXTURE_2D, 0);
        glBindFramebuffer(GL_FRAMEBUFFER, s_bgf_fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, s_bgf_tex, 0);
        s_bgf_w = W, s_bgf_h = H;
    }
    glBindFramebuffer(GL_READ_FRAMEBUFFER, src_fbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, s_bgf_fbo);
    glBlitFramebuffer(0, 0, W, H, 0, 0, W, H, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    glBindFramebuffer(GL_FRAMEBUFFER, s_target);
    s_bgf = (DrTex){ s_bgf_tex, false, false, 0.0F, { 0.0F, 1.0F, 1.0F, 0.0F } };   // (GL's rows run from the bottom)
    return true;
}

bool dr_bg_full_ready(void) { return s_bgf.tex != 0; }
void dr_bg_full_drop(void) { s_bgf.tex = 0; }

void dr_cutout_begin(void)
{
    if (!s_bgf.tex || s_cut_open) return;
    flush_under_portraits();   // (everything so far first: the cut-out is over all of it)
    s_cutsave = s_comp;
    s_comp = (DrComposite){ 0 };
    s_comp.white = 1.0F, s_comp.gamma = 1.0F, s_comp.contrast = 1.0F;
    s_cut_open = true;
}

void dr_cutout_quad(const f32 *xy, s32 n, f32 alpha)
{
    if (!s_cut_open) return;
    const bool o = s_open;
    s_open = true;
    dr_portrait_rot(&s_bgf, xy, n, 0.5F * s_W, 0.5F * s_H, s_W, s_H, 1.0F, 0.0F, alpha, 1.0F);
    s_open = o;
}

void dr_cutout_end(void)
{
    if (!s_cut_open) return;
    flush_portraits();
    s_comp = s_cutsave;
    s_cut_open = false;
}

// ---- the cell windows (theme.toml `cell_window`) ----
// A second picture of the whole screen (a backdrop drawn alone, dr_capture_window, SDL_GPU only) shown through the grid's cells: each cell's
// polygon is drawn with the picture as its texture, the picture's uv the screen position, so the windows are cut from one continuous picture.
// The polygon's edge is anti-aliased in the shader (colour -1 marks it): the polygon grown by half a pixel, alpha ramping from 0 on that
// edge to 1 a pixel in, so the true edge sits at half coverage. Drawn over everything so far, before the cells' own contents.
static DrTex s_win;
static bool s_win_open;

bool dr_capture_window(u32 src_fbo, s32 W, s32 H)
{
    s_win.tex = 0;
#ifdef SM_GPU
    if (!gfx_backend_is_gl()) {
        (void)src_fbo, (void)W, (void)H;
        SDL_GPUTexture *t = cg_capture_bg_full(1);
        s_win = (DrTex){ (uintptr_t)t, false, false, 0.0F, { 0.0F, 0.0F, 1.0F, 1.0F } };
        return t != NULL;
    }
#endif
    (void)src_fbo, (void)W, (void)H;
    return false;
}

bool dr_window_ready(void) { return s_win.tex != 0; }
void dr_window_drop(void) { s_win.tex = 0; }

void dr_window_begin(void)
{
    if (!s_win.tex || s_win_open) return;
    flush_under_portraits();   // (everything so far first: the windows are over all of it)
    s_cutsave = s_comp;
    s_comp = (DrComposite){ 0 };
    s_comp.white = 1.0F, s_comp.gamma = 1.0F, s_comp.contrast = 1.0F;
    s_win_open = true;
}

// One convex window (n points, y down in the view's units; either winding), its edge at the polygon exactly.
void dr_window_poly(const f32 *xy, s32 n, f32 alpha)
{
    if (!s_win_open || n < 3 || n > 64) return;
    f32 a2 = 0.0F, g[128];
    for (s32 i = 0; i < n; i++) a2 += xy[2 * i] * xy[2 * ((i + 1) % n) + 1] - xy[2 * ((i + 1) % n)] * xy[2 * i + 1];
    const f32 sg = a2 >= 0.0F ? 1.0F : -1.0F, d = 0.5F;   // (half a pixel: the view is the framebuffer's pixels)
    for (s32 i = 0; i < n; i++) {
        const s32 p = (i + n - 1) % n, q = (i + 1) % n;
        f32 e1x = xy[2 * i] - xy[2 * p], e1y = xy[2 * i + 1] - xy[2 * p + 1], e2x = xy[2 * q] - xy[2 * i], e2y = xy[2 * q + 1] - xy[2 * i + 1];
        const f32 l1 = fmaxf(hypotf(e1x, e1y), 1e-6F), l2 = fmaxf(hypotf(e2x, e2y), 1e-6F);
        const f32 n1x = sg * e1y / l1, n1y = -sg * e1x / l1, n2x = sg * e2y / l2, n2y = -sg * e2x / l2;   // outward normals (y down, a2 > 0: clockwise on screen)
        const f32 k = d / fmaxf(1.0F + n1x * n2x + n1y * n2y, 0.3F);
        g[2 * i] = xy[2 * i] + (n1x + n2x) * k, g[2 * i + 1] = xy[2 * i + 1] + (n1y + n2y) * k;
    }
    const bool o = s_open;
    s_open = false;
    dr_portrait_rot(&s_win, g, n, 0.5F * s_W, 0.5F * s_H, s_W, s_H, 1.0F, 0.0F, alpha, -1.0F);
    s_open = o;
}

void dr_window_end(void)
{
    if (!s_win_open) return;
    flush_portraits();
    s_comp = s_cutsave;
    s_win_open = false;
}

// ---- the blend batch ----
void dr_blend_begin(s32 mode)
{
    if (s_bmode || mode <= 0 || mode >= CSS_ROSTER_BM_COUNT) return;   // (normal: the triangles go to the plain batch)
    flush_under_portraits();   // (everything so far drawn: the batch reads it)
    s_bmode = mode, s_nb = 0;
}

void dr_blend_end(void)
{
    if (!s_bmode) return;
    const s32 mode = s_bmode, n = s_nb;
    s_bmode = 0, s_nb = 0;
#ifdef SM_GPU
    if (!gfx_backend_is_gl() && dg_blend(s_b, n, mode, s_W, s_H, NULL, NULL)) return;
#endif
    (void)mode;
    for (s32 i = 0; i < n && s_nv < DR_MAXV; i++) s_v[s_nv++] = s_b[i];   // (no blend pass: the triangles as normal)
}

bool dr_blend_image(const DrTex *t, f32 x, f32 y, f32 w, f32 h, u32 c, s32 mode)
{
    if (s_bmode || mode <= 0 || mode >= CSS_ROSTER_BM_COUNT || !t || !t->tex || t->array || w <= 0.0F || h <= 0.0F) return false;
#ifdef SM_GPU
    if (gfx_backend_is_gl()) return false;
    flush_under_portraits();   // (everything so far drawn: the blend reads it)
    const UiVert q[6] = { { x, y, c }, { x + w, y, c }, { x + w, y + h, c }, { x, y, c }, { x + w, y + h, c }, { x, y + h, c } };
    const f32 r[4] = { x, y, w, h };
    return dg_blend(q, 6, mode, s_W, s_H, t, r);
#else
    (void)c;
    return false;
#endif
}

void dr_composite(const DrComposite *c) { s_comp = *c; }
void dr_composite_get(DrComposite *c) { *c = s_comp; }

// The frame so far (the background) into three halving targets: the last, an eighth of the screen
// and blurred by the halvings, is what the rim light samples.
void dr_capture_backdrop(u32 src_fbo, s32 W, s32 H)
{
#ifdef SM_GPU
    if (!gfx_backend_is_gl()) {
        (void)src_fbo, (void)W, (void)H;
        cg_capture_backdrop();
        return;
    }
#endif
    const s32 w = W / 8 > 1 ? W / 8 : 1, h = H / 8 > 1 ? H / 8 : 1;
    if (w != s_bdw || h != s_bdh) {
        for (s32 i = 0; i < 3; i++) {
            if (!s_bd[i]) glGenTextures(1, &s_bd[i]), glGenFramebuffers(1, &s_bdfbo[i]);
            glBindTexture(GL_TEXTURE_2D, s_bd[i]);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, W >> (i + 1), H >> (i + 1), 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            glBindFramebuffer(GL_FRAMEBUFFER, s_bdfbo[i]);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, s_bd[i], 0);
        }
        glBindTexture(GL_TEXTURE_2D, 0);
        s_bdw = w, s_bdh = h;
    }
    for (s32 i = 0; i < 3; i++) {
        glBindFramebuffer(GL_READ_FRAMEBUFFER, i ? s_bdfbo[i - 1] : src_fbo);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, s_bdfbo[i]);
        glBlitFramebuffer(0, 0, W >> i, H >> i, 0, 0, W >> (i + 1), H >> (i + 1), GL_COLOR_BUFFER_BIT, GL_LINEAR);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, s_target);
}

static void flush_portraits(void)
{
    if (!s_npv) return;
#ifdef SM_GPU
    if (!gfx_backend_is_gl()) {
        dg_flush(s_pv, s_npv, &s_ptex, &s_comp, s_W, s_H);
        s_npv = 0;
        return;
    }
#endif
    const s32 pi = s_ptex.array ? 1 : 0;
    GLuint pg = s_pprog[pi];
    if (!pg) {
        s_npv = 0;
        return;
    }
    // (the uniforms' locations looked up once a program, and the composite's sent again only when it, the screen or the backdrop's
    // blur changed: a frame flushes a few hundred times, once per picture, and the lookups were most of each flush on a GL driver)
    static struct { GLuint prog; GLint xf, tex, scr, comp, dark, mid, bright, levels, bc, ishadow, ishcol, shadow, shcol, rimc, bdon, premul, bd;
                    bool sent; DrComposite comp_v; f32 W, H, bdon_v, premul_v; } L[2];
    if (L[pi].prog != pg) {
#define LOC(f, n) L[pi].f = glGetUniformLocation(pg, n)
        LOC(xf, "u_xf"), LOC(tex, "u_tex"), LOC(scr, "u_scr"), LOC(comp, "u_comp"), LOC(dark, "u_dark"), LOC(mid, "u_mid"), LOC(bright, "u_bright");
        LOC(levels, "u_levels"), LOC(bc, "u_bc"), LOC(ishadow, "u_ishadow"), LOC(ishcol, "u_ishcol"), LOC(shadow, "u_shadow"), LOC(shcol, "u_shcol");
        LOC(rimc, "u_rimc"), LOC(bdon, "u_bdon"), LOC(premul, "u_premul"), LOC(bd, "u_bd");
#undef LOC
        L[pi].prog = pg, L[pi].sent = false;
    }
    glUseProgram(pg);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(s_ptex.array ? GL_TEXTURE_2D_ARRAY : GL_TEXTURE_2D, s_ptex.tex);
    const f32 bdon = s_bd[2] ? 1.0F : 0.0F, premul = s_ptex.premul ? 1.0F : 0.0F;
    if (!L[pi].sent || L[pi].W != s_W || L[pi].H != s_H) {
        glUniform4f(L[pi].xf, 2.0F / s_W, -2.0F / s_H, -1.0F, 1.0F);
        glUniform1i(L[pi].tex, 0);
        glUniform2f(L[pi].scr, s_W, s_H);
        glUniform1i(L[pi].bd, 1);
        L[pi].W = s_W, L[pi].H = s_H;
    }
    if (!L[pi].sent || memcmp(&L[pi].comp_v, &s_comp, sizeof s_comp)) {
        glUniform3f(L[pi].comp, s_comp.rim, s_comp.grade, s_comp.duo);
        glUniform3fv(L[pi].dark, 1, s_comp.dark);
        glUniform3fv(L[pi].mid, 1, s_comp.mid);
        glUniform3fv(L[pi].bright, 1, s_comp.bright_col);
        glUniform4f(L[pi].levels, s_comp.black, s_comp.white, s_comp.gamma, 0.0F);
        glUniform2f(L[pi].bc, s_comp.bright, s_comp.contrast);
        glUniform3f(L[pi].ishadow, s_comp.ishadow, s_comp.ishadow_size, s_comp.ishadow_tint);
        glUniform3fv(L[pi].ishcol, 1, s_comp.ishadow_col);
        glUniform4f(L[pi].shadow, s_comp.shadow_size, s_comp.shadow_dx, s_comp.shadow_dy, s_comp.rim_px);
        glUniform3fv(L[pi].shcol, 1, s_comp.shadow_col);
        glUniform4fv(L[pi].rimc, 1, s_comp.rim_col);
        L[pi].comp_v = s_comp;
    }
    if (!L[pi].sent || L[pi].bdon_v != bdon) glUniform1f(L[pi].bdon, bdon), L[pi].bdon_v = bdon;
    if (!L[pi].sent || L[pi].premul_v != premul) glUniform1f(L[pi].premul, premul), L[pi].premul_v = premul;
    L[pi].sent = true;
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, s_bd[2]);
    glActiveTexture(GL_TEXTURE0);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    glBindVertexArray(s_pvao);
    glBindBuffer(GL_ARRAY_BUFFER, s_pvbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(s_npv * (s32)sizeof(PVert)), s_pv, GL_STREAM_DRAW);
    glDrawArrays(GL_TRIANGLES, 0, s_npv);
    glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);   // ui_render's, which it doesn't set itself
    glBindVertexArray(0);
    glBindTexture(s_ptex.array ? GL_TEXTURE_2D_ARRAY : GL_TEXTURE_2D, 0);
    glUseProgram(0);
    s_npv = 0;
}

// Another texture's portraits: the ones so far drawn now, and before them the shapes queued so far (the cells' tints and
// outlines, which belong under them: without this, a tile's tint drawn at the frame's dr_flush landed over every portrait
// flushed earlier, i.e. over most official art), after them the overlays (the glass).
static void flush_under_portraits(void)
{
    const f32 xf[4] = { 2.0F / s_W, -2.0F / s_H, -1.0F, 1.0F };
    for (s32 o = 0; o < s_nv; o += DR_CHUNK) ui_render_backend_draw(s_v + o, s_nv - o < DR_CHUNK ? s_nv - o : DR_CHUNK, xf);
    s_nv = 0;
    flush_portraits();
    if (s_no) ui_render_backend_draw(s_o, s_no, xf);
    s_no = 0;
}

void dr_flush(void)
{
    const f32 xf[4] = { 2.0F / s_W, -2.0F / s_H, -1.0F, 1.0F };
    for (s32 o = 0; o < s_nv; o += DR_CHUNK) ui_render_backend_draw(s_v + o, s_nv - o < DR_CHUNK ? s_nv - o : DR_CHUNK, xf);
    s_nv = 0;
    flush_portraits();
    for (s32 o = 0; o < s_no; o += DR_CHUNK) ui_render_backend_draw(s_o + o, s_no - o < DR_CHUNK ? s_no - o : DR_CHUNK, xf);   // (over the portraits: the glass, the bands)
    s_no = 0;
    const GpSection was = gpuprof_section(GP_TEXT);
    tx_flush(s_W, s_H);
    if (s_text.count) ui_render_draw(&s_text, (u32)s_W, (u32)s_H);
    s_text.count = 0;
    gpuprof_section(was);
}

// A placeholder silhouette `h` tall with its top at `top`: four body plans, so a screen of them isn't
// one repeated figure. Never game art.
void dr_figure(f32 cx, f32 top, f32 h, u32 c, u32 variant)
{
    switch (variant & 3) {
    case 0: {   // standing figure
        f32 r = h * 0.11F;
        dr_disc(cx, top + r, r, c);
        dr_rect(cx - h * 0.14F, top + 2.25F * r, h * 0.28F, h * 0.38F, c);
        dr_rect(cx - h * 0.12F, top + h * 0.62F, h * 0.09F, h * 0.38F, c);
        dr_rect(cx + h * 0.03F, top + h * 0.62F, h * 0.09F, h * 0.38F, c);
        break;
    }
    case 1: {   // round
        dr_disc(cx, top + h * 0.52F, h * 0.36F, c);
        dr_disc(cx - h * 0.2F, top + h * 0.9F, h * 0.12F, c);
        dr_disc(cx + h * 0.2F, top + h * 0.9F, h * 0.12F, c);
        break;
    }
    case 2: {   // caped
        f32 r = h * 0.12F;
        dr_disc(cx, top + r, r, c);
        dr_tri(cx, top + 1.6F * r, cx - h * 0.34F, top + h, cx + h * 0.34F, top + h, c);
        break;
    }
    default: {  // creature with ears
        f32 r = h * 0.17F;
        dr_disc(cx, top + h * 0.3F, r, c);
        dr_tri(cx - r, top + h * 0.22F, cx - r * 0.35F, top + h * 0.18F, cx - r * 1.1F, top, c);
        dr_tri(cx + r, top + h * 0.22F, cx + r * 0.35F, top + h * 0.18F, cx + r * 1.1F, top, c);
        dr_disc(cx, top + h * 0.72F, h * 0.28F, c);
        break;
    }
    }
}

u32 mixc(u32 a, u32 b, f32 t)
{
    u32 o = 0;
    for (s32 s = 0; s < 32; s += 8) {
        f32 x = (f32)((a >> s) & 255), y = (f32)((b >> s) & 255);
        o |= (u32)(x + (y - x) * t + 0.5F) << s;
    }
    return o;
}

u32 with_alpha(u32 c, f32 a)
{
    f32 ca = (f32)(c >> 24) * (a < 0 ? 0 : a > 1 ? 1 : a);
    return (c & 0xffffffu) | ((u32)(ca + 0.5F) << 24);
}

u32 hsv(f32 h, f32 s, f32 v, u32 a)
{
    h = h - floorf(h);
    f32 r, g, b, f = h * 6.0F - floorf(h * 6.0F), p = v * (1 - s), q = v * (1 - f * s), t = v * (1 - (1 - f) * s);
    switch ((s32)(h * 6.0F) % 6) {
    case 0: r = v, g = t, b = p; break;
    case 1: r = q, g = v, b = p; break;
    case 2: r = p, g = v, b = t; break;
    case 3: r = p, g = q, b = v; break;
    case 4: r = t, g = p, b = v; break;
    default: r = v, g = p, b = q; break;
    }
    return rgba((u32)(r * 255 + 0.5F), (u32)(g * 255 + 0.5F), (u32)(b * 255 + 0.5F), a);
}
