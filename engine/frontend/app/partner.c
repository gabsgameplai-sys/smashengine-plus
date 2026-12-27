// partner.c — see partner.h. The motion runs in the stage's canonical units on the match's shown clock; the size and the side are
// worked out on the screen (UI units) and carried back to the fighter's plane, so the picture reads the same in a wide shot and a
// close one. The picture: each player's cut-out (weebart.h WeebArt.cut: the picture with the matte as alpha; else the whole picture) cropped to the
// character around its face, its cut edges faded, uploaded once; one draw a partner with the look's compositing in the shader.
#include "partner.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "camera.h"
#include "debug_world.h"
#include "fsession.h"
#include "manifest.h"
#include "mesh.h"
#include "models.h"
#include "sm_sim.h"
#include "sm_start.h"
#include "stb_image.h"
#include "smimg.h"   // (the pictures loose or in a pack)
#include "suit.h"
#include "theme.h"
#include "ui_render.h"
#include "weebart.h"
#ifdef SM_GPU
#include "cssgpu.h"
#include "gfx_gpu.h"
#include "gfx_gpu2d.h"
#endif

const char *const kPartnerLookName[PARTNER_LOOK_COUNT] = { "plain", "scene", "glow", "graded", "shadow", "fog", "ghost", "sticker" };

s32 partner_look_parse(const char *name)
{
    for (s32 i = 0; name && i < PARTNER_LOOK_COUNT; i++)
        if (!strcmp(name, kPartnerLookName[i])) return i;
    return -1;
}

// ---- tuning (lengths in the screen's height H unless named otherwise) ----
#define PT_SIZE_FIGHTER 1.10F  // the picture's height: this many of its fighter's on-screen heights ...
#define PT_SIZE_MIN 0.17F      // ... at least this much of the screen (a wide shot: still readable) ...
#define PT_SIZE_MAX 0.30F      // ... and at most this (a close-up: never a wall)
#define PT_PAD 0.14F           // the quad's margin around the picture (the glow's and the shadow's room), of its height
#define PT_MARGIN 0.015F       // kept in from the screen's edges
#define PT_HUD_BAND 0.17F      // the damage display's band at the bottom: the picture's bottom kept above it where it can be
#define PT_SPRING_HZ 0.85F     // the follow spring: its natural frequency and damping ratio (a soft lag)
#define PT_SPRING_ZETA 0.80F
#define PT_TILT_HZ 1.30F       // the tilt spring (hits): springy, settles in about a second and a half
#define PT_TILT_ZETA 0.30F
#define PT_TILT_MAX 0.38F      // radians (about 22 degrees)
#define PT_KO_SECS 1.10F       // the KO: spun away and faded over this long
#define PT_BACK_SECS 0.45F     // fading in (the match's start, a respawn)
#define PT_SIDE_HOLD 20        // ticks the other side must be wanted before the partner crosses over

typedef struct PartnerPic {
    char path[CREDIT_PATH];   // the file it came from ("" free)
    MeshImage *img;
    u32 w, h;                 // the crop's size
    bool failed;
    u32 used;
} PartnerPic;

typedef struct PartnerState {
    bool live;              // placed (its spring has a position)
    const WeebArt *art;
    s32 pic;                // index into P.pics (-1 none)
    f32 px, py, vx, vy;     // canonical units, per second
    f32 ang, angv;          // radians
    f32 fade;               // 0..1 shown
    f32 behind;             // 0..1 over the action (smoothed)
    f32 flash;              // the hit's flash, 1 at the hit, decaying
    f32 shake;              // the hitlag's shake amplitude (fractions of the picture's height)
    s32 side, want, want_n; // +1 right of the fighter, -1 left; the side wanted and for how many ticks
    f32 last_pct;
    s32 last_hitlag;
    u16 last_kos;
    f32 ko_t;               // seconds since the KO (< 0: none)
    f32 ko_dx, ko_dy;       // the KO's direction on the screen (unit)
    f32 ko_ux, ko_uy;       // the picture's last screen centre (UI units) at the KO
    f32 ph_last;            // the picture's last height (UI units)
    f32 aspect;             // its picture's width / height
    f32 seed;
} PartnerState;

static struct {
    bool on;
    u8 look;
    char dir[640];
    PartnerPic pics[SESSION_MAX_PLAYERS * 2];
    PartnerState st[SESSION_MAX_PLAYERS];
    f64 clock;              // the last shown time (ticks)
    bool have_clock;
    u32 frame, shown;
    u64 match;              // the match's identity (its seed and start): a new match starts fresh
    u32 cap_frame;          // the frames since the last backdrop capture
    bool bg_ok;             // the backdrop holds a picture of a recent frame of this match
    u32 nko;                // KOs reacted to (captures)
    u64 ko_tick;
} P;

#ifdef SM_GPU
static bool gpu_init(void);
static bool bg_init(void);
#endif

void partner_set_props(const ThemeProp *props, int n, const char *theme_dir)
{
    bool on = false;
    const char *art = "media", *look = NULL;
    for (int i = 0; props && i < n; i++) {
        const char *kind = NULL, *a = NULL, *lk = NULL;
        for (int k = 0; k < props[i].n; k++) {
            if (!strcmp(props[i].kv[k].key, "kind")) kind = props[i].kv[k].value;
            if (!strcmp(props[i].kv[k].key, "art")) a = props[i].kv[k].value;
            if (!strcmp(props[i].kv[k].key, "look")) lk = props[i].kv[k].value;
        }
        if (kind && !strcmp(kind, "partner")) {
            on = true;
            if (a && a[0] && a[0] != '/' && !strstr(a, "..")) art = a;   // (a folder inside the theme's)
            look = lk;
        }
    }
    const char *env = getenv("SM_PARTNER");
    if (env && env[0] == '0') on = false;
    env = getenv("SM_PARTNER_LOOK");
    if (env && env[0]) look = env;
    const s32 lk = partner_look_parse(look);
    char dir[640] = "";
    if (on && theme_dir && theme_dir[0]) snprintf(dir, sizeof dir, "%s/%s", theme_dir, art);
    const u8 L = (u8)(lk < 0 ? PARTNER_LOOK_SCENE : lk);
    if (on == P.on && L == P.look && !strcmp(dir, P.dir)) return;
    if (on != P.on || strcmp(dir, P.dir)) partner_reset();
    P.on = on, P.look = L;
#ifdef SM_GPU
    if (on && !gfx_backend_is_gl()) (void)gpu_init(), (void)bg_init();   // (the program and its pipelines built with the theme, not at the match's first frame)
#endif
    snprintf(P.dir, sizeof P.dir, "%s", dir);
    SDL_Log("partner: %s%s%s", on ? "on, look " : "off", on ? kPartnerLookName[L] : "", "");
}

bool partner_on(void) { return P.on && P.dir[0]; }
const char *partner_art_dir(void) { return P.on ? P.dir : ""; }
u32 partner_ko_count(u64 *tick)
{
    if (tick) *tick = P.ko_tick;
    return P.nko;
}

void partner_reset(void)
{
    memset(P.st, 0, sizeof P.st);
    P.have_clock = false, P.bg_ok = false;
}

// ---- the picture ----
// The cut-out (else the picture) cropped to the character: the matte's extent, no taller than ~4.6 face heights from just over the face
// (a full-body picture reads as a bust), no wider than its height; where the crop (or the picture's own edge) cuts through the character
// its edge fades out instead of ending on a straight line. The clear texels take their neighbours' colour (no fringe under filtering).
static u8 *pic_load(const WeebArt *a, u32 *ow, u32 *oh)
{
    const bool cut = a->cut[0] != 0;
    int iw, ih, n;
    u8 *src = cut ? suit_cut_load(a->cut, a->image, &iw, &ih) : NULL;   // (a mask joined with its picture, suit.h)
    if (!src) src = smimg_load(a->image, &iw, &ih, &n, 4);
    if (!src || iw < 4 || ih < 4) {
        if (src) stbi_image_free(src);
        return NULL;
    }
    s32 x0 = iw, y0 = ih, x1 = -1, y1 = -1;
    for (s32 y = 0; y < ih; y++)
        for (s32 x = 0; x < iw; x++)
            if (src[((size_t)y * iw + x) * 4 + 3] > 24) {
                if (x < x0) x0 = x;
                if (x > x1) x1 = x;
                if (y < y0) y0 = y;
                if (y > y1) y1 = y;
            }
    if (x1 < x0 || (x1 - x0) * (y1 - y0) < iw * ih / 40) x0 = 0, y0 = 0, x1 = iw - 1, y1 = ih - 1;   // (nothing much in the matte: the whole picture)
    // the face: its box in pixels (none: the matte's upper middle)
    const bool face = a->face[2] > 0.0F && a->face[3] > 0.0F;
    const f32 fcx = face ? (a->face[0] + 0.5F * a->face[2]) * (f32)iw : 0.5F * (f32)(x0 + x1);
    const f32 fh = face ? a->face[3] * (f32)ih : 0.25F * (f32)(y1 - y0);
    const f32 fy = face ? a->face[1] * (f32)ih : (f32)y0;
    if (face) {
        const s32 top = (s32)(fy - 0.45F * fh), bot = (s32)(fy + 4.6F * fh);
        if (top > y0) y0 = top;
        if (bot < y1) y1 = bot;
    }
    s32 cw = x1 - x0 + 1;
    const s32 chh = y1 - y0 + 1;
    if (cw > chh) {   // (no wider than tall: centred on the face)
        s32 l = (s32)(fcx - 0.5F * (f32)chh);
        if (l < x0) l = x0;
        if (l + chh > x1 + 1) l = x1 + 1 - chh;
        x0 = l, cw = chh, x1 = x0 + cw - 1;
    }
    if (cw < 4 || chh < 4) {
        stbi_image_free(src);
        return NULL;
    }
    const u32 W = (u32)cw, H = (u32)chh;
    u8 *o = malloc((size_t)W * H * 4);
    for (u32 y = 0; y < H; y++) memcpy(o + (size_t)y * W * 4, src + ((size_t)(y + (u32)y0) * (u32)iw + (u32)x0) * 4, (size_t)W * 4);
    stbi_image_free(src);
    if (!cut)   // (a picture without its cut-out: the whole rectangle, opaque)
        for (size_t i = 0; i < (size_t)W * H; i++) o[i * 4 + 3] = 255;
    // the edges the character is cut at: faded (12% of the height at the bottom, 8% at the others; a picture without a cut-out on every side)
    f32 cover[4] = { 0, 0, 0, 0 };   // top, bottom, left, right: the matte's mean along the edge
    for (u32 x = 0; x < W; x++) cover[0] += o[(size_t)x * 4 + 3], cover[1] += o[((size_t)(H - 1) * W + x) * 4 + 3];
    for (u32 y = 0; y < H; y++) cover[2] += o[(size_t)y * W * 4 + 3], cover[3] += o[((size_t)y * W + W - 1) * 4 + 3];
    cover[0] /= 255.0F * (f32)W, cover[1] /= 255.0F * (f32)W, cover[2] /= 255.0F * (f32)H, cover[3] /= 255.0F * (f32)H;
    const f32 rb = 0.14F * (f32)H, rs = 0.07F * (f32)H;
    for (u32 y = 0; y < H; y++)
        for (u32 x = 0; x < W; x++) {
            f32 k = 1.0F;
            const f32 dt = (f32)y + 0.5F, db = (f32)(H - y) - 0.5F, dl = (f32)x + 0.5F, dr = (f32)(W - x) - 0.5F;
            if (cover[0] > 0.08F && dt < rs) k *= dt / rs;
            if (cover[1] > 0.08F && db < rb) k *= db / rb;
            if (cover[2] > 0.08F && dl < rs) k *= dl / rs;
            if (cover[3] > 0.08F && dr < rs) k *= dr / rs;
            k = k * k * (3.0F - 2.0F * k);
            u8 *d = o + ((size_t)y * W + x) * 4;
            d[3] = (u8)((f32)d[3] * k + 0.5F);
        }
    // the clear texels coloured from their drawn neighbours (a few rounds)
    u8 *done = malloc((size_t)W * H);
    for (size_t i = 0; i < (size_t)W * H; i++) done[i] = o[i * 4 + 3] > 8;
    for (int round = 0; round < 6; round++) {
        u8 *nd = malloc((size_t)W * H);
        memcpy(nd, done, (size_t)W * H);
        for (u32 y = 0; y < H; y++)
            for (u32 x = 0; x < W; x++) {
                if (done[y * W + x]) continue;
                u32 sum[3] = { 0, 0, 0 }, cnt = 0;
                for (int dy = -1; dy <= 1; dy++)
                    for (int dx = -1; dx <= 1; dx++) {
                        const s32 X = (s32)x + dx, Y = (s32)y + dy;
                        if (X < 0 || Y < 0 || X >= (s32)W || Y >= (s32)H || !done[(u32)Y * W + (u32)X]) continue;
                        const u8 *q = o + ((size_t)Y * W + (size_t)X) * 4;
                        sum[0] += q[0], sum[1] += q[1], sum[2] += q[2], cnt++;
                    }
                if (!cnt) continue;
                u8 *d = o + ((size_t)y * W + x) * 4;
                d[0] = (u8)(sum[0] / cnt), d[1] = (u8)(sum[1] / cnt), d[2] = (u8)(sum[2] / cnt);
                nd[y * W + x] = 1;
            }
        free(done);
        done = nd;
    }
    free(done);
    *ow = W, *oh = H;
    return o;
}

static s32 pic_get(const WeebArt *a)
{
    const char *key = a->cut[0] ? a->cut : a->image;
    s32 k = -1, lru = 0;
    const s32 np = (s32)(sizeof P.pics / sizeof P.pics[0]);
    for (s32 i = 0; i < np; i++) {
        if (P.pics[i].path[0] && !strcmp(P.pics[i].path, key)) k = i;
        if (P.pics[i].used < P.pics[lru].used) lru = i;
    }
    if (k < 0) {
        k = lru;
        mesh_image_destroy(P.pics[k].img);
        memset(&P.pics[k], 0, sizeof P.pics[k]);
        snprintf(P.pics[k].path, sizeof P.pics[k].path, "%s", key);
        u32 w = 0, h = 0;
        u8 *px = pic_load(a, &w, &h);
        if (px) P.pics[k].img = mesh_image_update(NULL, px, w, h), P.pics[k].w = w, P.pics[k].h = h;
        free(px);
        P.pics[k].failed = !P.pics[k].img;
        SDL_Log("partner: %s %s costume %d: %s (%s, %ux%u)%s", kManifestGameKeys[a->game], a->fighter, a->costume, a->character, a->cut[0] ? "cut-out" : "whole",
                w, h, P.pics[k].failed ? " FAILED" : "");
    }
    P.pics[k].used = P.frame;
    return P.pics[k].failed ? -1 : k;
}

// ---- the stage's light ----
// From the lights the stage's game's fighters drew with this frame (models_fighter_lights): the key light's colour (unit brightness),
// the scene's brightness, the ambient's colour and the fog's; sRGB-ish (a linear view's values brought up).
typedef struct StageLight {
    f32 key[3];       // the key light's colour, its largest channel 1
    f32 amb[3];       // the ambient's colour, its largest channel 1
    f32 bright;       // the scene's brightness: ~1 a well-lit stage
    f32 fog[3];
    f32 fog_on;
    f32 dir[2];       // the key light's direction on the screen (toward the light; x right, y up), unit
} StageLight;

static void stage_light(const struct Models *m, const World *w, StageLight *L)
{
    *L = (StageLight){ { 1, 1, 1 }, { 1, 1, 1 }, 1.0F, { 0, 0, 0 }, 0.0F, { -0.4F, 0.9F } };
    const MeshView *lv[SM_GAME_COUNT];
    models_fighter_lights(m, lv, SM_GAME_COUNT);
    const MatchAssets *as = world_assets(w);
    s32 g = as ? (s32)as->stage_game : 0;
    if (g <= 0 || g >= SM_GAME_COUNT || !lv[g])
        for (g = 1; g < SM_GAME_COUNT && !lv[g]; g++) {}
    if (g >= SM_GAME_COUNT || !lv[g]) return;
    const MeshView *v = lv[g];
    f32 key[3] = { 0, 0, 0 }, amb[3] = { 0, 0, 0 };
    Vec3 kd = v->light_dir;
    if (v->nlights) {
        f32 best = -1.0F;
        for (u32 i = 0; i < v->nlights; i++) {
            const MeshLight *li = &v->lights[i];
            if (!li->diffuse) continue;
            for (int c = 0; c < 3; c++) key[c] += li->col[c];
            const f32 b = li->col[0] + li->col[1] + li->col[2];
            if (li->type == MESH_LIGHT_INFINITE && b > best) best = b, kd = li->pos;
        }
    } else {
        for (int c = 0; c < 3; c++) key[c] = v->light_col[c];
    }
    for (int c = 0; c < 3; c++) {
        if (v->amb_mode == 1) amb[c] = 0.5F * (v->amb_sky[c] + v->amb_ground[c]);
        else if (v->amb_mode == 2) amb[c] = v->sh[c][3];
        else amb[c] = v->ambient[c];
        if (v->linear) key[c] = sqrtf(key[c] > 0 ? key[c] : 0), amb[c] = sqrtf(amb[c] > 0 ? amb[c] : 0);
        if (key[c] < 0) key[c] = 0;
        if (amb[c] < 0) amb[c] = 0;
    }
    const f32 km = fmaxf(fmaxf(key[0], key[1]), key[2]), am = fmaxf(fmaxf(amb[0], amb[1]), amb[2]);
    if (km > 1e-4F)
        for (int c = 0; c < 3; c++) L->key[c] = key[c] / km;
    if (am > 1e-4F)
        for (int c = 0; c < 3; c++) L->amb[c] = amb[c] / am;
    const f32 lum = 0.2126F * (key[0] + amb[0]) + 0.7152F * (key[1] + amb[1]) + 0.0722F * (key[2] + amb[2]);
    L->bright = lum;
    if (v->fog_type && v->fog_type != MESH_FOG_S4)
        for (int c = 0; c < 3; c++) L->fog[c] = v->linear ? sqrtf(fmaxf(v->fog_col[c], 0.0F)) : v->fog_col[c];
    L->fog_on = v->fog_type && v->fog_type != MESH_FOG_S4 ? 1.0F : 0.0F;
    // (the direction toward the light through the view: its screen x and y)
    const f32 sx = v->view[0] * kd.x + v->view[4] * kd.y + v->view[8] * kd.z, sy = v->view[1] * kd.x + v->view[5] * kd.y + v->view[9] * kd.z;
    const f32 sl = sqrtf(sx * sx + sy * sy);
    if (sl > 1e-3F) L->dir[0] = sx / sl, L->dir[1] = sy / sl;
}

// ---- the looks ----
typedef struct LookParams {
    f32 feather;        // the matte's softening (texels at the picture's size)
    f32 glow, glow_r;   // outer glow: strength, radius (of the picture's height)
    f32 rim;            // the inner edge lit in the stage's colour
    f32 grade, sat;     // the grade toward the stage's light (0..1), the saturation kept
    f32 bright;         // the stage's brightness applied (0 none, 1 all)
    f32 fog;            // the fog colour mixed in (when the stage has fog)
    f32 shadow, shadow_r, shadow_off;   // drop shadow: strength, blur (of the height), offset (of the height)
    f32 outline;        // a white outline's width (of the height)
    f32 alpha;          // the picture's opacity
    f32 behind_fade, behind_blur;       // over the action: the opacity taken off, the blur (of the height)
} LookParams;

static const LookParams kLooks[PARTNER_LOOK_COUNT] = {
    [PARTNER_LOOK_PLAIN] = { 0.6F, 0, 0, 0, 0, 1.0F, 0, 0, 0, 0, 0, 0, 1.0F, 0.0F, 0.0F },
    [PARTNER_LOOK_SCENE] = { 1.4F, 0.55F, 0.045F, 0.55F, 0.22F, 0.92F, 0.35F, 0.0F, 0.40F, 0.030F, 0.018F, 0, 1.0F, 0.30F, 0.006F },
    [PARTNER_LOOK_GLOW] = { 1.4F, 0.95F, 0.065F, 0.85F, 0.0F, 1.0F, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 0, 1.0F, 0.25F, 0.0F },
    [PARTNER_LOOK_GRADED] = { 1.4F, 0.0F, 0.0F, 0.0F, 0.45F, 0.82F, 0.70F, 0.0F, 0.0F, 0.0F, 0.0F, 0, 1.0F, 0.25F, 0.0F },
    [PARTNER_LOOK_SHADOW] = { 1.4F, 0.0F, 0.0F, 0.0F, 0.0F, 1.0F, 0.0F, 0.0F, 0.60F, 0.035F, 0.030F, 0, 1.0F, 0.25F, 0.0F },
    [PARTNER_LOOK_FOG] = { 1.4F, 0.0F, 0.0F, 0.25F, 0.25F, 0.90F, 0.90F, 0.22F, 0.0F, 0.0F, 0.0F, 0, 1.0F, 0.25F, 0.0F },
    [PARTNER_LOOK_GHOST] = { 2.0F, 0.70F, 0.060F, 0.60F, 0.15F, 0.85F, 0.30F, 0.0F, 0.0F, 0.0F, 0.0F, 0, 0.80F, 0.40F, 0.008F },
    [PARTNER_LOOK_STICKER] = { 0.8F, 0.0F, 0.0F, 0.0F, 0.0F, 1.0F, 0.0F, 0.0F, 0.75F, 0.004F, 0.020F, 0.018F, 1.0F, 0.20F, 0.0F },
};

#ifdef SM_GPU
// The picture with the look's compositing, premultiplied. The quad's corners in clip space (TL, TR, BR, BL); q: the quad's uv, the
// picture's uv = (q - pad) / (1 - 2 pad), clear outside 0..1. Lengths in the picture's uv (the caller converts the look's).
static const char *const kPartnerGLSL =
    "#ifdef VERTEX\n"
    "uniform vec4 u_p01;\n"
    "uniform vec4 u_p23;\n"
    "out vec2 v_q;\n"
    "void main() {\n"
    "  int id = gl_VertexID;\n"
    "  int i = id == 0 || id == 3 ? 0 : id == 1 ? 1 : id == 2 || id == 4 ? 2 : 3;\n"
    "  vec2 p = i == 0 ? u_p01.xy : i == 1 ? u_p01.zw : i == 2 ? u_p23.xy : u_p23.zw;\n"
    "  v_q = vec2(i == 1 || i == 2 ? 1.0 : 0.0, i >= 2 ? 1.0 : 0.0);\n"
    "  gl_Position = vec4(p, 0.0, 1.0);\n"
    "}\n"
    "#endif\n"
    "#ifdef FRAGMENT\n"
    "in vec2 v_q;\n"
    "uniform sampler2D u_pic;\n"
    "uniform vec4 u_box;\n"     // xy: the pad (quad uv), zw: one texel (picture uv)
    "uniform vec4 u_l0;\n"      // feather (texels), glow, glow radius (picture uv, y), rim
    "uniform vec4 u_l1;\n"      // shadow, shadow blur (uv y), shadow offset (uv x, y)
    "uniform vec4 u_l2;\n"      // grade, saturation, brightness, fog
    "uniform vec4 u_l3;\n"      // outline width (uv y), opacity, blur (uv y), flash
    "uniform vec4 u_key;\n"     // the stage's key light (rgb), its brightness factor
    "uniform vec4 u_amb;\n"     // the ambient (rgb), the aspect (w / h of the picture)
    "uniform vec4 u_fogc;\n"    // the fog's colour (rgb), w: the backdrop is there
    "uniform vec4 u_bgr;\n"     // the picture's rect on the screen (uv, y down: x0 y0 x1 y1)
    "uniform sampler2D u_bg;\n" // the frame behind (small)
    "uniform vec4 u_x;\n"       // x: the stage has fog, yzw: its colour
    "layout(location = 0) out vec4 o;\n"
    "vec4 P(vec2 t) {\n"
    "  if (t.x < 0.0 || t.y < 0.0 || t.x > 1.0 || t.y > 1.0) return vec4(0.0);\n"
    "  vec4 c = texture(u_pic, t);\n"
    "  return vec4(c.rgb * c.a, c.a);\n"
    "}\n"
    "float A(vec2 t) { return P(t).a; }\n"
    "void main() {\n"
    "  vec2 t = (v_q - u_box.xy) / (1.0 - 2.0 * u_box.xy);\n"
    "  vec2 ar = vec2(1.0 / max(u_amb.w, 0.05), 1.0);\n"   // a length in uv y as uv x and y (round on the screen)
    "  vec2 tx = u_box.zw;\n"
    "  // the picture: blurred behind the action, its matte feathered\n"
    "  vec4 pic = P(t);\n"
    "  float br = u_l3.z;\n"
    "  if (br > 0.0005) {\n"
    "    vec4 s = pic;\n"
    "    for (int k = 0; k < 8; k++) {\n"
    "      float a = 0.7853982 * float(k);\n"
    "      s += P(t + vec2(cos(a), sin(a)) * ar * br) + P(t + vec2(cos(a + 0.39), sin(a + 0.39)) * ar * br * 0.5);\n"
    "    }\n"
    "    pic = s / 17.0;\n"
    "  }\n"
    "  float fe = u_l0.x;\n"
    "  if (fe > 0.01) {\n"
    "    float s = pic.a;\n"
    "    for (int k = 0; k < 6; k++) {\n"
    "      float a = 1.0471976 * float(k);\n"
    "      s += A(t + vec2(cos(a), sin(a)) * tx * fe);\n"
    "    }\n"
    "    float fa = smoothstep(0.08, 0.92, s / 7.0);\n"
    "    pic *= pic.a > 1e-4 ? min(fa / pic.a, 1.0) : 0.0;\n"
    "  }\n"
    "  vec3 col = pic.a > 1e-4 ? pic.rgb / pic.a : vec3(0.0);\n"
    "  // the frame behind the picture: its colours over the picture's rect and around it (a broad average)\n"
    "  vec3 bg = vec3(0.0);\n"
    "  if (u_fogc.w > 0.5) {\n"
    "    vec2 c0 = 0.5 * (u_bgr.xy + u_bgr.zw), hs = 0.65 * (u_bgr.zw - u_bgr.xy);\n"
    "    for (int j = 0; j < 4; j++)\n"
    "      for (int i = 0; i < 4; i++) bg += texture(u_bg, clamp(c0 + hs * (vec2(float(i), float(j)) / 1.5 - 1.0), 0.0, 1.0)).rgb;\n"
    "    bg /= 16.0;\n"
    "  }\n"
    "  float bl = dot(bg, vec3(0.2126, 0.7152, 0.0722));\n"
    "  vec3 bgn = bg / max(max(bg.r, max(bg.g, bg.b)), 0.04);\n"   // its hue at full value
    "  // the light: the stage's key light, toward the frame's colour where there is one\n"
    "  vec3 lit = u_fogc.w > 0.5 ? mix(u_key.rgb, mix(vec3(1.0), bgn, 0.85), 0.7) : u_key.rgb * 0.7 + u_amb.rgb * 0.3;\n"
    "  vec3 glowc = u_fogc.w > 0.5 ? mix(u_key.rgb, bgn, 0.65) : u_key.rgb;\n"
    "  // the grade toward that light, the saturation, the brightness (the frame's), the haze (the fog's colour, else the frame's)\n"
    "  float l = dot(col, vec3(0.2126, 0.7152, 0.0722));\n"
    "  col = mix(col, col * lit / max(dot(lit, vec3(0.2126, 0.7152, 0.0722)), 0.3), u_l2.x);\n"
    "  col = mix(vec3(dot(col, vec3(0.2126, 0.7152, 0.0722))), col, u_l2.y);\n"
    "  float kb = u_fogc.w > 0.5 ? clamp(0.80 + 0.5 * bl, 0.80, 1.05) : u_key.w;\n"
    "  col *= mix(1.0, kb, u_l2.z);\n"
    "  vec3 haze = u_x.x > 0.5 ? u_x.yzw : bg;\n"   // the stage's fog colour, else the frame's
    "  col = mix(col, haze, u_x.x > 0.5 ? u_l2.w : u_fogc.w > 0.5 ? u_l2.w * clamp(bl * 2.5, 0.25, 1.0) : 0.0);\n"   // (a dark frame hazes less: kept legible)
    "  // the rim: the matte's inner edge lit in the key light's colour\n"
    "  float rimw = u_l0.w;\n"
    "  if (rimw > 0.0 && pic.a > 0.0) {\n"
    "    float e = 1.0;\n"
    "    for (int k = 0; k < 8; k++) {\n"
    "      float a = 0.7853982 * float(k);\n"
    "      e = min(e, A(t + vec2(cos(a), sin(a)) * ar * 0.012));\n"
    "    }\n"
    "    col += glowc * rimw * 0.55 * (1.0 - e) * smoothstep(0.0, 0.5, l + 0.2);\n"
    "  }\n"
    "  col = mix(col, vec3(1.0), u_l3.w * 0.55);\n"
    "  vec4 res = vec4(0.0);\n"
    "  // the drop shadow\n"
    "  if (u_l1.x > 0.0) {\n"
    "    vec2 st = t - u_l1.zw;\n"
    "    float s = A(st), r = u_l1.y;\n"
    "    if (r > 0.0) {\n"
    "      for (int k = 0; k < 8; k++) {\n"
    "        float a = 0.7853982 * float(k);\n"
    "        s += A(st + vec2(cos(a), sin(a)) * ar * r) + A(st + vec2(cos(a + 0.39), sin(a + 0.39)) * ar * r * 0.5);\n"
    "      }\n"
    "      s /= 17.0;\n"
    "    }\n"
    "    res = vec4(0.0, 0.0, 0.0, s * u_l1.x);\n"
    "  }\n"
    "  // the outer glow in the key light's colour\n"
    "  if (u_l0.y > 0.0) {\n"
    "    float g = 0.0;\n"
    "    for (int k = 0; k < 12; k++) {\n"
    "      float a = 0.5235988 * float(k);\n"
    "      vec2 d = vec2(cos(a), sin(a)) * ar * u_l0.z;\n"
    "      g += A(t + d) + A(t + d * 0.5) * 1.5;\n"
    "    }\n"
    "    g = clamp(g / 30.0 * 1.6, 0.0, 1.0) * u_l0.y;\n"
    "    vec4 gc = vec4(glowc * g, g * 0.85);\n"
    "    res = gc + res * (1.0 - gc.a);\n"
    "  }\n"
    "  // the sticker's outline\n"
    "  if (u_l3.x > 0.0) {\n"
    "    float m = 0.0;\n"
    "    for (int k = 0; k < 16; k++) {\n"
    "      float a = 0.3926991 * float(k);\n"
    "      m = max(m, A(t + vec2(cos(a), sin(a)) * ar * u_l3.x));\n"
    "      m = max(m, A(t + vec2(cos(a), sin(a)) * ar * u_l3.x * 0.5));\n"
    "    }\n"
    "    float oa = smoothstep(0.2, 0.5, m);\n"
    "    vec4 oc = vec4(vec3(0.97) * oa, oa);\n"
    "    res = oc + res * (1.0 - oc.a);\n"
    "  }\n"
    "  vec4 pc = vec4(col * pic.a, pic.a);\n"
    "  res = pc + res * (1.0 - pc.a);\n"
    "  o = clamp(res * u_l3.y, 0.0, 1.0);\n"
    "}\n"
    "#endif\n";

static struct { bool tried, ready; CgProg prog; } G;

static bool gpu_init(void)
{
    if (G.ready) return true;
    if (G.tried || !cg_dev()) return false;
    G.tried = true;
    if (!cg_init() || !cg_compile(&G.prog, kPartnerGLSL, false, NULL, "partner")) {
        SDL_Log("partner: the program didn't build");
        return false;
    }
    // the screen's pass in a match has the scene's depth; the victory screen's capture draws into an RGBA8 target
    const SDL_GPUTextureFormat cf[2] = { gfx_gpu_screen_format(cg_dev()), cg_fmt(GFX_FMT_RGBA8) }, df[2] = { SDL_GPU_TEXTUREFORMAT_INVALID, gfx_gpu_depth_format() };
    for (int i = 0; i < 2; i++)
        for (int j = 0; j < 2; j++) cg_warm(&G.prog, CG_PREMUL, cf[i], df[j]);
    G.ready = true;
    return true;
}
#endif

#ifdef SM_GPU
// The backdrop: the capture shrunk to BG_W x BG_H (two linear blits: a quarter-ish, then the small one), and the copy of the frame back
// onto the screen.
#define BG_W 64u
#define BG_H 36u
#define BG_MID_W 320u
#define BG_MID_H 180u
static const char *const kCopyGLSL =
    "#ifdef VERTEX\n"
    "out vec2 v_uv;\n"
    "void main() { vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2)); v_uv = p; gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0); }\n"
    "#endif\n"
    "#ifdef FRAGMENT\n"
    "in vec2 v_uv;\n"
    "uniform sampler2D u_src;\n"
    "layout(location = 0) out vec4 o;\n"
    "void main() { o = vec4(texture(u_src, vec2(v_uv.x, 1.0 - v_uv.y)).rgb, 1.0); }\n"
    "#endif\n";
static struct { bool tried, ready; CgProg copy; GfxTarget *mid, *small; } B;

static bool bg_init(void)
{
    if (B.ready) return true;
    GfxDevice *dev = cg_dev();
    if (B.tried || !dev) return false;
    B.tried = true;
    if (!cg_init() || !cg_compile(&B.copy, kCopyGLSL, false, NULL, "partner backdrop copy")) return false;
    B.mid = gfx_target_create(dev, BG_MID_W, BG_MID_H, GFX_FMT_RGBA8, false);
    B.small = gfx_target_create(dev, BG_W, BG_H, GFX_FMT_RGBA8, false);
    if (!B.mid || !B.small) return false;
    const SDL_GPUTextureFormat cf = gfx_gpu_screen_format(dev), df[2] = { SDL_GPU_TEXTUREFORMAT_INVALID, gfx_gpu_depth_format() };
    for (int j = 0; j < 2; j++) cg_warm(&B.copy, CG_OPAQUE, cf, df[j]);
    B.ready = true;
    return true;
}

static void bg_reopen(GfxDevice *dev, bool clear_depth)
{
    GfxPassDesc pd = { 0 };
    pd.depth_load = clear_depth ? GFX_LOAD_CLEAR : GFX_LOAD_LOAD;
    pd.clear_depth = 1.0F;
    pd.keep_depth = true;
    gfx_pass_begin(dev, &pd);
}
#endif

bool partner_capture_begin(const FSession *s)
{
#ifdef SM_GPU
    if (!partner_on() || gfx_backend_is_gl() || !s || s->st.phase != SESSION_MATCH) return false;
    static int every = -1;
    if (every < 0) every = getenv("SM_PARTNER_BG_EVERY") ? atoi(getenv("SM_PARTNER_BG_EVERY")) : PARTNER_BG_EVERY;   // (0: never; the cost's measure)
    if (every <= 0 || ++P.cap_frame < (u32)every) return false;
    GfxDevice *dev = cg_dev();
    if (!dev || !bg_init()) return false;
    P.cap_frame = 0;
    gfx_pass_end(dev);
    if (!gfx_gpu_screen_capture_begin(dev)) {
        bg_reopen(dev, false);
        return false;
    }
    bg_reopen(dev, true);
    return true;
#else
    (void)s;
    return false;
#endif
}

void partner_capture_end(void)
{
#ifdef SM_GPU
    GfxDevice *dev = cg_dev();
    if (!dev) return;
    gfx_pass_end(dev);
    gfx_gpu_screen_capture_end(dev);
    u32 cw = 0, ch = 0;
    SDL_GPUTexture *cap = gfx_gpu_screen_capture(dev, &cw, &ch);
    if (cap && cw && ch) {
        SDL_GPUBlitInfo bi;
        memset(&bi, 0, sizeof bi);
        bi.source.texture = cap, bi.source.w = cw, bi.source.h = ch;
        bi.destination.texture = gfx_gpu_target_texture(B.mid), bi.destination.w = BG_MID_W, bi.destination.h = BG_MID_H;
        bi.load_op = SDL_GPU_LOADOP_DONT_CARE, bi.filter = SDL_GPU_FILTER_LINEAR;
        SDL_BlitGPUTexture(gfx_gpu_cmdbuf(dev), &bi);
        bi.source.texture = gfx_gpu_target_texture(B.mid), bi.source.w = BG_MID_W, bi.source.h = BG_MID_H;
        bi.destination.texture = gfx_gpu_target_texture(B.small), bi.destination.w = BG_W, bi.destination.h = BG_H;
        SDL_BlitGPUTexture(gfx_gpu_cmdbuf(dev), &bi);
        P.bg_ok = true;
    }
    bg_reopen(dev, false);
    SDL_GPUTextureFormat cf, df;
    if (cap && gfx_gpu_pass_formats(dev, &cf, &df)) {   // the frame itself, onto the screen
        Gpu2DBlocks u;
        gpu2d_blocks_init(&u);
        CgTex t = { "u_src", cap, false, false };
        SDL_GPUGraphicsPipeline *pl = cg_pipeline(&B.copy, CG_OPAQUE, cf, df, false);
        if (!pl) pl = cg_pipeline(&B.copy, CG_OPAQUE, cf, df, true);
        if (pl) cg_draw(&B.copy, pl, &u, &t, 1, NULL, 3);
    }
#endif
}

static f32 clampf(f32 v, f32 lo, f32 hi) { return v < lo ? lo : v > hi ? hi : v; }

// One partner's quad: its centre (UI units), height (the picture's, UI units), rotation; the screen's visible rect.
static void draw_one(const PartnerState *ps, const PartnerPic *pic, f32 ux, f32 uy, f32 ph, f32 ang, f32 alpha, const StageLight *L, f32 x0, f32 y0,
                     f32 W, f32 H)
{
    const LookParams *lp = &kLooks[P.look];
    const f32 aspect = (f32)pic->w / (f32)pic->h, pw = ph * aspect;
    const f32 qh = ph * (1.0F + 2.0F * PT_PAD), qw = pw + 2.0F * PT_PAD * ph;
    const f32 c = cosf(ang), s = sinf(ang);
    const f32 lx[4] = { -0.5F * qw, 0.5F * qw, 0.5F * qw, -0.5F * qw }, ly[4] = { -0.5F * qh, -0.5F * qh, 0.5F * qh, 0.5F * qh };
    f32 clip[8];
    for (int k = 0; k < 4; k++) {   // (UI y down; a positive angle turns clockwise on the screen)
        const f32 X = ux + lx[k] * c - ly[k] * s, Y = uy + lx[k] * s + ly[k] * c;
        clip[2 * k] = (X - x0) / W * 2.0F - 1.0F, clip[2 * k + 1] = 1.0F - (Y - y0) / H * 2.0F;
    }
#ifdef SM_GPU
    if (!gfx_backend_is_gl() && gpu_init()) {
        SDL_GPUTextureFormat cf, df;
        if (!gfx_gpu_pass_formats(cg_dev(), &cf, &df)) return;
        Gpu2DBlocks u;
        gpu2d_blocks_init(&u);
        // the pad in the quad's uv; one texel of the picture at its size on the screen (the feather counts screen pixels at 1080 p)
        const f32 tpx = ph / (f32)pic->h;   // UI units per texel
        const f32 ui_px = H / 1080.0F;     // UI units per 1080p pixel
        const f32 box[4] = { PT_PAD * ph / qw, PT_PAD, ui_px / tpx / (f32)pic->w, ui_px / tpx / (f32)pic->h };
        const f32 l0[4] = { lp->feather, lp->glow, lp->glow_r, lp->rim };
        // the shadow cast away from the key light (its screen direction), a little down always
        const f32 so = lp->shadow_off;
        f32 sdx = -L->dir[0], sdy = L->dir[1];   // (uv y down: the light up means the shadow down)
        const f32 sdl = sqrtf(sdx * sdx + sdy * sdy);
        sdx = sdl > 1e-3F ? sdx / sdl : 0.5F, sdy = sdl > 1e-3F ? sdy / sdl : 0.8F;
        if (sdy < 0.5F) sdy = 0.5F;
        const f32 l1[4] = { lp->shadow, lp->shadow_r, so * sdx / aspect, so * sdy };
        const f32 kb = clampf(L->bright, 0.55F, 1.1F);
        const f32 l2[4] = { lp->grade, lp->sat, lp->bright, lp->fog };
        const f32 ux4[4] = { L->fog_on, L->fog[0], L->fog[1], L->fog[2] };
        const f32 bgr[4] = { (ux - 0.5F * qw - x0) / W, (uy - 0.5F * qh - y0) / H, (ux + 0.5F * qw - x0) / W, (uy + 0.5F * qh - y0) / H };
        const f32 l3[4] = { lp->outline, alpha, lp->behind_blur * ps->behind, ps->flash };
        const f32 key[4] = { L->key[0], L->key[1], L->key[2], kb }, amb[4] = { L->amb[0], L->amb[1], L->amb[2], aspect };
        const bool bg = P.bg_ok && B.small;
        const f32 fogc[4] = { L->fog[0], L->fog[1], L->fog[2], bg ? 1.0F : 0.0F };
        const f32 p01[4] = { clip[0], clip[1], clip[2], clip[3] }, p23[4] = { clip[4], clip[5], clip[6], clip[7] };
        cg_set(&u, &G.prog, "u_p01", p01, 16), cg_set(&u, &G.prog, "u_p23", p23, 16);
        cg_set(&u, &G.prog, "u_box", box, 16), cg_set(&u, &G.prog, "u_l0", l0, 16), cg_set(&u, &G.prog, "u_l1", l1, 16);
        cg_set(&u, &G.prog, "u_l2", l2, 16), cg_set(&u, &G.prog, "u_l3", l3, 16), cg_set(&u, &G.prog, "u_key", key, 16);
        cg_set(&u, &G.prog, "u_amb", amb, 16), cg_set(&u, &G.prog, "u_fogc", fogc, 16), cg_set(&u, &G.prog, "u_x", ux4, 16), cg_set(&u, &G.prog, "u_bgr", bgr, 16);
        CgTex t[2] = { { "u_pic", (SDL_GPUTexture *)mesh_image_native(pic->img), true, false },
                       { "u_bg", bg ? gfx_gpu_target_texture(B.small) : (SDL_GPUTexture *)mesh_image_native(pic->img), true, false } };
        SDL_GPUGraphicsPipeline *pl = cg_pipeline(&G.prog, CG_PREMUL, cf, df, false);
        if (!pl) pl = cg_pipeline(&G.prog, CG_PREMUL, cf, df, true);   // (a pass of formats not warmed: built once, here)
        if (pl) cg_draw(&G.prog, pl, &u, t, 2, NULL, 6);
        return;
    }
#endif
    // the gl backend: the picture upright, unrotated, without the look
    (void)L, (void)ps;
    const f32 cx = (ux - x0) / W * 2.0F - 1.0F, cy = 1.0F - (uy - y0) / H * 2.0F, hw = pw / W, hh = ph / H;
    const f32 cl[4] = { cx - hw, cy + hh, cx + hw, cy - hh }, uv[4] = { 0, 0, 1, 1 }, tint[4] = { 1, 1, 1, alpha };
    mesh_image_draw(pic->img, cl, uv, tint);
}

// ---- the motion ----
typedef struct FighterOnScreen {
    bool on;
    f32 x, y;      // canonical: its position
    f32 h;         // canonical: its height
    f32 ux, uy;    // UI: its feet
    f32 uh;        // UI: its height on the screen
    f32 kx, ky;    // UI units per canonical unit at it (x right, y: negative, the UI's y runs down)
    bool in_blast; // inside the stage's blast zone
} FighterOnScreen;

static f32 s_height[SESSION_MAX_PLAYERS];
static s32 s_height_kind[SESSION_MAX_PLAYERS];

static Vec2 to_ui(const PartnerView *v, Vec2 p)
{
    return v->view_proj ? camera_world_to_ui_vp(v->view_proj, v->fb_w, v->fb_h, p) : camera_world_to_ui(v->cc, v->ch, v->fb_w, v->fb_h, p);
}

static u64 s_logged_tick;
void partner_draw(struct Models *m, const FSession *s, const Manifest *man, const PartnerView *v)
{
    P.frame++;
    P.shown = 0;
    if (!partner_on() || !s || !v || !man || s->st.phase != SESSION_MATCH) {
        if (P.have_clock) partner_reset();
        return;
    }
    const World *w = &s->sim.world;
    f32 x0, y0, x1, y1;
    ui_render_visible(v->fb_w, v->fb_h, &x0, &y0, &x1, &y1);
    const f32 W = x1 - x0, H = y1 - y0;
    if (W <= 0.0F || H <= 0.0F) return;
    // the clock: the match's shown tick; a new match (its seed or an earlier tick) starts every partner fresh
    const f64 now = (f64)w->tick + (f64)v->alpha;
    const u64 match = ((u64)s->st.desc.seed << 8) ^ (u64)s->st.match_count;
    if (match != P.match) partner_reset(), P.match = match;
    f64 dtk = P.have_clock ? now - P.clock : 0.0;
    if (dtk < 0.0 || dtk > 30.0) {   // (a rollback, a seek: placed again)
        for (s32 p = 0; p < SESSION_MAX_PLAYERS; p++) P.st[p].live = false;
        dtk = 0.0;
    }
    P.clock = now, P.have_clock = true;
    const f32 dt = (f32)(dtk / 60.0);   // seconds of the match
    const f32 tsec = (f32)(now / 60.0);
    const MatchAssets *as = world_assets(w);
    const Stage *stg = as && as->stage_game ? world_stage_for(w, as->stage_game) : NULL;
    const f32 ss = as && as->stage_game && as->games[as->stage_game] && as->games[as->stage_game]->unit_scale > 0.0F ? as->games[as->stage_game]->unit_scale : 1.0F;
    // every player's fighter on the screen
    FighterOnScreen F[SESSION_MAX_PLAYERS];
    memset(F, 0, sizeof F);
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *e = &w->entities[i];
        const s32 port = e->fighter.port;
        if (!fsession_player_entity(w, e) || port < 0 || port >= SESSION_MAX_PLAYERS || !s->st.desc.slot[port].active) continue;
        if (e->game <= SM_GAME_NONE || e->game >= SM_GAME_COUNT) continue;
        const f32 sc = entity_game(w, e)->unit_scale > 0.0F ? entity_game(w, e)->unit_scale : 1.0F;
        if (s_height_kind[port] != s->st.desc.slot[port].kind + 1) s_height_kind[port] = s->st.desc.slot[port].kind + 1, s_height[port] = 0.0F;
        if (e->coll.diamond.top > s_height[port]) s_height[port] = e->coll.diamond.top;
        const f32 h = (s_height[port] > 0.0F ? s_height[port] : 10.0F / sc) * sc;
        const Vec2 pos = debug_entity_pos(w, v->prev, v->alpha, i);
        FighterOnScreen *f = &F[port];
        f->on = true, f->x = pos.x, f->y = pos.y, f->h = h;
        const Vec2 a = to_ui(v, pos), b = to_ui(v, (Vec2){ pos.x, pos.y + h }), c = to_ui(v, (Vec2){ pos.x + h, pos.y });
        f->ux = a.x, f->uy = a.y, f->uh = fabsf(b.y - a.y);
        f->kx = (c.x - a.x) / h, f->ky = (b.y - a.y) / h;
        f->in_blast = !stg || (pos.x >= stg->blast.left * ss && pos.x <= stg->blast.right * ss && pos.y >= stg->blast.bottom * ss && pos.y <= stg->blast.top * ss);
    }
    StageLight L;
    stage_light(m, w, &L);
    static int dbg = -1;
    if (dbg < 0) dbg = getenv("SM_PARTNER_LOG") ? 1 : 0;
    if (dbg && w->tick / 120 != s_logged_tick) {
        s_logged_tick = w->tick / 120;
        SDL_Log("partner: tick %llu light key (%.2f %.2f %.2f) amb (%.2f %.2f %.2f) bright %.2f fog %.0f (%.2f %.2f %.2f) dir (%.2f %.2f)", (unsigned long long)w->tick,
                (double)L.key[0], (double)L.key[1], (double)L.key[2], (double)L.amb[0], (double)L.amb[1], (double)L.amb[2], (double)L.bright, (double)L.fog_on,
                (double)L.fog[0], (double)L.fog[1], (double)L.fog[2], (double)L.dir[0], (double)L.dir[1]);
    }
    const bool counting = sm_counting_down(w);
    for (s32 p = 0; p < SESSION_MAX_PLAYERS; p++) {
        PartnerState *ps = &P.st[p];
        const MatchSlot *sl = &s->st.desc.slot[p];
        if (!sl->active || sl->fighter < 0 || sl->fighter >= man->count) {
            memset(ps, 0, sizeof *ps);
            continue;
        }
        if (!ps->art) {
            ps->art = weebart_find((ManifestGame)sl->game, man->f[sl->fighter].id, sl->costume < 0 ? 0 : sl->costume);
            ps->pic = -1, ps->ko_t = -1.0F, ps->seed = (f32)(p * 2.399963F), ps->side = (p & 1) ? 1 : -1, ps->want = ps->side;
            ps->last_kos = w->rules.kos[p];
            if (!ps->art) {
                ps->seed = -1.0F;   // (asked: none)
                continue;
            }
        }
        if (!ps->art) continue;
        const s32 k = pic_get(ps->art);
        if (k < 0) continue;
        const PartnerPic *pic = &P.pics[k];
        const f32 aspect = (f32)pic->w / (f32)pic->h;
        ps->aspect = aspect, ps->pic = k;
        const FighterOnScreen *f = &F[p];
        // the hit and the KO, from the sim's state (read only)
        const Entity *fe = NULL;
        for (s32 i = 0; i < w->nentities && !fe; i++)
            if (fsession_player_entity(w, &w->entities[i]) && w->entities[i].fighter.port == p) fe = &w->entities[i];
        const u16 kos = w->rules.kos[p];
        if (kos != ps->last_kos) {
            if (kos > ps->last_kos && ps->live && ps->ko_t < 0.0F) {   // the KO: spun away along the way the fighter left, faded
                f32 dx = f->on ? f->ux - 0.5F * (x0 + x1) : ps->ko_ux - 0.5F * (x0 + x1), dy = f->on ? f->uy - 0.5F * (y0 + y1) : ps->ko_uy - 0.5F * (y0 + y1);
                const f32 dl = sqrtf(dx * dx + dy * dy);
                dx = dl > 1e-3F ? dx / dl : 0.0F, dy = dl > 1e-3F ? dy / dl : -1.0F;
                ps->ko_t = 0.0F, ps->ko_dx = dx, ps->ko_dy = dy;
                P.nko++, P.ko_tick = w->tick;
                ps->angv += (dx >= 0.0F ? 1.0F : -1.0F) * 11.0F;
                if (dbg) SDL_Log("partner: P%d KO at tick %llu (session %llu)", p + 1, (unsigned long long)w->tick, (unsigned long long)s->st.tick);
            }
            ps->last_kos = kos;
        }
        if (fe) {
            const f32 pct = fe->fighter.percent;
            const s32 hl = fe->fighter.hitlag;
            const bool took = pct > ps->last_pct + 0.5F || (hl > 0 && ps->last_hitlag == 0 && fe->fighter.hitstun > 0);
            if (took && ps->live && ps->ko_t < 0.0F && dt > 0.0F) {
                const f32 dmg = pct > ps->last_pct ? pct - ps->last_pct : 0.0F;
                const f32 str = clampf(dmg / 16.0F + (f32)hl / 22.0F, 0.2F, 1.0F);
                // the jolt: away from the fighter and a little up, and a tilt the way it's pushed
                const f32 away = (f32)ps->side;
                const f32 phw = ps->ph_last > 0.0F && f->kx != 0.0F ? ps->ph_last / fabsf(f->kx) : f->h;   // the picture's height, canonical
                ps->vx += away * (0.5F + 1.3F * str) * phw;
                ps->vy += (0.3F + 0.7F * str) * phw;
                ps->angv += away * (2.5F + 8.0F * str);
                ps->flash = 0.35F + 0.65F * str;
                ps->shake = 0.012F + 0.02F * str;
                if (dbg) SDL_Log("partner: P%d hit at tick %llu (session %llu): damage %.1f hitlag %d strength %.2f", p + 1, (unsigned long long)w->tick, (unsigned long long)s->st.tick, (double)dmg, hl, (double)str);
            }
            if (hl == 0) ps->shake = 0.0F;
            ps->last_pct = pct, ps->last_hitlag = hl;
        }
        // the KO's flight
        if (ps->ko_t >= 0.0F) {
            ps->ko_t += dt;
            ps->angv *= expf(-1.2F * dt);
            ps->ang += ps->angv * dt;
            const f32 a = clampf(1.0F - ps->ko_t / PT_KO_SECS, 0.0F, 1.0F);
            const f32 ph = ps->ph_last;
            const f32 fly = ps->ko_t * ps->ko_t * 0.35F * H + ps->ko_t * 0.18F * H;   // (drifting off the way its fighter went, not shot away)
            const f32 ux = ps->ko_ux + ps->ko_dx * fly, uy = ps->ko_uy + ps->ko_dy * fly;
            if (a > 0.0F && ph > 0.0F) {
                draw_one(ps, pic, ux, uy, ph * (1.0F - 0.25F * (1.0F - a)), ps->ang, a * a * kLooks[P.look].alpha, &L, x0, y0, W, H);
                P.shown++;
            }
            // back once the fighter is again inside the blast zone (and the KO's done)
            if (ps->ko_t > PT_KO_SECS && f->on && f->in_blast && !w->rules.out[p]) ps->ko_t = -1.0F, ps->live = false, ps->fade = 0.0F, ps->ang = 0.0F, ps->angv = 0.0F;
            continue;
        }
        if (!f->on || !f->in_blast) {
            ps->fade = fmaxf(0.0F, ps->fade - dt / PT_BACK_SECS);
            if (!f->on) ps->live = false;
            if (!f->on) continue;
        }
        // the size: from the fighter's on-screen height, kept within the screen's bounds
        const f32 ph = clampf(PT_SIZE_FIGHTER * f->uh, PT_SIZE_MIN * H, PT_SIZE_MAX * H), pw = ph * aspect;
        ps->ph_last = ph;
        // the side: away from the nearest opponent near it, else from the screen's centre; the other side when this one runs off the screen
        f32 best = 1e30F, ox = 0.0F;
        for (s32 q = 0; q < SESSION_MAX_PLAYERS; q++) {
            if (q == p || !F[q].on) continue;
            const f32 dx = F[q].ux - f->ux, dy = (F[q].uy - 0.5F * F[q].uh) - (f->uy - 0.5F * f->uh);
            const f32 d = dx * dx + 2.0F * dy * dy;
            if (d < best) best = d, ox = F[q].ux;
        }
        s32 want = best < (0.45F * W) * (0.45F * W) ? (f->ux >= ox ? 1 : -1) : (f->ux >= 0.5F * (x0 + x1) ? 1 : -1);
        const f32 reach = 0.32F * f->uh + 0.5F * pw + 0.012F * H;
        const f32 mx0 = x0 + PT_MARGIN * H + 0.5F * pw, mx1 = x1 - PT_MARGIN * H - 0.5F * pw;
        if (f->ux + (f32)want * reach > mx1 + 0.35F * pw || f->ux + (f32)want * reach < mx0 - 0.35F * pw) want = -want;
        if (want != ps->side) {
            ps->want_n = want == ps->want ? ps->want_n + (s32)(dtk + 0.5) : 0;
            ps->want = want;
            if (ps->want_n >= PT_SIDE_HOLD || !ps->live) ps->side = want, ps->want_n = 0;
        } else ps->want_n = 0;
        // the target: beside and above the shoulder on that side, on the screen, its bottom over the damage display where it can be
        f32 tx = f->ux + (f32)ps->side * reach, ty = f->uy - f->uh + 0.05F * ph;
        const f32 my0 = y0 + PT_MARGIN * H + 0.5F * ph, my1 = y1 - PT_MARGIN * H - 0.5F * ph, myh = y1 - PT_HUD_BAND * H - 0.5F * ph;
        // apart from the other partners (where they were last frame): pushed along the shorter way out of their overlap
        for (s32 q = 0; q < SESSION_MAX_PLAYERS; q++) {
            const PartnerState *o = &P.st[q];
            if (q == p || !o->live || o->ko_t >= 0.0F || o->ph_last <= 0.0F || !o->art || o->pic < 0) continue;
            const f32 ow = o->ph_last * o->aspect;
            const f32 ix = 0.5F * (pw + ow) - fabsf(tx - o->ko_ux), iy = 0.5F * (ph + o->ph_last) - fabsf(ty - o->ko_uy);
            if (ix <= 0.0F || iy <= 0.0F) continue;
            if (ix * 0.8F < iy) tx += (tx >= o->ko_ux ? 0.6F : -0.6F) * ix;
            else ty += (ty >= o->ko_uy ? 0.6F : -0.6F) * iy;
        }
        tx = clampf(tx, mx0, mx1);
        ty = clampf(ty, my0, fmaxf(my0, fminf(my1, myh)));
        // to the fighter's plane (canonical): the spring runs there, so the camera's moves don't drag it
        const f32 kx = fabsf(f->kx) > 1e-6F ? f->kx : 1.0F, ky = fabsf(f->ky) > 1e-6F ? f->ky : -1.0F;
        const f32 wx = f->x + (tx - f->ux) / kx, wy = f->y + (ty - f->uy) / ky;
        if (!ps->live) {
            ps->px = wx, ps->py = wy, ps->vx = ps->vy = 0.0F, ps->ang = ps->angv = 0.0F, ps->live = true;
            if (!counting || ps->fade <= 0.0F) ps->fade = 0.0F;
        }
        // the springs, in steps of at most a tick
        f32 left = dt;
        while (left > 0.0F) {
            const f32 h = fminf(left, 1.0F / 60.0F);
            left -= h;
            const f32 om = 2.0F * 3.14159265F * PT_SPRING_HZ, oa = 2.0F * 3.14159265F * PT_TILT_HZ;
            ps->vx += (om * om * (wx - ps->px) - 2.0F * PT_SPRING_ZETA * om * ps->vx) * h;
            ps->vy += (om * om * (wy - ps->py) - 2.0F * PT_SPRING_ZETA * om * ps->vy) * h;
            ps->px += ps->vx * h, ps->py += ps->vy * h;
            ps->angv += (-oa * oa * ps->ang - 2.0F * PT_TILT_ZETA * oa * ps->angv) * h;
            ps->ang = clampf(ps->ang + ps->angv * h, -PT_TILT_MAX, PT_TILT_MAX);
        }
        ps->fade = fminf(1.0F, ps->fade + dt / PT_BACK_SECS);
        ps->flash *= expf(-9.0F * dt);
        // on the screen: the spring's point, the bob and the drift, the lean into its motion, the hitlag's shake, kept on the screen
        f32 ux = f->ux + (ps->px - f->x) * kx, uy = f->uy + (ps->py - f->y) * ky;
        ux += 0.022F * ph * sinf(tsec * 1.70F + ps->seed) + 0.010F * ph * sinf(tsec * 0.63F + 2.0F * ps->seed);
        uy += 0.030F * ph * sinf(tsec * 2.45F + ps->seed);
        if (ps->shake > 0.0F) ux += ps->shake * ph * sinf(tsec * 95.0F), uy += 0.5F * ps->shake * ph * sinf(tsec * 71.0F + 1.0F);
        ux = clampf(ux, mx0, mx1), uy = clampf(uy, my0, fmaxf(my0, my1));
        const f32 lean = clampf(ps->vx * kx / H * -0.05F, -0.10F, 0.10F);
        const f32 ang = ps->ang + lean + 0.022F * sinf(tsec * 1.15F + 3.0F * ps->seed);
        // over the action: how much of the picture covers a fighter (its own or another's)
        f32 cover = 0.0F;
        for (s32 q = 0; q < SESSION_MAX_PLAYERS; q++) {
            if (!F[q].on) continue;
            const f32 fx0 = F[q].ux - 0.35F * F[q].uh, fx1 = F[q].ux + 0.35F * F[q].uh, fy0 = F[q].uy - F[q].uh, fy1 = F[q].uy;
            const f32 ix = fminf(fx1, ux + 0.5F * pw) - fmaxf(fx0, ux - 0.5F * pw), iy = fminf(fy1, uy + 0.5F * ph) - fmaxf(fy0, uy - 0.5F * ph);
            if (ix > 0.0F && iy > 0.0F) cover += ix * iy / fmaxf(0.7F * F[q].uh * F[q].uh, 1.0F);
        }
        const f32 bt = clampf(cover * 1.5F, 0.0F, 1.0F);
        ps->behind += (bt - ps->behind) * (1.0F - expf(-8.0F * dt));
        ps->ko_ux = ux, ps->ko_uy = uy;
        if (dbg && w->tick % 60 == 0)
            SDL_Log("partner: P%d tick %llu fighter ui (%.0f %.0f) h %.0f target (%.0f %.0f) at (%.0f %.0f) side %d ph %.0f of H %.0f", p + 1, (unsigned long long)w->tick,
                    (double)f->ux, (double)f->uy, (double)f->uh, (double)tx, (double)ty, (double)ux, (double)uy, ps->side, (double)ph, (double)H);
        const LookParams *lp = &kLooks[P.look];
        const f32 offs = f->in_blast && f->uy > y0 - 0.02F * H && f->uy - f->uh < y1 && f->ux > x0 && f->ux < x1 ? 1.0F : 0.6F;   // (its fighter off the screen: fainter)
        const f32 a = ps->fade * ps->fade * (3.0F - 2.0F * ps->fade) * lp->alpha * (1.0F - lp->behind_fade * ps->behind) * offs;
        if (a <= 0.003F) continue;
        draw_one(ps, pic, ux, uy, ph, ang, a, &L, x0, y0, W, H);
        P.shown++;
    }
}

void partner_shutdown(void)
{
    for (size_t i = 0; i < sizeof P.pics / sizeof P.pics[0]; i++) mesh_image_destroy(P.pics[i].img);
    memset(&P.pics, 0, sizeof P.pics);
#ifdef SM_GPU
    if (G.ready) cg_destroy(&G.prog);
    G.ready = G.tried = false;
    if (B.mid) gfx_target_destroy(cg_dev(), B.mid);
    if (B.small) gfx_target_destroy(cg_dev(), B.small);
    if (B.ready) cg_destroy(&B.copy);
    memset(&B, 0, sizeof B);
#endif
}
