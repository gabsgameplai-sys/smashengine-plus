// lytplay.c — see lytplay.h.
//
// The layout's render model (ult_layout.c ul_model_build) is uploaded once; each draw evaluates the animations, poses
// every picture's unit quad by its palette slot and sets the per-frame material values (the colour constants, the
// flipbook textures, the texture matrices) on its draw. The layout's screen is drawn with an orthographic projection,
// without depth, in the layout's own order (mesh_draw's no-depth pass keeps the parts' order).
//
// Colour (claim ult.layout.colour): ui2d computes in linear light on an sRGB target, its sRGB-format textures decoded
// on sampling and its unorm ones taken as linear. Here the program runs on encoded values: an sRGB texture as stored,
// a unorm one encoded (its colour divided by its alpha first: they are stored premultiplied), the material colours as
// they are. Exact where black is 0 and white is 1 (most pictures); other mixes and the blending itself are done on
// encoded values (an accepted approximation, DESIGN §1.1).
#include "lytplay.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL_log.h>

#include "mesh.h"
#include "sm_cache.h"
#include "ult_fighter.h"
#include "ult_fs.h"
#include "ult_tex.h"

#define TEX_CACHE_VERSION 1u

struct LytPlay {
    UlLayout l;
    UlAnim *anim;
    u32 nanim;
    UlAnim extra;   // the caller's textures (LytExtra) as a track-less animation's names
    UlModel m;
    UlState st;
    MeshGpu *gpu;
    Mat43 *world, *pal;
    f32 *alpha;
    bool *vis;
    u32 *parts;
    s32 *texts;     // the text panes in the layout's order
    u32 ntexts;
    f32 last_cx, last_cy, last_s;   // the last draw's place (lytplay_pane_last)
    f32 bounds[4];                  // the last draw's shown pictures' box (lytplay_last_bounds), viewport pixels
    bool drawn;
    char label[128];
};

const UlLayout *lytplay_layout(const LytPlay *p) { return p ? &p->l : NULL; }
const UlAnim *lytplay_anim(const LytPlay *p, u32 k) { return p && k < p->nanim ? &p->anim[k] : NULL; }
const UlAnim *lytplay_extra(const LytPlay *p) { return p && p->extra.ntex ? &p->extra : NULL; }

void lytplay_destroy(LytPlay *p)
{
    if (!p) return;
    if (p->gpu) mesh_destroy(p->gpu);
    ul_model_free(&p->m);
    ul_state_free(&p->st);
    for (u32 i = 0; i < p->nanim; i++) ul_anim_free(&p->anim[i]);
    free(p->anim);
    ul_anim_free(&p->extra);
    ul_layout_free(&p->l);
    free(p->world), free(p->pal), free(p->alpha), free(p->vis), free(p->parts), free(p->texts);
    free(p);
}

// ---- textures: decoded from the archive's BNTX, colour-fixed, cached per name ----

typedef struct TexCtx { const u8 *bntx; u32 n; u64 source; const char *label; const char *name; const LytExtra *extra; } TexCtx;

static bool tex_build(void *user, SmWriter *out, char *err, size_t errlen)
{
    TexCtx *c = user;
    s32 idx = ul_bntx_find(c->bntx, c->n, c->name);
    if (idx < 0) {
        snprintf(err, errlen, "%s: not in the layout's textures", c->name);
        return false;
    }
    RmImage im;
    UltTexInfo info;
    if (!ult_bntx_decode(c->bntx, c->n, (u32)idx, &im, &info, err, errlen)) return false;
    if ((info.fmt & 0xFF) != 0x06) ult_ui_art_to_srgb(&im);   // unorm: linear, premultiplied (sRGB formats: as stored)
    sm_put_u32(out, im.w), sm_put_u32(out, im.h);
    sm_put_bytes(out, im.rgba, (size_t)im.w * im.h * 4);
    free(im.rgba);
    return true;
}

static bool tex_decode(void *user, const char *name, RmImage *out)
{
    TexCtx *c = user;
    c->name = name;
    for (u32 i = 0; c->extra && i < c->extra->n; i++)   // (the caller's own: decoded by it, not cached here)
        if (!strcmp(c->extra->names[i], name)) return c->extra->decode(c->extra->user, name, out);
    char item[256];
    snprintf(item, sizeof item, "%s/%s", c->label, name);
    SmCacheKey key = { "ultimate", "layout_tex", item, c->source, TEX_CACHE_VERSION };
    u8 *blob = NULL;
    size_t bl = 0;
    char err[256] = "";
    if (!sm_cache_get_or_build(&key, tex_build, c, &blob, &bl, NULL, err, sizeof err)) {
        SDL_Log("layout %s: %s", c->label, err);
        return false;
    }
    bool ok = false;
    if (bl >= 8) {
        u32 w = (u32)blob[0] | (u32)blob[1] << 8 | (u32)blob[2] << 16 | (u32)blob[3] << 24;
        u32 h = (u32)blob[4] | (u32)blob[5] << 8 | (u32)blob[6] << 16 | (u32)blob[7] << 24;
        if (w && h && w <= 16384 && h <= 16384 && bl >= 8 + (size_t)w * h * 4) {
            out->rgba = malloc((size_t)w * h * 4);
            if (out->rgba) {
                memcpy(out->rgba, blob + 8, (size_t)w * h * 4);
                out->w = (u16)w, out->h = (u16)h;
                ok = true;
            }
        }
    }
    free(blob);
    return ok;
}

LytPlay *lytplay_load_mem(const u8 *arc, u32 n, const char *label, const char *name, const char *const *anims, u32 nanim,
                          const char *const *clip, char *err, size_t errlen)
{
    return lytplay_load_mem_ex(arc, n, label, name, anims, nanim, clip, NULL, err, errlen);
}

LytPlay *lytplay_load_mem_ex(const u8 *arc, u32 n, const char *label, const char *name, const char *const *anims, u32 nanim,
                             const char *const *clip, const LytExtra *extra, char *err, size_t errlen)
{
    LytPlay *p = calloc(1, sizeof *p);
    if (!p) return NULL;
    snprintf(p->label, sizeof p->label, "%s", label);
    char path[160];
    u32 nl = 0, nb = 0;
    snprintf(path, sizeof path, "blyt/%s.bflyt", name);
    const u8 *ly = ul_sarc_find(arc, n, path, &nl);
    const u8 *bn = ul_sarc_find(arc, n, "timg/__Combined.bntx", &nb);
    if (!ly || !ul_layout_parse(ly, nl, &p->l)) {
        snprintf(err, errlen, "%s: %s isn't there or isn't readable", label, path);
        goto fail;
    }
    if (!bn) {
        snprintf(err, errlen, "%s: no timg/__Combined.bntx", label);
        goto fail;
    }
    p->anim = calloc(nanim ? nanim : 1, sizeof *p->anim);
    if (!p->anim) goto fail;
    for (u32 k = 0; k < nanim; k++) {
        u32 na = 0;
        snprintf(path, sizeof path, "anim/%s_%s.bflan", name, anims[k]);
        const u8 *an = ul_sarc_find(arc, n, path, &na);
        if (!an || !ul_anim_parse(an, na, &p->l, &p->anim[k])) {
            snprintf(err, errlen, "%s: %s isn't there or isn't readable", label, path);
            p->nanim = k;
            goto fail;
        }
        p->nanim = k + 1;
    }
    for (u32 c = 0; clip && clip[c]; c++) {
        s32 i = ul_find_pane(&p->l, clip[c]);
        if (i >= 0) p->l.pane[i].clip = true;
    }
    if (extra && extra->n) {   // the caller's textures: named by a track-less animation, so the model holds them
        p->extra.tex = calloc(extra->n, sizeof *p->extra.tex);
        if (!p->extra.tex) goto fail;
        for (u32 i = 0; i < extra->n; i++) snprintf(p->extra.tex[i], sizeof p->extra.tex[i], "%s", extra->names[i]);
        p->extra.ntex = extra->n;
    }
    const UlAnim **ap = malloc((nanim + 1) * sizeof *ap);
    if (!ap) goto fail;
    for (u32 k = 0; k < nanim; k++) ap[k] = &p->anim[k];
    ap[nanim] = &p->extra;
    TexCtx tc = { bn, nb, sm_hash64(bn, nb, TEX_CACHE_VERSION), label, NULL, extra };
    bool built = ul_model_build(&p->l, ap, nanim + (p->extra.ntex ? 1u : 0u), tex_decode, &tc, &p->m, err, errlen);
    free(ap);
    if (!built) goto fail;
    if (p->m.missing) SDL_Log("layout %s: %u textures missing (drawn white)", label, p->m.missing);
    p->gpu = mesh_upload(&p->m.rm);
    if (!p->gpu) {
        snprintf(err, errlen, "%s: upload failed", label);
        goto fail;
    }
    rm_free(&p->m.rm);   // (the GPU has it; the part / texture tables stay)
    rm_init(&p->m.rm);
    const u32 np = p->l.npane ? p->l.npane : 1;
    p->world = malloc(np * sizeof *p->world), p->pal = calloc(np, sizeof *p->pal);
    p->alpha = malloc(np * sizeof *p->alpha), p->vis = malloc(np * sizeof *p->vis), p->parts = malloc(np * sizeof *p->parts);
    if (!p->world || !p->pal || !p->alpha || !p->vis || !p->parts || !ul_state_init(&p->l, &p->st)) goto fail;
    p->texts = malloc(np * sizeof *p->texts);
    if (!p->texts) goto fail;
    for (u32 i = 0; i < p->l.npane; i++)
        if (p->l.pane[i].kind == UL_PANE_TEXT) p->texts[p->ntexts++] = (s32)i;
    return p;
fail:
    if (err && !err[0]) snprintf(err, errlen, "%s: out of memory", label);
    lytplay_destroy(p);
    return NULL;
}

LytPlay *lytplay_load(const char *arc_path, const char *name, const char *const *anims, u32 nanim, const char *const *clip,
                      char *err, size_t errlen)
{
    const UltGame *g = ult_loader();
    if (!g || !g->fs) {
        snprintf(err, errlen, "Ultimate's data isn't open");
        return NULL;
    }
    u32 n = 0;
    u8 *arc = ult_fs_read(g->fs, arc_path, &n);
    if (!arc) {
        snprintf(err, errlen, "%s: not in the archive", arc_path);
        return NULL;
    }
    LytPlay *p = lytplay_load_mem(arc, n, arc_path, name, anims, nanim, clip, err, errlen);
    free(arc);
    return p;
}

static f32 s_opacity = 1.0F;   // lytplay_set_opacity
void lytplay_set_opacity(f32 a) { s_opacity = a < 0.0F ? 0.0F : a > 1.0F ? 1.0F : a; }

static bool under(const UlLayout *l, s32 i, s32 root)
{
    if (root < 0) return true;
    for (; i >= 0; i = l->pane[i].parent)
        if (i == root) return true;
    return false;
}

// Draws with the layout's screen centred at (cx, cy) pixels of the viewport (gx, y, gw, h), s pixels a layout pixel.
static void draw_core(LytPlay *p, s32 root, const LytFrame *f, u32 nf, LytEdit edit, void *user, LytTextFn text, void *tuser, f32 cx,
                      f32 cy, f32 s, s32 gx, s32 y, s32 gw, s32 h)
{
    const UlLayout *l = &p->l;
    ul_state_reset(l, &p->st);
    for (u32 i = 0; i < nf; i++)
        if (f[i].anim < p->nanim) ul_anim_apply(&p->anim[f[i].anim], f[i].frame, &p->st);
    if (edit) edit(user, l, &p->st);
    ul_world(l, &p->st, p->world, p->alpha, p->vis);
    p->last_cx = cx, p->last_cy = cy, p->last_s = s, p->drawn = true;
    p->bounds[0] = p->bounds[1] = 1e30F, p->bounds[2] = p->bounds[3] = -1e30F;
    MeshView v;
    memset(&v, 0, sizeof v);
    v.view_proj[0] = 2.0F * s / (f32)gw, v.view_proj[5] = 2.0F * s / (f32)h, v.view_proj[10] = -1.0F / 4096.0F, v.view_proj[15] = 1.0F;
    v.view_proj[12] = 2.0F * cx / (f32)gw - 1.0F, v.view_proj[13] = 2.0F * cy / (f32)h - 1.0F;
    v.view[0] = v.view[5] = v.view[10] = v.view[15] = 1.0F;
    v.tint[0] = v.tint[1] = v.tint[2] = 1.0F, v.tint[3] = s_opacity;
    v.ambient[0] = v.ambient[1] = v.ambient[2] = 1.0F;
    v.no_depth = true;
    s32 old[4];
    mesh_viewport_get(old);
    mesh_viewport(gx, y, gw, h, false);
    // the visible pictures in order, in runs under one clipping pane
    u32 run = 0, ti = 0;
    s32 run_clip = -2;
    for (u32 k = 0; k <= p->m.npic; k++) {
        s32 pi = -1, clip = -2;
        if (k < p->m.npic) {
            pi = p->m.pic_pane[k];
            if (!p->vis[pi] || p->alpha[pi] <= 0.0F || !under(l, pi, root)) continue;
            clip = ul_clip_of(l, pi);
        }
        // the text panes before this picture in the layout's order (all that are left after the last one)
        const bool texts_due = text && ti < p->ntexts && (k == p->m.npic || p->texts[ti] < pi);
        if (run && (k == p->m.npic || clip != run_clip || texts_due)) {   // draw the run
            if (run_clip >= 0) {
                f32 r[4];
                ul_pane_rect(l, &p->st, run_clip, p->world, r);
                s32 x0 = gx + (s32)floorf(cx + r[0] * s), y0 = y + (s32)floorf(cy + r[1] * s);
                s32 x1 = gx + (s32)ceilf(cx + r[2] * s), y1 = y + (s32)ceilf(cy + r[3] * s);
                if (x0 < gx) x0 = gx;
                if (y0 < y) y0 = y;
                if (x1 > gx + gw) x1 = gx + gw;
                if (y1 > y + h) y1 = y + h;
                if (x1 > x0 && y1 > y0) {
                    mesh_scissor(true, x0, y0, x1 - x0, y1 - y0);
                    mesh_draw(p->gpu, p->parts, run, p->pal, p->m.npic, &v);
                }
                mesh_scissor(true, gx, y, gw, h);
            } else {
                mesh_draw(p->gpu, p->parts, run, p->pal, p->m.npic, &v);
            }
            run = 0;
        }
        for (; texts_due && ti < p->ntexts && (k == p->m.npic || p->texts[ti] < pi); ti++) {
            const s32 t = p->texts[ti];
            if (!p->vis[t] || p->alpha[t] <= 0.0F || !under(l, t, root)) continue;
            const Mat43 *m = &p->world[t];
            const f32 sx = sqrtf(m->m[0][0] * m->m[0][0] + m->m[0][1] * m->m[0][1]) * s, sy = sqrtf(m->m[1][0] * m->m[1][0] + m->m[1][1] * m->m[1][1]) * s;
            text(tuser, l, &p->st, t, cx + m->m[3][0] * s, cy + m->m[3][1] * s, sx, sy, p->alpha[t] * s_opacity, gw, h);
        }
        if (k == p->m.npic) break;
        {   // (its box, for lytplay_last_bounds)
            f32 r[4];
            ul_pane_rect(l, &p->st, pi, p->world, r);
            if (cx + r[0] * s < p->bounds[0]) p->bounds[0] = cx + r[0] * s;
            if (cy + r[1] * s < p->bounds[1]) p->bounds[1] = cy + r[1] * s;
            if (cx + r[2] * s > p->bounds[2]) p->bounds[2] = cx + r[2] * s;
            if (cy + r[3] * s > p->bounds[3]) p->bounds[3] = cy + r[3] * s;
        }
        // pose and material of this picture
        ul_part_matrix(l, &p->m, &p->st, k, p->world, &p->pal[k]);
        UlDrawState ds;
        ul_draw_state(l, &p->m, &p->st, k, p->alpha, &ds);
        mesh_set_draw_stage_k(p->gpu, k, UL_STAGE_BLACK, ds.black);
        mesh_set_draw_stage_k(p->gpu, k, UL_STAGE_WHITE, ds.white);
        mesh_set_draw_stage_k(p->gpu, k, UL_STAGE_PANE, ds.pane);
        for (u32 m = 0; m < 2; m++) {
            if (ds.tex[m] < 0) continue;
            mesh_set_draw_tex(p->gpu, k, m, ds.tex[m]);
            mesh_set_draw_texmtx(p->gpu, k, m, ds.texmtx[m]);
        }
        run_clip = clip;
        p->parts[run++] = k;
    }
    mesh_viewport(old[0], old[1], old[2], old[3], false);
}

void lytplay_draw(LytPlay *p, s32 root, const LytFrame *f, u32 nf, s32 x, s32 y, s32 w, s32 h)
{
    if (!p || !p->gpu || w <= 0 || h <= 0) return;
    const f32 lw = p->l.w > 0.0F ? p->l.w : 1920.0F, lh = p->l.h > 0.0F ? p->l.h : 1080.0F;
    // the layout's screen fitted to the viewport's height, centred
    const s32 gw = (s32)((f32)h * lw / lh + 0.5F), gx = x + (w - gw) / 2;
    draw_core(p, root, f, nf, NULL, NULL, NULL, NULL, 0.5F * (f32)gw, 0.5F * (f32)h, (f32)h / lh, gx, y, gw, h);
}

void lytplay_draw_place(LytPlay *p, s32 root, const LytFrame *f, u32 nf, LytEdit edit, void *user, const LytPlace *pl, s32 x,
                        s32 y, s32 w, s32 h)
{
    if (!p || !p->gpu || !pl || w <= 0 || h <= 0 || pl->scale <= 0.0F) return;
    draw_core(p, root, f, nf, edit, user, NULL, NULL, pl->cx, pl->cy, pl->scale, x, y, w, h);
}

void lytplay_draw_place_text(LytPlay *p, s32 root, const LytFrame *f, u32 nf, LytEdit edit, void *user, LytTextFn text, void *tuser,
                             const LytPlace *pl, s32 x, s32 y, s32 w, s32 h)
{
    if (!p || !p->gpu || !pl || w <= 0 || h <= 0 || pl->scale <= 0.0F) return;
    draw_core(p, root, f, nf, edit, user, text, tuser, pl->cx, pl->cy, pl->scale, x, y, w, h);
}

bool lytplay_pane_last(const LytPlay *p, s32 pane, f32 *x, f32 *y, f32 *sx, f32 *sy, f32 *alpha)
{
    if (!p || !p->drawn || pane < 0 || (u32)pane >= p->l.npane) return false;
    const Mat43 *m = &p->world[pane];
    *x = p->last_cx + m->m[3][0] * p->last_s, *y = p->last_cy + m->m[3][1] * p->last_s;
    *sx = sqrtf(m->m[0][0] * m->m[0][0] + m->m[0][1] * m->m[0][1]) * p->last_s;
    *sy = sqrtf(m->m[1][0] * m->m[1][0] + m->m[1][1] * m->m[1][1]) * p->last_s;
    *alpha = p->alpha[pane];
    return p->vis[pane];
}

bool lytplay_last_bounds(const LytPlay *p, f32 out[4])
{
    if (!p || !p->drawn || !(p->bounds[2] > p->bounds[0])) return false;
    memcpy(out, p->bounds, sizeof p->bounds);
    return true;
}

