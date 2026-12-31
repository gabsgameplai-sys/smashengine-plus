// sm4sh_miiverse.c — see sm4sh_miiverse.h. Render-side (presentation): libm allowed, nothing here reaches the sim.
#include "sm4sh_miiverse.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#if defined(__clang__) || defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#pragma GCC diagnostic ignored "-Wcast-qual"
#pragma GCC diagnostic ignored "-Wshadow"
#pragma GCC diagnostic ignored "-Wdouble-promotion"
#pragma GCC diagnostic ignored "-Wconversion"
#endif
#include "../../frontend/app/css/stb_truetype.h"
#if defined(__clang__) || defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

// The template card (stc_messageboard_set, stc_frame_set; claim sm4sh.stage.miiverse-card), in model units.
#define BOARD_W 25.6F    // half width
#define BOARD_H 9.6F     // half height
#define RIM 1.2F
#define SHADOW 1.6F      // the shadow's soft edge beyond the rim
#define CARD_SCALE 1.25F
// Our card texture: 8:3 like the board (a Miiverse memo is 320 x 120).
#define TEX_W 384
#define TEX_H 144

// The slots (claim sm4sh.stage.miiverse-slots: Miiverse_stdat.bin's ten (x, y) pairs; tier 4 reading of unlabelled
// params) and the two depths behind the stage (-100, -140).
static const f32 kSlot[SM4SH_MIIVERSE_SLOTS][2] = {
    { -115, 45 }, { -78, 78 }, { -43, 40 }, { 30, 40 }, { 73, 77 }, { -75, 8 }, { 0, 5 }, { 75, 7 }, { 110, 45 }, { -3, 75 },
};

static const char *const kBuiltin[] = {
    "Miiverse | The posts are gone, but the stage still has room for yours.",
    "Smashboards | Who else is playing on Omega forms tonight?",
};

typedef struct Post { char nick[40]; char msg[200]; } Post;

static void trim(char *s)
{
    size_t n = strlen(s);
    while (n && (s[n - 1] == '\n' || s[n - 1] == '\r' || s[n - 1] == ' ' || s[n - 1] == '\t')) s[--n] = 0;
    size_t i = 0;
    while (s[i] == ' ' || s[i] == '\t') i++;
    if (i) memmove(s, s + i, strlen(s + i) + 1);
}

static u32 hash32(u32 x)
{
    x ^= x >> 16, x *= 0x7FEB352Du, x ^= x >> 15, x *= 0x846CA68Bu, x ^= x >> 16;
    return x;
}

// "{name}" -> a player of the match (the post's index picks which).
static void expand(const char *in, char *out, size_t n, const char *const names[SM4SH_MIIVERSE_PLAYERS], u32 pick)
{
    const char *have[SM4SH_MIIVERSE_PLAYERS];
    u32 nh = 0;
    for (u32 i = 0; i < SM4SH_MIIVERSE_PLAYERS; i++)
        if (names && names[i] && names[i][0]) have[nh++] = names[i];
    size_t k = 0;
    for (const char *p = in; *p && k + 1 < n;) {
        if (!strncmp(p, "{name}", 6)) {
            const char *nm = nh ? have[pick % nh] : "everyone";
            for (const char *q = nm; *q && k + 1 < n; q++) out[k++] = *q;
            p += 6;
            continue;
        }
        out[k++] = *p++;
    }
    out[k] = 0;
}

static u32 read_posts(const char *path, Post *posts, u32 cap, const char *const names[SM4SH_MIIVERSE_PLAYERS])
{
    u32 n = 0;
    FILE *f = path ? fopen(path, "r") : NULL;
    char line[512];
    for (u32 b = 0; !f && b < sizeof kBuiltin / sizeof *kBuiltin && n < cap; b++) {
        snprintf(line, sizeof line, "%s", kBuiltin[b]);
        char *bar = strchr(line, '|');
        *bar = 0;
        snprintf(posts[n].nick, sizeof posts[n].nick, "%s", line);
        snprintf(posts[n].msg, sizeof posts[n].msg, "%s", bar + 1);
        trim(posts[n].nick), trim(posts[n].msg);
        n++;
    }
    while (f && n < cap && fgets(line, sizeof line, f)) {
        trim(line);
        if (!line[0] || line[0] == '#') continue;
        char *bar = strchr(line, '|');
        Post *p = &posts[n];
        if (bar) {
            *bar = 0;
            snprintf(p->nick, sizeof p->nick, "%s", line);
            expand(bar + 1, p->msg, sizeof p->msg, names, n);
        } else {
            snprintf(p->nick, sizeof p->nick, "Miiverse");
            expand(line, p->msg, sizeof p->msg, names, n);
        }
        trim(p->nick), trim(p->msg);
        if (p->msg[0]) n++;
    }
    if (f) fclose(f);
    return n;
}

// --- the card texture --------------------------------------------------------------------------------

typedef struct Font { bool ok; stbtt_fontinfo fi; u8 *data; } Font;

static void blend_px(u8 *px, const u8 c[3], u32 a)
{
    for (int i = 0; i < 3; i++) px[i] = (u8)((px[i] * (255 - a) + c[i] * a + 127) / 255);
}

static f32 text_w(const Font *ft, const char *s, f32 scale)
{
    f32 w = 0;
    for (const char *p = s; *p; p++) {
        int adv, lsb;
        stbtt_GetCodepointHMetrics(&ft->fi, (u8)*p, &adv, &lsb);
        w += (f32)adv * scale;
        if (p[1]) w += scale * (f32)stbtt_GetCodepointKernAdvance(&ft->fi, (u8)p[0], (u8)p[1]);
    }
    return w;
}

// Draw `s` with its baseline at (x, y), height px, colour c.
static void text(u8 *img, const Font *ft, const char *s, f32 x, f32 y, f32 px, const u8 c[3])
{
    if (!ft->ok) return;
    f32 scale = stbtt_ScaleForPixelHeight(&ft->fi, px);
    u8 glyph[96 * 96];
    for (const char *p = s; *p; p++) {
        int adv, lsb, x0, y0, x1, y1;
        stbtt_GetCodepointHMetrics(&ft->fi, (u8)*p, &adv, &lsb);
        stbtt_GetCodepointBitmapBox(&ft->fi, (u8)*p, scale, scale, &x0, &y0, &x1, &y1);
        int gw = x1 - x0, gh = y1 - y0;
        if (gw > 0 && gh > 0 && gw <= 96 && gh <= 96) {
            stbtt_MakeCodepointBitmap(&ft->fi, glyph, gw, gh, gw, scale, scale, (u8)*p);
            for (int j = 0; j < gh; j++)
                for (int i = 0; i < gw; i++) {
                    int tx = (int)(x + 0.5F) + x0 + i, ty = (int)(y + 0.5F) + y0 + j;
                    if (tx < 0 || ty < 0 || tx >= TEX_W || ty >= TEX_H) continue;
                    u32 a = glyph[j * gw + i];
                    if (a) blend_px(img + 4 * (ty * TEX_W + tx), c, a);
                }
        }
        x += (f32)adv * scale;
        if (p[1]) x += scale * (f32)stbtt_GetCodepointKernAdvance(&ft->fi, (u8)p[0], (u8)p[1]);
    }
}

static void disc(u8 *img, f32 cx, f32 cy, f32 r, const u8 c[3])
{
    for (int y = (int)(cy - r - 1); y <= (int)(cy + r + 1); y++)
        for (int x = (int)(cx - r - 1); x <= (int)(cx + r + 1); x++) {
            if (x < 0 || y < 0 || x >= TEX_W || y >= TEX_H) continue;
            f32 dx = (f32)x + 0.5F - cx, dy = (f32)y + 0.5F - cy;
            f32 d = sqrtf(dx * dx + dy * dy) - r;
            f32 a = d <= -0.5F ? 1.0F : d >= 0.5F ? 0.0F : 0.5F - d;
            if (a > 0) blend_px(img + 4 * (y * TEX_W + x), c, (u32)(a * 255.0F));
        }
}

// Word-wrap `msg` into at most `max` lines of width w; the last one ends in "..." if it doesn't fit.
static u32 wrap(const Font *ft, const char *msg, f32 scale, f32 w, char lines[][200], u32 max)
{
    u32 n = 0;
    const char *p = msg;
    while (*p && n < max) {
        while (*p == ' ') p++;
        char cur[200] = "";
        const char *best = p;
        for (const char *q = p;; q++) {
            if (*q == ' ' || !*q) {
                char t[200];
                size_t l = (size_t)(q - p) < sizeof t - 1 ? (size_t)(q - p) : sizeof t - 1;
                memcpy(t, p, l), t[l] = 0;
                if (text_w(ft, t, scale) > w && cur[0]) break;
                memcpy(cur, t, l + 1);
                best = q;
                if (!*q) break;
            }
        }
        if (!cur[0]) { // one word longer than the line: cut it
            size_t l = 0;
            while (p[l] && p[l] != ' ' && l < sizeof cur - 1) {
                char t[200];
                memcpy(t, p, l + 1), t[l + 1] = 0;
                if (text_w(ft, t, scale) > w) break;
                l++;
            }
            if (!l) l = 1;
            memcpy(cur, p, l), cur[l] = 0;
            best = p + l;
        }
        snprintf(lines[n++], 200, "%s", cur);
        p = best;
    }
    while (*p == ' ') p++;
    if (*p && n) {   // more text than lines: an ellipsis
        char *last = lines[n - 1];
        size_t l = strlen(last);
        while (l && text_w(ft, last, scale) + text_w(ft, "...", scale) > w) last[--l] = 0;
        snprintf(last + l, 200 - l, "...");
    }
    return n;
}

static u8 *card_texture(const Font *ft, const Post *p, u32 seed)
{
    u8 *img = malloc(TEX_W * TEX_H * 4);
    for (u32 i = 0; i < TEX_W * TEX_H; i++) img[4 * i] = img[4 * i + 1] = img[4 * i + 2] = img[4 * i + 3] = 255;
    // a Mii-icon stand-in: a soft-coloured face with two eyes, from the nickname
    static const u8 kFace[6][3] = { { 255, 214, 170 }, { 250, 200, 160 }, { 236, 188, 150 }, { 210, 160, 120 }, { 255, 224, 190 }, { 190, 140, 100 } };
    static const u8 kShirt[6][3] = { { 90, 180, 250 }, { 250, 110, 110 }, { 110, 200, 120 }, { 250, 190, 60 }, { 170, 120, 230 }, { 80, 200, 210 } };
    u32 h = seed;
    for (const char *c = p->nick; *c; c++) h = h * 31u + (u8)*c;
    h = hash32(h);
    const u8 bg[3] = { 236, 236, 236 }, eye[3] = { 60, 50, 50 };
    disc(img, 34, 34, 24, bg);
    disc(img, 34, 54, 16, kShirt[h % 6]);
    disc(img, 34, 30, 14, kFace[(h >> 8) % 6]);
    disc(img, 29, 29, 2.2F, eye);
    disc(img, 39, 29, 2.2F, eye);
    const u8 grey[3] = { 128, 128, 128 }, dark[3] = { 64, 64, 64 }, line[3] = { 222, 222, 222 };
    text(img, ft, p->nick, 68, 40, 26, grey);
    for (int x = 12; x < TEX_W - 12; x++) blend_px(img + 4 * (66 * TEX_W + x), line, 255);
    if (ft->ok) {
        f32 px = 30, scale = stbtt_ScaleForPixelHeight(&ft->fi, px);
        char lines[2][200];
        u32 n = wrap(ft, p->msg, scale, (f32)TEX_W - 32.0F, lines, 2);
        for (u32 i = 0; i < n; i++) text(img, ft, lines[i], 16, 96.0F + 32.0F * (f32)i, px, dark);
    }
    return img;
}

// --- the geometry --------------------------------------------------------------------------------------

static RmDraw *card_draw(RmModel *rm, s32 tex)
{
    RmDraw *d = rm_push_draw(rm);
    memset(d, 0, sizeof *d);
    for (int k = 0; k < RM_MAPS; k++) d->tex[k] = -1, d->texmtx[k][0] = d->texmtx[k][4] = 1.0F;
    d->tex[0] = tex;
    d->wrap[0][0] = d->wrap[0][1] = RM_WRAP_CLAMP;
    d->flags = RM_STAGED | RM_ZTEST | RM_BLEND;
    d->layer = 1;
    d->chan = RM_CHAN_VTX;
    d->nstages = 1;
    RmStage *st = &d->stage[0];
    st->map = 0;
    st->cin[0] = RM_IN_ZERO, st->cin[1] = RM_IN_TEXC, st->cin[2] = RM_IN_RAS0C, st->cin[3] = RM_IN_ZERO;   // tex x vertex colour
    st->ain[0] = RM_IN_ZERO, st->ain[1] = RM_IN_TEXA, st->ain[2] = RM_IN_RAS0A, st->ain[3] = RM_IN_ZERO;
    st->cclamp = st->aclamp = 1;
    d->first = rm->nv;
    return d;
}

static void vtx(RmVertex *v, f32 x, f32 y, f32 z, f32 u, f32 t, u8 c, u8 a)
{
    memset(v, 0, sizeof *v);
    v->pos[0] = x, v->pos[1] = y, v->pos[2] = z;
    v->uv0[0] = u, v->uv0[1] = t;
    v->color[0] = v->color[1] = v->color[2] = c, v->color[3] = a;
    v->nrm[2] = 127;
}

// A quad (two triangles) from four corners, each with its own colour and alpha.
static void quad(RmModel *rm, RmDraw *d, const f32 p[4][2], f32 z, const u8 c[4], const u8 a[4], const f32 uv[4][2])
{
    static const int k[6] = { 0, 1, 2, 0, 2, 3 };
    RmVertex *v = rm_push_verts(rm, 6);
    for (int i = 0; i < 6; i++) vtx(&v[i], p[k[i]][0], p[k[i]][1], z, uv ? uv[k[i]][0] : 0.5F, uv ? uv[k[i]][1] : 0.5F, c[k[i]], a[k[i]]);
    d->count += 6;
}

// A ring between an inner and an outer rectangle (half sizes), colour and alpha at each edge.
static void ring(RmModel *rm, RmDraw *d, f32 ox, f32 oy, f32 iw, f32 ih, f32 ow, f32 oh, f32 z, u8 ci, u8 ai, u8 co, u8 ao)
{
    const f32 in[4][2] = { { -iw, -ih }, { iw, -ih }, { iw, ih }, { -iw, ih } }, out[4][2] = { { -ow, -oh }, { ow, -oh }, { ow, oh }, { -ow, oh } };
    for (int e = 0; e < 4; e++) {
        int n = (e + 1) & 3;
        const f32 p[4][2] = { { ox + in[e][0], oy + in[e][1] }, { ox + out[e][0], oy + out[e][1] }, { ox + out[n][0], oy + out[n][1] },
                              { ox + in[n][0], oy + in[n][1] } };
        const u8 c[4] = { ci, co, co, ci }, a[4] = { ai, ao, ao, ai };
        quad(rm, d, p, z, c, a, NULL);
    }
}

bool sm4sh_miiverse_build(Sm4shMiiverse *mv, const char *posts_path, const char *font_path,
                          const char *const names[SM4SH_MIIVERSE_PLAYERS], const u32 colors[SM4SH_MIIVERSE_PLAYERS], char *err, size_t errlen)
{
    (void)colors;
    memset(mv, 0, sizeof *mv);
    rm_init(&mv->rm);
    Post *posts = calloc(SM4SH_MIIVERSE_MAX_POSTS, sizeof *posts);
    u32 n = read_posts(posts_path, posts, SM4SH_MIIVERSE_MAX_POSTS, names);
    if (!n) n = read_posts(NULL, posts, SM4SH_MIIVERSE_MAX_POSTS, names);
    Font ft = { false };
    FILE *f = font_path ? fopen(font_path, "rb") : NULL;
    if (f) {
        fseek(f, 0, SEEK_END);
        long sz = ftell(f);
        fseek(f, 0, SEEK_SET);
        ft.data = sz > 0 ? malloc((size_t)sz) : NULL;
        if (ft.data && fread(ft.data, 1, (size_t)sz, f) == (size_t)sz)
            ft.ok = stbtt_InitFont(&ft.fi, ft.data, stbtt_GetFontOffsetForIndex(ft.data, 0)) != 0;
        fclose(f);
    }
    if (!ft.ok) fprintf(stderr, "miiverse: font %s unreadable; the cards have no text\n", font_path ? font_path : "(none)");
    u8 *white = malloc(4);
    memset(white, 255, 4);
    s32 tw = rm_add_texture(&mv->rm, 0x4D56574Bu, 1, 1, white);
    for (u32 i = 0; i < n; i++) {
        s32 tex = rm_add_texture(&mv->rm, 0x4D560000u + i, TEX_W, TEX_H, card_texture(&ft, &posts[i], i));
        u32 part = rm_part_begin(&mv->rm);
        // the frame: the soft shadow behind (down and left, alpha 0x2c fading out), then the light-grey rim
        RmDraw *d = card_draw(&mv->rm, tw);
        const f32 sx = -0.4F, sy = -0.5F, rw = BOARD_W + RIM, rh = BOARD_H + RIM;
        const f32 inner[4][2] = { { sx - rw, sy - rh }, { sx + rw, sy - rh }, { sx + rw, sy + rh }, { sx - rw, sy + rh } };
        const u8 c0[4] = { 0, 0, 0, 0 }, a0[4] = { 0x2C, 0x2C, 0x2C, 0x2C };
        quad(&mv->rm, d, inner, -0.1F, c0, a0, NULL);
        ring(&mv->rm, d, sx, sy, rw, rh, rw + SHADOW, rh + SHADOW, -0.1F, 0, 0x2C, 0, 0);
        ring(&mv->rm, d, 0, 0, BOARD_W, BOARD_H, rw, rh, 0.0F, 204, 255, 204, 255);
        // the board with the post (uv (0, 0) at the top left, as the template's)
        d = card_draw(&mv->rm, tex);
        const f32 b[4][2] = { { -BOARD_W, -BOARD_H }, { BOARD_W, -BOARD_H }, { BOARD_W, BOARD_H }, { -BOARD_W, BOARD_H } };
        const f32 uv[4][2] = { { 0, 1 }, { 1, 1 }, { 1, 0 }, { 0, 0 } };
        const u8 cw[4] = { 255, 255, 255, 255 }, aw[4] = { 255, 255, 255, 255 };
        quad(&mv->rm, d, b, 0.0F, cw, aw, uv);
        rm_part_end(&mv->rm, part);
    }
    mv->nposts = n;
    free(ft.data);
    free(posts);
    if (!n) {
        snprintf(err, errlen, "no posts");
        sm4sh_miiverse_free(mv);
        return false;
    }
    return true;
}

void sm4sh_miiverse_free(Sm4shMiiverse *mv)
{
    rm_free(&mv->rm);
    memset(mv, 0, sizeof *mv);
}

// dyr_FighterCallMotion's scale (claim sm4sh.stage.miiverse-motions): 0.90 -> 1.31 at frame 5 -> 1.0 at 11.
static f32 pop(f32 a)
{
    if (a < 0) return 0;
    if (a < 5) return 0.90F + (1.31F - 0.90F) * a / 5.0F;
    if (a < 11) return 1.31F + (1.0F - 1.31F) * (a - 5.0F) / 6.0F;
    return 1.0F;
}

u32 sm4sh_miiverse_cards(const Sm4shMiiverse *mv, f32 frame, f32 ko_age, Sm4shMiiverseCard *out)
{
    u32 n = 0;
    if (!mv || !mv->nposts) return 0;
    for (u32 k = 0; k < SM4SH_MIIVERSE_SLOTS; k++) {
        // the slot's cycles: shown 540..800 frames, then away 270..400 (the stdat's timings), staggered starts
        f32 t = 30.0F + 37.0F * (f32)k;
        u32 cyc = 0;
        f32 shown = 0, away = 0;
        for (;; cyc++) {
            shown = 540.0F + (f32)((k * 7u + cyc * 13u) % 5u) * 65.0F;
            away = 270.0F + (f32)((k * 3u + cyc * 5u) % 3u) * 65.0F;
            if (frame < t + shown + away) break;
            t += shown + away;
        }
        f32 a = frame - t;
        if (a < 0 || a >= shown) continue;
        f32 s = pop(a);
        f32 left = shown - a;
        if (left < 8) s *= left / 8.0F;   // shrinks away
        s *= CARD_SCALE;
        f32 dx = 0, dy = 0;
        if (ko_age >= 0 && ko_age < 34) {   // dyr_shootDownMotion: a decaying jitter
            f32 amp = 2.5F * (1.0F - ko_age / 34.0F) * (1.0F - ko_age / 34.0F);
            u32 h = hash32(k * 977u + (u32)ko_age);
            dx = amp * ((f32)(h & 255) / 127.5F - 1.0F);
            dy = amp * ((f32)((h >> 8) & 255) / 127.5F - 1.0F);
        }
        Sm4shMiiverseCard *c = &out[n++];
        c->part = hash32(k * 7919u + cyc * 104729u + 1u) % mv->nposts;
        memset(&c->xf, 0, sizeof c->xf);
        c->xf.m[0][0] = s, c->xf.m[1][1] = s, c->xf.m[2][2] = 1.0F;
        c->xf.m[3][0] = kSlot[k][0] + dx, c->xf.m[3][1] = kSlot[k][1] + dy, c->xf.m[3][2] = k & 1 ? -140.0F : -100.0F;
    }
    return n;
}
