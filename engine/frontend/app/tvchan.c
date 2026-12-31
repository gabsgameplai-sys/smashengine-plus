// tvchan.c — the Random button's TV channel (tvchan.h).
#include "tvchan.h"
#include "au_own.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <SDL3/SDL.h>

#define TV_PICTURE_W 640
#define TV_PICTURE_H 360

// ---- the playlist ----

static void copy(char *dst, size_t n, const char *s) { snprintf(dst, n, "%s", s); }

static bool ok_url(const char *u) { return !strncmp(u, "http://", 7) || !strncmp(u, "https://", 8); }

static bool ok_file(const char *f) { return f[0] && !strchr(f, '/') && !strchr(f, '\\') && strcmp(f, "..") && f[0] != '.'; }

void tv_playlist_parse(TvPlaylist *pl, const char *text)
{
    memset(pl, 0, sizeof *pl);
    TvItem cur;
    bool in = false;
    memset(&cur, 0, sizeof cur);
    cur.gain = 1.0F;
    for (const char *p = text ? text : ""; ; ) {
        const bool end = !*p;
        const char *e = end ? p : strchr(p, '\n');
        size_t len = e ? (size_t)(e - p) : strlen(p);
        char line[512];
        snprintf(line, sizeof line, "%.*s", (int)(len < sizeof line - 1 ? len : sizeof line - 1), p);
        char *l = line;
        while (isspace((unsigned char)*l)) l++;
        const bool header = !strncmp(l, "[[video]]", 9);
        if (header || end) {   // a block closes: keep it when whole
            if (in && ok_file(cur.file) && cur.title[0] && ok_url(cur.url) && pl->n < TV_MAX) {
                if (cur.duration <= 0.0F) cur.duration = 60.0F;
                pl->it[pl->n++] = cur;
            }
            memset(&cur, 0, sizeof cur);
            cur.gain = 1.0F;
            in = header;
        } else if (in && *l && *l != '#') {
            char *eq = strchr(l, '=');
            if (eq) {
                *eq = 0;
                char *k = l, *v = eq + 1;
                for (char *q = k + strlen(k); q > k && isspace((unsigned char)q[-1]); ) *--q = 0;
                while (isspace((unsigned char)*v)) v++;
                if (*v == '"') {
                    v++;
                    char *q = strrchr(v, '"');
                    if (q) *q = 0;
                    if (!strcmp(k, "file")) copy(cur.file, sizeof cur.file, v);
                    else if (!strcmp(k, "title")) copy(cur.title, sizeof cur.title, v);
                    else if (!strcmp(k, "uploader")) copy(cur.uploader, sizeof cur.uploader, v);
                    else if (!strcmp(k, "url")) copy(cur.url, sizeof cur.url, v);
                } else {
                    const f32 x = (f32)atof(v);
                    if (!strcmp(k, "duration")) cur.duration = x;
                    else if (!strcmp(k, "gain") && x > 0.0F && x <= 4.0F) cur.gain = x;
                }
            }
        }
        if (end) break;
        p = e + 1;
    }
}

s32 tv_schedule(const TvPlaylist *pl, u32 present, f64 now_s, f64 *offset)
{
    f64 total = 0.0;
    for (s32 i = 0; i < pl->n; i++)
        if (present >> i & 1u) total += (f64)pl->it[i].duration;
    if (total <= 0.0) return -1;
    f64 at = now_s - total * (f64)(s64)(now_s / total);
    if (at < 0.0) at += total;
    s32 last = -1;
    for (s32 i = 0; i < pl->n; i++) {
        if (!(present >> i & 1u)) continue;
        last = i;
        if (at < (f64)pl->it[i].duration) {
            if (offset) *offset = at;
            return i;
        }
        at -= (f64)pl->it[i].duration;
    }
    if (offset) *offset = 0.0;
    return last;
}

// ---- the channel ----

struct TvChan {
    char dir[1024];
    TvPlaylist pl;
    u32 present;               // bit i: pl.it[i]'s file is here
    u32 bad;                   // bit i: it failed to open or play
    bool audio, offline;
    s32 cur;                   // the open item (-1 none)
    Video *v;
    AuStream au;
    u64 last_ms;
    bool have_last;
    u64 hover_ms;              // how long the cursor has rested on the button
    f32 g;                     // the channel's sound, 0 .. 1
    bool card;                 // the card is due
    f64 now_override;          // $SM_TV_AT: a fixed epoch second for the schedule (tests, captures); < 0 none
};

TvChan *tv_create(const char *dir, bool audio, bool offline)
{
    AU_OWN();
    TvChan *t = calloc(1, sizeof *t);
    if (!t) return NULL;
    snprintf(t->dir, sizeof t->dir, "%s", dir ? dir : "");
    t->audio = audio, t->offline = offline, t->cur = -1, t->now_override = -1.0;
    const char *at = SDL_getenv("SM_TV_AT");
    if (at && *at) t->now_override = atof(at);
    if (!video_available()) return t;
    char path[1200];
    snprintf(path, sizeof path, "%s/playlist.toml", t->dir);
    size_t len = 0;
    char *text = SDL_LoadFile(path, &len);
    if (!text) return t;
    tv_playlist_parse(&t->pl, text);
    SDL_free(text);
    for (s32 i = 0; i < t->pl.n; i++) {
        snprintf(path, sizeof path, "%s/media/%s", t->dir, t->pl.it[i].file);
        SDL_PathInfo pi;
        if (SDL_GetPathInfo(path, &pi) && pi.type == SDL_PATHTYPE_FILE) t->present |= 1u << i;
    }
    SDL_Log("tv: %d clips in the playlist, %d on this machine", (int)t->pl.n, (int)__builtin_popcount(t->present));
    return t;
}

static void close_clip(TvChan *t)
{
    if (t->v) video_close(t->v);
    t->v = NULL;
    t->au = (AuStream){ 0 };
    t->cur = -1;
}

void tv_destroy(TvChan *t)
{
    AU_OWN();
    if (!t) return;
    close_clip(t);
    free(t);
}

bool tv_available(const TvChan *t) { AU_OWN(); return t && (t->present & ~t->bad) != 0; }

static bool open_clip(TvChan *t, s32 i, f64 at)
{
    char path[1200], err[160];
    snprintf(path, sizeof path, "%s/media/%s", t->dir, t->pl.it[i].file);
    VideoSource src = { NULL, 0, path };
    VideoOpen o = { VIDEO_PICTURE | (t->audio ? VIDEO_AUDIO : 0), TV_PICTURE_W, TV_PICTURE_H, t->pl.it[i].gain, 0.0F };
    Video *v = video_open(&src, &o, err, sizeof err);
    if (!v) {
        SDL_Log("tv: %s: %s", t->pl.it[i].file, err);
        t->bad |= 1u << i;
        return false;
    }
    video_set_blocking(v, t->offline);
    if (at > 0.5 && at < video_duration(v) - 1.0) video_seek(v, at);
    t->v = v, t->cur = i;
    t->au = t->audio && video_has_audio(v) ? video_audio(v) : (AuStream){ 0 };
    SDL_Log("tv: on air: %s (%.0f s in)", t->pl.it[i].title, at);
    return true;
}

static f64 epoch_s(const TvChan *t)
{
    return t->now_override >= 0.0 ? t->now_override : (f64)time(NULL);
}

void tv_frame(TvChan *t, u64 now_ms, bool screen, bool hover)
{
    AU_OWN();
    if (!t) return;
    const u64 dt = t->have_last && now_ms > t->last_ms ? (now_ms - t->last_ms > 100 ? 100 : now_ms - t->last_ms) : 0;
    t->last_ms = now_ms, t->have_last = true;
    // the clip: open while the select is on screen, the next one when it has played out, closed (kept on the schedule) when it leaves
    if (!screen || !tv_available(t)) {
        if (t->v) close_clip(t);
    } else {
        if (t->v && (video_failed(t->v) || video_ended(t->v))) {
            const s32 was = t->cur;
            const bool failed = video_failed(t->v);
            if (failed) t->bad |= 1u << was;
            close_clip(t);
            // (played out: the next present one from its start; the schedule resumes from the wall clock on the next visit)
            for (s32 k = 1; k <= t->pl.n && !t->v; k++) {
                const s32 i = (was + k) % t->pl.n;
                if ((t->present & ~t->bad) >> i & 1u) open_clip(t, i, 0.0);
            }
        }
        if (!t->v && tv_available(t)) {
            f64 off = 0.0;
            const s32 i = tv_schedule(&t->pl, t->present & ~t->bad, epoch_s(t), &off);
            if (i >= 0 && !open_clip(t, i, off)) return;   // (a failed open marks it bad; the next frame draws another)
        }
        if (t->v) video_tick(t->v, now_ms);
    }
    // the sound: a cursor that has rested turns it on over TV_FADE_IN_MS; leaving turns it off over TV_FADE_OUT_MS. A clip without a
    // sound track still goes live and shows its card, but the music isn't faded out for silence (g stays 0).
    const bool pic = t->v && video_has_picture(t->v), can = pic && t->au.read;
    t->hover_ms = hover && screen ? t->hover_ms + dt : 0;
    const bool heard = can && hover && t->hover_ms >= TV_HOVER_MS;
    if (heard) t->g += (f32)dt / (f32)TV_FADE_IN_MS;
    else t->g -= (f32)dt / (f32)TV_FADE_OUT_MS;
    t->g = t->g < 0.0F ? 0.0F : t->g > 1.0F ? 1.0F : t->g;
    if (!can) t->g = 0.0F;
    const bool card = pic && hover && t->hover_ms >= TV_HOVER_MS;
    if (card != t->card)
        SDL_Log("tv: %s at %llu ms", card ? (can ? "the sound fades in (the card is up)" : "the card is up (a silent clip: the music plays on)")
                                          : "the cursor left: the music fades back", (unsigned long long)now_ms);
    t->card = card;
}

Video *tv_video(const TvChan *t) { return t ? t->v : NULL; }
f32 tv_music_gain(const TvChan *t) { AU_OWN(); return t ? sqrtf(1.0F - t->g) : 1.0F; }
f32 tv_sound_gain(const TvChan *t) { AU_OWN(); return t ? sqrtf(t->g) : 0.0F; }
bool tv_live(const TvChan *t) { return t && t->card; }
const TvItem *tv_card(const TvChan *t) { return t && t->card && t->cur >= 0 ? &t->pl.it[t->cur] : NULL; }

void tv_render_add(TvChan *t, f32 *out, u32 frames, f32 vol)
{
    AU_OWN();
    if (!t || !t->v || !t->au.read) return;
    static s16 buf[4096 * 2];
    const f32 g = tv_sound_gain(t) * vol * (1.0F / 32768.0F);
    for (u32 at = 0; at < frames;) {
        const u32 n = frames - at > 4096 ? 4096 : frames - at;
        const u32 got = t->au.read(t->au.user, buf, n);
        for (u32 i = 0; i < 2 * got; i++) {
            f32 v = out[2 * at + i] + (f32)buf[i] * g;
            out[2 * at + i] = v > AU_OUT_CEILING ? AU_OUT_CEILING : v < -AU_OUT_CEILING ? -AU_OUT_CEILING : v;
        }
        if (got < n) break;
        at += n;
    }
}
