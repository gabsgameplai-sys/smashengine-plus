// sm_kopredict.h — GameModule.ko_predict for the games whose launch physics the engine already runs (SSB64, Melee, Brawl):
// the hit's state flown forward on a scratch copy of the sim.
//
// The brief of ko_predict (sm_world.h): the fighter launched by the hit this step will leave the blast zone, unless its player
// survives by DI / SDI or by recovering. The answer is the sim's own: a scratch Sim is made from the real one (the live prefix of
// the World, the step context without its sinks), stepped with every pad neutral (nobody DIs, techs or recovers) until the
// victim's port loses a stock or the victim could act. Read-only on the real World, deterministic (the scratch is a function of
// the World and the match's step context), and as cheap as the ticks it steps (the cost is measured in tests/laststock.c).
//
// Conservative where the sim's neutral flight is not what a player would see (a false positive plays a cinematic for someone
// who lives; a miss only costs the show):
//   - the victim touching the stage after it has left the ground (a landing, a wall, the ceiling: a bounce, a tech, a ledge) is
//     no sure KO;
//   - once the victim can act again (SimKoRules.stun_left reaches 0: its hitstun, or the earliest cancel the game allows) the
//     scratch gives it a recovery (sim_ko_recovery_pad: it steers back toward the stage, jumps, air dodges and uses its up
//     special on timers), and the flight counts only if it still leaves the blast zone. So a KO inside the hitstun is sure, and
//     one after it is sure only for a victim too far out for that recovery.
// What the neutral flight does not change is left to the sim's own: stale moves, crouch cancelling and the like are in the
// victim's launch already; a throw is predicted once the victim is launched (its hit's step), never before.
#pragma once
#include "sm_entity.h"
#include "sm_types.h"

typedef struct World World;
typedef struct Entity Entity;

#define SIM_KO_MIN_STUN 12   // a launch with less stun than this reaches a blast line only from near it (sim_ko_flight)

typedef struct SimKoRules {
    // The ticks the victim has left in which it cannot act (its game's hitstun, with the earliest cancel the game allows);
    // <= 0: it can act now. Called on the real World at the hit's step and on the scratch after every tick.
    s32 (*stun_left)(const World *w, const Entity *e);
    s32 max_ticks;   // the longest flight stepped (the hitlag of the hit counts)
} SimKoRules;

// The tick of the victim's KO counted from the end of the hit's stop (1: the first tick of the flight), or -1.
// `stop` is the hit's hitlag in ticks (the frontend's closeup_stop: the HitEvent's hitlag).
s32 sim_ko_flight(const World *w, const Entity *victim, s32 stop, const SimKoRules *rules);
// The pad of the recovery the scratch gives a victim that can act (k: the ticks since it could): toward the stage's centre, a jump
// every 8 ticks, an air dodge (L) every 7, the up special every 30. A canonical pad, so every game reads it as its own. Not a bound
// on what a player can do: an adversary that stands in for the recoveries every fighter has.
SmPad sim_ko_recovery_pad(const World *w, const Entity *victim, s32 k);
// The tick (after the hit's step) the last sim_ko_flight found the victim able to act, -1 if it never did (diagnostics for tests).
s32 sim_ko_acted_at(void);
// Why the last sim_ko_flight answered as it did (diagnostics for tests; the sim never reads it).
enum { SIM_KO_NONE, SIM_KO_KO, SIM_KO_NOT_STUNNED, SIM_KO_ACTED /* it acted and the recovery held */, SIM_KO_STAGE, SIM_KO_TIMEOUT, SIM_KO_GONE, SIM_KO_REASONS };
s32 sim_ko_why(void);
// The hitlag of the hit that damaged `victim` this step (HitEvent.hitlag of its first SM_HEV_DAMAGE), 0 for none.
s32 sim_ko_stop(const World *w, const Entity *victim);
