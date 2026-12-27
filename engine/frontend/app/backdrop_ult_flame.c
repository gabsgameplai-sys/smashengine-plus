// backdrop_ult_flame.c — Ultimate's character-select backdrop (backdrop.h, id "ultimate:css_flame"): the dark base under the
// grid and the animated colour "flame" the game shows inside the grid's cells, drawn from the user's own data.arc.
//
// What the game draws (research/ui_backdrops.md "Ultimate"; Eden draw log of the character select, 13.0.2):
// ui/layout/menu/chara_select/chara_select/layout.arc is a SARC holding the layout (blyt/chara_select.bflyt), its
// animations (anim/*.bflan) and textures (timg/__Combined.bntx). Five of its picture panes make the backdrop:
//   black_base_com   1920x632 at (0,180): an opaque near-black quad (material colour 1/255 x a blue vertex gradient);
//   black_base_def   the same rect, additive: a grunge texture x material colour 5/255 x the gradient;
//   [the cells]      set_parts_chr_bg_s_00..90 under mask_root/masking: the grid's 13x7 cells, a mask the flame shows in;
//   chara_bg_hd_00   1920x632 at (0,164), opaque: chara_select_bg_13 (a blue-white-yellow strip) offset by an indirect warp
//                    from two copies of com_charaselect_bg_00 (an "overlay" of the two, x the material's indirect matrix);
//   chara_bg_hd_01   alpha blended: chara_select_bg_14 warped by the brighter of two com_charaselect_bg_01 lookups, its
//                    alpha the product of their alphas (blotches of the second strip over the first);
//   chara_bg_hd_02   additive, pane alpha 220: a colour burn of com_charaselect_bg_03 by chara_select_bg_13 (white where
//                    the burn's base is white), alpha the smaller of the masks, warped by com_charaselect_bg_00.
// Every texture coordinate is a pane-based projection (pane-local pixels / the texture's size, centred) through the material's
// texture SRT, which anim/chara_select_bg_anime.bflan animates (1600 frames, looped: linear scrolls, Hermite scale wobble).
// The three layers' fragment programs are the game's own (decoded from Eden's SPIR-V dumps), in linear light on an sRGB
// target: here they run in one pass that blends in linear and writes the sRGB-encoded result.
//
// Two backends, the same GLSL bodies. GL: the game's cells (own_mask) and the caller's `mask` through the stencil. SDL_GPU: the
// bodies through gpu2d (no vertex buffer: the corners from the vertex index), the quads mapped into the open pass's whole target
// (u_view's offset) and cut to the caller's rectangle by the scissor; the game's cells (own_mask) as one scissored draw of the flame
// per cell, and the caller's stencil `mask` not honoured (no caller passes one).
//
// Presentation only. Deterministic in t (frame = t * 60, looped at the animation's length).
#include "backdrop.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>


#include "gamedata.h"
#include "gfx.h"
#include "gfx_gl.h"
#include "manifest.h"
#include "mesh.h"
#include "sm_cache.h"
#include "ult_fighter.h"
#include "ult_fs.h"
#include "ult_tex.h"

#ifdef SM_GPU
#include "gfx_gpu.h"
#include "gfx_gpu2d.h"
#endif

#define LAYOUT_PATH "ui/layout/menu/chara_select/chara_select/layout.arc"
#define CACHE_VERSION 1u

static u16 rd16(const u8 *p) { return (u16)(p[0] | p[1] << 8); }
static u32 rd32(const u8 *p) { return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }
static f32 rdf(const u8 *p)
{
    u32 v = rd32(p);
    f32 f;
    memcpy(&f, &v, 4);
    return f;
}

// ---- SARC ----
static const u8 *sarc_find(const u8 *b, u32 n, const char *name, u32 *size)
{
    if (n < 0x20 || memcmp(b, "SARC", 4)) return NULL;
    u32 hl = rd16(b + 4), data = rd32(b + 0x0C);
    if (hl + 12 > n || memcmp(b + hl, "SFAT", 4)) return NULL;
    u32 cnt = rd16(b + hl + 6);
    u32 fnt = hl + 12 + 16 * cnt;
    if (fnt + 8 > n || memcmp(b + fnt, "SFNT", 4)) return NULL;
    for (u32 i = 0; i < cnt; i++) {
        const u8 *e = b + hl + 12 + 16 * i;
        u32 attr = rd32(e + 4), s = rd32(e + 8), t = rd32(e + 12);
        if (!(attr & 0x01000000)) continue;
        u32 no = fnt + 8 + (attr & 0xFFFF) * 4;
        if (no >= n || strncmp((const char *)b + no, name, n - no)) continue;
        if (data + t > n || s > t) return NULL;
        *size = t - s;
        return b + data + s;
    }
    return NULL;
}

// ---- BFLYT (Switch, v8/v9): the texture list, the materials and the panes this backdrop needs ----
typedef struct TexSrt { f32 t[2], rot, s[2]; } TexSrt;
typedef struct Mat {
    char name[29];
    u32 ntex, nsrt;
    u16 tex[3];
    TexSrt srt[3];
    u8 black[4], white[4];
    f32 ind_rot, ind_s[2];
    s8 blend;   // -1: no blend block (the default alpha blend), 0: off (opaque), 1: on
} Mat;
typedef struct Pane {
    char name[25];
    s32 parent;
    u8 flags, alpha;
    f32 t[2], s[2], size[2];
    u8 vc[4][4];   // pic1: TL, TR, BL, BR
    s32 mat;       // pic1: material index, else -1
} Pane;
typedef struct Layout {
    char tex[64][64];
    u32 ntex;
    Mat *mat;
    u32 nmat;
    Pane *pane;
    u32 npane;
} Layout;

static bool mat_parse(const u8 *m, size_t avail, Mat *o)
{
    if (avail < 44) return false;
    memset(o, 0, sizeof *o);
    memcpy(o->name, m, 28);
    u32 fl = rd32(m + 28);
    memcpy(o->black, m + 36, 4), memcpy(o->white, m + 40, 4);
    u32 ntex = fl & 3, nmtx = (fl >> 2) & 3, ntcg = (fl >> 4) & 3, ntev = (fl >> 6) & 7;
    size_t q = 44;
    o->ntex = ntex, o->nsrt = nmtx;
    for (u32 i = 0; i < ntex; i++, q += 4) {
        if (q + 4 > avail) return false;
        o->tex[i] = rd16(m + q);
    }
    for (u32 i = 0; i < nmtx; i++, q += 20) {
        if (q + 20 > avail) return false;
        o->srt[i] = (TexSrt){ { rdf(m + q), rdf(m + q + 4) }, rdf(m + q + 8), { rdf(m + q + 12), rdf(m + q + 16) } };
    }
    q += ntcg * 16 + ntev * 4;   // texture coordinate generators (16 bytes from v8), TEV stages
    if (fl & (1u << 9)) q += 8;  // alpha compare
    o->blend = -1;
    if (fl & (1u << 10)) {
        if (q + 4 > avail) return false;
        o->blend = m[q] ? 1 : 0;
        q += 4;
    }
    if (fl & (1u << 12)) q += 4;   // separate (logic) blend
    if (fl & (1u << 14)) {
        if (q + 12 > avail) return false;
        o->ind_rot = rdf(m + q), o->ind_s[0] = rdf(m + q + 4), o->ind_s[1] = rdf(m + q + 8);
    }
    return true;
}

static void layout_free(Layout *l)
{
    free(l->mat);
    free(l->pane);
    memset(l, 0, sizeof *l);
}

static bool layout_parse(const u8 *b, u32 n, Layout *l)
{
    memset(l, 0, sizeof *l);
    if (n < 0x14 || memcmp(b, "FLYT", 4) || rd32(b + 8) < 0x08000000u) return false;
    u32 o = rd16(b + 6), nsec = rd16(b + 0x10);
    s32 stack[32], depth = 0, last = -1;
    stack[0] = -1;
    for (u32 si = 0; si < nsec && o + 8 <= n; si++) {
        const u8 *s = b + o;
        u32 sz = rd32(s + 4);
        if (sz < 8 || o + sz > n) break;
        if (!memcmp(s, "txl1", 4)) {
            u32 cnt = rd16(s + 8);
            for (u32 i = 0; i < cnt && i < 64; i++) {
                u32 so = 12 + rd32(s + 12 + 4 * i);
                if (so < sz) snprintf(l->tex[i], sizeof l->tex[i], "%.*s", (int)(sz - so), (const char *)s + so);
            }
            l->ntex = cnt < 64 ? cnt : 64;
        } else if (!memcmp(s, "mat1", 4)) {
            u32 cnt = rd16(s + 8);
            l->mat = calloc(cnt ? cnt : 1, sizeof *l->mat);
            for (u32 i = 0; i < cnt; i++) {
                u32 mo = rd32(s + 12 + 4 * i), me = i + 1 < cnt ? rd32(s + 12 + 4 * (i + 1)) : sz;
                if (mo >= sz || me > sz || me < mo || !mat_parse(s + mo, me - mo, &l->mat[i])) return false;
            }
            l->nmat = cnt;
        } else if (!memcmp(s, "pan1", 4) || !memcmp(s, "pic1", 4) || !memcmp(s, "bnd1", 4) || !memcmp(s, "txt1", 4) ||
                   !memcmp(s, "wnd1", 4) || !memcmp(s, "prt1", 4) || !memcmp(s, "scr1", 4) || !memcmp(s, "ali1", 4)) {
            if (sz < 8 + 0x4C) return false;
            if ((l->npane & 255) == 0) l->pane = realloc(l->pane, (l->npane + 256) * sizeof *l->pane);
            Pane *p = &l->pane[l->npane];
            memset(p, 0, sizeof *p);
            const u8 *d = s + 8;
            p->flags = d[0], p->alpha = d[2];
            memcpy(p->name, d + 4, 24);
            p->t[0] = rdf(d + 0x24), p->t[1] = rdf(d + 0x28);
            p->s[0] = rdf(d + 0x3C), p->s[1] = rdf(d + 0x40);
            p->size[0] = rdf(d + 0x44), p->size[1] = rdf(d + 0x48);
            p->parent = stack[depth];
            p->mat = -1;
            if (!memcmp(s, "pic1", 4) && sz >= 8 + 0x4C + 20) {
                memcpy(p->vc, d + 0x4C, 16);
                p->mat = rd16(d + 0x5C);
            }
            last = (s32)l->npane++;
        } else if (!memcmp(s, "pas1", 4)) {
            if (depth + 1 < 32) stack[++depth] = last;
        } else if (!memcmp(s, "pae1", 4)) {
            if (depth > 0) depth--;
        }
        o += sz;
    }
    return l->nmat && l->npane;
}

static s32 find_pane(const Layout *l, const char *name)
{
    for (u32 i = 0; i < l->npane; i++)
        if (!strcmp(l->pane[i].name, name)) return (s32)i;
    return -1;
}

// A pane's centre in layout coordinates (x right, y up, the screen's centre at 0) and its alpha with its parents' (those that
// pass theirs on, flag 0x2). The chain here has no rotation and unit scale: translations add.
static void pane_global(const Layout *l, s32 i, f32 *x, f32 *y, f32 *alpha)
{
    f32 gx = 0, gy = 0, a = 1;
    bool own = true;
    for (s32 k = i; k >= 0; k = l->pane[k].parent) {
        gx += l->pane[k].t[0], gy += l->pane[k].t[1];
        if (own || (l->pane[k].flags & 2)) a *= l->pane[k].alpha / 255.0F;
        own = false;
    }
    *x = gx, *y = gy, *alpha = a;
}

// ---- BFLAN: the texture SRT curves (FLTS) of the materials ----
typedef struct Curve { u8 nkey; f32 key[12][3]; } Curve;   // Hermite keys: frame, value, slope
typedef struct MatAnim { Curve c[3][5]; bool on[3][5]; } MatAnim;   // [texture SRT][translate S, T, rotate, scale S, T]

static f32 curve_at(const Curve *c, f32 f)
{
    if (f <= c->key[0][0]) return c->key[0][1];
    for (u32 k = 0; k + 1 < c->nkey; k++) {
        const f32 *a = c->key[k], *b = c->key[k + 1];
        if (f > b[0]) continue;
        f32 d = b[0] - a[0];
        if (d <= 0) return b[1];
        f32 t = (f - a[0]) / d, t2 = t * t, t3 = t2 * t;
        return a[1] * (2 * t3 - 3 * t2 + 1) + b[1] * (-2 * t3 + 3 * t2) + (a[2] * (t3 - 2 * t2 + t) + b[2] * (t3 - t2)) * d;
    }
    return c->key[c->nkey - 1][1];
}

// Fills anim[k] for the materials named names[k]; returns the animation's length in frames (0 on a parse failure).
static u32 anim_parse(const u8 *b, u32 n, const char *const *names, u32 nn, MatAnim *anim)
{
    if (n < 0x14 || memcmp(b, "FLAN", 4)) return 0;
    u32 o = rd16(b + 6), nsec = rd16(b + 0x10), frames = 0;
    for (u32 si = 0; si < nsec && o + 8 <= n; si++) {
        const u8 *s = b + o;
        u32 sz = rd32(s + 4);
        if (sz < 8 || o + sz > n) break;
        if (!memcmp(s, "pai1", 4) && sz >= 0x14) {
            frames = rd16(s + 8);
            u32 ncont = rd16(s + 0xE), co = rd32(s + 0x10);
            for (u32 ci = 0; ci < ncont && co + 4 * (ci + 1) <= sz; ci++) {
                u32 c = rd32(s + co + 4 * ci);
                if (c + 32 > sz) continue;
                const u8 *cp = s + c;
                char name[29] = { 0 };
                memcpy(name, cp, 28);
                u32 ntag = cp[28];
                s32 which = -1;
                for (u32 k = 0; k < nn; k++)
                    if (cp[29] == 1 && !strcmp(name, names[k])) which = (s32)k;
                if (which < 0) continue;
                for (u32 ti = 0; ti < ntag; ti++) {
                    u32 tg = c + rd32(cp + 32 + 4 * ti);
                    if (tg + 8 > sz || memcmp(s + tg, "FLTS", 4)) continue;
                    u32 ne = s[tg + 4];
                    for (u32 ei = 0; ei < ne; ei++) {
                        u32 en = tg + rd32(s + tg + 8 + 4 * ei);
                        if (en + 12 > sz) continue;
                        u32 idx = s[en], tgt = s[en + 1], dt = s[en + 2], nk = rd16(s + en + 4), ko = en + rd32(s + en + 8);
                        if (idx >= 3 || tgt >= 5 || dt != 2 || !nk || nk > 12 || ko + 12 * nk > sz) continue;
                        Curve *cv = &anim[which].c[idx][tgt];
                        cv->nkey = (u8)nk;
                        for (u32 k = 0; k < nk; k++)
                            for (u32 j = 0; j < 3; j++) cv->key[k][j] = rdf(s + ko + 12 * k + 4 * j);
                        anim[which].on[idx][tgt] = true;
                    }
                }
            }
        }
        o += sz;
    }
    return frames;
}

// ---- the decoded textures, cached (sm_cache "ultimate/backdrop") ----
enum { T_WHITE, T_GRUNGE, T_BG13, T_BG14, T_N00, T_N01, T_N03, T_COUNT };
typedef struct Tex { u32 w, h; bool srgb; u8 *rgba; } Tex;

typedef struct BuildCtx { const u8 *bntx; u32 bntx_n; s32 index[T_COUNT]; } BuildCtx;

static bool build_textures(void *user, SmWriter *out, char *err, size_t errlen)
{
    BuildCtx *c = user;
    for (u32 i = 0; i < T_COUNT; i++) {
        RmImage im;
        UltTexInfo info;
        if (c->index[i] < 0 || !ult_bntx_decode(c->bntx, c->bntx_n, (u32)c->index[i], &im, &info, err, errlen)) {
            if (c->index[i] < 0) snprintf(err, errlen, "texture %u not in the layout's archive", i);
            return false;
        }
        sm_put_u32(out, im.w), sm_put_u32(out, im.h), sm_put_u8(out, (info.fmt & 0xFF) == 0x06);
        sm_put_bytes(out, im.rgba, (size_t)im.w * im.h * 4);
        free(im.rgba);
    }
    return true;
}

static s32 bntx_index(const u8 *d, u32 n, const char *name)
{
    if (n < 0x30 || memcmp(d, "BNTX", 4)) return -1;
    u32 cnt = rd32(d + 0x24);
    u32 arr = rd32(d + 0x28);
    for (u32 i = 0; i < cnt && arr + 8 * (i + 1) <= n; i++) {
        u32 bo = rd32(d + arr + 8 * i);
        if (bo + 0x68 > n) continue;
        u32 no = rd32(d + bo + 0x60);
        if (no + 2 > n) continue;
        u32 len = rd16(d + no);
        if (no + 2 + len <= n && len == strlen(name) && !memcmp(d + no + 2, name, len)) return (s32)i;
    }
    return -1;
}

// ---- the backdrop ----
enum { L_COM, L_DEF, L_HD0, L_HD1, L_HD2, L_COUNT };
static const char *const kPanes[L_COUNT] = { "black_base_com", "black_base_def", "chara_bg_hd_00", "chara_bg_hd_01", "chara_bg_hd_02" };

typedef struct LayerInfo {
    f32 x, y, w, h, alpha;   // centre, size (layout pixels), pane alpha
    u8 vc[4][4];
    Mat mat;
    s32 tex[3];              // T_* per material texture
} LayerInfo;

struct Backdrop {
    LayerInfo layer[L_COUNT];
    MatAnim anim[3];         // the three flame materials
    u32 frames;
    f32 frame;
    f32 cell[128][4];        // the grid's cells: centre, size
    u32 ncell;
    Tex tex[T_COUNT];
    // GL
    GLuint gtex[T_COUNT], vao, p_base, p_flame, p_mask;
#ifdef SM_GPU
    // SDL_GPU
    GfxProgram *g_base, *g_flame;
    GfxVertexLayout g_lay;   // (none: the corners from the vertex index)
    SDL_GPUTexture *g_tex[T_COUNT];
#endif
};

static bool load(Backdrop *b, char *err, size_t errlen)
{
    const UltGame *g = ult_loader();
    if (!g || !g->fs) {
        snprintf(err, errlen, "Ultimate's data isn't open");
        return false;
    }
    u32 n = 0;
    u8 *arc = ult_fs_read(g->fs, LAYOUT_PATH, &n);
    if (!arc) {
        snprintf(err, errlen, "%s: not in the archive", LAYOUT_PATH);
        return false;
    }
    bool ok = false;
    u32 nl = 0, na = 0, nt = 0;
    const u8 *ly = sarc_find(arc, n, "blyt/chara_select.bflyt", &nl), *an = sarc_find(arc, n, "anim/chara_select_bg_anime.bflan", &na),
             *bn = sarc_find(arc, n, "timg/__Combined.bntx", &nt);
    Layout l;
    memset(&l, 0, sizeof l);
    if (!ly || !an || !bn || !layout_parse(ly, nl, &l)) {
        snprintf(err, errlen, "%s: the character select's layout isn't readable", LAYOUT_PATH);
        goto done;
    }
    static const char *const kTexName[T_COUNT] = { "com_white32^s", "com_mode_bg00_melee_06^s", "chara_select_bg_13^u", "chara_select_bg_14^u",
                                                   "com_charaselect_bg_00+u", "com_charaselect_bg_01+u", "com_charaselect_bg_03^s" };
    for (u32 k = 0; k < L_COUNT; k++) {
        s32 pi = find_pane(&l, kPanes[k]);
        if (pi < 0 || l.pane[pi].mat < 0 || (u32)l.pane[pi].mat >= l.nmat) {
            snprintf(err, errlen, "layout: no picture pane %s", kPanes[k]);
            goto done;
        }
        LayerInfo *li = &b->layer[k];
        pane_global(&l, pi, &li->x, &li->y, &li->alpha);
        li->w = l.pane[pi].size[0] * l.pane[pi].s[0], li->h = l.pane[pi].size[1] * l.pane[pi].s[1];
        memcpy(li->vc, l.pane[pi].vc, sizeof li->vc);
        li->mat = l.mat[l.pane[pi].mat];
        for (u32 t = 0; t < 3; t++) {
            li->tex[t] = -1;
            if (t >= li->mat.ntex || li->mat.tex[t] >= l.ntex) continue;
            for (u32 j = 0; j < T_COUNT; j++)
                if (!strcmp(l.tex[li->mat.tex[t]], kTexName[j])) li->tex[t] = (s32)j;
            if (li->tex[t] < 0) {
                snprintf(err, errlen, "layout: %s uses an unexpected texture %s", kPanes[k], l.tex[li->mat.tex[t]]);
                goto done;
            }
        }
    }
    // the grid's cells (the game's own mask: its full 13x7 grid)
    for (u32 c = 0; c < 128; c++) {
        char nm[32];
        snprintf(nm, sizeof nm, "set_parts_chr_bg_s_%02u", c);
        s32 pi = find_pane(&l, nm);
        if (pi < 0) break;
        f32 a;
        pane_global(&l, pi, &b->cell[c][0], &b->cell[c][1], &a);
        b->cell[c][2] = l.pane[pi].size[0], b->cell[c][3] = l.pane[pi].size[1];
        b->ncell = c + 1;
    }
    const char *mats[3] = { kPanes[L_HD0], kPanes[L_HD1], kPanes[L_HD2] };
    b->frames = anim_parse(an, na, mats, 3, b->anim);
    if (!b->frames) {
        snprintf(err, errlen, "layout: chara_select_bg_anime isn't readable");
        goto done;
    }
    // the textures: decoded once, cached
    BuildCtx bc = { bn, nt, { 0 } };
    for (u32 j = 0; j < T_COUNT; j++) bc.index[j] = bntx_index(bn, nt, kTexName[j]);
    SmCacheKey key = { "ultimate", "backdrop", "css_flame", sm_hash64(arc, n, CACHE_VERSION), CACHE_VERSION };
    u8 *blob = NULL;
    size_t bl = 0;
    if (!sm_cache_get_or_build(&key, build_textures, &bc, &blob, &bl, NULL, err, errlen)) goto done;
    size_t q = 0;
    for (u32 j = 0; j < T_COUNT; j++) {
        if (q + 9 > bl) break;
        Tex *t = &b->tex[j];
        t->w = rd32(blob + q), t->h = rd32(blob + q + 4), t->srgb = blob[q + 8];
        q += 9;
        size_t sz = (size_t)t->w * t->h * 4;
        if (q + sz > bl) break;
        t->rgba = malloc(sz);
        memcpy(t->rgba, blob + q, sz);
        q += sz;
    }
    free(blob);
    ok = q == bl;
    if (!ok) snprintf(err, errlen, "backdrop cache entry is damaged");
done:
    layout_free(&l);
    free(arc);
    return ok;
}

// ---- GL ----
// The pane quad: the corners from gl_VertexID; u_rect = centre, size (layout pixels); u_view maps layout pixels to clip space.
// v_local: pane-local position (layout pixels, y up), v_vc: the vertex colour.
#define SHADER_COMMON                                                                                                                    \
    "#ifdef VERTEX\n"                                                                                                                    \
    "uniform vec4 u_rect; uniform vec4 u_view; uniform vec4 u_vc[4];\n"                                                                 \
    "out vec2 v_local; out vec4 v_vc;\n"                                                                                                 \
    "void main() {\n"                                                                                                                    \
    "  int i = gl_VertexID; vec2 c = vec2((i == 1 || i == 3) ? 0.5 : -0.5, (i >= 2) ? -0.5 : 0.5);\n"                                    \
    "  v_local = c * u_rect.zw; v_vc = u_vc[i];\n"                                                                                       \
    "  vec2 g = u_rect.xy + v_local;\n"                                                                                                  \
    "  gl_Position = vec4(g * u_view.xy + u_view.zw, 0.0, 1.0);\n"                                                                       \
    "}\n"                                                                                                                                \
    "#endif\n"

// The flame: the three layers of the game's programs, composed in linear light, written sRGB-encoded (opaque: the first layer is).
// u_m[k*2], u_m[k*2+1]: texture k's rows (a0 a1 a2), (b0 b1 b2) of the game's SRT matrix; u_ts[k]: 1 / texture k's size.
// Textures: 0 bg_13, 1 bg_14, 2 bg_00 (noise), 3 bg_01 (noise), 4 bg_03 (mask). Layer textures: hd_00 (0,2,2), hd_01 (1,3,3),
// hd_02 (4,0,2).
static const char kFlameSrc[] = SHADER_COMMON
    "#ifdef FRAGMENT\n"
    "in vec2 v_local; in vec4 v_vc; out vec4 o_col;\n"
    "uniform sampler2D u_bg13, u_bg14, u_n00, u_n01, u_n03;\n"
    "uniform vec3 u_m[18]; uniform vec2 u_ts[9];\n"
    "uniform vec4 u_ind[3];\n"      // per layer: the indirect matrix m00 m01 m10 m11
    "uniform vec4 u_c0[3], u_c4[3];\n"   // per layer: white - black, black (linear)
    "uniform float u_a2;\n"         // hd_02's vertex alpha (pane alpha)
    "vec2 uvk(int k) {\n"
    "  vec2 p = vec2(v_local.x * u_ts[k].x + 0.5, 0.5 - v_local.y * u_ts[k].y);\n"
    "  return vec2(dot(u_m[2 * k], vec3(p, 1.0)), 1.0 - dot(u_m[2 * k + 1], vec3(p, 1.0)));\n"
    "}\n"
    "float ovl(float a, float b) { return a < 0.5 ? 2.0 * a * b : 1.0 - (2.0 - 2.0 * a) * (1.0 - b); }\n"
    "vec3 enc(vec3 c) { c = clamp(c, 0.0, 1.0); return mix(c * 12.92, 1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055, step(0.0031308, c)); }\n"
    "void main() {\n"
    // hd_00: opaque; the offset is the overlay of the two noise lookups through the indirect matrix
    "  vec4 i1 = texture(u_n00, uvk(1)), i2 = texture(u_n00, uvk(2));\n"
    "  float o1 = ovl((i1.x - 0.5) * 2.0, (i2.x - 0.5) * 2.0), o2 = ovl((i1.y - 0.5) * 2.0, (i2.y - 0.5) * 2.0);\n"
    "  vec2 off = vec2(o1 * u_ind[0].x + o2 * u_ind[0].y, o1 * u_ind[0].z + o2 * u_ind[0].w) * 0.5;\n"
    "  vec3 col = texture(u_bg13, uvk(0) + off).rgb * u_c0[0].rgb + u_c4[0].rgb;\n"
    // hd_01: alpha blended; the brighter of the two noise lookups
    "  vec4 j1 = texture(u_n01, uvk(4)), j2 = texture(u_n01, uvk(5));\n"
    "  float p1 = max((j2.x - 0.5) * 2.0, (j1.x - 0.5) * 2.0), p2 = max((j2.y - 0.5) * 2.0, (j1.y - 0.5) * 2.0);\n"
    "  vec2 off1 = vec2(p1 * u_ind[1].x + p2 * u_ind[1].y, p1 * u_ind[1].z + p2 * u_ind[1].w) * 0.5;\n"
    "  vec4 t1 = texture(u_bg14, uvk(3) + off1);\n"
    "  float a1 = clamp(min(j1.w * j2.w, t1.w) * u_c0[1].w + u_c4[1].w, 0.0, 1.0);\n"
    "  col = mix(col, t1.rgb * u_c0[1].rgb + u_c4[1].rgb, a1);\n"
    // hd_02: additive; a colour burn of the mask by the strip, warped by one noise lookup (2x3 matrix centred on 0.5)
    "  vec4 k = texture(u_n00, uvk(8));\n"
    "  vec2 off2 = vec2((k.x - 0.5) * u_ind[2].x + (k.y - 0.5) * u_ind[2].y, (k.x - 0.5) * u_ind[2].z + (k.y - 0.5) * u_ind[2].w);\n"
    "  vec4 A = texture(u_n03, uvk(6) + off2), B = texture(u_bg13, uvk(7) + off2);\n"
    "  vec3 burn = clamp(1.0 - (1.00001 - A.rgb) / B.rgb, 0.0, 1.0) * u_c0[2].rgb + u_c4[2].rgb;\n"
    "  float a2 = clamp(min(min(k.w, A.w), min(k.w, B.w)) * u_c0[2].w + u_c4[2].w, 0.0, 1.0) * u_a2;\n"
    "  col = min(col + burn * a2, vec3(1.0));\n"
    "  o_col = vec4(enc(col), 1.0);\n"
    "}\n"
    "#endif\n";

// The dark base: black_base_com (opaque) then black_base_def (additive), each tex * (white - black) + black, x the vertex colour.
static const char kBaseSrc[] = SHADER_COMMON
    "#ifdef FRAGMENT\n"
    "in vec2 v_local; in vec4 v_vc; out vec4 o_col;\n"
    "uniform sampler2D u_white, u_grunge; uniform vec4 u_rect;\n"
    "uniform vec4 u_c0[2], u_c4[2];\n"
    "vec3 enc(vec3 c) { c = clamp(c, 0.0, 1.0); return mix(c * 12.92, 1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055, step(0.0031308, c)); }\n"
    "void main() {\n"
    "  vec2 uv = vec2(v_local.x / u_rect.z + 0.5, 0.5 - v_local.y / u_rect.w);\n"
    "  vec4 w = texture(u_white, uv) * u_c0[0] + u_c4[0];\n"
    "  vec3 col = w.rgb * v_vc.rgb;\n"
    "  vec4 g = (texture(u_grunge, uv) * u_c0[1] + u_c4[1]) * v_vc;\n"
    "  col = min(col + g.rgb * clamp(g.a, 0.0, 1.0), vec3(1.0));\n"
    "  o_col = vec4(enc(col), 1.0);\n"
    "}\n"
    "#endif\n";

static const char kMaskSrc[] = SHADER_COMMON
    "#ifdef FRAGMENT\n"
    "in vec2 v_local; in vec4 v_vc; out vec4 o_col;\n"
    "void main() { o_col = vec4(0.0); }\n"
    "#endif\n";

static bool gl_init(Backdrop *b)
{
    b->p_flame = gfx_gl_program(kFlameSrc, "backdrop ultimate:css_flame");
    b->p_base = gfx_gl_program(kBaseSrc, "backdrop ultimate:css_flame base");
    b->p_mask = gfx_gl_program(kMaskSrc, "backdrop ultimate:css_flame mask");
    if (!b->p_flame || !b->p_base || !b->p_mask) return false;
    glGenVertexArrays(1, &b->vao);
    glGenTextures(T_COUNT, b->gtex);
    for (u32 i = 0; i < T_COUNT; i++) {
        Tex *t = &b->tex[i];
        glBindTexture(GL_TEXTURE_2D, b->gtex[i]);
        glTexImage2D(GL_TEXTURE_2D, 0, t->srgb ? GL_SRGB8_ALPHA8 : GL_RGBA8, (GLsizei)t->w, (GLsizei)t->h, 0, GL_RGBA, GL_UNSIGNED_BYTE,
                     t->rgba);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        // the flame's textures repeat (wrap 1 in their materials); the base's clamp
        GLint wrap = i == T_WHITE || i == T_GRUNGE ? GL_CLAMP_TO_EDGE : GL_REPEAT;
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wrap);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wrap);
        free(t->rgba);
        t->rgba = NULL;
    }
    glBindTexture(GL_TEXTURE_2D, 0);
    return true;
}

// ---- SDL_GPU ----
#ifdef SM_GPU
static void gpu_free(Backdrop *b)
{
    GfxDevice *dev = gfx_gpu_current();
    if (!dev) return;
    SDL_GPUDevice *sd = gfx_gpu_device(dev);
    if (b->g_flame) gfx_program_destroy(sd, b->g_flame);
    if (b->g_base) gfx_program_destroy(sd, b->g_base);
    for (u32 i = 0; i < T_COUNT; i++)
        if (b->g_tex[i]) SDL_ReleaseGPUTexture(sd, b->g_tex[i]);
    b->g_flame = b->g_base = NULL;
}

static bool gpu_init(Backdrop *b)
{
    GfxDevice *dev = gfx_gpu_current();
    if (!dev || !gpu2d_compile(dev, kFlameSrc, "backdrop ultimate:css_flame", &b->g_flame) ||
        !gpu2d_compile(dev, kBaseSrc, "backdrop ultimate:css_flame base", &b->g_base))
        return false;
    memset(&b->g_lay, 0, sizeof b->g_lay);
    gpu2d_warm(dev, b->g_flame, &b->g_lay, GFX_PRIM_TRIANGLE_STRIP, 1u << G2D_ALPHA);   // (opaque output: alpha 1 over anything)
    gpu2d_warm(dev, b->g_base, &b->g_lay, GFX_PRIM_TRIANGLE_STRIP, 1u << G2D_ALPHA);
    SDL_GPUDevice *sd = gfx_gpu_device(dev);
    for (u32 i = 0; i < T_COUNT; i++) {
        Tex *t = &b->tex[i];
        SDL_GPUTextureCreateInfo ci;
        SDL_zero(ci);
        ci.type = SDL_GPU_TEXTURETYPE_2D;
        ci.format = t->srgb ? SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM_SRGB : SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;   // (GL's SRGB8_ALPHA8 / RGBA8)
        ci.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
        ci.width = t->w, ci.height = t->h, ci.layer_count_or_depth = 1, ci.num_levels = 1;
        b->g_tex[i] = SDL_CreateGPUTexture(sd, &ci);
        SDL_GPUTextureRegion r;
        SDL_zero(r);
        r.texture = b->g_tex[i], r.w = t->w, r.h = t->h, r.d = 1;
        if (!b->g_tex[i] || !gfx_gpu_side_upload_texture(dev, &r, t->rgba, (size_t)t->w * t->h * 4)) return false;
        free(t->rgba);
        t->rgba = NULL;
    }
    return true;
}
#endif

static Backdrop *ult_flame_create(char *err, size_t errlen)
{
    const bool gl = gfx_backend_is_gl();
    Backdrop *b = calloc(1, sizeof *b);
    if (!load(b, err, errlen)) {
        for (u32 i = 0; i < T_COUNT; i++) free(b->tex[i].rgba);
        free(b);
        return NULL;
    }
#ifdef SM_GPU
    if (!gl) {
        if (!gpu_init(b)) {
            snprintf(err, errlen, "backdrop shaders or textures failed (logged)");
            gpu_free(b);
            for (u32 i = 0; i < T_COUNT; i++) free(b->tex[i].rgba);
            free(b);
            return NULL;
        }
        return b;
    }
#endif
    if (!gl || !gfx_gl_guard("backdrop ultimate:css_flame")) {
        snprintf(err, errlen, "no graphics backend for it");
        for (u32 i = 0; i < T_COUNT; i++) free(b->tex[i].rgba);
        free(b);
        return NULL;
    }
    if (!gl_init(b)) {
        snprintf(err, errlen, "backdrop shaders failed to build");
        for (u32 i = 0; i < T_COUNT; i++) free(b->tex[i].rgba);
        if (b->p_flame) glDeleteProgram(b->p_flame);
        if (b->p_base) glDeleteProgram(b->p_base);
        if (b->p_mask) glDeleteProgram(b->p_mask);
        free(b);
        return NULL;
    }
    return b;
}

static void ult_flame_step(Backdrop *b, f64 t)
{
    f64 f = fmod(t * 60.0, (f64)b->frames);
    if (f < 0) f += b->frames;
    b->frame = (f32)f;
}

// nn::ui2d's texture SRT matrix (rotation about the centre, then the translation), with the V axis flipped as the game's
// vertex program does: rows (a0 a1 a2), (b0 b1 b2) such that uv = (a . (p, 1), 1 - b . (p, 1)).
static void srt_rows(const TexSrt *s, f32 a[3], f32 bb[3])
{
    f32 r = s->rot * 0.017453292F, c = cosf(r), sn = sinf(r);
    f32 a0 = c * s->s[0], a1 = -sn * s->s[1], b0 = sn * s->s[0], b1 = c * s->s[1];
    a[0] = a0, a[1] = a1, a[2] = -a0 * 0.5F - a1 * 0.5F + 0.5F + s->t[0];
    bb[0] = b0, bb[1] = b1, bb[2] = -b0 * 0.5F - b1 * 0.5F + 0.5F + s->t[1];
}

static void set_rect(GLuint p, const LayerInfo *li)
{
    glUniform4f(glGetUniformLocation(p, "u_rect"), li->x, li->y, li->w, li->h);
    f32 vc[16];
    for (u32 i = 0; i < 4; i++)
        for (u32 j = 0; j < 4; j++) vc[i * 4 + j] = li->vc[i][j] / 255.0F;
    glUniform4fv(glGetUniformLocation(p, "u_vc"), 4, vc);
}

static void mat_colours(const Mat *m, f32 c0[4], f32 c4[4])
{
    for (u32 j = 0; j < 4; j++) c0[j] = (m->white[j] - m->black[j]) / 255.0F, c4[j] = m->black[j] / 255.0F;
}

static void bind_tex(GLuint p, const char *name, s32 unit, GLuint t)
{
    glActiveTexture(GL_TEXTURE0 + (GLenum)unit);
    glBindTexture(GL_TEXTURE_2D, t);
    glUniform1i(glGetUniformLocation(p, name), unit);
}

// The flame program's uniforms at the current frame (both backends).
typedef struct FlameU { f32 m[18][3], ts[9][2], ind[3][4], c0[3][4], c4[3][4], a2; } FlameU;
static void flame_uniforms(const Backdrop *b, FlameU *u)
{
    for (u32 l = 0; l < 3; l++) {
        const LayerInfo *li = &b->layer[L_HD0 + l];
        for (u32 t = 0; t < 3; t++) {
            TexSrt s = li->mat.srt[t];
            const MatAnim *an = &b->anim[l];
            f32 *fld[5] = { &s.t[0], &s.t[1], &s.rot, &s.s[0], &s.s[1] };
            for (u32 c = 0; c < 5; c++)
                if (an->on[t][c]) *fld[c] = curve_at(&an->c[t][c], b->frame);
            srt_rows(&s, u->m[(l * 3 + t) * 2], u->m[(l * 3 + t) * 2 + 1]);
            const Tex *tx = &b->tex[li->tex[t]];
            u->ts[l * 3 + t][0] = 1.0F / (f32)tx->w, u->ts[l * 3 + t][1] = 1.0F / (f32)tx->h;
        }
        // the indirect matrix: 2 x the indirect scale, rotated by the indirect rotation (degrees)
        f32 r = li->mat.ind_rot * 0.017453292F, c = cosf(r), sn = sinf(r), sx = 2.0F * li->mat.ind_s[0], sy = 2.0F * li->mat.ind_s[1];
        u->ind[l][0] = c * sx, u->ind[l][1] = -sn * sy, u->ind[l][2] = sn * sx, u->ind[l][3] = c * sy;
        mat_colours(&li->mat, u->c0[l], u->c4[l]);
    }
    u->a2 = b->layer[L_HD2].alpha * b->layer[L_HD2].vc[0][3] / 255.0F;
}

#ifdef SM_GPU
// A pane quad's vertex uniforms (u_rect, u_view, u_vc) into the blocks.
static void gpu_rect(Gpu2DBlocks *u, const GfxProgram *p, const f32 rect[4], const f32 view[4], const u8 (*vc)[4])
{
    gpu2d_set(u, p, GFX_STAGE_VERTEX, "u_rect", rect, 16);
    gpu2d_set(u, p, GFX_STAGE_FRAGMENT, "u_rect", rect, 16);
    gpu2d_set(u, p, GFX_STAGE_VERTEX, "u_view", view, 16);
    f32 c[16] = { 0 };
    for (u32 i = 0; vc && i < 4; i++)
        for (u32 j = 0; j < 4; j++) c[i * 4 + j] = vc[i][j] / 255.0F;
    gpu2d_set(u, p, GFX_STAGE_VERTEX, "u_vc", c, sizeof c);
}

static void gpu_bind(SDL_GPURenderPass *rp, GfxDevice *dev, const GfxProgram *p, const char *name, SDL_GPUTexture *t, bool repeat)
{
    const int slot = gfx_program_sampler(p, GFX_STAGE_FRAGMENT, name);
    if (slot < 0) return;
    SDL_GPUTextureSamplerBinding sb = { t, gfx_gpu_sampler(dev, true, false, repeat) };
    SDL_BindGPUFragmentSamplers(rp, (Uint32)slot, &sb, 1);
}

// The scissor (GL pixels: origin bottom-left) of a rectangle cut to the target; false when nothing is left.
static bool gpu_cut(f32 x0, f32 y0, f32 x1, f32 y1, u32 tw, u32 th)
{
    const s32 a = (s32)lroundf(fmaxf(x0, 0.0F)), c = (s32)lroundf(fminf(x1, (f32)tw));
    const s32 bb = (s32)lroundf(fmaxf(y0, 0.0F)), d = (s32)lroundf(fminf(y1, (f32)th));
    if (c <= a || d <= bb) return false;
    mesh_scissor(true, a, bb, c - a, d - bb);
    return true;
}

static void gpu_draw(Backdrop *b, s32 x, s32 y, s32 w, s32 h, bool own_mask)
{
    GfxDevice *dev = gfx_gpu_current();
    GfxTarget *tg = NULL;
    u32 tw = 0, th = 0;
    if (!dev || !b->g_flame || !gfx_gpu_pass_active_target(dev, &tg)) return;
    gfx_target_size(tg, &tw, &th);
    if (!tw || !th) return;
    s32 old[4];
    mesh_viewport_get(old);
    mesh_viewport_reset(tw, th);
    // the game's 1920x1080 screen covers the rectangle (centred, the excess cropped), mapped into the whole target
    const f32 k = fmaxf((f32)w / 1920.0F, (f32)h / 1080.0F), cx = (f32)x + (f32)w * 0.5F, cy = (f32)y + (f32)h * 0.5F;
    const f32 view[4] = { 2.0F * k / (f32)tw, 2.0F * k / (f32)th, 2.0F * cx / (f32)tw - 1.0F, 2.0F * cy / (f32)th - 1.0F };
    SDL_GPUGraphicsPipeline *pb = gpu2d_pipeline(dev, b->g_base, &b->g_lay, GFX_PRIM_TRIANGLE_STRIP, G2D_ALPHA);
    SDL_GPUGraphicsPipeline *pf = gpu2d_pipeline(dev, b->g_flame, &b->g_lay, GFX_PRIM_TRIANGLE_STRIP, G2D_ALPHA);
    SDL_GPURenderPass *rp = gfx_gpu_pass(dev);
    SDL_GPUCommandBuffer *cb = gfx_gpu_cmdbuf(dev);
    if (rp && pb && pf && gpu_cut((f32)x, (f32)y, (f32)(x + w), (f32)(y + h), tw, th)) {
        // the dark base
        const LayerInfo *bc = &b->layer[L_COM], *bd = &b->layer[L_DEF];
        Gpu2DBlocks u;
        gpu2d_blocks_init(&u);
        const f32 brect[4] = { bc->x, bc->y, bc->w, bc->h };
        gpu_rect(&u, b->g_base, brect, view, bc->vc);
        f32 c0[2][4], c4[2][4];
        mat_colours(&bc->mat, c0[0], c4[0]);
        mat_colours(&bd->mat, c0[1], c4[1]);
        gpu2d_set(&u, b->g_base, GFX_STAGE_FRAGMENT, "u_c0", c0, sizeof c0);
        gpu2d_set(&u, b->g_base, GFX_STAGE_FRAGMENT, "u_c4", c4, sizeof c4);
        SDL_BindGPUGraphicsPipeline(rp, pb);
        gpu_bind(rp, dev, b->g_base, "u_white", b->g_tex[T_WHITE], false);
        gpu_bind(rp, dev, b->g_base, "u_grunge", b->g_tex[T_GRUNGE], false);
        gpu2d_push(cb, b->g_base, &u);
        SDL_DrawGPUPrimitives(rp, 4, 1, 0, 0);

        // the flame (std140: the vec3 / vec2 arrays at a 16-byte stride)
        FlameU fu;
        flame_uniforms(b, &fu);
        f32 m4[18][4] = { { 0 } }, ts4[9][4] = { { 0 } };
        for (u32 i = 0; i < 18; i++) memcpy(m4[i], fu.m[i], 3 * sizeof(f32));
        for (u32 i = 0; i < 9; i++) memcpy(ts4[i], fu.ts[i], 2 * sizeof(f32));
        gpu2d_blocks_init(&u);
        const LayerInfo *hd = &b->layer[L_HD0];
        const f32 frect[4] = { hd->x, hd->y, hd->w, hd->h };
        gpu_rect(&u, b->g_flame, frect, view, hd->vc);
        gpu2d_set(&u, b->g_flame, GFX_STAGE_FRAGMENT, "u_m", m4, sizeof m4);
        gpu2d_set(&u, b->g_flame, GFX_STAGE_FRAGMENT, "u_ts", ts4, sizeof ts4);
        gpu2d_set(&u, b->g_flame, GFX_STAGE_FRAGMENT, "u_ind", fu.ind, sizeof fu.ind);
        gpu2d_set(&u, b->g_flame, GFX_STAGE_FRAGMENT, "u_c0", fu.c0, sizeof fu.c0);
        gpu2d_set(&u, b->g_flame, GFX_STAGE_FRAGMENT, "u_c4", fu.c4, sizeof fu.c4);
        gpu2d_set(&u, b->g_flame, GFX_STAGE_FRAGMENT, "u_a2", &fu.a2, sizeof fu.a2);
        SDL_BindGPUGraphicsPipeline(rp, pf);
        gpu_bind(rp, dev, b->g_flame, "u_bg13", b->g_tex[T_BG13], true);
        gpu_bind(rp, dev, b->g_flame, "u_bg14", b->g_tex[T_BG14], true);
        gpu_bind(rp, dev, b->g_flame, "u_n00", b->g_tex[T_N00], true);
        gpu_bind(rp, dev, b->g_flame, "u_n01", b->g_tex[T_N01], true);
        gpu_bind(rp, dev, b->g_flame, "u_n03", b->g_tex[T_N03], true);
        gpu2d_push(cb, b->g_flame, &u);
        if (!own_mask) SDL_DrawGPUPrimitives(rp, 4, 1, 0, 0);
        else   // the game's cells: the flame once per cell, cut to it (the GL half's stencil)
            for (u32 c = 0; c < b->ncell; c++) {
                const f32 *e = b->cell[c];
                const f32 x0 = fmaxf(cx + (e[0] - e[2] * 0.5F) * k, (f32)x), x1 = fminf(cx + (e[0] + e[2] * 0.5F) * k, (f32)(x + w));
                const f32 y0 = fmaxf(cy + (e[1] - e[3] * 0.5F) * k, (f32)y), y1 = fminf(cy + (e[1] + e[3] * 0.5F) * k, (f32)(y + h));
                if (gpu_cut(x0, y0, x1, y1, tw, th)) SDL_DrawGPUPrimitives(gfx_gpu_pass(dev), 4, 1, 0, 0);
            }
    }
    mesh_scissor(false, 0, 0, 0, 0);
    mesh_viewport(old[0], old[1], old[2], old[3], false);
}
#endif

static void ult_flame_draw(Backdrop *b, s32 x, s32 y, s32 w, s32 h, u8 mask, bool own_mask)
{
    if (w <= 0 || h <= 0) return;
#ifdef SM_GPU
    if (!b->p_flame) {
        gpu_draw(b, x, y, w, h, own_mask);
        return;
    }
#endif
    GLint vp[4];
    glGetIntegerv(GL_VIEWPORT, vp);
    GLboolean blend = glIsEnabled(GL_BLEND), depth = glIsEnabled(GL_DEPTH_TEST), stencil = glIsEnabled(GL_STENCIL_TEST),
              scissor = glIsEnabled(GL_SCISSOR_TEST), cull = glIsEnabled(GL_CULL_FACE);
    glViewport(x, y, w, h);
    glDisable(GL_BLEND), glDisable(GL_DEPTH_TEST), glDisable(GL_CULL_FACE), glDisable(GL_SCISSOR_TEST);
    glBindVertexArray(b->vao);
    // the game's 1920x1080 screen covers the viewport (centred, the excess cropped)
    f32 k = fmaxf((f32)w / 1920.0F, (f32)h / 1080.0F);
    f32 view[4] = { 2.0F * k / (f32)w, 2.0F * k / (f32)h, 0, 0 };

    // the dark base
    LayerInfo *bc = &b->layer[L_COM], *bd = &b->layer[L_DEF];
    glDisable(GL_STENCIL_TEST);
    glUseProgram(b->p_base);
    glUniform4fv(glGetUniformLocation(b->p_base, "u_view"), 1, view);
    set_rect(b->p_base, bc);
    f32 c0[2][4], c4[2][4];
    mat_colours(&bc->mat, c0[0], c4[0]);
    mat_colours(&bd->mat, c0[1], c4[1]);
    glUniform4fv(glGetUniformLocation(b->p_base, "u_c0"), 2, &c0[0][0]);
    glUniform4fv(glGetUniformLocation(b->p_base, "u_c4"), 2, &c4[0][0]);
    bind_tex(b->p_base, "u_white", 0, b->gtex[T_WHITE]);
    bind_tex(b->p_base, "u_grunge", 1, b->gtex[T_GRUNGE]);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);

    // the mask: the caller's stencil value, or the game's cells written as one
    u8 ref = mask ? mask : 1;
    if (own_mask) {
        LayerInfo *hd = &b->layer[L_HD0];
        f32 sk = k;
        glEnable(GL_SCISSOR_TEST);   // clear the stencil under the flame's rect only
        f32 x0 = (hd->x - hd->w * 0.5F) * sk + (f32)w * 0.5F, y0 = (hd->y - hd->h * 0.5F) * sk + (f32)h * 0.5F;
        glScissor(x + (GLint)floorf(x0), y + (GLint)floorf(y0), (GLsizei)ceilf(hd->w * sk) + 1, (GLsizei)ceilf(hd->h * sk) + 1);
        glStencilMask(0xFF);
        glClearStencil(0);
        glClear(GL_STENCIL_BUFFER_BIT);
        glDisable(GL_SCISSOR_TEST);
        glEnable(GL_STENCIL_TEST);
        glStencilFunc(GL_ALWAYS, ref, 0xFF);
        glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
        glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
        glUseProgram(b->p_mask);
        glUniform4fv(glGetUniformLocation(b->p_mask, "u_view"), 1, view);
        GLint ur = glGetUniformLocation(b->p_mask, "u_rect");
        for (u32 c = 0; c < b->ncell; c++) {
            glUniform4fv(ur, 1, b->cell[c]);
            glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        }
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    }
    if (own_mask || mask) {
        glEnable(GL_STENCIL_TEST);
        glStencilMask(0);
        glStencilFunc(GL_EQUAL, ref, 0xFF);
        glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
    } else {
        glDisable(GL_STENCIL_TEST);
    }

    // the flame
    GLuint p = b->p_flame;
    glUseProgram(p);
    glUniform4fv(glGetUniformLocation(p, "u_view"), 1, view);
    set_rect(p, &b->layer[L_HD0]);
    FlameU fu;
    flame_uniforms(b, &fu);
    glUniform3fv(glGetUniformLocation(p, "u_m"), 18, &fu.m[0][0]);
    glUniform2fv(glGetUniformLocation(p, "u_ts"), 9, &fu.ts[0][0]);
    glUniform4fv(glGetUniformLocation(p, "u_ind"), 3, &fu.ind[0][0]);
    glUniform4fv(glGetUniformLocation(p, "u_c0"), 3, &fu.c0[0][0]);
    glUniform4fv(glGetUniformLocation(p, "u_c4"), 3, &fu.c4[0][0]);
    glUniform1f(glGetUniformLocation(p, "u_a2"), fu.a2);
    bind_tex(p, "u_bg13", 0, b->gtex[T_BG13]);
    bind_tex(p, "u_bg14", 1, b->gtex[T_BG14]);
    bind_tex(p, "u_n00", 2, b->gtex[T_N00]);
    bind_tex(p, "u_n01", 3, b->gtex[T_N01]);
    bind_tex(p, "u_n03", 4, b->gtex[T_N03]);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);

    // restore
    glStencilMask(0xFF);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, 0);
    glBindVertexArray(0);
    glUseProgram(0);
    glViewport(vp[0], vp[1], vp[2], vp[3]);
    if (blend) glEnable(GL_BLEND);
    if (depth) glEnable(GL_DEPTH_TEST);
    if (stencil) glEnable(GL_STENCIL_TEST);
    else glDisable(GL_STENCIL_TEST);
    if (scissor) glEnable(GL_SCISSOR_TEST);
    if (cull) glEnable(GL_CULL_FACE);
}

static void ult_flame_destroy(Backdrop *b)
{
    if (!b) return;
#ifdef SM_GPU
    if (!b->p_flame) {
        gpu_free(b);
        free(b);
        return;
    }
#endif
    glDeleteTextures(T_COUNT, b->gtex);
    glDeleteVertexArrays(1, &b->vao);
    glDeleteProgram(b->p_flame);
    glDeleteProgram(b->p_base);
    glDeleteProgram(b->p_mask);
    free(b);
}

const BackdropDesc backdrop_ult_flame = {
    .id = "ultimate:css_flame",
    .game = MGAME_ULTIMATE,
    .title = "Ultimate character select",
    .create = ult_flame_create,
    .step = ult_flame_step,
    .draw = ult_flame_draw,
    .destroy = ult_flame_destroy,
};
