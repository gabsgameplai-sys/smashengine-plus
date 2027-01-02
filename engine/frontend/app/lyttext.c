// lyttext.c — see lyttext.h.
#include "lyttext.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL_log.h>

#include "mesh.h"
#include "sm_path.h"

// stb_truetype's declarations; the implementation is css/text.c's.
#if defined(__clang__) || defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#endif
#include "css/stb_truetype.h"
#if defined(__clang__) || defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

// The faces (data/fonts, OFL; LytFace): the game's text panes name FOT-RodinNTLGPro-B, which isn't read (claim ult.hud.font).
static const char *const kFontFile[LYT_NFACES] = { "Exo2-SemiBold.ttf", "Exo2-Bold.ttf" };
#define NCACHE 48
#define PAD 2

typedef struct Entry {
    char s[32];
    s32 cap2;          // the cap height in half pixels
    s32 edge4;         // the dark edge's width in quarter pixels
    s32 bold4;         // the glyphs grown by this many quarter pixels
    u8 face, shade;    // the face; the edge's grey (0 black .. 255)
    MeshImage *im;
    u32 w, h;
    f32 base;          // the baseline's row from the image's top (pixels)
    f32 left;          // the pen's start from the image's left
    f32 adv;           // the string's advance (pixels)
    u32 used;
} Entry;

typedef struct Face {
    bool tried, ok;
    u8 *data;
    stbtt_fontinfo font;
    f32 cap_units;     // the capitals' height in font units ('H')
} Face;

static struct {
    Face f[LYT_NFACES];
    Entry e[NCACHE];
    u32 clock;
} L;

static bool font_up(Face *F, u8 face)
{
    if (F->tried) return F->ok;
    F->tried = true;
    char path[512];
    snprintf(path, sizeof path, "%s/fonts/%s", sm_data_dir(), kFontFile[face]);
    FILE *f = fopen(path, "rb");
    if (!f) {
        SDL_Log("lyttext: no %s", path);
        return false;
    }
    fseek(f, 0, SEEK_END);
    const long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    F->data = n > 0 ? malloc((size_t)n) : NULL;
    const bool rd = F->data && fread(F->data, 1, (size_t)n, f) == (size_t)n;
    fclose(f);
    if (!rd || !stbtt_InitFont(&F->font, F->data, stbtt_GetFontOffsetForIndex(F->data, 0))) {
        free(F->data), F->data = NULL;
        return false;
    }
    int x0, y0, x1, y1;
    F->cap_units = stbtt_GetCodepointBox(&F->font, 'H', &x0, &y0, &x1, &y1) && y1 > 0 ? (f32)y1 : 700.0F;
    F->ok = true;
    return true;
}

// The coverage `src` grown by `r` pixels into `dst` (a disc, its rim antialiased).
static void grow(const u8 *src, u8 *dst, u32 w, u32 h, f32 r)
{
    const s32 er = (s32)ceilf(r);
    for (u32 y = 0; y < h; y++)
        for (u32 x = 0; x < w; x++) {
            f32 b = (f32)src[(size_t)y * w + x] / 255.0F;
            for (s32 dy = -er; dy <= er; dy++)
                for (s32 dx = -er; dx <= er; dx++) {
                    const s32 xx = (s32)x + dx, yy = (s32)y + dy;
                    if (xx < 0 || yy < 0 || xx >= (s32)w || yy >= (s32)h) continue;
                    const f32 d = sqrtf((f32)(dx * dx + dy * dy)), k = r + 0.5F - d;
                    if (k <= 0.0F) continue;
                    const f32 v = (f32)src[(size_t)yy * w + (size_t)xx] / 255.0F * (k > 1.0F ? 1.0F : k);
                    if (v > b) b = v;
                }
            dst[(size_t)y * w + x] = (u8)(255.0F * b + 0.5F);
        }
}

// The string's picture at cap height cap2 / 2 pixels: white, its coverage in alpha.
static Entry *entry_get(const char *s, s32 cap2, s32 edge4, s32 bold4, u8 face, u8 shade)
{
    Face *F = &L.f[face];
    L.clock++;
    Entry *old = &L.e[0];
    for (u32 i = 0; i < NCACHE; i++) {
        Entry *e = &L.e[i];
        if (e->im && e->cap2 == cap2 && e->edge4 == edge4 && e->bold4 == bold4 && e->face == face && e->shade == shade && !strcmp(e->s, s)) {
            e->used = L.clock;
            return e;
        }
        if (!e->im || e->used < old->used) old = e;
    }
    Entry *e = old;
    if (e->im) mesh_image_destroy(e->im);
    memset(e, 0, sizeof *e);
    const f32 sc = (f32)cap2 * 0.5F / F->cap_units;
    int asc, desc, gap;
    stbtt_GetFontVMetrics(&F->font, &asc, &desc, &gap);
    const u32 n = (u32)strlen(s);
    f32 pen = 0.0F;
    for (u32 i = 0; i < n; i++) {
        int adv, lsb;
        stbtt_GetCodepointHMetrics(&F->font, (u8)s[i], &adv, &lsb);
        pen += (f32)adv * sc;
        if (i + 1 < n) pen += (f32)stbtt_GetCodepointKernAdvance(&F->font, (u8)s[i], (u8)s[i + 1]) * sc;
    }
    const f32 edge = (f32)edge4 * 0.25F, bold = (f32)bold4 * 0.25F;
    const u32 pad = PAD + (u32)ceilf(edge + bold);
    const u32 w = (u32)ceilf(pen) + 2 * pad, h = (u32)ceilf((f32)(asc - desc) * sc) + 2 * pad;
    if (w > 2048 || h > 512) return NULL;
    u8 *cov = calloc((size_t)w * h, 1), *rgba = malloc((size_t)w * h * 4);
    if (!cov || !rgba) {
        free(cov), free(rgba);
        return NULL;
    }
    const f32 base = (f32)pad + (f32)asc * sc;
    pen = (f32)pad;
    for (u32 i = 0; i < n; i++) {
        const int cp = (u8)s[i];
        int adv, lsb, x0, y0, x1, y1;
        stbtt_GetCodepointHMetrics(&F->font, cp, &adv, &lsb);
        const f32 fx = pen - floorf(pen);
        stbtt_GetCodepointBitmapBoxSubpixel(&F->font, cp, sc, sc, fx, 0.0F, &x0, &y0, &x1, &y1);
        const int gw = x1 - x0, gh = y1 - y0, ox = (int)floorf(pen) + x0, oy = (int)floorf(base) + y0;
        if (gw > 0 && gh > 0 && ox >= 0 && oy >= 0 && ox + gw <= (int)w && oy + gh <= (int)h) {
            u8 *g = calloc((size_t)gw * gh, 1);
            if (g) {
                stbtt_MakeCodepointBitmapSubpixel(&F->font, g, gw, gh, gw, sc, sc, fx, 0.0F, cp);
                for (int y = 0; y < gh; y++)
                    for (int x = 0; x < gw; x++) {
                        u8 *d = &cov[(size_t)(oy + y) * w + (size_t)(ox + x)];
                        const u32 v = (u32)*d + g[y * gw + x];
                        *d = (u8)(v > 255u ? 255u : v);
                    }
                free(g);
            }
        }
        pen += (f32)adv * sc;
        if (i + 1 < n) pen += (f32)stbtt_GetCodepointKernAdvance(&F->font, cp, (u8)s[i + 1]) * sc;
    }
    // a bolder face: the coverage grown by `bold` pixels (as the edge below), the glyphs' own white
    if (bold > 0.0F) {
        u8 *g = malloc((size_t)w * h);
        if (g) {
            grow(cov, g, w, h, bold);
            free(cov);
            cov = g;
        }
    }
    // the dark edge: the coverage grown by `edge` pixels (a disc, its rim antialiased), black (or the shade's grey, which the draw's colour then
    // tints) under the white glyphs
    u8 *eg = edge > 0.0F ? malloc((size_t)w * h) : NULL;
    if (eg) grow(cov, eg, w, h, edge);
    const f32 sh = (f32)shade / 255.0F;
    for (u32 y = 0; y < h; y++)
        for (u32 x = 0; x < w; x++) {
            const f32 c = (f32)cov[(size_t)y * w + x] / 255.0F;
            const f32 b = eg ? (f32)eg[(size_t)y * w + x] / 255.0F : c;
            const f32 a = c + b * (1.0F - c);   // the white over the edge
            u8 *o = &rgba[((size_t)y * w + x) * 4];
            const f32 wv = a > 0.0F ? (c + sh * b * (1.0F - c)) / a : 0.0F;
            o[0] = o[1] = o[2] = (u8)(255.0F * wv + 0.5F), o[3] = (u8)(255.0F * a + 0.5F);
        }
    free(eg);
    free(cov);
    const RmImage im = { (u16)w, (u16)h, rgba };
    e->im = mesh_image_upload(&im, true, false);
    free(rgba);
    if (!e->im) return NULL;
    snprintf(e->s, sizeof e->s, "%s", s);
    e->cap2 = cap2, e->edge4 = edge4, e->bold4 = bold4, e->face = face, e->shade = shade, e->w = w, e->h = h, e->base = base, e->left = (f32)pad, e->adv = pen - (f32)pad, e->used = L.clock;
    return e;
}

void lyttext_draw(const char *s, f32 x, f32 y, f32 cap, f32 line, f32 edge, u8 pos, const f32 rgba[4], s32 vw, s32 vh)
{
    static const LytStyle plain = { LYT_FACE_SEMIBOLD, 0.0F, 0.0F };
    lyttext_draw_style(s, x, y, cap, line, edge, &plain, pos, rgba, vw, vh);
}

void lyttext_draw_style(const char *s, f32 x, f32 y, f32 cap, f32 line, f32 edge, const LytStyle *st, u8 pos, const f32 rgba[4], s32 vw, s32 vh)
{
    const u8 face = st && st->face < LYT_NFACES ? st->face : LYT_FACE_SEMIBOLD;
    if (!s || !*s || cap < 1.0F || vw <= 0 || vh <= 0 || rgba[3] <= 0.0F || !font_up(&L.f[face], face)) return;
    s32 cap2 = (s32)(cap * 2.0F + 0.5F), edge4 = (s32)(edge * 4.0F + 0.5F), bold4 = st ? (s32)(st->bold * 4.0F + 0.5F) : 0;
    if (cap2 > 400) cap2 = 400;
    if (edge4 > 32) edge4 = 32;
    if (bold4 < 0) bold4 = 0;
    if (bold4 > 16) bold4 = 16;
    const f32 shf = st ? st->shade : 0.0F;
    const u8 shade = (u8)(255.0F * (shf < 0.0F ? 0.0F : shf > 1.0F ? 1.0F : shf) + 0.5F);
    const Entry *e = entry_get(s, cap2, edge4, bold4, face, shade);
    if (!e) return;
    const f32 c = (f32)cap2 * 0.5F;
    // the pen's start: the anchor at the text's left / centre / right; the baseline: the capitals centred on the anchor, or
    // their top / the line's descent at the box's top / bottom (the line `line` pixels tall, the capitals in its middle)
    const u32 px = pos & 3, py = (pos >> 2) & 3;
    const f32 pen = px == 1 ? x : px == 2 ? x - e->adv : x - 0.5F * e->adv;
    const f32 half = 0.5F * (line > c ? line - c : 0.0F);
    const f32 base = py == 1 ? y - half - c : py == 2 ? y + half : y - 0.5F * c;   // (y up)
    const f32 x0 = pen - e->left, y1 = base + e->base, x1 = x0 + (f32)e->w, y0 = y1 - (f32)e->h;
    const f32 clip[4] = { x0 / (f32)vw * 2.0F - 1.0F, y0 / (f32)vh * 2.0F - 1.0F, x1 / (f32)vw * 2.0F - 1.0F, y1 / (f32)vh * 2.0F - 1.0F };
    const f32 uv[4] = { 0.0F, 1.0F, 1.0F, 0.0F };
    mesh_image_draw(e->im, clip, uv, rgba);
}

void lyttext_shutdown(void)
{
    for (u32 i = 0; i < NCACHE; i++)
        if (L.e[i].im) mesh_image_destroy(L.e[i].im);
    for (u32 i = 0; i < LYT_NFACES; i++) free(L.f[i].data);
    memset(&L, 0, sizeof L);
}
