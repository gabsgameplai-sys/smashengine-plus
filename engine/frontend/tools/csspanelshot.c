// csspanelshot — the character select's fighter panel for Brawl, Smash 4 and Ultimate (models.c
// css_scene: the live model on SSB64's turntable, its taunt once picked) and the background importer
// behind it (importer.h), through the app's own model cache and UI renderer (FRONTEND §3.5, §3.6).
// Opens a small window for the GL context.
//
//   csspanelshot --out DIR [--games brawl,sm4sh,ultimate] [--fighters mario,fox,...] [--sheets] [--measure] [--costumes] [--stress SECONDS]
//                [--library FILE] [--costume K] [GAMEDATA_USAGE] [--cache-dir DIR | --no-cache]
//
// --library FILE: the game library's list (library.h) the content comes from. --costume K: the panel's costume.
//
// --sheets (default): per game and fighter, DIR/<game>_<id>.png, a contact sheet of the panel through
//   a script: its first frame (the art: the placeholder while the model imports), then hovered
//   (turning) for 60 frames, picked at frame 60 (the spin to the front, the taunt, back to the wait
//   loop), a frame every SHEET_STEP.
// --measure: DIR/measure.txt (and stdout): per game, cold hover-to-visible latency (the panel's first
//   request to its first frame with the model), the worst main-thread frame while cycling costumes
//   every 4 frames, with the importer and without (--sync behaviour: every import inside the frame),
//   and the match start (START to everything ready) with the select screen's prefetch, without it,
//   and synchronous. Cold means not in this process's model cache; the import cache on disk
//   (sm_cache.h: art, Ultimate's extracted files) is as warm as the last run left it.
//
// --costumes: SSB64 and Melee (--games ssb64,melee): per fighter 
//   DIR/<game>_costumes_<id>.png, every costume the content gives it in a row.
// --stress S: S seconds of every game at once (panels, art, match builds; --games all), for ThreadSanitizer.
// --grid [--tag NAME]: per game, DIR/grid_<game>[_NAME]_<page>.png, every fighter of it in costume --costume (grid()),
//   with --theme the roster under its [[costume]] rules.
// --theme DIR: the panels drawn under a theme folder's [[costume]] rules (FRONTEND §3.18: the fighters' texture
//   labels import with them, built into the import cache the first time).
// DIR is usually outside the repo (extracted game art may be committed in the repo).
#include <SDL3/SDL.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "assetjobs.h"
#include "brawl_model.h"
#include "gamedata.h"
#include "gfx.h"
#include "library.h"
#include "importer.h"
#include "mesh.h"
#include "melee_model.h"
#include "sm4sh_fighters.h"
#include "sm4sh_model.h"
#include "ult_fighters.h"
#include "mesh.h"
#include "models.h"
#include "rm_png.h"
#include "sm_cache.h"
#include "theme.h"
#include "ui_render.h"

#define SHEET_STEP 12
#define SHEET_CELLS 30
#define SHEET_COLS 6
#define FRAME_MS (1000.0 / 60.0)

static GfxDevice *s_gfx;
static const char *s_out;
static FILE *s_log;
static SessionContent s_content;
static Manifest s_manifest;
static FSession s_view;    // only its content: what models.c resolves costumes and mod fighters against
static s32 s_costume;

static void say(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void say(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    if (s_log) {
        va_start(ap, fmt);
        vfprintf(s_log, fmt, ap);
        va_end(ap);
    }
    fflush(stdout);
}

// The panel as ui/css.c emits it for player `port`: its colour, the art (the placeholder), the model scene.
#define PANEL_X 12.0F
#define PANEL_Y 60.0F
#define PANEL_W 74.0F
#define PANEL_H 48.0F

static Models *s_models;

static bool s_have_theme;   // --theme: its [[costume]] rules, the panels on the theme costume
static void panel_dl(UiDrawList *dl, s32 game, s32 kind, s32 costume, s32 port, bool selected, f32 x)
{
    const u32 cell = ui_rgba(30, 30, 46, 255);
    u32 art = game == MGAME_SSB64 ? 0   // SSB64 has no renders: the model alone
              : game == MGAME_BRAWL ? UI_IMG_BRAWL_RENDER(kind, costume)
              : game == MGAME_SM4SH ? UI_IMG_SM4SH_PORTRAIT(kind, costume)
                                    : UI_IMG_ULT_PORTRAIT(kind, costume);
    u32 scene = game == MGAME_SSB64 ? UI_MODEL_CSS_FIGHTER
                : game == MGAME_BRAWL ? UI_MODEL_BRAWL_CSS_FIGHTER : game == MGAME_SM4SH ? UI_MODEL_SM4SH_CSS_FIGHTER : UI_MODEL_ULT_CSS_FIGHTER;
    uidl_rect(dl, x, PANEL_Y, PANEL_W, PANEL_H, cell);
    if (art) uidl_image_backdrop(dl, x + 1.0F, PANEL_Y + 1.0F, PANEL_W - 2.0F, PANEL_H - 1.0F, art, ui_rgba(255, 255, 255, 255), cell);
    uidl_model(dl, x, PANEL_Y, PANEL_W, PANEL_H, scene,
               (u32)(u8)kind | (u32)(u8)costume << 8 | (u32)port << 16 |
                   (u32)((selected ? UI_MODELF_SELECTED : 0) | (s_have_theme ? UI_MODELF_THEME : 0)) << 24, cell,   // (--theme: the theme costume)
               kind > 255 ? UI_MODEL_KIND_EXT | (u32)kind : 0);
}

// A fighter's kind in a game by its canonical id; `any`: also one the select screen doesn't offer
// yet (the model imports all the same: Olimar, the Ice Climbers).
static s32 fighter_kind(s32 game, const char *id, bool any)
{
    s32 cell = session_cell_find_in(&s_content, id, game);
    s32 e = cell >= 0 ? session_cell_entry(&s_content, cell, game) : -1;
    return e >= 0 && (any || s_content.roster[e].ok) ? s_content.roster[e].kind : -1;
}

static Theme s_theme;            // --theme

typedef struct Ctx {
    Models *m;
    Importer *imp;
    f64 clock;
    u32 w, h;
    bool paced;
} Ctx;

static Ctx ctx_new(bool async)
{
    Ctx c;
    memset(&c, 0, sizeof c);
    c.m = models_create((s_content.games & (1u << MGAME_SSB64)) != 0);
    models_install_ui_hooks(c.m);
    if (async) {
        c.imp = importer_create(2);
        models_set_importer(c.m, c.imp);
    }
    models_set_clock(c.m, 0.0);
    if (s_have_theme) models_set_costume_theme(c.m, s_theme.def.costume, s_theme.def.ncostume);
    return c;
}

static void ctx_free(Ctx *c)
{
    importer_destroy(c->imp);
    models_destroy(c->m);
    c->m = NULL, c->imp = NULL;
}

// One app frame: deliver, upload within 3 ms, draw the list. Returns the frame's main-thread ms
// (without the swap), *drew whether a model scene drew.
static f64 frame(Ctx *c, const UiDrawList *dl, bool *drew, bool submit)
{
    f64 t0 = importer_now_ms();
    GfxFrameResult r = gfx_frame_begin(s_gfx, &c->w, &c->h);
    if (r != GFX_FRAME_OK) return 0.0;
    gfx_clear(0.055F, 0.06F, 0.085F);
    models_set_clock(c->m, c->clock);
    models_frame(c->m, &s_view);
    if (c->imp) importer_pump(c->imp, 10, 0.0);
    models_pump(c->m, 3.0);
    ui_render_draw(dl, c->w, c->h);
    f64 ms = importer_now_ms() - t0;
    if (drew) *drew = models_stats(c->m).draws > 0;
    if (submit) gfx_frame_submit(s_gfx);
    c->clock += FRAME_MS;
    // Measurements run at the app's 60 Hz (what the stale-request frames and the budgets assume).
    if (c->paced)
        while (importer_now_ms() - t0 < FRAME_MS) SDL_DelayPrecise(200000);
    return ms;
}

// --- sheets -----------------------------------------------------------------------------------------

static void crop(const u8 *px, u32 w, u32 h, f32 ux, f32 uy, f32 uw, f32 uh, u8 *out, u32 ow, u32 oh)
{
    f32 sx = (f32)w / UI_SPACE_W, sy = (f32)h / UI_SPACE_H;
    for (u32 y = 0; y < oh; y++)
        for (u32 x = 0; x < ow; x++) {
            u32 X = (u32)((ux + uw * ((f32)x + 0.5F) / (f32)ow) * sx), Y = (u32)((uy + uh * ((f32)y + 0.5F) / (f32)oh) * sy);
            if (X >= w) X = w - 1;
            if (Y >= h) Y = h - 1;
            memcpy(out + ((size_t)y * ow + x) * 4, px + ((size_t)Y * w + X) * 4, 4);
            out[((size_t)y * ow + x) * 4 + 3] = 255;
        }
}

static void sheet(Ctx *c, s32 game, const char *gname, const char *id)
{
    s32 kind = fighter_kind(game, id, true);
    if (kind < 0) {
        printf("  %s %s: not in this game\n", gname, id);
        return;
    }
    const u32 cw = 296, ch = 192;   // a panel at 4x the UI space
    u32 sw = cw * SHEET_COLS, sh = ch * ((SHEET_CELLS + SHEET_COLS - 1) / SHEET_COLS);
    u8 *out = calloc((size_t)sw * sh, 4), *px = NULL, *tile = malloc((size_t)cw * ch * 4), *last = calloc((size_t)cw * ch, 4);
    UiDrawList *dl = calloc(1, sizeof *dl);
    s32 port = 0, costume = s_costume, cell = 0, f = 0;
    s_models = c->m;
    bool ready = false;
    f64 t_first = importer_now_ms();
    for (s32 guard = 0; cell < SHEET_CELLS && guard < 5000; guard++) {
        bool selected = ready && f >= 60;
        dl->count = 0;
        panel_dl(dl, game, kind, costume, port, selected, PANEL_X);
        bool drew = false;
        if (ready) c->clock = f * FRAME_MS;   // the script's clock starts with the model
        frame(c, dl, &drew, false);
        px = realloc(px, (size_t)c->w * c->h * 4);
        bool got = gfx_read_pixels(s_gfx, c->w, c->h, px);
        if (got) crop(px, c->w, c->h, PANEL_X, PANEL_Y, PANEL_W, PANEL_H, tile, cw, ch);
        gfx_frame_submit(s_gfx);
        if (!ready && drew) {
            // The first cell is the last frame before the model: the art, the placeholder.
            for (u32 y = 0; y < ch; y++) memcpy(out + (size_t)y * sw * 4, last + (size_t)y * cw * 4, (size_t)cw * 4);
            cell = 1;
            ready = true;
            f = 0;
            say("  %s %s: drawn %.0f ms after the first request\n", gname, id, importer_now_ms() - t_first);
            continue;
        }
        if (!ready) {
            if (got) memcpy(last, tile, (size_t)cw * ch * 4);
            SDL_Delay(1);
            continue;
        }
        if (got && f % SHEET_STEP == 0) {
            u32 cx = (u32)(cell % SHEET_COLS) * cw, cy = (u32)(cell / SHEET_COLS) * ch;
            for (u32 y = 0; y < ch; y++) memcpy(out + (((size_t)(cy + y) * sw) + cx) * 4, tile + (size_t)y * cw * 4, (size_t)cw * 4);
            cell++;
        }
        f++;
    }
    char path[1024];
    snprintf(path, sizeof path, "%s/%s_%s.png", s_out, gname, id);
    rm_write_png(path, out, sw, sh);
    printf("wrote %s\n", path);
    free(out), free(px), free(dl), free(tile), free(last);
}

// --- costume rows (--costumes): SSB64 and Melee ---------
// Per fighter, DIR/<game>_costumes_<id>.png: every costume the content gives it (the game's own, then the
// active packs'), one cell each, through the app's model cache: SSB64's select-screen panel scene (its
// live model on the turntable), Melee's demo pose (models_draw_melee_fighter_rect: the select screen
// shows renders, so the posed model stands in), 30 frames into the motion.
static void costume_row(Ctx *c, s32 game, const char *gname, const char *id)
{
    s32 kind = fighter_kind(game, id, true);
    s32 cell = session_cell_find_in(&s_content, id, game);
    s32 e = cell >= 0 ? session_cell_entry(&s_content, cell, game) : -1;
    if (kind < 0 || e < 0) {
        printf("  %s %s: not in this game\n", gname, id);
        return;
    }
    s32 nc = s_content.roster[e].ncostumes;
    const u32 cw = 148, ch = 192;
    u32 sw = cw * (u32)(nc ? nc : 1), sh = ch;
    u8 *out = calloc((size_t)sw * sh, 4), *px = NULL, *tile = malloc((size_t)cw * ch * 4);
    UiDrawList *dl = calloc(1, sizeof *dl);
    s_models = c->m;
    s32 drawn = 0;
    for (s32 k = 0; k < nc; k++) {
        bool got_one = false;
        for (s32 guard = 0; guard < 600 && !got_one; guard++) {
            dl->count = 0;
            if (game == MGAME_SSB64) panel_dl(dl, game, kind, k, 0, false, PANEL_X);
            bool drew = false;
            frame(c, dl, &drew, false);
            if (game == MGAME_MELEE) {
                f32 sx = (f32)c->w / UI_SPACE_W, sy = (f32)c->h / UI_SPACE_H;
                s32 pw = (s32)(PANEL_W * 0.5F * sx), ph = (s32)(PANEL_H * sy);
                drew = models_draw_melee_fighter_rect(c->m, kind, k, MELEE_DEMO_WIN1, 30.0F, 0.0F, 1.0F, (s32)(PANEL_X * sx),
                                                      (s32)c->h - (s32)((PANEL_Y + PANEL_H) * sy), pw, ph);
                mesh_viewport_reset(c->w, c->h);
            }
            px = realloc(px, (size_t)c->w * c->h * 4);
            if (drew && guard > 2 && gfx_read_pixels(s_gfx, c->w, c->h, px)) {
                crop(px, c->w, c->h, PANEL_X, PANEL_Y, game == MGAME_MELEE ? PANEL_W * 0.5F : PANEL_W * 0.5F + 18.0F, PANEL_H, tile, cw, ch);
                for (u32 y = 0; y < ch; y++) memcpy(out + (((size_t)y * sw) + (size_t)k * cw) * 4, tile + (size_t)y * cw * 4, (size_t)cw * 4);
                got_one = true;
                drawn++;
            }
            gfx_frame_submit(s_gfx);
            if (!got_one) SDL_Delay(1);
        }
    }
    char path[1024];
    snprintf(path, sizeof path, "%s/%s_costumes_%s.png", s_out, gname, id);
    for (char *q = strrchr(path, '/'); q && *q; q++)
        if (*q == ':') *q = '_';
    rm_write_png(path, out, sw, sh);
    printf("wrote %s (%d of %d costumes drawn)\n", path, (int)drawn, (int)nc);
    free(out), free(px), free(dl), free(tile);
}


// --- roster grids (--grid): every fighter of a game, for looking at a theme's recolour ---------------------
// DIR/grid_<game>[_<tag>]_<page>.png: the game's vanilla fighters, GRID_COLS a
// row, GRID_ROWS rows a page, costume --costume, each through the app's model cache as the menus draw it: Brawl's,
// Melee's, Smash 4's and Ultimate's demo pose in a rect (their wait or select motion), SSB64's select-screen panel
// scene; recoloured by --theme's rules (FRONTEND §3.18).
static s32 GRID_COLS = 8, GRID_ROWS = 3, GRID_CW = 220, GRID_CH = 300;   // --grid-layout COLSxROWS@WxH
static const char *s_tag;
static const char *s_grid_only;   // --grid-only a,b: those fighters (canonical ids) only

static bool grid_cell(Ctx *c, s32 game, s32 kind, s32 costume, u8 *tile)
{
    UiDrawList *dl = calloc(1, sizeof *dl);
    bool got = false;
    u8 *px = NULL;
    for (s32 guard = 0; guard < 900 && !got; guard++) {
        dl->count = 0;
        if (game == MGAME_SSB64) panel_dl(dl, game, kind, costume, 0, false, PANEL_X);
        bool drew = false;
        frame(c, dl, &drew, false);
        s32 py = (s32)c->h - GRID_CH;
        f32 t = 20.0F;
        switch (game) {
        case MGAME_BRAWL: drew = models_draw_brawl_fighter_rect(c->m, kind, costume, BRAWL_DEMO_WAIT, t, 0.0F, 1.0F, 0, py, GRID_CW, GRID_CH); break;
        case MGAME_MELEE: drew = models_draw_melee_fighter_rect(c->m, kind, costume, MELEE_DEMO_SELECTED_WAIT, t, 0.0F, 1.0F, 0, py, GRID_CW, GRID_CH); break;
        case MGAME_SM4SH:
            drew = kind >= 0 && kind < SM4SH_NKINDS_V117 &&
                   models_draw_sm4sh_demo_rect(c->m, kSm4shKindNamesV117[kind], costume, SM4SH_DEMO_WAIT, t, 0.0F, 1.0F, 0, py, GRID_CW, GRID_CH);
            break;
        case MGAME_ULTIMATE:
            drew = kind >= 0 && kind < ULT_NKINDS && models_draw_ult_fighter_rect(c->m, kUltKindNames[kind], costume, "wait", t, 0.0F, 1.0F, 0, py, GRID_CW, GRID_CH);
            break;
        default: break;
        }
        mesh_viewport_reset(c->w, c->h);
        px = realloc(px, (size_t)c->w * c->h * 4);
        if (drew && guard > 2 && gfx_read_pixels(s_gfx, c->w, c->h, px)) {
            if (game == MGAME_SSB64) {
                crop(px, c->w, c->h, PANEL_X, PANEL_Y, PANEL_W * 0.5F + 18.0F, PANEL_H, tile, GRID_CW, GRID_CH);
            } else {
                for (u32 y = 0; y < (u32)GRID_CH; y++) memcpy(tile + (size_t)y * GRID_CW * 4, px + (size_t)y * c->w * 4, (size_t)GRID_CW * 4);
                for (u32 i = 0; i < (u32)GRID_CW * GRID_CH; i++) tile[i * 4 + 3] = 255;
            }
            got = true;
        }
        gfx_frame_submit(s_gfx);
        if (!got) SDL_Delay(1);
    }
    free(px), free(dl);
    return got;
}

static void grid(Ctx *c, s32 game, const char *gname)
{
    s_models = c->m;
    s32 kinds[SESSION_MAX_ROSTER], nk = 0;
    if (s_grid_only) {
        char buf[1024];
        snprintf(buf, sizeof buf, "%s", s_grid_only);
        for (char *t = strtok(buf, ","); t; t = strtok(NULL, ",")) {
            s32 k = fighter_kind(game, t, true);
            if (k >= 0) kinds[nk++] = k;
        }
    } else {
        for (s32 e = 0; e < s_content.nroster; e++) {
            const SessionFighter *f = &s_content.roster[e];
            if (f->game != game || !f->avail) continue;
            kinds[nk++] = f->kind;
        }
    }
    const u32 per = (u32)(GRID_COLS * GRID_ROWS), sw = (u32)(GRID_CW * GRID_COLS), sh = (u32)(GRID_CH * GRID_ROWS);
    u8 *tile = malloc((size_t)GRID_CW * GRID_CH * 4);
    for (s32 page = 0; page * (s32)per < nk; page++) {
        u8 *out = calloc((size_t)sw * sh, 4);
        for (size_t q = 0; q < (size_t)sw * sh; q++) out[q * 4 + 3] = 255;
        s32 drawn = 0, n = 0;
        for (s32 i = page * (s32)per; i < nk && i < (page + 1) * (s32)per; i++, n++) {
            if (!grid_cell(c, game, kinds[i], s_costume, tile)) continue;
            drawn++;
            u32 cx = (u32)((n % GRID_COLS) * GRID_CW), cy = (u32)((n / GRID_COLS) * GRID_CH);
            for (u32 y = 0; y < (u32)GRID_CH; y++) memcpy(out + (((size_t)(cy + y) * sw) + cx) * 4, tile + (size_t)y * GRID_CW * 4, (size_t)GRID_CW * 4);
        }
        char path[1024];
        snprintf(path, sizeof path, "%s/grid_%s%s%s_%d.png", s_out, gname, s_tag ? "_" : "", s_tag ? s_tag : "", (int)page);
        rm_write_png(path, out, sw, sh);
        printf("wrote %s (%d of %d fighters drawn)\n", path, (int)drawn, (int)n);
        free(out);
    }
    free(tile);
}

// --- measurements --------------------------------------------------------------------------------------

static int cmp_f64(const void *a, const void *b)
{
    f64 x = *(const f64 *)a, y = *(const f64 *)b;
    return x < y ? -1 : x > y;
}

// Cold hover-to-visible: a fresh cache, each fighter's first costume hovered until it draws.
static void measure_hover(s32 game, const char *gname, const char *const *ids, s32 n)
{
    Ctx c = ctx_new(true);
    c.paced = true;
    UiDrawList *dl = calloc(1, sizeof *dl);
    f64 sum = 0.0, worst = 0.0;
    s32 got = 0;
    for (s32 i = 0; i < n; i++) {
        s32 kind = fighter_kind(game, ids[i], false);
        if (kind < 0) continue;
        f64 t0 = importer_now_ms(), wf = 0.0;
        s32 frames = 0;
        bool drew = false;
        while (!drew && importer_now_ms() - t0 < 20000.0) {
            dl->count = 0;
            panel_dl(dl, game, kind, 0, 0, false, PANEL_X);
            f64 ms = frame(&c, dl, &drew, true);
            if (ms > wf) wf = ms;
            frames++;
        }
        f64 lat = importer_now_ms() - t0;
        say("  %-8s %-14s hover->visible %6.1f ms (%3d frames, worst frame %.2f ms)\n", gname, ids[i], lat, frames, wf);
        sum += lat, got++;
        if (lat > worst) worst = lat;
    }
    if (got) say("  %-8s hover->visible: mean %.1f ms, worst %.1f ms over %d fighters\n", gname, sum / got, worst, got);
    free(dl);
    ctx_free(&c);
}

// Cycling costumes every 4 frames across the fighters: the main thread's frame times. mode 0: the art only,
// synchronously (the panel before the 3D model); 1: the model synchronously; 2: the model with the importer.
static void measure_cycle(s32 game, const char *gname, const char *const *ids, s32 n, s32 mode)
{
    bool async = mode == 2;
    Ctx c = ctx_new(async);
    c.paced = true;
    UiDrawList *dl = calloc(1, sizeof *dl);
    enum { FRAMES = 240 };
    f64 t[FRAMES];
    s32 kinds[16], nk = 0;
    for (s32 i = 0; i < n && nk < 16; i++)
        if ((kinds[nk] = fighter_kind(game, ids[i], false)) >= 0) nk++;
    if (!nk) return;
    for (s32 f = 0; f < FRAMES; f++) {
        s32 k = kinds[(f / 16) % nk], costume = (f / 4) % 4;
        dl->count = 0;
        panel_dl(dl, game, k, costume, 0, false, PANEL_X);
        if (mode == 0) dl->count--;   // (the model scene is the last command)
        t[f] = frame(&c, dl, NULL, true);
    }
    f64 sum = 0.0;
    for (s32 f = 0; f < FRAMES; f++) sum += t[f];
    qsort(t, FRAMES, sizeof t[0], cmp_f64);
    ModelsStats st = models_stats(c.m);
    say("  %-8s cycling costumes (%s): worst frame %6.2f ms, p99 %6.2f, p90 %5.2f, mean %5.2f; cache %.0f MB in %u models\n", gname,
        mode == 0 ? "art only, before" : async ? "3D, importer" : "3D, synchronous", t[FRAMES - 1], t[FRAMES * 99 / 100], t[FRAMES * 9 / 10], sum / FRAMES,
        (double)(async ? st.cache_bytes : st.gpu_bytes) / 1048576.0, st.fighters);
    free(dl);
    ctx_free(&c);
}

static const MatchAssets *cache_assets(void *user, const MatchKey *k)
{
    AssetEntry *e = asset_cache_get(user, k, false);
    return e ? e->assets : NULL;
}

// Lock two fighters in (their panels drawn, as the select screen would), wait `lock_ms`, START, and
// time START to everything the match needs (its assets and models). mode 0: prefetch, 1: none, 2:
// synchronous (no importer: every import inside the frame, as before).
static void measure_start(s32 game, const char *gname, const char *a_id, const char *b_id, s32 mode, f64 lock_ms)
{
    s32 ka = fighter_kind(game, a_id, false), kb = fighter_kind(game, b_id, false);
    if (ka < 0 || kb < 0 || s_content.default_stage[game] < 0) return;
    Ctx c = ctx_new(mode != 2);
    c.paced = true;
    models_set_budget(c.m, (size_t)384 << 20, mode == 0);
    AssetCache *cache = calloc(1, sizeof *cache);
    asset_cache_init(cache, true);
    if (c.imp) asset_jobs_install(cache, c.imp);
    FSession *s = calloc(1, sizeof *s);
    fsession_init(s, &s_content, (FSessionAssets){ cache_assets, cache }, 1u);
    MenuState *ms = &s->st.menus;
    s32 cells[2] = { session_cell_find_in(&s_content, a_id, game), session_cell_find_in(&s_content, b_id, game) };
    for (s32 i = 0; i < 2; i++) ms->active[i] = ms->ready[i] = 1, ms->pick[i] = (s16)cells[i], ms->game[i] = (u8)game, ms->costume[i] = (s8)i;
    ms->stage = (s16)s_content.default_stage[game];
    UiDrawList *dl = calloc(1, sizeof *dl);
    f64 t0 = importer_now_ms(), worst = 0.0;
    // locked in: the panels show the fighters, the prefetch (mode 0) asks for the match
    while (importer_now_ms() - t0 < lock_ms) {
        dl->count = 0;
        if (mode != 2) { // (before, these panels showed only their art: no model imported before START)
            panel_dl(dl, game, ka, 0, 0, true, PANEL_X);
            panel_dl(dl, game, kb, 1, 1, true, PANEL_X + 80.0F);
        }
        if (mode == 0) {
            models_prefetch(c.m, s);
            MatchDesc d = fsession_desc_from_menus(s);
            MatchKey k = fsession_match_key(&s_content, &d);
            asset_cache_want(cache, &k, true);
        }
        f64 ms_ = frame(&c, dl, NULL, true);
        if (ms_ > worst) worst = ms_;
    }
    MatchDesc d = fsession_desc_from_menus(s);
    fsession_start_loading(s, &d);
    MatchKey k = fsession_match_key(&s_content, &d);
    f64 ts = importer_now_ms(), worst_load = 0.0;
    bool ready = false;
    u32 done = 0, total = 0;
    while (!ready && importer_now_ms() - ts < 60000.0) {
        f64 f0 = importer_now_ms();
        bool assets = asset_cache_want(cache, &k, true) != NULL;
        bool models = models_match_ready(c.m, s, &done, &total);
        ready = assets && models;
        dl->count = 0;
        f64 ms_ = frame(&c, dl, NULL, true) + (importer_now_ms() - f0);
        if (ms_ > worst_load) worst_load = ms_;
    }
    f64 wait = importer_now_ms() - ts;
    static const char *const kMode[] = { "prefetch", "no prefetch", "synchronous" };
    say("  %-8s match start %-11s: ready %7.1f ms after START (LOADING is 500 ms: held %6.1f ms); worst frame %6.1f ms locked, "
        "%6.1f ms loading\n",
        gname, kMode[mode], wait, wait > 500.0 ? wait - 500.0 : 0.0, worst, worst_load);
    free(dl);
    free(s);
    importer_destroy(c.imp);
    c.imp = NULL;
    asset_jobs_uninstall(cache);
    asset_cache_free(cache);
    free(cache);
    ctx_free(&c);
}

// Every game at once (the TSan run): three panels on the three asynchronous games cycling fighters
// and costumes (their imports on two importer threads, different games in parallel), SSB64's panel
// and Melee's and SSB64's art on the main thread (their game locks, tried), and each game's match
// assets built on the importer, for `seconds`.
static void stress(f64 seconds)
{
    Ctx c = ctx_new(true);
    c.paced = true;
    AssetCache *cache = calloc(1, sizeof *cache);
    asset_cache_init(cache, true);
    asset_jobs_install(cache, c.imp);
    UiDrawList *dl = calloc(1, sizeof *dl);
    static const char *const ids[] = { "mario", "fox", "pikachu", "kirby", "samus", "link", "yoshi", "ness" };
    static const s32 kAsync[] = { MGAME_BRAWL, MGAME_SM4SH, MGAME_ULTIMATE };
    f64 t0 = importer_now_ms();
    u32 f = 0, builds = 0;
    while (importer_now_ms() - t0 < seconds * 1000.0) {
        dl->count = 0;
        for (s32 p = 0; p < 3; p++) {
            s32 k = fighter_kind(kAsync[p], ids[(f / 20 + (u32)p) % SM_ARRAY_COUNT(ids)], false);
            if (k >= 0) panel_dl(dl, kAsync[p], k, (s32)((f / 5) % 4), p, (f / 40) % 2 == 1, PANEL_X + 80.0F * (f32)p);
        }
        s32 k64 = fighter_kind(MGAME_SSB64, ids[(f / 30) % 4], false);
        if (k64 >= 0) // SSB64's panel: its model imported on the main thread
            uidl_model(dl, PANEL_X + 240.0F, PANEL_Y, PANEL_W, PANEL_H, UI_MODEL_CSS_FIGHTER, (u32)k64 | 3u << 16, 0, 0);
        s32 km = fighter_kind(MGAME_MELEE, ids[(f / 10) % SM_ARRAY_COUNT(ids)], false);
        if (km >= 0) uidl_image(dl, PANEL_X, 10.0F, 30.0F, 40.0F, UI_IMG_MELEE_RENDER(km, (f / 7) % 4), ui_rgba(255, 255, 255, 255), 0);
        if (k64 >= 0) uidl_image(dl, PANEL_X + 40.0F, 10.0F, 30.0F, 40.0F, UI_IMG_PORTRAIT(k64), ui_rgba(255, 255, 255, 255), 0);
        // a match's assets per game now and then, each on the importer (different games at once)
        if (f % 90 == 0)
            for (s32 g = 0; g < MGAME_COUNT; g++) {
                if (!(s_content.games & (1u << g)) || s_content.default_stage[g] < 0) continue;
                s32 cell = session_cell_find_in(&s_content, ids[(f / 90 + (u32)g) % SM_ARRAY_COUNT(ids)], g);
                s32 e = cell >= 0 ? session_cell_entry(&s_content, cell, g) : -1;
                if (e < 0 || !s_content.roster[e].ok) continue;
                MatchDesc d;
                memset(&d, 0, sizeof d);
                d.stage = s_content.default_stage[g];
                d.slot[0].active = 1, d.slot[0].game = (u8)g, d.slot[0].kind = s_content.roster[e].kind;
                MatchKey k = fsession_match_key(&s_content, &d);
                asset_cache_want(cache, &k, true);
                builds++;
            }
        frame(&c, dl, NULL, true);
        f++;
    }
    importer_drain(c.imp);
    ModelsStats st = models_stats(c.m);
    ImporterStats is = importer_stats(c.imp);
    say("stress: %u frames over %.0f s, %u match builds asked, %u jobs done, %u dropped, %u models, %u evicted\n", f, seconds, builds,
        is.done_total, is.dropped_total, st.fighters, st.evicted);
    free(dl);
    importer_destroy(c.imp);
    c.imp = NULL;
    asset_jobs_uninstall(cache);
    asset_cache_free(cache);
    free(cache);
    ctx_free(&c);
}

int main(int argc, char **argv)
{
    GameDataPaths paths;
    memset(&paths, 0, sizeof paths);
    const char *games_arg = "brawl,sm4sh,ultimate";
    const char *fighters_arg = "mario,fox,bowser,kirby,olimar,ice_climbers,pikachu,ganondorf,king_dedede,jigglypuff,rosalina,pokemon_trainer,pyra,charizard";
    bool sheets = false, measure = false, costumes = false, grids = false;
    const char *library = NULL;
    f64 stress_s = 0.0;
    for (int i = 1; i < argc; i++) {
        if (gamedata_arg(&paths, argc, argv, &i) || sm_cache_arg(argc, argv, &i)) continue;
        if (!strcmp(argv[i], "--out") && i + 1 < argc) s_out = argv[++i];
        else if (!strcmp(argv[i], "--games") && i + 1 < argc) games_arg = argv[++i];
        else if (!strcmp(argv[i], "--fighters") && i + 1 < argc) fighters_arg = argv[++i];
        else if (!strcmp(argv[i], "--sheets")) sheets = true;
        else if (!strcmp(argv[i], "--costumes")) costumes = true;
        else if (!strcmp(argv[i], "--grid")) grids = true;
        else if (!strcmp(argv[i], "--tag") && i + 1 < argc) s_tag = argv[++i];
        else if (!strcmp(argv[i], "--grid-layout") && i + 1 < argc) sscanf(argv[++i], "%dx%d@%dx%d", &GRID_COLS, &GRID_ROWS, &GRID_CW, &GRID_CH);
        else if (!strcmp(argv[i], "--grid-only") && i + 1 < argc) s_grid_only = argv[++i];
        else if (!strcmp(argv[i], "--measure")) measure = true;
        else if (!strcmp(argv[i], "--stress") && i + 1 < argc) stress_s = atof(argv[++i]);
        else if (!strcmp(argv[i], "--library") && i + 1 < argc) library = argv[++i];
        else if (!strcmp(argv[i], "--costume") && i + 1 < argc) s_costume = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--theme") && i + 1 < argc) {
            char e[256];
            const char *d = argv[++i];
            if (theme_load(&s_theme, d, e, sizeof e)) {
                fprintf(stderr, "csspanelshot: %s: %s\n", d, e);
                return 1;
            }
            s_have_theme = true;
        } else s_out = NULL, i = argc;
    }
    if (!s_out) {
        fprintf(stderr, "usage: csspanelshot --out DIR [--games brawl,sm4sh,ultimate] [--fighters a,b,..] [--sheets] [--measure] " GAMEDATA_USAGE
                        " " SM_CACHE_USAGE "\n");
        return 2;
    }
    if (!sheets && !measure && !costumes && !grids && stress_s <= 0.0) sheets = true;
    u32 want = gamedata_parse_games(games_arg);
    char err[256], mpath[1024];
    snprintf(mpath, sizeof mpath, "%s/data/fighters.toml", SM_SOURCE_DIR);
    if (manifest_load(&s_manifest, mpath, err, sizeof err)) fprintf(stderr, "manifest: %s\n", err);
    if (library) library_init(library, &s_manifest);
    u32 games = gamedata_open(&paths, want);
    bool ok = games != 0;
    if (ok && library) {   // the content from the library
        gamedata_build_parts(&s_manifest, games);
        library_pump();
        ok = !gamedata_content(&s_content, &s_manifest, 0, err, sizeof err);
        printf("csspanelshot: %d cells\n", (int)s_content.ncells);
    } else if (ok) {
        ok = !session_content_load(&s_content, &s_manifest, games, err, sizeof err);
    }
    if (!ok) {
        fprintf(stderr, "csspanelshot: no game data (%s)\n", err);
        return 1;
    }
    s_view.content = &s_content;
    rm_mkdirs(s_out);
    if (!SDL_Init(SDL_INIT_VIDEO)) return 1;
    gfx_pre_window_setup();
    SDL_Window *win = SDL_CreateWindow("csspanelshot", 1280, 720, gfx_window_flags());
    if (!win) return 1;
    s_gfx = gfx_device_create(win, false);
    if (!s_gfx || !ui_render_init()) return 1;
    for (int i = 0; i < 3; i++) SDL_PumpEvents();

    const char *ids[32];
    char buf[1024];
    snprintf(buf, sizeof buf, "%s", fighters_arg);
    s32 nids = 0;
    for (char *t = strtok(buf, ","); t && nids < 32; t = strtok(NULL, ",")) ids[nids++] = t;
    static const s32 kGames[] = { MGAME_BRAWL, MGAME_SM4SH, MGAME_ULTIMATE };
    static const char *const kNames[] = { "brawl", "sm4sh", "ultimate" };

    if (sheets) {
        Ctx c = ctx_new(true);
        for (u32 g = 0; g < 3; g++) {
            if (!(games & (1u << kGames[g]))) continue;
            for (s32 i = 0; i < nids; i++) sheet(&c, kGames[g], kNames[g], ids[i]);
        }
        ctx_free(&c);
    }
    if (measure) {
        char lp[1024];
        snprintf(lp, sizeof lp, "%s/measure.txt", s_out);
        s_log = fopen(lp, "w");
        static const char *const kHover[] = { "mario", "fox", "bowser", "kirby", "pikachu", "ganondorf", "king_dedede", "jigglypuff" };
        static const char *const kCycle[] = { "mario", "fox", "bowser", "kirby" };
        for (u32 g = 0; g < 3; g++) {
            if (!(games & (1u << kGames[g]))) continue;
            say("%s\n", kNames[g]);
            measure_hover(kGames[g], kNames[g], kHover, SM_ARRAY_COUNT(kHover));
            measure_cycle(kGames[g], kNames[g], kCycle, SM_ARRAY_COUNT(kCycle), 0);
            measure_cycle(kGames[g], kNames[g], kCycle, SM_ARRAY_COUNT(kCycle), 1);
            measure_cycle(kGames[g], kNames[g], kCycle, SM_ARRAY_COUNT(kCycle), 2);
            measure_start(kGames[g], kNames[g], "fox", "pikachu", 2, 1000.0);
            measure_start(kGames[g], kNames[g], "fox", "pikachu", 1, 1000.0);
            measure_start(kGames[g], kNames[g], "fox", "pikachu", 0, 1000.0);
        }
        if (s_log) fclose(s_log);
        s_log = NULL;
    }
    if (costumes) {
        Ctx c = ctx_new(false);
        static const s32 kRowGames[] = { MGAME_SSB64, MGAME_MELEE };
        static const char *const kRowNames[] = { "ssb64", "melee" };
        for (u32 g = 0; g < 2; g++) {
            if (!(games & (1u << kRowGames[g]))) continue;
            for (s32 i = 0; i < nids; i++) costume_row(&c, kRowGames[g], kRowNames[g], ids[i]);
        }
        ctx_free(&c);
    }
    if (grids) {
        Ctx c = ctx_new(false);
        static const s32 kGridGames[] = { MGAME_SSB64, MGAME_MELEE, MGAME_BRAWL, MGAME_SM4SH, MGAME_ULTIMATE };
        static const char *const kGridNames[] = { "ssb64", "melee", "brawl", "sm4sh", "ultimate" };
        for (u32 g = 0; g < 5; g++)
            if (games & (1u << kGridGames[g])) grid(&c, kGridGames[g], kGridNames[g]);
        ctx_free(&c);
    }
    if (stress_s > 0.0) stress(stress_s);
    gfx_device_destroy(s_gfx);
    SDL_DestroyWindow(win);
    session_content_free(&s_content);
    gamedata_close();
    SDL_Quit();
    return 0;
}
