// backdrop_sm4sh_sky.c — Smash 4's character-select sky: the bright pastel sky with its drifting mist, floating blocks and
// light rays the game draws behind everything (backdrop.h; research/ui_backdrops.md "Smash 4: the sky"), and the whole
// select backdrop ("sm4sh:css": the sky, then the flame band over it, both where the game puts them).
//
// What the game draws (Cemu draw log of the character select, 1.1.7, draws 2..35 of a frame, before the flame's): one Lumen
// movie, ui/lumen/com_bg02/com_bg02.lm (1920x1080, 60 fps; atlases img-00000 BC3, img-00001 BC5, img-00002 BC4), whose root's
// "in" / "out" labels only fade one sprite (character 35) in and out. That sprite places, bottom to top: the sky picture
// (a 1920x1080 quad of atlas 0's top 1024x576, normal blend); four mist puffs (a 200-frame sprite each, blend add: a soft
// cloud of atlas 1 whose red channel is the coverage, drifting and fading); a stack of floating blocks (a 170-frame sprite,
// tinted atlas-0 pieces, normal blend); and 14 light rays (302-frame sprites of atlas 2's cone, red channel coverage, add), each
// one rotated about the burst's centre near (957, 494). Every picture takes its colour as the Lumen shader does: the colour
// transform alone for the one-channel atlases (rgb = mul + add, alpha = mul.a x coverage; the flame's rule), the texture's
// colour under the transform for the RGBA one (rgb = tex x mul + add, alpha = tex.a x mul.a).
//
// Here: the movie and the three atlases come from the user's opened image (sm4sh_loader_fs), cached together through
// sm_cache (kind "backdrop"); the shared Lumen player (lumen.h) walks the movie at the steady state (the root at its "in_end"
// frame) with every sprite's frame on the clock (frame + phase) mod its length; every graphic goes through tri2d.h on either
// backend as a one-channel (white, coverage in alpha) or RGBA atlas under its colour transform. The 1920x1080 screen is scaled
// to cover the rectangle (centred, cropped); the triangles are cut to the caller's rectangle on the CPU.
#include "backdrop.h"
#include "lumen.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gfx.h"
#include "gfx_gl.h"
#include "manifest.h"
#include "mesh.h"
#include "sm_assets.h"
#include "sm_be.h"
#include "sm_cache.h"
#include "tri2d.h"

#ifdef SM_GPU
#include "gfx_gpu.h"
#endif

#ifdef SM_HAVE_SM4SH
#include "sm4sh_fs.h"
#include "sm4sh_game.h"
#include "sm4sh_nud.h"
#endif

enum { SKY_SCREEN_W = 1920, SKY_SCREEN_H = 1080, SKY_FPS = 60, SKY_ATLASES = 3, SKY_IN_END = 12, SKY_RAY_LEN = 302, SKY_MAX_RAYS = 64 };
// A ray's timeline (sprites 29 and 34): frame 0's action jumps to "loop" (300); 300 and 301 are empty; 301's action rolls
// (2 %: back to "start", 1, and the light plays 1..300; else a new alpha and back to 300). So frame 0 is never shown.
enum { SKY_RAY_START = 1, SKY_RAY_LOOP = 300 };
#define SKY_RAY_FIRE 0.02F
// The loop frame the game shows at the first presented frame (fitted to the captured TV frames: research/ui_backdrops.md).
#define SKY_PHASE 33
#define SKY_CACHE_VERSION 1u

typedef struct SkyVert { f32 x, y, u, v, cmul[4], cadd[4]; } SkyVert;
typedef struct SkyRun { u32 first, count; u16 blend; u8 atlas; } SkyRun;
// One ray's script state at clock tick `t` (sky_ray_advance): idle on frame 300 when `fired` < 0, else playing from the tick it
// went to "start"; its _alpha (the last idle roll's, 1 before any) and its light's scale (drawn when the light is placed again).
typedef struct SkyRay { s64 t, fired; f32 alpha, scale; bool thin, init; } SkyRay;

struct Backdrop {
    LmMovie lm;
    u8 *data;                       // the cache payload
    MeshImage *img[SKY_ATLASES];
    s64 frame;
    s32 top;                        // the root's one child: the sprite that places the layers
    s32 ray;                        // the ray sprite being drawn (its order among them), -1 outside one
    SkyRay rays[SKY_MAX_RAYS];      // each ray's script state (sky_ray_advance)
    SkyVert *v;
    u32 nv, cap_v;
    SkyRun *runs;
    u32 nruns, cap_runs;
    Tri2dVert *tv;
    u32 ntv, cap_tv;
};

#define GROW(arr, n, cap) do { if ((n) >= (cap)) { (cap) = (cap) ? (cap) * 2 : 64; (arr) = realloc((arr), (size_t)(cap) * sizeof *(arr)); } } while (0)

// The game's scripts (ActionScript in the movie's action table, decoded: research/ui_backdrops.md): a ray idles on its empty
// frame 300, and each tick it enters frame 301 it rolls random(): under 0.02 it goes to "start" (frame 1) and plays the light's
// 300-frame fade, else it sets its own alpha to floor(random x 30) + 5 percent and goes back to 300. The light placed again at
// "start" scales itself to floor(random x 50) + 50 percent (the wide rays) or floor(random x 400) + 50 (the narrow ones). So the
// rays come and go one by one at random. The game's random generator isn't known: a hash of the ray, the tick and the draw
// stands in (the same picture for the same time).
static u64 sky_hash(u64 a, u64 b)
{
    u64 x = a * 0x9E3779B97F4A7C15ull + b * 0xBF58476D1CE4E5B9ull + 0x94D049BB133111EBull;
    x ^= x >> 30, x *= 0xBF58476D1CE4E5B9ull, x ^= x >> 27, x *= 0x94D049BB133111EBull, x ^= x >> 31;
    return x;
}
static f32 sky_unit(u64 h) { return (f32)(h >> 40) / 16777216.0F; }
static f32 sky_rand(u64 ray, u64 draw, s64 t) { return sky_unit(sky_hash(ray * 4 + draw, (u64)t)); }

// Ray `r`'s state at clock tick `t` (the sprite placed at tick 0, its frame 0 jumping at once to 300): replayed from its last state,
// or from tick 0 when the clock went back (a seek). Returns the ray's frame at `t`.
static u32 sky_ray_advance(SkyRay *ry, u64 r, s64 t)
{
    if (!ry->init || t < ry->t) ry->t = 0, ry->fired = -1, ry->alpha = 1.0F, ry->scale = 1.0F, ry->init = true;
    while (ry->t < t) {
        if (ry->fired >= 0) {   // playing 1..300: the next roll is the tick after frame 300
            const s64 roll = ry->fired + (SKY_RAY_LOOP - SKY_RAY_START) + 1;
            if (t < roll) { ry->t = t; break; }
            ry->t = roll, ry->fired = -1;
        } else ry->t++;
        // the tick that enters frame 301: its action
        if (sky_rand(r, 0, ry->t) < SKY_RAY_FIRE) {
            ry->fired = ry->t;
            ry->scale = (floorf(sky_rand(r, 2, ry->t) * (ry->thin ? 400.0F : 50.0F)) + 50.0F) / 100.0F;
        } else ry->alpha = (floorf(sky_rand(r, 1, ry->t) * 30.0F) + 5.0F) / 100.0F;
    }
    return ry->fired >= 0 ? (u32)(SKY_RAY_START + (t - ry->fired)) : (u32)SKY_RAY_LOOP;
}

static void emit_graphic(void *user, const LmMovie *lm, const LmGraphic *gr, const f32 m[6], const f32 cm[4], const f32 ca[4], u16 blend,
                         const f32 clip[4])
{
    (void)clip;
    Backdrop *bd = user;
    if (gr->atlas >= SKY_ATLASES) return;
    f32 mm[6], cmm[4];
    if (gr->atlas == 2 && bd->ray >= 0 && bd->ray < SKY_MAX_RAYS) {   // a light ray: the game's scripts randomise its alpha and its size (sky_ray_alpha, sky_ray_scale)
        static const f32 ident[6] = { 1, 0, 0, 1, 0, 0 };
        f32 q[4 * 96];
        u32 nq = lm_graphic_tris(lm, gr, ident, q, 96);
        f32 lo = 1e9F, hi = -1e9F;
        for (u32 k = 0; k < nq; k++) lo = fminf(lo, q[4 * k]), hi = fmaxf(hi, q[4 * k]);
        SkyRay *ry = &bd->rays[bd->ray];
        const bool thin = hi - lo > 200.0F;   // (the 278 px quad of the narrow ray; the wide ray's is 108)
        if (thin != ry->thin) {   // (first seen: replay with the right scale range)
            ry->thin = thin, ry->init = false;
            sky_ray_advance(ry, (u64)bd->ray, bd->frame + SKY_PHASE);
        }
        const f32 sc = ry->scale, al = ry->alpha;
        memcpy(mm, m, sizeof mm), memcpy(cmm, cm, sizeof cmm);
        for (int i = 0; i < 4; i++) mm[i] *= sc;
        cmm[3] *= al;
        m = mm, cm = cmm;
    }
    SkyRun *run = bd->nruns ? &bd->runs[bd->nruns - 1] : NULL;
    if (!run || run->blend != blend || run->atlas != gr->atlas) {
        GROW(bd->runs, bd->nruns, bd->cap_runs);
        run = &bd->runs[bd->nruns++];
        run->first = bd->nv, run->count = 0, run->blend = blend, run->atlas = (u8)gr->atlas;
    }
    f32 t[4 * 96];
    u32 n = lm_graphic_tris(lm, gr, m, t, 96);
    for (u32 k = 0; k < n; k++) {
        GROW(bd->v, bd->nv, bd->cap_v);
        SkyVert *v = &bd->v[bd->nv++];
        v->x = t[4 * k], v->y = t[4 * k + 1], v->u = t[4 * k + 2], v->v = t[4 * k + 3];
        memcpy(v->cmul, cm, sizeof v->cmul);
        memcpy(v->cadd, ca, sizeof v->cadd);
        run->count++;
    }
}

// The sprites' frames. The game's sprites play on the clock from the moment they are placed (the screen's start, then the
// parent's frame their entry was born in), a sprite whose last frame carries the stop action (action 0) holds there while its
// children go on, and the rays run their own script (sky_ray_advance: idle on an empty frame, firing at random). So the four
// pastel sprites placed at the top take the clock, each ray its script's frame, and below a holding sprite a child's frame is the clock less its birth;
// everything else follows the player's default (the parent's frame).
static u32 child_at(void *user, const LmMovie *lm, s32 parent, u32 index, s32 sprite, u32 deflt)
{
    Backdrop *bd = user;
    const LmSprite *cs = lm_sprite(lm, sprite), *ps = lm_sprite(lm, parent);
    if (!cs || !ps || !cs->nframes) return deflt;
    const s64 g = bd->frame + SKY_PHASE;
    if (parent == bd->top) {
        if (cs->nframes == SKY_RAY_LEN) {   // a ray: its script (sky_ray_advance); its graphics below take its alpha and size
            if (++bd->ray >= SKY_MAX_RAYS) return SKY_RAY_LOOP;
            return sky_ray_advance(&bd->rays[bd->ray], (u64)bd->ray, g);
        }
        return cs->stop >= 0 && g >= cs->stop ? (u32)cs->stop : (u32)(g % (s64)cs->nframes);
    }
    if (ps->stop >= 0 && ps->nframes > 100) {   // a sprite that holds at its last frame: its children's clocks go on
        const u32 pf = g >= ps->stop ? (u32)ps->stop : (u32)g;
        LmEntry e[LM_MAX_DEPTH];
        const u32 n = lm_display(lm, parent, pf, e, LM_MAX_DEPTH);
        if (index >= n) return deflt;
        const s64 local = g - (s64)e[index].birth;
        if (local < 0) return 0;
        return cs->stop >= 0 && local >= cs->stop ? (u32)cs->stop : (u32)(local % (s64)cs->nframes);
    }
    return deflt;
}

// ---- the cache payload: u32 movie bytes, movie, then per atlas u32 w, u32 h, u32 kind (0 RGBA, 1 coverage), texels ------------

#ifdef SM_HAVE_SM4SH
static bool build_payload(void *user, SmWriter *out, char *err, size_t errlen)
{
    Sm4shFs *fs = user;
    u32 nlm = 0;
    u8 *lmb = sm4sh_fs_read(fs, "ui/lumen/com_bg02/com_bg02.lm", &nlm);
    if (!lmb) { snprintf(err, errlen, "ui/lumen/com_bg02/com_bg02.lm missing from the image"); return false; }
    sm_put_u32(out, nlm);
    sm_put_bytes(out, lmb, nlm);
    free(lmb);
    for (u32 a = 0; a < SKY_ATLASES; a++) {
        char path[64];
        snprintf(path, sizeof path, "ui/lumen/com_bg02/img-%05u.nut", a);
        u32 nn = 0;
        u8 *nut = sm4sh_fs_read(fs, path, &nn);
        Sm4shNut tex = { 0 };
        u8 *rgba = NULL;
        if (nut && sm4sh_nut_parse(nut, nn, &tex, err, errlen) && tex.ntex) rgba = sm4sh_nut_decode(&tex, 0);
        if (!rgba) {
            if (!nut) snprintf(err, errlen, "%s missing from the image", path);
            else if (!err[0]) snprintf(err, errlen, "%s: format not decoded", path);
            if (tex.tex) sm4sh_nut_free(&tex);
            free(nut);
            return false;
        }
        const u32 w = tex.tex[0].width, h = tex.tex[0].height, kind = a == 0 ? 0 : 1;   // (atlas 0 BC3 colour; 1 BC5 and 2 BC4: the red channel)
        sm_put_u32(out, w), sm_put_u32(out, h), sm_put_u32(out, kind);
        if (kind == 0) sm_put_bytes(out, rgba, (size_t)w * h * 4);
        else {
            u8 *cov = malloc((size_t)w * h);
            for (size_t i = 0; i < (size_t)w * h; i++) cov[i] = rgba[i * 4];
            sm_put_bytes(out, cov, (size_t)w * h);
            free(cov);
        }
        free(rgba);
        sm4sh_nut_free(&tex);
        free(nut);
    }
    return true;
}
#endif

static void sky_destroy(Backdrop *bd)
{
    if (!bd) return;
    for (u32 a = 0; a < SKY_ATLASES; a++) mesh_image_destroy(bd->img[a]);
    free(bd->tv);
    lm_free(&bd->lm);
    free(bd->data);
    free(bd->v);
    free(bd->runs);
    free(bd);
}

static Backdrop *sky_create(char *err, size_t errlen)
{
#ifndef SM_HAVE_SM4SH
    snprintf(err, errlen, "built without Smash 4");
    return NULL;
#else
    Sm4shFs *fs = sm4sh_loader_fs();
    if (!fs) { snprintf(err, errlen, "Smash 4's image is not open"); return NULL; }
    Backdrop *bd = calloc(1, sizeof *bd);
    SmCacheKey key = { "sm4sh", "backdrop", "css_sky", sm4sh_source(), SKY_CACHE_VERSION };
    size_t len = 0;
    err[0] = 0;
    if (!sm_cache_get_or_build(&key, build_payload, fs, &bd->data, &len, NULL, err, errlen)) { free(bd); return NULL; }
    SmReader r = { bd->data, len, 0, false };
    u32 nlm = sm_get_u32(&r);
    const u8 *lmb = bd->data + r.pos;
    r.pos += nlm;
    for (u32 a = 0; a < SKY_ATLASES && !r.bad; a++) {
        const u32 w = sm_get_u32(&r), h = sm_get_u32(&r), kind = sm_get_u32(&r);
        const size_t n = (size_t)w * h * (kind ? 1 : 4);
        if (r.bad || r.pos + n > len || !w || !h) { r.bad = true; break; }
        const u8 *px = bd->data + r.pos;
        r.pos += n;
        RmImage im = { (u16)w, (u16)h, malloc((size_t)w * h * 4) };
        if (!im.rgba) { r.bad = true; break; }
        if (kind) {
            for (size_t i = 0; i < (size_t)w * h; i++) im.rgba[4 * i] = im.rgba[4 * i + 1] = im.rgba[4 * i + 2] = 255, im.rgba[4 * i + 3] = px[i];
        } else memcpy(im.rgba, px, (size_t)w * h * 4);
        bd->img[a] = mesh_image_upload(&im, true, false);
        free(im.rgba);
        if (!bd->img[a]) r.bad = true;
    }
    if (r.bad) { snprintf(err, errlen, "bad cache payload"); sky_destroy(bd); return NULL; }
    if (!lm_load_lmb(&bd->lm, lmb, nlm, err, errlen)) { sky_destroy(bd); return NULL; }
    LmEntry e0[4];
    bd->top = lm_display(&bd->lm, bd->lm.root, SKY_IN_END, e0, 4) ? e0[0].chr : -1;
    tri2d_warm();
    return bd;
#endif
}

static void sky_step(Backdrop *bd, f64 t)
{
    if (!bd) return;
    bd->frame = t > 0.0 ? (s64)floor(t * SKY_FPS + 1e-6) : 0;
}

// One polygon edge's cut (Sutherland-Hodgman): the vertices of `in` on the kept side of axis `ax` (0 x, 1 y) at `lim`.
static u32 clip_edge(const f32 (*in)[4], u32 n, f32 (*out)[4], int ax, f32 lim, bool ge)
{
    u32 m = 0;
    for (u32 i = 0; i < n; i++) {
        const f32 *a = in[i], *b = in[(i + 1) % n];
        const f32 da = ge ? a[ax] - lim : lim - a[ax], db = ge ? b[ax] - lim : lim - b[ax];
        if (da >= 0.0F) memcpy(out[m++], a, 4 * sizeof(f32));
        if ((da >= 0.0F) != (db >= 0.0F)) {
            const f32 t = da / (da - db);
            for (int k = 0; k < 4; k++) out[m][k] = a[k] + (b[k] - a[k]) * t;
            m++;
        }
    }
    return m;
}

static void flush(Backdrop *bd, u8 atlas, u16 blend)
{
    if (bd->ntv) tri2d_draw(bd->img[atlas], bd->tv, bd->ntv, blend == LM_BLEND_ADD ? TRI2D_ADD : TRI2D_ALPHA);
    bd->ntv = 0;
}

static void sky_draw(Backdrop *bd, s32 x, s32 y, s32 w, s32 h, u8 mask, bool own_mask)
{
    (void)mask, (void)own_mask;   // (no stencil mask, no cell borders: the sky is the screen's backdrop)
    if (!bd || w <= 0 || h <= 0) return;
    bd->nv = bd->nruns = 0;
    bd->ray = -1;
    const LmDrawCb cb = { bd, NULL, emit_graphic, child_at };
    lm_draw(&bd->lm, bd->lm.root, SKY_IN_END, NULL, NULL, NULL, 0, NULL, -1, &cb);
    if (!bd->nv) return;

    // the target: the active pass's whole target (gpu), or the current viewport (gl)
    s32 ox = 0, oy = 0, tw = 0, th = 0;
    s32 old[4] = { 0, 0, 0, 0 };
    bool gpu = !gfx_backend_is_gl();
    if (gpu) {
#ifdef SM_GPU
        GfxDevice *dev = gfx_gpu_current();
        GfxTarget *tg = NULL;
        u32 uw = 0, uh = 0;
        if (!dev || !gfx_gpu_pass_active_target(dev, &tg)) return;
        gfx_target_size(tg, &uw, &uh);
        tw = (s32)uw, th = (s32)uh;
        mesh_viewport_get(old);
        mesh_viewport_reset(uw, uh);   // (the state a pass the stream ring splits off starts with)
#else
        return;
#endif
    } else {
        glGetIntegerv(GL_VIEWPORT, old);
        ox = old[0], oy = old[1], tw = old[2], th = old[3];
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_CULL_FACE);
        glDisable(GL_SCISSOR_TEST);
        glDisable(GL_STENCIL_TEST);
        glDepthMask(GL_FALSE);
    }
    if (tw <= 0 || th <= 0) return;

    const f32 s = fmaxf((f32)w / SKY_SCREEN_W, (f32)h / SKY_SCREEN_H);
    const f32 vw = SKY_SCREEN_W * s, vh = SKY_SCREEN_H * s, vx = (f32)x + ((f32)w - vw) * 0.5F, vy = (f32)y + ((f32)h - vh) * 0.5F;
    const f32 x0 = (f32)x, x1 = (f32)(x + w), y0 = (f32)y, y1 = (f32)(y + h);   // the caller's rectangle, target pixels (y up)
    const f32 kx = 2.0F / (f32)tw, ky = 2.0F / (f32)th;
    u8 cur_atlas = 0;
    u16 cur_blend = 0xFFFF;
    for (u32 i = 0; i < bd->nruns; i++) {
        const SkyRun *r = &bd->runs[i];
        if (r->atlas != cur_atlas || r->blend != cur_blend) {
            if (cur_blend != 0xFFFF) flush(bd, cur_atlas, cur_blend);
            cur_atlas = r->atlas, cur_blend = r->blend;
        }
        for (u32 k = 0; k + 2 < r->count; k += 3) {
            const SkyVert *fv = &bd->v[r->first + k];
            f32 pa[9][4], pb[9][4];
            for (int j = 0; j < 3; j++) pa[j][0] = vx + fv[j].x * s, pa[j][1] = vy + vh - fv[j].y * s, pa[j][2] = fv[j].u, pa[j][3] = fv[j].v;
            u32 n = clip_edge((const f32(*)[4])pa, 3, pb, 0, x0, true);
            n = clip_edge((const f32(*)[4])pb, n, pa, 0, x1, false);
            n = clip_edge((const f32(*)[4])pa, n, pb, 1, y0, true);
            n = clip_edge((const f32(*)[4])pb, n, pa, 1, y1, false);
            for (u32 j = 1; j + 1 < n; j++) {
                const u32 tri[3] = { 0, j, j + 1 };
                for (int q = 0; q < 3; q++) {
                    GROW(bd->tv, bd->ntv, bd->cap_tv);
                    Tri2dVert *o = &bd->tv[bd->ntv++];
                    const f32 *p = pa[tri[q]];
                    o->x = (p[0] - (f32)ox) * kx - 1.0F, o->y = (p[1] - (f32)oy) * ky - 1.0F, o->u = p[2], o->v = p[3];
                    memcpy(o->mul, fv[0].cmul, sizeof o->mul);
                    memcpy(o->add, fv[0].cadd, sizeof o->add);
                    o->add[3] = 0.0F;   // (the game's alpha is mul.a x texture alpha alone)
                }
            }
        }
    }
    if (cur_blend != 0xFFFF) flush(bd, cur_atlas, cur_blend);
    if (gpu) mesh_viewport(old[0], old[1], old[2], old[3], false);
}

const BackdropDesc backdrop_sm4sh_sky = {
    .id = "sm4sh:css_sky",
    .game = MGAME_SM4SH,
    .title = "Smash 4 character select sky",
    .create = sky_create,
    .step = sky_step,
    .draw = sky_draw,
    .destroy = sky_destroy,
};

// ---- the whole backdrop: the sky, then the flame's band over it, both as the game places them -------------------------------

extern const BackdropDesc backdrop_sm4sh_flame;   // backdrop_sm4sh_flame.c

struct CssBoth { Backdrop *sky, *flame; };

static Backdrop *both_create(char *err, size_t errlen)
{
    Backdrop *sky = sky_create(err, errlen);
    if (!sky) return NULL;
    Backdrop *flame = backdrop_sm4sh_flame.create(err, errlen);
    if (!flame) { sky_destroy(sky); return NULL; }
    struct CssBoth *b = calloc(1, sizeof *b);
    b->sky = sky, b->flame = flame;
    return (Backdrop *)b;
}

static void both_step(Backdrop *b, f64 t)
{
    struct CssBoth *c = (struct CssBoth *)b;
    sky_step(c->sky, t);
    backdrop_sm4sh_flame.step(c->flame, t);
}

static void both_draw(Backdrop *b, s32 x, s32 y, s32 w, s32 h, u8 mask, bool own_mask)
{
    struct CssBoth *c = (struct CssBoth *)b;
    sky_draw(c->sky, x, y, w, h, mask, own_mask);
    backdrop_sm4sh_flame.draw(c->flame, x, y, w, h, mask, own_mask);
}

static void both_destroy(Backdrop *b)
{
    struct CssBoth *c = (struct CssBoth *)b;
    if (!c) return;
    sky_destroy(c->sky);
    backdrop_sm4sh_flame.destroy(c->flame);
    free(c);
}

const BackdropDesc backdrop_sm4sh_css = {
    .id = "sm4sh:css",
    .game = MGAME_SM4SH,
    .title = "Smash 4 character select backdrop (sky and flame)",
    .create = both_create,
    .step = both_step,
    .draw = both_draw,
    .destroy = both_destroy,
};
