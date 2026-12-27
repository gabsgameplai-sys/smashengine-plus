// app_rhythm_beats — the rhythm studio's beat finding (rhythm_beats.h) on synthetic songs with known beats: the tempo, the tracked beats,
// an onset's time.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "rhythm_beats.h"

static int fails;
#define CHECK(c, msg) do { if (!(c)) { printf("FAIL: %s\n", msg); fails++; } else printf("ok: %s\n", msg); } while (0)

// A stereo song at `rate`: a kick (a falling 120..50 Hz thump) on every beat from `first` s, a hi-hat (noise) on the off-beats, quiet noise
// under it all. Beat times (ms) into truth.
static s16 *song(u32 rate, f64 secs, f64 bpm, f64 first, u32 *frames, f64 *truth, s32 *nt)
{
    *frames = (u32)(secs * rate);
    s16 *p = calloc((size_t)*frames * 2, sizeof *p);
    u32 seed = 12345;
    f64 *x = calloc(*frames, sizeof *x);
    for (u32 i = 0; i < *frames; i++) {
        seed = seed * 1664525u + 1013904223u;
        x[i] = ((f64)(seed >> 8) / 16777216.0 - 0.5) * 0.01;
    }
    const f64 per = 60.0 / bpm;
    *nt = 0;
    for (f64 t = first; t < secs - 0.3; t += per) {
        truth[(*nt)++] = t * 1000.0;
        const u32 s0 = (u32)(t * rate);
        f64 ph = 0.0;
        for (u32 i = 0; i < rate / 5 && s0 + i < *frames; i++) {
            const f64 tt = (f64)i / rate, f = 50.0 + 70.0 * exp(-tt * 30.0);
            ph += 2.0 * M_PI * f / rate;
            x[s0 + i] += 0.7 * sin(ph) * exp(-tt * 12.0);
        }
        const u32 h0 = (u32)((t + per * 0.5) * rate);
        for (u32 i = 0; i < rate / 40 && h0 + i < *frames; i++) {
            seed = seed * 1664525u + 1013904223u;
            x[h0 + i] += ((f64)(seed >> 8) / 16777216.0 - 0.5) * 0.25 * exp(-(f64)i / rate * 150.0);
        }
    }
    for (u32 i = 0; i < *frames; i++) {
        const f64 v = x[i] > 1.0 ? 1.0 : x[i] < -1.0 ? -1.0 : x[i];
        p[2 * i] = p[2 * i + 1] = (s16)(v * 32000.0);
    }
    free(x);
    return p;
}

static void run(f64 bpm, u32 rate)
{
    static f64 truth[512], got[1024];
    s32 nt;
    u32 frames;
    s16 *p = song(rate, 30.0, bpm, 0.37, &frames, truth, &nt);
    RhOnsets o;
    char m[160];
    snprintf(m, sizeof m, "%.0f BPM at %u Hz: onsets", bpm, (unsigned)rate);
    CHECK(rh_onsets(p, frames, 2, rate, &o), m);
    const f64 per = rh_tempo_period(&o);
    snprintf(m, sizeof m, "%.0f BPM: the period %.2f ms (truth %.2f)", bpm, per, 60000.0 / bpm);
    CHECK(fabs(per - 60000.0 / bpm) < 2.0, m);
    const s32 n = rh_track_beats(&o, per, got, 1024);
    s32 near = 0;
    f64 worst = 0.0;
    for (s32 i = 0; i < nt; i++) {
        f64 best = 1e9;
        for (s32 k = 0; k < n; k++) best = fmin(best, fabs(got[k] - truth[i]));
        if (best < 8.0) near++;
        if (best < 100.0) worst = fmax(worst, best);
    }
    snprintf(m, sizeof m, "%.0f BPM: %d of %d beats tracked within 8 ms (%d found, worst %.1f ms)", bpm, (int)near, (int)nt, (int)n, worst);
    CHECK(near >= nt - 1 && n <= nt + 2, m);
    f32 st;
    const f64 pk = rh_onset_peak(&o, truth[10] + 30.0, 45.0, &st);
    snprintf(m, sizeof m, "%.0f BPM: a tap 30 ms late finds the kick's onset (%.1f ms off)", bpm, pk - truth[10]);
    CHECK(fabs(pk - truth[10]) < 6.0 && st > 1.0F, m);
    rh_onsets_free(&o);
    free(p);
}

int main(void)
{
    run(128.0, 44100);
    run(95.0, 48000);
    run(174.0, 44100);
    printf(fails ? "FAILED (%d)\n" : "PASSED\n", fails);
    return fails != 0;
}
