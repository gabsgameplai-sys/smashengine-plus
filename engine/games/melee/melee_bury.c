// melee_bury.c — the buried status (ref: melee src/melee/ft/kinds/ftCommon/ftCo_Bury.c, ftCo_BuryWait.c): a grounded
// fighter hit by a hitbox of the Ground element (Donkey Kong's Headbutt) is pushed into the floor (Bury: its collision
// box rises off the feet over x5F4 frames, so it stands sunk in the floor), stays there (BuryWait) until its timer runs
// out, shortened by mashing, and climbs out with a jump (BuryJump). While buried it takes damage without reacting
// (x2220_b3), is not pushed by the others (x221D_b5) and cannot be grabbed (capture mask 0x1FF).
// Not simulated: the hammer exit (ftCo_800C5240: no hammers without items), the stage-made burials (BuryType: the
// Kongo / Shrine route / Zebes hazards, ftCo_800C08A0), the wind exemption (x2224_b4).
#include "melee_effect.h"
#include "melee_env.h"
#include "melee_specials.h"

#define H(e) (&melee_ext(e)->h)
#define X(e) melee_ext(e)
#define SELF(e) ((e)->kin.ch[KIN_SELF])

enum { MS_BURY = 294, MS_BURYWAIT = 295, MS_BURYJUMP = 296 };
enum { SM_JUMPF_ = 16 };   // ftCo_SM_JumpF: BuryJump's animation (Bury and BuryWait have none)

// mv.co.bury (ref: ftCommon/types.h): x0 the frames left of the sinking, the collision box (ftCollisionBox), x1C the
// box bottom's rise a frame, x20 the floor it is buried in; mv.co.buryjump.x0 counts the climb's frames
enum { MV_FRAMES = 0x0, MV_TOP = 0x4, MV_BOTTOM = 0x8, MV_SIDE_Y = 0xC, MV_LEFT = 0x10, MV_RIGHT = 0x14, MV_RISE = 0x18,
       MV_FLOOR = 0x1C, MV_JUMP_FRAMES = 0x0 };

static Diamond box_of(const Entity *e)
{
    return (Diamond){ .top = MV_F((Entity *)e, MV_TOP), .bottom = MV_F((Entity *)e, MV_BOTTOM),
                      .side_y = MV_F((Entity *)e, MV_SIDE_Y), .left = MV_F((Entity *)e, MV_LEFT),
                      .right = MV_F((Entity *)e, MV_RIGHT) };
}

// ref: ftCo_BuryJump (ftCo_800C13BC): climb out of the floor, invincible for x620 frames
static void jump_enter(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    melee_to_air(e);   // ftCommon_8007D5D4
    SELF(e).x = 0.0F;
    SELF(e).y = CD(w, x618);
    melee_change_motion(w, e, MS_BURYJUMP, MF_NONE, 0.0F, 1.0F, 0.0F);
    MV_I(e, MV_JUMP_FRAMES) = 0;
    h->capture_mask = 0x1FF;   // ftCommon_8007E2F4
    melee_body_timed_invincible(e, ftCommonData_x620(melee_common(w)));   // ftColl_8007B7A4
}

// ref: ftCo_Bury_Anim / ftCo_BuryWait_Anim: the timer runs down by x610 a frame and x614 a mash
static bool timer_out(World *w, Entity *e)
{
    H(e)->grab_timer -= CD(w, x610);
    melee_grab_mash(w, e, CD(w, x614));
    return H(e)->grab_timer <= 0.0F;
}

static void bury_anim(World *w, Entity *e)
{
    if (timer_out(w, e)) jump_enter(w, e);
    if (--MV_I(e, MV_FRAMES) == 0) {
        // ref: ftCo_800C124C (BuryWait)
        MeleeHit *h = H(e);
        melee_change_motion(w, e, MS_BURYWAIT, MF_KEEP_GFX | MF_SKIP_MAT_ANIM | (1u << 12), 0.0F, 1.0F, 0.0F);
        melee_stop_velocities(e);   // ftCommon_8007E2FC
        h->capture_mask = 0x1FF;
        X(e)->no_push = 1;          // x221D_b5
        h->no_react = 1;            // x2220_b3
    }
}

static void burywait_anim(World *w, Entity *e)
{
    if (timer_out(w, e)) jump_enter(w, e);
}

// ref: ftCo_Bury_Phys: the box's bottom rises, never above one unit under the side points
static void bury_phys(World *w, Entity *e)
{
    (void)w;
    f32 limit = MV_F(e, MV_SIDE_Y);
    MV_F(e, MV_BOTTOM) += MV_F(e, MV_RISE);
    if (1.0F + MV_F(e, MV_BOTTOM) > limit) MV_F(e, MV_BOTTOM) = limit - 1.0F;
}

// ref: ftCo_Bury_Coll: the floor under the box (ft_80082888); leaving it or changing floors ends the burial
// (a floor with a stage hazard, Ground_801C5700, is not simulated)
static void bury_coll(World *w, Entity *e)
{
    Diamond box = box_of(e);
    if (!melee_env_ground_box(w, e, MELEE_GROUND_RUN_OFF, &box) || MV_I(e, MV_FLOOR) != e->coll.floor_line)
        jump_enter(w, e);
}

static void jump_anim(World *w, Entity *e)
{
    MV_I(e, MV_JUMP_FRAMES)++;
    if (!melee_anim_remaining(e)) melee_fall_enter(w, e);
}

// ref: ftCo_BuryJump_IASA: the actions open once the climb's frame counter reaches x61C (16 frames; checked on Dolphin:
// an aerial 16 frames in)
static void jump_iasa(World *w, Entity *e)
{
    if ((f32)MV_I(e, MV_JUMP_FRAMES) >= CD(w, x61C)) melee_air_gates_jumpaerial(w, e);
}

// ref: ftCo_BuryJump_Phys
static void jump_phys(World *w, Entity *e)
{
    melee_fall_step(e, ATTR(w, e, gravity), ATTR(w, e, terminal_velocity));
    melee_drift(w, e);   // ftCommon_CalcSelfAccel_Drift
}

// ref: ftCo_BuryJump_Coll: rising it moves with the short ECB (ft_80082D40, mpColl_80048768) and only a landing
// counts (ft_80082B1C: Wait if slow, else Landing); falling it lands as an air catch's hit does (ftCo_AirCatchHit_Coll)
static void jump_coll(World *w, Entity *e)
{
    if (SELF(e).y >= 0.0F) {
        if (melee_env_air_ecb(w, e, 0, true, 0x12 | MELEE_ECB_NO_LOCK)) melee_land_cb(w, e);
    } else if (melee_env_air(w, e, 0, true)) {
        melee_land_cb(w, e);
    }
}

// ref: ftCo_Bury.c:ftCo_800C0CB8 / ftCo_800C0D0C: a Ground hit on a grounded fighter buries it
bool melee_bury_try(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    if (h->element != MELEE_EL_GROUND || e->situation != SM_GROUND) return false;
    // ftCo_ReleaseItemAndVictim: a fighter holding something is not buried in these scenarios (react() pairs first)
    melee_damage_launch(w, e, -1, 0.0F);   // ftCo_8008DCE0(gobj, -1, 0): the damage state, replaced at once
    melee_land_from_air(w, e);              // ftCommon_8007D7FC
    melee_change_motion(w, e, MS_BURY, MF_SKIP_MAT_ANIM | (1u << 12), 0.0F, 1.0F, 0.0F);
    melee_stop_velocities(e);               // ftCommon_8007E2FC
    if (h->launch_event >= 0) {             // the damage event's launch is the knockback velocity now: none
        HitEvent *ev = &w->hitlog.ev[h->launch_event];
        ev->launch = (Vec2){ 0.0F, 0.0F };
    }
    // ftCommon_InitGrab: percent, handicap (9) and standing (first) as for the other timers (claim melee.grab.timer)
    const s32 handicap = 9, standing = 0;
    melee_grab_init(e, (e->fighter.percent * CD(w, x60C)) +
                           ((CD(w, x5FC) * (CD(w, x600) - (f32)handicap)) + CD(w, x5F8) +
                            (CD(w, x604) * (CD(w, x608) - (f32)(standing + 1)))));
    h->capture_mask = 0x1FF;   // ftCommon_8007E2F4
    X(e)->no_push = 1;         // x221D_b5
    h->no_react = 1;           // x2220_b3
    s32 frames = ftCommonData_x5F4(melee_common(w));
    MV_I(e, MV_FRAMES) = frames;
    MV_I(e, MV_FLOOR) = e->coll.floor_line;
    // ft_80084CB0: the collision box is the current ECB; the sinking is the hip's height over the feet in `frames` steps
    Diamond d = e->coll.diamond;
    MV_F(e, MV_TOP) = d.top;
    MV_F(e, MV_BOTTOM) = d.bottom;
    MV_F(e, MV_SIDE_Y) = d.side_y;
    MV_F(e, MV_LEFT) = d.left;
    MV_F(e, MV_RIGHT) = d.right;
    Vec3 root = melee_joint_point(w, e, melee_part_joint(w, e, FTPART_TOPN), v3(0.0F, 0.0F, 0.0F));
    Vec3 hip = melee_joint_point(w, e, melee_part_joint(w, e, FTPART_HIPN), v3(0.0F, 0.0F, 0.0F));
    MV_F(e, MV_RISE) = (hip.y - root.y) / (f32)frames;
    // efSync_Spawn(1095, gobj, &cur_pos, &x34_scale.y) (x2219_b0 = 1: it ends at the climb): the dirt mound round him
    melee_gfx_joint(w, e, 0x447, MEK_WORLD, -1, e->posture.pos, e->pose.bone[0].s.y, 0.0F, MEF_DESTROY_ON_CHANGE);
    return true;
}

const MeleeStateDef *melee_bury_state_def(s32 msid)
{
    switch (msid) {
    case MS_BURY: {
        static const MeleeStateDef s = { { "Bury", MS_BURY, -1, bury_anim, NULL, bury_phys, bury_coll }, -1, MOVE_DEFAULT };
        return &s;
    }
    case MS_BURYWAIT: {
        static const MeleeStateDef s = { { "BuryWait", MS_BURYWAIT, -1, burywait_anim, NULL, NULL, bury_coll }, -1,
                                         MOVE_DEFAULT };
        return &s;
    }
    case MS_BURYJUMP: {
        static const MeleeStateDef s = { { "BuryJump", MS_BURYJUMP, -1, jump_anim, jump_iasa, jump_phys, jump_coll }, SM_JUMPF_,
                                         MOVE_DEFAULT };
        return &s;
    }
    default: return NULL;
    }
}
