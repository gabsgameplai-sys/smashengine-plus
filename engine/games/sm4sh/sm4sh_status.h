// sm4sh_status.h — Smash 4's movement statuses (sm4sh_status.c), kinetic energies (sm4sh_kinetic.c)
// and ground collision (sm4sh_env.c): the pieces sm4sh_game.c's phases call.
#pragma once
#include "sm4sh_game.h"

// --- statuses (sm4sh_status.c) ---
// The status's exec: per-frame work before the motion advances (walk/run speed, jump squat).
void sm4sh_status_exec(World *w, Entity *e);
// The status's main: transition checks after the move and the ground correction.
void sm4sh_status_main(World *w, Entity *e);
// Setting a status up (pre: situation, kinetic type; init: motion, work) and leaving one.
void sm4sh_status_enter(World *w, Entity *e, s32 status);
// The common walk with a status's own three motions (slow, middle, fast): Donkey Kong's cargo walk (sm4sh_cargo.c)
void sm4sh_walk_init_with(World *w, Entity *e, const s32 *k);
bool sm4sh_walk_from_buster(const World *w, const Entity *e, s32 old);   // Mega Man's Walk out of his walking buster 0x15A (keeps its walk)
void sm4sh_walk_exec_with(World *w, Entity *e, const s32 *k);
void sm4sh_walk_hold_init(World *w, Entity *e, s32 motion, f32 top);   // the inhale's hold walk: one motion, its rate linear in the speed
void sm4sh_walk_hold_exec(World *w, Entity *e);
// The ground and air transition groups as an MSC status calls them (the MSC's scripts 39 and 49, run
// natively: sm4sh_msc_sys.c); true when they changed the status.
bool sm4sh_group_ground(World *w, Entity *e);
bool sm4sh_group_ground_lw3(World *w, Entity *e);   // the ground group without the squat and the turn (AttackLw3's terms)
bool sm4sh_group_air(World *w, Entity *e);
bool sm4sh_group_jump(World *w, Entity *e);
bool sm4sh_group_special_ground(World *w, Entity *e);
// Mewtwo, Ness and Lucas: their air jump is the motion's root rise (kinetic 0x4F) and their aerial out of it keeps that rise (sm4sh_attack.c)
bool sm4sh_jump_aerial_motion(const World *w, const Entity *e);
bool sm4sh_motion2_ended(World *w, const Entity *e);   // (sm4sh_kinetic.c)

// --- kinetics (sm4sh_kinetic.c) ---
// Kinetic types (the MSC's init_settings argument; claim sm4sh.kinetic.types).
enum {
    S4KT_JUMP = 1, S4KT_JUMP_AERIAL = 2, S4KT_FLY = 3, S4KT_RUN_STOP = 7, S4KT_STOP_ONLY = 0xD, S4KT_MOTION_AIR = 0x11, S4KT_MOTION_LOOP = 0xE, S4KT_MOTION = 0xF,
    S4KT_MOTION_FALL = 0x13, S4KT_DASH = 0x1B, S4KT_UNIQ = 0x32, S4KT_RESET = 0x33, S4KT_RESET_NORMAL = 0x34,
    S4KT_TURN = 0x35,
    S4KT_WALL_JUMP = 0x29,   // the wall jump once its still frames are out (claim sm4sh.wall.jump-kinetic)
    S4KT_CLING_JUMP = 0x2B,  // the cling's jump (claim sm4sh.wall.cling-jump)
    S4KT_REFLECT_LR = 0x24, S4KT_REFLECT_U = 0x25,   // the tumble's bounce off a wall / a ceiling (claim sm4sh.wall.reflect)
    S4KT_REFLECT_D = 0x55,   // the tumble's bounce off the floor (claim sm4sh.wall.floor-bounce)
    S4KT_PASSIVE_WALL = 0x27, S4KT_PASSIVE_WALL_JUMP = 0x28,   // the wall tech's and its jump's once their still frames are out (claim sm4sh.wall.passive)
    S4KT_CLING_FALL = 0x2C,  // the cling let go with the stick down (claim sm4sh.wall.cling-options)
    // the ledge's (claim sm4sh.kinetic.cliff): 0x14 CliffCatchMove (a fixed step to where the catch motion
    // starts), 0x15 / 0x16 the fighter placed at the ledge plus the motion's TransN (0x16 lands on the floor
    // past the edge), 0x17 CliffRobbed (a fixed backward speed and a hop), 4 / 5 the ledge jump, 0x5A DamageFall
    S4KT_CLIFF_JUMP = 4, S4KT_CLIFF_JUMP3 = 5, S4KT_CLIFF_MOVE = 0x14, S4KT_CLIFF = 0x15, S4KT_CLIFF_GROUND = 0x16,
    S4KT_ROBBED = 0x17, S4KT_DAMAGE_FALL = 0x5A,
    S4KT_SHIELD_BREAK = 0x23,   // ShieldBreakFly / Fall (the probe's 35): the gravity energy alone (claim sm4sh.guard.break)
    // the specials' (Fox's SpecialLw family, sys 0x10 selector 0): 6 on the ground as MOTION, 0xA in the air as
    // MOTION_FALL (the speed carried into gravity and control; claim sm4sh.kinetic.special)
    S4KT_SPECIAL_GROUND = 6, S4KT_SPECIAL_AIR = 0xA,
    // the super jump's (Mario's family of up specials; claims sm4sh.kinetic.sjp-air, sm4sh.kinetic.sjp-dir): 0x40 from the floor, 0x41 the air
    // start, 0x42 the air climb
    S4KT_SLIP = 0x52,        // Slip (0x83): the speed carried braking by the ground friction, no root motion (claim sm4sh.diddy.banana-slip)
    S4KT_SJP = 0x40, S4KT_SJP_AIR = 0x41, S4KT_SJP_AIR_TRANS = 0x42,
};
void sm4sh_change_kinetic(World *w, Entity *e, s32 type);
// The approximate specials' KineticModule natives (sm4sh_kinetic.c): reset an energy, set its brake (which
// 0), stable speed (1) or limit (2).
// The motion energy's reset type of an approximate special's kinetic type 6: the carried speed brakes by the ground friction and
// the animation's root motion moves nothing (not even through a hit's creep).
#define S4_MOT_BRAKE 24
#define S4_MOT_2ND 25   // (the motion energy on the second motion's TransN: kinetic 0x50)
// An energy that only shows its speed (an approximate special's: Dolphin Slash's motion energy after its rise, the air Dancing Blade's
// control energy); it moves nothing and is not updated.
#define S4_ENERGY_SHOW 99
// An energy a status's own code updates each tick (sm4sh_msc_sys_s4x.c: Villager's Balloon Trip in the control energy); it moves the fighter.
#define S4_ENERGY_OWN 98
void sm4sh_energy_reset(World *w, Entity *e, s32 id, s32 type, f32 sx, f32 sy);
void sm4sh_gravity_accel(Entity *e, f32 accel);
void sm4sh_air_drift(World *w, Entity *e, f32 const_x, f32 braked_x);
void sm4sh_energy_add_momentum(World *w, Entity *e, f32 sx, f32 sy);   // ACMD Add_Momentum: x the stop energy, y gravity in the air
void sm4sh_energy_param(Entity *e, s32 id, u32 which, f32 vx, f32 vy, bool one);
void sm4sh_kinetic_air_launch(World *w, Entity *e, f32 vx, f32 vy);   // gravity at vy, control at vx (a fighter's own code: sm4sh_msc_sys_mii.c)
void sm4sh_kinetic_air_float(World *w, Entity *e, f32 vy, f32 accel);
void sm4sh_kinetic_float_end(World *w, Entity *e);
void sm4sh_kinetic_air_fall(World *w, Entity *e, f32 accel, f32 limit);
void sm4sh_kinetic_air_coast(World *w, Entity *e, f32 vx, f32 brake, f32 vy, f32 gmul);
void sm4sh_robot_burner_tick(World *w, Entity *e);   // (R.O.B.'s Robo Burner speed, each tick: sm4sh_kinetic.c)
void sm4sh_control_move_param(Entity *e, bool add, f32 v);
// Every enabled energy updates; the position moves by their sum.
void sm4sh_kinetics_update(World *w, Entity *e);
// The ledge-relative placement a cliff kinetic type moves the fighter to: the held ledge plus TransN at the
// motion's frame, forward along the facing, times the fighter's size.
Vec2 sm4sh_cliff_target(const World *w, const Entity *e);
void sm4sh_cliff_land_kinetic(World *w, Entity *e);
// --- the ledge (sm4sh_cliff.c) ---
// Per tick, before the status's exec: the regrab lockout and the whole-body timers count down.
void sm4sh_cliff_tick(World *w, Entity *e);
// The air statuses' ledge check (the MSC's script_51): true when it changed the status to CliffCatchMove.
bool sm4sh_cliff_check(World *w, Entity *e);
bool sm4sh_cliff_check_script(World *w, Entity *e);
// The cross-game ledge hooks (XgRules.ledge_held, .ledge_release; sm_xhit.h), in sm4sh_cliff.c.
s32 sm4sh_ledge_held(const World *w, const Entity *e, s32 *facing);
void sm4sh_ledge_release(World *w, Entity *e);
bool sm4sh_xg_jostle_box(const World *w, const Entity *e, f32 *lo, f32 *hi);   // XgRules.jostle_box
// Set-up, exec and main of the ledge statuses, DamageFall and CliffRobbed; false: not one of them.
bool sm4sh_cliff_enter(World *w, Entity *e, s32 status);
bool sm4sh_cliff_exec(World *w, Entity *e);
bool sm4sh_cliff_main(World *w, Entity *e);
// Leaving a status (its exit): the lockout after a ledge status, the catch intangibility cut short.
void sm4sh_cliff_exit(World *w, Entity *e, s32 next);
// After the ground correction: the air frames, a ledge status landing past the edge.
void sm4sh_cliff_env(World *w, Entity *e);
bool sm4sh_is_cliff_status(s32 status);
// The ledge a fighter facing `lr` can catch at floor line `line` (a floor's left end facing right, its right end facing left): its corner.
bool sm4sh_cliff_corner(const World *w, s32 line, s32 lr, Vec2 *p);
void sm4sh_air_frames(World *w, Entity *e);
// --- the tether (sm4sh_tether.c) ---
// At match load: a tether head that is a joint of its article's animation (Sm4shChar.teth_head; claim sm4sh.tether.article-head)
void sm4sh_tether_load(MatchAssets *a, Sm4shChar *c, struct Sm4shFs *fs);
// The hook head's place while the rope is out (the grab's flight and reel, the air tether): ThrowN's place (joint 26's boxes, the hold).
bool sm4sh_tether_head(const World *w, const Entity *e, Vec3 *out);
bool sm4sh_tether_head_shown(const World *w, const Entity *e, Vec3 *out);   // (drawn: and the hook's way back)
void sm4sh_tether_catch(World *w, Entity *e, Entity *v);
bool sm4sh_tether_keep_motion(const World *w, const Entity *e);
bool sm4sh_tether_z_back(const World *w, const Entity *e);   // (the head's boxes' z backward: Toon Link's hookshot)
bool sm4sh_tether_art_box(const World *w, const Entity *e, s16 bone);   // (a grab box an article's head carries: it takes no forearm)
bool sm4sh_tether_pull_main(World *w, Entity *e);
s32 sm4sh_tether_pull_spent(Entity *e);
// The air group's air catch (msc script_54), and the air tether's statuses 0xF1 .. 0xF4: set-up, exec (the hang's rope) and main.
bool sm4sh_tether_air_check(World *w, Entity *e);
bool sm4sh_tether_enter(World *w, Entity *e, s32 status);
bool sm4sh_tether_exec(World *w, Entity *e);
bool sm4sh_tether_main(World *w, Entity *e);
// --- the rebirth (sm4sh_rebirth.c) ---
bool sm4sh_rebirth_enter(World *w, Entity *e, s32 status);
bool sm4sh_rebirth_exec(World *w, Entity *e);
bool sm4sh_rebirth_main(World *w, Entity *e);
bool sm4sh_rebirth_on_platform(const Entity *e);
void sm4sh_rebirth_exit(World *w, Entity *e);
// --- jostle (sm4sh_jostle.c) ---
// The pair solve over every fighter, on the state the last tick left (before the fighters act).
void sm4sh_jostle_update(World *w);
// The box from the pose right after the motion advances.
void sm4sh_jostle_box(World *w, Entity *e);
// The jostle energy's update (in the kinetics) and the depth separation.
void sm4sh_jostle_energy(World *w, Entity *e);
void sm4sh_jostle_speed(World *w, Entity *e);
void sm4sh_jostle_off_exit(World *w, Entity *e);
// The enabled energies' sum, jostle excluded (KineticModule::get_sum_speed).
void sm4sh_sum_speed(const Entity *e, f32 out[2]);
void sm4sh_gravity_step(World *w, Entity *e);
void sm4sh_stop_step(World *w, Entity *e);   // (one step of the stop energy: its brake and limit)
void sm4sh_energy_enable(Entity *e, s32 id, bool on);
// The launch speed that climbs h under gravity g one frame at a time (claim sm4sh.jump.height-to-speed).
f32 sm4sh_jump_speed_y(f32 h, f32 g);

// --- ground (sm4sh_env.c) ---
void sm4sh_env_spawn(World *w, Entity *e);
// Ground correction after the move: follow the floor, land, or leave the ground.
void sm4sh_env_update(World *w, Entity *e);
f32 sm4sh_env_air_top(World *w, Entity *e);   // the airborne shape's top over the position, from the pose as it is now (sm4sh_env.c)
f32 sm4sh_run_off_slop(const World *w, const Entity *e);   // EnvRules.line_slop_run (sm4sh_env.c)
void sm4sh_set_situation(World *w, Entity *e, Situation s);
// GroundModule::is_ottotto(d): the floor ends less than d ahead of a grounded fighter.
bool sm4sh_is_ottotto(const World *w, const Entity *e, f32 d);
// The floor's end in direction dir (±1) of the floor the fighter stands on, following linked floor lines (sm4sh_env.c).
bool sm4sh_floor_end(const World *w, const Entity *e, s32 dir, f32 *x_end);
// Greninja's Shadow Sneak hold: his walk's motion energy factor (0.75 while the hold's flag is up, else 1; sm4sh_status.c).
f32 sm4sh_gekkouga_sneak_walk_mul(World *w, Entity *e);
f32 sm4sh_gekkouga_sneak_air_mul(World *w, Entity *e);
f32 sm4sh_gekkouga_sneak_turn_mul(World *w, Entity *e);

// What the harness serves for "collide": the traced end-of-tick result.
typedef struct Sm4shCollOracle {
    Vec3 pos;
    s32 ground;
} Sm4shCollOracle;

// --- motion (sm4sh_game.c) ---
// TransN's translation at a frame of a motion (model units; 0 without the bone or the animation).
Vec3 sm4sh_trans_at(const World *w, const Entity *e, s32 motion, f32 frame);
// The entrance's lift (presentation only): the world offset of TransN's translation while the fighter is in its entrance (S4ST_ENTRY). The
// game keeps the fighter's place still and its model shows the root motion: Kirby rides the Warp Star down from 150 above (claim
// sm4sh.entry.root-motion); the sim's pose takes TransN out as for every motion. 0 outside the entrance.
Vec3 sm4sh_entry_lift(const World *w, const Entity *e);
