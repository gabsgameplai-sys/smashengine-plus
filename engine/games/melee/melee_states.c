// melee_states.c — Melee's common states for the movement aspect (DESIGN §5 step 1): standing,
// walking, dashing and running, turning, jumps, falls, landing, crouching and teetering.
//
// Each state follows the decomp's state of the same name as a specification
// (melee src/melee/ft/kinds/ftCommon/ftCo_<State>.c, `// ref:`), expressed with the core's
// pieces: kinetic channels, the script flag channel (cmd_vars), the env wrappers, and ordered
// interrupt lists (ARCHITECTURE §2.4).
//
// Kinetic channels (Fighter's velocity fields): KIN_SELF self_vel, KIN_SELF_GROUND.x gr_vel,
// KIN_GAME1 self_accel, KIN_GAME2.x/.y ground_accel_1/2, KIN_KNOCKBACK kb_vel,
// KIN_KNOCKBACK_GROUND.x ground_kb_vel, KIN_PUSH attacker shield push, KIN_GAME3.x its ground
// part, KIN_JOSTLE the fighter-vs-fighter nudge (x, z).
//
// Interrupts for actions outside this aspect (attacks, specials, shield, grabs, items, taunts,
// dodges, drop-through, wall jumps, ledges) are declared as gates that return false until their
// aspect lands. Traces that use those inputs will show it.
#include <stdio.h>
#include <string.h>

#include "melee_env.h"
#include "melee_ft_jumps.h"
#include "melee_game.h"
#include "melee_item.h"
#include "melee_hybrid.h"
#include "melee_sound.h"
#include "melee_specials.h"
#include "sm_inopts.h"
#include "sm_param.h"
#include "sm_player.h"
#include "sm_sim.h"

// --- shorthand -------------------------------------------------------------------------------
#define X(e) melee_ext(e)
#define IN(e) (&melee_ext(e)->in)
#define LSX(e) (IN(e)->lstick[0][0])
#define LSY(e) (IN(e)->lstick[0][1])
#define FACING(e) ((f32)(e)->posture.facing)
#define GRV(e) ((e)->kin.ch[KIN_SELF_GROUND].x)
#define SELF(e) ((e)->kin.ch[KIN_SELF])
#define SACC(e) ((e)->kin.ch[KIN_GAME1])
#define GACC1(e) ((e)->kin.ch[KIN_GAME2].x)
#define GACC2(e) ((e)->kin.ch[KIN_GAME2].y)
#define ANIM_FRAME(e) (melee_ext(e)->anim_frame)
#define ANIM_RATE(e) (melee_ext(e)->anim_rate)
#define PAD_A (1u << 8)
#define PAD_B (1u << 9)
#define PAD_XY ((1u << 10) | (1u << 11))

// Motion-var offsets (Fighter.mv.co.*, ref: ftCommon/types.h union ftCommon_MotionVars)
enum {
    MV_WALK_X0 = 0x0, MV_WALK_MSID = 0x4, MV_WALK_SLOW_FRAME = 0x8, MV_WALK_MIDDLE_FRAME = 0xC,
    MV_WALK_FAST_FRAME = 0x10, MV_WALK_SLOW_RATE = 0x14, MV_WALK_MIDDLE_RATE = 0x18, MV_WALK_FAST_RATE = 0x1C,
    MV_WALK_ACCEL_MUL = 0x20,
    MV_TURN_HAS_TURNED = 0x0, MV_TURN_FACING_AFTER = 0x4, MV_TURN_X8 = 0x8, MV_TURN_FRAMES = 0x10,
    MV_TURN_JUST_TURNED = 0x18, MV_TURN_BUTTONS = 0x1C,
    MV_TURNRUN_ACCEL_MUL = 0xC, MV_TURNRUN_X14 = 0x14,
    MV_DASH_X0 = 0x0, MV_DASH_X4 = 0x4,
    MV_RUN_X0 = 0x0, MV_RUN_X4 = 0x4,
    MV_RUNBRAKE_X0 = 0x0, MV_RUNBRAKE_FRAMES = 0x4,
    MV_KNEEBEND_SHORT_HOP = 0x0, MV_KNEEBEND_INPUT = 0x4,
    MV_JUMP_X0 = 0x0, MV_JUMP_X4 = 0x4, MV_JUMP_MUL = 0x8,
    MV_FALL_SMID = 0x0, MV_FALL_X4 = 0x4,
    MV_SQUAT_X0 = 0x0, MV_SQUAT_X4 = 0x4,
    MV_LANDING_ALLOW = 0x0,
};

enum { JUMPINPUT_NONE, JUMPINPUT_LSTICK, JUMPINPUT_CSTICK, JUMPINPUT_XY };
// ftCo_SM_* (submotion = action ids)
enum {
    SM_WAIT1 = 2, SM_WALKSLOW = 7, SM_WALKMIDDLE = 8, SM_WALKFAST = 9, SM_TURN = 10, SM_TURNRUN = 11, SM_DASH = 12,
    SM_RUN = 13, SM_RUNBRAKE = 14, SM_KNEEBEND = 15, SM_JUMPF = 16, SM_JUMPB = 17, SM_JUMPAERIALF = 18,
    SM_JUMPAERIALB = 19, SM_FALL = 20, SM_FALLF = 21, SM_FALLB = 22, SM_FALLAERIAL = 23, SM_FALLAERIALF = 24,
    SM_FALLAERIALB = 25, SM_SQUAT = 30, SM_SQUATWAIT = 31, SM_SQUATRV = 34, SM_LANDING = 35,
    SM_LANDINGFALLSPECIAL = 36, SM_PASS = 209, SM_OTTOTTO = 210, SM_OTTOTTOWAIT = 211,
};

static void change(World *w, Entity *e, s32 msid, u32 flags)
{
    melee_change_motion(w, e, msid, flags, 0.0F, 1.0F, 0.0F);
}

static void clamp_gr_vel(Entity *e, f32 max)
{
    // ref: ftcommon.c:ftCommon_ClampGroundVel
    if (GRV(e) < -max) GRV(e) = -max;
    else if (GRV(e) > max) GRV(e) = max;
}

// --- physics helpers (ref: ftcommon.c, ft_084E.c, ft_081B.c) ----------------------------------

// ref: ftCommon_CalcGroundAccel_Deaccel
static void gr_deaccel(Entity *e, f32 friction)
{
    f32 gv = GRV(e);
    if (sm_absf(friction) > sm_absf(gv)) friction = -gv;
    else if (gv > 0.0F) friction = -friction;
    GACC1(e) = friction;
}

// ref: ftCommon_CalcGroundAccel_DashRun
static void gr_dash_run(World *w, Entity *e, f32 accel, f32 target, f32 friction)
{
    if (target == 0.0F) {
        gr_deaccel(e, friction);
        return;
    }
    f32 gv = GRV(e), gmax = ATTR(w, e, ground_max_horizontal_velocity);
    if (!(gv * accel < 0.0F)) {
        if (accel > 0.0F) {
            if (gv + accel > target) {
                accel = -friction;
                if (gv + accel < target) accel = target - gv;
                if (gv + accel > gmax) accel = gmax - gv;
            }
        } else if (gv + accel < target) {
            accel = friction;
            if (gv + accel > target) accel = target - gv;
            if (gv + accel < -gmax) accel = -gmax - gv;
        }
    }
    GACC1(e) = accel;
}

// ref: ftCommon_SetSelfMovementFromGroundedMovement
static void self_from_ground(World *w, Entity *e)
{
    f32 fm = melee_env_friction_mul(w, e);
    if (fm < 1.0F) GACC1(e) *= fm;
    Vec2 n = e->coll.floor_normal;
    SACC(e).x = +n.y * GACC1(e);
    SACC(e).y = -n.x * GACC1(e);
    SACC(e).z = 0.0F;
    SELF(e).x = +n.y * GRV(e);
    SELF(e).y = -n.x * GRV(e);
    SELF(e).z = 0.0F;
}

// ref: ft_084E.c:ft_80084F3C (traction, doubled above walk speed)
static void phys_ground_friction(World *w, Entity *e)
{
    (void)w;
    f32 friction = ATTR(w, e, ground_friction);
    if (sm_absf(GRV(e)) > ATTR(w, e, walk_max_vel)) friction *= CD(w, friction_when_above_walk_speed);
    gr_deaccel(e, friction);
    self_from_ground(w, e);
}

// inlines.h:getAccelAndTarget (dash/run acceleration from the stick)
static void dash_accel_target(World *w, Entity *e, f32 *accel, f32 *target)
{
    *accel = LSX(e) * ATTR(w, e, dash_accel_mul);
    *accel += LSX(e) > 0.0F ? +ATTR(w, e, dash_accel_base) : -ATTR(w, e, dash_accel_base);
    *target = LSX(e) * ATTR(w, e, dash_max_velocity);
}

// ref: ftCommon_Fall / FallFast / CheckFallFast
static void fall(Entity *e, f32 g, f32 tv)
{
    SELF(e).y -= g;
    if (SELF(e).y < -tv) SELF(e).y = -tv;
}

static bool check_fall_fast(World *w, Entity *e)
{
    if (!e->fighter.fastfall && SELF(e).y < 0.0F && LSY(e) <= -CD(w, x88) && (s32)IN(e)->timer_ly < CD(w, x8C)) {
        e->fighter.fastfall = true;
        IN(e)->timer_ly = 0xFE;
        melee_sfx_play(w, e, 0x96, 0x7F, 0x40);   // ftCommon_CheckFallFast
        return true;
    }
    return false;
}

// ref: ftCommon_CalcSelfAccel_Deaccel
static void self_deaccel(Entity *e, f32 friction)
{
    if (sm_absf(friction) >= sm_absf(SELF(e).x)) friction = -SELF(e).x;
    else if (SELF(e).x > 0.0F) friction = -friction;
    SACC(e).x = friction;
}

// ref: ftCommon_CalcSelfAccel_AccelToVelClampedFrom
static void self_accel_to_vel(World *w, Entity *e, f32 vel, f32 accel, f32 target, f32 friction)
{
    if (target == 0.0F) {
        self_deaccel(e, friction);
        return;
    }
    f32 amax = ATTR(w, e, air_max_horizontal_velocity);
    if (!(vel * accel < 0.0F)) {
        if (accel > 0.0F) {
            if (vel + accel > target) {
                accel = -friction;
                if (vel + accel < target) accel = target - vel;
                if (vel + accel > amax) accel = amax - vel;
            }
        } else if (vel + accel < target) {
            accel = friction;
            if (vel + accel > target) accel = target - vel;
            if (vel + accel < -amax) accel = -amax - vel;
        }
    }
    SACC(e).x = accel;
}

// ref: ftCommon_CalcSelfAccel_DriftFrom
static void drift(World *w, Entity *e, f32 vel)
{
    f32 lsx = LSX(e);
    f32 scaled = lsx * ATTR(w, e, air_drift_stick_mul);
    f32 flat = lsx > 0.0F ? +ATTR(w, e, aerial_drift_base) : -ATTR(w, e, aerial_drift_base);
    self_accel_to_vel(w, e, vel, scaled + flat, lsx * ATTR(w, e, air_drift_max), ATTR(w, e, aerial_friction));
}

// ref: ft_081B.c:ft_80084DB0 (fast fall or gravity, then drift)
static void phys_air(World *w, Entity *e)
{
    (void)w;
    check_fall_fast(w, e);
    if (e->fighter.fastfall) SELF(e).y = -ATTR(w, e, fast_fall_velocity);
    else fall(e, ATTR(w, e, gravity), ATTR(w, e, terminal_velocity));
    drift(w, e, SELF(e).x);
}

// --- ground/air switches (ref: ftcommon.c) ----------------------------------------------------

void melee_to_air(Entity *e)
{
    // ref: ftCommon_8007D5D4
    e->situation = SM_AIR;
    GRV(e) = 0.0F;
    e->kin.ch[KIN_PUSH].z = 0.0F;
    e->posture.pos.z = 0.0F;
    SACC(e).y = 0.0F;
    e->fighter.jumps_used = 1;
    melee_env_lock_ecb(e, 10);
}

void melee_to_air_all_jumps(World *w, Entity *e)
{
    // ref: ftCommon_8007D60C
    e->situation = SM_AIR;
    GRV(e) = 0.0F;
    SACC(e).y = 0.0F;
    e->fighter.jumps_used = ATTR(w, e, max_jumps);
    melee_env_lock_ecb(e, 5);
}

void melee_land(World *w, Entity *e)
{
    // ref: ftCommon_8007D6A4. The ground-speed clamp runs before gr_vel takes the air speed, so
    // it clamps nothing: landing keeps the full horizontal air speed (wavedashes).
    MeleeExt *x = X(e);
    if (x->anim_flags & (1u << 31)) SELF(e).x = x->transn_off.z * FACING(e);
    clamp_gr_vel(e, ATTR(w, e, ground_max_horizontal_velocity));
    e->situation = SM_GROUND;
    GRV(e) = SELF(e).x;
    e->fighter.jumps_used = 0;
    x->walljump_used = 0;
    x->x2227_b0 = 0;
    melee_env_unlock_ecb(e);
}

void melee_land_from_air(World *w, Entity *e)
{
    // ref: ftCommon_8007D7FC (the blast-zone and stats bookkeeping is not simulated)
    melee_land(w, e);
}

void melee_script_ground_air(World *w, Entity *e, s32 state)
{
    switch (state) {
    case 0: melee_land_from_air(w, e); break;
    case 1: melee_to_air(e); break;
    case 2: melee_to_air_all_jumps(w, e); break;
    default: break;
    }
}

// --- gates: the hit aspect's (melee_attack.c, melee_guard.c, melee_catch.c) and those of aspects
// still to come, which return false until they land ------------------------------------------------
typedef bool (*Gate)(World *, Entity *);
#define STUB(name) static bool name(World *w, Entity *e) { (void)w; (void)e; return false; }
#define gate_appeal melee_gate_appeal              // ftCo_800DE9D8 (Fox/Falco's own ftFx_AppealS_CheckInput not simulated)
// ftCo_80095328 (a held item's air throw) and ftCo_800D7100 (catching an item in the air), melee_helditem.c;
// ftCo_800C3B10 (the tether) follows it (melee_gate_item_catch). ftCo_800D705C (the catch window) follows the aerial's gate, which
// takes every A press first, so only an air dodge's own calls reach it (melee_guard.c)
#define gate_item_throw melee_held_air_gate
#define gate_item_catch melee_gate_item_catch      // ftCo_800D7100
#undef STUB
#define gate_catch melee_gate_catch                // ftCo_Catch_CheckInput
#define gate_special_s melee_gate_special_s        // ftCo_SpecialS_CheckInput (melee_specials.c)
#define gate_special_n melee_gate_special_n        // ftCo_800D6824
#define gate_special_lw melee_gate_special_lw      // ftCo_800D68C0
#define gate_special_hi melee_gate_special_hi      // ftCo_Attack100_CheckInput (up special)
#define gate_special_air melee_gate_special_air    // ftCo_SpecialAir_CheckInput
#define gate_catch_dash melee_gate_catch_dash      // ftCo_800D8A38
#define gate_attack_s4 melee_gate_attack_s4
#define gate_attack_hi4 melee_gate_attack_hi4
#define gate_attack_lw4 melee_gate_attack_lw4
#define gate_attack_s3 melee_gate_attack_s3
#define gate_attack_hi3 melee_gate_attack_hi3
#define gate_attack_lw3 melee_gate_attack_lw3
#define gate_attack1 melee_gate_attack1
#define gate_attack_dash melee_gate_attack_dash
#define gate_attack_air melee_gate_attack_air      // ftCo_AttackAir_CheckItemThrowInput and the aerials
#define gate_guard melee_gate_guard                // ftCo_80091A4C
#define gate_escape melee_gate_escape              // ftCo_80099794
#define gate_escape_air melee_gate_escape_air      // ftCo_80099A58

// Peach's float (ref: ftpeachfloat.c): ftPe_8011BA54 (down and jump held) and ftPe_8011BAD8 (jump
// held while falling), for Peach only (melee_ft_peach.c).
static bool peach_float(World *w, Entity *e, s32 which)
{
    const MeleeSpecials *sp = melee_specials(w, e);
    if (!sp || !sp->float_gate) return false;
    melee_hybrid_hint(w, e, SM_HYG_AIR);   // (a hybrid: her float is the air's, research/crossgame.md §19)
    bool r = sp->float_gate(w, e, which);
    melee_hybrid_hint(w, e, 0);
    return r;
}
static bool gate_float_start(World *w, Entity *e) { return peach_float(w, e, 0); }
static bool gate_float_continue(World *w, Entity *e) { return peach_float(w, e, 1); }

// ref: ftCo_ItemParasolOpen.c:ftCo_800CEE70 — the parasol item is not simulated; Peach's own
// parasol (after her up-B) is hers (MeleeSpecials.parasol_gate)
static bool gate_parasol(World *w, Entity *e)
{
    const MeleeSpecials *sp = melee_specials(w, e);
    if (!sp || !sp->parasol_gate) return false;
    melee_hybrid_hint(w, e, SM_HYG_AIR);
    bool r = sp->parasol_gate(w, e);
    melee_hybrid_hint(w, e, 0);
    return r;
}

static bool run_gates(World *w, Entity *e, const Gate *g)
{
    for (; *g; g++)
        if ((*g)(w, e)) return true;
    return false;
}

// --- forward declarations ---------------------------------------------------------------------
static void wait_enter(World *w, Entity *e, f32 blend);
static void walk_enter(World *w, Entity *e, f32 anim_start);
static void dash_enter(World *w, Entity *e, s32 x4);
static void run_enter(World *w, Entity *e, f32 x0);
static void runbrake_enter(World *w, Entity *e);
static void turn_enter(World *w, Entity *e, f32 x8, f32 frames_to_turn);
static void turn_enter_smash(World *w, Entity *e);
static void turnrun_enter(World *w, Entity *e, f32 anim_start);
static void kneebend_enter(World *w, Entity *e, s32 jump_input);
static void jump_enter(World *w, Entity *e);
static void jumpaerial_enter(World *w, Entity *e);
static void fall_enter(World *w, Entity *e);
static void fallaerial_enter(World *w, Entity *e);
static void landing_enter(World *w, Entity *e);
static void squat_enter(World *w, Entity *e);
static void squatwait_enter(World *w, Entity *e, u32 flags);
static bool gate_pass(World *w, Entity *e);
static void pass_enter(World *w, Entity *e);
static void squatrv_enter(World *w, Entity *e);
static void ottotto_enter(World *w, Entity *e);
static void ottottowait_enter(World *w, Entity *e);

// --- movement gates ---------------------------------------------------------------------------

// The player's tap jump (SmInputOpts SM_INF_TAP_JUMP; on, as the game ships it; research/ui/controls_plan.md §4.2). Off, the
// main stick never stands for the jump button: each of the game's stick-up jump tests below and in melee_catch.c,
// melee_ft_jumps.c and melee_ft_peach.c also asks this, so only X / Y start or hold a jump. Asked after the stick's own test,
// so a stick that is not up costs nothing.
bool melee_tap_jump(const World *w, const Entity *e) { return sm_inopts_flag(sm_entity_input_opts(w, e), SM_INF_TAP_JUMP, true); }

// ref: ftCo_Jump.c:ftCo_Jump_GetInput (every ground jump: standing, out of shield, off the ledge, CargoJump, the tumble's,
// Kirby's with a mouthful; tap jump off skips the stick branch)
static s32 jump_input(World *w, Entity *e)
{
    if (LSY(e) >= CD(w, tap_jump_threshold) && (s32)IN(e)->timer_ly < CD(w, tap_jump_window) && melee_tap_jump(w, e))
        return JUMPINPUT_LSTICK;
    if (IN(e)->pressed & PAD_XY) return JUMPINPUT_XY;
    return JUMPINPUT_NONE;
}

// ref: ftCo_Jump.c:ftCo_Jump_CheckInput (the hammer branch belongs to items)
static bool gate_jump(World *w, Entity *e)
{
    s32 in = jump_input(w, e);
    if (in) {
        kneebend_enter(w, e, in);
        return true;
    }
    return false;
}

// ref: ftCo_Jump.c:ftCo_800CB024 (the shield states' jump): ftCo_Jump_CheckInput, else ftCo_800DF910, the C-stick up to
// tap_jump_threshold (no timer) -> KneeBend with JumpInput_CStick, whose release makes the short hop (claim
// melee.input.cstick-oos-jump). The C-stick jump is its own input in the game, not the main stick standing for the jump
// button, so the tap jump option (melee_tap_jump) does not gate it: it is always on (decided 2026-12-07,
// research/ui/controls_plan.md 4.2).
static bool gate_jump_oos(World *w, Entity *e)
{
    if (gate_jump(w, e)) return true;
    if (IN(e)->cstick[0][1] >= CD(w, tap_jump_threshold)) {
        kneebend_enter(w, e, JUMPINPUT_CSTICK);
        return true;
    }
    return false;
}

// ref: ftCo_Jump.c:fn_800CAF78 (the relaxed tap-jump threshold of Dash/Run/TurnRun/RunBrake)
static bool gate_jump_run(World *w, Entity *e)
{
    if (LSY(e) >= CD(w, relaxed_tap_jump_threshold) && (s32)IN(e)->timer_ly < CD(w, tap_jump_window) && melee_tap_jump(w, e)) {
        kneebend_enter(w, e, JUMPINPUT_LSTICK);
        return true;
    }
    if (IN(e)->pressed & PAD_XY) {
        kneebend_enter(w, e, JUMPINPUT_XY);
        return true;
    }
    return false;
}

// ref: ftCo_JumpAerial.c:ft_did_jump (arg1: the jump input must not be a held-over one, x68A; tap jump off: X / Y only)
bool melee_did_jump(World *w, Entity *e, bool arg1)
{
    return e->fighter.jumps_used < ATTR(w, e, max_jumps) &&
           ((LSY(e) >= CD(w, tap_jump_threshold) && (s32)IN(e)->timer_ly < CD(w, tap_jump_window) && melee_tap_jump(w, e)) ||
            (IN(e)->pressed & PAD_XY)) &&
           !(arg1 && (s32)IN(e)->prev_jump < CD(w, x1C));
}

// ref: ftCo_JumpAerial.c:ftCo_800CB870 (arg1 false) / ftCo_800CB8E0 (arg1 true), then
// ftCo_JumpAerial_CheckInput. A fighter with its own double jump (Kirby's and Jigglypuff's
// multi-jump, Ness's, Peach's, Mewtwo's, Yoshi's) takes it from its row (melee_specials.h).
static bool jumpaerial_gate(World *w, Entity *e, bool arg1)
{
    const MeleeSpecials *sp = melee_specials(w, e);
    if (sp && sp->jump_aerial) {   // (a hybrid: the fighter's own air jump is the jump group's, research/crossgame.md §19)
        melee_hybrid_hint(w, e, SM_HYG_JUMP);
        bool r = sp->jump_aerial(w, e, arg1);
        melee_hybrid_hint(w, e, 0);
        return r;
    }
    if (!melee_did_jump(w, e, arg1)) return false;
    jumpaerial_enter(w, e);
    return true;
}

static bool gate_jumpaerial(World *w, Entity *e) { return jumpaerial_gate(w, e, false); }

// ref: ftCo_Dash.c:ftCo_Dash_CheckInput
static bool gate_dash(World *w, Entity *e)
{
    if (sm_absf(LSX(e)) >= CD(w, dash_smash_stick_threshold) && (s32)IN(e)->timer_lx < CD(w, dash_smash_window)) {
        if (LSX(e) * FACING(e) < 0.0F) turn_enter_smash(w, e);
        else dash_enter(w, e, 1);
        return true;
    }
    return false;
}

// ref: ftCo_Squat.c:ftCo_800D5FB0
static bool gate_squat(World *w, Entity *e)
{
    if (LSY(e) < -CD(w, x90)) {
        squat_enter(w, e);
        return true;
    }
    return false;
}

// ref: ftCo_SquatWait.c:ftCo_SquatWait_CheckInput
static bool gate_squatwait(World *w, Entity *e)
{
    if (LSY(e) < -CD(w, x90)) {
        squatwait_enter(w, e, MF_NONE);
        return true;
    }
    return false;
}

// ref: ftCo_SquatRv.c:ftCo_SquatRv_CheckInput
static bool gate_squatrv(World *w, Entity *e)
{
    if (LSY(e) > -melee_ucf_squatrv_threshold(w, e)) {   // (x94; UCF 0.84 lowers it for a dash out of crouch)
        squatrv_enter(w, e);
        return true;
    }
    return false;
}

// ref: ftCo_Turn.c:ftCo_Turn_CheckInput (ftCo_800C97A8)
static bool gate_turn(World *w, Entity *e)
{
    if (LSX(e) * FACING(e) <= CD(w, x34)) {
        turn_enter(w, e, 0.0F, ATTR(w, e, standing_turn_frames));
        return true;
    }
    return false;
}

// ref: ftwalkcommon.c:ftWalkCommon_800DFC70
static bool walk_input(const World *w, Entity *e) { return LSX(e) * FACING(e) >= CD(w, walk_stick_threshold); }

// ref: ftCo_Walk.c:ftCo_Walk_CheckInput
static bool gate_walk(World *w, Entity *e)
{
    if (walk_input(w, e)) {
        walk_enter(w, e, 0.0F);
        return true;
    }
    return false;
}

// ref: ftCo_Walk.c:ftCo_Walk_CheckInput_Ottotto
static bool gate_walk_ottotto(World *w, Entity *e)
{
    if (LSX(e) * FACING(e) >= CD(w, teeter_walk_threshold) && walk_input(w, e)) {
        walk_enter(w, e, 0.0F);
        return true;
    }
    return false;
}

// ref: ft_08A1.c:ft_8008A1FC (the stick says stop walking)
static bool gate_wait_check(World *w, Entity *e)
{
    f32 lsx = LSX(e);
    return lsx * FACING(e) < 0.0F || sm_absf(lsx) < CD(w, walk_stick_threshold);
}

// ref: ft_08A1.c:ft_8008A244 (stop walking)
static bool gate_wait(World *w, Entity *e)
{
    if (gate_wait_check(w, e)) {
        wait_enter(w, e, 0.0F);
        return true;
    }
    return false;
}

// ref: ftCo_Run.c:fn_800CA5F0 (Dash -> Run)
static bool gate_run(World *w, Entity *e)
{
    if (LSX(e) * FACING(e) >= CD(w, x58_someLStickXThreshold)) {
        run_enter(w, e, 0.0F);
        return true;
    }
    return false;
}

// ref: ftCo_Run.c:fn_800CA644 (TurnRun -> Run)
static bool gate_run_turnrun(World *w, Entity *e)
{
    if (LSX(e) * FACING(e) >= CD(w, x58_someLStickXThreshold)) {
        run_enter(w, e, CD(w, x430));
        return true;
    }
    return false;
}

// ref: ftCo_TurnRun.c:fn_800C9D40 (Run -> TurnRun)
static bool gate_turnrun(World *w, Entity *e)
{
    if (LSX(e) * FACING(e) <= CD(w, x38_someLStickXThreshold)) {
        turnrun_enter(w, e, 0.0F);
        return true;
    }
    return false;
}

// ref: ftCo_TurnRun.c:fn_800C9CEC (RunBrake -> TurnRun, keeping the frame)
static bool gate_turnrun_runbrake(World *w, Entity *e)
{
    if (LSX(e) * FACING(e) <= CD(w, x38_someLStickXThreshold)) {
        turnrun_enter(w, e, ANIM_FRAME(e));
        return true;
    }
    return false;
}

// ref: ftCo_RunBrake.c:ftCo_RunBrake_CheckInput
static bool gate_runbrake(World *w, Entity *e)
{
    if (sm_absf(LSX(e)) < CD(w, x58_someLStickXThreshold)) {
        runbrake_enter(w, e);
        return true;
    }
    return false;
}

// --- collision callbacks (ref: ft_081B.c) -----------------------------------------------------

// ref: ft_081B.c:ft_80082B1C (air landing: Wait if still rising or slow, else Landing)
static void land_cb(World *w, Entity *e)
{
    if (SELF(e).y > -CD(w, x310)) wait_enter(w, e, 0.0F);
    else landing_enter(w, e);
}

// ref: ftCo_FallSpecial.c:ftCo_80096CC8 — a solid floor can always be landed on, a platform
// only while the stick isn't held down.
static bool land_platforms(const World *w, Entity *e) { return LSY(e) > CD(w, x25C); }

// ref: ft_081B.c:ft_80084280 (Wait, Walk, RunBrake, Landing: teeter at edges, else fall)
static void coll_teeter(World *w, Entity *e)
{
    f32 nx = e->kin.ch[KIN_JOSTLE].x;
    bool on;
    if (nx != 0.0F && nx * FACING(e) < 0.0F) on = melee_env_ground(w, e, MELEE_GROUND_STOP, 5);
    else on = melee_env_ground(w, e, MELEE_GROUND_TEETER, 5);
    if (on) return;
    if (X(e)->env_flags & MELEE_COLLIDE_EDGE) {  // ref: ftCo_Ottotto.c:ftCo_8009A3C8
        ottotto_enter(w, e);
        return;
    }
    fall_enter(w, e);
}

// ref: ft_081B.c:ft_80083F88 (run off edges into Fall)
static void coll_run_off(World *w, Entity *e)
{
    if (!melee_env_ground(w, e, MELEE_GROUND_RUN_OFF, 5)) fall_enter(w, e);
}

// ref: ft_081B.c:ft_800844EC (Dash, Run: run off; stopping at walls is ftCo_8009EDA4)
static void coll_dash(World *w, Entity *e)
{
    if (!melee_env_ground(w, e, MELEE_GROUND_RUN_OFF, 5)) fall_enter(w, e);
}

// ref: ft_081B.c:ft_800835B0 / ft_800831CC (air: land through the platform callback, else a wall
// jump, else catch a ledge; ft_800835B0's ceiling stop is not simulated)
static void coll_air(World *w, Entity *e)
{
    u32 flags = MELEE_AIR_PLATFORM_CB | (X(e)->ledge_cooldown ? 0 : MELEE_AIR_LEDGE);
    if (melee_env_air(w, e, flags, land_platforms(w, e))) land_cb(w, e);
    else if (!melee_walljump(w, e)) melee_cliff_catch(w, e);   // ftWallJump_8008169C, ftCliffCommon_80081298
}

// --- Wait (ref: ftCo_Wait.c, ft_08A1.c, ftwaitanim.c) ----------------------------------------
static const Gate kWaitGates[] = { gate_special_s, gate_special_hi, gate_special_n, gate_special_lw, gate_catch,
                                   gate_attack_s4, gate_attack_hi4, gate_attack_lw4, gate_attack_s3,
                                   gate_attack_hi3, gate_attack_lw3, gate_attack1, gate_escape, gate_guard,
                                   gate_appeal, gate_jump, gate_dash, gate_squat, gate_turn, gate_walk, NULL };

static void wait_interrupt(World *w, Entity *e) { run_gates(w, e, kWaitGates); }

// ref: ftwaitanim.c:ftCo_8008A7A8 — at the end of an idle animation, pick the next one
// (weighted, HSD_Randi(100)) or replay it.
static void idle_anim_end(World *w, Entity *e, DataAddr table)
{
    MeleeExt *x = X(e);
    if (melee_anim_remaining(e)) return;
    s32 kind = melee_char(w, e)->base.kind;
    if (!table || (melee_held_item(w, e) && kind != MELEE_FT_MEWTWO && kind != MELEE_FT_FOX)) {   // a held item: the same again
        melee_restart_anim(w, e, x->anim_id);
        return;
    }
    const DataArena *a = world_data(w, SM_GAME_MELEE);
    s32 pick;
    do {
        s32 roll = (s32)rng_gameplay(w, entity_index(w, e), "wait_anim", 100) + 1, sum = 0;
        pick = -1;
        for (u32 i = 0;; i++) {
            const u8 *ws = data_ptr(a, table + 8 * i);
            if (be_s32(ws) == -1) break;
            sum += be_s32(ws + 4);
            if (roll <= sum) { pick = be_s32(ws); break; }
        }
    } while (!(x->anim_id == SM_WAIT1 || x->anim_id == SM_SQUATWAIT) && x->anim_id == pick);
    if (pick >= 0) melee_restart_anim(w, e, pick);
}

static void wait_update(World *w, Entity *e) { idle_anim_end(w, e, melee_char(w, e)->wait_anims); }

// ref: ft_08A1.c:ft_8008A348
static void wait_enter(World *w, Entity *e, f32 blend)
{
    if (e->situation == SM_AIR) melee_land_from_air(w, e);
    melee_change_motion(w, e, MS_WAIT, MF_NONE, 0.0F, 1.0F, blend);
    // ftwaitanim.c:ftCo_8008A698 / ftCo_8008A6D8: holding an item (not a hold kind 2 one), the idle the
    // fighter's animation table has at ftCo_MS_DeadUpFall's index (6)
    Entity *held = melee_held_item(w, e);
    if (held && melee_held_hold_kind(w, held) != 2 && melee_action_length(w, melee_char(w, e), 6) > 0.0F) melee_restart_anim(w, e, 6);
    const MeleeSpecials *sp = melee_specials(w, e);
    if (sp && sp->on_wait) sp->on_wait(w, e);   // (Link's back shield)
}

// --- Walk (ref: ftCo_Walk.c, ftwalkcommon.c) ----------------------------------------------------

// ref: ftWalkCommon_GetWalkType
static s32 walk_type(World *w, Entity *e)
{
    f32 v = sm_absf(GRV(e)), mul = MV_F(e, MV_WALK_ACCEL_MUL);
    if (v >= mul * (CD(w, walk_fast_stick_threshold) * ATTR(w, e, walk_max_vel))) return 2;
    if (v >= mul * (CD(w, walk_middle_animation_stick_threshold) * ATTR(w, e, walk_max_vel))) return 1;
    return 0;
}

static f32 anim_length(const World *w, const Entity *e, s32 anim_id);

// ref: ftWalkCommon_800DFCA4: a walk state of three speeds (msid + type), their cycle lengths and rates
void melee_walk_start(World *w, Entity *e, s32 msid, u32 mflags, f32 anim_start, f32 slow_frame, f32 mid_frame,
                      f32 fast_frame, f32 slow_rate, f32 mid_rate, f32 fast_rate, f32 accel_mul)
{
    MV_F(e, MV_WALK_ACCEL_MUL) = accel_mul;
    melee_change_motion(w, e, msid + walk_type(w, e), mflags, anim_start, 1.0F, 0.0F);
    melee_anim_step(w, e);
    MV_F(e, MV_WALK_X0) = GRV(e);
    MV_I(e, MV_WALK_MSID) = msid;
    MV_F(e, MV_WALK_SLOW_FRAME) = slow_frame;
    MV_F(e, MV_WALK_MIDDLE_FRAME) = mid_frame;
    MV_F(e, MV_WALK_FAST_FRAME) = fast_frame;
    MV_F(e, MV_WALK_SLOW_RATE) = slow_rate;
    MV_F(e, MV_WALK_MIDDLE_RATE) = mid_rate;
    MV_F(e, MV_WALK_FAST_RATE) = fast_rate;
}

// ref: ftCo_Walk_Enter + ftWalkCommon_800DFCA4 (no metal, size or held-item modifiers yet)
static void walk_enter(World *w, Entity *e, f32 anim_start)
{
    melee_walk_start(w, e, MS_WALKSLOW, MF_NONE, anim_start, anim_length(w, e, SM_WALKSLOW),
                     anim_length(w, e, SM_WALKMIDDLE), anim_length(w, e, SM_WALKFAST), ATTR(w, e, slow_walk_max),
                     ATTR(w, e, mid_walk_point), ATTR(w, e, fast_walk_min), 1.0F);
}

// ref: ftWalkCommon_800DFDDC (animation speed follows ground speed)
static void walk_update(World *w, Entity *e)
{
    (void)w;
    f32 v = melee_env_friction_mul(w, e) < 1.0F ? MV_F(e, MV_WALK_X0) : GRV(e), rate = 0.0F;
    if (v * FACING(e) > 0.0F) {
        v = sm_absf(v);
        switch (e->sm.id - MV_I(e, MV_WALK_MSID)) {
        case 0: rate = v / MV_F(e, MV_WALK_SLOW_RATE); break;
        case 1: rate = v / MV_F(e, MV_WALK_MIDDLE_RATE); break;
        case 2: rate = v / MV_F(e, MV_WALK_FAST_RATE); break;
        }
    }
    melee_set_anim_rate(e, rate);
}

static const Gate kWalkGates[] = { gate_catch, gate_special_s, gate_special_hi, gate_special_n, gate_special_lw,
                                   gate_attack_s4, gate_attack_hi4, gate_attack_lw4, gate_attack_s3,
                                   gate_attack_hi3, gate_attack_lw3, gate_attack1, gate_guard, gate_appeal,
                                   gate_jump, gate_dash, gate_squat, gate_wait, NULL };

// ref: ftWalkCommon_800DFEC8: when the speed class changed, the cycle position to carry over (true, *start)
bool melee_walk_switch(World *w, Entity *e, f32 *start)
{
    s32 type = walk_type(w, e), base = MV_I(e, MV_WALK_MSID);
    if (base + type == e->sm.id) return false;
    f32 frame = type == 0 ? MV_F(e, MV_WALK_SLOW_FRAME) : type == 1 ? MV_F(e, MV_WALK_MIDDLE_FRAME) : MV_F(e, MV_WALK_FAST_FRAME);
    f32 end = melee_anim_end(e);
    f32 cur = ANIM_FRAME(e);
    s32 quotient = (s32)(cur / end);
    f32 adjusted = ANIM_FRAME(e) - end * (f32)quotient;
    *start = (f32)(s32)(frame * (adjusted / end));
    return true;
}

// ref: ftCo_Walk_IASA + ftWalkCommon_800DFEC8 (switch walk speed, keeping the cycle's phase)
static void walk_interrupt(World *w, Entity *e)
{
    if (run_gates(w, e, kWalkGates)) return;
    f32 start;
    if (melee_walk_switch(w, e, &start)) walk_enter(w, e, start);
}

// ref: ftWalkCommon_800E0060
static void walk_physics(World *w, Entity *e)
{
    (void)w;
    f32 mul = MV_F(e, MV_WALK_ACCEL_MUL);
    f32 accel = LSX(e) * ATTR(w, e, walk_accel_mul) * mul;
    accel += LSX(e) > 0.0F ? mul * +ATTR(w, e, walk_accel_base) : mul * -ATTR(w, e, walk_accel_base);
    f32 target = LSX(e) * ATTR(w, e, walk_max_vel) * mul;
    if (target != 0.0F) {
        f32 m = GRV(e) / target;
        if (m > 0.0F && m < 1.0F) accel *= (1.0F - m) * CD(w, walk_accel_taper_gain);
    }
    MV_F(e, MV_WALK_X0) = target * CD(w, x440);
    gr_dash_run(w, e, accel, target, ATTR(w, e, ground_friction));
    self_from_ground(w, e);
}

// --- Dash (ref: ftCo_Dash.c) ------------------------------------------------------------------

static void dash_enter(World *w, Entity *e, s32 x4)
{
    CMD_VAR(e, 0) = 0;
    change(w, e, MS_DASH, MF_NONE);
    melee_anim_step(w, e);
    IN(e)->timer_lx = 0xFE;
    f32 init = FACING(e) * ATTR(w, e, dash_initial_velocity);
    MV_F(e, MV_DASH_X0) = (GRV(e) * FACING(e) < 0.0F) ? init : init - GRV(e);
    // ref: ftcommon.c:ftCommon_800804A0
    f32 fm = melee_env_friction_mul(w, e), a = MV_F(e, MV_DASH_X0);
    if (fm < 1.0F) a *= fm;
    GACC2(e) = a;
    MV_I(e, MV_DASH_X4) = x4;
    // rule.trip.chance (research/rules/knobs.md): Brawl's random trip on a dash, a feature Melee lacks (its own is 0, the sentinel too): the
    // fighter goes down as from a hard landing (Melee has no trip motion of its own), drawn from the gameplay RNG only while the rule is on
    f32 tc = sm_rule_f(SM_P_RULE_TRIP_CHANCE, SM_PARAM_GAME_MELEE, (u32)w->tick);
    if (tc > 0.0F && (f32)rng_gameplay(w, entity_index(w, e), "rule.trip", 1000000u) < tc * 1000000.0F) melee_downbound_enter(w, e);
}

static void anim_end_wait(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) wait_enter(w, e, 0.0F);
}

// ref: ftCo_Dash_IASA
static void dash_interrupt(World *w, Entity *e)
{
    f32 frame = ANIM_FRAME(e);
    if (MV_I(e, MV_DASH_X4) != 0 && frame <= CD(w, x44)) {
        if (gate_special_s(w, e)) goto friction;
        if (melee_held_a_throw4(w, e, false)) goto friction;   // ftCo_80094E54 -> ftCo_800957F4
        if (gate_catch_dash(w, e)) return;
        if (gate_attack_s4(w, e)) goto friction;
        if (frame <= CD(w, x48) && melee_gate_roll_held(w, e)) goto friction;   // ftCo_80099264
        goto block_42;
    } else if (frame <= CD(w, x4C)) {
        if (gate_special_s(w, e)) goto friction;
        if (gate_catch_dash(w, e)) return;
        if (gate_attack_dash(w, e)) return;
        if (LSX(e) * FACING(e) < 0.0F && gate_dash(w, e)) goto friction;
        if (gate_guard(w, e)) goto friction;
        goto block_42;
    } else {
        if (gate_catch_dash(w, e)) return;
        if (gate_dash(w, e)) goto friction;
        if (gate_guard(w, e)) goto friction;
        goto block_42;
    }
block_42:
    if (gate_appeal(w, e)) goto friction;
    if (gate_jump_run(w, e)) return;
    if (!CMD_VAR(e, 0)) return;
    if (gate_run(w, e)) return;
    return;
friction : {
    f32 fm = melee_env_friction_mul(w, e);
    f32 t = GRV(e) * CD(w, x54);
    GRV(e) += -t * fm;
}
}

static void dash_physics(World *w, Entity *e)
{
    (void)w;
    if (MV_F(e, MV_DASH_X0) != 0.0F) {
        MV_F(e, MV_DASH_X0) = 0.0F;
    } else {
        f32 accel, target;
        dash_accel_target(w, e, &accel, &target);
        gr_dash_run(w, e, accel, target, ATTR(w, e, ground_friction) * CD(w, run_dash_turn_friction_multiplier));
    }
    self_from_ground(w, e);
}

// --- Run (ref: ftCo_Run.c) --------------------------------------------------------------------

static void run_enter(World *w, Entity *e, f32 x0)
{
    change(w, e, MS_RUN, MF_NONE);
    MV_F(e, MV_RUN_X0) = x0;
    MV_F(e, MV_RUN_X4) = GRV(e);
}

static void run_update(World *w, Entity *e)
{
    (void)w;
    f32 v = melee_env_friction_mul(w, e) < 1.0F ? MV_F(e, MV_RUN_X4) : GRV(e);
    f32 rate = (v * FACING(e) <= 0.0F) ? 0.0F : sm_absf(v) / ATTR(w, e, run_animation_scaling);
    melee_set_anim_rate(e, rate);
    if (MV_F(e, MV_RUN_X0) > 0.0F) MV_F(e, MV_RUN_X0) -= 1.0F;
}

static void run_interrupt(World *w, Entity *e)
{
    if (gate_special_s(w, e) || gate_special_hi(w, e) || gate_special_n(w, e) || gate_special_lw(w, e) ||
        gate_catch_dash(w, e) || gate_attack_dash(w, e) || gate_guard(w, e) || gate_appeal(w, e) ||
        gate_jump_run(w, e))
        return;
    if (MV_F(e, MV_RUN_X0) <= 0.0F && gate_turnrun(w, e)) return;
    if (!(MV_F(e, MV_RUN_X0) <= 0.0F)) return;
    gate_runbrake(w, e);
}

static void run_physics(World *w, Entity *e)
{
    (void)w;
    f32 accel, target;
    dash_accel_target(w, e, &accel, &target);
    if (target != 0.0F) {
        f32 frac = GRV(e) / target;
        if (frac > 0.0F && frac < 1.0F) accel *= (1.0F - frac) * CD(w, run_accel_taper_gain);
    }
    MV_F(e, MV_RUN_X4) = target * CD(w, x440);
    gr_dash_run(w, e, accel, target, ATTR(w, e, ground_friction) * CD(w, run_dash_turn_friction_multiplier));
    self_from_ground(w, e);
}

// --- RunBrake (ref: ftCo_RunBrake.c) ----------------------------------------------------------

static void runbrake_enter(World *w, Entity *e)
{
    CMD_VAR(e, 0) = 0;
    CMD_VAR(e, 1) = 0;
    change(w, e, MS_RUNBRAKE, MF_NONE);
    MV_I(e, MV_RUNBRAKE_X0) = 0;
    MV_F(e, MV_RUNBRAKE_FRAMES) = ATTR(w, e, max_run_brake_frames);
}

static void runbrake_update(World *w, Entity *e)
{
    if (CMD_VAR(e, 1)) {
        f32 max = CD(w, x42C);
        if (!MV_I(e, MV_RUNBRAKE_X0)) {
            if (sm_absf(GRV(e)) >= max) {
                melee_set_anim_rate(e, 0.0F);
                MV_I(e, MV_RUNBRAKE_X0) = 1;
            }
        } else if (sm_absf(GRV(e)) <= max) {
            melee_set_anim_rate(e, 1.0F);
            CMD_VAR(e, 1) = 0;
        }
    }
    if (MV_F(e, MV_RUNBRAKE_FRAMES) != 0.0F) {
        MV_F(e, MV_RUNBRAKE_FRAMES) -= 1.0F;
        if (MV_F(e, MV_RUNBRAKE_FRAMES) < 0.0F) MV_F(e, MV_RUNBRAKE_FRAMES) = 0.0F;
    }
    if (!(melee_anim_remaining(e) && MV_F(e, MV_RUNBRAKE_FRAMES) != 0.0F)) wait_enter(w, e, 0.0F);
}

static void runbrake_interrupt(World *w, Entity *e)
{
    if (gate_jump_run(w, e)) return;
    if (CMD_VAR(e, 0) && gate_turnrun_runbrake(w, e)) return;
    gate_squat(w, e);
}

static void runbrake_physics(World *w, Entity *e)
{
    (void)w;
    gr_deaccel(e, CD(w, run_dash_turn_friction_multiplier) * ATTR(w, e, ground_friction));
    self_from_ground(w, e);
}

// --- Turn (ref: ftCo_Turn.c) ------------------------------------------------------------------

// ref: ftCo_Turn_Enter (Turn_Enter_Basic passes MS_Turn, x8 = 0 and standing_turn_frames)
void melee_turn_start(World *w, Entity *e, s32 msid, u32 mflags, f32 x8, f32 frames_to_turn, f32 anim_start)
{
    MV_I(e, MV_TURN_HAS_TURNED) = 0;
    MV_I(e, MV_TURN_JUST_TURNED) = 0;
    MV_F(e, MV_TURN_FACING_AFTER) = -FACING(e);
    MV_F(e, MV_TURN_FRAMES) = frames_to_turn;
    MV_F(e, MV_TURN_X8) = x8;
    MV_I(e, MV_TURN_BUTTONS) = 0;
    melee_change_motion(w, e, msid, mflags, anim_start, 1.0F, 0.0F);
    melee_anim_step(w, e);
}
static void turn_enter(World *w, Entity *e, f32 x8, f32 frames_to_turn)
{
    melee_turn_start(w, e, MS_TURN, MF_NONE, x8, frames_to_turn, 0.0F);
}

// ref: ftCo_Turn_Enter_Smash (a smash turn turns at once and may become a dash back)
static void turn_enter_smash(World *w, Entity *e)
{
    f32 facing = FACING(e);
    MV_I(e, MV_TURN_HAS_TURNED) = 0;
    MV_I(e, MV_TURN_JUST_TURNED) = 0;
    MV_F(e, MV_TURN_FACING_AFTER) = -FACING(e);
    MV_F(e, MV_TURN_FRAMES) = 0.0F;
    MV_F(e, MV_TURN_X8) = facing;
    MV_I(e, MV_TURN_BUTTONS) = 0;
    change(w, e, MS_TURN, MF_NONE);
    melee_anim_step(w, e);
}

static void flip(Entity *e) { e->posture.facing = -e->posture.facing; }

// ref: ftCo_Turn_Anim_Inner
void melee_turn_anim_inner(Entity *e)
{
    if (MV_F(e, MV_TURN_FRAMES) > 0.0F) {
        MV_F(e, MV_TURN_FRAMES) -= 1.0F;
    } else if (!MV_I(e, MV_TURN_HAS_TURNED)) {
        MV_I(e, MV_TURN_HAS_TURNED) = 1;
        MV_I(e, MV_TURN_JUST_TURNED) = 1;
        flip(e);
    }
}

static void turn_update(World *w, Entity *e)
{
    melee_turn_anim_inner(e);
    anim_end_wait(w, e);
}

// ref: ftCo_Turn.c:fn_800C9C2C (a smash toward the new facing arms the dash back)
static void turn_check_dash(World *w, Entity *e)
{
    if (LSX(e) * MV_F(e, MV_TURN_FACING_AFTER) >= CD(w, dash_smash_stick_threshold) &&
        (s32)IN(e)->timer_lx < CD(w, dash_smash_window))
        MV_F(e, MV_TURN_X8) = MV_F(e, MV_TURN_FACING_AFTER);
}

static void turn_interrupt(World *w, Entity *e)
{
    if (MV_I(e, MV_TURN_JUST_TURNED)) IN(e)->pressed |= (u32)MV_I(e, MV_TURN_BUTTONS);
    if (!MV_I(e, MV_TURN_HAS_TURNED)) {
        flip(e);
        melee_ucf_dashback(w, e, &MV_I(e, MV_TURN_HAS_TURNED), &MV_I(e, MV_TURN_JUST_TURNED));   // UCF 0.84: the dashback
    }
    static const Gate first[] = { gate_special_s, gate_special_lw, gate_special_hi, gate_catch, gate_attack_s4,
                                  gate_attack_hi4, gate_attack_lw4, gate_attack_s3, gate_attack_hi3,
                                  gate_attack_lw3, gate_attack1, NULL };
    if (run_gates(w, e, first)) return;
    if (!MV_I(e, MV_TURN_HAS_TURNED)) flip(e);
    if (gate_guard(w, e) || gate_appeal(w, e) || gate_jump(w, e)) return;
    turn_check_dash(w, e);
    if (MV_I(e, MV_TURN_JUST_TURNED) && MV_F(e, MV_TURN_X8) != 0.0F &&
        LSX(e) * MV_F(e, MV_TURN_FACING_AFTER) >= CD(w, dash_smash_stick_threshold))
        dash_enter(w, e, 0);
    // The game goes on writing Turn's motion vars even after entering Dash (they alias Dash's).
    if (IN(e)->pressed & PAD_A) MV_I(e, MV_TURN_BUTTONS) |= PAD_A;
    if (IN(e)->pressed & PAD_B) MV_I(e, MV_TURN_BUTTONS) |= PAD_B;
    if (MV_I(e, MV_TURN_JUST_TURNED)) MV_I(e, MV_TURN_JUST_TURNED) = 0;
}

// --- TurnRun (ref: ftCo_TurnRun.c) ------------------------------------------------------------

static void turnrun_enter(World *w, Entity *e, f32 anim_start)
{
    CMD_VAR(e, 1) = 0;
    MV_F(e, MV_TURNRUN_ACCEL_MUL) = FACING(e);
    melee_change_motion(w, e, MS_TURNRUN, MF_SKIP_ANIM_VEL, anim_start, 1.0F, 0.0F);
    MV_I(e, MV_TURNRUN_X14) = 0;
}

static void turnrun_update(World *w, Entity *e)
{
    if (CMD_VAR(e, 1) != 0) {
        if (MV_I(e, MV_TURNRUN_X14) == 0) {
            melee_set_anim_rate(e, 0.0F);
            MV_I(e, MV_TURNRUN_X14) = 1;
        } else if (MV_F(e, MV_WALK_MIDDLE_FRAME) * GRV(e) <= 0.01F) {
            // mv.co.walk.middle_anim_frame is mv.co.turnrun.accel_mul (the facing at entry)
            melee_set_anim_rate(e, 1.0F);
            CMD_VAR(e, 1) = 0;
            flip(e);
        }
    }
    if (!melee_anim_remaining(e) && !gate_run_turnrun(w, e)) wait_enter(w, e, 0.0F);
}

static void turnrun_interrupt(World *w, Entity *e) { gate_jump_run(w, e); }

static void turnrun_physics(World *w, Entity *e)
{
    (void)w;
    f32 accel, target, friction = ATTR(w, e, ground_friction) * CD(w, run_dash_turn_friction_multiplier);
    dash_accel_target(w, e, &accel, &target);
    if (target == 0.0F) {
        gr_deaccel(e, friction);
    } else if (MV_F(e, MV_TURNRUN_ACCEL_MUL) * accel < 0.0F) {
        if (accel > 0.0F) {
            if (GRV(e) + accel > target) {
                accel -= friction;
                if (GRV(e) + accel < target) accel = target - GRV(e);
            }
        } else if (GRV(e) + accel < target) {
            accel += friction;
            if (GRV(e) + accel > target) accel = target - GRV(e);
        }
        GACC1(e) = accel;
    } else {
        gr_deaccel(e, friction);
    }
    self_from_ground(w, e);
}

// ref: ftCo_TurnRun_Coll (stop at edges; at one, all velocity stops: ftCommon_8007E2FC)
static void turnrun_map(World *w, Entity *e)
{
    if (!melee_env_ground(w, e, MELEE_GROUND_STOP, 5)) {
        fall_enter(w, e);
        return;
    }
    if (X(e)->env_flags & (MELEE_COLLIDE_LEFT_EDGE | MELEE_COLLIDE_RIGHT_EDGE)) {
        GACC1(e) = GACC2(e) = 0.0F;
        SACC(e) = v3(0.0F, 0.0F, 0.0F);
        GRV(e) = 0.0F;
        SELF(e) = v3(0.0F, 0.0F, 0.0F);
        e->kin.ch[KIN_KNOCKBACK_GROUND].x = 0.0F;
        e->kin.ch[KIN_KNOCKBACK] = v3(0.0F, 0.0F, 0.0F);
        e->kin.ch[KIN_GAME3].x = 0.0F;
        e->kin.ch[KIN_PUSH] = v3(0.0F, 0.0F, 0.0F);
        X(e)->xD4 = v3(0.0F, 0.0F, 0.0F);
    }
}

// --- KneeBend (ref: ftCo_KneeBend.c) ----------------------------------------------------------

static void kneebend_enter(World *w, Entity *e, s32 jump_input)
{
    MV_I(e, MV_KNEEBEND_INPUT) = jump_input;
    MV_I(e, MV_KNEEBEND_SHORT_HOP) = 0;
    change(w, e, MS_KNEEBEND, MF_NONE);
}

static void kneebend_update(World *w, Entity *e)
{
    if (ANIM_FRAME(e) >= ATTR(w, e, jump_startup_time) || !melee_anim_remaining(e)) jump_enter(w, e);
}

static void kneebend_interrupt(World *w, Entity *e)
{
    if (gate_special_hi(w, e) || gate_catch(w, e) || gate_attack_hi4(w, e)) return;
    // ref: ftCo_KneeBend_Check_ShortHop
    s32 in = MV_I(e, MV_KNEEBEND_INPUT);
    if ((!(IN(e)->held[0] & PAD_XY) && in == JUMPINPUT_XY) ||
        (LSY(e) < CD(w, tap_jump_release_threshold) && in == JUMPINPUT_LSTICK) ||
        (IN(e)->cstick[0][1] < CD(w, tap_jump_release_threshold) && in == JUMPINPUT_CSTICK))
        MV_I(e, MV_KNEEBEND_SHORT_HOP) = 1;
}

// --- Jump (ref: ftCo_Jump.c) ------------------------------------------------------------------

// ref: ftCo_800CB110 (takeoff velocity)
static void jump_takeoff(World *w, Entity *e, f32 jump_mul);
void melee_jump_takeoff(World *w, Entity *e, f32 jump_mul) { jump_takeoff(w, e, jump_mul); }
static void jump_takeoff(World *w, Entity *e, f32 jump_mul)
{
    MV_I(e, MV_JUMP_X4) = 0;
    MV_F(e, MV_JUMP_MUL) = jump_mul;
    SELF(e).x *= ATTR(w, e, ground_to_air_jump_momentum_multiplier) * MV_F(e, MV_JUMP_MUL);
    SELF(e).y *= CD(w, x438);
    SELF(e).z = 0.0F;
    f32 h_init = LSX(e) * ATTR(w, e, jump_h_initial_velocity);
    f32 h = MV_F(e, MV_JUMP_MUL) * h_init;
    f32 v = MV_I(e, MV_JUMP_X0) ? ATTR(w, e, hop_v_initial_velocity) * MV_F(e, MV_JUMP_MUL)
                                : ATTR(w, e, jump_v_initial_velocity) * MV_F(e, MV_JUMP_MUL);
    SELF(e).y = v;
    h = SELF(e).x + h;
    f32 hmax = ATTR(w, e, jump_h_max_velocity) * MV_F(e, MV_JUMP_MUL);
    if (sm_absf(h) > hmax) h = h < 0.0F ? -hmax : hmax;
    SELF(e).x = h;
    IN(e)->timer_ly = 0xFE;
}

static void jump_enter(World *w, Entity *e)
{
    melee_to_air(e);
    s32 msid = (LSX(e) * FACING(e)) > -CD(w, x78) ? MS_JUMPF : MS_JUMPB;
    change(w, e, msid, MF_NONE);
    jump_takeoff(w, e, 1.0F);
    X(e)->x2227_b0 = 1;
    // ftCo_800CB110(gobj, true, 1): the jump's voice (FtSFX.x10; the held-item 0x11A isn't simulated)
    melee_sfx_play_track(w, e, melee_sfx_field(w, e, 0x10), 0x7F, 0x40, MSFX_TR_VOICE);
}

static void jump_update(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) fall_enter(w, e);
}

static const Gate kAirGates[] = { gate_special_air, gate_item_throw, gate_item_catch, gate_escape_air, gate_attack_air, NULL };

static void jump_interrupt(World *w, Entity *e)
{
    if (run_gates(w, e, kAirGates)) return;
    if (MV_I(e, MV_JUMP_X4) && (gate_parasol(w, e) || gate_float_start(w, e))) return;
    if (gate_jumpaerial(w, e)) return;
    if (!MV_I(e, MV_JUMP_X4)) return;
    gate_float_continue(w, e);
}

// ref: ftCo_Jump_Phys (no gravity on the takeoff frame)
static void jump_physics(World *w, Entity *e)
{
    if (!MV_I(e, MV_JUMP_X4)) {
        MV_I(e, MV_JUMP_X4) = 1;
        return;
    }
    phys_air(w, e);
}

// --- JumpAerial (ref: ftCo_JumpAerial.c) ------------------------------------------------------

// ref: ftCo_800CBAC4 (a double jump's state, velocity and count)
void melee_jumpaerial_start(World *w, Entity *e, s32 msid, Vec3 vel, bool reset_timer)
{
    melee_change_motion(w, e, msid, MF_SKIP_NAMETAG, 0.0F, 1.0F, 0.0F);
    SELF(e) = vel;
    if (reset_timer) IN(e)->timer_ly = 0xFE;
    e->fighter.jumps_used += 1;
    // ft_80088770 + ft_80088328: the double jump's sound (FtSFX.x14) on 0x2A, cutting the voice
    melee_sfx_play_track(w, e, melee_sfx_field(w, e, 0x14), 0x7F, 0x40, MSFX_TR_2A);
}

// ref: ftCo_JumpAerial_Enter_Basic
static void jumpaerial_enter(World *w, Entity *e)
{
    melee_to_air(e);
    CMD_VAR(e, 0) = 1;
    s32 msid = (LSX(e) * FACING(e)) > -CD(w, x78) ? MS_JUMPAERIALF : MS_JUMPAERIALB;
    Vec3 vel = v3(LSX(e) * ATTR(w, e, air_jump_h_multiplier),
                  ATTR(w, e, jump_v_initial_velocity) * ATTR(w, e, air_jump_v_multiplier), 0.0F);
    melee_jumpaerial_start(w, e, msid, vel, true);
}

static void jumpaerial_update(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) fallaerial_enter(w, e);
}

static void jumpaerial_interrupt(World *w, Entity *e)
{
    if (run_gates(w, e, kAirGates)) return;
    if (gate_float_start(w, e)) return;
    if (gate_jumpaerial(w, e)) return;
    if (CMD_VAR(e, 0) && gate_float_continue(w, e)) return;
    if (!CMD_VAR(e, 0)) return;
    gate_parasol(w, e);
}

// --- Fall / FallAerial (ref: ftCo_Fall.c, ftCo_FallAerial.c) ----------------------------------

static void fall_enter(World *w, Entity *e)
{
    change(w, e, MS_FALL, MF_KEEP_FASTFALL);
    // ref: ftCommon_ClampAirDrift
    f32 max = ATTR(w, e, air_drift_max);
    if (SELF(e).x < -max) SELF(e).x = -max;
    else if (SELF(e).x > max) SELF(e).x = max;
    MV_I(e, MV_FALL_SMID) = SM_FALL;
    MV_F(e, MV_FALL_X4) = 0.0F;
    if (e->situation == SM_GROUND) melee_to_air(e);
}

static void fallaerial_enter(World *w, Entity *e)
{
    change(w, e, MS_FALLAERIAL, MF_NONE);
    MV_I(e, MV_FALL_SMID) = SM_FALLAERIAL;
    MV_F(e, MV_FALL_X4) = 0.0F;
}

// ref: ftCo_Fall_Anim_Inner + ftCo_800CC988: blend in the drift animation (FallF/FallB) by how
// fast the fighter drifts.
static void fall_anim(World *w, Entity *e, s32 neutral, s32 forward, s32 backward)
{
    (void)w;
    f32 frac = SELF(e).x / ATTR(w, e, air_drift_max);
    if (frac > 1.0F) frac = 1.0F;
    else if (frac < -1.0F) frac = -1.0F;
    f32 afrac = sm_absf(frac), target;
    s32 smid;
    if (afrac > CD(w, x444)) {
        smid = (frac * FACING(e) > 0.0F) ? forward : backward;
        target = (afrac - CD(w, x444)) / (1.0F - CD(w, x444));
    } else {
        smid = neutral;
        target = 0.0F;
    }
    f32 *wgt = &MV_F(e, MV_FALL_X4);
    *wgt += CD(w, x448) * (target - *wgt);
    if (*wgt != 0.0F && smid != MV_I(e, MV_FALL_SMID)) {
        melee_anim_target(w, e, smid, ANIM_FRAME(e), 1.0F);
        melee_blend_target(w, e, *wgt, true);
        MV_I(e, MV_FALL_SMID) = smid;
    }
    if (*wgt != 0.0F) melee_blend_target(w, e, *wgt, true);
}

static void fall_update(World *w, Entity *e) { fall_anim(w, e, SM_FALL, SM_FALLF, SM_FALLB); }
static void fallaerial_update(World *w, Entity *e) { fall_anim(w, e, SM_FALLAERIAL, SM_FALLAERIALF, SM_FALLAERIALB); }

// ref: ftCo_Fall_IASA_Inner
static void fall_interrupt(World *w, Entity *e)
{
    if (run_gates(w, e, kAirGates)) return;
    if (gate_parasol(w, e) || gate_float_start(w, e)) return;
    if (gate_jumpaerial(w, e)) return;
    gate_float_continue(w, e);
}

// ref: ftCo_BuryJump_IASA's gates (ftCo_Fall_IASA_Inner's without the parasol and the float): the air specials, the
// items, the air dodge, the aerial attack, the grab and the double jump
bool melee_air_gates_jumpaerial(World *w, Entity *e) { return run_gates(w, e, kAirGates) || gate_jumpaerial(w, e); }

// --- Turbo Mode (World.rules.turbo; Project M's) --------------------------------------------------------------------
// A move that has connected (MeleeHit.turbo_conn, set in Resolve) is left for any action the fighter could start from Wait on the ground
// (ref: ftCo_Wait.c:ftCo_Wait_IASA, kWaitGates: the specials, grab, smashes, tilts, jab, dodge, shield, taunt, jump, dash, crouch, turn, walk) or from
// Fall in the air (ftCo_Fall_IASA_Inner's gates: the air specials, items, air dodge, aerial, grab, double jump; no parasol or float), the first frame out of
// hitlag, with the current pad: the same gates, so every action starts through the normal motion change (which clears the flag; a multi-hit move is
// cancellable from its first connect). Hitstun, knockback and the victim are not touched; landing-lag and other non-attack motions never set the flag.
static u32 s_turbo_cancels;
u32 melee_turbo_cancels(void) { return s_turbo_cancels; }

bool melee_turbo_cancel(World *w, Entity *e)
{
    MeleeExt *x = X(e);
    if (!w->rules.turbo || !x->h.turbo_conn || x->h.in_hitlag) return false;
    if (x->h.turbo_conn == 2 && !(w->rules.turbo & 2)) return false;   // a shield hit: only with the shield bit
    bool went = false;
    if (e->situation == SM_GROUND) went = run_gates(w, e, kWaitGates);
    else if (e->situation == SM_AIR) went = melee_air_gates_jumpaerial(w, e);
    if (went) s_turbo_cancels++;
    return went;
}

// Turbo-always (World.rules.turbo & 4; the timing-test mode): a move (MeleeHit.attack_id: any attack, throw or special in progress) is cancellable at ANY frame,
// from its first, by a NEW action input: a button newly pressed (the frame's `pressed`: a button merely held from before never retriggers; Z counts through
// the A and shoulder it implies), a shoulder trigger newly pressed, or either stick newly leaving its deadzone (a flick, a tilt, a crouch, a jump). The
// action is started by the same gates as Turbo Mode's cancel (Wait's on the ground, Fall's in the air) with the current pad, through the normal motion
// change. Never during hitlag (pass 3 doesn't run interrupts there; presses accumulate and the first free frame takes them). No hit is needed.
static bool turbo_new_input(const MeleeInput *in)
{
    // (the HSD pad bits: Z 1<<4, R 1<<5, L 1<<6, A 1<<8, B 1<<9, X 1<<10, Y 1<<11)
    if (in->pressed & ((1u << 4) | (1u << 5) | (1u << 6) | (1u << 8) | (1u << 9) | (1u << 10) | (1u << 11))) return true;
    if (in->trigger[0] > 0.0F && in->trigger[1] <= 0.0F) return true;
    const f32 dz = 0.3F;
    for (s32 k = 0; k < 2; k++) {
        const f32 (*st)[2] = k ? in->cstick : in->lstick;
        const bool now = sm_absf(st[0][0]) >= dz || sm_absf(st[0][1]) >= dz, before = sm_absf(st[1][0]) >= dz || sm_absf(st[1][1]) >= dz;
        if (now && !before) return true;
    }
    return false;
}

bool melee_turbo_cancel_always(World *w, Entity *e)
{
    MeleeExt *x = X(e);
    if (!(w->rules.turbo & 4) || x->h.in_hitlag || x->h.attack_id <= MOVE_DEFAULT || !turbo_new_input(&x->in)) return false;
    bool went = false;
    if (e->situation == SM_GROUND) went = run_gates(w, e, kWaitGates);
    else if (e->situation == SM_AIR) went = melee_air_gates_jumpaerial(w, e);
    if (went) s_turbo_cancels++;
    return went;
}

// --- Acting out of lag (rule.act.*; the rhythm fight's mode, research/ui/rhythm_fight.md §8) ---------------------------------
// Each rule names a frame of a lag status from which a NEW input (turbo_new_input) leaves it through the gates the status's own IASA runs
// once the lag is over: Wait's on the ground (ftCo_Wait_IASA, kWaitGates), Fall's in the air (ftCo_Fall_IASA_Inner). That is the game's own
// mechanism moved earlier: ftCo_Damage_IASA runs exactly those gates when hitstun ends, ftCo_Landing_IASA when the landing lag is over;
// ftCo_GuardSetOff_IASA, ftCo_EscapeN_IASA, ftCo_PassiveStand_IASA, ftCo_DownStand_IASA and ftCo_Rebound_IASA are empty (the status runs to
// its end). The frame is e->sm.frame (frames since entering the status, hitlag included); never during hitlag (pass 3 doesn't run interrupts
// there). Every rule's default is -1 (the game's own), so with no pack nothing reads past the status test and a new input.
static u32 act_rule(s32 id)
{
    if ((id >= MS_DAMAGEHI1 && id <= MS_DAMAGEFLYROLL) || id == MS_DAMAGEFALL) return SM_P_RULE_ACT_HITSTUN;
    if (id >= MS_GUARDON && id <= MS_GUARDREFLECT) return SM_P_RULE_ACT_SHIELDSTUN;
    if (id == MS_LANDING || id == MS_LANDINGFALLSPECIAL || (id >= MS_LANDINGAIRN && id <= MS_LANDINGAIRLW)) return SM_P_RULE_ACT_LANDING;
    if (id >= MS_ESCAPEF && id <= MS_ESCAPEN) return SM_P_RULE_ACT_DODGE;
    if (id >= MS_DOWNBOUNDU && id <= MS_PASSIVESTANDB && id != MS_DOWNATTACKU && id != MS_DOWNATTACKD) return SM_P_RULE_ACT_GETUP;
    if (id == MS_REBOUNDSTOP || id == MS_REBOUND) return SM_P_RULE_ACT_REBOUND;
    return SM_P_NONE;
}

bool melee_act_window(const World *w, const Entity *e)
{
    const u32 sym = act_rule(e->sm.id);
    if (sym == SM_P_NONE || melee_cext(e)->h.in_hitlag) return false;
    f32 v = sm_rule_f(sym, SM_PARAM_GAME_MELEE, (u32)w->tick), c;
    if (sm_param_committed(&w->params, sym, SM_PARAM_GAME_MELEE, &c)) v = c;   // (the World's own edits, so a read outside a tick agrees)
    return v >= 0.0F && e->sm.frame >= (u32)(s32)(v + 0.5F);
}

bool melee_act_cancel(World *w, Entity *e)
{
    MeleeExt *x = X(e);
    if (act_rule(e->sm.id) == SM_P_NONE || x->h.in_hitlag || !turbo_new_input(&x->in) || !melee_act_window(w, e)) return false;
    bool went = false;
    if (e->situation == SM_GROUND) went = run_gates(w, e, kWaitGates);
    else if (e->situation == SM_AIR) went = melee_air_gates_jumpaerial(w, e);
    if (went) s_turbo_cancels++;
    return went;
}

// --- Landing (ref: ftCo_Landing.c) ------------------------------------------------------------

// ref: ftCo_Landing.c:ftCo_Landing_Enter (with its per-kind resets, melee_specials.h)
void melee_landing_enter_msid(World *w, Entity *e, s32 msid, bool allow_interrupt, u32 mflags, f32 anim_start,
                              f32 anim_speed)
{
    melee_land_from_air(w, e);
    melee_change_motion(w, e, msid, mflags, anim_start, anim_speed, 0.0F);
    MV_I(e, MV_LANDING_ALLOW) = allow_interrupt;
    const MeleeSpecials *sp = melee_specials(w, e);
    if (sp && sp->on_landing) sp->on_landing(w, e, allow_interrupt);
}

// ref: ftCo_Landing_Enter_Basic
static void landing_enter(World *w, Entity *e) { melee_landing_enter_msid(w, e, MS_LANDING, true, MF_NONE, 0.0F, 1.0F); }

// ref: ftCo_LandingFallSpecial_Enter: the lag is the rate at which the Landing animation plays
// (Fighter.x2EC: its length, ftData_80085E50(fp, 0x23))
void melee_landingfallspecial_enter(World *w, Entity *e, bool allow_interrupt, f32 landing_lag)
{
    f32 len = melee_action_length(w, melee_char(w, e), SM_LANDING);
    melee_landing_enter_msid(w, e, MS_LANDINGFALLSPECIAL, allow_interrupt, MF_NONE, 0.0F, (0.1F + len) / landing_lag);
}

static void landing_interrupt(World *w, Entity *e)
{
    f32 lag = ATTR(w, e, normal_landing_lag);
    if (ANIM_FRAME(e) < lag) return;
    if (!MV_I(e, MV_LANDING_ALLOW)) return;
    static const Gate first[] = { gate_special_s, gate_special_hi, gate_special_n, gate_special_lw, gate_catch,
                                  gate_attack_s4, gate_attack_hi4, gate_attack_lw4, gate_attack_s3,
                                  gate_attack_hi3, gate_attack_lw3, gate_attack1, gate_guard, gate_appeal,
                                  gate_jump, gate_dash, NULL };
    if (run_gates(w, e, first)) return;
    if (ANIM_FRAME(e) < ANIM_RATE(e) + lag && gate_squatwait(w, e)) return;
    if (gate_turn(w, e)) return;
    gate_walk(w, e);
}

// --- Squat, SquatWait, SquatRv (ref: ftCo_Squat.c, ftCo_SquatWait.c, ftCo_SquatRv.c) ----------

static void squat_enter(World *w, Entity *e)
{
    change(w, e, MS_SQUAT, MF_NONE);
    melee_anim_step(w, e);
    MV_I(e, MV_SQUAT_X0) = 0;
}

static void squat_update(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) squatwait_enter(w, e, 1u << 15); // Ft_MF_SkipNametagVis
}

static void squat_interrupt(World *w, Entity *e)
{
    static const Gate g[] = { gate_special_s, gate_special_hi, gate_special_n, gate_special_lw, gate_catch,
                              gate_attack_s4, gate_attack_hi4, gate_attack_lw4, gate_attack_s3, gate_attack_hi3,
                              gate_attack_lw3, gate_attack1, gate_guard, gate_appeal, gate_jump, gate_pass, NULL };
    if (run_gates(w, e, g)) return;
    // ftCo_Squat_IASA_inline: a drop through a platform armed by ftCo_80099F9C (gate_pass) comes
    // x470 frames later, if the fighter is still on a platform
    if (MV_I(e, MV_SQUAT_X0) && MV_F(e, MV_SQUAT_X4) != 0.0F) {
        MV_F(e, MV_SQUAT_X4) -= 1.0F;
        if (MV_F(e, MV_SQUAT_X4) == 0.0F && melee_on_platform(w, e)) pass_enter(w, e);
    }
}

// --- Pass: dropping through a platform (ref: ftCo_Pass.c) -------------------------------------------

// ref: ftCo_80099F1C: the stick went down past x464 within x468 frames of crossing it, on a platform
static bool pass_input(World *w, Entity *e)
{
    return LSY(e) <= -CD(w, x464) && (f32)IN(e)->timer_ly < CD(w, x468) && melee_on_platform(w, e);
}

// ref: ftCo_8009A228
static void pass_enter(World *w, Entity *e)
{
    melee_to_air(e);   // ftCommon_8007D5D4
    // ref: ftCommon_ClampAirDrift
    f32 max = ATTR(w, e, air_drift_max);
    if (SELF(e).x < -max) SELF(e).x = -max;
    else if (SELF(e).x > max) SELF(e).x = max;
    SELF(e).y = CD(w, x46C);
    change(w, e, MS_PASS, MF_NONE);
    melee_pass_floor(w, e);   // mpUpdateFloorSkip
    IN(e)->timer_ly = 0xFE;
}

// ref: ftCo_80099F9C (Squat, SquatWait): arm the drop (mv.co.pass: x0 set, x4 = x470 frames); the
// hammer's own drop (ftCo_800C5240) doesn't apply without items
static bool gate_pass(World *w, Entity *e)
{
    if (!MV_I(e, MV_SQUAT_X0) && pass_input(w, e)) {
        MV_I(e, MV_SQUAT_X0) = 1;
        MV_F(e, MV_SQUAT_X4) = CD(w, x470);
        return true;
    }
    return false;
}

// ref: ftCo_8009A080 (GuardOn, Guard, GuardReflect): the shield drop, L or R held
static bool gate_pass_guard(World *w, Entity *e)
{
    // (UCF 0.84 widens the stick test: melee_ucf_sdrop_extended)
    if ((IN(e)->held[0] & ((1u << 5) | (1u << 6))) &&
        (LSY(e) <= -CD(w, x464) || melee_ucf_sdrop_extended(w, e)) && (f32)IN(e)->timer_ly < CD(w, x468) && melee_on_platform(w, e)) {
        pass_enter(w, e);
        return true;
    }
    return false;
}

static void pass_update(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) fall_enter(w, e);
}

// ref: ftCo_Pass_IASA (the item throws aren't simulated: no items)
static void pass_interrupt(World *w, Entity *e)
{
    if (run_gates(w, e, kAirGates)) return;
    gate_jumpaerial(w, e);   // ftCo_800CB870
}

static void squatwait_enter(World *w, Entity *e, u32 flags)
{
    melee_change_motion(w, e, MS_SQUATWAIT, flags, 0.0F, 1.0F, 0.0F);
    const MeleeSpecials *sp = melee_specials(w, e);
    if (sp && sp->on_wait) sp->on_wait(w, e);   // (Link's back shield)
}

static void squatwait_update(World *w, Entity *e) { idle_anim_end(w, e, melee_char(w, e)->squat_wait_anims); }

static void squatwait_interrupt(World *w, Entity *e)
{
    static const Gate g[] = { gate_special_lw, gate_special_hi, gate_attack_s4, gate_attack_hi4, gate_attack_lw4,
                              gate_attack_s3, gate_attack_hi3, gate_attack_lw3, gate_attack1, gate_guard,
                              gate_appeal, gate_jump, gate_pass, gate_dash, gate_squatrv, NULL };
    run_gates(w, e, g);
}

static void squatrv_enter(World *w, Entity *e) { change(w, e, MS_SQUATRV, MF_NONE); }

static void squatrv_interrupt(World *w, Entity *e)
{
    static const Gate g[] = { gate_special_lw, gate_special_hi, gate_attack_s4, gate_attack_hi4, gate_attack_lw4,
                              gate_attack_s3, gate_attack_hi3, gate_attack_lw3, gate_attack1, gate_guard,
                              gate_appeal, gate_jump, gate_walk, NULL };
    run_gates(w, e, g);
}

// --- Ottotto, OttottoWait (teeter, ref: ftCo_Ottotto.c) ---------------------------------------

static void ottotto_enter(World *w, Entity *e)
{
    change(w, e, MS_OTTOTTO, MF_NONE);
    SELF(e) = v3(0.0F, 0.0F, 0.0F);
    GRV(e) = 0.0F;
}

// ref: ftCo_Ottotto.c:ftCo_8009A6B8: and the teeter's sound (FtSFX.x18) on 0x2A, the voice pair cut first
static void ottottowait_enter(World *w, Entity *e)
{
    change(w, e, MS_OTTOTTOWAIT, MF_NONE);
    melee_sfx_play_track(w, e, melee_sfx_field(w, e, 0x18), 127, 64, MSFX_TR_2A);
}

static void ottotto_update(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) ottottowait_enter(w, e);
}

static void ottotto_interrupt(World *w, Entity *e)
{
    static const Gate g[] = { gate_special_s, gate_special_hi, gate_special_n, gate_special_lw, gate_catch,
                              gate_attack_s4, gate_attack_hi4, gate_attack_lw4, gate_attack_s3, gate_attack_hi3,
                              gate_attack_lw3, gate_attack1, gate_guard, gate_appeal, gate_jump, gate_dash,
                              gate_squat, gate_turn, gate_walk_ottotto, NULL };
    run_gates(w, e, g);
}

static void ottotto_map(World *w, Entity *e)
{
    if (!melee_env_ground(w, e, MELEE_GROUND_STOP, 5)) {
        fall_enter(w, e);
        return;
    }
    Vec2 edge;
    if (!melee_env_floor_edge(w, e, e->posture.facing > 0, &edge)) return;
    if (sm_absf(e->posture.pos.x - edge.x) > CD(w, x478) + CD(w, x47C)) wait_enter(w, e, 0.0F);
}

// --- fighter-vs-fighter push (ref: ftcommon.c:ftCommon_8007E0E4, ftCommon_8007DD7C) ----------

// XgRules.jostle_box: the push box other games' bodies meet (the one melee_nudge tests), while grounded,
// alive, out of hitlag and not held, for a player's active fighter.
bool melee_jostle_box(const World *w, const Entity *e, f32 *lo, f32 *hi)
{
    const MeleeExt *x = melee_cext(e);
    if (e->kind != SM_KIND_FIGHTER || e->situation != SM_GROUND || x->h.dead || x->h.victim >= 0 || !player_is_active(w, e)) return false;
    const Vec2 *box = &melee_char(w, e)->push_box;
    f32 c = (f32)e->posture.facing * box->x + (e->posture.pos.x + x->xD4.x);
    *lo = c - box->y;
    *hi = c + box->y;
    return true;
}

// Nana (the sub fighter, ftCommon_8007DFD0) is not spawned yet; the push covers main fighters.
void melee_nudge(World *w, Entity *e)
{
    Vec3 *nudge = &e->kin.ch[KIN_JOSTLE];   // xF8_playerNudgeVel: x along x, z (stored in .z) along z
    *nudge = v3(0.0F, 0.0F, 0.0F);
    if (X(e)->h.dead || X(e)->h.in_hitlag || e->situation != SM_GROUND) return;
    // A player's second fighter (is_sub_fighter: Nana) keeps to its own lane: its z constants, a push
    // off its player's first fighter, and no x push (ftCommon_8007DFD0, the end of 8007E0E4).
    bool sub = !player_is_active(w, e);
    f32 zspeed = sub ? CD(w, x45C) : CD(w, x454), zmax = sub ? CD(w, x460) : CD(w, x458);
    Vec3 me = v3_add(e->posture.pos, X(e)->xD4);           // ftCommon_8007F8B4
    const Vec2 *mybox = &melee_char(w, e)->push_box;
    const Stage *st = world_stage(w);
    if (sub && !X(e)->no_push) {
        // ref: ftcommon.c:ftCommon_8007DFD0 — overlapping the player's entity on a linked floor
        const Entity *m = player_active_c(w, e->fighter.port);
        s32 mine = e->coll.floor_line, theirs = m ? m->coll.floor_line : -1;
        if (m && m->kind == SM_KIND_FIGHTER && m->situation == SM_GROUND &&
            (mine == theirs || (st && mine >= 0 && mine < st->nlines && (theirs == st->lines[mine].next || theirs == st->lines[mine].prev)))) {
            Vec3 them = v3_add(m->posture.pos, melee_cext(m)->xD4);
            const Vec2 *box = &melee_char(w, m)->push_box;
            f32 dx = (mybox->x * FACING(e) + me.x) - ((f32)m->posture.facing * box->x + them.x);
            if (sm_absf(dx) < mybox->y + box->y) nudge->z -= CD(w, x45C);
        }
    }
    bool passed_self = false;
    // x221D_b5 (a ledge option): no push from the others (ftCommon_8007DD7C skipped)
    for (s32 i = 0; i < w->nentities && !X(e)->no_push; i++) {
        Entity *o = &w->entities[i];
        if (o == e || o->kind != SM_KIND_FIGHTER || o->fighter.port == e->fighter.port) {
            passed_self = true;
            continue;
        }
        f32 dx;
        Vec3 them = me;
        if (!entity_peer(o, e)) {
            // another game's body (research/crossgame.md §1.6; one game's other side of a split: none): its extent through the boundary, on this
            // floor or one linked to it (as stage lines of the stage's own)
            XJostle J;
            if (!player_is_active(w, o) || !xg_jostle_other(w, e, o, &J)) continue;
            s32 mine = e->coll.floor_line, key = xg_line_key(w, e->game, mine);
            bool linked = J.floor == key ||
                          (st && mine >= 0 && mine < st->nlines &&
                           (J.floor == xg_line_key(w, e->game, st->lines[mine].next) || J.floor == xg_line_key(w, e->game, st->lines[mine].prev)));
            if (!linked || J.floor < 0) continue;
            dx = (mybox->x * FACING(e) + me.x) - (J.lo + J.hi) * 0.5F;
            if (!(sm_absf(dx) < mybox->y + (J.hi - J.lo) * 0.5F)) continue;
        } else {
            // other players' second fighters push nobody (their is_sub_fighter)
            if (o->situation != SM_GROUND || melee_cext(o)->h.victim >= 0 || !player_is_active(w, o)) continue;
            s32 mine = e->coll.floor_line, theirs = o->coll.floor_line;
            bool linked = mine == theirs ||
                          (st && mine >= 0 && mine < st->nlines && (theirs == st->lines[mine].next || theirs == st->lines[mine].prev));
            if (!linked) continue;
            them = v3_add(o->posture.pos, melee_cext(o)->xD4);
            const Vec2 *box = &melee_char(w, o)->push_box;
            dx = (mybox->x * FACING(e) + me.x) - ((f32)o->posture.facing * box->x + them.x);
            if (!(sm_absf(dx) < mybox->y + box->y)) continue;
        }
        f32 px = CD(w, x450);
        // exactly level, list order decides: the earlier (lower port) goes left; the tiebreak rule
        // may swap the pair (both sides draw the same, so they still part)
        bool left = passed_self != (dx == 0.0F && sm_tiebreak_swap(w, entity_index(w, e), i, SM_TIE_PUSH));
        if (dx != 0.0F) nudge->x += dx < 0.0F ? -px : px;
        else nudge->x += left ? -px : px;
        // (ftCommon_8007DD7C always uses ftCommonData.x454, the main fighters' z speed, even for the sub fighter's call)
        f32 pz = CD(w, x454);
        f32 dz = me.z - them.z;
        if (dz != 0.0F) nudge->z += dz < 0.0F ? -pz : pz;
        else if (dx != 0.0F) nudge->z += dx < 0.0F ? -pz : pz;
        else nudge->z += left ? -pz : pz;
    }
    // Drift back to the plane z = 0, never past it, and stay within zmax of it.
    f32 z = me.z;
    if (nudge->z == 0.0F && z != 0.0F) nudge->z = z < 0.0F ? zspeed : -zspeed;
    if ((nudge->z > 0.0F && z < 0.0F && z + nudge->z >= 0.0F) || (nudge->z < 0.0F && z > 0.0F && z + nudge->z <= 0.0F)) {
        nudge->z = -z;
        z = 0.0F;
    }
    if (z + nudge->z > zmax) nudge->z = zmax - z;
    else if (z + nudge->z < -zmax) nudge->z = -zmax - z;
    if (sub) nudge->x = 0.0F;
}

// --- helpers used above -----------------------------------------------------------------------

// A subaction's animation length (lbAnim_8001E8F8: FigaTree.frames), as Fighter.x2DC..x2E4 cache
// the walk cycles' (ref: fighter.c:Fighter_Create).
static f32 anim_length(const World *w, const Entity *e, s32 anim_id) { return melee_action_length(w, melee_char(w, e), anim_id); }

// --- the table (ref: ftmotionstates.c ftData_MotionStateList) ---------------------------------
#define S(id, name, sm, upd, intr, phys, map) [id] = { { name, id, -1, upd, intr, phys, map }, sm, MOVE_DEFAULT }
static const MeleeStateDef kStates[MS_COUNT] = {
    S(MS_WAIT, "Wait", SM_WAIT1, wait_update, wait_interrupt, phys_ground_friction, coll_teeter),
    S(MS_WALKSLOW, "WalkSlow", SM_WALKSLOW, walk_update, walk_interrupt, walk_physics, coll_teeter),
    S(MS_WALKMIDDLE, "WalkMiddle", SM_WALKMIDDLE, walk_update, walk_interrupt, walk_physics, coll_teeter),
    S(MS_WALKFAST, "WalkFast", SM_WALKFAST, walk_update, walk_interrupt, walk_physics, coll_teeter),
    S(MS_TURN, "Turn", SM_TURN, turn_update, turn_interrupt, phys_ground_friction, coll_run_off),
    S(MS_TURNRUN, "TurnRun", SM_TURNRUN, turnrun_update, turnrun_interrupt, turnrun_physics, turnrun_map),
    S(MS_DASH, "Dash", SM_DASH, anim_end_wait, dash_interrupt, dash_physics, coll_dash),
    S(MS_RUN, "Run", SM_RUN, run_update, run_interrupt, run_physics, coll_dash),
    S(MS_RUNBRAKE, "RunBrake", SM_RUNBRAKE, runbrake_update, runbrake_interrupt, runbrake_physics, coll_teeter),
    S(MS_KNEEBEND, "KneeBend", SM_KNEEBEND, kneebend_update, kneebend_interrupt, phys_ground_friction, coll_run_off),
    S(MS_JUMPF, "JumpF", SM_JUMPF, jump_update, jump_interrupt, jump_physics, coll_air),
    S(MS_JUMPB, "JumpB", SM_JUMPB, jump_update, jump_interrupt, jump_physics, coll_air),
    S(MS_JUMPAERIALF, "JumpAerialF", SM_JUMPAERIALF, jumpaerial_update, jumpaerial_interrupt, phys_air, coll_air),
    S(MS_JUMPAERIALB, "JumpAerialB", SM_JUMPAERIALB, jumpaerial_update, jumpaerial_interrupt, phys_air, coll_air),
    S(MS_FALL, "Fall", SM_FALL, fall_update, fall_interrupt, phys_air, coll_air),
    S(MS_FALLF, "FallF", -1, fall_update, fall_interrupt, phys_air, coll_air),
    S(MS_FALLB, "FallB", -1, fall_update, fall_interrupt, phys_air, coll_air),
    S(MS_FALLAERIAL, "FallAerial", SM_FALLAERIAL, fallaerial_update, fall_interrupt, phys_air, coll_air),
    S(MS_FALLAERIALF, "FallAerialF", SM_FALLAERIALF, fall_update, fall_interrupt, phys_air, coll_air),
    S(MS_FALLAERIALB, "FallAerialB", SM_FALLAERIALB, fall_update, fall_interrupt, phys_air, coll_air),
    S(MS_SQUAT, "Squat", SM_SQUAT, squat_update, squat_interrupt, phys_ground_friction, coll_run_off),
    S(MS_SQUATWAIT, "SquatWait", SM_SQUATWAIT, squatwait_update, squatwait_interrupt, phys_ground_friction, coll_run_off),
    S(MS_SQUATRV, "SquatRv", SM_SQUATRV, anim_end_wait, squatrv_interrupt, phys_ground_friction, coll_run_off),
    S(MS_PASS, "Pass", SM_PASS, pass_update, pass_interrupt, phys_air, melee_multijump_coll),
    S(MS_LANDING, "Landing", SM_LANDING, anim_end_wait, landing_interrupt, phys_ground_friction, coll_teeter),
    S(MS_LANDINGFALLSPECIAL, "LandingFallSpecial", SM_LANDINGFALLSPECIAL, anim_end_wait, landing_interrupt,
      phys_ground_friction, coll_teeter),
    S(MS_OTTOTTO, "Ottotto", SM_OTTOTTO, ottotto_update, ottotto_interrupt, NULL, ottotto_map),
    S(MS_OTTOTTOWAIT, "OttottoWait", SM_OTTOTTOWAIT, NULL, ottotto_interrupt, NULL, ottotto_map),
};
#undef S

const MeleeStateDef *melee_state_def(s32 msid)
{
    if (msid < 0 || msid >= MS_COUNT) return NULL;
    if (kStates[msid].base.name) return &kStates[msid];
    const MeleeStateDef *d = melee_attack_state_def(msid);
    if (!d) d = melee_damage_state_def(msid);
    if (!d) d = melee_guard_state_def(msid);
    if (!d) d = melee_catch_state_def(msid);
    if (!d) d = melee_cliff_state_def(msid);
    if (!d) d = melee_specials_common_state_def(msid);
    if (!d) d = melee_helditem_state_def(msid);
    if (!d) d = melee_rebirth_state_def(msid);
    if (!d) d = melee_entry_state_def(msid);
    return d;
}

// --- what the other state files use -----------------------------------------------------------------

void melee_wait_enter(World *w, Entity *e, f32 blend) { wait_enter(w, e, blend); }

// A hybrid's body entering a free state through its own entry (melee_hybrid.h, research/crossgame.md §19.2).
bool melee_hybrid_enter(World *w, Entity *e, s32 msid)
{
    switch (msid) {
    case MS_WAIT: wait_enter(w, e, 0.0F); return true;
    case MS_OTTOTTO: ottotto_enter(w, e); return true;
    case MS_OTTOTTOWAIT: ottottowait_enter(w, e); return true;
    case MS_FALL: case MS_FALLF: case MS_FALLB: fall_enter(w, e); return true;
    case MS_FALLAERIAL: case MS_FALLAERIALF: case MS_FALLAERIALB: fallaerial_enter(w, e); return true;
    case MS_LANDING: landing_enter(w, e); return true;
    case MS_SQUATWAIT: squatwait_enter(w, e, 1u << 15); return true;
    case MS_RUN: run_enter(w, e, 0.0F); return true;
    case MS_CLIFFCATCH: melee_cliff_catch_enter(w, e); return true;
    default: return false;
    }
}
void melee_wait_anim(World *w, Entity *e) { wait_update(w, e); }
void melee_fall_enter(World *w, Entity *e) { fall_enter(w, e); }
void melee_landing_enter(World *w, Entity *e) { landing_enter(w, e); }
void melee_squatwait_from_attack(World *w, Entity *e) { squatwait_enter(w, e, 1u << 15); }
void melee_wait_interrupt(World *w, Entity *e) { wait_interrupt(w, e); }
void melee_fall_interrupt(World *w, Entity *e) { fall_interrupt(w, e); }
void melee_phys_air(World *w, Entity *e) { phys_air(w, e); }
void melee_phys_ground_friction(World *w, Entity *e) { phys_ground_friction(w, e); }
void melee_self_from_ground(World *w, Entity *e) { self_from_ground(w, e); }
void melee_gr_deaccel(Entity *e, f32 friction) { gr_deaccel(e, friction); }
bool melee_jump_input(World *w, Entity *e) { return jump_input(w, e) != JUMPINPUT_NONE; }
bool melee_gate_jump(World *w, Entity *e) { return gate_jump(w, e); }
bool melee_gate_jump_oos(World *w, Entity *e) { return gate_jump_oos(w, e); }
s32 melee_jump_input_kind(World *w, Entity *e) { return jump_input(w, e); }   // ftCo_Jump_GetInput: JUMPINPUT_*
bool melee_walk_stick(World *w, Entity *e) { return walk_input(w, e); }       // ftWalkCommon_800DFC70
s32 melee_walk_type(World *w, Entity *e) { return walk_type(w, e); }          // ftWalkCommon_GetWalkType
void melee_walk_anim(World *w, Entity *e) { walk_update(w, e); }              // ftWalkCommon_800DFDDC
void melee_walk_phys(World *w, Entity *e) { walk_physics(w, e); }             // ftWalkCommon_800E0060
void melee_jump_phys(World *w, Entity *e) { jump_physics(w, e); }             // ftCo_Jump_Phys_Inner
bool melee_pass_input(World *w, Entity *e) { return pass_input(w, e); }       // ftCo_80099F1C
bool melee_stop_walk_input(World *w, Entity *e) { return gate_wait_check(w, e); }   // ft_8008A1FC
// ref: ftCo_Pass.c:ftCo_8009A184: drop through the platform into the state msid
void melee_pass_enter_as(World *w, Entity *e, s32 msid, u32 mflags, f32 anim_start)
{
    melee_to_air(e);
    f32 max = ATTR(w, e, air_drift_max);
    if (SELF(e).x < -max) SELF(e).x = -max;
    else if (SELF(e).x > max) SELF(e).x = max;
    SELF(e).y = CD(w, x46C);
    melee_change_motion(w, e, msid, mflags, anim_start, 1.0F, 0.0F);
    melee_pass_floor(w, e);   // mpUpdateFloorSkip
    IN(e)->timer_ly = 0xFE;
}
bool melee_gate_pass(World *w, Entity *e) { return gate_pass_guard(w, e); }
bool melee_gate_dash(World *w, Entity *e) { return gate_dash(w, e); }   // ftCo_Dash_CheckInput
bool melee_gate_jumpaerial(World *w, Entity *e) { return gate_jumpaerial(w, e); }
void melee_coll_teeter(World *w, Entity *e) { coll_teeter(w, e); }
void melee_fallaerial_enter(World *w, Entity *e) { fallaerial_enter(w, e); }
void melee_land_cb(World *w, Entity *e) { land_cb(w, e); }
bool melee_land_platforms(const World *w, Entity *e) { return land_platforms(w, e); }
void melee_coll_air(World *w, Entity *e) { coll_air(w, e); }
void melee_self_deaccel(Entity *e, f32 friction) { self_deaccel(e, friction); }
void melee_drift(World *w, Entity *e) { drift(w, e, SELF(e).x); }
void melee_fall_step(Entity *e, f32 gravity, f32 terminal) { fall(e, gravity, terminal); }
bool melee_check_fall_fast(World *w, Entity *e) { return check_fall_fast(w, e); }
void melee_self_accel_to_vel(World *w, Entity *e, f32 vel, f32 accel, f32 target, f32 friction)
{
    self_accel_to_vel(w, e, vel, accel, target, friction);
}
void melee_fall_anim(World *w, Entity *e, s32 neutral, s32 forward, s32 backward) { fall_anim(w, e, neutral, forward, backward); }
void melee_drift_from(World *w, Entity *e, f32 vel) { drift(w, e, vel); }
void melee_jumpaerial_anim(World *w, Entity *e) { jumpaerial_update(w, e); }
void melee_jumpaerial_interrupt(World *w, Entity *e) { jumpaerial_interrupt(w, e); }
bool melee_gate_jumpaerial_held(World *w, Entity *e) { return jumpaerial_gate(w, e, true); }

// ref: ftcommon.c:ftCommon_FallBasic
void melee_fall_basic(World *w, Entity *e) { fall(e, ATTR(w, e, gravity), ATTR(w, e, terminal_velocity)); }

// ref: ftcommon.c:ftCommon_UpdateFacing
void melee_update_facing(Entity *e) { e->posture.facing = LSX(e) >= 0.0F ? 1 : -1; }

// --- helpers the special moves use (melee_game.h) ------------------------------------------------

// ref: mpcoll.c:mpColl_IsOnPlatform (the floor under the fighter is a drop-through platform)
bool melee_on_platform(const World *w, const Entity *e)
{
    (void)w;
    return e->coll.floor_line >= 0 && (e->coll.floor_flags & SM_SURF_PASS);
}

// ref: mplib.c:mpUpdateFloorSkip (the floor is ignored until the fighter is clear of it)
void melee_pass_floor(World *w, Entity *e)
{
    (void)w;
    e->coll.ignore_line = e->coll.floor_line;
}

// ref: ftCo_Pass.c:ftCo_8009A134
bool melee_platform_pass(World *w, Entity *e)
{
    if (!melee_on_platform(w, e)) return false;
    melee_pass_floor(w, e);
    return true;
}

// ref: ftcommon.c:ftCommon_CalcSelfAccel_DeaccelQuickAir
bool melee_self_deaccel_quick_air(World *w, Entity *e)
{
    f32 vel = SELF(e).x;
    if (sm_absf(vel) > ATTR(w, e, air_drift_max)) {
        f32 accel = CD(w, aerial_friction_oob);
        if (sm_absf(accel) >= sm_absf(vel)) accel = -vel;
        else if (vel > 0.0F) accel = -CD(w, aerial_friction_oob);
        SACC(e).x = accel;
        return true;
    }
    f32 accel = ATTR(w, e, aerial_friction);
    if (sm_absf(accel) >= sm_absf(vel)) accel = -vel;
    else if (vel > 0.0F) accel = -ATTR(w, e, aerial_friction);
    SACC(e).x = accel;
    return false;
}

// ref: ftcommon.c:ftCommon_ClampAirDrift
void melee_clamp_air_drift(World *w, Entity *e)
{
    f32 max = ATTR(w, e, air_drift_max);
    if (SELF(e).x < -max) SELF(e).x = -max;
    else if (SELF(e).x > max) SELF(e).x = max;
}

// ref: ftcommon.c:ftCommon_8007D92C (Fall in the air, Wait on the ground)
void melee_idle_enter(World *w, Entity *e)
{
    if (e->situation == SM_AIR) fall_enter(w, e);
    else wait_enter(w, e, 0.0F);
}

void melee_wait_interrupt_moves(World *w, Entity *e)
{
    static const Gate g[] = { gate_jump, gate_dash, gate_squat, gate_turn, gate_walk, NULL };
    run_gates(w, e, g);
}

// ref: ft_084E.c:ft_80084EEC (gravity, and air friction instead of drift: hitstun)
void melee_phys_air_hitstun(World *w, Entity *e)
{
    fall(e, ATTR(w, e, gravity), ATTR(w, e, terminal_velocity));
    self_deaccel(e, ATTR(w, e, aerial_friction));
}

// ref: ftcommon.c:ftCommon_8007E2FC
void melee_stop_velocities(Entity *e)
{
    Kinetics *k = &e->kin;
    k->ch[KIN_GAME2].x = k->ch[KIN_GAME2].y = 0.0F;   // ground_accel_1 / 2
    k->ch[KIN_GAME1] = v3(0.0F, 0.0F, 0.0F);          // self_accel
    GRV(e) = 0.0F;
    SELF(e) = v3(0.0F, 0.0F, 0.0F);
    k->ch[KIN_KNOCKBACK_GROUND].x = 0.0F;
    k->ch[KIN_KNOCKBACK] = v3(0.0F, 0.0F, 0.0F);
    k->ch[KIN_GAME3].x = 0.0F;
    k->ch[KIN_PUSH] = v3(0.0F, 0.0F, 0.0F);
    X(e)->xD4 = v3(0.0F, 0.0F, 0.0F);
}

// The no-entrance start (ref: fighter.c:Fighter_Spawn then ftCommon_8007D92C): Fall in the air,
// Wait on the ground.
void melee_states_spawn(World *w, Entity *e)
{
    if (e->situation == SM_AIR) fall_enter(w, e);
    else wait_enter(w, e, 0.0F);
}

// --- split matches (melee_split.c, research/crossgame.md §18.3) ----------------------------------

// A twin waking in its squat with n frames left: a stick jump while the stick is up and no X/Y is held, else an X/Y
// jump (kneebend_interrupt makes it a short hop while X/Y isn't held, as for any; tap jump off: always X/Y).
void melee_kneebend_split(World *w, Entity *e, s32 n)
{
    const InputRaw *in = &e->input.raw;
    bool xy = (in->buttons & (SM_BTN_X | SM_BTN_Y)) != 0;
    bool lstick = !xy && (f32)in->stick_y / 80.0F >= CD(w, tap_jump_release_threshold) && melee_tap_jump(w, e);
    kneebend_enter(w, e, lstick ? JUMPINPUT_LSTICK : JUMPINPUT_XY);
    melee_split_anim_left(e, ATTR(w, e, jump_startup_time), n);
}

// Landing's interrupt allowed (its MV), and a landing entered on the twin's floor (it stands there already).
bool melee_landing_allowed(const Entity *e) { return *(const s32 *)&e->sm.vars[MV_LANDING_ALLOW] != 0; }
void melee_landing_split(World *w, Entity *e, s32 msid, bool allow)
{
    melee_change_motion(w, e, msid, MF_NONE, 0.0F, 1.0F, 0.0F);
    MV_I(e, MV_LANDING_ALLOW) = allow;
}
