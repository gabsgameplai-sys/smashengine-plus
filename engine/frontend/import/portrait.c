// portrait.c — see portrait.h.
#include "portrait.h"

#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "brawl_game.h"
#include "brawl_model.h"
#include "melee_game.h"
#include "melee_model.h"
#include "rm_cache.h"
#include "ui_art.h"
#include "uidl.h"
#include "ult_fighter.h"
#include "ult_game.h"
#include "ult_model.h"
#ifdef SM_HAVE_SM4SH
#include "sm4sh_fighters.h"
#include "sm4sh_game.h"
#include "sm4sh_model.h"
#endif


// The head rule's constants per game: the crop's height as a fraction of the silhouette's bounding
// box height, and its top as a fraction of its own height from the silhouette's top. Measured as the
// medians of the registered crops (cssportraits report), so a fallback looks like its neighbours.
static void head_rule(s32 game, f32 *h_frac, f32 *top_frac)
{
    switch (game) {
    case MGAME_BRAWL: *h_frac = 0.50F, *top_frac = 0.02F; break;   // 35 registered crops
    case MGAME_MELEE: *h_frac = 0.50F, *top_frac = 0.02F; break;   // (Brawl's: similar busts)
    case MGAME_SM4SH: *h_frac = 0.45F, *top_frac = 0.05F; break;   // 443
    default: *h_frac = 0.39F, *top_frac = 0.02F; break;            // Ultimate: 683
    }
}

// --- the crop parameters ----------------------------------------------------------------------------------

#define BIND_KINDS 256
static const PortraitParams kDefaultParams = { .zoom = 1.0F, .game_zoom = { 1.0F, 1.0F, 1.0F, 1.0F, 1.0F } };
static _Atomic(PortraitParams *) s_params;
static PortraitParams *s_retired[8];   // the snapshots before, kept for a worker that may still read one
static u32 s_nretired;
static char s_bound[MGAME_COUNT][BIND_KINDS][PORTRAIT_PARAMS_ID_MAX];

void portrait_params_set(const PortraitParams *p)
{
    PortraitParams *n = malloc(sizeof *n);
    if (!n) return;
    *n = *p;
    portrait_params_sort(n);
    PortraitParams *old = atomic_exchange(&s_params, n);
    if (old) {
        u32 k = s_nretired++ % 8u;
        free(s_retired[k]);
        s_retired[k] = old;
    }
}

const PortraitParams *portrait_params_current(void)
{
    const PortraitParams *p = atomic_load(&s_params);
    return p ? p : &kDefaultParams;
}

void portrait_params_bind(s32 game, s32 kind, const char *id)
{
    if (game < 0 || game >= MGAME_COUNT || kind < 0 || kind >= BIND_KINDS) return;
    snprintf(s_bound[game][kind], sizeof s_bound[game][kind], "%s", id ? id : "");
}

const char *portrait_params_id(s32 game, s32 kind)
{
    if (game < 0 || game >= MGAME_COUNT || kind < 0 || kind >= BIND_KINDS || !s_bound[game][kind][0]) return NULL;
    return s_bound[game][kind];
}

PortraitAdjust portrait_adjust_for(s32 game, s32 kind, s32 costume)
{
    return portrait_params_resolve(portrait_params_current(), game, portrait_params_id(game, kind), costume);
}

void portrait_bases(s32 game, const RmImage *render, PortraitBases *b)
{
    memset(b, 0, sizeof *b);
    if (!render || !render->rgba) return;
    f32 hf, tf;
    head_rule(game, &hf, &tf);
    b->head_ok = rm_fit_head_rect(render, PORTRAIT_ASPECT, hf, tf, &b->head);
    RmFitRect box;
    if (rm_fit_alpha_bbox(render, &box)) b->body = portrait_rect_contain(box, PORTRAIT_ASPECT, render->w, render->h), b->body_ok = true;
}

RmFitRect portrait_adjusted_crop(const PortraitAdjust *a, const PortraitInfo *f, const PortraitInfo *f0, const PortraitBases *b, bool *icon)
{
    const bool from_icon = f->method == PORTRAIT_FROM_ICON;
    *icon = false;
    if (portrait_adjust_identity(a)) {
        *icon = from_icon;
        return f->crop;
    }
    // a Melee icon layer stays the icon unless the fighter's own table moves it (the globals leave it alone:
    // the icon is already a close-up, drawn apart from the CSP)
    if (from_icon && !a->rect && a->anchor == PORTRAIT_ANCHOR_FACE && a->zoom == 1.0F && a->dx == 0.0F && a->dy == 0.0F) {
        *icon = true;
        return f->crop;
    }
    const u32 W = f->render_w, H = f->render_h;
    RmFitRect base = f->crop;
    if (a->rect) {
        base = portrait_rect_from(a->r, PORTRAIT_ASPECT, W, H);
        // the fighter's rect is costume 0's: carried onto this costume's found crop as costume 0's crop is
        if (a->rect == 1 && f0 && !from_icon && f0->method != PORTRAIT_FROM_ICON && f0->render_w && f0->render_h) {
            RmFitRect r0 = portrait_rect_from(a->r, PORTRAIT_ASPECT, f0->render_w, f0->render_h);
            f32 dx, dy, z;
            portrait_rect_relative(f0->crop, r0, &dx, &dy, &z);
            if (f->flip != f0->flip) dx = -dx;   // a mirrored silhouette map
            base = portrait_rect_nudge(f->crop, dx, dy, z);
        }
    } else if (a->anchor == PORTRAIT_ANCHOR_BODY && b && b->body_ok) {
        base = b->body;
    } else if ((a->anchor == PORTRAIT_ANCHOR_HEAD || from_icon) && b && b->head_ok) {
        base = b->head;
    } else if (from_icon) {   // (no silhouette to start from: the whole render)
        base = rm_fit_to_aspect((RmFitRect){ 0, 0, 1, 1 }, PORTRAIT_ASPECT, W, H);
    }
    if (a->dx != 0.0F || a->dy != 0.0F || a->zoom != 1.0F) base = portrait_rect_nudge(base, a->dx, a->dy, a->zoom);
    if (a->globals && (a->gdy != 0.0F || a->gzoom != 1.0F)) base = portrait_rect_nudge(base, 0.0F, a->gdy, a->gzoom);
    return base;
}

s32 portrait_costumes(s32 game, s32 kind)
{
    s32 n = 0;
    if (kind < 0) return 0;
    if (game == MGAME_BRAWL) n = brawl_costume_count(kind);
    else if (game == MGAME_MELEE) n = melee_is_open() ? melee_costume_count(kind) : 0;
    else if (game == MGAME_ULTIMATE) n = ult_loader() ? 8 : 0;   // chara_* per costume 0..7 (ult.art.chara)
#ifdef SM_HAVE_SM4SH
    else if (game == MGAME_SM4SH) {
        Sm4shFs *fs = sm4sh_loader_fs();
        n = fs && kind < SM4SH_NKINDS_V117 ? sm4sh_art_costume_count(fs, kSm4shKindNamesV117[kind]) : 0;
    }
#endif
    return n > PORTRAIT_MAX_COSTUMES ? PORTRAIT_MAX_COSTUMES : n;
}

static u64 game_source(s32 game, u32 *art_version)
{
    switch (game) {
    case MGAME_BRAWL: *art_version = BRAWL_ART_CACHE_VERSION; return brawl_source();
    case MGAME_MELEE: *art_version = MELEE_ART_CACHE_VERSION * 1000u + PORTRAIT_MELEE_VERSION; return melee_source();
#ifdef SM_HAVE_SM4SH
    case MGAME_SM4SH: *art_version = SM4SH_ART_CACHE_VERSION; return sm4sh_source();
#endif
    case MGAME_ULTIMATE: *art_version = ULT_ART_CACHE_VERSION; return ult_source();
    default: *art_version = 0; return 0;
    }
}

static const char *game_dir(s32 game) { return game == MGAME_MELEE ? "melee" : game == MGAME_BRAWL ? "brawl" : game == MGAME_SM4SH ? "sm4sh" : "ultimate"; }

u64 portrait_key_source(s32 game, u64 source)
{
    u32 art = 0;
    game_source(game, &art);
    u64 s = sm_cache_mix(source, art);
    s = sm_cache_mix(s, (u64)PORTRAIT_W << 16 | PORTRAIT_H);
    return sm_cache_mix(s, sizeof(PortraitInfo));
}

u64 portrait_layer_source(s32 game, u64 source, const PortraitAdjust *a)
{
    u64 s = portrait_key_source(game, source), h = a ? portrait_adjust_hash(a) : 0;
    return h ? sm_cache_mix(s, h) : s;
}

// The layer's key under an adjustment (NULL: the unadjusted layer's), or its fit entry's.
static bool layer_key(s32 game, s32 kind, s32 costume, const PortraitAdjust *a, bool fit, char *item, size_t n, SmCacheKey *k)
{
    u32 art;
    u64 src = portrait_game(game) ? game_source(game, &art) : 0;
    snprintf(item, n, "%d/%d", (int)kind, (int)costume);
    *k = (SmCacheKey){ game_dir(game), fit ? "portraitfit" : "portrait", item, src ? portrait_layer_source(game, src, fit ? NULL : a) : 0,
                       PORTRAIT_VERSION };
    return src != 0;
}

bool portrait_key(s32 game, s32 kind, s32 costume, char *item, size_t n, SmCacheKey *k)
{
    PortraitAdjust a = portrait_adjust_for(game, kind, costume);
    return layer_key(game, kind, costume, &a, false, item, n, k);
}

bool portrait_found_cached(s32 game, s32 kind, s32 costume, PortraitInfo *found)
{
    if (!portrait_game(game)) return false;
    char item[32];
    SmCacheKey k;
    u8 *b;
    size_t n;
    if (!layer_key(game, kind, costume, NULL, true, item, sizeof item, &k)) return false;
    if (sm_cache_get(&k, &b, &n)) {
        SmReader r = { b, n, 0, false };
        bool ok = sm_get_u32(&r) == PORTRAIT_FIT_MAGIC;
        if (ok) sm_get_bytes(&r, found, sizeof *found);
        ok = ok && !r.bad && r.pos == r.len;
        free(b);
        if (ok) return true;
        sm_cache_remove(&k);
    }
    // the unadjusted layer: what it shows is what was found
    if (!layer_key(game, kind, costume, NULL, false, item, sizeof item, &k) || !sm_cache_get(&k, &b, &n)) return false;
    PortraitCached c = portrait_entry_decode(b, n, NULL, found);
    free(b);
    return c == PORTRAIT_HIT;
}

// --- the cache entry: magic, PortraitInfo (host layout: the size is folded into the key), the layer --

void portrait_entry_encode(SmWriter *w, const PortraitInfo *info, const RmImage *layer)
{
    sm_put_u32(w, PORTRAIT_MAGIC);
    sm_put_bytes(w, info, sizeof *info);
    rm_image_save(w, layer);
}

void portrait_entry_encode_absent(SmWriter *w) { sm_put_u32(w, PORTRAIT_ABSENT_MAGIC); }

PortraitCached portrait_entry_decode(const u8 *b, size_t n, RmImage *layer, PortraitInfo *info)
{
    if (layer) memset(layer, 0, sizeof *layer);
    SmReader r = { b, n, 0, false };
    u32 magic = sm_get_u32(&r);
    if (magic == PORTRAIT_ABSENT_MAGIC && r.pos == r.len) return PORTRAIT_ABSENT;
    if (magic != PORTRAIT_MAGIC) return PORTRAIT_MISS;
    PortraitInfo pi;
    sm_get_bytes(&r, &pi, sizeof pi);
    RmImage im;
    if (r.bad || !rm_image_load(&r, &im)) return PORTRAIT_MISS;
    if (r.pos != r.len || im.w != PORTRAIT_W || im.h != PORTRAIT_H) {
        rm_image_free(&im);
        return PORTRAIT_MISS;
    }
    if (info) *info = pi;
    if (layer) *layer = im;
    else rm_image_free(&im);
    return PORTRAIT_HIT;
}

PortraitCached portrait_cached(s32 game, s32 kind, s32 costume, RmImage *layer, PortraitInfo *info)
{
    if (layer) memset(layer, 0, sizeof *layer);
    char item[32];
    SmCacheKey k;
    if (!portrait_key(game, kind, costume, item, sizeof item, &k)) return PORTRAIT_MISS;
    u8 *bytes;
    size_t n;
    if (!sm_cache_get(&k, &bytes, &n)) return PORTRAIT_MISS;
    PortraitCached r = portrait_entry_decode(bytes, n, layer, info);
    free(bytes);
    if (r == PORTRAIT_MISS) sm_cache_remove(&k);
    return r;
}

static void put(s32 game, s32 kind, s32 costume, const SmWriter *w)
{
    char item[32];
    SmCacheKey k;
    if (portrait_key(game, kind, costume, item, sizeof item, &k)) sm_cache_put(&k, w->buf, w->len);
}

void portrait_store_absent(s32 game, s32 kind, s32 costume)
{
    SmWriter w = { 0 };
    portrait_entry_encode_absent(&w);
    put(game, kind, costume, &w);
    free(w.buf);
}

void portrait_job_store(const PortraitJob *j)
{
    if (!j->ok) return;
    char item[32];
    SmCacheKey k;
    SmWriter w = { 0 };
    portrait_entry_encode(&w, &j->info, &j->layer);
    if (layer_key(j->game, j->kind, j->costume, &j->adj, false, item, sizeof item, &k)) sm_cache_put(&k, w.buf, w.len);
    free(w.buf);
    // an adjusted layer: what was found beside it, so the next adjustment only crops again
    if (!j->have_found && portrait_adjust_hash(&j->adj)) portrait_store_found(j->game, j->kind, j->costume, &j->found);
}

// --- building ------------------------------------------------------------------------------------

static bool load_art(u32 id, RmImage *im) { return ui_art_load(id, false, im, NULL) && im->rgba && im->w && im->h; }

// The art ids of a costume: the game's portrait, the render and a stand-in for a missing render.
static void art_ids(s32 game, s32 kind, s32 costume, u32 *tmpl, u32 *render, u32 *alt)
{
    if (game == MGAME_BRAWL) {
        *tmpl = UI_IMG_BRAWL_PORTRAIT(kind), *render = *alt = UI_IMG_BRAWL_RENDER(kind, costume);
    } else if (game == MGAME_MELEE) {
        *tmpl = UI_IMG_MELEE_PORTRAIT(kind), *render = *alt = UI_IMG_MELEE_RENDER(kind, costume);
    } else if (game == MGAME_SM4SH) {
        *tmpl = UI_IMG_SM4SH_ICON(kind, costume), *render = UI_IMG_SM4SH_RENDER(kind, costume), *alt = UI_IMG_SM4SH_PORTRAIT(kind, costume);
    } else {
        *tmpl = UI_IMG_ULT_ICON(kind, costume), *render = UI_IMG_ULT_RENDER(kind, costume), *alt = UI_IMG_ULT_PORTRAIT(kind, costume);
    }
}

bool portrait_job_begin(PortraitJob *j, s32 game, s32 kind, s32 costume)
{
    memset(j, 0, sizeof *j);
    j->game = game, j->kind = kind, j->costume = costume;
    if (!portrait_game(game) || kind < 0 || costume < 0 || costume >= PORTRAIT_MAX_COSTUMES) return false;
    j->adj = portrait_adjust_for(game, kind, costume);
    j->have_found = portrait_found_cached(game, kind, costume, &j->found);
    if (costume > 0) j->have_info0 = portrait_found_cached(game, kind, 0, &j->info0);
    return true;
}

bool portrait_job_read_art(PortraitJob *j)
{
    const s32 game = j->game, kind = j->kind, costume = j->costume;
    u32 tmpl, render, alt;
    art_ids(game, kind, costume, &tmpl, &render, &alt);
    if (!load_art(render, &j->render) && !load_art(alt, &j->render)) return false;
    load_art(tmpl, &j->tmpl);   // without it, the head rule
    if (game == MGAME_MELEE && j->tmpl.rgba) portrait_melee_icon_inner(&j->tmpl);
    if (costume > 0) {
        // costume 0's render, and its found crop (from the cache, portrait_job_begin; else its portrait, to find it again)
        art_ids(game, kind, 0, &tmpl, &render, &alt);
        if (load_art(render, &j->render0) || load_art(alt, &j->render0)) {
            if (!j->have_info0 && !portrait_one_cell(game)) load_art(tmpl, &j->tmpl0);
        } else {
            j->have_info0 = false;
        }
    }
    return true;
}

bool portrait_job_prepare(PortraitJob *j, s32 game, s32 kind, s32 costume)
{
    return portrait_job_begin(j, game, kind, costume) && portrait_job_read_art(j);
}

void portrait_melee_icon_inner(RmImage *icon)
{
    // MnSlChr's icons are 64x56: a 3-pixel frame and the name on a dark red band along the bottom, from row 41
    // (one line) or about 36 (two: "META KNIGHT"); the band is found as the first row past row 28 that is
    // mostly opaque near-black red (claim melee.art.css-icon-name)
    const u32 W = 64, H = 56, x0 = 3, y0 = 3, x1 = 61;
    if (!icon->rgba || !icon->w || !icon->h) return;
    u32 y1 = 41;
    if (icon->w == W && icon->h == H)
        for (u32 y = 28; y < 52; y++) {
            u32 dark = 0;
            for (u32 x = x0; x < x1; x++) {
                const u8 *p = icon->rgba + ((size_t)y * W + x) * 4;
                dark += p[3] == 255 && p[0] < 64 && p[0] >= p[1] && p[0] >= p[2] && p[1] < 32 && p[2] < 32;
            }
            if (dark * 10 >= (x1 - x0) * 6) {
                y1 = y;
                break;
            }
        }
    u32 ax = x0 * icon->w / W, ay = y0 * icon->h / H, bx = x1 * icon->w / W, by = y1 * icon->h / H;
    if (bx <= ax || by <= ay) return;
    u32 w = bx - ax, h = by - ay;
    u8 *px = malloc((size_t)w * h * 4);
    if (!px) return;
    for (u32 y = 0; y < h; y++) memcpy(px + (size_t)y * w * 4, icon->rgba + ((size_t)(ay + y) * icon->w + ax) * 4, (size_t)w * 4);
    free(icon->rgba);
    icon->rgba = px, icon->w = w, icon->h = h;
}

// The game's portrait in a render: registered, else the head rule.
static PortraitInfo locate(s32 game, const RmImage *tmpl, const RmImage *render)
{
    PortraitInfo pi;
    memset(&pi, 0, sizeof pi);
    pi.render_w = render->w, pi.render_h = render->h;
    pi.own = -1.0F;
    RmFit f;
    memset(&f, 0, sizeof f);
    f.score = -1.0F;
    if (tmpl->rgba && rm_fit_register(tmpl, render, NULL, &f) && f.score >= PORTRAIT_MIN_SCORE) {
        pi.method = PORTRAIT_REGISTERED;
        pi.flip = f.flip;
        pi.mode = f.mode;
        pi.score = f.score;
        pi.coverage = f.coverage;
        pi.tmpl = f.r;
        pi.crop = rm_fit_to_aspect(f.r, PORTRAIT_ASPECT, render->w, render->h);
        return pi;
    }
    f32 hf, tf;
    head_rule(game, &hf, &tf);
    pi.method = PORTRAIT_HEAD_RULE;
    pi.score = tmpl->rgba && f.score > -1.0F ? f.score : 0.0F;   // what registration managed, for the report
    pi.mode = f.mode;
    if (!rm_fit_head_rect(render, PORTRAIT_ASPECT, hf, tf, &pi.crop))
        pi.crop = rm_fit_to_aspect((RmFitRect){ 0, 0, 1, 1 }, PORTRAIT_ASPECT, render->w, render->h);
    pi.tmpl = pi.crop;
    return pi;
}

// A costume after costume 0, whose crop is i0.
static PortraitInfo follow(const PortraitJob *j, const PortraitInfo *i0)
{
    const RmImage none = { 0, 0, NULL };
    PortraitInfo pi;
    if (rm_fit_alpha_iou(&j->render0, &j->render) >= 0.92F) {
        // the same silhouette: costume 0's framing, checked against this costume's own portrait
        // where the game has one per costume
        pi = *i0;
        if (i0->method != PORTRAIT_REGISTERED) return pi;   // costume 0 fell back: so do its recolours
        pi.method = PORTRAIT_FROM_COSTUME0;
        if (portrait_one_cell(j->game) || !j->tmpl.rgba) return pi;
        RmFit f;
        if (rm_fit_refine(&j->tmpl, &j->render, i0->tmpl, i0->flip, i0->mode, &f)) {
            pi.own = f.score;
            if (f.score >= PORTRAIT_MIN_SCORE) {
                pi.method = PORTRAIT_REGISTERED;
                pi.own = -1.0F;
                pi.score = f.score, pi.coverage = f.coverage, pi.tmpl = f.r;
                pi.crop = rm_fit_to_aspect(f.r, PORTRAIT_ASPECT, j->render.w, j->render.h);
            }
        }
        return pi;
    }
    // another silhouette (an alternate character: Alph, a Koopaling, the other Wario outfit)
    if (!portrait_one_cell(j->game)) return locate(j->game, &j->tmpl, &j->render);
    // Brawl's cell is costume 0's: carry costume 0's crop across a silhouette registration
    RmFitOptions o = rm_fit_options_default();
    o.mode = RM_FIT_MODE_SILHOUETTE;
    o.min_frac = 0.5F;
    o.max_frac = 1.5F;
    RmFit f;
    f.score = 0.0F;
    if (i0->method == PORTRAIT_REGISTERED && rm_fit_register(&j->render0, &j->render, &o, &f) && f.score >= 0.85F) {
        pi = *i0;
        pi.method = PORTRAIT_SILHOUETTE_MAP;
        pi.score = f.score;
        pi.flip = i0->flip != f.flip;
        pi.tmpl = rm_fit_map(i0->tmpl, &f);
        pi.crop = rm_fit_map(i0->crop, &f);
        return pi;
    }
    pi = locate(j->game, &none, &j->render);
    pi.score = i0->method == PORTRAIT_REGISTERED ? f.score : 0.0F;   // what the silhouette managed, for the report
    return pi;
}

// Too few of the render's pixels for a layer (Brawl's Sheik is a small figure beside Zelda in their shared
// render): widened about its centre to PORTRAIT_MIN_SRC px.
static bool widen(RmFitRect *c, u32 render_w)
{
    f32 cw = (c->x1 - c->x0) * (f32)render_w;
    if (!(cw > 0.0F && cw < (f32)PORTRAIT_MIN_SRC)) return false;
    f32 k = (f32)PORTRAIT_MIN_SRC / cw, cx = (c->x0 + c->x1) * 0.5F, cy = (c->y0 + c->y1) * 0.5F;
    f32 hw = (c->x1 - c->x0) * 0.5F * k, hh = (c->y1 - c->y0) * 0.5F * k;
    *c = (RmFitRect){ cx - hw, cy - hh, cx + hw, cy + hh };
    return true;
}

void portrait_job_run(PortraitJob *j)
{
    j->ok = false;
    if (!j->render.rgba) return;
    // what was found: from the cache, or registered (costume 0's first, for a later costume)
    bool need0 = j->costume > 0 && j->render0.rgba && (!j->have_found || (j->adj.rect == 1 && !j->have_info0));
    if (need0 && !j->have_info0) {
        j->info0 = locate(j->game, portrait_one_cell(j->game) ? &j->tmpl : &j->tmpl0, &j->render0);
        j->info0.render_w = j->render0.w, j->info0.render_h = j->render0.h;
        j->have_info0 = true;   // (as follow() has always taken it: before costume 0's widening and icon check)
    }
    if (!j->have_found) {
        PortraitInfo f = j->costume > 0 && j->render0.rgba ? follow(j, &j->info0) : locate(j->game, &j->tmpl, &j->render);
        f.render_w = j->render.w, f.render_h = j->render.h;
        if (widen(&f.crop, j->render.w)) f.widened = true;
        // Melee: a registration on under PORTRAIT_MIN_SRC px of the CSP found some small patch of it, not the face
        // (Donkey Kong, Jigglypuff, Pichu and the Ice Climbers' icons are drawn apart from their CSPs): the icon's
        // own art is the cell then.
        if (j->game == MGAME_MELEE && f.widened && j->tmpl.rgba) {
            f.method = PORTRAIT_FROM_ICON;
            f.flip = false;
            f.crop = rm_fit_to_aspect((RmFitRect){ 0, 0, 1, 1 }, PORTRAIT_ASPECT, j->tmpl.w, j->tmpl.h);
        }
        f.adjust = 0;
        j->found = f;
    }
    j->found.render_w = (u16)j->render.w, j->found.render_h = (u16)j->render.h;
    // costume 0's found crop as its own layer took it (widened, as a cached one already is): what a rect is carried by
    PortraitInfo f0 = j->info0;
    if (j->costume > 0 && j->have_info0 && f0.method != PORTRAIT_FROM_ICON && widen(&f0.crop, f0.render_w ? f0.render_w : j->render0.w))
        f0.widened = true;
    j->info0 = f0;   // (what the studio carries back through)
    j->ok = portrait_crop_layer(j->game, &j->adj, &j->found, j->costume > 0 && j->have_info0 ? &f0 : NULL, &j->render, &j->tmpl, NULL, &j->layer,
                                &j->info);
}

bool portrait_crop_layer(s32 game, const PortraitAdjust *a, const PortraitInfo *found, const PortraitInfo *found0, const RmImage *render,
                         const RmImage *tmpl, const PortraitBases *bases, RmImage *layer, PortraitInfo *info)
{
    memset(layer, 0, sizeof *layer);
    *info = *found;
    bool icon = found->method == PORTRAIT_FROM_ICON;
    if (!portrait_adjust_identity(a)) {
        PortraitBases b;
        if (!bases && (a->anchor != PORTRAIT_ANCHOR_FACE || (icon && !a->rect))) portrait_bases(game, render, &b), bases = &b;
        info->crop = portrait_adjusted_crop(a, found, found0, bases, &icon);
        info->adjust = PORTRAIT_ADJ_ON;
        if (!icon && found->method == PORTRAIT_FROM_ICON) info->adjust |= PORTRAIT_ADJ_RENDER, info->flip = false;
        if (!icon && widen(&info->crop, found->render_w ? found->render_w : render->w)) info->widened = true;
    }
    if (icon) return tmpl && tmpl->rgba && rm_fit_crop(tmpl, info->crop, false, PORTRAIT_W, PORTRAIT_H, layer);
    return render && render->rgba && rm_fit_crop(render, info->crop, info->flip, PORTRAIT_W, PORTRAIT_H, layer);
}

void portrait_forget(s32 game, s32 kind, s32 costume)
{
    char item[32];
    SmCacheKey k;
    PortraitAdjust a = portrait_adjust_for(game, kind, costume);
    if (layer_key(game, kind, costume, &a, false, item, sizeof item, &k)) sm_cache_remove(&k);
    if (layer_key(game, kind, costume, NULL, false, item, sizeof item, &k)) sm_cache_remove(&k);
    if (layer_key(game, kind, costume, NULL, true, item, sizeof item, &k)) sm_cache_remove(&k);
}

void portrait_store_found(s32 game, s32 kind, s32 costume, const PortraitInfo *found)
{
    char item[32];
    SmCacheKey k;
    if (!layer_key(game, kind, costume, NULL, true, item, sizeof item, &k)) return;
    SmWriter f = { 0 };
    sm_put_u32(&f, PORTRAIT_FIT_MAGIC);
    sm_put_bytes(&f, found, sizeof *found);
    sm_cache_put(&k, f.buf, f.len);
    free(f.buf);
}

void portrait_job_free(PortraitJob *j)
{
    rm_image_free(&j->tmpl);
    rm_image_free(&j->tmpl0);
    rm_image_free(&j->render);
    rm_image_free(&j->render0);
    rm_image_free(&j->layer);
}

bool portrait_load(s32 game, s32 kind, s32 costume, RmImage *layer, PortraitInfo *info, bool *hit)
{
    if (hit) *hit = false;
    if (layer) memset(layer, 0, sizeof *layer);
    PortraitInfo pi;
    PortraitCached c = portrait_cached(game, kind, costume, layer, &pi);
    if (c != PORTRAIT_MISS) {
        if (info && c == PORTRAIT_HIT) *info = pi;
        if (hit) *hit = true;
        return c == PORTRAIT_HIT;
    }
    // later costumes build on costume 0's crop: make sure it's there first
    if (costume > 0 && portrait_cached(game, kind, 0, NULL, NULL) == PORTRAIT_MISS) {
        RmImage l0;
        if (portrait_load(game, kind, 0, &l0, NULL, NULL)) rm_image_free(&l0);
    }
    PortraitJob j;
    bool ok = portrait_job_prepare(&j, game, kind, costume);
    if (ok) {
        portrait_job_run(&j);
        ok = j.ok;
        portrait_job_store(&j);
    } else {
        portrait_store_absent(game, kind, costume);
    }
    if (ok) {
        if (info) *info = j.info;
        if (layer) *layer = j.layer, j.layer = (RmImage){ 0, 0, NULL };
    }
    portrait_job_free(&j);
    return ok;
}

const char *portrait_method_name(u8 m)
{
    switch (m) {
    case PORTRAIT_REGISTERED: return "registered";
    case PORTRAIT_FROM_COSTUME0: return "costume0";
    case PORTRAIT_SILHOUETTE_MAP: return "silhouette";
    case PORTRAIT_HEAD_RULE: return "head-rule";
    case PORTRAIT_FROM_ICON: return "icon";
    default: return "none";
    }
}
