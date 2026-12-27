// ssb64_ft_link.c — Link's own statuses and weapons: the Boomerang (special N: thrown, slowed, turned and homed
// back to him, caught), the Spin Attack (special HI: its weapon following him, ground and air) and the Bomb
// (special LW; ssb64_link_bomb.c has the item).
// ref: src/ft/ftchar/ftlink/ftlinkspecialn.c, ftlinkspecialhi.c, ftlinkspeciallw.c, ftlink.h, ftlinkstatus.h;
//      src/wp/wplink/wplinkboomerang.c, wplinkspinattack.c; src/wp/wpvars.h WPBOOMERANG_*, WPSPINATTACK_*
#include "ssb64_effect.h"
#include "ssb64_env.h"
#include "ssb64_item.h"
#include "ssb64_math.h"
#include "ssb64_states.h"
#include "ssb64_weapon.h"
#include "sm_xhit.h"

enum { LINK_SPECIALHI = 226, LINK_SPECIALHIEND, LINK_SPECIALAIRHI, LINK_SPECIALN, LINK_SPECIALNGET, LINK_SPECIALNEMPTY,
       LINK_SPECIALAIRN, LINK_SPECIALAIRNRETURN, LINK_SPECIALAIRNEMPTY, LINK_SPECIALLW, LINK_SPECIALAIRLW };

#define LR(e) S64_LR(e)
#define FLAG(e, i) S64_FLAG(e, i)
#define PV(e) (&S64_PASSIVE(e)->link)

// ref: ftlink.h FTLINK_BOOMERANG_*, FTLINK_SPINATTACK_* (the US values; REGION_US)
#define BOOMERANG_SMASH_BUFFER 8        // frames of smash input buffer
#define BOOMERANG_SMASH_STICK_MIN 56    // minimum x of the stick for a smash throw
#define SPINATTACK_FLAG_SIZE_2 120.0F
#define SPINATTACK_FLAG_SIZE_3 100.0F
#define SPINATTACK_FLAG_SIZE_4 80.0F
#define SPINATTACK_GRAVITY_MUL 0.23F
#define SPINATTACK_AIR_DRIFT_MUL 0.5F
#define SPINATTACK_AIR_VEL_Y 69.0F
#define SPINATTACK_FALLSPECIAL_DRIFT 0.6F
#define SPINATTACK_LANDING_LAG 0.65F
#define AIRDRIFT_CLAMP_RANGE_MIN 8      // FTPHYSICS_AIRDRIFT_CLAMP_RANGE_MIN

// ref: wpvars.h WPBOOMERANG_*, WPSPINATTACK_*
#define WPBOOMERANG_OFF_X 150.0F
#define WPBOOMERANG_OFF_Y 290.0F
#define WPBOOMERANG_HOMING_ANGLE_MAX F_CST_DTOR32(1.5F)
#define WPBOOMERANG_HOMING_ANGLE_MIN F_CST_DTOR32(0.75F)
#define WPBOOMERANG_VEL_SMASH 114.0F
#define WPBOOMERANG_VEL_TILT 85.0F
#define WPBOOMERANG_RETURN_DAMAGE 8
#define WPBOOMERANG_ANGLE_STICK_THRESHOLD 10
#define WPBOOMERANG_LIFETIME_SMASH 190
#define WPBOOMERANG_LIFETIME_TILT 160
#define WPBOOMERANG_LIFETIME_REFLECT 100
#define WPSPINATTACK_LIFETIME 100
#define WPSPINATTACK_EXTEND_POS_COUNT 4
#define WPSPINATTACK_VEL 28.0F
#define WPSPINATTACK_VEL_CLAMP 0.4F
#define WPSPINATTACK_OFF_X 40.0F
#define WPSPINATTACK_OFF_Y 80.0F
#define WPSPINATTACK_ANGLE F_CLC_DTOR32(10.0F)

// --- the Boomerang weapon (ref: wplinkboomerang.c) ---------------------------------------------------------

enum { BOOM_RETURN = 1 << 0, BOOM_DESTROY = 1 << 1, BOOM_FORWARD = 1 << 2, BOOM_UNK2 = 1 << 3, BOOM_UNK3 = 1 << 4,
       BOOM_REFLECT = 1 << 5 };   // ref: wpLinkBoomerangFlags
// ref: wpvars.h wpLinkWeaponVarsBoomerang (+ WPStruct.lifetime); the parent as a handle
typedef struct BoomVars {
    EntityHandle parent;
    s32 lifetime;
    f32 default_angle, homing_angle;
    u8 flyforward_timer, homing_delay, flags, adjust_angle_delay;
} BoomVars;
_Static_assert(sizeof(BoomVars) <= sizeof(((SSB64Weapon *)0)->vars), "weapon vars");
static BoomVars *BM(Entity *wp) { return (BoomVars *)ssb64_weapon(wp)->vars; }

// ref: ftLinkSpecialNDestroyBoomerang's test: the boomerang Link still has out (boomerang_gobj != NULL)
// (Kirby with Link's ability keeps his in his own passive vars as an entity index: ftKirbyCopyLinkSpecialN*, the same code
// on the statuses 287..292, which are Link's 229..234 plus 58)
#define COPYLINK_OFF 58
static bool is_kirby(const World *w, const Entity *e) { return ssb64_char(w, e)->base.kind == 8; }
static s32 nb(const Entity *e) { return e->sm.id >= LINK_SPECIALN + COPYLINK_OFF ? COPYLINK_OFF : 0; }
static Entity *boomerang_of(World *w, Entity *e)
{
    if (is_kirby(w, e)) {
        s32 i = S64_PASSIVE(e)->kirby.copylink_boomerang;
        if (i < 0 || i >= w->nentities) return NULL;
        Entity *wp = &w->entities[i];
        if (wp->kind != SM_KIND_ARTICLE || wp->game != SM_GAME_SSB64 || wp->art.kind != SSB64_WP_BOOMERANG) return NULL;
        return (BM(wp)->parent == entity_handle(w, e)) ? wp : NULL;
    }
    EntityHandle h = PV(e)->boomerang;
    if (h == SM_NO_ENTITY) return NULL;
    Entity *wp = world_entity(w, h);
    if (!wp || wp->kind != SM_KIND_ARTICLE || wp->game != SM_GAME_SSB64 || wp->art.kind != SSB64_WP_BOOMERANG) return NULL;
    return wp;
}

// ref: wpLinkBoomerangClearGObjs
static void boom_clear_gobjs(World *w, Entity *wp)
{
    BoomVars *v = BM(wp);
    if (v->parent == SM_NO_ENTITY) return;
    Entity *fp = world_entity(w, v->parent);
    if (fp && fp->kind == SM_KIND_FIGHTER) {
        if (is_kirby(w, fp)) S64_PASSIVE(fp)->kirby.copylink_boomerang = -1;
        else PV(fp)->boomerang = SM_NO_ENTITY;
    }
    v->parent = SM_NO_ENTITY;
}

static Entity *boom_parent(World *w, Entity *wp)
{
    EntityHandle h = BM(wp)->parent;
    if (h == SM_NO_ENTITY) return NULL;
    Entity *fp = world_entity(w, h);
    return (fp && fp->kind == SM_KIND_FIGHTER && fp->game == SM_GAME_SSB64) ? fp : NULL;
}

static void boom_clamp_angle_360(f32 *angle)
{
    if (*angle > F_CST_DTOR32(360.0F)) *angle -= F_CST_DTOR32(360.0F);
    else if (*angle < F_CST_DTOR32(-360.0F)) *angle += F_CST_DTOR32(360.0F);
}

// ref: wpLinkBoomerangSetReturnVars
static void boom_set_return(World *w, Entity *wp, bool angle_max)
{
    (void)w;
    BoomVars *v = BM(wp);
    v->flags |= BOOM_RETURN;
    ssb64_weapon(wp)->damage = WPBOOMERANG_RETURN_DAMAGE;
    v->default_angle -= F_CST_DTOR32(180.0F);
    if (v->default_angle < 0.0F) v->default_angle += F_CST_DTOR32(360.0F);
    wp->posture.facing = -wp->posture.facing;
    v->flyforward_timer = 140;
    v->homing_angle = angle_max ? WPBOOMERANG_HOMING_ANGLE_MAX : WPBOOMERANG_HOMING_ANGLE_MIN;
    // (the child DObj's texture is turned off, and the return's sound: presentation)
}

static f32 boom_speed(const Entity *wp)
{
    const Vec3 *vel = &wp->kin.ch[KIN_SELF];
    return ssb64_sqrtf((vel->x * vel->x) + (vel->y * vel->y));
}

// ref: wpLinkBoomerangAddVelSqrt / wpLinkBoomerangSubVelSqrt
static f32 boom_add_vel(const Entity *wp, f32 add)
{
    f32 s = boom_speed(wp) + add;
    return (s > 90.0F) ? 90.0F : s;
}
static f32 boom_sub_vel(const Entity *wp, f32 sub)
{
    f32 s = boom_speed(wp) - sub;
    return (s < 10.0F) ? 10.0F : s;
}

// ref: wpLinkBoomerangUpdateVelLR
static void boom_update_vel_lr(Entity *wp, f32 mul)
{
    BoomVars *v = BM(wp);
    wp->kin.ch[KIN_SELF].x = __cosf(v->default_angle) * mul;
    wp->kin.ch[KIN_SELF].y = __sinf(v->default_angle) * mul;
    wp->posture.facing = ((v->default_angle > F_CST_DTOR32(90.0F)) && (v->default_angle < F_CST_DTOR32(270.0F))) ? -1 : +1;
}

// ref: wpLinkBoomerangClampAngleForward
static void boom_clamp_angle_forward(f32 *angle)
{
    if ((*angle > F_CST_DTOR32(30.0F)) && (*angle <= F_CST_DTOR32(90.0F))) *angle = F_CST_DTOR32(30.0F);
    else if ((*angle < F_CST_DTOR32(150.0F)) && (*angle >= F_CST_DTOR32(90.0F))) *angle = F_CST_DTOR32(150.0F);
    else if ((*angle > F_CLC_DTOR32(210.0F)) && (*angle <= F_CST_DTOR32(270.0F))) *angle = F_CLC_DTOR32(210.0F);
    else if ((*angle < F_CLC_DTOR32(330.0F)) && (*angle >= F_CST_DTOR32(270.0F))) *angle = F_CLC_DTOR32(330.0F);
}

// ref: wpLinkBoomerangGetDistUpdateAngle: the distance to the point 290 above Link's origin, after turning the
// flight toward it by at most the homing angle (not while the forward timer has run out)
static f32 boom_get_dist_update_angle(World *w, Entity *wp)
{
    BoomVars *v = BM(wp);
    Entity *fp = boom_parent(w, wp);
    f32 sqrt_dist = 0.0F;
    if (!fp) return sqrt_dist;
    f32 dist_x = fp->posture.pos.x - wp->posture.pos.x;
    f32 dist_y = (fp->posture.pos.y - wp->posture.pos.y) + 290.0F;
    sqrt_dist = ssb64_sqrtf((dist_x * dist_x) + (dist_y * dist_y));
    if (v->flags & BOOM_FORWARD) {
        if (v->flyforward_timer > 0) v->flyforward_timer--;
        else if (v->flyforward_timer == 0) return sqrt_dist;
    }
    if ((v->flags & BOOM_UNK3) && (((dist_x < 0.0F) && (wp->posture.facing == +1)) || ((dist_x > 0.0F) && (wp->posture.facing == -1))))
        return sqrt_dist;
    f32 angle = syUtilsArcTan2(dist_y, dist_x);
    if (angle < F_CST_DTOR32(-180.0F)) angle += F_CST_DTOR32(360.0F);
    else if (angle > F_CST_DTOR32(180.0F)) angle -= F_CST_DTOR32(360.0F);
    angle -= v->default_angle;
    if (angle < F_CST_DTOR32(-180.0F)) angle += F_CST_DTOR32(360.0F);
    else if (angle > F_CST_DTOR32(180.0F)) angle -= F_CST_DTOR32(360.0F);
    if (angle > v->homing_angle) angle = v->homing_angle;
    else if (angle < -v->homing_angle) angle = -v->homing_angle;
    v->default_angle += angle;
    boom_clamp_angle_360(&v->default_angle);
    if (v->flags & BOOM_UNK2) boom_clamp_angle_forward(&v->default_angle);
    return sqrt_dist;
}

static void get_set_status(World *w, Entity *e);

// ref: wpLinkBoomerangCheckOwnerCatch: a boomerang on its way back within 180 of the point 290 over Link is caught
// by a Link who can act (is_special_interrupt) and goes
static bool boom_check_owner_catch(World *w, Entity *wp, f32 distance)
{
    BoomVars *v = BM(wp);
    if (!(v->flags & BOOM_RETURN) || !(distance < 180.0F)) return false;
    Entity *fp = boom_parent(w, wp);
    if (fp && ssb64_ext(fp)->is_special_interrupt) get_set_status(w, fp);   // ftLinkSpecialNGetSetStatus
    boom_clear_gobjs(w, wp);
    return true;
}

// ref: wpLinkBoomerangProcUpdate. (wpLinkBoomerangCheckOffCamera, a boomerang that left the screen after its first
// 130 frames, is not simulated: the camera isn't sim state. divergences.toml ssb64.link.boomerang-offcamera)
static bool boom_update(World *w, Entity *wp)
{
    BoomVars *v = BM(wp);
    if (--v->lifetime == 0) {   // wpMainDecLifeCheckExpire
        boom_clear_gobjs(w, wp);
        return true;
    }
    if (v->flags & BOOM_DESTROY) {
        boom_clear_gobjs(w, wp);
        return true;
    }
    if (v->flags & BOOM_REFLECT) return false;
    if (v->flags & BOOM_RETURN) {
        boom_update_vel_lr(wp, boom_add_vel(wp, 1.0F));
        return boom_check_owner_catch(w, wp, boom_get_dist_update_angle(w, wp));
    }
    f32 vel = boom_sub_vel(wp, 1.4F);
    boom_update_vel_lr(wp, vel);
    if (vel == 10.0F) boom_set_return(w, wp, false);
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

// ref: wpLinkBoomerangCheckBound: a shallow touch (within 30 degrees) bounces it, a head-on one turns it back
static bool boom_check_bound(Entity *wp, Vec3 n)
{
    BoomVars *v = BM(wp);
    Vec3 *vel = &wp->kin.ch[KIN_SELF];
    f32 angle = sim2d(*vel, n);
    if (angle < 0.0F) {
        if (angle > -__sinf(F_CST_DTOR32(30.0F))) {
            reflect2d(vel, n);
            v->default_angle = syUtilsArcTan2(vel->y, vel->x);
            boom_clamp_angle_360(&v->default_angle);
        } else return true;
    }
    return false;
}

// ref: wpLinkBoomerangProcMap (wpMapTestAll: pushed out of walls, ceilings and floors, none of which lands it)
static bool boom_map(World *w, Entity *wp)
{
    BoomVars *v = BM(wp);
    if (v->flags & (BOOM_REFLECT | BOOM_RETURN)) return false;
    env_air(w, wp, 0);
    wp->situation = SM_AIR;
    const CollState *c = &wp->coll;
    u32 hit = (c->mask_prev ^ c->mask_curr) & c->mask_curr & (SM_COLL_FLOOR | SM_COLL_CEIL | SM_COLL_LWALL | SM_COLL_RWALL);
    if (!hit) return false;
    if (ssb64_fx_live(w)) ssb64_fx_at(w, wp, SSB64_EFX_DUST_COLLIDE, wp->posture.pos, 0, 0.0F, 0);
    bool is_collide = false;
    if (hit & SM_COLL_LWALL) is_collide |= boom_check_bound(wp, v3(c->lwall_normal.x, c->lwall_normal.y, 0.0F));
    if (hit & SM_COLL_RWALL) is_collide |= boom_check_bound(wp, v3(c->rwall_normal.x, c->rwall_normal.y, 0.0F));
    if (hit & SM_COLL_CEIL) is_collide |= boom_check_bound(wp, v3(c->ceil_normal.x, c->ceil_normal.y, 0.0F));
    if (hit & SM_COLL_FLOOR) is_collide |= boom_check_bound(wp, v3(c->floor_normal.x, c->floor_normal.y, 0.0F));
    if (is_collide) boom_set_return(w, wp, true);
    return false;
}

// ref: wpLinkBoomerangProcHit (also proc_absorb): a hit on the way out slows it by 5 and sends it back
static bool boom_hit(World *w, Entity *wp)
{
    BoomVars *v = BM(wp);
    if (!(v->flags & (BOOM_REFLECT | BOOM_RETURN)) && ssb64_weapon(wp)->hit_normal_damage != 0) {
        boom_update_vel_lr(wp, boom_sub_vel(wp, 5.0F));
        boom_set_return(w, wp, true);
    }
    return false;
}

// ref: wpLinkBoomerangProcSetOff / wpLinkBoomerangProcShield: a clank or a shield sends it back
static bool boom_return(World *w, Entity *wp)
{
    if (!(BM(wp)->flags & (BOOM_REFLECT | BOOM_RETURN))) boom_set_return(w, wp, true);
    return false;
}

// ref: wpLinkBoomerangProcHop: the angle turns by twice the contact angle
static bool boom_hop(World *w, Entity *wp)
{
    (void)w;
    SSB64Weapon *x = ssb64_weapon(wp);
    BoomVars *v = BM(wp);
    if (x->shield_collide_dir.z > 0.0F) v->default_angle += (x->shield_collide_angle * 2);
    else v->default_angle -= (x->shield_collide_angle * 2);
    boom_clamp_angle_360(&v->default_angle);
    return false;
}

// ref: wpLinkBoomerangProcReflector: the flight turns away from the reflector's 250-high point and ends in 100 frames
static bool boom_reflector(World *w, Entity *wp)
{
    BoomVars *v = BM(wp);
    Entity *owner = article_owner(w, wp);
    if (!(v->flags & BOOM_REFLECT)) {
        v->flags = BOOM_REFLECT;
        v->lifetime = WPBOOMERANG_LIFETIME_REFLECT;
    }
    if (owner) {
        // (a reflector of another game: its position in SSB64's units, as the article's own)
        f32 k = xg_unit_ratio(w, owner, wp);
        f32 dist_x = wp->posture.pos.x - owner->posture.pos.x * k;
        f32 dist_y = wp->posture.pos.y - (owner->posture.pos.y * k + 250.0F);
        v->default_angle = syUtilsArcTan2(dist_y, dist_x);
        boom_clamp_angle_360(&v->default_angle);
    }
    boom_update_vel_lr(wp, boom_speed(wp));
    return false;
}

// ref: wpLinkBoomerangProcDead: past the map bounds
static bool boom_dead(World *w, Entity *wp)
{
    boom_clear_gobjs(w, wp);
    return true;
}

const SSB64WeaponDesc kSSB64WeaponBoomerang = {
    .kind = SSB64_WP_BOOMERANG, .name = "boomerang",
    .proc_update = boom_update, .proc_map = boom_map, .proc_hit = boom_hit, .proc_shield = boom_return, .proc_hop = boom_hop,
    .proc_setoff = boom_return, .proc_reflector = boom_reflector, .proc_absorb = boom_hit, .pierce = true, .stage_end = false,
    .proc_dead = boom_dead,
};

// ref: wpLinkBoomerangGetAngleSetVel: the stick's height tilts the throw by up to 30 degrees; the return is the
// angle in 0..360 (the velocity set is overwritten by the first update)
static f32 boom_get_angle_set_vel(Vec3 *vel, const Entity *fp, s32 lr, f32 vel_mul)
{
    f32 angle;
    if (s64_iabs(fp->input.stick_y) > WPBOOMERANG_ANGLE_STICK_THRESHOLD) {
        angle = syUtilsArcTan2((f32)fp->input.stick_y, (f32)s64_iabs(fp->input.stick_x));
        if (angle > F_CST_DTOR32(30.0F)) angle = F_CST_DTOR32(30.0F);
        else if (angle < F_CST_DTOR32(-30.0F)) angle = F_CST_DTOR32(-30.0F);
    } else angle = 0.0F;
    vel->x = (__cosf(angle) * vel_mul * (f32)lr);
    vel->y = (__sinf(angle) * vel_mul * (f32)lr);
    vel->z = 0.0F;
    if (lr == -1) {
        if (angle < 0.0F) angle = F_CST_DTOR32(-180.0F) - angle;
        else angle = F_CST_DTOR32(180.0F) - angle;
    }
    if (angle < 0.0F) angle += F_CST_DTOR32(360.0F);
    return angle;
}

// Link's status variables: SpecialN's smash flag, SpecialHi's spin attack weapon (ref: ftlink.h FTLink*StatusVars)
typedef struct LinkVars { s32 is_smash; EntityHandle spin; } LinkVars;
#define LV(e) S64_VARS(e, LinkVars)

// ref: ftLinkSpecialNMakeBoomerang (the joint TopN's origin, 150 in front and 290 up), wpLinkBoomerangMakeWeapon
static void make_boomerang(World *w, Entity *e)
{
    if (FLAG(e, 0) == 0) return;
    FLAG(e, 0) = 0;
    SSB64Ext *x = ssb64_ext(e);
    Vec3 pos = ssb64_skel_point(&ssb64_char(w, e)->skel, &x->tree, e->pose.bone, e->posture.pos, e->posture.rot,
                                SSB64_JOINT_TOPN, v3(0.0F, 0.0F, 0.0F));
    pos.y += WPBOOMERANG_OFF_Y;
    pos.x = (LR(e) == +1) ? pos.x + WPBOOMERANG_OFF_X : pos.x - WPBOOMERANG_OFF_X;
    bool kirby = is_kirby(w, e);
    Entity *wp = ssb64_weapon_make_attr(w, e, SSB64_WP_BOOMERANG, pos, false,   // WEAPON_FLAG_PARENT_FIGHTER
                                        kirby ? ssb64_char(w, e)->kirby_attr[SSB64_KATTR_LINK_BOOMERANG] : 0);
    if (!wp) {
        if (kirby) S64_PASSIVE(e)->kirby.copylink_boomerang = -1;
        else PV(e)->boomerang = SM_NO_ENTITY;
        return;
    }
    BoomVars *v = BM(wp);
    memset(v, 0, sizeof *v);
    wp->posture.facing = LR(e);
    if (LV(e)->is_smash) {
        v->lifetime = WPBOOMERANG_LIFETIME_SMASH;
        v->default_angle = boom_get_angle_set_vel(&wp->kin.ch[KIN_SELF], e, wp->posture.facing, WPBOOMERANG_VEL_SMASH);
    } else {
        v->lifetime = WPBOOMERANG_LIFETIME_TILT;
        v->default_angle = boom_get_angle_set_vel(&wp->kin.ch[KIN_SELF], e, wp->posture.facing, WPBOOMERANG_VEL_TILT);
    }
    v->parent = entity_handle(w, e);
    v->flags = BOOM_FORWARD;
    v->homing_delay = 130;
    v->adjust_angle_delay = 0;
    // ref: wpMainVelSetModelPitch: the model's yaw turns it to fly side-on (presentation only; nothing else reads rotate.y)
    ssb64_weapon(wp)->rotate.y = (wp->kin.ch[KIN_SELF].x >= 0.0F) ? F_CST_DTOR32(90.0F) : F_CST_DTOR32(-90.0F);
    ssb64_weapon(wp)->is_hitlag_victim = 1;
    if (kirby) S64_PASSIVE(e)->kirby.copylink_boomerang = (s8)entity_index(w, wp);
    else PV(e)->boomerang = entity_handle(w, wp);
}

// --- special N (ref: ftlinkspecialn.c) -----------------------------------------------------------------------

// ref: ftLinkSpecialNProcUpdate / ftLinkSpecialAirNProcUpdate
static void n_update(World *w, Entity *e)
{
    make_boomerang(w, e);
    ssb64s_anim_end_wait(w, e);
}
static void n_air_update(World *w, Entity *e)
{
    make_boomerang(w, e);
    ssb64s_anim_end_fall(w, e);
}
// ref: ftAnimEndSetWait / ftAnimEndSetFall (the Empty statuses and the catches)
static void end_wait(World *w, Entity *e) { ssb64s_anim_end_wait(w, e); }
static void end_fall(World *w, Entity *e) { ssb64s_anim_end_fall(w, e); }

// ref: ftLinkSpecialNProcStatus: flag 0 off; a throw whose stick was flicked to 56 or more within 8 frames is a smash
void ssb64_link_n_proc_status(World *w, Entity *e)
{
    (void)w;
    FLAG(e, 0) = 0;
    const SSB64Ext *x = ssb64_ext(e);
    LV(e)->is_smash = (s64_iabs(e->input.stick_x) >= BOOMERANG_SMASH_STICK_MIN) && (x->hold_stick_x < BOOMERANG_SMASH_BUFFER);
}

// ref: ftLinkSpecialNSwitchStatusAir / ftLinkSpecialAirNSwitchStatusGround (PRESERVE_MODELPART) and the Empty ones
// (a fresh status that Link can still act out of: is_special_interrupt)
static void n_map(World *w, Entity *e)
{
    if (ssb64_env_ground(w, e, SM_EDGE_RUN_OFF)) return;   // mpCommonProcFighterOnFloor
    ssb64s_set_air(e);
    ssb64_set_status(w, e, LINK_SPECIALAIRN + nb(e), S64_ANIM_FRAME(e), 1.0F, SSB64_PRESERVE_NONE);
}
static void n_air_map(World *w, Entity *e)
{
    if (!(ssb64_env_air(w, e, 0) & SM_ENV_LANDED)) return;   // mpCommonProcFighterLanding
    ssb64s_set_ground(e);
    ssb64_set_status(w, e, LINK_SPECIALN + nb(e), S64_ANIM_FRAME(e), 1.0F, SSB64_PRESERVE_NONE);
}
static void n_empty_map(World *w, Entity *e)
{
    if (ssb64_env_ground(w, e, SM_EDGE_RUN_OFF)) return;
    ssb64s_set_air(e);
    ssb64_set_status(w, e, LINK_SPECIALAIRNEMPTY + nb(e), S64_ANIM_FRAME(e), 1.0F, SSB64_PRESERVE_NONE);
    ssb64_ext(e)->is_special_interrupt = true;
}
static void n_air_empty_map(World *w, Entity *e)
{
    if (!(ssb64_env_air(w, e, 0) & SM_ENV_LANDED)) return;
    ssb64s_set_ground(e);
    ssb64_set_status(w, e, LINK_SPECIALNEMPTY + nb(e), S64_ANIM_FRAME(e), 1.0F, SSB64_PRESERVE_NONE);
    ssb64_ext(e)->is_special_interrupt = true;
}
// ref: mpCommonSetFighterFallOnGroundBreak (the catch's end)
static void get_map(World *w, Entity *e) { ssb64s_map_fall_on_ground_break(w, e); }
// ref: mpCommonProcFighterWaitOrLanding (the air catch)
static void air_return_map(World *w, Entity *e)
{
    if (ssb64_env_air(w, e, 0) & SM_ENV_LANDED) ssb64s_wait_or_landing(w, e);
}

// ref: ftLinkSpecialNSetStatus / ftLinkSpecialAirNSetStatus: with the boomerang still out, the Empty twin
static void n_set_off(World *w, Entity *e, s32 off)
{
    SSB64Ext *x = ssb64_ext(e);
    bool empty = boomerang_of(w, e) != NULL;
    x->proc_status = SSB64_PSTATUS_LINK_N;
    ssb64_set_status(w, e, (empty ? LINK_SPECIALNEMPTY : LINK_SPECIALN) + off, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    if (empty) x->is_special_interrupt = true;
    ssb64_play_anim_events(w, e);
}
static void n_air_set_off(World *w, Entity *e, s32 off)
{
    SSB64Ext *x = ssb64_ext(e);
    bool empty = boomerang_of(w, e) != NULL;
    x->proc_status = SSB64_PSTATUS_LINK_N;
    ssb64_set_status(w, e, (empty ? LINK_SPECIALAIRNEMPTY : LINK_SPECIALAIRN) + off, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    if (empty) x->is_special_interrupt = true;
    ssb64_play_anim_events(w, e);
}
// ref: ftLinkSpecialNGetSetStatus: the catch, in the air or on the ground
static void get_set_status(World *w, Entity *e)
{
    ssb64_set_status(w, e, ((e->situation == SM_AIR) ? LINK_SPECIALAIRNRETURN : LINK_SPECIALNGET) + (is_kirby(w, e) ? COPYLINK_OFF : 0),
                     0.0F, 1.0F, SSB64_PRESERVE_NONE);
    ssb64_play_anim_events(w, e);
}

// --- the Spin Attack weapon (ref: wplinkspinattack.c) ---------------------------------------------------------

// ref: wpvars.h wpLinkWeaponVarsSpinAttack (+ WPStruct.lifetime)
typedef struct SpinVars {
    s16 pos_x[WPSPINATTACK_EXTEND_POS_COUNT], pos_y[WPSPINATTACK_EXTEND_POS_COUNT];
    Vec2 vel;
    s8 is_destroy, pos_index;
    s32 lifetime;
} SpinVars;
_Static_assert(sizeof(SpinVars) <= sizeof(((SSB64Weapon *)0)->vars), "weapon vars");
static SpinVars *SP(Entity *wp) { return (SpinVars *)ssb64_weapon(wp)->vars; }

// ref: wpLinkSpinAttackProcUpdate: the two hitboxes spread apart, the spread slowing by 0.4 a frame
static bool spin_update(World *w, Entity *wp)
{
    (void)w;
    SpinVars *v = SP(wp);
    SSB64Weapon *x = ssb64_weapon(wp);
    if (v->is_destroy != 0) return true;
    f32 sqrt_vel = ssb64_sqrtf((v->vel.x * v->vel.x) + (v->vel.y * v->vel.y));
    if (sqrt_vel > 0.0F) {
        f32 mod_vel = (sqrt_vel < WPSPINATTACK_VEL_CLAMP) ? 0.0F : sqrt_vel - WPSPINATTACK_VEL_CLAMP;
        v->vel.x = (v->vel.x * mod_vel) / sqrt_vel;
        v->vel.y = (v->vel.y * mod_vel) / sqrt_vel;
        x->offsets[0].x += v->vel.x;
        x->offsets[0].y += v->vel.y;
        x->offsets[1].x -= v->vel.x;
        x->offsets[1].y += v->vel.y;
    }
    return false;
}

// ref: wpLinkSpinAttackProcMap: the weapon follows where Link was three updates ago, 80 up
static bool spin_map(World *w, Entity *wp)
{
    (void)w;
    SpinVars *v = SP(wp);
    s32 index = (v->pos_index + 1) % WPSPINATTACK_EXTEND_POS_COUNT;
    f32 pos_x = (f32)v->pos_x[index], pos_y = (f32)v->pos_y[index];
    pos_y += WPSPINATTACK_OFF_Y;
    wp->kin.ch[KIN_SELF].x = pos_x - wp->posture.pos.x;
    wp->kin.ch[KIN_SELF].y = pos_y - wp->posture.pos.y;
    return false;
}

// ref: wpLinkSpinAttackProcHit (also proc_shield and proc_setoff) and proc_dead: nothing ends it
static bool spin_none(World *w, Entity *wp) { (void)w, (void)wp; return false; }

const SSB64WeaponDesc kSSB64WeaponSpinAttack = {
    .kind = SSB64_WP_SPINATTACK, .name = "spin_attack",
    .proc_update = spin_update, .proc_map = spin_map, .proc_hit = spin_none, .proc_shield = spin_none, .proc_setoff = spin_none,
    .pierce = true, .stage_end = false, .proc_dead = spin_none,
};

// --- special HI: the Spin Attack (ref: ftlinkspecialhi.c) -------------------------------------------------

static Entity *spin_of(World *w, Entity *e)
{
    EntityHandle h = LV(e)->spin;
    if (h == SM_NO_ENTITY) return NULL;
    Entity *wp = world_entity(w, h);
    if (!wp || wp->kind != SM_KIND_ARTICLE || wp->game != SM_GAME_SSB64 || wp->art.kind != SSB64_WP_SPINATTACK) return NULL;
    return wp;
}

// ref: ftLinkSpecialHiDestroyWeapon
static void hi_destroy_weapon(World *w, Entity *e, Entity *wp)
{
    ssb64_weapon(wp)->is_hitlag_weapon = 0;
    SP(wp)->is_destroy = 1;
    ssb64_weapon_destroy(w, wp);
    LV(e)->spin = SM_NO_ENTITY;
}

// ref: ftLinkSpecialHiProcDamage: a hit ends the spin attack's weapon
void ssb64_link_hi_proc_damage(World *w, Entity *e)
{
    Entity *wp = spin_of(w, e);
    if (wp) hi_destroy_weapon(w, e, wp);
}

// ref: ftLinkSpecialHiProcEffect (proc_passive): the weapon waits out Link's hitlag
void ssb64_link_hi_proc_passive(World *w, Entity *e)
{
    Entity *wp = spin_of(w, e);
    if (wp) ssb64_weapon(wp)->is_hitlag_weapon = (e->fighter.hitlag != 0) ? 1 : 0;
}

// ref: ftLinkSpecialHiUpdateWeaponAttack: script flag 2 sets the weapon's hitbox size and restarts its sweep; 13 turns it off
static void hi_update_weapon_attack(Entity *e, Entity *wp)
{
    SSB64Weapon *x = ssb64_weapon(wp);
    switch (FLAG(e, 2)) {
    case 0: break;
    // (nGMAttackStateNew; the game's wpProcessUpdateHitPositions here is passed the fighter's GObj, which has no attack
    // count to loop over: it does nothing, claim ssb64.link.spinattack)
    case 1: x->attack_state = 1; x->size = 0.0F; break;
    case 2: x->attack_state = 1; x->size = SPINATTACK_FLAG_SIZE_2; break;
    case 3: x->attack_state = 1; x->size = SPINATTACK_FLAG_SIZE_3; break;
    case 4: x->attack_state = 1; x->size = SPINATTACK_FLAG_SIZE_4; break;
    case 13: x->attack_state = 0; break;
    default: x->attack_state = 0; break;
    }
    FLAG(e, 2) = 0;
}

// ref: ftLinkSpecialHiUpdateWeaponPos: Link's origin, kept for the last four updates (as s16)
static void hi_update_weapon_pos(Entity *e, Entity *wp)
{
    SpinVars *v = SP(wp);
    v->pos_index++;
    v->pos_index %= WPSPINATTACK_EXTEND_POS_COUNT;
    v->pos_x[v->pos_index] = (s16)e->posture.pos.x;
    v->pos_y[v->pos_index] = (s16)e->posture.pos.y;
}

// ref: ftLinkSpecialHiUpdateWeaponVars
static void hi_update_weapon_vars(World *w, Entity *e)
{
    Entity *wp = spin_of(w, e);
    if (!wp) return;
    hi_update_weapon_attack(e, wp);
    hi_update_weapon_pos(e, wp);
    if (--SP(wp)->lifetime == 0) hi_destroy_weapon(w, e, wp);   // ftLinkSpecialHiDecWeaponLifeCheckDestroy
}

// ref: wpLinkSpinAttackMakeWeapon: 80 above Link, two hitboxes 40 either side of it, ahead of his hand
static Entity *spin_make(World *w, Entity *e)
{
    SSB64Ext *x = ssb64_ext(e);
    Vec3 pos = ssb64_skel_point(&ssb64_char(w, e)->skel, &x->tree, e->pose.bone, e->posture.pos, e->posture.rot,
                                SSB64_JOINT_TOPN, v3(0.0F, 0.0F, 0.0F));
    pos.y += WPSPINATTACK_OFF_Y;
    Entity *wp = ssb64_weapon_make_ex(w, e, SSB64_WP_SPINATTACK, pos, false);   // WEAPON_FLAG_PARENT_FIGHTER
    if (!wp) return NULL;
    SSB64Weapon *wx = ssb64_weapon(wp);
    wx->offsets[0] = v3(WPSPINATTACK_OFF_X, 0.0F, 0.0F);
    wx->offsets[1] = v3(-WPSPINATTACK_OFF_X, 0.0F, 0.0F);
    wp->posture.facing = LR(e);
    memset(wx->vars, 0, sizeof wx->vars);
    SP(wp)->lifetime = WPSPINATTACK_LIFETIME;
    SP(wp)->vel.x = __cosf(WPSPINATTACK_ANGLE) * WPSPINATTACK_VEL;
    SP(wp)->vel.y = __sinf(WPSPINATTACK_ANGLE) * WPSPINATTACK_VEL;
    wp->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
    ssb64_weapon_update_hit_positions(wp);
    return wp;
}

// ref: ftLinkSpecialHiMakeWeapon: the script's flag 0 starts the effect and (on the ground) the weapon, its hitbox off
// until the script's flag 2 sets it; every position of its memory begins at Link's
static void hi_make_weapon(World *w, Entity *e, bool is_skip_gobj)
{
    if (FLAG(e, 0) == 0 || spin_of(w, e)) return;
    FLAG(e, 0) = 0;
    // (efManagerLinkSpinAttackMakeEffect: presentation, from the script's flag, ssb64_effect.h SSB64_EV_FLAG)
    if (is_skip_gobj) return;
    Entity *wp = spin_make(w, e);
    LV(e)->spin = wp ? entity_handle(w, wp) : SM_NO_ENTITY;
    if (!wp) return;
    ssb64_weapon(wp)->attack_state = 0;   // nGMAttackStateOff
    SpinVars *v = SP(wp);
    for (s32 i = 0; i < WPSPINATTACK_EXTEND_POS_COUNT; i++) {
        v->pos_x[i] = (s16)e->posture.pos.x;
        v->pos_y[i] = (s16)e->posture.pos.y;
    }
}

// ref: ftLinkSpecialHiProcUpdate: the end of the spin plays HiEnd
static void hi_update(World *w, Entity *e)
{
    if (S64_ANIM_FRAME(e) > 0.0F) return;   // ftAnimEndCheckSetStatus
    ssb64_set_status(w, e, LINK_SPECIALHIEND, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    ssb64_play_anim_events(w, e);
    ssb64_ext(e)->proc_damage = SSB64_PROC_DAMAGE_LINK_HI;
    ssb64_ext(e)->proc_passive = SSB64_PROC_PASSIVE_LINK_HI;
}

// ref: ftLinkSpecialHiEndProcUpdate
static void hi_end_update(World *w, Entity *e)
{
    if (S64_ANIM_FRAME(e) > 0.0F) return;
    Entity *wp = spin_of(w, e);
    if (wp) hi_destroy_weapon(w, e, wp);
    ssb64s_wait_set(w, e);
}

// ref: ftLinkSpecialAirHiProcUpdate: the end of the air spin is helpless
static void hi_air_update(World *w, Entity *e)
{
    if (S64_ANIM_FRAME(e) > 0.0F) return;
    Entity *wp = spin_of(w, e);
    if (wp) hi_destroy_weapon(w, e, wp);
    ssb64_fallspecial_set(w, e, SPINATTACK_FALLSPECIAL_DRIFT, true, true, SPINATTACK_LANDING_LAG, false);
}

// ref: ftLinkSpecialHiProcPhysics
static void hi_physics(World *w, Entity *e)
{
    hi_update_weapon_vars(w, e);
    hi_make_weapon(w, e, false);
    ssb64s_phys_ground_friction(w, e);
}

// ref: ftLinkSpecialAirHiProcPhysics: a floaty rise (0.23 of the gravity) until the script's flag 1, drifting at half
static void hi_air_physics(World *w, Entity *e)
{
    hi_update_weapon_vars(w, e);
    hi_make_weapon(w, e, true);
    f32 gravity = (FLAG(e, 1) != 0) ? ATTR(w, e, gravity) : ATTR(w, e, gravity) * SPINATTACK_GRAVITY_MUL;
    ssb64s_gravity(e, gravity, ATTR(w, e, tvel_base));
    if (!ssb64s_air_x_dec(e, ATTR(w, e, air_speed_max_x))) {
        ssb64s_air_x_stick(e, AIRDRIFT_CLAMP_RANGE_MIN, ATTR(w, e, air_accel) * SPINATTACK_AIR_DRIFT_MUL,
                           ATTR(w, e, air_speed_max_x));
        ssb64s_air_x_friction(e, ATTR(w, e, air_friction));
    }
}

// ref: ftLinkSpecialHiProcMap: leaving the floor, the spin goes on in the air (the weapon and the hits kept)
static void hi_map(World *w, Entity *e)
{
    if (ssb64_env_ground(w, e, SM_EDGE_RUN_OFF)) return;
    ssb64s_set_air(e);
    ssb64_set_status(w, e, LINK_SPECIALAIRHI, S64_ANIM_FRAME(e), 1.0F, SSB64_PRESERVE_EFFECT | SSB64_PRESERVE_HIT);
    ssb64_ext(e)->proc_damage = SSB64_PROC_DAMAGE_LINK_HI;
    e->fighter.jumps_used = ATTR(w, e, jumps_max);
}

// ref: ftLinkSpecialHiEndProcMap: off the floor he falls and the weapon goes
static void hi_end_map(World *w, Entity *e)
{
    if (ssb64_env_ground(w, e, SM_EDGE_RUN_OFF)) return;
    ssb64s_fall_set(w, e);
    ssb64_link_hi_proc_damage(w, e);
}

// ref: ftLinkSpecialAirHiProcMap: a ceiling, a ledge or the floor ends the weapon; a ledge is caught, the floor lands in HiEnd
static void hi_air_map(World *w, Entity *e)
{
    u32 ev = ssb64_env_air(w, e, SM_AIR_CEIL_HEAVY | ssb64s_cliff_flag(e));   // mpCommonCheckFighterCeilHeavyCliff
    if (!(ev & (SM_ENV_CLIFF | SM_ENV_LANDED | SM_ENV_CEIL_HEAVY))) return;
    ssb64_link_hi_proc_damage(w, e);
    if (ev & SM_ENV_CLIFF) {
        ssb64s_cliffcatch_set(w, e);
    } else if (ev & SM_ENV_LANDED) {
        ssb64s_set_ground(e);
        ssb64_set_status(w, e, LINK_SPECIALHIEND, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
        ssb64_ext(e)->proc_damage = SSB64_PROC_DAMAGE_LINK_HI;
    }
}

// ref: ftLinkSpecialHiProcStatus: the flags off and no weapon
void ssb64_link_hi_proc_status(World *w, Entity *e)
{
    (void)w;
    FLAG(e, 0) = 0;
    FLAG(e, 2) = 0;
    FLAG(e, 1) = 0;
    LV(e)->spin = SM_NO_ENTITY;
}

// ref: ftLinkSpecialHiSetStatus / ftLinkSpecialAirHiSetStatus
static void hi_set(World *w, Entity *e)
{
    ssb64_ext(e)->proc_status = SSB64_PSTATUS_LINK_HI;
    ssb64_set_status(w, e, LINK_SPECIALHI, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    ssb64_play_anim_events(w, e);
    ssb64_ext(e)->proc_damage = SSB64_PROC_DAMAGE_LINK_HI;
    ssb64_ext(e)->proc_passive = SSB64_PROC_PASSIVE_LINK_HI;
}
static void hi_air_set(World *w, Entity *e)
{
    ssb64_ext(e)->proc_status = SSB64_PSTATUS_LINK_HI;
    ssb64_set_status(w, e, LINK_SPECIALAIRHI, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    ssb64_play_anim_events(w, e);
    S64_VEL_AIR(e).y = SPINATTACK_AIR_VEL_Y;
    e->fighter.jumps_used = ATTR(w, e, jumps_max);
    ssb64_ext(e)->proc_damage = SSB64_PROC_DAMAGE_LINK_HI;
    ssb64_ext(e)->proc_passive = SSB64_PROC_PASSIVE_LINK_HI;
}

// --- the Bomb item (ref: itlinkbomb.c, itmain.c, itmap.c, itprocess.c) ---------------------------------------
// An item is a weapon-shaped entity (ssb64_weapon.h): its status is SSB64Weapon.phase, its procs the descs below.

enum { BOMB_WAIT, BOMB_FALL, BOMB_HOLD, BOMB_THROWN, BOMB_DROPPED, BOMB_EXPLODE };   // ref: itLinkBombStatus

// ref: itvars.h ITLINKBOMB_* (US), itdef.h ITEM_*
#define BOMB_HEALTH 7
#define BOMB_LIFETIME 300
#define BOMB_EXPLODE_LIFETIME 6
#define BOMB_SCALE_INDEX_MAX 10
#define BOMB_SCALE_INDEX_REWIND (BOMB_SCALE_INDEX_MAX / 2)
#define BOMB_SCALE_INT 4
#define BOMB_DAMAGE_RECOIL_VEL_X 20.0F
#define BOMB_DAMAGE_RECOIL_VEL_Y 18.0F
#define BOMB_EXPLODE_THRESHOLD_VEL_X 36.0F
#define BOMB_EXPLODE_THRESHOLD_VEL_Y 25.0F
#define BOMB_BLOAT_BEGIN 96
#define BOMB_HIT_RECOIL_VEL_X 8.0F
#define BOMB_HIT_RECOIL_VEL_Y 20.0F
#define BOMB_GRAVITY 1.2F
#define BOMB_TVEL 100.0F
#define BOMB_MAP_REBOUND_COMMON 0.4F
#define BOMB_MAP_REBOUND_GROUND 0.3F
#define ITEM_LANDING_DESPAWN_CHECK 1
#define ITEM_LANDING_NUM_MAX 2
#define ITEM_THROW_NUM_MAX 4
#define ITEM_THROW_DESPAWN_RANDOM 4
#define ITEM_MAIN_MASK (SM_COLL_FLOOR | SM_COLL_CEIL | SM_COLL_LWALL | SM_COLL_RWALL)   // MAP_FLAG_MAIN_MASK
// ref: llLinkMainBombBloatScales (the model's scale ramp), llLinkMainBombAttackEvents (the explosion's hitbox, US)
static const f32 kBombScales[6] = { 0.8F, 1.0F, 1.2F, 1.4F, 1.6F, 1.8F };
static const struct { s32 timer, angle, damage; f32 size; } kBombEvents[4] = { { 0, 361, 5, 300.0F }, { 2, 361, 5, 230.0F },
                                                                               { 4, 361, 5, 150.0F }, { 6, 361, 5, 0.0F } };
// the held bomb's DObj translate, which the trace reads (ref: dLinkSpecial2_SpinAttackMatAnimJoint_..._data_at_0x5E0[0])
#define BOMB_HELD_POS_X (-69.79082489013672F)
#define BOMB_HELD_POS_Y 341.6388244628906F
#define BOMB_HELD_POS_Z 113.81939697265625F

// ref: wpvars-like item_vars (ITFighterItemVarsLinkBomb) + ITStruct.lifetime, multi, event_id, times_*, throw_mul
typedef struct BombVars {
    s32 lifetime, multi, event_id, times_landed, times_thrown;
    f32 throw_mul;
    u16 drop_update_wait, scale_id, scale_int, _pad;
    u8 is_thrown, _pad2[3];
} BombVars;
_Static_assert(sizeof(BombVars) <= sizeof(((SSB64Weapon *)0)->vars), "item vars");
static BombVars *BMV(Entity *it) { return (BombVars *)ssb64_weapon(it)->vars; }
static const BombVars *BMVC(const Entity *it) { return (const BombVars *)ssb64_cweapon(it)->vars; }

// ref: itMainSetSpinVelLR (the spin itself is presentation)
static void bomb_set_spin_vel_lr(Entity *it) { it->posture.facing = (it->kin.ch[KIN_SELF].x >= 0.0F) ? +1 : -1; }

// ref: itMainSetStatus
static void bomb_set_status(Entity *it, u8 status)
{
    ssb64_weapon(it)->phase = status;
    BMV(it)->is_thrown = 0;
}

static Entity *bomb_held_by(World *w, Entity *fp)
{
    EntityHandle h = ssb64_ext(fp)->item;
    if (h == SM_NO_ENTITY) return NULL;
    Entity *it = world_entity(w, h);
    return (it && it->kind == SM_KIND_ARTICLE && it->game == SM_GAME_SSB64 &&
            (it->art.kind == SSB64_WP_ITEM_LINKBOMB || ssb64_item_is_common(it->art.kind))) ? it : NULL;
}
static bool is_bomb(const Entity *it) { return it->art.kind == SSB64_WP_ITEM_LINKBOMB; }

Entity *ssb64_held_item(World *w, Entity *fp) { return bomb_held_by(w, fp); }

// ref: itMainDestroyItem for a held item (a KO)
void ssb64_item_destroy_held(World *w, Entity *fp)
{
    Entity *it = bomb_held_by(w, fp);
    ssb64_ext(fp)->item = SM_NO_ENTITY;
    if (it) ssb64_weapon_destroy(w, it);
}

// ftManagerDestroyFighterWeapons + ftCommonDeadResetCommonVars' held item
void ssb64_link_on_dead(World *w, Entity *fp)
{
    if (ssb64_char(w, fp)->base.kind == 5 || is_kirby(w, fp)) {   // ftLinkSpecialNDestroyBoomerang, ftKirbyCopyLinkSpecialNDestroyBoomerang
        Entity *wp = boomerang_of(w, fp);
        if (wp) ssb64_weapon_destroy(w, wp);
        if (is_kirby(w, fp)) S64_PASSIVE(fp)->kirby.copylink_boomerang = -1;
        else PV(fp)->boomerang = SM_NO_ENTITY;
    }
    ssb64_item_destroy_held(w, fp);
}

// ref: gmCollisionGetFighterPartsWorldPosition(fp->joints[joint_itemlight_id]) (joint_itemheavy_id for a heavy item)
Vec3 ssb64_item_hand_pos(World *w, Entity *fp, bool heavy)
{
    SSB64Ext *x = ssb64_ext(fp);
    DataPtr a = ssb64_attr(w, fp);
    s32 j = heavy ? FTAttributes_joint_itemheavy_id(a) : FTAttributes_joint_itemlight_id(a);
    return ssb64_skel_point(&ssb64_char(w, fp)->skel, &x->tree, fp->pose.bone, fp->posture.pos, fp->posture.rot, j,
                            v3(0.0F, 0.0F, 0.0F));
}

// The held bomb is a child of the hand's joint (drawn there); the trace reads its DObj's own translate.
void ssb64_link_bomb_hold_pos(World *w, Entity *it)
{
    Entity *fp = article_owner(w, it);
    if (fp && fp->kind == SM_KIND_FIGHTER) it->posture.pos = ssb64_item_hand_pos(w, fp, false);
}
Vec3 ssb64_link_bomb_trace_pos(const Entity *it)
{
    if (ssb64_cweapon(it)->is_hold) return v3(BOMB_HELD_POS_X, BOMB_HELD_POS_Y, BOMB_HELD_POS_Z);
    return it->posture.pos;
}

// ref: itMainGetDamageOutput: a thrown bomb hits harder the faster it flies
s32 ssb64_link_bomb_damage(const Entity *it)
{
    const SSB64Weapon *x = ssb64_cweapon(it);
    const BombVars *v = BMVC(it);
    s32 damage;
    if (v->is_thrown) {
        const Vec3 *vel = &it->kin.ch[KIN_SELF];
        f32 mag = ssb64_sqrtf((vel->x * vel->x) + (vel->y * vel->y) + (vel->z * vel->z)) * 0.1F;   // syVectorMag3D
        damage = (s32)((x->damage + mag) * v->throw_mul);
    } else damage = x->damage;
    return (s32)((damage * x->stale) + 0.999F);
}

// --- the explosion ---

// ref: itLinkBombExplodeUpdateAttackEvent
static void bomb_explode_event(Entity *it)
{
    SSB64Weapon *x = ssb64_weapon(it);
    BombVars *v = BMV(it);
    if (v->multi != kBombEvents[v->event_id].timer) return;
    x->angle = kBombEvents[v->event_id].angle;
    x->damage = kBombEvents[v->event_id].damage;
    x->size = kBombEvents[v->event_id].size;
    x->can_hop = 0;
    x->can_reflect = 0;
    x->can_setoff = 0;
    x->element = SSB64_ELEMENT_FIRE;
    v->event_id++;
    if (v->event_id == 4) v->event_id = 3;
    ssb64_weapon_sync(it);
}

// ref: itLinkBombExplodeProcUpdate
static bool bomb_explode_update(World *w, Entity *it)
{
    (void)w;
    bomb_explode_event(it);
    return ++BMV(it)->multi == BOMB_EXPLODE_LIFETIME;
}

// ref: itLinkBombExplodeInitVars / ...MakeEffectGotoSetStatus / itLinkBombExplodeSetStatus
static void bomb_explode_init(World *w, Entity *it)
{
    SSB64Weapon *x = ssb64_weapon(it);
    BombVars *v = BMV(it);
    it->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
    x->is_damage_all = 1;   // itMainClearOwnerStats: it hurts its maker too
    x->owner_none = 1;
    x->damage_status = SSB64_HITSTATUS_NONE;   // itLinkBombCommonSetHitStatusNone
    if (ssb64_fx_live(w)) {
        ssb64_fx_at(w, it, SSB64_EFX_SPARKLE_WHITE_MULTI_EXPLODE, it->posture.pos, 0, 0.0F, 0);   // (the game scales it 1.3)
        ssb64_fx_at(w, it, SSB64_EFX_QUAKE, it->posture.pos, 0, 0.0F, 1);
    }
    ssb64_weapon_refresh_attack(it);   // itMainRefreshAttackColl
    v->multi = 0;
    v->event_id = 0;
    v->throw_mul = 1.0F;
    bomb_set_status(it, BOMB_EXPLODE);
    x->hit_normal_damage = x->hit_refresh_damage = 0;
    bomb_explode_event(it);
}

// --- the other statuses ---

// ref: itLinkBombExplodeWaitUpdateScale: the model swells and shrinks as the fuse runs low (the root DObj's scale, which the
// damage collision is tested through; held, the child's scale is changed instead)
static void bomb_update_scale(Entity *it)
{
    SSB64Weapon *x = ssb64_weapon(it);
    BombVars *v = BMV(it);
    if (v->scale_int == 0) {
        s32 id = (v->scale_id > BOMB_SCALE_INDEX_REWIND) ? (BOMB_SCALE_INDEX_MAX - v->scale_id) : v->scale_id;
        if (!x->is_hold) x->scale.x = x->scale.y = kBombScales[id];
        v->scale_int = BOMB_SCALE_INT;
        if (v->scale_id >= BOMB_SCALE_INDEX_MAX) v->scale_id = 0;
        else v->scale_id += 1;
    }
    v->scale_int--;
}

// the fuse (common to the update procs): explode at 0, the swelling from 96 down
static void bomb_fuse(World *w, Entity *it, bool explode_at_zero)
{
    BombVars *v = BMV(it);
    if (explode_at_zero && v->lifetime == 0) bomb_explode_init(w, it);
    if (v->lifetime == BOMB_BLOAT_BEGIN) {
        v->scale_id = 1;   // (itMainCheckSetColAnimID: the colour animation is presentation)
    }
    if (v->lifetime < BOMB_BLOAT_BEGIN) bomb_update_scale(it);
    v->lifetime--;
}

// ref: itMainApplyGravityClampTVel
static void bomb_gravity(Entity *it)
{
    Vec3 *vel = &it->kin.ch[KIN_SELF];
    vel->y -= BOMB_GRAVITY;
    f32 mag = ssb64_sqrtf((vel->x * vel->x) + (vel->y * vel->y));
    if (mag > BOMB_TVEL) {
        vel->x = (vel->x / mag) * BOMB_TVEL;
        vel->y = (vel->y / mag) * BOMB_TVEL;
    }
}

// ref: itLinkBombFallProcUpdate (the rest of the proc goes on in the explosion's status when the fuse ran out)
static bool bomb_fall_update(World *w, Entity *it)
{
    bomb_gravity(it);
    bomb_fuse(w, it, true);
    return false;
}

// ref: itLinkBombWaitProcUpdate
static bool bomb_wait_update(World *w, Entity *it)
{
    Vec3 *vel = &it->kin.ch[KIN_SELF];
    if (vel->x != 0.0F) vel->x += (-1.0F) * (f32)it->posture.facing;
    if (((vel->x < 0.0F) ? -vel->x : vel->x) < 1.0F) vel->x = 0.0F;
    bomb_fuse(w, it, true);
    return false;
}

// ref: itLinkBombDroppedProcUpdate: the first ten frames it only waits
static bool bomb_dropped_update(World *w, Entity *it)
{
    BombVars *v = BMV(it);
    if (v->drop_update_wait != 0) v->drop_update_wait--;
    else bomb_fall_update(w, it);
    return false;
}

// ref: itMainSetFighterRelease: the bomb leaves the hand (at the itemlight joint, pushed out of any wall), with a velocity
// scaled by the item's vel_scale (60%), counted as thrown and with a fresh attack
static void bomb_release(World *w, Entity *it, Vec3 vel, f32 throw_mul)
{
    SSB64Weapon *x = ssb64_weapon(it);
    BombVars *v = BMV(it);
    Entity *fp = article_owner(w, it);
    Vec3 pos = ssb64_item_hand_pos(w, fp, false);
    it->posture.pos = v3(pos.x, pos.y, 0.0F);
    ssb64_weapon_coll_project(w, it, fp);   // mpCommonRunItemCollisionDefault
    ssb64_ext(fp)->item = SM_NO_ENTITY;
    x->is_hold = 0;
    x->scale = v3(x->scale.x, x->scale.y, x->scale.z);
    it->kin.ch[KIN_SELF] = v3(vel.x * 0.6F, vel.y * 0.6F, vel.z * 0.6F);   // ip->vel_scale = F_PCT_TO_DEC(60)
    v->times_thrown++;
    v->is_thrown = 1;
    v->throw_mul = throw_mul;
    ssb64_weapon_refresh_attack(it);
}

// ref: itLinkBombHoldProcUpdate
static bool bomb_hold_update(World *w, Entity *it)
{
    BombVars *v = BMV(it);
    if (v->lifetime == 0) {   // the fuse ran out in his hand: let go, then it goes off
        bomb_release(w, it, it->kin.ch[KIN_SELF], 1.0F);
        bomb_explode_init(w, it);
    }
    bomb_fuse(w, it, false);
    return false;
}

// ref: itLinkBombCommonProcDamage: a hit of 7 or more sets it off; a smaller one knocks it back
static bool bomb_damage(World *w, Entity *it)
{
    SSB64Weapon *x = ssb64_weapon(it);
    if (x->damage_queue >= BOMB_HEALTH) {
        bomb_explode_init(w, it);
    } else {
        it->posture.facing = (s32)-x->damage_lr;
        it->kin.ch[KIN_SELF].x = -(f32)x->damage_lr * BOMB_DAMAGE_RECOIL_VEL_X;
        it->kin.ch[KIN_SELF].y = -(f32)x->damage_lr * BOMB_DAMAGE_RECOIL_VEL_Y;
    }
    return false;
}

// ref: itLinkBombDroppedProcDamage: not in the first ten frames
static bool bomb_dropped_damage(World *w, Entity *it)
{
    if (BMV(it)->drop_update_wait == 0) bomb_damage(w, it);
    return false;
}

// ref: itLinkBombFallSetStatus
static void bomb_fall_set(Entity *it)
{
    SSB64Weapon *x = ssb64_weapon(it);
    it->situation = SM_AIR;   // itMapSetAir
    x->damage_status = SSB64_HITSTATUS_NORMAL;
    bomb_set_status(it, BOMB_FALL);
}

// ref: itLinkBombWaitSetStatus: it rests where it fell
static void bomb_wait_set(Entity *it)
{
    SSB64Weapon *x = ssb64_weapon(it);
    x->attack_state = 0;
    BMV(it)->times_landed = 0;
    it->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
    it->situation = SM_GROUND;   // itMapSetGround
    x->vel_ground = 0.0F;
    x->damage_status = SSB64_HITSTATUS_NORMAL;
    bomb_set_status(it, BOMB_WAIT);
    ssb64_weapon_sync(it);
}

// ref: itLinkBombThrownProcHit (also the dropped one's, after its ten frames): fast, it goes off; slow, it bounces off the target
static bool bomb_thrown_hit(World *w, Entity *it)
{
    SSB64Weapon *x = ssb64_weapon(it);
    Vec3 *vel = &it->kin.ch[KIN_SELF];
    f32 ax = (vel->x < 0.0F) ? -vel->x : vel->x, ay = (vel->y < 0.0F) ? -vel->y : vel->y;
    if (ax > BOMB_EXPLODE_THRESHOLD_VEL_X || ay > BOMB_EXPLODE_THRESHOLD_VEL_Y) {
        bomb_explode_init(w, it);
    } else {
        it->posture.facing = (s32)-x->hit_lr;
        vel->x = -(f32)x->hit_lr * BOMB_HIT_RECOIL_VEL_X;
        vel->y = BOMB_HIT_RECOIL_VEL_Y;
        bomb_fall_set(it);
    }
    return false;
}
static bool bomb_dropped_hit(World *w, Entity *it)
{
    if (BMV(it)->drop_update_wait == 0) bomb_thrown_hit(w, it);
    return false;
}

// ref: itLinkBombCommonProcShield / itMainVelSetRebound
static bool bomb_shield(World *w, Entity *it)
{
    (void)w;
    Vec3 *vel = &it->kin.ch[KIN_SELF];
    vel->x *= -0.06F;
    vel->y = (vel->y * -0.3F) + 25.0F;
    return false;
}

// ref: itMainCommonProcHop
static bool bomb_hop(World *w, Entity *it)
{
    (void)w;
    SSB64Weapon *x = ssb64_weapon(it);
    it->kin.ch[KIN_SELF] = ssb64_rotate_about(it->kin.ch[KIN_SELF], x->shield_collide_dir, x->shield_collide_angle * 2);
    bomb_set_spin_vel_lr(it);
    return false;
}

// ref: itMainCommonProcReflector
static bool bomb_reflector(World *w, Entity *it)
{
    Entity *fp = article_owner(w, it);
    if (fp && (it->kin.ch[KIN_SELF].x * (f32)fp->posture.facing) < 0.0F) it->kin.ch[KIN_SELF].x = -it->kin.ch[KIN_SELF].x;
    return false;
}

// ref: itMapCheckCollideAllRebound over the ceiling and walls (the floor is each caller's own); a turn of the flight
static void bomb_rebound(Entity *it, f32 mod_vel)
{
    const CollState *c = &it->coll;
    Vec3 *vel = &it->kin.ch[KIN_SELF];
    u32 hit = (c->mask_prev ^ c->mask_curr) & c->mask_curr & ITEM_MAIN_MASK;
    bool rebound = false;
    if ((hit & SM_COLL_LWALL) && sim2d(*vel, v3(c->lwall_normal.x, c->lwall_normal.y, 0.0F)) < 0.0F) {
        reflect2d(vel, v3(c->lwall_normal.x, c->lwall_normal.y, 0.0F));
        rebound = true;
    }
    if ((hit & SM_COLL_RWALL) && sim2d(*vel, v3(c->rwall_normal.x, c->rwall_normal.y, 0.0F)) < 0.0F) {
        reflect2d(vel, v3(c->rwall_normal.x, c->rwall_normal.y, 0.0F));
        rebound = true;
    }
    if ((hit & SM_COLL_CEIL) && sim2d(*vel, v3(c->ceil_normal.x, c->ceil_normal.y, 0.0F)) < 0.0F) {
        reflect2d(vel, v3(c->ceil_normal.x, c->ceil_normal.y, 0.0F));
        rebound = true;
    }
    if (rebound) {   // lbCommonScale2D
        f32 mag = ssb64_sqrtf((vel->x * vel->x) + (vel->y * vel->y));
        if (mag != 0.0F) {
            vel->x = (vel->x / mag) * (mag * mod_vel);   // (lbCommonNormDist2D, then lbCommonScale2D)
            vel->y = (vel->y / mag) * (mag * mod_vel);
        }
        bomb_set_spin_vel_lr(it);
    }
}

// ref: itLinkBombWaitProcMap (itMapCheckLRWallProcNoFloor): off the floor's end it falls
static bool bomb_wait_map(World *w, Entity *it)
{
    if (!env_ground(w, it, SM_EDGE_RUN_OFF)) bomb_fall_set(it);
    return false;
}

// ref: itMapSetGroundRebound: off the floor with the bounce's fraction of its speed, leaning along the normal
static void bomb_ground_rebound(Entity *it, f32 ground_rebound)
{
    Vec3 *vel = &it->kin.ch[KIN_SELF];
    Vec3 n = v3(it->coll.floor_normal.x, it->coll.floor_normal.y, 0.0F);
    f32 scale = ssb64_sqrtf((vel->x * vel->x) + (vel->y * vel->y));
    if (scale != 0.0F) {
        f32 inverse = 1.0F / scale;
        f32 rebound = scale * ground_rebound * 0.5F;
        reflect2d(vel, n);
        vel->x *= inverse;
        vel->y *= inverse;
        vel->x += n.x;
        vel->y += n.y;
        vel->x *= rebound;
        vel->y *= rebound;
    }
}

// ref: itLinkBombFallProcMap (itMapCheckDestroyDropped)
static bool bomb_fall_map(World *w, Entity *it)
{
    BombVars *v = BMV(it);
    u32 ev = env_air(w, it, 0);   // itMapTestAllCollisionFlag(MAP_FLAG_FLOOR)
    bool landed = (ev & SM_ENV_LANDED) != 0;
    bomb_rebound(it, BOMB_MAP_REBOUND_COMMON);
    if (landed) {
        bomb_ground_rebound(it, BOMB_MAP_REBOUND_GROUND);
        bomb_set_spin_vel_lr(it);
        v->times_landed++;
        if (v->times_landed == ITEM_LANDING_DESPAWN_CHECK) {
            // a thrown item may vanish at its first landing (always after four throws)
            if (v->times_thrown != 0 &&
                (v->times_thrown == ITEM_THROW_NUM_MAX ||
                 rng_gameplay(w, entity_index(w, it), "item_throw_despawn", ITEM_THROW_DESPAWN_RANDOM) == 0))
                return true;
        }
        if (v->times_landed == ITEM_LANDING_NUM_MAX) bomb_wait_set(it);
    }
    return false;
}

// ref: itLinkBombThrownProcMap (itMapCheckMapReboundProcAll): any touch ends the flight (a fast one sets it off)
static bool bomb_thrown_map(World *w, Entity *it)
{
    Vec3 vel = it->kin.ch[KIN_SELF];
    env_air(w, it, 0);   // itMapTestAllCollisionFlag(MAP_FLAG_MAIN_MASK)
    bool any = (it->coll.mask_curr & ITEM_MAIN_MASK) != 0;
    bomb_rebound(it, BOMB_MAP_REBOUND_COMMON);
    if (it->coll.mask_curr & SM_COLL_FLOOR) {
        Vec3 *v = &it->kin.ch[KIN_SELF];
        reflect2d(v, v3(it->coll.floor_normal.x, it->coll.floor_normal.y, 0.0F));
        f32 mag = ssb64_sqrtf((v->x * v->x) + (v->y * v->y));
        if (mag != 0.0F) {
            v->x = (v->x / mag) * (mag * BOMB_MAP_REBOUND_GROUND);
            v->y = (v->y / mag) * (mag * BOMB_MAP_REBOUND_GROUND);
        }
        bomb_set_spin_vel_lr(it);
    }
    if (any) {
        bomb_fall_set(it);   // itLinkBombFallSetStatus
        f32 ax = (vel.x < 0.0F) ? -vel.x : vel.x, ay = (vel.y < 0.0F) ? -vel.y : vel.y;
        if (ax > BOMB_EXPLODE_THRESHOLD_VEL_X || ay > BOMB_EXPLODE_THRESHOLD_VEL_Y) bomb_explode_init(w, it);
    }
    return false;
}

// the item's status descs (ref: dItLinkBombStatusDescs; the item's own desc is the hold's)
static const SSB64WeaponDesc kBombDescs[6] = {
    [BOMB_WAIT] = { .kind = SSB64_WP_ITEM_LINKBOMB, .name = "link_bomb", .proc_update = bomb_wait_update, .proc_map = bomb_wait_map,
                    .proc_damage = bomb_damage },
    [BOMB_FALL] = { .kind = SSB64_WP_ITEM_LINKBOMB, .name = "link_bomb", .proc_update = bomb_fall_update, .proc_map = bomb_fall_map,
                    .proc_damage = bomb_damage },
    [BOMB_HOLD] = { .kind = SSB64_WP_ITEM_LINKBOMB, .name = "link_bomb", .proc_update = bomb_hold_update },
    [BOMB_THROWN] = { .kind = SSB64_WP_ITEM_LINKBOMB, .name = "link_bomb", .proc_update = bomb_fall_update, .proc_map = bomb_thrown_map,
                      .proc_hit = bomb_thrown_hit, .proc_shield = bomb_shield, .proc_hop = bomb_hop, .proc_reflector = bomb_reflector,
                      .proc_damage = bomb_damage },
    [BOMB_DROPPED] = { .kind = SSB64_WP_ITEM_LINKBOMB, .name = "link_bomb", .proc_update = bomb_dropped_update,
                       .proc_map = bomb_thrown_map, .proc_hit = bomb_dropped_hit, .proc_shield = bomb_shield, .proc_hop = bomb_hop,
                       .proc_reflector = bomb_reflector, .proc_damage = bomb_dropped_damage },
    [BOMB_EXPLODE] = { .kind = SSB64_WP_ITEM_LINKBOMB, .name = "link_bomb", .proc_update = bomb_explode_update },
};
const SSB64WeaponDesc *ssb64_link_bomb_desc(u8 status) { return &kBombDescs[status < 6 ? status : 0]; }

// ref: itLinkBombMakeItem (ITEM_FLAG_PARENT_FIGHTER) then itMainSetFighterHold: made in the fighter's origin and put in the hand
static Entity *bomb_make(World *w, Entity *fp)
{
    Entity *it = ssb64_weapon_make_ex(w, fp, SSB64_WP_ITEM_LINKBOMB, v3(fp->posture.pos.x, fp->posture.pos.y, fp->posture.pos.z), false);
    if (!it) return NULL;
    SSB64Weapon *x = ssb64_weapon(it);
    BombVars *v = BMV(it);
    memset(v, 0, sizeof *v);
    it->posture.facing = +1;   // itMainSetSpinVelLR with no velocity
    x->attack_state = 0;       // the item desc's nGMAttackStateOff
    ssb64_weapon_sync(it);
    v->lifetime = BOMB_LIFETIME;
    v->scale_id = 0;
    v->scale_int = BOMB_SCALE_INT;
    x->can_rehit_shield = 1;
    it->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
    // itMainSetFighterHold
    ssb64_ext(fp)->item = entity_handle(w, it);
    x->player = fp->fighter.port;
    it->situation = SM_AIR;
    x->is_hold = 1;
    x->damage_status = SSB64_HITSTATUS_NONE;   // itLinkBombHoldSetStatus
    bomb_set_status(it, BOMB_HOLD);
    return it;
}

// --- the common ItemThrow statuses (ref: ftcommonitemthrow.c): LightThrow* 104..121 ---------------------------

enum { ST_LIGHTTHROWDROP = 104, ST_LIGHTTHROWDASH, ST_LIGHTTHROWF, ST_LIGHTTHROWB, ST_LIGHTTHROWHI, ST_LIGHTTHROWLW,
       ST_LIGHTTHROWF4, ST_LIGHTTHROWB4, ST_LIGHTTHROWHI4, ST_LIGHTTHROWLW4, ST_LIGHTTHROWAIRF, ST_LIGHTTHROWAIRB, ST_LIGHTTHROWAIRHI,
       ST_LIGHTTHROWAIRLW, ST_LIGHTTHROWAIRF4, ST_LIGHTTHROWAIRB4, ST_LIGHTTHROWAIRHI4, ST_LIGHTTHROWAIRLW4 };
enum { ST_HEAVYTHROWF = 122, ST_HEAVYTHROWB, ST_HEAVYTHROWF4, ST_HEAVYTHROWB4 };
enum { DK_ST_HEAVYTHROWF = 246, DK_ST_HEAVYTHROWB4 = 249 };   // Donkey Kong's (ftdonkey.h; HeavyThrow + HeavyThrow4Start)
// ref: dFTCommonDataItemThrowDescs (is_smash_throw, vel_scale, angle, damage_scale): LightThrow* then HeavyThrow*
static const struct { u8 smash; s16 vel, angle, damage; } kThrowDescs[22] = {
    { 0, 36, 110, 50 }, { 0, 120, 10, 100 }, { 0, 60, 15, 100 }, { 0, 60, 15, 100 }, { 0, 65, 90, 100 }, { 0, 65, -70, 100 },
    { 1, 110, 8, 100 }, { 1, 110, 8, 100 }, { 1, 110, 90, 100 }, { 1, 110, -70, 100 },
    { 0, 75, 8, 100 }, { 0, 75, 8, 100 }, { 0, 80, 90, 100 }, { 0, 75, -90, 100 },
    { 1, 120, 7, 100 }, { 1, 120, 7, 100 }, { 1, 120, 90, 100 }, { 1, 140, -90, 100 },
    { 0, 70, 60, 100 }, { 0, 70, 60, 100 }, { 1, 90, 20, 100 }, { 1, 90, 20, 100 },
};

// ref: ftcommon.h ftCommonItemThrowStatusVars
typedef struct ItemThrowVars { s32 turn_tics, turn_rotate_step, turn_invert_lr_wait; f32 throw_vel, throw_damage; s32 throw_angle; } ItemThrowVars;
#define ITV(e) S64_VARS(e, ItemThrowVars)
// ref: ftcommon.h status_vars.common.lift
typedef struct LiftVars { s32 turn_tics; } LiftVars;

// ref: ftCommonItemThrowUpdateModelYaw: a turning throw (backward) spins the body round over the script's flag 3 frames
static void itemthrow_yaw(World *w, Entity *e)
{
    (void)w;
    ItemThrowVars *v = ITV(e);
    if (FLAG(e, 3) != 0) {
        v->turn_rotate_step = v->turn_tics = (s32)FLAG(e, 3);
        v->turn_invert_lr_wait = (s32)FLAG(e, 3) / 2;
        FLAG(e, 3) = 0;
    }
    if (v->turn_tics != 0) {
        v->turn_tics--;
        if (v->turn_invert_lr_wait != 0) {
            v->turn_invert_lr_wait--;
            if (v->turn_invert_lr_wait == 0) LR(e) = -LR(e);
        }
        e->posture.rot.y -= F_CLC_DTOR32(180.0F / (f32)v->turn_rotate_step);   // TopN's yaw
    }
}

static s32 sext12(u32 v) { return (s32)((v & 0xFFFu) << 20) >> 20; }

// itMainSetFighterDrop for the bomb: DroppedSetStatus, then released (the stat flags are the item throw's)
static void bomb_drop(World *w, Entity *it, Vec3 vel, f32 throw_mul)
{
    SSB64Weapon *x = ssb64_weapon(it);
    x->damage_status = SSB64_HITSTATUS_NORMAL;
    BMV(it)->drop_update_wait = 10;
    x->is_damage_all = 1;
    bomb_set_status(it, BOMB_DROPPED);
    bomb_release(w, it, vel, throw_mul);
}

// ref: ftSetupDropItem (itMainSetFighterDrop with no velocity and a throw_mul of 1)
void ssb64_item_drop(World *w, Entity *fp)
{
    Entity *it = bomb_held_by(w, fp);
    if (!it) return;
    if (is_bomb(it)) bomb_drop(w, it, v3(0.0F, 0.0F, 0.0F), 1.0F);
    else ssb64_item_release(w, it, fp, v3(0.0F, 0.0F, 0.0F), 1.0F, true, false);
}

// ref: ftCommonItemThrowProcUpdate
static void itemthrow_update(World *w, Entity *e)
{
    ItemThrowVars *v = ITV(e);
    itemthrow_yaw(w, e);
    if (FLAG(e, 2) != 0) {   // the script's throw speed and angle (motion_vars.item_throw.vel, .angle)
        v->throw_vel = (f32)((FLAG(e, 2) >> 12) & 0xFFFu) * 0.01F;
        v->throw_angle = sext12(FLAG(e, 2));
        FLAG(e, 2) = 0;
    }
    if (FLAG(e, 1) != 0) {   // ... and its damage (item_throw.damage)
        v->throw_damage = (f32)(FLAG(e, 1) & 0xFFFFFFu) * 0.01F;
        FLAG(e, 1) = 0;
    }
    Entity *it = bomb_held_by(w, e);
    if (it && FLAG(e, 0) != 0) {
        s32 st = e->sm.id;
        if (st >= DK_ST_HEAVYTHROWF && st <= DK_ST_HEAVYTHROWB4) st -= ST_HEAVYTHROWF4;   // Donkey Kong's own (the common ids' place)
        s32 k = st - ST_LIGHTTHROWDROP;
        DataPtr a = ssb64_attr(w, e);
        f32 vel_base = (f32)kThrowDescs[k].vel * v->throw_vel * (f32)FTAttributes_itemthrow_vel_scale(a) * 0.01F;   // F_PCT_TO_DEC
        s32 angle = (v->throw_angle == 361) ? kThrowDescs[k].angle : v->throw_angle;
        f32 damage_mul = ((f32)kThrowDescs[k].damage * 0.01F) * v->throw_damage * (f32)FTAttributes_itemthrow_damage_scale(a) * 0.01F;
        Vec3 vel = v3(__cosf(F_CLC_DTOR32((f32)angle)) * vel_base * (f32)LR(e), __sinf(F_CLC_DTOR32((f32)angle)) * vel_base, 0.0F);
        SSB64Weapon *x = ssb64_weapon(it);
        if (!is_bomb(it)) ssb64_item_release(w, it, e, vel, damage_mul, k == 0, kThrowDescs[k].smash != 0);   // a common item
        else if (k == 0) bomb_drop(w, it, vel, damage_mul);
        else {        // itMainSetFighterThrow
            x->damage_status = SSB64_HITSTATUS_NORMAL;
            x->is_damage_all = 1;
            bomb_set_status(it, BOMB_THROWN);
            bomb_release(w, it, vel, damage_mul);
        }
        FLAG(e, 0) = 0;
    }
    if (S64_ANIM_FRAME(e) <= 0.0F) ssb64s_wait_or_fall(w, e);
}

static void itemthrow_physics(World *w, Entity *e)
{
    if (e->situation == SM_AIR) ssb64s_phys_air_drift(w, e);
    else ssb64s_phys_ground_friction(w, e);
}
static void itemthrow_dash_physics(World *w, Entity *e) { ssb64s_phys_ground_transn(w, e); }   // ftPhysicsApplyGroundVelTransN

// ref: mpCommonSetFighterFallOnEdgeBreak / mpCommonProcFighterWaitOrLanding
static void itemthrow_map(World *w, Entity *e) { ssb64s_map_fall_on_edge_break(w, e); }
static void itemthrow_air_map(World *w, Entity *e)
{
    if (ssb64_env_air(w, e, 0) & SM_ENV_LANDED) ssb64s_wait_or_landing(w, e);
}

// ref: ftCommonItemThrowSetStatus
void ssb64_item_throw_set(World *w, Entity *e, s32 status)
{
    FLAG(e, 0) = FLAG(e, 1) = FLAG(e, 2) = FLAG(e, 3) = 0;
    ssb64_set_status(w, e, status, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    ssb64_play_anim_events(w, e);
    ItemThrowVars *v = ITV(e);
    v->turn_tics = 0;
    v->throw_angle = 361;
    v->throw_vel = 1.0F;
    v->throw_damage = 1.0F;
    itemthrow_yaw(w, e);
}

// ref: ftCommonLightThrowCheckItemTypeThrow: an A press with Z held, or any with a Throw-type item (the bomb's)
bool ssb64_item_throw_a(World *w, Entity *e)
{
    Entity *it = bomb_held_by(w, e);
    return it && (e->input.tap & SM_BTN_A) && ((e->input.hold & SM_BTN_Z) || ssb64_item_type(it) == SSB64_ITTYPE_THROW);
}

// ref: ftCommonLightThrowDecideSetStatus: the stick picks the throw (a smash flick in 8 frames, a tilt, else forward)
bool ssb64_item_throw_decide(World *w, Entity *e)
{
    if (!ssb64_item_throw_a(w, e)) return false;
    const SSB64Ext *x = ssb64_ext(e);
    s32 st;
    s32 sx = S64_STICK_X(e), sy = S64_STICK_Y(e);
    f32 ang = ssb64s_stick_angle(e);
    f32 aang = (ang < 0.0F) ? -ang : ang;
    if (s64_iabs(sx) >= 56 && x->hold_stick_x < 8) st = ((sx * LR(e)) >= 0) ? ST_LIGHTTHROWF4 : ST_LIGHTTHROWB4;
    else if (sy >= 53 && x->hold_stick_y < (4 + FTAttributes_kneebend_anim_length(ssb64_attr(w, e)))) st = ST_LIGHTTHROWHI4;
    else if (sy <= -53 && x->hold_stick_y < 4) st = ST_LIGHTTHROWLW4;
    else if (s64_iabs(sx) >= 20 && aang <= F_CLC_DTOR32(50.0F)) st = ((sx * LR(e)) >= 0) ? ST_LIGHTTHROWF : ST_LIGHTTHROWB;
    else if (sy >= 20 && ang > F_CLC_DTOR32(50.0F)) st = ST_LIGHTTHROWHI;
    else if (sy <= -20 && ang < -F_CLC_DTOR32(50.0F)) st = ST_LIGHTTHROWLW;
    else st = (ssb64_item_type(bomb_held_by(w, e)) == SSB64_ITTYPE_THROW) ? ST_LIGHTTHROWF : ST_LIGHTTHROWDROP;
    ssb64_item_throw_set(w, e, st);
    return true;
}
bool ssb64_item_throw_dash(World *w, Entity *e)
{
    if (!ssb64_item_throw_a(w, e)) return false;
    ssb64_item_throw_set(w, e, ST_LIGHTTHROWDASH);
    return true;
}
// ref: ftCommonLightThrowCheckInterruptGuardOn: an A press with the item out of the shield (a throw out of a shield
// slide is the dash throw); the slide counter runs down here
bool ssb64_item_throw_guard(World *w, Entity *e)
{
    SSB64GuardVars *g = S64_VARS(e, SSB64GuardVars);
    if (bomb_held_by(w, e) && (e->input.tap & SM_BTN_A)) {
        if (g->slide_tics != 0) ssb64_item_throw_set(w, e, ST_LIGHTTHROWDASH);
        else ssb64_item_throw_decide(w, e);
        return true;
    }
    if (g->slide_tics != 0) g->slide_tics--;
    return false;
}
// ref: ftCommonLightThrowCheckInterruptEscape: a roll with the buffer left throws out of it
bool ssb64_item_throw_escape(World *w, Entity *e, s32 *buffer)
{
    if (ssb64_item_throw_a(w, e) && *buffer != 0) {
        ssb64_item_throw_set(w, e, (e->sm.id == SSB64_ST_ESCAPEF) ? ST_LIGHTTHROWF4 : ST_LIGHTTHROWB4);
        return true;
    }
    if (*buffer != 0) (*buffer)--;
    return false;
}
// ref: ftCommonAttackAirCheckInterruptCommon's item branch (the bomb is Throw type): the throw the stick picks, in the air
bool ssb64_item_throw_air(World *w, Entity *e)
{
    if (!ssb64_item_throw_a(w, e)) return false;
    const SSB64Ext *x = ssb64_ext(e);
    s32 sx = S64_STICK_X(e), sy = S64_STICK_Y(e), st;
    if (s64_iabs(sx) < 20 && s64_iabs(sy) < 20) {
        st = ST_LIGHTTHROWAIRF;
    } else {
        f32 angle = ssb64s_stick_angle(e);
        if (angle > F_CLC_DTOR32(50.0F)) st = (x->hold_stick_y < 8) ? ST_LIGHTTHROWAIRHI4 : ST_LIGHTTHROWAIRHI;
        else if (angle < F_CLC_DTOR32(-50.0F)) st = (x->hold_stick_y < 8) ? ST_LIGHTTHROWAIRLW4 : ST_LIGHTTHROWAIRLW;
        else if ((sx * LR(e)) >= 0) st = (x->hold_stick_x < 8) ? ST_LIGHTTHROWAIRF4 : ST_LIGHTTHROWAIRF;
        else st = (x->hold_stick_x < 8) ? ST_LIGHTTHROWAIRB4 : ST_LIGHTTHROWAIRB;
    }
    ssb64_item_throw_set(w, e, st);
    return true;
}

static void itemthrow_ground_friction(World *w, Entity *e) { ssb64s_phys_ground_friction(w, e); }

// --- picking an item up (ref: ftcommonget.c) -----------------------------------------------------------------

enum { ST_LIGHTGET = 100, ST_HEAVYGET, ST_LIFTWAIT, ST_LIFTTURN };

#define GET_MASK_LIGHT (1 << 0)   // FTCOMMON_GET_MASK_LIGHT
#define GET_MASK_HEAVY (1 << 1)   // FTCOMMON_GET_MASK_HEAVY

// ref: ftCommonGetFindItem: the closest resting item of a weight in `mask` within the fighter's reach for that weight
// (offset ahead of him and range, widened by the item's own map box) on the floor line he stands on
static Entity *get_find_item(World *w, Entity *fp, u32 mask)
{
    DataPtr a = ssb64_attr(w, fp);
    Entity *best = NULL;
    f32 closest = F32_MAX;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *it = &w->entities[i];
        if (it->kind != SM_KIND_ARTICLE || it->game != SM_GAME_SSB64) continue;
        s32 weight;
        if (it->art.kind == SSB64_WP_ITEM_LINKBOMB) {
            const SSB64Weapon *x = ssb64_cweapon(it);
            if (x->is_hold || x->phase != BOMB_WAIT) continue;   // is_allow_pickup: a bomb lying still
            weight = SSB64_ITWEIGHT_LIGHT;
        } else if ((weight = ssb64_item_pickup_weight(it)) < 0) continue;   // a common item lying still
        if (fp->coll.floor_line != it->coll.floor_line) continue;
        bool heavy = (weight == SSB64_ITWEIGHT_HEAVY);
        if (!(mask & (heavy ? GET_MASK_HEAVY : GET_MASK_LIGHT))) continue;
        f32 px, py, rx, ry;
        if (heavy) {
            px = fp->posture.pos.x + ((f32)fp->posture.facing * FTAttributes_item_pickup_pickup_offset_heavy_x(a));
            py = fp->posture.pos.y + FTAttributes_item_pickup_pickup_offset_heavy_y(a);
            rx = FTAttributes_item_pickup_pickup_range_heavy_x(a), ry = FTAttributes_item_pickup_pickup_range_heavy_y(a);
        } else {
            px = fp->posture.pos.x + ((f32)fp->posture.facing * FTAttributes_item_pickup_pickup_offset_light_x(a));
            py = fp->posture.pos.y + FTAttributes_item_pickup_pickup_offset_light_y(a);
            rx = FTAttributes_item_pickup_pickup_range_light_x(a), ry = FTAttributes_item_pickup_pickup_range_light_y(a);
        }
        const Diamond *d = &it->coll.diamond;
        bool in = ((px - rx) - d->right < it->posture.pos.x) && (it->posture.pos.x < (rx + px + d->right)) &&
                  (((py - ry) - d->top) < it->posture.pos.y) && (it->posture.pos.y < ((ry + py) - d->bottom));
        if (!in) continue;
        f32 dist = (px < it->posture.pos.x) ? -(px - it->posture.pos.x) : (px - it->posture.pos.x);
        if (dist < closest) { closest = dist; best = it; }
    }
    return best;
}

// ref: itMainSetFighterHold (the item changes hands: its maker's credit becomes the holder's)
static void item_hold(World *w, Entity *it, Entity *fp)
{
    if (!is_bomb(it)) { ssb64_item_set_hold(w, it, fp); return; }
    SSB64Weapon *x = ssb64_weapon(it);
    article_hand_over(w, it, fp);
    ssb64_ext(fp)->item = entity_handle(w, it);
    x->owner_none = 0;
    x->player = fp->fighter.port;
    it->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
    it->situation = SM_AIR;   // itMapSetAir
    x->is_hold = 1;
    x->damage_status = SSB64_HITSTATUS_NONE;   // itLinkBombHoldSetStatus
    bomb_set_status(it, BOMB_HOLD);
}

static void liftwait_set(World *w, Entity *e);

// ref: ftCommonGetProcUpdate: the script's flag 1 takes the item (a heavy one in HeavyGet); the end of the motion goes to
// Wait, or with a heavy item to LiftWait (Donkey Kong's: his ThrowFWait)
static void lightget_update(World *w, Entity *e)
{
    bool heavy = (e->sm.id == ST_HEAVYGET);
    if (FLAG(e, 1) != 0) {
        FLAG(e, 1) = 0;
        Entity *it = get_find_item(w, e, heavy ? GET_MASK_HEAVY : GET_MASK_LIGHT);
        if (it) item_hold(w, it, e);
    }
    if (S64_ANIM_FRAME(e) <= 0.0F) {
        Entity *it = bomb_held_by(w, e);
        if (heavy) {
            if (!it) ssb64s_wait_set(w, e);
            else if (ssb64_char(w, e)->base.kind == 2) ssb64_donkey_throwf_wait_set(w, e);   // nFTKindDonkey
            else liftwait_set(w, e);
            return;
        }
        if (it) ssb64_item_consume(w, e, it);   // a Consume-type item is eaten (ftCommonLightGetProcDamage)
        ssb64s_wait_set(w, e);
    }
}

// ref: ftCommonHeavyGetProcDamage: a hit drops the heavy item
void ssb64_item_heavyget_proc_damage(World *w, Entity *e)
{
    if (bomb_held_by(w, e)) ssb64_item_drop(w, e);
}
// ref: ftCommonHeavyGetProcMap: off the floor the item drops and he falls
static void heavyget_map(World *w, Entity *e)
{
    if (!ssb64_env_ground(w, e, SM_EDGE_RUN_OFF)) {
        if (bomb_held_by(w, e)) ssb64_item_drop(w, e);
        ssb64s_fall_set(w, e);
    }
}
// ref: ftCommonHeavyThrowProcMap: off the floor's end (mpCommonCheckFighterOnEdge) the same
static void heavythrow_map(World *w, Entity *e)
{
    if (!ssb64_env_ground(w, e, SM_EDGE_STOP)) {
        if (bomb_held_by(w, e)) ssb64_item_drop(w, e);
        ssb64s_fall_set(w, e);
    }
}

// ref: ftCommonHeavyThrowDecideSetStatus: a smash flick throws hard forward or back, a tilt forward or back, else forward
static void heavythrow_decide(World *w, Entity *e)
{
    const SSB64Ext *x = ssb64_ext(e);
    s32 sx = S64_STICK_X(e), st;
    f32 ang = ssb64s_stick_angle(e);
    if (s64_iabs(sx) >= 56 && x->hold_stick_x < 8) st = ((sx * LR(e)) >= 0) ? ST_HEAVYTHROWF4 : ST_HEAVYTHROWB4;
    else if (s64_iabs(sx) >= 20 && ((ang < 0.0F) ? -ang : ang) <= F_CLC_DTOR32(50.0F)) st = ((sx * LR(e)) >= 0) ? ST_HEAVYTHROWF : ST_HEAVYTHROWB;
    else st = ST_HEAVYTHROWF;
    if (ssb64_char(w, e)->base.kind == 2) st += ST_HEAVYTHROWF4;   // nFTKindDonkey: his own (nFTDonkeyStatusHeavyThrowF ..)
    ssb64_item_throw_set(w, e, st);
    ssb64_ext(e)->proc_damage = SSB64_PROC_DAMAGE_HEAVYGET;
}
// ref: ftCommonHeavyThrowCheckInterruptCommon: A or B throws the heavy item
bool ssb64_item_heavythrow_check(World *w, Entity *e)
{
    if (!bomb_held_by(w, e) || !(e->input.tap & (SM_BTN_A | SM_BTN_B))) return false;
    heavythrow_decide(w, e);
    return true;
}

// ref: ftCommonLiftWaitSetStatus (the motion is the one HeavyGet left: script -2)
static void liftwait_set(World *w, Entity *e)
{
    ssb64_set_status(w, e, ST_LIFTWAIT, 0.0F, 1.0F, SSB64_PRESERVE_NONE);   // (FTSTATUS_PRESERVE_SLOPECONTOUR: the feet on a slope, presentation)
    ssb64_ext(e)->proc_damage = SSB64_PROC_DAMAGE_HEAVYGET;
}
// ref: ftCommonLiftTurnUpdateModelYaw: TopN turns by -180/8 degrees a frame; halfway he faces the other way
static void liftturn_yaw(Entity *e)
{
    LiftVars *v = S64_VARS(e, LiftVars);
    v->turn_tics--;
    e->posture.rot.y += -(F_CLC_DTOR32(180.0F) / 8.0F);   // FTCOMMON_LIFT_TURN_STEP
    if (v->turn_tics == (8 / 2)) {
        LR(e) = -LR(e);
        e->kin.ch[KIN_SELF_GROUND].x = -e->kin.ch[KIN_SELF_GROUND].x;
    }
}
// ref: ftCommonLiftTurnSetStatus
static void liftturn_set(World *w, Entity *e)
{
    ssb64_set_status(w, e, ST_LIFTTURN, 0.0F, 1.0F, SSB64_PRESERVE_NONE);   // (FTSTATUS_PRESERVE_SLOPECONTOUR: the feet on a slope, presentation)
    ssb64_ext(e)->proc_damage = SSB64_PROC_DAMAGE_HEAVYGET;
    S64_VARS(e, LiftVars)->turn_tics = 8;   // FTCOMMON_LIFT_TURN_FRAMES
    liftturn_yaw(e);
}
// ref: ftCommonLiftWaitProcInterrupt: the throw, else a turn (ftCommonLiftTurnCheckInterruptLiftWait)
static void liftwait_interrupt(World *w, Entity *e)
{
    if (ssb64_item_heavythrow_check(w, e)) return;
    if (ssb64s_input_turn(e)) liftturn_set(w, e);
}
// ref: ftCommonLiftTurnProcUpdate / ProcInterrupt
static void liftturn_update(World *w, Entity *e)
{
    liftturn_yaw(e);
    if (S64_VARS(e, LiftVars)->turn_tics == 0) liftwait_set(w, e);
}
static void liftturn_interrupt(World *w, Entity *e) { (void)ssb64_item_heavythrow_check(w, e); }
// ref: ftCommonLightGetProcMap
static void lightget_map(World *w, Entity *e)
{
    if (!ssb64_env_ground(w, e, SM_EDGE_RUN_OFF)) {
        Entity *it = bomb_held_by(w, e);
        if (it) ssb64_item_consume(w, e, it);
        ssb64s_fall_set(w, e);
    }
}
static const StateDef kLightGet = { "LightGet", ST_LIGHTGET, -1, lightget_update, NULL, itemthrow_ground_friction, lightget_map };
static const StateDef kHeavyGet = { "HeavyGet", ST_HEAVYGET, -1, lightget_update, NULL, itemthrow_ground_friction, heavyget_map };
static const StateDef kLiftWait = { "LiftWait", ST_LIFTWAIT, -1, NULL, liftwait_interrupt, itemthrow_ground_friction, heavyget_map };
static const StateDef kLiftTurn = { "LiftTurn", ST_LIFTTURN, -1, liftturn_update, liftturn_interrupt, itemthrow_ground_friction, heavyget_map };

// ref: ftCommonGetCheckInterruptCommon (the check the jabs and tilts make before they start): an item within reach is
// picked up instead (ftCommonGetSetStatus: HeavyGet for a heavy one)
bool ssb64_item_get_check(World *w, Entity *e)
{
    if (bomb_held_by(w, e)) return false;
    Entity *it = get_find_item(w, e, GET_MASK_LIGHT | GET_MASK_HEAVY);
    if (!it) return false;
    bool heavy = !is_bomb(it) && ssb64_item_heavy(it);
    FLAG(e, 1) = 0;
    ssb64_set_status(w, e, heavy ? ST_HEAVYGET : ST_LIGHTGET, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    ssb64_play_anim_events(w, e);
    if (heavy) ssb64_ext(e)->proc_damage = SSB64_PROC_DAMAGE_HEAVYGET;   // (LightGet's eats a Consume item: not here)
    return true;
}

// The statuses (ref: ftcommonstatus.h Status 104..121); Z with A or stick throws use the gates above
static const StateDef kThrowStates[22] = {
#define TS(id, name, phys, map) [id - ST_LIGHTTHROWDROP] = { name, id, -1, itemthrow_update, NULL, phys, map }
    TS(ST_LIGHTTHROWDROP, "LightThrowDrop", itemthrow_physics, itemthrow_map),
    TS(ST_LIGHTTHROWDASH, "LightThrowDash", itemthrow_dash_physics, itemthrow_map),
    TS(ST_LIGHTTHROWF, "LightThrowF", itemthrow_physics, itemthrow_map),
    TS(ST_LIGHTTHROWB, "LightThrowB", itemthrow_physics, itemthrow_map),
    TS(ST_LIGHTTHROWHI, "LightThrowHi", itemthrow_physics, itemthrow_map),
    TS(ST_LIGHTTHROWLW, "LightThrowLw", itemthrow_physics, itemthrow_map),
    TS(ST_LIGHTTHROWF4, "LightThrowF4", itemthrow_physics, itemthrow_map),
    TS(ST_LIGHTTHROWB4, "LightThrowB4", itemthrow_physics, itemthrow_map),
    TS(ST_LIGHTTHROWHI4, "LightThrowHi4", itemthrow_physics, itemthrow_map),
    TS(ST_LIGHTTHROWLW4, "LightThrowLw4", itemthrow_physics, itemthrow_map),
    TS(ST_LIGHTTHROWAIRF, "LightThrowAirF", itemthrow_physics, itemthrow_air_map),
    TS(ST_LIGHTTHROWAIRB, "LightThrowAirB", itemthrow_physics, itemthrow_air_map),
    TS(ST_LIGHTTHROWAIRHI, "LightThrowAirHi", itemthrow_physics, itemthrow_air_map),
    TS(ST_LIGHTTHROWAIRLW, "LightThrowAirLw", itemthrow_physics, itemthrow_air_map),
    TS(ST_LIGHTTHROWAIRF4, "LightThrowAirF4", itemthrow_physics, itemthrow_air_map),
    TS(ST_LIGHTTHROWAIRB4, "LightThrowAirB4", itemthrow_physics, itemthrow_air_map),
    TS(ST_LIGHTTHROWAIRHI4, "LightThrowAirHi4", itemthrow_physics, itemthrow_air_map),
    TS(ST_LIGHTTHROWAIRLW4, "LightThrowAirLw4", itemthrow_physics, itemthrow_air_map),
    TS(ST_HEAVYTHROWF, "HeavyThrowF", itemthrow_ground_friction, heavythrow_map),
    TS(ST_HEAVYTHROWB, "HeavyThrowB", itemthrow_ground_friction, heavythrow_map),
    TS(ST_HEAVYTHROWF4, "HeavyThrowF4", itemthrow_ground_friction, heavythrow_map),
    TS(ST_HEAVYTHROWB4, "HeavyThrowB4", itemthrow_ground_friction, heavythrow_map),
#undef TS
};
// Donkey Kong's HeavyThrow statuses (ref: dFTDonkeySpecialStatusDescs 246..249: ftCommonItemThrowProcUpdate,
// ftCommonItemThrowProcPhysics, mpCommonUpdateFighterKinetics)
static const StateDef kDonkeyHeavyThrow[4] = {
    { "HeavyThrowF", DK_ST_HEAVYTHROWF, -1, itemthrow_update, NULL, itemthrow_physics, ssb64s_map_update_kinetics },
    { "HeavyThrowB", DK_ST_HEAVYTHROWF + 1, -1, itemthrow_update, NULL, itemthrow_physics, ssb64s_map_update_kinetics },
    { "HeavyThrowF4", DK_ST_HEAVYTHROWF + 2, -1, itemthrow_update, NULL, itemthrow_physics, ssb64s_map_update_kinetics },
    { "HeavyThrowB4", DK_ST_HEAVYTHROWB4, -1, itemthrow_update, NULL, itemthrow_physics, ssb64s_map_update_kinetics },
};
const StateDef *ssb64_item_dk_heavythrow_state(s32 status)
{
    return (status >= DK_ST_HEAVYTHROWF && status <= DK_ST_HEAVYTHROWB4) ? &kDonkeyHeavyThrow[status - DK_ST_HEAVYTHROWF] : NULL;
}

// --- the hammer (ref: fthammer.c, ftcommonhammerwait/walk/turn/kneebend/fall/landing.c) -----------------------------------------
enum { ST_HAMMERWAIT = 146, ST_HAMMERWALK, ST_HAMMERTURN, ST_HAMMERKNEEBEND, ST_HAMMERFALL, ST_HAMMERLANDING };
#define MOTION_HAMMERWAIT 132   // nFTCommonMotionHammerWait (kSSB64StatusMotion[146])
#define MOTION_HAMMERWALK 133
#define HAMMER_COLANIM 0x49     // FTCOMMON_HAMMER_COLANIM_ID (US)
#define HAMMER_TURN_FRAMES 12
#define HAMMER_SKIPLANDING_VEL_Y_MAX (-20.0F)
#define HAMMER_KNEEBEND_SHORTHOP_FRAMES 3.0F   // FTCOMMON_KNEEBEND_SHORTHOP_FRAMES
// ref: FTCommonHammerStatusVars
typedef struct HammerVars { f32 kneebend_anim_frame, landing_anim_frame; s32 input_source, jump_force; u8 is_shorthop; } HammerVars;

// ref: ftHammerCheckMotionWaitOrWalk, ftHammerGetAnimFrame, ftHammerGetStatUpdateFlags: from the hammer's Wait or Walk motion the
// next one carries on at the same frame and keeps its hitboxes (and its parts and colour)
static bool hammer_wait_or_walk(Entity *e) { s32 m = ssb64_ext(e)->motion_id; return m == MOTION_HAMMERWAIT || m == MOTION_HAMMERWALK; }
static void hammer_set(World *w, Entity *e, s32 status)
{
    bool carry = hammer_wait_or_walk(e);
    ssb64_set_status(w, e, status, carry ? S64_ANIM_FRAME(e) : 0.0F, 1.0F,
                     carry ? (SSB64_PRESERVE_MODELPART | SSB64_PRESERVE_COLANIM | SSB64_PRESERVE_HIT) : SSB64_PRESERVE_NONE);
    if (!carry) ssb64_fx_colanim(w, e, HAMMER_COLANIM, 0);   // ftHammerSetColAnim (kept when it was preserved)
}
// ref: ftHammerSetStatusHammerWait
void ssb64_hammer_wait_set(World *w, Entity *e)
{
    if (e->situation == SM_AIR) ssb64s_set_ground(e);
    hammer_set(w, e, ST_HAMMERWAIT);
}
// ref: ftCommonHammerFallSetStatus
void ssb64_hammer_fall_set(World *w, Entity *e)
{
    if (e->situation == SM_GROUND) ssb64s_set_air(e);
    hammer_set(w, e, ST_HAMMERFALL);
    ssb64s_clamp_air_x_max(w, e);
}
// ref: ftCommonHammerKneeBendSetStatus / CheckInterruptCommon
static void hammer_kneebend_set(World *w, Entity *e, s32 input_source)
{
    hammer_set(w, e, ST_HAMMERKNEEBEND);
    HammerVars *v = S64_VARS(e, HammerVars);
    v->jump_force = S64_STICK_Y(e);
    v->kneebend_anim_frame = 0.0F;
    v->input_source = input_source;
    v->is_shorthop = 0;
}
bool ssb64_hammer_gate_kneebend(World *w, Entity *e)
{
    s32 src = ssb64s_kneebend_input_common(w, e);
    if (src == 0) return false;
    hammer_kneebend_set(w, e, src);
    return true;
}
// ref: ftCommonHammerFallCheckInterruptCommon -> ftCommonHammerFallSetStatusPass
bool ssb64_hammer_gate_pass(World *w, Entity *e)
{
    if (!ssb64s_input_pass(e)) return false;
    bool carry = hammer_wait_or_walk(e);
    ssb64s_pass_set_param(w, e, ST_HAMMERFALL, carry ? S64_ANIM_FRAME(e) : 0.0F,
                          carry ? (SSB64_PRESERVE_MODELPART | SSB64_PRESERVE_COLANIM | SSB64_PRESERVE_HIT) : SSB64_PRESERVE_NONE);
    if (!carry) ssb64_fx_colanim(w, e, HAMMER_COLANIM, 0);
    return true;
}
// ref: ftCommonHammerFallCheckInterruptDamageFall: A or B out of a tumble with the hammer
bool ssb64_hammer_gate_damagefall(World *w, Entity *e)
{
    if (!ssb64_hammer_held(w, e) || !(e->input.tap & (SM_BTN_A | SM_BTN_B))) return false;
    ssb64_hammer_fall_set(w, e);
    return true;
}
// ref: ftCommonHammerTurnUpdateModelYaw: TopN turns by -180/12 degrees a frame; halfway he faces the other way
static void hammer_turn_yaw(Entity *e)
{
    if (FLAG(e, 1) == 0) return;
    FLAG(e, 1)--;
    if (FLAG(e, 1) == (HAMMER_TURN_FRAMES / 2)) S64_LR(e) = -S64_LR(e);
    e->posture.rot.y += -(F_CLC_DTOR32(180.0F) / HAMMER_TURN_FRAMES);
}
static void hammer_turn_update(World *w, Entity *e)
{
    hammer_turn_yaw(e);
    if (FLAG(e, 1) == 0) ssb64_hammer_wait_set(w, e);
}
static void hammer_turn_interrupt(World *w, Entity *e) { (void)ssb64_hammer_gate_kneebend(w, e); }
// ref: ftCommonHammerTurnSetStatus / CheckInterruptCommon
static bool hammer_gate_turn(World *w, Entity *e)
{
    if (!ssb64s_input_turn(e)) return false;
    FLAG(e, 1) = HAMMER_TURN_FRAMES;
    hammer_set(w, e, ST_HAMMERTURN);
    hammer_turn_yaw(e);
    return true;
}
// ref: ftCommonHammerWalkCheckInterruptCommon, ftHammerCheckGotoHammerWait
static bool hammer_gate_walk(World *w, Entity *e)
{
    if (!ssb64s_input_walk(e)) return false;
    hammer_set(w, e, ST_HAMMERWALK);
    return true;
}
// ref: ftHammerProcInterrupt
void ssb64_hammer_interrupt(World *w, Entity *e)
{
    if (!ssb64_hammer_gate_kneebend(w, e) && !ssb64_hammer_gate_pass(w, e) && !hammer_gate_turn(w, e)) (void)hammer_gate_walk(w, e);
}
// ref: ftCommonHammerWalkProcInterrupt
static void hammer_walk_interrupt(World *w, Entity *e)
{
    if (!ssb64_hammer_gate_kneebend(w, e) && !ssb64_hammer_gate_pass(w, e) && ssb64s_input_wait(e)) ssb64_hammer_wait_set(w, e);
}
// ref: ftHammerProcMap (mpCommonProcFighterOnFloor)
static void hammer_map(World *w, Entity *e)
{
    if (!ssb64_env_ground(w, e, SM_EDGE_RUN_OFF)) ssb64_hammer_fall_set(w, e);
}
// ref: ftCommonHammerKneeBendProcUpdate -> ftCommonHammerFallSetStatusJump
static void hammer_kneebend_update(World *w, Entity *e)
{
    HammerVars *v = S64_VARS(e, HammerVars);
    v->kneebend_anim_frame += 1.0F;
    if ((v->input_source == 2) && (v->kneebend_anim_frame <= HAMMER_KNEEBEND_SHORTHOP_FRAMES) && ssb64s_kneebend_button_release(e))
        v->is_shorthop = 1;
    if (v->kneebend_anim_frame < ATTR(w, e, kneebend_anim_length)) return;
    HammerVars hv = *v;
    ssb64s_set_air(e);
    hammer_set(w, e, ST_HAMMERFALL);
    s32 vx, vy;
    if (hv.input_source == 2) ssb64s_jump_force_button(S64_STICK_X(e), &vx, &vy, hv.is_shorthop != 0);   // FTCOMMON_KNEEBEND_INPUT_TYPE_BUTTON
    else { vx = S64_STICK_X(e); vy = hv.jump_force; }   // (no stick minimum, unlike the common jump)
    S64_VEL_AIR(e).y = (vy * ATTR(w, e, jump_height_mul)) + ATTR(w, e, jump_height_base);
    S64_VEL_AIR(e).x = vx * ATTR(w, e, jump_vel_x);
    ssb64_ext(e)->tap_stick_y = 254;   // FTINPUT_STICKBUFFER_TICS_MAX
}
static void hammer_kneebend_interrupt(World *w, Entity *e)
{
    (void)w;
    HammerVars *v = S64_VARS(e, HammerVars);
    if (v->jump_force < S64_STICK_Y(e)) v->jump_force = S64_STICK_Y(e);
}
// ref: ftCommonHammerFallProcInterrupt: none
void ssb64_hammer_fall_interrupt(World *w, Entity *e) { (void)w; (void)e; }
// ref: ftCommonHammerFallProcMap
static void hammer_fall_map(World *w, Entity *e)
{
    if (!(ssb64_env_air(w, e, 0) & SM_ENV_LANDED)) return;   // mpCommonCheckFighterLanding
    if (S64_VEL_AIR(e).y > HAMMER_SKIPLANDING_VEL_Y_MAX) ssb64_hammer_wait_set(w, e);
    else {   // ftCommonHammerLandingSetStatus
        ssb64s_set_ground(e);
        hammer_set(w, e, ST_HAMMERLANDING);
        S64_VARS(e, HammerVars)->landing_anim_frame = 0.0F;
    }
}
// ref: ftCommonHammerLandingProcUpdate (its first frame already returns to HammerWait: landing_anim_frame <= 4)
static void hammer_landing_update(World *w, Entity *e)
{
    HammerVars *v = S64_VARS(e, HammerVars);
    v->landing_anim_frame += 1.0F;
    if (v->landing_anim_frame <= 4.0F) ssb64_hammer_wait_set(w, e);
}
static const StateDef kHammer[6] = {
    { "HammerWait", ST_HAMMERWAIT, -1, NULL, ssb64_hammer_interrupt, ssb64s_phys_ground_friction, hammer_map },
    { "HammerWalk", ST_HAMMERWALK, -1, NULL, hammer_walk_interrupt, ssb64s_walk_physics, hammer_map },
    { "HammerTurn", ST_HAMMERTURN, -1, hammer_turn_update, hammer_turn_interrupt, ssb64s_phys_ground_friction, hammer_map },
    { "HammerKneeBend", ST_HAMMERKNEEBEND, -1, hammer_kneebend_update, hammer_kneebend_interrupt, ssb64s_phys_ground_friction, hammer_map },
    { "HammerFall", ST_HAMMERFALL, -1, NULL, ssb64_hammer_fall_interrupt, ssb64s_phys_air_drift_fastfall, hammer_fall_map },
    { "HammerLanding", ST_HAMMERLANDING, -1, hammer_landing_update, NULL, ssb64s_phys_ground_friction, hammer_map },
};

const StateDef *ssb64_item_state(s32 status)
{
    if (status >= ST_HAMMERWAIT && status <= ST_HAMMERLANDING) return &kHammer[status - ST_HAMMERWAIT];
    switch (status) {
    case ST_LIGHTGET: return &kLightGet;
    case ST_HEAVYGET: return &kHeavyGet;
    case ST_LIFTWAIT: return &kLiftWait;
    case ST_LIFTTURN: return &kLiftTurn;
    default: break;
    }
    s32 k = status - ST_LIGHTTHROWDROP;
    return (k >= 0 && k < 22) ? &kThrowStates[k] : NULL;
}

// --- special LW: the Bomb (ref: ftlinkspeciallw.c) ---------------------------------------------------------

// ref: ftLinkSpecialLwMakeBomb: the script's flag 0 pulls it out
static void lw_make_bomb(World *w, Entity *e)
{
    if (FLAG(e, 0) == 0) return;
    FLAG(e, 0) = 0;
    bomb_make(w, e);
}

// ref: ftLinkSpecialLwProcUpdate / ftLinkSpecialAirLwProcUpdate
static void link_lw_update(World *w, Entity *e)
{
    lw_make_bomb(w, e);
    ssb64s_anim_end_wait(w, e);
}
static void link_lw_air_update(World *w, Entity *e)
{
    lw_make_bomb(w, e);
    ssb64s_anim_end_fall(w, e);
}
static void link_lw_physics(World *w, Entity *e) { ssb64s_phys_ground_friction(w, e); }
static void link_lw_air_physics(World *w, Entity *e) { ssb64s_phys_air_friction(w, e); }

// ref: ftLinkSpecialLwProcMap / ftLinkSpecialAirLwProcMap
static void link_lw_map(World *w, Entity *e)
{
    if (ssb64_env_ground(w, e, SM_EDGE_RUN_OFF)) return;   // mpCommonCheckFighterOnFloor
    ssb64s_set_air(e);
    ssb64_set_status(w, e, LINK_SPECIALAIRLW, S64_ANIM_FRAME(e), 1.0F, SSB64_PRESERVE_NONE);
}
static void link_lw_air_map(World *w, Entity *e)
{
    if (!(ssb64_env_air(w, e, 0) & SM_ENV_LANDED)) return;   // mpCommonCheckFighterLanding
    ssb64s_set_ground(e);
    ssb64_set_status(w, e, LINK_SPECIALLW, S64_ANIM_FRAME(e), 1.0F, SSB64_PRESERVE_NONE);
}

// ref: ftLinkSpecialLwCheckGotoItemThrow: with a bomb in hand, the special throws it (smash-strong)
static bool lw_goto_item_throw(World *w, Entity *e, bool is_ground)
{
    if (!bomb_held_by(w, e)) return false;
    ssb64_item_throw_set(w, e, is_ground ? ST_LIGHTTHROWF4 : ST_LIGHTTHROWAIRF4);
    return true;
}
// ref: ftLinkSpecialLwSetStatus / ftLinkSpecialAirLwSetStatus
static void link_lw_set(World *w, Entity *e)
{
    if (lw_goto_item_throw(w, e, true)) return;
    FLAG(e, 0) = 0;
    ssb64_set_status(w, e, LINK_SPECIALLW, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    ssb64_play_anim_events(w, e);
}
static void link_lw_air_set(World *w, Entity *e)
{
    if (lw_goto_item_throw(w, e, false)) return;
    FLAG(e, 0) = 0;
    ssb64_set_status(w, e, LINK_SPECIALAIRLW, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    ssb64_play_anim_events(w, e);
}

// --- the table (ref: ftlinkstatus.h dFTLinkSpecialStatusDescs) ---------------------------------------------
#define S(id, name, upd, phys, map) [id - SSB64_ST_SPECIALSTART] = { name, id, -1, upd, NULL, phys, map }
static const StateDef kLinkStates[] = {
    S(LINK_SPECIALHI, "SpecialHi", hi_update, hi_physics, hi_map),
    S(LINK_SPECIALHIEND, "SpecialHiEnd", hi_end_update, ssb64s_phys_ground_friction, hi_end_map),
    S(LINK_SPECIALAIRHI, "SpecialAirHi", hi_air_update, hi_air_physics, hi_air_map),
    S(LINK_SPECIALN, "SpecialN", n_update, ssb64s_phys_ground_friction, n_map),
    S(LINK_SPECIALNGET, "SpecialNGet", end_wait, ssb64s_phys_ground_friction, get_map),
    S(LINK_SPECIALNEMPTY, "SpecialNEmpty", end_wait, ssb64s_phys_ground_friction, n_empty_map),
    S(LINK_SPECIALAIRN, "SpecialAirN", n_air_update, ssb64s_phys_air_friction, n_air_map),
    S(LINK_SPECIALAIRNRETURN, "SpecialAirNReturn", end_fall, ssb64s_phys_air_friction, air_return_map),
    S(LINK_SPECIALAIRNEMPTY, "SpecialAirNEmpty", end_fall, ssb64s_phys_air_friction, n_air_empty_map),
    S(LINK_SPECIALLW, "SpecialLw", link_lw_update, link_lw_physics, link_lw_map),
    S(LINK_SPECIALAIRLW, "SpecialAirLw", link_lw_air_update, link_lw_air_physics, link_lw_air_map),
};

const StateDef *ssb64_link_state(s32 status)
{
    s32 k = status - SSB64_ST_SPECIALSTART;
    if (k < 0 || k >= SM_ARRAY_COUNT(kLinkStates) || !kLinkStates[k].name) return NULL;
    return &kLinkStates[k];
}

// Kirby's Link copy (ref: ftkirbycopylinkspecialn.c): the same statuses on ids 287..292
static const StateDef kCopyLinkStates[6] = {
    { "CopyLinkSpecialN", LINK_SPECIALN + COPYLINK_OFF, -1, n_update, NULL, ssb64s_phys_ground_friction, n_map },
    { "CopyLinkSpecialNGet", LINK_SPECIALNGET + COPYLINK_OFF, -1, end_wait, NULL, ssb64s_phys_ground_friction, get_map },
    { "CopyLinkSpecialNEmpty", LINK_SPECIALNEMPTY + COPYLINK_OFF, -1, end_wait, NULL, ssb64s_phys_ground_friction, n_empty_map },
    { "CopyLinkSpecialAirN", LINK_SPECIALAIRN + COPYLINK_OFF, -1, n_air_update, NULL, ssb64s_phys_air_friction, n_air_map },
    { "CopyLinkSpecialAirNReturn", LINK_SPECIALAIRNRETURN + COPYLINK_OFF, -1, end_fall, NULL, ssb64s_phys_air_friction, air_return_map },
    { "CopyLinkSpecialAirNEmpty", LINK_SPECIALAIRNEMPTY + COPYLINK_OFF, -1, end_fall, NULL, ssb64s_phys_air_friction, n_air_empty_map },
};
const StateDef *ssb64_kirby_copylink_state(s32 status)
{
    s32 k = status - (LINK_SPECIALN + COPYLINK_OFF);
    return (k >= 0 && k < 6) ? &kCopyLinkStates[k] : NULL;
}
void ssb64_kirby_copylink_set(World *w, Entity *e, bool air)
{
    if (air) n_air_set_off(w, e, COPYLINK_OFF);
    else n_set_off(w, e, COPYLINK_OFF);
}

// The common special gates' per-fighter entries (ref: dFTCommonSpecial*StatusList[nFTKindLink]).
bool ssb64_link_special(World *w, Entity *e, s32 which, bool enter)
{
    switch (which) {
    case SSB64_SPECIAL_N: if (enter) n_set_off(w, e, 0); return true;
    case SSB64_SPECIAL_AIR_N: if (enter) n_air_set_off(w, e, 0); return true;
    case SSB64_SPECIAL_HI: if (enter) hi_set(w, e); return true;
    case SSB64_SPECIAL_AIR_HI: if (enter) hi_air_set(w, e); return true;
    case SSB64_SPECIAL_LW: if (enter) link_lw_set(w, e); return true;
    case SSB64_SPECIAL_AIR_LW: if (enter) link_lw_air_set(w, e); return true;
    default: return false;
    }
}
