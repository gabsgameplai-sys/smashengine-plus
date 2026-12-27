// dayhit.h — the day victory screen's finishing blow: a scripted scene in which the winner lands one strong attack on 2nd place and KOs them
// (FRONTEND.md "The day victory screen: the finishing blow", research/ui/dayvic.md).
//
// The scene is a World of its own on the match's stage with the two fighters only (fsession.c day_scene_begin), stepped by the session from the
// results' first tick. This module is its CONDUCTOR: a plan found by lookahead on the real engine, as the rhythm fight's (rhythmfight.h) and the beat
// combo's are. From the scene's start state it places the pair, raises 2nd place to the game's fixed high percent, and rolls candidate attacks (a
// smash or a strong special, after a dash of n ticks) out in a scratch Sim until one lands its first contact on the victim with a KO to follow.
// The contact is put on a REQUESTED tick by an idle prefix (the attack's own timing is a property of the move and the distance, so the plan delays
// its start), and the final script is rolled out once more to confirm: the tick of the hit, the tick the victim is out, and (when asked) a taunt
// from the winner's pad after it. The plan is a function of the World at the scene's start, the two fighters and the config: no wall clock, no
// randomness, so every peer, spectator and resimulation computes the same one. It is kept in FsState (synced) so a rollback into the scene needs no
// recomputation.
//
// The pads the plan drives: the winner's from the script (keys) up to `free_at`, then the player's own (the sandbox); 2nd place's always neutral (a
// human's or a CPU's input is never read: they are the victim). Percent is the fixed high one per game (dayhit_percent), raised to the cap only when no
// candidate KOs at it (a lighter victim than the table was tuned on is never left alive).
#pragma once
#include "sm_sim.h"

#define DH_KEYS 8
#define DH_NO 0xFFFFu

typedef struct DhKey {
    SmPad pad;     // the winner's pad from tick t until the next key
    u16 t;
    u16 _pad[3];
} DhKey;

typedef struct DayHitPlan {
    u8 ok;         // a plan was found (the scene plays it); 0: the scene is the quiet fallback (nobody is hit)
    u8 move;       // DH_M_*
    u8 win, vic;   // ports
    u8 nkeys;
    u8 taunt;      // a taunt is in the script
    u8 escalated;  // the percent had to be raised to the cap
    u8 place;      // the placement that worked (0: the spawn points)
    u16 hit;       // the scene tick of the first contact on the victim (the step in which the damage lands)
    u16 ko;        // the scene tick of the step the victim is out in (DH_NO: not within the search)
    u16 taunt_at;  // the scene tick the taunt's press starts (DH_NO: none)
    u16 free_at;   // the scene tick from which the winner's own pad is live
    u16 lap_on;    // the scene tick from which nobody is KO'd again (World.rules.lap), after the victim's KO
    u16 pre;       // the idle prefix that put the contact on its tick
    u16 dash;      // the approach's ticks
    u16 rest;      // the stop between the approach and the attack's press (ticks of a neutral stick)
    f32 pct;       // the victim's percent
    f32 x[2], y[2];   // the pair's placement (the winner's, the victim's), each in its own game's units
    s8 face[2];
    u8 on;         // the scene is the session's World (a plan may still be missing: ok 0)
    u8 _p2[5];
    u32 _p3;
    DhKey key[DH_KEYS];
} DayHitPlan;
_Static_assert(sizeof(DayHitPlan) % 8 == 0, "the plan is part of FsState, which has no implicit padding");

enum { DH_M_FSMASH, DH_M_USMASH, DH_M_DSMASH, DH_M_SPECIAL_SIDE, DH_M_SPECIAL_NEUTRAL, DH_M_COUNT };

typedef struct DayHitCfg {
    u32 hit_tick;   // the scene tick the contact is asked to land on
    bool taunt;     // script a taunt after the hit
    f32 pct;        // the victim's percent (0: dayhit_percent of its game)
} DayHitCfg;

typedef struct DayHitStats { u32 rollouts, ticks; } DayHitStats;

// The fixed high percent for a victim of that game (GameId): tuned per game so the strong attack reliably KOs from the stage's middle.
f32 dayhit_percent(s32 game);
// The plan, from `live`'s state: the two fighters standing in play (a fresh scene, pre-rolled). On success the live World is left PLACED and set up
// (positions, percent, one stock each) as the plan's rollouts began; on failure it is left as it was. `scratch` is a Sim from dayhit_scratch_new.
bool dayhit_plan(Sim *live, Sim *scratch, s32 win, s32 vic, const DayHitCfg *cfg, DayHitPlan *out, DayHitStats *stats);
Sim *dayhit_scratch_new(void);
void dayhit_scratch_free(Sim *s);
// The winner's pad for scene tick t: the plan's script; *live is set when the player's own pad takes over (t >= free_at, or no plan).
SmPad dayhit_pad(const DayHitPlan *p, u32 t, bool *live);
// The name of a move, for logs.
const char *dayhit_move_name(s32 m);
