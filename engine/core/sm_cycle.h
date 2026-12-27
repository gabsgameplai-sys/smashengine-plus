// sm_cycle.h — a stage cycle: the match's stage changes to another game's mid-match, the fighters playing on
// uninterrupted (research/crossgame.md §23; FRONTEND.md "Stage cycle").
//
// The match's assets hold every stage of the cycle (MatchAssets.cycle, sm_assets.h): stage 0 is the match's own, the
// others derived copies that differ in their stage, its views and its game's words (as a split's side B). The World
// holds which one is in place (CycleState.at); the Sim's assets pointer follows it (sim_cycle_bind). A swap
// (cycle_swap) happens at the end of a tick, inside the sim, so a replay, a resimulation and every peer swap on the
// same tick:
//   - the stage's moving state starts over on the new stage (world_reset_stage: its objects at their start, its game's
//     block zeroed, the runtime pieces gone), the old stage's own entities (SM_KIND_STAGE) leave;
//   - every other entity keeps its slot, game, state, motion, percent and timers. Its position is carried by the
//     offset between the two stages' main floors (the longest floor's middle, each game in its own view's units:
//     about zero between the common stages, whose main floors are all at y 0 about x 0); its collision lines are the
//     old stage's and are cleared, and a grounded body is put back on the new stage's floor under it at the same
//     height above it (same state, same ground speed); an airborne one keeps its motion.
// When: the swap to stage k is due at start + k * every (a slot less than half an interval after the last swap is skipped) (start: the countdown's GO, or the cycle's first tick), and
// waits for a moment where it is safe (cycle_safe): every grounded body has a floor of the new stage under it within
// reach, no airborne body would be inside the new stage's ground, nobody holds a ledge, every fighter is 25 canonical units
// or more inside the new stage's blast zone (a swap never KOs). Past `defer` ticks of waiting
// it happens anyway, and a body without a floor (or on a ledge) is placed by its game's wake (sim_place_body: standing
// on the nearest floor in reach, else falling): that loses its state, which is why the swap waits first.
#pragma once
#include "sm_types.h"

typedef struct World World;
typedef struct Sim Sim;
typedef struct MatchAssets MatchAssets;

#define SM_CYCLE_MAX 8

// World.cycle: POD, snapshotted. on 0: no cycle (everything zero).
typedef struct CycleState {
    u8 on;
    u8 n;              // stages in the cycle (2..SM_CYCLE_MAX)
    u8 at;             // the stage in place (0: the match's own)
    u8 from;           // the stage before the last swap
    u32 every;         // ticks between swaps
    u32 defer;         // ticks a due swap may wait for a safe moment
    u32 start;         // the tick the schedule counts from (0: the countdown's GO, set when it comes)
    u32 last_swap;     // the tick of the last swap's step (0: none yet)
    u32 swaps;         // swaps made (diagnostics, tests)
    u32 forced;        // bodies placed by their game's wake at a forced swap (diagnostics, tests)
    u32 _pad;
    f32 dx, dy;        // the last swap's offset, canonical units (the new stage's main floor less the old one's)
} CycleState;

// A cycle of n stages (the assets' stage 0 and its MatchAssets.cycle[0 .. n-2]) from now: a swap every `every` ticks
// counted from the countdown's GO (or from now without a countdown), each waiting up to `defer` ticks for a safe
// moment. After sim_start_match (and sim_countdown_enable). False if the assets don't hold n stages.
bool sim_cycle_enable(Sim *s, s32 n, u32 every, u32 defer);
// The Sim's assets for the stage in place: `base` is the match's (stage 0, holding the cycle); outside a cycle the Sim
// keeps `base`. Call after anything that sets Sim.assets from the match's assets (sim_init does it; a frontend that binds
// its assets again after a snapshot load calls it too; sim_load does it from the base it last saw).
void sim_cycle_bind(Sim *s, const MatchAssets *base);
// The assets of stage k of a cycle (k 0: base itself), NULL past the cycle.
const MatchAssets *cycle_assets(const MatchAssets *base, s32 k);
// The end of a tick (sim_step): a due swap, when safe or forced.
void cycle_step(World *w);
// Would a swap to stage `to` carry every body without placing one (the rules above)?
bool cycle_safe(World *w, s32 to);
// The swap itself (cycle_step calls it; tests may call it between steps). False when `to` isn't a stage of the cycle.
bool cycle_swap(World *w, s32 to);
// A stage's main floor in the view of game g (its units): the middle of its longest floor line (polylines summed), and
// that point's height. False when it has no floor.
bool cycle_main_floor(const MatchAssets *a, u16 game, u8 xg_size, f32 *x, f32 *y);
