// killframe.h — the kill frames (FRONTEND §3.10 "The victory screen"): the victory screen shows the moments just before
// the winner's KOs landed, the fighters re-posed exactly as the match drew them, in studio lighting, with nothing else
// (no stage, no effects, no items). Two halves:
//
// THE LOG (KillLog, synced: in FsState, so it rolls back, is hashed and is identical on every peer once confirmed).
// Small: World ticks and ports only. During play (fsession.c match_step, after each sim step):
//   - every hit a player's active body takes from another player (the step's HitLog: a contact SM_HEV_HIT that isn't
//     muted, or an outcome SM_HEV_DAMAGE, credited to the port of HitEvent.owner, so an article's hit is its owner's)
//     records a CANDIDATE: the pose tick, KF_PREHIT_TICKS before the hit's step, under [victim][attacker]; a newer
//     hit overwrites it (a multi-hit's last hit wins). It is also the attacker's LAST LANDED hit (the failsafe).
//   - a KO (a stock lost, sm_sim.c rules_step) credited to `by` (MatchStats.last_hit, the games' own last-attacker
//     bookkeeping: SSB64's damage_player, Melee's dmg.x1868_source, the others' damage events) COMMITS the candidate
//     [victim][by] as a kill frame of `by` (a ring of its KF_PER_PLAYER most recent); every candidate of the victim
//     is then cleared (its next stock starts clean). A self-destruct commits nothing.
//   - THREE MOMENTS of every hit are kept, all derived from the one tick the log carries (nothing more is synced): BEFORE
//     (the logged pose tick, KF_PREHIT_TICKS before the hit's step), IMPACT (the hit step's own World tick: the pose right
//     after the step the hit landed in) and AFTER (KF_AFTER_TICKS after the impact). The store keeps all three.
//   - the decision (GAME!) records its tick: the winner as it stood then is the last failsafe with a pose.
//
// THE POSES (KfStore, presentation: FSession context, never snapshotted or hashed). A ring of the last KF_RING_TICKS
// ticks' fighter bodies (whole Entities, every game's: what the models' draws read, plus the World fields they read),
// and a pool of KF_POOL poses copied out of it when a candidate is recorded (keyed by match and World tick; the match's
// last frame under KF_TICK_FINAL). The poses are a pure function of the sim, so every peer, a replay and a resimulation
// hold the same bytes for a tick. A load (rollback, rewind, a spectator's snapshot) drops the ring's and the pool's
// entries of the loaded match past the loaded tick (they belonged to a discarded future) and recaptures the loaded
// tick; entries before it stay (they were computed on the chain that produced the loaded state). Eviction is by the
// last time the current log referenced an entry. A peer without a pose (a spectator who joined late, an evicted one)
// falls back as the scene's rules say (kf_shot_at below; the renderer: the match's final frame, then a plain pose).
//
// THE SCENE'S SEQUENCE (kf_shot_at: a pure function of the log, the winner and the results tick, so the draw list
// stays synced): the winner's kill frames (its last KF_SHOW_MAX, chronological), starting on the last (the deciding
// KO's), then the others from the first, each held VICTORY_FRAME_HOLD_TICKS, cycling. Without one: the winner's last
// landed hit (any victim, any time), else the decided tick's pose, else a plain pose.
#pragma once
#include "sm_world.h"

#define KF_PORTS 8                 // == SESSION_MAX_PLAYERS (fsession.c asserts it)
#define KF_PREHIT_TICKS 4u         // the pose: this many World ticks before the step the killing hit landed in
#define KF_RING_TICKS 16u          // recent ticks' fighters kept: a hit's BEFORE pose is read KF_PREHIT_TICKS back, and a rollback to a tick can have
                                   // overwritten the ring's last KF_RING_TICKS of the discarded future: this covers rollbacks up to 12 ticks deep
#define KF_PER_PLAYER 8            // kill frames kept per attacker (its most recent)
#define KF_SHOW_MAX 8              // kill frames the scene cycles through (the winner's most recent)
#define KF_AFTER_TICKS 4u          // the AFTER moment: this many World ticks after the impact
#define KF_POOL 448                // poses kept: three moments of everything the log can reference (64 candidates, 64 kills, 8 hits: 137 ticks
                                   // at most, x3 = 411) and the final frame, 412. Poses are allocated as used (a pose is the header + its bodies)
#define KF_PENDING 256             // AFTER captures waiting for their tick
#define KF_BODIES 16               // fighter bodies a pose holds (every player's, partners included)
#define KF_TICK_FINAL 0xFFFFFFFFu  // the pool's key for the match's last frame (taken as the results open)
// The moments of a kill frame (see the log's text above). The victory screen shows one: KF_SHOW_MOMENT (the scene's draw list carries the
// moment's tick; $SM_KF_MOMENT=before|impact|after overrides it for trying them out: development only, see results_generic.c).
enum { KF_MOMENT_BEFORE, KF_MOMENT_IMPACT, KF_MOMENT_AFTER, KF_MOMENTS };
#define KF_SHOW_MOMENT KF_MOMENT_BEFORE
// The scene's timing (results ticks, 60 a second)
#define VICTORY_FRAME_HOLD_TICKS 180u   // each kill frame shows this long, then the next
#define VICTORY_FRAME_FADE_TICKS 10u    // a frame fades in from the backdrop over this many ticks (the cut between them)
#define VICTORY_FRAME_PUSH 0.06F        // the camera's push-in over a hold, a fraction of its distance (0: a locked camera)

typedef struct KillRec {
    u32 tick;          // the pose's World tick
    u8 attacker, victim;
    u8 hit;            // 1: a landed hit, not a KO (the sim never sets it: the victory studio's gallery, main.c vs_gallery_inject)
    u8 _pad;
} KillRec;

typedef struct KillLog {
    u32 cand[KF_PORTS][KF_PORTS];        // [victim][attacker]: the pose tick of the attacker's latest hit on the victim's stock, 0 none
    u32 land_tick[KF_PORTS];             // [attacker]: the pose tick of its latest landed hit, 0 none
    u8 land_victim[KF_PORTS];
    u8 nkill[KF_PORTS];                  // kill frames committed per attacker (the ring's next slot: nkill % KF_PER_PLAYER)
    KillRec kill[KF_PORTS][KF_PER_PLAYER];
    u32 decided_tick;                    // the World tick the game was decided on, 0 not yet
    u32 _pad;
} KillLog;

// --- the log (pure; sim-side) ---
void kf_log_reset(KillLog *l);
// The World tick of a moment of the hit whose BEFORE (logged) pose tick is `before`.
static inline u32 kf_moment_tick(u32 before, s32 moment)
{
    return moment == KF_MOMENT_IMPACT ? before + KF_PREHIT_TICKS : moment == KF_MOMENT_AFTER ? before + KF_PREHIT_TICKS + KF_AFTER_TICKS : before;
}
// The BEFORE tick of a tick that is `moment` of its hit.
static inline u32 kf_before_of(u32 tick, s32 moment) { return tick - (moment == KF_MOMENT_IMPACT ? KF_PREHIT_TICKS : moment == KF_MOMENT_AFTER ? KF_PREHIT_TICKS + KF_AFTER_TICKS : 0u); }
// The pose tick for a hit in the step that produced World tick `hit_tick` (0: too early for one).
static inline u32 kf_pose_tick(u32 hit_tick) { return hit_tick > KF_PREHIT_TICKS ? hit_tick - KF_PREHIT_TICKS : 0u; }
// A hit by port `attacker` on port `victim` whose pose is at `pose_tick` (0 ignored, as is a port out of range or a
// fighter hitting itself).
void kf_log_hit(KillLog *l, s32 attacker, s32 victim, u32 pose_tick);
// Port `victim` lost a stock credited to `by` (-1: a self-destruct): its candidate by `by` becomes a kill frame of
// `by`'s (true), and its candidates are cleared.
bool kf_log_ko(KillLog *l, s32 victim, s32 by);
void kf_log_decided(KillLog *l, u32 tick);
// The attacker's kept kill frames, oldest first (at most KF_SHOW_MAX); returns how many.
s32 kf_log_kills(const KillLog *l, s32 attacker, KillRec *out);

// --- the scene's sequence (pure) ---
enum { KF_SRC_NONE, KF_SRC_KILL, KF_SRC_LAND, KF_SRC_DECIDED, KF_SRC_PLAIN };
typedef struct KfShot {
    u8 src;            // KF_SRC_*
    u8 attacker;       // the fighter the frame is about (the winner), 0xFF none
    u8 victim;         // the KO'd / hit player, 0xFF none (DECIDED: the renderer takes the nearest opponent in the pose)
    u8 index, count;   // KILL: this frame's place in the chronological list, of how many
    u8 moment;         // KF_MOMENT_*: which moment of the hit `tick` is (KILL and LAND; DECIDED and PLAIN: BEFORE)
    u8 hit;            // KILL: the record is a landed hit, not a KO (KillRec.hit)
    u32 tick;          // the pose's World tick (PLAIN: 0)
    u32 t;             // results ticks into this shot (its fade and push-in)
} KfShot;
// What the scene shows `t` ticks into the results for winner `winner` (>= KF_PORTS: nobody: KF_SRC_NONE), the hits' `moment`.
KfShot kf_shot_at(const KillLog *l, s32 winner, u32 t, s32 moment);

// --- the poses (presentation; FSession context) ---
// The World fields the fighters' draws read besides the bodies.
typedef struct KfHead {
    u32 tick;
    s32 nentities;
    s32 game_status;
    MatchRules rules;
    PlayerBodies players[SM_MAX_PORTS];
    u8 game_ext[8][32];
    HybridState hybrid;
    BeatState beat;
} KfHead;
typedef struct KfPose {
    u32 match, tick;    // the match (FsState.match_count) and World tick (or KF_TICK_FINAL)
    u32 serial;         // the ring capture it came from (ring entries: their own)
    u32 used;           // the store's clock when the log last referenced it (eviction)
    u8 n;               // bodies
    u8 live;
    s8 index[KF_BODIES];// each body's entity index in the World
    u8 cap;             // bodies `ent` has room for
    KfHead head;
    Entity *ent;
} KfPose;
typedef struct KfStore KfStore;
KfStore *kf_store_new(void);
void kf_store_free(KfStore *k);
void kf_store_clear(KfStore *k);
// The ring: the World's fighter bodies at its tick (after a step of play).
void kf_store_capture(KfStore *k, const World *w, u32 match);
// The ring's pose at World tick `tick` into the pool (false: the ring doesn't hold it); `refs` is the log as it now
// stands (what eviction must keep).
bool kf_store_keep(KfStore *k, u32 match, u32 tick, const KillLog *refs);
// A hit landed in the step that produced World tick `hit_tick`: keep its BEFORE and IMPACT poses (the ring holds both) and schedule its AFTER.
void kf_store_hit(KfStore *k, u32 match, u32 hit_tick, const KillLog *refs);
// After a step's kf_store_capture: the scheduled AFTER poses whose tick this is are kept (those already past are dropped).
void kf_store_due(KfStore *k, u32 match, u32 tick, const KillLog *refs);
// After a load put the session at World tick `tick` (and kf_store_rewind): the schedule is rebuilt from the log: every logged hit's AFTER
// that is still ahead of `tick` (a hit's step is always at or before the loaded tick, so only its AFTER can be ahead).
void kf_store_reschedule(KfStore *k, u32 match, u32 tick, const KillLog *l);
// The World as it stands now into the pool under `key` (the match's final frame).
bool kf_store_keep_world(KfStore *k, const World *w, u32 match, u32 key, const KillLog *refs);
// A load put the session at World tick `tick` of `match` (in play): later entries of that match are dropped.
void kf_store_rewind(KfStore *k, u32 match, u32 tick);
const KfPose *kf_store_find(const KfStore *k, u32 match, u32 key);
// One pose outside the store (a ring of the last seconds): the World's fighter bodies and the header the draws read, into *p (zeroed
// before its first use; its room is kept and used again); false: no memory. kf_pose_release frees it.
bool kf_pose_fill(KfPose *p, const World *w, u32 match, u32 tick);
void kf_pose_release(KfPose *p);
// A pose as a World: its header fields, its bodies at their indices, every other slot SM_KIND_NONE (the rest of `w`
// zeroed). `w` must live inside a Sim bound to the match's assets for the draws (sm_sim.h world_assets).
void kf_pose_world(const KfPose *p, World *w);
// A hash of a pose's bytes (tests: peers and resimulations hold the same).
u64 kf_pose_digest(const KfPose *p);
// Pool entries in use (tests).
s32 kf_store_count(const KfStore *k);
