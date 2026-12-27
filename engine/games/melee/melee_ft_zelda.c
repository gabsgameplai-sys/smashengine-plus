// melee_ft_zelda.c — Zelda's and Sheik's transformation (down B), and Zelda's row: one player, two
// characters (ARCHITECTURE §2.9). The player's other half is a dormant body (melee_players.c); the
// transformation's out-animation ends in accessory4_cb, which hands the player over
// (ftcommon.c:ftCommon_8007EFC8, melee_transform), and the other half plays its in-animation.
//
// ref: melee src/melee/ft/kinds/ftZelda/ftzeldaspeciallw.c, ftSeak/ftseakspeciallw.c; the motion
// states ftZelda/ftzelda.c 355..358 and ftSeak/ftseak.c 361..364.
//
// Zelda's own specials are here too: Nayru's Love (ftzeldaspecialn.c: the reflecting spin), Din's Fire
// (ftzeldaspecials.c, itzeldadinfire.c, itzeldadinfireexplode.c: the steerable, growing fireball and its
// explosion) and Farore's Wind (ftzeldaspecialhi.c), which shares melee_ft_tele.c with Sheik's Vanish.
#include "melee_effect.h"
#include "melee_env.h"
#include "melee_game.h"
#include "melee_hit.h"
#include "melee_item.h"
#include "melee_kirby.h"
#include "melee_math.h"
#include "melee_specials.h"

#define X(e) melee_ext(e)
#define H(e) (&melee_ext(e)->h)
#define FACING(e) ((f32)(e)->posture.facing)
#define SELF(e) ((e)->kin.ch[KIN_SELF])
#define GRV(e) ((e)->kin.ch[KIN_SELF_GROUND].x)

enum { MOVE_SPECIALLW = 21 };   // FtMoveId_SpecialLw
enum { ZCB_TRANSFORM = MCB_SPECIAL };   // Zelda's accessory4_cb (Sheik's is her own id)

// The down B of each: its first motion state (SpecialLw; then SpecialLw2, SpecialAirLw, SpecialAirLw2),
// its submotion, and its special attributes' offsets: the velocity divisors on entry (x, y), the air
// states' gravity and terminal velocity, and the frame the in-animation starts from.
typedef struct TransformDef {
    s32 ms, sm;
    u32 div_x, div_y, grav, term, start;
} TransformDef;
// ref: ftZelda_DatAttrs x70..x80 (ftZd_SpecialLw_Enter, ftZd_SpecialAirLw_Phys, ftZd_SpecialLw_8013B4D8)
static const TransformDef kZelda = { 355, 307, 0x70, 0x74, 0x78, 0x7C, 0x80 };
// ref: ftSeakAttributes x60..x70 (ftSk_SpecialLw_Enter, ftSk_SpecialAirLw_Phys, ftSk_SpecialLw_80114758)
static const TransformDef kSheik = { 361, 313, 0x60, 0x64, 0x68, 0x6C, 0x70 };

static const TransformDef *def_of(const World *w, const Entity *e)
{
    return melee_char(w, e)->base.kind == MELEE_FT_ZELDA ? &kZelda : &kSheik;
}
static f32 attr(const World *w, const Entity *e, u32 off) { return be_f32(melee_special_attr(w, e) + off); }

// ref: ftZelda_SpecialLw_StartAction_Helper / ftSk_SpecialLw_Enter: the out-animation, momentum cut
static void enter(World *w, Entity *e, s32 which)
{
    const TransformDef *d = def_of(w, e);
    melee_change_motion(w, e, d->ms + which, MF_NONE, 0.0F, 1.0F, 0.0F);
    melee_anim_step(w, e);
    CMD_VAR(e, 0) = 0;
    H(e)->cb_accessory4 = MELEE_CB_TF_START;   // ftZd_SpecialLw_8013ADB4 / fn_80114034: the sparkle
    SELF(e).x /= attr(w, e, d->div_x);
    SELF(e).y /= attr(w, e, d->div_y);
    GRV(e) /= attr(w, e, d->div_x);
    // accessory4_cb: its sparkle (efSync_Spawn), presentation
}
void melee_tf_lw_enter(World *w, Entity *e) { enter(w, e, 0); }
void melee_tf_air_lw_enter(World *w, Entity *e) { enter(w, e, 2); }

// ref: ftZd_SpecialLw_Anim / ftSk_SpecialLw_Anim: at the out-animation's end, the handover (at the
// next Fighter_procCollPos, outside hitlag)
void melee_tf_lw_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e))
        H(e)->cb_accessory4 = (u8)(melee_char(w, e)->base.kind == MELEE_FT_ZELDA ? ZCB_TRANSFORM : MELEE_SK_CB_TRANSFORM);
}

// ref: ftZd_SpecialLw_8013AEAC / fn_8011412C -> ftCommon_8007EFC8, then the other's finish
// (ftSk_SpecialLw_80114758 / ftZd_SpecialLw_8013B4D8): its in-animation from its attribute's frame
void melee_transform_finish(World *w, Entity *e)
{
    H(e)->cb_accessory4 = MCB_NONE;
    Entity *dst = player_is_active(w, e) ? melee_transform(w, e) : NULL;
    if (!dst) {
        // no other half to hand over to (a partner copy: the testbed's, melee.transform.partner): the
        // move ends as the in-animation's would
        if (e->situation == SM_GROUND) melee_wait_enter(w, e, 0.0F);
        else melee_fall_enter(w, e);
        return;
    }
    const TransformDef *d = def_of(w, dst);
    s32 msid = dst->situation == SM_GROUND ? d->ms + 1 : d->ms + 3;
    melee_change_motion(w, dst, msid, MF_NONE, attr(w, dst, d->start), 1.0F, 0.0F);
    H(dst)->cb_accessory4 = MELEE_CB_TF_END;   // ftZd_SpecialLw_8013B4D8 / ftSk_SpecialLw_80114758: the arrival's sparkle
}

// ref: ftZd_SpecialLw2_Anim: Wait (ft_8008A2BC) / ftZd_SpecialAirLw2_Anim: Fall
void melee_tf_lw2_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) melee_wait_enter(w, e, 0.0F);
}
void melee_tf_air_lw2_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) melee_fall_enter(w, e);
}

// ref: ftZd_SpecialAirLw_Phys: ftCommon_Fall with the move's gravity, ftCommon_CalcSelfAccel_DeaccelAir
void melee_tf_air_phys(World *w, Entity *e)
{
    const TransformDef *d = def_of(w, e);
    melee_fall_step(e, attr(w, e, d->grav), attr(w, e, d->term));
    melee_self_deaccel(e, ATTR(w, e, aerial_friction));
}

// The ground states run off an edge into their air states and the air states land into the ground
// ones, the move going on (ft_80082708 / ft_80081D0C; ftZd_MF_SpecialLw_Coll)
#define MF_LW_COLL (MF_GROUND_AIR_COLL | MF_KEEP_GFX | MF_KEEP_HIT_STATUS | MF_SKIP_HIT)
static bool on_ground(World *w, Entity *e) { return melee_env_ground(w, e, MELEE_GROUND_RUN_OFF, 5); }
static bool landed(World *w, Entity *e) { return melee_env_air(w, e, 0, true); }
void melee_tf_lw_coll(World *w, Entity *e)
{
    if (on_ground(w, e)) return;
    melee_ground_to_air(w, e, def_of(w, e)->ms + 2, MF_LW_COLL);
    H(e)->cb_accessory4 = MELEE_CB_TF_START;
}
void melee_tf_lw2_coll(World *w, Entity *e)
{
    if (on_ground(w, e)) return;
    melee_ground_to_air(w, e, def_of(w, e)->ms + 3, MF_LW_COLL);
    H(e)->cb_accessory4 = MELEE_CB_TF_END;
}
void melee_tf_air_lw_coll(World *w, Entity *e)
{
    if (!landed(w, e)) return;
    melee_air_to_ground(w, e, def_of(w, e)->ms + 0, MF_LW_COLL);
    H(e)->cb_accessory4 = MELEE_CB_TF_START;
}
void melee_tf_air_lw2_coll(World *w, Entity *e)
{
    if (!landed(w, e)) return;
    melee_air_to_ground(w, e, def_of(w, e)->ms + 1, MF_LW_COLL);
    H(e)->cb_accessory4 = MELEE_CB_TF_END;
}

// ref: ftZd_SpecialLw_8013ADB4 / 8013AE30, ftSk fn_80114034 / fn_801140B0 (accessory4_cb): the out-animation's sparkle (1276 on Zelda's
// joint 104, 0x4FC on Sheik's R2ndNb) and the arrival's (1277 / 0x4FD on the hip), once a motion
void melee_tf_callback(World *w, Entity *e, u32 id)
{
    MeleeHit *h = H(e);
    bool zelda = melee_char(w, e)->base.kind == MELEE_FT_ZELDA;
    if (!(h->throw_flags & (1 << 9))) {
        if (id == MELEE_CB_TF_START) melee_gfx_joint(w, e, zelda ? 1276 : 0x4FC, MEK_ATTACH, zelda ? 104 : 43, v3(0, 0, 0), 0.0F, 0.0F, MEF_DESTROY_ON_CHANGE);
        else melee_gfx_joint(w, e, zelda ? 1277 : 0x4FD, MEK_ATTACH, 4, v3(0, 0, 0), 0.0F, 0.0F, MEF_DESTROY_ON_CHANGE);
        h->throw_flags |= 1 << 9;   // x2219_b0 (melee_tele_on_motion clears it)
    }
    h->cb_accessory4 = MCB_NONE;
}

// --- Zelda's own specials -------------------------------------------------------------------------------

#define IN(e) (&melee_ext(e)->in)
#define LSX(e) (IN(e)->lstick[0][0])
#define LSY(e) (IN(e)->lstick[0][1])
#define PAD_B (1u << 9)
// Kirby with Zelda's hat (ref: ftKirby/ftkirbyspecialzelda.c) runs Nayru's Love under his own motion ids and attribute block
// (ftKb_DatAttrs.specialn_zd_*: the three floats at +0x2A8, the reflector at +0x400)
static bool kbh(const World *w, const Entity *e) { return melee_char(w, e)->base.kind == MELEE_FT_KIRBY; }
static const u8 *zb(const World *w, const Entity *e) { return melee_special_attr(w, e) + (kbh(w, e) ? 0x2A4 : 0); }
#define ZA(w, e, off) be_f32(zb((w), (e)) + (off))
#define ZAI(w, e, off) be_s32(zb((w), (e)) + (off))

// ref: ftZelda_DatAttrs (ftZelda/types.h): the offsets the moves read
enum {
    A_N_GRAV_DELAY = 0x4, A_N_AIR_DIV = 0x8, A_N_GRAV = 0xC,                       // Nayru's Love
    A_S_MIN0 = 0x10, A_S_MIN1 = 0x14, A_S_PHYS = 0x18, A_S_IASA = 0x1C,           // Din's Fire: the loop's frames
    A_S_DX = 0x20, A_S_DY = 0x24, A_S_AIR_GRAV = 0x2C, A_S_END_LAG = 0x34,
    A_N_REFLECT = 0x84,
};

// Callback ids (MCB_SPECIAL..): the transformation's hand-over, the effects, the fireball's detach
enum { ZCB_N_FX = MCB_SPECIAL + 3, ZCB_N_FX_AIR, ZCB_DETACH };

// Fighter.x2219_b0 for the move's effect (not twice in a motion that keeps its effects)
#define ZFX_B0 (1 << 10)
static void zelda_on_motion(World *w, Entity *e, u32 mflags)
{
    melee_tele_on_motion(w, e, mflags);
    if (!(mflags & MF_KEEP_GFX)) H(e)->throw_flags &= ~ZFX_B0;
}

// Zelda's motion states (ftZd_MotionState)
enum {
    ZMS_N = 341, ZMS_AIRN, ZMS_SSTART, ZMS_SLOOP, ZMS_SEND, ZMS_AIRSSTART, ZMS_AIRSLOOP, ZMS_AIRSEND, ZMS_HI0 = 349,
};
enum { MOVE_SPECIALN = 18, MOVE_SPECIALS = 19, MOVE_SPECIALHI = 20 };
#define MF_N_COLL (MF_GROUND_AIR_COLL | MF_KEEP_GFX | MF_KEEP_HIT_STATUS | MF_SKIP_HIT)   // ftZd_MF_SpecialN_Coll
#define MF_S_COLL0 (MF_GROUND_AIR_COLL | MF_KEEP_GFX)                                    // ftZd_MF_SpecialSStart_Coll

static void change(World *w, Entity *e, s32 msid, u32 flags)
{
    melee_change_motion(w, e, msid, flags, 0.0F, 1.0F, 0.0F);
}
static bool ground_run_off(World *w, Entity *e) { return melee_env_ground(w, e, MELEE_GROUND_RUN_OFF, 5); }   // ft_80082708
static bool air_landed(World *w, Entity *e) { return melee_env_air(w, e, 0, true); }                          // ft_80081D0C

// =====================================================================================================
// Nayru's Love (neutral B, ref: ftzeldaspecialn.c)
// =====================================================================================================

// ref: ftZd_SpecialN_8013A830 / 8013A8AC (accessory4_cb): the gem's effect 1268 / 1269 at TransN, once
static void n_fx(World *w, Entity *e, u32 gfx)
{
    MeleeHit *h = H(e);
    if (!(h->throw_flags & ZFX_B0)) {
        melee_gfx_joint(w, e, gfx, MEK_ATTACH, FTPART_TRANSN, v3(0, 0, 0), 0.0F, 0.0F, MEF_DESTROY_ON_CHANGE);
        h->throw_flags |= ZFX_B0;
    }
    h->cb_accessory4 = MCB_NONE;
}

// ref: ftColl_CreateReflectHit(gobj, &attributes->x84, ftZd_SpecialN_8013ADB0): the callback does nothing
static void n_reflect(World *w, Entity *e)
{
    MeleeReflectDesc d = melee_reflect_desc(melee_special_attr(w, e) + (kbh(w, e) ? 0x400 : A_N_REFLECT));
    melee_reflect_create(w, e, &d, MCB_NONE);
}

// the state: Zelda's (341, 342) or Kirby's ZdSpecialN (465, 466)
static s32 nayru_ms(const World *w, const Entity *e, bool air) { return kbh(w, e) ? (air ? 466 : 465) : (air ? ZMS_AIRN : ZMS_N); }

static void n_enter_at(World *w, Entity *e, bool air)
{
    if (air) {
        SELF(e).y = 0.0F;
        SELF(e).x /= ZA(w, e, A_N_AIR_DIV);
    }
    change(w, e, nayru_ms(w, e, air), MF_NONE);
    melee_anim_step(w, e);
    CMD_VAR(e, 0) = 0;
    MV_I(e, 0) = ZAI(w, e, A_N_GRAV_DELAY);
    H(e)->cb_accessory4 = air ? ZCB_N_FX_AIR : ZCB_N_FX;
}
static void n_enter(World *w, Entity *e) { n_enter_at(w, e, false); }
static void air_n_enter(World *w, Entity *e) { n_enter_at(w, e, true); }

static void n_anim_common(World *w, Entity *e)
{
    if (CMD_VAR(e, 0) == 1) {
        CMD_VAR(e, 0) = 2;
        n_reflect(w, e);
    }
    if (CMD_VAR(e, 0) == 0) e->hit.reflect.mode = 0;   // fp->reflecting = false
}
static void n_anim(World *w, Entity *e)
{
    n_anim_common(w, e);
    if (!melee_anim_remaining(e)) melee_wait_enter(w, e, 0.0F);   // ft_8008A2BC
}
static void air_n_anim(World *w, Entity *e)
{
    n_anim_common(w, e);
    if (!melee_anim_remaining(e)) melee_fall_enter(w, e);         // ftCo_Fall_Enter
}
static void n_phys(World *w, Entity *e)
{
    melee_phys_ground_friction(w, e);
    H(e)->reflect_done = 0;   // ftColl_8007AEF8: the reflector's centre is computed again
}
static void air_n_phys(World *w, Entity *e)
{
    if (MV_I(e, 0) != 0) MV_I(e, 0)--;
    else melee_fall_step(e, ZA(w, e, A_N_GRAV), ATTR(w, e, terminal_velocity));
    melee_self_deaccel_quick_air(w, e);
    H(e)->reflect_done = 0;
}
static void n_coll(World *w, Entity *e)
{
    if (ground_run_off(w, e)) return;
    melee_ground_to_air(w, e, nayru_ms(w, e, true), MF_N_COLL);
    if (CMD_VAR(e, 0) == 2) n_reflect(w, e);
    if (!kbh(w, e)) H(e)->cb_accessory4 = ZCB_N_FX_AIR;
}
static void air_n_coll(World *w, Entity *e)
{
    if (!air_landed(w, e)) return;
    melee_air_to_ground(w, e, nayru_ms(w, e, false), MF_N_COLL);
    if (CMD_VAR(e, 0) == 2) n_reflect(w, e);
    if (!kbh(w, e)) H(e)->cb_accessory4 = ZCB_N_FX;
}

// =====================================================================================================
// Din's Fire (side B, ref: ftzeldaspecials.c, itzeldadinfire.c, itzeldadinfireexplode.c)
// =====================================================================================================

enum { IT_ZELDA_DINFIRE = 108, IT_ZELDA_DINFIRE_EXPLODE = 109 };

// Fighter.u.zd.x222C: the fireball, EntityHandle + 1 (0 none)
#define U_FIRE(e) (*(s32 *)&(e)->sm.inst[0])

// itZeldaDinFire_ItemVars (from Item.xDD4)
enum { FV_GROW = 0x4, FV_REFLECTED = 0x8, FV_OWNER = 0xC, FV_ANGLE = 0x14, FV_BASE = 0x18, FV_SPEED = 0x1C };
#define FVF(it, off) (*(f32 *)&melee_item(it)->vars[(off)])
#define FVI(it, off) (*(s32 *)&melee_item(it)->vars[(off)])
// itZeldaDinFireExplode_ItemVars: the growth it came from, the hitbox's own scale
enum { EV_GROW = 0x0, EV_HIT_SCALE = 0x4 };

// ref: the fireball's attributes (Article.x4_specialAttributes, itZeldaDinFire: x0 life, x4 frames to full size,
// x8 / xC the scales, x10 first turn, x14 first speed, x18 speed gain, x1C top speed, x20 the stick's dead zone,
// x24 turn per stick, x28 turn limit, x2C frames before the burst)
enum { FA_LIFE = 0x0, FA_GROW = 0x4, FA_SCALE0 = 0x8, FA_SCALE1 = 0xC, FA_ANGLE0 = 0x10, FA_SPEED0 = 0x14,
       FA_ACCEL = 0x18, FA_SPEED_MAX = 0x1C, FA_DEAD = 0x20, FA_TURN = 0x24, FA_TURN_MAX = 0x28, FA_BURST = 0x2C };
// itZeldaDinFireExplode: x0 growth for the full size, x4 / x8 the scales, xC / x10 the damage (base, per growth)
enum { XA_GROW = 0x0, XA_SCALE0 = 0x4, XA_SCALE1 = 0x8, XA_DMG = 0xC, XA_DMG_GROW = 0x10 };
static f32 fattr(const World *w, const Entity *it, u32 off) { return be_f32(melee_item_special(w, it) + off); }

static Entity *fire_of(World *w, const Entity *e)
{
    return U_FIRE(e) ? world_entity(w, U_FIRE(e) - 1) : NULL;
}
static void fire_detach_fighter(Entity *e)
{
    U_FIRE(e) = 0;
    H(e)->cb_take_dmg = MCB_NONE;   // death2_cb, take_dmg_cb
}
// the fighter the fireball belongs to (Item.xDE0), while it still owns it (Item.owner)
static Entity *fire_master(World *w, Entity *it)
{
    if (!FVI(it, FV_OWNER)) return NULL;
    Entity *o = world_entity(w, FVI(it, FV_OWNER) - 1);
    return o && o == melee_item_owner(w, it) ? o : NULL;
}

// ref: itZeldadinfire_UnkMotion0_Anim_inline: the fireball stops and burns out for FA_BURST frames
static void fire_to_burst(World *w, Entity *it)
{
    melee_item_set_state(w, it, 1);   // Item_80268E5C(gobj, 1, ITEM_ANIM_UPDATE)
    melee_gfx_joint(w, it, 1273, MEK_ATTACH, 0, v3(0, 0, 0), 0.0F, 0.0F, 0);   // efSync_Spawn(1273, gobj, jobj)
    it->art.life = fattr(w, it, FA_BURST);
}

// ref: ftZd_SpecialLw_8013B574 (the fighter's End states hand the fireball its burst once)
static bool fire_burst_due(Entity *o)
{
    if (!U_FIRE(o)) return false;
    if ((o->sm.id == ZMS_SEND || o->sm.id == ZMS_AIRSEND) && CMD_VAR(o, 1) == 1) {
        CMD_VAR(o, 1) = 0;
        return true;
    }
    return false;
}

static void fire_set_scale(World *w, Entity *it)
{
    f32 s = FVF(it, FV_GROW) * ((fattr(w, it, FA_SCALE1) - fattr(w, it, FA_SCALE0)) / fattr(w, it, FA_GROW)) +
            fattr(w, it, FA_SCALE0);
    melee_item(it)->model_scale = s;   // HSD_JObjSetScale (the hit radius takes ItemAttr.scale, not this)
}

// ref: itzeldadinfire.c:itZeldadinfire_UnkMotion0_Anim
static bool fire_anim0(World *w, Entity *it)
{
    if (FVI(it, FV_REFLECTED) == 0) {
        FVF(it, FV_GROW) += 1.0F;
        if (FVF(it, FV_GROW) >= fattr(w, it, FA_GROW)) FVF(it, FV_GROW) = fattr(w, it, FA_GROW);
        Entity *o = fire_master(w, it);
        if (o && fire_burst_due(o)) fire_to_burst(w, it);
    }
    fire_set_scale(w, it);
    if (article_tick_life(it)) fire_to_burst(w, it);   // it_80273130
    return false;
}

// ref: itzeldadinfire.c:itZeldadinfire_UnkMotion1_Anim: the burst, then the explosion where it stopped
static bool fire_anim1(World *w, Entity *it);
static Entity *explode_spawn(World *w, Entity *owner, Vec3 pos, f32 facing, f32 grow);

static bool fire_anim1(World *w, Entity *it)
{
    fire_set_scale(w, it);
    if (!article_tick_life(it)) return false;
    Entity *o = fire_master(w, it);
    if (o) {
        explode_spawn(w, o, it->posture.pos, melee_item(it)->facing, FVF(it, FV_GROW));   // it_802C4580
        fire_detach_fighter(o);                                                           // ftZd_SpecialLw_8013B5C4
    }
    return true;
}

// ref: itZeldadinfire_UnkMotion0_Phys: the stick turns it, it speeds up
static void fire_phys0(World *w, Entity *it)
{
    if (FVI(it, FV_REFLECTED)) return;
    Entity *o = fire_master(w, it);
    if (!o || !U_FIRE(o) || (o->sm.id != ZMS_SLOOP && o->sm.id != ZMS_AIRSLOOP)) return;   // ftZd_SpecialLw_8013B540
    f32 sy = LSY(o);
    if (sm_absf(sy) > fattr(w, it, FA_DEAD)) {
        FVF(it, FV_ANGLE) = melee_item(it)->facing * (fattr(w, it, FA_TURN) * sy) + FVF(it, FV_ANGLE);
        if (sm_absf(FVF(it, FV_ANGLE)) > fattr(w, it, FA_TURN_MAX))
            FVF(it, FV_ANGLE) = FVF(it, FV_ANGLE) > 0.0F ? fattr(w, it, FA_TURN_MAX) : -fattr(w, it, FA_TURN_MAX);
    }
    FVF(it, FV_SPEED) += fattr(w, it, FA_ACCEL);
    if (FVF(it, FV_SPEED) > fattr(w, it, FA_SPEED_MAX)) FVF(it, FV_SPEED) = fattr(w, it, FA_SPEED_MAX);
    Vec3 *v = &SELF(it);
    f32 a = FVF(it, FV_BASE) + FVF(it, FV_ANGLE);
    v->x = FVF(it, FV_SPEED) * melee_cosf(a);
    v->y = FVF(it, FV_SPEED) * melee_sinf(a);
    v->z = 0.0F;
}
static void fire_phys1(World *w, Entity *it)
{
    (void)w;
    SELF(it) = v3(0.0F, 0.0F, 0.0F);   // itResetVelocity
}

// ref: itZeldadinfire.c:it_802C3AFC: a surface in its way (by its direction) bursts it
static bool fire_coll0(World *w, Entity *it)
{
    u32 mask = melee_item_collide_air_ex(w, it, 0);   // it_8026DA08
    const Vec3 v = SELF(it);
    bool hit = false;
    if (v.y > 0.0F) { if (mask & SM_COLL_CEIL) hit = true; }
    else if (mask & SM_COLL_FLOOR) hit = true;
    if (v.x > 0.0F) { if (mask & SM_COLL_LWALL) hit = true; }
    else if (mask & SM_COLL_RWALL) hit = true;
    if (hit) fire_to_burst(w, it);
    return false;
}

// ref: itZeldaDinFire_Logic65_Reflected: back the way it came, no longer steered
static bool fire_reflected(World *w, Entity *it)
{
    (void)w;
    MeleeItem *m = melee_item(it);
    FVI(it, FV_REFLECTED) = 1;
    m->facing = -m->facing;
    it->posture.facing = m->facing < 0.0F ? -1 : 1;
    m->rot.y = (f32)(MELEE_PI_2 * (f64)m->facing);
    SELF(it).x = -SELF(it).x;
    SELF(it).y = -SELF(it).y;
    SELF(it).z = 0.0F;
    return false;
}
static bool fire_destroy_now(World *w, Entity *it) { (void)w, (void)it; return true; }

// ref: itZeldaDinFire_Logic65_Destroyed: it lets its fighter go
static void fire_destroyed(World *w, Entity *it)
{
    Entity *o = fire_master(w, it);
    if (o) fire_detach_fighter(o);   // ftZd_SpecialLw_8013B5C4
    FVI(it, FV_OWNER) = 0;
}

static const MeleeItemState kFireStates[] = {
    { fire_anim0, fire_phys0, fire_coll0 },
    { fire_anim1, fire_phys1, NULL },
};
static const MeleeItemDef kFire = {
    .kind = IT_ZELDA_DINFIRE, .name = "zelda_dinfire", .states = kFireStates, .nstates = 2, .reflected = fire_reflected,
    .clanked = fire_destroy_now, .absorbed = fire_destroy_now, .destroyed = fire_destroyed, .anim_frames = 1,
    .art_flags = SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE,
};

// --- the explosion (ref: itzeldadinfireexplode.c) ----------------------------------------------------

static bool explode_anim(World *w, Entity *it)
{
    f32 grow = *(f32 *)&melee_item(it)->vars[EV_GROW];
    f32 s = grow * ((fattr(w, it, XA_SCALE1) - fattr(w, it, XA_SCALE0)) / fattr(w, it, XA_GROW)) + fattr(w, it, XA_SCALE0);
    MeleeItem *m = melee_item(it);
    m->model_scale = s;
    Hitbox *hb = &it->hit.hb[0];
    if (hb->state != SM_HB_OFF) {
        melee_item_set_hitbox_damage(w, it, hb, (u32)(grow * fattr(w, it, XA_DMG_GROW) + fattr(w, it, XA_DMG)));
        // HitCapsule.scale is the radius: its first value is kept (xDD8) and the capsule grows by the scale
        f32 *base = (f32 *)&m->vars[EV_HIT_SCALE];
        if (*base == 0.0F) *base = hb->radius;
        hb->radius = *base * s;
    }
    return article_tick_life(it);
}
static void explode_phys(World *w, Entity *it)
{
    (void)w;
    // Faithful to retail: only y and z are cleared (a doubled z for the original's typo); x is left alone
    SELF(it).y = 0.0F;
    SELF(it).z = 0.0F;
}
static const MeleeItemState kExplodeStates[] = { { explode_anim, explode_phys, NULL } };
static const MeleeItemDef kExplode = {
    .kind = IT_ZELDA_DINFIRE_EXPLODE, .name = "zelda_dinfire_explode", .states = kExplodeStates, .nstates = 1,
    .clanked = fire_destroy_now, .absorbed = fire_destroy_now, .shield_bounced = fire_destroy_now,
    .hit_shield = fire_destroy_now, .anim_frames = 1,
    .art_flags = SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE,
};

// ref: itzeldadinfireexplode.c:it_802C4580 + it_802C46C4
static Entity *explode_spawn(World *w, Entity *owner, Vec3 pos, f32 facing, f32 grow)
{
    MeleeItemSpawn s = { IT_ZELDA_DINFIRE_EXPLODE, owner, pos, facing, -1, false };
    Entity *it = melee_item_spawn(w, &s);
    if (!it) return NULL;
    *(f32 *)&melee_item(it)->vars[EV_GROW] = grow;
    melee_item_set_state(w, it, 0);          // Item_ClearFlagsAndEnterState(gobj, ip, 0)
    melee_item_set_lifetime(w, it, 60.0F);   // it_80275158(gobj, 60)
    melee_gfx_joint(w, it, 0x4FA, MEK_ATTACH, 0, v3(0, 0, 0), 0.0F, 0.0F, 0);
    melee_item_anim_update(w, it);           // Item_802694CC
    explode_anim(w, it);                     // itZeldadinfireexplode_UnkMotion0_Anim once
    // ref: itzeldadinfireexplode.c (its setup): the camera shakes by how far the fire grew (the rumble is not simulated)
    f32 ratio = grow / fattr(w, it, XA_GROW);
    if (ratio >= 0.8125F) melee_gfx_quake(w, it, MELEE_QK_MEDIUM);
    else if (ratio >= 0.625F) melee_gfx_quake(w, it, MELEE_QK_SMALL);
    return it;
}

// --- the fighter's side ---------------------------------------------------------------------------------

static void s_vars(World *w, Entity *e)
{
    MV_I(e, 0x0) = ZAI(w, e, A_S_MIN0);
    MV_I(e, 0x4) = ZAI(w, e, A_S_MIN1);
    MV_I(e, 0x8) = ZAI(w, e, A_S_PHYS);
    U_FIRE(e) = 0;
    MV_I(e, 0xC) = ZAI(w, e, A_S_IASA);
    H(e)->cb_take_dmg = MCB_NONE;
}

static void s_enter_at(World *w, Entity *e, bool air)
{
    change(w, e, air ? ZMS_AIRSSTART : ZMS_SSTART, MF_NONE);
    for (int i = 0; i < 4; i++) CMD_VAR(e, i) = 0;   // Fighter_ClearCmdVars
    if (air) SELF(e).y = 0.0F;
    s_vars(w, e);
    melee_anim_step(w, e);   // ftAnim_8006EBA4
}
static void s_enter(World *w, Entity *e) { s_enter_at(w, e, false); }
static void air_s_enter(World *w, Entity *e) { s_enter_at(w, e, true); }

// ref: the three Anim procs' first lines: the script's flag throws the fireball from the hand (fp->parts[89], a
// literal joint index) once
static void s_spawn(World *w, Entity *e)
{
    if (CMD_VAR(e, 0) != 1 || U_FIRE(e)) return;
    CMD_VAR(e, 0) = 0;
    Vec3 pos = melee_joint_point(w, e, 89, v3(0.0F, 0.0F, 0.0F));
    pos.z = 0.0F;
    f32 dx = ZA(w, e, A_S_DX);
    pos.x = dx * FACING(e) + pos.x;
    pos.y += ZA(w, e, A_S_DY);
    // ref: itzeldadinfire.c:it_802C3BAC + it_802C3D74
    MeleeItemSpawn sp = { IT_ZELDA_DINFIRE, e, pos, FACING(e), -1, false };
    Entity *it = melee_item_spawn(w, &sp);
    U_FIRE(e) = it ? entity_handle(w, it) + 1 : 0;
    if (it) {
        melee_item_set_lifetime(w, it, fattr(w, it, FA_LIFE));
        FVF(it, FV_GROW) = 0.0F;
        FVI(it, FV_REFLECTED) = 0;
        FVI(it, FV_OWNER) = entity_handle(w, e) + 1;
        melee_item_set_state(w, it, 0);
        FVF(it, FV_ANGLE) = fattr(w, it, FA_ANGLE0) * melee_item(it)->facing;
        FVF(it, FV_BASE) = melee_item(it)->facing == 1.0F ? 0.0F : (f32)MELEE_PI;
        FVF(it, FV_SPEED) = fattr(w, it, FA_SPEED0);
        melee_gfx_joint(w, it, 1272, MEK_ATTACH, 0, v3(0, 0, 0), 0.0F, 0.0F, 0);
        f32 a = FVF(it, FV_BASE) + FVF(it, FV_ANGLE);
        SELF(it).x = FVF(it, FV_SPEED) * melee_cosf(a);
        SELF(it).y = FVF(it, FV_SPEED) * melee_sinf(a);
        SELF(it).z = 0.0F;
        H(e)->cb_take_dmg = ZCB_DETACH;   // death2_cb, take_dmg_cb: ftZd_Init_801393AC
    }
    melee_gfx_joint(w, e, 1275, MEK_ATTACH, 76, v3(0, 0, 0), 0.0F, 0.0F, 0);
}

static void s_start_end(World *w, Entity *e, s32 loop)
{
    change(w, e, loop, MF_NONE);
    e->fighter.jumps_used = ATTR(w, e, max_jumps);
}
static void s_start_anim(World *w, Entity *e)
{
    s_spawn(w, e);
    if (!melee_anim_remaining(e)) s_start_end(w, e, ZMS_SLOOP);
}
static void air_s_start_anim(World *w, Entity *e)
{
    s_spawn(w, e);
    if (!melee_anim_remaining(e)) s_start_end(w, e, ZMS_AIRSLOOP);
}
static void s_loop_anim_at(World *w, Entity *e, s32 end)
{
    s_spawn(w, e);
    if (MV_I(e, 0x0) != 0) MV_I(e, 0x0)--;
    if (MV_I(e, 0x4) != 0) MV_I(e, 0x4)--;
    Entity *f = fire_of(w, e);
    if (!f) {
        if (MV_I(e, 0x0) <= 0 && MV_I(e, 0x4) <= 0) change(w, e, end, MF_NONE);
    } else if (melee_item_owner(w, f) != e) {   // itZeldaDinFire_GetOwner != gobj
        U_FIRE(e) = 0;
    }
}
static void s_loop_anim(World *w, Entity *e) { s_loop_anim_at(w, e, ZMS_SEND); }
static void air_s_loop_anim(World *w, Entity *e) { s_loop_anim_at(w, e, ZMS_AIRSEND); }

static void s_end_vars(World *w, Entity *e)
{
    s_vars(w, e);
}
static void s_end_anim(World *w, Entity *e)
{
    if (melee_anim_remaining(e)) return;   // (ftPartSetRotX: presentation)
    s_end_vars(w, e);
    melee_wait_enter(w, e, 0.0F);          // ft_8008A2BC
}
static void air_s_end_anim(World *w, Entity *e)
{
    if (melee_anim_remaining(e)) return;
    s_end_vars(w, e);
    f32 lag = ZA(w, e, A_S_END_LAG);
    if (lag == 0.0F) melee_fall_enter(w, e);
    else melee_fallspecial_enter(w, e, 1, 0, true, 1.0F, lag);   // ftCo_80096900(gobj, 1, 0, 1, 1, sa->x34)
}

// ref: ftZd_SpecialSLoop_IASA: after the minimum frames, letting go of B ends it
static void s_loop_iasa_at(World *w, Entity *e, s32 end)
{
    MV_I(e, 0xC)--;
    bool due = false;
    if (MV_I(e, 0xC) <= 0) {
        MV_I(e, 0xC) = 0;
        due = true;
    }
    if (due && !(IN(e)->held[0] & PAD_B)) change(w, e, end, MF_NONE);
}
static void s_loop_iasa(World *w, Entity *e) { s_loop_iasa_at(w, e, ZMS_SEND); }
static void air_s_loop_iasa(World *w, Entity *e) { s_loop_iasa_at(w, e, ZMS_AIRSEND); }

static void s_start_phys(World *w, Entity *e)
{
    if (MV_I(e, 0x8)) MV_I(e, 0x8)--;
    melee_phys_ground_friction(w, e);
}
static void air_s_phys(World *w, Entity *e)
{
    if (MV_I(e, 0x8) != 0) MV_I(e, 0x8)--;
    else melee_fall_step(e, ZA(w, e, A_S_AIR_GRAV), ATTR(w, e, terminal_velocity));
    melee_self_deaccel(e, ATTR(w, e, aerial_friction));
}

static void s_start_coll(World *w, Entity *e)
{
    if (!ground_run_off(w, e)) melee_ground_to_air(w, e, ZMS_AIRSSTART, MF_S_COLL0);
}
static void s_loop_coll(World *w, Entity *e)
{
    if (!ground_run_off(w, e)) melee_ground_to_air(w, e, ZMS_AIRSLOOP, MF_GROUND_AIR_COLL);
}
static void s_end_coll(World *w, Entity *e)
{
    if (!ground_run_off(w, e)) melee_ground_to_air(w, e, ZMS_AIRSEND, MF_GROUND_AIR_COLL);
}
static void air_s_start_coll(World *w, Entity *e)
{
    if (air_landed(w, e)) melee_air_to_ground(w, e, ZMS_SSTART, MF_S_COLL0);
}
static void air_s_loop_coll(World *w, Entity *e)
{
    if (air_landed(w, e)) melee_air_to_ground(w, e, ZMS_SLOOP, MF_GROUND_AIR_COLL);
}
static void air_s_end_coll(World *w, Entity *e)
{
    if (air_landed(w, e)) melee_air_to_ground(w, e, ZMS_SEND, MF_GROUND_AIR_COLL);
}

// =====================================================================================================
// Zelda's row
// =====================================================================================================

static void zelda_callback(World *w, Entity *e, u32 id, Entity *other)
{
    (void)other;
    if (id == ZCB_TRANSFORM) melee_transform_finish(w, e);
    else if (id == MELEE_CB_TF_START || id == MELEE_CB_TF_END) melee_tf_callback(w, e, id);
    else if (id == ZCB_N_FX) n_fx(w, e, kbh(w, e) ? 0x4B6 : 1268);   // fn_80105A34 for Kirby
    else if (id == ZCB_N_FX_AIR) n_fx(w, e, kbh(w, e) ? 0x4B7 : 1269);
    else if (id == ZCB_DETACH) {   // ftZd_Init_801393AC (ftZd_SpecialLw_8013B5EC): the fighter is hit; the fireball flies on alone
        Entity *f = fire_of(w, e);
        if (f) {
            f->link.owner = SM_NO_ENTITY;   // it_802C3D44: owner = NULL, xDE0 = 0
            FVI(f, FV_OWNER) = 0;
        }
        fire_detach_fighter(e);
    } else melee_tele_callback(w, e, id);
}

// ref: ftzelda.c:ftZd_Init_OnDeath
static void zelda_on_death(World *w, Entity *e)
{
    (void)w;
    U_FIRE(e) = 0;
}

#define ST(id, name, sm, move, upd, intr, phys, map) [(id) - MS_COUNT] = { { name, id, -1, upd, intr, phys, map }, sm, move }
static const MeleeStateDef kZeldaStates[18] = {
    ST(341, "SpecialN", 295, MOVE_SPECIALN, n_anim, NULL, n_phys, n_coll),
    ST(342, "SpecialAirN", 296, MOVE_SPECIALN, air_n_anim, NULL, air_n_phys, air_n_coll),
    ST(343, "SpecialSStart", 297, MOVE_SPECIALS, s_start_anim, NULL, s_start_phys, s_start_coll),
    ST(344, "SpecialSLoop", 298, MOVE_SPECIALS, s_loop_anim, s_loop_iasa, melee_phys_ground_friction, s_loop_coll),
    ST(345, "SpecialSEnd", 299, MOVE_SPECIALS, s_end_anim, NULL, melee_phys_ground_friction, s_end_coll),
    ST(346, "SpecialAirSStart", 300, MOVE_SPECIALS, air_s_start_anim, NULL, air_s_phys, air_s_start_coll),
    ST(347, "SpecialAirSLoop", 301, MOVE_SPECIALS, air_s_loop_anim, air_s_loop_iasa, air_s_phys, air_s_loop_coll),
    ST(348, "SpecialAirSEnd", 302, MOVE_SPECIALS, air_s_end_anim, NULL, air_s_phys, air_s_end_coll),
    MELEE_TELE_STATES(349, 303, 303, 304, 305, 305, 306),
    MELEE_TF_STATES(355, 307),
};
#undef ST

static const MeleeItemDef *const kZeldaItems[] = { &kFire, &kExplode };

// Kirby's Zelda copy (ftKb_ZdSpecialN_*: Nayru's Love above)
const MeleeStateDef kMeleeKbZeldaStates[2] = {
    { { "ZdSpecialN", 465, -1, n_anim, NULL, n_phys, n_coll }, 400, 39 },
    { { "ZdSpecialAirN", 466, -1, air_n_anim, NULL, air_n_phys, air_n_coll }, 401, 39 },
};
void melee_kb_zelda_enter(World *w, Entity *e) { n_enter(w, e); }
void melee_kb_zelda_enter_air(World *w, Entity *e) { air_n_enter(w, e); }
void melee_kb_zelda_callback(World *w, Entity *e, u32 id, Entity *other)
{
    (void)other;
    if (id == ZCB_N_FX) n_fx(w, e, 0x4B6);
    else if (id == ZCB_N_FX_AIR) n_fx(w, e, 0x4B7);
}

const MeleeSpecials kMeleeSpecialsZelda = {
    .special_n = n_enter,
    .special_air_n = air_n_enter,
    .special_s = s_enter,
    .special_air_s = air_s_enter,
    .special_hi = melee_tele_enter,
    .special_air_hi = melee_tele_air_enter,
    .special_lw = melee_tf_lw_enter,
    .special_air_lw = melee_tf_air_lw_enter,
    .states = kZeldaStates,
    .nstates = SM_ARRAY_COUNT(kZeldaStates),
    .callback = zelda_callback,
    .on_motion = zelda_on_motion,
    .on_death = zelda_on_death,
    .items = kZeldaItems,
    .nitems = SM_ARRAY_COUNT(kZeldaItems),
};
