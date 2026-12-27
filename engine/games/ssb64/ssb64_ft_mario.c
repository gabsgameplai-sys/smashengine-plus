// ssb64_ft_mario.c — Mario's and Luigi's own special statuses and the fireball: the Fireball (special N,
// ground and air), the Super Jump Punch (special HI: the stick turn and lean at the start, the rise on the
// motion's TransN, the slow fall into FallSpecial) and the Mario Tornado (special LW: B tapped lifts him,
// once per air time, the stick steers it). Luigi has no files of his own: the game runs Mario's code for him
// (dFTCommonSpecial*StatusList), with his attributes, his motions and his fireball's table.
// ref: src/ft/ftchar/ftmario/ftmariospecialn.c, ftmariospecialhi.c, ftmariospeciallw.c, ftmario.h,
//      ftmariostatus.h; src/wp/wpmario/wpmariofireball.c
#include "ssb64_effect.h"
#include "ssb64_env.h"
#include "ssb64_math.h"
#include "ssb64_states.h"
#include "ssb64_weapon.h"

enum {
    MARIO_SPECIALN = 223, MARIO_SPECIALAIRN, MARIO_SPECIALHI, MARIO_SPECIALAIRHI, MARIO_SPECIALLW, MARIO_SPECIALAIRLW,
};
// ref: ftmario.h FTMARIO_*
#define FIREBALL_SPAWN_JOINT 16
#define SUPERJUMP_TURN_STICK_THRESHOLD 50   // the stick past this leans the rise
#define SUPERJUMP_TURN_MODEL_THRESHOLD 20   // ... past this he faces the stick
#define SUPERJUMP_AIR_DRIFT 0.6F
#define SUPERJUMP_LANDING_LAG 0.28F
#define SUPERJUMP_STICK_Y_PASS (-44)        // the stick below this drops through a platform at the fall
#define SUPERJUMP_FALL_GRAVITY 0.5F
#define SUPERJUMP_FALL_DECEL 0.95F
#define TORNADO_VEL_X_GROUND 0.025F
#define TORNADO_VEL_X_AIR 0.03F
#define TORNADO_VEL_X_CLAMP 17.0F
#define TORNADO_VEL_Y_CLAMP 40.0F
#define TORNADO_VEL_Y_BASE 15.0F
#define TORNADO_VEL_Y_TAP 22.0F
#define TORNADO_VEL_Y_START (-7.0F)         // ftMarioSpecialLwSetStatus
#define TORNADO_FRICTION_STEP 2.0F

#define LR(e) S64_LR(e)
#define FLAG(e, i) S64_FLAG(e, i)
#define PV(e) (&S64_PASSIVE(e)->mario)
#define CLC_RAD(d) F_CLC_DTOR32(d)

static bool is_luigi(const World *w, const Entity *e) { return ssb64_char(w, e)->base.kind == 4; }   // nFTKindLuigi

// ref: ftmario.h ftMarioSpecialHiStatusVars / ftMarioSpecialLwStatusVars (the one union: a ground / air switch
// of the same move keeps them). The tornado's dust timer is presentation (its effects) and not kept.
typedef struct MarioVars { s32 is_air_bool; f32 friction; } MarioVars;
#define MV(e) S64_VARS(e, MarioVars)

// --- the fireball (ref: wpmariofireball.c) -------------------------------------------------------------

// ref: dWPMarioFireballWeaponAttributes (code data): Mario's, then Luigi's (the US build)
typedef struct FireballAttrs {
    s32 lifetime;
    f32 vel_terminal, vel_min, gravity, collide_rebound, rotate_speed, angle_ground, angle_air, vel_base;
} FireballAttrs;
static const FireballAttrs kFireball[2] = {
    { 140, 55.0F, 30.0F, 1.2F, 0.85F, CLC_RAD(20.0F), CLC_RAD(-5.0F), CLC_RAD(-5.0F), 50.0F },
    { 80, 55.0F, 30.0F, 0.0F, 0.85F, CLC_RAD(25.0F), CLC_RAD(0.0F), CLC_RAD(0.0F), 36.0F },
};
// ref: wptypes.h wpMarioWeaponVarsFireball (+ WPStruct.lifetime)
typedef struct FireballVars { s32 lifetime, index; } FireballVars;
static FireballVars *FV(Entity *wp) { return (FireballVars *)ssb64_weapon(wp)->vars; }
_Static_assert(sizeof(FireballVars) <= sizeof(((SSB64Weapon *)0)->vars), "weapon vars");

static void fireball_fx(World *w, Entity *wp, u32 efx, f32 f1)
{
    if (ssb64_fx_live(w)) ssb64_fx_at(w, wp, efx, wp->posture.pos, 0, f1, 0);
}

// ref: wpMainVelSetModelPitch
static void model_pitch(Entity *wp)
{
    ssb64_weapon(wp)->rotate.y = (wp->kin.ch[KIN_SELF].x >= 0.0F) ? F_CST_DTOR32(90.0F) : F_CST_DTOR32(-90.0F);
}

// ref: wpMarioFireballProcUpdate: the lifetime, then gravity under the terminal speed (wpMainApplyGravityClampTVel:
// the speed's length, not just its y), and the spin
static bool fireball_update(World *w, Entity *wp)
{
    FireballVars *v = FV(wp);
    if (--v->lifetime == 0) {   // wpMainDecLifeCheckExpire
        fireball_fx(w, wp, SSB64_EFX_DUST_EXPAND_SMALL, 1.0F);
        return true;
    }
    const FireballAttrs *a = &kFireball[v->index];
    Vec3 *vel = &wp->kin.ch[KIN_SELF];
    vel->y -= a->gravity;
    f32 mag = ssb64_sqrtf((vel->x * vel->x) + (vel->y * vel->y));   // lbCommonMag2D
    if (mag > a->vel_terminal) {
        vel->x = (vel->x / mag) * a->vel_terminal;   // lbCommonNormDist2D, lbCommonScale2D
        vel->y = (vel->y / mag) * a->vel_terminal;
    }
    ssb64_weapon(wp)->rotate.x += a->rotate_speed;
    return false;
}

// ref: lbCommonSim2D / lbCommonReflect2D
static f32 sim2d(Vec3 a, Vec3 b)
{
    f32 ma = ssb64_sqrtf((a.x * a.x) + (a.y * a.y)), mb = ssb64_sqrtf((b.x * b.x) + (b.y * b.y));
    return ((a.x * b.x) + (a.y * b.y)) / (mb + ma);
}
static void reflect2d(Vec3 *a, Vec3 b)
{
    f32 d = ((b.x * a->x) + (b.y * a->y)) * -2.0F;
    a->x = a->x + (b.x * d);
    a->y = a->y + (b.y * d);
}

// ref: wpMarioFireballProcMap: wpMapTestAll, then wpMapCheckAllRebound over the walls, ceiling and floor newly
// touched this frame (the speed turned about each normal it is heading into, then scaled by 0.85 once); a bounce
// that leaves it slower than vel_min ends it
static bool fireball_map(World *w, Entity *wp)
{
    env_air(w, wp, SM_AIR_PROJECT);   // wpMapTestAll: contacts without landing
    const CollState *c = &wp->coll;
    u32 hit = (c->mask_prev ^ c->mask_curr) & c->mask_curr;
    const FireballAttrs *a = &kFireball[FV(wp)->index];
    Vec3 *vel = &wp->kin.ch[KIN_SELF];
    bool rebound = false;
    if ((hit & SM_COLL_LWALL) && sim2d(*vel, v3(c->lwall_normal.x, c->lwall_normal.y, 0.0F)) < 0.0F) {
        reflect2d(vel, v3(c->lwall_normal.x, c->lwall_normal.y, 0.0F));
        rebound = true;
    }
    if ((hit & SM_COLL_RWALL) && sim2d(*vel, v3(c->rwall_normal.x, c->rwall_normal.y, 0.0F)) < 0.0F) {
        rebound = true;
        reflect2d(vel, v3(c->rwall_normal.x, c->rwall_normal.y, 0.0F));
    }
    if ((hit & SM_COLL_CEIL) && sim2d(*vel, v3(c->ceil_normal.x, c->ceil_normal.y, 0.0F)) < 0.0F) {
        rebound = true;
        reflect2d(vel, v3(c->ceil_normal.x, c->ceil_normal.y, 0.0F));
    }
    if ((hit & SM_COLL_FLOOR) && sim2d(*vel, v3(c->floor_normal.x, c->floor_normal.y, 0.0F)) < 0.0F) {
        rebound = true;
        reflect2d(vel, v3(c->floor_normal.x, c->floor_normal.y, 0.0F));
    }
    if (!rebound) return false;
    vel->x *= a->collide_rebound;   // lbCommonScale2D
    vel->y *= a->collide_rebound;
    if (ssb64_sqrtf((vel->x * vel->x) + (vel->y * vel->y)) < a->vel_min) {
        fireball_fx(w, wp, SSB64_EFX_DUST_EXPAND_SMALL, 1.0F);
        return true;
    }
    model_pitch(wp);
    fireball_fx(w, wp, SSB64_EFX_FIRE_GRIND, 0.0F);
    return false;
}

// ref: wpMarioFireballProcHit (also its proc_shield, proc_setoff and proc_absorb)
static bool fireball_hit(World *w, Entity *wp)
{
    fireball_fx(w, wp, SSB64_EFX_SPARKLE_WHITE, 0.0F);
    return true;
}

// ref: wpMarioFireballProcHop: turned off the shield by twice the contact angle
static bool fireball_hop(World *w, Entity *wp)
{
    (void)w;
    SSB64Weapon *x = ssb64_weapon(wp);
    wp->kin.ch[KIN_SELF] = ssb64_rotate_about(wp->kin.ch[KIN_SELF], x->shield_collide_dir, x->shield_collide_angle * 2);
    model_pitch(wp);
    return false;
}

// ref: wpMarioFireballProcReflector: the lifetime starts over
static bool fireball_reflector(World *w, Entity *wp)
{
    FV(wp)->lifetime = kFireball[FV(wp)->index].lifetime;
    ssb64_weapon_reflector_set_lr(w, wp);
    model_pitch(wp);
    return false;
}

const SSB64WeaponDesc kSSB64WeaponFireball = {
    .kind = SSB64_WP_FIREBALL, .name = "fireball",
    .proc_update = fireball_update, .proc_map = fireball_map, .proc_hit = fireball_hit, .proc_shield = fireball_hit,
    .proc_hop = fireball_hop, .proc_setoff = fireball_hit, .proc_reflector = fireball_reflector,
    .proc_absorb = fireball_hit, .pierce = false, .stage_end = false,
};

// ref: wpMarioFireballMakeWeapon (WEAPON_FLAG_COLLPROJECT | WEAPON_FLAG_PARENT_FIGHTER)
static void fireball_make(World *w, Entity *e, Vec3 pos, s32 index)
{
    // (Kirby's copied Fireball: the attributes are Mario's or Luigi's by the index, whoever throws it)
    const SSB64Char *kc = ssb64_char(w, e);
    vaddr32 ov = (kc->base.kind == 8) ? kc->kirby_attr[index ? SSB64_KATTR_LUIGI_FIREBALL : SSB64_KATTR_MARIO_FIREBALL] : 0;
    Entity *wp = ssb64_weapon_make_attr(w, e, SSB64_WP_FIREBALL, pos, true, ov);
    if (!wp) return;
    const FireballAttrs *a = &kFireball[index];
    FireballVars *v = FV(wp);
    v->index = index;
    v->lifetime = a->lifetime;
    f32 angle = (e->situation == SM_AIR) ? a->angle_air : a->angle_ground;
    wp->kin.ch[KIN_SELF] = v3(a->vel_base * __cosf(angle) * (f32)LR(e), a->vel_base * __sinf(angle), 0.0F);
    model_pitch(wp);
}

void ssb64_mario_fireball_make(World *w, Entity *e, Vec3 pos, s32 index) { fireball_make(w, e, pos, index); }   // Kirby's copies

// --- special N: the Fireball (ref: ftmariospecialn.c) ---------------------------------------------------

// ref: ftMarioSpecialNProcAccessory: the script's flag 0 throws the ball from joint 16 (Luigi's: his own table)
void ssb64_mario_n_accessory(World *w, Entity *e)
{
    if (FLAG(e, 0) == 0) return;
    FLAG(e, 0) = 0;
    SSB64Ext *x = ssb64_ext(e);
    Vec3 pos = ssb64_skel_point(&ssb64_char(w, e)->skel, &x->tree, e->pose.bone, e->posture.pos, e->posture.rot,
                                FIREBALL_SPAWN_JOINT, v3(0.0F, 0.0F, 0.0F));
    fireball_make(w, e, pos, is_luigi(w, e) ? 1 : 0);
}

// ref: ftMarioSpecialNProcUpdate
static void n_update(World *w, Entity *e) { if (S64_ANIM_FRAME(e) <= 0.0F) ssb64s_wait_or_fall(w, e); }

// ref: ftMarioSpecialNProcMap -> ftMarioSpecialNSwitchStatusAir / ftMarioSpecialAirNProcMap -> ...SwitchStatusGround
static void n_map(World *w, Entity *e)
{
    if (ssb64s_map_on_edge(w, e)) return;   // mpCommonProcFighterOnEdge
    ssb64s_set_air(e);
    ssb64_set_status(w, e, MARIO_SPECIALAIRN, S64_ANIM_FRAME(e), 1.0F, SSB64_PRESERVE_COLANIM);
    ssb64s_clamp_air_x_max(w, e);
    ssb64_ext(e)->proc_accessory = SSB64_PROC_ACCESSORY_MARIO_N;
}
static void n_air_map(World *w, Entity *e)
{
    if (!(ssb64_env_air(w, e, 0) & SM_ENV_LANDED)) return;   // mpCommonProcFighterLanding
    ssb64s_set_ground(e);
    ssb64_set_status(w, e, MARIO_SPECIALN, S64_ANIM_FRAME(e), 1.0F, SSB64_PRESERVE_COLANIM);
    ssb64_ext(e)->proc_accessory = SSB64_PROC_ACCESSORY_MARIO_N;
}

// ref: ftMarioSpecialNSetStatus / ftMarioSpecialAirNSetStatus (+ ftMarioSpecialNInitStatusVars)
static void n_set(World *w, Entity *e)
{
    ssb64_set_status(w, e, MARIO_SPECIALN, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    ssb64_play_anim_events(w, e);
    FLAG(e, 0) = 0;
    ssb64_ext(e)->proc_accessory = SSB64_PROC_ACCESSORY_MARIO_N;
}
static void n_air_set(World *w, Entity *e)
{
    ssb64_set_status(w, e, MARIO_SPECIALAIRN, 0.0F, 1.0F, SSB64_PRESERVE_FASTFALL);
    ssb64_play_anim_events(w, e);
    FLAG(e, 0) = 0;
    ssb64_ext(e)->proc_accessory = SSB64_PROC_ACCESSORY_MARIO_N;
}

// --- special HI: the Super Jump Punch (ref: ftmariospecialhi.c) -----------------------------------------

// ref: ftMarioSpecialHiProcUpdate: the end of the motion is helpless (FallSpecial: drift 0.6 of the air speed,
// the fall not accelerating, a landing always laggy, 0.28 of the landing's animation, no interrupt)
static void hi_update(World *w, Entity *e)
{
    if (S64_ANIM_FRAME(e) <= 0.0F) ssb64_fallspecial_set(w, e, SUPERJUMP_AIR_DRIFT, false, true, SUPERJUMP_LANDING_LAG, false);
}

// ref: ftMarioSpecialHiProcInterrupt: until the script's flag 1 (the rise is over) the stick leans the flight by
// rotating TransN, which the rise follows; the rotation only ever grows. The script's flag 2 turns him to the stick.
static void hi_interrupt(World *w, Entity *e)
{
    (void)w;
    SSB64Ext *x = ssb64_ext(e);
    if (FLAG(e, 1) == 0) {
        s32 stick_x = s64_iabs(S64_STICK_X(e));
        if (stick_x > SUPERJUMP_TURN_STICK_THRESHOLD) {
            stick_x = (S64_STICK_X(e) > 0) ? SUPERJUMP_TURN_STICK_THRESHOLD : -SUPERJUMP_TURN_STICK_THRESHOLD;
            f32 rot_z = (f32)(S64_STICK_X(e) - stick_x) * SUPERJUMP_AIR_DRIFT;
            rot_z = -CLC_RAD(rot_z);
            f32 stick_rot = (rot_z < 0.0F) ? -rot_z : rot_z;
            f32 joint_rot = (x->transn_rot_z < 0.0F) ? -x->transn_rot_z : x->transn_rot_z;
            if (joint_rot < stick_rot) x->transn_rot_z = rot_z;   // the TransN joint's rotate.z
        }
    }
    if (FLAG(e, 2) != 0) {
        FLAG(e, 2) = 0;
        if (s64_iabs(S64_STICK_X(e)) > SUPERJUMP_TURN_MODEL_THRESHOLD) {
            LR(e) = (S64_STICK_X(e) >= 0) ? +1 : -1;                       // ftParamSetStickLR
            e->posture.rot.y = (f32)LR(e) * F_CST_DTOR32(90.0F);           // TopN's rotate.y
        }
    }
}

// ref: ftMarioSpecialHiProcPhysics: the motion's TransN carries the rise (the script makes him airborne with
// SetAirJumpMax); then, from flag 1, the slow fall
static void hi_physics(World *w, Entity *e)
{
    if (MV(e)->is_air_bool == 0) {
        if (e->situation == SM_AIR) S64_VEL_AIR(e) = ssb64s_air_vel_transn(e);   // ftPhysicsApplyAirVelTransNAll
        else ssb64s_phys_ground_transn(w, e);                                   // ftPhysicsApplyGroundVelTransN
    } else if (FLAG(e, 1) != 0) {
        S64_VEL_AIR(e) = ssb64s_air_vel_transn(e);
        S64_VEL_AIR(e).x *= SUPERJUMP_FALL_DECEL;
        S64_VEL_AIR(e).y *= SUPERJUMP_FALL_DECEL;
        S64_VEL_AIR(e).z *= SUPERJUMP_FALL_DECEL;
    } else {
        ssb64s_gravity(e, SUPERJUMP_FALL_GRAVITY, ATTR(w, e, tvel_base));
        if (!ssb64s_air_x_dec(e, ATTR(w, e, air_speed_max_x))) ssb64s_air_x_friction(e, ATTR(w, e, air_friction));
    }
}

// ref: ftMarioSpecialHiProcMap: in the air, a rise (or flag 1 not yet set) only touches the stage; the fall lands
// on it (a platform is passed through with the stick below -44, ftMarioSpecialHiProcPass) or catches a ledge
static void hi_map(World *w, Entity *e)
{
    if (e->situation == SM_AIR) {
        if ((FLAG(e, 1) == 0) || (S64_VEL_AIR(e).y >= 0.0F)) {
            ssb64_env_air(w, e, SM_AIR_PROJECT);   // mpCommonCheckFighterProject
            return;
        }
        u32 pass = (S64_STICK_Y(e) < SUPERJUMP_STICK_Y_PASS) ? SM_AIR_DROP_PASS : 0;
        u32 ev = ssb64_env_air(w, e, ssb64s_cliff_flag(e) | pass);   // mpCommonCheckFighterPassCliff
        if (ev & SM_ENV_CLIFF) ssb64s_cliffcatch_set(w, e);
        else if (ev & SM_ENV_LANDED) ssb64_landingfallspecial_set(w, e, false, SUPERJUMP_LANDING_LAG);
    } else ssb64s_map_fall_on_edge_break(w, e);
}

// ref: ftMarioSpecialHiSetStatus / ftMarioSpecialAirHiSetStatus (+ ftMarioSpecialHiInitStatusVars)
static void hi_set(World *w, Entity *e)
{
    FLAG(e, 1) = FLAG(e, 2) = 0;
    MV(e)->is_air_bool = 0;
    ssb64_set_status(w, e, MARIO_SPECIALHI, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    ssb64_play_anim_events(w, e);
}
static void hi_air_set(World *w, Entity *e)
{
    FLAG(e, 1) = FLAG(e, 2) = 0;
    MV(e)->is_air_bool = 1;
    S64_VEL_AIR(e).y = 0.0F;
    S64_VEL_AIR(e).x /= 1.5F;
    ssb64_set_status(w, e, MARIO_SPECIALAIRHI, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    ssb64_play_anim_events(w, e);
}

// --- special LW: the Mario Tornado (ref: ftmariospeciallw.c) --------------------------------------------

// ref: ftMarioSpecialLwUpdateFriction: from the script's flag 1 the speed limit shrinks by 2 more each frame
static f32 lw_friction(Entity *e, f32 vel)
{
    if (FLAG(e, 1) != 0) {
        MV(e)->friction -= TORNADO_FRICTION_STEP;
        vel += MV(e)->friction;
        if (vel < 0.0F) vel = 0.0F;
    }
    return vel;
}

// ref: ftMarioSpecialAirLwSetDisableRise: the script's flag 3 (B taps lift) off
static void lw_disable_rise(Entity *e) { FLAG(e, 3) = 0; }

// ref: ftMarioSpecialLwProcUpdate (the dust effects it times are presentation)
static void lw_update(World *w, Entity *e) { ssb64s_anim_end_wait(w, e); }

// ref: ftMarioSpecialAirLwProcUpdate: the script's flag 2 spends the air tornado's lift for this air time
static void lw_air_update(World *w, Entity *e)
{
    if (FLAG(e, 2) != 0) {
        FLAG(e, 2) = 0;
        PV(e)->is_expend_tornado = 1;
    }
    ssb64s_anim_end_fall(w, e);
}

static void lw_air_switch(World *w, Entity *e);

// ref: ftMarioSpecialLwProcPhysics: along the ground by the stick; a B tap while the script allows it lifts off
static void lw_physics(World *w, Entity *e)
{
    (void)w;
    f32 clamp = lw_friction(e, TORNADO_VEL_X_CLAMP);
    S64_VEL_GROUND(e).x += ((f32)S64_STICK_X(e) * TORNADO_VEL_X_GROUND * (f32)LR(e));   // ...ClampGroundVelStickRange(0)
    if (S64_VEL_GROUND(e).x < -clamp) S64_VEL_GROUND(e).x = -clamp;
    else if (S64_VEL_GROUND(e).x > clamp) S64_VEL_GROUND(e).x = clamp;
    ssb64s_ground_transfer_air(e);
    if ((FLAG(e, 3) != 0) && (e->input.tap & SM_BTN_B)) {
        S64_VEL_AIR(e).y += TORNADO_VEL_Y_TAP;
        lw_air_switch(w, e);
    }
}

// ref: ftMarioSpecialAirLwProcPhysics
static void lw_air_physics(World *w, Entity *e)
{
    if ((PV(e)->is_expend_tornado == 0) && (FLAG(e, 3) != 0) && (e->input.tap & SM_BTN_B)) {
        S64_VEL_AIR(e).y += TORNADO_VEL_Y_TAP;   // ftPhysicsAddClampAirVelY
        if (S64_VEL_AIR(e).y > TORNADO_VEL_Y_CLAMP) S64_VEL_AIR(e).y = TORNADO_VEL_Y_CLAMP;
    }
    ssb64s_gravity(e, ATTR(w, e, gravity), ATTR(w, e, tvel_base));   // ftPhysicsApplyGravityDefault
    ssb64s_air_x_stick(e, 0, TORNADO_VEL_X_AIR, lw_friction(e, TORNADO_VEL_X_CLAMP));
}

// ref: ftMarioSpecialLwProcMap (mpCommonProcFighterOnFloor) / ftMarioSpecialAirLwProcMap (mpCommonProcFighterLanding)
static void lw_map(World *w, Entity *e)
{
    if (!ssb64_env_ground(w, e, SM_EDGE_RUN_OFF)) lw_air_switch(w, e);
}

// ref: ftMarioSpecialLwSwitchStatusAir: rising off the ground, or running off its edge
static void lw_air_switch(World *w, Entity *e)
{
    lw_disable_rise(e);
    ssb64s_set_air(e);
    ssb64_set_status(w, e, MARIO_SPECIALAIRLW, S64_ANIM_FRAME(e), 1.0F, SSB64_PRESERVE_NONE);   // (PRESERVE_RUMBLE)
    if (S64_VEL_AIR(e).y > TORNADO_VEL_Y_CLAMP) S64_VEL_AIR(e).y = TORNADO_VEL_Y_CLAMP;          // ftPhysicsClampAirVelY
    if (S64_VEL_AIR(e).x < -TORNADO_VEL_X_CLAMP) S64_VEL_AIR(e).x = -TORNADO_VEL_X_CLAMP;        // ftPhysicsClampAirVelX
    else if (S64_VEL_AIR(e).x > TORNADO_VEL_X_CLAMP) S64_VEL_AIR(e).x = TORNADO_VEL_X_CLAMP;
}

// ref: ftMarioSpecialAirLwSwitchStatusGround: landing carries the tornado on along the ground
static void lw_air_map(World *w, Entity *e)
{
    if (!(ssb64_env_air(w, e, 0) & SM_ENV_LANDED)) return;
    lw_disable_rise(e);
    ssb64s_set_ground(e);
    ssb64_set_status(w, e, MARIO_SPECIALLW, S64_ANIM_FRAME(e), 1.0F, SSB64_PRESERVE_NONE);
    if (S64_VEL_GROUND(e).x < -TORNADO_VEL_X_CLAMP) S64_VEL_GROUND(e).x = -TORNADO_VEL_X_CLAMP;   // ftPhysicsClampGroundVel
    else if (S64_VEL_GROUND(e).x > TORNADO_VEL_X_CLAMP) S64_VEL_GROUND(e).x = TORNADO_VEL_X_CLAMP;
}

// ref: ftMarioSpecialLwInitStatusVars
static void lw_init_vars(Entity *e)
{
    FLAG(e, 1) = FLAG(e, 2) = 0;
    MV(e)->friction = 0.0F;
}

// ref: ftMarioSpecialLwSetStatus: from the ground the game enters the *air* tornado status at once (the fighter
// airborne, its fall set to -7; the script's first frame allows a B tap, which is the press that started it)
static void lw_set(World *w, Entity *e)
{
    lw_disable_rise(e);
    ssb64s_set_air(e);
    ssb64_set_status(w, e, MARIO_SPECIALAIRLW, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    ssb64_play_anim_events(w, e);
    S64_VEL_AIR(e).y = TORNADO_VEL_Y_START;
    if (S64_VEL_AIR(e).x < -TORNADO_VEL_X_CLAMP) S64_VEL_AIR(e).x = -TORNADO_VEL_X_CLAMP;
    else if (S64_VEL_AIR(e).x > TORNADO_VEL_X_CLAMP) S64_VEL_AIR(e).x = TORNADO_VEL_X_CLAMP;
    lw_init_vars(e);
}

// ref: ftMarioSpecialAirLwSetStatus: the lift (the first air tornado of an air time is -7 + a tap's 22; once
// spent, 15 and no taps)
static void lw_air_set(World *w, Entity *e)
{
    lw_disable_rise(e);
    ssb64_set_status(w, e, MARIO_SPECIALAIRLW, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    ssb64_play_anim_events(w, e);
    f32 tap = (PV(e)->is_expend_tornado != 0) ? 0.0F : TORNADO_VEL_Y_TAP;
    S64_VEL_AIR(e).y = (TORNADO_VEL_Y_BASE - tap);
    if (S64_VEL_AIR(e).x < -TORNADO_VEL_X_CLAMP) S64_VEL_AIR(e).x = -TORNADO_VEL_X_CLAMP;
    else if (S64_VEL_AIR(e).x > TORNADO_VEL_X_CLAMP) S64_VEL_AIR(e).x = TORNADO_VEL_X_CLAMP;
    lw_init_vars(e);
}

// --- the table (ref: ftmariostatus.h dFTMarioSpecialStatusDescs; Attack13 is in ssb64_attack.c) ----------
#define S(id, name, upd, intr, phys, map) [id - SSB64_ST_SPECIALSTART] = { name, id, -1, upd, intr, phys, map }
static const StateDef kMarioStates[] = {
    S(MARIO_SPECIALN, "SpecialN", n_update, NULL, ssb64s_phys_ground_friction, n_map),
    S(MARIO_SPECIALAIRN, "SpecialAirN", n_update, NULL, ssb64s_phys_air_drift, n_air_map),
    S(MARIO_SPECIALHI, "SpecialHi", hi_update, hi_interrupt, hi_physics, hi_map),
    S(MARIO_SPECIALAIRHI, "SpecialAirHi", hi_update, hi_interrupt, hi_physics, hi_map),
    S(MARIO_SPECIALLW, "SpecialLw", lw_update, NULL, lw_physics, lw_map),
    S(MARIO_SPECIALAIRLW, "SpecialAirLw", lw_air_update, NULL, lw_air_physics, lw_air_map),
};

const StateDef *ssb64_mario_special_state(s32 status)
{
    s32 k = status - SSB64_ST_SPECIALSTART;
    if (k < 0 || k >= SM_ARRAY_COUNT(kMarioStates) || !kMarioStates[k].name) return NULL;
    return &kMarioStates[k];
}

// The common special gates' per-fighter entries (ref: dFTCommonSpecial*StatusList[nFTKindMario / nFTKindLuigi]).
bool ssb64_mario_special(World *w, Entity *e, s32 which, bool enter)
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
