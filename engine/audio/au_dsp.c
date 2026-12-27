// au_dsp.c — DSP ADPCM decoding (see au_dsp.h).
#include "au_dsp.h"

u32 au_dsp_sample_index(u32 nib) { return (nib / 16) * 14 + (nib % 16 >= 2 ? nib % 16 - 2 : 0); }

u32 au_dsp_samples_between(u32 start_nib, u32 end_nib)
{
    if (end_nib < start_nib) return 0;
    u32 a = au_dsp_sample_index(start_nib), b = au_dsp_sample_index(end_nib);
    return b - a + 1;
}

static s16 clamp16(s32 v) { return (s16)(v < -32768 ? -32768 : v > 32767 ? 32767 : v); }

static inline s16 step(AuDspState *st, s32 nib)
{
    s32 scale = 1 << (st->ps & 0xF);
    s32 ci = (st->ps >> 4) & 7;
    s32 c0 = st->coef[2 * ci], c1 = st->coef[2 * ci + 1];
    if (nib >= 8) nib -= 16;
    s32 s = nib * scale * 2048 + c0 * st->hist1 + c1 * st->hist2 + 1024;
    s16 out = clamp16(s >> 11);
    st->hist2 = st->hist1;
    st->hist1 = out;
    return out;
}

u32 au_dsp_decode(const u8 *data, u32 size, u32 start_nib, u32 end_nib, AuDspState *st, s16 *out, u32 max)
{
    u32 n = 0;
    for (u32 a = start_nib; a <= end_nib && n < max; a++) {
        if (a % 16 == 0) {   // a frame header: the next frame's predictor and scale
            if (a / 2 >= size) break;
            st->ps = data[a / 2];
            a++;             // the header is two nibbles
            continue;
        }
        if (a / 2 >= size) break;
        u8 b = data[a / 2];
        out[n++] = step(st, (a & 1) ? (b & 0xF) : (b >> 4));
    }
    return n;
}

u32 au_dsp_decode_frames(const u8 *data, u32 size, u32 nsamples, AuDspState *st, s16 *out)
{
    u32 n = 0;
    for (u32 f = 0; n < nsamples; f++) {
        if (8 * f >= size) break;
        st->ps = data[8 * f];
        for (u32 k = 0; k < 14 && n < nsamples; k++) {
            u32 byte = 8 * f + 1 + k / 2;
            if (byte >= size) return n;
            u8 b = data[byte];
            out[n++] = step(st, (k & 1) ? (b & 0xF) : (b >> 4));
        }
    }
    return n;
}
