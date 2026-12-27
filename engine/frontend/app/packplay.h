// packplay.h — the theme's sound pack, played (themepack.h parses it, packtrig.h says when). Presentation only, local: never in an agreed
// file, never on the wire.
//
// Its own small mixer (cues on the effects bus, the victory music on the music bus), summed with the games' and the theme's by audio.c and
// following the same volumes. Clips are decoded once, on a worker thread, when the room's theme names a pack (never in a tick; an offline
// render decodes at once so every run is alike); a cue whose clip hasn't decoded yet is silent. Clips are NOT loudness-normalised: the pack's
// own levels and gain_db are the mix. A cue is polyphonic with itself up to a cap per cue, the oldest voice given way.
//
// Rollback: audio.c starts a cue from the fx queue's spawn and cancels it (a 2 ms fade) from its cancel, like every game sound, and the hit
// marker the same way (packplay_marker_*): a rolled-back hit's marker goes with it.
//
// For the cinematic (ui/mlgcine.h, another agent's): packplay_cue_now plays a named cue once with a deterministic pick; packplay_music_path
// gives the pack's music files; packplay_mute_events / packplay_duck quiet the event cues while the cinematic's song plays.
#pragma once
#include "sm_sim.h"
#include "sm_start.h"
#include "au_mix.h"
#include "packtrig.h"
#include "themepack.h"

typedef struct PackPlayer PackPlayer;

#define SM_EV_PACK (SM_EV_SYSTEM | 0x50u)   // a pack cue's event in the fx queue: args 0 cue | clip << 16, 1-4 gain, x, y, strength (f32 bits), 5 marker | event << 8, 6 port

PackPlayer *packplay_create(bool offline);
void packplay_destroy(PackPlayer *pp);
// The room theme's pack: `folder` (the theme's folder on this machine) and `rel` (ThemeDef.sound_pack; "" none). Parses at once, decodes
// the clips on a worker thread. Calling it again with the same pair is free; NULL / "" drops the pack. A missing clip is skipped with one
// log line for the pack; a pack that doesn't parse is logged and dropped.
void packplay_select(PackPlayer *pp, const char *folder, const char *rel);
// The parsed pack (NULL: none), and whether every clip is decoded.
const ThemePack *packplay_pack(const PackPlayer *pp);
bool packplay_ready(const PackPlayer *pp);
// The bus volumes (master, effects, music) from the local settings.
void packplay_volumes(PackPlayer *pp, f32 master, f32 sfx, f32 music);
void packplay_render_add(PackPlayer *pp, f32 *out, u32 frames);

// Start one resolved cue (packtrig.h PackOut: its clip, its gain); a voice handle, 0 none (silent, muted, or the clip isn't decoded).
u32 packplay_start(PackPlayer *pp, s32 cue, s32 clip, f32 gain);
void packplay_cancel(PackPlayer *pp, u32 handle);

// --- for the cinematic ---
// The same at `scale` times the cue's own level (the stills' hit sounds under the song).
u32 packplay_cue_now_scaled(PackPlayer *pp, PackEvent ev, u32 salt, f32 scale);
// The same started `at_s` seconds into its clip (the cinematic's crowd, which pauses and goes on from where it was), faded in over 20 ms when
// at_s > 0; 0 when that is past the clip's end.
u32 packplay_cue_at(PackPlayer *pp, PackEvent ev, u32 salt, f32 scale, f64 at_s);
// Where a voice is (seconds into its clip): false once it ended.
bool packplay_voice_at(PackPlayer *pp, u32 handle, f64 *at_s);
// A voice faded out over `fade_s`; every voice of the pack faded out that way (the cinematic's song starting: what the match's cues left playing).
void packplay_release(PackPlayer *pp, u32 handle, f32 fade_s);
void packplay_release_all(PackPlayer *pp, f32 fade_s);
// A pack's music file as an absolute path ("" none): which 0 the cinematic's, 1 the victory screen's.
bool packplay_music_path(const PackPlayer *pp, s32 which, char *out, size_t n);
// The event cues off (the cinematic's own cues, packplay_cue_now, still play), or ducked to `gain` (0..1, eased over ~150 ms).
void packplay_duck(PackPlayer *pp, f32 gain);

// The pack's victory music, from its start, on the music bus (looped); NULL path / off: stops it (a 0.25 s fade).
void packplay_victory_music(PackPlayer *pp, bool on);

// --- the hit marker ---
// The picture: RGBA8 (not owned; valid while the pack is selected). False: none.
bool packplay_marker_image(const PackPlayer *pp, const u8 **rgba, u32 *w, u32 *h, u32 *serial);
// A marker begins at session tick `tick`, canonical position x, y, `big` 0..1 (the hit's strength); the id, 0 none. Cancelled with its fx.
u32 packplay_marker_start(PackPlayer *pp, u64 tick, f32 x, f32 y, f32 big);
void packplay_marker_cancel(PackPlayer *pp, u32 id);
#define PACK_MARKERS 32
typedef struct PackMarker {
    bool live;
    u64 tick;
    f32 x, y, big;
} PackMarker;
// The slots (n = PACK_MARKERS; check .live), those older than `now` by more than a marker lives (or from a tick not reached: a rewound
// session) let go first.
const PackMarker *packplay_markers(PackPlayer *pp, u64 now, u32 *n);
// The marker's look at `age` ticks (fractional): scale (1 = full size) and alpha; scale 0: not drawn. A pop on one frame, held ~8 ticks,
// gone by ~14 with a small scale kick (pure: tests).
void packplay_marker_look(f32 age, f32 *scale, f32 *alpha);

typedef struct PackPlayStatus {
    u32 clips, loaded, failed;
    u64 bytes;
    u32 started, cancelled, stolen, silent;
} PackPlayStatus;
