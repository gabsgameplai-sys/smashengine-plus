// nightpic.cpp — the night victory screen's picture (nightpic.h; FRONTEND §3.10 "The night victory screen"). The old bumper studio's saved
// look (data/victory/bumper.toml: a gradient fill, an image layer, the kill frame in the bump-reflect chrome with a white outline, a hard
// shadow and a tone match, the soft-edges film look over it all) ported from its CPU compositor (the bumper studio's
// before 2026-12, in git history: Layer / Post / render_stack / bump_for / capture), run on a capture of the shot the screen shows. The
// image layer keeps its place but its source is empty (a template): nothing is drawn for it.
//
// Capture (nightpic_pre_frame: before the frame, the GPU readbacks submit its command buffer): the shot's fighters from models_kf_sample
// on a black and on a white float target (alpha and colour), their eye-space normals (MESH_CAPTURE_NORMAL), and the stage behind them from
// the kill frame's own camera (models_kf_stage_screen), whose mips the bump-reflect material looks into. The canvas is 4:3 (CW x CH):
// models_kf_sample frames the pair for the target's aspect, so the 4:3 picture is a reframe of the scene, not a crop of a 16:9 one.
// Each shot (match, tick, moment) is built once and kept (a few: the screen cycles them). Presentation only, this machine's own.
// Skipped from the old compositor: the cube probe, the HDR dome, the relit and the other materials, the sample files, the studio's UI.
#include "nightpic.h"

extern "C" {
#include "killframe.h"
#include "mesh.h"
#include "models.h"
#include "rm_png.h"
#include "nightplaylist.h"
#include "nightrec.h"
#include "nightpool.h"
#include "nightscene.h"
#include "nightsphere.h"
#include "nightshadow.h"
#include "nightvar.h"
#include "sm_path.h"
#include "stb_image.h"
#include "ui/results_pool.h"
}

#include <SDL3/SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

namespace {

constexpr int CW = 960, CH = 720;            // the canvas: 4:3
constexpr int SW = 480, SH = 360, SLV = 7;   // the backdrop's frame (4:3) and its mips (480 240 120 60 30 15 8)
constexpr u32 SHOT_T = VICTORY_FRAME_HOLD_TICKS / 2;   // the results tick the scene is framed at (mid push-in)

f32 clamp01(f32 v) { return v < 0.0F ? 0.0F : v > 1.0F ? 1.0F : v; }
f32 clampf(f32 v, f32 a, f32 b) { return v < a ? a : v > b ? b : v; }
f32 mixf(f32 a, f32 b, f32 t) { return a + (b - a) * t; }
f32 srgb_enc(f32 v)
{
    v = clamp01(v);
    return v <= 0.0031308F ? v * 12.92F : 1.055F * powf(v, 1.0F / 2.4F) - 0.055F;
}

struct Img {
    int w = 0, h = 0;
    std::vector<u8> px;   // RGBA8, straight, rows top-down
};

// What the bump-reflect material reads: the fighters' eye-space normals and the backdrop (the stage as the kill frame's camera saw it).
struct Probe {
    int w = 0, h = 0;
    std::vector<s8> n;       // w*h*3, eye space, x127
    int sw = 0, sh_ = 0;
    std::vector<u8> scol;    // sw*sh_*3, display-referred
    bool has_ss = false;
    std::vector<f32> sm[SLV];   // the backdrop's linear mips (rgb)
    int smw[SLV] = { 0 }, smh[SLV] = { 0 };
};

enum { L_FILL, L_IMAGE, L_KO };
const char *const kBlend[] = { "normal", "multiply", "screen", "add", "overlay", "difference" };
const char *const kMatchKey[] = { "off", "transfer", "histogram", "exposure", "levels", "local" };
const char *const kTone[] = { "none", "grayscale", "duotone", "threshold", "halftone" };

struct Layer {
    int kind = L_IMAGE;
    bool on = true;
    char name[32] = "layer";
    char src[64] = "";            // an image's stock name, a kill frame's sample name ("": the first)
    f32 c1[3] = { 0.06F, 0.06F, 0.08F }, c2[3] = { 0.2F, 0.2F, 0.3F };   // a fill's gradient; a duotone's dark and light
    f32 angle = 90.0F;            // a fill's gradient direction
    f32 x = 0.5F, y = 0.5F, scale = 1.0F, rot = 0.0F;
    bool flip = false, contain = false;
    f32 opacity = 1.0F;
    int blend = 0, mask = 0;
    int tone = 0;
    f32 posterize = 0.0F;         // levels (0: off)
    f32 contrast = 1.0F, bright = 0.0F, thresh = 0.5F, dot = 9.0F, dot_angle = 45.0F;
    f32 outline = 0.0F, ocol[3] = { 1, 1, 1 };
    f32 shx = 0.0F, shy = 0.0F, shop = 0.0F, shcol[3] = { 0, 0, 0 };
    // a kill frame's material: 0 the studio-lit fighters as the victory screen draws them, 1 the stage probe's: every material
    // replaced by a plain surface lit by the match's stage (a cube of it seen from the fighters)
    int material = 0;   // 0 studio lit, 1 stage probe (cube), 2 screen space, 3 HDR dome
    // the bump-reflect material (4): the backdrop of the frame the picture was taken from, shown inside the fighters, displaced by their shiny bump
    f32 b_amt = 1.0F, b_bump = 1.0F, b_blur = 4.0F, b_disp = 0.15F, b_spec = 0.8F, b_rim = 0.45F, b_sat = 1.2F, b_lens = 0.0F, b_shin = 48.0F;
    bool b_flip = false;
    f32 p_chroma = 0.0F;   // the metal cap's hold on the stage's own colour and contrast (1: the cap is only a mirror; 0: the washed silver-blue one)
    // how a kill frame's tones are fitted to the picture under it (the layers below): kMatch, strength
    int match = 0;
    int moment = 0;               // a kill frame's moment of its hit: 0 before, 1 impact, 2 after (the sample's name + nothing, i, a)
    f32 match_amt = 1.0F;
    f32 p_auto = 1.0F, p_expo = 1.0F, p_diff = 1.0F, p_refl = 1.0F, p_rough = 0.35F, p_metal = 0.0F, p_tint = 0.0F, p_cap = 0.0F;   // p_cap: the Mario 64 metal cap's mirror (below)
};

// The look over the whole composite (the preset's keys: a film negative and its scan, bumperstudio's port of tools/analogsim).
struct Post {
    int preset = 0;                 // an index into kPosts: 0 none
    f32 amount = 1.0F, halation = 0.22F, halo_r = 7.0F, grain = 0.05F, grain_size = 0.9F, soft = 1.0F, sharp = 0.6F, weave = 0.35F, lift = 0.012F,
        toe = 1.0F, shoulder = 1.0F, xtalk = 1.0F;
    f32 edge_blur = 0.0F, edge_start = 0.4F, vignette = 0.0F;   // the lens: blur (px at the corners) growing outward from where it starts (0 centre .. 1 corner), and a darkening
};

// The film looks: each sets every key (the sliders then move them). 0 is no look.
struct PostPreset { const char *name; const char *key; Post p; };
Post mkpost(int preset, f32 halation, f32 halo_r, f32 grain, f32 grain_size, f32 soft, f32 sharp, f32 weave, f32 lift, f32 toe, f32 shoulder, f32 xtalk, f32 edge_blur,
            f32 edge_start, f32 vignette)
{
    Post q;
    q.preset = preset, q.halation = halation, q.halo_r = halo_r, q.grain = grain, q.grain_size = grain_size, q.soft = soft, q.sharp = sharp, q.weave = weave,
    q.lift = lift, q.toe = toe, q.shoulder = shoulder, q.xtalk = xtalk, q.edge_blur = edge_blur, q.edge_start = edge_start, q.vignette = vignette;
    return q;
}
const PostPreset kPosts[] = {
    { "none", "none", mkpost(0, 0.22F, 7, 0.05F, 0.9F, 1, 0.6F, 0.35F, 0.012F, 1, 1, 1, 0, 0.4F, 0) },
    { "film (the first)", "film", mkpost(1, 0.22F, 7, 0.05F, 0.9F, 1, 0.6F, 0.35F, 0.012F, 1, 1, 1, 0, 0.4F, 0) },
    { "soft edges, fine grain", "soft_edges", mkpost(2, 0.2F, 8, 0.022F, 0.7F, 1.1F, 0.35F, 0.25F, 0.014F, 1, 1, 1, 3.2F, 0.35F, 0.15F) },
    { "dreamy", "dreamy", mkpost(3, 0.42F, 12, 0.018F, 0.7F, 1.45F, 0.2F, 0.2F, 0.022F, 1.1F, 0.9F, 1.2F, 5.5F, 0.25F, 0.2F) },
    { "fine grain 50", "fine_50", mkpost(4, 0.12F, 6, 0.012F, 0.55F, 0.8F, 0.5F, 0.15F, 0.008F, 1, 1.1F, 0.8F, 2.0F, 0.5F, 0.1F) },
    { "faded 70s print", "faded_70s", mkpost(5, 0.3F, 10, 0.028F, 0.9F, 1.25F, 0.3F, 0.3F, 0.04F, 1.5F, 0.8F, 2.0F, 4.0F, 0.3F, 0.3F) },
    { "lens falloff", "lens", mkpost(6, 0.25F, 9, 0.016F, 0.65F, 1.0F, 0.4F, 0.2F, 0.012F, 1, 1, 1, 6.5F, 0.4F, 0.35F) },
};
constexpr int kNPosts = (int)(sizeof kPosts / sizeof kPosts[0]);
int post_by_key(const char *k)
{
    for (int i = 0; i < kNPosts; i++)
        if (!strcmp(k, kPosts[i].key)) return i;
    return !strcmp(k, "film") ? 1 : 0;
}

// --- the backdrop frame's mips --------------------------------------------------------------------------------------------
void probe_prepare_ss(Probe &p)
{
    if (!p.has_ss) return;
    p.smw[0] = p.sw, p.smh[0] = p.sh_;
    p.sm[0].resize((size_t)p.sw * p.sh_ * 3);
    for (size_t i = 0; i < p.sm[0].size(); i++) p.sm[0][i] = powf((f32)p.scol[i] / 255.0F, 2.2F);
    for (int l = 1; l < SLV; l++) {
        p.smw[l] = std::max(1, p.smw[l - 1] / 2), p.smh[l] = std::max(1, p.smh[l - 1] / 2);
        p.sm[l].assign((size_t)p.smw[l] * p.smh[l] * 3, 0.0F);
        for (int y = 0; y < p.smh[l]; y++)
            for (int x = 0; x < p.smw[l]; x++)
                for (int c = 0; c < 3; c++) {
                    f32 a = 0;
                    for (int j = 0; j < 2; j++)
                        for (int i = 0; i < 2; i++) {
                            const int xx = std::min(x * 2 + i, p.smw[l - 1] - 1), yy = std::min(y * 2 + j, p.smh[l - 1] - 1);
                            a += p.sm[l - 1][((size_t)yy * p.smw[l - 1] + (size_t)xx) * 3 + (size_t)c];
                        }
                    p.sm[l][((size_t)y * p.smw[l] + (size_t)x) * 3 + (size_t)c] = a * 0.25F;
                }
    }
}

// The stage frame (linear) at screen position (u, v) (0..1, edges clamped) at mip level lvl, trilinear.
void ss_tex(const Probe &p, f32 u, f32 v, f32 lvl, f32 *out)
{
    lvl = clampf(lvl, 0.0F, (f32)(SLV - 1));
    const int l0 = (int)lvl, l1 = std::min(l0 + 1, SLV - 1);
    const f32 lt = lvl - (f32)l0;
    f32 a[3] = { 0, 0, 0 };
    for (int pass = 0; pass < 2; pass++) {
        const int l = pass ? l1 : l0;
        const f32 wgt = pass ? lt : 1.0F - lt;
        if (wgt <= 0.0F) continue;
        const int W = p.smw[l], H = p.smh[l];
        const f32 fx = clampf(u * (f32)W - 0.5F, 0.0F, (f32)(W - 1)), fy = clampf(v * (f32)H - 0.5F, 0.0F, (f32)(H - 1));
        const int x0 = (int)fx, y0 = (int)fy, x1 = std::min(x0 + 1, W - 1), y1 = std::min(y0 + 1, H - 1);
        const f32 tx = fx - (f32)x0, ty = fy - (f32)y0;
        for (int c = 0; c < 3; c++) {
            auto T = [&](int x, int y) { return p.sm[l][((size_t)y * W + (size_t)x) * 3 + (size_t)c]; };
            a[c] += wgt * ((T(x0, y0) * (1 - tx) + T(x1, y0) * tx) * (1 - ty) + (T(x0, y1) * (1 - tx) + T(x1, y1) * tx) * ty);
        }
    }
    out[0] = a[0], out[1] = a[1], out[2] = a[2];
}

// --- the bump-reflect material ---------------------------------------------------------------------------------------------------
// A 2D fake reflection. The stage as the kill frame's own camera saw it (the probe's screen-space frame: the backdrop right behind the
// fighters) is shown inside the fighters' silhouette, displaced by a bump map taken from the fighters rendered shiny: a height from their
// normals (a bulge: what faces the camera is high) and a lit version (a key light and a rim); the normal's own push plus the blurred
// height's gradient move where each pixel looks into the backdrop, as a glass bead or a chrome blob would; the highlights and a Fresnel rim
// of the shiny render go on top. At zero displacement the fighters show the backdrop exactly as it was behind them.

// A running-sum box blur of one plane (edges clamped).
void box_plane(std::vector<f32> &a, int W, int H, int r)
{
    if (r < 1) return;
    std::vector<f32> line((size_t)std::max(W, H));
    for (int pass = 0; pass < 2; pass++) {
        const int n = pass ? H : W, lines = pass ? W : H;
        for (int ln = 0; ln < lines; ln++) {
            auto at = [&](int i) -> f32 & { return pass ? a[(size_t)i * W + ln] : a[(size_t)ln * W + i]; };
            for (int i = 0; i < n; i++) line[(size_t)i] = at(i);
            f32 sum = 0;
            for (int i = -r; i <= r; i++) sum += line[(size_t)std::min(std::max(i, 0), n - 1)];
            const f32 inv = 1.0F / (f32)(2 * r + 1);
            for (int i = 0; i < n; i++) {
                at(i) = sum * inv;
                sum += line[(size_t)std::min(i + r + 1, n - 1)] - line[(size_t)std::max(i - r, 0)];
            }
        }
    }
}

std::shared_ptr<Img> bump_for(const Img &s, const Probe &p, const Layer &l)
{
    const int W = s.w, H = s.h;
    auto o = std::make_shared<Img>();
    o->w = W, o->h = H;
    o->px = s.px;
    // the normals smoothed over the neighbours that face about the same way (the layer isn't anti-aliased)
    std::vector<f32> N((size_t)W * H * 3, 0.0F);
    std::vector<f32> cov((size_t)W * H, 0.0F);
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            const s8 *c0 = &p.n[((size_t)y * W + x) * 3];
            const f32 a0[3] = { (f32)c0[0] / 127.0F, (f32)c0[1] / 127.0F, (f32)c0[2] / 127.0F };
            const f32 l0 = sqrtf(a0[0] * a0[0] + a0[1] * a0[1] + a0[2] * a0[2]);
            if (l0 < 0.5F || s.px[((size_t)y * W + x) * 4 + 3] < 128) continue;
            f32 acc[3] = { 0, 0, 0 };
            for (int j = -2; j <= 2; j++)
                for (int i = -2; i <= 2; i++) {
                    const int xx = x + i, yy = y + j;
                    if (xx < 0 || yy < 0 || xx >= W || yy >= H) continue;
                    const s8 *c1 = &p.n[((size_t)yy * W + xx) * 3];
                    const f32 b[3] = { (f32)c1[0] / 127.0F, (f32)c1[1] / 127.0F, (f32)c1[2] / 127.0F };
                    const f32 l1 = sqrtf(b[0] * b[0] + b[1] * b[1] + b[2] * b[2]);
                    if (l1 < 0.5F || (a0[0] * b[0] + a0[1] * b[1] + a0[2] * b[2]) / (l0 * l1) < 0.8F) continue;
                    for (int k = 0; k < 3; k++) acc[k] += b[k] / l1;
                }
            const f32 al = sqrtf(acc[0] * acc[0] + acc[1] * acc[1] + acc[2] * acc[2]);
            if (al < 1e-4F) continue;
            for (int k = 0; k < 3; k++) N[((size_t)y * W + x) * 3 + (size_t)k] = acc[k] / al;
            cov[(size_t)y * W + x] = 1.0F;
        }
    // the shiny render: a key light from the upper left front, a rim from behind and the right; the height is a bulge plus the lit shape
    f32 L1[3] = { -0.45F, 0.6F, 0.66F }, L2[3] = { 0.7F, 0.15F, -0.7F };
    for (f32 *L : { L1, L2 }) {
        const f32 ln = 1.0F / sqrtf(L[0] * L[0] + L[1] * L[1] + L[2] * L[2]);
        L[0] *= ln, L[1] *= ln, L[2] *= ln;
    }
    f32 Hh[3] = { L1[0], L1[1], L1[2] + 1.0F };
    {
        const f32 hn = 1.0F / sqrtf(Hh[0] * Hh[0] + Hh[1] * Hh[1] + Hh[2] * Hh[2]);
        Hh[0] *= hn, Hh[1] *= hn, Hh[2] *= hn;
    }
    std::vector<f32> ht((size_t)W * H, 0.0F), wgt = cov;
    for (size_t i = 0; i < ht.size(); i++) {
        if (cov[i] == 0.0F) continue;
        const f32 *n = &N[i * 3];
        ht[i] = 0.7F * n[2] + 0.5F * fmaxf(n[0] * L1[0] + n[1] * L1[1] + n[2] * L1[2], 0.0F);
    }
    // the height blurred over the fighters only (weights: coverage), so the silhouette doesn't dip
    for (size_t i = 0; i < ht.size(); i++) ht[i] *= wgt[i];
    const int br = std::max(0, (int)lroundf(l.b_blur));
    box_plane(ht, W, H, br), box_plane(ht, W, H, br);
    box_plane(wgt, W, H, br), box_plane(wgt, W, H, br);
    for (size_t i = 0; i < ht.size(); i++) ht[i] = wgt[i] > 1e-4F ? ht[i] / wgt[i] : 0.0F;
    // the fighters' own local centre (a heavy blur of where they are), for the magnifier
    std::vector<f32> cx((size_t)W * H, 0.0F), cy((size_t)W * H, 0.0F), ca = cov;
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) cx[(size_t)y * W + x] = cov[(size_t)y * W + x] * (f32)x, cy[(size_t)y * W + x] = cov[(size_t)y * W + x] * (f32)y;
    if (l.b_lens != 0.0F) {
        for (int k = 0; k < 2; k++) box_plane(cx, W, H, 50), box_plane(cy, W, H, 50), box_plane(ca, W, H, 50);
    }
    const f32 sgn = l.b_flip ? -1.0F : 1.0F, sc_px = (f32)W / 960.0F;
    const f32 lvl = clampf(l.p_rough * 4.0F, 0.0F, 4.0F);
    const f32 gain = l.p_expo;
    // the backdrop's mean colour (for the rim's tint)
    f32 mean[3];
    ss_tex(p, 0.5F, 0.5F, 6.0F, mean);
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            const size_t i = (size_t)y * W + x;
            if (cov[i] == 0.0F) continue;
            const f32 *n = &N[i * 3];
            // the bump: the height's gradient (neighbours outside the fighters count as the centre's own height)
            auto hv = [&](int xx, int yy) {
                xx = std::min(std::max(xx, 0), W - 1), yy = std::min(std::max(yy, 0), H - 1);
                return cov[(size_t)yy * W + xx] != 0.0F ? ht[(size_t)yy * W + xx] : ht[i];
            };
            const f32 gx = (hv(x + 1, y) - hv(x - 1, y)) * 0.5F, gy = (hv(x, y + 1) - hv(x, y - 1)) * 0.5F;
            f32 dx = n[0] * l.b_amt * 45.0F * sc_px + gx * l.b_bump * 700.0F * sc_px, dy = -n[1] * l.b_amt * 45.0F * sc_px + gy * l.b_bump * 700.0F * sc_px;
            dx *= sgn, dy *= sgn;
            f32 px = (f32)x + 0.5F + dx, py = (f32)y + 0.5F + dy;
            if (l.b_lens != 0.0F && ca[i] > 1e-3F) {   // a magnifier: look at what is nearer the local centre (lens > 0) or farther (< 0)
                const f32 mx = cx[i] / ca[i] + 0.5F, my = cy[i] / ca[i] + 0.5F;
                px = mx + (px - mx) * (1.0F - l.b_lens), py = my + (py - my) * (1.0F - l.b_lens);
            }
            f32 col[3];
            for (int c = 0; c < 3; c++) {   // dispersion: each channel looks a little farther along the push
                const f32 k = 1.0F + l.b_disp * (f32)(c - 1) * 1.6F;
                const f32 qx = (f32)x + 0.5F + (px - (f32)x - 0.5F) * k, qy = (f32)y + 0.5F + (py - (f32)y - 0.5F) * k;
                f32 t[3];
                ss_tex(p, clampf(qx / (f32)W, 0.0F, 1.0F), clampf(qy / (f32)H, 0.0F, 1.0F), lvl, t);
                col[c] = t[c];
            }
            // colour: the saturation boosted about the luminance, the cap's silver cast, the exposure
            const f32 ly = 0.2126F * col[0] + 0.7152F * col[1] + 0.0722F * col[2];
            const f32 silver[3] = { 0.80F, 0.88F, 1.0F };
            for (int c = 0; c < 3; c++) {
                f32 v = ly + (col[c] - ly) * l.b_sat;
                v = mixf(v, (ly + (v - ly) * mixf(0.45F, 1.0F, clamp01(l.p_chroma))) * silver[c], clamp01(l.p_cap));
                col[c] = fmaxf(v, 0.0F) * gain;
            }
            // the shiny render's highlights: the key's Blinn-Phong, the rim light's softer one, and a Fresnel rim in the backdrop's own light
            const f32 nh = fmaxf(n[0] * Hh[0] + n[1] * Hh[1] + n[2] * Hh[2], 0.0F);
            const f32 h2[3] = { L2[0], L2[1], L2[2] + 1.0F };
            const f32 h2n = 1.0F / sqrtf(h2[0] * h2[0] + h2[1] * h2[1] + h2[2] * h2[2]);
            const f32 nh2 = fmaxf((n[0] * h2[0] + n[1] * h2[1] + n[2] * h2[2]) * h2n, 0.0F);
            const f32 spec = (powf(nh, l.b_shin) + 0.35F * powf(nh2, l.b_shin * 0.5F)) * l.b_spec;
            const f32 fr = powf(1.0F - clamp01(n[2]), 3.0F) * l.b_rim;
            for (int c = 0; c < 3; c++) {
                f32 v = col[c] + spec + fr * (0.35F + 0.65F * mean[c] / fmaxf(0.2126F * mean[0] + 0.7152F * mean[1] + 0.0722F * mean[2], 0.02F) * 0.5F);
                v = v < 0.8F ? v : 0.8F + 0.2F * tanhf((v - 0.8F) / 0.2F);   // (a soft shoulder: highlights roll off instead of clipping)
                o->px[i * 4 + (size_t)c] = (u8)(srgb_enc(clamp01(v)) * 255.0F + 0.5F);
            }
        }
    return o;
}


// --- the saved look (data/victory/bumper.toml) -----------------------------------------------------------------------------
int name_index(const char *const *names, int n, const char *v)
{
    for (int i = 0; i < n; i++)
        if (!strcmp(names[i], v)) return i;
    return 0;
}

void arr3(const char *v, f32 *o)
{
    float a, b, c;
    if (sscanf(v, " [ %f , %f , %f", &a, &b, &c) == 3) o[0] = a, o[1] = b, o[2] = c;
}

bool load_stack(const char *path, std::vector<Layer> &layers, Post &post)
{
    size_t n = 0;
    char *txt = (char *)SDL_LoadFile(path, &n);
    if (!txt) return false;
    layers.clear();
    post = Post();
    bool in_post = false;
    char *save = nullptr;
    for (char *ln = SDL_strtok_r(txt, "\n", &save); ln; ln = SDL_strtok_r(nullptr, "\n", &save)) {
        while (*ln == ' ') ln++;
        if (!strncmp(ln, "[[layer]]", 9)) {
            layers.push_back(Layer());
            in_post = false;
            continue;
        }
        if (!strncmp(ln, "[post]", 6)) {
            in_post = true;
            continue;
        }
        char *eq = strchr(ln, '=');
        if (!eq || (layers.empty() && !in_post) || *ln == '#') continue;
        *eq = 0;
        char *k = ln, *v = eq + 1;
        for (char *e = eq - 1; e >= k && *e == ' '; e--) *e = 0;
        while (*v == ' ') v++;
        std::string sv = v;
        if (!sv.empty() && sv.front() == '"') sv = sv.substr(1, sv.rfind('"') == 0 ? 0 : sv.rfind('"') - 1);
        const f32 f = (f32)atof(v);
        if (in_post) {
            Post &q = post;
            if (!strcmp(k, "preset")) q.preset = post_by_key(sv.c_str());
            else if (!strcmp(k, "edge_blur")) q.edge_blur = f;
            else if (!strcmp(k, "edge_start")) q.edge_start = f;
            else if (!strcmp(k, "vignette")) q.vignette = f;
            else if (!strcmp(k, "amount")) q.amount = f;
            else if (!strcmp(k, "halation")) q.halation = f;
            else if (!strcmp(k, "halo_r")) q.halo_r = f;
            else if (!strcmp(k, "grain")) q.grain = f;
            else if (!strcmp(k, "grain_size")) q.grain_size = f;
            else if (!strcmp(k, "soft")) q.soft = f;
            else if (!strcmp(k, "sharp")) q.sharp = f;
            else if (!strcmp(k, "weave")) q.weave = f;
            else if (!strcmp(k, "lift")) q.lift = f;
            else if (!strcmp(k, "toe")) q.toe = f;
            else if (!strcmp(k, "shoulder")) q.shoulder = f;
            else if (!strcmp(k, "xtalk")) q.xtalk = f;
            continue;
        }
        Layer &l = layers.back();
        if (!strcmp(k, "kind")) l.kind = sv == "fill" ? L_FILL : sv == "ko" ? L_KO : L_IMAGE;
        else if (!strcmp(k, "name")) snprintf(l.name, sizeof l.name, "%s", sv.c_str());
        else if (!strcmp(k, "src")) snprintf(l.src, sizeof l.src, "%s", sv.c_str());
        else if (!strcmp(k, "on")) l.on = f != 0.0F;
        else if (!strcmp(k, "c1")) arr3(v, l.c1);
        else if (!strcmp(k, "c2")) arr3(v, l.c2);
        else if (!strcmp(k, "angle")) l.angle = f;
        else if (!strcmp(k, "x")) l.x = f;
        else if (!strcmp(k, "y")) l.y = f;
        else if (!strcmp(k, "scale")) l.scale = f;
        else if (!strcmp(k, "rot")) l.rot = f;
        else if (!strcmp(k, "flip")) l.flip = f != 0.0F;
        else if (!strcmp(k, "contain")) l.contain = f != 0.0F;
        else if (!strcmp(k, "opacity")) l.opacity = f;
        else if (!strcmp(k, "blend")) l.blend = name_index(kBlend, 6, sv.c_str());
        else if (!strcmp(k, "mask")) l.mask = (int)f;
        else if (!strcmp(k, "tone")) l.tone = name_index(kTone, 5, sv.c_str());
        else if (!strcmp(k, "posterize")) l.posterize = f;
        else if (!strcmp(k, "contrast")) l.contrast = f;
        else if (!strcmp(k, "bright")) l.bright = f;
        else if (!strcmp(k, "thresh")) l.thresh = f;
        else if (!strcmp(k, "dot")) l.dot = f;
        else if (!strcmp(k, "dot_angle")) l.dot_angle = f;
        else if (!strcmp(k, "match")) l.match = name_index(kMatchKey, 6, sv.c_str());
        else if (!strcmp(k, "match_amount")) l.match_amt = f;
        else if (!strcmp(k, "moment")) l.moment = f < 0 ? 0 : f > 2 ? 2 : (int)f;
        else if (!strcmp(k, "material")) l.material = sv == "bump_reflect" ? 4 : sv == "hdr_dome" ? 3 : sv == "screen_space" ? 2 : sv == "stage_probe";
        else if (!strcmp(k, "probe_auto")) l.p_auto = f;
        else if (!strcmp(k, "probe_exposure")) l.p_expo = f;
        else if (!strcmp(k, "probe_diffuse")) l.p_diff = f;
        else if (!strcmp(k, "probe_reflection")) l.p_refl = f;
        else if (!strcmp(k, "probe_roughness")) l.p_rough = f;
        else if (!strcmp(k, "probe_metal")) l.p_metal = f;
        else if (!strcmp(k, "probe_tint")) l.p_tint = f;
        else if (!strcmp(k, "probe_cap")) l.p_cap = f;
        else if (!strcmp(k, "probe_chroma")) l.p_chroma = f;
        else if (!strcmp(k, "bump_amount")) l.b_amt = f;
        else if (!strcmp(k, "bump_scale")) l.b_bump = f;
        else if (!strcmp(k, "bump_blur")) l.b_blur = f;
        else if (!strcmp(k, "bump_flip")) l.b_flip = f != 0.0F;
        else if (!strcmp(k, "bump_dispersion")) l.b_disp = f;
        else if (!strcmp(k, "bump_specular")) l.b_spec = f;
        else if (!strcmp(k, "bump_rim")) l.b_rim = f;
        else if (!strcmp(k, "bump_saturation")) l.b_sat = f;
        else if (!strcmp(k, "bump_lens")) l.b_lens = f;
        else if (!strcmp(k, "bump_shininess")) l.b_shin = f;
        else if (!strcmp(k, "outline")) l.outline = f;
        else if (!strcmp(k, "ocol")) arr3(v, l.ocol);
        else if (!strcmp(k, "shadow")) arr3(v, &l.shx);
        else if (!strcmp(k, "shadow_col")) arr3(v, l.shcol);
    }
    SDL_free(txt);
    for (Layer &l : layers)
        if (l.kind == L_IMAGE) l.src[0] = 0;   // the template: the image layer stays (a later image drops in) but its source is empty
    return !layers.empty();
}

// --- the compositor ----------------------------------------------------------------------------------------------------
struct Px { f32 r, g, b, a; };

Px sample(const Img &im, f32 u, f32 v)   // u, v in pixels of the image; bilinear on premultiplied colour
{
    u -= 0.5F, v -= 0.5F;
    const int x0 = (int)floorf(u), y0 = (int)floorf(v);
    const f32 fx = u - (f32)x0, fy = v - (f32)y0;
    f32 r = 0, g = 0, b = 0, a = 0;
    for (int j = 0; j < 2; j++)
        for (int i = 0; i < 2; i++) {
            const int x = std::min(std::max(x0 + i, 0), im.w - 1), y = std::min(std::max(y0 + j, 0), im.h - 1);
            const f32 wgt = (i ? fx : 1 - fx) * (j ? fy : 1 - fy);
            const u8 *p = &im.px[((size_t)y * im.w + x) * 4];
            const f32 pa = (f32)p[3] / 255.0F;
            r += wgt * pa * (f32)p[0] / 255.0F, g += wgt * pa * (f32)p[1] / 255.0F, b += wgt * pa * (f32)p[2] / 255.0F, a += wgt * pa;
        }
    if (a > 1e-5F) r /= a, g /= a, b /= a;
    return { r, g, b, a };
}

// The layer's raw picture on the canvas (straight alpha): its transform applied, no treatment.
// The image layer's picture: the night pool's image for this match (nightpool.h), or none (the template's empty slot).
const Img *g_layer_image = nullptr;

void raster(const Layer &l, const Img *ko, std::vector<Px> &buf)
{
    buf.assign((size_t)CW * CH, Px{ 0, 0, 0, 0 });
    if (l.kind == L_FILL) {
        const f32 ar = l.angle * 0.0174533F, dx = cosf(ar), dy = sinf(ar);
        const f32 span = fabsf(dx) * CW + fabsf(dy) * CH;
        for (int y = 0; y < CH; y++)
            for (int x = 0; x < CW; x++) {
                const f32 t = clamp01(0.5F + (((f32)x - CW * 0.5F) * dx + ((f32)y - CH * 0.5F) * dy) / span);
                buf[(size_t)y * CW + x] = { l.c1[0] + (l.c2[0] - l.c1[0]) * t, l.c1[1] + (l.c2[1] - l.c1[1]) * t, l.c1[2] + (l.c2[2] - l.c1[2]) * t, 1.0F };
            }
        return;
    }
    const Img *im = l.kind == L_KO ? ko : g_layer_image;   // (the image layer: the night pool's pick; none: nothing to draw)
    if (!im) return;
    const f32 cover = l.contain ? fminf((f32)CW / (f32)im->w, (f32)CH / (f32)im->h) : fmaxf((f32)CW / (f32)im->w, (f32)CH / (f32)im->h);
    const f32 sc = cover * (l.scale > 0.01F ? l.scale : 0.01F);
    const f32 cx = l.x * CW, cy = l.y * CH, rr = -l.rot * 0.0174533F, cs = cosf(rr), sn = sinf(rr);
    for (int y = 0; y < CH; y++)
        for (int x = 0; x < CW; x++) {
            const f32 dx = (f32)x + 0.5F - cx, dy = (f32)y + 0.5F - cy;
            f32 u = (dx * cs - dy * sn) / sc + (f32)im->w * 0.5F, v = (dx * sn + dy * cs) / sc + (f32)im->h * 0.5F;
            if (l.flip) u = (f32)im->w - u;
            if (u < 0 || v < 0 || u >= (f32)im->w || v >= (f32)im->h) continue;
            buf[(size_t)y * CW + x] = sample(*im, u, v);
        }
}

f32 luma(const Px &p) { return 0.299F * p.r + 0.587F * p.g + 0.114F * p.b; }

void treat(const Layer &l, std::vector<Px> &buf)
{
    if (l.tone == 0 && l.posterize <= 0.0F && l.contrast == 1.0F && l.bright == 0.0F) return;
    const f32 ar = l.dot_angle * 0.0174533F, ca = cosf(ar), sa = sinf(ar), cell = l.dot > 2.0F ? l.dot : 2.0F;
    for (int y = 0; y < CH; y++)
        for (int x = 0; x < CW; x++) {
            Px &p = buf[(size_t)y * CW + x];
            if (p.a <= 0.0F) continue;
            p.r = (p.r - 0.5F) * l.contrast + 0.5F + l.bright, p.g = (p.g - 0.5F) * l.contrast + 0.5F + l.bright, p.b = (p.b - 0.5F) * l.contrast + 0.5F + l.bright;
            p.r = clamp01(p.r), p.g = clamp01(p.g), p.b = clamp01(p.b);
            const f32 lm = luma(p);
            switch (l.tone) {
            case 1: p.r = p.g = p.b = lm; break;
            case 2: p.r = l.c1[0] + (l.c2[0] - l.c1[0]) * lm, p.g = l.c1[1] + (l.c2[1] - l.c1[1]) * lm, p.b = l.c1[2] + (l.c2[2] - l.c1[2]) * lm; break;
            case 3: {
                const bool hi = lm >= l.thresh;
                const f32 *c = hi ? l.c2 : l.c1;
                p.r = c[0], p.g = c[1], p.b = c[2];
                break;
            }
            case 4: {   // dots on a turned grid: the dark parts' dots grow
                const f32 gx = ((f32)x * ca + (f32)y * sa) / cell, gy = (-(f32)x * sa + (f32)y * ca) / cell;
                const f32 fx = gx - floorf(gx) - 0.5F, fy = gy - floorf(gy) - 0.5F;
                const f32 rad = sqrtf(clamp01(1.0F - lm)) * 0.7071F;
                const bool in = sqrtf(fx * fx + fy * fy) < rad;
                const f32 *c = in ? l.c1 : l.c2;
                p.r = c[0], p.g = c[1], p.b = c[2];
                break;
            }
            default: break;
            }
            if (l.posterize >= 2.0F) {
                const f32 n = l.posterize - 1.0F;
                p.r = floorf(p.r * n + 0.5F) / n, p.g = floorf(p.g * n + 0.5F) / n, p.b = floorf(p.b * n + 0.5F) / n;
            }
        }
}

// Distance (pixels, chamfer 3-4) from each pixel to the nearest pixel whose alpha is at least a half; 0 on those.
void distance(const std::vector<Px> &buf, std::vector<f32> &d, f32 cap)
{
    d.assign((size_t)CW * CH, cap + 1.0F);
    for (size_t i = 0; i < d.size(); i++)
        if (buf[i].a >= 0.5F) d[i] = 0.0F;
    auto at = [&](int x, int y) -> f32 & { return d[(size_t)y * CW + x]; };
    for (int y = 0; y < CH; y++)
        for (int x = 0; x < CW; x++) {
            f32 &c = at(x, y);
            if (x > 0) c = fminf(c, at(x - 1, y) + 1.0F);
            if (y > 0) {
                c = fminf(c, at(x, y - 1) + 1.0F);
                if (x > 0) c = fminf(c, at(x - 1, y - 1) + 1.4142F);
                if (x + 1 < CW) c = fminf(c, at(x + 1, y - 1) + 1.4142F);
            }
        }
    for (int y = CH - 1; y >= 0; y--)
        for (int x = CW - 1; x >= 0; x--) {
            f32 &c = at(x, y);
            if (x + 1 < CW) c = fminf(c, at(x + 1, y) + 1.0F);
            if (y + 1 < CH) {
                c = fminf(c, at(x, y + 1) + 1.0F);
                if (x + 1 < CW) c = fminf(c, at(x + 1, y + 1) + 1.4142F);
                if (x > 0) c = fminf(c, at(x - 1, y + 1) + 1.4142F);
            }
        }
}

f32 blendc(int mode, f32 b, f32 s)
{
    switch (mode) {
    case 1: return b * s;
    case 2: return 1.0F - (1.0F - b) * (1.0F - s);
    case 3: return fminf(1.0F, b + s);
    case 4: return b < 0.5F ? 2.0F * b * s : 1.0F - 2.0F * (1.0F - b) * (1.0F - s);
    case 5: return fabsf(b - s);
    default: return s;
    }
}


// --- fitting the fighters' tones to the picture under them -----------------------------------------------------------------
// The kill frame's colours are the game's (studio lit); a stock photo has its own white, black and cast. The modes below
// move the fighters toward the backdrop's (the layers under them): their statistics, their range, their light.

f32 s2lin(f32 v) { return v <= 0.04045F ? v / 12.92F : powf((v + 0.055F) / 1.055F, 2.4F); }
f32 lin2s(f32 v)
{
    v = clamp01(v);
    return v <= 0.0031308F ? v * 12.92F : 1.055F * powf(v, 1.0F / 2.4F) - 0.055F;
}
struct Lab { f32 L, a, b; };
Lab to_lab(f32 r, f32 g, f32 b)   // display colour -> Oklab
{
    r = s2lin(r), g = s2lin(g), b = s2lin(b);
    const f32 l = cbrtf(0.4122214708F * r + 0.5363325363F * g + 0.0514459929F * b), m = cbrtf(0.2119034982F * r + 0.6806995451F * g + 0.1073969566F * b),
              q = cbrtf(0.0883024619F * r + 0.2817188376F * g + 0.6299787005F * b);
    return { 0.2104542553F * l + 0.7936177850F * m - 0.0040720468F * q, 1.9779984951F * l - 2.4285922050F * m + 0.4505937099F * q,
             0.0259040371F * l + 0.7827717662F * m - 0.8086757660F * q };
}
void from_lab(const Lab &c, f32 *o)
{
    const f32 l = c.L + 0.3963377774F * c.a + 0.2158037573F * c.b, m = c.L - 0.1055613458F * c.a - 0.0638541728F * c.b, q = c.L - 0.0894841775F * c.a - 1.2914855480F * c.b;
    const f32 l3 = l * l * l, m3 = m * m * m, q3 = q * q * q;
    o[0] = lin2s(4.0767416621F * l3 - 3.3077115913F * m3 + 0.2309699292F * q3);
    o[1] = lin2s(-1.2684380046F * l3 + 2.6097574011F * m3 - 0.3413193965F * q3);
    o[2] = lin2s(-0.0041960863F * l3 - 0.7034186147F * m3 + 1.7076147010F * q3);
}

// A running-sum box blur on the colour of an image (edges clamped), and a gaussian from three of them.
void box1(std::vector<Px> &b, int r, bool horiz)
{
    if (r < 1) return;
    const int n = horiz ? CW : CH, lines = horiz ? CH : CW;
    std::vector<Px> line((size_t)n);
    for (int ln = 0; ln < lines; ln++) {
        auto at = [&](int i) -> Px & { return horiz ? b[(size_t)ln * CW + i] : b[(size_t)i * CW + ln]; };
        for (int i = 0; i < n; i++) line[(size_t)i] = at(i);
        f32 sr = 0, sg = 0, sb = 0;
        for (int i = -r; i <= r; i++) {
            const Px &q = line[(size_t)std::min(std::max(i, 0), n - 1)];
            sr += q.r, sg += q.g, sb += q.b;
        }
        const f32 inv = 1.0F / (f32)(2 * r + 1);
        for (int i = 0; i < n; i++) {
            Px &o = at(i);
            o.r = sr * inv, o.g = sg * inv, o.b = sb * inv;
            const Px &add = line[(size_t)std::min(i + r + 1, n - 1)], &sub = line[(size_t)std::max(i - r, 0)];
            sr += add.r - sub.r, sg += add.g - sub.g, sb += add.b - sub.b;
        }
    }
}
void gauss(std::vector<Px> &b, f32 sigma)
{
    if (sigma < 0.4F) return;
    const int r = std::max(1, (int)lroundf((sqrtf(4.0F * sigma * sigma + 1.0F) - 1.0F) * 0.5F));
    for (int k = 0; k < 3; k++) box1(b, r, true), box1(b, r, false);
}

// The fighters (straight colour; alpha is their coverage) fitted to `bg`, the canvas under them, by the layer's mode.
void tone_match(const Layer &l, std::vector<Px> &fg, const std::vector<Px> &bg)
{
    if (l.match <= 0) return;
    const f32 amt = clamp01(l.match_amt);
    // statistics in Oklab: the fighters' over their covered pixels, the backdrop's over a subsample of the canvas
    double mf[3] = { 0, 0, 0 }, vf[3] = { 0, 0, 0 }, mb[3] = { 0, 0, 0 }, vb[3] = { 0, 0, 0 }, nf = 0, nb = 0;
    std::vector<f32> hf(256, 0.0F), hb(256, 0.0F);
    auto acc = [&](const Px &p, double *m, double *v, double &n, std::vector<f32> &h, f32 w) {
        const Lab c = to_lab(p.r, p.g, p.b);
        const double x[3] = { c.L, c.a, c.b };
        for (int k = 0; k < 3; k++) m[k] += x[k] * w, v[k] += x[k] * x[k] * w;
        n += w;
        h[(size_t)std::min(255, std::max(0, (int)(c.L * 255.0F)))] += w;
    };
    for (const Px &p : fg)
        if (p.a > 0.5F) acc(p, mf, vf, nf, hf, 1.0F);
    for (size_t i = 0; i < bg.size(); i += 7) acc(bg[i], mb, vb, nb, hb, 1.0F);
    if (nf < 16 || nb < 16) return;
    double sf[3], sb[3];
    for (int k = 0; k < 3; k++) {
        mf[k] /= nf, mb[k] /= nb;
        sf[k] = sqrt(std::max(1e-8, vf[k] / nf - mf[k] * mf[k])), sb[k] = sqrt(std::max(1e-8, vb[k] / nb - mb[k] * mb[k]));
    }
    // histograms to cumulative distributions
    std::vector<f32> cf(256), cb(256);
    f32 a = 0, b = 0;
    for (int i = 0; i < 256; i++) cf[(size_t)i] = a += hf[(size_t)i] / (f32)nf, cb[(size_t)i] = b += hb[(size_t)i] / (f32)nb;
    auto pct = [](const std::vector<f32> &c, f32 q) {
        for (int i = 0; i < 256; i++)
            if (c[(size_t)i] >= q) return (f32)i / 255.0F;
        return 1.0F;
    };
    // the backdrop's own blur for the local mode, its linear mean for the exposure mode
    std::vector<Px> loc;
    f32 bgl[3] = { 0, 0, 0 }, fgl[3] = { 0, 0, 0 };
    if (l.match == 5) {
        loc = bg;
        gauss(loc, 30.0F);
    }
    if (l.match == 3 || l.match == 5) {
        for (size_t i = 0; i < bg.size(); i += 7) bgl[0] += s2lin(bg[i].r), bgl[1] += s2lin(bg[i].g), bgl[2] += s2lin(bg[i].b);
        for (int k = 0; k < 3; k++) bgl[k] /= (f32)nb;
        for (const Px &p : fg)
            if (p.a > 0.5F) fgl[0] += s2lin(p.r), fgl[1] += s2lin(p.g), fgl[2] += s2lin(p.b);
        for (int k = 0; k < 3; k++) fgl[k] /= (f32)nf;
    }
    const f32 yb = 0.2126F * bgl[0] + 0.7152F * bgl[1] + 0.0722F * bgl[2], yf = 0.2126F * fgl[0] + 0.7152F * fgl[1] + 0.0722F * fgl[2];
    const f32 f0 = pct(cf, 0.02F), f1 = pct(cf, 0.98F), b0 = pct(cb, 0.02F), b1 = pct(cb, 0.98F);
    for (size_t i = 0; i < fg.size(); i++) {
        Px &p = fg[i];
        if (p.a <= 0.0F) continue;
        f32 o[3] = { p.r, p.g, p.b };
        Lab c = to_lab(p.r, p.g, p.b);
        switch (l.match) {
        case 1: {   // Reinhard's colour transfer in Oklab: the fighters' mean and spread become the backdrop's (the spread's gain capped)
            const f32 gl = clampf((f32)(sb[0] / sf[0]), 0.5F, 1.6F), gc = clampf((f32)(sqrt(sb[1] * sb[1] + sb[2] * sb[2]) / sqrt(sf[1] * sf[1] + sf[2] * sf[2])), 0.4F, 1.6F);
            Lab d = { (f32)(mb[0] + (c.L - mf[0]) * gl), (f32)(mb[1] + (c.a - mf[1]) * gc), (f32)(mb[2] + (c.b - mf[2]) * gc) };
            from_lab(d, o);
            break;
        }
        case 2: {   // the luminance histogram match: the fighters' lightness distribution becomes the backdrop's, the chroma follows
            const f32 q = cf[(size_t)std::min(255, std::max(0, (int)(c.L * 255.0F)))];
            f32 L2 = 1.0F;
            for (int k = 0; k < 256; k++)
                if (cb[(size_t)k] >= q) {
                    L2 = (f32)k / 255.0F;
                    break;
                }
            const f32 g = clampf(L2 / fmaxf(c.L, 0.05F), 0.4F, 2.0F);
            from_lab({ L2, c.a * g, c.b * g }, o);
            break;
        }
        case 3: {   // exposure and cast: the fighters' light level and white point moved to the backdrop's
            const f32 gain = powf(clampf(yb / fmaxf(yf, 1e-4F), 0.25F, 4.0F), 0.7F);
            for (int k = 0; k < 3; k++) {
                const f32 tint = powf(clampf((bgl[k] / fmaxf(yb, 1e-4F)) / (fgl[k] / fmaxf(yf, 1e-4F)), 0.6F, 1.6F), 0.6F);
                o[k] = lin2s(s2lin(o[k]) * gain * tint);
            }
            break;
        }
        case 4: {   // the fighters' black and white points mapped onto the backdrop's, a soft shoulder at the top
            const f32 x = (c.L - f0) / fmaxf(f1 - f0, 0.05F);
            const f32 y = x < 0.8F ? x : 0.8F + 0.2F * tanhf((x - 0.8F) / 0.2F);
            const f32 L2 = b0 + y * (b1 - b0), g = clampf(L2 / fmaxf(c.L, 0.05F), 0.4F, 2.0F);
            from_lab({ L2, c.a * g, c.b * g }, o);
            break;
        }
        case 5: {   // the light from the backdrop around them: each fighter pixel takes the local colour of what lies behind it
            const Px &q = loc[i];
            const f32 lc[3] = { s2lin(q.r), s2lin(q.g), s2lin(q.b) };
            for (int k = 0; k < 3; k++) {
                const f32 tint = clampf(lc[k] / fmaxf(bgl[k], 1e-4F), 0.6F, 1.6F);
                o[k] = lin2s(s2lin(o[k]) * (1.0F + (tint - 1.0F) * 0.7F) + lc[k] * 0.12F);
            }
            break;
        }
        default: break;
        }
        p.r += (o[0] - p.r) * amt, p.g += (o[1] - p.g) * amt, p.b += (o[2] - p.b) * amt;
    }
}

// --- the film look over the composite ------------------------------------------------------------------------------------------
// A port of tools/analogsim's film: halation, a toe and shoulder, dye cross-talk, grain, the dye layers' softness, gate weave, the
// scanner's sharpening. The canvas is 960 wide: the effects are sized for 1920 and scaled by half.

f32 hash3(int x, int y, int c, unsigned seed)
{
    unsigned h = (unsigned)x * 374761393u + (unsigned)y * 668265263u + (unsigned)c * 2147483647u + seed * 1274126177u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return (f32)(h & 0xFFFFFF) / 16777216.0F;
}
f32 gauss_noise(int x, int y, int c, unsigned seed)
{
    f32 s = 0;
    for (int k = 0; k < 4; k++) s += hash3(x, y, c, seed + (unsigned)k * 977u);
    return (s - 2.0F) * 1.7320508F;
}
f32 film_curve(f32 e, f32 contrast, f32 toe, f32 shoulder)
{
    e = fmaxf(e, 0.0F) * contrast;
    const f32 f = (e * (2.51F * e + 0.03F)) / (e * (2.43F * e + 0.59F) + 0.14F);
    const f32 t = e < 0.0F ? 0.0F : e > 0.5F ? 1.0F : (e / 0.5F) * (e / 0.5F) * (3.0F - 2.0F * e / 0.5F);
    const f32 w = toe + (shoulder - toe) * t;
    return e + (clamp01(f) - e) * clampf(w, 0.0F, 2.0F) * 0.5F;
}

void apply_film(std::vector<Px> &cv, const Post &q, unsigned seed)
{
    const f32 amt = q.amount, sc = 0.5F, k = clamp01(amt);
    const size_t N = cv.size();
    std::vector<Px> lin(N), out(N), hl(N);
    for (size_t i = 0; i < N; i++) lin[i] = { s2lin(cv[i].r), s2lin(cv[i].g), s2lin(cv[i].b), 1.0F };
    for (size_t i = 0; i < N; i++) {
        const f32 l = fmaxf(lin[i].r, fmaxf(lin[i].g, lin[i].b)), m = l < 0.5F ? 0.0F : l > 1.1F ? 1.0F : ((l - 0.5F) / 0.6F) * ((l - 0.5F) / 0.6F) * (3.0F - 2.0F * (l - 0.5F) / 0.6F);
        hl[i] = { lin[i].r * m, lin[i].g * m * 0.35F, lin[i].b * m * 0.08F, 1.0F };
    }
    gauss(hl, q.halo_r * sc);
    const f32 gam[3] = { 0.96F, 1.0F, 1.05F }, xt = 0.06F * q.xtalk * amt;
    for (size_t i = 0; i < N; i++) {
        const f32 d0 = film_curve(lin[i].r + hl[i].r * q.halation * amt, gam[0], q.toe, q.shoulder), d1 = film_curve(lin[i].g + hl[i].g * q.halation * amt, gam[1], q.toe, q.shoulder),
                  d2 = film_curve(lin[i].b + hl[i].b * q.halation * amt, gam[2], q.toe, q.shoulder);
        out[i] = { d0 * (1 - 2 * xt) + (d1 + d2) * xt, d1 * (1 - 2 * xt) + (d0 + d2) * xt, d2 * (1 - 2 * xt) + (d0 + d1) * xt, 1.0F };
    }
    if (q.edge_blur > 0.05F) {   // the lens: blurrier toward the edges (a copy blurred once, blended in by the distance from the middle: 0 at edge_start, 1 at a corner)
        std::vector<Px> bl = out;
        gauss(bl, q.edge_blur * sc * amt);
        const f32 hx = (f32)CW * 0.5F, hy = (f32)CH * 0.5F, rm = sqrtf(hx * hx + hy * hy);
        for (int y = 0; y < CH; y++)
            for (int x = 0; x < CW; x++) {
                const f32 rr = sqrtf(((f32)x - hx) * ((f32)x - hx) + ((f32)y - hy) * ((f32)y - hy)) / rm;
                f32 t = (rr - q.edge_start) / fmaxf(1.0F - q.edge_start, 0.05F);
                t = t < 0.0F ? 0.0F : t > 1.0F ? 1.0F : t * t * (3.0F - 2.0F * t);
                Px &o = out[(size_t)y * CW + x];
                const Px &b = bl[(size_t)y * CW + x];
                o.r += (b.r - o.r) * t, o.g += (b.g - o.g) * t, o.b += (b.b - o.b) * t;
            }
    }
    {   // grain: in the encoded value, clumped, strongest in the mid densities
        std::vector<Px> g(N);
        for (int y = 0; y < CH; y++)
            for (int x = 0; x < CW; x++) {
                const f32 common = gauss_noise(x, y, 3, seed);
                g[(size_t)y * CW + x] = { 0.6F * gauss_noise(x, y, 0, seed) + 0.4F * common, 0.6F * gauss_noise(x, y, 1, seed) + 0.4F * common,
                                          0.6F * gauss_noise(x, y, 2, seed) + 0.4F * common, 0 };
            }
        gauss(g, q.grain_size * sc * 0.6F);
        const f32 gain = q.grain * amt * 2.2F * 1.6F;   // (the blur takes the variance down: the gain makes up for it)
        for (size_t i = 0; i < N; i++) {
            f32 *o = &out[i].r;
            const f32 *n = &g[i].r;
            for (int c = 0; c < 3; c++) {
                const f32 d = lin2s(o[c]), w = 4.0F * d * (1.0F - d);
                o[c] = s2lin(clamp01(d + n[c] * gain * (0.2F + 0.8F * w)));
            }
        }
    }
    {   // the dye layers' own softness and the gate weave
        const f32 sg[3] = { 0.95F * q.soft * sc * amt, 0.75F * q.soft * sc * amt, 0.55F * q.soft * sc * amt };
        std::vector<Px> ch[3];
        for (int c = 0; c < 3; c++) {
            ch[c].resize(N);
            for (size_t i = 0; i < N; i++) {
                const f32 v = (&out[i].r)[c];
                ch[c][i] = { v, v, v, 1.0F };
            }
            gauss(ch[c], sg[c]);
        }
        const f32 wx = (hash3(0, 0, 9, seed) - 0.5F) * 2.0F * q.weave * amt * sc, wy = (hash3(1, 0, 9, seed) - 0.5F) * 2.0F * q.weave * amt * sc;
        for (int y = 0; y < CH; y++)
            for (int x = 0; x < CW; x++)
                for (int c = 0; c < 3; c++) {
                    const f32 u = (f32)x + 0.5F + wx - 0.5F, v = (f32)y + 0.5F + wy - 0.5F;
                    const int x0 = (int)floorf(u), y0 = (int)floorf(v);
                    const f32 fx = u - (f32)x0, fy = v - (f32)y0;
                    auto T = [&](int xx, int yy) { return ch[c][(size_t)std::min(std::max(yy, 0), CH - 1) * CW + (size_t)std::min(std::max(xx, 0), CW - 1)].r; };
                    (&out[(size_t)y * CW + x].r)[c] = (T(x0, y0) * (1 - fx) + T(x0 + 1, y0) * fx) * (1 - fy) + (T(x0, y0 + 1) * (1 - fx) + T(x0 + 1, y0 + 1) * fx) * fy;
                }
    }
    {   // the scanner's sharpening, and a lifted black
        std::vector<Px> bl = out;
        gauss(bl, 1.0F * sc);
        for (size_t i = 0; i < N; i++) {
            f32 *o = &out[i].r;
            const f32 *b = &bl[i].r;
            for (int c = 0; c < 3; c++) o[c] = (o[c] + (o[c] - b[c]) * q.sharp * amt) * (1.0F - q.lift * amt) + q.lift * amt;
        }
    }
    for (size_t i = 0; i < N; i++) {
        const f32 *o = &out[i].r, *s = &lin[i].r;
        f32 *d = &cv[i].r;
        const f32 px = (f32)(i % (size_t)CW) / (f32)CW - 0.5F, py = (f32)(i / (size_t)CW) / (f32)CH - 0.5F, vg = 1.0F - q.vignette * amt * clamp01((px * px + py * py) * 3.2F);
        for (int c = 0; c < 3; c++) d[c] = lin2s((s[c] + (o[c] - s[c]) * k) * vg);
    }
}

// The stack over a canvas: `layers` bottom to top under the post look; ko_alpha is the first kill frame's silhouette.
void render_stack(const std::vector<Layer> &layers, const Post &post, const Img *ko, std::vector<Px> &canvas, std::vector<f32> &ko_alpha)
{
    std::vector<Px> buf, over;
    std::vector<f32> dist;
    // the kill frame's silhouette (the first on kill frame layer: what the masks follow)
    ko_alpha.assign((size_t)CW * CH, 0.0F);
    for (const Layer &l : layers)
        if (l.on && l.kind == L_KO) {
            raster(l, ko, buf);
            for (size_t i = 0; i < buf.size(); i++) ko_alpha[i] = buf[i].a;
            break;
        }
    canvas.assign((size_t)CW * CH, Px{ 0.02F, 0.02F, 0.02F, 1.0F });
    for (const Layer &l : layers) {
        if (!l.on) continue;
        raster(l, ko, buf);
        treat(l, buf);
        if (l.kind == L_KO) tone_match(l, buf, canvas);
        const bool deco = l.kind != L_FILL && (l.outline > 0.0F || l.shop > 0.0F);
        if (deco) {
            if (l.outline > 0.0F) distance(buf, dist, l.outline);
            std::vector<Px> src;
            src.swap(buf);
            buf.assign(src.size(), Px{ 0, 0, 0, 0 });
            const int sx = (int)lroundf(l.shx), sy = (int)lroundf(l.shy);
            for (int y = 0; y < CH; y++)
                for (int x = 0; x < CW; x++) {
                    const size_t i = (size_t)y * CW + x;
                    Px o = { 0, 0, 0, 0 };
                    if (l.shop > 0.0F) {   // the hard shadow: the silhouette shifted (the outline's reach included)
                        const int qx = x - sx, qy = y - sy;
                        if (qx >= 0 && qy >= 0 && qx < CW && qy < CH) {
                            f32 a = src[(size_t)qy * CW + qx].a;
                            if (l.outline > 0.0F) a = fmaxf(a, clamp01(l.outline + 0.5F - dist[(size_t)qy * CW + qx]));
                            o = { l.shcol[0], l.shcol[1], l.shcol[2], a * l.shop };
                        }
                    }
                    if (l.outline > 0.0F) {
                        const f32 oa = clamp01(l.outline + 0.5F - dist[i]);
                        const f32 na = oa + o.a * (1.0F - oa);
                        if (na > 0.0F) o = { (l.ocol[0] * oa + o.r * o.a * (1.0F - oa)) / na, (l.ocol[1] * oa + o.g * o.a * (1.0F - oa)) / na, (l.ocol[2] * oa + o.b * o.a * (1.0F - oa)) / na, na };
                    }
                    const Px &s = src[i];
                    const f32 na = s.a + o.a * (1.0F - s.a);
                    if (na > 0.0F) o = { (s.r * s.a + o.r * o.a * (1.0F - s.a)) / na, (s.g * s.a + o.g * o.a * (1.0F - s.a)) / na, (s.b * s.a + o.b * o.a * (1.0F - s.a)) / na, na };
                    buf[i] = o;
                }
        }
        for (size_t i = 0; i < canvas.size(); i++) {
            Px s = buf[i];
            f32 a = s.a * l.opacity;
            if (l.mask == 1) a *= ko_alpha[i];
            else if (l.mask == 2) a *= 1.0F - ko_alpha[i];
            if (a <= 0.0F) continue;
            Px &c = canvas[i];
            c.r += (blendc(l.blend, c.r, s.r) - c.r) * a, c.g += (blendc(l.blend, c.g, s.g) - c.g) * a, c.b += (blendc(l.blend, c.b, s.b) - c.b) * a;
        }
    }
    if (post.preset >= 1) apply_film(canvas, post, 1u);
}


// --- the shots ---------------------------------------------------------------------------------------------------------------

constexpr int CACHE_N = 8;   // shots kept (the screen cycles a few: the oldest goes)
struct Entry {
    bool used = false;
    u32 match = 0, tick = 0, moment = 0;
    u64 age = 0;
    MeshImage *img = nullptr;
};
struct Want { bool ok; u32 match, tick, moment; s32 src, attacker, victim; };

struct State {
    Entry e[CACHE_N];
    u64 clock = 0;
    bool loaded = false, load_failed = false;
    std::vector<Layer> layers;
    Post post;
    MeshTarget *t = nullptr, *ts = nullptr;
    std::vector<f32> pb, pw, pn, ps;
    // the shot being tried (its capture waits for the models and the stage to load): the frames spent, and the key it is for
    u32 try_match = 0, try_tick = 0, try_moment = 0, tries = 0;
    // the shots' images (nightpool.h: one picked per KO scene), loaded ones kept by path (the oldest go)
    struct Pic { std::string path; Img img; u64 age = 0; };
    std::vector<Pic> pics;
    // what the cached shots were built under: the session's seed (a new session starts its match counter at 0 again), its match
    // counter and the pool's version (a change, or a reroll, picks again)
    u32 cache_match = ~0u, cache_seed = 0, cache_ver = 0;
    // the last shot's inputs, for the studio's image editor (nightpic_edit_render)
    bool has_edit = false;
    Img edit_ko;
    Probe edit_pr;
};
State G;

Want shot_at(const FsState *st, u32 t)
{
    Want w = { false, st->match_count, 0, 0, 0, 0xFF, 0xFF };
    const MatchStats *m = &st->stats;
    const KfShot s = kf_shot_at(results_night_kills(st), m->winner < SESSION_MAX_PLAYERS ? (s32)m->winner : -1, results_night_t(t), results_generic_moment());
    if (s.src != KF_SRC_KILL && s.src != KF_SRC_LAND && s.src != KF_SRC_DECIDED) return w;
    w.ok = true, w.tick = s.tick, w.moment = s.moment & 3u, w.src = s.src, w.attacker = s.attacker, w.victim = s.victim;
    return w;
}

Entry *find(u32 match, u32 tick, u32 moment)
{
    for (Entry &e : G.e)
        if (e.used && e.match == match && e.tick == tick && e.moment == moment) return &e;
    return nullptr;
}

// The shot's inputs: the fighters' cutout and normals, and the backdrop. False: not ready (the models or the stage still load).
bool capture(Models *m, const FSession *s, const Want &w, Img &ko, Probe &pr, bool force_stage)
{
    const u32 tt = SHOT_T | w.moment << 20;
    if (!G.t) G.t = mesh_target_create_float(CW, CH), G.pb.resize((size_t)CW * CH * 4), G.pw.resize((size_t)CW * CH * 4), G.pn.resize((size_t)CW * CH * 4);
    if (!G.t) return false;
    // the cutout: the fighters on black and on white give the alpha (1 - (white - black)) and the colour (black / alpha)
    for (int k = 0; k < 2; k++) {
        mesh_target_begin(G.t, (f32)k, (f32)k, (f32)k);
        const bool drew = models_kf_sample(m, w.src, w.tick, w.attacker, w.victim, tt, CW, CH);
        mesh_target_end(G.t);
        if (!drew || !mesh_target_read(G.t, k ? G.pw.data() : G.pb.data())) return false;
    }
    ko.w = CW, ko.h = CH, ko.px.assign((size_t)CW * CH * 4, 0);
    size_t covered = 0;
    for (int y = 0; y < CH; y++)
        for (int x = 0; x < CW; x++) {
            const size_t src = ((size_t)(CH - 1 - y) * CW + x) * 4, dst = ((size_t)y * CW + x) * 4;   // (the target's rows are bottom-up)
            f32 a = 0;
            for (int c = 0; c < 3; c++) a += 1.0F - (G.pw[src + c] - G.pb[src + c]);
            a = clamp01(a / 3.0F);
            if (a < 0.004F) continue;
            for (int c = 0; c < 3; c++) ko.px[dst + c] = (u8)(clamp01(G.pb[src + c] / a) * 255.0F + 0.5F);
            ko.px[dst + 3] = (u8)(a * 255.0F + 0.5F);
            covered += a > 0.5F;
        }
    if (covered <= (size_t)CW * CH / 200) return false;   // (under half a percent of the frame: the models weren't there yet)
    // the normals, same camera
    mesh_target_begin(G.t, 0.0F, 0.0F, 0.0F);
    mesh_set_capture(MESH_CAPTURE_NORMAL);
    const bool drew = models_kf_sample(m, w.src, w.tick, w.attacker, w.victim, tt, CW, CH);
    mesh_set_capture(MESH_CAPTURE_OFF);
    mesh_target_end(G.t);
    if (!drew || !mesh_target_read(G.t, G.pn.data())) return false;
    pr.w = CW, pr.h = CH, pr.n.assign((size_t)CW * CH * 3, 0);
    for (int y = 0; y < CH; y++)
        for (int x = 0; x < CW; x++) {
            const f32 *q = &G.pn[((size_t)(CH - 1 - y) * CW + x) * 4];
            for (int c = 0; c < 3; c++) pr.n[((size_t)y * CW + x) * 3 + (size_t)c] = (s8)lroundf(clampf(q[c], -1.0F, 1.0F) * 127.0F);
        }
    // the backdrop: the stage from the kill frame's own camera, no fighters
    f32 view[16], fovy, aspect, ctr[3];
    if (!models_kf_camera(view, &fovy, &aspect, ctr)) return false;
    if (!G.ts) G.ts = mesh_target_create_float(SW, SH), G.ps.resize((size_t)SW * SH * 4);
    if (!G.ts) return false;
    pr.sw = SW, pr.sh_ = SH, pr.scol.assign((size_t)SW * SH * 3, 0);
    mesh_target_begin(G.ts, 0.0F, 0.0F, 0.0F);
    f32 kk = 1.0F;
    const bool sdrew = models_kf_stage_screen(m, s, view, fovy, aspect, SW, SH, &kk);
    mesh_target_end(G.ts);
    if (sdrew && mesh_target_read(G.ts, G.ps.data())) {
        const MatchAssets *as = fsession_match_assets(s);
        const bool flip = as && as->stage_game == SM_GAME_ULTIMATE;   // (Ultimate's stage pass leaves its picture upside down in a float target)
        for (int y = 0; y < SH; y++)
            for (int x = 0; x < SW; x++) {
                const f32 *q = &G.ps[((size_t)(flip ? y : SH - 1 - y) * SW + (size_t)x) * 4];
                for (int c = 0; c < 3; c++) pr.scol[((size_t)y * SW + (size_t)x) * 3 + (size_t)c] = (u8)(clamp01(q[c]) * 255.0F + 0.5F);
            }
    } else if (!force_stage) {
        return false;   // (the stage's still loading: again next frame)
    } else {
        std::fill(pr.scol.begin(), pr.scol.end(), (u8)40);   // (it never came: a flat dark backdrop)
    }
    pr.has_ss = true;
    if (const char *dir = getenv("SM_NIGHTPIC_DEBUG")) {   // (dev: the inputs as PNGs)
        std::vector<u8> png((size_t)SW * SH * 4, 255);
        for (size_t i = 0; i < (size_t)SW * SH; i++)
            for (int c = 0; c < 3; c++) png[i * 4 + (size_t)c] = pr.scol[i * 3 + (size_t)c];
        char fn[600];
        snprintf(fn, sizeof fn, "%s/backdrop.png", dir);
        rm_write_png(fn, png.data(), SW, SH);
        SDL_Log("nightpic: stage drew %d, first pixel %f %f %f", (int)sdrew, (double)G.ps[0], (double)G.ps[1], (double)G.ps[2]);
    }
    probe_prepare_ss(pr);
    return true;
}

// The cutout moved into an image's bounds box (its sidecar): the fighters' extent (alpha bounds) scaled to fit the box, centred in it.
std::shared_ptr<Img> place(const Img &src, const NpImage &side)
{
    int x0 = src.w, y0 = src.h, x1 = -1, y1 = -1;
    for (int y = 0; y < src.h; y++)
        for (int x = 0; x < src.w; x++)
            if (src.px[((size_t)y * src.w + x) * 4 + 3] >= 16) x0 = std::min(x0, x), x1 = std::max(x1, x), y0 = std::min(y0, y), y1 = std::max(y1, y);
    if (x1 < x0 || y1 < y0) return nullptr;
    const f32 bw = (f32)(x1 - x0 + 1), bh = (f32)(y1 - y0 + 1);
    const f32 k = fminf(side.bscale * (f32)CW / bw, side.bscale * (f32)CH / bh);
    const f32 scx = (f32)(x0 + x1 + 1) * 0.5F, scy = (f32)(y0 + y1 + 1) * 0.5F, dcx = side.bx * (f32)CW, dcy = side.by * (f32)CH;
    auto out = std::make_shared<Img>();
    out->w = CW, out->h = CH, out->px.assign((size_t)CW * CH * 4, 0);
    for (int y = 0; y < CH; y++)
        for (int x = 0; x < CW; x++) {
            const f32 u = ((f32)x + 0.5F - dcx) / k + scx, v = ((f32)y + 0.5F - dcy) / k + scy;
            if (u < 0 || v < 0 || u >= (f32)src.w || v >= (f32)src.h) continue;
            const Px p = sample(src, u, v);
            u8 *d = &out->px[((size_t)y * CW + x) * 4];
            d[0] = (u8)(clamp01(p.r) * 255.0F + 0.5F), d[1] = (u8)(clamp01(p.g) * 255.0F + 0.5F), d[2] = (u8)(clamp01(p.b) * 255.0F + 0.5F), d[3] = (u8)(clamp01(p.a) * 255.0F + 0.5F);
        }
    return out;
}

// An image's occlusion mask (<stem>.mask.png: white, where opaque, is where the image covers the fighters) as a CW x CH weight plane;
// empty when there is none.
std::vector<f32> load_mask(const char *name)
{
    std::vector<f32> m;
    char p[1400];
    nightpl_mask_path(name, p, sizeof p);
    int w = 0, h = 0, ch = 0;
    u8 *px = stbi_load(p, &w, &h, &ch, 4);
    if (!px) return m;
    m.assign((size_t)CW * CH, 0.0F);
    f32 any = 0.0F;
    for (int y = 0; y < CH; y++)
        for (int x = 0; x < CW; x++) {
            const int sx = std::min(w - 1, x * w / CW), sy = std::min(h - 1, y * h / CH);
            const u8 *q = &px[((size_t)sy * w + sx) * 4];
            const f32 v = ((f32)q[0] + (f32)q[1] + (f32)q[2]) * (1.0F / 765.0F) * ((f32)q[3] / 255.0F);
            m[(size_t)y * CW + x] = v, any += v;
        }
    stbi_image_free(px);
    if (any <= 0.0F) m.clear();
    return m;
}

// The composite of a captured shot: the saved stack over it, as 4:3 RGBA8. side: the image's sidecar (bounds, bump or normal);
// mask: its occlusion plane (empty: none), where the stack without the fighters shows through.
void compose(const Img &ko, const Probe &pr, const Img *image, const NpImage &side, const std::vector<f32> &mask, std::vector<u8> &out)
{
    std::shared_ptr<Img> bumped, placed;
    const Img *src = &ko;
    for (const Layer &l : G.layers)
        if (l.on && l.kind == L_KO) {
            if (l.material == 4 && side.bump) bumped = bump_for(ko, pr, l), src = bumped.get();
            break;
        }
    if (side.has_bounds)
        if ((placed = place(*src, side))) src = placed.get();
    std::vector<Px> canvas;
    std::vector<f32> ko_alpha;
    g_layer_image = image;
    render_stack(G.layers, G.post, src, canvas, ko_alpha);
    if (!mask.empty()) {
        Img none;
        none.w = CW, none.h = CH, none.px.assign((size_t)CW * CH * 4, 0);
        std::vector<Px> bare;
        render_stack(G.layers, G.post, &none, bare, ko_alpha);
        for (size_t i = 0; i < canvas.size(); i++) {
            const f32 a = mask[i];
            if (a <= 0.0F) continue;
            canvas[i].r += (bare[i].r - canvas[i].r) * a, canvas[i].g += (bare[i].g - canvas[i].g) * a, canvas[i].b += (bare[i].b - canvas[i].b) * a;
        }
    }
    g_layer_image = nullptr;
    out.resize((size_t)CW * CH * 4);
    for (size_t i = 0; i < canvas.size(); i++) {
        const Px &c = canvas[i];
        out[i * 4 + 0] = (u8)(clamp01(c.r) * 255.0F + 0.5F), out[i * 4 + 1] = (u8)(clamp01(c.g) * 255.0F + 0.5F);
        out[i * 4 + 2] = (u8)(clamp01(c.b) * 255.0F + 0.5F), out[i * 4 + 3] = 255;
    }
}

// An image of the pool by path, loaded and kept (the oldest of 8 go).
const Img *load_pic(const char *path)
{
    for (State::Pic &p : G.pics)
        if (p.path == path) return p.age = ++G.clock, &p.img;
    int iw = 0, ih = 0, ch = 0;
    u8 *px = stbi_load(path, &iw, &ih, &ch, 4);
    if (!px) return nullptr;
    if (G.pics.size() >= 8) {
        size_t old = 0;
        for (size_t k = 1; k < G.pics.size(); k++)
            if (G.pics[k].age < G.pics[old].age) old = k;
        G.pics.erase(G.pics.begin() + (long)old);
    }
    State::Pic p;
    p.path = path, p.img.w = iw, p.img.h = ih, p.img.px.assign(px, px + (size_t)iw * ih * 4), p.age = ++G.clock;
    G.pics.push_back(std::move(p));
    stbi_image_free(px);
    return &G.pics.back().img;
}

// An image of the pool, cropped to the sidecar's rect (a 4:3 window onto a big photo; kept by path and rect like load_pic's). The crop is
// resampled to at most 1600 px wide.
const Img *load_entry(const char *path, const NpImage &side)
{
    const Img *full = load_pic(path);
    if (!full || !side.has_crop) return full;
    char key[1500];
    snprintf(key, sizeof key, "%s#%.4f,%.4f,%.4f", path, (double)side.cx, (double)side.cy, (double)side.cw);
    for (State::Pic &p : G.pics)
        if (p.path == key) return p.age = ++G.clock, &p.img;
    const f32 w = side.cw * (f32)full->w, h = w * 0.75F;
    const f32 x0 = fminf(side.cx * (f32)full->w, (f32)full->w - w), y0 = fminf(side.cy * (f32)full->h, fmaxf(0.0F, (f32)full->h - h));
    const int ow = std::min(1600, std::max(16, (int)w)), oh = ow * 3 / 4;
    State::Pic np;
    np.path = key, np.img.w = ow, np.img.h = oh, np.img.px.assign((size_t)ow * oh * 4, 255);
    const f32 k = w / (f32)ow;   // source pixels per output pixel (box-filtered over that footprint, 3 x 3 taps)
    for (int y = 0; y < oh; y++)
        for (int x = 0; x < ow; x++) {
            f32 acc[4] = { 0, 0, 0, 0 };
            for (int j = 0; j < 3; j++)
                for (int i = 0; i < 3; i++) {
                    const int sx = std::clamp((int)(x0 + ((f32)x + ((f32)i + 0.5F) / 3.0F) * k), 0, full->w - 1);
                    const int sy = std::clamp((int)(y0 + ((f32)y + ((f32)j + 0.5F) / 3.0F) * k), 0, full->h - 1);
                    const u8 *q = &full->px[((size_t)sy * full->w + sx) * 4];
                    for (int c = 0; c < 4; c++) acc[c] += (f32)q[c];
                }
            for (int c = 0; c < 4; c++) np.img.px[((size_t)y * ow + x) * 4 + c] = (u8)(acc[c] / 9.0F + 0.5F);
        }
    if (G.pics.size() >= 12) {
        size_t old = 0;
        for (size_t i = 1; i < G.pics.size(); i++)
            if (G.pics[i].age < G.pics[old].age) old = i;
        G.pics.erase(G.pics.begin() + (long)old);
    }
    np.age = ++G.clock;
    G.pics.push_back(std::move(np));
    return &G.pics.back().img;
}

// The shot's image: its playlist's pick (nightplaylist.h) for the scene, loaded (kept by path); name: its file name.
const Img *pick_image(const FSession *s, u32 scene, char *name, size_t nn, NpImage &side)
{
    char path[1300] = "";
    name[0] = 0;
    const NpPlaylist *pl = nightpl_pick(s->st.seed, s->st.match_count);
    if (!nightpl_pick_image(pl, s->st.seed, s->st.match_count, scene, path, sizeof path, name, nn)) return nullptr;
    nightpl_image_load(name, &side);
    const Img *image = load_entry(path, side);
    SDL_Log("nightpic: shot (tick %u) playlist \"%s\", image: %s%s", scene, pl->name, path, image ? "" : " (unreadable)");
    return image;
}

struct CamScope {   // the capture camera's per-image offset, back to the shot's own on leaving
    explicit CamScope(const NpImage &n) { models_kf_cam_offset(n.yaw, n.pitch); }
    ~CamScope() { models_kf_cam_offset(0.0F, 0.0F); }
};

// A built shot's picture kept (a free slot, else the oldest): the light sphere's path (build's own tail does the same for the stack's).
void store_shot(const Want &w, const std::vector<u8> &rgba)
{
    Entry *e = nullptr;
    for (Entry &x : G.e)
        if (!x.used) e = &x;
    if (!e) {
        e = &G.e[0];
        for (Entry &x : G.e)
            if (x.age < e->age) e = &x;
    }
    e->img = mesh_image_update(e->img, rgba.data(), CW, CH);
    e->used = e->img != nullptr, e->match = w.match, e->tick = w.tick, e->moment = w.moment, e->age = ++G.clock;
}

bool build(Models *m, const FSession *s, const Want &w)
{
    const u64 t0 = SDL_GetTicksNS();
    // (the stage gets a few frames to load; a cutout may take longer: the models are asynchronous)
    const bool same = G.try_match == w.match && G.try_tick == w.tick && G.try_moment == w.moment;
    if (!same) G.try_match = w.match, G.try_tick = w.tick, G.try_moment = w.moment, G.tries = 0;
    if (G.tries > 900) return false;   // (gave up: the placeholder stays)
    G.tries++;
    if (nightvar_pick(s) == NV_SPHERE) {   // (the light sphere: its own look of the same pose, nightsphere.cpp)
        std::vector<u8> sp((size_t)CW * CH * 4);
        if (!nightsphere_shot(m, s, w.src, w.tick, w.attacker, w.victim, SHOT_T | w.moment << 20, CW, CH, G.tries > 120, sp.data())) return false;
        store_shot(w, sp);
        return true;
    }
    if (nightvar_pick(s) == NV_SHADOW) {   // (the shadow: the same pose's shadow from above, nightshadow.cpp)
        std::vector<u8> sh((size_t)CW * CH * 4);
        if (!nightshadow_shot(m, s->st.seed ^ w.match * 2246822519u, w.src, w.tick, w.attacker, w.victim, SHOT_T | w.moment << 20, CW, CH, sh.data())) return false;
        store_shot(w, sh);
        return true;
    }
    // this KO scene's image (its playlist's pick for the shot: its pose tick tells it from the match's other scenes) and the image's
    // sidecar: its camera offset applies to the capture
    char iname[NIGHT_NAME_MAX];
    NpImage side;
    nightpl_image_load("", &side);
    const Img *image = pick_image(s, w.tick, iname, sizeof iname, side);
    if (!image) nightpl_image_load("", &side);
    Img ko;
    Probe pr;
    {
        CamScope cam(side);
        if (!capture(m, s, w, ko, pr, G.tries > 120)) return false;
    }
    const u64 t1 = SDL_GetTicksNS();
    const std::vector<f32> mask = image ? load_mask(iname) : std::vector<f32>();
    if (image) SDL_Log("nightpic: entry %s, crop %s, sidecar: bounds %s (%.2f %.2f %.2f), camera %+.1f/%+.1f, %s, mask %s", iname, side.has_crop ? "yes" : "no", side.has_bounds ? "on" : "off", (double)side.bx, (double)side.by,
                       (double)side.bscale, (double)side.yaw, (double)side.pitch, side.bump ? "bump" : "normal", mask.empty() ? "none" : "yes");
    std::vector<u8> rgba;
    compose(ko, pr, image, side, mask, rgba);
    G.edit_ko = ko, G.edit_pr = pr, G.has_edit = true;
    const u64 t2 = SDL_GetTicksNS();
    // keep it: a free slot, else the oldest
    Entry *e = nullptr;
    for (Entry &x : G.e)
        if (!x.used) e = &x;
    if (!e) {
        e = &G.e[0];
        for (Entry &x : G.e)
            if (x.age < e->age) e = &x;
    }
    e->img = mesh_image_update(e->img, rgba.data(), CW, CH);
    e->used = e->img != nullptr, e->match = w.match, e->tick = w.tick, e->moment = w.moment, e->age = ++G.clock;
    SDL_Log("nightpic: shot (match %u tick %u moment %u, P%d on P%d) built: capture %.1f ms, stack %.1f ms, upload %.1f ms (%d x %d, %u tries)", w.match, w.tick, w.moment,
            (int)w.attacker + 1, (int)w.victim + 1, (double)(t1 - t0) * 1e-6, (double)(t2 - t1) * 1e-6, (double)(SDL_GetTicksNS() - t2) * 1e-6, CW, CH, G.tries);
    return true;
}

}   // namespace

// --- the landed hits as frames (live play) -------------------------------------------------------------------------------
// The synced kill log holds the winner's KOs only: a 1-stock match has one frame to show. Once the match log is whole (nightrec.h), the
// winner's hardest landed hits (then its opponents' on it) fill the list up to NX_WANT, spaced NX_APART World ticks from each other and from
// the KOs; each one's pose (the shown moment's World tick) is rebuilt from the log (nightrec_sim_at, one a frame) into the session's pose
// store, and the list (a copy of the log with them merged in, chronological: the deciding KO stays last, so it still shows first) is what
// the screen's sequence reads (results_night_log). Presentation only: the synced log is untouched; every peer holds the same match log.
// The victory studio's gallery fills its own (main.c vs_scan_done): with NX_WANT already there, nothing is added.
namespace {
constexpr int NX_WANT = 4;
constexpr u32 NX_APART = 90u;
struct Extras {
    u32 match = ~0u, seed = 0;
    bool planned = false, ready = false;
    KillRec add[KF_PER_PLAYER];
    s32 nadd = 0, ncap = 0;
    KillLog log;
    Sim *sim = nullptr;
};
Extras X;

const KillLog *extras_log(const FsState *st)
{
    return X.ready && X.nadd > 0 && X.match == st->match_count && X.seed == st->seed ? &X.log : nullptr;
}

void extras_frame(const FSession *s)
{
    if (X.match != s->st.match_count || X.seed != s->st.seed) X = Extras{ ~0u, 0, false, false, {}, 0, 0, {}, X.sim }, X.match = s->st.match_count, X.seed = s->st.seed;
    if (X.ready) return;
    const u32 w = s->st.stats.winner;
    if (w >= KF_PORTS || !nightrec_ready(s) || !s->kf) return;
    const s32 moment = results_generic_moment();
    if (!X.planned) {
        X.planned = true;
        KillRec kr[KF_SHOW_MAX];
        const s32 nk = kf_log_kills(&s->st.kills, (s32)w, kr);
        if (nk >= NX_WANT) return void(X.ready = true);
        NsHit *H = nullptr;
        const u32 nh = nightrec_hits(s, &H);
        std::vector<u32> taken;
        for (s32 i = 0; i < nk; i++) taken.push_back(kr[i].tick);
        auto spaced = [&](u32 t) {
            for (u32 x : taken)
                if ((x > t ? x - t : t - x) < NX_APART) return false;
            return true;
        };
        for (int pass = 0; pass < 2 && nk + X.nadd < NX_WANT; pass++) {   // the winner's own hits, then its opponents' on it
            std::vector<u32> order;
            for (u32 h = 0; h < nh; h++)
                if (!H[h].kill && (pass == 0 ? H[h].a == w : H[h].v == w)) order.push_back(h);
            std::stable_sort(order.begin(), order.end(), [&](u32 a, u32 b) { return H[a].dmg > H[b].dmg; });
            for (u32 h : order) {
                if (nk + X.nadd >= NX_WANT || nk + X.nadd >= KF_PER_PLAYER) break;
                if (!spaced(H[h].before)) continue;
                taken.push_back(H[h].before);
                X.add[X.nadd++] = KillRec{ H[h].before, H[h].a, H[h].v, 1, 0 };
            }
        }
        free(H);
        // the copy: the winner's records and the hits, chronological (the deciding KO is the match's last record: it stays last)
        X.log = s->st.kills;
        std::vector<KillRec> all(kr, kr + nk);
        for (s32 i = 0; i < X.nadd; i++) all.push_back(X.add[i]);
        std::stable_sort(all.begin(), all.end(), [](const KillRec &a, const KillRec &b) { return a.tick < b.tick; });
        for (size_t i = 0; i < all.size() && i < KF_PER_PLAYER; i++) X.log.kill[w][i] = all[i];
        X.log.nkill[w] = (u8)std::min<size_t>(all.size(), KF_PER_PLAYER);
        SDL_Log("nightpic: %d KO frame(s) of P%u, %d landed hit(s) added from the match log", (int)nk, w + 1, (int)X.nadd);
        if (!X.nadd) return void(X.ready = true);
    }
    // a pose a frame: the hit's shown moment, from the log
    if (X.ncap < X.nadd) {
        if (!X.sim) X.sim = (Sim *)calloc(1, sizeof(Sim));
        const u32 tick = kf_moment_tick(X.add[X.ncap].tick, moment);
        if (!X.sim || !nightrec_sim_at(X.sim, tick)) return;
        kf_store_keep_world(s->kf, &X.sim->world, s->st.match_count, tick, &X.log);
        SDL_Log("nightpic: hit frame %d/%d (P%d on P%d, World tick %u) posed from the log", (int)X.ncap + 1, (int)X.nadd, X.add[X.ncap].attacker + 1, X.add[X.ncap].victim + 1, tick);
        X.ncap++;
    }
    if (X.ncap >= X.nadd) X.ready = true;
}
}   // namespace

extern "C" void nightpic_pre_frame(Models *m, const FSession *s)
{
    results_night_log(extras_log);
    if (m && s && s->st.phase == SESSION_RESULTS && session_night(&s->st) && !nightvar_fullscreen(nightvar_pick(s))) extras_frame(s);   // (the picture's look: picture, sphere, shadow)
    if (!m || !s || s->st.phase != SESSION_RESULTS || !session_night(&s->st)) return;
    if (nightvar_pick(s) != NV_PICTURE && nightvar_pick(s) != NV_SPHERE && nightvar_pick(s) != NV_SHADOW) return;   // (another night variation has the screen: nightvar.h)
    if (!G.loaded && !G.load_failed) {
        char path[1024];
        snprintf(path, sizeof path, "%s/victory/bumper.toml", sm_data_dir());
        G.loaded = load_stack(path, G.layers, G.post);
        G.load_failed = !G.loaded;
        if (G.load_failed) SDL_Log("nightpic: %s: could not read the look", path);
    }
    if (!G.loaded) return;
    // the cached shots are this match's, under this pool and draw: another session, match, a pool change or a reroll (the studio's
    // replay) builds them again, each with its image picked anew (one per KO scene: build)
    if (G.cache_match != s->st.match_count || G.cache_seed != s->st.seed || G.cache_ver != nightpool_version() + nightsphere_version() + nightshadow_version()) {
        G.cache_match = s->st.match_count, G.cache_seed = s->st.seed, G.cache_ver = nightpool_version() + nightsphere_version() + nightshadow_version();
        for (Entry &e : G.e) mesh_image_destroy(e.img), e = Entry();
        G.try_match = ~0u;
    }
    {   // the playlist's "pictures": how many KO scenes the screen cycles (results_night_cap; no more than the match has)
        const NpPlaylist *pl = nightpl_pick(s->st.seed, s->st.match_count);
        KillRec kr[KF_SHOW_MAX];
        const s32 nk = s->st.stats.winner < SESSION_MAX_PLAYERS ? kf_log_kills(results_night_kills(&s->st), (s32)s->st.stats.winner, kr) : 0;
        results_night_cap(pl->pictures > 0 && pl->pictures < nk ? (u32)pl->pictures : 0u);
    }
    // the shot on show, and the next one (built a little ahead so the cut finds it ready); one build a frame
    static const u32 kAhead[2] = { 0, 30 };
    for (u32 ahead : kAhead) {
        const Want w = shot_at(&s->st, s->st.timer + ahead);
        if (!w.ok || find(w.match, w.tick, w.moment)) continue;
        build(m, s, w);
        return;
    }
}

extern "C" void nightpic_draw(const UiCmd *c, const f32 xform[4], u32 fb_w, u32 fb_h)
{
    (void)fb_w, (void)fb_h;
    Entry *e = find(c->arg[1], c->arg[0], c->arg[2] & 3u);
    if (!e || !e->img) return;
    const f32 clip[4] = { c->x * xform[0] + xform[2], c->y * xform[1] + xform[3], (c->x + c->w) * xform[0] + xform[2], (c->y + c->h) * xform[1] + xform[3] };
    const f32 uv[4] = { 0, 0, 1, 1 }, white[4] = { 1, 1, 1, 1 };
    mesh_image_draw(e->img, clip, uv, white);
}

extern "C" bool nightpic_bump(NightBump *o)
{
    if (!G.loaded && !G.load_failed) {
        char path[1024];
        snprintf(path, sizeof path, "%s/victory/bumper.toml", sm_data_dir());
        G.loaded = load_stack(path, G.layers, G.post);
        G.load_failed = !G.loaded;
    }
    Layer l;
    for (const Layer &x : G.layers)
        if (x.on && x.kind == L_KO) {
            l = x;
            break;
        }
    *o = NightBump{ l.b_amt, l.b_bump, l.b_blur, l.b_disp, l.b_spec, l.b_rim, l.b_sat, l.b_shin, l.p_rough, l.p_expo, l.p_cap, l.p_chroma, l.b_flip };
    return G.loaded;
}

extern "C" void nightpic_shutdown(void)
{
    for (Entry &e : G.e) mesh_image_destroy(e.img), e = Entry();
    free(X.sim), X.sim = nullptr;
    mesh_target_destroy(G.t), mesh_target_destroy(G.ts);
    G.t = G.ts = nullptr;
    nightsphere_shutdown();
    nightshadow_shutdown();
}

extern "C" bool nightpic_edit_render(const char *name, const NpImage *side, const unsigned char *mask, MeshImage **img)
{
    char path[1400];
    char file[NIGHT_NAME_MAX];
    nightpl_entry_split(name, file, sizeof file, nullptr);
    snprintf(path, sizeof path, "%s/%s", nightpool_dir(NIGHT_IMAGE), file);
    const Img *image = name[0] ? load_entry(path, *side) : nullptr;
    if (!G.loaded && !G.load_failed) {
        char lp[1024];
        snprintf(lp, sizeof lp, "%s/victory/bumper.toml", sm_data_dir());
        G.loaded = load_stack(lp, G.layers, G.post);
        G.load_failed = !G.loaded;
    }
    if (!G.loaded) return false;
    std::vector<f32> m;
    if (mask) {
        m.resize((size_t)CW * CH);
        f32 any = 0.0F;
        for (size_t i = 0; i < m.size(); i++) m[i] = (f32)mask[i] / 255.0F, any += m[i];
        if (any <= 0.0F) m.clear();
    }
    Img none;
    if (!G.has_edit) {   // (no pose: the picture without fighters, nothing to bump)
        none.w = CW, none.h = CH, none.px.assign((size_t)CW * CH * 4, 0);
    }
    NpImage sd = *side;
    if (!G.has_edit) sd.bump = false, sd.has_bounds = false;
    std::vector<u8> rgba;
    compose(G.has_edit ? G.edit_ko : none, G.edit_pr, image, sd, m, rgba);
    *img = mesh_image_update(*img, rgba.data(), CW, CH);
    return G.has_edit;
}
