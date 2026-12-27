// ssb64_ft_captain.c — Captain Falcon's own statuses: Falcon Punch (special N, ground and air), Falcon Dive
// (special HI: the dive, its catch and its throw, ground and air; on the capture framework, ssb64_capture.c:
// CaptureCaptain is the victim's side) and Falcon Kick (special LW: the ground kick, its air continuation, the
// air kick, the landing and the wall bound).
// ref: src/ft/ftchar/ftcaptain/ftcaptainspecialn.c, ftcaptainspecialhi.c, ftcaptainspeciallw.c, ftcaptain.h,
//      ftcaptainstatus.h; src/ft/ftcommon/ftcommoncapturecaptain.c
#include "ssb64_effect.h"
#include "ssb64_env.h"
#include "ssb64_math.h"
#include "ssb64_states.h"

enum {
    CAPTAIN_SPECIALN = 228, CAPTAIN_SPECIALAIRN, CAPTAIN_SPECIALLW, CAPTAIN_SPECIALLWAIR, CAPTAIN_SPECIALLWLANDING,
    CAPTAIN_SPECIALAIRLW, CAPTAIN_SPECIALLWBOUND,
    CAPTAIN_SPECIALHI = 235, CAPTAIN_SPECIALHICATCH = 236, CAPTAIN_SPECIALHITHROW = 237, CAPTAIN_SPECIALAIRHI = 238
};

// ref: ftcaptain.h FTCAPTAIN_FALCONPUNCH_VEL_*, FTCAPTAIN_FALCONKICK_*
#define FALCONPUNCH_VEL_BASE 65.0F
#define FALCONPUNCH_VEL_MUL 0.92F
#define FALCONKICK_VEL_SCALE_APPLY_TIME 6
#define FALCONKICK_VEL_SCALE_DIV 2.0F

// ref: ftcaptain.h FTCAPTAIN_FALCONDIVE_* (US)
#define FALCONDIVE_UNK_TIMER 15              // frames the falling dive skims floors before it can land (flag 2)
#define FALCONDIVE_TURN_STICK_RANGE_MIN 18
#define FALCONDIVE_FALLSPECIAL_DRIFT 0.72F
#define FALCONDIVE_AIR_ACCEL_MUL 1.1F
#define FALCONDIVE_AIR_SPEED_MAX_MUL 0.8F
#define FALCONDIVE_LANDING_LAG 0.65F
#define AIRDRIFT_CLAMP_RANGE_MIN 8           // FTPHYSICS_AIRDRIFT_CLAMP_RANGE_MIN
#define CATCH_PULL_MAX 180.0F

#define LR(e) S64_LR(e)
#define FLAG(e, i) S64_FLAG(e, i)

// ref: ftcaptain.h ftCaptainSpecialHiStatusVars (flags shares its place with the capture flag:
// SSB64CaptureCaptainVars)
typedef struct CaptainHiVars { u16 flags; u16 _pad; Vec3 vel; } CaptainHiVars;
#define HIV(e) S64_VARS(e, CaptainHiVars)
_Static_assert(sizeof(CaptainHiVars) <= sizeof(((StateMachine *)0)->vars), "status vars");

static void hi_throw_set(World *w, Entity *e);

// ref: ftCaptainSpecialHiSetCatchParams
static void hi_set_catch_params(Entity *e)
{
    ssb64_set_catch_params(e, SSB64_CATCH_MASK_CAPTAINSPECIALHI, SSB64_PROC_CATCH_CAPTAIN, SSB64_PROC_CAPTURE_CAPTAIN);
}

// ref: ftCaptainSpecialHiProcUpdate: helpless when the dive's motion ends uncaught
static void hi_update(World *w, Entity *e)
{
    if (S64_ANIM_FRAME(e) <= 0.0F)
        ssb64_fallspecial_set(w, e, FALCONDIVE_FALLSPECIAL_DRIFT, true, true, FALCONDIVE_LANDING_LAG, false);
}

// ref: ftCaptainSpecialHiCatchProcUpdate: at the motion's end (or its flag 0) the victim is thrown
static void hi_catch_update(World *w, Entity *e)
{
    if ((S64_ANIM_FRAME(e) <= 0.0F) || (FLAG(e, 0) != 0)) {
        Entity *v = ssb64_partner(w, ssb64_ext(e)->catch_partner);
        if (v) S64_VARS(v, SSB64CaptureCaptainVars)->capture_flag |= SSB64_CAPTURECAPTAIN_THROW;
        if (ssb64_fx_live(w)) ssb64_fx_param(w, e, SSB64_EFK_QUAKE_MAG1, SSB64_JOINT_TOPN, v3(0.0F, 0.0F, 0.0F));
        hi_throw_set(w, e);
    }
}

// ref: ftCaptainSpecialHiProcInterrupt: once the script allows it (flag 1), the stick turns him
static void hi_interrupt(World *w, Entity *e)
{
    (void)w;
    if (FLAG(e, 1) != 0) {
        FLAG(e, 1) = 0;
        if (s64_iabs(S64_STICK_X(e)) > FALCONDIVE_TURN_STICK_RANGE_MIN) {
            LR(e) = (S64_STICK_X(e) >= 0) ? +1 : -1;   // ftParamSetStickLR
            e->posture.rot.y = (f32)LR(e) * F_CST_DTOR32(90.0F);
        }
    }
}

// ref: ftCaptainSpecialHiProcPhysics: the motion's TransN carries the dive; the stick's drift (its own
// limit and acceleration) is kept apart and added on top
static void hi_physics(World *w, Entity *e)
{
    CaptainHiVars *v = HIV(e);
    Vec3 *va = &S64_VEL_AIR(e);
    va->x = v->vel.x;
    va->y = v->vel.y;
    va->z = 0.0F;
    f32 max = ATTR(w, e, air_speed_max_x) * FALCONDIVE_AIR_SPEED_MAX_MUL;
    if (!ssb64s_air_x_dec(e, max)) {
        ssb64s_air_x_stick(e, AIRDRIFT_CLAMP_RANGE_MIN, ATTR(w, e, air_accel) * FALCONDIVE_AIR_ACCEL_MUL, max);
        ssb64s_air_x_friction(e, ATTR(w, e, air_friction));
    }
    v->vel.x = va->x;
    v->vel.y = va->y;
    *va = ssb64s_air_vel_transn(e);   // ftPhysicsApplyAirVelTransNAll
    va->x += v->vel.x;
    va->y += v->vel.y;
}

// ref: ftCaptainSpecialHiCatchProcPhysics: Falcon goes to a grounded victim (an airborne one comes to him)
static void hi_catch_physics(World *w, Entity *e)
{
    if (HIV(e)->flags & SSB64_CAPTURECAPTAIN_NOUPDATE) return;
    Entity *v = ssb64_partner(w, ssb64_ext(e)->catch_partner);
    if (!v) return;
    Vec3 d = ssb64_capture_clamp(ssb64_capturecaptain_offset(w, e, v), CATCH_PULL_MAX);
    e->posture.pos.x -= d.x;
    e->posture.pos.y -= d.y;
    e->posture.pos.z -= d.z;
}

// ref: ftCaptainSpecialHiProcMap: rising, only a ledge is caught; falling, the first 15 frames skim
// floors (mpCommonProcFighterProject), then a ledge or a landing ends the dive
static void hi_map(World *w, Entity *e)
{
    if (S64_VEL_AIR(e).y < 0.0F) {
        if (FLAG(e, 2) == 0) {
            u32 ev = ssb64_env_air(w, e, ssb64s_cliff_flag(e));   // mpCommonProcFighterCliffWaitOrLanding
            if (ev & SM_ENV_CLIFF) ssb64s_cliffcatch_set(w, e);
            else if (ev & SM_ENV_LANDED) ssb64s_wait_or_landing(w, e);
        } else {
            ssb64_env_air(w, e, SM_AIR_PROJECT);
            FLAG(e, 2)--;
        }
    } else {
        u32 ev = ssb64_env_air(w, e, SM_AIR_CEIL_HEAVY | ssb64s_cliff_flag(e));   // mpCommonCheckFighterCeilHeavyCliff
        if (ev & SM_ENV_CLIFF) ssb64s_cliffcatch_set(w, e);
    }
}

// ref: ftCaptainSpecialHiProcStatus (run inside the status change)
void ssb64_captain_hi_proc_status(World *w, Entity *e)
{
    e->fighter.jumps_used = ATTR(w, e, jumps_max);
    CaptainHiVars *v = HIV(e);
    v->flags = 0;
    FLAG(e, 0) = 0;
    FLAG(e, 1) = 0;
    FLAG(e, 2) = FALCONDIVE_UNK_TIMER;
    v->vel.x = v->vel.y = 0.0F;
}

// ref: ftCaptainSpecialHiSetStatus: the ground dive leaves the ground at once
static void hi_set(World *w, Entity *e)
{
    ssb64s_set_air(e);
    ssb64_ext(e)->proc_status = SSB64_PSTATUS_CAPTAIN_HI;
    ssb64_set_status(w, e, CAPTAIN_SPECIALHI, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    hi_set_catch_params(e);
    ssb64_play_anim_events(w, e);
}

// ref: ftCaptainSpecialAirHiSetStatus
static void hi_air_set(World *w, Entity *e)
{
    ssb64_ext(e)->proc_status = SSB64_PSTATUS_CAPTAIN_HI;
    ssb64_set_status(w, e, CAPTAIN_SPECIALAIRHI, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    hi_set_catch_params(e);
    ssb64_play_anim_events(w, e);
}

// ref: ftCaptainSpecialHiProcCatch (the grabber's proc_catch)
void ssb64_captain_hi_proc_catch(World *w, Entity *e)
{
    SSB64Ext *x = ssb64_ext(e);
    ssb64_set_status(w, e, CAPTAIN_SPECIALHICATCH, 0.0F, 1.0F, SSB64_PRESERVE_EFFECT);
    ssb64_play_anim_events(w, e);
    x->capture_immune_mask = SSB64_CATCH_MASK_ALL;
    ssb64s_stop_vel_all(e);
    x->catch_partner = x->search;
    Entity *v = ssb64_partner(w, x->catch_partner);
    if (v && v->situation == SM_AIR) {
        HIV(e)->flags |= SSB64_CAPTURECAPTAIN_NOUPDATE;   // (the capture flag's view of the catcher's vars)
        x->is_catch_or_capture = 0;
    } else x->is_catch_or_capture = 1;
}

// ref: ftCaptainSpecialHiThrowSetStatus: holding a grounded victim, Falcon lets go of it (its grip's
// release puts him clear of the stage from the victim's place)
static void hi_throw_set(World *w, Entity *e)
{
    SSB64Ext *x = ssb64_ext(e);
    ssb64_set_status(w, e, CAPTAIN_SPECIALHITHROW, 0.0F, 1.0F, SSB64_PRESERVE_EFFECT);
    ssb64_play_anim_events(w, e);
    x->capture_immune_mask = SSB64_CATCH_MASK_NONE;
    if (x->is_catch_or_capture && x->catch_partner >= 0) ssb64_thrown_lose_grip(w, e);
    x->catch_partner = -1;
}

// ref: ftPhysicsApplyAirVelTransNAll
static void throw_physics(World *w, Entity *e)
{
    (void)w;
    S64_VEL_AIR(e) = ssb64s_air_vel_transn(e);
}

// ref: mpCommonProcFighterWaitOrLanding
static void throw_map(World *w, Entity *e)
{
    if (ssb64_env_air(w, e, 0) & SM_ENV_LANDED) ssb64s_wait_or_landing(w, e);
}

// --- special N: Falcon Punch (ref: ftcaptainspecialn.c) -------------------------------------------------
// The punch's effect (ftCaptainSpecialNUpdateEffect, polling script flag 0) is presentation: it reads the
// script's flag events (ssb64_effect.h SSB64_EV_FLAG). The sim keeps flag 0 as the script left it.

// ref: ftCaptainSpecialNGetAngle: the stick's height (a dead zone of 10, at most 50) as up to 30 degrees
static f32 n_get_angle(s32 stick_y)
{
    s32 t = s64_iabs(stick_y);
    if (t > 50) t = 50;
    t -= 10;
    if (t < 0) t = 0;
    if (stick_y < 0) t = -t;
    return F_CLC_DTOR32((f32)(t * 30) / 40.0F);
}

// ref: ftCaptainSpecialNProcPhysics: the ground punch's lunge is the motion's TransN
static void n_physics(World *w, Entity *e) { ssb64s_phys_ground_transn(w, e); }

// ref: ftCaptainSpecialAirNProcPhysics: the script's flag 1 launches the air punch along the stick's angle
// (65 a frame); then flag 2 picks the slow-down (0: friction and gravity, 1: x0.92, 2: ordinary drift)
static void n_air_physics(World *w, Entity *e)
{
    Vec3 *va = &S64_VEL_AIR(e);
    if (FLAG(e, 1) != 0) {
        FLAG(e, 1) = 0;
        S64_PASSIVE(e)->captain.falcon_punch_unk++;
        f32 boost = n_get_angle(S64_STICK_Y(e));
        va->y = __sinf(boost) * FALCONPUNCH_VEL_BASE;
        va->x = __cosf(boost) * (f32)LR(e) * FALCONPUNCH_VEL_BASE;
    }
    switch (FLAG(e, 2)) {
    case 0: ssb64s_phys_air_friction(w, e); break;
    case 1: va->y *= FALCONPUNCH_VEL_MUL; va->x *= FALCONPUNCH_VEL_MUL; break;
    case 2: ssb64s_phys_air_drift_fastfall(w, e); break;
    default: break;
    }
}

// ref: ftCaptainSpecialAirNSwitchStatusGround / ftCaptainSpecialNSwitchStatusAir (the status carries on at the
// same frame, its effect, rumble and colour animation kept)
static void n_air_map(World *w, Entity *e)
{
    if (!(ssb64_env_air(w, e, 0) & SM_ENV_LANDED)) return;   // mpCommonProcFighterLanding
    ssb64s_set_ground(e);
    ssb64_set_status(w, e, CAPTAIN_SPECIALN, S64_ANIM_FRAME(e), 1.0F, SSB64_PRESERVE_EFFECT | SSB64_PRESERVE_COLANIM);
}
static void n_map(World *w, Entity *e)
{
    if (ssb64s_map_on_edge(w, e)) return;   // mpCommonProcFighterOnEdge: it stops at an edge, it doesn't fall
    ssb64s_set_air(e);
    ssb64_set_status(w, e, CAPTAIN_SPECIALAIRN, S64_ANIM_FRAME(e), 1.0F, SSB64_PRESERVE_EFFECT | SSB64_PRESERVE_COLANIM);
    ssb64s_clamp_air_x_max(w, e);   // ftPhysicsClampAirVelXMax
}

// ref: ftCaptainSpecialNInitStatusVars
static void n_init_vars(Entity *e) { FLAG(e, 0) = FLAG(e, 1) = FLAG(e, 2) = 0; }

// ref: ftCaptainSpecialNSetStatus / ftCaptainSpecialAirNSetStatus
static void n_set(World *w, Entity *e)
{
    ssb64_set_status(w, e, CAPTAIN_SPECIALN, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    ssb64_play_anim_events(w, e);
    n_init_vars(e);
}
static void n_air_set(World *w, Entity *e)
{
    ssb64_set_status(w, e, CAPTAIN_SPECIALAIRN, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    ssb64_play_anim_events(w, e);
    n_init_vars(e);
}

// --- special LW: Falcon Kick (ref: ftcaptainspeciallw.c) ------------------------------------------------

// ref: ftcaptain.h ftCaptainSpecialLwStatusVars
typedef struct CaptainLwVars { s32 scale_apply_timer; f32 vel_scale; } CaptainLwVars;
#define LWV(e) S64_VARS(e, CaptainLwVars)
_Static_assert(sizeof(CaptainLwVars) <= sizeof(((StateMachine *)0)->vars), "status vars");

// ref: ftCaptainSpecialLwProcHit (also its proc_shield): each hit or shield contact in the first six halves
// the kick's speed scale (it applies in the air statuses that keep it)
void ssb64_captain_lw_proc_hit(World *w, Entity *e)
{
    (void)w;
    CaptainLwVars *v = LWV(e);
    if (v->scale_apply_timer < FALCONKICK_VEL_SCALE_APPLY_TIME) {
        v->scale_apply_timer++;
        v->vel_scale /= FALCONKICK_VEL_SCALE_DIV;
    }
}

// ref: ftCaptainSpecialLwProcStatus
void ssb64_captain_lw_proc_status(World *w, Entity *e)
{
    (void)w;
    LWV(e)->scale_apply_timer = 0;
    FLAG(e, 0) = FLAG(e, 3) = FLAG(e, 1) = FLAG(e, 2) = 0;
    LWV(e)->vel_scale = 1.0F;
}

// ref: ftCaptainSpecialLwProcUpdate -> ftCaptainSpecialLwDecideSetEndStatus
static void lw_update(World *w, Entity *e)
{
    if (S64_ANIM_FRAME(e) > 0.0F) return;   // ftAnimEndCheckSetStatus
    if (e->situation == SM_GROUND) ssb64s_wait_set(w, e);
    else ssb64s_fall_set(w, e);
}

// ref: ftCaptainSpecialLwProcPhysics (the ground kick and its air continuation): on the ground the TopN joint
// follows the slope; in the air the script's flag 0 slows it (friction), else the motion's TransN carries it; the
// whole velocity is scaled by what the hits left of it
static void lw_physics(World *w, Entity *e)
{
    if (e->situation == SM_GROUND) {
        e->posture.rot.z = -syUtilsArcTan2(e->coll.floor_normal.x, e->coll.floor_normal.y);
        ssb64s_phys_ground_transn(w, e);
    } else if (FLAG(e, 0) != 0) ssb64s_phys_air_friction(w, e);
    else S64_VEL_AIR(e) = ssb64s_air_vel_transn(e);   // ftPhysicsApplyAirVelTransNAll
    Vec3 *va = &S64_VEL_AIR(e);
    f32 s = LWV(e)->vel_scale;   // syVectorScale3D
    va->x *= s;
    va->y *= s;
    va->z *= s;
}

// ref: ftCaptainSpecialAirLwProcPhysics, ftCaptainSpecialLwBoundProcPhysics (the effect update is presentation)
static void lw_air_physics(World *w, Entity *e)
{
    (void)w;
    S64_VEL_AIR(e) = ssb64s_air_vel_transn(e);
}

// ref: ftCaptainSpecialLwLandingProcPhysics
static void lw_landing_physics(World *w, Entity *e) { ssb64s_phys_ground_transn(w, e); }

// ref: ftCaptainSpecialLwLandingSetStatus
static void lw_landing_set(World *w, Entity *e)
{
    ssb64s_set_ground(e);
    ssb64_set_status(w, e, CAPTAIN_SPECIALLWLANDING, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
}

// ref: ftCaptainSpecialLwAirSetStatus: the ground kick goes on in the air (the TopN tilt kept as TransN's)
static void lw_air_continue_set(World *w, Entity *e)
{
    f32 rot_z = e->posture.rot.z;
    ssb64s_set_air(e);
    ssb64_set_status(w, e, CAPTAIN_SPECIALLWAIR, 0.0F, 1.0F, SSB64_PRESERVE_EFFECT);
    e->posture.rot.z = rot_z;
    ssb64_ext(e)->transn_rot_z = rot_z;
}

// ref: ftCaptainSpecialLwDecideMapCollide: on the ground the kick stops at an edge once the script's flag 3 is
// set (the end of the kick) and before that runs off one; in the air a landing grounds it (the status goes on)
static void lw_decide_map(World *w, Entity *e)
{
    if (e->situation == SM_GROUND) {
        bool on = (FLAG(e, 3) != 0) ? ssb64s_map_on_edge(w, e) : ssb64_env_ground(w, e, SM_EDGE_RUN_OFF);
        if (!on) ssb64s_set_air(e);   // ftCaptainSpecialLwSetAir (jumps_used = 1)
    } else if (ssb64_env_air(w, e, 0) & SM_ENV_LANDED) ssb64s_set_ground(e);   // ftCaptainSpecialLwSetGround
}

// ref: ftCaptainSpecialLwProcMap: then the wall bound (the script's flag 1 == 1 and a wall touched), and a ground
// kick that is airborne when the script's flag 1 == 2 goes on as the air kick
static void lw_map(World *w, Entity *e)
{
    lw_decide_map(w, e);
    if ((FLAG(e, 1) == 1) && (e->coll.mask_curr & (SM_COLL_RWALL | SM_COLL_LWALL))) {   // ...BoundCheckGoto
        ssb64s_set_air(e);
        ssb64_set_status(w, e, CAPTAIN_SPECIALLWBOUND, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
        FLAG(e, 1) = 0;
        return;
    }
    if (FLAG(e, 1) == 2) {   // ...AirCheckAirGoto
        if (e->situation == SM_AIR) {
            lw_air_continue_set(w, e);
            FLAG(e, 1) = 0;
            return;
        }
        FLAG(e, 1) = 0;
    }
}
// ref: ftCaptainSpecialLwAirProcMap
static void lw_air_cont_map(World *w, Entity *e) { lw_decide_map(w, e); }
// ref: ftCaptainSpecialAirLwProcMap: mpCommonProcFighterLanding
static void lw_air_map(World *w, Entity *e)
{
    if (ssb64_env_air(w, e, 0) & SM_ENV_LANDED) lw_landing_set(w, e);
}
// ref: mpCommonProcFighterWaitOrLanding (the bound)
static void lw_bound_map(World *w, Entity *e)
{
    if (ssb64_env_air(w, e, 0) & SM_ENV_LANDED) ssb64s_wait_or_landing(w, e);
}

// ref: ftCaptainSpecialLwSetStatus: a kick from the ground; its hits and shield contacts slow it
static void lw_set(World *w, Entity *e)
{
    ssb64_ext(e)->proc_status = SSB64_PSTATUS_CAPTAIN_LW;
    ssb64_set_status(w, e, CAPTAIN_SPECIALLW, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    ssb64_play_anim_events(w, e);
    ssb64_ext(e)->proc_hit = ssb64_ext(e)->proc_shield = SSB64_PROC_HIT_CAPTAIN_LW;
}
// ref: ftCaptainSpecialAirLwSetStatus (no slowing)
static void lw_air_set(World *w, Entity *e)
{
    ssb64_ext(e)->proc_status = SSB64_PSTATUS_CAPTAIN_LW;
    ssb64_set_status(w, e, CAPTAIN_SPECIALAIRLW, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    ssb64_play_anim_events(w, e);
}

// --- the table (ref: ftcaptainstatus.h dFTCaptainSpecialStatusDescs) -------------------------------
#define S(id, name, upd, intr, phys, map) [id - SSB64_ST_SPECIALSTART] = { name, id, -1, upd, intr, phys, map }
static const StateDef kCaptainStates[] = {
    S(CAPTAIN_SPECIALN, "SpecialN", ssb64s_anim_end_wait, NULL, n_physics, n_map),
    S(CAPTAIN_SPECIALAIRN, "SpecialAirN", ssb64s_anim_end_fall, NULL, n_air_physics, n_air_map),
    S(CAPTAIN_SPECIALLW, "SpecialLw", lw_update, NULL, lw_physics, lw_map),
    S(CAPTAIN_SPECIALLWAIR, "SpecialLwAir", lw_update, NULL, lw_physics, lw_air_cont_map),
    S(CAPTAIN_SPECIALLWLANDING, "SpecialLwLanding", ssb64s_anim_end_wait, NULL, lw_landing_physics,
      ssb64s_map_fall_on_edge_break),
    S(CAPTAIN_SPECIALAIRLW, "SpecialAirLw", ssb64s_anim_end_fall, NULL, lw_air_physics, lw_air_map),
    S(CAPTAIN_SPECIALLWBOUND, "SpecialLwBound", ssb64s_anim_end_fall, NULL, lw_air_physics, lw_bound_map),
    S(CAPTAIN_SPECIALHI, "SpecialHi", hi_update, hi_interrupt, hi_physics, hi_map),
    S(CAPTAIN_SPECIALHICATCH, "SpecialHiCatch", hi_catch_update, NULL, hi_catch_physics, ssb64_map_project_floor),
    S(CAPTAIN_SPECIALHITHROW, "SpecialHiThrow", ssb64s_anim_end_fall, NULL, throw_physics, throw_map),
    S(CAPTAIN_SPECIALAIRHI, "SpecialAirHi", hi_update, hi_interrupt, hi_physics, hi_map),
};

const StateDef *ssb64_captain_state(s32 status)
{
    s32 k = status - SSB64_ST_SPECIALSTART;
    if (k < 0 || k >= SM_ARRAY_COUNT(kCaptainStates) || !kCaptainStates[k].name) return NULL;
    return &kCaptainStates[k];
}

// The common special gates' per-fighter entries (ref: dFTCommonSpecial*StatusList[nFTKindCaptain]).
bool ssb64_captain_special(World *w, Entity *e, s32 which, bool enter)
{
    switch (which) {
    case SSB64_SPECIAL_N: if (enter) n_set(w, e); return true;
    case SSB64_SPECIAL_AIR_N: if (enter) n_air_set(w, e); return true;
    case SSB64_SPECIAL_HI: if (enter) hi_set(w, e); return true;
    case SSB64_SPECIAL_AIR_HI: if (enter) hi_air_set(w, e); return true;
    case SSB64_SPECIAL_LW: if (enter) lw_set(w, e); return true;
    case SSB64_SPECIAL_AIR_LW: if (enter) lw_air_set(w, e); return true;
    default: return false;
    }
}
