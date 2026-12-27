// au_lufs.c — see au_lufs.h.
#include "au_lufs.h"

#include <math.h>
#include <stdlib.h>

// The K-weighting's two biquads at `rate` (BS.1770-4's 48 kHz pre-filter and RLB high-pass, redesigned for any rate by
// the bilinear transform of their analogue prototypes, as libebur128 does).
typedef struct Biquad {
    f64 b0, b1, b2, a1, a2;
} Biquad;

static void k_weighting(u32 rate, Biquad *shelf, Biquad *hp)
{
    const f64 pi = 3.14159265358979323846;
    f64 f0 = 1681.974450955533, g = 3.999843853973347, q = 0.7071752369554196;
    f64 k = tan(pi * f0 / (f64)rate);
    f64 vh = pow(10.0, g / 20.0), vb = pow(vh, 0.4996667741545416);
    f64 a0 = 1.0 + k / q + k * k;
    *shelf = (Biquad){ (vh + vb * k / q + k * k) / a0, 2.0 * (k * k - vh) / a0, (vh - vb * k / q + k * k) / a0,
                       2.0 * (k * k - 1.0) / a0, (1.0 - k / q + k * k) / a0 };
    f0 = 38.13547087602444, q = 0.5003270373238773;
    k = tan(pi * f0 / (f64)rate);
    a0 = 1.0 + k / q + k * k;
    *hp = (Biquad){ 1.0, -2.0, 1.0, 2.0 * (k * k - 1.0) / a0, (1.0 - k / q + k * k) / a0 };
}

f32 au_lufs_f32(const f32 *pcm, u32 frames, u32 channels, u32 rate, f32 *peak)
{
    f32 pk = 0.0F;
    if (channels < 1 || channels > 2) channels = channels ? 2 : 1;
    for (size_t i = 0; pcm && i < (size_t)frames * channels; i++) {
        f32 v = fabsf(pcm[i]);
        if (v > pk) pk = v;
    }
    if (peak) *peak = pk;
    if (!pcm || !frames || rate < 1000) return AU_LUFS_SILENT;
    // the K-weighted signal's square, per frame, summed over the channels (weights 1: left and right)
    f64 *sq = malloc(sizeof(f64) * frames);
    if (!sq) return AU_LUFS_SILENT;
    Biquad s, h;
    k_weighting(rate, &s, &h);
    for (u32 i = 0; i < frames; i++) sq[i] = 0.0;
    for (u32 c = 0; c < channels; c++) {
        f64 s1 = 0, s2 = 0, h1 = 0, h2 = 0;   // (direct form II transposed states)
        for (u32 i = 0; i < frames; i++) {
            f64 x = (f64)pcm[(size_t)i * channels + c];
            f64 y = s.b0 * x + s1;
            s1 = s.b1 * x - s.a1 * y + s2;
            s2 = s.b2 * x - s.a2 * y;
            f64 z = h.b0 * y + h1;
            h1 = h.b1 * y - h.a1 * z + h2;
            h2 = h.b2 * y - h.a2 * z;
            sq[i] += z * z;
        }
    }
    // (a mono signal counts once: what the mixer's equal-power centre pan sums to over two speakers)
    u32 block = rate * 4 / 10, hop = block / 4;
    if (frames < block) block = frames, hop = frames;
    u32 nb = (frames - block) / hop + 1;
    f64 *ms = malloc(sizeof(f64) * nb);
    if (!ms) {
        free(sq);
        return AU_LUFS_SILENT;
    }
    f64 run = 0.0;   // (a running sum over the block's window)
    for (u32 i = 0; i < block; i++) run += sq[i];
    for (u32 b = 0; b < nb; b++) {
        if (b) {
            for (u32 i = 0; i < hop; i++) run += sq[(size_t)(b - 1) * hop + block + i] - sq[(size_t)(b - 1) * hop + i];
            if (run < 0.0) run = 0.0;
        }
        ms[b] = run / (f64)block;
    }
    free(sq);
    const f64 abs_gate = pow(10.0, (-70.0 + 0.691) / 10.0);
    f64 sum = 0.0;
    u32 cnt = 0;
    for (u32 b = 0; b < nb; b++)
        if (ms[b] > abs_gate) sum += ms[b], cnt++;
    if (!cnt) {
        free(ms);
        return AU_LUFS_SILENT;
    }
    const f64 rel_gate = sum / cnt * pow(10.0, -10.0 / 10.0);
    sum = 0.0, cnt = 0;
    for (u32 b = 0; b < nb; b++)
        if (ms[b] > abs_gate && ms[b] > rel_gate) sum += ms[b], cnt++;
    free(ms);
    if (!cnt || sum <= 0.0) return AU_LUFS_SILENT;
    return (f32)(-0.691 + 10.0 * log10(sum / cnt));
}
