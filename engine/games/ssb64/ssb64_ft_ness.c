// ssb64_ft_ness.c — Ness's own statuses: the PSI Magnet (special LW: start, hold, the absorb's hit, end,
// ground and air), on the absorber (ssb64_absorber_on: the FTSpecialColl it takes weapons with; the weapon
// side is ssb64_weapon.c ssb64_weapon_on_absorb, which also heals). PK Fire and PK Thunder are still
// approximate templates (ssb64_ft_tmpl.c).
// ref: src/ft/ftchar/ftness/ftnessspeciallw.c, ftness.h, ftnessstatus.h; src/ft/ftmain.c (the absorb branch)
#include "ssb64_effect.h"
#include "ssb64_env.h"
#include "ssb64_math.h"
#include "ssb64_states.h"
#include "ssb64_weapon.h"

enum {
    NESS_SPECIALLWSTART = 237, NESS_SPECIALLWHOLD, NESS_SPECIALLWHIT, NESS_SPECIALLWEND, NESS_SPECIALAIRLWSTART,
    NESS_SPECIALAIRLWHOLD, NESS_SPECIALAIRLWHIT, NESS_SPECIALAIRLWEND,
};
// ref: ftness.h FTNESS_PSYCHICMAGNET_*
#define PSYCHICMAGNET_RELEASE_LAG 30
#define PSYCHICMAGNET_GRAVITY_DELAY 4
#define PSYCHICMAGNET_AIR_GRAVITY 0.8F

#define FLAG(e, i) S64_FLAG(e, i)
#define LR(e) S64_LR(e)
// The statuses' preserve flags (FTNESS_SPECIALLW*_STATUS_FLAGS; TEXTUREPART and LOOPSFX are presentation)
#define PF_START (SSB64_PRESERVE_HITSTATUS | SSB64_PRESERVE_COLANIM)
#define PF_HOLD (SSB64_PRESERVE_HITSTATUS | SSB64_PRESERVE_EFFECT | SSB64_PRESERVE_COLANIM | SSB64_PRESERVE_HIT)
#define PF_HIT PF_HOLD
#define PF_END PF_START

// ref: ftness.h ftNessSpecialLwStatusVars
typedef struct NessLwVars { s32 release_lag, is_release, gravity_delay; } NessLwVars;
#define LWV(e) S64_VARS(e, NessLwVars)

static void hold_set(World *w, Entity *e);
static void air_hold_set(World *w, Entity *e);
static void end_set(World *w, Entity *e);
static void air_end_set(World *w, Entity *e);
static void hit_set(World *w, Entity *e);
static void air_hit_set(World *w, Entity *e);

// ref: ftNessSpecialLwCheckRelease / ftNessSpecialLwDecReleaseLag
static void update_release_lag(Entity *e)
{
    if (!(e->input.hold & SM_BTN_B)) LWV(e)->is_release = 1;
    if (LWV(e)->release_lag != 0) LWV(e)->release_lag--;
}

// ref: ftNessSpecialLwProcAbsorb (the fighter's absorb branch of ftMainProcParams): Ness turns toward what
// he took (his TopN's half turn is undone by the status change) and plays the absorb's hit
void ssb64_ness_proc_absorb(World *w, Entity *e)
{
    S64_LR(e) = ssb64_ext(e)->absorb_lr;
    if (e->situation == SM_GROUND) hit_set(w, e);
    else air_hit_set(w, e);
}

// ref: ftNessSpecialLwStartProcUpdate / ftNessSpecialAirLwStartProcUpdate
static void start_update(World *w, Entity *e) { if (S64_ANIM_FRAME(e) <= 0.0F) hold_set(w, e); }
static void air_start_update(World *w, Entity *e) { if (S64_ANIM_FRAME(e) <= 0.0F) air_hold_set(w, e); }

// ref: ftNessSpecialLwProcPhysics: on the ground only the gravity delay counts down (no friction)
static void phys(World *w, Entity *e)
{
    (void)w;
    if (LWV(e)->gravity_delay != 0) LWV(e)->gravity_delay--;
}

// ref: ftNessSpecialAirLwProcPhysics: a few frames' hover, then a light fall
static void air_phys(World *w, Entity *e)
{
    NessLwVars *v = LWV(e);
    if (v->gravity_delay != 0) v->gravity_delay--;
    else ssb64s_gravity(e, PSYCHICMAGNET_AIR_GRAVITY, ATTR(w, e, tvel_base));
    if (!ssb64s_air_x_dec(e, ATTR(w, e, air_speed_max_x))) ssb64s_air_x_friction(e, ATTR(w, e, air_friction));
}

// The ground/air switches keep the frame (and, from the hold on, the absorber and its hitbox)
static void switch_to(World *w, Entity *e, bool air, s32 st, u32 preserve, bool absorb)
{
    if (air) ssb64s_set_air(e);
    else ssb64s_set_ground(e);
    ssb64_set_status(w, e, st, S64_ANIM_FRAME(e), 1.0F, preserve);
    if (air) ssb64s_clamp_air_x_max(w, e);
    if (absorb) ssb64_absorber_on(w, e, ssb64_char(w, e)->absorb_coll);
}

// ref: mpCommonProcFighterOnEdge / mpCommonProcFighterCliff with each status's switch
static void ground_map(World *w, Entity *e, s32 air_st, u32 preserve, bool absorb)
{
    if (!ssb64s_map_on_edge(w, e)) switch_to(w, e, true, air_st, preserve, absorb);
}
static void air_map(World *w, Entity *e, s32 ground_st, u32 preserve, bool absorb)
{
    u32 ev = ssb64_env_air(w, e, ssb64s_cliff_flag(e));
    if (ev & SM_ENV_CLIFF) ssb64s_cliffcatch_set(w, e);
    else if (ev & SM_ENV_LANDED) switch_to(w, e, false, ground_st, preserve, absorb);
}
static void start_map(World *w, Entity *e) { ground_map(w, e, NESS_SPECIALAIRLWSTART, PF_START, false); }
static void air_start_map(World *w, Entity *e) { air_map(w, e, NESS_SPECIALLWSTART, PF_START, false); }
static void hold_map(World *w, Entity *e) { ground_map(w, e, NESS_SPECIALAIRLWHOLD, PF_HOLD, true); }
static void air_hold_map(World *w, Entity *e) { air_map(w, e, NESS_SPECIALLWHOLD, PF_HOLD, true); }
static void hit_map(World *w, Entity *e) { ground_map(w, e, NESS_SPECIALAIRLWHIT, PF_HIT, true); }
static void air_hit_map(World *w, Entity *e) { air_map(w, e, NESS_SPECIALLWHIT, PF_HIT, true); }
static void end_map(World *w, Entity *e) { ground_map(w, e, NESS_SPECIALAIRLWEND, PF_END, false); }
static void air_end_map(World *w, Entity *e) { air_map(w, e, NESS_SPECIALLWEND, PF_END, false); }

// ref: ftNessSpecialLw_InitStatusVars
static void init_vars(Entity *e)
{
    NessLwVars *v = LWV(e);
    v->release_lag = PSYCHICMAGNET_RELEASE_LAG;
    v->is_release = 0;
    v->gravity_delay = PSYCHICMAGNET_GRAVITY_DELAY;
}

// ref: ftNessSpecialLwStartSetStatus / ftNessSpecialAirLwStartSetStatus (the air one halves the drift and
// stops the fall)
static void start_set(World *w, Entity *e)
{
    ssb64_set_status(w, e, NESS_SPECIALLWSTART, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    ssb64_play_anim_events(w, e);
    init_vars(e);
}
static void air_start_set(World *w, Entity *e)
{
    ssb64_set_status(w, e, NESS_SPECIALAIRLWSTART, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    ssb64_play_anim_events(w, e);
    init_vars(e);
    S64_VEL_AIR(e).x /= 2;
    S64_VEL_AIR(e).y = 0.0F;
}

// ref: ftNessSpecialLwHoldProcUpdate / ftNessSpecialAirLwHoldProcUpdate: B let go ends it once the release
// lag is over
static void hold_update(World *w, Entity *e)
{
    update_release_lag(e);
    if ((LWV(e)->release_lag <= 0) && LWV(e)->is_release) {
        if (e->sm.id == NESS_SPECIALAIRLWHOLD) air_end_set(w, e);
        else end_set(w, e);
    }
}

// ref: ftNessSpecialLwInitVars: the absorber is up (the magnet's effect is presentation)
static void hold_init(World *w, Entity *e)
{
    ssb64_absorber_on(w, e, ssb64_char(w, e)->absorb_coll);
    if (ssb64_fx_live(w)) ssb64_fx_attach(w, e, SSB64_EFX_NESS_PSYCHIC_MAGNET, v3(0.0F, 0.0F, 0.0F), 0, 0.0F);   // (once: the presentation keeps one)
    FLAG(e, 1) = 0;
}

// ref: ftNessSpecialLwHoldSetStatus / ftNessSpecialAirLwHoldSetStatus (PRESERVE_LOOPSFX: presentation)
static void hold_set(World *w, Entity *e)
{
    ssb64_set_status(w, e, NESS_SPECIALLWHOLD, 0.0F, 1.0F, SSB64_PRESERVE_EFFECT);
    ssb64_play_anim_events(w, e);
    hold_init(w, e);
}
static void air_hold_set(World *w, Entity *e)
{
    ssb64_set_status(w, e, NESS_SPECIALAIRLWHOLD, 0.0F, 1.0F, SSB64_PRESERVE_EFFECT);
    ssb64_play_anim_events(w, e);
    hold_init(w, e);
}

// ref: ftNessSpecialLwHitProcUpdate / ftNessSpecialAirLwHitProcUpdate: back to the hold at the script's flag 1
static void hit_update(World *w, Entity *e)
{
    if (FLAG(e, 1) == 0) return;
    if (e->sm.id == NESS_SPECIALAIRLWHIT) air_hold_set(w, e);
    else hold_set(w, e);
}

// ref: ftNessSpecialLwHitSetStatus / ftNessSpecialAirLwHitSetStatus
static void hit_set(World *w, Entity *e)
{
    ssb64_set_status(w, e, NESS_SPECIALLWHIT, 0.0F, 1.0F, SSB64_PRESERVE_EFFECT);
    ssb64_play_anim_events(w, e);
    ssb64_absorber_on(w, e, ssb64_char(w, e)->absorb_coll);
}
static void air_hit_set(World *w, Entity *e)
{
    ssb64_set_status(w, e, NESS_SPECIALAIRLWHIT, 0.0F, 1.0F, SSB64_PRESERVE_EFFECT);
    ssb64_play_anim_events(w, e);
    ssb64_absorber_on(w, e, ssb64_char(w, e)->absorb_coll);
}

// ref: ftNessSpecialLwEndSetStatus / ftNessSpecialAirLwEndSetStatus
static void end_set(World *w, Entity *e)
{
    ssb64_set_status(w, e, NESS_SPECIALLWEND, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    ssb64_play_anim_events(w, e);
}
static void air_end_set(World *w, Entity *e)
{
    ssb64_set_status(w, e, NESS_SPECIALAIRLWEND, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    ssb64_play_anim_events(w, e);
}

// --- special HI: PK Thunder (ref: ftnessspecialhi.c; wpnesspkthunder.c) ---------------------------------------

enum {
    NESS_SPECIALN = 226, NESS_SPECIALAIRN, NESS_SPECIALHISTART, NESS_SPECIALHIHOLD, NESS_SPECIALHIEND,
    NESS_SPECIALHIJIBAKU, NESS_SPECIALAIRHISTART, NESS_SPECIALAIRHIHOLD, NESS_SPECIALAIRHIEND,
    NESS_SPECIALAIRHIBOUND, NESS_SPECIALAIRHIJIBAKU,
};
// ref: ftness.h FTNESS_PKTHUNDER_*, FTNESS_PKJIBAKU_* (US)
#define PKT_TRAIL_POS_COUNT 12            // (WPPKTHUNDER_PARTS_COUNT * 2) + 2
#define PKT_SPAWN_JOINT 12
#define PKT_SPAWN_VEL_Y 60.0F
#define PKT_COLLIDE_X 250.0F
#define PKT_COLLIDE_Y 370.0F
#define PKT_END_DELAY 30
#define PKT_LANDING_LAG F_PCT_TO_DEC(17.0F)
#define PKT_GRAVITY_DELAY 25
#define PKT_FALLSPECIAL_DRIFT 0.6F
#define PKT_AIR_GRAVITY 0.5F
#define JIBAKU_DELAY 30
#define JIBAKU_ANIM_LENGTH 28
#define JIBAKU_HALT_ANGLE F_CLC_DTOR32(155.0F)
#define JIBAKU_VEL 200.0F
#define JIBAKU_DECELERATE ((float)(43.0F / 7.0F))
#define JIBAKU_PASS_FRAME_END ((float)(JIBAKU_ANIM_LENGTH - 3))
#define JIBAKU_REBOUND_VEL_MAG 0.5F
// ref: wpvars.h WPPKTHUNDER_* (the weapon)
#define PKW_LIFETIME 160
#define PKW_SPAWN_TRAIL_FRAME (PKW_LIFETIME - 2)
#define PKW_TURN_STICK_THRESHOLD 45
#define PKW_ANGLE_STEP F_CLC_DTOR32(6.0F)
#define PKW_ANGLE_DIV (45.0F / 6.0F)
#define PKW_VEL 60.0F
#define PKW_PARTS_COUNT 5
// nWPNessPKThunderStatus*
enum { PKS_ACTIVE, PKS_DESTROY, PKS_COLLIDE };

// ref: ftness.h FTNessPassiveVars (SSB64PassiveVars.ness): the head's recorded places, which the trail follows
#define NPV(e) (&S64_PASSIVE(e)->ness)

// ref: ftness.h ftNessSpecialHiStatusVars (pkthunder_gobj as the head's handle)
typedef struct NessHiVars {
    s32 pkjibaku_delay, pkthunder_end_delay, pkthunder_gravity_delay;
    EntityHandle pkthunder;
    s32 pkjibaku_anim_length;
    f32 pkjibaku_angle;
    Vec3 pkthunder_pos;
} NessHiVars;
#define HV(e) S64_VARS(e, NessHiVars)
_Static_assert(sizeof(NessHiVars) <= sizeof(((StateMachine *)0)->vars), "status vars");

// ref: wpvars.h wpNessWeaponVarsPKThunder / ...Trail (+ WPStruct.lifetime); the head's owner is the weapon's owner
typedef struct PKHeadVars { s32 status; f32 angle; EntityHandle trail[4]; s32 lifetime; } PKHeadVars;
typedef struct PKTrailVars { s32 status, trail_id; EntityHandle head; s32 lifetime; } PKTrailVars;
#define PKH(wp) ((PKHeadVars *)ssb64_weapon(wp)->vars)
#define PKT(wp) ((PKTrailVars *)ssb64_weapon(wp)->vars)
_Static_assert(sizeof(PKHeadVars) <= sizeof(((SSB64Weapon *)0)->vars), "weapon vars");

static void pk_fx(World *w, Entity *wp, u32 efx, f32 f1, s32 i1)
{
    if (ssb64_fx_live(w)) ssb64_fx_at(w, wp, efx, wp->posture.pos, 0, f1, i1);
}

// ref: wpNessPKThunderHeadSetDestroyTrails: the owner learns the ball is gone (unless the ball was told to go: it
// knows already), and the trail segments are told to go. `same_pass`: the head runs in the weapon pass, where the
// game's trails (made after it) still come later in the same frame; a trail in an earlier slot goes now.
static void pk_destroy_trails(World *w, Entity *head, bool is_destroy, bool same_pass)
{
    PKHeadVars *v = PKH(head);
    if (!(v->status & PKS_DESTROY)) {
        Entity *fp = article_owner(w, head);
        if (fp && fp->fighter.port == ssb64_weapon(head)->player) NPV(fp)->is_thunder_destroy |= is_destroy;
    }
    for (int i = 0; i < 4; i++) {
        if (v->trail[i] == SM_NO_ENTITY) continue;
        Entity *t = world_entity(w, v->trail[i]);
        v->trail[i] = SM_NO_ENTITY;
        if (!t || t->kind != SM_KIND_ARTICLE || t->art.kind != SSB64_WP_PKTHUNDERTRAIL) continue;
        PKT(t)->status = PKS_DESTROY;
        if (same_pass && entity_index(w, t) < entity_index(w, head)) ssb64_weapon_destroy(w, t);
    }
}

// ref: wpNessPKThunderTrailMakeWeapon (WEAPON_FLAG_PARENT_WEAPON): segment `trail_id` at the head's (or the previous
// segment's) place; the first starts a record group that the others share
static void pk_make_trail(World *w, Entity *parent, s32 trail_id)
{
    Vec3 pos = v3(parent->posture.pos.x, parent->posture.pos.y, 0.0F);
    Entity *head = parent;
    if (trail_id != 0) head = world_entity(w, PKT(parent)->head);
    Entity *t = ssb64_weapon_make_from_weapon(w, parent, SSB64_WP_PKTHUNDERTRAIL, pos);
    if (!t) return;
    SSB64Weapon *tx = ssb64_weapon(t);
    PKTrailVars *tv = PKT(t);
    tv->lifetime = PKW_LIFETIME;
    tx->group_id = (trail_id == 0) ? ssb64_weapon_group_id(w) : ssb64_weapon(parent)->group_id;
    tv->status = PKS_ACTIVE;
    tv->trail_id = trail_id;
    tv->head = head ? entity_handle(w, head) : SM_NO_ENTITY;
    if (head) PKH(head)->trail[trail_id] = entity_handle(w, t);
    if (entity_index(w, t) < entity_index(w, parent)) ssb64_weapon_main(w, t);   // (it runs later in the game's pass)
}

// ref: wpNessPKThunderTrailUpdatePositions: the places the trail follows (as whole numbers, s16)
static void pk_record_position(Entity *head, Entity *fp)
{
    if (!fp || fp->fighter.port != ssb64_weapon(head)->player) return;
    s32 id = NPV(fp)->trail_id - 1;
    if (id < 0) id += PKT_TRAIL_POS_COUNT;
    NPV(fp)->trail_x[id] = (s16)head->posture.pos.x;
    NPV(fp)->trail_y[id] = (s16)head->posture.pos.y;
}

// ref: wpNessPKThunderHeadProcUpdate
static bool pk_head_update(World *w, Entity *wp)
{
    PKHeadVars *v = PKH(wp);
    SSB64Weapon *x = ssb64_weapon(wp);
    if (v->status & PKS_DESTROY) {
        pk_fx(w, wp, SSB64_EFX_IMPACT_SHOCK, 0.0F, x->damage);
        pk_destroy_trails(w, wp, true, true);
        return true;
    }
    Entity *fp = article_owner(w, wp);
    if (v->status & PKS_COLLIDE) {
        pk_fx(w, wp, SSB64_EFX_IMPACT_SHOCK, 0.0F, x->damage);
        pk_destroy_trails(w, wp, true, true);
        return true;
    }
    if (v->lifetime == PKW_SPAWN_TRAIL_FRAME) pk_make_trail(w, wp, 0);
    if (--v->lifetime == 0) {   // wpMainDecLifeCheckExpire
        pk_fx(w, wp, SSB64_EFX_DUST_EXPAND_SMALL, 1.0F, 0);
        pk_destroy_trails(w, wp, true, true);
        return true;
    }
    pk_record_position(wp, fp);
    if (fp && (fp->sm.id == NESS_SPECIALHIHOLD || fp->sm.id == NESS_SPECIALAIRHIHOLD)) {
        s32 sx = S64_STICK_X(fp), sy = S64_STICK_Y(fp);
        if ((s64_iabs(sx) + s64_iabs(sy)) > PKW_TURN_STICK_THRESHOLD) {
            Vec3 stick = v3((f32)sx, (f32)sy, 0.0F);
            Vec3 *vel = &wp->kin.ch[KIN_SELF];
            f32 angle_diff = ssb64_vec_angle_diff(*vel, stick);
            f32 cross_z = (vel->x * stick.y) - (vel->y * stick.x);   // syVectorNormCross3D's z (its sign)
            if (angle_diff >= F_CST_DTOR32(45.0F))
                v->angle = (cross_z > 0.0F) ? (v->angle + PKW_ANGLE_STEP) : (v->angle - PKW_ANGLE_STEP);
            if (angle_diff < F_CST_DTOR32(45.0F))
                v->angle = (cross_z > 0.0F) ? (v->angle + (angle_diff / PKW_ANGLE_DIV)) : (v->angle - (angle_diff / PKW_ANGLE_DIV));
            vel->x = __cosf(v->angle) * PKW_VEL;
            vel->y = __sinf(v->angle) * PKW_VEL;
            vel->z = 0.0F;
            x->rotate.z = v->angle - F_CST_DTOR32(90.0F);
        }
    } else {
        pk_fx(w, wp, SSB64_EFX_DUST_EXPAND_SMALL, 1.0F, 0);
        pk_destroy_trails(w, wp, true, true);
        return true;
    }
    return false;
}

// ref: wpNessPKThunderHeadProcMap (wpMapTestAllCheckCollEnd): the stage ends it
static bool pk_head_map(World *w, Entity *wp)
{
    u32 ev = env_air(w, wp, SM_AIR_PROJECT);
    bool end = (ev & (SM_ENV_LANDED | SM_ENV_HIT_WALL | SM_ENV_HIT_CEIL)) ||
               (wp->coll.mask_curr & (SM_COLL_FLOOR | SM_COLL_CEIL | SM_COLL_LWALL | SM_COLL_RWALL));
    if (!end) return false;
    pk_fx(w, wp, SSB64_EFX_DUST_EXPAND_SMALL, 1.0F, 0);
    pk_destroy_trails(w, wp, true, true);
    return true;
}

// ref: wpNessPKThunderHeadProcHit (also its proc_shield, proc_setoff and proc_absorb)
static bool pk_head_hit(World *w, Entity *wp)
{
    pk_fx(w, wp, SSB64_EFX_IMPACT_SHOCK, 0.0F, ssb64_weapon(wp)->damage);
    pk_destroy_trails(w, wp, true, false);
    return true;
}

// ref: wpNessPKThunderHeadProcDead: past the map's edge
static bool pk_head_dead(World *w, Entity *wp)
{
    pk_destroy_trails(w, wp, true, true);
    return true;
}

const SSB64WeaponDesc kSSB64WeaponPKThunderHead = {
    .kind = SSB64_WP_PKTHUNDERHEAD, .name = "pk_thunder_head",
    .proc_update = pk_head_update, .proc_map = pk_head_map, .proc_hit = pk_head_hit, .proc_shield = pk_head_hit,
    .proc_setoff = pk_head_hit, .proc_absorb = pk_head_hit, .stage_end = true, .proc_dead = pk_head_dead,
};

// ref: wpNessPKThunderTrailProcUpdate: the segment sits where the head was a few frames ago, turned along the path
static bool pk_trail_update(World *w, Entity *wp)
{
    PKTrailVars *v = PKT(wp);
    if (v->status & PKS_DESTROY) return true;
    Entity *fp = article_owner(w, wp);
    if (!fp) return true;
    s32 id = (NPV(fp)->trail_id - (v->trail_id * 2)) - 2;
    if (id < 0) id += PKT_TRAIL_POS_COUNT;
    wp->posture.pos.x = (f32)NPV(fp)->trail_x[id];
    wp->posture.pos.y = (f32)NPV(fp)->trail_y[id];
    s32 prev = (id > 0) ? (id - 1) : (PKT_TRAIL_POS_COUNT - 1);
    ssb64_weapon(wp)->rotate.z = syUtilsArcTan2((f32)(NPV(fp)->trail_y[id] - NPV(fp)->trail_y[prev]),
                                                (f32)(NPV(fp)->trail_x[id] - NPV(fp)->trail_x[prev])) - F_CST_DTOR32(90.0F);
    if ((v->trail_id < (PKW_PARTS_COUNT - 2)) && (v->lifetime == PKW_SPAWN_TRAIL_FRAME)) pk_make_trail(w, wp, v->trail_id + 1);
    v->lifetime--;   // wpMainDecLifeCheckExpire (the result is not used: a segment ends with its head)
    return false;    // (its texture's random pick is presentation)
}

// ref: wpNessPKThunderTrailProcHit (also its proc_shield, proc_setoff and proc_absorb): it carries on
static bool pk_trail_hit(World *w, Entity *wp)
{
    pk_fx(w, wp, SSB64_EFX_IMPACT_SHOCK, 0.0F, ssb64_weapon(wp)->damage);
    return false;
}

const SSB64WeaponDesc kSSB64WeaponPKThunderTrail = {
    .kind = SSB64_WP_PKTHUNDERTRAIL, .name = "pk_thunder_trail", .proc_update = pk_trail_update,
    .proc_hit = pk_trail_hit, .proc_shield = pk_trail_hit, .proc_setoff = pk_trail_hit, .proc_absorb = pk_trail_hit,
    .pierce = true,
};

// ref: ftNessSpecialHiMakePKThunder / wpNessPKThunderHeadMakeWeapon (WEAPON_FLAG_COLLPROJECT | PARENT_FIGHTER)
static void hi_make_pkthunder(World *w, Entity *e)
{
    SSB64Ext *x = ssb64_ext(e);
    Vec3 pos = ssb64_skel_point(&ssb64_char(w, e)->skel, &x->tree, e->pose.bone, e->posture.pos, e->posture.rot,
                                PKT_SPAWN_JOINT, v3(0.0F, 0.0F, 0.0F));
    pos.z = 0.0F;
    Entity *wp = ssb64_weapon_make_ex(w, e, SSB64_WP_PKTHUNDERHEAD, pos, true);
    HV(e)->pkthunder = wp ? entity_handle(w, wp) : SM_NO_ENTITY;
    if (!wp) return;
    PKHeadVars *v = PKH(wp);
    v->lifetime = PKW_LIFETIME;
    wp->kin.ch[KIN_SELF] = v3(0.0F, PKT_SPAWN_VEL_Y, 0.0F);
    v->status = PKS_ACTIVE;
    v->angle = F_CST_DTOR32(90.0F);
    for (int i = 0; i < 4; i++) v->trail[i] = SM_NO_ENTITY;
    ssb64_weapon(wp)->rotate.z = v->angle - F_CST_DTOR32(90.0F);
}

// ref: ftNessSpecialHiDecThunderTimers
static void hi_dec_timers(Entity *e)
{
    NessHiVars *v = HV(e);
    if (v->pkjibaku_delay != 0) v->pkjibaku_delay--;
    if (NPV(e)->is_thunder_destroy & 1)
        if (v->pkthunder_end_delay != 0) v->pkthunder_end_delay--;
}

// ref: ftNessSpecialHiCheckCollidePKThunder: the ball within 250 across and 370 up or down of (Ness + 150) hits him
static bool hi_check_collide(World *w, Entity *e)
{
    NessHiVars *v = HV(e);
    if (v->pkjibaku_delay != 0) return false;
    if ((NPV(e)->is_thunder_destroy & 1) || (v->pkthunder == SM_NO_ENTITY)) return false;
    Entity *wp = world_entity(w, v->pkthunder);
    if (!wp || wp->kind != SM_KIND_ARTICLE || wp->art.kind != SSB64_WP_PKTHUNDERHEAD) return false;
    f32 dx = e->posture.pos.x - wp->posture.pos.x;
    if (dx < 0.0F) dx = -dx;
    if (dx < PKT_COLLIDE_X) {
        f32 dy = (e->posture.pos.y + 150.0F) - wp->posture.pos.y;
        if (dy < 0.0F) dy = -dy;
        if (dy < PKT_COLLIDE_Y) {
            PKH(wp)->status = PKS_COLLIDE;
            v->pkthunder_pos = wp->posture.pos;
            return true;
        }
    }
    return false;
}

// ref: ftNessSpecialHiUpdatePKThunder
static void hi_update_pkthunder(Entity *e)
{
    if (HV(e)->pkthunder == SM_NO_ENTITY) NPV(e)->is_thunder_destroy |= 1;
    NPV(e)->trail_id++;
    if (NPV(e)->trail_id >= PKT_TRAIL_POS_COUNT) NPV(e)->trail_id = 0;
    hi_dec_timers(e);
}

static void hi_hold_set(World *w, Entity *e, bool air);
static void hi_end_set(World *w, Entity *e, bool air);
static void hi_jibaku_set(World *w, Entity *e);
static void hi_air_jibaku_set(World *w, Entity *e);
static void hi_jibaku_switch_air(World *w, Entity *e);

// ref: ftNessSpecialHiStartProcUpdate / ftNessSpecialAirHiStartProcUpdate
static void hi_start_update(World *w, Entity *e) { if (S64_ANIM_FRAME(e) <= 0.0F) hi_hold_set(w, e, false); }
static void hi_air_start_update(World *w, Entity *e) { if (S64_ANIM_FRAME(e) <= 0.0F) hi_hold_set(w, e, true); }

// ref: ftNessSpecialHiProcPhysics / ftNessSpecialAirHiProcPhysics: a pause before gravity, then a light fall
static void hi_physics(World *w, Entity *e)
{
    (void)w;
    if (HV(e)->pkthunder_gravity_delay != 0) HV(e)->pkthunder_gravity_delay--;
    ssb64s_phys_ground_friction(w, e);
}
static void hi_air_physics(World *w, Entity *e)
{
    if (HV(e)->pkthunder_gravity_delay != 0) HV(e)->pkthunder_gravity_delay--;
    else ssb64s_gravity(e, PKT_AIR_GRAVITY, ATTR(w, e, tvel_base));
    if (!ssb64s_air_x_dec(e, ATTR(w, e, air_speed_max_x))) ssb64s_air_x_friction(e, ATTR(w, e, air_friction));
}

// The statuses' preserve flags (FTNESS_SPECIALHISTART/HOLD/END/HI_STATUS_FLAGS; TEXTUREPART and RUMBLE are presentation)
#define PF_HISTART (SSB64_PRESERVE_HITSTATUS | SSB64_PRESERVE_COLANIM)
#define PF_HIHOLD (SSB64_PRESERVE_LOOPSFX | SSB64_PRESERVE_HITSTATUS | SSB64_PRESERVE_EFFECT | SSB64_PRESERVE_COLANIM | SSB64_PRESERVE_HIT)
#define PF_HIEND PF_HISTART
#define PF_HI (SSB64_PRESERVE_HITSTATUS | SSB64_PRESERVE_COLANIM | SSB64_PRESERVE_HIT)

// ground statuses leave an edge for their air twin (mpCommonProcFighterOnEdge, ClampAirVelXMax); air statuses catch a
// ledge or land into theirs (mpCommonProcFighterCliff)
static void hi_to_air(World *w, Entity *e, s32 status, u32 pf)
{
    if (ssb64s_map_on_edge(w, e)) return;
    ssb64s_set_air(e);
    ssb64_set_status(w, e, status, S64_ANIM_FRAME(e), 1.0F, pf);
    ssb64s_clamp_air_x_max(w, e);
}
static void hi_to_ground(World *w, Entity *e, s32 status, u32 pf)
{
    u32 ev = ssb64_env_air(w, e, ssb64s_cliff_flag(e));
    if (ev & SM_ENV_CLIFF) ssb64s_cliffcatch_set(w, e);
    else if (ev & SM_ENV_LANDED) {
        ssb64s_set_ground(e);
        ssb64_set_status(w, e, status, S64_ANIM_FRAME(e), 1.0F, pf);
    }
}
static void hi_start_map(World *w, Entity *e) { hi_to_air(w, e, NESS_SPECIALAIRHISTART, PF_HISTART); }
static void hi_air_start_map(World *w, Entity *e) { hi_to_ground(w, e, NESS_SPECIALHISTART, PF_HISTART); }
static void hi_hold_map(World *w, Entity *e) { hi_to_air(w, e, NESS_SPECIALAIRHIHOLD, PF_HIHOLD); }
static void hi_air_hold_map(World *w, Entity *e) { hi_to_ground(w, e, NESS_SPECIALHIHOLD, PF_HIHOLD); }
static void hi_end_map(World *w, Entity *e) { hi_to_air(w, e, NESS_SPECIALAIRHIEND, PF_HIEND); }
static void hi_air_end_map(World *w, Entity *e) { hi_to_ground(w, e, NESS_SPECIALHIEND, PF_HIEND); }

// ref: ftNessSpecialHiHoldProcUpdate / ftNessSpecialAirHiHoldProcUpdate
static void hi_hold_update(World *w, Entity *e)
{
    bool air = e->sm.id == NESS_SPECIALAIRHIHOLD;
    hi_update_pkthunder(e);
    NessHiVars *v = HV(e);
    if ((v->pkjibaku_delay <= 0) && (v->pkthunder_end_delay <= 0) && (NPV(e)->is_thunder_destroy & 1)) hi_end_set(w, e, air);
    else if (hi_check_collide(w, e)) {
        if (air) hi_air_jibaku_set(w, e);
        else hi_jibaku_set(w, e);
    }
}

// ref: ftNessSpecialHiInitStatusVars
static void hi_init_vars(Entity *e)
{
    NessHiVars *v = HV(e);
    v->pkjibaku_delay = JIBAKU_DELAY;
    v->pkthunder_end_delay = PKT_END_DELAY;
    v->pkthunder_gravity_delay = PKT_GRAVITY_DELAY;
    NPV(e)->is_thunder_destroy = 0;
    NPV(e)->trail_id = 0;
}

// ref: ftNessSpecialHiStartSetStatus / ftNessSpecialAirHiStartSetStatus (the air one stops the rise and halves the drift)
static void hi_start_set(World *w, Entity *e)
{
    hi_init_vars(e);
    ssb64_set_status(w, e, NESS_SPECIALHISTART, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    ssb64_play_anim_events(w, e);
}
static void hi_air_start_set(World *w, Entity *e)
{
    hi_init_vars(e);
    S64_VEL_AIR(e).y = 0.0F;
    S64_VEL_AIR(e).x /= 2;
    ssb64_set_status(w, e, NESS_SPECIALAIRHISTART, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    ssb64_play_anim_events(w, e);
}

// ref: ftNessSpecialHiHoldSetStatus / ftNessSpecialAirHiHoldSetStatus (+ ...HoldInitStatusVars: the ball)
static void hi_hold_set(World *w, Entity *e, bool air)
{
    ssb64_set_status(w, e, air ? NESS_SPECIALAIRHIHOLD : NESS_SPECIALHIHOLD, 0.0F, 1.0F, SSB64_PRESERVE_LOOPSFX);
    ssb64_play_anim_events(w, e);
    hi_make_pkthunder(w, e);
    if (ssb64_fx_live(w)) ssb64_fx_attach(w, e, SSB64_EFX_NESS_PK_THUNDER_WAVE, v3(0.0F, 0.0F, 0.0F), 0, 0.0F);
    e->fighter.jumps_used = ATTR(w, e, jumps_max);
}

// ref: ftNessSpecialHiEndSetStatus / ftNessSpecialAirHiEndSetStatus (ftNessSpecialHiClearProcDamage first)
static void hi_end_set(World *w, Entity *e, bool air)
{
    ssb64_set_status(w, e, air ? NESS_SPECIALAIRHIEND : NESS_SPECIALHIEND, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    ssb64_play_anim_events(w, e);
}

// ref: ftNessSpecialAirHiEndProcUpdate / ftNessSpecialAirHiJibakuBoundProcUpdate: helpless after the ball
static void hi_fallspecial(World *w, Entity *e)
{
    ssb64_fallspecial_set(w, e, PKT_FALLSPECIAL_DRIFT, true, true, PKT_LANDING_LAG, false);   // (the decomp's args: FALSE, TRUE, TRUE)
}
static void hi_air_end_update(World *w, Entity *e) { if (S64_ANIM_FRAME(e) <= 0.0F) hi_fallspecial(w, e); }
static void hi_air_bound_update(World *w, Entity *e) { if (S64_ANIM_FRAME(e) <= 0.0F) hi_fallspecial(w, e); }

// ref: ftNessSpecialHiUpdateModelPitch: the body (joint 4) along the flight
static void hi_model_pitch(Entity *e)
{
    e->pose.bone[SSB64_JOINT_COMMON].r[0] =
        (syUtilsArcTan2(S64_VEL_AIR(e).x, S64_VEL_AIR(e).y) * (f32)LR(e)) - F_CST_DTOR32(90.0F);
}

// ref: ftNessSpecialHiJibakuProcUpdate / ftNessSpecialAirHiJibakuProcUpdate
static void hi_jibaku_update(World *w, Entity *e)
{
    if (--HV(e)->pkjibaku_anim_length == 0) hi_end_set(w, e, e->sm.id == NESS_SPECIALAIRHIJIBAKU);
}

// ref: ftNessSpecialHiJibakuProcPhysics: the dive slows along the floor
static void hi_jibaku_physics(World *w, Entity *e)
{
    (void)w;
    if (S64_VEL_GROUND(e).x > 0.0F) S64_VEL_GROUND(e).x -= JIBAKU_DECELERATE;
    ssb64s_ground_transfer_air(e);
    hi_model_pitch(e);
}

// ref: ftNessSpecialAirHiJibakuProcPhysics: slowing along the angle it flies, never reversing a component
static void hi_air_jibaku_physics(World *w, Entity *e)
{
    (void)w;
    NessHiVars *v = HV(e);
    f32 vel_x_bak = S64_VEL_AIR(e).x, vel_y_bak = S64_VEL_AIR(e).y;
    S64_VEL_AIR(e).x -= (JIBAKU_DECELERATE * __cosf(v->pkjibaku_angle) * (f32)LR(e));
    S64_VEL_AIR(e).y -= (JIBAKU_DECELERATE * __sinf(v->pkjibaku_angle));
    f32 ax = S64_VEL_AIR(e).x < 0.0F ? -S64_VEL_AIR(e).x : S64_VEL_AIR(e).x, bx = vel_x_bak < 0.0F ? -vel_x_bak : vel_x_bak;
    f32 ay = S64_VEL_AIR(e).y < 0.0F ? -S64_VEL_AIR(e).y : S64_VEL_AIR(e).y, by = vel_y_bak < 0.0F ? -vel_y_bak : vel_y_bak;
    if (ax > bx) S64_VEL_AIR(e).x = vel_x_bak;
    if (ay > by) S64_VEL_AIR(e).y = vel_y_bak;
    hi_model_pitch(e);
}

// ref: ftNessSpecialHiJibakuInitStatusVars
static void hi_jibaku_init_vars(World *w, Entity *e)
{
    HV(e)->pkjibaku_anim_length = JIBAKU_ANIM_LENGTH;
    hi_model_pitch(e);
    e->fighter.jumps_used = ATTR(w, e, jumps_max);
}

// ref: ftNessSpecialHiJibakuSetStatus: struck by the ball, he goes the way it pushes (the ball came from there to
// him): along the floor if that is within 90..155 degrees of its normal, bounced down if more, else into the air
static void hi_jibaku_set(World *w, Entity *e)
{
    NessHiVars *v = HV(e);
    bool to_air = false, to_down = false;
    if (e->coll.floor_flags & SM_SURF_PASS) to_air = true;
    else {
        Vec3 pos = v3(e->posture.pos.x - v->pkthunder_pos.x, (e->posture.pos.y + 150.0F) - v->pkthunder_pos.y, 0.0F);
        f32 angle_diff = ssb64_vec_angle_diff(v3(e->coll.floor_normal.x, e->coll.floor_normal.y, 0.0F), pos);
        if (angle_diff < F_CST_DTOR32(90.0F)) to_air = true;
        else if (angle_diff > F_CST_DTOR32(155.0F)) to_down = true;
        else {
            LR(e) = (pos.x >= 0) ? +1 : -1;
            S64_VEL_GROUND(e).x = JIBAKU_VEL;
            hi_jibaku_init_vars(w, e);
            ssb64_set_status(w, e, NESS_SPECIALHIJIBAKU, 0.0F, 1.0F, SSB64_PRESERVE_COLANIM);
            ssb64_play_anim_events(w, e);
            return;
        }
    }
    if (to_air) {
        ssb64s_set_air(e);
        hi_air_jibaku_set(w, e);
    } else if (to_down) ssb64_downbounce_set(w, e);
}

// ref: ftNessSpecialAirHiJibakuSetStatus: launched along the line from the ball to him at 200
static void hi_air_jibaku_set(World *w, Entity *e)
{
    NessHiVars *v = HV(e);
    f32 dist_x = e->posture.pos.x - v->pkthunder_pos.x;
    f32 dist_y = (e->posture.pos.y + 150.0F) - v->pkthunder_pos.y;
    LR(e) = (dist_x >= 0.0F) ? +1 : -1;
    v->pkjibaku_angle = syUtilsArcTan2(dist_y, (f32)LR(e) * dist_x);
    S64_VEL_AIR(e).x = (__cosf(v->pkjibaku_angle) * JIBAKU_VEL * (f32)LR(e));
    S64_VEL_AIR(e).y = (__sinf(v->pkjibaku_angle) * JIBAKU_VEL);
    hi_jibaku_init_vars(w, e);
    ssb64_set_status(w, e, NESS_SPECIALAIRHIJIBAKU, 0.0F, 1.0F, SSB64_PRESERVE_COLANIM);
    ssb64_play_anim_events(w, e);
}

// ref: ftNessSpecialHiJibakuSwitchStatusAir: running off the floor's end keeps the dive in the air
static void hi_jibaku_switch_air(World *w, Entity *e)
{
    ssb64s_set_air(e);
    f32 frame_begin = S64_ANIM_FRAME(e);
    if (frame_begin == 0.0F) frame_begin = 1.0F;
    ssb64_set_status(w, e, NESS_SPECIALAIRHIJIBAKU, frame_begin, 1.0F, PF_HI);
    HV(e)->pkjibaku_angle = syUtilsArcTan2(S64_VEL_AIR(e).y, S64_VEL_AIR(e).x * (f32)LR(e));
    e->fighter.jumps_used = ATTR(w, e, jumps_max);
}

// ref: ftNessSpecialAirHiJibakuSwitchStatusGround
static void hi_air_jibaku_switch_ground(World *w, Entity *e)
{
    ssb64s_set_ground(e);
    f32 frame_begin = S64_ANIM_FRAME(e);
    if (frame_begin == 0.0F) frame_begin = 1.0F;
    ssb64_set_status(w, e, NESS_SPECIALHIJIBAKU, frame_begin, 1.0F, PF_HI);
}

// ref: ftNessSpecialHiJibakuProcMap: leaving the floor ends the dive in the air (a wall) or carries it on; a wall,
// ceiling or corner met on the floor bounces him down
static void hi_jibaku_map(World *w, Entity *e)
{
    if (!ssb64_env_ground(w, e, SM_EDGE_RUN_OFF)) {
        if (e->coll.mask_curr & (SM_COLL_RWALL | SM_COLL_LWALL)) {
            ssb64s_set_air(e);
            hi_end_set(w, e, true);
        } else hi_jibaku_switch_air(w, e);
    } else if (e->coll.mask_curr & (SM_COLL_CEIL | SM_COLL_RWALL | SM_COLL_LWALL)) {
        S64_VEL_GROUND(e).x = 0.0F;
        ssb64_downbounce_set(w, e);
    }
}

// ref: lbCommonReflect2D / lbCommonScale2D
static void reflect2d(Vec3 *a, Vec3 b)
{
    f32 d = ((b.x * a->x) + (b.y * a->y)) * -2.0F;
    a->x = a->x + (b.x * d);
    a->y = a->y + (b.y * d);
}

// ref: ftNessSpecialAirHiJibakuBoundSetStatus: a surface met head-on (more than 155 degrees from the flight) throws him
// back at half the speed
static void hi_air_bound_set(World *w, Entity *e, Vec3 normal, Vec3 pos)
{
    Vec3 *vel = &S64_VEL_AIR(e);
    reflect2d(vel, normal);
    vel->x *= JIBAKU_REBOUND_VEL_MAG;
    vel->y *= JIBAKU_REBOUND_VEL_MAG;
    ssb64s_clamp_air_x_max(w, e);
    LR(e) = (vel->x < 0.0F) ? +1 : -1;
    ssb64_set_status(w, e, NESS_SPECIALAIRHIBOUND, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    ssb64_play_anim_events(w, e);
    if (ssb64_fx_live(w)) {
        ssb64_fx_at(w, e, SSB64_EFX_QUAKE, pos, 0, 0.0F, 2);
    }
}

// ref: ftNessSpecialHiCollideWallPhysics: a wall met at a glancing angle turns the flight along it
static void hi_collide_wall_physics(Entity *e)
{
    NessHiVars *v = HV(e);
    CollState *c = &e->coll;
    f32 angle_old = (LR(e) == +1) ? v->pkjibaku_angle : (F_CST_DTOR32(180.0F) - v->pkjibaku_angle);
    f32 angle_new = 0.0F;
    if (angle_old > F_CST_DTOR32(360.0F)) angle_old -= F_CST_DTOR32(360.0F);
    if (c->mask_curr & SM_COLL_LWALL) {
        angle_new = syUtilsArcTan2(c->lwall_normal.y, c->lwall_normal.x);
        if (angle_new > F_CST_DTOR32(360.0F)) angle_new -= F_CST_DTOR32(360.0F);
        angle_new = ((angle_old + F_CST_DTOR32(180.0F)) < angle_new) ? (angle_new + F_CST_DTOR32(90.0F)) : (angle_new + F_CST_DTOR32(-90.0F));
    }
    if (c->mask_curr & SM_COLL_RWALL) {
        angle_new = syUtilsArcTan2(c->rwall_normal.y, c->rwall_normal.x);
        if (angle_new > F_CST_DTOR32(360.0F)) angle_new -= F_CST_DTOR32(360.0F);
        angle_new = ((angle_new + F_CST_DTOR32(180.0F)) < angle_old) ? (angle_new + F_CST_DTOR32(90.0F)) : (angle_new + F_CST_DTOR32(-90.0F));
    }
    // syVectorRotate3D(&vel_air, SYVECTOR_AXIS_Z, angle_new - (angle * lr))
    f32 a = angle_new - (v->pkjibaku_angle * (f32)LR(e));
    f32 s = __sinf(a), co = __cosf(a);
    Vec3 *vel = &S64_VEL_AIR(e);
    f32 nx = (vel->x * co) - (vel->y * s), ny = (vel->x * s) + (vel->y * co);
    vel->x = nx;
    vel->y = ny;
    v->pkjibaku_angle = syUtilsArcTan2(vel->y, vel->x * (f32)LR(e));
}

// ref: ftNessSpecialAirHiJibakuProcMap: platforms are passed for the first 3 frames of the dive (ftNessSpecialHiProcPass);
// a floor within 155 degrees of the flight carries it on along the ground, a head-on one bounces him down (the dive is
// spent); a ledge is caught; ceilings and walls met head-on bound him, at a glancing angle turn the flight
static void hi_air_jibaku_map(World *w, Entity *e)
{
    NessHiVars *v = HV(e);
    CollState *c = &e->coll;
    u32 pass = (v->pkjibaku_anim_length > JIBAKU_PASS_FRAME_END) ? SM_AIR_DROP_PASS : 0;
    u32 ev = ssb64_env_air(w, e, pass | ssb64s_cliff_flag(e));
    if (ev & (SM_ENV_LANDED | SM_ENV_CLIFF)) {
        if (ev & SM_ENV_CLIFF) ssb64s_cliffcatch_set(w, e);
        else if (ssb64_vec_angle_diff(v3(c->floor_normal.x, c->floor_normal.y, 0.0F), S64_VEL_AIR(e)) > JIBAKU_HALT_ANGLE) {
            S64_VEL_AIR(e).x = 0.0F;
            S64_VEL_AIR(e).y = 0.0F;
            ssb64s_set_ground(e);
            ssb64_downbounce_set(w, e);
        } else hi_air_jibaku_switch_ground(w, e);
        return;
    }
    Vec3 pos = v3(e->posture.pos.x, e->posture.pos.y, 0.0F);
    const Diamond *d = &c->diamond;
    if (c->mask_curr & SM_COLL_CEIL) {
        if (ssb64_vec_angle_diff(v3(c->ceil_normal.x, c->ceil_normal.y, 0.0F), S64_VEL_AIR(e)) > JIBAKU_HALT_ANGLE) {
            pos.y += d->top;
            hi_air_bound_set(w, e, v3(c->ceil_normal.x, c->ceil_normal.y, 0.0F), pos);
        }
    }
    if (c->mask_curr & SM_COLL_LWALL) {
        if (ssb64_vec_angle_diff(v3(c->lwall_normal.x, c->lwall_normal.y, 0.0F), S64_VEL_AIR(e)) > JIBAKU_HALT_ANGLE) {
            pos.x += d->right;
            pos.y += d->side_y;
            hi_air_bound_set(w, e, v3(c->lwall_normal.x, c->lwall_normal.y, 0.0F), pos);
        } else hi_collide_wall_physics(e);
    }
    if (c->mask_curr & SM_COLL_RWALL) {
        if (ssb64_vec_angle_diff(v3(c->rwall_normal.x, c->rwall_normal.y, 0.0F), S64_VEL_AIR(e)) > JIBAKU_HALT_ANGLE) {
            pos.x -= d->right;
            pos.y += d->side_y;
            hi_air_bound_set(w, e, v3(c->rwall_normal.x, c->rwall_normal.y, 0.0F), pos);
        } else hi_collide_wall_physics(e);
    }
}

// ref: ftNessSpecialAirHiJibakuBoundProcMap: a ledge, or the floor (a bounce down)
static void hi_air_bound_map(World *w, Entity *e)
{
    u32 ev = ssb64_env_air(w, e, ssb64s_cliff_flag(e));
    if (ev & SM_ENV_CLIFF) ssb64s_cliffcatch_set(w, e);
    else if (ev & SM_ENV_LANDED) {
        ssb64s_set_ground(e);
        ssb64_downbounce_set(w, e);
    }
}

// --- special N: PK Fire (ref: ftnessspecialn.c; wpnesspkfire.c; itnesspkfire.c) -----------------------------

// ref: ftness.h FTNESS_PKFIRE_* (US)
#define PKFIRE_SPAWN_JOINT SSB64_JOINT_TOPN
#define PKFIRE_SPAWN_OFF_X 100.0F
#define PKFIRE_SPAWN_OFF_Y 180.0F
#define PKFIRE_SPARK_ANGLE_AIR F_CLC_DTOR32(-38.0F)
#define PKFIRE_SPARK_ANGLE_GROUND F_CLC_DTOR32(-3.6F)
#define PKFIRE_SPARK_VEL_AIR 95.0F
#define PKFIRE_SPARK_VEL_GROUND 73.0F
// ref: wpvars.h WPPKFIRE_*, itvars.h ITPKFIRE_* (US)
#define PKFIRE_LIFETIME 20
#define PKFIRE_POS_MUL 160.0F
#define PKFIRE_ITEM_LIFETIME 100
#define PKFIRE_ITEM_HURT_DAMAGE_MUL 3
#define PKFIRE_ITEM_GRAVITY 0.45F
#define PKFIRE_ITEM_TVEL 55.0F
#define PKFIRE_ITEM_MAP_REBOUND_COMMON 0.2F
#define PKFIRE_ITEM_MAP_REBOUND_GROUND 0.5F
// the statuses' preserve flags (FTNESS_SPECIALN_STATUS_FLAGS; TEXTUREPART is presentation)
#define PF_N (SSB64_PRESERVE_HITSTATUS | SSB64_PRESERVE_EFFECT | SSB64_PRESERVE_COLANIM)

// ref: wptypes.h (+ WPStruct.lifetime)
typedef struct SparkVars { s32 lifetime; } SparkVars;
#define SPV(wp) ((SparkVars *)ssb64_weapon(wp)->vars)

// ref: itvars.h ITFighterItemVarsPKFire (+ ITStruct.lifetime); state: 0 the item's first frame (its desc's proc_update
// only starts the Fall status), 1 Fall, 2 Wait
typedef struct PillarVars { s32 lifetime, state; } PillarVars;
#define PLV(wp) ((PillarVars *)ssb64_weapon(wp)->vars)
_Static_assert(sizeof(PillarVars) <= sizeof(((SSB64Weapon *)0)->vars), "weapon vars");

// ref: itNessPKFireMakeItem (ITEM_FLAG_COLLPROJECT | ITEM_FLAG_PARENT_WEAPON): the flame stands 160 on along the spark's
// flight, falls, and burns 100 frames
static void pillar_make(World *w, Entity *spark)
{
    Vec3 dir = spark->kin.ch[KIN_SELF];
    f32 mag = ssb64_sqrtf((dir.x * dir.x) + (dir.y * dir.y) + (dir.z * dir.z));
    if (mag != 0.0F) {   // syVectorNorm3D
        f32 k = 1.0F / mag;
        dir = v3(dir.x * k, dir.y * k, dir.z * k);
    }
    Vec3 pos = v3((dir.x * PKFIRE_POS_MUL) + spark->posture.pos.x, (dir.y * PKFIRE_POS_MUL) + spark->posture.pos.y,
                  (dir.z * PKFIRE_POS_MUL) + spark->posture.pos.z);
    Entity *it = ssb64_weapon_make_from_weapon_ex(w, spark, SSB64_WP_ITEM_PKFIRE, pos, true);
    if (!it) return;
    SSB64Weapon *x = ssb64_weapon(it);
    x->can_rehit_shield = 1;
    x->stale = ssb64_cweapon(spark)->stale;
    x->motion_attack_id = ssb64_cweapon(spark)->motion_attack_id;
    x->motion_count = ssb64_cweapon(spark)->motion_count;
    it->situation = SM_AIR;
    ssb64_weapon_update_hit_positions(it);   // itProcessUpdateAttackPositions again (New, Transfer, now Interpolate)
    PLV(it)->lifetime = PKFIRE_ITEM_LIFETIME;
    PLV(it)->state = 0;
}

// ref: itNessPKFireCommonUpdateAllCheckDestroy: the flame shrinks with its life: its hitbox, from 1 to 0.5 times its size
static bool pillar_scale_destroy(World *w, Entity *it)
{
    SSB64Weapon *x = ssb64_weapon(it);
    PillarVars *v = PLV(it);
    const u8 *a = data_ptr(world_data(w, SM_GAME_SSB64), x->attr);
    f32 half = 0.5F;
    f32 scale = (((f32)v->lifetime * half) / 100.0F) + half;
    x->offsets[0] = v3((f32)(s16)ITAttributes_attack_offset0_x(a) * scale, (f32)(s16)ITAttributes_attack_offset0_y(a) * scale,
                       (f32)(s16)ITAttributes_attack_offset0_z(a) * scale);
    x->offsets[1] = v3((f32)(s16)ITAttributes_attack_offset1_x(a) * scale, (f32)(s16)ITAttributes_attack_offset1_y(a) * scale,
                       (f32)(s16)ITAttributes_attack_offset1_z(a) * scale);
    x->size = (f32)ITAttributes_size(a) * 0.5F * scale;
    v->lifetime--;
    if (v->lifetime < 0) {
        if (ssb64_fx_live(w)) ssb64_fx_at(w, it, SSB64_EFX_DUST_EXPAND_SMALL, it->posture.pos, 0, 1.0F, 0);
        return true;
    }
    return false;
}

// ref: itNessPKFireCommonProcUpdate (the desc's), itNessPKFireWaitProcUpdate / itNessPKFireFallProcUpdate
static bool pillar_update(World *w, Entity *it)
{
    PillarVars *v = PLV(it);
    if (v->state == 0) {   // itNessPKFireFallSetStatus
        v->state = 1;
        it->situation = SM_AIR;
        it->kin.ch[KIN_SELF].x = it->kin.ch[KIN_SELF].y = 0.0F;
        return false;
    }
    if (pillar_scale_destroy(w, it)) return true;
    if (v->state == 1) {   // itMainApplyGravityClampTVel
        Vec3 *vel = &it->kin.ch[KIN_SELF];
        vel->y -= PKFIRE_ITEM_GRAVITY;
        f32 mag = ssb64_sqrtf((vel->x * vel->x) + (vel->y * vel->y));
        if (mag > PKFIRE_ITEM_TVEL) {
            vel->x = (vel->x / mag) * PKFIRE_ITEM_TVEL;
            vel->y = (vel->y / mag) * PKFIRE_ITEM_TVEL;
        }
    }
    return false;
}

// ref: lbCommonSim2D / lbCommonReflect2D
static f32 pk_sim2d(Vec3 a, Vec3 b)
{
    f32 ma = ssb64_sqrtf((a.x * a.x) + (a.y * a.y)), mb = ssb64_sqrtf((b.x * b.x) + (b.y * b.y));
    return ((a.x * b.x) + (a.y * b.y)) / (mb + ma);
}
static void pk_reflect2d(Vec3 *a, Vec3 b)
{
    f32 d = ((b.x * a->x) + (b.y * a->y)) * -2.0F;
    a->x = a->x + (b.x * d);
    a->y = a->y + (b.y * d);
}

// ref: itNessPKFireWaitProcMap (itMapCheckLRWallProcNoFloor) / itNessPKFireFallProcMap (itMapCheckLanding)
static bool pillar_map(World *w, Entity *it)
{
    PillarVars *v = PLV(it);
    if (v->state == 2) {   // standing: off the floor's end it falls
        if (!env_ground(w, it, SM_EDGE_RUN_OFF)) {
            v->state = 1;
            it->situation = SM_AIR;
            it->kin.ch[KIN_SELF].x = it->kin.ch[KIN_SELF].y = 0.0F;
        }
        return false;
    }
    if (v->state != 1) return false;
    Vec3 *vel = &it->kin.ch[KIN_SELF];
    u32 ev = env_air(w, it, 0);   // itMapTestAllCollisionFlag(MAP_FLAG_FLOOR)
    const CollState *c = &it->coll;
    u32 hit = (c->mask_prev ^ c->mask_curr) & c->mask_curr;   // itMapCheckCollideAllRebound(CEIL | RWALL | LWALL)
    bool rebound = false;
    if ((hit & SM_COLL_LWALL) && pk_sim2d(*vel, v3(c->lwall_normal.x, c->lwall_normal.y, 0.0F)) < 0.0F) {
        pk_reflect2d(vel, v3(c->lwall_normal.x, c->lwall_normal.y, 0.0F));
        rebound = true;
    }
    if ((hit & SM_COLL_RWALL) && pk_sim2d(*vel, v3(c->rwall_normal.x, c->rwall_normal.y, 0.0F)) < 0.0F) {
        rebound = true;
        pk_reflect2d(vel, v3(c->rwall_normal.x, c->rwall_normal.y, 0.0F));
    }
    if ((hit & SM_COLL_CEIL) && pk_sim2d(*vel, v3(c->ceil_normal.x, c->ceil_normal.y, 0.0F)) < 0.0F) {
        rebound = true;
        pk_reflect2d(vel, v3(c->ceil_normal.x, c->ceil_normal.y, 0.0F));
    }
    if (rebound) {
        vel->x *= PKFIRE_ITEM_MAP_REBOUND_COMMON;
        vel->y *= PKFIRE_ITEM_MAP_REBOUND_COMMON;
    }
    if (ev & SM_ENV_LANDED) {   // reflected off the floor, scaled, then it stands (itNessPKFireWaitSetStatus)
        pk_reflect2d(vel, v3(c->floor_normal.x, c->floor_normal.y, 0.0F));
        vel->x *= PKFIRE_ITEM_MAP_REBOUND_GROUND;
        vel->y *= PKFIRE_ITEM_MAP_REBOUND_GROUND;
        v->state = 2;
        it->situation = SM_GROUND;
        ssb64_weapon(it)->vel_ground = 0.0F;
        vel->x = vel->y = 0.0F;
    }
    return false;
}

const SSB64WeaponDesc kSSB64WeaponPKFirePillar = {
    .kind = SSB64_WP_ITEM_PKFIRE, .name = "pk_fire_pillar", .proc_update = pillar_update, .proc_map = pillar_map,
};

// ref: wpNessPKFireProcUpdate / ...ProcMap (wpMapTestAllCheckCollEnd)
static bool spark_update(World *w, Entity *wp)
{
    if (--SPV(wp)->lifetime == 0) {   // wpMainDecLifeCheckExpire
        pk_fx(w, wp, SSB64_EFX_DUST_EXPAND_SMALL, 1.0F, 0);
        return true;
    }
    return false;
}
static bool spark_map(World *w, Entity *wp)
{
    u32 ev = env_air(w, wp, SM_AIR_PROJECT);
    bool end = (ev & (SM_ENV_LANDED | SM_ENV_HIT_WALL | SM_ENV_HIT_CEIL)) ||
               (wp->coll.mask_curr & (SM_COLL_FLOOR | SM_COLL_CEIL | SM_COLL_LWALL | SM_COLL_RWALL));
    if (end) pk_fx(w, wp, SSB64_EFX_DUST_EXPAND_SMALL, 1.0F, 0);
    return end;
}

// ref: wpNessPKFireProcHit (also its proc_setoff): the flame comes up where the spark was heading, and the spark is spent
static bool spark_hit(World *w, Entity *wp)
{
    pillar_make(w, wp);
    return true;
}

// ref: wpNessPKFireProcAbsorb (also its proc_shield): gone in a puff
static bool spark_absorb(World *w, Entity *wp)
{
    pk_fx(w, wp, SSB64_EFX_DUST_EXPAND_SMALL, 1.0F, 0);
    return true;
}

// ref: wpNessPKFireProcHop: off a shield by twice the contact angle, its sprite turned over
static bool spark_hop(World *w, Entity *wp)
{
    (void)w;
    SSB64Weapon *x = ssb64_weapon(wp);
    wp->kin.ch[KIN_SELF] = ssb64_rotate_about(wp->kin.ch[KIN_SELF], x->shield_collide_dir, x->shield_collide_angle * 2);
    ssb64_weapon_vel_set_lr(wp);
    x->rotate.z *= -1.0F;
    return false;
}

// ref: wpNessPKFireProcReflector: the lifetime starts over
static bool spark_reflector(World *w, Entity *wp)
{
    SPV(wp)->lifetime = PKFIRE_LIFETIME;
    ssb64_weapon_reflector_set_lr(w, wp);
    ssb64_weapon_vel_set_lr(wp);
    ssb64_weapon(wp)->rotate.z *= -1.0F;
    return false;
}

const SSB64WeaponDesc kSSB64WeaponPKFire = {
    .kind = SSB64_WP_PKFIRE, .name = "pk_fire",
    .proc_update = spark_update, .proc_map = spark_map, .proc_hit = spark_hit, .proc_shield = spark_absorb,
    .proc_hop = spark_hop, .proc_setoff = spark_hit, .proc_reflector = spark_reflector, .proc_absorb = spark_absorb,
    .stage_end = true,
};

// ref: wpNessPKFireMakeWeapon (WEAPON_FLAG_COLLPROJECT | WEAPON_FLAG_PARENT_FIGHTER); also Kirby's copied PK Fire, which
// has Ness's attributes
void ssb64_ness_pkfire_make(World *w, Entity *e, Vec3 pos, Vec3 vel, f32 angle)
{
    const SSB64Char *kc = ssb64_char(w, e);
    Entity *wp = ssb64_weapon_make_attr(w, e, SSB64_WP_PKFIRE, pos, true, kc->base.kind == 8 ? kc->kirby_attr[SSB64_KATTR_NESS_PKFIRE] : 0);
    if (!wp) return;
    SPV(wp)->lifetime = PKFIRE_LIFETIME;
    wp->kin.ch[KIN_SELF] = vel;
    ssb64_weapon_vel_set_lr(wp);
    ssb64_weapon(wp)->rotate.z = (angle + F_CST_DTOR32(90.0F)) * (f32)wp->posture.facing;
}

// ref: ftNessSpecialNProcAccessory: the script's flag 0 brings the spark out of TopN + (100, 180), along -3.6 degrees at
// 73 on the ground, -38 at 95 in the air; wpNessPKFireMakeWeapon (COLLPROJECT | PARENT_FIGHTER)
void ssb64_ness_n_accessory(World *w, Entity *e)
{
    if (FLAG(e, 0) == 0) return;
    FLAG(e, 0) = 0;
    SSB64Ext *x = ssb64_ext(e);
    Vec3 pos = ssb64_skel_point(&ssb64_char(w, e)->skel, &x->tree, e->pose.bone, e->posture.pos, e->posture.rot,
                                PKFIRE_SPAWN_JOINT, v3(0.0F, 0.0F, 0.0F));
    pos.x += PKFIRE_SPAWN_OFF_X * (f32)LR(e);
    pos.y += PKFIRE_SPAWN_OFF_Y;
    pos.z = 0.0F;
    f32 angle, vel;
    if (e->situation == SM_AIR) {
        angle = PKFIRE_SPARK_ANGLE_AIR;
        vel = PKFIRE_SPARK_VEL_AIR;
    } else {
        angle = PKFIRE_SPARK_ANGLE_GROUND;
        vel = PKFIRE_SPARK_VEL_GROUND;
    }
    ssb64_ness_pkfire_make(w, e, pos, v3(__cosf(angle) * vel * (f32)LR(e), __sinf(angle) * vel, 0.0F), angle);
}

// ref: ftNessSpecialNProcMap / ftNessSpecialAirNProcMap with their SwitchStatus (the spark's accessory goes on)
static void n_map(World *w, Entity *e)
{
    if (ssb64s_map_on_edge(w, e)) return;   // mpCommonProcFighterOnEdge
    ssb64s_set_air(e);
    ssb64_set_status(w, e, NESS_SPECIALAIRN, S64_ANIM_FRAME(e), 1.0F, PF_N);
    ssb64s_clamp_air_x_max(w, e);
    ssb64_ext(e)->proc_accessory = SSB64_PROC_ACCESSORY_NESS_N;
}
static void n_air_map(World *w, Entity *e)
{
    if (!(ssb64_env_air(w, e, 0) & SM_ENV_LANDED)) return;   // mpCommonProcFighterLanding
    ssb64s_set_ground(e);
    ssb64_set_status(w, e, NESS_SPECIALN, S64_ANIM_FRAME(e), 1.0F, PF_N);
    ssb64_ext(e)->proc_accessory = SSB64_PROC_ACCESSORY_NESS_N;
}

// ref: ftNessSpecialNSetStatus / ftNessSpecialAirNSetStatus (+ ftNessSpecialNInitStatusVars)
static void n_set(World *w, Entity *e, s32 status)
{
    ssb64_set_status(w, e, status, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    ssb64_play_anim_events(w, e);
    FLAG(e, 0) = 0;
    ssb64_ext(e)->proc_accessory = SSB64_PROC_ACCESSORY_NESS_N;
}

// --- the table (ref: ftnessstatus.h dFTNessSpecialStatusDescs) -----------------------------------------
#define S(id, name, upd, intr, phys_, map) [id - SSB64_ST_SPECIALSTART] = { name, id, -1, upd, intr, phys_, map }
static const StateDef kNessStates[] = {
    S(NESS_SPECIALLWSTART, "SpecialLwStart", start_update, NULL, phys, start_map),
    S(NESS_SPECIALLWHOLD, "SpecialLwHold", hold_update, NULL, ssb64s_phys_ground_friction, hold_map),
    S(NESS_SPECIALLWHIT, "SpecialLwHit", hit_update, NULL, ssb64s_phys_ground_friction, hit_map),
    S(NESS_SPECIALLWEND, "SpecialLwEnd", ssb64s_anim_end_wait, NULL, ssb64s_phys_ground_friction, end_map),
    S(NESS_SPECIALAIRLWSTART, "SpecialAirLwStart", air_start_update, NULL, air_phys, air_start_map),
    S(NESS_SPECIALAIRLWHOLD, "SpecialAirLwHold", hold_update, NULL, air_phys, air_hold_map),
    S(NESS_SPECIALAIRLWHIT, "SpecialAirLwHit", hit_update, NULL, air_phys, air_hit_map),
    S(NESS_SPECIALAIRLWEND, "SpecialAirLwEnd", ssb64s_anim_end_fall, NULL, air_phys, air_end_map),
    S(NESS_SPECIALHISTART, "SpecialHiStart", hi_start_update, NULL, hi_physics, hi_start_map),
    S(NESS_SPECIALHIHOLD, "SpecialHiHold", hi_hold_update, NULL, ssb64s_phys_ground_friction, hi_hold_map),
    S(NESS_SPECIALHIEND, "SpecialHiEnd", ssb64s_anim_end_wait, NULL, ssb64s_phys_ground_friction, hi_end_map),
    S(NESS_SPECIALHIJIBAKU, "SpecialHiJibaku", hi_jibaku_update, NULL, hi_jibaku_physics, hi_jibaku_map),
    S(NESS_SPECIALAIRHISTART, "SpecialAirHiStart", hi_air_start_update, NULL, hi_air_physics, hi_air_start_map),
    S(NESS_SPECIALAIRHIHOLD, "SpecialAirHiHold", hi_hold_update, NULL, hi_air_physics, hi_air_hold_map),
    S(NESS_SPECIALAIRHIEND, "SpecialAirHiEnd", hi_air_end_update, NULL, hi_air_physics, hi_air_end_map),
    S(NESS_SPECIALAIRHIBOUND, "SpecialAirHiBound", hi_air_bound_update, NULL, ssb64s_phys_air_friction, hi_air_bound_map),
    S(NESS_SPECIALAIRHIJIBAKU, "SpecialAirHiJibaku", hi_jibaku_update, NULL, hi_air_jibaku_physics, hi_air_jibaku_map),
    S(NESS_SPECIALN, "SpecialN", ssb64s_anim_end_wait, NULL, ssb64s_phys_ground_friction, n_map),
    S(NESS_SPECIALAIRN, "SpecialAirN", ssb64s_anim_end_fall, NULL, ssb64s_phys_air_friction, n_air_map),
};

const StateDef *ssb64_ness_state(s32 status)
{
    s32 k = status - SSB64_ST_SPECIALSTART;
    if (k < 0 || k >= SM_ARRAY_COUNT(kNessStates) || !kNessStates[k].name) return NULL;
    return &kNessStates[k];
}

// The common special gates' per-fighter entries (ref: dFTCommonSpecial*StatusList[nFTKindNess]).
bool ssb64_ness_special(World *w, Entity *e, s32 which, bool enter)
{
    switch (which) {
    case SSB64_SPECIAL_LW: if (enter) start_set(w, e); return true;
    case SSB64_SPECIAL_AIR_LW: if (enter) air_start_set(w, e); return true;
    case SSB64_SPECIAL_HI: if (enter) hi_start_set(w, e); return true;
    case SSB64_SPECIAL_AIR_HI: if (enter) hi_air_start_set(w, e); return true;
    case SSB64_SPECIAL_N: if (enter) n_set(w, e, NESS_SPECIALN); return true;
    case SSB64_SPECIAL_AIR_N: if (enter) n_set(w, e, NESS_SPECIALAIRN); return true;
    default: return false;
    }
}
