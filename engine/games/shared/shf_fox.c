// shf_fox.c — Fox's blaster and reflector, once for Smash 4 and Ultimate (shf_fox.h).
//
// Transcribed from Smash 4's MSC (msc script_N: fighter/fox/script/msc/fox.mscsb, 1.1.7; `smdev script
// sm4sh fox --msc N`) with Ultimate's lua functions (lua2cpp_fox.nro 13.0.2 offsets; probes/switch/
// lua_status.py) beside each: they make the same module calls in the same order. Where the games differ the
// difference is ShfFoxDef data or an op (shf.h), and the comment says so.
#include "shf_fox.h"

#define OP (c->op)
#define DEF ((const ShfFoxDef *)c->def)

s32 shf_fox_role(const ShfFoxDef *d, s32 status)
{
    for (s32 r = 0; r < SHF_FOX_NSTATUS; r++)
        if (d->status[r] == status) return r;
    return -1;
}

static bool ground(ShfCtx *c) { return OP->situation(c) == SHF_SIT_GROUND; }

// --- the blaster (SPECIAL_N) -------------------------------------------------------------------------------

// ref: msc script_2330 / 2331, 2335..2338 (the step's motion, ground / air); Ultimate +0x1DF00 / +0x1E1F0 and
// the main loop's own: CONTINUE set (a situation change) carries the frame and rate over, else from 0.
static void bl_motion(ShfCtx *c, s32 step, bool air)
{
    const ShfFoxDef *d = DEF;
    u64 m = d->motion[SHF_FOX_M_N_START + step][air][0];
    if (OP->flag(c, d->bl_continue)) {
        OP->change_motion(c, m, SHF_MOTION_INHERIT_KEEP_RATE);
    } else {
        OP->change_motion(c, m, SHF_MOTION_NEW);
        OP->flag_set(c, d->bl_continue, true);
    }
}

// ref: msc script_2334; Ultimate +0x1FE40: the end motion over -> Wait / Fall; in the air with FALL on -> Fall.
static bool bl_end_check(ShfCtx *c)
{
    const ShfFoxDef *d = DEF;
    bool end = OP->motion_end(c);
    s32 sit = OP->situation(c);
    if (end && sit == SHF_SIT_GROUND) { OP->change_status(c, d->st_wait, false); return true; }
    if (end && sit == SHF_SIT_AIR) { OP->change_status(c, d->st_fall, false); return true; }
    if (OP->term(c, d->term_fall) && sit == SHF_SIT_AIR) { OP->change_status(c, d->st_fall, false); return true; }
    return false;
}

// ref: msc script_2332 (G16, the substatus); Ultimate +0x1E7A0 / +0x1E650: inside the loop motion's LOOP_ACCEPT
// window (its game script sets it) a new press of the special books another shot.
static void bl_substatus(ShfCtx *c)
{
    const ShfFoxDef *d = DEF;
    if (OP->flag(c, d->bl_loop_accept) && OP->pad(c, SHF_PAD_SPECIAL_TRIGGER)) OP->flag_set(c, d->bl_loop, true);
}

// ref: msc script_2329; Ultimate +0x15000 (Fox's branch): STEP START and its motion; the substatus once unless
// stopped, registered; the loop.
static void bl_main(ShfCtx *c)
{
    const ShfFoxDef *d = DEF;
    OP->flag_set(c, d->bl_continue, false);
    OP->int_set(c, d->bl_step, SHF_FOX_STEP_START);
    OP->int_set(c, d->bl_step_prev, -1);
    bl_motion(c, SHF_FOX_STEP_START, !ground(c));
    if (!OP->is_stop(c)) bl_substatus(c);
    OP->set_substatus(c, SHF_FOX_N);
    OP->main_shift(c, SHF_FOX_N);
}

// ref: msc script_2333; Ultimate +0x1E7B0 (the main loop)
static void bl_loop(ShfCtx *c)
{
    const ShfFoxDef *d = DEF;
    if (OP->cancel_groups(c)) return;
    bool changing = OP->is_changing(c);
    s32 step = OP->int_get(c, d->bl_step);
    bool end = OP->motion_end(c);
    bool gr = ground(c);
    bool redo = false;
    if (!changing) {
        // the situation changed since last frame (on the ground: was in the air; in the air: was on the ground)
        s32 prev = OP->prev_situation(c);
        bool moved = gr ? prev == SHF_SIT_AIR : prev == SHF_SIT_GROUND;
        if (step == SHF_FOX_STEP_START || step == SHF_FOX_STEP_SHOT) {
            if (end) {
                redo = true;
                OP->flag_set(c, d->bl_continue, false);
            } else if (moved) {
                redo = true;
            }
        } else if (step == SHF_FOX_STEP_END) {
            if (bl_end_check(c)) return;
            if (moved) redo = true;
        }
    }
    if (!redo) return;
    if (step == SHF_FOX_STEP_SHOT) {
        if (end) {
            // another shot booked: the loop motion again (from 0: CONTINUE was cleared); else the end. (Both games
            // log the shot here: Smash 4 an effect and a sound, Ultimate notify_event_msc_cmd; nothing in the sim.)
            if (!OP->flag(c, d->bl_loop)) OP->int_set(c, d->bl_step, SHF_FOX_STEP_END);
            OP->flag_set(c, d->bl_loop, false);
            OP->clear_command(c);
        }
    } else if (end) {
        OP->int_set(c, d->bl_step, OP->int_get(c, d->bl_step) + 1);
    }
    step = OP->int_get(c, d->bl_step);
    if (gr) {
        OP->correct(c, SHF_CORRECT_CLIFF_STOP);
        OP->change_kinetic(c, d->kinetic_ground_stop);
        OP->term_set(c, d->term_fall, true);
    } else {
        OP->correct(c, SHF_CORRECT_AIR);
        OP->change_kinetic(c, d->kinetic_air_stop);
        OP->term_set(c, d->term_fall, false);
    }
    bl_motion(c, step, !gr);
}

// --- the reflector (SPECIAL_LW, _LOOP, _HIT, _END) -------------------------------------------------------------

// ref: msc script_2342 / 2347 / 2352 / 2357; Ultimate +0x20170 / +0x19C00 / +0x19060 / +0x18450: the motion by
// facing (Fox's reflector motions come in a left-facing form) and situation, the ground correction (the hit
// runs off edges, the rest stop), the kinetic type, the end's terms; the frame carried over on a situation
// change (CONTINUE).
static void rf_setup(ShfCtx *c, s32 role)
{
    const ShfFoxDef *d = DEF;
    bool left = OP->lr(c) == -1.0F;
    bool gr = ground(c);
    u64 m = d->motion[SHF_FOX_M_LW_START + (role - SHF_FOX_LW)][!gr][left];
    if (gr) {
        OP->correct(c, role == SHF_FOX_LW_HIT ? SHF_CORRECT_GROUND : SHF_CORRECT_CLIFF_STOP_ATTACK);
        OP->change_kinetic(c, d->kinetic_ground_stop);
        if (role == SHF_FOX_LW_END) {
            OP->term_set(c, d->term_rf_wait, true);
            OP->term_set(c, d->term_rf_fall, false);
        }
    } else {
        OP->correct(c, SHF_CORRECT_AIR);
        OP->change_kinetic(c, d->kinetic_air_stop);
        if (role == SHF_FOX_LW_END) {
            OP->term_set(c, d->term_rf_wait, false);
            OP->term_set(c, d->term_rf_fall, true);
        }
    }
    if (OP->flag(c, d->rf_continue)) {
        OP->change_motion(c, m, SHF_MOTION_INHERIT);
    } else {
        OP->change_motion(c, m, SHF_MOTION_NEW);
        OP->flag_set(c, d->rf_continue, true);
    }
}

// The loops' common tail (msc script_2343 / 2348 / 2353 / 2358): a landing or a fall mid-status (the
// situation changed since last frame, outside the status's first main) sets the status up again in the
// new situation, from the same frame.
static void rf_resituate(ShfCtx *c, s32 role)
{
    if (OP->is_changing(c)) return;
    s32 prev = OP->prev_situation(c), sit = OP->situation(c);
    bool moved = prev == SHF_SIT_GROUND ? sit == SHF_SIT_AIR : sit == SHF_SIT_GROUND;
    if (moved) rf_setup(c, role);
}

// ref: msc script_2360 (init, every reflector status); Ultimate +0x11780: entering SPECIAL_LW, the stop energy
// takes the carried x speed times reflector_air_start_x_mul, the control and motion energies go; LOOP and HIT
// turn the reflector on.
static void rf_init(ShfCtx *c, s32 role)
{
    const ShfFoxDef *d = DEF;
    if (role == SHF_FOX_LW) {
        f32 sx = OP->sum_speed_x(c);
        OP->energy_speed(c, SHF_KE_STOP, sx * OP->param(c, &d->air_start_x_mul), 0.0F);
        OP->energy_enable(c, SHF_KE_STOP, true);
        OP->energy_clear_unable(c, SHF_KE_CONTROL);
        OP->energy_clear_unable(c, SHF_KE_MOTION);
    } else if (role == SHF_FOX_LW_LOOP || role == SHF_FOX_LW_HIT) {
        OP->reflector_on(c);
    }
}

// ref: msc script_2361 (exec, every reflector status); Ultimate +0xA3B0.
static void rf_exec(ShfCtx *c, s32 role)
{
    const ShfFoxDef *d = DEF;
    // the loop turns round when the stick is held back past turn_stick_x: the other facing's loop motion
    // from this frame, then the facing
    if (role == SHF_FOX_LW_LOOP) {
        f32 lr = OP->lr(c);
        if (OP->stick_x(c) * lr <= OP->param(c, &d->turn_stick_x)) {
            bool to_left = lr == 1.0F;
            OP->change_motion(c, d->motion[SHF_FOX_M_LW_LOOP][!ground(c)][to_left], SHF_MOTION_TURN);
            OP->set_lr(c, to_left ? -1.0F : 1.0F);
        }
    }
    // in the air: gravity held at 0 for reflector_air_stop_y_frame frames, then reflector_air_accel_y (Ultimate:
    // the fighter's own air_accel_y after a reflector that ended in the air, rf_landing)
    if (OP->situation(c) == SHF_SIT_AIR && (s32)OP->param(c, &d->air_stop_y_frame) != 0) {
        s32 n = OP->int_get(c, d->rf_stop_y_frame) - 1;
        OP->energy_enable(c, SHF_KE_GRAVITY, true);
        if (n > 0) {
            OP->energy_speed(c, SHF_KE_GRAVITY, 0.0F, 0.0F);
            OP->energy_accel(c, SHF_KE_GRAVITY, 0.0F, 0.0F);
        } else {
            f32 a = OP->flag(c, d->rf_landing) ? OP->param(c, &d->fighter_air_accel_y) : OP->param(c, &d->air_accel_y);
            OP->energy_accel(c, SHF_KE_GRAVITY, 0.0F, -a);
        }
        OP->int_set(c, d->rf_stop_y_frame, n);
    }
}

// ref: msc script_2341 / 2346 / 2351 / 2356; Ultimate +0x14C60 / +0x16FB0 / +0x17020 / +0x17140
static void rf_main(ShfCtx *c, s32 role)
{
    const ShfFoxDef *d = DEF;
    switch (role) {
    case SHF_FOX_LW:
        // the air's stop-y frames; Ultimate: none after a reflector that ended in the air, and gravity at once
        if (!OP->flag(c, d->rf_landing)) {
            OP->int_set(c, d->rf_stop_y_frame, (s32)OP->param(c, &d->air_stop_y_frame));
        } else {
            OP->int_set(c, d->rf_stop_y_frame, 0);
            if (OP->situation(c) == SHF_SIT_AIR) {
                OP->energy_enable(c, SHF_KE_GRAVITY, true);
                OP->energy_accel(c, SHF_KE_GRAVITY, 0.0F, -OP->param(c, &d->fighter_air_accel_y));
            }
        }
        rf_setup(c, role);
        break;
    case SHF_FOX_LW_HIT:
        // the flicks reset, HIT_TO_RESTART on (the loop then ends as soon as the button is up); the jump cancel
        OP->reset_flick(c);
        OP->flag_set(c, d->rf_hit_to_restart, true);
        rf_setup(c, role);
        OP->jump_cancel_on(c);
        break;
    default:
        rf_setup(c, role);
        break;
    }
    OP->main_shift(c, role);
}

// ref: msc script_2343 / 2348 / 2353 / 2358; Ultimate +0x20720 / +0x1A1B0 / +0x19610 / +0x18AE0
static void rf_loop(ShfCtx *c, s32 role)
{
    const ShfFoxDef *d = DEF;
    switch (role) {
    case SHF_FOX_LW:
        if (OP->motion_end(c)) { OP->change_status(c, d->status[SHF_FOX_LW_LOOP], false); return; }
        break;
    case SHF_FOX_LW_LOOP:
        // held for reflector_init_keep_frame, or after a reflect: B let go ends it
        if ((OP->status_frame(c) >= OP->param(c, &d->init_keep_frame) || OP->flag(c, d->rf_hit_to_restart)) &&
            OP->pad(c, SHF_PAD_SPECIAL_OFF)) {
            OP->change_status(c, d->status[SHF_FOX_LW_END], true);
            return;
        }
        // the reflector's attack once its motion reaches reflector_attack_frame (Smash 4: the SpecialLwAttack
        // script, frame 2; Ultimate: an event, frame 0), then its attacks cleared each frame
        if (!OP->flag(c, d->rf_set_attack)) {
            if (OP->motion_frame(c) >= OP->param(c, &d->attack_frame)) {
                OP->reflector_attack(c);
                OP->flag_set(c, d->rf_set_attack, true);
            }
        } else {
            OP->attack_clear(c);
        }
        break;
    case SHF_FOX_LW_HIT:
        if (OP->motion_end(c)) { OP->change_status(c, d->status[SHF_FOX_LW_LOOP], false); return; }
        // the escapes and the jump out of a reflect, on the ground
        if (ground(c)) {
            if (OP->pad(c, SHF_PAD_STICK_ESCAPE)) { OP->change_status(c, d->st_escape, true); return; }
            if (OP->pad(c, SHF_PAD_STICK_ESCAPE_F)) { OP->change_status(c, d->st_escape_f, true); return; }
            if (OP->pad(c, SHF_PAD_STICK_ESCAPE_B)) { OP->change_status(c, d->st_escape_b, true); return; }
        }
        if (OP->jump_check(c)) return;
        break;
    case SHF_FOX_LW_END:
        // (Ultimate's end checks its cancel window; Smash 4's has none: rf_end_cancel)
        if (d->rf_end_cancel && OP->cancel_groups(c)) return;
        if (OP->term(c, d->term_rf_wait) && OP->motion_end(c)) { OP->change_status(c, d->st_wait, false); return; }
        if (OP->term(c, d->term_rf_fall) && OP->motion_end(c)) { OP->change_status(c, d->st_fall, false); return; }
        break;
    default:
        return;
    }
    rf_resituate(c, role);
}

// --- the status functions ------------------------------------------------------------------------------------

// ref: msc script_2328 (script_71, the common B-reverse) / 2340 / 2345 / 2350 / 2355; Ultimate +0x240F0
// (sub_status_pre_SpecialNCommon) / +0x23D10 / +0x25930 / +0x25D20 / +0x26110
void shf_fox_pre(ShfCtx *c, s32 role)
{
    if (role == SHF_FOX_N) OP->special_n_pre(c);
    OP->init_settings(c, DEF->status[role]);
}

void shf_fox_init(ShfCtx *c, s32 role)
{
    if (role >= SHF_FOX_LW) rf_init(c, role);
}

void shf_fox_exec(ShfCtx *c, s32 role)
{
    if (role >= SHF_FOX_LW) rf_exec(c, role);
}

void shf_fox_main(ShfCtx *c, s32 role)
{
    if (role == SHF_FOX_N) bl_main(c);
    else if (role >= SHF_FOX_LW) rf_main(c, role);
}

void shf_fox_loop(ShfCtx *c, s32 role)
{
    if (role == SHF_FOX_N) bl_loop(c);
    else if (role >= SHF_FOX_LW) rf_loop(c, role);
}

void shf_fox_substatus(ShfCtx *c, s32 role)
{
    if (role == SHF_FOX_N) bl_substatus(c);
}

// ref: msc script_2339 (the blaster's end: its gun goes) / 2344 / 2349 / 2354 / 2359 (empty); Ultimate +0x13A30 /
// +0x13A20 / +0x13BC0 / +0x13BD0 / +0x13BE0 (the end's: rf_landing = ended in the air)
void shf_fox_end(ShfCtx *c, s32 role)
{
    const ShfFoxDef *d = DEF;
    if (role == SHF_FOX_N) OP->article_remove(c, d->article_blaster);
    else if (role == SHF_FOX_LW_END) OP->flag_set(c, d->rf_landing, OP->situation(c) == SHF_SIT_AIR);
}

static s32 role_of(const void *def, s32 status) { return shf_fox_role((const ShfFoxDef *)def, status); }

const ShfFighter kShfFox = {
    "fox", role_of, shf_fox_pre, shf_fox_init, shf_fox_exec, shf_fox_main, shf_fox_loop, shf_fox_substatus, shf_fox_end,
};
