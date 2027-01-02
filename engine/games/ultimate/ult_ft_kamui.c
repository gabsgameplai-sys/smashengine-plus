// ult_ft_kamui.c — Corrin's Dragon Lunge sticks into the floor (research/ultimate/status_interpreter.md section 60d).
#include <string.h>

#include "ult_game.h"
#include "ult_article_tier1.h"
#include "ult_hash.h"
#include "ult_lua.h"
#include "ult_lua_int.h"
#include "ult_status.h"
#include "ult_work.h"

// The air Dragon Lunge (SPECIAL_S_ATTACK 485) turns into SPECIAL_S_WALL (487) when the lance's tip reaches the floor: the lance's tip hitbox (the weapon script's second ATTACK) stands
// at a fixed offset from the fighter through the lunge, and while the spearhand's PIERCE_GROUND flag is on (its script sets it at the box's frame 9 and clears it 5 frames later:
// the status frames 9 .. 13) the game's C++ asks whether that tip meets the ground (the lifted lua has no such call: the entry sits in the weapon's collision callback).
// Fitted on six recordings (sp_kamui_w44d_*, sp_kamui_lungeair; claim ult.kamui.lance-floor): the tip centre is (27.8576 ahead, 12.3214 below) the fighter's place, and the status
// changes in the first record of the flag window whose tip height over the floor under it is at most T, with 0.132 <= T < 0.451 (the records bracket it: a tip 0.132 above the
// floor sticks, 0.451 does not). The offsets are the recorded ones (the lance's own stab boxes are made since PT1231b and pin the fighter they hit: below).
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

// The pin (FIGHTER_STATUS_KIND_KAMUI_PIERCE 342; PT1231b ULT-CORRIN, claim ult.kamui.pierce). The air lunge's stab (the lance's game_specialairsattack frame 9 boxes) that
// hits a fighter while the lance goes into the floor pins it: the game (Eden, sp_kamui_pierce_22 .. 26) puts the victim in DAMAGE_AIR with its damage_hi_2 creeping at
// pierce_motion_rate (the DAMAGE uniq's FIGHTER_INSTANCE_WORK_ID_FLAG_TO_PIERCE), and when the hit's stop ends in KAMUI_PIERCE (lua2cpp_common status_KamuiPierce:
// no speed, the clatter 160 + damage x 2) for as long as it is linked to Corrin through FIGHTER_LINK_NO_KAMUI_PIERCE (7): the hang (SPECIAL_S_WALL 487) and its kicks
// (489 / 490). His WALL_END (488) or WALL_JUMP (491) unlinks it the next record: DAMAGE_FALL (status main's !Link.is(7)). The link and the change at the stop's end are
// native (not lifted); the rule here is read off the recordings.
#define KAMUI_FLAG_TO_PIERCE 0x20000087u
#define KAMUI_ST_LUNGE 485
#define KAMUI_ST_WALL 487
#define KAMUI_ST_WALL_END 488
#define KAMUI_ST_KICK_F 489
#define KAMUI_ST_KICK_B 490
#define KAMUI_ST_WALL_JUMP 491
#define KAMUI_ST_PIERCE 342

static bool is_kamui(const World *w, const Entity *f)
{
    return f->kind == SM_KIND_FIGHTER && f->game == SM_GAME_ULTIMATE && ult_char((World *)w, f) && ult_char((World *)w, f)->own_agent == ult_hash40("kamui");
}

// The stab's victim: TO_PIERCE on before its damage status starts (ult_damage.c set_damage_status)
void ult_kamui_pierce_hit(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    const s32 ai = x->dlog.attacker;
    if (x->dlog.source != SM_HSRC_HIT || ai < 0 || ai >= w->nentities) return;
    Entity *a = &w->entities[ai];
    if (a->kind != SM_KIND_ARTICLE || a->art.kind != ULT_WK_KAMUI_SPEARHAND) return;
    Entity *k = world_entity(w, a->art.spawner);
    if (!k || k == e || !is_kamui(w, k)) return;
    const UltExt *xk = ult_cext(k);
    if (xk->status != KAMUI_ST_LUNGE && xk->status != KAMUI_ST_WALL) return;
    if (xk->status == KAMUI_ST_LUNGE && xk->next_status != KAMUI_ST_WALL) return;   // (the lance must go into the floor or a wall in this record: the stab's hit alone does not pin)
    (void)ult_wk_set_flag(x, KAMUI_FLAG_TO_PIERCE, true);
}

// The Corrin a pinned fighter hangs on, or NULL: TO_PIERCE on and a Corrin on the lance (the hang or its kicks; the record he leaves them in still counts)
static Entity *pierce_partner(World *w, const Entity *e)
{
    bool on = false;
    if (!ult_wk_get_flag(ult_cext(e), KAMUI_FLAG_TO_PIERCE, &on) || !on) return NULL;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *k = &w->entities[i];
        if (k == e || !is_kamui(w, k)) continue;
        const UltExt *xk = ult_cext(k);
        const s32 s = xk->status;
        if (s == KAMUI_ST_WALL || s == KAMUI_ST_KICK_F || s == KAMUI_ST_KICK_B || s == KAMUI_ST_LUNGE) return k;
        if ((s == KAMUI_ST_WALL_END || s == KAMUI_ST_WALL_JUMP) && xk->status_frame == 0 && (xk->prev_status == KAMUI_ST_WALL || xk->prev_status == KAMUI_ST_KICK_F || xk->prev_status == KAMUI_ST_KICK_B))
            return k;
    }
    return NULL;
}

bool ult_kamui_pierce_linked(World *w, const Entity *e) { return pierce_partner(w, e) != NULL; }

// The hit's stop ran out (ult_damage.c ult_damage_stop_end): a pinned victim goes into KAMUI_PIERCE, 1.0 toward Corrin (the recordings with Corrin 22 .. 24 from Fox;
// 1.016 at 25 and 1.456 at 26: the rule is not read, divergence ult.kamui.pierce-place). True when it did.
bool ult_kamui_pierce_stop_end(World *w, Entity *e)
{
    Entity *k = pierce_partner(w, e);
    if (!k || ult_cext(k)->status == KAMUI_ST_LUNGE) return false;
    if (!ult_lua_common_has(w, e, KAMUI_ST_PIERCE)) return false;
    UltExt *x = ult_ext(e);
    // (held where the stab met it: no launch. The game's record of the stop's last tick still shows the launch speed, which its next record does not move by; cleared here a record early)
    for (u32 i = 0; i < ULT_KE_COUNT; i++) x->en[i].speed[0] = x->en[i].speed[1] = 0.0F, x->en[i].accel[0] = x->en[i].accel[1] = 0.0F;
    x->next_status = KAMUI_ST_PIERCE;   // (the record after the stop's last shows it: sp_kamui_pierce_24 392 DAMAGE_AIR, 393 KAMUI_PIERCE)
    return true;
}

// KAMUI_PIERCE's first record (the change pending from the stop's end): the pinned fighter is held (no launch) 1.0 nearer Corrin; its second: on the floor (called each tick; ult_catch_special.c)
void ult_kamui_pierce_tick(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (x->status == KAMUI_ST_PIERCE && x->status_frame == 1 && e->situation == SM_AIR) {   // (status_KamuiPierce's init: GroundModule::correct and attach; the record after it shows the fighter on the floor)
        f32 d = 0.0F;
        if (env_floor_below(w, (Vec2){ e->posture.pos.x, e->posture.pos.y }, &d) >= 0 && d > -1.0F && d <= 0.0F) e->posture.pos.y += d, ult_set_situation(w, e, SM_GROUND), x->jump_count = 0;
        return;
    }
    if (x->next_status != KAMUI_ST_PIERCE || x->stopped) return;   // (the record the change shows in: its status is still the damage one here)
    const Entity *k = pierce_partner(w, e);
    if (k) e->posture.pos.x += k->posture.pos.x > e->posture.pos.x ? 1.0F : -1.0F;
}
