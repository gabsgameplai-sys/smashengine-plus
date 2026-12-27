// app_rhythm_wave — the rhythm studio's waveform views and scrubbing (rhythm_wave.h): the band split (a pure tone in its band, a click
// in all three), the per-band attacks of a drum pattern, the spectrogram (a sine's row and level, an impulse's column, an attack's time
// within a hop in both windows), the scrub step for a zoom and its grid, the grain (its length, fades and samples), and the grain played
// through the mixer the studio plays it on (no clicks, the right length).
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "au_mix.h"
#include "rhythm_wave.h"

static int fails;
#define CHECK(c, ...)                                                                                                                     \
    do {                                                                                                                                  \
        printf((c) ? "ok: " : "FAIL: "), printf(__VA_ARGS__), printf("\n");                                                               \
        if (!(c)) fails++;                                                                                                                \
    } while (0)

static f64 rms(const f32 *x, u32 a, u32 b)
{
    f64 s = 0.0;
    for (u32 i = a; i < b; i++) s += (f64)x[i] * x[i];
    return sqrt(s / (b - a));
}

static f64 db(f64 x) { return 20.0 * log10(x + 1e-12); }

static void band_split_tests(void)
{
    const u32 rate = 48000, n = rate;
    f32 *x = malloc(n * sizeof *x), *lo = malloc(n * sizeof *lo), *mid = malloc(n * sizeof *mid), *hi = malloc(n * sizeof *hi);
    static const struct { f64 hz; int band; } kTones[] = { { 60.0, 0 }, { 110.0, 0 }, { 800.0, 1 }, { 1200.0, 1 }, { 6000.0, 2 }, { 10000.0, 2 } };
    for (size_t t = 0; t < sizeof kTones / sizeof kTones[0]; t++) {
        for (u32 i = 0; i < n; i++) x[i] = (f32)(0.5 * sin(2.0 * M_PI * kTones[t].hz * i / rate));
        rh_band_split(x, n, rate, lo, mid, hi);
        const f64 r[3] = { rms(lo, n / 4, n), rms(mid, n / 4, n), rms(hi, n / 4, n) };
        const int b = kTones[t].band;
        const f64 other = fmax(r[(b + 1) % 3], r[(b + 2) % 3]);
        CHECK(db(r[b]) - db(other) > 12.0 && fabs(db(r[b]) - db(rms(x, n / 4, n))) < 3.0,
              "a %.0f Hz tone lands in band %d (%.1f dB over the others, %.1f dB from the input)", kTones[t].hz, b, db(r[b]) - db(other),
              db(r[b]) - db(rms(x, n / 4, n)));
    }
    // a click: every band rings
    memset(x, 0, n * sizeof *x);
    x[1000] = 1.0F;
    rh_band_split(x, n, rate, lo, mid, hi);
    f64 pk[3] = { 0 };
    for (u32 i = 0; i < n; i++) pk[0] = fmax(pk[0], fabs(lo[i])), pk[1] = fmax(pk[1], fabs(mid[i])), pk[2] = fmax(pk[2], fabs(hi[i]));
    CHECK(pk[0] > 0.005 && pk[1] > 0.05 && pk[2] > 0.3, "a click is broadband: peaks low %.4f mid %.3f high %.3f", pk[0], pk[1], pk[2]);
    free(x), free(lo), free(mid), free(hi);
}

// A drum pattern at 120 BPM from 500 ms: kick (a falling 110..50 Hz thump) on the beats, a snare (a 1 kHz-ish noise burst through a
// band pass) on 2 and 4, a hat (bright noise) on the off-beats, and from 6 s a held 440 Hz tone. Times into the lists.
static s16 *drums(u32 rate, f64 secs, u32 *frames, f64 *kicks, int *nk, f64 *hats, int *nh)
{
    *frames = (u32)(secs * rate);
    f64 *x = calloc(*frames, sizeof *x);
    u32 seed = 777;
    *nk = *nh = 0;
    for (f64 t = 0.5; t < secs - 0.5; t += 0.5) {
        const u32 s0 = (u32)llround(t * rate);
        kicks[(*nk)++] = t * 1000.0;
        f64 ph = 0.0;
        for (u32 i = 0; i < rate / 4 && s0 + i < *frames; i++) {
            const f64 tt = (f64)i / rate;
            ph += 2.0 * M_PI * (50.0 + 60.0 * exp(-tt * 25.0)) / rate;
            x[s0 + i] += 0.6 * sin(ph) * exp(-tt * 10.0);
        }
        const u32 h0 = (u32)llround((t + 0.25) * rate);
        hats[(*nh)++] = (t + 0.25) * 1000.0;
        f64 p1 = 0.0;
        for (u32 i = 0; i < rate / 30 && h0 + i < *frames; i++) {
            seed = seed * 1664525u + 1013904223u;
            const f64 w = (f64)(seed >> 8) / 16777216.0 - 0.5, hp = w - p1;   // (first difference: brighter)
            p1 = w;
            x[h0 + i] += 0.25 * hp * exp(-(f64)i / rate * 120.0);
        }
    }
    for (u32 i = (u32)(6.0 * rate); i < *frames; i++) x[i] += 0.2 * sin(2.0 * M_PI * 440.0 * i / rate);
    s16 *p = malloc(sizeof(s16) * 2 * *frames);
    for (u32 i = 0; i < *frames; i++) {
        const f64 v = fmax(-1.0, fmin(1.0, x[i]));
        p[2 * i] = p[2 * i + 1] = (s16)lround(v * 32000.0);
    }
    free(x);
    return p;
}

static void bands_tests(void)
{
    f64 kicks[64], hats[64];
    int nk, nh;
    u32 frames;
    const u32 rate = 44100;   // (a 44.1 kHz song: the ms bins by sample time, no drift)
    s16 *p = drums(rate, 8.0, &frames, kicks, &nk, hats, &nh);
    RhBands b;
    CHECK(rh_bands(p, frames, 2, rate, &b) && b.n == (s32)(8000) + 1, "bands: %d ms for an 8 s song", b.n);
    int klo = 0, kfar = 0, hhi = 0;
    for (int i = 0; i < nk; i++) {
        bool hit = false;
        for (s32 a = 0; a < b.natt; a++) hit |= b.att[a].band == 0 && fabs(b.att[a].ms - kicks[i]) <= 5.0;
        klo += hit;
    }
    for (int i = 0; i < nh; i++) {
        bool hit = false;
        for (s32 a = 0; a < b.natt; a++) hit |= b.att[a].band == 2 && fabs(b.att[a].ms - hats[i]) <= 3.0;
        hhi += hit;
    }
    for (s32 a = 0; a < b.natt; a++) {   // (no low attack away from a kick)
        bool near = false;
        for (int i = 0; i < nk; i++) near |= fabs(b.att[a].ms - kicks[i]) <= 20.0;
        kfar += b.att[a].band == 0 && !near;
    }
    CHECK(klo == nk && kfar == 0, "every kick (%d) a LOW attack within 5 ms (%d found, %d stray)", nk, klo, kfar);
    CHECK(hhi == nh, "every hat (%d) a HIGH attack within 3 ms (%d found)", nh, hhi);
    // a kick's ms: its low envelope well over its high one; a hat's: the reverse
    const s32 k = (s32)kicks[3] + 4, h = (s32)hats[3] + 2;
    CHECK(b.env[0][k] / b.ref[0] > 0.5F && b.env[2][k] / b.ref[2] < 0.2F, "a kick reads LOW (low %.2f, high %.2f of their levels)",
          b.env[0][k] / b.ref[0], b.env[2][k] / b.ref[2]);
    CHECK(b.env[2][h] / b.ref[2] > 0.5F, "a hat reads HIGH (%.2f of its level)", b.env[2][h] / b.ref[2]);
    // the held tone: MID, steady (no attacks in mid after its start)
    int mid_after = 0;
    for (s32 a = 0; a < b.natt; a++) mid_after += b.att[a].band == 1 && b.att[a].ms > 6100.0;
    CHECK(b.env[1][7000] / b.ref[1] > 0.5F && mid_after == 0, "a held 440 Hz tone: MID (%.2f of its level), no attack once it holds (%d)",
          b.env[1][7000] / b.ref[1], mid_after);
    rh_bands_free(&b);
    free(p);
}

static s16 *mono_song(u32 frames) { return calloc(frames, sizeof(s16)); }

static void spec_tests(void)
{
    const u32 rate = 48000, frames = rate * 2;
    s16 *p = mono_song(frames);
    // a full-scale-ish sine at 1 kHz (short window) and one at 100 Hz (long window), each its own song
    static const f64 kHz[] = { 100.0, 1000.0, 5000.0 };
    for (int t = 0; t < 3; t++) {
        for (u32 i = 0; i < frames; i++) p[i] = (s16)lround(32767.0 * sin(2.0 * M_PI * kHz[t] * i / rate));
        RhSpec s;
        rh_spec_alloc(frames, rate, &s);
        const s32 c = s.cols / 2;
        rh_spec_columns(&s, p, frames, 1, c, c + 1, NULL, NULL);
        const u8 *col = s.db + (size_t)c * s.rows;
        s32 best = 0;
        for (s32 r = 1; r < s.rows; r++)
            if (col[r] > col[best]) best = r;
        const s32 want = rh_spec_row_of(&s, kHz[t]);
        CHECK(abs(best - want) <= 1 && fabs(rh_spec_db(col[best])) < 2.0, "a %.0f Hz sine: its row %d (expected %d, %.0f Hz), at %+.1f dB",
              kHz[t], best, want, rh_spec_row_hz(&s, best), rh_spec_db(col[best]));
        rh_spec_free(&s);
    }
    // an impulse at 1000 ms: the loudest column is the one centred on it
    memset(p, 0, frames * sizeof *p);
    p[rate] = 30000;
    RhSpec s;
    rh_spec_alloc(frames, rate, &s);
    rh_spec_columns(&s, p, frames, 1, 0, s.cols, NULL, NULL);
    s32 bc = 0;
    f64 bs = -1.0;
    for (s32 c = 0; c < s.cols; c++) {
        f64 sum = 0.0;
        for (s32 r = 0; r < s.rows; r++) sum += s.db[(size_t)c * s.rows + r];
        if (sum > bs) bs = sum, bc = c;
    }
    const s32 at = (s32)lround(1000.0 / s.hop_ms);
    const s32 far = (s32)lround(1060.0 / s.hop_ms);
    CHECK(abs(bc - at) <= 1 && s.db[(size_t)far * s.rows + s.rows - 10] == 0, "an impulse at 1000 ms: column %d (%.1f ms; expected %d), silent 60 ms on",
          bc, bc * s.hop_ms, at);
    // the high rows of that column: broadband
    int lit = 0;
    for (s32 r = 0; r < s.rows; r++) lit += rh_spec_db(s.db[(size_t)at * s.rows + r]) > -80.0;
    CHECK(lit > s.rows * 3 / 4, "the impulse's column is broadband (%d of %d rows over -80 dB)", lit, s.rows);
    rh_spec_free(&s);
    // an attack's time: a tone burst from 700 ms; the first column at most 6 dB under its steady level is the one centred on it (+- a hop)
    static const f64 kBurst[] = { 3000.0, 150.0 };
    for (int t = 0; t < 2; t++) {
        memset(p, 0, frames * sizeof *p);
        const u32 s0 = (u32)(0.7 * rate);
        for (u32 i = s0; i < frames; i++) p[i] = (s16)lround(16000.0 * sin(2.0 * M_PI * kBurst[t] * (i - s0) / rate));
        rh_spec_alloc(frames, rate, &s);
        rh_spec_columns(&s, p, frames, 1, 0, s.cols, NULL, NULL);
        const s32 row = rh_spec_row_of(&s, kBurst[t]);
        const u8 steady = s.db[(size_t)(s.cols - 200) * s.rows + row];
        s32 first = -1;
        for (s32 c = 0; c < s.cols && first < 0; c++)
            if (s.db[(size_t)c * s.rows + row] + 12 >= steady) first = c;
        CHECK(fabs(first * s.hop_ms - 700.0) <= s.hop_ms, "a %.0f Hz burst from 700 ms: first column within 6 dB of steady at %.1f ms (hop %.2f)",
              kBurst[t], first * s.hop_ms, s.hop_ms);
        rh_spec_free(&s);
    }
    // columns in ranges (the worker threads') equal one pass; the top level and the colour map's ends
    {
        u32 fr;
        f64 kk[64], hh[64];
        int nk, nh;
        s16 *d = drums(rate, 3.0, &fr, kk, &nk, hh, &nh);
        RhSpec a, b;
        rh_spec_alloc(fr, rate, &a), rh_spec_alloc(fr, rate, &b);
        rh_spec_columns(&a, d, fr, 2, 0, a.cols, NULL, NULL);
        rh_spec_columns(&b, d, fr, 2, 0, 333, NULL, NULL);
        rh_spec_columns(&b, d, fr, 2, 333, 801, NULL, NULL);
        rh_spec_columns(&b, d, fr, 2, 801, b.cols, NULL, NULL);
        CHECK(!memcmp(a.db, b.db, (size_t)a.cols * a.rows), "columns computed in three ranges equal one pass (%d columns)", a.cols);
        const f64 top = rh_spec_top_db(&a);
        CHECK(top > -40.0 && top < 0.0, "the drum song's top level %.1f dB", top);
        const size_t mem = (size_t)(300000.0 / a.hop_ms) * a.rows;
        printf("info: a 5-minute song's spectrogram: %zu bytes (%.1f MB)\n", mem, mem / 1048576.0);
        rh_spec_free(&a), rh_spec_free(&b);
        free(d);
    }
    CHECK(rh_spec_colour(0.0F) == (0xFF000000u | 4u << 16) && (rh_spec_colour(1.0F) & 0xFF) == 252, "the colour map: dark to pale yellow");
    free(p);
}

static void scrub_tests(void)
{
    // a step a few pixels wide: 8 s across 1500 px is 0.19 px a ms
    CHECK(rh_scrub_step(1500.0 / 8000.0, 4.0) == 50.0, "8 s over 1500 px: 50 ms steps");
    CHECK(rh_scrub_step(1500.0 / 2000.0, 4.0) == 10.0, "2 s over 1500 px: 10 ms steps");
    CHECK(fabs(rh_scrub_step(1500.0 / 5000.0, 4.0) - 1000.0 / 60.0) < 1e-9, "5 s over 1500 px: a tick (%s)", rh_scrub_step_name(rh_scrub_step(0.3, 4.0)));
    CHECK(rh_scrub_step(1500.0 / 300.0, 4.0) == 1.0, "300 ms over 1500 px: 1 ms steps");
    CHECK(rh_scrub_step(1500.0 / 600000.0, 4.0) == 1000.0, "10 minutes over 1500 px: 1 s steps (the coarsest)");
    CHECK(fabs(rh_scrub_snap(1007.0, RH_SCRUB_TICK_MS) - 1000.0) < 1e-9 && fabs(rh_scrub_snap(1010.0, RH_SCRUB_TICK_MS) - 61000.0 / 60.0) < 1e-9,
          "a tick step lands on song ticks (1007 -> 1000, 1010 -> 1016.67)");
    CHECK(rh_scrub_snap(1234.4, 5.0) == 1235.0 && rh_scrub_snap(1234.4, 0.0) == 1234.4 && rh_scrub_snap(-7.4, 5.0) == -5.0, "5 ms grid; step 0 free");
    CHECK(!strcmp(rh_scrub_step_name(5.0), "5 ms") && !strcmp(rh_scrub_step_name(RH_SCRUB_TICK_MS), "1 tick") && !strcmp(rh_scrub_step_name(0.0), "free"),
          "step names");
}

static void grain_tests(void)
{
    // a stereo ramp song at 44.1 kHz: left = frame index (mod 30000), right = minus that
    const u32 rate = 44100, frames = rate * 2;
    s16 *p = malloc(sizeof(s16) * 2 * frames);
    for (u32 i = 0; i < frames; i++) p[2 * i] = (s16)(i % 30000), p[2 * i + 1] = (s16) - (s16)(i % 30000);
    s16 *g;
    u32 ch;
    const u32 n = rh_grain(p, frames, 2, rate, 500.0, 45.0, 3.0, 10.0, &g, &ch);
    const u32 want = (u32)llround(48.0 * rate / 1000.0), nin = (u32)llround(3.0 * rate / 1000.0), s_at = (u32)llround(0.5 * rate);
    CHECK(n == want && ch == 2, "a 45 ms grain with a 3 ms lead fade: %u frames (expected %u), stereo", n, want);
    CHECK(abs(g[0]) < 0.01 * (s_at - nin) && abs(g[2 * (n - 1)]) < 0.01 * (s_at + n), "its ends are faded to silence (%d, %d)", g[0], g[2 * (n - 1)]);
    CHECK(g[2 * nin] == p[2 * s_at] && g[2 * nin + 1] == p[2 * s_at + 1], "full level from the playhead: frame %u is song frame %u (%d)", nin, s_at, g[2 * nin]);
    int same = 1;
    for (u32 i = nin; i + (u32)(0.010 * rate) < n; i++) same &= g[2 * i] == p[2 * (s_at - nin + i)] && g[2 * i + 1] == p[2 * (s_at - nin + i) + 1];
    CHECK(same, "between the fades: the song's own samples");
    int mono_fade = 1;   // (the fades rise and fall without a step)
    for (u32 i = 1; i < nin; i++) mono_fade &= g[2 * i] >= g[2 * (i - 1)];
    CHECK(mono_fade, "the fade-in rises steadily");
    free(g);
    // at the song's edges: silence outside it
    const u32 n2 = rh_grain(p, frames, 2, rate, 1.0, 45.0, 3.0, 10.0, &g, &ch);
    CHECK(n2 == want && g[0] == 0 && g[2] == 0, "a grain at 1 ms: the 2 ms before the song are silence");
    free(g);
    // more than two channels: mono
    s16 q[4 * 100];
    for (int i = 0; i < 400; i++) q[i] = 1000;
    rh_grain(q, 100, 4, 1000, 50.0, 10.0, 0.0, 0.0, &g, &ch);
    CHECK(ch == 1 && g[5] == 1000, "a 4-channel song's grain is mono (%u channels)", ch);
    free(g);
    free(p);
}

// The grain through the mixer the studio plays the song on (au_mix: the music bus, the song's rate resampled to the output's): it sounds
// for its length, starts and ends without a step, then silence.
static void grain_mixer_tests(void)
{
    const u32 rate = 44100, frames = rate;
    s16 *p = malloc(sizeof(s16) * frames);
    for (u32 i = 0; i < frames; i++) p[i] = 20000;   // (DC: a missing fade is a step)
    s16 *g;
    u32 ch;
    const u32 n = rh_grain(p, frames, 1, rate, 500.0, 45.0, 3.0, 10.0, &g, &ch);
    static AuMixer m;
    au_mix_init(&m);
    const u32 total = AU_RATE / 2;
    f32 *out = calloc((size_t)total * 2, sizeof *out);
    au_mix_render(&m, out, AU_RATE / 4);   // (the mixer's own start-up fade done)
    AuPcm pcm = { g, n, rate, (u8)ch, 0, 0 };
    AuVoiceDesc d = { &pcm, 1.0F, 0.0F, 1.0F, AU_BUS_MUSIC, 255, -1, 0.0F, 0, 0, 0 };
    CHECK(au_voice_start(&m, &d) != 0, "the grain's voice starts");
    au_mix_render(&m, out, total);
    u32 first = total, last = 0;
    f32 step = 0.0F, peak = 0.0F;
    for (u32 i = 0; i < total; i++) {
        const f32 v = fabsf(out[2 * i]);
        if (v > 1e-4F) first = i < first ? i : first, last = i;
        if (i) step = fmaxf(step, fabsf(out[2 * i] - out[2 * (i - 1)]));
        peak = fmaxf(peak, v);
    }
    const f64 ms = (last - first + 1) * 1000.0 / AU_RATE;
    CHECK(fabs(ms - 48.0) < 1.5, "through the mixer: it sounds %.2f ms (the grain's 48)", ms);
    CHECK(peak > 0.1F && step < peak * 0.12F, "no click: the largest step between output frames %.4f against a level of %.3f", step, peak);
    au_mix_render(&m, out, AU_RATE / 10);
    f32 after = 0.0F;
    for (u32 i = 0; i < AU_RATE / 10; i++) after = fmaxf(after, fabsf(out[2 * i]));
    CHECK(after == 0.0F, "then silence");
    // a WAV of it for the ear, when asked ($RH_WAVE_WAV)
    if (getenv("RH_WAVE_WAV")) {
        FILE *f = fopen(getenv("RH_WAVE_WAV"), "wb");
        if (f) {
            const u32 bytes = n * 2;
            const u32 hdr[] = { 0x46464952u, 36 + bytes, 0x45564157u, 0x20746d66u, 16, 1 | 1u << 16, rate, rate * 2, 2 | 16u << 16, 0x61746164u, bytes };
            fwrite(hdr, sizeof hdr, 1, f), fwrite(g, 2, n, f), fclose(f);
        }
    }
    free(out), free(g), free(p);
}

int main(void)
{
    band_split_tests();
    bands_tests();
    spec_tests();
    scrub_tests();
    grain_tests();
    grain_mixer_tests();
    printf(fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails ? 1 : 0;
}
