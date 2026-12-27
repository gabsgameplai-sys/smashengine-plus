// Ultimate effects: the launched burn's request schedule and the dust sprites' size rule (presentation only, never sim state).
#ifndef ULT_VFX_BURN_H
#define ULT_VFX_BURN_H

#include <stdbool.h>
#include "sm_types.h"

struct World;

// claim ult.vfx.burn-launched (tier 4, ONE recording: Edge's Flare at Fox, sp_edge_flare_hit 373-449; the other fire hits' stuns are 5 to 27 and keep the
// old schedule): a fire hit that leaves the victim in 30 or more frames of hitstun repeats SYS_DAMAGE_FIRE on the damage joint not every 4 ticks but on
// a schedule that slows: ticks 0, 4, 8, 12, 16 after the request's tick + 1, then every 8 until 40, then 48 (size 1.2) and every 6 after that to 72.
// The repeat at 12 is SYS_DAMAGE_FIRE_FLY on the head joint instead (the tick the victim leaves the floor; a guess that it is the floor and not the tick count).
// A later hit on the same victim restarts the schedule (the game's 377 follows the first hit's 374 at 3, never 378).
#define VBURN_LAUNCH_STUN 30.0F
f32 vburn_victim_stun(const struct World *w, s32 ent);   // the hitstun of the fighter now (0 if it is not an Ultimate fighter)
// What is due `dt` ticks after the burn's first request: 0 nothing, 1 SYS_DAMAGE_FIRE, 2 SYS_DAMAGE_FIRE_FLY; *size is the request size; *last is set
// when the schedule is over after this one (dt past it returns 0 and *last true).
int vburn_burn_due(u32 dt, f32 *size, bool *last);

// the set family: 0 landing / dash / run, 1 smash (SYS_ATK_SMOKE), 2 turn / brake (SYS_TURN_SMOKE), 3 down

#endif
