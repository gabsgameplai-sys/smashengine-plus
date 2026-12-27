// rhythm_chart.h — the rhythm mode's chart and its play rules (research/ui/rhythm_mode.md; FRONTEND.md "The rhythm mode"): pure, no SDL, no session.
//
// A chart is a song, a string of COMBO scenes at fixed song ticks, WHIFF events and NOTES. A scene's world is authored (its fighters' places and
// percents, both ports' pad scripts, a time remap); the player's presses never reach the sim: they are judged against the notes (the timing test's
// judge, timingtest.h), and a MISS on a note of a whiff event's span cuts to that event's whiff scene, which runs until the next combo scene starts.
// The combo scene's notes left after the cut are dead (MISSes that fire nothing).
//
// Clocks: every tick here is a SONG tick (60 a second of the song) unless it says scene tick.
//
// The chart file, format 3 (FRONTEND.md "The rhythm mode" has a worked example; formats 1 and 2 are read too, see below). A TOML subset: one `key = value` per line, except that an
// array ([ ... ]) may run over several lines; strings in double quotes, no escapes; `#` comments. Relative paths are from the chart's folder.
//   format = 3                    (missing: 1; a later format is refused. The studio writes 3 only when a note is a hold, else 2, so a chart
//                                 without holds still reads in builds from before holds; 4 only when the chart has contest areas)
//   notes = ["TIME LANE [HOLD]", ...]  the notes, at absolute times (the studio writes "1234.5ms A", "1300.0ms B 250.0ms"). Lanes A B X Y L R
//                                 Z STICK CSTICK DPAD; a stick lane has no direction (any motion is a hit: rhythm_take.h). HOLD (format 3): a
//                                 hold note's length, "Nms" (ms) or a number (ticks), > 0; none: a tap. A stick note may be a hold too
//                                 (since 2026-12-05: STICK HOLDS below; a gapless one is written ending exactly on the next note of its lane).
//                                 Format 2 refuses anything after the lane.
//   title = "..."                 music = "song.wav"              end = TIME (where the chart ends; default the last scene's start + 300)
//   song = "song:<id>"            the song it's for, as the rhythm studio names it (a theme library song, or "<theme folder>/<file>")
//   whiff_timing = "miss" | "fixed" (the default for every whiff event)
//   [match]    game = "melee", p1 / p2 = fighter ids, stage = a stage id or label, p1_costume / p2_costume (the command line's flags win)
//   [beats]    the beat map, one of:  bpm = 120 + offset_ms = 0 (beat 0's place in the music)  |  ms = [0, 500, 1001, ...] (every beat's place,
//              as tapped; past either end the nearest interval carries on). per_bar = 4 (the highway's bar lines; display only).
//   (A chart may have no scenes yet: the studio writes the beat map first. The rhythm mode needs one.)
//   [[scene]]  name, start = TIME, p1_x / p2_x (canonical units from the stage's middle; default -22 / 22), p1_percent / p2_percent,
//              p1 / p2 = pad scripts, remap = a time remap, notes = ["TIME LANE", ...] (the scene's notes, from its start),
//              sounds = ["FILE|T|IN|OUT|PORT|ID|MUTE", ...] (frozen clips, RhClip; the studio writes them)
//   [[whiff]]  name, p1 / p2 (pad scripts from the whiff's first tick), timing (overrides whiff_timing)
//   [[note]]   t = TIME, lane, whiff (an event's name: the note is in its span)
//   [[contest]] (format 4) a CONTEST AREA (research/ui/rhythm_fight.md §15): start = TIME, end = TIME (the span's end; default its finalize),
//              finalize = TIME (the SCORE-FINALIZED point: inside the span or at its end), blow = TIME (the CRITICAL-BLOW point: strictly after
//              finalize; the studio warns when it is less than RH_CONTEST_GAP_MS after it), ko = true | false (the blow may KO; default false).
//              Absolute times. Areas go in time order: each one's start at or after the previous one's end, each blow after the previous one's.
// Format 2: format 3 without holds. Format 1 (read, never written): lanes JUMP (read as X) and SHIELD (read as R), and a stick note's direction ("TIME LANE DIR", `dir = `) which
// is dropped. The studio writes format 2: its notes at the top level, the scenes' `notes` keys taken out (rh_chart_notes_text).
// A TIME: a number (song ticks), "N ms" / "Nms" (milliseconds of the music), or "Nb" (beat N of the beat map; fractions are fine: "4.5b").
// At the top level a time is absolute (beat 8, tick 240); inside a [[scene]] (its notes, its remap's song side) it is from the scene's start
// ("1b": one beat after the scene's start, wherever that falls). A note's time is rounded to the nearest tick.
// A pad script: a string "tick:BTNS[:sx[:sy[:cx[:cy]]]];..." or an array of "tick:BTNS[:...]" strings — from `tick` on (SCENE ticks: a pad
// script is sim input, not song time) the pad is that frame; BTNS letters A B X Y Z L R (lower case u d l r the D-pad), '-' none. Before its
// first entry the pad is neutral.
// A time remap: "song:scene;..." or an array of "song:scene" strings — a TIME from the scene's start to a scene tick, linear between points,
// slope 1 past the last (none: the identity). A scene tick that goes back is a rewind, one that stays a pause.
#pragma once
#include "fsession.h"
#include "timingtest.h"

#define RH_SCENES 32
#define RH_WHIFFS 32
#define RH_NOTES 4096
#define RH_PADEV 1024
#define RH_REMAP 32
#define RH_NAME 32
#define RH_BEATS 8192
#define RH_FORMAT 4        // the newest chart format this build reads (it writes 4 when the chart has contest areas, else 3 when a note is a hold, else 2)
#define RH_TAIL_TICKS 30   // a baked scene's sound runs on this long past its last tick (a cut fades it anyway)
#define RH_CLIPS 96        // a scene's frozen sound clips

typedef struct RhPadEv { u32 t; PadFrame pad; } RhPadEv;
typedef struct RhScript { RhPadEv ev[RH_PADEV]; s32 n; } RhScript;
typedef struct RhRemap { s32 song[RH_REMAP], scene[RH_REMAP]; s32 n; } RhRemap;

enum { RH_WHIFF_MISS = 0, RH_WHIFF_FIXED = 1 };

// A scene's frozen sound clip (the studio's: each game sound of a bake as its own audio, moved and trimmed): its WAV (relative to the chart's
// folder), the scene tick its first sample plays on (fractional: where the remap puts that song time), the part of it that plays (ms from
// its start; out 0: to its end), whose (port, -1 other), its sound id, muted.
typedef struct RhClip { char file[96]; f32 T, in_ms, out_ms; s8 port; u32 id; bool mute; } RhClip;

typedef struct RhScene {
    char name[RH_NAME];
    s32 start;              // song tick
    f32 x[2];               // the fighters' places (canonical units from the stage's middle), facing each other
    f32 percent[2];
    RhScript pad[2];
    RhRemap remap;
    RhClip clip[RH_CLIPS];  // `sounds`: the frozen clips; none: the scene's sound is what its inputs make (baked)
    s32 nclip;
} RhScene;

typedef struct RhWhiff {
    char name[RH_NAME];
    RhScript pad[2];        // from the whiff's first tick
    s32 timing;             // RH_WHIFF_MISS: the cut is on the miss's tick; RH_WHIFF_FIXED: at fixed_at
    s32 fixed_at;           // the song tick a FIXED cut happens: the span's last note's window closing (rh_chart_finish)
    s32 scene;              // the combo scene its span is in (rh_chart_finish; -1: no notes)
} RhWhiff;

enum { RH_NOTE_TOP = 0, RH_NOTE_SCENE = 1, RH_NOTE_TABLE = 2 };   // where a note was written: the top-level list, a scene's, a [[note]] table
// t: its song tick (rounded); ms: its exact time (ms of the song); lane: TtLane; whiff: the event's index, -1 none; hold_ms: a hold note's
// length (ms of the song; 0: a tap).
typedef struct RhNoteDef { s32 t; f64 ms; u8 lane, src; s16 whiff; f64 hold_ms; } RhNoteDef;

// A contest area (format 4, [[contest]]; research/ui/rhythm_fight.md §15): song ticks (rounded) and the times as written (ms of the song).
// The area's score per player: the points of its notes with times in [start, finalize] judged by the finalize tick (rhgame.h rhg_area_*);
// the winner is fixed at finalize and its fighter lands a critical blow on the loser's on `blow` (the rhythm fight's conductor, rhythmfight.h).
#define RH_CONTESTS 64
// The shortest finalize-to-blow gap the studio accepts without a warning: the conductor's planning time after the finalize point
// (rhythmfight.h RF_BLOW_PLAN, 24 ticks) plus the blow's own approach and startup (RF_BLOW_NEED, 40 ticks): 64 ticks (measured over the
// Melee roster: research/ui/rhythm_fight.md §15). A shorter gap still works, but its blow is planned in one go (a frame hitch) or missed.
#define RH_CONTEST_GAP_MS 1067.0
typedef struct RhContest {
    s32 start, end, finalize, blow;
    f64 start_ms, end_ms, finalize_ms, blow_ms;
    bool ko;
} RhContest;

// The match a chart plays ([match]; empty / -1: the default or the command line's).
typedef struct RhMatch { char game[16], fighter[2][32], stage[48]; s32 costume[2]; } RhMatch;

typedef struct RhChart {
    s32 format;
    char title[64];
    char music[1024];       // resolved against the chart's folder by rh_chart_load
    char song[256];         // the song it is for, as the rhythm studio names it: "song:<id>" (the library's) or "<theme folder>/<file>"
    s32 end;                // the song tick the chart ends
    s32 whiff_timing;
    RhMatch match;
    // the beat map: beat_ms (nbeat >= 2) or bpm and beat_offset_ms (bpm > 0); neither: no beat map (a time in beats is refused)
    f64 beat_ms[RH_BEATS];
    s32 nbeat;
    f64 bpm, beat_offset_ms;
    s32 per_bar;
    RhScene scene[RH_SCENES];
    s32 nscene;
    RhWhiff whiff[RH_WHIFFS];
    s32 nwhiff;
    RhNoteDef note[RH_NOTES];   // in time order after rh_chart_finish
    s32 nnote;
    RhContest contest[RH_CONTESTS];   // in time order
    s32 ncontest;
} RhChart;

// Parse a chart's text (rh_chart_finish included). 0, or -1 with err ("line N: ...").
int rh_chart_parse(RhChart *c, const char *text, char *err, size_t errlen);
// Read and parse a file; `music` made relative to its folder.
int rh_chart_load(RhChart *c, const char *path, char *err, size_t errlen);

s32 rh_script_parse(RhScript *s, const char *spec);   // returns the entries
PadFrame rh_script_at(const RhScript *s, u32 t);
s32 rh_remap_parse(RhRemap *r, const char *spec);
s32 rh_remap(const RhRemap *r, s32 local);             // the scene tick of a local song tick (floor)

bool rh_has_beats(const RhChart *c);
f64 rh_beat_tick(const RhChart *c, f64 beat);          // a beat's song tick (fractional beats between the map's; extrapolated past its ends)
f64 rh_tick_beat(const RhChart *c, f64 tick);          // the inverse
// The beat map's lines from song tick t0 to t1 (the highway's beat and bar lines, rhythm_highway.h): each beat's tick, bar[i] nonzero on a
// bar's first beat (per_bar, default 4). Returns how many (at most max; 0 without a beat map).
s32 rh_beat_lines(const RhChart *c, f64 t0, f64 t1, f64 *tick, u8 *bar, s32 max);
// A TIME (see the top) to an absolute song tick. `scene_start`: the scene's start tick for a time inside a scene, NULL at the top level.
// false with err on a bad time or beats with no beat map.
bool rh_time_parse(const RhChart *c, const char *s, const f64 *scene_start, f64 *tick, char *err, size_t errlen);

// The chart's text with its [beats] table replaced by c's beat map (bpm + offset_ms, or ms = [...]; per_bar), everything else as written: the
// comments just above the next table stay with it. No [beats]: the new one goes before the first table. Returns malloc'd text (NULL: no memory).
char *rh_chart_beats_text(const char *text, const RhChart *c);
// The chart's text with its notes replaced by `notes`: `format = 2` (`format = 3` when one is a hold), a top-level `notes = [...]`
// ("MS LANE" or "MS LANE HOLDms", time order), every
// scene's `notes` key taken out; [[note]] tables (whiff spans) and the rest as written. Pass the notes that aren't RH_NOTE_TABLE ones.
char *rh_chart_notes_text(const char *text, const RhNoteDef *notes, s32 n);

// The chart's text with its [[contest]] tables replaced by `a` (n of them, written in time order at the end of the file, times in ms), the
// rest as written; with any, `format` raised to 4 (a chart without contest areas keeps the format its notes gave it). For a format 2 or 3
// chart (the studio writes its notes first, rh_chart_notes_text: a format 1 chart's notes would read differently at 4). Returns malloc'd text.
char *rh_chart_contests_text(const char *text, const RhContest *a, s32 n);
// A contest area's problems, for the studio and the parser: NULL when fine, else a message (static). `gap_ms`: the shortest finalize-to-blow
// gap without a warning (RH_CONTEST_GAP_MS); *warn is set for a gap under it (a warning, not an error).
const char *rh_contest_check(const RhContest *a, f64 gap_ms, bool *warn);

// A [[scene]] table's key in the chart's text (scene: 0-based, in file order). get: its value as the parser sees it (a string's contents, an
// array's items joined with ';'); false when the scene or the key isn't there. set: the text with the key's value replaced (`value` as TOML,
// written as given: "[...]" may run over lines) or, when the scene lacks it, added after its last key; the rest of the file as written.
// Returns malloc'd text, NULL when there's no such scene (or no memory).
bool rh_chart_scene_get(const char *text, s32 scene, const char *key, char *out, size_t n);
char *rh_chart_scene_set(const char *text, s32 scene, const char *key, const char *value);
// A pad script as a TOML array ("t:BTNS[:sx:sy[:cx:cy]]" entries, `per_line` to a line; "[]" for none), from per-tick frames: an entry
// where the frame changes (the first against neutral). Buttons A B X Y Z L R and the D-pad (u d l r); the triggers' analog values aren't kept.
char *rh_script_toml(const PadFrame *frames, u32 n, s32 per_line);

s32 rh_scene_at(const RhChart *c, s32 t);              // the combo scene playing at song tick t (-1 before the first)
s32 rh_scene_end(const RhChart *c, s32 i);             // where scene i ends: the next one's start, or the chart's end

// --- play: the judge and the whiffs (a pure state machine over the song's ticks) -------------------------------------
// HOLD NOTES. A hold's press (its head) is judged as a tap's. Then its RELEASE: the lane let go (rh_play_release) within the release windows
// of the hold's end is judged by how far off it is (the windows below: EXCELLENT / GREAT / GOOD; + late); let go earlier than the end less the
// GOOD window, the hold is BROKEN (combo to 0, a 0 in the accuracy); still held at the end plus the GOOD window it completes by itself, as
// RH_REL_AUTO (holding past the end is fine). A judged release (auto too) adds one to the combo, as a note. A hold whose head was a MISS
// (unpressed, or pressed outside the GOOD window) is DROPPED: its release isn't judged and counts as a 0. A broken or dropped hold never cuts
// to a whiff (only a press MISS does). The accuracy and grade of a report count a hold's release as one more judgment (its weight: the
// press's for the tier; 0 for broken or dropped). The release windows are 1.5x the press windows (timingtest.c TT_WIN_*): a release is
// less precise than a press. In ticks (60 a second of the song):
#define RH_REL_EXCELLENT 3.0    // 50 ms
#define RH_REL_GREAT 6.0        // 100 ms
#define RH_REL_GOOD 10.5        // 175 ms; earlier than this before the end: broken; held past the end + this: done, as RH_REL_AUTO
#define RH_REL_AUTO TTJ_GOOD
// STICK HOLDS (a STICK / CSTICK note with a hold; the detector's stick holds, rhythm_take.h "Stick holds"). The head (the flick) is judged as
// a stick tap. Then the hold is KEPT while the stick stays within the play tolerance of the direction the flick settled at (stick.toml's
// play_hold_angle / play_hold_min, looser than recording's); there is no end timing. The detector's end of the hold (a release of the lane,
// at the time the stick left the tolerance, or the next flick's time when the player flicks on from the held place) before the hold's end
// less the GRACE window BREAKS it (BROKEN: as a button hold's, combo to 0, a 0 in the accuracy); at or after that, or still held at the end,
// it is KEPT (DONE with rel RH_STICK_KEPT: one judgment, no tiers, adds one to the combo, weighs as an EXCELLENT in the accuracy: keeping
// the stick there is all it asks). A missed head DROPS it (as a button hold's). The release of a stick hold comes before the press that
// ended it (the next flick), which is judged as its own note, on time. The grace window: RH_STICK_GRACE ticks, at most half the hold's
// length (so a short hold still asks for half of it). Held through, a stick hold is kept at its end (or once the detector's link window
// after end - grace has passed, whichever is later: rh_play_set_stick_link).
#define RH_STICK_GRACE 12.0     // 200 ms (a button hold breaks before end - RH_REL_GOOD, 175 ms)
#define RH_STICK_KEPT TTJ_EXCELLENT
typedef struct RhFire { s32 ev, at, scene; } RhFire;   // a whiff cut: event, song tick, the combo scene it breaks
typedef struct RhPlay {
    TtJudge judge;          // notes = the chart's, in order
    s32 whiff_ev;           // the whiff playing (-1 none), from whiff_at until its scene's end
    s32 whiff_at, whiff_scene;
    s32 pend_ev, pend_at;   // a FIXED whiff waiting for its tick (-1 none)
    s32 fired;              // whiffs cut to so far
    s32 dead;               // notes killed by whiffs
    TtHold hold[RH_NOTES];  // a note each (judge.notes' order; timingtest.h)
    s32 nhold;              // the hold notes
    s32 last_rel;           // the note whose release was decided last (-1 none): the highway's popup
    s32 dpad_pend_note;     // a D-pad hold let go inside the padding (-1 none): its release waits at dpad_pend until the padding has passed
    f64 dpad_pend;
    f64 dpad_pad;           // the D-pad padding, ticks (RH_DPAD_PAD_MS; rh_play_set_dpad_padding): a D-pad press this soon after the last is ignored
    f64 dpad_last;          // the last D-pad press taken (song tick)
    s32 dpad_ignored;       // D-pad presses ignored by the padding
    f64 stick_link;         // the detector's hold_link_ms in ticks (rh_play_set_stick_link; default 100 ms)
} RhPlay;
void rh_play_init(RhPlay *p, const RhChart *c);
// A press (lane, song tick with the audio offset taken off: a hit of rhythm_take.h's detector) at song tick `now`; an advance at every song tick (MISSes of notes
// whose window passed, a FIXED whiff that is due). Each returns true with *out when a whiff cut happens now.
// A D-pad press within the padding of the last D-pad press is ignored (no extra, it takes no note) and keeps a D-pad hold going.
bool rh_play_press(RhPlay *p, const RhChart *c, s32 lane, f64 tick, s32 now, RhFire *out);
bool rh_play_advance(RhPlay *p, const RhChart *c, s32 now, RhFire *out);
// A lane let go (song tick, the audio offset off, as a press's) at song tick `now`: the release of its hold being held, if any. A D-pad release
// inside the padding of the D-pad's press waits until the padding has passed (a D-pad press in it, ignored, keeps the hold going).
void rh_play_release(RhPlay *p, const RhChart *c, s32 lane, f64 tick, s32 now);
// The run over at song tick `now`: the notes not judged are MISSes (timingtest_judge_finish), a hold still held is let go now.
void rh_play_finish(RhPlay *p, s32 now);
void rh_play_set_dpad_padding(RhPlay *p, f64 ms);   // (rh_play_init sets RH_DPAD_PAD_MS; the studio and the rhythm mode set stick.toml's)
void rh_play_set_stick_link(RhPlay *p, f64 ms);     // (stick.toml's hold_link_ms; STICK HOLDS)
f64 rh_stick_grace(const RhPlay *p, s32 i);         // stick hold i's grace window, ticks
// The song tick the last note's judging is over (its press window, a hold's end + the release window): a chart's notes are done after it.
s32 rh_play_last_tick(const RhPlay *p);

// The whiff playing at song tick t (-1: the combo scene plays).
s32 rh_play_whiff(const RhPlay *p, const RhChart *c, s32 t);
s32 rh_lane_parse(const char *name);                   // TTL_* (format 1's JUMP and SHIELD too), -1 unknown

// A play's report (the rhythm studio's preview): its judgments by tier, accuracy, grade, max combo, extra presses, the timing of the notes
// hit (the mean offset, + late; the mean of its size; how many early / late by more than a millisecond), and the same per lane.
// Holds (button, trigger and D-pad holds; the stick holds apart in stick_*): how many, the releases by tier (rel_counts EXCELLENT .. GOOD, auto-completed ones in rel_counts[RH_REL_AUTO] too and counted in
// rel_auto), the broken and dropped ones, and the timing of the releases let go in the windows (mean offset from the end, + late; size;
// early / late by more than a millisecond).
typedef struct RhReport {
    s32 notes, judged, counts[TTJ_COUNT], extras, combo, max_combo;
    f64 accuracy, score;
    char grade;
    s32 hit, early, late;
    f64 mean_ms, mean_abs_ms;
    s32 holds, rel_counts[TTJ_COUNT], rel_auto, broken, dropped, rel_hit, rel_early, rel_late, dpad_ignored;
    s32 stick_holds, stick_kept, stick_broken, stick_dropped;   // the stick holds (not in holds / rel_* / broken / dropped above)
    f64 rel_mean_ms, rel_mean_abs_ms;
    struct { s32 notes, counts[TTJ_COUNT], hit; f64 mean_ms; } lane[TTL_COUNT];
} RhReport;
void rh_play_report(const RhPlay *p, RhReport *out);
