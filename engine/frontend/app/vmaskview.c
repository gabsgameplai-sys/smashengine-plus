// vmaskview.c — see vmaskview.h.
#include "vmaskview.h"

#include <SDL3/SDL.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "ddraw.h"
#include "mesh.h"
#include "sm_sim.h"
#include "video.h"

struct VmaskView {
    Video *video;
    char path[1024];
    bool failed;          // this path didn't open: the frame stays dark (logged once)
    MeshImage *pic;
    u32 serial;
    f64 last;             // the position asked last (seconds), -1 none
    bool aligned;         // the clock was set to the frame's time once the clip had started (a seek)
};

VmaskView *vmaskview_create(void)
{
    VmaskView *v = calloc(1, sizeof *v);
    if (v) v->last = -1.0;
    return v;
}

void vmaskview_destroy(VmaskView *v)
{
    if (!v) return;
    video_close(v->video);
    mesh_image_destroy(v->pic);
    free(v);
}

void vmaskview_camera(const World *w, u32 fb_w, u32 fb_h, Vec2 *cc, Vec2 *ch)
{
    const VmaskState *m = &w->vmask;
    f32 aspect = fb_h ? (f32)fb_w / (f32)fb_h : 16.0F / 9.0F, ra = m->height > 0.0F ? m->width / m->height : 4.0F / 3.0F;
    cc->x = m->left + m->width * 0.5F, cc->y = m->top - m->height * 0.5F;
    if (aspect >= ra) ch->y = m->height * 0.5F, ch->x = ch->y * aspect;
    else ch->x = m->width * 0.5F, ch->y = ch->x / aspect;
}

static bool open_clip(VmaskView *v, const char *path, bool offline)
{
    if (v->video && !strcmp(v->path, path)) return true;
    if (v->failed && !strcmp(v->path, path)) return false;
    video_close(v->video);
    v->video = NULL;
    v->last = -1.0;
    v->aligned = false;
    snprintf(v->path, sizeof v->path, "%s", path);
    VideoSource src = { NULL, 0, path };
    VideoOpen o = { VIDEO_PICTURE, 1280, 960, 1.0F, 0.0F };
    char err[256];
    v->video = video_open(&src, &o, err, sizeof err);
    v->failed = !v->video;
    if (!v->video) {
        SDL_Log("videomask: the picture can't play (%s): the stage stays dark (the mask still decides)", err);
        return false;
    }
    if (offline) video_set_blocking(v->video, true);
    return true;
}

void vmaskview_draw(VmaskView *v, const char *path, const World *w, Vec2 cc, Vec2 ch, bool offline)
{
    const VmaskState *m = &w->vmask;
    if (!v || !path || !*path || !m->on || !m->fps_num || !open_clip(v, path, offline)) return;
    // the frame the sim sampled for the tick shown (vmask_step: the tick that just ran), its middle as the clock
    u32 f = vmask_frame_at(w->go_tick, m->fps_num, m->fps_den, m->nframes, w->tick ? w->tick - 1 : 0);
    f64 pos = ((f64)f + 0.5) * (f64)m->fps_den / (f64)m->fps_num;
    u64 now = (u64)(pos * 1000.0);
    // The clip's clock is pos0 + (now - t0): fed the frame's own time as `now` it reads that time once a seek has made
    // pos0 = t0 (the clip starts its clock whenever its decoders are primed, so the first picture is followed by one
    // seek). A jump (the loop's wrap, a replay seek) seeks too: a tick sets the clock's `now`, the seek, a tick takes
    // the picture.
    video_tick(v->video, now);
    bool jump = v->last >= 0.0 && (pos < v->last - 1e-6 || pos > v->last + 0.5);
    if (jump || (!v->aligned && video_picture(v->video, NULL, NULL, NULL))) {
        video_seek(v->video, pos);
        video_tick(v->video, now);
        v->aligned = true;
    }
    v->last = pos;
    u32 pw, ph, serial;
    const u8 *px = video_picture(v->video, &pw, &ph, &serial);
    if (px && (serial != v->serial || !v->pic)) {
        v->pic = mesh_image_update(v->pic, px, pw, ph);
        v->serial = serial;
    }
    if (!v->pic) return;
    // R in clip space (the camera: clip = (world - cc) / ch at z = 0, the picture's plane as seen)
    f32 clip[4] = { (m->left - cc.x) / ch.x, (m->top - cc.y) / ch.y, (m->left + m->width - cc.x) / ch.x, (m->top - m->height - cc.y) / ch.y };
    static const f32 uv[4] = { 0, 0, 1, 1 }, white[4] = { 1, 1, 1, 1 };
    mesh_image_draw(v->pic, clip, uv, white);
}

void vmaskview_platforms(const World *w, f32 sc)
{
    const Stage *st = world_stage(w);
    if (!st) return;
    // a grey band with a dark and a light edge: visible on white and on black
    const u32 grey = dd_rgba(128, 128, 136, 255), dark = dd_rgba(20, 20, 24, 255), light = dd_rgba(235, 235, 240, 255);
    for (s32 l = 0; l < st->nlines; l++) {
        if (stage_line_absent(st, l) || !stage_line_on(st, l)) continue;
        u8 kind = st->lines[l].kind;
        bool floor = kind == SM_LINE_FLOOR, pass = floor && (stage_line_flags(st, l, 0) & SM_SURF_PASS);
        for (s32 i = 0; i + 1 < st->lines[l].nverts; i++) {
            Vec2 a = stage_line_vert(st, l, i), b = stage_line_vert(st, l, i + 1);
            a.x *= sc, a.y *= sc, b.x *= sc, b.y *= sc;
            if (!floor) {
                ddraw_line(a, b, grey);
                continue;
            }
            // the floor's surface light, a band of grey under it, its underside dark (a platform: thinner)
            s32 n = pass ? 3 : 6;
            for (s32 k = 0; k <= n; k++) {
                f32 d = 0.35F * (f32)k;
                ddraw_line((Vec2){ a.x, a.y - d }, (Vec2){ b.x, b.y - d }, k == 0 ? light : k == n ? dark : grey);
            }
        }
    }
}
