// sm_beat.h — to-the-beat matches (research/crossgame.md §20): every player swaps fighter on a beat.
//
// Every player has a rotation of 2..SM_PLAYER_BODIES fighters of any games: its bodies 0..n-1 in order (body 0 the
// slot's pick, the others SM_BODY_TWIN, dormant), exactly one active. The beat is a tick schedule kept in the World
// (integer, no drift): every `every`-th beat is a swap beat, on which every player swaps to the next fighter of its
// rotation, all at the same tick's end. The swap is a split match's (sm_split.h: split_locked_to / split_swap_to:
// the lock rule, the carried states, the units), on one stage with the split's sides off. A swap beat that finds a
// body locked waits (BEAT_LATE: at most one pending swap; another swap beat moves its target on) or is skipped
// (BEAT_SKIP).
//
// Determinism: everything is in World.beat (POD, explicit padding), integer arithmetic only.
#pragma once
#include "sm_types.h"

typedef struct World World;
typedef struct Sim Sim;
typedef u16 CharId;   // (as sm_entity.h)

#define SM_BEAT_PORTS 8     // == SM_MAX_PORTS (sm_world.h)
#define SM_BEAT_FIGHTERS 4  // == SM_PLAYER_BODIES (sm_world.h): a rotation's most

// What a swap beat does to a player whose body is locked (research/crossgame.md §20.3).
enum { SM_BEAT_LATE = 0, SM_BEAT_SKIP = 1,
       // the rotation's swaps come from a video mask (sm_vmask.h, research/crossgame.md §21), not the beat: the
       // schedule never swaps, vmask_step does (a locked body waits as under LATE)
       SM_BEAT_VIDEO = 2 };

// The settings (MatchDesc's bytes): 0 is each one's default.
typedef struct BeatRule {
    u8 on;
    u8 every;       // a swap every `every` beats (0: SM_BEAT_DEF_EVERY)
    u8 mode;        // SM_BEAT_LATE / SM_BEAT_SKIP / SM_BEAT_VIDEO
    u8 _pad;
    u16 bpm100;     // beats a minute, in hundredths (0: SM_BEAT_DEF_BPM100)
    s16 offset;     // ticks from GO to beat 0 (0..32767)
} BeatRule;
#define SM_BEAT_DEF_BPM100 12000   // 120 BPM: a beat every 30 ticks
#define SM_BEAT_DEF_EVERY 2        // a swap every 2 beats: once a second at 120 (research/crossgame.md §20.2)
#define SM_BEAT_BPM100_MIN 3000    // 30 BPM
#define SM_BEAT_BPM100_MAX 60000   // 600 BPM: a beat at most every 6 ticks (one beat a step at most)
#define SM_BEAT_EVERY_MAX 16

// One port's rotation.
typedef struct BeatPlayer {
    u8 n;           // fighters in its rotation (its bodies 0..n-1); < 2: it never swaps
    u8 pending;     // BEAT_LATE: 1 + the body a swap waits to wake (its body was locked on the swap beat); 0 none
    u8 _pad[2];
    u16 swaps;      // swaps made (diagnostics, tests, the HUD)
    u16 late;       // ... of them made after their beat (pending first)
    u16 skipped;    // swap beats skipped (BEAT_SKIP) or cancelled (BEAT_LATE: a full turn while pending)
    u16 advanced;   // swap beats that found a swap still pending and moved its target on
    u32 last_swap;  // the tick of its last swap
} BeatPlayer;

// World.beat: on 0 when the match isn't one (everything zero).
typedef struct BeatState {
    u8 on;
    u8 every;
    u8 mode;
    u8 _pad;
    u32 bpm100;
    s32 offset;
    u32 next;       // the index of the next beat to land (beat 0 is GO + offset)
    u32 last_beat;  // the tick the last beat landed on (presentation: the HUD's pulse); 0 none yet
    BeatPlayer p[SM_BEAT_PORTS];
} BeatState;

// --- the schedule (pure) ----------------------------------------------------------------------------------------
// The tick beat k lands on: go + offset + floor(k * 360000 / bpm100) (60 ticks a second, bpm in hundredths). A beat
// "on tick T" is the step that starts at tick T; its swaps happen at that step's end.
u32 beat_tick(u32 go, s32 offset, u32 bpm100, u32 k);
// A swap beat: k >= 1 and a multiple of every.
static inline bool beat_is_swap(u32 every, u32 k) { return k >= 1 && every >= 1 && k % every == 0; }
// The settings with their defaults applied and clamped to their ranges.
BeatRule beat_rule_resolved(BeatRule r);

// --- setup ------------------------------------------------------------------------------------------------------
// One port's rotation after sim_start_match (its first body the slot's fighter): the other fighters (chr[0..n-1],
// the match's CharIds) as dormant SM_BODY_TWIN bodies in order. False with err: a fighter that brings bodies of its
// own, a game without SplitRules, a fighter not in the match, a port that has bodies already.
bool beat_add_rotation(Sim *s, s32 port, const CharId *chr, s32 n, char *err, size_t errlen);
// The beat on (after the rotations): its settings resolved. Its schedule starts at World.go_tick (set by
// sim_countdown_enable, before or after this).
void beat_start(Sim *s, BeatRule rule);

// --- the frame --------------------------------------------------------------------------------------------------
// After the tick's phases and the stock rules (sim_step): the beat, if one lands on this step; on a swap beat every
// player swaps (or waits, or skips); a pending swap happens once its body is swappable.
void beat_step(World *w);
// The body (index into the player's bodies) the player's next swap wakes: the pending one, else the one after the
// active body; -1 for a player that doesn't swap.
s32 beat_next_body(const World *w, s32 port);
// Beats from the last one until the next swap beat (1 = the next beat swaps), and the tick of the next beat.
u32 beat_beats_to_swap(const World *w);
