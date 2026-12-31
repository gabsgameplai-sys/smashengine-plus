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

// The follow law of Rosalina's Luma, the same in Smash 4 and Ultimate (each game's numbers: claims ult.w53a.luma-follow,
// sm4sh.tico.follow-law). Its place moves toward the target (the leader's place of the tick before plus `off`, x by `side`)
// at a speed that is the smaller of limit x min(distance / range, 1) and the last speed + accel (both x damage_mul), at
// least 0.01, never past the target; the leader's own displacement of this tick is added by (1 - distance / sync_range)
// per axis (all of it within a tenth of the range). Each axis of the target vector and of the displacement has a 0.01
// dead zone. Called in the companion's move, after the leader's own move and before her collide (her displacement is
// then her speed: a landing's last fall step is in it).
typedef struct SmFollowLaw {
    f32 accel, limit, range;     // speed gained per frame; the most; the distance that reaches it
    f32 sync_range;              // the leader's displacement is added in full within a tenth of this
    f32 min_speed;               // the last speed is at least this (Ultimate's param_tico follow_speed)
    f32 damage_mul;              // accel and limit times this (the companion's damage slows it: ult_tico.c)
} SmFollowLaw;
// vel[] gets this frame's velocity; *speed is the law's last speed (kept by the caller, 0 at rest).
void sm_companion_follow_law(const Entity *lead, const Entity *e, f32 ox, f32 oy, s32 side, const SmFollowLaw *p, f32 *speed, f32 vel[2]);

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
