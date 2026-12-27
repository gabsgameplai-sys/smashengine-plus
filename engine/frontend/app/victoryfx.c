// victoryfx.c — see victoryfx.h.
#include "victoryfx.h"
#include "strandfn.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "gfx.h"
#include "meshwire.h"
#include "nighttv.h"
#include "ui/vtrans.h"
#ifdef SM_GPU
#include "css/cssgpu.h"
#endif

// ---- the tunables (the look; the timing is ui/vtrans.h's) -------------------------------------------------------------
// R is the stage's radius (the 70th percentile of the edges' middles' distance from its centre in x and z), t the drift's
// progress 0..1 (vtrans.h VT_START to VT_DARK_AT). Every edge (a cut edge's pieces together, about the whole edge's middle,
// so it stays one straight line) leaves its true place (the wireframe is the stage exactly as the burst opens) with its own
// random linear and angular velocity (a hash of the edge: the same on every frame and machine), both decaying to rest.
#define VFX_V_MIN 0.25F         // an edge's travel by the time it rests, at least this x R ...
#define VFX_V_MAX 0.6F          // ... at most this x R (a random direction on the sphere)
#define VFX_SPIN_MAX 2.5F       // an edge's turn by the time it rests, up to this (radians), about a random axis
#define VFX_MOTION_EASE 2.5F    // the ease-out's rate k in (1 - e^(-k t)) / (1 - e^-k): fastest as the burst opens, then at rest
#define VFX_GRAVITY 0.0F        // a fall added over the drift, x R (0: none)
#define VFX_ORIGIN_MARGIN 1.15F // the KO's point held within the stage's centre +- this x R in x and z when it is behind the camera (the burst)
#define VFX_SHRINK_TO 0.4F      // an edge's length at the end, as a fraction of its own (shrinking about its middle, a cut edge whole)
#define VFX_THIN_TO 0.7F        // the lines' width at the end, as a fraction
#define VFX_FADE_START 0.45F    // the lines' alpha fades from this point of the drift to 0 at its end
#define VFX_CUT_LEN 0.30F       // an edge longer than this on screen (NDC y units: 0.30 = 15% of the height) is cut ...
#define VFX_CUT_MAX 4u          // ... into at most this many pieces
#define VFX_PIECES_MAX 40000u   // pieces at most (8.6 MB of vertices)
#define VFX_BURST_EDGE 1.1F     // the burst's centre, the KO's screen point, is held within this of the screen (NDC; off
                                // screen it keeps its direction from the middle, so the circle comes in from that side)
// The cloth look (SM_WIRE_CLOTH, default VFX_CLOTH_DEFAULT; 0 keeps the old straight lines): every edge a soft, tapered strand in the
// flag's style (app/flag.c: a gaussian ribbon over a wide haze, thinning to a wisp, with breaks and split strands that peel and weave),
// additive so it glows where strands overlap, plus a scatter of faint strands across the screen. The motion never rests (a slow drift
// added to the ease-out, the strands fluttering on the clock), and nothing flickers.
#define VFX_CLOTH_DEFAULT 0   // (off since 2026-12-20, the player's "revert ... to when it was a wireframe and not the squiggly lines": the straight lines; $SM_WIRE_CLOTH=1 brings the cloth back)
#define VFX_CLOTH_W 11.0F        // a strand's quad, across, in the line width's units (the strand's body is a gaussian inside it)
#define VFX_CLOTH_DRIFT 0.10F   // the drift's speed that goes on past the ease-out's rest, x the burst's travel per drift length (VT_DRIFT_TICKS)
#define VFX_CLOTH_SHRINK 2.0F   // the edges' shrink rate (1 / drift lengths): it approaches VFX_SHRINK_TO and never holds
#define VFX_CLOTH_BRIGHT 0.8F   // the strands' brightness
#define VFX_MIST_W 27.0F        // a scattered strand's quad, across, in the line width's units (wide: it has room to wave)
#define VFX_MIST_N 120u         // the scattered strands
#define VFX_MIST_ALPHA 0.5F    // their brightness, as a fraction of the stage's strands'
#define VFX_MIST_DRIFT 0.018F   // how fast they travel (screens a second, a random direction and speed up to this)
#define VFX_STR_(x) #x
#define VFX_STR(x) VFX_STR_(x)

// The frozen copy over the wireframe (premultiplied alpha), with a hole: a circle of radius u_k.z around the KO's screen
// point u_k.xy (NDC, aspect-corrected distance) with a soft edge u_k.w, where it is transparent. u_k2: aspect, brightness.
// The capture is natural (row 0 the top): v flipped as the canvas blit's (cssgpu.c).
static const char *const kCopyGLSL =
    "#ifdef VERTEX\n"
    "out vec2 v_uv;\n"
    "void main() { vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2)); v_uv = p; gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0); }\n"
    "#endif\n"
    "#ifdef FRAGMENT\n"
    "in vec2 v_uv;\n"
    "uniform sampler2D u_src;\n"
    "uniform vec4 u_k;    // the circle's centre (NDC x, y), its radius, its soft edge (screen-height units)\n"
    "uniform vec4 u_k2;   // aspect, brightness, -, -\n"
    "layout(location = 0) out vec4 o;\n"
    "void main() {\n"
    "  vec3 c = texture(u_src, vec2(v_uv.x, 1.0 - v_uv.y)).rgb * u_k2.y;\n"
    "  float d = length((v_uv * 2.0 - 1.0 - u_k.xy) * vec2(u_k2.x, 1.0));\n"
    "  float a = smoothstep(u_k.z - u_k.w, u_k.z, d);\n"
    "  o = vec4(c * a, a);\n"
    "}\n"
    "#endif\n";

// One piece of the light mode's photo (vtrans.h VtPiece): the quad of the screen rectangle u_r (u0, v0, u1, v1; v down) of the frozen
// copy, moved by u_p.xy, turned u_p.z (about its centre, the turn done in screen-height units so a square stays one) and scaled
// u_s.xy, at opacity u_s.z; u_s.w the aspect. Premultiplied.
static const char *const kQuadGLSL =
    "#ifdef VERTEX\n"
    "uniform vec4 u_r;\n"
    "uniform vec4 u_p;\n"
    "uniform vec4 u_s;\n"
    "out vec2 v_uv;\n"
    "void main() {\n"
    "  vec2 c = vec2(float(gl_VertexID == 1 || gl_VertexID == 4 || gl_VertexID == 5), float(gl_VertexID == 2 || gl_VertexID == 3 || gl_VertexID == 5));\n"
    "  v_uv = vec2(mix(u_r.x, u_r.z, c.x), mix(u_r.y, u_r.w, c.y));\n"
    "  vec2 mid = vec2(u_r.x + u_r.z, u_r.y + u_r.w) * 0.5 + u_p.xy, size = vec2(u_r.z - u_r.x, u_r.w - u_r.y) * u_s.xy;\n"
    "  vec2 l = (c - 0.5) * size * vec2(u_s.w, 1.0);\n"
    "  float cs = cos(u_p.z), sn = sin(u_p.z);\n"
    "  l = vec2(l.x * cs - l.y * sn, l.x * sn + l.y * cs);\n"
    "  vec2 uv = mid + vec2(l.x / u_s.w, l.y);\n"
    "  gl_Position = vec4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, 0.0, 1.0);\n"
    "}\n"
    "#endif\n"
    "#ifdef FRAGMENT\n"
    "in vec2 v_uv;\n"
    "uniform sampler2D u_src;\n"
    "uniform vec4 u_s;\n"
    "layout(location = 0) out vec4 o;\n"
    "void main() { o = vec4(texture(u_src, v_uv).rgb * u_s.z, u_s.z); }\n"
    "#endif\n";


// The wireframe in world space: one quad (6 vertices) per piece, its middle and half vector in world units, its whole
// edge's middle (the pivot), the corner (along, across) and the edge's seed. With the drift's progress (u_p.x, 0..1) the
// edge moves by its own random velocity and turns by its own random angular velocity about its pivot, both eased out
// (fastest as the burst opens, then at rest); the length shrinks about the pivot, the width thins and the alpha fades at the
// end. Drawn through this frame's camera (u_vp), under the live frame: perspective and depth stay real. Additive.
static const char *const kWireGLSL =
    "#ifdef VERTEX\n"
    "layout(location = 0) in vec3 a_mid;    // world\n"
    "layout(location = 1) in vec3 a_half;   // world\n"
    "layout(location = 2) in vec3 a_vtx;    // along, across, seed\n"
    "layout(location = 3) in vec3 a_pivot;  // the whole edge's middle, world\n"
    "layout(location = 4) in vec2 a_seg;    // this piece's span along its whole edge, 0..1\n"
    "uniform mat4 u_vp;\n"
    "uniform vec4 u_c;    // -, -, -, the stage's radius R\n"
    "uniform vec4 u_p;    // drift 0..1, opacity, aspect, width (px)\n"
    "uniform vec4 u_px;   // NDC per pixel (x, y), the stage centre's clip w, -\n"
    "uniform vec4 u_f;    // the night hex TV's lingering wireframe: linger (1: no drift fade), a global opacity, the sweep's front (q), its band\n"
    "out float v_a;\n"
    "out float v_across;\n"
    "out float v_q;\n"
    "out float v_along;\nout vec2 v_seg;\nout float v_seed;\nout float v_am;\n"
    "float h1(float s) { return fract(sin(s * 78.233 + 1.7) * 43758.5453); }\n"
    "vec3 sphere(float a, float b) { float z = 2.0 * a - 1.0, r = sqrt(max(1.0 - z * z, 0.0)), p = 6.2832 * b; return vec3(r * cos(p), z, r * sin(p)); }\n"
    "vec3 turn(vec3 v, vec3 k, float a) { float c = cos(a), s = sin(a); return v * c + cross(k, v) * s + k * dot(k, v) * (1.0 - c); }\n"
    "void main() {\n"
    "  float t = u_p.x, asp = u_p.z, s = a_vtx.z, R = u_c.w;\n"
    "#ifdef CLOTH\n"   // (t runs on past 1: the ease-out's rest is a slow drift, never a stop)
    "  float ease = (1.0 - exp(-MOTION_EASE * min(t, 1.0))) / (1.0 - exp(-MOTION_EASE)) + CLOTH_DRIFT * t;\n"
    "#else\n"
    "  float ease = (1.0 - exp(-MOTION_EASE * t)) / (1.0 - exp(-MOTION_EASE));\n"
    "#endif\n"
    "  vec3 move = sphere(h1(s + 0.11), h1(s + 0.19)) * mix(V_MIN, V_MAX, h1(s + 0.23)) * R * ease;\n"
    "  move.y -= GRAVITY * R * t * t;\n"
    "  vec3 ax = sphere(h1(s + 0.37), h1(s + 0.41));\n"
    "  float ang = SPIN_MAX * h1(s + 0.47) * ease;\n"
    "#ifdef CLOTH\n"
    "  float k = SHRINK_TO + (1.0 - SHRINK_TO) * exp(-CLOTH_SHRINK * t);\n"
    "#else\n"
    "  float k = mix(1.0, SHRINK_TO, smoothstep(0.0, 1.0, t));\n"
    "#endif\n"   // (the whole edge shrinks about its middle: a cut one stays one line)
    "  vec3 m = a_pivot + move + turn(a_mid - a_pivot, ax, ang) * k;\n"
    "  vec3 hv = turn(a_half, ax, ang) * k;\n"
    "  vec4 c0 = u_vp * vec4(m - hv, 1.0), c1 = u_vp * vec4(m + hv, 1.0);\n"
    "  v_across = a_vtx.y, v_along = a_vtx.x, v_seg = a_seg, v_seed = a_vtx.z;\n"
    "  v_am = 1.0 + 1.8 * smoothstep(0.12, 0.7, length((c1.xy / c1.w - c0.xy / c0.w) * vec2(u_p.z, 1.0)) / max(a_seg.y - a_seg.x, 0.05));\n"
    "  if (c0.w < 1e-3 || c1.w < 1e-3) { gl_Position = vec4(0.0, 0.0, 2.0, 1.0); v_a = 0.0; return; }\n"   // behind the camera
    "  vec2 n0 = c0.xy / c0.w, n1 = c1.xy / c1.w;\n"
    "  vec2 dd = (n1 - n0) * vec2(asp, 1.0);\n"
    "  dd = length(dd) > 1e-6 ? normalize(dd) : vec2(1.0, 0.0);\n"
    "  vec4 c = a_vtx.x < 0.0 ? c0 : c1;\n"
    "#ifdef CLOTH\n"
    "  float wpx = u_p.w * clamp(u_px.z / c.w, 0.6, 4.0) * CLOTH_W;\n"
    "#else\n"
    "  float wpx = u_p.w * clamp(u_px.z / c.w, 0.6, 4.0) * mix(1.0, THIN_TO, t);\n"
    "#endif\n"
    "  vec2 off = vec2(-dd.y, dd.x) * a_vtx.y * wpx * 0.5 * u_px.y;\n"
    "  gl_Position = vec4(c.xy + vec2(off.x / asp, off.y) * c.w, c.z, c.w);\n"
    "  v_a = u_p.y * mix(1.0 - smoothstep(FADE_START, 1.0, t), 1.0, u_f.x) * u_f.y;\n"
    "  vec2 nd = c.xy / c.w;\n"
    "  v_q = ((nd.x + 1.0) * 0.5 * asp + (1.0 - nd.y) * 0.5) / (asp + 1.0);\n"   // (the screen's diagonal, 0 at the top left to 1 at the bottom right)
    "}\n"
    "#endif\n"
    "#ifdef FRAGMENT\n"
    "in float v_a;\n"
    "in float v_across;\n"
    "in float v_q;\n"
    "in float v_along;\nin vec2 v_seg;\nin float v_seed;\nin float v_am;\n"
    "uniform vec4 u_col;\n"
    "uniform vec4 u_f;\n"
    "uniform vec4 u_t;    // the clock in seconds, -, -, -\n"
    "layout(location = 0) out vec4 o;\n"
    VFX_STRAND_FN
    "void main() {\n"
    "#ifdef CLOTH\n"
    "  vec2 st = strand(mix(v_seg.x, v_seg.y, v_along * 0.5 + 0.5), v_across, v_seed, u_t.x, 0.8, v_am);\n"
    "  float a = v_a * st.x * CLOTH_BRIGHT * (1.0 - smoothstep(0.0, 1.0, (u_f.z - v_q) / max(u_f.w, 0.001)));\n"
    "  vec3 c = mix(u_col.rgb, vec3(1.0), clamp(st.y, 0.0, 1.0) * 0.7);\n"
    "  o = vec4(c * a, a);\n"
    "#else\n"
    "  float k = 1.0 - abs(v_across);\n"
    "  float a = v_a * (0.35 + 0.65 * k) * (1.0 - smoothstep(0.0, 1.0, (u_f.z - v_q) / max(u_f.w, 0.001)));\n"
    "  vec3 c = mix(u_col.rgb, vec3(1.0), k * k * 0.6);\n"
    "  o = vec4(c * a, a);\n"
    "#endif\n"
    "}\n"
    "#endif\n";
// (the tunables into the shader)
static const char *const kWireDefs =
    "#define V_MIN " VFX_STR(VFX_V_MIN) "\n#define V_MAX " VFX_STR(VFX_V_MAX) "\n"
    "#define SPIN_MAX " VFX_STR(VFX_SPIN_MAX) "\n#define MOTION_EASE " VFX_STR(VFX_MOTION_EASE) "\n"
    "#define GRAVITY " VFX_STR(VFX_GRAVITY) "\n#define SHRINK_TO " VFX_STR(VFX_SHRINK_TO) "\n"
    "#define THIN_TO " VFX_STR(VFX_THIN_TO) "\n#define FADE_START " VFX_STR(VFX_FADE_START) "\n";
static const char *const kClothDefs =
    "#define CLOTH 1\n#define V_MIN " VFX_STR(VFX_V_MIN) "\n#define V_MAX " VFX_STR(VFX_V_MAX) "\n"
    "#define SPIN_MAX " VFX_STR(VFX_SPIN_MAX) "\n#define MOTION_EASE " VFX_STR(VFX_MOTION_EASE) "\n"
    "#define GRAVITY " VFX_STR(VFX_GRAVITY) "\n#define SHRINK_TO " VFX_STR(VFX_SHRINK_TO) "\n"
    "#define THIN_TO " VFX_STR(VFX_THIN_TO) "\n#define FADE_START " VFX_STR(VFX_FADE_START) "\n"
    "#define CLOTH_W " VFX_STR(VFX_CLOTH_W) "\n#define CLOTH_DRIFT " VFX_STR(VFX_CLOTH_DRIFT) "\n"
    "#define CLOTH_SHRINK " VFX_STR(VFX_CLOTH_SHRINK) "\n#define CLOTH_BRIGHT " VFX_STR(VFX_CLOTH_BRIGHT) "\n";

// The scattered strands: no vertex buffer, VFX_MIST_N strands of 6 vertices from gl_VertexID. Each is a screen-space strand (a random
// place, length and turn, slowly drifting along a random direction and wrapping, fading in and out near the screen's edge so nothing
// pops), drawn with the same body as the stage's. u_t: the clock in seconds, the match's seed, the aspect, the strand's half width in NDC y.
static const char *const kMistGLSL =
    "#ifdef VERTEX\n"
    "uniform vec4 u_t;\n"
    "uniform vec4 u_p;    // the stage strands' opacity (the same fade), drift fade-in 0..1, -, -\n"
    "out float v_along;\nout float v_across;\nout float v_seed;\nout float v_a;\nout float v_q;\n"
    "float h1(float s) { return fract(sin(s * 78.233 + 1.7) * 43758.5453); }\n"
    "void main() {\n"
    "  int i = gl_VertexID / 6, c = gl_VertexID % 6;\n"
    "  float cx = float(c == 1 || c == 4 || c == 5), cy = float(c == 2 || c == 3 || c == 5);\n"
    "  float s = float(i) * 0.618 + u_t.y;\n"
    "  float ang = 6.2832 * h1(s + 0.3) + 0.2 * sin(u_t.x * 0.23 + s);\n"
    "  float ma = 6.2832 * h1(s + 0.7), sp = MIST_DRIFT * (0.3 + 0.7 * h1(s + 0.8));\n"
    "  vec2 p = fract(vec2(h1(s + 0.1), h1(s + 0.2)) + vec2(cos(ma), sin(ma)) * sp * u_t.x);\n"
    "  float edge = smoothstep(0.0, 0.14, p.x) * smoothstep(0.0, 0.14, 1.0 - p.x) * smoothstep(0.0, 0.14, p.y) * smoothstep(0.0, 0.14, 1.0 - p.y);\n"
    "  float len = 0.35 + 0.9 * h1(s + 0.5) * h1(s + 0.55);\n"
    "  vec2 dir = vec2(cos(ang), sin(ang)), mid = p * 2.0 - 1.0;\n"
    "  vec2 ax = dir * len * (cx - 0.5), nz = vec2(-dir.y, dir.x) * (cy * 2.0 - 1.0) * u_t.w;\n"
    "  vec2 q = mid + ax + nz;\n"
    "  gl_Position = vec4(mid.x + (ax.x + nz.x) / u_t.z, q.y, 0.0, 1.0);\n"
    "  v_along = cx * 2.0 - 1.0, v_across = cy * 2.0 - 1.0, v_seed = s;\n"
    "  v_a = u_p.x * edge * (0.45 + 0.55 * h1(s + 0.9)) * MIST_ALPHA;\n"
    "  v_q = ((gl_Position.x * 0.5 + 0.5) * u_t.z + (0.5 - q.y * 0.5)) / (u_t.z + 1.0);\n"
    "}\n"
    "#endif\n"
    "#ifdef FRAGMENT\n"
    "in float v_along;\nin float v_across;\nin float v_seed;\nin float v_a;\nin float v_q;\n"
    "uniform vec4 u_t;\nuniform vec4 u_col;\nuniform vec4 u_f;\n"
    "layout(location = 0) out vec4 o;\n"
    VFX_STRAND_FN
    "void main() {\n"
    "  vec2 st = strand(v_along * 0.5 + 0.5, v_across, v_seed, u_t.x, 0.42, 2.4);\n"
    "  float a = v_a * st.x * CLOTH_BRIGHT * (1.0 - smoothstep(0.0, 1.0, (u_f.z - v_q) / max(u_f.w, 0.001)));\n"
    "  o = vec4(mix(u_col.rgb, vec3(1.0), clamp(st.y, 0.0, 1.0) * 0.5) * a, a);\n"
    "}\n"
    "#endif\n";
static const char *const kMistDefs =
    "#define MIST_DRIFT " VFX_STR(VFX_MIST_DRIFT) "\n#define MIST_ALPHA " VFX_STR(VFX_MIST_ALPHA) "\n#define CLOTH_BRIGHT " VFX_STR(VFX_CLOTH_BRIGHT) "\n";

typedef struct WireVert {
    f32 mid[3], half[3];
    f32 vtx[3];
    f32 pivot[3];   // the whole edge's middle (a cut edge's pieces turn together)
    f32 seg[2];     // this piece's span along its whole edge, 0..1 (the cloth look's strand runs the whole edge)
} WireVert;

static struct {
    bool tried, ready;
    u32 key_match;
    u64 key_tick;          // the decided tick (a rollback's other decision: everything again)
    bool edges, failed;    // the wireframe is built (at the first transition frame) / a capture failed (draw live)
    bool light;            // this decision's transition is the light mode's (vtrans.h): read once, at the decision
    bool shot;             // light: the freeze frame is in the copy (taken once, at VT_START)
    u32 nedges;
#ifdef SM_GPU
    CgProg copy, wire, quad, cloth, mist;
    SDL_GPUBuffer *vb;
#endif
    f32 vp[16];            // the camera of the last frame drawn (meshwire_view_proj: followed live through the burst)
    f32 centre[4];         // the stage's centre (x, y, z) and radius, from the edges' middles
    f32 origin[4];         // the KO's point held near the stage (x, y, z: the burst's centre when the point is behind the camera) and R
    f32 ko[3];             // where the fighter whose KO decided the match went out (world), from the decided state
    s32 ko_port;           // that fighter's port (-1: none found, the stage's centre stands in)
    u64 cap_ns;
} V;

// The cloth look's switch: $SM_WIRE_CLOTH=0|1 over VFX_CLOTH_DEFAULT (read once).
static f32 smoothstep_f(f32 a, f32 b, f32 x)
{
    const f32 t = x <= a ? 0.0F : x >= b ? 1.0F : (x - a) / (b - a);
    return t * t * (3.0F - 2.0F * t);
}

static bool wire_cloth(void)
{
    static s32 on = -1;
    if (on < 0) {
        const char *e = getenv("SM_WIRE_CLOTH");
        on = e && *e ? atoi(e) != 0 : VFX_CLOTH_DEFAULT;
    }
    return on != 0;
}

#ifdef SM_GPU
static bool init(void)
{
    if (V.ready) return true;
    if (V.tried) return false;
    V.tried = true;
    GfxDevice *dev = cg_dev();
    if (!dev || !cg_init()) return false;
    const bool cl = wire_cloth();
    // (the tunables go in front of the source: cg_compile's extra defines are a 256-byte line)
    static char wsrc[16384], msrc[8192];
    snprintf(wsrc, sizeof wsrc, "%s%s", cl ? kClothDefs : kWireDefs, kWireGLSL);
    snprintf(msrc, sizeof msrc, "%s%s", kMistDefs, kMistGLSL);
    if (!cg_compile(&V.copy, kCopyGLSL, false, NULL, "victory copy") || !cg_compile(&V.wire, wsrc, false, NULL, "victory wire") ||
        !cg_compile(&V.quad, kQuadGLSL, false, NULL, "victory photo") || (cl && !cg_compile(&V.mist, msrc, false, NULL, "victory mist"))) {
        SDL_Log("victoryfx: the shaders didn't build; the match's end draws live");
        return false;
    }
    GfxVertexLayout *l = &V.wire.lay;
    V.wire.has_lay = true;
    l->nbuffers = 1;
    l->buffer[0].pitch = sizeof(WireVert);
    l->nattrs = 5;
    l->attr[0].location = 0, l->attr[0].offset = offsetof(WireVert, mid), l->attr[0].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3;
    l->attr[1].location = 1, l->attr[1].offset = offsetof(WireVert, half), l->attr[1].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3;
    l->attr[2].location = 2, l->attr[2].offset = offsetof(WireVert, vtx), l->attr[2].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3;
    l->attr[3].location = 3, l->attr[3].offset = offsetof(WireVert, pivot), l->attr[3].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3;
    l->attr[4].location = 4, l->attr[4].offset = offsetof(WireVert, seg), l->attr[4].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
    const SDL_GPUTextureFormat scr = gfx_gpu_screen_format(dev), none = SDL_GPU_TEXTUREFORMAT_INVALID;
    cg_warm(&V.copy, CG_PREMUL, scr, none);   // (with and without the screen's depth: cg_warm)
    cg_warm(&V.wire, CG_ONE_ONE, scr, none);
    cg_warm(&V.quad, CG_PREMUL, scr, none);
    if (cl) cg_warm(&V.mist, CG_ONE_ONE, scr, none);
    V.ready = true;
    return true;
}
#endif

// This machine's light / dark choice for a new decision: the synced day / night (session_night: day is light); $SM_VTRANS_LIGHT=0|1 forces
// a mode here (development: this machine's own draw only).
static bool light_mode(const FSession *s)
{
    const char *e = getenv("SM_VTRANS_LIGHT");
    if (e && (e[0] == '0' || e[0] == '1')) return e[0] == '1';
    return !session_night(&s->st) && vtrans_day_classic();   // (the photo pieces are the old day screen's: the wireframe by day too, vtrans_day_classic)
}

static bool decided(const FSession *s) { return s && s->st.phase == SESSION_MATCH && s->st.timer > 0; }

// Where the fighter whose KO decided the match went out, from the decided state (synced: the same on every peer, read
// once at the first decided frame): the player eliminated last (MatchStats.out_order == nout), its fighter body's position
// (the body stays where it went out: the stock rules take it out of play there, at the blast line or below the stage).
static void ko_read(const FSession *s)
{
    V.ko_port = -1;
    const MatchStats *m = &s->st.stats;
    for (s32 q = 0; q < SESSION_MAX_PLAYERS && m->nout; q++)
        if (s->st.desc.slot[q].active && m->out_order[q] == m->nout) V.ko_port = q;
    const World *w = &s->sim.world;
    const Entity *e = V.ko_port >= 0 ? player_active_c(w, V.ko_port) : NULL;
    for (s32 i = 0; !e && V.ko_port >= 0 && i < w->nentities; i++)
        if (w->entities[i].fighter.port == V.ko_port && (w->entities[i].kind == SM_KIND_FIGHTER || w->entities[i].kind == SM_KIND_NONE)) e = &w->entities[i];
    if (e) V.ko[0] = e->posture.pos.x, V.ko[1] = e->posture.pos.y, V.ko[2] = e->posture.pos.z;
    else V.ko_port = -1;
}

s32 victoryfx_mode(const FSession *s, bool allowed)
{
    if (!allowed || gfx_backend_is_gl() || !decided(s)) {
        V.edges = V.failed = false, V.key_match = 0, V.key_tick = 0;
        return VFX_LIVE;
    }
    const u64 dt = s->st.tick >= s->st.timer ? s->st.tick - s->st.timer : 0;
    if (V.key_match != s->st.match_count || V.key_tick != dt) {   // a new decision (or a rollback's other one): all again
        V.key_match = s->st.match_count, V.key_tick = dt;
        V.edges = V.failed = false;
        V.shot = false;
        V.light = light_mode(s);   // (read here once: a toggle during the transition changes nothing)
        ko_read(s);
    }
    if (s->st.cine_end) return VFX_LIVE;   // (the MLG final blow: the stage bursts into faces over the theme's background instead, stagemod_burst_draw)
    if (s->st.end_kind != VTE_ENGINE) return VFX_LIVE;   // (the stage game's own end: the frame stays live under its wipe, app/gameend.c)
    if (V.failed || s->st.timer < VT_START) return VFX_LIVE;   // (the victory lap's first second: the live game, no cost)
    if (V.light) return V.shot ? VFX_FROZEN : VFX_CAPTURE;     // light: the frame of VT_START taken once, then held
    // the live frame into the copy while any of it shows (the burst; the debug frame-only mode: to the dark); then the edges alone
    const u32 until = vtrans_frame_only() ? VT_DARK_AT : VT_LAP_END;
    if (s->st.timer < until || !V.edges) return VFX_CAPTURE;
    return VFX_FROZEN;
}

#ifdef SM_GPU
static void reopen_screen(GfxDevice *dev, bool clear_depth)
{
    GfxPassDesc pd = { 0 };
    pd.depth_load = clear_depth ? GFX_LOAD_CLEAR : GFX_LOAD_LOAD;
    pd.clear_depth = 1.0F;
    pd.keep_depth = true;
    gfx_pass_begin(dev, &pd);
}
#endif

bool victoryfx_capture_begin(u32 w, u32 h)
{
#ifdef SM_GPU
    GfxDevice *dev = cg_dev();
    if (!dev || !init()) {
        V.failed = true;
        return false;
    }
    V.cap_ns = SDL_GetTicksNS();
    gfx_pass_end(dev);
    if (!gfx_gpu_screen_capture_begin(dev)) {
        V.failed = true;
        reopen_screen(dev, false);
        return false;
    }
    reopen_screen(dev, true);
    if (V.light) return true;                    // (light: no wireframe to record)
    if (V.edges) meshwire_begin_camera(w, h);   // (the edges are built: the live camera alone, every frame)
    else meshwire_begin(w, h, 30000);
    return true;
#else
    (void)w, (void)h;
    V.failed = true;
    return false;
#endif
}

static u32 hash32(u32 x)
{
    x ^= x >> 16, x *= 0x7FEB352Du, x ^= x >> 15, x *= 0x846CA68Bu, x ^= x >> 16;
    return x;
}

static u32 pieces_of(const MeshWireEdge *e, f32 asp)
{
    const f32 dx = (e->b[0] - e->a[0]) * asp, dy = e->b[1] - e->a[1];
    const f32 len = sqrtf(dx * dx + dy * dy);
    if (len <= VFX_CUT_LEN) return 1u;
    const u32 k = (u32)(len / VFX_CUT_LEN) + 1u;
    return k > VFX_CUT_MAX ? VFX_CUT_MAX : k;
}

static int by_f32(const void *a, const void *b)
{
    const f32 x = *(const f32 *)a, y = *(const f32 *)b;
    return x < y ? -1 : x > y ? 1 : 0;
}

static void stage_centre(const MeshWireEdge *e, u32 n, f32 out[4])
{
    enum { SAMPLES = 4096 };
    static f32 xs[SAMPLES], ys[SAMPLES], zs[SAMPLES], ds[SAMPLES];
    out[0] = out[1] = out[2] = 0.0F, out[3] = 1.0F;
    if (!n) return;
    const u32 step = n > SAMPLES ? n / SAMPLES : 1u;
    u32 m = 0;
    for (u32 i = 0; i < n && m < SAMPLES; i += step, m++)
        xs[m] = (e[i].wa[0] + e[i].wb[0]) * 0.5F, ys[m] = (e[i].wa[1] + e[i].wb[1]) * 0.5F, zs[m] = (e[i].wa[2] + e[i].wb[2]) * 0.5F;
    for (u32 i = 0; i < m; i++) ds[i] = 0.0F;
    qsort(xs, m, sizeof *xs, by_f32), qsort(ys, m, sizeof *ys, by_f32), qsort(zs, m, sizeof *zs, by_f32);
    out[0] = xs[m / 2], out[1] = ys[m / 2], out[2] = zs[m / 2];
    u32 k = 0;
    for (u32 i = 0; i < n && k < SAMPLES; i += step, k++) {
        const f32 dx = (e[i].wa[0] + e[i].wb[0]) * 0.5F - out[0], dz = (e[i].wa[2] + e[i].wb[2]) * 0.5F - out[2];
        ds[k] = sqrtf(dx * dx + dz * dz);
    }
    qsort(ds, k, sizeof *ds, by_f32);
    out[3] = k ? ds[k * 7 / 10] : 1.0F;
    if (out[3] <= 1e-3F) out[3] = 1.0F;
}

// The KO's point held within the stage's centre +- VFX_ORIGIN_MARGIN R in x and z (and R in y): the burst's centre when the
// KO's own point is behind the camera; no KO: the stage's centre.
static void ko_held(void)
{
    const f32 *c = V.centre, R = V.centre[3];
    const f32 *p = V.ko_port >= 0 ? V.ko : c;
    const f32 mx = VFX_ORIGIN_MARGIN * R;
    V.origin[0] = p[0] < c[0] - mx ? c[0] - mx : p[0] > c[0] + mx ? c[0] + mx : p[0];
    V.origin[1] = p[1] < c[1] - R ? c[1] - R : p[1] > c[1] + R ? c[1] + R : p[1];
    V.origin[2] = p[2] < c[2] - mx ? c[2] - mx : p[2] > c[2] + mx ? c[2] + mx : p[2];
    V.origin[3] = R;
}

// The burst's centre now: the KO's point through the camera of this frame (it tracks a live camera), held within
// VFX_BURST_EDGE of the screen keeping its direction from the middle (a KO off screen opens from that side).
static void burst_at(f32 out[2])
{
    const f32 *v = V.vp, *q = V.ko_port >= 0 ? V.ko : V.centre;
    f32 cw = v[3] * q[0] + v[7] * q[1] + v[11] * q[2] + v[15];
    if (cw <= 1e-4F) {   // (behind the camera: the held origin instead)
        q = V.origin;
        cw = v[3] * q[0] + v[7] * q[1] + v[11] * q[2] + v[15];
    }
    f32 x = 0.0F, y = 0.0F;
    if (cw > 1e-4F) x = (v[0] * q[0] + v[4] * q[1] + v[8] * q[2] + v[12]) / cw, y = (v[1] * q[0] + v[5] * q[1] + v[9] * q[2] + v[13]) / cw;
    const f32 big = fabsf(x) > fabsf(y) ? fabsf(x) : fabsf(y);
    if (big > VFX_BURST_EDGE) x *= VFX_BURST_EDGE / big, y *= VFX_BURST_EDGE / big;
    out[0] = x, out[1] = y;
}

void victoryfx_capture_end(u32 w, u32 h)
{
    (void)w, (void)h;
#ifdef SM_GPU
    GfxDevice *dev = cg_dev();
    const MeshWireEdge *e = NULL;
    u32 tris = 0, uniq = 0;
    u32 n = V.light ? 0u : meshwire_end(&e, &tris, &uniq);
    if (V.failed || !dev) return;
    gfx_pass_end(dev);
    gfx_gpu_screen_capture_end(dev);
    reopen_screen(dev, false);
    if (V.light) {   // the freeze frame is in the copy: from here it is held (victoryfx_mode), drawn whole by victoryfx_draw
        V.shot = V.edges = true, V.nedges = 0;
        SDL_Log("victoryfx: light mode: the frame frozen at the transition's start (decided at tick %llu), %ux%u", (unsigned long long)V.key_tick + 1ull, w, h);
        return;
    }
    // this frame's camera (the live one, followed through the burst); a frame that drew no retained mesh keeps the last
    f32 vp[16];
    if (meshwire_view_proj(vp)) memcpy(V.vp, vp, sizeof vp);
    if (V.edges) return;   // (built at the first transition frame: the stage is static in the world)
    // the wireframe's vertex buffer, once
    if (V.vb) SDL_ReleaseGPUBuffer(gfx_gpu_device(dev), V.vb), V.vb = NULL;
    V.nedges = 0;
    // The stage's centre: the median of the edges' middles in x and z (the backdrop's far geometry doesn't drag it), the
    // radius their 70th percentile of distance from it in the floor plane; then the KO's point held near it.
    stage_centre(e, n, V.centre);
    ko_held();
    // Edges stay whole; one longer than VFX_CUT_LEN on screen is cut into at most VFX_CUT_MAX pieces (so a long floor edge
    // spreads with the lattice instead of moving as one stick).
    const f32 asp = h ? (f32)w / (f32)h : 1.0F;
    u32 npieces = 0;
    for (u32 i = 0; i < n; i++) npieces += pieces_of(&e[i], asp);
    if (npieces > VFX_PIECES_MAX) npieces = VFX_PIECES_MAX;
    WireVert *vv = npieces ? malloc(sizeof *vv * 6 * npieces) : NULL;
    if (vv) {
        static const f32 kCorner[6][2] = { { -1, -1 }, { 1, -1 }, { 1, 1 }, { -1, -1 }, { 1, 1 }, { -1, 1 } };
        u32 np = 0;
        for (u32 i = 0; i < n && np < npieces; i++) {
            const u32 k = pieces_of(&e[i], asp);
            for (u32 j = 0; j < k && np < npieces; j++, np++) {   // (equal steps in world space: a straight line's are on screen too)
                const f32 t0 = (f32)j / (f32)k, t1 = (f32)(j + 1) / (f32)k;
                f32 pa[3], pb[3];
                for (u32 c = 0; c < 3; c++)
                    pa[c] = e[i].wa[c] + (e[i].wb[c] - e[i].wa[c]) * t0, pb[c] = e[i].wa[c] + (e[i].wb[c] - e[i].wa[c]) * t1;
                const f32 seed = (f32)(hash32(i * 2654435761u + 0x5EEDu) >> 8) / 16777216.0F;   // (the edge's: its pieces turn alike)
                for (u32 c = 0; c < 6; c++)
                    vv[np * 6 + c] = (WireVert){ { (pa[0] + pb[0]) * 0.5F, (pa[1] + pb[1]) * 0.5F, (pa[2] + pb[2]) * 0.5F },
                                                 { (pb[0] - pa[0]) * 0.5F, (pb[1] - pa[1]) * 0.5F, (pb[2] - pa[2]) * 0.5F },
                                                 { kCorner[c][0], kCorner[c][1], seed },
                                                 { (e[i].wa[0] + e[i].wb[0]) * 0.5F, (e[i].wa[1] + e[i].wb[1]) * 0.5F, (e[i].wa[2] + e[i].wb[2]) * 0.5F },
                                                 { t0, t1 } };
            }
        }
        const u32 bytes = (u32)(sizeof *vv * 6 * np);
        SDL_GPUBufferCreateInfo ci;
        SDL_zero(ci);
        ci.usage = SDL_GPU_BUFFERUSAGE_VERTEX;
        ci.size = bytes;
        V.vb = bytes ? SDL_CreateGPUBuffer(gfx_gpu_device(dev), &ci) : NULL;
        if (V.vb && gfx_gpu_side_upload_buffer(dev, V.vb, 0, vv, bytes)) V.nedges = np;
        free(vv);
    }
    V.edges = true;
    SDL_Log("victoryfx: the transition's first frame (decided at tick %llu) (%ux%u); wireframe %u pieces of %u edges (%u unique, %u triangles, %u edges of another camera left out), stage centre (%.1f, %.1f, %.1f) radius %.1f; the KO P%d at (%.1f, %.1f, %.1f) held, %.1f ms",
            (unsigned long long)V.key_tick + 1ull, w, h, V.nedges, n, uniq, tris, meshwire_skipped(), (double)V.centre[0], (double)V.centre[1],
            (double)V.centre[2], (double)V.centre[3], (int)V.ko_port + 1, (double)V.origin[0], (double)V.origin[1], (double)V.origin[2],
            (double)(SDL_GetTicksNS() - V.cap_ns) * 1e-6);
#endif
}

#ifdef SM_GPU
// The edges (V.vb) through the last camera: drift 0..1, opacity; linger: no drift fade, the whole faded by `gfade` instead; front: the diagonal
// sweep's position (v_q's units, below -1: none) that clears the edges it has passed within NTV_CLEAR_BAND.
// since: the ticks since the decision (the GAME! timer + alpha): the cloth look's clock and drift (which run on past the drift's end).
static void wire_draw(SDL_GPUTextureFormat cf, SDL_GPUTextureFormat df, u32 w, u32 h, f32 drift, f32 opacity, bool linger, f32 gfade, f32 front, f32 since)
{
    if (!V.ready || opacity * gfade <= 0.0F) return;
    const bool cloth = wire_cloth();
    const f32 hh = h ? (f32)h : 1.0F, asp = w && h ? (f32)w / hh : 1.0F;
    const f32 tdrift = (since - (f32)VT_START) / (f32)VT_DRIFT_TICKS;   // (unclamped: the cloth look's drift goes on)
    const f32 sec = since / 60.0F;
    const f32 col[4] = { 0.35F, 0.78F, 1.0F, 1.0F }, fr[4] = { linger ? 1.0F : 0.0F, gfade, front, NTV_CLEAR_BAND };
    if (V.vb && V.nedges) {
        Gpu2DBlocks wu;
        gpu2d_blocks_init(&wu);
        const f32 p[4] = { cloth ? (tdrift < 0.0F ? 0.0F : tdrift) : drift, opacity, asp, hh >= 1000.0F ? 2.0F : 1.5F };
        const f32 *m = V.vp, *c = V.centre;
        const f32 cw = m[3] * c[0] + m[7] * c[1] + m[11] * c[2] + m[15];   // (the stage centre's clip w: the width's reference)
        const f32 px[4] = { w ? 2.0F / (f32)w : 0.0F, 2.0F / hh, cw > 1e-3F ? cw : 1.0F, 0 };
        const f32 tt[4] = { sec, 0, 0, 0 };
        cg_set(&wu, &V.wire, "u_vp", V.vp, 64), cg_set(&wu, &V.wire, "u_c", V.origin, 16);
        cg_set(&wu, &V.wire, "u_p", p, 16), cg_set(&wu, &V.wire, "u_px", px, 16), cg_set(&wu, &V.wire, "u_col", col, 16), cg_set(&wu, &V.wire, "u_f", fr, 16);
        if (cloth) cg_set(&wu, &V.wire, "u_t", tt, 16);
        SDL_GPUBufferBinding vb = { V.vb, 0 };
        cg_draw(&V.wire, cg_pipeline(&V.wire, CG_ONE_ONE, cf, df, false), &wu, NULL, 0, &vb, V.nedges * 6);
    }
    if (cloth) {   // the scattered strands, over the stage's: the same fade (the drift's, or the linger's), in over the first fifth of the drift
        Gpu2DBlocks mu;
        gpu2d_blocks_init(&mu);
        const f32 t01 = tdrift < 0.0F ? 0.0F : tdrift;
        const f32 fade = (linger ? 1.0F : 1.0F - smoothstep_f(VFX_FADE_START, 1.0F, t01)) * smoothstep_f(0.0F, 0.2F, t01);
        const f32 p[4] = { opacity * gfade * fade, 0, 0, 0 };
        const f32 tt[4] = { sec, (f32)(V.key_match & 0xFFFFu) * 0.7371F, asp, (hh >= 1000.0F ? 2.0F : 1.5F) * VFX_MIST_W * 0.5F * 2.0F / hh };
        cg_set(&mu, &V.mist, "u_t", tt, 16), cg_set(&mu, &V.mist, "u_p", p, 16), cg_set(&mu, &V.mist, "u_col", col, 16), cg_set(&mu, &V.mist, "u_f", fr, 16);
        cg_draw(&V.mist, cg_pipeline(&V.mist, CG_ONE_ONE, cf, df, false), &mu, NULL, 0, NULL, VFX_MIST_N * 6u);
    }
}

bool victoryfx_wire_ready(const FSession *s)
{
    return s && V.vb && V.nedges && V.ready && !V.light && V.key_match == s->st.match_count;
}

void victoryfx_wire_night(const FSession *s, f32 since, f32 front, u32 w, u32 h)
{
    if (!victoryfx_wire_ready(s)) return;
    SDL_GPUTextureFormat cf, df;
    if (!gfx_gpu_pass_formats(cg_dev(), &cf, &df)) return;
    wire_draw(cf, df, w, h, 1.0F, 1.0F, true, nighttv_wire_fade(since), front, since);
}
#else
bool victoryfx_wire_ready(const FSession *s) { (void)s; return false; }
void victoryfx_wire_night(const FSession *s, f32 since, f32 front, u32 w, u32 h) { (void)s, (void)since, (void)front, (void)w, (void)h; }
#endif

void victoryfx_draw(const FSession *s, f32 alpha, u32 w, u32 h)
{
#ifdef SM_GPU
    if (!V.edges || !V.ready || !decided(s) || s->st.timer < VT_START) return;
    GfxDevice *dev = cg_dev();
    SDL_GPUTexture *cap = gfx_gpu_screen_capture(dev, NULL, NULL);
    SDL_GPUTextureFormat cf, df;
    if (!gfx_gpu_pass_formats(dev, &cf, &df)) return;
    const f32 hh = h ? (f32)h : 1.0F, asp = w && h ? (f32)w / hh : 1.0F;
    if (V.light) {   // the held frame, whole (a radius below zero: no hole), until the results open under its pieces
        if (!cap || !V.shot) return;
        Gpu2DBlocks u;
        gpu2d_blocks_init(&u);
        const f32 k[4] = { 0.0F, 0.0F, -1.0F, 0.001F }, k2[4] = { asp, 1.0F, 0, 0 };
        cg_set(&u, &V.copy, "u_k", k, 16), cg_set(&u, &V.copy, "u_k2", k2, 16);
        CgTex t = { "u_src", cap, true, false };
        cg_draw(&V.copy, cg_pipeline(&V.copy, CG_PREMUL, cf, df, false), &u, &t, 1, NULL, 3);
        return;
    }
    VtFrame f = vtrans_at(s->st.timer, alpha);
    // The night hex TV experiment (nighttv.h): the wireframe lingers at rest and fades slowly (a function of the ticks since the decision), past the
    // drift's end and into the results (victoryfx_wire_night)
    const bool linger = nighttv_on(s) && !vtrans_frame_only();
    const f32 since = (f32)s->st.timer + (alpha < 0.0F ? 0.0F : alpha > 1.0F ? 1.0F : alpha);
    if (linger && f.phase == VT_DARK) f.wire = 1.0F, f.drift = 1.0F;
    // the wireframe first, under the copy (the screen holds the dark clear colour: the world isn't drawn)
    if (f.wire > 0.0F) wire_draw(cf, df, w, h, f.drift, f.wire, linger, linger ? nighttv_wire_fade(since) : 1.0F, -10.0F, since);
    // then the frozen copy over it, opening in a circle from the KO's screen point (the radius at 1 covers the farthest
    // corner and the soft edge)
    if (!cap || (f.burst >= 1.0F && f.copy >= 1.0F) || f.phase == VT_DARK) return;
    f32 at[2];
    burst_at(at);
    f32 far = 0.0F;
    for (s32 i = 0; i < 4; i++) {
        const f32 dx = ((i & 1) ? 1.0F : -1.0F) - at[0], dy = ((i & 2) ? 1.0F : -1.0F) - at[1];
        const f32 d = sqrtf(dx * dx * asp * asp + dy * dy);
        far = d > far ? d : far;
    }
    Gpu2DBlocks u;
    gpu2d_blocks_init(&u);
    const f32 k[4] = { at[0], at[1], f.burst * (far + VT_BURST_SOFT), VT_BURST_SOFT };
    const f32 k2[4] = { asp, f.copy, 0, 0 };
    cg_set(&u, &V.copy, "u_k", k, 16), cg_set(&u, &V.copy, "u_k2", k2, 16);
    CgTex t = { "u_src", cap, true, false };
    cg_draw(&V.copy, cg_pipeline(&V.copy, CG_PREMUL, cf, df, false), &u, &t, 1, NULL, 3);
#else
    (void)s, (void)alpha, (void)w, (void)h;
#endif
}

// A seed of the synced match for the light mode's way: the match counter and the winner (the same on every peer that has the photo).
static u32 light_seed(const FSession *s) { return hash32(s->st.match_count * 31u + (u32)(s->st.stats.winner + 1u)); }

static s32 s_kind_forced = -2;   // $SM_VTRANS_KIND or victoryfx_force_kind; -1 the seed's
void victoryfx_force_kind(s32 kind) { s_kind_forced = kind >= 0 && kind < (s32)VTL_KINDS ? kind : -1; }
const char *victoryfx_kind_name(s32 kind)
{
    static const char *const k[VTL_KINDS] = { "doors", "blinds", "blocks", "falling board" };
    return kind >= 0 && kind < (s32)VTL_KINDS ? k[kind] : "?";
}

void victoryfx_results_draw(const FSession *s, f32 alpha, u32 w, u32 h)
{
#ifdef SM_GPU
    f32 p;
    if (!s || s->st.phase != SESSION_RESULTS || !V.light || !V.shot || V.failed || !V.ready || !vtrans_light_at(s->st.timer, alpha, &p)) return;
    GfxDevice *dev = cg_dev();
    SDL_GPUTexture *cap = gfx_gpu_screen_capture(dev, NULL, NULL);
    SDL_GPUTextureFormat cf, df;
    if (!cap || !gfx_gpu_pass_formats(dev, &cf, &df)) return;
    if (s_kind_forced == -2) s_kind_forced = getenv("SM_VTRANS_KIND") ? atoi(getenv("SM_VTRANS_KIND")) : -1;   // (development: one way)
    const u32 seed = light_seed(s), kind = s_kind_forced >= 0 ? (u32)s_kind_forced % VTL_KINDS : vtrans_light_kind(seed);
    const f32 asp = w && h ? (f32)w / (f32)h : 1.0F;
    VtPiece pc[VTL_PIECES_MAX];
    const s32 n = vtrans_light_pieces(kind, seed, p, asp, pc, VTL_PIECES_MAX);
    for (s32 i = 0; i < n; i++) {
        if (pc[i].a <= 0.0F) continue;
        Gpu2DBlocks u;
        gpu2d_blocks_init(&u);
        const f32 r[4] = { pc[i].u0, pc[i].v0, pc[i].u1, pc[i].v1 }, q[4] = { pc[i].dx, pc[i].dy, pc[i].rot, 0.0F };
        const f32 sc[4] = { pc[i].sx, pc[i].sy, pc[i].a, asp };
        cg_set(&u, &V.quad, "u_r", r, 16), cg_set(&u, &V.quad, "u_p", q, 16), cg_set(&u, &V.quad, "u_s", sc, 16);
        CgTex t = { "u_src", cap, true, false };
        cg_draw(&V.quad, cg_pipeline(&V.quad, CG_PREMUL, cf, df, false), &u, &t, 1, NULL, 6);
    }
#else
    (void)s, (void)alpha, (void)w, (void)h;
#endif
}

bool victoryfx_ui_gone(const FSession *s)
{
    return decided(s) && !V.light && s->st.end_kind == VTE_ENGINE && !s->st.cine_end && s->st.timer >= VT_START;
}

bool victoryfx_hud_hidden(const FSession *s, f32 alpha)
{
    (void)alpha;
    if (decided(s) && s->st.end_kind != VTE_ENGINE) return s->st.timer >= vtrans_end_handoff(s->st.end_kind, s->st.end_full);   // (under the game's wipe)
    return decided(s) && s->st.timer >= VT_START;
}

