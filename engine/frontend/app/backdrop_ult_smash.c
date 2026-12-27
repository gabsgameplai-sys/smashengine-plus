// backdrop_ult_smash.c — Ultimate's Smash-mode backdrop (backdrop.h, id "ultimate:smash_tri"): the red field of drifting,
// tumbling triangles behind the rule-set list the game shows after "Smash" on the main menu, drawn from the user's own data.arc.
//
// What the game draws (research/ui_backdrops.md "Ultimate: the Smash mode screen's triangles"; Eden draw log of the screen, 13.0.2):
// ui/layout/menu/com_bg_melee/com_bg_melee/layout.arc is a SARC holding three layouts and their texture:
//   com_bg_melee.bflyt   the root: one parts pane (melee_bg) and the user data persp_mode = 1 (a perspective camera: fovy 45
//                        degrees, the z = 0 plane at 1:1, so the camera sits 540 / tan 22.5 = 1303.68 layout pixels away);
//   melee_bg.bflyt       picture "bg" 4000x1080, a vertical vertex-colour gradient (24,0,0) top to (138,0,1) bottom, and two
//                        parts panes tri_emitter_00 / _01, both the layout melee_bg_emitter_00;
//   melee_bg_emitter_00  130 picture panes pic_000..129, 246x421 each, material white (255,0,0,255), black 0, texture
//                        melee_bg_triangle_00 (BC5: R the triangle's silhouette, G a soft alpha bright at the tip and on the
//                        edges), blend (SrcAlpha, One).
// The layouts place every triangle at the origin and no animation moves them: the game's code does (an "emitter"). Per
// triangle, measured from the 260 draws' constant buffers over 770 frames (claim ult.ui.smash-bg): a uniform scale, an alpha, a
// constant velocity, X/Y/Z rotation rates; each frame it moves by its velocity, and once past x = 1500 it comes back at x = -1500
// with a new y. The colour rules (claim ult.ui.smash-bg): vertex colours are used as linear values and the target is sRGB, so
// the gradient is linear in light and each triangle adds tex.R x (tex.G x alpha) of red in linear light.
//
// Ours: the same layouts read for the sizes, colours and texture; the emitter re-made as a closed form of the frame (a hash
// per triangle for what the game draws at random), so the picture is a pure function of t. One pass: the gradient, then the
// visible triangles blended in as the difference their linear light makes in the encoded target (exact for one triangle over
// the gradient; overlaps are approximated: research/ui_backdrops.md gives the size of the error).
//
// Presentation only: nothing here touches the sim.
#include "backdrop.h"
#include "backdrop_ult_smash.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gfx.h"
#include "gfx_gl.h"
#include "manifest.h"
#include "mesh.h"
#include "sm_cache.h"
#include "ult_fighter.h"
#include "ult_fs.h"
#include "ult_layout.h"
#include "ult_tex.h"

#ifdef SM_GPU
#include "gfx_gpu.h"
#include "gfx_gpu2d.h"
#endif

#define LAYOUT_PATH "ui/layout/menu/com_bg_melee/com_bg_melee/layout.arc"
#define CACHE_VERSION 1u

// The emitter (the game's code, not its data; measured: research/ui_backdrops.md, claim ult.ui.smash-bg). Layout pixels and
// 60 Hz frames; angles in degrees.
#define EM_X 1500.0F          // triangles run from x = -EM_X to past +EM_X, then come back at -EM_X
#define EM_Y 800.0F           // a (re)spawn's y: uniform in -EM_Y..EM_Y (and the first x: uniform in -EM_X..EM_X)
#define EM_VX0 1.0F           // x speed: uniform 1..7 per frame
#define EM_VX1 7.0F
#define EM_VY0 1.0F           // y speed: uniform 1..2 per frame (up)
#define EM_VY1 2.0F
#define EM_S0 0.3F            // scale: uniform 0.3..1.8
#define EM_S1 1.8F
#define EM_A0 60              // alpha: an integer 60..139 of 255
#define EM_A1 139
#define EM_RX 0.3F            // rotation rates: X uniform 0..0.3, Y -0.3..0.3, Z 0..0.3 per frame
#define EM_RY 0.3F
#define EM_RZ 0.3F
#define CAM_FOVY_HALF 22.5F   // persp_mode's camera: the z = 0 plane at 1:1 (1080 high)
#define MAX_TRI 512

typedef struct Tri { f32 mv[12]; f32 alpha; } Tri;

struct Backdrop {
    // from the layouts
    f32 top[4], bot[4];       // the gradient, linear (vertex colour bytes / 255)
    f32 bg_w, bg_h;           // the gradient pane's size
    f32 tw, th;               // a triangle pane's size
    f32 white[4], black[4];   // the triangles' material colours (0..1)
    u32 ntri;                 // panes per emitter x emitters (130 x 2)
    u32 tex_w, tex_h;
    u8 *tex;                  // the triangle, RGBA8 as decoded (rgb: the silhouette, a: the soft alpha)
    // the frame
    f32 cam;                  // the camera's distance
    UltSmashParams prm;       // backdrop_ult_smash_set_params (the game's own picture by default)
    f64 last_t, phase, rphase;   // the clock the emitter runs on (seconds: time scaled by prm.speed) and the tumble's (also by prm.spin)
    Tri vis[MAX_TRI];
    u32 nvis;
    bool posed;               // backdrop_ult_smash_pose: the next draw shows the caller's triangles
    // GL
    GLuint gtex, vao, p_base, p_tri;
#ifdef SM_GPU
    GfxProgram *g_base, *g_tri;
    GfxVertexLayout g_lay;
    SDL_GPUTexture *g_tex;
#endif
};

// ---- a stable hash for the emitter's random draws ----
static u64 mix64(u64 z)
{
    z += 0x9E3779B97F4A7C15ull;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
}
static f32 u01(u32 tri, u32 what, u32 k)   // uniform in [0, 1)
{
    return (f32)(mix64(((u64)tri << 40) ^ ((u64)what << 32) ^ k) >> 40) * (1.0F / 16777216.0F);
}
enum { R_VX, R_VY, R_S, R_A, R_RX, R_RY, R_RZ, R_AX, R_AY, R_AZ, R_X0, R_Y0, R_YC };

// ---- the triangles at a frame ----
static void rot_zyx(f32 ax, f32 ay, f32 az, f32 r[9])   // R = Rz(az) Ry(ay) Rx(ax), degrees (nn::ui2d's pane rotation)
{
    const f32 d = 0.017453292F;
    const f32 cx = cosf(ax * d), sx = sinf(ax * d), cy = cosf(ay * d), sy = sinf(ay * d), cz = cosf(az * d), sz = sinf(az * d);
    r[0] = cz * cy, r[1] = cz * sy * sx - sz * cx, r[2] = cz * sy * cx + sz * sx;
    r[3] = sz * cy, r[4] = sz * sy * sx + cz * cx, r[5] = sz * sy * cx - cz * sx;
    r[6] = -sy, r[7] = cy * sx, r[8] = cy * cx;
}

// Triangle i at frame f (>= 0): its model-view (rows of a 3x4, eye space: the camera at the origin looking down -z) and alpha.
static void tri_at(const Backdrop *b, u32 i, f64 f, f64 fr, Tri *o)
{
    const f32 vx = EM_VX0 + (EM_VX1 - EM_VX0) * u01(i, R_VX, 0), vy = (EM_VY0 + (EM_VY1 - EM_VY0) * u01(i, R_VY, 0)) * b->prm.drift;
    const f32 s = (EM_S0 + (EM_S1 - EM_S0) * u01(i, R_S, 0)) * b->prm.size;
    const u32 ai = EM_A0 + (u32)((f32)(EM_A1 - EM_A0 + 1) * u01(i, R_A, 0));
    const f32 x0 = -EM_X + 2.0F * EM_X * u01(i, R_X0, 0), y0 = (-EM_Y + 2.0F * EM_Y * u01(i, R_Y0, 0)) * b->prm.spread;
    // the first run from x0, then runs of L frames from -EM_X: each frame x += vx (y += vy) until a frame shows x > EM_X; the next
    // frame the triangle is back at -EM_X with a new y (a frame at -EM_X itself, then it moves on)
    const f64 n0 = floor((EM_X - x0) / vx) + 1.0;   // the first run's last frame (its x is past EM_X)
    f32 x, y;
    if (f < n0 + 1.0) {
        x = x0 + vx * (f32)f, y = y0 + vy * (f32)f;
    } else {
        const f64 L = floor(2.0 * EM_X / vx) + 2.0, q = f - (n0 + 1.0), c = floor(q / L), j = q - c * L;
        x = -EM_X + vx * (f32)j;
        y = (-EM_Y + 2.0F * EM_Y * u01(i, R_YC, (u32)c)) * b->prm.spread + vy * (f32)j;
    }
    const f32 ax = 360.0F * u01(i, R_AX, 0) + EM_RX * u01(i, R_RX, 0) * (f32)fr;
    const f32 ay = 360.0F * u01(i, R_AY, 0) + EM_RY * (2.0F * u01(i, R_RY, 0) - 1.0F) * (f32)fr;
    const f32 az = 360.0F * u01(i, R_AZ, 0) + EM_RZ * u01(i, R_RZ, 0) * (f32)fr;
    f32 r[9];
    rot_zyx(fmodf(ax, 360.0F), fmodf(ay, 360.0F), fmodf(az, 360.0F), r);
    for (u32 k = 0; k < 3; k++) {
        o->mv[k * 4 + 0] = r[k * 3 + 0] * s, o->mv[k * 4 + 1] = r[k * 3 + 1] * s, o->mv[k * 4 + 2] = r[k * 3 + 2];
    }
    o->mv[3] = x, o->mv[7] = y, o->mv[11] = -b->cam;
    o->alpha = (f32)ai / 255.0F;
}

// Does the triangle reach the game's screen (1920x1080 about the centre)? Its corners projected; one behind the camera counts as yes.
static bool tri_visible(const Backdrop *b, const Tri *t)
{
    f32 x0 = 1e9F, x1 = -1e9F, y0 = 1e9F, y1 = -1e9F;
    for (u32 c = 0; c < 4; c++) {
        const f32 px = (c & 1 ? 0.5F : -0.5F) * b->tw, py = (c & 2 ? -0.5F : 0.5F) * b->th;
        const f32 ex = t->mv[0] * px + t->mv[1] * py + t->mv[3], ey = t->mv[4] * px + t->mv[5] * py + t->mv[7];
        const f32 w = -(t->mv[8] * px + t->mv[9] * py + t->mv[11]);
        if (w <= 1.0F) return true;
        const f32 sx = ex * b->cam / w, sy = ey * b->cam / w;
        x0 = fminf(x0, sx), x1 = fmaxf(x1, sx), y0 = fminf(y0, sy), y1 = fmaxf(y1, sy);
    }
    return x1 > -960.0F && x0 < 960.0F && y1 > -540.0F && y0 < 540.0F;
}

// The colours drawn: the layouts', or the params' (sRGB to linear), the triangles' light scaled by bright.
static f32 lin1(f32 c);
typedef struct Eff { f32 top[4], bot[4], white[4], black[4]; } Eff;
static void eff_colours(const Backdrop *b, Eff *e)
{
    memcpy(e->top, b->top, sizeof e->top), memcpy(e->bot, b->bot, sizeof e->bot);
    memcpy(e->white, b->white, sizeof e->white), memcpy(e->black, b->black, sizeof e->black);
    if (b->prm.on)
        for (s32 k = 0; k < 3; k++)
            e->top[k] = lin1(b->prm.top[k]), e->bot[k] = lin1(b->prm.bot[k]), e->white[k] = lin1(b->prm.white[k]),
            e->black[k] = lin1(b->prm.black[k]);
    for (s32 k = 0; k < 3; k++) e->white[k] *= b->prm.bright;
}

static void ult_smash_step(Backdrop *b, f64 t)
{
    if (b->posed) return;
    // the clock accumulates (a changed speed or spin doesn't make the field jump); going back in time restarts it
    if (t < b->last_t) b->phase = t > 0 ? t * b->prm.speed : 0.0, b->rphase = b->phase * b->prm.spin;
    else b->phase += (t - b->last_t) * b->prm.speed, b->rphase += (t - b->last_t) * b->prm.speed * b->prm.spin;
    b->last_t = t;
    const f64 f = b->phase * 60.0, fr = b->rphase * 60.0;
    const u32 want = (u32)((f32)b->ntri * fminf(fmaxf(b->prm.density, 0.0F), 1.0F) + 0.5F);
    b->nvis = 0;
    for (u32 i = 0; i < want && b->nvis < MAX_TRI; i++) {
        tri_at(b, i, f, fr, &b->vis[b->nvis]);
        if (tri_visible(b, &b->vis[b->nvis])) b->nvis++;
    }
}

void backdrop_ult_smash_pose(Backdrop *b, const f32 *tri, u32 n)
{
    b->nvis = 0;
    for (u32 i = 0; i < n && b->nvis < MAX_TRI; i++) {
        Tri *t = &b->vis[b->nvis];
        memcpy(t->mv, tri + i * 13, sizeof t->mv);
        t->alpha = tri[i * 13 + 12];
        if (tri_visible(b, t)) b->nvis++;
    }
    b->posed = true;
}

// ---- loading: the layouts' values and the texture (decoded once, cached) ----
typedef struct BuildCtx { const u8 *bntx; u32 n; s32 index; } BuildCtx;

static bool build_texture(void *user, SmWriter *out, char *err, size_t errlen)
{
    BuildCtx *c = user;
    RmImage im;
    UltTexInfo info;
    if (c->index < 0 || !ult_bntx_decode(c->bntx, c->n, (u32)c->index, &im, &info, err, errlen)) {
        if (c->index < 0) snprintf(err, errlen, "the triangle texture is not in the layout's archive");
        return false;
    }
    sm_put_u32(out, im.w), sm_put_u32(out, im.h);
    sm_put_bytes(out, im.rgba, (size_t)im.w * im.h * 4);
    free(im.rgba);
    return true;
}

static s32 pane_named(const UlLayout *l, const char *name, u8 kind)
{
    const s32 i = ul_find_pane(l, name);
    return i >= 0 && l->pane[i].kind == kind ? i : -1;
}

static bool load(Backdrop *b, char *err, size_t errlen)
{
    const UltGame *g = ult_loader();
    if (!g || !g->fs) {
        snprintf(err, errlen, "Ultimate's data isn't open");
        return false;
    }
    u32 n = 0;
    u8 *arc = ult_fs_read(g->fs, LAYOUT_PATH, &n);
    if (!arc) {
        snprintf(err, errlen, "%s: not in the archive", LAYOUT_PATH);
        return false;
    }
    bool ok = false;
    UlLayout lb, le;
    memset(&lb, 0, sizeof lb), memset(&le, 0, sizeof le);
    u32 nb = 0, ne = 0, nt = 0;
    const u8 *yb = ul_sarc_find(arc, n, "blyt/melee_bg.bflyt", &nb), *ye = ul_sarc_find(arc, n, "blyt/melee_bg_emitter_00.bflyt", &ne),
             *bn = ul_sarc_find(arc, n, "timg/__Combined.bntx", &nt);
    if (!yb || !ye || !bn || !ul_layout_parse(yb, nb, &lb) || !ul_layout_parse(ye, ne, &le)) {
        snprintf(err, errlen, "%s: the Smash screen's layouts aren't readable", LAYOUT_PATH);
        goto done;
    }
    // the gradient: picture "bg"'s top and bottom vertex colours, taken as linear values (the game's rule)
    const s32 pb = pane_named(&lb, "bg", UL_PANE_PIC);
    if (pb < 0) {
        snprintf(err, errlen, "melee_bg: no picture pane bg");
        goto done;
    }
    for (u32 c = 0; c < 4; c++) b->top[c] = lb.pane[pb].vc[0][c] / 255.0F, b->bot[c] = lb.pane[pb].vc[2][c] / 255.0F;
    b->bg_w = lb.pane[pb].size[0], b->bg_h = lb.pane[pb].size[1];
    // the emitters: the parts panes under "emitters"; each draws the emitter layout's pictures
    const s32 pe = ul_find_pane(&lb, "emitters");
    u32 nemit = 0;
    for (u32 i = 0; i < lb.npane; i++)
        if (lb.pane[i].kind == UL_PANE_PARTS && lb.pane[i].parent == pe && pe >= 0) nemit++;
    u32 npic = 0;
    s32 first = -1;
    for (u32 i = 0; i < le.npane; i++)
        if (le.pane[i].kind == UL_PANE_PIC) {
            if (first < 0) first = (s32)i;
            npic++;
        }
    if (!nemit || first < 0 || le.pane[first].mat < 0 || (u32)le.pane[first].mat >= le.nmat) {
        snprintf(err, errlen, "melee_bg: no emitters or triangles");
        goto done;
    }
    b->ntri = nemit * npic < MAX_TRI ? nemit * npic : MAX_TRI;
    b->tw = le.pane[first].size[0], b->th = le.pane[first].size[1];
    const UlMat *m = &le.mat[le.pane[first].mat];
    for (u32 c = 0; c < 4; c++) b->white[c] = m->white[c] / 255.0F, b->black[c] = m->black[c] / 255.0F;
    if (!m->ntex || m->tex[0] >= le.ntex) {
        snprintf(err, errlen, "melee_bg_emitter_00: the triangle has no texture");
        goto done;
    }
    BuildCtx bc = { bn, nt, ul_bntx_find(bn, nt, le.tex[m->tex[0]]) };
    SmCacheKey key = { "ultimate", "backdrop", "smash_tri", sm_hash64(arc, n, CACHE_VERSION), CACHE_VERSION };
    u8 *blob = NULL;
    size_t bl = 0;
    if (!sm_cache_get_or_build(&key, build_texture, &bc, &blob, &bl, NULL, err, errlen)) goto done;
    if (bl >= 8) {
        b->tex_w = (u32)blob[0] | (u32)blob[1] << 8 | (u32)blob[2] << 16 | (u32)blob[3] << 24;
        b->tex_h = (u32)blob[4] | (u32)blob[5] << 8 | (u32)blob[6] << 16 | (u32)blob[7] << 24;
    }
    ok = bl >= 8 && b->tex_w && b->tex_h && bl == 8 + (size_t)b->tex_w * b->tex_h * 4;
    if (ok) {
        b->tex = malloc(bl - 8);
        memcpy(b->tex, blob + 8, bl - 8);
    } else {
        snprintf(err, errlen, "backdrop cache entry is damaged");
    }
    free(blob);
    backdrop_ult_smash_set_params(b, &b->prm);   // (the camera)
done:
    ul_layout_free(&lb);
    ul_layout_free(&le);
    free(arc);
    return ok;
}

// ---- the programs (one GLSL body each, both backends) ----
#define SRGB_ENC "vec3 enc(vec3 c) { c = clamp(c, 0.0, 1.0); return mix(c * 12.92, 1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055, step(0.0031308, c)); }\n"

// The gradient: a pane quad (u_rect: centre and size in layout pixels; u_view maps layout pixels to clip space), the vertex
// colours mixed in linear light from the top to the bottom, written encoded.
static const char kBaseSrc[] =
    "#ifdef VERTEX\n"
    "uniform vec4 u_rect; uniform vec4 u_view;\n"
    "out float v_t;\n"
    "void main() {\n"
    "  int i = gl_VertexID; vec2 c = vec2((i == 1 || i == 3) ? 0.5 : -0.5, (i >= 2) ? -0.5 : 0.5);\n"
    "  v_t = 0.5 - c.y;\n"
    "  vec2 g = u_rect.xy + c * u_rect.zw;\n"
    "  gl_Position = vec4(g * u_view.xy + u_view.zw, 0.0, 1.0);\n"
    "}\n"
    "#endif\n"
    "#ifdef FRAGMENT\n"
    "in float v_t; out vec4 o_col;\n"
    "uniform vec4 u_top, u_bot;\n" SRGB_ENC
    "void main() { o_col = vec4(enc(mix(u_top.rgb, u_bot.rgb, v_t)), 1.0); }\n"
    "#endif\n";

// A triangle: the pane quad through its model-view and the perspective camera (u_size.z its distance), the texture (decoded with
// its channel selectors: rgb = BC5's R, alpha = its G) through the material (rgb = r (white - black) + black, alpha = (a (white.a -
// black.a) + black.a) x the pane alpha), and what that
// adds in linear light (SrcAlpha, One), written as a "screen" blend (ONE, ONE_MINUS_SRC_COLOR) of the change it makes to the
// encoded gradient: s = (enc(bg + add) - enc(bg)) / (1 - enc(bg)), exact for one triangle over the gradient, and where triangles
// overlap each one's step shrinks as the target brightens, as the encoding's curve does (research/ui_backdrops.md: within 1 of
// 255 at the 99th percentile). v_yw = (screen y x w, w): its ratio is the pixel's screen y (perspective-correct interpolation
// undone), where the gradient is evaluated.
static const char kTriSrc[] =
    "#ifdef VERTEX\n"
    "uniform vec4 u_mv[3]; uniform vec4 u_view; uniform vec4 u_size;\n"
    "out vec2 v_uv; out vec2 v_yw;\n"
    "void main() {\n"
    "  int i = gl_VertexID; vec2 c = vec2((i == 1 || i == 3) ? 0.5 : -0.5, (i >= 2) ? -0.5 : 0.5);\n"
    "  vec4 p = vec4(c * u_size.xy, 0.0, 1.0);\n"
    "  vec3 e = vec3(dot(u_mv[0], p), dot(u_mv[1], p), dot(u_mv[2], p));\n"
    "  float w = -e.z;\n"
    "  gl_Position = vec4(e.x * u_size.z * u_view.x + u_view.z * w, e.y * u_size.z * u_view.y + u_view.w * w, 0.0, w);\n"
    "  v_uv = vec2(c.x + 0.5, 0.5 - c.y);\n"
    "  v_yw = vec2(e.y * u_size.z, w);\n"
    "}\n"
    "#endif\n"
    "#ifdef FRAGMENT\n"
    "in vec2 v_uv; in vec2 v_yw; out vec4 o_col;\n"
    "uniform sampler2D u_tex;\n"
    "uniform vec4 u_white, u_black, u_top, u_bot;\n"
    "uniform vec4 u_misc;\n"   // pane alpha, the gradient's height
    SRGB_ENC
    "void main() {\n"
    "  vec4 t = texture(u_tex, v_uv);\n"
    "  vec3 rgb = t.r * (u_white.rgb - u_black.rgb) + u_black.rgb;\n"
    "  float a = clamp((t.a * (u_white.a - u_black.a) + u_black.a) * u_misc.x, 0.0, 1.0);\n"
    "  float y = v_yw.x / v_yw.y;\n"
    "  vec3 bg = mix(u_top.rgb, u_bot.rgb, clamp(0.5 - y / u_misc.y, 0.0, 1.0));\n"
    "  vec3 e = enc(bg);\n"
    "  o_col = vec4(clamp((enc(bg + rgb * a) - e) / max(vec3(1.0) - e, vec3(1e-4)), 0.0, 1.0), 0.0);\n"
    "}\n"
    "#endif\n";

static bool gl_init(Backdrop *b)
{
    b->p_base = gfx_gl_program(kBaseSrc, "backdrop ultimate:smash_tri base");
    b->p_tri = gfx_gl_program(kTriSrc, "backdrop ultimate:smash_tri");
    if (!b->p_base || !b->p_tri) return false;
    glGenVertexArrays(1, &b->vao);
    glGenTextures(1, &b->gtex);
    glBindTexture(GL_TEXTURE_2D, b->gtex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, (GLsizei)b->tex_w, (GLsizei)b->tex_h, 0, GL_RGBA, GL_UNSIGNED_BYTE, b->tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, 0);
    return true;
}

#ifdef SM_GPU
static void gpu_free(Backdrop *b)
{
    GfxDevice *dev = gfx_gpu_current();
    if (!dev) return;
    SDL_GPUDevice *sd = gfx_gpu_device(dev);
    if (b->g_base) gfx_program_destroy(sd, b->g_base);
    if (b->g_tri) gfx_program_destroy(sd, b->g_tri);
    if (b->g_tex) SDL_ReleaseGPUTexture(sd, b->g_tex);
    b->g_base = b->g_tri = NULL, b->g_tex = NULL;
}

static bool gpu_init(Backdrop *b)
{
    GfxDevice *dev = gfx_gpu_current();
    if (!dev || !gpu2d_compile(dev, kBaseSrc, "backdrop ultimate:smash_tri base", &b->g_base) ||
        !gpu2d_compile(dev, kTriSrc, "backdrop ultimate:smash_tri", &b->g_tri))
        return false;
    memset(&b->g_lay, 0, sizeof b->g_lay);
    gpu2d_warm(dev, b->g_base, &b->g_lay, GFX_PRIM_TRIANGLE_STRIP, 1u << G2D_ALPHA);   // (opaque output: alpha 1 over anything)
    gpu2d_warm(dev, b->g_tri, &b->g_lay, GFX_PRIM_TRIANGLE_STRIP, 1u << G2D_SCREEN);
    SDL_GPUDevice *sd = gfx_gpu_device(dev);
    SDL_GPUTextureCreateInfo ci;
    SDL_zero(ci);
    ci.type = SDL_GPU_TEXTURETYPE_2D;
    ci.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    ci.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    ci.width = b->tex_w, ci.height = b->tex_h, ci.layer_count_or_depth = 1, ci.num_levels = 1;
    b->g_tex = SDL_CreateGPUTexture(sd, &ci);
    SDL_GPUTextureRegion r;
    SDL_zero(r);
    r.texture = b->g_tex, r.w = b->tex_w, r.h = b->tex_h, r.d = 1;
    return b->g_tex && gfx_gpu_side_upload_texture(dev, &r, b->tex, (size_t)b->tex_w * b->tex_h * 4);
}
#endif

static void destroy_data(Backdrop *b)
{
    free(b->tex);
    free(b);
}

static Backdrop *ult_smash_create(char *err, size_t errlen)
{
    const bool gl = gfx_backend_is_gl();
    Backdrop *b = calloc(1, sizeof *b);
    backdrop_ult_smash_set_params(b, NULL);
    if (!load(b, err, errlen)) {
        destroy_data(b);
        return NULL;
    }
#ifdef SM_GPU
    if (!gl) {
        if (!gpu_init(b)) {
            snprintf(err, errlen, "backdrop shaders or texture failed (logged)");
            gpu_free(b);
            destroy_data(b);
            return NULL;
        }
        free(b->tex), b->tex = NULL;
        ult_smash_step(b, 0.0);
        return b;
    }
#endif
    if (!gl || !gfx_gl_guard("backdrop ultimate:smash_tri")) {
        snprintf(err, errlen, "no graphics backend for it");
        destroy_data(b);
        return NULL;
    }
    if (!gl_init(b)) {
        snprintf(err, errlen, "backdrop shaders failed to build");
        if (b->p_base) glDeleteProgram(b->p_base);
        if (b->p_tri) glDeleteProgram(b->p_tri);
        destroy_data(b);
        return NULL;
    }
    free(b->tex), b->tex = NULL;
    ult_smash_step(b, 0.0);
    return b;
}

// The game's 1920x1080 screen covers the rectangle (centred, the excess cropped): k = target pixels per layout pixel.
static f32 cover(s32 w, s32 h) { return fmaxf((f32)w / 1920.0F, (f32)h / 1080.0F); }

#ifdef SM_GPU
static void gpu_draw(Backdrop *b, s32 x, s32 y, s32 w, s32 h)
{
    GfxDevice *dev = gfx_gpu_current();
    GfxTarget *tg = NULL;
    u32 tw = 0, th = 0;
    if (!dev || !b->g_tri || !gfx_gpu_pass_active_target(dev, &tg)) return;
    gfx_target_size(tg, &tw, &th);
    if (!tw || !th) return;
    s32 old[4];
    mesh_viewport_get(old);
    mesh_viewport_reset(tw, th);
    Eff ec;
    eff_colours(b, &ec);
    const f32 k = cover(w, h), cx = (f32)x + (f32)w * 0.5F, cy = (f32)y + (f32)h * 0.5F;
    const f32 view[4] = { 2.0F * k / (f32)tw, 2.0F * k / (f32)th, 2.0F * cx / (f32)tw - 1.0F, 2.0F * cy / (f32)th - 1.0F };
    SDL_GPUGraphicsPipeline *pb = gpu2d_pipeline(dev, b->g_base, &b->g_lay, GFX_PRIM_TRIANGLE_STRIP, G2D_ALPHA);
    SDL_GPUGraphicsPipeline *pt = gpu2d_pipeline(dev, b->g_tri, &b->g_lay, GFX_PRIM_TRIANGLE_STRIP, G2D_SCREEN);
    SDL_GPURenderPass *rp = gfx_gpu_pass(dev);
    SDL_GPUCommandBuffer *cb = gfx_gpu_cmdbuf(dev);
    const s32 a = x > 0 ? x : 0, c = x + w < (s32)tw ? x + w : (s32)tw, bb = y > 0 ? y : 0, d = y + h < (s32)th ? y + h : (s32)th;
    if (rp && pb && pt && c > a && d > bb) {
        mesh_scissor(true, a, bb, c - a, d - bb);
        Gpu2DBlocks u;
        gpu2d_blocks_init(&u);
        const f32 rect[4] = { 0.0F, 0.0F, b->bg_w, b->bg_h };
        gpu2d_set(&u, b->g_base, GFX_STAGE_VERTEX, "u_rect", rect, sizeof rect);
        gpu2d_set(&u, b->g_base, GFX_STAGE_VERTEX, "u_view", view, sizeof view);
        gpu2d_set(&u, b->g_base, GFX_STAGE_FRAGMENT, "u_top", ec.top, sizeof ec.top);
        gpu2d_set(&u, b->g_base, GFX_STAGE_FRAGMENT, "u_bot", ec.bot, sizeof ec.bot);
        SDL_BindGPUGraphicsPipeline(rp, pb);
        gpu2d_push(cb, b->g_base, &u);
        SDL_DrawGPUPrimitives(rp, 4, 1, 0, 0);

        SDL_BindGPUGraphicsPipeline(rp, pt);
        const int slot = gfx_program_sampler(b->g_tri, GFX_STAGE_FRAGMENT, "u_tex");
        if (slot >= 0) {
            SDL_GPUTextureSamplerBinding sb = { b->g_tex, gfx_gpu_sampler(dev, true, false, false) };
            SDL_BindGPUFragmentSamplers(rp, (Uint32)slot, &sb, 1);
        }
        const f32 size[4] = { b->tw, b->th, b->cam, 0.0F };
        for (u32 i = 0; i < b->nvis; i++) {
            const Tri *t = &b->vis[i];
            const f32 misc[4] = { t->alpha * b->prm.alpha, b->bg_h, 0.0F, 0.0F };
            gpu2d_blocks_init(&u);
            gpu2d_set(&u, b->g_tri, GFX_STAGE_VERTEX, "u_mv", t->mv, sizeof t->mv);
            gpu2d_set(&u, b->g_tri, GFX_STAGE_VERTEX, "u_view", view, sizeof view);
            gpu2d_set(&u, b->g_tri, GFX_STAGE_VERTEX, "u_size", size, sizeof size);
            gpu2d_set(&u, b->g_tri, GFX_STAGE_FRAGMENT, "u_white", ec.white, sizeof ec.white);
            gpu2d_set(&u, b->g_tri, GFX_STAGE_FRAGMENT, "u_black", ec.black, sizeof ec.black);
            gpu2d_set(&u, b->g_tri, GFX_STAGE_FRAGMENT, "u_top", ec.top, sizeof ec.top);
            gpu2d_set(&u, b->g_tri, GFX_STAGE_FRAGMENT, "u_bot", ec.bot, sizeof ec.bot);
            gpu2d_set(&u, b->g_tri, GFX_STAGE_FRAGMENT, "u_misc", misc, sizeof misc);
            gpu2d_push(cb, b->g_tri, &u);
            SDL_DrawGPUPrimitives(rp, 4, 1, 0, 0);
        }
    }
    mesh_scissor(false, 0, 0, 0, 0);
    mesh_viewport(old[0], old[1], old[2], old[3], false);
}
#endif

static void ult_smash_draw(Backdrop *b, s32 x, s32 y, s32 w, s32 h, u8 mask, bool own_mask)
{
    (void)mask, (void)own_mask;   // (it fills the screen: the game masks nothing)
    if (w <= 0 || h <= 0) return;
#ifdef SM_GPU
    if (!b->p_tri) {
        gpu_draw(b, x, y, w, h);
        b->posed = false;
        return;
    }
#endif
    GLint vp[4], bsrc_rgb, bdst_rgb, bsrc_a, bdst_a, beq_rgb, beq_a;
    glGetIntegerv(GL_VIEWPORT, vp);
    glGetIntegerv(GL_BLEND_SRC_RGB, &bsrc_rgb), glGetIntegerv(GL_BLEND_DST_RGB, &bdst_rgb);
    glGetIntegerv(GL_BLEND_SRC_ALPHA, &bsrc_a), glGetIntegerv(GL_BLEND_DST_ALPHA, &bdst_a);
    glGetIntegerv(GL_BLEND_EQUATION_RGB, &beq_rgb), glGetIntegerv(GL_BLEND_EQUATION_ALPHA, &beq_a);
    const GLboolean blend = glIsEnabled(GL_BLEND), depth = glIsEnabled(GL_DEPTH_TEST), stencil = glIsEnabled(GL_STENCIL_TEST),
                    scissor = glIsEnabled(GL_SCISSOR_TEST), cull = glIsEnabled(GL_CULL_FACE);
    glViewport(x, y, w, h);
    glDisable(GL_BLEND), glDisable(GL_DEPTH_TEST), glDisable(GL_CULL_FACE), glDisable(GL_SCISSOR_TEST), glDisable(GL_STENCIL_TEST);
    glBindVertexArray(b->vao);
    Eff ec;
    eff_colours(b, &ec);
    const f32 k = cover(w, h);
    const f32 view[4] = { 2.0F * k / (f32)w, 2.0F * k / (f32)h, 0, 0 };

    glUseProgram(b->p_base);
    glUniform4fv(glGetUniformLocation(b->p_base, "u_view"), 1, view);
    glUniform4f(glGetUniformLocation(b->p_base, "u_rect"), 0.0F, 0.0F, b->bg_w, b->bg_h);
    glUniform4fv(glGetUniformLocation(b->p_base, "u_top"), 1, ec.top);
    glUniform4fv(glGetUniformLocation(b->p_base, "u_bot"), 1, ec.bot);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);

    const GLuint p = b->p_tri;
    glUseProgram(p);
    glEnable(GL_BLEND);
    glBlendEquation(GL_FUNC_ADD);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_COLOR);
    glUniform4fv(glGetUniformLocation(p, "u_view"), 1, view);
    glUniform4f(glGetUniformLocation(p, "u_size"), b->tw, b->th, b->cam, 0.0F);
    glUniform4fv(glGetUniformLocation(p, "u_white"), 1, ec.white);
    glUniform4fv(glGetUniformLocation(p, "u_black"), 1, ec.black);
    glUniform4fv(glGetUniformLocation(p, "u_top"), 1, ec.top);
    glUniform4fv(glGetUniformLocation(p, "u_bot"), 1, ec.bot);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, b->gtex);
    glUniform1i(glGetUniformLocation(p, "u_tex"), 0);
    const GLint u_mv = glGetUniformLocation(p, "u_mv"), u_misc = glGetUniformLocation(p, "u_misc");
    for (u32 i = 0; i < b->nvis; i++) {
        glUniform4fv(u_mv, 3, b->vis[i].mv);
        glUniform4f(u_misc, b->vis[i].alpha * b->prm.alpha, b->bg_h, 0.0F, 0.0F);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }
    b->posed = false;

    glBindTexture(GL_TEXTURE_2D, 0);
    glBindVertexArray(0);
    glUseProgram(0);
    glViewport(vp[0], vp[1], vp[2], vp[3]);
    glBlendEquationSeparate((GLenum)beq_rgb, (GLenum)beq_a);
    glBlendFuncSeparate((GLenum)bsrc_rgb, (GLenum)bdst_rgb, (GLenum)bsrc_a, (GLenum)bdst_a);
    if (!blend) glDisable(GL_BLEND);
    if (depth) glEnable(GL_DEPTH_TEST);
    if (stencil) glEnable(GL_STENCIL_TEST);
    if (scissor) glEnable(GL_SCISSOR_TEST);
    if (cull) glEnable(GL_CULL_FACE);
}

static void ult_smash_destroy(Backdrop *b)
{
    if (!b) return;
#ifdef SM_GPU
    if (!b->p_tri) {
        gpu_free(b);
        destroy_data(b);
        return;
    }
#endif
    glDeleteTextures(1, &b->gtex);
    glDeleteVertexArrays(1, &b->vao);
    glDeleteProgram(b->p_base);
    glDeleteProgram(b->p_tri);
    destroy_data(b);
}

// The colour: UltSmashParams (backdrop_ult_smash.h; the character select panel's "Ultimate triangles" group). The game's picture is
// red light only; with `on`, the params' colours (sRGB) replace the layouts' (linear in the shader).
static f32 lin1(f32 c) { c = c < 0.0F ? 0.0F : c > 1.0F ? 1.0F : c; return c <= 0.04045F ? c / 12.92F : powf((c + 0.055F) / 1.055F, 2.4F); }

void backdrop_ult_smash_set_params(Backdrop *b, const UltSmashParams *p)
{
    static const UltSmashParams kGame = { .bright = 1.0F, .alpha = 1.0F, .speed = 1.0F, .spin = 1.0F, .drift = 1.0F, .size = 1.0F,
                                          .density = 1.0F, .spread = 1.0F, .fov = CAM_FOVY_HALF * 2.0F };
    if (p != &b->prm) b->prm = p ? *p : kGame;
    b->prm.fov = fminf(fmaxf(b->prm.fov, 5.0F), 120.0F);
    b->cam = 540.0F / tanf(b->prm.fov * 0.5F * 0.017453292F);
}

const BackdropDesc backdrop_ult_smash = {
    .id = "ultimate:smash_tri",
    .game = MGAME_ULTIMATE,
    .title = "Ultimate Smash mode",
    .create = ult_smash_create,
    .step = ult_smash_step,
    .draw = ult_smash_draw,
    .destroy = ult_smash_destroy,
};
