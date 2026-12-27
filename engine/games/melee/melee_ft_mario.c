// melee_ft_mario.c — the Mario family's own code (ref: melee src/melee/ft/kinds/ftMario; Dr. Mario runs the same,
// ftDrMario/ftdrmario.c; Luigi's files, ftLuigi/, are the same code with their own attributes and, for the
// neutral and up specials, the same states):
//   - neutral B (ftmariospecialn.c): the Fireball (itmariofireball.c, It_Kind_Mario_Fire) / Megavitamin
//     (itdrmariopill.c, It_Kind_DrMario_Vitamin, its colour drawn by ftMr_SpecialN_VitaminRandom) / Luigi's
//     Fireball (itluigifireball.c, It_Kind_Luigi_Fire, ftluigispecialn.c): the hand's bone spawns it when the
//     script's throw flag 0 says so, and it flies with the item's own gravity, bouncing off surfaces;
//   - side B (ftmariospecials.c): the Cape / Super Sheet — its reflector (ftColl_CreateReflectHit with the
//     attributes' cape_reflection), its once-per-airtime lift, and its hit's cape element, which turns the
//     fighter it hits (melee_damage.c cape_turn, melee_hit.c cape_turn_tick). Luigi's side B is the Green
//     Missile (ftluigispecials.c): a charge stored while B is held (a smash input starts it), the launch,
//     the 1-in-8 misfire (HSD_Randi(x44)), the flight that ends on a hit, a wall or the floor;
//   - up B (ftmariospecialhi.c / ftluigispecialhi.c): the Super Jump Punch, its script's multi-hit; the stick
//     turns the climb at the start and the facing at the script's turn frame;
//   - down B (ftmariospeciallw.c / ftluigispeciallw.c): the Mario Tornado / Luigi Cyclone, which rises on
//     B taps while it spins (and once per airtime: x2234 / x222C).
// The cape item (itmariocape.c, It_Kind_Mario_Cape / DrMario_Sheet) is presentation: it only takes its
// item serial; its hitlag freeze and removal callbacks are presentation too. So are the fireball's and the
// missile's effects (efSync_Spawn / efAsync_Spawn), their sounds and the cyclone's spin model.
#include "melee_effect.h"
#include "melee_env.h"
#include "melee_item.h"
#include "melee_kirby.h"
#include "melee_math.h"
#include "melee_sound.h"
#include "melee_specials.h"

#define X(e) melee_ext(e)
#define H(e) (&melee_ext(e)->h)
#define IN(e) (&melee_ext(e)->in)
#define LSX(e) (IN(e)->lstick[0][0])
#define FACING(e) ((f32)(e)->posture.facing)
#define SELF(e) ((e)->kin.ch[KIN_SELF])
#define SACC(e) ((e)->kin.ch[KIN_GAME1])
#define GRV(e) ((e)->kin.ch[KIN_SELF_GROUND].x)
#define GACC1(e) ((e)->kin.ch[KIN_GAME2].x)
#define PAD_B (1u << 9)
#define AF_TRANSN (1u << 31)   // Fighter.x594_b0: TransN is root motion
#define DA(w, e, f) ftMario_DatAttrs_##f(melee_special_attr(w, e))
#define LGA(w, e, f) ftLuigiAttributes_##f(melee_special_attr(w, e))

// ftMr_MS_* (ref: ftMario/forward.h): appeals 341/342, N 343/344, side B 345/346, up B 347/348, down B 349/350;
// ftMr_SM_* = 295 + (msid - 343) + 2 (the appeals have no submotion of their own)
enum {
    MR_MS_APPEALSR = 341, MR_MS_APPEALSL = 342,   // Dr. Mario's own taunt (Mario's are never entered: ftCo_800DEA28)
    MR_MS_N = 343, MR_MS_AIRN, MR_MS_SPECIALS, MR_MS_SPECIALAIRS, MR_MS_HI, MR_MS_AIRHI, MR_MS_LW, MR_MS_AIRLW,
    MR_MS_END_, MR_MS_SELFCOUNT = MR_MS_END_ - MS_COUNT,
};
enum {
    MR_SM_N = 295, MR_SM_AIRN, MR_SM_SPECIALS, MR_SM_SPECIALAIRS, MR_SM_HI, MR_SM_AIRHI, MR_SM_LW, MR_SM_AIRLW,
};
// ftLg_MS_* / ftLg_SM_* (ref: ftLuigi/forward.h): N 341/342, side B 343..354, up B 355/356, down B 357/358
enum {
    LG_MS_N = 341, LG_MS_AIRN, LG_MS_SSTART, LG_MS_SHOLD, LG_MS_S2, LG_MS_SEND, LG_MS_S, LG_MS_SMISFIRE,
    LG_MS_AIRSSTART, LG_MS_AIRSHOLD, LG_MS_AIRS2, LG_MS_AIRSEND, LG_MS_AIRS, LG_MS_AIRSMISFIRE, LG_MS_HI, LG_MS_AIRHI,
    LG_MS_LW, LG_MS_AIRLW, LG_MS_END_, LG_MS_SELFCOUNT = LG_MS_END_ - MS_COUNT,
};
enum {
    LG_SM_N = 295, LG_SM_AIRN, LG_SM_SSTART, LG_SM_SHOLD, LG_SM_S, LG_SM_SMISFIRE, LG_SM_S2, LG_SM_SEND,
    LG_SM_AIRSSTART, LG_SM_AIRSHOLD, LG_SM_AIRS, LG_SM_AIRSMISFIRE, LG_SM_AIRSEND, LG_SM_HI, LG_SM_AIRHI, LG_SM_LW,
    LG_SM_AIRLW,
};
enum { MOVE_N = 18, MOVE_SPECIALS = 19, MOVE_HI = 20, MOVE_LW = 21 };   // FtMoveId
// ItemKind (ref: melee src/melee/it/forward.h)
enum { IT_MARIO_FIRE = 48, IT_DRMARIO_VITAMIN = 49, IT_MARIO_CAPE = 83, IT_DRMARIO_SHEET = 84, IT_LUIGI_FIRE = 105 };
// The fighter's own callbacks (melee_hit.h MCB_SPECIAL..)
enum {
    CB_CREATE_CAPE = MCB_SPECIAL + 0,   // accessory4_cb: ftMr_SpecialS_CreateCape
    CB_FIRE = MCB_SPECIAL + 1,          // accessory4_cb: ftMr_SpecialN_ItemFireSpawn / ftLg_SpecialN_FireSpawn
    CB_S_INIT = MCB_SPECIAL + 2,        // x21EC: ftLg_SpecialS_SetVars (inside the motion change)
    CB_S_HIT = MCB_SPECIAL + 3,         // deal_dmg_cb: ftLg_SpecialS_OnGiveDamage
    CB_APPEAL_REMOVE = MCB_SPECIAL + 4, // take_dmg_cb / death2_cb: ftDr_Init_80149540 (the taunt pill ends)
};
// mv.mr.SpecialS (ref: ftMario/types.h ftMarioSpecialS); mv.mr.SpecialLw / mv.lg.SpecialLw; mv.lg.SpecialS; and
// Fighter.lstick_angle (reset by every motion change; the up B keeps it past the union, as Marth's does)
enum {
    MV_REFLECTING = 0x0,
    MV_LW_GROUNDVELX = 0x0, MV_LW_UNKCOLL = 0xC,
    MV_S_CHARGE = 0x0, MV_S_MISFIRE = 0x4,
    MV_LSTICK_ANGLE = 0x20,
};

// Fighter.u.mr (ref: ftMario/types.h ftMario_FighterVars) in sm.inst. Luigi's (ftLuigi_FighterVars) has x222C
// the cyclone's charge (the same bytes as vitamin_curr here), x2234 reset by his death.
typedef struct MarioVars {
    s32 vitamin_curr, vitamin_prev;   // x222C, x2230: the Megavitamin's last two colours
    u8 tornado_charge, _p0[3];        // x2234
    u8 cape_boost, _p1[3];            // x2238: the air cape's lift is spent (until a landing)
    u8 cape, _p2[3];                  // x223C: the cape item is out (presentation; a flag here)
    s32 appeal_pill;                  // x2240: Dr. Mario's taunt pill (its EntityHandle + 1, 0 none)
} MarioVars;
static MarioVars *FV(Entity *e) { return (MarioVars *)e->sm.inst; }

// The fighter whose neutral special runs: its own, or for a Kirby with the hat the hat's (ref: ftKirby/ftkirbyspecialmario.c,
// ftkirbyspecialluigi.c: the same code under his motion states, his attributes and his own item kinds)
static s32 eff_kind(const World *w, const Entity *e)
{
    s32 k = melee_char(w, e)->base.kind;
    return k == MELEE_FT_KIRBY ? melee_kb_cvars(e)->hat : k;
}
static bool is_luigi(const World *w, const Entity *e) { return eff_kind(w, e) == MELEE_FT_LUIGI; }
static bool is_drmario(const World *w, const Entity *e) { return eff_kind(w, e) == MELEE_FT_DRMARIO; }

// The tornado's / cyclone's charge: once per airtime the B taps rise (ftMario x2234, ftLuigi x222C)
static u8 *charge(const World *w, Entity *e) { return is_luigi(w, e) ? &e->sm.inst[0] : &FV(e)->tornado_charge; }

// What differs between Mario's code and Luigi's copy of it: the states, and where the special attributes of the
// up B (ftMario_DatAttrs.specialhi, ftLuigiAttributes x50..) and the down B (.speciallw, x70..) start.
typedef struct Family {
    s32 n, airn, hi, airhi, lw, airlw;
    u32 hi_off, lw_off;
} Family;
static const Family kMarioFamily = { MR_MS_N, MR_MS_AIRN, MR_MS_HI, MR_MS_AIRHI, MR_MS_LW, MR_MS_AIRLW, 0x18, 0x38 };
static const Family kLuigiFamily = { LG_MS_N, LG_MS_AIRN, LG_MS_HI, LG_MS_AIRHI, LG_MS_LW, LG_MS_AIRLW, 0x50, 0x70 };
// Kirby's copies (ftKb_MS_MrSpecialN 399/400, DrSpecialN 512/513, LgSpecialN 431/432): only the neutral special
static const Family kKbMarioFamily = { 399, 400, -1, -1, -1, -1, 0, 0 };
static const Family kKbDrMarioFamily = { 512, 513, -1, -1, -1, -1, 0, 0 };
static const Family kKbLuigiFamily = { 431, 432, -1, -1, -1, -1, 0, 0 };
static const Family *fam(const World *w, const Entity *e)
{
    if (melee_char(w, e)->base.kind == MELEE_FT_KIRBY) {
        s32 k = eff_kind(w, e);
        return k == MELEE_FT_LUIGI ? &kKbLuigiFamily : k == MELEE_FT_DRMARIO ? &kKbDrMarioFamily : &kKbMarioFamily;
    }
    return is_luigi(w, e) ? &kLuigiFamily : &kMarioFamily;
}

// The up B's attributes (ftMario_DatAttrs_specialhi_*): freefall_mobility, landing_lag, reverse_stick_range,
// momentum_stick_range, angle_diff, vel_x, grav, vel_mul
enum { HI_MOBILITY, HI_LAG, HI_REVERSE, HI_MOMENTUM, HI_ANGLE, HI_VEL_X, HI_GRAV, HI_VEL_MUL };
static f32 hi_a(const World *w, const Entity *e, u32 i) { return be_f32(melee_special_attr(w, e) + fam(w, e)->hi_off + 4 * i); }
// The down B's (ftMario_DatAttrs_speciallw_*): vel_y, momentum_x, air_momentum_x, momentum_x_mul,
// air_momentum_x_mul, friction_end, unk0 (s32), tap_y_vel_max, tap_grav, landing_lag (s32)
enum { LW_VEL_Y, LW_MOMENTUM, LW_AIR_MOMENTUM, LW_MUL, LW_AIR_MUL, LW_FRICTION_END, LW_UNK, LW_TAP_MAX, LW_TAP_GRAV, LW_LAG };
static f32 lw_a(const World *w, const Entity *e, u32 i) { return be_f32(melee_special_attr(w, e) + fam(w, e)->lw_off + 4 * i); }
static s32 lw_i(const World *w, const Entity *e, u32 i) { return be_s32(melee_special_attr(w, e) + fam(w, e)->lw_off + 4 * i); }

// --- shared pieces (ref: ft_081B.c, ft_084E.c, ftcommon.c) ----------------------------------------------------

// ref: ft_081B.c:ft_80082708 (ground, may run off): false when the fighter left the floor
static bool ground_run_off(World *w, Entity *e) { return melee_env_ground(w, e, MELEE_GROUND_RUN_OFF, 5); }
// ref: ft_081B.c:ft_800827A0 (ground, stops at edges)
static bool ground_stop(World *w, Entity *e) { return melee_env_ground(w, e, MELEE_GROUND_STOP, 5); }
// ref: ft_081B.c:ft_80081D0C (air, platforms landable, no ledge): true when it landed
static bool air_landed(World *w, Entity *e) { return melee_env_air(w, e, 0, true); }
static bool walled(const Entity *e) { return (melee_cext(e)->env_flags & (MELEE_COLLIDE_LWALL_MASK | MELEE_COLLIDE_RWALL_MASK)) != 0; }
static bool held_b(Entity *e) { return (IN(e)->held[0] & PAD_B) != 0; }

// ref: ft_084E.c:ft_80084FA8 (root motion or traction, doubled above walk speed)
static void phys_root_or_friction(World *w, Entity *e)
{
    f32 friction = ATTR(w, e, ground_friction);
    if (sm_absf(GRV(e)) > ATTR(w, e, walk_max_vel)) friction *= CD(w, friction_when_above_walk_speed);
    if (X(e)->anim_flags & AF_TRANSN) GACC1(e) = X(e)->transn_off.z * FACING(e) - GRV(e);
    else melee_gr_deaccel(e, friction);
    melee_self_from_ground(w, e);
}

// ref: ft_084E.c:ft_80085154 (TransN turned by lstick_angle)
static void root_rotated(Entity *e)
{
    f32 ang = MV_F(e, MV_LSTICK_ANGLE);
    f32 c = melee_cosf(ang), s = melee_sinf(ang);
    f32 y = X(e)->transn_off.y, x = X(e)->transn_off.z * FACING(e);
    SELF(e).x = (x * c) - (y * s);
    SELF(e).y = (x * s) + (y * c);
}

// ref: ftcommon.c:ftCommon_CalcSelfAccel_DeaccelQuickAir
static void deaccel_quick_air(World *w, Entity *e)
{
    f32 vel = SELF(e).x, accel;
    if (sm_absf(vel) > ATTR(w, e, air_drift_max)) {
        accel = CD(w, aerial_friction_oob);
        if (sm_absf(accel) >= sm_absf(vel)) accel = -vel;
        else if (vel > 0.0F) accel = -CD(w, aerial_friction_oob);
    } else {
        accel = ATTR(w, e, aerial_friction);
        if (sm_absf(accel) >= sm_absf(vel)) accel = -vel;
        else if (vel > 0.0F) accel = -ATTR(w, e, aerial_friction);
    }
    SACC(e).x = accel;
}

// ref: ftcommon.c:ftCommon_ClampSelfVelX
static void clamp_self_x(Entity *e, f32 max)
{
    if (SELF(e).x < -max) SELF(e).x = -max;
    else if (SELF(e).x > max) SELF(e).x = max;
}

// ref: ftcommon.c:ftCommon_CalcSelfAccel_AccelToVel / ftCommon_CalcGroundAccel_AccelToVel (the stick-driven target)
static f32 accel_to_vel(f32 vel, f32 accel, f32 target)
{
    if (target == 0.0F) return -vel;
    if (!(vel * accel < 0.0F)) {
        if (accel > 0.0F) {
            if (vel + accel > target) accel = target - vel;
        } else if (vel + accel < target) {
            accel = target - vel;
        }
    }
    return accel;
}

// ref: ftcommon.c:ftCommon_CalcSelfAccel_DriftSimple_NoFriction (threshold 0)
static void drift_simple_nofriction(Entity *e, f32 accel_max, f32 target_max)
{
    SACC(e).x = accel_to_vel(SELF(e).x, LSX(e) * accel_max, LSX(e) * target_max);
}

// ref: ftcommon.c:ftCommon_CalcGroundAccel_AccelToLStickX (threshold 0)
static void ground_accel_to_lstick(Entity *e, f32 accel_max, f32 target_max)
{
    GACC1(e) = accel_to_vel(GRV(e), LSX(e) * accel_max, LSX(e) * target_max);
}

static void wait_end(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) melee_wait_enter(w, e, 0.0F);   // ft_8008A2BC
}

static void fall_end(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) melee_fall_enter(w, e);   // ftCo_Fall_Enter
}

// Flags (ref: ftMario/forward.h, ftLuigi/forward.h, the transition_flags of the specials)
#define MF_SKIP_COLANIM (1u << 12)
#define MF_N_COLL (MF_SKIP_COLANIM | MF_UPDATE_CMD)               // ftMr_MF_SpecialN_Coll
// ftCommon_GroundAirColl_MF | KeepColAnimHitStatus | SkipHit (ftmariospecials.c transition_flags)
#define MF_S_SWITCH (MF_GROUND_AIR_COLL | (1u << 2) | MF_SKIP_HIT)
// the cyclone's / tornado's: KeepGfx | SkipHit | the ground-air collision bits
#define MF_LW_SWITCH (MF_GROUND_AIR_COLL | MF_KEEP_GFX | MF_SKIP_HIT)
// Luigi's side B (ftluigispecials.c transition_flags0..3)
#define MF_LS0 (MF_GROUND_AIR_COLL | MF_KEEP_HIT_STATUS | (1u << 9))   // KeepSfx
#define MF_LS1 (MF_LS0 | MF_KEEP_GFX)
#define MF_LS2 (MF_GROUND_AIR_COLL | MF_KEEP_GFX | MF_KEEP_HIT_STATUS)
#define MF_LS3 (MF_GROUND_AIR_COLL | MF_KEEP_GFX | MF_SKIP_HIT)

// =====================================================================================================
// Neutral B: the Fireball / Megavitamin (ref: ftmariospecialn.c, ftluigispecialn.c)
// =====================================================================================================

// ref: ftMr_SpecialN_Enter / ftMr_SpecialAirN_Enter (ftLg_ the same)
static void n_start(World *w, Entity *e, s32 msid)
{
    CMD_VAR(e, 0) = 0;
    H(e)->throw_flags = 0;
    melee_change_motion(w, e, msid, MF_NONE, 0.0F, 1.0F, 0.0F);
    melee_anim_step(w, e);   // ftAnim_8006EBA4
    H(e)->cb_accessory4 = CB_FIRE;
}
static void special_n(World *w, Entity *e) { n_start(w, e, fam(w, e)->n); }
static void special_air_n(World *w, Entity *e) { n_start(w, e, fam(w, e)->airn); }

static void n_anim(World *w, Entity *e) { wait_end(w, e); }
static void airn_anim(World *w, Entity *e) { fall_end(w, e); }
static void n_iasa(World *w, Entity *e)
{
    if (CMD_VAR(e, 0)) melee_wait_interrupt(w, e);   // ftCo_Wait_IASA
}
static void airn_iasa(World *w, Entity *e)
{
    if (CMD_VAR(e, 0)) melee_fall_interrupt(w, e);   // ftCo_Fall_IASA_Inner
}
static void n_phys(World *w, Entity *e) { melee_phys_ground_friction(w, e); }   // ft_80084F3C
static void airn_phys(World *w, Entity *e) { melee_phys_air(w, e); }            // ft_80084DB0

// ref: ftMr_SpecialN_Coll / ftMr_SpecialN_GroundToAir
static void n_coll(World *w, Entity *e)
{
    if (ground_run_off(w, e)) return;
    melee_ground_to_air(w, e, fam(w, e)->airn, MF_N_COLL);
    H(e)->cb_accessory4 = CB_FIRE;
}
// ref: ftMr_SpecialAirN_Coll / ftMr_SpecialAirN_AirToGround
static void airn_coll(World *w, Entity *e)
{
    if (!air_landed(w, e)) return;
    melee_air_to_ground(w, e, fam(w, e)->n, MF_N_COLL);
    H(e)->cb_accessory4 = CB_FIRE;
}

// --- the articles: the fireballs and the pill ---------------------------------------------------------
// Item vars: the pill's colour
enum { FV_FACE = 0x0 };
#define FVI(it, off) (*(s32 *)&melee_item(it)->vars[(off)])

// ref: itMariofireball_UnkMotion0_Anim / itLuigifireball_UnkMotion0_Anim / itDrMarioPill_UnkMotion0_Anim
static bool fb_anim(World *w, Entity *it)
{
    (void)w;
    it->art.life -= 1.0F;
    return it->art.life <= 0.0F;
}

// ref: itMariofireball_UnkMotion0_Phys (Item_ApplyFallingPhysics: it_80272860 with ItemAttr.x10 / x14, then
// it_80274658's spin)
static void fb_phys(World *w, Entity *it)
{
    const MeleeArticle *ar = melee_item_article(w, it);
    const u8 *ia = data_ptr(world_data(w, SM_GAME_MELEE), ar->common);
    melee_item_gravity(it, ItemAttr_x10_fall_speed(ia), ItemAttr_x14_fall_speed_max(ia));
    melee_item_spin(w, it);
}

// ref: itMariofireball_UnkMotion0_Coll: it_8026D9A0 (the item's collision), it_8027781C (a surface mirrors it)
// and, once it is slower than the article's attribute `min_off`, the end. The bounce's effect is presentation.
static bool fb_coll_at(World *w, Entity *it, u32 min_off, u32 bounce_gfx)
{
    u32 mask = melee_item_collide_air(w, it);
    if (!mask || !melee_item_mirror_coll(w, it, mask)) return false;
    Vec3 v = it->kin.ch[KIN_SELF];
    if (sm_sqrtf(v.x * v.x + v.y * v.y) < be_f32(melee_item_special(w, it) + min_off)) return true;
    // the bounce's burst: efAsync_Spawn(gobj, &xBC0, EF_SPAWN_POS, 1147 / 1288, jobj); Mario's also plays 180025
    if (bounce_gfx) melee_gfx_joint(w, it, bounce_gfx, MEK_POS, 0, v3(0.0F, 0.0F, 0.0F), 0.0F, 0.0F, 0);
    if (bounce_gfx == 0x47B) melee_sfx_item_play(w, it, 180025, 0x7F, 0x40);   // Item_8026AE84(~0xFFFD40C6)
    return false;
}
static bool mario_fb_coll(World *w, Entity *it) { return fb_coll_at(w, it, 0x10, 0x47B); }
static bool luigi_fb_coll(World *w, Entity *it) { return fb_coll_at(w, it, 0xC, 0x508); }
static bool pill_coll(World *w, Entity *it) { return fb_coll_at(w, it, 0x10, 0); }   // the pill's bounce has no effect (Dolphin)

static bool fb_destroy(World *w, Entity *it) { (void)w, (void)it; return true; }

// ref: itMarioFireball_Logic87_Reflected / itDrMarioPill_Reflected: it_80273030 (turned round, the life halved)
static bool fb_reflected(World *w, Entity *it)
{
    (void)w;
    MeleeItem *m = melee_item(it);
    Vec3 *v = &SELF(it);
    v->x = -v->x * it->art.speed_mul;
    v->y = -v->y * it->art.speed_mul;
    m->facing = -m->facing;
    it->posture.facing = m->facing < 0.0F ? -1 : 1;
    it->art.life = m->halflife;
    return false;
}

// ref: itMarioFireball_Logic87_ShieldBounced: itColl_BounceOffShield (mirrored off the shield's normal, facing
// from the new speed)
static bool fb_shield_bounced(World *w, Entity *it)
{
    (void)w;
    MeleeItem *m = melee_item(it);
    Vec3 *v = &SELF(it);
    Vec3 n = m->shield_normal;
    f32 d = 2.0F * (v->x * n.x + v->y * n.y);   // lbVector_Mirror: x and y only
    v->x -= d * n.x, v->y -= d * n.y;
    if (!(sm_absf(v->x) < 0.00001F) || m->facing == 0.0F) m->facing = v->x >= 0.0F ? 1.0F : -1.0F;
    it->posture.facing = m->facing < 0.0F ? -1 : 1;
    return false;
}

static s32 pill_face(const Entity *it) { return *(const s32 *)&melee_citem(it)->vars[FV_FACE]; }   // it_80273670(.., 0, colour)

static const MeleeItemState kFireStates[] = { { fb_anim, fb_phys, mario_fb_coll } };
static bool appeal_pill_anim(World *w, Entity *it);
static void appeal_pill_keep(World *w, Entity *it) { (void)w, (void)it; }   // Motion2_Phys: it_802756D0, it_8026B3A8
static bool appeal_pill_coll(World *w, Entity *it) { (void)w, (void)it; return false; }
// it_803F75D0: 0 the flight, 1 and 2 itDrMarioPill_Motion2 (2 the taunt's: itDrMarioPill_Appeal_Spawn)
static const MeleeItemState kPillStates[] = {
    { fb_anim, fb_phys, pill_coll },
    { appeal_pill_anim, appeal_pill_keep, appeal_pill_coll },
    { appeal_pill_anim, appeal_pill_keep, appeal_pill_coll },
};
static const MeleeItemState kLuigiFireStates[] = { { fb_anim, fb_phys, luigi_fb_coll } };
// ItemLogicTable 87 / 89 / the pill's: a hit, clank, shield hit or absorb ends it
#define FIREBALL(states_, kind_, name_)                                                                                \
    {                                                                                                                  \
        .kind = (kind_), .name = (name_), .states = (states_), .nstates = 1, .dmg_dealt = fb_destroy,                  \
        .reflected = fb_reflected, .clanked = fb_destroy, .absorbed = fb_destroy, .shield_bounced = fb_shield_bounced, \
        .hit_shield = fb_destroy, .anim_frames = 1, .draw_anim = true,                                                 \
        .art_flags = SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE |              \
                     SM_ARTF_SHIELD_BOUNCE,                                                                            \
    }
static const MeleeItemDef kFireball = FIREBALL(kFireStates, IT_MARIO_FIRE, "mario_fire");
static const MeleeItemDef kLuigiFireball = FIREBALL(kLuigiFireStates, IT_LUIGI_FIRE, "luigi_fire");
// ref: itDrMarioPill_ShieldBounced: the pill ends on a shield too (itDrMarioPill_DmgDealt)
static void appeal_pill_accessory(World *w, Entity *it);
static bool appeal_pill_child(const Entity *it, Vec3 *rot, bool *hidden);
static const MeleeItemDef kPill = {
    .kind = IT_DRMARIO_VITAMIN, .name = "drmario_pill", .states = kPillStates, .nstates = 3, .dmg_dealt = fb_destroy,
    .reflected = fb_reflected, .clanked = fb_destroy, .absorbed = fb_destroy, .shield_bounced = fb_destroy,
    .hit_shield = fb_destroy, .draw_face = pill_face, .anim_frames = 1, .draw_anim = true,
    .accessory = appeal_pill_accessory, .draw_child = appeal_pill_child,
    .art_flags = SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE,
};

// ref: ftMr_SpecialN_VitaminRandom (Kirby's: fn_800F9260_inline, x68 / x6C): the colour combo, never one of the last two
// thrown (9 and 9 after a KO)
static s32 vitamin_random(World *w, Entity *e)
{
    bool kirby = melee_char(w, e)->base.kind == MELEE_FT_KIRBY;
    s32 *cur = kirby ? &melee_kb_vars(e)->pill_prev : &FV(e)->vitamin_curr;
    s32 *prev = kirby ? &melee_kb_vars(e)->pill_prev2 : &FV(e)->vitamin_prev;
    s32 arr[9], n = 0;
    for (s32 i = 0; i < 9; i++)
        if (i != *cur && i != *prev) arr[n++] = i;
    s32 result = arr[rng_gameplay(w, entity_index(w, e), kirby ? "vitamin_kb" : "vitamin", (u32)n)];   // HSD_Randi(n)
    *prev = *cur;
    *cur = result;
    return result;
}

// ref: it_8029B7C0 / itDrMarioPill_802C0B5C (speed along the angle, the life, state 0) and it_802C027C (Luigi's:
// straight); then it_802750F8: the item's physics and collision at once
static void spawn_item(World *w, Entity *e, s32 kind, Vec3 pos, s32 face)
{
    MeleeItemSpawn sp = { kind, e, v3(pos.x, pos.y, 0.0F), FACING(e), -1, false };
    Entity *it = melee_item_spawn(w, &sp);
    if (!it) return;
    const u8 *attr = melee_item_special(w, it);
    Vec3 *v = &SELF(it);
    if (kind == IT_LUIGI_FIRE || kind == IT_KIRBY_LUIGIFIRE) {
        v->x = be_f32(attr + 0x0) * FACING(e);
        v->y = v->z = 0.0F;
        melee_item_set_lifetime(w, it, be_f32(attr + 0x4));
    } else {
        f32 speed = be_f32(attr + 0x0), ang = be_f32(attr + 0x4);
        v->x = FACING(e) * (speed * melee_cosf(ang));
        v->y = speed * melee_sinf(ang);
        v->z = 0.0F;
        melee_item_set_lifetime(w, it, be_f32(attr + 0x8));
    }
    if (kind == IT_DRMARIO_VITAMIN || kind == IT_KIRBY_DRMARIOVITAMIN) FVI(it, FV_FACE) = face;
    melee_item_set_state(w, it, 0);
    // it_802750F8: Item_802697D4 and Item_80269978 once, at the spawn (the fighter's phase stays)
    u8 phase = melee_world(w)->phase;
    melee_item_move(w, it);
    if (it->kind == SM_KIND_ARTICLE) melee_item_collide(w, it);
    melee_world(w)->phase = phase;
}

// =====================================================================================================
// Dr. Mario's taunt (ref: ftDrMario/ftdrmarioappeals.c, ftdrmario.c ftDr_Init_80149*; itdrmariopill.c
// itDrMarioPill_Appeal_Spawn, Motion2): a Megavitamin of a random colour (ftMr_SpecialN_VitaminRandom, the same draw
// and memory as the thrown ones) that his taunt animates from his root, shown while the script's cmd_vars[1] is 1
// =====================================================================================================

enum { FV_OWNER = 0x4, FV_FACING = 0x8, FV_SHOW = 0xC };   // itDrMarioPill x4 (the taunter), x0 (his facing); ours: shown

static Entity *pill_ref(World *w, s32 h)
{
    Entity *it = h ? world_entity(w, h - 1) : NULL;
    return it && it->kind == SM_KIND_ARTICLE ? it : NULL;
}

// ref: ftDr_Init_801498A0: the pill is gone (its reference and the callbacks)
static void appeal_forget(Entity *e)
{
    FV(e)->appeal_pill = 0;
    melee_ext(e)->h.cb_take_dmg = MCB_NONE;   // (and death2_cb: on_ko below)
}

// ref: ftDr_Init_801497CC (take_dmg_cb, death2_cb ftDr_Init_80149540, and cmd_vars[0] = 2): the pill ends
static void appeal_remove(World *w, Entity *e)
{
    Entity *it = pill_ref(w, FV(e)->appeal_pill);
    if (it) {
        FVI(it, FV_OWNER) = 0;   // itDrMarioPill_802C0DBC: x4 = NULL, Item_8026A8EC
        melee_item_destroy(w, it);
    }
    appeal_forget(e);
}

// ref: ftDr_Init_80149844: true once the taunter is out of his taunt or let go of the pill
static bool appeal_over(World *w, Entity *o)
{
    return (o->sm.id != MR_MS_APPEALSR && o->sm.id != MR_MS_APPEALSL) || !pill_ref(w, FV(o)->appeal_pill);
}

// ref: itDrMarioPill_Motion2_Anim_sub: let go of the taunter (it ends the item)
static bool appeal_pill_release(World *w, Entity *it)
{
    Entity *o = melee_item_owner(w, it);
    s32 h = FVI(it, FV_OWNER);
    if (h && o && entity_handle(w, o) + 1 == h) appeal_forget(o);
    FVI(it, FV_OWNER) = 0;
    return true;
}

// ref: itDrMarioPill_Motion2_Anim: the child shown from the command variable the last frame left (it_8026B3A8 first),
// then that variable taken from the taunter's cmd_vars[1] (ftDr_Init_801498EC)
static bool appeal_pill_anim(World *w, Entity *it)
{
    MeleeItem *m = melee_item(it);
    m->flags &= ~(u32)MIT_LIFE;   // it_8026B3A8
    FVI(it, FV_SHOW) = it->sm.script_flags[0] == 1;
    s32 h = FVI(it, FV_OWNER);
    Entity *o = h ? world_entity(w, h - 1) : NULL;
    if (!o || o->kind != SM_KIND_FIGHTER) return appeal_pill_release(w, it);
    if (appeal_over(w, o)) return appeal_pill_release(w, it);
    it->sm.script_flags[0] = o->sm.script_flags[1];
    if (melee_item_owner(w, it) != o) return appeal_pill_release(w, it);
    return false;   // (the scale: the taunter's model scale, 1 for every fighter)
}

// ref: itDrMarioPill_802C061C (on_accessory, the taunt's only): at the taunter's position, his facing, no tilt
static void appeal_pill_accessory(World *w, Entity *it)
{
    MeleeItem *m = melee_item(it);
    s32 h = FVI(it, FV_OWNER);
    Entity *o = (m->msid == 1 || m->msid == 2) && h ? world_entity(w, h - 1) : NULL;
    if (o && o->kind == SM_KIND_FIGHTER) {
        it->posture.pos = o->posture.pos;
        m->rot.y = (f32)(MELEE_PI_2 * (f64)*(f32 *)&m->vars[FV_FACING]);
        m->rot.z = 0.0F;
        m->spin = 0.0F;   // (the root's rotation: the model is drawn by it)
        m->flags &= ~(u32)MIT_LIFE;   // it_8026B3A8
    }
}

// presentation: the pill (the root's child) hidden until the script tosses it (itDrMarioPill_Motion2_Anim_flags)
static bool appeal_pill_child(const Entity *it, Vec3 *rot, bool *hidden)
{
    (void)rot;
    const MeleeItem *m = melee_citem(it);
    if (m->msid == 1 || m->msid == 2) *hidden = !*(const s32 *)&m->vars[FV_SHOW];
    return false;
}

// ref: itDrMarioPill_Appeal_Spawn: at `pos` (his root), state 2 (after state 1: itDrMarioPill_802C0DF8), the life 1200,
// the colour (it_80273670(gobj, 1, colour): the face frame of animation 1)
static Entity *appeal_pill_spawn(World *w, Entity *e, Vec3 pos, s32 colour)
{
    MeleeItemSpawn sp = { IT_DRMARIO_VITAMIN, e, pos, FACING(e), -1, false };
    Entity *it = melee_item_spawn(w, &sp);
    if (!it) return NULL;
    melee_item_set_lifetime(w, it, 1200.0F);   // it_80275158
    melee_item_set_state(w, it, 1);
    FVI(it, FV_FACE) = colour;
    melee_item_set_state(w, it, 2);   // Item_80268E5C(gobj, 2, ITEM_ANIM_UPDATE)
    MeleeItem *m = melee_item(it);
    m->flags &= ~(u32)MIT_LIFE;
    it->sm.script_flags[0] = it->sm.script_flags[1] = it->sm.script_flags[2] = 0;   // Item_ClearCmdVars
    FVI(it, FV_OWNER) = entity_handle(w, e) + 1;
    *(f32 *)&m->vars[FV_FACING] = FACING(e);
    FVI(it, FV_SHOW) = 0;
    appeal_pill_accessory(w, it);   // it_802750F8's first update places it (the taunter's position)
    return it;
}

// ref: ftDr_Init_80149910 (ftCo_800DEA28's Dr. Mario entry): his own taunt states, cmd_vars[0] = 1, [1] = 0
static void dr_appeal(World *w, Entity *e)
{
    melee_appeal_change(w, e, MR_MS_APPEALSR, MR_MS_APPEALSL);
    CMD_VAR(e, 0) = 1;
    CMD_VAR(e, 1) = 0;
}

// ref: ftDr_AppealS_Anim
static void dr_appeal_anim(World *w, Entity *e)
{
    MarioVars *v = FV(e);
    if (CMD_VAR(e, 0) == 1 && !pill_ref(w, v->appeal_pill)) {
        Vec3 pos = melee_joint_point(w, e, 0, v3(0.0F, 0.0F, 0.0F));   // lb_8000B1CC(parts[0].joint)
        Entity *it = appeal_pill_spawn(w, e, pos, vitamin_random(w, e));
        v->appeal_pill = it ? entity_handle(w, it) + 1 : 0;
        if (it) melee_ext(e)->h.cb_take_dmg = CB_APPEAL_REMOVE;   // take_dmg_cb (and death2_cb) ftDr_Init_80149540
    } else if (CMD_VAR(e, 0) == 2) {
        appeal_remove(w, e);
    }
    if (!melee_anim_remaining(e)) {
        appeal_remove(w, e);
        melee_wait_enter(w, e, 0.0F);   // ft_8008A2BC
    }
}

// ref: ftMr_SpecialN_ItemFireSpawn / ftLg_SpecialN_FireSpawn (accessory4_cb): the script's throw flag 0 throws it
// from the left hand (FtPart_L1stNb)
static void fire(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    if (!(h->throw_flags & 1)) return;
    h->throw_flags &= ~1u;
    bool kirby = melee_char(w, e)->base.kind == MELEE_FT_KIRBY;
    s32 hand = melee_part_joint(w, e, kirby ? 21 /* FtPart_LHandN: Kirby's */ : 23 /* FtPart_L1stNb */);
    Vec3 pos = melee_joint_point(w, e, hand, v3(0.0F, 0.0F, 0.0F));
    // the muzzle flash on the hand: efSync_Spawn(1146 / 1287, gobj, hand joint, &facing_dir) (Dr. Mario has none)
    if (!is_drmario(w, e))
        melee_gfx_joint(w, e, is_luigi(w, e) ? 0x507 : 0x47A, MEK_ATTACH_PARAM, hand, v3(0.0F, 0.0F, 0.0F),
                        (f32)e->posture.facing, 0.0F, 0);
    if (is_luigi(w, e)) {
        spawn_item(w, e, kirby ? IT_KIRBY_LUIGIFIRE : IT_LUIGI_FIRE, pos, 0);
    } else if (is_drmario(w, e)) {
        s32 colour = vitamin_random(w, e);
        spawn_item(w, e, kirby ? IT_KIRBY_DRMARIOVITAMIN : IT_DRMARIO_VITAMIN, pos, colour);
    } else {
        spawn_item(w, e, kirby ? IT_KIRBY_MARIOFIRE : IT_MARIO_FIRE, pos, 0);
    }
}

// =====================================================================================================
// Side B: the Cape / Super Sheet (ref: ftmariospecials.c)
// =====================================================================================================

// ref: ftmariospecials.c:changeAction
static void change_action(World *w, Entity *e, s32 msid)
{
    melee_change_motion(w, e, msid, MF_NONE, 0.0F, 1.0F, 0.0F);
    melee_anim_step(w, e);   // ftAnim_8006EBA4
    CMD_VAR(e, 2) = CMD_VAR(e, 1) = CMD_VAR(e, 0) = 0;
    MV_I(e, MV_REFLECTING) = 0;
    H(e)->cb_accessory4 = CB_CREATE_CAPE;
}

// ref: ftMr_SpecialS_Enter: the fall stops
static void s_enter(World *w, Entity *e)
{
    SELF(e).y = 0.0F;
    change_action(w, e, MR_MS_SPECIALS);
}

// ref: ftMr_SpecialAirS_Enter: the drift is cut
static void air_s_enter(World *w, Entity *e)
{
    SELF(e).x /= DA(w, e, specials_vel_x_decay);
    change_action(w, e, MR_MS_SPECIALAIRS);
}

// ref: ftMr_SpecialS_CreateCape (accessory4_cb): the cape item comes out once (it only takes its item
// serial here: presentation)
static void create_cape(World *w, Entity *e)
{
    if (CMD_VAR(e, 2)) return;
    CMD_VAR(e, 2) = 1;
    s32 kind = (s32)be_s32(melee_special_attr(w, e) + ftMario_DatAttrs_specials_cape_kind_OFF);
    MeleeItemSpawn s = { kind, e, e->posture.pos, FACING(e), -1, false };
    melee_item_spawn(w, &s);   // a cosmetic kind: the serial
    FV(e)->cape = 1;
    H(e)->cb_accessory4 = MCB_NONE;
}

// Presentation (models.c): the cape / Super Sheet while the side B plays. The item (itmariocape.c) is created on the
// move's first frame (ftMr_SpecialS_CreateCape, accessory4_cb) in state 0 (ground) or 1 (air) of its animations and
// hangs from RThumbNb (it_802B2560: Item_AttachToParent); it goes when the fighter leaves the two states
// (itMariocape_UnkMotion1_Anim: ftMr_SpecialS_CheckItemCapeRemove). Pure function of the World: its animation frame is
// the fighter's (it starts with the move). *article is the ftData items[] index, *part the joint it hangs from.
bool melee_cape_view(const World *w, const Entity *e, s32 *article, s32 *state, f32 *frame, s32 *part)
{
    if (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_MELEE) return false;
    s32 k = melee_char(w, e)->base.kind;
    if (k != MELEE_FT_MARIO && k != MELEE_FT_DRMARIO) return false;
    if (e->sm.id != MR_MS_SPECIALS && e->sm.id != MR_MS_SPECIALAIRS) return false;
    *article = k == MELEE_FT_DRMARIO ? 3 : 2;
    *state = e->sm.id == MR_MS_SPECIALAIRS ? 1 : 0;
    *frame = melee_cext(e)->anim_frame;
    *part = melee_part_joint(w, e, 49 /* FtPart_RThumbNb */);
    return true;
}

// ref: itmariocape.c:inlineA0 + the cape's state script (IT_CMD_VAR 1 at frame 8, IT_CMD_VAR 0 at frame 12 of PlMr.dat
// items[2]): efAsync_Spawn(1150 / 1149, gobj, the cape's dynamic bone 6 / 16), generators on the cloth that fly with it.
// The cape is presentation, so they are put on the thumb it hangs from (claim melee.mario.cape-particles).
static void cape_fx(World *w, Entity *e)
{
    f32 f = melee_cext(e)->anim_frame;
    u32 gfx = f == 8.0F ? 0x47E : f == 12.0F ? 0x47D : 0;
    if (gfx) melee_gfx_joint(w, e, gfx, MEK_ATTACH, melee_part_joint(w, e, 49 /* FtPart_RThumbNb */), v3(0, 0, 0), 0.0F, 0.0F, MEF_DESTROY_ON_CHANGE);
}
static void anim(World *w, Entity *e) { wait_end(w, e); cape_fx(w, e); }
static void air_anim(World *w, Entity *e) { fall_end(w, e); cape_fx(w, e); }

// ref: ftmariospecials.c:reflect: the script's cmd_vars[1] holds the reflector up (no reflect callback)
static void reflect(World *w, Entity *e)
{
    if (CMD_VAR(e, 1) == 1 && !MV_I(e, MV_REFLECTING)) {
        MV_I(e, MV_REFLECTING) = 1;
        MeleeReflectDesc d = melee_reflect_desc(melee_special_attr(w, e) + ftMario_DatAttrs_cape_reflection_OFF);
        melee_reflect_create(w, e, &d, MCB_NONE);
    } else if (CMD_VAR(e, 1) == 0 && MV_I(e, MV_REFLECTING) == 1) {
        MV_I(e, MV_REFLECTING) = 0;
        e->hit.reflect.mode = 0;
    }
    H(e)->reflect_done = 0;   // ftColl_8007AEF8: its centre is computed again by its next test
}

// ref: ftMr_SpecialS_Phys (cmd_vars[0]'s dust effect is presentation)
static void phys(World *w, Entity *e)
{
    if (CMD_VAR(e, 0) == 1) CMD_VAR(e, 0) = 2;
    melee_phys_ground_friction(w, e);   // ft_80084F3C
    reflect(w, e);
}

// ref: ftMr_SpecialAirS_Phys: at the script's cmd_vars[0] the cape lifts Mario once per airtime
static void air_phys(World *w, Entity *e)
{
    u32 v0 = CMD_VAR(e, 0);
    if (v0 >= 1) {
        if (v0 == 1) {
            CMD_VAR(e, 0) = 2;
            if (!FV(e)->cape_boost) {
                FV(e)->cape_boost = 1;
                SELF(e).y = DA(w, e, specials_vel_y);
            } else {
                SELF(e).y = 0.0F;
            }
        }
        melee_fall_step(e, DA(w, e, specials_grav), DA(w, e, specials_terminal_vel));   // ftCommon_Fall
    } else {
        melee_fall_basic(w, e);   // ftCommon_FallBasic
    }
    melee_self_deaccel(e, DA(w, e, specials_vel_x));   // ftCommon_CalcSelfAccel_Deaccel
    reflect(w, e);
}

// ref: ftmariospecials.c:collUpdateVars: the reflector and the cape's callback carry over
static void coll_update_vars(Entity *e)
{
    if (MV_I(e, MV_REFLECTING)) {
        e->hit.reflect.mode = SM_RFL_REFLECT;
        H(e)->cb_reflect = MCB_NONE;
    }
    H(e)->cb_accessory4 = CB_CREATE_CAPE;
}

// ref: ftMr_SpecialS_Coll -> ftMr_SpecialS_GroundToAir
static void coll(World *w, Entity *e)
{
    if (ground_stop(w, e)) return;   // ft_800827A0
    melee_ground_to_air(w, e, MR_MS_SPECIALAIRS, MF_S_SWITCH);
    if (CMD_VAR(e, 0) == 1) CMD_VAR(e, 0) = 2;
    coll_update_vars(e);
}

// ref: ftMr_SpecialAirS_Coll -> ftMr_SpecialAirS_AirToGround: a landing gives the lift back
static void air_coll(World *w, Entity *e)
{
    if (!air_landed(w, e)) return;   // ft_80081D0C
    FV(e)->cape_boost = 0;
    melee_air_to_ground(w, e, MR_MS_SPECIALS, MF_S_SWITCH);
    coll_update_vars(e);
}

// =====================================================================================================
// Up B: the Super Jump Punch (ref: ftmariospecialhi.c, ftluigispecialhi.c)
// =====================================================================================================

// ref: ftMr_SpecialHi_Enter
static void special_hi(World *w, Entity *e)
{
    CMD_VAR(e, 0) = 0;
    H(e)->throw_flags = 0;
    MV_F(e, MV_LSTICK_ANGLE) = 0.0F;   // Fighter.lstick_angle, cleared by the motion change
    melee_change_motion(w, e, fam(w, e)->hi, MF_NONE, 0.0F, 1.0F, 0.0F);
    melee_anim_step(w, e);
}

// ref: ftMr_SpecialAirHi_Enter: the fall stops, the drift is kept by vel_x
static void special_air_hi(World *w, Entity *e)
{
    CMD_VAR(e, 0) = 0;
    H(e)->throw_flags = 0;
    SELF(e).y = 0.0F;
    SELF(e).x = SELF(e).x * hi_a(w, e, HI_VEL_X);
    MV_F(e, MV_LSTICK_ANGLE) = 0.0F;
    melee_change_motion(w, e, fam(w, e)->airhi, MF_NONE, 0.0F, 1.0F, 0.0F);
    melee_anim_step(w, e);
}

// ref: ftMr_SpecialHi_Anim: the climb's end is the helpless fall
static void hi_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) melee_fallspecial_enter(w, e, 0, 1, false, hi_a(w, e, HI_MOBILITY), hi_a(w, e, HI_LAG));
}

// ref: ftMr_SpecialHi_IASA: the stick tilts the climb (until the script closes it), and the facing can turn
// when the script's throw flag 3 comes
static void hi_iasa(World *w, Entity *e)
{
    f32 ax = sm_absf(LSX(e));
    f32 range = hi_a(w, e, HI_MOMENTUM);
    if (CMD_VAR(e, 0) == 0 && ax > range) {
        f32 deg = (f32)((f64)hi_a(w, e, HI_ANGLE) * ((f64)(ax - range) / (1.0 - (f64)range)));
        f32 rad = LSX(e) > 0.0F ? -(0.01745329238474369F * deg) : (0.01745329238474369F * deg);
        if (sm_absf(rad) > sm_absf(MV_F(e, MV_LSTICK_ANGLE))) MV_F(e, MV_LSTICK_ANGLE) = rad;
    }
    MeleeHit *h = H(e);
    if (h->throw_flags & (1 << 3)) {   // ftCheckThrowB3
        h->throw_flags &= ~(1 << 3);
        if (sm_absf(LSX(e)) > hi_a(w, e, HI_REVERSE)) {
            melee_update_facing(e);
            e->pose.bone[0].r[1] = (f32)(MELEE_PI_2 * (f64)e->posture.facing);   // ftPartSetRotY(fp, 0, M_PI_2 * facing)
        }
    }
}

// ref: ftMr_SpecialHi_Phys
static void hi_phys(World *w, Entity *e)
{
    if (e->situation == SM_AIR) root_rotated(e);   // ft_80085154
    else phys_root_or_friction(w, e);               // ft_80084FA8
}

// ref: ftMr_SpecialAirHi_Phys: before the script's cmd_vars[0] the fighter falls slowly; then the climb
static void air_hi_phys(World *w, Entity *e)
{
    if (CMD_VAR(e, 0) != 0) {
        root_rotated(e);
        f32 mul = hi_a(w, e, HI_VEL_MUL);
        SELF(e).x *= mul, SELF(e).y *= mul, SELF(e).z *= mul;
    } else {
        melee_fall_step(e, hi_a(w, e, HI_GRAV), ATTR(w, e, terminal_velocity));
        deaccel_quick_air(w, e);
    }
}

// ref: ftMr_SpecialHi_Coll / ftMr_SpecialAirHi_Coll: no landing (and no ledge) while rising; then the landing with
// the special's lag (ftMr_SpecialHi_CheckLanding), or a ledge
static void hi_coll(World *w, Entity *e)
{
    if (e->situation == SM_AIR) {
        if (CMD_VAR(e, 0) == 0 || SELF(e).y >= 0.0F) {
            melee_env_air(w, e, MELEE_AIR_STAY_AIRBORNE, true);   // ft_80083B68
        } else {
            u32 flags = MELEE_AIR_PLATFORM_CB | (X(e)->ledge_cooldown ? 0 : MELEE_AIR_LEDGE);   // ft_800831CC
            if (melee_env_air(w, e, flags, melee_land_platforms(w, e)))
                melee_landingfallspecial_enter(w, e, false, hi_a(w, e, HI_LAG));
            else if (!melee_walljump(w, e))
                melee_cliff_catch(w, e);
        }
    } else if (!ground_stop(w, e)) {   // ft_80084104
        melee_fall_enter(w, e);
    }
}

// =====================================================================================================
// Down B: the Mario Tornado / Luigi Cyclone (ref: ftmariospeciallw.c, ftluigispeciallw.c)
// =====================================================================================================

// ftCollisionBox { 12, 0, { -6, +6 }, { +6, +6 } }: the spin's own ECB
static const Diamond kLwBox = { .top = 12.0F, .bottom = 0.0F, .side_y = 6.0F, .left = -6.0F, .right = 6.0F };

// ref: ftMr_SpecialLw_Enter (the ground input hops: it starts in the air state, rising by vel_y less the tap's
// speed) / ftMr_SpecialAirLw_Enter (no tap lift left in this airtime once it was charged)
static void lw_start(World *w, Entity *e, bool air)
{
    CMD_VAR(e, 2) = 0;
    melee_change_motion(w, e, fam(w, e)->airlw, MF_NONE, 0.0F, 1.0F, 0.0F);
    melee_anim_step(w, e);   // ftAnim_8006EBA4
    f32 sub = (air && *charge(w, e)) ? 0.0F : lw_a(w, e, LW_TAP_MAX);
    SELF(e).y = lw_a(w, e, LW_VEL_Y) - sub;
    clamp_self_x(e, lw_a(w, e, LW_AIR_MOMENTUM));   // ftCommon_ClampSelfVelX
    // doStartMotion
    CMD_VAR(e, 0) = 0;
    CMD_VAR(e, 1) = 0;
    MV_F(e, MV_LW_GROUNDVELX) = 0.0F;
    MV_I(e, MV_LW_UNKCOLL) = 0;
    // setGfx: efSync_Spawn(0x47C / 0x509, gobj, the root joint), ended by the next motion change (x2219_b0 = 1)
    melee_gfx_joint(w, e, is_luigi(w, e) ? 0x509 : 0x47C, MEK_ATTACH, 0, v3(0.0F, 0.0F, 0.0F), 0.0F, 0.0F, MEF_DESTROY_ON_CHANGE);
    // (the take-damage callback's TopN tilt reset and the effect hitlag callbacks: presentation)
}
static void special_lw(World *w, Entity *e) { lw_start(w, e, false); }
static void special_air_lw(World *w, Entity *e) { lw_start(w, e, true); }

static void lw_anim(World *w, Entity *e) { wait_end(w, e); }   // ft_8008A2BC

// ref: ftMr_SpecialAirLw_Anim: the script's cmd_vars[1] charges the tap lift; the end falls (with a landing lag if
// the attributes have one)
static void air_lw_anim(World *w, Entity *e)
{
    if (CMD_VAR(e, 1) != 0) {
        CMD_VAR(e, 1) = 0;
        *charge(w, e) = 1;
    }
    if (!melee_anim_remaining(e)) {
        s32 lag = lw_i(w, e, LW_LAG);
        if (lag == 0) melee_fall_enter(w, e);   // ftCo_Fall_Enter
        else melee_fallspecial_enter(w, e, 1, 0, true, 1.0F, (f32)lag);   // ftCo_80096900
    }
}

// ref: doPhys (ftMr_SpecialLw_Phys's tap): off the ground into the air state, the tap's speed capped
static void lw_to_air(World *w, Entity *e)
{
    CMD_VAR(e, 2) = 0;
    melee_to_air(e);   // ftCommon_8007D5D4
    melee_change_motion(w, e, fam(w, e)->airlw, MF_LW_SWITCH, X(e)->anim_frame, 1.0F, 0.0F);
    if (SELF(e).y > lw_a(w, e, LW_TAP_GRAV)) SELF(e).y = lw_a(w, e, LW_TAP_GRAV);   // ftCommon_ClampFallSpeed
    clamp_self_x(e, lw_a(w, e, LW_AIR_MOMENTUM));
}

// ref: ftMr_SpecialLw_Phys: the stick drives the ground speed (the target falls by friction_end a frame once the
// script's cmd_vars[0] says so); a B press while cmd_vars[2] allows it hops
static void lw_phys(World *w, Entity *e)
{
    f32 target = lw_a(w, e, LW_MOMENTUM);
    if (CMD_VAR(e, 0) != 0) {
        MV_F(e, MV_LW_GROUNDVELX) = MV_F(e, MV_LW_GROUNDVELX) - lw_a(w, e, LW_FRICTION_END);
        target += MV_F(e, MV_LW_GROUNDVELX);
        if (target < 0.0F) target = 0.0F;
    }
    ground_accel_to_lstick(e, lw_a(w, e, LW_MUL), target);
    melee_self_from_ground(w, e);
    if (CMD_VAR(e, 2) != 0 && (IN(e)->pressed & PAD_B)) {
        SELF(e).y = SELF(e).y + lw_a(w, e, LW_TAP_MAX);
        lw_to_air(w, e);
    }
}

// ref: ftMr_SpecialAirLw_Phys: a B press (cmd_vars[2], not yet charged) ascends by the tap's speed up to its cap
static void air_lw_phys(World *w, Entity *e)
{
    if (!*charge(w, e) && CMD_VAR(e, 2) != 0 && (IN(e)->pressed & PAD_B)) {
        SELF(e).y += lw_a(w, e, LW_TAP_MAX);   // ftCommon_Ascend(fp, tap_y_vel_max, tap_grav)
        if (SELF(e).y > lw_a(w, e, LW_TAP_GRAV)) SELF(e).y = lw_a(w, e, LW_TAP_GRAV);
    }
    melee_fall_basic(w, e);   // ftCommon_FallBasic
    f32 target = lw_a(w, e, LW_AIR_MOMENTUM);
    if (CMD_VAR(e, 0) != 0) {
        MV_F(e, MV_LW_GROUNDVELX) = MV_F(e, MV_LW_GROUNDVELX) - lw_a(w, e, LW_FRICTION_END);
        target += MV_F(e, MV_LW_GROUNDVELX);
        if (target < 0.0F) target = 0.0F;
    }
    drift_simple_nofriction(e, lw_a(w, e, LW_AIR_MUL), target);
}

// ref: doColl / ftLuigi_SpecialLw_UnkAngle: the spin tilts to the floor's slope while the script's cmd_vars[3] says so
static void lw_tilt(Entity *e)
{
    if (CMD_VAR(e, 3) != 0 && MV_I(e, MV_LW_UNKCOLL) != 0)
        e->pose.bone[0].r[0] = FACING(e) * melee_atan2f(e->coll.floor_normal.x, e->coll.floor_normal.y);
    else
        e->pose.bone[0].r[0] = 0.0F;
}

// ref: ftMr_SpecialLw_Coll: on its own box; off the floor it hops into the air state
static void lw_coll(World *w, Entity *e)
{
    if (e->situation == SM_GROUND) {
        if (!melee_env_ground_box(w, e, MELEE_GROUND_RUN_OFF, &kLwBox)) {   // ft_80082888
            lw_to_air(w, e);
            MV_I(e, MV_LW_UNKCOLL) = 0;
        } else {
            MV_I(e, MV_LW_UNKCOLL) = 1;
        }
    } else if (!melee_env_air_box(w, e, 0, true, &kLwBox)) {   // ft_800824A0
        lw_to_air(w, e);
        MV_I(e, MV_LW_UNKCOLL) = 0;
    } else {
        MV_I(e, MV_LW_UNKCOLL) = 1;
    }
    lw_tilt(e);
}

// ref: doAirCollIfUnk (ftMr_SpecialAirLw_Coll): a landing gives the charge back
static void air_lw_coll(World *w, Entity *e)
{
    if (melee_env_air_box(w, e, 0, true, &kLwBox)) {   // ft_800824A0
        CMD_VAR(e, 2) = 0;
        melee_land_from_air(w, e);   // ftCommon_8007D7FC
        SELF(e).y = 0.0F;
        *charge(w, e) = 0;
        melee_change_motion(w, e, fam(w, e)->lw, MF_LW_SWITCH, X(e)->anim_frame, 1.0F, 0.0F);
        f32 max = lw_a(w, e, LW_MOMENTUM);   // ftCommon_ClampGroundVel
        if (GRV(e) < -max) GRV(e) = -max;
        else if (GRV(e) > max) GRV(e) = max;
        MV_I(e, MV_LW_UNKCOLL) = 1;
    } else {
        MV_I(e, MV_LW_UNKCOLL) = 0;
    }
    lw_tilt(e);
}

// =====================================================================================================
// Luigi's side B: the Green Missile (ref: ftluigispecials.c)
// =====================================================================================================

// ref: ftLg_SpecialS_Enter / ftLg_SpecialAirS_Enter (x21EC = ftLg_SpecialS_SetVars)
static void lg_special_s(World *w, Entity *e)
{
    H(e)->cb_x21ec = CB_S_INIT;
    GRV(e) /= LGA(w, e, x18_LUIGI_GREENMISSILE_TRACTION);
    melee_change_motion(w, e, LG_MS_SSTART, MF_NONE, 0.0F, 1.0F, 0.0F);
    melee_anim_step(w, e);
}
static void lg_special_air_s(World *w, Entity *e)
{
    H(e)->cb_x21ec = CB_S_INIT;
    SELF(e).x /= LGA(w, e, x18_LUIGI_GREENMISSILE_TRACTION);
    SELF(e).y = 0.0F;
    melee_change_motion(w, e, LG_MS_AIRSSTART, MF_NONE, 0.0F, 1.0F, 0.0F);
    melee_anim_step(w, e);
}

// ref: ftLg_SpecialS_SetVars (inside the motion change): a smash input starts the charge at its rate; then the
// misfire roll, HSD_Randi(x44) == 0 (the roll is fed per call site: rng.misfire)
static void s_init(World *w, Entity *e)
{
    CMD_VAR(e, 0) = 0;
    if ((f32)IN(e)->sticky_lx < LGA(w, e, x4_LUIGI_GREENMISSILE_SMASH))   // active_sticky.lstick.x
        MV_I(e, MV_S_CHARGE) = (s32)LGA(w, e, x8_LUIGI_GREENMISSILE_CHARGE_RATE);
    else
        MV_I(e, MV_S_CHARGE) = 0;
    MV_I(e, MV_S_MISFIRE) = rng_gameplay(w, entity_index(w, e), "misfire", (u32)(s32)LGA(w, e, x44_LUIGI_GREENMISSILE_MISFIRE_CHANCE)) == 0;
}

// ref: ftLg_SpecialSStart_Anim / ftLg_SpecialAirSStart_Anim: the start's end holds the charge
static void s_start_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) melee_change_motion(w, e, LG_MS_SHOLD, (1u << 9), 0.0F, 1.0F, 0.0F);   // _Enter, KeepSfx
}
static void airs_start_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) melee_change_motion(w, e, LG_MS_AIRSHOLD, (1u << 9), 0.0F, 1.0F, 0.0F);
}

// ref: ftLg_SpecialSStart_Phys
static void s_start_phys(World *w, Entity *e)
{
    melee_gr_deaccel(e, LGA(w, e, x1C_LUIGI_GREENMISSILE_UNK2));
    melee_self_from_ground(w, e);
}
// ref: ftLg_SpecialAirSStart_Phys
static void airs_start_phys(World *w, Entity *e)
{
    if (CMD_VAR(e, 0)) melee_fall_step(e, LGA(w, e, x20_LUIGI_GREENMISSILE_FALLING_SPEED), ATTR(w, e, terminal_velocity));
    melee_self_deaccel(e, LGA(w, e, x1C_LUIGI_GREENMISSILE_UNK2));
}
static void s_start_coll(World *w, Entity *e)
{
    if (!ground_run_off(w, e)) melee_ground_to_air(w, e, LG_MS_AIRSSTART, MF_LS0);
}
static void airs_start_coll(World *w, Entity *e)
{
    if (air_landed(w, e)) melee_air_to_ground(w, e, LG_MS_SSTART, MF_LS0);
}

// ref: ftLg_SpecialSLaunch_Enter / ftLg_SpecialAirSLaunch_Enter: a misfire plays its own motion; the effect
// callbacks are presentation, the script's cmd_vars[0] is cleared and the accessory callback is dropped
static void s_launch(World *w, Entity *e, bool air)
{
    s32 msid = MV_I(e, MV_S_MISFIRE) ? (air ? LG_MS_AIRSMISFIRE : LG_MS_SMISFIRE) : (air ? LG_MS_AIRS : LG_MS_S);
    melee_change_motion(w, e, msid, MF_NONE, 0.0F, 1.0F, 0.0F);
    CMD_VAR(e, 0) = 0;
    H(e)->cb_accessory4 = MCB_NONE;
}

// ref: ftLg_SpecialSHold_Anim / ftLg_SpecialAirSHold_Anim (the charge counts up to xC)
static void s_hold_tick(World *w, Entity *e, bool air)
{
    MV_I(e, MV_S_CHARGE)++;
    if ((f32)MV_I(e, MV_S_CHARGE) > LGA(w, e, xC_LUIGI_GREENMISSILE_MAX_CHARGE_FRAMES)) s_launch(w, e, air);
}
static void s_hold_anim(World *w, Entity *e) { s_hold_tick(w, e, false); }
static void airs_hold_anim(World *w, Entity *e) { s_hold_tick(w, e, true); }
static void s_hold_iasa(World *w, Entity *e)
{
    if (!held_b(e)) s_launch(w, e, false);
}
static void airs_hold_iasa(World *w, Entity *e)
{
    if (!held_b(e)) s_launch(w, e, true);
}
static void s_hold_coll(World *w, Entity *e)
{
    if (!ground_run_off(w, e)) melee_ground_to_air(w, e, LG_MS_AIRSHOLD, MF_LS1);
}
static void airs_hold_coll(World *w, Entity *e)
{
    if (air_landed(w, e)) melee_air_to_ground(w, e, LG_MS_SHOLD, MF_LS1);
}

// ref: ftLg_SpecialSFly_Enter: the flight's speed and rise from the charge (a misfire's are the attributes')
static void s_fly(World *w, Entity *e)
{
    bool misfire = MV_I(e, MV_S_MISFIRE) != 0;
    f32 charge_f = (f32)MV_I(e, MV_S_CHARGE);
    CMD_VAR(e, 0) = 0;
    if (misfire) SELF(e).x = LGA(w, e, x48_LUIGI_GREENMISSILE_MISFIRE_VEL_X);
    else SELF(e).x = LGA(w, e, x28_LUIGI_GREENMISSILE_MUL_X) * charge_f + LGA(w, e, x24_LUIGI_GREENMISSILE_VEL_X);
    SELF(e).x *= FACING(e);
    if (misfire) {
        SELF(e).y = LGA(w, e, x4C_LUIGI_GREENMISSILE_MISFIRE_VEL_Y);
    } else {
        f32 vel_y = LGA(w, e, x2C_LUIGI_GREENMISSILE_VEL_Y);
        SELF(e).y = 0.5F * vel_y + vel_y * (0.5F * charge_f / LGA(w, e, xC_LUIGI_GREENMISSILE_MAX_CHARGE_FRAMES));
    }
    melee_change_motion(w, e, LG_MS_AIRS2, MF_LS3, X(e)->anim_frame, 1.0F, 0.0F);
    // x21F8 = ftCommon_8007F76C (a reversing hit's turn): not simulated (melee_hit.c)
    H(e)->cb_deal_dmg = CB_S_HIT;
}

// ref: ftLg_SpecialS_Anim / ftLg_SpecialAirS_Anim / the misfire's: the hitbox takes the charge's damage
// (ftColl_8007ABD0); the script's cmd_vars[0] starts the flight
static void s_launch_tick(World *w, Entity *e, bool air)
{
    if (!MV_I(e, MV_S_MISFIRE) && e->hit.hb[0].state != SM_HB_OFF) {
        f32 dmg = (f32)MV_I(e, MV_S_CHARGE) * LGA(w, e, x14_LUIGI_GREENMISSILE_DAMAGE_SLOPE) +
                  LGA(w, e, x10_LUIGI_GREENMISSILE_DAMAGE_TILT);
        melee_hitbox_set_damage(w, e, 0, (u32)dmg);
    }
    if (CMD_VAR(e, 0)) {
        if (!air) melee_to_air(e);   // ftCommon_8007D5D4
        s_fly(w, e);
    }
}
static void s_launch_anim(World *w, Entity *e) { s_launch_tick(w, e, false); }
static void airs_launch_anim(World *w, Entity *e) { s_launch_tick(w, e, true); }
static void s_launch_coll(World *w, Entity *e)
{
    if (!ground_run_off(w, e)) melee_ground_to_air(w, e, LG_MS_AIRS, MF_LS2);
}
static void airs_launch_coll(World *w, Entity *e)
{
    if (air_landed(w, e)) melee_air_to_ground(w, e, LG_MS_S, MF_LS2);
}
// the misfire's states: the same coll, but ground friction in the air as well (ftLg_SpecialAirSMisfire_Phys)
static void s_misfire_coll(World *w, Entity *e)
{
    if (!ground_run_off(w, e)) melee_ground_to_air(w, e, LG_MS_AIRSMISFIRE, MF_LS2);
}
static void airs_misfire_coll(World *w, Entity *e)
{
    if (air_landed(w, e)) melee_air_to_ground(w, e, LG_MS_SMISFIRE, MF_LS2);
}

// ref: ftLg_SpecialSEnd_Enter (landing / ground) and ftLg_SpecialAirSEnd_Enter (air): the end, its speed divided
static void s_end_enter(World *w, Entity *e)
{
    CMD_VAR(e, 0) = 0;
    GRV(e) /= LGA(w, e, x38_LUIGI_GREENMISSILE_FRICTION_END);
    melee_change_motion(w, e, LG_MS_SEND, MF_NONE, 0.0F, 1.0F, 0.0F);
}
static void air_end_enter(World *w, Entity *e)
{
    CMD_VAR(e, 0) = 0;
    SELF(e).x /= LGA(w, e, x38_LUIGI_GREENMISSILE_FRICTION_END);
    melee_change_motion(w, e, LG_MS_AIRSEND, MF_NONE, 0.0F, 1.0F, 0.0F);
}

// ref: ftLg_SpecialS_OnGiveDamage (deal_dmg_cb): the flight stops at the hit
static void s_hit(World *w, Entity *e)
{
    SELF(e).x = 0.0F;
    if (SELF(e).y >= 0.0F) SELF(e).y = 0.0F;
    air_end_enter(w, e);
}

// ref: ftLg_SpecialAirS2_Anim / _Phys / _Coll (the flight; the ground S2 has no code)
static void airs2_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) air_end_enter(w, e);
}
static void airs2_phys(World *w, Entity *e)
{
    bool v = CMD_VAR(e, 0) != 0;
    melee_fall_step(e, v ? LGA(w, e, x40_LUIGI_GREENMISSILE_GRAVITY_MUL) : LGA(w, e, x30_LUIGI_GREENMISSILE_MUL_Y),
                    LGA(w, e, x34_LUIGI_GREENMISSILE_GRAVITY_START));
    if (v) melee_self_deaccel(e, LGA(w, e, x3C_LUIGI_GREENMISSILE_X_DECEL));
}
static void airs2_coll(World *w, Entity *e)
{
    if (air_landed(w, e)) {
        melee_land_from_air(w, e);   // ftCommon_8007D7FC
        s_end_enter(w, e);
    }
    if (walled(e)) air_end_enter(w, e);
}
static void nop(World *w, Entity *e) { (void)w, (void)e; }

// ref: ftLg_SpecialSEnd_* / ftLg_SpecialAirSEnd_*
static void s_end_anim(World *w, Entity *e) { wait_end(w, e); }
static void airs_end_anim(World *w, Entity *e) { fall_end(w, e); }
static void s_end_phys(World *w, Entity *e)
{
    melee_gr_deaccel(e, LGA(w, e, x3C_LUIGI_GREENMISSILE_X_DECEL));
    melee_self_from_ground(w, e);
}
static void airs_end_phys(World *w, Entity *e)
{
    melee_fall_step(e, LGA(w, e, x40_LUIGI_GREENMISSILE_GRAVITY_MUL), ATTR(w, e, terminal_velocity));
    melee_self_deaccel(e, LGA(w, e, x3C_LUIGI_GREENMISSILE_X_DECEL));
}
static void s_end_coll(World *w, Entity *e)
{
    if (!ground_run_off(w, e)) melee_fall_enter(w, e);   // ftCo_Fall_Enter
}
static void airs_end_coll(World *w, Entity *e)
{
    if (!air_landed(w, e)) return;
    melee_land_from_air(w, e);
    s_end_enter(w, e);
}

// =====================================================================================================
// the rows
// =====================================================================================================

static void callback(World *w, Entity *e, u32 id, Entity *other)
{
    (void)other;
    switch (id) {
    case CB_CREATE_CAPE: create_cape(w, e); break;
    case CB_FIRE: fire(w, e); break;
    case CB_S_INIT: s_init(w, e); break;
    case CB_S_HIT: s_hit(w, e); break;
    case CB_APPEAL_REMOVE: appeal_remove(w, e); break;
    default: break;
    }
}

// ref: ftCo_Landing.c:ftCo_Landing_Enter (Mario's and Dr. Mario's resets; Luigi has none)
static void on_landing(World *w, Entity *e, bool allow_interrupt)
{
    (void)w, (void)allow_interrupt;
    FV(e)->tornado_charge = 0;
    FV(e)->cape_boost = 0;
}

// ref: ftMr_Init_OnDeath
static void on_death(World *w, Entity *e)
{
    (void)w;
    MarioVars *v = FV(e);
    v->vitamin_curr = v->vitamin_prev = 9;
    v->tornado_charge = v->cape_boost = v->cape = 0;
}
static void on_spawn(World *w, Entity *e) { on_death(w, e); }

// (ftLg_Init_OnDeath resets x2234 only: nothing here reads it. The cyclone's x222C is never reset: divergence
// melee.luigi.cyclone-ub, which ours starts at 0.)

#define ST(id, sm, name, move, anim_, iasa_, phys_, coll_) \
    [(id) - MS_COUNT] = { { name, id, -1, anim_, iasa_, phys_, coll_ }, sm, move }
static const MeleeStateDef kStates[MR_MS_SELFCOUNT] = {
    // Dr. Mario's taunt (ftdrmario.c: ftCo_SM_AppealSR / SL, ftDr_AppealS_*: ft_80084F3C, ft_80084280)
    ST(MR_MS_APPEALSR, 239, "AppealSR", MOVE_DEFAULT, dr_appeal_anim, melee_appeal_interrupt, melee_phys_ground_friction,
       melee_coll_teeter),
    ST(MR_MS_APPEALSL, 240, "AppealSL", MOVE_DEFAULT, dr_appeal_anim, melee_appeal_interrupt, melee_phys_ground_friction,
       melee_coll_teeter),
    ST(MR_MS_N, MR_SM_N, "SpecialN", MOVE_N, n_anim, n_iasa, n_phys, n_coll),
    ST(MR_MS_AIRN, MR_SM_AIRN, "SpecialAirN", MOVE_N, airn_anim, airn_iasa, airn_phys, airn_coll),
    ST(MR_MS_SPECIALS, MR_SM_SPECIALS, "SpecialS", MOVE_SPECIALS, anim, NULL, phys, coll),
    ST(MR_MS_SPECIALAIRS, MR_SM_SPECIALAIRS, "SpecialAirS", MOVE_SPECIALS, air_anim, NULL, air_phys, air_coll),
    ST(MR_MS_HI, MR_SM_HI, "SpecialHi", MOVE_HI, hi_anim, hi_iasa, hi_phys, hi_coll),
    ST(MR_MS_AIRHI, MR_SM_AIRHI, "SpecialAirHi", MOVE_HI, hi_anim, hi_iasa, air_hi_phys, hi_coll),
    ST(MR_MS_LW, MR_SM_LW, "SpecialLw", MOVE_LW, lw_anim, NULL, lw_phys, lw_coll),
    ST(MR_MS_AIRLW, MR_SM_AIRLW, "SpecialAirLw", MOVE_LW, air_lw_anim, NULL, air_lw_phys, air_lw_coll),
};

static const MeleeStateDef kLuigiStates[LG_MS_SELFCOUNT] = {
    ST(LG_MS_N, LG_SM_N, "SpecialN", MOVE_N, n_anim, n_iasa, n_phys, n_coll),
    ST(LG_MS_AIRN, LG_SM_AIRN, "SpecialAirN", MOVE_N, airn_anim, airn_iasa, airn_phys, airn_coll),
    ST(LG_MS_SSTART, LG_SM_SSTART, "SpecialSStart", MOVE_SPECIALS, s_start_anim, NULL, s_start_phys, s_start_coll),
    ST(LG_MS_SHOLD, LG_SM_SHOLD, "SpecialSHold", MOVE_SPECIALS, s_hold_anim, s_hold_iasa, melee_phys_ground_friction,
       s_hold_coll),
    ST(LG_MS_S2, LG_SM_S2, "SpecialS2", MOVE_SPECIALS, nop, NULL, nop, nop),
    ST(LG_MS_SEND, LG_SM_SEND, "SpecialSEnd", MOVE_SPECIALS, s_end_anim, NULL, s_end_phys, s_end_coll),
    ST(LG_MS_S, LG_SM_S, "SpecialS", MOVE_SPECIALS, s_launch_anim, NULL, melee_phys_ground_friction, s_launch_coll),
    ST(LG_MS_SMISFIRE, LG_SM_SMISFIRE, "SpecialSMisfire", MOVE_SPECIALS, s_launch_anim, NULL, melee_phys_ground_friction,
       s_misfire_coll),
    ST(LG_MS_AIRSSTART, LG_SM_AIRSSTART, "SpecialAirSStart", MOVE_SPECIALS, airs_start_anim, NULL, airs_start_phys,
       airs_start_coll),
    ST(LG_MS_AIRSHOLD, LG_SM_AIRSHOLD, "SpecialAirSHold", MOVE_SPECIALS, airs_hold_anim, airs_hold_iasa,
       melee_phys_air_hitstun, airs_hold_coll),
    ST(LG_MS_AIRS2, LG_SM_S2, "SpecialAirS2", MOVE_SPECIALS, airs2_anim, NULL, airs2_phys, airs2_coll),
    ST(LG_MS_AIRSEND, LG_SM_AIRSEND, "SpecialAirSEnd", MOVE_SPECIALS, airs_end_anim, NULL, airs_end_phys, airs_end_coll),
    ST(LG_MS_AIRS, LG_SM_AIRS, "SpecialAirS", MOVE_SPECIALS, airs_launch_anim, NULL, melee_phys_air_hitstun,
       airs_launch_coll),
    ST(LG_MS_AIRSMISFIRE, LG_SM_AIRSMISFIRE, "SpecialAirSMisfire", MOVE_SPECIALS, airs_launch_anim, NULL,
       melee_phys_ground_friction, airs_misfire_coll),
    ST(LG_MS_HI, LG_SM_HI, "SpecialHi", MOVE_HI, hi_anim, hi_iasa, hi_phys, hi_coll),
    ST(LG_MS_AIRHI, LG_SM_AIRHI, "SpecialAirHi", MOVE_HI, hi_anim, hi_iasa, air_hi_phys, hi_coll),
    ST(LG_MS_LW, LG_SM_LW, "SpecialLw", MOVE_LW, lw_anim, NULL, lw_phys, lw_coll),
    ST(LG_MS_AIRLW, LG_SM_AIRLW, "SpecialAirLw", MOVE_LW, air_lw_anim, NULL, air_lw_phys, air_lw_coll),
};

static const MeleeItemDef kCape = { .kind = IT_MARIO_CAPE, .name = "mario_cape", .cosmetic = true };
static const MeleeItemDef kSheet = { .kind = IT_DRMARIO_SHEET, .name = "drmario_sheet", .cosmetic = true };
// ftMr_Init_OnLoad: items[0] the fireball, items[2] the cape; ftDr_Init_OnLoad: items[1] the pill, items[3] the
// sheet; ftLg_Init_OnLoad: items[0] the fireball
static const MeleeItemDef *const kMarioItems[] = { &kFireball, NULL, &kCape };
static const MeleeItemDef *const kDrMarioItems[] = { NULL, &kPill, NULL, &kSheet };
static const MeleeItemDef *const kLuigiItems[] = { &kLuigiFireball };

const MeleeSpecials kMeleeSpecialsMario = {
    .special_n = special_n, .special_s = s_enter, .special_hi = special_hi, .special_lw = special_lw,
    .special_air_n = special_air_n, .special_air_s = air_s_enter, .special_air_hi = special_air_hi,
    .special_air_lw = special_air_lw,
    .states = kStates,
    .nstates = MR_MS_SELFCOUNT,
    .on_spawn = on_spawn,
    .on_landing = on_landing,
    .on_death = on_death,
    .callback = callback,
    .items = kMarioItems,
    .nitems = 3,
};

const MeleeSpecials kMeleeSpecialsDrMario = {
    .special_n = special_n, .special_s = s_enter, .special_hi = special_hi, .special_lw = special_lw,
    .special_air_n = special_air_n, .special_air_s = air_s_enter, .special_air_hi = special_air_hi,
    .special_air_lw = special_air_lw,
    .states = kStates,
    .nstates = MR_MS_SELFCOUNT,
    .on_spawn = on_spawn,
    .on_landing = on_landing,
    .on_death = on_death,
    .on_ko = appeal_remove,   // death2_cb ftDr_Init_80149540 (set while the taunt pill is out; nothing to do otherwise)
    .appeal = dr_appeal,
    .callback = callback,
    .items = kDrMarioItems,
    .nitems = 4,
};

const MeleeSpecials kMeleeSpecialsLuigi = {
    .special_n = special_n, .special_s = lg_special_s, .special_hi = special_hi, .special_lw = special_lw,
    .special_air_n = special_air_n, .special_air_s = lg_special_air_s, .special_air_hi = special_air_hi,
    .special_air_lw = special_air_lw,
    .states = kLuigiStates,
    .nstates = LG_MS_SELFCOUNT,
    .callback = callback,
    .items = kLuigiItems,
    .nitems = 1,
};

// =====================================================================================================
// Kirby's copies (ref: ftKirby/ftkirbyspecialmario.c, ftkirbyspecialluigi.c): the same neutral specials under his motion ids,
// animations (ftKb_SM_MrSpecialN ..) and item kinds (It_Kind_Kirby_MarioFire ..); the code is the one above
// =====================================================================================================
// (their FtMoveIds are the hat's own: KbSpecialNMr 22, KbSpecialNLg 37, KbSpecialNDr 41)
#define KB_ST(id, sm, name, move, anim_, iasa_, phys_, coll_) { { name, id, -1, anim_, iasa_, phys_, coll_ }, sm, move }
const MeleeStateDef kMeleeKbMarioStates[6] = {
    KB_ST(399, 338, "MrSpecialN", 22, n_anim, n_iasa, n_phys, n_coll),
    KB_ST(400, 339, "MrSpecialAirN", 22, airn_anim, airn_iasa, airn_phys, airn_coll),
    KB_ST(431, 366, "LgSpecialN", 37, n_anim, n_iasa, n_phys, n_coll),
    KB_ST(432, 367, "LgSpecialAirN", 37, airn_anim, airn_iasa, airn_phys, airn_coll),
    KB_ST(512, 447, "DrSpecialN", 41, n_anim, n_iasa, n_phys, n_coll),
    KB_ST(513, 448, "DrSpecialAirN", 41, airn_anim, airn_iasa, airn_phys, airn_coll),
};
#undef KB_ST
const MeleeItemDef kMeleeKbMarioFire = FIREBALL(kFireStates, IT_KIRBY_MARIOFIRE, "kirby_mario_fire");
const MeleeItemDef kMeleeKbLuigiFire = FIREBALL(kLuigiFireStates, IT_KIRBY_LUIGIFIRE, "kirby_luigi_fire");
const MeleeItemDef kMeleeKbDrVitamin = {
    .kind = IT_KIRBY_DRMARIOVITAMIN, .name = "kirby_drmario_pill", .states = kPillStates, .nstates = 1, .dmg_dealt = fb_destroy,
    .reflected = fb_reflected, .clanked = fb_destroy, .absorbed = fb_destroy, .shield_bounced = fb_destroy,
    .hit_shield = fb_destroy, .draw_face = pill_face, .anim_frames = 1, .draw_anim = true,
    .art_flags = SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE,
};
// the entries of the neutral special for the hat of `kind` (ftKb_Init_803C9DD0 / 803C9E54)
void melee_kb_mario_enter(World *w, Entity *e) { special_n(w, e); }
void melee_kb_mario_enter_air(World *w, Entity *e) { special_air_n(w, e); }
void melee_kb_mario_callback(World *w, Entity *e, u32 id, Entity *other) { callback(w, e, id, other); }
