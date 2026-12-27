// ssb64_states.c — SSB64's common states for the movement and stage-collision aspects
// (DESIGN §5 steps 1-2): ground and air movement, drop-through (Pass), the ledge family
// (Cliff*), ceiling bonks (StopCeil) and the ledge auto-release (DamageFall).
//
// Each state follows the decomp's status of the same name as a specification (`// ref:`), and
// is expressed with the core's pieces: kinetic channels, the script flag channel, the env
// wrappers, and ordered gates for interrupts (ARCHITECTURE §2.4).
//
// The gates for attacks, grabs, shields and rolls come with their states (ssb64_attack.c,
// ssb64_guard.c). Gates for actions outside the implemented aspects (specials, taunts, pipes,
// item throws) are declared and return false until their aspect lands.
#include <string.h>

#include "ssb64_effect.h"
#include "ssb64_env.h"
#include "ssb64_game.h"
#include "ssb64_math.h"
#include "ssb64_sound.h"
#include "ssb64_item.h"
#include "ssb64_states.h"
#include "ssb64_tmpl.h"

// --- constants (ref: src/ft/ftcommon.h, src/ft/ftphysics.h, src/mp/mpcollision.c) ----------
#define WALKFAST_STICK_RANGE_MIN 62
#define WALKMIDDLE_STICK_RANGE_MIN 26
#define TURN_STICK_RANGE_MIN (-20)
#define DASH_BUFFER_TICS_MAX 3
#define DASH_STICK_RANGE_MIN 56
#define DASH_DECELERATE_BEGIN 7.0F
#define RUN_STICK_RANGE_MIN 50
#define TURNRUN_STICK_RANGE_MIN (-30)
#define KNEEBEND_BUFFER_TICS_MAX 3
#define KNEEBEND_JUMP_F_OR_B_RANGE (-10)
#define KNEEBEND_RUN_STICK_RANGE_MIN 44
#define KNEEBEND_STICK_RANGE_MIN 53
#define KNEEBEND_BUTTON_SHORT_FORCE 9.0F
#define KNEEBEND_BUTTON_LONG_FORCE 17.0F
#define KNEEBEND_BUTTON_SHORT_MIN 36.0F
#define KNEEBEND_BUTTON_LONG_MIN 63.0F
#define KNEEBEND_BUTTON_HEIGHT_CLAMP 77.0F
#define KNEEBEND_SHORTHOP_FRAMES 3.0F
#define JUMPAERIAL_F_OR_B_RANGE (-10)
#define JUMPAERIAL_STICK_RANGE_MIN 53
#define FASTFALL_STICK_RANGE_MIN (-53)
#define FASTFALL_BUFFER_TICS_MAX 4
#define SQUAT_STICK_RANGE_MIN (-53)
#define SQUAT_BUFFER_TICS_MAX 4
#define LANDING_INTERRUPT_BEGIN 4.0F
#define LANDING_HEAVY_ANIM_SPEED 0.5F
#define LANDING_LIGHT_ANIM_SPEED 1.0F
#define ATTACKAIR_SKIPLANDING_VEL_Y_MAX (-20.0F)
#define OTTOTTO_WALK_DIST_X_MIN 60.0F
#define OTTOTTO_WALK_STICK_RANGE_MIN 60
#define AIRDRIFT_CLAMP_RANGE_MIN 8
#define PASS_STICK_RANGE_MIN (-53)
#define PASS_BUFFER_TICS_MAX 4
#define SQUAT_PASS_WAIT 3
#define CLIFF_CATCH_WAIT 30
#define CLIFF_DAMAGE_HIGH 100
#define CLIFF_FALL_WAIT_DAMAGE_HIGH 480
#define CLIFF_FALL_WAIT_DAMAGE_LOW 1080
#define CLIFF_MOTION_STICK_RANGE_MIN 20
#define CLIFF_CLIMB_EDGE_INSET 5.0F     // ref: ftCommonCliffCommon2UpdateCollData
#define CLIFF_RELEASE_PAD_X 30.0F       // ref: ftCommonCliffCommonProcDamage
#define ZTRIGLAST_TICS_MAX 65536        // ref: FTINPUT_ZTRIGLAST_TICS_MAX
#define STICKBUFFER_TICS_MAX 254
#define CONTROLLER_RANGE_MAX 80.0F
#define BTN_C (SM_BTN_CU | SM_BTN_CD | SM_BTN_CL | SM_BTN_CR)
enum { INPUT_NONE, INPUT_STICK, INPUT_BUTTON };

// ref: src/mp/mpcollision.c dMPCollisionMaterialFrictions, indexed by the floor's material
static const f32 kMaterialFriction[16] = { 4.0F, 3.0F, 3.0F, 1.0F, 2.0F, 2.0F, 4.0F, 4.0F,
                                           4.0F, 4.0F, 4.0F, 4.0F, 4.0F, 4.0F, 4.0F, 4.0F };

// Per-status variables (ref: src/ft/ftcommon.h ftCommon*StatusVars), in StateMachine.vars.
typedef struct TurnVars { s32 is_allow_turn_direction, is_disable_sa_interrupts, button_mask, lr_dash, lr_turn, attacks4_buffer; } TurnVars;
typedef struct KneeBendVars { f32 anim_frame; s32 jump_force, input_source, is_shorthop; } KneeBendVars;
typedef struct JumpAerialVars { s32 turn_tics; f32 drift, vel_x; } JumpAerialVars;   // drift, vel_x: Ness's
typedef struct SquatVars { s32 is_allow_pass, pass_wait, unk_0x8; } SquatVars;
typedef struct LandingVars { s32 is_allow_interrupt; } LandingVars;
typedef struct CliffWaitVars { s32 is_allow_interrupt, fall_wait; } CliffWaitVars;
// status_id is a cliff action kind (CLIFF_* below); cliff_id the ledge's floor line.
typedef struct CliffMotionVars { s32 status_id, cliff_id; } CliffMotionVars;
// ref: src/ft/ftcommon.h ftCommonCliffStatusKind
enum { CLIFF_CLIMB_QUICK, CLIFF_ATTACK_QUICK, CLIFF_ESCAPE_QUICK, CLIFF_CLIMB_SLOW, CLIFF_ATTACK_SLOW, CLIFF_ESCAPE_SLOW };
#define VARS(e, T) ((T *)(e)->sm.vars)

// --- shorthand -------------------------------------------------------------------------------
#define LR(e) ((e)->posture.facing)
#define STICK_X(e) ((e)->input.stick_x)
#define STICK_Y(e) ((e)->input.stick_y)
#define VEL_AIR(e) ((e)->kin.ch[KIN_SELF])
#define VEL_GROUND(e) ((e)->kin.ch[KIN_SELF_GROUND])
#define ANIM_FRAME(e) (ssb64_ext(e)->anim_frame)
#define ANIM_SPEED(e) (ssb64_ext(e)->anim_speed)
#define FLAG(e, i) ((e)->sm.script_flags[i])
static inline s32 iabs(s32 v) { return v < 0 ? -v : v; }
static inline Vec2 v2(f32 x, f32 y) { Vec2 r = { x, y }; return r; }
static void set(World *w, Entity *e, s32 st) { ssb64_set_status(w, e, st, 0.0F, 1.0F, SSB64_PRESERVE_NONE); }

// --- physics helpers (ref: src/ft/ftphysics.c) ------------------------------------------------

// ref: ftPhysicsSetGroundVelTransferAir
static void ground_transfer_air(Entity *e)
{
    Vec2 n = e->coll.floor_normal;
    Vec3 *va = &VEL_AIR(e), vg = VEL_GROUND(e);
    Vec3 jost = e->kin.ch[KIN_JOSTLE];
    f32 z = e->posture.pos.z;
    va->x = ((LR(e) * n.y * vg.x) + jost.x);
    va->y = (LR(e) * -n.x * vg.x);
    va->z = jost.z;
    if (((jost.z > 0.0F) && (z < 0.0F) && ((z + va->z) > 0.0F)) || ((va->z < 0.0F) && (z > 0.0F) && ((z + va->z) < 0.0F)))
        va->z = -z;
    if ((va->z > 0.0F) && ((z + va->z) > 60.0F)) va->z = (60.0F - z);
    else if ((va->z < 0.0F) && ((z + va->z) < -60.0F)) va->z = (-60.0F - z);
    va->z += vg.z;
}

// ref: ftPhysicsSetGroundVelFriction
static void ground_friction(Entity *e, f32 friction)
{
    f32 *v = &VEL_GROUND(e).x;
    if (*v < 0.0F) { *v += friction; if (*v > 0.0F) *v = 0.0F; }
    else { *v -= friction; if (*v < 0.0F) *v = 0.0F; }
}

// ref: ftPhysicsSetGroundVelAbsStickRange
static void ground_abs_stick(Entity *e, f32 vel, f32 friction)
{
    f32 v = iabs(STICK_X(e)) * vel;
    f32 *g = &VEL_GROUND(e).x;
    if (*g < v) *g = v;
    else { *g -= friction; if (*g < v) *g = v; }
}

// ref: ftPhysicsApplyGroundVelFriction
static void phys_ground_friction(World *w, Entity *e)
{
    (void)w;
    u32 mat = e->coll.floor_material;
    ground_friction(e, kMaterialFriction[mat & 15] * ATTR(w, e, traction));
    ground_transfer_air(e);
}

// ref: ftPhysicsApplyGroundVelTransferAir
static void phys_ground_transfer(World *w, Entity *e) { (void)w; ground_transfer_air(e); }

// ref: ftPhysicsApplyGroundVelTransN
static void phys_ground_transn(World *w, Entity *e)
{
    (void)w;
    SSB64Ext *x = ssb64_ext(e);
    f32 scale = e->posture.scale;
    VEL_GROUND(e).x = ((x->transn.z - x->anim_vel.z) * scale);
    VEL_GROUND(e).z = ((x->transn.x - x->anim_vel.x) * -LR(e) * scale);
    if ((LR(e) * e->posture.rot.y) < 0.0F) {
        VEL_GROUND(e).x = -VEL_GROUND(e).x;
        VEL_GROUND(e).z = -VEL_GROUND(e).z;
    }
    ground_transfer_air(e);
}

// ref: ftPhysicsApplyGravityClampTVel / ApplyFastFall / CheckSetFastFall
static void gravity(Entity *e, f32 g, f32 tvel)
{
    VEL_AIR(e).y -= g;
    if (VEL_AIR(e).y < -tvel) VEL_AIR(e).y = -tvel;
}

static void check_set_fastfall(Entity *e)
{
    SSB64Ext *x = ssb64_ext(e);
    if (!e->fighter.fastfall && (VEL_AIR(e).y < 0.0F) && (STICK_Y(e) <= FASTFALL_STICK_RANGE_MIN) &&
        (x->tap_stick_y < FASTFALL_BUFFER_TICS_MAX)) {
        e->fighter.fastfall = true;
        x->tap_stick_y = STICKBUFFER_TICS_MAX;
    }
}

// ref: ftPhysicsCheckClampAirVelXDec
static bool air_x_dec(Entity *e, f32 clamp)
{
    f32 *v = &VEL_AIR(e).x;
    if (sm_absf(*v) > clamp) {
        *v += ((*v >= 0.0F) ? -1.0F : 1.0F);
        if (sm_absf(*v) < clamp) *v = (*v >= 0.0F) ? clamp : -clamp;
        return true;
    }
    return false;
}

// ref: ftPhysicsClampAirVelXStickRange
static void air_x_stick(Entity *e, s32 min, f32 vel, f32 clamp)
{
    if (iabs(STICK_X(e)) >= min) {
        VEL_AIR(e).x += (STICK_X(e) * vel);
        if (VEL_AIR(e).x < -clamp) VEL_AIR(e).x = -clamp;
        else if (VEL_AIR(e).x > clamp) VEL_AIR(e).x = clamp;
    }
}

// ref: ftPhysicsGetAirVelTransN (with ftPhysicsApplyAirVelTransNAll's order: z -> x, y, x -> z)
Vec3 ssb64s_air_vel_transn(const Entity *e)
{
    const SSB64Ext *x = (const SSB64Ext *)e->game_ext;
    f32 scale = e->posture.scale;
    f32 az = (x->transn.z - x->anim_vel.z) * (f32)LR(e) * scale;
    f32 ay = (x->transn.y - x->anim_vel.y) * scale;
    f32 c = __cosf(x->transn_rot_z), s = __sinf(x->transn_rot_z);
    return v3((az * c) - (ay * s), (az * s) + (ay * c), (x->transn.x - x->anim_vel.x) * -(f32)LR(e) * scale);
}

// ref: ftPhysicsApplyAirVelXFriction
static void air_x_friction(Entity *e, f32 f)
{
    f32 *v = &VEL_AIR(e).x;
    if (*v < 0.0F) { *v += f; if (*v >= 0.0F) *v = 0.0F; }
    else { *v -= f; if (*v <= 0.0F) *v = 0.0F; }
}

// ref: ftPhysicsApplyAirVelDriftFastFall
static void phys_air_drift_fastfall(World *w, Entity *e)
{
    (void)w;
    check_set_fastfall(e);
    if (e->fighter.fastfall) VEL_AIR(e).y = -ATTR(w, e, tvel_fast);
    else gravity(e, ATTR(w, e, gravity), ATTR(w, e, tvel_base));
    if (!air_x_dec(e, ATTR(w, e, air_speed_max_x))) {
        air_x_stick(e, AIRDRIFT_CLAMP_RANGE_MIN, ATTR(w, e, air_accel), ATTR(w, e, air_speed_max_x));
        air_x_friction(e, ATTR(w, e, air_friction));
    }
}

// --- ground/air switches (ref: src/mp/mpcommon.c) --------------------------------------------

// ref: mpCommonSetFighterGround
static void set_ground(Entity *e)
{
    VEL_GROUND(e).x = VEL_AIR(e).x * LR(e);
    e->situation = SM_GROUND;
    e->fighter.jumps_used = 0;
}

// ref: mpCommonSetFighterAir
static void set_air(Entity *e)
{
    e->situation = SM_AIR;
    VEL_AIR(e).z = e->posture.pos.z = 0.0F;
    e->fighter.jumps_used = 1;
}

// --- forward declarations of state entries ---------------------------------------------------
static void wait_set(World *w, Entity *e);
static void walk_set_param(World *w, Entity *e, f32 frame_begin);
static void dash_set(World *w, Entity *e, u32 flag);
static void run_set(World *w, Entity *e);
static void runbrake_set(World *w, Entity *e, u32 flag);
static void turn_set(World *w, Entity *e, s32 lr_dash);
static void turnrun_set(World *w, Entity *e);
static void kneebend_set(World *w, Entity *e, s32 input_source);
static void jump_set(World *w, Entity *e);
static void jumpaerial_set(World *w, Entity *e, s32 input_source);
static void fall_set(World *w, Entity *e);
static void squat_set_nopass(World *w, Entity *e);
static void squatwait_set(World *w, Entity *e, bool nopass);
static void squatrv_set(World *w, Entity *e);
static void landing_set(World *w, Entity *e);
static void ottotto_set(World *w, Entity *e);
static void ottottowait_set(World *w, Entity *e);
static void squat_set_pass(World *w, Entity *e);
static void cliffcatch_set(World *w, Entity *e);
static void stopceil_set(World *w, Entity *e);

// --- map callbacks (ref: src/mp/mpcommon.c) ---------------------------------------------------

// ref: mpCommonProcFighterOnCliffEdge
static void map_on_cliff_edge(World *w, Entity *e)
{
    if (!ssb64_env_ground(w, e, SM_EDGE_TEETER)) {
        if (e->coll.mask_stat & SM_COLL_FLOOREDGE) ottotto_set(w, e);
        else fall_set(w, e);
    }
}

// ref: mpCommonSetFighterFallOnGroundBreak
static void map_fall_on_ground_break(World *w, Entity *e)
{
    if (!ssb64_env_ground(w, e, SM_EDGE_RUN_OFF)) fall_set(w, e);
}

// ref: mpCommonSetFighterWaitOrLanding
static void wait_or_landing(World *w, Entity *e)
{
    if (VEL_AIR(e).y > ATTACKAIR_SKIPLANDING_VEL_Y_MAX) wait_set(w, e);
    else landing_set(w, e);
}

// The ledge probe runs only outside the regrab lockout (ref: mpCommonRunFighterSpecialCollisions).
static u32 cliff_flag(Entity *e) { return ssb64_ext(e)->cliffcatch_wait == 0 ? SM_AIR_ALLOW_CLIFF : 0; }

// ref: mpCommonProcFighterCliffFloorCeil (mpCommonCheckFighterCeilHeavyCliff:
// MAP_PROC_TYPE_CEILHEAVY | MAP_PROC_TYPE_CLIFF). A ledge beats a landing beats a bonk.
static void map_cliff_floor_ceil(World *w, Entity *e)
{
    u32 ev = ssb64_env_air(w, e, SM_AIR_CEIL_HEAVY | cliff_flag(e));
    if (ev & SM_ENV_CLIFF) cliffcatch_set(w, e);
    else if (ev & SM_ENV_LANDED) wait_or_landing(w, e);
    else if (ev & SM_ENV_CEIL_HEAVY) stopceil_set(w, e);
}

// --- gates (interrupt checks) ----------------------------------------------------------------
// Specials: the common checks, then the fighter's own entry (ssb64_states.h). A fighter whose
// special isn't implemented yet passes (as every fighter did before the specials).
#define SPECIALN_TURN_STICK_RANGE_MIN (-20)
#define SPECIALHI_STICK_RANGE_MIN 40
#define SPECIALLW_STICK_RANGE_MIN (-40)

static bool special_entry(World *w, Entity *e, s32 which, bool enter)
{
    switch (ssb64_char(w, e)->base.kind) {
    case 0:   // nFTKindMario
    case 4:   // nFTKindLuigi (the game runs Mario's code for him)
        return ssb64_mario_special(w, e, which, enter);
    case 1:   // nFTKindFox
        if (ssb64_fox_special(w, e, which, enter)) return true;
        return ssb64_tmpl_special(w, e, which, enter);   // his up special (approximate)
    case 2:   // nFTKindDonkey
        return ssb64_donkey_special(w, e, which, enter);   // all three hand-ported (no air down special)
    case 3:   // nFTKindSamus
        return ssb64_samus_special(w, e, which, enter);   // all three hand-ported
    case 11:  // nFTKindNess
        return ssb64_ness_special(w, e, which, enter);   // all three hand-ported
    case 5:   // nFTKindLink (all three hand-ported)
        return ssb64_link_special(w, e, which, enter);
    case 9:   // nFTKindPikachu (all three hand-ported)
        if (ssb64_pikachu_special(w, e, which, enter)) return true;
        return false;
    case 6:   // nFTKindYoshi
        return ssb64_yoshi_special(w, e, which, enter);   // all three hand-ported
    case 7:   // nFTKindCaptain (all three hand-ported)
        return ssb64_captain_special(w, e, which, enter);
    case 10:  // nFTKindPurin (all three hand-ported)
        return ssb64_purin_special(w, e, which, enter);
    case 8:   // nFTKindKirby
        return ssb64_kirby_special(w, e, which, enter);
    default: return ssb64_tmpl_special(w, e, which, enter);   // approximate (ssb64_ft_tmpl.c)
    }
}

// ref: ftParamSetStickLR
static void set_stick_lr(Entity *e) { LR(e) = (STICK_X(e) >= 0) ? +1 : -1; }

// ref: ftcommonspecialn.c ftCommonSpecialNCheckInterruptCommon
static bool gate_special_n(World *w, Entity *e)
{
    if (!(e->input.tap & SM_BTN_B) || !FTAttributes_is_have_specialn(ssb64_attr(w, e))) return false;
    if (!((STICK_Y(e) < SPECIALHI_STICK_RANGE_MIN) && (STICK_Y(e) > SPECIALLW_STICK_RANGE_MIN))) return false;
    if (!special_entry(w, e, SSB64_SPECIAL_N, false)) return false;
    if ((STICK_X(e) * LR(e)) < SPECIALN_TURN_STICK_RANGE_MIN) set_stick_lr(e);
    return special_entry(w, e, SSB64_SPECIAL_N, true);
}

// ref: ftcommonspecialhi.c ftCommonSpecialHiCheckInterruptCommon
static bool gate_special_hi(World *w, Entity *e)
{
    if (!(e->input.tap & SM_BTN_B) || !FTAttributes_is_have_specialhi(ssb64_attr(w, e)) ||
        (STICK_Y(e) < SPECIALHI_STICK_RANGE_MIN))
        return false;
    return special_entry(w, e, SSB64_SPECIAL_HI, true);
}

// ref: ftcommonspeciallw.c ftCommonSpecialLwCheckInterruptCommon
static bool gate_special_lw(World *w, Entity *e)
{
    if (!(e->input.tap & SM_BTN_B) || !FTAttributes_is_have_speciallw(ssb64_attr(w, e)) ||
        (STICK_Y(e) > SPECIALLW_STICK_RANGE_MIN))
        return false;
    return special_entry(w, e, SSB64_SPECIAL_LW, true);
}

// ref: ftcommonspecialair.c ftCommonSpecialAirCheckInterruptCommon (none with the hammer)
static bool gate_special_air(World *w, Entity *e)
{
    if (!(e->input.tap & SM_BTN_B) || ssb64_hammer_held(w, e)) return false;
    DataPtr a = ssb64_attr(w, e);
    if (STICK_Y(e) >= SPECIALHI_STICK_RANGE_MIN)
        return FTAttributes_is_have_specialairhi(a) && special_entry(w, e, SSB64_SPECIAL_AIR_HI, true);
    if (STICK_Y(e) <= SPECIALLW_STICK_RANGE_MIN)
        return FTAttributes_is_have_specialairlw(a) && special_entry(w, e, SSB64_SPECIAL_AIR_LW, true);
    if (!FTAttributes_is_have_specialairn(a) || !special_entry(w, e, SSB64_SPECIAL_AIR_N, false)) return false;
    if ((STICK_X(e) * LR(e)) < SPECIALN_TURN_STICK_RANGE_MIN) set_stick_lr(e);
    return special_entry(w, e, SSB64_SPECIAL_AIR_N, true);
}
// Pipes (Mushroom Kingdom) and item-dependent branches: false until their aspects land.
static bool gate_dokan(World *w, Entity *e) { (void)w; (void)e; return false; }
// Attacks, grabs, shield and taunts: with their states (ssb64_attack.c, ssb64_guard.c).
static bool gate_catch(World *w, Entity *e) { return ssb64_gate_catch(w, e); }
static bool gate_attack_s4(World *w, Entity *e) { return ssb64_gate_attack_s4(w, e); }
static bool gate_attack_hi4(World *w, Entity *e) { return ssb64_gate_attack_hi4(w, e); }
static bool gate_attack_lw4(World *w, Entity *e) { return ssb64_gate_attack_lw4(w, e); }
static bool gate_attack_s3(World *w, Entity *e) { return ssb64_gate_attack_s3(w, e); }
static bool gate_attack_hi3(World *w, Entity *e) { return ssb64_gate_attack_hi3(w, e); }
static bool gate_attack_lw3(World *w, Entity *e) { return ssb64_gate_attack_lw3(w, e); }
static bool gate_attack1(World *w, Entity *e) { return ssb64_gate_attack1(w, e); }
static bool gate_attack_dash(World *w, Entity *e) { return ssb64_gate_attack_dash(w, e); }
static bool gate_attack_air(World *w, Entity *e) { return ssb64_gate_attack_air(w, e); }
static bool gate_guard_on(World *w, Entity *e) { return ssb64_gate_guard_on(w, e); }
static bool gate_appeal(World *w, Entity *e) { return ssb64_gate_appeal(w, e); }

// ref: ftCommonWaitCheckInterruptCommon
static bool gate_wait(World *w, Entity *e)
{
    if (((STICK_X(e) * LR(e)) < 0) || (iabs(STICK_X(e)) < 8)) { wait_set(w, e); return true; }
    return false;
}

// ref: ftCommonWalkCheckInterruptCommon
static bool gate_walk(World *w, Entity *e)
{
    if ((STICK_X(e) * LR(e)) >= 8) { walk_set_param(w, e, 0.0F); return true; }
    return false;
}

// ref: ftCommonDashCheckInterruptCommon
static bool gate_dash(World *w, Entity *e)
{
    SSB64Ext *x = ssb64_ext(e);
    if ((iabs(STICK_X(e)) >= DASH_STICK_RANGE_MIN) && (x->tap_stick_x < DASH_BUFFER_TICS_MAX)) {
        if ((STICK_X(e) * LR(e)) < 0) { turn_set(w, e, -LR(e)); return true; }
        LR(e) = (STICK_X(e) >= 0) ? +1 : -1; // ref: ftParamSetStickLR
        dash_set(w, e, 1);
        return true;
    }
    return false;
}

// ref: ftCommonTurnCheckInterruptCommon
static bool gate_turn(World *w, Entity *e)
{
    if ((STICK_X(e) * LR(e)) <= TURN_STICK_RANGE_MIN) { turn_set(w, e, 0); return true; }
    return false;
}

// Tap jump (the player's option SM_INF_TAP_JUMP, on as the game ships it; research/ui/controls_plan.md §3): off, the stick
// up never jumps (ground, air and the Kirby / Jigglypuff later air jumps), only the C-buttons (X / Y on a GameCube pad).
static bool tap_jump(const World *w, const Entity *e) { return sm_inopts_flag(sm_entity_input_opts(w, e), SM_INF_TAP_JUMP, true); }

// ref: ftCommonKneeBendGetInputTypeCommon / GetInputTypeRun
static s32 kneebend_input(const World *w, Entity *e, bool run)
{
    SSB64Ext *x = ssb64_ext(e);
    bool stick = run ? (STICK_Y(e) > KNEEBEND_RUN_STICK_RANGE_MIN) : (STICK_Y(e) >= KNEEBEND_STICK_RANGE_MIN);
    if (stick && (x->tap_stick_y <= KNEEBEND_BUFFER_TICS_MAX) && tap_jump(w, e)) return INPUT_STICK;
    if (e->input.tap & BTN_C) return INPUT_BUTTON;
    return INPUT_NONE;
}

static bool gate_kneebend(World *w, Entity *e)
{
    if (ssb64_hammer_held(w, e)) return ssb64_hammer_gate_kneebend(w, e);   // ftCommonHammerKneeBendCheckInterruptCommon
    s32 src = kneebend_input(w, e, false);
    if (src != INPUT_NONE) { kneebend_set(w, e, src); return true; }
    return false;
}

static bool gate_kneebend_run(World *w, Entity *e)
{
    if (ssb64_hammer_held(w, e)) return ssb64_hammer_gate_kneebend(w, e);
    s32 src = kneebend_input(w, e, true);
    if (src != INPUT_NONE) { kneebend_set(w, e, src); return true; }
    return false;
}

// ref: ftCommonPassCheckInputSuccess: stick down, freshly tapped, on a drop-through floor.
static bool pass_input(Entity *e)
{
    return (STICK_Y(e) <= PASS_STICK_RANGE_MIN) && (ssb64_ext(e)->tap_stick_y < PASS_BUFFER_TICS_MAX) &&
           (e->coll.floor_flags & SM_SURF_PASS);
}

// ref: ftCommonPassCheckInterruptCommon
static bool gate_pass(World *w, Entity *e)
{
    if (ssb64_hammer_held(w, e)) return ssb64_hammer_gate_pass(w, e);   // ftCommonHammerFallCheckInterruptCommon
    if (pass_input(e)) { squat_set_pass(w, e); return true; }
    return false;
}

// ref: ftCommonPassCheckInterruptSquat: already squatting, so only arm the drop.
static bool gate_pass_squat(World *w, Entity *e)
{
    if (ssb64_hammer_held(w, e)) return ssb64_hammer_gate_pass(w, e);
    SquatVars *v = VARS(e, SquatVars);
    if (!v->is_allow_pass && pass_input(e)) {
        v->is_allow_pass = true;
        v->pass_wait = SQUAT_PASS_WAIT;
        return true;
    }
    return false;
}

// ref: ftCommonSquatCheckInterruptCommon
static bool gate_squat(World *w, Entity *e)
{
    if (STICK_Y(e) <= (SQUAT_STICK_RANGE_MIN - 2)) { squat_set_nopass(w, e); return true; }
    return false;
}

// ref: ftCommonSquatRvCheckInterruptSquatWait
static bool gate_squatrv(World *w, Entity *e)
{
    if (STICK_Y(e) >= (SQUAT_STICK_RANGE_MIN + 4)) { squatrv_set(w, e); return true; }
    return false;
}

// ref: ftCommonRunCheckInterruptDash
static bool gate_run_from_dash(World *w, Entity *e)
{
    f32 d2r = ATTR(w, e, dash_to_run);
    if ((d2r <= ANIM_FRAME(e)) && (ANIM_FRAME(e) < (d2r + ANIM_SPEED(e))) && ((STICK_X(e) * LR(e)) >= RUN_STICK_RANGE_MIN)) {
        run_set(w, e);
        return true;
    }
    return false;
}

// ref: ftCommonTurnRunCheckInterruptRun
static bool gate_turnrun(World *w, Entity *e)
{
    if ((STICK_X(e) * LR(e)) <= TURNRUN_STICK_RANGE_MIN) { turnrun_set(w, e); return true; }
    return false;
}

// ref: ftCommonRunBrakeCheckInterruptRun / CheckInterruptTurnRun
static bool gate_runbrake(World *w, Entity *e)
{
    if ((STICK_X(e) * LR(e)) < RUN_STICK_RANGE_MIN) { runbrake_set(w, e, 1); return true; }
    return false;
}

static bool gate_runbrake_turnrun(World *w, Entity *e)
{
    if (iabs(STICK_X(e)) < RUN_STICK_RANGE_MIN) {
        runbrake_set(w, e, 0);
        // US-only momentum slide fix (ref: ftCommonRunBrakeCheckInterruptTurnRun, REGION_US)
        if (VEL_GROUND(e).x > ATTR(w, e, run_speed)) VEL_GROUND(e).x = ATTR(w, e, run_speed);
        return true;
    }
    return false;
}

// ref: ftCommonJumpAerialCheckInterruptCommon (non-multijump characters)
static bool gate_jumpaerial_multi(World *w, Entity *e);
static bool gate_jumpaerial(World *w, Entity *e)
{
    if (ssb64_hammer_held(w, e)) return false;   // no air jump with the hammer
    s32 kind = ssb64_char(w, e)->base.kind;
    if (kind == 8 || kind == 10) return gate_jumpaerial_multi(w, e);   // nFTKindKirby, nFTKindPurin: five air jumps
    s32 src = kneebend_input(w, e, false);
    if ((src != INPUT_NONE) && (e->fighter.jumps_used < ATTR(w, e, jumps_max))) {
        jumpaerial_set(w, e, src);
        return true;
    }
    return false;
}

typedef bool (*Gate)(World *, Entity *);
static bool run_gates(World *w, Entity *e, const Gate *g)
{
    for (; *g; g++) if ((*g)(w, e)) return true;
    return false;
}

// ref: src/ft/fighter.h ftCommonGroundCheckInterrupt
static const Gate kGroundGates[] = { gate_special_n, gate_special_hi, gate_special_lw, gate_catch, gate_attack_s4,
                                     gate_attack_hi4, gate_attack_lw4, gate_attack_s3, gate_attack_hi3, gate_attack_lw3,
                                     gate_attack1, gate_guard_on, gate_appeal, gate_kneebend, gate_dash, gate_pass,
                                     gate_dokan, gate_squat, gate_turn, gate_walk, NULL };

// --- Wait (ref: src/ft/ftcommon/ftcommonwait.c) ----------------------------------------------
static void wait_interrupt(World *w, Entity *e) { run_gates(w, e, kGroundGates); }
static void wait_set(World *w, Entity *e)
{
    if (ssb64_hammer_held(w, e)) { ssb64_hammer_wait_set(w, e); return; }   // ftCommonWaitSetStatus's hammer branch
    if (e->situation == SM_AIR) set_ground(e);
    set(w, e, SSB64_ST_WAIT);
    ssb64_ext(e)->is_special_interrupt = true;
}

// --- Walk (ref: ftcommonwalk.c) --------------------------------------------------------------
static s32 walk_status(s32 sx)
{
    sx = iabs(sx);
    if (sx >= WALKFAST_STICK_RANGE_MIN) return SSB64_ST_WALKFAST;
    if (sx >= WALKMIDDLE_STICK_RANGE_MIN) return SSB64_ST_WALKMIDDLE;
    return SSB64_ST_WALKSLOW;
}

static f32 walk_anim_length(const World *w, Entity *e, s32 st)
{
    switch (st) {
    case SSB64_ST_WALKSLOW: return ATTR(w, e, walkslow_anim_length);
    case SSB64_ST_WALKMIDDLE: return ATTR(w, e, walkmiddle_anim_length);
    default: return ATTR(w, e, walkfast_anim_length);
    }
}

static const Gate kWalkGates[] = { gate_special_n, gate_special_hi, gate_special_lw, gate_catch, gate_attack_s4,
                                   gate_attack_hi4, gate_attack_lw4, gate_attack_s3, gate_attack_hi3, gate_attack_lw3,
                                   gate_attack1, gate_guard_on, gate_appeal, gate_kneebend, gate_dash, gate_squat,
                                   gate_wait, NULL };

static void walk_interrupt(World *w, Entity *e)
{
    if (run_gates(w, e, kWalkGates)) return;
    s32 st = walk_status(iabs(STICK_X(e)));
    if (st != e->sm.id) {
        f32 div = walk_anim_length(w, e, e->sm.id);
        f32 mul = walk_anim_length(w, e, st);
        walk_set_param(w, e, (f32)(s32)((ANIM_FRAME(e) / div) * mul));
    }
}

static void walk_physics(World *w, Entity *e)
{
    (void)w;
    ground_abs_stick(e, ATTR(w, e, walk_speed_mul), ATTR(w, e, traction));
    ground_transfer_air(e);
}

static void walk_set_param(World *w, Entity *e, f32 frame_begin)
{
    s32 st = walk_status(STICK_X(e));
    ssb64_set_status(w, e, st, frame_begin, 1.0F, SSB64_PRESERVE_NONE);
    ssb64_play_anim_events(w, e);
    if (st != SSB64_ST_WALKFAST) ssb64_ext(e)->is_special_interrupt = true;
}

// --- Dash (ref: ftcommondash.c) --------------------------------------------------------------
static void dash_update(World *w, Entity *e)
{
    if (ANIM_FRAME(e) <= 0.0F) {
        VEL_GROUND(e).x *= 0.75F;
        wait_set(w, e);
    }
}

// ref: ftCommonDashProcInterrupt
static void dash_interrupt(World *w, Entity *e)
{
    f32 frame = ANIM_FRAME(e);
    if ((FLAG(e, 1) != 0) && (frame <= 5.0F)) {
        if (!gate_special_n(w, e) && !ssb64_gate_catch(w, e) && !ssb64_gate_attack_s4_dash(w, e)) {
            if ((frame <= 3.0F) && ssb64_gate_escape_dash(w, e)) return;
            if (ssb64_gate_guard_on(w, e)) return;
            goto next;
        }
        return;
    } else if (frame <= 20.0F) {
        if (!gate_special_n(w, e) && !ssb64_gate_catch_dashrun(w, e) && !gate_attack_dash(w, e) &&
            (((STICK_X(e) * LR(e)) >= 0) || !gate_dash(w, e))) {
            if (ssb64_gate_guard_on_dashrun(w, e, (s32)(20.0F - frame))) return;
            goto next;
        }
        return;
    } else if (!ssb64_gate_catch(w, e) && !gate_dash(w, e) && !ssb64_gate_guard_on(w, e)) {
    next:
        if (!gate_appeal(w, e) && !gate_kneebend_run(w, e)) gate_run_from_dash(w, e);
    }
}

static void dash_physics(World *w, Entity *e)
{
    (void)w;
    if (ANIM_FRAME(e) >= DASH_DECELERATE_BEGIN) ground_friction(e, ATTR(w, e, dash_decel));
    ground_transfer_air(e);
}

static void dash_map(World *w, Entity *e)
{
    if (ATTR(w, e, dash_to_run) <= ANIM_FRAME(e)) map_on_cliff_edge(w, e);
    else map_fall_on_ground_break(w, e);
}

static void dash_set(World *w, Entity *e, u32 flag)
{
    set(w, e, SSB64_ST_DASH);
    ssb64_play_anim_events(w, e);
    VEL_GROUND(e).x = ATTR(w, e, dash_speed);
    ssb64_ext(e)->tap_stick_x = STICKBUFFER_TICS_MAX;
    FLAG(e, 1) = flag;
}

// --- Run / RunBrake / TurnRun (ref: ftcommonrun.c, ftcommonrunbrake.c, ftcommonturnrun.c) ----
// ref: ftCommonRunProcInterrupt
static void run_interrupt(World *w, Entity *e)
{
    if (!gate_special_n(w, e) && !ssb64_gate_catch_dashrun(w, e) && !gate_attack_dash(w, e) &&
        !ssb64_gate_guard_on_dashrun(w, e, 4) &&
        !gate_appeal(w, e) && !gate_kneebend_run(w, e) && !gate_turnrun(w, e))
        gate_runbrake(w, e);
}

static void run_set(World *w, Entity *e)
{
    set(w, e, SSB64_ST_RUN);
    VEL_GROUND(e).x = ATTR(w, e, run_speed);
}

static void anim_end_wait(World *w, Entity *e) { if (ANIM_FRAME(e) <= 0.0F) wait_set(w, e); }
static void anim_end_fall(World *w, Entity *e) { if (ANIM_FRAME(e) <= 0.0F) fall_set(w, e); }

static void runbrake_interrupt(World *w, Entity *e)
{
    if (!gate_kneebend_run(w, e) && (FLAG(e, 1) != 0) && (ANIM_FRAME(e) <= 4.0F)) gate_turnrun(w, e);
}

static void runbrake_physics(World *w, Entity *e)
{
    (void)w;
    ground_friction(e, ATTR(w, e, traction) * 1.25F);
    ground_transfer_air(e);
}

static void runbrake_set(World *w, Entity *e, u32 flag)
{
    set(w, e, SSB64_ST_RUNBRAKE);
    FLAG(e, 1) = flag;
}

static void turnrun_update(World *w, Entity *e)
{
    if (FLAG(e, 1) != 0) {
        FLAG(e, 1) = 0;
        LR(e) = -LR(e);
        VEL_GROUND(e).x = -VEL_GROUND(e).x;
    }
    if (ANIM_FRAME(e) <= 0.0F) run_set(w, e);
}

static void turnrun_interrupt(World *w, Entity *e)
{
    if (!gate_kneebend_run(w, e) && (FLAG(e, 2) != 0)) gate_runbrake_turnrun(w, e);
}

static void turnrun_set(World *w, Entity *e)
{
    set(w, e, SSB64_ST_TURNRUN);
    FLAG(e, 1) = 0;
    FLAG(e, 2) = 0;
}

// --- Turn (ref: ftcommonturn.c) ---------------------------------------------------------------
static void turn_update(World *w, Entity *e)
{
    TurnVars *v = VARS(e, TurnVars);
    if (FLAG(e, 1) != 0) {
        FLAG(e, 1) = 0;
        v->is_allow_turn_direction = true;
        v->is_disable_sa_interrupts = true;
        LR(e) = -LR(e);
        VEL_GROUND(e).x = -VEL_GROUND(e).x;
    }
    if (ANIM_FRAME(e) <= 0.0F) wait_set(w, e);
}

// ref: ftCommonDashCheckTurn
static bool dash_check_turn(Entity *e)
{
    TurnVars *v = VARS(e, TurnVars);
    if (((STICK_X(e) * v->lr_turn) >= DASH_STICK_RANGE_MIN) && (ssb64_ext(e)->tap_stick_x < DASH_BUFFER_TICS_MAX)) {
        v->lr_dash = v->lr_turn;
        v->attacks4_buffer = 0;
        return true;
    }
    return false;
}

static void turn_interrupt(World *w, Entity *e)
{
    TurnVars *v = VARS(e, TurnVars);
    if (v->is_allow_turn_direction) e->input.tap |= (u32)v->button_mask;
    if (v->is_disable_sa_interrupts) {
        if (gate_special_n(w, e) || gate_special_hi(w, e) || gate_special_lw(w, e)) return;
    }
    if (gate_catch(w, e)) return;
    if (v->attacks4_buffer < 256) v->attacks4_buffer++;
    // ref: ftCommonTurnProcInterrupt: a turn-around smash (stick toward the new facing) in the
    // first frames, then the common check
    if ((v->attacks4_buffer < 6) ? ssb64_gate_attack_s4_turn(w, e, v->lr_turn) : gate_attack_s4(w, e)) return;
    if (v->is_disable_sa_interrupts) {
        if (gate_attack_hi4(w, e) || gate_attack_lw4(w, e) || gate_attack_s3(w, e) || gate_attack_hi3(w, e) ||
            gate_attack_lw3(w, e) || gate_attack1(w, e))
            return;
    }
    if (gate_guard_on(w, e) || gate_appeal(w, e) || gate_kneebend(w, e)) return;
    dash_check_turn(e);
    if (v->is_allow_turn_direction && (v->lr_dash != 0) && ((STICK_X(e) * v->lr_turn) >= DASH_STICK_RANGE_MIN)) {
        dash_set(w, e, 0);
        return;
    }
    if (e->input.tap & SM_BTN_A) v->button_mask |= SM_BTN_A;
    if (e->input.tap & SM_BTN_B) v->button_mask |= SM_BTN_B;
    if (v->is_allow_turn_direction) v->is_allow_turn_direction = false;
}

static void turn_set(World *w, Entity *e, s32 lr_dash)
{
    FLAG(e, 1) = 0;
    set(w, e, SSB64_ST_TURN);
    ssb64_play_anim_events(w, e);
    TurnVars *v = VARS(e, TurnVars);
    memset(v, 0, sizeof *v);
    v->lr_dash = lr_dash;
    v->attacks4_buffer = (lr_dash != 0) ? 0 : 256;
    v->lr_turn = -LR(e);
}

// --- KneeBend / Jump (ref: ftcommonkneebend.c, ftcommonjump.c) --------------------------------
static void kneebend_update(World *w, Entity *e)
{
    KneeBendVars *v = VARS(e, KneeBendVars);
    v->anim_frame += ANIM_SPEED(e);
    if ((v->input_source == INPUT_BUTTON) && (v->anim_frame <= KNEEBEND_SHORTHOP_FRAMES) && (e->input.release & BTN_C))
        v->is_shorthop = true;
    if (ATTR(w, e, kneebend_anim_length) <= v->anim_frame) jump_set(w, e);
}

static void kneebend_interrupt(World *w, Entity *e)
{
    KneeBendVars *v = VARS(e, KneeBendVars);
    if (!gate_special_hi(w, e) && !gate_attack_hi4(w, e))
        if (v->jump_force < STICK_Y(e)) v->jump_force = STICK_Y(e);
}

static void kneebend_set_status(World *w, Entity *e, s32 status, s32 input_source)
{
    set(w, e, status);
    KneeBendVars *v = VARS(e, KneeBendVars);
    v->jump_force = STICK_Y(e);
    v->anim_frame = 0.0F;
    v->input_source = input_source;
    v->is_shorthop = false;
    ssb64_ext(e)->is_special_interrupt = true;
}

static void kneebend_set(World *w, Entity *e, s32 input_source) { kneebend_set_status(w, e, SSB64_ST_KNEEBEND, input_source); }

// ref: ftCommonJumpGetJumpForceButton
static void jump_force_button(s32 stick_x, s32 *out_x, s32 *out_y, bool shorthop)
{
    f32 vel_x = iabs(stick_x);
    f32 sq = sm_sqrtf(1.0F - (vel_x / CONTROLLER_RANGE_MAX) * (vel_x / CONTROLLER_RANGE_MAX));
    f32 vel_y;
    f32 force = shorthop ? KNEEBEND_BUTTON_SHORT_FORCE : KNEEBEND_BUTTON_LONG_FORCE;
    f32 min = shorthop ? KNEEBEND_BUTTON_SHORT_MIN : KNEEBEND_BUTTON_LONG_MIN;
    vel_y = (force * sq) + min;
    if (((vel_x * vel_x) + (vel_y * vel_y)) > (CONTROLLER_RANGE_MAX * CONTROLLER_RANGE_MAX))
        vel_y = sm_sqrtf((CONTROLLER_RANGE_MAX * CONTROLLER_RANGE_MAX) - (vel_x * vel_x));
    if (vel_y < min) vel_y = min;
    if (vel_y > KNEEBEND_BUTTON_HEIGHT_CLAMP) vel_y = KNEEBEND_BUTTON_HEIGHT_CLAMP;
    *out_x = (stick_x >= 0) ? (s32)vel_x : -(s32)vel_x;
    *out_y = (s32)vel_y;
}

static const Gate kAirGates[] = { gate_special_air, gate_attack_air, gate_jumpaerial, NULL };
static void air_interrupt(World *w, Entity *e) { run_gates(w, e, kAirGates); }

static void jump_set(World *w, Entity *e)
{
    KneeBendVars kv = *VARS(e, KneeBendVars);
    set_air(e);
    s32 st = ((STICK_X(e) * LR(e)) > KNEEBEND_JUMP_F_OR_B_RANGE) ? SSB64_ST_JUMPF : SSB64_ST_JUMPB;
    set(w, e, st);
    s32 vx, vy;
    if (kv.input_source == INPUT_BUTTON) {
        jump_force_button(STICK_X(e), &vx, &vy, kv.is_shorthop);
    } else {
        vx = STICK_X(e);
        vy = kv.jump_force;
        if (vy < KNEEBEND_STICK_RANGE_MIN) vy = KNEEBEND_STICK_RANGE_MIN;
    }
    VEL_AIR(e).y = (vy * ATTR(w, e, jump_height_mul)) + ATTR(w, e, jump_height_base);
    VEL_AIR(e).x = vx * ATTR(w, e, jump_vel_x);
    ssb64_ext(e)->tap_stick_y = STICKBUFFER_TICS_MAX;
    ssb64_ext(e)->is_special_interrupt = true;
}

// --- JumpAerial (ref: ftcommonjumpaerial.c; Ness's and Yoshi's own physics, the others' standard) --------------
#define JUMPAERIAL_TURN_STICK_RANGE_MIN (-30)
#define JUMPAERIAL_TURN_FRAMES 12
#define YOSHI_JUMPAERIAL_KNOCKBACK_RESIST 140.0F   // FTYOSHI_JUMPAERIAL_KNOCKBACK_RESIST (US)

// ref: ftCommonJumpAerialUpdateModelYaw: Yoshi's turn about: 12 frames of a half turn, facing flipped halfway
static void jumpaerial_model_yaw(Entity *e)
{
    JumpAerialVars *v = VARS(e, JumpAerialVars);
    if (v->turn_tics != 0) {
        v->turn_tics--;
        e->posture.rot.y += -(F_CLC_DTOR32(180.0F) / JUMPAERIAL_TURN_FRAMES);
        if (v->turn_tics == (JUMPAERIAL_TURN_FRAMES / 2)) LR(e) = -LR(e);
    }
}

// ref: ftCommonJumpAerialProcUpdate
static void jumpaerial_update(World *w, Entity *e)
{
    jumpaerial_model_yaw(e);
    anim_end_fall(w, e);
}

// ref: ftNessJumpAerialProcPhysics / ftYoshiJumpAerialProcPhysics (ftPhysicsGetAirVelTransN: the motion's TransN gives the
// rise, and Ness's sideways travel too, on top of the stick's drift) / ftPhysicsApplyAirVelDriftFastFall
static void jumpaerial_physics(World *w, Entity *e)
{
    s32 kind = ssb64_char(w, e)->base.kind;
    if (kind == 11) {   // nFTKindNess
        JumpAerialVars *v = VARS(e, JumpAerialVars);
        Vec3 t = ssb64s_air_vel_transn(e);
        v->drift = t.x;
        VEL_AIR(e).y = t.y;
        VEL_AIR(e).z = t.z;
        VEL_AIR(e).x = v->vel_x;
        if (!air_x_dec(e, ATTR(w, e, air_speed_max_x))) {
            air_x_stick(e, AIRDRIFT_CLAMP_RANGE_MIN, ATTR(w, e, air_accel), ATTR(w, e, air_speed_max_x));
            air_x_friction(e, ATTR(w, e, air_friction));
        }
        v->vel_x = VEL_AIR(e).x;
        VEL_AIR(e).x += v->drift;
    } else if (kind == 6) {   // nFTKindYoshi
        Vec3 t = ssb64s_air_vel_transn(e);
        VEL_AIR(e).y = t.y;
        VEL_AIR(e).z = t.z;
        if (!air_x_dec(e, ATTR(w, e, air_speed_max_x))) {
            air_x_stick(e, AIRDRIFT_CLAMP_RANGE_MIN, ATTR(w, e, air_accel), ATTR(w, e, air_speed_max_x));
            air_x_friction(e, ATTR(w, e, air_friction));
        }
    } else phys_air_drift_fastfall(w, e);
}

static void jumpaerial_set(World *w, Entity *e, s32 input_source)
{
    (void)input_source;
    s32 st = ((STICK_X(e) * LR(e)) >= JUMPAERIAL_F_OR_B_RANGE) ? SSB64_ST_JUMPAERIALF : SSB64_ST_JUMPAERIALB;
    s32 stick_y = 80;
    s32 kind = ssb64_char(w, e)->base.kind;
    ssb64_set_status(w, e, st, 0.0F, 1.0F, SSB64_PRESERVE_NONE);   // (FTSTATUS_PRESERVE_PLAYERTAG: presentation)
    JumpAerialVars *v = VARS(e, JumpAerialVars);
    if (kind == 6) ssb64_ext(e)->knockback_resist_status = YOSHI_JUMPAERIAL_KNOCKBACK_RESIST;
    else if (kind == 11) v->drift = 0.0F;
    VEL_AIR(e).y = (((stick_y * ATTR(w, e, jump_height_mul)) + ATTR(w, e, jump_height_base)) * ATTR(w, e, jumpaerial_height));
    if (kind == 11) v->vel_x = STICK_X(e) * ATTR(w, e, jumpaerial_vel_x);
    else VEL_AIR(e).x = STICK_X(e) * ATTR(w, e, jumpaerial_vel_x);
    e->fighter.jumps_used++;
    ssb64_ext(e)->tap_stick_y = STICKBUFFER_TICS_MAX;
    ssb64_ext(e)->is_special_interrupt = true;
    v->turn_tics = (kind == 6 && (STICK_X(e) * LR(e)) < JUMPAERIAL_TURN_STICK_RANGE_MIN) ? JUMPAERIAL_TURN_FRAMES : 0;
    jumpaerial_model_yaw(e);
}

// --- Kirby's and Jigglypuff's air jumps (ref: ftcommonjumpaerial.c ftCommonJumpAerialMultiSetStatus, ...CheckInterruptCommon) ---
// nFTKirbyStatusJumpAerialF1..F5 and nFTPurinStatusJumpAerialF1..F5 (223..227): the first air jump is a jump like everybody's
// (the stick up or a C button on the tap), the later ones are launched by the stick held up or a C button held once the
// motion's script allows (flag 1) and rise by a falling table of speeds.
#define MULTIJUMP_FIRST 223
#define MULTIJUMP_LAST 227
static const f32 kKirbyMultiJumpVel[4] = { 60.0F, 52.0F, 47.0F, 40.0F };   // dFTKirbyJumpAerialFVelocities
static const f32 kPurinMultiJumpVel[4] = { 60.0F, 40.0F, 20.0F, 0.0F };    // dFTPurinJumpAerialFVelocities
#define MULTIJUMP_VEL_MUL 0.8F                                             // FTKIRBY_ / FTPURIN_JUMPAERIAL_VEL_MUL

// ref: ftCommonJumpAerialMultiGetJumpInputType
static bool multijump_input(const World *w, const Entity *e)
{
    return ((STICK_Y(e) >= JUMPAERIAL_STICK_RANGE_MIN) && tap_jump(w, e)) || (e->input.hold & BTN_C);
}

static void multijump_set(World *w, Entity *e)
{
    s32 kind = ssb64_char(w, e)->base.kind;
    s32 stick_y = 80;   // I_CONTROLLER_RANGE_MAX
    ssb64_set_status(w, e, e->fighter.jumps_used + MULTIJUMP_FIRST - 1, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    VEL_AIR(e).x = STICK_X(e) * ATTR(w, e, jumpaerial_vel_x);
    if (e->fighter.jumps_used == 1) {
        VEL_AIR(e).y = (((stick_y * ATTR(w, e, jump_height_mul)) + ATTR(w, e, jump_height_base)) * ATTR(w, e, jumpaerial_height));
        ssb64_ext(e)->tap_stick_y = STICKBUFFER_TICS_MAX;
    } else {
        const f32 *t = (kind == 8) ? kKirbyMultiJumpVel : kPurinMultiJumpVel;
        VEL_AIR(e).y = t[e->fighter.jumps_used - 2] * ((f32)stick_y / 80.0F);
    }
    e->fighter.jumps_used++;
    S64_FLAG(e, 1) = 0;
    ssb64_ext(e)->is_special_interrupt = true;
    VARS(e, JumpAerialVars)->turn_tics = ((STICK_X(e) * LR(e)) < JUMPAERIAL_TURN_STICK_RANGE_MIN) ? JUMPAERIAL_TURN_FRAMES : 0;
    jumpaerial_model_yaw(e);
}

// ref: ftCommonJumpAerialCheckInterruptCommon (Kirby and Jigglypuff)
static bool gate_jumpaerial_multi(World *w, Entity *e)
{
    if (e->fighter.jumps_used >= ATTR(w, e, jumps_max)) return false;
    if (e->fighter.jumps_used == 1) {
        if (kneebend_input(w, e, false) != INPUT_NONE) {
            multijump_set(w, e);
            return true;
        }
    } else if ((e->sm.id < MULTIJUMP_FIRST) || (e->sm.id > MULTIJUMP_LAST) || (S64_FLAG(e, 1) != 0)) {
        if (multijump_input(w, e)) {
            multijump_set(w, e);
            return true;
        }
    }
    return false;
}

// ref: ftCommonJumpAerialProcPhysics: fast fall or gravity, the drift at 0.8 of the acceleration and speed, then friction
static void multijump_physics(World *w, Entity *e)
{
    check_set_fastfall(e);
    if (e->fighter.fastfall) VEL_AIR(e).y = -ATTR(w, e, tvel_fast);   // ftPhysicsApplyFastFall
    else gravity(e, ATTR(w, e, gravity), ATTR(w, e, tvel_base));       // ftPhysicsApplyGravityDefault
    if (!air_x_dec(e, ATTR(w, e, air_speed_max_x)))
        air_x_stick(e, AIRDRIFT_CLAMP_RANGE_MIN, ATTR(w, e, air_accel) * MULTIJUMP_VEL_MUL, ATTR(w, e, air_speed_max_x) * MULTIJUMP_VEL_MUL);
    air_x_friction(e, ATTR(w, e, air_friction));
}

// ref: mpCommonProcFighterCliffWaitOrLanding: a ledge, or a landing (wait, or its landing lag)
static void multijump_map(World *w, Entity *e)
{
    u32 ev = ssb64_env_air(w, e, cliff_flag(e));
    if (ev & SM_ENV_CLIFF) cliffcatch_set(w, e);
    else if (ev & SM_ENV_LANDED) wait_or_landing(w, e);
}

static StateDef s_multijump[5];
static const StateDef *multijump_state(s32 status)
{
    static const char *const names[5] = { "JumpAerialF1", "JumpAerialF2", "JumpAerialF3", "JumpAerialF4", "JumpAerialF5" };
    s32 k = status - MULTIJUMP_FIRST;
    if (k < 0 || k > 4) return NULL;
    if (!s_multijump[k].name) s_multijump[k] = (StateDef){ names[k], status, -1, jumpaerial_update, air_interrupt, multijump_physics, multijump_map };
    return &s_multijump[k];
}

// --- Fall (ref: ftcommonfall.c) ---------------------------------------------------------------
// ref: ftPhysicsClampAirVelXMax
static void clamp_air_x_max(const World *w, Entity *e)
{
    f32 max = ATTR(w, e, air_speed_max_x);
    if (VEL_AIR(e).x < -max) VEL_AIR(e).x = -max;
    else if (VEL_AIR(e).x > max) VEL_AIR(e).x = max;
}

static void fall_set(World *w, Entity *e)
{
    if (ssb64_hammer_held(w, e)) { ssb64_hammer_fall_set(w, e); return; }   // ftCommonFallSetStatus's hammer branch
    if (e->situation == SM_GROUND) set_air(e);
    s32 st = (e->fighter.jumps_used >= ATTR(w, e, jumps_max)) ? SSB64_ST_FALLAERIAL : SSB64_ST_FALL;
    ssb64_set_status(w, e, st, 0.0F, 1.0F, SSB64_PRESERVE_FASTFALL);
    clamp_air_x_max(w, e);
    ssb64_ext(e)->is_special_interrupt = true;
}

// --- Squat (ref: ftcommonsquat.c) ------------------------------------------------------------
static const Gate kSquatGates[] = { gate_special_n, gate_special_hi, gate_special_lw, gate_catch, gate_attack_s4,
                                    gate_attack_hi4, gate_attack_lw4, gate_attack_s3, gate_attack_hi3, gate_attack_lw3,
                                    gate_attack1, gate_guard_on, gate_appeal, gate_kneebend, gate_pass_squat, gate_dokan,
                                    NULL };
static const Gate kSquatWaitGates[] = { gate_special_n, gate_special_hi, gate_special_lw, gate_catch, gate_attack_s4,
                                        gate_attack_hi4, gate_attack_lw4, gate_attack_s3, gate_attack_hi3, gate_attack_lw3,
                                        gate_attack1, gate_guard_on, gate_appeal, gate_kneebend, gate_dash, gate_pass_squat,
                                        gate_dokan, gate_squatrv, NULL };
static const Gate kSquatRvGates[] = { gate_special_n, gate_special_hi, gate_special_lw, gate_catch, gate_attack_s4,
                                      gate_attack_hi4, gate_attack_lw4, gate_attack_s3, gate_attack_hi3, gate_attack_lw3,
                                      gate_attack1, gate_guard_on, gate_appeal, gate_kneebend, gate_dash, gate_pass,
                                      gate_dokan, gate_walk, NULL };

static void pass_set_param(World *w, Entity *e, s32 status, f32 frame_begin, u32 preserve);

// ref: ftCommonSquatCheckGotoPass: an armed drop fires after pass_wait interrupt ticks.
static void squat_goto_pass(World *w, Entity *e)
{
    SquatVars *v = VARS(e, SquatVars);
    if (v->is_allow_pass && (v->pass_wait != 0)) {
        v->pass_wait--;
        if (v->pass_wait == 0) {
            pass_set_param(w, e, SSB64_ST_PASS, 1.0F, SSB64_PRESERVE_NONE);
            return;
        }
    }
    if (v->unk_0x8 != 0) v->unk_0x8--;
}

static void squat_update(World *w, Entity *e) { if (ANIM_FRAME(e) <= 0.0F) squatwait_set(w, e, false); }
static void squat_interrupt(World *w, Entity *e) { if (!run_gates(w, e, kSquatGates)) squat_goto_pass(w, e); }
static void squatwait_interrupt(World *w, Entity *e) { if (!run_gates(w, e, kSquatWaitGates)) squat_goto_pass(w, e); }
static void squatrv_interrupt(World *w, Entity *e) { run_gates(w, e, kSquatRvGates); }

static void squat_set_nopass(World *w, Entity *e)
{
    set(w, e, SSB64_ST_SQUAT);
    ssb64_play_anim_events(w, e);
    ssb64_ext(e)->is_special_interrupt = true;
    SquatVars *v = VARS(e, SquatVars);
    v->is_allow_pass = false;
    v->pass_wait = 0;
    v->unk_0x8 = ((STICK_Y(e) <= SQUAT_STICK_RANGE_MIN) && (ssb64_ext(e)->tap_stick_y < SQUAT_BUFFER_TICS_MAX)) ? 3 : 0;
}

// ref: ftCommonSquatSetStatusPass
static void squat_set_pass(World *w, Entity *e)
{
    set(w, e, SSB64_ST_SQUAT);
    ssb64_play_anim_events(w, e);
    ssb64_ext(e)->is_special_interrupt = true;
    SquatVars *v = VARS(e, SquatVars);
    v->is_allow_pass = true;
    v->pass_wait = SQUAT_PASS_WAIT;
    v->unk_0x8 = 3;
}

static void squatwait_set(World *w, Entity *e, bool nopass)
{
    SquatVars keep = *VARS(e, SquatVars);
    set(w, e, SSB64_ST_SQUATWAIT);
    ssb64_ext(e)->is_special_interrupt = true;
    SquatVars *v = VARS(e, SquatVars);
    if (nopass) memset(v, 0, sizeof *v);
    else *v = keep;   // SSB64 keeps status_vars across Squat -> SquatWait (union, not cleared)
}

static void squatrv_set(World *w, Entity *e)
{
    set(w, e, SSB64_ST_SQUATRV);
    ssb64_play_anim_events(w, e);
    ssb64_ext(e)->is_special_interrupt = true;
}

// --- Landing (ref: ftcommonlanding.c) ---------------------------------------------------------
static const Gate kLandingGates[] = { gate_special_n, gate_special_hi, gate_special_lw, gate_catch, gate_attack_s4,
                                      gate_attack_hi4, gate_attack_lw4, gate_attack_s3, gate_attack_hi3,
                                      gate_attack_lw3, gate_attack1, gate_guard_on, gate_appeal, gate_kneebend,
                                      gate_dash, gate_pass, gate_dokan, NULL };

static void landing_interrupt(World *w, Entity *e)
{
    f32 frame = ANIM_FRAME(e);
    if (frame < LANDING_INTERRUPT_BEGIN) return;
    if (VARS(e, LandingVars)->is_allow_interrupt && !run_gates(w, e, kLandingGates)) {
        if ((frame >= LANDING_INTERRUPT_BEGIN) && (frame < (LANDING_INTERRUPT_BEGIN + ANIM_SPEED(e)))) {
            // ref: ftCommonSquatWaitCheckInterruptLanding
            if (STICK_Y(e) <= (SQUAT_STICK_RANGE_MIN - 2)) { squatwait_set(w, e, true); return; }
        } else if (gate_squat(w, e)) return;
        if (!gate_turn(w, e)) gate_walk(w, e);
    }
}

static void landing_set(World *w, Entity *e)
{
    bool heavy = e->fighter.fastfall && (VEL_AIR(e).y <= -ATTR(w, e, tvel_fast));
    set_ground(e);
    ssb64_set_status(w, e, heavy ? SSB64_ST_LANDINGHEAVY : SSB64_ST_LANDINGLIGHT, 0.0F,
                     heavy ? LANDING_HEAVY_ANIM_SPEED : LANDING_LIGHT_ANIM_SPEED, SSB64_PRESERVE_NONE);
    VARS(e, LandingVars)->is_allow_interrupt = true;
}

// --- FallSpecial and LandingFallSpecial (ref: ftcommonfallspecial.c, ftcommonlanding.c) ----------
#define FALLSPECIAL_PASS_STICK_RANGE_MIN (-44)
#define FALLSPECIAL_SKIPLANDING_VEL_Y_MAX (-20.0F)
// ref: ftcommon.h ftCommonFallSpecialStatusVars
typedef struct FallSpecialVars {
    f32 drift, landing_lag;
    s32 is_allow_pass, is_goto_landing, is_allow_interrupt, is_fall_accelerate;
} FallSpecialVars;

// ref: mpcommon.c mpCommonSetFighterLandingParams (its crowd reaction is presentation)
void ssb64_landing_params(World *w, Entity *e)
{
    switch (ssb64_char(w, e)->base.kind) {
    case 0: case 4: S64_PASSIVE(e)->mario.is_expend_tornado = 0; break;   // nFTKindMario, nFTKindLuigi
    case 3: S64_PASSIVE(e)->samus.charge_recoil = 0; break;               // nFTKindSamus
    case 7: S64_PASSIVE(e)->captain.falcon_punch_unk = 0; break;          // nFTKindCaptain (air Falcon Punches)
    case 10: S64_PASSIVE(e)->purin.unk_0x0 = 0; break;                    // nFTKindPurin (air Pounds)
    default: break;
    }
}

// ref: ftCommonFallSpecialProcInterrupt
static void fallspecial_interrupt(World *w, Entity *e) { gate_jumpaerial(w, e); }

// ref: ftCommonFallSpecialProcPhysics
static void fallspecial_physics(World *w, Entity *e)
{
    FallSpecialVars *v = VARS(e, FallSpecialVars);
    check_set_fastfall(e);
    if (e->fighter.fastfall) VEL_AIR(e).y = -ATTR(w, e, tvel_fast);
    else if (v->is_fall_accelerate) gravity(e, ATTR(w, e, gravity), ATTR(w, e, tvel_base));
    else gravity(e, ATTR(w, e, gravity), ATTR(w, e, tvel_fast));
    if (!air_x_dec(e, v->drift)) {
        air_x_stick(e, AIRDRIFT_CLAMP_RANGE_MIN, ATTR(w, e, air_accel), v->drift);
        air_x_friction(e, ATTR(w, e, air_friction));
    }
}

// ref: ftCommonLandingFallSpecialSetStatus -> ftCommonLandingSetStatusParam
void ssb64_landingfallspecial_set(World *w, Entity *e, bool is_allow_interrupt, f32 anim_speed)
{
    set_ground(e);
    ssb64_set_status(w, e, SSB64_ST_LANDINGFALLSPECIAL, 0.0F, anim_speed, SSB64_PRESERVE_NONE);
    VARS(e, LandingVars)->is_allow_interrupt = is_allow_interrupt;
}

// ref: ftCommonFallSpecialProcMap: mpCommonCheckFighterPassCliff with ftCommonFallSpecialProcPass (the
// stick held down drops through a platform)
static void fallspecial_map(World *w, Entity *e)
{
    FallSpecialVars *v = VARS(e, FallSpecialVars);
    u32 pass = (v->is_allow_pass && (STICK_Y(e) < FALLSPECIAL_PASS_STICK_RANGE_MIN)) ? SM_AIR_DROP_PASS : 0;
    u32 ev = ssb64_env_air(w, e, cliff_flag(e) | pass);
    if (ev & SM_ENV_CLIFF) cliffcatch_set(w, e);
    else if (ev & SM_ENV_LANDED) {
        if (v->is_goto_landing || (VEL_AIR(e).y < FALLSPECIAL_SKIPLANDING_VEL_Y_MAX))
            ssb64_landingfallspecial_set(w, e, v->is_allow_interrupt != 0, v->landing_lag);
        else wait_set(w, e);
    }
}

// ref: ftCommonFallSpecialSetStatus (its `unknown` argument is unused)
void ssb64_fallspecial_set(World *w, Entity *e, f32 drift, bool is_fall_accelerate, bool is_goto_landing, f32 landing_lag,
                           bool is_allow_interrupt)
{
    ssb64_set_status(w, e, SSB64_ST_FALLSPECIAL, 0.0F, 1.0F, SSB64_PRESERVE_FASTFALL);
    FallSpecialVars *v = VARS(e, FallSpecialVars);
    v->drift = ATTR(w, e, air_speed_max_x) * drift;
    if (VEL_AIR(e).x < -v->drift) VEL_AIR(e).x = -v->drift;   // ftPhysicsClampAirVelX
    else if (VEL_AIR(e).x > v->drift) VEL_AIR(e).x = v->drift;
    if (e->situation == SM_GROUND) set_air(e);
    e->fighter.jumps_used = ATTR(w, e, jumps_max);
    v->is_allow_pass = 1;
    v->is_goto_landing = is_goto_landing;
    v->landing_lag = landing_lag;
    v->is_allow_interrupt = is_allow_interrupt;
    v->is_fall_accelerate = is_fall_accelerate;
    ssb64_ext(e)->is_special_interrupt = true;
    ssb64_fx_colanim(w, e, SSB64_COLANIM_FALLSPECIAL, 0);   // ref: ftParamCheckSetFighterColAnimID(nGMColAnimFighterFallSpecial)
}

// --- Ottotto (teeter) (ref: ftcommonottotto.c) ------------------------------------------------
static const Gate kOttottoGates[] = { gate_special_n, gate_special_hi, gate_special_lw, gate_catch, gate_attack_s4,
                                      gate_attack_hi4, gate_attack_lw4, gate_attack_s3, gate_attack_hi3,
                                      gate_attack_lw3, gate_attack1, gate_guard_on, gate_appeal, gate_kneebend,
                                      gate_dash, gate_pass, gate_dokan, gate_squat, gate_turn, NULL };

static void ottotto_update(World *w, Entity *e) { if (ANIM_FRAME(e) <= 0.0F) ottottowait_set(w, e); }

static void ottotto_interrupt(World *w, Entity *e)
{
    if (!run_gates(w, e, kOttottoGates) && ((STICK_X(e) * LR(e)) >= OTTOTTO_WALK_STICK_RANGE_MIN)) gate_walk(w, e);
}

static void ottotto_map(World *w, Entity *e)
{
    if (!ssb64_env_ground(w, e, SM_EDGE_RUN_OFF)) { fall_set(w, e); return; }
    Vec2 edge;
    bool ok = (LR(e) == +1) ? env_floor_edge_r(w, e->coll.floor_line, &edge) : env_floor_edge_l(w, e->coll.floor_line, &edge);
    if (!ok) return;
    f32 dist = sm_absf(e->posture.pos.x - edge.x);
    if (dist > OTTOTTO_WALK_DIST_X_MIN) wait_set(w, e);
}

static void ottotto_set(World *w, Entity *e)
{
    set(w, e, SSB64_ST_OTTOTTO);
    VEL_AIR(e) = v3(0.0F, 0.0F, 0.0F);
    VEL_GROUND(e).x = 0.0F;
    ssb64_ext(e)->is_special_interrupt = true;
}

static void ottottowait_set(World *w, Entity *e)
{
    set(w, e, SSB64_ST_OTTOTTOWAIT);
    ssb64_ext(e)->is_special_interrupt = true;
}

// --- Pass (drop through a platform) (ref: ftcommonpass.c) ------------------------------------
// The body leaves the platform it stood on by ignoring that line until its next status change;
// the air sweep lets it through (core may_land). ref: ftCommonPassSetStatusParam
static void pass_set_param(World *w, Entity *e, s32 status, f32 frame_begin, u32 preserve)
{
    s32 floor = e->coll.floor_line;
    set_air(e);
    ssb64_set_status(w, e, status, frame_begin, 1.0F, preserve);
    clamp_air_x_max(w, e);
    VEL_AIR(e).y = 0.0F;
    e->coll.ignore_line = floor;
    ssb64_ext(e)->tap_stick_y = STICKBUFFER_TICS_MAX;
}

// --- StopCeil (ceiling bonk) (ref: ftcommonstopceil.c) ---------------------------------------
static void stopceil_set(World *w, Entity *e)
{
    set(w, e, SSB64_ST_STOPCEIL);
    ssb64_play_anim_events(w, e);
    VEL_AIR(e).y = VEL_AIR(e).z = 0.0F;
}

// --- Ledge (ref: ftcommoncliffcatchwait.c, ftcommoncliffclimb.c, ftcommoncliffattack.c,
//     ftcommoncliffescape.c) ------------------------------------------------------------------
// Holding a ledge is the SM_LEDGE situation with coll.cliff_line naming the ledge's floor line:
// that is what the resolver's occupancy test reads (EnvRules.ledge_occupancy; 64 is_cliff_hold).
// ssb64_set_status clears it on every status change, as ftMainSetStatus clears is_cliff_hold, and
// each holding status sets it again after entering. The game's ga is "air" throughout.

// The ledge corner the fighter hangs from: a fighter facing right holds the line's left end.
static Vec2 cliff_edge(World *w, Entity *e, s32 line)
{
    Vec2 p = { 0.0F, 0.0F };
    if (LR(e) == +1) env_floor_edge_l(w, line, &p);
    else env_floor_edge_r(w, line, &p);
    return p;
}

// fp->is_cliff_hold and the ledge's proc_damage, which every holding status sets after entering
// (ref: ftCommonCliffCatchSetStatus, ftCommonCliffWaitSetStatus, ftCommonCliffQuickOrSlowSetStatus,
// ftCommonCliff*1SetStatus).
static void cliff_hold(Entity *e)
{
    e->situation = SM_LEDGE;
    ssb64_ext(e)->is_cliff_hold = 1;
    ssb64_ext(e)->proc_damage = SSB64_PROC_CLIFF_DAMAGE;
}

// ref: ftPhysicsStopVelAll
static void stop_vel_all(Entity *e)
{
    VEL_AIR(e) = VEL_GROUND(e) = e->kin.ch[KIN_KNOCKBACK] = v3(0.0F, 0.0F, 0.0F);
    e->kin.ch[KIN_KNOCKBACK_GROUND].x = 0.0F;
}

// Hanging: the body is placed from the ledge corner by the animation's TransN.
// ref: ftCommonCliffCommonProcPhysics
static void cliff_physics(World *w, Entity *e)
{
    SSB64Ext *x = ssb64_ext(e);
    Vec2 edge = cliff_edge(w, e, e->coll.cliff_line);
    f32 scale = e->posture.scale;
    e->posture.pos.x = ((x->transn.z * LR(e) * scale) + edge.x);
    e->posture.pos.y = ((x->transn.y * scale) + edge.y);
}

// Letting go: sweep from a point off the ledge (clear of the stage by the body's half width plus
// 30) to the hang position, so a body tucked under the stage is pushed out of it.
// ref: ftCommonCliffCommonProcDamage
static void cliff_release(World *w, Entity *e)
{
    Vec2 edge = cliff_edge(w, e, e->coll.cliff_line);
    const Diamond *d = &e->coll.diamond;
    Vec3 from = v3(edge.x - ((d->right + CLIFF_RELEASE_PAD_X) * LR(e)), edge.y - d->side_y, 0.0F);
    ssb64_env_sweep_from(w, e, from);
}

void ssb64_run_proc_accessory(World *w, Entity *e)
{
    switch (ssb64_ext(e)->proc_accessory) {
    case SSB64_PROC_ACCESSORY_PIKACHU_N: ssb64_pikachu_n_accessory(w, e); break;
    case SSB64_PROC_ACCESSORY_MARIO_N: ssb64_mario_n_accessory(w, e); break;
    case SSB64_PROC_ACCESSORY_NESS_N: ssb64_ness_n_accessory(w, e); break;
    case SSB64_PROC_ACCESSORY_KIRBY: ssb64_kirby_accessory(w, e); break;
    case SSB64_PROC_ACCESSORY_LGUN: ssb64_item_lgun_accessory(w, e); break;
    case SSB64_PROC_ACCESSORY_FFLOWER: ssb64_item_fflower_accessory(w, e); break;
    default: break;
    }
}

void ssb64_run_proc_damage(World *w, Entity *e)
{
    ssb64_sfx_stop_voice(w, e);   // ref: ftParamStopVoice
    switch (ssb64_ext(e)->proc_damage) {
    case SSB64_PROC_CLIFF_DAMAGE: cliff_release(w, e); break;   // ref: ftCommonCliffCommonProcDamage
    case SSB64_PROC_DAMAGE_DONKEY_N: ssb64_donkey_n_proc_damage(w, e); break;
    case SSB64_PROC_DAMAGE_SAMUS_N: ssb64_samus_n_proc_damage(w, e); break;
    case SSB64_PROC_DAMAGE_YOSHI_HI: ssb64_yoshi_hi_proc_damage(w, e); break;
    case SSB64_PROC_DAMAGE_LINK_HI: ssb64_link_hi_proc_damage(w, e); break;
    case SSB64_PROC_DAMAGE_HEAVYGET: ssb64_item_heavyget_proc_damage(w, e); break;
    default: break;
    }
}

// Under the tiebreak rule, a fighter that caught this ledge on this same frame lost it to `e` in the
// draw (the core's ledge_taken let e through): it lets go as from CliffWait (ftCommonCliffWaitCheck
// Interrupt's drop), with the regrab lockout. research/port_priority.md.
static void cliff_tie_release(World *w, Entity *e)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *o = &w->entities[i];
        if (o == e || !entity_peer(o, e) || o->situation != SM_LEDGE || !sm_ledge_caught_now(w, o)) continue;
        if (o->coll.cliff_line != e->coll.cliff_line || o->posture.facing != e->posture.facing) continue;
        ssb64_ext(o)->cliffcatch_wait = ssb64_cliff_regrab_wait(w);
        cliff_release(w, o);
        fall_set(w, o);
    }
    sm_ledge_catch_mark(w, e);
}

// ref: ftCommonCliffCatchSetStatus
static void cliffcatch_set(World *w, Entity *e)
{
    cliff_tie_release(w, e);
    set_ground(e);
    set(w, e, SSB64_ST_CLIFFCATCH);
    ssb64_play_anim_events(w, e);
    set_air(e);
    stop_vel_all(e);
    e->coll.floor_line = -1;
    cliff_physics(w, e);
    cliff_hold(e);
    // ref: ftCommonCliffCatchSetStatus: the flash at the ledge's corner (mpCollisionGetFloorEdgeL / R by facing)
    if (ssb64_fx_live(w)) {
        Vec2 edge = cliff_edge(w, e, e->coll.cliff_line);
        ssb64_fx_at(w, e, SSB64_EFX_FLASH_MIDDLE, v3(edge.x, edge.y, 0.0F), 0, 0.0F, 0);
    }
}

static void cliffwait_set(World *w, Entity *e);
static void cliffcatch_update(World *w, Entity *e) { if (ANIM_FRAME(e) <= 0.0F) cliffwait_set(w, e); }

// ref: ftCommonCliffWaitSetStatus
static void cliffwait_set(World *w, Entity *e)
{
    set(w, e, SSB64_ST_CLIFFWAIT);
    CliffWaitVars *v = VARS(e, CliffWaitVars);
    v->is_allow_interrupt = false;
    v->fall_wait = (e->fighter.percent < CLIFF_DAMAGE_HIGH) ? CLIFF_FALL_WAIT_DAMAGE_LOW : CLIFF_FALL_WAIT_DAMAGE_HIGH;
    cliff_hold(e);
}

static void damagefall_set_from_cliffwait(World *w, Entity *e);

// ref: ftCommonCliffWaitCheckFall: hanging too long lets go into DamageFall.
static bool cliffwait_check_fall(World *w, Entity *e)
{
    CliffWaitVars *v = VARS(e, CliffWaitVars);
    if (--v->fall_wait == 0) {
        ssb64_ext(e)->cliffcatch_wait = ssb64_cliff_regrab_wait(w);
        cliff_release(w, e);
        damagefall_set_from_cliffwait(w, e);
        return true;
    }
    return false;
}

// ref: ftCommonCliffQuickOrSlowSetStatus. `input` is the Quick action kind; above 100% the
// Slow variants play instead.
static void cliff_quick_or_slow_set(World *w, Entity *e, s32 input)
{
    bool slow = e->fighter.percent >= CLIFF_DAMAGE_HIGH;
    set(w, e, slow ? SSB64_ST_CLIFFSLOW : SSB64_ST_CLIFFQUICK);
    ssb64_play_anim_events(w, e);
    CliffMotionVars *v = VARS(e, CliffMotionVars);
    v->status_id = input + (slow ? CLIFF_CLIMB_SLOW : CLIFF_CLIMB_QUICK);
    v->cliff_id = e->coll.cliff_line;
    cliff_hold(e);
}

// ref: ftCommonCliffAttackCheckInterruptCommon
static bool gate_cliff_attack(World *w, Entity *e)
{
    if (e->input.tap & (SM_BTN_A | SM_BTN_B)) { cliff_quick_or_slow_set(w, e, CLIFF_ATTACK_QUICK); return true; }
    return false;
}

// ref: ftCommonCliffEscapeCheckInterruptCommon
static bool gate_cliff_escape(World *w, Entity *e)
{
    if (e->input.tap & SM_BTN_Z) { cliff_quick_or_slow_set(w, e, CLIFF_ESCAPE_QUICK); return true; }
    return false;
}

// ref: ftCommonCliffClimbOrFallCheckInterruptCommon. Up or toward the stage climbs; down or away
// lets go. The stick must first return to neutral after the catch.
static bool gate_cliff_climb_or_fall(World *w, Entity *e)
{
    CliffWaitVars *v = VARS(e, CliffWaitVars);
    if ((iabs(STICK_X(e)) >= CLIFF_MOTION_STICK_RANGE_MIN) || (iabs(STICK_Y(e)) >= CLIFF_MOTION_STICK_RANGE_MIN)) {
        f32 angle = syUtilsArcTan2((f32)STICK_Y(e), (f32)iabs(STICK_X(e))); // ref: ftParamGetStickAngleRads
        if ((angle > F_CST_DTOR32(50.0F)) || ((angle > F_CST_DTOR32(-50.0F)) && ((STICK_X(e) * LR(e)) >= 0))) {
            if (!v->is_allow_interrupt) return false;
            cliff_quick_or_slow_set(w, e, CLIFF_CLIMB_QUICK);
            return true;
        }
        if (!v->is_allow_interrupt) return false;
        ssb64_ext(e)->cliffcatch_wait = ssb64_cliff_regrab_wait(w);
        cliff_release(w, e);
        fall_set(w, e);
        return true;
    }
    v->is_allow_interrupt = true;
    return false;
}

// ref: ftCommonCliffWaitProcInterrupt
static void cliffwait_interrupt(World *w, Entity *e)
{
    if (!gate_cliff_attack(w, e) && !gate_cliff_escape(w, e) && !gate_cliff_climb_or_fall(w, e))
        cliffwait_check_fall(w, e);
}

// The first half of each action (hanging, TransN from the corner) and its entry.
// ref: ftCommonCliff{Climb,Attack,Escape}{Quick,Slow}1SetStatus
static void cliff_act1_set(World *w, Entity *e, s32 status)
{
    set(w, e, status);
    cliff_hold(e);
}

// ref: ftCommonCliffQuickProcUpdate / ftCommonCliffSlowProcUpdate
static void cliff_quick_slow_update(World *w, Entity *e)
{
    static const s32 kAct1[] = { SSB64_ST_CLIFFCLIMBQUICK1, SSB64_ST_CLIFFATTACKQUICK1, SSB64_ST_CLIFFESCAPEQUICK1,
                                 SSB64_ST_CLIFFCLIMBSLOW1, SSB64_ST_CLIFFATTACKSLOW1, SSB64_ST_CLIFFESCAPESLOW1 };
    if (ANIM_FRAME(e) > 0.0F) return;
    s32 k = VARS(e, CliffMotionVars)->status_id;
    // CliffQuick only continues into Quick actions and CliffSlow into Slow ones.
    bool slow = e->sm.id == SSB64_ST_CLIFFSLOW;
    if (k >= 0 && k < 6 && ((k >= CLIFF_CLIMB_SLOW) == slow)) cliff_act1_set(w, e, kAct1[k]);
}

// The second half: the body is put on the stage just inside the corner, grounded or airborne
// per the character's cliff_status_ga for this action. ref: ftCommonCliffCommon2UpdateCollData
static void cliff_act2_set(World *w, Entity *e, s32 status)
{
    s32 kind = VARS(e, CliffMotionVars)->status_id;
    // cliff_status_ga is declared [5] but read for all six kinds: EscapeSlow (5) reads the word
    // after it (unused_0x2CC), which the accessor returns the same way. 0 = nMPKineticsGround.
    if (FTAttributes_cliff_status_ga(ssb64_attr(w, e), kind) == 0) set_ground(e);
    s32 line = e->coll.cliff_line;
    Vec2 edge = cliff_edge(w, e, line);
    Vec3 *pos = &e->posture.pos;
    pos->x = edge.x + ((LR(e) == +1) ? CLIFF_CLIMB_EDGE_INSET : -CLIFF_CLIMB_EDGE_INSET);
    pos->y = edge.y;
    pos->z = 0.0F;
    e->coll.floor_line = line;
    f32 dist = 0.0F;
    Vec2 n;
    u32 flags;
    if (env_floor_project(w, line, v2(pos->x, pos->y), &dist, &n, &flags)) {
        e->coll.floor_normal = n;
        e->coll.floor_flags = flags;
    }
    pos->y += dist;
    e->coll.floor_dist = 0.0F;
    set(w, e, status);
    if (e->situation == SM_GROUND) ssb64_ext(e)->is_jostle_ignore = true; // ref: ftCommonCliffCommon2InitStatusVars
}

static void cliff_climb1_update(World *w, Entity *e)
{
    if (ANIM_FRAME(e) <= 0.0F) cliff_act2_set(w, e, e->sm.id == SSB64_ST_CLIFFCLIMBQUICK1 ? SSB64_ST_CLIFFCLIMBQUICK2 : SSB64_ST_CLIFFCLIMBSLOW2);
}
static void cliff_attack1_update(World *w, Entity *e)
{
    if (ANIM_FRAME(e) <= 0.0F) cliff_act2_set(w, e, e->sm.id == SSB64_ST_CLIFFATTACKQUICK1 ? SSB64_ST_CLIFFATTACKQUICK2 : SSB64_ST_CLIFFATTACKSLOW2);
}
static void cliff_escape1_update(World *w, Entity *e)
{
    if (ANIM_FRAME(e) <= 0.0F) cliff_act2_set(w, e, e->sm.id == SSB64_ST_CLIFFESCAPEQUICK1 ? SSB64_ST_CLIFFESCAPEQUICK2 : SSB64_ST_CLIFFESCAPESLOW2);
}

// ref: ftCommonCliffCommon2ProcUpdate -> mpCommonSetFighterWaitOrFall
static void cliff_act2_update(World *w, Entity *e)
{
    if (ANIM_FRAME(e) > 0.0F) return;
    if (e->situation == SM_GROUND) wait_set(w, e);
    else fall_set(w, e);
}

// Grounded: TransN drives the ground velocity. Airborne: TransN (plus the ledge line's own motion,
// for ledges on moving parts) moves the body along the ledge's floor line, the height following
// that line plus TransN's own height. ref: ftCommonCliffCommon2ProcPhysics
static void cliff_act2_physics(World *w, Entity *e)
{
    if (e->situation == SM_GROUND) { phys_ground_transn(w, e); return; }
    SSB64Ext *x = ssb64_ext(e);
    f32 scale = e->posture.scale;
    // ref: ftPhysicsGetAirVelTransN
    f32 az = (x->transn.z - x->anim_vel.z) * LR(e) * scale;
    f32 ay = (x->transn.y - x->anim_vel.y) * scale;
    f32 c = __cosf(x->transn_rot_z), s = __sinf(x->transn_rot_z);
    f32 vx = (az * c) - (ay * s);
    f32 vy = (az * s) + (ay * c);
    f32 vz = (x->transn.x - x->anim_vel.x) * -LR(e) * scale;
    s32 line = VARS(e, CliffMotionVars)->cliff_id;
    Vec3 cur = e->posture.pos, p = cur;
    p.x += vx;
    p.z += vz;
    Vec2 lsp;   // ref: mpCollisionGetSpeedLineID (another game's moving floor by its rule: env_floor_carry)
    if (line >= 0 && line < world_stage(w)->nlines)
        p.x += env_floor_carry(w, line, v2(p.x, p.y), &lsp) ? lsp.x : world_stage_view(w).objects[world_stage(w)->lines[line].object].vel.x;
    f32 dy;
    if (env_floor_project(w, line, v2(p.x, p.y), &dy, NULL, NULL)) {
        p.y += dy;
        p.y += x->transn.y;
        VEL_AIR(e) = v3(p.x - cur.x, p.y - cur.y, p.z - cur.z);
    } else {
        VEL_AIR(e) = v3(vx, vy, vz); // ref: ftPhysicsApplyAirVelTransNAll
    }
}

// ref: ftCommonCliffClimbCommon2ProcMap
static void cliff_climb2_map(World *w, Entity *e)
{
    if (e->situation == SM_GROUND) map_fall_on_ground_break(w, e);
    else if (ssb64_env_air(w, e, 0) & SM_ENV_LANDED) set_ground(e); // ref: mpCommonCheckFighterLanding
}

// ref: ftCommonCliffAttackEscape2ProcMap (grounded: mpCommonSetFighterFallOnEdgeBreak)
static void cliff_attack_escape2_map(World *w, Entity *e)
{
    if (e->situation == SM_GROUND) {
        if (!ssb64_env_ground(w, e, SM_EDGE_STOP)) fall_set(w, e);
    } else if (ssb64_env_air(w, e, 0) & SM_ENV_LANDED) {
        set_ground(e);
    }
}

// --- DamageFall (ref: ftcommondamagefall.c; reached here from a ledge auto-release) ----------
static void damagefall_set_from_cliffwait(World *w, Entity *e)
{
    ssb64_set_status(w, e, SSB64_ST_DAMAGEFALL, 0.0F, 1.0F, SSB64_PRESERVE_FASTFALL);
    clamp_air_x_max(w, e); // ref: ftCommonDamageFallClampRumble
    ssb64_ext(e)->tics_since_last_z = ZTRIGLAST_TICS_MAX;
}

// ref: ftCommonDamageFallProcInterrupt (then ftCommonHammerFallCheckInterruptDamageFall)
static void damagefall_interrupt(World *w, Entity *e)
{
    if (!run_gates(w, e, kAirGates)) (void)ssb64_hammer_gate_damagefall(w, e);
}
void ssb64s_damagefall_interrupt(World *w, Entity *e) { damagefall_interrupt(w, e); }

// ref: ftCommonDamageFallProcMap: a ledge, or a landing: a tech (Passive*) or a knockdown bounce.
bool ssb64_passive_check(World *w, Entity *e);
static void damagefall_map(World *w, Entity *e)
{
    u32 ev = ssb64_env_air(w, e, cliff_flag(e)); // ref: mpCommonCheckFighterCliff
    if (ev & SM_ENV_CLIFF) cliffcatch_set(w, e);
    else if (ev & SM_ENV_LANDED) {
        if (!ssb64_passive_check(w, e)) ssb64_downbounce_set(w, e);
    }
}

void ssb64_damagefall_set(World *w, Entity *e)
{
    ssb64_set_status(w, e, SSB64_ST_DAMAGEFALL, 0.0F, 1.0F, SSB64_PRESERVE_FASTFALL);
    clamp_air_x_max(w, e); // ref: ftCommonDamageFallClampRumble
}

// --- the table (callbacks per status, ref: ftcommonstatus.h dFTCommonActionStatusDescs) -------
#define S(id, name, upd, intr, phys, map) [id] = { name, id, -1, upd, intr, phys, map }
static const StateDef kStates[SSB64_ST_COUNT] = {
    S(SSB64_ST_WAIT, "Wait", NULL, wait_interrupt, phys_ground_friction, map_on_cliff_edge),
    S(SSB64_ST_WALKSLOW, "WalkSlow", NULL, walk_interrupt, walk_physics, map_on_cliff_edge),
    S(SSB64_ST_WALKMIDDLE, "WalkMiddle", NULL, walk_interrupt, walk_physics, map_on_cliff_edge),
    S(SSB64_ST_WALKFAST, "WalkFast", NULL, walk_interrupt, walk_physics, map_on_cliff_edge),
    S(SSB64_ST_DASH, "Dash", dash_update, dash_interrupt, dash_physics, dash_map),
    S(SSB64_ST_RUN, "Run", NULL, run_interrupt, phys_ground_transfer, map_fall_on_ground_break),
    S(SSB64_ST_RUNBRAKE, "RunBrake", anim_end_wait, runbrake_interrupt, runbrake_physics, map_on_cliff_edge),
    S(SSB64_ST_TURN, "Turn", turn_update, turn_interrupt, phys_ground_friction, map_fall_on_ground_break),
    S(SSB64_ST_TURNRUN, "TurnRun", turnrun_update, turnrun_interrupt, phys_ground_transn, map_fall_on_ground_break),
    S(SSB64_ST_KNEEBEND, "KneeBend", kneebend_update, kneebend_interrupt, phys_ground_friction, map_fall_on_ground_break),
    S(SSB64_ST_JUMPF, "JumpF", anim_end_fall, air_interrupt, phys_air_drift_fastfall, map_cliff_floor_ceil),
    S(SSB64_ST_JUMPB, "JumpB", anim_end_fall, air_interrupt, phys_air_drift_fastfall, map_cliff_floor_ceil),
    S(SSB64_ST_JUMPAERIALF, "JumpAerialF", jumpaerial_update, air_interrupt, jumpaerial_physics, map_cliff_floor_ceil),
    S(SSB64_ST_JUMPAERIALB, "JumpAerialB", jumpaerial_update, air_interrupt, jumpaerial_physics, map_cliff_floor_ceil),
    S(SSB64_ST_FALL, "Fall", NULL, air_interrupt, phys_air_drift_fastfall, map_cliff_floor_ceil),
    S(SSB64_ST_FALLAERIAL, "FallAerial", NULL, air_interrupt, phys_air_drift_fastfall, map_cliff_floor_ceil),
    S(SSB64_ST_SQUAT, "Squat", squat_update, squat_interrupt, phys_ground_friction, map_fall_on_ground_break),
    S(SSB64_ST_SQUATWAIT, "SquatWait", NULL, squatwait_interrupt, phys_ground_friction, map_fall_on_ground_break),
    S(SSB64_ST_SQUATRV, "SquatRv", anim_end_wait, squatrv_interrupt, phys_ground_friction, map_fall_on_ground_break),
    S(SSB64_ST_LANDINGLIGHT, "LandingLight", anim_end_wait, landing_interrupt, phys_ground_friction, map_on_cliff_edge),
    S(SSB64_ST_LANDINGHEAVY, "LandingHeavy", anim_end_wait, landing_interrupt, phys_ground_friction, map_on_cliff_edge),
    S(SSB64_ST_PASS, "Pass", anim_end_fall, air_interrupt, phys_air_drift_fastfall, map_cliff_floor_ceil),
    S(SSB64_ST_GUARDKNEEBEND, "GuardKneeBend", kneebend_update, kneebend_interrupt, phys_ground_friction, map_fall_on_ground_break),
    S(SSB64_ST_GUARDPASS, "GuardPass", anim_end_fall, air_interrupt, phys_air_drift_fastfall, map_cliff_floor_ceil),
    S(SSB64_ST_OTTOTTOWAIT, "OttottoWait", NULL, ottotto_interrupt, NULL, ottotto_map),
    S(SSB64_ST_OTTOTTO, "Ottotto", ottotto_update, ottotto_interrupt, NULL, ottotto_map),
    S(SSB64_ST_DAMAGEFALL, "DamageFall", NULL, damagefall_interrupt, phys_air_drift_fastfall, damagefall_map),
    S(SSB64_ST_STOPCEIL, "StopCeil", anim_end_fall, NULL, NULL, map_cliff_floor_ceil),
    S(SSB64_ST_FALLSPECIAL, "FallSpecial", NULL, fallspecial_interrupt, fallspecial_physics, fallspecial_map),
    S(SSB64_ST_LANDINGFALLSPECIAL, "LandingFallSpecial", anim_end_wait, landing_interrupt, phys_ground_friction, map_on_cliff_edge),
    // Ledge. The hanging statuses have an empty map proc (ref: ftCommonCliffCommonProcMap).
    S(SSB64_ST_CLIFFCATCH, "CliffCatch", cliffcatch_update, NULL, cliff_physics, NULL),
    S(SSB64_ST_CLIFFWAIT, "CliffWait", NULL, cliffwait_interrupt, cliff_physics, NULL),
    S(SSB64_ST_CLIFFQUICK, "CliffQuick", cliff_quick_slow_update, NULL, cliff_physics, NULL),
    S(SSB64_ST_CLIFFCLIMBQUICK1, "CliffClimbQuick1", cliff_climb1_update, NULL, cliff_physics, NULL),
    S(SSB64_ST_CLIFFCLIMBQUICK2, "CliffClimbQuick2", cliff_act2_update, NULL, cliff_act2_physics, cliff_climb2_map),
    S(SSB64_ST_CLIFFSLOW, "CliffSlow", cliff_quick_slow_update, NULL, cliff_physics, NULL),
    S(SSB64_ST_CLIFFCLIMBSLOW1, "CliffClimbSlow1", cliff_climb1_update, NULL, cliff_physics, NULL),
    S(SSB64_ST_CLIFFCLIMBSLOW2, "CliffClimbSlow2", cliff_act2_update, NULL, cliff_act2_physics, cliff_climb2_map),
    // CliffAttack's hitboxes run as raw script ops, handled with the hit aspect.
    S(SSB64_ST_CLIFFATTACKQUICK1, "CliffAttackQuick1", cliff_attack1_update, NULL, cliff_physics, NULL),
    S(SSB64_ST_CLIFFATTACKQUICK2, "CliffAttackQuick2", cliff_act2_update, NULL, cliff_act2_physics, cliff_attack_escape2_map),
    S(SSB64_ST_CLIFFATTACKSLOW1, "CliffAttackSlow1", cliff_attack1_update, NULL, cliff_physics, NULL),
    S(SSB64_ST_CLIFFATTACKSLOW2, "CliffAttackSlow2", cliff_act2_update, NULL, cliff_act2_physics, cliff_attack_escape2_map),
    S(SSB64_ST_CLIFFESCAPEQUICK1, "CliffEscapeQuick1", cliff_escape1_update, NULL, cliff_physics, NULL),
    S(SSB64_ST_CLIFFESCAPEQUICK2, "CliffEscapeQuick2", cliff_act2_update, NULL, cliff_act2_physics, cliff_attack_escape2_map),
    S(SSB64_ST_CLIFFESCAPESLOW1, "CliffEscapeSlow1", cliff_escape1_update, NULL, cliff_physics, NULL),
    S(SSB64_ST_CLIFFESCAPESLOW2, "CliffEscapeSlow2", cliff_act2_update, NULL, cliff_act2_physics, cliff_attack_escape2_map),
};

const StateDef *ssb64_state_def(s32 status)
{
    if (status < 0 || status >= SSB64_ST_COUNT) return NULL;
    if (kStates[status].name) return &kStates[status];
    if (kSSB64AttackStates[status].name) return &kSSB64AttackStates[status];
    if (kSSB64DamageStates[status].name) return &kSSB64DamageStates[status];
    if (kSSB64GuardStates[status].name) return &kSSB64GuardStates[status];
    if (kSSB64CaptureStates[status].name) return &kSSB64CaptureStates[status];
    const StateDef *kd = ssb64_kirby_common_state(status);   // CaptureKirby, CaptureWaitKirby, ThrownKirbyStar, ThrownCopyStar
    if (kd) return kd;
    const StateDef *d = ssb64_item_state(status);   // LightGet, LightThrow*
    if (!d) d = ssb64_item_swing_state(status);     // the ItemSwing statuses
    if (!d) d = ssb64_entry_common_state(status);   // Entry (the match start)
    return d ? d : ssb64_yoshi_common_state(status);   // CaptureYoshi, YoshiEgg
}

const StateDef *ssb64_special_state_def(s32 fkind, s32 status)
{
    const StateDef *d = NULL;
    if ((d = ssb64_entry_state(fkind, status)) != NULL) return d;                            // the Appear statuses (match start)
    if ((fkind == 8 || fkind == 10) && (d = multijump_state(status)) != NULL) return d;   // Kirby's and Jigglypuff's air jumps
    if ((d = ssb64_attack100_state(fkind, status)) != NULL) return d;                        // the third jab, the rapid jab
    if (fkind == 0 || fkind == 4) {   // nFTKindMario, nFTKindLuigi
        d = ssb64_mario_state(status);
        if (!d) d = ssb64_mario_special_state(status);
    }
    if (fkind == 1) d = ssb64_fox_state(status);     // nFTKindFox
    if (fkind == 7) d = ssb64_captain_state(status); // nFTKindCaptain
    if (fkind == 2) d = ssb64_donkey_state(status);  // nFTKindDonkey
    if (fkind == 3) d = ssb64_samus_state(status);   // nFTKindSamus
    if (fkind == 5) d = ssb64_link_state(status);    // nFTKindLink (Attack13 is the shared one, above)
    if (fkind == 11) d = ssb64_ness_state(status);   // nFTKindNess
    if (fkind == 9) d = ssb64_pikachu_state(status); // nFTKindPikachu
    if (fkind == 10) d = ssb64_purin_state(status);  // nFTKindPurin
    if (fkind == 8) d = ssb64_kirby_state(status);   // nFTKindKirby
    if (fkind == 6) d = ssb64_yoshi_state(status);   // nFTKindYoshi
    return d ? d : ssb64_tmpl_state(fkind, status);  // the approximate specials
}

const StateDef *ssb64_entity_state_def(const World *w, const Entity *e)
{
    if (e->sm.id >= SSB64_ST_SPECIALSTART) return ssb64_special_state_def(ssb64_char(w, e)->base.kind, e->sm.id);
    return ssb64_state_def(e->sm.id);
}

// --- shared with the other state files (ssb64_states.h) ----------------------------------------
void ssb64s_set(World *w, Entity *e, s32 st) { set(w, e, st); }
void ssb64s_wait_set(World *w, Entity *e) { wait_set(w, e); }
void ssb64s_fall_set(World *w, Entity *e) { fall_set(w, e); }
void ssb64s_wait_or_fall(World *w, Entity *e)
{
    if (e->situation == SM_GROUND) wait_set(w, e);
    else fall_set(w, e);
}
void ssb64s_set_ground(Entity *e) { set_ground(e); }
void ssb64s_set_air(Entity *e) { set_air(e); }
void ssb64s_stop_vel_all(Entity *e) { stop_vel_all(e); }
void ssb64s_clamp_air_x_max(const World *w, Entity *e) { clamp_air_x_max(w, e); }
void ssb64s_ground_friction(Entity *e, f32 friction) { ground_friction(e, friction); }
void ssb64s_ground_transfer_air(Entity *e) { ground_transfer_air(e); }
void ssb64s_phys_ground_friction(World *w, Entity *e) { phys_ground_friction(w, e); }
void ssb64s_phys_ground_transn(World *w, Entity *e) { phys_ground_transn(w, e); }
// ref: ftPhysicsApplyGroundFrictionOrTransN: root motion when the motion has it
void ssb64s_phys_ground_friction_or_transn(World *w, Entity *e)
{
    if (ssb64_ext(e)->anim_flags & SSB64_ANIM_TRANSN) phys_ground_transn(w, e);
    else phys_ground_friction(w, e);
}
void ssb64s_phys_air_drift_fastfall(World *w, Entity *e) { phys_air_drift_fastfall(w, e); }
// ref: ftPhysicsApplyAirVelDrift
void ssb64s_phys_air_drift(World *w, Entity *e)
{
    if (e->fighter.fastfall) VEL_AIR(e).y = -ATTR(w, e, tvel_fast);
    else gravity(e, ATTR(w, e, gravity), ATTR(w, e, tvel_base));
    if (!air_x_dec(e, ATTR(w, e, air_speed_max_x))) {
        air_x_stick(e, AIRDRIFT_CLAMP_RANGE_MIN, ATTR(w, e, air_accel), ATTR(w, e, air_speed_max_x));
        air_x_friction(e, ATTR(w, e, air_friction));
    }
}
// ref: ftPhysicsApplyAirVelFriction
void ssb64s_phys_air_friction(World *w, Entity *e)
{
    if (e->fighter.fastfall) VEL_AIR(e).y = -ATTR(w, e, tvel_fast);
    else gravity(e, ATTR(w, e, gravity), ATTR(w, e, tvel_base));
    if (!air_x_dec(e, ATTR(w, e, air_speed_max_x))) air_x_friction(e, ATTR(w, e, air_friction));
}
void ssb64s_map_on_cliff_edge(World *w, Entity *e) { map_on_cliff_edge(w, e); }
void ssb64s_map_fall_on_ground_break(World *w, Entity *e) { map_fall_on_ground_break(w, e); }
// ref: mpCommonSetFighterFallOnEdgeBreak: stop at the edge; fall only if the floor goes away
void ssb64s_map_fall_on_edge_break(World *w, Entity *e)
{
    if (!ssb64_env_ground(w, e, SM_EDGE_STOP)) fall_set(w, e);
}
bool ssb64s_map_on_edge(World *w, Entity *e) { return ssb64_env_ground(w, e, SM_EDGE_STOP); }
// ref: mpCommonUpdateFighterKinetics
void ssb64s_map_update_kinetics(World *w, Entity *e)
{
    if (e->situation == SM_AIR) {
        if (ssb64_env_air(w, e, 0) & SM_ENV_LANDED) set_ground(e);
    } else if (!ssb64_env_ground(w, e, SM_EDGE_RUN_OFF)) {
        set_air(e);
    }
}
void ssb64s_wait_interrupt(World *w, Entity *e) { wait_interrupt(w, e); }
void ssb64s_wait_or_landing(World *w, Entity *e) { wait_or_landing(w, e); }
void ssb64s_gravity(Entity *e, f32 g, f32 tvel) { gravity(e, g, tvel); }
void ssb64s_air_x_stick(Entity *e, s32 min, f32 vel, f32 clamp) { air_x_stick(e, min, vel, clamp); }
bool ssb64s_air_x_dec(Entity *e, f32 clamp) { return air_x_dec(e, clamp); }
void ssb64s_air_x_friction(Entity *e, f32 friction) { air_x_friction(e, friction); }
void ssb64s_landing_set(World *w, Entity *e) { landing_set(w, e); }
f32 ssb64s_material_friction(const Entity *e) { return kMaterialFriction[e->coll.floor_material & 15]; }
// ref: ftCommonGuardKneeBendCheckInterruptGuard / ftCommonGuardPassCheckInterruptGuard (Z held)
bool ssb64s_gate_guard_kneebend(World *w, Entity *e)
{
    s32 src = kneebend_input(w, e, false);
    if (src == INPUT_NONE || !(e->input.hold & SM_BTN_Z)) return false;
    kneebend_set_status(w, e, SSB64_ST_GUARDKNEEBEND, src);
    return true;
}
bool ssb64s_gate_guard_pass(World *w, Entity *e)
{
    if (!pass_input(e) || !(e->input.hold & SM_BTN_Z)) return false;
    pass_set_param(w, e, SSB64_ST_GUARDPASS, 1.0F, SSB64_PRESERVE_NONE);
    return true;
}
void ssb64s_fall_interrupt(World *w, Entity *e) { air_interrupt(w, e); }

// --- Acting out of lag (rule.act.*; the rhythm fight's mode, research/ui/rhythm_fight.md §16, research/rules/knobs.md part 3) ----------------
// Melee's rules (melee_states.c melee_act_cancel) on SSB64's statuses: each names a frame of a lag status (e->sm.frame: frames since entering
// it, hitlag included) from which a NEW input (a button tapped, or a stick crossing its tap threshold this tick) leaves it through the
// gates the status's own end leads to: Wait's on the ground (ftCommonWaitProcInterrupt), Fall's in the air (ftCommonFallProcInterrupt).
// That is the game's own way out moved earlier: the damage statuses end in Wait or Fall (ftCommonDamageCommonProcUpdate), a landing in
// Wait. Every rule's default is -1 (the game's own: never), so without the mode's commits nothing changes. Not SSB64 behaviour: a mode rule.
static u32 act_rule(s32 id)
{
    if ((id >= SSB64_ST_DAMAGEHI1 && id <= SSB64_ST_DAMAGEFLYROLL) || id == SSB64_ST_DAMAGEFALL) return SM_P_RULE_ACT_HITSTUN;
    if (id >= SSB64_ST_GUARDON && id <= SSB64_ST_GUARDSETOFF) return SM_P_RULE_ACT_SHIELDSTUN;
    if (id == SSB64_ST_LANDINGLIGHT || id == SSB64_ST_LANDINGHEAVY || id == SSB64_ST_LANDINGFALLSPECIAL ||
        (id >= SSB64_ST_LANDINGAIRN && id <= SSB64_ST_LANDINGAIRNULL))
        return SM_P_RULE_ACT_LANDING;
    if (id == SSB64_ST_ESCAPEF || id == SSB64_ST_ESCAPEB) return SM_P_RULE_ACT_DODGE;
    if ((id >= SSB64_ST_DOWNBOUNCED && id <= SSB64_ST_PASSIVESTANDB) || id == SSB64_ST_PASSIVE) return SM_P_RULE_ACT_GETUP;
    if (id == SSB64_ST_REBOUNDWAIT || id == SSB64_ST_REBOUND) return SM_P_RULE_ACT_REBOUND;
    return SM_P_NONE;
}

// Turbo-always (World.rules.turbo & 4, the rhythm fight's end-lag rule; Melee's is melee_states.c melee_turbo_cancel_always): one of the
// common normals (jab to the aerials, nFTCommonStatusAttack11..AttackAirLw) left at any frame for the action a new input asks. SSB64's
// module has only this bit (no Turbo Mode on a connect: bits 0 and 1).
static bool turbo_always(const World *w, const Entity *e) { return (w->rules.turbo & 4) && e->sm.id >= SSB64_ST_ATTACK11 && e->sm.id <= SSB64_ST_ATTACKAIRLW; }

bool ssb64_act_window(const World *w, const Entity *e)
{
    if (e->fighter.hitlag > 0) return false;
    if (turbo_always(w, e)) return true;
    const u32 sym = act_rule(e->sm.id);
    if (sym == SM_P_NONE) return false;
    f32 v = sm_rule_f(sym, SM_PARAM_GAME_SSB64, (u32)w->tick), c;
    if (sm_param_committed(&w->params, sym, SM_PARAM_GAME_SSB64, &c)) v = c;   // (the World's own edits, so a read outside a tick agrees)
    return v >= 0.0F && e->sm.frame >= (u32)(s32)(v + 0.5F);
}

static u32 s_act_cancels;
u32 ssb64_act_cancels(void) { return s_act_cancels; }

bool ssb64_act_cancel(World *w, Entity *e)
{
    if ((act_rule(e->sm.id) == SM_P_NONE && !turbo_always(w, e)) || e->fighter.hitlag > 0) return false;
    const SSB64Ext *x = ssb64_ext(e);
    const bool fresh = (e->input.tap & (SM_BTN_A | SM_BTN_B | SM_BTN_Z | SM_BTN_R | SM_BTN_CU | SM_BTN_CD | SM_BTN_CL | SM_BTN_CR)) || x->tap_stick_x == 1 || x->tap_stick_y == 1;
    if (!fresh || !ssb64_act_window(w, e)) return false;
    const s32 id0 = e->sm.id;
    if (e->situation == SM_GROUND) wait_interrupt(w, e);
    else air_interrupt(w, e);
    if (e->sm.id == id0) return false;
    s_act_cancels++;
    return true;
}
void ssb64s_anim_end_wait(World *w, Entity *e) { anim_end_wait(w, e); }
void ssb64s_anim_end_fall(World *w, Entity *e) { anim_end_fall(w, e); }
void ssb64s_cliffcatch_set(World *w, Entity *e) { cliffcatch_set(w, e); }
u32 ssb64s_cliff_flag(Entity *e) { return cliff_flag(e); }
bool ssb64s_gate_kneebend(World *w, Entity *e) { return gate_kneebend(w, e); }
bool ssb64s_gate_pass(World *w, Entity *e) { return gate_pass(w, e); }
bool ssb64s_ground_gates(World *w, Entity *e) { return run_gates(w, e, kGroundGates); }
f32 ssb64s_stick_angle(const Entity *e)
{
    return syUtilsArcTan2((f32)e->input.stick_y, (f32)s64_iabs(e->input.stick_x));   // ref: ftParamGetStickAngleRads
}

// --- the cross-game ledge (XgRules; research/crossgame.md §1.5) -------------------------------------------
// ledge_held: the line whose end this fighter holds and its facing there; ledge_release: another game's
// catch took it (xg_ledge_trump).
s32 ssb64_ledge_held(const World *w, const Entity *e, s32 *facing)
{
    (void)w;
    if (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_SSB64 || e->situation != SM_LEDGE) return -1;
    *facing = e->posture.facing;
    return e->coll.cliff_line;
}

// SSB64 has no trumped state: it lets go as from CliffWait (the drop), with the regrab lockout.
void ssb64_ledge_release(World *w, Entity *e)
{
    if (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_SSB64 || e->situation != SM_LEDGE) return;
    ssb64_ext(e)->cliffcatch_wait = ssb64_cliff_regrab_wait(w);
    cliff_release(w, e);
    fall_set(w, e);
}

// --- split matches (ssb64_split.c, research/crossgame.md §18.3) -----------------------------------
// The squat's frames left: the ticks until kneebend_update's count reaches the squat's length (>= 1).
s32 ssb64s_kneebend_left(World *w, const Entity *e)
{
    const KneeBendVars *v = (const KneeBendVars *)e->sm.vars;
    f32 f = v->anim_frame, s = ssb64_ext((Entity *)e)->anim_speed, len = ATTR(w, (Entity *)e, kneebend_anim_length);
    s32 k = 0;
    do {
        f += s;
        k++;
    } while (!(len <= f) && k < 4096);
    return k;
}

// A twin waking in its squat with n frames left (the ticks until its jump): a button jump while a C button is held
// (its release in the squat's first frames still makes a short hop), a stick jump while the stick is up, else the
// button jump already released (a short hop).
void ssb64s_kneebend_split(World *w, Entity *e, s32 n)
{
    const InputRaw *in = &e->input.raw;
    bool button = (in->buttons & BTN_C) != 0, stick = !button && in->stick_y >= KNEEBEND_STICK_RANGE_MIN;
    kneebend_set_status(w, e, SSB64_ST_KNEEBEND, stick ? INPUT_STICK : INPUT_BUTTON);
    KneeBendVars *v = VARS(e, KneeBendVars);
    v->jump_force = in->stick_y;
    v->is_shorthop = !button && !stick;
    f32 len = ATTR(w, e, kneebend_anim_length), s = ANIM_SPEED(e);
    v->anim_frame = len - ((f32)(n < 1 ? 1 : n) - 0.5F) * s;   // (half a step short: n steps reach it)
}

// --- the common checks a fighter's own statuses reuse (Donkey Kong's cargo hold, ssb64_ft_donkey.c) ---
s32 ssb64s_walk_status(s32 stick_x) { return walk_status(stick_x); }                    // ftCommonWalkGetWalkStatus
void ssb64s_walk_physics(World *w, Entity *e) { walk_physics(w, e); }                   // ftCommonWalkProcPhysics
// ref: ftCommonWaitCheckInputSuccess / ftCommonWalkCheckInputSuccess / ftCommonTurnCheckInputSuccess
bool ssb64s_input_wait(const Entity *e) { return ((STICK_X(e) * LR(e)) < 0) || (iabs(STICK_X(e)) < 8); }
bool ssb64s_input_walk(const Entity *e) { return (STICK_X(e) * LR(e)) >= 8; }
bool ssb64s_input_turn(const Entity *e) { return (STICK_X(e) * LR(e)) <= TURN_STICK_RANGE_MIN; }
// ref: ftCommonKneeBendGetInputTypeCommon: 1 the stick, 2 a C button, 0 none
s32 ssb64s_kneebend_input_common(const World *w, Entity *e) { return kneebend_input(w, e, false); }
bool ssb64s_kneebend_button_release(const Entity *e) { return (e->input.release & BTN_C) != 0; }
void ssb64s_jump_force_button(s32 stick_x, s32 *out_x, s32 *out_y, bool shorthop) { jump_force_button(stick_x, out_x, out_y, shorthop); }
bool ssb64s_input_pass(Entity *e) { return pass_input(e); }                            // ftCommonPassCheckInputSuccess
void ssb64s_pass_set_param(World *w, Entity *e, s32 status, f32 frame_begin, u32 preserve)
{
    pass_set_param(w, e, status, frame_begin, preserve);                                // ftCommonPassSetStatusParam
}
