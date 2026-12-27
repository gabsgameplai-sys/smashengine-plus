// ultlytshot — Ultimate's 2D layouts (engine/frontend/ult_layout.h) listed, or played headless to PNGs through the
// app's layout player (app/lytplay.h), for checking a layout against the game's frames. Headless: a hidden window that
// is never shown, every frame drawn offscreen.
//
//   ultlytshot --file LAYOUT.ARC --name NAME --dump
//   ultlytshot --file LAYOUT.ARC --name NAME --anim A --keys      (the animation's tracks and keys)
//   ultlytshot --file LAYOUT.ARC --name NAME --tex T --out DIR     (one texture of timg/__Combined.bntx as DIR/T.png, as stored)
//   ultlytshot --file LAYOUT.ARC --name NAME --anim A [--root PANE] [--clip P,P..] [--size WxH] [--bg R,G,B]
//              --frames F,F,.. --out DIR [--sheet COLS]
//
// LAYOUT.ARC is a layout.arc the user extracted from their own data.arc (never part of the repository). NAME is its
// layout's name (blyt/NAME.bflyt, its animations anim/NAME_<A>.bflan). Each frame goes to DIR/<A>_<frame>.png; with
// --sheet the frames go into one contact sheet DIR/<A>_sheet.png, COLS frames a row.
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gfx.h"
#include "lytplay.h"
#include "mesh.h"
#include "rm_png.h"
#include "ult_layout.h"
#include "ult_tex.h"

#define MAX_FRAMES 512

static GfxDevice *s_dev;
static u32 s_w = 960, s_h = 540;
static f32 s_bg[3] = { 0.25F, 0.3F, 0.35F };

static void die(const char *m)
{
    fprintf(stderr, "ultlytshot: %s\n", m);
    exit(1);
}

static bool gfx_up(void)
{
    gfx_backend_select_from_env();   // SM_GFX=gl|gpu, as the app (its default: SDL_GPU where built)
    gfx_headless_hints();
    if (!SDL_Init(SDL_INIT_VIDEO)) return false;
    gfx_pre_window_setup();
    SDL_Window *win = SDL_CreateWindow("ultlytshot", (int)s_w, (int)s_h, gfx_window_flags() | SDL_WINDOW_HIDDEN);
    if (!win) return false;
    s_dev = gfx_device_create(win, false);
    return s_dev && gfx_set_offscreen(s_dev, s_w, s_h) && mesh_init();
}

static u8 *read_file(const char *path, u32 *n)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    u8 *b = sz > 0 ? malloc((size_t)sz) : NULL;
    if (b && fread(b, 1, (size_t)sz, f) != (size_t)sz) free(b), b = NULL;
    fclose(f);
    *n = (u32)sz;
    return b;
}

static void dump(const u8 *arc, u32 n, const char *name)
{
    char path[160];
    u32 nl = 0;
    snprintf(path, sizeof path, "blyt/%s.bflyt", name);
    const u8 *ly = ul_sarc_find(arc, n, path, &nl);
    UlLayout l;
    if (!ly || !ul_layout_parse(ly, nl, &l)) die("no readable layout of that name");
    printf("layout %s: %.0fx%.0f, %u textures, %u materials, %u panes\n", name, l.w, l.h, l.ntex, l.nmat, l.npane);
    for (u32 i = 0; i < l.npane; i++) {
        const UlPane *p = &l.pane[i];
        s32 d = 0;
        for (s32 k = p->parent; k >= 0; k = l.pane[k].parent) d++;
        printf("%*s%s kind %u flags %u origin 0x%02x alpha %u t (%.1f, %.1f) s (%.2f, %.2f) size (%.0f, %.0f)", d * 2, "", p->name,
               p->kind, p->flags, p->origin, p->alpha, p->t[0], p->t[1], p->s[0], p->s[1], p->size[0], p->size[1]);
        if (p->mat >= 0) {
            const UlMat *m = &l.mat[p->mat];
            printf(" mat %s blend %u tev %u/%u%s black (%u,%u,%u,%u) white (%u,%u,%u,%u):", m->name, m->blend, m->tev_c, m->tev_a,
                   m->indirect ? " indirect" : "", m->black[0], m->black[1], m->black[2], m->black[3], m->white[0], m->white[1], m->white[2],
                   m->white[3]);
            for (u32 k = 0; k < m->ntex; k++) printf(" %s", l.tex[m->tex[k]]);
            for (u32 k = 0; k < m->nsrt; k++)
                printf(" srt%u t(%g,%g) r %g s(%g,%g)", k, m->srt[k].t[0], m->srt[k].t[1], m->srt[k].rot, m->srt[k].s[0], m->srt[k].s[1]);
            if (m->ntex) printf(" wrap %u/%u", m->wrap[0][0], m->wrap[0][1]);
            printf(" uv (%g,%g)-(%g,%g)", p->uv[0][0][0], p->uv[0][0][1], p->uv[0][3][0], p->uv[0][3][1]);
        }
        printf("\n");
    }
    ul_layout_free(&l);
}

// The animation anim/NAME_A.bflan's tracks: target, tag, index / what, its keys (frame value [slope]).
static void dump_keys(const u8 *arc, u32 n, const char *name, const char *anim)
{
    static const char *const kTag[] = { "srt", "vis", "vtxcol", "matcol", "texsrt", "texpat" };
    char path[200];
    u32 nl = 0, na = 0;
    snprintf(path, sizeof path, "blyt/%s.bflyt", name);
    const u8 *ly = ul_sarc_find(arc, n, path, &nl);
    snprintf(path, sizeof path, "anim/%s_%s.bflan", name, anim);
    const u8 *an = ul_sarc_find(arc, n, path, &na);
    UlLayout l;
    UlAnim a;
    memset(&a, 0, sizeof a);
    if (!ly || !ul_layout_parse(ly, nl, &l)) die("no readable layout of that name");
    if (!an || !ul_anim_parse(an, na, &l, &a)) die("no readable animation of that name");
    printf("anim %s_%s: %u frames%s, %u tracks, %u unbound\n", name, anim, a.frames, a.loop ? " loop" : "", a.ntr, a.unbound);
    for (u32 i = 0; i < a.ntex; i++) printf("  tex %u %s\n", i, a.tex[i]);
    for (u32 i = 0; i < a.ntr; i++) {
        const UlTrack *t = &a.tr[i];
        const bool pane = t->tag <= UL_TAG_VTX_COLOR;
        const char *tn = pane ? (t->target >= 0 && (u32)t->target < l.npane ? l.pane[t->target].name : "?")
                              : (t->target >= 0 && (u32)t->target < l.nmat ? l.mat[t->target].name : "?");
        printf("  %s %s [%u] %u%s:", tn, t->tag < 6 ? kTag[t->tag] : "?", t->index, t->what, t->step ? " step" : "");
        for (u32 k = 0; k < t->nkey; k++) {
            const UlKey *kk = &a.key[t->key + k];
            printf(" %g=%g", kk->frame, kk->value);
        }
        printf("\n");
    }
    ul_anim_free(&a);
    ul_layout_free(&l);
}

static void dump_tex(const u8 *arc, u32 n, const char *tex, const char *out)
{
    u32 nb = 0;
    const u8 *bn = ul_sarc_find(arc, n, "timg/__Combined.bntx", &nb);
    const s32 idx = bn ? ul_bntx_find(bn, nb, tex) : -1;
    if (idx < 0) die("no such texture");
    RmImage im;
    UltTexInfo info;
    char err[256] = "", path[512];
    if (!ult_bntx_decode(bn, nb, (u32)idx, &im, &info, err, sizeof err)) die(err);
    rm_mkdirs(out);
    snprintf(path, sizeof path, "%s/%s.png", out, tex);
    if (!rm_write_png(path, im.rgba, im.w, im.h)) die("cannot write a PNG");
    printf("%s: %ux%u format 0x%x\n", path, im.w, im.h, info.fmt);
    free(im.rgba);
}

int main(int argc, char **argv)
{
    const char *tex = NULL;
    const char *file = NULL, *name = NULL, *anim = NULL, *root = NULL, *out = NULL, *clipl = NULL;
    f32 frames[MAX_FRAMES];
    u32 nframes = 0, sheet = 0;
    bool dumping = false, keys = false;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--file") && i + 1 < argc) file = argv[++i];
        else if (!strcmp(argv[i], "--name") && i + 1 < argc) name = argv[++i];
        else if (!strcmp(argv[i], "--anim") && i + 1 < argc) anim = argv[++i];
        else if (!strcmp(argv[i], "--root") && i + 1 < argc) root = argv[++i];
        else if (!strcmp(argv[i], "--clip") && i + 1 < argc) clipl = argv[++i];
        else if (!strcmp(argv[i], "--out") && i + 1 < argc) out = argv[++i];
        else if (!strcmp(argv[i], "--dump")) dumping = true;
        else if (!strcmp(argv[i], "--keys")) keys = true;
        else if (!strcmp(argv[i], "--tex") && i + 1 < argc) tex = argv[++i];
        else if (!strcmp(argv[i], "--sheet") && i + 1 < argc) sheet = (u32)atoi(argv[++i]);
        else if (!strcmp(argv[i], "--bg") && i + 1 < argc) sscanf(argv[++i], "%f,%f,%f", &s_bg[0], &s_bg[1], &s_bg[2]);
        else if (!strcmp(argv[i], "--size") && i + 1 < argc) {
            if (sscanf(argv[++i], "%ux%u", &s_w, &s_h) != 2 || !s_w || !s_h) die("bad --size");
        } else if (!strcmp(argv[i], "--frames") && i + 1 < argc) {
            for (const char *s = argv[++i]; *s && nframes < MAX_FRAMES;) {
                char *end;
                frames[nframes++] = strtof(s, &end);
                if (end == s) die("bad --frames");
                s = *end == ',' ? end + 1 : end;
            }
        } else {
            fprintf(stderr, "usage: ultlytshot --file LAYOUT.ARC --name NAME (--dump | --anim A [--root PANE] [--clip P,..] [--size WxH]\n"
                            "       [--bg R,G,B] --frames F,.. --out DIR [--sheet COLS])\n");
            return 2;
        }
    }
    if (!file || !name) die("--file and --name are needed");
    u32 n = 0;
    u8 *arc = read_file(file, &n);
    if (!arc) die("cannot read --file");
    if (tex && out) {
        dump_tex(arc, n, tex, out);
        free(arc);
        return 0;
    }
    if (keys && anim) {
        dump_keys(arc, n, name, anim);
        free(arc);
        return 0;
    }
    if (dumping) {
        dump(arc, n, name);
        free(arc);
        return 0;
    }
    if (!anim || !out || !nframes) die("--anim, --frames and --out are needed");
    if (!gfx_up()) die("no headless graphics device");
    char *clip[33] = { 0 }, clipbuf[1024] = "";
    if (clipl) {
        snprintf(clipbuf, sizeof clipbuf, "%s", clipl);
        u32 c = 0;
        for (char *t = strtok(clipbuf, ","); t && c < 32; t = strtok(NULL, ",")) clip[c++] = t;
    }
    char err[256] = "";
    const char *anims[1] = { anim };
    LytPlay *p = lytplay_load_mem(arc, n, file, name, anims, 1, (const char *const *)clip, err, sizeof err);
    free(arc);
    if (!p) die(err);
    const s32 ri = root ? ul_find_pane(lytplay_layout(p), root) : -1;
    if (root && ri < 0) die("no such --root pane");
    printf("ultlytshot: %s: %u frames long (%s)\n", anim, lytplay_anim(p, 0)->frames, gfx_backend_name());
    mesh_programs_pump(60000.0);
    const size_t fb = (size_t)s_w * s_h * 4;
    u8 *px = malloc(fb);
    const u32 cols = sheet ? sheet : 1, rows = sheet ? (nframes + cols - 1) / cols : 1;
    u8 *sh = sheet ? calloc((size_t)cols * rows, fb) : NULL;
    for (u32 i = 0; i < nframes; i++) {
        for (int pass = 0; pass < 2; pass++) {   // (the first frame of a program set may still be compiling)
            u32 fw, fh;
            if (gfx_frame_begin(s_dev, &fw, &fh) != GFX_FRAME_OK) die("no frame");
            GfxPassDesc pd = gfx_pass_clear(NULL, s_bg[0], s_bg[1], s_bg[2], 1.0F);
            if (!gfx_pass_begin(s_dev, &pd)) die("no render pass");
            LytFrame f = { 0, frames[i] };
            lytplay_draw(p, ri, &f, 1, 0, 0, (s32)fw, (s32)fh);
            mesh_viewport_reset(fw, fh);
            gfx_pass_end(s_dev);
            bool ok = gfx_read_pixels(s_dev, fw, fh, px);
            gfx_frame_submit(s_dev);
            mesh_frame_end();
            mesh_programs_pump(60000.0);
            if (!ok) die("no pixels");
        }
        for (size_t k = 0; k < (size_t)s_w * s_h; k++) px[k * 4 + 3] = 255;
        if (sh) {
            const u32 cx = i % cols, cy = i / cols;
            for (u32 r = 0; r < s_h; r++)
                memcpy(sh + (((size_t)(cy * s_h + r) * cols + cx) * s_w) * 4, px + (size_t)r * s_w * 4, (size_t)s_w * 4);
        } else {
            char path[1024];
            snprintf(path, sizeof path, "%s/%s_%g.png", out, anim, (double)frames[i]);
            if (!rm_write_png(path, px, s_w, s_h)) die("cannot write a PNG");
            printf("%s\n", path);
        }
    }
    if (sh) {
        char path[1024];
        snprintf(path, sizeof path, "%s/%s_sheet.png", out, anim);
        if (!rm_write_png(path, sh, s_w * cols, s_h * rows)) die("cannot write the sheet");
        printf("%s\n", path);
        free(sh);
    }
    free(px);
    lytplay_destroy(p);
    return 0;
}
