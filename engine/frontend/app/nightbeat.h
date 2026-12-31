// nightbeat.h — the night victory screen's beat markers (FRONTEND §3.10 "Beats"): where a jingle's beats fall, and which of them are CUES, the
// ones a change on the victory screen (a picture cut, a scene cut) may land on. One small sidecar per song in <night pack>/victory/night/beats/
// (<ref>.toml: bpm, offset_ms, length_ms, beats = [ms...], cues = [beat index...]), written only by the beat editor (nightbeat_ui.cpp) or an
// explicit nightbeat_save; a song without one is detected in memory when it starts (rhythm_beats.h: the rhythm studio's tracker) and never written.
// A song is named by its reference: a jingles/ file name ("untitled-003.opus") or a library song ("song:bump_0053").
// The screen's cuts snap to the playing jingle's cues (nightbeat_warp): the jingle starts at results tick 1 (audio.c NV_JINGLE_AT), so a results
// tick t is song time (t - 1) / 60 s. Presentation only: the beats are local files, the synced results timing (the tick) is untouched; only the
// local draw's shot clock is remapped (ui/results_pool.h results_night_warp). Without beats every function is the identity.
#pragma once
#include <stdbool.h>

#include "sm_types.h"

#ifdef __cplusplus
extern "C" {
#endif

#define NB_MAX 4096
#define NB_REF_MAX 160

typedef struct NbSong {
    char ref[NB_REF_MAX];
    f64 bpm;          // the mean tempo (information; the beats are the data)
    f64 offset_ms;    // the first beat
    f64 length_ms;    // the song's length (0: unknown)
    s32 n;
    f64 ms[NB_MAX];   // the beats, ascending
    u8 cue[NB_MAX];   // 1: a change may land here
    bool from_file;   // read from its sidecar (else detected, unsaved)
} NbSong;

// --- the sidecars --------------------------------------------------------------------------------------------------------
const char *nightbeat_dir(void);   // <night pack>/victory/night/beats (not created until a save)
bool nightbeat_load(const char *ref, NbSong *out);   // false: no sidecar
bool nightbeat_save(const NbSong *s);                // creates the folder; false on a write error
bool nightbeat_remove(const char *ref);              // deletes the sidecar (back to detection)
bool nightbeat_has_file(const char *ref);

// --- detection (rhythm_beats.c) --------------------------------------------------------------------------------------------
// Beats found from interleaved s16 PCM; the cues the downbeat of every bar of 4 (the phase whose beats carry the most attack energy).
// False: no tempo to go on (silence, a very short clip).
bool nightbeat_detect(const s16 *pcm, u32 frames, u32 channels, u32 rate, NbSong *out);
void nightbeat_cues_every(NbSong *s, s32 per_bar, s32 phase);   // cue flags: every per_bar-th beat from index phase (0 per_bar: none)
void nightbeat_recount(NbSong *s);                               // bpm / offset from the beats

// --- the playing jingle ----------------------------------------------------------------------------------------------------------
// audio.c calls this when a night match picks its jingle (ref: its name, pcm: its decoded samples, for the detection when it has no sidecar;
// pcm may be NULL: the sidecar or nothing). NULL ref: no jingle (every query below says "none").
void nightbeat_set_song(const char *ref, const s16 *pcm, u32 frames, u32 channels, u32 rate);
// A sidecar saved or removed: the playing song reads it again.
void nightbeat_invalidate(const char *ref);
bool nightbeat_have(void);                           // the playing song has beats
f64 nightbeat_song_ms(u32 results_tick);             // the playing song's time at a results tick
// The first cue at or after a song time; -1 when there is none. `cues_only` false: any beat.

// The cuts of a cyclic sequence of segments (each durs[i] content ticks, the list repeating) moved onto beats: content time at a results tick.
// A segment's end is snapped to the cue (else any beat) nearest its nominal end within [-25%, +40%] of its length, the segment's content
// played over the changed span (a little slower or faster). No beats / no cue in the window: the nominal end. `key` tells apart the
// sequences in the log (NB_KEY_*). Monotonic, deterministic; for t == 0 it returns 0, for t >= 1 at least 1.
enum { NB_KEY_PICTURE, NB_KEY_SCENES, NB_KEY_WINDOWS, NB_KEYS };
f32 nightbeat_warp(s32 key, f32 results_tick, const f32 *durs, s32 n);

// The picture's shot clock (a results tick in, a results tick out: the kill frames each VICTORY_FRAME_HOLD_TICKS), set as results_night_warp.
u32 nightbeat_picture_t(u32 results_tick);

// The beat editor (nightbeat_ui.cpp; the victory studio's Night tab calls it inside its window): a song's waveform, onsets, beats and cues,
// add / drag / delete / cue, auto-detect, save, undo. `audio` plays the song (rhythm studio's playback path); NULL: no playback.
struct AppAudio;
void nightbeat_editor_panel(struct AppAudio *audio);

#ifdef __cplusplus
}
#endif
