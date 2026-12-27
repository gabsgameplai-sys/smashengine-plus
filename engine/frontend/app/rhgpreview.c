// rhgpreview.c — see rhgpreview.h.
#include "rhgpreview.h"

#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "au_clip.h"

#define SLOTS 5   // decoded previews kept (the voices of the last few are still fading when a new one starts)

typedef struct Job {
    char path[512];
    s16 *pcm;
    u32 frames, rate, channels;
    SDL_AtomicInt state;   // 0 running, 1 done (the owner takes it), 2 abandoned (the thread frees it)
} Job;

typedef struct Slot {
    s32 track;             // -1 free
    char path[512];        // its song (a rescan on the next visit can renumber the tracks: a slot is matched by its file too)
    s16 *pcm;
    AuPcm au;
    u32 age;
} Slot;

struct RhgPreview {
    bool offline;
    Slot slot[SLOTS];
    u32 clock;
    Job *job;
    s32 job_track;
    s32 want;              // the track the preview should be on (-1 none)
    s32 playing;           // the slot index playing now (-1 none)
    f64 started_s;         // song second the playing preview started from
    s32 play_track;
    char failed[512];      // the last song that wouldn't decode (not asked for again every frame)
};

static u8 *read_file(const char *path, size_t *n)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    const long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    u8 *b = sz > 0 ? malloc((size_t)sz) : NULL;
    if (b && fread(b, 1, (size_t)sz, f) != (size_t)sz) free(b), b = NULL;
    fclose(f);
    *n = b ? (size_t)sz : 0;
    return b;
}

static bool decode(const char *path, s16 **pcm, u32 *frames, u32 *rate, u32 *channels)
{
    size_t n = 0;
    u8 *b = read_file(path, &n);
    u32 ch = 0;
    s16 *p = b ? au_clip_decode(b, n, frames, &ch, rate) : NULL;
    free(b);
    if (!p || !*frames) {
        free(p);
        return false;
    }
    f32 peak = 0.0F;   // (a theme file's level, as the rhythm mode's and the timing test's)
    const f32 loud = au_clip_loudness(p, *frames, ch, *rate, &peak);
    au_clip_apply_gain(p, (size_t)*frames * ch, au_clip_norm_gain(loud, peak, AU_CLIP_TARGET_DB, AU_CLIP_PEAK_CEILING));
    *pcm = p, *channels = ch;
    return true;
}

bool rhgpv_load_song(const RhgTrack *t, s16 **pcm, u32 *frames, u32 *rate, u32 *channels) { return decode(t->song_path, pcm, frames, rate, channels); }

static int SDLCALL job_run(void *u)
{
    Job *j = u;
    if (!decode(j->path, &j->pcm, &j->frames, &j->rate, &j->channels)) j->pcm = NULL;
    int expect = 0;
    if (!SDL_CompareAndSwapAtomicInt(&j->state, expect, 1)) free(j->pcm), free(j);   // (abandoned: nobody wants it)
    return 0;
}

RhgPreview *rhgpv_create(bool offline)
{
    RhgPreview *pv = calloc(1, sizeof *pv);
    if (!pv) return NULL;
    pv->offline = offline;
    for (s32 i = 0; i < SLOTS; i++) pv->slot[i].track = -1;
    pv->want = pv->playing = pv->job_track = pv->play_track = -1;
    return pv;
}

static void abandon(RhgPreview *pv)
{
    if (!pv->job) return;
    int expect = 0;
    if (!SDL_CompareAndSwapAtomicInt(&pv->job->state, expect, 2)) free(pv->job->pcm), free(pv->job);   // (it had finished)
    pv->job = NULL, pv->job_track = -1;
}

void rhgpv_destroy(RhgPreview *pv, AppAudio *audio)
{
    if (!pv) return;
    app_audio_preview(audio, NULL, 0.0, 0.05F);
    abandon(pv);
    // (the voices fade in a few frames; the samples go once nothing plays them: the app frees these with the audio's own quiet moment)
    for (s32 i = 0; i < SLOTS; i++) free(pv->slot[i].pcm);
    free(pv);
}

static Slot *slot_of(RhgPreview *pv, s32 track, const char *path)
{
    for (s32 i = 0; i < SLOTS; i++)
        if (pv->slot[i].track == track && pv->slot[i].pcm && !strcmp(pv->slot[i].path, path)) return &pv->slot[i];
    return NULL;
}

static Slot *slot_take(RhgPreview *pv)
{
    Slot *best = &pv->slot[0];
    for (s32 i = 0; i < SLOTS; i++) {
        if (pv->slot[i].track < 0) return &pv->slot[i];
        if (pv->slot[i].age < best->age) best = &pv->slot[i];
    }
    free(best->pcm);
    best->pcm = NULL, best->track = -1;
    return best;
}

void rhgpv_update(RhgPreview *pv, AppAudio *audio, RhgTrackList *tracks, s32 sel, s32 settled)
{
    if (!pv || !tracks || tracks->n <= 0 || sel < 0 || sel >= tracks->n) return;
    // the decode in flight finished
    if (pv->job && SDL_GetAtomicInt(&pv->job->state) == 1) {
        Job *j = pv->job;
        pv->job = NULL;
        if (j->pcm) {
            Slot *s = slot_take(pv);
            s->track = pv->job_track, s->pcm = j->pcm, s->age = ++pv->clock;
            snprintf(s->path, sizeof s->path, "%s", j->path);
            s->au = (AuPcm){ s->pcm, j->frames, j->rate, (u8)j->channels, 0, 0 };
            if (s->track < tracks->n && !strcmp(tracks->t[s->track].song_path, j->path)) tracks->t[s->track].length_ms = (s32)((f64)j->frames * 1000.0 / (f64)j->rate);
        } else {
            SDL_Log("rhythm game: can't decode %s", j->path);
            snprintf(pv->failed, sizeof pv->failed, "%s", j->path);
            if (pv->job_track == pv->want) app_audio_preview(audio, NULL, 0.0, 0.3F), pv->playing = -1;   // (the last track's preview doesn't play on under this one)
        }
        free(j);
        pv->job_track = -1;
    }
    if (settled < 10) return;   // (still spinning: no preview for the tracks it passes over)
    if (pv->want != sel) {
        pv->want = sel;
        pv->playing = -1;
        if (pv->job && pv->job_track != sel) abandon(pv);
    }
    Slot *s = slot_of(pv, sel, tracks->t[sel].song_path);
    if (!s) {
        if (pv->job || pv->job_track == sel || !strcmp(pv->failed, tracks->t[sel].song_path)) return;
        Job *j = calloc(1, sizeof *j);
        if (!j) return;
        snprintf(j->path, sizeof j->path, "%s", tracks->t[sel].song_path);
        pv->job = j, pv->job_track = sel;
        if (pv->offline) {   // (no second thread: a screenshot or a WAV render waits for it)
            job_run(j);
            rhgpv_update(pv, audio, tracks, sel, settled);
            return;
        }
        SDL_Thread *th = SDL_CreateThread(job_run, "rhg-decode", j);
        if (th) SDL_DetachThread(th);
        else job_run(j);
        return;
    }
    const RhgTrack *t = &tracks->t[sel];
    if (pv->playing != (s32)(s - pv->slot)) {   // (a different preview, or none yet: start this one)
        const f64 from = (f64)t->preview_ms / 1000.0;
        app_audio_preview(audio, &s->au, from < (f64)s->au.frames / (f64)s->au.rate ? from : 0.0, 0.35F);
        s->age = ++pv->clock;
        pv->started_s = from < (f64)s->au.frames / (f64)s->au.rate ? from : 0.0;
        pv->playing = (s32)(s - pv->slot);
        pv->play_track = sel;
        return;
    }
    // the window ran out (or the file did): round again, crossfaded
    f64 pos;
    if (!app_audio_preview_pos(audio, &pos) || pos > pv->started_s + (f64)RHG_PREVIEW_MS / 1000.0 + 1.0) pv->playing = -1;
}

bool rhgpv_playing(const RhgPreview *pv) { return pv && pv->playing >= 0; }

bool rhgpv_busy(const RhgPreview *pv) { return pv && (pv->want >= 0 || pv->playing >= 0 || pv->job); }

void rhgpv_stop(RhgPreview *pv, AppAudio *audio)
{
    if (!pv) return;
    if (pv->want >= 0 || pv->playing >= 0 || pv->play_track >= 0) app_audio_preview(audio, NULL, 0.0, 0.3F);   // (once: a stop every frame isn't a fade every frame)
    abandon(pv);
    pv->want = pv->playing = pv->play_track = -1;
}
