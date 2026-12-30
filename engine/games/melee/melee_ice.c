// melee_ice.c — the frozen status (ref: melee src/melee/ft/kinds/ftCommon/ftCo_DamageIce.c): a hit of the Ice element
// (Mr. Game & Watch's Judgement 8, the Ice Climbers' Blizzard) with enough knockback (level 2 or 3) turns the fighter
// into a block of ice. It is launched at the hit's angle bent toward straight up (calcAngle), with a collision box of
// its own (a square of the fighter's x14C size round the hip), no hurtbox but one on the block, and a timer (a grab's:
// percent, shortened by each hit and by mashing) that ends it in DamageIceJump. In the air it spins, bounces off walls
// and the ceiling, and a hard enough wall hit shatters it into the tumble (DamageFall).
// Not simulated: the dynamics' hold while frozen is only the switch-off at the start (x2227_b6), the held item and fighter being let go
// (ftCo_ReleaseItemAndVictim, as DamageSong), the camera quake and rumble, the hammer exit (ftCo_800C5240), the stamina
// mode (stamina_dead), and the KO variants of a frozen fighter (ftCo_800D41C4 / 800D47B8). See melee.damage.ice-freeze.
#include "melee_dyn.h"
#include "melee_effect.h"
#include "melee_env.h"
#include "melee_math.h"
#include "melee_sound.h"
#include "melee_specials.h"

#define H(e) (&melee_ext(e)->h)
#define X(e) melee_ext(e)
#define SELF(e) ((e)->kin.ch[KIN_SELF])
#define KB(e) ((e)->kin.ch[KIN_KNOCKBACK])
#define GKB(e) ((e)->kin.ch[KIN_KNOCKBACK_GROUND].x)
#define GRV(e) ((e)->kin.ch[KIN_SELF_GROUND].x)

enum { MS_DAMAGEICEJUMP = 326 };
enum { SM_FALL_ = 20 };   // ftCo_SM_Fall: DamageIceJump's animation (DamageIce has none)

// mv.co.damageice (ref: ftCommon/types.h): x0 the wall last bounced off, x4 the spin, then the box: x8 top, xC bottom,
// x10 right x, x14 left x (the side points are at the box's centre height). mv.co.damageicejump.x0: the escape timer.
enum { MV_WALL = 0x0, MV_ROT = 0x4, MV_TOP = 0x8, MV_BOTTOM = 0xC, MV_RIGHT = 0x10, MV_LEFT = 0x14, MV_ESCAPE = 0x0 };

static Diamond box_of(const Entity *e)
{
    return (Diamond){ .top = MV_F((Entity *)e, MV_TOP), .bottom = MV_F((Entity *)e, MV_BOTTOM), .side_y = 0.0F,
                      .left = MV_F((Entity *)e, MV_LEFT), .right = MV_F((Entity *)e, MV_RIGHT) };
}

// ref: ftCo_DamageIce.c:ftCo_800909D0: the box is a square of the ice's radius round XRotN's offset from TopN
static void box_set(World *w, Entity *e)
{
    f32 radius = ATTR(w, e, damageice_ice_size);   // (x34_scale.y: the fighter's size, 1)
    Vec3 pos = melee_joint_point(w, e, melee_part_joint(w, e, FTPART_TOPN), v3(0.0F, 0.0F, 0.0F));
    Vec3 off = melee_joint_point(w, e, melee_part_joint(w, e, FTPART_XROTN), v3(0.0F, 0.0F, 0.0F));
    off = v3(off.x - pos.x, off.y - pos.y, off.z - pos.z);
    MV_F(e, MV_TOP) = radius + off.y;
    MV_F(e, MV_BOTTOM) = -radius + off.y;
    MV_F(e, MV_RIGHT) = radius + off.x;
    MV_F(e, MV_LEFT) = -radius + off.x;
    melee_env_unlock_ecb(e);   // ftCommon_UnlockECB
    // the box collides at once (ft_80082638 in the air, ft_80082888 on the floor)
    Diamond box = box_of(e);
    if (e->situation == SM_AIR) melee_env_air_box(w, e, 0, true, &box);
    else melee_env_ground_box(w, e, MELEE_GROUND_RUN_OFF, &box);
}

// ref: ftCo_DamageIce.c:ftCo_80090AC0: the ice block's effect (efAsync_Spawn 0x415 on XRotN, scaled to the fighter's ice
// size), ended by the next change (the frozen fighter's top KOs start it again in their own motion)
void melee_ice_block_gfx(World *w, Entity *e)
{
    f32 scale = ATTR(w, e, damageice_ice_size) / CD(w, damageice_ice_size);
    melee_gfx_joint(w, e, 0x415, MEK_ATTACH_PARAM, melee_part_joint(w, e, FTPART_XROTN), v3(0.0F, 0.0F, 0.0F), scale, 0.0F,
                    MEF_DESTROY_ON_CHANGE);
}

// ref: ftCo_DamageIce_Init / _HitWhileFrozen: what both do once in the ice motion
static void setup(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    // the knockback becomes the block's own velocity
    if (e->situation == SM_AIR) {
        SELF(e) = KB(e);
        KB(e) = v3(0.0F, 0.0F, 0.0F);
    } else {
        GRV(e) = GKB(e);
        GKB(e) = 0.0F;
    }
    h->capture_mask = 0x1FF;   // ftCommon_8007E2F4: cannot be grabbed
    MV_I(e, MV_WALL) = 0;
    melee_dyn_off(w, e);   // ftCo_8009E140(fp, 0): hair and tails stop
    h->top_ko = 1;         // x2222_b3: the block flying past the top is a KO (ftCo_800D3158)
    // HSD_Randf over [min, max]
    u32 r = rng_gameplay(w, entity_index(w, e), "damage_ice_spin", 0);
    f32 rf = (f32)(r & 0xFFFF) / 65536.0F;
    MV_F(e, MV_ROT) = (CD(w, damageice_rot_speed_max) - CD(w, damageice_rot_speed_min)) * rf + CD(w, damageice_rot_speed_min);
    box_set(w, e);
    melee_ice_block_gfx(w, e);
    // the one hurtbox, on the block (ftColl_8007B0C0(Intangible) then ftColl_HurtboxInit)
    melee_hurt_set_all(e, 2);
    melee_hurt_init_bare(e, 0, melee_part_joint(w, e, FTPART_XROTN), 1, false,
                         ATTR(w, e, damageice_ice_size));
    h->cb_take_dmg2 = MCB_ICE_HIT;
}

// ref: ftCo_DamageIce_Init (the end of ftCo_8008DCE0 for an Ice hit of knockback level 2 or 3)
void melee_ice_enter(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    // ftCo_ReleaseItemAndVictim: no items; a held fighter isn't released here (as DamageSong)
    melee_change_motion(w, e, MS_DAMAGEICE, 0x40, 0.0F, 1.0F, 0.0F);
    melee_grab_init(e, h->percent_temp * CD(w, x790_damageice_unk));   // ftCommon_InitGrab(fp, 0, ...)
    // the pose's pivot moves to the block's centre (the offset of YRotN by the hip's)
    s32 yr = melee_part_joint(w, e, FTPART_YROTN);
    if (yr >= 0) {
        e->pose.bone[yr].t.y += ATTR(w, e, x154_damageice_unk);
        e->pose.bone[yr].t.z += ATTR(w, e, x150_damageice_unk);
    }
    setup(w, e);
    melee_sfx_play(w, e, 0x122, 127, 64);
}

// ref: ftCo_DamageIce_HitWhileFrozen: a hit on the block launches it again (ftCo_8008DCE0 with the ice motion), the same
// motion restarted with the effect kept
void melee_ice_hit_while_frozen(World *w, Entity *e)
{
    melee_change_motion(w, e, MS_DAMAGEICE, 0x40 | MF_KEEP_GFX, 0.0F, 1.0F, 0.0F);
    setup(w, e);
}

// ref: ftCo_DamageIce_OnHit2 (take_dmg_2_cb): each hit takes percent * x79C off the timer, a fire hit all of it
void melee_ice_hit(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    h->grab_timer -= h->percent_temp * CD(w, damageice_dmg_time_reduction_mult);
    if (h->element == MELEE_EL_FIRE) h->grab_timer = 0.0F;
}

// ref: ftCo_80091854: the block breaks open: the fighter jumps out of it
static void jump_enter(World *w, Entity *e)
{
    melee_to_air(e);   // ftCommon_8007D5D4
    melee_change_motion(w, e, MS_DAMAGEICEJUMP, 0x40, 0.0F, 0.0F, 0.0F);   // (the Fall pose, held: rate 0)
    melee_sfx_play(w, e, 0x123, 127, 64);
    f32 scale = ATTR(w, e, damageice_ice_size) / CD(w, damageice_ice_size);
    melee_gfx_joint(w, e, 0x443, MEK_POS_OFFSET_PARAM, melee_part_joint(w, e, FTPART_XROTN), v3(0.0F, 0.0F, 0.0F), scale, 0.0F, 0);
    SELF(e).x = X(e)->in.lstick[0][0] * ATTR(w, e, damageicejump_vel_x_mult);
    SELF(e).y = ATTR(w, e, damageicejump_vel_y);
    MV_I(e, MV_ESCAPE) = (s32)CD(w, damageicejump_escape_time);
}

// ref: ftCo_DamageIce_Anim
static void ice_anim(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    if (e->situation == SM_AIR) {
        s32 xr = melee_part_joint(w, e, FTPART_XROTN);
        if (xr >= 0) e->pose.bone[xr].r[0] += MV_F(e, MV_ROT);   // HSD_JObjAddRotationX
    }
    h->grab_timer -= CD(w, x794_damageice_unk);
    melee_grab_mash(w, e, CD(w, x798_damageice_unk));
    if (h->grab_timer <= 0.0F) jump_enter(w, e);
}

// ref: ftCo_DamageIce_Phys: in the air the drift's friction and a heavier gravity, on the ground the floor's friction
static void ice_phys(World *w, Entity *e)
{
    if (e->situation == SM_AIR) {
        f32 vel = SELF(e).x, a = ATTR(w, e, aerial_friction);   // ftCommon_CalcSelfAccel_DeaccelAir
        if (sm_absf(a) >= sm_absf(vel)) a = -vel;
        else if (vel > 0.0F) a = -a;
        e->kin.ch[KIN_GAME1].x = a;   // x74_self_accel
        melee_fall_step(e, ATTR(w, e, gravity) * CD(w, damageice_gravity_mult), ATTR(w, e, terminal_velocity));
    } else {
        melee_phys_ground_friction(w, e);   // ft_80084F3C
    }
}

// ref: ftCo_DamageIce_Collide: a wall or ceiling met in the air. At a speed over x780 the block shatters into the tumble,
// slower it bounces (mirrored about the surface's normal, scaled by x784)
static void collide(World *w, Entity *e, Vec2 normal, Vec3 vec, bool right_wall)
{
    melee_sfx_play(w, e, 0x123, 127, 64);
    Vec3 next = v3(e->posture.pos.x + vec.x, e->posture.pos.y + vec.y, e->posture.pos.z + vec.z);
    melee_gfx_joint(w, e, 0x406, MEK_WORLD, -1, next, melee_atan2f(-normal.x, normal.y), 0.0F, 0);   // efAsync_Spawn 0x406
    f32 speed = sm_sqrtf(SELF(e).x * SELF(e).x + SELF(e).y * SELF(e).y + SELF(e).z * SELF(e).z);
    if (speed > CD(w, damageice_min_speed)) {
        melee_sfx_play(w, e, 0x123, 127, 64);
        e->posture.pos = next;
        melee_damagefall_enter(w, e);   // ftCo_80090780
        return;
    }
    // lbVector_Mirror
    f32 f = (normal.x * SELF(e).x + normal.y * SELF(e).y) * -2.0F;
    SELF(e).x += normal.x * f;
    SELF(e).y += normal.y * f;
    SELF(e).x *= CD(w, damageice_speed_mult_on_break);
    SELF(e).y *= CD(w, damageice_speed_mult_on_break);
    // (both tests of the game's `if` read the right-hand wall's flag: the left wall and the ceiling shift y)
    if (right_wall) e->posture.pos.x += vec.x;
    else e->posture.pos.y += vec.y;
}

// ref: ftCo_DamageIce_Coll / _InAirUpdate
static void ice_coll(World *w, Entity *e)
{
    Diamond box = box_of(e);
    if (e->situation != SM_AIR) {
        if (!melee_env_ground_box(w, e, MELEE_GROUND_RUN_OFF, &box)) melee_to_air(e);   // ft_80082888, ftCommon_8007D5D4
        return;
    }
    bool landed = melee_env_air_box(w, e, 0, true, &box);   // ft_80082638 (the first 3 frames) / ft_800824A0
    u32 f = X(e)->env_flags;
    if ((f & 0x800) && MV_I(e, MV_WALL) != 1) {          // Collide_RightWallHug
        collide(w, e, e->coll.rwall_normal, v3(box.left, 0.0F, 0.0F), true);
        MV_I(e, MV_WALL) = 1;
    } else if ((f & 0x20) && MV_I(e, MV_WALL) != 2) {    // Collide_LeftWallHug
        collide(w, e, e->coll.lwall_normal, v3(box.right, 0.0F, 0.0F), false);
        MV_I(e, MV_WALL) = 2;
    } else if ((f & MELEE_COLLIDE_CEIL_HUG) && MV_I(e, MV_WALL) != 3) {
        collide(w, e, e->coll.ceil_normal, v3(0.0F, box.top, 0.0F), false);
        MV_I(e, MV_WALL) = 3;
    } else if (landed) {
        melee_land_from_air(w, e);   // ftCommon_8007D7FC
    }
}

// --- DamageIceJump -----------------------------------------------------------------------------------------

static void jump_anim(World *w, Entity *e)
{
    if (MV_I(e, MV_ESCAPE) > 0 && --MV_I(e, MV_ESCAPE) <= 0) melee_fall_enter(w, e);
}

// ref: ftCo_DamageIceJump_Coll: ft_800831CC(gobj, ftCo_80096CC8, ft_80082B1C)
static void jump_coll(World *w, Entity *e)
{
    if (melee_env_air(w, e, 0, true)) melee_land_cb(w, e);
}

const MeleeStateDef *melee_ice_state_def(s32 msid)
{
    switch (msid) {
    case MS_DAMAGEICE: {
        static const MeleeStateDef s = { { "DamageIce", MS_DAMAGEICE, -1, ice_anim, NULL, ice_phys, ice_coll }, -1,
                                         MOVE_DEFAULT };
        return &s;
    }
    case MS_DAMAGEICEJUMP: {
        static const MeleeStateDef s = { { "DamageIceJump", MS_DAMAGEICEJUMP, -1, jump_anim, NULL, melee_phys_air_hitstun,
                                           jump_coll }, SM_FALL_, MOVE_DEFAULT };
        return &s;
    }
    default: return NULL;
    }
}
