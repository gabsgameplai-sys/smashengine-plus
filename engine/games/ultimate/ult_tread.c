// ult_tread.c — the tread jump (a stomp on a head; research/ultimate/status_interpreter.md section 54f, claim ult.tread-jump.trigger).
//
// The game's common air check (lua2cpp_common sub_transition_group_check_air_tread_jump) asks the C++ side (sv_battle_object::notify_event_msc_cmd, an event the
// engine never sees) whether the jumper's tread range overlaps a head it may stomp; on a yes the jumper leaves for TREAD_JUMP (184) and the stomped fighter for
// TREAD_DAMAGE (185, on the floor) or TREAD_DAMAGE_AIR (187). Both statuses are the interpreted common ones; this file is the C++ between them: the area test,
// the pairing, the model constraint that carries the jumper on the stomped fighter's joint, and the work ints the lifted code reads.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ult_game.h"
#include "ult_hash.h"
#include "ult_lua.h"
#include "ult_lua_int.h"
#include "ult_status.h"
#include "ult_work.h"

enum {
    TR_JUMP = 0xB8, TR_DAMAGE = 0xB9, TR_DAMAGE_RV = 0xBA, TR_DAMAGE_AIR = 0xBB, TR_FALL = 0xBC,
    IW_TREAD_JUMP_COUNT = 0x10000007, IW_NO_TREAD_FRAME = 0x10000008, IW_TREAD_TARGET_ID = 0x10000009, IW_TREAD_TARGET_CATEGORY = 0x1000000A,
    SW_TREAD_FLOAT_JUMP_SPEED_MUL = 0x1000007,
};

static s32 wi(const UltExt *x, u32 id)
{
    s32 v = 0;
    return ult_wk_get_int(x, id, &v) ? v : 0;
}

// ref: FIGHTER_STATUS_TRANSITION_TERM_ID_CONT_TREAD_JUMP / _BUTTON (0x40 / 0x41): the statuses that call the air check enable them

// A fighter in a status whose pre says TREAD_ENABLE (set_fighter_status_data in the lifted status_pre_* of lua2cpp_common: the stand, walk, dash, run, turns, squat,
// jump squat, jump, air jump, fall, landing, ledge teeter, damage and tumble statuses, the pass-through, the dizzy and slip statuses, the appeal) can be stomped. The rest
// (the dodges, the shield, the attacks, the specials, the down and tech statuses, the throws and holds, the entry and death) cannot.
static bool stompable_status(s32 s)
{
    if (s >= UST_WAIT && s <= UST_LANDING_LIGHT) return s != UST_FALL_SPECIAL || true;   // WAIT .. LANDING_LIGHT (stand, walk, dash, run, turns, squat, jump, fall, landing)
    switch (s) {
    case UST_PASS: case UST_OTTOTTO: case UST_OTTOTTO_WAIT: case UST_DAMAGE: case UST_DAMAGE_AIR: case UST_DAMAGE_FLY: case UST_DAMAGE_FLY_ROLL:
    case UST_DAMAGE_FLY_REFLECT_D: case UST_DAMAGE_FALL: case UST_APPEAL: case TR_JUMP:
        return true;
    default: return false;
    }
}

// The head area of a fighter: the box around its head hurtboxes in the xy plane (the highest hurtbox when the model names none).
static bool head_area(World *w, Entity *v, f32 *x0, f32 *x1, f32 *y0, f32 *y1)
{
    const UltChar *c = ult_char(w, v);
    Mat43 m[SM_MAX_BONES];
    u32 nb = ult_pose_world(w, v, m);
    bool any = false;
    f32 bx0 = 0, bx1 = 0, by0 = 0, by1 = 0;
    f32 top = -1e9F;
    int topi = -1;
    for (u32 pass = 0; pass < 2 && !any; pass++) {
        for (u32 i = 0; i < c->nhurt; i++) {
            const UltHurtDef *d = &c->hurt[i];
            if (d->bone < 0 || (u32)d->bone >= nb) continue;
            if (pass == 0 && d->part != ULT_HPART_HEAD) continue;
            Vec3 a = mat43_apply(&m[d->bone], d->a), b = mat43_apply(&m[d->bone], d->b);
            f32 hx0 = fminf(a.x, b.x) - d->radius, hx1 = fmaxf(a.x, b.x) + d->radius, hy0 = fminf(a.y, b.y) - d->radius, hy1 = fmaxf(a.y, b.y) + d->radius;
            if (pass == 1) {
                if (hy1 > top) top = hy1, topi = (int)i, bx0 = hx0, bx1 = hx1, by0 = hy0, by1 = hy1;
                continue;
            }
            if (!any) bx0 = hx0, bx1 = hx1, by0 = hy0, by1 = hy1;
            else bx0 = fminf(bx0, hx0), bx1 = fmaxf(bx1, hx1), by0 = fminf(by0, hy0), by1 = fmaxf(by1, hy1);
            any = true;
        }
    }
    if (!any && topi < 0) return false;
    *x0 = bx0, *x1 = bx1, *y0 = by0, *y1 = by1;
    return true;
}


// A fighter in the air that the floor catches in the very tick of the stomp. The game moves and collides every fighter before any status main runs, so the stomper's check already
// sees the victim landed (TREAD_DAMAGE on the floor); the sim's move phase has run for everyone, but the ground correction that lands the victim comes after the stomper's status
// main, so the victim's air situation is stale: it has landed when this tick's move took it from above a floor line of the stage to or below it (claim ult.tread-jump.land-tick).
static bool lands_this_tick(World *w, const Entity *v)
{
    if (v->situation != SM_AIR) return false;
    const Stage *st = world_stage(w);
    if (!st) return false;
    const f32 ax = v->posture.pos.x, ay = v->posture.pos_prev.y, by = v->posture.pos.y;
    if (by >= ay) return false;
    for (s32 l = 0; l < st->nlines; l++) {
        if (stage_line_absent(st, l)) continue;
        for (s32 sg = 0; sg < stage_line_nsegs(st, l); sg++) {
            Vec2 p = stage_line_vert(st, l, sg), q = stage_line_vert(st, l, sg + 1);
            if (q.x == p.x || ax < (p.x < q.x ? p.x : q.x) || ax > (p.x < q.x ? q.x : p.x)) continue;
            const f32 fy = p.y + (q.y - p.y) * (ax - p.x) / (q.x - p.x);
            if (ay >= fy && by <= fy) return true;
        }
    }
    return false;
}

// ref: sub_transition_group_check_air_tread_jump (lifted common code: the pad commands, the CONT_TREAD_JUMP terms, NO_TREAD_FRAME and the speed limit are its) with the C++ event's area test (claim ult.tread-jump.trigger): the jumper's TREAD_JUMP_CHECK area
// (fighter_param tread_range_w / _h around (x, y + tread_range_offset_y)) against the head area of another fighter that may be stomped. True: the stomped fighter changed status and the lifted code goes on to TREAD_JUMP.
bool ult_tread_check(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (e->kind != SM_KIND_FIGHTER || e->situation != SM_AIR) return false;
    // The jumper's area (claim ult.tread-jump.trigger): tread_range_h tall around y + tread_range_offset_y (the vertical edge: Mario at 16.02 above Fox's floor stomps, at 16.87 not, with Fox's head top
    // 14.82 and h 6); tread_range_w + tread_range_add_w wide, its centre 1.0 ahead of the jumper (Mario facing left stomps at 8.26 to the right of Fox and not at 5.82 to the left)
    f32 hw = (ult_fp(w, e, "tread_range_w") + ult_fp(w, e, "tread_range_add_w")) * 0.5F, hh = ult_fp(w, e, "tread_range_h") * 0.5F, oy = ult_fp(w, e, "tread_range_offset_y");
    f32 cx = e->posture.pos.x + (f32)e->posture.facing * 1.0F;
    f32 sx0 = cx - hw, sx1 = cx + hw, sy0 = e->posture.pos.y + oy - hh, sy1 = e->posture.pos.y + oy + hh;
    for (s32 k = 0; k < (s32)w->nentities; k++) {
        Entity *v = &w->entities[k];
        if (v == e || v->kind != SM_KIND_FIGHTER || v->fighter.role != SM_BODY_LEADER) continue;
        if (v->game != SM_GAME_ULTIMATE) continue;   // (the pose, the status and the work area read next are Ultimate's: a cross-game match's other fighters are not stomped; xgamesim --inputs ride on Smashville read a Smash 4 fighter's block past its end)
        UltExt *xv = ult_ext(v);
        if (xv->status < 0 || !stompable_status(xv->status) || xv->captured_by >= 0) continue;
        if (v->hit.body.state == SM_HURT_INVINCIBLE || v->hit.body.state == SM_HURT_INTANGIBLE || v->hit.body.timed == SM_HURT_INVINCIBLE || v->hit.body.timed == SM_HURT_INTANGIBLE) continue;
        f32 ax0, ax1, ay0, ay1;
        if (!head_area(w, v, &ax0, &ax1, &ay0, &ay1)) continue;
        ay1 -= 1.0F;   // (the passive area stands a unit lower than the hurtbox's top: Mario's box bottom at 14.03 under Fox's head top 14.83 does not stomp, at 12.82 under 14.71 does; claim ult.tread-jump.trigger)
        if (sx1 < ax0 || sx0 > ax1 || sy1 < ay0 || sy0 > ay1) continue;
        // the pair: the jumper keeps the victim's slot in the work int the lifted init reads, the victim goes to the damage status of its situation
        (void)ult_wk_set_int(x, IW_TREAD_TARGET_ID, k);
        (void)ult_wk_set_int(x, IW_TREAD_TARGET_CATEGORY, 0);
        ult_change_status(w, v, v->situation == SM_GROUND || lands_this_tick(w, v) ? TR_DAMAGE : TR_DAMAGE_AIR);
        return true;
    }
    return false;
}

static Entity *target_of(World *w, Entity *e)
{
    s32 k = wi(ult_ext(e), IW_TREAD_TARGET_ID);
    if (k < 0 || k >= (s32)w->nentities || &w->entities[k] == e) return NULL;
    return &w->entities[k];
}

// LinkModule::is_link(LINK_NO_CONSTRAINT): the jumper in TREAD_JUMP, its stomped fighter still in the damage status.
bool ult_tread_linked(World *w, Entity *e)
{
    if (ult_ext(e)->status != TR_JUMP) return false;
    Entity *v = target_of(w, e);
    return v && (ult_ext(v)->status == TR_DAMAGE || ult_ext(v)->status == TR_DAMAGE_AIR || ult_ext(v)->status == TR_DAMAGE_RV);
}

// The jumper rides the stomped fighter's `throw` joint for the status (LinkModule::set_model_constraint_pos_ort(LINK_NO_CONSTRAINT, top, node, ...)): the joint's world
// place equals the game's jumper to 0.000 over the eight frames of sp_shulk_artw116 653 .. 660 (claim ult.tread-jump.constraint).
void ult_tread_place(World *w, Entity *e)
{
    Entity *v = target_of(w, e);
    if (!v) return;
    Vec3 j;
    if (!ult_joint_world(w, v, ult_hash40("throw"), &j)) return;
    e->posture.pos.x = j.x;
    e->posture.pos.y = j.y;
}

// The pairing's work ints: the jumper's own init (sub_tread_jump_unique_process_init_inner, replaced): the stomped fighter answers the "tread" event with its node,
// so the jumper takes the constraint branch (the tread motion, the link up) and the stomp count goes back to 0 unless the victim chain continues.
int ult_n_tread_init_inner(UltVm *vm)
{
    NEED_ENT(vm);
    World *w = W(vm);
    Entity *e = E(vm);
    UltExt *x = ult_ext(e);
    Entity *v = target_of(w, e);
    if (!v) return 0;
    ult_change_motion(w, e, 0x9e9259b47ull, 0.0F, 1.0F);
    (void)ult_wk_set_int(x, IW_TREAD_JUMP_COUNT, 0);
    (void)ult_wk_set_float(x, SW_TREAD_FLOAT_JUMP_SPEED_MUL, 1.0F);
    ult_tread_place(w, e);
    return 0;
}

void ult_tread_tick(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (x->status == TR_JUMP) ult_tread_place(w, e);
    else if (x->prev_status == TR_JUMP && x->status_frame == 0) e->posture.pos.z = 0.0F;   // the constraint's end puts the jumper back on the stage's plane (sp_shulk_artw116 661)
    s32 n = wi(x, IW_NO_TREAD_FRAME);
    if (n > 0 && !x->stopped) (void)ult_wk_set_int(x, IW_NO_TREAD_FRAME, n - 1);
}
