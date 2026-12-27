// au_wav.h — write 16-bit PCM WAV files (tests and tools: an offline render to inspect).
#pragma once
#include "sm_types.h"

// Interleaved float frames in [-1, 1] -> a 16-bit WAV. False on an I/O error.
bool au_wav_write_f32(const char *path, const f32 *frames, u32 nframes, u32 channels, u32 rate);
bool au_wav_write_s16(const char *path, const s16 *frames, u32 nframes, u32 channels, u32 rate);
