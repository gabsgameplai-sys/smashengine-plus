// melee_fallspecial.c — the helpless fall after an up special (ref: melee src/melee/ft/kinds/
// ftCommon/ftCo_FallSpecial.c): FallSpecial with its drift limit and the landing lag the special
// sets, then LandingFallSpecial (melee_states.c).
#include "melee_env.h"
#include "melee_specials.h"

#define IN(e) (&melee_ext(e)->in)
#define LSX(e) (IN(e)->lstick[0][0])
#define SELF(e) ((e)->kin.ch[KIN_SELF])

// mv.co.fallspecial (ref: ftCommon/types.h): x0 the drift animation shown and x4 its weight are
// mv.co.fall's (melee_fall_anim), then the special's parameters.
enum { MV_FS_MOBILITY = 0x8, MV_FS_XC = 0xC, MV_FS_X10 = 0x10, MV_FS_LAG = 0x14, MV_FS_ALLOW = 0x18 };
enum { SM_FALLSPECIAL = 26, SM_FALLSPECIALF = 27, SM_FALLSPECIALB = 28 };

// ref: ftCo_FallSpecial.c inline0 (a stamina-mode KO is not simulated)
static void enter(World *w, Entity *e, s32 arg1, s32 arg2, bool allow_interrupt, f32 mobility, f32 landing_lag, f32 blend,
                  bool use_jumps)
{
    melee_change_motion(w, e, MS_FALLSPECIAL, MF_KEEP_FASTFALL, 0.0F, 1.0F, blend);
    MV_F(e, MV_FS_MOBILITY) = ATTR(w, e, air_drift_max) * mobility;
    MV_I(e, MV_FS_XC) = arg1;
    MV_I(e, MV_FS_X10) = arg2;
    MV_F(e, MV_FS_LAG) = landing_lag;
    MV_I(e, MV_FS_ALLOW) = allow_interrupt;
    MV_I(e, 0x0) = SM_FALLSPECIAL;
    MV_F(e, 0x4) = 0.0F;
    if (e->situation == SM_GROUND) melee_to_air_all_jumps(w, e);
    else if (use_jumps) e->fighter.jumps_used = ATTR(w, e, max_jumps);   // ftCommon_UseAllJumps
}

void melee_fallspecial_enter(World *w, Entity *e, s32 arg1, s32 arg2, bool allow_interrupt, f32 mobility, f32 landing_lag)
{
    enter(w, e, arg1, arg2, allow_interrupt, mobility, landing_lag, 0.0F, true);
}

void melee_fallspecial_enter_blend(World *w, Entity *e, s32 arg1, s32 arg2, bool allow_interrupt, f32 mobility,
                                   f32 landing_lag, f32 blend)
{
    enter(w, e, arg1, arg2, allow_interrupt, mobility, landing_lag, blend, false);
}

// ref: ftCo_FallSpecial_Anim
static void fallspecial_anim(World *w, Entity *e) { melee_fall_anim(w, e, SM_FALLSPECIAL, SM_FALLSPECIALF, SM_FALLSPECIALB); }

// ref: ftCo_FallSpecial_IASA (the parasol and item gates belong to items)
static void fallspecial_interrupt(World *w, Entity *e)
{
    const MeleeSpecials *sp = melee_specials(w, e);
    if (sp && sp->parasol_gate && sp->parasol_gate(w, e)) return;   // ftCo_800CEE70
    melee_gate_jumpaerial(w, e);
}

// ref: ftCo_FallSpecial_Phys: xC != 0 drifts like Fall; otherwise the drift is limited to the
// mobility and falls to the fast-fall speed.
static void fallspecial_phys(World *w, Entity *e)
{
    melee_check_fall_fast(w, e);
    f32 lsx = LSX(e);
    f32 drift = lsx * ATTR(w, e, air_drift_stick_mul);
    drift += lsx > 0.0F ? ATTR(w, e, aerial_drift_base) : -ATTR(w, e, aerial_drift_base);
    f32 target = lsx * ATTR(w, e, air_drift_max);
    if (e->fighter.fastfall) SELF(e).y = -ATTR(w, e, fast_fall_velocity);
    if (MV_I(e, MV_FS_XC) != 0) {
        if (!e->fighter.fastfall) melee_fall_step(e, ATTR(w, e, gravity), ATTR(w, e, terminal_velocity));
    } else {
        if (!e->fighter.fastfall) melee_fall_step(e, ATTR(w, e, gravity), ATTR(w, e, fast_fall_velocity));
        f32 mob = MV_F(e, MV_FS_MOBILITY);
        if (sm_absf(target) > mob) target = target < 0.0F ? -mob : mob;
    }
    melee_self_accel_to_vel(w, e, SELF(e).x, drift, target, ATTR(w, e, aerial_friction));
}

// ref: ftCo_FallSpecial.c:ftCo_80096D28
static void fallspecial_land(World *w, Entity *e)
{
    if (MV_I(e, MV_FS_X10) || SELF(e).y < -CD(w, x310))
        melee_landingfallspecial_enter(w, e, MV_I(e, MV_FS_ALLOW) != 0, MV_F(e, MV_FS_LAG));
    else
        melee_wait_enter(w, e, 0.0F);
}

// ref: ftCo_FallSpecial_Coll -> ft_80083090 (land, else catch a ledge)
static void fallspecial_coll(World *w, Entity *e)
{
    u32 flags = MELEE_AIR_PLATFORM_CB | (melee_ext(e)->ledge_cooldown ? 0 : MELEE_AIR_LEDGE);
    if (melee_env_air(w, e, flags, melee_land_platforms(w, e))) fallspecial_land(w, e);
    else melee_cliff_catch(w, e);
}

const MeleeStateDef *melee_fallspecial_state_def(s32 msid)
{
    static const MeleeStateDef kFallSpecial = {
        { "FallSpecial", MS_FALLSPECIAL, -1, fallspecial_anim, fallspecial_interrupt, fallspecial_phys, fallspecial_coll },
        SM_FALLSPECIAL, MOVE_DEFAULT };
    return msid == MS_FALLSPECIAL ? &kFallSpecial : NULL;
}
