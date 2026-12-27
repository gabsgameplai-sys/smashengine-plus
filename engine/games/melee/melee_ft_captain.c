// melee_ft_captain.c — Captain Falcon and Ganondorf, who share their special moves' code
// (ref: melee src/melee/ft/kinds/ftCaptain/*.c; ftGanon/ftganon.c's state table points at the same
// functions, the moves differ only by the data: attributes, animations and scripts):
//   - Falcon / Warlock Punch (SpecialN, SpecialAirN: ftcaptainspecialn.c), aimed in the air;
//   - Raptor Boost / Gerudo Dragon (SpecialSStart -> SpecialS, and the air ones: ftcaptainspecials.c):
//     an inert hitbox that touches a fighter (hurtbox_detect_cb) turns the start into the hit;
//   - Falcon / Dark Dive (SpecialHi, SpecialAirHi -> SpecialHiCatch -> SpecialHiThrow:
//     ftcaptainspecialhi.c): a catch box grabs, the caught fighter is in CaptureCaptain (a common
//     state, here too), the explosion is the throw's hitbox;
//   - Falcon Kick / Wizard's Foot (SpecialLw, SpecialAirLw and their ends: ftcaptainspeciallw.c).
// The effects are cosmetic events (melee_effect.h): Falcon Punch's trail (1167 / 1291), Raptor Boost's start, dash
// and air dash (1169-1171 / 1293-1295) and Falcon Kick's foot flame (0x490 / 0x50C); Falcon's are fire, Ganondorf's
// dark. The item swings are not simulated.
#include <stdio.h>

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
#define DA(w, e, field) ftCaptain_DatAttrs_##field(ca_attr((w), (e)))
#define AF_TRANSN (1u << 31)   // x594_b0: TransN is root motion
// x2219_b0 (the fighter's own effect is out: the next flag ends it), kept in throw_flags' spare bit; cleared by a
// motion change that doesn't keep the GFX, as Fighter_ChangeMotionState's ftCommon_8007DB24 does
#define CA_FX_B0 (1 << 8)
// ftCa_MS_* (ref: ftCaptain/forward.h)
enum {
    CA_MS_SPECIALN = MS_COUNT + 6, CA_MS_SPECIALAIRN, CA_MS_SPECIALSSTART, CA_MS_SPECIALS, CA_MS_SPECIALAIRSSTART,
    CA_MS_SPECIALAIRS, CA_MS_SPECIALHI, CA_MS_SPECIALAIRHI, CA_MS_SPECIALHICATCH, CA_MS_SPECIALHITHROW, CA_MS_SPECIALLW,
    CA_MS_SPECIALLWEND, CA_MS_SPECIALAIRLW, CA_MS_SPECIALAIRLWEND, CA_MS_SPECIALAIRLWENDAIR, CA_MS_SPECIALLWENDAIR,
    CA_MS_SPECIALHITHROW1, CA_MS_COUNT,
};
// ftCa_SM_* from ftCo_SM_Count (295)
enum { CA_SM_BASE = 295 };
// FtMoveId (ref: ft/forward.h)
enum { FTPART_LFOOTJA = 9, FTPART_RFOOTJA = 14 };   // Fighter_Part (ref: ft/forward.h)
enum { MOVE_SPECIALN = 18, MOVE_SPECIALS = 19, MOVE_SPECIALHI = 20, MOVE_SPECIALLW = 21 };
// ftCo_MS_CaptureCaptain / ftCo_SM_CaptureCaptain (ref: ftCommon/forward.h, ftmotionstates.c)
enum { MS_CAPTURECAPTAIN = 275, SM_CAPTURECAPTAIN = 276 };

// This fighter's callbacks (melee_hit.h MCB_SPECIAL ids)
enum {
    MCB_CA_SPECIALS_DETECT = MCB_SPECIAL,   // hurtbox_detect_cb: ftCa_SpecialS_OnDetect
    MCB_CA_SPECIALHI_INIT,                  // x21EC: ftCa_SpecialLw_800E49FC
    MCB_CA_CATCH,                           // grab_cb: ftCa_SpecialLw_800E5128
    MCB_CA_CAPTURED,                        // grabbed_cb: ftCo_8009CA0C (the caught fighter)
    MCB_CA_FOLLOW_VICTIM,                   // accessory4_cb: ftCa_SpecialLw_800E550C
    MCB_CA_SPECIALLW_HIT,                   // deal_dmg_cb: ftCa_SpecialHi_800E400C
    MCB_CA_TAKE_DMG,                        // take_dmg_cb / death2_cb: ftCa_Init_800E28C8 (ftCa_SpecialS_RemoveGFX)
};

// Motion vars (the game's mv.ca union; laid out here as whole words)
enum { MV_S_GRAV = 0x0 };                                                      // specials.grav
enum { MV_HI_X0 = 0x0, MV_HI_B0 = 0x4, MV_HI_B1 = 0x8, MV_HI_VX = 0xC, MV_HI_VY = 0x10 };   // specialhi
enum { MV_LW_X0 = 0x0, MV_LW_FRICTION = 0x4 };                                  // speciallw

// Motion flags the moves' ground/air switches pass (the decomp's transition_flags)
#define MF_KEEP_GFX_ (1u << 1)
#define MF_N_TRANSITION (MF_KEEP_GFX_ | (1u << 7) | (1u << 11) | (1u << 12) | (1u << 14) | (1u << 18) | (1u << 19) | \
                         (1u << 22) | (1u << 26) | (1u << 27))
#define MF_S_TRANSITION (MF_KEEP_GFX_ | (1u << 7) | (1u << 12) | (1u << 14) | (1u << 18) | (1u << 19) | (1u << 22) | \
                         (1u << 26) | (1u << 27))

static void change(World *w, Entity *e, s32 msid, u32 flags) { melee_change_motion(w, e, msid, flags, 0.0F, 1.0F, 0.0F); }

// --- shared physics and collision (ref: ft_084E.c, ft_081B.c, ftcommon.c) -----------------------------

// ref: ft_084E.c:ft_80085030 via ft_80084FA8: root motion, else traction (doubled above walk speed)
static void phys_root_or_friction(World *w, Entity *e)
{
    f32 friction = ATTR(w, e, ground_friction);
    if (sm_absf(GRV(e)) > ATTR(w, e, walk_max_vel)) friction *= CD(w, friction_when_above_walk_speed);
    if (X(e)->anim_flags & AF_TRANSN) GACC1(e) = X(e)->transn_off.z * FACING(e) - GRV(e);
    else melee_gr_deaccel(e, friction);
    melee_self_from_ground(w, e);
}

// ref: ft_084E.c:ft_80085088 -> ft_800850E0: the ground speed is TransN's, else traction
static void phys_root_ground(World *w, Entity *e)
{
    if (X(e)->anim_flags & AF_TRANSN) GRV(e) = X(e)->transn_off.z * FACING(e);
    else melee_gr_deaccel(e, ATTR(w, e, ground_friction));
    melee_self_from_ground(w, e);
}

// ref: ft_084E.c:ft_80085134 (the air speed is TransN's)
static void phys_root_air(Entity *e)
{
    SELF(e).x = X(e)->transn_off.z * FACING(e);
    SELF(e).y = X(e)->transn_off.y;
}

// ref: ftcommon.c:ftCommon_8007E5AC (TopN tilts to the floor)
static void tilt_to_floor(Entity *e)
{
    Vec2 n = e->coll.floor_normal;
    e->pose.bone[0].r[2] = -melee_atan2f(n.x, n.y);
}

// ref: ftcommon.c:ftCommon_ClampAirDrift
static void clamp_air_drift(World *w, Entity *e)
{
    f32 max = ATTR(w, e, air_drift_max);
    if (SELF(e).x < -max) SELF(e).x = -max;
    else if (SELF(e).x > max) SELF(e).x = max;
}

// ref: ftcommon.c:ftCommon_8007D92C
static void wait_or_fall(World *w, Entity *e)
{
    if (e->situation == SM_AIR) melee_fall_enter(w, e);
    else melee_wait_enter(w, e, 0.0F);
}

// Collision calls: ft_800827A0 (on the floor, stopping at edges), ft_80082708 (on the floor,
// running off), ft_80081D0C (airborne: landed?), ft_80082578 (airborne, a floor pushes out only).
static bool on_floor_stop(World *w, Entity *e) { return melee_env_ground(w, e, MELEE_GROUND_STOP, 5); }
static bool on_floor_runoff(World *w, Entity *e) { return melee_env_ground(w, e, MELEE_GROUND_RUN_OFF, 5); }
static bool landed(World *w, Entity *e) { return melee_env_air(w, e, 0, true); }
static void air_stay(World *w, Entity *e) { melee_env_air(w, e, MELEE_AIR_STAY_AIRBORNE, true); }

// Collide_LeftWallMask / RightWallMask of the last move (the core's wall contacts)
static bool wall_ahead(const Entity *e)
{
    u32 m = e->coll.mask_stat;
    return (e->posture.facing == 1 && (m & SM_COLL_LWALL)) || (e->posture.facing == -1 && (m & SM_COLL_RWALL));
}

// ref: ftCaptain throw_flags_b1: the effect flag the scripts raise, read and cleared
static bool take_effect_flag(Entity *e)
{
    bool was = (H(e)->throw_flags & (1 << 1)) != 0;
    H(e)->throw_flags &= ~(1 << 1);
    return was;
}

static bool is_ganon(const World *w, const Entity *e) { return melee_char(w, e)->base.kind == MELEE_FT_GANON; }
// Kirby with Captain's or Ganondorf's hat (ref: ftKirby/ftkirbyspecialcaptain.c) runs this punch under his own motion ids and
// attribute block (ftKb_DatAttrs.specialn_ca_* from +0x1F8: the same five floats in the order min, max, angle, speed, slow; the
// Ganondorf hat reads them as well)
static bool kbh(const World *w, const Entity *e) { return melee_char(w, e)->base.kind == MELEE_FT_KIRBY; }
static const u8 *ca_attr(const World *w, const Entity *e) { return melee_special_attr(w, e) + (kbh(w, e) ? 0x1F8 : 0); }
// the punch's state: Falcon's / Ganondorf's own, or Kirby's CaSpecialN (433, 434) / GnSpecialN (528, 529)
static s32 punch_ms(const World *w, const Entity *e, bool air)
{
    if (!kbh(w, e)) return air ? CA_MS_SPECIALAIRN : CA_MS_SPECIALN;
    if (melee_kb_cvars(e)->hat == MELEE_FT_CAPTAIN) return air ? 434 : 433;
    return air ? 529 : 528;
}

// efSync_Spawn(id, gobj, joint, joint2 / arg): Ganondorf's ids are Falcon's plus 0x7C (1167 -> 1291). The joints are
// the game's literal fp->parts[] indices (bone numbers, not parts: Falcon's 34 is a joint with no part).
static void ca_spawn(World *w, Entity *e, u32 id, u32 kind, s32 j1, s32 j2, f32 f1, u32 flags)
{
    if (!melee_gfx_live(w)) return;
    melee_gfx_joints(w, e, is_ganon(w, e) ? id + 0x7Cu : id, kind, j1, j2, v3(0.0F, 0.0F, 0.0F), f1, 0.0F, flags);
}

// ftCa_SpecialN's doPhys: the script's flag spawns the punch's trail the first time (x2219_b0 on) and ends it the
// second (ftCommon_8007DB24); the fist's joint is Falcon's 57, Ganondorf's 78
static void punch_flame(World *w, Entity *e)
{
    if (!take_effect_flag(e)) return;
    if (!(H(e)->throw_flags & CA_FX_B0)) {
        if (kbh(w, e))   // ftKb_CaSpecialN_Phys: efSync_Spawn(1195 | 1203, parts[0], parts[44])
            melee_gfx_joints(w, e, melee_kb_cvars(e)->hat == MELEE_FT_CAPTAIN ? 1195 : 1203, MEK_ATTACH, 0, 44,
                             v3(0.0F, 0.0F, 0.0F), 0.0F, 0.0F, MEF_DESTROY_ON_CHANGE);
        else ca_spawn(w, e, 1167, MEK_ATTACH, 0, is_ganon(w, e) ? 78 : 57, 0.0F, MEF_DESTROY_ON_CHANGE);
        H(e)->throw_flags |= CA_FX_B0;
    } else {
        H(e)->throw_flags &= ~CA_FX_B0;
        melee_gfx_kill(w, e);
    }
}

static void ca_on_motion(World *w, Entity *e, u32 mflags)
{
    (void)w;
    if (!(mflags & MF_KEEP_GFX_)) H(e)->throw_flags &= ~CA_FX_B0;
}

// --- Falcon Punch (ref: ftcaptainspecialn.c) ----------------------------------------------------------

static void specialn_enter(World *w, Entity *e)
{
    CMD_VAR(e, 1) = 0;
    CMD_VAR(e, 0) = 0;
    H(e)->throw_flags = 0;
    change(w, e, punch_ms(w, e, false), MF_NONE);
    melee_anim_step(w, e);
}

static void specialairn_enter(World *w, Entity *e)
{
    CMD_VAR(e, 1) = 0;
    CMD_VAR(e, 0) = 0;
    H(e)->throw_flags = 0;
    change(w, e, punch_ms(w, e, true), MF_NONE);
    melee_anim_step(w, e);
}

static void specialn_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) melee_wait_enter(w, e, 0.0F);
}

static void specialairn_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) melee_fall_enter(w, e);
}

// ref: ftCaptain_SpecialN_GetAngleVel: the stick's height past a dead range aims the punch
static f32 punch_angle(World *w, Entity *e)
{
    f32 sy = LSY(e) < 0.0F ? -LSY(e) : LSY(e);   // stickGetDir(y, 0)
    f32 max = DA(w, e, specialn_stick_range_y_pos);
    if (sy > max) sy = max;
    f32 min = DA(w, e, specialn_stick_range_y_neg);
    sy -= min;
    if (sy < 0.0F) sy = 0.0F;
    if (LSY(e) < 0.0F) sy = -sy;
    return 0.017453292F * (sy * DA(w, e, specialn_angle_diff) / (max - min));   // MTXDegToRad(1)
}

// ref: ftCa_SpecialAirN_IASA: the script's cmd_vars[0] launches the punch along the aim
static void specialairn_interrupt(World *w, Entity *e)
{
    if (CMD_VAR(e, 0) == 0) return;
    CMD_VAR(e, 0) = 0;
    f32 a = punch_angle(w, e), v = DA(w, e, specialn_vel_x);
    SELF(e).y = v * melee_sinf(a);
    SELF(e).x = v * (FACING(e) * melee_cosf(a));
}

static void specialn_phys(World *w, Entity *e)
{
    punch_flame(w, e);
    phys_root_or_friction(w, e);
}

// ref: ftCa_SpecialAirN_Phys: cmd_vars[1] 0 hitstun-like fall, 1 the punch slows, 2 normal air
static void specialairn_phys(World *w, Entity *e)
{
    punch_flame(w, e);
    switch (CMD_VAR(e, 1)) {
    case 0: melee_phys_air_hitstun(w, e); break;
    case 1:
        SELF(e).y *= DA(w, e, specialn_vel_mul);
        SELF(e).x *= DA(w, e, specialn_vel_mul);
        break;
    case 2: melee_phys_air(w, e); break;
    default: break;
    }
}

static void specialn_coll(World *w, Entity *e)
{
    if (on_floor_stop(w, e)) return;
    melee_ground_to_air(w, e, punch_ms(w, e, true), MF_N_TRANSITION);
    clamp_air_drift(w, e);
}

static void specialairn_coll(World *w, Entity *e)
{
    if (landed(w, e)) melee_air_to_ground(w, e, punch_ms(w, e, false), MF_N_TRANSITION);
}

// --- Raptor Boost (ref: ftcaptainspecials.c) ----------------------------------------------------------

static void specials_start_common(World *w, Entity *e, s32 msid)
{
    change(w, e, msid, MF_NONE);
    H(e)->cb_take_dmg = MCB_CA_TAKE_DMG;   // setCallbacks
    melee_anim_step(w, e);
    // the start's flame on the head (Ganondorf's: the left hand's second finger joint); it outlives the motion
    ca_spawn(w, e, 1169, MEK_ATTACH, is_ganon(w, e) ? 25 : 34, -1, 0.0F, 0);
    H(e)->cb_hurt_detect = MCB_CA_SPECIALS_DETECT;   // hurtbox_detect_cb
    SELF(e) = v3(0.0F, 0.0F, 0.0F);
}

// ref: ftCa_SpecialS_Enter (resetCmdVarsGround lands the fighter: ftCommon_8007D7FC)
static void specials_enter(World *w, Entity *e)
{
    for (int i = 0; i < 4; i++) CMD_VAR(e, i) = 0;
    melee_land_from_air(w, e);
    specials_start_common(w, e, CA_MS_SPECIALSSTART);
    GRV(e) = 0.0F;
}

static void specialairs_enter(World *w, Entity *e)
{
    for (int i = 0; i < 4; i++) CMD_VAR(e, i) = 0;
    specials_start_common(w, e, CA_MS_SPECIALAIRSSTART);
    MV_F(e, MV_S_GRAV) = 0.0F;
    melee_to_air_all_jumps(w, e);
}

// ref: ftcaptainspecials.c onDetectGround / onDetectAir: the lunge
static void specials_hit_ground(World *w, Entity *e)
{
    melee_land_from_air(w, e);
    change(w, e, CA_MS_SPECIALS, MF_S_TRANSITION);
    H(e)->cb_take_dmg = MCB_CA_TAKE_DMG;
    // ftCa_SpecialS_Anim's first frame: the dash's flame on TransN, turned to the facing
    ca_spawn(w, e, 1170, MEK_ATTACH_PARAM, 1, -1, FACING(e), 0);
    SELF(e).y = SELF(e).z = 0.0F;
    GRV(e) *= DA(w, e, specials_gr_vel_x);
}

static void specials_hit_air(World *w, Entity *e)
{
    change(w, e, CA_MS_SPECIALAIRS, MF_S_TRANSITION);
    H(e)->cb_take_dmg = MCB_CA_TAKE_DMG;
    ca_spawn(w, e, 1171, MEK_ATTACH_PARAM, 1, -1, FACING(e), 0);   // ftCa_SpecialAirS_Anim
    SELF(e).z = 0.0F;
}

// ref: ftCa_SpecialS_OnDetect (a fighter touched by the start's inert hitbox, once the script
// says it counts; items are not simulated)
static void specials_on_detect(World *w, Entity *e, Entity *other)
{
    if (CMD_VAR(e, 0) == 0 || !other || other->kind != SM_KIND_FIGHTER) return;
    if (e->sm.id == CA_MS_SPECIALSSTART) specials_hit_ground(w, e);
    else if (e->sm.id == CA_MS_SPECIALAIRSSTART) specials_hit_air(w, e);
}

static void specials_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) melee_wait_enter(w, e, 0.0F);
}

// the helpless fall with this landing lag, or a plain fall without one
static void specials_fall(World *w, Entity *e, f32 lag)
{
    melee_to_air_all_jumps(w, e);   // ftCommon_8007D60C
    if (lag == 0.0F) melee_fall_enter(w, e);
    else melee_fallspecial_enter(w, e, 1, 1, false, 1.0F, lag);
}

static void specialairsstart_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) specials_fall(w, e, DA(w, e, specials_miss_landing_lag));
}

static void specialairs_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) specials_fall(w, e, DA(w, e, specials_hit_landing_lag));
}

static void specialairsstart_phys(World *w, Entity *e)
{
    phys_root_air(e);
    if (CMD_VAR(e, 1) == 1) {
        f32 *g = &MV_F(e, MV_S_GRAV);
        *g -= DA(w, e, specials_grav);
        if (*g < -DA(w, e, specials_terminal_vel)) *g = -DA(w, e, specials_terminal_vel);
        SELF(e).y = *g;
    }
}

static void specialairs_phys(World *w, Entity *e)
{
    phys_root_air(e);
    f32 *g = &MV_F(e, MV_S_GRAV);
    *g -= DA(w, e, specials_grav);
    if (*g < -DA(w, e, specials_terminal_vel)) *g = -DA(w, e, specials_terminal_vel);
    SELF(e).y = *g;
}

// ref: ftCa_SpecialSStart_Coll: stop at edges until the script's cmd_vars[2], then run off into
// the helpless fall; a wall ahead ends the start
static void specialsstart_coll(World *w, Entity *e)
{
    if (CMD_VAR(e, 2) == 0) {
        if (!on_floor_stop(w, e)) melee_fall_enter(w, e);   // ft_80084104
        return;
    }
    if (!on_floor_runoff(w, e)) {
        melee_gfx_kill(w, e);   // efLib_DestroyAll
        melee_to_air_all_jumps(w, e);
        f32 lag = DA(w, e, specials_miss_landing_lag);
        if (lag == 0.0F) {
            melee_fall_enter(w, e);
            return;
        }
        clamp_air_drift(w, e);
        melee_fallspecial_enter(w, e, 1, 1, false, 1.0F, lag);
        return;
    }
    if (CMD_VAR(e, 0) == 1 && wall_ahead(e)) {
        melee_gfx_kill(w, e);
        melee_wait_enter(w, e, 0.0F);
    }
}

static void specials_coll(World *w, Entity *e)
{
    if (on_floor_runoff(w, e)) return;
    melee_gfx_kill(w, e);
    melee_to_air_all_jumps(w, e);
    f32 lag = DA(w, e, specials_hit_landing_lag);
    if (lag == 0.0F) {
        melee_fall_enter(w, e);
        return;
    }
    clamp_air_drift(w, e);
    melee_fallspecial_enter(w, e, 1, 1, false, 1.0F, lag);
}

static void specialairsstart_coll(World *w, Entity *e)
{
    if (!landed(w, e)) return;
    melee_gfx_kill(w, e);
    melee_landingfallspecial_enter(w, e, false, DA(w, e, specials_miss_landing_lag));
}

static void specialairs_coll(World *w, Entity *e)
{
    if (!landed(w, e)) return;
    GRV(e) = SELF(e).x;
    melee_gfx_kill(w, e);
    melee_landingfallspecial_enter(w, e, false, DA(w, e, specials_hit_landing_lag));
}

// --- Falcon Dive (ref: ftcaptainspecialhi.c, ftCo_CaptureCaptain.c) -----------------------------------

// ref: ftCa_SpecialLw_800E49FC (x21EC): all jumps used, the dive's vars
static void specialhi_init(World *w, Entity *e)
{
    e->fighter.jumps_used = ATTR(w, e, max_jumps);
    MV_I(e, MV_HI_X0) = (s32)DA(w, e, specialhi_air_var);
    CMD_VAR(e, 0) = 0;
    CMD_VAR(e, 1) = (u32)(s32)DA(w, e, specialhi_unk2);
    MV_F(e, MV_HI_VX) = 0.0F;
    MV_F(e, MV_HI_VY) = 0.0F;
    MV_I(e, MV_HI_B0) = 0;
    MV_I(e, MV_HI_B1) = 0;
}

// ref: ftCa_SpecialHi_Enter / ftCa_SpecialAirHi_Enter: the catch box searches (catch mask 2)
static void specialhi_start(World *w, Entity *e, s32 msid)
{
    MeleeHit *h = H(e);
    h->cb_x21ec = MCB_CA_SPECIALHI_INIT;
    change(w, e, msid, MF_NONE);
    // ftCommon_8007E2D0(fp, 2, ftCa_SpecialLw_800E5128, NULL, ftCo_8009CA0C)
    h->grab_enabled = 1;
    h->catch_mask = 2;
    h->cb_grab = MCB_CA_CATCH;
    h->cb_grabbed = MCB_CA_CAPTURED;
    melee_anim_step(w, e);
}

static void specialhi_enter(World *w, Entity *e) { specialhi_start(w, e, CA_MS_SPECIALHI); }
static void specialairhi_enter(World *w, Entity *e) { specialhi_start(w, e, CA_MS_SPECIALAIRHI); }

static void specialhi_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e))
        melee_fallspecial_enter(w, e, 1, 1, false, DA(w, e, specialhi_freefall_air_spd_mul), DA(w, e, specialhi_landing_lag));
}

// ref: ftCa_SpecialHi_IASA: when the script says so, the dive can land and turns to the stick
static void specialhi_interrupt(World *w, Entity *e)
{
    if (CMD_VAR(e, 0) == 0) return;
    CMD_VAR(e, 0) = 0;
    MV_I(e, MV_HI_B1) = 1;
    if (sm_absf(LSX(e)) > DA(w, e, specialhi_input_var)) {
        melee_update_facing(e);
        e->pose.bone[0].r[1] = (f32)(MELEE_PI_2 * (f64)e->posture.facing);
    }
}

// ref: ftCa_SpecialHi_Phys: the dive's own speed (mv vel) drifts with the stick, and TransN's
// motion is added on top
static void specialhi_phys(World *w, Entity *e)
{
    SELF(e).x = MV_F(e, MV_HI_VX);
    SELF(e).y = MV_F(e, MV_HI_VY);
    SELF(e).z = 0.0F;
    // ftCommon_CalcSelfAccel_DeaccelQuick
    f32 vel = SELF(e).x, maxv = DA(w, e, specialhi_horz_vel) * ATTR(w, e, air_drift_max);
    if (sm_absf(vel) > maxv) {
        f32 a = CD(w, aerial_friction_oob);
        if (sm_absf(a) >= sm_absf(vel)) a = -vel;
        else if (vel > 0.0F) a = -CD(w, aerial_friction_oob);
        SACC(e).x = a;
    } else {
        f32 a = ATTR(w, e, aerial_friction);
        if (sm_absf(a) >= sm_absf(vel)) a = -vel;
        else if (vel > 0.0F) a = -ATTR(w, e, aerial_friction);
        SACC(e).x = a;
        // ftCommon_CalcSelfAccel_DriftSimple_NoFriction -> ftCommon_CalcSelfAccel_AccelToVel
        f32 accel = 0.0F, target = 0.0F;
        if (sm_absf(LSX(e)) >= CD(w, x258)) {
            accel = LSX(e) * (ATTR(w, e, air_drift_stick_mul) * DA(w, e, specialhi_air_friction_mul));
            target = LSX(e) * (ATTR(w, e, air_drift_max) * DA(w, e, specialhi_horz_vel));
        }
        if (target == 0.0F) {
            accel = -SELF(e).x;
        } else if (!(SELF(e).x * accel < 0.0F)) {
            if (accel > 0.0F) {
                if (SELF(e).x + accel > target) accel = target - SELF(e).x;
            } else if (SELF(e).x + accel < target) {
                accel = target - SELF(e).x;
            }
        }
        SACC(e).x = accel;
    }
    MV_F(e, MV_HI_VX) = SACC(e).x + SELF(e).x;
    MV_F(e, MV_HI_VY) = SACC(e).y + SELF(e).y;
    phys_root_air(e);
    SACC(e).x = SACC(e).y = 0.0F;
    SELF(e).x = SELF(e).x + MV_F(e, MV_HI_VX);
    SELF(e).y = SELF(e).y + MV_F(e, MV_HI_VY);
}

// ref: ftcaptainspecialhi.c doAirColl: land (into LandingFallSpecial once the script let it) or
// keep airborne; once it let the dive end (x2_b1), catch a ledge on either side (the game enters
// CliffCatch twice: ftCliffCommon_80081298 already does, then ftCliffCommon_80081370 again)
static void specialhi_coll(World *w, Entity *e)
{
    if (e->situation == SM_AIR) {
        u32 flags = X(e)->ledge_cooldown ? 0 : MELEE_AIR_LEDGE_BOTH;   // ft_CheckGroundAndLedge(gobj, 0)
        if (melee_env_air(w, e, flags, true)) {
            if (MV_I(e, MV_HI_B1)) melee_landingfallspecial_enter(w, e, false, DA(w, e, specialhi_landing_lag));
            else air_stay(w, e);   // ft_80083B68
        } else if (MV_I(e, MV_HI_B1) && melee_cliff_catch(w, e)) {
            melee_cliff_catch_enter(w, e);
        }
    } else if (!on_floor_runoff(w, e)) {
        melee_to_air(e);
    }
}

// ref: ftCa_SpecialLw_800E5128 (grab_cb): the catch. A grounded catch pins Falcon to the caught
// fighter (x221B_b7), an airborne one the caught fighter to him (in CaptureCaptain).
static void specialhi_catch(World *w, Entity *e, Entity *vic)
{
    MeleeHit *h = H(e);
    change(w, e, CA_MS_SPECIALHICATCH, MF_KEEP_GFX_);
    h->no_cape_turn = 1;            // x2222_b2
    h->capture_mask = 511;          // ftCommon_8007E2F4
    melee_stop_velocities(e);       // ftCommon_8007E2FC
    if (vic->situation == SM_AIR) {
        h->x221B_b7 = 0;
    } else {
        melee_pin_xrotn(w, e);      // ftCo_800DB368(vic_fp, fp): our XRotN on its TransN2
        h->x221B_b7 = 1;
        h->cb_accessory4 = MCB_CA_FOLLOW_VICTIM;
    }
}

// ref: ftCo_CaptureCaptain.c:ftCo_8009CA0C (grabbed_cb on the caught fighter)
static void capturecaptain_enter(World *w, Entity *e, Entity *holder)
{
    MeleeHit *h = H(e);
    // ftCo_ReleaseItemAndVictim: no items, no fighter of ours held in these scenarios
    h->victim = h->hitlag_partner = entity_index(w, holder);
    h->holding = 0;
    e->posture.facing = -holder->posture.facing;
    if (e->situation == SM_AIR) {
        melee_pin_xrotn(w, e);      // ftCo_800DB368(holder, fp)
        h->x221B_b7 = 0;
    } else {
        h->x221B_b7 = 1;
    }
    melee_change_motion_src(w, e, MS_CAPTURECAPTAIN, MF_NONE, 0.0F, 1.0F, 0.0F, holder);
    // accessory1_cb = ftCo_800DB464: the same body as ftCo_800DE508, the common callback (a caught fighter of
    // another kind has no captain callbacks of its own)
    if (!h->x221B_b7) h->cb_accessory1 = MCB_THROWN_ACC;
    h->capture_mask = 0x1FF;
    melee_anim_step(w, e);
    melee_stop_velocities(e);
}

static void capturecaptain_coll(World *w, Entity *e)
{
    if (!H(e)->xrotn_cns) air_stay(w, e);
}

static void specialhicatch_anim(World *w, Entity *e)
{
    if (melee_anim_remaining(e)) return;
    // doCatchAnim: the throw, and the caught fighter's release and launch
    MeleeHit *h = H(e);
    Entity *vic = h->victim >= 0 ? &w->entities[h->victim] : NULL;
    CMD_VAR(e, 0) = 0;
    MV_I(e, MV_HI_B0) = 0;
    MV_F(e, MV_HI_VX) = MV_F(e, MV_HI_VY) = 0.0F;
    change(w, e, CA_MS_SPECIALHITHROW, (1u << 19) | MF_KEEP_GFX_);
    h->capture_mask = 0;
    if (vic) {
        melee_throw_release(w, e, vic, true);           // ftCo_800DE2A8
        melee_thrown_launch_plain(w, vic, e, false);    // ftCo_800DE7C0(vic, NULL, false)
    }
}

static void specialhicatch_coll(World *w, Entity *e)
{
    if (!H(e)->x221B_b7) air_stay(w, e);
}

static void specialhithrow_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) melee_fall_enter(w, e);
    melee_to_air_all_jumps(w, e);   // ftCommon_8007D60C, every frame
    if (CMD_VAR(e, 0) != 0) {
        CMD_VAR(e, 0) = 0;
        MV_I(e, MV_HI_B0) = 1;
    }
}

// ref: ftCa_SpecialHiThrow0_Phys: after the script's cmd_vars[0], the dive's drift with the catch's
// gravity on its own vertical speed
static void specialhithrow_phys(World *w, Entity *e)
{
    if (MV_I(e, MV_HI_B0)) {
        specialhi_phys(w, e);
        f32 vy = SELF(e).y - MV_F(e, MV_HI_VY);
        melee_fall_step(e, DA(w, e, specialhi_catch_grav), ATTR(w, e, terminal_velocity));
        MV_F(e, MV_HI_VY) = SELF(e).y - vy;
    } else {
        phys_root_air(e);
    }
}

static void specialhithrow_coll(World *w, Entity *e)
{
    if (landed(w, e)) melee_landingfallspecial_enter(w, e, false, DA(w, e, specialhi_landing_lag));
}

// --- Falcon Kick (ref: ftcaptainspeciallw.c) ------------------------------------------------------------

static void speciallw_enter(World *w, Entity *e)
{
    CMD_VAR(e, 2) = CMD_VAR(e, 1) = CMD_VAR(e, 0) = 0;
    H(e)->throw_flags = 0;
    MV_I(e, MV_LW_X0) = 0;
    MV_F(e, MV_LW_FRICTION) = 1.0F;
    change(w, e, CA_MS_SPECIALLW, MF_NONE);
    melee_anim_step(w, e);
    H(e)->cb_deal_dmg = MCB_CA_SPECIALLW_HIT;
}

static void specialairlw_enter(World *w, Entity *e)
{
    CMD_VAR(e, 2) = CMD_VAR(e, 1) = CMD_VAR(e, 0) = 0;
    H(e)->throw_flags = 0;
    change(w, e, CA_MS_SPECIALAIRLW, MF_NONE);
    melee_anim_step(w, e);
}

// ref: ftCa_SpecialHi_800E400C (deal_dmg_cb): each hit slows the kick, up to speciallw_unk2 hits
static void speciallw_on_hit(World *w, Entity *e)
{
    if (MV_I(e, MV_LW_X0) <= (s32)DA(w, e, speciallw_unk2)) {
        MV_I(e, MV_LW_X0) += 1;
        MV_F(e, MV_LW_FRICTION) *= DA(w, e, speciallw_on_hit_spd_modifier);
    }
}

static void reset_cmd_throw(Entity *e)
{
    CMD_VAR(e, 2) = CMD_VAR(e, 1) = CMD_VAR(e, 0) = 0;
    H(e)->throw_flags = 0;
}

static void speciallw_anim(World *w, Entity *e)
{
    if (melee_anim_remaining(e)) return;
    reset_cmd_throw(e);
    if (e->situation == SM_GROUND) {
        melee_land_from_air(w, e);
        melee_change_motion(w, e, CA_MS_SPECIALLWEND, MF_NONE, 0.0F, DA(w, e, speciallw_ground_lag_mul), 0.0F);
    } else {
        melee_to_air(e);
        change(w, e, CA_MS_SPECIALLWENDAIR, MF_NONE);
    }
}

static void speciallwend_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) wait_or_fall(w, e);
}

static void specialairlw_anim(World *w, Entity *e)
{
    if (melee_anim_remaining(e)) return;
    reset_cmd_throw(e);
    melee_to_air(e);
    change(w, e, CA_MS_SPECIALAIRLWENDAIR, MF_NONE);
}

static void specialairlwend_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) melee_wait_enter(w, e, 0.0F);
}

static void fall_at_end(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) melee_fall_enter(w, e);
}

static void kick_friction(World *w, Entity *e)
{
    (void)w;
    f32 f = MV_F(e, MV_LW_FRICTION);
    SELF(e).x *= f;
    SELF(e).y *= f;
}

// ref: ftCa_SpecialHi_800E3EAC (the kick's phys tail): the script's flag spawns the foot's flame the first time
// (motion 0x165: the right foot, straight; 0x167: the left, turned by speciallw_flame_particle_angle) and ends it
// the second
static void kick_flame(World *w, Entity *e)
{
    if (!take_effect_flag(e)) return;
    if (H(e)->throw_flags & CA_FX_B0) {
        H(e)->throw_flags &= ~CA_FX_B0;
        melee_gfx_kill(w, e);
        return;
    }
    bool air = e->sm.id == CA_MS_SPECIALAIRLW;
    f32 angle = air ? 0.017453292F * DA(w, e, speciallw_flame_particle_angle) : 0.0F;
    s32 j = melee_part_joint(w, e, air ? FTPART_LFOOTJA : FTPART_RFOOTJA);
    ca_spawn(w, e, 1168, MEK_ATTACH_PARAM, j, -1, angle, MEF_DESTROY_ON_CHANGE);
    H(e)->throw_flags |= CA_FX_B0;
}

static void speciallw_phys(World *w, Entity *e)
{
    if (e->situation == SM_GROUND) {
        tilt_to_floor(e);
        phys_root_ground(w, e);
    } else {
        e->pose.bone[0].r[2] = 0.0F;
        phys_root_air(e);
    }
    kick_friction(w, e);
    kick_flame(w, e);
}

static void speciallwend_phys(World *w, Entity *e)
{
    if (e->situation == SM_GROUND) {
        tilt_to_floor(e);
        if (CMD_VAR(e, 2) != 0) {
            melee_gr_deaccel(e, DA(w, e, speciallw_ground_traction) * ATTR(w, e, ground_friction));
            melee_self_from_ground(w, e);
        } else {
            melee_phys_ground_friction(w, e);
        }
    } else {
        e->pose.bone[0].r[2] = 0.0F;
        melee_phys_air_hitstun(w, e);
    }
    kick_friction(w, e);
}

static void speciallwendair_phys(World *w, Entity *e)
{
    if (e->situation == SM_GROUND) {
        tilt_to_floor(e);
        phys_root_ground(w, e);
        return;
    }
    e->pose.bone[0].r[2] = 0.0F;
    if (CMD_VAR(e, 0) != 0) melee_phys_air_hitstun(w, e);
    else phys_root_air(e);
}

static void specialairlw_phys(World *w, Entity *e)
{
    (void)w;
    phys_root_air(e);
    kick_flame(w, e);
}

static void specialairlwend_phys(World *w, Entity *e)
{
    if (CMD_VAR(e, 2) != 0) {
        melee_gr_deaccel(e, DA(w, e, speciallw_air_landing_traction) * ATTR(w, e, ground_friction));
        melee_self_from_ground(w, e);
    } else {
        melee_phys_ground_friction(w, e);
    }
}

static void phys_hitstun_air(World *w, Entity *e) { melee_phys_air_hitstun(w, e); }
static void phys_root_air_cb(World *w, Entity *e) { (void)w; phys_root_air(e); }

// ref: ftCa_SpecialLw_Coll: the kick goes on across ground and air; into a wall it bounces off
// (SpecialHiThrow1)
static void speciallw_coll(World *w, Entity *e)
{
    if (e->situation == SM_GROUND) {
        if (!on_floor_runoff(w, e)) melee_to_air(e);
    } else if (landed(w, e)) {
        melee_land_from_air(w, e);
    }
    if (CMD_VAR(e, 0) != 0 && wall_ahead(e)) {
        reset_cmd_throw(e);
        melee_to_air(e);
        change(w, e, CA_MS_SPECIALHITHROW1, MF_NONE);
    }
}

static void speciallwend_coll(World *w, Entity *e)
{
    if (e->situation == SM_GROUND) {
        bool on = CMD_VAR(e, 1) != 0 ? on_floor_stop(w, e) : on_floor_runoff(w, e);
        if (!on) melee_to_air(e);
    } else if (landed(w, e)) {
        melee_land_from_air(w, e);
    }
}

// ref: ftcaptainspeciallw.c doColl: the landing, at speciallw_landing_lag_mul
static void specialairlw_coll(World *w, Entity *e)
{
    if (!landed(w, e)) return;
    reset_cmd_throw(e);
    melee_land_from_air(w, e);
    melee_change_motion(w, e, CA_MS_SPECIALAIRLWEND, MF_NONE, 0.0F, DA(w, e, speciallw_landing_lag_mul), 0.0F);
}

static void specialairlwend_coll(World *w, Entity *e)
{
    if (!on_floor_stop(w, e)) melee_fall_enter(w, e);   // ft_80084104
}

// ref: ftCo_AirCatchHit_Coll: landing into Wait or Landing
static void specialhithrow1_coll(World *w, Entity *e)
{
    if (landed(w, e)) melee_land_cb(w, e);
}

// --- callbacks -----------------------------------------------------------------------------------------

static void callback(World *w, Entity *e, u32 id, Entity *other)
{
    switch (id) {
    case MCB_CA_SPECIALS_DETECT: specials_on_detect(w, e, other); break;
    case MCB_CA_SPECIALHI_INIT: specialhi_init(w, e); break;
    case MCB_CA_CATCH: specialhi_catch(w, e, other); break;
    case MCB_CA_CAPTURED: capturecaptain_enter(w, other, e); break;
    case MCB_CA_FOLLOW_VICTIM: {
        // ftCa_SpecialLw_800E550C: Falcon stands where the caught fighter is
        MeleeHit *h = H(e);
        if (h->victim >= 0) e->posture.pos = w->entities[h->victim].posture.pos;
        break;
    }
    case MCB_CA_SPECIALLW_HIT: speciallw_on_hit(w, e); break;
    case MCB_CA_TAKE_DMG: melee_gfx_kill(w, e); break;   // efLib_DestroyAll: a hit takes Raptor Boost's flames off
    default: break;
    }
}

// --- the table -----------------------------------------------------------------------------------------

#define ST(ms, name, sm, mv, a, i, p, c) [(ms) - MS_COUNT] = { { name, ms, -1, a, i, p, c }, CA_SM_BASE + (sm), mv }
static const MeleeStateDef kStates[CA_MS_COUNT - MS_COUNT] = {
    ST(CA_MS_SPECIALN, "SpecialN", 6, MOVE_SPECIALN, specialn_anim, NULL, specialn_phys, specialn_coll),
    ST(CA_MS_SPECIALAIRN, "SpecialAirN", 7, MOVE_SPECIALN, specialairn_anim, specialairn_interrupt, specialairn_phys,
       specialairn_coll),
    ST(CA_MS_SPECIALSSTART, "SpecialSStart", 8, MOVE_SPECIALS, specials_anim, NULL, phys_root_or_friction,
       specialsstart_coll),
    ST(CA_MS_SPECIALS, "SpecialS", 9, MOVE_SPECIALS, specials_anim, NULL, phys_root_or_friction, specials_coll),
    ST(CA_MS_SPECIALAIRSSTART, "SpecialAirSStart", 10, MOVE_SPECIALS, specialairsstart_anim, NULL, specialairsstart_phys,
       specialairsstart_coll),
    ST(CA_MS_SPECIALAIRS, "SpecialAirS", 11, MOVE_SPECIALS, specialairs_anim, NULL, specialairs_phys, specialairs_coll),
    ST(CA_MS_SPECIALHI, "SpecialHi", 12, MOVE_SPECIALHI, specialhi_anim, specialhi_interrupt, specialhi_phys,
       specialhi_coll),
    ST(CA_MS_SPECIALAIRHI, "SpecialAirHi", 13, MOVE_SPECIALHI, specialhi_anim, specialhi_interrupt, specialhi_phys,
       specialhi_coll),
    ST(CA_MS_SPECIALHICATCH, "SpecialHiCatch", 14, MOVE_SPECIALHI, specialhicatch_anim, NULL, NULL, specialhicatch_coll),
    ST(CA_MS_SPECIALHITHROW, "SpecialHiThrow", 15, MOVE_SPECIALHI, specialhithrow_anim, NULL, specialhithrow_phys,
       specialhithrow_coll),
    ST(CA_MS_SPECIALLW, "SpecialLw", 16, MOVE_SPECIALLW, speciallw_anim, NULL, speciallw_phys, speciallw_coll),
    ST(CA_MS_SPECIALLWEND, "SpecialLwEnd", 17, MOVE_SPECIALLW, speciallwend_anim, NULL, speciallwend_phys, speciallwend_coll),
    ST(CA_MS_SPECIALAIRLW, "SpecialAirLw", 18, MOVE_SPECIALLW, specialairlw_anim, NULL, specialairlw_phys, specialairlw_coll),
    ST(CA_MS_SPECIALAIRLWEND, "SpecialAirLwEnd", 19, MOVE_SPECIALLW, specialairlwend_anim, NULL, specialairlwend_phys,
       specialairlwend_coll),
    ST(CA_MS_SPECIALAIRLWENDAIR, "SpecialAirLwEndAir", 21, MOVE_SPECIALLW, fall_at_end, NULL, phys_hitstun_air,
       specialairlw_coll),
    ST(CA_MS_SPECIALLWENDAIR, "SpecialLwEndAir", 20, MOVE_SPECIALLW, speciallwend_anim, NULL, speciallwendair_phys,
       speciallwend_coll),
    ST(CA_MS_SPECIALHITHROW1, "SpecialHiThrow1", 22, MOVE_SPECIALLW, fall_at_end, NULL, phys_root_air_cb,
       specialhithrow1_coll),
};
#undef ST

// Kirby's Captain and Ganondorf copies (ftKb_CaSpecialN_*: the punch's code above)
#define KB_CA_ST(id, sm, name, move, a, i, p, c) { { name, id, -1, a, i, p, c }, sm, move }
const MeleeStateDef kMeleeKbCaptainStates[4] = {
    KB_CA_ST(433, 368, "CaSpecialN", 24, specialn_anim, NULL, specialn_phys, specialn_coll),
    KB_CA_ST(434, 369, "CaSpecialAirN", 24, specialairn_anim, specialairn_interrupt, specialairn_phys, specialairn_coll),
    KB_CA_ST(528, 463, "GnSpecialN", 45, specialn_anim, NULL, specialn_phys, specialn_coll),
    KB_CA_ST(529, 464, "GnSpecialAirN", 45, specialairn_anim, specialairn_interrupt, specialairn_phys, specialairn_coll),
};
#undef KB_CA_ST
void melee_kb_captain_enter(World *w, Entity *e) { specialn_enter(w, e); }
void melee_kb_captain_enter_air(World *w, Entity *e) { specialairn_enter(w, e); }

const MeleeStateDef *melee_capturecaptain_state_def(s32 msid)
{
    static const MeleeStateDef k = { { "CaptureCaptain", MS_CAPTURECAPTAIN, -1, NULL, NULL, NULL, capturecaptain_coll },
                                     SM_CAPTURECAPTAIN, MOVE_DEFAULT };
    return msid == MS_CAPTURECAPTAIN ? &k : NULL;
}

// Fighter.u.ca (during_specials_start, during_specials) only track the effects: nothing to set up.
const MeleeSpecials kMeleeSpecialsCaptain = {
    .special_n = specialn_enter,
    .special_s = specials_enter,
    .special_hi = specialhi_enter,
    .special_lw = speciallw_enter,
    .special_air_n = specialairn_enter,
    .special_air_s = specialairs_enter,
    .special_air_hi = specialairhi_enter,
    .special_air_lw = specialairlw_enter,
    .states = kStates,
    .nstates = CA_MS_COUNT - MS_COUNT,
    .callback = callback,
    .on_motion = ca_on_motion,
};

// ref: ftGanon/ftganon.c: the same table and code (ftCa_Init_OnLoadForGanon)
const MeleeSpecials kMeleeSpecialsGanon = {
    .special_n = specialn_enter,
    .special_s = specials_enter,
    .special_hi = specialhi_enter,
    .special_lw = speciallw_enter,
    .special_air_n = specialairn_enter,
    .special_air_s = specialairs_enter,
    .special_air_hi = specialairhi_enter,
    .special_air_lw = specialairlw_enter,
    .states = kStates,
    .nstates = CA_MS_COUNT - MS_COUNT,
    .callback = callback,    .on_motion = ca_on_motion,
};
