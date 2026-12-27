// nighttv.c — see nighttv.h.
#include "nighttv.h"
#include "nightex.h"
#include "nightvar.h"
#include "victoryfx.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "mesh.h"
#ifdef SM_GPU
#include "cssgpu.h"
#endif

// The Random button's hexagon (ui/csslattice.c random_poly at the default cell shape, aspect 0.72), in units of its half width: corners left and
// right, the slanted ends short. Its bounding box is the TV's screen buffer.
#define HEX_HH 0.42776F              // the half height
#define HEX_SH 0.82222F              // the top and bottom edges' half length
#define BUF_W 1024u                  // the screen buffer: the hexagon's box, 2 : 2 HEX_HH
#define BUF_H 438u
#define PMAX 420
#define HEX_HH_STR "0.42776"
#define PV 9                         // corners a piece has at most (a triangle cut by the hexagon)

static const f32 kHex[6][2] = { { 1.0F, 0.0F }, { HEX_SH, HEX_HH }, { -HEX_SH, HEX_HH }, { -1.0F, 0.0F }, { -HEX_SH, -HEX_HH }, { HEX_SH, -HEX_HH } };

// --- the switch and the timeline -------------------------------------------------------------------------------------------------------

bool nighttv_enabled(void)
{
    static s32 on = -1;
    if (on < 0) {
        const char *e = getenv("SM_NIGHT_HEXTV");
        on = e && (e[0] == '0' || e[0] == '1') ? e[0] == '1' : NTV_DEFAULT_ON;
    }
    return on != 0;
}

bool nighttv_on(const FSession *s) { return s && nighttv_enabled() && session_night(&s->st) && !s->st.cine_end; }

static f32 clamp01(f32 v) { return v < 0.0F ? 0.0F : v > 1.0F ? 1.0F : v; }
static f32 smooth01(f32 x) { x = clamp01(x); return x * x * (3.0F - 2.0F * x); }

f32 nighttv_wire_fade(f32 since) { return 1.0F - smooth01((since - (f32)NTV_WIRE_FADE_AT) / (f32)NTV_WIRE_FADE_TICKS); }

f32 nighttv_front(f32 rtick)
{
    if (rtick < (f32)NTV_SWEEP_DELAY) return -10.0F;
    const f32 u = clamp01((rtick - (f32)NTV_SWEEP_DELAY) / (f32)NTV_SWEEP_TICKS);
    return NTV_FRONT_FROM + (NTV_FRONT_TO - NTV_FRONT_FROM) * u;   // (a straight line: the front keeps its pace)
}

// --- the pieces: the hexagon cut into jittered triangles --------------------------------------------------------------------------------

typedef struct TvPiece {
    s32 n;
    f32 p[PV][2];
    f32 c[2];        // the centroid
    f32 rot, scale;  // where it starts: the scatter
    u32 border;      // bit i: edge i (corner i to i + 1) lies on the hexagon's outline
} TvPiece;

static struct {
    bool built;
    u32 key;
    s32 np;
    TvPiece pc[PMAX];
} P;

static u32 hash32(u32 x)
{
    x ^= x >> 16, x *= 0x7FEB352Du, x ^= x >> 15, x *= 0x846CA68Bu, x ^= x >> 16;
    return x;
}
static f32 hashf(u32 x) { return (f32)(hash32(x) >> 8) / 16777216.0F; }

// Sutherland-Hodgman against the convex hexagon (corners in order; `sgn` the winding).
static s32 clip_hex(const f32 in[][2], s32 n, f32 out[][2], f32 sgn)
{
    f32 a[16][2], b[16][2];
    memcpy(a, in, (size_t)n * sizeof a[0]);
    for (s32 e = 0; e < 6 && n > 0; e++) {
        const f32 *p0 = kHex[e], *p1 = kHex[(e + 1) % 6];
        const f32 ex = p1[0] - p0[0], ey = p1[1] - p0[1];
        s32 m = 0;
        for (s32 i = 0; i < n; i++) {
            const f32 *u = a[i], *v = a[(i + 1) % n];
            const f32 du = sgn * (ex * (u[1] - p0[1]) - ey * (u[0] - p0[0])), dv = sgn * (ex * (v[1] - p0[1]) - ey * (v[0] - p0[0]));
            if (du >= 0.0F && m < 15) b[m][0] = u[0], b[m][1] = u[1], m++;
            if ((du >= 0.0F) != (dv >= 0.0F) && m < 15) {
                const f32 t = du / (du - dv);
                b[m][0] = u[0] + (v[0] - u[0]) * t, b[m][1] = u[1] + (v[1] - u[1]) * t, m++;
            }
        }
        memcpy(a, b, (size_t)m * sizeof a[0]);
        n = m;
    }
    memcpy(out, a, (size_t)n * sizeof a[0]);
    return n;
}

static void add_piece(const f32 tri[3][2], f32 sgn, u32 seed)
{
    f32 q[16][2];
    const s32 n = clip_hex(tri, 3, q, sgn);
    if (n < 3 || n > PV || P.np >= PMAX) return;
    f32 area = 0.0F, cx = 0.0F, cy = 0.0F;
    for (s32 i = 0; i < n; i++) {
        const f32 *a = q[i], *b = q[(i + 1) % n];
        area += a[0] * b[1] - b[0] * a[1], cx += a[0], cy += a[1];
    }
    if (fabsf(area) < 2e-4F) return;
    TvPiece *pc = &P.pc[P.np++];
    memset(pc, 0, sizeof *pc);
    pc->n = n, pc->c[0] = cx / (f32)n, pc->c[1] = cy / (f32)n;
    for (s32 i = 0; i < n; i++) pc->p[i][0] = q[i][0], pc->p[i][1] = q[i][1];
    for (s32 i = 0; i < n; i++) {   // an edge on the outline: both ends on one of the hexagon's edges
        const f32 *a = q[i], *b = q[(i + 1) % n];
        for (s32 e = 0; e < 6; e++) {
            const f32 *p0 = kHex[e], *p1 = kHex[(e + 1) % 6];
            const f32 ex = p1[0] - p0[0], ey = p1[1] - p0[1], l = sqrtf(ex * ex + ey * ey);
            const f32 da = fabsf(ex * (a[1] - p0[1]) - ey * (a[0] - p0[0])) / l, db = fabsf(ex * (b[1] - p0[1]) - ey * (b[0] - p0[0])) / l;
            if (da < 2e-4F && db < 2e-4F) pc->border |= 1u << i;
        }
    }
    pc->rot = (hashf(seed ^ 0x51u) * 2.0F - 1.0F) * NTV_ROT_MAX;
    pc->scale = NTV_SCALE_LO + (NTV_SCALE_HI - NTV_SCALE_LO) * hashf(seed ^ 0xA3u);
}

static void build_pieces(u32 key)
{
    memset(&P, 0, sizeof P);
    P.built = true, P.key = key;
    enum { NX = 14, NY = 6 };
    static f32 g[NY + 1][NX + 1][2];
    const f32 cw = 2.0F / (f32)NX, ch = 2.0F * HEX_HH / (f32)NY;
    for (s32 j = 0; j <= NY; j++)
        for (s32 i = 0; i <= NX; i++) {
            const u32 h = key ^ (u32)(j * 31 + i) * 2654435761u;
            f32 x = -1.0F + cw * (f32)i, y = -HEX_HH + ch * (f32)j;
            if (i > 0 && i < NX) x += (hashf(h ^ 0x11u) - 0.5F) * 0.7F * cw;
            if (j > 0 && j < NY) y += (hashf(h ^ 0x22u) - 0.5F) * 0.7F * ch;
            g[j][i][0] = x, g[j][i][1] = y;
        }
    // the hexagon's winding (the sign of its area) for the clip's inside test
    f32 ar = 0.0F;
    for (s32 i = 0; i < 6; i++) ar += kHex[i][0] * kHex[(i + 1) % 6][1] - kHex[(i + 1) % 6][0] * kHex[i][1];
    const f32 sgn = ar > 0.0F ? 1.0F : -1.0F;
    for (s32 j = 0; j < NY; j++)
        for (s32 i = 0; i < NX; i++) {
            const f32 *a = g[j][i], *b = g[j][i + 1], *c = g[j + 1][i + 1], *d = g[j + 1][i];
            const u32 h = key ^ (u32)(j * 977 + i * 13) * 40503u;
            if (hash32(h) & 1u) {
                f32 t0[3][2] = { { a[0], a[1] }, { b[0], b[1] }, { c[0], c[1] } }, t1[3][2] = { { a[0], a[1] }, { c[0], c[1] }, { d[0], d[1] } };
                add_piece(t0, sgn, h ^ 1u), add_piece(t1, sgn, h ^ 2u);
            } else {
                f32 t0[3][2] = { { a[0], a[1] }, { b[0], b[1] }, { d[0], d[1] } }, t1[3][2] = { { b[0], b[1] }, { c[0], c[1] }, { d[0], d[1] } };
                add_piece(t0, sgn, h ^ 3u), add_piece(t1, sgn, h ^ 4u);
            }
        }
}

// --- the screen buffer: the fighters in their idle pose ------------------------------------------------------------------------------------

static struct {
    bool showing, cmd;   // cmd: the picture command drew this frame
    const FSession *s;
    u32 rtick, match, seed;
    MeshTarget *tgt;
    bool drawn;
} D;

typedef struct Who { s32 port, game, kind, costume; } Who;

// The viewport of the fighter `i` of `n` others, or (i < 0) the winner's: in the buffer's pixels, origin the lower left.
static void layout(s32 i, s32 n, s32 r[4])
{
    const f32 W = (f32)BUF_W, H = (f32)BUF_H;
    if (i < 0) {   // the winner: the right, nearly the buffer's height
        r[0] = (s32)(W * 0.52F), r[1] = (s32)(H * 0.03F), r[2] = (s32)(W * 0.38F), r[3] = (s32)(H * 0.94F);
        return;
    }
    const s32 cols = n > 3 ? 3 : n < 1 ? 1 : n;   // the others: smaller, left, side by side (up to three, then a second row of what is left)
    const s32 row = i / cols, col = i % cols, rows = (n + cols - 1) / cols;
    const f32 x0 = W * 0.08F, x1 = W * 0.52F, cw = (x1 - x0) / (f32)cols, hh = H * (rows > 1 ? 0.46F : 0.62F);
    r[0] = (s32)(x0 + cw * (f32)col), r[2] = (s32)cw;
    r[3] = (s32)hh, r[1] = (s32)(H * 0.5F - hh * 0.5F * (f32)rows + hh * (f32)(rows - 1 - row));
}

static s32 who_list(const FSession *s, Who *w, s32 max)
{
    s32 n = 0;
    const u32 win = s->st.stats.winner;
    for (s32 p = 0; p < SESSION_MAX_PLAYERS && n < max; p++) {   // the winner first, then the rest in port order
        const MatchSlot *sl = &s->st.desc.slot[p];
        if (!sl->active || (u32)p != win) continue;
        w[n++] = (Who){ p, sl->game, sl->kind, sl->costume < 0 ? 0 : sl->costume };
    }
    for (s32 p = 0; p < SESSION_MAX_PLAYERS && n < max; p++) {
        const MatchSlot *sl = &s->st.desc.slot[p];
        if (!sl->active || (u32)p == win) continue;
        w[n++] = (Who){ p, sl->game, sl->kind, sl->costume < 0 ? 0 : sl->costume };
    }
    return n;
}

bool nighttv_showing(void) { return D.showing; }

void nighttv_pre_frame(Models *m, const FSession *s)
{
    D.showing = D.cmd = false;
    if (!m || !s || s->st.phase != SESSION_RESULTS || !nighttv_on(s) || nightvar_pick(s) != NV_HEXTV) return;
    D.s = s, D.rtick = s->st.timer;
    const u32 key = hash32(s->st.seed * 0x9E3779B1u ^ (s->st.match_count + 7u) * 0x85EBCA6Bu);
    if (!P.built || P.key != key) build_pieces(key);
    if (nighttv_front((f32)D.rtick) < -1.0F) {   // (before the front starts: nothing yet; the screen is the black ground and the lingering wireframe)
        D.showing = true, D.drawn = false;
        return;
    }
    if (!D.tgt) D.tgt = mesh_target_create(BUF_W, BUF_H);
    if (!D.tgt) return;
    Who w[SESSION_MAX_PLAYERS];
    const s32 n = who_list(s, w, SESSION_MAX_PLAYERS);
    mesh_target_begin(D.tgt, 0.0F, 0.0F, 0.0F);
    for (s32 i = 0; i < n; i++) {
        s32 r[4];
        layout(i - 1, n - 1, r);
        if (i > 0 && i - 1 >= 6) break;   // (a crowd: the first six others)
        mesh_viewport(r[0], r[1], r[2], r[3], true);
        const f32 yaw = (f32)D.rtick * NTV_SPIN / 60.0F + 55.0F * (f32)w[i].port + (i == 0 ? 20.0F : 0.0F);
        models_draw_wait_lit(m, w[i].game, w[i].kind, w[i].costume, yaw, (f32)r[2], (f32)r[3]);
    }
    mesh_viewport_reset(BUF_W, BUF_H);
    mesh_target_end(D.tgt);
    D.showing = true, D.drawn = true;
}

// --- the composite ---------------------------------------------------------------------------------------------------------------------------

#ifdef SM_GPU
static const char *const kPieceGLSL =
    "#ifdef VERTEX\n"
    "uniform vec4 u_c0;\nuniform vec4 u_c1;\nuniform vec4 u_c2;\nuniform vec4 u_c3;\nuniform vec4 u_c4;\n"
    "uniform vec4 u_m;    // corners, the outline's edges (bits), the turn, the scale\n"
    "uniform vec4 u_cc;   // the centroid, the opacity, the interior seams' strength\n"
    "uniform vec4 u_h;    // the hexagon's centre (UI units), UI units per its half width, the line's width (its half widths)\n"
    "uniform vec4 u_x;    // the UI -> NDC transform\n"
    "out vec2 v_p;\n"
    "vec2 P(int i) {\n"
    "  vec4 q = i < 2 ? u_c0 : i < 4 ? u_c1 : i < 6 ? u_c2 : i < 8 ? u_c3 : u_c4;\n"
    "  return (i & 1) == 0 ? q.xy : q.zw;\n"
    "}\n"
    "void main() {\n"
    "  int t = gl_VertexID / 3, k = gl_VertexID - t * 3, n = int(u_m.x + 0.5);\n"
    "  if (t > n - 3) { gl_Position = vec4(0.0, 0.0, 2.0, 1.0); v_p = vec2(0.0); return; }\n"
    "  vec2 p = P(k == 0 ? 0 : t + k);\n"
    "  float c = cos(u_m.z), s = sin(u_m.z);\n"
    "  vec2 d = (p - u_cc.xy) * u_m.w;\n"
    "  d = vec2(c * d.x - s * d.y, s * d.x + c * d.y);\n"
    "  vec2 ui = u_h.xy + (u_cc.xy + d) * u_h.z;\n"
    "  gl_Position = vec4(ui * u_x.xy + u_x.zw, 0.0, 1.0);\n"
    "  v_p = p;\n"
    "}\n"
    "#endif\n"
    "#ifdef FRAGMENT\n"
    "in vec2 v_p;\n"
    "uniform vec4 u_c0;\nuniform vec4 u_c1;\nuniform vec4 u_c2;\nuniform vec4 u_c3;\nuniform vec4 u_c4;\n"
    "uniform vec4 u_m;\nuniform vec4 u_cc;\nuniform vec4 u_h;\n"
    "uniform vec4 u_t;    // the buffer's texel (uv), the buffer's v flip, -\n"
    "uniform vec4 u_col;\n"
    "uniform sampler2D u_buf;\n"
    "layout(location = 0) out vec4 o;\n"
    "vec2 P(int i) {\n"
    "  vec4 q = i < 2 ? u_c0 : i < 4 ? u_c1 : i < 6 ? u_c2 : i < 8 ? u_c3 : u_c4;\n"
    "  return (i & 1) == 0 ? q.xy : q.zw;\n"
    "}\n"
    "float seg(vec2 p, vec2 a, vec2 b) {\n"
    "  vec2 ab = b - a;\n"
    "  float t = clamp(dot(p - a, ab) / max(dot(ab, ab), 1e-9), 0.0, 1.0);\n"
    "  return length(p - a - ab * t);\n"
    "}\n"
    "float lum(vec2 uv) { vec3 c = texture(u_buf, uv).rgb; return dot(c, vec3(0.30, 0.59, 0.11)); }\n"
    "void main() {\n"
    "  int n = int(u_m.x + 0.5), mask = int(u_m.y + 0.5);\n"
    "  float dB = 1e9, dI = 1e9;\n"
    "  for (int i = 0; i < 9; i++) {\n"
    "    if (i >= n) break;\n"
    "    float d = seg(v_p, P(i), P(i + 1 >= n ? 0 : i + 1));\n"
    "    if (((mask >> i) & 1) == 1) dB = min(dB, d); else dI = min(dI, d);\n"
    "  }\n"
    "  float w = u_h.w;\n"
    "  float lb = 1.0 - smoothstep(0.5 * w, w, dB);\n"
    "  float li = (1.0 - smoothstep(0.4 * w, 0.9 * w, dI)) * u_cc.w;\n"
    "  float vd = (v_p.y + " HEX_HH_STR ") / (2.0 * " HEX_HH_STR ");\n"
    "  vec2 uv = vec2((v_p.x + 1.0) * 0.5, u_t.z > 0.5 ? 1.0 - vd : vd);\n"
    "  vec2 e = u_t.xy * 1.2;\n"
    "  float c0 = lum(uv), gx = lum(uv + vec2(e.x, 0.0)) - lum(uv - vec2(e.x, 0.0)), gy = lum(uv + vec2(0.0, e.y)) - lum(uv - vec2(0.0, e.y));\n"
    "  float g = length(vec2(gx, gy));\n"
    "  float lines = smoothstep(0.05, 0.22, g);\n"
    "  float scan = 0.88 + 0.12 * sin(v_p.y * 330.0);\n"
    "  vec3 screen = vec3(0.012, 0.030, 0.045) + u_col.rgb * (lines * 0.95 + c0 * 0.16) * scan;\n"
    "  vec3 rgb = screen + vec3(0.55, 0.85, 1.0) * lb + u_col.rgb * li * 0.5;\n"
    "  float a = u_cc.z;\n"
    "  o = vec4(rgb * a, a);\n"
    "}\n"
    "#endif\n";

static struct { bool tried, ready; CgProg prog; } G;

static bool gpu_init(void)
{
    if (G.ready) return true;
    if (G.tried) return false;
    G.tried = true;
    if (!cg_dev() || !cg_init() || !cg_compile(&G.prog, kPieceGLSL, false, NULL, "night hex tv")) {
        SDL_Log("nighttv: the shader didn't build");
        return false;
    }
    cg_warm(&G.prog, CG_PREMUL, gfx_gpu_screen_format(cg_dev()), SDL_GPU_TEXTUREFORMAT_INVALID);
    G.ready = true;
    return true;
}
#endif

void nighttv_draw(const UiCmd *c, const f32 xform[4], u32 fb_w, u32 fb_h)
{
    (void)c;
#ifdef SM_GPU
    if (!D.showing || !D.s) return;
    D.cmd = true;
    const f32 front = nighttv_front((f32)D.rtick);
    // what is left of the stage's wireframe: first, under the TV
    victoryfx_wire_night(D.s, (f32)(VT_GAME_TICKS + 1u + D.rtick), front, fb_w, fb_h);
    if (!D.drawn || !D.tgt || !P.built || !gpu_init()) return;
    GfxDevice *dev = cg_dev();
    SDL_GPUTextureFormat cf, df;
    if (!dev || !gfx_gpu_pass_formats(dev, &cf, &df)) return;
    SDL_GPUGraphicsPipeline *pl = cg_pipeline(&G.prog, CG_PREMUL, cf, df, false);
    // the visible UI space (the window's shape), the hexagon in it: as wide as NTV_FIT_W of it, and no taller than NTV_FIT_H
    const f32 ux0 = (-1.0F - xform[2]) / xform[0], ux1 = (1.0F - xform[2]) / xform[0];
    const f32 ya = (-1.0F - xform[3]) / xform[1], yb = (1.0F - xform[3]) / xform[1], uy0 = ya < yb ? ya : yb, uy1 = ya < yb ? yb : ya;
    const f32 vw = ux1 - ux0, vh = uy1 - uy0;
    f32 hw = 0.5F * NTV_FIT_W * vw;
    if (hw * HEX_HH * 2.0F > NTV_FIT_H * vh) hw = NTV_FIT_H * vh / (2.0F * HEX_HH);
    const f32 hx = 0.5F * (ux0 + ux1), hy = 0.5F * (uy0 + uy1);
    const f32 pxk = vh > 0.0F ? (f32)fb_h / vh : 1.0F;   // pixels per UI unit
    const f32 line = 2.0F / (hw * pxk);                   // a 2 px line, in half widths
    const f32 x4[4] = { xform[0], xform[1], xform[2], xform[3] };
    const f32 col[4] = { 0.35F, 0.78F, 1.0F, 1.0F }, tx[4] = { 1.0F / (f32)BUF_W, 1.0F / (f32)BUF_H, 1.0F, 0.0F };
    const f32 hh4[4] = { hx, hy, hw, line };
    for (s32 i = 0; i < P.np; i++) {
        const TvPiece *pc = &P.pc[i];
        // the piece's place on the screen's diagonal: where the front reaches it
        const f32 sx = hx + pc->c[0] * hw, sy = hy + pc->c[1] * hw;
        const f32 q = ((sx - ux0) + (sy - uy0)) / (vw + vh);
        const f32 e = smooth01((front - q) / NTV_PIECE_BAND);
        if (e <= 0.0F) continue;
        f32 cc[20] = { 0 };   // the corners, two to a vec4 (u_c0 .. u_c4)
        for (s32 k = 0; k < pc->n; k++) cc[2 * k] = pc->p[k][0], cc[2 * k + 1] = pc->p[k][1];
        const f32 m[4] = { (f32)pc->n, (f32)pc->border, pc->rot * (1.0F - e), pc->scale + (1.0F - pc->scale) * e };
        const f32 cz[4] = { pc->c[0], pc->c[1], e, 1.0F - e };
        Gpu2DBlocks u;
        gpu2d_blocks_init(&u);
        static const char *const kC[5] = { "u_c0", "u_c1", "u_c2", "u_c3", "u_c4" };
        for (s32 k = 0; k < 5; k++) cg_set(&u, &G.prog, kC[k], cc + 4 * k, 16);
        cg_set(&u, &G.prog, "u_m", m, 16), cg_set(&u, &G.prog, "u_cc", cz, 16), cg_set(&u, &G.prog, "u_h", hh4, 16), cg_set(&u, &G.prog, "u_x", x4, 16);
        cg_set(&u, &G.prog, "u_t", tx, 16), cg_set(&u, &G.prog, "u_col", col, 16);
        CgTex t[1] = { { "u_buf", (SDL_GPUTexture *)mesh_target_native(D.tgt), true, false } };
        cg_draw(&G.prog, pl, &u, t, 1, NULL, (u32)((pc->n - 2) * 3));
    }
#else
    (void)xform, (void)fb_w, (void)fb_h;
#endif
}

void nighttv_shutdown(void)
{
    mesh_target_destroy(D.tgt);
    memset(&D, 0, sizeof D);
    memset(&P, 0, sizeof P);
#ifdef SM_GPU
    if (G.ready) cg_destroy(&G.prog);
    memset(&G, 0, sizeof G);
#endif
}

// The results' first frame has no picture command yet (the session's list is the match's last: the results' own is emitted by the next tick), so the
// lingering wireframe would drop out for that one frame (a blank flash at the handoff): drawn here, in the same place.
void nighttv_bridge_draw(u32 fb_w, u32 fb_h)
{
#ifdef SM_GPU
    if (!D.showing || D.cmd || !D.s) return;
    victoryfx_wire_night(D.s, (f32)(VT_GAME_TICKS + 1u + D.rtick), -10.0F, fb_w, fb_h);
#else
    (void)fb_w, (void)fb_h;
#endif
}
