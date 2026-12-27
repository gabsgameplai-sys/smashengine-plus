// rhythm_wave.h — the rhythm studio's waveform views and scrubbing (rhstudio.h; FRONTEND.md "The rhythm studio": "Waveform views and
// scrubbing"). Pure, no SDL. Presentation tooling: nothing here reaches the sim (libm is fine).
//
//   bands        the song split into LOW / MID / HIGH (Linkwitz-Riley crossovers, 4th order, at RH_BAND_LO_HZ and RH_BAND_HI_HZ: two
//                cascaded 2nd-order Butterworth sections a side), each band's peak envelope (instant attack, a release a few periods of
//                its lowest frequency long) kept a millisecond each (index k: song ms [k, k+1), by sample time, at any rate). A kick
//                lands in LOW, a snare's body in MID, hats and a click's crack in HIGH.
//   attacks      per band, the ms where its envelope jumps RH_ATTACK_DB over its level 5..15 ms earlier (and is above a floor relative
//                to the band's loud level), at most one every RH_ATTACK_GAP_MS.
//   spectrogram  a short-time spectrum every RH_SPEC_HOP_MS (column c is centred on song ms c x hop), two Hann windows (RH_SPEC_N_LONG
//                below RH_SPEC_SPLIT_HZ, where pitch needs the resolution; RH_SPEC_N_SHORT above, where attacks need the time;
//                crossfaded over a factor of 1.6 either side of the split, so there's no seam), RH_SPEC_ROWS rows on a log-frequency axis from RH_SPEC_FMIN to RH_SPEC_FMAX (row 0 the lowest), each row its band's
//                strongest bin (or the bins either side of its centre, interpolated). Levels in dB against a full-scale sine, as
//                u8 codes of 0.5 dB from RH_SPEC_DB_MIN (0: at or under it). Columns may be computed in ranges (worker threads).
//   scrub        the playhead's snap step for a zoom (a step a few pixels wide), and the GRAIN a scrub plays: the song's samples at
//                the playhead with raised-cosine fades.
#pragma once
#include "sm_types.h"

#ifdef __cplusplus
extern "C" {
#endif

// --- bands -----------------------------------------------------------------------------------------------------------------------

#define RH_BAND_LO_HZ 200.0
#define RH_BAND_HI_HZ 2500.0
#define RH_BANDS 3   // 0 low, 1 mid, 2 high
#define RH_ATTACK_DB 9.0
#define RH_ATTACK_GAP_MS 40.0

typedef struct RhAttack {
    f32 ms;        // song ms (the envelope's jump, to the millisecond)
    u8 band;       // 0 low, 1 mid, 2 high
    f32 rise_db;   // how far it jumped
} RhAttack;

typedef struct RhBands {
    f32 *env[RH_BANDS];   // [n] each band's peak envelope a ms (full scale 1.0; heap)
    s32 n;                // ms
    f32 ref[RH_BANDS];    // each band's loud level (its envelope's 99th percentile over the ms where it sounds): the view's scale
    RhAttack *att;        // the attacks, in time order (heap)
    s32 natt;
} RhBands;

// Interleaved s16 PCM (any channel count and rate). False: out of memory or no audio.
bool rh_bands(const s16 *pcm, u32 frames, u32 channels, u32 rate, RhBands *out);
void rh_bands_free(RhBands *b);
// The bands' filters alone (for tests): one channel of f32 samples into lo / mid / hi (each n), state from silence.
void rh_band_split(const f32 *x, u32 n, u32 rate, f32 *lo, f32 *mid, f32 *hi);

// --- the spectrogram -------------------------------------------------------------------------------------------------------------

#define RH_SPEC_HOP_MS 2.5
#define RH_SPEC_N_LONG 2048
#define RH_SPEC_N_SHORT 512
#define RH_SPEC_SPLIT_HZ 500.0
#define RH_SPEC_ROWS 128
#define RH_SPEC_FMIN 30.0
#define RH_SPEC_FMAX 16000.0
#define RH_SPEC_DB_MIN (-120.0)   // code 0; a code is 0.5 dB: 255 is +7.5 dB

typedef struct RhSpec {
    u8 *db;          // [cols * rows], column-major: column c's rows at db + c * rows, row 0 the lowest frequency (heap)
    s32 cols, rows;
    f64 hop_ms;      // column c is centred on song ms c * hop_ms
    f64 fmin, fmax;  // the rows' range (fmax: at most the song's Nyquist)
    u32 rate, hop;   // the song's rate, the hop in frames
} RhSpec;

// The spectrogram's shape for a song (cols, rows, the frequency axis), its buffer allocated and zeroed. False: out of memory or no audio.
bool rh_spec_alloc(u32 frames, u32 rate, RhSpec *out);
void rh_spec_free(RhSpec *s);
// Columns [c0, c1) computed from the song (mixed to mono). Calls tick(user, done) every 256 columns (done: columns finished in this call);
// a false return stops early (false). Ranges may run on separate threads at once (each writes only its columns).
bool rh_spec_columns(RhSpec *s, const s16 *pcm, u32 frames, u32 channels, s32 c0, s32 c1, bool (*tick)(void *user, s32 done), void *user);
// A row's centre frequency (Hz) and the row a frequency falls in (clamped).
f64 rh_spec_row_hz(const RhSpec *s, s32 row);
s32 rh_spec_row_of(const RhSpec *s, f64 hz);
// A code's dB, and the code a dB level gets.
static inline f64 rh_spec_db(u8 code) { return RH_SPEC_DB_MIN + code * 0.5; }
// The level the view puts at the top of its colour map: the codes' 99.9th percentile over the song (at least -60 dB).
f64 rh_spec_top_db(const RhSpec *s);
// The colour map (perceptual, dark to bright: black, purple, red, orange, pale yellow): t in 0..1 to RGBA (alpha 255).
u32 rh_spec_colour(f32 t);

// --- scrubbing -------------------------------------------------------------------------------------------------------------------

#define RH_SCRUB_TICK_MS (1000.0 / 60.0)
// The snap step (ms) for a zoom: the smallest of 1, 2, 5, 10, a tick (16.67), 50, 100, 250, 500, 1000 ms at least min_px pixels wide.
f64 rh_scrub_step(f64 px_per_ms, f64 min_px);
// ms on the step's grid (multiples of the step from song 0: a tick step lands on song ticks). step <= 0: ms as it is.
f64 rh_scrub_snap(f64 ms, f64 step);
// The step's label ("5 ms", "1 tick").
const char *rh_scrub_step_name(f64 step);
// A grain of the song at song ms at_ms: the song's samples over [at_ms - fade_in_ms, at_ms + len_ms), a raised-cosine fade-in over its
// first fade_in_ms (full level from at_ms: an attack on the playhead isn't softened) and a fade-out over its last fade_out_ms; channels
// as the song's (1 or 2; more are mixed to mono), at its rate. Out of the song: silence.
// Returns its frames (into *out, malloc'd; *out_channels), 0 on failure.
u32 rh_grain(const s16 *pcm, u32 frames, u32 channels, u32 rate, f64 at_ms, f64 len_ms, f64 fade_in_ms, f64 fade_out_ms, s16 **out,
             u32 *out_channels);

#ifdef __cplusplus
}
#endif
