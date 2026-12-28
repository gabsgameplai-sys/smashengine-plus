// postfx.c — the match scene's bloom (postfx.h). One set of GLSL bodies for both backends; the gl half runs on framebuffer copies, the gpu half
// on the select screen's canvas (css/cssgpu.h).
#include "postfx.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "gfx.h"
#include "gfx_gl.h"
#ifdef SM_GPU
#include "css/cssgpu.h"
#endif

// ---- the parameters ----
typedef struct Params {
    f32 thresh, gain, w[4], k;
    f32 ceil;   // the brightest encoded scene value the bright pass reads (claim ult.post.scene-ceiling)
} Params;

static f32 envf(const char *name, f32 def)
{
    const char *e = SDL_getenv(name);
    return e && *e ? (f32)atof(e) : def;
}

static Params params(void)
{
    // the stage's render/render_param.prc glare_param: base_ (the threshold) and rate_ (the gain), 0.925 and 3 on almost every stage (claim
    // ult.post.glare-param); the combine weights are its effect_glare_ratio0..3, the same on every stage read
    Params p = { envf("SM_BLOOM_THRESH", g_stage_bloom_thresh > 0.0F ? g_stage_bloom_thresh : 0.925F),
                 envf("SM_BLOOM_GAIN", g_stage_bloom_rate > 0.0F ? g_stage_bloom_rate : 3.0F), { 0.32F, 0.10F, 0.20F, 0.25F },
                 envf("SM_BLOOM_K", g_stage_bloom_k >= 0.0F ? g_stage_bloom_k : 1.0F), 0.0F };
    // The game's scene target is A2B10G10R10 UNORM holding half the colour (the stage and effect shaders' x c13[0] 0.5), so nothing above 2 in
    // linear light reaches its bright pass, however bright the draw (claim ult.post.scene-ceiling); ours keeps the full value in RGBA16F
    p.ceil = powf(envf("SM_BLOOM_CEIL", 2.0F), 1.0F / 2.2F);
    p.w[0] = envf("SM_BLOOM_W1", p.w[0]), p.w[1] = envf("SM_BLOOM_W2", p.w[1]), p.w[2] = envf("SM_BLOOM_W3", p.w[2]), p.w[3] = envf("SM_BLOOM_W4", p.w[3]);
    return p;
}

bool postfx_bloom_wanted(bool def)
{
    const char *e = SDL_getenv("SM_BLOOM");
    return e && *e ? atoi(e) != 0 : def;
}

// ---- the shaders ----
// The game's glare (claim ult.post.bloom-chain; fragments 1b4de458, 7e490da1 / 4518fb93 / 275dbbbe / 6f4649f6, d3733d3a, 0b57b170, 4ef42df3).
// Its scene holds half the linear colour (s = D / 2, D the picture's linear light before the grading); ours holds the picture encoded with the
// grading applied, so D = c^2.2 here, and the chain keeps the game's units (s) from the bright pass on.
static const char *const kVS =
    "#ifdef VERTEX\n"
    "out vec2 v_uv;\n"
    "void main() { vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2)); v_uv = p; gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0); }\n"
    "#endif\n";

// The bright pass at a quarter of the frame, one bilinear tap per texel. The game's s / max(s) x max(max(s) - T / 2, 0) x G x 2 is, with D = 2 s,
// D / max(D) x max(max(D) - T, 0) x G (in s units).
static const char *const kExtractFS =
    "#ifdef FRAGMENT\n"
    "in vec2 v_uv;\n"
    "uniform sampler2D u_src;\n"
    "uniform float u_thresh, u_gain, u_ceil;\n"
    "layout(location = 0) out vec4 o;\n"
    "void main() {\n"
    "  vec2 uv = v_uv;\n"
    "#ifdef SRC_NATURAL\n"
    "  uv.y = 1.0 - uv.y;\n"
    "#endif\n"
    "  vec4 t = texture(u_src, uv);\n"
    "  vec3 c = pow(clamp(t.rgb, vec3(0.0), vec3(u_ceil)), vec3(2.2));\n"   // (no more than the game's scene holds: Params.ceil)
    "  float m = max(max(c.r, c.g), max(c.b, 0.002));\n"
    "  float keep = clamp(t.a * 8.0, 0.0, 1.0);\n"   // alpha under 0.125: a share of the glow only (ult_model.c, the sky dome's $SM_ULT_SKYBLOOM)
    "  o = vec4(c / m * max(m - u_thresh, 0.0) * u_gain * keep, 1.0);\n"
    "}\n"
    "#endif\n";

// A reduction to half its source: a 3 x 3 tent (1 2 1) of bilinear taps one destination texel apart.
static const char *const kDownFS =
    "#ifdef FRAGMENT\n"
    "in vec2 v_uv;\n"
    "uniform sampler2D u_src;\n"
    "uniform vec2 u_texel;\n"   // 1 / the destination's size
    "layout(location = 0) out vec4 o;\n"
    "void main() {\n"
    "  vec3 s = vec3(0.0);\n"
    "  for (int y = -1; y <= 1; y++) for (int x = -1; x <= 1; x++)\n"
    "    s += texture(u_src, v_uv + u_texel * vec2(float(x), float(y))).rgb * float((2 - abs(x)) * (2 - abs(y)));\n"
    "  o = vec4(s * 0.0625, 1.0);\n"
    "}\n"
    "#endif\n";

// The four reductions weighted at the bright pass's size, clamped to 1 and raised to 2.2: the game's combine.
static const char *const kSumFS =
    "#ifdef FRAGMENT\n"
    "in vec2 v_uv;\n"
    "uniform sampler2D u_l1, u_l2, u_l3, u_l4;\n"
    "uniform vec4 u_w;\n"
    "layout(location = 0) out vec4 o;\n"
    "void main() {\n"
    "  vec3 s = texture(u_l1, v_uv).rgb * u_w.x + texture(u_l2, v_uv).rgb * u_w.y + texture(u_l3, v_uv).rgb * u_w.z + texture(u_l4, v_uv).rgb * u_w.w;\n"
    "  o = vec4(pow(clamp(s, 0.0, 1.0), vec3(2.2)), 1.0);\n"
    "}\n"
    "#endif\n";

// The scene decoded, the glare added (x 2: the game's units to D), encoded again.
static const char *const kCompFS =
    "#ifdef FRAGMENT\n"
    "in vec2 v_uv;\n"
    "uniform sampler2D u_scene, u_bloom;\n"
    "#ifdef DEPTH_OUT\n"
    "uniform sampler2D u_depth;\n"   // the scene's depth, carried over for the effects drawn next
    "#endif\n"
    "uniform float u_k;\n"
    "uniform vec4 u_g0;\n"   // the grade: saturation, contrast, flash, -
    "uniform vec4 u_g1;\n"   // the grade: tint rgb, the rim lights' strength
    "uniform vec4 u_g2;\n"   // the extended grade (postfx_set_grade_x): the shadows' colour rgb, the sharpening
    "uniform vec4 u_g3;\n"   // the highlights' colour rgb, the chromatic split
    "uniform vec4 u_g4;\n"   // the picture's roll (radians), its aspect, the zoom (>= 1), the vignette
    "uniform vec4 u_g5;\n"   // the bodies' grade (fighters on, saturation, gain, toning share) and below the dither
    "uniform vec4 u_g6;\n"
    "layout(location = 0) out vec4 o;\n"
    "vec3 enc(vec2 uv) {\n"   // the scene decoded, the glare added, encoded again
    "#ifdef SRC_NATURAL\n"
    "  vec3 c = texture(u_scene, vec2(uv.x, 1.0 - uv.y)).rgb;\n"
    "#else\n"
    "  vec3 c = texture(u_scene, uv).rgb;\n"
    "#endif\n"
    "  vec3 l = pow(max(c, vec3(0.0)), vec3(2.2)) + texture(u_bloom, uv).rgb * (2.0 * u_k);\n"
    "  return pow(min(l, vec3(1.0)), vec3(1.0 / 2.2));\n"
    "}\n"
    "void main() {\n"
    "  vec2 uv = v_uv;\n"
    "  if (u_g4.x != 0.0 || u_g4.z != 1.0) {\n"   // (a roll about the middle, cropped in so the corners stay filled)
    "    vec2 p = (uv - 0.5) * vec2(u_g4.y, 1.0);\n"
    "    float cs = cos(u_g4.x), sn = sin(u_g4.x);\n"
    "    p = vec2(cs * p.x - sn * p.y, sn * p.x + cs * p.y) / u_g4.z;\n"
    "    uv = p / vec2(u_g4.y, 1.0) + 0.5;\n"
    "  }\n"
    "  vec3 e;\n"
    "  if (u_g3.w > 0.0) {\n"   // (the cut's chromatic split: red and blue pushed apart along the radius)
    "    vec2 d = (uv - 0.5) * u_g3.w;\n"
    "    e = vec3(enc(uv + d).r, enc(uv).g, enc(uv - d).b);\n"
    "  } else e = enc(uv);\n"
    "  if (u_g2.w > 0.0) {\n"   // (sharpening: the picture minus its four neighbours' blur)
    "    vec2 t = 1.0 / vec2(textureSize(u_scene, 0));\n"
    "    vec3 b = (enc(uv + vec2(t.x, 0.0)) + enc(uv - vec2(t.x, 0.0)) + enc(uv + vec2(0.0, t.y)) + enc(uv - vec2(0.0, t.y))) * 0.25;\n"
    "    e = clamp(e + (e - b) * u_g2.w, 0.0, 1.0);\n"
    "  }\n"
    "  float lum = dot(e, vec3(0.299, 0.587, 0.114));\n"   // (the MLG final blow's grade: postfx_set_grade; identity by default)
    "  vec3 e0 = e;\n"
    "  e = mix(vec3(lum), e, u_g0.x);\n"
    "  e = (e - 0.5) * u_g0.y + 0.5;\n"
    "  float lg = dot(e, vec3(0.299, 0.587, 0.114));\n"
    "  vec3 tone = mix(u_g2.rgb, u_g3.rgb, smoothstep(0.2, 0.8, lg));\n"   // (the luminance's colour ramp)
    "  e = clamp(e * tone, 0.0, 1.0);\n"
    "#ifdef DEPTH_OUT\n"
    "  if (u_g5.x > 0.0 && texture(u_depth, vec2(uv.x, 1.0 - uv.y)).r < 0.99995) {\n"   // (a body: its own colours, lifted, a share of the toning)
    "    vec3 f = mix(vec3(lum), e0, u_g5.y) * u_g5.z;\n"
    "    f = (f - 0.5) * (1.0 + (u_g0.y - 1.0) * 0.4) + 0.5;\n"
    "    e = clamp(f * mix(vec3(1.0), tone, u_g5.w), 0.0, 1.0);\n"
    "  }\n"
    "#endif\n"
    "  vec2 vv = (v_uv - 0.5) * 2.0;\n"
    "  e *= 1.0 - u_g4.w * dot(vv, vv) * 0.35;\n"
    "  e = mix(clamp(e * u_g1.rgb, 0.0, 1.0), vec3(1.0), u_g0.z);\n"
    "  if (u_g6.x > 0.0) {\n"   // (a dither: two hashes of the pixel, triangular, so the gradients don't step)
    "    vec2 q = gl_FragCoord.xy;\n"
    "    float n = fract(sin(dot(q, vec2(12.9898, 78.233))) * 43758.5453) + fract(sin(dot(q, vec2(39.346, 11.135))) * 24634.6345) - 1.0;\n"
    "    e += n * u_g6.x / 255.0;\n"
    "  }\n"
    "  o = vec4(e, 1.0);\n"
    "#ifdef DEPTH_OUT\n"
    "  gl_FragDepth = texture(u_depth, vec2(v_uv.x, 1.0 - v_uv.y)).r;\n"
    "#endif\n"
    "}\n"
    "#endif\n";

static u32 level_size(u32 full, s32 k)   // L0 = a quarter of the frame (the bright pass), then halved rounding down (the game's 135, 67, 33, 16)
{
    u32 s = full / 4;
    for (s32 i = 0; i < k; i++) s /= 2;
    return s ? s : 1;
}

static PostGrade s_grade = { false, 1.0F, 1.0F, { 1.0F, 1.0F, 1.0F }, 0.0F, 1.0F, 0.0F, NULL, NULL };
void postfx_set_grade(const PostGrade *g)
{
    if (g) s_grade = *g;
    else s_grade = (PostGrade){ false, 1.0F, 1.0F, { 1.0F, 1.0F, 1.0F }, 0.0F, 1.0F, 0.0F, NULL, NULL };
}
bool postfx_grade_on(void) { return s_grade.on; }

static PostGradeX s_gx = POSTGRADE_X_IDENTITY;
void postfx_set_grade_x(const PostGradeX *g)
{
    if (g) s_gx = *g;
    else s_gx = (PostGradeX)POSTGRADE_X_IDENTITY;
}

static f32 s_ms;

// ============================================================================ gl ============================================================
typedef struct Tg { GLuint fbo, tex; u32 w, h; } Tg;

static struct {
    bool ready, failed;
    GLuint pe, pd, ps, pc, vao;
    Tg scene, b[5], sum;
} G;

static void tg_make(Tg *t, u32 w, u32 h, GLenum ifmt, GLenum fmt, GLenum type)
{
    if (t->tex && t->w == w && t->h == h) return;
    if (!t->tex) glGenTextures(1, &t->tex), glGenFramebuffers(1, &t->fbo);
    t->w = w, t->h = h;
    glBindTexture(GL_TEXTURE_2D, t->tex);
    glTexImage2D(GL_TEXTURE_2D, 0, (GLint)ifmt, (GLsizei)w, (GLsizei)h, 0, fmt, type, NULL);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindFramebuffer(GL_FRAMEBUFFER, t->fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t->tex, 0);
}

static GLuint gl_prog(const char *fs, const char *name)
{
    size_t n = strlen(kVS) + strlen(fs) + 1;
    char *src = malloc(n);
    snprintf(src, n, "%s%s", kVS, fs);
    GLuint p = gfx_gl_program(src, name);
    free(src);
    return p;
}

static void gl_pass(const Tg *t, GLuint prog, u32 vw, u32 vh)
{
    glBindFramebuffer(GL_FRAMEBUFFER, t ? t->fbo : gfx_gl_screen_fbo);
    glViewport(0, 0, (GLsizei)(t ? t->w : vw), (GLsizei)(t ? t->h : vh));
    glUseProgram(prog);
}
static void gl_tex(GLuint prog, const char *name, s32 unit, GLuint t)
{
    glActiveTexture(GL_TEXTURE0 + (GLenum)unit);
    glBindTexture(GL_TEXTURE_2D, t);
    glUniform1i(glGetUniformLocation(prog, name), unit);
}
#define UL(p, n) glGetUniformLocation(p, n)

// ---- the HDR scene (gl): the meshes draw into an RGBA16F target with its own depth (gfx_gl_screen_fbo points at it between begin and end) ----
static struct {
    GLuint fbo, tex, dep, real;
    u32 w, h;
    bool active;
} Hd;

static bool hdr_wanted(void)
{
    const char *e = SDL_getenv("SM_HDR");
    return e && *e ? atoi(e) != 0 : true;
}

static bool gl_hdr_begin(u32 w, u32 h)
{
    if (!Hd.fbo) glGenFramebuffers(1, &Hd.fbo), glGenTextures(1, &Hd.tex), glGenRenderbuffers(1, &Hd.dep);
    if (Hd.w != w || Hd.h != h) {
        glBindTexture(GL_TEXTURE_2D, Hd.tex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16F, (GLsizei)w, (GLsizei)h, 0, GL_RGBA, GL_HALF_FLOAT, NULL);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glBindRenderbuffer(GL_RENDERBUFFER, Hd.dep);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, (GLsizei)w, (GLsizei)h);
        glBindFramebuffer(GL_FRAMEBUFFER, Hd.fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, Hd.tex, 0);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, Hd.dep);
        Hd.w = w, Hd.h = h;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, Hd.fbo);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        glBindFramebuffer(GL_FRAMEBUFFER, gfx_gl_screen_fbo);
        return false;
    }
    // what the frame holds so far (the clear colour, anything drawn before), into the float target; its depth starts empty
    glBindFramebuffer(GL_READ_FRAMEBUFFER, gfx_gl_screen_fbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, Hd.fbo);
    glBlitFramebuffer(0, 0, (GLint)w, (GLint)h, 0, 0, (GLint)w, (GLint)h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    glBindFramebuffer(GL_FRAMEBUFFER, Hd.fbo);
    glDisable(GL_SCISSOR_TEST);
    glDepthMask(GL_TRUE);
    glClearDepth(1.0), glClearStencil(0);   // (glClearDepth: GL 1.0, linked directly everywhere; glClearDepthf is GL 4.1 / ES)
    glClear(GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    Hd.real = gfx_gl_screen_fbo, gfx_gl_screen_fbo = Hd.fbo, Hd.active = true;
    return true;
}

#ifdef SM_GPU
static bool gpu_hdr(void);
#endif
bool postfx_hdr_active(void)
{
#ifdef SM_GPU
    if (!gfx_backend_is_gl()) return gpu_hdr();
#endif
    return Hd.active;
}

static void gl_draw(void)
{
    glBindVertexArray(G.vao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
}

static void gl_bloom(u32 w, u32 h, const Params *P)
{
    if (!G.ready) {
        if (G.failed) {
            if (Hd.active) gfx_gl_screen_fbo = Hd.real, Hd.active = false;
            return;
        }
        G.pe = gl_prog(kExtractFS, "bloom extract"), G.pd = gl_prog(kDownFS, "bloom down"), G.ps = gl_prog(kSumFS, "bloom sum");
        G.pc = gl_prog(kCompFS, "bloom composite");
        if (!G.pe || !G.pd || !G.ps || !G.pc) {
            G.failed = true;
            if (Hd.active) gfx_gl_screen_fbo = Hd.real, Hd.active = false;
            return;
        }
        glGenVertexArrays(1, &G.vao);
        G.ready = true;
    }
    const bool hdr = Hd.active;
    if (!hdr) tg_make(&G.scene, w, h, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE);
    for (s32 k = 0; k < 5; k++) tg_make(&G.b[k], level_size(w, k), level_size(h, k), GL_RGBA16F, GL_RGBA, GL_HALF_FLOAT);
    tg_make(&G.sum, G.b[0].w, G.b[0].h, GL_RGBA16F, GL_RGBA, GL_HALF_FLOAT);
    glDisable(GL_DEPTH_TEST), glDisable(GL_BLEND), glDisable(GL_CULL_FACE), glDisable(GL_SCISSOR_TEST);
    // the scene: a copy of the frame so far
    const GLuint scene_tex = hdr ? Hd.tex : G.scene.tex;
    if (hdr) {
        // the float target is the scene itself; the real framebuffer takes the composite, then the depth for the effects drawn next
        gfx_gl_screen_fbo = Hd.real;
    } else {
        glBindFramebuffer(GL_READ_FRAMEBUFFER, gfx_gl_screen_fbo);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, G.scene.fbo);
        glBlitFramebuffer(0, 0, (GLint)w, (GLint)h, 0, 0, (GLint)w, (GLint)h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    }
    // bright pass (a quarter), the four reductions
    gl_pass(&G.b[0], G.pe, 0, 0);
    gl_tex(G.pe, "u_src", 0, scene_tex);
    glUniform1f(UL(G.pe, "u_thresh"), P->thresh), glUniform1f(UL(G.pe, "u_gain"), P->gain), glUniform1f(UL(G.pe, "u_ceil"), P->ceil);
    gl_draw();
    for (s32 k = 1; k < 5; k++) {
        gl_pass(&G.b[k], G.pd, 0, 0);
        gl_tex(G.pd, "u_src", 0, G.b[k - 1].tex);
        glUniform2f(UL(G.pd, "u_texel"), 1.0F / (f32)G.b[k].w, 1.0F / (f32)G.b[k].h);
        gl_draw();
    }
    // the weighted sum at the bright pass's size
    gl_pass(&G.sum, G.ps, 0, 0);
    gl_tex(G.ps, "u_l1", 0, G.b[1].tex), gl_tex(G.ps, "u_l2", 1, G.b[2].tex), gl_tex(G.ps, "u_l3", 2, G.b[3].tex), gl_tex(G.ps, "u_l4", 3, G.b[4].tex);
    glUniform4f(UL(G.ps, "u_w"), P->w[0], P->w[1], P->w[2], P->w[3]);
    gl_draw();
    // composite into the frame
    gl_pass(NULL, G.pc, w, h);
    gl_tex(G.pc, "u_scene", 0, scene_tex), gl_tex(G.pc, "u_bloom", 1, G.sum.tex);
    glUniform1f(UL(G.pc, "u_k"), P->k * s_grade.bloom);
    glUniform4f(UL(G.pc, "u_g0"), s_grade.sat, s_grade.contrast, s_grade.flash, 0.0F);
    glUniform4f(UL(G.pc, "u_g1"), s_grade.tint[0], s_grade.tint[1], s_grade.tint[2], 0.0F);
    glUniform4f(UL(G.pc, "u_g2"), s_gx.shadow[0], s_gx.shadow[1], s_gx.shadow[2], s_gx.sharpen);
    glUniform4f(UL(G.pc, "u_g3"), s_gx.light[0], s_gx.light[1], s_gx.light[2], s_gx.split);
    glUniform4f(UL(G.pc, "u_g4"), s_gx.roll, s_gx.aspect, s_gx.zoom, s_gx.vignette);
    glUniform4f(UL(G.pc, "u_g5"), s_gx.fighters, s_gx.fsat, s_gx.fgain, s_gx.ftone), glUniform4f(UL(G.pc, "u_g6"), s_gx.dither, 0.0F, 0.0F, 0.0F);
    gl_draw();
    if (hdr) {
        Hd.active = false;
        glBindFramebuffer(GL_READ_FRAMEBUFFER, Hd.fbo);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, gfx_gl_screen_fbo);
        glBlitFramebuffer(0, 0, (GLint)w, (GLint)h, 0, 0, (GLint)w, (GLint)h, GL_DEPTH_BUFFER_BIT, GL_NEAREST);
        glBindFramebuffer(GL_FRAMEBUFFER, gfx_gl_screen_fbo);
    }
}

// ============================================================================ gpu ===========================================================
#ifdef SM_GPU
static struct {
    bool ready, failed;
    CgProg pe, pd, ps, pc;
    GfxTarget *b[5], *sum;
    u32 bw[5], bh[5], w, h;
    bool in_scene, hdr;
    bool started, waiting_logged;
    GfxShaderJob *job[4];
    u64 t0;
} Q;
static bool s_sync;   // postfx_set_sync

// The bloom's four programs and five pipelines, built on the shader workers (gfx_shader_compile_async, gfx_pipeline_get): never in a
// frame. They used to compile here at the match's first frame (520 ms on a Mac with a cold Metal cache, part of the PC's 4.1 s first
// frame); postfx_prewarm starts them at the app's start, so they are long ready by then. Until they are, gpu_begin says no and the
// scene is drawn straight to the screen without the bloom and the grade (the path a failed build takes): a frame or two of a flatter
// picture rather than a frozen one. False: not ready (yet, or failed).
static bool q_init(void)
{
    if (Q.ready) return true;
    if (Q.failed) return false;
    GfxDevice *dev = cg_dev();
    if (!dev || !cg_init()) return false;
    if (!Q.started) {
        Q.started = true;
        Q.t0 = SDL_GetTicksNS();
        const char *fs[4] = { kExtractFS, kDownFS, kSumFS, kCompFS };
        // (cg_compile's defines: SM_RT_FLIP for the passes into a sampled target, and gpu2d_compile_defs's SM_GL_CLIP)
        const char *defs[4] = { "#define SM_GL_CLIP 1\n#define SM_RT_FLIP 1\n#define SRC_NATURAL 1\n", "#define SM_GL_CLIP 1\n#define SM_RT_FLIP 1\n",
                                "#define SM_GL_CLIP 1\n#define SM_RT_FLIP 1\n", "#define SM_GL_CLIP 1\n#define SRC_NATURAL 1\n#define DEPTH_OUT 1\n" };
        const char *what[4] = { "bloom extract", "bloom down", "bloom sum", "bloom composite" };
        for (s32 i = 0; i < 4; i++) {
            const size_t n = strlen(kVS) + strlen(fs[i]) + 1;
            char *src = malloc(n);
            snprintf(src, n, "%s%s", kVS, fs[i]);
            GfxShaderDesc d = { src, defs[i], what[i], GFX_OPT_DEFAULT };
            Q.job[i] = gfx_shader_compile_async(gfx_gpu_device(dev), &d);   // (the desc's strings are copied)
            free(src);
        }
    }
    CgProg *pr[4] = { &Q.pe, &Q.pd, &Q.ps, &Q.pc };
    bool pending;
    do {   // (a screenshot run, postfx_set_sync: waited for here, so its pictures are the same whatever the workers' speed)
        pending = false;
        for (s32 i = 0; i < 4; i++) {
            if (!Q.job[i]) continue;
            GfxProgram *out = NULL;
            const int r = gfx_shader_job_poll(Q.job[i], &out);
            if (r == 0) {
                pending = true;
                continue;
            }
            Q.job[i] = NULL;
            if (r > 0) memset(pr[i], 0, sizeof *pr[i]), pr[i]->p = out;
        }
        if (pending && s_sync) SDL_DelayNS(200000);
    } while (pending && s_sync);
    if (pending) return false;
    for (s32 i = 0; i < 4; i++) Q.failed |= !pr[i]->p;
    if (Q.failed) {
        for (s32 i = 0; i < 4; i++) cg_destroy(pr[i]);
        SDL_Log("postfx: the bloom's programs failed to build: the scene is drawn without the bloom");
        return false;
    }
    // the pipelines, on the workers too (gfx_pipeline_get: NULL until built)
    const SDL_GPUTextureFormat none = SDL_GPU_TEXTUREFORMAT_INVALID, f16 = cg_fmt(GFX_FMT_RGBA16F);
    bool have = true;
    for (s32 i = 0; i < 3; i++) have &= cg_pipeline(pr[i], CG_OPAQUE, f16, none, s_sync) != NULL;
    have &= cg_pipeline(&Q.pc, CG_DEPTH_ALWAYS, gfx_gpu_screen_format(dev), gfx_gpu_depth_format(), s_sync) != NULL;
    if (!have) {
        if (!Q.waiting_logged) Q.waiting_logged = true, SDL_Log("postfx: the bloom's programs are building on the shader workers: a scene drawn before they're ready has no bloom");
        return false;
    }
    Q.ready = true;
    SDL_Log("postfx: the bloom's programs ready (%.0f ms on the shader workers)", (double)(SDL_GetTicksNS() - Q.t0) * 1e-6);
    return true;
}

void postfx_set_sync(bool on) { s_sync = on; }

void postfx_prewarm(void)
{
    if (!gfx_backend_is_gl()) (void)q_init();
}

static bool q_targets(u32 w, u32 h)
{
    GfxDevice *dev = cg_dev();
    if (Q.b[0] && Q.w == w && Q.h == h) return true;
    for (s32 k = 0; k < 5; k++)
        if (Q.b[k]) gfx_target_destroy(dev, Q.b[k]), Q.b[k] = NULL;
    if (Q.sum) gfx_target_destroy(dev, Q.sum), Q.sum = NULL;
    bool ok = true;
    for (s32 k = 0; k < 5; k++) {
        Q.bw[k] = level_size(w, k), Q.bh[k] = level_size(h, k);
        Q.b[k] = gfx_target_create(dev, Q.bw[k], Q.bh[k], GFX_FMT_RGBA16F, false);
        ok &= Q.b[k] != NULL;
    }
    Q.sum = gfx_target_create(dev, Q.bw[0], Q.bh[0], GFX_FMT_RGBA16F, false);
    ok &= Q.sum != NULL;
    Q.w = w, Q.h = h;
    return ok;
}

static SDL_GPUTexture *q_tex(GfxTarget *t) { return gfx_gpu_target_texture(t); }

static bool q_pass(GfxTarget *t)
{
    GfxPassDesc pd = { 0 };
    pd.target = t, pd.color_load = GFX_LOAD_DONT_CARE, pd.no_depth = true;
    return gfx_pass_begin(cg_dev(), &pd);
}

static void q_fs(const CgProg *p, SDL_GPUTextureFormat color, const Gpu2DBlocks *u, const CgTex *t, int nt)
{
    cg_draw(p, cg_pipeline(p, CG_OPAQUE, color, SDL_GPU_TEXTUREFORMAT_INVALID, false), u, t, nt, NULL, 3);
}

static bool gpu_hdr(void) { return Q.in_scene && Q.hdr; }

// The MLG final blow's rim lights (postfx_set_grade): the fighters' edges lit red from the left and green from the right by the view-space normal,
// added over the graded picture; the fighters' mask and normals from two position captures (nightcutout.c's way: the fighters-only pass's eye
// positions against the stage alone's). Its own program: premultiplied, alpha 0 = additive.
static const char *const kRimFS =
    "#ifdef FRAGMENT\n"
    "in vec2 v_uv;\n"
    "uniform sampler2D u_fpos, u_spos;\n"
    "uniform vec4 u_rim;\n"   // texel xy, strength
    "layout(location = 0) out vec4 o;\n"
    "float RM(vec2 t) {\n"
    "  if (t.x < 0.0 || t.x > 1.0 || t.y < 0.0 || t.y > 1.0) return 0.0;\n"
    "  vec4 f = texture(u_fpos, t), g = texture(u_spos, t);\n"
    "  return f.a > 0.5 && f.z < -0.5 && (g.a < 0.5 || g.z >= -0.5 || f.z > g.z + 0.0015 * abs(g.z) + 0.02) ? 1.0 : 0.0;\n"
    "}\n"
    "void main() {\n"
    "  vec2 T = v_uv;\n"
    "  o = vec4(0.0);\n"
    "  if (RM(T) < 0.5) return;\n"
    "  float z0 = texture(u_fpos, T).z;\n"
    "  vec2 e = vec2(0.0);\n"   // toward the outside: the sum of the offsets that leave the body (the mask's end, or a depth jump to something farther)
    "  float best = 9.0;\n"
    "  for (int k = 0; k < 8; k++) {\n"
    "    float a = 0.7853982 * float(k);\n"
    "    vec2 dir = vec2(cos(a), sin(a));\n"
    "    for (int r = 1; r <= 8; r++) {\n"
    "      vec2 o2 = dir * float(r);\n"
    "      vec2 t = T + o2 * u_rim.xy;\n"
    "      float m = RM(t);\n"
    "      float far = m > 0.5 ? step(0.06 * abs(z0) + 0.05, z0 - texture(u_fpos, t).z) * step(0.0, 1.0) : 1.0;\n"
    "      if (far > 0.5) { e += o2 / float(r) / float(r); best = min(best, float(r)); break; }\n"
    "    }\n"
    "  }\n"
    "  if (best > 8.0) return;\n"
    "  float w = pow(1.0 - (best - 1.0) / 8.0, 2.0);\n"
    "  float sx = clamp(e.x / (abs(e.x) + abs(e.y) * 0.5 + 1e-4), -1.0, 1.0);\n"
    "  vec3 rim = vec3(1.0, 0.12, 0.10) * smoothstep(0.1, 0.6, -sx) + vec3(0.10, 1.0, 0.25) * smoothstep(0.1, 0.6, sx);\n"
    "  o = vec4(rim * w * u_rim.z * 2.6, 0.0);\n"
    "}\n"
    "#endif\n";
static struct { bool tried, ready; CgProg p; GfxShaderJob *job; } R;

static void rim_draw(void)
{
    if (!(s_grade.rim > 0.0F && s_grade.fpos && s_grade.spos)) return;
    if (!R.ready) {   // (built on a shader worker the first time it's asked: the rim isn't drawn until then, never a frame's compile)
        if (!R.tried) {
            R.tried = true;
            const size_t n = strlen(kVS) + strlen(kRimFS) + 1;
            char *src = malloc(n);
            snprintf(src, n, "%s%s", kVS, kRimFS);
            GfxShaderDesc d = { src, "#define SM_GL_CLIP 1\n", "mlg rim", GFX_OPT_DEFAULT };
            R.job = cg_dev() && cg_init() ? gfx_shader_compile_async(gfx_gpu_device(cg_dev()), &d) : NULL;
            free(src);
        }
        GfxProgram *out = NULL;
        int r = R.job ? gfx_shader_job_poll(R.job, &out) : -1;
        while (r == 0 && s_sync) SDL_DelayNS(200000), r = gfx_shader_job_poll(R.job, &out);
        if (r == 0) return;
        R.job = NULL;
        if (!out) return;
        memset(&R.p, 0, sizeof R.p), R.p.p = out;
        R.ready = true;
    }
    SDL_GPUTextureFormat cf, df;
    if (!gfx_gpu_pass_formats(cg_dev(), &cf, &df)) return;
    Gpu2DBlocks u;
    gpu2d_blocks_init(&u);
    const f32 rt[4] = { 1.0F / 1280.0F, 1.0F / 720.0F, s_grade.rim, 0.0F };
    cg_set(&u, &R.p, "u_rim", rt, 16);
    CgTex t[2] = { { "u_fpos", (SDL_GPUTexture *)s_grade.fpos, false, false }, { "u_spos", (SDL_GPUTexture *)s_grade.spos, false, false } };
    cg_draw(&R.p, cg_pipeline(&R.p, CG_PREMUL, cf, df, false), &u, t, 2, NULL, 3);
}

static bool gpu_begin(u32 w, u32 h, f32 r, f32 g, f32 b)
{
    if (!q_init()) return false;
    cg_canvas_hdr(hdr_wanted());   // the scene in RGBA16F: colour above 1 survives to the bright pass
    if (!cg_frame_begin(w, h)) {   // (a failed begin leaves the screen's pass open)
        cg_canvas_hdr(false);
        return false;
    }
    if (!cg_canvas_pass(true, r, g, b)) {
        cg_frame_end(false);
        cg_canvas_hdr(false);
        return false;
    }
    Q.in_scene = true, Q.hdr = cg_canvas_is_hdr();
    return true;
}

static void gpu_bloom(u32 w, u32 h, const Params *P)
{
    GfxDevice *dev = cg_dev();
    const SDL_GPUTextureFormat f16 = cg_fmt(GFX_FMT_RGBA16F);
    cg_pass_end();   // the scene's pass over the canvas
    const bool ok = q_targets(w, h);
    if (ok) {
        // bright pass (a quarter): the canvas is natural-orientation, the targets are drawn flipped (GL's layout)
        Gpu2DBlocks u;
        gpu2d_blocks_init(&u);
        cg_set(&u, &Q.pe, "u_thresh", &P->thresh, 4), cg_set(&u, &Q.pe, "u_gain", &P->gain, 4), cg_set(&u, &Q.pe, "u_ceil", &P->ceil, 4);
        CgTex t0 = { "u_src", q_tex(cg_canvas()), true, false };
        if (q_pass(Q.b[0])) q_fs(&Q.pe, f16, &u, &t0, 1), gfx_pass_end(dev);
        for (s32 k = 1; k < 5; k++) {
            Gpu2DBlocks d;
            gpu2d_blocks_init(&d);
            const f32 tx[2] = { 1.0F / (f32)Q.bw[k], 1.0F / (f32)Q.bh[k] };
            cg_set(&d, &Q.pd, "u_texel", tx, 8);
            CgTex t = { "u_src", q_tex(Q.b[k - 1]), true, false };
            if (q_pass(Q.b[k])) q_fs(&Q.pd, f16, &d, &t, 1), gfx_pass_end(dev);
        }
        Gpu2DBlocks d;
        gpu2d_blocks_init(&d);
        cg_set(&d, &Q.ps, "u_w", P->w, 16);
        CgTex t[4] = { { "u_l1", q_tex(Q.b[1]), true, false }, { "u_l2", q_tex(Q.b[2]), true, false }, { "u_l3", q_tex(Q.b[3]), true, false },
                       { "u_l4", q_tex(Q.b[4]), true, false } };
        if (q_pass(Q.sum)) q_fs(&Q.ps, f16, &d, t, 4), gfx_pass_end(dev);
    }
    // the screen's pass again (with depth, for the effects drawn next) and the composite
    cg_frame_end(false);
    cg_canvas_hdr(false), Q.hdr = false;
    cg_pass_end();
    GfxPassDesc pd = { 0 };
    pd.depth_load = GFX_LOAD_CLEAR, pd.clear_depth = 1.0F, pd.keep_depth = true;
    gfx_pass_begin(dev, &pd);
    SDL_GPUTextureFormat cf, df;
    if (!gfx_gpu_pass_formats(dev, &cf, &df)) return;
    Gpu2DBlocks u;
    gpu2d_blocks_init(&u);
    const f32 k = ok ? P->k * s_grade.bloom : 0.0F;
    cg_set(&u, &Q.pc, "u_k", &k, 4);
    const f32 g0[4] = { s_grade.sat, s_grade.contrast, s_grade.flash, 0.0F }, g1[4] = { s_grade.tint[0], s_grade.tint[1], s_grade.tint[2], 0.0F };
    cg_set(&u, &Q.pc, "u_g0", g0, 16), cg_set(&u, &Q.pc, "u_g1", g1, 16);
    const f32 g2[4] = { s_gx.shadow[0], s_gx.shadow[1], s_gx.shadow[2], s_gx.sharpen }, g3[4] = { s_gx.light[0], s_gx.light[1], s_gx.light[2], s_gx.split };
    const f32 g4[4] = { s_gx.roll, s_gx.aspect, s_gx.zoom, s_gx.vignette };
    cg_set(&u, &Q.pc, "u_g2", g2, 16), cg_set(&u, &Q.pc, "u_g3", g3, 16), cg_set(&u, &Q.pc, "u_g4", g4, 16);
    const f32 g5[4] = { s_gx.fighters, s_gx.fsat, s_gx.fgain, s_gx.ftone }, g6[4] = { s_gx.dither, 0.0F, 0.0F, 0.0F };
    cg_set(&u, &Q.pc, "u_g5", g5, 16), cg_set(&u, &Q.pc, "u_g6", g6, 16);
    CgTex t[3] = { { "u_scene", q_tex(cg_canvas()), false, false }, { "u_bloom", ok ? q_tex(Q.sum) : q_tex(cg_canvas()), true, false },
                   { "u_depth", gfx_gpu_target_depth(cg_canvas()), false, false } };
    // the scene's depth goes with the picture: the effects drawn next are occluded by the stage as on the gl backend
    cg_draw(&Q.pc, cg_pipeline(&Q.pc, CG_DEPTH_ALWAYS, cf, df, false), &u, t, 3, NULL, 3);
    rim_draw();
}
#else
// main.c calls these unconditionally; without SM_GPU the bloom's shader workers do not exist.
void postfx_set_sync(bool on) { (void)on; }
void postfx_prewarm(void) { }
#endif

// ============================================================================ the API =======================================================
bool postfx_scene_begin(u32 w, u32 h, f32 r, f32 g, f32 b)
{
#ifdef SM_GPU
    if (!gfx_backend_is_gl()) return gpu_begin(w, h, r, g, b);
#endif
    (void)r, (void)g, (void)b;
    if (hdr_wanted() && !Hd.active) gl_hdr_begin(w, h);
    return true;
}

void postfx_scene_end(u32 w, u32 h)
{
    const u64 t0 = SDL_GetTicksNS();
    const Params P = params();
#ifdef SM_GPU
    if (!gfx_backend_is_gl()) {
        if (Q.in_scene) Q.in_scene = false, gpu_bloom(w, h, &P);
        s_ms = s_ms * 0.9F + (f32)(SDL_GetTicksNS() - t0) / 1e6F * 0.1F;
        return;
    }
#endif
    gl_bloom(w, h, &P);
    s_ms = s_ms * 0.9F + (f32)(SDL_GetTicksNS() - t0) / 1e6F * 0.1F;
}
