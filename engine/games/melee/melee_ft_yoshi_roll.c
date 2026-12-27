// melee_ft_yoshi_roll.c — Yoshi's Egg Roll (side B, ref: melee src/melee/ft/kinds/ftYoshi/ftyoshispecials.c): a launch from the
// floor (the start state flies up), a roll on the egg's box over the floor, bouncing in the air; B again, or its frames
// running out, ends it. Ground states 356..359 (Start_0, Loop_0, Loop_1 = the turn, End), air states 360..363 (Start_1,
// Loop_2 = the first fall, Loop_3 = the bounces, Landing). The egg shell's look, the dust and the sounds are
// presentation and left out.
#include "melee_effect.h"
#include "melee_ft_yoshi.h"
#include "melee_sound.h"

#define X YS_X
#define H YS_H
#define IN YS_IN
#define LSX YS_LSX
#define FACING YS_FACING
#define SELF YS_SELF
#define DA YS_DA
#define DAI YS_DAI
#define GRV(e) ((e)->kin.ch[KIN_SELF_GROUND].x)
#define SACC(e) ((e)->kin.ch[KIN_GAME1])
#define GACC1(e) ((e)->kin.ch[KIN_GAME2].x)

// mv.ys.specials (fp+0x2340): x0 the roll's frames left, x4 the egg shell's script step, x8 the squash frame (-1 none),
// xC the hitbox toggle's count, x10 the speed when a turn began, x14 the roll angle (YRotN's x rotation), x18 the turn's
// z rotation, x1C the speed, x20 the turn's deceleration, x24 the facing to take at the end (0 none), x28 the dust
// counter, x30 the frames in the loop's collision
enum { MV_S_FRAMES = 0x0, MV_S_STEP = 0x4, MV_S_SQUASH = 0x8, MV_S_TOGGLE = 0xC, MV_S_TURN_SPEED = 0x10, MV_S_ANGLE = 0x14,
       MV_S_TURN_Z = 0x18, MV_S_SPEED = 0x1C, MV_S_DECEL = 0x20, MV_S_FACING = 0x24, MV_S_DUST = 0x28, MV_S_X2C = 0x2C,
       MV_S_COLL = 0x30 };
#define SI(e, off) MV_I(e, off)
#define SF(e, off) MV_F(e, off)
// ftYoshiAttributes (the roll's)
enum {
    A_FRAMES = 0x48, A_B_FRAMES = 0x4C, A_HIT_FRAMES = 0x50, A_START_GR = 0x54, A_START_AIR = 0x58, A_START_VY = 0x5C,
    A_LOOP2_TURN = 0x60, A_BOUNCE_SPEED = 0x64, A_PRESSURE_MUL = 0x68, A_START_GRAV = 0x6C, A_START_TERM = 0x70,
    A_ACCEL = 0x74, A_DECEL_RATE = 0x78, A_TARGET = 0x7C, A_MAX = 0x80, A_HIT_AIR_FLOOR = 0x8C, A_AIR_MAX = 0x90,
    A_SLOPE = 0x94, A_PRESSURE = 0x98, A_TURN_STICK = 0x9C, A_TURN_Z_RATE = 0xA0, A_DUST = 0xA4, A_TURN_FAST = 0xA8,
    A_WALL_X = 0xAC, A_WALL_VY = 0xB0, A_BOUNCE = 0xB4, A_BOUNCE_MIN = 0xB8, A_STEER_SPEED = 0xBC,
    A_RATE_BASE = 0xC0, A_RATE_MUL = 0xC4, A_HIT_SPEED = 0xCC, A_END_GR = 0xD0, A_END_VY = 0xD4, A_SPIN = 0xD8,
    A_TOGGLE = 0xDC, A_STEER = 0xE0, A_TURN_Z = 0xE4, A_LAG = 0xE8,
};
// the Egg Roll's motion flags: Ft_MF bits (ref: ftyoshispecials.c)
#define MF_S_LOOP 0x440012u         // KeepGfx, SkipModel, bits 18, 22
#define MF_S_END 0x4C4092u          // + SkipMatAnim, UpdateCmd, Unk19
#define MF_S_BOUNCE_DOWN 0x0C4C509Au
#define MF_S_BOUNCE_ROLL 0x0C4C5892u
#define MF_S_TURNED 0x02440812u
#define MF_S_TURNING 0x004C4892u
#define MF_S_COLL (MF_GROUND_AIR_COLL | MF_KEEP_GFX | MF_SKIP_MODEL)   // ftYs_MF_SpecialS_Coll
#define TWO_PI_D (2.0 * MELEE_PI)

// ftYs_Unk3_803CED48: whether the egg shell shows in step i of the script's visibility steps (presentation)
static const u8 kEggVis[14] = { 0, 1, 0, 0, 0, 1, 1, 0, 0, 1, 1, 1, 0, 1 };
// ftYs_Unk3_803CED84 / 803CED94: the squash after a landing or bounce
static const f32 kSquashY[4] = { 0.65F, 0.7F, 0.8F, 1.0F };
static const f32 kSquashZ[4] = { 1.1F, 1.35F, 1.3F, 1.2F };
// ftYs_Unk3_803CEDA4: the egg's box (top 12, bottom 0, both sides 6 at 6)
static const Diamond kEggEcb = { .top = 12.0F, .bottom = 0.0F, .side_y = 6.0F, .left = -6.0F, .right = 6.0F };

static void set_topn_rot_y(Entity *e, f32 y) { e->pose.bone[0].r[1] = y; }   // ftPartSetRotY(fp, 0, y)
static void set_xrotn_rot_z(World *w, Entity *e, f32 z)                       // ftPartSetRotZ(fp, 2, z)
{
    s32 j = melee_part_joint(w, e, FTPART_XROTN);
    if (j >= 0) {
        e->pose.bone[j].r[2] = z;
        e->pose.bone[j].flags &= ~(u32)SM_BONE_QUAT;
    }
}
static void set_yrotn_rot_x(World *w, Entity *e, f32 x)                       // ftPartSetRotX(fp, 3, x)
{
    s32 j = melee_part_joint(w, e, FTPART_YROTN);
    if (j >= 0) {
        e->pose.bone[j].r[0] = x;
        e->pose.bone[j].flags &= ~(u32)SM_BONE_QUAT;
    }
}
static f32 facing_rot(const Entity *e) { return (f32)(MELEE_PI_2 * (f64)e->posture.facing); }   // M_PI_2 * facing_dir

// ref: ftYs_SpecialS_WrapAndSetRotX
static void wrap_and_set_rot_x(World *w, Entity *e)
{
    f32 *a = &SF(e, MV_S_ANGLE);
    while (*a < 0.0F) *a = (f32)((f64)*a + TWO_PI_D);
    while ((f64)*a > TWO_PI_D) *a = (f32)((f64)*a - TWO_PI_D);
    set_yrotn_rot_x(w, e, *a);
}

// ref: fn_8012EC7C (death2_cb) and fn_8012EC7C_inline: the roll's body back — the scale, TopN's facing, no tilt, the
// facing the turn was taking, the egg shell away
void ys_roll_restore(World *w, Entity *e)
{
    YoshiVars *v = FV(e);
    e->pose.bone[0].s = v->scale;
    set_topn_rot_y(e, facing_rot(e));
    set_xrotn_rot_z(w, e, 0.0F);
    if (SF(e, MV_S_FACING) != 0.0F) e->posture.facing = SF(e, MV_S_FACING) < 0.0F ? -1 : 1;
    SF(e, MV_S_FACING) = 0.0F;
    v->egg_shown = 0;
}
static void roll_set_call(Entity *e)   // ftYoshi_SpecialS_SetCall (x21F8, a mirror of the roll on a cape turn, is not simulated)
{
    H(e)->cb_take_dmg = MCB_YS_ROLL_TAKE;
    H(e)->cb_deal_dmg = MCB_YS_ROLL_DEAL;
    FV(e)->roll = 1;
}

// ref: fn_8012EFF4 (deal_dmg_cb): a hit costs the roll frames and speed
static void roll_deal(World *w, Entity *e)
{
    SI(e, MV_S_TOGGLE) = 0;
    s32 ms = e->sm.id;
    if (ms != YS_MS_AIRSLOOP_3 && ms != YS_MS_SLOOP_0) return;   // 0x16A, 0x165
    SI(e, MV_S_FRAMES) -= DAI(w, e, A_HIT_FRAMES);
    f32 floor_speed = e->situation == SM_AIR ? DA(w, e, A_HIT_AIR_FLOOR) : DA(w, e, A_TARGET);
    f32 *sp = &SF(e, MV_S_SPEED);
    if (sm_absf(*sp) > floor_speed) {
        if (*sp > 0.0F) {
            *sp -= DA(w, e, A_HIT_SPEED);
            if (*sp < floor_speed) *sp = floor_speed;
        } else {
            *sp += DA(w, e, A_HIT_SPEED);
            if (*sp > -floor_speed) *sp = -floor_speed;
        }
    } else if (*sp == 0.0F) {
        *sp = FACING(e) * floor_speed;
    }
}

// ref: ftYs_SpecialSEnd_Anim / ftYs_SpecialAirSLanding_Anim / fn_8012EDE8: the egg bursts: efSync_Spawn(0x4CF, gobj, &HipN's
// position, &co_attrs.xBC) (parts[4])
static void egg_burst(World *w, Entity *e)
{
    Vec3 p = melee_joint_point(w, e, 4, v3(0.0F, 0.0F, 0.0F));
    melee_gfx_joint(w, e, 0x4CF, MEK_WORLD, -1, p, ATTR(w, e, xBC_size), 0.0F, 0);
}

void ys_roll_callback(World *w, Entity *e, u32 id)
{
    if (id == MCB_YS_ROLL_TAKE) {   // fn_8012EDE8: the egg's burst (not in the end states, which burst on the script's last step)
        if (e->sm.id != YS_MS_SEND && e->sm.id != YS_MS_AIRSLANDING) {
            egg_burst(w, e);
            melee_sfx_play(w, e, 0x44618, 0x7F, 0x40);
        }
        ys_roll_restore(w, e);
    }
    else if (id == MCB_YS_ROLL_DEAL) roll_deal(w, e);
}

// ref: ftYs_SpecialS_8012EB48: the script's steps of the egg shell (cmd var 0: 1 next, 2 last; var 1 counts the lasts)
static void roll_script_steps(Entity *e)
{
    switch (CMD_VAR(e, 0)) {
    case 1: SI(e, MV_S_STEP) += 1; break;
    case 2:
        SI(e, MV_S_STEP) = 0;
        CMD_VAR(e, 1) += 1;
        break;
    default: break;
    }
    s32 step = SI(e, MV_S_STEP);
    if (step >= 0 && step < 14) {
        FV(e)->egg_shown = kEggVis[step];   // ftParts_80074B0C(gobj, 0, kEggVis[step]); ftCommon_8007F5CC; x221E_b4
        if (CMD_VAR(e, 0) == 2) {
            SI(e, MV_S_STEP) = -1;
            CMD_VAR(e, 0) = 0;
        }
    } else {
        CMD_VAR(e, 0) = 0;
    }
}

// ref: ftYs_SpecialS_UpdateScale: four frames of squash from SI(MV_S_SQUASH) = 0
static void roll_squash(Entity *e)
{
    s32 f = SI(e, MV_S_SQUASH);
    Vec3 s0 = FV(e)->scale;
    if (f >= 0 && f < 4) {
        e->pose.bone[0].s = v3(s0.x, s0.y * kSquashY[f], s0.z * kSquashZ[f]);
        SI(e, MV_S_SQUASH) = f + 1;
    } else {
        e->pose.bone[0].s = s0;
    }
}

// the hitbox's group toggle every xDC frames, and its damage by the speed (Loop_0 and Loop_3)
static void roll_hitbox(World *w, Entity *e)
{
    Hitbox *hb = &e->hit.hb[0];
    SI(e, MV_S_TOGGLE) += 1;
    if (SI(e, MV_S_TOGGLE) >= DAI(w, e, A_TOGGLE) && hb->state != SM_HB_OFF) {
        hb->group = (u8)((hb->group + 1) % 2);
        SI(e, MV_S_TOGGLE) = 0;
    }
    if (hb->state != SM_HB_OFF) {
        f32 v = sm_absf(e->situation == SM_AIR ? SELF(e).x : GRV(e));
        s32 rate = (s32)(DA(w, e, A_RATE_MUL) * (DA(w, e, A_RATE_BASE) + v));
        if (rate < 1) rate = 1;
        melee_hitbox_set_damage(w, e, 0, (u32)rate);   // ftColl_8007ABD0(&fp->x914[0], rate, gobj)
    }
}

// ref: ftYs_SpecialS_8012F35C — a new roll's variables
static void roll_init(World *w, Entity *e)
{
    FV(e)->scale = e->pose.bone[0].s;
    SF(e, MV_S_SPEED) = e->situation == SM_GROUND ? DA(w, e, A_START_GR) : DA(w, e, A_START_AIR);
    bool pressure = IN(e)->sticky_lx < DA(w, e, A_PRESSURE);   // ftYs_SpecialS_CheckButtonPressure
    IN(e)->sticky_lx = 0;
    if (pressure) SF(e, MV_S_SPEED) *= DA(w, e, A_PRESSURE_MUL);
    SI(e, MV_S_FRAMES) = DAI(w, e, A_FRAMES);
    SI(e, MV_S_STEP) = -1;
    SI(e, MV_S_SQUASH) = -1;
    SI(e, MV_S_TOGGLE) = 0;
    SF(e, MV_S_ANGLE) = 0.0F;
    SF(e, MV_S_TURN_Z) = 0.0F;
    SF(e, MV_S_FACING) = 0.0F;
    SI(e, MV_S_DUST) = 0;
    SI(e, MV_S_X2C) = 0;
    SI(e, MV_S_COLL) = 0;
    H(e)->cb_deal_dmg = MCB_YS_ROLL_DEAL;
}

// ref: ftYs_SpecialS_8012F0DC — the roll ends: ground (arg1 0: End, 359) or air (1: Landing, 363)
static void roll_end(World *w, Entity *e, s32 air, u32 flags, f32 start)
{
    melee_hitbox_clear_all(e);   // ftColl_8007AFF8
    if (air == 0) {
        melee_change_motion(w, e, YS_MS_SEND, flags, start, 1.0F, 0.0F);
        GRV(e) *= DA(w, e, A_END_GR);
        SACC(e).y = 0.0F;
        SELF(e).y = 0.0F;
    } else {
        melee_change_motion(w, e, YS_MS_AIRSLANDING, flags, start, 1.0F, 0.0F);
        SELF(e).x *= DA(w, e, A_END_GR);
        SELF(e).y *= DA(w, e, A_END_VY);
        GACC1(e) = 0.0F;
        GRV(e) = 0.0F;
    }
    roll_set_call(e);
    ys_roll_restore(w, e);
    SF(e, MV_S_FACING) = 0.0F;
    set_topn_rot_y(e, facing_rot(e));
    set_xrotn_rot_z(w, e, 0.0F);
}

// ref: ftYs_SpecialS_Enter / ftYs_SpecialAirS_Enter: the egg leaves at once, rising by x5C
static void s_enter_common(World *w, Entity *e, bool ground)
{
    e->posture.facing = LSX(e) > 0.0F ? 1 : -1;
    melee_change_motion(w, e, YS_MS_AIRSSTART_1, MF_NONE, 0.0F, 1.0F, 0.0F);
    for (int i = 3; i >= 0; i--) CMD_VAR(e, i) = 0;
    if (ground) melee_to_air(e);   // ftCommon_8007D5D4
    melee_anim_step(w, e);
    roll_init(w, e);
    SELF(e).x = SF(e, MV_S_SPEED) * FACING(e);
    SACC(e).x = 0.0F;
    SELF(e).y = DA(w, e, A_START_VY);
    SACC(e).y = DA(w, e, A_START_GRAV);
}
void ys_roll_enter(World *w, Entity *e) { s_enter_common(w, e, true); }
void ys_roll_air_enter(World *w, Entity *e) { s_enter_common(w, e, false); }

// --- the start states: the animation ends into the loop that falls ----------------------------------------

// ref: ftYs_SpecialAirSStart_0_Anim (launch: the floor is left, the speed given) / ftYs_SpecialAirSStart_1_Anim
static void start_anim_x(World *w, Entity *e, bool launch)
{
    SF(e, MV_S_FACING) = 0.0F;
    if (!launch) SI(e, MV_S_COLL) = 0;
    roll_script_steps(e);
    if (melee_anim_remaining(e)) return;
    if (launch) melee_to_air(e);
    melee_change_motion(w, e, YS_MS_AIRSLOOP_2, MF_S_LOOP, 0.0F, 0.0F, 0.0F);
    roll_set_call(e);
    X(e)->anim_frame = 0.0F;
    melee_set_anim_rate(e, 0.0F);
    if (launch) {
        f32 v = SF(e, MV_S_SPEED) * FACING(e);
        SELF(e).x = v;
        GRV(e) = v;
        SACC(e).x = 0.0F;
        GACC1(e) = 0.0F;
        SELF(e).y = DA(w, e, A_START_VY);
        SACC(e).y = DA(w, e, A_START_GRAV);
    }
}
static void start0_anim(World *w, Entity *e) { start_anim_x(w, e, true); }
static void start1_anim(World *w, Entity *e) { start_anim_x(w, e, false); }
// Start_0_Phys: still
static void start0_phys(World *w, Entity *e)
{
    (void)w;
    GACC1(e) = 0.0F;
    GRV(e) = 0.0F;
    SELF(e).y = 0.0F;
    SELF(e).x = 0.0F;
    SACC(e).y = 0.0F;
    SACC(e).x = 0.0F;
}
static void start0_coll(World *w, Entity *e)
{
    if (ys_ground_run_off(w, e)) return;
    melee_ground_to_air(w, e, YS_MS_AIRSSTART_1, MF_S_COLL);
    roll_set_call(e);
}
static void start1_coll(World *w, Entity *e)
{
    SI(e, MV_S_COLL) = 0;
    if (!ys_air_landed(w, e)) return;
    melee_air_to_ground(w, e, YS_MS_SSTART_0, MF_S_COLL);
    roll_set_call(e);
}
// Loop_2 / Loop_3 / Landing / Start_1: Fall with the start's gravity (ftCommon_Fall)
static void fall_phys(World *w, Entity *e)
{
    SI(e, MV_S_COLL) = 0;
    melee_fall_step(e, DA(w, e, A_START_GRAV), DA(w, e, A_START_TERM));
}
// Loop_2_Phys / Loop_3_Phys: the stick steers in the air
static void steer_phys(World *w, Entity *e)
{
    SI(e, MV_S_COLL) = 0;
    SELF(e).x += LSX(e) * DA(w, e, A_STEER);
    f32 max = DA(w, e, A_AIR_MAX);
    if (sm_absf(SELF(e).x) > max) SELF(e).x = SELF(e).x < 0.0F ? -max : max;
    melee_fall_step(e, DA(w, e, A_START_GRAV), DA(w, e, A_START_TERM));
}

// --- the loops --------------------------------------------------------------------------------------------

// Loop_2_Anim / Loop_3_Anim share all but the hitbox work and the spin
static void loop2_anim(World *w, Entity *e)
{
    SF(e, MV_S_FACING) = 0.0F;
    SI(e, MV_S_COLL) = 0;
    if (CMD_VAR(e, 1) == 1) {   // the script's last step: the egg bursts
        CMD_VAR(e, 1)++;
        egg_burst(w, e);
    }
    roll_script_steps(e);
    roll_squash(e);
    SF(e, MV_S_ANGLE) = (f32)((MELEE_PI / 30.0) * (f64)DA(w, e, A_LOOP2_TURN) + (f64)SF(e, MV_S_ANGLE));
    wrap_and_set_rot_x(w, e);
    SI(e, MV_S_FRAMES) -= 1;
    if (SI(e, MV_S_FRAMES) <= 0) {
        SI(e, MV_S_FRAMES) = 0;
        roll_end(w, e, 1, MF_S_LOOP, 0.0F);
    }
}
static void loop3_anim(World *w, Entity *e)
{
    SF(e, MV_S_FACING) = 0.0F;
    SI(e, MV_S_COLL) = 0;
    roll_script_steps(e);
    roll_squash(e);
    roll_hitbox(w, e);
    f32 spin = sm_absf(SF(e, MV_S_SPEED));
    SF(e, MV_S_ANGLE) = (f32)((2.0 * MELEE_PI / 25.0) * (f64)(DA(w, e, A_SPIN) * spin) + (f64)SF(e, MV_S_ANGLE));
    wrap_and_set_rot_x(w, e);
    SI(e, MV_S_FRAMES) -= 1;
    if (SI(e, MV_S_FRAMES) <= 0) {
        SI(e, MV_S_FRAMES) = 0;
        roll_end(w, e, 1, MF_S_LOOP, 0.0F);
    }
}
// Loop_0_Anim: the ground roll
static void loop0_anim(World *w, Entity *e)
{
    SF(e, MV_S_FACING) = 0.0F;
    roll_script_steps(e);
    roll_squash(e);
    roll_hitbox(w, e);
    SF(e, MV_S_ANGLE) = (f32)((f64)SF(e, MV_S_ANGLE) + (2.0 * MELEE_PI / 25.0) * (f64)(DA(w, e, A_SPIN) * sm_absf(SF(e, MV_S_SPEED))));
    wrap_and_set_rot_x(w, e);
    SI(e, MV_S_FRAMES) -= 1;
    if (SI(e, MV_S_FRAMES) <= 0) {
        SI(e, MV_S_FRAMES) = 0;
        roll_end(w, e, 0, MF_S_LOOP, 0.0F);
    }
}

// the end by B again: held long enough
static bool b_ends(World *w, Entity *e) { return SI(e, MV_S_FRAMES) < DAI(w, e, A_FRAMES) - DAI(w, e, A_B_FRAMES) && (IN(e)->pressed & YS_PAD_B); }
static void loop0_iasa(World *w, Entity *e)
{
    if (SI(e, MV_S_COLL) != 0) {   // x30
        f32 sx = LSX(e);
        if (sm_absf(sx) > DA(w, e, A_TURN_STICK)) {
            f32 dir = sx > 0.0F ? 1.0F : -1.0F;
            if (FACING(e) != dir) {
                melee_hitbox_clear_all(e);   // ftColl_8007AFF8
                SF(e, MV_S_FACING) = dir;
                melee_change_motion(w, e, YS_MS_SLOOP_1, MF_S_TURNING, X(e)->anim_frame, 0.0F, 0.0F);
                roll_set_call(e);
                SF(e, MV_S_TURN_SPEED) = GRV(e);
                SF(e, MV_S_TURN_Z) = 0.0F;
                SF(e, MV_S_DECEL) = -0.05F * GRV(e);
                SI(e, MV_S_DUST) = 0;
                wrap_and_set_rot_x(w, e);
            }
        }
    }
    if (b_ends(w, e)) {
        SF(e, MV_S_FACING) = 0.0F;
        roll_end(w, e, 0, MF_S_LOOP, 0.0F);
    }
}
static void loop1_iasa(World *w, Entity *e)
{
    if (b_ends(w, e)) roll_end(w, e, 0, MF_S_LOOP, 0.0F);
}
static void air_loop_iasa(World *w, Entity *e)   // Loop_2_IASA, Loop_3_IASA
{
    SI(e, MV_S_COLL) = 0;
    if (b_ends(w, e)) roll_end(w, e, 1, MF_S_LOOP, 0.0F);
}

// Loop_0_Phys: the slope's pull, then the roll's accel towards its speed
static void loop0_phys(World *w, Entity *e)
{
    f32 nx = e->coll.floor_normal.x, ny = e->coll.floor_normal.y;
    f32 dir = nx > 0.0F ? 1.0F : -1.0F;
    f32 vel = GRV(e), f5, f6;
    if (vel > 0.0F) {
        if (nx > 0.0F) {
            f32 slope = 1.0F - ny;
            f5 = slope * (dir * DA(w, e, A_SLOPE)) + 1.0F;
            f6 = -(slope * dir - 1.0F);
        } else {
            f32 t = (1.0F - ny) * dir;
            f5 = 1.0F + t;
            f6 = 1.0F - t;
        }
    } else {
        if (nx < 0.0F) {
            f32 nd = -dir, slope = 1.0F - ny;
            f5 = slope * (nd * DA(w, e, A_SLOPE)) + 1.0F;
            f6 = -(slope * nd - 1.0F);
        } else {
            f32 t = (1.0F - ny) * -dir;
            f5 = 1.0F + t;
            f6 = 1.0F - t;
        }
    }
    f32 max = DA(w, e, A_MAX) * f5, target = DA(w, e, A_TARGET) * f5, accel = DA(w, e, A_ACCEL) * f5,
        accel2 = DA(w, e, A_DECEL_RATE) * f6, delta;
    f32 av = sm_absf(vel);
    if (av >= target) {
        delta = -accel2;
        if (av + delta < target) delta = av - target;
    } else {
        delta = accel;
        if (av + accel > target) delta = target - av;
    }
    if (vel < 0.0F) delta = -delta;
    GRV(e) += delta * melee_env_friction_mul(w, e);   // mpLib_800569EC(floor.flags)
    if (sm_absf(GRV(e)) > max) GRV(e) = GRV(e) < 0.0F ? -max : max;
    SF(e, MV_S_SPEED) = sm_absf(GRV(e));
    SACC(e).y = 0.0F;
    SELF(e).y = 0.0F;
    melee_self_from_ground(w, e);
}

// Loop_1 (the turn): the roll slows against its old way, then rolls on the other way
static void loop1_phys(World *w, Entity *e)
{
    GRV(e) += SF(e, MV_S_DECEL) * melee_env_friction_mul(w, e);
    SACC(e).y = 0.0F;
    SELF(e).y = 0.0F;
    melee_self_from_ground(w, e);
    f32 x10 = SF(e, MV_S_TURN_SPEED);
    bool back = x10 > 0.0F ? GRV(e) < 0.0F : GRV(e) > 0.0F;
    if (back && sm_absf(GRV(e)) > 0.7F * sm_absf(x10)) {
        H(e)->cb_x21ec = MCB_ATTACKLW3_CALL;   // x21EC = fn_8012EFC0: a new instance of the move for the next hits
        melee_change_motion(w, e, YS_MS_SLOOP_0, MF_S_TURNED, X(e)->anim_frame, 0.0F, 0.0F);
        roll_set_call(e);
        if (SF(e, MV_S_FACING) != 0.0F) e->posture.facing = SF(e, MV_S_FACING) < 0.0F ? -1 : 1;
        SF(e, MV_S_FACING) = 0.0F;
        SI(e, MV_S_TOGGLE) = 0;
        set_topn_rot_y(e, facing_rot(e));
        set_xrotn_rot_z(w, e, 0.0F);
        wrap_and_set_rot_x(w, e);
    }
}

// Loop_1_Anim: the roll's angle and its lean, TopN turning by the speed left
static void loop1_anim(World *w, Entity *e)
{
    roll_script_steps(e);
    roll_squash(e);
    SF(e, MV_S_ANGLE) = (f32)((2.0 * MELEE_PI / 25.0) * (f64)DA(w, e, A_TURN_Z_RATE) + (f64)SF(e, MV_S_ANGLE));
    wrap_and_set_rot_x(w, e);
    // ftYs_SpecialS_UpdateLoop1Rotation: the lean about z
    f32 abs10 = sm_absf(SF(e, MV_S_TURN_SPEED)), absv = sm_absf(GRV(e)), absk = sm_absf(DA(w, e, A_TURN_Z));
    bool same = SF(e, MV_S_TURN_SPEED) > 0.0F ? GRV(e) > 0.0F : GRV(e) < 0.0F;
    SF(e, MV_S_TURN_Z) = same ? absk * (absv / abs10) + -DA(w, e, A_TURN_Z) : absk * (absv / (abs10 * 0.7F)) + -DA(w, e, A_TURN_Z);
    set_xrotn_rot_z(w, e, SF(e, MV_S_TURN_Z));
    // UpdateLoop1Rotation2: TopN's turn
    f32 total = sm_absf(SF(e, MV_S_TURN_SPEED)) + 0.7F * sm_absf(SF(e, MV_S_TURN_SPEED));
    f32 delta, angle;
    if (SF(e, MV_S_TURN_SPEED) > 0.0F) {
        delta = GRV(e) > 0.0F ? abs10 - absv : abs10 + absv;
        angle = (f32)((f64)(delta / total) * MELEE_PI + MELEE_PI_2);
    } else {
        delta = GRV(e) < 0.0F ? abs10 - absv : abs10 + absv;
        angle = (f32)((f64)(delta / total) * MELEE_PI + 3.0 * MELEE_PI_2);
    }
    while (angle < 0.0F) angle = (f32)((f64)angle + TWO_PI_D);
    while ((f64)angle > TWO_PI_D) angle = (f32)((f64)angle - TWO_PI_D);
    set_topn_rot_y(e, angle);
    SI(e, MV_S_FRAMES) -= 1;
    if (SI(e, MV_S_FRAMES) <= 0) {
        SI(e, MV_S_FRAMES) = 0;
        roll_end(w, e, 0, MF_S_LOOP, 0.0F);
        return;
    }
    SI(e, MV_S_DUST) += 1;
}

// the wall the roll rolled into (Collide_LeftWallMask facing right, RightWallMask facing left)
// ref: ftyoshispecials.c:ftYs_SpecialS_SpawnWallBounceEffect: a wall hit also shakes the camera (a medium quake; its
// ring effect 0x406 and the rumble are not simulated here)
static bool wall_hit(World *w, const Entity *e, bool by_facing)
{
    u32 f = melee_cext(e)->env_flags;
    bool right = by_facing ? e->posture.facing == 1 : SELF(e).x > 0.0F;
    bool hit = right ? (f & MELEE_COLLIDE_LWALL_MASK) != 0 : (f & MELEE_COLLIDE_RWALL_MASK) != 0;
    if (hit) melee_gfx_quake(w, e, MELEE_QK_MEDIUM);
    return hit;
}

// ref: ftYs_SpecialAirSLoop_0_Coll: the ground roll on the egg's box
static void loop0_coll(World *w, Entity *e)
{
    bool on = melee_env_ground_box(w, e, MELEE_GROUND_RUN_OFF, &kEggEcb);   // ft_80082888
    if (wall_hit(w, e, true)) {
        melee_to_air(e);
        roll_end(w, e, 1, MF_S_END | 0, 0.0F);   // 8012F0DC(gobj, 1, 0x4C4092, 0)
        SELF(e).x *= -DA(w, e, A_WALL_X);
        SELF(e).y = DA(w, e, A_WALL_VY);
    } else if (!on) {
        melee_to_air(e);
        melee_change_motion(w, e, YS_MS_AIRSLOOP_3, MF_S_BOUNCE_DOWN, X(e)->anim_frame, 0.0F, 0.0F);
        roll_set_call(e);
        wrap_and_set_rot_x(w, e);
    }
    SI(e, MV_S_COLL) += 1;
}

// ref: ftYs_SpecialAirSLoop_1_Coll: the turning roll (fast: running off the floor; slow: stopping at the edge)
static void loop1_coll(World *w, Entity *e)
{
    MeleeGround mode = sm_absf(GRV(e)) > DA(w, e, A_TURN_FAST) ? MELEE_GROUND_RUN_OFF : MELEE_GROUND_STOP;
    bool on = melee_env_ground_box(w, e, mode, &kEggEcb);   // ft_80082888 / ft_80082978
    if (wall_hit(w, e, false)) {
        melee_to_air(e);
        roll_end(w, e, 1, MF_S_END, 0.0F);
        SELF(e).x *= -DA(w, e, A_WALL_X);
        SELF(e).y = DA(w, e, A_WALL_VY);
    } else if (!on) {
        melee_to_air(e);
        melee_change_motion(w, e, YS_MS_AIRSLOOP_3, MF_S_BOUNCE_ROLL, X(e)->anim_frame, 0.0F, 0.0F);
        roll_set_call(e);
        if (SF(e, MV_S_FACING) != 0.0F) {
            e->posture.facing = SF(e, MV_S_FACING) < 0.0F ? -1 : 1;
            SF(e, MV_S_SPEED) = SELF(e).x < 0.0F ? -SELF(e).x : SELF(e).x;
        }
        SF(e, MV_S_FACING) = 0.0F;
        set_topn_rot_y(e, facing_rot(e));
        set_xrotn_rot_z(w, e, 0.0F);
    }
}

// the bounce of the air rolls on the floor: back up by xB4 of the speed, or onto the ground when it is too slow
static void loop2_coll(World *w, Entity *e)
{
    SI(e, MV_S_COLL) = 0;
    bool landed = melee_env_air_box(w, e, 0, true, &kEggEcb);   // ft_800824A0
    if (wall_hit(w, e, true)) {
        roll_end(w, e, 1, MF_S_END, 0.0F);
        SELF(e).x *= -DA(w, e, A_WALL_X);
        SELF(e).y = DA(w, e, A_WALL_VY);
        return;
    }
    if (!landed) return;
    f32 vy = sm_absf(SELF(e).y * DA(w, e, A_BOUNCE));
    SELF(e).y = vy;
    if (vy < DA(w, e, A_BOUNCE_MIN)) {
        melee_land_from_air(w, e);   // ftCommon_8007D7FC
        melee_change_motion(w, e, YS_MS_SLOOP_0, MF_S_LOOP, X(e)->anim_frame, 0.0F, 0.0F);
        roll_set_call(e);
        SELF(e).z = 0.0F;
        SELF(e).y = 0.0F;
        if (sm_absf(SELF(e).x) < 0.01F) SELF(e).x = 0.01F * FACING(e);
        GRV(e) = SELF(e).x;
        SF(e, MV_S_SPEED) = sm_absf(GRV(e));
        if (sm_absf(LSX(e)) > DA(w, e, A_TURN_STICK)) {
            e->posture.facing = LSX(e) > 0.0F ? 1 : -1;
            SF(e, MV_S_SPEED) = DA(w, e, A_STEER_SPEED) * sm_absf(LSX(e));
            SELF(e).x = GRV(e) = SF(e, MV_S_SPEED) * FACING(e);
        }
    } else {
        melee_change_motion(w, e, YS_MS_AIRSLOOP_3, MF_S_LOOP, X(e)->anim_frame, 0.0F, 0.0F);
        roll_set_call(e);
        wrap_and_set_rot_x(w, e);
    }
    SF(e, MV_S_SPEED) = DA(w, e, A_BOUNCE_SPEED);
    bool pressure = IN(e)->sticky_lx < DA(w, e, A_PRESSURE);
    IN(e)->sticky_lx = 0;
    if (pressure) SF(e, MV_S_SPEED) *= DA(w, e, A_PRESSURE_MUL);
    SELF(e).x = SF(e, MV_S_SPEED) * FACING(e);
    SI(e, MV_S_SQUASH) = 0;
}
static void loop3_coll(World *w, Entity *e)
{
    SI(e, MV_S_COLL) = 0;
    bool landed = melee_env_air_box(w, e, 0, true, &kEggEcb);   // ft_800824A0
    if (wall_hit(w, e, true)) {
        roll_end(w, e, 1, MF_S_END, 0.0F);
        SELF(e).x *= -DA(w, e, A_WALL_X);
        SELF(e).y = DA(w, e, A_WALL_VY);
        return;
    }
    if (!landed) return;
    f32 ay = sm_absf(SELF(e).y * DA(w, e, A_BOUNCE));
    SELF(e).y = ay;
    if (ay < DA(w, e, A_BOUNCE_MIN)) {
        melee_land_from_air(w, e);
        melee_change_motion(w, e, YS_MS_SLOOP_0, MF_S_BOUNCE_DOWN, X(e)->anim_frame, 0.0F, 0.0F);
        roll_set_call(e);
        if (sm_absf(SF(e, MV_S_SPEED)) < 0.01F) SF(e, MV_S_SPEED) = 0.01F;
        SELF(e).x = GRV(e) = SF(e, MV_S_SPEED) * FACING(e);
        SELF(e).z = 0.0F;
        SELF(e).y = 0.0F;
        SF(e, MV_S_ANGLE) = (f32)((2.0 * MELEE_PI / 25.0) * (f64)(DA(w, e, A_SPIN) * sm_absf(SF(e, MV_S_SPEED))) + (f64)SF(e, MV_S_ANGLE));
        wrap_and_set_rot_x(w, e);
    } else {
        if (sm_absf(LSX(e)) > DA(w, e, A_TURN_STICK)) {
            e->posture.facing = LSX(e) > 0.0F ? 1 : -1;
            SF(e, MV_S_SPEED) = DA(w, e, A_STEER_SPEED) * sm_absf(LSX(e));
            SELF(e).x = GRV(e) = SF(e, MV_S_SPEED) * FACING(e);
            set_topn_rot_y(e, facing_rot(e));
        }
        wrap_and_set_rot_x(w, e);
    }
    SI(e, MV_S_SQUASH) = 0;
}

// --- the end states ---------------------------------------------------------------------------------------

// ref: ftYs_SpecialAirSEnd_Anim: the roll comes to rest (ground)
static void end_anim(World *w, Entity *e)
{
    SF(e, MV_S_FACING) = 0.0F;
    if (CMD_VAR(e, 1) == 1) {   // the script's last step: the egg bursts
        CMD_VAR(e, 1)++;
        egg_burst(w, e);
    }
    roll_script_steps(e);
    roll_squash(e);
    if (!melee_anim_remaining(e)) {
        ys_roll_restore(w, e);
        melee_wait_enter(w, e, 0.0F);
    }
}
static void end_phys(World *w, Entity *e)
{
    melee_gr_deaccel(e, ATTR(w, e, ground_friction));
    melee_self_from_ground(w, e);
}
static void end_coll(World *w, Entity *e)
{
    if (ys_ground_run_off(w, e)) return;
    melee_to_air(e);
    roll_end(w, e, 1, MF_S_END, X(e)->anim_frame);
}
// ref: ftYs_SpecialAirSLanding_Anim: the air end
static void landing_anim(World *w, Entity *e)
{
    SF(e, MV_S_FACING) = 0.0F;
    SI(e, MV_S_COLL) = 0;
    roll_script_steps(e);
    roll_squash(e);
    if (!melee_anim_remaining(e)) {
        ys_roll_restore(w, e);
        f32 lag = DA(w, e, A_LAG);
        if (lag == 0.0F) melee_fall_enter(w, e);
        else melee_fallspecial_enter(w, e, 1, 0, true, 1.0F, lag);   // ftCo_80096900
    }
}
static void landing_iasa(World *w, Entity *e)
{
    (void)w;
    SI(e, MV_S_COLL) = 0;
}
static void landing_coll(World *w, Entity *e)
{
    SI(e, MV_S_COLL) = 0;
    if (!ys_air_landed(w, e)) return;
    melee_land_from_air(w, e);
    roll_end(w, e, 0, MF_S_END, X(e)->anim_frame);
}

#define STM(ms, name, sm, a, i, p, c) [(ms) - MS_COUNT] = { { name, ms, -1, a, i, p, c }, sm, YS_MOVE_S }
static const MeleeStateDef kRollStates[YS_MS_SELFCOUNT] = {
    STM(YS_MS_SSTART_0, "SpecialSStart", YS_SM_SSTART, start0_anim, NULL, start0_phys, start0_coll),
    STM(YS_MS_SLOOP_0, "SpecialSLoop_0", YS_SM_SLOOP_0, loop0_anim, loop0_iasa, loop0_phys, loop0_coll),
    STM(YS_MS_SLOOP_1, "SpecialSLoop_1", YS_SM_SLOOP_1, loop1_anim, loop1_iasa, loop1_phys, loop1_coll),
    STM(YS_MS_SEND, "SpecialSEnd", YS_SM_SEND, end_anim, NULL, end_phys, end_coll),
    STM(YS_MS_AIRSSTART_1, "SpecialAirSStart", YS_SM_AIRSSTART, start1_anim, NULL, fall_phys, start1_coll),
    STM(YS_MS_AIRSLOOP_2, "SpecialAirSLoop_2", YS_SM_AIRSLOOP_0, loop2_anim, air_loop_iasa, steer_phys, loop2_coll),
    STM(YS_MS_AIRSLOOP_3, "SpecialAirSLoop_3", YS_SM_AIRSLOOP_1, loop3_anim, air_loop_iasa, steer_phys, loop3_coll),
    STM(YS_MS_AIRSLANDING, "SpecialAirSLanding", YS_SM_AIRSEND, landing_anim, landing_iasa, fall_phys, landing_coll),
};
#undef STM

const MeleeStateDef *ys_roll_state_def(s32 msid)
{
    if (msid < YS_MS_SSTART_0 || msid > YS_MS_AIRSLANDING) return NULL;
    const MeleeStateDef *d = &kRollStates[msid - MS_COUNT];
    return d->base.name ? d : NULL;
}
