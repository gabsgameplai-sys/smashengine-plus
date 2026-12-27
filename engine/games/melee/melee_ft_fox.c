// melee_ft_fox.c — Fox's and Falco's special moves (shared code in the game, per-fighter
// attributes: ftData.ext_attr is ftFox_DatAttrs for both) and their blaster shot.
//
// ref: melee src/melee/ft/kinds/ftFox/ftfoxspecialn.c (blaster), ftfoxspecials.c (illusion /
// phantasm), ftfoxspecialhi.c (firefox / firebird), ftfoxspeciallw.c (reflector), ftfox.c (the
// motion state table and Init_OnLoad); src/melee/it/kinds/itfoxlaser.c (the shot).
//
// The illusion's afterimage (itfoxillusion.c) is a simulated item: it carries the dash's hitbox.
// Not simulated (presentation): the blaster gun (itfoxblaster.c), an item with no hitbox; it still
// takes an item serial so the shots keep the game's ids. Effects, the model's rotations for the
// look of a move, and sounds are events or nothing. The XRotN rotation of firefox is kept:
// hurtboxes follow it. The air states that can catch a ledge do so after their air move
// (ftCliffCommon_80081298: melee_cliff_catch), the firefox's launch and its end looking both ways.
#include <stdio.h>
#include <string.h>

#include "melee_effect.h"
#include "melee_env.h"
#include "melee_game.h"
#include "melee_kirby.h"
#include "melee_math.h"
#include "melee_sound.h"
#include "melee_specials.h"

#define X(e) melee_ext(e)
#define IN(e) (&melee_ext(e)->in)
#define LSX(e) (IN(e)->lstick[0][0])
#define LSY(e) (IN(e)->lstick[0][1])
#define FACING(e) ((f32)(e)->posture.facing)
#define SELF(e) ((e)->kin.ch[KIN_SELF])
#define GRV(e) ((e)->kin.ch[KIN_SELF_GROUND].x)
#define PAD_B (1u << 9)
#define AF_TRANSN (1u << 31)   // Fighter.x594_b0: TransN is root motion

enum { KIND_FOX = 1, KIND_FALCO = 22 };
// ItemKind (it/forward.h)
enum { IT_FOX_LASER = 54, IT_FALCO_LASER = 55, IT_FOX_ILLUSION = 56, IT_FALCO_PHANTASM = 57, IT_FOX_BLASTER = 74,
       IT_FALCO_BLASTER = 75 };

// ftFox_MotionState (ftFox/forward.h)
enum {
    MS_NSTART = 341, MS_NLOOP, MS_NEND, MS_AIRNSTART, MS_AIRNLOOP, MS_AIRNEND,
    MS_SSTART, MS_S, MS_SEND, MS_AIRSSTART, MS_AIRS, MS_AIRSEND,
    MS_HIHOLD, MS_HIHOLDAIR, MS_HI, MS_AIRHI, MS_HILANDING, MS_HIFALL, MS_HIBOUND,
    MS_LWSTART, MS_LWLOOP, MS_LWHIT, MS_LWEND, MS_LWTURN, MS_AIRLWSTART, MS_AIRLWLOOP, MS_AIRLWHIT, MS_AIRLWEND,
    MS_AIRLWTURN, MS_FOX_COUNT = 370,
};
// ftFx_Submotion
enum {
    SM_NSTART = 295, SM_NLOOP, SM_NEND, SM_AIRNSTART, SM_AIRNLOOP, SM_AIRNEND, SM_SSTART, SM_S, SM_SEND, SM_AIRSSTART,
    SM_AIRS, SM_AIRSEND, SM_HIHOLD, SM_HIHOLDAIR, SM_HI, SM_HILANDING, SM_HIFALL, SM_HIBOUND, SM_LWSTART, SM_LWLOOP,
    SM_LWHIT, SM_LWEND, SM_AIRLWSTART, SM_AIRLWLOOP, SM_AIRLWHIT, SM_AIRLWEND,
};
enum { MOVE_SPECIALN = 18, MOVE_SPECIALS = 19, MOVE_SPECIALHI = 20, MOVE_SPECIALLW = 21 };

// Motion flags these states pass (Ft_MF_*: melee_game.h names the ones the engine reads).
#define MF_GROUNDAIR_COLL (MF_SKIP_MAT_ANIM | MF_UPDATE_CMD | 0xC4C1000u)   // ftCommon_GroundAirColl_MF
#define MF_KEEP_COLANIM_HIT (MF_KEEP_HIT_STATUS)

// Motion vars (ftFox_MotionVars)
enum {
    MV_N_LOOP = 0x0,                                         // SpecialN.isBlasterLoop
    MV_S_GRAVITY = 0x0,                                      // SpecialS.gravityDelay
    MV_S_GHOST = 0x4,                                        // SpecialS.ghostEffectPos[4] (Vec3)
    MV_S_ROT = 0x34,                                         // SpecialS.blendFrames[4]: TopN's x rotation
    MV_HI_GRAVITY = 0x0, MV_HI_ROT = 0x4, MV_HI_TRAVEL = 0x8, MV_HI_UNK = 0xC, MV_HI_UNK2 = 0x10,
    MV_LW_RELEASE_LAG = 0x0, MV_LW_TURN = 0x4, MV_LW_RELEASE = 0x8, MV_LW_GRAVITY = 0xC,
};

// accessory4_cb ids (MeleeHit.cb_accessory4)
enum { CB_BLASTER_SHOT = MCB_SPECIAL, CB_REFLECT_HIT };

// ftFox_DatAttrs (ftData.ext_attr)
static const u8 *fx_attr(const World *w, const Entity *e)
{
    return data_ptr(world_data(w, SM_GAME_MELEE), melee_char(w, e)->ext_attr);
}
// (with lab mode's recorder on, the read is noted: melee_ext_noted, presentation only)
#define DA(w, e, f) \
    ftFox_DatAttrs_##f(sm_param_on ? melee_ext_noted((w), (e), fx_attr((w), (e)), kftFox_DatAttrsFields, SM_ARRAY_COUNT(kftFox_DatAttrsFields), #f) \
                                   : fx_attr((w), (e)))

static void clear_cmd_vars(Entity *e)
{
    for (int i = 0; i < 4; i++) e->sm.script_flags[i] = 0;
}

static bool held_b(const Entity *e) { return (melee_cext(e)->in.held[0] & PAD_B) != 0; }

// ref: ft_081B.c:ft_80082708 (ground, may run off): false when the fighter left the floor
static bool coll_ground_run_off(World *w, Entity *e) { return melee_env_ground(w, e, MELEE_GROUND_RUN_OFF, 5); }
// ref: ft_081B.c:ft_800827A0 (ground, stops at edges)
static bool coll_ground_stop(World *w, Entity *e) { return melee_env_ground(w, e, MELEE_GROUND_STOP, 5); }
// ref: ft_081B.c:ft_80081D0C (air, platforms always landable, no ledge)
static bool coll_air(World *w, Entity *e) { return melee_env_air(w, e, 0, true); }
// ref: ft_081B.c:ft_CheckGroundAndLedge(gobj, facing) (air, looking for the ledges the fighter
// faces; the state catches one with melee_cliff_catch when it didn't land)
static bool coll_air_ledge(World *w, Entity *e)
{
    return melee_env_air(w, e, melee_ext(e)->ledge_cooldown ? 0 : MELEE_AIR_LEDGE, true);
}
// ref: ft_CheckGroundAndLedge(gobj, CLIFFCATCH_BOTH) (the ledges on either side)
static bool coll_air_ledge_both(World *w, Entity *e)
{
    return melee_env_air(w, e, melee_ext(e)->ledge_cooldown ? 0 : MELEE_AIR_LEDGE_BOTH, true);
}

// ref: ft_081B.c:ftCo_AirCatchHit_Coll (land: Wait while rising or slow, else Landing)
static void coll_air_catch(World *w, Entity *e)
{
    if (coll_air(w, e)) melee_land_cb(w, e);
}

static void change(World *w, Entity *e, s32 msid, u32 flags, f32 start)
{
    melee_change_motion(w, e, msid, flags, start, 1.0F, 0.0F);
}

// ftCommon_GroundToAirStateChange / AirToGroundStateChange (ftCommon/inlines.h)
static void ground_to_air(World *w, Entity *e, s32 msid, u32 flags)
{
    melee_to_air(e);
    change(w, e, msid, flags, X(e)->anim_frame);
}
static void air_to_ground(World *w, Entity *e, s32 msid, u32 flags)
{
    melee_land_from_air(w, e);
    change(w, e, msid, flags, X(e)->anim_frame);
}

// --- the blaster shot (ref: itfoxlaser.c, it/kinds/inlines.h Item_UpdateRayAnimation) -------------

// Item vars (itFoxLaser_ItemVars): scale, angle, speed, the position before the move.
enum { LV_SCALE = 0x0, LV_ANGLE = 0x4, LV_SPEED = 0x8, LV_POS = 0xC };
#define LVF(it, off) (*(f32 *)&melee_item(it)->vars[(off)])
#define LVV(it, off) (*(Vec3 *)&melee_item(it)->vars[(off)])

// ref: itfoxlaser.c:it_8029C504
static void laser_spawn(World *w, Entity *owner, Vec3 pos, s32 msid, s32 kind, f32 angle, f32 speed)
{
    while (angle < 0.0F) angle += (f32)(2.0 * MELEE_PI);   // Item_NormalizeAngle
    while (angle > (f32)(2.0 * MELEE_PI)) angle -= (f32)(2.0 * MELEE_PI);
    bool right = !(!(angle < (f32)(MELEE_PI / 2)) && !(angle > (f32)(MELEE_PI * 3 / 2)));
    MeleeItemSpawn s = { kind, owner, v3(pos.x, pos.y, 0.0F), right ? 1.0F : -1.0F, -1, false };
    Entity *it = melee_item_spawn(w, &s);
    if (!it) return;
    melee_item_set_state(w, it, msid);
    const u8 *attr = melee_item_special(w, it);
    melee_item_set_lifetime(w, it, attr ? FoxLaserAttr_lifetime(attr) : 35.0F);
    LVF(it, LV_SCALE) = 0.0F;
    LVF(it, LV_ANGLE) = angle;
    LVF(it, LV_SPEED) = speed;
    LVV(it, LV_POS) = it->posture.pos;   // spawn.pos: the position it spawned at
}

// ref: it/kinds/inlines.h:Item_UpdateRayAnimation (velocity from the angle, the JObj's facing,
// tilt and length growing by |speed| / `divisor` up to `max_scale`) then it_80273130 (the life timer).
// Shared with the Ray Gun's shot (melee_itco.c), whose itRay_ItemVars are the same.
bool melee_ray_anim(World *w, Entity *it, f32 max_scale, f32 divisor)
{
    (void)w;
    MeleeItem *m = melee_item(it);
    f32 speed = LVF(it, LV_SPEED), ang = LVF(it, LV_ANGLE);
    Vec3 *v = &it->kin.ch[KIN_SELF];
    v->x = speed * melee_cosf(ang);
    v->y = speed * melee_sinf(ang);
    v->z = 0.0F;
    m->facing = v->x > 0.0F ? 1.0F : -1.0F;
    it->posture.facing = m->facing < 0.0F ? -1 : 1;
    m->rot.y = (f32)(MELEE_PI_2 * (f64)m->facing);
    f32 vx = m->facing == 1.0F ? -v->x : v->x;
    m->rot.x = (f32)MELEE_PI + melee_atan2f(v->y, vx);
    f32 *sc = &LVF(it, LV_SCALE);
    *sc += sm_absf(speed) / divisor;
    if (*sc > max_scale) *sc = max_scale;
    if (*sc < 1e-5F) *sc = 1e-3F;
    m->scale.z = *sc;
    return article_tick_life(it);   // it_80273130
}

static bool laser_anim(World *w, Entity *it)
{
    const u8 *attr = melee_item_special(w, it);
    return melee_ray_anim(w, it, attr ? FoxLaserAttr_scale(attr) : 3.0F, 11.25F);
}

void melee_ray_phys(World *w, Entity *it)
{
    (void)w;
    LVV(it, LV_POS) = it->posture.pos;
}

// ref: itfoxlaser.c:itFoxlaser_UnkMotion1_Coll -> it_8029C4D4: through a wall or floor, the shot
// ends next frame (its life set to 1; the position kept)
bool melee_ray_coll(World *w, Entity *it)
{
    Vec3 p = LVV(it, LV_POS);
    Vec2 q;
    if (melee_item_map_segment(w, (Vec2){ p.x, p.y }, (Vec2){ it->posture.pos.x, it->posture.pos.y }, &q, NULL))
        melee_item_set_lifetime(w, it, 1.0F);
    return false;
}

static bool destroy_now(World *w, Entity *it) { (void)w, (void)it; return true; }

// ref: itfoxlaser.c:itFoxLaser_Logic94_Reflected (turn round: facing, angle + pi, length reset)
static bool laser_reflected(World *w, Entity *it)
{
    (void)w;
    MeleeItem *m = melee_item(it);
    if (m->facing != m->reflect_dir) {
        m->facing = m->reflect_dir;
        it->posture.facing = m->facing < 0.0F ? -1 : 1;
        m->rot.y = (f32)(MELEE_PI_2 * (f64)m->facing);
    }
    LVF(it, LV_SCALE) = 1e-3F;
    m->scale.z = 1e-3F;
    f32 *a = &LVF(it, LV_ANGLE);
    *a += (f32)MELEE_PI;
    while (*a < 0.0F) *a += (f32)(2.0 * MELEE_PI);
    while (*a > (f32)(2.0 * MELEE_PI)) *a -= (f32)(2.0 * MELEE_PI);
    return false;
}

// ref: it/kinds/inlines.h:Item_BounceRayOffShield (lbVector_Mirror about the shield's normal)
bool melee_ray_shield_bounced(World *w, Entity *it)
{
    (void)w;
    MeleeItem *m = melee_item(it);
    Vec3 *v = &it->kin.ch[KIN_SELF];
    Vec3 n = m->shield_normal;
    f32 d = 2.0F * (v->x * n.x + v->y * n.y + v->z * n.z);   // lbVector_Mirror: v - 2 (v.n) n
    v->x -= d * n.x;
    v->y -= d * n.y;
    v->z -= d * n.z;
    LVF(it, LV_SCALE) = 1e-3F;
    f32 *a = &LVF(it, LV_ANGLE);
    *a = melee_atan2f(v->y, v->x);
    while (*a < 0.0F) *a += (f32)(2.0 * MELEE_PI);
    while (*a > (f32)(2.0 * MELEE_PI)) *a -= (f32)(2.0 * MELEE_PI);
    return false;
}

static const MeleeItemState kLaserStates[] = {
    { laser_anim, melee_ray_phys, melee_ray_coll },
    { laser_anim, melee_ray_phys, melee_ray_coll },
};
#define LASER(k, nm)                                                                                            \
    { .kind = k, .name = nm, .states = kLaserStates, .nstates = 2, .dmg_dealt = destroy_now, .reflected = laser_reflected, \
      .clanked = destroy_now, .absorbed = destroy_now, .shield_bounced = melee_ray_shield_bounced, .hit_shield = destroy_now, \
      .art_flags = SM_ARTF_PROJECTILE | SM_ARTF_SHIELDABLE | SM_ARTF_SHIELD_BOUNCE | SM_ARTF_STAGE_END }
static const MeleeItemDef kFoxLaser = LASER(IT_FOX_LASER, "fox_laser");
static const MeleeItemDef kFalcoLaser = LASER(IT_FALCO_LASER, "falco_laser");
static const MeleeItemDef kFoxBlaster = { .kind = IT_FOX_BLASTER, .name = "fox_blaster", .cosmetic = true };
static const MeleeItemDef kFalcoBlaster = { .kind = IT_FALCO_BLASTER, .name = "falco_blaster", .cosmetic = true };

// --- the illusion / phantasm afterimage (ref: it/kinds/itfoxillusion.c) -------------------------
// The afterimage carries the dash's hitbox: it sits where the fighter was two frames before
// (SpecialS.ghostEffectPos[1]) for Article special attr[0] frames, then hides for attr[1].

static Vec3 *ghost_pos(Entity *e, int i) { return (Vec3 *)&e->sm.vars[MV_S_GHOST + 12 * i]; }

// ref: ftFx_SpecialS_CheckGhostRemove: the owner left SpecialSStart..SpecialAirSEnd
static bool ghost_gone(World *w, Entity *it)
{
    Entity *o = melee_item_owner(w, it);
    return !o || o->sm.id < MS_SSTART || o->sm.id > MS_AIRSEND;
}

static bool illusion_anim(World *w, Entity *it)
{
    if (ghost_gone(w, it)) return true;
    it->art.life -= 1.0F;
    if (it->art.life <= 0.0F) {   // it_8029D798: hidden for attr[1] frames
        const u8 *attr = melee_item_special(w, it);
        it->art.life = attr ? be_f32(attr + 4) : 0.0F;
        melee_item_set_state(w, it, 2);
    }
    return false;
}

// itFoxillusion_Phys: the owner's position two frames back, and its TopN x rotation then
static void illusion_phys(World *w, Entity *it)
{
    Entity *o = melee_item_owner(w, it);
    if (!o) return;
    it->posture.pos = *ghost_pos(o, 1);
    melee_item(it)->rot.x = MV_F(o, MV_S_ROT + 4);
}

static bool illusion_hidden_anim(World *w, Entity *it)
{
    if (ghost_gone(w, it)) return true;
    it->art.life -= 1.0F;
    if (it->art.life <= 0.0F) {
        it->art.life = 0.0F;
        return true;
    }
    return false;
}

// itFoxIllusion_Logic14_DmgDealt: no hitlag for the afterimage
static bool illusion_dmg_dealt(World *w, Entity *it)
{
    (void)w;
    melee_item(it)->hitlag_dmg = 0;
    return false;
}

static const MeleeItemState kIllusionStates[] = {
    { illusion_anim, illusion_phys, NULL },
    { illusion_anim, illusion_phys, NULL },
    { illusion_hidden_anim, NULL, NULL },
};
static const MeleeItemDef kFoxIllusion = { .kind = IT_FOX_ILLUSION, .name = "fox_illusion", .states = kIllusionStates,
                                           .nstates = 3, .dmg_dealt = illusion_dmg_dealt };
static const MeleeItemDef kFalcoPhantasm = { .kind = IT_FALCO_PHANTASM, .name = "falco_phantasm",
                                             .states = kIllusionStates, .nstates = 3, .dmg_dealt = illusion_dmg_dealt };

// --- neutral special: the blaster (ref: ftfoxspecialn.c) ----------------------------------------

// The blaster's sounds (itfoxblaster.c itFoxBlaster_PlaySFX, ftfoxspecialn.c foxSFX / falcoSFX). The
// gun isn't simulated, so what it remembers for them (xDE0: drawn once; set_sfx_var2: its last
// visibility) lives in Fighter.u (MeleeExt.kind_vars), and its sounds are the fighter's.
enum { KV_GUN_DRAWN = 0, KV_GUN_VIS = 1, KV_GUN_OUT = 2 };   // KV_GUN_OUT: u.fx.x222C_blasterGObj != NULL (throws)
// Kirby with Fox's or Falco's hat runs the same neutral special (ref: ftKirby/ftkirbyspecialfox.c) with his own motion
// states, attribute layout (specialn_fx_* / specialn_fc_*), item kinds and the shot's origin
static bool kirby_hat(const World *w, const Entity *e) { return melee_char(w, e)->base.kind == MELEE_FT_KIRBY; }
static s32 fx_kind(const World *w, const Entity *e) { return kirby_hat(w, e) ? melee_kb_cvars(e)->hat : melee_char(w, e)->base.kind; }
static bool is_falco(const World *w, const Entity *e) { return fx_kind(w, e) == KIND_FALCO; }

static s32 shot_kind(const World *w, const Entity *e)
{
    if (kirby_hat(w, e)) return (s32)(is_falco(w, e) ? KBA(w, e, specialn_fc_blaster_projectile_id) : KBA(w, e, specialn_fx_blaster_projectile_id));
    return be_s32(fx_attr(w, e) + ftFox_DatAttrs_x1C_FOX_BLASTER_SHOT_ITKIND_OFF);
}
static s32 gun_kind(const World *w, const Entity *e)
{
    if (kirby_hat(w, e)) return (s32)(is_falco(w, e) ? KBA(w, e, specialn_fc_blaster_item_id) : KBA(w, e, specialn_fx_blaster_item_id));
    return be_s32(fx_attr(w, e) + ftFox_DatAttrs_x20_FOX_BLASTER_GUN_ITKIND_OFF);
}
static f32 blaster_angle(const World *w, const Entity *e)
{
    if (kirby_hat(w, e)) return is_falco(w, e) ? KBA(w, e, specialn_fc_launch_angle) : KBA(w, e, specialn_fx_launch_angle);
    return DA(w, e, x10_FOX_BLASTER_ANGLE);
}
static f32 blaster_vel(const World *w, const Entity *e)
{
    if (kirby_hat(w, e)) return is_falco(w, e) ? KBA(w, e, specialn_fc_launch_speed) : KBA(w, e, specialn_fx_launch_speed);
    return DA(w, e, x14_FOX_BLASTER_VEL);
}
static f32 blaster_lag(const World *w, const Entity *e)
{
    if (kirby_hat(w, e)) return is_falco(w, e) ? KBA(w, e, specialn_fc_freefall_toggle) : KBA(w, e, specialn_fx_freefall_toggle);
    return DA(w, e, x18_FOX_BLASTER_LANDING_LAG);
}

// The neutral special's six states: the fighter's own, or Kirby's copy (ftKb_MS_FxSpecialNStart .., FcSpecialNStart ..)
typedef struct FxN { s32 start, loop, end, astart, aloop, aend; } FxN;
static const FxN kFxN = { MS_NSTART, MS_NLOOP, MS_NEND, MS_AIRNSTART, MS_AIRNLOOP, MS_AIRNEND };
static const FxN kKbFxN = { 423, 424, 425, 426, 427, 428 }, kKbFcN = { 520, 521, 522, 523, 524, 525 };
static const FxN *fxn(const World *w, const Entity *e)
{
    if (!kirby_hat(w, e)) return &kFxN;
    return is_falco(w, e) ? &kKbFcN : &kKbFxN;
}

// ref: ftFox_SpecialN_GetHoldJoint (FtPart_RThumbNb, 0x32 in ftParts)
static Vec3 hold_joint(World *w, Entity *e, f32 z)
{
    return melee_joint_point(w, e, melee_part_joint(w, e, 49 /* FtPart_RThumbNb */), v3(0.0F, 1.2325000762939453F, z));
}

// ref: itfoxblaster.c:it_802AE1D0 -> it_802ADF10 (the gun's on_accessory the same frame): the muzzle blast,
// efSync_Spawn(1166 | Kirby's 1196, gun, &muzzle, &angle) at the muzzle (not flattened to z 0) and turned along the
// gun: the angle from its hold point to the muzzle (itFoxBlaster_SetShotAngle). Presentation only.
static void muzzle_blast(World *w, Entity *e)
{
    if (!melee_gfx_live(w)) return;
    bool kb = kirby_hat(w, e);
    Vec3 ft = kb ? melee_joint_point(w, e, 44, v3(0.0F, 1.45F, 5.016F)) : hold_joint(w, e, 4.263599872589111F);
    Vec3 it = kb ? melee_joint_point(w, e, 44, v3(0.0F, 1.45F, 0.016F)) : hold_joint(w, e, 0.013600001111626625F);
    melee_gfx_at(w, e, kb ? 1196 : 1166, ft, melee_atan2f(ft.y - it.y, ft.x - it.x), 0.0F);
}

// ref: ftFox_SpecialN_PrepareBlasterShot / FireBlasterShot (it_8029C6A4)
static void fire_shot(World *w, Entity *e)
{
    // (Kirby's: his joint 44, (0, 1.45, 5.016): ftKb_SpecialNFx_800FDF30 indexes Fighter.parts by FtPart_R3rdNa directly)
    Vec3 pos = kirby_hat(w, e) ? melee_joint_point(w, e, 44, v3(0.0F, 1.45F, 5.016F))
                               : hold_joint(w, e, 4.263599872589111F);
    pos.z = 0.0F;
    f32 ang = blaster_angle(w, e);
    if (FACING(e) != 1.0F) ang = (f32)(MELEE_PI - (f64)ang);
    laser_spawn(w, e, pos, 0, shot_kind(w, e), ang, blaster_vel(w, e));
    muzzle_blast(w, e);   // it_802AE1D0
    // ftFox_SpecialN_FireBlasterShot: the shot's sound, by facing
    static const s32 kFox[2] = { 110103, 110106 }, kFalco[2] = { 100099, 100102 };
    s32 k = FACING(e) == -1.0F;
    melee_sfx_play(w, e, is_falco(w, e) ? kFalco[k] : kFox[k], 0x7F, 0x40);
}

// ref: ftFx_SpecialN_CreateBlasterShot (accessory4_cb and the loops' anim_cb)
static void check_shot(World *w, Entity *e)
{
    if (e->sm.script_flags[2] != 0) {
        e->sm.script_flags[2] = 0;
        fire_shot(w, e);
    }
}

// ftFox_SpecialN_SpawnBlaster: the gun is presentation (an item serial is still taken)
static void spawn_blaster(World *w, Entity *e)
{
    MeleeItemSpawn s = { gun_kind(w, e), e, e->posture.pos, FACING(e), -1, false };
    melee_item_spawn(w, &s);
    melee_ext(e)->kind_vars[KV_GUN_DRAWN] = 0;
    melee_ext(e)->kind_vars[KV_GUN_VIS] = 1;
}

// it_802ADDD0: the gun put away (visibility 2) plays its sound once
static void gun_visibility(World *w, Entity *e, u32 vis)
{
    u8 *kv = melee_ext(e)->kind_vars;
    if (kv[KV_GUN_VIS] == vis) return;
    kv[KV_GUN_VIS] = (u8)vis;
    if (vis == 2) melee_sfx_play(w, e, is_falco(w, e) ? 0x18700 : 0x1AE14, 0x7F, 0x40);
}

// --- the throws' blaster shots (ref: ftfoxspecialn.c:ftFx_Throw_Anim, from ftCo_ThrowB/Hi/Lw_Anim) ---
// The script's cmd_vars[1] draws the gun (1: spawned, then shown), puts it away (2) or drops it (0);
// cmd_vars[3] its look; the throw flag b0 fires a shot from the thumb along the gun (the angle from
// the gun's hold point to the fighter's: both on RThumbNb, 4.2636 and 0.0136 along its z), as a
// state-1 laser (it_8029C6CC). The gun is presentation (an item serial is still taken, and its sounds
// are the fighter's); u.fx.x222C_blasterGObj is KV_GUN_OUT.
void melee_fox_throw_anim(World *w, Entity *e)
{
    u8 *kv = melee_ext(e)->kind_vars;
    if (!melee_anim_remaining(e)) {
        kv[KV_GUN_OUT] = 0;   // x222C = NULL; Fighter_SetDamageCallback(NULL)
        return;
    }
    MeleeHit *h = &melee_ext(e)->h;
    switch (e->sm.script_flags[1]) {
    case 1:
        if (!kv[KV_GUN_OUT]) {
            spawn_blaster(w, e);   // it_802AE8A8 (the gun's scale, it_8026BAE8: presentation)
            kv[KV_GUN_OUT] = 1;
            return;
        }
        gun_visibility(w, e, 1);   // it_802ADDD0(cmd_vars[1])
        if (e->sm.script_flags[3] == 1) {
            e->sm.script_flags[3] = 0;   // it_802AE538: the gun's look, its sound the first time
            if (!kv[KV_GUN_DRAWN]) {
                kv[KV_GUN_DRAWN] = 1;
                melee_sfx_play(w, e, is_falco(w, e) ? 0x186F1 : 0x1AE05, 0x7F, 0x40);
            }
        } else if (e->sm.script_flags[3] == 2) {
            e->sm.script_flags[3] = 0;   // it_802AE608: the gun's look only
        }
        if (h->throw_flags & 1) {   // ftCheckThrowB0
            h->throw_flags &= ~1;
            Vec3 ft = hold_joint(w, e, 4.263599872589111F), it = hold_joint(w, e, 0.013600001111626625F);
            ft.z = it.z = 0.0F;
            // ThrowB / ThrowHi / ThrowLw: it_8029C6CC (state 1)
            laser_spawn(w, e, ft, 1, shot_kind(w, e), melee_atan2f(ft.y - it.y, ft.x - it.x), blaster_vel(w, e));
            muzzle_blast(w, e);   // it_802AE1D0 (the gun's flash), then the shot's sound
            bool falco = is_falco(w, e);
            if (e->sm.id == MS_THROWHI || e->sm.id == MS_THROWLW) {
                melee_sfx_play(w, e, falco ? 100105 : 110109, 0x7F, 0x40);
            } else {
                static const s32 kFox[2] = { 110103, 110106 }, kFalco[2] = { 100099, 100102 };
                s32 k = FACING(e) == 1.0F;   // foxSFX[1 == facing_dir]: the other side's sound
                melee_sfx_play(w, e, falco ? kFalco[k] : kFox[k], 0x7F, 0x40);
            }
        }
        return;
    case 2:
        if (kv[KV_GUN_OUT]) {
            kv[KV_GUN_OUT] = 0;
            melee_sfx_play(w, e, is_falco(w, e) ? 100096 : 110100, 0x7F, 0x40);
        }
        return;
    case 0:
        kv[KV_GUN_OUT] = 0;   // ftpickupitem_80094818(gobj, 0): no held item here
        return;
    default:
        return;
    }
}

// The gun leaves with the throw: its damage callback (ftFx_Init_800E5588 -> RemoveBlaster) and the
// throw's end clear x222C; any other motion change out of a throw is one of them.
static void fox_on_motion(World *w, Entity *e, u32 mflags)
{
    (void)w, (void)mflags;
    if (e->sm.id < MS_THROWF || e->sm.id > MS_THROWLW) melee_ext(e)->kind_vars[KV_GUN_OUT] = 0;
}

static void n_enter(World *w, Entity *e)
{
    melee_land_from_air(w, e);   // ftCommon_8007D7FC
    change(w, e, fxn(w, e)->start, MF_NONE, 0.0F);
    clear_cmd_vars(e);
    melee_anim_step(w, e);
    GRV(e) = 0.0F;
    SELF(e) = v3(0.0F, 0.0F, 0.0F);
    MV_I(e, MV_N_LOOP) = 0;
    spawn_blaster(w, e);
}

static void air_n_enter(World *w, Entity *e)
{
    change(w, e, fxn(w, e)->astart, MF_NONE, 0.0F);
    clear_cmd_vars(e);
    melee_anim_step(w, e);
    MV_I(e, MV_N_LOOP) = 0;
    spawn_blaster(w, e);
}

static void n_blaster_update(World *w, Entity *e)
{
    gun_visibility(w, e, 1);
    if (e->sm.script_flags[3] == 1) {
        e->sm.script_flags[3] = 0;   // it_802AE538: the gun's look, and its sound the first time
        u8 *kv = melee_ext(e)->kind_vars;
        if (!kv[KV_GUN_DRAWN]) {
            kv[KV_GUN_DRAWN] = 1;
            melee_sfx_play(w, e, is_falco(w, e) ? 0x186F1 : 0x1AE05, 0x7F, 0x40);
        }
    }
}

static void n_start_anim(World *w, Entity *e, s32 loop)
{
    n_blaster_update(w, e);
    if (!melee_anim_remaining(e)) {
        change(w, e, loop, MF_SKIP_MODEL | MF_KEEP_GFX, 0.0F);
        melee_ext(e)->h.cb_accessory4 = CB_BLASTER_SHOT;
    }
}
static void nstart_update(World *w, Entity *e) { n_start_anim(w, e, fxn(w, e)->loop); }
static void airnstart_update(World *w, Entity *e) { n_start_anim(w, e, fxn(w, e)->aloop); }

static void n_loop_anim(World *w, Entity *e, s32 loop, s32 end)
{
    n_blaster_update(w, e);
    if (!melee_anim_remaining(e)) {
        if (MV_I(e, MV_N_LOOP) == 1) {
            // x21EC = ftFx_SpecialN_OnChangeAction: a new attack instance (ft_800892A0)
            melee_new_attack_instance(w, e);
            change(w, e, loop, MF_SKIP_MODEL | MF_KEEP_GFX, 0.0F);
            melee_ext(e)->h.cb_accessory4 = CB_BLASTER_SHOT;
            MV_I(e, MV_N_LOOP) = 0;
        } else {
            change(w, e, end, MF_SKIP_MODEL | MF_KEEP_GFX, 0.0F);
            e->sm.script_flags[1] = 1;
        }
    }
    check_shot(w, e);
}
static void nloop_update(World *w, Entity *e) { n_loop_anim(w, e, fxn(w, e)->loop, fxn(w, e)->end); }
static void airnloop_update(World *w, Entity *e) { n_loop_anim(w, e, fxn(w, e)->aloop, fxn(w, e)->aend); }

static bool n_end_anim(World *w, Entity *e)
{
    gun_visibility(w, e, e->sm.script_flags[1]);   // it_802ADDD0(gun, cmd_vars[1])
    if (e->sm.script_flags[3] == 2) e->sm.script_flags[3] = 0;
    return melee_anim_remaining(e);
}
static void nend_update(World *w, Entity *e)
{
    if (!n_end_anim(w, e)) melee_wait_enter(w, e, 0.0F);
}
static void airnend_update(World *w, Entity *e)
{
    if (n_end_anim(w, e)) return;
    f32 lag = blaster_lag(w, e);
    if (lag == 0.0F) melee_fall_enter(w, e);
    else melee_fallspecial_enter(w, e, true, false, true, 1.0F, lag);
}

// ftFox_SpecialN_CheckLoopInput
static void n_loop_input(World *w, Entity *e)
{
    (void)w;
    if (e->sm.script_flags[0] != 0 && (IN(e)->pressed & PAD_B)) MV_I(e, MV_N_LOOP) = 1;
}

static void phys_ground(World *w, Entity *e) { melee_phys_ground_friction(w, e); }
static void phys_air(World *w, Entity *e) { melee_phys_air(w, e); }
static void coll_run_off(World *w, Entity *e)
{
    if (!coll_ground_run_off(w, e)) melee_fall_enter(w, e);   // ft_80083F88
}

// --- side special: illusion / phantasm (ref: ftfoxspecials.c) -------------------------------------

static void s_enter(World *w, Entity *e)
{
    e->sm.script_flags[2] = 0;
    s32 grav = (s32)DA(w, e, x24_FOX_ILLUSION_GRAVITY_DELAY);
    GRV(e) /= DA(w, e, x28_FOX_ILLUSION_GROUND_VEL_X);
    change(w, e, MS_SSTART, MF_NONE, 0.0F);
    MV_I(e, MV_S_GRAVITY) = grav;
    melee_anim_step(w, e);
}

static void air_s_enter(World *w, Entity *e)
{
    e->sm.script_flags[2] = 0;
    s32 grav = (s32)DA(w, e, x24_FOX_ILLUSION_GRAVITY_DELAY);
    SELF(e).y = 0.0F;
    SELF(e).x /= DA(w, e, x28_FOX_ILLUSION_GROUND_VEL_X);
    change(w, e, MS_AIRSSTART, MF_NONE, 0.0F);
    MV_I(e, MV_S_GRAVITY) = grav;
    melee_anim_step(w, e);
    e->fighter.jumps_used = ATTR(w, e, max_jumps);
}

// ref: ftFox_SpecialS_SetVars (the dash's start: the trail is the current position)
static void s_trail_init(Entity *e)
{
    for (int i = 0; i < 4; i++) {
        *ghost_pos(e, i) = e->posture.pos;
        MV_F(e, MV_S_ROT + 4 * i) = e->pose.bone[0].r[0];   // ftPartGetRotX(fp, 0)
    }
}

// ref: ftFox_SpecialS_SetPhys (each frame of the dash: the trail moves on)
static void s_trail_step(Entity *e)
{
    for (int i = 3; i > 0; i--) {
        *ghost_pos(e, i) = *ghost_pos(e, i - 1);
        MV_F(e, MV_S_ROT + 4 * i) = MV_F(e, MV_S_ROT + 4 * (i - 1));
    }
    *ghost_pos(e, 0) = e->posture.pos;
    MV_F(e, MV_S_ROT) = e->pose.bone[0].r[0];
}

// ref: ftFx_SpecialS_Enter / ftFx_SpecialAirS_Enter
static void s_dash_enter(World *w, Entity *e, s32 msid)
{
    change(w, e, msid, MF_NONE, 0.0F);   // Ft_MF_SkipRumble
    s_trail_init(e);
}

static void sstart_update(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) s_dash_enter(w, e, MS_S);
}
static void airsstart_update(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) s_dash_enter(w, e, MS_AIRS);
}

static void sstart_physics(World *w, Entity *e)
{
    if (MV_I(e, MV_S_GRAVITY) != 0) MV_I(e, MV_S_GRAVITY)--;
    melee_phys_ground_friction(w, e);
}

static void airsstart_physics(World *w, Entity *e)
{
    if (MV_I(e, MV_S_GRAVITY) != 0) MV_I(e, MV_S_GRAVITY)--;
    else melee_fall_step(e, DA(w, e, x30_FOX_ILLUSION_UNK2), ATTR(w, e, terminal_velocity));
    melee_self_deaccel(e, DA(w, e, x2C_FOX_ILLUSION_UNK1));
}

static void sstart_map(World *w, Entity *e)
{
    if (!coll_ground_run_off(w, e)) {
        melee_to_air_all_jumps(w, e);   // ftFx_SpecialSStart_GroundToAir
        change(w, e, MS_AIRSSTART, MF_GROUNDAIR_COLL, X(e)->anim_frame);
    }
}

// ref: ftFx_SpecialAirSStart_Coll
static void airsstart_map(World *w, Entity *e)
{
    if (coll_air_ledge(w, e)) air_to_ground(w, e, MS_SSTART, MF_GROUNDAIR_COLL);
    else melee_cliff_catch(w, e);
}

// the afterimage item (ref: ftFox_SpecialS_CreateGhostItem -> it_8029CEB4, it_8029CFF0)
static void s_ghost(World *w, Entity *e)
{
    if (e->sm.script_flags[2] == 1) {
        e->sm.script_flags[2] = 0;
        s32 k = melee_char(w, e)->base.kind == KIND_FOX ? IT_FOX_ILLUSION : IT_FALCO_PHANTASM;
        MeleeItemSpawn s = { k, e, e->posture.pos, FACING(e), -1, false };
        Entity *it = melee_item_spawn(w, &s);
        if (!it) return;
        melee_ext(e)->h.no_cape_turn = 1;   // x2222_b2: a cape launches him instead of turning him
        const u8 *attr = melee_item_special(w, it);
        it->art.life = attr ? be_f32(attr) : 0.0F;
        melee_item_set_state(w, it, e->situation == SM_AIR ? 1 : 0);
        melee_item_owner_scale(it);   // it_80274594
        illusion_phys(w, it);  // it_802750F8: the item's physics (and empty collision) at once
    }
}

static void send_enter(World *w, Entity *e);
static void airsend_enter(World *w, Entity *e);

static void s_update(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) send_enter(w, e);
    s_ghost(w, e);
}
static void airs_update(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) airsend_enter(w, e);
    s_ghost(w, e);
}

// ref: ftFx_SpecialS_IASA: B shortens the dash
static void s_interrupt(World *w, Entity *e)
{
    if (IN(e)->pressed & PAD_B) {
        if (e->situation == SM_AIR) airsend_enter(w, e);
        else send_enter(w, e);
    }
}

// ref: ft_084E.c:ft_80085088 -> ft_800850E0 (root motion along the floor, else friction)
static void s_physics(World *w, Entity *e)
{
    if (X(e)->anim_flags & AF_TRANSN) GRV(e) = X(e)->transn_off.z * FACING(e);
    else melee_gr_deaccel(e, ATTR(w, e, ground_friction));
    melee_self_from_ground(w, e);
    s_trail_step(e);
}

// ref: ft_084E.c:ft_80085134 (the animation's root motion)
static void airs_physics(World *w, Entity *e)
{
    (void)w;
    SELF(e).x = X(e)->transn_off.z * FACING(e);
    SELF(e).y = X(e)->transn_off.y;
    s_trail_step(e);
}

static void s_map(World *w, Entity *e)
{
    if (!coll_ground_run_off(w, e)) {
        melee_to_air_all_jumps(w, e);   // ftFx_SpecialS_GroundToAir
        change(w, e, MS_AIRS, MF_GROUNDAIR_COLL | MF_KEEP_COLANIM_HIT, X(e)->anim_frame);
        e->sm.script_flags[2] = 0;
    }
}

// ref: ftFx_SpecialAirS_Coll
static void airs_map(World *w, Entity *e)
{
    if (coll_air_ledge(w, e)) {
        air_to_ground(w, e, MS_S, MF_GROUNDAIR_COLL | MF_KEEP_COLANIM_HIT);
        e->sm.script_flags[2] = 0;
    } else {
        melee_cliff_catch(w, e);
    }
}

static void send_enter(World *w, Entity *e)
{
    GRV(e) = DA(w, e, x34_FOX_ILLUSION_GROUND_END_VEL_X) * FACING(e);
    change(w, e, MS_SEND, MF_NONE, 0.0F);
    MV_I(e, MV_S_GRAVITY) = (s32)DA(w, e, x44_FOX_ILLUSION_FALL_ACCEL);
    melee_ext(e)->h.no_cape_turn = 1;   // ftFox_SpecialSEnd_SetVars: x2222_b2
}

static void airsend_enter(World *w, Entity *e)
{
    SELF(e).x = DA(w, e, x3C_FOX_ILLUSION_AIR_END_VEL_X) * FACING(e);
    SELF(e).y = 0.0F;
    change(w, e, MS_AIRSEND, MF_NONE, 0.0F);
    MV_I(e, MV_S_GRAVITY) = (s32)DA(w, e, x44_FOX_ILLUSION_FALL_ACCEL);
    melee_ext(e)->h.no_cape_turn = 1;   // ftFox_SpecialSEnd_SetVars: x2222_b2
}

static void send_update(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) melee_wait_enter(w, e, 0.0F);
}
static void airsend_update(World *w, Entity *e)
{
    if (!melee_anim_remaining(e))
        melee_fallspecial_enter(w, e, true, false, true, DA(w, e, x4C_FOX_ILLUSION_FREEFALL_MOBILITY),
                                DA(w, e, x50_FOX_ILLUSION_LANDING_LAG));
}

static void send_physics(World *w, Entity *e)
{
    if (MV_I(e, MV_S_GRAVITY) != 0) MV_I(e, MV_S_GRAVITY)--;
    melee_gr_deaccel(e, DA(w, e, x38_FOX_ILLUSION_GROUND_FRICTION));
    melee_self_from_ground(w, e);
    s_trail_step(e);
}

static void airsend_physics(World *w, Entity *e)
{
    if (MV_I(e, MV_S_GRAVITY) != 0) MV_I(e, MV_S_GRAVITY)--;
    else melee_fall_step(e, DA(w, e, x48_FOX_ILLUSION_TERMINAL_VELOCITY), ATTR(w, e, terminal_velocity));
    melee_self_deaccel(e, DA(w, e, x40_FOX_ILLUSION_AIR_MUL_X));
    s_trail_step(e);
}

static void send_map(World *w, Entity *e)
{
    if (!coll_ground_stop(w, e)) melee_fall_enter(w, e);
}

// ref: ftFx_SpecialAirSEnd_Coll
static void airsend_map(World *w, Entity *e)
{
    if (coll_air_ledge(w, e)) melee_landingfallspecial_enter(w, e, false, DA(w, e, x50_FOX_ILLUSION_LANDING_LAG));
    else melee_cliff_catch(w, e);
}

// --- up special: firefox / firebird (ref: ftfoxspecialhi.c) ---------------------------------------

#define HALF_PI32 1.5707963705062866F

// ref: ftFox_SpecialHi_RotateModel: XRotN turns with the flight (hurtboxes follow it)
static void hi_rotate(World *w, Entity *e)
{
    s32 j = melee_part_joint(w, e, FTPART_XROTN);
    if (j >= 0) {
        e->pose.bone[j].r[0] = (2.0F * (f32)MELEE_PI) - MV_F(e, MV_HI_ROT);
        e->pose.bone[j].flags &= ~(u32)SM_BONE_QUAT;
    }
}

static void hi_enter(World *w, Entity *e)
{
    s32 grav = (s32)DA(w, e, x54_FOX_FIREFOX_GRAVITY_DELAY);
    GRV(e) /= DA(w, e, x58_FOX_FIREFOX_VEL_X);
    change(w, e, MS_HIHOLD, MF_NONE, 0.0F);
    melee_gfx_joint(w, e, 1163, MEK_ATTACH, FTPART_TRANSN, v3(0, 0, 0), 0.0F, 0.0F, MEF_DESTROY_ON_CHANGE);   // charge
    MV_I(e, MV_HI_GRAVITY) = grav;
    melee_anim_step(w, e);
}

static void air_hi_enter(World *w, Entity *e)
{
    s32 grav = (s32)DA(w, e, x54_FOX_FIREFOX_GRAVITY_DELAY);
    SELF(e).x /= DA(w, e, x58_FOX_FIREFOX_VEL_X);
    SELF(e).y = 0.0F;
    change(w, e, MS_HIHOLDAIR, MF_NONE, 0.0F);
    melee_gfx_joint(w, e, 1163, MEK_ATTACH, FTPART_TRANSN, v3(0, 0, 0), 0.0F, 0.0F, MEF_DESTROY_ON_CHANGE);   // charge
    MV_I(e, MV_HI_GRAVITY) = grav;
    melee_anim_step(w, e);
}

static void airhi_launch(World *w, Entity *e);
static void airhi_air_to_ground(World *w, Entity *e);

static void hihold_update(World *w, Entity *e)
{
    if (melee_anim_remaining(e)) return;
    if (e->situation == SM_AIR) airhi_launch(w, e);
    else airhi_air_to_ground(w, e);
}

static void hiholdair_physics(World *w, Entity *e)
{
    if (MV_I(e, MV_HI_GRAVITY) != 0) MV_I(e, MV_HI_GRAVITY) -= 1;
    else melee_fall_step(e, DA(w, e, x60_FOX_FIREFOX_FALL_ACCEL), ATTR(w, e, terminal_velocity));
    melee_self_deaccel(e, DA(w, e, x5C_FOX_FIREFOX_AIR_MOMENTUM_PRESERVE_X));
}

#define MF_HI_COLL (MF_KEEP_GFX | MF_SKIP_MAT_ANIM | MF_UPDATE_CMD | 0xC4C1000u)

static void hihold_map(World *w, Entity *e)
{
    if (!coll_ground_run_off(w, e)) {
        s32 grav = MV_I(e, MV_HI_GRAVITY);
        melee_to_air_all_jumps(w, e);   // ftFx_SpecialHiHold_GroundToAir
        change(w, e, MS_HIHOLDAIR, MF_HI_COLL, X(e)->anim_frame);
        MV_I(e, MV_HI_GRAVITY) = grav;   // the flags keep the motion vars (UpdateCmd changes the state only)
    }
}

// ref: ftFx_SpecialHiHoldAir_Coll
static void hiholdair_map(World *w, Entity *e)
{
    if (coll_air_ledge(w, e)) {
        s32 grav = MV_I(e, MV_HI_GRAVITY);
        air_to_ground(w, e, MS_HIHOLD, MF_HI_COLL);
        MV_I(e, MV_HI_GRAVITY) = grav;
        melee_clamp_air_drift(w, e);
        return;
    }
    melee_cliff_catch(w, e);
}

// ref: lbvector.c:lbVector_AngleXY (the angle between two vectors in the xy plane)
static f32 angle_xy(Vec2 a, Vec2 b)
{
    f32 la = sm_sqrtf(a.x * a.x + a.y * a.y), lb = sm_sqrtf(b.x * b.x + b.y * b.y);
    f32 d = la * lb;
    if (d < 0.0000001F) return 0.0F;
    d = (a.x * b.x + a.y * b.y) / d;
    if (d > 1.0F) d = 1.0F;
    if (d < -1.0F) d = -1.0F;
    return melee_acosf(d);
}

// ref: ftFx_SpecialAirHi_Enter (the launch direction from the stick)
static void airhi_launch(World *w, Entity *e)
{
    f32 sy = sm_absf(LSY(e)), sx = sm_absf(LSX(e));   // stickGetDir
    f32 rot;
    if (sx + sy >= DA(w, e, x64_FOX_FIREFOX_DIRECTION_STICK_RANGE_MIN)) {
        if (sx > DA(w, e, x88_FOX_FIREFOX_FACING_STICK_RANGE_MIN)) e->posture.facing = LSX(e) >= 0.0F ? 1 : -1;
        rot = melee_atan2f(LSY(e), LSX(e) * FACING(e));
    } else {
        rot = HALF_PI32;
    }
    change(w, e, MS_AIRHI, MF_NONE, 0.0F);
    MV_F(e, MV_HI_ROT) = rot;
    // ftFx_SpecialHi_CreateLaunchGFX: the flame on HipN, turned by the launch angle each frame
    melee_gfx_joint(w, e, 1164, MEK_ATTACH_PARAM, FTPART_HIPN, v3(0, 0, 0), rot, 0.0F, MEF_DESTROY_ON_CHANGE);
    MV_I(e, MV_HI_TRAVEL) = (s32)DA(w, e, x68_FOX_FIREFOX_DURATION);
    MV_I(e, MV_HI_UNK) = 0;
    MV_I(e, MV_HI_UNK2) = 0;
    f32 sp = DA(w, e, x74_FOX_FIREFOX_SPEED);
    SELF(e).x = FACING(e) * (sp * melee_cosf(rot));
    SELF(e).y = sp * melee_sinf(rot);
    hi_rotate(w, e);
    e->fighter.jumps_used = ATTR(w, e, max_jumps);
}

// ref: ftFx_SpecialAirHi_AirToGround (the hold ended on the ground: along it if the stick points
// away from the floor's normal, else into the air)
static void airhi_air_to_ground(World *w, Entity *e)
{
    f32 sy = sm_absf(LSY(e)), sx = sm_absf(LSX(e));
    if (!(sx + sy < DA(w, e, x64_FOX_FIREFOX_DIRECTION_STICK_RANGE_MIN))) {
        Vec2 st = { LSX(e), LSY(e) };
        if (!(angle_xy(e->coll.floor_normal, st) < HALF_PI32) && !melee_platform_pass(w, e)) {
            e->posture.facing = LSX(e) >= 0.0F ? 1 : -1;   // ftCommon_UpdateFacing
            change(w, e, MS_HI, MF_NONE, 0.0F);
            MV_I(e, MV_HI_TRAVEL) = (s32)DA(w, e, x68_FOX_FIREFOX_DURATION);
            MV_I(e, MV_HI_UNK) = 0;
            MV_I(e, MV_HI_UNK2) = 0;
            GRV(e) = DA(w, e, x74_FOX_FIREFOX_SPEED) * FACING(e);
            Vec2 n = e->coll.floor_normal;
            MV_F(e, MV_HI_ROT) = melee_atan2f(-n.x * FACING(e), n.y);
            hi_rotate(w, e);
            return;
        }
    }
    melee_to_air_all_jumps(w, e);
    airhi_launch(w, e);
}

static void hilanding_ground_to_air(World *w, Entity *e);
static void hifall_air_to_ground(World *w, Entity *e);

static void hi_update(World *w, Entity *e)
{
    MV_I(e, MV_HI_TRAVEL)--;
    if (MV_I(e, MV_HI_TRAVEL) <= 0) {
        if (e->situation == SM_AIR) hilanding_ground_to_air(w, e);
        else hifall_air_to_ground(w, e);
    }
}

static void hi_physics(World *w, Entity *e)
{
    MV_I(e, MV_HI_UNK)++;
    if ((f32)MV_I(e, MV_HI_UNK) >= DA(w, e, x70_FOX_FIREFOX_DURATION_END))
        melee_gr_deaccel(e, DA(w, e, x78_FOX_FIREFOX_REVERSE_ACCEL));
    melee_self_from_ground(w, e);
}

static void airhi_physics(World *w, Entity *e)
{
    MV_I(e, MV_HI_UNK)++;
    if ((f32)MV_I(e, MV_HI_UNK) >= DA(w, e, x70_FOX_FIREFOX_DURATION_END)) {
        f32 r = DA(w, e, x78_FOX_FIREFOX_REVERSE_ACCEL), rot = MV_F(e, MV_HI_ROT);
        SELF(e).x = -((FACING(e) * (r * melee_cosf(rot))) - SELF(e).x);
        SELF(e).y = -((r * melee_sinf(rot)) - SELF(e).y);
    }
}

static void hi_map(World *w, Entity *e)
{
    MV_I(e, MV_HI_UNK2) += 1;
    if (!coll_ground_run_off(w, e)) {
        // ftFx_SpecialHi_GroundToAir: into the air, the hitboxes kept
        s32 keep[5];
        for (int i = 0; i < 5; i++) keep[i] = MV_I(e, 4 * i);
        melee_to_air_all_jumps(w, e);
        change(w, e, MS_AIRHI, MF_SKIP_HIT | MF_HI_COLL, X(e)->anim_frame);
        for (int i = 0; i < 5; i++) MV_I(e, 4 * i) = keep[i];
        return;
    }
    if (X(e)->env_flags & (MELEE_COLLIDE_FLOOR_PUSH | MELEE_COLLIDE_FLOOR_HUG)) {
        Vec2 n = e->coll.floor_normal;
        MV_F(e, MV_HI_ROT) = melee_atan2f(-n.x * FACING(e), n.y);
        hi_rotate(w, e);
    }
}

static void hibound_enter(World *w, Entity *e);

// ref: ftFx_SpecialAirHi_Coll (a bounce off a steep floor, else a ledge, else slide and turn along
// walls; the ledges on either side). A landing that isn't a bounce falls through to the ledge and
// wall tests, as the game's does.
static void airhi_map(World *w, Entity *e)
{
    f32 lim = 0.01745329238474369F * (90.0F + DA(w, e, x94_FOX_FIREFOX_BOUND_ANGLE));
    u32 env;
    Vec2 v = { SELF(e).x, SELF(e).y };
    bool turn = false;
    if (coll_air_ledge_both(w, e)) {
        bool bound = MV_I(e, MV_HI_UNK2) >= DA(w, e, x6C_FOX_FIREFOX_BOUNCE_VAR) || !melee_platform_pass(w, e);
        env = X(e)->env_flags;
        if (bound) {
            bool floor = (env & (MELEE_COLLIDE_FLOOR_PUSH | MELEE_COLLIDE_FLOOR_HUG)) != 0;
            if (!floor || !(angle_xy(e->coll.floor_normal, v) < lim)) {
                hibound_enter(w, e);
                return;
            }
            turn = true;
        }
    }
    if (!turn) {
        if (melee_cliff_catch(w, e)) return;
        env = X(e)->env_flags;
        f32 a;
        if (env & (MELEE_COLLIDE_CEIL_PUSH | MELEE_COLLIDE_CEIL_HUG)) a = angle_xy(e->coll.ceil_normal, v);
        else if (env & MELEE_COLLIDE_LWALL_MASK) a = angle_xy(e->coll.lwall_normal, v);
        else if (env & MELEE_COLLIDE_RWALL_MASK) a = angle_xy(e->coll.rwall_normal, v);
        else return;
        turn = a < lim;
    }
    if (!turn) return;
    e->posture.facing = SELF(e).x >= 0.0F ? 1 : -1;
    MV_F(e, MV_HI_ROT) = melee_atan2f(SELF(e).y, SELF(e).x * FACING(e));
    hi_rotate(w, e);
}

// ref: ftFx_SpecialHiLanding_GroundToAir (the flight ended in the air)
static void hilanding_ground_to_air(World *w, Entity *e) { change(w, e, MS_HIFALL, MF_NONE, 0.0F); }

// ref: ftFx_SpecialHiFall_AirToGround (the flight ended on the ground)
static void hifall_air_to_ground(World *w, Entity *e)
{
    if (e->situation == SM_AIR) melee_land_from_air(w, e);
    change(w, e, MS_HILANDING, MF_NONE, 0.0F);
}

static void hilanding_update(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) melee_wait_enter(w, e, 0.0F);
}

static void hifall_update(World *w, Entity *e)
{
    if (!melee_anim_remaining(e))
        melee_fallspecial_enter(w, e, true, false, true, DA(w, e, x8C_FOX_FIREFOX_FREEFALL_MOBILITY),
                                DA(w, e, x90_FOX_FIREFOX_LANDING_LAG));
}

static void hilanding_physics(World *w, Entity *e)
{
    melee_gr_deaccel(e, DA(w, e, x7C_FOX_FIREFOX_GROUND_MOMENTUM_END));
    melee_self_from_ground(w, e);
}

static void hilanding_map(World *w, Entity *e)
{
    if (!coll_ground_run_off(w, e))
        melee_fallspecial_enter(w, e, true, false, true, DA(w, e, x8C_FOX_FIREFOX_FREEFALL_MOBILITY),
                                DA(w, e, x90_FOX_FIREFOX_LANDING_LAG));
}

// ref: ftFx_SpecialHiFall_Coll -> ftFx_SpecialHiFall_Enter (landing the fall: the end of the landing)
static void hifall_map(World *w, Entity *e)
{
    if (coll_air_ledge_both(w, e)) {
        melee_land_from_air(w, e);
        change(w, e, MS_HILANDING, MF_UPDATE_CMD, 13.0F);   // Ft_MF_SkipColAnim | Ft_MF_UpdateCmd
        melee_anim_step(w, e);
        return;
    }
    melee_cliff_catch(w, e);
}

static void hibound_enter(World *w, Entity *e)
{
    change(w, e, MS_HIBOUND, MF_NONE, 0.0F);
    melee_anim_step(w, e);
    SELF(e).x *= DA(w, e, x84_FOX_FIREFOX_BOUND_VEL_X);
    e->sm.script_flags[0] = 0;
}

static void hibound_update(World *w, Entity *e)
{
    f32 mob = DA(w, e, x8C_FOX_FIREFOX_FREEFALL_MOBILITY), lag = DA(w, e, x90_FOX_FIREFOX_LANDING_LAG);
    if (e->sm.script_flags[0] != 0 && e->situation == SM_AIR) {
        melee_fallspecial_enter(w, e, true, false, true, mob, lag);
        e->fighter.jumps_used = ATTR(w, e, max_jumps);
        return;
    }
    if (!melee_anim_remaining(e)) {
        if (e->situation == SM_AIR) {
            melee_fallspecial_enter(w, e, true, false, true, mob, lag);
            e->fighter.jumps_used = ATTR(w, e, max_jumps);
            return;
        }
        melee_wait_enter(w, e, 0.0F);
    }
}

static void hibound_physics(World *w, Entity *e)
{
    if (e->situation == SM_AIR) {
        SELF(e).y = X(e)->transn_off.y;   // ft_800851C0
        melee_self_deaccel_quick_air(w, e);
        return;
    }
    melee_phys_ground_friction(w, e);
}

// ref: ftFx_SpecialHiBound_Coll
static void hibound_map(World *w, Entity *e)
{
    if (e->situation == SM_AIR) {
        if (coll_air_ledge(w, e)) melee_land_from_air(w, e);
        else melee_cliff_catch(w, e);
    } else if (!coll_ground_stop(w, e)) {
        melee_fall_enter(w, e);   // ft_80084104
    }
}

// --- down special: reflector / shine (ref: ftfoxspeciallw.c) --------------------------------------

#define MF_LW_COLL (MF_GROUNDAIR_COLL | MF_KEEP_GFX)
#define MF_LWEND_COLL (MF_UPDATE_CMD)

static void lw_set_vars(World *w, Entity *e)
{
    MV_I(e, MV_LW_RELEASE_LAG) = (s32)DA(w, e, x98_FOX_REFLECTOR_RELEASE_LAG);
    MV_I(e, MV_LW_RELEASE) = 0;
    e->sm.script_flags[1] = 4;
    MV_I(e, MV_LW_GRAVITY) = DA(w, e, xA4_FOX_REFLECTOR_GRAVITY_DELAY);
}

// ftFx_SpecialLw_Create*GFX (accessory4_cb): the shine's model on HipN, gone at the next motion change
// that doesn't keep its effects (x2219_b0); ftCommon_8007DB24 ends the previous one first.
static void lw_gfx(World *w, Entity *e, u32 gfx, bool kill)
{
    if (kill) melee_gfx_kill(w, e);
    melee_gfx_joint(w, e, gfx, MEK_ATTACH, FTPART_HIPN, v3(0, 0, 0), 0.0F, 0.0F, MEF_DESTROY_ON_CHANGE);
}

static void lw_enter(World *w, Entity *e)
{
    change(w, e, MS_LWSTART, MF_NONE, 0.0F);
    lw_gfx(w, e, 1161, false);
    melee_anim_step(w, e);
    lw_set_vars(w, e);
}

static void air_lw_enter(World *w, Entity *e)
{
    SELF(e).y = 0.0F;
    SELF(e).x /= DA(w, e, xA8_FOX_REFLECTOR_MOMENTUM_PRESERVE_X);
    change(w, e, MS_AIRLWSTART, MF_NONE, 0.0F);
    lw_gfx(w, e, 1161, false);
    melee_anim_step(w, e);
    lw_set_vars(w, e);
}

// ref: ftFx_SpecialLw_CreateReflectHit (ftColl_CreateReflectHit with the attributes' ReflectDesc)
static void lw_reflect(World *w, Entity *e)
{
    MeleeReflectDesc d = melee_reflect_desc(fx_attr(w, e) + ftFox_DatAttrs_xB0_FOX_REFLECTOR_REFLECTION_OFF);
    melee_reflect_create(w, e, &d, CB_REFLECT_HIT);
}

// A motion change keeps the reflector's state vars only through the flags the game passes (the
// SpecialLw vars sit in the motion vars, which a change doesn't clear); we copy them round it.
typedef struct LwVars { s32 v[4]; } LwVars;
static LwVars lw_save(const Entity *e) { LwVars s; memcpy(s.v, e->sm.vars, sizeof s.v); return s; }
static void lw_load(Entity *e, LwVars s) { memcpy(e->sm.vars, s.v, sizeof s.v); }

static void lwloop_enter(World *w, Entity *e, s32 msid)
{
    LwVars s = lw_save(e);
    change(w, e, msid, MF_KEEP_GFX, 0.0F);
    lw_load(e, s);
    lw_reflect(w, e);
    lw_gfx(w, e, 1160, true);
}

static void lwstart_anim(World *w, Entity *e)
{
    if (!held_b(e)) MV_I(e, MV_LW_RELEASE) = 1;
    if (!melee_anim_remaining(e)) lwloop_enter(w, e, e->situation == SM_GROUND ? MS_LWLOOP : MS_AIRLWLOOP);
}

// ref: ftCo_Pass.c:ftCo_80099F1C then ftCo_8009A184 (drop through a platform)
static bool lw_pass(World *w, Entity *e, s32 air_msid)
{
    if (!(LSY(e) <= -CD(w, x464) && (s32)IN(e)->timer_ly < CD(w, x468) && melee_on_platform(w, e))) return false;
    LwVars s = lw_save(e);
    melee_to_air(e);
    melee_clamp_air_drift(w, e);
    SELF(e).y = CD(w, x46C);
    change(w, e, air_msid, MF_LW_COLL, X(e)->anim_frame);
    lw_load(e, s);
    melee_pass_floor(w, e);   // mpUpdateFloorSkip
    IN(e)->timer_ly = 0xFE;
    lw_reflect(w, e);
    return true;
}

static void lwstart_interrupt(World *w, Entity *e) { lw_pass(w, e, MS_AIRLWSTART); }

static void lw_air_physics(World *w, Entity *e)
{
    if (MV_I(e, MV_LW_GRAVITY) != 0) MV_I(e, MV_LW_GRAVITY)--;
    else melee_fall_step(e, DA(w, e, xAC_FOX_REFLECTOR_FALL_ACCEL), ATTR(w, e, terminal_velocity));
    melee_self_deaccel_quick_air(w, e);
}

static void lwstart_map(World *w, Entity *e)
{
    if (!coll_ground_run_off(w, e)) {
        LwVars s = lw_save(e);
        ground_to_air(w, e, MS_AIRLWSTART, MF_LW_COLL);
        lw_load(e, s);
    }
}

static void airlwstart_map(World *w, Entity *e)
{
    if (coll_air(w, e)) {
        LwVars s = lw_save(e);
        air_to_ground(w, e, MS_LWSTART, MF_LW_COLL);
        lw_load(e, s);
        melee_clamp_air_drift(w, e);
    }
}

static void lwend_enter(World *w, Entity *e, s32 msid) { change(w, e, msid, MF_NONE, 0.0F); }

static void lwloop_anim(World *w, Entity *e)
{
    if (!held_b(e)) MV_I(e, MV_LW_RELEASE) = 1;
    if (MV_I(e, MV_LW_RELEASE_LAG) > 0) MV_I(e, MV_LW_RELEASE_LAG)--;
    if (MV_I(e, MV_LW_RELEASE_LAG) <= 0 && MV_I(e, MV_LW_RELEASE))
        lwend_enter(w, e, e->situation == SM_GROUND ? MS_LWEND : MS_AIRLWEND);
}

// ref: ftFx_SpecialLw_Turn: the facing flips once the turn is past its middle; TopN turns
static void lw_turn(World *w, Entity *e)
{
    f32 frames = DA(w, e, x9C_FOX_REFLECTOR_TURN_FRAMES);
    MV_I(e, MV_LW_TURN)--;
    if (e->sm.script_flags[0] == 0 && (f32)MV_I(e, MV_LW_TURN) <= frames) {
        e->sm.script_flags[0] = 1;
        e->posture.facing = -e->posture.facing;
    }
    // ftPartSetRotY(fp, 0, -(MTXDegToRad(180 / frames) - ftPartGetRotZ(fp, 0))); the decomp's
    // ftPartGetRotZ reads the rotation's y (HSD_JObjGetRotationY), so TopN turns by 180/frames
    e->pose.bone[0].r[1] = -((0.017453292F * (180.0F / frames)) - e->pose.bone[0].r[1]);
}

static bool lwturn_check(World *w, Entity *e);

static void lwloop_interrupt(World *w, Entity *e)
{
    if (lwturn_check(w, e)) return;
    if (melee_gate_jump(w, e)) return;   // ftCo_Jump_CheckInput: the jump-cancelled shine
    lw_pass(w, e, MS_AIRLWLOOP);
}

static void airlwloop_interrupt(World *w, Entity *e)
{
    if (lwturn_check(w, e)) return;
    melee_gate_jumpaerial(w, e);          // ftCo_800CB870
}

// ref: ftColl_8007AEF8: the reflector's centre is computed again at its next test
static void reflect_refresh(Entity *e) { melee_ext(e)->h.reflect_done = 0; }

static void lwloop_physics(World *w, Entity *e)
{
    melee_phys_ground_friction(w, e);
    reflect_refresh(e);
}

static void airlwloop_physics(World *w, Entity *e)
{
    lw_air_physics(w, e);
    reflect_refresh(e);
}

static void lwloop_map(World *w, Entity *e)
{
    if (!coll_ground_run_off(w, e)) {
        LwVars s = lw_save(e);
        ground_to_air(w, e, MS_AIRLWLOOP, MF_LW_COLL);
        lw_load(e, s);
        lw_reflect(w, e);
    }
}

static void airlwloop_map(World *w, Entity *e)
{
    if (coll_air(w, e)) {
        LwVars s = lw_save(e);
        air_to_ground(w, e, MS_LWLOOP, MF_LW_COLL);
        lw_load(e, s);
        melee_clamp_air_drift(w, e);
        lw_reflect(w, e);
    }
}

// ftFx_SpecialLwHit_SetCall / SetReflectVars: the reflector stays on through a ground/air change
static void lw_set_call(Entity *e)
{
    MeleeHit *h = &melee_ext(e)->h;
    e->hit.reflect.mode = SM_RFL_REFLECT;
    h->cb_reflect = CB_REFLECT_HIT;
}

// ref: ftFx_SpecialLwTurn_Check (ftCo_800C97A8: the stick turned back)
static bool lwturn_check(World *w, Entity *e)
{
    if (!(LSX(e) * FACING(e) <= CD(w, x34))) return false;
    LwVars s = lw_save(e);
    change(w, e, e->situation == SM_GROUND ? MS_LWTURN : MS_AIRLWTURN, MF_KEEP_GFX, 0.0F);
    lw_load(e, s);
    lw_set_call(e);
    MV_I(e, MV_LW_TURN) = (s32)DA(w, e, x9C_FOX_REFLECTOR_TURN_FRAMES);
    e->sm.script_flags[0] = 0;
    lw_turn(w, e);
    return true;
}

// ref: ftFx_SpecialLwHit_Check: back to the loop, or the end once released
static bool lwhit_check(World *w, Entity *e)
{
    if (MV_I(e, MV_LW_RELEASE_LAG) <= 0 && MV_I(e, MV_LW_RELEASE)) {
        lwend_enter(w, e, e->situation == SM_GROUND ? MS_LWEND : MS_AIRLWEND);
        return false;
    }
    lwloop_enter(w, e, e->situation == SM_GROUND ? MS_LWLOOP : MS_AIRLWLOOP);
    return true;
}

static void update_release(Entity *e)
{
    if (!held_b(e)) MV_I(e, MV_LW_RELEASE) = 1;
    if (MV_I(e, MV_LW_RELEASE_LAG) > 0) MV_I(e, MV_LW_RELEASE_LAG)--;
}

static void lwturn_anim(World *w, Entity *e)
{
    update_release(e);
    lw_turn(w, e);
    if (MV_I(e, MV_LW_TURN) <= 0) lwhit_check(w, e);
}

static void lwturn_map(World *w, Entity *e)
{
    if (!coll_ground_run_off(w, e)) {
        LwVars s = lw_save(e);
        ground_to_air(w, e, MS_AIRLWTURN, MF_LW_COLL);
        lw_load(e, s);
        lw_set_call(e);
    }
}

static void airlwturn_map(World *w, Entity *e)
{
    if (coll_air(w, e)) {
        LwVars s = lw_save(e);
        air_to_ground(w, e, MS_LWTURN, MF_LW_COLL);
        lw_load(e, s);
        melee_clamp_air_drift(w, e);
        lw_set_call(e);
    }
}

// ref: ftFx_SpecialLwHit_Enter (reflect_hit_cb: a projectile came back off the reflector)
static void lwhit_enter(World *w, Entity *e)
{
    e->posture.facing = melee_ext(e)->h.reflect_dir < 0.0F ? -1 : 1;
    // ref: ftFx_SpecialLwHit_Enter: lb_8000B1CC(HipN) then lb_800119DC(pos, 120, 3, 0.1, pi/3)
    Vec3 hip = melee_joint_point(w, e, melee_part_joint(w, e, FTPART_HIPN), v3(0.0F, 0.0F, 0.0F));
    melee_dyn_wind_point(w, e, hip, 120, 3.0F, 0.1F, (f32)(MELEE_PI / 3.0));
    LwVars s = lw_save(e);
    change(w, e, e->situation == SM_GROUND ? MS_LWHIT : MS_AIRLWHIT, MF_NONE, 0.0F);
    lw_load(e, s);
    lw_set_call(e);
    lw_gfx(w, e, 1162, false);
}

static void lwhit_anim(World *w, Entity *e)
{
    update_release(e);
    if (!melee_anim_remaining(e)) lwhit_check(w, e);
}

static void lwhit_map(World *w, Entity *e)
{
    if (!coll_ground_run_off(w, e)) {
        LwVars s = lw_save(e);
        ground_to_air(w, e, MS_AIRLWHIT, MF_LW_COLL);
        lw_load(e, s);
        lw_set_call(e);
    }
}

static void airlwhit_map(World *w, Entity *e)
{
    if (coll_air(w, e)) {
        LwVars s = lw_save(e);
        air_to_ground(w, e, MS_LWHIT, MF_LW_COLL);
        lw_load(e, s);
        melee_clamp_air_drift(w, e);
        lw_set_call(e);
    }
}

static void lwend_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) melee_idle_enter(w, e);
}

static void lwend_map(World *w, Entity *e)
{
    if (!coll_ground_run_off(w, e)) {
        LwVars s = lw_save(e);
        ground_to_air(w, e, MS_AIRLWEND, MF_LWEND_COLL);
        lw_load(e, s);
    }
}

static void airlwend_map(World *w, Entity *e)
{
    if (coll_air(w, e)) {
        LwVars s = lw_save(e);
        air_to_ground(w, e, MS_LWEND, MF_LWEND_COLL);
        lw_load(e, s);
        melee_clamp_air_drift(w, e);
    }
}

// --- callbacks ------------------------------------------------------------------------------

static void fox_callback(World *w, Entity *e, u32 id, Entity *other)
{
    (void)other;
    if (id == CB_BLASTER_SHOT) check_shot(w, e);   // accessory4_cb: ftFx_SpecialN_CreateBlasterShot
    else if (id == CB_REFLECT_HIT) lwhit_enter(w, e);   // reflect_hit_cb: ftFx_SpecialLwHit_Enter
}

// --- the table (ref: ftfox.c ftFx_Init_MotionStateTable) ------------------------------------------

#define S(id, name, sm, move, upd, intr, phys, map) [id - MS_COUNT] = { { name, id, -1, upd, intr, phys, map }, sm, move }
static const MeleeStateDef kFoxStates[MS_FOX_COUNT - MS_COUNT] = {
    S(MS_NSTART, "SpecialNStart", SM_NSTART, MOVE_SPECIALN, nstart_update, n_loop_input, phys_ground, coll_run_off),
    S(MS_NLOOP, "SpecialNLoop", SM_NLOOP, MOVE_SPECIALN, nloop_update, n_loop_input, phys_ground, coll_run_off),
    S(MS_NEND, "SpecialNEnd", SM_NEND, MOVE_SPECIALN, nend_update, NULL, phys_ground, coll_run_off),
    S(MS_AIRNSTART, "SpecialAirNStart", SM_AIRNSTART, MOVE_SPECIALN, airnstart_update, n_loop_input, phys_air, coll_air_catch),
    S(MS_AIRNLOOP, "SpecialAirNLoop", SM_AIRNLOOP, MOVE_SPECIALN, airnloop_update, n_loop_input, phys_air, coll_air_catch),
    S(MS_AIRNEND, "SpecialAirNEnd", SM_AIRNEND, MOVE_SPECIALN, airnend_update, NULL, phys_air, coll_air_catch),
    S(MS_SSTART, "SpecialSStart", SM_SSTART, MOVE_SPECIALS, sstart_update, NULL, sstart_physics, sstart_map),
    S(MS_S, "SpecialS", SM_S, MOVE_SPECIALS, s_update, s_interrupt, s_physics, s_map),
    S(MS_SEND, "SpecialSEnd", SM_SEND, MOVE_SPECIALS, send_update, NULL, send_physics, send_map),
    S(MS_AIRSSTART, "SpecialAirSStart", SM_AIRSSTART, MOVE_SPECIALS, airsstart_update, NULL, airsstart_physics, airsstart_map),
    S(MS_AIRS, "SpecialAirS", SM_AIRS, MOVE_SPECIALS, airs_update, s_interrupt, airs_physics, airs_map),
    S(MS_AIRSEND, "SpecialAirSEnd", SM_AIRSEND, MOVE_SPECIALS, airsend_update, NULL, airsend_physics, airsend_map),
    S(MS_HIHOLD, "SpecialHiHold", SM_HIHOLD, MOVE_SPECIALHI, hihold_update, NULL, phys_ground, hihold_map),
    S(MS_HIHOLDAIR, "SpecialHiHoldAir", SM_HIHOLDAIR, MOVE_SPECIALHI, hihold_update, NULL, hiholdair_physics, hiholdair_map),
    S(MS_HI, "SpecialHi", SM_HI, MOVE_SPECIALHI, hi_update, NULL, hi_physics, hi_map),
    S(MS_AIRHI, "SpecialAirHi", SM_HI, MOVE_SPECIALHI, hi_update, NULL, airhi_physics, airhi_map),
    S(MS_HILANDING, "SpecialHiLanding", SM_HILANDING, MOVE_SPECIALHI, hilanding_update, NULL, hilanding_physics, hilanding_map),
    S(MS_HIFALL, "SpecialHiFall", SM_HIFALL, MOVE_SPECIALHI, hifall_update, NULL, phys_air, hifall_map),
    S(MS_HIBOUND, "SpecialHiBound", SM_HIBOUND, MOVE_SPECIALHI, hibound_update, NULL, hibound_physics, hibound_map),
    S(MS_LWSTART, "SpecialLwStart", SM_LWSTART, MOVE_SPECIALLW, lwstart_anim, lwstart_interrupt, phys_ground, lwstart_map),
    S(MS_LWLOOP, "SpecialLwLoop", SM_LWLOOP, MOVE_SPECIALLW, lwloop_anim, lwloop_interrupt, lwloop_physics, lwloop_map),
    S(MS_LWHIT, "SpecialLwHit", SM_LWHIT, MOVE_SPECIALLW, lwhit_anim, NULL, lwloop_physics, lwhit_map),
    S(MS_LWEND, "SpecialLwEnd", SM_LWEND, MOVE_SPECIALLW, lwend_anim, NULL, phys_ground, lwend_map),
    S(MS_LWTURN, "SpecialLwTurn", SM_LWLOOP, MOVE_SPECIALLW, lwturn_anim, NULL, lwloop_physics, lwturn_map),
    S(MS_AIRLWSTART, "SpecialAirLwStart", SM_AIRLWSTART, MOVE_SPECIALLW, lwstart_anim, NULL, lw_air_physics, airlwstart_map),
    S(MS_AIRLWLOOP, "SpecialAirLwLoop", SM_AIRLWLOOP, MOVE_SPECIALLW, lwloop_anim, airlwloop_interrupt, airlwloop_physics, airlwloop_map),
    S(MS_AIRLWHIT, "SpecialAirLwHit", SM_AIRLWHIT, MOVE_SPECIALLW, lwhit_anim, NULL, airlwloop_physics, airlwhit_map),
    S(MS_AIRLWEND, "SpecialAirLwEnd", SM_AIRLWEND, MOVE_SPECIALLW, lwend_anim, NULL, lw_air_physics, airlwend_map),
    S(MS_AIRLWTURN, "SpecialAirLwTurn", SM_AIRLWLOOP, MOVE_SPECIALLW, lwturn_anim, NULL, airlwloop_physics, airlwturn_map),
};
#undef S

static const MeleeItemDef *const kFoxItems[] = { &kFoxLaser, &kFoxBlaster, &kFoxIllusion };
// Falco registers x48_items[0], [1] and [3] (ftFa_Init_OnLoad); [2] is empty
static const MeleeItemDef *const kFalcoItems[] = { &kFalcoLaser, &kFalcoBlaster, NULL, &kFalcoPhantasm };

#define ROW(list)                                                                                                  \
    {                                                                                                              \
        .special_n = n_enter, .special_air_n = air_n_enter, .special_s = s_enter,                       \
        .special_air_s = air_s_enter, .special_hi = hi_enter, .special_air_hi = air_hi_enter, .special_lw = lw_enter, \
        .special_air_lw = air_lw_enter, .states = kFoxStates, .nstates = SM_ARRAY_COUNT(kFoxStates),               \
        .items = list, .nitems = SM_ARRAY_COUNT(list), .callback = fox_callback, .on_motion = fox_on_motion, \
    }
const MeleeSpecials kMeleeSpecialsFox = ROW(kFoxItems);
const MeleeSpecials kMeleeSpecialsFalco = ROW(kFalcoItems);

// =====================================================================================================
// Kirby's Fox and Falco copies (ref: ftKirby/ftkirbyspecialfox.c): the neutral special above under his motion ids and
// animations (ftKb_SM_FxSpecialNStart .. / FcSpecialNStart ..), his item kinds, the hat's attributes
// =====================================================================================================
#define KB_FX_ST(id, sm, name, move, upd, intr, phys, map) { { name, id, -1, upd, intr, phys, map }, sm, move }
const MeleeStateDef kMeleeKbFoxStates[12] = {
    KB_FX_ST(423, 358, "FxSpecialNStart", 23, nstart_update, n_loop_input, phys_ground, coll_run_off),
    KB_FX_ST(424, 359, "FxSpecialNLoop", 23, nloop_update, n_loop_input, phys_ground, coll_run_off),
    KB_FX_ST(425, 360, "FxSpecialNEnd", 23, nend_update, NULL, phys_ground, coll_run_off),
    KB_FX_ST(426, 361, "FxSpecialAirNStart", 23, airnstart_update, n_loop_input, phys_air, coll_air_catch),
    KB_FX_ST(427, 362, "FxSpecialAirNLoop", 23, airnloop_update, n_loop_input, phys_air, coll_air_catch),
    KB_FX_ST(428, 363, "FxSpecialAirNEnd", 23, airnend_update, NULL, phys_air, coll_air_catch),
    KB_FX_ST(520, 455, "FcSpecialNStart", 42, nstart_update, n_loop_input, phys_ground, coll_run_off),
    KB_FX_ST(521, 456, "FcSpecialNLoop", 42, nloop_update, n_loop_input, phys_ground, coll_run_off),
    KB_FX_ST(522, 457, "FcSpecialNEnd", 42, nend_update, NULL, phys_ground, coll_run_off),
    KB_FX_ST(523, 458, "FcSpecialAirNStart", 42, airnstart_update, n_loop_input, phys_air, coll_air_catch),
    KB_FX_ST(524, 459, "FcSpecialAirNLoop", 42, airnloop_update, n_loop_input, phys_air, coll_air_catch),
    KB_FX_ST(525, 460, "FcSpecialAirNEnd", 42, airnend_update, NULL, phys_air, coll_air_catch),
};
#undef KB_FX_ST
const MeleeItemDef kMeleeKbFoxLaser = LASER(IT_KIRBY_FOXLASER, "kirby_fox_laser");
const MeleeItemDef kMeleeKbFalcoLaser = LASER(IT_KIRBY_FALCOLASER, "kirby_falco_laser");
const MeleeItemDef kMeleeKbFoxBlaster = { .kind = IT_KIRBY_FOXBLASTER, .name = "kirby_fox_blaster", .cosmetic = true };
const MeleeItemDef kMeleeKbFalcoBlaster = { .kind = IT_KIRBY_FALCOBLASTER, .name = "kirby_falco_blaster", .cosmetic = true };
// Presentation: the blaster gun (itfoxblaster.c, an item the sim does not make) in Fox's, Falco's or a Kirby copy's hand: its
// owner's kind (FighterKind; Kirby's: the hat) while it exists and shows (it_802ADDD0: visibility 1), else -1. It is made at the
// neutral special's start (ftFox_SpecialN_SpawnBlaster) and by the throws' script (KV_GUN_OUT), and goes with those states.
s32 melee_fox_gun_view(const World *w, const Entity *e, s32 *joint)
{
    if (e->kind != SM_KIND_FIGHTER) return -1;
    s32 kind = fx_kind(w, e), id = e->sm.id;
    if (kind != MELEE_FT_FOX && kind != MELEE_FT_FALCO) return -1;
    const u8 *kv = melee_cext(e)->kind_vars;
    bool out;
    if (kirby_hat(w, e)) out = kind == MELEE_FT_FOX ? id >= 423 && id <= 428 : id >= 520 && id <= 525;
    else out = (id >= MS_NSTART && id <= MS_AIRNEND) || (id >= MS_THROWF && id <= MS_THROWLW && kv[KV_GUN_OUT]);
    // the hand: ftParts_GetBoneIndex(FtPart_RThumbNb) for Fox and Falco; Kirby's copy passes FtPart_R3rdNa as a joint index (44)
    *joint = kirby_hat(w, e) ? 44 : melee_part_joint(w, e, 49 /* FtPart_RThumbNb */);
    return out && kv[KV_GUN_VIS] == 1 ? kind : -1;
}
void melee_kb_fox_enter(World *w, Entity *e) { n_enter(w, e); }
void melee_kb_fox_enter_air(World *w, Entity *e) { air_n_enter(w, e); }
void melee_kb_fox_callback(World *w, Entity *e, u32 id, Entity *other) { fox_callback(w, e, id, other); }
