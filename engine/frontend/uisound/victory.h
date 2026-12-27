// victory.h — the fighters' victory-motion sounds as the extraction indexed them (victoryx.h writes
// <cache>/<game>/sysaudio/victory/index.tsv; uiplayer.h plays them on the character select; FRONTEND §3.19,
// docs/ui/victory_sounds.md). Presentation only.
//
// The index: a first line "# smashengine victory index <version> <game>" (another version: stale, extracted again),
// "#" comments, then one row per sound event, tab separated:
//   fighter  motion  time_s  clip  gain  pitch  sound  voice  origin
// fighter the manifest id; motion a shared name (victoryx.h kVicMotions: "selected", "win1".."win4", "appeal_hi", ...);
// time_s the seconds into the motion it starts (its frame / 60); clip its file under victory/ ("fox/0.wav"), or several
// "a|b|c" when the game picks one at random; gain 0..1 (the motion's own balance), pitch semitones; sound the game's
// names of it; voice 0/1; origin "script" (read from the motion's script) or "fallback" (a guess by name: none written
// yet). A row with time_s < 0 and clip "-" says the fighter has the motion and it plays nothing.
// A fighter column "<id>@c<NN>" is the fighter in costume NN (the game's own number), written only for a costume whose
// sounds differ from costume 0's (Smash 4 / Ultimate: its own voice bank, e.g. the male Wii Fit Trainer, each Koopaling);
// it lists every motion as the fighter's own rows do (version 2).
#pragma once
#include <stddef.h>

#include "sm_types.h"

#define VIC_INDEX_MAGIC "# smashengine victory index"
#define VIC_INDEX_VERSION 2   // (2: the costumes' sets)
#define VIC_SET_MAX 32          // events of one motion (more are dropped)
#define VIC_CLIP_MAX 240        // a row's clip column ("a|b|c")

typedef struct VicSound {
    f32 at, gain, pitch;        // at: seconds into the motion
    u8 voice, fallback;
    char clip[VIC_CLIP_MAX];    // under victory/: one, or "|"-separated choices
} VicSound;

typedef struct VicSet {
    u8 game;                    // ManifestGame
    char fighter[48], motion[24];
    s32 first, n;               // its events: VicTable.ev[first .. first + n), by time
} VicSet;

typedef struct VicTable {
    VicSet *set;
    s32 n, cap;
    VicSound *ev;
    s32 nev, evcap;
    u32 loaded;                 // games read (bit per ManifestGame)
} VicTable;

void vic_init(VicTable *t);
void vic_free(VicTable *t);
// "win_2" -> "win2", "appeal_hi_r" -> "appeal_hi" (the shared names the index uses).
void vic_norm_motion(const char *in, char *out, size_t n);
// An index's text for `game` over t (that game's earlier sets dropped). Returns the sets read, -1 for another version
// or no header (stale: extract again).
int vic_parse(VicTable *t, s32 game, const char *text, size_t len);
// The file: 1 read, 0 there is none, -1 stale or unreadable.
int vic_load(VicTable *t, s32 game, const char *path);
// A fighter's set for its select motion (normalized). A motion it lacks: the one its live model falls back to
// (bakeseq.h bake_motion_fallbacks' order: another win from the next one round, the taunts, then "selected"). NULL none.
const VicSet *vic_find(const VicTable *t, s32 game, const char *fighter, const char *motion);
// The same for the fighter in `costume` (the game's own number, -1 / 0: the fighter's): the costume's own set
// ("<fighter>@c<NN>") where the index has one, else the fighter's.
const VicSet *vic_find_costume(const VicTable *t, s32 game, const char *fighter, s32 costume, const char *motion);
// The fighter's default select motion when the app names none: "selected" (SSB64's select screen) else "win1".
const char *vic_default_motion(s32 game);
