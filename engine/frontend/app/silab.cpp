// silab.cpp — the silhouette lab (studio.h): a floating Dear ImGui window that poses random fighters of any game on random
// motions, captures each pose's silhouette and rates it on an "action silhouette" score, to find out whether a good attack
// or launch frame can be measured. Presentation tooling, an experiment: nothing here reaches the session, the sim or netplay.
//
// A sample: a random fighter (of the games picked), a random motion of its role (ATTACKER: an attack or special; VICTIM: a
// launched / damage-fly motion), SIL_FRAMES frames across the motion. Each frame is posed side-on as the match camera sees a
// fighter (the bake's yaw 90), drawn orthographically framed on the fighter's standing pose (so every frame of a fighter
// is at one scale), the albedo capture read back: its alpha is the silhouette, its colour the picture shown. The motion's
// best frame is kept with its scores.
//
// The ATTACKER score (lines): the silhouette's thin parts, the LIMBS, are what an opening at the torso's thickness takes
// away (the distance transform's core grown back); each limb larger than a speck is measured by its principal axis: its
// length (in the fighter's standing heights), its straightness and how near its axis is to horizontal or vertical. The
// score rewards long, straight, axis-aligned limbs (a punch, a kick, a raised sword), both a horizontal and a vertical one
// (the contrasting lines), the outline's edges running along the axes (the gradient's angles), and a spread-out pose (the
// convex hull's emptiness); diagonal limbs count against it a little.
// The VICTIM score (a launched body): the whole silhouette's elongation, how far its long axis leans from upright, and its
// spread: a body flung out flat or tilted scores, a curled tumble doesn't.
// The weights and thresholds are SIL_* below.
extern "C" {
#include "fsession.h"
#include "manifest.h"
#include "mesh.h"
#include "models.h"
#include "studio.h"
}

#ifdef SM_IMGUI
#include <SDL3/SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <string>
#include <vector>

#include "imgui.h"

namespace {

constexpr int SIL_PX = 512;            // the capture's side
constexpr int SIL_THUMB = 256;         // a kept frame's picture (the capture halved)
constexpr int SIL_BATCH = 3;           // a motion's highest scoring frames marked as its batch
constexpr size_t SIL_KEEP = 80;        // motions kept (the oldest go)
constexpr f32 SIL_FRAME_HALF = 1.6F;   // the view's half side, in standing heights (room for limbs and a launched body)
constexpr int SIL_FRAMES_DEF = 8;      // frames scored across a motion
constexpr f32 SIL_CORE_R = 0.55F;      // the opening's radius, x the torso's (the distance transform's maximum)
constexpr f32 SIL_LIMB_MIN = 0.004F;   // a limb smaller than this x the silhouette's area is a speck
constexpr f32 SIL_AXIS_DEG = 22.5F;    // a limb within this of horizontal / vertical counts as one
constexpr f32 SIL_SPREAD_LO = 0.35F;   // the hull's emptiness (1 - area / hull area) a standing pose has: spread 0 there ...
constexpr f32 SIL_SPREAD_SPAN = 0.45F; // ... and 1 this much emptier
constexpr f32 SIL_EDGE_GAIN = 6.0F;    // the outline's axis alignment over chance (0.5), scaled by this
const char *const kGameLabel[MGAME_COUNT] = { "SSB64", "Melee", "Brawl", "Smash 4", "Ultimate" };
enum { ROLE_ATTACKER, ROLE_VICTIM };
const char *const kRole[] = { "attacker", "victim" };

struct Limb {
    f32 cx, cy, dx, dy;   // its centre and half axis (0..1 of the image)
    f32 len, straight, align;
};

struct Scores {
    f32 total = 0;
    // attacker
    f32 reach = 0, contrast = 0, axis_edges = 0, spread = 0, diagonal = 0;
    // victim
    f32 elong = 0, tilt = 0;
    s32 nlimbs = 0;
    bool clipped = false;   // the silhouette touches the frame's edge
};

// One sampled frame of a motion: its scores, limbs and picture (SIL_THUMB square).
struct Frame {
    f32 frame = 0;
    f32 bb[4] = { 1, 1, 0, 0 };   // the silhouette's box (0..1 of the capture: x0, y0, x1, y1)
    Scores sc;
    std::vector<Limb> limbs;
    std::vector<u8> rgba;   // (the job's: made into img when the motion is done)
    MeshImage *img = nullptr;
};

struct Result {
    s32 game = 0, kind = 0, role = 0;
    std::string fighter, motion, key;   // key: the motion's name normalised (the same animation across fighters and games)
    f32 len = 0;
    std::vector<Frame> fr;   // every sampled frame, in order
    s32 best = 0;            // fr's best
    u64 serial = 0;
    f32 uv[4] = { 0, 0, 1, 1 };   // the views' crop: a square round every frame's silhouette (one for the whole motion: one scale)
    const Frame &top() const { return fr[(size_t)best]; }
    f32 score() const { return fr.empty() ? 0.0F : top().sc.total; }
};

struct Job {
    bool on = false;
    s32 game = -1, roster = -1, kind = 0, role = 0, waits = 0;
    std::string fighter, motion;
    bool fitted = false;
    f32 ctr[2] = { 0, 0 }, half = 1, height = 1;   // the framing (model units)
    f32 len = 0;
    s32 k = 0, n = SIL_FRAMES_DEF;
    std::vector<Frame> fr;
    std::string cmp;   // the compare's motion key ("": any of the role's)
    int tries = 0;
};

struct Lab {
    bool open = false;
    Models *models = nullptr;
    const SessionContent *content = nullptr;
    u32 games = ~0u;          // the games sampled (bit per ManifestGame)
    int role = 2;             // 0 attacker, 1 victim, 2 both in turn
    int frames = SIL_FRAMES_DEF;
    bool autorun = false;
    int want = 0;             // samples asked for
    int sort = 0;             // 0 by score, 1 newest first
    bool show_limbs = true;
    bool specials = false;    // the attacker's motions: the attacks alone (jab, tilts, smashes, aerials, dash attack), or specials too
    s32 sel_frame = -1;       // the frame shown big (-1: the motion's best)
    std::string cmp_key;      // "this motion on more fighters": its key, and how many more to sample
    int cmp_left = 0;
    s32 cmp_role = 0;
    u64 serial = 0, turn = 0;
    s32 sel = -1;
    Job job;
    std::vector<Result> res;
    MeshTarget *t = nullptr;
    std::vector<f32> px;
    char status[200] = "";
    int auto_left = 0;        // $SM_SILAB_AUTO: samples to make unattended
};
Lab L;

u32 rng()
{
    static u32 s = 0x9E3779B9u ^ (u32)SDL_GetTicks();
    s ^= s << 13, s ^= s >> 17, s ^= s << 5;
    return s;
}

std::string norm(const char *m)
{
    std::string o;
    for (const char *c = m; *c; c++)
        if (*c != '_' && *c != ' ') o += (char)(*c >= 'A' && *c <= 'Z' ? *c + 32 : *c);
    return o;
}

bool role_motion(s32 role, const char *name, bool specials)
{
    // by how the name starts: a fighter's own moves (Ultimate also names what others do to it, "jack_special_hi_pulled", and items'
    // motions, "item_hand_smash")
    const std::string n = norm(name);
    auto starts = [&](const char *p) { return !n.compare(0, strlen(p), p); };
    if (role == ROLE_VICTIM) return starts("damagefly");
    for (const char *no : { "damage", "catch", "fall", "landing", "wait", "thrown", "pulled" })   // (helpless falls, landings, holds aren't attacks)
        if (n.find(no) != std::string::npos) return false;
    if (n.find("hold") != std::string::npos || n.find("start") != std::string::npos) return false;   // (a smash's charge, a move's wind-up loop)
    // the attacks: jab, tilts, smashes, aerials, dash attack (specials, getup and ledge attacks only when asked)
    return starts("attack") || (specials && starts("special"));
}

void mat_ortho(f32 *m, f32 l, f32 r, f32 b, f32 t, f32 n, f32 f)
{
    memset(m, 0, sizeof(f32) * 16);
    m[0] = 2.0F / (r - l), m[5] = 2.0F / (t - b), m[10] = -2.0F / (f - n);
    m[12] = -(r + l) / (r - l), m[13] = -(t + b) / (t - b), m[14] = -(f + n) / (f - n), m[15] = 1.0F;
}

void view_of(MeshView *v, f32 cx, f32 cy, f32 half)
{
    f32 view[16], proj[16];
    mesh_mat_lookat(view, (Vec3){ cx, cy, half * 8.0F }, (Vec3){ cx, cy, 0.0F }, (Vec3){ 0, 1, 0 });
    mat_ortho(proj, -half, half, -half, half, half * 0.5F, half * 16.0F);
    memset(v, 0, sizeof *v);
    mesh_mat_mul(v->view_proj, proj, view);
    memcpy(v->view, view, sizeof view);
    v->light_dir = (Vec3){ -0.4F, 0.6F, 0.7F };
    v->light_col[0] = v->light_col[1] = v->light_col[2] = 1.0F;
    v->ambient[0] = v->ambient[1] = v->ambient[2] = 0.5F;
    v->tint[0] = v->tint[1] = v->tint[2] = v->tint[3] = 1.0F;
}

ModelsBake *pose(const Job &j, const char *motion, f32 frame)
{
    ModelsBakePose p;
    memset(&p, 0, sizeof p);
    snprintf(p.motion, sizeof p.motion, "%s", motion);
    p.frame = frame, p.yaw = 90.0F;   // side-on, as the match camera sees a fighter
    char err[128];
    return models_bake_begin(L.models, j.game, j.kind, 0, &p, err, sizeof err);
}

// --- the measurements --------------------------------------------------------------------------------------------------

// Chamfer (3-4) distance to the nearest pixel outside the set (in pixels).
void distance(const std::vector<u8> &in, int W, int H, std::vector<f32> &d)
{
    const f32 big = 1e9F;
    d.assign((size_t)W * H, 0.0F);
    for (int i = 0; i < W * H; i++) d[(size_t)i] = in[(size_t)i] ? big : 0.0F;
    auto at = [&](int x, int y) -> f32 { return x < 0 || y < 0 || x >= W || y >= H ? 0.0F : d[(size_t)y * W + x]; };
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            f32 &v = d[(size_t)y * W + x];
            if (v == 0.0F) continue;
            v = std::min({ v, at(x - 1, y) + 3, at(x, y - 1) + 3, at(x - 1, y - 1) + 4, at(x + 1, y - 1) + 4 });
        }
    for (int y = H - 1; y >= 0; y--)
        for (int x = W - 1; x >= 0; x--) {
            f32 &v = d[(size_t)y * W + x];
            if (v == 0.0F) continue;
            v = std::min({ v, at(x + 1, y) + 3, at(x, y + 1) + 3, at(x + 1, y + 1) + 4, at(x - 1, y + 1) + 4 });
        }
    for (f32 &v : d) v /= 3.0F;
}

struct Pca { f32 n = 0, mx = 0, my = 0, l1 = 0, l2 = 0, ang = 0; };
Pca pca(const std::vector<int> &pix, int W)
{
    Pca p;
    if (pix.empty()) return p;
    f64 sx = 0, sy = 0;
    for (int i : pix) sx += i % W, sy += i / W;
    p.n = (f32)pix.size(), p.mx = (f32)(sx / p.n), p.my = (f32)(sy / p.n);
    f64 a = 0, b = 0, c = 0;
    for (int i : pix) {
        const f64 dx = i % W - p.mx, dy = i / W - p.my;
        a += dx * dx, b += dx * dy, c += dy * dy;
    }
    a /= p.n, b /= p.n, c /= p.n;
    const f64 tr = a + c, det = a * c - b * b, s = sqrt(fmax(tr * tr * 0.25 - det, 0.0));
    p.l1 = (f32)(tr * 0.5 + s), p.l2 = (f32)fmax(tr * 0.5 - s, 0.0);
    p.ang = (f32)(0.5 * atan2(2.0 * b, a - c));   // the major axis from +x (image y down)
    return p;
}

f32 clamp01(f32 v) { return v < 0.0F ? 0.0F : v > 1.0F ? 1.0F : v; }
// 1 on an axis (0 or 90 degrees), 0 on a diagonal
f32 axis_align(f32 ang)
{
    f32 d = fmodf(fabsf(ang) * 57.29578F, 90.0F);
    d = d > 45.0F ? 90.0F - d : d;
    return 1.0F - d / 45.0F;
}

// The convex hull's area of the set (its rows' end pixels, Andrew's monotone chain).
f32 hull_area(const std::vector<u8> &m, int W, int H)
{
    std::vector<std::pair<f32, f32>> p;
    for (int y = 0; y < H; y++) {
        int lo = -1, hi = -1;
        for (int x = 0; x < W; x++)
            if (m[(size_t)y * W + x]) lo = lo < 0 ? x : lo, hi = x;
        if (lo >= 0) p.push_back({ (f32)lo, (f32)y }), p.push_back({ (f32)hi + 1.0F, (f32)y }), p.push_back({ (f32)lo, (f32)y + 1.0F }),
            p.push_back({ (f32)hi + 1.0F, (f32)y + 1.0F });
    }
    if (p.size() < 3) return 0.0F;
    std::sort(p.begin(), p.end());
    auto cross = [](const std::pair<f32, f32> &o, const std::pair<f32, f32> &a, const std::pair<f32, f32> &b) {
        return (a.first - o.first) * (b.second - o.second) - (a.second - o.second) * (b.first - o.first);
    };
    std::vector<std::pair<f32, f32>> h(p.size() * 2);
    size_t k = 0;
    for (size_t i = 0; i < p.size(); i++) {
        while (k >= 2 && cross(h[k - 2], h[k - 1], p[i]) <= 0) k--;
        h[k++] = p[i];
    }
    for (size_t i = p.size() - 1, t = k + 1; i > 0; i--) {
        while (k >= t && cross(h[k - 2], h[k - 1], p[i - 1]) <= 0) k--;
        h[k++] = p[i - 1];
    }
    f32 a = 0;
    for (size_t i = 0; i + 1 < k; i++) a += h[i].first * h[i + 1].second - h[i + 1].first * h[i].second;
    return fabsf(a) * 0.5F;
}

// The scores of a silhouette (m: W x H, top-down; hpx the fighter's standing height in pixels).
Scores measure(const std::vector<u8> &m, int W, int H, f32 hpx, s32 role, std::vector<Limb> *limbs_out)
{
    Scores s;
    std::vector<int> all;
    for (int i = 0; i < W * H; i++)
        if (m[(size_t)i]) all.push_back(i);
    if (all.size() < 50) return s;
    for (int x = 0; x < W; x++) s.clipped |= m[(size_t)x] || m[(size_t)(H - 1) * W + x];
    for (int y = 0; y < H; y++) s.clipped |= m[(size_t)y * W] || m[(size_t)y * W + W - 1];
    const f32 area = (f32)all.size(), hull = hull_area(m, W, H);
    s.spread = clamp01((1.0F - (hull > 0 ? area / hull : 1.0F) - SIL_SPREAD_LO) / SIL_SPREAD_SPAN);
    // the limbs: the set less its opening at the torso's thickness
    std::vector<f32> dt;
    distance(m, W, H, dt);
    f32 dmax = 0;
    for (f32 v : dt) dmax = v > dmax ? v : dmax;
    const f32 r = SIL_CORE_R * dmax;
    std::vector<u8> seed((size_t)W * H, 0);
    for (int i = 0; i < W * H; i++) seed[(size_t)i] = dt[(size_t)i] >= r ? 0 : 1;   // (the complement of the seeds: its distance is to a seed)
    std::vector<f32> ds;
    distance(seed, W, H, ds);
    std::vector<u8> limb((size_t)W * H, 0);
    for (int i = 0; i < W * H; i++) limb[(size_t)i] = m[(size_t)i] && ds[(size_t)i] > r + 1.0F;
    // its pieces, each by its principal axis
    std::vector<u8> seen((size_t)W * H, 0);
    std::vector<int> stack, comp;
    f32 hsum = 0, vsum = 0;
    for (int i = 0; i < W * H; i++) {
        if (!limb[(size_t)i] || seen[(size_t)i]) continue;
        comp.clear(), stack.assign(1, i), seen[(size_t)i] = 1;
        while (!stack.empty()) {
            const int p = stack.back();
            stack.pop_back();
            comp.push_back(p);
            const int x = p % W, y = p / W;
            const int nb[4][2] = { { x + 1, y }, { x - 1, y }, { x, y + 1 }, { x, y - 1 } };
            for (auto &q : nb) {
                if (q[0] < 0 || q[1] < 0 || q[0] >= W || q[1] >= H) continue;
                const int j = q[1] * W + q[0];
                if (limb[(size_t)j] && !seen[(size_t)j]) seen[(size_t)j] = 1, stack.push_back(j);
            }
        }
        if ((f32)comp.size() < SIL_LIMB_MIN * area || comp.size() < 12) continue;
        const Pca c = pca(comp, W);
        const f32 len = sqrtf(12.0F * c.l1), straight = c.l1 > 0 ? 1.0F - sqrtf(c.l2 / c.l1) : 0.0F, align = axis_align(c.ang);
        const f32 w = (len / hpx) * straight;
        s.reach += w * align, s.diagonal += w * (1.0F - align);
        const f32 deg = fmodf(fabsf(c.ang) * 57.29578F, 180.0F);
        if (deg < SIL_AXIS_DEG || deg > 180.0F - SIL_AXIS_DEG) hsum += w;
        else if (fabsf(deg - 90.0F) < SIL_AXIS_DEG) vsum += w;
        s.nlimbs++;
        if (limbs_out)
            limbs_out->push_back({ c.mx / W, c.my / H, 0.5F * len * cosf(c.ang) / W, 0.5F * len * sinf(c.ang) / H, len / hpx, straight, align });
    }
    s.contrast = std::min(hsum, vsum);
    // the outline's edges along the axes (the mask's gradient, weighted by its strength)
    f64 ew = 0, ea = 0;
    for (int y = 1; y + 1 < H; y++)
        for (int x = 1; x + 1 < W; x++) {
            auto v = [&](int xx, int yy) -> f32 { return m[(size_t)yy * W + xx] ? 1.0F : 0.0F; };
            const f32 gx = v(x + 1, y - 1) + 2 * v(x + 1, y) + v(x + 1, y + 1) - v(x - 1, y - 1) - 2 * v(x - 1, y) - v(x - 1, y + 1);
            const f32 gy = v(x - 1, y + 1) + 2 * v(x, y + 1) + v(x + 1, y + 1) - v(x - 1, y - 1) - 2 * v(x, y - 1) - v(x + 1, y - 1);
            const f32 g = sqrtf(gx * gx + gy * gy);
            if (g < 1e-3F) continue;
            ew += g, ea += g * axis_align(atan2f(gy, gx));
        }
    s.axis_edges = ew > 0 ? clamp01((f32)(ea / ew - 0.5) * SIL_EDGE_GAIN) : 0.0F;
    // the whole body's axis
    const Pca b = pca(all, W);
    s.elong = b.l1 > 0 ? clamp01(1.0F - sqrtf(b.l2 / b.l1)) : 0.0F;
    s.tilt = fabsf(cosf(b.ang));   // 0: the long axis upright, 1: lying flat
    if (role == ROLE_ATTACKER)
        s.total = 100.0F * clamp01(0.45F * std::min(s.reach, 1.0F) + 0.20F * std::min(s.contrast * 2.0F, 1.0F) + 0.15F * s.axis_edges +
                                   0.20F * s.spread - 0.15F * std::min(s.diagonal, 1.0F));
    else
        s.total = 100.0F * clamp01(0.4F * s.elong + 0.3F * s.tilt + 0.3F * s.spread);
    if (s.clipped) s.total *= 0.8F;   // (part of it is out of the frame: the measure is short)
    return s;
}

// --- the sampling (in pre_frame: it reads the GPU back) ------------------------------------------------------------------

bool pick_job()
{
    const SessionContent *c = L.content;
    std::vector<s32> pool;
    for (s32 r = 0; r < c->nroster; r++)
        if (c->roster[r].ok && c->roster[r].avail && (L.games >> c->roster[r].game & 1u)) pool.push_back(r);
    if (pool.empty()) return snprintf(L.status, sizeof L.status, "no fighters in the games picked"), false;
    Job &j = L.job;
    if (j.game >= 0 && j.roster >= 0) models_bake_forget(L.models, j.game, j.kind);   // (the last one's models: the tables don't evict)
    j = Job();
    j.roster = pool[rng() % pool.size()];
    j.game = c->roster[j.roster].game, j.kind = c->roster[j.roster].kind;
    j.fighter = session_fighter_label(c, j.game, j.kind);
    j.role = L.cmp_left > 0 ? L.cmp_role : L.role == 2 ? (s32)(L.turn++ & 1u) : L.role;
    j.n = L.frames, j.on = true;
    return true;
}

// The capture's picture halved (2x2 boxes) into a thumbnail.
void halve(const std::vector<u8> &in, std::vector<u8> &out)
{
    out.assign((size_t)SIL_THUMB * SIL_THUMB * 4, 0);
    for (int y = 0; y < SIL_THUMB; y++)
        for (int x = 0; x < SIL_THUMB; x++)
            for (int k = 0; k < 4; k++) {
                u32 sum = 0;
                for (int dy = 0; dy < 2; dy++)
                    for (int dx = 0; dx < 2; dx++) sum += in[(((size_t)(y * 2 + dy) * SIL_PX) + (size_t)(x * 2 + dx)) * 4 + (size_t)k];
                out[((size_t)y * SIL_THUMB + (size_t)x) * 4 + (size_t)k] = (u8)(sum / 4u);
            }
}

bool capture(const Job &j, ModelsBake *b, std::vector<u8> &mask, std::vector<u8> &rgba)
{
    if (!L.t) L.t = mesh_target_create_float(SIL_PX, SIL_PX), L.px.resize((size_t)SIL_PX * SIL_PX * 4);
    if (!L.t) return false;
    MeshView v;
    view_of(&v, j.ctr[0], j.ctr[1], j.half);
    mesh_target_begin(L.t, 0, 0, 0);
    mesh_set_capture(MESH_CAPTURE_ALBEDO);
    models_bake_draw(L.models, b, &v);
    mesh_set_capture(MESH_CAPTURE_OFF);
    mesh_target_end(L.t);
    if (!mesh_target_read(L.t, L.px.data())) return false;
    mask.assign((size_t)SIL_PX * SIL_PX, 0), rgba.assign((size_t)SIL_PX * SIL_PX * 4, 0);
    for (int y = 0; y < SIL_PX; y++)
        for (int x = 0; x < SIL_PX; x++) {
            const f32 *q = &L.px[((size_t)(SIL_PX - 1 - y) * SIL_PX + x) * 4];   // (rows bottom-up as read)
            const size_t o = (size_t)y * SIL_PX + x;
            const bool in = q[3] >= 0.5F;
            mask[o] = in;
            for (int k = 0; k < 3; k++) rgba[o * 4 + k] = in ? (u8)(clamp01(q[k]) * 255.0F + 0.5F) : 22;
            rgba[o * 4 + 3] = 255;
        }
    return true;
}

void destroy(Result &r)
{
    for (Frame &f : r.fr) mesh_image_destroy(f.img), f.img = nullptr;
}

void finish_job()
{
    Job &j = L.job;
    j.on = false;
    if (j.fr.empty()) return;
    Result r;
    r.game = j.game, r.kind = j.kind, r.role = j.role, r.fighter = j.fighter, r.motion = j.motion, r.key = norm(j.motion.c_str()), r.len = j.len;
    r.fr = std::move(j.fr);
    for (size_t i = 0; i < r.fr.size(); i++) {
        if (r.fr[i].sc.total > r.fr[(size_t)r.best].sc.total) r.best = (s32)i;
        r.fr[i].img = mesh_image_update(nullptr, r.fr[i].rgba.data(), SIL_THUMB, SIL_THUMB);
        r.fr[i].rgba.clear(), r.fr[i].rgba.shrink_to_fit();
    }
    {   // the crop: the frames' silhouettes together, squared, a margin round them
        f32 b[4] = { 1, 1, 0, 0 };
        for (const Frame &q : r.fr)
            if (q.bb[2] > q.bb[0]) b[0] = std::min(b[0], q.bb[0]), b[1] = std::min(b[1], q.bb[1]), b[2] = std::max(b[2], q.bb[2]), b[3] = std::max(b[3], q.bb[3]);
        if (b[2] > b[0]) {
            const f32 cx = 0.5F * (b[0] + b[2]), cy = 0.5F * (b[1] + b[3]), h = 0.5F * std::min(1.0F, 1.12F * std::max(b[2] - b[0], b[3] - b[1]));
            const f32 x0 = std::min(std::max(cx - h, 0.0F), 1.0F - 2.0F * h), y0 = std::min(std::max(cy - h, 0.0F), 1.0F - 2.0F * h);
            r.uv[0] = x0, r.uv[1] = y0, r.uv[2] = x0 + 2.0F * h, r.uv[3] = y0 + 2.0F * h;
        }
    }
    r.serial = ++L.serial;
    L.res.push_back(std::move(r));
    if (L.res.size() > SIL_KEEP) {   // (the oldest go)
        auto it = std::min_element(L.res.begin(), L.res.end(), [](const Result &a, const Result &b) { return a.serial < b.serial; });
        destroy(*it);
        const s32 gone = (s32)(it - L.res.begin());
        L.res.erase(it);
        if (L.sel == gone) L.sel = -1;
        else if (L.sel > gone) L.sel--;
    }
    const Result &q = L.res.back();
    const Scores &sc = q.top().sc;
    if (getenv("SM_SILAB_LOG"))
        SDL_Log("silab: %s %s %s frame %.0f/%.0f: %.0f (reach %.2f contrast %.2f edges %.2f spread %.2f diag %.2f | elong %.2f tilt %.2f, %d limbs%s)",
                kRole[q.role], q.fighter.c_str(), q.motion.c_str(), (double)q.top().frame, (double)q.len, (double)sc.total, (double)sc.reach,
                (double)sc.contrast, (double)sc.axis_edges, (double)sc.spread, (double)sc.diagonal, (double)sc.elong, (double)sc.tilt,
                (int)sc.nlimbs, sc.clipped ? ", clipped" : "");
}

void step()
{
    Job &j = L.job;
    if (!j.on) {
        if (L.want <= 0 && !L.autorun && L.cmp_left <= 0) return;
        if (!pick_job()) {
            L.want = 0, L.autorun = false, L.cmp_left = 0;
            return;
        }
        const bool cmp = L.cmp_left > 0;
        if (cmp) L.cmp_left--;
        else if (L.want > 0) L.want--;
        j.cmp = cmp ? L.cmp_key : std::string();
        if (cmp) {   // (the compare: a fighter not sampled on this motion yet)
            bool seen = false;
            for (const Result &r : L.res) seen |= r.key == j.cmp && r.game == j.game && r.kind == j.kind;
            static int dup = 0;
            if (seen && ++dup < 60) {
                j.on = false, L.cmp_left++;
                return;
            }
            dup = 0;
        }
    }
    if (j.motion.empty()) {   // its motions (while the model imports: again next frame)
        static char names[1024][48];
        const s32 n = models_bake_motions(L.models, j.game, j.kind, 0, names, 1024);
        if (n < 0) {
            if (++j.waits > 900) j.on = false;
            return;
        }
        std::vector<std::string> ok;
        for (s32 i = 0; i < n; i++)
            if (j.cmp.empty() ? role_motion(j.role, names[i], L.specials) : norm(names[i]) == j.cmp) ok.push_back(names[i]);
        if (ok.empty() && !j.cmp.empty()) {   // (the compare: this fighter hasn't the motion, another, not counted, a few tries at most)
            static int misses = 0;
            j.on = false;
            if (++misses < 40) L.cmp_left++;
            else misses = 0, snprintf(L.status, sizeof L.status, "few fighters have %s", L.cmp_key.c_str());
            return;
        }
        if (ok.empty()) {   // (nothing of this role: another fighter)
            snprintf(L.status, sizeof L.status, "%s has no %s motion", j.fighter.c_str(), kRole[j.role]);
            j.on = false;
            L.want++;
            return;
        }
        j.motion = ok[rng() % ok.size()];
        return;
    }
    if (!j.fitted) {   // the framing: the standing pose's box, and the motion's length
        ModelsBake *b = pose(j, "wait", 0.0F);
        if (!b) {
            if (++j.waits > 900) j.on = false;
            return;
        }
        f32 mn[3], mx[3];
        const bool ok = models_bake_fit(L.models, b, mn, mx);
        models_bake_end(b);
        if (!ok) {
            j.on = false;
            return;
        }
        j.height = mx[1] - mn[1] > 1e-3F ? mx[1] - mn[1] : 1.0F;
        j.ctr[0] = 0.5F * (mn[0] + mx[0]), j.ctr[1] = 0.5F * (mn[1] + mx[1]);
        j.half = SIL_FRAME_HALF * j.height;
        ModelsBake *m = pose(j, j.motion.c_str(), 0.0F);
        if (!m) {
            j.on = false;
            return;
        }
        j.len = models_bake_length(m);
        models_bake_end(m);
        if (j.len < 4.0F) {   // (a pose, not a motion: another sample)
            j.on = false;
            L.want++;
            return;
        }
        j.fitted = true;
        return;
    }
    // one frame of the motion a call
    const f32 fr = j.len * ((f32)j.k + 0.5F) / (f32)j.n;
    ModelsBake *b = pose(j, j.motion.c_str(), fr);
    if (b) {
        std::vector<u8> mask, rgba;
        if (capture(j, b, mask, rgba)) {
            const f32 hpx = j.height / (2.0F * j.half) * (f32)SIL_PX;
            std::vector<Limb> limbs;
            const Scores sc = measure(mask, SIL_PX, SIL_PX, hpx, j.role, &limbs);
            Frame f;
            f.frame = fr, f.sc = sc, f.limbs = limbs;
            for (int y = 0; y < SIL_PX; y++)
                for (int x = 0; x < SIL_PX; x++)
                    if (mask[(size_t)y * SIL_PX + x]) {
                        const f32 u = (f32)x / SIL_PX, v = (f32)y / SIL_PX;
                        f.bb[0] = std::min(f.bb[0], u), f.bb[1] = std::min(f.bb[1], v), f.bb[2] = std::max(f.bb[2], u), f.bb[3] = std::max(f.bb[3], v);
                    }
            halve(rgba, f.rgba);
            j.fr.push_back(std::move(f));
        }
        models_bake_end(b);
    }
    if (++j.k >= j.n) finish_job();
}

// The list's order: by score, newest first, or by motion (the same animation across fighters together, the groups by their best, each
// best first).
std::vector<int> order()
{
    std::vector<int> o((size_t)L.res.size());
    for (size_t i = 0; i < o.size(); i++) o[i] = (int)i;
    auto R = [](int i) -> const Result & { return L.res[(size_t)i]; };
    if (L.sort == 0) std::stable_sort(o.begin(), o.end(), [&](int a, int b) { return R(a).score() > R(b).score(); });
    else if (L.sort == 1) std::stable_sort(o.begin(), o.end(), [&](int a, int b) { return R(a).serial > R(b).serial; });
    else {
        auto group_best = [&](const std::string &k) {
            f32 b = 0;
            for (const Result &r : L.res)
                if (r.key == k && r.score() > b) b = r.score();
            return b;
        };
        std::stable_sort(o.begin(), o.end(), [&](int a, int b) {
            if (R(a).key != R(b).key) {
                const f32 ga = group_best(R(a).key), gb = group_best(R(b).key);
                return ga != gb ? ga > gb : R(a).key < R(b).key;
            }
            return R(a).score() > R(b).score();
        });
    }
    return o;
}

ImTextureID tex_id(MeshImage *im) { return (ImTextureID)(im ? mesh_image_native(im) : mesh_blank_native()); }

// The motion's highest scoring frames (SIL_BATCH of them): their indices.
std::vector<int> batch_of(const Result &r)
{
    std::vector<int> o((size_t)r.fr.size());
    for (size_t i = 0; i < o.size(); i++) o[i] = (int)i;
    std::stable_sort(o.begin(), o.end(), [&](int a, int b) { return r.fr[(size_t)a].sc.total > r.fr[(size_t)b].sc.total; });
    if (o.size() > (size_t)SIL_BATCH) o.resize(SIL_BATCH);
    return o;
}

void limbs_over(ImDrawList *dl, ImVec2 p0, f32 side, const std::vector<Limb> &limbs, f32 w, const f32 uv[4])
{
    const f32 k = side / (uv[2] - uv[0]);
    for (const Limb &l : limbs) {
        const ImU32 c = l.align > 0.66F ? IM_COL32(80, 230, 120, 255) : l.align > 0.33F ? IM_COL32(240, 210, 70, 255) : IM_COL32(240, 110, 70, 255);
        dl->AddLine(ImVec2(p0.x + (l.cx - l.dx - uv[0]) * k, p0.y + (l.cy - l.dy - uv[1]) * k), ImVec2(p0.x + (l.cx + l.dx - uv[0]) * k, p0.y + (l.cy + l.dy - uv[1]) * k), c, w);
    }
}

// The selected motion: one frame big (the best, or the one clicked), every sampled frame in a strip under it (the batch, its highest
// scoring frames, outlined in gold), the score along it, the frame's parts; then the same animation on the other fighters sampled.
void detail(const Result &r)
{
    if (r.fr.empty()) return;
    const s32 fi = L.sel_frame >= 0 && L.sel_frame < (s32)r.fr.size() ? L.sel_frame : r.best;
    const Frame &f = r.fr[(size_t)fi];
    const f32 side = std::max(120.0F, std::min(ImGui::GetContentRegionAvail().x - 230.0F, 360.0F));
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const ImVec2 uv0(r.uv[0], r.uv[1]), uv1(r.uv[2], r.uv[3]);
    ImGui::Image(tex_id(f.img), ImVec2(side, side), uv0, uv1);
    if (L.show_limbs) limbs_over(dl, p0, side, f.limbs, 2.5F, r.uv);
    ImGui::SameLine();
    ImGui::BeginGroup();
    ImGui::Text("%s", r.fighter.c_str());
    ImGui::Text("%s (%s)", r.motion.c_str(), kGameLabel[r.game]);
    ImGui::Text("%s score %.0f", kRole[r.role], (double)f.sc.total);
    ImGui::Text("frame %.0f of %.0f%s", (double)f.frame, (double)r.len, fi == r.best ? "  (the best)" : "");
    if (f.sc.clipped) ImGui::TextDisabled("(clipped)");
    ImGui::Spacing();
    if (r.role == ROLE_ATTACKER) {
        ImGui::Text("reach %.2f", (double)f.sc.reach);
        ImGui::Text("contrast %.2f", (double)f.sc.contrast);
        ImGui::Text("edges on axes %.2f", (double)f.sc.axis_edges);
        ImGui::Text("spread %.2f", (double)f.sc.spread);
        ImGui::Text("diagonal %.2f", (double)f.sc.diagonal);
        ImGui::Text("limbs %d", (int)f.sc.nlimbs);
    } else {
        ImGui::Text("elongation %.2f", (double)f.sc.elong);
        ImGui::Text("tilt %.2f", (double)f.sc.tilt);
        ImGui::Text("spread %.2f", (double)f.sc.spread);
    }
    ImGui::Spacing();
    if (ImGui::Button("this motion on\n6 more fighters")) L.cmp_key = r.key, L.cmp_role = r.role, L.cmp_left = 6, L.sort = 2;
    ImGui::EndGroup();
    // the strip: every sampled frame, the batch outlined
    const std::vector<int> batch = batch_of(r);
    const f32 th = std::min(72.0F, (ImGui::GetContentRegionAvail().x - 4.0F) / (f32)r.fr.size() - 4.0F);
    for (size_t i = 0; i < r.fr.size(); i++) {
        if (i) ImGui::SameLine(0, 4);
        ImGui::BeginGroup();
        const ImVec2 q = ImGui::GetCursorScreenPos();
        ImGui::PushID((int)i);
        if (ImGui::ImageButton("##f", tex_id(r.fr[i].img), ImVec2(th, th), uv0, uv1)) L.sel_frame = (s32)i;
        ImGui::PopID();
        const bool in_batch = std::find(batch.begin(), batch.end(), (int)i) != batch.end();
        if (in_batch) dl->AddRect(q, ImVec2(q.x + th + 8, q.y + th + 8), IM_COL32(255, 205, 60, 255), 0, 0, (s32)i == r.best ? 3.0F : 1.5F);
        if ((s32)i == fi) dl->AddRect(ImVec2(q.x - 2, q.y - 2), ImVec2(q.x + th + 10, q.y + th + 10), IM_COL32(120, 190, 255, 255), 0, 0, 1.5F);
        ImGui::Text("%.0f", (double)r.fr[i].sc.total);
        ImGui::EndGroup();
    }
    ImGui::TextDisabled("gold: the motion's %d highest scoring frames (the thick one its best); click a frame to see it", SIL_BATCH);
    std::vector<f32> curve;
    for (const Frame &q : r.fr) curve.push_back(q.sc.total);
    ImGui::PlotLines("##curve", curve.data(), (int)curve.size(), 0, "score across the motion", 0.0F, 100.0F, ImVec2(ImGui::GetContentRegionAvail().x, 46));
    // the same animation on the others sampled: each one's best frame
    std::vector<const Result *> same;
    for (const Result &o : L.res)
        if (o.key == r.key && o.role == r.role) same.push_back(&o);
    if (same.size() > 1) {
        std::stable_sort(same.begin(), same.end(), [](const Result *a, const Result *b) { return a->score() > b->score(); });
        ImGui::SeparatorText("the same animation, best frame each");
        const f32 cw = 96.0F;
        int col = 0;
        const int per = std::max(1, (int)((ImGui::GetContentRegionAvail().x + 6) / (cw + 6)));
        for (const Result *o : same) {
            if (col++ % per) ImGui::SameLine(0, 6);
            ImGui::BeginGroup();
            const ImVec2 q = ImGui::GetCursorScreenPos();
            ImGui::PushID((int)o->serial);
            if (ImGui::ImageButton("##s", tex_id(o->top().img), ImVec2(cw, cw), ImVec2(o->uv[0], o->uv[1]), ImVec2(o->uv[2], o->uv[3])))
                L.sel = (s32)(o - L.res.data()), L.sel_frame = -1;
            ImGui::PopID();
            if (o == &r) dl->AddRect(ImVec2(q.x - 2, q.y - 2), ImVec2(q.x + cw + 10, q.y + cw + 10), IM_COL32(120, 190, 255, 255), 0, 0, 1.5F);
            if (L.show_limbs) limbs_over(dl, ImVec2(q.x + 4, q.y + 4), cw, o->top().limbs, 1.2F, o->uv);
            ImGui::Text("%.0f %.12s", (double)o->score(), o->fighter.c_str());
            ImGui::EndGroup();
        }
    }
}

}   // namespace

extern "C" void silab_open(struct Models *models, const struct SessionContent *content)
{
    L.open = true, L.models = models, L.content = content;
    if (const char *e = getenv("SM_SILAB_AUTO")) L.auto_left = atoi(e), L.want = L.auto_left;
    if (const char *e = getenv("SM_SILAB_ROLE")) L.role = atoi(e);   // dev: 0 attacker, 1 victim, 2 both in turn
    if (const char *e = getenv("SM_SILAB_COMPARE")) L.cmp_key = norm(e), L.cmp_role = ROLE_ATTACKER, L.cmp_left = 6, L.sort = 2;   // dev: "attack_air_f"
    if (const char *e = getenv("SM_SILAB_GAMES")) {   // dev: "ultimate,melee"
        L.games = 0;
        for (int g = 0; g < MGAME_COUNT; g++)
            if (strstr(e, kManifestGameKeys[g])) L.games |= 1u << g;
    }
}
extern "C" bool silab_is_open(void) { return L.open; }
extern "C" bool silab_busy(void) { return L.open && (L.want > 0 || L.cmp_left > 0 || L.job.on); }
extern "C" void silab_pre_frame(void)
{
    if (L.open && L.models && L.content) step();
}

extern "C" void silab_shutdown(void)
{
    for (Result &r : L.res) destroy(r);
    L.res.clear();
    mesh_target_destroy(L.t), L.t = nullptr;
    L.open = false;
}

extern "C" void silab_frame(void)
{
    if (!L.open) return;
    ImGui::SetNextWindowSize(ImVec2(1000, 760), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowPos(ImVec2(60, 60), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowBgAlpha(1.0F);
    if (!ImGui::Begin("Silhouette lab", &L.open)) {
        ImGui::End();
        return;
    }
    for (int g = 0; g < MGAME_COUNT; g++) {
        if (!(L.content->games & (1u << g))) continue;
        bool on = (L.games >> g & 1u) != 0;
        if (ImGui::Checkbox(kGameLabel[g], &on)) L.games = on ? L.games | 1u << g : L.games & ~(1u << g);
        ImGui::SameLine();
    }
    ImGui::NewLine();
    ImGui::RadioButton("attacker", &L.role, 0);
    ImGui::SameLine();
    ImGui::RadioButton("victim (launched)", &L.role, 1);
    ImGui::SameLine();
    ImGui::RadioButton("both in turn", &L.role, 2);
    ImGui::SameLine();
    ImGui::Checkbox("specials too", &L.specials);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(110);
    ImGui::SliderInt("frames a motion", &L.frames, 2, 24);
    if (ImGui::Button("sample 1")) L.want += 1;
    ImGui::SameLine();
    if (ImGui::Button("sample 10")) L.want += 10;
    ImGui::SameLine();
    ImGui::Checkbox("keep sampling", &L.autorun);
    ImGui::SameLine();
    if (ImGui::Button("clear")) {
        for (Result &r : L.res) destroy(r);
        L.res.clear(), L.sel = -1;
    }
    ImGui::SameLine();
    ImGui::Checkbox("limb lines", &L.show_limbs);
    if (L.cmp_left > 0) ImGui::TextDisabled("comparing %s: %d more fighters", L.cmp_key.c_str(), L.cmp_left);
    if (L.job.on) ImGui::TextDisabled("sampling %s · %s %s (frame %d of %d)%s", L.job.fighter.c_str(), kRole[L.job.role], L.job.motion.c_str(), (int)L.job.k, (int)L.job.n,
                                      L.want > 0 ? "..." : "");
    else ImGui::TextDisabled("%s", L.status[0] ? L.status : "pick the games and a role, then sample");
    ImGui::Separator();
    ImGui::BeginChild("list", ImVec2(360, 0), true);
    ImGui::RadioButton("best first", &L.sort, 0);
    ImGui::SameLine();
    ImGui::RadioButton("newest", &L.sort, 1);
    ImGui::SameLine();
    ImGui::RadioButton("same motion", &L.sort, 2);
    const std::string *last = nullptr;
    for (int i : order()) {
        const Result &r = L.res[(size_t)i];
        if (L.sort == 2 && (!last || *last != r.key)) ImGui::SeparatorText(r.motion.c_str());   // (a group: the same animation)
        last = &r.key;
        char b[160];
        snprintf(b, sizeof b, "%3.0f  %-8s %s · %s##%llu", (double)r.score(), kRole[r.role], r.fighter.c_str(), r.motion.c_str(), (unsigned long long)r.serial);
        if (ImGui::Selectable(b, L.sel == i)) L.sel = i, L.sel_frame = -1;
    }
    ImGui::EndChild();
    ImGui::SameLine();
    ImGui::BeginChild("detail", ImVec2(0, 0), false);
    if (L.sel >= 0 && L.sel < (int)L.res.size()) detail(L.res[(size_t)L.sel]);
    else if (!L.res.empty()) detail(L.res[(size_t)order()[0]]);
    ImGui::EndChild();
    ImGui::End();
}
#else
extern "C" void silab_open(struct Models *, const struct SessionContent *) {}
extern "C" bool silab_is_open(void) { return false; }
extern "C" bool silab_busy(void) { return false; }
extern "C" void silab_pre_frame(void) {}
extern "C" void silab_frame(void) {}
extern "C" void silab_shutdown(void) {}
#endif
