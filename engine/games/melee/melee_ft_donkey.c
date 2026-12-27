// melee_ft_donkey.c — Donkey Kong's own code (ref: melee src/melee/ft/kinds/ftDonkey): the Giant Punch
// (neutral B, ftdonkeyspecialn.c), its arm swings stored between uses in the fighter's vars (Fighter.u.dk
// x222C, emptied by a hit or a KO: ftDk_Init_8010D774, ftDk_Init_OnDeath), the Headbutt (side B,
// ftdonkeyspecials.c), the Spinning Kong (up B, ftdonkeyspecialhi.c) and the Hand Slap (down B,
// ftdonkeyspeciallw.c) and the cargo hold (ThrowFWait0 .. ThrowAirFLw, ftCommon/ftCo_Cargo*.c; the carried fighter's
// states are in melee_catch.c). The Headbutt's burial is the common buried status (melee_bury.c). Effects are
// presentation and left out; the heavy-item states (341..350) are the items'.
#include "melee_effect.h"
#include "melee_env.h"
#include "melee_math.h"
#include "melee_kirby.h"
#include "melee_specials.h"

#define H(e) (&melee_ext(e)->h)
#define IN(e) (&melee_ext(e)->in)
#define FACING(e) ((f32)(e)->posture.facing)
#define GRV(e) ((e)->kin.ch[KIN_SELF_GROUND].x)
#define SELF(e) ((e)->kin.ch[KIN_SELF])
#define DA(w, e, f) ftDonkeyAttributes_SpecialN_##f(na(w, e))
#define DS(w, e, f) ftDonkeyAttributes_SpecialS_##f(melee_special_attr(w, e))
#define DH(w, e, f) ftDonkeyAttributes_SpecialHi_##f(melee_special_attr(w, e))
#define SACC(e) ((e)->kin.ch[KIN_GAME1])
#define GACC1(e) ((e)->kin.ch[KIN_GAME2].x)
#define LSX(e) (IN(e)->lstick[0][0])
#define LSY(e) (IN(e)->lstick[0][1])
#define CMD0(e) CMD_VAR(e, 0)
#define PAD_B (1u << 9)
#define PAD_LR (1u << 31)

// ftDk_MS_* (ref: ftDonkey/forward.h); ftDk_SM_* follow at 295 + (msid - 341) - 22
enum {
    DK_MS_SPECIALNSTART = 369, DK_MS_SPECIALNLOOP, DK_MS_SPECIALNCANCEL, DK_MS_SPECIALN, DK_MS_SPECIALNFULL,
    DK_MS_SPECIALAIRNSTART, DK_MS_SPECIALAIRNLOOP, DK_MS_SPECIALAIRNCANCEL, DK_MS_SPECIALAIRN, DK_MS_SPECIALAIRNFULL,
    DK_MS_SPECIALS, DK_MS_SPECIALAIRS, DK_MS_SPECIALHI, DK_MS_SPECIALAIRHI, DK_MS_SPECIALLWSTART, DK_MS_SPECIALLWLOOP,
    DK_MS_SPECIALLWEND0, DK_MS_SPECIALLWEND1,
    DK_MS_SELFCOUNT = 387 - MS_COUNT,
};
#define DK_SM(ms) (319 + ((ms) - DK_MS_SPECIALNSTART))
enum { MOVE_SPECIALN = 18, MOVE_SPECIALS = 19, MOVE_SPECIALHI = 20, MOVE_SPECIALLW = 21 };
enum {
    CB_TAKE_DMG = MCB_SPECIAL + 0,   // take_dmg_cb / death2_cb: ftDk_Init_8010D774
    CB_LW_HITBOXES,                  // accessory4_cb: ftDk_Init_8010DB3C (the Hand Slap's hitboxes on the floor)
};
// ftDk_MF_*: the ground/air switches' flags (ref: ftdonkeyspecials.c and ftdonkeyspecialhi.c coll_mf)
#define MF_S_SWITCH (MF_KEEP_GFX | MF_SKIP_HIT | MF_SKIP_MAT_ANIM | (1u << 12) | MF_UPDATE_CMD | (1u << 18) | (1u << 19) | \
                     (1u << 22) | (1u << 26) | (1u << 27))
#define MF_HI_SWITCH MF_GROUND_AIR_COLL
// ftDk_MF_SpecialN_CollCancel / ftDk_MF_SpecialN_Coll (KeepGfx, KeepColAnimHitStatus, KeepColAnimPartHitStatus, SkipHit)
#define MF_COLL_CANCEL MF_GROUND_AIR_COLL
#define MF_COLL (MF_GROUND_AIR_COLL | MF_KEEP_GFX | (1u << 2) | (1u << 16) | MF_SKIP_HIT)

// mv.dk.specialn (ref: ftDonkey/types.h ftDonkey_SpecialNVars)
enum { MV_CANCEL = 0x0, MV_PUNCHED = 0x4, MV_EFFECT = 0x8, MV_SWINGS = 0xC, MV_DMG0 = 0x10, MV_DMG1 = 0x14 };
// Fighter.u.dk (ref: ftDonkey/types.h ftDonkey_FighterVars) in sm.inst: x222C, the stored arm swings
typedef struct DonkeyVars { s32 swings, x2230; } DonkeyVars;
static void lw_hitboxes(World *w, Entity *e);
static DonkeyVars *FV(Entity *e) { return (DonkeyVars *)e->sm.inst; }

// Kirby with DK's hat (ref: ftKirby/ftkirbyspecialdonkey.c) runs the Giant Punch under his own motion ids (ftKb_MS_DkSpecialNStart..,
// 455..464), with his own attribute block (ftKb_DatAttrs.specialn_dk_*: DK's SpecialN x2C.. at Kirby's +0x190) and the swings in his
// copy variables (u.kb.xBC: KbCopyVars.dk_swings) in place of DK's x222C
static bool kbh(const World *w, const Entity *e) { return melee_char(w, e)->base.kind == MELEE_FT_KIRBY; }
static const u8 *na(const World *w, const Entity *e) { return melee_special_attr(w, e) + (kbh(w, e) ? 0x190 - 0x2C : 0); }
static s32 *swings(const World *w, Entity *e) { return kbh(w, e) ? &melee_kb_copy_vars(e)->dk.swings : &FV(e)->swings; }
#define KB_MS_DKSPECIALNSTART 455
static s32 dms(const World *w, const Entity *e, s32 ms) { return kbh(w, e) ? ms - DK_MS_SPECIALNSTART + KB_MS_DKSPECIALNSTART : ms; }
static s32 dk_ms(const World *w, const Entity *e) { return kbh(w, e) ? e->sm.id - KB_MS_DKSPECIALNSTART + DK_MS_SPECIALNSTART : e->sm.id; }

static void change(World *w, Entity *e, s32 msid) { melee_change_motion(w, e, msid, MF_NONE, 0.0F, 1.0F, 0.0F); }
static void nchange(World *w, Entity *e, s32 msid) { change(w, e, dms(w, e, msid)); }

// ref: ftDk_Init_UnkMotionStates4 (the state-bound colour animation's reset hook): the full charge's flash again
bool melee_dk_full(const World *w, const Entity *e) { return *swings(w, (Entity *)e) == DA(w, e, x2C_MAX_ARM_SWINGS); }

// ref: ftdonkeyspecialn.c:setCallbacks (the effects' callbacks are presentation)
static void set_callbacks(Entity *e) { H(e)->cb_take_dmg = CB_TAKE_DMG; }

// ref: ftdonkeyspecialn.c:updateVelocity: the punch's lunge, along the ground, per stored swing
static void update_velocity(World *w, Entity *e)
{
    GRV(e) = FACING(e) * (DA(w, e, x34_PUNCH_HORIZONTAL_VEL) * (f32)MV_I(e, MV_SWINGS));
}

static void enter_common(World *w, Entity *e, s32 full_ms, s32 start_ms)
{
    if (*swings(w, e) == DA(w, e, x2C_MAX_ARM_SWINGS)) {
        nchange(w, e, full_ms);
        MV_I(e, MV_EFFECT) = 1;
        MV_I(e, MV_SWINGS) = *swings(w, e);
        *swings(w, e) = 0;
    } else {
        nchange(w, e, start_ms);
        MV_I(e, MV_EFFECT) = 0;
        MV_I(e, MV_SWINGS) = 0;
    }
    for (int i = 0; i < 4; i++) CMD_VAR(e, i) = 0;   // Fighter_ClearCmdVars
    MV_I(e, MV_CANCEL) = 0;
    MV_I(e, MV_PUNCHED) = 0;
    MV_I(e, MV_DMG1) = -1;
    MV_I(e, MV_DMG0) = -1;
}

// ref: ftDk_SpecialN_Enter: a full stored charge punches at once (SpecialNFull)
static void n_enter(World *w, Entity *e)
{
    enter_common(w, e, DK_MS_SPECIALNFULL, DK_MS_SPECIALNSTART);
    melee_land_from_air(w, e);   // ftCommon_8007D7FC
    SELF(e).y = 0.0F;
    set_callbacks(e);
    melee_anim_step(w, e);       // ftAnim_8006EBA4
}

// ref: ftDk_SpecialAirN_Enter
static void air_n_enter(World *w, Entity *e)
{
    enter_common(w, e, DK_MS_SPECIALAIRNFULL, DK_MS_SPECIALAIRNSTART);
    set_callbacks(e);
    melee_anim_step(w, e);
}

// ref: ftDk_SpecialNStart_Anim / ftDk_SpecialAirNStart_Anim
static void start_anim(World *w, Entity *e)
{
    if (melee_anim_remaining(e)) return;
    nchange(w, e, e->situation == SM_AIR ? DK_MS_SPECIALAIRNLOOP : DK_MS_SPECIALNLOOP);
    set_callbacks(e);
}

// ref: ftdonkeyspecialn.c:clearCallbacks (take_dmg_2_cb and the hitlag callbacks: presentation)
static void clear_callbacks(Entity *e) { (void)e; }

// ref: ftDk_SpecialNLoop_Anim / ftDk_SpecialAirNLoop_Anim: each swing of the loop stores one; at the
// maximum the charge flashes (presentation) and DK stops (Wait, Fall)
static void loop_anim(World *w, Entity *e)
{
    if (melee_ext(e)->anim_frame != 0.0F) return;
    *swings(w, e) += 1;
    s32 max = DA(w, e, x2C_MAX_ARM_SWINGS);
    if (*swings(w, e) >= max) {
        *swings(w, e) = max;
        melee_gfx_colanim(w, e, kbh(w, e) ? 58 : 57, 0);   // ftCo_800BFFD0(fp, 57 | Kirby's 58, 0): the full charge's body flash
        clear_callbacks(e);
        if (e->situation == SM_AIR) melee_fall_enter(w, e);
        else melee_wait_enter(w, e, 0.0F);   // ft_8008A2BC
    }
}

// ref: ftDk_SpecialNCancel_Anim / ftDk_SpecialAirNCancel_Anim
static void cancel_anim(World *w, Entity *e)
{
    if (melee_anim_remaining(e)) return;
    clear_callbacks(e);
    if (e->situation == SM_AIR) melee_fall_enter(w, e);
    else melee_wait_enter(w, e, 0.0F);
}

// The punch's start: the effect flag (cmd_vars[0]) and, once its hitboxes are out, the lunge
static void punch_effect(World *w, Entity *e)
{
    if (CMD_VAR(e, 0) && MV_I(e, MV_EFFECT) == 0) MV_I(e, MV_EFFECT)++;
    if (MV_I(e, MV_EFFECT) == 1) {
        MV_I(e, MV_EFFECT)++;
        // efSync_Spawn(1225 in the air / 1224 on the ground, gobj, TopN, &facing_dir): the swing's wind
        melee_gfx_joint(w, e, kbh(w, e) ? (e->situation == SM_AIR ? 1194 : 1193) : e->situation == SM_AIR ? 1225 : 1224, MEK_ATTACH_PARAM, melee_part_joint(w, e, FTPART_TOPN),
                        v3(0, 0, 0), (f32)e->posture.facing, 0.0F, 0);
    }
}

// ftColl_8007ABD0: the two hitboxes take the stored swings' damage on top of their own (the hitbox's
// staled damage is read back and staled again, as the game does)
static void punch_damage(World *w, Entity *e)
{
    s32 per = DA(w, e, x30_DAMAGE_PER_SWING);
    for (u32 i = 0; i < 2; i++) {
        s32 *base = &MV_I(e, i == 0 ? MV_DMG0 : MV_DMG1);
        if (*base == -1) *base = (s32)e->hit.hb[i].damage;
        melee_hitbox_set_damage(w, e, i, (u32)(*base + MV_I(e, MV_SWINGS) * per));
    }
}

static void punch_end(World *w, Entity *e, bool air)
{
    *swings(w, e) = 0;
    clear_callbacks(e);
    if (!air) {
        melee_wait_enter(w, e, 0.0F);
        return;
    }
    f32 lag = DA(w, e, x38_LANDING_LAG);
    if (lag == 0.0F) melee_fall_enter(w, e);
    else melee_fallspecial_enter(w, e, 1, 0, true, 1.0F, lag);   // ftCo_80096900
}

// ref: ftDk_SpecialN_Anim / ftDk_SpecialAirN_Anim
static void punch_anim(World *w, Entity *e)
{
    bool air = dk_ms(w, e) == DK_MS_SPECIALAIRN;
    punch_effect(w, e);
    if (e->hit.hb[0].state != SM_HB_OFF) {
        if (!air && MV_I(e, MV_PUNCHED) == 0) MV_I(e, MV_PUNCHED) = 1;
        punch_damage(w, e);
    }
    if (MV_I(e, MV_PUNCHED) == 1) {
        MV_I(e, MV_PUNCHED) = 2;
        update_velocity(w, e);
    }
    if (!melee_anim_remaining(e)) punch_end(w, e, air);
}

// ref: ftDk_SpecialNFull_Anim / ftDk_SpecialAirNFull_Anim (the full punch's script has its own damage)
static void full_anim(World *w, Entity *e)
{
    bool air = dk_ms(w, e) == DK_MS_SPECIALAIRNFULL;
    punch_effect(w, e);
    if (!air) {
        if (e->hit.hb[0].state != SM_HB_OFF && MV_I(e, MV_PUNCHED) == 0) MV_I(e, MV_PUNCHED) = 1;
        if (MV_I(e, MV_PUNCHED) == 1) {
            MV_I(e, MV_PUNCHED) = 2;
            update_velocity(w, e);
        }
    }
    if (!melee_anim_remaining(e)) punch_end(w, e, air);
}

// ref: ftDk_SpecialNLoop_IASA / ftDk_SpecialAirNLoop_IASA: B punches with the swings stored; the shield
// cancels at the loop's next turn, the swings kept; on the ground a roll comes out
static void loop_iasa(World *w, Entity *e)
{
    bool air = dk_ms(w, e) == DK_MS_SPECIALAIRNLOOP;
    if (!air && melee_gate_roll(w, e)) return;   // ftCo_8009917C
    if (IN(e)->pressed & PAD_B) {
        nchange(w, e, air ? DK_MS_SPECIALAIRN : DK_MS_SPECIALN);
        MV_I(e, MV_SWINGS) = *swings(w, e);
        *swings(w, e) = 0;
        set_callbacks(e);
        melee_anim_step(w, e);
    }
    if (IN(e)->pressed & PAD_LR) MV_I(e, MV_CANCEL) = 1;
    if (melee_ext(e)->anim_frame == 0.0F && MV_I(e, MV_CANCEL)) {
        nchange(w, e, air ? DK_MS_SPECIALAIRNCANCEL : DK_MS_SPECIALNCANCEL);
        set_callbacks(e);
    }
}

static void phys(World *w, Entity *e) { melee_phys_ground_friction(w, e); }   // ft_80084F3C
static void air_phys(World *w, Entity *e) { melee_phys_air_hitstun(w, e); }   // ft_80084EEC

// The ground / air switches (ref: ftDk_SpecialN*_Coll): the punch keeps its hitboxes (SkipHit)
static s32 air_of(s32 ms) { return ms + (DK_MS_SPECIALAIRNSTART - DK_MS_SPECIALNSTART); }
static s32 ground_of(s32 ms) { return ms - (DK_MS_SPECIALAIRNSTART - DK_MS_SPECIALNSTART); }
static void coll(World *w, Entity *e)
{
    s32 ms = dk_ms(w, e);
    bool punch = ms == DK_MS_SPECIALN || ms == DK_MS_SPECIALNFULL;
    bool on = punch ? melee_env_ground(w, e, MELEE_GROUND_STOP, 5) : melee_env_ground(w, e, MELEE_GROUND_RUN_OFF, 5);
    if (on) return;   // ft_800827A0 for the punch, ft_80082708 for the rest
    melee_ground_to_air(w, e, dms(w, e, air_of(ms)), punch ? MF_COLL : MF_COLL_CANCEL);
    set_callbacks(e);
}
static void air_coll(World *w, Entity *e)
{
    if (!melee_env_air(w, e, 0, true)) return;   // ft_80081D0C
    s32 ms = dk_ms(w, e);
    bool punch = ms == DK_MS_SPECIALAIRN || ms == DK_MS_SPECIALAIRNFULL;
    melee_air_to_ground(w, e, dms(w, e, ground_of(ms)), punch ? MF_COLL : MF_COLL_CANCEL);
    set_callbacks(e);
}

// ref: ftDk_Init_8010D774 -> ftDk_SpecialN_DestroyAllEffectsPlus (take_dmg_cb): a hit loses the swings
static void callback(World *w, Entity *e, u32 id, Entity *other)
{
    (void)other;
    if (id == CB_TAKE_DMG) {
        *swings(w, e) = 0;
        melee_gfx_kill(w, e);   // ftDk_SpecialN_DestroyAllEffectsPlus
    }
    else if (id == CB_LW_HITBOXES) lw_hitboxes(w, e);
}

// ref: ftDk_Init_OnDeath
static void on_death(World *w, Entity *e)
{
    (void)w;
    FV(e)->swings = 0;
}

// =====================================================================================================
// Shared pieces (ref: ftcommon.c)
// =====================================================================================================

// ref: ftcommon.c:ftCommon_ClampSelfVelX
static void clamp_self_x(Entity *e, f32 max)
{
    if (SELF(e).x < -max) SELF(e).x = -max;
    else if (SELF(e).x > max) SELF(e).x = max;
}

// ref: ftcommon.c:ftCommon_ClampGroundVel
static void clamp_ground(Entity *e, f32 max)
{
    if (GRV(e) < -max) GRV(e) = -max;
    else if (GRV(e) > max) GRV(e) = max;
}

// ref: ftcommon.c:ftCommon_CalcGroundAccel_AccelToVel (the stick-driven target)
static f32 accel_to_vel(f32 vel, f32 accel, f32 target)
{
    if (target == 0.0F) return -vel;
    if (!(vel * accel < 0.0F)) {
        if (accel > 0.0F) {
            if (vel + accel > target) accel = target - vel;
        } else if (vel + accel < target) {
            accel = target - vel;
        }
    }
    return accel;
}

// ref: ftcommon.c:ftCommon_CalcGroundAccel_AccelToLStickX (threshold 0)
static void ground_accel_to_lstick(Entity *e, f32 accel_max, f32 target_max)
{
    GACC1(e) = accel_to_vel(GRV(e), LSX(e) * accel_max, LSX(e) * target_max);
}

// ref: ftcommon.c:ftCommon_CalcSelfAccel_DriftSimple (threshold 0): the stick sets target and acceleration, the
// aerial friction is the clamp's
static void drift_simple(World *w, Entity *e, f32 accel_max, f32 target_max)
{
    melee_self_accel_to_vel(w, e, SELF(e).x, LSX(e) * accel_max, LSX(e) * target_max, ATTR(w, e, aerial_friction));
}

static bool floor_stop(World *w, Entity *e) { return melee_env_ground(w, e, MELEE_GROUND_STOP, 5); }       // ft_800827A0
static bool floor_runoff(World *w, Entity *e) { return melee_env_ground(w, e, MELEE_GROUND_RUN_OFF, 5); }  // ft_80082708
static bool air_landed(World *w, Entity *e) { return melee_env_air(w, e, 0, true); }                       // ft_80081D0C

// =====================================================================================================
// Side B: the Headbutt (ref: ftdonkeyspecials.c)
// =====================================================================================================

// ref: ftDk_SpecialS_Enter (the hitbox's effect, accessory4_cb, is presentation)
static void s_enter(World *w, Entity *e)
{
    change(w, e, DK_MS_SPECIALS);
    melee_anim_step(w, e);   // ftAnim_8006EBA4
    CMD0(e) = 0;             // Fighter_UnsetCmdVar0
}

// ref: ftDk_SpecialAirS_Enter: the air speed is divided down and the vertical speed stopped
static void air_s_enter(World *w, Entity *e)
{
    SELF(e).x /= DS(w, e, x3C_MIN_STICK_X_MOMENTUM);
    SELF(e).y = 0.0F;
    change(w, e, DK_MS_SPECIALAIRS);
    melee_anim_step(w, e);
    CMD0(e) = 0;
}

// ref: ftDk_SpecialS_Anim / ftDk_SpecialAirS_Anim
static void s_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) melee_wait_enter(w, e, 0.0F);   // ft_8008A2BC
}
static void air_s_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) melee_fall_enter(w, e);
}

// ref: ftDk_SpecialAirS_Phys: gravity from the script's flag on, the drift decays by x40 a frame
static void air_s_phys(World *w, Entity *e)
{
    if (CMD0(e)) melee_fall_step(e, DS(w, e, x44_AERIAL_GRAVITY), ATTR(w, e, terminal_velocity));
    melee_self_deaccel(e, DS(w, e, x40_MOMENTUM_TRANSITION_MODIFIER));   // ftCommon_CalcSelfAccel_Deaccel
}

// ref: ftDk_SpecialS_Coll: after the script's flag the headbutt stops at the edge, before it slides off
static void s_coll(World *w, Entity *e)
{
    bool on = CMD0(e) ? floor_stop(w, e) : floor_runoff(w, e);
    if (!on) melee_ground_to_air(w, e, DK_MS_SPECIALAIRS, MF_S_SWITCH);
}
static void air_s_coll(World *w, Entity *e)
{
    if (air_landed(w, e)) melee_air_to_ground(w, e, DK_MS_SPECIALS, MF_S_SWITCH);
}

// =====================================================================================================
// Up B: the Spinning Kong (ref: ftdonkeyspecialhi.c)
// =====================================================================================================

// ref: ftdonkeyspecialhi.c:setCallbacks (the effects' hitlag callbacks are presentation)
static void hi_callbacks(Entity *e) { H(e)->cb_take_dmg = CB_TAKE_DMG; }

// ref: ftDk_SpecialHi_Enter: the ground speed is capped and becomes the air-frame speed; every jump is used
static void hi_enter(World *w, Entity *e)
{
    change(w, e, DK_MS_SPECIALHI);
    hi_callbacks(e);
    for (int i = 0; i < 4; i++) CMD_VAR(e, i) = 0;   // Fighter_ClearCmdVars
    clamp_ground(e, DH(w, e, x54_GROUNDED_HORIZONTAL_VELOCITY));
    SELF(e).x = GRV(e);
    SELF(e).y = 0.0F;
    e->fighter.jumps_used = ATTR(w, e, max_jumps);
    melee_anim_step(w, e);
}

// ref: ftDk_SpecialAirHi_Enter
static void air_hi_enter(World *w, Entity *e)
{
    change(w, e, DK_MS_SPECIALAIRHI);
    hi_callbacks(e);
    for (int i = 0; i < 4; i++) CMD_VAR(e, i) = 0;
    clamp_self_x(e, DH(w, e, x54_GROUNDED_HORIZONTAL_VELOCITY));
    SELF(e).y = DH(w, e, x4C_AERIAL_VERTICAL_VELOCITY);
    e->fighter.jumps_used = ATTR(w, e, max_jumps);
    melee_anim_step(w, e);
}

static void hi_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) melee_wait_enter(w, e, 0.0F);
}

// ref: ftDk_SpecialAirHi_Anim: the end is a helpless fall, with the move's landing lag when it has one
static void air_hi_anim(World *w, Entity *e)
{
    if (melee_anim_remaining(e)) return;
    melee_to_air_all_jumps(w, e);   // ftCommon_8007D60C
    f32 lag = DH(w, e, x64_LANDING_LAG);
    if (lag == 0.0F) melee_fall_enter(w, e);
    else melee_fallspecial_enter(w, e, 1, 0, true, 1.0F, lag);   // ftCo_80096900
}

// ref: ftDk_SpecialHi_Phys: the stick steers the ground speed
static void hi_phys(World *w, Entity *e)
{
    ground_accel_to_lstick(e, DH(w, e, x5C_GROUNDED_MOBILITY), DH(w, e, x54_GROUNDED_HORIZONTAL_VELOCITY));
    melee_self_from_ground(w, e);   // ftCommon_SetSelfMovementFromGroundedMovement
}

// ref: ftDk_SpecialAirHi_Phys: a fraction of gravity until the script's flag, then all of it
static void air_hi_phys(World *w, Entity *e)
{
    f32 mul = CMD0(e) ? 1.0F : DH(w, e, x50_AERIAL_GRAVITY);
    melee_fall_step(e, mul * ATTR(w, e, gravity), ATTR(w, e, terminal_velocity));
    drift_simple(w, e, DH(w, e, x60_AERIAL_MOBILITY), DH(w, e, x58_AERIAL_HORIZONTAL_VELOCITY));
}

// ref: ftDk_SpecialHi_Coll: off the edge it goes on in the air state, every jump used
static void hi_coll(World *w, Entity *e)
{
    if (floor_runoff(w, e)) return;
    melee_to_air_all_jumps(w, e);   // ftCommon_8007D60C
    melee_change_motion(w, e, DK_MS_SPECIALAIRHI, MF_HI_SWITCH, melee_ext(e)->anim_frame, 1.0F, 0.0F);
    hi_callbacks(e);
    clamp_self_x(e, DH(w, e, x58_AERIAL_HORIZONTAL_VELOCITY));
}

// ref: ftDk_SpecialAirHi_Coll: rising it only lands; falling it also looks for the ledges on either side
static void air_hi_coll(World *w, Entity *e)
{
    bool land;
    if (SELF(e).y >= 0.0F) land = air_landed(w, e);
    else land = melee_env_air(w, e, melee_ext(e)->ledge_cooldown ? 0 : MELEE_AIR_LEDGE_BOTH, true);   // ft_CheckGroundAndLedge(gobj, 0)
    if (land) {
        melee_air_to_ground(w, e, DK_MS_SPECIALHI, MF_HI_SWITCH);
        hi_callbacks(e);
        clamp_ground(e, DH(w, e, x54_GROUNDED_HORIZONTAL_VELOCITY));
    } else if (SELF(e).y < 0.0F && melee_cliff_catch(w, e)) {
        melee_cliff_catch_enter(w, e);   // ftCliffCommon_80081298 entered it already; 80081370 enters again
    }
}

// =====================================================================================================
// Down B: the Hand Slap (ref: ftdonkeyspeciallw.c)
// =====================================================================================================

enum { MV_LW_TAP = 0x0 };   // mv.dk.speciallw.x0: B was pressed during the loop

// ref: ftDk_SpecialLw_Enter
static void lw_enter(World *w, Entity *e)
{
    MV_I(e, MV_LW_TAP) = 0;
    change(w, e, DK_MS_SPECIALLWSTART);
    melee_anim_step(w, e);
}

// ref: ftdonkeyspeciallw.c:doAnim: the loop starts (a new instance of the move: its hitboxes can hit again)
static void lw_loop_start(World *w, Entity *e)
{
    H(e)->cb_x21ec = MCB_ATTACKLW3_CALL;   // x21EC = callback: ft_80089824 and ft_800892A0, run inside the change
    H(e)->throw_flags = 0;
    change(w, e, DK_MS_SPECIALLWLOOP);
    H(e)->cb_accessory4 = CB_LW_HITBOXES;
}

static void lw_start_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) lw_loop_start(w, e);
}

// ref: ftDk_SpecialLwLoop_Anim: a tap of B played the loop again, else the end
static void lw_loop_anim(World *w, Entity *e)
{
    if (melee_anim_remaining(e)) return;
    if (MV_I(e, MV_LW_TAP)) {
        MV_I(e, MV_LW_TAP) = 0;
        lw_loop_start(w, e);
    } else {
        change(w, e, DK_MS_SPECIALLWEND0);
    }
}

static void lw_loop_iasa(World *w, Entity *e)
{
    if (IN(e)->pressed & PAD_B) MV_I(e, MV_LW_TAP) = 1;
}

// ref: ftDk_Init_8010DB3C (accessory4_cb): when the script raises throw flag 3 (ftCheckThrowB3, which clears it) and
// there is floor, the four hitboxes are put on the floor chain: spaced x68 apart, centred x6C ahead, each a point
// `offset` along the surface from the floor under DK and raised 2 units (ftColl_8007B8A8: a world position, no joint)
static void lw_hitboxes(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    bool flag = (h->throw_flags & (1 << 3)) != 0;
    h->throw_flags &= ~(1 << 3);
    if (!flag || e->coll.floor_line < 0 || e->situation != SM_GROUND) return;
    const u8 *at = melee_special_attr(w, e);
    f32 step = ftDonkeyAttributes_SpecialLw_x68(at), ahead = ftDonkeyAttributes_SpecialLw_x6C(at);
    for (int i = 0; i < 4; i++) {
        f32 d = (step * (f32)i - step * 1.5F) + ahead * FACING(e);
        Vec3 p;
        if (!melee_env_floor_walk(w, e->coll.floor_line, e->posture.pos, d, &p)) p = e->posture.pos;
        p.y += 2.0F;
        e->hit.hb[i].bone = -1;
        e->hit.hb[i].offset = p;
    }
}

static void lw_end_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) melee_wait_enter(w, e, 0.0F);
}

// ref: ftDk_SpecialLw*_Coll: the slap is on the ground; off an edge it falls (ftCo_Fall_Enter)
static void lw_coll(World *w, Entity *e)
{
    if (!floor_runoff(w, e)) melee_fall_enter(w, e);
}

// =====================================================================================================
// The cargo hold (ref: ftDk_MS_ThrowF*, ftCommon/ftCo_Cargo*.c, ftCo_09C4.c): after the forward throw's lift
// (ThrowF, common) Donkey Kong carries the fighter on his shoulder (ThrowFWait0) and walks, turns, jumps and throws
// it in four directions, on the ground or in the air. The carried fighter is in the shouldered states
// (melee_catch.c). The states are the carrier's own (ftDk_MS_ThrowFWait0 .. ThrowAirFLw, 351..368, base
// ftDonkeyAttributes.x4_motion_state); the heavy-item states (341..350) are the items' and are not simulated.
// =====================================================================================================

enum {
    DK_MS_THROWFWAIT0 = 351, DK_MS_THROWFWALKSLOW, DK_MS_THROWFWALKMIDDLE, DK_MS_THROWFWALKFAST, DK_MS_THROWFTURN,
    DK_MS_THROWFKNEEBEND, DK_MS_THROWFFALL, DK_MS_THROWFJUMP, DK_MS_THROWFLANDING, DK_MS_THROWFWAIT2, DK_MS_THROWFF,
    DK_MS_THROWFB, DK_MS_THROWFHI, DK_MS_THROWFLW, DK_MS_THROWAIRFF, DK_MS_THROWAIRFB, DK_MS_THROWAIRFHI,
    DK_MS_THROWAIRFLW,
};
// ftDk_SM_ThrowFWait0 (305) .. ThrowFLw (318); the air throws play the ground throws' animations
#define DK_CSM(ms) (305 + (ms)-DK_MS_THROWFWAIT0)
// FtMoveId_ThrowF, FtMoveId_CargoThrowF .. CargoThrowLw
enum { MOVE_CARGOTHROWF = 57 };
// mv.co.cargokneebend: x0 short hop, x4 the jump input, x8 the startup frames left; the landing's frames left at x4
enum { MV_KB_SHORT = 0x0, MV_KB_INPUT = 0x4, MV_KB_LAG = 0x8, MV_LAND_LAG = 0x4 };
enum { MV_TURN_HAS_TURNED = 0x0, MV_TURN_FRAMES = 0x10 };   // mv.co.turn / cargoturn
#define PAD_A (1u << 8)
#define PAD_X (1u << 10)
#define PAD_Y (1u << 11)

static const u8 *cattr(World *w, Entity *e) { return melee_special_attr(w, e); }
static s32 cbase(World *w, Entity *e) { return ftDonkeyAttributes_x4_motion_state(cattr(w, e)); }   // ThrowFWait0

static void cchange(World *w, Entity *e, s32 msid, u32 mflags) { melee_change_motion(w, e, msid, mflags, 0.0F, 1.0F, 0.0F); }

// ref: ftCo_8009B518: back to the carry at rest
static void cargo_wait_enter(World *w, Entity *e)
{
    cchange(w, e, cbase(w, e), MF_NONE);
    melee_shouldered_set(w, e, MS_SHOULDEREDWAIT);
}

// ref: ftCo_8009B56C: the lift (ThrowF) ended: the carry begins
void melee_cargo_enter(World *w, Entity *e)
{
    cchange(w, e, cbase(w, e), MF_NONE);
    melee_shouldered_enter(w, e, MS_SHOULDEREDWAIT);
}

// --- inputs ----------------------------------------------------------------------------------------

// ref: ftCo_8009C02C: a cargo throw (the air throw is msid + 4, keeping the fast fall)
static void cargo_throw_enter(World *w, Entity *e, s32 msid)
{
    bool air = e->situation == SM_AIR;
    cchange(w, e, air ? msid + 4 : msid, air ? MF_KEEP_FASTFALL : MF_NONE);
    melee_anim_step(w, e);
    H(e)->capture_mask = 0x1FF;   // ftCommon_8007E2F4
    melee_cargo_thrown(w, e, msid - (cbase(w, e) + 10) + MS_THROWNFF);
}

// ref: ftCo_8009BF3C: A or B with the stick (relative to the facing) throws forward, back, up or down
static bool cargo_throw_input(World *w, Entity *e)
{
    const MeleeInput *in = IN(e);
    s32 msid = e->sm.id, base = cbase(w, e);
    if (in->pressed & (PAD_A | PAD_B)) {
        if (sm_absf(in->lstick[0][0]) >= CD(w, x98)) msid = base + (in->lstick[0][0] * FACING(e) > 0.0F ? 10 : 11);
        else if (in->lstick[0][1] >= CD(w, attackhi3_stick_threshold_y)) msid = base + 12;
        else if (in->lstick[0][1] <= CD(w, xB0)) msid = base + 13;
    }
    if (msid == e->sm.id) return false;
    cargo_throw_enter(w, e, msid);
    return true;
}

// ref: ftCo_8009B9C8: the knee bend before the hop (the animation is held; the startup lag counts it out)
static void cargo_kneebend_enter(World *w, Entity *e, s32 input)
{
    MV_I(e, MV_KB_INPUT) = input;
    MV_I(e, MV_KB_SHORT) = 0;
    MV_F(e, MV_KB_LAG) = ftDonkeyAttributes_cargo_hold_x24_JUMP_STARTUP_LAG(cattr(w, e));
    cchange(w, e, cbase(w, e) + 5, MF_NONE);
    melee_set_anim_rate(e, 0.0F);
    melee_shouldered_set(w, e, MS_SHOULDEREDWAIT);
}

// ref: ftCo_8009BB1C
static bool cargo_jump_input(World *w, Entity *e)
{
    s32 in = melee_jump_input_kind(w, e);
    if (!in) return false;
    cargo_kneebend_enter(w, e, in);
    return true;
}

// ref: ftCo_8009C4F8 / ftCo_8009C540: down on a platform drops through, the carried fighter with him
static bool cargo_drop_input(World *w, Entity *e)
{
    if (!melee_pass_input(w, e)) return false;
    melee_pass_enter_as(w, e, cbase(w, e) + 6, MF_NONE, 0.0F);
    melee_set_anim_rate(e, 0.0F);
    melee_shouldered_set(w, e, MS_SHOULDEREDWAIT);
    return true;
}

// ref: ftCo_8009B4D0: the stick says stop walking
static bool cargo_stop_input(World *w, Entity *e)
{
    if (!melee_stop_walk_input(w, e)) return false;
    cargo_wait_enter(w, e);
    return true;
}

// ref: ftCo_8009B6C8 (the cycle lengths are the heavy walk's animations', ftDk_Init_OnLoad)
static void cargo_walk_start(World *w, Entity *e, f32 anim_start)
{
    const u8 *at = cattr(w, e);
    const MeleeChar *c = melee_char(w, e);
    melee_walk_start(w, e, cbase(w, e) + 1, MF_NONE, anim_start, melee_action_length(w, c, 296), melee_action_length(w, c, 297),
                     melee_action_length(w, c, 298), ftDonkeyAttributes_x14(at), ftDonkeyAttributes_x18(at),
                     ftDonkeyAttributes_x1C(at), 1.0F);
    melee_shouldered_set(w, e, MS_SHOULDEREDWAIT + melee_walk_type(w, e));
}

static bool cargo_walk_input(World *w, Entity *e)
{
    if (!melee_walk_stick(w, e)) return false;
    cargo_walk_start(w, e, 0.0F);
    return true;
}

// ref: ftCo_8009B818 / ftCo_8009B860
static bool cargo_turn_input(World *w, Entity *e)
{
    if (!(LSX(e) * FACING(e) <= CD(w, x34))) return false;
    melee_turn_start(w, e, cbase(w, e) + 4, MF_NONE, 0.0F, ftDonkeyAttributes_cargo_hold_x20_TURN_SPEED(cattr(w, e)), 0.0F);
    melee_shouldered_set(w, e, MS_SHOULDEREDTURN);
    return true;
}

// --- the carry ---------------------------------------------------------------------------------------

// ref: ftCo_CargoWait_IASA
static void cargo_wait_iasa(World *w, Entity *e)
{
    if (cargo_throw_input(w, e) || cargo_jump_input(w, e) || cargo_drop_input(w, e) || cargo_turn_input(w, e)) return;
    cargo_walk_input(w, e);
}

// ref: ftCo_8009BC58: off the floor, the carry falls (ftCo_CargoFall)
static void cargo_fall_enter(World *w, Entity *e)
{
    cchange(w, e, cbase(w, e) + 6, MF_KEEP_FASTFALL);
    melee_set_anim_rate(e, 0.0F);
    if (e->situation == SM_GROUND) melee_to_air(e);   // ftCommon_8007D5D4
    melee_shouldered_set(w, e, MS_SHOULDEREDWAIT);
}

// ftCo_CargoWait_Coll (ft_8008403C(gobj, ftCo_8009BC58)): the floor, running off its edge
static void cargo_coll(World *w, Entity *e)
{
    if (!melee_env_ground(w, e, MELEE_GROUND_RUN_OFF, 5)) cargo_fall_enter(w, e);
}

static void cargo_ground_phys(World *w, Entity *e) { melee_phys_ground_friction(w, e); }   // ft_80084F3C

// ref: ftCo_CargoWalk_IASA
static void cargo_walk_iasa(World *w, Entity *e)
{
    if (cargo_throw_input(w, e) || cargo_jump_input(w, e) || cargo_drop_input(w, e) || cargo_stop_input(w, e)) return;
    f32 start;   // ftWalkCommon_800DFEC8
    if (melee_walk_switch(w, e, &start)) cargo_walk_start(w, e, start);
}

// ref: ftCo_CargoTurn_Anim: the carrier and the carried fighter turn together when the turn frames are out
static void cargo_turn_anim(World *w, Entity *e)
{
    if (MV_F(e, MV_TURN_FRAMES) > 0.0F) {
        MV_F(e, MV_TURN_FRAMES) -= 1.0F;
    } else if (!MV_I(e, MV_TURN_HAS_TURNED)) {
        MV_I(e, MV_TURN_HAS_TURNED) = 1;
        e->posture.facing = -e->posture.facing;
        Entity *v = H(e)->victim >= 0 ? &w->entities[H(e)->victim] : NULL;
        if (v) v->posture.facing = e->posture.facing;
    }
    if (!melee_anim_remaining(e)) cargo_wait_enter(w, e);
}

static void cargo_turn_iasa(World *w, Entity *e)
{
    if (cargo_throw_input(w, e)) return;
    cargo_jump_input(w, e);
}

// ref: ftCo_CargoKneebend_Anim / _IASA: the startup lag, then the hop; letting go of the jump input makes it short
static void cargo_jump_enter(World *w, Entity *e);
static void cargo_kneebend_anim(World *w, Entity *e)
{
    if (MV_F(e, MV_KB_LAG) <= 0.0F) cargo_jump_enter(w, e);
    MV_F(e, MV_KB_LAG) -= 1.0F;
}
static void cargo_kneebend_iasa(World *w, Entity *e)
{
    if (cargo_throw_input(w, e)) return;
    s32 in = MV_I(e, MV_KB_INPUT);   // ftCo_KneeBend_Check_ShortHop
    if ((!(IN(e)->held[0] & (PAD_X | PAD_Y)) && in == 3) || (LSY(e) < CD(w, tap_jump_release_threshold) && in == 1) ||
        (IN(e)->cstick[0][1] < CD(w, tap_jump_release_threshold) && in == 2))
        MV_I(e, MV_KB_SHORT) = 1;
}

// ref: ftCo_8009BB64: the hop (the animation held, the jump's takeoff velocity)
static void cargo_jump_enter(World *w, Entity *e)
{
    melee_to_air(e);   // ftCommon_8007D5D4
    cchange(w, e, cbase(w, e) + 7, MF_NONE);
    melee_set_anim_rate(e, 0.0F);
    melee_jump_takeoff(w, e, 1.0F);
    melee_shouldered_set(w, e, MS_SHOULDEREDWAIT);
}

static void cargo_fall_iasa(World *w, Entity *e) { cargo_throw_input(w, e); }

// ref: ftCo_8009BD4C: the landing's lag, counted by the carrier
static void cargo_land_enter(World *w, Entity *e)
{
    melee_landing_enter_msid(w, e, cbase(w, e) + 8, true, MF_NONE, 0.0F, 1.0F);
    MV_F(e, MV_LAND_LAG) = ftDonkeyAttributes_cargo_hold_x28_LANDING_LAG(cattr(w, e));
    melee_set_anim_rate(e, 0.0F);
    melee_shouldered_set(w, e, MS_SHOULDEREDWAIT);
}

// ref: ftCo_CargoFall_Coll / ftCo_CargoJump_Coll (ft_80082C74(gobj, ftCo_8009BD4C))
static void cargo_air_coll(World *w, Entity *e)
{
    if (melee_env_air(w, e, 0, true)) cargo_land_enter(w, e);
}

static void cargo_air_phys(World *w, Entity *e) { melee_phys_air(w, e); }          // ft_80084DB0
static void cargo_jump_phys(World *w, Entity *e) { melee_jump_phys(w, e); }        // ftCo_Jump_Phys_Inner

// ref: ftCo_CargoLanding_Anim
static void cargo_landing_anim(World *w, Entity *e)
{
    if (MV_F(e, MV_LAND_LAG) <= 0.0F) cargo_wait_enter(w, e);
    MV_F(e, MV_LAND_LAG) -= 1.0F;
}

// --- the throws -------------------------------------------------------------------------------------

// ref: ftCo_CargoThrow*_Anim: the throw's script flags (the carried fighter's release and launch), then the end
static void cargo_throw_anim(World *w, Entity *e)
{
    melee_throw_flags(w, e);   // ftCo_800DD724
    if (!melee_anim_remaining(e)) {
        if (e->situation == SM_AIR) melee_fall_enter(w, e);   // ftCommon_8007D92C
        else melee_wait_enter(w, e, 0.0F);
    }
}

// ref: ftCo_CargoThrow.c inlineB0: the same throw goes on on the other ground, from the frame it had; the model is
// turned as the state began (facing_dir1: a throw that turned him round mid-way keeps the pose's side that frame)
static void cargo_throw_switch(World *w, Entity *e, s32 msid)
{
    s32 facing = e->posture.facing;
    if (facing != melee_ext(e)->facing_prev) e->posture.facing = melee_ext(e)->facing_prev;
    melee_change_motion(w, e, msid, MF_GROUND_AIR_COLL, melee_ext(e)->anim_frame, 1.0F, 0.0F);
    e->posture.facing = facing;
    H(e)->capture_mask = 0x1FF;   // ftCommon_8007E2F4
}

// ref: ftCo_8009C170: a ground throw's floor ends: the same throw goes on in the air (msid + 4)
static void cargo_throw_coll(World *w, Entity *e)
{
    if (melee_env_ground(w, e, MELEE_GROUND_RUN_OFF, 5)) return;
    melee_to_air(e);   // ftCommon_8007D5D4
    cargo_throw_switch(w, e, e->sm.id + 4);
}

// ref: ftCo_CargoThrowAir_Coll / ftCo_8009C45C: landing, the ground throw (msid - 4) goes on
static void cargo_throwair_coll(World *w, Entity *e)
{
    if (!melee_env_air(w, e, 0, true)) return;
    melee_land_from_air(w, e);   // ftCommon_8007D7FC
    cargo_throw_switch(w, e, e->sm.id - 4);
}

#define STM(id, name, move, anim_, iasa_, phys_, coll_) \
    [(id) - MS_COUNT] = { { name, id, -1, anim_, iasa_, phys_, coll_ }, DK_SM(id), move }
#define ST(id, name, anim_, iasa_, phys_, coll_) STM(id, name, MOVE_SPECIALN, anim_, iasa_, phys_, coll_)
// a cargo state: its own submotion (DK_CSM; the air throws play the ground throws')
#define CST(id, name, sm, move, anim_, iasa_, phys_, coll_) \
    [(id) - MS_COUNT] = { { name, id, -1, anim_, iasa_, phys_, coll_ }, sm, move }
static const MeleeStateDef kStates[DK_MS_SELFCOUNT] = {
    CST(DK_MS_THROWFWAIT0, "ThrowFWait0", DK_CSM(DK_MS_THROWFWAIT0), MOVE_THROWF, NULL, cargo_wait_iasa, cargo_ground_phys, cargo_coll),
    CST(DK_MS_THROWFWALKSLOW, "ThrowFWalkSlow", DK_CSM(DK_MS_THROWFWALKSLOW), MOVE_THROWF, melee_walk_anim, cargo_walk_iasa,
        melee_walk_phys, cargo_coll),
    CST(DK_MS_THROWFWALKMIDDLE, "ThrowFWalkMiddle", DK_CSM(DK_MS_THROWFWALKMIDDLE), MOVE_THROWF, melee_walk_anim,
        cargo_walk_iasa, melee_walk_phys, cargo_coll),
    CST(DK_MS_THROWFWALKFAST, "ThrowFWalkFast", DK_CSM(DK_MS_THROWFWALKFAST), MOVE_THROWF, melee_walk_anim, cargo_walk_iasa,
        melee_walk_phys, cargo_coll),
    CST(DK_MS_THROWFTURN, "ThrowFTurn", DK_CSM(DK_MS_THROWFTURN), MOVE_THROWF, cargo_turn_anim, cargo_turn_iasa,
        cargo_ground_phys, cargo_coll),
    CST(DK_MS_THROWFKNEEBEND, "ThrowFKneebend", DK_CSM(DK_MS_THROWFKNEEBEND), MOVE_THROWF, cargo_kneebend_anim,
        cargo_kneebend_iasa, cargo_ground_phys, cargo_coll),
    CST(DK_MS_THROWFFALL, "ThrowFFall", DK_CSM(DK_MS_THROWFFALL), MOVE_THROWF, NULL, cargo_fall_iasa, cargo_air_phys,
        cargo_air_coll),
    CST(DK_MS_THROWFJUMP, "ThrowFJump", DK_CSM(DK_MS_THROWFJUMP), MOVE_THROWF, NULL, cargo_fall_iasa, cargo_jump_phys,
        cargo_air_coll),
    CST(DK_MS_THROWFLANDING, "ThrowFLanding", DK_CSM(DK_MS_THROWFLANDING), MOVE_THROWF, cargo_landing_anim, NULL,
        cargo_ground_phys, cargo_coll),
    CST(DK_MS_THROWFF, "ThrowFF", DK_CSM(DK_MS_THROWFF), MOVE_CARGOTHROWF, cargo_throw_anim, NULL, melee_throw_phys,
        cargo_throw_coll),
    CST(DK_MS_THROWFB, "ThrowFB", DK_CSM(DK_MS_THROWFB), MOVE_CARGOTHROWF + 1, cargo_throw_anim, NULL, melee_throw_phys,
        cargo_throw_coll),
    CST(DK_MS_THROWFHI, "ThrowFHi", DK_CSM(DK_MS_THROWFHI), MOVE_CARGOTHROWF + 2, cargo_throw_anim, NULL, melee_throw_phys,
        cargo_throw_coll),
    CST(DK_MS_THROWFLW, "ThrowFLw", DK_CSM(DK_MS_THROWFLW), MOVE_CARGOTHROWF + 3, cargo_throw_anim, NULL, melee_throw_phys,
        cargo_throw_coll),
    CST(DK_MS_THROWAIRFF, "ThrowAirFF", DK_CSM(DK_MS_THROWFF), MOVE_CARGOTHROWF, cargo_throw_anim, NULL, cargo_air_phys,
        cargo_throwair_coll),
    CST(DK_MS_THROWAIRFB, "ThrowAirFB", DK_CSM(DK_MS_THROWFB), MOVE_CARGOTHROWF + 1, cargo_throw_anim, NULL, cargo_air_phys,
        cargo_throwair_coll),
    CST(DK_MS_THROWAIRFHI, "ThrowAirFHi", DK_CSM(DK_MS_THROWFHI), MOVE_CARGOTHROWF + 2, cargo_throw_anim, NULL,
        cargo_air_phys, cargo_throwair_coll),
    CST(DK_MS_THROWAIRFLW, "ThrowAirFLw", DK_CSM(DK_MS_THROWFLW), MOVE_CARGOTHROWF + 3, cargo_throw_anim, NULL,
        cargo_air_phys, cargo_throwair_coll),
    ST(DK_MS_SPECIALNSTART, "SpecialNStart", start_anim, NULL, phys, coll),
    ST(DK_MS_SPECIALNLOOP, "SpecialNLoop", loop_anim, loop_iasa, phys, coll),
    ST(DK_MS_SPECIALNCANCEL, "SpecialNCancel", cancel_anim, NULL, phys, coll),
    ST(DK_MS_SPECIALN, "SpecialN", punch_anim, NULL, phys, coll),
    ST(DK_MS_SPECIALNFULL, "SpecialNFull", full_anim, NULL, phys, coll),
    ST(DK_MS_SPECIALAIRNSTART, "SpecialAirNStart", start_anim, NULL, air_phys, air_coll),
    ST(DK_MS_SPECIALAIRNLOOP, "SpecialAirNLoop", loop_anim, loop_iasa, air_phys, air_coll),
    ST(DK_MS_SPECIALAIRNCANCEL, "SpecialAirNCancel", cancel_anim, NULL, air_phys, air_coll),
    ST(DK_MS_SPECIALAIRN, "SpecialAirN", punch_anim, NULL, air_phys, air_coll),
    ST(DK_MS_SPECIALAIRNFULL, "SpecialAirNFull", full_anim, NULL, air_phys, air_coll),
    STM(DK_MS_SPECIALS, "SpecialS", MOVE_SPECIALS, s_anim, NULL, phys, s_coll),
    STM(DK_MS_SPECIALAIRS, "SpecialAirS", MOVE_SPECIALS, air_s_anim, NULL, air_s_phys, air_s_coll),
    STM(DK_MS_SPECIALHI, "SpecialHi", MOVE_SPECIALHI, hi_anim, NULL, hi_phys, hi_coll),
    STM(DK_MS_SPECIALAIRHI, "SpecialAirHi", MOVE_SPECIALHI, air_hi_anim, NULL, air_hi_phys, air_hi_coll),
    STM(DK_MS_SPECIALLWSTART, "SpecialLwStart", MOVE_SPECIALLW, lw_start_anim, NULL, phys, lw_coll),
    STM(DK_MS_SPECIALLWLOOP, "SpecialLwLoop", MOVE_SPECIALLW, lw_loop_anim, lw_loop_iasa, phys, lw_coll),
    STM(DK_MS_SPECIALLWEND0, "SpecialLwEnd0", MOVE_SPECIALLW, lw_end_anim, NULL, phys, lw_coll),
};

// --- Kirby's DK copy (ref: ftKirby/ftkirbyspecialdonkey.c) ----------------------------------------------------------------
// ftKb_MS_DkSpecialNStart.. (455..464), ftKb_SM_DkSpecialNStart.. (390..), FtMoveId_KbSpecialNDk (25)
#define KB_DK_ST(id, name, anim_, iasa_, phys_, coll_) \
    { { name, KB_MS_DKSPECIALNSTART + (id) - DK_MS_SPECIALNSTART, -1, anim_, iasa_, phys_, coll_ }, 390 + (id) - DK_MS_SPECIALNSTART, 25 }
const MeleeStateDef kMeleeKbDonkeyStates[10] = {
    KB_DK_ST(DK_MS_SPECIALNSTART, "DkSpecialNStart", start_anim, NULL, phys, coll),
    KB_DK_ST(DK_MS_SPECIALNLOOP, "DkSpecialNLoop", loop_anim, loop_iasa, phys, coll),
    KB_DK_ST(DK_MS_SPECIALNCANCEL, "DkSpecialNCancel", cancel_anim, NULL, phys, coll),
    KB_DK_ST(DK_MS_SPECIALN, "DkSpecialN", punch_anim, NULL, phys, coll),
    KB_DK_ST(DK_MS_SPECIALNFULL, "DkSpecialNFull", full_anim, NULL, phys, coll),
    KB_DK_ST(DK_MS_SPECIALAIRNSTART, "DkSpecialAirNStart", start_anim, NULL, air_phys, air_coll),
    KB_DK_ST(DK_MS_SPECIALAIRNLOOP, "DkSpecialAirNLoop", loop_anim, loop_iasa, air_phys, air_coll),
    KB_DK_ST(DK_MS_SPECIALAIRNCANCEL, "DkSpecialAirNCancel", cancel_anim, NULL, air_phys, air_coll),
    KB_DK_ST(DK_MS_SPECIALAIRN, "DkSpecialAirN", punch_anim, NULL, air_phys, air_coll),
    KB_DK_ST(DK_MS_SPECIALAIRNFULL, "DkSpecialAirNFull", full_anim, NULL, air_phys, air_coll),
};
#undef KB_DK_ST
// ref: ftKb_SpecialNDk_800FF8EC / 800FFA10 (DK's entries but for the ids and the attributes)
void melee_kb_dk_enter(World *w, Entity *e) { n_enter(w, e); }
void melee_kb_dk_enter_air(World *w, Entity *e) { air_n_enter(w, e); }
// ref: ftKb_SpecialNPr_80100DE0 (ftKb_SpecialN_800F19AC / 800F1A8C for DK's hat): the swings go with the hat and with a hit
void melee_kb_dk_reset(World *w, Entity *e)
{
    melee_kb_copy_vars(e)->dk.swings = 0;
    melee_gfx_kill(w, e);   // efLib_DestroyAll
}
void melee_kb_dk_callback(World *w, Entity *e, u32 id, Entity *other)
{
    (void)other;
    if (id == CB_TAKE_DMG) melee_kb_dk_reset(w, e);   // take_dmg_cb: ftKb_Init_800EE7B8
}

const MeleeSpecials kMeleeSpecialsDonkey = {
    .special_n = n_enter,
    .special_air_n = air_n_enter,
    .special_s = s_enter,
    .special_air_s = air_s_enter,
    .special_hi = hi_enter,
    .special_air_hi = air_hi_enter,
    .special_lw = lw_enter,
    .states = kStates,
    .nstates = DK_MS_SELFCOUNT,
    .on_death = on_death,
    .callback = callback,
};
