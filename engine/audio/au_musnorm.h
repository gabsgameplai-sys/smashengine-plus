// au_musnorm.h — loudness normalisation for the games' own stage music (Melee, Brawl, Smash 4, Ultimate),
// so a game track plays at the level a theme song does (au_clip.h: themes are normalised to
// AU_CLIP_TARGET_DB with peaks under AU_CLIP_PEAK_CEILING), and tracks of different games match.
//
// Measure. A track's adapter describes it (au_game.h AuMusicSource); its first AU_MUSNORM_SECONDS are
// decoded with the adapter's own decoder over a copy of its file and measured with au_clip_loudness, once:
// the result (loudness, peak) is kept in the import cache ("<game>/musicgain/<id>", keyed by the image's
// fingerprint mixed with a sample of the file's bytes, so a replaced track of the same id is its own entry,
// and AU_MUSNORM_VERSION). The gain is computed when applied, from the measure and the adapter's level.
//
// Policy (au_musnorm_gain): the heard level, the stream's loudness plus the adapter's level, brought to
// AU_CLIP_TARGET_DB, the peak (x level x gain) held under AU_CLIP_PEAK_CEILING, the boost at most
// AU_MUSNORM_MAX_BOOST (+6 dB): a quiet track (an intro, a sparse arrangement) isn't lifted over the game's
// sound effects, which keep the game's own level. A cut is unlimited.
//
// Apply (AuMusnorm, once a frame): a known track's gain is set as it starts (the adapter's fade-in covers it);
// an unknown one starts at the game's mean of the gains known so far (1 without any) and eases to its own
// over AU_MUSNORM_RAMP once measured. Off (the NORMALIZE MUSIC setting): eases back to 1. Only the mixer's
// music path (au_music_set_norm), never effects or voices.
//
// Local presentation only: audio reads final ticks and never feeds the sim, so nothing here touches
// rollback, netplay or determinism. Presentation code: libm is fine.
#pragma once
#include <stdatomic.h>

#include "au_game.h"
#include "au_mix.h"
#include "sm_cache.h"

#define AU_MUSNORM_VERSION 1u
#define AU_MUSNORM_SECONDS 120.0F       // the measured length's cap (a track's first two minutes)
#define AU_MUSNORM_MAX_BOOST 2.0F       // +6 dB at most
#define AU_MUSNORM_RAMP (AU_RATE)       // the ease to a gain measured while the track plays (1 s)
#define AU_MUSNORM_JOBS 4               // measures in flight at once
#define AU_MUSNORM_MEMO 64              // measures remembered for the process
#define AU_MUSNORM_GAMES 8

typedef struct AuMusicLevel {
    f32 loudness_db;    // au_clip_loudness of the stream as decoded (before the adapter's level)
    f32 peak;           // its largest |sample| (0..1)
    f32 seconds;        // how much was measured
} AuMusicLevel;

// Decode up to `secs` of the track with src->open over `b` (n bytes) and measure it. False: no decode.
bool au_musnorm_measure(const AuMusicSource *src, const u8 *b, size_t n, f32 secs, AuMusicLevel *out);
// The normalising gain for a measure heard at `level` (the policy above).
f32 au_musnorm_gain(const AuMusicLevel *l, f32 level);
// The track's cache key (item and the mixed source; `item` holds the id).
void au_musnorm_key(const AuMusicSource *src, SmCacheKey *k);
bool au_musnorm_cache_get(const AuMusicSource *src, AuMusicLevel *out);
bool au_musnorm_cache_put(const AuMusicSource *src, const AuMusicLevel *l);

// Where a measure runs: fn(arg) on another thread (the app: a detached SDL thread), or NULL: here, now
// (offline renders, tools: deterministic).
typedef void (*AuMusnormRun)(void (*fn)(void *arg), void *arg);

typedef struct AuMusnormJob AuMusnormJob;
typedef struct AuMusnorm {
    // the track playing now
    bool have;               // a game track is playing
    char game[16], id[96];
    u64 key;                 // the cache source of its bytes (au_musnorm_key)
    f32 level;
    bool known;              // its measure is in
    AuMusicLevel lv;
    bool enabled;            // the setting as last applied
    f32 applied;             // the gain asked of the mixer last
    // measures in flight (each owns a copy of its track's bytes)
    AuMusnormJob *job[AU_MUSNORM_JOBS];
    // measures known this process (the cache's hits and the jobs' results)
    struct { char game[16], id[96]; u64 key; AuMusicLevel lv; f32 level; } memo[AU_MUSNORM_MEMO];
    u32 nmemo, memo_next;
    u32 measured, cache_hits;   // counters
} AuMusnorm;

void au_musnorm_init(AuMusnorm *n);
// Once a frame: `src` the music adapter's track now (NULL: none), `enabled` the setting. Sets the mixer's
// music gain (au_music_set_norm).
void au_musnorm_frame(AuMusnorm *n, AuMixer *m, const AuMusicSource *src, bool enabled, AuMusnormRun run);
// The default for an unknown track of `game`: the mean (in dB) of the gains known so far, 1 without any.
f32 au_musnorm_default(const AuMusnorm *n, const char *game);
// Let go of the measures in flight (each frees itself when it ends) and forget the track.
void au_musnorm_free(AuMusnorm *n);
