// rhgame.h — the Rhythm Game mode (theme "Rhythm Game", night only; FRONTEND.md "The Rhythm Game mode"; research/ui/rhythm_fight.md for the
// direction): a song select in place of the stage select, a match that plays the chosen song, and every player's presses judged against the
// song's chart. This file is the part with no window and no audio device: the track list, the per-player scoring, the judgment popups and the
// match clock's bookkeeping. rhgame_ui.c draws (the song select, the in-match overlay, the results); rhgsel.c is the wheel's physics;
// main.c and rhgpreview.c are the glue (the app's music path).
//
// WHAT IS NOT HERE: how the fighters behave. The match is handed the chart and the song clock (rhg_match_chart, rhg_match_song_f, rhg_match_started);
// whatever steers the fighters to the notes (the rhythm fight's conductor, rhythmfight.h) reads those and writes the pads at the one seam in
// main.c (look for RHG SEAM). Nothing here reaches the sim: judging is presentation and scoring only (local play; netplay would exchange
// judgments with their ticks, not pads: research/ui/rhythm_mode.md).
//
// THE LANE RULE. A chart's notes are on ten lanes (A B X Y L R Z STICK CSTICK DPAD: a button or a stick, rhythm_chart.h); a chart has no
// player column. In this mode every player plays the WHOLE chart, on the same lanes, each judged on their own (a player's presses never take
// another's notes): a versus score attack on one song. A CPU slot has no pad and no score.
//
// THE WINDOWS are the play mode's (timingtest.c TT_WIN_*; FRONTEND.md "The play mode"), reused whole: a press within 2 ticks of its note
// (33 ms) is EXCELLENT, 4 (66 ms) GREAT, 7 (116 ms) GOOD; matched beyond that up to 12 ticks (200 ms) it is a MISS, and a note nobody matched
// 12 ticks past is a MISS. Score 1000 / 700 / 400 / 0 times a combo multiplier 1 + min(combo, 40) / 20; accuracy 1 / .75 / .5 / 0 averaged
// over the notes; grade S >= 95 %, A >= 85, B >= 70, C >= 50, D.
#pragma once
#include "rhythm_chart.h"
#include "rhythm_take.h"
#include "timingtest.h"
#include "uidl.h"

#define RHG_PLAYERS 4        // SESSION_MAX_PLAYERS
#define RHG_MAX_TRACKS 64
#define RHG_POPUPS 8         // a player's judgment popups kept (older ones are dropped, they have long faded)
#define RHG_POPUP_LIFE 52    // frames a popup stays
#define RHG_PREVIEW_MS 12000 // a preview's default length

// --- the tracks ----------------------------------------------------------------------------------------------------
// A track is a chart with notes whose song is here: <content folder>/rhythm/<key>.toml, its song through the library (songs.toml) or the
// theme folder it names (rhythm_chart.h `song =`).
typedef struct RhgTrack {
    char key[64];            // the chart's file name without .toml
    char title[64], artist[64];
    char chart_path[512], song_path[512];
    char art_path[512];      // its picture (rhg_track_art): an image, a video (a frame of it) or the song file (its embedded cover); "" none
    s32 notes;               // the chart's notes
    f32 bpm;                 // the chart's beat map (0: none)
    s32 length_ms;           // the chart's end (its last note plus a tail when it names none); the song's own length once decoded (rhg_track_set_length)
    s32 first_ms;            // the first note
    s32 preview_ms;          // where the song select's preview starts: the busiest RHG_PREVIEW_MS of the chart, less a second of run-up
    f32 density;             // notes a second over the chart's span
    s32 stars;               // 1..5 from the density
} RhgTrack;
typedef struct RhgTrackList {
    RhgTrack t[RHG_MAX_TRACKS];
    s32 n;
    s32 skipped_empty;       // charts without notes
    s32 skipped_nosong;      // charts whose song isn't here
    s32 skipped_bad;         // charts that don't parse
} RhgTrackList;
// The charts of <content_dir>/rhythm/ that have notes and a song, by title. 0 tracks is a fine answer (the select shows its empty state).
void rhg_scan(RhgTrackList *l, const char *content_dir);
// A track's picture, the first that is here (2026-12-26, the player's "add thumbnail to the song select screen"): the library's `art`
// (songs.toml, `lib_art` relative to the content folder), an image beside the song with its name (.jpg .jpeg .png), a video beside it with its
// name (.mp4 .webm .mkv .mov: a frame a fifth of the way in), else the song file itself when it is MP3 or FLAC (its embedded cover, if it has
// one; songart.c). Only names are checked here (no file is read): the select draws its placeholder until a picture decodes.
void rhg_track_art(RhgTrack *t, const char *content_dir, const char *lib_art);
// Derive a track's numbers from its chart (rhg_scan's; for tests): notes, bpm, length, first, preview point, density, stars.
void rhg_track_from_chart(RhgTrack *t, const RhChart *c);
s32 rhg_stars_for_density(f32 notes_per_second);

// --- scoring -------------------------------------------------------------------------------------------------------
typedef struct RhgPopup {
    s32 born;                // the frame it appeared (the match's frame counter)
    u8 judgment;             // TTJ_EXCELLENT .. TTJ_MISS
    u8 lane;
    f32 off;                 // ticks, negative early
    u32 id;                  // the player's running count (stacking and drift)
} RhgPopup;

typedef struct RhgPlayer {
    bool on;
    s32 port;
    RhPlay *play;            // the judge (rhythm_chart.h): the chart's notes, this player's alone
    RhDetect det;            // this player's pad's hits
    u8 *seen;                // notes whose judgment has been turned into a popup
    s32 lo;
    s32 advanced;
    RhgPopup pop[RHG_POPUPS];
    s32 npop;                // popups pushed so far (the ring's head is npop % RHG_POPUPS)
} RhgPlayer;

typedef struct RhgReport {
    s32 port;
    s32 notes, judged, counts[TTJ_COUNT], extras, combo, max_combo;
    f64 accuracy, score;
    char grade;
} RhgReport;

// --- contest areas (research/ui/rhythm_fight.md §15; rhythm_chart.h RhContest) ----------------------------------------
// AN AREA'S SCORE, per player: the points (the mode's own, combo multiplier included) of the area's notes, those with times in [start,
// finalize], judged at or before the finalize tick; a note still open there doesn't count (the winner is fixed at that tick, and in netplay
// every peer can count the same judgments by their ticks). THE WINNER, fixed at the finalize tick:
// - two or more human players: the most points; equal points, the tighter timing (the smaller mean |offset| of the area's hits, to the
//   0.1 ms); still equal (both perfect to the tick, or nothing hit), a TIE: no critical blow ("DRAW" on the banner).
// - one human player (alone, or with a CPU slot: a CPU has no pad and no score; the old 1P map's "the computer's lane always hits" would
//   make the human lose every area): the human against a PAR, an accuracy on the area's notes (RHG_PAR_DEFAULT, studio.toml contest_par);
//   at or above it the human's fighter lands the blow, below it the other fighter does. An area with no judged notes: no blow.
#define RHG_PAR_DEFAULT 85.0F
#define RHG_HOUSE (-2)         // the winner when one human falls below the par: the other fighter (rhgmode.c)
#define RHG_TIE (-1)
#define RHG_BANNER_FRAMES 100  // the finalize banner stays this long
enum { RHG_WIN_POINTS, RHG_WIN_TIMING, RHG_WIN_TIE, RHG_WIN_PAR, RHG_WIN_UNDER_PAR, RHG_WIN_EMPTY };
typedef struct RhgAreaScore {
    f64 points;
    s32 notes;               // the area's notes ([start, finalize])
    s32 judged, hits;        // judged by the finalize tick (or now, before it); hit (EXCELLENT .. GOOD)
    f64 acc_sum;             // their accuracy weights
    f64 off_sum;             // their |offsets| (ticks)
} RhgAreaScore;
// Player `play`'s score in area a as of song tick `now` (the judgments made by min(now, finalize)).
void rhg_area_score(const RhPlay *play, const RhChart *c, const RhContest *a, s32 now, RhgAreaScore *out);
f64 rhg_area_accuracy(const RhgAreaScore *s);   // percent of the judged notes' weights (0 with none)
// The winner from the players' scores (human[i]: port i is a human player): a port, RHG_HOUSE or RHG_TIE; *rule: RHG_WIN_*.
s32 rhg_area_decide(const RhgAreaScore sc[RHG_PLAYERS], const bool human[RHG_PLAYERS], f32 par, s32 *rule);

typedef struct RhgMatch {
    RhChart *chart;
    RhgTrack track;
    RhgPlayer pl[RHG_PLAYERS];
    f32 latency_ms;          // the output's latency: taken off a press's time (the studio's calibrated latency_ms)
    RhStickCfg stick;
    f64 song_f;              // the song's clock now, in song ticks (60 a second; negative in the lead-in)
    s32 now;                 // floor(song_f)
    s32 frame;               // frames the match ran (popup ages)
    bool started;            // the clock is running (the countdown is over)
    bool ended;              // the chart's end has passed: judging is finished
    s32 end_tick;            // the song tick the run ends at
    // contest areas: each one's result once its finalize tick has passed (rhg_area_decide), and the frame it was decided (the banner)
    f32 par;                 // the one-human par (accuracy percent)
    bool area_done[RH_CONTESTS];
    s8 area_winner[RH_CONTESTS];
    u8 area_rule[RH_CONTESTS];
    f32 area_acc[RH_CONTESTS];   // (one human: its accuracy there, for the banner)
    s32 area_frame[RH_CONTESTS];
    s32 areas_decided;       // how many so far (the mode hands each one to the conductor once)
} RhgMatch;

// A match on a track: loads its chart (NULL, with err, when it can't). The players are off until rhg_match_player.
RhgMatch *rhg_match_create(const RhgTrack *t, f32 latency_ms, const RhStickCfg *stick, char *err, size_t errlen);
void rhg_match_destroy(RhgMatch *m);
void rhg_match_player(RhgMatch *m, s32 port, bool on);
// A step: the song clock `song_f` (song ticks; the audio's heard position, or a step's worth offline) and each player's pad this step. Judges
// the pads' hits at that clock (less the latency), advances the MISSes, ends the run when the chart does. Idempotent for a clock that goes
// nowhere. `start` the first call once the countdown is over (before it: nothing is judged).
void rhg_match_step(RhgMatch *m, f64 song_f, const PadFrame pad[RHG_PLAYERS]);
// A press by lane, at song tick `tick` (fractional; the latency already off) while the match is at song tick `now`: for tests and for the
// input path that has the pad's events stamped. Returns the judgment it made (TTJ_NONE: an extra or nothing).
s32 rhg_match_press(RhgMatch *m, s32 port, s32 lane, f64 tick, s32 now);
void rhg_match_finish(RhgMatch *m);   // the notes not judged are MISSes
void rhg_player_report(const RhgPlayer *p, RhgReport *out);
// The players in order of score, best first (ties: the lower port). Returns how many players are on.
s32 rhg_match_ranking(const RhgMatch *m, s32 *ports);
// The popups of a player, newest first, the live ones only (born within RHG_POPUP_LIFE of `frame`). Returns how many (at most max).
s32 rhg_player_popups(const RhgPlayer *p, s32 frame, const RhgPopup **out, s32 max);
const char *rhg_judgment_name(s32 j);   // "EXCELLENT" "GREAT" "GOOD" "MISS"
void rhg_judgment_color(s32 j, u8 rgb[3]);

// The seam for whatever steers the fighters (main.c RHG SEAM): the chart, the song clock, whether the song has started.
static inline const RhChart *rhg_match_chart(const RhgMatch *m) { return m->chart; }
static inline f64 rhg_match_song_f(const RhgMatch *m) { return m->song_f; }
static inline bool rhg_match_started(const RhgMatch *m) { return m->started; }
// A lane as a pad frame (the demo player, the tests): the button, or the stick pushed right.
PadFrame rhg_lane_pad(s32 lane);

// --- the pause's hold and the 3-2-1 after it (FRONTEND "The Rhythm Game's pause") ----------------------------------------
// The pause menu opens: the song stops and the chart with it, after song tick last_f (the last one judged; the World's step of that tick was
// cut off by the pause, and is taken on the tick the menu resumes on). Then the song starts again the countdown's length (RHG_RESUME_MS,
// the netplay gap's NETPLAY_RESUME_MS) before at_f = last_f + 1, and the match waits while it plays up to there with the 3-2-1 on screen:
// play goes on on the tick the song's clock is back at at_f, so the chart and the fight's beat grid (the match tick of song tick 0) are
// where the pause found them, and the player hears the beat for the countdown's length before the next press. Pure: the mode feeds the clock.
#define RHG_RESUME_MS 1500u
#define RHG_RESUME_TICKS 90   // (RHG_RESUME_MS at 60 a second)
enum { RHG_HOLD_NONE, RHG_HOLD_PAUSED, RHG_HOLD_RESUMING };
typedef struct RhgHold {
    u8 state;                // RHG_HOLD_*
    f64 at_f;                // the song tick play goes on at
    f64 from_f;              // where the song starts again (at_f less the countdown; negative: in the lead-in)
    u32 ticks;               // ticks of the countdown so far
    u32 left_ms;             // the countdown left (the digits)
} RhgHold;
void rhg_hold_pause(RhgHold *h, f64 last_f);
// The pause closed: the song tick the song starts again from.
f64 rhg_hold_resume(RhgHold *h);
// A tick of the countdown with the song's clock now: true while the match still waits. Done when the clock is within half a tick of at_f
// (the tick nearest it), or a second past the countdown's length when the clock won't get there (a stalled device).
bool rhg_hold_step(RhgHold *h, f64 song_f);

// --- the song select's wheel (rhgsel.c) ----------------------------------------------------------------------------
// One tick (1/60 s) of its physics and input. Pure: the caller feeds the pads, the mouse wheel and the drag.
typedef struct RhgSel {
    f32 pos;                 // the wheel's place in tracks (continuous; the selected track is round(pos) mod n)
    f32 vel;                 // tracks a second
    f32 tgt;                 // where it is heading (a whole track)
    s32 n;                   // tracks
    s32 sel;                 // the track nearest the wheel's place
    s32 settled;             // ticks the selection has stayed the same (the preview starts after a short one)
    bool dragging;
    f32 drag_y0, drag_pos0;  // the drag's start (UI units) and the wheel's place there
    f32 wheel_acc;           // the mouse wheel's notches not yet spent
    f32 drag_vel;            // the drag's velocity (tracks a second)
    u16 prev_buttons[RHG_PLAYERS];
    s8 prev_dir[RHG_PLAYERS];
    s32 hold[RHG_PLAYERS];   // ticks a direction has been held (auto-repeat)
    s32 chosen;              // the track picked (A, Enter, a click on the selected card): -1 none
    bool back;               // B / Escape
    u32 tick;
} RhgSel;
void rhgsel_init(RhgSel *s, s32 n, s32 start);
void rhgsel_step(RhgSel *s, const PadFrame pad[RHG_PLAYERS], const bool active[RHG_PLAYERS]);
void rhgsel_wheel(RhgSel *s, f32 notches);             // mouse wheel (positive: toward the next track)
void rhgsel_drag(RhgSel *s, bool down, f32 y, f32 pitch);   // a drag at y (UI units): down starts / continues, !down lets go (a fling keeps its momentum)
void rhgsel_move(RhgSel *s, s32 delta);                 // keys: that many tracks
void rhgsel_pick(RhgSel *s);                            // Enter / click: the selected track
void rhgsel_goto(RhgSel *s, s32 track);                 // a click on a card
// Whether the song select's preview may be heard now (rhgmode.c rhgm_watch, before every session tick and once a frame; anything else stops it,
// with a decode in flight abandoned): the select is open, the mode is on for this session (the room's theme the Rhythm Game's, the local
// session, not netplay or a replay), the session is in its stage phase with no popup over it, nothing covers it (the shell's pages, a pause
// of the app), and the select's own step ran within the last two session ticks (else something else took the stage phase's step).
typedef struct RhgSelHere {
    bool open, active, stage_phase, popup, covered;
    u64 tick, seen_tick;     // the session's tick now, and the tick the select last stepped
} RhgSelHere;
bool rhgsel_heard(const RhgSelHere *h);
// Where the card for a wheel offset sits (offset: tracks from the wheel's place, continuous): the arc the wheel spins on.
typedef struct RhgCard { f32 x, y, w, h, deg, alpha, scale; } RhgCard;
RhgCard rhgsel_card(f32 offset, s32 n);

// --- drawing (rhgame_ui.c) -----------------------------------------------------------------------------------------
// The song select: the wheel, the selected track's panel, the preview's meter. `tracks` may be empty (the empty state). `phase_t`: ticks since
// it opened (the entrance), `previewing`: the preview is playing now.
void rhg_draw_select(UiDrawList *dl, const RhgTrackList *tracks, const RhgSel *s, bool previewing, const char *folder);
// The in-match overlay: the note highway (rhythm_highway.h, a view a player; the chart's notes scrolling by lane), every player's score strip and popups near their HUD panel,
// the countdown and the song's progress. `slot_x[port]`: the centre of the port's HUD panel in UI units (< 0: the port isn't playing).
void rhg_draw_match(UiDrawList *dl, const RhgMatch *m, const f32 slot_x[RHG_PLAYERS], const char *const name[RHG_PLAYERS], f32 ui_x0, f32 ui_x1);
// The results: every player's grade, score, accuracy, combo and judgment counts, the winner first.
void rhg_draw_results(UiDrawList *dl, const RhgMatch *m, f32 t);
