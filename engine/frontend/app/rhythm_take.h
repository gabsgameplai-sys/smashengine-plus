// rhythm_take.h — the rhythm mode's hits and the charts' TAKES (FRONTEND.md "The rhythm studio", "Recording takes"): pure, no SDL, no session.
//
// One definition of a HIT on the ten lanes (A B X Y L R Z STICK CSTICK DPAD: TtLane, timingtest.h), used for judging play (rhythm.c) and for
// recording takes (the rhythm studio's record mode). Buttons and the D-pad are presses; L and R a click or the analog crossing the trigger
// threshold (one press either way); the sticks have no directions: a stick hit comes from MOTION (see RhStickCfg).
//
// The stick rule. Each stick's motion has a START (the anchor) and a hit is the stick getting `travel` away from it, out of the `neutral` circle,
// moving outward (the motion points away from the centre where it is); one hit per motion. The start is
//   - where the stick RESTS: while it has moved less than `rest_radius` over the last `rest_ms`, the start follows it (a slow drift never
//     builds up travel), and
//   - where it TURNED BACK: once it is `reverse` back from the farthest point of the motion, that point starts a new one.
// So a flick out is one hit and its spring back to the centre none (it moves inward and ends in the neutral circle); left, hold, right is two
// (the hold rests, the move right is a new motion that ends outside the circle); left-right-left fast is three (each turn starts a motion);
// a drift is none (it rests all the way); jitter at the centre is none (no travel, inside the circle).
//
// A TAKE: one play-along recording of a song's hits, in SONG time (ms of the song at 1x, whatever speed it was played at), saved beside the
// chart as <chart>.takes/<n>.toml (rh_take_text). Several takes combine into a proposal (rh_combine) that the studio shows for the user to
// accept or edit.
#pragma once
#include <stddef.h>

#include "pad.h"
#include "timingtest.h"

#define RH_LANES TTL_COUNT

// A lane's name in a chart or take ("A" .. "DPAD"); rh_lane_parse (rhythm_chart.h) is the inverse.
const char *rh_lane_name(s32 lane);

// --- the hit detector --------------------------------------------------------------------------------------------------------------
// The tunables, in one place: these defaults, then <content folder>/rhythm/stick.toml (the studio's "Stick feel" panel writes it), then
// $SM_RH_STICK ("travel=0.5,neutral=0.3"). Distances are in full stick throws (1 = centre to the rim, 127 on the pad), times in ms of the
// player's own time (wall time: a 0.8x take rests as long as a 1x play).
typedef struct RhStickCfg {
    f32 travel;        // 0.45: the distance from the motion's start a hit needs
    f32 neutral;       // 0.35: the centre's circle: a hit ends outside it (a return to the centre is never a hit)
    f32 rest_ms;       // 50:   the stick rests when it moved less than rest_radius over this long (and the motion's start follows it)
    f32 rest_radius;   // 0.08  (together they are the slowest motion that counts: 1.6 throws a second by default)
    f32 reverse;       // 0.25: turning back this far from the farthest point starts a new motion there
    f32 trigger;       // 80:   L / R analog (0..255) that counts as a press, the same press as the click
    f32 dpad_merge_ms; // 60:   the D-pad PADDING (RH_DPAD_PAD_MS): a new D-pad direction this soon after the D-pad's last hit is that hit (see below)
    // stick HOLDS (see "Stick holds" below): the tolerance a held stick stays in, recording takes (hold_*) and judging (play_hold_*, looser)
    f32 hold_angle;      // 25:  degrees off the direction the flick settled at
    f32 hold_min;        // 0.5: the least deflection (throws) that is still held out
    f32 play_hold_angle; // 40:  judging's (RhDetect.judging)
    f32 play_hold_min;   // 0.35
    f32 hold_link_ms;    // 100: a stick hit this soon after the stick left its hold ends the hold at that hit (gapless: a flick on from the held place)
} RhStickCfg;
// The D-pad padding. The D-pad is one lane, but one thumb press can send several directions at once or a few ms apart (a diagonal, a roll
// from one direction to the next, a press that bounces), which would read as several presses. So a new D-pad direction within the padding
// of the D-pad's last hit (its press's time), the D-pad still held or released since, is no new hit: the hit's hold goes on (a take's
// hold, rh_take_feed_at; a hold note's, rh_play_press). The same value pads the chart (D-pad notes closer than it are one: rh_notes_merge_dpad)
// and the judge (a D-pad press within it of the last is ignored: RhPlay). Default from the player's takes (2026-12-05, 388 D-pad hits in
// five takes of one song, the D-pad merge then 40 ms while held): the gaps between D-pad hits form a cluster at 15..57 ms (48 of them; holds of
// 8..9 ms before the next direction: bounces and rolls, and slides held 55 ms into the next direction), a gap at 60..120 ms (17, sparse),
// then the deliberate repeats from 120 ms on (16ths at that tempo); the fastest deliberate repeats on a face button were 64..90 ms (B). 60 ms
// merges the cluster and keeps every deliberate repeat seen.
#define RH_DPAD_PAD_MS 60.0F
// Stick holds. Every stick hit starts a HOLD of that stick: the flick SETTLES (until the stick rests or RH_STICK_SETTLE_MS after the hit; the
// direction it settles at is the hold's), then the hold lasts while the stick stays within `hold_angle` of that direction and at least
// `hold_min` out. A spring back while it settles (the stick turning back by `reverse`, or into the `neutral` circle) ends it there: a flick
// and let go is a short hold, a tap in the chart. It ENDS:
//   - at the next hit of that stick (in the same sample, before the hit: the end is the next hit's time exactly, so flick, hold, flick on is
//     gapless), including a hit within `hold_link_ms` after the stick left the tolerance (the flick on from the held place leaves it before
//     it travels far enough to hit: the end is still that hit's time);
//   - else where the stick left the tolerance (back toward the centre, or drifted off), decided once the stick rests outside it or
//     hold_link_ms has passed; back inside the tolerance before then, the hold goes on.
// The detector reports the end as a release of the STICK / CSTICK lane (RhDetect.released, at rh_detect_release_ms: the end, which can be up to
// hold_link_ms before the sample that decided it). Recording uses hold_angle / hold_min; judging (RhDetect.judging) the looser play_* pair.
// Defaults (no raw stick samples were kept in the player's takes, so from the pad's geometry): the GameCube stick's gate has notches every
// 45 degrees, a stick held against the gate rattles a few degrees, and a neighbouring notch is 45 degrees off; 25 keeps the rattle and a roll
// along the gate edge inside, and a move to the next notch (which is a hit: `travel` 0.45 is 26 degrees round the rim) outside. 0.5 is past
// the neutral circle and well under a held stick's 0.8..1.0 (a spring back passes it in a few ms). Judging allows 40 degrees (still under
// a notch) and down to the neutral circle. hold_link_ms 100: a flick from one gate position to another takes 2..4 frames (33..67 ms); the
// player's consecutive hits of a stick (2026-12-05, 3998 in the takes of 4 songs) are never closer than 7 ms, 3 % closer than 50 ms.
#define RH_STICK_SETTLE_MS 100.0
RhStickCfg rh_stick_default(void);
// "key = value" lines or "key=value,key=value": the keys above. Returns the keys set; unknown keys are skipped.
s32 rh_stick_apply(RhStickCfg *c, const char *text);
char *rh_stick_text(const RhStickCfg *c);   // the stick.toml text (malloc'd)
// Defaults, the file (when `path` is readable), then $SM_RH_STICK.
RhStickCfg rh_stick_load(const char *path);

// Samples (rh_detect_feed) are the pad at a time, at any rate. Polled samples (one a display frame) are the pad as it is then; a source that
// sends only CHANGES (the timestamped input events: input.h "Time-stamped samples") is set with RhDetect.changes: the pad held each sample
// until the next, so before a new sample the stick's held place is judged at the new sample's time (a stick that sat still for rest_ms
// before it moved rested there, though no sample came while it sat). The history covers rest_ms at up to RH_HIST samples in that span
// (1 kHz events: 256 ms); past that a stick never counts as resting.
#define RH_HIST 256
// "No song time" for the song-ms fields that may be negative (the lead-in: song time runs from -lead_in before the song's 0).
#define RH_MS_NONE (-1e18)
#define RH_MS_SET(x) ((x) > -1e17)
typedef struct RhStickState {
    f32 ax, ay;        // the motion's start
    f32 fx, fy;        // its farthest point so far
    bool fired;        // the motion has hit
    f32 hx[RH_HIST], hy[RH_HIST];
    f64 ht[RH_HIST];
    s32 hn, hi;        // samples kept, the next slot
    bool rested, turned;   // this sample: the motion's start followed a resting stick / a turn back started a new motion
    // its hold (Stick holds above): phase RH_SH_*, the direction (rx, ry: the settled place), the hit's time, when it left the tolerance
    u8 hphase;
    f32 rx, ry;
    f64 ht0, hleft;
} RhStickState;
enum { RH_SH_NONE, RH_SH_SETTLE, RH_SH_HOLD, RH_SH_LEFT };
typedef struct RhDetect {
    RhStickCfg cfg;
    RhStickState st[2];   // main stick, C-stick
    PadFrame prev;
    bool primed;
    bool changes;         // the samples are changes (an event source), each held until the next: see RH_HIST
    f64 dpad_t;           // the last D-pad hit's time
    f64 last_ms;          // the newest sample's time (a sample older than it is taken at it: two sources' events may cross by a pump)
    f64 hold_from[RH_LANES];   // (a take's holds, rh_take_feed_at: the song ms of the take's note whose press is still held; RH_MS_NONE none)
    f64 dpad_note;        // (a take's: the song ms of its last D-pad note, whose hold a merged direction reopens; RH_MS_NONE none)
    // the newest sample's other changes (rh_detect_feed sets them each sample): the press lanes released (bit 1 << lane: rh_lane_held true
    // before, false now) and a new D-pad direction merged into the last D-pad hit by the padding (no hit, the D-pad held again)
    u16 released;
    bool dpad_merged;
    bool judging;         // stick holds against the play tolerance (play_hold_angle / play_hold_min), else the recording one
    f64 stick_rel_ms[2];  // a stick hold's end when its lane is in `released` (the sample's time or earlier: rh_detect_release_ms)
} RhDetect;
typedef struct RhLaneHit { u8 lane; f64 ms; } RhLaneHit;
// A pad's state at an instant (ns on SDL's clock): a time-stamped change (input.h InputStamped), for the studio and the rhythm mode.
typedef struct RhPadSample { u64 ns; PadFrame pad; } RhPadSample;
void rh_detect_init(RhDetect *d, const RhStickCfg *cfg);
// The pad at time `ms` (increasing: an older one counts as at the newest; any rate, irregular too). Writes the hits it makes (up to RH_LANES, all at `ms`); returns the count. The first sample only
// primes it (buttons already held and the stick's place make no hit).
s32 rh_detect_feed(RhDetect *d, PadFrame pad, f64 ms, RhLaneHit out[RH_LANES]);
// When the lane in d->released was let go: the newest sample's time, or a stick hold's end (which can be earlier: Stick holds above).
f64 rh_detect_release_ms(const RhDetect *d, s32 lane);
// No new sample by time `ms` (a source of changes only sends none while the pad is still): a stick hold that left its tolerance longer
// than hold_link_ms ago ends (where it left). Sets d->released (the sticks only; dpad_merged off); true when one ended. Call it once a frame
// on a detector fed by changes, so a hold's end isn't left waiting for the next change.
bool rh_detect_idle(RhDetect *d, f64 ms);
// One stick alone (x, y in throws): true when this sample is a hit. `held`: the stick held its last sample until now (RhDetect.changes).
// (rh_detect_feed's; for tests.)
bool rh_stick_feed_held(RhStickState *s, const RhStickCfg *c, f32 x, f32 y, f64 ms, bool first, bool held);

// --- takes ---------------------------------------------------------------------------------------------------------------------------
// A take's hit: its song ms, its lane, and how long it was held in song ms (the release's song time less the press's, from the same pad
// samples; a stick hit's: its stick hold, above; a hold still going when the recording stops is cut there). hold_ms 0: none recorded (a take
// from before holds were kept; stick hits before 2026-12-05). A stick hold that ended at the next hit of its stick ends exactly there:
// rh_take_linked.
typedef struct RhTakeNote { f64 ms; u8 lane; f64 hold_ms; } RhTakeNote;
typedef struct RhTake {
    s32 id;               // its file's number
    f32 speed;            // the speed it was played at (0.5 .. 1.0)
    f32 latency_ms;       // the output latency taken off its hits
    char date[32];        // "2026-12-03 14:05"
    char timing[24];      // how its hits were timed (input_timing_key: "events", "adapter", "router", "frame"; "" unknown: older takes)
    RhTakeNote *note;     // song ms, in order (negative: before the song's start, recorded in the lead-in)
    s32 n, cap;
    f64 min_ms;           // (recording only, not in the file) hits earlier than this song ms are dropped: 0, the song's start; a recording
                          // started in the lead-in sets its start (less the latency), so the lead-in's hits are kept with negative times
} RhTake;
void rh_take_free(RhTake *t);
bool rh_take_add(RhTake *t, f64 ms, u8 lane);   // kept in order
bool rh_take_add_hold(RhTake *t, f64 ms, u8 lane, f64 hold_ms);
// True for the lanes whose notes can be holds: every lane (the sticks too since 2026-12-05: a stick hold, above). `held`: a press lane held
// in `pad` (a trigger: its click or its analog at or past cfg->trigger; the D-pad: any direction); false for the sticks, whose holds the
// detector follows over time.
bool rh_lane_holdable(s32 lane);
bool rh_lane_held(PadFrame pad, s32 lane, const RhStickCfg *cfg);
// Take note i is a stick hold that ended at the next hit of its stick (its end within RH_LINK_TOL_MS of that note: the take file keeps 0.1 ms).
#define RH_LINK_TOL_MS 0.25
bool rh_take_linked(const RhTake *t, s32 i);
int rh_take_parse(RhTake *t, const char *text, char *err, size_t errlen);   // 0, or -1 with err
char *rh_take_text(const RhTake *t);                                        // malloc'd

// The song time of a hit: the song's clock (its heard position, ms) at the moment, less the output latency — `latency_ms` of the player's time,
// in which the song moves `speed` times as far. So a hit on what is heard at 0.8x lands where that sound is in the song at 1x.
f64 rh_take_song_ms(f64 clock_ms, f32 latency_ms, f32 speed);
// The song's clock started from song ms `from` at player time `t0` (ms) at `speed`: its position at player time `t`.
f64 rh_take_clock(f64 from, f64 t0, f32 speed, f64 t);

// --- the lead-in ---------------------------------------------------------------------------------------------------------------------
// Song time may run negative: a play, a recording or a preview started from the song's beginning starts its clock at -lead_in ms, and the
// song's audio starts when the clock reaches 0 (app_audio_rhythm_song with a negative start: silence first, its frame 0 on the output's
// sample count). One setting for the studio and the rhythm mode: `lead_in_ms` in <content folder>/rhythm/studio.toml (0..10000; default
// RH_LEAD_MS: the player's "like 3 secs to the beginning ... so i can hit the first notes"; the highway's lookahead is 2.1 s, so the first
// notes scroll in before the song starts).
#define RH_LEAD_MS 3000.0
#define RH_LEAD_MAX_MS 10000.0
// Where a start from song ms `from` begins: from the beginning (from within 0.5 ms of 0) at -lead_ms; a negative `from` (a playhead in the
// lead-in) as it is, but not before -lead_ms; later than 0 as it is.
f64 rh_lead_start(f64 from, f64 lead_ms);
// The output frames before a song started at song ms `start_ms` (< 0) at `pitch` begins: its silence, at `rate` output frames a second.
u64 rh_lead_frames(f64 start_ms, f32 pitch, u32 rate);
// lead_in_ms from a studio.toml text (NULL or missing: RH_LEAD_MS), clamped to 0..RH_LEAD_MAX_MS.
f64 rh_lead_parse(const char *text);
// latency_ms from a studio.toml text (the studio's latency field, set by hand or by its "Calibrate...": the output's latency taken off every
// hit, as --audio-offset-ms). False when the text has none (NULL too); clamped to the field's range.
#define RH_LATENCY_MIN_MS (-200.0F)
#define RH_LATENCY_MAX_MS 300.0F
bool rh_latency_parse(const char *text, f32 *out);

// --- the song clock against the wall clock -------------------------------------------------------------------------------------------
// Input events are stamped on the wall clock (SDL_GetTicksNS: SDL's event timestamps, the adapter's report times, the router's packet
// times, all ns on one clock); the song's position is the audio output's heard position, read once a frame. RhClock relates them: each
// reading of the heard position is taken together with the wall time it was read at, and the map is the straight line through the last
// RH_CLOCK_N readings (about a second; least squares: the heard position steps with the output's blocks, which the fit averages out), with
// its slope (the song's rate against the wall: `speed`, as the output really runs, e.g. a dummy driver's 2 % slow clock) kept within +-5 %
// of `speed`. Until the first reading the start (the transport set it) is the line; until RH_CLOCK_MIN, the readings' mean and `speed`. A reading more than
// RH_CLOCK_SNAP_MS off the line starts it again there (a stall or a seek). So a hit's song time is the song's position at its event's
// instant, not at the frame that read it: rh_clock_at(event ns), less the latency (rh_take_song_ms).
#define RH_CLOCK_N 64
#define RH_CLOCK_MIN 8
#define RH_CLOCK_GAP_MS 8.0   // (readings kept this far apart at least: the RH_CLOCK_N span half a second or more at any frame rate)
#define RH_CLOCK_SNAP_MS 60.0
typedef struct RhClock {
    bool on;
    f32 speed;
    u64 ns0;                                // the start's wall time (readings are kept as ms from it)
    f64 t[RH_CLOCK_N], h[RH_CLOCK_N];       // the readings (wall ms from ns0, heard song ms)
    s32 n, next;
    f64 tm, hm, rate;                       // the line: song hm at wall tm (ms from ns0), `rate` song ms per wall ms
    f64 last_t;                             // the newest reading's wall ms
} RhClock;
// Started (or seeked): song ms `song_ms` at wall `ns`, playing at `speed`.
void rh_clock_start(RhClock *c, f64 song_ms, u64 ns, f32 speed);
// A reading: the heard position `heard_ms`, read at wall `ns` (both together; ns increasing).
void rh_clock_observe(RhClock *c, f64 heard_ms, u64 ns);
// The song's position at wall `ns` (an event's time: before or after the last reading, by up to 200 ms).
f64 rh_clock_at(const RhClock *c, u64 ns);

// One pad's sample (ns on SDL's clock) into a take: `d` (that pad's own detector: several pads record into one take, each with its own, so
// one's stick motion never meets another's) makes its hits, and each goes into `t` at the song time `c` gives its instant less the take's
// latency (rh_take_song_ms; before t->min_ms: dropped). `t` NULL: the hits only. Returns the hits (written to `out`).
s32 rh_take_feed(RhTake *t, RhDetect *d, const RhClock *c, PadFrame pad, u64 ns, RhLaneHit out[RH_LANES]);
// The same at a sample time `ms` (the detector's clock), with `song` giving a time's song ms (the latency already off; under t->min_ms:
// before the recording, dropped).
// It keeps the holds too: a hit going into `t` is held open (d->hold_from; a stick hit always: its stick hold), and the release (the
// detector's, at rh_detect_release_ms) sets its hold_ms.
s32 rh_take_feed_at(RhTake *t, RhDetect *d, PadFrame pad, f64 ms, f64 (*song)(void *u, f64 ms), void *u, RhLaneHit out[RH_LANES]);
// rh_detect_idle on a take's detector: a stick hold it ends closes in `t` (song: as rh_take_feed_at's). Returns 1 when one ended (d->released).
s32 rh_take_idle(RhTake *t, RhDetect *d, f64 ms, f64 (*song)(void *u, f64 ms), void *u);
// The holds still open in `d` cut at song ms `song_ms` (the recording stopped), closed.
void rh_take_close_holds(RhTake *t, RhDetect *d, f64 song_ms);

// --- hold notes from takes -------------------------------------------------------------------------------------------------------------
// The HOLD THRESHOLD: a take hit held at least this long becomes a hold note when it goes into the chart; shorter, a tap. The studio's
// "hold >=" field (saved in <content folder>/rhythm/studio.toml as hold_min_ms). Default from the player's takes (2026-12-05, 1032 held hits
// in one take): the taps' holds cluster under 150 ms (median 113 ms), the deliberate holds at 300..450 ms, and 225..300 ms is the trough
// between them (34 of 1032); 250 ms is in it, and an 8th note or longer from 120 BPM down.
#define RH_HOLD_MIN_MS 250.0
// A hold from the lengths several takes held one note (`n` of them, ms; 0 for a tap): more than half of them `min_ms` or more, the median
// of all of them; else 0 (a tap). min_ms <= 0: always 0. (One take: its length when it's past the threshold.)
f64 rh_hold_decide(const f32 *holds, s32 n, f64 min_ms);
// D-pad notes closer than `pad_ms` to the one kept before them are merged into it (dropped; a hold of theirs reaching further extends the
// kept note's, which becomes a hold when it was a tap only if that reaches min_hold_ms or more). `v` sorted by time; returns the new count, and the
// notes merged in *merged (may be NULL).
s32 rh_notes_merge_dpad(RhTakeNote *v, s32 n, f64 pad_ms, f64 min_hold_ms, s32 *merged);
// Gapless stick holds: each stick hold v[i] with linked[i] set ends at the next note of its lane (its hold made that note's time less its own),
// when that note's time is within `tol` ms of the hold's end (tol < 0: wherever it is, as long as it is later). `v` sorted by time; returns
// the holds changed.
s32 rh_notes_link(RhTakeNote *v, s32 n, const u8 *linked, f64 tol);

// --- combining takes -----------------------------------------------------------------------------------------------------------------
typedef struct RhCombineCfg {
    s32 min_takes;        // a note needs this many of the takes (one note each) within ...
    f64 win_ms;           // ... +- this of their mean (on the same lane)
    s32 snap_div;         // 0: at the mean; N: snapped to the beat map's grid of N per beat
    f64 hold_min_ms;      // the hold threshold (rh_hold_decide over the agreeing takes' holds); 0: every note a tap
} RhCombineCfg;
// A combined note's votes: how long each agreeing take held it (ms, 0 a tap; up to RH_VOTES of them), so the hold can be decided again at
// another threshold without combining again (rh_hold_decide).
#define RH_VOTES 16
// `linked`: how many of them were stick holds that ended at their take's next hit of that stick (rh_take_linked); with more than half of
// the votes linked a stick hold note ends at the next proposed note of its lane (rh_notes_link: gapless).
typedef struct RhCombineVotes { s32 n; f32 hold[RH_VOTES]; s32 linked; } RhCombineVotes;
// The notes `n` takes agree on, in time order (then lane), up to `max`; returns the count. Per lane, from the earliest note not yet used: its
// window gathers each take's nearest unused note within win_ms of the mean (twice, the mean moved each time); with min_takes or more takes in
// it they become one note at their mean, else the earliest is dropped and the next tried. Snapped notes that land together on a lane are one.
// Each note's hold_ms: rh_hold_decide over its votes at cfg->hold_min_ms; a stick hold most of whose votes were linked then ends at the next
// note of its lane (rh_notes_link). rh_combine_votes also writes each note's votes (`votes[i]` for out[i]; may be NULL).
s32 rh_combine(const RhTake *const *takes, s32 n, const RhCombineCfg *cfg, const f64 *beats, s32 nbeats, RhTakeNote *out, s32 max);
s32 rh_combine_votes(const RhTake *const *takes, s32 n, const RhCombineCfg *cfg, const f64 *beats, s32 nbeats, RhTakeNote *out, RhCombineVotes *votes, s32 max);
// A time snapped to the grid of `div` per beat of the beat map (beat times in ms, increasing; past either end the nearest interval carries
// on). Fewer than two beats or div < 1: as it is.
f64 rh_grid_snap(const f64 *beats, s32 n, s32 div, f64 ms);

// --- latency calibration ---------------------------------------------------------------------------------------------------------------
// The rhythm studio's "Calibrate..." (FRONTEND.md "The rhythm studio", the latency field): a metronome plays as the studio's song (its clicks
// rendered into the song's own samples at known song ms, so a click is on the song clock exactly as a note of a real song is) and the player
// taps on each click. A tap's time is taken exactly as a take's hit is (the pad's sample time, or a key's event time, on the song's heard
// clock: rh_clock_at), with nothing taken off; its OFFSET is that less its nearest click's song ms (+ late). At 1x the median offset is the
// latency field's quantity: the ms of the player's time between the heard clock reaching a sound and the tap landing on it (the output's
// latency past the queue the heard clock already counts, plus the pad's and the player's own), which rh_take_song_ms takes off every hit.
// Sign: positive = the taps land late = the sound reaches the player late; a take recorded with it has its hits moved that much earlier.
#define RH_CAL_MAX 128
typedef struct RhCalib {
    f64 first_ms, beat_ms;   // the clicks: song ms first_ms + k * beat_ms (k >= 0)
    s32 count_in;            // clicks 0 .. count_in-1 are the count-in: taps nearest them are ignored
    s32 want;                // good taps that finish it (rh_calib_done)
    s32 n;                   // taps kept
    f64 off[RH_CAL_MAX];     // each kept tap's offset from its nearest click (ms, + late; within +-beat_ms/2 by construction)
    s32 click[RH_CAL_MAX];   // ... and that click's number
    s32 ignored;             // taps ignored: the count-in's, before the first click, a second tap on a click already tapped
} RhCalib;
typedef struct RhCalibResult {
    s32 n;                   // taps kept
    s32 used, outliers;      // of them, those within the band around the median, and the rest
    f64 median;              // the median of the used taps: the estimate ("Use N ms")
    f64 mean, sd;            // the used taps' mean and (sample) standard deviation
    f64 mad;                 // the median absolute deviation of all kept taps from their median (raw, not scaled)
    f64 band;                // the band's half width: a tap further than this from the kept taps' median is an outlier
} RhCalibResult;
// The outlier band: max(RH_CAL_BAND_MADS x 1.4826 x MAD, RH_CAL_BAND_MIN_MS) around the median of all kept taps (1.4826 x MAD estimates the
// standard deviation of the normal part; a player's taps on a steady click spread 10..30 ms). A tap is already within half a beat of its
// click (the nearest one), so a tap more than half a beat off counts for the click it is nearer.
#define RH_CAL_BAND_MADS 3.0
#define RH_CAL_BAND_MIN_MS 15.0
void rh_calib_init(RhCalib *c, f64 first_ms, f64 beat_ms, s32 count_in, s32 want);
// A tap at song ms `tap_ms` on the heard clock (nothing taken off: rh_clock_at at its instant), matched to its nearest click. 1 kept (*off
// its offset, *click the click's number; either may be NULL), 0 ignored (the count-in's, more than half a beat before the first click, that
// click already tapped, or the list full).
s32 rh_calib_tap(RhCalib *c, f64 tap_ms, f64 *off, s32 *click);
// The estimate so far; false (r zeroed) with fewer than 3 taps kept.
bool rh_calib_result(const RhCalib *c, RhCalibResult *r);
bool rh_calib_done(const RhCalib *c);   // `want` taps kept
// Kept tap i is an outlier (further than the band from the kept taps' median).
bool rh_calib_outlier(const RhCalib *c, s32 i);
// The metronome's song: mono s16 at `rate`, `nclicks` clicks from first_ms every beat_ms (the count-in's, the first count_in, a lower tone),
// each starting on its exact sample (round(ms * rate / 1000)); silence between and 1 s after the last. Writes up to `cap` frames; returns them.
u32 rh_calib_metronome_frames(u32 rate, f64 first_ms, f64 beat_ms, s32 nclicks);
u32 rh_calib_metronome(s16 *out, u32 cap, u32 rate, f64 first_ms, f64 beat_ms, s32 nclicks, s32 count_in);
