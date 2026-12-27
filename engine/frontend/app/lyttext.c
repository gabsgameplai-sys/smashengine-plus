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

// The face (data/fonts, OFL): the game's text panes name FOT-RodinNTLGPro-B, which isn't read (claim ult.hud.font).
#define FONT_FILE "Exo2-SemiBold.ttf"
#define NCACHE 48
#define PAD 2

typedef struct Entry {
    char s[32];
    s32 cap2;          // the cap height in half pixels
    s32 edge4;         // the dark edge's width in quarter pixels
    MeshImage *im;
    u32 w, h;
    f32 base;          // the baseline's row from the image's top (pixels)
    f32 left;          // the pen's start from the image's left
    f32 adv;           // the string's advance (pixels)
    u32 used;
} Entry;

static struct {
    bool tried, ok;
    u8 *data;
    stbtt_fontinfo font;
    f32 cap_units;     // the capitals' height in font units ('H')
    Entry e[NCACHE];
    u32 clock;
} L;

static bool font_up(void)
{
    if (L.tried) return L.ok;
    L.tried = true;
    char path[512];
    snprintf(path, sizeof path, "%s/fonts/%s", sm_data_dir(), FONT_FILE);
    FILE *f = fopen(path, "rb");
    if (!f) {
        SDL_Log("lyttext: no %s", path);
        return false;
    }
    fseek(f, 0, SEEK_END);
    const long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    L.data = n > 0 ? malloc((size_t)n) : NULL;
    const bool rd = L.data && fread(L.data, 1, (size_t)n, f) == (size_t)n;
    fclose(f);
    if (!rd || !stbtt_InitFont(&L.font, L.data, stbtt_GetFontOffsetForIndex(L.data, 0))) {
        free(L.data), L.data = NULL;
        return false;
    }
    int x0, y0, x1, y1;
    L.cap_units = stbtt_GetCodepointBox(&L.font, 'H', &x0, &y0, &x1, &y1) && y1 > 0 ? (f32)y1 : 700.0F;
    L.ok = true;
    return true;
}

// The string's picture at cap height cap2 / 2 pixels: white, its coverage in alpha.
static Entry *entry_get(const char *s, s32 cap2, s32 edge4)
{
    L.clock++;
    Entry *old = &L.e[0];
    for (u32 i = 0; i < NCACHE; i++) {
        Entry *e = &L.e[i];
        if (e->im && e->cap2 == cap2 && e->edge4 == edge4 && !strcmp(e->s, s)) {
            e->used = L.clock;
            return e;
        }
        if (!e->im || e->used < old->used) old = e;
    }
    Entry *e = old;
    if (e->im) mesh_image_destroy(e->im);
    memset(e, 0, sizeof *e);
    const f32 sc = (f32)cap2 * 0.5F / L.cap_units;
    int asc, desc, gap;
    stbtt_GetFontVMetrics(&L.font, &asc, &desc, &gap);
    const u32 n = (u32)strlen(s);
    f32 pen = 0.0F;
    for (u32 i = 0; i < n; i++) {
        int adv, lsb;
        stbtt_GetCodepointHMetrics(&L.font, (u8)s[i], &adv, &lsb);
        pen += (f32)adv * sc;
        if (i + 1 < n) pen += (f32)stbtt_GetCodepointKernAdvance(&L.font, (u8)s[i], (u8)s[i + 1]) * sc;
    }
    const f32 edge = (f32)edge4 * 0.25F;
    const u32 pad = PAD + (u32)ceilf(edge);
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
        stbtt_GetCodepointHMetrics(&L.font, cp, &adv, &lsb);
        const f32 fx = pen - floorf(pen);
        stbtt_GetCodepointBitmapBoxSubpixel(&L.font, cp, sc, sc, fx, 0.0F, &x0, &y0, &x1, &y1);
        const int gw = x1 - x0, gh = y1 - y0, ox = (int)floorf(pen) + x0, oy = (int)floorf(base) + y0;
        if (gw > 0 && gh > 0 && ox >= 0 && oy >= 0 && ox + gw <= (int)w && oy + gh <= (int)h) {
            u8 *g = calloc((size_t)gw * gh, 1);
            if (g) {
                stbtt_MakeCodepointBitmapSubpixel(&L.font, g, gw, gh, gw, sc, sc, fx, 0.0F, cp);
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
        if (i + 1 < n) pen += (f32)stbtt_GetCodepointKernAdvance(&L.font, cp, (u8)s[i + 1]) * sc;
    }
    // the dark edge: the coverage grown by `edge` pixels (a disc, its rim antialiased), black under the white glyphs
    const s32 er = (s32)ceilf(edge);
    for (u32 y = 0; y < h; y++)
        for (u32 x = 0; x < w; x++) {
            const f32 c = (f32)cov[(size_t)y * w + x] / 255.0F;
            f32 b = c;
            for (s32 dy = -er; dy <= er && edge > 0.0F; dy++)
                for (s32 dx = -er; dx <= er; dx++) {
                    const s32 xx = (s32)x + dx, yy = (s32)y + dy;
                    if (xx < 0 || yy < 0 || xx >= (s32)w || yy >= (s32)h) continue;
                    const f32 d = sqrtf((f32)(dx * dx + dy * dy)), k = edge + 0.5F - d;
                    if (k <= 0.0F) continue;
                    const f32 v = (f32)cov[(size_t)yy * w + (size_t)xx] / 255.0F * (k > 1.0F ? 1.0F : k);
                    if (v > b) b = v;
                }
            const f32 a = c + b * (1.0F - c);   // the white over the edge
            u8 *o = &rgba[((size_t)y * w + x) * 4];
            const u8 wv = (u8)(a > 0.0F ? 255.0F * c / a + 0.5F : 0.0F);
            o[0] = o[1] = o[2] = wv, o[3] = (u8)(255.0F * a + 0.5F);
        }
    free(cov);
    const RmImage im = { (u16)w, (u16)h, rgba };
    e->im = mesh_image_upload(&im, true, false);
    free(rgba);
    if (!e->im) return NULL;
    snprintf(e->s, sizeof e->s, "%s", s);
    e->cap2 = cap2, e->edge4 = edge4, e->w = w, e->h = h, e->base = base, e->left = (f32)pad, e->adv = pen - (f32)pad, e->used = L.clock;
    return e;
}

void lyttext_draw(const char *s, f32 x, f32 y, f32 cap, f32 line, f32 edge, u8 pos, const f32 rgba[4], s32 vw, s32 vh)
{
    if (!s || !*s || cap < 1.0F || vw <= 0 || vh <= 0 || rgba[3] <= 0.0F || !font_up()) return;
    s32 cap2 = (s32)(cap * 2.0F + 0.5F), edge4 = (s32)(edge * 4.0F + 0.5F);
    if (cap2 > 400) cap2 = 400;
    if (edge4 > 32) edge4 = 32;
    const Entry *e = entry_get(s, cap2, edge4);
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
    free(L.data);
    memset(&L, 0, sizeof L);
}
