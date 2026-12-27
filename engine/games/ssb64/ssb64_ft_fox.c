// ssb64_ft_fox.c — Fox's own statuses and weapon: the blaster (special N, ground and air), Firefox
// (special HI: start, hold, travel, end, the floor bound, ground and air), the reflector (special LW:
// start, loop, hit, turn, end, ground and air), and the blaster weapon.
// ref: src/ft/ftchar/ftfox/ftfoxspecialn.c, ftfoxspecialhi.c, ftfoxspeciallw.c, ftfoxstatus.h;
//      src/wp/wpfox/wpfoxblaster.c
//
// The reflector has no jump (or any other) cancel: the loop's only interrupt is the turn
// (ftFoxSpecialLwLoopProcInterrupt), and the release waits out its 18-frame lag
// (FTFOX_REFLECTOR_RELEASE_LAG). Its first frame has a hitbox from the motion script, like any attack.
#include "ssb64_effect.h"
#include "ssb64_env.h"
#include "ssb64_math.h"
#include "ssb64_states.h"
#include "ssb64_weapon.h"

enum {
    FOX_SPECIALN = 225, FOX_SPECIALAIRN = 226,
    FOX_SPECIALHISTART = 227, FOX_SPECIALAIRHISTART = 228, FOX_SPECIALHIHOLD = 229, FOX_SPECIALAIRHIHOLD = 230,
    FOX_SPECIALHI = 231, FOX_SPECIALAIRHI = 232, FOX_SPECIALHIEND = 233, FOX_SPECIALAIRHIEND = 234,
    FOX_SPECIALAIRHIBOUND = 235,
    FOX_SPECIALLWSTART = 236, FOX_SPECIALLWHIT = 237, FOX_SPECIALLWEND = 238, FOX_SPECIALLWLOOP = 239,
    FOX_SPECIALLWTURN = 240, FOX_SPECIALAIRLWSTART = 241, FOX_SPECIALAIRLWHIT = 242, FOX_SPECIALAIRLWEND = 243,
    FOX_SPECIALAIRLWLOOP = 244, FOX_SPECIALAIRLWTURN = 245,
};
#define ATTACK_ID_SPECIALN 18                 // nFTMotionAttackIDSpecialN
#define BLASTER_HOLD_JOINT 17                 // FTFOX_BLASTER_HOLD_JOINT
#define BLASTER_SPAWN_OFF_X 60.0F
#define BLASTER_VEL_X 160.0F                  // WPBLASTER_VEL_X
#define BLASTER_ADD_SCALE_X (16.0F / 3.0F)
#define BLASTER_CLAMP_SCALE_X (160.0F / 3.0F)
// ref: ftfox.h FTFOX_FIREFOX_*
#define FIREFOX_LAUNCH_DELAY 35
#define FIREFOX_GRAVITY_DELAY 15
#define FIREFOX_DECELERATE_DELAY 2
#define FIREFOX_DECELERATE_VEL 3.03571438789F
#define FIREFOX_DECELERATE_END 1.5F
#define FIREFOX_BOUND_ANGLE F_CLC_DTOR32(20.0F)
#define FIREFOX_TRAVEL_TIME 30
#define FIREFOX_VEL 115.0F
#define FIREFOX_ANGLE_STICK_THRESHOLD 45
#define FIREFOX_MODEL_STICK_THRESHOLD 11
#define FIREFOX_AIR_DRIFT 1.0F
#define FIREFOX_LANDING_LAG 0.34F
#define FIREFOX_PASS_TIMER 15            // ftFoxSpecialHiProcPass: platforms are passed through until then
#define FIREFOX_START_GRAVITY 0.5F
#define REFLECTOR_RELEASE_LAG 18
#define REFLECTOR_TURN_FRAMES 4
#define REFLECTOR_GRAVITY_DELAY 4
#define REFLECTOR_GRAVITY 0.8F

#define LR(e) S64_LR(e)
#define FLAG(e, i) S64_FLAG(e, i)

// ref: ftfox.h ftFoxSpecialLwStatusVars (the effect GObj is presentation)
typedef struct FoxLwVars { s32 release_lag, turn_tics, is_release, gravity_delay; } FoxLwVars;
#define LWV(e) S64_VARS(e, FoxLwVars)
// ref: ftfox.h ftFoxSpecialHiStatusVars
typedef struct FoxHiVars { s32 launch_delay, gravity_delay; f32 angle; s32 anim_frames, decelerate_wait, pass_timer; } FoxHiVars;
#define HIV(e) S64_VARS(e, FoxHiVars)

// --- the blaster weapon (ref: wpfoxblaster.c) --------------------------------------------------

// ref: wpFoxBlasterProcUpdate: the bolt stretches to its full length
static bool blaster_update(World *w, Entity *wp)
{
    (void)w;
    SSB64Weapon *x = ssb64_weapon(wp);
    if (x->scale.x < BLASTER_CLAMP_SCALE_X) {
        x->scale.x += BLASTER_ADD_SCALE_X;
        if (x->scale.x > BLASTER_CLAMP_SCALE_X) x->scale.x = BLASTER_CLAMP_SCALE_X;
    }
    return false;
}

// ref: wpFoxBlasterProcMap -> wpMapTestAllCheckCollEnd: any wall, ceiling or floor contact ends it.
static bool blaster_map(World *w, Entity *wp)
{
    u32 ev = env_air(w, wp, SM_AIR_PROJECT);
    bool end = (ev & (SM_ENV_LANDED | SM_ENV_HIT_WALL | SM_ENV_HIT_CEIL)) ||
               (wp->coll.mask_curr & (SM_COLL_FLOOR | SM_COLL_CEIL | SM_COLL_LWALL | SM_COLL_RWALL));
    if (end) ssb64_fx_at(w, wp, SSB64_EFX_FOX_BLASTER_GLOW, wp->posture.pos, 0, 0.0F, 0);
    return end;
}

// ref: wpFoxBlasterProcHit (also its proc_shield, proc_setoff and proc_absorb)
static bool blaster_hit(World *w, Entity *wp)
{
    ssb64_fx_at(w, wp, SSB64_EFX_FOX_BLASTER_GLOW, wp->posture.pos, 0, 0.0F, 0);
    return true;
}

// ref: syVectorRotateAbout3D
Vec3 ssb64_rotate_about(Vec3 v, Vec3 d, f32 angle)
{
    f32 myz = ssb64_sqrtf((d.y * d.y) + (d.z * d.z));
    f32 s = __sinf(angle), c = __cosf(angle);
    f32 rz_, ry_, rx, ry, rz, ix, iz;
    if (myz != 0.0F) {
        rz_ = d.z / myz;
        ry_ = d.y / myz;
        rx = v.x;
        ry = (v.y * rz_) - (v.z * ry_);
        rz = (v.y * ry_) + (v.z * rz_);
    } else {
        rz_ = ry_ = 0.0F;
        rx = v.x;
        ry = v.y;
        rz = v.z;
    }
    iz = (rx * myz) - (rz * d.x);
    ix = (rx * d.x) + (rz * myz);
    rx = (iz * c) - (ry * s);
    ry = (iz * s) + (ry * c);
    iz = (rx * myz) + (ix * d.x);
    ix = (-rx * d.x) + (ix * myz);
    if (myz != 0.0F) return v3(iz, (ry * rz_) + (ix * ry_), (-ry * ry_) + (ix * rz_));
    return v3(iz, ry, ix);
}

// ref: wpFoxBlasterProcHop: turned off the shield by twice the contact angle
static bool blaster_hop(World *w, Entity *wp)
{
    SSB64Weapon *x = ssb64_weapon(wp);
    Vec3 *v = &wp->kin.ch[KIN_SELF];
    *v = ssb64_rotate_about(*v, x->shield_collide_dir, x->shield_collide_angle * 2);
    x->rotate.z = syUtilsArcTan2(v->y, v->x);
    x->scale.x = 1.0F;
    ssb64_fx_at(w, wp, SSB64_EFX_FOX_BLASTER_GLOW, wp->posture.pos, 0, 0.0F, 0);
    return false;
}

// ref: wpFoxBlasterProcReflector
static bool blaster_reflector(World *w, Entity *wp)
{
    SSB64Weapon *x = ssb64_weapon(wp);
    ssb64_weapon_reflector_set_lr(w, wp);
    x->rotate.z = syUtilsArcTan2(wp->kin.ch[KIN_SELF].y, wp->kin.ch[KIN_SELF].x);
    x->scale.x = 1.0F;
    return false;
}

// ref: dWPFoxBlasterWeaponDesc
const SSB64WeaponDesc kSSB64WeaponBlaster = {
    .kind = SSB64_WP_BLASTER, .name = "blaster",
    .proc_update = blaster_update, .proc_map = blaster_map, .proc_hit = blaster_hit, .proc_shield = blaster_hit,
    .proc_hop = blaster_hop, .proc_setoff = blaster_hit, .proc_reflector = blaster_reflector, .proc_absorb = blaster_hit,
    .pierce = false, .stage_end = true,
};

// ref: wpFoxBlasterMakeWeapon
static void blaster_make(World *w, Entity *e, Vec3 pos)
{
    const SSB64Char *kc = ssb64_char(w, e);   // (Kirby's copied blaster: Fox's attributes)
    Entity *wp = ssb64_weapon_make_attr(w, e, SSB64_WP_BLASTER, pos, true, kc->base.kind == 8 ? kc->kirby_attr[SSB64_KATTR_FOX_BLASTER] : 0);
    if (!wp) return;
    Vec3 *v = &wp->kin.ch[KIN_SELF];
    v->x = (f32)wp->posture.facing * BLASTER_VEL_X;
    ssb64_weapon(wp)->rotate.z = syUtilsArcTan2(v->y, v->x);
    ssb64_fx_at(w, wp, SSB64_EFX_FOX_BLASTER_GLOW, pos, 0, 0.0F, 0);   // the muzzle flash
}

void ssb64_fox_blaster_make(World *w, Entity *e, Vec3 pos) { blaster_make(w, e, pos); }   // Kirby's copy

// --- special N: the blaster (ref: ftfoxspecialn.c) ----------------------------------------------

static void specialn_set(World *w, Entity *e);
static void specialairn_set(World *w, Entity *e);

// ref: ftFoxSpecialNProcUpdate: the shot leaves the gun (joint 17) when the script says so
static void specialn_update(World *w, Entity *e)
{
    if (FLAG(e, 0) != 0) {
        FLAG(e, 0) = 0;
        SSB64Ext *x = ssb64_ext(e);
        const SSB64Char *c = ssb64_char(w, e);
        Vec3 pos = ssb64_skel_point(&c->skel, &x->tree, e->pose.bone, e->posture.pos, e->posture.rot, BLASTER_HOLD_JOINT,
                                    v3(BLASTER_SPAWN_OFF_X, 0.0F, 0.0F));
        blaster_make(w, e, pos);
    }
    if (S64_ANIM_FRAME(e) <= 0.0F) ssb64s_wait_or_fall(w, e);
}

// ref: ftFoxSpecialNProcInterrupt: B again once the script allows it fires again (a new move instance)
static void specialn_interrupt(World *w, Entity *e)
{
    if ((FLAG(e, 1) != 0) && (e->input.tap & SM_BTN_B)) {
        if (e->situation == SM_AIR) specialairn_set(w, e);
        else specialn_set(w, e);
        ssb64_set_motion_id(w, e, ATTACK_ID_SPECIALN);
    }
}

static void specialn_init(Entity *e) { FLAG(e, 0) = FLAG(e, 1) = 0; }

static void specialn_set(World *w, Entity *e)
{
    ssb64_set_status(w, e, FOX_SPECIALN, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    ssb64_play_anim_events(w, e);
    specialn_init(e);
}

static void specialairn_set(World *w, Entity *e)
{
    ssb64_set_status(w, e, FOX_SPECIALAIRN, 0.0F, 1.0F, SSB64_PRESERVE_FASTFALL);
    ssb64_play_anim_events(w, e);
    specialn_init(e);
}

// ref: mpCommonProcFighterWaitOrLanding
static void map_wait_or_landing(World *w, Entity *e)
{
    if (ssb64_env_air(w, e, 0) & SM_ENV_LANDED) ssb64s_wait_or_landing(w, e);
}

// --- special HI: Firefox (ref: ftfoxspecialhi.c) ----------------------------------------------------

static void hi_hold_set(World *w, Entity *e);
static void hi_air_hold_set(World *w, Entity *e);
static void hi_decide_set(World *w, Entity *e);
static void hi_air_set_from_ground(World *w, Entity *e);
static void hi_air_set(World *w, Entity *e);
static void hi_end_set(World *w, Entity *e);
static void hi_air_end_set(World *w, Entity *e);
static void hi_air_bound_set(World *w, Entity *e);

static s32 stick_sum(const Entity *e) { return s64_iabs(S64_STICK_X(e)) + s64_iabs(S64_STICK_Y(e)); }
static void set_stick_lr(Entity *e) { LR(e) = (S64_STICK_X(e) >= 0) ? +1 : -1; }   // ftParamSetStickLR

// ref: syVectorAngleDiff3D
f32 ssb64_vec_angle_diff(Vec3 a, Vec3 b)
{
    f32 mag = ssb64_sqrtf(a.x * a.x + a.y * a.y + a.z * a.z) * ssb64_sqrtf(b.x * b.x + b.y * b.y + b.z * b.z);
    if (mag == 0.0F) return 0.0F;
    f32 c = (a.x * b.x + a.y * b.y + a.z * b.z) / mag;
    if (c > 1.0F) c = 1.0F;
    if (c < -1.0F) c = -1.0F;
    return syUtilsArcCos(c);
}

// ref: lbCommonCheckAdjustSim2D: a velocity meeting a surface within `angle` of running along it is
// turned along it, its speed kept. lbCommonSim2D divides the dot product by the *sum* of the two
// magnitudes, as the game does.
static bool adjust_sim2d(Vec3 *a, Vec2 b, f32 angle)
{
    f32 ma = ssb64_sqrtf(a->x * a->x + a->y * a->y), mb = ssb64_sqrtf(b.x * b.x + b.y * b.y);
    f32 sim = (b.x * a->x + b.y * a->y) / (ma + mb);
    if ((sim <= 0.0F) && (sim >= __cosf(angle + F_CST_DTOR32(90.0F)))) {
        f32 orient = ((b.x * a->y) - (b.y * a->x)) < 0.0F ? -1.0F : 1.0F;
        f32 mag = ma * orient;
        a->x = -b.y * mag;
        a->y = b.x * mag;
        return true;
    }
    return false;
}

// ref: ftFoxSpecialHiUpdateModelPitch: the body (joint 4) pitches along the flight
static void hi_model_pitch(Entity *e)
{
    e->pose.bone[SSB64_JOINT_COMMON].r[0] =
        (syUtilsArcTan2(S64_VEL_AIR(e).x, S64_VEL_AIR(e).y) * (f32)LR(e)) - F_CST_DTOR32(90.0F);
}

// ref: ftFoxSpecialHiStartProcUpdate / ftFoxSpecialAirHiStartProcUpdate
static void hi_start_update(World *w, Entity *e) { if (S64_ANIM_FRAME(e) <= 0.0F) hi_hold_set(w, e); }
static void hi_air_start_update(World *w, Entity *e) { if (S64_ANIM_FRAME(e) <= 0.0F) hi_air_hold_set(w, e); }

// ref: ftFoxSpecialAirHiStartProcPhysics (also the air hold's): a hover, then a light fall
static void hi_air_start_physics(World *w, Entity *e)
{
    FoxHiVars *v = HIV(e);
    if (v->gravity_delay != 0) v->gravity_delay--;
    else ssb64s_gravity(e, FIREFOX_START_GRAVITY, ATTR(w, e, tvel_base));
    if (!ssb64s_air_x_dec(e, ATTR(w, e, air_speed_max_x))) ssb64s_air_x_friction(e, ATTR(w, e, air_friction));
}

// ref: ftFoxSpecialHiStartSwitchStatusAir / ftFoxSpecialAirHiStartSwitchStatusGround
static void hi_start_to_air(World *w, Entity *e)
{
    ssb64s_set_air(e);
    ssb64_set_status(w, e, FOX_SPECIALAIRHISTART, S64_ANIM_FRAME(e), 1.0F, SSB64_PRESERVE_COLANIM);
    ssb64s_clamp_air_x_max(w, e);
}
static void hi_start_to_ground(World *w, Entity *e)
{
    ssb64s_set_ground(e);
    ssb64_set_status(w, e, FOX_SPECIALHISTART, S64_ANIM_FRAME(e), 1.0F, SSB64_PRESERVE_COLANIM);
}

// ref: ftFoxSpecialHiStartProcMap (mpCommonProcFighterOnFloor) / ftFoxSpecialAirHiStartProcMap (mpCommonProcFighterLanding)
static void hi_start_map(World *w, Entity *e) { if (!ssb64_env_ground(w, e, SM_EDGE_RUN_OFF)) hi_start_to_air(w, e); }
static void hi_air_start_map(World *w, Entity *e) { if (ssb64_env_air(w, e, 0) & SM_ENV_LANDED) hi_start_to_ground(w, e); }

// ref: ftFoxSpecialHiHoldProcUpdate: after the launch delay Fox takes off
static void hi_hold_update(World *w, Entity *e)
{
    if (--HIV(e)->launch_delay == 0) {
        if (e->situation == SM_AIR) hi_air_set_from_ground(w, e);
        else hi_decide_set(w, e);
    }
}

// ref: ftFoxSpecialHiHoldSwitchStatusAir / ftFoxSpecialAirHiHoldSwitchStatusGround (PRESERVE_RUMBLE: none here)
static void hi_hold_map(World *w, Entity *e)
{
    if (!ssb64_env_ground(w, e, SM_EDGE_RUN_OFF)) {
        ssb64s_set_air(e);
        ssb64_set_status(w, e, FOX_SPECIALAIRHIHOLD, S64_ANIM_FRAME(e), 1.0F, SSB64_PRESERVE_COLANIM);
        ssb64s_clamp_air_x_max(w, e);
    }
}
static void hi_air_hold_map(World *w, Entity *e)
{
    if (ssb64_env_air(w, e, 0) & SM_ENV_LANDED) {
        ssb64s_set_ground(e);
        ssb64_set_status(w, e, FOX_SPECIALHIHOLD, S64_ANIM_FRAME(e), 1.0F, SSB64_PRESERVE_COLANIM);
    }
}

// ref: ftFoxSpecialHiHoldSetStatus / ftFoxSpecialAirHiHoldSetStatus (+ ftFoxSpecialHiHoldInitStatusVars)
static void hi_hold_set(World *w, Entity *e)
{
    ssb64_set_status(w, e, FOX_SPECIALHIHOLD, 0.0F, 1.0F, SSB64_PRESERVE_COLANIM);
    ssb64_play_anim_events(w, e);
    HIV(e)->launch_delay = FIREFOX_LAUNCH_DELAY;
}
static void hi_air_hold_set(World *w, Entity *e)
{
    ssb64_set_status(w, e, FOX_SPECIALAIRHIHOLD, 0.0F, 1.0F, SSB64_PRESERVE_COLANIM);
    ssb64_play_anim_events(w, e);
    HIV(e)->launch_delay = FIREFOX_LAUNCH_DELAY;
}

// ref: ftFoxSpecialHiProcUpdate: the flight lasts its travel time
static void hi_update(World *w, Entity *e)
{
    if (--HIV(e)->anim_frames == 0) {
        if (e->situation == SM_AIR) hi_air_end_set(w, e);
        else hi_end_set(w, e);
    }
}

// ref: ftFoxSpecialHiProcPhysics: along the ground, slowing after a couple of frames
static void hi_physics(World *w, Entity *e)
{
    (void)w;
    if (++HIV(e)->decelerate_wait >= FIREFOX_DECELERATE_DELAY) ssb64s_ground_friction(e, FIREFOX_DECELERATE_VEL);
    ssb64s_ground_transfer_air(e);
}

// ref: ftFoxSpecialAirHiProcPhysics: along the launch angle, slowing the same way
static void hi_air_physics(World *w, Entity *e)
{
    (void)w;
    FoxHiVars *v = HIV(e);
    if (++v->decelerate_wait >= FIREFOX_DECELERATE_DELAY) {
        S64_VEL_AIR(e).x -= (FIREFOX_DECELERATE_VEL * __cosf(v->angle) * (f32)LR(e));
        S64_VEL_AIR(e).y -= (FIREFOX_DECELERATE_VEL * __sinf(v->angle));
    }
    hi_model_pitch(e);
}

// ref: ftFoxSpecialHiProcMap: running off the floor carries on in the air
static void hi_map(World *w, Entity *e)
{
    FoxHiVars *v = HIV(e);
    v->pass_timer++;
    if (!ssb64_env_ground(w, e, SM_EDGE_RUN_OFF)) hi_air_set(w, e);
    else v->angle = syUtilsArcTan2(-e->coll.floor_normal.x * (f32)LR(e), e->coll.floor_normal.y);
}

// ref: ftFoxSpecialAirHiProcMap: a surface met nearly along the flight turns it (keeping its speed);
// a floor met head-on bounds (SpecialAirHiBound), one met at a shallower angle ends it on the ground.
// Platforms are passed through for the first 15 frames (ftFoxSpecialHiProcPass).
static void hi_air_map(World *w, Entity *e)
{
    FoxHiVars *v = HIV(e);
    CollState *c = &e->coll;
    v->pass_timer++;
    u32 ev = ssb64_env_air(w, e, (v->pass_timer < FIREFOX_PASS_TIMER) ? SM_AIR_DROP_PASS : 0);
    Vec3 *vel = &S64_VEL_AIR(e);
    if (ev & SM_ENV_LANDED) {
        u32 mask = (c->mask_prev ^ c->mask_curr) & c->mask_curr & SM_COLL_FLOOR;
        if (!(mask & SM_COLL_FLOOR) || !adjust_sim2d(vel, c->floor_normal, FIREFOX_BOUND_ANGLE)) {
            if (ssb64_vec_angle_diff(v3(c->floor_normal.x, c->floor_normal.y, 0.0F), *vel) > F_CST_DTOR32(110.0F))
                hi_air_bound_set(w, e);
            else hi_end_set(w, e);
            return;
        }
    } else {
        u32 mask = (c->mask_prev ^ c->mask_curr) & c->mask_curr & (SM_COLL_CEIL | SM_COLL_RWALL | SM_COLL_LWALL);
        bool turned;
        if (mask & SM_COLL_CEIL) turned = adjust_sim2d(vel, c->ceil_normal, FIREFOX_BOUND_ANGLE);
        else if (mask & SM_COLL_LWALL) turned = adjust_sim2d(vel, c->lwall_normal, FIREFOX_BOUND_ANGLE);
        else turned = (mask & SM_COLL_RWALL) && adjust_sim2d(vel, c->rwall_normal, FIREFOX_BOUND_ANGLE);
        if (!turned) return;
    }
    // coll_end: Fox faces along the new flight
    LR(e) = (vel->x >= 0.0F) ? +1 : -1;
    e->posture.rot.y = (f32)LR(e) * F_CST_DTOR32(90.0F);
    v->angle = syUtilsArcTan2(vel->y, vel->x * (f32)LR(e));
    hi_model_pitch(e);
}

// ref: ftFoxSpecialAirHiSetStatus: off the floor's end mid-flight
static void hi_air_set(World *w, Entity *e)
{
    ssb64s_set_air(e);
    ssb64_set_status(w, e, FOX_SPECIALAIRHI, S64_ANIM_FRAME(e), 1.0F, SSB64_PRESERVE_COLANIM);
    e->fighter.jumps_used = ATTR(w, e, jumps_max);
}

// ref: ftFoxSpecialHiInitStatusVars
static void hi_init_vars(Entity *e)
{
    FoxHiVars *v = HIV(e);
    v->anim_frames = FIREFOX_TRAVEL_TIME;
    v->decelerate_wait = 0;
    v->pass_timer = 0;
}

// ref: ftFoxSpecialHiDecideSetStatus: on the ground, a stick held at 90 degrees or more from the
// floor's normal flies along the ground (not from a platform); anything else takes off
static void hi_decide_set(World *w, Entity *e)
{
    if ((stick_sum(e) >= FIREFOX_ANGLE_STICK_THRESHOLD) && !(e->coll.floor_flags & SM_SURF_PASS)) {
        Vec3 a = v3((f32)S64_STICK_X(e), (f32)S64_STICK_Y(e), 0.0F);
        if (!(ssb64_vec_angle_diff(v3(e->coll.floor_normal.x, e->coll.floor_normal.y, 0.0F), a) < F_CST_DTOR32(90.0F))) {
            set_stick_lr(e);
            ssb64_set_status(w, e, FOX_SPECIALHI, 0.0F, 1.0F, SSB64_PRESERVE_COLANIM);
            hi_init_vars(e);
            S64_VEL_GROUND(e).x = FIREFOX_VEL;
            HIV(e)->angle = syUtilsArcTan2(-e->coll.floor_normal.x * (f32)LR(e), e->coll.floor_normal.y);
            return;
        }
    }
    ssb64s_set_air(e);
    hi_air_set_from_ground(w, e);
}

// ref: ftFoxSpecialAirHiSetStatusFromGround: the launch along the stick (straight up without one)
static void hi_air_set_from_ground(World *w, Entity *e)
{
    FoxHiVars *v = HIV(e);
    if (stick_sum(e) >= FIREFOX_ANGLE_STICK_THRESHOLD) {
        if (s64_iabs(S64_STICK_X(e)) >= FIREFOX_MODEL_STICK_THRESHOLD) set_stick_lr(e);
        v->angle = syUtilsArcTan2((f32)S64_STICK_Y(e), (f32)(S64_STICK_X(e) * LR(e)));
    } else v->angle = F_CST_DTOR32(90.0F);
    ssb64_set_status(w, e, FOX_SPECIALAIRHI, 0.0F, 1.0F, SSB64_PRESERVE_COLANIM);
    hi_init_vars(e);
    S64_VEL_AIR(e).x = (__cosf(v->angle) * FIREFOX_VEL * (f32)LR(e));
    S64_VEL_AIR(e).y = (__sinf(v->angle) * FIREFOX_VEL);
    hi_model_pitch(e);
    e->fighter.jumps_used = ATTR(w, e, jumps_max);
}

// ref: ftFoxSpecialAirHiEndProcUpdate: helpless after the end
static void hi_air_end_update(World *w, Entity *e)
{
    if (S64_ANIM_FRAME(e) <= 0.0F)
        ssb64_fallspecial_set(w, e, FIREFOX_AIR_DRIFT, true, false, FIREFOX_LANDING_LAG, true);
}

// ref: ftFoxSpecialHiEndProcPhysics
static void hi_end_physics(World *w, Entity *e)
{
    (void)w;
    ssb64s_ground_friction(e, FIREFOX_DECELERATE_END);
    ssb64s_ground_transfer_air(e);
}

// ref: ftFoxSpecialAirHiEndProcMap (mpCommonProcFighterCliff -> ftFoxSpecialAirHiEndSwitchStatusGround)
static void hi_air_end_map(World *w, Entity *e)
{
    u32 ev = ssb64_env_air(w, e, ssb64s_cliff_flag(e));
    if (ev & SM_ENV_CLIFF) ssb64s_cliffcatch_set(w, e);
    else if (ev & SM_ENV_LANDED) {
        ssb64s_set_ground(e);
        ssb64_set_status(w, e, FOX_SPECIALHIEND, S64_ANIM_FRAME(e), 1.0F, SSB64_PRESERVE_COLANIM);
    }
}

// ref: ftFoxSpecialHiEndSetStatus / ftFoxSpecialAirHiEndSetStatus
static void hi_end_set(World *w, Entity *e)
{
    if (e->situation == SM_AIR) ssb64s_set_ground(e);
    ssb64_set_status(w, e, FOX_SPECIALHIEND, 0.0F, 1.0F, SSB64_PRESERVE_COLANIM);
}
static void hi_air_end_set(World *w, Entity *e) { ssb64_set_status(w, e, FOX_SPECIALAIRHIEND, 0.0F, 1.0F, SSB64_PRESERVE_COLANIM); }

// ref: ftFoxSpecialAirHiBoundProcUpdate: the script's flag 1 lets an airborne bound go helpless early
static void hi_bound_update(World *w, Entity *e)
{
    if ((FLAG(e, 1) != 0) && (e->situation == SM_AIR))
        ssb64_fallspecial_set(w, e, FIREFOX_AIR_DRIFT, true, false, FIREFOX_LANDING_LAG, true);
    else if (S64_ANIM_FRAME(e) <= 0.0F) {
        if (e->situation == SM_AIR) ssb64_fallspecial_set(w, e, FIREFOX_AIR_DRIFT, true, false, FIREFOX_LANDING_LAG, true);
        else ssb64s_wait_set(w, e);
    }
}

// ref: ftFoxSpecialAirHiBoundProcPhysics: in the air the motion's TransN carries it (ftPhysicsApplyAirVelTransNYZ)
static void hi_bound_physics(World *w, Entity *e)
{
    if (e->situation == SM_AIR) {
        SSB64Ext *x = ssb64_ext(e);
        f32 scale = e->posture.scale;
        f32 az = (x->transn.z - x->anim_vel.z) * (f32)LR(e) * scale;
        f32 ay = (x->transn.y - x->anim_vel.y) * scale;
        S64_VEL_AIR(e).y = (az * __sinf(x->transn_rot_z)) + (ay * __cosf(x->transn_rot_z));
        S64_VEL_AIR(e).z = (x->transn.x - x->anim_vel.x) * -(f32)LR(e) * scale;
        if (!ssb64s_air_x_dec(e, ATTR(w, e, air_speed_max_x))) ssb64s_air_x_friction(e, ATTR(w, e, air_friction));
    } else ssb64s_phys_ground_friction(w, e);
}

// ref: ftFoxSpecialAirHiBoundProcMap
static void hi_bound_map(World *w, Entity *e)
{
    if (e->situation == SM_AIR) {
        u32 ev = ssb64_env_air(w, e, ssb64s_cliff_flag(e));
        if (ev & SM_ENV_CLIFF) ssb64s_cliffcatch_set(w, e);
        else if (ev & SM_ENV_LANDED) ssb64s_set_ground(e);
    } else ssb64s_map_fall_on_ground_break(w, e);
}

// ref: ftFoxSpecialAirHiBoundSetStatus
static void hi_air_bound_set(World *w, Entity *e)
{
    ssb64_set_status(w, e, FOX_SPECIALAIRHIBOUND, 0.0F, 1.0F, SSB64_PRESERVE_COLANIM);
    FLAG(e, 1) = 0;
}

// ref: ftFoxSpecialHiStartSetStatus: the ground speed halves
static void hi_start_set(World *w, Entity *e)
{
    ssb64_set_status(w, e, FOX_SPECIALHISTART, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    ssb64_play_anim_events(w, e);
    HIV(e)->gravity_delay = FIREFOX_GRAVITY_DELAY;
    S64_VEL_GROUND(e).x /= 2;
}

// ref: ftFoxSpecialAirHiStartSetStatus: the fall stops and the drift halves
static void hi_air_start_set(World *w, Entity *e)
{
    ssb64_set_status(w, e, FOX_SPECIALAIRHISTART, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    ssb64_play_anim_events(w, e);
    HIV(e)->gravity_delay = FIREFOX_GRAVITY_DELAY;
    S64_VEL_AIR(e).y = 0.0F;
    S64_VEL_AIR(e).x /= 2;
}

// --- special LW: the reflector (ref: ftfoxspeciallw.c) -------------------------------------------

// ref: ftFoxSpecialLwUpdateEffect: the script's flag 2 sets the reflector effect's animation (SSB64_EV_EFX_STATE)
static void lw_update_effect(World *w, Entity *e)
{
    if (FLAG(e, 2) == 4) return;
    ssb64_fx_state(w, e, SSB64_EFX_FOX_REFLECTOR, (u32)FLAG(e, 2));
    FLAG(e, 2) = 4;
}
static void lw_check_release(Entity *e) { if (!(e->input.hold & SM_BTN_B)) LWV(e)->is_release = 1; }
static void lw_dec_release_lag(Entity *e) { if (LWV(e)->release_lag != 0) LWV(e)->release_lag--; }

static void lw_loop_set(World *w, Entity *e);
static void lw_end_set(World *w, Entity *e);

// ref: ftFoxSpecialLwStartProcUpdate
static void lw_start_update(World *w, Entity *e)
{
    lw_update_effect(w, e);
    lw_check_release(e);
    if (S64_ANIM_FRAME(e) <= 0.0F) lw_loop_set(w, e);
}

// ref: ftFoxSpecialAirLwCommonProcPhysics: a few frames' hover, then a light fall
static void lw_air_physics(World *w, Entity *e)
{
    FoxLwVars *v = LWV(e);
    if (v->gravity_delay != 0) v->gravity_delay--;
    else ssb64s_gravity(e, REFLECTOR_GRAVITY, ATTR(w, e, tvel_base));
    if (!ssb64s_air_x_dec(e, ATTR(w, e, air_speed_max_x))) ssb64s_air_x_friction(e, ATTR(w, e, air_friction));
}

// ref: ftFoxSpecialLwLoopProcUpdate
static void lw_loop_update(World *w, Entity *e)
{
    lw_update_effect(w, e);
    lw_check_release(e);
    lw_dec_release_lag(e);
    if ((LWV(e)->release_lag <= 0) && LWV(e)->is_release) lw_end_set(w, e);
}

static void lw_turn_set(World *w, Entity *e);

// ref: ftFoxSpecialLwLoopProcInterrupt -> ftFoxSpecialLwTurnCheckInterruptLoop (ftCommonTurnCheckInputSuccess)
static void lw_loop_interrupt(World *w, Entity *e)
{
    if ((S64_STICK_X(e) * LR(e)) <= -20) lw_turn_set(w, e);
}

// ref: ftFoxSpecialLwLoopSetStatus / ftFoxSpecialAirLwLoopSetStatus (+ SetReflectFlag)
static void lw_loop_set(World *w, Entity *e)
{
    ssb64_set_status(w, e, e->situation == SM_GROUND ? FOX_SPECIALLWLOOP : FOX_SPECIALAIRLWLOOP, 0.0F, 1.0F,
                     SSB64_PRESERVE_EFFECT | SSB64_PRESERVE_COLANIM);
    ssb64_reflector_on(w, e);
}

// ref: ftFoxSpecialLwHitDecideSetStatus
static void lw_hit_decide(World *w, Entity *e)
{
    if ((LWV(e)->release_lag <= 0) && LWV(e)->is_release) lw_end_set(w, e);
    else lw_loop_set(w, e);
}

// ref: ftFoxSpecialLwHitProcUpdate
static void lw_hit_update(World *w, Entity *e)
{
    lw_update_effect(w, e);
    lw_check_release(e);
    lw_dec_release_lag(e);
    if (S64_ANIM_FRAME(e) <= 0.0F) lw_hit_decide(w, e);
}

// ref: ftFoxSpecialLwHitSetStatus: Fox turns toward what he reflected
void ssb64_fox_speciallw_hit_set(World *w, Entity *e)
{
    LR(e) = ssb64_ext(e)->reflect_lr;
    ssb64_set_status(w, e, e->situation == SM_GROUND ? FOX_SPECIALLWHIT : FOX_SPECIALAIRLWHIT, 0.0F, 1.0F,
                     SSB64_PRESERVE_EFFECT | SSB64_PRESERVE_COLANIM);
    ssb64_reflector_on(w, e);
}

// ref: ftFoxSpecialLwTurnDecTurnFrames: TopN turns 45 degrees a frame; the facing flips on the first
static void lw_turn_dec(Entity *e)
{
    FoxLwVars *v = LWV(e);
    v->turn_tics--;
    if ((FLAG(e, 1) == 0) && (v->turn_tics <= REFLECTOR_TURN_FRAMES)) {
        FLAG(e, 1) = 1;
        LR(e) = -LR(e);
    }
    e->posture.rot.y += F_CLC_DTOR32(-(180.0F / (f32)REFLECTOR_TURN_FRAMES));
}

// ref: ftFoxSpecialLwTurnProcUpdate
static void lw_turn_update(World *w, Entity *e)
{
    lw_update_effect(w, e);
    lw_check_release(e);
    lw_dec_release_lag(e);
    lw_turn_dec(e);
    if (LWV(e)->turn_tics <= 0) lw_hit_decide(w, e);
}

// ref: ftFoxSpecialLwTurnSetStatus / ftFox_SpecialAirLwTurn_SetStatus + ftFoxSpecialLwTurnInitStatusVars
static void lw_turn_set(World *w, Entity *e)
{
    ssb64_set_status(w, e, e->situation == SM_GROUND ? FOX_SPECIALLWTURN : FOX_SPECIALAIRLWTURN, 0.0F, 1.0F,
                     SSB64_PRESERVE_EFFECT | SSB64_PRESERVE_COLANIM);
    ssb64_reflector_on(w, e);
    LWV(e)->turn_tics = REFLECTOR_TURN_FRAMES;
    FLAG(e, 1) = 0;
    lw_turn_dec(e);
}

// ref: ftFoxSpecialLwEndProcUpdate
static void lw_end_update(World *w, Entity *e)
{
    lw_update_effect(w, e);
    if (S64_ANIM_FRAME(e) <= 0.0F) {
        ssb64_fx_stop(w, e, SSB64_EFX_NONE);   // ftParamProcStopEffect
        ssb64s_wait_or_fall(w, e);
    }
}

// ref: ftFoxSpecialLwEndSetStatus / ftFoxSpecialAirLwEndSetStatus
static void lw_end_set(World *w, Entity *e)
{
    ssb64_set_status(w, e, e->situation == SM_GROUND ? FOX_SPECIALLWEND : FOX_SPECIALAIRLWEND, 0.0F, 1.0F,
                     SSB64_PRESERVE_EFFECT | SSB64_PRESERVE_COLANIM);
}

// ref: ftFoxSpecialLwStartInitStatusVars: the reflector's volume is chosen now, turned on in the loop
static void lw_start_init(World *w, Entity *e)
{
    FoxLwVars *v = LWV(e);
    v->release_lag = REFLECTOR_RELEASE_LAG;
    v->is_release = 0;
    FLAG(e, 2) = 4;
    v->gravity_delay = REFLECTOR_GRAVITY_DELAY;
    ssb64_fx_attach(w, e, SSB64_EFX_FOX_REFLECTOR, v3(0.0F, 0.0F, 0.0F), 0, 0.0F);   // efManagerFoxReflectorMakeEffect
    ssb64_ext(e)->special_coll = ssb64_char(w, e)->special_coll;
}

// ref: ftFoxSpecialLwStartSetStatus
static void lw_start_set(World *w, Entity *e)
{
    ssb64_set_status(w, e, FOX_SPECIALLWSTART, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    ssb64_play_anim_events(w, e);
    lw_start_init(w, e);
}

// ref: ftFoxSpecialAirLwStartSetStatus: the fall stops and the drift halves
static void lw_air_start_set(World *w, Entity *e)
{
    ssb64_set_status(w, e, FOX_SPECIALAIRLWSTART, 0.0F, 1.0F, SSB64_PRESERVE_NONE);
    ssb64_play_anim_events(w, e);
    lw_start_init(w, e);
    S64_VEL_AIR(e).y = 0.0F;
    S64_VEL_AIR(e).x /= 2;
}

// --- the table (ref: ftfoxstatus.h dFTFoxSpecialStatusDescs) ---------------------------------------
#define S(id, name, upd, intr, phys, map) [id - SSB64_ST_SPECIALSTART] = { name, id, -1, upd, intr, phys, map }
static const StateDef kFoxStates[] = {
    S(FOX_SPECIALN, "SpecialN", specialn_update, specialn_interrupt, ssb64s_phys_ground_friction, ssb64s_map_fall_on_edge_break),
    S(FOX_SPECIALAIRN, "SpecialAirN", specialn_update, specialn_interrupt, ssb64s_phys_air_drift, map_wait_or_landing),
    S(FOX_SPECIALHISTART, "SpecialHiStart", hi_start_update, NULL, ssb64s_phys_ground_friction, hi_start_map),
    S(FOX_SPECIALAIRHISTART, "SpecialAirHiStart", hi_air_start_update, NULL, hi_air_start_physics, hi_air_start_map),
    S(FOX_SPECIALHIHOLD, "SpecialHiHold", hi_hold_update, NULL, ssb64s_phys_ground_friction, hi_hold_map),
    S(FOX_SPECIALAIRHIHOLD, "SpecialAirHiHold", hi_hold_update, NULL, hi_air_start_physics, hi_air_hold_map),
    S(FOX_SPECIALHI, "SpecialHi", hi_update, NULL, hi_physics, hi_map),
    S(FOX_SPECIALAIRHI, "SpecialAirHi", hi_update, NULL, hi_air_physics, hi_air_map),
    S(FOX_SPECIALHIEND, "SpecialHiEnd", ssb64s_anim_end_wait, NULL, hi_end_physics, ssb64s_map_fall_on_ground_break),
    S(FOX_SPECIALAIRHIEND, "SpecialAirHiEnd", hi_air_end_update, NULL, ssb64s_phys_air_drift, hi_air_end_map),
    S(FOX_SPECIALAIRHIBOUND, "SpecialAirHiBound", hi_bound_update, NULL, hi_bound_physics, hi_bound_map),
    S(FOX_SPECIALLWSTART, "SpecialLwStart", lw_start_update, NULL, ssb64s_phys_ground_friction, ssb64s_map_fall_on_edge_break),
    S(FOX_SPECIALLWHIT, "SpecialLwHit", lw_hit_update, NULL, ssb64s_phys_ground_friction, ssb64s_map_fall_on_edge_break),
    S(FOX_SPECIALLWEND, "SpecialLwEnd", lw_end_update, NULL, ssb64s_phys_ground_friction, ssb64s_map_fall_on_edge_break),
    S(FOX_SPECIALLWLOOP, "SpecialLwLoop", lw_loop_update, lw_loop_interrupt, ssb64s_phys_ground_friction, ssb64s_map_fall_on_edge_break),
    S(FOX_SPECIALLWTURN, "SpecialLwTurn", lw_turn_update, NULL, ssb64s_phys_ground_friction, ssb64s_map_fall_on_edge_break),
    S(FOX_SPECIALAIRLWSTART, "SpecialAirLwStart", lw_start_update, NULL, lw_air_physics, map_wait_or_landing),
    S(FOX_SPECIALAIRLWHIT, "SpecialAirLwHit", lw_hit_update, NULL, lw_air_physics, map_wait_or_landing),
    S(FOX_SPECIALAIRLWEND, "SpecialAirLwEnd", lw_end_update, NULL, lw_air_physics, map_wait_or_landing),
    S(FOX_SPECIALAIRLWLOOP, "SpecialAirLwLoop", lw_loop_update, lw_loop_interrupt, lw_air_physics, map_wait_or_landing),
    S(FOX_SPECIALAIRLWTURN, "SpecialAirLwTurn", lw_turn_update, NULL, lw_air_physics, map_wait_or_landing),
};

const StateDef *ssb64_fox_state(s32 status)
{
    s32 k = status - SSB64_ST_SPECIALSTART;
    if (k < 0 || k >= SM_ARRAY_COUNT(kFoxStates) || !kFoxStates[k].name) return NULL;
    return &kFoxStates[k];
}

// The common special gates' per-fighter entries (ref: dFTCommonSpecial*StatusList[nFTKindFox]).
bool ssb64_fox_special(World *w, Entity *e, s32 which, bool enter)
{
    switch (which) {
    case SSB64_SPECIAL_N: if (enter) specialn_set(w, e); return true;
    case SSB64_SPECIAL_AIR_N: if (enter) specialairn_set(w, e); return true;
    case SSB64_SPECIAL_HI: if (enter) hi_start_set(w, e); return true;
    case SSB64_SPECIAL_AIR_HI: if (enter) hi_air_start_set(w, e); return true;
    case SSB64_SPECIAL_LW: if (enter) lw_start_set(w, e); return true;
    case SSB64_SPECIAL_AIR_LW: if (enter) lw_air_start_set(w, e); return true;
    default: return false;
    }
}
