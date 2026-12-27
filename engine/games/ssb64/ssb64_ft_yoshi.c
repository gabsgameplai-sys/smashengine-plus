// ssb64_ft_yoshi.c — Yoshi's own special statuses and weapons: the Egg Throw (special HI: the egg in his hand,
// charged by holding B, thrown along an arc the stick aims, spinning until it bursts), the Yoshi Bomb (special LW:
// the hop, the held drop, the landing that sends two stars out) and the Egg Lay (special N: the tongue, the
// victim caught in an egg).
// ref: src/ft/ftchar/ftyoshi/ftyoshispecialn.c, ftyoshispecialhi.c, ftyoshispeciallw.c, ftyoshi.h, ftyoshistatus.h;
//      src/wp/wpyoshi/wpyoshieggthrow.c, wpyoshistar.c; src/ft/ftcommon/ftcommoncaptureyoshi.c
#include "ssb64_effect.h"
#include "ssb64_env.h"
#include "ssb64_math.h"
#include "ssb64_states.h"
#include "ssb64_weapon.h"

enum {
    YOSHI_SPECIALHI = 222, YOSHI_SPECIALAIRHI, YOSHI_SPECIALLWSTART, YOSHI_SPECIALLWLANDING, YOSHI_SPECIALAIRLWSTART,
    YOSHI_SPECIALAIRLWLOOP, YOSHI_SPECIALN, YOSHI_SPECIALNCATCH, YOSHI_SPECIALNRELEASE, YOSHI_SPECIALAIRN,
    YOSHI_SPECIALAIRNCATCH, YOSHI_SPECIALAIRNRELEASE,
};
// ref: ftyoshi.h FTYOSHI_*
#define EGGTHROW_JOINT SSB64_JOINT_YROTN
#define BOMB_STAR_JOINT 0
#define BOMB_VEL_X_CLAMP 30.0F
#define BOMB_VEL_Y_CLAMP (-150.0F)
// ref: wpvars.h WPEGGTHROW_*, WPYOSHISTAR_* (US)
#define EGG_LIFETIME 50
#define EGG_EXPLODE_LIFETIME 10
#define EGG_EXPLODE_SIZE 340.0F
#define EGG_TRAJECTORY_DIV 65.0F
#define EGG_TRAJECTORY_SUB_FORWARD F_CLC_DTOR32(73.0F)
#define EGG_TRAJECTORY_SUB_BEHIND F_CLC_DTOR32(107.0F)
#define EGG_ANGLE_MUL F_CLC_DTOR32(20.0F)
#define EGG_ANGLE_CLAMP F_CLC_DTOR32(6.0F)
#define EGG_VEL_ADD 50.0F
#define EGG_VEL_FORCE_MUL 2.3F
#define EGG_ANGLE_FORCE_MUL (-2.1F)
#define EGG_ANGLE_ADD (-1.5F)
#define EGG_GRAVITY 2.7F
#define EGG_TVEL 120.0F
#define STAR_LIFETIME 16
#define STAR_LIFETIME_SCALE_MUL 0.175F
#define STAR_LIFETIME_SCALE_ADD 0.3F
#define STAR_ROTATE_SPEED 0.24F
#define STAR_VEL_CLAMP 1.8F
#define STAR_ANGLE F_CLC_DTOR32(30.0F)
#define STAR_VEL 30.0F
#define STAR_OFF_X 300.0F
// (the decomp's WPYOSHISTAR_OFF_Y is 20; the traced stars of the US ROM start 100 over TopN: claim ssb64.yoshi.star-offset)
#define STAR_OFF_Y 100.0F

#define LR(e) S64_LR(e)
#define FLAG(e, i) S64_FLAG(e, i)
// the statuses' preserve flags (FTSTATUS_PRESERVE_MODELPART is presentation)
#define PF_EGG SSB64_PRESERVE_EFFECT

// --- the Egg Throw weapon (ref: wpyoshieggthrow.c) -------------------------------------------------------

// ref: wpvars.h wpYoshiWeaponVarsEggThrow (+ WPStruct.lifetime)
typedef struct EggVars { s8 is_spin, is_throw, stick_range, lr; s16 throw_force; s16 _pad; f32 angle; s32 lifetime; } EggVars;
static EggVars *EV(Entity *wp) { return (EggVars *)ssb64_weapon(wp)->vars; }
_Static_assert(sizeof(EggVars) <= sizeof(((SSB64Weapon *)0)->vars), "weapon vars");

static void egg_fx(World *w, Entity *wp, bool stage)
{
    if (!ssb64_fx_live(w)) return;
    if (stage) ssb64_fx_at(w, wp, SSB64_EFX_QUAKE, wp->posture.pos, 0, 0.0F, 2);
    ssb64_fx_at(w, wp, SSB64_EFX_YOSHI_EGG_EXPLODE, wp->posture.pos, 0, 0.0F, 0);
    ssb64_fx_at(w, wp, SSB64_EFX_EGG_BREAK, wp->posture.pos, 0, 0.0F, 0);
    if (stage) ssb64_fx_at(w, wp, SSB64_EFX_DUST_EXPAND_SMALL, wp->posture.pos, 0, 1.0F, 0);
}

// ref: wpYoshiEggExplodeProcUpdate
static bool egg_explode_update(World *w, Entity *wp)
{
    (void)w;
    return --EV(wp)->lifetime == 0;
}

// ref: wpYoshiEggHitInitVars (the egg lands or is hit) / wpYoshiEggExpireInitVars (its time is up): the same weapon,
// now a stationary burst of 340 that nothing reflects; every proc but the update is NULL
static void egg_burst(Entity *wp, bool from_hit)
{
    SSB64Weapon *x = ssb64_weapon(wp);
    EV(wp)->lifetime = EGG_EXPLODE_LIFETIME;
    x->can_reflect = 0;
    wp->art.flags &= ~SM_ARTF_REFLECTABLE;
    if (from_hit) {
        x->can_hop = 0;
        wp->art.flags &= ~SM_ARTF_SHIELD_BOUNCE;
    } else {
        x->can_shield = 0;
        wp->art.flags &= ~SM_ARTF_SHIELDABLE;
    }
    wp->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
    x->size = EGG_EXPLODE_SIZE;
    x->phase = 1;
    wp->art.flags &= ~SM_ARTF_STAGE_END;
}

// ref: wpYoshiEggThrowInitVars: the arc from how long B was held and the stick's x when it left his hand
static void egg_init_vars(Entity *wp)
{
    SSB64Weapon *x = ssb64_weapon(wp);
    EggVars *v = EV(wp);
    f32 abs_stick = (v->stick_range < 0) ? (f32)-v->stick_range : (f32)v->stick_range;
    f32 angle = abs_stick / EGG_TRAJECTORY_DIV;
    if (angle > 1.0F) angle = 1.0F;
    angle *= EGG_ANGLE_MUL;
    if (angle < EGG_ANGLE_CLAMP) angle = 0.0F;
    angle *= ((v->stick_range < 0) ? -1 : +1);
    angle = (v->lr > 0) ? (EGG_TRAJECTORY_SUB_FORWARD - angle) : (EGG_TRAJECTORY_SUB_BEHIND - angle);
    f32 speed = ((f32)v->throw_force * EGG_VEL_FORCE_MUL) + EGG_VEL_ADD;
    wp->kin.ch[KIN_SELF].y = __sinf(angle) * speed;
    wp->kin.ch[KIN_SELF].x = __cosf(angle) * speed;
    v->angle = F_CLC_DTOR32(((f32)v->throw_force * EGG_ANGLE_FORCE_MUL) + EGG_ANGLE_ADD);
    wp->posture.pos.z = 0.0F;
    x->attack_state = 1;   // nGMAttackStateNew
    ssb64_weapon_update_hit_positions(wp);
}

// ref: wpYoshiEggThrowProcUpdate: the held egg waits; a thrown one spins under gravity until its 50 frames are up
static bool egg_update(World *w, Entity *wp)
{
    EggVars *v = EV(wp);
    if (v->is_spin) {
        if (--v->lifetime == 0) {   // wpMainDecLifeCheckExpire
            egg_fx(w, wp, false);
            egg_burst(wp, false);
            return false;
        }
        ssb64_weapon(wp)->rotate.z += v->angle;
        Vec3 *vel = &wp->kin.ch[KIN_SELF];
        vel->y -= EGG_GRAVITY;   // wpMainApplyGravityClampTVel
        f32 mag = ssb64_sqrtf((vel->x * vel->x) + (vel->y * vel->y));
        if (mag > EGG_TVEL) {
            vel->x = (vel->x / mag) * EGG_TVEL;
            vel->y = (vel->y / mag) * EGG_TVEL;
        }
        return false;
    }
    if (v->is_throw) {
        v->is_spin = 1;
        egg_init_vars(wp);
    }
    return false;
}

// ref: wpYoshiEggThrowProcMap: a spinning egg that meets the stage bursts there
static bool egg_map(World *w, Entity *wp)
{
    if (!EV(wp)->is_spin) return false;
    u32 ev = env_air(w, wp, SM_AIR_PROJECT);
    bool end = (ev & (SM_ENV_LANDED | SM_ENV_HIT_WALL | SM_ENV_HIT_CEIL)) ||
               (wp->coll.mask_curr & (SM_COLL_FLOOR | SM_COLL_CEIL | SM_COLL_LWALL | SM_COLL_RWALL));
    if (end) {
        egg_fx(w, wp, true);
        egg_burst(wp, true);
    }
    return false;
}

// ref: wpYoshiEggThrowProcHit (also its proc_shield and proc_setoff): the egg bursts where it is
static bool egg_hit(World *w, Entity *wp)
{
    egg_fx(w, wp, false);
    egg_burst(wp, true);
    return false;
}

// ref: wpYoshiEggThrowProcHop: off a shield by twice the contact angle
static bool egg_hop(World *w, Entity *wp)
{
    (void)w;
    SSB64Weapon *x = ssb64_weapon(wp);
    wp->kin.ch[KIN_SELF] = ssb64_rotate_about(wp->kin.ch[KIN_SELF], x->shield_collide_dir, x->shield_collide_angle * 2);
    x->rotate.y = (wp->kin.ch[KIN_SELF].x >= 0.0F) ? F_CST_DTOR32(90.0F) : F_CST_DTOR32(-90.0F);   // wpMainVelSetModelPitch
    return false;
}

// ref: wpYoshiEggThrowProcReflector: the lifetime starts over
static bool egg_reflector(World *w, Entity *wp)
{
    EV(wp)->lifetime = EGG_LIFETIME;
    ssb64_weapon_reflector_set_lr(w, wp);
    ssb64_weapon(wp)->rotate.y = (wp->kin.ch[KIN_SELF].x >= 0.0F) ? F_CST_DTOR32(90.0F) : F_CST_DTOR32(-90.0F);
    return false;
}

// ref: wpYoshiEggThrowProcDead: an unthrown egg is never lost past the map's edge
static bool egg_dead(World *w, Entity *wp)
{
    (void)w;
    return EV(wp)->is_throw != 0;
}

const SSB64WeaponDesc kSSB64WeaponEggThrow = {
    .kind = SSB64_WP_EGGTHROW, .name = "egg_throw",
    .proc_update = egg_update, .proc_map = egg_map, .proc_hit = egg_hit, .proc_shield = egg_hit,
    .proc_hop = egg_hop, .proc_setoff = egg_hit, .proc_reflector = egg_reflector, .proc_absorb = NULL,
    .pierce = false, .stage_end = false, .proc_dead = egg_dead,
};
// the burst (ref: the Init* functions set every proc but update to NULL)
const SSB64WeaponDesc kSSB64WeaponEggBurst = {
    .kind = SSB64_WP_EGGTHROW, .name = "egg_throw", .proc_update = egg_explode_update, .pierce = false, .stage_end = false,
};

// --- the Yoshi Bomb's stars (ref: wpyoshistar.c) ------------------------------------------------------------

// ref: wptypes.h (+ WPStruct.lifetime)
typedef struct StarVars { s32 lifetime; } StarVars;
static StarVars *SV(Entity *wp) { return (StarVars *)ssb64_weapon(wp)->vars; }

static void star_fx(World *w, Entity *wp)
{
    if (ssb64_fx_live(w)) ssb64_fx_at(w, wp, SSB64_EFX_SPARKLE_WHITE, wp->posture.pos, 0, 0.0F, 0);
}

// ref: wpYoshiStarGetScale
static f32 star_scale(s32 lifetime)
{
    f32 scale = ((f32)lifetime * STAR_LIFETIME_SCALE_MUL) + STAR_LIFETIME_SCALE_ADD;
    return (scale > 1.0F) ? 1.0F : scale;
}

// ref: wpYoshiStarProcUpdate: shrinking, spinning, slowing by 1.8 a frame
static bool star_update(World *w, Entity *wp)
{
    SSB64Weapon *x = ssb64_weapon(wp);
    if (--SV(wp)->lifetime == 0) {   // wpMainDecLifeCheckExpire
        if (ssb64_fx_live(w)) ssb64_fx_at(w, wp, SSB64_EFX_DUST_EXPAND_SMALL, wp->posture.pos, 0, 1.0F, 0);
        return true;
    }
    f32 scale = star_scale(SV(wp)->lifetime);
    x->scale.x = scale;
    x->scale.y = scale;
    x->rotate.z += STAR_ROTATE_SPEED * (f32)wp->posture.facing;
    Vec3 *vel = &wp->kin.ch[KIN_SELF];
    f32 vel_sqrt = ssb64_sqrtf((vel->x * vel->x) + (vel->y * vel->y));
    if (vel_sqrt > 0.0F) {
        f32 vel_mul = (vel_sqrt < STAR_VEL_CLAMP) ? 0.0F : (vel_sqrt - STAR_VEL_CLAMP);
        vel->x = (vel->x * vel_mul) / vel_sqrt;
        vel->y = (vel->y * vel_mul) / vel_sqrt;
    }
    return false;
}

// ref: wpYoshiStarProcMap: nothing (the star passes through the stage)
static bool star_map(World *w, Entity *wp) { (void)w, (void)wp; return false; }

// ref: wpYoshiStarProcHit: the star is spent when it hurt someone
static bool star_hit(World *w, Entity *wp)
{
    star_fx(w, wp);
    return ssb64_weapon(wp)->hit_normal_damage != 0;
}

// ref: wpYoshiStarProcShield (also its proc_absorb)
static bool star_shield(World *w, Entity *wp)
{
    star_fx(w, wp);
    return true;
}

// ref: wpYoshiStarProcHop
static bool star_hop(World *w, Entity *wp)
{
    (void)w;
    SSB64Weapon *x = ssb64_weapon(wp);
    wp->kin.ch[KIN_SELF] = ssb64_rotate_about(wp->kin.ch[KIN_SELF], x->shield_collide_dir, x->shield_collide_angle * 2);
    x->rotate.z = syUtilsArcTan2(wp->kin.ch[KIN_SELF].y, wp->kin.ch[KIN_SELF].x);
    wp->posture.facing = (wp->kin.ch[KIN_SELF].x > 0.0F) ? +1 : -1;
    return false;
}

// ref: wpYoshiStarProcReflector
static bool star_reflector(World *w, Entity *wp)
{
    SSB64Weapon *x = ssb64_weapon(wp);
    SV(wp)->lifetime = STAR_LIFETIME;
    ssb64_weapon_reflector_set_lr(w, wp);
    x->rotate.z = syUtilsArcTan2(wp->kin.ch[KIN_SELF].y, wp->kin.ch[KIN_SELF].x);
    x->scale.x = 1.0F;
    x->scale.y = 1.0F;
    wp->posture.facing = -wp->posture.facing;
    return false;
}

const SSB64WeaponDesc kSSB64WeaponYoshiStar = {
    .kind = SSB64_WP_YOSHISTAR, .name = "yoshi_star",
    .proc_update = star_update, .proc_map = star_map, .proc_hit = star_hit, .proc_shield = star_shield,
    .proc_hop = star_hop, .proc_setoff = star_hit, .proc_reflector = star_reflector, .proc_absorb = star_shield,
    .pierce = false, .stage_end = false,
};

// ref: wpYoshiStarMakeWeapon (WEAPON_FLAG_COLLPROJECT | WEAPON_FLAG_PARENT_FIGHTER)
static void star_make(World *w, Entity *e, Vec3 pos, s32 lr)
{
    pos.y += STAR_OFF_Y;
    pos.x += (lr == +1) ? STAR_OFF_X : -STAR_OFF_X;
    Entity *wp = ssb64_weapon_make(w, e, SSB64_WP_YOSHISTAR, pos);
    if (!wp) return;
    wp->posture.facing = lr;
    SV(wp)->lifetime = STAR_LIFETIME;
    wp->kin.ch[KIN_SELF].x = __cosf(STAR_ANGLE) * (STAR_VEL * (f32)lr);
    wp->kin.ch[KIN_SELF].y = __sinf(STAR_ANGLE) * STAR_VEL;
}

// --- special HI: the Egg Throw (ref: ftyoshispecialhi.c) -------------------------------------------------

// ref: ftyoshi.h ftYoshiSpecialHiStatusVars (egg_gobj as the weapon's handle)
typedef struct YoshiHiVars { EntityHandle egg; s16 throw_force; } YoshiHiVars;
#define HV(e) S64_VARS(e, YoshiHiVars)
_Static_assert(sizeof(YoshiHiVars) <= sizeof(((StateMachine *)0)->vars), "status vars");

static Entity *egg_of(World *w, Entity *e)
{
    if (HV(e)->egg == SM_NO_ENTITY) return NULL;
    Entity *wp = world_entity(w, HV(e)->egg);
    if (!wp || wp->kind != SM_KIND_ARTICLE || wp->art.kind != SSB64_WP_EGGTHROW) return NULL;
    return wp;
}

// ref: ftYoshiSpecialHiProcDamage: a hit takes the egg out of his hand
void ssb64_yoshi_hi_proc_damage(World *w, Entity *e)
{
    Entity *wp = egg_of(w, e);
    if (wp) ssb64_weapon_destroy(w, wp);
    HV(e)->egg = SM_NO_ENTITY;
}

// ref: ftYoshiSpecialHiGetEggPosition: YRotN's origin
static Vec3 egg_position(World *w, Entity *e)
{
    SSB64Ext *x = ssb64_ext(e);
    return ssb64_skel_point(&ssb64_char(w, e)->skel, &x->tree, e->pose.bone, e->posture.pos, e->posture.rot,
                            EGGTHROW_JOINT, v3(0.0F, 0.0F, 0.0F));
}

// ref: ftYoshiSpecialHiUpdateEggVectors: the held egg follows his hand
static void hi_update_egg_vectors(World *w, Entity *e)
{
    Entity *wp = egg_of(w, e);
    if (wp) wp->posture.pos = egg_position(w, e);
}

// ref: ftYoshiSpecialHiUpdateEggVars: the script's flag 2 = 1 brings the egg out, 2 throws it
static void hi_update_egg_vars(World *w, Entity *e)
{
    if (FLAG(e, 2) == 2) {
        FLAG(e, 2) = 0;
        Entity *wp = egg_of(w, e);
        if (wp) {
            EggVars *v = EV(wp);
            v->is_throw = 1;
            v->throw_force = HV(e)->throw_force;
            v->stick_range = (s8)S64_STICK_X(e);
            ssb64_weapon_coll_project(w, wp, e);   // mpCommonRunWeaponCollisionDefault
            HV(e)->egg = SM_NO_ENTITY;
        }
        FLAG(e, 1) = 1;
    } else if (FLAG(e, 2) == 1) {
        FLAG(e, 2) = 0;
        Entity *wp = ssb64_weapon_make_ex(w, e, SSB64_WP_EGGTHROW, egg_position(w, e), false);   // PARENT_FIGHTER only
        HV(e)->egg = wp ? entity_handle(w, wp) : SM_NO_ENTITY;
        if (wp) {
            EggVars *v = EV(wp);
            v->is_throw = 0;
            v->lifetime = EGG_LIFETIME;
            ssb64_weapon(wp)->attack_state = 0;   // nGMAttackStateOff
            v->is_spin = v->is_throw;
            v->lr = (s8)LR(e);
            wp->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
        }
    }
}

// ref: ftYoshiSpecialHiUpdateEggThrowForce: a frame of B held is a frame of force
static void hi_update_throw_force(Entity *e)
{
    if (e->input.hold & SM_BTN_B) HV(e)->throw_force++;
}

// ref: ftYoshiSpecialHiProcUpdate / ftYoshiSpecialAirHiProcUpdate
static void hi_update(World *w, Entity *e)
{
    hi_update_throw_force(e);
    hi_update_egg_vars(w, e);
    if (S64_ANIM_FRAME(e) <= 0.0F) ssb64s_wait_set(w, e);
}
static void air_hi_update(World *w, Entity *e)
{
    hi_update_throw_force(e);
    hi_update_egg_vars(w, e);
    if (S64_ANIM_FRAME(e) <= 0.0F) ssb64s_fall_set(w, e);
}

// ref: ftYoshiSpecialHiProcPhysics / ftYoshiSpecialAirHiProcPhysics
static void hi_physics(World *w, Entity *e)
{
    hi_update_egg_vectors(w, e);
    ssb64s_phys_ground_friction(w, e);
}
static void air_hi_physics(World *w, Entity *e)
{
    hi_update_egg_vectors(w, e);
    ssb64s_phys_air_friction(w, e);
}

// ref: ftYoshiSpecialHiSwitchStatusAir / ftYoshiSpecialAirHiSwitchStatusGround (the egg and the throw force go on)
static void hi_switch_air(World *w, Entity *e)
{
    ssb64s_set_air(e);
    ssb64_set_status(w, e, YOSHI_SPECIALAIRHI, S64_ANIM_FRAME(e), 1.0F, PF_EGG);
    ssb64_ext(e)->proc_damage = SSB64_PROC_DAMAGE_YOSHI_HI;
    ssb64s_clamp_air_x_max(w, e);
}
static void air_hi_switch_ground(World *w, Entity *e)
{
    ssb64s_set_ground(e);
    ssb64_set_status(w, e, YOSHI_SPECIALHI, S64_ANIM_FRAME(e), 1.0F, PF_EGG);
    ssb64_ext(e)->proc_damage = SSB64_PROC_DAMAGE_YOSHI_HI;
}

// ref: ftYoshiSpecialHiProcMap (mpCommonProcFighterOnFloor)
static void hi_map(World *w, Entity *e)
{
    if (!ssb64_env_ground(w, e, SM_EDGE_RUN_OFF)) hi_switch_air(w, e);
}

// ref: ftYoshiSpecialAirHiProcMap: until the egg is thrown (flag 1) a landing ends the air time; after it a ledge can be
// caught too (mpCommonProcFighterCliff)
static void air_hi_map(World *w, Entity *e)
{
    if (FLAG(e, 1) != 0) {
        u32 ev = ssb64_env_air(w, e, ssb64s_cliff_flag(e));
        if (ev & SM_ENV_CLIFF) ssb64s_cliffcatch_set(w, e);
        else if (ev & SM_ENV_LANDED) air_hi_switch_ground(w, e);
    } else if (ssb64_env_air(w, e, 0) & SM_ENV_LANDED) air_hi_switch_ground(w, e);
}

// ref: ftYoshiSpecialHiInitStatusVars
static void hi_init_vars(Entity *e)
{
    ssb64_ext(e)->proc_damage = SSB64_PROC_DAMAGE_YOSHI_HI;
    FLAG(e, 2) = 0;
    FLAG(e, 1) = 0;
    HV(e)->egg = SM_NO_ENTITY;
    HV(e)->throw_force = 0;
}

// ref: ftYoshiSpecialHiSetStatus / ftYoshiSpecialAirHiSetStatus
static void hi_set(World *w, Entity *e)
{
    ssb64_set_status(w, e, YOSHI_SPECIALHI, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    hi_init_vars(e);
    ssb64_play_anim_events(w, e);
}
static void air_hi_set(World *w, Entity *e)
{
    ssb64_set_status(w, e, YOSHI_SPECIALAIRHI, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    hi_init_vars(e);
    ssb64_play_anim_events(w, e);
}

// --- special LW: the Yoshi Bomb (ref: ftyoshispeciallw.c) --------------------------------------------------

static void lw_loop_set(World *w, Entity *e);

// ref: ftYoshiSpecialLwStartProcUpdate
static void lw_start_update(World *w, Entity *e)
{
    if (S64_ANIM_FRAME(e) <= 0.0F) lw_loop_set(w, e);
}

// ref: ftYoshiSpecialLwLandingProcUpdate: the script's flag 0 sends the stars out from TopN
static void lw_landing_update(World *w, Entity *e)
{
    if (FLAG(e, 0) != 0) {
        FLAG(e, 0) = 0;
        SSB64Ext *x = ssb64_ext(e);
        Vec3 pos = ssb64_skel_point(&ssb64_char(w, e)->skel, &x->tree, e->pose.bone, e->posture.pos, e->posture.rot,
                                    BOMB_STAR_JOINT, v3(0.0F, 0.0F, 0.0F));
        star_make(w, e, pos, LR(e));    // wpYoshiStarMakeStars: forward, then back
        star_make(w, e, pos, -LR(e));
    }
    if (S64_ANIM_FRAME(e) <= 0.0F) ssb64s_wait_set(w, e);
}

// ref: ftYoshiSpecialAirLwLoopProcPhysics: the drift only; he falls at the speed the loop was entered with
static void lw_loop_physics(World *w, Entity *e)
{
    if (!ssb64s_air_x_dec(e, ATTR(w, e, air_speed_max_x))) ssb64s_air_x_friction(e, ATTR(w, e, air_friction));
}

// ref: ftPhysicsApplyAirVelTransNAll: the motion's TransN is the air velocity
static void lw_start_physics(World *w, Entity *e)
{
    (void)w;
    S64_VEL_AIR(e) = ssb64s_air_vel_transn(e);
}

// ref: ftYoshiSpecialLwStartProcMap / ftYoshiSpecialAirLwStartProcMap
static void lw_landing_set(World *w, Entity *e)
{
    ssb64s_set_ground(e);
    ssb64_set_status(w, e, YOSHI_SPECIALLWLANDING, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
}
static void lw_start_map(World *w, Entity *e)
{
    if ((FLAG(e, 1) != 0) && (S64_VEL_AIR(e).y <= 0.0F)) {
        u32 ev = ssb64_env_air(w, e, SM_AIR_CEIL_HEAVY | ssb64s_cliff_flag(e));   // mpCommonCheckFighterCeilHeavyCliff
        if (ev & SM_ENV_LANDED) lw_landing_set(w, e);
        else if (ev & SM_ENV_CLIFF) ssb64s_cliffcatch_set(w, e);
    } else {
        u32 ev = ssb64_env_air(w, e, SM_AIR_CEIL_HEAVY);   // mpCommonCheckFighterCeilHeavy
        if (ev & SM_ENV_CEIL_HEAVY) lw_loop_set(w, e);
    }
}

// ref: ftYoshiSpecialAirLwLoopProcMap
static void lw_loop_map(World *w, Entity *e)
{
    u32 ev = ssb64_env_air(w, e, SM_AIR_CEIL_HEAVY | ssb64s_cliff_flag(e));
    if (ev & SM_ENV_LANDED) lw_landing_set(w, e);
    else if (ev & SM_ENV_CLIFF) ssb64s_cliffcatch_set(w, e);
}

// ref: ftYoshiSpecialLwStartProcStatus
static void lw_proc_status(Entity *e) { FLAG(e, 0) = FLAG(e, 1) = 0; }

// ref: ftYoshiSpecialLwStartSetStatus: from the ground he is airborne at once
static void lw_start_set(World *w, Entity *e)
{
    lw_proc_status(e);
    ssb64s_set_air(e);
    ssb64_set_status(w, e, YOSHI_SPECIALLWSTART, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    ssb64_play_anim_events(w, e);
    e->fighter.jumps_used = ATTR(w, e, jumps_max);
}
// ref: ftYoshiSpecialAirLwStartSetStatus
static void lw_air_start_set(World *w, Entity *e)
{
    lw_proc_status(e);
    ssb64_set_status(w, e, YOSHI_SPECIALAIRLWSTART, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    ssb64_play_anim_events(w, e);
    e->fighter.jumps_used = ATTR(w, e, jumps_max);
}

// ref: ftYoshiSpecialAirLwLoopSetStatus: the drift is clamped to 30 and the fall to a steady 150 down (the status has
// no motion of its own: the animation holds, its hitboxes kept)
static void lw_loop_set(World *w, Entity *e)
{
    if (S64_VEL_AIR(e).x > BOMB_VEL_X_CLAMP) S64_VEL_AIR(e).x = BOMB_VEL_X_CLAMP;
    else if (S64_VEL_AIR(e).x < -BOMB_VEL_X_CLAMP) S64_VEL_AIR(e).x = -BOMB_VEL_X_CLAMP;
    f32 vel_y_bak = S64_VEL_AIR(e).y;
    ssb64_set_status(w, e, YOSHI_SPECIALAIRLWLOOP, S64_ANIM_FRAME(e), 0.0F, SSB64_PRESERVE_HIT);
    ssb64_play_anim_events(w, e);
    S64_VEL_AIR(e).y = vel_y_bak;
    if (vel_y_bak > BOMB_VEL_Y_CLAMP) S64_VEL_AIR(e).y = BOMB_VEL_Y_CLAMP;
}

// --- special N: Egg Lay (ref: ftyoshispecialn.c; ftcommoncaptureyoshi.c for the victim) ------------------------

// ref: ftcommon.h FTCOMMON_YOSHIEGG_* (US)
#define EGG_BREAKOUT_INPUTS_MIN 750
#define EGG_ESCAPE_WAIT_MAX 250
#define EGG_ESCAPE_WAIT_DEFAULT 15
#define EGG_LAY_VEL_X 20.0F
#define EGG_LAY_VEL_Y 60.0F
#define EGG_LAY_OFF_X 200.0F
#define EGG_LAY_OFF_Y 90.0F
#define EGG_DAMAGE_MUL 0.5F
#define EGG_WIGGLE_ANIM_SPEED 5.0F
#define EGG_ESCAPE_OFF_Y 10.0F
#define EGG_ESCAPE_VEL_Y 70.0F
#define EGG_INTANGIBLE_TIMER 12
#define EGG_MASH_PER_INPUT 12
#define EGG_TRAP_DAMAGE_MUL 4.0F            // (2.0F * damage_queue) / 0.5F
#define EGGLAY_DAMAGE 5                      // ftKirbySpecialNApplyCaptureDamage(.., 5)
#define MASH_STICK_RANGE_MIN 40              // FTCOMMON_CAPTURE_MASH_STICK_RANGE_MIN

// ref: dFTCommonYoshiEggDamageCollDescs: the egg's hurt volume (offset, half extents as given) per fighter kind
typedef struct EggDesc { f32 effect_size; Vec3 offset, size; } EggDesc;
static const EggDesc kEggDescs[12] = {
    { 2.0F, { 0.0F, 157.0F, 0.0F }, { 180.0F, 180.0F, 180.0F } },   // Mario
    { 1.9F, { 0.0F, 155.0F, 0.0F }, { 171.0F, 171.0F, 171.0F } },   // Fox
    { 3.5F, { 0.0F, 230.0F, 0.0F }, { 245.0F, 245.0F, 245.0F } },   // Donkey Kong
    { 2.2F, { 0.0F, 163.0F, 0.0F }, { 198.0F, 198.0F, 198.0F } },   // Samus
    { 2.2F, { 0.0F, 160.0F, 0.0F }, { 188.0F, 188.0F, 188.0F } },   // Luigi
    { 2.0F, { 0.0F, 133.0F, 0.0F }, { 148.0F, 148.0F, 148.0F } },   // Link
    { 2.5F, { 0.0F, 175.0F, 0.0F }, { 210.0F, 210.0F, 210.0F } },   // Yoshi
    { 2.2F, { 0.0F, 156.0F, 0.0F }, { 198.0F, 198.0F, 198.0F } },   // Captain Falcon
    { 1.8F, { 0.0F, 132.0F, 0.0F }, { 164.0F, 164.0F, 164.0F } },   // Kirby
    { 1.8F, { 0.0F, 144.0F, 0.0F }, { 165.0F, 165.0F, 165.0F } },   // Pikachu
    { 2.0F, { 0.0F, 144.0F, 0.0F }, { 162.0F, 162.0F, 162.0F } },   // Jigglypuff
    { 1.8F, { 0.0F, 160.0F, 0.0F }, { 168.0F, 168.0F, 168.0F } },   // Ness
};

// ref: ftcommon.h ftCommonCaptureYoshiStatusVars (CaptureYoshi and YoshiEgg share it), with the egg-lay effect's
// animation state (efManagerYoshiEggLayProcUpdate: index / force_index, the GObj's anim_frame)
typedef struct EggLayVars {
    s32 stage;               // 0 pulled, 1 hidden next, 2 hidden, 3 laid (set by Yoshi's Release flags)
    s32 breakout_wait;       // the egg's own countdown (captureyoshi.breakout_wait)
    s32 lr;
    s32 is_damagefloor;
    u8 fx_alive, fx_index, fx_force, fx_mode, fx_pc, _pad0[3];
    f32 fx_wait, fx_frame, fx_gframe, fx_speed;
} EggLayVars;
#define CY(e) S64_VARS(e, EggLayVars)
_Static_assert(sizeof(EggLayVars) <= sizeof(((StateMachine *)0)->vars), "status vars");

// The effect's animation (src/relocData/339_YoshiSpecial3.c: two joint streams that run in step): Wait loops
// every 40, Break lasts 10, Throw 16. ref: objanim.c gcParseDObjAnimJoint
enum { FX_WAIT, FX_BREAK, FX_THROW };
enum { FXM_NONE, FXM_CHANGED, FXM_ACTIVE, FXM_ENDED };
static const f32 kFxLen[3] = { 40.0F, 10.0F, 16.0F };

static void fx_parse(EggLayVars *v)
{
    for (int guard = 0; guard < 4; guard++) {
        if (v->fx_pc == 0) {
            v->fx_wait += kFxLen[v->fx_index];
            v->fx_pc = 1;
            if (v->fx_wait > 0.0F) return;
        }
        if (v->fx_index == FX_WAIT) {   // SetAnim: the loop restarts, anim_frame = -anim_wait
            v->fx_frame = v->fx_gframe = -v->fx_wait;
            v->fx_pc = 0;
        } else {                        // End
            v->fx_frame = v->fx_gframe = v->fx_wait;
            v->fx_mode = FXM_ENDED;
            return;
        }
    }
}

// ref: gcPlayAnimAll
static void fx_play(EggLayVars *v)
{
    if (v->fx_mode == FXM_CHANGED) {
        v->fx_wait = -v->fx_frame;
        v->fx_pc = 0;
        v->fx_mode = FXM_ACTIVE;
        fx_parse(v);
    } else if (v->fx_mode == FXM_ACTIVE) {
        v->fx_wait -= v->fx_speed;
        v->fx_frame += v->fx_speed;
        v->fx_gframe = v->fx_frame;
        if (v->fx_wait > 0.0F) return;
        fx_parse(v);
    }
}

// ref: efManagerYoshiEggLaySetAnim (lbCommonAddDObjAnimJointAll, anim_frame 1.0)
static void fx_set_anim(EggLayVars *v, u8 index)
{
    v->fx_index = index;
    v->fx_mode = FXM_CHANGED;
    v->fx_frame = v->fx_gframe = 1.0F;
}

// ref: efManagerYoshiEggLayProcUpdate
static void fx_update(EggLayVars *v)
{
    if (!v->fx_alive) return;
    if (v->fx_force != v->fx_index) fx_set_anim(v, v->fx_force);
    fx_play(v);
    if (v->fx_index == FX_THROW && v->fx_gframe <= 0.0F) v->fx_force = FX_WAIT;
}

// ref: efManagerYoshiEggLayMakeEffect (the make plays the Throw animation once at frame 0)
static void fx_make(EggLayVars *v)
{
    v->fx_alive = 1;
    v->fx_index = v->fx_force = FX_THROW;
    v->fx_speed = 1.0F;
    v->fx_frame = v->fx_gframe = 0.0F;
    v->fx_mode = FXM_CHANGED;
    fx_play(v);
}

// ref: ftYoshiSpecialNSetCatchParams
static void n_set_catch_params(Entity *e, bool air)
{
    ssb64_set_catch_params(e, SSB64_CATCH_MASK_YOSHISPECIALN,
                           air ? SSB64_PROC_CATCH_YOSHI_AIR_N : SSB64_PROC_CATCH_YOSHI_N, SSB64_PROC_CAPTURE_YOSHI);
}

#define PF_N (SSB64_PRESERVE_EFFECT)              // (+ MODELPART: presentation)
#define PF_N_HIT (SSB64_PRESERVE_EFFECT | SSB64_PRESERVE_HIT)

// ref: ftYoshiSpecialNProcStatus / ftYoshiSpecialAirNProcStatus / ftCommonYoshiEggProcStatus
void ssb64_yoshi_proc_status(World *w, Entity *e, u8 which)
{
    (void)w;
    switch (which) {
    case SSB64_PSTATUS_YOSHI_N: FLAG(e, 1) = 0; break;
    case SSB64_PSTATUS_YOSHI_AIR_N: FLAG(e, 2) = 0; FLAG(e, 1) = 0; break;
    case SSB64_PSTATUS_YOSHI_EGG:
        CY(e)->breakout_wait = EGG_ESCAPE_WAIT_MAX;
        FLAG(e, 0) = 0;
        break;
    default: break;
    }
}

// ref: ftYoshiSpecialNCatchUpdateCaptureVars: the Release status's flags tell the caught fighter to hide (flag 2) and
// to be laid as an egg (flag 1)
static void n_update_capture_vars(World *w, Entity *e)
{
    SSB64Ext *x = ssb64_ext(e);
    Entity *v = ssb64_partner(w, x->catch_partner);
    Entity *xv = ssb64_xg_held(w, e, x->catch_partner);
    if (xv) {
        // another game's fighter, held by the boundary (sm_xhit.h): flag 2 hides it in the mouth, flag 1 lays it with the catcher's
        // staled 5 (egg_set's ftKirbySpecialNApplyCaptureDamage) in its own game's egg (xg_egg)
        if (FLAG(e, 2) != 0) {
            xg_hold_hide(w, xv, true);
            FLAG(e, 2) = 0;
        }
        if (FLAG(e, 1) != 0) {
            x->catch_partner = -1;
            FLAG(e, 1) = 0;
            x->capture_immune_mask = SSB64_CATCH_MASK_NONE;
            ssb64_xg_lay(w, e, xv, ssb64_staled_damage(w, e, EGGLAY_DAMAGE, x->motion_attack_id, x->motion_count));
        }
        return;
    }
    if (FLAG(e, 2) != 0) {
        if (v) {
            CY(v)->stage = 1;
            FLAG(e, 2) = 0;
        }
    }
    if (FLAG(e, 1) != 0) {
        if (v) {
            CY(v)->stage = 3;
            x->catch_partner = -1;
            FLAG(e, 1) = 0;
            x->capture_immune_mask = SSB64_CATCH_MASK_NONE;
        }
    }
}

static void n_release_set(World *w, Entity *e, bool air);

// ref: ftYoshiSpecialNCatchUpdateProcStatus: the catch ends when the tongue's flag says the victim is in
// (flag 1) or its motion is over
static void n_catch_update_status(World *w, Entity *e, bool air)
{
    if (((FLAG(e, 1) != 0) && (ssb64_ext(e)->catch_partner >= 0)) || (S64_ANIM_FRAME(e) <= 0.0F)) {
        FLAG(e, 1) = 0;
        n_release_set(w, e, air);
    }
}
static void n_catch_update(World *w, Entity *e) { n_catch_update_status(w, e, false); }
static void n_air_catch_update(World *w, Entity *e) { n_catch_update_status(w, e, true); }

// ref: ftYoshiSpecialNReleaseProcUpdate / ftYoshiSpecialAirNReleaseProcUpdate
static void n_release_update(World *w, Entity *e)
{
    n_update_capture_vars(w, e);
    ssb64s_anim_end_wait(w, e);
}
static void n_air_release_update(World *w, Entity *e)
{
    n_update_capture_vars(w, e);
    ssb64s_anim_end_fall(w, e);
}

// ref: ftYoshiSpecialNProcMap and the Catch / Release statuses' (mpCommonProcFighterOnFloor to the air status)
static void n_switch_air(World *w, Entity *e, s32 air_status, u32 preserve, bool tongue)
{
    ssb64s_set_air(e);
    ssb64_set_status(w, e, air_status, S64_ANIM_FRAME(e), 1.0F, preserve);
    if (tongue) n_set_catch_params(e, true);
}
static void n_switch_ground(World *w, Entity *e, s32 status, u32 preserve, bool tongue)
{
    ssb64s_set_ground(e);
    ssb64_set_status(w, e, status, S64_ANIM_FRAME(e), 1.0F, preserve);
    if (tongue) n_set_catch_params(e, false);
}
static void n_map(World *w, Entity *e)
{
    if (!ssb64_env_ground(w, e, SM_EDGE_RUN_OFF)) n_switch_air(w, e, YOSHI_SPECIALAIRN, PF_N_HIT, true);
}
static void n_air_map(World *w, Entity *e)
{
    if (ssb64_env_air(w, e, 0) & SM_ENV_LANDED) n_switch_ground(w, e, YOSHI_SPECIALN, PF_N_HIT, true);
}
static void n_catch_map(World *w, Entity *e)
{
    if (!ssb64_env_ground(w, e, SM_EDGE_RUN_OFF)) n_switch_air(w, e, YOSHI_SPECIALAIRNCATCH, PF_N, false);
}
static void n_air_catch_map(World *w, Entity *e)
{
    if (ssb64_env_air(w, e, 0) & SM_ENV_LANDED) n_switch_ground(w, e, YOSHI_SPECIALNCATCH, PF_N, false);
}
static void n_release_map(World *w, Entity *e)
{
    if (!ssb64_env_ground(w, e, SM_EDGE_RUN_OFF)) n_switch_air(w, e, YOSHI_SPECIALAIRNRELEASE, PF_N, false);
}
static void n_air_release_map(World *w, Entity *e)
{
    if (ssb64_env_air(w, e, 0) & SM_ENV_LANDED) n_switch_ground(w, e, YOSHI_SPECIALNRELEASE, PF_N, false);
}

// ref: ftYoshiSpecialNSetStatus / ftYoshiSpecialAirNSetStatus
static void n_set(World *w, Entity *e)
{
    ssb64_ext(e)->proc_status = SSB64_PSTATUS_YOSHI_N;
    ssb64_set_status(w, e, YOSHI_SPECIALN, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    n_set_catch_params(e, false);
    ssb64_play_anim_events(w, e);
}
static void n_air_set(World *w, Entity *e)
{
    ssb64_ext(e)->proc_status = SSB64_PSTATUS_YOSHI_AIR_N;
    ssb64_set_status(w, e, YOSHI_SPECIALAIRN, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    n_set_catch_params(e, true);
    ssb64_play_anim_events(w, e);
}

// ref: ftYoshiSpecialNCatchProcCatch / ftYoshiSpecialAirNCatchProcCatch (+ ...CatchInitStatusVars): the tongue has
// someone; Yoshi can't be grabbed while he holds it
void ssb64_yoshi_n_proc_catch(World *w, Entity *e, bool air)
{
    SSB64Ext *x = ssb64_ext(e);
    ssb64_set_status(w, e, air ? YOSHI_SPECIALAIRNCATCH : YOSHI_SPECIALNCATCH, S64_ANIM_FRAME(e), 1.0F, PF_N);
    ssb64_play_anim_events(w, e);
    x->capture_immune_mask = SSB64_CATCH_MASK_ALL;
    ssb64s_stop_vel_all(e);
    x->catch_partner = x->search;
}

// Egg Lay's catch, swallow and lay statuses: the boundary's hold of another game's fighter lasts through them (ssb64_xg_holding)
bool ssb64_yoshi_n_holding(const World *w, const Entity *e)
{
    const s32 s = e->sm.id;
    return ssb64_char((World *)w, (Entity *)e)->base.kind == 6 &&   // nFTKindYoshi
           (s == YOSHI_SPECIALNCATCH || s == YOSHI_SPECIALNRELEASE || s == YOSHI_SPECIALAIRNCATCH || s == YOSHI_SPECIALAIRNRELEASE);
}

// ref: ftYoshiSpecialNReleaseSetStatus / ftYoshiSpecialAirNReleaseSetStatus (+ ...InitStatusVars)
static void n_release_set(World *w, Entity *e, bool air)
{
    ssb64_set_status(w, e, air ? YOSHI_SPECIALAIRNRELEASE : YOSHI_SPECIALNRELEASE, 0.0F, 1.0F, PF_N);
    ssb64_play_anim_events(w, e);
    ssb64_ext(e)->capture_immune_mask = SSB64_CATCH_MASK_ALL;
    FLAG(e, 2) = 0;
    FLAG(e, 1) = 0;
}

// --- the victim: CaptureYoshi, then the egg (ref: ftcommoncaptureyoshi.c) -----------------------------------

// ref: ftCommonYoshiEggMakeEffect: the sim's animation clock, and the presentation's egg (attached to TopN, the fighter's
// effect_size: dFTCommonYoshiEggDamageCollDescs)
static void egg_fx_make(World *w, Entity *e)
{
    fx_make(CY(e));
    if (ssb64_fx_live(w)) {
        s32 kind = ssb64_char(w, e)->base.kind;
        ssb64_fx_attach(w, e, SSB64_EFX_YOSHI_EGG_LAY, v3(0.0F, 0.0F, 0.0F), 0, kEggDescs[(kind >= 0 && kind < 12) ? kind : 0].effect_size);
    }
}

// ref: ftCommonYoshiEggSetDamageCollCollisions: one big hurt volume at TopN, the rest intangible
static void egg_set_damage_colls(World *w, Entity *e)
{
    s32 kind = ssb64_char(w, e)->base.kind;
    const EggDesc *d = &kEggDescs[(kind >= 0 && kind < 12) ? kind : 0];
    Hurtbox *h = &e->hit.hurt[0];
    h->bone = SSB64_JOINT_TOPN;
    h->placement = 1;   // nFTPartsPlacementMiddle
    h->flags &= (u8)~SM_HURTF_GRABBABLE;
    h->a = d->offset;
    h->b = d->size;
    for (int i = 1; i < SM_HURTBOXES; i++)
        if (e->hit.hurt[i].state != SM_HURT_NONE) e->hit.hurt[i].state = SM_HURT_INTANGIBLE;
    SSB64Ext *x = ssb64_ext(e);
    x->is_hitstatus_nodamage = 1;
    x->is_damage_coll_modify = 1;
}

// ref: ftCommonCaptureTrappedUpdateBreakoutVars
static bool breakout_update(Entity *e)
{
    SSB64Ext *x = ssb64_ext(e);
    bool is_mash = false;
    if (e->input.tap & (SM_BTN_A | SM_BTN_B | SM_BTN_Z)) {
        is_mash = true;
        x->breakout_wait--;
    }
    s8 lr = x->breakout_lr, ud = x->breakout_ud;
    if (S64_STICK_X(e) < -MASH_STICK_RANGE_MIN) x->breakout_lr = -1;
    if (S64_STICK_X(e) > MASH_STICK_RANGE_MIN) x->breakout_lr = +1;
    if (S64_STICK_Y(e) < -MASH_STICK_RANGE_MIN) x->breakout_ud = -1;
    if (S64_STICK_Y(e) > MASH_STICK_RANGE_MIN) x->breakout_ud = +1;
    if (x->breakout_lr != lr || x->breakout_ud != ud) {
        is_mash = true;
        x->breakout_wait--;
    }
    return is_mash;
}

// ref: ftCommonYoshiEggSetStatus: the egg laid by a catcher at `from` facing `lr` (its body, `dm`, the sweep's), after the lay's damage
static void egg_lay(World *w, Entity *e, s32 lr, Vec3 from, Diamond dm_from)
{
    SSB64Ext *x = ssb64_ext(e);
    // the egg is laid behind Yoshi, then pushed out of the stage with Yoshi's body
    e->posture.pos = from;
    e->posture.pos.x -= (f32)lr * EGG_LAY_OFF_X;
    e->posture.pos.y += EGG_LAY_OFF_Y;
    {
        Diamond dm = e->coll.diamond, dp = e->coll.diamond_prev;
        e->coll.diamond = e->coll.diamond_prev = dm_from;   // mpCommonCopyCollDataStats: p_map_coll = the catcher's
        ssb64_env_sweep_from(w, e, from);
        e->coll.diamond = dm;
        e->coll.diamond_prev = dp;
    }
    S64_VEL_AIR(e).x = -(f32)lr * EGG_LAY_VEL_X;
    S64_VEL_AIR(e).y = EGG_LAY_VEL_Y;
    x->damage_mul = EGG_DAMAGE_MUL;
    x->capture_partner = -1;
    CY(e)->lr = lr;
    CY(e)->is_damagefloor = 0;
    CY(e)->fx_alive = 0;
    egg_fx_make(w, e);   // ftCommonYoshiEggMakeEffect
}

static void egg_status(World *w, Entity *e)
{
    SSB64Ext *x = ssb64_ext(e);
    ssb64s_set_air(e);
    x->proc_status = SSB64_PSTATUS_YOSHI_EGG;
    ssb64_set_status(w, e, SSB64_ST_YOSHIEGG, 0.0F, 0.0F, SSB64_PRESERVE_NONE);
    x->capture_immune_mask = SSB64_CATCH_MASK_ALL;
    x->is_invisible = 1;
    egg_set_damage_colls(w, e);
    x->breakout_wait = EGG_BREAKOUT_INPUTS_MIN;      // ftCommonCaptureTrappedInitBreakoutVars
    x->breakout_lr = x->breakout_ud = 0;
}

static void egg_set(World *w, Entity *e)
{
    SSB64Ext *x = ssb64_ext(e);
    Entity *h = ssb64_partner(w, x->capture_partner);
    if (!h) return;
    SSB64Ext *hx = ssb64_ext(h);
    egg_status(w, e);
    // ftKirbySpecialNApplyCaptureDamage(capture_gobj, fighter_gobj, 5): the catcher's staled 5
    s32 damage = ssb64_staled_damage(w, h, EGGLAY_DAMAGE, hx->motion_attack_id, hx->motion_count);
    ssb64_add_percent(e, damage);
    ssb64_stale_push(h, e, hx->motion_attack_id, hx->motion_count);
    egg_lay(w, e, S64_LR(h), h->posture.pos, h->coll.diamond);
}

// Another game's Yoshi laid it (sm_xhit.h xg_egg): SSB64's own egg (YoshiEgg: its countdown, the mash's 12 an input, the egg's hurt
// volume, its effect, the break's jump and intangibility), laid behind the layer as by its own Yoshi (EGG_LAY_OFF_*, EGG_LAY_VEL_*), the
// lay's damage the layer's game's (rounded up as a held hit's); the sweep out of the stage takes the fighter's own body for the layer's
void ssb64_xg_egg(World *w, Entity *e, const XEggLay *lay)
{
    egg_status(w, e);
    if (lay->hit) ssb64_add_percent(e, (s32)(lay->hit->damage + 0.999F));
    egg_lay(w, e, lay->facing < 0 ? -1 : 1, lay->from, e->coll.diamond);
}

// ref: ftCommonCaptureYoshiProcPhysics
static void capture_physics(World *w, Entity *e)
{
    Vec3 p, r = e->posture.rot;
    ssb64_capture_attach(w, e, &p, &r);
    e->posture.rot = r;
    e->posture.pos.x = p.x;
    e->posture.pos.z = p.z;
    if (e->sm.id == SSB64_ST_CAPTUREYOSHI) {
        if (CY(e)->stage == 3) egg_set(w, e);
        else if (CY(e)->stage == 1) {
            CY(e)->stage = 2;
            ssb64_ext(e)->is_invisible = 1;
            ssb64_set_hitstatus_all(e, SSB64_HITSTATUS_INTANGIBLE);
        }
    }
}

// ref: ftCommonCaptureYoshiProcCapture (the victim's proc_capture)
void ssb64_yoshi_capture(World *w, Entity *e, Entity *holder)
{
    SSB64Ext *x = ssb64_ext(e);
    ssb64_capture_begin(w, e, holder, true);
    x->is_catch_or_capture = 0;
    ssb64s_set_air(e);
    ssb64_set_status(w, e, SSB64_ST_CAPTUREYOSHI, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    ssb64_play_anim_events(w, e);
    CY(e)->stage = 0;
    CY(e)->breakout_wait = 0;
    x->capture_immune_mask = SSB64_CATCH_MASK_ALL;
    ssb64s_stop_vel_all(e);
    capture_physics(w, e);
    ssb64_map_project_floor(w, e);
}

// ref: ftCommonYoshiEggProcUpdate: the egg breaks when its break animation is over (or at once on an acid floor)
static void yegg_update(World *w, Entity *e)
{
    EggLayVars *v = CY(e);
    bool is_escape = false;
    if (v->is_damagefloor) {
        is_escape = true;
        v->fx_alive = 0;
    } else {
        if (!v->fx_alive) egg_fx_make(w, e);   // ftCommonYoshiEggMakeEffect
        if (v->fx_alive) {
            if (v->fx_index == FX_BREAK && v->fx_gframe <= 0.0F) is_escape = true;
        } else if (FLAG(e, 0) == 1) {
            if (v->breakout_wait-- <= 0) is_escape = true;
        }
    }
    if (is_escape) {
        ssb64_fx_stop(w, e, SSB64_EFX_YOSHI_EGG_LAY);
        if (ssb64_fx_live(w)) {
            Vec3 pos = e->posture.pos;
            pos.z = 0.0F;
            ssb64_fx_at(w, e, SSB64_EFX_YOSHI_EGG_EXPLODE, pos, 0, 0.0F, 0);
            ssb64_fx_at(w, e, SSB64_EFX_EGG_BREAK, pos, 0, 0.0F, 0);
        }
        S64_VEL_AIR(e).y = EGG_ESCAPE_VEL_Y;
        S64_VEL_AIR(e).x = S64_VEL_AIR(e).z = 0.0F;
        e->posture.pos.y += EGG_ESCAPE_OFF_Y;
        ssb64s_set_air(e);
        ssb64_set_status(w, e, SSB64_ST_FALL, 0.0F, 1.0F, SSB64_PRESERVE_DAMAGEPLAYER);
        ssb64_set_timed_intangible(e, EGG_INTANGIBLE_TIMER);
    }
}

// ref: ftCommonYoshiEggProcPhysics: the mash counts against the egg's own countdown, 12 for each input; at zero the
// egg starts to break (and the effect's animation plays faster while it is being mashed)
static void yegg_physics(World *w, Entity *e)
{
    SSB64Ext *x = ssb64_ext(e);
    EggLayVars *v = CY(e);
    if (FLAG(e, 0) == 0) {
        s32 breakout_wait = x->breakout_wait;
        if (breakout_update(e)) {
            if (v->fx_alive) v->fx_speed = EGG_WIGGLE_ANIM_SPEED;
        } else if (v->fx_alive) v->fx_speed = 1.0F;
        v->breakout_wait -= ((breakout_wait - x->breakout_wait) * EGG_MASH_PER_INPUT);
        if (v->breakout_wait-- <= 0) {
            FLAG(e, 0) = 1;
            v->breakout_wait = EGG_ESCAPE_WAIT_DEFAULT;
        }
    }
    if (FLAG(e, 0) == 1 && v->fx_alive) {
        if (v->fx_force != FX_BREAK) ssb64_fx_state(w, e, SSB64_EFX_YOSHI_EGG_LAY, FX_BREAK);
        v->fx_force = FX_BREAK;
    }
    if (e->situation == SM_GROUND) ssb64s_phys_ground_friction(w, e);
    else ssb64s_phys_air_drift_fastfall(w, e);
    fx_update(v);   // the effect's own update runs after the fighters
}

// ref: ftCommonYoshiEggProcMap: grounded or airborne by the floor alone
static void yegg_map(World *w, Entity *e)
{
    if (e->situation == SM_GROUND) {
        if (!ssb64_env_ground(w, e, SM_EDGE_RUN_OFF)) e->situation = SM_AIR;
    } else if (ssb64_env_air(w, e, 0) & SM_ENV_LANDED) e->situation = SM_GROUND;
}

// ref: ftCommonYoshiEggProcTrap (via proc_trap, after the hit's damage): a hit on the egg wears it down, without a
// reaction (damage_kind None)
void ssb64_yoshi_egg_trap(World *w, Entity *e)
{
    (void)w;
    SSB64Ext *x = ssb64_ext(e);
    if (FLAG(e, 0) == 0) CY(e)->breakout_wait = (s32)((f32)CY(e)->breakout_wait - (EGG_TRAP_DAMAGE_MUL * (f32)x->damage_queue));
}

static const StateDef kYoshiCommonStates[] = {
    { "CaptureYoshi", SSB64_ST_CAPTUREYOSHI, -1, NULL, NULL, capture_physics, ssb64_map_project_floor },
    { "YoshiEgg", SSB64_ST_YOSHIEGG, -1, yegg_update, NULL, yegg_physics, yegg_map },
};
const StateDef *ssb64_yoshi_common_state(s32 status)
{
    for (u32 i = 0; i < SM_ARRAY_COUNT(kYoshiCommonStates); i++)
        if (kYoshiCommonStates[i].native_id == status) return &kYoshiCommonStates[i];
    return NULL;
}

// --- the table (ref: ftyoshistatus.h dFTYoshiSpecialStatusDescs; Appear is in the common table) --------------
#define S(id, name, upd, intr, phys_, map) [id - SSB64_ST_SPECIALSTART] = { name, id, -1, upd, intr, phys_, map }
static const StateDef kYoshiStates[] = {
    S(YOSHI_SPECIALHI, "SpecialHi", hi_update, NULL, hi_physics, hi_map),
    S(YOSHI_SPECIALAIRHI, "SpecialAirHi", air_hi_update, NULL, air_hi_physics, air_hi_map),
    S(YOSHI_SPECIALLWSTART, "SpecialLwStart", lw_start_update, NULL, lw_start_physics, lw_start_map),
    S(YOSHI_SPECIALLWLANDING, "SpecialLwLanding", lw_landing_update, NULL, ssb64s_phys_ground_friction,
      ssb64s_map_fall_on_ground_break),
    S(YOSHI_SPECIALAIRLWSTART, "SpecialAirLwStart", lw_start_update, NULL, lw_start_physics, lw_start_map),
    S(YOSHI_SPECIALAIRLWLOOP, "SpecialAirLwLoop", NULL, NULL, lw_loop_physics, lw_loop_map),
    S(YOSHI_SPECIALN, "SpecialN", ssb64s_anim_end_wait, NULL, ssb64s_phys_ground_friction, n_map),
    S(YOSHI_SPECIALNCATCH, "SpecialNCatch", n_catch_update, NULL, ssb64s_phys_ground_friction, n_catch_map),
    S(YOSHI_SPECIALNRELEASE, "SpecialNRelease", n_release_update, NULL, ssb64s_phys_ground_friction, n_release_map),
    S(YOSHI_SPECIALAIRN, "SpecialAirN", ssb64s_anim_end_fall, NULL, ssb64s_phys_air_friction, n_air_map),
    S(YOSHI_SPECIALAIRNCATCH, "SpecialAirNCatch", n_air_catch_update, NULL, ssb64s_phys_air_friction, n_air_catch_map),
    S(YOSHI_SPECIALAIRNRELEASE, "SpecialAirNRelease", n_air_release_update, NULL, ssb64s_phys_air_friction, n_air_release_map),
};

const StateDef *ssb64_yoshi_state(s32 status)
{
    s32 k = status - SSB64_ST_SPECIALSTART;
    if (k < 0 || k >= SM_ARRAY_COUNT(kYoshiStates) || !kYoshiStates[k].name) return NULL;
    return &kYoshiStates[k];
}

// The common special gates' per-fighter entries (ref: dFTCommonSpecial*StatusList[nFTKindYoshi]).
bool ssb64_yoshi_special(World *w, Entity *e, s32 which, bool enter)
{
    switch (which) {
    case SSB64_SPECIAL_HI: if (enter) hi_set(w, e); return true;
    case SSB64_SPECIAL_AIR_HI: if (enter) air_hi_set(w, e); return true;
    case SSB64_SPECIAL_LW: if (enter) lw_start_set(w, e); return true;
    case SSB64_SPECIAL_AIR_LW: if (enter) lw_air_start_set(w, e); return true;
    case SSB64_SPECIAL_N: if (enter) n_set(w, e); return true;
    case SSB64_SPECIAL_AIR_N: if (enter) n_air_set(w, e); return true;
    default: return false;
    }
}
