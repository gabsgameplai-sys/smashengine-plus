// rhythm_wave.c — see rhythm_wave.h.
#include "rhythm_wave.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

// --- bands -----------------------------------------------------------------------------------------------------------------------

// A 2nd-order Butterworth section (RBJ's cookbook, Q = 1/sqrt 2), direct form I.
typedef struct Biquad {
    f64 b0, b1, b2, a1, a2;
    f64 x1, x2, y1, y2;
} Biquad;

static void bq_init(Biquad *q, f64 hz, u32 rate, bool high)
{
    memset(q, 0, sizeof *q);
    const f64 w = 2.0 * M_PI * hz / rate, c = cos(w), al = sin(w) / (2.0 * M_SQRT1_2), a0 = 1.0 + al;
    if (high) q->b0 = (1.0 + c) / 2.0, q->b1 = -(1.0 + c), q->b2 = (1.0 + c) / 2.0;
    else q->b0 = (1.0 - c) / 2.0, q->b1 = 1.0 - c, q->b2 = (1.0 - c) / 2.0;
    q->b0 /= a0, q->b1 /= a0, q->b2 /= a0;
    q->a1 = -2.0 * c / a0, q->a2 = (1.0 - al) / a0;
}

static inline f64 bq(Biquad *q, f64 x)
{
    const f64 y = q->b0 * x + q->b1 * q->x1 + q->b2 * q->x2 - q->a1 * q->y1 - q->a2 * q->y2;
    q->x2 = q->x1, q->x1 = x, q->y2 = q->y1, q->y1 = y;
    return y;
}

// The three bands' filters: LR4 low pass (two sections), the mid's LR4 high pass then LR4 low pass, the high's LR4 high pass.
typedef struct Split {
    Biquad lo[2], mhp[2], mlp[2], hi[2];
} Split;

static void split_init(Split *s, u32 rate)
{
    for (int k = 0; k < 2; k++) {
        bq_init(&s->lo[k], RH_BAND_LO_HZ, rate, false);
        bq_init(&s->mhp[k], RH_BAND_LO_HZ, rate, true);
        bq_init(&s->mlp[k], RH_BAND_HI_HZ, rate, false);
        bq_init(&s->hi[k], RH_BAND_HI_HZ, rate, true);
    }
}

static inline void split_run(Split *s, f64 x, f64 out[RH_BANDS])
{
    out[0] = bq(&s->lo[1], bq(&s->lo[0], x));
    out[1] = bq(&s->mlp[1], bq(&s->mlp[0], bq(&s->mhp[1], bq(&s->mhp[0], x))));
    out[2] = bq(&s->hi[1], bq(&s->hi[0], x));
}

void rh_band_split(const f32 *x, u32 n, u32 rate, f32 *lo, f32 *mid, f32 *hi)
{
    Split s;
    split_init(&s, rate);
    for (u32 i = 0; i < n; i++) {
        f64 b[RH_BANDS];
        split_run(&s, x[i], b);
        lo[i] = (f32)b[0], mid[i] = (f32)b[1], hi[i] = (f32)b[2];
    }
}

static int cmp_f32(const void *a, const void *b)
{
    const f32 x = *(const f32 *)a, y = *(const f32 *)b;
    return x < y ? -1 : x > y;
}

bool rh_bands(const s16 *pcm, u32 frames, u32 channels, u32 rate, RhBands *out)
{
    memset(out, 0, sizeof *out);
    if (!pcm || !frames || !channels || !rate) return false;
    const s32 n = (s32)((u64)frames * 1000 / rate) + 1;
    for (int b = 0; b < RH_BANDS; b++)
        if (!(out->env[b] = calloc((size_t)n, sizeof(f32)))) return rh_bands_free(out), false;
    out->n = n;
    // the envelopes' release: a few periods of each band's lowest frequency (a held tone reads as a level, not a ripple)
    static const f64 kRelMs[RH_BANDS] = { 20.0, 5.0, 2.0 };
    f64 rel[RH_BANDS], env[RH_BANDS] = { 0 };
    for (int b = 0; b < RH_BANDS; b++) rel[b] = exp(-1000.0 / (kRelMs[b] * rate));
    Split s;
    split_init(&s, rate);
    for (u32 i = 0; i < frames; i++) {
        f64 x = 0.0;
        for (u32 c = 0; c < channels; c++) x += pcm[(size_t)i * channels + c];
        x /= 32768.0 * channels;
        f64 y[RH_BANDS];
        split_run(&s, x, y);
        const s32 k = (s32)((u64)i * 1000 / rate);   // (the sample's own ms: no drift at 44.1 kHz)
        for (int b = 0; b < RH_BANDS; b++) {
            const f64 a = fabs(y[b]);
            env[b] = a > env[b] ? a : env[b] * rel[b];
            if ((f32)env[b] > out->env[b][k]) out->env[b][k] = (f32)env[b];
        }
    }
    // each band's loud level: the 99th percentile of the ms where it sounds at all
    f32 *tmp = malloc((size_t)n * sizeof *tmp);
    if (!tmp) return rh_bands_free(out), false;
    for (int b = 0; b < RH_BANDS; b++) {
        s32 m = 0;
        for (s32 k = 0; k < n; k++)
            if (out->env[b][k] > 1e-4F) tmp[m++] = out->env[b][k];
        if (m) {
            qsort(tmp, (size_t)m, sizeof *tmp, cmp_f32);
            out->ref[b] = tmp[(size_t)((m - 1) * 0.99)];
        }
        if (out->ref[b] < 1e-3F) out->ref[b] = 1e-3F;
    }
    free(tmp);
    // the attacks: a band's level jumping RH_ATTACK_DB over its mean 5..15 ms before, loud enough to matter
    s32 cap = 256;
    out->att = malloc((size_t)cap * sizeof *out->att);
    if (!out->att) return rh_bands_free(out), false;
    for (int b = 0; b < RH_BANDS; b++) {
        const f32 *e = out->env[b];
        const f64 fl = out->ref[b] * 0.01, floor_lvl = out->ref[b] * 0.1;
        s32 last = -1000000;
        for (s32 k = 15; k < n; k++) {
            if (e[k] < floor_lvl || k - last < (s32)RH_ATTACK_GAP_MS) continue;
            f64 before = 0.0;
            for (s32 j = k - 15; j <= k - 5; j++) before += e[j];
            before /= 11.0;
            const f64 rise = 20.0 * log10((e[k] + fl) / (before + fl));
            if (rise < RH_ATTACK_DB) continue;
            if (out->natt == cap) {
                RhAttack *na = realloc(out->att, (size_t)(cap *= 2) * sizeof *na);
                if (!na) return rh_bands_free(out), false;
                out->att = na;
            }
            out->att[out->natt++] = (RhAttack){ (f32)k, (u8)b, (f32)rise };
            last = k;
        }
    }
    // in time order (the bands' lists merged)
    for (s32 i = 1; i < out->natt; i++) {
        const RhAttack a = out->att[i];
        s32 j = i - 1;
        while (j >= 0 && out->att[j].ms > a.ms) out->att[j + 1] = out->att[j], j--;
        out->att[j + 1] = a;
    }
    return true;
}

void rh_bands_free(RhBands *b)
{
    for (int k = 0; k < RH_BANDS; k++) free(b->env[k]);
    free(b->att);
    memset(b, 0, sizeof *b);
}

// --- the spectrogram -------------------------------------------------------------------------------------------------------------

bool rh_spec_alloc(u32 frames, u32 rate, RhSpec *out)
{
    memset(out, 0, sizeof *out);
    if (!frames || !rate) return false;
    out->rate = rate;
    out->hop = (u32)lround(rate * RH_SPEC_HOP_MS / 1000.0);
    if (!out->hop) out->hop = 1;
    out->hop_ms = out->hop * 1000.0 / rate;
    out->cols = (s32)(frames / out->hop) + 1;
    out->rows = RH_SPEC_ROWS;
    out->fmin = RH_SPEC_FMIN;
    out->fmax = fmin(RH_SPEC_FMAX, rate * 0.5 * 0.95);
    out->db = calloc((size_t)out->cols * out->rows, 1);
    return out->db != NULL;
}

void rh_spec_free(RhSpec *s)
{
    free(s->db);
    memset(s, 0, sizeof *s);
}

f64 rh_spec_row_hz(const RhSpec *s, s32 row) { return s->fmin * pow(s->fmax / s->fmin, (row + 0.5) / s->rows); }

s32 rh_spec_row_of(const RhSpec *s, f64 hz)
{
    if (hz <= s->fmin) return 0;
    const s32 r = (s32)floor(log(hz / s->fmin) / log(s->fmax / s->fmin) * s->rows);
    return r < 0 ? 0 : r >= s->rows ? s->rows - 1 : r;
}

// An in-place radix-2 complex FFT of n (a power of two) points; tw: n/2 twiddles e^(-2 pi i k / n).
static void fft(f32 *re, f32 *im, s32 n, const f32 *twr, const f32 *twi)
{
    for (s32 i = 1, j = 0; i < n; i++) {
        s32 bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) {
            f32 t = re[i];
            re[i] = re[j], re[j] = t;
            t = im[i], im[i] = im[j], im[j] = t;
        }
    }
    for (s32 len = 2; len <= n; len <<= 1) {
        const s32 half = len >> 1, step = n / len;
        for (s32 i = 0; i < n; i += len)
            for (s32 k = 0; k < half; k++) {
                const f32 wr = twr[k * step], wi = twi[k * step];
                f32 *ar = re + i + k, *ai = im + i + k, *br = re + i + k + half, *bi = im + i + k + half;
                const f32 xr = *br * wr - *bi * wi, xi = *br * wi + *bi * wr;
                *br = *ar - xr, *bi = *ai - xi;
                *ar += xr, *ai += xi;
            }
    }
}

// One window size's tables and buffers.
typedef struct Win {
    s32 n;
    f32 *w, *twr, *twi, *re, *im;
    f32 *pa, *pb;   // [n/2 + 1] the two columns' power (relative to a full-scale sine)
    f64 norm;       // 1 / (sum(w) / 2)^2
} Win;

static bool win_init(Win *w, s32 n)
{
    memset(w, 0, sizeof *w);
    w->n = n;
    w->w = malloc(sizeof(f32) * n), w->twr = malloc(sizeof(f32) * n / 2), w->twi = malloc(sizeof(f32) * n / 2);
    w->re = malloc(sizeof(f32) * n), w->im = malloc(sizeof(f32) * n);
    w->pa = malloc(sizeof(f32) * (n / 2 + 1)), w->pb = malloc(sizeof(f32) * (n / 2 + 1));
    if (!w->w || !w->twr || !w->twi || !w->re || !w->im || !w->pa || !w->pb) return false;
    f64 sum = 0.0;
    for (s32 i = 0; i < n; i++) sum += (w->w[i] = (f32)(0.5 - 0.5 * cos(2.0 * M_PI * (i + 0.5) / n)));
    for (s32 k = 0; k < n / 2; k++) w->twr[k] = (f32)cos(-2.0 * M_PI * k / n), w->twi[k] = (f32)sin(-2.0 * M_PI * k / n);
    w->norm = 1.0 / ((sum / 2.0) * (sum / 2.0));
    return true;
}

static void win_free(Win *w)
{
    free(w->w), free(w->twr), free(w->twi), free(w->re), free(w->im), free(w->pa), free(w->pb);
}

// The mono song's sample i (0 outside it).
static inline f32 mono(const s16 *pcm, u32 frames, u32 ch, s64 i)
{
    if (i < 0 || i >= (s64)frames) return 0.0F;
    s32 v = 0;
    for (u32 c = 0; c < ch; c++) v += pcm[(size_t)i * ch + c];
    return (f32)v / (32768.0F * (f32)ch);
}

// Two columns' spectra at once (one real window in re, the other in im; split apart by symmetry): centre frames ca, cb.
static void win_pair(Win *w, const s16 *pcm, u32 frames, u32 ch, s64 ca, s64 cb, bool two)
{
    const s32 n = w->n, h = n / 2;
    for (s32 i = 0; i < n; i++) {
        w->re[i] = mono(pcm, frames, ch, ca - h + i) * w->w[i];
        w->im[i] = two ? mono(pcm, frames, ch, cb - h + i) * w->w[i] : 0.0F;
    }
    fft(w->re, w->im, n, w->twr, w->twi);
    for (s32 k = 0; k <= h; k++) {
        const s32 m = (n - k) & (n - 1);
        // A = (Z[k] + conj Z[n-k]) / 2, B = (Z[k] - conj Z[n-k]) / 2i
        const f32 ar = 0.5F * (w->re[k] + w->re[m]), ai = 0.5F * (w->im[k] - w->im[m]);
        const f32 br = 0.5F * (w->im[k] + w->im[m]), bi = -0.5F * (w->re[k] - w->re[m]);
        // (a real window's bins 1..n/2-1 hold half its power: the other half is the mirror; a sine of amplitude 1 peaks at 1)
        w->pa[k] = (f32)((ar * ar + ai * ai) * w->norm);
        w->pb[k] = (f32)((br * br + bi * bi) * w->norm);
    }
}

// A row's bins in one window: [k0, k1] (k0 > k1: none whole: interpolated at kf).
typedef struct RowBins {
    s32 k0, k1;
    f64 kf;
} RowBins;
typedef struct RowMap {
    RowBins b[2];    // the long window's, the short's
    f64 wl;          // the long window's weight (1 below the blend, 0 above; between, a crossfade on the log axis: no seam)
} RowMap;

#define BLEND 1.6   // the crossfade: RH_SPEC_SPLIT_HZ / BLEND .. x BLEND

static void row_maps(const RhSpec *s, RowMap *rm)
{
    const f64 ratio = s->fmax / s->fmin;
    for (s32 r = 0; r < s->rows; r++) {
        const f64 e0 = s->fmin * pow(ratio, (f64)r / s->rows), e1 = s->fmin * pow(ratio, (f64)(r + 1) / s->rows), fc = rh_spec_row_hz(s, r);
        const f64 t = log(fc / (RH_SPEC_SPLIT_HZ / BLEND)) / log(BLEND * BLEND);
        rm[r].wl = t <= 0.0 ? 1.0 : t >= 1.0 ? 0.0 : 1.0 - t;
        for (int w = 0; w < 2; w++) {
            const s32 n = w ? RH_SPEC_N_SHORT : RH_SPEC_N_LONG;
            RowBins *b = &rm[r].b[w];
            b->k0 = (s32)ceil(e0 * n / s->rate), b->k1 = (s32)floor(e1 * n / s->rate - 1e-9);
            if (b->k1 > n / 2) b->k1 = n / 2;
            b->kf = fc * n / s->rate;
        }
    }
}

static inline u8 code_of(f64 p)
{
    const f64 db = 10.0 * log10(p + 1e-20);
    const f64 c = (db - RH_SPEC_DB_MIN) * 2.0 + 0.5;
    return c <= 0.0 ? 0 : c >= 255.0 ? 255 : (u8)c;
}

// A row's power in one window's spectrum p (n/2 + 1 bins): its strongest bin, or the two either side of its centre interpolated.
static inline f64 row_power(const RowBins *b, const f32 *p, s32 half)
{
    f64 v = 0.0;
    if (b->k0 <= b->k1)
        for (s32 k = b->k0; k <= b->k1; k++) v = p[k] > v ? p[k] : v;
    else {
        s32 k = (s32)floor(b->kf);
        if (k >= half) k = half - 1;
        const f64 t = b->kf - k;
        v = p[k] * (1.0 - t) + p[k + 1] * t;
    }
    return v;
}

static void column_out(const RhSpec *s, const RowMap *rm, const f32 *pl, const f32 *ps, u8 *dst)
{
    for (s32 r = 0; r < s->rows; r++) {
        const f64 wl = rm[r].wl;
        f64 v = 0.0;
        if (wl > 0.0) v += wl * row_power(&rm[r].b[0], pl, RH_SPEC_N_LONG / 2);
        if (wl < 1.0) v += (1.0 - wl) * row_power(&rm[r].b[1], ps, RH_SPEC_N_SHORT / 2);
        dst[r] = code_of(v);
    }
}

bool rh_spec_columns(RhSpec *s, const s16 *pcm, u32 frames, u32 channels, s32 c0, s32 c1, bool (*tick)(void *user, s32 done), void *user)
{
    if (!s->db || !pcm || !channels) return false;
    if (c0 < 0) c0 = 0;
    if (c1 > s->cols) c1 = s->cols;
    Win wl, ws;
    RowMap *rm = malloc(sizeof *rm * (size_t)s->rows);
    bool ok = rm && win_init(&wl, RH_SPEC_N_LONG) && win_init(&ws, RH_SPEC_N_SHORT);
    if (ok) row_maps(s, rm);
    s32 done = 0;
    for (s32 c = c0 & ~1; ok && c < c1; c += 2) {   // (in pairs from an even column, whatever the range: any split gives the same bytes)
        const s64 ca = (s64)c * s->hop, cb = (s64)(c + 1) * s->hop;
        win_pair(&wl, pcm, frames, channels, ca, cb, true);
        win_pair(&ws, pcm, frames, channels, ca, cb, true);
        const s32 was = done;
        if (c >= c0) column_out(s, rm, wl.pa, ws.pa, s->db + (size_t)c * s->rows), done++;
        if (c + 1 < c1) column_out(s, rm, wl.pb, ws.pb, s->db + (size_t)(c + 1) * s->rows), done++;
        if (tick && done / 256 != was / 256 && !tick(user, done)) ok = false;
    }
    if (tick && ok) tick(user, done);
    win_free(&wl), win_free(&ws), free(rm);
    return ok;
}

f64 rh_spec_top_db(const RhSpec *s)
{
    u64 hist[256] = { 0 }, total = (u64)s->cols * s->rows;
    for (u64 i = 0; i < total; i++) hist[s->db[i]]++;
    u64 above = 0;
    s32 c = 255;
    for (; c > 0; c--)
        if ((above += hist[c]) * 1000 >= total) break;
    const f64 db = rh_spec_db((u8)c);
    return db < -60.0 ? -60.0 : db;
}

u32 rh_spec_colour(f32 t)
{
    static const u8 kMap[9][3] = { { 0, 0, 4 },       { 31, 12, 72 },   { 85, 15, 109 },  { 136, 34, 106 }, { 186, 54, 85 },
                                   { 227, 89, 51 },   { 249, 140, 10 }, { 249, 201, 50 }, { 252, 255, 164 } };
    if (!(t > 0.0F)) t = 0.0F;
    if (t > 1.0F) t = 1.0F;
    const f32 x = t * 8.0F;
    s32 i = (s32)x;
    if (i > 7) i = 7;
    const f32 f = x - (f32)i;
    u32 rgb[3];
    for (int k = 0; k < 3; k++) rgb[k] = (u32)(kMap[i][k] + (kMap[i + 1][k] - kMap[i][k]) * f + 0.5F);
    return rgb[0] | rgb[1] << 8 | rgb[2] << 16 | 0xFFu << 24;
}

// --- scrubbing -------------------------------------------------------------------------------------------------------------------

static const f64 kSteps[] = { 1.0, 2.0, 5.0, 10.0, RH_SCRUB_TICK_MS, 50.0, 100.0, 250.0, 500.0, 1000.0 };
static const char *const kStepNames[] = { "1 ms", "2 ms", "5 ms", "10 ms", "1 tick", "50 ms", "100 ms", "250 ms", "500 ms", "1 s" };
#define NSTEPS ((int)(sizeof kSteps / sizeof kSteps[0]))

f64 rh_scrub_step(f64 px_per_ms, f64 min_px)
{
    for (int i = 0; i < NSTEPS; i++)
        if (kSteps[i] * px_per_ms >= min_px) return kSteps[i];
    return kSteps[NSTEPS - 1];
}

f64 rh_scrub_snap(f64 ms, f64 step) { return step > 0.0 ? floor(ms / step + 0.5) * step : ms; }

const char *rh_scrub_step_name(f64 step)
{
    if (step <= 0.0) return "free";
    for (int i = 0; i < NSTEPS; i++)
        if (fabs(step - kSteps[i]) < 1e-9) return kStepNames[i];
    return "?";
}

u32 rh_grain(const s16 *pcm, u32 frames, u32 channels, u32 rate, f64 at_ms, f64 len_ms, f64 fade_in_ms, f64 fade_out_ms, s16 **out,
             u32 *out_channels)
{
    *out = NULL, *out_channels = 0;
    if (!pcm || !channels || !rate || len_ms <= 0.0) return 0;
    const u32 och = channels <= 2 ? channels : 1;
    const s64 start = llround((at_ms - fade_in_ms) * rate / 1000.0);
    const u32 n = (u32)llround((len_ms + fade_in_ms) * rate / 1000.0);
    const u32 nin = (u32)llround(fade_in_ms * rate / 1000.0), nout = (u32)llround(fade_out_ms * rate / 1000.0);
    s16 *g = calloc((size_t)n * och, sizeof *g);
    if (!g || !n) return free(g), 0;
    for (u32 i = 0; i < n; i++) {
        const s64 src = start + i;
        if (src < 0 || src >= (s64)frames) continue;
        f64 gain = 1.0;
        if (i < nin) gain *= 0.5 - 0.5 * cos(M_PI * (i + 0.5) / nin);
        if (n - i <= nout) gain *= 0.5 - 0.5 * cos(M_PI * (n - i - 0.5) / nout);
        const s16 *f = pcm + (size_t)src * channels;
        if (och == channels)
            for (u32 c = 0; c < och; c++) g[(size_t)i * och + c] = (s16)lround(f[c] * gain);
        else {
            s32 v = 0;
            for (u32 c = 0; c < channels; c++) v += f[c];
            g[i] = (s16)lround((f64)v / channels * gain);
        }
    }
    *out = g, *out_channels = och;
    return n;
}
