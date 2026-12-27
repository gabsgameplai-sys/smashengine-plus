// songart.c — see songart.h.
#include "songart.h"

#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "covertag.h"
#include "mesh.h"
#include "rm_fit.h"
#include "sm_filepack.h"
#include "stb_image.h"   // (app/css: cssview.c holds the implementation)
#include "ui_render.h"
#include "video.h"

#define ART_PX 256        // the cover's texture: the popup's square is at most ~260 px on a 4K window
#define ART_CACHE 12      // (more than a popup's options: every row's cover is drawn)
#define ART_MAX_BYTES (32u << 20)

typedef struct ArtJob {
    char path[1024];      // a file to read, or
    u8 *bytes;            // bytes already here (a streamed file; the job frees them)
    size_t len;
    u8 *rgba;             // the result: ART_PX x ART_PX straight RGBA, NULL on failure
    SDL_AtomicInt done;
} ArtJob;

typedef struct ArtEntry {
    u64 key;
    MeshImage *img;
    ArtJob *job;          // in flight
    bool failed;
    u32 used;             // the frame it was last drawn (eviction)
} ArtEntry;

struct SongArt {
    ArtEntry e[ART_CACHE];
    u32 frame;
};

SongArt *songart_create(void) { return calloc(1, sizeof(SongArt)); }

static void job_free(ArtJob *j)
{
    if (!j) return;
    free(j->bytes);
    free(j->rgba);
    free(j);
}

void songart_destroy(SongArt *sa)
{
    if (!sa) return;
    for (s32 i = 0; i < ART_CACHE; i++) {
        mesh_image_destroy(sa->e[i].img);
        if (sa->e[i].job) {
            // a worker still running owns it until it finishes: wait (the app is quitting)
            while (!SDL_GetAtomicInt(&sa->e[i].job->done)) SDL_Delay(1);
            job_free(sa->e[i].job);
        }
    }
    free(sa);
}

static bool ext_is(const char *path, const char *const *exts, size_t n)
{
    const char *dot = strrchr(path, '.'), *slash = strrchr(path, '/');
    if (!dot || (slash && slash > dot)) return false;
    for (size_t i = 0; i < n; i++)
        if (!SDL_strcasecmp(dot, exts[i])) return true;
    return false;
}

// A video's still (the Rhythm Game's song covers: a song with a video beside it and no picture): the frame a fifth of the way in, straight
// RGBA (malloc), as the themes' video art is cut (theme_media.video_art). NULL: no picture (or a build without video).
static u8 *video_still(const char *path, int *w, int *h)
{
    VideoSource src = { NULL, 0, path };
    VideoOpen o = { VIDEO_PICTURE, 512, 512, 1.0F, 0.0F };
    char err[160];
    Video *v = video_open(&src, &o, err, sizeof err);
    if (!v) return NULL;
    video_set_blocking(v, true);   // (this thread waits for the decoders: the picture asked for, not a dropped one)
    const f64 d = video_duration(v);
    if (d > 1.0) video_seek(v, d * 0.2);
    u8 *out = NULL;
    for (s32 k = 0; k < 4 && !out && !video_failed(v); k++) {
        video_tick(v, (u64)k * 17u);
        u32 pw = 0, ph = 0;
        const u8 *p = video_picture(v, &pw, &ph, NULL);
        if (p && pw && ph && pw <= 4096 && ph <= 4096 && (out = malloc((size_t)pw * ph * 4))) memcpy(out, p, (size_t)pw * ph * 4), *w = (int)pw, *h = (int)ph;
    }
    video_close(v);
    return out;
}

// Decode, crop the centred square, resample (premultiplied box filter), make straight again. The file is a picture (PNG, JPEG), a video
// (its still) or a song (its embedded cover: covertag.h).
static void job_run(ArtJob *j)
{
    static const char *const kVid[] = { ".mp4", ".webm", ".mkv", ".mov" }, *const kAud[] = { ".mp3", ".flac" };
    const bool vid = !j->bytes && j->path[0] && ext_is(j->path, kVid, 4);
    if (!j->bytes && j->path[0] && ext_is(j->path, kAud, 2)) j->bytes = covertag_read(j->path, &j->len);
    else if (!j->bytes && j->path[0] && !vid) {
        u64 n = 0;   // (loose, or in a pack: sm_filepack.h; the credits' thumbnails are WEEB TRASH's pictures)
        if (smfile_stat(j->path, &n, NULL) && n > 0 && n <= ART_MAX_BYTES && (j->bytes = smfile_read(j->path, &j->len)) && j->len != n) {
            free(j->bytes), j->bytes = NULL, j->len = 0;   // (changed under us: none this time)
        }
    }
    int w = 0, h = 0, nc = 0;
    u8 *px = vid ? video_still(j->path, &w, &h) : j->len ? stbi_load_from_memory(j->bytes, (int)j->len, &w, &h, &nc, 4) : NULL;
    if (px && w > 0 && h > 0 && w <= 16384 && h <= 16384) {
        RmImage src = { (u16)w, (u16)h, px };
        // the centred square (a cover that isn't square is cropped, never squashed)
        RmFitRect r;
        f32 fw = w >= h ? (f32)h / (f32)w : 1.0F, fh = w >= h ? 1.0F : (f32)w / (f32)h;
        r.x0 = (1.0F - fw) * 0.5F, r.x1 = r.x0 + fw, r.y0 = (1.0F - fh) * 0.5F, r.y1 = r.y0 + fh;
        RmImage out = { 0 };
        if (rm_fit_crop(&src, r, false, ART_PX, ART_PX, &out)) {
            for (size_t i = 0; i < (size_t)ART_PX * ART_PX; i++) {   // premultiplied -> straight (mesh images)
                u8 *p = out.rgba + 4 * i;
                if (p[3] && p[3] < 255)
                    for (int c = 0; c < 3; c++) {
                        u32 v = ((u32)p[c] * 255u + p[3] / 2u) / p[3];
                        p[c] = (u8)(v > 255u ? 255u : v);
                    }
            }
            j->rgba = out.rgba;
        }
    }
    if (px && vid) free(px);
    else if (px) stbi_image_free(px);
    free(j->bytes);
    j->bytes = NULL;
    SDL_SetAtomicInt(&j->done, 1);
}

static int SDLCALL job_thread(void *p)
{
    job_run(p);
    return 0;
}

// A UI-space rectangle as clip space (themeview.c's).
static void ui_clip(u32 fb_w, u32 fb_h, f32 x, f32 y, f32 w, f32 h, f32 out[4])
{
    f32 x0, y0, x1, y1;
    ui_render_visible(fb_w, fb_h, &x0, &y0, &x1, &y1);
    out[0] = (x - x0) / (x1 - x0) * 2.0F - 1.0F;
    out[2] = (x + w - x0) / (x1 - x0) * 2.0F - 1.0F;
    out[1] = 1.0F - (y - y0) / (y1 - y0) * 2.0F;
    out[3] = 1.0F - (y + h - y0) / (y1 - y0) * 2.0F;
}

// The cover's source: a key, and a path. False: none.
static bool source(const ThemeLib *lib, const SongLib *songs, const SessionContent *c, const PartyArt *a, u64 *key, char *path, size_t n,
                   u8 **bytes, size_t *len)
{
    *bytes = NULL;
    path[0] = 0;
    if (a->theme >= 0) {
        if (a->theme >= c->nthemes || a->file < 0) return false;
        u64 id = c->themes[a->theme].id;
        *key = sm_hash64(&id, sizeof id, 0x41525431ull + (u64)a->file);
        const Theme *t = theme_lib_find(lib, id);
        return t && theme_file_path(t, a->file, path, n);
    }
    if (a->stage < 0 || a->stage >= c->nstages || a->track < 1 || a->track > c->stages[a->stage].ntracks) return false;
    const SessionStage *st = &c->stages[a->stage];
    const char *id = st->tracks[a->track - 1];
    *key = sm_hash64(id, strlen(id), 0x41525432ull + (u64)st->game);
    return theme_songlib_track_art(songs, st->game, id, path, n);
}

static void draw_one(SongArt *sa, const ThemeLib *lib, const SongLib *songs, const FSession *s, s32 opt, u32 fb_w, u32 fb_h, bool sync);

// A new frame: finished decodes are uploaded.
static void begin_frame(SongArt *sa)
{
    sa->frame++;
    for (s32 i = 0; i < ART_CACHE; i++) {
        ArtEntry *e = &sa->e[i];
        if (!e->job || !SDL_GetAtomicInt(&e->job->done)) continue;
        if (e->job->rgba) e->img = mesh_image_update(e->img, e->job->rgba, ART_PX, ART_PX);
        else e->failed = true;
        job_free(e->job);
        e->job = NULL;
    }
}

void songart_draw(SongArt *sa, const ThemeLib *lib, const SongLib *songs, const FSession *s, u32 fb_w, u32 fb_h, bool sync)
{
    if (!sa || !s || !s->content) return;
    begin_frame(sa);
    for (s32 i = 0; i < s->st.party.nopt; i++) draw_one(sa, lib, songs, s, i, fb_w, fb_h, sync);
}

// The cache slot holding `key`'s cover (decoded, decoding or failed), else NULL.
static ArtEntry *find_entry(SongArt *sa, u64 key)
{
    for (s32 i = 0; i < ART_CACHE; i++)
        if (sa->e[i].key == key && (sa->e[i].img || sa->e[i].job || sa->e[i].failed)) return &sa->e[i];
    return NULL;
}

// Start `key`'s cover from a file (or bytes the job takes): the least recently drawn slot without a job in flight.
static ArtEntry *start_entry(SongArt *sa, u64 key, const char *path, u8 *bytes, size_t len, bool sync)
{
    ArtEntry *e = NULL;
    for (s32 i = 0; i < ART_CACHE; i++) {
        ArtEntry *c = &sa->e[i];
        if (c->job) continue;
        if (!e || c->used < e->used) e = c;
    }
    if (!e) {
        free(bytes);
        return NULL;
    }
    mesh_image_destroy(e->img);
    memset(e, 0, sizeof *e);
    e->key = key;
    ArtJob *j = calloc(1, sizeof *j);
    if (path) snprintf(j->path, sizeof j->path, "%s", path);
    j->bytes = bytes, j->len = len;
    if (!sync) {
        SDL_Thread *th = SDL_CreateThread(job_thread, "songart", j);
        if (th) {
            SDL_DetachThread(th);
            e->job = j;
            return e;
        }
    }
    job_run(j);   // (sync, or no thread: on the spot)
    if (j->rgba) e->img = mesh_image_update(NULL, j->rgba, ART_PX, ART_PX);
    else e->failed = true;
    job_free(j);
    return e;
}

struct MeshImage *songart_image(SongArt *sa, u64 key, SongArtPath path_of, void *user, bool sync, bool fetch)
{
    if (!sa || !key) return NULL;
    if (!fetch) {
        ArtEntry *e = find_entry(sa, key);
        if (e) e->used = sa->frame;
        return e ? e->img : NULL;
    }
    begin_frame(sa);
    ArtEntry *e = find_entry(sa, key);
    char path[1024];
    if (!e) {
        if (!path_of || !path_of(user, path, sizeof path)) return NULL;
        if (!(e = start_entry(sa, key, path, NULL, 0, sync))) return NULL;
    }
    e->used = sa->frame;
    return e->img;
}

void songart_draw_at(SongArt *sa, u64 key, SongArtPath path_of, void *user, f32 x, f32 y, f32 w, f32 h, u32 fb_w, u32 fb_h, bool sync, f32 alpha)
{
    if (!sa || !key) return;
    begin_frame(sa);
    ArtEntry *e = find_entry(sa, key);
    char path[1024];
    if (!e) {
        if (!path_of || !path_of(user, path, sizeof path)) return;   // none (or not here yet)
        e = start_entry(sa, key, path, NULL, 0, sync);
        if (!e) return;
    }
    e->used = sa->frame;
    if (!e->img) return;   // decoding, or it failed: whatever is under it shows
    f32 cl[4];
    ui_clip(fb_w, fb_h, x, y, w, h, cl);
    static const f32 uv[4] = { 0, 0, 1, 1 };
    const f32 tint[4] = { 1, 1, 1, alpha };   // (alpha: the panel's own fade)
    mesh_image_draw(e->img, cl, uv, tint);
}

// Option i's cover: cached, else decoded (on a thread unless `sync`), drawn once it is here.
static void draw_one(SongArt *sa, const ThemeLib *lib, const SongLib *songs, const FSession *s, s32 opt, u32 fb_w, u32 fb_h, bool sync)
{
    f32 x, y, w, h;
    PartyArt a;
    if (!party_art_rect(&s->st, s->content, opt, &x, &y, &w, &h, &a)) return;
    u64 key = 0;
    char path[1024];
    u8 *bytes = NULL;
    size_t len = 0;
    ArtEntry *e = NULL;
    // (the key first, cheaply: the source is looked up only for a cover not cached)
    if (a.theme >= 0 && a.theme < s->content->nthemes) {
        u64 id = s->content->themes[a.theme].id;
        key = sm_hash64(&id, sizeof id, 0x41525431ull + (u64)a.file);
    } else if (a.stage >= 0 && a.stage < s->content->nstages && a.track >= 1 && a.track <= s->content->stages[a.stage].ntracks) {
        const char *id = s->content->stages[a.stage].tracks[a.track - 1];
        key = sm_hash64(id, strlen(id), 0x41525432ull + (u64)s->content->stages[a.stage].game);
    }
    e = find_entry(sa, key);
    if (!e) {
        u64 k2;
        if (!source(lib, songs, s->content, &a, &k2, path, sizeof path, &bytes, &len)) return;   // none (or not here yet)
        if (!(e = start_entry(sa, key, path, bytes, len, sync))) return;
    }
    e->used = sa->frame;
    if (!e->img) return;   // decoding, or it failed: the sleeve shows
    f32 cl[4];
    const f32 inset = 0.6F;   // inside party_emit's frame
    ui_clip(fb_w, fb_h, x + inset, y + inset, w - 2.0F * inset, h - 2.0F * inset, cl);
    static const f32 uv[4] = { 0, 0, 1, 1 }, white[4] = { 1, 1, 1, 1 };
    mesh_image_draw(e->img, cl, uv, white);
}
