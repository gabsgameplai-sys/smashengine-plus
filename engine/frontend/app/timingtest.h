// timingtest.h — the timing-test mode (`--timing-test --music FILE`; FRONTEND.md "The timing test"): Melee practice at a slowed game speed with the user's own
// music, to see how well a player times inputs and combos to a beat. A local match (P1 the player, P2 standing); the music's position is slaved to the sim
// clock (media time = ticks since the attempt began / 60, at any game speed); D-pad down restarts the attempt and throws the saved inputs away, D-pad up
// plays the inputs so far back at regular speed with the song at regular speed and then goes on live from the state the playback ends in.
//
// This module is the mode's state machine and its measurements (beat grid, input and hit offsets, the overlay): it steps nothing itself. The app calls
// timingtest_step before each fsession_step (it returns the pad for P1, may restore the attempt's snapshot) and timingtest_after after it (hit timing), and
// reads `speed` (the game speed wanted) and `music_restart` to run the clock and the music (app/audio.c app_audio_tt_*). Presentation / testing code, local
// play only, Melee only; the sim is only ever stepped with ordinary pad frames, so a replay of the recorded frames is exact.
#pragma once
#include <stdio.h>

#include "fsession.h"
#include "uidl.h"

typedef struct TtConfig {
    const char *music;     // the audio file (WAV, Ogg Vorbis, MP3; anything else through macOS afconvert when it exists)
    f32 bpm;               // 0: estimated from the audio
    f32 offset_ms;         // the first beat's time in the file (ignored when the tempo is estimated: the estimate finds it)
    bool offset_given;
    f32 speed;             // the live game speed, 0.1 .. 1.0 (default 0.5)
    f32 audio_offset_ms;   // the output's latency: the feedback's early/late numbers subtract it
    s32 subdiv;            // 1: beats, 2: beats and half beats (default 2)
    s32 visual_lead;       // the play mode: the playback (the sim) runs this many ticks AHEAD of the highway's notes and the music (negative: behind);
                           // -TT_VISUAL_LEAD_MAX .. TT_VISUAL_LEAD_MAX (`--tt-visual-lead N`)
    bool turbo_shield;     // with Turbo-always: a hit on a shield counts for the hit-gated cancel too
    bool log;              // log every input and hit with its offset (development: $SM_TT_LOG, and with $SM_TT_PAD)
} TtConfig;

typedef enum TtMode { TT_LIVE, TT_PLAYBACK } TtMode;

#define TT_EVENTS 8
typedef struct TtEvent {
    s32 tick;              // the attempt's tick (World.tick - the attempt's first)
    s16 off;               // ticks from the nearest grid slot, rounded (negative: early)
    f32 ms;                // the same in ms of music time (the audio offset taken off for an input)
    u8 hit;                // 0 an input, 1 a hit
    char label[14];
} TtEvent;

typedef struct TtStats {
    u32 inputs, in3, in1;      // action inputs; within +-3 / +-1 ticks of a slot
    f64 in_abs_ms;
    u32 hits, h3, h1;          // hits that connected; likewise
    f64 hit_abs_ms;
    u32 streak, best_streak;   // consecutive hits within +-3
    u32 attempts, restarts, playbacks, kos;
} TtStats;

typedef struct TimingTest TimingTest;

// Decodes the music, estimates the tempo when none was given (the estimate is logged and shown as such). NULL with `err` filled on failure.
TimingTest *timingtest_create(const TtConfig *cfg, char *err, size_t errlen);
void timingtest_destroy(TimingTest *tt);

// P1's pad for the next step. Call once per match tick before fsession_step with the session in SESSION_MATCH; `live` is the player's pad, key_up /
// key_down the keyboard's equivalents of the D-pad. Before the countdown's GO the pad is neutral. The first tick after GO takes the attempt's snapshot.
// May restore the snapshot (D-pad down, a KO, the playback's start): then tt->restored is set (the caller refreshes its previous-state copy).
PadFrame timingtest_step(TimingTest *tt, FSession *s, PadFrame live, bool key_up, bool key_down);
// After fsession_step: hit timing (the victim's percent rose).
void timingtest_after(TimingTest *tt, const FSession *s);

// What the app runs from, valid after timingtest_step / _after.
bool timingtest_restored(const TimingTest *tt);        // the session was restored by the last step
bool timingtest_music_restart(const TimingTest *tt);   // the music starts again from 0 (a restart, the playback's start, the attempt's first tick)
f32 timingtest_speed(const TimingTest *tt);            // the game speed wanted now (live: the config's, playback: 1)
u32 timingtest_play_pos(const TimingTest *tt);        // the playback's tick (of timingtest_play_len), 0 live
f64 timingtest_media_s(const TimingTest *tt, const FSession *s);   // the music position of the session's current tick, seconds

// The music, decoded (stereo or mono s16): for the mixer. Owned by tt.
const s16 *timingtest_pcm(const TimingTest *tt, u32 *frames, u32 *rate, u32 *channels);

// The beat grid: ticks per beat, the first beat's tick (media ticks), and the nearest slot of a media tick (off: tick - slot, fractional).
f64 timingtest_tpb(const TimingTest *tt);
f64 timingtest_bpm(const TimingTest *tt);
f64 timingtest_first_beat_ms(const TimingTest *tt);
bool timingtest_estimated(const TimingTest *tt);
f64 timingtest_slot_offset(const TimingTest *tt, f64 media_tick);


// --- play mode: the playback as a rhythm chart ------------------------------------------------------------------------------------
// In PLAYBACK the recorded inputs are the NOTES and the player presses them again, judged by how close each press is to its note; the sim keeps
// consuming the recorded frames (the live inputs move nothing). The lanes (the rhythm mode's too, rhythm_take.h): A, B, X, Y, L, R, Z, STICK (a
// main-stick direction starting an action), CSTICK (a C-stick flick), DPAD (the rhythm mode's; the timing test's D-pad is its transport, never a
// note). One note per action-input edge, by the same edge logic as the timing feedback (button presses, triggers crossing 80, a stick crossing 64);
// releases are not notes. All thresholds and weights: the constants block at the top of
// timingtest.c (FRONTEND.md "The timing test").
// Stick directions. A stick edge's mask is the direction it crossed in, plus the neighbouring one when the stick is pushed diagonally enough (wiggle room); a
// stick note and a press match when their masks share a direction (pure R matches an R or an R-leaning-up note, not L or D). 0 on the other lanes.
enum { TT_DIR_R = 1, TT_DIR_L = 2, TT_DIR_U = 4, TT_DIR_D = 8 };
typedef enum TtLane { TTL_A, TTL_B, TTL_X, TTL_Y, TTL_L, TTL_R, TTL_Z, TTL_STICK, TTL_CSTICK, TTL_DPAD, TTL_COUNT } TtLane;
typedef enum TtJudgment { TTJ_NONE, TTJ_EXCELLENT, TTJ_GREAT, TTJ_GOOD, TTJ_MISS, TTJ_COUNT } TtJudgment;
#define TT_NOTES_MAX 4096
typedef struct TtNote {
    s32 tick;              // the recording's tick (the attempt's)
    u8 lane;               // TtLane
    u8 dirs;               // TT_DIR_* mask for STICK / CSTICK notes (0: not directional)
    u8 judgment;           // TtJudgment (TTJ_NONE: not judged yet)
    f32 off;               // the matched press's offset in ticks (negative: early); 0 for an unmatched miss
    s32 judged_at;         // the playback tick it was judged at
    f32 points;            // the score it added (its judgment's points times the combo multiplier then; 0 for a MISS)
    char label[10];        // the input's name (A, X, STICK R ...)
} TtNote;
typedef struct TtJudge {
    TtNote notes[TT_NOTES_MAX];
    s32 n;
    s32 counts[TTJ_COUNT];        // notes judged by judgment (index TTJ_*)
    s32 extras;                   // presses that matched nothing
    s32 combo, max_combo;
    f64 score;
    f64 acc_sum;                  // sum of the judgments' accuracy weights
    s32 judged;                   // notes judged so far
    bool finished;
    // the latest, for the popups
    s32 last_tick, last_note;     // the playback tick and the note (-1: none)
    s32 extra_tick;               // the latest extra press's tick (-1000: none), its lane
    u8 extra_lane;
} TtJudge;

// The chart of a recording: the notes in tick order (up to `max`). Returns the count.
s32 timingtest_chart(const PadFrame *rec, u32 nrec, TtNote *notes, s32 max);
// The visual lead: every note moved `lead` ticks later (earlier when negative), the notes that leave [0, len) dropped (a positive lead drops the
// recording's last `lead` ticks of notes, a negative one its first). Returns the new count.
#define TT_VISUAL_LEAD_MAX 60
s32 timingtest_chart_shift(TtNote *notes, s32 n, s32 lead, u32 len);
// The action edges of a pad frame against the last (the feedback's and the chart's one definition): lane and label of each; returns the count (up to 16).
typedef struct TtEdge { u8 lane; u8 dirs; char label[10]; } TtEdge;
s32 timingtest_edges(PadFrame prev, PadFrame cur, TtEdge out[16]);
// The judge: a pure state machine over a chart. A press (lane, tick: a float, the audio offset already taken off) is matched to the nearest unmatched note of its
// lane within TT_MAX_WINDOW ticks, or is an EXTRA; advance() makes MISSes of notes whose window has passed; finish() the rest. timingtest_judge_run does a whole run.
void timingtest_judge_init(TtJudge *j, const TtNote *notes, s32 n);
s32 timingtest_judge_press(TtJudge *j, s32 lane, u32 dirs, f64 tick, s32 now);   // the note matched, -1 for an extra
void timingtest_judge_advance(TtJudge *j, f64 tick, s32 now);
void timingtest_judge_finish(TtJudge *j, s32 now);
void timingtest_judge_kill(TtJudge *j, s32 ni, s32 now);   // note ni, if not judged yet, a MISS now (no press; the rhythm mode's dead notes)
f64 timingtest_max_window(void);   // TT_MAX_WINDOW: a note nobody pressed is a MISS on the first tick past note + this
typedef struct TtPress { f64 tick; u8 lane; u8 dirs; } TtPress;
void timingtest_judge_run(TtJudge *j, const TtNote *notes, s32 n, const TtPress *presses, s32 np);
f64 timingtest_accuracy(const TtJudge *j);       // 0..100: the weighted average over the notes judged so far (all of them once finished)
char timingtest_grade(const TtJudge *j);         // 'S' 'A' 'B' 'C' 'D'
char timingtest_grade_of(f64 accuracy);          // the grade of an accuracy (0..100)
f64 timingtest_judgment_weight(s32 judgment);    // a judgment's accuracy weight (0..1)
const char *timingtest_judgment_name(s32 judgment);
const TtJudge *timingtest_judge(const TimingTest *tt);   // NULL when no play mode has run since the last restart
bool timingtest_play_active(const TimingTest *tt);        // the highway is up (PLAYBACK)


// The play mode's highway (UI space) for judge j at tick idx (the note ticks' clock): lanes, notes, the judgment popup, combo and score.
void timingtest_draw_highway(const TtJudge *j, s32 idx, UiDrawList *dl);
// The rhythm mode's hold notes (rhythm_chart.h "HOLD NOTES" has the rules; RhPlay keeps one of these a note): its end tick, its state, its
// release's judgment, offset (ticks, + late) and when it was decided.
enum { TT_HOLD_NONE, TT_HOLD_WAIT, TT_HOLD_ON, TT_HOLD_DONE, TT_HOLD_AUTO, TT_HOLD_BROKEN, TT_HOLD_DROPPED };
typedef struct TtHold {
    f32 end;        // the song tick its hold ends (the note's tick + its length, whole ticks)
    u8 state;       // TT_HOLD_*: NONE a tap; WAIT its press not judged yet; ON pressed and held; DONE let go in the windows; AUTO held past the end;
                    // BROKEN let go too early; DROPPED its press a MISS
    u8 rel;         // the release's TtJudgment (EXCELLENT .. GOOD for DONE / AUTO; MISS for BROKEN / DROPPED; NONE before)
    f32 rel_off;    // the release's offset from the end, ticks (+ late; 0 for AUTO / DROPPED)
    s32 rel_at;     // the tick it was decided
    u8 stick;       // a stick hold (STICK / CSTICK: no release timing; DONE is "kept", rel EXCELLENT; rhythm_chart.h "STICK HOLDS")
} TtHold;
// The same with grid lines (the rhythm mode's beats and bars: song ticks, bar[i] nonzero for a bar line; may be NULL) and the hold notes
// (holds[i]: note i's; NULL: none): each a tail from its head to its end, lit while held, dimmed when broken or dropped; `last_rel`: the note
// whose release was decided last (its popup under the press's; -1 none).
typedef struct TtGrid { const f64 *tick; const u8 *bar; s32 n; const TtHold *holds; s32 last_rel; } TtGrid;
void timingtest_draw_highway_grid(const TtJudge *j, s32 idx, UiDrawList *dl, const TtGrid *grid);
f64 timingtest_highway_span(f64 *ahead);   // the ticks the highway shows behind the hit line (returned) and ahead of it
// The beat indicator, the status line and the feedback list (UI space), over the match.
void timingtest_overlay(const TimingTest *tt, const FSession *s, UiDrawList *dl);
// The attempt's summary (on a restart / the playback's end it is logged too).
void timingtest_report(const TimingTest *tt, FILE *f);

// The tempo and first beat of PCM (a spectral-flux-like onset envelope, an autocorrelation with a tempo prior, a comb for the phase): for tests.
bool timingtest_estimate_beat(const s16 *pcm, u32 frames, u32 channels, u32 rate, f64 *bpm, f64 *first_beat_ms);
