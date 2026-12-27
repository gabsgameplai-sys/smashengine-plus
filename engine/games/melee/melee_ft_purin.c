// melee_ft_purin.c — Jigglypuff (ref: melee src/melee/ft/kinds/ftPurin): her multi-jump
// (melee_ft_jumps.c) and her specials: Rollout (neutral B, ftpurinspecialn.c), Pound (side B,
// ftpurinspecials.c), Sing (up B, ftpurinspecialhi.c; its victims fall asleep in DamageSong,
// melee_damage_song.c) and Rest (down B, ftpurinspeciallw.c). Effects, sounds and the Pokémon
// Stadium Sing variant are presentation or stage code and are left out.
#include "melee_effect.h"
#include "melee_env.h"
#include "melee_ft_jumps.h"
#include "melee_kirby.h"
#include "melee_math.h"
#include "melee_script.h"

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
#define DA(w, e) pr_attr(w, e)
#define PA(w, e, f) ftPurinAttributes_##f(pr_attr(w, e))
#define PAD_B (1u << 9)
#define DEG2RAD 0.017453292F   // MTXDegToRad

// ftPr_MS_* (ref: ftPurin/forward.h, ftpurin.c ftPr_Init_MotionStateTable); ftPr_SM_* = ftCo_SM_Count
// (295) + (msid - ftCo_MS_Count)
enum {
    PR_MS_JUMPAERIALF1 = MS_COUNT,
    PR_MS_SPECIALNSTARTR = 346, PR_MS_SPECIALNSTARTL, PR_MS_SPECIALNLOOP, PR_MS_SPECIALNFULL, PR_MS_SPECIALNRELEASE,
    PR_MS_SPECIALNTURN, PR_MS_SPECIALNENDR, PR_MS_SPECIALNENDL, PR_MS_SPECIALAIRNSTARTR, PR_MS_SPECIALAIRNSTARTL,
    PR_MS_SPECIALAIRNCHARGELOOP, PR_MS_SPECIALAIRNCHARGEFULL, PR_MS_SPECIALAIRNCHARGERELEASE, PR_MS_SPECIALAIRNSTARTTURN,
    PR_MS_SPECIALAIRNENDR, PR_MS_SPECIALAIRNENDL, PR_MS_SPECIALNHIT, PR_MS_SPECIALS, PR_MS_SPECIALAIRS, PR_MS_SPECIALHIL,
    PR_MS_SPECIALAIRHIL, PR_MS_SPECIALHIR, PR_MS_SPECIALAIRHIR, PR_MS_SPECIALLWL, PR_MS_SPECIALAIRLWL, PR_MS_SPECIALLWR,
    PR_MS_SPECIALAIRLWR, PR_MS_COUNT,
    PR_SM_JUMPAERIALF1 = 295, PR_MS_SELFCOUNT = PR_MS_COUNT - MS_COUNT,
};
#define SM_OF(msid) (295 + ((msid) - MS_COUNT))
enum { MOVE_SPECIALN = 18, MOVE_SPECIALS = 19, MOVE_SPECIALHI = 20, MOVE_SPECIALLW = 21 };

// Fighter.u.pr (ref: ftPurin/types.h ftPurin_FighterVars) in sm.inst: x222C counts air Pounds,
// x2230 the model's scale before a Rollout squashes it.
typedef struct PurinVars { u32 x222C; Vec3 x2230; } PurinVars;
static PurinVars *FV(Entity *e) { return (PurinVars *)e->sm.inst; }

// Kirby with Jigglypuff's hat (ref: ftKirby/ftkirbyspecialpurin.c) rolls out under his own motion ids (ftKb_MS_PrSpecialN*
// 475..491, in Jigglypuff's order), with his attribute block (specialn_pr_*: hers x34..xD8 at +0x280; Rollout only reads
// those) and the model's scale before the roll in his copy variables (u.kb.x8C); the ball's ECB and squash tables are the same
static bool kb_pr(const World *w, const Entity *e) { return melee_char(w, e)->base.kind == MELEE_FT_KIRBY; }
static const u8 *pr_attr(const World *w, const Entity *e) { return melee_special_attr(w, e) + (kb_pr(w, e) ? 0x280 : 0); }
#define KB_MS_PRSPECIALNSTARTR 475
static Vec3 *pr_scale(const World *w, Entity *e) { return kb_pr(w, e) ? &melee_kb_copy_vars(e)->pr.scale : &FV(e)->x2230; }
// the state's id as Jigglypuff's (Kirby's Rollout states are hers + 129)
static s32 pr_ms(const World *w, const Entity *e)
{
    s32 ms = e->sm.id;
    return kb_pr(w, e) && ms >= KB_MS_PRSPECIALNSTARTR && ms <= KB_MS_PRSPECIALNSTARTR + 16 ? ms - KB_MS_PRSPECIALNSTARTR + 346 : ms;
}

static void clear_cmd_vars(Entity *e)   // ref: Fighter_ClearCmdVars
{
    for (int i = 0; i < 4; i++) CMD_VAR(e, i) = 0;
}

// ref: ft_084E.c:ft_80084FA8 (root motion along the ground, else friction)
static void phys_root_or_friction(World *w, Entity *e)
{
    f32 friction = ATTR(w, e, ground_friction);
    if (sm_absf(GRV(e)) > ATTR(w, e, walk_max_vel)) friction *= CD(w, friction_when_above_walk_speed);
    if (X(e)->anim_flags & (1u << 31)) GACC1(e) = X(e)->transn_off.z * FACING(e) - GRV(e);
    else melee_gr_deaccel(e, friction);
    melee_self_from_ground(w, e);
}

static bool on_ground_stop(World *w, Entity *e) { return melee_env_ground(w, e, MELEE_GROUND_STOP, 5); }       // ft_800827A0
static bool on_ground_run_off(World *w, Entity *e) { return melee_env_ground(w, e, MELEE_GROUND_RUN_OFF, 5); } // ft_80082708
static bool air_landed(World *w, Entity *e) { return melee_env_air(w, e, 0, true); }                          // ft_80081D0C

static void anim_end_wait(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) melee_wait_enter(w, e, 0.0F);   // ft_8008A2BC
}

static void anim_end_fall(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) melee_fall_enter(w, e);   // ftCo_Fall_Enter
}

// The flags of the special states' ground/air switches (ref: ftpurinspecialhi.c 0x0C4C508A,
// ftpurinspeciallw.c 0x0C4C508E, ftpurinspecials.c ftCommon_GroundAirColl_MF | KeepGfx | SkipHit)
#define MF_HI_SWITCH 0x0C4C508Au
#define MF_LW_SWITCH 0x0C4C508Eu
#define MF_S_SWITCH (MF_GROUND_AIR_COLL | MF_KEEP_GFX | MF_SKIP_HIT)

// ref: ftcommon.c:ftCommon_ClampAirDrift
static void clamp_air_drift(World *w, Entity *e)
{
    f32 max = ATTR(w, e, air_drift_max);
    if (SELF(e).x < -max) SELF(e).x = -max;
    else if (SELF(e).x > max) SELF(e).x = max;
}

// --- Pound (ref: ftpurinspecials.c) ------------------------------------------------------------------

static void pound_enter(World *w, Entity *e)
{
    melee_change_motion(w, e, PR_MS_SPECIALS, MF_NONE, 0.0F, 1.0F, 0.0F);
    melee_anim_step(w, e);
    clear_cmd_vars(e);
}

static void pound_air_enter(World *w, Entity *e)
{
    melee_change_motion(w, e, PR_MS_SPECIALAIRS, MF_NONE, 0.0F, 1.0F, 0.0F);
    melee_anim_step(w, e);
    clear_cmd_vars(e);
}

// ref: ftpurinspecials.c:calcAngleRadians: the stick tilts the air Pound's lunge up or down
static f32 pound_angle(World *w, Entity *e, f32 lsy)
{
    f32 y = lsy < 0.0F ? -lsy : lsy;   // stickGetDir(lsy, 0)
    if (y > PA(w, e, xE0)) y = PA(w, e, xE0);
    y -= PA(w, e, xDC);
    if (y < 0.0F) y = 0.0F;
    if (lsy < 0.0F) y = -y;
    return (y * PA(w, e, xE4) / (PA(w, e, xE0) - PA(w, e, xDC))) * DEG2RAD;
}

// ref: ftPr_SpecialAirS_Phys: the script's cmd_vars[0] lunges; cmd_vars[1] picks the physics
static void pound_air_phys(World *w, Entity *e)
{
    if (CMD_VAR(e, 0)) {
        CMD_VAR(e, 0) = 0;
        FV(e)->x222C++;
        f32 a = pound_angle(w, e, LSY(e));
        SELF(e).y = PA(w, e, xF0) * melee_sinf(a);
        SELF(e).x = PA(w, e, xF0) * (FACING(e) * melee_cosf(a));
    }
    switch (CMD_VAR(e, 1)) {
    case 0: melee_phys_air_hitstun(w, e); break;   // ft_80084EEC
    case 1:
        SELF(e).y = SELF(e).y * PA(w, e, xF4);
        SELF(e).x = SELF(e).x * PA(w, e, xF4);
        break;
    case 2: melee_phys_air(w, e); break;           // ft_80084DB0
    default: break;
    }
}

static void pound_coll(World *w, Entity *e)
{
    if (!on_ground_stop(w, e)) melee_ground_to_air(w, e, PR_MS_SPECIALAIRS, MF_S_SWITCH);   // ftPr_SpecialS_8013D590
}

static void pound_air_coll(World *w, Entity *e)
{
    if (air_landed(w, e)) {   // ftPr_SpecialS_8013D5F0
        melee_air_to_ground(w, e, PR_MS_SPECIALS, MF_S_SWITCH);
        clamp_air_drift(w, e);
    }
}

// --- Sing (ref: ftpurinspecialhi.c) --------------------------------------------------------------------

static void sing_enter_as(World *w, Entity *e, s32 left, s32 right)
{
    melee_change_motion(w, e, e->posture.facing == -1 ? left : right, MF_NONE, 0.0F, 1.0F, 0.0F);
    melee_anim_step(w, e);
    CMD_VAR(e, 0) = 0;   // the Pokémon Stadium sleep element (mv x0) is stage code
}

static void sing_enter(World *w, Entity *e) { sing_enter_as(w, e, PR_MS_SPECIALHIL, PR_MS_SPECIALHIR); }
static void sing_air_enter(World *w, Entity *e) { sing_enter_as(w, e, PR_MS_SPECIALAIRHIL, PR_MS_SPECIALAIRHIR); }

static void sing_coll(World *w, Entity *e)
{
    if (!on_ground_stop(w, e))   // ftPr_SpecialHi_8013CD34
        melee_ground_to_air(w, e, e->posture.facing == -1 ? PR_MS_SPECIALAIRHIL : PR_MS_SPECIALAIRHIR, MF_HI_SWITCH);
}

// ref: ftPr_SpecialAirHi_Coll: ft_CheckGroundAndLedge(gobj, 0), else a ledge on either side
static void sing_air_coll(World *w, Entity *e)
{
    if (melee_env_air(w, e, X(e)->ledge_cooldown ? 0 : MELEE_AIR_LEDGE_BOTH, true))   // ftPr_SpecialHi_8013CDD8
        melee_air_to_ground(w, e, e->posture.facing == -1 ? PR_MS_SPECIALHIL : PR_MS_SPECIALHIR, MF_HI_SWITCH);
    else
        melee_cliff_catch(w, e);
}

// --- Rest (ref: ftpurinspeciallw.c): one long animation, the sleep included ---------------------------

static void rest_enter_as(World *w, Entity *e, s32 left, s32 right)
{
    melee_change_motion(w, e, e->posture.facing == -1 ? left : right, MF_NONE, 0.0F, 1.0F, 0.0F);
    melee_anim_step(w, e);
    CMD_VAR(e, 0) = 0;
}

static void rest_enter(World *w, Entity *e) { rest_enter_as(w, e, PR_MS_SPECIALLWL, PR_MS_SPECIALLWR); }
static void rest_air_enter(World *w, Entity *e) { rest_enter_as(w, e, PR_MS_SPECIALAIRLWL, PR_MS_SPECIALAIRLWR); }

static void rest_coll(World *w, Entity *e)
{
    if (!on_ground_stop(w, e))   // ftPr_SpecialLw_8013D104
        melee_ground_to_air(w, e, e->posture.facing == -1 ? PR_MS_SPECIALAIRLWL : PR_MS_SPECIALAIRLWR, MF_LW_SWITCH);
}

static void rest_air_coll(World *w, Entity *e)
{
    if (air_landed(w, e))   // ftPr_SpecialLw_8013D19C
        melee_air_to_ground(w, e, e->posture.facing == -1 ? PR_MS_SPECIALLWL : PR_MS_SPECIALLWR, MF_LW_SWITCH);
}

// --- Rollout (ref: ftpurinspecialn.c) ------------------------------------------------------------------
// mv.pr.specialn (ref: ftPurin/types.h ftPurin_SpecialNVars): x0 the roll's frames left, x8 the
// squash frame (-1 none), xC the hitbox's group toggle count, x10 the speed at a turn, x14 the
// roll angle (YRotN's x rotation), x18 the speed, x1C the slope push, facing_dir a facing to take
// at the end (0 none), x24 a turn's frame count, x2C the charge (an int), x30 fully charged,
// x34.x the rolling direction, x34.y the angle last frame (the roll sound).
enum {
    MV_N_X0 = 0x0, MV_N_X4 = 0x4, MV_N_X8 = 0x8, MV_N_XC = 0xC, MV_N_X10 = 0x10, MV_N_X14 = 0x14, MV_N_X18 = 0x18,
    MV_N_X1C = 0x1C, MV_N_FACING = 0x20, MV_N_X24 = 0x24, MV_N_X28 = 0x28, MV_N_X2C = 0x2C, MV_N_X30 = 0x30,
    MV_N_DIR = 0x34, MV_N_PREV = 0x38,
};
#define N_I(e, off) MV_I(e, off)
#define N_F(e, off) MV_F(e, off)

// The fighter-own callbacks (MeleeSpecials.callback ids)
enum {
    CB_ROLL_RESTORE = MCB_SPECIAL,   // take_dmg_cb / death2_cb: ftPr_SpecialS_8013D658
    CB_ROLL_HIT,                     // deal_dmg_cb: ftPr_SpecialS_8013D764
};

// ref: ftpurin.c ftPr_Init_803D05C8 / 803D05D8: the ball's squash on a launch, bounce or landing
static const f32 kSquashY[4] = { 0.65F, 0.7F, 0.8F, 1.0F };
static const f32 kSquashZ[4] = { 1.1F, 1.35F, 1.3F, 1.2F };
// ref: ftpurin.c ftPr_Init_803D0610: the ball's ECB (top 8, bottom 0, sides +-4 at 4)
static const Diamond kBallEcb = { .top = 8.0F, .bottom = 0.0F, .side_y = 4.0F, .left = -4.0F, .right = 4.0F };

#define PI_F 3.14159265F
#define PI_2_F 1.57079633F
#define TWO_PI_F 6.28318531F

static void set_topn_rot(Entity *e, f32 y) { e->pose.bone[0].r[1] = y; }   // ftPartSetRotY(fp, TopN, y)

// ref: ftPurin/inlines.h:ftPr_NormalizeAndSetRollAngle: YRotN turns about x by the roll angle
static void set_roll(World *w, Entity *e)
{
    f32 *a = &N_F(e, MV_N_X14);
    while (*a < 0.0F) *a += TWO_PI_F;
    while (*a > TWO_PI_F) *a -= TWO_PI_F;
    s32 j = melee_part_joint(w, e, FTPART_YROTN);
    if (j >= 0) {
        e->pose.bone[j].r[0] = *a;
        e->pose.bone[j].flags &= ~(u32)SM_BONE_QUAT;
    }
}

// ref: ftPr_SpecialS_8013D658: the ball ends (hit, KO, or the end states): the model's scale and
// facing come back
static void roll_restore(World *w, Entity *e)
{
    (void)w;
    e->pose.bone[0].s = *pr_scale(w, e);
    set_topn_rot(e, (f32)(MELEE_PI_2 * (f64)e->posture.facing));
    if (N_F(e, MV_N_FACING) != 0.0F) e->posture.facing = N_F(e, MV_N_FACING) < 0.0F ? -1 : 1;
    N_F(e, MV_N_FACING) = 0.0F;
}

// setupPurinCallbacks (x21F8, a mirror of the roll, is not simulated)
static void roll_callbacks(Entity *e)
{
    H(e)->cb_take_dmg = CB_ROLL_RESTORE;
    H(e)->cb_deal_dmg = CB_ROLL_HIT;
}

// A new use of the same move (ref: ft_0881.c:ft_800892A0 via x21EC): the turned roll can hit again
static void new_attack_instance(World *w, Entity *e)
{
    MeleeWorld *mw = melee_world(w);
    if (mw->attack_instance == 0) mw->attack_instance = 1;
    H(e)->attack_instance = mw->attack_instance;
    mw->attack_instance = (u16)(mw->attack_instance + 1u);
    if (mw->attack_instance == 0) mw->attack_instance = 1;
}

static void change(World *w, Entity *e, s32 msid, u32 mf, f32 start, f32 rate)
{
    if (kb_pr(w, e) && msid >= PR_MS_SPECIALNSTARTR && msid <= PR_MS_SPECIALNHIT) msid += KB_MS_PRSPECIALNSTARTR - PR_MS_SPECIALNSTARTR;
    melee_change_motion(w, e, msid, mf, start, rate, 0.0F);
}

// ref: ftPr_SpecialS_8013D764 (deal_dmg_cb): the ball hit something and bounces off (SpecialNHit)
static void roll_hit(World *w, Entity *e)
{
    const u32 mf = (1u << 1) | (1u << 4) | (1u << 7) | (1u << 9) | (1u << 18) | (1u << 19) | (1u << 22) | (1u << 26) | (1u << 27);
    N_I(e, MV_N_XC) = 0;
    switch (pr_ms(w, e)) {
    case PR_MS_SPECIALNRELEASE:
    case PR_MS_SPECIALNTURN:
    case PR_MS_SPECIALAIRNCHARGERELEASE:
    case PR_MS_SPECIALAIRNSTARTTURN:
        N_I(e, MV_N_X0) -= ftPurinAttributes_x38(DA(w, e));
        e->posture.facing = N_F(e, MV_N_DIR) < 0.0F ? -1 : 1;
        melee_hitbox_clear_all(e);
        change(w, e, PR_MS_SPECIALNHIT, mf, X(e)->anim_frame, 0.0F);
        H(e)->cb_take_dmg = CB_ROLL_RESTORE;
        if (e->situation == SM_GROUND) {
            SELF(e).x = GRV(e) * PA(w, e, specialn_vel_x);
            melee_to_air(e);
        } else {
            SELF(e).x *= PA(w, e, specialn_vel_x);
        }
        SELF(e).y = PA(w, e, specialn_vel_y);
        SACC(e).x = SACC(e).y = 0.0F;
        GACC1(e) = 0.0F;
        GRV(e) = 0.0F;
        N_F(e, MV_N_FACING) = 0.0F;
        set_topn_rot(e, PI_2_F);
        break;
    default:
        break;
    }
}

static void rollout_callback(World *w, Entity *e, u32 id, Entity *other)
{
    (void)other;
    if (id == CB_ROLL_RESTORE) roll_restore(w, e);
    else if (id == CB_ROLL_HIT) roll_hit(w, e);
}

// ref: ftPr_SpecialS_8013D8E4: the hitbox is on only while fast enough, its damage from the speed
static void roll_hitbox(World *w, Entity *e)
{
    Hitbox *hb = &e->hit.hb[0];
    bool was_off = hb->state == SM_HB_OFF;
    f32 v = sm_absf(e->situation == SM_AIR ? SELF(e).x : GRV(e));
    if (v < PA(w, e, xCC)) hb->state = SM_HB_OFF;
    else if (was_off) hb->state = SM_HB_NEW;
    if (hb->state != SM_HB_OFF) {
        s32 dmg = (s32)(PA(w, e, x84) * (PA(w, e, x80) + v));
        if (dmg < 1) dmg = 1;
        const u32 a[2] = { 0, (u32)dmg };
        melee_hit_script_op(w, e, MELEE_SOP_HITBOX_DAMAGE, a, 2);   // ftColl_8007ABD0
    }
}

// ref: ftPr_SpecialS_8013DA24: the roll ends (SpecialNEnd / SpecialAirNEnd)
static void roll_end(World *w, Entity *e, bool air, u32 mf, f32 start)
{
    e->posture.facing = N_F(e, MV_N_DIR) < 0.0F ? -1 : 1;
    melee_hitbox_clear_all(e);
    if (!air) {
        change(w, e, e->posture.facing == 1 ? PR_MS_SPECIALNENDR : PR_MS_SPECIALNENDL, mf, start, 1.0F);
        GRV(e) *= PA(w, e, x90);
        SACC(e).y = 0.0F;
        SELF(e).y = 0.0F;
    } else {
        change(w, e, e->posture.facing == 1 ? PR_MS_SPECIALAIRNENDR : PR_MS_SPECIALAIRNENDL, mf, start, 1.0F);
        SELF(e).x *= PA(w, e, x90);
        SELF(e).y *= PA(w, e, x94);
        GACC1(e) = 0.0F;
        GRV(e) = 0.0F;
    }
    roll_callbacks(e);
    roll_restore(w, e);
    N_F(e, MV_N_FACING) = 0.0F;
    set_topn_rot(e, (f32)(MELEE_PI_2 * (f64)e->posture.facing));
}

// ref: ftPr_SpecialS_8013DC64: a new roll
static void roll_init(World *w, Entity *e)
{
    *pr_scale(w, e) = e->pose.bone[0].s;
    GRV(e) = 0.0F;
    N_I(e, MV_N_X0) = ftPurinAttributes_x34(DA(w, e));
    N_I(e, MV_N_X4) = -1;
    N_I(e, MV_N_X8) = -1;
    N_I(e, MV_N_XC) = 0;
    N_F(e, MV_N_X14) = 0.0F;
    N_F(e, MV_N_PREV) = 0.0F;
    N_F(e, MV_N_FACING) = 0.0F;
    N_I(e, MV_N_X24) = 0;
    N_I(e, MV_N_X28) = 0;
    N_I(e, MV_N_X2C) = (s32)PA(w, e, xA0);
    N_I(e, MV_N_X30) = 0;
    H(e)->cb_deal_dmg = CB_ROLL_HIT;
}

// ref: ftPr_SpecialS_8013DD54: the angle's wrap (the roll sound is presentation)
static void roll_sound(Entity *e)
{
    f32 *a = &N_F(e, MV_N_X14);
    while (*a < 0.0F) *a += TWO_PI_F;
    while (*a > TWO_PI_F) *a -= TWO_PI_F;
    N_F(e, MV_N_PREV) = *a;
}

// scaleAnimStep: four frames of squash after a launch, bounce or landing
static void squash_step(World *w, Entity *e)
{
    s32 f = N_I(e, MV_N_X8);
    const Vec3 s0 = *pr_scale(w, e);
    if (f >= 0 && f < 4) {
        e->pose.bone[0].s = v3(s0.x, s0.y * kSquashY[f], s0.z * kSquashZ[f]);
        N_I(e, MV_N_X8) = f + 1;
    } else {
        e->pose.bone[0].s = s0;
    }
}

// hitCapsuleToggle: the hitbox's group flips every x9C frames, so it can hit again
static void hitbox_toggle(World *w, Entity *e)
{
    N_I(e, MV_N_XC) += 1;
    if (N_I(e, MV_N_XC) >= ftPurinAttributes_x9C(DA(w, e)) && e->hit.hb[0].state != SM_HB_OFF) {
        e->hit.hb[0].group = (u8)((e->hit.hb[0].group + 1) & 1);
        N_I(e, MV_N_XC) = 0;
    }
}

static void rollout_enter_as(World *w, Entity *e, s32 right, s32 left)
{
    N_F(e, MV_N_DIR) = FACING(e);
    change(w, e, N_F(e, MV_N_DIR) == 1.0F ? right : left, MF_NONE, 0.0F, 1.0F);
    clear_cmd_vars(e);
    melee_anim_step(w, e);
    roll_init(w, e);
}

// ref: ftPr_SpecialN_Enter
static void rollout_enter(World *w, Entity *e)
{
    rollout_enter_as(w, e, PR_MS_SPECIALNSTARTR, PR_MS_SPECIALNSTARTL);
    SACC(e).y = 0.0F;
    SELF(e).y = 0.0F;
    N_F(e, MV_N_X1C) = PA(w, e, x44);
}

// ref: ftPr_SpecialAirN_Enter
static void rollout_air_enter(World *w, Entity *e)
{
    rollout_enter_as(w, e, PR_MS_SPECIALAIRNSTARTR, PR_MS_SPECIALAIRNSTARTL);
    SACC(e).y = PA(w, e, x3C);
    N_F(e, MV_N_X1C) = PA(w, e, x54);
}

// --- anim callbacks ---

// ref: ftPr_SpecialNStart_Anim / ftPr_SpecialAirNStart_Anim: into the charge, the ball frozen
static void start_to_charge(World *w, Entity *e, s32 loop, bool ground)
{
    N_F(e, MV_N_FACING) = 0.0F;
    if (melee_anim_remaining(e)) return;
    change(w, e, loop, (1u << 1) | (1u << 4) | (1u << 18), 0.0F, 0.0F);
    roll_callbacks(e);
    X(e)->anim_frame = 0.0F;
    melee_set_anim_rate(e, 0.0F);
    SELF(e).x = FACING(e) * 0.0001F;
    if (ground) GRV(e) = SELF(e).x;
    SACC(e).x = 0.0F;
    if (ground) GACC1(e) = 0.0F;
    set_topn_rot(e, PI_2_F);
}
static void start_anim(World *w, Entity *e) { start_to_charge(w, e, PR_MS_SPECIALNLOOP, true); }
static void air_start_anim(World *w, Entity *e) { start_to_charge(w, e, PR_MS_SPECIALAIRNCHARGELOOP, false); }

// ref: ftPr_SpecialNLoop_Anim / SpecialNFull_Anim (and the air ones): the charge grows by xA8 to
// xA4; at full charge the loop becomes Full
static void charge_anim(World *w, Entity *e, s32 full_msid)
{
    const u32 mf = (1u << 1) | (1u << 4) | (1u << 7) | (1u << 9) | (1u << 18) | (1u << 19) | (1u << 22) | (1u << 26) | (1u << 27);
    roll_sound(e);
    N_F(e, MV_N_FACING) = 0.0F;
    N_I(e, MV_N_X2C) = (s32)((f32)N_I(e, MV_N_X2C) + PA(w, e, xA8));
    if ((f32)N_I(e, MV_N_X2C) >= PA(w, e, xA4)) {
        N_I(e, MV_N_X2C) = (s32)PA(w, e, xA4);
        N_I(e, MV_N_X30) = 1;
        if (full_msid >= 0) change(w, e, full_msid, mf, X(e)->anim_frame, 0.0F);
    }
    N_F(e, MV_N_X14) += N_F(e, MV_N_DIR) * ((f32)N_I(e, MV_N_X2C) * (PA(w, e, xAC) * DEG2RAD));
    set_roll(w, e);
    set_topn_rot(e, PI_2_F);
}
static void loop_anim(World *w, Entity *e) { charge_anim(w, e, PR_MS_SPECIALNFULL); }
static void full_anim(World *w, Entity *e) { charge_anim(w, e, -1); }
static void air_loop_anim(World *w, Entity *e) { charge_anim(w, e, PR_MS_SPECIALAIRNCHARGEFULL); }
static void air_full_anim(World *w, Entity *e) { charge_anim(w, e, -1); }

// ref: ftPr_SpecialNRelease_Anim / SpecialAirNChargeRelease_Anim: the roll; it ends once its time
// is up and the ball turns past upside-down
static void release_anim_x(World *w, Entity *e, bool air)
{
    roll_sound(e);
    N_F(e, MV_N_FACING) = 0.0F;
    squash_step(w, e);
    hitbox_toggle(w, e);
    roll_hitbox(w, e);
    f32 old = N_F(e, MV_N_X14);
    f32 delta = air ? (0.2F * PA(w, e, x98) * N_F(e, MV_N_DIR)) * (DEG2RAD * (f32)N_I(e, MV_N_X2C) * PA(w, e, xBC))
                    : ((f32)N_I(e, MV_N_X2C) * DEG2RAD) * (0.2F * PA(w, e, x98) * N_F(e, MV_N_DIR));
    N_F(e, MV_N_X14) = old + delta;
    set_roll(w, e);
    N_I(e, MV_N_X0) -= 1;
    if (N_I(e, MV_N_X0) <= 0) {
        f32 a = N_F(e, MV_N_X14);
        if (PI_2_F < a && a < 3.0F * PI_2_F) {
            bool past = delta > 0.0F ? (a > PI_F && old < PI_F) : (a < PI_F && old > PI_F);
            if (past) {
                N_I(e, MV_N_X0) = 0;
                roll_end(w, e, air, 0x40012u, 0.0F);
                return;
            }
        }
    }
    set_topn_rot(e, PI_2_F);
}
static void release_anim(World *w, Entity *e) { release_anim_x(w, e, false); }
static void air_release_anim(World *w, Entity *e) { release_anim_x(w, e, true); }

// ref: ftPr_SpecialNTurn_Anim / SpecialAirNStartTurn_Anim: the turn spins back; its time up, the
// roll ends the other way
static void turn_anim_x(World *w, Entity *e, bool air)
{
    roll_sound(e);
    squash_step(w, e);
    f32 d = 0.2F * PA(w, e, x6C) * -N_F(e, MV_N_DIR);
    N_F(e, MV_N_X14) += air ? PA(w, e, xBC) * d : d;
    set_roll(w, e);
    N_I(e, MV_N_X0) -= 1;
    if (N_I(e, MV_N_X0) <= 0) {
        N_I(e, MV_N_X0) = 0;
        N_F(e, MV_N_DIR) = -N_F(e, MV_N_DIR);
        roll_end(w, e, false, 0x40012u, 0.0F);
        return;
    }
    N_I(e, MV_N_X24) += 1;   // the dust effect's count (presentation)
    set_topn_rot(e, PI_2_F);
}
static void turn_anim(World *w, Entity *e) { turn_anim_x(w, e, false); }
static void air_turn_anim(World *w, Entity *e) { turn_anim_x(w, e, true); }

// ref: ftPr_SpecialNEnd_Anim / SpecialAirNEnd_Anim
static void end_anim(World *w, Entity *e)
{
    N_F(e, MV_N_FACING) = 0.0F;
    squash_step(w, e);
    if (!melee_anim_remaining(e)) {
        roll_restore(w, e);
        melee_wait_enter(w, e, 0.0F);
    }
}

static void air_end_anim(World *w, Entity *e)
{
    N_F(e, MV_N_FACING) = 0.0F;
    squash_step(w, e);
    if (!melee_anim_remaining(e)) {
        roll_restore(w, e);
        f32 lag = PA(w, e, xD8);
        if (lag == 0.0F) melee_fall_enter(w, e);
        else melee_fallspecial_enter(w, e, 1, 0, true, 1.0F, lag);
    }
}

// ref: ftPr_SpecialNHit_Anim
static void hit_anim(World *w, Entity *e)
{
    squash_step(w, e);
    N_F(e, MV_N_X14) += PA(w, e, xBC) * (0.2F * PA(w, e, x6C) * -N_F(e, MV_N_DIR));
    set_roll(w, e);
    set_topn_rot(e, PI_2_F);
}

// --- input callbacks ---

// ref: ftPr_SpecialNLoop_IASA / SpecialNFull_IASA (and the air ones): letting go of B rolls
static void charge_interrupt_x(World *w, Entity *e, bool air)
{
    if (IN(e)->held[0] & PAD_B) return;
    change(w, e, air ? PR_MS_SPECIALAIRNCHARGERELEASE : PR_MS_SPECIALNRELEASE,
           (1u << 1) | (1u << 4) | (1u << 7) | (1u << 12) | (1u << 18), X(e)->anim_frame, 0.0F);
    roll_callbacks(e);
    melee_anim_step(w, e);
    f32 v = N_F(e, MV_N_DIR) * (PA(w, e, xC0) * ((f32)N_I(e, MV_N_X2C) - PA(w, e, xA0)));
    if (air) SELF(e).x = v;
    else GRV(e) = v;
    set_topn_rot(e, PI_2_F);
    set_roll(w, e);
}
static void charge_interrupt(World *w, Entity *e) { charge_interrupt_x(w, e, false); }
static void air_charge_interrupt(World *w, Entity *e) { charge_interrupt_x(w, e, true); }

// ref: ftPr_SpecialNRelease_IASA: the stick against the roll turns it (SpecialNTurn)
static void release_interrupt(World *w, Entity *e)
{
    const u32 mf = (1u << 1) | (1u << 4) | (1u << 7) | (1u << 9) | (1u << 18) | (1u << 19) | (1u << 22) | (1u << 26) | (1u << 27);
    if (!(sm_absf(LSX(e)) > PA(w, e, x68))) return;
    f32 dir = LSX(e) < 0.0F ? -1.0F : 1.0F;
    if (N_F(e, MV_N_DIR) == dir) return;
    melee_hitbox_clear_all(e);
    N_F(e, MV_N_FACING) = dir;
    N_F(e, MV_N_DIR) = -dir;
    change(w, e, PR_MS_SPECIALNTURN, mf, X(e)->anim_frame, 0.0F);
    roll_callbacks(e);
    N_F(e, MV_N_X10) = GRV(e);
    N_F(e, MV_N_X1C) = -0.05F * GRV(e);
    N_I(e, MV_N_X24) = 0;
    set_roll(w, e);
}

// --- physics ---

// ref: ftPr_SpecialNStart_Phys (and Loop, Full): still
static void start_phys(World *w, Entity *e)
{
    (void)w;
    GACC1(e) = 0.0F;
    GRV(e) = 0.0F;
    SELF(e).x = FACING(e) * 0.0001F;
    SELF(e).y = 0.0F;
    SACC(e).y = 0.0F;
    SACC(e).x = 0.0F;
}

// ref: ftPr_SpecialNRelease_Phys: the speed from the charge, slopes, clamped by x4C and x50
static void release_phys(World *w, Entity *e)
{
    f32 slope = e->coll.floor_normal.x;
    f32 base = N_F(e, MV_N_DIR) * (PA(w, e, xC0) * ((f32)N_I(e, MV_N_X2C) - PA(w, e, xB8)));
    f32 infl = PA(w, e, xC8) * (base * sm_absf(slope));
    GRV(e) = slope > 0.0F ? base + infl : base - infl;
    f32 m = PA(w, e, x4C);
    if (sm_absf(GRV(e)) > m) GRV(e) = GRV(e) < 0.0F ? -m : m;
    m = PA(w, e, x50);
    if (sm_absf(GRV(e)) > m) GRV(e) = GRV(e) < 0.0F ? -m : m;
    N_F(e, MV_N_X18) = sm_absf(GRV(e));
    SACC(e).y = 0.0F;
    SELF(e).y = 0.0F;
    melee_self_from_ground(w, e);
    N_I(e, MV_N_X2C) = (s32)((f32)N_I(e, MV_N_X2C) - PA(w, e, xB4));
    if ((f32)N_I(e, MV_N_X2C) < PA(w, e, xB8)) roll_end(w, e, false, 0x40012u, 0.0F);
}

// ref: ftPr_SpecialNTurn_Phys: the ball slows, then rolls back the other way (SpecialNRelease)
static void turn_phys(World *w, Entity *e)
{
    f32 scale = PA(w, e, xC4) * melee_env_friction_mul(w, e);
    f32 slope = sm_absf(e->coll.floor_normal.x);
    f32 x1C = N_F(e, MV_N_X1C);
    f32 infl = PA(w, e, xC8) * (x1C * slope);
    GRV(e) += e->coll.floor_normal.x > 0.0F ? scale * (x1C + infl) : scale * (x1C - infl);
    SACC(e).y = 0.0F;
    SELF(e).y = 0.0F;
    melee_self_from_ground(w, e);
    f32 x10 = N_F(e, MV_N_X10);
    bool back = x10 > 0.0F ? GRV(e) < 0.0F : GRV(e) > 0.0F;
    if (back && sm_absf(GRV(e)) >= sm_absf(x10 * PA(w, e, xD0))) {
        u32 mf = (1u << 4) | (1u << 18) | (1u << 25) | (x10 > 0.0F ? 0u : (1u << 1));
        change(w, e, PR_MS_SPECIALNRELEASE, mf, X(e)->anim_frame, 0.0F);
        new_attack_instance(w, e);   // x21EC = ftPr_SpecialS_8013D8B0
        roll_callbacks(e);
        // ftPr_SetFacingDir
        if (N_F(e, MV_N_FACING) != 0.0F) {
            N_F(e, MV_N_DIR) = N_F(e, MV_N_FACING);
            e->posture.facing = N_F(e, MV_N_FACING) < 0.0F ? -1 : 1;
        }
        N_F(e, MV_N_FACING) = 0.0F;
        N_I(e, MV_N_XC) = 0;
    }
    set_topn_rot(e, PI_2_F);
    set_roll(w, e);
}

// ref: ftPr_SpecialNEnd_Phys
static void end_phys(World *w, Entity *e)
{
    melee_gr_deaccel(e, ATTR(w, e, ground_friction));
    melee_self_from_ground(w, e);
}

// ref: ftPr_SpecialAirNStart_Phys (and ChargeLoop, ChargeFull, End): the ball's own gravity
static void air_fall_phys(World *w, Entity *e) { melee_fall_step(e, PA(w, e, x3C), PA(w, e, x40)); }

// ref: ftPr_SpecialAirNChargeRelease_Phys
static void air_release_phys(World *w, Entity *e)
{
    SELF(e).x = N_F(e, MV_N_DIR) * (PA(w, e, xC0) * ((f32)N_I(e, MV_N_X2C) - PA(w, e, xB8)));
    SELF(e).x -= SELF(e).x > 0.0F ? PA(w, e, x58) : -PA(w, e, x58);
    f32 m = PA(w, e, x5C);
    if (sm_absf(SELF(e).x) < m) SELF(e).x = SELF(e).x < 0.0F ? -m : m;
    N_F(e, MV_N_X18) = sm_absf(SELF(e).x);
    melee_fall_step(e, PA(w, e, x3C), PA(w, e, x40));
    N_I(e, MV_N_X2C) = (s32)((f32)N_I(e, MV_N_X2C) - PA(w, e, xB4));
    if ((f32)N_I(e, MV_N_X2C) < PA(w, e, xB8)) roll_end(w, e, true, 0x40012u, 0.0F);
}

// ref: ftPr_SpecialAirNStartTurn_Phys
static void air_turn_phys(World *w, Entity *e)
{
    SELF(e).x -= SELF(e).x > 0.0F ? PA(w, e, x58) : -PA(w, e, x58);
    f32 m = PA(w, e, x5C);
    if (sm_absf(SELF(e).x) < m) SELF(e).x = SELF(e).x < 0.0F ? -m : m;
    melee_fall_step(e, PA(w, e, x3C), PA(w, e, x40));
    set_topn_rot(e, PI_2_F);
    set_roll(w, e);
}

// ref: ftPr_SpecialNHit_Phys
static void hit_phys(World *w, Entity *e)
{
    if (SELF(e).y <= -PA(w, e, x40)) melee_drift(w, e);
    melee_fall_step(e, PA(w, e, x3C), PA(w, e, x40));
}

// --- collision ---

#define MF_N_SWITCH ((1u << 1) | (1u << 4) | (1u << 7) | (1u << 12) | (1u << 14) | (1u << 18) | (1u << 19) | (1u << 22) | (1u << 26) | (1u << 27))
#define MF_N_CHARGE_SWITCH ((1u << 1) | (1u << 4) | (1u << 7) | (1u << 12) | (1u << 18))
#define MF_N_ROLL_SWITCH ((1u << 1) | (1u << 3) | (1u << 4) | (1u << 7) | (1u << 12) | (1u << 14) | (1u << 18) | (1u << 19) | (1u << 22) | (1u << 26) | (1u << 27))

// ref: ftPr_SpecialNStart_Coll
static void start_coll(World *w, Entity *e)
{
    if (on_ground_run_off(w, e)) return;
    melee_to_air(e);
    change(w, e, N_F(e, MV_N_DIR) == 1.0F ? PR_MS_SPECIALAIRNSTARTR : PR_MS_SPECIALAIRNSTARTL, MF_N_SWITCH,
           X(e)->anim_frame, 1.0F);
    roll_callbacks(e);
}

// ref: ftPr_SpecialNLoop_Coll / SpecialNFull_Coll
static void charge_coll_x(World *w, Entity *e, s32 air_msid)
{
    if (on_ground_run_off(w, e)) return;
    melee_to_air(e);
    change(w, e, air_msid, MF_N_CHARGE_SWITCH, X(e)->anim_frame, 0.0F);
    roll_callbacks(e);
    set_topn_rot(e, PI_2_F);
    set_roll(w, e);
}
static void loop_coll(World *w, Entity *e) { charge_coll_x(w, e, PR_MS_SPECIALAIRNCHARGELOOP); }
static void full_coll(World *w, Entity *e) { charge_coll_x(w, e, PR_MS_SPECIALAIRNCHARGEFULL); }

// The wall bounce of the rolling states (wallBounceEffect's gameplay part): a wall against the
// roll (Collide_LeftWallMask rolling right, RightWall rolling left) slows and turns the ball.
// ref: ftpurinspecialn.c:wallBounceEffect: a wall hit also shakes the camera (a medium quake; its ring effect 0x406 and
// the rumble are not simulated here)
static bool roll_wall(World *w, Entity *e)
{
    u32 f = X(e)->env_flags;
    bool hit = N_F(e, MV_N_DIR) == 1.0F ? (f & MELEE_COLLIDE_LWALL_MASK) != 0 : (f & MELEE_COLLIDE_RWALL_MASK) != 0;
    if (hit) melee_gfx_quake(w, e, MELEE_QK_MEDIUM);
    return hit;
}

// ref: ftPr_SpecialNRelease_Coll: rolling on the ball's box; off the floor it rolls on in the air
static void release_coll(World *w, Entity *e)
{
    bool on = melee_env_ground_box(w, e, MELEE_GROUND_RUN_OFF, &kBallEcb);   // ft_80082888
    if (roll_wall(w, e)) {
        f32 k = PA(w, e, xD4);
        N_I(e, MV_N_X2C) = (s32)((f32)N_I(e, MV_N_X2C) * k);
        if (N_I(e, MV_N_X2C) < 0) N_I(e, MV_N_X2C) = 0;
        N_F(e, MV_N_X18) *= k;
        GRV(e) = -GRV(e) * k;
        SELF(e).x = -SELF(e).x * k;
        N_F(e, MV_N_DIR) = GRV(e) < 0.0F ? -1.0F : 1.0F;
        set_topn_rot(e, PI_2_F);
    }
    if (!on) {
        melee_to_air(e);
        change(w, e, PR_MS_SPECIALAIRNCHARGERELEASE, MF_N_ROLL_SWITCH, X(e)->anim_frame, 0.0F);
        roll_callbacks(e);
        set_roll(w, e);
        set_topn_rot(e, PI_2_F);
        N_F(e, MV_N_X1C) = PA(w, e, x54);
    }
}

// ref: ftPr_SpecialNTurn_Coll (ft_80082888 fast, ft_80082978 slow: stop at edges)
static void turn_coll(World *w, Entity *e)
{
    MeleeGround mode = sm_absf(GRV(e)) > PA(w, e, x74) ? MELEE_GROUND_RUN_OFF : MELEE_GROUND_STOP;
    if (melee_env_ground_box(w, e, mode, &kBallEcb)) return;
    melee_to_air(e);
    change(w, e, PR_MS_SPECIALAIRNSTARTTURN, MF_N_SWITCH, X(e)->anim_frame, 0.0F);
    roll_callbacks(e);
}

// ref: ftPr_SpecialNEnd_Coll
static void end_coll(World *w, Entity *e)
{
    if (on_ground_run_off(w, e)) return;
    melee_to_air(e);
    roll_end(w, e, true, MF_N_SWITCH, X(e)->anim_frame);
}

// ref: ftPr_SpecialAirNStart_Coll
static void air_start_coll(World *w, Entity *e)
{
    if (!air_landed(w, e)) return;
    melee_land_from_air(w, e);
    change(w, e, N_F(e, MV_N_DIR) == 1.0F ? PR_MS_SPECIALNSTARTR : PR_MS_SPECIALNSTARTL, MF_N_SWITCH, X(e)->anim_frame,
           1.0F);
    roll_callbacks(e);
}

// ref: ftPr_SpecialAirNChargeLoop_Coll / ChargeFull_Coll
static void air_charge_coll_x(World *w, Entity *e, s32 ground_msid)
{
    if (!air_landed(w, e)) return;
    melee_land_from_air(w, e);
    change(w, e, ground_msid, MF_N_CHARGE_SWITCH, X(e)->anim_frame, 0.0F);
    roll_callbacks(e);
    set_topn_rot(e, PI_2_F);
    set_roll(w, e);
}
static void air_loop_coll(World *w, Entity *e) { air_charge_coll_x(w, e, PR_MS_SPECIALNLOOP); }
static void air_full_coll(World *w, Entity *e) { air_charge_coll_x(w, e, PR_MS_SPECIALNFULL); }

// ref: ftPr_SpecialAirNChargeRelease_Coll: the ball bounces on landing until slow, then rolls on
// the ground (ft_8008239C, looking for ledges the way it rolls); off the ground it can catch a
// ledge (ftPr_SpecialAirNChargeRelease_Coll_inline: the scale and facing come back and the game
// enters CliffCatch a second time)
static void air_release_coll(World *w, Entity *e)
{
    X(e)->coll_facing = (s8)(N_F(e, MV_N_DIR) == 1.0F ? 1 : -1);   // mpCollSetFacingDir(coll, dir)
    bool landed = melee_env_air_box(w, e, X(e)->ledge_cooldown ? 0 : MELEE_AIR_LEDGE_SET, true, &kBallEcb);
    if (roll_wall(w, e)) {
        f32 k = PA(w, e, xD4);
        N_I(e, MV_N_X2C) = (s32)((f32)N_I(e, MV_N_X2C) * k);
        if (N_I(e, MV_N_X2C) < 0) N_I(e, MV_N_X2C) = 0;
        N_F(e, MV_N_X18) *= k;
        SELF(e).x = -SELF(e).x * k;
        N_F(e, MV_N_DIR) = -N_F(e, MV_N_DIR);
    }
    if (!landed) {
        if (melee_cliff_catch(w, e)) {
            roll_restore(w, e);   // the scale, TopN's turn and the facing (the inline's)
            melee_cliff_catch_enter(w, e);
        }
        return;
    }
    f32 vy = sm_absf(SELF(e).y * PA(w, e, x78));
    SELF(e).y = vy;
    if (vy < PA(w, e, x7C)) {
        melee_land_from_air(w, e);
        change(w, e, PR_MS_SPECIALNRELEASE, MF_N_ROLL_SWITCH, X(e)->anim_frame, 0.0F);
        roll_callbacks(e);
        f32 v = N_F(e, MV_N_X18) * N_F(e, MV_N_DIR);
        GRV(e) = v;
        SELF(e).x = v;
        SELF(e).z = 0.0F;
        SELF(e).y = 0.0F;
        set_roll(w, e);
        set_topn_rot(e, PI_2_F);
        N_F(e, MV_N_X1C) = PA(w, e, x44);
    } else {
        if (sm_absf(LSX(e)) > PA(w, e, x68)) {
            N_F(e, MV_N_DIR) = LSX(e) < 0.0F ? -1.0F : 1.0F;
            SELF(e).x = GRV(e) = N_F(e, MV_N_X18) * N_F(e, MV_N_DIR);
            set_topn_rot(e, PI_2_F);
        }
        set_roll(w, e);
    }
    N_I(e, MV_N_X8) = 0;
}

// ref: ftPr_SpecialAirNStartTurn_Coll (ft_800824A0)
static void air_turn_coll(World *w, Entity *e)
{
    if (!melee_env_air_box(w, e, 0, true, &kBallEcb)) return;
    melee_land_from_air(w, e);
    change(w, e, PR_MS_SPECIALNTURN, MF_N_SWITCH, X(e)->anim_frame, 0.0F);
    roll_callbacks(e);
    GRV(e) = SELF(e).x;
    SELF(e).z = 0.0F;
    SELF(e).y = 0.0F;
}

// ref: ftPr_SpecialAirNEnd_Coll
static void air_end_coll(World *w, Entity *e)
{
    if (!air_landed(w, e)) return;
    melee_land_from_air(w, e);
    roll_end(w, e, false, MF_N_SWITCH, X(e)->anim_frame);
}

// ref: ftPr_SpecialNHit_Coll: landing from the bounce (with xD8's helpless lag when set)
static void hit_coll(World *w, Entity *e)
{
    if (!melee_env_air_box(w, e, 0, true, &kBallEcb)) return;
    roll_restore(w, e);
    melee_land_from_air(w, e);
    f32 lag = PA(w, e, xD8);
    if (lag == 0.0F) melee_wait_enter(w, e, 0.0F);
    else melee_landingfallspecial_enter(w, e, false, lag);
}

#define ROLLOUT_STATES                                                                                                    \
    ST(PR_MS_SPECIALNSTARTR, "SpecialNStartR", start_anim, NULL, start_phys, start_coll, MOVE_SPECIALN),                  \
    ST(PR_MS_SPECIALNSTARTL, "SpecialNStartL", start_anim, NULL, start_phys, start_coll, MOVE_SPECIALN),                  \
    ST(PR_MS_SPECIALNLOOP, "SpecialNLoop", loop_anim, charge_interrupt, start_phys, loop_coll, MOVE_SPECIALN),            \
    ST(PR_MS_SPECIALNFULL, "SpecialNFull", full_anim, charge_interrupt, start_phys, full_coll, MOVE_SPECIALN),            \
    ST(PR_MS_SPECIALNRELEASE, "SpecialNRelease", release_anim, release_interrupt, release_phys, release_coll, MOVE_SPECIALN), \
    ST(PR_MS_SPECIALNTURN, "SpecialNTurn", turn_anim, NULL, turn_phys, turn_coll, MOVE_SPECIALN),                         \
    ST(PR_MS_SPECIALNENDR, "SpecialNEndR", end_anim, NULL, end_phys, end_coll, MOVE_SPECIALN),                            \
    ST(PR_MS_SPECIALNENDL, "SpecialNEndL", end_anim, NULL, end_phys, end_coll, MOVE_SPECIALN),                            \
    ST(PR_MS_SPECIALAIRNSTARTR, "SpecialAirNStartR", air_start_anim, NULL, air_fall_phys, air_start_coll, MOVE_SPECIALN), \
    ST(PR_MS_SPECIALAIRNSTARTL, "SpecialAirNStartL", air_start_anim, NULL, air_fall_phys, air_start_coll, MOVE_SPECIALN), \
    ST(PR_MS_SPECIALAIRNCHARGELOOP, "SpecialAirNChargeLoop", air_loop_anim, air_charge_interrupt, air_fall_phys,          \
       air_loop_coll, MOVE_SPECIALN),                                                                                     \
    ST(PR_MS_SPECIALAIRNCHARGEFULL, "SpecialAirNChargeFull", air_full_anim, air_charge_interrupt, air_fall_phys,          \
       air_full_coll, MOVE_SPECIALN),                                                                                     \
    ST(PR_MS_SPECIALAIRNCHARGERELEASE, "SpecialAirNChargeRelease", air_release_anim, NULL, air_release_phys,              \
       air_release_coll, MOVE_SPECIALN),                                                                                  \
    ST(PR_MS_SPECIALAIRNSTARTTURN, "SpecialAirNStartTurn", air_turn_anim, NULL, air_turn_phys, air_turn_coll,             \
       MOVE_SPECIALN),                                                                                                    \
    ST(PR_MS_SPECIALAIRNENDR, "SpecialAirNEndR", air_end_anim, NULL, air_fall_phys, air_end_coll, MOVE_SPECIALN),         \
    ST(PR_MS_SPECIALAIRNENDL, "SpecialAirNEndL", air_end_anim, NULL, air_fall_phys, air_end_coll, MOVE_SPECIALN),         \
    ST(PR_MS_SPECIALNHIT, "SpecialNHit", hit_anim, NULL, hit_phys, hit_coll, MOVE_SPECIALN),

// --- the row -------------------------------------------------------------------------------------------

static void on_spawn(World *w, Entity *e)
{
    (void)w;
    PurinVars *v = FV(e);
    v->x222C = 0;
    v->x2230 = e->pose.bone[0].s;
}

#define ST(id, name, upd, intr, phys, map, move) \
    [(id) - MS_COUNT] = { { name, id, -1, upd, intr, phys, map }, SM_OF(id), move }

static const MeleeStateDef kStates[PR_MS_SELFCOUNT] = {
    MELEE_MULTIJUMP_STATE(PR_MS_JUMPAERIALF1 + 0, "JumpAerialF1", PR_SM_JUMPAERIALF1 + 0),
    MELEE_MULTIJUMP_STATE(PR_MS_JUMPAERIALF1 + 1, "JumpAerialF2", PR_SM_JUMPAERIALF1 + 1),
    MELEE_MULTIJUMP_STATE(PR_MS_JUMPAERIALF1 + 2, "JumpAerialF3", PR_SM_JUMPAERIALF1 + 2),
    MELEE_MULTIJUMP_STATE(PR_MS_JUMPAERIALF1 + 3, "JumpAerialF4", PR_SM_JUMPAERIALF1 + 3),
    MELEE_MULTIJUMP_STATE(PR_MS_JUMPAERIALF1 + 4, "JumpAerialF5", PR_SM_JUMPAERIALF1 + 4),
    ROLLOUT_STATES
    ST(PR_MS_SPECIALS, "SpecialS", anim_end_wait, NULL, phys_root_or_friction, pound_coll, MOVE_SPECIALS),
    ST(PR_MS_SPECIALAIRS, "SpecialAirS", anim_end_fall, NULL, pound_air_phys, pound_air_coll, MOVE_SPECIALS),
    ST(PR_MS_SPECIALHIL, "SpecialHiL", anim_end_wait, NULL, melee_phys_ground_friction, sing_coll, MOVE_SPECIALHI),
    ST(PR_MS_SPECIALAIRHIL, "SpecialAirHiL", anim_end_fall, NULL, melee_phys_air_hitstun, sing_air_coll, MOVE_SPECIALHI),
    ST(PR_MS_SPECIALHIR, "SpecialHiR", anim_end_wait, NULL, melee_phys_ground_friction, sing_coll, MOVE_SPECIALHI),
    ST(PR_MS_SPECIALAIRHIR, "SpecialAirHiR", anim_end_fall, NULL, melee_phys_air_hitstun, sing_air_coll, MOVE_SPECIALHI),
    ST(PR_MS_SPECIALLWL, "SpecialLwL", anim_end_wait, NULL, melee_phys_ground_friction, rest_coll, MOVE_SPECIALLW),
    ST(PR_MS_SPECIALAIRLWL, "SpecialAirLwL", anim_end_fall, NULL, melee_phys_air_hitstun, rest_air_coll, MOVE_SPECIALLW),
    ST(PR_MS_SPECIALLWR, "SpecialLwR", anim_end_wait, NULL, melee_phys_ground_friction, rest_coll, MOVE_SPECIALLW),
    ST(PR_MS_SPECIALAIRLWR, "SpecialAirLwR", anim_end_fall, NULL, melee_phys_air_hitstun, rest_air_coll, MOVE_SPECIALLW),
};

// --- Kirby's Jigglypuff copy (ref: ftKirby/ftkirbyspecialpurin.c) ----------------------------------------------------------
// ftKb_MS_PrSpecialNStartR.. 475..491 (ftKb_SM_* 410.., FtMoveId_KbSpecialNPr 35): Jigglypuff's seventeen Rollout states
#undef ST
#define ST(id, name, upd, intr, phys, map, move) \
    { { "Pr" name, (id) - PR_MS_SPECIALNSTARTR + KB_MS_PRSPECIALNSTARTR, -1, upd, intr, phys, map }, 410 + (id) - PR_MS_SPECIALNSTARTR, 35 }
const MeleeStateDef kMeleeKbPurinStates[17] = { ROLLOUT_STATES };
#undef ST
// ref: ftKb_SpecialNPr_80101560 / 80101618
void melee_kb_pr_enter(World *w, Entity *e) { rollout_enter(w, e); }
void melee_kb_pr_enter_air(World *w, Entity *e) { rollout_air_enter(w, e); }
// Kirby's take_dmg_cb in the roll is ftKb_Init_800EE7B8, whose hat switch (ftKb_SpecialN_800F1A8C) has no Jigglypuff case: a hit
// leaves the scale and the facing as they are (only Jigglypuff's own ftPr_SpecialS_8013D658 restores them)
void melee_kb_pr_callback(World *w, Entity *e, u32 id, Entity *other)
{
    if (id == CB_ROLL_HIT) rollout_callback(w, e, id, other);   // deal_dmg_cb: fn_80100E0C
}

const MeleeSpecials kMeleeSpecialsPurin = {
    .special_n = rollout_enter,
    .special_air_n = rollout_air_enter,
    .special_s = pound_enter,
    .special_air_s = pound_air_enter,
    .special_hi = sing_enter,
    .special_air_hi = sing_air_enter,
    .special_lw = rest_enter,
    .special_air_lw = rest_air_enter,
    .states = kStates,
    .nstates = PR_MS_SELFCOUNT,
    .jump_aerial = melee_multijump_gate,   // ftPr_Init_OnLoad: can_multijump
    .on_spawn = on_spawn,
    .callback = rollout_callback,
};
