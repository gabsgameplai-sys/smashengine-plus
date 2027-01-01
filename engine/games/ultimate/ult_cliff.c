// ult_cliff.c — Ultimate's ledges (the cliff statuses) and the revival platform (Rebirth), read from
// 13.0.2's lua2cpp_common.nro and main and checked against the Switch probe's traces
// (tests/ultimate/ledge_*, rebirth*; research/ultimate/claims.toml ult.cliff.*, ult.rebirth.*).
//
// The statuses (L2CFighterCommon):
//   the catch       sub_transition_group_check_air_cliff (the air statuses' fall group, after the
//                   landing check): GroundModule::can_entry_cliff, the stick not held down past
//                   cliff_catch_cancel_stick_y, CLIFF_NO_CATCH_FRAME 0 -> CliffCatchMove
//   CliffCatchMove  (0x75) the motion cliff_catch at rate 0, the fighter's hip kept where it was
//                   (sv_fighter_util::adjust_joint_pos_change_motion), then up to cliff_catch_move_frame
//                   frames toward the hang position (MOTION_CLIFF_MOVE) until the ledge is below the
//                   top of the fighter's rhombus -> CliffCatch. No intangibility meanwhile: the
//                   "two-frame" window of a catch from below.
//   CliffCatch      (0x76) whole-body intangible when FLAG_CLIFF_XLU (the first catch since the
//                   ground or a revival); the motion's rate by the catch count (cliff_catch_motion_rate)
//   CliffWait       (0x77) timed intangibility get_cliff_wait_hit_xlu_frame (air time and damage) on a
//                   fresh catch; the hang timer cliff_catch_time_quick -> DamageFall; the options
//   CliffClimb / CliffAttack / CliffEscape / CliffJump1 -> CliffJump2, CliffRobbed (a trump), Fall
// While a fighter holds the ledge its position is the ledge point plus the motion's Trans bone
// (the MOTION_CLIFF kinetics, sub_cliff_uniq_process_exec_fix_pos): pos = cliff + (lr·z, y)·scale.
//
// The revival: Dead (1 frame) -> Standby (dead_rebirth_wait_frame) -> Rebirth: the platform descends
// from 100 above the respawn point on a cubic Bezier (sv_fighter_util::set_restart_pos_bezier_curve,
// inner control points 0.69 and 0.95) over rebirth_move_frame, then waits rebirth_wait_frame; a stick
// push or a jump/attack leaves it early. Leaving it gives invincibility (sub_rebirth_uniq_process_exit).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm_param.h"

#include "ult_hit.h"
#include "ult_lua.h"
#include "ult_lua_int.h"
#include "ult_math.h"
#include "ult_status.h"
#include "ult_work.h"
#include "sm_split.h"
#include "sm_xhit.h"

#define H(s) ult_h40(s)

// FIGHTER_STATUS_CLIFF_FLAG_*
enum { ULT_CF_NEUTRAL = 1, ULT_CF_TO_JUMP = 2, ULT_CF_TO_CLIMB = 4, ULT_CF_TO_RELEASE = 8, ULT_CF_TO_DAMAGE_FALL = 16 };

static f32 cp(World *w, Entity *e, const char *n) { return ult_cp(w, e, n); }

// common.prc lists (numeric tables the param loader keeps only as leaves): cliff_catch_motion_rate and
// 0x1dff572177 (the getups' intangibility by catch count), read off common.xml
static const f32 kCatchRate[8] = { 1.0F, 1.0F, 0.9375F, 0.875F, 0.8125F, 0.75F, 0.75F, 0.75F };
static const f32 kGetupXlu[4] = { 1.0F, 0.8F, 0.5F, 0.0F };

bool ult_reviving(const Entity *e)
{
    s32 s = ult_cext(e)->status;
    return s == UST_STANDBY || s == UST_REBIRTH;
}

static bool holds_ledge(s32 s)
{
    return s == UST_CLIFF_CATCH || s == UST_CLIFF_WAIT || s == UST_CLIFF_ATTACK || s == UST_CLIFF_CLIMB ||
           s == UST_CLIFF_ESCAPE || s == UST_CLIFF_JUMP1;
}

// Whether the status's lines run from lua2cpp_common (ULT_LUA): its status work is in the banks (si, sf, sflag), not the hand port's fields.
// (the status runs interpreted: registered in lua2cpp_common and in the interpreter's scope. Steve's common statuses are registered but stay his
// hand port's (ult_lua.c in_scope): their exit must do the ledge's counters here, else letting go with the stick away left no CLIFF_NO_CATCH_FRAME
// and he caught the ledge again the next frame; ULT-STEVE, the player's report of 2026-12-30)
static bool lua_runs(World *w, const Entity *e, s32 status) { return ult_lua_common_has(w, e, status) && ult_lua_owns(w, e, status); }
static bool in_lua(World *w, Entity *e) { return lua_runs(w, e, ult_ext(e)->status); }

// ref: GroundModule::entry_cliff: the ledge is held from here (is_status_cliff); whoever held it lets go (FLAG_TO_ROB, seen by its CliffWait)
void ult_cliff_entry(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    x->cliff_held = 1;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *o = &w->entities[i];
        if (o == e || o->kind != SM_KIND_FIGHTER || o->game != SM_GAME_ULTIMATE || o->side != e->side) continue;
        UltExt *xo = ult_ext(o);
        if (ult_iflag(xo, ULT_IF_CATCH_CLIFF) && xo->cliff_line == x->cliff_line) {
            xo->robbed = 1;
            ult_sflag_set(xo, 0x12, true);   // FIGHTER_STATUS_CLIFF_FLAG_TO_ROB
        }
    }
}

// ref: sv_fighter_util::adjust_joint_pos_change_motion(joint): the joint's place is kept across the next change_motion (both poses as the
// motions give them: no interpolation). Begin notes where the joint is now, apply (change_motion's native calls it) moves the fighter by
// the difference.
void ult_cliff_adjust_begin(World *w, Entity *e, u64 joint)
{
    UltExt *x = ult_ext(e);
    Vec3 h0 = e->posture.pos;
    // (the joint where the last displayed pose has it: the facing the tick began with, set_lr having turned the fighter already; the pose is the displayed one, blend included:
    // a catch out of the damage fall, whose pose is still blending from the tumble, kept the hip 1 .. 2 units off with the motion's own pose, claim ult.w51d.adjust-displayed-pose)
    s32 lr0 = e->posture.facing;
    e->posture.facing = x->lr_prev;
    bool have = ult_joint_world_raw(w, e, joint, &h0);
    e->posture.facing = lr0;
    x->cliff_adj = have;
    x->adj_hip[0] = h0.x, x->adj_hip[1] = h0.y;
}
void ult_cliff_adjust_apply(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (!x->cliff_adj) return;
    x->cliff_adj = 0;
    Vec3 h1;
    f32 bl = x->blend_left, bt = x->blend_total;
    x->blend_left = x->blend_total = 0.0F;
    if (ult_joint_world_raw(w, e, H("hip"), &h1)) {
        e->posture.pos.x += x->adj_hip[0] - h1.x;
        e->posture.pos.y += x->adj_hip[1] - h1.y;
    }
    x->blend_left = bl, x->blend_total = bt;
}

static f32 rhombus_top(World *w, Entity *e);
static bool tether_move(World *w, Entity *e);

// ref: FighterUtil::get_cliff_catch_motion_rate: the catch motion's rate by the catches so far (common.prc cliff_catch_motion_rate)
f32 ult_cliff_catch_rate(const Entity *e)
{
    s32 n = ult_cext(e)->cliff_count;
    return kCatchRate[n >= 1 ? (n - 1 < 7 ? n - 1 : 7) : 0];
}

// ref: sv_kinetic_energy::is_cliff_ground_trans(MOTION): the motion carries the fighter onto the stage from here (the climb and the attack:
// Trans moving up and forward of the ledge point); the ledge jump never does (GROUND_CLIFF_STOP)
bool ult_cliff_ground_trans(const World *w, const Entity *e)
{
    const UltExt *x = ult_cext(e);
    if (e->situation != SM_LEDGE || x->status == UST_CLIFF_JUMP1) return false;
    Vec3 t = ult_trans_at(w, e, x->motion, x->frame);
    return t.y >= 0.0F && t.z > 1e-3F;
}

// ref: GroundModule::get_up_pos: the rhombus's top point (world); the catch's own read of it stands for the status's first frame
void ult_cliff_up_pos(World *w, Entity *e, Vec2 *p)
{
    UltExt *x = ult_ext(e);
    if (x->status_frame > 0) x->rh_top = rhombus_top(w, e);
    p->x = e->posture.pos.x;
    p->y = x->rh_top;
}

// The ledge point: the floor line's outer end.
bool ult_cliff_point(const World *w, const Entity *e, Vec2 *p)
{
    const UltExt *x = ult_cext(e);
    if (x->cliff_line < 0) return false;
    return x->cliff_lr < 0 ? env_floor_edge_r(w, x->cliff_line, p) : env_floor_edge_l(w, x->cliff_line, p);
}

// The rhombus's top in world y (GroundModule's up point): the highest map_coll node (vl.prc
// map_coll_data, the jostle box's nodes) in the pose shown now.
static f32 rhombus_top(World *w, Entity *e)
{
    const UltChar *c = ult_char(w, e);
    Mat43 m[SM_MAX_BONES];
    u32 nb = ult_pose_world_raw(w, e, m);   // (the ledge's rhombus: the wide rule leaves it)
    f32 top = e->posture.pos.y;
    bool any = false;
    for (u32 k = 0; k < c->nmap; k++) {
        s16 j = c->map_node[k];
        if (j < 0 || (u32)j >= nb) continue;
        const f32 *o = c->map_off[k];
        f32 y = m[j].m[3][1] + o[0] * m[j].m[0][1] + o[1] * m[j].m[1][1] + o[2] * m[j].m[2][1];
        if (!any || y > top) top = y;
        any = true;
    }
    return top;
}

// --- the catch ---------------------------------------------------------------------------------------------

// ref: main+0x533760 — a floor segment against the ellipse inscribed in the catch box: x scaled by
// h/w so the ellipse is a circle of radius h/2; the segment's line within that of the centre, and the
// roots of |p0 + t(p1 - p0) - c|^2 = r^2 overlapping [0, 1].
static bool segment_in_ellipse(Vec2 lo, Vec2 hi, Vec2 a, Vec2 b)
{
    if (b.x < lo.x || b.y < lo.y || a.x > hi.x || a.y > hi.y) return false;
    f32 w = hi.x - lo.x, h = hi.y - lo.y;
    if (w <= 1e-5F || h <= 1e-5F) return false;
    f32 s = h / w;
    f32 cx = (lo.x + w * 0.5F) * s, cy = lo.y + h * 0.5F, r = h * 0.5F;
    f32 px = a.x * s, py = a.y, dx = b.x * s - px, dy = b.y - py;
    f32 len2 = dx * dx + dy * dy;
    if (len2 == 0.0F) return false;
    f32 inv = 1.0F / sm_sqrtf(len2);
    f32 nx = dy * inv, ny = -dx * inv;
    if (sm_absf((cx - px) * nx + (cy - py) * ny) > r) return false;
    f32 qx = px - cx, qy = py - cy;
    f32 B = 2.0F * (dx * qx + dy * qy), C = qx * qx + qy * qy - r * r;
    f32 disc = B * B - 4.0F * len2 * C;
    if (disc < 0.0F) return false;
    f32 sq = sm_sqrtf(disc);
    f32 t0 = (-B - sq) / (2.0F * len2), t1 = (-B + sq) / (2.0F * len2);
    return t0 <= 1.0F && t1 >= 0.0F;
}

// Simon's and Richter's whip aerials tether too: their ATTACK_AIR main asks sub_fighter_general_term_is_cliff_check_pos while the game script's instance flag is up
// (ref: lua2cpp_simon ATTACK_AIR main.loop: IW_FLAG_ATTACK_AIR_LASSO_FLAG_CHECK, game_attackairf* on at frame 11 .. 17, then AIR_LASSO_REACH with the whip wire article;
// Richter's scripts and code name Simon's constants). The main selects the aerial's hang box (CLIFF_HANG_DATA_AIR_LASSO_F_HI .. _HI, 1 .. 7), starts the cliff check
// and raises IW_FLAG_ATTACK_AIR_LASSO_FLAG_IS_CHECK; the check started in a main sees the ledge from the next record's (the ground module's cliff search runs after
// the main): sp_simon_tether_f, sp_richter_tether_f, IS_CHECK raised at 464, AIR_LASSO_HANG at 465. Claim ult.tether.whip-air.
#define ULT_CW_WHIP 0x200   // (ULT_WK_CLIFF bit 9: the whip aerial's check was up when the record began)
static bool whip_fighter(World *w, Entity *e)
{
    const char *n = ult_char(w, e)->base.name;
    return ult_cext(e)->status == UST_ATTACK_AIR && (!strcmp(n, "simon") || !strcmp(n, "richter"));
}
static bool whip_flag(const UltExt *x, const char *name)
{
    bool ok, on = false;
    const u32 id = ult_lua_cval(name, &ok);
    return ok && ult_wk_get_flag(x, id, &on) && on;
}
// A hang that began from the whip aerial: the instance flag IS_CHECK stays up from ATTACK_AIR's check (only ATTACK_AIR's init and its own main clear it)
static bool whip_hang(World *w, Entity *e)
{
    const char *n = ult_char(w, e)->base.name;
    return (!strcmp(n, "simon") || !strcmp(n, "richter")) && whip_flag(ult_cext(e), "FIGHTER_SIMON_INSTANCE_WORK_ID_FLAG_ATTACK_AIR_LASSO_FLAG_IS_CHECK");
}
static bool whip_air_check(World *w, Entity *e)
{
    if (!whip_fighter(w, e)) return false;
    s32 cw = 0;
    return ult_wk_get_int(ult_cext(e), ULT_WK_CLIFF, &cw) && (cw & ULT_CW_WHIP) && whip_flag(ult_cext(e), "FIGHTER_SIMON_INSTANCE_WORK_ID_FLAG_ATTACK_AIR_LASSO_FLAG_CHECK");
}

// ref: main+0x460900 GroundModule::can_entry_cliff (the check box from vl.prc cliff_hang_data: forward
// p1_x, back -p2_x, heights p2_y..p1_y above the position; GROUND_CLIFF_CHECK_KIND_ON_DROP_BOTH_SIDES
// uses both sides, and only while the fighter drops) and main+0x52F850 (the stage's ledge lines).
static s32 find_ledge_grown(World *w, Entity *e, s8 *lr_out, f32 grow)
{
    const Stage *st = world_stage(w);
    const UltChar *c = ult_char(w, e);
    if (!st) return -1;
    f32 lr = (f32)e->posture.facing;
    s32 cw = 0;
    (void)ult_wk_get_int(ult_cext(e), ULT_WK_CLIFF, &cw);   // (GroundModule::select_cliff_hangdata: the box set the status picked)
    s32 hd = ULT_CW_BOX(cw);
    // (boxes 2 and 3 only in the air tether's statuses, AIR_LASSO .. AIR_LASSO_LANDING, and while a tether checks (their AIR_LASSO_HANG / _IMMIDIATE boxes); the specials that pick 2 or 3 elsewhere, Fox's and
    //  Falco's up special, keep box 0 as the traces they pass were fitted with: PB-T-TETHER)
    bool tether = false;
    (void)ult_wk_get_flag(ult_cext(e), 0x2100000Du, &tether);   // (or a special's tether check, STATUS_AIR_LASSO_FLAG_CHECK: Byleth's up special picks box 3, then 1)
    tether = tether || (ult_cext(e)->status >= UST_AIR_LASSO && ult_cext(e)->status <= UST_AIR_LASSO_LANDING);
    // (the climbers' own boxes: CLIFF_HANG_DATA_SPECIAL_HI 1 (60 x 70) for the Belay's start, SPECIAL_HI_COMP_PARTNER 2 (15 x 20, back 15) for the partner's flights; claim ult.popo.belay-cliff)
    tether = tether || !strcmp(c->base.name, "popo") || !strcmp(c->base.name, "nana");
    const bool whip = whip_air_check(w, e);   // (Simon's and Richter's whip aerials: boxes 1 .. 7, AIR_LASSO_F_HI .. AIR_LASSO_HI)
    tether = tether || whip;
    const f32 *ch = hd == 1 ? c->cliff_hang1 : tether && (hd == 2 || hd == 3 || (whip && hd >= 2 && hd <= 7)) ? c->cliff_hang2n[hd - 2] : c->cliff_hang;
    f32 fwd = ch[0], back = -ch[2], y0 = ch[3], y1 = ch[1];
    // (a box written with p2_x in front of p1_x spans the same x range: Byleth's AIR_LASSO_HANG box is (-6, 22, 18, 1), which the lo/hi below turned inside out so that his hang never
    //  found the ledge; PB-U-TETHER2)
    if (fwd < -back) { f32 t = fwd; fwd = -back; back = -t; }
    Vec2 p = { e->posture.pos.x, e->posture.pos.y };
    Vec2 lo = { (lr > 0.0F ? p.x - back : p.x - fwd) - grow, p.y + y0 - grow }, hi = { (lr > 0.0F ? p.x + fwd : p.x + back) + grow, p.y + y1 + grow };
    for (s32 i = 0; i < st->nlines; i++) {
        if (st->lines[i].kind != SM_LINE_FLOOR || world_line_absent(w, st, i)) continue;
        u32 fl = world_line_flags(w, st, i, 0);
        if (!(fl & (SM_SURF_LEDGE_L | SM_SURF_LEDGE_R))) continue;
        Vec2 a, b;
        if (!env_floor_edge_l(w, i, &a) || !env_floor_edge_r(w, i, &b)) continue;
        if (!segment_in_ellipse(lo, hi, a, b)) continue;
        *lr_out = (fl & SM_SURF_LEDGE_R) ? -1 : 1;
        // a line with a ledge at both ends (a runtime piece's top, sm_piece.h): the end nearer the check box
        if ((fl & SM_SURF_LEDGE_L) && (fl & SM_SURF_LEDGE_R)) {
            f32 cx = 0.5F * (lo.x + hi.x);
            *lr_out = sm_absf(a.x - cx) <= sm_absf(b.x - cx) ? 1 : -1;
        }
        return i;
    }
    return -1;
}
static s32 find_ledge(World *w, Entity *e, s8 *lr_out) { return find_ledge_grown(w, e, lr_out, 0.0F); }

// The Ice Climbers' Belay statuses (SPECIAL_HI 478 with CLIFF_ALWAYS and its own hang box, the partner's flights JUMP_PARTNER 485 / CLIFF_COMP_PARTNER 487 and
// CLIFF_COMP 489): the game's GroundModule is in its cliff state whenever a ledge is in the selected box, though the status's main keeps the catch transition off
// (SPECIAL_HI's unable_transition_term_group) or makes it itself (the partners' change_status(CLIFF_CATCH_MOVE)). Finds the ledge and keeps it in cliff_line / cliff_lr
// for hang_cliff_pos; with `hold` the catch's set-up too (the status code changes to CLIFF_CATCH_MOVE itself). Claim ult.popo.belay-cliff
bool ult_cliff_scan(World *w, Entity *e, bool hold)
{
    UltExt *x = ult_ext(e);
    if (e->situation != SM_AIR || x->no_catch > 0) return false;
    s8 lr;
    s32 line = find_ledge(w, e, &lr);
    if (line < 0) return false;
    // another game's fighter on it: the Belay's flights don't take it (they have no catch of their own to trump with; XG-LEDGE)
    if (xg_ledge_taken(w, e, line, lr)) return false;
    x->cliff_line = (s16)line;
    x->cliff_lr = lr;
    if (hold) {
        x->rh_top = rhombus_top(w, e);
        x->cliff_held = 1;
        sm_ledge_catch_mark(w, e);
    }
    return true;
}

// sub_transition_group_check_air_cliff_force: the catch without the stick and drop conditions (the Belay's CLIFF_COMP: Popo pulled up to the ledge his partner holds)
bool ult_cliff_check_force(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (!ult_cliff_scan(w, e, true)) return false;
    ult_request_status(e, UST_CLIFF_CATCH_MOVE);
    (void)x;
    return true;
}

// ref: StatusModule::init_settings(.., cliff_check, ..): the status's ledge check kind. ALWAYS (1), ALWAYS_BOTH_SIDES (2), ALWAYS_BACK (5) and ALWAYS_BOTH_SIDES_NEAR (6) catch a
// ledge whatever the vertical speed; the ON_DROP kinds (3, 4) only while dropping (claim ult.cliff.check-kind). NONE (0) leaves the kind the work kept: Sheik's Vanish move and
// Zelda's Farore's Wind move (SPECIAL_HI_MOVE / SPECIAL_HI_2, NONE with every work int kept) catch the ledge with the speed y 0 as the up special's first status allowed
// (upb_ledge_sheik_side 396, upb_ledge_zelda_side 362). The kind is ULT_WK_CLIFF's bit 0; TERM (7) or no kind (a status the interpreter does not run) changes nothing. K. Rool's SPECIAL_HI / _AIR_END / _FALL pres
// ask ALWAYS_BOTH_SIDES: the Propellerpack catches the ledge as it rises past it, from in front or behind (sp_krool_hi_ledge_front, _back; claim ult.cliff.pre-kind).
// The ground module looks for the ledge after the status's main with the kind then in force, and the main's catch reads that search: in the first record of a status that follows
// one whose pre asked NONE, nothing is found (K. Rool's SPECIAL_HI_START (NONE) -> SPECIAL_HI with the ledge already in the box: SPECIAL_HI's record 355, the catch at 356,
// sp_krool_hi_ledge_back). The work is written only when it changes (a status int written for every fighter disturbed Fox's Disable bind before: ult_tether_frame_start).
void ult_cliff_pre_kind(Entity *e, s32 kind, s32 kind_was)
{
    UltExt *x = ult_ext(e);
    s32 cw = 0;
    (void)ult_wk_get_int(x, ULT_WK_CLIFF, &cw);
    s32 nw = (cw & ~ULT_CW_NONE_BEFORE) | (kind_was == 0 ? ULT_CW_NONE_BEFORE : 0);
    if (kind >= 1 && kind <= 6) nw = (nw & ~1) | ((kind == 1 || kind == 2 || kind == 5 || kind == 6) ? 1 : 0);
    if (nw != cw) (void)ult_wk_set_int(x, ULT_WK_CLIFF, nw);
}

bool ult_cliff_check(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (e->situation != SM_AIR || x->no_catch > 0) return false;
    // a Fall that began out of a blown fighter's landing slide still carries the damage reaction (Fox slid off the floor's end by the hit, 15.9 frames of it left): the ledge is not caught until it is
    // under one frame (sp_ike_nrm_nair_fair: in the check box from 663, caught at 667 with 0.9 left; claim ult.w53f.fall-reaction-cliff)
    if (x->status == UST_FALL && x->reaction_frame >= 1.0F) return false;
    if (!(cp(w, e, "cliff_catch_cancel_stick_y") < x->pad.stick[1])) return false;
    if (x->cliff_count >= (u8)cp(w, e, "cliff_max_count")) return false;   // (claim ult.cliff.max-count)
    f32 s[2];
    ult_sum_speed(e, s);
    s32 cw = 0;
    (void)ult_wk_get_int(x, ULT_WK_CLIFF, &cw);   // (bit 0: a script or the status's pre turned the ALWAYS kinds on, ult_game.c, ult_cliff_pre_kind)
    if (!(cw & 1) && !(s[1] < 0.0F)) return false;   // ON_DROP: only while dropping
    if ((cw & ULT_CW_NONE_BEFORE) && x->status_frame == 0) return false;   // (the search of the record before ran with the last status's NONE: ult_cliff_pre_kind)
    s8 lr;
    s32 line = find_ledge(w, e, &lr);
    if (line < 0) return false;
    // A fighter that caught this ledge on this same frame (the tiebreak rule only; otherwise both keep
    // it): the draw decides (sm_ledge_tie). It keeps the ledge, or e takes it and it is robbed at once.
    for (s32 k = 0; k < w->nentities; k++) {
        Entity *o = &w->entities[k];
        if (o == e || o->kind != SM_KIND_FIGHTER || !entity_peer(o, e) || !sm_ledge_caught_now(w, o)) continue;
        UltExt *xo = ult_ext(o);
        if (xo->cliff_line != line || (xo->status != UST_CLIFF_CATCH_MOVE && xo->status != UST_CLIFF_CATCH)) continue;
        if (!sm_ledge_tie(w, o, e)) return false;
        ult_change_status(w, o, UST_CLIFF_ROBBED);
    }
    // another game's fighter on it (research/crossgame.md §1.5): xgame.ledge_trump TRUMP lets it go into its
    // own game's trumped reaction or fall; EXCLUSIVE keeps the ledge its
    if (!xg_ledge_catch(w, e, line, lr)) return false;
    x->cliff_line = (s16)line;
    x->cliff_lr = lr;
    x->rh_top = rhombus_top(w, e);
    x->cliff_held = 1;   // (GroundModule::can_entry_cliff found the ledge: is_status_cliff is true from the catch status's init on)
    ult_request_status(e, UST_CLIFF_CATCH_MOVE);
    sm_ledge_catch_mark(w, e);   // for a same-frame catch of this ledge (the tiebreak rule)
    return true;
}

// --- the statuses --------------------------------------------------------------------------------------

// ref: common get_cliff_wait_hit_xlu_frame
static s32 wait_xlu_frames(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    f32 a = cp(w, e, "cliff_wait_air_xlu_max_frame") * ((f32)x->air_frame / cp(w, e, "cliff_wait_air_xlu_max_air_frame"));
    f32 amax = cp(w, e, "cliff_wait_air_xlu_max_frame");
    if (a < 0.0F) a = 0.0F; else if (amax < a) a = amax;
    f32 dmax = cp(w, e, "cliff_wait_damage_xlu_max_frame");
    f32 d = dmax - dmax * (e->fighter.percent / cp(w, e, "cliff_wait_damage_xlu_max_damage"));
    if (d < 0.0F) d = 0.0F; else if (dmax < d) d = dmax;
    f32 n = (a + d) * 1.0F;   // x the fighter's cliff_hang_invincible_frame multiplier (1)
    f32 mn = cp(w, e, "cliff_wait_xlu_min_frame");
    if (n < mn) n = mn;
    return (s32)n;
}

// The intangibility of a getup (common set_cliff_xlu_frame, FighterUtil::get_cliff_xlu_frame): the
// motion's xlu end times the regrab penalty for the catch count.
f32 ult_cliff_xlu_frame(World *w, Entity *e, s32 motion)
{
    UltExt *x = ult_ext(e);
    const UltMotionDef *m = ult_motion_def(w, e, motion);
    s32 k = (s32)x->cliff_count - 1;
    if (k > 3) k = 3;
    if (k < 0) k = 0;
    return m ? (f32)m->xlu_end * kGetupXlu[k] : 0.0F;
}
static f32 getup_xlu(World *w, Entity *e) { return ult_cliff_xlu_frame(w, e, ult_ext(e)->motion); }

static void set_ledge_situation(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    ult_set_situation(w, e, SM_LEDGE);
    x->jump_count = 0;
}

static void motion(World *w, Entity *e, const char *name)
{
    ult_change_motion(w, e, H(name), 0.0F, 1.0F);
}

bool ult_cliff_enter(World *w, Entity *e, s32 status)
{
    UltExt *x = ult_ext(e);
    switch (status) {
    case UST_CLIFF_CATCH_MOVE: {
        // ref: common sub_cliff_catch_move_uniq_process_init_common
        // (both poses as the motions give them: no interpolation)
        Vec3 h0 = e->posture.pos, h1;
        f32 bl0 = x->blend_left, bt0 = x->blend_total;
        x->blend_left = x->blend_total = 0.0F;
        bool have = ult_joint_world_raw(w, e, H("hip"), &h0);
        x->blend_left = bl0, x->blend_total = bt0;
        x->cliff_count++;
        e->posture.facing = x->cliff_lr;
        x->lr_prev = x->cliff_lr;
        ult_change_kinetic(w, e, 21);
        ult_change_motion(w, e, H("cliff_catch"), 0.0F, 0.0F);
        f32 bl = x->blend_left, bt = x->blend_total;
        x->blend_left = x->blend_total = 0.0F;
        if (have && ult_joint_world_raw(w, e, H("hip"), &h1)) {
            e->posture.pos.x += h0.x - h1.x;
            e->posture.pos.y += h0.y - h1.y;
        }
        x->blend_left = bl, x->blend_total = bt;
        x->cliff_move_frames = (u8)cp(w, e, "cliff_catch_move_frame");
        // a trump: whoever holds this ledge lets go (FLAG_TO_ROB, seen by its CliffWait)
        ult_cliff_entry(w, e);
        return true;
    }
    case UST_CLIFF_CATCH:
        // ref: common status_pre_CliffCatch, sub_status_CliffCatchCommon, sub_cliff_uniq_process_init
        set_ledge_situation(w, e);
        ult_change_kinetic(w, e, 22);
        if (x->motion < 0 || ult_motion_def(w, e, x->motion)->kind != H("cliff_catch")) motion(w, e, "cliff_catch");
        x->rate = kCatchRate[x->cliff_count >= 1 ? (x->cliff_count - 1 < 7 ? x->cliff_count - 1 : 7) : 0];
        if (ult_iflag(x, ULT_IF_CLIFF_XLU)) e->hit.body.state = SM_HURT_NORMAL + 2;
        ult_iflag_set(x, ULT_IF_CATCH_CLIFF, true);
        x->robbed = 0;
        x->cliff_flags = 0;
        return true;
    case UST_CLIFF_WAIT:
        // ref: common status_pre_CliffWait, sub_cliff_wait_uniq_process_init_common, sub_cliff_uniq_process_init
        set_ledge_situation(w, e);
        ult_change_kinetic(w, e, 22);
        if (x->motion < 0 || ult_motion_def(w, e, x->motion)->kind != H("cliff_catch")) motion(w, e, "cliff_wait");
        x->rest_time = (s32)cp(w, e, "cliff_catch_time_quick");
        if (ult_iflag(x, ULT_IF_CLIFF_XLU)) {
            e->hit.body.intangible = wait_xlu_frames(w, e);
            // the record of the first CliffWait frame already shows the timed intangibility, the second fighter's too (ledge_trump 580; as the revival's, rebirth_fox 735)
            if (e->hit.body.intangible > 0) e->hit.body.timed = SM_HURT_NORMAL + 2;
            ult_iflag_set(x, ULT_IF_CLIFF_XLU, false);
        }
        ult_iflag_set(x, ULT_IF_CATCH_CLIFF, true);
        return true;
    case UST_CLIFF_CLIMB: case UST_CLIFF_ATTACK: case UST_CLIFF_ESCAPE: case UST_CLIFF_JUMP1:
        // ref: common status_CliffClimb / CliffAttack / CliffEscape / CliffJump1 (set_cliff_xlu_frame)
        set_ledge_situation(w, e);
        ult_change_kinetic(w, e, status == UST_CLIFF_JUMP1 ? 22 : 23);
        motion(w, e, status == UST_CLIFF_CLIMB ? "cliff_climb_quick" : status == UST_CLIFF_ATTACK ? "cliff_attack_quick"
                   : status == UST_CLIFF_ESCAPE ? "cliff_escape_quick" : "cliff_jump_quick1");
        if (status == UST_CLIFF_JUMP1) ult_pad_clear_commands(e);
        x->hit_normal = getup_xlu(w, e);
        e->hit.body.state = (u8)(SM_HURT_NORMAL + (x->hit_normal > 1.0F ? 2 : 0));
        ult_iflag_set(x, ULT_IF_CATCH_CLIFF, true);
        return true;
    case UST_CLIFF_JUMP2: {
        // ref: common status_pre_CliffJump2 (JUMP_CLIFF: the jump from cliff_jump_y, cliff_jump_x_speed
        // forward), status_CliffJump2
        ult_set_situation(w, e, SM_AIR);
        ult_change_kinetic(w, e, 4);
        motion(w, e, "cliff_jump_quick2");
        e->posture.pos.y += 0.02F;   // (the ledge point's ground stop stands the fighter 0.02 up as the jump leaves it: Fox 0.0003 -> 0.0203 on the first tick, ledge_jump_fox 493; Mario 0.0044 clears the stage's side and moves at once, ledge_jump 454; claim ult.cliff.jump2-lift)
        return true;
    }
    case UST_CLIFF_ROBBED: {
        // ref: common status_CliffRobbed: damage_air_2 slowed to end at cliff_robbed_no_control_frame,
        // the push cliff_robbed_speed_x back and cliff_robbed_speed_y x air_accel_y up
        ult_set_situation(w, e, SM_AIR);
        ult_change_kinetic(w, e, 24);
        const UltMotionDef *m = ult_motion_def(w, e, ult_motion_index(ult_char(w, e), H("damage_air_2")));
        f32 c = m ? (m->cancel_frame > 0 ? (f32)m->cancel_frame - 1.0F : m->end) : 1.0F;
        ult_change_motion(w, e, H("damage_air_2"), 0.0F, c / cp(w, e, "cliff_robbed_no_control_frame"));
        return true;
    }
    case UST_REBIRTH: {
        // ref: common status_pre_Rebirth, sub_rebirth_common_pre, sub_rebirth_uniq_process_init_core
        const Stage *st = world_stage(w);
        Vec2 t = { 0.0F, 0.0F };
        for (s32 k = 0; st && k < st->npoints; k++)
            if (st->points[k].kind == SM_POINT_RESPAWN && st->points[k].index == 0) t = (Vec2){ st->points[k].pos.x, st->points[k].pos.y };
        t = split_revival_point(w, e, t);   // (a split match: inside the body's own half, research/crossgame.md §18.14)
        x->sit_none = 0;
        x->pose_frozen = 0;
        ult_set_situation(w, e, SM_AIR);
        e->situation = SM_AIR;
        x->jump_count = 1;
        e->fighter.percent = 0.0F;
        e->posture.facing = 1;
        x->lr_prev = 1;
        if (e->fighter.role == SM_BODY_PARTNER && strcmp(ult_char(w, e)->base.name, "nana")) t.x -= sm_param_f(SM_P_PARTNER_BEHIND, SM_PARAM_COMMON, w->tick);   // (a partner behind its leader; the Ice Climbers' own init puts the pair rebirth_diff_x either side of the platform: popo REBIRTH init, claim ult.popo.rebirth-diff)
        x->rb_target[0] = t.x, x->rb_target[1] = t.y;
        // (claim ult.rebirth.start; on another game's stage under its blast zone's top: sm_xhit.h xg_revival_rise)
        x->rb_start[0] = t.x, x->rb_start[1] = t.y + xg_revival_rise(w, e, t, 100.0F);
        e->posture.pos = e->posture.pos_prev = v3(x->rb_start[0], x->rb_start[1], 0.0F);
        x->rb_elapsed = x->rb_frame = 0;
        x->rb_move_end = 0;
        x->cliff_count = 0, ult_iflag_set(x, ULT_IF_CLIFF_XLU, true), x->no_catch = 0, x->air_frame = 0;
        x->reaction_frame = 0.0F;
        ult_change_kinetic(w, e, 54);
        ult_change_motion(w, e, H("wait"), 0.0F, 1.0F);
        x->blend_left = x->blend_total = 0.0F;
        e->hit.body.state = SM_HURT_NORMAL + 3;
        x->status_frame = 1;   // the probe's first Rebirth record shows 1
        return true;
    }
    default:
        return false;
    }
}

// After an interpreted ledge status's init: the getups' intangibility starts on their first frame (the status's own HIT_NORMAL_FRAME, what
// set_cliff_xlu_frame worked out; the move keeps it up to that frame).
void ult_cliff_lua_entered(World *w, Entity *e, s32 status)
{
    UltExt *x = ult_ext(e);
    (void)w;
    if (status == UST_CLIFF_CLIMB || status == UST_CLIFF_ATTACK || status == UST_CLIFF_ESCAPE || status == UST_CLIFF_JUMP1)
        e->hit.body.state = (u8)(SM_HURT_NORMAL + (x->sf[7] > 1.0F ? 2 : 0));
    if (status == UST_REBIRTH) x->status_frame = 1;   // the probe's first Rebirth record shows 1
    // the jump off the ledge stands the fighter 0.02 up as it leaves the ledge point, as the hand port's CLIFF_JUMP2 enter does (ledge_jump_fox 493: Fox 0.0003 -> 0.0203, ledge_jump 454 and airdodge_mario 463: Mario
    // clears the stage's side and moves at once; without it Mario's first x step was lost, 0.57 off for the rest of the air dodge; claim ult.cliff.jump2-lift)
    if (status == UST_CLIFF_JUMP2) e->posture.pos.y += 0.02F;
    // the wait out of the air tether's rewind: status_CliffWait's init puts the fighter at the ledge point plus the motion's Trans, the cliff wait's (the motion in place when it
    // reads it is still the rewind's here; sp_samus_tether 583: 81.91, not the bare ledge point 79.99; PB-T-TETHER)
    if (status == UST_CLIFF_WAIT && x->prev_status == UST_AIR_LASSO_REWIND) {
        Vec2 a;
        s32 mi = ult_motion_index(ult_char(w, e), H("cliff_wait"));
        if (mi >= 0 && ult_cliff_point(w, e, &a)) {
            Vec3 t = ult_trans_at(w, e, mi, 0.0F);
            f32 sc = ult_fp(w, e, "scale");
            e->posture.pos.x = a.x + (f32)e->posture.facing * t.z * sc, e->posture.pos.y = a.y + t.y * sc;
        }
    }
}

// The fighter manager's part of a revival, before the interpreted Rebirth's init (which takes the fighter where the manager put it: the respawn
// point): a fresh stock (no damage, the jumps and the ledge's catches back), facing right, the platform's place. ref: common
// sub_rebirth_uniq_process_init_core reads PostureModule::pos as the target.
void ult_rebirth_prepare(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    const Stage *st = world_stage(w);
    Vec2 t = { 0.0F, 0.0F };
    for (s32 k = 0; st && k < st->npoints; k++)
        if (st->points[k].kind == SM_POINT_RESPAWN && st->points[k].index == 0) t = (Vec2){ st->points[k].pos.x, st->points[k].pos.y };
    t = split_revival_point(w, e, t);   // (a split match: inside the body's own half, research/crossgame.md §18.14)
    x->pose_frozen = 0;
    ult_set_situation(w, e, SM_AIR);
    e->situation = SM_AIR;
    x->jump_count = 1;
    e->fighter.percent = 0.0F;
    e->posture.facing = 1;
    x->lr_prev = 1;
    if (e->fighter.role == SM_BODY_PARTNER && strcmp(ult_char(w, e)->base.name, "nana")) t.x -= sm_param_f(SM_P_PARTNER_BEHIND, SM_PARAM_COMMON, w->tick);   // (a partner behind its leader; the Ice Climbers' own init puts the pair rebirth_diff_x either side of the platform: popo REBIRTH init, claim ult.popo.rebirth-diff)
    e->posture.pos = e->posture.pos_prev = v3(t.x, t.y, 0.0F);
    x->cliff_count = 0, ult_iflag_set(x, ULT_IF_CLIFF_XLU, true), x->no_catch = 0, x->air_frame = 0;
    x->reaction_frame = 0.0F;
}

void ult_cliff_exit(World *w, Entity *e, s32 status, s32 next)
{
    UltExt *x = ult_ext(e);
    bool lua = status != UST_REBIRTH && lua_runs(w, e, status);   // (the interpreted statuses' own exit does the ledge's counters)
    if (!lua && (holds_ledge(status) || status == UST_CLIFF_CATCH_MOVE)) x->cliff_held = holds_ledge(next) || next == UST_CLIFF_CATCH;
    // the placed statuses' motion speed is only shown: nothing carries into the next status
    if (holds_ledge(status) || status == UST_CLIFF_CATCH_MOVE) x->en[ULT_KE_MOTION].speed[0] = x->en[ULT_KE_MOTION].speed[1] = 0.0F;
    // ref: common sub_cliff_uniq_process_exit_Common / sub_cliff_catch_move_uniq_process_exit
    if (!lua && ((holds_ledge(status) && ult_iflag(x, ULT_IF_CATCH_CLIFF)) || (status == UST_CLIFF_CATCH_MOVE && next != UST_CLIFF_CATCH))) {
        x->no_catch = (s32)cp(w, e, "cliff_no_catch_frame");
        e->hit.body.intangible = 0;
        ult_iflag_set(x, ULT_IF_CATCH_CLIFF, false);
    }
    // (the next status's init_settings puts the fighter in the air: the engine's statuses after a ledge leave that to here)
    if ((holds_ledge(status) || status == UST_CLIFF_CATCH_MOVE) && !holds_ledge(next) && next != UST_CLIFF_CATCH &&
        e->situation == SM_LEDGE)
        ult_set_situation(w, e, SM_AIR);
    if (status == UST_REBIRTH) {
        // ref: common sub_rebirth_uniq_process_exit: rebirth_invincible_frame less the time waited past
        // 0x27768e17f0 frames (to none at rebirth_wait_frame), plus rebirth_invincible_add_frame
        f32 a = ult_cp_hash(w, e, 0x27768e17f0ull), wt = cp(w, e, "rebirth_wait_frame");
        f32 t = ((f32)x->rb_frame - a) / (wt - a);
        if (t > 1.0F) t = 1.0F;
        if (t < 0.0F) t = 0.0F;
        f32 inv = cp(w, e, "rebirth_invincible_frame") * 1.0F;
        inv = inv + (0.0F - inv) * t;
        e->hit.body.state = SM_HURT_NORMAL;
        e->hit.body.invincible = (s32)(inv + cp(w, e, "rebirth_invincible_add_frame"));
        e->hit.body.timed = (u8)(SM_HURT_NORMAL + (e->hit.body.invincible > 0 ? 1 : 0));   // (the record of the first Fall already shows it, for the second fighter too: rebirth_fox 735)
    }
}

// ref: common sub_cliff_common_input (CliffCatch and CliffWait's exec)
static void cliff_input(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    f32 sx = x->pad.stick[0], sy = x->pad.stick[1], nx = cp(w, e, "cliff_next_stick");
    if (!(sm_absf(sx) > nx) && !(sm_absf(sy) > nx)) {
        x->cliff_flags |= ULT_CF_NEUTRAL;
        return;
    }
    if (!(x->cliff_flags & ULT_CF_NEUTRAL)) return;
    if (cp(w, e, "jump_stick_y") <= sy && (f32)x->pad.flick[1] < cp(w, e, "jump_flick_y")) {
        x->cliff_flags |= ULT_CF_TO_JUMP;
        return;
    }
    f32 dir = ult_atan2(sy, sm_absf(sx)), cs = cp(w, e, "cliff_climb_stick");
    if (cs < dir) {
        if (cp(w, e, "jump_stick_y") <= sy) x->cliff_flags |= ULT_CF_TO_CLIMB;
    } else if (-cs < dir && 0.0F <= sx * (f32)e->posture.facing) {
        x->cliff_flags |= ULT_CF_TO_CLIMB;
    } else {
        x->cliff_flags |= ULT_CF_TO_RELEASE;
    }
}

bool ult_cliff_exec(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    switch (x->status) {
    case UST_CLIFF_CATCH_MOVE:
        if (x->cliff_move_frames > 0) x->cliff_move_frames--;
        return true;
    case UST_CLIFF_CATCH:
        cliff_input(w, e);
        return true;
    case UST_CLIFF_WAIT:
        // ref: common sub_cliff_uniq_process_exec_status: the hang timer
        if (x->rest_time > 0) x->rest_time--;
        if (x->rest_time <= 0) x->cliff_flags |= ULT_CF_TO_DAMAGE_FALL;
        cliff_input(w, e);
        return true;
    case UST_CLIFF_CLIMB: case UST_CLIFF_ATTACK: case UST_CLIFF_ESCAPE: case UST_CLIFF_JUMP1:
    case UST_CLIFF_JUMP2: case UST_CLIFF_ROBBED:
        return true;
    case UST_REBIRTH:
        // ref: common sub_rebirth_uniq_process_exec_status, sub_rebirth_uniq_check
        if (!x->rb_move_end) {
            x->rb_elapsed++;
            f32 total = cp(w, e, "rebirth_move_frame");
            if ((f32)x->rb_elapsed > total) {
                x->rb_move_end = 1;
            } else {
                // set_restart_pos_bezier_curve (main+0x2280050)
                f32 t = (f32)x->rb_elapsed / total, u = 1.0F - t;
                f32 b = 3.0F * t * u * u * 0.69F + 3.0F * t * t * u * 0.95F + t * t * t;
                e->posture.pos.x = x->rb_start[0] + (x->rb_target[0] - x->rb_start[0]) * b;
                e->posture.pos.y = x->rb_start[1] + (x->rb_target[1] - x->rb_start[1]) * b;
            }
        }
        if (x->rb_move_end) x->rb_frame++;
        return true;
    default:
        return false;
    }
}

// The hang position: the ledge point plus the motion's Trans (x the fighter's scale) along the facing.
static Vec2 hang_pos(World *w, Entity *e, f32 frame)
{
    UltExt *x = ult_ext(e);
    Vec2 c = { 0.0F, 0.0F };
    ult_cliff_point(w, e, &c);
    Vec3 t = ult_trans_at(w, e, x->motion, frame);
    f32 sc = ult_fp(w, e, "scale");
    return (Vec2){ c.x + (f32)e->posture.facing * t.z * sc, c.y + t.y * sc };
}

static void show_motion_speed(Entity *e, Vec3 before)
{
    UltExt *x = ult_ext(e);
    for (int i = 0; i < ULT_KE_COUNT; i++) x->en[i].has_disp = 0;
    x->en[ULT_KE_MOTION].speed[0] = e->posture.pos.x - before.x;
    x->en[ULT_KE_MOTION].speed[1] = e->posture.pos.y - before.y;
}

bool ult_cliff_move(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    Vec3 before = e->posture.pos;
    switch (x->status) {
    case UST_CLIFF_CATCH_MOVE: {
        // MOTION_CLIFF_MOVE: toward the hang position at frame 0, 1/n of the way a frame
        Vec2 t = hang_pos(w, e, 0.0F);
        f32 n = (f32)(in_lua(w, e) ? x->si[5] : x->cliff_move_frames) + 1.0F;   // (CLIFF_CATCH_MOVE_WORK_INT_FRAME)
        e->posture.pos.x += (t.x - e->posture.pos.x) / n;
        e->posture.pos.y += (t.y - e->posture.pos.y) / n;
        show_motion_speed(e, before);
        return true;
    }
    case UST_CLIFF_CATCH: case UST_CLIFF_WAIT: case UST_CLIFF_CLIMB: case UST_CLIFF_ATTACK: case UST_CLIFF_ESCAPE:
    case UST_CLIFF_JUMP1: {
        // ref: common sub_cliff_uniq_process_exec_fix_pos; the catch's first frame keeps the catch position
        if (x->status == UST_CLIFF_CATCH && x->status_frame == 0) { show_motion_speed(e, before); return true; }
        Vec2 p = hang_pos(w, e, x->frame);
        Vec3 t = ult_trans_at(w, e, x->motion, x->frame);
        if (e->situation == SM_GROUND) before.y -= 0.01F;   // (the standing offset isn't the motion's)
        if (e->situation == SM_LEDGE && x->status != UST_CLIFF_JUMP1 && t.y >= 0.0F && t.z > 1e-3F) {
            // is_cliff_ground_trans: on the stage from here (GROUND_CLIFF_STOP)
            ult_set_situation(w, e, SM_GROUND);
            if (world_stage(w)) {
                f32 d;
                s32 line = env_floor_below(w, (Vec2){ p.x, p.y + 1.0F }, &d);
                if (line >= 0) e->coll.floor_line = line;
            }
        }
        if (e->situation == SM_GROUND && in_lua(w, e) && ult_sflag(x, 0x11) && world_stage(w)) {   // (the interpreted exec's GROUND_CLIFF_STOP: FLAG_TO_GROUND)
            f32 d;
            s32 line = env_floor_below(w, (Vec2){ p.x, p.y + 1.0F }, &d);
            if (line >= 0) e->coll.floor_line = line;
        }
        e->posture.pos.x = p.x;
        e->posture.pos.y = p.y;
        show_motion_speed(e, before);   // (the motion's own move: the standing offsets below aren't in it)
        if (e->situation == SM_LEDGE) e->posture.pos.x += ult_jostle_placed(w, e);
        if (e->situation == SM_GROUND) e->posture.pos.y += 0.01F;
        // on the ledge point itself (Trans (0, 0): the climb's last ledge frame) the ledge's ground stop
        // stands the fighter 0.02 up (the probe: 0.0203 there, 0.0103 standing the next frame)
        if (e->situation == SM_LEDGE && x->status != UST_CLIFF_JUMP1 && t.y >= 0.0F && sm_absf(t.z) <= 1e-3F) e->posture.pos.y += 0.02F;
        // the rhombus (the jostle pairs off the ground read its height)
        e->coll.diamond = e->coll.diamond_prev = ult_air_rhombus(w, e);
        // the getup's intangibility: to the motion's xlu end (x the regrab penalty)
        if (x->status != UST_CLIFF_CATCH && x->status != UST_CLIFF_WAIT)
            e->hit.body.state = (u8)(SM_HURT_NORMAL + (x->frame + 1.0F < (in_lua(w, e) ? x->sf[7] : x->hit_normal) ? 2 : 0));
        return true;
    }
    case UST_REBIRTH:
        show_motion_speed(e, e->posture.pos);
        return true;
    case UST_AIR_LASSO_HANG: case UST_AIR_LASSO_REWIND:
        return tether_move(w, e);   // (the air tether's rope: below)
    case 488:   // the climbers' SPECIAL_HI_CLIFF_PULL_PARTNER (KT_MOTION_CLIFF, GC_CLIFF): on the ledge she holds, placed by the motion's Trans as the hang statuses are
                // (sp_popo_belay_cliff_hi 367 .. 373: 81.705 -> 81.999; claim ult.popo.belay-cliff)
        if (!strcmp(ult_char(w, e)->base.name, "popo") || !strcmp(ult_char(w, e)->base.name, "nana")) {
            Vec2 p = hang_pos(w, e, x->frame);
            e->posture.pos.x = p.x;
            e->posture.pos.y = p.y;
            show_motion_speed(e, before);
            return true;
        }
        return false;
    default:
        return false;
    }
}

static void change(Entity *e, s32 s) { ult_request_status(e, s); }

bool ult_cliff_main(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    switch (x->status) {
    case UST_STANDBY: {
        // the wait is the one Dead's exit stored (IW_INT_DEAD_REBIRTH_WAIT_FRAME: dead_rebirth_wait_frame, or dead_up_fall_stand_by_frame after the screen KO;
        // ref: lua2cpp_common sub_dead_uniq_process_exit; claim ult.dead.up-modes)
        s32 wait = 0;
        f32 wf = ult_wk_get_int(x, 0x10000035u, &wait) && wait > 0 ? (f32)wait : cp(w, e, "dead_rebirth_wait_frame");
        // no stocks left: no revival, Standby until the match's end (stock_jack_rebel 1402 .. 1427, then the victory screen; ult_game.c last_stock_ending)
        if (w->rules.enabled && e->fighter.port >= 0 && e->fighter.port < SM_MAX_PORTS && w->rules.out[e->fighter.port]) return true;
        f32 poke = 0.0F;
        const bool handover = ult_poke_ko_due(w, e, &poke);   // (a Pokemon: the next one comes out, 25 records later; ult_players.c)
        if ((f32)x->status_frame > wf + poke + ult_brave_rebirth_extra(w, e, false)) {
            (void)ult_brave_rebirth_extra(w, e, true);
            if (!handover || !ult_poke_ko_handover(w, e)) change(e, UST_REBIRTH);
        }
        return true;
    }
    case UST_CLIFF_CATCH_MOVE: {
        // ref: common status_CliffCatchMove_Main
        Vec2 c;
        if (!ult_cliff_point(w, e, &c)) { change(e, UST_FALL); return true; }
        if (x->status_frame > 0) x->rh_top = rhombus_top(w, e);
        if (x->cliff_move_frames == 0 || c.y <= x->rh_top) change(e, UST_CLIFF_CATCH);
        return true;
    }
    case UST_CLIFF_CATCH: {
        // ref: common sub_status_CliffCatch_MainCommon
        const UltMotionDef *m = ult_motion_def(w, e, x->motion);
        if (m && x->frame + x->rate >= m->end) change(e, UST_CLIFF_WAIT);
        return true;
    }
    case UST_CLIFF_WAIT: {
        // ref: common status_CliffWait_Main
        u32 f = x->cliff_flags;
        if (f & ULT_CF_TO_DAMAGE_FALL) { change(e, UST_DAMAGE_FALL); return true; }
        if ((x->pad.cmd & ULT_CMD_JUMP_BUTTON) || (f & ULT_CF_TO_JUMP)) { ult_request_status(e, UST_CLIFF_JUMP1); return true; }
        if ((x->pad.cmd & ULT_CMD_ATTACK_N) || (x->pad.trigger & 0x2)) { change(e, UST_CLIFF_ATTACK); ult_pad_clear_commands(e); return true; }
        if (x->pad.trigger & 0x8) { change(e, UST_CLIFF_ESCAPE); ult_pad_clear_commands(e); return true; }
        if (f & ULT_CF_TO_CLIMB) { change(e, UST_CLIFF_CLIMB); return true; }
        if (x->robbed) { x->robbed = 0; change(e, UST_CLIFF_ROBBED); return true; }
        if (f & ULT_CF_TO_RELEASE) { change(e, UST_FALL); return true; }
        if (x->status_frame >= 1 && ult_motion_def(w, e, x->motion)->kind == H("cliff_catch"))
            ult_change_motion(w, e, H("cliff_wait"), 0.0F, 1.0F);
        return true;
    }
    case UST_CLIFF_CLIMB: case UST_CLIFF_ATTACK: case UST_CLIFF_ESCAPE:
        // ref: common status_CliffClimb_Main (the same shape for the attack and the roll)
        if (ult_cancel_enabled(w, e) && e->situation == SM_GROUND && ult_ground_checks(w, e)) return true;
        if (e->situation == SM_AIR) { change(e, UST_FALL); return true; }
        if (x->motion_ended) change(e, e->situation == SM_GROUND ? UST_WAIT : UST_FALL);
        return true;
    case UST_CLIFF_JUMP1:
        if (x->motion_ended) change(e, UST_CLIFF_JUMP2);
        return true;
    case UST_CLIFF_JUMP2: case UST_CLIFF_ROBBED:
        // ref: common status_CliffJump2_Main: from its second frame the air group (sub_air_check_fall_common:
        // the landing, the ledge, aerials and the air dodge, the aerial jump; airdodge_mario dodges out of it)
        if (x->status == UST_CLIFF_JUMP2 && x->status_frame > 1 && ult_air_checks(w, e)) return true;
        if (e->situation == SM_GROUND) {
            s32 heavy = (s32)ult_fp(w, e, "landing_heavy_frame");
            change(e, x->speed_y_stable_frame < heavy ? UST_LANDING_LIGHT : UST_LANDING);
            return true;
        }
        if (x->status == UST_CLIFF_JUMP2 && x->status_frame > 1 && ult_cliff_check(w, e)) return true;
        if (x->motion_ended) change(e, UST_FALL);
        return true;
    case UST_REBIRTH: {
        // ref: common sub_rebirth_common, sub_rebirth_uniq_check, status_Rebirth_Main
        if ((f32)x->rb_frame > cp(w, e, "rebirth_wait_frame")) { change(e, UST_FALL); return true; }
        if (x->rb_move_end) {
            f32 lr = (f32)e->posture.facing;
            if (x->pad.stick[1] <= cp(w, e, "squat_stick_y") || x->pad.stick[0] * lr <= cp(w, e, "turn_stick_x") ||
                cp(w, e, "walk_stick_x") <= x->pad.stick[0] * lr) {
                change(e, UST_FALL);
                return true;
            }
            if (ult_air_attack_group(w, e)) return true;
            if (x->pad.cmd & (ULT_CMD_JUMP_BUTTON | ULT_CMD_JUMP)) { ult_request_status(e, ult_flier(w, e) ? UST_FLY : UST_JUMP_AERIAL); ult_pad_clear_commands(e); return true; }
        }
        if (x->motion_ended) {
            // sub_wait_motion: the idle choice when "wait" ends
            s32 idx = -1;
            const UltChar *c = ult_char(w, e);
            if (!oracle(w, e, "wait_motion", &idx, sizeof idx)) idx = 0;
            u64 kind = idx >= 0 && (u32)idx < c->nwait ? c->wait_anims[idx].kind : H("wait");
            ult_change_motion(w, e, kind, 0.0F, 1.0F);
        }
        return true;
    }
    default:
        return false;
    }
}

// The frame's counters (the no-catch frames, the air time, the timed intangibility and invincibility)
// run early in the fighter's frame, before its status. The probe's record for a tick is taken inside
// the first fighter's frame (after that part), so the first fighter's record shows them counted and
// the others' don't yet (the probe: Fox as port 1 leaves the platform with 60 frames where Mario as
// port 0 shows 59). The first fighter counts at the end of the step, the others at the start of the next.
static bool first_fighter(const World *w, const Entity *e)
{
    for (s32 i = 0; i < entity_index(w, e); i++)
        if (w->entities[i].kind == SM_KIND_FIGHTER && w->entities[i].game == SM_GAME_ULTIMATE) return false;
    return true;
}

static void count_frame(World *w, Entity *e);

void ult_cliff_frame_end(World *w, Entity *e)
{
    if (first_fighter(w, e)) count_frame(w, e);
}

void ult_cliff_frame_start(World *w, Entity *e)
{
    if (!first_fighter(w, e)) count_frame(w, e);
}

static void count_frame(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (x->no_catch > 0 && x->stop_damage <= 0) x->no_catch--;   // (the damage stop does not count it down; claim ult.w55d.damage-cliff-no-catch)
    ult_escape_used_tick(w, e, x);
    {   // the shield's re-entry lock (INT 0x10000092, set to 11 by the shield drop, read by sub_check_command_guard): counted down a frame by C++, no lua status touches it (claim ult.input.guard-lock; 42a)
        s32 lk;
        if (ult_wk_get_int(x, 0x10000092u, &lk) && lk > 0) (void)ult_wk_set_int(x, 0x10000092u, lk - 1);
    }
    if (e->situation == SM_AIR && !x->sit_none && x->status != UST_DEMO) { if (x->stop_damage <= 0) x->air_frame++; }
    else if (e->situation == SM_GROUND || x->sit_none) x->air_frame = 0;
    HitBody *b = &e->hit.body;
    if (b->intangible > 0) b->intangible--;
    if (b->invincible > 0) b->invincible--;
    b->timed = (u8)(SM_HURT_NORMAL + (b->intangible > 0 ? 2 : b->invincible > 0 ? 1 : 0));
    if (ult_swallow_xlu(w, e) || ult_bayo_witch_xlu(w, e) || ult_elight_foresight_xlu(w, e)) b->timed = (u8)(SM_HURT_NORMAL + 2);   // (the Inhale's spit: ult_catch_special.c; Bayonetta's Witch Time, ult_slow_dodge.c)
}

// --- the cross-game ledge (XgRules; research/crossgame.md §1.5) -------------------------------------------
// ledge_held: the line whose end this fighter holds and its facing there; ledge_release: another game's
// catch took it (xg_ledge_trump).
s32 ult_ledge_held(const World *w, const Entity *e, s32 *facing)
{
    (void)w;
    if (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_ULTIMATE) return -1;
    const UltExt *x = ult_cext(e);
    // (its catch's move onto the ledge counts: another game's catch mustn't take the ledge meanwhile; so does any status that hangs it on
    // the ledge, the Belay's partner pulling the other climber up included: CLIFF_PULL_PARTNER 488, which has no catch flag; XG-LEDGE)
    // (and a catch asked for this frame, its status not entered yet: the rest of the frame's fighters must see it taken, else one of
    // another game trumped by it caught it again at once, both on it; XG-LEDGE)
    bool hangs = e->situation == SM_LEDGE && x->cliff_held;
    bool asked = x->cliff_held && (x->next_status == UST_CLIFF_CATCH_MOVE || x->next_status == UST_CLIFF_WAIT);
    if ((!ult_iflag(x, ULT_IF_CATCH_CLIFF) && x->status != UST_CLIFF_CATCH_MOVE && !hangs && !asked) || x->cliff_line < 0) return -1;
    *facing = x->cliff_lr;
    return x->cliff_line;
}

// Trumped by another game's catch: CliffRobbed, as a same-frame catch drawn against it.
void ult_ledge_release(World *w, Entity *e)
{
    if (ult_ledge_held(w, e, &(s32){ 0 }) < 0) return;
    ult_change_status(w, e, UST_CLIFF_ROBBED);
}

// --- the air tether: AIR_LASSO_REACH / _HANG / _REWIND (PB-T-TETHER; claim ult.tether.stand-in) ------------
// In the game the hook is an article (Samus's beam, the Links' hookshot, Zero Suit Samus's whip, Lucas's Rope Snake, Byleth's sword ...) whose own code holds the rope and
// tells the fighter by link events (FighterStatusUniqProcessAirLassoCommon_notify_event_link: weapon_lasso_hang starts AIR_LASSO_HANG with STATUS_AIR_LASSO_HANG_WORK_INT_FRAME
// = air_lasso_data frame; weapon_lasso_hang_rewind_end ends AIR_LASSO_REWIND on the ledge, CLIFF_WAIT, or FALL). None of those articles is made here, so this stands in for them:
//   the catch    the fighter's own check (STATUS_AIR_LASSO_FLAG_CHECK, which the move's script turns on, and sub_fighter_general_term_is_cliff_check_pos): GroundModule
//                is_status_cliff / can_entry_cliff find a ledge in the hang data box the status selected (cliff_hang_data[1], AIR_LASSO), the lifted code checks the facing;
//   the reach    AIR_LASSO_REACH lasts no record (sp_samus_tether 453 -> 454, sp_master_tether 460 -> 461): HANG is asked for at once;
//   the hang     the fighter on a rope from the ledge point (PB-U-TETHER3; claim ult.tether.rope-model, divergence ult.tether.rope): the rope's end 8 above the
//                fighter's place, its length the distance at the catch but at least the article's hang_dist, slack allowed (a rope, not a rod: Ivysaur's vine rises
//                above the ledge, sp_pfushigisou_tether 465 .. 468); the fighter keeps the speed of its catch and falls by the lasso article's gravity_hang / 60 x
//                (1 + tip_angle_max / 50) a frame, and the stage's sides (the ground correction after the move, with a rhombus fighter_size wide: ult_tether_rhombus)
//                throw it back by restitution_rate_hang (a fit of seven recordings, the article's own rope physics being unread);
//   the rewind   rewind_frame frames (9) along the rope, from where it began to cliff_wait's distance from the ledge point, the rope's angle kept; then CLIFF_WAIT
//                at the hang place (sp_samus_tether 574 .. 583, sp_jack_tether 588 .. 597).
// The lifted HANG main does the rest: its own frame count and buttons (-> REWIND), the AIR_LASSO_HANG box's catch (-> CLIFF_CATCH_MOVE), a fall or a landing.
#define TETHER_FLAG_CHECK 0x2100000Du   // FIGHTER_STATUS_AIR_LASSO_FLAG_CHECK
#define TETHER_HANG_FRAME 0x11000007u   // FIGHTER_STATUS_AIR_LASSO_HANG_WORK_INT_FRAME
// the rope's state in status floats the lifted HANG / REWIND code does not use (0x1000020 ..: the fighter's speed x, y, the rope's length, the rewind's start angle and
// distance from the ledge point, the place the rope left the fighter at in the last record)
enum { TW_VX = 32, TW_VY = 33, TW_LEN = 34, TW_ANG0 = 35, TW_R0 = 36, TW_QX = 37, TW_QY = 38 };
static const f32 kTetherHandY = 8.0F, kTetherGravityPerSec = 1.0F / 60.0F, kTetherTipGain = 1.0F / 50.0F;
// the lasso articles' param groups in the fighter's vl.prc (the one that holds gravity_hang): Samus's and Dark Samus's beam, Zero Suit Samus's whip, Lucas's Rope Snake,
// Toon Link's and Young Link's hookshot, Joker's grappling hook, Byleth's sword, Ivysaur's vine, Isabelle's line, Min Min's arm, Simon's and Richter's whip
static const char *const kLassoParams[] = { "param_gbeam", "param_whip2", "param_himohebi2", "param_hookshot", "param_wirerope", "param_sword", "param_vine",
                                            "param_fishingline", "param_spiral", "param_whipwire" };

// The fighter's hanging rhombus reaches out (vl.prc map_coll_data_air_lasso with an offset node: Byleth's sword nodes trans / handr / top 9.5 along the blade, Min Min's
// shoulderl (5, 15, 0) along her arm; Joker's list has none). Such a hang takes the ledge at its first check (sp_tantan_tether: CLIFF_CATCH_MOVE in the hang's second
// record, 462; sp_master_tether: CLIFF_CATCH 465, the hang's fifth), where the others hang on (the hang's box is measured from the rhombus GroundModule
// set_rhombus_modify_air_lasso makes, unread). Tier 4, claim ult.tether.reach-rhombus.
// The reach is the longest offset of the list (Byleth 9.5, Min Min 15.8): the hang box grown by it each way. A catch is taken at the first check only when the ledge
// is in that grown box; hanging further below (the playtest of 2026-12-21, byleth-fox 4 / 5: the sword caught the ledge from 78 below) the fighter hangs on the rope as
// the others do, where ours had taken the ledge from any distance (claim ult.tether.reach-rhombus).
static f32 lasso_rhombus_reach(const World *w, const Entity *e)
{
    if (!ult_vl_has(w, e, "map_coll_data_air_lasso", "offset_x")) return 0.0F;
    f32 r2 = 0.0F;
    for (u32 r = 0; r < 16; r++) {
        const f32 ox = ult_vl_at(w, e, "map_coll_data_air_lasso", r, "offset_x"), oy = ult_vl_at(w, e, "map_coll_data_air_lasso", r, "offset_y"),
                  oz = ult_vl_at(w, e, "map_coll_data_air_lasso", r, "offset_z"), d = ox * ox + oy * oy + oz * oz;
        if (d > r2) r2 = d;
    }
    return r2 > 0.0F ? sm_sqrtf(r2) : 0.0F;
}

// GroundModule::is_status_cliff / can_entry_cliff for a fighter whose tether is checking (same: can_entry_cliff_same, the ledge it hangs from is in the box)
bool ult_tether_ledge(World *w, Entity *e, bool same)
{
    UltExt *x = ult_ext(e);
    if (e->situation != SM_AIR) return false;
    bool on = false;
    // (not in the status's first main: the move's script turns the check on after it, sp_samus_tether 453 is still AIR_LASSO with the ledge in the box)
    if (!same && (x->status_frame == 0 || !((ult_wk_get_flag(x, TETHER_FLAG_CHECK, &on) && on) || whip_air_check(w, e)))) return false;
    if (same && (!x->cliff_held || x->cliff_line < 0)) return false;
    s8 lr;
    if (same && x->status == UST_AIR_LASSO_HANG) {
        const f32 reach = lasso_rhombus_reach(w, e);
        if (reach > 0.0F) {
            const s32 line = find_ledge_grown(w, e, &lr, reach);
            if (line == x->cliff_line) return true;
        }
    }
    s32 line = find_ledge(w, e, &lr);
    if (line < 0) return false;
    // another game's fighter on it (research/crossgame.md §1.5): the hook doesn't take a held ledge, and loses its own when another game's
    // fighter catches it during the hang (the plain catch's xg_ledge_catch is never asked on this path: Min Min's arm hung her on the ledge
    // an SSB64 fighter held, both on it; XG-LEDGE)
    if (xg_ledge_taken(w, e, line, lr)) return false;
    if (same) return line == x->cliff_line && lr == x->cliff_lr;
    x->cliff_line = (s16)line;
    x->cliff_lr = lr;
    x->rh_top = rhombus_top(w, e);
    return true;
}

// The record's start, before the motion's script runs (ult_game.c act): a ledge box a game script selected in the last record takes effect now (ULT_WK_CLIFF bit 8 and
// bits 10 .. 16, set by the script op in ult_game.c). In the game the status's main runs before the motion's script in a frame, so the box a script selects is seen by the next
// frame's check: sp_master_tether, box 1 (AIR_LASSO) selected at frame(15) in 460 and the ledge taken at 461, not 460 (box 1 holds it at 460; claim ult.tether.script-select).
// The work is written only when a select is pending (a status int written every record for every fighter disturbed Fox's Disable bind, sp_mewtwo_disable_hit).
void ult_tether_frame_start(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (x->status < 0) return;
    s32 cw = 0;
    if (whip_fighter(w, e) && whip_flag(x, "FIGHTER_SIMON_INSTANCE_WORK_ID_FLAG_ATTACK_AIR_LASSO_FLAG_IS_CHECK") && ult_wk_get_int(x, ULT_WK_CLIFF, &cw) && !(cw & ULT_CW_WHIP))
        (void)ult_wk_set_int(x, ULT_WK_CLIFF, cw | ULT_CW_WHIP);   // (the whip aerial's check began in an earlier record: whip_air_check)
    cw = 0;
    if (!ult_wk_get_int(x, ULT_WK_CLIFF, &cw) || !(cw & ULT_CW_PENDING)) return;
    (void)ult_wk_set_int(x, ULT_WK_CLIFF, (cw & (1 | ULT_CW_WHIP | ULT_CW_NONE_BEFORE)) | (ULT_CW_PBOX(cw) << 1));
}

// After the status's main (ult_status_main): REACH -> HANG, the hang's frame count, the rewind's end
void ult_tether_main(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (x->status == UST_AIR_LASSO || x->status == UST_AIR_LASSO_REACH) x->sf[TW_LEN] = 0.0F;
    if (x->next_status >= 0) return;
    if (x->status == UST_AIR_LASSO_REACH && e->situation == SM_AIR && x->cliff_line >= 0) {
        ult_cliff_entry(w, e);   // (the ground module stays in its cliff state from the check on: HANG's init asks is_status_cliff with the check flag gone)
        ult_request_status(e, UST_AIR_LASSO_HANG);
    } else if (x->status == UST_AIR_LASSO_HANG && x->status_frame == 0) {
        (void)ult_wk_set_int(x, TETHER_HANG_FRAME, (s32)ult_vl(w, e, "air_lasso_data", "frame"));
        if (whip_hang(w, e)) {   // (the whip of an aerial is out already: air_catch_hit from the hang's first record, sp_simon_tether_f / sp_richter_tether_f 465)
            ult_change_motion(w, e, H("air_catch_hit"), 0.0F, 1.0F);
            (void)ult_wk_set_flag(x, 0x21000017u, true);   // STATUS_AIR_LASSO_HANG_FLAG_EXTEND_ARM
        }
    } else if (x->status == UST_AIR_LASSO_HANG && x->status_frame == 2 && !whip_hang(w, e) && ult_motion_index(ult_char(w, e), H("air_catch_hit")) >= 0) {
        // the rope's hang_main event with the arm stretched (the notify's EXTEND_ARM branch): air_catch_hit from the hang's third frame, then the lifted main's next motion at its end
        // (sp_samus_tether 456 .. 530, 531 on)
        ult_change_motion(w, e, H("air_catch_hit"), 0.0F, 1.0F);
        (void)ult_wk_set_flag(x, 0x21000017u, true);   // STATUS_AIR_LASSO_HANG_FLAG_EXTEND_ARM
    } else if (x->status == UST_AIR_LASSO_REWIND && (f32)x->status_frame >= ult_vl(w, e, "air_lasso_data", "rewind_frame")) {
        // (the reel's end takes the ledge: another game's fighter that caught it meanwhile is trumped, or keeps it under an exclusive rule)
        ult_request_status(e, x->cliff_held && x->cliff_line >= 0 && xg_ledge_catch(w, e, x->cliff_line, x->cliff_lr) ? UST_CLIFF_WAIT : UST_FALL);
    }
}

// The lasso article's param group (NULL: none; the defaults below stand in)
static const char *lasso_params(const World *w, const Entity *e)
{
    for (u32 i = 0; i < SM_ARRAY_COUNT(kLassoParams); i++)
        if (ult_vl_has(w, e, kLassoParams[i], "gravity_hang")) return kLassoParams[i];
    return NULL;
}

// ref: GroundModule::set_rhombus_modify_air_lasso(boma, true) (AIR_LASSO_HANG's init; the shape the native makes is not read): while the fighter hangs, the stage's sides meet a
// small rhombus at its place, the lasso article's fighter_size each way (sp_samus_tether 472: her place 0.1 off the stage's slanted side, where the standing rhombus
// stops her 10 units short). Tier 4, claim ult.tether.rope-model.
bool ult_tether_rhombus(const World *w, const Entity *e, Diamond *out)
{
    if (ult_cext(e)->status != UST_AIR_LASSO_HANG) return false;
    const char *pg = lasso_params(w, e);
    f32 fs = pg ? ult_vl(w, e, pg, "fighter_size") : 2.0F;
    *out = (Diamond){ .top = 2.0F * fs, .bottom = 0.0F, .side_y = fs, .left = -fs, .right = fs };
    return true;
}

// The place while hanging and reeling in (ult_cliff_move)
static bool tether_move(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    Vec2 a;
    if (!x->cliff_held || !ult_cliff_point(w, e, &a)) return false;
    Vec2 p = { e->posture.pos.x, e->posture.pos.y };
    if (x->status == UST_AIR_LASSO_REWIND) {
        // along the rope: from the distance it began at to cliff_wait's hang place's distance from the ledge point in rewind_frame frames, at the angle it began at
        const UltChar *c = ult_char(w, e);
        s32 mi = ult_motion_index(c, H("cliff_wait"));
        Vec3 t = mi >= 0 ? ult_trans_at(w, e, mi, 0.0F) : (Vec3){ 0.0F, 0.0F, 0.0F };
        f32 sc = ult_fp(w, e, "scale");
        Vec2 g = { a.x + (f32)e->posture.facing * t.z * sc, a.y + t.y * sc };
        if (x->status_frame == 0 || x->sf[TW_LEN] <= 0.0F) {
            x->sf[TW_ANG0] = ult_atan2(p.x - a.x, a.y - p.y);
            x->sf[TW_R0] = sm_sqrtf((p.x - a.x) * (p.x - a.x) + (p.y - a.y) * (p.y - a.y));
            x->sf[TW_LEN] = 1.0F;
        }
        f32 rg = sm_sqrtf((g.x - a.x) * (g.x - a.x) + (g.y - a.y) * (g.y - a.y));
        f32 n = ult_vl(w, e, "air_lasso_data", "rewind_frame");
        f32 k = n > 0.0F ? ((f32)x->status_frame + 1.0F) / n : 1.0F;
        if (k > 1.0F) k = 1.0F;
        f32 r = x->sf[TW_R0] + (rg - x->sf[TW_R0]) * k, s, co;
        ult_sincos(x->sf[TW_ANG0], &s, &co);
        e->posture.pos.x = a.x + r * s;
        e->posture.pos.y = a.y - r * co;
        return true;
    }
    const char *pg = lasso_params(w, e);
    f32 gh = pg ? ult_vl(w, e, pg, "gravity_hang") : 6.0F, tip = pg ? ult_vl(w, e, pg, "tip_angle_max") : 0.0F;
    f32 rest = pg ? ult_vl(w, e, pg, "restitution_rate_hang") : 0.33F;
    f32 grav = gh * kTetherGravityPerSec * (1.0F + tip * kTetherTipGain);
    f32 v[2] = { x->sf[TW_VX], x->sf[TW_VY] };
    if (x->sf[TW_LEN] <= 0.0F) {   // (the catch's record: the rope from here, at least the article's hang_dist long, the fighter's speed its record's)
        f32 hx = p.x - a.x, hy = p.y + kTetherHandY - a.y;
        f32 r = sm_sqrtf(hx * hx + hy * hy), hd = pg ? ult_vl(w, e, pg, "hang_dist") : 0.0F;
        if (r < hd) r = hd;   // (Ivysaur's vine, 20: she catches 17.9 off and swings 22 .. 25 out, sp_pfushigisou_tether; the others' 6 is shorter than any catch)
        x->sf[TW_LEN] = r < 1.0F ? 1.0F : r;
        ult_sum_speed_rec(e, v);
    } else {
        // the stage's sides: the ground correction (ult_env_update, the fighter's rhombus) moved the place the rope left; the speed into the side is thrown back by
        // restitution_rate_hang
        f32 dx = p.x - x->sf[TW_QX], dy = p.y - x->sf[TW_QY], d = sm_sqrtf(dx * dx + dy * dy);
        if (d > 1.0e-4F) {
            f32 nx = dx / d, ny = dy / d, vn = v[0] * nx + v[1] * ny;
            if (vn < 0.0F) v[0] -= (1.0F + rest) * vn * nx, v[1] -= (1.0F + rest) * vn * ny;
        }
    }
    v[1] -= grav;
    Vec2 q = { p.x + v[0], p.y + v[1] };
    f32 hx = q.x - a.x, hy = q.y + kTetherHandY - a.y, r = sm_sqrtf(hx * hx + hy * hy), len = x->sf[TW_LEN];
    if (r > len) {   // (the rope taut: back onto its circle, the speed outward along it taken away)
        f32 ux = hx / r, uy = hy / r, vr = v[0] * ux + v[1] * uy;
        q.x -= ux * (r - len);
        q.y -= uy * (r - len);
        if (vr > 0.0F) v[0] -= vr * ux, v[1] -= vr * uy;
    }
    x->sf[TW_VX] = v[0];
    x->sf[TW_VY] = v[1];
    x->sf[TW_QX] = q.x;
    x->sf[TW_QY] = q.y;
    e->posture.pos.x = q.x;
    e->posture.pos.y = q.y;
    return true;
}
