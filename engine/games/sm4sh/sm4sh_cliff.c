// sm4sh_cliff.c — Smash 4's ledge: the catch, the ledge statuses and their options, the regrab lockout and
// the catch's intangibility, ledge trumping; and the two air statuses a ledge leads into, DamageFall (the
// hang timer ran out) and CliffRobbed (trumped).
//
// Read from the MSC (Mario's 1.1.7 mario.mscsb; `// ref: msc script_N`): the status tables give 0x72
// CliffCatchMove, 0x73 CliffCatch, 0x74 CliffWait, 0x75 CliffAttack, 0x76 CliffClimb, 0x77 CliffEscape,
// 0x78 / 0x79 / 0x7A CliffJump1 / 2 / 3, 0x108 CliffRobbed. What is native (GroundModule's catch test, where
// the catch puts the fighter, the ledge placement) is fitted to the Cemu probe's ledge traces
// (tests/sm4sh/ledge_*.txt; claims sm4sh.cliff.*). Smash 4 has no slow ledge options: every fighter's motion
// table has only the Quick getup, attack, roll and jump, and no status reads common param 110 ("CliffSlow").
#include <stdio.h>
#include <string.h>

#include "sm4sh_fighters.h"
#include "sm4sh_hit.h"
#include "sm4sh_msc.h"
#include "sm4sh_status.h"

// fighter_param_common fields (claim sm4sh.cliff.params)
enum {
    CP_JUMP_STICK_Y = 31,          // 0.6625: the flick up that jumps from the ledge
    CP_JUMP_FLICK_Y = 32,          // 4
    CP_CLIFF_STICK_Y = 108,        // -0.66: holding the stick down past it catches no ledge
    CP_CLIFF_MOVE_FRAMES = 109,    // 2: CliffCatchMove's frames
    CP_CLIFF_WAIT_FRAMES = 111,    // 360: the hang time (x fighter param 252)
    CP_CLIFF_STICK = 113,          // 0.25: CliffWait reads the stick past it
    CP_CLIFF_CLIMB_ANGLE = 114,    // 0.8727 (50 deg): the getup's stick angle
    CP_CLIFF_NO_CATCH = 115,       // 54: the regrab lockout
    CP_XLU_AIR_MAX = 118,          // 60: the catch's intangibility from the air time, at most
    CP_XLU_AIR_FRAMES = 119,       // 300: ... reached after this many frames in the air
    CP_XLU_DAMAGE_MAX = 120,       // 44: ... from the damage, at 0%
    CP_XLU_DAMAGE = 121,           // 120: ... gone at this percent
    CP_XLU_MIN = 122,              // 4: the least
    CP_ROBBED_FRAMES = 125,        // 28: CliffRobbed's motion is stretched to this many frames
};
enum { FP_CLIFF_WAIT_MUL = 252, CP_DAMAGE_FALL_RAMP = 288 };
// status flags (0x21000000 | n) CliffWait's exec sets for its main (ref: msc script_199)
enum { SF_CLIMB = 0xD, SF_DROP = 0xE, SF_TIMEOUT = 0xF, SF_NEUTRAL = 0x10, SF_JUMP = 0x11, SF_ROBBED = 0x13 };

static f32 cp(World *w, Entity *e, u32 k) { return sm4sh_cp(w, e, k); }
// CliffCatchMove ends once the ground shape's top (sys 0x1B selector 0x11, the world y) reaches the ledge's height (selector 2;
// claim sm4sh.cliff.catch-move). The shape is the one the tick's ground update left: on the catch's tick the air pose's top at the
// position the fighter caught from (sm4sh_cliff_enter), on the step's ticks CliffCatch frame 0's top measured from its TransN (Fox
// 10.682, Mario 5.804 above the position in every systrace).
static bool catch_move_reached(World *w, Entity *e)
{
    const Sm4shExt *x = sm4sh_cext(e);
    const Vec3 t = sm4sh_trans_at(w, e, x->motion, x->frame);
    return e->posture.pos.y + x->jtop - t.y * sm4sh_fp(w, e, SM4SH_FP_SIZE) >= x->cliff_pos.y;
}

bool sm4sh_is_cliff_status(s32 s) { return s >= S4ST_CLIFF_CATCH_MOVE && s <= S4ST_CLIFF_JUMP3; }

// Another fighter that caught this ledge while this one was still in CliffCatchMove / CliffCatch (no flag then): it robs this one on
// the tick after it reaches CliffWait (mech_ceil3_d446j485a1: Peach catches at 384, Fox at 395, Peach's CliffWait at 404, CliffRobbed
// 0x108 at 405; claim sm4sh.cliff.trump-late)
static bool held_by_other(const World *w, const Entity *e)
{
    const Sm4shExt *x = sm4sh_cext(e);
    for (s32 k = 0; k < w->nentities; k++) {
        const Entity *o = &w->entities[k];
        if (o == e || o->kind != SM_KIND_FIGHTER || !entity_peer(o, e)) continue;
        const Sm4shExt *ox = sm4sh_cext(o);
        if (ox->cliff_line == x->cliff_line && (ox->status == S4ST_CLIFF_CATCH_MOVE || ox->status == S4ST_CLIFF_CATCH)) return true;
    }
    return false;
}

static void change(Entity *e, s32 s, bool clear)
{
    sm4sh_ext(e)->next_status = s;
    if (clear) sm4sh_pad_clear_commands(e);
}

// The timed whole-body states shown with the scripted one (sm4sh_body_status takes the stronger).
static void body_timed(Entity *e)
{
    HitBody *b = &e->hit.body;
    b->timed = (u8)(SM_HURT_NORMAL + (b->intangible > 0 ? 2 : b->invincible > 0 ? 1 : 0));
}

void sm4sh_cliff_tick(World *w, Entity *e)
{
    (void)w;
    Sm4shExt *x = sm4sh_ext(e);
    HitBody *b = &e->hit.body;
    if (x->cliff_no_catch > 0) x->cliff_no_catch--;
    if (b->intangible > 0) b->intangible--;
    if (b->invincible > 0) b->invincible--;
    body_timed(e);
}

// --- the catch -------------------------------------------------------------------------------------------------
// The skeleton's hip (joint 3, HipN) in the world with the fighter at `pos` in its current pose.
static Vec3 hip_world(const World *w, const Entity *e)
{
    const Sm4shChar *c = sm4sh_char(w, e);
    Mat43 m[SM_MAX_BONES];
    u32 n = sm4sh_pose_world_raw(w, e, m);   // (the ledge catch: unstretched, the wide rule leaves the environment alone)
    s16 hip = sm4sh_joint_bone(c, 3);
    if (hip < 0 || (u32)hip >= n) return e->posture.pos;
    return v3(m[hip].m[3][0], m[hip].m[3][1], m[hip].m[3][2]);
}

// The ledges a fighter facing `lr` can catch: a floor line's left end facing right, its right end facing left.
static bool ledge_corner(const World *w, s32 line, s32 lr, Vec2 *p)
{
    const Stage *st = world_stage(w);
    const StageLine *l = &st->lines[line];
    if (l->kind != SM_LINE_FLOOR || world_line_absent(w, st, line)) return false;
    if (lr > 0) return (world_line_flags(w, st, line, 0) & SM_SURF_LEDGE_L) && env_floor_edge_l(w, line, p);
    return (world_line_flags(w, st, line, l->nverts - 2) & SM_SURF_LEDGE_R) && env_floor_edge_r(w, line, p);
}

bool sm4sh_cliff_corner(const World *w, s32 line, s32 lr, Vec2 *p) { return ledge_corner(w, line, lr, p); }

// ref: msc script_51 (the air statuses' ledge check, in the air group after the landing): in the air, the
// stick not held down past common 108, no regrab lockout (instance int 3), and GroundModule's catch test.
// The test is native; fitted (claim sm4sh.cliff.catch-box): a ledge the fighter faces whose corner is
// within the catch box, fighter_param_vl group 6 row 0 {x, y, w, h}: forward x..x+w, above the feet y..y+h,
// measured from the position after this frame's move. A ledge another fighter holds is caught all the same:
// the holder is trumped (CliffRobbed) if it hangs (claim sm4sh.cliff.trump).
static bool cliff_check(World *w, Entity *e, bool rising_ok)
{
    Sm4shExt *x = sm4sh_ext(e);
    const Sm4shChar *c = sm4sh_char(w, e);
    const Stage *st = world_stage(w);
    if (!st || e->situation != SM_AIR || x->cliff_no_catch > 0 || c->cliff_box[2] <= 0.0F) return false;
    if (x->pad.stick[1] <= cp(w, e, CP_CLIFF_STICK_Y)) return false;
    // only falling (the probe: Mario's double jump rises through the box without a catch and catches once
    // his speed turns down; ledge_rise)
    f32 sp[2];
    sm4sh_sum_speed(e, sp);
    if (sp[1] > 0.0F && !rising_ok) return false;
    // A ledge behind is caught as well, up to row 1's width behind at the same heights (fitted, claim
    // sm4sh.cliff.catch-back: Mario under Final Destination's ledge with his back to it, mech_ledge_back_*;
    // Pit drifting back to it, fly_pit 507); the catch turns the fighter to face the ledge.
    // (the behind only in a status whose set-up asks for both sides: init_settings' cliff check 4 (Fall, the jumps, DamageFall); 3 is the front
    // alone (WallClingFall, the wall techs: Sheik let go of the cling with the ledge 7.7 behind her does not catch it, mech_cling_sheik_down 470))
    // (an approximate special's own status asks the same way: Sheik's Bouncing Fish kick, 0x15F with cliff check 1, falls past the ledge behind her,
    // sp_sheik_lw_air 436 ..; claim sm4sh.sheik.fish-leap)
    const bool front = (x->mw.cliff_kind == 1 || x->mw.cliff_kind == 3) && sm4sh_msc_status(w, e, x->status) && sm4sh_msc_approx(w, e);
    const bool back = x->status != S4ST_WALL_CLING_FALL && x->status != S4ST_PASSIVE_WALL && x->status != S4ST_PASSIVE_WALL_JUMP && !front;
    const s32 face = e->posture.facing;
    s32 best = -1, lr = face;
    Vec2 bp = { 0.0F, 0.0F };
    f32 bd = 0.0F;
    for (s32 side = 1; side >= (back ? -1 : 1); side -= 2) {
        const s32 l = face * side;
        const f32 x0 = side > 0 ? c->cliff_box[0] : -c->cliff_box[4] - c->cliff_box[6];
        const f32 x1 = side > 0 ? c->cliff_box[0] + c->cliff_box[2] : -c->cliff_box[4];
        if (x1 <= x0) continue;
        for (s32 i = 0; i < st->nlines; i++) {
            Vec2 p;
            if (!ledge_corner(w, i, l, &p)) continue;
            f32 fx = (p.x - e->posture.pos.x) * (f32)face, fy = p.y - e->posture.pos.y;
            if (fx < x0 || fx > x1) continue;
            if (fy < c->cliff_box[1] || fy > c->cliff_box[1] + c->cliff_box[3]) continue;
            f32 d = fx * fx + fy * fy;
            if (best < 0 || d < bd) best = i, bp = p, bd = d, lr = l;
        }
    }
    if (best < 0) return false;
    // A fighter that caught this ledge on this same frame (the tiebreak rule only; otherwise both keep
    // it): the draw decides (sm_ledge_tie). It keeps the ledge, or e takes it and it is robbed at once.
    for (s32 k = 0; k < w->nentities; k++) {
        Entity *o = &w->entities[k];
        if (o == e || o->kind != SM_KIND_FIGHTER || !entity_peer(o, e) || !sm_ledge_caught_now(w, o)) continue;
        if (sm4sh_ext(o)->cliff_line != best || !sm4sh_is_cliff_status(sm4sh_ext(o)->status)) continue;
        if (!sm_ledge_tie(w, o, e)) return false;
        sm4sh_change_status(w, o, S4ST_CLIFF_ROBBED);
    }
    // another game's fighter on it (research/crossgame.md §1.5): xgame.ledge_trump TRUMP lets it go into its
    // own game's trumped reaction or fall; EXCLUSIVE keeps the ledge its
    if (!xg_ledge_catch(w, e, best, lr)) return false;
    // ledge trumping: a fighter hanging from it is robbed of it (its CliffWait's main sees the flag)
    for (s32 k = 0; k < w->nentities; k++) {
        Entity *o = &w->entities[k];
        if (o == e || o->kind != SM_KIND_FIGHTER || !entity_peer(o, e)) continue;
        Sm4shExt *ox = sm4sh_ext(o);
        if (ox->cliff_line == best && ox->status == S4ST_CLIFF_WAIT) sm4sh_sflag_set(ox, SF_ROBBED, true);
    }
    x->cliff_line = best;
    x->cliff_pos = bp;
    x->cliff_lr = (s8)lr;
    // where the catch puts the fighter (claim sm4sh.cliff.catch-pos; msc script_204 keeps joint 3 in place
    // across the change to CliffCatch's first frame): the hip as posed now, less the hip in that frame. The
    // fall's lean (its second motion) doesn't count (the probe: Fox caught out of a leaning Fall)
    f32 lw = x->lean_w;
    x->lean_w = 0.0F;
    Vec3 h0 = hip_world(w, e);
    s32 m0 = x->motion, bn = x->blend_n, bb = x->blend_b;
    f32 f0 = x->frame;
    x->motion = S4M_CLIFF_CATCH, x->frame = 0.0F, x->blend_n = x->blend_b = 0;
    // (a ledge behind: the fighter turned to it, CliffCatch's frame 0 posed facing it; mech_ledge_back_*)
    e->posture.facing = lr;
    x->model_lr = (s8)lr;
    Vec3 h1 = hip_world(w, e);
    x->motion = m0, x->frame = f0, x->blend_n = (u8)bn, x->blend_b = (u8)bb;
    x->lean_w = lw;
    x->cliff_catch_pos = v3(e->posture.pos.x + h0.x - h1.x, e->posture.pos.y + h0.y - h1.y, e->posture.pos.z);
    change(e, S4ST_CLIFF_CATCH_MOVE, true);
    sm_ledge_catch_mark(w, e);   // for a same-frame catch of this ledge (the tiebreak rule)
    return true;
}

// --- set-up ----------------------------------------------------------------------------------------------------

// The ledge options' intangibility: the motion's vl window [start - 1, end - 1) (claim sm4sh.cliff.option-xlu:
// Mario's CliffClimbQuick, vl 1..34, is intangible on frames 0..32).
static void option_xlu(World *w, Entity *e, f32 frame)
{
    const Sm4shMotionDef *m = sm4sh_motion_def(w, e, sm4sh_cext(e)->motion);
    u8 xa = m ? m->xlu_start : 0, xb = m ? m->xlu_end : 0;
    bool xlu = xa > 0 && frame >= (f32)xa - 1.0F && frame < (f32)xb - 1.0F;
    e->hit.body.state = (u8)(SM_HURT_NORMAL + (xlu ? 2 : 0));
}

// ref: msc script_197 (CliffWait's part): the catch's intangibility when instance flag 0x59 allows it:
// common 118 x air frames / common 119 (at most 118) plus common 120 - 120 x percent / common 121 (at
// least 0), truncated, at least common 122 (claim sm4sh.cliff.catch-xlu)
static s32 catch_xlu(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    f32 amax = cp(w, e, CP_XLU_AIR_MAX), dmax = cp(w, e, CP_XLU_DAMAGE_MAX);
    f32 a = amax * ((f32)x->air_frames / cp(w, e, CP_XLU_AIR_FRAMES));
    if (a > amax) a = amax;
    else if (a < 0.0F) a = 0.0F;
    f32 d = dmax - dmax * (e->fighter.percent / cp(w, e, CP_XLU_DAMAGE));
    if (d > dmax) d = dmax;
    else if (d < 0.0F) d = 0.0F;
    s32 n = (s32)(a + d);
    s32 lo = (s32)cp(w, e, CP_XLU_MIN);
    return n < lo ? lo : n;
}

bool sm4sh_cliff_enter(World *w, Entity *e, s32 status)
{
    Sm4shExt *x = sm4sh_ext(e);
    switch (status) {
    case S4ST_CLIFF_CATCH_MOVE: {
        // ref: msc script_147 (pre: the ledge, kinetic 0x14), 203/204 (init: CliffCatch's motion held at frame
        // 0 at the catch position), 158 (common 109 frames): a fixed step to where CliffCatch's frame 0
        // places the fighter
        sm4sh_set_situation(w, e, SM_LEDGE);
        sm4sh_change_kinetic(w, e, S4KT_CLIFF_MOVE);
        sm4sh_change_motion(w, e, S4M_CLIFF_CATCH, 0.0F, 0.0F);
        // (the catch's own tick: the shape is still the air pose's where the fighter caught from; reached, the main goes to
        // CliffCatch at once: Meta Knight, fly_metaknight 504; Peach, mech_ceil4_* 384; Fox 0.65 above, nrm_samus_dash 491)
        const bool reached = e->posture.pos.y + x->jtop >= x->cliff_pos.y;
        e->posture.pos = x->cliff_catch_pos;
        x->cliff_count = (s32)cp(w, e, CP_CLIFF_MOVE_FRAMES);
        Vec2 t = sm4sh_cliff_target(w, e);
        f32 n = x->cliff_count > 0 ? (f32)x->cliff_count : 1.0F;
        x->cliff_step = (Vec2){ (t.x - e->posture.pos.x) / n, (t.y - e->posture.pos.y) / n };
        if (reached) x->cliff_count = 0;
        return true;
    }
    case S4ST_CLIFF_CATCH:   // ref: msc script_148 (pre: kinetic 0x15), 162 (the motion on at rate 1), 197
        sm4sh_set_situation(w, e, SM_LEDGE);
        sm4sh_change_kinetic(w, e, S4KT_CLIFF);
        if (x->motion == S4M_CLIFF_CATCH) x->rate = 1.0F;
        else sm4sh_change_motion(w, e, S4M_CLIFF_CATCH, 0.0F, 1.0F);
        if (x->cliff_xlu_ok) e->hit.body.state = SM_HURT_NORMAL + 2;   // (sys 0x2D selector 0: intangible)
        x->cliff_held = 1;
        return true;
    case S4ST_CLIFF_WAIT:   // ref: msc script_149, 166, 197
        sm4sh_set_situation(w, e, SM_LEDGE);
        sm4sh_change_kinetic(w, e, S4KT_CLIFF);
        sm4sh_change_motion(w, e, S4M_CLIFF_WAIT, 0.0F, 1.0F);
        x->cliff_count = (s32)(cp(w, e, CP_CLIFF_WAIT_FRAMES) * sm4sh_fp(w, e, FP_CLIFF_WAIT_MUL));
        if (x->cliff_xlu_ok) {
            e->hit.body.intangible = catch_xlu(w, e);
            body_timed(e);
            x->cliff_xlu_ok = 0;
        }
        x->cliff_held = 1;
        return true;
    case S4ST_CLIFF_ATTACK: case S4ST_CLIFF_CLIMB: case S4ST_CLIFF_ESCAPE: case S4ST_CLIFF_JUMP1: {
        // ref: msc script_150..153 (pre: kinetic 0x16, CliffJump1 0x15), 168, 170, 172, 174
        s32 m = status == S4ST_CLIFF_ATTACK ? S4M_CLIFF_ATTACK : status == S4ST_CLIFF_CLIMB ? S4M_CLIFF_CLIMB
              : status == S4ST_CLIFF_ESCAPE ? S4M_CLIFF_ESCAPE : S4M_CLIFF_JUMP1;
        sm4sh_set_situation(w, e, SM_LEDGE);
        sm4sh_change_kinetic(w, e, status == S4ST_CLIFF_JUMP1 ? S4KT_CLIFF : S4KT_CLIFF_GROUND);
        sm4sh_change_motion(w, e, m, 0.0F, 1.0F);
        option_xlu(w, e, 0.0F);
        x->cliff_held = 1;
        return true;
    }
    case S4ST_CLIFF_JUMP2: case S4ST_CLIFF_JUMP3:
        // ref: msc script_154/155 (pre: the air, kinetic 4 / 5), 176: from the ledge's corner, as a
        // fighter leaving the ground stands (claim sm4sh.ground.leave-y)
        e->posture.pos.x = x->cliff_pos.x;
        e->posture.pos.y = x->cliff_pos.y + 0.02F;
        sm4sh_set_situation(w, e, SM_AIR);
        sm4sh_change_kinetic(w, e, status == S4ST_CLIFF_JUMP2 ? S4KT_CLIFF_JUMP : S4KT_CLIFF_JUMP3);
        sm4sh_change_motion(w, e, S4M_CLIFF_JUMP2, 0.0F, 1.0F);
        if (status == S4ST_CLIFF_JUMP3) x->cliff_held = 1;
        return true;
    case S4ST_DAMAGE_FALL:   // ref: msc script_795 (pre: the air, kinetic 0x5A), 815 (the DamageFall motion)
        sm4sh_set_situation(w, e, SM_AIR);
        sm4sh_change_kinetic(w, e, S4KT_DAMAGE_FALL);
        // after DamageFly the motion's rate ramps from 1/P to 1 over P = common float 288 frames (script_815 / 816: only from the previous status 0x47..
        // 0x4B; the ledge's time-out plays it at rate 1; claim sm4sh.damage.fall-rate)
        sm4sh_change_motion(w, e, S4M_DAMAGE_FALL, 0.0F, x->prev_status >= S4ST_DAMAGE_FLY && x->prev_status <= S4ST_DAMAGE_FLY_REFLECT_D ? 1.0F / sm4sh_cp(w, e, CP_DAMAGE_FALL_RAMP) : 1.0F);
        return true;
    case S4ST_CLIFF_ROBBED: {
        // ref: msc script_156 (pre: the air, kinetic 0x17), 181: DamageAir2 stretched to common 125 frames
        sm4sh_set_situation(w, e, SM_AIR);
        sm4sh_change_kinetic(w, e, S4KT_ROBBED);
        const Sm4shMotionDef *m = sm4sh_motion_def(w, e, S4M_DAMAGE_AIR2);
        f32 n = cp(w, e, CP_ROBBED_FRAMES);
        sm4sh_change_motion(w, e, S4M_DAMAGE_AIR2, 0.0F, m && n > 0.0F ? m->end / n : 1.0F);
        return true;
    }
    default:
        return false;
    }
}

// ref: msc script_200/201 (the exit of 0x73..0x7A): leaving a status that set instance flag 0x20000002
// starts the regrab lockout (common 115) and ends the catch's intangibility.
void sm4sh_cliff_exit(World *w, Entity *e, s32 next)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (x->cliff_held) {
        x->cliff_no_catch = (s32)cp(w, e, CP_CLIFF_NO_CATCH);
        e->hit.body.intangible = 0;
        body_timed(e);
        x->cliff_held = 0;
    }
    if (!sm4sh_is_cliff_status(next) && next != S4ST_CLIFF_ROBBED) x->cliff_line = -1;
    // off the ledge into a status of the air (Fall, DamageFall, CliffRobbed: their pre's situation)
    if (e->situation == SM_LEDGE && !sm4sh_is_cliff_status(next)) sm4sh_set_situation(w, e, SM_AIR);
}

// --- exec ------------------------------------------------------------------------------------------------------

// ref: msc script_199 (CliffWait's exec): once the stick has been neutral (flag 0x10), a flick up past common
// 31 within common 32 frames jumps (0x11); past common 113 at an angle over common 114 with y past common 31,
// or within it toward the stage, climbs (0x0D); anything else drops (0x0E). The hang time counts down (0x0F
// when it runs out).
static void wait_exec(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    f32 sx = x->pad.stick[0], sy = x->pad.stick[1], th = cp(w, e, CP_CLIFF_STICK);
    f32 jy = cp(w, e, CP_JUMP_STICK_Y);
    if (sm_absf(sx) >= th || sm_absf(sy) >= th) {
        if (sy >= jy && (f32)x->pad.flick[1] < cp(w, e, CP_JUMP_FLICK_Y)) {
            if (sm4sh_sflag(x, SF_NEUTRAL)) sm4sh_sflag_set(x, SF_JUMP, true);
        } else if (sm4sh_sflag(x, SF_NEUTRAL)) {
            f32 ang = sm4sh_atan2(sy, sm_absf(sx)), lim = cp(w, e, CP_CLIFF_CLIMB_ANGLE);
            if (ang > lim) {
                if (sy >= jy) sm4sh_sflag_set(x, SF_CLIMB, true);
            } else if (ang > -lim && sx * (f32)e->posture.facing >= 0.0F) {
                sm4sh_sflag_set(x, SF_CLIMB, true);
            } else {
                sm4sh_sflag_set(x, SF_DROP, true);
            }
        }
    } else {
        sm4sh_sflag_set(x, SF_NEUTRAL, true);
    }
    if (x->cliff_count > 0) x->cliff_count--;
    if (x->cliff_count <= 0) sm4sh_sflag_set(x, SF_TIMEOUT, true);
}

bool sm4sh_cliff_exec(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    switch (x->status) {
    case S4ST_CLIFF_CATCH_MOVE:   // ref: msc script_205
        x->cliff_count--;
        return true;
    case S4ST_CLIFF_WAIT:
        wait_exec(w, e);
        return true;
    case S4ST_CLIFF_ATTACK: case S4ST_CLIFF_CLIMB: case S4ST_CLIFF_ESCAPE: case S4ST_CLIFF_JUMP1:
        option_xlu(w, e, x->frame + x->rate * x->frame_speed);
        return true;
    case S4ST_CLIFF_CATCH: case S4ST_CLIFF_JUMP2: case S4ST_CLIFF_JUMP3: case S4ST_DAMAGE_FALL: case S4ST_CLIFF_ROBBED:
        return true;
    default:
        return false;
    }
}

// --- main ------------------------------------------------------------------------------------------------------

bool sm4sh_cliff_main(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    const Sm4shPad *p = &x->pad;
    switch (x->status) {
    case S4ST_CLIFF_CATCH_MOVE:
        // ref: msc script_159: its frames out, or the ground shape's top up to the ledge (native, sys 0x1B selectors 0x11 and 2;
        // claim sm4sh.cliff.catch-move) -> CliffCatch. The catch's own tick (no frame counted yet) was decided at the set-up.
        if (x->cliff_count <= 0 || (x->cliff_count < (s32)cp(w, e, CP_CLIFF_MOVE_FRAMES) && catch_move_reached(w, e)))
            change(e, S4ST_CLIFF_CATCH, false);
        return true;
    case S4ST_CLIFF_CATCH:   // ref: msc script_164
        if (x->motion_ended) change(e, S4ST_CLIFF_WAIT, false);
        return true;
    case S4ST_CLIFF_WAIT:   // ref: msc script_167, in its order
        if (sm4sh_sflag(x, SF_TIMEOUT)) { change(e, S4ST_DAMAGE_FALL, false); return true; }
        if (p->cmd & (S4_CMD_JUMP_BUTTON | S4_CMD_JUMP)) { change(e, S4ST_CLIFF_JUMP1, true); return true; }
        if (sm4sh_sflag(x, SF_JUMP)) { change(e, S4ST_CLIFF_JUMP1, true); return true; }
        if (p->cmd & S4_CMD_ATTACK_AIR) { change(e, S4ST_CLIFF_ATTACK, true); return true; }
        if (p->trigger & 0x8) { change(e, S4ST_CLIFF_ESCAPE, true); return true; }
        if (sm4sh_sflag(x, SF_CLIMB)) { change(e, S4ST_CLIFF_CLIMB, false); return true; }
        if (sm4sh_sflag(x, SF_ROBBED) || (x->status_age > 0 && held_by_other(w, e))) { change(e, S4ST_CLIFF_ROBBED, false); return true; }
        if (sm4sh_sflag(x, SF_DROP)) { change(e, S4ST_FALL, false); return true; }
        return true;
    case S4ST_CLIFF_ATTACK: case S4ST_CLIFF_CLIMB: case S4ST_CLIFF_ESCAPE:   // ref: msc script_169, 171, 173
        if (x->motion_ended) change(e, e->situation == SM_GROUND ? S4ST_WAIT : S4ST_FALL, false);
        return true;
    case S4ST_CLIFF_JUMP1:   // ref: msc script_175
        if (x->motion_ended) change(e, S4ST_CLIFF_JUMP2, false);
        return true;
    default:
        return false;
    }
}

// --- ground correction -----------------------------------------------------------------------------------------

// The frames in the air (instance int 0x55; the ledge catch's intangibility grows with them): counted after
// the ground correction, so a run off the edge counts its first airborne frame and a jump from the ledge
// (the air set by CliffJump2's main) doesn't; the ground zeroes them (sm4sh_set_situation). The created
// fighter counts from its frame 7, the match's tick 7 (the probe; match flow). Claim sm4sh.cliff.air-frames.
void sm4sh_air_frames(World *w, Entity *e)
{
    (void)w;
    Sm4shExt *x = sm4sh_ext(e);
    if (e->situation != SM_AIR || x->sit_none) return;
    if (x->status == S4ST_CREATED && x->status_frame < 7) return;
    x->air_frames++;
}

// ref: msc script_198: a ledge option (kinetic 0x16) whose placement has come up past the corner lands on
// the floor (situation ground; from then on the motion moves the fighter along the floor). The MSC tests the
// placement against 0.3 forward and -0.03 up (sys 0x13 selectors 8, 7); the traces put the landing on the
// first frame TransN is forward of the corner at all (Mario's climb at 0.29996, Fox's at 0.0986 x 1.08):
// claim sm4sh.cliff.land.
void sm4sh_cliff_env(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (e->situation != SM_LEDGE || x->kinetic_type != S4KT_CLIFF_GROUND) return;
    Vec3 t = sm4sh_trans_at(w, e, x->motion, x->frame);
    if (!(t.z > 0.0F && t.y >= -0.03F)) return;
    sm4sh_set_situation(w, e, SM_GROUND);
    f32 d;
    s32 line = env_floor_below(w, (Vec2){ e->posture.pos.x, e->posture.pos.y + 1.0F }, &d);
    if (line >= 0) {
        e->coll.floor_line = line;
        e->coll.floor_flags = world_line_flags(w, world_stage(w), line, 0);
        e->posture.pos.y = e->posture.pos.y + 1.0F - d + entity_game(w, e)->env.floor_offset;
    }
    sm4sh_cliff_land_kinetic(w, e);
}

// --- the cross-game ledge (XgRules; research/crossgame.md §1.5) -------------------------------------------
// ledge_held: the line whose end this fighter holds and its facing there; ledge_release: another game's
// catch took it (xg_ledge_trump).
s32 sm4sh_ledge_held(const World *w, const Entity *e, s32 *facing)
{
    (void)w;
    if (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_SM4SH) return -1;
    const Sm4shExt *x = sm4sh_cext(e);
    // (a catch asked for this frame counts already: the rest of the frame's fighters must see the ledge taken; XG-LEDGE)
    if (x->cliff_line < 0 || !(sm4sh_is_cliff_status(x->status) || x->next_status == S4ST_CLIFF_CATCH_MOVE || x->next_status == S4ST_CLIFF_WAIT)) return -1;
    *facing = x->cliff_lr;
    return x->cliff_line;
}

// Trumped by another game's catch: CliffRobbed, as a same-frame catch drawn against it.
void sm4sh_ledge_release(World *w, Entity *e)
{
    if (sm4sh_ledge_held(w, e, &(s32){ 0 }) < 0) return;
    sm4sh_change_status(w, e, S4ST_CLIFF_ROBBED);
}

// The common statuses' catch test (a rising fighter does not catch).
bool sm4sh_cliff_check(World *w, Entity *e)
{
    return cliff_check(w, e, false);
}

// The test a status script's own ledge condition asks for (sys 0x1A selector 0x2725): the script reads the stick and the rest itself, and
// Fire Fox catches the ledge in the middle of its rise (claim sm4sh.s414.cliff-rising: sp_fox_hi_ledge1..3).
bool sm4sh_cliff_check_script(World *w, Entity *e)
{
    return cliff_check(w, e, true);
}
