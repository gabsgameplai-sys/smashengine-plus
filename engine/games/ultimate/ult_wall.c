// ult_wall.c — wall cling (ATTACH_WALL 0x6F, ATTACH_WALL_WAIT 0x70 and the DETACH_WALL* statuses 0x71 .. 0x73) and the wall jump (WALL_JUMP 0x6E): the
// C++ halves the lifted lua2cpp_common statuses lean on (PB-U-WALLCLING; claims ult.wall.*).
//
// The lua decides when (sub_transition_group_check_air_wall_jump with sub_fighter_general_term_is_can_attach_wall / _is_can_wall_jump, the statuses' mains);
// what the game's C++ does around it is here, fitted to the Eden recordings on Yoshi's Story's left wall (sp_gekkouga_cling_*, sp_mario_walljump):
// - GroundModule::is_attachable(side): the wall line the side touches lacks the LVD attribute bit 12 (lvd-rs `not_attach`; Pokemon Stadium's deep pillar walls
//   carry it). GROUND_TOUCH_FLAG_LEFT (2) is the body's left side, which touches a +x facing (RWALL) line; RIGHT (4) the right side and a -x facing (LWALL) line.
// - get_touch_wall_cliff_pos(side): the ledge at the top of the touched wall (the line chain followed up to a floor whose end is a ledge).
// - sv_fighter_util::adjust_wall: the fighter turned and its side put on the wall (the cling's and the wall jump's inits, sub_uniq_process_Passive_init, which also
//   picks the motions and sets the cling's time from IW_INT_ATTACH_WALL_COUNT). While clinging the body stays on the wall (GroundModule::attach): the place is put back
//   against it every tick as the pose changes the rhombus.
// - in ATTACH_WALL / ATTACH_WALL_WAIT a flick away from the wall (CAT1 WALL_JUMP_LEFT / _RIGHT) is a WALL_JUMP before the lua main runs (the main itself only knows
//   the held stick's DETACH_WALL, the jump button's DETACH_WALL_JUMP and the stick down's DETACH_WALL_FALL).
// - the instance counters: NO_ATTACH_WALL_FRAME, WALL_JUMP_PAST_FRAME and DISABLE_WALL_JUMP_FRAME count down each tick; the cling and wall-jump counts start over
//   on the floor.
// The kinetic types (WALL_JUMP 0x2C, DETACH_WALL 0x2D, DETACH_WALL_JUMP 0x2E, DETACH_WALL_FALL 0x2F) are in ult_kinetic.c.
#include <string.h>

#include "sm_env.h"
#include "sm_stage.h"

#include "ult_game.h"
#include "ult_hash.h"
#include "ult_lua.h"
#include "ult_status.h"
#include "ult_work.h"

enum { GT_LEFT = 2, GT_RIGHT = 4 };
#define IW_INT_WALL_JUMP_COUNT 0x10000005u          // FIGHTER_INSTANCE_WORK_ID_INT_WALL_JUMP_COUNT
#define IW_INT_WALL_JUMP_PAST_FRAME 0x10000006u     // FIGHTER_INSTANCE_WORK_ID_INT_WALL_JUMP_PAST_FRAME
#define IW_INT_NO_ATTACH_WALL_FRAME 0x1000000Cu     // FIGHTER_INSTANCE_WORK_ID_INT_NO_ATTACH_WALL_FRAME
#define IW_INT_ATTACH_WALL_COUNT 0x1000000Du        // FIGHTER_INSTANCE_WORK_ID_INT_ATTACH_WALL_COUNT
#define IW_INT_DISABLE_WALL_JUMP_FRAME 0x10000090u  // FIGHTER_INSTANCE_WORK_ID_INT_DISABLE_WALL_JUMP_FRAME
#define SW_INT_ATTACH_WALL_FRAME 0x11000007u        // FIGHTER_STATUS_ATTACH_WALL_WORK_INT_FRAME
#define SW_INT_WALL_JUMP_DISABLE_CONT 0x11000007u   // FIGHTER_STATUS_WALL_JUMP_WORK_INT_DISABLE_CONT_FRAME
#define LVD_NOT_ATTACH (1u << 12)                   // the collision attribute bit lvd-rs names not_attach
static const f32 kProbe = 0.5F;                     // how far past the side corner the attached body still finds its wall
static const f32 kGap = 0.01F;                      // the attached side corner's distance from the wall line

static bool clinging(s32 st) { return st == UST_ATTACH_WALL || st == UST_ATTACH_WALL_WAIT; }
// the ground module still holds the body on the wall: in the cling, and in the init of the status the cling hands over to (the wall jump's FL_get_wall_lr)
static bool attached_now(const UltExt *x) { return clinging(x->status) || (x->status_frame == 0 && clinging(x->prev_status)); }

// The wall line the body's side corner reaches (within kProbe past it): the nearest crossing of a horizontal segment from the body's middle to past the corner, against the
// lines whose solid side faces the body (GT_RIGHT: LWALL lines, GT_LEFT: RWALL lines).
static bool wall_probe_reach(const World *w, const Entity *e, u32 side, f32 reach, s32 *line, Vec2 *at)
{
    const Stage *st = world_stage(w);
    if (!st) return false;
    const Diamond *d = &e->coll.diamond;
    f32 y = e->posture.pos.y + d->side_y, x0 = e->posture.pos.x;
    f32 x1 = side == GT_RIGHT ? x0 + reach : x0 - reach;
    u8 kind = side == GT_RIGHT ? SM_LINE_LWALL : SM_LINE_RWALL;
    f32 best = 2.0F;
    for (s32 l = 0; l < st->nlines; l++) {
        if (st->lines[l].kind != kind || stage_line_absent(st, l)) continue;
        for (s32 s = 0; s < stage_line_nsegs(st, l); s++) {
            Vec2 p = stage_line_vert(st, l, s), q = stage_line_vert(st, l, s + 1);
            f32 lo = p.y < q.y ? p.y : q.y, hi = p.y < q.y ? q.y : p.y;
            if (y < lo || y > hi || hi == lo) continue;
            f32 xw = p.x + (q.x - p.x) * (y - p.y) / (q.y - p.y);
            f32 t = (xw - x0) / (x1 - x0);
            if (t >= 0.0F && t <= 1.0F && t < best) {
                best = t;
                if (line) *line = l;
                if (at) *at = (Vec2){ xw, y };
            }
        }
    }
    return best <= 1.0F;
}
static bool wall_probe(const World *w, const Entity *e, u32 side, s32 *line, Vec2 *at)
{
    return wall_probe_reach(w, e, side, (side == GT_RIGHT ? e->coll.diamond.right : -e->coll.diamond.left) + kProbe, line, at);
}

// The side the clinging fighter's wall is on: it faces away from it.
static u32 cling_side(const Entity *e) { return e->posture.facing < 0 ? GT_RIGHT : GT_LEFT; }

u32 ult_wall_touch(const World *w, const Entity *e)
{
    u32 t = 0;
    if (e->coll.mask_stat & SM_COLL_RWALL) t |= GT_LEFT;
    if (e->coll.mask_stat & SM_COLL_LWALL) t |= GT_RIGHT;
    if (e->kind == SM_KIND_FIGHTER && attached_now(ult_cext(e)) && wall_probe(w, e, cling_side(e), NULL, NULL)) t |= cling_side(e);
    return t;
}

// The wall line the side touches (-1 none): the contact's latched line, else (clinging) the probe's.
static s32 touched_line(const World *w, const Entity *e, u32 side, Vec2 *at)
{
    s32 l = -1;
    Vec2 p;
    if (wall_probe(w, e, side, &l, &p)) {
        if (at) *at = p;
        return l;
    }
    if (side == GT_LEFT && (e->coll.mask_stat & SM_COLL_RWALL)) l = e->coll.rwall_line;
    if (side == GT_RIGHT && (e->coll.mask_stat & SM_COLL_LWALL)) l = e->coll.lwall_line;
    if (at) *at = (Vec2){ e->posture.pos.x + (side == GT_RIGHT ? e->coll.diamond.right : e->coll.diamond.left), e->posture.pos.y + e->coll.diamond.side_y };
    return l;
}

// ref: GroundModule::is_attachable(boma, GroundTouchFlag) (claim ult.wall.attachable)
bool ult_wall_attachable(const World *w, const Entity *e, u32 side)
{
    const Stage *st = world_stage(w);
    if (!st || (side != GT_LEFT && side != GT_RIGHT)) return false;
    s32 l = touched_line(w, e, side, NULL);
    if (l < 0 || l >= st->nlines) return false;
    return !(st->verts[st->lines[l].v0].game_flags & LVD_NOT_ATTACH);
}

// ref: GroundModule::get_touch_pos(boma, side) for a wall side: where the side corner meets the wall
bool ult_wall_touch_pos(const World *w, const Entity *e, u32 side, Vec2 *out)
{
    if (side != GT_LEFT && side != GT_RIGHT) return false;
    return touched_line(w, e, side, out) >= 0;
}

// ref: GroundModule::get_touch_wall_cliff_pos(boma, side, Vector2f *out) -> bool: the ledge over the touched wall: the wall's line chain followed upward
// (StageLine.next is the neighbour at a wall's top) through walls to the first floor; when that floor's end there is a ledge, its point (claim ult.wall.cliff-pos)
bool ult_wall_cliff_pos(const World *w, const Entity *e, u32 side, Vec2 *out)
{
    const Stage *st = world_stage(w);
    if (!st) return false;
    s32 l = touched_line(w, e, side, NULL);
    for (int guard = 0; l >= 0 && l < st->nlines && guard < 16; guard++) {
        const StageLine *ln = &st->lines[l];
        if (ln->kind == SM_LINE_FLOOR) {
            // the floor's end next to the wall: the vertex nearer the wall's top
            s32 n = stage_line_nsegs(st, l);
            Vec2 a = stage_line_vert(st, l, 0), b = stage_line_vert(st, l, n);
            u32 fa = stage_line_flags(st, l, 0), fb = stage_line_flags(st, l, n - 1);
            bool left_end = side == GT_RIGHT;   // (a wall on the body's right is the stage's left side: its ledge is the floor's left end)
            Vec2 p = (a.x < b.x) == left_end ? a : b;
            u32 f = (a.x < b.x) == left_end ? fa : fb;
            if (!(f & (SM_SURF_LEDGE_L | SM_SURF_LEDGE_R))) return false;
            if (out) *out = p;
            return true;
        }
        if (ln->kind == SM_LINE_CEIL) return false;
        l = ln->next;
    }
    return false;
}

bool ult_wall_attached(const World *w, const Entity *e)
{
    return e->kind == SM_KIND_FIGHTER && clinging(ult_cext(e)->status) && wall_probe(w, e, cling_side(e), NULL, NULL);
}

// The body's side put on the wall (the place along x where its side corner meets the line at the corner's height).
static void stick_to_wall(World *w, Entity *e, u32 side, f32 reach)
{
    Vec2 at;
    if (!wall_probe_reach(w, e, side, reach, NULL, &at)) return;
    e->posture.pos.x = at.x - (side == GT_RIGHT ? e->coll.diamond.right + kGap : e->coll.diamond.left - kGap);
}

static s32 iw_int(const UltExt *x, u32 id)
{
    s32 v = 0;
    (void)ult_wk_get_int(x, id, &v);
    return v;
}

// ref: sv_fighter_util::adjust_wall(L, lr, dir, f32, bool, bool): the fighter turned to lr (when not 0) and its side put on the wall it touches, the wall on the side
// `dir` points away from (dir is the way the wall faces: sub_uniq_process_Passive_init passes (lr, lr) for the cling and the wall jump, StopWall (lr, -lr)). The side corner
// stops 0.01 off the line, as the game's record shows (sp_gekkouga_cling_hold 312: the rhombus's right corner at -66.336, the wall at -66.326; claim ult.wall.adjust)
void ult_wall_adjust(World *w, Entity *e, f32 lr, f32 dir)
{
    UltExt *x = ult_ext(e);
    if (lr != 0.0F) {
        e->posture.facing = lr < 0.0F ? -1 : 1;
        x->lr_prev = (s8)e->posture.facing;
    }
    if (dir == 0.0F) return;
    u32 side = dir > 0.0F ? GT_LEFT : GT_RIGHT;
    const Diamond old = e->coll.diamond;   // (the shape that made the contact: the body moves from there onto the wall)
    if (e->situation == SM_AIR) e->coll.diamond = e->coll.diamond_prev = ult_air_rhombus(w, e);   // (the pose of the status's new motion)
    stick_to_wall(w, e, side, (side == GT_RIGHT ? (old.right > e->coll.diamond.right ? old.right : e->coll.diamond.right) : (old.left < e->coll.diamond.left ? -old.left : -e->coll.diamond.left)) + kProbe);
}

// Once a tick, after the ground pass and before the status's main (ult_game.c collide)
void ult_wall_tick(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    static const u32 kDown[3] = { IW_INT_NO_ATTACH_WALL_FRAME, IW_INT_WALL_JUMP_PAST_FRAME, IW_INT_DISABLE_WALL_JUMP_FRAME };
    for (int i = 0; i < 3; i++) {
        s32 v = iw_int(x, kDown[i]);
        if (v > 0) (void)ult_wk_set_int(x, kDown[i], v - 1);
    }
    if (e->situation == SM_GROUND) {
        if (iw_int(x, IW_INT_ATTACH_WALL_COUNT)) (void)ult_wk_set_int(x, IW_INT_ATTACH_WALL_COUNT, 0);
        if (iw_int(x, IW_INT_WALL_JUMP_COUNT)) (void)ult_wk_set_int(x, IW_INT_WALL_JUMP_COUNT, 0);
    }
    if (clinging(x->status) && !x->stopped) stick_to_wall(w, e, cling_side(e), (cling_side(e) == GT_RIGHT ? e->coll.diamond.right : -e->coll.diamond.left) + kProbe);
}

// CAT1 WALL_JUMP_LEFT (0x8000000: off a wall on the body's left, the stick flicked right) / WALL_JUMP_RIGHT (0x10000000): the stick past wall_jump_stick_x
// within wall_jump_flick_x frames of its flick (claim ult.wall.jump-command)
u32 ult_wall_jump_cmd(const World *w, const Entity *e)
{
    if (e->situation == SM_GROUND) return 0;
    const UltPad *p = &ult_cext(e)->pad;
    if ((f32)p->flick[0] >= ult_cp(w, e, "wall_jump_flick_x")) return 0;
    if (p->stick[0] >= ult_cp(w, e, "wall_jump_stick_x")) return 0x8000000u;
    if (p->stick[0] <= -ult_cp(w, e, "wall_jump_stick_x")) return 0x10000000u;
    return 0;
}

// ATTACH_WALL / ATTACH_WALL_WAIT: the flick away from the wall is the wall jump, ahead of the lua main (sp_gekkouga_cling_off 312 -> 313 WALL_JUMP). True: changed.
bool ult_wall_main(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (!clinging(x->status) || x->next_status >= 0) return false;
    u32 c = ult_wall_jump_cmd(w, e), side = cling_side(e);
    if (!((side == GT_LEFT && (c & 0x8000000u)) || (side == GT_RIGHT && (c & 0x10000000u)))) return false;
    x->next_status = UST_WALL_JUMP;
    return true;
}

// The wall jump's control energy stands still while STATUS_WALL_JUMP_WORK_INT_DISABLE_CONT_FRAME counts down (no stick, no brake: sp_gekkouga_cling_off 318 .. 321 at -1.17)
bool ult_wall_control_frozen(const World *w, const Entity *e)
{
    (void)w;
    const UltExt *x = ult_cext(e);
    return x->status == UST_WALL_JUMP && x->kinetic_type == 0x2C && iw_int(x, SW_INT_WALL_JUMP_DISABLE_CONT) > 0;
}
