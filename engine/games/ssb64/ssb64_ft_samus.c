// ssb64_ft_samus.c — Samus's own statuses and weapons: the Charge Shot (special N: start, the charging
// loop, the shot, ground and air; the shot held in her cannon while it charges, then fired), the Screw Attack
// (special HI) and the Bomb (special LW: dropped, bouncing and rolling, then exploding as a second phase of the
// same weapon). The Charge Shot's charge is kept between uses in the fighter's passive vars
// (SSB64PassiveVars.samus), the stored charge of ssb64_states.h, as is the count of air shots since she landed
// (each one's recoil lifts her less).
// ref: src/ft/ftchar/ftsamus/ftsamusspecialn.c, ftsamusspecialhi.c, ftsamusspeciallw.c, ftsamus.h,
//      ftsamusstatus.h; src/wp/wpsamus/wpsamuschargeshot.c, wpsamusbomb.c
#include "ssb64_effect.h"
#include "ssb64_env.h"
#include "ssb64_math.h"
#include "ssb64_states.h"
#include "ssb64_weapon.h"

enum { SAMUS_SPECIALNSTART = 222, SAMUS_SPECIALNLOOP, SAMUS_SPECIALNEND, SAMUS_SPECIALAIRNSTART, SAMUS_SPECIALAIRNEND,
       SAMUS_SPECIALHI, SAMUS_SPECIALAIRHI, SAMUS_SPECIALLW, SAMUS_SPECIALAIRLW };
// ref: ftsamus.h FTSAMUS_CHARGE_*
#define CHARGE_JOINT 16
#define CHARGE_MAX 7
#define CHARGE_INT 20           // frames a level takes
#define CHARGE_OFF_X 180.0F
#define CHARGE_RECOIL_BASE 10.0F
#define CHARGE_RECOIL_MUL 2.0F
#define CHARGE_RECOIL_ADD 20.0F

// ref: ftsamus.h FTSAMUS_SCREWATTACK_*, FTSAMUS_BOMB_*
#define SCREWATTACK_PASS_STICK_RANGE_MIN (-44)
#define SCREWATTACK_DRIFT_MUL 0.5F
#define SCREWATTACK_DRIFT_CLAMP 20.0F
#define SCREWATTACK_VEL_X_BASE 10.0F
#define SCREWATTACK_VEL_Y_BASE 62.0F
#define SCREWATTACK_FALLSPECIAL_DRIFT 0.66F
#define SCREWATTACK_LANDING_LAG 0.4F
#define BOMB_OFF_Y 60.0F
#define BOMB_VEL_Y_BASE 40.0F
#define BOMB_VEL_Y_SUB 10.0F
#define BOMB_DRIFT 0.66F
#define AIRDRIFT_CLAMP_RANGE_MIN 8   // FTPHYSICS_AIRDRIFT_CLAMP_RANGE_MIN

#define LR(e) S64_LR(e)
#define FLAG(e, i) S64_FLAG(e, i)
#define PV(e) (&S64_PASSIVE(e)->samus)

// Kirby's copied Charge Shot is this code on his own statuses (nFTKirbyStatusCopySamusSpecialN*: the same five in the same
// order, KIRBY_OFF on), his own stored charge and recoil count (FTKirbyPassiveVars.copysamus_*) and the shot held at joint 0
// (0, 200, 210), with the same weapon on Samus's attributes: ftkirbycopysamusspecialn.c is ftsamusspecialn.c with those
// names. The N statuses take their ids through ST().
#define KIRBY_OFF 15
static bool K(const World *w, const Entity *e) { return ssb64_char(w, e)->base.kind == 8; }   // nFTKindKirby
#define ST(w, e, id) ((id) + (K(w, e) ? KIRBY_OFF : 0))
#define CHARGE_LEVEL(w, e) (*(K(w, e) ? &S64_PASSIVE(e)->kirby.copysamus_charge_level : &PV(e)->charge_level))
#define CHARGE_RECOIL(w, e) (*(K(w, e) ? &S64_PASSIVE(e)->kirby.copysamus_charge_recoil : &PV(e)->charge_recoil))
#define COPY_CHARGE_JOINT 0
#define COPY_CHARGE_OFF_Y 200.0F
#define COPY_CHARGE_OFF_Z 210.0F

// ref: ftsamus.h ftSamusSpecialNStatusVars (charge_gobj as the weapon's entity index, -1)
typedef struct SamusNVars { s32 charge_int; EntityHandle charge; s32 is_release; } SamusNVars;
#define NV(e) S64_VARS(e, SamusNVars)

// --- the Charge Shot weapon (ref: wpsamuschargeshot.c) ------------------------------------------------

// ref: dWPSamusChargeShotWeaponAttributes (code data): per level the speed, damage, hitbox and map size,
// priority (the sprite size and sounds are presentation)
typedef struct ChargeLevel { f32 vel_x; s32 damage, attack_size, coll_size, priority; } ChargeLevel;
static const ChargeLevel kChargeLevels[CHARGE_MAX + 1] = {
    { 60.0F, 3, 100, 10, 1 }, { 62.0F, 6, 120, 10, 1 }, { 64.0F, 9, 140, 10, 1 }, { 66.0F, 12, 160, 10, 1 },
    { 68.0F, 15, 180, 10, 1 }, { 70.0F, 18, 200, 10, 1 }, { 72.0F, 21, 240, 10, 1 }, { 74.0F, 26, 260, 10, 2 },
};
// weapon_vars.charge_shot (ref: wptypes.h WPChargeShotWeaponVars; owner_gobj: whether it's still held)
typedef struct ChargeShotVars { s32 is_release, charge_size, is_full_charge, is_held; } ChargeShotVars;
static ChargeShotVars *CV(Entity *wp) { return (ChargeShotVars *)ssb64_weapon(wp)->vars; }

// ref: wpSamusChargeShotLaunch: the level's speed, damage and sizes when it is fired
static void chargeshot_launch(Entity *wp)
{
    SSB64Weapon *x = ssb64_weapon(wp);
    const ChargeLevel *l = &kChargeLevels[CV(wp)->charge_size];
    wp->kin.ch[KIN_SELF].x = l->vel_x * (f32)wp->posture.facing;
    x->damage = l->damage;
    x->size = (f32)l->attack_size * 0.5F;
    f32 c = (f32)l->coll_size * 0.5F;
    wp->coll.diamond.left = -c;
    wp->coll.diamond.right = c;
    wp->coll.diamond.top = c;
    wp->coll.diamond.bottom = -c;
    wp->coll.diamond_prev = wp->coll.diamond;
    x->priority = l->priority;
    CV(wp)->is_held = 0;
}

// ref: wpSamusChargeShotProcUpdate: a held shot fires when Samus lets it go (is_full_charge)
static bool chargeshot_update(World *w, Entity *wp)
{
    (void)w;
    ChargeShotVars *v = CV(wp);
    if (!v->is_release && v->is_full_charge) {
        v->is_release = 1;
        chargeshot_launch(wp);
        ssb64_weapon(wp)->attack_state = 1;   // nGMAttackStateNew
        ssb64_weapon_update_hit_positions(wp);
    }
    // (the sprite's size and spin are presentation)
    return false;
}

// ref: wpSamusChargeShotProcMap: only a fired shot meets the stage (wpMapTestAllCheckCollEnd)
static bool chargeshot_map(World *w, Entity *wp)
{
    if (!CV(wp)->is_release) return false;
    u32 ev = env_air(w, wp, SM_AIR_PROJECT);
    bool end = (ev & (SM_ENV_LANDED | SM_ENV_HIT_WALL | SM_ENV_HIT_CEIL)) ||
               (wp->coll.mask_curr & (SM_COLL_FLOOR | SM_COLL_CEIL | SM_COLL_LWALL | SM_COLL_RWALL));
    return end;   // (efManagerDustExpandSmallMakeEffect: presentation)
}

// ref: wpSamusChargeShotProcHit (also proc_shield, proc_setoff, proc_absorb)
static bool chargeshot_hit(World *w, Entity *wp) { (void)w, (void)wp; return true; }

// ref: wpSamusChargeShotProcHop: off a shield by twice the contact angle
static bool chargeshot_hop(World *w, Entity *wp)
{
    (void)w;
    SSB64Weapon *x = ssb64_weapon(wp);
    wp->kin.ch[KIN_SELF] = ssb64_rotate_about(wp->kin.ch[KIN_SELF], x->shield_collide_dir, x->shield_collide_angle * 2);
    ssb64_weapon_vel_set_lr(wp);
    return false;
}

// ref: wpSamusChargeShotProcReflector
static bool chargeshot_reflector(World *w, Entity *wp)
{
    ssb64_weapon_reflector_set_lr(w, wp);
    ssb64_weapon_vel_set_lr(wp);
    return false;
}

const SSB64WeaponDesc kSSB64WeaponChargeShot = {
    .kind = SSB64_WP_CHARGESHOT, .name = "charge_shot",
    .proc_update = chargeshot_update, .proc_map = chargeshot_map, .proc_hit = chargeshot_hit, .proc_shield = chargeshot_hit,
    .proc_hop = chargeshot_hop, .proc_setoff = chargeshot_hit, .proc_reflector = chargeshot_reflector,
    .proc_absorb = chargeshot_hit, .pierce = false, .stage_end = true,
};

// ref: wpSamusChargeShotMakeWeapon: a fired shot is made with WEAPON_FLAG_COLLPROJECT; a held one has
// no hitbox until it is fired
static Entity *chargeshot_make(World *w, Entity *e, Vec3 pos, s32 level, bool is_release)
{
    Entity *wp = ssb64_weapon_make_attr(w, e, SSB64_WP_CHARGESHOT, pos, is_release,
                                        K(w, e) ? ssb64_char(w, e)->kirby_attr[SSB64_KATTR_SAMUS_CHARGESHOT] : 0);
    if (!wp) return NULL;
    ChargeShotVars *v = CV(wp);
    v->is_release = is_release;
    v->charge_size = level;
    v->is_full_charge = 0;
    if (is_release) chargeshot_launch(wp);
    else {
        ssb64_weapon(wp)->attack_state = 0;   // nGMAttackStateOff
        v->is_held = 1;
    }
    return wp;
}

// --- special N (ref: ftsamusspecialn.c) -----------------------------------------------------------------

// charge_gobj: the held shot by its handle (it no longer resolves once the shot is gone: proc_dead)
static Entity *held_shot(World *w, Entity *e)
{
    if (NV(e)->charge == SM_NO_ENTITY) return NULL;
    Entity *wp = world_entity(w, NV(e)->charge);
    if (!wp || wp->kind != SM_KIND_ARTICLE || wp->art.kind != SSB64_WP_CHARGESHOT || !CV(wp)->is_held) return NULL;
    return wp;
}

// ref: ftSamusSpecialNDestroyChargeShot
static void destroy_shot(World *w, Entity *e)
{
    Entity *wp = held_shot(w, e);
    if (wp) ssb64_weapon_destroy(w, wp);
    NV(e)->charge = SM_NO_ENTITY;
}

// ref: ftSamusSpecialNProcDamage: a hit while charging loses the charge and the shot
void ssb64_samus_n_proc_damage(World *w, Entity *e)
{
    CHARGE_LEVEL(w, e) = 0;
    destroy_shot(w, e);
}

// ref: ftSamusSpecialNGetChargeShotPosition: 180 units along the cannon's joint
static Vec3 shot_pos(World *w, Entity *e)
{
    const SSB64Char *c = ssb64_char(w, e);
    SSB64Ext *x = ssb64_ext(e);
    if (K(w, e))   // ftKirbyCopySamusSpecialNGetChargeShotPosition
        return ssb64_skel_point(&c->skel, &x->tree, e->pose.bone, e->posture.pos, e->posture.rot, COPY_CHARGE_JOINT,
                                v3(0.0F, COPY_CHARGE_OFF_Y, COPY_CHARGE_OFF_Z));
    return ssb64_skel_point(&c->skel, &x->tree, e->pose.bone, e->posture.pos, e->posture.rot, CHARGE_JOINT,
                            v3(CHARGE_OFF_X, 0.0F, 0.0F));
}

static void loop_set(World *w, Entity *e);
static void end_set(World *w, Entity *e);
static void air_end_set(World *w, Entity *e);

// ref: ftSamusSpecialNStartProcUpdate
static void start_update(World *w, Entity *e)
{
    if (S64_ANIM_FRAME(e) > 0.0F) return;
    if (e->situation == SM_AIR) air_end_set(w, e);
    else if (NV(e)->is_release) end_set(w, e);
    else loop_set(w, e);
}

// ref: ftSamusSpecialNStartProcInterrupt
static void start_interrupt(World *w, Entity *e)
{
    (void)w;
    if (e->input.tap & (SM_BTN_B | SM_BTN_A)) NV(e)->is_release = 1;
}

// ref: ftSamusSpecialNStartSwitchStatusAir: an air start always fires
static void start_map(World *w, Entity *e)
{
    if (ssb64s_map_on_edge(w, e)) return;
    ssb64s_set_air(e);
    ssb64_set_status(w, e, ST(w, e, SAMUS_SPECIALAIRNSTART), S64_ANIM_FRAME(e), S64_ANIM_SPEED(e), SSB64_PRESERVE_COLANIM);
    ssb64s_clamp_air_x_max(w, e);
    ssb64_ext(e)->proc_damage = SSB64_PROC_DAMAGE_SAMUS_N;
    NV(e)->is_release = 1;
}

// ref: ftSamusSpecialAirNStartSwitchStatusGround
static void air_start_map(World *w, Entity *e)
{
    if (!(ssb64_env_air(w, e, 0) & SM_ENV_LANDED)) return;
    ssb64s_set_ground(e);
    ssb64_set_status(w, e, ST(w, e, SAMUS_SPECIALNSTART), S64_ANIM_FRAME(e), S64_ANIM_SPEED(e), SSB64_PRESERVE_COLANIM);
    ssb64_ext(e)->proc_damage = SSB64_PROC_DAMAGE_SAMUS_N;
}

// ref: ftSamusSpecialNLoopProcUpdate: a level every 20 frames; at the seventh the shot is put away and
// Samus stands, fully charged
static void loop_update(World *w, Entity *e)
{
    SamusNVars *v = NV(e);
    if (--v->charge_int != 0) return;
    v->charge_int = CHARGE_INT;
    if (CHARGE_LEVEL(w, e) > CHARGE_MAX - 1) return;
    CHARGE_LEVEL(w, e)++;
    if (CHARGE_LEVEL(w, e) == CHARGE_MAX) {
        ssb64_fx_colanim(w, e, SSB64_COLANIM_SPECIALN_CHARGE, 0);
        destroy_shot(w, e);
        ssb64s_wait_set(w, e);
    } else {
        Entity *wp = held_shot(w, e);
        if (wp) CV(wp)->charge_size = CHARGE_LEVEL(w, e);
    }
}

// ref: ftSamusSpecialNLoopProcInterrupt: B or A fires; a roll or the shield stores the charge
static void loop_interrupt(World *w, Entity *e)
{
    if (e->input.tap & (SM_BTN_B | SM_BTN_A)) {
        end_set(w, e);
        return;
    }
    s32 st = ssb64_escape_status(e);
    if (st != -1) {
        destroy_shot(w, e);
        // the game passes no item-throw buffer here (undefined); with no items it is never read
        ssb64_escape_set(w, e, st, 0);
    } else if (e->input.tap & SM_BTN_Z) {
        destroy_shot(w, e);
        ssb64s_wait_set(w, e);
    }
}

// ref: ftSamusSpecialNLoopProcMap: the held shot follows the cannon
static void loop_map(World *w, Entity *e)
{
    Entity *wp = held_shot(w, e);
    if (wp) wp->posture.pos = shot_pos(w, e);   // ftSamusSpecialNSetChargeShotPosition
    if (!ssb64s_map_on_edge(w, e)) air_end_set(w, e);
}

// ref: ftSamusSpecialNLoopSetStatus: the held shot appears at the stored level
static void loop_set(World *w, Entity *e)
{
    ssb64_set_status(w, e, ST(w, e, SAMUS_SPECIALNLOOP), 0.0F, 1.0F, SSB64_PRESERVE_COLANIM);
    ssb64_ext(e)->proc_damage = SSB64_PROC_DAMAGE_SAMUS_N;
    NV(e)->charge_int = CHARGE_INT;
    Entity *wp = chargeshot_make(w, e, shot_pos(w, e), CHARGE_LEVEL(w, e), false);
    NV(e)->charge = wp ? entity_handle(w, wp) : SM_NO_ENTITY;
}

// ref: ftSamusSpecialNEndProcUpdate: at the script's flag 0 the held shot is fired (or a new one made), and
// the recoil pushes Samus back (in the air it also lifts her, less with each air shot since she landed)
static void end_update(World *w, Entity *e)
{
    if (S64_FLAG(e, 0) != 0) {
        S64_FLAG(e, 0) = 0;
        Vec3 pos = shot_pos(w, e);
        Entity *wp = held_shot(w, e);
        s32 level = CHARGE_LEVEL(w, e);
        if (wp) {
            wp->posture.pos = pos;
            CV(wp)->is_full_charge = 1;
            CV(wp)->charge_size = level;
            ssb64_weapon_coll_project(w, wp, e);   // mpCommonRunWeaponCollisionDefault
            CV(wp)->is_held = 0;
            NV(e)->charge = SM_NO_ENTITY;
        } else chargeshot_make(w, e, pos, level, true);
        f32 r = (f32)(level + 1);
        if (e->situation == SM_AIR) {
            S64_VEL_AIR(e).x = ((CHARGE_RECOIL_MUL * r) + CHARGE_RECOIL_BASE) * (f32)-LR(e);
            f32 ry = r + CHARGE_RECOIL_ADD + ((f32)CHARGE_RECOIL(w, e) * -CHARGE_RECOIL_BASE);
            if (S64_VEL_AIR(e).y < ry) S64_VEL_AIR(e).y = ry;
            CHARGE_RECOIL(w, e)++;
        } else {
            S64_VEL_GROUND(e).x = -((CHARGE_RECOIL_MUL * r) + CHARGE_RECOIL_BASE);
        }
        CHARGE_LEVEL(w, e) = 0;
        ssb64_ext(e)->proc_damage = SSB64_PROC_NONE;
    }
    if (S64_ANIM_FRAME(e) <= 0.0F) ssb64s_wait_or_fall(w, e);
}

// ref: ftSamusSpecialNEndSwitchStatusAir / ftSamusSpecialAirNEndSwitchStatusGround
static void end_map(World *w, Entity *e)
{
    if (ssb64s_map_on_edge(w, e)) return;
    ssb64s_set_air(e);
    ssb64_set_status(w, e, ST(w, e, SAMUS_SPECIALAIRNEND), S64_ANIM_FRAME(e), 1.0F, SSB64_PRESERVE_COLANIM);
    ssb64s_clamp_air_x_max(w, e);
    ssb64_ext(e)->proc_damage = SSB64_PROC_DAMAGE_SAMUS_N;
}
static void air_end_map(World *w, Entity *e)
{
    if (!(ssb64_env_air(w, e, 0) & SM_ENV_LANDED)) return;
    ssb64s_set_ground(e);
    ssb64_set_status(w, e, ST(w, e, SAMUS_SPECIALNEND), S64_ANIM_FRAME(e), 1.0F, SSB64_PRESERVE_COLANIM);
    ssb64_ext(e)->proc_damage = SSB64_PROC_DAMAGE_SAMUS_N;
}

// ref: ftSamusSpecialNEndSetStatus / ftSamusSpecialAirNEndSetStatus
static void end_set(World *w, Entity *e)
{
    ssb64_set_status(w, e, ST(w, e, SAMUS_SPECIALNEND), 0.0F, 1.0F, SSB64_PRESERVE_COLANIM);
    ssb64_ext(e)->proc_damage = SSB64_PROC_DAMAGE_SAMUS_N;
}
static void air_end_set(World *w, Entity *e)
{
    if (e->situation == SM_GROUND) {
        ssb64s_set_air(e);
        ssb64s_clamp_air_x_max(w, e);
    }
    ssb64_set_status(w, e, ST(w, e, SAMUS_SPECIALAIRNEND), 0.0F, 1.0F, SSB64_PRESERVE_COLANIM);
    ssb64_ext(e)->proc_damage = SSB64_PROC_DAMAGE_SAMUS_N;
}

// ref: ftSamusSpecialNStartGetAnimSpeed: the more charge stored, the quicker the start
static f32 start_anim_speed(World *w, Entity *e)
{
    f32 r = (f32)CHARGE_LEVEL(w, e) / (f32)CHARGE_MAX;
    return (-0.16000003F * r) + 1.0F;
}

// ref: ftSamusSpecialNStartInitStatusVars
static void start_init(Entity *e)
{
    ssb64_ext(e)->proc_damage = SSB64_PROC_DAMAGE_SAMUS_N;
    NV(e)->charge = SM_NO_ENTITY;
    S64_FLAG(e, 0) = 0;
}

// ref: ftSamusSpecialNStartSetStatus: a full stored charge fires at once
static void start_set(World *w, Entity *e)
{
    ssb64_set_status(w, e, ST(w, e, SAMUS_SPECIALNSTART), 0.0F, start_anim_speed(w, e), SSB64_PRESERVE_NONE);
    ssb64_play_anim_events(w, e);
    start_init(e);
    NV(e)->is_release = (CHARGE_LEVEL(w, e) == CHARGE_MAX);
}

// ref: ftSamusSpecialAirNStartSetStatus: in the air it always fires
static void air_start_set(World *w, Entity *e)
{
    ssb64_set_status(w, e, ST(w, e, SAMUS_SPECIALAIRNSTART), 0.0F, start_anim_speed(w, e), SSB64_PRESERVE_NONE);
    ssb64_play_anim_events(w, e);
    start_init(e);
    NV(e)->is_release = 1;
}

// --- the Bomb weapon (ref: wpsamusbomb.c) ----------------------------------------------------------------

// ref: wpvars.h WPSAMUSBOMB_*
#define BOMB_EXPLODE_LIFETIME 6
#define BOMB_EXPLODE_SIZE 180.0F
#define BOMB_WAIT_LIFETIME 100
#define BOMB_WAIT_VEL_Y 10.0F
#define BOMB_WAIT_ROTATE_SPEED_AIR F_CLC_DTOR32(20.0F)
#define BOMB_WAIT_ROTATE_SPEED_GROUND F_CLC_DTOR32(10.0F)
#define BOMB_WAIT_COLLIDE_MOD_VEL 0.9F
#define BOMB_WAIT_GRAVITY 1.0F
#define BOMB_WAIT_TVEL 50.0F
#define BOMB_FLOOR_BOUNCE 0.6F          // the floor bounce's speed factor (wpSamusBombProcMap)
#define BOMB_ROLL_SPEED_MIN 8.0F        // a bounce slower than this puts it on the floor
// ref: wptypes.h wpSamusWeaponVarsBomb (+ WPStruct.lifetime); the blink timer is presentation (the bomb's texture)
typedef struct BombVars { s32 lifetime, blink_timer; } BombVars;
static BombVars *BV(Entity *wp) { return (BombVars *)ssb64_weapon(wp)->vars; }
_Static_assert(sizeof(BombVars) <= sizeof(((SSB64Weapon *)0)->vars), "weapon vars");

static void bomb_fx(World *w, Entity *wp)
{
    if (ssb64_fx_live(w)) ssb64_fx_at(w, wp, SSB64_EFX_SPARKLE_WHITE_MULTI_EXPLODE, wp->posture.pos, 0, 0.0F, 0);
}

// ref: wpSamusBombExplodeProcUpdate (the explosion lasts six frames)
static bool bomb_explode_update(World *w, Entity *wp)
{
    (void)w;
    return --BV(wp)->lifetime == 0;
}

// ref: wpSamusBombExplodeInitVars: the same weapon, now an explosion of 180 that stands still, hops off no shield
// and answers to nothing but an absorber
static void bomb_explode(World *w, Entity *wp)
{
    (void)w;
    SSB64Weapon *x = ssb64_weapon(wp);
    BV(wp)->lifetime = BOMB_EXPLODE_LIFETIME;
    x->can_hop = 0;                       // (and can_rehit_item: no items yet)
    wp->art.flags &= ~SM_ARTF_SHIELD_BOUNCE;
    wp->kin.ch[KIN_SELF] = v3(0.0F, 0.0F, 0.0F);
    x->size = BOMB_EXPLODE_SIZE;
    x->phase = 1;                         // proc_update = the explosion's; map, hit, shield, hop, setoff, reflector off
}

// ref: wpSamusBombProcUpdate: the countdown, then a fall (or a roll along the floor) and the spin
static bool bomb_update(World *w, Entity *wp)
{
    SSB64Weapon *x = ssb64_weapon(wp);
    BombVars *v = BV(wp);
    if (--v->lifetime == 0) {   // wpMainDecLifeCheckExpire
        bomb_fx(w, wp);
        bomb_explode(w, wp);
        return false;
    }
    if (wp->situation == SM_AIR) {
        Vec3 *vel = &wp->kin.ch[KIN_SELF];
        vel->y -= BOMB_WAIT_GRAVITY;   // wpMainApplyGravityClampTVel
        f32 mag = ssb64_sqrtf((vel->x * vel->x) + (vel->y * vel->y));
        if (mag > BOMB_WAIT_TVEL) {
            vel->x = (vel->x / mag) * BOMB_WAIT_TVEL;
            vel->y = (vel->y / mag) * BOMB_WAIT_TVEL;
        }
        x->rotate.z -= (BOMB_WAIT_ROTATE_SPEED_AIR * (f32)wp->posture.facing);
    } else {
        // wpMainVelGroundTransferAir
        wp->kin.ch[KIN_SELF].x = (f32)wp->posture.facing * wp->coll.floor_normal.y * x->vel_ground;
        wp->kin.ch[KIN_SELF].y = (f32)wp->posture.facing * -wp->coll.floor_normal.x * x->vel_ground;
        x->rotate.z -= (BOMB_WAIT_ROTATE_SPEED_GROUND * (f32)wp->posture.facing);
    }
    v->blink_timer--;   // (the blinking of the bomb's texture is presentation)
    if (v->blink_timer == 0) v->blink_timer = (v->lifetime > 60) ? 8 : (v->lifetime > 30) ? 5 : 3;
    return false;
}

// ref: lbCommonSim2D / lbCommonReflect2D
static f32 bomb_sim2d(Vec3 a, Vec3 b)
{
    f32 ma = ssb64_sqrtf((a.x * a.x) + (a.y * a.y)), mb = ssb64_sqrtf((b.x * b.x) + (b.y * b.y));
    return ((a.x * b.x) + (a.y * b.y)) / (mb + ma);
}
static void bomb_reflect2d(Vec3 *a, Vec3 b)
{
    f32 d = ((b.x * a->x) + (b.y * a->y)) * -2.0F;
    a->x = a->x + (b.x * d);
    a->y = a->y + (b.y * d);
}

// ref: wpSamusBombProcMap: in the air, the walls and ceiling turn it (0.9 of the speed), the floor bounces it
// (0.6, and under 8 it lands and rolls); on the ground, it rolls on until the floor ends
static bool bomb_map(World *w, Entity *wp)
{
    SSB64Weapon *x = ssb64_weapon(wp);
    Vec3 *vel = &wp->kin.ch[KIN_SELF];
    if (wp->situation == SM_AIR) {
        u32 ev = env_air(w, wp, 0);   // wpMapTestAllCheckFloor
        bool is_collide = (ev & SM_ENV_LANDED) != 0;
        const CollState *c = &wp->coll;
        u32 hit = (c->mask_prev ^ c->mask_curr) & c->mask_curr;   // wpMapCheckAllRebound(CEIL | RWALL | LWALL)
        bool rebound = false;
        if ((hit & SM_COLL_LWALL) && bomb_sim2d(*vel, v3(c->lwall_normal.x, c->lwall_normal.y, 0.0F)) < 0.0F) {
            bomb_reflect2d(vel, v3(c->lwall_normal.x, c->lwall_normal.y, 0.0F));
            rebound = true;
        }
        if ((hit & SM_COLL_RWALL) && bomb_sim2d(*vel, v3(c->rwall_normal.x, c->rwall_normal.y, 0.0F)) < 0.0F) {
            rebound = true;
            bomb_reflect2d(vel, v3(c->rwall_normal.x, c->rwall_normal.y, 0.0F));
        }
        if ((hit & SM_COLL_CEIL) && bomb_sim2d(*vel, v3(c->ceil_normal.x, c->ceil_normal.y, 0.0F)) < 0.0F) {
            rebound = true;
            bomb_reflect2d(vel, v3(c->ceil_normal.x, c->ceil_normal.y, 0.0F));
        }
        if (rebound) {
            vel->x *= BOMB_WAIT_COLLIDE_MOD_VEL;
            vel->y *= BOMB_WAIT_COLLIDE_MOD_VEL;
            ssb64_weapon_vel_set_lr(wp);   // wpMainVelSetLR
        }
        if (is_collide) {
            bomb_reflect2d(vel, v3(c->floor_normal.x, c->floor_normal.y, 0.0F));
            vel->x *= BOMB_FLOOR_BOUNCE;
            vel->y *= BOMB_FLOOR_BOUNCE;
            ssb64_weapon_vel_set_lr(wp);
            if (ssb64_sqrtf((vel->x * vel->x) + (vel->y * vel->y)) < BOMB_ROLL_SPEED_MIN) {   // wpMapSetGround
                wp->situation = SM_GROUND;
                x->vel_ground = vel->x * (f32)wp->posture.facing;
            }
        }
    } else if (!env_ground(w, wp, SM_EDGE_RUN_OFF)) {   // wpMapTestLRWallCheckFloor
        wp->situation = SM_AIR;                            // wpMapSetAir
    }
    return false;
}

// ref: wpSamusBombProcHit (also its proc_shield and proc_setoff): the bomb goes off where it was touched
static bool bomb_hit(World *w, Entity *wp)
{
    bomb_fx(w, wp);
    bomb_explode(w, wp);
    return false;
}

// ref: wpSamusBombProcAbsorb: an absorber takes it (the explosion keeps this proc too)
static bool bomb_absorb(World *w, Entity *wp)
{
    bomb_fx(w, wp);
    return true;
}

// ref: wpSamusBombProcHop
static bool bomb_hop(World *w, Entity *wp)
{
    (void)w;
    SSB64Weapon *x = ssb64_weapon(wp);
    wp->kin.ch[KIN_SELF] = ssb64_rotate_about(wp->kin.ch[KIN_SELF], x->shield_collide_dir, x->shield_collide_angle * 2);
    ssb64_weapon_vel_set_lr(wp);
    return false;
}

// ref: wpSamusBombProcReflector: the countdown starts over; in the air it turns, on the floor it faces the reflector
static bool bomb_reflector(World *w, Entity *wp)
{
    BV(wp)->lifetime = BOMB_WAIT_LIFETIME;
    if (wp->situation == SM_AIR) {
        ssb64_weapon_reflector_set_lr(w, wp);
        ssb64_weapon_vel_set_lr(wp);
    } else {
        Entity *fp = article_owner(w, wp);
        if (fp) wp->posture.facing = fp->posture.facing;
    }
    return false;
}

const SSB64WeaponDesc kSSB64WeaponSamusBomb = {
    .kind = SSB64_WP_SAMUSBOMB, .name = "samus_bomb",
    .proc_update = bomb_update, .proc_map = bomb_map, .proc_hit = bomb_hit, .proc_shield = bomb_hit,
    .proc_hop = bomb_hop, .proc_setoff = bomb_hit, .proc_reflector = bomb_reflector, .proc_absorb = bomb_absorb,
    .pierce = false, .stage_end = false,
};
// the explosion (ref: wpSamusBombExplodeInitVars set every proc but update and absorb to NULL)
const SSB64WeaponDesc kSSB64WeaponSamusBombExplode = {
    .kind = SSB64_WP_SAMUSBOMB, .name = "samus_bomb",
    .proc_update = bomb_explode_update, .proc_absorb = bomb_absorb, .pierce = false, .stage_end = false,
};

// ref: wpSamusBombMakeWeapon (WEAPON_FLAG_COLLPROJECT | WEAPON_FLAG_PARENT_FIGHTER)
static void bomb_make(World *w, Entity *e, Vec3 pos)
{
    Entity *wp = ssb64_weapon_make(w, e, SSB64_WP_SAMUSBOMB, pos);
    if (!wp) return;
    BV(wp)->lifetime = BOMB_WAIT_LIFETIME;
    BV(wp)->blink_timer = 8;
    wp->kin.ch[KIN_SELF].y = BOMB_WAIT_VEL_Y;
}

// --- special HI: the Screw Attack (ref: ftsamusspecialhi.c) --------------------------------------------------

// ref: ftSamusSpecialHiProcUpdate (both statuses): the end is helpless (FallSpecial: drift 0.66, a falling
// fall accelerating, a landing always laggy, 0.4 of the landing animation, no interrupt)
static void hi_update(World *w, Entity *e)
{
    if (S64_ANIM_FRAME(e) <= 0.0F)
        ssb64_fallspecial_set(w, e, SCREWATTACK_FALLSPECIAL_DRIFT, true, true, SCREWATTACK_LANDING_LAG, false);
}

// ref: ftSamusSpecialHiProcPhysics: the script's flag 1 pushes her forward once; the TransN carries the rise
// (y and z) with the stick drifting her; on the floor, friction
static void hi_physics(World *w, Entity *e)
{
    if (FLAG(e, 1) != 0) {
        FLAG(e, 1) = 0;
        S64_VEL_AIR(e).x = (f32)LR(e) * SCREWATTACK_VEL_X_BASE;
    }
    if (e->situation == SM_AIR) {
        Vec3 t = ssb64s_air_vel_transn(e);   // ftPhysicsApplyAirVelTransNYZ
        S64_VEL_AIR(e).y = t.y;
        S64_VEL_AIR(e).z = t.z;
        ssb64s_air_x_stick(e, 0, SCREWATTACK_DRIFT_MUL, SCREWATTACK_DRIFT_CLAMP);
    } else {
        ssb64s_phys_ground_friction(w, e);
    }
}

// ref: ftSamusSpecialAirHiProcPhysics
static void hi_air_physics(World *w, Entity *e)
{
    ssb64s_gravity(e, ATTR(w, e, gravity), ATTR(w, e, tvel_base));
    ssb64s_air_x_stick(e, 0, SCREWATTACK_DRIFT_MUL, SCREWATTACK_DRIFT_CLAMP);
}

// ref: ftSamusSpecialHiProcMap (both statuses): rising only touches the stage; the fall lands (a platform is passed
// with the stick below -44, ftSamusSpecialHiProcPass) or catches a ledge
static void hi_map(World *w, Entity *e)
{
    if (e->situation == SM_AIR) {
        if (S64_VEL_AIR(e).y >= 0.0F) {
            ssb64_env_air(w, e, SM_AIR_PROJECT);   // mpCommonCheckFighterProject
            return;
        }
        u32 pass = (S64_STICK_Y(e) < SCREWATTACK_PASS_STICK_RANGE_MIN) ? SM_AIR_DROP_PASS : 0;
        u32 ev = ssb64_env_air(w, e, ssb64s_cliff_flag(e) | pass);   // mpCommonCheckFighterPassCliff
        if (ev & SM_ENV_CLIFF) ssb64s_cliffcatch_set(w, e);
        else if (ev & SM_ENV_LANDED) ssb64_landingfallspecial_set(w, e, false, SCREWATTACK_LANDING_LAG);
    } else ssb64s_map_fall_on_edge_break(w, e);
}

// ref: ftSamusSpecialHiSetStatus / ftSamusSpecialAirHiSetStatus
static void hi_set(World *w, Entity *e)
{
    ssb64_set_status(w, e, SAMUS_SPECIALHI, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    ssb64_play_anim_events(w, e);
    FLAG(e, 1) = 0;
}
static void hi_air_set(World *w, Entity *e)
{
    ssb64_set_status(w, e, SAMUS_SPECIALAIRHI, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    ssb64_play_anim_events(w, e);
    e->fighter.jumps_used = ATTR(w, e, jumps_max);
    S64_VEL_AIR(e).y = SCREWATTACK_VEL_Y_BASE;
    if (S64_VEL_AIR(e).x < -SCREWATTACK_DRIFT_CLAMP) S64_VEL_AIR(e).x = -SCREWATTACK_DRIFT_CLAMP;   // ftPhysicsClampAirVelX
    else if (S64_VEL_AIR(e).x > SCREWATTACK_DRIFT_CLAMP) S64_VEL_AIR(e).x = SCREWATTACK_DRIFT_CLAMP;
}

// --- special LW: the Bomb (ref: ftsamusspeciallw.c) ----------------------------------------------------------

// ref: ftSamusSpecialLwMakeBomb: the script's flag 0 drops the bomb 60 above her origin
static void lw_make_bomb(World *w, Entity *e)
{
    if (FLAG(e, 0) == 0) return;
    FLAG(e, 0) = 0;
    SSB64Ext *x = ssb64_ext(e);
    Vec3 pos = ssb64_skel_point(&ssb64_char(w, e)->skel, &x->tree, e->pose.bone, e->posture.pos, e->posture.rot,
                                SSB64_JOINT_TOPN, v3(0.0F, BOMB_OFF_Y, 0.0F));
    bomb_make(w, e, pos);
}

// ref: ftSamusSpecialLwTransferStatusAir: a script that leaves the floor (the hop) hands over to the air status
static void lw_transfer_air(World *w, Entity *e)
{
    ssb64s_set_air(e);
    ssb64_set_status(w, e, SAMUS_SPECIALAIRLW, S64_ANIM_FRAME(e), 1.0F, SSB64_PRESERVE_NONE);
    S64_VEL_AIR(e).y = BOMB_VEL_Y_BASE;
    e->fighter.jumps_used = ATTR(w, e, jumps_max);
}

// ref: ftSamusSpecialLwProcUpdate / ftSamusSpecialAirLwProcUpdate
static void lw_update(World *w, Entity *e)
{
    lw_make_bomb(w, e);
    if (e->situation == SM_AIR) lw_transfer_air(w, e);
    else ssb64s_anim_end_wait(w, e);
}
static void lw_air_update(World *w, Entity *e)
{
    lw_make_bomb(w, e);
    ssb64s_anim_end_fall(w, e);
}

// ref: ftPhysicsSetGroundVelStickRange
static void ground_stick(Entity *e, f32 vel, f32 friction)
{
    f32 v = (f32)S64_STICK_X(e) * vel * (f32)LR(e);
    f32 *g = &S64_VEL_GROUND(e).x;
    if (*g >= 0.0F) {
        if (*g < v) *g = v;
        else { *g -= friction; if (*g < v) *g = v; }
    } else {
        if (*g > v) *g = v;
        else { *g += friction; if (v < *g) *g = v; }
    }
}

// ref: ftSamusSpecialLwProcPhysics: from the script's flag 3 the stick walks her at 0.66 of her walk speed
static void lw_physics(World *w, Entity *e)
{
    if (FLAG(e, 3) != 0) {
        ground_stick(e, ATTR(w, e, walk_speed_mul) * BOMB_DRIFT, ATTR(w, e, traction));
        ssb64s_ground_transfer_air(e);
    } else {
        ssb64s_phys_ground_friction(w, e);
    }
}

// ref: ftSamusSpecialAirLwProcPhysics: gravity, and the drift at 0.66
static void lw_air_physics(World *w, Entity *e)
{
    ssb64s_gravity(e, ATTR(w, e, gravity), ATTR(w, e, tvel_base));
    f32 max = ATTR(w, e, air_speed_max_x) * BOMB_DRIFT;
    if (!ssb64s_air_x_dec(e, max)) {
        ssb64s_air_x_stick(e, AIRDRIFT_CLAMP_RANGE_MIN, ATTR(w, e, air_accel) * BOMB_DRIFT, max);
        ssb64s_air_x_friction(e, ATTR(w, e, air_friction));
    }
}

// ref: ftSamusSpecialLwProcMap -> ftSamusSpecialLwSwitchStatusAir (mpCommonProcFighterOnEdge)
static void lw_map(World *w, Entity *e)
{
    if (ssb64s_map_on_edge(w, e)) return;
    ssb64s_set_air(e);
    ssb64_set_status(w, e, SAMUS_SPECIALAIRLW, S64_ANIM_FRAME(e), 1.0F, SSB64_PRESERVE_NONE);
}
// ref: ftSamusSpecialAirLwProcMap -> ftSamusSpecialAirLwSwitchStatusGround (mpCommonProcFighterLanding)
static void lw_air_map(World *w, Entity *e)
{
    if (!(ssb64_env_air(w, e, 0) & SM_ENV_LANDED)) return;
    FLAG(e, 3) = 0;
    ssb64s_set_ground(e);
    ssb64_set_status(w, e, SAMUS_SPECIALLW, S64_ANIM_FRAME(e), 1.0F, SSB64_PRESERVE_NONE);
}

// ref: ftSamusSpecialLwSetStatus / ftSamusSpecialAirLwSetStatus (+ ftSamusSpecialLwInitStatusVars: flag 0 off)
static void lw_set(World *w, Entity *e)
{
    FLAG(e, 3) = 0;
    ssb64_set_status(w, e, SAMUS_SPECIALLW, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    ssb64_play_anim_events(w, e);
    FLAG(e, 0) = 0;
}
static void lw_air_set(World *w, Entity *e)
{
    ssb64_set_status(w, e, SAMUS_SPECIALAIRLW, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    ssb64_play_anim_events(w, e);
    FLAG(e, 0) = 0;
    S64_VEL_AIR(e).y = BOMB_VEL_Y_BASE - BOMB_VEL_Y_SUB;
    f32 max = ATTR(w, e, air_speed_max_x) * BOMB_DRIFT;
    if (S64_VEL_AIR(e).x < -max) S64_VEL_AIR(e).x = -max;   // ftPhysicsClampAirVelX
    else if (S64_VEL_AIR(e).x > max) S64_VEL_AIR(e).x = max;
    e->fighter.jumps_used = ATTR(w, e, jumps_max);
}

// --- the table (ref: ftsamusstatus.h dFTSamusSpecialStatusDescs) --------------------------------------
#define S(id, name, upd, intr, phys, map) [id - SSB64_ST_SPECIALSTART] = { name, id, -1, upd, intr, phys, map }
static const StateDef kSamusStates[] = {
    S(SAMUS_SPECIALNSTART, "SpecialNStart", start_update, start_interrupt, ssb64s_phys_ground_friction, start_map),
    S(SAMUS_SPECIALNLOOP, "SpecialNLoop", loop_update, loop_interrupt, ssb64s_phys_ground_friction, loop_map),
    S(SAMUS_SPECIALNEND, "SpecialNEnd", end_update, NULL, ssb64s_phys_ground_friction, end_map),
    S(SAMUS_SPECIALAIRNSTART, "SpecialAirNStart", start_update, NULL, ssb64s_phys_air_drift, air_start_map),
    S(SAMUS_SPECIALAIRNEND, "SpecialAirNEnd", end_update, NULL, ssb64s_phys_air_friction, air_end_map),
    S(SAMUS_SPECIALHI, "SpecialHi", hi_update, NULL, hi_physics, hi_map),
    S(SAMUS_SPECIALAIRHI, "SpecialAirHi", hi_update, NULL, hi_air_physics, hi_map),
    S(SAMUS_SPECIALLW, "SpecialLw", lw_update, NULL, lw_physics, lw_map),
    S(SAMUS_SPECIALAIRLW, "SpecialAirLw", lw_air_update, NULL, lw_air_physics, lw_air_map),
};

const StateDef *ssb64_samus_state(s32 status)
{
    s32 k = status - SSB64_ST_SPECIALSTART;
    if (k < 0 || k >= SM_ARRAY_COUNT(kSamusStates) || !kSamusStates[k].name) return NULL;
    return &kSamusStates[k];
}

// Kirby's copied Charge Shot (ssb64_ft_kirby.c): the five N statuses on his ids, the same code (see ST()).
const StateDef *ssb64_kirby_copysamus_state(s32 status)
{
    static StateDef copy[5];
    s32 k = status - KIRBY_OFF - SAMUS_SPECIALNSTART;
    if (k < 0 || k >= 5) return NULL;
    if (!copy[k].name) {
        copy[k] = kSamusStates[SAMUS_SPECIALNSTART + k - SSB64_ST_SPECIALSTART];
        copy[k].native_id = status;
    }
    return &copy[k];
}
void ssb64_kirby_copysamus_set(World *w, Entity *e, bool air)
{
    if (air) air_start_set(w, e);
    else start_set(w, e);
}

// The common special gates' per-fighter entries (ref: dFTCommonSpecial*StatusList[nFTKindSamus]).
bool ssb64_samus_special(World *w, Entity *e, s32 which, bool enter)
{
    switch (which) {
    case SSB64_SPECIAL_N: if (enter) start_set(w, e); return true;
    case SSB64_SPECIAL_AIR_N: if (enter) air_start_set(w, e); return true;
    case SSB64_SPECIAL_HI: if (enter) hi_set(w, e); return true;
    case SSB64_SPECIAL_AIR_HI: if (enter) hi_air_set(w, e); return true;
    case SSB64_SPECIAL_LW: if (enter) lw_set(w, e); return true;
    case SSB64_SPECIAL_AIR_LW: if (enter) lw_air_set(w, e); return true;
    default: return false;
    }
}
