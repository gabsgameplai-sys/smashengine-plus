// au_lufs.h — integrated loudness after ITU-R BS.1770-4 (the K-weighting filter, 400 ms blocks with 75 % overlap, the
// absolute gate at -70 LUFS and the relative one 10 LU under the gated mean), for presentation code that levels short
// sounds against each other (the character select's fighter sounds and narrator calls: uisound/vicnorm.h).
// au_clip_loudness is the same measure without the K-weighting (themes and music keep using it).
//
// A sound shorter than one block is measured as one block of its own length (a 0.2 s shout counts as what it is, not
// diluted by padding). Presentation code: libm is fine, nothing synced reads it.
#pragma once
#include "sm_types.h"

#define AU_LUFS_SILENT (-100.0F)   // what a silent (fully gated) signal measures

// Interleaved f32 (1 or 2 channels, full scale 1.0) at `rate`: the integrated loudness in LUFS (AU_LUFS_SILENT for
// silence) and, if `peak` isn't NULL, the largest |sample|.
f32 au_lufs_f32(const f32 *pcm, u32 frames, u32 channels, u32 rate, f32 *peak);
