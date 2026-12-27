// ult_ft_sonic.c — Sonic's Homing Attack with a target (research/ultimate/status_interpreter.md section 50h, claims ult.sonic.homing-*).
//
// The main executable's code (not the lua) looks for a fighter in reach when the START status begins (STATUS_SPECIAL_N_HOMING_FLAG_TARGET_EXITST: the lua makes the target
// article and goes to HOMING instead of the "fail" dash), and the HOMING status's kinetic type (0x68) steers the dash: speed special_n_homing_speed_max, the heading turns toward the
// target by (heading difference) x speed / (distance + 2) each tick. All of it is read off the traces sp_sonic_homing_{hit,short,mid,past,jump} (the code is native and was not lifted).
#include <math.h>
#include <string.h>

#include "ult_lua_int.h"
#include "ult_status.h"
#include "ult_work.h"

// wf[] slots of the instance float bank (no other code names them): the heading and the target's place
enum { WF_HEADING = 104, WF_TX = 105, WF_TY = 106, WF_EXPECT = 107, WF_FROM_GROUND = 108 };

static u32 cval(const char *name)
{
    bool ok;
    u32 id = ult_lua_cval(name, &ok);
    return ok ? id : 0;
}

// The opponent the dash aims at: the nearest fighter whose waist point (the article rides it: about 7 above its feet, 0.2 behind; the waist joint itself fits worse than this constant, the article's offset
// from the joint varies with the pose) is within reach.
// reach: Fox at 33 .. 69 away is found, 79 (a standstill 72 from him) and 99 are not: 74 is the middle of the gap (a fit, claim ult.sonic.homing-range)
static bool find_target(World *w, Entity *e, f32 *tx, f32 *ty, f32 *dist)
{
    bool found = false;
    f32 best = 74.0F;
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *o = &w->entities[i];
        if (o == e || o->kind != SM_KIND_FIGHTER) continue;
        if (o->game == SM_GAME_ULTIMATE && ult_cext(o)->status >= UST_DEAD && ult_cext(o)->status <= UST_REBIRTH) continue;
        f32 ox = o->posture.pos.x - 0.2F * (f32)o->posture.facing, oy = o->posture.pos.y + 7.0F;
        f32 d = sm_sqrtf((ox - e->posture.pos.x) * (ox - e->posture.pos.x) + (oy - e->posture.pos.y) * (oy - e->posture.pos.y));
        if (d < best) { best = d; *tx = ox; *ty = oy; found = true; }
    }
    if (found) *dist = best;
    return found;
}

// The opponent's waist point the Homing Attack aims at (the target marker article rides it: ult_article_props.inc, claim ult.props.homing-target)
bool ult_sonic_target(World *w, Entity *e, f32 *tx, f32 *ty)
{
    f32 d;
    return find_target(w, e, tx, ty, &d);
}

// START (481): the flag the lua reads on its frame 1 (STATUS_SPECIAL_N_HOMING_FLAG_TARGET_EXITST); HOMING (482): the work int the lua counts down to the pass-over.
void ult_sonic_homing_enter(World *w, Entity *e, s32 status)
{
    UltExt *x = ult_ext(e);
    f32 tx, ty, dist;
    if (status == 476) {   // SPECIAL_N (the rise): did the move begin out of a dash or a run?
        (void)ult_wk_set_float(x, WF_FROM_GROUND, (x->prev_status == UST_DASH || x->prev_status == UST_RUN) ? 1.0F : 0.0F);
    } else if (status == 481) {
        u32 id = cval("FIGHTER_SONIC_STATUS_SPECIAL_N_HOMING_FLAG_TARGET_EXITST");
        if (id && find_target(w, e, &tx, &ty, &dist)) (void)ult_wk_set_flag(x, id, true);
    } else if (status == 482) {
        u32 id = cval("FIGHTER_SONIC_STATUS_SPECIAL_N_HOMING_WORK_INT_HOMING_EXPECT_HIT_FRAME");
        if (id && find_target(w, e, &tx, &ty, &dist)) (void)ult_wk_set_int(x, id, (s32)(dist / ult_vl(w, e, "param_special_n", "special_n_homing_speed_max") + 0.5F));   // (the tick the dash is over the target: distance / speed rounded, 4 / 6 / 5 / 4 / 7 in the recordings)
    }
}

// The dash's kinetic set-up (type 0x68): the target's place and the first heading, turned off the line of sight toward the horizontal (fitted offsets below)
void ult_sonic_homing_setup(World *w, Entity *e, f32 sp_out[2])
{
    UltExt *x = ult_ext(e);
    f32 tx, ty, dist;
    sp_out[0] = sp_out[1] = 0.0F;
    if (!find_target(w, e, &tx, &ty, &dist)) return;
    f32 dx = tx - e->posture.pos.x, dy = ty - e->posture.pos.y;
    f32 tau = atan2f(dy, dx);
    f32 from_ground = 1.0F, adx = dx < 0.0F ? -dx : dx;
    (void)ult_wk_get_float(x, WF_FROM_GROUND, &from_ground);
    // the first heading's offset from the line of sight: a move begun out of a dash or run 17.5 - 0.0706 x |dx| (16.3, 15.1, 15.4, 17.4 degrees at |dx| 11, 37, 27, 7); begun from a walk or in the air about 11 up to |dx| 30,
    // then 0.135 a unit (11.1, 11.8, 15.0 at 19, 37.5, 60): fits of seven recordings, the cause (the carried momentum?) is not known (claim ult.sonic.homing-law)
    f32 d0 = from_ground > 0.5F ? 17.5F - 0.0706F * adx : 11.0F + (adx > 30.0F ? (adx - 30.0F) * 0.135F : 0.0F);
    d0 = d0 < 5.0F ? 5.0F : d0 > 20.0F ? 20.0F : d0;
    // the heading is turned off the line of sight toward the horizontal (the recordings aim down and to the left: tau - d0; mirrored for the right, flipped for a target above)
    f32 h = tau + (dx < 0.0F ? -1.0F : 1.0F) * (dy < 0.0F ? 1.0F : -1.0F) * d0 * 0.017453292F;
    (void)ult_wk_set_float(x, WF_TX, tx);
    (void)ult_wk_set_float(x, WF_TY, ty);
    (void)ult_wk_set_float(x, WF_HEADING, h);
    f32 sp = ult_vl(w, e, "param_special_n", "special_n_homing_speed_max");
    (void)ult_wk_set_float(x, WF_EXPECT, floorf(dist / sp + 0.5F));
    sp_out[0] = sp * cosf(h);
    sp_out[1] = sp * sinf(h);
}

// Each tick from the second: the heading turns toward the target by diff x speed / (distance + 2); the stop energy carries the new heading at the same speed. From the tick the expected hit
// frame is out (status frame >= distance / speed rounded: the hit tick in four of the five recordings, a tick after it in the jump's) the dash is "over": the speed is special_n_homing_over_speed less over_brake a tick (4 - 0.15 =
// 3.85 at the first) and the heading turns by at most special_n_homing_over_rot_limit (2.5) degrees a tick.
void ult_sonic_homing_tick(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    f32 tx, ty, h, ex;
    if (!ult_wk_get_float(x, WF_TX, &tx) || !ult_wk_get_float(x, WF_TY, &ty) || !ult_wk_get_float(x, WF_HEADING, &h) || !ult_wk_get_float(x, WF_EXPECT, &ex)) return;
    f32 sp = ult_vl(w, e, "param_special_n", "special_n_homing_speed_max");
    f32 dx = tx - e->posture.pos.x, dy = ty - e->posture.pos.y;
    f32 dist = sm_sqrtf(dx * dx + dy * dy);
    f32 diff = atan2f(dy, dx) - h;
    while (diff > 3.14159265F) diff -= 6.2831853F;
    while (diff < -3.14159265F) diff += 6.2831853F;
    f32 k = sp / (dist + 2.0F);
    f32 rot = diff * (k > 1.0F ? 1.0F : k);
    f32 over = (f32)x->status_frame - ex;
    if (over >= 0.0F) {
        f32 lim = ult_vl(w, e, "param_special_n", "special_n_homing_over_rot_limit") * 0.017453292F;
        rot = rot > lim ? lim : rot < -lim ? -lim : rot;
        sp = ult_vl(w, e, "param_special_n", "special_n_homing_over_speed") - ult_vl(w, e, "param_special_n", "special_n_homing_over_brake") * (over + 1.0F);
        if (sp < 0.0F) sp = 0.0F;
    }
    h += rot;
    (void)ult_wk_set_float(x, WF_HEADING, h);
    x->en[ULT_KE_STOP].speed[0] = sp * cosf(h);
    x->en[ULT_KE_STOP].speed[1] = sp * sinf(h);
}
