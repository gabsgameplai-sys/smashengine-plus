// melee_ft_marth.c — Marth and Roy (ref: melee src/melee/ft/kinds/ftMars, ftEmblem): their specials.
// Roy's state table (ftFe_Init_MotionStateTable) runs Marth's code; only his attributes and the
// counter's damage scaling (ftMars_SpecialLwHit_ApplyDamage, Roy only) differ.
//   - neutral B, Shield Breaker (ftmarsspecialn.c): Start, a charge Loop (B held, up to x0 * 30
//     frames), End0 (released: damage x4 + frames/30 * x8) or End1 (full charge);
//   - side B, Dancing Blade (ftmarsspecials.c): S1 then S2 (Hi/Lw), S3 and S4 (Hi/S/Lw), each
//     taken by an A/B press inside the script's window (cmd_vars[0]) unless pressed too early
//     (cmd_vars[1]);
//   - up B, Dolphin Slash (ftmarsspecialhi.c): the root motion turned by the stick's angle, then
//     the helpless fall;
//   - down B, Counter (ftmarsspeciallw.c): a counter bubble (the shield hit machinery,
//     melee_shield_set) whose hit starts SpecialLwHit.
// Cosmetic callbacks (the effects of accessory4_cb, Fighter_SetEffectHitlagCallbacks) are not
// simulated. Dolphin Slash catches a ledge once it falls (melee_cliff_catch).
#include "melee_effect.h"
#include "melee_env.h"
#include "melee_kirby.h"
#include "melee_math.h"
#include "melee_specials.h"

#define X(e) melee_ext(e)
#define H(e) (&melee_ext(e)->h)
#define IN(e) (&melee_ext(e)->in)
#define LSX(e) (IN(e)->lstick[0][0])
#define LSY(e) (IN(e)->lstick[0][1])
#define FACING(e) ((f32)(e)->posture.facing)
#define SELF(e) ((e)->kin.ch[KIN_SELF])
#define SACC(e) ((e)->kin.ch[KIN_GAME1])
#define GRV(e) ((e)->kin.ch[KIN_SELF_GROUND].x)
#define GACC1(e) ((e)->kin.ch[KIN_GAME2].x)
#define DA(w, e) melee_special_attr((w), (e))
#define PAD_A (1u << 8)
#define PAD_B (1u << 9)
#define PAD_AB (PAD_A | PAD_B)

// ftMs_MS_* (ref: ftMars/forward.h)
enum {
    MS_SPECIALNSTART = 341, MS_SPECIALNLOOP, MS_SPECIALNEND0, MS_SPECIALNEND1, MS_SPECIALAIRNSTART,
    MS_SPECIALAIRNLOOP, MS_SPECIALAIRNEND0, MS_SPECIALAIRNEND1,
    MS_SPECIALS1, MS_SPECIALS2HI, MS_SPECIALS2LW, MS_SPECIALS3HI, MS_SPECIALS3S, MS_SPECIALS3LW, MS_SPECIALS4HI,
    MS_SPECIALS4S, MS_SPECIALS4LW, MS_SPECIALAIRS1, MS_SPECIALAIRS2HI, MS_SPECIALAIRS2LW, MS_SPECIALAIRS3HI,
    MS_SPECIALAIRS3S, MS_SPECIALAIRS3LW, MS_SPECIALAIRS4HI, MS_SPECIALAIRS4S, MS_SPECIALAIRS4LW,
    MS_SPECIALHI, MS_SPECIALAIRHI, MS_SPECIALLW, MS_SPECIALLWHIT, MS_SPECIALAIRLW, MS_SPECIALAIRLWHIT,
    MS_MS_COUNT,
    SM_BASE = 295,   // ftMs_SM_SpecialNStart = ftCo_SM_Count; the submotions follow the states' order
};
enum { MOVE_SPECIALN = 18, MOVE_SPECIALS = 19, MOVE_SPECIALHI = 20, MOVE_SPECIALLW = 21 };   // FtMoveId
enum { CB_COUNTER = MCB_SPECIAL };   // shield_hit_cb: ftMs_SpecialLw_80139140

// Motion vars (mv.ms, ref: ftMars/types.h): specialn.cur_frame, specials.x0 and speciallw.x0 are
// the first word; Fighter.lstick_angle (reset by every motion change) is kept past them.
enum { MV_X0 = 0x0, MV_LSTICK_ANGLE = 0x20 };
// Fighter.u.ms.x222C: the air side-B's rise is used (in sm.inst)
#define X222C(e) (*(s32 *)&(e)->sm.inst[0])

// Motion flags of the ground/air switches (the decomp's literal masks).
#define MF_N_START ((1u << 2) | (1u << 7) | (1u << 12) | (1u << 14) | (1u << 18) | (1u << 19) | (1u << 22) | (1u << 26) | (1u << 27))
#define MF_N_LOOP (MF_N_START | (1u << 1) | (1u << 9) | (1u << 11))
#define MF_N_END (MF_N_START | (1u << 1) | (1u << 3))
#define MF_S_SWITCH (MF_GROUND_AIR_COLL | MF_KEEP_HIT_STATUS | MF_SKIP_HIT | (1u << 17))
#define MF_LW_SWITCH (MF_GROUND_AIR_COLL | MF_KEEP_HIT_STATUS | MF_SKIP_HIT)
#define MF_LWHIT_SWITCH (MF_LW_SWITCH | MF_KEEP_GFX)
#define MF_SKIP_ATTACK_COUNT (1u << 25)

// --- shared pieces (ref: ft_081B.c, ft_084E.c, ftcommon.c) ----------------------------------------

static bool ground_run_off(World *w, Entity *e) { return melee_env_ground(w, e, MELEE_GROUND_RUN_OFF, 5); }   // ft_80082708
static bool ground_stop(World *w, Entity *e) { return melee_env_ground(w, e, MELEE_GROUND_STOP, 5); }         // ft_800827A0
static bool air_land(World *w, Entity *e) { return melee_env_air(w, e, 0, true); }                           // ft_80081D0C

// ref: ft_084E.c:ft_80084FA8 (root motion or traction)
static void phys_root_or_friction(World *w, Entity *e)
{
    f32 friction = ATTR(w, e, ground_friction);
    if (sm_absf(GRV(e)) > ATTR(w, e, walk_max_vel)) friction *= CD(w, friction_when_above_walk_speed);
    if (X(e)->anim_flags & (1u << 31)) GACC1(e) = X(e)->transn_off.z * FACING(e) - GRV(e);
    else melee_gr_deaccel(e, friction);
    melee_self_from_ground(w, e);
}

// ref: ftcommon.c:ftCommon_CalcSelfAccel_DriftSimple
static void drift_simple(World *w, Entity *e, f32 threshold, f32 accel_max, f32 target_max)
{
    f32 accel = 0.0F, target = 0.0F;
    if (sm_absf(LSX(e)) >= threshold) {
        accel = LSX(e) * accel_max;
        target = LSX(e) * target_max;
    }
    melee_self_accel_to_vel(w, e, SELF(e).x, accel, target, ATTR(w, e, aerial_friction));
}

// ref: ftcommon.c:ftCommon_CalcSelfAccel_DeaccelQuickAir
static void deaccel_quick_air(World *w, Entity *e)
{
    f32 vel = SELF(e).x, accel;
    if (sm_absf(vel) > ATTR(w, e, air_drift_max)) {
        accel = CD(w, aerial_friction_oob);
        if (sm_absf(accel) >= sm_absf(vel)) accel = -vel;
        else if (vel > 0.0F) accel = -CD(w, aerial_friction_oob);
    } else {
        accel = ATTR(w, e, aerial_friction);
        if (sm_absf(accel) >= sm_absf(vel)) accel = -vel;
        else if (vel > 0.0F) accel = -ATTR(w, e, aerial_friction);
    }
    SACC(e).x = accel;
}

static void wait_or_fall_end(World *w, Entity *e)
{
    if (melee_anim_remaining(e)) return;
    if (e->situation == SM_GROUND) melee_wait_enter(w, e, 0.0F);   // ft_8008A2BC
    else melee_fall_enter(w, e);
}

static void change_keep_frame(World *w, Entity *e, s32 msid, u32 mflags)
{
    melee_change_motion(w, e, msid, mflags, X(e)->anim_frame, 1.0F, 0.0F);
}

// --- neutral B: Shield Breaker (ref: ftmarsspecialn.c) --------------------------------------------

// Kirby with Marth's or Roy's hat runs the same neutral special (ref: ftKirby/ftkirbyspecialmars.c) under his own motion states
// (ftKb_MS_MsSpecialNStart .., FeSpecialNStart ..) and attributes (ftKb_DatAttrs.ms / .fe: the five words of MarsAttributes'
// start: charge, damage, damage per charge, the air preservation and the deceleration)
typedef struct MsN { s32 start, loop, end0, end1, astart, aloop, aend0, aend1; } MsN;
static const MsN kMsN = { MS_SPECIALNSTART, MS_SPECIALNLOOP, MS_SPECIALNEND0, MS_SPECIALNEND1, MS_SPECIALAIRNSTART,
                          MS_SPECIALAIRNLOOP, MS_SPECIALAIRNEND0, MS_SPECIALAIRNEND1 };
static const MsN kKbMsN = { 492, 493, 494, 495, 496, 497, 498, 499 }, kKbFeN = { 530, 531, 532, 533, 534, 535, 536, 537 };
static bool kirby_hat(const World *w, const Entity *e) { return melee_char(w, e)->base.kind == MELEE_FT_KIRBY; }
static s32 hat_kind(const World *w, const Entity *e) { return kirby_hat(w, e) ? melee_kb_cvars(e)->hat : melee_char(w, e)->base.kind; }
static const MsN *msn(const World *w, const Entity *e)
{
    if (!kirby_hat(w, e)) return &kMsN;
    return hat_kind(w, e) == MELEE_FT_MARS ? &kKbMsN : &kKbFeN;
}
static const u8 *na(const World *w, const Entity *e)
{
    if (kirby_hat(w, e)) return melee_special_attr(w, e) + (hat_kind(w, e) == MELEE_FT_MARS ? 0x35C : 0x370);
    return DA(w, e);
}

// x21EC = ftMs_SpecialN_80136730 runs inside the motion change, before the script: the same as
// clearing first
static void specialn_reset(Entity *e)
{
    CMD_VAR(e, 0) = 0;
    MV_I(e, MV_X0) = 0;
}

static void specialn_enter(World *w, Entity *e)
{
    GRV(e) /= MarsAttributes_specialn_friction(na(w, e));
    specialn_reset(e);
    melee_change_motion(w, e, msn(w, e)->start, MF_NONE, 0.0F, 1.0F, 0.0F);
    melee_anim_step(w, e);
}

static void specialairn_enter(World *w, Entity *e)
{
    SELF(e).x /= MarsAttributes_specialn_friction(na(w, e));
    if (SELF(e).y <= 0.0F) SELF(e).y = 0.0F;
    specialn_reset(e);
    melee_change_motion(w, e, msn(w, e)->astart, MF_NONE, 0.0F, 1.0F, 0.0F);
    melee_anim_step(w, e);
}

// ref: ftMs_SpecialNStart_Anim / ftMs_SpecialAirNStart_Anim (80136E74 / 80136EAC, doStartAnim): the loop, then the
// charge's glow (ftCo_800BFFD0: colour animation 99, Roy's 100; a cosmetic event, melee_effect.h)
static void start_loop(World *w, Entity *e, s32 msid)
{
    melee_change_motion(w, e, msid, (1u << 9) | (1u << 12), 0.0F, 1.0F, 0.0F);
    melee_gfx_colanim(w, e, hat_kind(w, e) == MELEE_FT_MARS ? 99 : 100, 0);
}
static void specialnstart_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) start_loop(w, e, msn(w, e)->loop);
}
static void specialairnstart_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) start_loop(w, e, msn(w, e)->aloop);
}

static void specialnstart_phys(World *w, Entity *e)
{
    melee_gr_deaccel(e, MarsAttributes_specialn_start_friction(na(w, e)));
    melee_self_from_ground(w, e);
}
static void specialairnstart_phys(World *w, Entity *e)
{
    melee_fall_basic(w, e);
    melee_self_deaccel(e, MarsAttributes_specialn_start_friction(na(w, e)));
}

// ref: ftMs_SpecialN_80136A1C / 80136A7C
static void specialnstart_coll(World *w, Entity *e)
{
    if (!ground_run_off(w, e)) melee_ground_to_air(w, e, msn(w, e)->astart, MF_N_START);
}
static void specialairnstart_coll(World *w, Entity *e)
{
    if (air_land(w, e)) melee_air_to_ground(w, e, msn(w, e)->start, MF_N_START);
}

// ref: ftMs_SpecialN_80137354 / 801373B8 (End starts at frame 1)
static void specialn_end(World *w, Entity *e, bool air)
{
    const MsN *m = msn(w, e);
    s32 msid = air ? (CMD_VAR(e, 0) ? m->aend1 : m->aend0) : (CMD_VAR(e, 0) ? m->end1 : m->end0);
    melee_change_motion(w, e, msid, MF_NONE, 1.0F, 1.0F, 0.0F);
    // ref: ftmars.c:ftMs_SpecialN_801365A8 / 8013666C (accessory4_cb, run in Fighter_procCollPos the same tick):
    // the swing's sweep on the root joint: Marth 0x4F2 / 0x4F3, Roy 0x511 / 0x512 (ground / air), and Kirby's copies their
    // own (ftkirbyspecialmars.c:fn_8010B1F4, the accessory4_cb ftKb_SpecialNPe_8010C1E8 and its ground twin set: Marth's hat
    // 0x4B4 / 0x4B5, Roy's 0x4B8 / 0x4B9, from EfKbMs / EfKbFe). It sets x2219_b0, so the next motion change without KeepGfx
    // ends it. Presentation only: the sim keeps no state for it.
    s32 kind = hat_kind(w, e);
    if (kind == MELEE_FT_MARS || kind == MELEE_FT_EMBLEM) {
        u32 gfx = kirby_hat(w, e) ? (kind == MELEE_FT_MARS ? 0x4B4u : 0x4B8u) : (kind == MELEE_FT_MARS ? 0x4F2u : 0x511u);
        melee_gfx_joint(w, e, gfx + (air ? 1u : 0u), MEK_ATTACH, 0, v3(0.0F, 0.0F, 0.0F), 0.0F, 0.0F, MEF_DESTROY_ON_CHANGE);
    }
}

// ref: ftmarsspecialn.c doLoopAnim: a full charge ends it
static void loop_anim(World *w, Entity *e, bool air)
{
    MV_I(e, MV_X0) += 1;
    if (MV_I(e, MV_X0) > MarsAttributes_x0(na(w, e)) * 30) {
        CMD_VAR(e, 0) = 1;
        specialn_end(w, e, air);
    }
}
static void specialnloop_anim(World *w, Entity *e) { loop_anim(w, e, false); }
static void specialairnloop_anim(World *w, Entity *e) { loop_anim(w, e, true); }

// ref: doLoopIasa: B released
static void loop_iasa(World *w, Entity *e, bool air)
{
    if (!(IN(e)->held[0] & PAD_B)) {
        CMD_VAR(e, 0) = 0;
        specialn_end(w, e, air);
    }
}
static void specialnloop_iasa(World *w, Entity *e) { loop_iasa(w, e, false); }
static void specialairnloop_iasa(World *w, Entity *e) { loop_iasa(w, e, true); }

static void specialnloop_coll(World *w, Entity *e)
{
    if (!ground_run_off(w, e)) melee_ground_to_air(w, e, msn(w, e)->aloop, MF_N_LOOP);
}
static void specialairnloop_coll(World *w, Entity *e)
{
    if (air_land(w, e)) melee_air_to_ground(w, e, msn(w, e)->loop, MF_N_LOOP);
}

// ref: ftmarsspecialn.c inlineA0: a released charge sets the damage of each hitbox made this frame
static void end_anim(World *w, Entity *e, bool air)
{
    if (CMD_VAR(e, 0) == 0) {
        const u8 *da = na(w, e);
        for (u32 i = 0; i < 4; i++)
            if (e->hit.hb[i].state == SM_HB_NEW)
                melee_hitbox_set_damage(w, e, i, (u32)(f32)(MarsAttributes_x4(da) + MV_I(e, MV_X0) / 30 * MarsAttributes_x8(da)));
    }
    if (!melee_anim_remaining(e)) {
        if (air) melee_fall_enter(w, e);
        else melee_wait_enter(w, e, 0.0F);
    }
}
static void specialnend_anim(World *w, Entity *e) { end_anim(w, e, false); }
static void specialairnend_anim(World *w, Entity *e) { end_anim(w, e, true); }

// ref: ftMs_SpecialN_801371FC / 801372A8
static void specialnend_coll(World *w, Entity *e)
{
    if (!ground_run_off(w, e)) melee_ground_to_air(w, e, CMD_VAR(e, 0) ? msn(w, e)->aend1 : msn(w, e)->aend0, MF_N_END);
}
static void specialairnend_coll(World *w, Entity *e)
{
    if (air_land(w, e)) melee_air_to_ground(w, e, CMD_VAR(e, 0) ? msn(w, e)->end1 : msn(w, e)->end0, MF_N_END);
}

// --- side B: Dancing Blade (ref: ftmarsspecials.c) ------------------------------------------------

static void specials_start(World *w, Entity *e)
{
    CMD_VAR(e, 1) = 0;
    CMD_VAR(e, 0) = 0;
    MV_I(e, MV_X0) = 0;
    melee_change_motion(w, e, e->situation == SM_GROUND ? MS_SPECIALS1 : MS_SPECIALAIRS1, MF_NONE, 0.0F, 1.0F, 0.0F);
    melee_anim_step(w, e);
}

static void specials_enter(World *w, Entity *e)
{
    SELF(e).y = 0.0F;
    specials_start(w, e);
}

static void specialairs_enter(World *w, Entity *e)
{
    const u8 *da = DA(w, e);
    SELF(e).x = SELF(e).x / MarsAttributes_x14(da);
    if (X222C(e) == 0) {
        X222C(e) = 1;
        SELF(e).y = MarsAttributes_x1C(da);
    } else {
        SELF(e).y = 0.0F;
    }
    specials_start(w, e);
}

// ref: ftMs_SpecialS_80137A9C / 80137E0C / 80138148: the next swing, up/down by the stick; x21EC
// (ftMs_SpecialS_80137A68) makes it a new attack instance
static void specials_next(World *w, Entity *e, s32 stage)
{
    CMD_VAR(e, 1) = 0;
    CMD_VAR(e, 0) = 0;
    bool gr = e->situation == SM_GROUND;
    f32 th = CD(w, x21C);
    s32 msid;
    if (stage == 2) {
        msid = LSY(e) > th ? (gr ? MS_SPECIALS2HI : MS_SPECIALAIRS2HI) : (gr ? MS_SPECIALS2LW : MS_SPECIALAIRS2LW);
    } else {
        s32 base = stage == 3 ? (gr ? MS_SPECIALS3HI : MS_SPECIALAIRS3HI) : (gr ? MS_SPECIALS4HI : MS_SPECIALAIRS4HI);
        msid = LSY(e) > th ? base : LSY(e) < -th ? base + 2 : base + 1;
    }
    melee_new_attack_instance(w, e);
    melee_change_motion(w, e, msid, MF_SKIP_ATTACK_COUNT, 0.0F, 1.0F, 0.0F);
}

// ref: ftMs_SpecialAirS1_IASA / SpecialS2_IASA / SpecialS3_IASA
static void specials_iasa(World *w, Entity *e, s32 next)
{
    if (CMD_VAR(e, 0) != 0) {
        if (CMD_VAR(e, 1) == 0 && (IN(e)->pressed & PAD_AB)) specials_next(w, e, next);
    } else if (IN(e)->pressed & PAD_AB) {
        CMD_VAR(e, 1) = 1;
    }
}
static void specials1_iasa(World *w, Entity *e) { specials_iasa(w, e, 2); }
static void specials2_iasa(World *w, Entity *e) { specials_iasa(w, e, 3); }
static void specials3_iasa(World *w, Entity *e) { specials_iasa(w, e, 4); }

// ref: ftMs_SpecialAirS1_Phys / SpecialS2_Phys
static void specials12_phys(World *w, Entity *e)
{
    if (e->situation == SM_GROUND) {
        melee_phys_ground_friction(w, e);
    } else {
        const u8 *da = DA(w, e);
        melee_fall_step(e, MarsAttributes_x20(da), MarsAttributes_x24(da));
        melee_self_deaccel(e, MarsAttributes_x18(da));
    }
}

// ref: ftMs_SpecialS3_Phys / SpecialS4_Phys (ft_80085204: TransN's x)
static void specials34_phys(World *w, Entity *e)
{
    if (e->situation == SM_GROUND) {
        phys_root_or_friction(w, e);
    } else {
        const u8 *da = DA(w, e);
        melee_fall_step(e, MarsAttributes_x20(da), MarsAttributes_x24(da));
        SELF(e).x = X(e)->transn_off.z * FACING(e);
    }
}

// The ground and air versions of each swing are 9 states apart.
static void specials_coll(World *w, Entity *e)
{
    if (e->situation == SM_GROUND) {
        if (!ground_stop(w, e)) {
            melee_to_air(e);   // ftCommon_8007D5D4
            change_keep_frame(w, e, e->sm.id + 9, MF_S_SWITCH);
        }
    } else if (air_land(w, e)) {
        X222C(e) = 0;
        melee_land_from_air(w, e);   // ftCommon_8007D7FC
        change_keep_frame(w, e, e->sm.id - 9, MF_S_SWITCH);
    }
}

// --- up B: Dolphin Slash (ref: ftmarsspecialhi.c) ------------------------------------------------

static void specialhi_start(World *w, Entity *e, s32 msid)
{
    CMD_VAR(e, 2) = 0;
    CMD_VAR(e, 1) = 0;
    CMD_VAR(e, 0) = 0;
    H(e)->throw_flags = 0;
    MV_F(e, MV_LSTICK_ANGLE) = 0.0F;   // Fighter.lstick_angle, cleared by the motion change
    melee_change_motion(w, e, msid, MF_NONE, 0.0F, 1.0F, 0.0F);
    melee_anim_step(w, e);
}

static void specialhi_enter(World *w, Entity *e) { specialhi_start(w, e, MS_SPECIALHI); }

static void specialairhi_enter(World *w, Entity *e)
{
    SELF(e).y = 0.0F;
    SELF(e).x *= MarsAttributes_x3C(DA(w, e));
    specialhi_start(w, e, MS_SPECIALAIRHI);
}

static void specialhi_anim(World *w, Entity *e)
{
    const u8 *da = DA(w, e);
    if (!melee_anim_remaining(e)) melee_fallspecial_enter(w, e, 0, 1, false, MarsAttributes_x28(da), MarsAttributes_x2C(da));
}

// ref: ftMs_SpecialHi_IASA: the stick tilts the climb (until the script closes it), and the
// facing can turn when the script's throw flag 3 comes
static void specialhi_iasa(World *w, Entity *e)
{
    const u8 *da = DA(w, e);
    f32 ax = sm_absf(LSX(e));
    if (CMD_VAR(e, 0) == 0 && ax > MarsAttributes_x34(da)) {
        f32 a = MarsAttributes_x38(da) * ((ax - MarsAttributes_x34(da)) / (1.0F - MarsAttributes_x34(da)));
        const f32 deg = 3.14159265359F / 180.0F;
        a = LSX(e) > 0.0F ? -(deg * a) : (deg * a);
        if (sm_absf(a) > sm_absf(MV_F(e, MV_LSTICK_ANGLE))) MV_F(e, MV_LSTICK_ANGLE) = a;
    }
    MeleeHit *h = H(e);
    if (h->throw_flags & (1 << 3)) {   // ftCheckThrowB3
        h->throw_flags &= ~(1 << 3);
        if (sm_absf(LSX(e)) > MarsAttributes_x30(da)) {
            melee_update_facing(e);
            e->pose.bone[0].r[1] = (f32)(MELEE_PI_2 * (f64)e->posture.facing);
        }
    }
}

// ref: ft_084E.c:ft_80085154 (TransN turned by lstick_angle)
static void root_rotated(Entity *e)
{
    f32 ang = MV_F(e, MV_LSTICK_ANGLE);
    f32 c = melee_cosf(ang), s = melee_sinf(ang);
    f32 y = X(e)->transn_off.y, x = X(e)->transn_off.z * FACING(e);
    SELF(e).x = (x * c) - (y * s);
    SELF(e).y = (x * s) + (y * c);
}

static void rise_dir(Entity *e)
{
    s32 num = SELF(e).x < 0.0F ? -1 : 1;
    if (e->posture.facing != num) SELF(e).x *= -1.0F;
    if (X(e)->transn_off.y < 0.0F) CMD_VAR(e, 2) = 1;
}

static void hi_fall(World *w, Entity *e)
{
    const u8 *da = DA(w, e);
    melee_fall_step(e, MarsAttributes_x44(da), MarsAttributes_x48(da));
    drift_simple(w, e, 0.0F, ATTR(w, e, air_drift_stick_mul) * MarsAttributes_x28(da), ATTR(w, e, air_drift_max) * MarsAttributes_x28(da));
}

static void specialhi_phys(World *w, Entity *e)
{
    if (e->situation == SM_AIR) {
        if (CMD_VAR(e, 2) == 0) {
            root_rotated(e);
            rise_dir(e);
        } else {
            hi_fall(w, e);
        }
    } else {
        phys_root_or_friction(w, e);
    }
}

static void specialairhi_phys(World *w, Entity *e)
{
    if (CMD_VAR(e, 0) != 0) {
        if (CMD_VAR(e, 2) == 0) {
            const u8 *da = DA(w, e);
            root_rotated(e);
            SELF(e).x *= MarsAttributes_x40(da);
            SELF(e).y *= MarsAttributes_x40(da);
            SELF(e).z *= MarsAttributes_x40(da);
            rise_dir(e);
        } else {
            hi_fall(w, e);
        }
    } else {
        melee_fall_step(e, ATTR(w, e, gravity), ATTR(w, e, terminal_velocity));
        deaccel_quick_air(w, e);
    }
}

// ref: ftMs_SpecialHi_Coll: no landing (and no ledge) while rising or on the first falling frame;
// then the landing with the special's lag (ftMs_SpecialHi_80138884), or a ledge
static void specialhi_coll(World *w, Entity *e)
{
    if (e->situation == SM_AIR) {
        if (CMD_VAR(e, 0) == 0 || SELF(e).y >= 0.0F) {
            melee_env_air(w, e, MELEE_AIR_STAY_AIRBORNE, true);   // ft_80083B68
        } else if (CMD_VAR(e, 1) == 0) {
            CMD_VAR(e, 1) = 1;
            melee_env_air(w, e, MELEE_AIR_STAY_AIRBORNE, true);
        } else {
            u32 flags = MELEE_AIR_PLATFORM_CB | (X(e)->ledge_cooldown ? 0 : MELEE_AIR_LEDGE);   // ft_800831CC
            if (melee_env_air(w, e, flags, melee_land_platforms(w, e)))
                melee_landingfallspecial_enter(w, e, false, MarsAttributes_x2C(DA(w, e)));
            else if (!melee_walljump(w, e))   // (Marth has none: the window is reset)
                melee_cliff_catch(w, e);
        }
    } else if (!ground_stop(w, e)) {   // ft_80084104
        melee_fall_enter(w, e);
    }
}

// --- down B: Counter (ref: ftmarsspeciallw.c) ----------------------------------------------------

static void counter_shield(World *w, Entity *e)
{
    const u8 *da = DA(w, e);
    melee_shield_set(e, MarsAttributes_x64_x0_bone_id(da),
                     v3(MarsAttributes_x64_x4_offset_x(da), MarsAttributes_x64_x4_offset_y(da), MarsAttributes_x64_x4_offset_z(da)),
                     MarsAttributes_x64_x10_size(da), CB_COUNTER);
    H(e)->shield_flags |= MELEE_SHIELD_COUNTER;   // x221B_b1
}

static void specialLw_after_enter(Entity *e)
{
    CMD_VAR(e, 1) = 0;
    MV_I(e, MV_X0) = 0;
}

static void speciallw_enter(World *w, Entity *e)
{
    SELF(e).y = 0.0F;
    melee_change_motion(w, e, MS_SPECIALLW, MF_NONE, 0.0F, 1.0F, 0.0F);
    melee_anim_step(w, e);
    specialLw_after_enter(e);
}

static void specialairlw_enter(World *w, Entity *e)
{
    SELF(e).x /= MarsAttributes_x4C(DA(w, e));
    SELF(e).y = 0.0F;
    melee_change_motion(w, e, MS_SPECIALAIRLW, MF_NONE, 0.0F, 1.0F, 0.0F);
    melee_anim_step(w, e);
    specialLw_after_enter(e);
}

// ref: ftMs_SpecialLw_Anim: the script opens the window (cmd_vars[1] 1) and closes it (0)
static void lw_window(World *w, Entity *e)
{
    if (CMD_VAR(e, 1) == 1) {
        CMD_VAR(e, 1) = 2;
        counter_shield(w, e);
        H(e)->shield_unk0 = MarsAttributes_x60(DA(w, e));   // shield_unk1: items
    } else if (CMD_VAR(e, 1) == 0) {
        H(e)->shield_on = 0;   // x221B_b0
    }
}

static void speciallw_anim(World *w, Entity *e)
{
    lw_window(w, e);
    if (!melee_anim_remaining(e)) melee_wait_enter(w, e, 0.0F);
}

static void specialairlw_anim(World *w, Entity *e)
{
    lw_window(w, e);
    if (!melee_anim_remaining(e)) melee_fall_enter(w, e);
}

static void speciallw_phys(World *w, Entity *e) { melee_phys_ground_friction(w, e); }   // + ftColl_8007AEE0 (Place does it)

static void specialairlw_phys(World *w, Entity *e)
{
    const u8 *da = DA(w, e);
    melee_fall_step(e, MarsAttributes_x54(da), MarsAttributes_x58(da));
    melee_self_deaccel(e, MarsAttributes_x50(da));
}

// ref: ftMs_SpecialLw_80138D38 / 80138DD0: the bubble stays across the switch
static void speciallw_coll(World *w, Entity *e)
{
    if (!ground_stop(w, e)) {
        melee_ground_to_air(w, e, MS_SPECIALAIRLW, MF_LW_SWITCH);
        if (CMD_VAR(e, 1) == 2) counter_shield(w, e);
    }
}

static void specialairlw_coll(World *w, Entity *e)
{
    if (air_land(w, e)) {
        melee_air_to_ground(w, e, MS_SPECIALLW, MF_LW_SWITCH);
        if (CMD_VAR(e, 1) == 2) counter_shield(w, e);
    }
}

// ref: ftMs_SpecialLw_80139140 (shield_hit_cb): face the attacker, keep the scaled damage
// (Roy's), counterattack
static void counter_hit(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    e->posture.facing = h->shield_hit_dir < 0.0F ? -1 : 1;   // specialn_facing_dir
    s32 dmg = h->shield_hit;
    if (dmg > 0) MV_I(e, MV_X0) = (s32)((f32)dmg * MarsAttributes_x5C(DA(w, e)));
    melee_change_motion(w, e, e->situation == SM_GROUND ? MS_SPECIALLWHIT : MS_SPECIALAIRLWHIT, MF_NONE, 0.0F, 1.0F, 0.0F);
    h->cb_pre_hitlag = h->cb_post_hitlag = h->cb_accessory4 = MCB_NONE;
}

// ref: ftMars_SpecialLwHit_ApplyDamage (Roy only): the hitboxes made this frame take the damage
static void lwhit_damage(World *w, Entity *e)
{
    if (MV_I(e, MV_X0) > 0 && melee_char(w, e)->base.kind == MELEE_FT_EMBLEM)
        for (u32 i = 0; i < 4; i++)
            if (e->hit.hb[i].state == SM_HB_NEW) melee_hitbox_set_damage(w, e, i, (u32)MV_I(e, MV_X0));
}

static void speciallwhit_anim(World *w, Entity *e)
{
    lwhit_damage(w, e);
    if (!melee_anim_remaining(e)) melee_wait_enter(w, e, 0.0F);
}

static void specialairlwhit_anim(World *w, Entity *e)
{
    lwhit_damage(w, e);
    if (!melee_anim_remaining(e)) melee_fall_enter(w, e);
}

static void speciallwhit_coll(World *w, Entity *e)
{
    if (!ground_run_off(w, e)) melee_ground_to_air(w, e, MS_SPECIALAIRLWHIT, MF_LWHIT_SWITCH);
}

static void specialairlwhit_coll(World *w, Entity *e)
{
    if (air_land(w, e)) melee_air_to_ground(w, e, MS_SPECIALLWHIT, MF_LWHIT_SWITCH);
}

// --- the row ---------------------------------------------------------------------------------------

static void callback(World *w, Entity *e, u32 id, Entity *other)
{
    (void)other;
    if (id == CB_COUNTER) counter_hit(w, e);
}

// ref: ftCo_Landing.c:ftCo_Landing_Enter (Marth, Roy: u.ms.x222C)
static void on_landing(World *w, Entity *e, bool allow_interrupt)
{
    (void)w, (void)allow_interrupt;
    X222C(e) = 0;
}

// ref: ftmars.c:ftMs_Init_OnDeath / ftFe_Init_OnDeath (u.ms.x222C)
static void on_death(World *w, Entity *e)
{
    (void)w;
    X222C(e) = 0;
}

#define ST(id, name, upd, intr, phys, map, mv) \
    [(id) - MS_COUNT] = { { name, id, -1, upd, intr, phys, map }, SM_BASE + (id) - MS_COUNT, mv }
static const MeleeStateDef kStates[MS_MS_COUNT - MS_COUNT] = {
    ST(MS_SPECIALNSTART, "SpecialNStart", specialnstart_anim, NULL, specialnstart_phys, specialnstart_coll, MOVE_SPECIALN),
    ST(MS_SPECIALNLOOP, "SpecialNLoop", specialnloop_anim, specialnloop_iasa, melee_phys_ground_friction, specialnloop_coll, MOVE_SPECIALN),
    ST(MS_SPECIALNEND0, "SpecialNEnd0", specialnend_anim, NULL, melee_phys_ground_friction, specialnend_coll, MOVE_SPECIALN),
    ST(MS_SPECIALNEND1, "SpecialNEnd1", specialnend_anim, NULL, melee_phys_ground_friction, specialnend_coll, MOVE_SPECIALN),
    ST(MS_SPECIALAIRNSTART, "SpecialAirNStart", specialairnstart_anim, NULL, specialairnstart_phys, specialairnstart_coll, MOVE_SPECIALN),
    ST(MS_SPECIALAIRNLOOP, "SpecialAirNLoop", specialairnloop_anim, specialairnloop_iasa, melee_phys_air_hitstun, specialairnloop_coll, MOVE_SPECIALN),
    ST(MS_SPECIALAIRNEND0, "SpecialAirNEnd0", specialairnend_anim, NULL, melee_phys_air_hitstun, specialairnend_coll, MOVE_SPECIALN),
    ST(MS_SPECIALAIRNEND1, "SpecialAirNEnd1", specialairnend_anim, NULL, melee_phys_air_hitstun, specialairnend_coll, MOVE_SPECIALN),
    ST(MS_SPECIALS1, "SpecialS1", wait_or_fall_end, specials1_iasa, specials12_phys, specials_coll, MOVE_SPECIALS),
    ST(MS_SPECIALS2HI, "SpecialS2Hi", wait_or_fall_end, specials2_iasa, specials12_phys, specials_coll, MOVE_SPECIALS),
    ST(MS_SPECIALS2LW, "SpecialS2Lw", wait_or_fall_end, specials2_iasa, specials12_phys, specials_coll, MOVE_SPECIALS),
    ST(MS_SPECIALS3HI, "SpecialS3Hi", wait_or_fall_end, specials3_iasa, specials34_phys, specials_coll, MOVE_SPECIALS),
    ST(MS_SPECIALS3S, "SpecialS3S", wait_or_fall_end, specials3_iasa, specials34_phys, specials_coll, MOVE_SPECIALS),
    ST(MS_SPECIALS3LW, "SpecialS3Lw", wait_or_fall_end, specials3_iasa, specials34_phys, specials_coll, MOVE_SPECIALS),
    ST(MS_SPECIALS4HI, "SpecialS4Hi", wait_or_fall_end, NULL, specials34_phys, specials_coll, MOVE_SPECIALS),
    ST(MS_SPECIALS4S, "SpecialS4S", wait_or_fall_end, NULL, specials34_phys, specials_coll, MOVE_SPECIALS),
    ST(MS_SPECIALS4LW, "SpecialS4Lw", wait_or_fall_end, NULL, specials34_phys, specials_coll, MOVE_SPECIALS),
    ST(MS_SPECIALAIRS1, "SpecialAirS1", wait_or_fall_end, specials1_iasa, specials12_phys, specials_coll, MOVE_SPECIALS),
    ST(MS_SPECIALAIRS2HI, "SpecialAirS2Hi", wait_or_fall_end, specials2_iasa, specials12_phys, specials_coll, MOVE_SPECIALS),
    ST(MS_SPECIALAIRS2LW, "SpecialAirS2Lw", wait_or_fall_end, specials2_iasa, specials12_phys, specials_coll, MOVE_SPECIALS),
    ST(MS_SPECIALAIRS3HI, "SpecialAirS3Hi", wait_or_fall_end, specials3_iasa, specials34_phys, specials_coll, MOVE_SPECIALS),
    ST(MS_SPECIALAIRS3S, "SpecialAirS3S", wait_or_fall_end, specials3_iasa, specials34_phys, specials_coll, MOVE_SPECIALS),
    ST(MS_SPECIALAIRS3LW, "SpecialAirS3Lw", wait_or_fall_end, specials3_iasa, specials34_phys, specials_coll, MOVE_SPECIALS),
    ST(MS_SPECIALAIRS4HI, "SpecialAirS4Hi", wait_or_fall_end, NULL, specials34_phys, specials_coll, MOVE_SPECIALS),
    ST(MS_SPECIALAIRS4S, "SpecialAirS4S", wait_or_fall_end, NULL, specials34_phys, specials_coll, MOVE_SPECIALS),
    ST(MS_SPECIALAIRS4LW, "SpecialAirS4Lw", wait_or_fall_end, NULL, specials34_phys, specials_coll, MOVE_SPECIALS),
    ST(MS_SPECIALHI, "SpecialHi", specialhi_anim, specialhi_iasa, specialhi_phys, specialhi_coll, MOVE_SPECIALHI),
    ST(MS_SPECIALAIRHI, "SpecialAirHi", specialhi_anim, specialhi_iasa, specialairhi_phys, specialhi_coll, MOVE_SPECIALHI),
    ST(MS_SPECIALLW, "SpecialLw", speciallw_anim, NULL, speciallw_phys, speciallw_coll, MOVE_SPECIALLW),
    ST(MS_SPECIALLWHIT, "SpecialLwHit", speciallwhit_anim, NULL, melee_phys_ground_friction, speciallwhit_coll, MOVE_SPECIALLW),
    ST(MS_SPECIALAIRLW, "SpecialAirLw", specialairlw_anim, NULL, specialairlw_phys, specialairlw_coll, MOVE_SPECIALLW),
    ST(MS_SPECIALAIRLWHIT, "SpecialAirLwHit", specialairlwhit_anim, NULL, melee_phys_air_hitstun, specialairlwhit_coll, MOVE_SPECIALLW),
};
#undef ST

#define MARTH_ROW                                                                                            \
    .special_n = specialn_enter, .special_s = specials_enter, .special_hi = specialhi_enter,                 \
    .special_lw = speciallw_enter, .special_air_n = specialairn_enter, .special_air_s = specialairs_enter,     \
    .special_air_hi = specialairhi_enter, .special_air_lw = specialairlw_enter, .states = kStates,           \
    .nstates = MS_MS_COUNT - MS_COUNT, .on_landing = on_landing, .callback = callback, .on_death = on_death

const MeleeSpecials kMeleeSpecialsMars = { MARTH_ROW };
const MeleeSpecials kMeleeSpecialsEmblem = { MARTH_ROW };   // ftFe_Init_MotionStateTable: Marth's code

// =====================================================================================================
// Kirby's Marth and Roy copies (ref: ftKirby/ftkirbyspecialmars.c): the Shield Breaker above under his motion ids and
// animations (ftKb_SM_MsSpecialNStart .. / FeSpecialNStart ..)
// =====================================================================================================
#define KB_MS_ST(id, sm, name, anim_, iasa_, phys_, coll_) { { name, id, -1, anim_, iasa_, phys_, coll_ }, sm, 38 /* KbSpecialNMs */ }
#define KB_FE_ST(id, sm, name, anim_, iasa_, phys_, coll_) { { name, id, -1, anim_, iasa_, phys_, coll_ }, sm, 46 /* KbSpecialNFe */ }
const MeleeStateDef kMeleeKbMarsStates[16] = {
    KB_MS_ST(492, 427, "MsSpecialNStart", specialnstart_anim, NULL, specialnstart_phys, specialnstart_coll),
    KB_MS_ST(493, 428, "MsSpecialNLoop", specialnloop_anim, specialnloop_iasa, melee_phys_ground_friction, specialnloop_coll),
    KB_MS_ST(494, 429, "MsSpecialNEnd0", specialnend_anim, NULL, melee_phys_ground_friction, specialnend_coll),
    KB_MS_ST(495, 430, "MsSpecialNEnd1", specialnend_anim, NULL, melee_phys_ground_friction, specialnend_coll),
    KB_MS_ST(496, 431, "MsSpecialAirNStart", specialairnstart_anim, NULL, specialairnstart_phys, specialairnstart_coll),
    KB_MS_ST(497, 432, "MsSpecialAirNLoop", specialairnloop_anim, specialairnloop_iasa, melee_phys_air_hitstun, specialairnloop_coll),
    KB_MS_ST(498, 433, "MsSpecialAirNEnd0", specialairnend_anim, NULL, melee_phys_air_hitstun, specialairnend_coll),
    KB_MS_ST(499, 434, "MsSpecialAirNEnd1", specialairnend_anim, NULL, melee_phys_air_hitstun, specialairnend_coll),
    KB_FE_ST(530, 465, "FeSpecialNStart", specialnstart_anim, NULL, specialnstart_phys, specialnstart_coll),
    KB_FE_ST(531, 466, "FeSpecialNLoop", specialnloop_anim, specialnloop_iasa, melee_phys_ground_friction, specialnloop_coll),
    KB_FE_ST(532, 467, "FeSpecialNEnd0", specialnend_anim, NULL, melee_phys_ground_friction, specialnend_coll),
    KB_FE_ST(533, 468, "FeSpecialNEnd1", specialnend_anim, NULL, melee_phys_ground_friction, specialnend_coll),
    KB_FE_ST(534, 469, "FeSpecialAirNStart", specialairnstart_anim, NULL, specialairnstart_phys, specialairnstart_coll),
    KB_FE_ST(535, 470, "FeSpecialAirNLoop", specialairnloop_anim, specialairnloop_iasa, melee_phys_air_hitstun, specialairnloop_coll),
    KB_FE_ST(536, 471, "FeSpecialAirNEnd0", specialairnend_anim, NULL, melee_phys_air_hitstun, specialairnend_coll),
    KB_FE_ST(537, 472, "FeSpecialAirNEnd1", specialairnend_anim, NULL, melee_phys_air_hitstun, specialairnend_coll),
};
#undef KB_MS_ST
#undef KB_FE_ST
// Presentation: the sword in Kirby's hand through the copied Shield Breaker (ftkirbyspecialmars.c setupStartAccessory: the hat
// file's hat_dynamics[0] as Fighter.x20A0_accessory at the start; every later state keeps it with Ft_MF_KeepAccessory and the
// next motion change out of them drops it, Fighter_ChangeMotionState). The hat's kind, or 0 when no sword shows.
s32 melee_kb_mars_sword_view(const World *w, const Entity *e)
{
    if (e->kind != SM_KIND_FIGHTER || !kirby_hat(w, e)) return 0;
    s32 k = hat_kind(w, e), id = e->sm.id;
    const MsN *m = k == MELEE_FT_MARS ? &kKbMsN : k == MELEE_FT_EMBLEM ? &kKbFeN : NULL;
    return m && id >= m->start && id <= m->aend1 ? k : 0;
}
void melee_kb_mars_enter(World *w, Entity *e) { specialn_enter(w, e); }
void melee_kb_mars_enter_air(World *w, Entity *e) { specialairn_enter(w, e); }
