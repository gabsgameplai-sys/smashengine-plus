// melee_ft_tele.c — Zelda's Farore's Wind and Sheik's Vanish (up B): one move written twice in the game, once
// per fighter, with the same shape and attributes 0x10 apart. Start0 (a short wind-up, the stick read at its
// end), Start1 (the travel: invisible and intangible, a fixed speed along the stick for a fixed number of
// frames, the speed from the stick's magnitude) and Hi (the arrival and the helpless fall).
//
// ref: melee src/melee/ft/kinds/ftZelda/ftzeldaspecialhi.c (ftZd_SpecialHi_*, ftZd_SpecialAirHi_*),
// ftSeak/ftseakspecialhi.c (ftSk_SpecialHi_*, ftSk_SpecialAirHi_*); the Vanish smoke itseakvanish.c.
// Hand-ported: the two fighters' attributes ftZelda_DatAttrs x38..x6C and ftSeakAttributes x2C..x5C, read by
// offset (Zelda's offset, or minus 0x10 for Sheik).
//
// The fighters' states are the shared callbacks below; the entry points and the state table macro are in
// melee_specials.h.
#include "melee_effect.h"
#include "melee_env.h"
#include "melee_game.h"
#include "melee_hit.h"
#include "melee_math.h"
#include "melee_sound.h"
#include "melee_specials.h"

#define X(e) melee_ext(e)
#define H(e) (&melee_ext(e)->h)
#define IN(e) (&melee_ext(e)->in)
#define FACING(e) ((f32)(e)->posture.facing)
#define SELF(e) ((e)->kin.ch[KIN_SELF])
#define GRV(e) ((e)->kin.ch[KIN_SELF_GROUND].x)
#define LSX(e) (IN(e)->lstick[0][0])
#define LSY(e) (IN(e)->lstick[0][1])
#define HALF_PI32 1.5707964F
#define DEG2RAD 0.017453292F

// mv.zd.specialhi / mv.sk.specialhi (and the saved speeds, mv.zd.specialhi.x10.. / mv.co.*)
enum { MV_FRAMES = 0x0, MV_STICK_X = 0x4, MV_STICK_Y = 0x8, MV_AIRTIME = 0xC, MV_SAVE_X = 0x10, MV_SAVE_Y = 0x14,
       MV_SAVE_GR = 0x18 };

typedef struct TeleDef {
    bool zelda;
    bool mewtwo;   // Teleport (ref: ftmewtwospecialhi.c): Zelda's move with the attributes 8 on, a different effect
    s32 ms;   // SpecialHiStart_0; then Start_1, Hi, AirStart_0, AirStart_1, AirHi
} TeleDef;
enum { IT_SEAK_VANISH = 85 };   // ItemKind (it/forward.h)

static const TeleDef kZeldaTele = { true, false, 349 };
static const TeleDef kSheikTele = { false, false, 355 };
static const TeleDef kMewtwoTele = { true, true, 353 };   // ftMt_MS_SpecialHiStart, HiLost, Hi, AirHiStart, AirHiLost, AirHi

enum { S0, S1, HI, AS0, AS1, AHI };
static const TeleDef *td(const World *w, const Entity *e)
{
    s32 k = melee_char(w, e)->base.kind;
    return k == MELEE_FT_MEWTWO ? &kMewtwoTele : k == MELEE_FT_ZELDA ? &kZeldaTele : &kSheikTele;
}
static s32 st(const World *w, const Entity *e, s32 which) { return td(w, e)->ms + which; }

// The attribute at Zelda's offset `off` (Sheik's is 0x10 less, Mewtwo's 8 more: ftMewtwoAttributes x40..x74)
static u32 tele_off(const World *w, const Entity *e, u32 off)
{
    const TeleDef *d = td(w, e);
    return d->mewtwo ? off + 8 : d->zelda ? off : off - 0x10;
}
static f32 af(const World *w, const Entity *e, u32 off)
{
    return be_f32(melee_special_attr(w, e) + tele_off(w, e, off));
}
static s32 ai(const World *w, const Entity *e, u32 off)
{
    return be_s32(melee_special_attr(w, e) + tele_off(w, e, off));
}
enum {
    A_FALL_GRAV = 0x40, A_FALL_TERM = 0x44, A_FRAMES = 0x48, A_LAND_COUNT = 0x4C, A_STICK_MIN = 0x50, A_SPEED_MUL = 0x54,
    A_SPEED_ADD = 0x58, A_DRIFT_MUL = 0x5C, A_ANGLE = 0x60, A_END_MUL = 0x64, A_END_MOBILITY = 0x68, A_END_LAG = 0x6C,
};

// Ft_MF_* the travel's transitions pass: 0x0C4C508E (ground-air collision bits, KeepGfx, KeepColAnimHitStatus,
// SkipHit); the arrival's 0x0C4C508A leaves the hit status out
#define MF_TELE_COLL (MF_GROUND_AIR_COLL | MF_KEEP_GFX | MF_KEEP_HIT_STATUS | MF_SKIP_HIT)
#define MF_TELE_END (MF_GROUND_AIR_COLL | MF_KEEP_GFX | MF_SKIP_HIT)

static void change(World *w, Entity *e, s32 msid, u32 flags, f32 start, f32 rate)
{
    melee_change_motion(w, e, msid, flags, start, rate, 0.0F);
}

static bool ground_run_off(World *w, Entity *e) { return melee_env_ground(w, e, MELEE_GROUND_RUN_OFF, 5); }    // ft_80082708
static bool ground_stop(World *w, Entity *e) { return melee_env_ground(w, e, MELEE_GROUND_STOP, 5); }          // ft_800827A0
// ref: ft_CheckGroundAndLedge(gobj, facing): true when it landed
static bool air_landed_ledge(World *w, Entity *e)
{
    return melee_env_air(w, e, X(e)->ledge_cooldown ? 0 : MELEE_AIR_LEDGE, true);
}
static bool walled(Entity *e)
{
    return (X(e)->env_flags & (MELEE_COLLIDE_LWALL_MASK | MELEE_COLLIDE_RWALL_MASK)) != 0;
}

// ref: lbvector.c:lbVector_AngleXY
static f32 angle_xy(Vec2 a, Vec2 b)
{
    f32 d = sm_sqrtf(a.x * a.x + a.y * a.y) * sm_sqrtf(b.x * b.x + b.y * b.y);
    if (d == 0.0F) return 0.0F;
    d = (a.x * b.x + a.y * b.y) / d;
    if (d > 1.0F) d = 1.0F;
    if (d < -1.0F) d = -1.0F;
    return melee_acosf(d);
}

// ref: the hand-inlined square root of the stick (a frsqrte refinement), clamped to 1
static f32 stick_mag(Entity *e)
{
    f32 m = sm_sqrtf(LSX(e) * LSX(e) + LSY(e) * LSY(e));
    return m > 1.0F ? 1.0F : m;
}

// --- the accessory callbacks: the effects (presentation) and Sheik's smoke (cosmetic item) ------------------

// Fighter.x2219_b0: a state's effect was spawned (not twice in a motion that keeps its effects)
#define TELE_FX_B0 (1 << 9)
void melee_tele_on_motion(World *w, Entity *e, u32 mflags)
{
    (void)w;
    if (!(mflags & MF_KEEP_GFX)) H(e)->throw_flags &= ~TELE_FX_B0;
}

// ref: ftZd_SpecialHi_801396E0 (1270 on the ground, 1271 in the air, at TopN), once a motion
static void zelda_start_fx(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    if (!(h->throw_flags & TELE_FX_B0)) {
        if (td(w, e)->mewtwo)   // ref: ftMt_SpecialHi_SetStartGFX: efSync_Spawn(0x4E8, gobj, WaistN (joint 5))
            melee_gfx_joint(w, e, 0x4E8, MEK_POS, 5, v3(0, 0, 0), 0.0F, 0.0F, 0);
        else
            melee_gfx_joint(w, e, e->situation == SM_GROUND ? 1270 : 1271, MEK_ATTACH, 0, v3(0, 0, 0), 0.0F, 0.0F, 0);
        h->throw_flags |= TELE_FX_B0;
    }
    h->cb_accessory4 = MCB_NONE;
}
// ref: ftZd_SpecialHi_8013979C / ftSk_SpecialHi fn_80113038: the arrival's puff at HipN (1285)
static void arrival_fx(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    if (!(h->throw_flags & TELE_FX_B0)) {
        if (!td(w, e)->mewtwo) melee_gfx_joint(w, e, 1285, MEK_POS, FTPART_HIPN, v3(0, 0, 0), 0.0F, 0.0F, 0);   // Mewtwo's only sets the flag
        h->throw_flags |= TELE_FX_B0;
    }
    h->cb_accessory4 = MCB_NONE;
}
// --- Sheik's Vanish burst (ref: itseakvanish.c) ----------------------------------------------------------------

// The burst the departure leaves (itSeakVanish: a fire hitbox of 12 that shrinks over its first frames, its script's
// state 0). Its life is ItemCommonData.xF8 frames; it_802751D8 counts it down. It survives what it hits.
static bool vanish_anim(World *w, Entity *it)
{
    (void)w;
    return article_tick_life(it);   // it_802751D8
}
static bool vanish_dmg_dealt(World *w, Entity *it)
{
    (void)w, (void)it;
    return false;   // itSeakVanish_Logic42_DmgDealt
}
static const MeleeItemState kVanishStates[] = { { vanish_anim, NULL, NULL } };
const MeleeItemDef kMeleeSeakVanishItem = {
    .kind = IT_SEAK_VANISH, .name = "seak_vanish", .states = kVanishStates, .nstates = 1, .dmg_dealt = vanish_dmg_dealt,
    .art_flags = SM_ARTF_PIERCE,
};

// ref: it_802B1C60 + it_802B1D40: spawned at HipN (z = 0), owned by the fighter, its life ItemCommonData.xF8 (it_8027518C)
static void vanish_spawn(World *w, Entity *e)
{
    Vec3 pos = melee_joint_point(w, e, melee_part_joint(w, e, FTPART_HIPN), v3(0.0F, 0.0F, 0.0F));
    pos.z = 0.0F;
    MeleeItemSpawn s = { IT_SEAK_VANISH, e, pos, FACING(e), -1, false };
    Entity *it = melee_item_spawn(w, &s);
    if (!it) return;
    const u8 *itco = data_ptr(world_data(w, SM_GAME_MELEE), world_assets(w)->game_words[SM_GAME_MELEE][MELEE_WORD_ITCO]);
    melee_item_set_lifetime(w, it, ItemCommonData_xF8(itco));
    melee_item(it)->flags |= MIT_QUIET;   // it_8027518C: xDCF.b2
    melee_item_set_state(w, it, 0);
}

// ref: ftSk_SpecialHi fn_80112ED8: the burst (ftSk_SpecialHi_80112F48), the effect 1284 at HipN (80112FA8) and the
// sound 115, once a motion
static void sheik_vanish_fx(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    if (!(h->throw_flags & TELE_FX_B0)) {
        vanish_spawn(w, e);
        melee_gfx_joint(w, e, 1284, MEK_POS, FTPART_HIPN, v3(0, 0, 0), 0.0F, 0.0F, 0);
        h->throw_flags |= TELE_FX_B0;
        melee_sfx_play(w, e, 115, 127, 64);
    }
    h->cb_accessory4 = MCB_NONE;
}

void melee_tele_callback(World *w, Entity *e, u32 id)
{
    if (id == MELEE_CB_TELE_START) zelda_start_fx(w, e);
    else if (id == MELEE_CB_TELE_VANISH) sheik_vanish_fx(w, e);
    else if (id == MELEE_CB_TELE_ARRIVE) arrival_fx(w, e);
}

static void set_start_cb(World *w, Entity *e)
{
    H(e)->cb_accessory4 = td(w, e)->zelda ? MELEE_CB_TELE_START : MCB_NONE;
}
static void set_travel_cb(World *w, Entity *e)
{
    if (!td(w, e)->zelda) H(e)->cb_accessory4 = MELEE_CB_TELE_VANISH;
}

// --- entry -------------------------------------------------------------------------------------------------

static void enter(World *w, Entity *e, bool air)
{
    const TeleDef *d = td(w, e);
    if (d->zelda) {
        if (!air) {
            GRV(e) = SELF(e).y = SELF(e).x = 0.0F;
        } else {
            SELF(e).x /= af(w, e, 0x38);
            SELF(e).y /= af(w, e, 0x3C);
        }
    } else if (air) {
        SELF(e).y = be_f32(melee_special_attr(w, e) + 0x2C);   // ftSeakAttributes.self_vel_y
    }
    change(w, e, d->ms + (air ? AS0 : S0), MF_NONE, 0.0F, 1.0F);
    melee_anim_step(w, e);
    CMD_VAR(e, 0) = 0;
    MV_I(e, MV_AIRTIME) = 0;
    if (d->zelda) set_start_cb(w, e);
}
void melee_tele_enter(World *w, Entity *e) { enter(w, e, false); }
void melee_tele_air_enter(World *w, Entity *e) { enter(w, e, true); }

// --- the travel's start (ref: ftZd_SpecialHi_8013A058 / 8013A244, ftSk_SpecialHi_80113838 / 80113A30) -------------

// The common tail: x0 = the frames, every jump spent, no ground-hazard check (x2223_b4), intangible, invisible
static void travel_tail(World *w, Entity *e)
{
    MV_I(e, MV_FRAMES) = ai(w, e, A_FRAMES);
    e->fighter.jumps_used = ATTR(w, e, max_jumps);
    melee_body_set(e, 2);                 // ftColl_8007B62C(gobj, 2)
    X(e)->invisible = 1;
    set_travel_cb(w, e);
}

static void air_zip(World *w, Entity *e);

static void ground_zip(World *w, Entity *e)
{
    f32 mag = stick_mag(e);
    if (!(mag < af(w, e, A_STICK_MIN))) {
        Vec2 dir = { LSX(e), LSY(e) };
        if (!(angle_xy(e->coll.floor_normal, dir) < HALF_PI32) && !melee_platform_pass(w, e)) {
            melee_update_facing(e);
            f32 ang = melee_atan2f(LSY(e), LSX(e) * FACING(e));
            MV_F(e, MV_STICK_X) = dir.x;
            MV_F(e, MV_STICK_Y) = dir.y;
            f32 sp = ((af(w, e, A_SPEED_MUL) * mag) + af(w, e, A_SPEED_ADD)) * melee_cosf(ang);
            GRV(e) = FACING(e) * sp;
            change(w, e, st(w, e, S1), MF_NONE, 35.0F, 1.0F);
            melee_anim_step(w, e);
            melee_set_anim_rate(e, 0.0F);
            travel_tail(w, e);
            return;
        }
    }
    melee_to_air_all_jumps(w, e);   // ftCommon_8007D60C
    air_zip(w, e);
}

static void air_zip(World *w, Entity *e)
{
    f32 mag = stick_mag(e), ang;
    if (mag > af(w, e, A_STICK_MIN)) {
        if (sm_absf(LSX(e)) > 0.001F) melee_update_facing(e);
        ang = melee_atan2f(LSY(e), LSX(e) * FACING(e));
        MV_F(e, MV_STICK_X) = LSX(e);
        MV_F(e, MV_STICK_Y) = LSY(e);
    } else {
        if (sm_absf(LSX(e)) > CD(w, horizontal_stick_deadzone)) melee_update_facing(e);   // ftCommon_8007DA24
        ang = HALF_PI32;
        MV_F(e, MV_STICK_X) = 0.0F;
        MV_F(e, MV_STICK_Y) = mag = 1.0F;
    }
    f32 sp = (af(w, e, A_SPEED_MUL) * mag) + af(w, e, A_SPEED_ADD);
    SELF(e).x = FACING(e) * (sp * melee_cosf(ang));
    SELF(e).y = ((af(w, e, A_SPEED_MUL) * mag) + af(w, e, A_SPEED_ADD)) * melee_sinf(ang);
    change(w, e, st(w, e, AS1), MF_NONE, 35.0F, 1.0F);
    melee_anim_step(w, e);
    melee_set_anim_rate(e, 0.0F);
    travel_tail(w, e);
}

// --- the arrival (ref: ftZd_SpecialHi_8013A6A8 / 8013A764, ftSk_SpecialHi_80113EAC / 80113F68) -------------------

// The travel ends: the speed is kept (and cut by the end multiplier) and the fighter shows again. Zelda's saved
// speeds are mv.zd.specialhi.x10/x18, Sheik's mv.co.* (the same here).
static void zip_end(World *w, Entity *e, bool air)
{
    change(w, e, st(w, e, air ? AHI : HI), MF_NONE, 0.0F, 1.0F);
    melee_anim_step(w, e);
    MV_F(e, MV_SAVE_X) = SELF(e).x;
    MV_F(e, MV_SAVE_Y) = SELF(e).y;
    MV_F(e, MV_SAVE_GR) = GRV(e);
    SELF(e).y = SELF(e).x = GRV(e) = 0.0F;
    X(e)->invisible = 0;
    H(e)->cb_accessory4 = MELEE_CB_TELE_ARRIVE;
    f32 mul = af(w, e, A_END_MUL);
    if (air) {
        SELF(e).x = MV_F(e, MV_SAVE_X) * mul;
        SELF(e).y = MV_F(e, MV_SAVE_Y) * mul;
    } else {
        GRV(e) = MV_F(e, MV_SAVE_GR) * mul;
    }
}

// Start0 -> the other situation (ftZd_SpecialHi_80139B44 / 80139BB0, ftSk_SpecialHi_80113324 / 80113390)
static void start0_cb(World *w, Entity *e)
{
    H(e)->cb_accessory4 = td(w, e)->zelda ? MELEE_CB_TELE_START : MELEE_CB_TELE_VANISH;
}

// --- the states (ref: ftZd_SpecialHiStart_0_*, ... ftSk_SpecialAirHi_*) -------------------------------------------

void melee_tele_start0_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) ground_zip(w, e);
}
void melee_tele_air_start0_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) air_zip(w, e);
}
void melee_tele_air_start0_phys(World *w, Entity *e)
{
    melee_fall_step(e, af(w, e, A_FALL_GRAV), af(w, e, A_FALL_TERM));
    if (td(w, e)->zelda) melee_self_deaccel(e, ATTR(w, e, aerial_friction));   // ftCommon_CalcSelfAccel_DeaccelAir
    else melee_drift(w, e);                                                      // ftCommon_CalcSelfAccel_Drift
}
void melee_tele_start0_coll(World *w, Entity *e)
{
    if (ground_run_off(w, e)) return;
    melee_to_air_all_jumps(w, e);   // ftCommon_8007D60C
    change(w, e, st(w, e, AS0), MF_TELE_COLL, X(e)->anim_frame, 1.0F);
    start0_cb(w, e);
}
void melee_tele_air_start0_coll(World *w, Entity *e)
{
    if (air_landed_ledge(w, e)) {
        melee_air_to_ground(w, e, st(w, e, S0), MF_TELE_COLL);
        start0_cb(w, e);
    } else {
        melee_cliff_catch(w, e);
    }
}

void melee_tele_start1_anim(World *w, Entity *e)
{
    if (--MV_I(e, MV_FRAMES) <= 0) zip_end(w, e, false);
}
void melee_tele_air_start1_anim(World *w, Entity *e)
{
    if (--MV_I(e, MV_FRAMES) <= 0) zip_end(w, e, true);
}

// A travel state kept going in the other situation: the frozen animation, invisible still
static void travel_again(World *w, Entity *e, s32 msid)
{
    change(w, e, msid, MF_TELE_COLL, X(e)->anim_frame, 0.0F);
    X(e)->invisible = 1;
}

void melee_tele_start1_coll(World *w, Entity *e)
{
    if (!ground_run_off(w, e)) {
        melee_to_air_all_jumps(w, e);   // ftCommon_8007D60C
        if (walled(e)) zip_end(w, e, true);
        else travel_again(w, e, st(w, e, AS1));
        return;
    }
    if (walled(e)) zip_end(w, e, false);
}
void melee_tele_air_start1_coll(World *w, Entity *e)
{
    MV_I(e, MV_AIRTIME)++;
    if (air_landed_ledge(w, e)) {
        bool land = (f32)MV_I(e, MV_AIRTIME) >= af(w, e, A_LAND_COUNT) || !melee_platform_pass(w, e);
        if (land) {
            melee_land_from_air(w, e);   // ftCommon_8007D7FC
            travel_again(w, e, st(w, e, S1));
            return;
        }
    }
    if (melee_cliff_catch(w, e)) return;
    // ref: ftCommon_HandleTeleportCollisions: a surface the travel runs head-on into (more than 90 degrees + the
    // attribute between its normal and the speed) ends it
    f32 lim = (90.0F + (f32)ai(w, e, A_ANGLE)) * DEG2RAD;
    Vec2 v = { SELF(e).x, SELF(e).y };
    u32 env = X(e)->env_flags;
    if ((env & (MELEE_COLLIDE_CEIL_PUSH | MELEE_COLLIDE_CEIL_HUG)) && angle_xy(e->coll.ceil_normal, v) > lim)
        zip_end(w, e, true);
    if ((env & MELEE_COLLIDE_LWALL_MASK) && angle_xy(e->coll.lwall_normal, v) > lim) zip_end(w, e, true);
    if ((env & MELEE_COLLIDE_RWALL_MASK) && angle_xy(e->coll.rwall_normal, v) > lim) zip_end(w, e, true);
}

void melee_tele_hi_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) melee_wait_enter(w, e, 0.0F);   // ft_8008A2BC
}
void melee_tele_air_hi_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e))
        melee_fallspecial_enter(w, e, 1, 0, true, af(w, e, A_END_MOBILITY), af(w, e, A_END_LAG));   // ftCo_80096900
}
void melee_tele_air_hi_phys(World *w, Entity *e)
{
    if (CMD_VAR(e, 0) != 0) {
        melee_fall_basic(w, e);
        f32 max = af(w, e, A_DRIFT_MUL) * ATTR(w, e, air_drift_max);
        if (SELF(e).x < -max) SELF(e).x = -max;
        else if (SELF(e).x > max) SELF(e).x = max;   // ftCommon_ClampSelfVelX
        return;
    }
    SELF(e).y -= SELF(e).y / 10.0F;
    melee_self_deaccel(e, ATTR(w, e, aerial_friction));
}
void melee_tele_hi_coll(World *w, Entity *e)
{
    if (ground_stop(w, e)) return;
    melee_to_air_all_jumps(w, e);
    change(w, e, st(w, e, AHI), MF_TELE_END, X(e)->anim_frame, 1.0F);
}
void melee_tele_air_hi_coll(World *w, Entity *e)
{
    if (air_landed_ledge(w, e)) melee_landingfallspecial_enter(w, e, false, af(w, e, A_END_LAG));
    else melee_cliff_catch(w, e);
}
