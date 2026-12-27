// rhythm_beats.h — a song's beats found from its audio, for the rhythm studio (rhstudio.h): the taps snap to them and the timeline shows
// how the tapped beats sit on the song's attacks. Pure, no SDL. Presentation tooling: nothing here reaches the sim.
//
//   onsets   the song's attack strength every RH_ONSET_HOP_MS: three bands (one-pole splits at 150 Hz and 2 kHz), each band's rise in log
//            energy, summed, less its moving average over 0.25 s, scaled to unit deviation (0 = no attack).
//   tempo    the beat period: the onset envelope's autocorrelation over 60..200 BPM, weighted toward 120 BPM (a log-Gaussian, as Ellis 2007
//            "Beat Tracking by Dynamic Programming"), refined to a fraction of a hop.
//   track    the beats: dynamic programming over the envelope smoothed over ±5 ms (each beat's score = its onset + the best earlier beat's
//            less a stiff penalty for an interval away from the period), backtracked from the best end: one beat a period, sitting on the
//            attacks, a slow tempo drift followed but not a stray off-beat attack.
// The rhythm studio judges a tapped beat by its LOCAL consensus (rh_local_offset): the attacks averaged over the beats around it peak where
// the beat really is; a single nearest attack in dense music is as often a hi-hat next to it.
#pragma once
#include "sm_types.h"

#define RH_ONSET_HOP_MS 2.5

typedef struct RhOnsets {
    f32 *env;     // [n] onset strength (heap)
    s32 n;
    f64 hop_ms;
} RhOnsets;

// Interleaved s16 PCM (any channel count and rate). False: out of memory or no audio.
bool rh_onsets(const s16 *pcm, u32 frames, u32 channels, u32 rate, RhOnsets *out);
void rh_onsets_free(RhOnsets *o);
// The beat period in ms (60..200 BPM); 0 when the song has no attacks to go on.
f64 rh_tempo_period(const RhOnsets *o);
// The beats (ms), in order, at most max; returns the count.
s32 rh_track_beats(const RhOnsets *o, f64 period_ms, f64 *out_ms, s32 max);
// The strongest onset within ±radius ms of a time: its time (interpolated between hops), its strength in *strength. No onset above 0: ms.
f64 rh_onset_peak(const RhOnsets *o, f64 ms, f64 radius, f32 *strength);
