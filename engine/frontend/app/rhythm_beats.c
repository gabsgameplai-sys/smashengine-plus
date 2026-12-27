// rhythm_beats.c — see rhythm_beats.h.
#include "rhythm_beats.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define BANDS 3

bool rh_onsets(const s16 *pcm, u32 frames, u32 channels, u32 rate, RhOnsets *out)
{
    memset(out, 0, sizeof *out);
    if (!pcm || !frames || !channels || !rate) return false;
    const u32 hop = (u32)lround(rate * RH_ONSET_HOP_MS / 1000.0);
    const s32 n = (s32)(frames / hop);
    if (n < 4) return false;
    f64 *e = calloc((size_t)n * BANDS, sizeof *e);
    f32 *env = calloc((size_t)n, sizeof *env);
    if (!e || !env) return free(e), free(env), false;
    // three bands by one-pole splits; each band's energy a hop
    const f64 a1 = 1.0 - exp(-2.0 * M_PI * 150.0 / rate), a2 = 1.0 - exp(-2.0 * M_PI * 2000.0 / rate);
    f64 lp1 = 0.0, lp2 = 0.0, mean[BANDS] = { 0 };
    for (u32 i = 0; i < (u32)n * hop; i++) {
        f64 x = 0.0;
        for (u32 c = 0; c < channels; c++) x += pcm[(size_t)i * channels + c];
        x /= 32768.0 * channels;
        lp1 += a1 * (x - lp1), lp2 += a2 * (x - lp2);
        const f64 b[BANDS] = { lp1, lp2 - lp1, x - lp2 };
        f64 *ei = e + (size_t)(i / hop) * BANDS;
        for (s32 k = 0; k < BANDS; k++) ei[k] += b[k] * b[k];
    }
    for (s32 i = 0; i < n; i++)
        for (s32 k = 0; k < BANDS; k++) mean[k] += e[(size_t)i * BANDS + k] / n;
    // each band's rise in log energy (a floor well under its mean: silence isn't noise), summed
    f64 *raw = calloc((size_t)n, sizeof *raw);
    if (!raw) return free(e), free(env), false;
    for (s32 i = 1; i < n; i++)
        for (s32 k = 0; k < BANDS; k++) {
            const f64 fl = mean[k] * 1e-3 + 1e-12;
            const f64 d = log(e[(size_t)i * BANDS + k] + fl) - log(e[(size_t)(i - 1) * BANDS + k] + fl);
            if (d > 0.0) raw[i] += d;
        }
    // less its moving average (0.25 s), clipped, scaled to unit deviation
    const s32 w = (s32)(125.0 / RH_ONSET_HOP_MS);
    f64 run = 0.0, sq = 0.0;
    s32 cnt = 0;
    for (s32 i = -w; i < n; i++) {
        if (i + w < n) run += raw[i + w], cnt++;
        if (i - w - 1 >= 0) run -= raw[i - w - 1], cnt--;
        if (i < 0) continue;
        const f64 v = raw[i] - run / cnt;
        env[i] = (f32)(v > 0.0 ? v : 0.0);
        sq += (f64)env[i] * env[i];
    }
    const f64 sd = sqrt(sq / n);
    if (sd > 0.0)
        for (s32 i = 0; i < n; i++) env[i] = (f32)(env[i] / sd);
    free(raw);
    free(e);
    out->env = env, out->n = n, out->hop_ms = hop * 1000.0 / rate;
    return true;
}

void rh_onsets_free(RhOnsets *o)
{
    free(o->env);
    memset(o, 0, sizeof *o);
}

static f64 autoc(const RhOnsets *o, s32 lag)
{
    f64 s = 0.0;
    for (s32 i = 0; i + lag < o->n; i++) s += (f64)o->env[i] * o->env[i + lag];
    return s / (o->n - lag);
}

f64 rh_tempo_period(const RhOnsets *o)
{
    const s32 lo = (s32)ceil(60000.0 / 200.0 / o->hop_ms), hi = (s32)floor(60000.0 / 60.0 / o->hop_ms);
    if (hi + 2 >= o->n) return 0.0;
    s32 best = -1;
    f64 bw = 0.0;
    for (s32 l = lo; l <= hi; l++) {
        const f64 oct = log2(l * o->hop_ms / 500.0) / 1.4;   // (around 120 BPM)
        const f64 v = autoc(o, l) * exp(-0.5 * oct * oct);
        if (v > bw) bw = v, best = l;
    }
    if (best < 0) return 0.0;
    const f64 a = autoc(o, best - 1), b = autoc(o, best), c = autoc(o, best + 1), den = a - 2.0 * b + c;
    const f64 frac = den < 0.0 ? 0.5 * (a - c) / den : 0.0;
    return (best + (frac > -0.5 && frac < 0.5 ? frac : 0.0)) * o->hop_ms;
}

f64 rh_onset_peak(const RhOnsets *o, f64 ms, f64 radius, f32 *strength)
{
    s32 a = (s32)floor((ms - radius) / o->hop_ms), b = (s32)ceil((ms + radius) / o->hop_ms);
    if (a < 1) a = 1;
    if (b > o->n - 2) b = o->n - 2;
    s32 best = -1;
    for (s32 i = a; i <= b; i++)
        if (best < 0 || o->env[i] > o->env[best]) best = i;
    if (strength) *strength = best >= 0 ? o->env[best] : 0.0F;
    if (best < 0 || o->env[best] <= 0.0F) return ms;
    const f64 l = o->env[best - 1], m = o->env[best], r = o->env[best + 1], den = l - 2.0 * m + r;
    const f64 frac = den < 0.0 ? 0.5 * (l - r) / den : 0.0;
    return (best + (frac > -0.5 && frac < 0.5 ? frac : 0.0)) * o->hop_ms;
}

s32 rh_track_beats(const RhOnsets *o, f64 period_ms, f64 *out_ms, s32 max)
{
    if (period_ms <= 0.0 || max <= 0) return 0;
    const f64 P = period_ms / o->hop_ms;
    const s32 dlo = (s32)lround(P * 0.5), dhi = (s32)lround(P * 2.0), n = o->n;
    if (dlo < 1 || n <= dhi) return 0;
    f64 *score = malloc(sizeof(f64) * (size_t)n), *pen = malloc(sizeof(f64) * (size_t)(dhi + 1)), *env = malloc(sizeof(f64) * (size_t)n);
    s32 *back = malloc(sizeof(s32) * (size_t)n);
    if (!score || !back || !pen || !env) return free(score), free(back), free(pen), free(env), 0;
    for (s32 i = 0; i < n; i++) {   // the envelope smoothed over a few hops: a beat sits on a cluster of attacks, not one stray spike
        f64 v = 0.0, w = 0.0;
        static const f64 k[5] = { 1.0, 2.0, 4.0, 2.0, 1.0 };
        for (s32 j = -2; j <= 2; j++)
            if (i + j >= 0 && i + j < n) v += k[j + 2] * o->env[i + j], w += k[j + 2];
        env[i] = v / w;
    }
    const f64 alpha = 3000.0;   // (how hard an interval off the period is paid for: a song's tempo drifts slowly, beats don't jitter)
    for (s32 d = dlo; d <= dhi; d++) {
        const f64 l = log(d / P);
        pen[d] = alpha * l * l;
    }
    for (s32 i = 0; i < n; i++) {
        f64 bs = -1e300;
        s32 bt = -1;
        for (s32 d = dlo; d <= dhi && i - d >= 0; d++) {
            const f64 v = score[i - d] - pen[d];
            if (v > bs) bs = v, bt = i - d;
        }
        score[i] = env[i] + (bt >= 0 && bs > 0.0 ? bs : 0.0);
        back[i] = bt >= 0 && bs > 0.0 ? bt : -1;
    }
    // the last beat: the best score within the final period; then back
    s32 at = n - 1;
    for (s32 i = n - 1; i >= n - (s32)lround(P) && i >= 0; i--)
        if (score[i] > score[at]) at = i;
    s32 cnt = 0;
    for (s32 i = at; i >= 0; i = back[i]) cnt++;
    s32 k = cnt < max ? cnt : max, w = cnt;
    for (s32 i = at; i >= 0; i = back[i]) {
        w--;
        if (w < k) out_ms[w] = rh_onset_peak(o, i * o->hop_ms, o->hop_ms, NULL);   // (to the attack's peak, between hops)
    }
    free(score), free(back), free(pen), free(env);
    return k;
}

