// ult_audio_stage.h — a stage's own sounds as a schedule of the match tick (presentation only; research/ultimate/stage_exe.md
// section 10, claims ult.stage.exe-sounds, ult.stage.exe-sound-entries).
//
// How the game does it (Final Destination): the stage's code owns a per-stage sound object that plays labels of the stage's bank
// (sound/bank/stage/se_stage_<folder>). Two sources call it:
//   - the world controller (claim ult.stage.fd-worlds): when a change into world w starts, the bank's transition into w (2D, one-shot);
//     when world w takes over (its change's clip ends; the first world at the stage's start), w's ambience loop (2D), which stops the
//     last world's;
//   - the param file's `sound_entries` {model_name, tone_name, bone_name, clip flag, keyon_timing, keyoff_timing}: per frame, for
//     each entry whose set is playing the entry's clip, a one-shot (keyon == keyoff) when the set's clip frame crosses keyon, or a
//     loop while the frame is in [keyon, keyoff) (wrapping when keyon > keyoff), 3D at the bone's world position (followed while it
//     loops). The stage's class maps each tone to a label of its bank (FD: tone "thunder" -> se_stage_end_thunder ...).
// Nothing is random and nothing reads the fighters: the whole schedule is a function of the match tick (the world cycle of
// ult_stage_world_sched), so it is not sim state and a rollback needs no record of it (the player plays what the tick says).
//
// Which stage plays what is a table of the stages whose sound classes were read (kStageSnd in ult_audio_stage.c); a stage without an
// entry has no stage sounds. Battlefield and the others: their classes are other vtables of the same factory (stage_exe.md 10.6).
#pragma once
#include "sm_types.h"

#define ULT_SSND_MAX 96
#define ULT_SSND_POS 8   // a loop's bone position, sampled evenly over its window

enum { ULT_SSND_ONESHOT = 0, ULT_SSND_LOOP = 1 };

typedef struct UltStageSound {
    s32 on, off;            // key on, key off (ticks of the cycle: arrive[0] <= on < arrive[0] + period; off may pass the cycle's end); off = on: one-shot
    u64 label;              // hash40 of the bank entry
    u8 kind;                // ULT_SSND_*
    u8 pos3d;               // 1: at pos (world units), else centred
    u8 npos;
    u8 cycles;              // 0 every cycle, 1 only the first (the first world's ambience from the match's start), 2 all but the first
    f32 pos[ULT_SSND_POS][3];   // the bone at on (+ k (off - on) / npos for a loop)
} UltStageSound;

typedef struct UltStageSnd {
    char bank[96];          // the bank's path without its extension
    s32 cycle0;             // the schedule repeats every `period` ticks from cycle0 (the world cycle's arrive[0])
    u32 period;
    u32 n;
    UltStageSound s[ULT_SSND_MAX];
} UltStageSnd;

// stage_id: the importer's id ("fd"). False when the stage has no stage sounds (or its data is missing).
bool ult_stage_snd_load(const char *stage_id, UltStageSnd *out);
// The tick of cycle k's copy of a schedule tick (k >= 0).
static inline s32 ult_stage_snd_at(const UltStageSnd *s, s32 t, s32 k) { return t + k * (s32)s->period; }
// A sound's position at match tick t (its window's sample, linear between samples); false if it has none.
bool ult_stage_snd_pos(const UltStageSnd *s, const UltStageSound *e, s32 t, f32 out[3]);
