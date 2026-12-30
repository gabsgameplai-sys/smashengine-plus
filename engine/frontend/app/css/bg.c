// bg.c — the Metalheart background's renderer (bg.h; ported from the former cssmock mockup).
//
// Passes, each into a half-float target:
//   1. layers   (half res) airbrushed clouds (domain-warped fbm), and stacked "kaliset" fractal
//               filaments, each layer airbrushed in and erased by a soft noise mask
//   2. scene    (x supersample) shards, needles and the core (opaque), then the ribbons (blended),
//               lit as glossy chrome: a key light, Fresnel rim and a procedural environment of
//               horizon band and streaks, written as tone / light / accent / coverage
//   3. combine  each of the two zoom-blurred toward the focus by its own amount, scene over layers
//   4. bloom    the light channel thresholded, down a 5-level chain and back up
//   5. grade    the palette mapping (bg.h), bloom, chromatic aberration, vignette, grain -> screen
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "bg.h"
#include "sm_cache.h"
#include "gfx_gl.h"
#ifdef SM_GPU
#include "bg_gpu.h"
#endif

#define NBLOOM 5

typedef struct Target { GLuint fbo, tex; u32 w, h; } Target;

static struct {
    bool ready;
    GLuint p_layers, p_scene, p_comb, p_down, p_up, p_grade;
    GLuint vao_empty, vao_static, vbo_static, vao_rib, vbo_rib;
    s32 n_static, rib_cap;
    BgVert *rib;
    BgParams geo_key;
    bool have_geo;
    Target layers, scene, comb, bloom[NBLOOM];
    Target small;   // bg_render_small's picture (the LOW tier's), scaled into the target
    GLuint depth;
    // fractal flames: the three flames, each with its last and next render, cross-faded
    BgFlame fl[3];
    s32 fl_seed, fl_sym, fl_res, fl_gen;
    GLuint fl_prev[3], fl_next[3];
    f32 fl_xstart, fl_interval, fl_xfade;
    bool fl_ready, fl_pending, fl_first;   // fl_first: the new flames' first render is on the worker
    s32 fl_up;                             // gpu: a flame upload is in flight (1 the first render's, 2 a morph step's)
    f32 fl_up_interval;
    Target lum;
    GLuint lum_pbo[2];               // the brightness map's readback, two frames in flight (no stall)
    s32 lum_frame;
    bool want_lum, lum_ok;
    f32 lum_px[BG_LUM_W * BG_LUM_H];
    u32 w, h, sw, sh;
    f32 ms;
} B;

static const char *kFullscreenVS =
    "#ifdef VERTEX\n"
    "out vec2 v_uv;\n"
    "void main() { vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2)); v_uv = p; gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0); }\n"
    "#endif\n";

static const char *kNoiseGLSL =
    "float h21(vec2 p) { p = fract(p * vec2(123.34, 456.21)); p += dot(p, p + 45.32); return fract(p.x * p.y); }\n"
    "float vn(vec2 p) { vec2 i = floor(p), f = fract(p); f = f * f * (3.0 - 2.0 * f);\n"
    "  return mix(mix(h21(i), h21(i + vec2(1, 0)), f.x), mix(h21(i + vec2(0, 1)), h21(i + vec2(1, 1)), f.x), f.y); }\n"
    "float fbm(vec2 p) { float a = 0.5, s = 0.0; mat2 m = mat2(1.6, 1.2, -1.2, 1.6);\n"
    "  for (int i = 0; i < 5; i++) { s += a * vn(p); p = m * p; a *= 0.5; } return s; }\n"
    "mat2 rot(float a) { float c = cos(a), s = sin(a); return mat2(c, s, -s, c); }\n";

// 1. clouds and fractal layers
static const char *kLayersFS =
    "#ifdef FRAGMENT\n"
    "in vec2 v_uv;\n"
    "uniform vec2 u_res, u_focus;\n"
    "uniform float u_time, u_seed;\n"
    "uniform vec4 u_frac, u_frac2, u_cloud;   // amt light scale sharp | layers - speed - | amt scale warp erase\n"
    "uniform vec4 u_frac3;                    // cross-fade, zoom, colour, accent\n"
    "uniform sampler2D u_fl0, u_fl1, u_fl2, u_fn0, u_fn1, u_fn2;   // each flame's last and next render\n"
    "vec2 flame(int i, vec2 c) {\n"
    "  if (c.x < 0.0 || c.y < 0.0 || c.x > 1.0 || c.y > 1.0) return vec2(0.0);\n"
    "  vec2 a = i == 0 ? texture(u_fl0, c).rg : i == 1 ? texture(u_fl1, c).rg : texture(u_fl2, c).rg;\n"
    "  vec2 b = i == 0 ? texture(u_fn0, c).rg : i == 1 ? texture(u_fn1, c).rg : texture(u_fn2, c).rg;\n"
    "  float e = min(min(c.x, 1.0 - c.x), min(c.y, 1.0 - c.y));   // feather the frame's edge\n"
    "  return mix(a, b, u_frac3.x) * vec2(smoothstep(0.0, 0.12, e), 1.0);\n"
    "}\n"
    "layout(location = 0) out vec4 o;\n"
    "void main() {\n"
    "  vec2 uv = (v_uv - u_focus) * vec2(u_res.x / u_res.y, 1.0);\n"
    "  float t = u_time, tone = 0.0, light = 0.0, cov = 0.0, acc = 0.0;\n"
    "  vec2 q = uv * u_cloud.y + u_seed;\n"
    "  vec2 w = vec2(fbm(q + vec2(0.0, t * 0.05)), fbm(q + vec2(5.2, 1.3) - t * 0.04));\n"
    "  float cloud = smoothstep(0.38, 0.85, fbm(q + u_cloud.z * w));\n"
    "  float eraser = smoothstep(0.3, 0.7, fbm(uv * u_cloud.y * 0.45 + 11.0 + u_seed + t * 0.03));\n"
    "  cloud *= mix(1.0, eraser, u_cloud.w);\n"
    "  cov += cloud * u_cloud.x; tone += cloud * u_cloud.x * (0.35 + 0.5 * w.x);\n"
    "  int layers = int(u_frac2.x);\n"
    "  for (int L = 0; L < 5; L++) {\n"
    "    if (L >= layers) break;\n"
    "    float fl = float(L), dir = mod(fl, 2.0) * 2.0 - 1.0;\n"
    "    float z = 1.0, fade = 1.0;\n"
    "    if (u_frac3.y > 0.0) {   // the tunnel: each layer zooms in 4x over its cycle, fading in and out\n"
    "      float ph = fract(t * u_frac3.y * 0.05 + fl / float(layers));\n"
    "      z = exp2(ph * 2.0); fade = sin(3.14159 * ph);\n"
    "    }\n"
    "    vec2 p = rot(fl * 2.1 + u_seed + dir * t * u_frac2.z * 0.25) * uv / (u_frac.z * (1.0 + fl * 0.35) * z);\n"
    "    vec2 c = p + 0.5 + vec2(sin(fl * 3.7 + u_seed), cos(fl * 1.9 + u_seed)) * 0.12;\n"
    "    vec2 f = flame(L - 3 * (L / 3), c);\n"
    "    float mask = smoothstep(0.28, 0.7, fbm(uv * 1.1 + fl * 7.3 + u_seed + t * 0.02));\n"
    "    float v = pow(f.x, u_frac.w) * mix(1.0, mask, u_cloud.w) * fade;\n"
    "    tone += v * u_frac.x * mix(0.6, f.y, u_frac3.z); light += v * v * u_frac.y; cov += v * u_frac.x;\n"
    "    acc += v * u_frac.x * smoothstep(0.55, 1.0, f.y) * u_frac3.w;\n"
    "  }\n"
    "  cov = clamp(cov, 0.0, 1.0);\n"
    "  o = vec4(min(tone, cov), light, min(acc, cov), cov);\n"
    "}\n"
    "#endif\n";

// 2. the scene
static const char *kSceneGLSL =
    "#ifdef VERTEX\n"
    "layout(location = 0) in vec3 a_pos;\n"
    "layout(location = 1) in vec3 a_nrm;\n"
    "layout(location = 2) in vec3 a_org;\n"
    "layout(location = 3) in vec4 a_ext;   // phase kind across accent\n"
    "uniform mat4 u_model, u_vp;\n"
    "uniform vec2 u_shift;\n"
    "uniform float u_time, u_pulse, u_grow;\n"
    "out vec3 v_wp, v_n;\n"
    "out vec4 v_ext;\n"
    "void main() {\n"
    "  float s = u_grow * (1.0 + u_pulse * sin(u_time * 1.3 + a_ext.x));\n"
    "  vec3 p = a_ext.y < 1.5 ? a_org + (a_pos - a_org) * s : a_pos;\n"
    "  vec4 w = u_model * vec4(p, 1.0);\n"
    "  v_wp = w.xyz; v_n = mat3(u_model) * a_nrm; v_ext = a_ext;\n"
    "  gl_Position = u_vp * w;\n"
    "  gl_Position.xy += u_shift * gl_Position.w;\n"
    "}\n"
    "#endif\n"
    "#ifdef FRAGMENT\n"
    "in vec3 v_wp, v_n;\n"
    "in vec4 v_ext;\n"
    "uniform vec3 u_cam, u_L;\n"
    "uniform vec4 u_mat0, u_mat1, u_rib;   // tone diffuse metal spec | shininess rim fog needle | alpha edge camdist tone\n"
    "layout(location = 0) out vec4 o;\n"
    "float env(vec3 r) {\n"
    "  float band = exp(-pow((r.y - 0.12) * 6.0, 2.0));\n"
    "  float sky = smoothstep(-0.3, 1.0, r.y) * 0.3;\n"
    "  float a = atan(r.z, r.x);\n"
    "  float streak = pow(max(0.0, sin(a * 5.0 + 1.3)), 30.0) * smoothstep(-0.4, 0.7, r.y);\n"
    "  return band * 1.3 + sky + streak * 1.4;\n"
    "}\n"
    "void main() {\n"
    "  vec3 N = normalize(v_n), V = normalize(u_cam - v_wp);\n"
    "  if (dot(N, V) < 0.0) N = -N;\n"
    "  float kind = v_ext.y;\n"
    "  vec3 R = reflect(-V, N);\n"
    "  float d = max(dot(N, u_L), 0.0);\n"
    "  float spec = pow(max(dot(R, u_L), 0.0), u_mat1.x) * u_mat0.w;\n"
    "  float fres = pow(1.0 - max(dot(N, V), 0.0), 3.0);\n"
    "  float e = env(R);\n"
    "  float tone = u_mat0.x + u_mat0.y * d + u_mat0.z * 0.3 * e;\n"
    "  float light = spec + u_mat1.y * fres * 0.6 + u_mat0.z * max(e - 0.7, 0.0);\n"
    "  float a = 1.0, accent = 0.0;\n"
    "  if (kind > 0.5 && kind < 1.5) { light += u_mat1.w; tone += 0.25; }\n"
    "  if (kind > 2.5) {\n"
    "    a = u_rib.x; tone *= u_rib.w;\n"
    "    light += u_rib.y * smoothstep(0.7, 1.0, abs(v_ext.z));\n"
    "    accent = v_ext.w;\n"
    "  }\n"
    "  float fog = exp(-max(length(v_wp - u_cam) - u_rib.z, 0.0) * u_mat1.z);\n"
    "  a *= fog; light *= fog;\n"
    "  o = vec4(clamp(tone, 0.0, 1.0) * a, light * a, accent * a, a);\n"
    "}\n"
    "#endif\n";

// 3. zoom blur each layer toward the focus, scene over layers
static const char *kCombFS =
    "#ifdef FRAGMENT\n"
    "in vec2 v_uv;\n"
    "uniform sampler2D u_layers, u_scene;\n"
    "uniform vec2 u_focus, u_res;\n"
    "uniform vec2 u_zoom;   // layers, scene\n"
    "layout(location = 0) out vec4 o;\n"
    "vec4 radial(sampler2D s, vec2 uv, float k, float j) {\n"
    "  if (k < 0.001) return texture(s, uv);\n"
    "  vec4 acc = vec4(0.0); float ws = 0.0;\n"
    "  for (int i = 0; i < 24; i++) {\n"
    "    float t = (float(i) + j) / 24.0, w = 1.0 - t * 0.75;\n"
    "    acc += texture(s, mix(uv, u_focus, t * k)) * w; ws += w;\n"
    "  }\n"
    "  return acc / ws;\n"
    "}\n"
    "void main() {\n"
    "  float j = h21(gl_FragCoord.xy);\n"
    "  vec4 L = radial(u_layers, v_uv, u_zoom.x, j), S = radial(u_scene, v_uv, u_zoom.y, j);\n"
    "  o = S + L * (1.0 - S.a);\n"
    "}\n"
    "#endif\n";

// 4. bloom: threshold + downsample, and the tent upsample
static const char *kDownFS =
    "#ifdef FRAGMENT\n"
    "in vec2 v_uv;\n"
    "uniform sampler2D u_src;\n"
    "uniform vec2 u_texel;\n"
    "uniform float u_extract, u_thresh;\n"
    "layout(location = 0) out vec4 o;\n"
    "void main() {\n"
    "  vec4 s = 0.25 * (texture(u_src, v_uv + u_texel * vec2(-1, -1)) + texture(u_src, v_uv + u_texel * vec2(1, -1))\n"
    "                 + texture(u_src, v_uv + u_texel * vec2(-1, 1)) + texture(u_src, v_uv + u_texel * vec2(1, 1)));\n"
    "  if (u_extract > 0.5) { float l = max(s.g - u_thresh, 0.0); s = vec4(l, l * min(s.b / max(s.a, 1e-4), 1.0), s.r + s.g, 1.0); }\n"
    "  o = s;\n"
    "}\n"
    "#endif\n";

static const char *kUpFS =
    "#ifdef FRAGMENT\n"
    "in vec2 v_uv;\n"
    "uniform sampler2D u_src;\n"
    "uniform vec2 u_texel;\n"
    "uniform float u_gk;   // the glow channel's weight for this (wider) level\n"
    "layout(location = 0) out vec4 o;\n"
    "void main() {\n"
    "  vec4 s = vec4(0.0);\n"
    "  for (int y = -1; y <= 1; y++) for (int x = -1; x <= 1; x++)\n"
    "    s += texture(u_src, v_uv + u_texel * vec2(x, y)) * (float(2 - abs(x)) * float(2 - abs(y)) / 16.0);\n"
    "  o = s * vec4(1.0, 1.0, u_gk, 1.0);\n"
    "}\n"
    "#endif\n";

// 5. the grade
static const char *kGradeFS =
    "#ifdef FRAGMENT\n"
    "#if defined(SM_GPU_BACKEND) && !defined(SM_RT_FLIP)\n"
    "#define FRAGXY vec2(gl_FragCoord.x, u_res.y - gl_FragCoord.y)   // the canvas counts rows from the top; the grain is GL's\n"
    "#else\n"
    "#define FRAGXY gl_FragCoord.xy\n"
    "#endif\n"
    "in vec2 v_uv;\n"
    "uniform sampler2D u_comb, u_bloom;\n"
    "uniform vec3 u_bg0, u_bg1, u_ink0, u_ink1, u_ink2, u_light, u_accent;\n"
    "uniform vec4 u_post;   // exposure grain vignette chroma\n"
    "uniform vec2 u_focus, u_res;\n"
    "uniform float u_bloomk, u_bgr, u_time, u_glowink, u_contrast, u_fracadd, u_glow;\n"
    "uniform vec4 u_split;   // amount (0: off), seam softness (screen widths) | the left and right tints below\n"
    "uniform vec3 u_splitl, u_splitr;\n"
    "layout(location = 0) out vec4 o;\n"
    "vec3 ramp(float t) { t = clamp(t, 0.0, 1.0); return t < 0.5 ? mix(u_ink0, u_ink1, t * 2.0) : mix(u_ink1, u_ink2, t * 2.0 - 1.0); }\n"
    "vec3 ground(vec2 uv) { return mix(u_bg0, u_bg1, smoothstep(0.0, u_bgr, length((uv - u_focus) * vec2(u_res.x / u_res.y, 1.0)))); }\n"
    "vec3 grade(vec2 uv) {\n"
    "  vec4 c = texture(u_comb, uv);\n"
    "  vec3 bl = texture(u_bloom, uv).rgb;\n"
    "  float a = clamp(c.a, 0.0, 1.0), ia = a > 1e-4 ? 1.0 / a : 0.0;\n"
    "  vec3 bg = ground(uv);\n"
    "  vec3 body = mix(ramp(c.r * ia), u_accent, clamp(c.b * ia, 0.0, 1.0));\n"
    "  vec3 col = mix(mix(bg, body, a), bg + body * a, u_fracadd);   // laid over, or added as light\n"
    "  vec3 halo = mix(u_ink2, u_light, 0.5) * bl.z * u_glow * 0.1;\n"
    "  vec3 add = col + halo + u_light * c.g * u_post.x + (u_light * bl.x + u_accent * bl.y) * u_bloomk;\n"
    "  vec3 ink = mix(col, u_light, clamp(c.g * u_post.x + bl.x * u_bloomk + dot(halo, vec3(0.333)), 0.0, 1.0));   // light grounds: laid on, not added\n"
    "  ink = mix(ink, u_accent, clamp(bl.y * u_bloomk, 0.0, 1.0));\n"
    "  return mix(add, ink, u_glowink);\n"
    "}\n"
    "vec3 split(vec3 c, vec2 uv) {   // the screen's left and right halves tinted: the luminance through black -> tint -> white\n"
    "  if (u_split.x <= 0.0) return c;\n"
    "  vec3 t = mix(u_splitl, u_splitr, smoothstep(0.5 - u_split.y, 0.5 + u_split.y, uv.x));\n"
    "  float l = max(dot(c, vec3(0.2126, 0.7152, 0.0722)), 0.0);   // above 1 (bloom) runs on past white for the shoulder\n"
    "  vec3 m = l < 0.5 ? t * (l * 2.0) : mix(t, vec3(1.0), l * 2.0 - 1.0);\n"
    "  return mix(c, m, u_split.x);\n"
    "}\n"
    "vec3 shoulder(vec3 c) { return mix(c, 0.85 + 0.15 * (1.0 - exp(-(c - 0.85) / 0.15)), step(0.85, c)); }\n"
    "void main() {\n"
    "  vec2 d = (v_uv - u_focus) * u_post.w;\n"
    "  vec3 col = u_post.w > 0.0 ? vec3(grade(v_uv + d).r, grade(v_uv).g, grade(v_uv - d).b) : grade(v_uv);\n"
    "  vec2 vq = v_uv - 0.5;\n"
    "  col *= 1.0 - u_post.z * dot(vq, vq) * 1.4;\n"
    "  col = shoulder(split(col, v_uv));\n"
    "  if (u_contrast > 0.5) col = abs(col - split(ground(v_uv), v_uv)) * 1.3;   // the grid's brightness map: distance from the ground\n"
    "  col += (h21(FRAGXY + fract(u_time * 7.13) * 311.0) - 0.5) * u_post.y;\n"
    "  o = vec4(col, 1.0);\n"
    "}\n"
    "#endif\n";

static GLuint program(const char *const *parts, s32 n, const char *name)
{
    size_t len = 1;
    for (s32 i = 0; i < n; i++) len += strlen(parts[i]);
    char *src = malloc(len);
    src[0] = 0;
    for (s32 i = 0; i < n; i++) strcat(src, parts[i]);
    GLuint p = gfx_gl_program(src, name);
    free(src);
    return p;
}

#ifdef SM_GPU
// The gpu half builds its programs from the same bodies (bg_gpu.h).
char *bg_glsl(s32 which)
{
    const char *layers[] = { kFullscreenVS, "#ifdef FRAGMENT\n", kNoiseGLSL, "#endif\n", kLayersFS };
    const char *scene[] = { kSceneGLSL };
    const char *comb[] = { kFullscreenVS, "#ifdef FRAGMENT\n", kNoiseGLSL, "#endif\n", kCombFS };
    const char *down[] = { kFullscreenVS, kDownFS };
    const char *up[] = { kFullscreenVS, kUpFS };
    const char *grade[] = { kFullscreenVS, "#ifdef FRAGMENT\n", kNoiseGLSL, "#endif\n", kGradeFS };
    const char *const *parts[6] = { layers, scene, comb, down, up, grade };
    const s32 n[6] = { 5, 1, 5, 2, 2, 5 };
    if (which < 0 || which > 5) return NULL;
    size_t len = 1;
    for (s32 i = 0; i < n[which]; i++) len += strlen(parts[which][i]);
    char *src = malloc(len);
    if (!src) return NULL;
    src[0] = 0;
    for (s32 i = 0; i < n[which]; i++) strcat(src, parts[which][i]);
    return src;
}
#endif

static f32 clampf01(f32 x) { return x < 0 ? 0 : x > 1 ? 1 : x; }

// ---- the flame worker: renders the next morph step while the last two cross-fade ----
static struct {
    SDL_Thread *th;
    SDL_Mutex *mx;
    SDL_Condition *cv;
    bool busy, done;
    BgFlame fl[3];
    f32 t, amp;
    s32 size, gen, per_px;
    bool split;   // a new seed's first flames: the three rendered at once, one a thread (the room's background is waited for: shell_prewarm)
    f32 *out;
    size_t cap;
    f32 took;
} W;

typedef struct FlameJob { const BgFlame *fl; f32 t, amp; s32 size, per_px; f32 *out; } FlameJob;

// A new seed's first flames are kept in the cache ("ui/bgflames"), keyed by everything the render reads (the three flames' used
// transforms and framing, the time, the drift, the size, the points a pixel): the next launch's room background reads them instead of
// rendering (a few hundred ms of three cores; research/perf/launch.md). The pictures are the render's own floats.
static u64 flames_key(const BgFlame fl[3], f32 t, f32 amp, s32 size, s32 per_px)
{
    u64 h = 0x42474C46ull;
    for (s32 i = 0; i < 3; i++) {
        const s32 n = fl[i].n < 0 ? 0 : fl[i].n > 4 ? 4 : fl[i].n;
        h = sm_hash64(fl[i].xf, (size_t)n * sizeof fl[i].xf[0], h);   // (the transforms past n are never read)
        const f32 rest[4] = { fl[i].wsum, fl[i].cx, fl[i].cy, fl[i].span };
        const s32 ns[2] = { fl[i].n, fl[i].sym };
        h = sm_hash64(rest, sizeof rest, sm_hash64(ns, sizeof ns, h));
    }
    const f32 tv[2] = { t, amp };
    const s32 sv[2] = { size, per_px };
    return sm_hash64(sv, sizeof sv, sm_hash64(tv, sizeof tv, h));
}
static int flame_one(void *user)
{
    const FlameJob *j = user;
    bg_flame_render(j->fl, j->t, j->amp, j->size, j->per_px, j->out);
    return 0;
}

static int flame_worker(void *unused)
{
    (void)unused;
    SDL_LockMutex(W.mx);
    for (;;) {
        while (!W.busy) SDL_WaitCondition(W.cv, W.mx);
        BgFlame fl[3];
        memcpy(fl, W.fl, sizeof fl);
        f32 t = W.t, amp = W.amp;
        s32 size = W.size, per_px = W.per_px;
        const bool split = W.split;
        f32 *out = W.out;
        SDL_UnlockMutex(W.mx);
        u64 t0 = SDL_GetTicksNS();
        // (each flame is its own chaos game, its own random sequence: rendered on three threads, the pictures are the same; research/perf/launch.md)
        FlameJob jobs[3];
        SDL_Thread *th[3] = { NULL, NULL, NULL };
        const size_t bytes = (size_t)size * size * 2 * 3 * sizeof *out;
        const SmCacheKey key = { "ui", "bgflames", "first", flames_key(fl, t, amp, size, per_px), 1 };
        u8 *got = NULL;
        size_t gn = 0;
        if (split && sm_cache_get(&key, &got, &gn) && gn == bytes) {
            memcpy(out, got, bytes);
            free(got);
            SDL_LockMutex(W.mx);
            W.took = (f32)(SDL_GetTicksNS() - t0) / 1e9F;
            W.busy = false, W.done = true;
            continue;
        }
        free(got);
        for (s32 i = 0; i < 3; i++) {
            jobs[i] = (FlameJob){ &fl[i], t, amp, size, per_px, out + (size_t)i * size * size * 2 };
            if (split && i > 0) th[i] = SDL_CreateThread(flame_one, "bg flame", &jobs[i]);
        }
        for (s32 i = 0; i < 3; i++)
            if (!th[i]) flame_one(&jobs[i]);
        for (s32 i = 1; i < 3; i++)
            if (th[i]) SDL_WaitThread(th[i], NULL);
        if (split) sm_cache_put(&key, out, bytes);
        SDL_LockMutex(W.mx);
        W.took = (f32)(SDL_GetTicksNS() - t0) / 1e9F;
        W.busy = false, W.done = true;
    }
    return 0;
}

static void flame_upload(GLuint *t, const f32 *img, s32 size)
{
    if (!*t) glGenTextures(1, t);
    glBindTexture(GL_TEXTURE_2D, *t);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RG16F, size, size, 0, GL_RG, GL_FLOAT, img);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
}

static bool s_flames_sync;   // screenshot runs: new flames render on the spot (bg_set_sync)
void bg_set_sync(bool on) { s_flames_sync = on; }

// Keeps the flame textures current: new flames when the seed or symmetry changes (at full quality, on the
// worker: three 1024² flames are seconds of a low-end CPU, long enough for a netplay peer to be taken as
// gone; the layers draw without flames until they arrive), and while morphing a worker job per step,
// swapped in when the last cross-fade ends.
static void flames_update(const BgParams *p, f32 now)
{
    const s32 res = p->flame_res < 64 ? 64 : p->flame_res > 2048 ? 2048 : p->flame_res;
    const f32 ft = now * p->speed * p->flame_rate;
    const bool morph = p->flame_morph > 0.0F && p->flame_rate > 0.0F;
#ifdef SM_GPU
    const bool gpu = !gfx_backend_is_gl();
    if (gpu && B.fl_up) {   // the textures of the last render are still being uploaded (in bands over the frames)
        if (!bgg_fl_pump()) return;
        if (B.fl_up == 1) B.fl_ready = true, B.fl_pending = false, B.fl_xstart = now, B.fl_interval = 0.3F, B.fl_xfade = 1.0F;
        else B.fl_xstart = now, B.fl_xfade = 0.0F, B.fl_interval = B.fl_up_interval;
        B.fl_up = 0;
        return;
    }
#else
    const bool gpu = false;
#endif
    SDL_LockMutex(W.mx);
    bool busy = W.busy;
    SDL_UnlockMutex(W.mx);
    if (B.fl_first) {   // the new flames' job: in flight, or done
        SDL_LockMutex(W.mx);
        const bool got = W.done && W.gen == B.fl_gen;
        const s32 wres = W.size;
        if (got) W.done = false;
        SDL_UnlockMutex(W.mx);
        if (!got) return;
#ifdef SM_GPU
        if (gpu) {
            if (bgg_fl_begin(W.out, wres, true, false)) B.fl_res = wres, B.fl_first = false, B.fl_up = 1, B.fl_pending = false;
            return;
        }
#endif
        for (s32 i = 0; i < 3; i++) {
            const f32 *img = W.out + (size_t)i * wres * wres * 2;
            flame_upload(&B.fl_prev[i], img, wres), flame_upload(&B.fl_next[i], img, wres);
        }
        B.fl_res = wres;
        B.fl_first = false, B.fl_ready = true;
        B.fl_pending = false, B.fl_xstart = now, B.fl_interval = 0.3F, B.fl_xfade = 1.0F;
        busy = false;
    } else if (!B.fl_ready || B.fl_seed != p->flame_seed || B.fl_sym != p->flame_sym || B.fl_res != res) {
        if (busy) return;   // let the job in flight finish first (it owns W.out)
        if (!B.fl_ready || B.fl_seed != p->flame_seed || B.fl_sym != p->flame_sym)
            for (s32 i = 0; i < 3; i++) bg_flame_find((u32)p->flame_seed * 7919u + (u32)i * 104729u + 3u, p->flame_sym, &B.fl[i]);
        B.fl_seed = p->flame_seed, B.fl_sym = p->flame_sym, B.fl_res = res, B.fl_gen++;
        const f32 amp = morph ? p->flame_morph : 0.0F;
        if (W.th && !s_flames_sync) {
            SDL_LockMutex(W.mx);
            size_t need = (size_t)res * res * 2 * 3;
            if (need > W.cap) W.out = realloc(W.out, need * sizeof *W.out), W.cap = need;
            memcpy(W.fl, B.fl, sizeof W.fl);
            W.t = ft, W.amp = amp, W.size = res, W.gen = B.fl_gen, W.per_px = 8, W.split = true;
            W.done = false, W.busy = true;
            SDL_SignalCondition(W.cv);
            SDL_UnlockMutex(W.mx);
            B.fl_ready = false, B.fl_first = true;   // (the old flames, if any, stop drawing: they're another seed's)
            return;
        }
        f32 *img = malloc(sizeof(f32) * (size_t)res * res * 2 * (gpu ? 3 : 1));
        for (s32 i = 0; i < 3; i++) {
            bg_flame_render(&B.fl[i], ft, amp, res, 8, gpu ? img + (size_t)i * res * res * 2 : img);
            if (!gpu) flame_upload(&B.fl_prev[i], img, res), flame_upload(&B.fl_next[i], img, res);
        }
#ifdef SM_GPU
        if (gpu) bgg_fl_begin(img, res, true, true);   // (on the spot: the screenshot's first frame has its flames)
#endif
        free(img);
        B.fl_ready = true;
        B.fl_pending = false, B.fl_xstart = now, B.fl_interval = 0.3F, B.fl_xfade = 1.0F;
        SDL_LockMutex(W.mx);
        W.done = false;
        SDL_UnlockMutex(W.mx);
        busy = false;
    }
    if (!morph || !W.th) {
        B.fl_xfade = 1.0F;
        return;
    }
    B.fl_xfade = clampf01((now - B.fl_xstart) / B.fl_interval);
    SDL_LockMutex(W.mx);
    if (W.done) {
        W.done = false;
        if (W.gen == B.fl_gen) B.fl_pending = true;
    }
    if (B.fl_pending && B.fl_xfade >= 1.0F && gpu) {   // the fade is over: last <- next, next <- the new render (once it is uploaded)
#ifdef SM_GPU
        if (bgg_fl_begin(W.out, res, false, false)) {
            B.fl_pending = false, B.fl_up = 2, B.fl_up_interval = W.took > 0.12F ? W.took * 1.15F : 0.12F;
        }
#endif
    } else if (B.fl_pending && B.fl_xfade >= 1.0F) {   // the fade is over: last <- next, next <- the new render
        for (s32 i = 0; i < 3; i++) {
            GLuint t = B.fl_prev[i];
            B.fl_prev[i] = B.fl_next[i], B.fl_next[i] = t;
            flame_upload(&B.fl_next[i], W.out + (size_t)i * res * res * 2, res);
        }
        B.fl_pending = false, B.fl_xstart = now, B.fl_xfade = 0.0F;
        B.fl_interval = W.took > 0.12F ? W.took * 1.15F : 0.12F;
    }
    if (!W.busy && !B.fl_pending) {
        size_t need = (size_t)res * res * 2 * 3;
        if (need > W.cap) W.out = realloc(W.out, need * sizeof *W.out), W.cap = need;
        memcpy(W.fl, B.fl, sizeof W.fl);
        W.t = ft + B.fl_interval * p->speed * p->flame_rate, W.amp = p->flame_morph, W.size = res, W.gen = B.fl_gen, W.per_px = 4, W.split = false;
        W.busy = true;
        SDL_SignalCondition(W.cv);
    }
    SDL_UnlockMutex(W.mx);
}

#ifdef SM_GPU
void bg_flames_update(const BgParams *p, f32 now) { flames_update(p, now); }
// The flames of `p` made ahead (the shell's idle frames call this until it is true): the same job the first frame of a room would start, on the
// worker, and its textures uploaded in bands over the frames. True once the flames of this seed are drawn-ready (a preset without flames: at once).
bool bg_flames_prewarm(const BgParams *p, f32 now)
{
    if (p->frac_layers <= 0) return true;
    flames_update(p, now);
    return B.fl_ready && !B.fl_up && !B.fl_first && B.fl_seed == p->flame_seed && B.fl_sym == p->flame_sym;
}
bool bg_flames_ready(void) { return B.fl_ready; }
f32 bg_flames_xfade(void) { return B.fl_xfade; }
bool bg_lum_wanted(void) { return B.want_lum; }
void bg_lum_deliver(const f32 *lum)
{
    memcpy(B.lum_px, lum, sizeof B.lum_px);
    B.lum_ok = true;
}
#endif

bool bg_init(void)
{
    W.mx = SDL_CreateMutex();
    W.cv = SDL_CreateCondition();
    W.th = SDL_CreateThread(flame_worker, "bg flames", NULL);
#ifdef SM_GPU
    if (!gfx_backend_is_gl()) {
        B.ready = bgg_init();
        return B.ready;
    }
#endif
    const char *layers[] = { kFullscreenVS, "#ifdef FRAGMENT\n", kNoiseGLSL, "#endif\n", kLayersFS };
    const char *scene[] = { kSceneGLSL };
    const char *comb[] = { kFullscreenVS, "#ifdef FRAGMENT\n", kNoiseGLSL, "#endif\n", kCombFS };
    const char *down[] = { kFullscreenVS, kDownFS };
    const char *up[] = { kFullscreenVS, kUpFS };
    const char *grade[] = { kFullscreenVS, "#ifdef FRAGMENT\n", kNoiseGLSL, "#endif\n", kGradeFS };
    B.p_layers = program(layers, 5, "bg layers");
    B.p_scene = program(scene, 1, "bg scene");
    B.p_comb = program(comb, 5, "bg combine");
    B.p_down = program(down, 2, "bg bloom down");
    B.p_up = program(up, 2, "bg bloom up");
    B.p_grade = program(grade, 5, "bg grade");
    if (!B.p_layers || !B.p_scene || !B.p_comb || !B.p_down || !B.p_up || !B.p_grade) return false;
    glGenVertexArrays(1, &B.vao_empty);
    GLuint *vaos[2] = { &B.vao_static, &B.vao_rib }, *vbos[2] = { &B.vbo_static, &B.vbo_rib };
    for (s32 i = 0; i < 2; i++) {
        glGenVertexArrays(1, vaos[i]);
        glGenBuffers(1, vbos[i]);
        glBindVertexArray(*vaos[i]);
        glBindBuffer(GL_ARRAY_BUFFER, *vbos[i]);
        const GLsizei st = sizeof(BgVert);
        glEnableVertexAttribArray(0), glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, st, (void *)offsetof(BgVert, pos));
        glEnableVertexAttribArray(1), glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, st, (void *)offsetof(BgVert, nrm));
        glEnableVertexAttribArray(2), glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE, st, (void *)offsetof(BgVert, org));
        glEnableVertexAttribArray(3), glVertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, st, (void *)offsetof(BgVert, phase));
    }
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    B.ready = true;
    return true;
}

static void target(Target *t, u32 w, u32 h)
{
    if (t->tex && t->w == w && t->h == h) return;
    if (!t->tex) glGenTextures(1, &t->tex), glGenFramebuffers(1, &t->fbo);
    t->w = w, t->h = h;
    glBindTexture(GL_TEXTURE_2D, t->tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16F, (GLsizei)w, (GLsizei)h, 0, GL_RGBA, GL_HALF_FLOAT, NULL);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindFramebuffer(GL_FRAMEBUFFER, t->fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t->tex, 0);
}

static f32 s_layer_scale = 0.5F;
static bool s_flame_only;   // last frame drew no scene (no shards, needles, core or ribbons): combine and bloom at the
                            // layers' resolution (the flames are soft; the grade upsamples, and its grain stays sharp)
static void targets(u32 w, u32 h, f32 ss)
{
    u32 sw = (u32)((f32)w * ss), sh = (u32)((f32)h * ss);
    if (sw < 16) sw = 16;
    if (sh < 16) sh = 16;
    u32 lw = (u32)((f32)w * s_layer_scale), lh = (u32)((f32)h * s_layer_scale);
    target(&B.layers, lw > 0 ? lw : 1, lh > 0 ? lh : 1);
    const u32 cw = s_flame_only ? B.layers.w : w, ch = s_flame_only ? B.layers.h : h;
    target(&B.comb, cw, ch);
    for (s32 i = 0; i < NBLOOM; i++) {
        u32 d = 2u << i;
        target(&B.bloom[i], cw / d > 0 ? cw / d : 1, ch / d > 0 ? ch / d : 1);
    }
    bool rescene = B.sw != sw || B.sh != sh;
    target(&B.scene, sw, sh);
    if (rescene || !B.depth) {
        if (!B.depth) glGenRenderbuffers(1, &B.depth);
        glBindRenderbuffer(GL_RENDERBUFFER, B.depth);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, (GLsizei)sw, (GLsizei)sh);
        glBindFramebuffer(GL_FRAMEBUFFER, B.scene.fbo);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, B.depth);
        B.sw = sw, B.sh = sh;
    }
    B.w = w, B.h = h;
}

static bool geo_changed(const BgParams *p)
{
    if (!B.have_geo) return true;
    for (s32 i = 0; i < kBgParamCount; i++) {
        const BgParamDef *d = &kBgParams[i];
        if (d->geo && memcmp((const char *)p + d->off, (const char *)&B.geo_key + d->off, 4)) return true;
    }
    return false;
}

// ---- matrices (column-major) ----
typedef struct M4 { f32 m[16]; } M4;
static M4 m4_mul(M4 a, M4 b)
{
    M4 r;
    for (s32 c = 0; c < 4; c++)
        for (s32 rr = 0; rr < 4; rr++) {
            f32 s = 0;
            for (s32 k = 0; k < 4; k++) s += a.m[k * 4 + rr] * b.m[c * 4 + k];
            r.m[c * 4 + rr] = s;
        }
    return r;
}
static M4 m4_persp(f32 fovy, f32 aspect, f32 n, f32 f)
{
    f32 t = 1.0F / tanf(fovy * 0.5F);
    M4 r = { { 0 } };
    r.m[0] = t / aspect, r.m[5] = t, r.m[10] = (f + n) / (n - f), r.m[11] = -1.0F, r.m[14] = 2.0F * f * n / (n - f);
    return r;
}
static M4 m4_axis(f32 x, f32 y, f32 z, f32 a)
{
    f32 l = sqrtf(x * x + y * y + z * z);
    x /= l, y /= l, z /= l;
    f32 c = cosf(a), s = sinf(a), t = 1.0F - c;
    M4 r = { { t * x * x + c, t * x * y + s * z, t * x * z - s * y, 0, t * x * y - s * z, t * y * y + c, t * y * z + s * x, 0,
               t * x * z + s * y, t * y * z - s * x, t * z * z + c, 0, 0, 0, 0, 1 } };
    return r;
}
static M4 m4_look(f32 ex, f32 ey, f32 ez)   // at the origin, y up
{
    f32 fx = -ex, fy = -ey, fz = -ez, l = sqrtf(fx * fx + fy * fy + fz * fz);
    fx /= l, fy /= l, fz /= l;
    f32 sx = fy * 0 - fz * 1, sy = fz * 0 - fx * 0, sz = fx * 1 - fy * 0;
    l = sqrtf(sx * sx + sy * sy + sz * sz);
    sx /= l, sy /= l, sz /= l;
    f32 ux = sy * fz - sz * fy, uy = sz * fx - sx * fz, uz = sx * fy - sy * fx;
    M4 r = { { sx, ux, -fx, 0, sy, uy, -fy, 0, sz, uz, -fz, 0, 0, 0, 0, 1 } };
    r.m[12] = -(sx * ex + sy * ey + sz * ez), r.m[13] = -(ux * ex + uy * ey + uz * ez), r.m[14] = fx * ex + fy * ey + fz * ez;
    return r;
}

static void fullscreen(const Target *t, u32 vw, u32 vh)
{
    glBindFramebuffer(GL_FRAMEBUFFER, t ? t->fbo : gfx_gl_screen_fbo);
    glViewport(0, 0, (GLsizei)(t ? t->w : vw), (GLsizei)(t ? t->h : vh));
    glBindVertexArray(B.vao_empty);
    glDrawArrays(GL_TRIANGLES, 0, 3);
}
static void tex(GLuint prog, const char *name, s32 unit, GLuint t)
{
    glActiveTexture(GL_TEXTURE0 + (GLenum)unit);
    glBindTexture(GL_TEXTURE_2D, t);
    glUniform1i(glGetUniformLocation(prog, name), unit);
}
#define U(prog, n) glGetUniformLocation(prog, n)

void bg_render(const BgParams *p, f32 time, u32 fw, u32 fh, u32 target_fbo)
{
    if (!B.ready) return;
    u64 t0 = SDL_GetTicksNS();
#ifdef SM_GPU
    if (!gfx_backend_is_gl()) {
        bgg_render(p, time, fw, fh);
        B.ms = B.ms * 0.9F + (f32)(SDL_GetTicksNS() - t0) / 1e6F * 0.1F;
        return;
    }
#endif
    s_layer_scale = p->layer_res;
    if ((f32)fh * s_layer_scale > 1080.0F) s_layer_scale = 1080.0F / (f32)fh;   // the engine: at most 1080 lines (as the mockup drew them)
    const u32 comb_was = B.comb.w;
    targets(fw, fh, p->supersample);
    const f32 t = time * p->speed, aspect = (f32)fw / (f32)fh;
    const f32 focus[2] = { p->focus_x, 1.0F - p->focus_y };   // GL uv: y up
    glDisable(GL_BLEND);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    // update_every n: the layers, scene and bloom are redrawn every n-th frame and kept between (the flames move
    // slowly); the grade below still runs every frame, so grain and the screen stay at the display's rate
    static u32 s_frame;
    static bool s_have_bloom;
    const bool reuse = p->update_every > 1 && s_have_bloom && B.comb.w == comb_was && (s_frame++ % (u32)p->update_every) != 0;
    if (reuse) goto grade;
    s_have_bloom = true;

    // 1. layers
    glUseProgram(B.p_layers);
    glUniform2fv(U(B.p_layers, "u_res"), 1, (f32[]){ (f32)B.layers.w, (f32)B.layers.h });
    glUniform2fv(U(B.p_layers, "u_focus"), 1, focus);
    glUniform1f(U(B.p_layers, "u_time"), t);
    glUniform1f(U(B.p_layers, "u_seed"), (f32)(p->seed % 97) * 1.37F);
    if (p->frac_layers > 0) flames_update(p, time);
    static const char *const kFl[6] = { "u_fl0", "u_fl1", "u_fl2", "u_fn0", "u_fn1", "u_fn2" };
    for (s32 i = 0; i < 6; i++) tex(B.p_layers, kFl[i], i, i < 3 ? B.fl_prev[i] : B.fl_next[i - 3]);
    glUniform4fv(U(B.p_layers, "u_frac3"), 1, (f32[]){ B.fl_xfade, p->frac_zoom, p->frac_color, p->frac_accent });
    glUniform4fv(U(B.p_layers, "u_frac"), 1, (f32[]){ p->frac_amt, p->frac_light, p->frac_scale, p->frac_sharp });
    glUniform4fv(U(B.p_layers, "u_frac2"), 1, (f32[]){ (f32)(B.fl_ready ? p->frac_layers : 0), 0, p->frac_speed, 0 });
    glUniform4fv(U(B.p_layers, "u_cloud"), 1, (f32[]){ p->cloud_amt, p->cloud_scale, p->cloud_warp, p->erase });
    fullscreen(&B.layers, 0, 0);

    // 2. scene
    if (geo_changed(p)) {
        BgVert *v = NULL;
        B.n_static = bg_geom_static(p, &v);
        glBindBuffer(GL_ARRAY_BUFFER, B.vbo_static);
        glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)B.n_static * (GLsizeiptr)sizeof(BgVert), v, GL_STATIC_DRAW);
        free(v);
        B.geo_key = *p, B.have_geo = true;
    }
    s32 cap = bg_geom_ribbon_cap(p);
    if (cap > B.rib_cap) B.rib = realloc(B.rib, (size_t)cap * sizeof *B.rib), B.rib_cap = cap;
    s32 nrib = p->ribbons > 0 ? bg_geom_ribbons(p, t, B.rib, B.rib_cap) : 0;
    if (nrib) {
        glBindBuffer(GL_ARRAY_BUFFER, B.vbo_rib);
        glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)nrib * (GLsizeiptr)sizeof(BgVert), B.rib, GL_STREAM_DRAW);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, B.scene.fbo);
    glViewport(0, 0, (GLsizei)B.scene.w, (GLsizei)B.scene.h);
    static bool s_scene_clear;   // an empty scene (no shards, needles, core or ribbons) stays cleared
    const bool empty = B.n_static == 0 && nrib == 0;
    s_flame_only = empty;   // (sizes the combine and bloom targets from the next frame on)
    if (empty && s_scene_clear) goto combine;
    s_scene_clear = empty;
    glClearColor(0, 0, 0, 0);
    glClearDepth(1.0);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glDepthMask(GL_TRUE);
    f32 yaw = p->sway * 0.35F * sinf(t * 0.13F), pitch = p->sway * 0.2F * sinf(t * 0.1F + 1.0F);
    f32 ex = p->cam_dist * sinf(yaw) * cosf(pitch), ey = p->cam_dist * sinf(pitch), ez = p->cam_dist * cosf(yaw) * cosf(pitch);
    M4 vp = m4_mul(m4_persp(p->fov * 0.0174533F, aspect, 0.1F, 200.0F), m4_look(ex, ey, ez));
    f32 ft = p->fan_tilt * 0.0174533F, fy = p->fan_yaw * 0.0174533F;
    M4 model = m4_axis(sinf(fy) * cosf(ft), sinf(ft), cosf(fy) * cosf(ft), p->spin * t);
    f32 la = p->light_az * 0.0174533F, le = p->light_el * 0.0174533F;
    glUseProgram(B.p_scene);
    glUniformMatrix4fv(U(B.p_scene, "u_model"), 1, GL_FALSE, model.m);
    glUniformMatrix4fv(U(B.p_scene, "u_vp"), 1, GL_FALSE, vp.m);
    glUniform2fv(U(B.p_scene, "u_shift"), 1, (f32[]){ focus[0] * 2.0F - 1.0F, focus[1] * 2.0F - 1.0F });
    glUniform1f(U(B.p_scene, "u_time"), t);
    glUniform1f(U(B.p_scene, "u_pulse"), p->pulse);
    glUniform1f(U(B.p_scene, "u_grow"), 1.0F);
    glUniform3fv(U(B.p_scene, "u_cam"), 1, (f32[]){ ex, ey, ez });
    glUniform3fv(U(B.p_scene, "u_L"), 1, (f32[]){ sinf(la) * cosf(le), sinf(le), cosf(la) * cosf(le) });
    glUniform4fv(U(B.p_scene, "u_mat0"), 1, (f32[]){ p->tone_base, p->diffuse, p->metal, p->spec });
    glUniform4fv(U(B.p_scene, "u_mat1"), 1, (f32[]){ p->shininess, p->rim, p->fog, p->needle_glow });
    glUniform4fv(U(B.p_scene, "u_rib"), 1, (f32[]){ p->rib_alpha, p->rib_edge, p->cam_dist, p->rib_tone });
    glBindVertexArray(B.vao_static);
    glDrawArrays(GL_TRIANGLES, 0, B.n_static);
    if (nrib) {
        glEnable(GL_BLEND);
        glBlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        glBlendEquation(GL_FUNC_ADD);
        glDepthMask(GL_FALSE);
        glBindVertexArray(B.vao_rib);
        glDrawArrays(GL_TRIANGLES, 0, nrib);
        glDepthMask(GL_TRUE);
        glDisable(GL_BLEND);
    }
    glDisable(GL_DEPTH_TEST);

combine:
    // 3. combine
    glUseProgram(B.p_comb);
    tex(B.p_comb, "u_layers", 0, B.layers.tex);
    tex(B.p_comb, "u_scene", 1, B.scene.tex);
    glUniform2fv(U(B.p_comb, "u_focus"), 1, focus);
    glUniform2fv(U(B.p_comb, "u_zoom"), 1, (f32[]){ p->zoom_bg, p->zoom_fg });
    fullscreen(&B.comb, 0, 0);

    // 4. bloom
    glUseProgram(B.p_down);
    for (s32 i = 0; i < NBLOOM; i++) {
        const Target *src = i ? &B.bloom[i - 1] : &B.comb;
        tex(B.p_down, "u_src", 0, src->tex);
        glUniform2fv(U(B.p_down, "u_texel"), 1, (f32[]){ 0.5F / (f32)src->w, 0.5F / (f32)src->h });
        glUniform1f(U(B.p_down, "u_extract"), i ? 0.0F : 1.0F);
        glUniform1f(U(B.p_down, "u_thresh"), p->bloom_thresh);
        fullscreen(&B.bloom[i], 0, 0);
    }
    glUseProgram(B.p_up);
    glEnable(GL_BLEND);
    glBlendFuncSeparate(GL_ONE, GL_ONE, GL_ONE, GL_ONE);
    for (s32 i = NBLOOM - 1; i > 0; i--) {
        tex(B.p_up, "u_src", 0, B.bloom[i].tex);
        glUniform2fv(U(B.p_up, "u_texel"), 1, (f32[]){ 1.0F / (f32)B.bloom[i].w, 1.0F / (f32)B.bloom[i].h });
        glUniform1f(U(B.p_up, "u_gk"), p->glow_size);
        fullscreen(&B.bloom[i - 1], 0, 0);
    }
    glDisable(GL_BLEND);

grade:
    // 5. grade
    glUseProgram(B.p_grade);
    tex(B.p_grade, "u_comb", 0, B.comb.tex);
    tex(B.p_grade, "u_bloom", 1, B.bloom[0].tex);
    glUniform3fv(U(B.p_grade, "u_bg0"), 1, p->bg0);
    glUniform3fv(U(B.p_grade, "u_bg1"), 1, p->bg1);
    glUniform3fv(U(B.p_grade, "u_ink0"), 1, p->ink0);
    glUniform3fv(U(B.p_grade, "u_ink1"), 1, p->ink1);
    glUniform3fv(U(B.p_grade, "u_ink2"), 1, p->ink2);
    glUniform3fv(U(B.p_grade, "u_light"), 1, p->light);
    glUniform3fv(U(B.p_grade, "u_accent"), 1, p->accent);
    glUniform4fv(U(B.p_grade, "u_post"), 1, (f32[]){ p->exposure, p->grain, p->vignette, p->chroma });
    glUniform2fv(U(B.p_grade, "u_focus"), 1, focus);
    glUniform2fv(U(B.p_grade, "u_res"), 1, (f32[]){ (f32)fw, (f32)fh });
    glUniform1f(U(B.p_grade, "u_bloomk"), p->bloom);
    glUniform1f(U(B.p_grade, "u_bgr"), p->bg_radius);
    glUniform1f(U(B.p_grade, "u_time"), time);
    glUniform1f(U(B.p_grade, "u_glowink"), p->glow_ink);
    glUniform1f(U(B.p_grade, "u_fracadd"), p->frac_add);
    glUniform1f(U(B.p_grade, "u_glow"), p->glow);
    glUniform1f(U(B.p_grade, "u_contrast"), 0.0F);
    glUniform4fv(U(B.p_grade, "u_split"), 1, (f32[]){ p->split_amt, p->split_soft, 0.0F, 0.0F });
    glUniform3fv(U(B.p_grade, "u_splitl"), 1, p->split_left);
    glUniform3fv(U(B.p_grade, "u_splitr"), 1, p->split_right);
    glBindFramebuffer(GL_FRAMEBUFFER, target_fbo);
    glViewport(0, 0, (GLsizei)fw, (GLsizei)fh);
    glBindVertexArray(B.vao_empty);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    // 6. the brightness map for the grid (main.c): the same grade, without grain or fringing, into a
    // small target read back to the CPU as luminance, rows top-down
    if (B.want_lum) {
        target(&B.lum, BG_LUM_W, BG_LUM_H);
        glUniform4fv(U(B.p_grade, "u_post"), 1, (f32[]){ p->exposure, 0.0F, p->grid_src ? 0.0F : p->vignette, 0.0F });
        glUniform1f(U(B.p_grade, "u_contrast"), (f32)p->grid_src);
        glBindFramebuffer(GL_FRAMEBUFFER, B.lum.fbo);
        glViewport(0, 0, BG_LUM_W, BG_LUM_H);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        // read into one pixel buffer and map the other (last frame's): the map is a frame late, never a stall
        const GLsizeiptr bytes = (GLsizeiptr)BG_LUM_W * BG_LUM_H * 4 * (GLsizeiptr)sizeof(f32);
        if (!B.lum_pbo[0]) {
            glGenBuffers(2, B.lum_pbo);
            for (s32 i = 0; i < 2; i++) {
                glBindBuffer(GL_PIXEL_PACK_BUFFER, B.lum_pbo[i]);
                glBufferData(GL_PIXEL_PACK_BUFFER, bytes, NULL, GL_STREAM_READ);
            }
        }
        const s32 w = B.lum_frame & 1;
        glPixelStorei(GL_PACK_ALIGNMENT, 4);
        glBindBuffer(GL_PIXEL_PACK_BUFFER, B.lum_pbo[w]);
        glReadPixels(0, 0, BG_LUM_W, BG_LUM_H, GL_RGBA, GL_FLOAT, 0);
        if (B.lum_frame++ > 0) {
            glBindBuffer(GL_PIXEL_PACK_BUFFER, B.lum_pbo[w ^ 1]);
            const f32 *px = glMapBufferRange(GL_PIXEL_PACK_BUFFER, 0, bytes, GL_MAP_READ_BIT);
            if (px) {
                for (s32 y = 0; y < BG_LUM_H; y++)
                    for (s32 x = 0; x < BG_LUM_W; x++) {
                        const f32 *c = px + ((BG_LUM_H - 1 - y) * BG_LUM_W + x) * 4;
                        B.lum_px[y * BG_LUM_W + x] = 0.2126F * c[0] + 0.7152F * c[1] + 0.0722F * c[2];
                    }
                glUnmapBuffer(GL_PIXEL_PACK_BUFFER);
                B.lum_ok = true;
            }
        }
        glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
        glBindFramebuffer(GL_FRAMEBUFFER, target_fbo);
        glViewport(0, 0, (GLsizei)fw, (GLsizei)fh);
    }
    glBindVertexArray(0);
    glUseProgram(0);
    glActiveTexture(GL_TEXTURE0);
    B.ms = B.ms * 0.9F + (f32)(SDL_GetTicksNS() - t0) / 1e6F * 0.1F;
}

f32 bg_last_ms(void) { return B.ms; }

void bg_want_brightness(bool on) { B.want_lum = on; }
static const f32 *s_lum_override;
void bg_brightness_override(const f32 *map) { s_lum_override = map; }
const f32 *bg_brightness(void) { return s_lum_override ? s_lum_override : B.want_lum && B.lum_ok ? B.lum_px : NULL; }

// The backdrop drawn at `scale` of the target's size into a picture of its own and scaled up into the target (linear): the LOW tier's
// select screen on GL (cssview's bg_lite), whose fill was most of a slow machine's frame. The SDL_GPU backend, and scale 1, draw as
// bg_render.
void bg_render_small(const BgParams *p, f32 time, u32 fw, u32 fh, u32 target_fbo, f32 scale)
{
#ifdef SM_GPU
    if (!gfx_backend_is_gl()) { bg_render(p, time, fw, fh, target_fbo); return; }
#endif
    if (!B.ready || scale >= 1.0F || scale <= 0.0F) { bg_render(p, time, fw, fh, target_fbo); return; }
    u32 sw = (u32)((f32)fw * scale + 0.5F), sh = (u32)((f32)fh * scale + 0.5F);
    if (sw < 16) sw = 16;
    if (sh < 16) sh = 16;
    target(&B.small, sw, sh);
    bg_render(p, time, sw, sh, B.small.fbo);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, B.small.fbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, target_fbo);
    glBlitFramebuffer(0, 0, (GLint)sw, (GLint)sh, 0, 0, (GLint)fw, (GLint)fh, GL_COLOR_BUFFER_BIT, GL_LINEAR);
    glBindFramebuffer(GL_FRAMEBUFFER, target_fbo);
    glViewport(0, 0, (GLsizei)fw, (GLsizei)fh);
}
