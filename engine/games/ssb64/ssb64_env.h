// ssb64_env.h — SSB64's calls into environment collision, with oracle feeding (ARCHITECTURE §5.1).
//
// Every map callback goes through these two functions. In a test they can take the real game's
// result for the tick (oracle point "collide"), so states and physics can be verified before or
// independently of the core resolver.
#pragma once
#include "sm_world.h"

// What the harness serves for "collide": the traced end-of-tick result.
enum { SSB64_COLL_LANDED = 1 << 0, SSB64_COLL_FLOOREDGE = 1 << 1, SSB64_COLL_CLIFF = 1 << 2 };
typedef struct SSB64CollOracle {
    Vec3 pos;
    s32 ground;        // 1 = on a floor after the move
    s32 floor_line;
    u32 events;        // SSB64_COLL_*
} SSB64CollOracle;

// Grounded move with an edge policy; true if still on a floor. Sets SM_COLL_FLOOREDGE in
// coll.mask_stat when a teeter snap happened.
bool ssb64_env_ground(World *w, Entity *e, EdgePolicy edge);
// Airborne move; returns SM_ENV_* events.
u32 ssb64_env_air(World *w, Entity *e, u32 flags);
// A default collision pass (walls, ceiling, floor contact without landing) sweeping from `from`
// to the fighter's current position, as the game runs when a fighter lets go of a ledge: the
// body is pushed out of the stage it hangs against. It runs mid-tick, so it is never fed.
// ref: mpcommon.c mpCommonRunFighterCollisionDefault
void ssb64_env_sweep_from(World *w, Entity *e, Vec3 from);
