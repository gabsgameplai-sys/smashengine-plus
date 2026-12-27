// brawltrophyshot — headless PNG of each Brawl trophy through the provider (app/trophy_brawl.c): hidden window,
// offscreen frames, nothing audible. For checking the importer and the provider against the game's trophies.
//
//   brawltrophyshot [--iso GAME] --out DIR [--list] [--all | --ids A,B,C | --step N] [--yaw DEG] [--size PX] [--no-stand]
//
// --list prints index, id, name, series and the first words of the description. A shot is DIR/<id>.png.
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "brawl_game.h"
#include "gfx.h"
#include "mesh.h"
#include "rm_png.h"
#include "sm_imagepath.h"
#include "trophy.h"
#include "trophy_brawl.h"

int main(int argc, char **argv)
{
    const char *iso = SM_IMAGE_BRAWL(), *out = NULL, *ids = NULL;
    bool list = false, all = false, stand = true;
    int step = 0;
    f32 yaw = 0.0F;
    u32 size = 512;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--iso") && i + 1 < argc) iso = argv[++i];
        else if (!strcmp(argv[i], "--out") && i + 1 < argc) out = argv[++i];
        else if (!strcmp(argv[i], "--ids") && i + 1 < argc) ids = argv[++i];
        else if (!strcmp(argv[i], "--step") && i + 1 < argc) step = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--yaw") && i + 1 < argc) yaw = (f32)atof(argv[++i]) * 0.0174532925F;
        else if (!strcmp(argv[i], "--size") && i + 1 < argc) size = (u32)atoi(argv[++i]);
        else if (!strcmp(argv[i], "--list")) list = true;
        else if (!strcmp(argv[i], "--all")) all = true;
        else if (!strcmp(argv[i], "--no-stand")) stand = false;
    }
    char err[256];
    if (brawl_open(iso, err, sizeof err)) {
        fprintf(stderr, "%s\n", err);
        return 1;
    }
    trophy_brawl_register();
    int n = trophy_count(MGAME_BRAWL);
    printf("%d trophies\n", n);
    if (list) {
        for (int i = 0; i < n; i++) {
            TrophyInfo t;
            if (!trophy_info(MGAME_BRAWL, i, &t)) continue;
            printf("%3d %-22s | %-30s | %-40s | %.60s\n", i, t.id, t.name, t.series, t.desc);
        }
    }
    if (!out) return 0;
    rm_mkdirs(out);
    gfx_headless_hints();
    if (!SDL_Init(SDL_INIT_VIDEO)) return 1;
    gfx_pre_window_setup();
    SDL_Window *win = SDL_CreateWindow("brawltrophyshot", 640, 640, gfx_window_flags() | SDL_WINDOW_HIDDEN);
    if (!win) return 1;
    GfxDevice *gfx = gfx_device_create(win, false);
    if (!gfx || !gfx_set_offscreen(gfx, size, size) || !mesh_init()) {
        fprintf(stderr, "no gfx\n");
        return 1;
    }
    int fails = 0, shots = 0;
    for (int i = 0; i < n; i++) {
        TrophyInfo t;
        if (!trophy_info(MGAME_BRAWL, i, &t)) continue;
        bool want = all || (step > 0 && i % step == 0);
        if (ids) {
            char buf[2048];
            snprintf(buf, sizeof buf, ",%s,", ids);
            char key[64];
            snprintf(key, sizeof key, ",%s,", t.id);
            want = strstr(buf, key) != NULL;
        }
        if (!want) continue;
        const TrophyProvider *p = trophy_provider(MGAME_BRAWL);
        if (!p->load(p->ctx, i)) {
            printf("FAIL load %d %s\n", i, t.id);
            fails++;
            continue;
        }
        u32 w, h;
        if (gfx_frame_begin(gfx, &w, &h) != GFX_FRAME_OK) continue;
        gfx_clear(0.18F, 0.19F, 0.24F);
        TrophyView v;
        memset(&v, 0, sizeof v);
        f32 proj[16], view[16];
        mesh_mat_perspective(proj, 30.0F, (f32)w / (f32)h, 1.0F, 200.0F);
        mesh_mat_lookat(view, (Vec3){ 0.0F, 7.0F, 24.0F }, (Vec3){ 0.0F, 4.2F, 0.0F }, (Vec3){ 0.0F, 1.0F, 0.0F });
        memcpy(v.view, view, sizeof view);
        memcpy(v.proj, proj, sizeof proj);
        v.yaw = yaw, v.fit = 8.0F, v.stand = stand;
        mesh_viewport_reset(w, h);
        p->draw(p->ctx, i, &v);
        u8 *px = malloc((size_t)w * h * 4);
        char path[1024];
        snprintf(path, sizeof path, "%s/%03d_%s.png", out, i, t.id);
        if (gfx_read_pixels(gfx, w, h, px)) {
            for (size_t k = 0; k < (size_t)w * h; k++) px[k * 4 + 3] = 255;
            rm_write_png(path, px, w, h);
            shots++;
        }
        free(px);
        gfx_frame_submit(gfx);
        mesh_frame_end();
        p->unload(p->ctx, i);
    }
    printf("%d shots, %d failed to load\n", shots, fails);
    return fails ? 1 : 0;
}
