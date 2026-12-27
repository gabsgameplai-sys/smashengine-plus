// nightshadow.cpp — the night victory screen's shadow (nightshadow.h; FRONTEND §3.10 "The shadow").
//
// The shot is the light sphere's kind (nightsphere.cpp): GPU captures read back and shaded on the CPU, one image per pose, kept by nightpic.cpp.
//  1. The pose's fighters (models_kf_sample) captured from the shot's own camera as eye positions: their world box (the visible surfaces).
//     The floor is a plane at the box's lowest point, so the lowest fighter stands on its shadow; h, the pair's height, scales everything.
//  2. A point light in front of the pair (toward the game camera's side, +z) and above it, aimed at the box's centre. The fighters are drawn
//     once from it (models_kf_camera_override, MESH_CAPTURE_DEPTH: eye positions, their length the distance to the light), a frustum fitted
//     to the box, into a square map read back: the shadow map.
//  3. The shadow's footprint on the floor: each map texel's point carried along its ray to the floor plane. Its box frames the top-down view.
//  4. The view: straight down at the floor, orthographic, the shadow's far end at the top of the frame, its length `fill` of the frame's
//     height, its centre on the frame's centre or left / right third. Each pixel is a floor point; lit by the light (N.L, falloff) times the
//     share the map says reaches it, a percentage-closer lookup whose radius grows with the gap between the receiver and its blocker (the light's
//     `soft` size: a hard edge at the feet, softer toward the head). The fighters are never drawn into the view: only the floor and the shadow.
extern "C" {
#include "nightshadow.h"
#include "mesh.h"
}

#include <SDL3/SDL.h>
#include <math.h>
#include <string.h>

#include <algorithm>
#include <vector>

namespace {

constexpr int LN = 1536;   // the shadow map's side

const NightShadowCfg kDef = { 1.6F, 1.2F, 0.03F, 3.5F, 3.0F, { 0.78F, 0.74F, 0.68F }, { 1.0F, 0.95F, 0.86F }, 0.03F, 0.78F, { true, true, true } };
NightShadowCfg C = kDef;
u32 g_version = 0;

struct State {
    MeshTarget *t = nullptr, *tl = nullptr;
    std::vector<f32> px, dist;
};
State G;

struct V3 { f32 x, y, z; };
V3 operator+(V3 a, V3 b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
V3 operator-(V3 a, V3 b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
V3 operator*(V3 a, f32 k) { return { a.x * k, a.y * k, a.z * k }; }
f32 dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
f32 len(V3 a) { return sqrtf(dot(a, a)); }

f32 clamp01(f32 v) { return v < 0.0F ? 0.0F : v > 1.0F ? 1.0F : v; }
f32 srgb(f32 v)
{
    v = clamp01(v);
    return v <= 0.0031308F ? v * 12.92F : 1.055F * powf(v, 1.0F / 2.4F) - 0.055F;
}
u32 mix(u32 h)
{
    h = (h ^ (h >> 16)) * 0x7feb352du;
    h = (h ^ (h >> 15)) * 0x846ca68bu;
    return h ^ (h >> 16);
}
f32 hash2(u32 x, u32 y) { return (f32)(mix(x * 374761393u + y * 668265263u) & 0xFFFFFFu) / 16777216.0F; }

// view (column-major, world -> eye) and its inverse
V3 to_world(const f32 *vm, V3 e)
{
    const f32 d[3] = { e.x - vm[12], e.y - vm[13], e.z - vm[14] };
    return { vm[0] * d[0] + vm[1] * d[1] + vm[2] * d[2], vm[4] * d[0] + vm[5] * d[1] + vm[6] * d[2], vm[8] * d[0] + vm[9] * d[1] + vm[10] * d[2] };
}
V3 to_eye(const f32 *vm, V3 w)
{
    return { vm[0] * w.x + vm[4] * w.y + vm[8] * w.z + vm[12], vm[1] * w.x + vm[5] * w.y + vm[9] * w.z + vm[13], vm[2] * w.x + vm[6] * w.y + vm[10] * w.z + vm[14] };
}

struct Light {
    V3 L;
    f32 view[16];
    f32 th;   // tan(fovy / 2)
};

// the map texel coordinates of a world point (false: behind the light)
bool to_map(const Light &l, V3 P, f32 *u, f32 *v)
{
    const V3 e = to_eye(l.view, P);
    const f32 z = -e.z;
    if (z <= 1e-4F) return false;
    *u = (e.x / (z * l.th) * 0.5F + 0.5F) * LN - 0.5F, *v = (e.y / (z * l.th) * 0.5F + 0.5F) * LN - 0.5F;
    return true;
}
f32 map_at(int x, int y) { return G.dist[(size_t)std::clamp(y, 0, LN - 1) * LN + (size_t)std::clamp(x, 0, LN - 1)]; }

// the share of the light reaching floor point P (r: its distance to the light); size: the light's size in world units
f32 lit(const Light &l, V3 P, f32 r, f32 size)
{
    f32 u, v;
    if (!to_map(l, P, &u, &v)) return 1.0F;
    const f32 texw = r * 2.0F * l.th / (f32)LN;   // a texel's size at the receiver
    const f32 bias = r * 0.004F + texw * 2.0F;
    const int x0 = (int)floorf(u + 0.5F), y0 = (int)floorf(v + 0.5F);
    // the blockers near the ray: their mean distance (none: lit)
    const int rb = std::clamp((int)(size / texw * 0.5F), 1, 24), sb = std::max(1, rb / 3);
    f32 dsum = 0.0F;
    int nb = 0;
    for (int dy = -rb; dy <= rb; dy += sb)
        for (int dx = -rb; dx <= rb; dx += sb) {
            const f32 d = map_at(x0 + dx, y0 + dy);
            if (d < r - bias) dsum += d, nb++;
        }
    if (!nb) return 1.0F;
    // the penumbra: the light's size times how far the receiver is past its blocker
    const f32 db = dsum / (f32)nb;
    const f32 pw = size * (r - db) / std::max(db, 1e-3F);
    const f32 rad = std::clamp(pw / texw * 0.5F, 1.0F, 40.0F);
    const int K = 5;
    f32 sum = 0.0F;
    int n = 0;
    for (int j = -K; j <= K; j++)
        for (int i = -K; i <= K; i++) {
            if (i * i + j * j > K * K) continue;
            const f32 fx = u + (f32)i / (f32)K * rad, fy = v + (f32)j / (f32)K * rad;
            sum += map_at((int)floorf(fx + 0.5F), (int)floorf(fy + 0.5F)) >= r - bias ? 1.0F : 0.0F, n++;
        }
    return sum / (f32)n;
}

}   // namespace

extern "C" NightShadowCfg *nightshadow_config(void) { return &C; }
extern "C" void nightshadow_defaults(NightShadowCfg *c) { *c = kDef; }
extern "C" void nightshadow_touch(void) { g_version++; }
extern "C" u32 nightshadow_version(void) { return g_version; }

extern "C" void nightshadow_shutdown(void)
{
    mesh_target_destroy(G.t), mesh_target_destroy(G.tl);
    G.t = G.tl = nullptr;
    G.px = std::vector<f32>(), G.dist = std::vector<f32>();
}

extern "C" bool nightshadow_shot(Models *m, u32 seed, s32 src, u32 tick, s32 att, s32 vic, u32 t, u32 W, u32 H, u8 *rgba)
{
    const u64 t0 = SDL_GetTicksNS();
    // 1. the fighters from the shot's camera: their box
    if (!G.t) G.t = mesh_target_create_float(W, H);
    if (!G.t) return false;
    mesh_target_begin(G.t, 0.0F, 0.0F, 0.0F);
    mesh_set_capture(MESH_CAPTURE_POSITION);
    const bool drew = models_kf_sample(m, src, tick, att, vic, t, W, H);
    mesh_set_capture(MESH_CAPTURE_OFF);
    mesh_target_end(G.t);
    G.px.resize((size_t)W * H * 4);
    if (!drew || !mesh_target_read(G.t, G.px.data())) return false;
    f32 view[16], fovy, aspect, ctr[3];
    if (!models_kf_camera(view, &fovy, &aspect, ctr)) return false;
    V3 lo = { 1e30F, 1e30F, 1e30F }, hi = { -1e30F, -1e30F, -1e30F };
    size_t covered = 0;
    for (size_t i = 0; i < (size_t)W * H; i++) {
        if (G.px[i * 4 + 3] <= 0.5F) continue;
        const V3 p = to_world(view, { G.px[i * 4], G.px[i * 4 + 1], G.px[i * 4 + 2] });
        lo = { std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z) }, hi = { std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z) };
        covered++;
    }
    if (covered <= (size_t)W * H / 200) return false;   // (the models weren't there yet)
    const f32 floor_y = lo.y;
    const f32 h = std::max({ hi.y - lo.y, (hi.x - lo.x) * 0.4F, 1e-3F });
    const V3 mid = (lo + hi) * 0.5F;

    // 2. the light and its map
    Light l;
    l.L = { mid.x, floor_y + std::max(C.light_h * h, (hi.y - floor_y) + 0.15F * h), hi.z + C.light_d * h };
    mesh_mat_lookat(l.view, { l.L.x, l.L.y, l.L.z }, { mid.x, mid.y, mid.z }, { 0.0F, 1.0F, 0.0F });
    f32 tmax = 0.05F;
    for (int c = 0; c < 8; c++) {
        const V3 q = { c & 1 ? hi.x : lo.x, c & 2 ? hi.y : lo.y, c & 4 ? hi.z : lo.z };
        const V3 e = to_eye(l.view, q);
        const f32 z = std::max(-e.z, 1e-3F);
        tmax = std::max({ tmax, fabsf(e.x) / z, fabsf(e.y) / z });
    }
    l.th = std::min(tmax * 1.12F, 4.0F);
    const f32 lfovy = 2.0F * atanf(l.th) * 180.0F / 3.14159265F;
    if (!G.tl) G.tl = mesh_target_create_float(LN, LN);
    if (!G.tl) return false;
    models_kf_camera_override(l.view, lfovy, 0.2F, 6000.0F);
    mesh_target_begin(G.tl, 0.0F, 0.0F, 0.0F);
    mesh_set_capture(MESH_CAPTURE_DEPTH);
    const bool drew_l = models_kf_sample(m, src, tick, att, vic, t, LN, LN);
    mesh_set_capture(MESH_CAPTURE_OFF);
    mesh_target_end(G.tl);
    models_kf_camera_override(nullptr, 0, 0, 0);
    G.px.resize((size_t)LN * LN * 4);
    if (!drew_l || !mesh_target_read(G.tl, G.px.data())) return false;
    G.dist.assign((size_t)LN * LN, 1e30F);
    // 3. the map, and the shadow's footprint on the floor
    f32 fx0 = 1e30F, fx1 = -1e30F, fz0 = 1e30F, fz1 = -1e30F;
    size_t casters = 0;
    for (size_t i = 0; i < (size_t)LN * LN; i++) {
        if (G.px[i * 4 + 3] <= 0.5F) continue;
        const V3 e = { G.px[i * 4], G.px[i * 4 + 1], G.px[i * 4 + 2] };
        G.dist[i] = len(e);
        const V3 q = to_world(l.view, e);
        if (q.y >= l.L.y - 1e-3F) continue;
        const f32 k = std::min((l.L.y - floor_y) / (l.L.y - q.y), 12.0F);
        const V3 p = l.L + (q - l.L) * k;
        fx0 = std::min(fx0, p.x), fx1 = std::max(fx1, p.x), fz0 = std::min(fz0, p.z), fz1 = std::max(fz1, p.z);
        casters++;
    }
    if (casters < 64) return false;
    const u64 t1 = SDL_GetTicksNS();

    // 4. the top-down frame: the shadow's length `fill` of the height, its centre on the picked third
    int nplace = 0, places[NSH_PLACES];
    for (int p = 0; p < NSH_PLACES; p++)
        if (C.place[p]) places[nplace++] = p;
    const int place = nplace ? places[mix(seed * 2654435761u ^ tick * 40503u) % (u32)nplace] : NSH_CENTER;
    const f32 cxp = place == NSH_LEFT ? (f32)W / 3.0F : place == NSH_RIGHT ? (f32)W * 2.0F / 3.0F : (f32)W * 0.5F;
    const f32 zlen = std::max(fz1 - fz0, 1e-3F), xlen = std::max(fx1 - fx0, 1e-3F);
    f32 s = std::clamp(C.fill, 0.1F, 1.0F) * (f32)H / zlen;   // pixels a world unit
    s = std::min(s, 0.94F * 2.0F * std::min(cxp, (f32)W - cxp) / xlen);
    const f32 xc = (fx0 + fx1) * 0.5F, zc = (fz0 + fz1) * 0.5F;
    const f32 size = C.soft * h, r0 = std::max(C.reach, 0.1F) * h;
    const V3 lc = { C.light_col[0], C.light_col[1], C.light_col[2] }, fc = { C.floor[0], C.floor[1], C.floor[2] };
    for (u32 y = 0; y < H; y++)
        for (u32 x = 0; x < W; x++) {
            const V3 P = { xc + ((f32)x + 0.5F - cxp) / s, floor_y, zc + ((f32)y + 0.5F - (f32)H * 0.5F) / s };
            const V3 dl = l.L - P;
            const f32 r = len(dl);
            const f32 nl = std::max(dl.y / r, 0.0F);
            const f32 q = 1.0F / (1.0F + (r / r0) * (r / r0));
            const f32 e = C.intensity * nl * q * q * lit(l, P, r, size);
            const f32 grain = 1.0F + (hash2(x, y) - 0.5F) * 0.03F;
            for (int c = 0; c < 3; c++) {
                const f32 v = (&fc.x)[c] * ((&lc.x)[c] * e + C.ambient) * grain;
                rgba[((size_t)y * W + x) * 4 + (size_t)c] = (u8)(srgb(1.0F - expf(-v)) * 255.0F + 0.5F);
            }
            rgba[((size_t)y * W + x) * 4 + 3] = 255;
        }
    static const char *const kPlace[NSH_PLACES] = { "centre", "left", "right" };
    SDL_Log("nightshadow: shot (tick %u) built: captures %.1f ms, shade %.1f ms (%u x %u, %s, floor at y %.1f, pair %.1f high, light at %.1f %.1f %.1f, "
            "shadow %.1f x %.1f on the floor)",
            tick, (double)(t1 - t0) * 1e-6, (double)(SDL_GetTicksNS() - t1) * 1e-6, W, H, kPlace[place], (double)floor_y, (double)h, (double)l.L.x, (double)l.L.y,
            (double)l.L.z, (double)xlen, (double)zlen);
    return true;
}
