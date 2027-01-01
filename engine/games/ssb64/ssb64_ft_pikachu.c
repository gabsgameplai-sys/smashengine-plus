// ssb64_ft_pikachu.c — Pikachu's own statuses and weapons: Thunder Jolt (special N: the air jolt, the ground jolt
// that runs along floors and walls round their corners), Quick Attack (special HI: the frozen start, the zip, a
// second zip at an angle, the end; ground and air) and Thunder (special LW: the bolt's head and trail weapons, the
// strike on Pikachu).
// ref: src/ft/ftchar/ftpikachu/ftpikachuspecialn.c, ftpikachuspecialhi.c, ftpikachuspeciallw.c, ftpikachu.h,
//      ftpikachustatus.h; src/wp/wppikachu/wppikachuthunderjolt.c, wppikachuthunder.c
#include "ssb64_effect.h"
#include "ssb64_env.h"
#include "ssb64_math.h"
#include "ssb64_states.h"
#include "ssb64_weapon.h"

#include <string.h>

enum {
    PIKACHU_SPECIALHISTART = 232, PIKACHU_SPECIALHI, PIKACHU_SPECIALHIEND, PIKACHU_SPECIALAIRHISTART, PIKACHU_SPECIALAIRHI,
    PIKACHU_SPECIALAIRHIEND,
};

// ref: ftpikachu.h FTPIKACHU_QUICKATTACK_*
#define QA_BASE_JOINT SSB64_JOINT_COMMON   // 4
#define QA_COLANIM 57                      // nGMColAnimFighterPikachuSpecialHiStart (0x39)
#define QA_SCALE_X 0.8F
#define QA_SCALE_Y 0.8F
#define QA_SCALE_Z 1.2F
#define QA_HALT_ANGLE F_CLC_DTOR32(135.0F)
#define QA_START_TIME 20
#define QA_ZIP_TIME 5
#define QA_PASS_BUFFER_MAX 2
#define QA_STICK_RANGE_MIN 60.0F
#define QA_ANGLE_DIFF_MIN F_CLC_DTOR32(42.0F)
#define QA_VEL_BASE 3.0F
#define QA_VEL_ADD 90.0F
#define QA_VEL_MUL 0.9F
#define QA_AIR_ACCEL_MUL 0.5F
#define QA_AIR_SPEED_MUL 0.5F
#define QA_VEL_Y_DIV 9.0F
#define QA_VEL_BAK_MUL 0.2F
#define QA_FALLSPECIAL_DRIFT 0.4F
#define QA_LANDING_LAG 0.4F
#define CONTROLLER_RANGE_MAX 80.0F         // F_CONTROLLER_RANGE_MAX
#define AIRDRIFT_CLAMP_RANGE_MIN 8         // FTPHYSICS_AIRDRIFT_CLAMP_RANGE_MIN

#define LR(e) S64_LR(e)
#define FLAG(e, i) S64_FLAG(e, i)
// FTPIKACHU_SPECIALHI_STATUS_FLAGS (TEXTUREPART is presentation)
#define PF_HI (SSB64_PRESERVE_HITSTATUS | SSB64_PRESERVE_COLANIM)

// ref: ftpikachu.h ftPikachuSpecialHiStatusVars
typedef struct PikachuHiVars {
    s32 anim_frames, is_subsequent_zip, pass_timer;
    s32 stick_x, stick_y;   // stick_range
    f32 vel_x_bak, vel_y_bak, vel_ground_bak;
} PikachuHiVars;
#define HIV(e) S64_VARS(e, PikachuHiVars)
_Static_assert(sizeof(PikachuHiVars) <= sizeof(((StateMachine *)0)->vars), "status vars");

static void hi_set(World *w, Entity *e);
static void lw_loop_set(World *w, Entity *e, s32 status);
static void lw_hit_set(World *w, Entity *e, s32 status);
static void lw_end_set(World *w, Entity *e, s32 status);
static void air_hi_set(World *w, Entity *e);
static void hi_end_set(World *w, Entity *e);
static void air_hi_end_set(World *w, Entity *e);

static void set_stick_lr(Entity *e) { LR(e) = (S64_STICK_X(e) >= 0) ? +1 : -1; }   // ftParamSetStickLR
static f32 stick_mag(const Entity *e)
{
    f32 x = (f32)S64_STICK_X(e), y = (f32)S64_STICK_Y(e);
    return ssb64_sqrtf((x * x) + (y * y));
}

// ref: ftPikachuSpecialHiStartProcUpdate / ftPikachuSpecialAirHiStartProcUpdate: the start's 20 frames
static void start_update(World *w, Entity *e) { if (--HIV(e)->anim_frames == 0) hi_set(w, e); }
static void air_start_update(World *w, Entity *e) { if (--HIV(e)->anim_frames == 0) air_hi_set(w, e); }

// ref: ftPikachuSpecialAirHiStartProcPhysics
static void air_start_physics(World *w, Entity *e)
{
    ssb64s_gravity(e, 0.8F, ATTR(w, e, tvel_base));
    if (!ssb64s_air_x_dec(e, ATTR(w, e, air_speed_max_x))) ssb64s_air_x_friction(e, ATTR(w, e, air_friction));
}

// ref: ftPikachuSpecialHiStartSwitchStatusAir / ftPikachuSpecialAirHiStartSwitchStatusGround (the start stays frozen)
static void start_map(World *w, Entity *e)
{
    if (!ssb64_env_ground(w, e, SM_EDGE_RUN_OFF)) {
        ssb64s_set_air(e);
        ssb64_set_status(w, e, PIKACHU_SPECIALAIRHISTART, S64_ANIM_FRAME(e), 0.0F, PF_HI);
    }
}
static void air_start_map(World *w, Entity *e)
{
    u32 ev = ssb64_env_air(w, e, ssb64s_cliff_flag(e));   // mpCommonProcFighterCliff
    if (ev & SM_ENV_CLIFF) ssb64s_cliffcatch_set(w, e);
    else if (ev & SM_ENV_LANDED) {
        ssb64s_set_ground(e);
        ssb64_set_status(w, e, PIKACHU_SPECIALHISTART, S64_ANIM_FRAME(e), 0.0F, PF_HI);
    }
}

// ref: ftPikachuSpecialHiStartInitStatusVars, ftPikachuSpecialHiInitMiscVars: intangible, coloured, frozen
static void start_set(World *w, Entity *e, s32 status)
{
    S64_VEL_AIR(e).x = S64_VEL_AIR(e).y = S64_VEL_GROUND(e).x = 0.0F;
    ssb64_set_status(w, e, status, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    PikachuHiVars *v = HIV(e);
    FLAG(e, 1) = 0;
    v->anim_frames = QA_START_TIME;
    v->is_subsequent_zip = 0;
    v->pass_timer = 0;
    ssb64_play_anim_events(w, e);
    ssb64_set_hitstatus_all(e, SSB64_HITSTATUS_INTANGIBLE);
    ssb64_fx_colanim(w, e, QA_COLANIM, 0);
    S64_ANIM_SPEED(e) = 0.0F;   // gcSetAnimSpeed
}

// ref: ftPikachuSpecialHiProcUpdate / ftPikachuSpecialAirHiProcUpdate: the zip's 5 frames
static void zip_update(World *w, Entity *e) { if (--HIV(e)->anim_frames <= 0) hi_end_set(w, e); }
static void air_zip_update(World *w, Entity *e) { if (--HIV(e)->anim_frames <= 0) air_hi_end_set(w, e); }

// ref: ftPikachuSpecialHiUpdateModelPitchScale: the body (joint 4) along the flight, stretched
static void model_pitch_scale(Entity *e)
{
    BonePose *b = &e->pose.bone[QA_BASE_JOINT];
    b->r[0] = (syUtilsArcTan2(S64_VEL_AIR(e).x, S64_VEL_AIR(e).y) * (f32)LR(e)) - F_CST_DTOR32(90.0F);
    b->s = v3(QA_SCALE_X, QA_SCALE_Y, QA_SCALE_Z);
}

// ref: ftPikachuSpecialHiProcPhysics / ftPikachuSpecialAirHiProcPhysics (the air zip keeps its speed)
static void zip_physics(World *w, Entity *e)
{
    (void)w;
    ssb64s_ground_transfer_air(e);
    model_pitch_scale(e);
}
static void air_zip_physics(World *w, Entity *e)
{
    (void)w;
    model_pitch_scale(e);
}

// ref: ftPikachuSpecialAirHiSwitchStatusGround / ftPikachuSpecialHiSwitchStatusAir
static void zip_to_ground(World *w, Entity *e)
{
    ssb64s_set_ground(e);
    ssb64_set_status(w, e, PIKACHU_SPECIALHI, S64_ANIM_FRAME(e), 0.0F, PF_HI);
}
static void zip_to_air(World *w, Entity *e)
{
    ssb64s_set_air(e);
    ssb64_set_status(w, e, PIKACHU_SPECIALAIRHI, S64_ANIM_FRAME(e), 0.0F, PF_HI);
    e->fighter.jumps_used = ATTR(w, e, jumps_max);
}

// ref: ftPikachuSpecialHiProcMap (US): off the floor the zip goes on in the air, unless a wall stopped
// it; a wall on the ground ends it
static void zip_map(World *w, Entity *e)
{
    const u32 walls = SM_COLL_RWALL | SM_COLL_LWALL;
    if (!ssb64_env_ground(w, e, SM_EDGE_RUN_OFF)) {
        if (e->coll.mask_curr & walls) {
            ssb64s_set_air(e);
            air_hi_end_set(w, e);
        } else zip_to_air(w, e);
    } else if (e->coll.mask_curr & walls) hi_end_set(w, e);
}

// ref: ftPikachuSpecialAirHiProcMap: platforms are passed for the first 2 frames (ftPikachuSpecialHiProcPass);
// a floor met more than 135 degrees off the flight ends the zip there, a shallower one carries it on along
// the ground; a ceiling or wall met that way ends it in the air (each check runs: two of them end it twice)
static void air_zip_map(World *w, Entity *e)
{
    PikachuHiVars *v = HIV(e);
    CollState *c = &e->coll;
    v->pass_timer++;
    u32 ev = ssb64_env_air(w, e, ((v->pass_timer < QA_PASS_BUFFER_MAX) ? SM_AIR_DROP_PASS : 0) | ssb64s_cliff_flag(e));
    Vec3 vel = S64_VEL_AIR(e);
    if (ev & SM_ENV_CLIFF) ssb64s_cliffcatch_set(w, e);
    else if (ev & SM_ENV_LANDED) {
        if (ssb64_vec_angle_diff(v3(c->floor_normal.x, c->floor_normal.y, 0.0F), vel) > QA_HALT_ANGLE) {
            ssb64s_set_ground(e);
            hi_end_set(w, e);
        } else zip_to_ground(w, e);
    } else {
        if ((c->mask_curr & SM_COLL_CEIL) &&
            (ssb64_vec_angle_diff(v3(c->ceil_normal.x, c->ceil_normal.y, 0.0F), S64_VEL_AIR(e)) > QA_HALT_ANGLE))
            air_hi_end_set(w, e);
        if ((c->mask_curr & SM_COLL_LWALL) &&
            (ssb64_vec_angle_diff(v3(c->lwall_normal.x, c->lwall_normal.y, 0.0F), S64_VEL_AIR(e)) > QA_HALT_ANGLE))
            air_hi_end_set(w, e);
        if ((c->mask_curr & SM_COLL_RWALL) &&
            (ssb64_vec_angle_diff(v3(c->rwall_normal.x, c->rwall_normal.y, 0.0F), S64_VEL_AIR(e)) > QA_HALT_ANGLE))
            air_hi_end_set(w, e);
    }
}

// ref: ftPikachuSpecialHiInitStatusVarsZip
static void zip_init(World *w, Entity *e)
{
    HIV(e)->anim_frames = QA_ZIP_TIME;
    e->fighter.jumps_used = ATTR(w, e, jumps_max);
}

// ref: ftPikachuSpecialHiSetStatus: on the ground, a stick held 60 or more and at 90 degrees or more from the
// floor's normal zips along the ground (not from a platform); anything else zips through the air
static void hi_set(World *w, Entity *e)
{
    f32 mag = stick_mag(e);
    if (mag > CONTROLLER_RANGE_MAX) mag = CONTROLLER_RANGE_MAX;
    if (!(mag < QA_STICK_RANGE_MIN) && !(e->coll.floor_flags & SM_SURF_PASS)) {
        Vec3 s = v3((f32)S64_STICK_X(e), (f32)S64_STICK_Y(e), 0.0F);
        if (!(ssb64_vec_angle_diff(v3(e->coll.floor_normal.x, e->coll.floor_normal.y, 0.0F), s) < F_CST_DTOR32(90.0F))) {
            PikachuHiVars *v = HIV(e);
            v->stick_x = S64_STICK_X(e);
            v->stick_y = S64_STICK_Y(e);
            set_stick_lr(e);
            zip_init(w, e);
            S64_VEL_GROUND(e).x = (QA_VEL_BASE * mag) + QA_VEL_ADD;
            if (v->is_subsequent_zip) S64_VEL_GROUND(e).x *= QA_VEL_MUL;
            ssb64_set_status(w, e, PIKACHU_SPECIALHI, 0.0F, 0.0F, SSB64_PRESERVE_NONE);   // frozen (anim speed 0)
            ssb64_play_anim_events(w, e);
            return;
        }
    }
    ssb64s_set_air(e);
    air_hi_set(w, e);
}

// ref: ftPikachuSpecialAirHiSetStatus: along the stick (straight up at full speed without one)
static void air_hi_set(World *w, Entity *e)
{
    PikachuHiVars *v = HIV(e);
    f32 mag = stick_mag(e), angle;
    if (mag > CONTROLLER_RANGE_MAX) mag = CONTROLLER_RANGE_MAX;
    set_stick_lr(e);
    if (mag > QA_STICK_RANGE_MIN) {
        angle = syUtilsArcTan2((f32)S64_STICK_Y(e), (f32)(S64_STICK_X(e) * LR(e)));
        v->stick_x = S64_STICK_X(e);
        v->stick_y = S64_STICK_Y(e);
    } else {
        angle = F_CST_DTOR32(90.0F);
        mag = CONTROLLER_RANGE_MAX;
        v->stick_x = 0;
        v->stick_y = 80;   // I_CONTROLLER_RANGE_MAX
    }
    zip_init(w, e);
    S64_VEL_AIR(e).x = __cosf(angle) * ((QA_VEL_BASE * mag) + QA_VEL_ADD) * (f32)LR(e);
    S64_VEL_AIR(e).y = __sinf(angle) * ((QA_VEL_BASE * mag) + QA_VEL_ADD);
    if (v->is_subsequent_zip) {
        S64_VEL_AIR(e).x *= QA_VEL_MUL;
        S64_VEL_AIR(e).y *= QA_VEL_MUL;
    }
    ssb64_set_status(w, e, PIKACHU_SPECIALAIRHI, 0.0F, 0.0F, SSB64_PRESERVE_NONE);   // frozen (anim speed 0)
    ssb64_play_anim_events(w, e);
}

// ref: ftPikachuSpecialHiCheckGotoSubZip: once, a stick held 60 or more turned over 42 degrees from the first zip's
static bool check_sub_zip(const Entity *e)
{
    const PikachuHiVars *v = HIV(e);
    if (stick_mag(e) < QA_STICK_RANGE_MIN) return false;
    if (v->is_subsequent_zip) return false;
    Vec3 cur = v3((f32)S64_STICK_X(e), (f32)S64_STICK_Y(e), 0.0F);
    Vec3 prev = v3((f32)v->stick_x, (f32)v->stick_y, 0.0F);
    return ssb64_vec_angle_diff(prev, cur) > QA_ANGLE_DIFF_MIN;
}

// ref: ftPikachuSpecialHiEndProcUpdate / ftPikachuSpecialAirHiEndProcUpdate: the script's flag 1 opens the
// second zip's window for one frame
static void end_update(World *w, Entity *e)
{
    if (FLAG(e, 1) == 1) {
        if (check_sub_zip(e)) {
            FLAG(e, 1) = 0;
            HIV(e)->is_subsequent_zip = 1;
            hi_set(w, e);
        } else FLAG(e, 1) = 2;
    } else if (S64_ANIM_FRAME(e) <= 0.0F) ssb64s_wait_set(w, e);
}
static void air_end_update(World *w, Entity *e)
{
    if (FLAG(e, 1) == 1) {
        if (check_sub_zip(e)) {
            FLAG(e, 1) = 0;
            HIV(e)->is_subsequent_zip = 1;
            air_hi_set(w, e);
        } else FLAG(e, 1) = 2;
    } else if (S64_ANIM_FRAME(e) <= 0.0F)
        ssb64_fallspecial_set(w, e, QA_FALLSPECIAL_DRIFT, true, true, QA_LANDING_LAG, false);
}

// ref: ftPikachuSpecialHiEndProcPhysics: still until the window, then the floor's friction
static void end_physics(World *w, Entity *e) { if (FLAG(e, 1) != 0) ssb64s_phys_ground_friction(w, e); }

// ref: ftPikachuSpecialAirHiEndProcPhysics: the leftover rise eases off (a ninth a frame), then the fall and a
// halved drift
static void air_end_physics(World *w, Entity *e)
{
    if (FLAG(e, 1) != 0) {
        ssb64s_gravity(e, ATTR(w, e, gravity), ATTR(w, e, tvel_base));
        ssb64s_air_x_stick(e, AIRDRIFT_CLAMP_RANGE_MIN, ATTR(w, e, air_accel) * QA_AIR_ACCEL_MUL,
                           ATTR(w, e, air_speed_max_x) * QA_AIR_SPEED_MUL);
        ssb64s_air_x_friction(e, ATTR(w, e, air_friction));
    } else {
        S64_VEL_AIR(e).y -= (S64_VEL_AIR(e).y / QA_VEL_Y_DIV);
        ssb64s_air_x_friction(e, ATTR(w, e, air_friction));
    }
}

// ref: ftPikachuSpecialHiEndProcMap -> ftPikachuSpecialHiEndSwitchStatusAir
static void end_map(World *w, Entity *e)
{
    if (!ssb64_env_ground(w, e, SM_EDGE_RUN_OFF)) {
        ssb64s_set_air(e);
        ssb64_set_status(w, e, PIKACHU_SPECIALAIRHIEND, S64_ANIM_FRAME(e), 1.0F, PF_HI);
    }
}

// ref: ftPikachuSpecialAirHiEndProcMap: a ledge, or a helpless landing
static void air_end_map(World *w, Entity *e)
{
    u32 ev = ssb64_env_air(w, e, ssb64s_cliff_flag(e));
    if (ev & SM_ENV_CLIFF) ssb64s_cliffcatch_set(w, e);
    else if (ev & SM_ENV_LANDED) ssb64_landingfallspecial_set(w, e, false, QA_LANDING_LAG);
}

// ref: ftPikachuSpecialHiEndBackupVel
static void backup_vel(Entity *e)
{
    PikachuHiVars *v = HIV(e);
    v->vel_x_bak = S64_VEL_AIR(e).x;
    v->vel_y_bak = S64_VEL_AIR(e).y;
    v->vel_ground_bak = S64_VEL_GROUND(e).x;
    S64_VEL_AIR(e).x = S64_VEL_AIR(e).y = 0.0F;
    S64_VEL_GROUND(e).x = 0.0F;
}

// ref: ftPikachuSpecialHiEndSetStatus / ftPikachuSpecialAirHiEndSetStatus: a fifth of the zip's speed carries on
static void hi_end_set(World *w, Entity *e)
{
    backup_vel(e);
    S64_VEL_GROUND(e).x = HIV(e)->vel_ground_bak * QA_VEL_BAK_MUL;
    ssb64_set_status(w, e, PIKACHU_SPECIALHIEND, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    ssb64_play_anim_events(w, e);
}
static void air_hi_end_set(World *w, Entity *e)
{
    backup_vel(e);
    S64_VEL_AIR(e).x = HIV(e)->vel_x_bak * QA_VEL_BAK_MUL;
    S64_VEL_AIR(e).y = HIV(e)->vel_y_bak * QA_VEL_BAK_MUL;
    ssb64_set_status(w, e, PIKACHU_SPECIALAIRHIEND, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    ssb64_play_anim_events(w, e);
}

// --- special N: Thunder Jolt (ref: ftpikachuspecialn.c; wppikachuthunderjolt.c) ----------------------

// ref: ftpikachu.h FTPIKACHU_THUNDERJOLT_*, wpvars.h WPPIKACHUJOLT_* (US)
#define JOLT_SPAWN_JOINT 11
#define JOLT_SPAWN_ANGLE F_CLC_DTOR32(-45.0F)
#define JOLT_SPAWN_VEL 40.0F
#define JOLT_COLANIM 59                    // nGMColAnimFighterPikachuSpecialN (0x3B)
#define JOLT_VEL 55.0F
#define JOLT_GRAVITY 0.0F
#define JOLT_LIFETIME 100
#define JOLT_TVEL 50.0F
#define JOLT_ROTATE_ANGLE_MAX F_CLC_DTOR32(100.0F)
#define JOLT_ANIM_PUSH_FRAME 7.5F
#define JOLT_ANIM_SPEED 0.5F
enum { PIKACHU_SPECIALN = 222, PIKACHU_SPECIALAIRN };
#define PF_N (SSB64_PRESERVE_HITSTATUS | SSB64_PRESERVE_EFFECT | SSB64_PRESERVE_COLANIM)   // FTPIKACHU_SPECIALN_STATUS_FLAGS
// nWPPikachuThunderJoltStatus*
enum { JOLT_STATUS_ACTIVE, JOLT_STATUS_DESTROY, JOLT_STATUS_NULL };

// ref: wpvars.h WPPikachuThunderJoltVars (+ WPStruct.lifetime; the ground jolt's animation frame, which only
// times its effect): the line it runs on and its normal
typedef struct JoltVars { s32 lifetime, line_type; Vec3 rotate; f32 anim_frame; } JoltVars;
#define JV(wp) ((JoltVars *)ssb64_weapon(wp)->vars)
_Static_assert(sizeof(JoltVars) <= sizeof(((SSB64Weapon *)0)->vars), "weapon vars");

static Entity *jolt_ground_make(World *w, Entity *prev, Vec3 pos, s32 line_type);

f32 ssb64_pikachu_jolt_anim_frame(const Entity *wp) { return ((const JoltVars *)ssb64_cweapon(wp)->vars)->anim_frame; }

static void jolt_dust(World *w, Entity *wp)
{
    if (ssb64_fx_live(w)) ssb64_fx_at(w, wp, SSB64_EFX_DUST_EXPAND_SMALL, wp->posture.pos, 0, 1.0F, 0);
}

// ref: wpPikachuThunderJoltAirProcUpdate (wpMainApplyGravityClampTVel)
static bool jolt_air_update(World *w, Entity *wp)
{
    JoltVars *v = JV(wp);
    if (--v->lifetime == 0) {
        jolt_dust(w, wp);
        return true;
    }
    Vec3 *vel = &wp->kin.ch[KIN_SELF];
    vel->y -= JOLT_GRAVITY;
    if (vel->y < -JOLT_TVEL) vel->y = -JOLT_TVEL;
    return false;
}

// ref: wpPikachuThunderJoltAirProcMap (wpMapTestAllCheckFloor): a floor, or a wall (its y kept on the wall),
// turns it into a ground jolt there
static bool jolt_air_map(World *w, Entity *wp)
{
    u32 ev = env_air(w, wp, 0);
    CollState *c = &wp->coll;
    Vec3 *p = &wp->posture.pos;
    if (ev & SM_ENV_LANDED) {
        jolt_ground_make(w, wp, *p, SM_LINE_FLOOR);
        return true;
    }
    if (c->mask_curr & (SM_COLL_LWALL | SM_COLL_RWALL)) {
        bool l = (c->mask_curr & SM_COLL_LWALL) != 0;
        s32 line = l ? c->lwall_line : c->rwall_line;
        Vec2 u, d;
        if (env_line_end(w, line, true, &u) && p->y > u.y) p->y = u.y;
        if (env_line_end(w, line, false, &d) && p->y < d.y) p->y = d.y;
        jolt_ground_make(w, wp, *p, l ? SM_LINE_LWALL : SM_LINE_RWALL);
        return true;
    }
    return false;
}

// ref: wpPikachuThunderJoltAirProcHit (also proc_shield, proc_setoff, proc_absorb)
static bool jolt_hit(World *w, Entity *wp)
{
    if (ssb64_fx_live(w)) ssb64_fx_at(w, wp, SSB64_EFX_IMPACT_SHOCK, wp->posture.pos, 0, 0.0F, ssb64_weapon(wp)->damage);
    return true;
}

// ref: wpPikachuThunderJoltAirProcHop
static bool jolt_air_hop(World *w, Entity *wp)
{
    (void)w;
    SSB64Weapon *x = ssb64_weapon(wp);
    wp->kin.ch[KIN_SELF] = ssb64_rotate_about(wp->kin.ch[KIN_SELF], x->shield_collide_dir, x->shield_collide_angle * 2);
    return false;
}

// ref: wpPikachuThunderJoltAirProcReflector
static bool jolt_air_reflector(World *w, Entity *wp)
{
    JV(wp)->lifetime = JOLT_LIFETIME;
    ssb64_weapon_reflector_set_lr(w, wp);
    return false;
}

const SSB64WeaponDesc kSSB64WeaponThunderJoltAir = {
    .kind = SSB64_WP_THUNDERJOLTAIR, .name = "thunder_jolt_air", .proc_update = jolt_air_update, .proc_map = jolt_air_map,
    .proc_hit = jolt_hit, .proc_shield = jolt_hit, .proc_hop = jolt_air_hop, .proc_setoff = jolt_hit,
    .proc_reflector = jolt_air_reflector, .proc_absorb = jolt_hit, .stage_end = true,
};

// The line queries the ground jolt walks with (ref: mpcollision.c): mpCollisionGetFCCommonFloor /
// mpCollisionGetLRCommonLWall / ...RWall: the distance across to the line and its normal there.
static bool jolt_project(World *w, s32 line, s32 kind, Vec3 p, f32 *dist, Vec3 *n)
{
    if (env_line_kind(w, line) != kind) return false;
    Vec2 nn;
    if (!env_line_project(w, line, (Vec2){ p.x, p.y }, dist, &nn)) return false;
    if (n) *n = v3(nn.x, nn.y, 0.0F);
    return true;
}
static void set_pos2(Entity *wp, Vec2 p) { wp->posture.pos.x = p.x; wp->posture.pos.y = p.y; wp->posture.pos.z = 0.0F; }
static f32 rot_of(Vec3 n) { return syUtilsArcTan2(-n.x, n.y); }

// On another game's stage a floor or a wall the jolt walks can be several single segments in a row where SSB64's own stages
// have one polyline from corner to corner (research/crossgame.md section 1.3: SSB64's view keeps another game's lines as they
// are), so off one segment's end onto the next of the same kind it goes on along it, as along a polyline's next segment at
// home; there the game's own rule (a wall or a floor round the corner, else the end) applies only at a real corner. On
// SSB64's own stages nothing changes.
static bool jolt_chain(const World *w) { return world_assets(w)->stage_game != SM_GAME_SSB64; }
// The line linked at a line's low or high end (env_line_link), past the run of segments of its own kind on another game's stage:
// the line round the corner, as SSB64's polyline links name it.
static s32 jolt_link(const World *w, s32 line, bool high)
{
    s32 l = env_line_link(w, line, high);
    if (!jolt_chain(w)) return l;
    const s32 kind = env_line_kind(w, line);
    for (s32 n = 0; n < 64 && l >= 0 && l != line && env_line_kind(w, l) == kind; n++) l = env_line_link(w, l, high);
    return l;
}

// ref: wpPikachuThunderJoltGroundGetStatus: crossing onto a wall (from a floor) or a floor (from a wall) this frame
// carries it onto that line; a ceiling ends a wall jolt
static s32 jolt_ground_status(World *w, Entity *wp)
{
    JoltVars *v = JV(wp);
    CollState *c = &wp->coll;
    s32 *lr = &wp->posture.facing;
    Vec2 a = (Vec2){ wp->posture.pos_prev.x, wp->posture.pos_prev.y }, b = (Vec2){ wp->posture.pos.x, wp->posture.pos.y }, q;
    s32 line;
    Vec3 n;
    switch (v->line_type) {
    case SM_LINE_FLOOR:
        if (*lr == +1) {
            if (env_line_sweep(w, SM_LINE_LWALL, a, b, &q, &line) && jolt_link(w, c->floor_line, false) != line) {
                set_pos2(wp, q);
                if (jolt_project(w, line, SM_LINE_LWALL, wp->posture.pos, NULL, &n)) {
                    v->line_type = SM_LINE_LWALL;
                    c->lwall_line = line;
                    *lr = 2;
                    v->anim_frame = 0.0F;   // wpPikachuThunderJoltGroundAddAnim
                    ssb64_weapon(wp)->rotate.z = rot_of(n);
                    return JOLT_STATUS_ACTIVE;
                }
                return JOLT_STATUS_DESTROY;
            }
            break;
        } else if (env_line_sweep(w, SM_LINE_RWALL, a, b, &q, &line) && jolt_link(w, c->floor_line, true) != line) {
            set_pos2(wp, q);
            if (jolt_project(w, line, SM_LINE_RWALL, wp->posture.pos, NULL, &n)) {
                v->line_type = SM_LINE_RWALL;
                c->rwall_line = line;
                *lr = 2;
                v->anim_frame = 0.0F;
                ssb64_weapon(wp)->rotate.z = rot_of(n);
                return JOLT_STATUS_ACTIVE;
            }
            return JOLT_STATUS_DESTROY;
        }
        break;
    case SM_LINE_LWALL:
    case SM_LINE_RWALL: {
        bool lw = v->line_type == SM_LINE_LWALL;
        s32 wall = lw ? c->lwall_line : c->rwall_line;
        if (*lr == 3) {
            // mpCollisionGetEdgeRightULineID (a left wall) / mpCollisionGetEdgeLeftULineID (a right wall): next
            if (env_line_sweep(w, SM_LINE_FLOOR, a, b, &q, &line) && jolt_link(w, wall, true) != line) {
                set_pos2(wp, q);
                if (jolt_project(w, line, SM_LINE_FLOOR, wp->posture.pos, NULL, &n)) {
                    v->line_type = SM_LINE_FLOOR;
                    c->floor_line = line;
                    *lr = lw ? -1 : +1;
                    v->anim_frame = 0.0F;
                    ssb64_weapon(wp)->rotate.z = rot_of(n);
                    return JOLT_STATUS_ACTIVE;
                }
                return JOLT_STATUS_DESTROY;
            }
            break;
        }
        if (env_line_sweep(w, SM_LINE_CEIL, a, b, &q, &line)) return JOLT_STATUS_DESTROY;
        break;
    }
    default: break;
    }
    ssb64_weapon(wp)->rotate.z = rot_of(v->rotate);
    return JOLT_STATUS_NULL;
}

// ref: wpPikachuThunderJoltGroundCheckDestroy: round a corner onto the next line; a turn of more than 100 degrees
// ends it
static bool jolt_ground_corner(World *w, Entity *wp)
{
    JoltVars *v = JV(wp);
    CollState *c = &wp->coll;
    Vec3 n = v3(0.0F, 0.0F, 0.0F);
    v->anim_frame = 0.0F;   // wpPikachuThunderJoltGroundAddAnim
    s32 line = (v->line_type == SM_LINE_FLOOR) ? c->floor_line : (v->line_type == SM_LINE_LWALL) ? c->lwall_line : c->rwall_line;
    jolt_project(w, line, v->line_type, wp->posture.pos, NULL, &n);
    if (ssb64_vec_angle_diff(n, v->rotate) > JOLT_ROTATE_ANGLE_MAX) {
        jolt_dust(w, wp);
        return true;
    }
    ssb64_weapon(wp)->rotate.z = rot_of(n);
    return false;
}

// ref: wpPikachuThunderJoltGroundProcMap: kept on its line (the distance to it added across); off the line's end,
// onto the line linked there, a wall or a floor round the corner (else, unless crossing onto one, it ends)
static bool jolt_ground_map(World *w, Entity *wp)
{
    JoltVars *v = JV(wp);
    CollState *c = &wp->coll;
    s32 *lr = &wp->posture.facing;
    Vec3 *p = &wp->posture.pos;
    f32 dist;
    s32 line_id, kind;
    switch (v->line_type) {
    case SM_LINE_FLOOR:
        if (env_line_kind(w, c->floor_line) < 0) {   // mpCollisionCheckExistLineID
            jolt_dust(w, wp);
            return true;
        }
        if (jolt_project(w, c->floor_line, SM_LINE_FLOOR, *p, &dist, &v->rotate)) {
            p->y += dist;
            if (jolt_ground_status(w, wp) == JOLT_STATUS_DESTROY) {
                jolt_dust(w, wp);
                return true;
            }
            return false;
        }
        line_id = (*lr == +1) ? env_line_link(w, c->floor_line, true) : (*lr == -1) ? env_line_link(w, c->floor_line, false) : -1;
        if (line_id < 0) {
            if (jolt_ground_status(w, wp) != JOLT_STATUS_ACTIVE) {
                jolt_dust(w, wp);
                return true;
            }
            return false;
        }
        kind = env_line_kind(w, line_id);
        if (kind == SM_LINE_FLOOR && jolt_chain(w)) {   // (another game's floor run, in segments: on along it)
            c->floor_line = line_id;
            if (jolt_project(w, line_id, SM_LINE_FLOOR, *p, &dist, &v->rotate)) {
                p->y += dist;
                if (jolt_ground_status(w, wp) == JOLT_STATUS_DESTROY) {
                    jolt_dust(w, wp);
                    return true;
                }
                return false;
            }
        }
        if (*lr == +1) {
            if (kind == SM_LINE_LWALL) {
                c->lwall_line = line_id;
                v->line_type = kind;
                *lr = 2;
                Vec2 e;
                if (env_line_end(w, line_id, false, &e)) set_pos2(wp, e);   // mpCollisionGetLWallEdgeD
                return jolt_ground_corner(w, wp);
            }
            if (kind == SM_LINE_RWALL) {
                c->rwall_line = line_id;
                v->line_type = kind;
                *lr = 3;
                Vec2 e;
                if (env_line_end(w, line_id, true, &e)) set_pos2(wp, e);    // mpCollisionGetRWallEdgeU
                return jolt_ground_corner(w, wp);
            }
        } else if (kind == SM_LINE_LWALL) {
            c->lwall_line = line_id;
            v->line_type = kind;
            *lr = 3;
            Vec2 e;
            if (env_line_end(w, line_id, true, &e)) set_pos2(wp, e);        // mpCollisionGetLWallEdgeU
            return jolt_ground_corner(w, wp);
        } else if (kind == SM_LINE_RWALL) {
            c->rwall_line = line_id;
            v->line_type = kind;
            *lr = 2;
            Vec2 e;
            if (env_line_end(w, line_id, false, &e)) set_pos2(wp, e);       // mpCollisionGetRWallEdgeD
            return jolt_ground_corner(w, wp);
        }
        if (jolt_ground_status(w, wp) != JOLT_STATUS_ACTIVE) {
            jolt_dust(w, wp);
            return true;
        }
        return false;
    case SM_LINE_LWALL:
    case SM_LINE_RWALL: {
        bool lw = v->line_type == SM_LINE_LWALL;
        s32 wall = lw ? c->lwall_line : c->rwall_line;
        if (env_line_kind(w, wall) < 0) {
            jolt_dust(w, wp);
            return true;
        }
        if (jolt_project(w, wall, v->line_type, *p, &dist, &v->rotate)) {
            p->x += dist;
            if (jolt_ground_status(w, wp) == JOLT_STATUS_DESTROY) {
                jolt_dust(w, wp);
                return true;
            }
            return false;
        }
        // mpCollisionGetEdgeRightU/DLineID (a left wall), ...LeftU/D (a right wall): next up, prev down
        line_id = env_line_link(w, wall, *lr == 2);
        if (line_id < 0) {
            if (jolt_ground_status(w, wp) != JOLT_STATUS_ACTIVE) {
                jolt_dust(w, wp);
                return true;
            }
            return false;
        }
        kind = env_line_kind(w, line_id);
        if (kind == v->line_type && jolt_chain(w)) {   // (another game's wall, in segments: on along it)
            if (lw) c->lwall_line = line_id;
            else c->rwall_line = line_id;
            if (jolt_project(w, line_id, kind, *p, &dist, &v->rotate)) {
                p->x += dist;
                if (jolt_ground_status(w, wp) == JOLT_STATUS_DESTROY) {
                    jolt_dust(w, wp);
                    return true;
                }
                return false;
            }
        }
        if (kind == SM_LINE_FLOOR) {
            // up a left wall onto a floor going right (its left end), down it going left (its right end); a right
            // wall the other way round
            bool up = *lr == 2;
            c->floor_line = line_id;
            v->line_type = kind;
            *lr = (up == lw) ? +1 : -1;
            Vec2 e;
            if (env_line_end(w, line_id, *lr != +1, &e)) set_pos2(wp, e);   // mpCollisionGetFloorEdgeL / R
            return jolt_ground_corner(w, wp);
        }
        if (jolt_ground_status(w, wp) != JOLT_STATUS_ACTIVE) {
            jolt_dust(w, wp);
            return true;
        }
        return false;
    }
    default: return false;
    }
}

// ref: wpPikachuThunderJoltGroundProcUpdate: along its line at 55 (its animation's push: the effect, presentation)
static bool jolt_ground_update(World *w, Entity *wp)
{
    JoltVars *v = JV(wp);
    SSB64Weapon *x = ssb64_weapon(wp);
    v->anim_frame += JOLT_ANIM_SPEED;   // gcPlayAnimAll (wpProcessProcWeaponMain)
    if (v->anim_frame == JOLT_ANIM_PUSH_FRAME) {
        if (ssb64_fx_live(w)) ssb64_fx_at(w, wp, SSB64_EFX_PIKACHU_THUNDER_JOLT, wp->posture.pos, 0, x->rotate.z, 0);
        v->anim_frame = 0.0F;   // wpPikachuThunderJoltGroundAddAnim
    }
    if (--v->lifetime == 0) {
        jolt_dust(w, wp);
        return true;
    }
    Vec3 *vel = &wp->kin.ch[KIN_SELF];
    vel->x = __cosf(x->rotate.z) * JOLT_VEL;   // (cosf: libultra's own, close to __cosf)
    vel->y = __sinf(x->rotate.z) * JOLT_VEL;
    switch (v->line_type) {
    case SM_LINE_FLOOR: vel->x *= (f32)wp->posture.facing; break;
    case SM_LINE_RWALL:
    case SM_LINE_LWALL:
        if (wp->posture.facing == 2 && vel->y < 0.0F) vel->y *= -1.0F;
        if (wp->posture.facing == 3 && vel->y > 0.0F) vel->y *= -1.0F;
        break;
    default: break;
    }
    return false;
}

// ref: wpPikachuThunderJoltGroundProcReflector
static bool jolt_ground_reflector(World *w, Entity *wp)
{
    JV(wp)->lifetime = JOLT_LIFETIME;
    ssb64_weapon_reflector_set_lr(w, wp);
    ssb64_weapon(wp)->rotate.y = (wp->kin.ch[KIN_SELF].x >= 0.0F) ? F_CST_DTOR32(180.0F) : 0.0F;
    ssb64_weapon_vel_set_lr(wp);
    return false;
}

const SSB64WeaponDesc kSSB64WeaponThunderJoltGround = {
    .kind = SSB64_WP_THUNDERJOLTGROUND, .name = "thunder_jolt_ground", .proc_update = jolt_ground_update,
    .proc_map = jolt_ground_map, .proc_hit = jolt_hit, .proc_shield = jolt_hit, .proc_setoff = jolt_hit,
    .proc_reflector = jolt_ground_reflector, .proc_absorb = jolt_hit, .stage_end = true,
};

// ref: wpPikachuThunderJoltGroundMakeWeapon (WEAPON_FLAG_COLLPROJECT | PARENT_WEAPON): on the air jolt's line, its
// life and lines kept; its map runs at once (its result unused), then it faces along its line
static Entity *jolt_ground_make(World *w, Entity *prev, Vec3 pos, s32 line_type)
{
    Entity *wp = ssb64_weapon_make_from_weapon_ex(w, prev, SSB64_WP_THUNDERJOLTGROUND, pos, true);
    if (!wp) return NULL;
    JoltVars *v = JV(wp), *pv = JV(prev);
    SSB64Weapon *x = ssb64_weapon(wp);
    v->line_type = line_type;
    v->lifetime = pv->lifetime;
    wp->coll.floor_line = prev->coll.floor_line;
    wp->coll.lwall_line = prev->coll.lwall_line;
    wp->coll.rwall_line = prev->coll.rwall_line;
    v->anim_frame = 0.0F;   // (gcSetAllAnimSpeed 0.5: JOLT_ANIM_SPEED)
    jolt_ground_map(w, wp);
    switch (v->line_type) {
    case SM_LINE_FLOOR:
        wp->posture.facing = (prev->kin.ch[KIN_SELF].x >= 0.0F) ? +1 : -1;
        x->rotate.y = (wp->posture.facing >= 0) ? F_CST_DTOR32(180.0F) : 0.0F;
        break;
    case SM_LINE_LWALL:
        if (syUtilsArcTan2(v->rotate.y, v->rotate.x) > F_CST_DTOR32(135.0F)) { x->rotate.y = 0.0F; wp->posture.facing = 3; }
        else { x->rotate.y = F_CST_DTOR32(180.0F); wp->posture.facing = 2; }
        break;
    case SM_LINE_RWALL:
        if (syUtilsArcTan2(v->rotate.y, v->rotate.x) > F_CST_DTOR32(45.0F)) { x->rotate.y = 0.0F; wp->posture.facing = 2; }
        else { x->rotate.y = F_CST_DTOR32(180.0F); wp->posture.facing = 3; }
        break;
    default: break;
    }
    if (ssb64_fx_live(w)) ssb64_fx_at(w, wp, SSB64_EFX_PIKACHU_THUNDER_JOLT, wp->posture.pos, 0, x->rotate.z, 0);
    // (wpMainPlayFGM: its electric loop, presentation)
    if (entity_index(w, wp) < entity_index(w, prev)) ssb64_weapon_main(w, wp);   // (it runs later in the game's pass)
    return wp;
}

// ref: wpPikachuThunderJoltAirMakeWeapon (Kirby's copied Thunder Jolt: Pikachu's attributes)
void ssb64_pikachu_jolt_make(World *w, Entity *e, Vec3 pos, Vec3 vel)
{
    const SSB64Char *kc = ssb64_char(w, e);
    Entity *wp = ssb64_weapon_make_attr(w, e, SSB64_WP_THUNDERJOLTAIR, pos, true,
                                        kc->base.kind == 8 ? kc->kirby_attr[SSB64_KATTR_PIKACHU_JOLT_AIR] : 0);
    if (wp) {
        JV(wp)->lifetime = JOLT_LIFETIME;
        wp->kin.ch[KIN_SELF] = vel;
    }
}

// ref: ftPikachuSpecialNProcAccessory: the script's flag 0 throws the jolt down and forward from joint 11
void ssb64_pikachu_n_accessory(World *w, Entity *e)
{
    if (FLAG(e, 0) == 0) return;
    FLAG(e, 0) = 0;
    SSB64Ext *x = ssb64_ext(e);
    Vec3 pos = ssb64_skel_point(&ssb64_char(w, e)->skel, &x->tree, e->pose.bone, e->posture.pos, e->posture.rot,
                                JOLT_SPAWN_JOINT, v3(0.0F, 0.0F, 0.0F));
    ssb64_pikachu_jolt_make(w, e, pos, v3(__cosf(JOLT_SPAWN_ANGLE) * JOLT_SPAWN_VEL * (f32)LR(e), __sinf(JOLT_SPAWN_ANGLE) * JOLT_SPAWN_VEL, 0.0F));
    ssb64_fx_colanim(w, e, JOLT_COLANIM, 0);
}

// ref: ftPikachuSpecialNProcMap / ftPikachuSpecialAirNProcMap (+ their switches, which keep the accessory)
static void n_map(World *w, Entity *e)
{
    if (ssb64s_map_on_edge(w, e)) return;
    ssb64s_set_air(e);
    ssb64_set_status(w, e, PIKACHU_SPECIALAIRN, S64_ANIM_FRAME(e), 1.0F, PF_N);
    ssb64s_clamp_air_x_max(w, e);
    ssb64_ext(e)->proc_accessory = SSB64_PROC_ACCESSORY_PIKACHU_N;
}
static void air_n_map(World *w, Entity *e)
{
    if (!(ssb64_env_air(w, e, 0) & SM_ENV_LANDED)) return;
    ssb64s_set_ground(e);
    ssb64_set_status(w, e, PIKACHU_SPECIALN, S64_ANIM_FRAME(e), 1.0F, PF_N);
    ssb64_ext(e)->proc_accessory = SSB64_PROC_ACCESSORY_PIKACHU_N;
}

// ref: ftPikachuSpecialNSetStatus / ftPikachuSpecialAirNSetStatus (+ InitStatusVars)
static void n_set(World *w, Entity *e, s32 status)
{
    ssb64_set_status(w, e, status, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    ssb64_play_anim_events(w, e);
    FLAG(e, 0) = 0;
    ssb64_ext(e)->proc_accessory = SSB64_PROC_ACCESSORY_PIKACHU_N;
}

// --- special LW: Thunder (ref: ftpikachuspeciallw.c; wppikachuthunder.c) ---------------------------

// ref: ftpikachu.h FTPIKACHU_THUNDER_*, wpvars.h WPPIKACHUTHUNDER_*
#define THUNDER_SPAWN_JOINT 11
#define THUNDER_SPAWN_OFF_Y 500.0F
#define THUNDER_VEL_Y (-450.0F)
#define THUNDER_COLL_OFF_Y 225.0F
#define THUNDER_COLLIDE_X 200.0F
#define THUNDER_COLLIDE_Y 800.0F
#define THUNDER_HIT_GRAVITY 0.5F
#define THUNDER_HITVEL_Y 20.0F
#define THUNDER_SPAWN_LIFETIME 40
#define THUNDER_TRAIL_LIFETIME 10
#define THUNDER_EXPIRE 6
#define THUNDER_SCALE 0.5F
enum { THUNDER_ACTIVE, THUNDER_COLLIDE, THUNDER_DESTROY };   // nWPPikachuThunderStatus*

enum {
    PIKACHU_SPECIALLWSTART = 224, PIKACHU_SPECIALLWLOOP, PIKACHU_SPECIALLWHIT, PIKACHU_SPECIALLWEND,
    PIKACHU_SPECIALAIRLWSTART, PIKACHU_SPECIALAIRLWLOOP, PIKACHU_SPECIALAIRLWHIT, PIKACHU_SPECIALAIRLWEND,
};
// FTPIKACHU_SPECIALLW*_STATUS_FLAGS (TEXTUREPART and RUMBLE are presentation)
#define PF_LWSTART (SSB64_PRESERVE_HITSTATUS | SSB64_PRESERVE_EFFECT | SSB64_PRESERVE_COLANIM)
#define PF_LWLOOP (PF_LWSTART | SSB64_PRESERVE_HIT)
#define PF_LWHIT PF_LWLOOP
#define PF_LWEND PF_LWSTART

// ref: ftpikachu.h ftPikachuSpecialLwStatusVars (thunder_gobj)
typedef struct PikachuLwVars { EntityHandle thunder; } PikachuLwVars;
#define LWV(e) S64_VARS(e, PikachuLwVars)
#define DESTROYED(e) (S64_PASSIVE(e)->pikachu.is_thunder_destroy)

// ref: wpvars.h WPPikachuThunderVars (+ WPStruct.lifetime)
typedef struct ThunderVars { s32 state, lifetime; } ThunderVars;
#define TV(wp) ((ThunderVars *)ssb64_weapon(wp)->vars)
_Static_assert(sizeof(ThunderVars) <= sizeof(((SSB64Weapon *)0)->vars), "weapon vars");

// ref: wpPikachuThunderHeadSetDestroy: the owner learns its bolt is gone (unless the bolt was told to go)
static void thunder_set_destroy(World *w, Entity *wp)
{
    if (TV(wp)->state & THUNDER_DESTROY) return;
    Entity *fp = article_owner(w, wp);
    if (fp && fp->fighter.port == ssb64_weapon(wp)->player) DESTROYED(fp) |= 1;
}

// ref: wpPikachuThunderHeadMakeTrailEffect: 3 and -1 are the trail's effect (presentation), anything else a
// trail segment, the bolt's hitbox
static void thunder_trail(World *w, Entity *wp, s32 what)
{
    Vec3 pos = v3(wp->posture.pos.x, wp->posture.pos.y, 0.0F);
    if (what == 3 || what == -1) {
        if (ssb64_fx_live(w))
            ssb64_fx_at(w, wp, SSB64_EFX_PIKACHU_THUNDER_TRAIL, pos, 0, (what == 3) ? 10.0F : 6.0F, (what == 3) ? 3 : 0);
        return;
    }
    // ref: wpPikachuThunderTrailMakeWeapon: the segment shares the head's group and takes its records
    Entity *t = ssb64_weapon_make_from_weapon(w, wp, SSB64_WP_THUNDERTRAIL, pos);
    if (!t) return;
    SSB64Weapon *tx = ssb64_weapon(t);
    TV(t)->lifetime = THUNDER_TRAIL_LIFETIME;
    tx->group_id = ssb64_weapon(wp)->group_id;
    memcpy(t->hit.hb[0].rec, wp->hit.hb[0].rec, sizeof t->hit.hb[0].rec);
    tx->scale = v3(THUNDER_SCALE, THUNDER_SCALE, THUNDER_SCALE);
    if (entity_index(w, t) < entity_index(w, wp)) ssb64_weapon_main(w, t);   // (it runs later in the game's pass)
}

// ref: wpPikachuThunderHeadProcUpdate: the head leaves a segment each frame until it meets Pikachu or its
// 40 frames run out
static bool head_update(World *w, Entity *wp)
{
    ThunderVars *v = TV(wp);
    if (v->state == THUNDER_COLLIDE) {
        thunder_trail(w, wp, 3);
        return true;
    }
    if (--v->lifetime == 0) {   // wpMainDecLifeCheckExpire
        if (ssb64_fx_live(w)) ssb64_fx_at(w, wp, SSB64_EFX_DUST_EXPAND_SMALL, wp->posture.pos, 0, 1.0F, 0);
        thunder_set_destroy(w, wp);
        thunder_trail(w, wp, 3);
        return true;
    }
    thunder_trail(w, wp, 0);
    return false;
}

// ref: wpPikachuThunderHeadProcMap (wpMapTestAllCheckCollEnd): the stage ends it
static bool head_map(World *w, Entity *wp)
{
    u32 ev = env_air(w, wp, SM_AIR_PROJECT);
    bool end = (ev & (SM_ENV_LANDED | SM_ENV_HIT_WALL | SM_ENV_HIT_CEIL)) ||
               (wp->coll.mask_curr & (SM_COLL_FLOOR | SM_COLL_CEIL | SM_COLL_LWALL | SM_COLL_RWALL));
    if (!end) return false;
    thunder_set_destroy(w, wp);
    if (ssb64_fx_live(w)) {
        ssb64_fx_at(w, wp, SSB64_EFX_QUAKE, wp->posture.pos, 0, 0.0F, 1);
        ssb64_fx_at(w, wp, SSB64_EFX_SPARKLE_WHITE, wp->posture.pos, 0, 0.0F, 0);
    }
    return true;
}

// ref: wpPikachuThunderHeadProcDead
static bool head_dead(World *w, Entity *wp)
{
    thunder_set_destroy(w, wp);
    return true;
}

const SSB64WeaponDesc kSSB64WeaponThunderHead = {
    .kind = SSB64_WP_THUNDERHEAD, .name = "thunder_head", .proc_update = head_update, .proc_map = head_map,
    .stage_end = true, .proc_dead = head_dead,
};

// ref: wpPikachuThunderTrailProcUpdate: a segment lasts until its lifetime drops under 6 (its texture's
// random pick is presentation, divergences ssb64.vfx.rng)
static bool trail_update(World *w, Entity *wp)
{
    ThunderVars *v = TV(wp);
    if (--v->lifetime == 0) return true;
    if (v->lifetime < THUNDER_EXPIRE) {
        thunder_trail(w, wp, -1);
        return true;
    }
    return false;
}

// ref: wpPikachuThunderTrailProcHit (also its proc_shield, proc_setoff and proc_absorb): it carries on
static bool trail_hit(World *w, Entity *wp)
{
    if (ssb64_fx_live(w)) ssb64_fx_at(w, wp, SSB64_EFX_IMPACT_SHOCK, wp->posture.pos, 0, 0.0F, ssb64_weapon(wp)->damage);
    return false;
}

const SSB64WeaponDesc kSSB64WeaponThunderTrail = {
    .kind = SSB64_WP_THUNDERTRAIL, .name = "thunder_trail", .proc_update = trail_update, .proc_hit = trail_hit,
    .proc_shield = trail_hit, .proc_setoff = trail_hit, .proc_absorb = trail_hit, .pierce = true,
};

// ref: ftPikachuSpecialLwMakeThunder / wpPikachuThunderHeadMakeWeapon: the bolt's head starts 500 under the
// top of the map, over joint 11, falling 450 a frame; it has no hitbox of its own
static void make_thunder(World *w, Entity *e)
{
    SSB64Ext *x = ssb64_ext(e);
    Vec3 pos = ssb64_skel_point(&ssb64_char(w, e)->skel, &x->tree, e->pose.bone, e->posture.pos, e->posture.rot,
                                THUNDER_SPAWN_JOINT, v3(0.0F, 0.0F, 0.0F));
    pos.y = world_stage(w)->blast.top - THUNDER_SPAWN_OFF_Y;
    Entity *wp = ssb64_weapon_make_ex(w, e, SSB64_WP_THUNDERHEAD, pos, false);
    LWV(e)->thunder = wp ? entity_handle(w, wp) : SM_NO_ENTITY;
    if (!wp) return;
    SSB64Weapon *wx = ssb64_weapon(wp);
    TV(wp)->lifetime = THUNDER_SPAWN_LIFETIME;
    wp->kin.ch[KIN_SELF] = v3(0.0F, THUNDER_VEL_Y, 0.0F);
    wx->attack_state = 0;   // nGMAttackStateOff
    ssb64_weapon_update_hit_positions(wp);
    TV(wp)->state = THUNDER_ACTIVE;
    wx->group_id = ssb64_weapon_group_id(w);
    wx->scale = v3(THUNDER_SCALE, THUNDER_SCALE, THUNDER_SCALE);
}

// ref: ftPikachuSpecialLwStartUpdateThunder: the script's flag 0 makes the bolt
static void lw_start_update(World *w, Entity *e)
{
    if (FLAG(e, 0) != 0) make_thunder(w, e);
    if (S64_ANIM_FRAME(e) <= 0.0F) lw_loop_set(w, e, PIKACHU_SPECIALLWLOOP);
}
static void air_lw_start_update(World *w, Entity *e)
{
    if (FLAG(e, 0) != 0) make_thunder(w, e);
    if (S64_ANIM_FRAME(e) <= 0.0F) lw_loop_set(w, e, PIKACHU_SPECIALAIRLWLOOP);
}

// ref: ftPikachuSpecialLwCheckCollideThunder: the bolt's head (225 up) within 200 across and 800 up or down of
// Pikachu strikes him (the head ends next)
static bool lw_check_collide(World *w, Entity *e)
{
    PikachuLwVars *v = LWV(e);
    if (v->thunder == SM_NO_ENTITY) DESTROYED(e) |= 1;
    if (DESTROYED(e) & 1) return false;
    Entity *wp = world_entity(w, v->thunder);
    if (!wp) return false;   // (gone without telling: the game would read a freed weapon)
    f32 dx = e->posture.pos.x - wp->posture.pos.x;
    if (dx < 0.0F) dx = -dx;
    if (dx < THUNDER_COLLIDE_X) {
        f32 dy = e->posture.pos.y - (wp->posture.pos.y + THUNDER_COLL_OFF_Y);
        if (dy < 0.0F) dy = -dy;
        if (dy < THUNDER_COLLIDE_Y) {
            TV(wp)->state = THUNDER_COLLIDE;
            return true;
        }
    }
    return false;
}

// ref: ftPikachuSpecialLwLoopProcUpdate / ftPikachuSpecialAirLwLoopProcUpdate
static void lw_loop_update(World *w, Entity *e)
{
    if (lw_check_collide(w, e)) lw_hit_set(w, e, PIKACHU_SPECIALLWHIT);
    else if ((DESTROYED(e) & 1) || (FLAG(e, 1) != 0)) lw_end_set(w, e, PIKACHU_SPECIALLWEND);
}
static void air_lw_loop_update(World *w, Entity *e)
{
    if (lw_check_collide(w, e)) lw_hit_set(w, e, PIKACHU_SPECIALAIRLWHIT);
    else if ((DESTROYED(e) & 1) || (FLAG(e, 1) != 0)) lw_end_set(w, e, PIKACHU_SPECIALAIRLWEND);
}

// ref: ftPikachuSpecialLwLoopSetStatus / ...Air (ftPikachuSpecialLwLoopUpdateThunder): without flag 0 the start
// made no bolt, so the loop makes it. (Its proc_damage, which would tell the bolt to go, is set before
// ftMainSetStatus clears it: it never runs.)
static void lw_loop_set(World *w, Entity *e, s32 status)
{
    if (FLAG(e, 0) == 0) make_thunder(w, e);
    FLAG(e, 0) = 0;
    ssb64_set_status(w, e, status, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    ssb64_play_anim_events(w, e);
}

// ref: ftPikachuSpecialLwHitProcUpdate / ftPikachuSpecialAirLwHitProcUpdate
static void lw_hit_update(World *w, Entity *e) { if (FLAG(e, 1) != 0) lw_end_set(w, e, PIKACHU_SPECIALLWEND); }
static void air_lw_hit_update(World *w, Entity *e) { if (FLAG(e, 1) != 0) lw_end_set(w, e, PIKACHU_SPECIALAIRLWEND); }

// ref: ftPikachuSpecialAirLwHitProcPhysics
static void air_lw_hit_physics(World *w, Entity *e)
{
    ssb64s_gravity(e, THUNDER_HIT_GRAVITY, ATTR(w, e, tvel_base));
    if (!ssb64s_air_x_dec(e, ATTR(w, e, air_speed_max_x))) ssb64s_air_x_friction(e, ATTR(w, e, air_friction));
}

// ref: ftPikachuSpecialLwHitSetStatus / ftPikachuSpecialAirLwHitSetStatus: struck, he rises a little in the air
static void lw_hit_set(World *w, Entity *e, s32 status)
{
    ssb64_set_status(w, e, status, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    ssb64_play_anim_events(w, e);
    FLAG(e, 1) = 0;
    if (status == PIKACHU_SPECIALAIRLWHIT) S64_VEL_AIR(e).y = THUNDER_HITVEL_Y;
}

// ref: ftPikachuSpecialLwEndSetStatus / ftPikachuSpecialAirLwEndSetStatus
static void lw_end_set(World *w, Entity *e, s32 status)
{
    ssb64_set_status(w, e, status, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    ssb64_play_anim_events(w, e);
}

// ref: ftPikachuSpecialAirLwEndProcUpdate
static void air_lw_end_update(World *w, Entity *e) { if (S64_ANIM_FRAME(e) <= 0.0F) ssb64s_fall_set(w, e); }

// The ground statuses stop at an edge (mpCommonProcFighterOnEdge) and go to their air twins when the floor
// goes; the air ones land into their ground twins (mpCommonProcFighterLanding), keeping the frame.
static void lw_to_air(World *w, Entity *e, s32 status, u32 pf)
{
    if (ssb64s_map_on_edge(w, e)) return;
    ssb64s_set_air(e);
    ssb64_set_status(w, e, status, S64_ANIM_FRAME(e), 1.0F, pf);
    ssb64s_clamp_air_x_max(w, e);
}
static void lw_to_ground(World *w, Entity *e, s32 status, u32 pf)
{
    if (!(ssb64_env_air(w, e, 0) & SM_ENV_LANDED)) return;
    ssb64s_set_ground(e);
    ssb64_set_status(w, e, status, S64_ANIM_FRAME(e), 1.0F, pf);
}
static void lw_start_map(World *w, Entity *e) { lw_to_air(w, e, PIKACHU_SPECIALAIRLWSTART, PF_LWSTART); }
static void air_lw_start_map(World *w, Entity *e) { lw_to_ground(w, e, PIKACHU_SPECIALLWSTART, PF_LWSTART); }
static void lw_loop_map(World *w, Entity *e) { lw_to_air(w, e, PIKACHU_SPECIALAIRLWLOOP, PF_LWLOOP); }
static void air_lw_loop_map(World *w, Entity *e) { lw_to_ground(w, e, PIKACHU_SPECIALLWLOOP, PF_LWLOOP); }
static void lw_hit_map(World *w, Entity *e) { lw_to_air(w, e, PIKACHU_SPECIALAIRLWHIT, PF_LWHIT); }
static void air_lw_hit_map(World *w, Entity *e) { lw_to_ground(w, e, PIKACHU_SPECIALLWHIT, PF_LWHIT); }
static void lw_end_map(World *w, Entity *e) { lw_to_air(w, e, PIKACHU_SPECIALAIRLWEND, PF_LWEND); }
static void air_lw_end_map(World *w, Entity *e) { lw_to_ground(w, e, PIKACHU_SPECIALLWEND, PF_LWEND); }

// ref: ftPikachuSpecialLwStartSetStatus / ftPikachuSpecialAirLwStartSetStatus (+ InitStatusVars)
static void lw_start_set(World *w, Entity *e, s32 status)
{
    ssb64_set_status(w, e, status, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    ssb64_play_anim_events(w, e);
    FLAG(e, 1) = 0;
    FLAG(e, 0) = 0;
    DESTROYED(e) = 0;
}

// --- the table (ref: ftpikachustatus.h dFTPikachuSpecialStatusDescs) ----------------------------
#define S(id, name, upd, intr, phys, map) [id - SSB64_ST_SPECIALSTART] = { name, id, -1, upd, intr, phys, map }
static const StateDef kPikachuStates[] = {
    S(PIKACHU_SPECIALN, "SpecialN", ssb64s_anim_end_wait, NULL, ssb64s_phys_ground_friction, n_map),
    S(PIKACHU_SPECIALAIRN, "SpecialAirN", ssb64s_anim_end_fall, NULL, ssb64s_phys_air_friction, air_n_map),
    S(PIKACHU_SPECIALLWSTART, "SpecialLwStart", lw_start_update, NULL, ssb64s_phys_ground_friction, lw_start_map),
    S(PIKACHU_SPECIALLWLOOP, "SpecialLwLoop", lw_loop_update, NULL, ssb64s_phys_ground_friction, lw_loop_map),
    S(PIKACHU_SPECIALLWHIT, "SpecialLwHit", lw_hit_update, NULL, ssb64s_phys_ground_friction, lw_hit_map),
    S(PIKACHU_SPECIALLWEND, "SpecialLwEnd", ssb64s_anim_end_wait, NULL, ssb64s_phys_ground_friction, lw_end_map),
    S(PIKACHU_SPECIALAIRLWSTART, "SpecialAirLwStart", air_lw_start_update, NULL, ssb64s_phys_air_friction, air_lw_start_map),
    S(PIKACHU_SPECIALAIRLWLOOP, "SpecialAirLwLoop", air_lw_loop_update, NULL, ssb64s_phys_air_friction, air_lw_loop_map),
    S(PIKACHU_SPECIALAIRLWHIT, "SpecialAirLwHit", air_lw_hit_update, NULL, air_lw_hit_physics, air_lw_hit_map),
    S(PIKACHU_SPECIALAIRLWEND, "SpecialAirLwEnd", air_lw_end_update, NULL, ssb64s_phys_air_friction, air_lw_end_map),
    S(PIKACHU_SPECIALHISTART, "SpecialHiStart", start_update, NULL, ssb64s_phys_ground_friction, start_map),
    S(PIKACHU_SPECIALHI, "SpecialHi", zip_update, NULL, zip_physics, zip_map),
    S(PIKACHU_SPECIALHIEND, "SpecialHiEnd", end_update, NULL, end_physics, end_map),
    S(PIKACHU_SPECIALAIRHISTART, "SpecialAirHiStart", air_start_update, NULL, air_start_physics, air_start_map),
    S(PIKACHU_SPECIALAIRHI, "SpecialAirHi", air_zip_update, NULL, air_zip_physics, air_zip_map),
    S(PIKACHU_SPECIALAIRHIEND, "SpecialAirHiEnd", air_end_update, NULL, air_end_physics, air_end_map),
};

const StateDef *ssb64_pikachu_state(s32 status)
{
    s32 k = status - SSB64_ST_SPECIALSTART;
    if (k < 0 || k >= SM_ARRAY_COUNT(kPikachuStates) || !kPikachuStates[k].name) return NULL;
    return &kPikachuStates[k];
}

// The common special gates' per-fighter entries (ref: dFTCommonSpecial*StatusList[nFTKindPikachu]).
bool ssb64_pikachu_special(World *w, Entity *e, s32 which, bool enter)
{
    switch (which) {
    case SSB64_SPECIAL_HI: if (enter) start_set(w, e, PIKACHU_SPECIALHISTART); return true;
    case SSB64_SPECIAL_AIR_HI: if (enter) start_set(w, e, PIKACHU_SPECIALAIRHISTART); return true;
    case SSB64_SPECIAL_LW: if (enter) lw_start_set(w, e, PIKACHU_SPECIALLWSTART); return true;
    case SSB64_SPECIAL_AIR_LW: if (enter) lw_start_set(w, e, PIKACHU_SPECIALAIRLWSTART); return true;
    case SSB64_SPECIAL_N: if (enter) n_set(w, e, PIKACHU_SPECIALN); return true;
    case SSB64_SPECIAL_AIR_N: if (enter) n_set(w, e, PIKACHU_SPECIALAIRN); return true;
    default: return false;
    }
}
