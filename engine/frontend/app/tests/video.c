// tests/video.c — app_video: the theme clip player (app/video.c) and the theme player's video paths
// (app/themeplay.c), without a window or an audio device (FRONTEND §3.14).
//   A  decode: the sample clip and generated ones (ffmpeg CLI, into /tmp/smashengine/video/test): pictures and
//      sound, the end, a loop's continuous timeline, a precise seek's picture, pause
//   B  hardening: an HLS playlist, an ffconcat list, a truncated, a random and a garbled file, a codec off the
//      list, over 4K, over the duration cap and over the size cap are all refused cleanly
//   C  the theme player: a video background (the CSS gets the clip), video menu music, a video theme track (its
//      sound, no picture), a rollback that takes a switch back (the clip resumes, not restarts)
//   D  fallbacks: a build without video (the still and the sound play)
//   E  the [fallbacks] parser, random_art's
//   F  the CSS's clips through the flow (open on the CSS, the stage select and the results; closed for LOADING and the
//      match, resumed where they were) and across theme switches A -> B -> A (each switch replaces both clips)
//   G  a song's `end` (theme.h): a generated WAV whose window [start, end) is a low tone and the rest a high one, played
//      as looping menu music (it comes back to its start at the end, never into the high tone) and as a one-shot preview
//      (it fades out over its last half second and stops on its end); both renders are written as WAVs to
//      /tmp/smashengine/video/test/songend_*.wav (never played aloud). No video needed.
// The Random button's art (random_art, FRONTEND §3.13 "Random") rides C and D': a looping muted clip, its still.
// Every scenario renders offline (themeplay_set_offline): the clips wait for their decoders.
#include <SDL3/SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#define mkdir(path, mode) _mkdir(path)
#endif

#include "au_clip.h"
#include "au_wav.h"
#include "sm_cache.h"
#include "theme.h"
#include "themeplay.h"
#include "ui/css_bg.h"

#ifndef SM_TEST_THEMES
#define SM_TEST_THEMES "test_themes"   // (CMake's sm_test_themes names the build tree's fixtures: Grid Minimal's)
#endif
#include "video.h"

#define DIR "/tmp/smashengine/video/test"

static int s_fail, s_checks;
static void check(bool ok, const char *what)
{
    s_checks++;
    if (!ok) s_fail++;
    printf("%s %s\n", ok ? "  ok  " : "  FAIL", what);
}

// --- the CSS's background API, recorded (cssview.c isn't linked) ---
static Video *s_bg_video;
static char s_bg_preset[64], s_bg_image[600];
static u32 s_bg_bytes, s_bg_requests;
void css_bg_set(const char *preset) { snprintf(s_bg_preset, sizeof s_bg_preset, "%s", preset), s_bg_requests++; }
void css_bg_set_image(const char *path) { snprintf(s_bg_image, sizeof s_bg_image, "%s", path ? path : ""), s_bg_requests++; }
void css_bg_set_image_bytes(const unsigned char *bytes, size_t len) { (void)bytes, s_bg_bytes = (u32)len, snprintf(s_bg_image, sizeof s_bg_image, "(bytes)"), s_bg_requests++; }
void css_bg_set_window(const char *bg) { (void)bg; }
void css_disco_set(bool on) { (void)on; }
void css_theme_look_set(const char *dir, const char *name) { (void)dir; (void)name; }
void css_bg_set_video(Video *v) { s_bg_video = v, s_bg_requests++; }
void css_bg_current(const char **preset, const char **image)
{
    if (preset) *preset = s_bg_preset;
    if (image) *image = s_bg_image;
}
// ... and the Random button's art (FRONTEND §3.13 "Random")
static Video *s_rnd_video;
static char s_rnd_image[600];
static u32 s_rnd_requests;
void css_random_set_image(const char *path) { snprintf(s_rnd_image, sizeof s_rnd_image, "%s", path ? path : ""), s_rnd_requests++; }
void css_random_set_image_bytes(const unsigned char *bytes, size_t len) { (void)bytes, (void)len, snprintf(s_rnd_image, sizeof s_rnd_image, "(bytes)"), s_rnd_requests++; }
void css_random_set_video(Video *v) { s_rnd_video = v, s_rnd_requests++; }

static u8 *slurp(const char *path, size_t *n)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long l = ftell(f);
    fseek(f, 0, SEEK_SET);
    u8 *b = malloc((size_t)l + 1);
    *n = fread(b, 1, (size_t)l, f);
    fclose(f);
    return b;
}
static bool spit(const char *path, const void *b, size_t n)
{
    FILE *f = fopen(path, "wb");
    if (!f) return false;
    bool ok = fwrite(b, 1, n, f) == n;
    fclose(f);
    return ok;
}
static bool copy(const char *from, const char *to)
{
    size_t n;
    u8 *b = slurp(from, &n);
    bool ok = b && spit(to, b, n);
    free(b);
    return ok;
}

static bool s_ffmpeg;
// A clip from ffmpeg's own sources (no third-party media), once.
static bool gen(const char *name, const char *args)
{
    char path[300], cmd[1200];
    snprintf(path, sizeof path, DIR "/%s", name);
    struct stat st;
    if (stat(path, &st) == 0 && st.st_size > 0) return true;
    if (!s_ffmpeg) return false;
    snprintf(cmd, sizeof cmd, "ffmpeg -y -hide_banner -loglevel error %s '%s' </dev/null", args, path);
    return system(cmd) == 0;
}

// Play a clip offline at 60 ticks a second for `seconds`, pulling its sound as the mixer would.
typedef struct Run {
    u32 pictures, serial_changes;
    f64 audio_rms;
    u64 audio_frames;
    bool ended;
    f64 last_pos;
    u8 *rgba;   // the last picture (copy)
    u32 w, h;
} Run;
static Run play(Video *v, f64 seconds, u64 t0_ms)
{
    Run r = { 0 };
    AuStream as = video_audio(v);
    static s16 pcm[800 * 2];
    f64 sq = 0;
    u32 last = 0;
    s32 ticks = (s32)(seconds * 60.0);
    for (s32 t = 0; t < ticks; t++) {
        u64 now = t0_ms + (u64)t * 1000 / 60;
        video_tick(v, now);
        u32 w, h, serial;
        const u8 *px = video_picture(v, &w, &h, &serial);
        if (px && serial != last) {
            r.serial_changes++;
            last = serial;
            free(r.rgba);
            r.rgba = malloc((size_t)w * h * 4);
            memcpy(r.rgba, px, (size_t)w * h * 4);
            r.w = w, r.h = h;
        }
        if (as.read) {
            u32 got = as.read(as.user, pcm, 800);
            r.audio_frames += got;
            for (u32 i = 0; i < got * 2; i++) sq += (f64)pcm[i] * pcm[i];
        }
        if (video_ended(v)) {
            r.ended = true;
            break;
        }
    }
    r.audio_rms = r.audio_frames ? sqrt(sq / (2.0 * (f64)r.audio_frames)) / 32768.0 : 0;
    r.pictures = video_stats(v).pictures;
    r.last_pos = video_position(v);
    return r;
}

static f64 pic_diff(const u8 *a, const u8 *b, size_t n)
{
    f64 d = 0;
    for (size_t i = 0; i < n; i++) d += abs((int)a[i] - (int)b[i]);
    return d / (f64)n;
}

static char s_sample[600], s_png[600], s_wav[600], s_rnd[600], s_rnd_jpg[600];

// --- A: decode --------------------------------------------------------------------------------------------

static void run_a(void)
{
    printf("A decode (%s)\n", video_version());
    size_t n;
    u8 *b = slurp(s_sample, &n);
    VideoSource src = { b, n, NULL };
    VideoInfo info;
    char err[160];
    check(video_probe(&src, &info, err, sizeof err) && info.picture && info.audio && info.w == 320 && info.h == 180, "the sample probes: 320x180, picture and sound");
    printf("        %s %s+%s %.2f s\n", info.format, info.vcodec, info.acodec, info.duration);
    VideoOpen o = { VIDEO_PICTURE | VIDEO_AUDIO, 0, 0, 1.0F, 0.0F };
    Video *v = video_open(&src, &o, err, sizeof err);
    check(v != NULL, "it opens");
    if (!v) return;
    video_set_blocking(v, true);
    Run r = play(v, 4.0, 1000);
    VideoStats vs = video_stats(v);
    printf("        %u pictures (%u dropped), %llu audio frames, rms %.3f, ended %d at %.2f s, decoder %s%s\n", r.pictures, vs.dropped,
           (unsigned long long)r.audio_frames, r.audio_rms, (int)r.ended, r.last_pos, vs.decoder, vs.hardware ? " (hardware)" : "");
    check(r.pictures >= 70 && r.pictures <= 76, "about 75 pictures in 2.5 s at 30 fps");
    check(r.audio_rms > 0.02, "its sound is not silent");
    check(r.audio_frames >= 1.5 * AU_RATE && r.audio_frames <= 2.6 * AU_RATE, "its sound lasts as long as the track");
    check(r.ended && r.last_pos >= 2.45 && r.last_pos < 2.7, "it ends after its last picture");
    check(vs.underruns == 0, "offline: no underruns");
    u8 *mid = NULL;
    // the picture 1.5 s in, played up to, against the one a precise seek lands on
    video_close(v);
    v = video_open(&src, &o, err, sizeof err);
    video_set_blocking(v, true);
    Run r1 = play(v, 1.5, 0);
    mid = r1.rgba;
    video_close(v);
    v = video_open(&src, &o, err, sizeof err);
    video_set_blocking(v, true);
    video_tick(v, 5000);
    video_seek(v, 1.5 - 1.0 / 60.0);
    Run r2 = play(v, 1.0 / 60.0, 5000);
    f64 d = mid && r2.rgba ? pic_diff(mid, r2.rgba, (size_t)320 * 180 * 4) : 999.0;
    printf("        seek to 1.5 s: picture difference %.2f, position %.3f\n", d, r2.last_pos);
    check(d < 2.0, "a precise seek shows the picture played up to");
    check(video_stats(v).seeks == 1, "one seek counted");
    // pause: the clock holds
    video_pause(v, true);
    f64 p0 = video_position(v);
    video_tick(v, 9000);
    check(fabs(video_position(v) - p0) < 1e-9, "paused, the position holds");
    video_pause(v, false);
    video_tick(v, 9500);
    check(video_position(v) > p0 + 0.4, "resumed, it runs again");
    video_close(v);
    free(r1.rgba), free(r2.rgba), free(r.rgba);
    // a loop: its timeline continues across the passes, its sound with it
    VideoOpen ol = { VIDEO_PICTURE | VIDEO_AUDIO | VIDEO_LOOP, 0, 0, 1.0F, 0.0F };
    v = video_open(&src, &ol, err, sizeof err);
    video_set_blocking(v, true);
    Run rl = play(v, 6.0, 0);
    vs = video_stats(v);
    printf("        loop: %u pictures over 6 s, %u passes restarted, %llu audio frames, position %.2f\n", rl.pictures, vs.loops,
           (unsigned long long)rl.audio_frames, rl.last_pos);
    check(!rl.ended && vs.loops >= 2, "a loop never ends, and restarts its passes");
    check(rl.pictures >= 170, "its pictures keep coming across the passes");
    check(rl.audio_frames == (u64)(6.0 * 60) * 800 && vs.underruns == 0, "its sound is continuous (padded to each pass)");
    check(vs.dropped <= 3, "no pictures dropped at the seams");
    video_close(v);
    free(rl.rgba);
    // music use: the sound only, as a pull stream
    VideoOpen oa = { VIDEO_AUDIO, 0, 0, 0.5F, 0.0F };
    v = video_open(&src, &oa, err, sizeof err);
    check(v && !video_has_picture(v) && video_has_audio(v), "a sound-only open decodes no picture");
    video_close(v);
    // loudness: the whole track through libav
    u32 frames = 0;
    s16 *pcm = video_decode_audio(&src, 60.0, &frames);
    f32 peak = 0, ld = pcm ? au_clip_loudness(pcm, frames, 2, AU_RATE, &peak) : -100.0F;
    printf("        its sound decoded whole: %u frames, loudness %.1f dBFS, peak %.2f\n", frames, (double)ld, (double)peak);
    check(pcm && frames > AU_RATE && ld > -40.0F, "its sound decodes whole for the loudness measure");
    free(pcm);
    // other containers and codecs
    struct { const char *name, *args; } more[] = {
        { "vp9_opus.webm", "-f lavfi -i testsrc2=s=256x144:r=25 -f lavfi -i sine=f=330:r=48000 -t 1.2 -c:v libvpx-vp9 -b:v 200k -c:a libopus" },
        { "h264_flac.mkv", "-f lavfi -i testsrc2=s=256x144:r=24 -f lavfi -i sine=f=550:r=44100 -t 1.2 -c:v libx264 -pix_fmt yuv420p -c:a flac" },
        { "hevc_aac.mp4", "-f lavfi -i testsrc2=s=256x144:r=30 -f lavfi -i sine=f=440:r=48000 -t 1.2 -c:v libx265 -x265-params log-level=none -tag:v hvc1 -c:a aac" },
        { "vp8_vorbis.webm", "-f lavfi -i testsrc2=s=256x144:r=30 -f lavfi -i sine=f=440:r=48000 -t 1.2 -c:v libvpx -b:v 200k -c:a libvorbis" },
        { "av1_opus.mkv", "-f lavfi -i testsrc2=s=256x144:r=30 -f lavfi -i sine=f=440:r=48000 -t 1.2 -c:v libsvtav1 -c:a libopus" },
        { "tone.mp3", "-f lavfi -i sine=f=440:r=44100 -t 1.2 -c:a libmp3lame" },
        { "tone.ogg", "-f lavfi -i sine=f=440:r=44100 -t 1.2 -c:a libvorbis" },
        { "pcm.wav", "-f lavfi -i sine=f=440:r=22050 -t 1.2 -c:a pcm_s16le" },
    };
    for (size_t i = 0; i < SM_ARRAY_COUNT(more); i++) {
        char path[300], what[200];
        snprintf(path, sizeof path, DIR "/%s", more[i].name);
        if (!gen(more[i].name, more[i].args)) {
            printf("  skip  %s (no ffmpeg or its encoder)\n", more[i].name);
            continue;
        }
        VideoSource fs = { NULL, 0, path };
        VideoOpen oo = { VIDEO_PICTURE | VIDEO_AUDIO, 0, 0, 1.0F, 0.0F };
        Video *x = video_open(&fs, &oo, err, sizeof err);
        Run rx = { 0 };
        if (x) {
            video_set_blocking(x, true);
            rx = play(x, 2.0, 0);
        }
        VideoStats xs = video_stats(x);
        bool pic = strstr(more[i].name, ".mp3") == NULL && strstr(more[i].name, ".ogg") == NULL && strstr(more[i].name, ".wav") == NULL;
        snprintf(what, sizeof what, "%s plays (%u pictures, rms %.2f, %s%s)", more[i].name, rx.pictures, rx.audio_rms, xs.decoder,
                 xs.hardware ? ", hardware" : "");
        check(x && rx.ended && rx.audio_rms > 0.05 && (pic ? rx.pictures >= 20 : rx.pictures == 0) && !video_failed(x), what);
        video_close(x);
        free(rx.rgba);
    }
    free(b);
}

// --- B: hardening ------------------------------------------------------------------------------------------

static bool refused_path(const char *path, const char *what)
{
    VideoSource s = { NULL, 0, path };
    VideoOpen o = { VIDEO_PICTURE | VIDEO_AUDIO, 0, 0, 1.0F, 0.0F };
    char err[160] = "";
    Video *v = video_open(&s, &o, err, sizeof err);
    bool refused = v == NULL;
    if (v) { // opened: then it must fail while playing, cleanly
        video_set_blocking(v, true);
        Run r = play(v, 3.0, 0);
        refused = video_failed(v);
        free(r.rgba);
        snprintf(err, sizeof err, "opened; then %s", refused ? "failed while decoding" : "played");
        video_close(v);
    }
    char line[400];
    snprintf(line, sizeof line, "%s is refused (%s)", what, err);
    check(refused, line);
    return refused;
}

static void run_b(void)
{
    printf("B hardening\n");
    char path[300], body[800];
    // an HLS playlist naming a local file (and an http one)
    snprintf(path, sizeof path, DIR "/list.m3u8");
    snprintf(body, sizeof body, "#EXTM3U\n#EXT-X-TARGETDURATION:3\n#EXTINF:2.5,\n%s\n#EXTINF:2.5,\nhttp://127.0.0.1:9/x.ts\n#EXT-X-ENDLIST\n", s_sample);
    spit(path, body, strlen(body));
    refused_path(path, "an HLS playlist");
    snprintf(path, sizeof path, DIR "/list.ffconcat");
    snprintf(body, sizeof body, "ffconcat version 1.0\nfile '%s'\nfile '%s'\n", s_sample, s_sample);
    spit(path, body, strlen(body));
    refused_path(path, "an ffconcat list");
    size_t n;
    u8 *b = slurp(s_sample, &n);
    snprintf(path, sizeof path, DIR "/truncated.mp4");
    spit(path, b, 600);
    refused_path(path, "a truncated clip");
    u8 *junk = malloc(n);
    u32 x = 0x12345678u;
    for (size_t i = 0; i < n; i++) x = x * 1664525u + 1013904223u, junk[i] = (u8)(x >> 24);
    snprintf(path, sizeof path, DIR "/random.mp4");
    spit(path, junk, n);
    refused_path(path, "random bytes");
    // the header intact, the coded pictures and sound garbled
    memcpy(junk, b, n);
    for (size_t i = n / 3; i < n; i++) x = x * 1664525u + 1013904223u, junk[i] ^= (u8)(x >> 24);
    snprintf(path, sizeof path, DIR "/garbled.mp4");
    spit(path, junk, n);
    refused_path(path, "a clip with garbled pictures and sound");
    free(junk);
    // over the size cap: refused before a byte is read
    VideoSource big = { b, (size_t)VIDEO_MAX_BYTES + 1, NULL };
    VideoOpen o = { VIDEO_PICTURE | VIDEO_AUDIO, 0, 0, 1.0F, 0.0F };
    char err[160];
    check(video_open(&big, &o, err, sizeof err) == NULL && strstr(err, "size"), "a clip over the size cap is refused");
    free(b);
    if (gen("mpeg4.mp4", "-f lavfi -i testsrc2=s=160x90:r=10 -t 0.5 -c:v mpeg4"))
        refused_path(DIR "/mpeg4.mp4", "a codec off the list (MPEG-4 part 2)");
    if (gen("huge.mp4", "-f lavfi -i color=c=red:s=4224x2240:r=1 -frames:v 1 -c:v libx264 -pix_fmt yuv420p"))
        refused_path(DIR "/huge.mp4", "a picture over 4K");
    if (gen("long.webm", "-f lavfi -i anullsrc=r=48000:cl=mono -t 605 -c:a libopus -b:a 6k"))
        refused_path(DIR "/long.webm", "a clip over the duration cap");
}

// --- C, D: the theme player --------------------------------------------------------------------------------

static ThemeLib s_lib;
static SessionContent s_content;
static FSession s_fs;
static const Theme *s_theme;
enum { F_BG = 0, F_MENU = 1, F_RND = 2, F_WIN = 3, F_BG_PNG = 4, F_MENU_WAV = 5, F_WIN_PNG = 6, F_WIN_WAV = 7, F_RND_JPG = 8 };

static bool make_theme(void)
{
    static const char toml[] = "# app_video's theme (tests/video.c)\n"
                               "name = \"Video Test\"\n"
                               "background = \"bg.mp4\"\n"
                               "menu_music = \"menu.mp4\"\n"
                               "random_art = \"rnd.mp4\"\n"
                               "stage = \"ssb64:dreamland\"\n"   // (a set stage's track: a theme's own file a match plays)
                               "music = [\"win.mp4\"]\n"
                               "\n[fallbacks]\n"
                               "\"bg.mp4\" = [\"bg.png\"]\n"
                               "\"menu.mp4\" = [\"menu.wav\"]\n"
                               "\"win.mp4\" = [\"win.png\", \"win.wav\"]\n"
                               "\"rnd.mp4\" = [\"rnd.jpg\"]\n";
    mkdir(DIR "/themes", 0755);
    mkdir(DIR "/themes/vidtest", 0755);
    bool ok = spit(DIR "/themes/vidtest/theme.toml", toml, sizeof toml - 1) && copy(s_sample, DIR "/themes/vidtest/bg.mp4") &&
              copy(s_sample, DIR "/themes/vidtest/menu.mp4") && copy(s_sample, DIR "/themes/vidtest/win.mp4") &&
              copy(s_png, DIR "/themes/vidtest/bg.png") && copy(s_png, DIR "/themes/vidtest/win.png") && copy(s_wav, DIR "/themes/vidtest/menu.wav") &&
              copy(s_wav, DIR "/themes/vidtest/win.wav") && copy(s_rnd, DIR "/themes/vidtest/rnd.mp4") && copy(s_rnd_jpg, DIR "/themes/vidtest/rnd.jpg");
    const char *dirs[1] = { DIR "/themes" };
    theme_lib_scan(&s_lib, dirs, 1);
    s_theme = s_lib.n ? s_lib.t[0] : NULL;
    if (!ok || !s_theme) return false;
    s_content.nthemes = 1;
    theme_session(s_theme, &s_content.themes[0]);
    s_fs.content = &s_content;
    s_fs.st.party.theme = 0;
    s_fs.st.party.popup = PARTY_POPUP_NONE;
    return s_theme->def.nfallbacks == 4 && !strcmp(s_theme->def.files[F_WIN_WAV], "win.wav") && s_theme->def.random_art == F_RND &&
           !strcmp(s_theme->def.files[F_RND_JPG], "rnd.jpg");
}

// One displayed tick: the state (`track`: the match's PartyState.track, PARTY_NONE: as it is), then a tick's sound
// (800 frames). Returns that sound's rms.
static f64 frame(ThemePlayer *tp, u32 phase, u8 track, u64 tick, u64 final_tick)
{
    s_fs.st.phase = phase;
    s_fs.st.tick = tick;
    if (track != PARTY_NONE) s_fs.st.party.track = track;
    themeplay_frame(tp, &s_fs, final_tick, tick * 1000 / 60);
    static f32 out[800 * 2];
    memset(out, 0, sizeof out);
    themeplay_render_add(tp, out, 800);
    f64 s = 0;
    for (u32 i = 0; i < 1600; i++) s += (f64)out[i] * out[i];
    return sqrt(s / 1600.0);
}

static ThemePlayer *player(bool lib)
{
    ThemePlayer *tp = themeplay_create();
    themeplay_set_lib(tp, lib ? &s_lib : NULL);
    themeplay_set_offline(tp, true);
    themeplay_volumes(tp, 1.0F, 1.0F, 1.0F, 1.0F);
    s_bg_video = NULL;
    s_bg_image[0] = 0;
    s_rnd_video = NULL;
    s_rnd_image[0] = 0;
    return tp;
}

static void run_c(void)
{
    printf("C the theme player (this machine's files)\n");
    ThemePlayer *tp = player(true);
    f64 menu = 0;
    for (u64 t = 1; t <= 30; t++) menu += frame(tp, SESSION_CSS, PARTY_NONE, t, t);
    ThemePlayStatus st = themeplay_status(tp);
    check(s_bg_video != NULL && !strcmp(st.bg, "video"), "the background is the video (css_bg_set_video)");
    check(video_has_picture(s_bg_video) && !video_has_audio(s_bg_video), "the background clip: a picture, no sound");
    u32 bw, bh, bs;
    video_picture(s_bg_video, &bw, &bh, &bs);   // (the CSS asks each frame it draws)
    check(video_luma(s_bg_video, NULL) != NULL, "its luminance map is there for the grid's waves");
    check(s_rnd_video != NULL && s_rnd_video != s_bg_video && !strcmp(st.random_art, "video"), "the Random button's art is its video (css_random_set_video)");
    check(s_rnd_video && video_has_picture(s_rnd_video) && !video_has_audio(s_rnd_video), "the Random button's clip: a picture, muted");
    if (s_rnd_video) {
        u32 rw = 0, rh = 0, rs = 0;
        Video *rv = s_rnd_video;
        for (u64 k = 0; k < 4 && !video_picture(rv, &rw, &rh, &rs); k++) video_tick(rv, 1000 + k * 100);
        printf("        the Random button's picture: %ux%u\n", rw, rh);
        check(rw > 0 && rh > 0 && rw <= 960, "... its pictures arrive (at most 960 wide)");
    }
    check(st.file == F_MENU && st.video && !st.fallback && menu / 30 > 0.01, "the menu music is the video's sound");
    // LOADING: the menu music goes on and the stage's (an adapter may start it as it is built) waits muted;
    // the match then plays the stage's own when that is the track
    check(!themeplay_mutes_game_music(tp), "the menus: no game music to mute");
    frame(tp, SESSION_LOADING, PARTY_NONE, 31, 31);
    st = themeplay_status(tp);
    check(themeplay_mutes_game_music(tp) && st.file == F_MENU, "LOADING: the menu music, the stage's muted");
    s_fs.st.party.track = PARTY_TRACK_GAME;
    frame(tp, SESSION_MATCH, PARTY_NONE, 32, 32);
    check(!themeplay_mutes_game_music(tp), "the match, the stage's own track: not muted");
    s_fs.st.party.track = PARTY_TRACK_MENU;
    frame(tp, SESSION_MATCH, PARTY_NONE, 33, 33);
    st = themeplay_status(tp);
    check(themeplay_mutes_game_music(tp) && st.file == F_MENU, "the match, keep the menu music: muted");
    frame(tp, SESSION_CSS, PARTY_NONE, 34, 34);
    // a theme track that is a video (the match's): its sound alone, no picture (only a preview's is shown)
    const u8 trk = (u8)(PARTY_TRACK_THEME | F_WIN);
    f64 vic = 0;
    ThemePicture pic;
    u64 t = 35;
    frame(tp, SESSION_MATCH, trk, t, t);
    st = themeplay_status(tp);
    check(st.file == F_WIN && st.video && !st.music_picture && !themeplay_picture(tp, &pic), "a video theme track: its sound, no picture");
    // a rollback: the next tick shows the menus (mispredicted), the one after the match again
    for (; t < 61; t++) vic += frame(tp, SESSION_MATCH, trk, t, t);
    frame(tp, SESSION_CSS, PARTY_NONE, 61, 58);
    st = themeplay_status(tp);
    check(st.held && st.file == F_MENU, "a predicted switch: the track is held, not closed");
    frame(tp, SESSION_MATCH, trk, 62, 59);
    st = themeplay_status(tp);
    check(st.file == F_WIN && st.resumed == 1, "taken back: the same clip resumes where it was (no restart)");
    for (t = 63; t < 120; t++) vic += frame(tp, SESSION_MATCH, trk, t, t - 2);
    check(vic > 1.0, "its sound was heard");
    for (u64 k = t; k < t + 4; k++) frame(tp, SESSION_MATCH, trk, k, k);   // (the confirmed tick catches up)
    st = themeplay_status(tp);
    check(!st.held, "the held music was let go once confirmed");
    themeplay_destroy(tp);
    check(s_bg_video == NULL, "the CSS lets go of the clip before it closes");
    check(s_rnd_video == NULL, "... and of the Random button's");
}

// A build without video (or SM_VIDEO_TEST_OFF=1 here): everything falls back, nothing is opened.
static void run_d_off(void)
{
    if (video_available()) return;
    printf("D' a build without video (SM_VIDEO=OFF)\n");
    ThemePlayer *tp = player(true);
    f64 menu = 0;
    for (u64 t = 1; t <= 20; t++) menu += frame(tp, SESSION_CSS, PARTY_NONE, t, t);
    ThemePlayStatus st = themeplay_status(tp);
    check(st.fallback && st.sound == F_MENU_WAV && menu > 0.05, "the menu video's fallback sound plays");
    check(!strcmp(st.bg, "still") && strstr(s_bg_image, "bg.png"), "the background is the still");
    check(!strcmp(st.random_art, "still") && strstr(s_rnd_image, "rnd.jpg"), "the Random button shows its still");
    f64 vic = 0;
    for (u64 t = 21; t <= 60; t++) vic += frame(tp, SESSION_MATCH, (u8)(PARTY_TRACK_THEME | F_WIN), t, t);
    st = themeplay_status(tp);
    check(st.fallback && st.sound == F_WIN_WAV && vic > 0.1, "a video theme track: its fallback's sound");
    check(st.videos_opened == 0, "nothing opened");
    themeplay_destroy(tp);
}

// --- E: the parser ------------------------------------------------------------------------------------------

static void run_e(void)
{
    printf("E the parser\n");
    static const struct { const char *text, *err; } bad[] = {
        { "name=\"x\"\n[fallbacks]\n\"a.wav\" = [\"a.png\"]\n", "a [fallbacks] key is a video file" },
        { "name=\"x\"\n[fallbacks]\n\"a.mp4\" = [\"a.png\", \"b.png\"]\n", "one image" },
        { "name=\"x\"\n[fallbacks]\n\"a.mp4\" = [\"a.mp4\"]\n", "one image" },
        { "name=\"x\"\n[fallbacks]\n\"a.mp4\" = [\"a.png\"]\n\"a.mp4\" = [\"a.wav\"]\n", "fallbacks already" },
        { "name=\"x\"\n[sounds]\nhit = \"a.mp4\"\n", ".wav, .ogg, .opus or .mp3" },
        { "name=\"x\"\nmenu_music = \"a.gif\"\n", "or a video" },
        { "name=\"x\"\nrandom_art = \"a.wav\"\n", "random_art: an image" },
        { "name=\"x\"\nrandom_art = \"../a.png\"\n", "relative path" },
        { "name=\"x\"\nrandom_art = 3\n", "a string" },
    };
    for (size_t i = 0; i < SM_ARRAY_COUNT(bad); i++) {
        ThemeDef d;
        char err[200] = "", what[300];
        int r = theme_parse(&d, bad[i].text, err, sizeof err);
        snprintf(what, sizeof what, "parser refuses: %s", err);
        check(r != 0 && strstr(err, bad[i].err), what);
    }
    ThemeDef d;
    char err[200];
    int r = theme_parse(&d, "name=\"x\"\nbackground=\"b.webm\"\nmenu_music=\"v.mov\"\nstage=\"ssb64:dreamland\"\nmusic=[\"w.mkv\"]\n"
                            "[fallbacks]\n\"v.mov\" = [\"v.wav\"]\n", err, sizeof err);
    s32 still, audio;
    check(r == 0 && d.bg == THEME_BG_IMAGE && theme_file_kind(d.files[d.bg_file]) == THEME_FILE_VIDEO && theme_fallback(&d, d.menu, &still, &audio) &&
              still < 0 && audio >= 0 && !theme_fallback(&d, d.music[0], &still, &audio),
          "parser: a video background, video music and set-stage track, a sound-only fallback");
    r = theme_parse(&d, "name=\"x\"\nrandom_art=\"art/q.png\"\n", err, sizeof err);
    check(r == 0 && d.random_art == 0 && !strcmp(d.files[0], "art/q.png") && theme_file_kind(d.files[0]) == THEME_FILE_IMAGE, "parser: random_art, an image");
    r = theme_parse(&d, "name=\"x\"\nbackground=\"b.png\"\nrandom_art=\"r.webm\"\n[fallbacks]\n\"r.webm\" = [\"r.jpg\"]\n", err, sizeof err);
    check(r == 0 && d.random_art == 1 && theme_fallback(&d, d.random_art, &still, &audio) && still == 2 && audio < 0,
          "parser: random_art, a video with its fallback still (a file of the theme: hashed, agreed like the others)");
    r = theme_parse(&d, "name=\"x\"\n", err, sizeof err);
    check(r == 0 && d.random_art < 0, "parser: no random_art, none");
}

// --- F: the CSS's clips through the flow and across theme switches ---------------------------------------

static ThemeLib s_lib2;
static SessionContent s_content2;

// A slot's clip by its picture's width (the fixtures differ: grid_clip 320 wide, random_waves 128).
static u32 clip_w(Video *v)
{
    u32 w = 0, h = 0, sr = 0;
    if (v) video_picture(v, &w, &h, &sr);   // (its size, picture or not yet)
    return w;
}

static void run_f(void)
{
    printf("F the CSS's clips: closed for the match, resumed after it; a theme switch replaces them\n");
    // two themes: A's background is the 320-wide clip and its Random art the 128-wide one; B's the other way round
    static const char ta[] = "name = \"Switch A\"\nbackground = \"a_bg.mp4\"\nrandom_art = \"a_rnd.mp4\"\nmenu_music = \"a_bg.mp4\"\n";
    static const char tb[] = "name = \"Switch B\"\nbackground = \"b_bg.mp4\"\nrandom_art = \"b_rnd.mp4\"\n";
    mkdir(DIR "/themes2", 0755);
    mkdir(DIR "/themes2/a", 0755);
    mkdir(DIR "/themes2/b", 0755);
    bool ok = spit(DIR "/themes2/a/theme.toml", ta, sizeof ta - 1) && spit(DIR "/themes2/b/theme.toml", tb, sizeof tb - 1) &&
              copy(s_sample, DIR "/themes2/a/a_bg.mp4") && copy(s_rnd, DIR "/themes2/a/a_rnd.mp4") && copy(s_rnd, DIR "/themes2/b/b_bg.mp4") &&
              copy(s_sample, DIR "/themes2/b/b_rnd.mp4");
    const char *dirs[1] = { DIR "/themes2" };
    theme_lib_scan(&s_lib2, dirs, 1);
    if (!ok || s_lib2.n != 2) {
        check(false, "the two switch themes");
        return;
    }
    s32 ia = !strcmp(s_lib2.t[0]->def.name, "Switch A") ? 0 : 1, ib = 1 - ia;
    s_content2.nthemes = 2;
    theme_session(s_lib2.t[ia], &s_content2.themes[0]);
    theme_session(s_lib2.t[ib], &s_content2.themes[1]);
    const SessionContent *keep = s_fs.content;
    s_fs.content = &s_content2;
    s_fs.st.party.theme = 0;
    s_fs.st.party.track = PARTY_TRACK_MENU;
    ThemePlayer *tp = themeplay_create();
    themeplay_set_lib(tp, &s_lib2);
    themeplay_set_offline(tp, true);
    themeplay_volumes(tp, 1.0F, 1.0F, 1.0F, 1.0F);
    s_bg_video = s_rnd_video = NULL;
    u64 t = 1;
    // the CSS: A's clips, watched as the CSS draws them
    for (; t <= 60; t++) {
        frame(tp, SESSION_CSS, PARTY_NONE, t, t);
        if (s_bg_video) video_picture(s_bg_video, NULL, NULL, NULL);
        if (s_rnd_video) video_picture(s_rnd_video, NULL, NULL, NULL);
    }
    ThemePlayStatus st = themeplay_status(tp);
    Video *a_bg = s_bg_video;
    f64 parked_at = video_position(a_bg);
    check(!strcmp(st.bg, "video") && clip_w(s_bg_video) == 320 && clip_w(s_rnd_video) == 128 && st.css_videos_open == 2, "A on the CSS: its background and Random clips");
    // LOADING and the match: both closed (the CSS let go first); the music, a video, plays its sound only
    frame(tp, SESSION_STAGE, PARTY_NONE, t, t), t++;
    st = themeplay_status(tp);
    check(st.css_videos_open == 2 && s_bg_video == a_bg, "the stage select: still open (the CSS's out transition, the way back)");
    u32 opened = st.videos_opened;
    for (u64 e = t + 30; t < e; t++) frame(tp, SESSION_LOADING, PARTY_NONE, t, t);
    st = themeplay_status(tp);
    check(st.css_videos_open == 0 && s_bg_video == NULL && s_rnd_video == NULL && !strcmp(st.bg, "parked") && !strcmp(st.random_art, "parked"),
          "LOADING: the background and the Random art are closed (parked)");
    for (u64 e = t + 60; t < e; t++) frame(tp, SESSION_MATCH, PARTY_NONE, t, t);
    st = themeplay_status(tp);
    check(st.css_videos_open == 0 && st.videos_opened == opened, "the match: nothing of the CSS's is open or reopened");
    check(st.video && st.file == 0 && !st.music_picture, "the match's music, a video: its sound only (no picture decoded)");
    // the results: reopened ahead of the return, where they were
    frame(tp, SESSION_RESULTS, PARTY_NONE, t, t), t++;
    st = themeplay_status(tp);
    f64 back_at = video_position(s_bg_video);
    printf("        the background parked at %.2f s, reopened at %.2f s\n", parked_at, back_at);
    check(st.css_videos_open == 2 && !strcmp(st.bg, "video") && clip_w(s_bg_video) == 320 && back_at > parked_at - 0.1 && back_at < parked_at + 0.3,
          "the results: A's clips reopened, the background where it was parked");
    // the next theme takes over on the return (party.next_theme -> party.theme in return_to_css)
    s_fs.st.party.theme = 1;
    for (u64 e = t + 10; t < e; t++) frame(tp, SESSION_CSS, PARTY_NONE, t, t);
    st = themeplay_status(tp);
    check(!strcmp(st.bg, "video") && clip_w(s_bg_video) == 128 && clip_w(s_rnd_video) == 320 && st.css_videos_open == 2,
          "A -> B on the return to the CSS: B's background and Random clips replace A's");
    // and back, on the CSS itself (a host's change)
    s_fs.st.party.theme = 0;
    for (u64 e = t + 10; t < e; t++) frame(tp, SESSION_CSS, PARTY_NONE, t, t);
    st = themeplay_status(tp);
    check(!strcmp(st.bg, "video") && clip_w(s_bg_video) == 320 && clip_w(s_rnd_video) == 128, "B -> A on the CSS: A's clips again");
    // a switch while parked: the new theme's clips open on the return, from their start
    for (u64 e = t + 5; t < e; t++) frame(tp, SESSION_MATCH, PARTY_NONE, t, t);
    s_fs.st.party.theme = 1;
    frame(tp, SESSION_MATCH, PARTY_NONE, t, t), t++;
    st = themeplay_status(tp);
    check(st.css_videos_open == 0 && !strcmp(st.bg, "parked"), "A -> B during the match: parked, nothing opened");
    frame(tp, SESSION_CSS, PARTY_NONE, t, t), t++;
    st = themeplay_status(tp);
    check(clip_w(s_bg_video) == 128 && clip_w(s_rnd_video) == 320 && video_position(s_bg_video) < 0.5, "... B's clips on the CSS, from their start");
    // no session (the shell alone): closed
    themeplay_frame(tp, NULL, t, t * 1000 / 60);
    st = themeplay_status(tp);
    check(st.css_videos_open == 0 && s_bg_video == NULL && s_rnd_video == NULL, "no session: the CSS's clips are closed");
    themeplay_destroy(tp);
    s_fs.content = keep;
    s_fs.st.party.theme = 0;
    theme_lib_free(&s_lib2);
}

// --- G: a song's end ----------------------------------------------------------------------------------------

#define G_RATE AU_RATE
#define G_SECS 4
#define G_START 0.5
#define G_END 1.5
#define G_LOW 440.0    // the window's tone
#define G_HIGH 3000.0  // outside it

// The fixture: G_SECS of a 0.3 sine, G_LOW inside [G_START, G_END), G_HIGH outside (16-bit stereo WAV, written by hand).
static bool g_tone(const char *path)
{
    const u32 n = G_RATE * G_SECS;
    s16 *pcm = malloc((size_t)n * 2 * sizeof(s16));
    if (!pcm) return false;
    f64 ph = 0.0;
    for (u32 i = 0; i < n; i++) {
        const f64 t = (f64)i / G_RATE, f = t >= G_START && t < G_END ? G_LOW : G_HIGH;
        ph += 2.0 * 3.14159265358979 * f / G_RATE;
        pcm[2 * i] = pcm[2 * i + 1] = (s16)(0.3 * 32767.0 * sin(ph));
    }
    u8 h[44];
    const u32 bytes = n * 4;
    memcpy(h, "RIFF", 4);
    const u32 v[] = { 36 + bytes, 0, 16, 0, G_RATE, G_RATE * 4, 0, bytes };
    memcpy(h + 4, &v[0], 4);
    memcpy(h + 8, "WAVEfmt ", 8);
    memcpy(h + 16, &v[2], 4);
    const u16 fmt[] = { 1, 2 };
    memcpy(h + 20, fmt, 4);
    memcpy(h + 24, &v[4], 4);
    memcpy(h + 28, &v[5], 4);
    const u16 blk[] = { 4, 16 };
    memcpy(h + 32, blk, 4);
    memcpy(h + 36, "data", 4);
    memcpy(h + 40, &v[7], 4);
    FILE *f = fopen(path, "wb");
    bool ok = f && fwrite(h, 1, 44, f) == 44 && fwrite(pcm, 4, n, f) == n;
    if (f) fclose(f);
    free(pcm);
    return ok;
}

// A render cut in 10 ms windows: each one's peak and zero crossings (the left channel).
typedef struct GWin { f32 peak; u32 cross; } GWin;
static u32 g_windows(const f32 *out, u32 frames, GWin *w, u32 max)
{
    const u32 k = G_RATE / 100;
    u32 n = 0;
    for (u32 a = 0; a + k <= frames && n < max; a += k, n++) {
        w[n].peak = 0.0F, w[n].cross = 0;
        for (u32 i = a; i < a + k; i++) {
            const f32 x = out[2 * i];
            if (fabsf(x) > w[n].peak) w[n].peak = fabsf(x);
            if (i > a && (x >= 0.0F) != (out[2 * (i - 1)] >= 0.0F)) w[n].cross++;
        }
    }
    return n;
}

static void run_g(void)
{
    printf("G a song's end (start %.1f s, end %.1f s)\n", G_START, G_END);
    mkdir(DIR "/songend", 0755);
    mkdir(DIR "/songend/endtest", 0755);
    static const char toml[] = "# app_video's song-end theme (tests/video.c G)\nname = \"End Test\"\nmenu_music = \"tone.wav\"\n"
                               "\n[[song]]\nfile = \"tone.wav\"\nstart = 0.5\nend = 1.5\n";
    if (!g_tone(DIR "/songend/endtest/tone.wav") || !spit(DIR "/songend/endtest/theme.toml", toml, sizeof toml - 1)) {
        check(false, "the song-end fixture");
        return;
    }
    static ThemeLib lib;
    static SessionContent content;
    const char *dirs[1] = { DIR "/songend" };
    theme_lib_scan(&lib, dirs, 1);
    const ThemeSong *sg = lib.n ? theme_song(&lib.t[0]->def, 0) : NULL;
    check(sg && sg->has_end && sg->end == 1.5F && sg->has_start, "the theme's [[song]] has its start and end");
    if (!sg) return;
    memset(&content, 0, sizeof content);
    content.nthemes = 1;
    theme_session(lib.t[0], &content.themes[0]);
    const SessionContent *keep = s_fs.content;
    const PartyState keep_pa = s_fs.st.party;
    s_fs.content = &content;
    s_fs.st.party.theme = 0;
    s_fs.st.party.popup = PARTY_POPUP_NONE;
    enum { TICKS = 200, FR = 800 };   // 3.33 s
    static f32 out[TICKS * FR * 2];
    static GWin w[TICKS * FR / (G_RATE / 100) + 1];
    for (int pass = 0; pass < 2; pass++) {   // 0: the menu music (loops), 1: the popup's preview (once)
        ThemePlayer *tp = themeplay_create();
        themeplay_set_lib(tp, &lib);
        themeplay_set_offline(tp, true);
        themeplay_volumes(tp, 1.0F, 1.0F, 1.0F, 1.0F);
        themeplay_set_local(tp, 1);
        s_fs.st.phase = pass ? SESSION_MATCH : SESSION_CSS;   // (the preview: in the stage-track popup, over the stage's own music)
        s_fs.st.party.track = PARTY_TRACK_GAME;
        s_fs.st.party.popup = pass ? PARTY_POPUP_TRACK : PARTY_POPUP_NONE;
        s_fs.st.party.chooser = 0;
        s_fs.st.party.locked = false;
        s_fs.st.party.nopt = 1;
        s_fs.st.party.opt[0] = PARTY_TRACK_MENU;
        s_fs.st.party.cursor = 0;
        s_fs.st.party.seq = 1;
        s_fs.st.party.preview = 0;
        memset(out, 0, sizeof out);
        for (u32 t = 0; t < TICKS; t++) {
            if (pass && t == 1) s_fs.st.party.preview = 1;   // (X: the chooser previews the option)
            s_fs.st.tick = t;
            themeplay_frame(tp, &s_fs, t, (u64)t * 1000 / 60);
            themeplay_render_add(tp, out + (size_t)t * FR * 2, FR);
        }
        const ThemePlayStatus st = themeplay_status(tp);
        const char *wav = pass ? DIR "/songend_once.wav" : DIR "/songend_loop.wav";
        au_wav_write_f32(wav, out, TICKS * FR, 2, G_RATE);
        const u32 n = g_windows(out, TICKS * FR, w, SM_ARRAY_COUNT(w));
        u32 loud = 0, high = 0, first = n, last = 0;
        for (u32 i = 0; i < n; i++) {
            if (w[i].peak > 0.02F) {
                loud++;
                if (first == n) first = i;
                last = i;
                if (w[i].cross > 20) high++;   // (440 Hz: ~9 crossings in 10 ms; 3000 Hz: ~60)
            }
        }
        if (!pass) {
            // the seams: a dip (the 20 ms fade out and in) once a second of playing
            u32 dips = 0;
            for (u32 i = first + 20; i + 1 < n; i++)
                if (w[i].peak < 0.7F * w[first + 50].peak && w[i - 1].peak >= 0.7F * w[first + 50].peak) dips++;
            printf("        loop: %u of %u windows heard (from %.2f s), %u high-tone windows, %u dips, %u seams; %s\n", loud, n, first / 100.0, high, dips,
                   st.seams, wav);
            check(st.windowed && st.file == 0 && !st.win_done, "the menu music plays through its window");
            check(high == 0, "never a sample outside [start, end): no high tone");
            check(loud + 8 >= n - first, "it plays on without a gap (a loop)");
            check(st.seams >= 3 && dips >= 3 && dips <= st.seams + 1, "at its end it comes back to its start (a seam a second)");
        } else {
            f32 early = 0.0F, fading = 0.0F;
            for (u32 i = first + 10; i < first + 40 && i < n; i++) early = w[i].peak > early ? w[i].peak : early;
            for (u32 i = first + 80; i < first + 95 && i < n; i++) fading = w[i].peak > fading ? w[i].peak : fading;
            printf("        once: heard %.2f..%.2f s, %u high-tone windows, peak %.3f early, %.3f in its last 0.2 s; %s\n", first / 100.0, last / 100.0, high,
                   (double)early, (double)fading, wav);
            check(st.preview && st.windowed && st.win_done, "the preview played to its end");
            check(high == 0, "never a sample outside [start, end): no high tone");
            check(last >= first + 85 && last <= first + 101, "it stops on its end (one second after its start)");
            check(fading > 0.0F && fading < 0.5F * early, "it fades out over its last half second");
        }
        themeplay_destroy(tp);
    }
    // an end past the file's: the window ends at the file's end (logged), it still loops back to its start
    static const char toml2[] = "name = \"End Test\"\nmenu_music = \"tone.wav\"\n\n[[song]]\nfile = \"tone.wav\"\nstart = 3.5\nend = 9.0\n";
    spit(DIR "/songend/endtest/theme.toml", toml2, sizeof toml2 - 1);
    theme_lib_free(&lib);
    memset(&lib, 0, sizeof lib);
    theme_lib_scan(&lib, dirs, 1);
    memset(&content, 0, sizeof content);
    content.nthemes = 1;
    if (lib.n) theme_session(lib.t[0], &content.themes[0]);
    s_fs.st.phase = SESSION_CSS;
    s_fs.st.party.popup = PARTY_POPUP_NONE;
    ThemePlayer *tp = themeplay_create();
    themeplay_set_lib(tp, &lib);
    themeplay_set_offline(tp, true);
    themeplay_volumes(tp, 1.0F, 1.0F, 1.0F, 1.0F);
    for (u32 t = 0; t < 120; t++) {
        s_fs.st.tick = t;
        themeplay_frame(tp, &s_fs, t, (u64)t * 1000 / 60);
        themeplay_render_add(tp, out, FR);
    }
    const ThemePlayStatus st = themeplay_status(tp);
    check(lib.n && st.windowed && st.seams >= 3 && !st.win_done, "an end past the file: it ends at the file's end and loops back to its start");
    themeplay_destroy(tp);
    theme_lib_free(&lib);
    s_fs.content = keep;
    s_fs.st.party = keep_pa;
}

int main(void)
{
    mkdir("/tmp/smashengine", 0755);
    mkdir("/tmp/smashengine/video", 0755);
    mkdir(DIR, 0755);
    sm_cache_set_root(DIR "/cache");   // (the gains it measures stay here)
    run_g();   // (its own fixture: before the theme fixtures' check)
    snprintf(s_sample, sizeof s_sample, "%s/grid_minimal/grid_clip.mp4", SM_TEST_THEMES);
    snprintf(s_png, sizeof s_png, "%s/grid_minimal/grid_clip.png", SM_TEST_THEMES);
    snprintf(s_wav, sizeof s_wav, "%s/grid_minimal/ding.wav", SM_TEST_THEMES);
    snprintf(s_rnd, sizeof s_rnd, "%s/grid_minimal/random_waves.mp4", SM_TEST_THEMES);
    snprintf(s_rnd_jpg, sizeof s_rnd_jpg, "%s/grid_minimal/random_waves.jpg", SM_TEST_THEMES);
    s_ffmpeg = system("ffmpeg -hide_banner -version >/dev/null 2>&1") == 0;
    printf("app_video: video %s, ffmpeg CLI %s\n", video_available() ? "on" : "off (SM_VIDEO=OFF)", s_ffmpeg ? "found" : "not found");
    FILE *probe = fopen(s_sample, "rb");
    if (!probe) {   // (CMake's test_themes needs Python 3 and ffmpeg)
        printf("app_video: SKIP: no theme fixtures at %s (make_samples.py --fixtures, CMake's test_themes)\n", SM_TEST_THEMES);
        return 0;
    }
    fclose(probe);
    if (!make_theme()) {
        printf("FAIL: the test theme\n");
        return 1;
    }
    if (video_available()) {
        run_a();
        run_b();
        run_c();
        run_f();
    }
    run_d_off();
    run_e();
    theme_lib_free(&s_lib);
    printf("app_video: %d/%d checks passed\n", s_checks - s_fail, s_checks);
    return s_fail ? 1 : 0;
}
