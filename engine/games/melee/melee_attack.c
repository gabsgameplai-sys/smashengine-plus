// melee_attack.c — Melee's common attack states: jabs, tilts, smashes (with the smash charge),
// the dash attack, aerials and their landing lag with the L-cancel (ref: melee src/melee/ft/kinds/
// ftCommon/ftCo_Attack1.c, ftCo_AttackS3.c, ftCo_AttackHi3.c, ftCo_AttackLw3.c, ftCo_AttackS4.c,
// ftCo_AttackHi4.c, ftCo_AttackLw4.c, ftCo_Attack100.c, ftCo_AttackDash.c, ftCo_AttackAir.c, ftCo_LandingAir.c,
// ft/ft_0DF0.c, ft/ft_0DF1.c). Character-specific versions (Ness's yo-yos, Peach's golf club,
// Game & Watch, Link's aerials) are later work: they warn once.
#include <stdio.h>

#include "sm_param.h"
#include "melee_effect.h"
#include "melee_env.h"
#include "melee_game.h"
#include "melee_item.h"
#include "melee_kirby.h"
#include "melee_math.h"
#include "melee_sound.h"
#include "melee_specials.h"

#define H(e) (&melee_ext(e)->h)
#define X(e) melee_ext(e)
#define IN(e) (&melee_ext((Entity *)(e))->in)
#define LSX(e) (IN(e)->lstick[0][0])
#define LSY(e) (IN(e)->lstick[0][1])
#define CSX(e) (IN(e)->cstick[0][0])
#define CSY(e) (IN(e)->cstick[0][1])
#define FACING(e) ((f32)(e)->posture.facing)
#define PAD_A (1u << 8)
#define PAD_LR (1u << 31)
#define GRV(e) ((e)->kin.ch[KIN_SELF_GROUND].x)

enum { MV_ATTACK1_X0 = 0x0, MV_ATTACKDASH_X0 = 0x0 };

static void warn_kind(World *w, Entity *e, u32 what)
{
    if (sim_warn_once(w, MELEE_WARN_FEATURE | 0x300 | what))
        fprintf(stderr, "melee: %s's own attack %u not implemented; the common one stands in\n", melee_char(w, e)->base.name,
                what);
}

// The fighter's animation `anim_id` exists (ftData_80085FD4(fp, id)->x8 != 0).
static bool has_anim(const World *w, const Entity *e, s32 anim_id) { return melee_action_length(w, melee_char(w, e), anim_id) > 0.0F; }

// ref: ftcommon.c:ftCo_GetLStickAngle / ftCo_GetCStickAngle
static f32 lstick_angle(const Entity *e) { return melee_atan2f(LSY(e), sm_absf(LSX(e))); }
static f32 cstick_angle(const Entity *e) { return melee_atan2f(CSY(e), sm_absf(CSX(e))); }

// ref: ft_0DF1.c: the C-stick's smash flicks
static bool cstick_s4(const World *w, const Entity *e)
{
    const MeleeInput *in = &melee_cext(e)->in;
    return sm_absf(in->cstick[1][0]) < CD(w, dash_smash_stick_threshold) &&
           sm_absf(in->cstick[0][0]) >= CD(w, dash_smash_stick_threshold);
}
static bool cstick_hi4(const World *w, const Entity *e)
{
    const MeleeInput *in = &melee_cext(e)->in;
    return in->cstick[1][1] < CD(w, xCC) && in->cstick[0][1] >= CD(w, xCC);
}
static bool cstick_lw4(const World *w, const Entity *e)
{
    const MeleeInput *in = &melee_cext(e)->in;
    return in->cstick[1][1] > CD(w, xD4) && in->cstick[0][1] <= CD(w, xD4);
}
// ref: ftCo_800DF478 (any C-stick flick: aerials)
static bool cstick_any(const World *w, const Entity *e)
{
    const MeleeInput *in = &melee_cext(e)->in;
    return (sm_absf(in->cstick[1][0]) < CD(w, xDC) && sm_absf(in->cstick[0][0]) >= CD(w, xDC)) ||
           (sm_absf(in->cstick[1][1]) < CD(w, xE0) && sm_absf(in->cstick[0][1]) >= CD(w, xE0));
}

static void enter_attack(World *w, Entity *e, s32 msid)
{
    X(e)->allow_interrupt = 0;
    melee_change_motion(w, e, msid, MF_NONE, 0.0F, 1.0F, 0.0F);
    melee_anim_step(w, e);
}

// --- jabs (ref: ftCo_Attack1.c) ------------------------------------------------------------------

static void attack11_enter(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    s32 k = melee_char(w, e)->base.kind;
    if (melee_pickup_try(w, e)) return;   // ftpickupitem_80094790: an item in reach is caught instead
    if (k == 24) warn_kind(w, e, MS_ATTACK11);   // Game & Watch
    X(e)->allow_interrupt = 0;
    h->jab_combo = 0;
    melee_change_motion(w, e, MS_ATTACK11, MF_NONE, 0.0F, 1.0F, 0.0F);
    melee_anim_step(w, e);
    h->jab_window = (f32)ATTR(w, e, jab_2_input_window);
    h->unk_msid = MS_ATTACK11;
    h->jab_rapid = 0;
    MV_I(e, MV_ATTACK1_X0) = 0;
    h->rapid_count = 0;
}

static void attack12_enter(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    s32 k = melee_char(w, e)->base.kind;
    if (k == 12 || k == 23) {   // Pikachu, Pichu: the first jab again
        attack11_enter(w, e);
        return;
    }
    if (melee_pickup_try(w, e)) return;   // doAttack12Normal
    X(e)->allow_interrupt = 0;
    h->jab_combo = 0;
    melee_change_motion(w, e, MS_ATTACK12, MF_NONE, 0.0F, 1.0F, 0.0F);
    h->jab_window = (f32)ATTR(w, e, jab_3_input_window);
    h->unk_msid = MS_ATTACK12;
    MV_I(e, MV_ATTACK1_X0) = 0;
}

static void attack13_enter(World *w, Entity *e)
{
    if (melee_char(w, e)->base.kind == 18) {   // Marth: the first jab again
        attack11_enter(w, e);
        return;
    }
    if (melee_pickup_try(w, e)) return;   // doAttack13
    X(e)->allow_interrupt = 0;
    H(e)->jab_combo = 0;
    melee_change_motion(w, e, MS_ATTACK13, MF_NONE, 0.0F, 1.0F, 0.0F);
}

bool melee_gate_attack1(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    if (IN(e)->pressed & PAD_A) {
        if (melee_held_attack_gate(w, e, MELEE_HG_ATTACK1, 0.0F, false)) return true;   // a held item (melee_helditem.c)
        if (h->jab_window > 0.0F && h->jab_combo) {
            switch (h->unk_msid) {
            case MS_ATTACK11: attack12_enter(w, e); return true;
            case MS_ATTACK12: attack13_enter(w, e); return true;
            default: break;
            }
        } else {
            attack11_enter(w, e);
            return true;
        }
    }
    if (h->jab_window > 0.0F) h->jab_window -= 1.0F;
    return false;
}

// ref: ftCo_Attack1.c checkAttack12 / checkAttack13
static bool jab_next(World *w, Entity *e, bool third)
{
    MeleeHit *h = H(e);
    if (h->jab_window > 0.0F) {
        h->jab_window -= 1.0F;
        if (IN(e)->pressed & PAD_A) MV_I(e, MV_ATTACK1_X0) = 1;
    }
    if (MV_I(e, MV_ATTACK1_X0) && h->jab_combo) {
        if (third) attack13_enter(w, e);
        else attack12_enter(w, e);
        return true;
    }
    return false;
}

static void anim_end_wait(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) melee_wait_enter(w, e, 0.0F);
}

// --- the rapid jab (ref: ftCo_Attack100.c) --------------------------------------------------------

enum { MV_ATTACK100_ENDING = 0x0, MV_ATTACK100_MASHED = 0x4 };   // mv.co.attack100.x0 / x4

// ref: ftCo_Attack100.c:ftCo_800D6B00 (fn_800D6B8C: Attack100Start)
static void attack100_enter(World *w, Entity *e)
{
    if (melee_pickup_try(w, e)) return;   // ftCo_800D6B00
    if (melee_char(w, e)->base.kind == 24) warn_kind(w, e, MS_ATTACK100START);   // Game & Watch's own
    H(e)->throw_flags = 0;
    melee_change_motion(w, e, MS_ATTACK100START, MF_NONE, 0.0F, 1.0F, 0.0F);
    melee_anim_step(w, e);
    MV_I(e, MV_ATTACK100_ENDING) = 0;
    MV_I(e, MV_ATTACK100_MASHED) = 0;
}

// ref: ftCo_Attack100.c:ftCo_Attack_800D6A50 — every A press and every A release since jab 1 counts;
// once the count reaches the fighter's rapid_jab_window and the jab's script allowed it (x2218_b2,
// script op 0x1E), the rapid jab starts.
static bool gate_attack100(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    if ((IN(e)->pressed & PAD_A) || (IN(e)->released & PAD_A)) h->rapid_count++;
    if (h->rapid_count >= ATTR(w, e, rapid_jab_window) && h->jab_rapid) {
        attack100_enter(w, e);
        return true;
    }
    return false;
}

// ref: ftCo_Attack100Start_Anim
static void attack100start_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) melee_change_motion(w, e, MS_ATTACK100LOOP, MF_NONE, 0.0F, 1.0F, 0.0F);
}

// ref: ftCo_Attack100Loop_Anim — each pass of the looping animation is a new attack instance and may
// end the jab; at each check the script raises (throw_flags_b3) it ends unless A was pressed or
// released since the last one.
static void attack100loop_anim(World *w, Entity *e)
{
    MeleeExt *x = X(e);
    MeleeHit *h = H(e);
    if (x->anim_frame >= 0.0F && x->anim_frame < x->anim_rate) {
        MV_I(e, MV_ATTACK100_ENDING) = 1;
        melee_new_attack_instance(w, e);   // ft_800892A0 (ft_80089824 is the stats')
    }
    if (h->throw_flags & (1 << 3)) {
        h->throw_flags &= ~(1 << 3);
        if (MV_I(e, MV_ATTACK100_ENDING) && !MV_I(e, MV_ATTACK100_MASHED))
            melee_change_motion(w, e, MS_ATTACK100END, MF_NONE, 0.0F, 1.0F, 0.0F);
        else if (!melee_pickup_try(w, e))   // (ftCo_Attack100Loop_Anim: a caught item ends the rapid jab)
            MV_I(e, MV_ATTACK100_MASHED) = 0;
    }
}

// ref: ftCo_Attack100Loop_IASA
static void attack100loop_interrupt(World *w, Entity *e)
{
    (void)w;
    if ((IN(e)->pressed & PAD_A) || (IN(e)->released & PAD_A)) MV_I(e, MV_ATTACK100_MASHED) = 1;
}

static void attack1x_interrupt(World *w, Entity *e, bool third)
{
    bool ia = X(e)->allow_interrupt != 0;
    if (ia && (melee_gate_attack_s4(w, e) || melee_gate_attack_hi4(w, e) || melee_gate_attack_lw4(w, e) ||
               melee_gate_attack_s3(w, e) || melee_gate_attack_hi3(w, e) || melee_gate_attack_lw3(w, e)))
        return;
    if (gate_attack100(w, e)) return;
    if (jab_next(w, e, third)) return;
    if (ia) melee_wait_interrupt_moves(w, e);
}

static void attack11_interrupt(World *w, Entity *e) { attack1x_interrupt(w, e, false); }
static void attack12_interrupt(World *w, Entity *e) { attack1x_interrupt(w, e, true); }

// ref: ftCo_Attack13_IASA
static void attack13_interrupt(World *w, Entity *e)
{
    if (!gate_attack100(w, e) && X(e)->allow_interrupt) melee_wait_interrupt(w, e);
}

// ref: ft_084E.c:ft_80084FA8 (root motion or friction; Attack11_Phys)
static void phys_root_or_friction(World *w, Entity *e)
{
    MeleeExt *x = X(e);
    f32 friction = ATTR(w, e, ground_friction);
    if (sm_absf(GRV(e)) > ATTR(w, e, walk_max_vel)) friction *= CD(w, friction_when_above_walk_speed);
    if (x->anim_flags & (1u << 31)) e->kin.ch[KIN_GAME2].x = x->transn_off.z * FACING(e) - GRV(e);
    else melee_gr_deaccel(e, friction);
    melee_self_from_ground(w, e);
}

// ref: ft_081B.c:ft_80084104 (stop at edges; fall if the floor goes)
static void coll_stop(World *w, Entity *e)
{
    if (!melee_env_ground(w, e, MELEE_GROUND_STOP, 5)) melee_fall_enter(w, e);
}

// --- tilts (ref: ftCo_AttackS3.c, ftCo_AttackHi3.c, ftCo_AttackLw3.c) ----------------------------

bool melee_gate_attack_s3(World *w, Entity *e)
{
    if (!(IN(e)->pressed & PAD_A) || LSX(e) * FACING(e) < CD(w, x98)) return false;
    f32 a = lstick_angle(e);
    if (!(sm_absf(a) < CD(w, x20_radians))) return false;
    if (melee_held_attack_gate(w, e, MELEE_HG_S3, 0.0F, false)) return true;
    if (melee_pickup_try(w, e)) return true;   // decideAngle: ftpickupitem_80094790
    s32 msid;
    // (the state ids index the animation table: each asks whether the angled tilt's own animation exists,
    // as for the forward smash below)
    if (a > CD(w, x9C_radians) && has_anim(w, e, MS_ATTACKS3S)) msid = MS_ATTACKS3HI;
    else if (a > CD(w, xA0_radians) && has_anim(w, e, MS_ATTACKS3LWS)) msid = MS_ATTACKS3HIS;
    else if (a < CD(w, xA8_radians) && has_anim(w, e, MS_ATTACKLW3)) msid = MS_ATTACKS3LW;
    else if (a < CD(w, xA4_radians) && has_anim(w, e, MS_ATTACKHI3)) msid = MS_ATTACKS3LWS;
    else msid = MS_ATTACKS3S;
    enter_attack(w, e, msid);
    return true;
}

bool melee_gate_attack_hi3(World *w, Entity *e)
{
    if (!(IN(e)->pressed & PAD_A)) return false;
    if (!(LSY(e) >= CD(w, attackhi3_stick_threshold_y) && lstick_angle(e) > CD(w, x20_radians))) return false;
    if (melee_held_attack_gate(w, e, MELEE_HG_HI3, 0.0F, false)) return true;
    enter_attack(w, e, MS_ATTACKHI3);
    return true;
}

bool melee_gate_attack_lw3(World *w, Entity *e)
{
    if (!(IN(e)->pressed & PAD_A)) return false;
    if (!(LSY(e) <= CD(w, xB0) && lstick_angle(e) < -CD(w, x20_radians))) return false;
    if (melee_held_attack_gate(w, e, MELEE_HG_LW3, 0.0F, false)) return true;
    if (melee_pickup_try(w, e)) return true;   // doEnter: ftpickupitem_80094790
    if (melee_char(w, e)->base.kind == 24) warn_kind(w, e, MS_ATTACKLW3);
    CMD_VAR(e, 0) = 0;
    X(e)->allow_interrupt = 0;
    MV_I(e, 0) = 0;
    X(e)->h.cb_x21ec = MCB_ATTACKLW3_CALL;   // fp->x21EC = callUnk
    melee_change_motion(w, e, MS_ATTACKLW3, MF_NONE, 0.0F, 1.0F, 0.0F);
    melee_anim_step(w, e);
    return true;
}

// ref: ftCo_AttackLw3.c: a second press repeats the tilt once the script allows it
static void attacklw3_anim(World *w, Entity *e)
{
    if (CMD_VAR(e, 0) && MV_I(e, 0)) {
        CMD_VAR(e, 0) = 0;
        X(e)->allow_interrupt = 0;
        MV_I(e, 0) = 0;
        X(e)->h.cb_x21ec = MCB_ATTACKLW3_CALL;
        melee_change_motion(w, e, MS_ATTACKLW3, MF_NONE, 0.0F, 1.0F, 0.0F);
        melee_anim_step(w, e);
        return;
    }
    if (!melee_anim_remaining(e)) melee_squatwait_from_attack(w, e);   // ftCo_800D638C
}

static void attacklw3_interrupt(World *w, Entity *e)
{
    bool ia = X(e)->allow_interrupt != 0;
    if (ia && (melee_gate_attack_s4(w, e) || melee_gate_attack_hi4(w, e) || melee_gate_attack_lw4(w, e) ||
               melee_gate_attack_s3(w, e) || melee_gate_attack_hi3(w, e)))
        return;
    if (IN(e)->pressed & PAD_A) {   // checkPadA
        if (CMD_VAR(e, 0)) {
            CMD_VAR(e, 0) = 0;
            X(e)->allow_interrupt = 0;
            MV_I(e, 0) = 0;
            X(e)->h.cb_x21ec = MCB_ATTACKLW3_CALL;
            melee_change_motion(w, e, MS_ATTACKLW3, MF_NONE, 0.0F, 1.0F, 0.0F);
            melee_anim_step(w, e);
            return;
        }
        MV_I(e, 0) = 1;
    }
    if (ia) {
        if (melee_gate_attack_lw3(w, e) || melee_gate_attack1(w, e)) return;
        melee_wait_interrupt_moves(w, e);
    }
}

static void tilt_interrupt(World *w, Entity *e)
{
    if (X(e)->allow_interrupt) melee_wait_interrupt(w, e);
}

// --- smashes (ref: ftCo_AttackS4.c, ftCo_AttackHi4.c, ftCo_AttackLw4.c) --------------------------

bool melee_gate_attack_s4(World *w, Entity *e)
{
    f32 sign, angle;
    bool cs = false;
    if ((IN(e)->pressed & PAD_A) && sm_absf(LSX(e)) >= CD(w, dash_smash_stick_threshold) &&
        (s32)IN(e)->timer_lx < CD(w, dash_smash_window)) {
        sign = LSX(e) >= 0.0F ? 1.0F : -1.0F;
        angle = lstick_angle(e);
    } else if (cstick_s4(w, e)) {
        sign = CSX(e) >= 0.0F ? 1.0F : -1.0F;
        angle = cstick_angle(e);
        cs = true;
    } else {
        return false;
    }
    if (melee_held_attack_gate(w, e, MELEE_HG_S4, sign, cs)) return true;   // checkItemThrow
    s32 k = melee_char(w, e)->base.kind;
    e->posture.facing = sign < 0.0F ? -1 : 1;
    const MeleeSpecials *sp = melee_specials(w, e);
    if (sp && sp->attack_s4) {   // decideFighter: the fighter's own
        sp->attack_s4(w, e);
        return true;
    }
    if (k == 8 || k == 24) warn_kind(w, e, MS_ATTACKS4S);
    s32 msid;
    // ref: ftCo_AttackS4.c: ftData_80085FD4(fp, ftCo_MS_AttackS4S) etc. index the fighter's *animation*
    // table with those state ids, so each test asks whether the animation numbered like that state exists
    // (60, 61, 64, 63: the angled forward smashes' own animations): a fighter without angled forward
    // smashes (Fox) has none and never enters them.
    if (angle > CD(w, xB8_radians) && has_anim(w, e, MS_ATTACKS4S)) msid = MS_ATTACKS4HI;
    else if (angle > CD(w, xBC_radians) && has_anim(w, e, MS_ATTACKS4LWS)) msid = MS_ATTACKS4HIS;
    else if (angle < CD(w, xC4_radians) && has_anim(w, e, MS_ATTACKLW4)) msid = MS_ATTACKS4LW;
    else if (angle < CD(w, xC0_radians) && has_anim(w, e, MS_ATTACKHI4)) msid = MS_ATTACKS4LWS;
    else msid = MS_ATTACKS4S;
    X(e)->allow_interrupt = 0;
    CMD_VAR(e, 0) = 0;
    H(e)->throw_flags = 0;
    melee_change_motion(w, e, msid, MF_NONE, 0.0F, 1.0F, 0.0F);
    melee_anim_step(w, e);
    return true;
}

bool melee_gate_attack_hi4(World *w, Entity *e)
{
    bool ls = (IN(e)->pressed & PAD_A) && LSY(e) >= CD(w, xCC) && (s32)IN(e)->timer_ly < CD(w, xD0);
    if (!ls && !cstick_hi4(w, e)) return false;
    if (melee_held_attack_gate(w, e, MELEE_HG_HI4, 0.0F, cstick_hi4(w, e))) return true;
    if (melee_char(w, e)->base.kind == 8) warn_kind(w, e, MS_ATTACKHI4);
    enter_attack(w, e, MS_ATTACKHI4);
    return true;
}

bool melee_gate_attack_lw4(World *w, Entity *e)
{
    bool ls = (IN(e)->pressed & PAD_A) && LSY(e) <= CD(w, xD4) && (s32)IN(e)->timer_ly < CD(w, xD8);
    if (!ls && !cstick_lw4(w, e)) return false;
    if (melee_held_attack_gate(w, e, MELEE_HG_LW4, 0.0F, cstick_lw4(w, e))) return true;
    if (melee_char(w, e)->base.kind == 8) warn_kind(w, e, MS_ATTACKLW4);
    enter_attack(w, e, MS_ATTACKLW4);
    return true;
}

// ref: ftattacks4combo.c:ftCo_800CECE8: the script's window flag (cmd_vars[0]) is up and A was pressed this frame
// (a fresh press, not a hold) -> ftCo_800CED30, the fighter's AttackS42 (Link, Young Link: the second sword swing)
static bool attacks4_combo(World *w, Entity *e)
{
    if (CMD_VAR(e, 0) == 0 || !(IN(e)->pressed & PAD_A)) return false;
    const MeleeSpecials *sp = melee_specials(w, e);
    if (!sp || !sp->attack_s42) return false;
    X(e)->allow_interrupt = 0;
    sp->attack_s42(w, e);
    return true;
}

static void attacks4_interrupt(World *w, Entity *e)
{
    // ref: ftCo_AttackS4_IASA
    if (X(e)->allow_interrupt) {
        if (melee_gate_special_s(w, e) || melee_gate_special_hi(w, e) || melee_gate_special_n(w, e) ||
            melee_gate_special_lw(w, e) || melee_gate_catch(w, e))
            return;
    }
    if (attacks4_combo(w, e)) return;   // ftCo_800CECE8: outside the allow_interrupt test
    if (X(e)->allow_interrupt) {
        if (melee_gate_attack_s4(w, e) || melee_gate_attack_hi4(w, e) || melee_gate_attack_lw4(w, e) ||
            melee_gate_attack_s3(w, e) || melee_gate_attack_hi3(w, e) || melee_gate_attack_lw3(w, e) ||
            melee_gate_attack1(w, e) || melee_gate_guard(w, e))
            return;
        melee_wait_interrupt_moves(w, e);
    }
}

// ref: ftattacks4combo.c:ftCo_AttackS42_Anim / _IASA / _Phys / _Coll (AttackS4's own, the IASA being Wait's once allowed)
void melee_attacks42_anim(World *w, Entity *e) { anim_end_wait(w, e); }
void melee_attacks42_interrupt(World *w, Entity *e)
{
    if (X(e)->allow_interrupt) melee_wait_interrupt(w, e);
}
void melee_attacks42_phys(World *w, Entity *e) { phys_root_or_friction(w, e); }
void melee_attacks42_coll(World *w, Entity *e) { coll_stop(w, e); }
void melee_attacks42_enter(World *w, Entity *e, s32 msid)   // ref: ftCo_800CED30
{
    X(e)->allow_interrupt = 0;
    melee_change_motion(w, e, msid, MF_NONE, 0.0F, 1.0F, 0.0F);
    melee_anim_step(w, e);
}

// ref: ft_0DF0.c:ftCo_800DEE84 (script op 38)
void melee_smash_charge_op(World *w, Entity *e, s32 frames, f32 damage_mul, s32 colanim)
{
    (void)w;
    MeleeHit *h = H(e);
    h->smash_state = 1;
    h->smash_frames = 0.0F;
    h->smash_hold = (f32)frames;
    h->smash_damage_mul = damage_mul;
    h->smash_colanim = colanim;
}

// The charge ends (released, or held for the full time): ftCo_800C0200(fp, x2128) ends its colour animation
// (the rumble, ftCommon_8007ECD4, is not simulated)
static void smash_charge_end(World *w, Entity *e)
{
    melee_gfx_colanim_reset(w, e, H(e)->smash_colanim);
}

// The player's C-stick smash hold (SmInputOpts; research/ui/controls_plan.md §4.2). Melee's own is no hold: its charge reads the
// attack button alone, so a C-stick smash goes off at once (the default, one constant to change). With hold the C-stick held
// past a smash flick's threshold (the forward smash's x, the up and down smashes' y: cstick_s4 / _hi4 / _lw4) counts as the
// button held, whichever way it points; the button held as well keeps the charge.
#define MELEE_CSTICK_HOLD_DEFAULT false
static bool charge_held(const World *w, const Entity *e)
{
    if (IN(e)->held[0] & PAD_A) return true;
    if (!sm_inopts_flag(sm_entity_input_opts(w, e), SM_INF_CSTICK_HOLD, MELEE_CSTICK_HOLD_DEFAULT)) return false;
    const MeleeInput *in = &melee_cext(e)->in;
    return sm_absf(in->cstick[0][0]) >= CD(w, dash_smash_stick_threshold) || in->cstick[0][1] >= CD(w, xCC) ||
           in->cstick[0][1] <= CD(w, xD4);
}

// ref: ft_0DF0.c:ftCo_800DF0D0 (procInput); the C-stick's hold is the player's option (charge_held)
void melee_smash_charge_input(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    switch (h->smash_state) {
    case 1:
        if (charge_held(w, e)) {
            h->smash_state = 2;
            h->smash_rate = X(e)->anim_rate;
            h->smash_sfx = 0;
            melee_set_anim_rate(e, 0.0F);
            // the flashing body and its particles are the colour animation's (x2128 0x7B: none); presentation
            if (h->smash_colanim != 0x7B) melee_gfx_colanim_late(w, e, h->smash_colanim, 0);
        } else {
            h->smash_state = 0;
        }
        break;
    case 2:
        if (!charge_held(w, e)) {
            h->smash_state = 3;
            melee_set_anim_rate(e, h->smash_rate);
            smash_charge_end(w, e);
        }
        break;
    default:
        break;
    }
}

// ref: ft_0DF0.c:ftCo_800DEF38 (procAnim)
void melee_smash_charge_anim(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    if (h->smash_state == 2) {
        h->smash_frames += 1.0F;
        if (h->smash_frames >= h->smash_hold) {
            if (h->smash_frames > h->smash_hold) h->smash_frames = h->smash_hold;
            h->smash_state = 3;
            melee_set_anim_rate(e, h->smash_rate);
            smash_charge_end(w, e);
        }
        // the charge-ready sound once the charge passes ftCommonData x7C8 frames
        if (!h->smash_sfx && h->smash_frames >= CD(w, x7C8)) {
            melee_sfx_play(w, e, 0x7B, 0x7F, 0x40);
            h->smash_sfx = 1;
        }
    } else if (h->smash_state == 4) {
        h->smash_frames += 1.0F;
        if (!h->smash_sfx && h->smash_frames >= CD(w, x7C8)) {
            melee_sfx_play(w, e, 0x7B, 0x7F, 0x40);
            h->smash_sfx = 1;
        }
    }
}

// --- the dash attack (ref: ftCo_AttackDash.c) ----------------------------------------------------

bool melee_gate_attack_dash(World *w, Entity *e)
{
    if (!(IN(e)->pressed & PAD_A)) return false;
    if (melee_held_attack_gate(w, e, MELEE_HG_DASH, 0.0F, false)) return true;
    // decideFighter: Kirby's is his own state (ftKb_SpecialN_800F1F68), the rest take the common one
    enter_attack(w, e, melee_char(w, e)->base.kind == MELEE_FT_KIRBY ? KB_MS_ATTACKDASH : MS_ATTACKDASH);
    MV_I(e, MV_ATTACKDASH_X0) = 0;
    return true;
}

static void attackdash_interrupt(World *w, Entity *e)
{
    // ftCo_800D8AE0: a grab out of the dash attack's first frames (the "boost grab")
    if (MV_I(e, MV_ATTACKDASH_X0) != 0) {
        if ((IN(e)->held[0] & PAD_LR) && melee_gate_catch_dash_from_attack(w, e)) return;
        MV_I(e, MV_ATTACKDASH_X0)--;
    }
    if (X(e)->allow_interrupt) melee_wait_interrupt(w, e);
}

static void attackdash_phys(World *w, Entity *e)
{
    // ref: ftCo_AttackDash_Phys -> ft_80085030(x50 * friction)
    MeleeExt *x = X(e);
    if (x->anim_flags & (1u << 31)) e->kin.ch[KIN_GAME2].x = x->transn_off.z * FACING(e) - GRV(e);
    else melee_gr_deaccel(e, CD(w, x50) * ATTR(w, e, ground_friction));
    melee_self_from_ground(w, e);
}

// Kirby's own dash attack (ref: ftkirbyattackdash.c): the common animation and interrupt, the jab's friction, and it
// runs off a ledge into AttackDashAir (falling at the root motion's speed) and lands back into AttackDash.
#define KB_DASH_MF 0x0C4C5082u   // the switch's flags (fn_800F1FDC / fn_800F20C4)
void melee_kb_attackdash_coll(World *w, Entity *e)
{
    // ft_8008403C(gobj, fn_800F20C4)
    if (melee_env_ground(w, e, MELEE_GROUND_RUN_OFF, 5)) return;
    melee_to_air(e);   // ftCommon_8007D5D4
    melee_change_motion(w, e, KB_MS_ATTACKDASHAIR, KB_DASH_MF, X(e)->anim_frame, X(e)->anim_rate, 0.0F);
}
void melee_kb_attackdashair_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) melee_fall_enter(w, e);   // ftKb_AttackDashAir_Anim
}
void melee_kb_attackdashair_phys(World *w, Entity *e)
{
    e->kin.ch[KIN_SELF].x = X(e)->transn_off.z * FACING(e);   // ft_80085204
    melee_fall_basic(w, e);                                    // ftCommon_FallBasic
}
void melee_kb_attackdashair_coll(World *w, Entity *e)
{
    // ft_80082C74(gobj, fn_800F1FDC)
    if (!melee_env_air(w, e, 0, true)) return;
    melee_land_from_air(w, e);   // ftCommon_8007D7FC
    melee_change_motion(w, e, KB_MS_ATTACKDASH, KB_DASH_MF, X(e)->anim_frame, X(e)->anim_rate, 0.0F);
}
void melee_kb_attackdash_anim(World *w, Entity *e) { anim_end_wait(w, e); }                 // ftKb_AttackDash_Anim
void melee_kb_attackdash_interrupt(World *w, Entity *e) { attackdash_interrupt(w, e); }   // ftKb_AttackDash_IASA
void melee_kb_attackdash_phys(World *w, Entity *e) { phys_root_or_friction(w, e); }       // ftKb_AttackDash_Phys

// --- aerials (ref: ftCo_AttackAir.c, ftCo_LandingAir.c) ------------------------------------------

static s32 aerial_from_sticks(const World *w, const Entity *e)
{
    f32 sx, sy, a;
    if (cstick_any(w, e)) {
        sx = CSX(e);
        sy = CSY(e);
        a = cstick_angle(e);
    } else {
        sx = LSX(e);
        sy = LSY(e);
        a = lstick_angle(e);
    }
    if (sm_absf(sx) < CD(w, xDC) && sm_absf(sy) < CD(w, xE0)) return MS_ATTACKAIRN;
    if (a > CD(w, x20_radians)) return MS_ATTACKAIRHI;
    if (a < -CD(w, x20_radians)) return MS_ATTACKAIRLW;
    if (sx * FACING(e) >= 0.0F) return MS_ATTACKAIRF;
    return MS_ATTACKAIRB;
}

// ref: ftCo_AttackAir_GetMsidFromCStick and the aerial input (A or a C-stick flick), for
// fighters' own aerial states (Peach's float: ftPe_8011BE80)
s32 melee_attack_air_msid(const World *w, const Entity *e) { return aerial_from_sticks(w, e); }
bool melee_attack_air_input(const World *w, const Entity *e) { return (IN(e)->pressed & PAD_A) || cstick_any(w, e); }

bool melee_gate_attack_air(World *w, Entity *e)
{
    if (!(IN(e)->pressed & PAD_A) && !cstick_any(w, e)) return false;
    s32 k = melee_char(w, e)->base.kind;
    if (k == 6 || k == 20 || k == 24) warn_kind(w, e, MS_ATTACKAIRN);
    s32 msid = aerial_from_sticks(w, e);
    if (melee_held_shoot_air(w, e, msid)) return true;
    X(e)->allow_interrupt = 0;
    CMD_VAR(e, 0) = 0;
    H(e)->throw_flags = 0;
    melee_change_motion(w, e, msid, MF_KEEP_FASTFALL, 0.0F, 1.0F, 0.0F);
    melee_anim_step(w, e);
    return true;
}

static void attackair_anim(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    if (h->throw_flags & (1 << 3)) {   // ftCheckThrowB3: the aerial turns the fighter around
        h->throw_flags &= ~(1 << 3);
        e->posture.facing = -e->posture.facing;
    }
    if (!melee_anim_remaining(e)) melee_fall_enter(w, e);
}

static void attackair_interrupt(World *w, Entity *e)
{
    if (X(e)->allow_interrupt) {
        if (melee_gate_item_catch(w, e)) return;   // ftCo_800D7100 (DO_IASA)
        if (melee_gate_attack_air(w, e)) return;
        melee_gate_jumpaerial(w, e);
    }
}

// ref: ftCo_LandingAir.c:ftCo_LandingAir_EnterWithLag (cmd_vars[0]: the script's landing-lag
// window; an L/R press within xE4 frames halves it)
bool melee_attack_air_land(World *w, Entity *e)
{
    s32 msid = -1;
    f32 lag = 0.0F;
    if (CMD_VAR(e, 0)) {
        switch (e->sm.id) {
        case MS_ATTACKAIRN: lag = ATTR(w, e, landingairn_lag); msid = MS_LANDINGAIRN; break;
        case MS_ATTACKAIRF: lag = ATTR(w, e, landingairf_lag); msid = MS_LANDINGAIRF; break;
        case MS_ATTACKAIRB: lag = ATTR(w, e, landingairb_lag); msid = MS_LANDINGAIRB; break;
        case MS_ATTACKAIRHI: lag = ATTR(w, e, landingairhi_lag); msid = MS_LANDINGAIRHI; break;
        case MS_ATTACKAIRLW: lag = ATTR(w, e, landingairlw_lag); msid = MS_LANDINGAIRLW; break;
        default: break;
        }
        // the mechanic rules (research/rules/knobs.md): rule.landing.lag_mul scales the lag, rule.lcancel.window replaces xE4 (0: no
        // L-cancel, Brawl's), rule.lcancel.lag_mul replaces the division by xE8; each sentinel keeps Melee's own
        const u32 tk = (u32)w->tick;
        f32 lm = sm_rule_f(SM_P_RULE_LANDING_LAG_MUL, SM_PARAM_GAME_MELEE, tk);
        if (msid >= 0 && lm != 1.0F) lag = lag * lm;
        if (msid >= 0 && (s32)IN(e)->since[3] < sm_rule_i(SM_P_RULE_LCANCEL_WINDOW, SM_PARAM_GAME_MELEE, tk, (s32)CD(w, xE4))) {
            f32 cm = sm_rule_f(SM_P_RULE_LCANCEL_LAG_MUL, SM_PARAM_GAME_MELEE, tk);
            f32 d = cm < 0.0F ? lag / CD(w, xE8) : lag * cm;
            s32 il = (s32)d;
            if ((s32)d == 0) il = 1;
            lag = (f32)il;
        }
    }
    if (msid < 0) {
        melee_landing_enter(w, e);
        return true;
    }
    melee_land_from_air(w, e);
    f32 af = X(e)->anim_frame;
    X(e)->air_land_frame = (u8)(af < 0.0F ? 0.0F : af > 255.0F ? 255.0F : af);   // (melee_gw_article_view)
    melee_change_motion(w, e, msid, MF_NONE, 0.0F, 1.0F, 0.0F);
    melee_set_anim_rate(e, (melee_anim_end(e) + 0.1F) / lag);
    return true;
}

static void attackair_coll(World *w, Entity *e)
{
    // ref: ft_80082C74(gobj, ftCo_LandingAir_EnterWithLag)
    if (melee_env_air(w, e, 0, true)) melee_attack_air_land(w, e);
}

// --- the taunt (ref: ftCo_AppealS.c) --------------------------------------------------------------

#define PAD_DUP (1u << 3)
#define SM_APPEALSR 239   // ftCo_SM_AppealSR / AppealSL: the taunt's subactions
#define SM_APPEALSL 240

// ref: ftCo_800DE9D8 (D-pad up pressed) -> ftCo_800DEA28 -> ftCo_800DEBD0 -> ftCo_800DEAE8. Not simulated:
// Ganondorf's effect, Young Link's own states (the common ones stand in with the same subactions), the taunt count
// (pl_80040120).
bool melee_gate_appeal(World *w, Entity *e)
{
    if (!(IN(e)->pressed & PAD_DUP)) return false;
    const MeleeSpecials *sp = melee_specials(w, e);
    if (sp && sp->appeal) {   // ftCo_800DEA28's per-kind entry (Dr. Mario's ftDr_Init_80149910)
        sp->appeal(w, e);
        return true;
    }
    if (melee_char(w, e)->base.kind == MELEE_FT_KIRBY) melee_kb_lose_hat(w, e, true);   // ftCo_800DEBD0
    melee_appeal_change(w, e, MS_APPEALSR, MS_APPEALSL);
    return true;
}

// ref: ftCo_800DEAE8: the L motion when facing left and the fighter has its animation (both motions use the common
// subactions), else the R one
void melee_appeal_change(World *w, Entity *e, s32 msid_r, s32 msid_l)
{
    X(e)->allow_interrupt = 0;
    bool left = FACING(e) < 0.0F && has_anim(w, e, SM_APPEALSL);
    melee_change_motion(w, e, left ? msid_l : msid_r, MF_NONE, 0.0F, 1.0F, 0.0F);
}

// ref: ftCo_AppealS_IASA: once the script allows it, the ground attacks, a dodge or the shield (ftDr_AppealS_IASA too)
void melee_appeal_interrupt(World *w, Entity *e)
{
    if (!X(e)->allow_interrupt) return;
    if (melee_gate_special_s(w, e) || melee_gate_special_hi(w, e) || melee_gate_special_n(w, e) || melee_gate_special_lw(w, e) ||
        melee_gate_catch(w, e) || melee_gate_attack_s4(w, e) || melee_gate_attack_hi4(w, e) || melee_gate_attack_lw4(w, e) ||
        melee_gate_attack_s3(w, e) || melee_gate_attack_hi3(w, e) || melee_gate_attack_lw3(w, e) || melee_gate_attack1(w, e) ||
        melee_gate_escape(w, e))
        return;
    melee_gate_guard(w, e);
}

// --- the table's entries -------------------------------------------------------------------------

const MeleeStateDef *melee_attack_state_def(s32 msid)
{
#define D(id, name, sm, mv, upd, intr, phys, map)                                                                    \
    case id: {                                                                                                     \
        static const MeleeStateDef s = { { name, id, -1, upd, intr, phys, map }, sm, mv };                          \
        return &s;                                                                                                 \
    }
    switch (msid) {
    D(MS_ATTACK11, "Attack11", 46, MOVE_ATTACK11, anim_end_wait, attack11_interrupt, phys_root_or_friction, coll_stop)
    D(MS_ATTACK12, "Attack12", 47, MOVE_ATTACK12, anim_end_wait, attack12_interrupt, phys_root_or_friction, coll_stop)
    D(MS_ATTACK13, "Attack13", 48, MOVE_ATTACK13, anim_end_wait, attack13_interrupt, phys_root_or_friction, coll_stop)
    D(MS_ATTACK100START, "Attack100Start", 49, MOVE_ATTACK100, attack100start_anim, NULL, phys_root_or_friction, coll_stop)
    D(MS_ATTACK100LOOP, "Attack100Loop", 50, MOVE_ATTACK100, attack100loop_anim, attack100loop_interrupt, phys_root_or_friction, coll_stop)
    D(MS_ATTACK100END, "Attack100End", 51, MOVE_ATTACK100, anim_end_wait, NULL, phys_root_or_friction, coll_stop)
    D(MS_ATTACKDASH, "AttackDash", 52, MOVE_ATTACKDASH, anim_end_wait, attackdash_interrupt, attackdash_phys, coll_stop)
    D(MS_ATTACKS3HI, "AttackS3Hi", 53, MOVE_ATTACKS3, anim_end_wait, tilt_interrupt, melee_phys_ground_friction, coll_stop)
    D(MS_ATTACKS3HIS, "AttackS3HiS", 54, MOVE_ATTACKS3, anim_end_wait, tilt_interrupt, melee_phys_ground_friction, coll_stop)
    D(MS_ATTACKS3S, "AttackS3S", 55, MOVE_ATTACKS3, anim_end_wait, tilt_interrupt, melee_phys_ground_friction, coll_stop)
    D(MS_ATTACKS3LWS, "AttackS3LwS", 56, MOVE_ATTACKS3, anim_end_wait, tilt_interrupt, melee_phys_ground_friction, coll_stop)
    D(MS_ATTACKS3LW, "AttackS3Lw", 57, MOVE_ATTACKS3, anim_end_wait, tilt_interrupt, melee_phys_ground_friction, coll_stop)
    D(MS_ATTACKHI3, "AttackHi3", 58, MOVE_ATTACKHI3, anim_end_wait, tilt_interrupt, melee_phys_ground_friction, coll_stop)
    D(MS_ATTACKLW3, "AttackLw3", 59, MOVE_ATTACKLW3, attacklw3_anim, attacklw3_interrupt, melee_phys_ground_friction, coll_stop)
    D(MS_ATTACKS4HI, "AttackS4Hi", 60, MOVE_ATTACKS4, anim_end_wait, attacks4_interrupt, phys_root_or_friction, coll_stop)
    D(MS_ATTACKS4HIS, "AttackS4HiS", 61, MOVE_ATTACKS4, anim_end_wait, attacks4_interrupt, phys_root_or_friction, coll_stop)
    D(MS_ATTACKS4S, "AttackS4S", 62, MOVE_ATTACKS4, anim_end_wait, attacks4_interrupt, phys_root_or_friction, coll_stop)
    D(MS_ATTACKS4LWS, "AttackS4LwS", 63, MOVE_ATTACKS4, anim_end_wait, attacks4_interrupt, phys_root_or_friction, coll_stop)
    D(MS_ATTACKS4LW, "AttackS4Lw", 64, MOVE_ATTACKS4, anim_end_wait, attacks4_interrupt, phys_root_or_friction, coll_stop)
    D(MS_ATTACKHI4, "AttackHi4", 66, MOVE_ATTACKHI4, anim_end_wait, tilt_interrupt, melee_phys_ground_friction, coll_stop)
    D(MS_ATTACKLW4, "AttackLw4", 67, MOVE_ATTACKLW4, anim_end_wait, tilt_interrupt, melee_phys_ground_friction, coll_stop)
    D(MS_ATTACKAIRN, "AttackAirN", 68, MOVE_ATTACKAIRN, attackair_anim, attackair_interrupt, melee_phys_air, attackair_coll)
    D(MS_ATTACKAIRF, "AttackAirF", 69, MOVE_ATTACKAIRF, attackair_anim, attackair_interrupt, melee_phys_air, attackair_coll)
    D(MS_ATTACKAIRB, "AttackAirB", 70, MOVE_ATTACKAIRB, attackair_anim, attackair_interrupt, melee_phys_air, attackair_coll)
    D(MS_ATTACKAIRHI, "AttackAirHi", 71, MOVE_ATTACKAIRHI, attackair_anim, attackair_interrupt, melee_phys_air, attackair_coll)
    D(MS_ATTACKAIRLW, "AttackAirLw", 72, MOVE_ATTACKAIRLW, attackair_anim, attackair_interrupt, melee_phys_air, attackair_coll)
    D(MS_LANDINGAIRN, "LandingAirN", 73, MOVE_ATTACKAIRN, anim_end_wait, NULL, melee_phys_ground_friction, melee_coll_teeter)
    D(MS_LANDINGAIRF, "LandingAirF", 74, MOVE_ATTACKAIRF, anim_end_wait, NULL, melee_phys_ground_friction, melee_coll_teeter)
    D(MS_LANDINGAIRB, "LandingAirB", 75, MOVE_ATTACKAIRB, anim_end_wait, NULL, melee_phys_ground_friction, melee_coll_teeter)
    D(MS_LANDINGAIRHI, "LandingAirHi", 76, MOVE_ATTACKAIRHI, anim_end_wait, NULL, melee_phys_ground_friction, melee_coll_teeter)
    D(MS_LANDINGAIRLW, "LandingAirLw", 77, MOVE_ATTACKAIRLW, anim_end_wait, NULL, melee_phys_ground_friction, melee_coll_teeter)
    D(MS_APPEALSR, "AppealSR", SM_APPEALSR, MOVE_DEFAULT, anim_end_wait, melee_appeal_interrupt, phys_root_or_friction, coll_stop)
    D(MS_APPEALSL, "AppealSL", SM_APPEALSL, MOVE_DEFAULT, anim_end_wait, melee_appeal_interrupt, phys_root_or_friction, coll_stop)
    default:
        return NULL;
    }
#undef D
}
