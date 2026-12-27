// au_vadpcm.h — the N64's VADPCM codec (decode only): SSB64's sound banks (research/survey/audio.md
// §1). Other N64 games would share it.
//
// Format: frames of 9 bytes, a header byte (scale exponent << 4 | predictor index) then 16 4-bit
// residuals, high nibble first; each frame decodes to 16 samples in two halves of 8. With the
// predictor's book rows b[0..order-1][0..7] (order is 2 in every bank we read), the history h (the
// last `order` samples before the half, oldest first) and the half's scaled residuals r:
//   s[j] = clamp16((r[j] << 11 + sum_k h[k] * b[k][j] + sum_{m<j} r[m] * b[order-1][j-1-m]) >> 11)
// where a residual is (nibble << 12) >> (12 - scale) (scale >= 12: no shift, as the RSP does it).
// ref: mupen64plus-rsp-hle alist.c alist_adpcm / adpcm_compute_residuals (the RSP's decoder), the
// decomp's tools/audio_codec.py (the same formula).
#pragma once
#include "sm_types.h"

#define AU_VADPCM_FRAME_BYTES 9
#define AU_VADPCM_FRAME_SAMPLES 16
#define AU_VADPCM_MAX_ORDER 8
#define AU_VADPCM_MAX_PRED 16

typedef struct AuVadpcmBook {
    s32 order, npred;
    s16 book[AU_VADPCM_MAX_PRED * AU_VADPCM_MAX_ORDER * 8];   // [pred][order][8], as the .ctl stores it
} AuVadpcmBook;

// Read an ALADPCMBook (big-endian: s32 order, s32 npredictors, s16 book[...]) of at most `size`
// bytes. False if it is malformed or larger than we hold.
bool au_vadpcm_book_read(AuVadpcmBook *b, const u8 *p, u32 size);
// Decode the whole frames of `data` (`size` bytes) into out, at most `max` samples; `hist` is the
// decoder's state (the last AU_VADPCM_MAX_ORDER samples, the newest last; zero it to start a wave)
// and carries on. Returns the samples written (a multiple of 16 unless `max` cut it).
u32 au_vadpcm_decode(const AuVadpcmBook *b, const u8 *data, u32 size, s16 hist[AU_VADPCM_MAX_ORDER], s16 *out, u32 max);
