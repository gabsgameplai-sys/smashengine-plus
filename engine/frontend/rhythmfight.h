// rhythmfight.h — the rhythm fight demo: two CPU fighters trade normals live in the sim, and every exchange's contact lands on a beat
// (FRONTEND.md "The rhythm fight", research/ui/rhythm_fight.md).
//
// A CONDUCTOR above both fighters plans each exchange: it picks a kind (a hit, a trade, a clank, a shield, a spot dodge or a roll) and who
// attacks, then searches the inputs of both fighters so that the exchange's CONTACT lands on a beat tick: the attack's first frame that meets
// the other's hurtbox, shield or hitbox (a dodge's contact: the tick the attack would have hit, the defender intangible there). It plans by
// lookahead on the real engine (as the removed beat combo did): the World is snapshotted, candidate input timings (an approach, a normal,
// the start delay; the defender's shield, dodge or own attack) are rolled out in a scratch Sim, the hit log's contacts read, and the candidate
// whose contact tick equals the beat tick is kept and played live. The plan is a function of the World and the seed (no wall clock), the live
// state at each decision tick is checked against the predicted one, and the sim's game speed is never touched (60 ticks a second).
//
// Exchanges form a chain: each one's script ends on its contact tick and the next one is planned from the state predicted for the tick after
// (both fighters searched: the defender's movement and response, the attacker's approach and normal), so contacts land on consecutive beats.
// To let fighters act on the beat it uses mode rules, not speed: the act-out rules (rule.act.*: hitstun, shield stun, landing lag, dodges, getups
// and rebounds left on a new input from a chosen frame), Turbo Mode with Turbo-always (World.rules.turbo: end lag left on hit and whiff), and a
// lab-mode parameter pack (World.params commits: faster dash, run and walk, a shorter jump squat, less landing lag), all for this match only and
// each switchable for the comparison. Normals only (jab, tilts, smashes, dash attack, aerials); no specials, no grabs.
//
// Presentation / testing code, local play only: it drives both ports' pads and writes the sim between ticks (the pack's commits, the percent
// reset, a repositioning reset) as the beat combo does. Melee only for now.
#pragma once
#include <stdio.h>

#include "fsession.h"
#include "uidl.h"

// the exchange kinds
enum { RFK_HIT, RFK_TRADE, RFK_CLANK, RFK_SHIELD, RFK_SPOT, RFK_ROLL, RFK_COUNT };
#define RFK_ALL ((1u << RFK_COUNT) - 1u)
// the parameter pack's groups: the movement speeds (dash, run, walk), the jump squat, the landing lags
enum { RFP_SPEED = 1, RFP_JUMPSQUAT = 2, RFP_LANDING = 4, RFP_ALL = 7 };
// the mode's act-out rules (rule.act.* and Turbo-always; research/ui/rhythm_fight.md §8): which lag statuses a new input may leave early
enum { RFR_HITSTUN = 1, RFR_SHIELD = 2, RFR_LANDING = 4, RFR_DODGE = 8, RFR_GETUP = 16, RFR_REBOUND = 32, RFR_ENDLAG = 64, RFR_ALL = 127 };
#define RFR_NONE 0x80000000u   // (RfConfig.rules: 0 means all of them; this, none)
// the mode's air params (research/ui/rhythm_fight.md §9): extra mid-air jumps, a faster air speed and drift, less air friction (lab commits of the
// fighters' attributes), a knockback scale (rule.kb.mul); each on for this match only
enum { RFA_JUMPS = 1, RFA_SPEED = 2, RFA_FRICTION = 4, RFA_KB = 8, RFA_ALL = 15 };
#define RFA_NONE 0x80000000u   // (RfConfig.air: 0 means all of them; this, none)

// The fight's game sound around each note (presentation, the app's: research/ui/rhythm_fight.md §11-13). BLOB (the default): each contact's hit
// sound (a dodge's: its swing; rhythmfight_blob_pick) alone, kept to one compact burst (a hold, then a fall) whose attack is put on the note to the output frame; every other game sound
// (voice lines, swings, steps, layers of other sounds) muted. GATE: §11's window (sounds starting near a note at full level, the rest turned
// down). ALL: every sound as the game plays it. BURST: a synthetic noise hit on each note in place of the game's hit sound (a comparison).
enum { RF_SND_BLOB, RF_SND_GATE, RF_SND_ALL, RF_SND_BURST, RF_SND_COUNT };
#define RF_BLOB_HOLD_MS 50.0F     // the blob's envelope: full level from its first voice's start for this long...
#define RF_BLOB_DECAY_MS 130.0F   // ...then down to silence over this long
#define RF_BLOB_TRIM_MS 30.0F     // a blob whose attack is past its note anyway (its contact couldn't move): up to this much of its start is skipped
#define RF_BLOB_PRE 4             // the sounds a contact's blob may be: started this many ticks before it (a dodge's swing)...
#define RF_BLOB_POST 4            // ...to this many after (a sound the live match started later than the lookahead did); with none of those,
#define RF_BLOB_FAR 20            // the nearest one started up to this many ticks before it (a shielded attack's swing, from its startup)
#define RF_BLOB_SHIFT 1           // the planned targets are this many ticks before the notes (the hit sound starts a tick early and is delayed onto its note)

typedef struct RfConfig {
    f32 bpm;            // 40..300; beat n is at match tick round(n * 3600 / bpm)
    s32 every;          // each exchange N beats after the previous one's (0 or 1: the next beat); a later beat when it can't be reached (a missed beat)
    u32 kinds;          // RFK_* bits the conductor picks from (0: all)
    bool pack_params;   // the lab parameter pack (World.params commits: movement speed, jump squat, landing lag)
    u32 pack_groups;    // which of the pack's groups (RFP_* bits; 0: all of them)
    bool pack_turbo;    // Turbo Mode cancels (World.rules.turbo = hit | shield hit, and Turbo-always with RFR_ENDLAG)
    u32 rules;          // RFR_* act-out rules applied for the match (0: all; RFR_NONE: none)
    s32 hitstun_from;   // RFR_HITSTUN: the damage status's frame (hitlag included) from which the victim may act (0: 12)
    f32 heal_pct;       // a fighter past this percent at an exchange's start: both percents reset (0: RF_HEAL_DEFAULT)
    u32 air;            // RFA_* air params applied for the match (0: all; RFA_NONE: none)
    s32 air_jumps;      // RFA_JUMPS: mid-air jumps added to each fighter's own (0: the mode's default)
    f32 air_speed;      // RFA_SPEED: air speed (the drift's maximum) and air acceleration x (0: the mode's default)
    f32 air_friction;   // RFA_FRICTION: air friction x (0: the mode's default)
    f32 kb;             // RFA_KB: knockback x (rule.kb.mul; 0: the mode's default)
    f32 aerial_bias;    // the planner's preference for aerials (a candidate's order and a plan's aftermath score; 0: the default, < 0: none)
    bool align_peaks;   // the contact moved before the beat by its hit sound's onset-to-peak (rhythmfight_set_sound), so the sound's peak is on the beat
    bool snap_peaks;    // with align_peaks, SNAP (research/ui/rhythm_fight.md §12): the contact goes ceil(lead / tick) ticks early, never fewer, so the
                        // peak comes 0..1 tick early, and the app delays that hit sound by the rest (rhythmfight_snap_delay): its peak on the beat
    bool list;          // CHART TARGETS (research/ui/rhythm_fight.md §10): the contacts go on an explicit list of match ticks (rhythmfight_set_targets) in
                        // place of the BPM grid; `bpm` and `every` are unused. No targets yet: the conductor measures its tables and waits.
    f32 budget_ms;      // the planner's wall time per game tick (default RF_BUDGET_MS): it plans on its own stack (a thread that runs only while
                        // rhythmfight_step waits for it) and gives the tick back when this is spent; a plan due sooner is finished at once
    f32 budget_max_ms;  // ...up to this much when the plan under way is due soon (the queue's ticks left under RF_SLACK_FULL; default RF_BUDGET_MAX_MS)
    s32 budget;         // without that thread (it couldn't start, or RF_NOTHREAD is set): rollout ticks of planning per game tick (default 400)
    s32 filler;         // FILLER (research/ui/rhythm_fight.md §14): neutral play where the fighters used to stand (a rest, the time after the
                        // last target, the "both stand" fallback: short segments of walks, dashes, hops, crouches, shields and whiffs at range,
                        // each checked in the lookahead to touch nobody and to leave both on the ground able to act; an exchange's wait before its
                        // attacker's first input: the same, kept only when the exchange still lands on its tick). 0: the default (on in list
                        // mode, off on a BPM grid), 1 on, -1 off (the old behaviour: both stand)
    u32 seed;
} RfConfig;

typedef struct RfExchange {
    u32 beat;           // the target beat's tick (match ticks)
    u32 contact;        // the live contact's tick (0: none seen)
    s16 offset;         // contact - beat (ticks); RF_NO_CONTACT when none was seen
    u8 kind;            // RFK_* planned
    u8 seen;            // RFK_* the live sim showed at the contact (RFK_COUNT: nothing)
    u8 attacker;        // port
    u8 move_a, move_d;  // the attacker's normal, the defender's (a trade's or clank's; RF_NO_MOVE otherwise)
    u8 missed;          // `every` mode: the beat the pattern asked for couldn't be reached (this one is on a later beat)
    u8 fallback;        // the picked kind had no plan: this is a hit instead
    s8 lead;            // align_peaks: the contact was planned this many ticks before the beat (the hit sound's peak on the beat)
    u8 align_failed;    // align_peaks: the lead couldn't be applied (the contact stayed on the beat)
    u8 mov_a, mov_d;    // the attacker's movement before its normal, the defender's while the attack comes (rhythmfight_movement_name)
    u8 idle;            // no contact was found for this beat: both neutral to it
    u8 teleport;        // the last-resort repositioning reset ran at this exchange's start
    u8 launch;          // the contact launched a fighter (tumble, or still well off the ground 20 ticks later)
    u8 air;             // a fighter was airborne at the contact
    u8 aerial;          // the attacker's move (or the defender's answer) was an aerial
    u32 t0;             // the exchange's first tick (the tick after the previous contact)
    f32 gap0;           // the fighters' distance at t0
    f32 travel_a, travel_d;   // how far each moved from t0 to the contact
    f32 peak_ms;        // the hit sound's peak minus the beat's click (ms, the app's measure; NAN: none)
    u8 blow;            // a contest area's critical blow: its index + 1 (0: an ordinary exchange)
    u32 sfx;            // the contact's first game sound (the lookahead's), or the measured one's id (the app's)
    u32 snap_sfx;       // snap_peaks: the hit sound the app delays (the loudest known one started at the contact; 0: none)
    f32 snap_ms;        // ...by this much (0..16.7 ms)
    u32 hit_sfx;        // the contact's hit sound (of the lookahead's sounds at the contact, voices and steps left out: the loudest known one, else
                        // the first; 0: none, a dodge)
    u32 blob_sfx;       // the BLOB's sound (rhythmfight_blob_pick): the hit sound, else (a dodge; nothing at the contact) the loudest around it
    s8 blob_dt;         // ...started this many ticks from the contact,
    u8 blob_slot;       // ...its place among the sounds (no voice line or step) started on that tick
} RfExchange;
#define RF_BUDGET_MS 6.0F
#define RF_BUDGET_MAX_MS 10.0F
#define RF_SLACK_FULL 60
#define RF_NO_CONTACT 0x7FFF
#define RF_MOVEMENTS 6
#define RF_HEAL_DEFAULT 80.0F
#define RF_NO_MOVE 0xFF
// Chart targets: notes closer than this (ticks) to the target they follow are merged into it (rhythmfight_merge_targets). The conductor's
// shortest exchange-to-exchange spacing it holds on most targets (research/ui/rhythm_fight.md §10.2: measured on uniform target lists).
#define RF_MERGE_GAP 15
#define RF_MERGE_GAP_MIN 1
#define RF_MERGE_GAP_MAX 60

typedef struct RfStats {
    u32 exchanges;              // played (their contact tick passed)
    u32 exact, on1;             // their live contact on the beat tick, within +-1
    u32 on_plan;                // ... on its planned tick (the beat, or its lead before it)
    u32 aligned, align_failed;  // align_peaks: contacts moved before the beat; ones that couldn't be
    u32 by_kind[RFK_COUNT];     // played, by planned kind
    u32 seen_ok[RFK_COUNT];     // ... and the live sim showed that kind at the beat
    u32 fallbacks, missed;      // kind fallbacks to a hit; `every` beats that couldn't be reached
    u32 plan_miss;              // live contacts not on the planned tick
    u32 checksum_miss;          // the live state at a decision tick differed from the predicted one
    u32 late_plans, idle_beats; // plans finished at once (not ready by their tick); beats waited with nothing feasible
    u32 percent_resets, repositions;   // repositions: the last-resort resets (teleports)
    u32 idle, teleports;        // beats planned with no contact; exchanges that started with a teleport
    u32 beats, beats_hit;       // the beats from the first exchange's to the last one's, and those with a contact on their planned tick
    u32 bars[5];                // whole bars among them by their beats with a contact (bars[4]: 4/4)
    u32 by_mov[RF_MOVEMENTS];   // exchanges by the attacker's movement (stand, walk, dash, wavedash, jump, air)
    u32 launches;               // exchanges whose contact launched a fighter
    u32 lost_launch, lost_other;   // beats with no contact right after a launch (before the next contact) / after any other contact
    u32 chased;                 // exchanges on the beat right after a launch
    u32 aerials, air_contacts;  // exchanges with an aerial; with a fighter airborne at the contact
    f64 gap_sum, travel_sum;    // the distance at each exchange's start, the attacker's travel to the contact
    f32 travel_max;
    u32 cancels;                // Turbo Mode cancels in the live run (the engine's counter)
    u64 lead_sum, recover_sum;  // ticks from each decision state to its contact (the approach, the startup, the wait for the beat), and from the contact to both free again
    u64 wait_sum;               // of the lead, the idle ticks before the attacker's first input (the wait that puts the contact on the beat)
    u64 beats_spanned;          // beats from the first exchange's to the last one's (exchanges per beat = exchanges / beats_spanned)
    // chart targets (RfConfig.list): the notes given, the targets they merged into, the notes absorbed; of the targets whose tick has passed
    // (due), those with a contact on their planned tick (landed) and the rest (missed: skipped, or no contact there)
    u32 notes, targets, merged, due, landed, targets_missed;
    s32 merge_gap;
    // filler (RfConfig.filler): segments of neutral play planned (fill_plain of them fell back to both standing); exchanges whose wait got
    // filler (deco_ok) or kept it plain (deco_plain: every variant moved the contact or touched)
    u32 fill_segments, fill_plain, deco_ok, deco_plain;
    // critical blows (rhythmfight_set_blows): given; decided with a winner / with none (a tie); due (winner decided, tick passed); landed
    // (the winner's hit on the loser on the planned tick); targets dropped to make room (in the blow's approach, or right after it);
    // the most live ticks from the winner's decision to the blow's plan made (the planning time), and blows planned late (the queue ran dry)
    u32 blows, blows_won, blows_tied, blows_due, blows_landed, blow_dropped, blow_plan_max, blow_late;
    u8 blow_move[8];            // the first 8 blows' moves (RF_NO_MOVE: none)
    u16 blow_pct[8];            // ... the loser's percent set for it
    u32 plans, rollouts;
    u64 rollout_ticks, ticks;
    f64 plan_ms_max, plan_ms_total;
    // the planner's wall time (a monotonic clock, ms) per rhythmfight_step: the longest step and its match tick, the steps over a frame
    // (16.7 ms), over 20 and over 33 ms, the match start's measuring (the startups, the dash and hop tables) and the longest plan finished at
    // once (a late plan or a checksum miss's replan)
    f64 step_ms_max, start_ms, late_ms_max;
    u64 step_max_tick;
    u32 steps_over_frame, steps_over_20, steps_over_33;
    // the rollouts' checkpoint cache: rollout ticks not stepped (started from an earlier rollout's state; counted in rollout_ticks too),
    // the states loaded and saved
    u64 ck_skipped;
    u32 ck_loads, ck_saves;
    f64 idle_ms;                // the planner's time in idle turns (rhythmfight_idle_begin .. _end)
    u32 capped;                 // plans whose search stopped at the game's cap (RfGameOps.job_cap)
} RfStats;

typedef struct RhythmFight RhythmFight;
RhythmFight *rhythmfight_create(const RfConfig *cfg);
void rhythmfight_destroy(RhythmFight *rf);
// Both ports' pads for the next step (out[0], out[1]); may write the sim first (the pack at the start, a reset). Call once per match tick, before
// fsession_step, with the session in SESSION_MATCH.
void rhythmfight_step(RhythmFight *rf, FSession *fs, PadFrame out[2]);
// An IDLE TURN: the planner (its own thread, research/ui/rhythm_fight.md §18) plans while the caller waits for something that runs none of
// the engine's code (the display's swap, the frame limiter's sleep), then gives the turn back at _end within a rollout tick. Between the two
// calls the caller must not touch the conductor or step any sim. The plans are the same with or without idle turns (only the stalls change).
// No-ops without the thread, before the match has started, or with the queue full.
bool rhythmfight_idle_begin(RhythmFight *rf);   // (true: an idle turn started)
void rhythmfight_idle_end(RhythmFight *rf);
// Chart targets: merges `n` note ticks (sorted ascending) into targets, greedy from the start: a target sits on its first note's tick and
// absorbs every following note less than `min_gap` ticks after that tick (a chord: the same tick; a fast run: within the gap); a note
// exactly `min_gap` after it starts the next target. Writes the targets to `out` (room for n; may be `notes`) and, when `absorbed` isn't
// NULL, how many notes each target took in besides its own. Returns the count of targets. Deterministic, no state.
u32 rhythmfight_merge_targets(const u32 *notes, u32 n, s32 min_gap, u32 *out, u32 *absorbed);
// List mode (RfConfig.list): the chart's note ticks (match ticks, any order; merged here with `min_gap`, <= 0: RF_MERGE_GAP) replace the
// targets. The exchange log and the stats start over and the next step plans again from the live state (the fighters stay where they are).
// A target the conductor can't reach, or finds no plan for, is skipped (the next one is aimed at, never a later tick off the list); after the
// last one both pads go neutral. A long gap between targets is a REST: both stand until shortly before the next one.
void rhythmfight_set_targets(RhythmFight *rf, const u32 *ticks, u32 n, s32 min_gap);
// CRITICAL BLOWS (contest areas, research/ui/rhythm_fight.md §15). Each one: the area's finalize tick, where the mode fixes the winner, and
// the blow's tick, where the winner's fighter lands a powerful attack (a smash first) on the loser's; match ticks. Call after
// rhythmfight_set_targets (it re-lists): the blow ticks join the targets, and targets less than RF_BLOW_NEED before one, or RF_BLOW_CLEAR
// after it, are dropped (the blow's approach; the loser's flight). Until the winner is known the conductor plans neutral play up to
// RF_BLOW_NEED before the blow (the notes between still land); the blow itself is planned once rhythmfight_blow_winner has said who won,
// so a blow less than RF_BLOW_NEED + RF_BLOW_PLAN ticks after its finalize point may come too late to plan (RH_CONTEST_GAP_MS, the studio's
// minimum). The loser's percent is raised at the blow's exchange start (a mode-only patch, like the percent reset) so the hit sends it
// flying; `ko`: far enough to KO, else the strongest that keeps it on the stage.
#define RF_BLOW_NEED 40      // ticks before a blow its exchange starts by (measured: research/ui/rhythm_fight.md §15)
#define RF_BLOW_PLAN 24      // live ticks the blow's plan takes at most after the winner is known (measured: up to 22 over the roster)
#define RF_BLOW_CLEAR 20     // targets this close after a blow are dropped
#define RF_BLOWS 64
typedef struct RfBlow {
    u32 finalize, blow;
    bool ko;
} RfBlow;
void rhythmfight_set_blows(RhythmFight *rf, const RfBlow *b, u32 n);
// The mode's decision for blow `i`, at (or after) its finalize tick: the winner's port (0 or 1; the loser is the other), or -1: no blow (a tie).
void rhythmfight_blow_winner(RhythmFight *rf, u32 i, s32 winner);

// Is the step about to run (tick = World.tick) a beat (a target in list mode)? accent: the first beat of a bar (never in list mode).
bool rhythmfight_beat(const RhythmFight *rf, u64 tick, bool *accent);
// snap_peaks: how long the app delays game sound `sfx` started at match tick `tick` (ms; 0: not a snapped contact's hit sound). The planned
// contacts still to come or just played (presentation only).
f32 rhythmfight_snap_delay(const RhythmFight *rf, u64 tick, u32 sfx);
// The BLOB's choice for game sound `sfx` (flags: melee_sound.h's MSFX_F_*) started at match tick `tick`, the match's sounds given in the order
// they start: every planned contact, a dodge too, gets one sound, its blob. 1: this is the sound the lookahead picked (rhythmfight_hit_sound's
// at the contact, else the loudest known one started within RF_BLOB_PRE..RF_BLOB_POST ticks of it, else the nearest one up to RF_BLOB_FAR ticks
// before it); 2: a fallback, another sound in the pick's place on its tick (the live match chose another id), or the first one within
// RF_BLOB_PRE..RF_BLOB_POST of the contact once the pick's tick has passed without it (or the lookahead heard none); 0: not a blob (no planned
// contact around `tick`, its blob already chosen, the pick still to come, a voice line or a step). `st` is the caller's (zeroed to start); on a
// pick, *target is the contact's target (the beat). Presentation only (research/ui/rhythm_fight.md §13).
typedef struct RfBlobState {
    u64 done;   // the last contact given its blob, + 1
    u64 tick;   // the tick of the sounds counted, + 1, and how many of them (no voice line or step)
    u32 slot;
} RfBlobState;
s32 rhythmfight_blob_pick(const RhythmFight *rf, u64 tick, u32 sfx, u32 flags, RfBlobState *st, u64 *target);
// Alignment on or off from the next plan on (cfg.align_peaks, and snap_peaks with it; the studio's "snap hits to notes").
void rhythmfight_set_align(RhythmFight *rf, bool align, bool snap);
// A game sound's lead: its loudest frame comes lead_ms after its event's tick starts (the adapter's start and the sample's onset-to-peak);
// amp, that peak (the loudest of a contact's sounds is its hit sound). Presentation data, measured by the app (rfaudio.h) and cached.
void rhythmfight_set_sound(RhythmFight *rf, u32 id, f32 lead_ms, f32 amp);
// The app's measure of the hit sound at a contact tick: its peak minus the beat's click, in ms, and the sound's id.
void rhythmfight_note_peak(RhythmFight *rf, u32 contact_tick, f32 peak_ms, u32 sfx);
void rhythmfight_overlay(const RhythmFight *rf, u64 tick, UiDrawList *dl);
const RfStats *rhythmfight_stats(const RhythmFight *rf);
const RfExchange *rhythmfight_exchanges(const RhythmFight *rf, u32 *n);
const char *rhythmfight_kind_name(s32 kind);
const char *rhythmfight_move_name(s32 move);
const char *rhythmfight_movement_name(s32 mov);
void rhythmfight_report(const RhythmFight *rf, FILE *f, bool log);
bool rhythmfight_running(const RhythmFight *rf);
// A repositioning reset moved the fighters on the last call (the test's teleport check).
bool rhythmfight_repositioned(const RhythmFight *rf);
