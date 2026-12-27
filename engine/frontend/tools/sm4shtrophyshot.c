// sm4shtrophyshot — Smash 4's trophy provider (app/trophy_sm4sh.c) drawn headless into PNG contact sheets, for checking
// the provider before and beside the gallery viewer (research/trophies.md). Hidden window, offscreen frames, nothing shown.
//
//   sm4shtrophyshot [--img WUA] --out DIR [--ids a,b,c | --first N | --stride N] [--cols C] [--cell PX] [--yaw DEG]
//                   [--no-stand] [--name FILE.png]
//
// --ids: those trophies; --first N: the first N of the list; --stride N: every Nth (default: every 25th). One image of
// all of them, C columns (default 6), cells PX square (default 320); prints the order (index, id, name).
#include <SDL3/SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gfx.h"
#include "mesh.h"
#include "rm_png.h"
#include "sm4sh_game.h"
#include "trophy.h"
#include "trophy_sm4sh.h"

int main(int argc, char **argv)
{
    const char *img = getenv("SM4SH_IMG"), *out = NULL, *ids = NULL, *name = "trophies.png";
    int first = 0, from = 0, stride = 25, cols = 6, cell = 320;
    f32 yaw = 0.0F;
    bool stand = true;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--img") && i + 1 < argc) img = argv[++i];
        else if (!strcmp(argv[i], "--out") && i + 1 < argc) out = argv[++i];
        else if (!strcmp(argv[i], "--ids") && i + 1 < argc) ids = argv[++i];
        else if (!strcmp(argv[i], "--first") && i + 1 < argc) first = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--from") && i + 1 < argc) from = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--stride") && i + 1 < argc) stride = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--cols") && i + 1 < argc) cols = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--cell") && i + 1 < argc) cell = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--yaw") && i + 1 < argc) yaw = (f32)atof(argv[++i]) * 3.14159265F / 180.0F;
        else if (!strcmp(argv[i], "--no-stand")) stand = false;
        else if (!strcmp(argv[i], "--name") && i + 1 < argc) name = argv[++i];
        else {
            fprintf(stderr, "usage: sm4shtrophyshot [--img WUA] --out DIR [--ids a,b | --first N | --stride N] [--cols C] [--cell PX] [--yaw DEG] [--no-stand] [--name F]\n");
            return 2;
        }
    }
    if (!out) {
        fprintf(stderr, "sm4shtrophyshot: --out DIR needed\n");
        return 2;
    }
    if (!img) {
        fprintf(stderr, "sm4shtrophyshot: --img WUA (or $SM4SH_IMG) needed\n");
        return 2;
    }
    char err[256];
    if (sm4sh_open(img, err, sizeof err)) {
        fprintf(stderr, "%s\n", err);
        return 1;
    }
    rm_mkdirs(out);
    gfx_backend_select_from_env();
    gfx_headless_hints();
    if (!SDL_Init(SDL_INIT_VIDEO)) return 1;
    gfx_pre_window_setup();
    SDL_Window *win = SDL_CreateWindow("sm4shtrophyshot", 640, 480, gfx_window_flags() | SDL_WINDOW_HIDDEN);
    if (!win) return 1;
    GfxDevice *gfx = gfx_device_create(win, false);
    if (!gfx || !mesh_init()) return 1;
    trophy_sm4sh_register();
    int total = trophy_count(MGAME_SM4SH);
    printf("trophies: %d\n", total);
    if (!total) return 1;

    int pick[1024], np = 0;
    if (ids) {
        char *copy = strdup(ids);
        for (char *t = strtok(copy, ","); t && np < 1024; t = strtok(NULL, ",")) {
            int k = trophy_find(MGAME_SM4SH, t);
            if (k < 0) printf("no trophy %s\n", t);
            else pick[np++] = k;
        }
        free(copy);
    } else if (first > 0) {
        for (int k = from; k < from + first && k < total && np < 1024; k++) pick[np++] = k;
    } else {
        for (int k = 0; k < total && np < 1024; k += stride > 0 ? stride : 25) pick[np++] = k;
    }
    int rows = (np + cols - 1) / cols;
    u32 w = (u32)(cols * cell), h = (u32)(rows * cell);
    if (!gfx_set_offscreen(gfx, w, h)) return 1;
    u32 fw, fh;
    if (gfx_frame_begin(gfx, &fw, &fh) != GFX_FRAME_OK) return 1;
    GfxPassDesc pd = gfx_pass_clear(NULL, 0.16F, 0.17F, 0.21F, 1.0F);
    if (!gfx_pass_begin(gfx, &pd)) return 1;
    int failed = 0;
    for (int i = 0; i < np; i++) {
        TrophyInfo ti;
        trophy_info(MGAME_SM4SH, pick[i], &ti);
        const TrophyProvider *p = trophy_provider(MGAME_SM4SH);
        bool ok = p->load(p->ctx, pick[i]);
        printf("%3d %-22s %-34s %s\n", pick[i], ti.id, ti.name, ok ? "" : "LOAD FAILED");
        if (!ok) {
            failed++;
            continue;
        }
        TrophyView v;
        memset(&v, 0, sizeof v);
        v.yaw = yaw, v.fit = 1.0F, v.stand = stand;
        mesh_mat_perspective(v.proj, 30.0F, 1.0F, 0.1F, 50.0F);
        mesh_mat_lookat(v.view, (Vec3){ 0.0F, 0.75F, 2.6F }, (Vec3){ 0.0F, 0.48F, 0.0F }, (Vec3){ 0.0F, 1.0F, 0.0F });
        int cx = (i % cols) * cell, cy = (int)h - (i / cols + 1) * cell;
        mesh_viewport(cx, cy, cell, cell, false);   // (the cells don't overlap: one depth clear at the pass start)
        p->draw(p->ctx, pick[i], &v);
        if (p->unload) p->unload(p->ctx, pick[i]);
    }
    mesh_viewport_reset(fw, fh);
    gfx_pass_end(gfx);
    u8 *px = malloc((size_t)fw * fh * 4);
    char path[1024];
    snprintf(path, sizeof path, "%s/%s", out, name);
    if (gfx_read_pixels(gfx, fw, fh, px)) {
        for (size_t i = 0; i < (size_t)fw * fh; i++) px[i * 4 + 3] = 255;
        rm_write_png(path, px, fw, fh);
        printf("wrote %s (%ux%u), %d failed\n", path, fw, fh, failed);
    }
    free(px);
    gfx_frame_submit(gfx);
    trophy_sm4sh_shutdown();
    gfx_device_destroy(gfx);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return failed ? 1 : 0;
}
