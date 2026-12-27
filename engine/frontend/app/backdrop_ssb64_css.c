// backdrop_ssb64_css.c — SSB64's character-select backdrop (backdrop.h "ssb64:css"): the grey stone wallpaper the VS,
// 1P and training character selects and the stage select tile behind everything, drawn from the user's own ROM.
//
// What the game draws (ref: ssb64 src/mn/mnplayers/mnplayersvs.c:mnPlayersVSMakeWallpaper, the same in mnmaps.c and the
// 1P / bonus / training selects): one SObj of llMNSelectCommonStoneBackgroundSprite (file llMNSelectCommonFileID),
// wrapped in both directions (G_TX_WRAP, masks 6 and 5: a 64 x 32 tile), 300 x 220 at (10, 10) of the 320 x 240 screen,
// drawn with the sprite's own colour (lbCommonDrawSObjAttr) under a camera whose viewport is that same rectangle. It
// never moves. Here the tile fills the whole viewport at the game's scale (the 240 lines of the screen to the viewport's
// height), its phase that of a 4:3 screen centred in it; the game's 10-pixel black frame around it is not drawn (a
// backdrop fills its rectangle).
//
// Presentation only (render thread, a current GL context): nothing here is sim state.
#include "backdrop.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gamedata.h"
#include "mesh.h"
#include "sm_assets.h"
#include "sm_lock.h"
#include "ui_art.h"
#include "uidl.h"

struct Backdrop {
    MeshImage *img;
    u32 w, h;   // the tile's size in the game's pixels
};

static Backdrop *css_create(char *err, size_t errlen)
{
    if (!gamedata_is_open(MGAME_SSB64)) {
        snprintf(err, errlen, "SSB64's ROM is not open");
        return NULL;
    }
    RmImage im;
    memset(&im, 0, sizeof im);
    sm_lock(SM_GAME_SSB64);   // (the ROM's loader state: an importer job may be using it)
    bool ok = ui_art_load(UI_IMG_CSS_BG, true, &im, NULL);   // (through the import cache)
    sm_unlock(SM_GAME_SSB64);
    if (!ok || !im.w || !im.h) {
        rm_image_free(&im);
        snprintf(err, errlen, "SSB64's stone wallpaper sprite can't be read");
        return NULL;
    }
    Backdrop *b = calloc(1, sizeof *b);
    if (b) {
        b->w = im.w, b->h = im.h;
        b->img = mesh_image_upload(&im, true, true);   // (repeat: the game's G_TX_WRAP)
    }
    rm_image_free(&im);
    if (!b || !b->img) {
        free(b);
        snprintf(err, errlen, "SSB64's stone wallpaper: upload failed");
        return NULL;
    }
    return b;
}

static void css_step(Backdrop *b, f64 t) { (void)b, (void)t; }   // (still: the game never moves it)

static void css_draw(Backdrop *b, s32 x, s32 y, s32 w, s32 h, u8 mask, bool own_mask)
{
    (void)mask, (void)own_mask;   // the wallpaper fills the screen: no grid mask
    if (w <= 0 || h <= 0) return;
    // the viewport in the game's pixels: 240 lines tall, as wide as its aspect makes it; the 4:3 screen centred, its
    // wallpaper's texel (0, 0) at the screen's (10, 10)
    const f32 gw = 240.0F * (f32)w / (f32)h, gh = 240.0F;
    const f32 x0 = (gw - 320.0F) * 0.5F + 10.0F, y0 = 10.0F;
    const f32 uv[4] = { -x0 / (f32)b->w, -y0 / (f32)b->h, (gw - x0) / (f32)b->w, (gh - y0) / (f32)b->h };
    const f32 clip[4] = { -1.0F, 1.0F, 1.0F, -1.0F };
    const f32 tint[4] = { 1.0F, 1.0F, 1.0F, 1.0F };
    s32 old[4];
    mesh_viewport_get(old);
    mesh_viewport(x, y, w, h, false);
    mesh_image_draw(b->img, clip, uv, tint);
    mesh_viewport(old[0], old[1], old[2], old[3], false);
}

static void css_destroy(Backdrop *b)
{
    if (!b) return;
    mesh_image_destroy(b->img);
    free(b);
}

const BackdropDesc kBackdropSsb64Css = {
    "ssb64:css", MGAME_SSB64, "SSB64 character select", css_create, css_step, css_draw, css_destroy,
};
