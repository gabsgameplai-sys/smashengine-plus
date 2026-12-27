// hitmark.c — see hitmark.h.
#include "hitmark.h"

#include <SDL3/SDL.h>
#include <stdlib.h>

#include "camera.h"
#include "mesh.h"
#include "ui_render.h"
#include "uidl.h"

#define MARK_HEIGHT 0.07F      // of the screen's height
#define MARK_BIG_EXTRA 0.40F   // a hit at full strength is this much larger

struct HitMark {
    MeshImage *img;
    u32 serial, w, h, shown;
};

HitMark *hitmark_create(void) { return calloc(1, sizeof(HitMark)); }

void hitmark_destroy(HitMark *hm)
{
    if (!hm) return;
    mesh_image_destroy(hm->img);
    free(hm);
}

void hitmark_draw(HitMark *hm, PackPlayer *pp, u64 now, f32 alpha, const f32 *view_proj, Vec2 cc, Vec2 ch, u32 fb_w, u32 fb_h)
{
    if (!hm || !pp) return;
    hm->shown = 0;
    const u8 *px;
    u32 w, h, serial;
    u32 n;
    const PackMarker *mk = packplay_markers(pp, now, &n);
    bool any = false;
    for (u32 i = 0; i < n; i++) any |= mk[i].live;
    if (!any || !packplay_marker_image(pp, &px, &w, &h, &serial) || !w || !h) return;
    if (!hm->img || hm->serial != serial) {
        hm->img = mesh_image_update(hm->img, px, w, h);
        hm->serial = serial, hm->w = w, hm->h = h;
    }
    if (!hm->img) return;
    f32 x0, y0, x1, y1;
    ui_render_visible(fb_w, fb_h, &x0, &y0, &x1, &y1);
    const f32 H = y1 - y0, W = x1 - x0;
    if (H <= 0.0F || W <= 0.0F) return;
    const f32 aspect = (f32)hm->w / (f32)hm->h;
    for (u32 i = 0; i < n; i++) {
        if (!mk[i].live) continue;
        f32 scale, a;
        packplay_marker_look((f32)(now > mk[i].tick ? now - mk[i].tick : 0) + (now >= mk[i].tick ? alpha : -1.0F), &scale, &a);
        if (scale <= 0.0F || a <= 0.0F) continue;
        const Vec2 u = view_proj ? camera_world_to_ui_vp(view_proj, fb_w, fb_h, (Vec2){ mk[i].x, mk[i].y }) : camera_world_to_ui(cc, ch, fb_w, fb_h, (Vec2){ mk[i].x, mk[i].y });
        const f32 hh = H * MARK_HEIGHT * (1.0F + MARK_BIG_EXTRA * mk[i].big) * scale, ww = hh * aspect;
        const f32 l = u.x - 0.5F * ww, t = u.y - 0.5F * hh;
        const f32 c[4] = { (l - x0) / W * 2.0F - 1.0F, 1.0F - (t - y0) / H * 2.0F, (l + ww - x0) / W * 2.0F - 1.0F, 1.0F - (t + hh - y0) / H * 2.0F };
        const f32 uv[4] = { 0, 0, 1, 1 }, tint[4] = { 1, 1, 1, a };
        mesh_image_draw(hm->img, c, uv, tint);
        hm->shown++;
    }
}
