// melee_env.h — Melee's environment collision: the bone-driven ECB (the collision diamond
// provider) and the collision calls the states make, with oracle feeding (ARCHITECTURE §5.1).
//
// Every coll_cb goes through melee_env_ground / melee_env_air. In a test they can take the
// real game's result for the tick (oracle point "collide"), so the states and physics can be
// verified apart from the resolver; otherwise the core resolver runs with Melee's EnvRules.
#pragma once
#include "melee_ground.h"
#include "sm_env.h"
#include "sm_world.h"

// What the harness serves for "collide": the traced end-of-tick result.
typedef struct MeleeCollOracle {
    Vec3 pos;
    s32 ground;        // 1 = on a floor after the move
    s32 floor_line;
    u32 env_flags;     // CollData.env_flags (Collide_*)
} MeleeCollOracle;

// CollData.env_flags bits (ref: melee src/melee/mp/forward.h)
enum {
    MELEE_COLLIDE_LWALL_MASK = 0x3F, MELEE_COLLIDE_RWALL_MASK = 0xFC0,
    MELEE_COLLIDE_LWALL_PUSH = 0x1, MELEE_COLLIDE_LWALL_HUG = 0x20, MELEE_COLLIDE_RWALL_PUSH = 0x40, MELEE_COLLIDE_RWALL_HUG = 0x800,
    MELEE_COLLIDE_CEIL_PUSH = 0x2000, MELEE_COLLIDE_CEIL_HUG = 0x4000,
    MELEE_COLLIDE_FLOOR_PUSH = 0x8000, MELEE_COLLIDE_FLOOR_HUG = 0x10000,
    MELEE_COLLIDE_LEFT_EDGE = 0x100000, MELEE_COLLIDE_RIGHT_EDGE = 0x200000, MELEE_COLLIDE_EDGE = 0x800000,
    MELEE_COLLIDE_LLEDGE_GRAB = 0x1000000, MELEE_COLLIDE_RLEDGE_GRAB = 0x2000000,
};

// Ground procedures (mpColl_8004ACE4's edge flag): what happens at the end of the floor.
typedef enum MeleeGround {
    MELEE_GROUND_RUN_OFF,  // flags 0: leave the floor (ref: mpColl_8004B108)
    MELEE_GROUND_TEETER,   // flags 1: stop at the edge when facing it and not pushing past (8004B4B0)
    MELEE_GROUND_STOP,     // flags 2: always stop at the edge (8004B2DC)
} MeleeGround;

// ECB (ref: mpcoll.c:mpColl_LoadECB_JObj) load flags
enum { MELEE_ECB_GROUNDED = 1, MELEE_ECB_NO_PAD = 4, MELEE_ECB_NARROW = 8, MELEE_ECB_SHORT = 0x10,
       MELEE_ECB_NO_LOCK = 0x100 /* a call without mpColl_LoadECB_inline's bottom lock (mpColl_80048768) */ };

// Air procedure flags (mpColl_80046904). MELEE_AIR_LEDGE looks for the ledges the fighter faces
// (mpCollSetFacingDir(facing), then flag 4); MELEE_AIR_LEDGE_BOTH for both (ft_CheckGroundAndLedge(gobj,
// 0): CLIFFCATCH_BOTH); MELEE_AIR_LEDGE_SET for the side already in MeleeExt.coll_facing (a move that
// passes its own direction, e.g. Rollout's ft_8008239C(gobj, x34.x, ...)). What the probe finds is in
// MeleeExt.env_flags (MELEE_COLLIDE_*LEDGE_GRAB) and ledge_left / ledge_right; melee_cliff_catch acts on it.
bool melee_env_ledge_snap(World *w, Entity *e, f32 add_y, f32 add_h);   // ftCo_800C3A14
enum { MELEE_AIR_STAY_AIRBORNE = 1, MELEE_AIR_PLATFORM_CB = 2, MELEE_AIR_LEDGE = 4, MELEE_AIR_LEDGE_BOTH = 8,
       MELEE_AIR_LEDGE_SET = 16 };

// Grounded move; true while on the floor. `ecb_flags` is the LoadECB mode the caller uses.
bool melee_env_ground(World *w, Entity *e, MeleeGround mode, u32 ecb_flags);
// Airborne move; true if it touched a floor. land_platforms: whether drop-through platforms
// can be landed on this frame (the state's platform callback, e.g. ftCo_80096CC8: not while
// holding down).
bool melee_env_air(World *w, Entity *e, u32 air_flags, bool land_platforms);
// The same with the ECB loaded with other LoadECB flags (mpColl_LoadECB_inline(coll, f): 0xA narrow,
// e.g. mpColl_80048160 for a fighter on a ledge; melee_env_air uses 6).
bool melee_env_air_ecb(World *w, Entity *e, u32 air_flags, bool land_platforms, u32 ecb_flags);
// The same with a fixed ECB (ref: mpcoll.c:mpColl_80042C58 via ft_80082888 / ft_80082978 /
// ft_8008239C / ft_800824A0: a move whose body is a box of its own, e.g. Rollout's ball).
bool melee_env_ground_box(World *w, Entity *e, MeleeGround mode, const Diamond *box);
bool melee_env_air_box(World *w, Entity *e, u32 air_flags, bool land_platforms, const Diamond *box);
// ref: ft_0819.c:ft_800819A8 — the ECB bottom's span at the frame's start, for landing on items (the air moves above check it)
void melee_stomp_begin(const World *w, Entity *e);

// The ledge probe (EnvRules.ledge): the box sweep of mpcoll.c:mpColl_80044164 / mpColl_800443C4.
void melee_env_ledge(World *w, Entity *e, Vec2 prev, Vec2 pos, const Diamond *d);
// The corner of a ledge a fighter facing `facing` hangs from: the left end of the ledge's floor chain
// for 1, the right end for -1 (ref: mplib.c:mpLib_80053ECC_Floor / mpLib_80053DA4_Floor).
Vec2 melee_env_ledge_corner(const World *w, s32 line, s32 facing);

// ECB provider hooks.
void melee_env_spawn(World *w, Entity *e);           // ref: ft_081B.c:ft_80081B38 + ft_80082A68
// A split match's twin placed where it wakes (sm_split.h): its collision afresh at its position, the ECB from its pose,
// standing on floor_line (its view's; -1 or out of the line's reach: airborne).
void melee_env_place(World *w, Entity *e, s32 floor_line);
void melee_env_lock_ecb(Entity *e, s32 frames);      // ref: ftcommon.c:ftCommon_8007D5D4 (lock part)
void melee_env_unlock_ecb(Entity *e);                // ref: ftcommon.c:ftCommon_UnlockECB

// ref: ft_081B.c:ft_GetGroundFrictionMultiplier (the floor material's traction)
f32 melee_env_friction_mul(const World *w, const Entity *e);
// Is there a wall between two fighters' ECB centres? (ref: ft_081B.c:ft_80084CE4 with
// mpCheckRightWall / mpCheckLeftWall: a grab through a wall fails)
bool melee_env_wall_between(const World *w, const Entity *a, const Entity *b);

// ref: mplib.c:mpLib_80056C54 — the point `dist` along the floor chain from the floor point under `pos` (forward
// toward the line's right end for dist > 0, back for dist < 0; the chain's next/prev lines are followed), false when
// the chain ends first or `line` is not a floor under `pos`. *out is the point when true.
bool melee_env_floor_walk(const World *w, s32 line, Vec3 pos, f32 dist, Vec3 *out);

// ref: mplib.c:mpLib_8005199C_Floor + mpLib_8004DD90_Floor — a floor line whose x range holds p.x and that p is above
// both ends of (the nearest of them here; the game takes the first in its line list), and the vertical distance from p
// to it (<= 0 for p above it).
bool melee_env_floor_under(const World *w, Vec3 p, s32 *line, f32 *dist);
// ref: mplib.c:mpLinesConnected — target is start or follows it along the next links of one kind of line
bool melee_env_lines_connected(const World *w, s32 start, s32 target);

// ref: mplib.c:mpCheckFloor on the segment a-b (no callback): the crossing nearest a and its line (melee_dyn.c)
bool melee_check_floor(const World *w, f32 ax, f32 ay, f32 bx, f32 by, Vec2 *out, s32 *line);

// Floor endpoints (mpFloorGetLeft / mpFloorGetRight) of the entity's floor line.
bool melee_env_floor_edge(const World *w, const Entity *e, bool right, Vec2 *out);

// Another game's stage (sm_env.h EnvRules, sm_assets.h StageView): Melee's floor materials through the
// shared SM_MAT_* by their traction (ice, the slippery and grippy ones), and its ledge flag (LINE_FLAG_LEDGE
// in StageVertex.game_flags) from the shared surface flags.
u32 melee_material_out(u32 native);
u32 melee_material_in(u32 shared);
u32 melee_surface_in(u32 surf, u8 kind);

// Melee's parameters for the core resolver (an initializer, so GameModule tables can embed it).
#define MELEE_ENV_RULES                                                                         \
    {                                                                                           \
        .substep_max = 6.0F, .edge_teeter_inset = 0.0F, .edge_teeter_stick_away = 60,           \
        .edge_stop_wall_probe = 1.0F, .ledge_reach = 5.0F, .ceil_heavy_vel_y = 0.0F,            \
        .floor_follow_links = true, .ledge_occupancy = true, .diamond_substeps = true,         \
        .floor_offset = 0.0001F, .land_at_offset = true, .line_slop = 0.1F, .land_origin = true, .leave_keeps_y = true, \
        .land_follow_links = true, .ground_cross_mid = true,                                    \
        .wall_passes = 2, .ground_ceiling = true, .ledge = melee_env_ledge,                     \
        .line_link = melee_line_link, .remap = melee_line_remap, .line_speed = melee_ground_speed, \
        .line_contact = melee_ground_contact,                                                   \
        .material_out = melee_material_out, .material_in = melee_material_in,                   \
        .surface_in = melee_surface_in,                                                         \
    }
