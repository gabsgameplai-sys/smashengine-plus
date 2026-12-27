// audio_clip — UI themes' audio files (au_clip.h): the four formats decode (the tests' theme fixtures, CMake's
// test_themes: WAV, Ogg Vorbis, MP3 and Ogg Opus, all synthesised by tools/themes/make_samples.py --fixtures; SKIPped
// without them), the loudness measure on known
// signals, the normalising gain and its peak ceiling, the streaming decoder's loop, and its seek (a song's start):
// sample-exact against the whole decode, a start past the end plays from the beginning. Headless; no game data.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <time.h>

#include "au_clip.h"

#ifndef SM_TEST_THEMES
#define SM_TEST_THEMES "test_themes"   // (CMake's sm_test_themes names the build tree's)
#endif

static int s_fail;
static void check(bool ok, const char *what)
{
    if (!ok) {
        printf("  FAIL  %s\n", what);
        s_fail++;
    }
}

static u8 *slurp(const char *path, size_t *n)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long L = ftell(f);
    fseek(f, 0, SEEK_SET);
    u8 *b = malloc((size_t)L);
    if (b && fread(b, 1, (size_t)L, f) != (size_t)L) free(b), b = NULL;
    fclose(f);
    *n = (size_t)L;
    return b;
}

static void file_case(const char *rel, AuClipFormat fmt, f32 min_secs)
{
    char path[600];
    snprintf(path, sizeof path, "%s/%s", SM_TEST_THEMES, rel);
    size_t n;
    u8 *b = slurp(path, &n);
    check(b != NULL, rel);
    if (!b) return;
    check(au_clip_format(b, n) == fmt, "the format is sniffed from the bytes");
    u32 frames, ch, rate;
    s16 *pcm = au_clip_decode(b, n, &frames, &ch, &rate);
    if (!pcm && fmt == AU_CLIP_OPUS) {   // (built without libopus: AU_HAVE_OPUS)
        printf("  %-28s SKIP (built without libopus)\n", rel);
        free(b);
        return;
    }
    check(pcm && frames > 0 && (ch == 1 || ch == 2) && rate >= 8000, "it decodes");
    f32 peak = 0.0F, ld = pcm ? au_clip_loudness(pcm, frames, ch, rate, &peak) : -100.0F;
    f32 g = au_clip_norm_gain(ld, peak, AU_CLIP_TARGET_DB, AU_CLIP_PEAK_CEILING);
    check(rate && (f32)frames / (f32)rate >= min_secs, "its length");
    check(ld > -60.0F && ld < 0.0F && peak > 0.01F, "a sane loudness and peak");
    check(peak * g <= AU_CLIP_PEAK_CEILING + 1e-4F, "the gain never lifts the peak past -1 dBFS");
    // streaming the whole file once, then looping into its start
    AuClipStream *s = au_clip_stream_open(b, n, true, 1.0F);
    check(s != NULL && au_clip_stream_rate(s) == rate, "it streams at its rate");
    u32 total = 0;
    s16 buf[2 * 1024];
    for (int k = 0; s && k < 4096 && total < frames + 4096; k++) total += au_clip_stream_read(s, buf, 1024);
    check(total >= frames + 4096 && !au_clip_stream_ended(s), "a looping stream runs past its end");
    au_clip_stream_close(s);
    s = au_clip_stream_open(b, n, false, 1.0F);
    u32 once = 0, got;
    while (s && (got = au_clip_stream_read(s, buf, 1024)) > 0) once += got;
    check(s && au_clip_stream_ended(s) && once + 2048 >= frames && once <= frames + 2048, "a one-shot stream ends at the file's length");
    au_clip_stream_close(s);
    // the start: halfway in, the next samples are the whole decode's from there (left channel: the stream is stereo)
    s = au_clip_stream_open(b, n, true, 1.0F);
    f64 at = (f64)(frames / 2) / rate;
    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    bool sk = s && au_clip_stream_seek(s, at);
    clock_gettime(CLOCK_MONOTONIC, &t1);
    f64 ms = (f64)(t1.tv_sec - t0.tv_sec) * 1e3 + (f64)(t1.tv_nsec - t0.tv_nsec) * 1e-6;
    u32 got2 = sk ? au_clip_stream_read(s, buf, 1024) : 0;
    u32 from = (u32)(at * rate), bad = 0;
    for (u32 i = 0; i < got2 && from + i < frames; i++) bad += abs(buf[2 * i] - pcm[(size_t)(from + i) * ch]) > 1;
    check(sk && got2 == 1024 && bad == 0, "a seek halfway resumes on the very sample (nothing cut)");
    check(s && !au_clip_stream_seek(s, (f64)frames / rate + 5.0), "a start past the end fails");
    u32 got3 = s ? au_clip_stream_read(s, buf, 256) : 0, bad3 = 0;
    for (u32 i = 0; i < got3; i++) bad3 += abs(buf[2 * i] - pcm[(size_t)i * ch]) > 1;
    check(got3 == 256 && bad3 == 0, "and plays from the beginning");
    // its length, and a seek to 0: the beginning again
    s = au_clip_stream_open(b, n, false, 1.0F);
    const f64 len = au_clip_stream_length(s);
    check(fabs(len - (f64)frames / rate) < 0.06, "its length is the decode's");
    au_clip_stream_read(s, buf, 1024);
    u32 got4 = s && au_clip_stream_seek(s, 0.0) ? au_clip_stream_read(s, buf, 256) : 0, bad4 = 0;
    for (u32 i = 0; i < got4; i++) bad4 += abs(buf[2 * i] - pcm[(size_t)i * ch]) > 1;
    check(got4 == 256 && bad4 == 0, "a seek to 0 is the beginning");
    au_clip_stream_close(s);
    printf("  %-28s %u Hz x%u, %.2f s, loudness %.1f dBFS, peak %.2f, gain %.2f; seek to %.2f s in %.2f ms\n", rel, rate, ch,
           (double)frames / rate, (double)ld, (double)peak, (double)g, at, ms);
    free(pcm);
    free(b);
}

int main(void)
{
    // a full-scale sine is -3 dBFS by mean square; a quieter one 20 dB lower; silence is -100
    const u32 rate = 48000, n = rate * 2;
    s16 *a = malloc(sizeof(s16) * n);
    for (u32 i = 0; i < n; i++) a[i] = (s16)(32000.0 * sin(2.0 * 3.141592653589793 * 440.0 * i / rate));
    f32 pk, l0 = au_clip_loudness(a, n, 1, rate, &pk);
    check(fabsf(l0 - (-3.1F)) < 0.3F && pk > 0.97F, "a full-scale sine measures -3 dBFS");
    au_clip_apply_gain(a, n, 0.1F);
    f32 l1 = au_clip_loudness(a, n, 1, rate, &pk);
    check(fabsf((l0 - l1) - 20.0F) < 0.3F, "a tenth of the amplitude measures 20 dB lower");
    f32 g = au_clip_norm_gain(l1, pk, AU_CLIP_TARGET_DB, AU_CLIP_PEAK_CEILING);
    check(fabsf(20.0F * log10f(g) - (AU_CLIP_TARGET_DB - l1)) < 0.1F, "the gain brings it to the target");
    memset(a, 0, sizeof(s16) * n);
    check(au_clip_loudness(a, n, 1, rate, &pk) <= -99.0F && au_clip_norm_gain(-100.0F, 0.0F, -18.0F, 0.89F) == 1.0F, "silence stays silent");
    free(a);
    check(au_clip_decode((const u8 *)"not audio at all", 16, &(u32){ 0 }, &(u32){ 0 }, &(u32){ 0 }) == NULL, "garbage doesn't decode");
    // a song's start and end on a decoded clip (the night jingle): frame i holds i (mod 30000), stereo
    {
        const u32 r = 1000, fr = 4000;
        s16 *w = malloc(sizeof(s16) * fr * 2);
        for (u32 i = 0; i < fr; i++) w[2 * i] = w[2 * i + 1] = (s16)(i % 30000);
        u32 len = fr;
        au_clip_window_pcm(w, &len, 2, r, 1.0, 3.0, 0.5);
        check(len == 2000 && w[0] == 1000 && w[2 * 100] == 1100, "the window keeps [start, end): it begins on its start");
        check(w[2 * 1499] == 2499 && w[2 * 1500] < 2500 && w[2 * 1999] == 0 && w[2 * 1750 + 1] < w[2 * 1600 + 1], "and fades out over its last half second to its end");
        len = fr;
        for (u32 i = 0; i < fr; i++) w[2 * i] = w[2 * i + 1] = (s16)(i % 30000);
        au_clip_window_pcm(w, &len, 2, r, 0.0, 9.0, 0.5);
        check(len == fr && w[2 * (fr - 1)] == (s16)(fr - 1), "an end past the clip: the clip's own end, no fade");
        au_clip_window_pcm(w, &len, 2, r, 5.0, 0.0, 0.5);
        check(len == fr, "a start past the end: nothing changes");
        free(w);
    }
    printf("audio_clip: synthetic sine %.2f dBFS, at a tenth %.2f\n", (double)l0, (double)l1);
    FILE *probe = fopen(SM_TEST_THEMES "/sine_party/theme.toml", "rb");
    if (!probe) {
        printf("audio_clip: SKIP the theme files (no fixtures at %s: make_samples.py --fixtures, CMake's test_themes)\n", SM_TEST_THEMES);
        printf(s_fail ? "FAIL (%d)\n" : "ok\n", s_fail);
        return s_fail != 0;
    }
    fclose(probe);
    file_case("sine_party/fanfare_up.wav", AU_CLIP_WAV, 0.5F);
    file_case("sine_party/menu_loop.ogg", AU_CLIP_OGG, 3.0F);
    file_case("sine_party/triad_hit.mp3", AU_CLIP_MP3, 0.5F);
    file_case("night_drive/cruise.mp3", AU_CLIP_MP3, 3.0F);
    file_case("night_drive/drift.ogg", AU_CLIP_OGG, 3.0F);
    file_case("night_drive/drift.opus", AU_CLIP_OPUS, 3.0F);   // (a packet at a time; its seek from a page 80 ms before the sample)
    printf(s_fail ? "FAIL (%d)\n" : "ok\n", s_fail);
    return s_fail != 0;
}
