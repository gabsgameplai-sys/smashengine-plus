// readygo_sm4sh.c — Smash 4's match signs (readygo_game.h): the countdown "3, 2, 1" and "GO!", and the match end's
// "GAME!", played from the user's files by the Lumen player (lumen.h) and drawn through tri2d.h (either backend).
//
// What the game has (ui/info/, the 1920 x 1080 screen; claims sm4sh.start.sign, sm4sh.end.sign):
//   - count3to1/count3to1.flx (with count3to1.lm, the same movie in LMB): labels "init" 0 and "in" 2, from "in" the
//     three digits a second (60 frames) each: each digit pops in squashed (3.46 x 0.05 to 1 x 1 over 8 frames) from a
//     white flash fading to its colours by frame 19, with two blurred copies (one added), then shrinks 1.0 to 0.9 and
//     fades out over its last 6 frames; the root stops on its last frame;
//   - go/go_us_en.flx: "GO!" from "in" (2), 66 frames;
//   - gameset/gameset_us_en.flx: "GAME!" from "in" (2), 83 frames, held from frame 46;
//   - timeup/timeup_us_en.flx ("TIME!") and sudden/sudden_us_en.flx (the sudden death title): the match end's other
//     kinds (readygo.h RG_END_TIME / RG_END_SUDDEN_DEATH; loaded if present, not reached by any match yet);
//     ready/ready_us_en.flx is beside them (not played).
// Timing (pure functions of the clocks, so rollbacks and replays show the same frames):
//   - the countdown's "in" frame at the first call's tick (sm_countdown: 48, the narrator's "three"), one movie frame
//     a tick, to its stop frame; "GO!"'s "in" frame at GO (228), to its last frame;
//   - the match end's movie (readygo.h readygo_end_kind) from its "in" frame at the GAME! timer 1 (the decision:
//     FsState.timer, ui/vtrans.h), held on its stop frame to VT_TEXT_UNTIL.
// The movies' atlases (img-NNNNN.nut) are decoded once and uploaded as MeshImages; nothing is cached on disk.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL_log.h>

#include "lumen.h"
#include "mesh.h"
#include "readygo.h"
#include "readygo_game.h"
#include "rmodel.h"
#include "sm_start.h"
#include "tri2d.h"
#include "vtrans.h"

#ifdef SM_HAVE_SM4SH
#include "sm4sh_fs.h"
#include "sm4sh_game.h"
#include "sm4sh_nud.h"
#endif

enum { MOV_COUNT, MOV_GO, MOV_GAME, MOV_TIME, MOV_SUDDEN, MOVS };
#define MAX_ATLAS 8

typedef struct Movie {
    LmMovie lm;
    bool ok;
    MeshImage *atlas[MAX_ATLAS];
    s32 in;          // the root's "in" frame (where the game starts it)
    u32 last;        // the root's last frame drawn
} Movie;

struct RgSign {
    Movie mov[MOVS];
    Tri2dVert *v;
    u32 nv, cap_v;
    s32 run_atlas;
    u16 run_blend;
    f32 sx, sy, ox, oy;   // movie pixels -> clip: x_clip = ox + x sx, y_clip = oy + y sy
};

static const char *const kDir[MOVS] = { "ui/info/count3to1", "ui/info/go", "ui/info/gameset", "ui/info/timeup", "ui/info/sudden" };
static const char *const kFile[MOVS] = { "count3to1.flx", "go_%s.flx", "gameset_%s.flx", "timeup_%s.flx", "sudden_%s.flx" };
static const char *const kLang[] = { "us_en", "eu_en", "jp_ja" };   // (the image's language: the first one present)

static void sm4sh_destroy(RgSign *g)
{
    if (!g) return;
    for (s32 i = 0; i < MOVS; i++) {
        for (s32 a = 0; a < MAX_ATLAS; a++)
            if (g->mov[i].atlas[a]) mesh_image_destroy(g->mov[i].atlas[a]);
        if (g->mov[i].ok) lm_free(&g->mov[i].lm);
    }
    free(g->v);
    free(g);
    tri2d_shutdown();
}

#ifdef SM_HAVE_SM4SH
// An atlas as straight RGBA: a one-channel (BC4) atlas is coverage, white (the colour transform tints it).
static MeshImage *load_atlas(Sm4shFs *fs, const char *dir, u32 a, char *err, size_t errlen)
{
    char path[160];
    snprintf(path, sizeof path, "%s/img-%05u.nut", dir, (unsigned)a);
    u32 n = 0;
    u8 *b = sm4sh_fs_read(fs, path, &n);
    if (!b) { snprintf(err, errlen, "%s missing", path); return NULL; }
    Sm4shNut nut = { 0 };
    MeshImage *im = NULL;
    if (sm4sh_nut_parse(b, n, &nut, err, errlen) && nut.ntex) {
        u8 *rgba = sm4sh_nut_decode(&nut, 0);
        if (!rgba) snprintf(err, errlen, "%s: format not decoded", path);
        else {
            const u32 w = nut.tex[0].width, h = nut.tex[0].height;
            if ((nut.tex[0].surf.format & 0x3Fu) == 0x34u)   // BC4
                for (u32 k = 0; k < w * h; k++) rgba[4 * k + 3] = rgba[4 * k], rgba[4 * k] = rgba[4 * k + 1] = rgba[4 * k + 2] = 255;
            RmImage ri = { (u16)w, (u16)h, rgba };
            im = mesh_image_upload(&ri, true, false);
            if (!im) snprintf(err, errlen, "%s: upload failed", path);
            free(rgba);
        }
        sm4sh_nut_free(&nut);
    }
    free(b);
    return im;
}

static bool load_movie(Sm4shFs *fs, s32 which, Movie *mv, char *err, size_t errlen)
{
    char path[160], tl[160];
    u32 n = 0, tn = 0;
    u8 *b = NULL;
    for (u32 l = 0; l < sizeof kLang / sizeof kLang[0] && !b; l++) {
        char file[64];
        snprintf(file, sizeof file, kFile[which], kLang[l]);
        snprintf(path, sizeof path, "%s/%s", kDir[which], file);
        b = sm4sh_fs_read(fs, path, &n);
        if (!strchr(kFile[which], '%')) break;
    }
    snprintf(tl, sizeof tl, "%s/texlist.lst", kDir[which]);
    u8 *t = sm4sh_fs_read(fs, tl, &tn);
    bool ok = false;
    if (!b || !t) snprintf(err, errlen, "%s or its texlist.lst missing from the image", kDir[which]);
    else if (!lm_load_flx(&mv->lm, b, n, t, tn, err, errlen)) {
        char e2[200];
        snprintf(e2, sizeof e2, "%s: %s", path, err);
        snprintf(err, errlen, "%s", e2);
    } else {
        mv->ok = true;
        mv->in = lm_label(&mv->lm, mv->lm.root, "in");
        if (mv->in < 0) mv->in = 0;
        mv->last = lm_end_frame(&mv->lm, mv->lm.root);
        ok = true;
        for (u32 a = 0; a < mv->lm.natlas && a < MAX_ATLAS && ok; a++)
            if (!(mv->atlas[a] = load_atlas(fs, kDir[which], a, err, errlen))) ok = false;
    }
    free(b), free(t);
    return ok;
}
#endif

static RgSign *sm4sh_create(char *err, size_t errlen)
{
#ifndef SM_HAVE_SM4SH
    snprintf(err, errlen, "built without Smash 4");
    return NULL;
#else
    Sm4shFs *fs = sm4sh_loader_fs();
    if (!fs) { snprintf(err, errlen, "Smash 4's data is not open"); return NULL; }
    RgSign *g = calloc(1, sizeof *g);
    if (!g) return NULL;
    for (s32 i = 0; i < MOVS; i++)
        if (!load_movie(fs, i, &g->mov[i], err, errlen)) {
            if (i >= MOV_TIME) {   // (TIME! and the sudden death title are optional: their kinds fall back to the text)
                SDL_Log("match signs: Smash 4: %s", err);
                continue;
            }
            sm4sh_destroy(g);
            return NULL;
        }
    SDL_Log("match signs: Smash 4: count3to1 (in %d, last %u), go (in %d, last %u), gameset (in %d, last %u)", (int)g->mov[0].in,
            (unsigned)g->mov[0].last, (int)g->mov[1].in, (unsigned)g->mov[1].last, (int)g->mov[2].in, (unsigned)g->mov[2].last);
    tri2d_warm();   // (loaded at the match's first frames: the pipelines are built before the first call)
    return g;
#endif
}

// ---- drawing: the graphics batched by (atlas, blend) ------------------------------------------------------------------

static void flush(RgSign *g, const Movie *mv)
{
    if (g->nv && g->run_atlas >= 0 && g->run_atlas < MAX_ATLAS && mv->atlas[g->run_atlas])
        tri2d_draw(mv->atlas[g->run_atlas], g->v, g->nv, g->run_blend == LM_BLEND_ADD ? TRI2D_ADD : TRI2D_ALPHA);
    g->nv = 0;
}

typedef struct DrawCtx { RgSign *g; const Movie *mv; } DrawCtx;

static void on_graphic(void *user, const LmMovie *m, const LmGraphic *gr, const f32 mtx[6], const f32 cmul[4], const f32 cadd[4],
                       u16 blend, const f32 clip[4])
{
    (void)clip;   // (no masks in these movies)
    DrawCtx *c = user;
    RgSign *g = c->g;
    if (cmul[3] <= 0.0F && cadd[3] <= 0.0F) return;   // (fully transparent)
    if ((s32)gr->atlas != g->run_atlas || blend != g->run_blend) flush(g, c->mv), g->run_atlas = (s32)gr->atlas, g->run_blend = blend;
    f32 t[4 * 64];
    u32 n = lm_graphic_tris(m, gr, mtx, t, 64);
    for (u32 k = 0; k < n; k++) {
        if (g->nv >= g->cap_v) {
            g->cap_v = g->cap_v ? g->cap_v * 2 : 256;
            g->v = realloc(g->v, g->cap_v * sizeof *g->v);
        }
        Tri2dVert *o = &g->v[g->nv++];
        o->x = g->ox + t[4 * k] * g->sx, o->y = g->oy + t[4 * k + 1] * g->sy;
        o->u = t[4 * k + 2], o->v = t[4 * k + 3];
        memcpy(o->mul, cmul, sizeof o->mul);
        memcpy(o->add, cadd, sizeof o->add);
    }
}

// Movie `which` at root frame `f`, its screen fitted inside the viewport rectangle (GL pixels), centred.
static void draw_movie(RgSign *g, s32 which, u32 f, s32 x, s32 y, s32 w, s32 h)
{
    const Movie *mv = &g->mov[which];
    if (!mv->ok || w <= 0 || h <= 0) return;
    const f32 mw = (f32)mv->lm.width, mh = (f32)mv->lm.height;
    const f32 s = (f32)w / mw < (f32)h / mh ? (f32)w / mw : (f32)h / mh;
    // the movie's pixel (px, py) (y down) lands at viewport pixel (cx + (px - mw/2) s, cy - (py - mh/2) s)
    g->sx = 2.0F * s / (f32)w, g->sy = -2.0F * s / (f32)h;
    g->ox = -mw * 0.5F * g->sx, g->oy = -mh * 0.5F * g->sy;
    g->nv = 0, g->run_atlas = -1, g->run_blend = 0;
    s32 old[4];
    mesh_viewport_get(old);
    mesh_viewport(x, y, w, h, false);
    DrawCtx c = { g, mv };
    const LmDrawCb cb = { &c, NULL, on_graphic, NULL };
    lm_draw(&mv->lm, mv->lm.root, f, NULL, NULL, NULL, LM_BLEND_NORMAL, NULL, -1, &cb);
    flush(g, mv);
    mesh_viewport(old[0], old[1], old[2], old[3], false);
}

static void sm4sh_draw(RgSign *g, u32 t, s32 x, s32 y, s32 w, s32 h)
{
    if (!g) return;
    const SmCountdown *cd = sm_countdown(SM_GAME_SM4SH);
    const u32 start = cd->call_tick[0];   // the narrator's "three": the countdown's "in"
    if (t >= start && t < cd->go) {
        u32 f = (u32)g->mov[MOV_COUNT].in + (t - start);
        if (f <= g->mov[MOV_COUNT].last) draw_movie(g, MOV_COUNT, f, x, y, w, h);
    } else if (t >= cd->go) {
        u32 f = (u32)g->mov[MOV_GO].in + (t - cd->go);
        if (f <= g->mov[MOV_GO].last) draw_movie(g, MOV_GO, f, x, y, w, h);
    }
}

// readygo_game.h's draw_end: the kind's movie from its "in" frame at timer 1, held on its stop frame to VT_TEXT_UNTIL.
// True whenever the kind's movie loaded (drawn, or its time over); false without it (the UI's text then).
static bool sm4sh_draw_end(RgSign *g, s32 kind, u32 timer, s32 x, s32 y, s32 w, s32 h)
{
    if (!g) return false;
    const s32 which = kind == RG_END_TIME ? MOV_TIME : kind == RG_END_SUDDEN_DEATH ? MOV_SUDDEN : MOV_GAME;
    const Movie *mv = &g->mov[which];
    if (!mv->ok) return false;
    if (!timer || timer >= VT_TEXT_UNTIL) return true;
    u32 f = (u32)mv->in + (timer - 1);
    if (f > mv->last) f = mv->last;   // (held on its stop frame)
    draw_movie(g, which, f, x, y, w, h);
    return true;
}

const RgDesc kReadyGoSm4sh = { SM_GAME_SM4SH, sm4sh_create, sm4sh_draw, sm4sh_destroy, sm4sh_draw_end };
