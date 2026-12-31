// hudgame_sm4sh.c — Smash 4's players' damage panels (hudgame.h), played from the user's files by the Lumen player
// (lumen.h) and drawn through tri2d.h, as the match signs are (readygo_sm4sh.c).
//
// What the game has (research/sm4sh/claims.toml sm4sh.hud.*):
//   - ui/info/dmg/dmg.flx (flx2, 1920 x 1080) with its texlist.lst and atlases img-00024/25/34/35/44.nut. The root's
//     labels dmg_1 .. dmg_8 (frames 1..8) place the panels for that many players along the bottom (y 930): one or two
//     big panels (sprite 3), three or four medium (sprite 4), five to eight small (sprite 1). A panel is a stack of
//     sprites the game drives by label: the colour plate behind the face and the name bar (col_1 .. col_8, col_0 a CPU's
//     grey), the face, the series mark and the stock icon (chr_1 .. chr_8: the player's slot of the replaced images),
//     the percent (num_3 / num_2 / num_1: three, two or one digit; each digit three layers num_0 .. num_9 and the "%"),
//     and the stock count (stock_1 / stock_2: the stock icon, "x" and one or two digits) or the player's plate (p_1 ..).
//   - The images the game fills in at run time ("_rep_" in the texlist, no atlas file): the face (inf_dmg_face_rep, the
//     fighter's chr_00 128 x 128), the series mark (com_mark_rep: ui/replace/mark/mark_60, 256 x 256), the stock icon
//     (com_stock_20_rep: stock_90, 64 x 64) and the name (inf_dmg_mii_n_rep, 512 x 32: a text field's image, the name
//     drawn here in ui/font/lumen/static/Folk, 28 px, white with a dark rim). Images with no atlas and no source here
//     (the team areas com_area_*, the plates inf_dmg_stock_p_*) are not drawn.
//   - param/ui/damage_info_param.bin: the percent's colours by damage (four groups of seven rows: a percent and
//     colours), linear between the rows; the digits' body takes the first, its inner line the second, its gradient
//     the third, the "%" the fourth (the layers' assignment is ours: claim sm4sh.hud.ramp).
// The hit reaction: the percent jumps to its new value, shaken (min(3 x damage, 15) px, a new offset every frame,
// fading over 18 frames) and flashing red, white and red-orange over its first 8 frames, as the game's frames show
// (claim sm4sh.hud.hit; the game's own timing isn't read from its code). Computed render-side from the percent's rise
// since the last frame drawn (keyed by the World's tick, so a rollback or a replay draws the same frames).
// A fighter from another game: its own game's face and stock icon over the panel (the 2D pass, uidl images).
// $SM_HUD_METER_FILL=F (0 .. 1) draws Little Mac's KO meter at that fraction instead of the sim's (checking its look).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL_log.h>
#include <SDL3/SDL_stdinc.h>

#include "costname.h"
#include "hud.h"
#include "hudgame.h"
#include "lumen.h"
#include "manifest.h"
#include "mesh.h"
#include "rmodel.h"
#include "sm_be.h"
#include "tri2d.h"

#ifdef SM_HAVE_SM4SH
#include "sm4sh_fighter.h"
#include "sm4sh_fighters.h"
#include "sm4sh_fs.h"
#include "sm4sh_game.h"
#include "sm4sh_model.h"
#include "sm4sh_nud.h"
#endif

#define DMG_DIR "ui/info/dmg"
#define MAX_PANEL 8                   // the movie's layouts: dmg_1 .. dmg_8
#define RAMP_ROWS 8
#define HIT_FRAMES 18u                // the shake's length
#define FLASH_FRAMES 8u

enum { REP_FACE, REP_MARK, REP_STOCK, REP_NAME, REPS };   // the images the game fills in
static const char *const kRepName[REPS] = { "inf_dmg_face_rep_01", "com_mark_rep_1", "com_stock_20_rep_01", "inf_dmg_mii_n_rep_01" };

typedef struct Glyph { u16 code, x, y, w, h; s16 bx, adv, top; } Glyph;

typedef struct PortArt {
    bool tried;
    s32 key_kind, key_costume;        // what the images are of (-1: none yet)
    char key_name[64];
    MeshImage *im[REPS];
    // the reaction (render-side): the percent last drawn and the tick, the last hit's tick and damage
    f32 last_pct;
    u32 last_tick, hit_tick;
    f32 hit_dmg;
    s32 last_stocks;
    bool seen;
    u32 ko_tick;                      // Little Mac's KO meter: the tick it was last seen fill up (0 not full)
    // where the face and the stock icon landed (movie pixels: x0 y0 x1 y1) for the 2D pass's cross-game art
    f32 face[4], stock[4];
    bool face_ok, stock_ok;
} PortArt;

struct HgState {
    LmMovie lm;
    MeshImage **atlas;                // [lm.natlas]: the atlases the folder has (NULL: none)
    s32 rep[REPS];                    // the replaced images' first atlas number (-1: not in the texlist)
    // the percent's colours: four layers, each up to RAMP_ROWS rows of (percent, rgba 0..1)
    s32 nramp[4];
    f32 ramp_pct[4][RAMP_ROWS], ramp_col[4][RAMP_ROWS][4];
    // the name's font (alpha atlas, CPU side)
    u8 *font;
    u32 font_w, font_h;
    Glyph *glyph;
    u32 nglyph;
    f32 font_size;                    // the font's design size (the cell is a little taller)
    PortArt port[HG_MAX_PLAYERS];
    // drawing
    Tri2dVert *v;
    u32 nv, cap_v;
    const MeshImage *run_im;
    u16 run_blend;
    f32 sx, sy, ox, oy;
    // the players' tags (sm4sh_tag): ui/info/plycursor's movie and its atlases, loaded on first use
    bool tag_tried;
    u8 *tag_bytes;                    // (the LMB movie keeps pointers into them)
    LmMovie tag_lm;
    MeshImage **tag_atlas;            // [tag_lm.natlas]
    f32 tag_label_y;                  // the label's place over the arrow without a name (the CPU frame's: p_0)
};

// ---- loading --------------------------------------------------------------------------------------------------------

#ifdef SM_HAVE_SM4SH
// A texture as straight RGBA: BC4 (one channel) is coverage, white; BC5 (two) the Lumen two-channel images, the first
// channel the brightness and the second the coverage (the digits' white body inside their black rim; claim
// sm4sh.hud.bc5).
static MeshImage *upload_nut(const u8 *b, u32 n, u32 *w_out, u32 *h_out)
{
    Sm4shNut nut = { 0 };
    char err[160];
    MeshImage *im = NULL;
    if (sm4sh_nut_parse(b, n, &nut, err, sizeof err) && nut.ntex) {
        u8 *rgba = sm4sh_nut_decode(&nut, 0);
        if (rgba) {
            const u32 w = nut.tex[0].width, h = nut.tex[0].height, f = nut.tex[0].surf.format & 0x3Fu;
            if (f == 0x34u)
                for (u32 k = 0; k < w * h; k++) rgba[4 * k + 3] = rgba[4 * k], rgba[4 * k] = rgba[4 * k + 1] = rgba[4 * k + 2] = 255;
            else if (f == 0x35u)
                for (u32 k = 0; k < w * h; k++) {
                    u8 l = rgba[4 * k], a = rgba[4 * k + 1];
                    rgba[4 * k] = rgba[4 * k + 1] = rgba[4 * k + 2] = l, rgba[4 * k + 3] = a;
                }
            RmImage ri = { (u16)w, (u16)h, rgba };
            im = mesh_image_upload(&ri, true, false);
            if (w_out) *w_out = w;
            if (h_out) *h_out = h;
            free(rgba);
        }
        sm4sh_nut_free(&nut);
    }
    return im;
}

// The texlist's atlas number of an image by name (-1 if absent). TLST: claim sm4sh.lumen.tlst.
static s32 tlst_atlas(const u8 *b, u32 n, const char *name)
{
    if (!b || n < 16 || memcmp(b, "TLST", 4)) return -1;
    const u32 ver = be_u32(b + 4), cnt = be_u16(b + 8), eo = be_u16(b + 12), so = be_u16(b + 14);
    if (!cnt || so <= eo || so > n) return -1;
    const u32 stride = (so - eo) / cnt;
    if (stride < 32) return -1;
    const size_t len = strlen(name);
    for (u32 i = 0; i < cnt; i++) {
        const u8 *e = b + eo + stride * i;
        const u32 no = be_u32(e);
        if (so + no + len < n && !memcmp(b + so + no, name, len) && !b[so + no + len])
            return (s32)(ver >= 2 ? be_u16(e + 28) : be_u32(e + 28));
    }
    return -1;
}

// param/ui/damage_info_param.bin: a stream of tagged values (0x20 a group and its count, 1..6 integers, 7 f32, 8 a
// string). The percent's colours are the first four groups of seven rows, each row an integer percent and eight
// floats (two colours 0..255; the second is zero in all but the first group: only the first is used).
static void load_ramp(HgState *g, const u8 *b, u32 n)
{
    u32 p = (n >= 8 && b[0] == 0xFF && b[1] == 0xFF) ? 8 : 0;
    s32 found = 0;
    while (p < n && found < 4) {
        if (b[p] != 0x20 || p + 5 > n) {
            const u8 t = b[p];
            u32 sz = t == 1 || t == 2 ? 1 : t == 3 || t == 4 ? 2 : t >= 5 && t <= 7 ? 4 : 0;
            if (t == 8 && p + 5 <= n) sz = 4 + be_u32(b + p + 1);
            if (!sz && t != 0x20) return;   // (not a stream this reader knows)
            p += 1 + sz;
            continue;
        }
        const u32 cnt = be_u32(b + p + 1);
        u32 q = p + 5;
        bool ok = cnt == 7;
        f32 pct[7], col[7][4];
        for (u32 r = 0; ok && r < 7; r++) {
            const u8 ty = q < n ? b[q] : 0;
            const u32 isz = ty == 1 || ty == 2 ? 1 : ty == 3 || ty == 4 ? 2 : ty == 5 || ty == 6 ? 4 : 0;
            if (!isz || q + 1 + isz > n) { ok = false; break; }
            pct[r] = isz == 1 ? (f32)b[q + 1] : isz == 2 ? (f32)(s16)be_u16(b + q + 1) : (f32)be_s32(b + q + 1);
            q += 1 + isz;
            for (u32 k = 0; k < 8; k++) {
                if (q + 5 > n || b[q] != 7) { ok = false; break; }
                if (k < 4) col[r][k] = be_f32(b + q + 1) / 255.0F;
                q += 5;
            }
        }
        if (ok) {
            g->nramp[found] = 7;
            for (u32 r = 0; r < 7; r++) {
                g->ramp_pct[found][r] = pct[r];
                memcpy(g->ramp_col[found][r], col[r], sizeof col[r]);
            }
            found++;
            p = q;
        } else
            p += 5;
    }
}

// ui/font/lumen/static/<name>/<name>.fgb: little-endian, "FGB\0", u16 design size, u16, u16 count, u16; then 32-byte
// glyphs from 0x14: u16 x y (in the atlas), s16 left bearing, s16 ascent, s16 advance, s16, s16 top (in the cell),
// u16 cell height, u16 width height, u16 code (big-endian), padding. Its atlas <name>_00000000.nut (claim sm4sh.font.fgb).
static bool load_font(HgState *g, Sm4shFs *fs)
{
    u32 n = 0, tn = 0;
    u8 *b = sm4sh_fs_read(fs, "ui/font/lumen/static/Folk/Folk.fgb", &n);
    u8 *t = b ? sm4sh_fs_read(fs, "ui/font/lumen/static/Folk/Folk_00000000.nut", &tn) : NULL;
    bool ok = false;
    if (b && t && n >= 0x14 && !memcmp(b, "FGB", 3)) {
        Sm4shNut nut = { 0 };
        char err[160];
        if (sm4sh_nut_parse(t, tn, &nut, err, sizeof err) && nut.ntex) {
            u8 *rgba = sm4sh_nut_decode(&nut, 0);
            if (rgba) {
                g->font_w = nut.tex[0].width, g->font_h = nut.tex[0].height;
                g->font = malloc((size_t)g->font_w * g->font_h);
                for (u32 k = 0; k < g->font_w * g->font_h; k++) g->font[k] = rgba[4 * k];
                free(rgba);
                u32 cnt = (u32)b[8] | (u32)b[9] << 8, fit = (n - 0x14) / 32;
                if (cnt > fit) cnt = fit;
                g->font_size = (f32)((u32)b[4] | (u32)b[5] << 8);
                g->glyph = calloc(cnt ? cnt : 1, sizeof *g->glyph);
                for (u32 i = 0; i < cnt; i++) {
                    const u8 *r = b + 0x14 + 32 * i;
                    Glyph *o = &g->glyph[g->nglyph++];
                    o->x = (u16)(r[0] | r[1] << 8), o->y = (u16)(r[2] | r[3] << 8);
                    o->bx = (s16)(r[4] | r[5] << 8), o->adv = (s16)(r[8] | r[9] << 8), o->top = (s16)(r[12] | r[13] << 8);
                    o->w = (u16)(r[16] | r[17] << 8), o->h = (u16)(r[18] | r[19] << 8);
                    o->code = (u16)(r[20] << 8 | r[21]);
                }
                ok = g->nglyph > 0 && g->font_size > 0.0F;
            }
            sm4sh_nut_free(&nut);
        }
    }
    free(b), free(t);
    return ok;
}
#endif

static void sm4sh_hud_destroy(HgState *g)
{
    if (!g) return;
    for (u32 a = 0; g->atlas && a < g->lm.natlas; a++)
        if (g->atlas[a]) mesh_image_destroy(g->atlas[a]);
    for (s32 p = 0; p < HG_MAX_PLAYERS; p++)
        for (s32 r = 0; r < REPS; r++)
            if (g->port[p].im[r]) mesh_image_destroy(g->port[p].im[r]);
    free(g->atlas);
    lm_free(&g->lm);
    for (u32 a = 0; g->tag_atlas && a < g->tag_lm.natlas; a++)
        if (g->tag_atlas[a]) mesh_image_destroy(g->tag_atlas[a]);
    free(g->tag_atlas);
    if (g->tag_bytes) lm_free(&g->tag_lm);
    free(g->tag_bytes);
    free(g->font), free(g->glyph), free(g->v);
    free(g);
}

static HgState *sm4sh_hud_create(char *err, size_t errlen)
{
#ifndef SM_HAVE_SM4SH
    snprintf(err, errlen, "built without Smash 4");
    return NULL;
#else
    Sm4shFs *fs = sm4sh_loader_fs();
    if (!fs) { snprintf(err, errlen, "Smash 4's data is not open"); return NULL; }
    u32 n = 0, tn = 0;
    u8 *b = sm4sh_fs_read(fs, DMG_DIR "/dmg.flx", &n), *t = sm4sh_fs_read(fs, DMG_DIR "/texlist.lst", &tn);
    HgState *g = calloc(1, sizeof *g);
    if (!b || !t || !g) {
        snprintf(err, errlen, DMG_DIR "/dmg.flx or its texlist.lst missing from the image");
        free(b), free(t), free(g);
        return NULL;
    }
    char e2[200];
    if (!lm_load_flx(&g->lm, b, n, t, tn, e2, sizeof e2)) {
        snprintf(err, errlen, DMG_DIR "/dmg.flx: %s", e2);
        free(b), free(t), free(g);
        return NULL;
    }
    for (s32 r = 0; r < REPS; r++) g->rep[r] = tlst_atlas(t, tn, kRepName[r]);
    free(b), free(t);
    // the atlases the folder holds (the rest are the replaced images, or images this HUD doesn't draw)
    g->atlas = calloc(g->lm.natlas ? g->lm.natlas : 1, sizeof *g->atlas);
    u32 have = 0;
    for (u32 a = 0; a < g->lm.natlas; a++) {
        char path[96];
        snprintf(path, sizeof path, DMG_DIR "/img-%05u.nut", (unsigned)a);
        if (!sm4sh_fs_exists(fs, path)) continue;
        u8 *ab = sm4sh_fs_read(fs, path, &n);
        if (ab) g->atlas[a] = upload_nut(ab, n, NULL, NULL), have += g->atlas[a] != NULL;
        free(ab);
    }
    if (!have || g->lm.root < 0 || lm_label(&g->lm, g->lm.root, "dmg_1") < 0) {
        snprintf(err, errlen, DMG_DIR "/dmg.flx: no atlases or no dmg_1 layout");
        sm4sh_hud_destroy(g);
        return NULL;
    }
    u8 *pb = sm4sh_fs_read(fs, "param/ui/damage_info_param.bin", &n);
    if (pb) load_ramp(g, pb, n);
    free(pb);
    if (!load_font(g, fs)) SDL_Log("hud: Smash 4: the Folk font isn't there; the panels show no names");
    for (s32 p = 0; p < HG_MAX_PLAYERS; p++) g->port[p].key_kind = -1;
    SDL_Log("hud: Smash 4: dmg.flx (%u sprites, %u atlases loaded), the colour ramp %s", (unsigned)g->lm.nsprites, (unsigned)have,
            g->nramp[3] ? "read" : "not found (white)");
    tri2d_warm();
    return g;
#endif
}

// ---- per player: the replaced images ----------------------------------------------------------------------------------

#ifdef SM_HAVE_SM4SH
static MeshImage *upload_rgba(u8 *rgba, u32 w, u32 h)
{
    RmImage ri = { (u16)w, (u16)h, rgba };
    MeshImage *im = mesh_image_upload(&ri, true, false);
    free(rgba);
    return im;
}

static u32 utf8_next(const char **s)
{
    const u8 *p = (const u8 *)*s;
    u32 c = *p++;
    if (c >= 0xC0 && c < 0xE0 && (*p & 0xC0) == 0x80) c = (c & 31u) << 6 | (*p++ & 63u);
    else if (c >= 0xE0 && c < 0xF0 && (p[0] & 0xC0) == 0x80 && (p[1] & 0xC0) == 0x80) c = (c & 15u) << 12 | (p[0] & 63u) << 6 | (p[1] & 63u), p += 2;
    *s = (const char *)p;
    return c;
}

static const Glyph *glyph_of(const HgState *g, u32 c)
{
    if (c >= 'a' && c <= 'z') c -= 32;   // (the panels' names are in capitals)
    else if (c >= 0xE0 && c <= 0xFE && c != 0xF7) c -= 32;
    for (u32 i = 0; i < g->nglyph; i++)
        if (g->glyph[i].code == c) return &g->glyph[i];
    return NULL;
}

// The name as the text field's image: 512 x 32, the text from x 4 at the font's 28 px (squeezed to the field's 266 px
// when longer), white with a 2 px black rim and a 2 px drop shadow (the panel's colour transform tints the rim).
static MeshImage *make_name(const HgState *g, const char *name)
{
    enum { W = 512, H = 32, FIELD = 266, X0 = 4 };
    if (!g->font || !name || !name[0]) return NULL;
    const f32 s = 28.0F / g->font_size;
    f32 width = 0.0F;
    for (const char *p = name; *p;) {
        const Glyph *gl = glyph_of(g, utf8_next(&p));
        width += gl ? (f32)gl->adv * s : 28.0F * 0.3F;
    }
    const f32 sx = width > (f32)FIELD ? s * (f32)FIELD / width : s;
    f32 *cov = calloc((size_t)W * H, sizeof *cov);
    f32 pen = (f32)X0;
    const f32 y0 = ((f32)H - 65.0F * s) * 0.5F - 1.0F;   // (the 65-px cell centred)
    for (const char *p = name; *p;) {
        const Glyph *gl = glyph_of(g, utf8_next(&p));
        if (!gl) { pen += 28.0F * 0.3F * sx / s; continue; }
        const f32 gx = pen + (f32)gl->bx * sx, gy = y0 + (f32)gl->top * s, gw = (f32)gl->w * sx, gh = (f32)gl->h * s;
        for (s32 y = (s32)gy; y <= (s32)(gy + gh) + 1 && y < H; y++)
            for (s32 x = (s32)gx; x <= (s32)(gx + gw) + 1 && x < W; x++) {
                if (x < 0 || y < 0) continue;
                // the atlas pixel under this one (bilinear)
                f32 u = ((f32)x + 0.5F - gx) / sx - 0.5F, v = ((f32)y + 0.5F - gy) / s - 0.5F;
                if (u < -1.0F || v < -1.0F || u > (f32)gl->w || v > (f32)gl->h) continue;
                s32 u0 = (s32)(u < 0 ? u - 1 : u), v0 = (s32)(v < 0 ? v - 1 : v);
                f32 fu = u - (f32)u0, fv = v - (f32)v0, a = 0.0F;
                for (s32 k = 0; k < 4; k++) {
                    s32 uu = u0 + (k & 1), vv = v0 + (k >> 1);
                    if (uu < 0 || vv < 0 || uu >= gl->w || vv >= gl->h) continue;
                    f32 wgt = ((k & 1) ? fu : 1.0F - fu) * ((k >> 1) ? fv : 1.0F - fv);
                    a += wgt * (f32)g->font[(size_t)(gl->y + vv) * g->font_w + (gl->x + uu)] / 255.0F;
                }
                f32 *c = &cov[y * W + x];
                if (a > *c) *c = a;
            }
        pen += (f32)gl->adv * sx;
    }
    u8 *rgba = calloc((size_t)W * H, 4);
    for (s32 y = 0; y < H; y++)
        for (s32 x = 0; x < W; x++) {
            f32 a = cov[y * W + x], rim = 0.0F;
            for (s32 dy = -2; dy <= 4; dy++)   // the rim (2 px round) and the shadow (2 px down-right)
                for (s32 dx = -2; dx <= 4; dx++) {
                    s32 xx = x - dx, yy = y - dy;
                    if (xx < 0 || yy < 0 || xx >= W || yy >= H) continue;
                    bool in_rim = dx * dx + dy * dy <= 5, in_shadow = (dx - 2) * (dx - 2) + (dy - 2) * (dy - 2) <= 5;
                    if ((in_rim || in_shadow) && cov[yy * W + xx] > rim) rim = cov[yy * W + xx];
                }
            f32 alpha = a > rim ? a : rim;
            u8 *o = &rgba[4 * (y * W + x)];
            u8 l = (u8)(alpha > 0.0F ? 255.0F * a / alpha : 0.0F);
            o[0] = o[1] = o[2] = l, o[3] = (u8)(alpha * 255.0F);
        }
    free(cov);
    return upload_rgba(rgba, W, H);
}
#endif

// The player's images: the face, the mark, the stock icon (a Smash 4 fighter's; none for another game's) and the name.
static void port_art(HgState *g, const HudPlayer *p, s32 kind, bool smash4)
{
    PortArt *a = &g->port[p->port];
    const s32 k = smash4 ? kind : -2 - p->slot_game;   // (another game's fighter: no Smash 4 art)
    const char *name = p->name ? p->name : "";
    if (a->key_kind == k && a->key_costume == p->costume && !strcmp(a->key_name, name)) return;
    for (s32 r = 0; r < REPS; r++)
        if (a->im[r]) mesh_image_destroy(a->im[r]), a->im[r] = NULL;
    a->key_kind = k, a->key_costume = p->costume;
    snprintf(a->key_name, sizeof a->key_name, "%s", name);
#ifdef SM_HAVE_SM4SH
    Sm4shFs *fs = sm4sh_loader_fs();
    const Sm4shKinds *ks = fs ? sm4sh_fs_kinds(fs) : NULL;
    if (smash4 && ks && kind >= 0 && kind < ks->n) {
        const char *f = ks->names[kind];
        RmImage im;
        if (sm4sh_art_import(fs, SM4SH_ART_ICON, f, costname_icon_costume(MGAME_SM4SH, k, p->costume) & 15, &im)) a->im[REP_FACE] = upload_rgba(im.rgba, im.w, im.h);
        if (sm4sh_art_import(fs, SM4SH_ART_STOCK, f, costname_icon_costume(MGAME_SM4SH, k, p->costume) & 15, &im)) a->im[REP_STOCK] = upload_rgba(im.rgba, im.w, im.h);
        const char *series = sm4sh_series_of(f);
        static const char *const kRoot[2] = { "ui/replace/mark/mark_60", "ui/replace/append/mark/mark_60" };
        for (int r = 0; series && r < 2 && !a->im[REP_MARK]; r++) {
            char path[128];
            snprintf(path, sizeof path, "%s/mark_60_%s.nut", kRoot[r], series);
            u32 n = 0;
            u8 *b = sm4sh_fs_exists(fs, path) ? sm4sh_fs_read(fs, path, &n) : NULL;
            if (b) a->im[REP_MARK] = upload_nut(b, n, NULL, NULL);
            free(b);
        }
    }
    a->im[REP_NAME] = make_name(g, name);
    SDL_Log("hud: Smash 4: P%d %s (kind %d costume %d): face %s, mark %s, stock %s, name %s", (int)p->port + 1, name, (int)kind, (int)p->costume,
            a->im[REP_FACE] ? "yes" : "no", a->im[REP_MARK] ? "yes" : "no", a->im[REP_STOCK] ? "yes" : "no", a->im[REP_NAME] ? "yes" : "no");
#else
    (void)kind;
#endif
}

// ---- the percent's colours and the reaction ---------------------------------------------------------------------------

static void ramp_at(const HgState *g, s32 layer, f32 pct, f32 out[4])
{
    const s32 n = g->nramp[layer];
    out[0] = out[1] = out[2] = out[3] = 1.0F;
    if (!n) return;
    const f32 *P = g->ramp_pct[layer];
    if (pct <= P[0]) { memcpy(out, g->ramp_col[layer][0], 4 * sizeof *out); return; }
    for (s32 r = 1; r < n; r++)
        if (pct < P[r]) {
            f32 k = (pct - P[r - 1]) / (P[r] - P[r - 1]);
            for (int c = 0; c < 4; c++) out[c] = g->ramp_col[layer][r - 1][c] + (g->ramp_col[layer][r][c] - g->ramp_col[layer][r - 1][c]) * k;
            return;
        }
    memcpy(out, g->ramp_col[layer][n - 1], 4 * sizeof *out);
}

// A deterministic jitter in -1..1 from the hit's tick, the frame and the axis.
static f32 jitter(u32 seed, u32 f, u32 axis)
{
    u32 h = seed * 0x9E3779B1u ^ (f + 1u) * 0x85EBCA77u ^ (axis + 1u) * 0xC2B2AE3Du;
    h ^= h >> 15, h *= 0x2C1B3C6Du, h ^= h >> 12;
    return (f32)(h & 0xFFFFu) / 32767.5F - 1.0F;
}

// ---- drawing ----------------------------------------------------------------------------------------------------------

// The movie's sprites this HUD drives (dmg.flx 1.1.7: research/sm4sh/claims.toml sm4sh.hud.panel).
enum {
    SPR_SMALL = 1, SPR_ENEMY = 2, SPR_BIG = 3, SPR_MID = 4,
    SPR_POPUP = 5, SPR_KOMETER = 6, SPR_SCORE = 7, SPR_MONADO_LIST = 8, SPR_MONADO = 9, SPR_PLATE_S = 10, SPR_NAME_COL = 11,
    SPR_DIGITS_S = 12, SPR_BAR_COL = 13, SPR_LEVEL = 14, SPR_FACE = 15, SPR_PLATE_COL = 16, SPR_MARK = 17, SPR_AREA_S = 18,
    SPR_DIGITS_M = 19, SPR_AREA_M = 20, SPR_PLATE = 21, SPR_DIGITS = 22, SPR_AREA_B = 23, SPR_AREA_4 = 24,
    SPR_DIGIT_SMALL = 30, SPR_STOCK_ICON = 38, SPR_NAME = 39, SPR_PCT_SIGN = 40, SPR_DIGIT = 41,
    SPR_DIGIT_LINE = 92, SPR_DIGIT_GRAD = 93, SPR_DIGIT_BODY = 94, SPR_PCT = 91,
};

typedef struct DrawCtx {
    HgState *g;
    const HudPlayer *p;
    PortArt *a;
    s32 slot;                  // the panel's place (chr_<slot + 1>)
    s32 panel;                 // the panel's sprite
    s32 pct;                   // the whole percent shown (0..999)
    s32 stocks;                // the stock count shown (0: the plate instead)
    s32 digit;                 // the digit the current digit sprite shows
    s32 layer;                 // 1..4: drawing the percent's layer (body, line, gradient, "%"), 0 none
    bool in_digits, in_mark, in_face, in_stock;
    f32 dx, dy;                // the percent's shake (movie pixels)
    f32 col[4][4];             // the percent's layer colours
    bool flash;
    f32 fmul[4], fadd[4];      // the flash's colour transform
    f32 mark_mul[4], mark_add[4];
    bool grey;                 // out of the match
    s32 ko;                    // Little Mac's KO meter: -1 none, 0..10 its step (num_N), 11 full
    u32 ko_age;                // frames since it filled
    f32 box[4];                // what was drawn, in the viewport's clip space (x0, y0, x1, y1): the panel's box (hudgame.h)
} DrawCtx;

static u32 label(const LmMovie *m, s32 sprite, const char *fmt, s32 n, u32 deflt)
{
    char buf[24];
    snprintf(buf, sizeof buf, fmt, (int)n);
    s32 f = lm_label(m, sprite, buf);
    return f >= 0 ? (u32)f : deflt;
}

static u32 child_at(void *user, const LmMovie *m, s32 parent, u32 index, s32 sprite, u32 deflt)
{
    DrawCtx *c = user;
    if (parent == c->panel) c->in_digits = c->in_mark = c->in_face = c->in_stock = false;
    if (sprite != SPR_DIGIT_BODY && sprite != SPR_DIGIT_LINE && sprite != SPR_DIGIT_GRAD && sprite != SPR_PCT) c->layer = 0;
    const s32 colour = c->p->cpu ? 0 : c->p->port + 1;   // (col_0: a CPU's grey)
    switch (sprite) {
    case SPR_KOMETER:
        // Little Mac's KO meter (claim sm4sh.hud.ko-meter): num_0 .. num_10 by tenths of the power meter, then at 100 "ko" (frames 12 ..
        // 19) once and "ko_blink" (20 .. 35) looping until the KO Uppercut spends it; anyone else's panel has it off
        if (c->ko < 0 || c->grey) return LM_SKIP;
        if (c->ko <= 10) return label(m, sprite, "num_%d", c->ko, deflt);
        {
            const s32 ko = lm_label(m, sprite, "ko"), blink = lm_label(m, sprite, "ko_blink"), off = lm_label(m, sprite, "off");
            if (ko < 0 || blink <= ko || off <= blink) return deflt;
            if (c->ko_age < (u32)(blink - ko)) return (u32)ko + c->ko_age;
            return (u32)blink + (c->ko_age - (u32)(blink - ko)) % (u32)(off - blink);
        }
    case SPR_POPUP: case SPR_SCORE: case SPR_MONADO_LIST: case SPR_MONADO: case SPR_LEVEL:
    case SPR_AREA_S: case SPR_AREA_M: case SPR_AREA_B: case SPR_AREA_4:
        return LM_SKIP;   // (the score, the Monado arts, the CPU level, the team areas: not this HUD's)
    case SPR_FACE:
        c->in_face = true;
        return label(m, sprite, "chr_%d", c->slot + 1, deflt);
    case SPR_MARK:
        c->in_mark = true;
        return label(m, sprite, "chr_%d", c->slot + 1, deflt);
    case SPR_NAME:
        return label(m, sprite, "chr_%d", c->slot + 1, deflt);
    case SPR_STOCK_ICON:
        c->in_stock = true;
        return label(m, sprite, "chr_%d", c->slot + 1, deflt);
    case SPR_PLATE_COL: case SPR_BAR_COL: case SPR_NAME_COL:
        return label(m, sprite, "col_%d", colour, deflt);
    case SPR_PLATE: case SPR_PLATE_S:
        if (c->grey) return LM_SKIP;
        return c->stocks > 0 ? label(m, sprite, c->stocks >= 10 ? "stock_2" : "stock_1", 0, deflt) : label(m, sprite, "p_%d", c->slot + 1, deflt);
    case SPR_DIGITS: case SPR_DIGITS_M: case SPR_DIGITS_S:
        if (c->grey) return LM_SKIP;
        c->in_digits = true;
        return label(m, sprite, "num_%d", c->pct >= 100 ? 3 : c->pct >= 10 ? 2 : 1, deflt);
    case SPR_DIGIT:   // entry 0 the hundreds, 1 the tens, 2 the units
        c->digit = index == 0 ? c->pct / 100 % 10 : index == 1 ? c->pct / 10 % 10 : c->pct % 10;
        return deflt;
    case SPR_DIGIT_BODY: case SPR_DIGIT_LINE: case SPR_DIGIT_GRAD:
        c->layer = sprite == SPR_DIGIT_BODY ? 1 : sprite == SPR_DIGIT_LINE ? 2 : 3;
        return label(m, sprite, "num_%d", c->digit, deflt);
    case SPR_PCT:
        c->layer = 4;
        return deflt;
    case SPR_DIGIT_SMALL:   // the stock count: entry 1 the units, 2 the tens
        if (parent == SPR_PLATE || parent == SPR_PLATE_S)
            return label(m, sprite, "num_%d", index == 2 ? c->stocks / 10 % 10 : c->stocks % 10, deflt);
        return deflt;
    default:
        return deflt;
    }
}

static void flush(HgState *g)
{
    if (g->nv && g->run_im) tri2d_draw(g->run_im, g->v, g->nv, g->run_blend == LM_BLEND_ADD ? TRI2D_ADD : TRI2D_ALPHA);
    g->nv = 0;
}

static void on_graphic(void *user, const LmMovie *m, const LmGraphic *gr, const f32 mtx[6], const f32 cmul[4], const f32 cadd[4],
                       u16 blend, const f32 clip[4])
{
    (void)clip;
    DrawCtx *c = user;
    HgState *g = c->g;
    if (cmul[3] <= 0.0F && cadd[3] <= 0.0F) return;
    // the image: the folder's atlas, or the player's replaced image
    const MeshImage *im = gr->atlas < m->natlas ? g->atlas[gr->atlas] : NULL;
    s32 rep = -1;
    for (s32 r = 0; r < REPS && !im; r++)
        if (g->rep[r] >= 0 && gr->atlas >= (u32)g->rep[r] && gr->atlas < (u32)g->rep[r] + MAX_PANEL) rep = r, im = c->a->im[r];
    f32 t[4 * 64];
    const u32 n = lm_graphic_tris(m, gr, mtx, t, 64);
    if (rep == REP_FACE || rep == REP_STOCK) {   // (where it lands: the 2D pass puts another game's art there)
        f32 *box = rep == REP_FACE ? c->a->face : c->a->stock;
        box[0] = box[1] = 1e9F, box[2] = box[3] = -1e9F;
        for (u32 k = 0; k < n; k++) {
            if (t[4 * k] < box[0]) box[0] = t[4 * k];
            if (t[4 * k] > box[2]) box[2] = t[4 * k];
            if (t[4 * k + 1] < box[1]) box[1] = t[4 * k + 1];
            if (t[4 * k + 1] > box[3]) box[3] = t[4 * k + 1];
        }
        if (rep == REP_FACE) c->a->face_ok = n > 0;
        else c->a->stock_ok = n > 0;
    }
    if (!im) return;
    f32 mul[4], add[4];
    memcpy(mul, cmul, sizeof mul), memcpy(add, cadd, sizeof add);
    if (rep == REP_MARK) memcpy(mul, c->mark_mul, sizeof mul), memcpy(add, c->mark_add, sizeof add);
    if (c->layer) {
        const f32 *k = c->col[c->layer - 1];
        // (the gradient and the "%": the colour itself, not under the file's 0.5, which the game's frames don't show)
        for (int i = 0; i < 3; i++) mul[i] = c->layer >= 3 ? k[i] : mul[i] * k[i];
        if (c->flash)
            for (int i = 0; i < 4; i++) mul[i] *= c->fmul[i], add[i] = add[i] * c->fmul[i] + c->fadd[i];
    }
    if (c->grey)
        for (int i = 0; i < 3; i++) mul[i] *= 0.35F, add[i] *= 0.35F;
    mul[3] *= hudgame_opacity(), add[3] *= hudgame_opacity();   // (the HUD fading back in after the pause camera: straight alpha)
    if (im != g->run_im || blend != g->run_blend) flush(g), g->run_im = im, g->run_blend = blend;
    const f32 dx = c->in_digits ? c->dx : 0.0F, dy = c->in_digits ? c->dy : 0.0F;
    for (u32 k = 0; k < n; k++) {
        if (g->nv >= g->cap_v) {
            g->cap_v = g->cap_v ? g->cap_v * 2 : 512;
            g->v = realloc(g->v, g->cap_v * sizeof *g->v);
        }
        Tri2dVert *o = &g->v[g->nv++];
        o->x = g->ox + (t[4 * k] + dx) * g->sx, o->y = g->oy + (t[4 * k + 1] + dy) * g->sy;
        if (o->x < c->box[0]) c->box[0] = o->x;
        if (o->y < c->box[1]) c->box[1] = o->y;
        if (o->x > c->box[2]) c->box[2] = o->x;
        if (o->y > c->box[3]) c->box[3] = o->y;
        o->u = t[4 * k + 2], o->v = t[4 * k + 3];
        memcpy(o->mul, mul, sizeof o->mul);
        memcpy(o->add, add, sizeof o->add);
    }
}

// The panel sprite and its root placement for player `slot` of `n` (the root's dmg_<n> layout; past eight, the small
// panels spread evenly).
static s32 panel_of(const LmMovie *m, s32 slot, s32 n, f32 mtx[6])
{
    static const f32 kIdent[6] = { 1, 0, 0, 1, 0, 0 };
    memcpy(mtx, kIdent, sizeof kIdent);
    if (n > MAX_PANEL) {
        mtx[4] = 1920.0F * ((f32)slot + 0.5F) / (f32)n, mtx[5] = 930.0F;
        mtx[0] = mtx[3] = 8.0F / (f32)n;
        return SPR_SMALL;
    }
    s32 f = lm_label(m, m->root, n == 1 ? "dmg_1" : n == 2 ? "dmg_2" : n == 3 ? "dmg_3" : n == 4 ? "dmg_4" : n == 5 ? "dmg_5" : n == 6 ? "dmg_6" : n == 7 ? "dmg_7" : "dmg_8");
    LmEntry e[MAX_PANEL];
    u32 ne = f >= 0 ? lm_display(m, m->root, (u32)f, e, MAX_PANEL) : 0;
    if ((u32)slot >= ne) return -1;
    memcpy(mtx, e[slot].m, sizeof e[slot].m);
    return e[slot].chr;
}

static void sm4sh_hud_present(HgState *g, const World *w, const HudPlayer *p, s32 np, u32 t, s32 x, s32 y, s32 vw, s32 vh)
{
    if (!g || vw <= 0 || vh <= 0) return;
    // the movie's 1920 x 1080 fitted to the viewport and set on its bottom edge (the panels along the bottom at any aspect)
    const f32 s = (f32)vw / 1920.0F < (f32)vh / 1080.0F ? (f32)vw / 1920.0F : (f32)vh / 1080.0F;
    g->sx = 2.0F * s / (f32)vw, g->ox = -960.0F * g->sx;
    g->sy = -2.0F * s / (f32)vh, g->oy = 2.0F * s * 1080.0F / (f32)vh - 1.0F;
    s32 old[4];
    mesh_viewport_get(old);
    mesh_viewport(x, y, vw, vh, false);
    for (s32 i = 0; i < np; i++) {
        const HudPlayer *pl = &p[i];
        if (pl->port < 0 || pl->port >= HG_MAX_PLAYERS) continue;
        PortArt *a = &g->port[pl->port];
        const CharData *cd = pl->e && pl->game == SM_GAME_SM4SH ? entity_char(w, pl->e) : NULL;
        const bool smash4 = pl->game == SM_GAME_SM4SH;
        port_art(g, pl, cd ? cd->kind : pl->kind, smash4);
        // the reaction: a rise in the percent since the last frame drawn (a tick going back: a rollback, a replay's
        // seek or a new match, starts over)
        if (!a->seen || t < a->last_tick) a->hit_tick = 0, a->hit_dmg = 0.0F, a->last_pct = pl->percent;
        if (pl->percent > a->last_pct + 0.001F) {
            a->hit_tick = t, a->hit_dmg = pl->percent - a->last_pct;
        }
        a->last_pct = pl->percent, a->last_tick = t, a->seen = true, a->last_stocks = pl->stocks;
        f32 mtx[6];
        s32 panel;
        if (pl->mpos >= 0.0F) {   // a mixed row: the four-player layout's panels, lerped to the row's place and spread to its pitch (hudgame.h)
            f32 mx[4][6];
            s32 pk[4];
            for (s32 k = 0; k < 4; k++) pk[k] = panel_of(&g->lm, k, 4, mx[k]);
            const s32 a = (s32)pl->mpos;
            panel = pk[a < 0 ? 0 : a > 3 ? 3 : a];
            memcpy(mtx, mx[a < 0 ? 0 : a > 3 ? 3 : a], sizeof mtx);
            const f32 xs[4] = { mx[0][4], mx[1][4], mx[2][4], mx[3][4] }, ys[4] = { mx[0][5], mx[1][5], mx[2][5], mx[3][5] };
            mtx[4] = hg_slot_lerp(xs, pl->mpos), mtx[5] = hg_slot_lerp(ys, pl->mpos);
            mtx[4] += hg_row_shift(pl->mpos, (xs[1] - xs[0]) * s / (f32)vw) * (f32)vw / s;
        } else panel = panel_of(&g->lm, pl->slot, pl->n, mtx);
        if (panel < 0) continue;
        DrawCtx c;
        memset(&c, 0, sizeof c);
        c.g = g, c.p = pl, c.a = a, c.slot = pl->slot, c.panel = panel, c.grey = pl->out;
        c.ko = -1;
#ifdef SM_HAVE_SM4SH
        if (smash4 && pl->e && pl->e->kind == SM_KIND_FIGHTER && !strcmp(sm4sh_char(w, pl->e)->base.name, "littlemac")) {
            const char *fill = SDL_getenv("SM_HUD_METER_FILL");   // (checking the meter's look: that fraction in place of the sim's)
            const f32 mv = fill && *fill ? 100.0F * (f32)SDL_atof(fill) : sm4sh_cext(pl->e)->meter;   // (instance float 0x2F: sm4sh_meters.c)
            c.ko = mv >= 100.0F ? 11 : mv <= 0.0F ? 0 : (s32)(mv / 10.0F);
            if (c.ko == 11 && (!a->ko_tick || t < a->ko_tick)) a->ko_tick = t ? t : 1;
            if (c.ko != 11) a->ko_tick = 0;
            c.ko_age = c.ko == 11 ? t - a->ko_tick : 0;
        }
#endif
        f32 pct = pl->percent < 0.0F ? 0.0F : pl->percent > 999.0F ? 999.0F : pl->percent;
        c.pct = (s32)pct;
        c.stocks = w->rules.enabled && !pl->out ? pl->stocks : 0;
        if (c.stocks > 99) c.stocks = 99;
        for (s32 l = 0; l < 4; l++) ramp_at(g, l, pct, c.col[l]);
        const u32 age = a->hit_tick ? t - a->hit_tick : ~0u;
        if (age < HIT_FRAMES) {
            f32 amp = a->hit_dmg * 3.0F;
            if (amp > 15.0F) amp = 15.0F;
            amp *= 1.0F - (f32)age / (f32)HIT_FRAMES;
            c.dx = amp * jitter(a->hit_tick + (u32)pl->port * 7919u, age, 0), c.dy = amp * jitter(a->hit_tick + (u32)pl->port * 7919u, age, 1);
        }
        if (age < FLASH_FRAMES) {   // red (translucent, the rim red too), white, then red-orange
            static const f32 kMul[3][4] = { { 1.0F, 0.45F, 0.45F, 0.8F }, { 1.0F, 1.0F, 1.0F, 1.0F }, { 1.0F, 0.3F, 0.05F, 1.0F } };
            static const f32 kAdd[3][4] = { { 0.55F, 0.05F, 0.05F, 0.0F }, { 0.3F, 0.15F, 0.15F, 0.0F }, { 0.6F, 0.12F, 0.0F, 0.0F } };
            const u32 ph = age < 3 ? 0 : age < 5 ? 1 : 2;
            c.flash = true;
            memcpy(c.fmul, kMul[ph], sizeof c.fmul), memcpy(c.fadd, kAdd[ph], sizeof c.fadd);
        }
        // the mark: the plate's colour (sprite 16's col frame) at 40 %
        {
            LmEntry e[2];
            u32 ne = lm_display(&g->lm, SPR_PLATE_COL, label(&g->lm, SPR_PLATE_COL, "col_%d", pl->cpu ? 0 : pl->port + 1, 0), e, 2);
            for (int k = 0; k < 4; k++) c.mark_mul[k] = ne ? e[0].cmul[k] : 1.0F, c.mark_add[k] = ne ? e[0].cadd[k] : 0.0F;
            c.mark_mul[3] *= 0.4F, c.mark_add[3] = 0.0F;
        }
        a->face_ok = a->stock_ok = false;
        g->nv = 0, g->run_im = NULL, g->run_blend = 0;
        c.box[0] = c.box[1] = 1e30F, c.box[2] = c.box[3] = -1e30F;
        hudgame_player(pl->port);   // (its fade under the fighters, with the pause camera's: on_graphic's hudgame_opacity)
        const LmDrawCb cb = { &c, NULL, on_graphic, child_at };
        lm_draw(&g->lm, panel, 0, mtx, NULL, NULL, LM_BLEND_NORMAL, NULL, -1, &cb);
        flush(g);
        hudgame_note_px(pl->port, (c.box[0] * 0.5F + 0.5F) * (f32)vw + (f32)x, (c.box[1] * 0.5F + 0.5F) * (f32)vh + (f32)y,
                        (c.box[2] * 0.5F + 0.5F) * (f32)vw + (f32)x, (c.box[3] * 0.5F + 0.5F) * (f32)vh + (f32)y, x, y, vw, vh);
    }
    hudgame_player(-1);
    mesh_viewport(old[0], old[1], old[2], old[3], false);
}

// The cross-game fighters' faces and stock icons over their panels (their own game's art, uidl images), in the
// places present found for the Smash 4 ones.
static u32 face_art(s32 game, s32 kind, s32 costume)
{
    if (kind < 0) return 0;
    switch (game) {
    case MGAME_SSB64: return UI_IMG_PORTRAIT((u32)kind);
    case MGAME_MELEE: return UI_IMG_MELEE_PORTRAIT((u32)kind);
    case MGAME_BRAWL: return UI_IMG_BRAWL_FACE((u32)kind, (u32)(costume & 15));
    case MGAME_ULTIMATE: return UI_IMG_ULT_ICON((u32)kind, (u32)(costname_icon_costume(game, kind, costume) & 7));
    default: return 0;
    }
}

static u32 stock_art(s32 game, s32 kind, s32 costume)
{
    if (kind < 0 || costume < 0) return 0;
    switch (game) {
    case MGAME_MELEE: return UI_IMG_MELEE_STOCK((u32)kind, (u32)(costume & 7));
    case MGAME_BRAWL: return UI_IMG_BRAWL_STOCK((u32)kind, (u32)(costume & 15));
    case MGAME_ULTIMATE: return UI_IMG_ULT_STOCK((u32)kind, (u32)(costname_icon_costume(game, kind, costume) & 7));
    default: return 0;
    }
}

static bool sm4sh_hud_hud(HgState *g, const World *w, const HudPlayer *p, s32 np, u32 t, const HudView *v, Models *m, UiDrawList *dl)
{
    (void)w, (void)t, (void)m;
    if (!g) return false;
    const f32 su = (v->ui_x1 - v->ui_x0) / 1920.0F < (v->ui_y1 - v->ui_y0) / 1080.0F ? (v->ui_x1 - v->ui_x0) / 1920.0F : (v->ui_y1 - v->ui_y0) / 1080.0F;
    const f32 cx = (v->ui_x0 + v->ui_x1) * 0.5F;
    for (s32 i = 0; i < np; i++) {
        const HudPlayer *pl = &p[i];
        if (pl->game == SM_GAME_SM4SH || pl->port < 0 || pl->port >= HG_MAX_PLAYERS) continue;
        const PortArt *a = &g->port[pl->port];
        const s32 from = dl->count;
        const u32 tint = pl->out ? ui_rgba(90, 90, 90, 255) : 0xFFFFFFFFu;
        if (a->face_ok) {
            u32 id = face_art(pl->slot_game, pl->kind, pl->costume);
            f32 x0 = cx + (a->face[0] - 960.0F) * su, y0 = v->ui_y1 - (1080.0F - a->face[1]) * su;
            f32 x1 = cx + (a->face[2] - 960.0F) * su, y1 = v->ui_y1 - (1080.0F - a->face[3]) * su;
            // (its top three quarters: the name bar crosses the face's foot, and this pass draws over it)
            if (id) uidl_image(dl, x0, y0, x1 - x0, (y1 - y0) * 0.76F, id, tint, UI_IMGF_COVER);
        }
        if (a->stock_ok) {
            u32 id = stock_art(pl->slot_game, pl->kind, pl->costume);
            f32 x0 = cx + (a->stock[0] - 960.0F) * su, y0 = v->ui_y1 - (1080.0F - a->stock[1]) * su;
            f32 x1 = cx + (a->stock[2] - 960.0F) * su, y1 = v->ui_y1 - (1080.0F - a->stock[3]) * su;
            if (id) uidl_image(dl, x0, y0, x1 - x0, y1 - y0, id, tint, UI_IMGF_CONTAIN);
            else uidl_rect(dl, x0 + (x1 - x0) * 0.2F, y0 + (y1 - y0) * 0.2F, (x1 - x0) * 0.6F, (y1 - y0) * 0.6F, pl->color);
        }
        hudgame_note_dl(pl->port, dl, from);
    }
    return true;
}

// ---- the player's tag over the head (hudgame.h hudgame_tag; claim sm4sh.hud.tag) ----
// ui/info/plycursor/plycursor.lm (LMB): its root's frames are the variants by label, p_1..p_8 the ports in their colours, p_0 a
// CPU's grey "CPU", team_<colour>_p_<n> the team battles' (not here), heart / num / item / nfp / cp_* the amiibo and other
// modes'. A frame shows the arrow (inf_plycursor_arrow, its tip on the origin: the fighter's head point), the label above it
// and, on the ports' frames, a dark plate and a text field for the player's name (the game's code fills them and moves the
// label: what it does without a name isn't read; here the label sits where the CPU frame puts it, 40 movie pixels up, and the
// name's plate and field are left out). Drawn at the movie's scale (1920 x 1080 to the window, as the panels), over the match
// and under the HUD's 2D parts, every frame (the game's default: tags on).
#define TAG_DIR "ui/info/plycursor"
// The arrow's tip stands this far over the top of the fighter's body (its highest hurtbox): the Cemu frames of gfx_cam_fd_ko (tick 300)
// and appeal_donkey (332), unprojected through their cameras, put Mario's tip at 18.3 over the floor and Fox's at 17.7 / 18.9 in two
// poses, about 2.8 over their hurtboxes' tops (15.4, 15.0) and 2.7 over the head they show: the tag follows the head. 3.1 matches
// our Mario's Wait to the game's (tip 1.18 of his height over his feet; claim sm4sh.hud.tag-height). hud.c's point (the collision top
// + 2: 14.65 for Mario) put the arrow on his cap.
#define TAG_OVER 3.1F
// The game's point is its ground shape's top (the jostle nodes' highest, coll.diamond.top) plus the fighter's fighter_param field 113 (Smash
// Forge's label "Tag Height": Mario 5.7, Fox 5.8, Donkey Kong 8.5, Bowser 7.8, Kirby 3.5; v16's field 112, one field being inserted at 112 on
// 1.1.7) plus 0.6, as Brawl's cursor point (the shape's top + a fighter attribute): gfx_tag_heights 420 (Cemu, S4-GREN's unprojection) puts
// the four tips 0.47 .. 0.78 over top + field, where the head's capsule + 3.1 stood 1.0 under Donkey Kong's. SM_S4_TAG_HEAD=1: the old rule.
// Claim sm4sh.hud.tag-height (S4-ATTACH).
#define TAG_HEIGHT_FIELD 113u
#define TAG_HEIGHT_FIELD_V16 112u
#define TAG_OVER_TH 0.6F

#ifdef SM_HAVE_SM4SH
static bool tag_load(HgState *g)
{
    if (g->tag_tried) return g->tag_bytes != NULL;
    g->tag_tried = true;
    Sm4shFs *fs = sm4sh_loader_fs();
    u32 n = 0;
    u8 *b = fs ? sm4sh_fs_read(fs, TAG_DIR "/plycursor.lm", &n) : NULL;
    char err[200] = "not in the image";
    if (b && lm_load_lmb(&g->tag_lm, b, n, err, sizeof err)) {
        g->tag_bytes = b;
        g->tag_atlas = calloc(g->tag_lm.natlas ? g->tag_lm.natlas : 1, sizeof *g->tag_atlas);
        for (u32 a = 0; g->tag_atlas && a < g->tag_lm.natlas; a++) {
            char path[96];
            snprintf(path, sizeof path, TAG_DIR "/img-%05u.nut", (unsigned)a);
            u32 an = 0;
            u8 *ab = sm4sh_fs_exists(fs, path) ? sm4sh_fs_read(fs, path, &an) : NULL;
            if (ab) g->tag_atlas[a] = upload_nut(ab, an, NULL, NULL);
            free(ab);
        }
        LmEntry e[4];
        const s32 f = lm_label(&g->tag_lm, g->tag_lm.root, "p_0");
        if (g->tag_atlas && f >= 0 && lm_display(&g->tag_lm, g->tag_lm.root, (u32)f, e, 4) >= 2) {
            g->tag_label_y = e[1].m[5];
        } else {
            snprintf(err, sizeof err, "no p_0 frame with the arrow and its label");
            for (u32 a = 0; g->tag_atlas && a < g->tag_lm.natlas; a++)
                if (g->tag_atlas[a]) mesh_image_destroy(g->tag_atlas[a]);
            free(g->tag_atlas), g->tag_atlas = NULL;
            lm_free(&g->tag_lm);
            g->tag_bytes = NULL;
        }
    }
    if (!g->tag_bytes) {
        free(b);
        SDL_Log("hud: Smash 4: no player tags (" TAG_DIR "/plycursor.lm: %s); the placeholder tags instead", err);
    }
    return g->tag_bytes != NULL;
}

static void tag_graphic(void *user, const LmMovie *m, const LmGraphic *gr, const f32 mtx[6], const f32 cmul[4], const f32 cadd[4],
                        u16 blend, const f32 clip[4])
{
    (void)clip;
    HgState *g = user;
    const MeshImage *im = gr->atlas < m->natlas ? g->tag_atlas[gr->atlas] : NULL;
    if (!im || (cmul[3] <= 0.0F && cadd[3] <= 0.0F)) return;
    f32 t[4 * 64];
    const u32 n = lm_graphic_tris(m, gr, mtx, t, 64);
    if (im != g->run_im || blend != g->run_blend) flush(g), g->run_im = im, g->run_blend = blend;
    for (u32 k = 0; k < n; k++) {
        if (g->nv >= g->cap_v) {
            g->cap_v = g->cap_v ? g->cap_v * 2 : 512;
            g->v = realloc(g->v, g->cap_v * sizeof *g->v);
        }
        Tri2dVert *o = &g->v[g->nv++];
        o->x = g->ox + t[4 * k] * g->sx, o->y = g->oy + t[4 * k + 1] * g->sy;
        o->u = t[4 * k + 2], o->v = t[4 * k + 3];
        memcpy(o->mul, cmul, sizeof o->mul);
        memcpy(o->add, cadd, sizeof o->add);
    }
}
#endif

static bool sm4sh_tag(HgState *g, const FSession *s, const HudView *v, const Entity *e, s32 port, bool cpu, f32 x, f32 y, UiDrawList *dl)
{
    (void)dl;
#ifndef SM_HAVE_SM4SH
    (void)s, (void)e;
    (void)g, (void)v, (void)port, (void)cpu, (void)x, (void)y;
    return false;
#else
    if (!g || !v || port < 0 || !tag_load(g) || !v->fb_w || !v->fb_h || v->ui_x1 <= v->ui_x0 || v->ui_y1 <= v->ui_y0) return false;
    // the arrow's tip at the ground shape's top + the fighter's tag height (TAG_HEIGHT_FIELD), not hud.c's point (claim sm4sh.hud.tag-height)
    if (s && e) {
        const World *tw = &s->sim.world;
        const Sm4shChar *c = e->kind == SM_KIND_FIGHTER && e->game == SM_GAME_SM4SH ? sm4sh_char(tw, e) : NULL;
        const u32 th_field = c && c->nfp == 360 ? TAG_HEIGHT_FIELD_V16 : TAG_HEIGHT_FIELD;
        static int old = -1;
        if (old < 0) old = getenv("SM_S4_TAG_HEAD") != NULL;
        const Vec2 hp = c && !old && c->fp && c->nfp > th_field ? hudgame_head_point_mul(tw, v, e, e->coll.diamond.top + c->fp[th_field] + TAG_OVER_TH, 0.0F)
                                                                : hudgame_head_point(tw, v, e, TAG_OVER);
        x = hp.x, y = hp.y;
    }
    char lab[8];
    snprintf(lab, sizeof lab, "p_%d", cpu ? 0 : (int)(port % 8) + 1);
    const LmMovie *m = &g->tag_lm;
    const s32 f = lm_label(m, m->root, lab);
    LmEntry ent[2];
    if (f < 0 || lm_display(m, m->root, (u32)f, ent, 2) < 2) return false;
    const f32 vw = (f32)v->fb_w, vh = (f32)v->fb_h;
    const f32 sc = vw / 1920.0F < vh / 1080.0F ? vw / 1920.0F : vh / 1080.0F;
    g->sx = 2.0F * sc / vw, g->sy = -2.0F * sc / vh;
    // the head point in clip space: the movie's origin there
    g->ox = (x - v->ui_x0) / (v->ui_x1 - v->ui_x0) * 2.0F - 1.0F;
    g->oy = 1.0F - (y - v->ui_y0) / (v->ui_y1 - v->ui_y0) * 2.0F;
    s32 old[4];
    mesh_viewport_get(old);
    mesh_viewport(0, 0, (s32)v->fb_w, (s32)v->fb_h, false);
    LmDrawCb cb = { 0 };
    cb.user = g, cb.graphic = tag_graphic;
    // the arrow as the frame places it; the label at the nameless place (above)
    lm_draw(m, m->root, (u32)f, NULL, NULL, NULL, 0, NULL, ent[0].chr, &cb);
    const f32 up[6] = { 1, 0, 0, 1, 0, g->tag_label_y - ent[1].m[5] };
    if (ent[1].chr != ent[0].chr) lm_draw(m, m->root, (u32)f, up, NULL, NULL, 0, NULL, ent[1].chr, &cb);
    flush(g);
    g->run_im = NULL;
    mesh_viewport(old[0], old[1], old[2], old[3], false);
    return true;
#endif
}

const HgDesc kHudGameSm4sh = { SM_GAME_SM4SH, sm4sh_hud_create, sm4sh_hud_destroy, sm4sh_hud_present, sm4sh_hud_hud, sm4sh_tag };
