// victoryx.h — the fighters' victory (and select-screen) motions' own sounds, read from each game's motion scripts and
// extracted into the import cache (FRONTEND §3.19, docs/ui/victory_sounds.md): what a locked fighter plays on the
// character select in sync with its select motion (uiplayer.h; victory.h reads the index).
//
//   <cache>/<game>/sysaudio/victory/<fighter>/<n>.wav   one clip (a sound one of the fighter's motions plays), cut and
//                                                       levelled as selpicksx.h's picks are (leading silence, 6 s, peak 0.7)
//   <cache>/<game>/sysaudio/victory/index.tsv           every event (victory.h has the format): fighter, motion, time_s,
//                                                       clip, gain, pitch, sound, voice, origin
//
// Per game a collector reads a fighter's motion scripts (the timeline: waits, loops, calls, the sound commands) and
// lists, per motion it has among kVicMotions, the sounds and the frames they start at. The sounds are named as
// selpicksx_extract renders them (SSB64 "fgm_<id>", Melee "sfx_<id>", Brawl the RSAR sound's name, Smash 4 the tone's,
// Ultimate the nus3audio entry's); a sound the game picks at random lists its choices (alt[]). gain is the clip's level
// relative to the motion's loudest (the clips are levelled on their own; the index puts the balance back).
// Presentation and tools only: the game must be open (gamedata); the caller holds the game's lock (sm_lock.h) when other
// threads use it.
#pragma once
#include <stdio.h>

#include "selpicks.h"
#include "sm_script.h"
#include "sm_types.h"

#define VIC_ALTS 8            // choices of a random sound
#define VIC_NAME 96           // a sound's name
#define VIC_MOTION 24         // a motion's shared name

// The motions a collector looks for, by their shared names (models.h / bakeport.h: what the pose studio's `select`
// names). SSB64's "selected" is its own select screen's (mnPlayersVSGetStatusSelected); Ultimate's "win_1" is "win1".
extern const char *const kVicMotions[];
extern const u32 kVicNMotions;

typedef struct VicEv {
    char motion[VIC_MOTION];   // a kVicMotions name
    f32 frame;                 // the motion's frame it starts on (60 per second, the motion's own rate 1)
    f32 gain;                  // the script's own volume (1: none), 0..1
    u8 voice;                  // a voice line (the voice volume)
    u8 nalt;                   // its choices (1: a fixed sound; 0: a marker: the motion exists and plays nothing)
    char alt[VIC_ALTS][VIC_NAME];
    u32 sum[VIC_ALTS];         // Smash 4 / Ultimate: each choice's recording (vic_sum_pcm; 0 not known): a costume's bank may hold
                               // another recording under the same name
    char bank[VIC_NAME];       // Smash 4 / Ultimate: the bank the sound is in ("" guessed from the name)
} VicEv;

typedef struct VicList {
    VicEv *ev;
    u32 n, cap;
} VicList;
void vic_list_free(VicList *l);
VicEv *vic_list_add(VicList *l, const char *motion, f32 frame);   // a fresh event (nalt 0, gain 1), NULL out of memory
// A motion with no sound: one marker (nalt 0) unless the list has events of it already.
void vic_list_mark(VicList *l, const char *motion);

// A game's collector: the fighter (the game's kind, its manifest id) -> its motions' events appended to `out`. Returns
// the motions found (>= 0; 0: none of kVicMotions), -1 the fighter's data can't be read. Logs problems to `log` (NULL).
typedef s32 (*VicCollect)(s32 kind, const char *fid, VicList *out, FILE *log);
s32 vic_collect_ssb64(s32 kind, const char *fid, VicList *out, FILE *log);
s32 vic_collect_melee(s32 kind, const char *fid, VicList *out, FILE *log);
s32 vic_collect_brawl(s32 kind, const char *fid, VicList *out, FILE *log);
s32 vic_collect_sm4sh(s32 kind, const char *fid, VicList *out, FILE *log);
s32 vic_collect_ult(s32 kind, const char *fid, VicList *out, FILE *log);
VicCollect victoryx_collector(s32 game);   // ManifestGame -> its collector, NULL none
// Smash 4 and Ultimate: the same for each of `n` costumes (the game's own numbers) at once, costumes[i]'s events into
// outs[i], every sound resolved as the fighter in that costume hears it (its costume's banks: Wii Fit Trainer's male voice,
// each Koopaling's; claims sm4sh.audio.costume-bank, ult.audio.costume-bank). Returns the motions found (of costume 0's
// list), -1 the fighter's data can't be read. vic_collect_<game> is this for costume 0 alone.
typedef s32 (*VicCollectCostumes)(s32 kind, const char *fid, const s32 *costumes, u32 n, VicList *outs, FILE *log);
s32 vic_collect_sm4sh_costumes(s32 kind, const char *fid, const s32 *costumes, u32 n, VicList *outs, FILE *log);
s32 vic_collect_ult_costumes(s32 kind, const char *fid, const s32 *costumes, u32 n, VicList *outs, FILE *log);
VicCollectCostumes victoryx_costume_collector(s32 game);   // NULL: the game's voices don't change with the costume
// Ultimate: the files vic_collect_ult_costumes reads for these costumes (the fighter's banks, each costume's own, the
// sequences, the common banks) fetched into the cache without holding the game's lock across the ultx runs
// (ult_audio_prefetch), so the collect under the lock reads only the cache: a cold fighter was ~10 s of ultx runs under it on
// a slow disk, and every other reader of the game (the select screen's model imports, the main thread) waited them out.
void vic_prefetch_ult(s32 kind, const s32 *costumes, u32 nc);
// What else wants a game's lock (SmGame), asked before each fighter: while it returns true the extraction waits (up to a few
// seconds a fighter), so the select screen's imports and a room's builds go first. NULL (the default): never waits.
void victoryx_set_yield(bool (*wanted)(s32 smgame));
// A recording's checksum (VicEv.sum): FNV-1a over its samples, never 0 (0: no recording).
u32 vic_sum_pcm(const s16 *data, u32 samples);

// Walk a translated script (sm_script.h IR) on its own clock: SOP_WAIT_REL adds, SOP_WAIT_ABS waits for its frame,
// loops (a forever loop: until `max_frame`), calls and gotos followed; SOP_WAIT_LOOP (the motion's end) and SOP_END stop
// it; SOP_IF_EXEC / SOP_IF_LOCAL / SOP_EXEC_AT fall through (the commands run, as a motion played from its start runs
// them). Every SOP_GAME op calls fn(user, frame, args, nargs) (args = a0..: the game's op id first); fn may return a
// word index to jump to (a branch), else SM_SOP_NEXT. `rate` scales nothing here: frames are the motion's.
typedef u32 (*VicOpFn)(void *user, f32 frame, const u32 *args, u32 nargs);
void vic_walk(const Script *s, f32 max_frame, VicOpFn fn, void *user);

// The whole game: every fighter of its roster (content) collected, the clips rendered into the cache and the index
// written. `only` (a manifest id, NULL every fighter). Returns the fighters with at least one sound event, -1 if the game
// isn't open or the cache has no root. Each fighter's game data is read under the game's lock (taken here, per fighter).
s32 victoryx_extract_game(s32 game, const char *only, FILE *log);
// The cache paths (false without a cache root).
bool victoryx_dir(s32 game, char *out, size_t n);
bool victoryx_index_path(s32 game, char *out, size_t n);
// Stop a running extraction after its current fighter (it writes no index then); false lets the next one run.
void victoryx_stop(bool stop);
// Hold a running extraction before its next fighter (true) or let it go on (false): the app holds it through a match's
// loading and the match (uiplayer_poll), where the game's lock and the disk belong to the match's own loads (a cold Ultimate
// fighter's banks are seconds of ultx runs under that lock). A stop ends a held one.
void victoryx_pause(bool pause);
