// vicnorm.h — the character select's level balance (FRONTEND §3.19 "The balance"): the fighters' sounds (a victory
// motion's events, a fighter's picks) brought to one loudness across fighters and games, under the narrator's calls.
// Presentation only: nothing synced or netplay-visible reads it.
//
// Measure. A fighter's sound is what one lock-in plays: its events mixed at their times, gains and pitches (centre pan,
// a random event's first choice), measured as an integrated loudness (au_lufs.h, BS.1770) with its sample peak. Each
// game's victory motions are measured once and kept in the import cache ("<game>/vicloud/index", keyed by the victory
// index's content and VN_VERSION: a re-extraction is measured again); the app builds a missing table on a worker thread
// (uiplayer.c), `sysaudio --loudness` ahead of time. A set not in the table yet (the first run, while the worker runs)
// and a fighter's picks are measured when first played (a few small clips, once a run).
//
// Policy (vn_gain): every fighter's sound is brought to VN_FIGHTER_LUFS, its peak held under VN_PEAK_CEILING, a boost at
// most VN_MAX_BOOST; each narrator call to VN_NARRATOR_LUFS (its decoded clip scaled once, peak under VN_NARRATOR_PEAK).
// The fighters sit 6 LU under the narrator; a theme song is normalised to -18 LUFS (au_clip.h) and plays at the music
// volume (70 % by default: about -21 LUFS), so the calls stand about 5 LU over it and the fighters about 1 LU under.
// The numbers came from the measured extraction of all five games (2026-12-01: the fighters' sets' median -15 LUFS, a
// 23 LU range, the calls' per-game medians -13 to -19 LUFS: the fighters were louder than the calls).
#pragma once
#include <stdio.h>

#include "sm_types.h"

struct VicTable;

#define VN_VERSION 1u
#define VN_FIGHTER_LUFS (-22.0F)     // a fighter's lock-in sound (its whole set as played)
#define VN_NARRATOR_LUFS (-16.0F)    // each narrator call (6 LU over the fighters)
#define VN_PEAK_CEILING 0.7F         // a gain never lifts a fighter's set's sample peak over it (-3.1 dBFS)
#define VN_NARRATOR_PEAK 0.89F       // nor a narrator's call's over -1 dBFS
#define VN_MAX_BOOST 4.0F            // +12 dB at most (a near-silent set stays quiet rather than lifting its noise)
#define VN_MAX_SECONDS 15.0F         // a set is measured over its first 15 s

typedef struct VnLevel {
    f32 lufs, peak;                  // the set as the extraction's gains play it; lufs AU_LUFS_SILENT: nothing measurable
} VnLevel;

typedef struct VnRow {
    u8 game;                         // ManifestGame
    char fighter[48], motion[24];    // a victory index's set, or motion "picks": the fighter's select_sounds.toml picks
    VnLevel lv;
} VnRow;

typedef struct VnTable {
    VnRow *row;
    s32 n, cap;
} VnTable;

void vn_init(VnTable *t);
void vn_free(VnTable *t);
// Add (or replace) a row.
void vn_put(VnTable *t, s32 game, const char *fighter, const char *motion, VnLevel lv);
const VnRow *vn_find(const VnTable *t, s32 game, const char *fighter, const char *motion);
// Every row of `src` for `game` into dst (dst's rows of that game replaced).
void vn_merge(VnTable *dst, const VnTable *src, s32 game);

// One event to mix: a decoded clip (interleaved s16, 1 or 2 channels) at `at` seconds, `gain`, `rate` (the playback rate
// multiplier: 2^(pitch/12)).
typedef struct VnEvent {
    const s16 *pcm;
    u32 frames, srate;
    u8 channels;
    f32 at, gain, rate;
} VnEvent;
// The events mixed (centre pan, linear resampling to 48 kHz, as the mixer plays them) and measured.
VnLevel vn_measure(const VnEvent *ev, s32 n);
// The same, the clips read from WAV files (NULL paths skipped).
VnLevel vn_measure_files(const char *const *paths, const f32 *at, const f32 *gain, const f32 *rate, s32 n);
// A game's victory index (victoryx_index_path) measured set by set into out (the clips under victoryx_dir); `t` must hold
// that game's sets. Returns the sets measured.
s32 vn_measure_game(const struct VicTable *t, s32 game, VnTable *out, FILE *log);
// The cache's table of `game` (keyed by its index file's content), else measured from the index file now and stored.
// Returns the rows, -1 without an index. *hit (may be NULL) says which. Thread-safe (its own VicTable; sm_cache is).
s32 vn_level_game(s32 game, VnTable *out, bool *hit, FILE *log);

// The linear gain that brings a level to target_lufs, its peak held under `ceiling`, a boost at most VN_MAX_BOOST (1 for a
// silent level).
f32 vn_gain(VnLevel lv, f32 target_lufs, f32 ceiling);
