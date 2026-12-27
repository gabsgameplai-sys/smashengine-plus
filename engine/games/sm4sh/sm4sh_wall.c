// sm4sh_wall.c — the wall jump and the wall cling. A fighter in the air that touches a wall this frame jumps off it (WallJump, 0x6B)
// when the stick goes away from it, or clings to it (WallCling 0x6C, then WallClingWait 0x6D) when the stick pushes into it and the
// fighter can cling.
// ref: msc script_58 (the air group's wall test, after the footstool and before the jump), script_98 (the cling's conditions),
// script_99 (the wall jump's), scripts 643 .. 664 (the cling's statuses), 1719 .. 1724 (their shared init / exec). The wall touch (GroundModule
// 0x2722 2 / 4) is native: a fit to the Cemu recordings tests/sm4sh/mech_wj_*, mech_cling_* (claims sm4sh.wall.*).
// The tumble against a wall or a ceiling (PB-W-S4-MECH4): the bounce (DamageFlyReflectLR 0x49 / U 0x4A, msc scripts 802 / 803, 900 .. 912) and
// the techs (PassiveWall 0x66, PassiveWallJump 0x67, PassiveCeil 0x68: scripts 805 .. 808, 1705 .. 1718), recordings tests/sm4sh/mech_wall_fox_*.
#include "sm4sh_game.h"
#include "sm4sh_fighters.h"
#include "sm4sh_hit.h"
#include "sm4sh_status.h"

#include <math.h>

// the motions (the fighters' motion tables): WallJump 0xED, WallCling 0xEF
enum { M_WALL_JUMP = 0xED, M_WALL_CLING = 0xEF };
// fighter_param_common: 0x1F the stick's flick up (the cling's jump), 0x22 the stick's neutral y, 0x46 the stick down, 0xAD the double jump's frames
// without a wall jump, 0xAE the frames before a wall jump off the same side, 0xAF the stick away / into the wall, 0xB1 the wall jump's still frames,
// 0xB8 / 0xB9 the wall's angle range a cling takes, 0xBA the cling's frames, 0xBB their fall-off per cling, 0xBD the frames before the next cling
enum {
    CP_STICK_FLICK_Y = 0x1F, CP_STICK_NEUTRAL_Y = 0x22, CP_STICK_DOWN_Y = 0x46, CP_AERIAL_NO_WALL = 0xAD, CP_WALL_SAME_SIDE = 0xAE, CP_WALL_STICK = 0xAF,
    CP_WALL_JUMP_STILL = 0xB1, CP_CLING_ANGLE_MAX = 0xB8, CP_CLING_ANGLE_MIN = 0xB9, CP_CLING_FRAMES = 0xBA, CP_CLING_DECAY = 0xBB, CP_CLING_COOL = 0xBD,
};
// fighter_param: 0x46 the wall jump's speed away, 0x47 its speed up, 0x73 the least speed into the wall a wall jump needs, 0x11D can wall jump,
// 0x11E can cling
enum { FP_WALL_JUMP_X = 0x46, FP_WALL_JUMP_Y = 0x47, FP_WALL_SPEED_MIN = 0x73, FP_CAN_WALL_JUMP = 0x11D, FP_CAN_CLING = 0x11E };
// fighter_param_common of the tumble's bounce and techs: 0x80 the frames a guard press must come after the one before it, 0x81 the tech's window,
// 0x84 the techs' still frames, 0x85 the wall tech's intangible frames, 0x10B the least speed into a surface a bounce needs, 0x10D the speed it keeps,
// 0x110 the frames before another, 0x111 the most a launch takes, 0x112 the hitstun it keeps, 0x115 its stop per hitstun frame, 0x116 the stop's most
enum {
    CP_TECH_GAP = 0x80, CP_TECH_WINDOW = 0x81, CP_PASSIVE_STILL = 0x84, CP_PASSIVE_XLU = 0x85, CP_REFLECT_SPEED = 0x10B, CP_REFLECT_KEEP = 0x10D,
    CP_REFLECT_WAIT = 0x110, CP_REFLECT_MAX = 0x111, CP_REFLECT_HITSTUN = 0x112, CP_REFLECT_STOP = 0x115, CP_REFLECT_STOP_MAX = 0x116,
    CP_REFLECT_FLOOR_SPEED = 0x113, CP_REFLECT_FLOOR_KEEP = 0x114, CP_TECH_ROLL_X = 0x82,
};
// the motions (common kinds): PassiveWall 0xEC, PassiveWallJump 0xED, PassiveCeil 0xEE, WallDamage 0xFE, DamageFlyN 0xD0, the ceiling's bounce 0x100
enum { M_PASSIVE_WALL = 0xEC, M_PASSIVE_WALL_JUMP = 0xED, M_PASSIVE_CEIL = 0xEE, M_STOP_WALL = 0xFF, M_WALL_DAMAGE = 0xFE, M_DAMAGE_FLY_N = 0xD0, M_REFLECT_CEIL = 0x100 };
// the wall tech's intangible frames by its motion, as the tech's (sm4sh_attack.c PASSIVE_XLU_FRAMES: mech_wall_fox_r475 475 .. 494)
#define PASSIVE_WALL_XLU_FRAMES 20.0F
// status floats: sf[0] the frames left (WallJump's still frames, int 0x11000002; WallClingWait's cling frames, int 0x11000004)
// status flag 0xF: the stick went under common 0x22 (the cling's flick up needs it)
enum { SF_STICK_LOW = S4_SF_0F };
// WallCling gives way to WallClingWait on its motion's frame 4 (its game script's flag 0xE: Sheik, mech_cling_sheik 448)
#define CLING_WAIT_FRAME 4.0F

static f32 cp(World *w, Entity *e, u32 k) { return sm4sh_cp(w, e, k); }
static f32 fp(World *w, Entity *e, u32 k) { return sm4sh_fp(w, e, k); }

// --- the touch ---------------------------------------------------------------------------------------------------
// The walls this frame's move touched (GroundModule 0x2722 selector 2 / 4): the side point's own sweep met the wall, or the body was pushed off a
// wall with the side point on that wall's height before and after the move. A side point that came down onto the wall's top from above it (the
// floor's corner, Mario under Final Destination's ledge: mech_ledge_back_wall 358 .. 361) is no touch; a body pushed out as its pose widens is one
// (Sheik at the upright wall under the ledge, mech_cling_sheik 442 .. 444). Fitted, claim sm4sh.wall.touch.
static bool on_wall_height(World *w, s32 line, f32 y)
{
    const Stage *st = world_stage(w);
    if (!st || line < 0 || line >= st->nlines) return false;
    f32 lo = 0.0F, hi = 0.0F;
    for (s32 i = 0; i < st->lines[line].nverts; i++) {
        Vec2 p = stage_line_vert(st, line, i);
        if (i == 0 || p.y < lo) lo = p.y;
        if (i == 0 || p.y > hi) hi = p.y;
    }
    return y >= lo && y <= hi;
}

void sm4sh_wall_touch(World *w, Entity *e, f32 side_y0)
{
    Sm4shExt *x = sm4sh_ext(e);
    const CollState *c = &e->coll;
    const f32 y1 = e->posture.pos.y + c->diamond.side_y;
    x->wall_touch = 0;
    // (SM_COLL_LWALL: a wall facing left, the game's 4; RWALL: one facing right, its 2)
    if ((c->mask_stat & SM_COLL_LWALL_HUG) || ((c->mask_stat & SM_COLL_LWALL) && on_wall_height(w, c->lwall_line, side_y0) && on_wall_height(w, c->lwall_line, y1)))
        x->wall_touch |= 4;
    if ((c->mask_stat & SM_COLL_RWALL_HUG) || ((c->mask_stat & SM_COLL_RWALL) && on_wall_height(w, c->rwall_line, side_y0) && on_wall_height(w, c->rwall_line, y1)))
        x->wall_touch |= 2;
    if (c->mask_stat & SM_COLL_CEIL) x->wall_touch |= 1;   // (a ceiling: the game's 1)
}

// The wall's side (2 or 4) as the scripts' L2: 1 for a wall facing right, -1 for one facing left; and whether it allows a wall jump (sys 0x1A 0xF:
// the line's material bit 0x10).
static s32 touched_side(World *w, Entity *e, bool *ok)
{
    Sm4shExt *x = sm4sh_ext(e);
    const Stage *st = world_stage(w);
    s32 line = -1, side = 0;
    if (x->wall_touch & 2) side = 1, line = e->coll.rwall_line;
    else if (x->wall_touch & 4) side = -1, line = e->coll.lwall_line;
    *ok = side != 0 && st && line >= 0 && line < st->nlines && !(world_line_flags(w, st, line, 0) & SM_SURF_NO_WALLJUMP);
    return side;
}

// The wall's normal as the scripts read it (sys 0x1B 5 / 6) and the angle script_98 / 1723 make of it: 0 for an upright wall.
static f32 wall_angle(World *w, Entity *e, s32 side)
{
    const CollState *c = &e->coll;
    Vec2 n = side > 0 ? c->rwall_normal : c->lwall_normal;
    (void)w;
    return atan2f(n.x, n.y) * (f32)-side * 180.0F / 3.14159F + 90.0F;
}

// ref: msc script_98: the cling. A touched wall that allows it, no wait left (int 0xB), the stick into it past common 0xAF, not rising, the wall
// within the angle range.
static bool cling_ok(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    bool ok;
    s32 side = touched_side(w, e, &ok);
    if (!ok || x->cling_cool > 0) return false;
    f32 k = cp(w, e, CP_WALL_STICK);
    if (side > 0 ? !(x->pad.stick[0] <= -k) : !(x->pad.stick[0] >= k)) return false;
    f32 sp[2];
    sm4sh_sum_speed(e, sp);
    if (sp[1] > 0.0F) return false;
    f32 a = wall_angle(w, e, side);
    return a < cp(w, e, CP_CLING_ANGLE_MAX) && a > cp(w, e, CP_CLING_ANGLE_MIN);
}

// ref: msc script_99: the wall jump. Not in a double jump's first frames (flag 0x2000006C), a touched wall that allows it, a new side or the
// same side's wait out, the speed across at least fighter_param 0x73, the stick away from the wall past common 0xAF.
static bool wall_jump_ok(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (x->wall_nojump > 0) return false;
    bool ok;
    s32 side = touched_side(w, e, &ok);
    if (!ok) return false;
    if (side == x->wall_side && x->wall_lock > 0) return false;
    f32 sp[2];
    sm4sh_sum_speed(e, sp);
    if (fabsf(sp[0]) < fp(w, e, FP_WALL_SPEED_MIN)) return false;
    f32 k = cp(w, e, CP_WALL_STICK);
    return side > 0 ? x->pad.stick[0] >= k : x->pad.stick[0] <= -k;
}

// ref: msc script_58 (the air group, after the footstool): the cling for a fighter that can (fighter_param 0x11E), the wall jump for one that can (0x11D).
bool sm4sh_wall_check(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (e->situation != SM_AIR || !x->wall_touch) return false;
    s32 next = -1;
    if (fp(w, e, FP_CAN_CLING) == 1.0F && cling_ok(w, e)) next = S4ST_WALL_CLING;
    else if (fp(w, e, FP_CAN_WALL_JUMP) == 1.0F && wall_jump_ok(w, e)) next = S4ST_WALL_JUMP;
    if (next < 0) return false;
    x->next_status = next;
    sm4sh_pad_clear_commands(e);
    return true;
}

// --- the tumble against a wall or a ceiling -------------------------------------------------------------------------

static bool is_reflect(s32 status) { return status == S4ST_DAMAGE_FLY_REFLECT_LR || status == S4ST_DAMAGE_FLY_REFLECT_U || status == S4ST_DAMAGE_FLY_REFLECT_D; }

// The surfaces the fighter touches as the tumble's tests read them: through a bounce's stop the ones it touched as it began (the stop holds the
// fighter to them, GroundModule 0x2719 0xFF: the techs of mech_wall_fox_r475 .. r482 come out of the stop's every frame).
static u8 touch_bits(const Sm4shExt *x) { return is_reflect(x->status) && x->refl_stop > 0 ? x->refl_touch : x->wall_touch; }

bool sm4sh_wall_reflect_hold(const Entity *e)
{
    const Sm4shExt *x = sm4sh_cext(e);
    return is_reflect(x->status) && x->refl_stop > 0;
}

// ref: msc script_805: the tech's window. The guard pressed within common 0x81 frames, that press at least common 0x80 frames after the one
// before it (ControlModule 0x2722 3 / 0x2723 3). A press in a damage stop counts from the stop's end, and one held through the stop is taken
// again each frame, so it never techs (mech_wall_fox_r468, _r472: 0x2723 reads 0; _r470_476: the press after it is too soon).
static bool tech_window(World *w, Entity *e)
{
    const Sm4shExt *x = sm4sh_cext(e);
    return (f32)x->guard_age < cp(w, e, CP_TECH_WINDOW) && (f32)x->guard_gap >= cp(w, e, CP_TECH_GAP);
}

// ref: msc scripts 806 .. 808 (the start of script_801, which the tumble's main runs and the bounce's): against a wall in the tech's window
// PassiveWallJump with the jump pressed within common 0x81 frames or the stick up past common 0x1F, else PassiveWall; against a ceiling
// PassiveCeil (claim sm4sh.wall.passive).
bool sm4sh_wall_fly_check(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    const u8 t = touch_bits(x);
    if (e->situation != SM_AIR || !(t & 7) || !tech_window(w, e)) return false;
    s32 next = -1;
    if (t & 6) next = ((f32)x->jump_age < cp(w, e, CP_TECH_WINDOW) || x->pad.stick[1] >= cp(w, e, CP_STICK_FLICK_Y)) ? S4ST_PASSIVE_WALL_JUMP : S4ST_PASSIVE_WALL;
    else next = S4ST_PASSIVE_CEIL;
    x->next_status = next;
    sm4sh_pad_clear_commands(e);
    return true;
}

// ref: msc script_802 (a wall) / 803 (a ceiling): the tumble bounces off a surface it touched with its launch's speed into it past common 0x10B,
// not the surface of the bounce it is in, the wait after a bounce out (float 0x100000E) and no more than common 0x111 bounces (int 0x10000043).
// In the tumble the wall comes first, in the wall's bounce the ceiling (scripts 800, 902, 911).
static bool reflect_check(World *w, Entity *e, bool wall, bool ceil)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (e->situation != SM_AIR || x->refl_wait > 0 || (f32)x->refl_count > cp(w, e, CP_REFLECT_MAX) || !((x->en_on >> S4_KE_DAMAGE) & 1)) return false;
    const f32 *v = x->en[S4_KE_DAMAGE].speed, k = cp(w, e, CP_REFLECT_SPEED);
    const u8 t = touch_bits(x);
    s32 next = -1;
    if (ceil && (t & 1) && v[1] > k && x->refl_side != 3) next = S4ST_DAMAGE_FLY_REFLECT_U;
    if (wall && next < 0 && (((t & 2) && -v[0] > k && x->refl_side != 2) || ((t & 4) && v[0] > k && x->refl_side != 1))) next = S4ST_DAMAGE_FLY_REFLECT_LR;
    if (next < 0) return false;
    x->next_status = next;
    return true;
}

bool sm4sh_wall_bounce_check(World *w, Entity *e) { return reflect_check(w, e, true, true); }

// The touched surface's unit normal: the line's own (a wall's side, else the ceiling).
static Vec2 surface_normal(World *w, Entity *e, u8 bit)
{
    const CollState *c = &e->coll;
    const Stage *st = world_stage(w);
    s32 line = bit == 1 ? c->ceil_line : bit == 2 ? c->rwall_line : c->lwall_line;
    Vec2 n = bit == 1 ? c->ceil_normal : bit == 2 ? c->rwall_normal : c->lwall_normal;
    if (st && line >= 0 && line < st->nlines && st->lines[line].nverts >= 2) {
        Vec2 a = stage_line_vert(st, line, 0), b = stage_line_vert(st, line, st->lines[line].nverts - 1);
        f32 dx = b.x - a.x, dy = b.y - a.y, l = sm_sqrtf(dx * dx + dy * dy);
        if (l > 1e-6F) n = (Vec2){ -dy / l, dx / l };
    }
    return n;
}

// The status a ceiling's contact changes to (the bounce, the tech) is placed by its own pose's shape on the contact's tick: the new top
// against the line the old top stopped at (mech_ceil4_d464j500a1 521: Peach's tumble stopped with its top 10.48 under Battlefield's
// underside, the bounce's frame 0 top 14.85: 4.37 lower at once; the tech's 15.59; claim sm4sh.wall.ceiling-bounce-place)
static void ceiling_place(World *w, Entity *e)
{
    if (!(e->coll.mask_stat & SM_COLL_CEIL) || !(e->coll.diamond.top > 0.0F)) return;
    Sm4shExt *x = sm4sh_ext(e);
    const u8 bn = x->blend_n, bb = x->blend_b;   // (the new motion's own frame 0, not the blend out of the tumble's pose)
    x->blend_n = x->blend_b = 0;
    const f32 top = sm4sh_env_air_top(w, e);
    x->blend_n = bn, x->blend_b = bb;
    e->posture.pos.y += e->coll.diamond.top - top;
    e->coll.diamond.top = top;
}

// ref: msc script_900 / 906 (a wall), 908 / 909 (a ceiling), 905, 781: the bounce. The launch's speed (braked this frame) mirrored about the surface
// and kept at common 0x10D (kinetic 0x24 / 0x25: mech_wall_fox_none 474, Final Destination's slanted wall under its ledge, (-3.417, 4.018) ->
// (4.340, -1.123)), gravity from 0; the hitstun x common 0x112, a stop of hitstun x common 0x115 frames (at most common 0x116) in which nothing
// moves or counts (474 .. 482 at 64 frames of hitstun: 9); the wall's bounce plays WallDamage facing away from it, or DamageFlyN for a fighter
// facing it, and past 3 units across a draw under 0.3 (sysa 6) makes it DamageFall Claim sm4sh.wall.reflect.
static void reflect_enter(World *w, Entity *e, bool ceil)
{
    Sm4shExt *x = sm4sh_ext(e);
    const u8 t = x->wall_touch;
    const u8 bit = ceil ? 1 : (t & 4) ? 4 : 2;
    Sm4shEnergy dmg = x->en[S4_KE_DAMAGE];
    const Vec2 n = surface_normal(w, e, bit);
    const f32 d = dmg.speed[0] * n.x + dmg.speed[1] * n.y, keep = cp(w, e, CP_REFLECT_KEEP);
    dmg.speed[0] = (dmg.speed[0] - 2.0F * d * n.x) * keep;
    dmg.speed[1] = (dmg.speed[1] - 2.0F * d * n.y) * keep;
    sm4sh_change_kinetic(w, e, S4KT_RESET);
    x->kinetic_type = (u8)(ceil ? S4KT_REFLECT_U : S4KT_REFLECT_LR);
    x->en[S4_KE_DAMAGE] = dmg;
    Sm4shEnergy *g = &x->en[S4_KE_GRAVITY];
    memset(g, 0, sizeof *g);
    g->accel[1] = -fp(w, e, SM4SH_FP_GRAVITY);
    g->stable[0] = -1.0F;
    g->stable[1] = fp(w, e, SM4SH_FP_FALL_SPEED);
    g->brake[1] = fp(w, e, SM4SH_FP_AIR_BRAKE_Y);
    g->limit[0] = g->limit[1] = -1.0F;
    sm4sh_energy_enable(e, S4_KE_JOSTLE, true);   // (the damage kinetic types keep the jostle on)
    const f32 hs = (f32)x->hitstun;
    s32 stop = (s32)(hs * cp(w, e, CP_REFLECT_STOP));
    if ((f32)stop > cp(w, e, CP_REFLECT_STOP_MAX)) stop = (s32)cp(w, e, CP_REFLECT_STOP_MAX);
    x->refl_stop = (u8)(stop > 0 ? stop : 0);
    x->hitstun = (s32)(hs * cp(w, e, CP_REFLECT_HITSTUN));
    // (the stop holds both energies: energy_enabled 224 through it, 242 after, mech_wall_fox_none 474 .. 483)
    sm4sh_energy_enable(e, S4_KE_GRAVITY, x->refl_stop == 0);
    sm4sh_energy_enable(e, S4_KE_DAMAGE, x->refl_stop == 0);
    x->refl_touch = t;
    x->refl_wait = (u8)cp(w, e, CP_REFLECT_WAIT);
    x->refl_side = (u8)(ceil ? 3 : bit == 4 ? 1 : 2);
    if (ceil) x->refl_count = 0;   // (the ceiling's init clears the count: script_909)
    if (x->refl_count < 255) x->refl_count++;   // (each bounce's main counts itself: scripts 901, 910)
    s32 m = M_REFLECT_CEIL;
    if (!ceil) {
        const s32 lr = bit == 4 ? -1 : 1;
        if (e->posture.facing * lr > 0) {
            m = M_WALL_DAMAGE;
            if (sm_absf(dmg.speed[0]) > 3.0F && (f32)rng_gameplay(w, entity_index(w, e), "msc_randf", 1u << 24) * (1.0F / 16777216.0F) < 0.3F)
                m = S4M_DAMAGE_FALL;
        } else {
            m = M_DAMAGE_FLY_N;
        }
    }
    sm4sh_change_motion(w, e, m, 0.0F, x->refl_stop > 0 ? 0.0F : 1.0F);
    if (ceil) ceiling_place(w, e);
    // (a bounce on the tick the launch's stop ended: the launch event shows it, as the probe reads it at the tick's end, mech_wall_fox_none 474)
    for (u32 i = 0; i < w->hitlog.n; i++) {
        HitEvent *ev = &w->hitlog.ev[i];
        if (ev->kind != S4_HEV_LAUNCH || ev->victim != (s8)entity_index(w, e)) continue;
        ev->hitstun = x->hitstun;
        ev->launch = (Vec2){ dmg.speed[0], dmg.speed[1] };
    }
}

// ref: msc script_811 (the tumble meeting the floor in its hitstun: script_801 -> 809), 812, 804: the tech first (the guard in the tech's window
// on the floor: PassiveFB 0x65 with the stick across past common 0x82, else Passive 0x64), then the bounce off the floor (DamageFlyReflectD 0x4B:
// the launch's speed down past common 0x113, not out of a floor bounce, within common 0x111 bounces; the walls' bounces never take it, scripts 902 /
// 910 turn its term off), else the knockdown (DownBound 0x4D). Past the hitstun only the bounce is taken (script_800 -> 804), the tech being the
// air dodge's landing (sm4sh_attack.c). Claims sm4sh.wall.floor-bounce, sm4sh.damage.floor-tech.
s32 sm4sh_wall_floor(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (x->hitstun > 0 && tech_window(w, e))
        return sm_absf(x->pad.stick[0]) >= cp(w, e, CP_TECH_ROLL_X) ? S4ST_PASSIVE_FB : S4ST_PASSIVE;
    const bool can = x->status == S4ST_DAMAGE_FLY;
    // (the launch's speed, the damage energy's: sys 0x11 1 2. Gravity's does not count: Peach on a rising launch landing with gravity's 1.84 down
    // lies down, nrm_peach_dash 420, as do nrm_kd_d_ga 606 and sp_dedede_gordo_twice 756)
    const f32 vy = x->en[S4_KE_DAMAGE].speed[1];
    if (can && x->refl_side != 4 && (f32)x->refl_count <= cp(w, e, CP_REFLECT_MAX) && vy <= -cp(w, e, CP_REFLECT_FLOOR_SPEED)) return S4ST_DAMAGE_FLY_REFLECT_D;
    return S4ST_DOWN_BOUND;
}

// ref: msc script_913 / 914 (-> 905), 915 / 916: the bounce off the floor. Both speeds (the launch's and gravity's, as they met the floor) mirrored and
// kept at common 0x114 (mech_floor_captain_air 453: (0, -6.427) + (0, -0.38) -> (0, 5.785) + (0, 0.342)); the hitstun x common 0x112; no stop (script_781
// skips 0x4B); in the air (kinetic 0x55) at the floor's height; DownBoundD on its first frame (sysc 0 picks U or D: D recorded), then DamageFlyTop for a launch
// within 15 degrees of straight up, else DamageFlyN, at the damage motion's rate for the hitstun (script_870); the bounces' count from 0 (claim sm4sh.wall.floor-bounce)
static void floor_reflect_enter(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    const f32 keep = cp(w, e, CP_REFLECT_FLOOR_KEEP);
    Sm4shEnergy dmg = x->en[S4_KE_DAMAGE], g = x->en[S4_KE_GRAVITY];
    dmg.speed[0] *= keep;
    dmg.speed[1] = -dmg.speed[1] * keep;
    g.speed[1] = -g.speed[1] * keep;
    sm4sh_change_kinetic(w, e, S4KT_RESET);
    x->kinetic_type = (u8)S4KT_REFLECT_D;
    sm4sh_set_situation(w, e, SM_AIR);
    x->en[S4_KE_DAMAGE] = dmg;
    x->en[S4_KE_GRAVITY] = g;
    sm4sh_energy_enable(e, S4_KE_DAMAGE, true);
    sm4sh_energy_enable(e, S4_KE_GRAVITY, true);
    sm4sh_energy_enable(e, S4_KE_JOSTLE, true);
    x->hitstun = (s32)((f32)x->hitstun * cp(w, e, CP_REFLECT_HITSTUN));
    x->refl_stop = 0;
    x->refl_touch = 0;
    x->refl_wait = (u8)cp(w, e, CP_REFLECT_WAIT);
    x->refl_side = 4;
    x->refl_count = 1;   // (the init clears it, the main counts itself: scripts 914, 915)
    sm4sh_change_motion(w, e, S4M_DOWN_BOUND_D, 0.0F, 1.0F);
}

// --- the statuses --------------------------------------------------------------------------------------------------

// ref: msc script_1719 / 1721: the fighter faces away from the wall it touched (a wall facing left: left)
static void face_off_wall(Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    const u8 t = touch_bits(x);
    if (t & 4) e->posture.facing = -1;
    else if (t & 2) e->posture.facing = 1;
    x->model_lr = (s8)e->posture.facing;
}

bool sm4sh_wall_enter(World *w, Entity *e, s32 status)
{
    Sm4shExt *x = sm4sh_ext(e);
    switch (status) {
    case S4ST_WALL_JUMP:   // ref: msc script_643 / 644 / 1721: kinetic 0x33 (still), WallJump, the side kept (float 2) and its wait (int 5)
        sm4sh_change_kinetic(w, e, S4KT_RESET);
        face_off_wall(e);
        sm4sh_change_motion(w, e, M_WALL_JUMP, 0.0F, 1.0F);
        x->wall_side = (s8)e->posture.facing;   // (the wall's side: facing away from a wall facing right is facing right)
        x->wall_lock = (u8)cp(w, e, CP_WALL_SAME_SIDE);
        x->sf[0] = cp(w, e, CP_WALL_JUMP_STILL) - 1.0F;   // (script_645 runs once in the main's set-up: 5 -> 4)
        return true;
    case S4ST_WALL_CLING:   // ref: msc script_648 / 649 / 1721: kinetic 0x33, WallCling, held to the wall (sys 0x1A 0x2719)
        sm4sh_change_kinetic(w, e, S4KT_RESET);
        face_off_wall(e);
        x->cling_line = (s16)((x->wall_touch & 4) ? e->coll.lwall_line : (x->wall_touch & 2) ? e->coll.rwall_line : -1);
        sm4sh_change_motion(w, e, M_WALL_CLING, 0.0F, 1.0F);
        sm4sh_sflag_set(x, SF_STICK_LOW, x->pad.stick[1] < cp(w, e, CP_STICK_NEUTRAL_Y));
        return true;
    case S4ST_WALL_CLING_WAIT: {   // ref: msc script_653 / 654 / 1721: the motion held (rate 0), common 0xBA frames x common 0xBB per earlier cling
        sm4sh_change_kinetic(w, e, S4KT_RESET);
        x->rate = 0.0F;
        f32 n = cp(w, e, CP_CLING_FRAMES);
        for (u32 i = 0; i < x->cling_count; i++) n *= cp(w, e, CP_CLING_DECAY);
        if (x->cling_count < 255) x->cling_count++;
        x->sf[0] = (f32)(s32)n;
        return true;
    }
    case S4ST_WALL_CLING_OFF:   // ref: msc script_658 / 659: no frame of its own in the recording, its main goes on to WallJump at once (below)
        return true;
    case S4ST_WALL_CLING_FALL:   // ref: msc script_662 / 663: kinetic 0x2C, the cling's motion on from its frame at rate 1 (mech_cling_sheik_down 455 .. 476)
        sm4sh_change_kinetic(w, e, S4KT_CLING_FALL);
        x->rate = 1.0F;
        return true;
    case S4ST_DAMAGE_FLY_REFLECT_LR: case S4ST_DAMAGE_FLY_REFLECT_U:
        reflect_enter(w, e, status == S4ST_DAMAGE_FLY_REFLECT_U);
        return true;
    case S4ST_DAMAGE_FLY_REFLECT_D:
        floor_reflect_enter(w, e);
        return true;
    case S4ST_PASSIVE_WALL: case S4ST_PASSIVE_WALL_JUMP: {
        // ref: msc script_1705 / 1706 (the tech), 1710 / 1711 (its jump), 1721: kinetic 0x33 (still) for common 0x84 frames, facing away from the
        // wall (script_1719), the hitstun gone; intangible for common 0x85 frames from each (sys 0x2D 2: mech_wall_fox_r475 475, _wj 478 again,
        // _wj2 476), the tech also over its motion's first 20 (mech_wall_fox_r475: the body's state to 494); the jump out of the tech goes on from
        // the tech's frame (mech_wall_fox_wj 478: frame 2)
        const bool jump = status == S4ST_PASSIVE_WALL_JUMP;
        const s32 prev_motion = x->motion;
        const f32 prev_frame = x->frame;
        sm4sh_change_kinetic(w, e, S4KT_RESET);
        face_off_wall(e);
        x->hitstun = 0;
        sm4sh_change_motion(w, e, jump ? M_PASSIVE_WALL_JUMP : M_PASSIVE_WALL, jump && prev_motion == M_PASSIVE_WALL ? prev_frame : 0.0F, 1.0F);
        x->sf[0] = cp(w, e, CP_PASSIVE_STILL) - 1.0F;   // (the main's per-frame part runs once in its set-up: 5 -> 4)
        e->hit.body.intangible = (s32)cp(w, e, CP_PASSIVE_XLU);
        e->hit.body.timed = (u8)(SM_HURT_NORMAL + 2);   // (shown from this frame: sm4sh_cliff.c body_timed)
        e->hit.body.state = jump ? SM_HURT_NORMAL : SM_HURT_INTANGIBLE;
        return true;
    }
    case S4ST_PASSIVE_CEIL:   // ref: msc script_1715 / 1716 / 1721: kinetic 0x33, PassiveCeil; intangible over the motion's vl window
        // (no timer: the probe's counter stays 0) (frames 0 .. 16 for Peach's 1 .. 18: mech_ceil4_d464j500a1_t520 521 .. 537)
        sm4sh_change_kinetic(w, e, S4KT_RESET);
        x->hitstun = 0;
        sm4sh_change_motion(w, e, M_PASSIVE_CEIL, 0.0F, 1.0F);
        ceiling_place(w, e);
        e->hit.body.state = SM_HURT_INTANGIBLE;
        // (a tech on the tick the launch's stop ends: the probe reads no launch that tick, the reaction being over; mech_ceil4_d464j500a1_t520 521)
        for (u32 i = 0; i < w->hitlog.n; i++) {
            HitEvent *ev = &w->hitlog.ev[i];
            if (ev->kind != S4_HEV_LAUNCH || ev->victim != (s8)entity_index(w, e)) continue;
            memmove(ev, ev + 1, sizeof *ev * (w->hitlog.n - i - 1));
            w->hitlog.n--;
            break;
        }
        return true;
    case S4ST_STOP_WALL:
        // ref: msc script_633 (pre: the ground, kinetic 0x33), 1721 (its init for 0x69: motion 0xFF from frame 0 at rate 1, the facing kept;
        // its sys 0xC 3 call and its ControlModule 0x2714 0xD are unbound natives here). The common check script_642 goes to it on the ground
        // touching a wall ahead (GroundModule::is_touch 2 / 4) faster than fighter_param 3; Ike's Quick Draw asks it from his own MSC. Before,
        // nothing ran it and he stood in it for good (fuzz, cross softlock ike 105)
        sm4sh_change_kinetic(w, e, S4KT_RESET);
        sm4sh_change_motion(w, e, M_STOP_WALL, 0.0F, 1.0F);
        return true;
    case S4ST_WALL_CLING_JUMP: {   // ref: msc script_666 / 667 -> 504 (JumpAerial's main without the jump's count): kinetic 0x2B, JumpAerialF / B by the stick
        sm4sh_change_kinetic(w, e, S4KT_CLING_JUMP);
        bool back = x->pad.stick[0] * (f32)-e->posture.facing >= cp(w, e, SM4SH_CP_JUMP_NEUTRAL_X);
        sm4sh_change_motion(w, e, back ? S4M_JUMP_AERIAL_B : S4M_JUMP_AERIAL_F, 0.0F, 1.0F);
        return true;
    }
    default:
        return false;
    }
}

// The hold on the wall (sys 0x1A 0x2719): on WallClingWait's second frame the body is drawn against the wall it holds, its side toward the
// wall touching it (Sheik: x -89.72 -> -88.91, the upright wall at -86.9 and her side 2.01 out; mech_cling_sheik 449). The game also sets her
// 0.48 lower there, which is not modelled (divergence sm4sh.wall.cling-attach).
static void attach(World *w, Entity *e)
{
    const Diamond d = e->coll.diamond;
    Sm4shExt *x = sm4sh_ext(e);
    const Stage *st = world_stage(w);
    s32 line = x->cling_line;
    if (!st || line < 0 || line >= st->nlines || st->lines[line].nverts < 2) return;
    Vec2 a = stage_line_vert(st, line, 0), b = stage_line_vert(st, line, st->lines[line].nverts - 1);
    f32 y = e->posture.pos.y + d.side_y;
    f32 t = b.y != a.y ? (y - a.y) / (b.y - a.y) : 0.0F;
    if (t < 0.0F) t = 0.0F;
    if (t > 1.0F) t = 1.0F;
    f32 wx = a.x + (b.x - a.x) * t;
    // (the wall is behind the fighter, who faces away from it)
    e->posture.pos.x = e->posture.facing < 0 ? wx - d.right : wx - d.left;
}


bool sm4sh_wall_exec(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    switch (x->status) {
    case S4ST_WALL_JUMP: case S4ST_PASSIVE_WALL: case S4ST_PASSIVE_WALL_JUMP:   // ref: msc script_645, 1707, 1712: the still frames count down
        if (x->sf[0] > 0.0F) x->sf[0] -= 1.0F;
        return true;
    case S4ST_DAMAGE_FLY_REFLECT_LR: case S4ST_DAMAGE_FLY_REFLECT_U:
        // ref: msc script_907: the wait before another bounce counts down; the stop's frames (script_781 / 782): at its end both energies move
        // again and the motion plays (mech_wall_fox_none 483)
        if (x->refl_wait > 0) x->refl_wait--;
        if (x->refl_stop > 0 && --x->refl_stop == 0) {
            sm4sh_energy_enable(e, S4_KE_GRAVITY, true);
            sm4sh_energy_enable(e, S4_KE_DAMAGE, true);
            x->rate = 1.0F;
        }
        return true;
    case S4ST_WALL_CLING_WAIT:   // ref: msc script_655: the cling's frames count down
        if (x->sf[0] > 0.0F) x->sf[0] -= 1.0F;
        if (x->status_frame == 1) attach(w, e);
        // fallthrough
    case S4ST_WALL_CLING:
        if (x->pad.stick[1] < cp(w, e, CP_STICK_NEUTRAL_Y)) sm4sh_sflag_set(x, SF_STICK_LOW, true);
        return true;
    default:
        return false;
    }
}

// ref: msc script_1724 (the cling's angle test, the wall's angle of script_1723): the held wall out of common 0xB8 .. 0xB9 lets go -> Fall.
static bool cling_angle_out(World *w, Entity *e)
{
    const Sm4shExt *x = sm4sh_cext(e);
    const Stage *st = world_stage(w);
    s32 line = x->cling_line;
    if (!st || line < 0 || line >= st->nlines || st->lines[line].nverts < 2) return false;
    Vec2 a = stage_line_vert(st, line, 0), b = stage_line_vert(st, line, st->lines[line].nverts - 1);
    f32 dx = b.x - a.x, dy = b.y - a.y, l = sm_sqrtf(dx * dx + dy * dy);
    if (l < 1e-6F) return false;
    // (the line's normal toward the fighter, who faces away from the wall: the angle script_98 / 1723 make of it, 0 for an upright wall)
    Vec2 n = { -dy / l, dx / l };
    if (n.x * (f32)e->posture.facing < 0.0F) n.x = -n.x, n.y = -n.y;
    const s32 side = e->posture.facing > 0 ? 1 : -1;
    f32 ang = atan2f(n.x, n.y) * (f32)-side * 180.0F / 3.14159F + 90.0F;
    return !(ang < cp(w, e, CP_CLING_ANGLE_MAX) && ang > cp(w, e, CP_CLING_ANGLE_MIN));
}

// The cling's exits (ref: msc script_651 for WallCling, 656 for WallClingWait, in their order): the ground (WallClingWait: the floor) -> Wait,
// WallClingWait's ceiling and its frames out -> Fall; the jump button or a flick up -> WallJump (WallClingWait: the cling's jump 0x70); the stick
// away past common 0xAF -> WallJump (WallClingWait's 0x6E, which gives way to WallJump the same frame: mech_cling_sheik_away 470); the stick down
// past common 0x46 -> WallClingFall (0x6F: mech_cling_sheik_down 455); WallCling's own end; an attack -> the aerial (script_56; an item in the
// hand is thrown, script_53: mech_cling_sheik_nair / _bair 455); the wall's angle out of range -> Fall. No special (mech_cling_sheik_spn).
static bool cling_exits(World *w, Entity *e, bool wait)
{
    Sm4shExt *x = sm4sh_ext(e);
    // (held to the wall, sys 0x1A 0x2719: the fighter does not move, so the frame's move touches nothing; the wall is kept)
    if (e->situation == SM_GROUND) { x->next_status = S4ST_WAIT; return true; }
    if (wait && (e->coll.mask_stat & SM_COLL_CEIL)) { x->next_status = S4ST_FALL; return true; }
    if (wait && x->sf[0] <= 0.0F) { x->next_status = S4ST_FALL; return true; }
    bool flick = x->pad.stick[1] >= cp(w, e, CP_STICK_FLICK_Y) && sm4sh_sflag(x, SF_STICK_LOW);
    s32 next = -1;
    if ((x->pad.cmd & S4_CMD_JUMP_BUTTON) || flick) next = wait ? S4ST_WALL_CLING_JUMP : S4ST_WALL_JUMP;
    else if (x->pad.stick[0] * (f32)e->posture.facing >= cp(w, e, CP_WALL_STICK)) next = wait ? S4ST_WALL_CLING_OFF : S4ST_WALL_JUMP;
    else if (x->pad.stick[1] <= cp(w, e, CP_STICK_DOWN_Y)) next = S4ST_WALL_CLING_FALL;
    if (next < 0) {
        if (!wait && (x->motion_ended || x->frame >= CLING_WAIT_FRAME)) return false;   // (WallCling's own end comes before the attacks)
        if ((x->pad.cmd & S4_CMD_ATTACK_AIR) && sm4sh_air_attack_group(w, e)) return true;
        if (cling_angle_out(w, e)) next = S4ST_FALL;
    }
    if (next < 0) return false;
    x->next_status = next;
    sm4sh_pad_clear_commands(e);
    return true;
}

bool sm4sh_wall_main(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    switch (x->status) {
    case S4ST_WALL_JUMP:   // ref: msc script_645 / 646: the still frames out -> kinetic 0x29 (the jump) and the air group; the motion's end -> Fall
        if (x->motion_ended) { x->next_status = S4ST_FALL; return true; }
        if (x->sf[0] <= 0.0F && x->kinetic_type == S4KT_RESET) sm4sh_change_kinetic(w, e, S4KT_WALL_JUMP);
        if (x->sf[0] <= 0.0F) sm4sh_group_air(w, e);
        return true;
    case S4ST_WALL_CLING:   // ref: msc script_651: the motion's end (or its script's flag 0xE) -> WallClingWait
        if (cling_exits(w, e, false)) return true;
        if (x->motion_ended || x->frame >= CLING_WAIT_FRAME) x->next_status = S4ST_WALL_CLING_WAIT;
        return true;
    case S4ST_WALL_CLING_OFF:   // (mech_cling_sheik_away 470: WallJump with 0x6E as the status before it)
        x->next_status = S4ST_WALL_JUMP;
        return true;
    case S4ST_WALL_CLING_WAIT:   // ref: msc script_656
        cling_exits(w, e, true);
        return true;
    case S4ST_WALL_CLING_FALL:   // ref: msc script_664: the air group (script_51) and the landing, the motion's end -> Fall
        if (e->situation == SM_GROUND) { x->next_status = S4ST_LANDING; return true; }
        if (sm4sh_group_air(w, e)) return true;
        if (x->motion_ended) x->next_status = S4ST_FALL;
        return true;
    case S4ST_DAMAGE_FLY_REFLECT_D:
        // ref: msc script_916: on its second frame the tumble's motion by the launch (DamageFlyTop / N, script_870's rate); the motion over -> DamageFall's
        // motion, which with the hitstun out goes to DamageFall; the floor's tech or the knockdown (its own bounce is not taken again); the hitstun's cancel
        if (x->status_frame == 1) sm4sh_damage_fly_motion(w, e);
        // fallthrough
    case S4ST_DAMAGE_FLY_REFLECT_LR: case S4ST_DAMAGE_FLY_REFLECT_U: {
        // ref: msc script_902 (the wall's), 911 (the ceiling's): the floor -> DownBound (script_801 -> 809 -> 811, as the tumble's); the motion
        // over -> DamageFall's motion, which with the hitstun out goes to DamageFall (the launch flying on); the techs; the hitstun's cancel; the
        // other surfaces' bounces (the wall's: a ceiling, then another wall; the ceiling's: a wall)
        if (e->situation == SM_GROUND) { x->next_status = sm4sh_wall_floor(w, e); return true; }
        if (x->motion != S4M_DAMAGE_FALL && x->motion_ended) sm4sh_change_motion(w, e, S4M_DAMAGE_FALL, 0.0F, 1.0F);
        if (x->motion == S4M_DAMAGE_FALL && x->hitstun <= 0) {
            Sm4shEnergy dmg = x->en[S4_KE_DAMAGE];
            sm4sh_change_status(w, e, S4ST_DAMAGE_FALL);
            x->en[S4_KE_DAMAGE] = dmg;
            sm4sh_energy_enable(e, S4_KE_DAMAGE, true);
            return true;
        }
        const bool floor = x->status == S4ST_DAMAGE_FLY_REFLECT_D;   // (the floor's bounce turns the walls' and the ceiling's terms off: script_915)
        if (!floor && sm4sh_wall_fly_check(w, e)) return true;
        if (x->hitstun <= 0 && x->sf[6] != 0.0F && sm4sh_group_air(w, e)) return true;   // (script_801's air group, as the tumble's: sm4sh_damage.c)
        if (x->hitstun <= 0) x->sf[6] = 1.0F;
        if (!floor) reflect_check(w, e, true, x->status == S4ST_DAMAGE_FLY_REFLECT_LR);
        return true;
    }
    case S4ST_PASSIVE_WALL: case S4ST_PASSIVE_WALL_JUMP: {
        // ref: msc script_1708 / 1713: the landing and the ledge (script_49); the tech: the jump pressed within common 0x81 frames or the stick up
        // past common 0x1F while the still frames last -> PassiveWallJump (mech_wall_fox_wj 478); the still frames out -> kinetic 0x27 / 0x28;
        // the motion's end -> Fall
        const bool jump = x->status == S4ST_PASSIVE_WALL_JUMP;
        if (e->situation == SM_GROUND) { x->next_status = S4ST_LANDING; return true; }
        if (sm4sh_cliff_check(w, e)) return true;
        if (!jump && x->sf[0] > 0.0F && ((f32)x->jump_age < cp(w, e, CP_TECH_WINDOW) || x->pad.stick[1] >= cp(w, e, CP_STICK_FLICK_Y))) {
            x->next_status = S4ST_PASSIVE_WALL_JUMP;
            sm4sh_pad_clear_commands(e);
            return true;
        }
        if (x->sf[0] <= 0.0F && x->kinetic_type == S4KT_RESET) sm4sh_change_kinetic(w, e, jump ? S4KT_PASSIVE_WALL_JUMP : S4KT_PASSIVE_WALL);
        if (x->motion_ended) x->next_status = S4ST_FALL;
        if (!jump) e->hit.body.state = x->frame < PASSIVE_WALL_XLU_FRAMES || e->hit.body.intangible > 0 ? SM_HURT_INTANGIBLE : SM_HURT_NORMAL;
        return true;
    }
    case S4ST_STOP_WALL:   // ref: msc script_636: in the air -> Fall; on the ground, the motion's end -> Wait
        if (e->situation != SM_GROUND) { x->next_status = S4ST_FALL; return true; }
        if (x->motion_ended) x->next_status = S4ST_WAIT;
        return true;
    case S4ST_PASSIVE_CEIL: {   // ref: msc script_1717: the motion's end -> Fall
        if (x->motion_ended) x->next_status = S4ST_FALL;
        const Sm4shMotionDef *m = sm4sh_motion_def(w, e, x->motion);
        const bool xlu = m && m->xlu_start > 0 && x->frame >= (f32)m->xlu_start - 1.0F && x->frame < (f32)m->xlu_end - 1.0F;
        e->hit.body.state = xlu || e->hit.body.intangible > 0 ? SM_HURT_INTANGIBLE : SM_HURT_NORMAL;
        return true;
    }
    default:
        return false;
    }
}

// The per-frame counts: the same side's wait, the double jump's, the cling's; the ground gives the side and the clings back.
void sm4sh_wall_tick(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    (void)w;
    // the guard's and the jump's presses (ControlModule 0x2722 3 / 2, 0x2723 3): the frames since each count outside a damage stop; a guard press
    // sets the gap since the one before, a press in the stop a gap of 0 (mech_wall_fox_r468, _r472, _jump: 1 and 0 at 474, the first press of each)
    // (the stop's last frame, the probe's hitlag 1, counts as out of it: a press there techs the floor at once, gap 0xFE, mech_floor_captain_t451 453)
    const bool stop = x->stop_victim > 2;
    if (!stop && x->guard_age < 254) x->guard_age++;
    if (!stop && x->jump_age < 254) x->jump_age++;
    if (x->pad.trigger & 0x8) x->guard_gap = stop ? 0 : x->guard_age, x->guard_age = 0;
    if (x->pad.trigger & 0x4) x->jump_age = 0;
    if (x->wall_lock > 0) x->wall_lock--;
    if (x->wall_nojump > 0) x->wall_nojump--;
    if (x->cling_cool > 0 && x->status != S4ST_WALL_CLING && x->status != S4ST_WALL_CLING_WAIT) x->cling_cool--;
    if (e->situation != SM_AIR) x->wall_side = 0, x->cling_count = 0, x->refl_count = 0;   // (the bounces' count: cleared natively, taken as the ground)
}

// The cling's end (ref: msc script_652 / 657): the wait before the next (int 0xB = common 0xBD).
void sm4sh_wall_leave(World *w, Entity *e, s32 old_status)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (old_status == S4ST_WALL_CLING || old_status == S4ST_WALL_CLING_WAIT) x->cling_cool = (u8)cp(w, e, CP_CLING_COOL);
    // (the bounce's surface is its status's int 0x11000001; its stop ends with it, script_903 -> 782)
    if (is_reflect(old_status)) x->refl_side = 0, x->refl_stop = 0;
    if ((old_status == S4ST_PASSIVE_WALL && x->status != S4ST_PASSIVE_WALL) || old_status == S4ST_PASSIVE_CEIL) e->hit.body.state = SM_HURT_NORMAL;
}
