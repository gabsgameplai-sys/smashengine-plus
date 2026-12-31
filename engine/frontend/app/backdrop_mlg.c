// backdrop_mlg.c — the MLG theme's background (backdrop.h "mlg:rain"; theme.toml `background = "mlg"`): a saturated rainbow
// that spirals slowly round a drifting centre, with the theme's pictures raining over it (data_night/themes/mlg/media/img, which
// tools/themes/mlg_import.py fills from the player's own files; nothing of them is in the repo).
//
// The gradient is one fragment shader over the viewport (SDL_GPU): a hue that turns with the angle round the centre (a whole
// number of turns, so the angle's seam is invisible), curled by a log-spiral term in the radius and a slow wave, then run
// through a cosine palette (smooth, no flat steps) with a sub-level dither against banding. Its cost is a few trig calls a pixel.
//
// The rain is a pure function of time (no state, no clock, no rand): three depth layers, the far one smaller, slower and a
// little dimmer; a layer's drops sit in evenly spread slots across the width, each slot falling on its own phase, so nothing
// clumps; the picture a slot shows in a cycle comes from a fixed Latin pattern (picture = perm[(a * slot + b * cycle) mod M]),
// which keeps two neighbouring slots, in any cycles that can be on screen together, and one slot's consecutive drops from
// showing the same picture. Each drop tumbles at its own rate (some flip as they turn) and some sway. The frog is a sheet
// (frog_sheet.png, frog_sheet.txt "cols rows frames fps") played at its rate. The hit marker is never among them.
//
// Missing media: the gradient alone, one log line. Without SDL_GPU (the GL backend): a flat dark ground.
// Presentation only: render thread, a render pass open.
#include "backdrop.h"
#include "backdrop_mlg.h"
#include "backdrop_pics.h"

#include <SDL3/SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NLAYER 3

static MlgSky s_sky;      // the sky camera (backdrop_mlg_set_sky)
static bool s_sky_on;
void backdrop_mlg_set_sky(const MlgSky *sky)
{
    s_sky_on = sky != NULL;
    if (sky) s_sky = *sky;
}
#define SKY_T0 0.57735027F   // tan(30 degrees): the flat backdrop's lens

struct Backdrop {
    BdPics pics;
    s32 perm[NLAYER][BDP_MAX];   // each layer's own order of the pictures
    s32 la, lb;                  // the Latin pattern's steps
    MeshImage *white;
    f64 t;
    BdShader *sh;
};

// --- the gradient -----------------------------------------------------------------------------------------------------------

static const char kGlsl[] =
    BDP_GLSL_VERTEX
    "#ifdef FRAGMENT\n"
    "uniform vec4 u_p;\n"   // time, aspect, width, height
    "uniform vec4 u_c;\n"   // the sky camera: yaw, pitch, roll, tan(fov / 2) (u_d.x = 0: none, the flat backdrop)
    "uniform vec4 u_d;\n"   // mode, the exposure's yaw span, its sample count, 0
    "in vec2 v_p;\n"
    "out vec4 o_col;\n"
    "vec3 rainbow(vec2 p, float t) {\n"
    "  vec2 c = vec2(0.34 * sin(t * 0.21) + 0.12 * sin(t * 0.53 + 1.0), 0.24 * cos(t * 0.17) + 0.08 * cos(t * 0.41));\n"
    "  vec2 d = p - c;\n"
    "  float r = length(d);\n"
    "  float a = atan(d.y, d.x) * 0.15915494;\n"                       // turns, -0.5 .. 0.5
    "  float arms = 3.0;\n"                                             // a whole number: the seam of atan is invisible
    "  float curl = 0.55 * log(r + 0.12) + 0.06 * sin(r * 7.0 - t * 0.9);\n"
    "  float h = arms * a + curl * 2.2 + t * 0.065 + 0.35 * sin(arms * a * 6.2831853 + r * 3.0 + t * 0.4) * 0.12;\n"
    "  vec3 col = 0.5 + 0.5 * cos(6.2831853 * (h + vec3(0.0, 0.3333333, 0.6666667)));\n"
    "  return pow(col, vec3(0.8));\n"                                  // a little hotter than the plain palette
    "}\n"
    // the flat backdrop's plane (the spiral's) a camera ray lands on: the sky seen from the camera, the front at the plane's origin; the
    // gnomonic map out to one radian from the front (where it is the flat picture at the reference lens), a straight continuation beyond
    "vec2 sky(vec2 v, float yaw, float asp) {\n"
    "  float T = u_c.w, T0 = 0.57735027;\n"
    "  float cr = cos(u_c.z), sr = sin(u_c.z);\n"
    "  vec2 q = vec2(v.x * asp * cr + v.y * sr, v.y * cr - v.x * asp * sr) * T;\n"
    "  float cy = cos(yaw), sy = sin(yaw), cp = cos(u_c.y), sp = sin(u_c.y);\n"
    "  vec3 f = vec3(cp * cy, sp, cp * sy);\n"
    "  vec3 rt = vec3(-sy, 0.0, cy);\n"
    "  vec3 up = cross(rt, f);\n"
    "  vec3 d = f + rt * q.x + up * q.y;\n"
    "  float l = length(d.yz);\n"
    "  float th = atan(l, d.x);\n"
    "  float rr = th < 1.0 ? tan(th) : 1.5574077 + (th - 1.0) * 3.4255188;\n"
    "  return l > 1e-6 ? vec2(d.z, d.y) * (rr / (l * T0)) : vec2(0.0);\n"
    "}\n"
    "void main() {\n"
    "  float t = u_p.x;\n"
    "  vec3 col;\n"
    "  if (u_d.x < 0.5) {\n"
    "    col = rainbow(vec2(v_p.x * u_p.y, v_p.y), t);\n"
    "  } else {\n"
    "    int n = int(u_d.z + 0.5);\n"
    "    vec3 acc = vec3(0.0);\n"
    "    for (int i = 0; i < 32; i++) {\n"
    "      if (i >= n) break;\n"
    "      float s = n > 1 ? float(i) / float(n - 1) - 0.5 : 0.0;\n"
    "      acc += rainbow(sky(v_p, u_c.x + s * u_d.y, u_p.y), t);\n"
    "    }\n"
    "    col = acc / float(n);\n"
    "  }\n"
    "  float n2 = fract(sin(dot(gl_FragCoord.xy, vec2(12.9898, 78.233))) * 43758.5453);\n"
    "  col += (n2 - 0.5) / 255.0;\n"                                    // dither: the ramps stay smooth in 8 bits
    "  o_col = vec4(clamp(col, 0.0, 1.0), 1.0);\n"
    "}\n"
    "#endif\n";

// --- the schedule (pure) -----------------------------------------------------------------------------------------------------

// Per layer, far to near: drops, the longest side of a picture (screen heights), seconds to cross the screen, brightness.
static const struct { s32 n; f32 size, fall, dim; } kLayer[NLAYER] = {
    { 14, 0.125F, 13.0F, 0.62F },
    { 10, 0.190F, 9.0F, 0.80F },
    { 7, 0.290F, 6.5F, 1.00F },
};

static void mlg_step(Backdrop *b, f64 t) { b->t = t; }

static void rain(Backdrop *b, f32 aspect)
{
    const s32 m = b->pics.n;
    if (m <= 0) return;
    for (s32 L = 0; L < NLAYER; L++) {
        const s32 n = kLayer[L].n;
        for (s32 i = 0; i < n; i++) {
            const u64 sh = ((u64)L << 32) | (u64)i;
            // each slot falls on its own phase, spread by the golden ratio so no two sit at the same height
            const f64 u0 = b->t / (f64)kLayer[L].fall + (f64)fmodf((f32)i * 0.618034F + (f32)L * 0.29F, 1.0F);
            const s64 cyc = (s64)floor(u0);
            const f32 local = (f32)(u0 - (f64)cyc);
            const u64 h = bdp_mix64(sh * 0x9E3779B1ull + (u64)cyc * 0x1F123BB5ull + 77);
            const s32 k = b->perm[L][(s32)((((s64)b->la * i + (s64)b->lb * cyc) % m + m) % m)];
            const BdPic *pc = &b->pics.pic[k];
            const f32 half = kLayer[L].size * 0.5F;
            const f32 hw = pc->aspect >= 1.0F ? half : half * pc->aspect, hh = pc->aspect >= 1.0F ? half / pc->aspect : half;
            // x: the slot's span across the width, the drop inside it; y: from above the top to below the bottom
            const f32 span = 2.0F * aspect / (f32)n, x0 = -aspect + span * ((f32)i + 0.5F);
            const f32 sway = bdp_unit(h, 3) < 0.4F ? (0.02F + 0.05F * bdp_unit(h, 4)) * sinf((f32)b->t * (0.6F + bdp_unit(h, 5)) + 6.2831853F * bdp_unit(h, 6)) : 0.0F;
            const f32 x = x0 + (bdp_unit(h, 1) - 0.5F) * span * 0.55F + sway * aspect;
            const f32 y = (1.0F + 2.0F * hh) - local * (2.0F + 4.0F * hh);
            const f32 rate = (0.5F + 1.7F * bdp_unit(h, 7)) * (bdp_unit(h, 8) < 0.5F ? -1.0F : 1.0F);
            const f32 ang = 6.2831853F * bdp_unit(h, 9) + rate * (f32)(b->t - (f64)cyc * kLayer[L].fall);
            const f32 flip = bdp_unit(h, 10) < 0.35F ? cosf(0.9F * (f32)b->t * (0.5F + bdp_unit(h, 11)) + 6.2831853F * bdp_unit(h, 12)) : 1.0F;
            f32 uv[4];
            bdp_frame_uv(pc, b->t, bdp_unit(h, 13), uv);
            const f32 d = kLayer[L].dim, mul[4] = { d, d, d, 1.0F };
            Tri2dVert v[6];
            bdp_quad(v, x, y, hw, hh, ang, fabsf(flip) < 0.04F ? 0.04F : flip, aspect, uv, mul);
            tri2d_draw(pc->img, v, 6, TRI2D_ALPHA);
        }
    }
}

// With a sky camera: the same drops on a cylinder (radius 1) round the camera, `K` times as many of them as the flat sheet has across its
// width (the sheet shows about a sixth of the circle at the reference lens), each projected through the camera's turn; one sample of the
// exposure's sweep after another (the early ones fainter) smears them along it.
static void rain_sky(Backdrop *b, f32 aspect)
{
    const s32 m = b->pics.n;
    if (m <= 0) return;
    const f32 T = tanf(s_sky.fov_deg * 0.5F * 0.01745329F);
    const s32 ns = s_sky.span > 0.002F || s_sky.rise > 0.002F ? (s32)fminf(32.0F, fmaxf(2.0F, ceilf(fmaxf(s_sky.span, s_sky.rise) / 0.004F))) : 1;
    const f32 cr = cosf(s_sky.roll), sr = sinf(s_sky.roll);
    const f32 cp = cosf(s_sky.pitch), sp = sinf(s_sky.pitch);
    for (s32 L = 0; L < NLAYER; L++) {
        const s32 n = kLayer[L].n * 6;
        for (s32 i = 0; i < n; i++) {
            const u64 sh = ((u64)L << 32) | (u64)i;
            const f64 u0 = (f64)s_sky.rain_t / (f64)kLayer[L].fall + (f64)fmodf((f32)i * 0.618034F + (f32)L * 0.29F, 1.0F);
            const s64 cyc = (s64)floor(u0);
            const f32 local = (f32)(u0 - (f64)cyc);
            const u64 h = bdp_mix64(sh * 0x9E3779B1ull + (u64)cyc * 0x1F123BB5ull + 77);
            const s32 k = b->perm[L][(s32)((((s64)b->la * i + (s64)b->lb * cyc) % m + m) % m)];
            const BdPic *pc = &b->pics.pic[k];
            const f32 half = kLayer[L].size * 0.5F;
            const f32 hw = pc->aspect >= 1.0F ? half : half * pc->aspect, hh = pc->aspect >= 1.0F ? half / pc->aspect : half;
            const f32 az = 6.2831853F * ((f32)i + 0.5F + (bdp_unit(h, 1) - 0.5F) * 0.55F) / (f32)n + (f32)L * 0.37F;
            const f32 Y = SKY_T0 * ((1.0F + 2.0F * hh) - local * (2.0F + 4.0F * hh));
            const f32 rate = (0.5F + 1.7F * bdp_unit(h, 7)) * (bdp_unit(h, 8) < 0.5F ? -1.0F : 1.0F);
            const f32 ang = 6.2831853F * bdp_unit(h, 9) + rate * (f32)(b->t - (f64)cyc * kLayer[L].fall);
            const f32 flip = bdp_unit(h, 10) < 0.35F ? cosf(0.9F * (f32)b->t * (0.5F + bdp_unit(h, 11)) + 6.2831853F * bdp_unit(h, 12)) : 1.0F;
            f32 uv[4];
            bdp_frame_uv(pc, b->t, bdp_unit(h, 13), uv);
            for (s32 j = 0; j < ns; j++) {
                const f32 sj = ns > 1 ? (f32)j / (f32)(ns - 1) - 0.5F : 0.0F;
                const f32 yaw = s_sky.yaw + sj * s_sky.span, Yj = Y + sj * s_sky.rise;
                const f32 cy_ = cosf(yaw), sy_ = sinf(yaw);
                const Vec3 f = { cp * cy_, sp, cp * sy_ }, r = { -sy_, 0.0F, cy_ };
                const Vec3 u = { r.y * f.z - r.z * f.y, r.z * f.x - r.x * f.z, r.x * f.y - r.y * f.x };
                const Vec3 D = { cosf(az), Yj, sinf(az) };
                const f32 zc = D.x * f.x + D.y * f.y + D.z * f.z;
                if (zc < 0.2F) break;
                const f32 xc = D.x * r.x + D.y * r.y + D.z * r.z, yc = D.x * u.x + D.y * u.y + D.z * u.z;
                const f32 sx = (xc * cr - yc * sr) / (zc * T), sy = (yc * cr + xc * sr) / (zc * T);
                const f32 k2 = SKY_T0 / (zc * T);
                f32 sx2 = sx, sy2 = sy;
                if (s_sky.push > 0.0F) {   // blown away from the blast: the nearer, the harder
                    const f32 dx = sx - s_sky.blast_x, dy = sy - s_sky.blast_y, l = sqrtf(dx * dx + dy * dy) + 1e-3F;
                    const f32 f = s_sky.push * 1.6F * expf(-l * 0.8F) / (l + 0.2F);
                    sx2 = sx + dx / l * f, sy2 = sy + dy / l * f;
                }
                const f32 ext = fmaxf(hw, hh) * k2 * 1.5F;
                if (fabsf(sx2) > aspect + ext || fabsf(sy2) > 1.0F + ext) continue;
                const f32 d = kLayer[L].dim, mul[4] = { d, d, d, 1.0F / (f32)(j + 1) };
                Tri2dVert v[6];
                bdp_quad(v, sx2, sy2, hw * k2, hh * k2, ang + s_sky.roll, fabsf(flip) < 0.04F ? 0.04F : flip, aspect, uv, mul);
                tri2d_draw(pc->img, v, 6, TRI2D_ALPHA);
            }
        }
    }
}

// --- the backdrop ------------------------------------------------------------------------------------------------------------

static Backdrop *mlg_create(char *err, size_t errlen)
{
    Backdrop *b = calloc(1, sizeof *b);
    if (!b) {
        snprintf(err, errlen, "out of memory");
        return NULL;
    }
    bdp_load(&b->pics, "mlg", "mlg", true);
    bdp_pattern(b->pics.n, &b->la, &b->lb);
    for (s32 L = 0; L < NLAYER; L++) bdp_shuffle(b->perm[L], b->pics.n, 0x4D4C4742ull + (u64)L * 7919);   // ("MLGB": a constant seed)
    RmImage im = { 1, 1, (u8[4]){ 255, 255, 255, 255 } };
    b->white = mesh_image_upload(&im, false, false);
    b->sh = bdp_shader_create(kGlsl, "backdrop mlg");
#ifdef SM_GPU
    if (!b->sh) SDL_Log("mlg backdrop: no gradient shader (the GL backend, or it didn't compile): a flat ground");
#endif
    return b;
}

static void mlg_draw(Backdrop *b, s32 x, s32 y, s32 w, s32 h, u8 mask, bool own_mask)
{
    (void)mask, (void)own_mask;
    if (w <= 0 || h <= 0) return;
    s32 old[4];
    mesh_viewport_get(old);
    mesh_viewport(x, y, w, h, false);
    const f32 aspect = (f32)w / (f32)h;
    if (bdp_shader_ready(b->sh)) {
        const f32 c4[4] = { s_sky.yaw, s_sky.pitch, s_sky.roll, tanf(s_sky.fov_deg * 0.5F * 0.01745329F) };
        const s32 ns = s_sky.span > 0.002F ? (s32)fminf(32.0F, fmaxf(2.0F, ceilf(s_sky.span / 0.004F))) : 1;
        const f32 d4[4] = { s_sky_on ? 1.0F : 0.0F, s_sky.span, (f32)ns, 0.0F };
        bdp_shader_draw_ex(b->sh, b->t, aspect, w, h, c4, d4);
    } else if (b->white) {   // no shader: a flat dark violet
        const f32 clip[4] = { -1, 1, 1, -1 }, uv[4] = { 0, 0, 1, 1 }, tint[4] = { 0.25F, 0.05F, 0.35F, 1.0F };
        mesh_image_draw(b->white, clip, uv, tint);
    }
    if (s_sky_on) rain_sky(b, aspect);
    else rain(b, aspect);
    mesh_viewport(old[0], old[1], old[2], old[3], false);
}

static void mlg_destroy(Backdrop *b)
{
    if (!b) return;
    bdp_free(&b->pics);
    if (b->white) mesh_image_destroy(b->white);
    bdp_shader_destroy(b->sh);
    free(b);
}

const BackdropDesc kBackdropMlgRain = {
    "mlg:rain", -1, "MLG rainbow and rain", mlg_create, mlg_step, mlg_draw, mlg_destroy,
};
