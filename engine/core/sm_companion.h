// sm_companion.h — the movement of a companion body (ARCHITECTURE §2.9: a body its character drives
// through its own code; Rosalina's Luma in Smash 4 and Ultimate). The game decides what the companion
// does each frame (follow, fly, reel from a hit) and plays its motions; these move it, kinematically,
// with its own velocity (not a game's kinetic energies), and put it on the floor under it.
#pragma once
#include "sm_world.h"

// Following: its place is `front` in front of the leader (the leader's facing), at the leader's height.
typedef struct SmFollowParams {
    f32 front;
    f32 accel, limit;            // toward its place: speed gained per frame, the most
    f32 catch_range, catch_mul;  // farther than catch_range in x: accel and limit times catch_mul
} SmFollowParams;

// Launched: braking in x, falling.
typedef struct SmLaunchParams {
    f32 brake, gravity, max_fall;
} SmLaunchParams;

// v moved toward want by at most acc.
f32 sm_approach(f32 v, f32 want, f32 acc);
// This frame's velocity toward its place beside the leader: up to the limit by the accel, braking at once
// to the speed its distance allows (no overshoot); in y on the leader's floor with it when both stand at
// its height, else drawn to its height.
void sm_companion_follow(const Entity *lead, const Entity *e, f32 vel[2], const SmFollowParams *p);
// This frame's velocity for a launched companion.
void sm_companion_launched(f32 vel[2], const SmLaunchParams *p);
// After it moved: on the floor under it when it came down to one (any floor, drop-through included:
// its y snapped, vel[1] 0; SM_GROUND), off the floor it stood on (SM_AIR), or no change (-1). Sets
// Entity.coll.floor_line.
s32 sm_companion_floor(World *w, Entity *e, f32 vel[2]);
