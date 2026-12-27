// melee_ft_jumps.c — the double jumps that aren't the common one (DESIGN §5 step 1, per fighter):
//   - Kirby's and Jigglypuff's multi-jump (can_multijump: five midair jumps, each its own state and
//     rising speed, from the table at the start of their special attributes, Fighter.x2D0;
//     ref: melee src/melee/ft/kinds/ftCommon/ftCo_JumpAerialF1.c);
//   - Yoshi's double jump (ftYs_JumpAerial_Enter: a rise by the animation, armor for the jump, a turn against the stick);
//   - Ness's, Peach's and Mewtwo's double jumps, whose rise is the animation's (TransN) and whose
//     JumpAerialF/B physics they set themselves (ref: ftCo_JumpAerial.c: ftNs_JumpAerial_Enter,
//     ftPe_JumpAerial_Enter, ftMt_JumpAerial_Enter, ftNs_JumpAerial_Phys_Cb, ftCo_JumpAerial_Phys_Cb).
// The fighters' rows (melee_ft_kirby.c, melee_ft_purin.c, melee_ft_ness.c, melee_ft_peach.c,
// melee_ft_mewtwo.c) point here.
#include "melee_env.h"
#include "melee_ft_jumps.h"
#include "melee_kirby.h"

#define X(e) melee_ext(e)
#define IN(e) (&melee_ext(e)->in)
#define LSX(e) (IN(e)->lstick[0][0])
#define LSY(e) (IN(e)->lstick[0][1])
#define FACING(e) ((f32)(e)->posture.facing)
#define SELF(e) ((e)->kin.ch[KIN_SELF])
#define SACC(e) ((e)->kin.ch[KIN_GAME1])
#define PAD_XY ((1u << 10) | (1u << 11))

// mv.co.jumpaerial (ref: ftCommon/types.h): x0 turn frames left, init_h_vel Ness's own drift
enum { MV_JA_TURN = 0x0, MV_JA_INIT_H_VEL = 0x4 };

// Fighter.x2D0: the multi-jump table (ref: ft/types.h Fighter_x2D0_t) at the start of the
// fighter's special attributes (ftKb_Init_OnLoad, ftPr_Init_OnLoad: x2D0 = dat_attrs).
static const u8 *multijump_table(const World *w, const Entity *e) { return melee_special_attr(w, e); }

// ref: ftCo_JumpAerial.c:ft_800CB6EC — a jump against the stick turns around over `frames`
// frames: TopN turns 180/frames degrees each frame, the facing flips halfway.
static void jump_turn(Entity *e, s32 frames)
{
    if (MV_I(e, MV_JA_TURN) == 0) return;
    MV_I(e, MV_JA_TURN) -= 1;
    e->pose.bone[0].r[1] += -((180.0F / (f32)frames) * 0.01745329252F);   // MTXDegToRad
    if (MV_I(e, MV_JA_TURN) == frames / 2) e->posture.facing = -e->posture.facing;
}

// --- the multi-jump (ref: ftCo_JumpAerialF1.c) ---------------------------------------------------------

// ref: ftCo_0D72.c:ftCo_800D72A0 — is the fighter in one of its multi-jump states? (Kirby's hat
// states are the second set, x30)
static bool in_multijump(const World *w, const Entity *e)
{
    const u8 *t = multijump_table(w, e);
    s32 n = Fighter_x2D0_t_x28(t);
    for (s32 i = 0; i < 2; i++) {   // both sets: the plain jumps and the "Met" ones (x2C, x30)
        s32 base = be_s32(t + Fighter_x2D0_t_x2C_OFF + 4 * i);
        if (base != -1 && base <= e->sm.id && e->sm.id < base + n) return true;
    }
    return false;
}

// ref: ftCo_JumpAerialF1.c:ftCo_800D74A4 — the next jump: its state is the jump's number, its
// rise the table's
static void multijump_enter(World *w, Entity *e)
{
    const u8 *t = multijump_table(w, e);
    CMD_VAR(e, 0) = 0;
    // ftCo_800D7268: Kirby's hat may pick the second set of states (x30)
    s32 base = be_s32(t + Fighter_x2D0_t_x2C_OFF + 4 * (melee_char(w, e)->base.kind == MELEE_FT_KIRBY ? melee_kb_jump_set(e) : 0));
    s32 n = e->fighter.jumps_used - 1;
    Vec3 vel = v3(LSX(e) * Fighter_x2D0_t_x8(t), Fighter_x2D0_t_x14(t, n), 0.0F);
    melee_jumpaerial_start(w, e, base + n, vel, false);
    s32 frames = Fighter_x2D0_t_x0(t);
    MV_I(e, MV_JA_TURN) = (LSX(e) * FACING(e) < -Fighter_x2D0_t_x4(t)) ? frames : 0;
    jump_turn(e, frames);
}

// ref: ftCo_JumpAerialF1.c:ftCo_800D730C. The first midair jump needs a fresh input; the later
// ones only need jump held (the stick up, unless tap jump is off, or X/Y), once the jump's script allows the next
// (cmd_vars[0]). The item branches (the screw attack, 0x9B) belong to items.
bool melee_multijump_gate(World *w, Entity *e, bool arg1)
{
    if (e->fighter.jumps_used == 1) {
        if (!melee_did_jump(w, e, arg1)) return false;
        melee_to_air(e);   // ftCommon_8007D5D4
        multijump_enter(w, e);
        return true;
    }
    bool can = e->fighter.jumps_used < ATTR(w, e, max_jumps);
    bool ready = !(in_multijump(w, e) && CMD_VAR(e, 0) == 0);
    bool held = (LSY(e) >= CD(w, tap_jump_threshold) && melee_tap_jump(w, e)) || (IN(e)->held[0] & PAD_XY);
    if (can && ready && held) {
        multijump_enter(w, e);
        return true;
    }
    return false;
}

// ref: ftCo_JumpAerialF1_Anim
void melee_multijump_anim(World *w, Entity *e)
{
    jump_turn(e, Fighter_x2D0_t_x0(multijump_table(w, e)));
    if (!melee_anim_remaining(e)) {
        if (e->fighter.jumps_used >= ATTR(w, e, max_jumps)) melee_fallaerial_enter(w, e);
        else melee_fall_enter(w, e);
    }
}

// ref: ftCo_JumpAerialF1_Phys -> ft_80084E1C: gravity, and a drift scaled by the table
void melee_multijump_phys(World *w, Entity *e)
{
    const u8 *t = multijump_table(w, e);
    melee_check_fall_fast(w, e);
    if (e->fighter.fastfall) SELF(e).y = -ATTR(w, e, fast_fall_velocity);
    else melee_fall_step(e, ATTR(w, e, gravity), ATTR(w, e, terminal_velocity));
    f32 drift = 0.0F, target = 0.0F;
    if (sm_absf(LSX(e)) >= CD(w, x258)) {
        drift = LSX(e) * (ATTR(w, e, air_drift_stick_mul) * Fighter_x2D0_t_xC(t));
        target = LSX(e) * (ATTR(w, e, air_drift_max) * Fighter_x2D0_t_x10(t));
    }
    melee_self_accel_to_vel(w, e, SELF(e).x, drift, target, ATTR(w, e, aerial_friction));
}

// ref: ftCo_JumpAerialF1_Coll -> ft_80082F28 (no platform callback: platforms are landed on; else
// a wall jump or a ledge)
void melee_multijump_coll(World *w, Entity *e)
{
    if (melee_env_air(w, e, X(e)->ledge_cooldown ? 0 : MELEE_AIR_LEDGE, true)) melee_land_cb(w, e);
    else if (!melee_walljump(w, e)) melee_cliff_catch(w, e);
}

// --- Ness's, Peach's and Mewtwo's double jumps --------------------------------------------------------

// ref: ftCo_JumpAerial.c:ftNs_JumpAerial_Enter (no velocity: the animation rises; the drift starts
// from the stick)
static void ness_enter(World *w, Entity *e)
{
    melee_to_air(e);
    CMD_VAR(e, 0) = 1;
    s32 msid = (LSX(e) * FACING(e)) > -CD(w, x78) ? MS_JUMPAERIALF : MS_JUMPAERIALB;
    melee_jumpaerial_start(w, e, msid, v3(0.0F, 0.0F, 0.0F), true);
    MV_F(e, MV_JA_INIT_H_VEL) = LSX(e) * ATTR(w, e, air_jump_h_multiplier);
}

// ref: ftCo_JumpAerial.c:ftPe_JumpAerial_Enter / ftMt_JumpAerial_Enter (the stick's drift, no rise)
static void rise_enter(World *w, Entity *e)
{
    melee_to_air(e);
    CMD_VAR(e, 0) = 1;
    s32 msid = (LSX(e) * FACING(e)) > -CD(w, x78) ? MS_JUMPAERIALF : MS_JUMPAERIALB;
    melee_jumpaerial_start(w, e, msid, v3(LSX(e) * ATTR(w, e, air_jump_h_multiplier), 0.0F, 0.0F), true);
}

// ref: ftCo_JumpAerial.c:ftYs_JumpAerial_Enter. ftYoshiAttributes: x0 the turn's frames, x4 the stick's reach (a stick
// back past it turns him), x8 the jump's armor (dmg.armor1, put back by the next motion change)
enum { A_YS_TURN_FRAMES = 0x0, A_YS_TURN_STICK = 0x4, A_YS_ARMOR = 0x8 };
static void yoshi_enter(World *w, Entity *e)
{
    const u8 *a = melee_special_attr(w, e);
    melee_to_air(e);
    CMD_VAR(e, 0) = 1;
    melee_jumpaerial_start(w, e, MS_JUMPAERIALF, v3(LSX(e) * ATTR(w, e, air_jump_h_multiplier), 0.0F, 0.0F), true);
    melee_ext(e)->h.armor1 = be_f32(a + A_YS_ARMOR);
    s32 frames = be_s32(a + A_YS_TURN_FRAMES);
    MV_I(e, MV_JA_TURN) = (LSX(e) * FACING(e)) < -be_f32(a + A_YS_TURN_STICK) ? frames : 0;
    jump_turn(e, frames);   // ft_800CB6EC (x0 turn frames, here and after each animation step)
}

bool melee_jump_aerial_yoshi(World *w, Entity *e, bool arg1)
{
    if (!melee_did_jump(w, e, arg1)) return false;
    yoshi_enter(w, e);
    return true;
}

// ref: ftCo_JumpAerial.c:ftYs_JumpAerial_Anim_Cb
static void yoshi_anim(World *w, Entity *e)
{
    melee_jumpaerial_anim(w, e);
    jump_turn(e, be_s32(melee_special_attr(w, e) + A_YS_TURN_FRAMES));
}

bool melee_jump_aerial_ness(World *w, Entity *e, bool arg1)
{
    if (!melee_did_jump(w, e, arg1)) return false;
    ness_enter(w, e);
    return true;
}

bool melee_jump_aerial_rise(World *w, Entity *e, bool arg1)
{
    if (!melee_did_jump(w, e, arg1)) return false;
    rise_enter(w, e);
    return true;
}

// ref: ft_084E.c:ft_800851D0 (the rise is TransN's; the bunny hood's multiplier belongs to items)
static void rise_from_anim(Entity *e) { SELF(e).y = X(e)->transn_off.y; }

// ref: ftCo_JumpAerial.c:ftNs_JumpAerial_Phys_Cb — Ness drifts his own speed, added to TransN's
static void ness_phys(World *w, Entity *e)
{
    f32 *hv = &MV_F(e, MV_JA_INIT_H_VEL);
    melee_drift_from(w, e, *hv);
    *hv += SACC(e).x;
    SACC(e).x = 0.0F;
    SELF(e).x = X(e)->transn_off.z * FACING(e) + *hv;
    rise_from_anim(e);
}

// ref: ftCo_JumpAerial.c:ftCo_JumpAerial_Phys_Cb (Peach, Mewtwo)
static void rise_phys(World *w, Entity *e)
{
    melee_drift(w, e);
    rise_from_anim(e);
}

const MeleeStateDef *melee_jumpaerial_override_ness(s32 msid)
{
    static const MeleeStateDef kF = { { "JumpAerialF", MS_JUMPAERIALF, -1, melee_jumpaerial_anim, melee_jumpaerial_interrupt, ness_phys,
                                        melee_coll_air }, 18, MOVE_DEFAULT };
    static const MeleeStateDef kB = { { "JumpAerialB", MS_JUMPAERIALB, -1, melee_jumpaerial_anim, melee_jumpaerial_interrupt, ness_phys,
                                        melee_coll_air }, 19, MOVE_DEFAULT };
    return msid == MS_JUMPAERIALF ? &kF : msid == MS_JUMPAERIALB ? &kB : NULL;
}

const MeleeStateDef *melee_jumpaerial_override_rise(s32 msid)
{
    static const MeleeStateDef kF = { { "JumpAerialF", MS_JUMPAERIALF, -1, melee_jumpaerial_anim, melee_jumpaerial_interrupt, rise_phys,
                                        melee_coll_air }, 18, MOVE_DEFAULT };
    static const MeleeStateDef kB = { { "JumpAerialB", MS_JUMPAERIALB, -1, melee_jumpaerial_anim, melee_jumpaerial_interrupt, rise_phys,
                                        melee_coll_air }, 19, MOVE_DEFAULT };
    return msid == MS_JUMPAERIALF ? &kF : msid == MS_JUMPAERIALB ? &kB : NULL;
}

const MeleeStateDef *melee_jumpaerial_override_yoshi(s32 msid)
{
    // (Yoshi only enters JumpAerialF; the B state is the common one)
    static const MeleeStateDef kF = { { "JumpAerialF", MS_JUMPAERIALF, -1, yoshi_anim, melee_jumpaerial_interrupt, rise_phys,
                                        melee_coll_air }, 18, MOVE_DEFAULT };
    return msid == MS_JUMPAERIALF ? &kF : NULL;
}
