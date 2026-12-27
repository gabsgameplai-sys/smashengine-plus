// themeview.c — see themeview.h.
#include "themeview.h"

#include <SDL3/SDL.h>
#include <stdlib.h>
#include <string.h>

#include "mesh.h"
#include "themebd.h"
#include "stb_image.h"   // (app/css: cssview.c holds the implementation)
#include "ui_render.h"
#include "video.h"

struct ThemeView {
    MeshImage *pic, *white;
    Video *video;            // whose frames `pic` holds
    u32 serial;
    u64 still_key;           // or which still
    u32 w, h;
};

// the set stage's background (themeview_backdrop): one picture, for the whole app
static ThemePlayer *s_bd_tp;
static const ThemeLib *s_bd_lib;
static MeshImage *s_bd_pic;
static u64 s_bd_key;
static u32 s_bd_w, s_bd_h;

ThemeView *themeview_create(void) { return calloc(1, sizeof(ThemeView)); }

void themeview_destroy(ThemeView *tv)
{
    if (!tv) return;
    mesh_image_destroy(tv->pic);
    mesh_image_destroy(tv->white);
    free(tv);
    mesh_image_destroy(s_bd_pic), s_bd_pic = NULL, s_bd_key = 0;   // (the set stage's picture: the app has one view)
}

// A UI-space rectangle as clip space (ui_render's fit: the 320x180 box centred, its short axis grown).
static void ui_clip(u32 fb_w, u32 fb_h, f32 x, f32 y, f32 w, f32 h, f32 out[4])
{
    f32 x0, y0, x1, y1;
    ui_render_visible(fb_w, fb_h, &x0, &y0, &x1, &y1);
    out[0] = (x - x0) / (x1 - x0) * 2.0F - 1.0F;
    out[2] = (x + w - x0) / (x1 - x0) * 2.0F - 1.0F;
    out[1] = 1.0F - (y - y0) / (y1 - y0) * 2.0F;
    out[3] = 1.0F - (y + h - y0) / (y1 - y0) * 2.0F;
}

static void rect(ThemeView *tv, u32 fb_w, u32 fb_h, f32 x, f32 y, f32 w, f32 h, const f32 tint[4])
{
    if (!tv->white) {
        static const u8 px[4] = { 255, 255, 255, 255 };
        tv->white = mesh_image_update(NULL, px, 1, 1);
    }
    f32 c[4];
    ui_clip(fb_w, fb_h, x, y, w, h, c);
    const f32 uv[4] = { 0, 0, 1, 1 };
    mesh_image_draw(tv->white, c, uv, tint);
}

// The picture's texture, current: a video's newest frame, or the still decoded once.
static bool update(ThemeView *tv, const ThemePicture *p)
{
    if (p->video) {
        u32 w, h, serial;
        const u8 *px = video_picture(p->video, &w, &h, &serial);
        if (!px) return tv->video == p->video && tv->pic;
        if (tv->video != p->video || serial != tv->serial || !tv->pic) {
            tv->pic = mesh_image_update(tv->pic, px, w, h);
            tv->video = p->video, tv->serial = serial, tv->still_key = 0, tv->w = w, tv->h = h;
        }
        return tv->pic != NULL;
    }
    if (tv->still_key != p->still_key || !tv->pic || tv->video) {
        int w, h, n;
        u8 *px = stbi_load_from_memory(p->still, (int)p->still_len, &w, &h, &n, 4);
        if (!px) return false;
        tv->pic = mesh_image_update(tv->pic, px, (u32)w, (u32)h);
        stbi_image_free(px);
        tv->video = NULL, tv->still_key = p->still_key, tv->w = (u32)w, tv->h = (u32)h;
    }
    return tv->pic != NULL;
}

void themeview_draw(ThemeView *tv, ThemePlayer *tp, const FSession *s, u32 fb_w, u32 fb_h)
{
    ThemePicture p;
    if (!tv || !tp || !s || !themeplay_picture(tp, &p) || !update(tv, &p) || !tv->w || !tv->h) return;
    f32 aspect = (f32)tv->w / (f32)tv->h, x, y, w, h;
    f32 px, py, pw, ph;
    bool popup = party_popup_rect(&s->st, s->content, &px, &py, &pw, &ph);
    if (!p.preview || !popup) return;   // (the chooser's preview is the only picture: themeplay_picture)
    // the chooser's preview: above the popup, or beside it when the popup is tall
    h = py - 6.0F;
    if (h > 64.0F) h = 64.0F;
    w = h * aspect;
    if (h >= 26.0F) {
        x = (UI_SPACE_W - w) * 0.5F;
        y = py - h - 3.0F;
    } else {
        w = 60.0F;   // (the 16:9 box leans past the 4:3 edge: the visible area is wider on a wide window)
        h = w / aspect;
        x = px + pw + 3.0F;
        y = py;
    }
    static const f32 shade[4] = { 0.0F, 0.0F, 0.0F, 0.55F }, frame[4] = { 1.0F, 0.84F, 0.43F, 1.0F }, white[4] = { 1, 1, 1, 1 };
    rect(tv, fb_w, fb_h, x - 2.5F, y - 2.5F, w + 5.0F, h + 5.0F, shade);
    rect(tv, fb_w, fb_h, x - 0.8F, y - 0.8F, w + 1.6F, h + 1.6F, frame);
    f32 c[4];
    ui_clip(fb_w, fb_h, x, y, w, h, c);
    const f32 uv[4] = { 0, 0, 1, 1 };
    mesh_image_draw(tv->pic, c, uv, white);
}

// ---- the set stage's background (themeview_backdrop) -----------------------------------------------------------------------
void themeview_set_player(ThemePlayer *tp, const ThemeLib *lib) { s_bd_tp = tp, s_bd_lib = lib; }

// Without a theme player (a run with no audio: a screenshot), this machine's file read once from the library.
static bool lib_still(const ThemeLib *lib, u64 id, u8 **bytes, size_t *len, u64 *key)
{
    const Theme *t = lib ? theme_lib_find(lib, id) : NULL;
    if (!t || t->def.bg != THEME_BG_IMAGE) return false;
    s32 file = t->def.bg_file, audio;
    if (file >= 0 && file < t->def.nfiles && theme_file_kind(t->def.files[file]) == THEME_FILE_VIDEO) theme_fallback(&t->def, file, &file, &audio);
    if (file < 0 || file >= t->def.nfiles || theme_file_kind(t->def.files[file]) != THEME_FILE_IMAGE) return false;
    *key = (id * 0x9E3779B97F4A7C15ull) ^ (u64)file ^ 1u;
    if (*key == s_bd_key && s_bd_pic) return true;   // (decoded already: not read again)
    *bytes = theme_file_read(t, file, len);
    return *bytes != NULL;
}

bool themeview_backdrop(ThemePlayer *tp, const SessionTheme *sst, f64 t, u32 w, u32 h)
{
    if (!sst || !w || !h) return false;
    const char *bdid = sst->bg < THEME_BG_COUNT ? themebd_id(kThemeBgNames[sst->bg]) : NULL;
    if (bdid) return themebd_draw(bdid, t, w, h);
    if (sst->bg != THEME_BG_IMAGE) return false;
    if (!tp) tp = s_bd_tp;
    ThemePicture p;
    u8 *own = NULL;   // (the library's bytes, freed once decoded)
    size_t own_len = 0;
    u64 key = 0;
    if (tp && themeplay_bg_still(tp, sst->id, &p)) key = p.still_key;
    else if (!tp && lib_still(s_bd_lib, sst->id, &own, &own_len, &key)) p.still = own, p.still_len = own_len;
    else return false;
    if (key != s_bd_key || !s_bd_pic) {   // (decoded once per picture)
        int iw, ih, n;
        u8 *px = stbi_load_from_memory(p.still, (int)p.still_len, &iw, &ih, &n, 4);
        free(own);
        if (!px) return false;
        s_bd_pic = mesh_image_update(s_bd_pic, px, (u32)iw, (u32)ih);
        stbi_image_free(px);
        s_bd_key = key, s_bd_w = (u32)iw, s_bd_h = (u32)ih;
    }
    if (!s_bd_pic || !s_bd_w || !s_bd_h) return false;
    // cover: the picture's aspect kept, its overflow on the long side cropped equally from both ends
    const f32 pa = (f32)s_bd_w / (f32)s_bd_h, va = (f32)w / (f32)h;
    f32 uv[4] = { 0.0F, 0.0F, 1.0F, 1.0F };
    if (pa > va) uv[0] = 0.5F - 0.5F * va / pa, uv[2] = 1.0F - uv[0];
    else uv[1] = 0.5F - 0.5F * pa / va, uv[3] = 1.0F - uv[1];
    static const f32 clip[4] = { -1.0F, 1.0F, 1.0F, -1.0F }, white[4] = { 1.0F, 1.0F, 1.0F, 1.0F };
    mesh_image_draw(s_bd_pic, clip, uv, white);
    return true;
}
