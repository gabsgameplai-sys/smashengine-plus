// nightsphere.cpp — the night victory screen's light sphere (nightsphere.h; FRONTEND §3.10 "Light sphere").
//
// The shot is a CPU deferred shade over GPU captures, the way nightpic.cpp builds its picture: the fighters of the pose (models_kf_sample) and the
// stage behind them (models_kf_stage_screen) are captured from the shot's camera as albedo, eye-space position and eye-space normal (mesh_set_capture:
// the lights taken out), the light sits at the framed pair's centre (models_kf_camera's ctr: nightpic's own midpoint of the two fighters' bodies), and
// each visible point is lit by it: albedo x intensity x N.L x falloff x a shadow test, zero ambient. The shadow is a depth cube map: the fighters drawn
// six times from the light (a 90 degree view down each axis, models_kf_camera_override, MESH_CAPTURE_DEPTH: the eye position, whose length is the
// radial distance to the light), read back to the CPU; a point's occlusion is one lookup (3x3 taps) of the face its direction from the light picks.
// Why a cube and not a screen-space raymarch: the camera's depth buffer knows nothing of what hides behind the fighters, so rays leaving the light
// toward the camera's far side would find no occluder; the renderer draws a depth-only fighter pass anyway (Ultimate's sun shadow, models.c), and
// the cube costs six small draws a shot. The stage is a receiver, not a caster (its own geometry isn't drawn from the light). Shafts (optional):
// the camera ray of each pixel of a quarter-size grid marched through the air, each step lit by the same lookup, then upsampled and added.
// The sphere is analytic (a ray-sphere test per pixel against the captured depth), with a soft halo. One image per pose, kept by nightpic.cpp.
extern "C" {
#include "nightsphere.h"
#include "mesh.h"
#include "sm_assets.h"
}

#include <SDL3/SDL.h>
#include <math.h>
#include <string.h>

#include <algorithm>
#include <vector>

namespace {

constexpr int CUBE_N = 384;

NightSphereCfg C = { 0.005F, 4.0F, { 1.0F, 0.93F, 0.78F }, 0.25F, true, 0.12F };
u32 g_version = 0;

struct Cap {
    std::vector<f32> a, p, n;   // albedo, eye position, eye normal (RGBA32F, rows bottom-up)
};
struct State {
    MeshTarget *t = nullptr, *tc = nullptr;
    Cap fi, st;
    std::vector<f32> cube[6];
    f32 face_view[6][16];
};
State G;

f32 clamp01(f32 v) { return v < 0.0F ? 0.0F : v > 1.0F ? 1.0F : v; }
f32 srgb(f32 v)
{
    v = clamp01(v);
    return v <= 0.0031308F ? v * 12.92F : 1.055F * powf(v, 1.0F / 2.4F) - 0.055F;
}
f32 hash2(u32 x, u32 y)
{
    u32 h = x * 374761393u + y * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return (f32)((h ^ (h >> 16)) & 0xFFFFFFu) / 16777216.0F;
}

struct V3 { f32 x, y, z; };
V3 operator+(V3 a, V3 b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
V3 operator-(V3 a, V3 b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
V3 operator*(V3 a, f32 k) { return { a.x * k, a.y * k, a.z * k }; }
f32 dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
f32 len(V3 a) { return sqrtf(dot(a, a)); }

// view (column-major, world -> eye, a rotation and a translation) and its inverse
V3 to_world(const f32 *vm, V3 e)
{
    const f32 d[3] = { e.x - vm[12], e.y - vm[13], e.z - vm[14] };
    return { vm[0] * d[0] + vm[1] * d[1] + vm[2] * d[2], vm[4] * d[0] + vm[5] * d[1] + vm[6] * d[2], vm[8] * d[0] + vm[9] * d[1] + vm[10] * d[2] };
}
V3 rot_to_world(const f32 *vm, V3 e) { return { vm[0] * e.x + vm[1] * e.y + vm[2] * e.z, vm[4] * e.x + vm[5] * e.y + vm[6] * e.z, vm[8] * e.x + vm[9] * e.y + vm[10] * e.z }; }
V3 rot_to_eye(const f32 *vm, V3 w) { return { vm[0] * w.x + vm[4] * w.y + vm[8] * w.z, vm[1] * w.x + vm[5] * w.y + vm[9] * w.z, vm[2] * w.x + vm[6] * w.y + vm[10] * w.z }; }

// one capture layer of a model draw into G.t, read to out
bool grab(Models *m, s32 mode, s32 src, u32 tick, s32 att, s32 vic, u32 t, u32 w, u32 h, std::vector<f32> &out)
{
    mesh_target_begin(G.t, 0.0F, 0.0F, 0.0F);
    mesh_set_capture(mode);
    const bool drew = models_kf_sample(m, src, tick, att, vic, t, w, h);
    mesh_set_capture(MESH_CAPTURE_OFF);
    mesh_target_end(G.t);
    out.resize((size_t)w * h * 4);
    return drew && mesh_target_read(G.t, out.data());
}

// the shadow cube: radial distance from the light per texel (a huge value: nothing there)
bool build_cube(Models *m, V3 L, s32 src, u32 tick, s32 att, s32 vic, u32 t)
{
    static const f32 kDir[6][3] = { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 } };
    static const f32 kUp[6][3] = { { 0, 1, 0 }, { 0, 1, 0 }, { 0, 0, 1 }, { 0, 0, -1 }, { 0, 1, 0 }, { 0, 1, 0 } };
    if (!G.tc) G.tc = mesh_target_create_float(CUBE_N, CUBE_N);
    if (!G.tc) return false;
    std::vector<f32> px((size_t)CUBE_N * CUBE_N * 4);
    bool ok = true;
    for (int f = 0; f < 6 && ok; f++) {
        mesh_mat_lookat(G.face_view[f], { L.x, L.y, L.z }, { L.x + kDir[f][0], L.y + kDir[f][1], L.z + kDir[f][2] }, { kUp[f][0], kUp[f][1], kUp[f][2] });
        models_kf_camera_override(G.face_view[f], 90.0F, 0.2F, 6000.0F);
        mesh_target_begin(G.tc, 0.0F, 0.0F, 0.0F);
        mesh_set_capture(MESH_CAPTURE_DEPTH);
        const bool drew = models_kf_sample(m, src, tick, att, vic, t, CUBE_N, CUBE_N);
        mesh_set_capture(MESH_CAPTURE_OFF);
        mesh_target_end(G.tc);
        ok = drew && mesh_target_read(G.tc, px.data());
        if (!ok) break;
        std::vector<f32> &c = G.cube[f];
        c.assign((size_t)CUBE_N * CUBE_N, 1e30F);
        for (size_t i = 0; i < (size_t)CUBE_N * CUBE_N; i++)
            if (px[i * 4 + 3] > 0.5F) c[i] = sqrtf(px[i * 4] * px[i * 4] + px[i * 4 + 1] * px[i * 4 + 1] + px[i * 4 + 2] * px[i * 4 + 2]);
    }
    models_kf_camera_override(nullptr, 0, 0, 0);
    return ok;
}

// the share of the light that reaches a point (0 hidden, 1 lit): the cube's face by the major axis of its direction from the light
f32 lit(V3 L, V3 P, bool pcf)
{
    const V3 d = P - L;
    const f32 r = len(d);
    if (r < 1e-3F) return 1.0F;
    const f32 ax = fabsf(d.x), ay = fabsf(d.y), az = fabsf(d.z);
    const int f = ax >= ay && ax >= az ? (d.x < 0) : ay >= az ? 2 + (d.y < 0) : 4 + (d.z < 0);
    const f32 *vm = G.face_view[f];
    const V3 e = { vm[0] * d.x + vm[4] * d.y + vm[8] * d.z, vm[1] * d.x + vm[5] * d.y + vm[9] * d.z, vm[2] * d.x + vm[6] * d.y + vm[10] * d.z };
    const f32 z = -e.z;
    if (z <= 1e-4F) return 1.0F;
    const f32 fx = (e.x / z * 0.5F + 0.5F) * CUBE_N - 0.5F, fy = (e.y / z * 0.5F + 0.5F) * CUBE_N - 0.5F;
    const f32 bias = r * (0.012F + 3.0F / (f32)CUBE_N);
    const std::vector<f32> &c = G.cube[f];
    const int x0 = (int)floorf(fx + 0.5F), y0 = (int)floorf(fy + 0.5F), R = pcf ? 1 : 0;
    f32 sum = 0.0F;
    int n = 0;
    for (int dy = -R; dy <= R; dy++)
        for (int dx = -R; dx <= R; dx++) {
            const int x = std::clamp(x0 + dx, 0, CUBE_N - 1), y = std::clamp(y0 + dy, 0, CUBE_N - 1);
            sum += c[(size_t)y * CUBE_N + (size_t)x] >= r - bias ? 1.0F : 0.0F, n++;
        }
    return sum / (f32)n;
}

}   // namespace

extern "C" NightSphereCfg *nightsphere_config(void) { return &C; }
extern "C" void nightsphere_defaults(NightSphereCfg *c) { *c = NightSphereCfg{ 0.005F, 4.0F, { 1.0F, 0.93F, 0.78F }, 0.25F, true, 0.12F }; }
extern "C" void nightsphere_touch(void) { g_version++; }
extern "C" u32 nightsphere_version(void) { return g_version; }

extern "C" void nightsphere_shutdown(void)
{
    mesh_target_destroy(G.t), mesh_target_destroy(G.tc);
    G.t = G.tc = nullptr;
}

extern "C" bool nightsphere_shot(Models *m, const FSession *s, s32 src, u32 tick, s32 att, s32 vic, u32 t, u32 W, u32 H, bool force_stage, u8 *rgba)
{
    const u64 t0 = SDL_GetTicksNS();
    if (!G.t) G.t = mesh_target_create_float(W, H);
    if (!G.t) return false;
    // the fighters' layers
    if (!grab(m, MESH_CAPTURE_POSITION, src, tick, att, vic, t, W, H, G.fi.p)) return false;
    size_t covered = 0;
    for (size_t i = 0; i < (size_t)W * H; i++) covered += G.fi.p[i * 4 + 3] > 0.5F;
    if (covered <= (size_t)W * H / 200) return false;   // (the models weren't there yet)
    if (!grab(m, MESH_CAPTURE_NORMAL, src, tick, att, vic, t, W, H, G.fi.n) || !grab(m, MESH_CAPTURE_ALBEDO, src, tick, att, vic, t, W, H, G.fi.a)) return false;
    f32 view[16], fovy, aspect, ctr[3];
    if (!models_kf_camera(view, &fovy, &aspect, ctr)) return false;
    // the stage's: from the same camera (positions in the stage game's units: times k; a flat render of Ultimate's comes upside down)
    bool have_stage = false;
    f32 k = 1.0F;
    for (int pass = 0; pass < 3; pass++) {
        std::vector<f32> &dst = pass == 0 ? G.st.p : pass == 1 ? G.st.n : G.st.a;
        mesh_target_begin(G.t, 0.0F, 0.0F, 0.0F);
        mesh_set_capture(pass == 0 ? MESH_CAPTURE_POSITION : pass == 1 ? MESH_CAPTURE_NORMAL : MESH_CAPTURE_ALBEDO);
        f32 kk = 1.0F;
        const bool drew = models_kf_stage_screen(m, s, view, fovy, aspect, W, H, &kk);
        mesh_set_capture(MESH_CAPTURE_OFF);
        mesh_target_end(G.t);
        dst.resize((size_t)W * H * 4);
        if (!drew || !mesh_target_read(G.t, dst.data())) {
            have_stage = false;
            break;
        }
        have_stage = true, k = kk;
    }
    if (!have_stage && !force_stage) return false;
    if (have_stage) {
        const MatchAssets *as = fsession_match_assets(s);
        if (as && as->stage_game == SM_GAME_ULTIMATE)
            for (std::vector<f32> *v : { &G.st.p, &G.st.n, &G.st.a })
                for (u32 y = 0; y < H / 2; y++) std::swap_ranges(v->begin() + (size_t)y * W * 4, v->begin() + (size_t)(y + 1) * W * 4, v->begin() + (size_t)(H - 1 - y) * W * 4);
    }
    const u64 t1 = SDL_GetTicksNS();
    // the light and the shadow cube
    const V3 L = { ctr[0], ctr[1], ctr[2] };
    if (!build_cube(m, L, src, tick, att, vic, t)) return false;
    const u64 t2 = SDL_GetTicksNS();
    const f32 th = tanf(fovy * 0.5F * 3.14159265F / 180.0F), tx = th * aspect, ty = th;
    const V3 O = to_world(view, { 0, 0, 0 });
    const f32 camD = len(O - L);
    const f32 R = C.radius * camD, r0 = std::max(C.reach, 0.05F) * camD;
    const V3 Le = rot_to_eye(view, L - O);   // the light in eye space (the eye at the origin)
    const V3 lc = { C.col[0], C.col[1], C.col[2] };
    auto atten = [&](f32 r) { const f32 q = 1.0F / (1.0F + (r / r0) * (r / r0)); return q * q; };
    // the volume: a quarter-size grid of camera rays marched through the air
    const u32 SWd = W / 4, SHd = H / 4;
    const int STEPS = 40;
    std::vector<f32> shaft;
    auto depth_at = [&](size_t i, const Cap &cp, f32 kk) { return cp.p[i * 4 + 3] > 0.5F ? len({ cp.p[i * 4], cp.p[i * 4 + 1], cp.p[i * 4 + 2] }) * kk : 1e30F; };
    if (C.shafts && C.shaft_dens > 0.0F) {
        shaft.assign((size_t)SWd * SHd * 3, 0.0F);
        for (u32 y = 0; y < SHd; y++)
            for (u32 x = 0; x < SWd; x++) {
                const f32 nx = ((f32)x + 0.5F) / (f32)SWd * 2.0F - 1.0F, ny = 1.0F - ((f32)y + 0.5F) / (f32)SHd * 2.0F;
                V3 de = { nx * tx, ny * ty, -1.0F };
                de = de * (1.0F / len(de));
                const V3 dw = rot_to_world(view, de);
                const size_t i = (size_t)(H - 1 - (y * 4 + 2)) * W + (size_t)(x * 4 + 2);
                f32 tmax = std::min({ depth_at(i, G.fi, 1.0F), have_stage ? depth_at(i, G.st, k) : 1e30F, camD * 3.0F });
                const f32 dt = tmax / (f32)STEPS;
                f32 acc = 0.0F;
                for (int j = 0; j < STEPS; j++) {
                    const f32 tt = ((f32)j + hash2(x, y)) * dt;
                    const V3 P = O + dw * tt;
                    const f32 r = len(P - L);
                    if (r < R) continue;
                    acc += atten(r) * lit(L, P, false);
                }
                acc *= dt / camD * C.shaft_dens * C.intensity * 0.35F;
                f32 *o = &shaft[((size_t)y * SWd + x) * 3];
                o[0] = lc.x * acc, o[1] = lc.y * acc, o[2] = lc.z * acc;
            }
        {   // (the jittered steps leave grain: a 3 x 3 box over the grid)
            std::vector<f32> bl(shaft.size(), 0.0F);
            for (int y = 0; y < (int)SHd; y++)
                for (int x = 0; x < (int)SWd; x++)
                    for (int c = 0; c < 3; c++) {
                        f32 a = 0.0F;
                        for (int dy = -1; dy <= 1; dy++)
                            for (int dx = -1; dx <= 1; dx++)
                                a += shaft[((size_t)std::clamp(y + dy, 0, (int)SHd - 1) * SWd + (size_t)std::clamp(x + dx, 0, (int)SWd - 1)) * 3 + (size_t)c];
                        bl[((size_t)y * SWd + (size_t)x) * 3 + (size_t)c] = a / 9.0F;
                    }
            shaft.swap(bl);
        }
    }
    // the shade
    for (u32 y = 0; y < H; y++)
        for (u32 x = 0; x < W; x++) {
            const size_t i = (size_t)(H - 1 - y) * W + x;
            const f32 nx = ((f32)x + 0.5F) / (f32)W * 2.0F - 1.0F, ny = 1.0F - ((f32)y + 0.5F) / (f32)H * 2.0F;
            V3 de = { nx * tx, ny * ty, -1.0F };
            de = de * (1.0F / len(de));
            f32 col[3] = { 0, 0, 0 };
            // the nearer of the fighters' surface and the stage's
            const Cap *cp = nullptr;
            f32 kk = 1.0F, tg = 1e30F;
            const f32 df = depth_at(i, G.fi, 1.0F), ds = have_stage ? depth_at(i, G.st, k) : 1e30F;
            if (df < 1e29F && df <= ds) cp = &G.fi, tg = df;
            else if (ds < 1e29F) cp = &G.st, kk = k, tg = ds;
            if (cp) {
                const V3 Pe = { cp->p[i * 4] * kk, cp->p[i * 4 + 1] * kk, cp->p[i * 4 + 2] * kk };
                V3 Nw = rot_to_world(view, { cp->n[i * 4], cp->n[i * 4 + 1], cp->n[i * 4 + 2] });
                const V3 Pw = to_world(view, Pe);
                const V3 dL = L - Pw;
                const f32 r = len(dL);
                if (r > R * 0.5F) {
                    const V3 Ld = dL * (1.0F / r);
                    const f32 nl = std::max(dot(Nw, Ld), 0.0F);
                    if (nl > 0.0F) {
                        const f32 sh = lit(L, Pw + Nw * (r * 0.01F), true);
                        const f32 e = C.intensity * nl * atten(r) * sh;
                        for (int c = 0; c < 3; c++) col[c] = cp->a[i * 4 + (size_t)c] * (&lc.x)[c] * e;
                    }
                }
            }
            // the shafts
            if (!shaft.empty()) {
                const f32 gx = std::clamp(((f32)x + 0.5F) / 4.0F - 0.5F, 0.0F, (f32)(SWd - 1)), gy = std::clamp(((f32)y + 0.5F) / 4.0F - 0.5F, 0.0F, (f32)(SHd - 1));
                const u32 x0 = (u32)gx, y0 = (u32)gy, x1 = std::min(x0 + 1, SWd - 1), y1 = std::min(y0 + 1, SHd - 1);
                const f32 fx = gx - (f32)x0, fy = gy - (f32)y0;
                for (int c = 0; c < 3; c++) {
                    const f32 a = shaft[((size_t)y0 * SWd + x0) * 3 + (size_t)c] * (1 - fx) + shaft[((size_t)y0 * SWd + x1) * 3 + (size_t)c] * fx;
                    const f32 b = shaft[((size_t)y1 * SWd + x0) * 3 + (size_t)c] * (1 - fx) + shaft[((size_t)y1 * SWd + x1) * 3 + (size_t)c] * fx;
                    col[c] += a * (1 - fy) + b * fy;
                }
            }
            // the sphere: the core where its surface is the nearest thing on the ray, a halo round it
            const f32 tca = dot(Le, de), d2 = dot(Le, Le) - tca * tca;
            if (tca > 0.0F) {
                if (d2 < R * R) {
                    const f32 thc = sqrtf(R * R - d2);
                    if (tca - thc < tg) {
                        const f32 rim = sqrtf(d2) / R;   // (0 at the middle: white hot, toward the rim the light's own colour)
                        const f32 hot = 1.0F - rim * rim;
                        for (int c = 0; c < 3; c++) col[c] = (&lc.x)[c] * (1.5F + 2.0F * hot) + hot * 0.6F;
                    }
                } else if (tca < tg) {
                    const f32 b = (sqrtf(d2) - R) / R;
                    const f32 g = 0.9F * expf(-b * 1.8F) + 0.07F * expf(-b * 0.7F);
                    for (int c = 0; c < 3; c++) col[c] += (&lc.x)[c] * g * 0.8F;
                }
            }
            for (int c = 0; c < 3; c++) rgba[((size_t)y * W + x) * 4 + (size_t)c] = (u8)(srgb(1.0F - expf(-col[c])) * 255.0F + 0.5F);
            rgba[((size_t)y * W + x) * 4 + 3] = 255;
        }
    SDL_Log("nightsphere: shot (tick %u) built: captures %.1f ms, shadow cube %.1f ms, shade %.1f ms (%u x %u, stage %d, light at %.1f %.1f %.1f, camera %.1f away)", tick,
            (double)(t1 - t0) * 1e-6, (double)(t2 - t1) * 1e-6, (double)(SDL_GetTicksNS() - t2) * 1e-6, W, H, (int)have_stage, (double)L.x, (double)L.y, (double)L.z, (double)camD);
    return true;
}
