// backdrop_dmca.c — the Downward Spiral DMCA theme's background (backdrop.h "dmca:vortex"; theme.toml `background = "dmca"`): a toxic
// green and purple vortex that spins and drains toward a dark eye with a glowing rim, with the theme's pictures (data/themes/
// downward_spiral_dmca/media/img, which tools/themes/dmca_import.py fills from the player's own files) spawned outside the screen and
// pulled in along the same flow, shrinking, turning and stretching into the hole.
//
// The flow. Something at radius u (the eye's distance plus a small offset) sinks at du/dt = -C u^-P (faster toward the eye) and turns
// at w(u) = W0 + W1 / u (a drain's rising spin). Integrated, a pattern painted on the label (a0, tau) is carried inward and wound into
// a tightening spiral:
//     a0  = angle - Wind(u) - spin * t            (turns)  with Wind(u) = (W0 u^Q / Q + W1 u^P / P) / C / 2pi, Q = 1 + P
//     tau = t + u^Q / (Q C)
// Wind is a fixed function of the radius, not of time, so the arms tighten toward the eye but never wind up further: they can flow
// for hours with no seam and no repeat. The pictures use the same sink rate and winding (closed forms below, in the opposite sense of
// the arms' lean, so they cross them as debris does), so the pictures and the pattern agree on how fast the drain runs.
//
// The gradient is one fragment shader over the viewport (SDL_GPU): the label's angle and radius are displaced by domain-warped fBm
// (value noise periodic in the angle, so there is no seam: the noise's x period is a whole number of cells round the circle and
// doubles per octave), which tears the arms; the noise's detail rises toward the eye because the labels bunch there. Cost, per pixel: 8 value
// noise evaluations (warp: 2 fields x 2 octaves; arms: 4 octaves), 4 hashes each, plus 3 pow and 2 sin/cos: well under a millisecond at
// 1440p on an integrated GPU.
//
// The pictures are a pure function of time (no state, no clock, no rand): spawn number g (every DT seconds) shows picture
// perm[epoch][g mod M], the epoch's shuffle chosen so one never repeats before all the others have been shown and the first of an epoch
// isn't among the last of the one before; its entry angle steps by the golden angle (so neighbours are far apart), jittered; it enters wholly
// outside the screen (radius ENTRY) and arrives at the eye after dmca_life() seconds.
//
// 2026-12-17: the default gradient is a new one (SM_DMCA_SPIRAL=0 keeps the one above): ONE fractal-noise picture (domain-warped fBm in
// a purple <-> green palette) laid on a log-polar map of the screen and heavily distorted: its angle coordinate is the screen angle
// minus SWIRL x ln(radius) (so every crease of the noise is a logarithmic spiral), its radial coordinate is ln(radius) (so the noise
// has the same look at every scale, a tunnel) running inward with time (the flow), and two warp layers tear it into turbulence before
// the palette is applied. It is a plain image of the noise, not stripes: the dark colours are deep purple and green, only the eye is
// near black. Tunables (environment, read once): SM_DMCA_SWIRL, SM_DMCA_SCALE, SM_DMCA_FLOW, SM_DMCA_WARP, SM_DMCA_OCTAVES,
// SM_DMCA_SAT, SM_DMCA_CONTRAST, SM_DMCA_PURPLE / SM_DMCA_GREEN (RRGGBB); the pictures: SM_DMCA_PULL (the speed they sink at, 1 = the
// old one), SM_DMCA_SPAWN (seconds between two), SM_DMCA_PICSPIN (their own turning, 1 = the old one).
//
// Missing media: the vortex alone, one log line. Without SDL_GPU (the GL backend): a flat dark ground.
// Presentation only: render thread, a render pass open.
#include <SDL3/SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "backdrop.h"
#include "backdrop_dmca.h"
#include "backdrop_mask.h"
#include "backdrop_pics.h"

// --- the flow's constants (shared with the shader through #defines) ----------------------------------------------------------------

#define FLOW_C 0.15F        // sink rate at u = 1 (screen-height units / s; the screen is 2 high)
#define FLOW_P 0.35F        // the sink speeds up toward the eye as u^-P
#define FLOW_W0 0.10F       // spin (rad/s) far out
#define FLOW_W1 0.12F       // ... and the drain's extra: W1 / u
#define FLOW_OFF 0.07F      // the radius offset u = r + FLOW_OFF
#define SPIN 0.17F          // the pattern's own rotation (turns/s, counter-clockwise)
#define ENTRY 3.3F          // a picture's entry radius (wholly outside any screen up to 21:9 with the biggest picture)
#define HOLE 0.095F         // a picture is gone at this radius (the hole's edge)
#define DT 4.0F             // seconds between two spawns (default; SM_DMCA_SPAWN)
#define PULL 0.38F          // the pictures sink at this fraction of the old rate (default; SM_DMCA_PULL), so they can be read
#define PICSPIN 0.22F       // ... and turn at this fraction of the old rate (SM_DMCA_PICSPIN)
#define SHOW_R 1.9F         // the schedule starts so that a picture has just reached this radius (on screen) at t = 0
#define EPOCH_GUARD 4       // the first this-many of an epoch aren't among the last this-many of the one before

static f32 flow_q(void) { return 1.0F + FLOW_P; }

// --- the tunables (environment, read once) ----------------------------------------------------------------------------------------

static f32 envf(const char *name, f32 def, f32 lo, f32 hi)
{
    const char *v = SDL_getenv(name);
    if (!v || !v[0]) return def;
    const f32 x = (f32)atof(v);
    return x < lo ? lo : x > hi ? hi : x;
}

static void envrgb(const char *name, f32 def[3], f32 out[3])
{
    const char *v = SDL_getenv(name);
    unsigned c = 0;
    if (v && v[0] && strlen(v) >= 6 && sscanf(v[0] == '#' ? v + 1 : v, "%6x", &c) == 1)
        out[0] = (f32)((c >> 16) & 255u) / 255.0F, out[1] = (f32)((c >> 8) & 255u) / 255.0F, out[2] = (f32)(c & 255u) / 255.0F;
    else
        memcpy(out, def, 3 * sizeof(f32));
}

typedef struct DmcaTune {
    bool classic;                    // SM_DMCA_SPIRAL=0: the old gradient
    f32 swirl, scale, flow, warp;    // the new gradient: twist per e-fold of radius (radians), noise cells per e-fold, inward flow, warp strength
    s32 octaves;
    f32 sat, contrast;
    f32 purple[3], green[3];
    f32 pull, dt, picspin;           // the pictures
} DmcaTune;

static const DmcaTune *tune(void)
{
    static DmcaTune t;
    static bool done;
    if (done) return &t;
    const char *sp = SDL_getenv("SM_DMCA_SPIRAL");
    t.classic = sp && sp[0] == '0';
    t.swirl = envf("SM_DMCA_SWIRL", 2.6F, -12.0F, 12.0F);
    t.scale = envf("SM_DMCA_SCALE", 1.0F, 0.2F, 4.0F);
    t.flow = envf("SM_DMCA_FLOW", 0.22F, -2.0F, 2.0F);
    t.warp = envf("SM_DMCA_WARP", 1.0F, 0.0F, 3.0F);
    t.octaves = (s32)envf("SM_DMCA_OCTAVES", 4.0F, 1.0F, 6.0F);
    t.sat = envf("SM_DMCA_SAT", 0.74F, 0.0F, 1.5F);
    t.contrast = envf("SM_DMCA_CONTRAST", 0.78F, 0.2F, 1.5F);
    f32 dp[3] = { 0.52F, 0.18F, 0.80F }, dg[3] = { 0.24F, 0.82F, 0.30F };
    envrgb("SM_DMCA_PURPLE", dp, t.purple);
    envrgb("SM_DMCA_GREEN", dg, t.green);
    t.pull = envf("SM_DMCA_PULL", PULL, 0.05F, 4.0F);
    t.dt = envf("SM_DMCA_SPAWN", DT, 0.3F, 30.0F);
    t.picspin = envf("SM_DMCA_PICSPIN", PICSPIN, 0.0F, 4.0F);
    done = true;
    return &t;
}

f32 dmca_life(void) { return (powf(ENTRY, flow_q()) - powf(HOLE + FLOW_OFF, flow_q())) / (flow_q() * FLOW_C * tune()->pull); }
f32 dmca_spawn_interval(void) { return tune()->dt; }
f32 dmca_preroll(void)
{
    return (powf(ENTRY, flow_q()) - powf(SHOW_R + FLOW_OFF, flow_q())) / (flow_q() * FLOW_C * tune()->pull);
}

void dmca_eye(f64 t, f32 *x, f32 *y)
{
    *x = 0.05F * sinf((f32)fmod(t, BDP_TIME_WRAP) * 0.13F);
    *y = 0.06F + 0.035F * cosf((f32)fmod(t, BDP_TIME_WRAP) * 0.17F);
}

// --- the schedule (pure) -----------------------------------------------------------------------------------------------------

// Epoch e's order of the m pictures: a seeded shuffle whose first EPOCH_GUARD are moved out of the way of the last EPOCH_GUARD of epoch e - 1's shuffle (only the
// head is touched, so the previous epoch's tail is its shuffle's tail).
static void epoch_perm(s64 e, s32 m, s32 *out)
{
    s32 prev[BDP_MAX];
    bdp_shuffle(out, m, 0xD3CA0000ull + (u64)e * 104729ull);
    const s32 k = m >= 3 * EPOCH_GUARD ? EPOCH_GUARD : 0;
    if (!k || e <= 0) return;
    bdp_shuffle(prev, m, 0xD3CA0000ull + (u64)(e - 1) * 104729ull);
    for (s32 i = 0; i < k; i++) {
        bool bad = false;
        for (s32 j = m - k; j < m; j++) bad |= out[i] == prev[j];
        for (s32 j = k; bad && j < m - k; j++) {   // swap with the first middle one that isn't in the previous tail
            bool in_tail = false;
            for (s32 q = m - k; q < m; q++) in_tail |= out[j] == prev[q];
            if (in_tail) continue;
            const s32 s = out[i];
            out[i] = out[j], out[j] = s;
            bad = false;
        }
    }
}

static s32 pic_for(s64 g, s32 m)
{
    s32 perm[BDP_MAX];
    epoch_perm(g / m, m, perm);
    return perm[g % m];
}

// Wind(u) in radians: the angle a path has turned between u and the centre... (the integral of w / sink rate)
static f32 wind(f32 u) { return (FLOW_W0 * powf(u, flow_q()) / flow_q() + FLOW_W1 * powf(u, FLOW_P) / FLOW_P) / FLOW_C; }

s32 dmca_schedule(f64 t, s32 m, const f32 *aspects, f32 aspect, DmcaPic *out, s32 max)
{
    (void)aspect;
    if (m <= 0) return 0;
    const DmcaTune *tn = tune();
    const f32 dt = tn->dt;
    const f64 tt = t + (f64)dmca_preroll();
    const f32 life = dmca_life();
    const s64 g1 = (s64)floor(tt / (f64)dt);
    const s64 g0 = g1 - (s64)ceilf(life / dt) - 1;
    const f32 qn = flow_q(), un = powf(ENTRY, qn);
    s32 n = 0;
    for (s64 g = g0; g <= g1 && n < max; g++) {
        if (g < 0) continue;
        const f32 e = (f32)(tt - (f64)g * (f64)dt);
        if (e < 0.0F || e > life) continue;
        const u64 h = bdp_mix64((u64)g * 0x9E3779B1ull + 0xD3CAull);
        const s32 pi = pic_for(g, m);
        // the radius: u^Q falls linearly with the time since entry
        const f32 uq = un - qn * FLOW_C * tn->pull * e;
        const f32 u = powf(uq > 0.0F ? uq : 0.0F, 1.0F / qn);   // (u includes FLOW_OFF)
        const f32 r = u - FLOW_OFF;
        // the angle: the entry angle (the golden angle apart, jittered) plus what the path has wound since
        const f32 a_in = 6.2831853F * fmodf((f32)(g % 1000) * 0.618034F + 0.11F, 1.0F) + (bdp_unit(h, 1) - 0.5F) * 0.3F;
        const f32 ang_pos = a_in + wind(ENTRY) - wind(u);
        // size: a quarter to a third of the screen's height (the long side 0.52 .. 0.67 of its 2) until it nears the eye, then down to nothing
        const f32 s0 = 0.52F + 0.15F * bdp_unit(h, 2);
        const f32 lin = fminf(1.0F, fmaxf(0.0F, (r - HOLE) / (0.8F - HOLE)));   // full size until r = 0.8
        const f32 shrink = powf(lin * lin * (3.0F - 2.0F * lin), 0.75F);
        const f32 sz = s0 * shrink;
        const f32 asp = aspects[pi];
        const f32 hw = (asp >= 1.0F ? sz : sz * asp) * 0.5F, hh = (asp >= 1.0F ? sz / asp : sz) * 0.5F;
        // turning: its own spin, quickening toward the eye
        const f32 rate = (0.35F + 0.5F * bdp_unit(h, 3)) * tn->picspin * (bdp_unit(h, 4) < 0.5F ? -1.0F : 1.0F);
        const f32 near = 1.0F - fminf(1.0F, fmaxf(0.0F, (r - HOLE) / 1.2F));
        const f32 spin = 6.2831853F * bdp_unit(h, 5) + rate * (e + 2.0F * near * near * e);
        DmcaPic *o = &out[n++];
        o->pic = pi, o->spawn = g, o->u = r;
        o->w = hw, o->h = hh, o->ang = spin;
        f32 ex, ey;
        dmca_eye(t, &ex, &ey);
        o->x = ex + r * cosf(ang_pos), o->y = ey + r * sinf(ang_pos);
        const f32 s1 = fminf(1.0F, fmaxf(0.0F, (0.42F - r) / (0.42F - HOLE)));   // spaghettification: from r = 0.42 in
        o->stretch = s1 * s1 * (3.0F - 2.0F * s1);
        const f32 f1 = fminf(1.0F, fmaxf(0.0F, (r - HOLE) / 0.2F));
        o->fade = f1 * f1 * (3.0F - 2.0F * f1);
    }
    // oldest first: g ascends, which is nearest the eye first
    return n;
}

// --- the shader --------------------------------------------------------------------------------------------------------------

static const char kGlslBody[] =
    "#ifdef FRAGMENT\n"
    "uniform vec4 u_p;\n"   // time, aspect, width, height
    "in vec2 v_p;\n"
    "out vec4 o_col;\n"
    "float h12(vec2 p) {\n"
    "  vec3 q = fract(vec3(p.xyx) * 0.1031);\n"
    "  q += dot(q, q.yzx + 33.33);\n"
    "  return fract((q.x + q.y) * q.z);\n"
    "}\n"
    // value noise, periodic in x with a whole-number period px
    "float vn(vec2 p, float px) {\n"
    "  vec2 i = floor(p), f = fract(p);\n"
    "  f = f * f * (3.0 - 2.0 * f);\n"
    "  float x0 = mod(i.x, px), x1 = mod(i.x + 1.0, px);\n"
    "  float a = h12(vec2(x0, i.y)), b = h12(vec2(x1, i.y)), c = h12(vec2(x0, i.y + 1.0)), d = h12(vec2(x1, i.y + 1.0));\n"
    "  return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);\n"
    "}\n"
    "void main() {\n"
    "  float t = u_p.x;\n"
    "  vec2 p = vec2(v_p.x * u_p.y, v_p.y);\n"
    "  vec2 c = vec2(EYE_X, EYE_Y);\n"
    "  vec2 d = p - c;\n"
    "  float r = length(d);\n"
    "  float u = r + FLOW_OFF;\n"
    "  float ang = atan(d.y, d.x) * 0.15915494;\n"   // turns
    "  float uq = exp(FLOW_Q * log(u));\n"
    "  float wind = (FLOW_W0 * uq / FLOW_Q + FLOW_W1 * exp(FLOW_P * log(u)) / FLOW_P) / FLOW_C * 0.15915494;\n"
    "  float a0 = ang - wind - SPIN * t;\n"              // the label's angle (turns): the arms
    "  float tau = t + uq / (FLOW_Q * FLOW_C);\n"        // ... and its time of entry: what flows inward
    "  float nr = 1.0 / (1.0 + 3.5 * r);\n"
    // the domain warp: two fields, two octaves each, displacing the angle and the radius (as a time shift along the flow)
    "  vec2 w = vec2(a0 * 6.0, tau * 0.42);\n"
    "  float w1 = 0.6 * vn(w + vec2(0.0, t * 0.07), 6.0) + 0.4 * vn(w * 2.0 + vec2(5.3, t * 0.11), 12.0);\n"
    "  float w2 = 0.6 * vn(w + vec2(3.7, 11.3 - t * 0.06), 6.0) + 0.4 * vn(w * 2.0 + vec2(1.9, 7.7), 12.0);\n"
    "  float a1 = a0 + (w1 - 0.5) * (0.16 + 0.30 * nr);\n"
    "  float t1 = tau + (w2 - 0.5) * (3.6 + 5.0 * nr);\n"
    // the arms and the tears in them: four octaves of fBm over the displaced label, the first ridged
    "  vec2 q = vec2(a1 * 12.0, t1 * 0.80);\n"
    "  float n0 = vn(q, 12.0);\n"
    "  float f = 0.42 * (1.0 - abs(2.0 * n0 - 1.0)) + 0.30 * vn(q * 2.0 + vec2(3.1, 1.7), 24.0) + 0.17 * vn(q * 4.0 + vec2(7.3, 5.9), 48.0) + 0.11 * vn(q * 8.0 + vec2(2.2, 9.4), 96.0);\n"
    "  float arm = 0.5 + 0.5 * cos(6.2831853 * 6.0 * a1);\n"
    "  float body = smoothstep(0.52, 0.92, arm + (f - 0.5) * 1.5);\n"
    "  float lane = 0.5 + 0.5 * cos(6.2831853 * 3.0 * a1 + 1.2 * (f - 0.5));\n"   // which arms are green and which purple
    "  float lit = body * (0.25 + 1.35 * f);\n"
    "  vec3 purple = vec3(0.36, 0.04, 0.66), green = vec3(0.10, 0.92, 0.12);\n"
    "  vec3 base = mix(purple, green, smoothstep(0.35, 0.65, lane));\n"
    "  vec3 col = base * lit * 0.70;\n"
    "  vec3 hotc = mix(base, vec3(1.0, 1.0, 0.92), 0.45);\n"
    "  col += hotc * pow(clamp(lit - 0.55, 0.0, 1.0), 2.0) * 1.7;\n"       // hot highlights on the crests
    "  col += vec3(0.006, 0.0, 0.012);\n"                                    // the lanes: near black, never flat
    // the eye: a dark hole with a glowing rim and a halo that breathes
    "  float hole = smoothstep(HOLE_R - 0.012, HOLE_R + 0.012, r);\n"
    "  float rim = exp(-pow((r - HOLE_R - 0.012) / 0.026, 2.0));\n"
    "  float flick = 0.85 + 0.15 * sin(t * 6.0 + ang * 25.1327);\n"
    "  col = col * hole + rim * flick * vec3(0.55, 1.0, 0.45) * 1.6;\n"
    "  col += exp(-(r - HOLE_R) * 6.0) * hole * vec3(0.20, 0.04, 0.34) * 0.55;\n"
    "  col *= 1.0 - 0.62 * smoothstep(0.7, 2.2, r);\n"                      // the corners fall into the dark
    "  float n = fract(sin(dot(gl_FragCoord.xy, vec2(12.9898, 78.233))) * 43758.5453);\n"
    "  col += (n - 0.5) / 255.0;\n"                                         // dither: the ramps stay smooth in 8 bits
    "  o_col = vec4(clamp(col, 0.0, 1.0), 1.0);\n"
    "}\n"
    "#endif\n";


// The default gradient: one domain-warped fBm picture of noise, purple and green, on a log-polar map of the screen (see the header).
static const char kGlslNoise[] =
    "#ifdef FRAGMENT\n"
    "uniform vec4 u_p;\n"   // time, aspect, width, height
    "uniform vec4 u_c;\n"   // swirl, scale, flow, warp
    "uniform vec4 u_d;\n"   // saturation, contrast
    "in vec2 v_p;\n"
    "out vec4 o_col;\n"
    "float h12(vec2 p) {\n"
    "  vec3 q = fract(vec3(p.xyx) * 0.1031);\n"
    "  q += dot(q, q.yzx + 33.33);\n"
    "  return fract((q.x + q.y) * q.z);\n"
    "}\n"
    "float vn(vec2 p, float px) {\n"   // value noise, periodic in x with the whole-number period px
    "  vec2 i = floor(p), f = fract(p);\n"
    "  f = f * f * (3.0 - 2.0 * f);\n"
    "  float x0 = mod(i.x, px), x1 = mod(i.x + 1.0, px);\n"
    "  float a = h12(vec2(x0, i.y)), b = h12(vec2(x1, i.y)), c = h12(vec2(x0, i.y + 1.0)), d = h12(vec2(x1, i.y + 1.0));\n"
    "  return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);\n"
    "}\n"
    "float fbm(vec2 p, float px, int oct) {\n"
    "  float s = 0.0, a = 0.5, nrm = 0.0;\n"
    "  for (int i = 0; i < oct; i++) {\n"
    "    s += a * vn(p, px);\n"
    "    nrm += a;\n"
    "    p = p * 2.0 + vec2(17.3, 9.1);\n"
    "    px *= 2.0;\n"
    "    a *= 0.5;\n"
    "  }\n"
    "  return s / nrm;\n"
    "}\n"
    "void main() {\n"
    "  float t = u_p.x;\n"
    "  vec2 p = vec2(v_p.x * u_p.y, v_p.y);\n"
    "  vec2 c = vec2(EYE_X, EYE_Y);\n"
    "  vec2 d = p - c;\n"
    "  float r = length(d);\n"
    "  float u = r + 0.05;\n"
    "  float ang = atan(d.y, d.x) * 0.15915494;\n"                        // turns
    "  float L = log(u);\n"
    // the log-polar map: the angle sheared by the radius (a logarithmic spiral), the radius in e-folds carried inward with time
    "  float A = ang - u_c.x * L * 0.15915494 - 0.045 * t;\n"
    "  float S = (L * u_c.y + u_c.z * t) * NY;\n"
    "  vec2 q = vec2(A * NX, S);\n"
    // two warp layers: the image is torn and folded before it is read
    "  vec2 w1 = vec2(vn(q * 0.5 + vec2(0.0, t * 0.05), NX * 0.5), vn(q * 0.5 + vec2(5.2, 1.3 - t * 0.04), NX * 0.5));\n"
    "  q += (w1 - 0.5) * 5.0 * u_c.w;\n"
    "  vec2 w2 = vec2(vn(q + vec2(1.7, 9.2 + t * 0.09), NX), vn(q + vec2(8.3, 2.8 - t * 0.07), NX));\n"
    "  q += (w2 - 0.5) * 2.4 * u_c.w;\n"
    "  float n = fbm(q, NX, NOCT);\n"                                       // the picture itself
    "  float m = fbm(q * 0.5 + vec2(3.3, 7.7), NX * 0.5, 3);\n"             // a slow second field: which colour a stretch leans to
    "  n = clamp(0.5 + (n - 0.5) * 2.6 * u_d.y + (m - 0.5) * 0.35, 0.0, 1.0);\n"
    "  n = mix(n, 0.5, smoothstep(0.16, 0.05, r) * 0.7);\n"                 // calm near the eye (the noise bunches there)
    // the palette: deep purple, purple, green, pale green; no black in it
    "  vec3 cp = PURPLE, cg = GREEN;\n"
    "  vec3 col = mix(cp * 0.30, cp * 0.80, smoothstep(0.10, 0.40, n));\n"
    "  col = mix(col, cp * 1.12, smoothstep(0.30, 0.50, n));\n"
    "  col = mix(col, cg * 0.78, smoothstep(0.50, 0.64, n));\n"
    "  col = mix(col, cg * 1.0 + 0.04, smoothstep(0.76, 1.0, n));\n"
    "  float g = dot(col, vec3(0.299, 0.587, 0.114));\n"
    "  col = mix(vec3(g), col, u_d.x);\n"                                    // saturation
    // the eye: a small dark hole (deep violet, not black) with a soft green rim and a purple halo
    "  float hole = smoothstep(HOLE_R - 0.014, HOLE_R + 0.014, r);\n"
    "  float rim = exp(-pow((r - HOLE_R - 0.012) / 0.03, 2.0));\n"
    "  float flick = 0.88 + 0.12 * sin(t * 5.0 + ang * 25.1327);\n"
    "  col = mix(vec3(0.025, 0.01, 0.05), col, hole);\n"
    "  col += rim * flick * vec3(0.30, 0.55, 0.26);\n"
    "  col *= 1.0 - 0.38 * smoothstep(0.8, 2.3, r);\n"                      // the corners dim a little, toward purple not black
    "  col += vec3(0.02, 0.0, 0.04) * smoothstep(0.8, 2.3, r);\n"
    "  float nz = fract(sin(dot(gl_FragCoord.xy, vec2(12.9898, 78.233))) * 43758.5453);\n"
    "  col += (nz - 0.5) / 255.0;\n"
    "  o_col = vec4(clamp(col, 0.0, 1.0), 1.0);\n"
    "}\n"
    "#endif\n";

// The source: the vertex stage, the flow's constants as #defines (so the shader and the pictures share them), then the body.
static void shader_source(char *out, size_t n)
{
    const DmcaTune *tn = tune();
    // the eye's centre is animated by the shader too: it uses the same functions as dmca_eye through u_p.x
    snprintf(out, n,
             BDP_GLSL_VERTEX
             "#ifdef FRAGMENT\n"
             "#define FLOW_C %.6f\n#define FLOW_P %.6f\n#define FLOW_Q %.6f\n#define FLOW_W0 %.6f\n#define FLOW_W1 %.6f\n"
             "#define FLOW_OFF %.6f\n#define SPIN %.6f\n#define HOLE_R %.6f\n"
             "#define EYE_X (0.05 * sin(u_p.x * 0.13))\n#define EYE_Y (0.06 + 0.035 * cos(u_p.x * 0.17))\n"
             "#define NX 8.0\n#define NY 2.2\n#define NOCT %d\n#define PURPLE vec3(%.4f, %.4f, %.4f)\n#define GREEN vec3(%.4f, %.4f, %.4f)\n"
             "#endif\n"
             "%s",
             (double)FLOW_C, (double)FLOW_P, (double)flow_q(), (double)FLOW_W0, (double)FLOW_W1, (double)FLOW_OFF, (double)SPIN,
             (double)HOLE, (int)tn->octaves, (double)tn->purple[0], (double)tn->purple[1], (double)tn->purple[2], (double)tn->green[0],
             (double)tn->green[1], (double)tn->green[2], tn->classic ? kGlslBody : kGlslNoise);
}

// --- the backdrop ------------------------------------------------------------------------------------------------------------

struct Backdrop {
    BdPics pics;
    f32 aspects[BDP_MAX];
    MeshImage *white;
    f64 t;
    BdShader *sh;
};

static void vortex_step(Backdrop *b, f64 t) { b->t = t; }   // (captures: a screenshot's clock stands almost still)

// One picture: a quad round (x, y) turned by ang, stretched along its heading (hx, hy: the unit vector of where its path goes next) and
// tapered toward the eye as it is spaghettified.
// The grid mask's look (backdrop_mask.h): the pictures behind the cells go low-contrast and strongly tinted toward the vortex (a mid purple-green:
// the spiral is procedural, so its mean colour stands in for the pixel's).
static const BgMaskStyle kMask = { 0.55F, 0.7F, 0.60F, 0.75F, { 0.17F, 0.10F, 0.24F }, { 0.10F, 0.17F, 0.15F } };

static void draw_pic(Backdrop *b, const DmcaPic *p, f32 hx, f32 hy, f32 aspect)
{
    const BdPic *pc = &b->pics.pic[p->pic];
    const f32 along = 1.0F + 2.2F * p->stretch, across = 1.0F - 0.55F * p->stretch;
    const f32 cs = cosf(p->ang), sn = sinf(p->ang);
    const f32 ox[4] = { -p->w, p->w, p->w, -p->w }, oy[4] = { p->h, p->h, -p->h, -p->h };
    f32 x[4], y[4];
    for (int i = 0; i < 4; i++) {
        f32 rx = ox[i] * cs - oy[i] * sn, ry = ox[i] * sn + oy[i] * cs;   // turned
        const f32 pa = rx * hx + ry * hy, pn = -rx * hy + ry * hx;        // along / across the heading
        const f32 lead = 0.5F + 0.5F * fminf(1.0F, fmaxf(-1.0F, pa / (p->w > p->h ? p->w : p->h)));   // 0 trailing .. 1 leading
        const f32 sa = pa * along, sc = pn * across * (1.0F - 0.45F * p->stretch * lead);
        x[i] = p->x + sa * hx - sc * hy, y[i] = p->y + sa * hy + sc * hx;
    }
    // dimmed so the pictures never outshine the select screen, a green tint as it nears the eye
    const f32 g = 1.0F - fminf(1.0F, fmaxf(0.0F, (p->u - HOLE) / 0.9F));
    const f32 dim = 0.74F;
    const f32 mul[4] = { dim * (1.0F - 0.35F * g), dim * (1.0F + 0.05F * g), dim * (1.0F - 0.25F * g), p->fade };
    f32 uv[4];
    bdp_frame_uv(pc, b->t, 0.0F, uv);
    Tri2dVert v[6];
    bdp_emit(v, x, y, aspect, uv, mul);
    tri2d_draw(pc->img, v, 6, TRI2D_ALPHA);
    bgmask_quads_cover(v, 6, p->fade);   // behind the select screen's cells the picture sinks into the vortex's colours
}

static void pictures(Backdrop *b, f32 aspect)
{
    DmcaPic ps[BDP_MAX], nx[BDP_MAX];
    const s32 n = dmca_schedule(b->t, b->pics.n, b->aspects, aspect, ps, BDP_MAX);
    // headings: where each path goes a moment later (the same spawn in the schedule a little on)
    const s32 k = dmca_schedule(b->t + 0.08, b->pics.n, b->aspects, aspect, nx, BDP_MAX);
    for (s32 i = 0; i < n; i++) {
        const DmcaPic *p = &ps[i];
        const f32 ext = (p->w > p->h ? p->w : p->h) * (1.0F + 2.2F * p->stretch) * 1.5F;   // (a generous radius round the centre)
        if (fabsf(p->x) - ext > aspect || fabsf(p->y) - ext > 1.0F) continue;
        f32 hx = 0.0F, hy = -1.0F;
        for (s32 j = 0; j < k; j++)
            if (nx[j].spawn == p->spawn) {
                hx = nx[j].x - p->x, hy = nx[j].y - p->y;
                const f32 l = sqrtf(hx * hx + hy * hy);
                if (l > 1e-5F) hx /= l, hy /= l;
                break;
            }
        draw_pic(b, p, hx, hy, aspect);
    }
}

static Backdrop *vortex_create(char *err, size_t errlen)
{
    Backdrop *b = calloc(1, sizeof *b);
    if (!b) {
        snprintf(err, errlen, "out of memory");
        return NULL;
    }
    bdp_load(&b->pics, "downward_spiral_dmca", "dmca", false);
    for (s32 i = 0; i < b->pics.n; i++) b->aspects[i] = b->pics.pic[i].aspect;
    RmImage im = { 1, 1, (u8[4]){ 255, 255, 255, 255 } };
    b->white = mesh_image_upload(&im, false, false);
    char src[16384];
    shader_source(src, sizeof src);
    b->sh = bdp_shader_create(src, "backdrop dmca");
#ifdef SM_GPU
    if (!b->sh) SDL_Log("dmca backdrop: no vortex shader (the GL backend, or it didn't compile): a flat ground");
#endif
    return b;
}

static void vortex_draw(Backdrop *b, s32 x, s32 y, s32 w, s32 h, u8 mask, bool own_mask)
{
    (void)mask, (void)own_mask;
    if (w <= 0 || h <= 0) return;
    s32 old[4];
    mesh_viewport_get(old);
    mesh_viewport(x, y, w, h, false);
    const f32 aspect = (f32)w / (f32)h;
    if (bdp_shader_ready(b->sh)) {
        const DmcaTune *tn = tune();
        const f32 c[4] = { tn->swirl, tn->scale, tn->flow, tn->warp }, d[4] = { tn->sat, tn->contrast, 0.0F, 0.0F };
        bdp_shader_draw_ex(b->sh, b->t, aspect, w, h, c, d);
    } else if (b->white) {   // no shader: a flat dark green-violet
        const f32 clip[4] = { -1, 1, 1, -1 }, uv[4] = { 0, 0, 1, 1 }, tint[4] = { 0.06F, 0.05F, 0.10F, 1.0F };
        mesh_image_draw(b->white, clip, uv, tint);
    }
    bgmask_quads_begin(&kMask);
    pictures(b, aspect);
    bgmask_quads_end();
    mesh_viewport(old[0], old[1], old[2], old[3], false);
}

static void vortex_destroy(Backdrop *b)
{
    if (!b) return;
    bdp_free(&b->pics);
    if (b->white) mesh_image_destroy(b->white);
    bdp_shader_destroy(b->sh);
    free(b);
}

const BackdropDesc kBackdropDmcaVortex = {
    "dmca:vortex", -1, "Downward Spiral DMCA vortex", vortex_create, vortex_step, vortex_draw, vortex_destroy,
};
