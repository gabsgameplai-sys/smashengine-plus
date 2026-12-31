// cssportraits — the character select's portraits derived from each game's full-body renders
// (engine/frontend/import/portrait.h): builds them through the import cache, reports how each was
// found, writes contact sheets, and draws the select screen with the portrait effects.
//
//   cssportraits [--games melee,brawl,sm4sh,ultimate] [--out DIR] [--rebuild] [--no-sheets] [--css]
//                [--effect off|hue|skins|glow|all] [--at SECONDS] [--portraits FILE] GAMEDATA_USAGE SM_CACHE_USAGE
//
// Writes into DIR (default /tmp/smashengine/css_portraits; usually outside the repo: derived game art may be
// committed in the repo):
//   report.txt              per layer: game, fighter, costume, method, score, coverage, mirror, crop, ms
//   <game>_sheet.png        every fighter (rows) by costume (columns), over the cells' backdrop
//   <game>_compare_N.png    per fighter: the game's portrait | our crop | the render with the portrait's
//                           rect (green) and the crop (magenta) drawn on it
//   css_<effect>_<t>.png    (--css) the select screen with the portraits, at render time t
// --rebuild deletes each layer's cache entry first (cold timings; the source art stays cached).
#include <SDL3/SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "fsession.h"
#include "gamedata.h"
#include "gfx.h"
#include "manifest.h"
#include "models.h"
#include "portrait.h"
#include "rm_png.h"
#include "sm_cache.h"
#include "ui_art.h"
#include "ui_render.h"
#include "uidl.h"

static Manifest s_manifest;
static SessionContent s_content;
static const char *s_out = "/tmp/smashengine/css_portraits";
static const char *s_only;   // --fighter: one fighter's label
static const char *s_params = SM_SOURCE_DIR "/data/css/portraits.toml";   // --portraits: the crop parameters

static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1e3 + (double)ts.tv_nsec * 1e-6;
}

// --- a CPU canvas ---------------------------------------------------------------------------------

typedef struct Canvas { u32 w, h; u8 *px; } Canvas;

static Canvas canvas(u32 w, u32 h, u32 rgb)
{
    Canvas c = { w, h, malloc((size_t)w * h * 4) };
    for (size_t i = 0; i < (size_t)w * h; i++) {
        c.px[i * 4 + 0] = (u8)(rgb >> 16), c.px[i * 4 + 1] = (u8)(rgb >> 8), c.px[i * 4 + 2] = (u8)rgb, c.px[i * 4 + 3] = 255;
    }
    return c;
}

static void fill(Canvas *c, s32 x, s32 y, s32 w, s32 h, u32 rgb)
{
    for (s32 j = y; j < y + h; j++)
        for (s32 i = x; i < x + w; i++) {
            if (i < 0 || j < 0 || i >= (s32)c->w || j >= (s32)c->h) continue;
            u8 *p = c->px + ((size_t)j * c->w + (size_t)i) * 4;
            p[0] = (u8)(rgb >> 16), p[1] = (u8)(rgb >> 8), p[2] = (u8)rgb;
        }
}

static void frame_rect(Canvas *c, s32 x, s32 y, s32 w, s32 h, u32 rgb)
{
    fill(c, x, y, w, 1, rgb);
    fill(c, x, y + h - 1, w, 1, rgb);
    fill(c, x, y, 1, h, rgb);
    fill(c, x + w - 1, y, 1, h, rgb);
}

// A premultiplied image over the canvas (scaled to w x h by rm_fit_crop's resampler).
static void blit_pm(Canvas *c, const RmImage *im, s32 x, s32 y, s32 w, s32 h)
{
    if (!im->rgba) return;
    RmImage s;
    if (im->w == w && im->h == h) s = *im;
    else if (!rm_fit_crop(im, (RmFitRect){ 0, 0, 1, 1 }, false, (u32)w, (u32)h, &s)) return;
    for (s32 j = 0; j < h; j++)
        for (s32 i = 0; i < w; i++) {
            s32 X = x + i, Y = y + j;
            if (X < 0 || Y < 0 || X >= (s32)c->w || Y >= (s32)c->h) continue;
            const u8 *q = s.rgba + ((size_t)j * (size_t)w + (size_t)i) * 4;
            u8 *p = c->px + ((size_t)Y * c->w + (size_t)X) * 4;
            for (int k = 0; k < 3; k++) p[k] = (u8)(q[k] + p[k] * (255u - q[3]) / 255u);
        }
    if (s.rgba != im->rgba) rm_image_free(&s);
}

// Straight-alpha art (the games' own) over the canvas.
static void blit_straight(Canvas *c, const RmImage *im, s32 x, s32 y, s32 w, s32 h)
{
    if (!im->rgba) return;
    RmImage s;
    if (!rm_fit_crop(im, (RmFitRect){ 0, 0, 1, 1 }, false, (u32)w, (u32)h, &s)) return;   // premultiplies
    blit_pm(c, &s, x, y, w, h);
    rm_image_free(&s);
}

// A 3x5 font for labels: rows top to bottom, 3 bits each (MSB left).
static const char *glyph(char ch)
{
    static const struct { char c; const char *g; } k[] = {
        { 'A', "\x2\x5\x7\x5\x5" }, { 'B', "\x6\x5\x6\x5\x6" }, { 'C', "\x3\x4\x4\x4\x3" }, { 'D', "\x6\x5\x5\x5\x6" },
        { 'E', "\x7\x4\x6\x4\x7" }, { 'F', "\x7\x4\x6\x4\x4" }, { 'G', "\x3\x4\x5\x5\x3" }, { 'H', "\x5\x5\x7\x5\x5" },
        { 'I', "\x7\x2\x2\x2\x7" }, { 'J', "\x1\x1\x1\x5\x2" }, { 'K', "\x5\x5\x6\x5\x5" }, { 'L', "\x4\x4\x4\x4\x7" },
        { 'M', "\x5\x7\x7\x5\x5" }, { 'N', "\x6\x5\x5\x5\x5" }, { 'O', "\x2\x5\x5\x5\x2" }, { 'P', "\x6\x5\x6\x4\x4" },
        { 'Q', "\x2\x5\x5\x6\x3" }, { 'R', "\x6\x5\x6\x5\x5" }, { 'S', "\x3\x4\x2\x1\x6" }, { 'T', "\x7\x2\x2\x2\x2" },
        { 'U', "\x5\x5\x5\x5\x7" }, { 'V', "\x5\x5\x5\x5\x2" }, { 'W', "\x5\x5\x7\x7\x5" }, { 'X', "\x5\x5\x2\x5\x5" },
        { 'Y', "\x5\x5\x2\x2\x2" }, { 'Z', "\x7\x1\x2\x4\x7" }, { '0', "\x7\x5\x5\x5\x7" }, { '1', "\x2\x6\x2\x2\x7" },
        { '2', "\x6\x1\x2\x4\x7" }, { '3', "\x6\x1\x2\x1\x6" }, { '4', "\x5\x5\x7\x1\x1" }, { '5', "\x7\x4\x6\x1\x6" },
        { '6', "\x3\x4\x7\x5\x7" }, { '7', "\x7\x1\x2\x2\x2" }, { '8', "\x7\x5\x7\x5\x7" }, { '9', "\x7\x5\x7\x1\x6" },
        { '.', "\x0\x0\x0\x0\x2" }, { '-', "\x0\x0\x7\x0\x0" }, { '&', "\x2\x5\x2\x5\x3" }, { '/', "\x1\x1\x2\x4\x4" },
        { ':', "\x0\x2\x0\x2\x0" }, { '\'', "\x2\x2\x0\x0\x0" }, { '(', "\x1\x2\x2\x2\x1" }, { ')', "\x4\x2\x2\x2\x4" },
    };
    if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 32);
    for (size_t i = 0; i < sizeof k / sizeof k[0]; i++)
        if (k[i].c == ch) return k[i].g;
    return NULL;
}

static void label(Canvas *c, s32 x, s32 y, s32 scale, u32 rgb, const char *s)
{
    for (; *s; s++, x += 4 * scale) {
        const char *g = glyph(*s);
        if (!g) continue;
        for (int r = 0; r < 5; r++)
            for (int b = 0; b < 3; b++)
                if (g[r] >> (2 - b) & 1) fill(c, x + b * scale, y + r * scale, scale, scale, rgb);
    }
}

static void save(const Canvas *c, const char *name)
{
    char p[1024];
    snprintf(p, sizeof p, "%s/%s", s_out, name);
    if (rm_write_png(p, c->px, c->w, c->h)) printf("wrote %s (%ux%u)\n", p, c->w, c->h);
}

// --- the report -----------------------------------------------------------------------------------

typedef struct Layer { RmImage im; PortraitInfo info; bool ok, hit; double ms; } Layer;
typedef struct Row { s32 roster; s32 n; Layer l[PORTRAIT_MAX_COSTUMES]; } Row;
#define MAX_ROWS 128
static Row s_rows[MAX_ROWS];

static const char *game_name(s32 g) { return g == MGAME_MELEE ? "melee" : g == MGAME_BRAWL ? "brawl" : g == MGAME_SM4SH ? "sm4sh" : "ultimate"; }
// A game's render and cell portrait ids (portrait.c's art_ids).
static u32 render_id(s32 g, s32 kind, s32 c)
{
    return g == MGAME_MELEE ? UI_IMG_MELEE_RENDER(kind, c) : g == MGAME_BRAWL ? UI_IMG_BRAWL_RENDER(kind, c) : g == MGAME_SM4SH ? UI_IMG_SM4SH_RENDER(kind, c) : UI_IMG_ULT_RENDER(kind, c);
}
static u32 cell_id(s32 g, s32 kind)
{
    return g == MGAME_MELEE ? UI_IMG_MELEE_PORTRAIT(kind) : g == MGAME_BRAWL ? UI_IMG_BRAWL_PORTRAIT(kind) : g == MGAME_SM4SH ? UI_IMG_SM4SH_ICON(kind, 0) : UI_IMG_ULT_ICON(kind, 0);
}

static int cmp_f32(const void *a, const void *b)
{
    f32 x = *(const f32 *)a, y = *(const f32 *)b;
    return x < y ? -1 : x > y;
}

typedef struct Worst { f32 score; s32 game, roster, costume; u8 method; } Worst;
static Worst s_worst[1024];
static s32 s_nworst;

static void report_game(s32 game, bool rebuild, bool sheets, FILE *rep)
{
    s32 nrows = 0;
    double cold_ms = 0, hit_ms = 0;
    s32 ncold = 0, nhit = 0, nlayers = 0;
    s32 methods[8] = { 0 };
    for (s32 r = 0; r < s_content.nroster && nrows < MAX_ROWS; r++) {
        const SessionFighter *f = &s_content.roster[r];
        if (f->game != game || f->kind < 0 || (s_only && strcmp(s_only, f->label))) continue;
        s32 n = portrait_costumes(game, f->kind);
        if (n <= 0) continue;
        Row *row = &s_rows[nrows++];
        memset(row, 0, sizeof *row);
        row->roster = r;
        row->n = n;
        for (s32 c = 0; c < n; c++) {
            Layer *L = &row->l[c];
            if (rebuild) portrait_forget(game, f->kind, c);
            double t0 = now_ms();
            L->ok = portrait_load(game, f->kind, c, &L->im, &L->info, &L->hit);
            L->ms = now_ms() - t0;
            if (!L->ok) {
                fprintf(rep, "%s\t%s\t%d\tFAILED\n", game_name(game), f->label, (int)c);
                continue;
            }
            nlayers++;
            methods[L->info.method & 7]++;
            if (L->hit) hit_ms += L->ms, nhit++;
            else cold_ms += L->ms, ncold++;
            const PortraitInfo *pi = &L->info;
            fprintf(rep, "%s\t%s\t%d\t%s\t%.3f\t%.2f\t%s\t%.3f %.3f %.3f %.3f\t%.1f%s\n", game_name(game), f->label, (int)c,
                    portrait_method_name(pi->method), (double)pi->score, (double)pi->coverage, pi->flip ? "mirror" : "-",
                    (double)pi->crop.x0, (double)pi->crop.y0, (double)pi->crop.x1, (double)pi->crop.y1, L->ms, L->hit ? " hit" : "");
            if (s_nworst < 1024 && (pi->method == PORTRAIT_REGISTERED || pi->method == PORTRAIT_HEAD_RULE))
                s_worst[s_nworst++] = (Worst){ pi->score, game, r, c, pi->method };
        }
    }
    printf("%s: %d fighters, %d layers (registered %d, costume0 %d, silhouette %d, head rule %d); built %d in %.0f ms "
           "(%.1f ms each), cache hits %d in %.0f ms (%.2f ms each)\n",
           game_name(game), (int)nrows, (int)nlayers, (int)methods[PORTRAIT_REGISTERED], (int)methods[PORTRAIT_FROM_COSTUME0],
           (int)methods[PORTRAIT_SILHOUETTE_MAP], (int)methods[PORTRAIT_HEAD_RULE], (int)ncold, cold_ms, ncold ? cold_ms / ncold : 0.0,
           (int)nhit, hit_ms, nhit ? hit_ms / nhit : 0.0);
    // head rule constants: the registered crops relative to the silhouette (medians)
    {
        static f32 hf[2048], tf[2048];
        s32 k = 0;
        for (s32 i = 0; i < nrows; i++)
            for (s32 c = 0; c < s_rows[i].n; c++) {
                const Layer *L = &s_rows[i].l[c];
                if (!L->ok || L->info.method != PORTRAIT_REGISTERED || k >= 2048) continue;
                const SessionFighter *f = &s_content.roster[s_rows[i].roster];
                RmImage rend;
                u32 id = render_id(game, f->kind, c);
                if (!ui_art_load(id, false, &rend, NULL)) continue;
                RmFitRect bb;
                f32 top;
                if (rm_fit_silhouette(&rend, &bb, &top)) {
                    f32 ch = L->info.crop.y1 - L->info.crop.y0;
                    hf[k] = ch / (bb.y1 - top);
                    tf[k] = (L->info.crop.y0 - top) / ch;
                    k++;
                }
                rm_image_free(&rend);
            }
        if (k) {
            qsort(hf, (size_t)k, sizeof(f32), cmp_f32);
            qsort(tf, (size_t)k, sizeof(f32), cmp_f32);
            printf("%s: head rule from %d registered crops: h_frac median %.3f (quartiles %.3f %.3f), top_frac median %.3f\n",
                   game_name(game), (int)k, (double)hf[k / 2], (double)hf[k / 4], (double)hf[3 * k / 4], (double)tf[k / 2]);
        }
    }
    // agreement: a costume sharing costume 0's silhouette whose own portrait didn't register where
    // costume 0's did (Smash 4, Ultimate); crops widened for lack of render pixels
    for (s32 i = 0; i < nrows; i++)
        for (s32 c = 0; c < s_rows[i].n; c++) {
            const Layer *L = &s_rows[i].l[c];
            const char *nm = s_content.roster[s_rows[i].roster].label;
            if (L->ok && L->info.own > -1.0F && L->info.method == PORTRAIT_FROM_COSTUME0)
                printf("  disagree: %s costume %d: its own portrait scores %.3f at costume 0's place; costume 0's crop used\n", nm, (int)c,
                       (double)L->info.own);
            if (L->ok && L->info.widened) printf("  widened: %s costume %d (%s)\n", nm, (int)c, portrait_method_name(L->info.method));
        }
    if (sheets && nrows) {
        // contact sheet: a label column, then the costumes
        const s32 cw = 80, ch = 76, lw = 120;
        s32 maxc = 0;
        for (s32 i = 0; i < nrows; i++) maxc = s_rows[i].n > maxc ? s_rows[i].n : maxc;
        s32 per = 45;   // rows per sheet
        for (s32 part = 0; part * per < nrows; part++) {
            s32 n = nrows - part * per < per ? nrows - part * per : per;
            Canvas cv = canvas((u32)(lw + maxc * (cw + 2) + 2), (u32)(n * (ch + 2) + 2), 0x101018);
            for (s32 i = 0; i < n; i++) {
                const Row *row = &s_rows[part * per + i];
                s32 y = 2 + i * (ch + 2);
                label(&cv, 4, y + ch / 2 - 5, 2, 0xE0E0F0, s_content.roster[row->roster].label);
                for (s32 c = 0; c < row->n; c++) {
                    s32 x = lw + c * (cw + 2);
                    fill(&cv, x, y, cw, ch, 0x1E1E2E);
                    if (row->l[c].ok) blit_pm(&cv, &row->l[c].im, x, y, cw, ch);
                    u32 mc = row->l[c].info.method == PORTRAIT_HEAD_RULE ? 0xFF5050 : row->l[c].info.method == PORTRAIT_SILHOUETTE_MAP ? 0xFFB040 : 0;
                    if (mc) frame_rect(&cv, x, y, cw, ch, mc);
                }
            }
            char name[64];
            snprintf(name, sizeof name, "%s_sheet%s%d.png", game_name(game), part ? "_" : "", part ? (int)part + 1 : 0);
            if (!part) snprintf(name, sizeof name, "%s_sheet.png", game_name(game));
            save(&cv, name);
            free(cv.px);
        }
        // comparison: the game's portrait | our crop | the render with both rects
        const s32 bh = 120, pw = 126, rw = 110, per_row = 3, cellw = pw * 2 + rw + 16, cellh = bh + 16;
        s32 rows_per_sheet = 8, per_sheet = per_row * rows_per_sheet;
        for (s32 part = 0; part * per_sheet < nrows; part++) {
            s32 n = nrows - part * per_sheet < per_sheet ? nrows - part * per_sheet : per_sheet;
            Canvas cv = canvas((u32)(per_row * cellw), (u32)(((n + per_row - 1) / per_row) * cellh), 0x101018);
            for (s32 i = 0; i < n; i++) {
                const Row *row = &s_rows[part * per_sheet + i];
                const SessionFighter *f = &s_content.roster[row->roster];
                s32 x = (i % per_row) * cellw + 4, y = (i / per_row) * cellh + 12;
                char lab[64];
                snprintf(lab, sizeof lab, "%s %s %.2f", f->label, portrait_method_name(row->l[0].info.method), (double)row->l[0].info.score);
                label(&cv, x, y - 9, 1, 0xE0E0F0, lab);
                RmImage t, rend;
                u32 tid = cell_id(game, f->kind);
                u32 rid = render_id(game, f->kind, 0);
                fill(&cv, x, y, pw, bh, 0x1E1E2E);
                if (ui_art_load(tid, false, &t, NULL)) {
                    s32 tw = (s32)((f32)bh * (f32)t.w / (f32)t.h);
                    if (tw > pw) tw = pw;
                    blit_straight(&cv, &t, x + (pw - tw) / 2, y, tw, bh);
                    rm_image_free(&t);
                }
                fill(&cv, x + pw + 4, y, pw, bh, 0x1E1E2E);
                if (row->l[0].ok) blit_pm(&cv, &row->l[0].im, x + pw + 4, y, pw, bh);
                if (ui_art_load(rid, false, &rend, NULL) ||
                    (game == MGAME_SM4SH && ui_art_load(UI_IMG_SM4SH_PORTRAIT(f->kind, 0), false, &rend, NULL))) {
                    s32 rx = x + 2 * pw + 8, rh = (s32)((f32)rw * (f32)rend.h / (f32)rend.w);
                    if (rh > bh) rh = bh;
                    s32 rww = (s32)((f32)rh * (f32)rend.w / (f32)rend.h);
                    fill(&cv, rx, y, rww, rh, 0x2A2A3A);
                    blit_straight(&cv, &rend, rx, y, rww, rh);
                    const PortraitInfo *pi = &row->l[0].info;
                    frame_rect(&cv, rx + (s32)(pi->tmpl.x0 * (f32)rww), y + (s32)(pi->tmpl.y0 * (f32)rh), (s32)((pi->tmpl.x1 - pi->tmpl.x0) * (f32)rww),
                               (s32)((pi->tmpl.y1 - pi->tmpl.y0) * (f32)rh), 0x40FF40);
                    frame_rect(&cv, rx + (s32)(pi->crop.x0 * (f32)rww), y + (s32)(pi->crop.y0 * (f32)rh), (s32)((pi->crop.x1 - pi->crop.x0) * (f32)rww),
                               (s32)((pi->crop.y1 - pi->crop.y0) * (f32)rh), 0xFF40FF);
                    rm_image_free(&rend);
                }
            }
            char name[64];
            snprintf(name, sizeof name, "%s_compare_%d.png", game_name(game), (int)part + 1);
            save(&cv, name);
            free(cv.px);
        }
    }
    for (s32 i = 0; i < nrows; i++)
        for (s32 c = 0; c < s_rows[i].n; c++) rm_image_free(&s_rows[i].l[c].im);
}

static int cmp_worst(const void *a, const void *b)
{
    f32 x = ((const Worst *)a)->score, y = ((const Worst *)b)->score;
    return x < y ? -1 : x > y;
}

// --- the select screen ----------------------------------------------------------------------------

static GfxDevice *s_gfx;

static void save_frame(const char *name, u32 w, u32 h)
{
    u8 *px = malloc((size_t)w * h * 4);
    char p[1024];
    snprintf(p, sizeof p, "%s/%s", s_out, name);
    if (gfx_read_pixels(s_gfx, w, h, px)) {
        for (size_t i = 0; i < (size_t)w * h; i++) px[i * 4 + 3] = 255;
        if (rm_write_png(p, px, w, h)) printf("wrote %s (%ux%u)\n", p, w, h);
    }
    free(px);
}

// One frame of the select screen: P1 hovering one cell in its costume `costume`, P2 locked on another.
static void css_frame(Models *m, const UiDrawList *dl, u32 *w, u32 *h)
{
    gfx_frame_begin(s_gfx, w, h);
    gfx_clear(0.055F, 0.06F, 0.085F);
    models_frame(m, NULL);
    ui_render_draw(dl, *w, *h);
}

static int css_shots(u32 got, s32 effect_only, f64 at)
{
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    gfx_pre_window_setup();
    SDL_Window *win = SDL_CreateWindow("cssportraits", 1920, 1080, gfx_window_flags());
    if (!win) return 1;
    s_gfx = gfx_device_create(win, false);
    if (!s_gfx || !ui_render_init()) return 1;
    Models *m = models_create((got & (1u << MGAME_SSB64)) != 0);
    if (!m) return 1;
    models_install_ui_hooks(m);
    for (int i = 0; i < 3; i++) SDL_PumpEvents();
    // the screen: P1 (Ultimate) hovering Inkling's cell in its third costume, P2 locked on Fox
    static MenuState ms;
    static UiDrawList dl;
    css_open(&ms, &s_content);
    s32 g = got & (1u << MGAME_ULTIMATE) ? MGAME_ULTIMATE : got & (1u << MGAME_SM4SH) ? MGAME_SM4SH : MGAME_BRAWL;
    s32 hover = session_cell_find_in(&s_content, "inkling", g), lock = session_cell_find_in(&s_content, "fox", g);
    if (hover < 0) hover = 3;
    if (lock < 0) lock = 1;
    for (s32 p = 0; p < 2; p++) {
        ms.active[p] = 1;
        UiRect r = css_cell_rect(&ms, &s_content, p ? lock : hover);
        ms.active[p] = 1, ms.game[p] = (u8)g, ms.costume[p] = (s8)(p ? 1 : 2);
        ms.cursor_x[p] = r.x + r.w * 0.5F, ms.cursor_y[p] = r.y + r.h * 0.5F;
        ms.pick[p] = (s16)(p ? lock : hover);
    }
    ms.ready[1] = 1, ms.hover = 1;
    PadFrame in[UI_MAX_PLAYERS];
    memset(in, 0, sizeof in);
    dl.count = 0;
    css_step(&ms, &s_content, in, &dl, 0);
    u32 w = 0, h = 0;
    for (s32 fx = 0; fx < MODELS_PORTRAIT_EFFECTS; fx++) {
        if (effect_only >= 0 && fx != effect_only) continue;
        models_set_portraits(m, fx, false);
        // frames until every layer the screen asks for is on the GPU (cold: built on the worker)
        double t0 = now_ms();
        s32 frames = 0;
        models_set_portrait_clock(m, -1.0);
        for (; frames < 200000; frames++) {
            css_frame(m, &dl, &w, &h);
            gfx_frame_submit(s_gfx);
            SDL_PumpEvents();
            if (frames > 2 && models_portraits_pending(m) == 0) break;
        }
        ModelsStats st = models_stats(m);
        printf("effect %s: all layers on the GPU after %d frames, %.0f ms (%.2f ms a frame); %u arrays, %u layers, %.1f MB of portraits\n",
               kPortraitEffectNames[fx], (int)frames, now_ms() - t0, frames ? (now_ms() - t0) / frames : 0.0, st.portrait_arrays, st.portrait_layers,
               (double)st.portrait_bytes / 1048576.0);
        static const double kAt[] = { 0.0, 0.8, 1.9 };
        for (int k = 0; k < 3; k++) {
            if (at >= 0.0 && k) break;
            f64 t = at >= 0.0 ? at : kAt[k];
            models_set_portrait_clock(m, t);
            css_frame(m, &dl, &w, &h);
            char name[96];
            snprintf(name, sizeof name, "css_%d_%s_t%.1f.png", (int)fx, kPortraitEffectNames[fx], t);
            for (char *c = name; *c; c++)
                if (*c == ' ') *c = '_';
            save_frame(name, w, h);
            gfx_frame_submit(s_gfx);
        }
    }
    // the games' own cell art, for comparison
    models_set_portraits(m, MODELS_PORTRAIT_OFF, true);
    css_frame(m, &dl, &w, &h);
    css_frame(m, &dl, &w, &h);
    save_frame("css_game_art.png", w, h);
    gfx_frame_submit(s_gfx);
    models_destroy(m);
    gfx_device_destroy(s_gfx);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}

int main(int argc, char **argv)
{
    GameDataPaths paths;
    memset(&paths, 0, sizeof paths);
    u32 want = (1u << MGAME_MELEE) | (1u << MGAME_BRAWL) | (1u << MGAME_SM4SH) | (1u << MGAME_ULTIMATE);
    bool rebuild = false, sheets = true, css = false, report = true;
    s32 effect = -1;
    f64 at = -1.0;
    for (int i = 1; i < argc; i++) {
        if (sm_cache_arg(argc, argv, &i) || gamedata_arg(&paths, argc, argv, &i)) continue;
        if (!strcmp(argv[i], "--games") && i + 1 < argc) want = gamedata_parse_games(argv[++i]);
        else if (!strcmp(argv[i], "--out") && i + 1 < argc) s_out = argv[++i];
        else if (!strcmp(argv[i], "--rebuild")) rebuild = true;
        else if (!strcmp(argv[i], "--no-sheets")) sheets = false;
        else if (!strcmp(argv[i], "--fighter") && i + 1 < argc) s_only = argv[++i];
        else if (!strcmp(argv[i], "--css")) css = true;
        else if (!strcmp(argv[i], "--no-report")) report = false;
        else if (!strcmp(argv[i], "--at") && i + 1 < argc) at = atof(argv[++i]);
        else if (!strcmp(argv[i], "--portraits") && i + 1 < argc) s_params = argv[++i];
        else if (!strcmp(argv[i], "--effect") && i + 1 < argc) {
            const char *e = argv[++i];
            effect = !strcmp(e, "off") ? 0 : !strcmp(e, "hue") ? 1 : !strcmp(e, "skins") ? 2 : !strcmp(e, "glow") ? 3 : !strcmp(e, "all") ? 4 : -1;
        }
        else {
            fprintf(stderr, "usage: cssportraits [--games melee,brawl,sm4sh,ultimate] [--out DIR] [--rebuild] [--no-sheets] [--fighter LABEL] [--portraits FILE] "
                            "[--css [--effect off|hue|skins|glow|all] [--at SECONDS]] [--no-report] " GAMEDATA_USAGE
                            " " SM_CACHE_USAGE "\n");
            return 2;
        }
    }
    char err[256];
    if (manifest_load(&s_manifest, SM_SOURCE_DIR "/data/fighters.toml", err, sizeof err)) fprintf(stderr, "manifest: %s\n", err);
    u32 got = gamedata_open(&paths, want);
    if (!got || session_content_load(&s_content, &s_manifest, got, err, sizeof err)) {
        fprintf(stderr, "cssportraits: no game data (%s)\n", err);
        return 1;
    }
    {   // the crop parameters (portraitparams.h), naming the fighters by the content's ids
        static PortraitParams pp;
        if (portrait_params_load(&pp, s_params, err, sizeof err)) fprintf(stderr, "portraits: %s: %s (the defaults)\n", s_params, err);
        portrait_params_set(&pp);
        models_bind_portrait_ids(&s_content);
    }
    rm_mkdirs(s_out);
    if (report) {
        char rp[1024];
        snprintf(rp, sizeof rp, "%s/report.txt", s_out);
        FILE *rep = fopen(rp, "w");
        if (!rep) return 1;
        fprintf(rep, "game\tfighter\tcostume\tmethod\tscore\tcoverage\tmirror\tcrop x0 y0 x1 y1\tms\n");
        for (s32 g = MGAME_MELEE; g <= MGAME_ULTIMATE; g++)
            if (got & (1u << g)) report_game(g, rebuild, sheets, rep);
        fclose(rep);
        qsort(s_worst, (size_t)s_nworst, sizeof s_worst[0], cmp_worst);
        printf("worst 10 fighters (their lowest layer's registration score; for a head-rule layer, what registration managed "
               "before falling back):\n");
        for (s32 i = 0, shown = 0; i < s_nworst && shown < 10; i++) {
            bool seen = false;
            for (s32 k = 0; k < i; k++) seen |= s_worst[k].game == s_worst[i].game && s_worst[k].roster == s_worst[i].roster;
            if (seen) continue;
            shown++;
            printf("  %.3f  %-8s %-20s costume %d  %s\n", (double)s_worst[i].score, game_name(s_worst[i].game),
                   s_content.roster[s_worst[i].roster].label, (int)s_worst[i].costume, portrait_method_name(s_worst[i].method));
        }
        printf("report: %s\n", rp);
    }
    if (css) return css_shots(got, effect, at);
    return 0;
}
