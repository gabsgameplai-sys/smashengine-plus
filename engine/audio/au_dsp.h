// au_dsp.h — the GameCube / Wii DSP ADPCM codec (decode only). Melee's .ssm banks and .hps
// streams, Brawl's RWSD/BRSTM and the Namco IDSP of Smash 4 and Ultimate all use it
// (research/survey/audio.md §1).
//
// Format: frames of 8 bytes, a header byte (predictor index << 4 | scale exponent) then 14 4-bit
// samples, high nibble first. Positions are nibble addresses as the hardware counts them (frame f
// starts at nibble 16 f; its samples are nibbles 16 f + 2 .. 16 f + 15). Each sample is
//   s = clamp16(((nibble << scale) << 11 + c0 * h1 + c1 * h2 + 1024) >> 11)
// with (c0, c1) = coef[2 * predictor], and h1, h2 the last two outputs.
// ref: the DSP's own ADPCM decoder as Dolphin's DSPHLE implements it (UCodes/AXVoice.h
// AcceleratorGetSample), and vgmstream's ngc_dsp_decoder.c.
#pragma once
#include "sm_types.h"

typedef struct AuDspState {
    s16 coef[16];
    s16 hist1, hist2;
    u8 ps;                 // the current frame's header (predictor/scale)
} AuDspState;

// Samples between two nibble addresses (from `start` up to and including `end`).
u32 au_dsp_samples_between(u32 start_nib, u32 end_nib);
// A nibble address's sample index (frame * 14 + the nibble's place after the header).
u32 au_dsp_sample_index(u32 nib);
// Decode the nibbles [start_nib, end_nib] of `data` (`size` bytes) into out (at most `max`
// samples). `st` holds the coefficients, the history and, when start_nib isn't at a frame header,
// the header in force (AXPBADPCM.pred_scale). Returns the samples written; st carries on.
u32 au_dsp_decode(const u8 *data, u32 size, u32 start_nib, u32 end_nib, AuDspState *st, s16 *out, u32 max);
// Decode `nsamples` samples of whole frames from the start of `data` (a stream block's channel).
u32 au_dsp_decode_frames(const u8 *data, u32 size, u32 nsamples, AuDspState *st, s16 *out);
