// themeplay.c — see themeplay.h. Presentation only: reads the FSession, never writes it.
#include "themeplay.h"
#include "au_own.h"
#include "sevent.h"

#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "au_clip.h"
#include "gamesong.h"
#include "sm_cache.h"
#include "themesnd.h"
#include "ui/css_bg.h"
#include "video.h"

#define TP_FILES 160
#define PREVIEW_MS 6000
#define MUSIC_FADE (AU_RATE / 10)
#define RESUME_FADE (AU_RATE / 100)
#define GAIN_VERSION THEME_GAIN_VERSION
#define GAIN_SECONDS 60.0        // a video's loudness is measured on its first minute
#define BG_MAX_W 1920
#define BG_MAX_H 1080
#define RANDOM_MAX_W 960         // the Random button's art: a small picture (FRONTEND §3.13 "Random")
#define RANDOM_MAX_H 540
#define END_FADE_S AU_CLIP_END_FADE_S   // a song's `end` (theme.h): it fades out over its last half second, ending on the end
#define SEAM_FADE_S 0.02         // a looping song's seam (its end back to its start): a short fade out, then in

typedef struct TpFile {
    u64 id;                 // the theme
    s32 file;               // its index
    u8 kind;                // ThemeFileKind
    u8 *bytes;              // the file (owned); NULL for a local video (the player reads `path`)
    size_t len;
    char path[700];
    u64 hash, size;         // the content hash and length (the gain's key)
    f32 gain;               // the normalising gain (au_clip.h)
    bool gain_known, failed;
    s16 *pcm_data;          // decoded, gain applied (a clip: the sound replacement's)
    AuPcm pcm;
} TpFile;

typedef struct TpMusic {
    u64 id;
    s32 file;               // -1 none
    bool loop, preview;
} TpMusic;

// A song's window (its `start` and `end`, theme.h) over a source's stream, as the mixer's music: it counts the frames read
// (at the source's rate, from the file's start), fades out before the end and stops there, or, looping, goes back to the
// start (a short fade across the seam). Never read past the end. Heap: the mixer holds its address while a TpSrc moves.
typedef struct TpWin {
    AuClipStream *clip;     // the source (one of the three; owned by the TpSrc)
    Video *video;
    GameSong *game;
    u32 rate;
    u64 pos, start, end;    // frames; end 0: none (a game track's start alone)
    u32 fade, in_len, in_left;
    f64 start_s;
    bool loop, done;
    u32 seams;              // loops made
} TpWin;

// What plays for a TpMusic: an audio file's stream, a video (its sound, its picture), or a video's fallbacks.
typedef struct TpSrc {
    TpMusic want;
    bool live;
    AuClipStream *clip;
    Video *video;
    GameSong *game;         // a game's own track (theme.h theme_game_ref), read from that game's files
    TpWin *win;             // its `end` (or a game track's `start`): the mixer reads this instead
    s32 sound, still;       // the file whose sound plays, the fallback still shown (-1 none)
    bool fallback;
    u64 since_ms;
    u64 tick;               // held: the displayed tick the switch away happened at
} TpSrc;

typedef struct TpBg {
    u64 id;                 // the theme whose background this is (0 none)
    Video *video;
    bool pending;           // waiting on something (the definition, a streamed file): asked again each frame
    bool fallback;
    bool parked;            // a video closed while the CSS can't be on screen (LOADING, a match): opened again after
    u64 key;                // what the CSS was asked for last (requests are made once)
    // the video's file (open or parked): only that file's clip is kept or resumed, never another theme's
    u64 vid_id, vid_hash;
    s32 vid_file;
    f64 resume;             // a parked clip's place (seconds into its timeline)
} TpBg;

struct ThemePlayer {
    AuMixer mix;
    const ThemeLib *lib;
    u8 local;
    bool offline;
    f32 latency;
    TpFile files[TP_FILES];
    s32 nfiles;
    // the music now, and what it switched away from until that switch is confirmed (themeplay.h "Rollback")
    TpSrc cur, held;
    TpSrc retiring;         // a confirmed switch's old music the mixer is still fading out
    bool owned;             // the games' music muted
    bool hush;              // another song has the room (a cinematic's): the music fades out and waits at its place
    f32 hush_g;             // its gain now
    bool yield_results;     // the results screen's music is the game's own (audio.c's victory cue): the theme plays none over it
    // a preview: the popup it belongs to, the presses seen, until when it plays
    u8 prev_seq, prev_seen;
    u64 preview_until, now_ms;
    TpMusic preview;
    // the room theme's definition (its sound map) and agreed files, and the background applied
    u64 theme_id;
    const ThemeDef *def;
    u64 agreed;             // its files every peer has
    TpBg bg, rnd;           // the background; the Random button's art (theme.toml random_art)
    char bgname[64], rndname[64];
    s16 scratch[4096 * 2];
    u32 musics, previews, clips, replaced;
    u32 videos_opened, fallbacks, video_failures, resumed;
};

static void src_close(ThemePlayer *tp, TpSrc *s);

ThemePlayer *themeplay_create(void)
{
    AU_OWN();
    ThemePlayer *tp = calloc(1, sizeof *tp);
    au_mix_init(&tp->mix);
    tp->hush_g = 1.0F;
    tp->cur.want.file = tp->preview.file = -1;
    tp->cur.sound = tp->cur.still = tp->held.sound = tp->held.still = -1;
    snprintf(tp->bgname, sizeof tp->bgname, "default");
    snprintf(tp->rndname, sizeof tp->rndname, "none");
    return tp;
}

void themeplay_destroy(ThemePlayer *tp)
{
    AU_OWN();
    if (!tp) return;
    au_voice_kill_all(&tp->mix);
    tp->mix.music.read = NULL;
    tp->mix.music_on = false;
    src_close(tp, &tp->cur);
    src_close(tp, &tp->held);
    src_close(tp, &tp->retiring);
    if (tp->bg.video) css_bg_set_video(NULL);
    video_close(tp->bg.video);
    if (tp->rnd.video) css_random_set_video(NULL);
    video_close(tp->rnd.video);
    for (s32 i = 0; i < tp->nfiles; i++) free(tp->files[i].bytes), free(tp->files[i].pcm_data);
    SDL_Log("theme: %u musics, %u previews, %u clips (%u sounds replaced); %u videos, %u fallbacks (%u failed)",
            tp->musics, tp->previews, tp->clips, tp->replaced, tp->videos_opened, tp->fallbacks, tp->video_failures);
    free(tp);
}

void themeplay_set_lib(ThemePlayer *tp, const ThemeLib *lib)
{
    AU_OWN();
    if (tp) tp->lib = lib;
}
void themeplay_set_local(ThemePlayer *tp, u8 streams)
{
    AU_OWN();
    if (tp) tp->local = streams;
}
void themeplay_set_offline(ThemePlayer *tp, bool on)
{
    AU_OWN();
    if (tp) tp->offline = on;
}
void themeplay_set_latency(ThemePlayer *tp, f32 seconds)
{
    AU_OWN();
    if (tp) tp->latency = seconds;
}

// --- files ---------------------------------------------------------------------------------------------


static const ThemeDef *theme_def(ThemePlayer *tp, u64 id);

// What a file is (its extension in the definition); THEME_FILE_OTHER while the definition isn't here.
static ThemeFileKind file_kind(ThemePlayer *tp, u64 id, s32 file)
{
    const ThemeDef *d = theme_def(tp, id);
    if (!d || file < 0 || file >= d->nfiles) return THEME_FILE_OTHER;
    return theme_file_kind(d->files[file]);
}

// A file's bytes: this machine's folders. A
// local video isn't read (the player reads its file).
static TpFile *file_get(ThemePlayer *tp, u64 id, s32 file)
{
    for (s32 i = 0; i < tp->nfiles; i++)
        if (tp->files[i].id == id && tp->files[i].file == file) return tp->files[i].failed ? NULL : &tp->files[i];
    size_t len = 0;
    u8 *b = NULL;
    const Theme *t = theme_lib_find(tp->lib, id);
    ThemeFileKind kind = file_kind(tp, id, file);
    bool local_video = false;
    if (t) {
        local_video = kind == THEME_FILE_VIDEO;
        if (!local_video) b = theme_file_read(t, file, &len);
    }
    if (tp->nfiles >= TP_FILES) { // (the cache is full)
        free(b);
        return NULL;
    }
    TpFile *f = &tp->files[tp->nfiles++];
    memset(f, 0, sizeof *f);
    f->id = id;
    f->file = file;
    f->kind = (u8)kind;
    f->bytes = b;
    f->len = len;
    if (local_video) {
        snprintf(f->path, sizeof f->path, "%s/%s", t->dir, t->def.files[file]);
        f->hash = t->fhash[file];
        f->size = t->fsize[file];
        f->failed = !f->hash;   // (missing here)
    } else {
        f->failed = !b;
        if (b) f->hash = sm_hash64(b, len, 0x54484D46ull), f->size = len;   // (theme.c's file hash)
    }
    if (f->failed) SDL_Log("theme: file %d of theme %016llx: %s", (int)file, (unsigned long long)id, "missing here");
    return f->failed ? NULL : f;
}

// A video's file, if it may play here (this machine's own).
static TpFile *video_file(ThemePlayer *tp, u64 id, s32 file)
{
    for (s32 i = 0; i < tp->nfiles; i++)
        if (tp->files[i].id == id && tp->files[i].file == file) return tp->files[i].failed ? NULL : &tp->files[i];
    return file_get(tp, id, file);
}

static VideoSource file_source(const TpFile *f)
{
    VideoSource s = { f->bytes, f->len, f->bytes ? NULL : f->path };
    return s;
}

// The normalising gain: from the import cache by content, else measured (a whole decode, once) and kept.
static f32 file_gain(TpFile *f)
{
    if (f->gain_known) return f->gain;
    f->gain_known = true;
    f->gain = 1.0F;
    char item[40];
    snprintf(item, sizeof item, "%016llx-%llu", (unsigned long long)f->hash, (unsigned long long)f->size);
    SmCacheKey k = { "themes", "gain", item, 0x5447u, GAIN_VERSION };
    u8 *cb = NULL;
    size_t cn = 0;
    if (sm_cache_enabled() && sm_cache_get(&k, &cb, &cn) && cn == sizeof(f32)) {
        memcpy(&f->gain, cb, sizeof f->gain);
        free(cb);
        return f->gain;
    }
    free(cb);
    u64 t0 = SDL_GetTicksNS();
    u32 frames = 0, ch = 2, rate = AU_RATE;
    s16 *pcm = NULL;
    if (f->kind == THEME_FILE_VIDEO) {
        VideoSource src = file_source(f);
        pcm = video_available() ? video_decode_audio(&src, GAIN_SECONDS, &frames) : NULL;
    } else {
        pcm = au_clip_decode(f->bytes, f->len, &frames, &ch, &rate);
    }
    if (pcm) {
        f32 peak, ld = au_clip_loudness(pcm, frames, ch, rate, &peak);
        f->gain = au_clip_norm_gain(ld, peak, AU_CLIP_TARGET_DB, AU_CLIP_PEAK_CEILING);
        SDL_Log("theme: file %d: %.1f s, loudness %.1f dBFS, peak %.2f: gain %.2f (%.0f ms)", (int)f->file, (double)frames / rate, (double)ld,
                (double)peak, (double)f->gain, (double)(SDL_GetTicksNS() - t0) * 1e-6);
        if (sm_cache_enabled()) sm_cache_put(&k, &f->gain, sizeof f->gain);
    }
    free(pcm);
    return f->gain;
}

// A clip decoded for the mixer (gain applied), or NULL.
static const AuPcm *file_pcm(ThemePlayer *tp, u64 id, s32 file)
{
    TpFile *f = file_get(tp, id, file);
    if (!f || !f->bytes) return NULL;
    if (f->pcm_data) return &f->pcm;
    f32 g = file_gain(f);
    u32 frames, ch, rate;
    s16 *pcm = au_clip_decode(f->bytes, f->len, &frames, &ch, &rate);
    if (!pcm) {
        f->failed = true;
        return NULL;
    }
    au_clip_apply_gain(pcm, (size_t)frames * ch, g);
    f->pcm_data = pcm;
    f->pcm = (AuPcm){ pcm, frames, rate, (u8)ch, 0, 0 };
    return &f->pcm;
}

// The definition of a theme (its sound map, its files' kinds, its fallbacks): this machine's.
static const ThemeDef *theme_def(ThemePlayer *tp, u64 id)
{
    const Theme *t = theme_lib_find(tp->lib, id);
    if (t) return &t->def;
    return NULL;
}

// --- sources -------------------------------------------------------------------------------------------

static u32 win_read(void *user, s16 *out, u32 frames);

static AuStream src_au(TpSrc *s)
{
    if (s->win) return (AuStream){ s->win, s->win->rate, win_read };
    if (s->video) return video_audio(s->video);
    if (s->clip) return au_clip_stream_au(s->clip);
    if (s->game) return gamesong_stream(s->game);
    AuStream z = { NULL, AU_RATE, NULL };
    return z;
}

static bool mixer_reads(const ThemePlayer *tp, const TpSrc *s)
{
    void *u = s->win ? (void *)s->win : s->video ? (void *)s->video : s->clip ? (void *)s->clip : s->game ? gamesong_stream(s->game).user : NULL;
    return u && tp->mix.music_on && tp->mix.music.user == u;
}

static void src_close(ThemePlayer *tp, TpSrc *s)
{
    if (mixer_reads(tp, s)) { // (never freed under the mixer)
        tp->mix.music_on = false;
        tp->mix.music.read = NULL;
        tp->mix.music.user = NULL;
    }
    free(s->win);
    au_clip_stream_close(s->clip);
    gamesong_close(s->game);
    video_close(s->video);
    memset(s, 0, sizeof *s);
    s->want.file = s->sound = s->still = -1;
}

static Video *open_video(ThemePlayer *tp, TpFile *f, u32 flags, u32 max_w, u32 max_h)
{
    VideoSource src = file_source(f);
    VideoOpen o = { flags, max_w, max_h, (flags & VIDEO_AUDIO) ? file_gain(f) : 1.0F, tp->offline ? 0.0F : tp->latency };
    char err[160];
    Video *v = video_open(&src, &o, err, sizeof err);
    if (!v) {
        f->failed = true;
        tp->video_failures++;
        SDL_Log("theme: video %d of theme %016llx: %s", (int)f->file, (unsigned long long)f->id, err);
        return NULL;
    }
    video_set_blocking(v, tp->offline);
    tp->videos_opened++;
    VideoStats vs = video_stats(v);
    SDL_Log("theme: video %d of theme %016llx%s: %s%s, %.1f s (%s)", (int)f->file, (unsigned long long)f->id, "",
            video_has_picture(v) ? "picture" : "", video_has_audio(v) ? (video_has_picture(v) ? "+sound" : "sound") : "",
            video_duration(v), vs.decoder);
    return v;
}

// Where a song starts (its `start`, songs.toml or [[song]]; theme.h), 0 the beginning.
static f64 song_start(ThemePlayer *tp, u64 id, s32 file)
{
    const ThemeSong *sg = theme_song(theme_def(tp, id), file);
    return sg && sg->has_start ? (f64)sg->start : 0.0;
}

// Where it ends (its `end`), 0 none. An end at or before the start (a library song's end under a [[song]] block's later
// start: the parser can't see both) is ignored, logged.
static f64 song_end(ThemePlayer *tp, u64 id, s32 file)
{
    const ThemeSong *sg = theme_song(theme_def(tp, id), file);
    if (!sg || !sg->has_end) return 0.0;
    const f64 a = sg->has_start ? (f64)sg->start : 0.0;
    if (!((f64)sg->end > a)) {
        SDL_Log("theme: file %d of theme %016llx: its end %.2f s isn't after its start %.2f s; ignored", (int)file, (unsigned long long)id, (double)sg->end, a);
        return 0.0;
    }
    return (f64)sg->end;
}

static AuStream win_in(TpWin *w)
{
    if (w->clip) return au_clip_stream_au(w->clip);
    if (w->video) return video_audio(w->video);
    if (w->game) return gamesong_stream(w->game);
    return (AuStream){ NULL, AU_RATE, NULL };
}

// Read and drop n frames (a game track's start: its readers don't seek).
static void win_skip(TpWin *w, u64 n)
{
    s16 tmp[1024 * 2];
    while (n) {
        AuStream in = win_in(w);
        const u32 k = n > 1024 ? 1024 : (u32)n;
        if (!in.read || in.read(in.user, tmp, k) < k) break;
        n -= k;
    }
}

// Back to the song's start: false when the source can't (the song then ends).
static bool win_restart(TpWin *w)
{
    bool ok = false;
    if (w->clip) ok = au_clip_stream_seek(w->clip, w->start_s);
    else if (w->video) video_seek(w->video, w->start_s), ok = true;
    else if (w->game && gamesong_rewind(w->game)) win_skip(w, w->start), ok = true;
    w->pos = w->start;
    return ok;
}

static u32 win_read(void *user, s16 *out, u32 frames)
{
    TpWin *w = user;
    u32 done = 0, seams = 0;
    while (done < frames && !w->done) {
        if (w->end && w->pos >= w->end) {   // the end: stop, or round to the start
            if (!w->loop || seams++ || !win_restart(w)) {
                w->done = true;
                break;
            }
            w->seams++;
            w->in_left = w->in_len;
            continue;
        }
        const AuStream in = win_in(w);
        if (!in.read) {
            w->done = true;
            break;
        }
        u32 want = frames - done;
        if (w->end && w->end - w->pos < want) want = (u32)(w->end - w->pos);
        const u32 got = in.read(in.user, out + 2 * done, want);
        for (u32 i = 0; i < got && (w->end || w->in_left); i++) {   // the fades: out before the end, in after a seam
            f32 g = 1.0F;
            const u64 p = w->pos + i;
            if (w->end && w->end - p <= w->fade) g = (f32)(w->end - p - 1) / (f32)w->fade;
            if (w->in_left) g *= 1.0F - (f32)w->in_left / (f32)w->in_len, w->in_left--;
            out[2 * (done + i)] = (s16)((f32)out[2 * (done + i)] * g);
            out[2 * (done + i) + 1] = (s16)((f32)out[2 * (done + i) + 1] * g);
        }
        w->pos += got;
        done += got;
        if (got < want) {   // the file ended first (an end past it): that is the end
            if (!w->end) {
                w->done = true;
                break;
            }
            w->end = w->pos;
        }
    }
    return done;
}

// The window over what src_open opened, when the song has an `end` (or a game track a `start`: its readers can't seek).
// The source is already at the start (seeked), except a game track's (skipped here).
static void win_attach(TpSrc *out, s32 file, f64 start, f64 end, f64 length)
{
    const bool game = !out->clip && !out->video && out->game;
    if (!(end > 0.0) && !(game && start > 0.0)) return;
    if (!out->clip && !out->video && !out->game) return;
    TpWin *w = calloc(1, sizeof *w);
    if (!w) return;
    w->clip = out->clip;
    w->video = out->clip ? NULL : out->video;
    w->game = out->clip || out->video ? NULL : out->game;
    w->rate = win_in(w).rate ? win_in(w).rate : AU_RATE;
    if (length > 0.0 && end > length + 0.05) {
        SDL_Log("theme: file %d of theme %016llx: its end %.2f s is past its end %.2f s; ends there", (int)file, (unsigned long long)out->want.id, end, length);
        end = length;
    }
    if (length > 0.0 && start >= length) start = 0.0;   // (as the seek: a start past the end plays from the beginning)
    w->start_s = start;
    w->start = (u64)(start * (f64)w->rate);
    w->end = end > 0.0 ? (u64)(end * (f64)w->rate) : 0;
    if (w->end && w->end <= w->start) w->end = 0;
    w->loop = out->want.loop;
    w->fade = (u32)((w->loop ? SEAM_FADE_S : END_FADE_S) * (f64)w->rate);
    if (w->end && w->fade > (w->end - w->start) / 2) w->fade = (u32)((w->end - w->start) / 2);
    if (!w->fade) w->fade = 1;
    w->in_len = (u32)(SEAM_FADE_S * (f64)w->rate);
    if (!w->in_len) w->in_len = 1;
    w->pos = w->start;
    if (game) win_skip(w, w->start);
    out->win = w;
}

// The clip seeks to the song's start (a long song needn't open on its intro; the decoder resumes there, nothing is
// cut); a start past its end plays it from the beginning.
static void clip_start(ThemePlayer *tp, AuClipStream *c, u64 id, s32 file)
{
    f64 at = song_start(tp, id, file);
    if (c && at > 0.0 && !au_clip_stream_seek(c, at))
        SDL_Log("theme: file %d of theme %016llx: its start %.2f s is past its end; from the beginning", (int)file, (unsigned long long)id, at);
}

// What plays for `want`. False when it can't start yet (a file not here): the old music goes on.
static bool src_open(ThemePlayer *tp, const TpMusic *want, TpSrc *out)
{
    memset(out, 0, sizeof *out);
    out->want = *want;
    out->sound = out->still = -1;
    out->since_ms = tp->now_ms;
    out->live = true;
    if (want->file < 0) return true;   // silence
    const ThemeDef *def = theme_def(tp, want->id);
    s32 game;
    char track[64], err[160];
    if (def && want->file < def->nfiles && theme_game_ref(def->files[want->file], &game, track, sizeof track)) {   // a game's own track
        out->game = gamesong_open(game, track, err, sizeof err);
        if (!out->game) SDL_Log("theme: file %d of theme %016llx (%s): %s; silence", (int)want->file, (unsigned long long)want->id, def->files[want->file], err);
        else out->sound = want->file, win_attach(out, want->file, song_start(tp, want->id, want->file), song_end(tp, want->id, want->file), 0.0);
        return true;   // (without it: silence, not the old music)
    }
    ThemeFileKind kind = file_kind(tp, want->id, want->file);
    if (kind == THEME_FILE_OTHER) return false;   // (the host's definition isn't here yet)
    const f64 start = song_start(tp, want->id, want->file), end = song_end(tp, want->id, want->file);
    const bool cloop = want->loop && !(end > 0.0);   // (with an end, the window loops it: back to its start, not the file's)
    bool picture = want->preview;
    if (kind == THEME_FILE_VIDEO) {
        TpFile *f = video_available() ? video_file(tp, want->id, want->file) : NULL;
        if (f) {
            out->video = open_video(tp, f, VIDEO_AUDIO | (picture ? VIDEO_PICTURE : 0) | (want->loop ? VIDEO_LOOP : 0), 1280, 720);
            if (out->video) {
                out->sound = video_has_audio(out->video) ? want->file : -1;
                f64 at = start;
                if (at > 0.0 && at < video_duration(out->video)) video_seek(out->video, at);
                if (out->sound >= 0) win_attach(out, want->file, start, end, video_duration(out->video));
                return true;
            }
        }
        // its fallbacks: the still where the picture would be, the sound as its sound
        s32 still, audio;
        theme_fallback(theme_def(tp, want->id), want->file, &still, &audio);
        if (audio >= 0) {
            TpFile *af = file_get(tp, want->id, audio);
            if (af) out->clip = au_clip_stream_open(af->bytes, af->len, cloop, file_gain(af));
            if (af && !out->clip) af->failed = true;
            const f64 len = out->clip && end > 0.0 ? au_clip_stream_length(out->clip) : 0.0;   // (before the seek: an MP3 is scanned)
            clip_start(tp, out->clip, want->id, want->file);   // (the video's start: its fallback sound follows it)
            win_attach(out, want->file, start, end, len);      // (and its end)
            if (out->clip) out->sound = audio;
        }
        out->still = picture ? still : -1;
        out->fallback = true;
        tp->fallbacks++;
        SDL_Log("theme: video %d of theme %016llx plays its fallback (%s): sound %d, still %d", (int)want->file, (unsigned long long)want->id,
                !video_available() ? "built without video" : "it doesn't play",
                (int)out->sound, (int)out->still);
        return true;
    }
    TpFile *f = file_get(tp, want->id, want->file);
    if (!f) return false;   // not here (yet)
    out->clip = au_clip_stream_open(f->bytes, f->len, cloop, file_gain(f));
    if (!out->clip) {
        f->failed = true;
        SDL_Log("theme: file %d doesn't decode", (int)want->file);
        return false;
    }
    const f64 len = end > 0.0 ? au_clip_stream_length(out->clip) : 0.0;   // (before the seek: an MP3 is scanned)
    clip_start(tp, out->clip, want->id, want->file);
    win_attach(out, want->file, start, end, len);
    out->sound = want->file;
    return true;
}

// --- music ---------------------------------------------------------------------------------------------

static bool same_music(const TpMusic *a, const TpMusic *b)
{
    return a->file == b->file && (a->file < 0 || (a->id == b->id && a->loop == b->loop)) && a->preview == b->preview;
}

// The mixer reads `cur` from here (fading it in), or fades out.
static void mixer_take(ThemePlayer *tp, u32 fade)
{
    AuStream as = src_au(&tp->cur);
    if (as.read) au_music_play(&tp->mix, &as, tp->cur.game ? gamesong_level(tp->cur.game) : 1.0F, fade);
    else au_music_stop(&tp->mix, MUSIC_FADE);
}

static void music_set(ThemePlayer *tp, const TpMusic *want, u64 tick)
{
    if (tp->cur.live && same_music(&tp->cur.want, want)) return;
    if (tp->held.live && same_music(&tp->held.want, want)) {
        // a rollback took the switch back: what was held resumes where it is (it kept its place)
        TpSrc t = tp->cur;
        tp->cur = tp->held;
        tp->held = t;
        tp->held.tick = tick;
        mixer_take(tp, RESUME_FADE);
        tp->resumed++;
        SDL_Log("theme: music %016llx file %d resumed (a mispredicted switch)", (unsigned long long)want->id, (int)want->file);
        return;
    }
    TpSrc n;
    if (!src_open(tp, want, &n)) return;   // not here (yet): the old music goes on
    // what played is held until this switch's tick is confirmed (a nothing-playing one isn't kept)
    src_close(tp, &tp->held);
    if (tp->cur.live && (tp->cur.clip || tp->cur.video || tp->cur.game || tp->cur.still >= 0)) {
        tp->held = tp->cur;
        tp->held.tick = tick;
    } else {
        src_close(tp, &tp->cur);
    }
    tp->cur = n;
    mixer_take(tp, MUSIC_FADE);
    if (want->file >= 0) {
        tp->musics++;
        SDL_Log("theme: music %016llx file %d%s%s%s", (unsigned long long)want->id, (int)want->file, want->loop ? " (loop)" : "",
                want->preview ? " [preview]" : "", n.video ? " [video]" : n.fallback ? " [fallback]" : n.game ? " [game]" : "");
    }
}

// The room's theme as everything on screen and heard takes it: none while it may not appear (a night-only theme by day, until the next
// results move the room off it: session_theme_offered), as the app's other readers of the room theme have it (main.c room_theme_def).
static const SessionTheme *room_theme(const FSession *s)
{
    if (!s || !s->content || !session_theme_offered(&s->st, s->content, s->st.party.theme)) return NULL;
    return party_theme(&s->st, s->content);
}

// The music the displayed state calls for (see themeplay.h).
static TpMusic wanted(ThemePlayer *tp, const FSession *s, bool *owned)
{
    TpMusic m = { 0, -1, true, false };
    *owned = false;
    const SessionTheme *t = room_theme(s);
    if (!t) return m;
    const PartyState *pa = &s->st.party;
    u32 ph = s->st.phase;
    bool decided = ph == SESSION_MATCH && s->st.timer > 0;
    m.id = t->id;
    if (ph == SESSION_MATCH && !decided) {
        u8 tr = pa->track;
        if (PARTY_TRACK_KIND(tr) == PARTY_TRACK_GAME || PARTY_TRACK_KIND(tr) == PARTY_TRACK_PICK) return (TpMusic){ 0, -1, true, false };   // the stage's game plays it
        *owned = true;
        m.file = PARTY_TRACK_KIND(tr) == PARTY_TRACK_THEME ? PARTY_TRACK_INDEX(tr) : party_menu_file(&s->st, s->content);
        return m;
    }
    if (ph == SESSION_EVENT || (ph == SESSION_LOADING && sevent_started(&s->st))) {   // a special event's screen has its own sound: silence till the match's music
        *owned = true;
        return (TpMusic){ 0, -1, true, false };
    }
    if (decided) {   // GAME! to the victory screen: silence (the theme's select-screen music used to start here and stop at the jingle, 2026-12-24)
        *owned = true;
        return (TpMusic){ 0, -1, true, false };
    }
    if (ph == SESSION_RESULTS && tp->yield_results) return (TpMusic){ 0, -1, true, false };   // the winner's jingle and the results theme (resmusic.h)
    // (the games' jingle is the theme's to replace; while LOADING the menu music goes on and the stage's,
    // which Smash 4's and Ultimate's adapters start as they are built, waits muted for the match)
    *owned = ph == SESSION_RESULTS || ph == SESSION_LOADING || decided;
    m.file = party_menu_file(&s->st, s->content);
    return m;
}

u64 themeplay_theme_id(const ThemePlayer *tp) { return tp ? tp->theme_id : 0; }

bool themeplay_now_playing(const ThemePlayer *tp, const FSession *s, SessionSong *out, u64 *theme_id)
{
    *theme_id = 0;
    memset(out, 0, sizeof *out);
    out->art = -1;
    if (!tp || !s || !s->content) return false;
    const SessionContent *c = s->content;
    const TpSrc *cur = &tp->cur;
    if (!cur->live || cur->want.file < 0) return false;
    for (s32 i = 0; i < c->nthemes; i++) {
        const SessionTheme *t = &c->themes[i];
        if (t->id != cur->want.id) continue;
        for (s32 k = 0; k < t->nsongs && k < THEME_MAX_SONGS; k++)
            if (t->sfile[k] == cur->want.file && (t->song[k].title[0] || t->song[k].artist[0])) {
                *out = t->song[k];
                *theme_id = t->id;
                return true;
            }
        if (cur->want.file < THEME_MAX_FILES && t->flabel[cur->want.file][0]) {   // no metadata: the file's display name
            theme_song_text(t->flabel[cur->want.file], out->title, sizeof out->title);
            return out->title[0] != 0;
        }
        return false;
    }
    return false;
}

// The chooser's preview: on its machine only, for the X presses it makes.
static void preview_step(ThemePlayer *tp, const FSession *s)
{
    const PartyState *pa = &s->st.party;
    if (pa->seq != tp->prev_seq) { // a new popup
        tp->prev_seq = pa->seq;
        tp->prev_seen = pa->preview;
        tp->preview_until = 0;
    }
    bool mine = pa->popup != PARTY_POPUP_NONE && pa->chooser >= 0 && ((tp->local >> pa->chooser) & 1u);
    if (pa->popup == PARTY_POPUP_NONE || pa->locked) tp->preview_until = 0;
    if (pa->preview == tp->prev_seen) return;
    tp->prev_seen = pa->preview;
    if (!mine || pa->cursor >= pa->nopt) return;
    const SessionTheme *t = room_theme(s);
    u8 o = pa->opt[pa->cursor];
    TpMusic p = { t ? t->id : 0, -1, false, true };
    if (pa->popup == PARTY_POPUP_TRACK && t) {
        if (PARTY_TRACK_KIND(o) == PARTY_TRACK_MENU) p.file = party_menu_file(&s->st, s->content);
        else if (PARTY_TRACK_KIND(o) == PARTY_TRACK_THEME) p.file = PARTY_TRACK_INDEX(o);
    } else if (pa->popup == PARTY_POPUP_THEME && o < s->content->nthemes) {
        p.id = s->content->themes[o].id;
        p.file = s->content->themes[o].menu;
    }
    if (p.file < 0) return;   // (the stage's own music has no preview here: its game's adapter isn't built yet)
    tp->preview = p;
    tp->preview_until = tp->now_ms + PREVIEW_MS;
    tp->previews++;
}

// --- the background and the Random button's art -------------------------------------------------------

// Where a picture goes: the CSS's background (css_bg_*, a preset when there is none) or the Random button's art
// (css_random_*, the button's own default when there is none).
typedef struct TpVisApi {
    void (*video)(Video *v);
    void (*image)(const char *path);
    void (*bytes)(const unsigned char *bytes, size_t len);
    void (*preset)(const char *name);   // NULL: none (the Random button)
    u32 flags, max_w, max_h;            // a video's: looped, muted (the background's luminance map for the waves)
    bool random;                        // the file: random_art (else the background)
} TpVisApi;
static const TpVisApi kVisBg = { css_bg_set_video, css_bg_set_image, css_bg_set_image_bytes, css_bg_set,
                                 VIDEO_PICTURE | VIDEO_LOOP | VIDEO_LUMA | VIDEO_AUTO_PAUSE, BG_MAX_W, BG_MAX_H, false };
static const TpVisApi kVisRandom = { css_random_set_video, css_random_set_image, css_random_set_image_bytes, NULL,
                                     VIDEO_PICTURE | VIDEO_LOOP | VIDEO_AUTO_PAUSE, RANDOM_MAX_W, RANDOM_MAX_H, true };

// Ask the CSS for a picture (once: an unchanged request isn't repeated). One of: a video, an image file, an image's
// bytes, a preset (or none).
static void vis_request(TpBg *slot, const TpVisApi *api, Video *v, const char *path, const u8 *bytes, size_t len, u64 bytes_key, const char *preset)
{
    u64 key = v ? (u64)(uintptr_t)v * 4u + 1u
            : path ? sm_hash64(path, strlen(path), 2) * 4u + 2u
            : bytes ? bytes_key * 4u + 3u
            : sm_hash64(preset ? preset : "", preset ? strlen(preset) : 0, 4) * 4u;
    if (key == slot->key) return;
    slot->key = key;
    // (a picture covers the background, but the preset under it still colours the screen over it, gives the backdrop's game and shows until
    // the picture is decoded: the default's, as on a fresh start, never the last theme's; FRONTEND "The theme switch")
    if (api->preset && (v || path || bytes)) api->preset("default");
    api->video(v);
    if (v) api->image(NULL);
    else if (path) api->image(path);
    else if (bytes) api->bytes(bytes, len);
    else {
        api->image(NULL);
        if (api->preset) api->preset(preset);
    }
}

// A still: this machine's file by path, the host's by its bytes. False if not here yet.
static bool vis_still(ThemePlayer *tp, TpBg *slot, const TpVisApi *api, u64 id, s32 file)
{
    const Theme *lt = theme_lib_find(tp->lib, id);
    if (lt) {
        char path[700];
        snprintf(path, sizeof path, "%s/%s", lt->dir, lt->def.files[file]);
        vis_request(slot, api, NULL, path, NULL, 0, 0, NULL);
        return true;
    }
    TpFile *f = file_get(tp, id, file);
    if (!f) return false;
    vis_request(slot, api, NULL, NULL, f->bytes, f->len, f->hash, NULL);
    return true;
}

// A looping clip's place on its first pass (its timeline runs on across loops).
static f64 clip_place(f64 at, f64 dur)
{
    if (dur <= 0.0 || at <= 0.0) return 0.0;
    return at - (f64)(u64)(at / dur) * dur;
}

// The room theme's picture for a slot: the background (a preset, an image, or a video: looped, muted, its brightness
// read by the CSS's waves) or the Random button's art (an image or a video, looped and muted), else the video's
// fallback still, else the preset (the background's default; the button's own default). Asked again while pending.
// open: a video may be open now (the CSS can be on screen); otherwise it is parked (themeplay.h "Lifecycle"). A clip
// is kept, or resumed where it was parked, only when it is the same file (theme, index, content); any other is closed
// and the new one opened from its start.
// Returns what it shows ("video", "parked", "still", "image", or the preset's name; "none").
static const char *vis_apply(ThemePlayer *tp, TpBg *slot, const TpVisApi *api, const SessionTheme *t, bool open, char *name, size_t nlen)
{
    const TpBg was = *slot;
    Video *old = was.video;
    bool was_fallback = was.fallback && was.id == (t ? t->id : 0);
    memset(slot, 0, sizeof *slot);
    slot->key = was.key;
    slot->id = t ? t->id : 0;
    snprintf(name, nlen, "%s", api->preset ? "default" : "none");
    const char *got = NULL;
    if (t && (api->random || t->bg == THEME_BG_IMAGE)) {
        const ThemeDef *d = theme_def(tp, t->id);
        s32 file = !d ? -1 : api->random ? d->random_art : d->bg_file;
        ThemeFileKind kind = d ? file_kind(tp, t->id, file) : THEME_FILE_OTHER;
        if (kind == THEME_FILE_VIDEO) {
            TpFile *f = video_available() ? video_file(tp, t->id, file) : NULL;
            bool same = f && (old || was.parked) && was.vid_id == t->id && was.vid_file == file && was.vid_hash == f->hash;
            f64 at = !same ? 0.0 : old ? video_position(old) : was.resume;
            Video *v = same && old && !video_failed(old) ? old : NULL;   // (the one playing goes on)
            if (f && !open) { // parked: nothing is decoded until the CSS can be on screen again
                slot->parked = true;
                slot->vid_id = t->id, slot->vid_file = file, slot->vid_hash = f->hash, slot->resume = at;
                if (old) api->video(NULL);
                slot->key = 0;   // (the next request is made again: a new clip may come back at the old one's address)
                got = "parked";
            } else {
                if (!v && f) {
                    v = open_video(tp, f, api->flags, api->max_w, api->max_h);
                    f64 place = v ? clip_place(at, video_duration(v)) : 0.0;
                    if (place > 0.05) video_seek(v, place);
                }
                if (v) {
                    slot->video = v;
                    slot->vid_id = t->id, slot->vid_file = file, slot->vid_hash = f->hash;
                    vis_request(slot, api, v, NULL, NULL, 0, 0, NULL);
                    got = "video";
                } else {
                    s32 still, audio;
                    theme_fallback(d, file, &still, &audio);
                    if (!was_fallback) tp->fallbacks++;
                    slot->fallback = true;
                    slot->pending = false;
                    if (still >= 0 && vis_still(tp, slot, api, t->id, still)) got = "still";
                }
            }
        } else if (kind == THEME_FILE_IMAGE) {
            if (vis_still(tp, slot, api, t->id, file)) got = "image";
            else slot->pending = false;
        } else {
            slot->pending = !d;   // (the host's definition isn't here yet)
        }
    } else if (t && api->preset) {
        snprintf(name, nlen, "%s", t->bg < THEME_BG_COUNT && t->bg != THEME_BG_IMAGE ? kThemeBgNames[t->bg] : "default");
        const ThemeDef *d = theme_def(tp, t->id);
        if (d && strchr(d->background, '@') && !strncmp(d->background, name, strlen(name)) && d->background[strlen(name)] == '@')
            snprintf(name, nlen, "%s", d->background);   // (a look: "brawl_css@brawl_dark_navy")
    }
    if (!got) vis_request(slot, api, NULL, NULL, NULL, 0, 0, api->preset ? name : NULL);
    if (got) snprintf(name, nlen, "%s", got);
    if (old && old != slot->video) video_close(old);   // (after the CSS let go of it)
    return name;
}

// A slot's clip closed where the CSS can't be on screen; its place is kept for vis_apply to resume.
static void vis_park(TpBg *slot, const TpVisApi *api, char *name, size_t nlen)
{
    if (!slot->video) return;
    slot->resume = video_position(slot->video);
    api->video(NULL);
    video_close(slot->video);
    slot->video = NULL;
    slot->parked = true;
    slot->key = 0;
    snprintf(name, nlen, "parked");
}

// Where the CSS can be on screen, so its clips may be open (themeplay.h "Lifecycle"): the character select, the stage
// select (the CSS's out transition plays over it, and B goes back) and the results (opened ahead of the return, so
// the CSS comes back on its picture). LOADING and the match close them.
static bool css_screens(const FSession *s)
{
    return s && s->st.phase != SESSION_LOADING && s->st.phase != SESSION_MATCH;
}

static void bg_apply(ThemePlayer *tp, const SessionTheme *t, bool open)
{
    vis_apply(tp, &tp->bg, &kVisBg, t, open, tp->bgname, sizeof tp->bgname);
    const ThemeDef *wd = t ? theme_def(tp, t->id) : NULL;
    css_bg_set_window(wd ? wd->cell_window : "");   // (a theme without one clears the last's; the host's definition not here yet: none until it is)
    css_disco_set(wd && wd->css_disco);
    {   // the theme's look and style overrides (its folder's look.toml / style.txt); none: the global ones
        const Theme *th = t ? theme_lib_find(tp->lib, t->id) : NULL;
        css_theme_look_set(th ? th->dir : "", wd ? wd->name : "");
    }
    vis_apply(tp, &tp->rnd, &kVisRandom, t, open, tp->rndname, sizeof tp->rndname);
}

// A slot asked again: still waiting on a file, its clip failed, or it is to be parked or resumed.
static bool vis_again(TpBg *slot, bool open)
{
    return slot->pending || (slot->video && video_failed(slot->video)) || (open && slot->parked) || (!open && slot->video);
}

// The room theme changed: its background and its sound map. The same theme: its clips parked or resumed as the
// screen goes (css_screens).
static void apply_theme(ThemePlayer *tp, const FSession *s)
{
    const SessionTheme *t = room_theme(s);
    u64 id = t ? t->id : 0;
    bool open = css_screens(s);
    if (id == tp->theme_id && (tp->def || !id)) {
        if (t) tp->agreed = t->files;
        if (vis_again(&tp->bg, open)) vis_apply(tp, &tp->bg, &kVisBg, t, open, tp->bgname, sizeof tp->bgname);
        if (vis_again(&tp->rnd, open)) vis_apply(tp, &tp->rnd, &kVisRandom, t, open, tp->rndname, sizeof tp->rndname);
        return;
    }
    tp->theme_id = id;
    tp->def = id ? theme_def(tp, id) : NULL;
    tp->agreed = t ? t->files : 0;
    bg_apply(tp, t, open);
    if (!t) return;
    const Theme *lt = theme_lib_find(tp->lib, id);
    SDL_Log("theme: %s (%016llx%s): background %s, random art %s, %d featured stages%s", t->label, (unsigned long long)id,
            lt ? "" : ", the host's", tp->bgname, tp->rndname, (int)t->nfeatured, tp->def && tp->def->nsounds ? ", sounds replaced" : "");
    // the replacement clips decode now (a sound's first play shouldn't wait for it)
    for (s32 i = 0; tp->def && i < tp->def->nsounds; i++)
        if ((tp->agreed >> tp->def->sounds[i].file) & 1u) file_pcm(tp, id, tp->def->sounds[i].file);
}

void themeplay_apply(ThemePlayer *tp, const FSession *s)
{
    AU_OWN();
    if (!tp || !s || !s->content) return;
    apply_theme(tp, s);
    if (tp->theme_id && !tp->def) tp->def = theme_def(tp, tp->theme_id);
}

void themeplay_frame(ThemePlayer *tp, const FSession *s, u64 final_tick, u64 now_ms)
{
    AU_OWN();
    tp->now_ms = now_ms;
    if (s && s->content) {
        apply_theme(tp, s);
    } else { // no session (the shell alone): no CSS to show the clips
        vis_park(&tp->bg, &kVisBg, tp->bgname, sizeof tp->bgname);
        vis_park(&tp->rnd, &kVisRandom, tp->rndname, sizeof tp->rndname);
    }
    if (tp->theme_id && !tp->def) tp->def = theme_def(tp, tp->theme_id);
    u64 tick = s ? s->st.tick : final_tick;
    bool owned = false;
    TpMusic want = s && s->content ? wanted(tp, s, &owned) : (TpMusic){ 0, -1, true, false };
    if (s && s->content) preview_step(tp, s);
    if (tp->preview_until && now_ms < tp->preview_until) want = tp->preview;
    else tp->preview_until = 0;
    // a video that stopped decoding gives way to its fallbacks
    TpSrc *c = &tp->cur;
    bool retry = c->video && video_failed(c->video);
    if (retry) {
        TpMusic again = c->want;
        src_close(tp, c);
        music_set(tp, &again, tick);
    }
    music_set(tp, &want, tick);
    if (tp->held.live && (!s || final_tick >= tp->held.tick)) { // the switch is confirmed
        if (mixer_reads(tp, &tp->held)) { // (its fade-out finishes first)
            src_close(tp, &tp->retiring);
            tp->retiring = tp->held;
            memset(&tp->held, 0, sizeof tp->held);
            tp->held.want.file = tp->held.sound = tp->held.still = -1;
        } else {
            src_close(tp, &tp->held);
        }
    }
    if (tp->retiring.live && !mixer_reads(tp, &tp->retiring)) src_close(tp, &tp->retiring);
    tp->owned = owned || (tp->preview_until != 0);
    video_tick(tp->cur.video, now_ms);
    video_tick(tp->held.video, now_ms);
    video_tick(tp->bg.video, now_ms);
    video_tick(tp->rnd.video, now_ms);
}

bool themeplay_mutes_game_music(const ThemePlayer *tp) { return tp && tp->owned; }
bool themeplay_music_on(const ThemePlayer *tp) { return tp && tp->cur.live && tp->cur.sound >= 0; }

void themeplay_yield_results(ThemePlayer *tp, bool yield)
{
    AU_OWN();
    if (tp) tp->yield_results = yield;
}

const ThemeDef *themeplay_def(const ThemePlayer *tp) { return tp ? tp->def : NULL; }

const ThemeDef *themeplay_room_def(ThemePlayer *tp, const FSession *s)
{
    const SessionTheme *t = tp && s && s->content ? room_theme(s) : NULL;
    return t ? theme_def(tp, t->id) : NULL;
}

bool themeplay_folder(const ThemePlayer *tp, char *out, size_t n)
{
    const Theme *t = tp && tp->theme_id ? theme_lib_find(tp->lib, tp->theme_id) : NULL;
    if (!t) return false;
    snprintf(out, n, "%s", t->dir);
    return true;
}

void themeplay_volumes(ThemePlayer *tp, f32 master, f32 sfx, f32 voice, f32 music)
{
    AU_OWN();
    tp->mix.master = master;
    tp->mix.bus_vol[AU_BUS_SFX] = sfx;
    tp->mix.bus_vol[AU_BUS_VOICE] = voice;
    tp->hush_g = tp->hush ? (tp->hush_g > 0.15F ? tp->hush_g - 0.15F : 0.0F) : (tp->hush_g < 0.85F ? tp->hush_g + 0.15F : 1.0F);
    tp->mix.bus_vol[AU_BUS_MUSIC] = music * tp->hush_g;
    tp->mix.music_mute = tp->hush_g <= 0.0F;   // (not read: it goes on from here)
}

void themeplay_hush(ThemePlayer *tp, bool hush) { AU_OWN(); if (tp) tp->hush = hush; }

void themeplay_render_add(ThemePlayer *tp, f32 *out, u32 frames)
{
    AU_OWN();
    static f32 buf[4096 * 2];
    // what is held keeps its place: read at its rate and dropped (the mixer reads it while it fades out)
    if (tp->held.live && !mixer_reads(tp, &tp->held)) {
        AuStream h = src_au(&tp->held);
        u32 want = h.read ? (u32)((u64)frames * h.rate / AU_RATE) : 0;
        while (want) {
            u32 n = want > 4096 ? 4096 : want;
            if (h.read(h.user, tp->scratch, n) < n) break;
            want -= n;
        }
    }
    for (u32 at = 0; at < frames;) {
        u32 n = frames - at > 4096 ? 4096 : frames - at;
        au_mix_render(&tp->mix, buf, n);
        for (u32 i = 0; i < 2 * n; i++) {
            f32 v = out[2 * at + i] + buf[i];
            out[2 * at + i] = v > AU_OUT_CEILING ? AU_OUT_CEILING : v < -AU_OUT_CEILING ? -AU_OUT_CEILING : v;
        }
        at += n;
    }
}

bool themeplay_picture(ThemePlayer *tp, ThemePicture *out)
{
    memset(out, 0, sizeof *out);
    if (!tp) return false;
    TpSrc *c = &tp->cur;
    if (!c->live || !c->want.preview) return false;
    out->preview = c->want.preview;
    if (c->video && video_has_picture(c->video)) {
        out->video = c->video;
        return true;
    }
    if (c->still >= 0) {
        TpFile *f = file_get(tp, c->want.id, c->still);
        if (!f || !f->bytes) return false;
        out->still = f->bytes;
        out->still_len = f->len;
        out->still_key = f->hash ^ (u64)c->still;
        return true;
    }
    return false;
}

bool themeplay_bg_still(ThemePlayer *tp, u64 theme_id, ThemePicture *out)
{
    memset(out, 0, sizeof *out);
    const ThemeDef *d = tp && theme_id ? theme_def(tp, theme_id) : NULL;
    if (!d || d->bg != THEME_BG_IMAGE) return false;
    s32 file = d->bg_file;
    if (file_kind(tp, theme_id, file) == THEME_FILE_VIDEO) {   // (a video's fallback still: its clip is closed in the match, themeplay.h "Lifecycle")
        s32 audio;
        theme_fallback(d, file, &file, &audio);
    }
    if (file < 0 || file_kind(tp, theme_id, file) != THEME_FILE_IMAGE) return false;
    TpFile *f = file_get(tp, theme_id, file);   // (this machine's file, else the host's bytes: as the CSS's vis_still)
    if (!f || !f->bytes) return false;
    out->still = f->bytes;
    out->still_len = f->len;
    out->still_key = f->hash ^ (u64)file;
    return true;
}

s32 themeplay_replace(ThemePlayer *tp, const SimEvent *ev)
{
    AU_OWN();
    if (!tp || !tp->def || !tp->def->nsounds) return -1;
    s32 f = theme_sound_lookup(tp->def, tp->agreed, ev);
    if (f < 0) return -1;
    return file_pcm(tp, tp->theme_id, f) ? f : -1;
}

u32 themeplay_clip_start(ThemePlayer *tp, s32 file, bool voice)
{
    AU_OWN();
    const AuPcm *p = file_pcm(tp, tp->theme_id, file);
    if (!p) return 0;
    AuVoiceDesc d = { p, 0.8F, 0.5F, 1.0F, voice ? AU_BUS_VOICE : AU_BUS_SFX, 1, -1, 0.0F, 0, 0, 0 };
    u32 h = au_voice_start(&tp->mix, &d);
    if (h) tp->clips++, tp->replaced++;
    return h;
}

void themeplay_clip_cancel(ThemePlayer *tp, u32 handle)
{
    AU_OWN();
    if (handle) au_voice_cancel(&tp->mix, handle);
}

ThemePlayStatus themeplay_status(const ThemePlayer *tp)
{
    AU_OWN();
    const TpSrc *c = &tp->cur;
    ThemePlayStatus st = { c->want.id, c->want.file, c->want.preview, tp->owned, tp->musics, tp->previews, tp->clips,
                           tp->replaced, tp->bgname, c->video != NULL, c->fallback, c->sound, c->still, tp->held.live,
                           tp->videos_opened, tp->fallbacks, tp->video_failures, tp->resumed, tp->rndname,
                           video_has_picture(c->video), (u32)(tp->bg.video != NULL) + (u32)(tp->rnd.video != NULL),
                           c->win != NULL, c->win ? c->win->seams : 0, c->win && c->win->done };
    return st;
}
