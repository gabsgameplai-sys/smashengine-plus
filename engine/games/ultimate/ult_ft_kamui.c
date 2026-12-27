// ult_ft_kamui.c — Corrin's Dragon Lunge sticks into the floor (research/ultimate/status_interpreter.md section 60d).
#include <string.h>

#include "ult_hash.h"
#include "ult_lua_int.h"
#include "ult_status.h"
#include "ult_work.h"

// The air Dragon Lunge (SPECIAL_S_ATTACK 485) turns into SPECIAL_S_WALL (487) when the lance's tip reaches the floor: the lance's tip hitbox (the weapon script's second ATTACK) stands
// at a fixed offset from the fighter through the lunge, and while the spearhand's PIERCE_GROUND flag is on (its script sets it at the box's frame 9 and clears it 5 frames later:
// the status frames 9 .. 13) the game's C++ asks whether that tip meets the ground (the lifted lua has no such call: the entry sits in the weapon's collision callback).
// Fitted on six recordings (sp_kamui_w44d_*, sp_kamui_lungeair; claim ult.kamui.lance-floor): the tip centre is (27.8576 ahead, 12.3214 below) the fighter's place, and the status
// changes in the first record of the flag window whose tip height over the floor under it is at most T, with 0.132 <= T < 0.451 (the records bracket it: a tip 0.132 above the
// floor sticks, 0.451 does not). The lance's hitbox is not made by the sim, so the offsets are the recorded ones.
// A wall (wave 46d, claim ult.kamui.lance-wall; sp_kamui_w46d_wall_b414 .. b428): the same window and the same tip, and the status changes in the first record whose tip centre is within W of the
// stage's wall in the lunge's direction or already past it, the tip taken at the record the new status first shows in (0.60 <= W < 0.80: a tip 0.60 from the wall sticks, 0.80 does not; tips 0.4 to 2.3
// past it at the window's first frame stick at that frame; the lifted lua runs the hang and the wall attack / jump / end statuses that follow).
// ref: lua2cpp_kamui SPECIAL_S_ATTACK (no collision test); the weapon's game script (WEAPON_KAMUI_SPEARHAND_INSTANCE_WORK_ID_FLAG_PIERCE_GROUND at frames 9 .. 13 of special_air_s_attack)
#define LANCE_TIP_AHEAD 27.8576F
#define LANCE_TIP_BELOW 12.3214F
#define LANCE_FLOOR_REACH 0.29F
#define LANCE_FLAG_FIRST 9
#define LANCE_FLAG_LAST 13
#define LANCE_WALL_REACH 0.7F
#define LANCE_WALL_BACK 20.0F
#define LANCE_HANG_REACH 0.5F   // (the hang's first main: the tip must still touch the wall, or the floor within the floor's own bracket)
#define LANCE_FLOOR_HANG 0.451F

static Vec2 lance_tip(const Entity *e)
{
    return (Vec2){ e->posture.pos.x + (f32)e->posture.facing * LANCE_TIP_AHEAD, e->posture.pos.y - LANCE_TIP_BELOW };
}

// The hang's first main (SPECIAL_S_WALL 487 entered from the lunge): a tip that entered at 0.60 from the wall (sp_kamui_w46d_wall_b419: 487 for one record, then WALL_END 488) is not touching it:
// the tip has to be within H of a wall (0.43 stays, 0.60 ends: 0.5 taken) or over the floor by less than the floor's bracket. Tips inside the wall (0.4 to 2.3 past it) and the floor entries all stay.
static void lance_hang_check(World *w, Entity *e, UltExt *x)
{
    Vec2 tip = lance_tip(e), at, a, b;
    f32 dir = (f32)e->posture.facing, d = 0.0F;
    s32 line;
    a = (Vec2){ tip.x - dir * LANCE_WALL_BACK, tip.y };
    b = (Vec2){ tip.x + dir * LANCE_HANG_REACH, tip.y };
    if (env_line_sweep(w, dir < 0.0F ? SM_LINE_RWALL : SM_LINE_LWALL, a, b, &at, &line)) return;
    if (env_floor_below(w, (Vec2){ tip.x, e->posture.pos.y }, &d) >= 0 && tip.y - (e->posture.pos.y + d) <= LANCE_FLOOR_HANG) return;
    x->next_status = 488;
}

void ult_kamui_lance_floor(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (x->status == 487 && x->prev_status == 485 && x->status_frame == 1 && !x->stopped && x->next_status < 0 && ult_char(w, e)->own_agent == ult_hash40("kamui")) { lance_hang_check(w, e, x); return; }
    if (x->status != 485 || e->situation != SM_AIR || x->stopped || x->next_status >= 0) return;
    if (ult_char(w, e)->own_agent != ult_hash40("kamui")) return;
    if (x->status_frame < LANCE_FLAG_FIRST || x->status_frame > LANCE_FLAG_LAST) return;
    Vec2 tip = lance_tip(e);
    {   // a wall ahead: the stage's wall of the lunge's side (a right wall for a lunge to the left), looked for from a little behind the tip to W past it
        f32 dir = (f32)e->posture.facing;
        Vec2 a = { tip.x - dir * LANCE_WALL_BACK, tip.y }, b = { tip.x + dir * LANCE_WALL_REACH, tip.y }, at;
        s32 line;
        if (env_line_sweep(w, dir < 0.0F ? SM_LINE_RWALL : SM_LINE_LWALL, a, b, &at, &line)) { x->next_status = 487; return; }
    }
    f32 d = 0.0F;
    // the floor under the tip, looked for from the fighter's height (the tip itself may already be below the surface)
    if (env_floor_below(w, (Vec2){ tip.x, e->posture.pos.y }, &d) < 0) return;
    f32 floor_y = e->posture.pos.y + d;   // (d: the floor line less the point, negative)
    if (tip.y - floor_y <= LANCE_FLOOR_REACH) x->next_status = 487;
}
