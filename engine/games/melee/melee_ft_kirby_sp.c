// melee_ft_kirby_sp.c — Kirby's side, up and down specials (ref: melee src/melee/ft/kinds/ftKirby):
//   - up B, Final Cutter (ftkirbyspecialhi.c; its shockwave itkirbycutterbeam.c): the crouch, the rise with its sword hits, the fall
//     and the landing that sends the Cutter beam along the floor;
//   - side B, Hammer (ftkirbyspecials.c) and down B, Stone (ftkirbyspeciallw.c): see their sections.
// Effects and sounds are mostly presentation and left out; the models they show (the stone's shape, the hammer in his hand, the Cutter's
// blade effect) are exposed for the renderer: melee_kb_stone_model, melee_kb_hammer_view, melee_gfx_joints.
#include <string.h>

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
#define LSY(e) (IN(e)->lstick[0][1])
#define FACING(e) ((f32)(e)->posture.facing)
#define SELF(e) ((e)->kin.ch[KIN_SELF])
#define SACC(e) ((e)->kin.ch[KIN_GAME1])
#define GRV(e) ((e)->kin.ch[KIN_SELF_GROUND].x)
#define GACC1(e) ((e)->kin.ch[KIN_GAME2].x)
#define PAD_B (1u << 9)
#define AF_TRANSN (1u << 31)   // Fighter.x594_b0: TransN is root motion
enum { MOVE_S = 19, MOVE_HI = 20, MOVE_LW = 21 };   // FtMoveId

// ftKb_MF_SpecialHi_Coll: KeepGfx | SkipMatAnim | SkipColAnim | SkipItemVis | Unk19
#define MF_HI_COLL (MF_KEEP_GFX | MF_SKIP_MAT_ANIM | (1u << 12) | (1u << 18) | (1u << 19))

// --- the pieces the moves share (ref: ft_081B.c, ft_084E.c, ftcommon.c) ---------------------------------

static bool ground_run_off(World *w, Entity *e) { return melee_env_ground(w, e, MELEE_GROUND_RUN_OFF, 5); }   // ft_80082708
static bool air_landed(World *w, Entity *e) { return melee_env_air(w, e, 0, true); }                           // ft_80081D0C
// ref: ft_CheckGroundAndLedge(gobj, facing): the air move that looks for the ledge the fighter faces
static bool air_landed_ledge(World *w, Entity *e)
{
    return melee_env_air(w, e, X(e)->ledge_cooldown ? 0 : MELEE_AIR_LEDGE, true);
}

// ref: ft_084E.c:ft_80084FA8 (root motion or traction, doubled above walk speed)
static void phys_root_or_friction(World *w, Entity *e)
{
    f32 friction = ATTR(w, e, ground_friction);
    if (sm_absf(GRV(e)) > ATTR(w, e, walk_max_vel)) friction *= CD(w, friction_when_above_walk_speed);
    if (X(e)->anim_flags & AF_TRANSN) GACC1(e) = X(e)->transn_off.z * FACING(e) - GRV(e);
    else melee_gr_deaccel(e, friction);
    melee_self_from_ground(w, e);
}

// ref: ft_084E.c:ft_80085134 (TransN as the air speed)
static void root_air(Entity *e)
{
    SELF(e).x = X(e)->transn_off.z * FACING(e);
    SELF(e).y = X(e)->transn_off.y;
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
// ref: ftcommon.c:ftCommon_CalcGroundAccel_AccelToLStickX (threshold 0)
static void ground_accel_to_lstick(Entity *e, f32 accel_max, f32 target_max)
{
    GACC1(e) = accel_to_vel(GRV(e), LSX(e) * accel_max, LSX(e) * target_max);
}
// ref: ftcommon.c:ftCommon_CalcSelfAccel_DriftSimple_NoFriction (threshold 0)
static void drift_simple_nofriction(Entity *e, f32 accel_max, f32 target_max)
{
    SACC(e).x = accel_to_vel(SELF(e).x, LSX(e) * accel_max, LSX(e) * target_max);
}

// ref: ftPartSetRotX / ftPartSetRotY on TopN
static void top_rot_x(Entity *e, f32 rot) { e->pose.bone[0].r[0] = rot; }

// =====================================================================================================
// Up B: Final Cutter (ref: ftkirbyspecialhi.c)
// =====================================================================================================

// mv.kb.specialhi (ref: ftKirby/types.h ftKb_SpecialHiVars): x0 the rise's frame counter (specialn_pe.facing_dir), x4 the
// turn taken, xC the beam sent
enum { MV_HI_COUNT = 0x0, MV_HI_TURNED = 0x4, MV_HI_X8 = 0x8, MV_HI_BEAM = 0xC };

static void hi_enter(World *w, Entity *e, s32 msid)
{
    (void)w;
    for (int i = 0; i < 4; i++) CMD_VAR(e, i) = 0;   // Fighter_ClearCmdVars
    MV_I(e, MV_HI_COUNT) = MV_I(e, MV_HI_TURNED) = MV_I(e, MV_HI_X8) = MV_I(e, MV_HI_BEAM) = 0;
    melee_change_motion(w, e, msid, MF_NONE, 0.0F, 1.0F, 0.0F);
    melee_anim_step(w, e);   // ftAnim_8006EBA4
    // ref: efalt.c:efAlt_Spawn case 0x494: the blade's three model effects (5000 .. 5002) on parts[R3rdNa] (twice) and parts[TransN]
    melee_gfx_joints(w, e, 0x494, MEK_ATTACH, KB_JOINT_R3RDNA, KB_JOINT_TRANSN, (Vec3){ 0.0F, 0.0F, 0.0F }, 0.0F, 0.0F, 0);
}
void melee_kb_hi_enter(World *w, Entity *e) { hi_enter(w, e, KB_MS_HI1); }
void melee_kb_hi_enter_air(World *w, Entity *e) { hi_enter(w, e, KB_MS_AIRHI1); }

// --- the Cutter beam (ref: itkirbycutterbeam.c) ----------------------------------------------------------

// Item vars (itKirbyCutterBeam_ItemVars): angle, speed, dir, init_pos
typedef struct BeamVars { f32 angle, speed; Vec3 dir, init_pos; } BeamVars;
_Static_assert(sizeof(BeamVars) <= sizeof(((MeleeItem *)0)->vars), "BeamVars");
static BeamVars *BV(Entity *it) { return (BeamVars *)melee_item(it)->vars; }

static f32 norm_angle(f32 a)
{
    while (a < 0.0F) a += (f32)(2.0 * MELEE_PI);
    while (a > (f32)(2.0 * MELEE_PI)) a -= (f32)(2.0 * MELEE_PI);
    return a;
}

// ref: itKirbycutterbeam_UnkMotion0_Anim: the life timer
static bool beam_anim(World *w, Entity *it)
{
    (void)w;
    return article_tick_life(it);   // it_80273130
}

// ref: itKirbycutterbeam_UnkMotion0_Phys: the speed along the angle, 5% steeper down on the ground, slowing each frame
static void beam_phys(World *w, Entity *it)
{
    const u8 *attr = melee_item_special(w, it);
    BeamVars *b = BV(it);
    MeleeItem *m = melee_item(it);
    b->init_pos = it->posture.pos;
    Vec3 *v = &SELF(it);
    v->x = m->facing * (b->speed * melee_cosf(b->angle));
    v->y = -b->speed * melee_sinf(b->angle);
    if (it->situation == SM_GROUND && v->y < 0.0F) v->y += 0.05F * v->y;
    v->z = 0.0F;
    b->speed -= be_f32(attr + 0xC);
    if (b->speed < 0.01F) b->speed = 0.01F;
}

// ref: itKirbycutterbeam_UnkMotion0_Coll: it follows the floor (its angle the floor's slope), leaves it at an edge, and a wall
// ahead ends it
static bool beam_coll(World *w, Entity *it)
{
    MeleeItem *m = melee_item(it);
    BeamVars *b = BV(it);
    u32 mask;
    if (it->situation == SM_GROUND) {
        if (melee_item_collide_ground_mask(w, it, &mask)) {
            b->angle = m->facing * melee_atan2f(it->coll.floor_normal.x, it->coll.floor_normal.y);
        } else {
            it->situation = SM_AIR;   // it_802762BC
            it->posture.pos.y += 0.001F;
            m->coll_cur.y += 0.001F;
        }
    } else {
        mask = melee_item_collide_air_ex(w, it, 0);   // it_8026DA08
        if (mask & SM_COLL_FLOOR) {
            it->situation = SM_GROUND;   // it_802762B0
            b->angle = m->facing * melee_atan2f(it->coll.floor_normal.x, it->coll.floor_normal.y);
        }
    }
    m->rot.x = b->angle;
    f32 vx = SELF(it).x;
    if (vx == 0.0F) return (mask & (SM_COLL_LWALL | SM_COLL_RWALL)) != 0;
    if (vx > 0.0F) return (mask & SM_COLL_LWALL) != 0;
    return (mask & SM_COLL_RWALL) != 0;
}

static bool beam_end(World *w, Entity *it) { (void)w, (void)it; return true; }
static bool beam_continue(World *w, Entity *it) { (void)w, (void)it; return false; }

// ref: it_2725_Logic7_Reflected: back the way it came
static bool beam_reflected(World *w, Entity *it)
{
    (void)w;
    MeleeItem *m = melee_item(it);
    BeamVars *b = BV(it);
    m->facing = -m->facing;
    it->posture.facing = m->facing < 0.0F ? -1 : 1;
    SELF(it).x = -SELF(it).x;
    SELF(it).y = -SELF(it).y;
    if (it->situation == SM_GROUND) b->angle = m->facing * melee_atan2f(it->coll.floor_normal.x, it->coll.floor_normal.y);
    else b->angle = (m->facing == 1.0F ? 0.0F : (f32)MELEE_PI) + melee_atan2f(SELF(it).y, SELF(it).x);
    b->angle = norm_angle(b->angle);
    m->rot.x = b->angle;
    m->rot.y = (f32)(MELEE_PI_2 * (f64)m->facing);
    return false;
}

// ref: it_2725_Logic7_ShieldBounced: mirrored off the shield
static bool beam_shield_bounced(World *w, Entity *it)
{
    (void)w;
    MeleeItem *m = melee_item(it);
    BeamVars *b = BV(it);
    Vec3 *v = &SELF(it);
    Vec3 n = m->shield_normal;
    f32 d = 2.0F * (v->x * n.x + v->y * n.y + v->z * n.z);   // lbVector_Mirror
    v->x -= d * n.x, v->y -= d * n.y, v->z -= d * n.z;
    b->angle = norm_angle(melee_atan2f(v->y, v->x));
    m->facing = v->x >= 0.0F ? 1.0F : -1.0F;
    it->posture.facing = m->facing < 0.0F ? -1 : 1;
    if (it->situation == SM_GROUND) b->angle = m->facing * melee_atan2f(it->coll.floor_normal.x, it->coll.floor_normal.y);
    else b->angle = (m->facing == 1.0F ? 0.0F : (f32)MELEE_PI) + melee_atan2f(v->y, v->x);
    b->angle = norm_angle(b->angle);
    m->rot.x = b->angle;
    m->rot.y = (f32)(MELEE_PI_2 * (f64)m->facing);
    return false;
}

static const MeleeItemState kBeamStates[] = { { beam_anim, beam_phys, beam_coll } };
const MeleeItemDef kMeleeKbBeam = {
    .kind = IT_KIRBY_CBEAM, .name = "kirby_cutter_beam", .states = kBeamStates, .nstates = 1, .dmg_dealt = beam_continue,
    .reflected = beam_reflected, .clanked = beam_end, .absorbed = beam_end, .shield_bounced = beam_shield_bounced,
    .hit_shield = beam_end,
    .art_flags = SM_ARTF_PROJECTILE | SM_ARTF_REFLECTABLE | SM_ARTF_ABSORBABLE | SM_ARTF_SHIELDABLE | SM_ARTF_SHIELD_BOUNCE,
};

// ref: it_8029BAB8 / it_8029BB90: the beam out of the landing, on the floor, at the slope TopN lies at
static void beam_spawn(World *w, Entity *k, Vec3 pos, f32 facing)
{
    pos.z = 0.0F;
    MeleeItemSpawn s = { IT_KIRBY_CBEAM, k, pos, facing, -1, false };
    Entity *it = melee_item_spawn(w, &s);
    if (!it) return;
    const u8 *attr = melee_item_special(w, it);
    BeamVars *b = BV(it);
    memset(b, 0, sizeof *b);
    MeleeItem *m = melee_item(it);
    b->angle = k->pose.bone[0].r[0];   // ftKb_AttackDashAir_800F21C0: TopN's x rotation
    b->speed = be_f32(attr + 0x0);
    SELF(it).x = m->facing * (b->speed * melee_cosf(b->angle));
    SELF(it).y = -b->speed * melee_sinf(b->angle);
    SELF(it).z = 0.0F;
    melee_item_set_lifetime(w, it, be_f32(attr + 0x8));
    melee_item_set_state(w, it, 0);
    it->situation = SM_GROUND;   // it_802762B0
    // it rides the floor Kirby landed on (the game's item collision starts from that floor)
    it->coll.floor_line = k->coll.floor_line;
    it->coll.floor_normal = k->coll.floor_normal;
    it->coll.floor_flags = k->coll.floor_flags;
    it->coll.floor_material = k->coll.floor_material;
    b->dir = v3(m->facing * melee_sinf(b->angle), melee_cosf(b->angle), 0.0F);
    b->init_pos = it->posture.pos;
    // it_802750F8: the item's physics and collision at once, at the spawn
    u8 phase = melee_world(w)->phase;
    melee_item_move(w, it);
    if (it->kind == SM_KIND_ARTICLE) melee_item_collide(w, it);
    melee_world(w)->phase = phase;
}

// ref: fn_800F21E8 (accessory4_cb): the landing's script (cmd_vars[2]) sends the beam, once
static void hi_beam(World *w, Entity *e)
{
    if (MV_I(e, MV_HI_BEAM) != 0 || CMD_VAR(e, 2) == 0) return;
    CMD_VAR(e, 2) = 0;
    MV_I(e, MV_HI_BEAM) = 1;
    Vec3 pos = e->posture.pos;   // lb_8000B1CC(parts[0].joint): TopN
    pos.x += FACING(e) == 1.0F ? KBA(w, e, specialhi_projectile_spawn_x) : -KBA(w, e, specialhi_projectile_spawn_x);
    pos.y += KBA(w, e, specialhi_projectile_spawn_y);
    pos.y -= 1.0F;
    beam_spawn(w, e, pos, FACING(e));
}

// --- the states ------------------------------------------------------------------------------------------

static void hi_to_air_state(World *w, Entity *e, s32 msid)   // the crouch's and the rise's ends: off the floor into the next
{
    melee_to_air(e);   // ftCommon_8007D5D4
    melee_change_motion(w, e, msid, MF_KEEP_GFX | MF_SKIP_HIT, 0.0F, 1.0F, 0.0F);
}

static void hi1_anim(World *w, Entity *e)
{
    if (melee_anim_remaining(e)) return;
    hi_to_air_state(w, e, KB_MS_AIRHI2);
    MV_I(e, MV_HI_COUNT) = 0;
}
static void hi2_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) hi_to_air_state(w, e, KB_MS_AIRHI3);
}
static void airhi1_anim(World *w, Entity *e)
{
    if (melee_anim_remaining(e)) return;
    melee_change_motion(w, e, KB_MS_AIRHI2, MF_KEEP_GFX | MF_SKIP_HIT, 0.0F, 1.0F, 0.0F);
    MV_I(e, MV_HI_COUNT) = 0;
}
static void airhi2_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) melee_change_motion(w, e, KB_MS_AIRHI3, MF_KEEP_GFX | MF_SKIP_HIT, 0.0F, 1.0F, 0.0F);
}
static void hi_end_anim(World *w, Entity *e)   // Hi4 / AirHiEnd: the landing
{
    if (melee_anim_remaining(e)) return;
    top_rot_x(e, 0.0F);
    if (e->situation == SM_GROUND) melee_wait_enter(w, e, 0.0F);
    else melee_fall_enter(w, e);
}
static void nop_anim(World *w, Entity *e) { (void)w, (void)e; }

// ref: ftKb_SpecialHi1_IASA / ftKb_SpecialAirHi1_IASA: the stick against his facing early on turns him round
static void hi1_iasa(World *w, Entity *e)
{
    if (CMD_VAR(e, 3) != 0 || MV_I(e, MV_HI_TURNED) != 0) return;
    f32 lx = LSX(e);
    if (sm_absf(lx) > KBA(w, e, specialhi_reverse_upb_stick_range) &&
        ((FACING(e) == 1.0F && lx < 0.0F) || (FACING(e) == -1.0F && lx > 0.0F))) {
        CMD_VAR(e, 3) = 1;
        MV_I(e, MV_HI_TURNED) = 1;
        melee_update_facing(e);   // ftCommon_UpdateFacing
        e->pose.bone[0].r[1] = (f32)(MELEE_PI_2 * (f64)FACING(e));
    }
}

// ref: ftKb_SpecialHi1_Phys .. (ground states): TransN or traction, then the stick's drift on the ground
static void hi_drift_ground(World *w, Entity *e)
{
    ground_accel_to_lstick(e, 0.0F + ATTR(w, e, air_drift_stick_mul) * KBA(w, e, specialhi_horizontal_momentum) - 0.0F,
                           ATTR(w, e, air_drift_max));
    melee_self_from_ground(w, e);
}
static void hi1_phys(World *w, Entity *e)
{
    phys_root_or_friction(w, e);
    hi_drift_ground(w, e);
}
static void hi2_phys(World *w, Entity *e)
{
    root_air(e);
    hi_drift_ground(w, e);
}
static void hi3_phys(World *w, Entity *e) { hi_drift_ground(w, e); }
static void hi4_phys(World *w, Entity *e) { phys_root_or_friction(w, e); }
static void airhi12_phys(World *w, Entity *e)
{
    root_air(e);
    if (SELF(e).y > 0.0F) SELF(e).y *= KBA(w, e, specialhi_vertical_momentum);
    drift_simple_nofriction(e, ATTR(w, e, air_drift_stick_mul) * KBA(w, e, specialhi_horizontal_momentum), ATTR(w, e, air_drift_max));
}
static void airhi3_phys(World *w, Entity *e)
{
    drift_simple_nofriction(e, ATTR(w, e, air_drift_stick_mul) * KBA(w, e, specialhi_horizontal_momentum), ATTR(w, e, air_drift_max));
}
static void airhiend_phys(World *w, Entity *e) { root_air(e); }

// the landing: Hi4 (the shockwave), TopN lying on the floor's slope
static void hi_land_state(World *w, Entity *e, s32 msid, bool air_to_ground)
{
    if (air_to_ground) melee_land_from_air(w, e);   // ftCommon_8007D7FC
    else melee_to_air(e);                           // ftCommon_8007D5D4
    melee_change_motion(w, e, msid, MF_HI_COLL, 0.0F, 1.0F, 0.0F);
    H(e)->cb_accessory4 = MCB_KB_HI_BEAM;
    SELF(e) = v3(0.0F, 0.0F, 0.0F);
    GRV(e) = 0.0F;
    top_rot_x(e, FACING(e) * melee_atan2f(e->coll.floor_normal.x, e->coll.floor_normal.y));
}

// ref: ftKb_SpecialHi1_Coll / AirHi1_Coll: the crouch runs off the floor / is landed on
static void hi1_coll(World *w, Entity *e)
{
    if (ground_run_off(w, e)) return;
    melee_ground_to_air(w, e, KB_MS_AIRHI1, MF_HI_COLL);
    SELF(e).z = 0.0F;
    SELF(e).y = 0.0F;
    top_rot_x(e, 0.0F);
}
static void airhi1_coll(World *w, Entity *e)
{
    if (!air_landed(w, e)) return;
    melee_air_to_ground(w, e, KB_MS_HI1, MF_HI_COLL);
    SELF(e).z = 0.0F;
    SELF(e).y = 0.0F;
}

// ref: ftKb_SpecialHi2_Coll / AirHi2_Coll: past the rise's first 20 frames the move lands (and catches ledges); before, the floor
// only holds him up
static void hi23_coll_common(World *w, Entity *e, bool counted, bool air_form)
{
    if (counted && MV_I(e, MV_HI_COUNT) <= 0x14) {
        MV_I(e, MV_HI_COUNT)++;
        melee_to_air_all_jumps(w, e);   // ftCommon_8007D60C
        melee_env_air(w, e, MELEE_AIR_STAY_AIRBORNE, true);   // ft_80082578
        return;
    }
    if (air_landed_ledge(w, e)) {
        if (counted) MV_I(e, MV_HI_COUNT)++;
        hi_land_state(w, e, air_form ? KB_MS_HI4 : KB_MS_AIRHI4, air_form);
        return;
    }
    melee_cliff_catch(w, e);   // ftCliffCommon_80081298 / _80081370
}
static void hi2_coll(World *w, Entity *e) { hi23_coll_common(w, e, true, false); }
static void hi3_coll(World *w, Entity *e) { hi23_coll_common(w, e, false, false); }
static void airhi2_coll(World *w, Entity *e) { hi23_coll_common(w, e, true, true); }
static void airhi3_coll(World *w, Entity *e) { hi23_coll_common(w, e, false, true); }

// ref: ftKb_SpecialHi4_Coll: the landing runs off the floor (AirHi4); on it TopN follows the slope
static void hi4_coll(World *w, Entity *e)
{
    if (!ground_run_off(w, e)) {
        melee_ground_to_air(w, e, KB_MS_AIRHI4, MF_HI_COLL);
        H(e)->cb_accessory4 = MCB_KB_HI_BEAM;
        SELF(e).z = 0.0F;
        SELF(e).y = 0.0F;
        top_rot_x(e, 0.0F);
        return;
    }
    top_rot_x(e, FACING(e) * melee_atan2f(e->coll.floor_normal.x, e->coll.floor_normal.y));
}
// ref: ftKb_SpecialAirHiEnd_Coll
static void airhiend_coll(World *w, Entity *e)
{
    if (air_landed(w, e)) {
        melee_air_to_ground(w, e, KB_MS_HI4, MF_HI_COLL);
        H(e)->cb_accessory4 = MCB_KB_HI_BEAM;
        SELF(e).z = 0.0F;
        SELF(e).y = 0.0F;
        top_rot_x(e, FACING(e) * melee_atan2f(e->coll.floor_normal.x, e->coll.floor_normal.y));
        return;
    }
    top_rot_x(e, 0.0F);
}

// =====================================================================================================
// Side B: Hammer (ref: ftkirbyspecials.c, itkirbyhammer.c)
// =====================================================================================================

// The hammer item (It_Kind_Kirby_Hammer) is a held visual without hitboxes of its own (the swing's hitboxes are the subaction's):
// it only takes its serial here, and its coming and going follow the script's cmd_vars[0] (1 spawns, 2 removes). Its entity isn't
// simulated (divergence melee.kirby.hammer_item; the trace's items ignore its kind).
static void hammer_cmds(World *w, Entity *e)
{
    if (CMD_VAR(e, 0) == 1) {
        (void)melee_item_take_serial(w);   // it_802ADC54: Item_80268B18
        melee_kb_vars(e)->flags |= KBF_HAMMER;   // fp->u.kb.hat.x0, the item in his hand (drawn: melee_kb_hammer_view)
        CMD_VAR(e, 0) = 0;
    }
    if (CMD_VAR(e, 0) == 2) {   // it_802ADC34: the item goes
        melee_kb_vars(e)->flags &= ~KBF_HAMMER;
        CMD_VAR(e, 0) = 0;
    }
}

// The hammer in his hand while a Hammer state runs (ref: ftkirbyspecials.c fn_800F53AC: it_802ADC54 hung on parts[R3rdNa]): the
// article of ftData.x48_items[1] and its joint. False without it.
bool melee_kb_hammer_view(const Entity *e, s32 *article, s32 *joint)
{
    const KbVars *v = melee_kb_cvars(e);
    if ((e->sm.id != KB_MS_S && e->sm.id != KB_MS_AIRS) || !(v->flags & KBF_HAMMER)) return false;
    *article = 1;
    *joint = KB_JOINT_R3RDNA;
    return true;
}

static void s_enter(World *w, Entity *e, s32 msid, bool air)
{
    CMD_VAR(e, 0) = 0;
    KbVars *v = melee_kb_vars(e);
    v->flags &= ~KBF_HAMMER;
    if (air && !(v->flags & KBF_SIDEB_USED)) {
        SELF(e).y = KBA(w, e, specials_aerial_vertical_momentum);
        v->flags |= KBF_SIDEB_USED;
    }
    melee_change_motion(w, e, msid, MF_NONE, 0.0F, 1.0F, 0.0F);
    melee_anim_step(w, e);   // ftAnim_8006EBA4
    H(e)->cb_accessory4 = MCB_KB_HAMMER;
}
void melee_kb_s_enter(World *w, Entity *e) { s_enter(w, e, KB_MS_S, false); }
void melee_kb_s_enter_air(World *w, Entity *e) { s_enter(w, e, KB_MS_AIRS, true); }

static void s_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) melee_wait_enter(w, e, 0.0F);   // ft_8008A2BC
}
static void airs_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) melee_fall_enter(w, e);
}
static void s_phys(World *w, Entity *e)   // ft_80084F3C
{
    f32 friction = ATTR(w, e, ground_friction);
    if (sm_absf(GRV(e)) > ATTR(w, e, walk_max_vel)) friction *= CD(w, friction_when_above_walk_speed);
    melee_gr_deaccel(e, friction);
    melee_self_from_ground(w, e);
}
static void airs_phys(World *w, Entity *e)   // ft_80084EEC
{
    melee_fall_step(e, ATTR(w, e, gravity), ATTR(w, e, terminal_velocity));
    melee_self_deaccel(e, ATTR(w, e, aerial_friction));
}
static void s_coll(World *w, Entity *e)
{
    if (ground_run_off(w, e)) return;
    melee_fall_enter(w, e);   // the item goes, then the fall
}
static void airs_coll(World *w, Entity *e)
{
    if (!air_landed(w, e)) return;
    melee_kb_vars(e)->flags &= ~KBF_SIDEB_USED;
    melee_landingfallspecial_enter(w, e, false, KBA(w, e, specials_landing_lag));
}

// =====================================================================================================
// Down B: Stone (ref: ftkirbyspeciallw.c)
// =====================================================================================================

// mv.kb.speciallw (ftKb_SpecialLWVars at fp+2340), kept in the same state variables the game keeps in Fighter.mv: the history of
// the floor's normals the game keeps in x24[] is rebuilt from the angles' history (a normal at the angle of facing * atan2(x, y)),
// and its x54[] (only x54[0] is read) is the normalized sum of the four.
typedef struct StoneVars {
    s16 t;                 // x0: frames of stone left (speciallw_max_time_in_stone at the start)
    s8 phase, armed, variant, frame;   // x8 (1 growing, 2 shrinking), xC, x10, x14: the stone's shape and its stepping
    f32 hist[4];           // x88[0..3]: the slope angle of the last four frames
    f32 avg, mult, ang;    // x88[4], x88[8], x84
    Vec2 navg;             // x54[0]
    Vec2 n18;              // x18
} StoneVars;
_Static_assert(sizeof(StoneVars) <= 64, "StoneVars");
static StoneVars *SV(Entity *e) { return (StoneVars *)e->sm.vars; }

// ref: ftKb_SpecialHi_800F36DC: the slope history cleared
static void stone_vec_reset(Entity *e)
{
    StoneVars *s = SV(e);
    for (int i = 0; i < 4; i++) s->hist[i] = 0.0F;
    s->avg = 0.0F;
    s->ang = 0.0F;
    s->navg = (Vec2){ 0.0F, 1.0F };
    s->n18 = (Vec2){ 0.0F, 1.0F };
}

// Fighter_ChangeMotionState keeping x221C_b4 (the stone's armor) across it, as every one of these calls does
static void lw_change(World *w, Entity *e, s32 msid, u32 flags, f32 start, f32 rate)
{
    u8 armor = H(e)->hp_armor;
    melee_change_motion(w, e, msid, flags, start, rate, 0.0F);
    H(e)->hp_armor = armor;
    H(e)->cb_take_dmg = MCB_KB_STONE_DMG;   // ftKb_SpecialN_set_cbs2 / Fighter_SetDamageCallbacks
}

static void lw_enter(World *w, Entity *e, s32 msid)
{
    StoneVars *s = SV(e);
    for (int i = 0; i < 4; i++) CMD_VAR(e, i) = 0;   // Fighter_ClearCmdVars
    s->t = (s16)KBA(w, e, speciallw_max_time_in_stone);
    s->phase = s->armed = 0;
    s->variant = s->frame = -1;
    stone_vec_reset(e);
    s->mult = 1.0F;
    H(e)->hp_armor_hp = 0.0F;   // dmg.x1834
    H(e)->hp_armor = 0;
    lw_change(w, e, msid, 0, 0.0F, 1.0F);
    melee_anim_step(w, e);   // ftAnim_8006EBA4
    // efSync_Spawn(0x49B): the stone's puff
}
void melee_kb_lw_enter(World *w, Entity *e) { lw_enter(w, e, KB_MS_LW1); }
void melee_kb_lw_enter_air(World *w, Entity *e) { lw_enter(w, e, KB_MS_AIRLWSTART); }

// ref: ftKb_SpecialHi_800F346C: the script's stone commands (cmd_vars[0]: 1 turns to stone, 2 back)
static void stone_cmds(World *w, Entity *e)
{
    StoneVars *s = SV(e);
    switch (CMD_VAR(e, 0)) {
    case 1:
        if (!s->phase && !s->armed) {
            s->phase = 1;
            H(e)->hp_armor_hp = (f32)KBA(w, e, speciallw_hp);
            KbVars *v = melee_kb_vars(e);
            s32 r = (s32)rng_gameplay(w, entity_index(w, e), "kb_stone", 4);
            v->hat_x4 = (v->hat_x4 + r) % 5 + 1;
            s->variant = (s8)v->hat_x4;
            s->frame = 0;
            s->armed = 1;
        }
        break;
    case 2:
        if (!s->phase && s->armed == 1) {
            s->phase = 2;
            s->frame = 0x16;
        }
        break;
    default: break;
    }
    CMD_VAR(e, 0) = 0;
}
// ref: ftKb_SpecialHi_800F331C: the shape's stepping (the models themselves are presentation)
static void stone_step(Entity *e)
{
    StoneVars *s = SV(e);
    if (s->phase == 1) s->frame++;
    else if (s->phase == 2) s->frame--;
    if (!(s->frame >= 0 && s->frame < 0x16)) s->phase = 0;
}

// ref: ftkirbyspeciallw.c:ftKb_SpecialHi_800F331C: model 0's variant and model 1 by the shape's step (ftKb_Init_803CB490 says which of
// the 22 steps show the stone; ftKb_Init_803CB4EC.ints[shape] the variant of his model: 2 .. 6 are the five stone bodies, 0 his own,
// model 1 his feet and hands, hidden in the stone). The step leaves the models as the last step set them once it ends.
bool melee_kb_stone_model(const Entity *e, s8 *model)
{
    static const bool kStone[22] = { 0, 1, 0, 0, 0, 0, 1, 1, 0, 0, 0, 1, 1, 1, 0, 0, 1, 1, 1, 1, 0, 1 };
    static const s8 kVariant[6] = { 0, 2, 3, 4, 5, 6 };
    if (e->sm.id < KB_MS_LW1 || e->sm.id > KB_MS_AIRLWEND) return false;
    const StoneVars *s = (const StoneVars *)e->sm.vars;
    if (s->variant < 1 || s->variant > 5) return false;
    bool stone = s->frame >= 22 || (s->frame >= 0 && kStone[s->frame]);
    if (!stone) return false;
    model[0] = kVariant[s->variant];
    model[1] = -1;
    return true;
}

static void lw_anim_common(World *w, Entity *e, u8 armor)
{
    H(e)->hp_armor = armor;
    stone_cmds(w, e);
    stone_step(e);
}

static void lw1_anim_to(World *w, Entity *e, s32 next)   // SpecialLw1 / SpecialAirLwStart: x221C_b4 = 0, then the hold
{
    lw_anim_common(w, e, 0);
    if (melee_anim_remaining(e)) return;
    lw_change(w, e, next, 0x04440012u, 0.0F, 0.0F);
    melee_set_anim_rate(e, 0.0F);
}
static void lw1_anim(World *w, Entity *e) { lw1_anim_to(w, e, KB_MS_LW); }
static void airlwstart_anim(World *w, Entity *e) { lw1_anim_to(w, e, KB_MS_AIRLW); }
static void lw_anim(World *w, Entity *e) { lw_anim_common(w, e, 1); }

static void lwend_anim(World *w, Entity *e)   // SpecialLwEnd / SpecialAirLwEnd
{
    lw_anim_common(w, e, 0);
    if (melee_anim_remaining(e)) return;
    H(e)->hp_armor_hp = 0.0F;
    H(e)->hp_armor = 0;
    // speciallw_freefall_toggle is 0 in the file: the stone ends in a plain fall (the FallSpecial branch isn't simulated)
    melee_fall_enter(w, e);
}

// ref: fbKb_SpecialLw_IASA_Inline: out of the stone when the time is up, or after the least time on a B press
static bool lw_iasa_done(World *w, Entity *e)
{
    StoneVars *s = SV(e);
    if (s->t <= 0) return true;
    if (s->t <= (s32)(KBA(w, e, speciallw_max_time_in_stone) - KBA(w, e, speciallw_min_time_in_stone)) &&
        (IN(e)->pressed & PAD_B))
        return true;
    if (s->t > 0) s->t--;
    return false;
}
static void lw_iasa(World *w, Entity *e)
{
    if (!lw_iasa_done(w, e)) return;
    melee_to_air(e);   // ftCommon_8007D5D4
    lw_change(w, e, KB_MS_LWEND, 0x04440012u, 0.0F, 1.0F);
    // efSync_Spawn(0x49C)
}
static void airlw_iasa(World *w, Entity *e)
{
    if (!lw_iasa_done(w, e)) return;
    lw_change(w, e, KB_MS_AIRLWEND, 0x04440012u, 0.0F, 1.0F);
}

// ref: ftKb_SpecialHi_800F3570: the floor's slope under the stone (a connected floor of the opposite slope ends the slide)
static void stone_slope(World *w, Entity *e)
{
    StoneVars *s = SV(e);
    Vec2 n = e->coll.floor_normal;
    s->n18 = n;
    s->ang = FACING(e) * melee_atan2f(n.x, n.y);
    if (n.x == 0.0F) return;
    f32 slide = KBA(w, e, speciallw_slide_max_speed);
    Vec3 p = e->posture.pos;
    f32 sign = n.x > 0.0F ? 1.0F : -1.0F;
    Vec2 a = { p.x, p.y + slide }, b = { (n.y * slide) * sign + p.x, p.y - slide };
    Vec2 hit_n = { 0.0F, 1.0F };
    Vec2 at;
    s32 line;
    if (env_line_sweep(w, SM_LINE_FLOOR, a, b, &at, &line)) {   // mpCheckAllRemap: the floors only here (divergence)
        f32 d;
        Vec2 hn;
        if (env_line_project(w, line, at, &d, &hn)) hit_n = hn;
    }
    bool stop = n.x > 0.0F ? hit_n.x < 0.0F : hit_n.x > 0.0F;
    if (stop) {
        s->n18 = (Vec2){ 0.0F, 1.0F };
        s->ang = 0.0F;
        GACC1(e) = 0.0F;
        GRV(e) = 0.0F;
    }
}

static Vec2 angle_normal(f32 ang, f32 facing)
{
    f32 a = ang * facing;   // the angle was facing * atan2(nx, ny)
    return (Vec2){ melee_sinf(a), melee_cosf(a) };
}

// ref: ftKb_SpecialHi_800F37EC: the slope history, its average and how much the slide holds
static void stone_hist(World *w, Entity *e)
{
    StoneVars *s = SV(e);
    f32 minang = KBA(w, e, speciallw_min_slant_angle_slide);
    Vec2 nh[4];
    nh[0] = s->n18;
    for (int i = 1; i < 4; i++) nh[i] = angle_normal(s->hist[i - 1], FACING(e));   // x24[i] = x24[i - 1] before x24[0] = x18
    for (int i = 3; i > 0; i--) s->hist[i] = s->hist[i - 1];
    s->hist[0] = s->ang;
    Vec2 sum = { 0.0F, 0.0F };
    f32 asum = 0.0F;
    for (int i = 0; i < 4; i++) {
        sum.x += nh[i].x, sum.y += nh[i].y;
        asum += s->hist[i];
    }
    f32 len = melee_sqrtf(sum.x * sum.x + sum.y * sum.y);   // lbVector_Normalize
    if (len > 0.0F) s->navg = (Vec2){ sum.x / len, sum.y / len };
    s->avg = asum * 0.25F;
    s->mult = 1.0F;
    for (int i = 3; i > 0; i--) {
        if (sm_absf(s->hist[i]) > minang) {
            for (int j = i; j >= 0; j--) {
                f32 a = s->hist[j];
                f32 aa = a < 0.0F ? -a : a;
                if (aa <= minang) {
                    s->mult = 0.9F;
                    j = -1;
                    i = -1;
                } else if (s->hist[i] > 0.0F) {
                    if (a < 0.0F) {
                        s->mult -= 0.25F;
                        if (s->mult < 0.0F) s->mult = 0.0F;
                    }
                } else if (a > 0.0F) {
                    s->mult -= 0.25F;
                    if (s->mult < 0.0F) s->mult = 0.0F;
                }
            }
        }
    }
}

// ref: ftKb_SpecialHi_800F3B28: the stone's slide (the floor's slope against the history's, friction on the level)
static void stone_slide(World *w, Entity *e)
{
    StoneVars *s = SV(e);
    f32 v = s->avg;
    top_rot_x(e, v);
    f32 minang = KBA(w, e, speciallw_min_slant_angle_slide), maxang = KBA(w, e, speciallw_max_slant_angle_slide);
    f32 smax = KBA(w, e, speciallw_slide_max_speed);
    if (sm_absf(v) < minang) v = 0.0F;
    if (v > maxang) v = maxang;
    if (v < -maxang) v = -maxang;
    f32 fm = melee_env_friction_mul(w, e);
    f32 var4, var5;
    if (sm_absf(v) < 0.017453292F) {
        var5 = 0.0F;
        f32 gr = GRV(e);
        f32 fr = fm * (s->navg.y * ATTR(w, e, ground_friction));
        if (sm_absf(fr) > sm_absf(gr)) var4 = -gr;
        else var4 = gr > 0.0F ? -fr : fr;
    } else {
        var4 = 0.0F;
        var5 = (1.0F + (1.0F - fm)) * (s->navg.x * KBA(w, e, speciallw_slide_acceleration));
    }
    GACC1(e) = s->mult * (var5 + var4);
    GRV(e) *= s->mult;
    if (GRV(e) < -smax) GRV(e) = -smax;
    else if (GRV(e) > smax) GRV(e) = smax;
    if (GRV(e) + GACC1(e) < -smax) GACC1(e) = -smax - GRV(e);
    else if (GRV(e) + GACC1(e) > smax) GACC1(e) = smax - GRV(e);
    SACC(e) = v3(s->navg.y * GACC1(e), -s->navg.x * GACC1(e), 0.0F);
    SELF(e) = v3(s->navg.y * GRV(e), -s->navg.x * GRV(e), 0.0F);
}

static void lw1_phys(World *w, Entity *e) { phys_root_or_friction(w, e); }
static void lw_phys(World *w, Entity *e)
{
    phys_root_or_friction(w, e);
    SELF(e).y = 0.0F;
    stone_slide(w, e);
}
static void lwend_phys(World *w, Entity *e) { root_air(e); }
static void airlw_phys(World *w, Entity *e)
{
    root_air(e);
    SELF(e).y = -KBA(w, e, speciallw_gravity);
}

// Fighter_SetDamageCallbacks + ftPartSetRotX(0, 0): the stone leaves the floor
static void lw_to_air(World *w, Entity *e, s32 msid, u32 flags, f32 start, f32 rate)
{
    stone_vec_reset(e);
    SELF(e).x = 0.0F;
    melee_to_air(e);   // ftCommon_8007D5D4
    lw_change(w, e, msid, flags, start, rate);
    if (rate == 0.0F) melee_set_anim_rate(e, 0.0F);
    top_rot_x(e, 0.0F);
}

// ref: ftKb_SpecialLw1_Coll / ftKb_SpecialLw_Coll: off the floor's edge the stone falls; on it the slope is followed
static void lw1_coll(World *w, Entity *e)
{
    if (!ground_run_off(w, e)) {
        lw_to_air(w, e, KB_MS_AIRLWSTART, 0x0C4C5092u, X(e)->anim_frame, 1.0F);
        return;
    }
    stone_slope(w, e);
    stone_hist(w, e);
}
static void lw_coll(World *w, Entity *e)
{
    if (!ground_run_off(w, e)) {
        lw_to_air(w, e, KB_MS_AIRLW, 0x0C4C1092u, 0.0F, 0.0F);
        return;
    }
    stone_slope(w, e);
    stone_hist(w, e);
}
static void lwend_coll(World *w, Entity *e)
{
    (void)air_landed(w, e);   // the air move; the state stays (the fall that follows lands)
    stone_vec_reset(e);
    top_rot_x(e, 0.0F);
}

// ref: ftKb_SpecialLw_SetStoneVecs: landing as stone: the slope history all the floor's, a slide down a slanted floor
static void stone_land_vecs(World *w, Entity *e)
{
    StoneVars *s = SV(e);
    for (int i = 0; i < 4; i++) s->hist[i] = s->ang;
    s->avg = s->ang;
    s->navg = s->n18;
    f32 a = s->ang < 0.0F ? -s->ang : s->ang;
    if (a >= KBA(w, e, speciallw_min_slant_angle_slide)) GRV(e) = s->n18.x * KBA(w, e, speciallw_slide_max_speed);   // mv.co.common.x18
}

// ref: ftKb_SpecialAirLwStart_Coll / ftKb_SpecialAirLw_Coll: the landing of the falling stone
static void airlw_coll_common(World *w, Entity *e, s32 msid, f32 start, f32 rate)
{
    if (!air_landed(w, e)) {
        stone_vec_reset(e);
        top_rot_x(e, 0.0F);
        return;
    }
    stone_slope(w, e);
    stone_hist(w, e);
    SELF(e).y = 0.0F;
    melee_land_from_air(w, e);   // ftCommon_8007D7FC
    lw_change(w, e, msid, 0x0C4C5092u, start, rate);
    if (rate == 0.0F) melee_set_anim_rate(e, 0.0F);
    melee_sfx_play(w, e, 0x222E7, 0x7F, 0x40);
    // Camera_RequestQuake, ftCommon_8007EBAC: the camera's quake and the rumble
    stone_land_vecs(w, e);
}
static void airlwstart_coll(World *w, Entity *e) { airlw_coll_common(w, e, KB_MS_LW1, X(e)->anim_frame, 1.0F); }
static void airlw_coll(World *w, Entity *e) { airlw_coll_common(w, e, KB_MS_LW, 0.0F, 0.0F); }

// ref: ftKb_SpecialAirLw_800F5318 (what taking damage does of the stone, run from ftKb_Init_800EE7B8 / 800EE74C)
static void stone_damage(World *w, Entity *e)
{
    (void)w;
    H(e)->hp_armor = 0;
    H(e)->hp_armor_hp = 0.0F;
    top_rot_x(e, 0.0F);
}

// =====================================================================================================
// The states and callbacks
// =====================================================================================================

void melee_kb_sp_callback(World *w, Entity *e, u32 id, Entity *other)
{
    (void)other;
    switch (id) {
    case MCB_KB_HI_BEAM: hi_beam(w, e); break;
    case MCB_KB_STONE_DMG: stone_damage(w, e); break;
    case MCB_KB_HAMMER: hammer_cmds(w, e); break;
    default: break;
    }
}

#define SP_ST(ms, nm, sm, mv, a, i, p, c) { { nm, ms, -1, a, i, p, c }, sm, mv }
static const MeleeStateDef kSpStates[] = {
    SP_ST(KB_MS_HI1, "SpecialHi1", 324, MOVE_HI, hi1_anim, hi1_iasa, hi1_phys, hi1_coll),
    SP_ST(KB_MS_HI2, "SpecialHi2", 325, MOVE_HI, hi2_anim, NULL, hi2_phys, hi2_coll),
    SP_ST(KB_MS_HI3, "SpecialHi3", 326, MOVE_HI, nop_anim, NULL, hi3_phys, hi3_coll),
    SP_ST(KB_MS_HI4, "SpecialHi4", 327, MOVE_HI, hi_end_anim, NULL, hi4_phys, hi4_coll),
    SP_ST(KB_MS_AIRHI1, "SpecialAirHi1", 328, MOVE_HI, airhi1_anim, hi1_iasa, airhi12_phys, airhi1_coll),
    SP_ST(KB_MS_AIRHI2, "SpecialAirHi2", 329, MOVE_HI, airhi2_anim, NULL, airhi12_phys, airhi2_coll),
    SP_ST(KB_MS_AIRHI3, "SpecialAirHi3", 330, MOVE_HI, nop_anim, NULL, airhi3_phys, airhi3_coll),
    SP_ST(KB_MS_AIRHI4, "SpecialAirHiEnd", 331, MOVE_HI, hi_end_anim, NULL, airhiend_phys, airhiend_coll),
    SP_ST(KB_MS_S, "SpecialS", 322, MOVE_S, s_anim, NULL, s_phys, s_coll),
    SP_ST(KB_MS_AIRS, "SpecialAirS", 323, MOVE_S, airs_anim, NULL, airs_phys, airs_coll),
    SP_ST(KB_MS_LW1, "SpecialLw1", 332, MOVE_LW, lw1_anim, NULL, lw1_phys, lw1_coll),
    SP_ST(KB_MS_LW, "SpecialLw", 333, MOVE_LW, lw_anim, lw_iasa, lw_phys, lw_coll),
    SP_ST(KB_MS_LWEND, "SpecialLwEnd", 334, MOVE_LW, lwend_anim, NULL, lwend_phys, lwend_coll),
    SP_ST(KB_MS_AIRLWSTART, "SpecialAirLwStart", 335, MOVE_LW, airlwstart_anim, NULL, lwend_phys, airlwstart_coll),
    SP_ST(KB_MS_AIRLW, "SpecialAirLw", 336, MOVE_LW, lw_anim, airlw_iasa, airlw_phys, airlw_coll),
    SP_ST(KB_MS_AIRLWEND, "SpecialAirLwEnd", 337, MOVE_LW, lwend_anim, NULL, lwend_phys, lwend_coll),
};
#undef SP_ST

const MeleeStateDef *melee_kb_sp_state(s32 msid)
{
    for (u32 i = 0; i < SM_ARRAY_COUNT(kSpStates); i++)
        if (kSpStates[i].base.native_id == msid) return &kSpStates[i];
    return NULL;
}
