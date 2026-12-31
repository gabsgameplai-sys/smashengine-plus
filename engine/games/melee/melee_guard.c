// melee_guard.c — Melee's shield, powershield, shield stun and break, and dodges (ref: melee
// src/melee/ft/kinds/ftCommon/ftCo_Guard.c, ftCo_ShieldBreak*.c, ftCo_Furafura.c, ftCo_Escape*.c).
//
// The guard states play no animation (Ft_MF_SkipAnim): the pose is the shield pose of
// ftData.x20->x0[2], blended in over GuardOn, and tilted by the stick through the Guard
// animation played on the animation skeleton at a frame taken from the stick's angle
// (ftCo_80091E78). The shield bubble is the shield joint's scale (inlineB0): it shrinks with the
// shield's health and grows with a light press.
#include <stdio.h>

#include "sm_param.h"
#include "melee_effect.h"
#include "melee_env.h"
#include "melee_game.h"
#include "melee_item.h"
#include "melee_math.h"
#include "melee_sound.h"
#include "melee_ft_yoshi.h"
#include "melee_specials.h"

#define H(e) (&melee_ext(e)->h)
#define CH(e) (&melee_cext(e)->h)
#define IN(e) (&melee_ext((Entity *)(e))->in)
#define LSX(e) (IN(e)->lstick[0][0])
#define LSY(e) (IN(e)->lstick[0][1])
#define FACING(e) ((f32)(e)->posture.facing)
#define GRV(e) ((e)->kin.ch[KIN_SELF_GROUND].x)
#define SELF(e) ((e)->kin.ch[KIN_SELF])
#define PAD_A (1u << 8)
#define PAD_B (1u << 9)
#define PAD_X (1u << 10)
#define PAD_Y (1u << 11)
#define PAD_R (1u << 5)
#define PAD_L (1u << 6)
#define PAD_LR (1u << 31)

// ftCo_SM_* (the common animation of each)
enum { SM_GUARDON = 37, SM_GUARD = 38, SM_GUARDOFF = 39, SM_GUARDDAMAGE = 40, SM_ESCAPEN = 41, SM_ESCAPEF = 42,
       SM_ESCAPEB = 43, SM_ESCAPEAIR = 44, SM_FURAFURA = 205, SM_SHIELDBREAKFLY = 286, SM_SHIELDBREAKFALL = 287,
       SM_SHIELDBREAKDOWNU = 288, SM_SHIELDBREAKDOWND = 289, SM_SHIELDBREAKSTANDU = 290, SM_SHIELDBREAKSTANDD = 291 };

// mv.co.guard (ftCommon/types.h)
#define G_FRAME(e) MV_F(e, 0x0)      // x0: frames in the guard
#define G_STICK(e) MV_F(e, 0x4)      // x4: the stick's smoothed tilt
#define G_ANGLE(e) MV_F(e, 0x8)      // x8: the tilt's angle + 10 (a frame of the Guard animation)
#define G_RELEASED(e) MV_I(e, 0xC)   // xC: the shield button was let go
#define G_MIN(e) MV_F(e, 0x10)       // x10: frames before a release is honoured
#define G_REFLECT(e) MV_F(e, 0x14)   // x14: powershield reflector frames
#define G_PS(e) MV_F(e, 0x18)        // x18: powershield window frames
#define G_OOS(e) MV_I(e, 0x1C)       // x1C: frames the GuardOff allows out-of-shield options
#define G_X20(e) MV_I(e, 0x20)
#define G_X24(e) MV_I(e, 0x24)
#define G_PREV_LS(e) MV_F(e, 0x2C)   // x2C: the last light-shield amount

// --- the shield -------------------------------------------------------------------------------------

// ref: ftCo_Guard.c inlineB0 (Yoshi's egg keeps its size: his guard is his own)
f32 melee_shield_scale(const World *w, const Entity *e)
{
    if (melee_char(w, e)->base.kind == MELEE_FT_YOSHI) return ATTR(w, e, initial_shield_size);   // inlineB0: Yoshi's egg keeps its size
    const MeleeHit *h = CH(e);
    f32 n1 = (e->hit.shield.health / CD(w, x260_startShieldHealth)) * (h->lightshield * (CD(w, x2D8) - CD(w, x2D4)) + CD(w, x2D4));
    f32 n2 = 1.0F - CD(w, x264);
    f32 n3 = n2 * n1 + CD(w, x264);
    return n3 * ATTR(w, e, initial_shield_size);
}

// ref: ftCo_80091D58: the shield joint scaled to the bubble
static void shield_scale(World *w, Entity *e)
{
    s32 j = melee_char(w, e)->shield_joint;
    f32 v = melee_shield_scale(w, e);
    if (j >= 0) e->pose.bone[j].s = v3(v, v, v);
}

// ref: ftCo_80092450 (ftColl_8007B1B8 with the shield joint, size 1, and ftCo_80092E50)
static void shield_on(Entity *e)
{
    MeleeHit *h = H(e);
    melee_shield_set(e, -1, v3(0.0F, 0.0F, 0.0F), 1.0F, MCB_GUARD_SHIELD_HIT);   // the shield joint, size 1
    h->shield_drain = 1;       // x221A_b7
    e->hit.shield.active = 1;
}

// The light-shield amount from the analog trigger (the last one when under the dead zone).
static f32 lightshield_of(const World *w, const Entity *e, f32 prev)
{
    f32 dz = CD(w, analog_shoulder_deadzone);
    f32 ls = (IN(e)->trigger[0] - dz) / (1.0F - dz);
    return ls < 0.0F ? prev : ls;
}

// ref: ftCo_80091BC4: the stick's tilt of the shield, smoothed
static void stick_update(World *w, Entity *e)
{
    f32 rad = melee_atan2f(LSY(e), LSX(e) * FACING(e));   // lb_8000D008
    if (rad < 0.0F) rad += 2.0F * (f32)MELEE_PI;
    f32 deg = rad * (f32)(180.0 / MELEE_PI);               // MTXRadToDeg
    if (deg < 0.0F) deg = 0.0F;
    if (deg > 359.0F) deg = 359.0F;
    f32 guard = G_ANGLE(e) - 10.0F;
    f32 d = deg - guard;
    if (d > 180.0F) d -= 360.0F;
    else if (d < -180.0F) d += 360.0F;
    f32 sm = d * CD(w, x44C) + guard;
    if (sm > 360.0F) guard = sm - 360.0F;
    else {
        guard = sm;
        if (guard < 0.0F) guard += 360.0F;
    }
    G_ANGLE(e) = 10.0F + guard;
    f32 mag = melee_sqrtf(LSX(e) * LSX(e) + LSY(e) * LSY(e));
    if (mag > 1.0F) mag = 1.0F;
    G_STICK(e) += CD(w, x44C) * (mag - G_STICK(e));
}

// ref: ftCo_80091E78: the shield pose, `wt` of the way in
static void guard_pose(World *w, Entity *e, f32 wt)
{
    MeleeHit *h = H(e);
    if (!h->ps_reflect && !h->shield_on) return;
    const MeleeChar *c = melee_char(w, e);
    stick_update(w, e);
    u16 first = c->guard_pose_first, n = c->guard_pose_n;
    if (G_STICK(e) != 0.0F) {
        // the Guard animation at the tilt's angle on the animation skeleton, eased from the
        // straight pose by the tilt
        melee_anim_target(w, e, SM_GUARD, G_ANGLE(e), 0.0F);
        melee_target_apply(w, e);
        if (G_STICK(e) < 1.0F && n)
            mskel_blend_pose(&c->si, e->pose.target, first, n, c->guard_t, c->guard_r, c->guard_s, 1.0F - G_STICK(e),
                             G_STICK(e));
        melee_blend_target(w, e, wt, false);
    } else if (n) {
        if (wt < 1.0F) mskel_blend_pose(&c->si, e->pose.bone, first, n, c->guard_t, c->guard_r, c->guard_s, wt, 1.0F - wt);
        else mskel_set_pose(&c->si, e->pose.bone, first, n, c->guard_t, c->guard_r, c->guard_s);
    }
    shield_scale(w, e);
    // inlineD0: the bubble's transparency (presentation)
}

// ref: ftCo_800921DC: a new guard
static void guard_setup(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    melee_gfx_shield(w, e, 0x417, melee_char(w, e)->shield_joint);   // 1047 (x2219_b0: ends at a motion change)
    G_RELEASED(e) = 0;
    G_FRAME(e) = 0.0F;
    G_MIN(e) = CD(w, x268);
    G_ANGLE(e) = 10.0F;
    G_STICK(e) = 0.0F;
    G_PREV_LS(e) = 0.0F;
    h->lightshield = lightshield_of(w, e, G_PREV_LS(e));
    G_X20(e) = G_X24(e) = 0;
    s32 j = melee_char(w, e)->shield_joint;
    if (j >= 0) e->pose.bone[j].t = v3(0.0F, 0.0F, 0.0F);
    guard_pose(w, e, 0.0F);
    melee_sfx_play(w, e, 110, 127, 64);
}

// ref: ftCo_800925A4: the shield's upkeep; true if it broke
static bool guard_drain(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    if (!h->shield_on) return false;
    G_PREV_LS(e) = h->lightshield;
    h->lightshield = lightshield_of(w, e, G_PREV_LS(e));
    e->hit.shield.health -= CD(w, x278) * ((h->lightshield * (CD(w, x2F0) - CD(w, x2EC))) + CD(w, x2EC));
    if (e->hit.shield.health < 0.0F) {
        e->hit.shield.health = 0.0F;
        h->shield_drain = 0;
        h->shield_on = 0;
        e->hit.shield.active = 0;
        melee_shieldbreak_enter(w, e);
        melee_sfx_play(w, e, 129, 127, 64);
        return true;
    }
    if (G_MIN(e) > 0.0F) {
        G_MIN(e) -= 1.0F;
        if (G_MIN(e) < 0.0F) G_MIN(e) = 0.0F;
    }
    return false;
}

// ref: ftCo_8009370C: the powershield's reflector on the shield joint, as strong as the shield.
// Its reflect_hit_cb (ftCo_80093790) is effects and a sound only.
static void ps_reflect_create(World *w, Entity *e)
{
    MeleeReflectDesc d;
    memset(&d, 0, sizeof d);
    d.joint = melee_char(w, e)->shield_joint;
    d.max_damage = (s32)e->hit.shield.health;
    d.size = CD(w, x2A8);
    d.damage_mul = CD(w, x2AC);
    d.speed_mul = CD(w, x2B0);
    d.behavior = 1;
    melee_reflect_create(w, e, &d, MCB_NONE);
}

// ref: ftCo_80093BC0: the powershield's reflector and window run out
static void ps_timers(Entity *e)
{
    MeleeHit *h = H(e);
    if (h->ps_start) h->ps_start = 0;
    if (h->ps_reflect) {
        G_REFLECT(e) -= 1.0F;
        if (G_REFLECT(e) < 0.0F) {
            h->ps_reflect = 0;
            e->hit.reflect.mode = 0;
            shield_on(e);
        }
    }
    if (h->ps_window) {
        G_PS(e) -= 1.0F;
        if (G_PS(e) < 0.0F) h->ps_window = 0;
    }
}

// --- entries ---------------------------------------------------------------------------------------

static f32 guardon_frames(World *w, Entity *e) { return melee_action_length(w, melee_char(w, e), SM_GUARDON); }  // x2E8

// ref: ftCo_800924C0
static void guardon_enter(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    melee_change_motion(w, e, MS_GUARDON, MF_SKIP_ANIM, 0.0F, 1.0F, 0.0F);
    melee_anim_step(w, e);
    h->ps_start = h->ps_reflect = h->ps_window = 0;
    G_OOS(e) = 0;
    G_REFLECT(e) = G_PS(e) = 0.0F;
    shield_on(e);
    guard_setup(w, e);
}

// ref: ftCo_80093A50 (the press that powershields)
static void guardreflect_enter(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    melee_change_motion(w, e, MS_GUARDREFLECT, MF_SKIP_ANIM, 0.0F, 1.0F, 0.0F);
    melee_anim_step(w, e);
    IN(e)->timer_trig = 0xFE;
    h->ps_start = h->ps_reflect = h->ps_window = 1;
    G_OOS(e) = 0;
    G_REFLECT(e) = CD(w, x2A4);
    G_PS(e) = CD(w, x2B4);
    shield_on(e);
    ps_reflect_create(w, e);   // ftCo_8009370C
    guard_setup(w, e);
}

// ref: ftCo_80092908
static void guard_enter(World *w, Entity *e)
{
    melee_change_motion(w, e, MS_GUARD, MF_SKIP_ANIM, 0.0F, 1.0F, 0.0F);
    melee_gfx_shield(w, e, 0x418, melee_char(w, e)->shield_joint);   // 1048
    shield_on(e);
    guard_pose(w, e, 1.0F);
}

// ref: ftCo_80092C54
static void guardoff_enter(World *w, Entity *e)
{
    melee_change_motion(w, e, MS_GUARDOFF, MF_NONE, 0.0F, 1.0F, 0.0F);
    melee_sfx_play(w, e, 127, 127, 64);
}

static bool is_yoshi(const World *w, const Entity *e) { return melee_char(w, e)->base.kind == MELEE_FT_YOSHI; }
static void yoshi_guardon_enter(World *w, Entity *e);
static void yoshi_guardreflect_enter(World *w, Entity *e);

// ref: ftCo_80091A4C (Wait, Walk, Turn, Squat, Landing, Run, ...): a press in the window
// powershields, a held shield button guards
bool melee_gate_guard(World *w, Entity *e)
{
    const MeleeInput *in = IN(e);
    bool yo = is_yoshi(w, e);
    if ((in->pressed & (PAD_R | PAD_L)) && (s32)in->timer_trig < CD(w, powershield_input_window)) {
        if (yo) yoshi_guardreflect_enter(w, e);
        else guardreflect_enter(w, e);
        return true;
    }
    if ((in->held[0] & PAD_LR) && e->hit.shield.health != 0.0F) {
        if (yo) yoshi_guardon_enter(w, e);
        else guardon_enter(w, e);
        return true;
    }
    return false;
}

// --- dodges (ref: ftCo_Escape.c) -----------------------------------------------------------------

static void yoshi_escape_extra(World *w, Entity *e, s32 msid);
// ref: ftCo_80099314 (Samus's bomb and Yoshi's egg rolls are their own)
// mv.co.escape.x0 (= itemthrow4.unk_timer): the frames the roll may still throw a held item (the glide toss)
enum { MV_ESCAPE_THROW_TIMER = 0x0 };

static void escape_enter_timer(World *w, Entity *e, s32 msid, s32 throw_timer)
{
    H(e)->throw_flags = 0;
    melee_change_motion(w, e, msid, MF_NONE, 0.0F, 1.0F, 0.0F);
    melee_anim_step(w, e);
    MV_I(e, MV_ESCAPE_THROW_TIMER) = throw_timer;
    melee_ext(e)->no_push = 1;   // x221D_b5: the others don't push a dodging fighter (ftCommon_8007EBAC: the stats')
    if (melee_char(w, e)->base.kind == MELEE_FT_YOSHI) yoshi_escape_extra(w, e, msid);
}

static void escape_enter(World *w, Entity *e, s32 msid) { escape_enter_timer(w, e, msid, 0); }

// ref: ftCo_8009917C: the main stick smashed sideways rolls; else the C-stick held sideways to x31C (ftCo_800DF8B0: no timer,
// so a C-stick held through a roll rolls again from the next shield; claim melee.input.cstick-oos-roll). Every caller (the
// shield states, Yoshi's, the charging neutral specials of Samus, Donkey Kong and Mewtwo) takes both, as in the game.
bool melee_gate_roll(World *w, Entity *e)
{
    f32 x;
    if (sm_absf(LSX(e)) >= CD(w, x31C) && (s32)IN(e)->timer_lx < CD(w, x320)) x = LSX(e);
    else if (sm_absf(IN(e)->cstick[0][0]) >= CD(w, x31C)) x = IN(e)->cstick[0][0];
    else return false;
    escape_enter_timer(w, e, x * FACING(e) >= 0.0F ? MS_ESCAPEF : MS_ESCAPEB, CD(w, x324));
    return true;
}

// ref: ftCo_80099264 (the dash's first frames: a held shield button rolls forward; no glide-toss window)
bool melee_gate_roll_held(World *w, Entity *e)
{
    if (!(IN(e)->held[0] & PAD_LR)) return false;
    escape_enter_timer(w, e, MS_ESCAPEF, 0);
    return true;
}

// ref: ftCo_Escape_IASA -> ftCo_8009563C: the glide toss. While the timer the roll began with (x324 from a stick roll) runs,
// A (ftCo_80094E54) throws the held item as the forward / back smash throw; each frame without it counts the timer down.
static void escape_interrupt(World *w, Entity *e)
{
    s32 *t = &MV_I(e, MV_ESCAPE_THROW_TIMER);
    if (*t != 0 && melee_held_a_throw4(w, e, e->sm.id != MS_ESCAPEF)) return;
    if (*t != 0) --*t;
}

// ref: ftCo_8009980C: the main stick smashed down spot-dodges; else the C-stick held down to x314 (ftCo_800DF8E8: no timer;
// claim melee.input.cstick-oos-spotdodge). Only the shield states call it (the shield-held spot dodge from Wait and the
// like, ftCo_80099794, reads the main stick alone).
static bool gate_spotdodge(World *w, Entity *e)
{
    if (!(LSY(e) <= CD(w, x314) && (s32)IN(e)->timer_ly < CD(w, x318)) && !(IN(e)->cstick[0][1] <= CD(w, x314)))
        return false;
    if (melee_ucf_no_spotdodge(w, e)) return false;   // UCF 0.84: the Axe / Sung shield drop (a C-stick down passes it)
    escape_enter(w, e, MS_ESCAPEN);
    return true;
}

// ref: ftCo_80099794 (Wait, Walk, ...: holding the shield and smashing down)
bool melee_gate_escape(World *w, Entity *e)
{
    if (!(IN(e)->held[0] & PAD_LR)) return false;
    if (!(LSY(e) <= CD(w, x314) && (s32)IN(e)->timer_ly < CD(w, x318))) return false;
    if (melee_ucf_no_spotdodge(w, e)) return false;   // UCF 0.84: the Axe / Sung shield drop
    escape_enter(w, e, MS_ESCAPEN);
    return true;
}

// --- the air dodge (ref: ftCo_EscapeAir.c) ---------------------------------------------------------

// mv.co.escapeair
#define EA_TIMER(e) MV_I(e, 0x0)     // x0: frames the held-item throw / item catch stays open
enum { EA_SELF_VEL = 0x4 };          // x4: the velocity before the dodge (Vec3)

// ref: ftCo_80099A9C (the rumble, ftCommon_8007EBAC, is not the sim's).
// rule.airdodge.mode 1 (research/rules/knobs.md): Brawl's air dodge in place: no push of its own, the drift and fall go on (the air's
// physics), it ends in Fall and lands as a plain landing (no helplessness, no wavedash). Melee's own is mode 2 (and the sentinel 0).
static bool brawl_style_dodge(const World *w) { return sm_rule_i(SM_P_RULE_AIRDODGE_MODE, SM_PARAM_GAME_MELEE, (u32)w->tick, 0) == 1; }

static void escapeair_enter(World *w, Entity *e, s32 timer)
{
    melee_gate_item_catch_open(w, e);   // ftCo_800D705C: R or L with A opens the catch window
    Vec3 prev = SELF(e);
    f32 sx = LSX(e), sy = LSY(e);
    if (brawl_style_dodge(w)) {
        // (the velocity stays as it was)
    } else if (sm_absf(sx) < CD(w, escapeair_deadzone_x) && sm_absf(sy) < CD(w, escapeair_deadzone_y)) {
        SELF(e).x = SELF(e).y = 0.0F;
    } else {
        f32 a = melee_atan2f(sy, sx);   // ftCommon_8007D9D4
        SELF(e).x = CD(w, escapeair_force) * melee_cosf(a);
        SELF(e).y = CD(w, escapeair_force) * melee_sinf(a);
    }
    CMD_VAR(e, 0) = 0;
    melee_change_motion(w, e, MS_ESCAPEAIR, MF_NONE, 0.0F, 1.0F, 0.0F);
    EA_TIMER(e) = timer;
    MV_F(e, EA_SELF_VEL) = prev.x;
    MV_F(e, EA_SELF_VEL + 4) = prev.y;
    MV_F(e, EA_SELF_VEL + 8) = prev.z;
    melee_anim_step(w, e);   // ftAnim_8006EBA4
}

// ref: ftCo_80099A58: a press of L or R in the air
bool melee_gate_escape_air(World *w, Entity *e)
{
    if (!(IN(e)->pressed & (PAD_R | PAD_L))) return false;
    escapeair_enter(w, e, CD(w, x334));
    return true;
}

static void escapeair_anim(World *w, Entity *e)
{
    if (melee_anim_remaining(e)) return;
    if (brawl_style_dodge(w)) melee_fall_enter(w, e);
    else melee_fallspecial_enter(w, e, true, true, false, CD(w, x340), CD(w, x344));   // ftCo_80096900(gobj, 1, 1, false, x340, x344)
}

// ref: ftCo_EscapeAir_IASA: while the timer runs, a held item may be thrown (ftCo_80095328, not simulated
// here) and an item caught (the window, ftCo_800D705C); then Link's and Samus's tether (ftCo_800C3B10, not
// implemented).
static void escapeair_interrupt(World *w, Entity *e)
{
    if (EA_TIMER(e) != 0) {
        melee_gate_item_catch_open(w, e);   // ftCo_800D705C
        EA_TIMER(e)--;
    }
    const MeleeSpecials *sp = melee_specials(w, e);
    if (sp && sp->air_gate && sp->air_gate(w, e)) SELF(e).x *= 0.1F;   // ftCo_800C3B10: the dodge's drift all but gone
}

// ref: ftCo_EscapeAir_Phys: the dodge's speed decays until the script says otherwise
static void escapeair_phys(World *w, Entity *e)
{
    if (!CMD_VAR(e, 0) && !brawl_style_dodge(w)) {
        SELF(e).x *= CD(w, escapeair_decay);
        SELF(e).y *= CD(w, escapeair_decay);
    } else {
        melee_phys_air(w, e);   // ft_80084DB0
    }
}

// ref: ftCo_EscapeAir_Coll -> ft_80082C74(ftCo_80099D70): landing is a special landing
static void escapeair_coll(World *w, Entity *e)
{
    if (melee_env_air(w, e, 0, true)) {
        if (brawl_style_dodge(w)) melee_landing_enter(w, e);
        else melee_landingfallspecial_enter(w, e, false, CD(w, x344));
    }
}

static void escape_anim(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    if (h->throw_flags & (1 << 3)) {   // ftCheckThrowB3: the roll turns the fighter around
        h->throw_flags &= ~(1 << 3);
        e->posture.facing = -e->posture.facing;
    }
    if (!melee_anim_remaining(e)) {
        GRV(e) = 0.0F;
        melee_wait_enter(w, e, 0.0F);
    }
}

// ref: ft_084E.c:ft_80085004 (root motion against the facing the state began with)
static void escape_phys(World *w, Entity *e)
{
    MeleeExt *x = melee_ext(e);
    if (x->anim_flags & (1u << 31)) e->kin.ch[KIN_GAME2].x = x->transn_off.z * (f32)x->facing_prev - GRV(e);
    else melee_gr_deaccel(e, ATTR(w, e, ground_friction));
    melee_self_from_ground(w, e);
}

// ref: ft_081B.c:ft_80084104 (stop at edges; fall if the floor goes)
static void coll_stop(World *w, Entity *e)
{
    if (!melee_env_ground(w, e, MELEE_GROUND_STOP, 5)) melee_fall_enter(w, e);
}

// ref: ft_081B.c:ft_800845B4 (run off edges into Fall; the ledge slip is the ledge aspect's)
static void coll_runoff(World *w, Entity *e)
{
    if (!melee_env_ground(w, e, MELEE_GROUND_RUN_OFF, 5)) melee_fall_enter(w, e);
}

// ref: ft_081B.c:ft_80083F88 (as coll_runoff; no ledge slip)
static void coll_runoff_plain(World *w, Entity *e) { coll_runoff(w, e); }

static void escapen_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) melee_wait_enter(w, e, 0.0F);
}

// --- the guard states ------------------------------------------------------------------------------

// ref: inlineC0: a release (or no shield left) lowers the guard
static bool guard_release(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    if (!(IN(e)->held[0] & PAD_LR)) G_RELEASED(e) = 1;   // ftCo_80092BCC
    if ((G_RELEASED(e) && G_MIN(e) == 0.0F) || (!h->shield_on && !h->ps_reflect)) {
        guardoff_enter(w, e);   // ftCo_80092BE8
        return true;
    }
    if (G_OOS(e) != 0) G_OOS(e)--;
    return false;
}

// ref: ftCo_80093694: pressing again early in GuardOn powershields
static bool gate_repress(World *w, Entity *e)
{
    const MeleeInput *in = IN(e);
    if (G_FRAME(e) < (f32)CD(w, powershield_input_window) && (in->pressed & (PAD_R | PAD_L)) &&
        (s32)in->timer_trig < CD(w, powershield_input_window)) {
        // ftCo_8009388C: from the current frame, keeping the guard's pose
        MeleeHit *h = H(e);
        melee_change_motion(w, e, MS_GUARDREFLECT, MF_SKIP_ANIM | MF_KEEP_GFX, melee_ext(e)->anim_frame, 1.0F, 0.0F);
        IN(e)->timer_trig = 0xFE;
        h->shield_drain = 0;
        h->shield_on = 0;
        e->hit.shield.active = 0;
        h->ps_start = h->ps_reflect = h->ps_window = 1;
        G_OOS(e) = 0;
        G_REFLECT(e) = CD(w, x2A4);
        G_PS(e) = CD(w, x2B4);
        ps_reflect_create(w, e);   // ftCo_8009370C
        return true;
    }
    return false;
}

// Guard's options: item throw (ftCo_8009515C), the spot dodge, the rolls, the grab
// (ftCo_800D8B9C in GuardOn and GuardReflect, then ftCo_Catch_CheckInput), the jump (ftCo_800CB024, the C-stick's
// too), the drop.
static bool guard_options(World *w, Entity *e, bool on)
{
    if (gate_spotdodge(w, e) || melee_gate_roll(w, e)) return true;
    if (on && melee_gate_catch_guard(w, e)) return true;
    if (melee_gate_catch(w, e)) return true;
    if (melee_gate_jump_oos(w, e)) return true;
    return melee_gate_pass(w, e);
}

static void guardon_anim(World *w, Entity *e)
{
    G_FRAME(e) += 1.0F;
    if (guard_drain(w, e)) return;
    f32 n = guardon_frames(w, e);
    if (G_FRAME(e) >= n) guard_enter(w, e);
    else guard_pose(w, e, G_FRAME(e) / n);
}

static void guardon_interrupt(World *w, Entity *e)
{
    if (guard_release(w, e)) return;
    if (gate_repress(w, e)) return;
    guard_options(w, e, true);
}

// ref: ftCo_GuardOn_Phys: friction (and the shield's lazy position, see melee_hit.c)
static void guard_phys(World *w, Entity *e) { melee_phys_ground_friction(w, e); }

static void guard_anim(World *w, Entity *e)
{
    G_FRAME(e) += 1.0F;
    if (!guard_drain(w, e)) guard_pose(w, e, 1.0F);
}

static void guard_interrupt(World *w, Entity *e)
{
    if (guard_release(w, e)) return;
    guard_options(w, e, false);
}

static void guardreflect_anim(World *w, Entity *e)
{
    ps_timers(e);
    guardon_anim(w, e);
}

static void guardreflect_interrupt(World *w, Entity *e)
{
    if (guard_release(w, e)) return;
    guard_options(w, e, true);
}

static void guardoff_anim(World *w, Entity *e)
{
    G_FRAME(e) += 1.0F;
    if (!melee_anim_remaining(e)) melee_wait_enter(w, e, 0.0F);
}

// ref: ftCo_GuardOff_IASA: after a powershield (x1C) the attacks and the grab come out of the
// shield; otherwise, and when none did, the spot dodge and the jump
static void guardoff_interrupt(World *w, Entity *e)
{
    if (G_OOS(e) != 0 &&
        (melee_gate_special_s(w, e) || melee_gate_special_hi(w, e) || melee_gate_special_n(w, e) ||
         melee_gate_special_lw(w, e) || melee_gate_catch(w, e) || melee_gate_attack_s4(w, e) ||
         melee_gate_attack_hi4(w, e) || melee_gate_attack_lw4(w, e) || melee_gate_attack_s3(w, e) ||
         melee_gate_attack_hi3(w, e) || melee_gate_attack_lw3(w, e) || melee_gate_attack1(w, e)))
        return;
    if (gate_spotdodge(w, e)) return;
    melee_gate_jump_oos(w, e);
}

// ref: ftCo_80092F2C: the shield took a hit (arg `cape`: the hit's element is 10)
static void guardsetoff_enter(World *w, Entity *e, bool cape)
{
    MeleeHit *h = H(e);
    melee_change_motion(w, e, MS_GUARDSETOFF, MF_NONE, 0.0F, 1.0F, 0.0F);
    if (!h->ps_window) melee_gfx_shield(w, e, 0x419, melee_char(w, e)->shield_joint);   // 1049 (x221C_b2)
    h->cb_hitlag = MCB_GUARD_HITLAG;
    IN(e)->timer_lx = (u8)-2;
    h->cb_post_hitlag = MCB_GUARD_EXIT_HITLAG;
    f32 f = (CD(w, x28C) * ((f32)h->shield_hit * (1.0F - ((h->lightshield * (CD(w, x2E8) - CD(w, x2E4))) + CD(w, x2E4))))) +
            CD(w, x290);
    // rule.shield.stun_mode 1 (research/rules/knobs.md): Brawl's shieldstun, (int)(IC 3243 + IC 3242 x (1 - IC 3249) x damage) frames with
    // Brawl's shipped 2, 1.15 and 0.7 (brawl_guard.c; claim melee.rule.shieldstun-brawl); the push stays Melee's (from f)
    f32 stun = f;
    if (sm_rule_i(SM_P_RULE_SHIELD_STUN_MODE, SM_PARAM_GAME_MELEE, (u32)w->tick, 0) == 1) stun = (f32)(s32)(2.0F + 1.15F * ((f32)h->shield_hit * 0.3F));
    melee_set_anim_rate(e, (0.1F + melee_anim_end(e)) / stun);
    if (!cape) {
        f32 v = f * CD(w, x294);
        if (!h->ps_window) v *= CD(w, x2BC);
        if (v > CD(w, x298)) v = CD(w, x298);
        GRV(e) = h->shield_hit_dir < 0.0F ? v : -v;
    }
    shield_on(e);
    shield_scale(w, e);
}

static void yoshi_guarddamage_enter(World *w, Entity *e, bool cape);

void melee_guard_on_shield_hit(World *w, Entity *e)
{
    // ref: ftCo_80092E50 (element 10's follow-up, ftCo_800C36DC, is an item's)
    bool cape = H(e)->shield_element == 10;
    if (melee_char(w, e)->base.kind == MELEE_FT_YOSHI) yoshi_guarddamage_enter(w, e, cape);
    else guardsetoff_enter(w, e, cape);
}

static void guardsetoff_anim(World *w, Entity *e)
{
    ps_timers(e);
    if (!melee_anim_remaining(e)) {
        if (G_RELEASED(e)) guardoff_enter(w, e);
        else guard_enter(w, e);
    } else {
        shield_scale(w, e);
    }
}

static void guardsetoff_coll(World *w, Entity *e)
{
    if (!H(e)->allow_sdi) coll_runoff(w, e);
    else coll_stop(w, e);
}

// ref: ftCo_80093240: shield SDI along the floor
void melee_guard_on_every_hitlag(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    if (!h->allow_sdi || e->situation != SM_GROUND) return;
    if (sm_absf(LSX(e)) >= CD(w, sdi_min_stick_mag) &&
        ((s32)IN(e)->timer_lx < CD(w, sdi_stick_window) || (melee_ucf_on(w, e) && melee_ucf_sdi(w, e, true)))) {   // (UCF 0.84: frame 1)
        f32 scl = CD(w, x4C0) * (LSX(e) * CD(w, sdi_pos_scale));
        e->posture.pos.x += e->coll.floor_normal.y * scl;
        e->posture.pos.y += -e->coll.floor_normal.x * scl;
        IN(e)->timer_lx = 254;
    }
}

// ref: ftCo_800932DC: shield ASDI along the floor
void melee_guard_on_exit_hitlag(World *w, Entity *e)
{
    if (e->situation != SM_GROUND) return;
    if (sm_absf(LSX(e)) >= CD(w, sdi_min_stick_mag)) {
        f32 scl = CD(w, x4C0) * (LSX(e) * CD(w, x4BC));
        e->posture.pos.x += e->coll.floor_normal.y * scl;
        e->posture.pos.y += -e->coll.floor_normal.x * scl;
    }
}

// --- shield break (ref: ftCo_ShieldBreak*.c, ftCo_Furafura.c) -------------------------------------

// ref: ftCo_ShieldBreakFly.c:ftCo_80098B20
void melee_shieldbreak_enter(World *w, Entity *e)
{
    melee_to_air(e);   // ftCommon_8007D5D4
    melee_change_motion(w, e, MS_SHIELDBREAKFLY, 1u << 6, 0.0F, 1.0F, 0.0F);
    melee_anim_step(w, e);
    SELF(e).x = 0.0F;
    SELF(e).y = ATTR(w, e, shield_break_initial_velocity);
    if (melee_char(w, e)->base.kind == MELEE_FT_PURIN) H(e)->top_ko = 1;   // x2222_b3: Jigglypuff's flight past the top is a KO
    melee_sfx_play(w, e, 130, 127, 64);   // the shield's shatter
    // ftColl_8007B62C(gobj, 2): the body intangible until the stand
    e->hit.body.state = SM_HURT_INTANGIBLE;
}

static void shieldbreak_land(World *w, Entity *e);

static void shieldbreakfly_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) {
        // ref: ftCo_80098D90
        melee_change_motion(w, e, MS_SHIELDBREAKFALL, MF_KEEP_HIT_STATUS | MF_SKIP_MODEL | (1u << 6) | MF_SKIP_MAT_ANIM, 0.0F,
                            1.0F, 0.0F);
        f32 max = ATTR(w, e, air_drift_max);   // ftCommon_ClampAirDrift
        if (SELF(e).x < -max) SELF(e).x = -max;
        else if (SELF(e).x > max) SELF(e).x = max;
    }
}

// ref: ft_081B.c:ft_80082C74(gobj, ftCo_80098E3C)
static void shieldbreak_air_coll(World *w, Entity *e)
{
    if (melee_env_air(w, e, 0, true)) shieldbreak_land(w, e);
}

// ref: ftCo_ShieldBreakDown.c:ftCo_80098E3C
static void shieldbreak_land(World *w, Entity *e)
{
    if (e->situation == SM_AIR) melee_land_from_air(w, e);   // ftCommon_8007D7FC
    s32 hip = melee_part_joint(w, e, FTPART_HIPN);
    bool up = false;
    if (hip >= 0) {
        MeleeMtx m;
        melee_joint_mtx(w, e, hip, &m);
        up = m.m[1][1] > 0.0F;   // ftCo_80097570 (x2226_b0 is Kirby's and Purin's)
    }
    melee_change_motion(w, e, up ? MS_SHIELDBREAKDOWNU : MS_SHIELDBREAKDOWND,
                        MF_KEEP_HIT_STATUS | MF_SKIP_MODEL | MF_SKIP_MAT_ANIM, 0.0F, 1.0F, 0.0F);
    // ftCo_800978D4: the landing's dust (presentation) and its thud
    melee_sfx_bound(w, e);
}

static void shieldbreakdown_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) {
        // ref: ftCo_80098F3C
        melee_change_motion(w, e, e->sm.id == MS_SHIELDBREAKDOWNU ? MS_SHIELDBREAKSTANDU : MS_SHIELDBREAKSTANDD,
                            MF_KEEP_HIT_STATUS | MF_SKIP_MODEL | MF_SKIP_MAT_ANIM, 0.0F, 1.0F, 0.0F);
    }
}

// ref: ftcommon.c:ftCommon_InitGrab / ftCommon_GrabMash (the mash that shortens a hold)
void melee_grab_init(Entity *e, f32 timer)
{
    MeleeHit *h = H(e);
    h->grab_timer = timer;
    h->mash_x = h->mash_y = 0;
}

bool melee_grab_mash(World *w, Entity *e, f32 amount)
{
    MeleeHit *h = H(e);
    bool r = false;
    if (IN(e)->pressed & (PAD_A | PAD_B | PAD_X | PAD_Y | PAD_LR)) {
        h->grab_timer -= amount;
        r = true;
    }
    s8 px = h->mash_x, py = h->mash_y;
    f32 t = CD(w, x308);
    if (LSX(e) < -t) h->mash_x = -1;
    if (LSX(e) > t) h->mash_x = 1;
    if (LSY(e) < -t) h->mash_y = -1;
    if (LSY(e) > t) h->mash_y = 1;
    if (px != h->mash_x || py != h->mash_y) {
        h->grab_timer -= amount;
        r = true;
    }
    return r;
}

static void shieldbreakstand_anim(World *w, Entity *e)
{
    if (!melee_anim_remaining(e)) {
        // ref: ftCo_Furafura.c:ftCo_80099010
        melee_change_motion(w, e, MS_FURAFURA, MF_SKIP_MODEL | MF_SKIP_MAT_ANIM, 0.0F, 1.0F, 0.0F);
        melee_sfx_play_track(w, e, 95, 127, 64, MSFX_TR_4E);   // ft_800885A8: the dizzy loop
        e->hit.shield.health = CD(w, x280_unkShieldHealth);
        f32 p = CD(w, x2F8) - e->fighter.percent;
        if (p < 0.0F) p = 0.0F;
        melee_grab_init(e, p + CD(w, x2FC));
    }
}

static void furafura_anim(World *w, Entity *e)
{
    e->hit.shield.health = CD(w, x280_unkShieldHealth);
    H(e)->grab_timer -= CD(w, x300);
    melee_grab_mash(w, e, CD(w, x304));
    if (H(e)->grab_timer <= 0.0F) melee_wait_enter(w, e, 0.0F);
}

// --- Yoshi's egg shield (ref: ftyoshiguard.c; ftCo_Guard.c's Yoshi branches, ftCo_Escape.c) --------------------------
// His guard is a parallel set of motion states: GuardOn_0 341, GuardHold 342 (no animation, the body at its rest pose),
// GuardOff 343, GuardDamage 344, GuardOn_1 345 (the powershield's start). The shield bubble keeps its size; his body's hurtboxes
// are disabled in GuardOn and all intangible but one (a grabbable ball on the shield joint) in GuardHold and the dodges. The egg
// shell on his body and its material animation are presentation (YoshiVars.egg_shown).

static void y_hurt_ball(World *w, Entity *e)   // ftYs_Init_8012BDA0 / inlineA0: every capsule intangible, the first on the shield joint
{
    melee_hurt_set_all(e, 2);
    melee_hurt_init_bare(e, 0, melee_char(w, e)->shield_joint, 1, true, 1.0F);
}
// ftYs_Init_8012BE3C (and ftyoshiguard.c spawnEffect, the shield's break): the body takes hits again, the shell away, broken:
// efAsync_Spawn(gobj, .., 4, 1231, parts[ftParts_GetBoneIndex(HipN)], &co_attrs.xBC)
static void y_hurt_enable(World *w, Entity *e)
{
    ys_vars(e)->egg_shown = 0;
    melee_hurt_set_all(e, 0);
    ys_egg_shell_break(w, e, melee_part_joint(w, e, 4), ATTR(w, e, xBC_size));
}

static void y_setup(World *w, Entity *e)   // ftYs_Init_8012BECC_sub / ftYs_Shield_8012C914_inline
{
    G_RELEASED(e) = 0;
    G_FRAME(e) = 0.0F;
    G_MIN(e) = CD(w, x268);
    G_X24(e) = 0;
    G_X20(e) = 0;
    s32 j = melee_char(w, e)->shield_joint;
    if (j >= 0) e->pose.bone[j].t = v3(0.0F, 0.0F, 0.0F);
    shield_scale(w, e);
    melee_sfx_play(w, e, 110, 127, 64);
}

// ref: ftYs_Init_8012BECC (ftCo_800923B4)
static void yoshi_guardon_enter(World *w, Entity *e)
{
    melee_change_motion(w, e, YS_MS_GUARDON0, MF_NONE, 0.0F, 1.0F, 0.0F);
    melee_anim_step(w, e);
    shield_on(e);               // ftCo_80092450
    melee_hurt_set_all(e, 1);   // HurtCapsule_Disabled
    y_setup(w, e);
}

// ref: ftYs_Shield_8012C914 (ftCo_800939B4: the press that powershields): the reflector, no shield bubble
static void yoshi_guardreflect_enter(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    melee_change_motion(w, e, YS_MS_GUARDON1, MF_NONE, 0.0F, 1.0F, 0.0F);
    melee_anim_step(w, e);
    IN(e)->timer_trig = 0xFE;
    h->ps_start = h->ps_reflect = h->ps_window = 1;
    G_REFLECT(e) = CD(w, x2A4);
    G_PS(e) = CD(w, x2B4);
    ps_reflect_create(w, e);
    melee_hurt_set_all(e, 1);
    y_setup(w, e);
}

// ref: ftYs_Shield_8012C1D4 (ftCo_800928CC): the hold
static void yoshi_hold_enter(World *w, Entity *e)
{
    melee_change_motion(w, e, YS_MS_GUARDHOLD, MF_NONE, 0.0F, 1.0F, 0.0F);
    mskel_reset(&melee_char(w, e)->si, e->pose.bone);   // ftAnim_8006FA58(fp, TransN, the costume's rest joints)
    ys_vars(e)->egg_shown = 1;
    y_hurt_ball(w, e);
    shield_on(e);
    shield_scale(w, e);
}

// ref: ftCo_80092BE8 -> ftYs_Shield_8012C49C: GuardOff, the body's hurtboxes back
static void yoshi_off_enter(World *w, Entity *e)
{
    melee_change_motion(w, e, YS_MS_GUARDOFF, MF_NONE, 0.0F, 1.0F, 0.0F);
    y_hurt_enable(w, e);
}

static void y_release_flag(Entity *e)   // ftCo_80092BCC
{
    if (!(IN(e)->held[0] & PAD_LR)) G_RELEASED(e) = 1;
}

static void yoshi_on_anim(World *w, Entity *e)   // GuardOn_0 and GuardOn_1
{
    if (e->sm.id == YS_MS_GUARDON1) ps_timers(e);
    G_FRAME(e) += 1.0F;
    y_release_flag(e);
    if (guard_drain(w, e)) y_hurt_enable(w, e);   // the shield broke: spawnEffect (ParticleHurtboxEnable)
    else if (!melee_anim_remaining(e)) yoshi_hold_enter(w, e);
}

// ref: ftYs_GuardOn_0_IASA: a press again powershields (ftYs_Shield_8012C850), the dodges, the grab, the platform drop
static void yoshi_on_iasa(World *w, Entity *e)
{
    const MeleeInput *in = IN(e);
    if (G_FRAME(e) < (f32)CD(w, powershield_input_window) && (in->pressed & (PAD_R | PAD_L)) &&
        (s32)in->timer_trig < CD(w, powershield_input_window)) {
        MeleeHit *h = H(e);
        melee_change_motion(w, e, YS_MS_GUARDON1, MF_SKIP_MODEL, melee_ext(e)->anim_frame, 1.0F, 0.0F);
        IN(e)->timer_trig = 0xFE;
        h->shield_drain = 0;
        h->shield_on = 0;
        e->hit.shield.active = 0;
        h->ps_start = h->ps_reflect = h->ps_window = 1;
        G_REFLECT(e) = CD(w, x2A4);
        G_PS(e) = CD(w, x2B4);
        ps_reflect_create(w, e);
        return;
    }
    if (melee_gate_escape(w, e) || melee_gate_roll(w, e)) return;
    if (melee_gate_catch(w, e)) return;
    melee_gate_pass(w, e);
}
static void yoshi_on1_iasa(World *w, Entity *e)
{
    if (melee_gate_escape(w, e) || melee_gate_roll(w, e)) return;
    if (melee_gate_catch(w, e)) return;
    melee_gate_pass(w, e);
}

static void yoshi_hold_anim(World *w, Entity *e)
{
    G_FRAME(e) += 1.0F;
    y_release_flag(e);
    if (guard_drain(w, e)) y_hurt_enable(w, e);
    else if (G_RELEASED(e) || (!H(e)->shield_on && !H(e)->ps_reflect)) yoshi_off_enter(w, e);
}
static void yoshi_off_anim(World *w, Entity *e)
{
    G_FRAME(e) += 1.0F;
    if (!melee_anim_remaining(e)) melee_wait_enter(w, e, 0.0F);
}
static void yoshi_off_iasa(World *w, Entity *e) { melee_gate_escape(w, e); }

// ref: ftYs_Shield_8012C600 (ftCo_80092E50): the shield took a hit; the push has no extra factor and no cap
static void yoshi_guarddamage_enter(World *w, Entity *e, bool cape)
{
    MeleeHit *h = H(e);
    melee_change_motion(w, e, YS_MS_GUARDDAMAGE, MF_NONE, 0.0F, 1.0F, 0.0F);
    h->cb_hitlag = MCB_GUARD_HITLAG;
    IN(e)->timer_lx = (u8)-2;
    h->cb_post_hitlag = MCB_GUARD_EXIT_HITLAG;
    if (!h->ps_window) ys_vars(e)->egg_shown = 1;
    y_hurt_ball(w, e);
    // (his own formula: the light-shield amount straight, not the table's blend)
    f32 f = (CD(w, x28C) * ((f32)h->shield_hit * (1.0F - h->lightshield))) + CD(w, x290);
    if (!cape) {
        f32 v = f * CD(w, x294);
        GRV(e) = h->shield_hit_dir < 0.0F ? v : -v;
    }
    shield_on(e);
    shield_scale(w, e);
}
static void yoshi_damage_anim(World *w, Entity *e)
{
    ps_timers(e);
    if (!melee_anim_remaining(e)) {
        if (G_RELEASED(e)) yoshi_off_enter(w, e);
        else yoshi_hold_enter(w, e);
    }
}

// ref: ftCo_80099438 (a roll) / ftCo_80099954 (the spot dodge out of the shield): the egg's one hurtbox, or the body again
static void yoshi_escape_extra(World *w, Entity *e, s32 msid)
{
    if (msid == MS_ESCAPEN) {
        if (ys_vars(e)->egg_shown) y_hurt_enable(w, e);
        return;
    }
    ys_vars(e)->egg_shown = 1;
    y_hurt_ball(w, e);
}
// ref: ftCo_80099644 (a roll's anim_cb): at its end the held shield button goes on into the hold, else the body is back
static void yoshi_escape_anim(World *w, Entity *e)
{
    MeleeHit *h = H(e);
    if (h->throw_flags & (1 << 3)) {
        h->throw_flags &= ~(1 << 3);
        e->posture.facing = -e->posture.facing;
    }
    if (!melee_anim_remaining(e)) {
        GRV(e) = 0.0F;
        if ((IN(e)->held[0] & PAD_LR) && e->hit.shield.health >= 0.0F) {   // ftYs_Shield_8012CC1C
            yoshi_hold_enter(w, e);
            return;
        }
        y_hurt_enable(w, e);
        melee_wait_enter(w, e, 0.0F);
    }
}

const MeleeStateDef *melee_yoshi_guard_state_def(s32 msid)
{
    static const MeleeStateDef kOn0 = { { "GuardOn_0", YS_MS_GUARDON0, -1, yoshi_on_anim, yoshi_on_iasa, guard_phys, coll_runoff },
                                        SM_GUARDON, 1 };
    static const MeleeStateDef kHold = { { "GuardHold", YS_MS_GUARDHOLD, -1, yoshi_hold_anim, yoshi_on1_iasa, guard_phys, coll_runoff },
                                         -1, 1 };
    static const MeleeStateDef kOff = { { "GuardOff", YS_MS_GUARDOFF, -1, yoshi_off_anim, yoshi_off_iasa, guard_phys, coll_runoff },
                                        SM_GUARDOFF, 1 };
    static const MeleeStateDef kDmg = { { "GuardDamage", YS_MS_GUARDDAMAGE, -1, yoshi_damage_anim, NULL, guard_phys, guardsetoff_coll },
                                        SM_GUARDDAMAGE, 1 };
    static const MeleeStateDef kOn1 = { { "GuardOn_1", YS_MS_GUARDON1, -1, yoshi_on_anim, guardreflect_interrupt, guard_phys, coll_runoff },
                                        SM_GUARDON, 1 };
    switch (msid) {
    case YS_MS_GUARDON0: return &kOn0;
    case YS_MS_GUARDHOLD: return &kHold;
    case YS_MS_GUARDOFF: return &kOff;
    case YS_MS_GUARDDAMAGE: return &kDmg;
    case YS_MS_GUARDON1: return &kOn1;
    default: return NULL;
    }
}

// Yoshi's EscapeF / EscapeB: the common roll with his own end (ftCo_80099644)
const MeleeStateDef *melee_yoshi_escape_state_def(s32 msid)
{
    static const MeleeStateDef kF = { { "EscapeF", MS_ESCAPEF, -1, yoshi_escape_anim, escape_interrupt, escape_phys, coll_stop }, SM_ESCAPEF, 1 };
    static const MeleeStateDef kB = { { "EscapeB", MS_ESCAPEB, -1, yoshi_escape_anim, escape_interrupt, escape_phys, coll_stop }, SM_ESCAPEB, 1 };
    return msid == MS_ESCAPEF ? &kF : msid == MS_ESCAPEB ? &kB : NULL;
}

// --- the table ----------------------------------------------------------------------------------------

const MeleeStateDef *melee_guard_state_def(s32 msid)
{
#define D(id, name, sm, upd, intr, phys, map)                                                                        \
    case id: {                                                                                                     \
        static const MeleeStateDef s = { { name, id, -1, upd, intr, phys, map }, sm, 1 };                          \
        return &s;                                                                                                 \
    }
    switch (msid) {
    D(MS_GUARDON, "GuardOn", SM_GUARDON, guardon_anim, guardon_interrupt, guard_phys, coll_runoff)
    D(MS_GUARD, "Guard", SM_GUARD, guard_anim, guard_interrupt, guard_phys, coll_runoff)
    D(MS_GUARDOFF, "GuardOff", SM_GUARDOFF, guardoff_anim, guardoff_interrupt, guard_phys, coll_runoff)
    D(MS_GUARDSETOFF, "GuardSetOff", SM_GUARDDAMAGE, guardsetoff_anim, NULL, guard_phys, guardsetoff_coll)
    D(MS_GUARDREFLECT, "GuardReflect", SM_GUARDON, guardreflect_anim, guardreflect_interrupt, guard_phys, coll_runoff)
    D(MS_ESCAPEF, "EscapeF", SM_ESCAPEF, escape_anim, escape_interrupt, escape_phys, coll_stop)
    D(MS_ESCAPEB, "EscapeB", SM_ESCAPEB, escape_anim, escape_interrupt, escape_phys, coll_stop)
    D(MS_ESCAPEN, "EscapeN", SM_ESCAPEN, escapen_anim, NULL, guard_phys, coll_stop)
    D(MS_ESCAPEAIR, "EscapeAir", SM_ESCAPEAIR, escapeair_anim, escapeair_interrupt, escapeair_phys, escapeair_coll)
    D(MS_SHIELDBREAKFLY, "ShieldBreakFly", SM_SHIELDBREAKFLY, shieldbreakfly_anim, NULL, melee_phys_air_hitstun, shieldbreak_air_coll)
    D(MS_SHIELDBREAKFALL, "ShieldBreakFall", SM_SHIELDBREAKFALL, NULL, NULL, melee_phys_air_hitstun, shieldbreak_air_coll)
    D(MS_SHIELDBREAKDOWNU, "ShieldBreakDownU", SM_SHIELDBREAKDOWNU, shieldbreakdown_anim, NULL, guard_phys, coll_runoff_plain)
    D(MS_SHIELDBREAKDOWND, "ShieldBreakDownD", SM_SHIELDBREAKDOWND, shieldbreakdown_anim, NULL, guard_phys, coll_runoff_plain)
    D(MS_SHIELDBREAKSTANDU, "ShieldBreakStandU", SM_SHIELDBREAKSTANDU, shieldbreakstand_anim, NULL, guard_phys, coll_runoff_plain)
    D(MS_SHIELDBREAKSTANDD, "ShieldBreakStandD", SM_SHIELDBREAKSTANDD, shieldbreakstand_anim, NULL, guard_phys, coll_runoff_plain)
    D(MS_FURAFURA, "Furafura", SM_FURAFURA, furafura_anim, NULL, guard_phys, coll_runoff_plain)
    default: return NULL;
    }
#undef D
}
