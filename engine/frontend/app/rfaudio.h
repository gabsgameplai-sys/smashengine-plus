// rfaudio.h — the rhythm fight's sound check (rhythmfight.h, research/ui/rhythm_fight.md "Audio"). Presentation only; nothing here reaches the sim.
//
// In an offline run (--audio-wav) every game sound is measured off the mixer's capture (its dry output, attributed to its sound event): its
// onset and its loudest frame, against the mixer frame its event's tick started on. A sound's LEAD (peak frame - its tick's first frame, in ms:
// the adapter's start plus the sample's onset-to-peak) is kept per sound id, cached on disk (<cache>/<game>/rhythmfight_sounds.txt, Melee's <cache>/melee/..., or $SM_RF_SOUNDS:
// derived timing, not audio) and handed to the conductor (rhythmfight_set_sound), which can plan a contact that many ticks before the beat (--rf-align). At the
// end each exchange's hit sound (the loudest one started at its contact tick) is matched to its beat's click: the peak's offset from the click.
#pragma once
#include <stdio.h>

#include "audio.h"
#include "rhythmfight.h"

// a game sound event, and once it has played out (`done`) its sound's measure (output frames, 0: none): its first voice's audible start (after the
// shape's delay), its ANCHOR (the attack: the first 0.5 ms bin whose smoothed level reaches half the sound's loudest, the layers summed) and its
// loudest bin
typedef struct RfaEvent { u32 tick, cause, id, flags; u64 start, anchor, peak; f32 level, energy; bool done, shaped, audible; } RfaEvent;   // (energy: its first 300 ms)
// one mixer voice: its first captured frame, onset, loudest frame, the shape's delay, and its level in 0.5 ms bins from its audible start (bins:
// a slot of the pool, -1 none)
typedef struct RfaVoice { u32 cause; u64 order, first, onset, peak_at; f32 peak; u32 delay; s32 bins; bool shaped; } RfaVoice;
typedef struct RfaSound { u32 id; f32 lead_ms, onset_ms, amp; bool fresh; } RfaSound;
// a hit sound's blob anchors (ms after its first voice starts: its attack, and its loudest bin), over its shaped plays (the medians of the last
// RFA_BLOB_PLAYS)
#define RFA_BLOB_PLAYS 15
typedef struct RfaBlob { u32 id, n, k; f32 a[RFA_BLOB_PLAYS], p[RFA_BLOB_PLAYS], med, med_peak; bool fresh; } RfaBlob;

typedef struct RfAudio {
    bool on;          // capturing (an offline run)
    RfaEvent *ev;
    RfaVoice *vo;
    u64 *tick_frame;  // the mixer frame each match tick's audio starts on (0: not seen)
    u32 nev, nvo, cap, nticks, ev_done;
    RfaSound snd[512];
    u32 nsnd, fed;
    f32 *pool;        // the voices' level bins (RFA_POOL slots of RFA_BINS)
    u32 *pool_owner;  // each slot's voice (index + 1)
    u32 pool_next;
    RfaBlob blob[512];
    u32 nblob;
    // the BLOB sound (research/ui/rhythm_fight.md §13): the conductor is fed each hit sound's lead as its blob anchor plus the adapter's
    // script slot, less blob_slack_ms (the time between the planned contact's tick and its note: a contact that early needs no move)
    bool blob_mode, blob_peak;   // (blob_peak: the anchor is the sound's loudest bin, not its attack)
    f32 blob_slack_ms;
    bool refeed;      // the leads changed: hand them all over again
    u32 shift;        // the notes are this many ticks after the planned targets (the measure's note frames)
    const struct RfGameOps *game;   // the fight's game (rhythmfight_game.h: its sound events, its cache folder); NULL: Melee
} RfAudio;

// The fight's game (before rfaudio_load: the cache files are the game's, <cache>/<RfGameOps.id>/rhythmfight_*.txt).
void rfaudio_set_game(RfAudio *r, const struct RfGameOps *g);

// Loads the cached sound leads and blob anchors (any run that may align).
void rfaudio_load(RfAudio *r);
// The blob sound's anchor for game sound `id` (ms after its first voice starts: its attack, or its loudest bin with blob_peak; RFA_BLOB_DEFAULT_MS
// when it hasn't been measured).
#define RFA_BLOB_DEFAULT_MS 2.0F
f32 rfaudio_blob_anchor(const RfAudio *r, u32 id);
// The leads the conductor is fed: the peaks (blob off), or the blob anchors plus the script slot less `slack_ms` (blob on).
void rfaudio_set_blob(RfAudio *r, bool on, f32 slack_ms, u32 shift);
// Hooks the event log and the capture of an offline AppAudio (the capture costs a copy per voice: offline only).
void rfaudio_attach(RfAudio *r, AppAudio *a);
// Once per match tick, before the tick's audio is made: notes the tick's first mixer frame, measures the sounds that have played out, and hands
// the conductor the leads it doesn't have yet.
void rfaudio_tick(RfAudio *r, const AppAudio *a, RhythmFight *rf, u32 tick);
// Matches the exchanges' contacts to their hit sounds (rhythmfight_note_peak), prints a line per exchange, and saves new sound leads to the cache.
void rfaudio_finish(RfAudio *r, RhythmFight *rf, FILE *f);
void rfaudio_free(RfAudio *r);
