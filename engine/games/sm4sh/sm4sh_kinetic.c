// sm4sh_kinetic.c — Smash 4's kinetic energies (KineticModule and the fighter energies).
//
// A fighter's velocity is the sum of eight energies, the probe's energy0..7 (claim
// sm4sh.kinetic.energy-ids): 0 motion (root motion), 1 gravity, 2 control (stick-driven: dash, air
// drift, turn), 3 stop (carried speed braking away: RunBrake), 4 damage, 5 wind, 6 ground movement,
// 7 jostle. The status's kinetic type decides which are on and how each is reset. Their code is
// native (cross_f.rpx, no symbols); what each does here is Ultimate's matching energy (13.0.2 main,
// engine/games/ultimate/ult_kinetic.c) with Smash 4's constants, fitted to the probe's per-energy
// speeds (claims sm4sh.kinetic.*). They are mirrored into the core's Kinetics channels
// (ARCHITECTURE §2.3): motion -> KIN_GAME0, gravity -> KIN_GAME1, control -> KIN_SELF,
// stop -> KIN_GAME2, damage -> KIN_KNOCKBACK, wind -> KIN_WIND, ground movement -> KIN_PLATFORM,
// jostle -> KIN_JOSTLE.
#include <stdio.h>
#include <string.h>

#include "sm4sh_fighters.h"
#include "sm4sh_msc.h"
#include "sm4sh_status.h"

static const u8 kChannel[S4_KE_COUNT] = {
    KIN_GAME0, KIN_GAME1, KIN_SELF, KIN_GAME2, KIN_KNOCKBACK, KIN_WIND, KIN_PLATFORM, KIN_JOSTLE,
};

// Reset types.
enum { CTRL_FALL_ADJUST = 0, CTRL_DASH = 5, CTRL_TURN = 10, CTRL_MOVE = 11 };
#define FLY_CONTROL_MUL 0.8F   // status Fly's horizontal scale (claim sm4sh.fly.air-control)
enum { MOT_GROUND_LOOP = 0, MOT_GROUND = 2, MOT_AIR = 4, MOT_CLIFF_MOVE = 20, MOT_CLIFF = 21, MOT_CONST = 23, MOT_BRAKE = S4_MOT_BRAKE };
enum { FP_CLIFF_JUMP_X = 67, FP_CLIFF_JUMP_Y = 68 };
enum { CP_ROBBED_SPEED_X = 123, CP_ROBBED_JUMP_MUL = 124 };

// The energies' hard speed limits (Ultimate's ground_speed_limit, air_speed_x/y_limit) aren't
// identified among fighter_param_common's fields and no movement trace reaches one: none here.
static f32 fp(World *w, Entity *e, u32 k) { return sm4sh_fp(w, e, k); }
static f32 cp(World *w, Entity *e, u32 k) { return sm4sh_cp(w, e, k); }
static bool on(const Sm4shExt *x, int id) { return (x->en_on >> id) & 1; }

void sm4sh_energy_enable(Entity *e, s32 id, bool v)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (v) x->en_on |= 1u << id;
    else x->en_on &= ~(1u << id);
}

void sm4sh_sum_speed(const Entity *e, f32 out[2])
{
    const Sm4shExt *x = sm4sh_cext(e);
    out[0] = out[1] = 0.0F;
    for (int i = 0; i < S4_KE_COUNT; i++)
        if (on(x, i) && i != S4_KE_JOSTLE && x->en[i].reset != S4_ENERGY_SHOW) {
            out[0] += x->en[i].speed[0];
            out[1] += x->en[i].speed[1];
        }
}

// claim sm4sh.jump.height-to-speed: v0 = sqrt(2gh) + g/2 (Ultimate's get_jump_speed_y,
// sqrt(2h/g)·g + g/2, is the same quantity).
f32 sm4sh_jump_speed_y(f32 h, f32 g) { return sm_sqrtf(2.0F * g * h) + g * 0.5F; }

// Past ±stable the acceleration becomes a brake of `brake` that stops at ±stable (stable < 0 or
// brake <= 0: unchanged). ref: Ultimate main+0x47B460 KineticUtility::brake_speed_sub; Smash 4's
// dash shows it (Fox 2.4 -> 2.34 -> 2.28 -> 2.22 -> 2.184: claim sm4sh.kinetic.dash-brake).
static f32 brake_sub(f32 v, f32 a, f32 m, f32 b)
{
    if (m < 0.0F || !(b > 0.0F)) return a;
    if (v + a > m) {
        if (m == 0.0F || a > -b) a = -b;
        if (v + a < m) a = m - v;
    } else if (v + a < -m) {
        if (m == 0.0F || a < b) a = b;
        if (v + a > -m) a = -m - v;
    }
    return a;
}

// One step of a KineticEnergyNormal: per axis the acceleration braked to the stable speed, then
// the speed limited.
static void process(Sm4shEnergy *en)
{
    if (en->accel[0] == 0.0F && en->accel[1] == 0.0F && en->speed[0] == 0.0F && en->speed[1] == 0.0F) return;
    for (int i = 0; i < 2; i++) {
        f32 v = en->speed[i];
        f32 a = brake_sub(v, en->accel[i], en->stable[i], en->brake[i]);
        v += a;
        f32 l = en->limit[i];
        if (l >= 0.0F && v != 0.0F && sm_absf(v) > l) v = v > 0.0F ? l : -l;
        en->speed[i] = v;
    }
}

static void setup(Entity *e, int id, s32 reset, f32 sx, f32 sy)
{
    Sm4shEnergy *en = &sm4sh_ext(e)->en[id];
    memset(en, 0, sizeof *en);
    en->speed[0] = sx;
    en->speed[1] = sy;
    en->limit[0] = en->limit[1] = -1.0F;
    en->reset = reset;
    en->lr = (f32)e->posture.facing;
}

// --- control ---------------------------------------------------------------------------------------------

static void control_setup(World *w, Entity *e, s32 reset, f32 sx)
{
    setup(e, S4_KE_CONTROL, reset, sx, 0.0F);
    Sm4shEnergy *en = &sm4sh_ext(e)->en[S4_KE_CONTROL];
    switch (reset) {
    case CTRL_DASH: {
        // the dash speed forward, or added to a speed carried the other way (Mario's turn dash out
        // of RunBrake: 0.205 - 1.6 = -1.395; claim sm4sh.kinetic.dash-carry)
        f32 s = en->lr, d = fp(w, e, SM4SH_FP_DASH_INITIAL);
        en->speed[0] = s * sx < 0.0F ? sx + s * d : s * d;
        en->limit[1] = 0.0F;
        en->stable[0] = fp(w, e, SM4SH_FP_RUN_MAX);
        // Sonic's own Dash pre line starts kinetic type 0x76 instead of the common 0x1B: the dash's control energy tops out
        // at 3.0 and the Run (max 3.5) takes over from there (claim sm4sh.sonic.dash-cap, the S4-17 recording).
        const char *kn = sm4sh_kind_name(sm4sh_char(w, e)->base.kind);
        if (kn && !strcmp(kn, "sonic") && en->stable[0] > 3.0F) en->stable[0] = 3.0F;
        en->stable[1] = -1.0F;
        en->brake[0] = fp(w, e, SM4SH_FP_GROUND_FRICTION) * cp(w, e, SM4SH_CP_RUN_BRAKE_MUL);
        en->mul_x = fp(w, e, SM4SH_FP_RUN_ACCEL_MUL);
        en->add_x = fp(w, e, SM4SH_FP_RUN_ACCEL_ADD);
        break;
    }
    case CTRL_FALL_ADJUST: {
        f32 st = fp(w, e, SM4SH_FP_AIR_SPEED);
        if (sm_absf(en->speed[0]) > st) en->speed[0] = en->speed[0] < 0.0F ? -st : st;
        en->stable[0] = st;
        en->stable[1] = -1.0F;
        en->brake[0] = fp(w, e, SM4SH_FP_AIR_FRICTION);
        en->limit[1] = 0.0F;
        en->mul_x = fp(w, e, SM4SH_FP_AIR_ACCEL_MUL);
        en->add_x = fp(w, e, SM4SH_FP_AIR_ACCEL_ADD);
        break;
    }
    case CTRL_MOVE:
        // a status's own ground movement from the stick (Dedede's Jet Hammer walk, SpecialLwWalk 0x171's init: reset type 0xB at the speed
        // it had, KineticModule 0x16 / 0x17 its stick factor and add, 0x14 / 0x15 its stable speed and limit = his vl row 0 (0.7); the speed
        // reads 0.7 from the first tick with the stick at 1, sp_dedede_lw_walk 401; claim sm4sh.kinetic.control-move). Until the status sets
        // them: no stick response and the walk's top speed. Its brake is the air friction (the stick let go on SpecialLwWalk's last tick:
        // 0.7 -> 0.694 before the hold's stop energy takes it, sp_dedede_lw_walk 440; a fit, claim sm4sh.kinetic.control-move)
        en->stable[0] = fp(w, e, SM4SH_FP_WALK_MAX);
        en->stable[1] = -1.0F;
        en->limit[1] = 0.0F;
        en->brake[0] = fp(w, e, SM4SH_FP_AIR_FRICTION);
        break;
    case CTRL_TURN:
        en->stable[0] = fp(w, e, SM4SH_FP_WALK_MAX);
        en->stable[1] = -1.0F;
        en->limit[1] = 0.0F;
        en->brake[0] = fp(w, e, SM4SH_FP_GROUND_FRICTION);
        en->mul_x = fp(w, e, SM4SH_FP_WALK_ACCEL_MUL);
        en->add_x = fp(w, e, SM4SH_FP_WALK_ACCEL_ADD);
        break;
    default:
        break;
    }
}

// Acceleration from the stick (add · sign + mul · stick), the stable speed scaled by |stick| for
// this step. Smash 4's dash has no hold at its speed: it brakes toward the run speed from its first
// update (claim sm4sh.kinetic.dash-brake).
static void control_update(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    Sm4shEnergy *en = &x->en[S4_KE_CONTROL];
    if (en->reset == S4_ENERGY_SHOW || en->reset == S4_ENERGY_OWN || x->air_ctrl_off) return;   // (Disallow_Certain_Movements(2): sm4sh.acmd.momentum)
    f32 sx = x->pad.stick[0];
    // (the Dash's control takes the stick's forward part only: on the tick a stick turned back makes it a TurnDash the energy brakes by the
    // ground friction to the 0 a stick at rest asks, before the Dash's exit keeps its 0.67: Olimar 1.47 -> 0.9447 (pk_fol_dashturn 305), Fox's
    // mashed turns -2.4 -> -1.5678, 0.9833 -> 0.6186 (nrm_hold_mario_fox_mashs 470, 472); the reversed stick's acceleration gave 0.8997.
    // Claim sm4sh.dash.turn-brake)
    if (en->reset == CTRL_DASH && x->status == S4ST_DASH && sx * en->lr < 0.0F) sx = 0.0F;
    f32 stable0 = en->stable[0];
    f32 add = sx != 0.0F ? en->add_x : 0.0F;
    f32 a = (sx > 0.0F ? add : sx < 0.0F ? -add : 0.0F) + sx * en->mul_x;
    // (a Turn under Greninja's Shadow Sneak hold speeds up by 0.6 of its plain acceleration, the run factor the hold puts on his params:
    // sp_gekkouga_s_hold_turn 393 .. 402, -0.036 a tick for -0.06; claim sm4sh.gekkouga.shadow-sneak)
    if (en->reset == CTRL_TURN) a *= fp(w, e, SM4SH_FP_TURN_ACCEL_MUL) * sm4sh_gekkouga_sneak_turn_mul(w, e);
    en->accel[0] = a;
    en->accel[1] = 0.0F;
    en->stable[0] = en->stable[0] * sm_absf(sx);
    process(en);
    en->stable[0] = stable0;
    // (Greninja's Shadow Sneak hold in the air: his air speed is held to half his maximum air speed (1.18: 0.59), a limit on the step's result, the
    // stick's target and the air friction as before: gk_s_walkoff2 416 .. 459 walked off at -0.916, -0.59 from the next tick with the stick at
    // -0.9; gk_s_air_hold's drift brakes by the friction. R10-S4-FIGHTLEFT; claim sm4sh.gekkouga.shadow-sneak)
    const f32 sneak = en->reset == CTRL_FALL_ADJUST ? sm4sh_gekkouga_sneak_air_mul(w, e) : 1.0F;
    if (sneak < 1.0F) {
        const f32 cap = fp(w, e, SM4SH_FP_AIR_SPEED) * sneak;
        if (sm_absf(en->speed[0]) > cap) en->speed[0] = en->speed[0] < 0.0F ? -cap : cap;
    }
}

// --- gravity ----------------------------------------------------------------------------------------------

// Diddy's Rocketbarrel in the air (claim sm4sh.diddy.barrel-air-charge, fitted on sp_diddy_hi_air_charge / _fall_charge): the start's speed up and
// the charge's share of his gravity and fall speed. His up special row holds 0.5 in columns 2 and 3; the stick's dead zone is column 2's
// (barrel_step), and which column (if any) these are is not told apart, so they stand as the measured numbers.
#define DIDDY_BARREL_AIR_HOP 0.5F
#define DIDDY_BARREL_CHARGE_FALL 0.5F

static void gravity_setup(World *w, Entity *e, f32 sy)
{
    setup(e, S4_KE_GRAVITY, 0, 0.0F, sy);
    Sm4shEnergy *en = &sm4sh_ext(e)->en[S4_KE_GRAVITY];
    en->accel[1] = -fp(w, e, SM4SH_FP_GRAVITY);
    en->stable[0] = -1.0F;
    en->stable[1] = fp(w, e, SM4SH_FP_FALL_SPEED);
    en->brake[1] = fp(w, e, SM4SH_FP_AIR_BRAKE_Y);
}

// Gravity to the fall speed; the fast fall sets the fall speed at once (Mario -0.926 -> -2.4).
static void gravity_update(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    Sm4shEnergy *en = &x->en[S4_KE_GRAVITY];
    f32 *v = &en->speed[1];
    if (sm4sh_sflag(x, S4_SF_DIVE)) {
        *v = -fp(w, e, SM4SH_FP_FASTFALL_SPEED);
        return;
    }
    // (a down air's Add/Set_Momentum stall, Sonic's and Zero Suit Samus's: gravity slows the rise and the fall stops at the first
    // speed below zero until Enable_Certain_Movements; claim sm4sh.acmd.momentum)
    if (x->air_ctrl_off && *v < 0.0F) return;
    // (the down airs that set their status flag 0 from the game script (Mega Man's, Sheik's, Toon Link's, Lucario's ..: ON_FLAG(0x21000000) ..
    // OFF_FLAG) hold the fall the same way while it is on: Mega Man's at -0.0804, the first speed below zero, frames 15 .. 22, sp_rockman_dair_far
    // 409 .. 416; claim sm4sh.air.dair-flag-stall)
    if (x->status == S4ST_ATTACK_AIR && (sm4sh_sflag(x, 0) || (x->mom_pending & 64)) && *v < 0.0F) return;   // (its last tick: the flag went off
                                                                                                                // in this tick's advance, 416)
    f32 a = en->accel[1];
    if (a * (*v + a) > 0.0F) a = brake_sub(*v, a, en->stable[1], en->brake[1]);
    *v += a;
    // (a weight-set hit's lighter fall ends after its frames: sm4sh_damage.c damage_energies, claim sm4sh.hit.weight-set-gravity)
    if (x->wset_fall && (x->status != S4ST_DAMAGE_AIR || --x->wset_fall == 0)) {
        x->wset_fall = 0;
        if (x->status == S4ST_DAMAGE_AIR) en->accel[1] = -fp(w, e, SM4SH_FP_GRAVITY);
    }
    // the hard limit KineticModule 0x15 sets (Pac-Man's held Bonus Fruit in the air falls at most 1.215: sp_pacman_n_air 454)
    if (en->limit[1] > 0.0F && *v < -en->limit[1]) *v = -en->limit[1];   // (the fall's: a rise faster than it, Fire Hydrant's 2.4 against 1.35, is not cut, sp_pacman_lw_air 393)
}

// One gravity step outside the update order (an aerial attacker's stop, sm4sh_creep_move).
void sm4sh_gravity_step(World *w, Entity *e) { gravity_update(w, e); }
void sm4sh_stop_step(World *w, Entity *e) { (void)w; process(&sm4sh_ext(e)->en[S4_KE_STOP]); }

// --- motion -----------------------------------------------------------------------------------------------

static void motion_setup(World *w, Entity *e, s32 reset, f32 sx, f32 sy)
{
    if (reset != MOT_AIR) sy = 0.0F;   // the ground types move along the floor
    setup(e, S4_KE_MOTION, reset, sx, sy);
    Sm4shEnergy *en = &sm4sh_ext(e)->en[S4_KE_MOTION];
    en->prev[0] = sx;
    en->prev[1] = sy;
    if (reset != MOT_AIR) en->brake[0] = fp(w, e, SM4SH_FP_GROUND_FRICTION);
}

// While the motion moves the fighter (its TransN translates), the speed is TransN's movement this
// tick times the fighter's size, forward along the facing (claim sm4sh.anim.root-motion); otherwise
// the carried speed brakes to rest by the ground friction (Walk -> Wait: 0.21293 -> 0.16793).
// A ledge option that landed past the corner: from the next frame its motion moves it along the floor
// (kinetic type 0x16's ground half; the speed shown this frame stays).
void sm4sh_cliff_land_kinetic(World *w, Entity *e)
{
    Sm4shEnergy *en = &sm4sh_ext(e)->en[S4_KE_MOTION];
    en->reset = MOT_GROUND;
    en->lr = (f32)e->posture.facing;
    en->brake[0] = fp(w, e, SM4SH_FP_GROUND_FRICTION);
}

Vec2 sm4sh_cliff_target(const World *w, const Entity *e)
{
    const Sm4shExt *x = sm4sh_cext(e);
    Vec3 t = sm4sh_trans_at(w, e, x->motion, x->frame);
    f32 size = sm4sh_fp(w, e, SM4SH_FP_SIZE);
    return (Vec2){ x->cliff_pos.x + t.z * size * (f32)x->cliff_lr, x->cliff_pos.y + t.y * size };
}

static void motion_update(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    Sm4shEnergy *en = &x->en[S4_KE_MOTION];
    // the ledge's placements (claim sm4sh.kinetic.cliff): CliffCatchMove's fixed step; the ledge plus
    // TransN (the speed is what reaches it; a motion whose TransN doesn't move shows it but stays put:
    // sm4sh_kinetics_update); a fixed speed (CliffRobbed)
    if (en->reset == MOT_CLIFF_MOVE) {
        en->speed[0] = x->cliff_step.x;
        en->speed[1] = x->cliff_step.y;
        return;
    }
    if (en->reset == MOT_CLIFF) {
        Vec2 t = sm4sh_cliff_target(w, e);
        en->speed[0] = t.x - e->posture.pos.x;
        en->speed[1] = t.y - e->posture.pos.y;
        return;
    }
    if (en->reset == MOT_CONST || en->reset == S4_ENERGY_SHOW) return;
    if (en->reset == S4_MOT_2ND) {   // (kinetic 0x50: the second motion's TransN, a frame a tick, forward along the facing)
        f32 size = fp(w, e, SM4SH_FP_SIZE);
        s32 k = x->motion2_kind - 1;
        const Sm4shMotionDef *m2 = k >= 0 ? sm4sh_motion_def(w, e, k) : NULL;
        if (!m2 || !m2->clip || m2->no_move) { en->speed[0] = en->speed[1] = 0.0F; return; }
        f32 f0 = x->motion2_frame, f1 = f0 + 1.0F;
        if (f1 > m2->end) f1 = m2->end;
        Vec3 d = v3_sub(sm4sh_trans_at(w, e, k, f1), sm4sh_trans_at(w, e, k, f0));
        x->motion2_frame = f1;
        en->speed[0] = en->prev[0] = d.z * en->lr * size;
        en->speed[1] = en->prev[1] = d.y * size;
        return;
    }
    const Sm4shMotionDef *m = sm4sh_motion_def(w, e, x->motion);
    // (a motion the executable's table doesn't mark to move keeps the energy still whatever its TransN: the game's motion energy asks the
    // motion module for the current motion's move bit before it reads TransN, the second motion's in the 0x50 type above. Wii Fit
    // Trainer's ThrowB moves TransN 7 forward and stays, her ThrowF (the bit set) moves, throw_wiifit_b / _f; claim
    // sm4sh.kinetic.motion-move-flag)
    bool moves = en->reset != MOT_BRAKE && m && m->clip && !m->no_move && (m->root_moves || m->trans_end[2] != 0.0F || m->trans_end[1] != 0.0F);
    // the aerials' landing lag (LandingAttackAir, kinetic 0xF) never moves by its motion in the game: the speed the landing carried brakes by the
    // ground friction alone, over every LandingAttackAir recorded (Sheik's LandingAirN, whose TransN moves, slides -0.735, -0.675, -0.615 ..:
    // es_sheik_nair 336 ..; claim sm4sh.landing.attack-air-carry)
    if (moves && x->status == S4ST_LANDING_ATTACK_AIR && !sm4sh_msc_status(w, e, x->status)) moves = false;
    if (!moves) {
        en->accel[0] = en->accel[1] = 0.0F;
        en->stable[0] = en->stable[1] = 0.0F;
        process(en);
        return;
    }
    f32 size = fp(w, e, SM4SH_FP_SIZE);
    f32 lr = en->reset == MOT_GROUND_LOOP ? (f32)e->posture.facing : en->lr;
    // (the first step after the code's reset of the energy (KineticModule 0x10 0xE) runs from TransN 0, not from the frame before: Shulk's
    // second Air Slash resets it at its frame 11 and the game's next tick moves him by the whole TransN of frame 12, (2.004, 2.799),
    // sp_shulk_hi_ground 333; claim sm4sh.kinetic.motion-code-reset)
    const Vec3 st = (en->mflags & S4_MOTF_FROM_ZERO) ? x->trans : x->trans_delta;
    f32 mx = st.z * lr * size;
    // (an approximate special's own kinetic type set on the ground moves it in the air too: Climhazzard)
    bool air = en->reset == MOT_AIR || (e->situation == SM_AIR && sm4sh_msc_approx(w, e));
    f32 my = air ? st.y * size : 0.0F;
    // (an air status's scale: change_kinetic 0x12; Witch Twist's (0x68, mul_x 1) scales the rise and the first tick past its top, then the
    // descent is the motion's own: twist3 427 -0.0405 = 1.4 x -0.0289, 428 on raw)
    if (en->mul_x > 0.0F && !(x->kinetic_type == 0x68 && en->mul_x == 1.0F && en->mul_y > 0.0F && my < 0.0F && en->prev[1] <= 0.0F))
        mx *= en->mul_x, my *= en->mul_y > 0.0F ? en->mul_y : en->mul_x;
    // (Greninja's Shadow Sneak hold: his walk's motion energy reads 0.75 of itself while the hold's flag is up, the rate as the stick has it;
    // gk_s_walkoff 381 .. 414 (R10-S4-FIGHTLEFT): -0.3109 for -0.4145, -0.5185 for -0.6898. Claim sm4sh.gekkouga.shadow-sneak)
    if (e->situation == SM_GROUND && x->status == S4ST_WALK) mx *= sm4sh_gekkouga_sneak_walk_mul(w, e);
    if (x->mw.takeoff_skip) {   // (Little Mac's Rising Uppercut, the tick it leaves the ground: claim sm4sh.s4m.rising-uppercut-takeoff)
        x->mw.takeoff_skip = 0;
        my = 0.0F;
    }
    if (x->kinetic_type == 0x68 && sm4sh_msc_s4p_fighter(w, e)) sm4sh_msc_s4p_rush_turn(w, e, &mx, &my);   // (Drill Rush's steering)
    // The super jump's climb (0x40 from the floor, 0x42 in the air) turns each step toward the stick by status float 8 degrees (Mario's 18, his up
    // special row's column 2) while the stick's x is at least status float 6 (0.3): Mario's air Super Jump Punch, the stick forward after his
    // turn, climbs (3.687, 7.435) where the motion's step is (1.209, 8.211), upb_ledge_mario_side 338 ..; the turn's way follows the world stick.
    // As Ultimate's ult.kinetic.sjp-dir; claim sm4sh.kinetic.sjp-dir
    if ((x->kinetic_type == S4KT_SJP || x->kinetic_type == S4KT_SJP_AIR_TRANS) && sm4sh_msc_approx(w, e)) {
        const f32 deg = sm4sh_work_float(w, e, 0x01000008u), thr = sm4sh_work_float(w, e, 0x01000006u);
        const f32 sx = x->pad.stick[0];
        if (deg != 0.0F && thr > 0.0F && sm_absf(sx) >= thr) {
            f32 sn, cs;
            sm4sh_sincos(deg * (sx > 0.0F ? -1.0F : 1.0F) * (SM4SH_PI / 180.0F), &sn, &cs);
            const f32 tx = mx * cs - my * sn;
            my = mx * sn + my * cs;
            mx = tx;
        }
    }
    // (a slowed fighter's step is rate x a frame's: its energy shows the whole frame's, sm4sh_kinetics_update moves it by the rate)
    const f32 slow = sm4sh_slow_now(e);
    if (slow < 1.0F) mx /= slow, my /= slow;
    if (en->mflags & S4_MOTF_SET) {
        // (a speed the code set since the last step stays under the new one: the step adds what TransN moved more than the last step did.
        // Shulk's second Air Slash writes his motion energy back as (x, 0) each tick, and the game moves him in y by this step less the
        // last (sp_shulk_hi_ground 334: 0.581 - 2.799, 335 .. 385: -0.026 .. -0.035 a tick); claim sm4sh.kinetic.motion-code-reset)
        en->speed[0] += mx - en->prev[0];
        en->speed[1] += my - en->prev[1];
    } else {
        en->speed[0] = mx - en->rel[0];
        en->speed[1] = my - en->rel[1];
    }
    en->rel[0] = en->rel[1] = 0.0F;
    en->mflags = 0;
    en->prev[0] = mx;
    en->prev[1] = my;
}

// MotionModule 0x14: the second motion has reached its end (kinetic 0x50's rise is over)
bool sm4sh_motion2_ended(World *w, const Entity *e)
{
    const Sm4shExt *x = sm4sh_cext(e);
    const Sm4shMotionDef *m = x->motion2_kind ? sm4sh_motion_def(w, e, x->motion2_kind - 1) : NULL;
    return !m || x->motion2_frame >= m->end;
}

// --- stop -------------------------------------------------------------------------------------------------

static void stop_setup(World *w, Entity *e, f32 sx)
{
    setup(e, S4_KE_STOP, 0, sx, 0.0F);
    Sm4shEnergy *en = &sm4sh_ext(e)->en[S4_KE_STOP];
    en->stable[0] = en->stable[1] = 0.0F;
    en->brake[0] = fp(w, e, SM4SH_FP_GROUND_FRICTION) * cp(w, e, SM4SH_CP_RUN_BRAKE_MUL);
}

// --- damage ----------------------------------------------------------------------------------------------
// The launch (and the shield pushes): on the ground it brakes by brake[0] (the ground friction, or a
// multiple of it) with no vertical part; in the air along its direction by brake[1] (0.051 for a launch;
// claim sm4sh.launch.speed).
// An angle 366 pull (claim sm4sh.hit.autolink-366, Ultimate's damage_pull_speed_intp_frame run): from the second update on the speed runs toward
// the attacker's speed at the hit, (A - speed) / n with n = 5, 4 .. 1, and the air brake scales the result by the old length's (len - brake) / len
// (sp_metaknight_n_hit 416 .. 418: -2.287 -> -2.238 -> -1.752 -> -1.277; sp_peach_n_jab_mid 450: 1.248 -> 0.958)
#define AUTOLINK_RUN_FRAMES 5
static void damage_update(Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    Sm4shEnergy *en = &x->en[S4_KE_DAMAGE];
    f32 *v = en->speed;
    Sm4shDamageLog *dl = &x->dlog;
    f32 pre = -1.0F;
    if (dl->pull_n > 0) {
        pre = sm_sqrtf(v[0] * v[0] + v[1] * v[1]);
        v[0] += (dl->pull_tgt[0] - v[0]) / (f32)dl->pull_n;
        v[1] += (dl->pull_tgt[1] - v[1]) / (f32)dl->pull_n;
        dl->pull_n--;
    }
    if (dl->pull_arm) dl->pull_n = AUTOLINK_RUN_FRAMES, dl->pull_arm = 0;
    if (pre >= 0.0F && e->situation != SM_GROUND) {   // (on the floor the step is braked by the ground's rule: sp_metaknight_n_hit 420, -0.818 -> -0.409 - 0.06)
        const f32 b = en->brake[1];
        if (pre <= b || !(pre > 0.0F)) v[0] = v[1] = 0.0F;
        else v[0] *= (pre - b) / pre, v[1] *= (pre - b) / pre;
        return;
    }
    if (e->situation == SM_GROUND) {
        v[1] = 0.0F;
        f32 b = en->brake[0];
        if (v[0] > b) v[0] -= b;
        else if (v[0] < -b) v[0] += b;
        else v[0] = 0.0F;
        return;
    }
    f32 len = sm_sqrtf(v[0] * v[0] + v[1] * v[1]), b = en->brake[1];
    if (len <= b || !(len > 0.0F)) {
        v[0] = v[1] = 0.0F;
        return;
    }
    f32 k = (len - b) / len;
    v[0] *= k;
    v[1] *= k;
}

// --- the approximate specials' energy natives (sm4sh_msc_sys.c) ---------------------------------------------
// KineticModule's reset (sys 0x10 selector 0xE: energy, reset type, speed x, y): the known reset types as
// above, any other as the situation's usual one (a guess: research/sm4sh/divergences.toml).
void sm4sh_energy_reset(World *w, Entity *e, s32 id, s32 type, f32 sx, f32 sy)
{
    bool air = e->situation != SM_GROUND;
    switch (id) {
    case S4_KE_CONTROL:
        if (type == CTRL_MOVE && air) type = CTRL_FALL_ADJUST;
        if (type != CTRL_DASH && type != CTRL_TURN && type != CTRL_FALL_ADJUST && type != CTRL_MOVE) type = air ? CTRL_FALL_ADJUST : -1;
        control_setup(w, e, type, sx);
        if (type < 0) {   // on the ground: the speed brakes away by the ground friction
            Sm4shEnergy *en = &sm4sh_ext(e)->en[S4_KE_CONTROL];
            en->brake[0] = fp(w, e, SM4SH_FP_GROUND_FRICTION);
            en->stable[1] = -1.0F;
        }
        break;
    case S4_KE_GRAVITY: gravity_setup(w, e, sy); break;
    case S4_KE_MOTION:
        if (type != MOT_GROUND_LOOP && type != MOT_GROUND && type != MOT_AIR) type = air ? MOT_AIR : MOT_GROUND;
        motion_setup(w, e, type, sx, sy);
        break;
    case S4_KE_STOP:
        stop_setup(w, e, sx);
        // (on the ground a y into the floor is dropped: Donkey Kong's Headbutt landing resets it with the fall's -1.349, the game's energy 3
        // at rest, sp_donkey_s_air 358; one up off the floor stays, Lucas's PK Thunder ram from the ground leaves it at 0.568, sp_lucas_hi_loop
        // 437; claim sm4sh.kinetic.same-type-motion)
        sm4sh_ext(e)->en[S4_KE_STOP].speed[1] = air || sy > 0.0F ? sy : 0.0F;
        sm4sh_ext(e)->mw.kstop = 1;
        // reset type 0x16: no brake (Ultimate's ENERGY_STOP_RESET_TYPE_FREE, 0x17 there): the speed stays what the status sets (Flying Slam's
        // jump, 0x15F: 0.25 every frame, koopa sp_s 411 .. 455; claim sm4sh.kinetic.stop-free)
        if (type == 0x16) sm4sh_ext(e)->en[S4_KE_STOP].brake[0] = 0.0F;
        // reset type 6 in the air brakes by the air friction (Flying Slam's bounce, 0x161: -0.6 less 0.0075 a frame, koopa sp_s 473 ..)
        // (and Charizard's Flare Blitz blown back, 0x159, set on the floor the tick before it leaves it: -0.7 less 0.008 a tick from its first
        // step, sp_lizardon_s_hit 412; claim sm4sh.lizardon.blitz-recoil)
        if (type == 6 && (air || sm4sh_msc_s4x_blitz_blown(w, e))) sm4sh_ext(e)->en[S4_KE_STOP].brake[0] = fp(w, e, SM4SH_FP_AIR_FRICTION);
        // (and limits the speed to fighter param 36, 2.5 for everyone, from its first step: Corrin's kick off her lance set to 2.6 reads 2.5 on its next
        // tick, then 2.48 .. by its brake 0.02, sp_kamui_s_pin_kick 429 .. 440; the other type-6 air resets recorded are under it. Tier 4, one recording:
        // claim sm4sh.kinetic.stop-air-limit)
        if (type == 6 && air) sm4sh_ext(e)->en[S4_KE_STOP].limit[0] = fp(w, e, SM4SH_FP_STOP_AIR_LIMIT);
        break;
    default:
        if (id >= 0 && id < S4_KE_COUNT) setup(e, id, type, sx, sy);
        break;
    }
}

// A status's own air drift: the control energy at a constant speed (the stick moves it no more) and the stop energy at a
// speed braking by the air friction (the air Dancing Blade: 0.08 and 0.04 forward; claim sm4sh.kinetic.sword-air-drift).
void sm4sh_air_drift(World *w, Entity *e, f32 const_x, f32 braked_x)
{
    Sm4shExt *x = sm4sh_ext(e);
    setup(e, S4_KE_CONTROL, S4_ENERGY_SHOW, const_x, 0.0F);   // (shown at its speed, moves nothing: the recordings' position follows the stop energy alone)
    stop_setup(w, e, braked_x);
    x->en[S4_KE_STOP].brake[0] = fp(w, e, SM4SH_FP_AIR_FRICTION);
    sm4sh_energy_enable(e, S4_KE_CONTROL, true);
    sm4sh_energy_enable(e, S4_KE_STOP, true);
}

// ACMD Add_Momentum's speed (sm4sh_acmd_s428.c) goes into the energies the status has on: x into the stop energy, or the control
// energy when the stop energy is off; y into the gravity energy, or the stop energy when gravity is off (on the ground). The recordings
// (the probe's energy-enabled mask): Lucas's PK Fire (-0.9, 0.1) is the stop energy's (-0.9, 0.1) on the ground (energies 3.. on),
// braked by the ground friction, sp_lucas_s_far 330; the stop energy's -0.9 and gravity's +0.1 in the air (1, 3.. on), braked by the
// air friction, sp_lucas_s_air_far 332; Pit's air Upperdash Arm end (-0.5, 2.5) is the control energy's and gravity's (1, 2, 4.. on;
// the FX sweep's pit/sp_s_air 434); Dedede's (0, -4) is gravity's, sp_dedede_hi_star 452; claim sm4sh.acmd.add-momentum. A status
// with neither stop nor control energy on (none recorded) takes x in a stop energy set up for it.
void sm4sh_energy_add_momentum(World *w, Entity *e, f32 sx, f32 sy)
{
    Sm4shExt *x = sm4sh_ext(e);
    const bool air = e->situation != SM_GROUND;
    Sm4shEnergy *st = &x->en[S4_KE_STOP];
    const bool stop_on = on(x, S4_KE_STOP) && st->reset != S4_ENERGY_SHOW;
    const bool grav_on = on(x, S4_KE_GRAVITY);
    const bool x_ctrl = !stop_on && on(x, S4_KE_CONTROL) && x->en[S4_KE_CONTROL].reset != S4_ENERGY_SHOW;
    const bool need_stop = (sx != 0.0F && !x_ctrl) || (sy != 0.0F && !grav_on);
    if (need_stop && !stop_on) {
        stop_setup(w, e, 0.0F);
        st->brake[0] = fp(w, e, air ? SM4SH_FP_AIR_FRICTION : SM4SH_FP_GROUND_FRICTION);
        sm4sh_energy_enable(e, S4_KE_STOP, true);
    }
    if (x_ctrl) x->en[S4_KE_CONTROL].speed[0] += sx;
    else st->speed[0] += sx;
    if (grav_on) x->en[S4_KE_GRAVITY].speed[1] += sy;
    else if (sy != 0.0F) st->speed[1] += sy, st->brake[1] = sm_absf(st->speed[1]);   // (on the ground: shown on the tick, gone on the next)
}

// A status's own gravity (the air Counter: the special's row, column 2, 0.04 for Marth).
void sm4sh_gravity_accel(Entity *e, f32 accel)
{
    sm4sh_ext(e)->en[S4_KE_GRAVITY].accel[1] = -accel;
}

// The fields sys 0x10 selectors 0x10 (brake), 0x14 (stable speed), 0x15 (limit) set (gravity's one value: y,
// its fall speed as a magnitude).
void sm4sh_energy_param(Entity *e, s32 id, u32 which, f32 vx, f32 vy, bool one)
{
    if (id < 0 || id >= S4_KE_COUNT) return;
    Sm4shEnergy *en = &sm4sh_ext(e)->en[id];
    f32 *v = which == 0 ? en->brake : which == 1 ? en->stable : en->limit;
    if (id == S4_KE_GRAVITY && one) {
        v[1] = sm_absf(vx);
        return;
    }
    v[0] = vx;
    if (!one) v[1] = vy;
}

// KineticModule 0x16 / 0x17 (one value each, no energy): the stick factor and the add of a CTRL_MOVE control energy (claim
// sm4sh.kinetic.control-move: Dedede's SpecialHi / SpecialLwWalk inits call them as (1, 0) right after the reset), and of a fall adjust
// one: Pac-Man's trampoline resets type 0 and sets his air factor and add times his vl 1.3, 0.104 a tick at full stick where the reset
// alone gives 0.08 (sp_pacman_hi_drift 398 .. 412; R7-S4-UNBOUND). Ignored for the other types.
void sm4sh_control_move_param(Entity *e, bool add, f32 v)
{
    Sm4shEnergy *en = &sm4sh_ext(e)->en[S4_KE_CONTROL];
    if (en->reset != CTRL_MOVE && en->reset != CTRL_FALL_ADJUST) return;
    if (add) en->add_x = v;
    else en->mul_x = v;
}

// A fighter's own code throwing it into the air from a special that keeps its kinetic type (the Mii Gunner's Lunar Launch: sm4sh_msc_sys_mii.c):
// the gravity energy at vy, the control energy at vx braked by the air friction, nothing else (the probe's energies 1 and 2 alone, mii_g_hi 412)
void sm4sh_kinetic_air_launch(World *w, Entity *e, f32 vx, f32 vy)
{
    Sm4shExt *x = sm4sh_ext(e);
    x->en_on = 1u << S4_KE_DAMAGE | 1u << S4_KE_GROUND_MOVEMENT;
    gravity_setup(w, e, vy);
    control_setup(w, e, CTRL_FALL_ADJUST, vx);
    sm4sh_energy_enable(e, S4_KE_GRAVITY, true);
    sm4sh_energy_enable(e, S4_KE_CONTROL, true);
}

// A fighter's own float (the Mii Swordfighter's Gale Strike in the air, kinetic type 0x65): the gravity energy alone at vy, slowed by
// accel a tick until sm4sh_kinetic_float_end (sm4sh_msc_sys_mii.c)
void sm4sh_kinetic_air_float(World *w, Entity *e, f32 vy, f32 accel)
{
    Sm4shExt *x = sm4sh_ext(e);
    x->en_on = 1u << S4_KE_DAMAGE | 1u << S4_KE_GROUND_MOVEMENT;
    gravity_setup(w, e, vy);
    x->en[S4_KE_GRAVITY].accel[1] = -accel;
    sm4sh_energy_enable(e, S4_KE_GRAVITY, true);
}

// A rise of the fighter's own with a coast (the Mii Brawler's Helicopter Kick, kinetic type 0x64): the gravity energy from vy at gmul of the
// fighter's gravity a tick, the stop energy at vx (the facing's sign included) braked by brake a tick, the stick moving nothing.
void sm4sh_kinetic_air_coast(World *w, Entity *e, f32 vx, f32 brake, f32 vy, f32 gmul)
{
    Sm4shExt *x = sm4sh_ext(e);
    x->en_on = 1u << S4_KE_DAMAGE | 1u << S4_KE_GROUND_MOVEMENT;
    gravity_setup(w, e, vy);
    x->en[S4_KE_GRAVITY].accel[1] *= gmul;
    stop_setup(w, e, vx);
    x->en[S4_KE_STOP].brake[0] = brake;
    sm4sh_energy_enable(e, S4_KE_GRAVITY, true);
    sm4sh_energy_enable(e, S4_KE_STOP, true);
}

// The float's end: the fighter's own gravity from the speed it has.
// A fall of the fighter's own (the Mii Swordfighter's Blade Counter in the air): the gravity energy alone from rest, accel a tick to at most limit.
void sm4sh_kinetic_air_fall(World *w, Entity *e, f32 accel, f32 limit)
{
    sm4sh_kinetic_air_float(w, e, 0.0F, accel);
    sm4sh_ext(e)->en[S4_KE_GRAVITY].stable[1] = limit;
}

void sm4sh_kinetic_float_end(World *w, Entity *e) { sm4sh_ext(e)->en[S4_KE_GRAVITY].accel[1] = -fp(w, e, SM4SH_FP_GRAVITY); }

// R.O.B. in Arm Rotor's spin (SpecialS 0x157), his side special row there (vl group 13)
static bool robot_rotor(World *w, Entity *e)
{
    const Sm4shChar *ch = sm4sh_char(w, e);
    return ch && !strcmp(ch->base.name, "robot") && sm4sh_ext(e)->status - ch->msc_first == 5 && ch->nvl > 13 && ch->vl[13].v && ch->vl[13].per > 5;
}

// R.O.B. in Robo Burner (SpecialHi 0x154: 2, its fall 0x159: 7; -1 otherwise), his up special row there (vl group 14)
static s32 robot_burner(World *w, Entity *e)
{
    const Sm4shChar *ch = sm4sh_char(w, e);
    if (!ch || strcmp(ch->base.name, "robot") || ch->nvl <= 14 || !ch->vl[14].v || ch->vl[14].per <= 11) return -1;
    const s32 r = sm4sh_ext(e)->status - ch->msc_first;
    return r == 2 || r == 7 ? r : -1;
}

// Robo Burner's speed each tick (the game's code; sp_robot_hi): the rise gains column 5 (0.14) a tick while under column 6 (1.2), column 7
// (0.002) past it (1, 1.14, 1.28, 1.282 ..); the fall loses column 10 (0.065) a tick to column 11 (1.5) down. The fuel (column 0, 130) that
// a held B burns is not recorded.
void sm4sh_robot_burner_tick(World *w, Entity *e)
{
    const s32 r = robot_burner(w, e);
    if (r < 0 || e->situation != SM_AIR) return;
    const Sm4shChar *ch = sm4sh_char(w, e);
    Sm4shEnergy *g = &sm4sh_ext(e)->en[S4_KE_GRAVITY];
    if (r == 2) {
        g->accel[1] = g->speed[1] < sm4sh_vl(w, e, ch, 14, 6) ? sm4sh_vl(w, e, ch, 14, 5) : sm4sh_vl(w, e, ch, 14, 7);
        g->stable[1] = -1.0F;
    } else {
        g->accel[1] = -sm4sh_vl(w, e, ch, 14, 10);
        g->stable[1] = sm4sh_vl(w, e, ch, 14, 11);
    }
}

// --- change_kinetic ---------------------------------------------------------------------------------------

void sm4sh_change_kinetic(World *w, Entity *e, s32 type)
{
    Sm4shExt *x = sm4sh_ext(e);
    f32 c[2];
    sm4sh_sum_speed(e, c);
    // the damage energy (a launch, a shield push) isn't carried into the others: it goes on by itself
    if (on(x, S4_KE_DAMAGE)) c[0] -= x->en[S4_KE_DAMAGE].speed[0], c[1] -= x->en[S4_KE_DAMAGE].speed[1];
    // nor is a ledge placement's (the probe: Wait after the getup starts at rest; the drop from CliffWait too)
    if (x->kinetic_type == S4KT_CLIFF_MOVE || x->kinetic_type == S4KT_CLIFF || x->kinetic_type == S4KT_CLIFF_GROUND)
        c[0] = c[1] = 0.0F;
    // the air jump's rise an aerial went on with (kinetic 0x50) is not carried into the next type: Ness's Fall out of the neutral air starts at rest
    // (jump_aerial_ness_nair 399: energy 0 (-0.133, -0.898) the tick before, gravity from 0 after; claim sm4sh.jump.aerial-inherit)
    // (the second motion's own end hands its speed on: the caller clears motion2_kind first, sm4sh_attack.c)
    if (x->kinetic_type == 0x50 && type != 0x50) {
        if (on(x, S4_KE_MOTION) && x->motion2_kind) c[0] -= x->en[S4_KE_MOTION].speed[0], c[1] -= x->en[S4_KE_MOTION].speed[1];
        x->motion2_kind = 0;
        x->motion2_frame = 0.0F;
    }
    const s32 old_type = x->kinetic_type;
    const bool motion_was_on = on(x, S4_KE_MOTION);
    x->kinetic_type = (u8)type;
    if (sm4sh_msc_mii_kinetic(w, e, type)) return;   // (a Mii's own kinetic type: sm4sh_msc_sys_mii.c)
    // (Luigi's Green Missile landing, 0x15A's own 0x67 on the ground: the flight's ahead speed goes on, losing its column 16 a tick, the fall gone;
    // sm4sh_msc_sys_s4x.c luigi_missile, sp_luigi_s_tap 357 .. 374)
    if (type == 0x67 && x->status == 0x15A && sm4sh_msc_approx(w, e) && !strcmp(sm4sh_char(w, e)->base.name, "luigi")) {
        // (the landing tick's step goes only as far as the floor: the share of the fall that reached it, 0.3167 of 1.2 at 357, 0.2267 of 0.8567
        // ahead)
        const f32 vy = x->en[S4_KE_GRAVITY].speed[1], drop = e->posture.pos_prev.y - e->posture.pos.y;
        if (vy < 0.0F && drop >= 0.0F && drop < -vy) e->posture.pos.x -= x->en[S4_KE_STOP].speed[0] * (1.0F - drop / -vy);
        x->en_on &= 1u << S4_KE_DAMAGE | 1u << S4_KE_ENV_WIND | 1u << S4_KE_JOSTLE | 1u << S4_KE_STOP;
        x->en[S4_KE_GRAVITY].speed[0] = x->en[S4_KE_GRAVITY].speed[1] = 0.0F;
        return;
    }
    // (and 0x15A's 0x68 in the air, the end of a flight that is still airborne (motion 0x241): the flight's fall and ahead speed go on, the fall
    // by his gravity to his fall speed (-1.2 -> -1.25), the ahead speed losing column 16 a tick, no air control: sp_luigi_s_misfire 2160 .. 2165;
    // luigi_missile. Playtest 2026-12-22; claim sm4sh.luigi.misfire)
    if (type == 0x68 && x->status == 0x15A && sm4sh_msc_approx(w, e) && !strcmp(sm4sh_char(w, e)->base.name, "luigi")) {
        x->en_on &= 1u << S4_KE_DAMAGE | 1u << S4_KE_ENV_WIND | 1u << S4_KE_JOSTLE | 1u << S4_KE_STOP | 1u << S4_KE_GRAVITY;
        return;
    }
    if (type == S4KT_UNIQ) {   // the status sets its energies itself
        // (Cloud's Cross Slash on the floor, its three slashes 0x153 / 0x157 / 0x158 on 0x32: the game's mask 248, the motion, gravity and control
        // energies off, so he stays where he stood; ours kept the stand's or the dash's and his root motion (0.56 .. 2.17 over its first frames)
        // or the stick carried him: meter_cloud_limit_s 540 .. 600 (the Limit's, stick held: 6 ahead in ours), sp_cloud_s_left 310 .. 313
        // (0.3). Tier 4 from those traces; claim sm4sh.cloud.cross-slash-still)
        if (e->situation == SM_GROUND && (x->status == 0x153 || x->status == 0x157 || x->status == 0x158) && sm4sh_msc_approx(w, e) &&
            !strcmp(sm4sh_char(w, e)->base.name, "cloud")) {
            x->en_on &= ~(1u << S4_KE_MOTION | 1u << S4_KE_GRAVITY | 1u << S4_KE_CONTROL);   // (their speeds stay as they were, unused: the trace's -0.045)
        }
        // (Diddy's Monkey Flip flight, 0x15B's 0x32: the gravity energy from his side special row's column 1 (1.5) up and his gravity, the stop
        // energy column 2 (2.4) ahead braking by the air friction (0.008), no air control: sp_diddy_s_flip 391 .. 407, (1.5, 2.4) -> (1.395, 2.392),
        // -0.105 and -0.008 a tick; claim sm4sh.diddy.flip-flight)
        if (type == 0x32 && x->status == 0x15B && !strcmp(sm4sh_char(w, e)->base.name, "diddy") && sm4sh_msc_approx(w, e) && e->situation == SM_AIR) {
            x->en_on &= 1u << S4_KE_DAMAGE | 1u << S4_KE_GROUND_MOVEMENT | 1u << S4_KE_ENV_WIND | 1u << S4_KE_JOSTLE;
            for (int i = 0; i < S4_KE_COUNT; i++)
                if (!on(x, i) && i != S4_KE_JOSTLE) x->en[i].speed[0] = x->en[i].speed[1] = 0.0F;
            gravity_setup(w, e, sm4sh_work_float(w, e, 0x08000000u | 1u));
            sm4sh_air_drift(w, e, 0.0F, sm4sh_work_float(w, e, 0x08000000u | 2u) * (f32)e->posture.facing);
            sm4sh_energy_enable(e, S4_KE_CONTROL, false);
            sm4sh_energy_enable(e, S4_KE_GRAVITY, true);
            return;
        }
        // (Diddy's Rocketbarrel start and charge in the air, 0x154 / 0x166's 0x32: the start sets his speed up to 0.5 whatever he had, rising or
        // falling, his gravity taking it down; the charge falls at half his gravity (0.0525) to half his fall speed (0.875) from its second frame
        // (diddy_barrel). Control off, the speed ahead kept on the stop energy braked by his air friction: sp_diddy_hi_air_charge 330 .. 369,
        // sp_diddy_hi_fall_charge 348 .. 377 (energies mask 250). Playtest 2026-12-28 (he fell at his full speed charging); claim sm4sh.diddy.barrel-air-charge)
        if ((x->status == 0x154 || x->status == 0x166) && e->situation == SM_AIR && !strcmp(sm4sh_char(w, e)->base.name, "diddy") && sm4sh_msc_approx(w, e)) {
            const f32 vy = x->status == 0x154 ? DIDDY_BARREL_AIR_HOP : c[1];
            x->en_on &= 1u << S4_KE_DAMAGE | 1u << S4_KE_GROUND_MOVEMENT | 1u << S4_KE_ENV_WIND | 1u << S4_KE_JOSTLE;
            for (int i = 0; i < S4_KE_COUNT; i++)
                if (!on(x, i) && i != S4_KE_JOSTLE) x->en[i].speed[0] = x->en[i].speed[1] = 0.0F;
            gravity_setup(w, e, vy);
            stop_setup(w, e, c[0]);
            x->en[S4_KE_STOP].brake[0] = fp(w, e, SM4SH_FP_AIR_FRICTION);
            sm4sh_energy_enable(e, S4_KE_GRAVITY, true);
            sm4sh_energy_enable(e, S4_KE_STOP, true);
            return;
        }
        // (Zelda's Farore's Wind, the vanish 0x159 and the reappearance 0x15A: sm4sh_msc_sys_s4z.c)
        if (sm4sh_msc_s4z_hi_status(w, e) >= 0) {
            sm4sh_msc_s4z_hi_kinetic(w, e);
            return;
        }
        // (Yoshi's Egg Roll, kinetic 0x32 in every status of it; claim sm4sh.yoshi.roll-hop / roll-speed. The start (0x153) from the floor is in the
        // air at once, rising at his side special row's column 4 (2.0) with the gravity of column 8 (0.13) and nothing else on: sp_yoshi_s_roll 380 -> 381
        // 2 -> 1.87; the fall (0x15C) goes on with the energies it has; the roll (0x159) on the floor carries the stop energy alone, from column 6
        // (1.5) forward, rising by column 10 (0.1) a tick to column 12 (3.1), sm4sh_yoshi_roll_tick)
        if (sm4sh_msc_s4y_fighter(w, e) && sm4sh_msc_approx(w, e)) {
            const s32 r = sm4sh_msc_s4y_roll_status(w, e);
            if (r == 10) {   // the fall of the hop: the gravity goes on; the stick moves him in the air by 0.43 a tick to column 14 (0.7) (sp_yoshi_s_roll_hold 400: 0.43, 401: 0.7)
                if (e->situation == SM_AIR && x->en[S4_KE_GRAVITY].stable[1] > 50.0F)
                    x->en[S4_KE_GRAVITY].stable[1] = sm4sh_work_float(w, e, 0x08000009u);   // (the fall's cap, column 9: sp_yoshi_s_roll_air 427, -2.1)
                if (e->situation == SM_AIR && !on(x, S4_KE_CONTROL)) {
                    control_setup(w, e, CTRL_FALL_ADJUST, 0.0F);
                    x->en[S4_KE_CONTROL].stable[0] = sm4sh_work_float(w, e, 0x0800000Eu);
                    x->en[S4_KE_CONTROL].mul_x = 0.43F;
                    x->en[S4_KE_CONTROL].add_x = 0.0F;
                    sm4sh_energy_enable(e, S4_KE_CONTROL, true);
                }
                return;
            }
            if (r == 8) {   // the end (0x15A): the roll's speed x column 14 (0.7) on the stop energy alone, braking at 0.085 a tick (546: 3.1 -> 2.17, 2.08, 2.0 ..)
                const f32 v = x->en[S4_KE_STOP].speed[0];
                x->en_on &= 1u << S4_KE_DAMAGE | 1u << S4_KE_GROUND_MOVEMENT | 1u << S4_KE_ENV_WIND | 1u << S4_KE_JOSTLE;
                for (int i = 0; i < S4_KE_COUNT; i++)
                    if (!on(x, i) && i != S4_KE_JOSTLE) x->en[i].speed[0] = x->en[i].speed[1] = 0.0F;
                stop_setup(w, e, v * sm4sh_work_float(w, e, 0x0800000Eu));
                x->en[S4_KE_STOP].brake[0] = 2.0F * fp(w, e, SM4SH_FP_GROUND_FRICTION);   // (0.085 a tick: twice the ground friction)
                sm4sh_energy_enable(e, S4_KE_STOP, true);
                return;
            }
            if (r == 1 || r == 7) {
                const f32 kept = x->en[S4_KE_STOP].speed[0];   // (the turn's speed, for the roll back from it)
                x->en_on &= 1u << S4_KE_DAMAGE | 1u << S4_KE_GROUND_MOVEMENT | 1u << S4_KE_ENV_WIND | 1u << S4_KE_JOSTLE;
                for (int i = 0; i < S4_KE_COUNT; i++)
                    if (!on(x, i) && i != S4_KE_JOSTLE) x->en[i].speed[0] = x->en[i].speed[1] = 0.0F;
                if (r == 7 && sm4sh_work_int(w, e, 0x10FF000Au)) {   // (the hop began in the air: the landing bounces, sm4sh_msc_s4y_roll_bounce)
                    sm4sh_msc_s4y_roll_bounce(w, e);
                } else if (r == 1 && e->situation == SM_AIR) {
                    gravity_setup(w, e, sm4sh_work_float(w, e, 0x08000004u));
                    sm4sh_gravity_accel(e, sm4sh_work_float(w, e, 0x08000008u));
                    x->en[S4_KE_GRAVITY].stable[1] = 100.0F;   // (no fall speed: it fell 1.77 a tick by its landing, 409)
                    sm4sh_energy_enable(e, S4_KE_GRAVITY, true);
                } else if (r == 7) {
                    // (back from the turn the roll goes on at the speed the turn left: sm4sh_msc_s4y_roll_main)
                    const bool keep = sm4sh_work_int(w, e, 0x10FF000Du) != 0;
                    sm4sh_work_int_set(w, e, 0x10FF000Du, 0);
                    stop_setup(w, e, keep ? kept : sm4sh_work_float(w, e, 0x08000006u) * (f32)e->posture.facing);
                    x->en[S4_KE_STOP].brake[0] = 0.0F;
                    sm4sh_energy_enable(e, S4_KE_STOP, true);
                }
                return;
            }
            if (r == 9) {   // the turn (0x15B): the stop energy alone, at the speed the roll had, braked by the turn's own step (sm4sh_msc_s4y_roll_turn_step)
                const f32 v = x->en[S4_KE_STOP].speed[0];
                x->en_on &= 1u << S4_KE_DAMAGE | 1u << S4_KE_GROUND_MOVEMENT | 1u << S4_KE_ENV_WIND | 1u << S4_KE_JOSTLE;
                for (int i = 0; i < S4_KE_COUNT; i++)
                    if (!on(x, i) && i != S4_KE_JOSTLE) x->en[i].speed[0] = x->en[i].speed[1] = 0.0F;
                stop_setup(w, e, v);
                x->en[S4_KE_STOP].brake[0] = 0.0F;
                sm4sh_energy_enable(e, S4_KE_STOP, true);
                return;
            }
        }
        // (Kirby's Final Cutter fall, 0x173 out of the rise's motion end in the air: the rise's energies go on as they were, the motion
        // energy's last speed held, not the fall motion's root motion: sp_kirby_hi_air_high 482 .. 483, energy 0 -3.02 both ticks with
        // gravity -1.23, the floor at 484; claim sm4sh.kirby.cutter-fall)
        if (x->status == sm4sh_char(w, e)->msc_first + 0x21 && !strcmp(sm4sh_char(w, e)->base.name, "kirby") && sm4sh_msc_approx(w, e))
            x->en[S4_KE_MOTION].reset = MOT_CONST;
        // (the sword fighters' Dancing Blade first slash on the floor, 0x153's 0x32: the root motion alone, the speed a dash or a walk carried
        // dropped (the probe's mask 241 out of the dash's 244; sp_roy_s_dash 390 .. 404: energy 0 -0.647, -0.666 .. as from a stand, the dash's
        // 1.95 gone; Marth's from a stand 241 too, gfx_bf_marth_peach 520). Playtest 2026-12-23 (Roy slid 140 units); claim sm4sh.sword.dance-carry.
        // Only out of a kinetic that has the control or stop energy on: from a stand the motion energy is already the one running)
        if (x->status == sm4sh_char(w, e)->msc_first + 1 && e->situation == SM_GROUND && sm4sh_msc_s4l_fighter(w, e) && sm4sh_msc_approx(w, e) &&
            (on(x, S4_KE_CONTROL) || on(x, S4_KE_STOP))) {
            x->en_on &= ~(1u << S4_KE_CONTROL | 1u << S4_KE_STOP | 1u << S4_KE_GRAVITY);
            for (int i = S4_KE_GRAVITY; i <= S4_KE_STOP; i++) x->en[i].speed[0] = x->en[i].speed[1] = 0.0F;
            motion_setup(w, e, MOT_GROUND, 0.0F, 0.0F);
            sm4sh_energy_enable(e, S4_KE_MOTION, true);
            return;
        }
        if (robot_burner(w, e) >= 0) {
            // R.O.B.'s Robo Burner (SpecialHi 0x154, its fall 0x159; claim sm4sh.robot.burner, Tier 4: sp_robot_hi 380 .. 465): the rise
            // starts in the air at his up special row's column 1 (1) up, the fall goes on from the speed it has, the stick drifting him;
            // sm4sh_robot_burner_tick accelerates them
            const bool rise = robot_burner(w, e) == 2;
            x->en_on &= 1u << S4_KE_DAMAGE | 1u << S4_KE_GROUND_MOVEMENT | 1u << S4_KE_ENV_WIND | 1u << S4_KE_JOSTLE;
            for (int i = 0; i < S4_KE_COUNT; i++)
                if (!on(x, i) && i != S4_KE_JOSTLE) x->en[i].speed[0] = x->en[i].speed[1] = 0.0F;
            gravity_setup(w, e, rise ? sm4sh_vl(w, e, sm4sh_char(w, e), 14, 1) : c[1]);
            control_setup(w, e, CTRL_FALL_ADJUST, c[0]);
            sm4sh_energy_enable(e, S4_KE_GRAVITY, true);
            sm4sh_energy_enable(e, S4_KE_CONTROL, true);
            sm4sh_robot_burner_tick(w, e);
        }
        return;
    }
    // Sheik's Bouncing Fish (SpecialLw 0x155, its own kinetic type 0x6A, the game's code): the leap starts in the air at its down special row's
    // columns 1 and 2 (1.6 ahead, 3.0 up) from the ground, 3 and 4 (1.5, 3.0) from the air, ahead held on the stop energy, up on the gravity
    // energy losing 0.225 a tick (her gravity 0.15 x column 10, 1.5) to her fall speed (1.75); the kick (0x15F, type 0x6B) keeps the fall and
    // slows the ahead speed by column 14 (x 0.9) a tick (sp_sheik_lw_hit 390 .. 421, lw_air 396 .. 424; claim sm4sh.sheik.fish-leap)
    // Sheik's Vanish travel (0x15D, its own type 0x69): the speed its set-up put on the stop energy (script_2338: 2.5 straight up with the
    // stick neutral) carried unbraked, every other energy off (sp_sheik_hi_vanish 435 .. 453: energy 3 (0, 2.5) each tick, the enabled
    // mask 88; claim sm4sh.sheik.vanish-travel)
    if (type == 0x69 && sm4sh_msc_approx(w, e) && !strcmp(sm4sh_char(w, e)->base.name, "sheik") && x->status == sm4sh_char(w, e)->msc_first + 0xB) {
        x->en_on &= 1u << S4_KE_DAMAGE | 1u << S4_KE_GROUND_MOVEMENT | 1u << S4_KE_JOSTLE;
        x->en_on |= 1u << S4_KE_STOP;
        for (int i = 0; i < S4_KE_COUNT; i++)
            if (!on(x, i) && i != S4_KE_JOSTLE) x->en[i].speed[0] = x->en[i].speed[1] = 0.0F;
        const f32 vx = x->en[S4_KE_STOP].speed[0], vy = x->en[S4_KE_STOP].speed[1];
        stop_setup(w, e, vx);
        x->en[S4_KE_STOP].speed[1] = vy;
        x->en[S4_KE_STOP].brake[0] = 0.0F;
        return;
    }
    // Sheik's Burst Grenade on the ground (SpecialS 0x153 and its hold 0x15A, her own type 0x64): the stop energy alone (with the damage and ground movement:
    // the enabled mask 88), no root motion; the game's Sheik stands where she pressed it through the throw (sp_sheik_s 400 .. 437: x -60,
    // every energy 0), where the usual ground type stepped her 1.0 ahead on the motion's frame 1 and 0.6 more by frame 11 (the playtest of
    // 2026-12-28 evening, Sheik note 3; claim sm4sh.sheik.grenade-stand). A speed she carried in is braked by her ground friction (not recorded)
    if (type == 0x64 && sm4sh_msc_approx(w, e) && e->situation == SM_GROUND && !strcmp(sm4sh_char(w, e)->base.name, "sheik") &&
        (x->status == sm4sh_char(w, e)->msc_first + 1 || x->status == sm4sh_char(w, e)->msc_first + 8)) {   // (and its hold, 0x15A: sp_sheik_s_hold 438 ..)
        const f32 vx = on(x, S4_KE_CONTROL) ? x->en[S4_KE_CONTROL].speed[0] : 0.0F;
        x->en_on &= 1u << S4_KE_DAMAGE | 1u << S4_KE_GROUND_MOVEMENT;
        x->en_on |= 1u << S4_KE_STOP;
        for (int i = 0; i < S4_KE_COUNT; i++)
            if (!on(x, i) && i != S4_KE_JOSTLE) x->en[i].speed[0] = x->en[i].speed[1] = 0.0F;
        stop_setup(w, e, vx);
        x->en[S4_KE_STOP].brake[0] = fp(w, e, SM4SH_FP_GROUND_FRICTION);
        return;
    }
    if ((type == 0x6A || type == 0x6B) && sm4sh_msc_approx(w, e) && !strcmp(sm4sh_char(w, e)->base.name, "sheik") &&
        x->status == sm4sh_char(w, e)->msc_first + (type == 0x6A ? 3 : 0xD)) {
        x->en_on &= 1u << S4_KE_DAMAGE | 1u << S4_KE_GROUND_MOVEMENT | 1u << S4_KE_ENV_WIND | 1u << S4_KE_JOSTLE;
        x->en_on |= 1u << S4_KE_GRAVITY | 1u << S4_KE_STOP;
        for (int i = 0; i < S4_KE_COUNT; i++)
            if (!on(x, i) && i != S4_KE_JOSTLE) x->en[i].speed[0] = x->en[i].speed[1] = 0.0F;
        if (type == 0x6A) {
            bool air = e->situation != SM_GROUND;
            if (!air) sm4sh_set_situation(w, e, SM_AIR);
            gravity_setup(w, e, sm4sh_work_float(w, e, 0x08000000u | (air ? 4u : 2u)));
            x->en[S4_KE_GRAVITY].accel[1] = -fp(w, e, SM4SH_FP_GRAVITY) * sm4sh_work_float(w, e, 0x0800000Au);
            stop_setup(w, e, sm4sh_work_float(w, e, 0x08000000u | (air ? 3u : 1u)) * (f32)e->posture.facing);
            x->en[S4_KE_STOP].brake[0] = 0.0F;
        } else {
            x->en[S4_KE_STOP].brake[0] = 0.0F;   // (the kick's slowing: sm4sh_kinetics_update)
        }
        return;
    }
    if (type == S4KT_SPECIAL_GROUND && sm4sh_char(w, e)->pikmin && sm4sh_msc_approx(w, e)) c[0] = c[1] = 0.0F;   // (Olimar's ground specials start at rest: pk_throw_far 389 .. 392, the dash's 1.47 gone at once; claim sm4sh.pikmin.special-stop)
    // (and so does an approximate ground special out of a dash or a run, its speed the control energy's own: Mario's, Kirby's and Donkey
    // Kong's side specials stop where they start, sp_mario_s_dash / sp_kirby_s_dash / sp_donkey_s_dash 390 ..; the playtest's "too much
    // velocity on the side special", 2026-12-28; claim sm4sh.kinetic.special-ground-dash-stop)
    if ((type == S4KT_SPECIAL_GROUND || type == S4KT_MOTION) && e->situation == SM_GROUND && on(x, S4_KE_CONTROL) &&
        x->en[S4_KE_CONTROL].reset == CTRL_DASH && sm4sh_msc_approx(w, e))
        c[0] = c[1] = 0.0F;
    bool dmg = on(x, S4_KE_DAMAGE);
    const bool stop_on = on(x, S4_KE_STOP);
    x->en_on = 1u << S4_KE_DAMAGE | 1u << S4_KE_GROUND_MOVEMENT;
    (void)dmg;
    s32 sw = type;
    bool kept_stop = false;
    if (type == 0x64 && sm4sh_msc_s4r_fighter(w, e)) sw = 0x12;   // (Ryu's Shoryuken rise: the root motion alone, scaled by the strength; claim sm4sh.ryu.shoryuken-rise)
    // (an approximate special's type 0xD: the situation's usual one. 0x11 runs as itself for every fighter, the root motion alone: Kirby's
    // Stone end rises by its animation, sp_kirby_lw_ground 441 ..; claim sm4sh.vet.kinetics; Captain Falcon's and Ganondorf's air side
    // specials hold their height, gravity coming back from 0; claim sm4sh.kinetic.motion-air)
    // (but one whose status has put its speed on the stop energy and turned it on runs as itself: Falco's Fire Bird rush, 0x157's init
    // sets the aim's speed there and its main asks 0xD, as Fox's traced Fire Fox; sp_falco_hi_air_back / _down, claim sm4sh.falco.hi-aim)
    if (type == S4KT_STOP_ONLY && sm4sh_msc_approx(w, e) && !stop_on) sw = -1;
    // the super jump's air types (0x41 the air start, 0x42 its climb), for every fighter whose up special asks them (Mario's, Luigi's, Dr. Mario's,
    // Cloud's, Corrin's, Charizard's, Shulk's, Zero Suit Samus's): sm4sh_sjp_air below
    if ((type == S4KT_SJP_AIR || type == S4KT_SJP_AIR_TRANS) && sm4sh_msc_approx(w, e) && e->situation != SM_GROUND) sw = 0x1000 | type;
    switch (sw) {
    case 0x1000 | S4KT_SJP_AIR:
        // The super jump started in the air (KineticModule 0x41, the game's native; the S4 counterpart of Ultimate's SUPER_JUMP_PUNCH_AIR, claim
        // sm4sh.kinetic.sjp-air): gravity goes on from the speed carried at status float 10 a tick (Mario's 0.5) to the fall speed, the carried x
        // speed times status float 9 (Mario's 0.67, Luigi's 0, Charizard's 0.66) on the stop energy, braking by the air friction; no air control,
        // no root motion (the probe's mask 250). upb_ledge_mario_side 332 .. 336: -1.133 -> -1.5, the stop energy 0.67 x -0.941 = -0.6305, then
        // 0.015 less a tick; _kamui_, _szerosuit_, _cloud_, _shulk_ (0.009, 0.008 a tick: their air friction); _luigi_ (0: no x at all)
        gravity_setup(w, e, c[1]);
        {
            const f32 ay = sm4sh_work_float(w, e, 0x0100000Au);
            if (ay > 0.0F) x->en[S4_KE_GRAVITY].accel[1] = -ay;
        }
        stop_setup(w, e, c[0] * sm4sh_work_float(w, e, 0x01000009u));
        x->en[S4_KE_STOP].brake[0] = fp(w, e, SM4SH_FP_AIR_FRICTION);
        sm4sh_energy_enable(e, S4_KE_GRAVITY, true);
        sm4sh_energy_enable(e, S4_KE_STOP, true);
        break;
    case 0x1000 | S4KT_SJP_AIR_TRANS:
        // its climb (0x42, at the status's own flag 0x2100000d): the root motion alone, x and y, the speed carried shown on the change's tick
        // (upb_ledge_cloud_side 340: (-0.570, -1.680), the stop energy's x and the fall), turned toward the stick by motion_update
        motion_setup(w, e, MOT_AIR, c[0], c[1]);
        sm4sh_energy_enable(e, S4_KE_MOTION, true);
        break;
    case S4KT_RESET:   // nothing moves the fighter (the entrance)
        sm4sh_energy_enable(e, S4_KE_DAMAGE, false);
        break;
    case S4KT_MOTION: case S4KT_SPECIAL_GROUND:
        // (a carried speed, or one out of a status's own walk (CTRL_MOVE), goes to the stop energy, braked by the ground friction: Dedede's
        // SpecialLwWalk -> SpecialLwHold 0.694 -> 0.6456 -> 0.5972 .., sp_dedede_lw_walk 440; his up special's landing 0.55 -> 0.5016,
        // sp_dedede_hi_diag 465; claim sm4sh.kinetic.control-move-stop)
        if (type == S4KT_SPECIAL_GROUND && sm4sh_msc_approx(w, e) && e->situation == SM_GROUND && (x->en[S4_KE_CONTROL].reset == CTRL_MOVE || (c[0] != 0.0F && !sm4sh_msc_s4r_fighter(w, e)))) {   // (Ryu's own types keep theirs: sm4sh_msc_sys_s4r.c)
            stop_setup(w, e, c[0]);
            x->en[S4_KE_STOP].brake[0] = fp(w, e, SM4SH_FP_GROUND_FRICTION);
            x->en[S4_KE_CONTROL].reset = -1;
            sm4sh_energy_enable(e, S4_KE_STOP, true);
            break;
        }
        // (an approximate special's type 6 only brakes the carried speed by the ground friction: Marth's SpecialNEnd
        // stays where it is though its animation translates; claim sm4sh.kinetic.special-ground-brake)
        motion_setup(w, e, type == S4KT_SPECIAL_GROUND && sm4sh_msc_approx(w, e) ? MOT_BRAKE : MOT_GROUND, c[0], c[1]);
        sm4sh_energy_enable(e, S4_KE_MOTION, true);
        // (a special's type 6 leaves the stop energy on, at rest: energy_enabled 248 in every recording that shows it; a status that
        // sets its speed afterwards moves the fighter by it, Samus's Charge Shot recoil, sp_samus_n_full 423; claim sm4sh.kinetic.special6-stop)
        if (type == S4KT_SPECIAL_GROUND && e->situation == SM_GROUND) {
            stop_setup(w, e, 0.0F);
            sm4sh_energy_enable(e, S4_KE_STOP, true);
        }
        break;
    case S4KT_SLIP:   // Slip (0x83): the run's speed slides on, 0.06 (Fox's ground friction) less a tick from the next (sp_diddy_lw_slip 465 .. 492)
        motion_setup(w, e, MOT_BRAKE, c[0], c[1]);
        sm4sh_energy_enable(e, S4_KE_MOTION, true);
        break;
    case S4KT_MOTION_AIR:   // Illusion's air rush: the motion energy alone (claim sm4sh.s47.kinetic-11)
        // (the carried speed is shown on the change's tick, as 0x12's: Captain Falcon's air Raptor Boost, sp_captain_s_air_miss 312 (0.075, 1.177))
        motion_setup(w, e, MOT_AIR, c[0], c[1]);
        sm4sh_energy_enable(e, S4_KE_MOTION, true);
        break;
    case 0x1C:   // a gun's dash fire (ItemShoot's 0x9D): the control energy forward at fighter_param 65 (ItemFire Dash F Velocity, Fox's 1.92), braked
                 // by the ground friction, the stick not read (0.06 a tick: item_raygun_miss 1320 .. 1345; claim sm4sh.item.shoot-dash)
        setup(e, S4_KE_CONTROL, CTRL_FALL_ADJUST, fp(w, e, 65) * (f32)e->posture.facing, 0.0F);
        x->en[S4_KE_CONTROL].brake[0] = fp(w, e, SM4SH_FP_GROUND_FRICTION);
        sm4sh_energy_enable(e, S4_KE_CONTROL, true);
        break;
    case S4KT_STOP_ONLY:   // Fire Fox's flight, ground and air (claim sm4sh.s47.kinetic-0d): only the stop energy (the status sets its speed each frame)
        // (with no limit: the air limit of the hold's type-6 reset is gone, the speed kept. Falco's Fire Bird hold resets it so in the air, the
        // rush sets -2.97 ahead and asks 0xD, and the game's stays -2.97 through brake 0: sp_falco_hi_air_back 372 .. 376, upb_ledge_falco_side;
        // claim sm4sh.kinetic.stop-air-limit)
        x->en[S4_KE_STOP].limit[0] = x->en[S4_KE_STOP].limit[1] = -1.0F;
        sm4sh_energy_enable(e, S4_KE_STOP, true);
        break;
    case S4KT_MOTION_LOOP:
        motion_setup(w, e, MOT_GROUND_LOOP, c[0], c[1]);
        sm4sh_energy_enable(e, S4_KE_MOTION, true);
        break;
    case S4KT_RESET_NORMAL:
        break;
    case S4KT_TURN:
        control_setup(w, e, CTRL_TURN, c[0]);
        sm4sh_energy_enable(e, S4_KE_CONTROL, true);
        break;
    case S4KT_DASH:
        control_setup(w, e, CTRL_DASH, c[0]);
        sm4sh_energy_enable(e, S4_KE_CONTROL, true);
        break;
    case S4KT_RUN_STOP: {   // the carried speed within ±dash speed (Mario's run 2.03 -> 1.6)
        f32 d = fp(w, e, SM4SH_FP_DASH_INITIAL);
        stop_setup(w, e, c[0] > d ? d : c[0] < -d ? -d : c[0]);
        sm4sh_energy_enable(e, S4_KE_STOP, true);
        break;
    }
    case S4KT_MOTION_FALL: case S4KT_SPECIAL_AIR: {
        // the special made the control energy unable (Fire Fox's start): the horizontal speed stays in the stop energy, braking
        // by the air friction, and the control energy stays off (claim sm4sh.s47.fall-stop-carry)
        // type 0xA in the air: the control energy off, the horizontal speed carried in the stop energy (energy_enabled 0xFA in every recording
        // of it but Pac-Man's side special, mech_brev_fox 316: the blaster's air loop after a B-reverse, 0.27 -> the stop energy's 0.255; the 47
        // recordings with type 0xA unchanged; claim sm4sh.kinetic.special-air-stop). The Fall that follows a special is the common status: its
        // control energy is on (claim sm4sh.s414.fall-after-special)
        bool ctl_off = type == S4KT_SPECIAL_AIR;
        gravity_setup(w, e, c[1]);
        if (!ctl_off) control_setup(w, e, CTRL_FALL_ADJUST, c[0]);
        // (asked again for the type it already has, the game carries the summed speed into the stop energy as at any change, and its motion energy
        // starts from rest but keeps the step it had: the next frame's speed is the root motion's step less the last one. Donkey Kong's air
        // Headbutt asks 0xA in every exec (msc script_2252): the game's energy 0 runs 0.355, 0.496, 0.175, -0.146 .. where the steps are 0.355,
        // 0.851, 1.026, 0.879, so he moves by his animation alone; the sim's whole step on top of the carried ones flew him 3.4 a tick across
        // the stage (sp_donkey_s_air 345 .., the playtest's "launched with a lot of velocity", 2026-12-28_144808 note 3; claim
        // sm4sh.kinetic.same-type-motion))
        const bool again = type == S4KT_SPECIAL_AIR && old_type == type && motion_was_on && x->en[S4_KE_MOTION].reset == MOT_AIR;
        const f32 step[2] = { x->en[S4_KE_MOTION].prev[0], x->en[S4_KE_MOTION].prev[1] };
        motion_setup(w, e, MOT_AIR, 0.0F, 0.0F);
        if (again) {
            x->en[S4_KE_MOTION].rel[0] = step[0];
            x->en[S4_KE_MOTION].rel[1] = step[1];
        }
        sm4sh_energy_enable(e, S4_KE_GRAVITY, true);
        if (!ctl_off) sm4sh_energy_enable(e, S4_KE_CONTROL, true);
        sm4sh_energy_enable(e, S4_KE_MOTION, true);
        if (ctl_off) {
            Sm4shEnergy *st = &x->en[S4_KE_STOP];
            if (!x->mw.kstop) {   // (an air start whose script already carried the speed into the stop energy, Fire Fox from a jump, keeps that: 0.8 of it)
                st->speed[0] = c[0];
                st->speed[1] = 0.0F;
                st->stable[0] = st->stable[1] = 0.0F;   // (a stop energy never set up: no limit, brake to 0; sp_lucario_s_air)
                st->limit[0] = st->limit[1] = -1.0F;
            }
            st->brake[0] = fp(w, e, SM4SH_FP_AIR_FRICTION);
            sm4sh_energy_enable(e, S4_KE_STOP, true);
        }
        x->en_on &= ~(u32)(x->mw.kclear & ~(1u << S4_KE_CONTROL));   // (the motion energy cleared by sys 0x35 stays off through this type: claim sm4sh.s47.kutil-clear)
        // (Shulk's Air Slash past its rise (0x154's 0xA at the motion's frame 27): no root motion, his own MSC turning the control energy on each
        // tick; the probe's mask 254, sp_shulk_hi_ground_one 327 ..; claim sm4sh.shulk.hi-ground-rise)
        // Cloud's Climhazzard the same (0x154's 0xA at the motion's frame 25, past the rise, plain and Limit): mask 254 from sp_cloud_hi_rise 405,
        // energy 0 at 0 where the sim ran the motion's falling root on top of the gravity (y 1.2 at 432 against the game's 21.1; the 2026-12-30
        // playtest's 151457_cloud notes 2 and 3, "more gravity than it should"; claim sm4sh.cloud.hi-fall-motion)
        if (ctl_off && x->status == 0x154 && sm4sh_msc_approx(w, e) &&
            (!strcmp(sm4sh_char(w, e)->base.name, "shulk") || !strcmp(sm4sh_char(w, e)->base.name, "cloud"))) {
            sm4sh_energy_enable(e, S4_KE_MOTION, false);
            x->en[S4_KE_MOTION].speed[0] = x->en[S4_KE_MOTION].speed[1] = 0.0F;
        }
        break;
    }
    case S4KT_JUMP: {   // the carried speed · ground-to-air mul + the stick's, within the jump cap
        f32 vx = fp(w, e, SM4SH_FP_GROUND_TO_AIR_MUL) * c[0] + fp(w, e, SM4SH_FP_JUMP_H_MAX) * x->pad.stick[0];
        f32 m = fp(w, e, SM4SH_FP_AIR_H_CAP);
        if (vx > m) vx = m;
        if (vx < -m) vx = -m;
        control_setup(w, e, CTRL_FALL_ADJUST, vx);
        // (the jump's speed takes the plain gravity: Shulk's Jump Art's x1.3 acts from the next step only, meter_shulk_art1 775; claim sm4sh.shulk.art-factors)
        f32 g = sm4sh_fp_plain(w, e, SM4SH_FP_GRAVITY);
        f32 h = fp(w, e, sm4sh_sflag(x, S4_SF_JUMP_MINI) ? SM4SH_FP_HOP_HEIGHT : SM4SH_FP_JUMP_HEIGHT);
        gravity_setup(w, e, sm4sh_jump_speed_y(h, g));
        sm4sh_energy_enable(e, S4_KE_GRAVITY, true);
        sm4sh_energy_enable(e, S4_KE_CONTROL, true);
        // the kinetic module reads UNIQ from the Jump status's first tick (probe: module +0x11c = 0x32, claim sm4sh.kinetic.jump-type)
        x->kinetic_type = S4KT_UNIQ;
        break;
    }
    case S4KT_CLIFF_MOVE:   // the carried speed shown; from the next frame the step (motion_update)
        setup(e, S4_KE_MOTION, MOT_CLIFF_MOVE, c[0], c[1]);
        sm4sh_energy_enable(e, S4_KE_MOTION, true);
        break;
    case S4KT_CLIFF: case S4KT_CLIFF_GROUND:
        setup(e, S4_KE_MOTION, MOT_CLIFF, 0.0F, 0.0F);
        sm4sh_energy_enable(e, S4_KE_MOTION, true);
        break;
    case S4KT_ROBBED: {   // ref: msc script_181: backward at common 123, up at common 124 x gravity
        f32 g = fp(w, e, SM4SH_FP_GRAVITY);
        setup(e, S4_KE_MOTION, MOT_CONST, -cp(w, e, CP_ROBBED_SPEED_X) * (f32)e->posture.facing, 0.0F);
        gravity_setup(w, e, cp(w, e, CP_ROBBED_JUMP_MUL) * g);
        sm4sh_energy_enable(e, S4_KE_MOTION, true);
        sm4sh_energy_enable(e, S4_KE_GRAVITY, true);
        break;
    }
    case S4KT_CLIFF_JUMP: case S4KT_CLIFF_JUMP3: {   // the ledge jump: fighter_param 68's height, 67 forward
        f32 g = fp(w, e, SM4SH_FP_GRAVITY);
        gravity_setup(w, e, sm4sh_jump_speed_y(fp(w, e, FP_CLIFF_JUMP_Y), g));
        control_setup(w, e, CTRL_FALL_ADJUST, fp(w, e, FP_CLIFF_JUMP_X) * (f32)e->posture.facing);
        sm4sh_energy_enable(e, S4_KE_GRAVITY, true);
        sm4sh_energy_enable(e, S4_KE_CONTROL, true);
        break;
    }
    case S4KT_SHIELD_BREAK:   // (the probe's enabled mask 0xF2: gravity, damage, wind, jostle; no control: mech_shield_break 753 .. 799)
        gravity_setup(w, e, c[1]);
        sm4sh_energy_enable(e, S4_KE_GRAVITY, true);
        break;
    case S4KT_DAMAGE_FALL:
        gravity_setup(w, e, c[1]);
        control_setup(w, e, CTRL_FALL_ADJUST, c[0]);
        sm4sh_energy_enable(e, S4_KE_GRAVITY, true);
        sm4sh_energy_enable(e, S4_KE_CONTROL, true);
        break;
    case S4KT_WALL_JUMP: {   // fighter_param 0x47 up, 0x46 away (within the air speed: Mario's 1.3 shows 1.15; mech_wj_fall_396 400)
        gravity_setup(w, e, fp(w, e, 0x47));
        control_setup(w, e, CTRL_FALL_ADJUST, fp(w, e, 0x46) * (f32)e->posture.facing);
        sm4sh_energy_enable(e, S4_KE_GRAVITY, true);
        sm4sh_energy_enable(e, S4_KE_CONTROL, true);
        break;
    }
    case S4KT_PASSIVE_WALL: case S4KT_PASSIVE_WALL_JUMP: {
        // ref: msc script_1707 / 1712: the wall tech (0x27) and its jump (0x28) once their still frames are out: the stop energy away from the wall at
        // fighter_param 0x45 (0.5) / 0x46 braking by the air friction, above the air speed too (Fox's 1.4 shows 1.4), gravity from 0 / from
        // fighter_param 0x47 (mech_wall_fox_r475 479, mech_wall_fox_wj 482; claim sm4sh.wall.passive)
        const bool jump = type == S4KT_PASSIVE_WALL_JUMP;
        gravity_setup(w, e, jump ? fp(w, e, 0x47) : 0.0F);
        stop_setup(w, e, fp(w, e, jump ? 0x46 : 0x45) * (f32)e->posture.facing);
        x->en[S4_KE_STOP].brake[0] = fp(w, e, SM4SH_FP_AIR_FRICTION);
        sm4sh_energy_enable(e, S4_KE_GRAVITY, true);
        sm4sh_energy_enable(e, S4_KE_STOP, true);
        break;
    }
    case S4KT_CLING_FALL:   // the cling let go with the stick down (0x2C): gravity from 0, the control energy away from the wall at fighter_param 0x45
                            // (Sheik's 0.5, braking by the air friction: mech_cling_sheik_down 455; claim sm4sh.wall.cling-options)
        gravity_setup(w, e, 0.0F);
        control_setup(w, e, CTRL_FALL_ADJUST, fp(w, e, 0x45) * (f32)e->posture.facing);
        sm4sh_energy_enable(e, S4_KE_GRAVITY, true);
        sm4sh_energy_enable(e, S4_KE_CONTROL, true);
        break;
    case S4KT_CLING_JUMP: {   // the air jump's speed up, away from the wall at the air speed x common 0xAC (Sheik's 0.55: mech_cling_sheik_jump 470)
        f32 g = fp(w, e, SM4SH_FP_GRAVITY);
        gravity_setup(w, e, sm4sh_jump_speed_y(fp(w, e, SM4SH_FP_AIRJUMP_HEIGHT), g));
        control_setup(w, e, CTRL_FALL_ADJUST, fp(w, e, SM4SH_FP_AIR_SPEED) * cp(w, e, 0xAC) * (f32)e->posture.facing);
        sm4sh_energy_enable(e, S4_KE_GRAVITY, true);
        sm4sh_energy_enable(e, S4_KE_CONTROL, true);
        break;
    }
    case S4KT_JUMP_AERIAL: {
        f32 g = fp(w, e, SM4SH_FP_GRAVITY);
        gravity_setup(w, e, sm4sh_jump_speed_y(fp(w, e, SM4SH_FP_AIRJUMP_HEIGHT), g));
        control_setup(w, e, CTRL_FALL_ADJUST, fp(w, e, SM4SH_FP_AIRJUMP_H_MAX) * x->pad.stick[0]);
        sm4sh_energy_enable(e, S4_KE_GRAVITY, true);
        sm4sh_energy_enable(e, S4_KE_CONTROL, true);
        break;
    }
    case S4KT_FLY: {   // ref: msc script_475 / 508 (status Fly, kinetic 3); claims sm4sh.fly.multijump, sm4sh.fly.jump-speed, sm4sh.fly.air-control
        f32 g = fp(w, e, SM4SH_FP_GRAVITY);
        // the start speed is a row of the fighter's vl group 17 (one row a jump, the jump after the first); a value of 10 or more is a
        // height (Charizard's 28 and 18) that becomes the speed the air jump's way
        const Sm4shChar *ch = sm4sh_char(w, e);
        f32 sy = 20.0F * g;
        if (ch->nvl > 17 && ch->vl[17].count > 0 && ch->vl[17].per > 0) {
            s32 row = x->jump_count - 1;
            if (row < 0) row = 0;
            if (row >= ch->vl[17].count) row = ch->vl[17].count - 1;
            f32 v = sm4sh_vl(w, e, ch, 17, (u32)row * ch->vl[17].per);
            sy = v >= 10.0F ? sm4sh_jump_speed_y(v, g) : v;
        }
        gravity_setup(w, e, sy);
        control_setup(w, e, CTRL_FALL_ADJUST, 0.0F);
        {   // the horizontal start is 0.8 of the stick, at most 0.8 of the stable speed; the stick's own acceleration is 0.8 of the air's
            Sm4shEnergy *ce = &x->en[S4_KE_CONTROL];
            f32 cap = FLY_CONTROL_MUL * ce->stable[0], sp = FLY_CONTROL_MUL * x->pad.stick[0];
            ce->speed[0] = sp > cap ? cap : sp < -cap ? -cap : sp;
            ce->mul_x *= FLY_CONTROL_MUL;
        }
        sm4sh_energy_enable(e, S4_KE_GRAVITY, true);
        sm4sh_energy_enable(e, S4_KE_CONTROL, true);
        break;
    }
    case 0x0:   // the plain air fall the common item throw asks in the air (its 0x10 0 0): gravity and the air control go on from the speed carried, no
                // root motion (the probe's mask 246; Peach's air turnip throw, sp_peach_lw_item_air_fwd 462 ..: energy 1 0.894 falling 0.068 a tick, energy 2
                // 0.15 braked 0.01; claim sm4sh.kinetic.type-0)
        gravity_setup(w, e, c[1]);
        control_setup(w, e, CTRL_FALL_ADJUST, c[0]);
        sm4sh_energy_enable(e, S4_KE_GRAVITY, true);
        sm4sh_energy_enable(e, S4_KE_CONTROL, true);
        break;
    case 0x4F:   // ref: msc script_2251 (Mewtwo's JumpAerial pre, kinetic 0x4F): the root motion rises (no gravity), the control energy stays on (claim sm4sh.mewtwo.air-jump)
        motion_setup(w, e, MOT_AIR, 0.0F, 0.0F);
        control_setup(w, e, CTRL_FALL_ADJUST, fp(w, e, SM4SH_FP_AIRJUMP_H_MAX) * x->pad.stick[0]);
        sm4sh_energy_enable(e, S4_KE_MOTION, true);
        sm4sh_energy_enable(e, S4_KE_CONTROL, true);
        break;
    case 0x50:   // ref: msc AttackAir's init line (Ness's script_357; Mewtwo, Ness, Lucas): an aerial out of the air jump adds the jump's motion as the
                 // second motion at its frame and goes on rising by its TransN, no gravity; the speed carried goes to the control energy, which brakes
                 // by the air friction (jump_aerial_ness_nair 352 ..: control 0.221, 0.199, 0.176 ..; motion energy the jump's frame 8 on at 353;
                 // claim sm4sh.jump.aerial-inherit)
        motion_setup(w, e, MOT_AIR, 0.0F, 0.0F);
        x->en[S4_KE_MOTION].reset = S4_MOT_2ND;
        control_setup(w, e, CTRL_FALL_ADJUST, c[0]);
        sm4sh_energy_enable(e, S4_KE_MOTION, true);
        sm4sh_energy_enable(e, S4_KE_CONTROL, true);
        break;
    case 0x12:   // the root motion alone, x and y (Marth's SpecialHi on a hit: no gravity, no control; claim sm4sh.kinetic.motion-only)
        motion_setup(w, e, MOT_AIR, c[0], c[1]);   // (the carried speed is shown on the change's tick)
        // in the air the root motion runs x the special's row column 5 (Marth's 1.1: his SpecialAirHi rises 13.55 where the
        // ground one rises 12.32 on the same animation; claim sm4sh.kinetic.motion-air-scale)
        if (x->mw.air_start && sm4sh_msc_approx(w, e)) {
            f32 k = sm4sh_work_float(w, e, 0x08000005u);
            if (k > 0.0F) x->en[S4_KE_MOTION].mul_x = k;
        }
        sm4sh_energy_enable(e, S4_KE_MOTION, true);
        break;
    default:
        // an approximate special's own kinetic type (0x40.. and the like): the situation's usual one, the
        // natives then set its energies (sm4sh_energy_reset)
        if (sm4sh_msc_approx(w, e)) {
            // (Shulk's Air Slash, 0x154: its 0x42 at the rise's flag 0x2100000D, set while he stands, is his root motion in x and y on the ground
            // too: the motion's -0.085 brings him back to the floor on that tick and its 6.638 the tick after lifts him off, no gravity yet
            // (sp_shulk_hi_ground_one 309 .. 311; ours held him on the floor and he slid along it, the 2026-12-28 playtest's "up special doesn't
            // work from the ground"; claim sm4sh.shulk.hi-ground-rise)
            const char *sn = type == 0x42 && e->situation == SM_GROUND ? sm4sh_char(w, e)->base.name : NULL;
            if (sn && !strcmp(sn, "shulk")) {
                motion_setup(w, e, MOT_AIR, c[0], 0.0F);
                sm4sh_energy_enable(e, S4_KE_MOTION, true);
                break;
            }
            const char *gk = e->situation == SM_GROUND && type == 0x66 ? sm4sh_kind_name(sm4sh_char(w, e)->base.kind) : NULL;
            if (gk && !strcmp(gk, "captain") && x->mw.special == 3) {
                // (the ground Falcon Kick's end, 0x15B, init script_2311: 0x66 hands the kick's speed to the stop energy alone (the mask 248), which its
                // exec brakes (script_2312 -> 2313: the row's column 4 while flag 0x2100000D is on, then fighter_param 7). sp_captain_lw_slide 451 ..:
                // 2.52, 2.47, 2.42, then 0.12 a tick to rest at 43.7; ours kept it on the motion energy, 0.05 a tick, and slid 22 further
                // (playtest 2026-12-28 18:36 "slides too far after the ground Falcon Kick"; claim sm4sh.captain.kick-end-stop)
                stop_setup(w, e, c[0]);
                x->en[S4_KE_MOTION].speed[0] = x->en[S4_KE_MOTION].speed[1] = 0.0F;
                sm4sh_energy_enable(e, S4_KE_MOTION, false);
                sm4sh_energy_enable(e, S4_KE_STOP, true);
            } else if (e->situation == SM_GROUND) {
                motion_setup(w, e, MOT_GROUND, c[0], c[1]);
                sm4sh_energy_enable(e, S4_KE_MOTION, true);
            } else {
                // (Dedede's 0x64, SpecialAirHiTurn 0x16F, the flick out of Super Dedede Jump's rise: the rise is cut to 0.2, then his gravity
                // and fall speed; sp_dedede_hi_flick 420: 1.56 -> 0.2, 0.112, 0.024 .. -1.95. A fit to one recording: the game's code, no native;
                // claim sm4sh.dedede.hi-turn-rise)
                const char *kn = type == 0x64 ? sm4sh_kind_name(sm4sh_char(w, e)->base.kind) : NULL;
                if (kn && !strcmp(kn, "dedede") && c[1] > 0.2F) c[1] = 0.2F;
                // (PK Thunder's 0x65 (the bolt's launch) and 0x66 (steering it) in the air: no air control, the carried speed braking by the air
                // friction; the stick steers the bolt only. Cemu, Ness's air PK Thunder: x 16.55 throughout 0x15A with the stick pushed, where ours drifted
                // 13.2 -> 34.7 and turned; claim sm4sh.pk.thunder-air-hold)
                const char *pn = type == 0x65 || type == 0x66 ? sm4sh_char(w, e)->base.name : NULL;
                if (pn && (!strcmp(pn, "ness") || !strcmp(pn, "lucas"))) {
                    // (the launch keeps half the air speed: ness_air_drift 394 .. 396, 0.649 -> 0.302 = 0.3245 less one tick's 0.0225; native, a fit)
                    gravity_setup(w, e, c[1]);
                    sm4sh_air_drift(w, e, 0.0F, type == 0x65 ? c[0] * 0.5F : c[0]);
                    sm4sh_energy_enable(e, S4_KE_CONTROL, false);
                    sm4sh_energy_enable(e, S4_KE_GRAVITY, true);
                    break;
                }
                // (a status that has put the carried x on the stop energy and turned it on before asking its own type keeps it there: no air
                // control, no root motion, the stop braking by the air friction, the gravity going on from the speed it set. Sheik's Vanish (0x68)
                // and Palutena's Warp (0x64) started in the air, upb_ledge_sheik_side 332 .. 340: energy 3 -0.884 -> -0.869 .., the enabled mask 90;
                // upb_ledge_palutena_side 332: -0.4867 -> -0.4767; claim sm4sh.kinetic.special-air-stop-kept)
                // (Mewtwo's Teleport and Palutena's Warp, 0x64, start that way whether or not the status set the stop's speed: the carried x on the
                // stop energy, the fall by their up special row's column 2 to column 3 (0.04 / 0.03 to 0.75), a faster fall cut to it at once;
                // upb_ledge_mewtwo_side 332 .. 339: -1.312 -> -0.75, -1.035 braking 0.016 a tick; _palutena_side 332 .. 342)
                const char *tn = type == 0x64 ? sm4sh_char(w, e)->base.name : NULL;
                const bool tele = tn && (!strcmp(tn, "mewtwo") || !strcmp(tn, "palutena"));
                // (up specials only: Meta Knight's air Drill Rush, 0x68 with its stop energy on, is not this, sp_metaknight_s_air_up 435)
                if (x->mw.special == 2 && (tele || (stop_on && x->en[S4_KE_STOP].speed[0] != 0.0F))) {
                    const f32 sx = stop_on && x->en[S4_KE_STOP].speed[0] != 0.0F ? x->en[S4_KE_STOP].speed[0] : c[0];
                    gravity_setup(w, e, c[1]);
                    stop_setup(w, e, sx);
                    x->en[S4_KE_STOP].brake[0] = fp(w, e, SM4SH_FP_AIR_FRICTION);
                    x->en[S4_KE_CONTROL].speed[0] = x->en[S4_KE_CONTROL].speed[1] = 0.0F;
                    x->en[S4_KE_MOTION].speed[0] = x->en[S4_KE_MOTION].speed[1] = 0.0F;
                    sm4sh_energy_enable(e, S4_KE_GRAVITY, true);
                    sm4sh_energy_enable(e, S4_KE_STOP, true);
                    kept_stop = true;   // (the mask 90: no wind, no jostle either)
                    if (tele) {
                        const f32 ay = sm4sh_work_float(w, e, 0x08000002u), cap = sm4sh_work_float(w, e, 0x08000003u);
                        if (ay > 0.0F) x->en[S4_KE_GRAVITY].accel[1] = -ay;
                        if (cap > 0.0F) x->en[S4_KE_GRAVITY].stable[1] = x->en[S4_KE_GRAVITY].limit[1] = cap;
                    }
                    // (Sheik's 0x68 falls by her up special row's column 1, 0.19, not her gravity's 0.15: _sheik_side 332 .. 350, 3.2 -> 3.01 ..;
                    // the counterpart of Ultimate's KT_SHEIK_SPECIAL_AIR_HI accel_y, ult_kinetic.c)
                    if (type == 0x68 && !strcmp(sm4sh_char(w, e)->base.name, "sheik")) {
                        const f32 ay = sm4sh_work_float(w, e, 0x08000001u);
                        if (ay > 0.0F) x->en[S4_KE_GRAVITY].accel[1] = -ay;
                        const f32 cap = sm4sh_work_float(w, e, 0x08000002u);   // (and falls no faster than column 2, 0.25: 351 ..)
                        if (cap > 0.0F) x->en[S4_KE_GRAVITY].stable[1] = cap;
                    }
                    break;
                }
                // (Falcon Dive and Dark Dive started in the air, 0x64 from their SpecialHi 0x154's main, script_2284: no gravity, the rise and its fall
                // the root motion's alone, the jump's speed dropped, the stop energy on at rest (the mask 253). sp_captain_hi_air_fall 448 .. 511: vy 0 .. 0
                // through the hover, 2.30 at the top, -1.837 at the end, which FallSpecial carries; ours kept the gravity on beside the motion and
                // handed FallSpecial -3.67 (playtest 2026-12-28 18:36 "falls much faster after the up special"; claim sm4sh.captain.dive-air-kinetic)
                // (Bayonetta's air Afterburner Kick, 0x65 from 0x15E's main (script_2399) with no energy call after it: the root motion alone, the gravity and
                // the air control off (the mask 241). sp_bayonetta_hi_s_air 471 .. 515: vy the motion's, 0.25 .. -1.36, the gravity energy 0 throughout;
                // ours fell by her gravity beside the motion, 1.77 a tick more (playtest 2026-12-28 19:47 "much more gravity after the side special";
                // claim sm4sh.bayonetta.afterburner-air-kinetic)
                const char *bn = type == 0x65 ? sm4sh_kind_name(sm4sh_char(w, e)->base.kind) : NULL;
                if (bn && !strcmp(bn, "bayonetta") && x->mw.special == 1) {
                    motion_setup(w, e, MOT_AIR, 0.0F, 0.0F);
                    x->en[S4_KE_GRAVITY].speed[0] = x->en[S4_KE_GRAVITY].speed[1] = 0.0F;
                    x->en[S4_KE_CONTROL].speed[0] = x->en[S4_KE_CONTROL].speed[1] = 0.0F;
                    sm4sh_energy_enable(e, S4_KE_GRAVITY, false);
                    sm4sh_energy_enable(e, S4_KE_CONTROL, false);
                    sm4sh_energy_enable(e, S4_KE_MOTION, true);
                    break;
                }
                const char *dn = type == 0x64 ? sm4sh_kind_name(sm4sh_char(w, e)->base.kind) : NULL;
                if (x->mw.special == 2 && dn && (!strcmp(dn, "captain") || !strcmp(dn, "ganon"))) {
                    control_setup(w, e, CTRL_FALL_ADJUST, 0.0F);
                    motion_setup(w, e, MOT_AIR, 0.0F, 0.0F);
                    stop_setup(w, e, 0.0F);
                    x->en[S4_KE_GRAVITY].speed[0] = x->en[S4_KE_GRAVITY].speed[1] = 0.0F;
                    sm4sh_energy_enable(e, S4_KE_GRAVITY, false);
                    sm4sh_energy_enable(e, S4_KE_CONTROL, true);
                    sm4sh_energy_enable(e, S4_KE_MOTION, true);
                    sm4sh_energy_enable(e, S4_KE_STOP, true);
                    break;
                }
                gravity_setup(w, e, c[1]);
                control_setup(w, e, CTRL_FALL_ADJUST, c[0]);
                motion_setup(w, e, MOT_AIR, 0.0F, 0.0F);
                sm4sh_energy_enable(e, S4_KE_GRAVITY, true);
                sm4sh_energy_enable(e, S4_KE_CONTROL, true);
                sm4sh_energy_enable(e, S4_KE_MOTION, true);
            }
            break;
        }
        if (sim_warn_once(w, S4_WARN_KINETIC | (u32)type))
            fprintf(stderr, "sm4sh: kinetic type 0x%x not implemented\n", type);
        break;
    }
    if ((type == 0x64 || type == 0x65) && robot_rotor(w, e)) {
        // R.O.B.'s Arm Rotor (SpecialS 0x157; claim sm4sh.robot.arm-rotor, Tier 4: sp_robot_s 395 .. 432): 0x65 hops him forward, his
        // maximum air speed braked by his air friction (1.08 - 0.015 a tick) and his side special row's column 1 (0.5) up under column 5
        // (0.4) of his gravity; 0x64 on the landing keeps the speed, braked by his ground friction (0.675 - 0.06 a tick)
        const Sm4shChar *ch = sm4sh_char(w, e);
        const f32 vx = type == 0x65 ? (f32)e->posture.facing * fp(w, e, SM4SH_FP_AIR_SPEED) : x->en[S4_KE_STOP].speed[0];
        if (type == 0x65) {
            sm4sh_set_situation(w, e, SM_AIR);
            sm4sh_kinetic_air_coast(w, e, vx, fp(w, e, SM4SH_FP_AIR_FRICTION), sm4sh_vl(w, e, ch, 13, 1), sm4sh_vl(w, e, ch, 13, 5));
        } else {
            x->en_on = 1u << S4_KE_DAMAGE | 1u << S4_KE_GROUND_MOVEMENT;
            stop_setup(w, e, vx);
            x->en[S4_KE_STOP].brake[0] = fp(w, e, SM4SH_FP_GROUND_FRICTION);
            sm4sh_energy_enable(e, S4_KE_STOP, true);
        }
    }
    if (sm4sh_msc_s4r_fighter(w, e)) sm4sh_msc_s4r_kinetic_type(w, e, type);   // (Ryu's types: sm4sh_msc_sys_s4r.c)
    if (sm4sh_msc_mii_fighter(w, e)) sm4sh_msc_mii_kinetic_after(w, e, type);   // (a Mii variant's changes to a common type: sm4sh_msc_sys_mii.c)
    if (type == 0x64 && sm4sh_msc_s4r_fighter(w, e)) x->en[S4_KE_MOTION].mul_x = sm4sh_msc_s4r_rise_scale(w, e), x->en[S4_KE_MOTION].mul_y = 0.0F;
    if (type == 0x6A && sm4sh_msc_s4p_fighter(w, e)) sm4sh_msc_s4p_cape_move(w, e, c[0]);
    // Climhazzard's climb (0x154's 0x42) runs its root motion x status float 0x100000D, x and y: the init's 0x7000001 of the special's row, 1 plain
    // and 1.6 in Limit (claim sm4sh.cloud.limit-row). The game's code, no MSC call: meter_cloud_limit_hi 566 moves 0.508 where the motion's own
    // step is 0.317 (1.6 x); the Limit climb rose to y 48 where the game's rises to 77 (the 2026-12-30 playtest's 151457_cloud note 2). Claim
    // sm4sh.cloud.hi-limit-climb
    if (type == 0x42 && x->status == 0x154 && sm4sh_msc_approx(w, e) && !strcmp(sm4sh_char(w, e)->base.name, "cloud")) {
        const f32 k = sm4sh_work_float(w, e, 0x0100000Du);
        if (k > 0.0F && k != 1.0F) x->en[S4_KE_MOTION].mul_x = x->en[S4_KE_MOTION].mul_y = k;
    }
    // Witch Twist's rise (Bayonetta's status first + 0x11, 0x163; kinetic 0x68): her root motion's height x her group 14 row 0 column 5 (1.3) from the ground
    // (the start's flag 0x21000013, script_2426), column 6 (1.4) for the first twist in the air, column 7 (1.25) for the second (count 0x10000087):
    // the game's code, no MSC call (S4P-G4; playtest 2026-12-20 miibrawler-bayonetta: her up special lacked height; sp_bayonetta_hi_ground 388 ..
    // 5.028 / 4.341 / 3.281 = 1.3 x the motion's 3.868 / 3.339 / 2.524, sp_bayonetta_hi_twist3 408: 5.415 = 1.4x, 460: 4.835 = 1.25x;
    // claim sm4sh.bayonetta.twist-rise)
    if (type == 0x68) {
        const Sm4shChar *bc = sm4sh_char(w, e);
        if (bc && bc->msc_first > 0 && (s32)x->status == bc->msc_first + 0x11 && !strcmp(bc->base.name, "bayonetta") && bc->vl[14].per > 7) {
            u32 col = sm4sh_work_flag(w, e, 0x21000013u) ? 5 : sm4sh_work_int(w, e, 0x10000087u) >= 2 ? 7 : 6;
            f32 k = sm4sh_vl(w, e, bc, 14, col);
            if (k > 0.0F) x->en[S4_KE_MOTION].mul_x = 1.0F, x->en[S4_KE_MOTION].mul_y = k;
            // (and the root motion moves her, no gravity and no control, until the fall at the motion's end: the game's energies show
            // only energy 0 through 0x163, its descent the motion's own unscaled -0.09 .. -1.33, twist3 428 .. 440)
            x->en_on &= 1u << S4_KE_DAMAGE | 1u << S4_KE_ENV_WIND | 1u << S4_KE_JOSTLE;
            x->en_on |= 1u << S4_KE_MOTION | 1u << S4_KE_STOP | 1u << S4_KE_GROUND_MOVEMENT;   // (the game's mask 249)
            for (int i = 0; i < S4_KE_COUNT; i++)
                if (!on(x, i) && i != S4_KE_JOSTLE) x->en[i].speed[0] = x->en[i].speed[1] = 0.0F;
        }
    }
    if (type != S4KT_RESET && !kept_stop) {
        sm4sh_energy_enable(e, S4_KE_ENV_WIND, true);
        sm4sh_energy_enable(e, S4_KE_JOSTLE, true);
    }
    // an energy turned off keeps no speed
    for (int i = 0; i < S4_KE_COUNT; i++)
        if (!on(x, i) && i != S4_KE_JOSTLE) x->en[i].speed[0] = x->en[i].speed[1] = 0.0F;
}

// The energies in id order, then the position by their sum and jostle's.
// Diddy's Rocketbarrel flight (0x168, kinetic type 0x32: the game's code; S4P-G1, playtest 2026-12-20: he never left the ground; claim
// sm4sh.diddy.barrel-flight). Its speed is a vector: on its first tick the up special row's column 8 x column 10 (2.2 x 1.12) plus column 9 (0.031)
// a frame of the charge (SpecialHiCharge, 0x166), straight up, shown and moving him from the next tick. Each tick the stick held to a side turns it
// column 7 (5) degrees that way, within column 4 (90) of straight up; past column 5 (30) its sideways part loses the air friction (0.008); his
// gravity (0.105) is taken off it a tick to his fall speed. After 43 ticks the flight ends in 0x16B (sp_diddy_hi_tap 307 .. 349: 2.464 up, falling
// back; sp_diddy_hi_charge 350 .. 392 after 43 frames of charge: 3.797 turned 5 degrees a tick to the side, then flat at -0.105).
static const u32 kBarrelCharge = 0x10FF0168u;   // (the engine's own: the charge's frames, no MSC id)
static void barrel_step(World *w, Entity *e, f32 *vx, f32 *vy, bool grav_on)
{
    Sm4shExt *x = sm4sh_ext(e);
    const f32 sx = x->pad.stick[0], dz = sm4sh_work_float(w, e, 0x08000002u);
    const f32 max = sm4sh_work_float(w, e, 0x08000004u) * (SM4SH_PI / 180.0F), cut = sm4sh_work_float(w, e, 0x08000005u) * (SM4SH_PI / 180.0F);
    if (sx >= dz || sx <= -dz) {   // the turn toward the stick's side, within the limit from straight up
        f32 sn, cs, a = sm4sh_work_float(w, e, 0x08000007u) * (SM4SH_PI / 180.0F) * (sx > 0.0F ? 1.0F : -1.0F);
        sm4sh_sincos(-a, &sn, &cs);
        f32 nx = *vx * cs - *vy * sn, ny = *vx * sn + *vy * cs;
        const f32 th = sm4sh_atan2(nx, ny);   // (from straight up, toward +x)
        if (th > max || th < -max) {
            const f32 sp = sm_sqrtf(nx * nx + ny * ny);
            sm4sh_sincos(th > 0.0F ? max : -max, &sn, &cs);
            nx = sp * sn, ny = sp * cs;
        }
        *vx = nx, *vy = ny;
    }
    const f32 th = sm4sh_atan2(*vx, *vy);
    if ((th > cut || th < -cut) && *vx != 0.0F) {   // (the sideways part's friction past the cut angle)
        const f32 b = fp(w, e, SM4SH_FP_AIR_FRICTION);
        *vx = *vx > b ? *vx - b : *vx < -b ? *vx + b : 0.0F;
    }
    if (grav_on) *vy -= fp(w, e, SM4SH_FP_GRAVITY);
    const f32 fall = fp(w, e, SM4SH_FP_FALL_SPEED);
    if (*vy < -fall) *vy = -fall;
}

static void diddy_barrel(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (x->status == 0x166) {
        sm4sh_work_int_set(w, e, kBarrelCharge, (s32)x->status_frame);   // (its kinetics see frames 1 ..)
        // (in the air the charge falls at half his gravity to half his fall speed from its second frame: its first falls by the start's full
        // gravity, sp_diddy_hi_air_charge 337 -> 338: -0.235, -0.287; the cap -0.875 from 350. Claim sm4sh.diddy.barrel-air-charge)
        Sm4shEnergy *g = &x->en[S4_KE_GRAVITY];
        if (e->situation == SM_AIR && x->kinetic_type == S4KT_UNIQ && x->status_frame >= 1 && on(x, S4_KE_GRAVITY)) {
            g->accel[1] = -fp(w, e, SM4SH_FP_GRAVITY) * DIDDY_BARREL_CHARGE_FALL;
            g->stable[1] = fp(w, e, SM4SH_FP_FALL_SPEED) * DIDDY_BARREL_CHARGE_FALL;
        }
        return;
    }
    // (its end, 0x16B, falls on with the flight's motion and leaves for FallSpecial (0x10) on the tick the motion ends: frame 54, sp_diddy_hi_charge 404)
    if (x->status == 0x16B) {
        const Sm4shMotionDef *m = sm4sh_motion_def(w, e, x->motion);
        if (m && m->clip && x->frame >= m->end) x->next_status = S4ST_FALL_SPECIAL;
        return;
    }
    if (x->status != 0x168 || x->kinetic_type != S4KT_UNIQ || x->status_frame < 1) return;
    Sm4shEnergy *g = &x->en[S4_KE_GRAVITY], *st = &x->en[S4_KE_STOP];
    f32 vx = st->speed[0], vy = g->speed[1];
    if (x->status_frame == 1) {   // (the status's first frame: its kinetics run here from the next tick, so its first step and this one's)
        const s32 n = x->prev_status == 0x166 ? sm4sh_work_int(w, e, kBarrelCharge) : 0;
        vx = 0.0F;
        vy = sm4sh_work_float(w, e, 0x08000008u) * sm4sh_work_float(w, e, 0x0800000Au) + sm4sh_work_float(w, e, 0x08000009u) * (f32)n;
        sm4sh_set_situation(w, e, SM_AIR);
        x->en_on &= 1u << S4_KE_DAMAGE | 1u << S4_KE_ENV_WIND | 1u << S4_KE_JOSTLE;
        x->en_on |= 1u << S4_KE_GRAVITY | 1u << S4_KE_STOP;
        memset(g, 0, sizeof *g), memset(st, 0, sizeof *st);
        g->limit[0] = g->limit[1] = st->limit[0] = st->limit[1] = -1.0F;
        g->lr = st->lr = (f32)e->posture.facing;
        barrel_step(w, e, &vx, &vy, false);
    }
    barrel_step(w, e, &vx, &vy, true);
    st->speed[0] = vx, g->speed[1] = vy;
    if (x->status_frame >= 43) x->next_status = 0x16B;
}

// Shulk's Air Slash rise (0x154, kinetic 0x42): his MSC resets the gravity energy each tick of the rise (to the root motion's y x (float 0x34 - 1),
// 0), so one tick of his gravity acts on every step: the game rises the motion's y less 0.085 a tick (sp_shulk_hi_ground_one 311 .. 324: 6.553 of
// 6.638, 6.119 of 6.204); claim sm4sh.shulk.hi-ground-rise
static bool shulk_rise(World *w, const Entity *e)
{
    const Sm4shChar *ch = sm4sh_char(w, e);
    return sm4sh_cext(e)->kinetic_type == 0x42 && ch && !strcmp(ch->base.name, "shulk");
}

void sm4sh_kinetics_update(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    sm4sh_msc_s4m_roll_spin(w, e);   // (Jigglypuff's Rollout spin, by the speed the tick starts with: sm4sh_msc_sys_s4m.c)
    if (sm4sh_msc_s4s_fighter(w, e)) sm4sh_msc_s4s_kinetics(w, e);   // (Sonic's Spring Jump, sm4sh_msc_sys_s4s.c)
    if (sm4sh_msc_s4r_fighter(w, e)) sm4sh_msc_s4r_kinetics(w, e);   // (Ryu's Shoryuken, sm4sh_msc_sys_s4r.c)
    sm4sh_msc_s4x_kinetics(w, e);   // (Villager's Balloon Trip, sm4sh_msc_sys_s4x.c)
    if (sm4sh_msc_approx(w, e) && !strcmp(sm4sh_char(w, e)->base.name, "diddy")) diddy_barrel(w, e);
    // the rise of a type 0x12 status ends at its frame (Marth's SpecialHi: 28, ground and air): the root motion stops and
    // gravity starts from the last vertical speed with the special's row column 6 (0.06) as its accel; the recorded
    // energy 0 keeps showing the last speed but moves nothing (claim sm4sh.kinetic.rise-end)
    if (x->mw.rise_end && x->frame >= (f32)x->mw.rise_end && on(x, S4_KE_MOTION)) {
        f32 y = x->en[S4_KE_MOTION].speed[1], acc = sm4sh_work_float(w, e, 0x08000006u);
        x->mw.rise_end = 0;
        x->en[S4_KE_MOTION].reset = S4_ENERGY_SHOW;   // (shown, moves nothing)
        gravity_setup(w, e, y);
        if (acc > 0.0F) x->en[S4_KE_GRAVITY].accel[1] = -acc;
        sm4sh_energy_enable(e, S4_KE_GRAVITY, true);
    }
    // a slowed fighter (Witch Time, sm4sh_slow.c): the energies' own changes this tick are scaled by its rate (the motion
    // energy's speed is a whole frame's step already) and they move it by the rate; the push between fighters moves it in full
    const f32 slow = sm4sh_slow_now(e);
    f32 was[S4_KE_COUNT][2];
    if (slow < 1.0F)
        for (int i = 0; i < S4_KE_COUNT; i++) was[i][0] = x->en[i].speed[0], was[i][1] = x->en[i].speed[1];
    if (on(x, S4_KE_MOTION)) motion_update(w, e);
    // Luigi's air Cyclone (his own kinetic type 0x6A, the game's code): while the game script's status flag 0x2100000F is on (frames 9 .. 44) each B
    // press adds the special row's column 3 (0.7) to the gravity energy's speed, within column 4 (1.8), before this tick's gravity; with no press it
    // falls as a jump does (sp_luigi_lw_air; sp_luigi_lw_air_mash 417: -0.6311 -> -0.0061, 437: 1.3689 -> 1.725; claim sm4sh.luigi.cyclone-air-rise)
    // (the game reads the flag before its script's step: the press on the frame-44 tick, where the script turns 0xF off and 0xE on, still counts, 449)
    if (x->kinetic_type == 0x6A && on(x, S4_KE_GRAVITY) && (x->pad.trigger & 0x2u) && sm4sh_msc_approx(w, e) &&
        (sm4sh_sflag(x, 0xF) || (sm4sh_sflag(x, 0xE) && x->prev_frame < 44.0F))) {
        const char *kn = sm4sh_kind_name(sm4sh_char(w, e)->base.kind);
        if (kn && !strcmp(kn, "luigi")) {
            f32 add = sm4sh_work_float(w, e, 0x08000003u), cap = sm4sh_work_float(w, e, 0x08000004u);
            f32 *vy = &x->en[S4_KE_GRAVITY].speed[1];
            *vy += add;
            if (*vy > cap) *vy = cap;
        }
    }
    sm4sh_msc_s4p_tornado_rise(w, e);
    sm4sh_msc_s4m_pound_air(w, e);   // (Jigglypuff's air Pound, sm4sh_msc_sys_s4m.c)
    sm4sh_msc_s4z_tick(w, e);   // (Zelda's Farore's Wind: the start's gravity in the air, the reappearance's air control off; sm4sh_msc_sys_s4z.c)
    // an approximate special whose motion lifts the fighter (an up special's TransN) rises on it alone:
    // gravity holds at rest meanwhile (the game's own kinetic type would turn it off; ours is a guess). Not under kinetic type 0x13 (the motion
    // with the fall): its gravity falls on under the motion's rise, Meta Knight's air Drill Rush end (s4a_mk_rush_up 488 .. 498: -0.063 ..
    // -1.163) and Kirby's Final Cutter rise (0x172, sp_kirby_hi_air 433 ..: -0.064 a tick to his 1.23 from its first frame; claim
    // sm4sh.kirby.cutter-fall)
    // (not the Miis': their statuses' own types run, the gravity on through the rise: the Swordfighter's Stone Scabbard 0x163, kinetic type 0x13,
    // -0.096 a tick to -1.6 from mii_sw_hi 413; claim sm4sh.mii.variant-tables)
    if (on(x, S4_KE_MOTION) && on(x, S4_KE_GRAVITY) && x->en[S4_KE_MOTION].speed[1] > 0.0F &&
        x->en[S4_KE_GRAVITY].speed[1] <= 0.0F && sm4sh_msc_approx(w, e) && x->kinetic_type != 0x13 &&
        !sm4sh_msc_mii_fighter(w, e) && !shulk_rise(w, e))
        x->en[S4_KE_GRAVITY].speed[1] = 0.0F;
    else if (on(x, S4_KE_GRAVITY)) {
        if (x->gravity_early) x->gravity_early = 0;   // (stepped on the aerial attacker's stop's first tick: sm4sh_creep_move)
        else gravity_update(w, e);
    }
    if (on(x, S4_KE_CONTROL)) control_update(w, e);
    sm4sh_msc_s4y_bomb_drop(w, e);   // (Yoshi Bomb's drop, sm4sh_msc_sys_s4y.c)
    if (sm4sh_msc_s4y_roll_status(w, e) == 7 && e->situation == SM_AIR) sm4sh_msc_s4y_roll_air(w, e, false);   // (rolled off the floor's end)
    // Yoshi's Egg Roll on the floor: the stop energy's speed rises by the side special row's column 10 (0.1) a tick from the second frame, to
    // column 12 (3.1); claim sm4sh.yoshi.roll-speed (sp_yoshi_s_roll 410: 1.5, 411: 1.6 .. 427: 3.1)
    if (sm4sh_msc_s4y_roll_status(w, e) == 7 && e->situation == SM_GROUND && x->status_age >= 1 && on(x, S4_KE_STOP)) sm4sh_msc_s4y_roll_ramp(w, e, false), sm4sh_msc_s4y_roll_damage(w, e, x->en[S4_KE_STOP].speed[0]);
    sm4sh_msc_s4y_roll_turn_step(w, e);   // (its turn's brake, sm4sh_msc_sys_s4y.c)
    if (on(x, S4_KE_STOP) && x->stop_early) x->stop_early = 0;   // (stepped on the stop's first tick: sm4sh_creep_move)
    else if (on(x, S4_KE_STOP)) {
        Sm4shEnergy *en = &x->en[S4_KE_STOP];
        en->accel[0] = x->mw.stop_accel;   // (a native's acceleration on this energy acts until the status ends: claim sm4sh.s4m.stop-accel)
        en->accel[1] = 0.0F;
        f32 v0 = en->speed[0];
        process(en);
        if (x->kinetic_type == 0x6B && sm4sh_msc_approx(w, e) && !strcmp(sm4sh_char(w, e)->base.name, "sheik"))
            en->speed[0] *= sm4sh_work_float(w, e, 0x0800000Eu);   // (Bouncing Fish's kick: x 0.9 a tick, claim sm4sh.sheik.fish-leap)
        if (x->mw.stop_accel != 0.0F && v0 != 0.0F && (v0 > 0.0F) != (en->speed[0] > 0.0F)) en->speed[0] = 0.0F;   // (it brakes to 0, not past it)
    }
    if (on(x, S4_KE_DAMAGE)) damage_update(e);
    if (on(x, S4_KE_JOSTLE)) sm4sh_jostle_energy(w, e);
    if (slow < 1.0F)
        for (int i = 0; i < S4_KE_COUNT; i++)
            if (i != S4_KE_MOTION && i != S4_KE_JOSTLE) {
                x->en[i].speed[0] = was[i][0] + (x->en[i].speed[0] - was[i][0]) * slow;
                x->en[i].speed[1] = was[i][1] + (x->en[i].speed[1] - was[i][1]) * slow;
            }
    f32 s[2];
    sm4sh_sum_speed(e, s);
    if (slow < 1.0F) s[0] *= slow, s[1] *= slow;
    // a ledge placement whose motion's TransN doesn't move (CliffWait) shows the speed but stays put
    if (on(x, S4_KE_MOTION) && x->en[S4_KE_MOTION].reset == MOT_CLIFF) {
        const Sm4shMotionDef *m = sm4sh_motion_def(w, e, x->motion);
        if (!(m && m->clip && m->root_moves)) s[0] -= x->en[S4_KE_MOTION].speed[0], s[1] -= x->en[S4_KE_MOTION].speed[1];
    }
    f32 jx = on(x, S4_KE_JOSTLE) ? x->en[S4_KE_JOSTLE].speed[0] : 0.0F;
    e->posture.pos.x += s[0] + jx;
    if (x->resumed) {
        x->resumed = 0;
        e->posture.pos.x -= x->creep_moved;
        e->posture.pos.y -= x->creep_moved_y;
        // (the tick's collision sweeps from the place the stop began too: an air creep that took the fighter just under the floor
        // (Sonic's down air hitting at the floor's height, its -4 a frame crept 1/32 a tick) would sweep from below it and fall through)
        e->posture.pos_prev.x -= x->creep_moved;
        e->posture.pos_prev.y -= x->creep_moved_y;
        x->creep_moved = x->creep_moved_y = 0.0F;
    }
    e->posture.pos.y += s[1];
    // the floor's own move (the ground movement energy: a moving part's, a runtime piece's, sm_piece.h); a static
    // floor adds nothing (and nothing is added)
    Vec2 fs;
    if (e->situation == SM_GROUND && e->coll.floor_line >= 0 &&
        env_floor_carry(w, e->coll.floor_line, (Vec2){ e->posture.pos.x, e->posture.pos.y }, &fs) &&
        (fs.x != 0.0F || fs.y != 0.0F)) {
        e->posture.pos.x += fs.x;
        e->posture.pos.y += fs.y;
    }
    for (int i = 0; i < S4_KE_COUNT; i++) e->kin.ch[kChannel[i]] = v3(x->en[i].speed[0], x->en[i].speed[1], 0.0F);
    e->kin.enabled = x->en_on;
}
