// ult_ft_jack.c — Joker's Rebellion Gauge and the summon of Arsene (research/ultimate/status_interpreter.md section 48b).
//
// The gauge is the fighter's instance float FIGHTER_JACK_INSTANCE_WORK_ID_FLOAT_REBEL_GAUGE (0x4D). FighterSpecializer_Jack::add_rebel_gauge(boma, entry, f32) adds to it (clamped to 0 .. 100);
// at 100 with no Arsene out it raises FIGHTER_JACK_INSTANCE_WORK_ID_FLAG_DOYLE_SUMMON (0x200000E3) and, in a status that may dispatch (the wait group, 0 / 14 / 15), asks for the summon status
// (481) at once; in any other it waits (the statuses' pre call check_doyle_summon_dispatch(1, 1), which answers 481 while the flag stands and Arsene is absent). The summon makes the article
// (generate_article 0: the model is ult_ft_jack_art.inc) and the flag EXIST (0x200000E2); when he has gone the flag END (0x200000E4) sends the fighter to DISPATCH (482).
// ref: lifted FighterSpecializer_Jack::add_rebel_gauge / check_doyle_summon_dispatch (tools/ultimate_lift.py native; claim ult.jack.rebel-gauge)
//
// The game adds rebel_gauge_add (param_private, 0.00925) every frame no Arsene is out (the recordings sp_jack_arsene_*: main+0xb31654 calls once a tick). The damage he takes fills it too
// (ult_jack_damage_taken: the percent taken x rebel_gauge_damage_add 1.3, x guard_rebel_gauge in Rebel's Guard; claim ult.jack.rebel-damage-fill) and a KO restarts it at rebel_gauge_add_dead
// (ult_jack_ko, claim ult.jack.rebel-rebirth). The older recordings force the first positive add to 100 (probe hook @rebelfill, the first tick it fires is 217), which their scenarios replay
// with ULT_REBEL_FILL=<tick> (test only; claim ult.jack.rebel-fill).
#include <stdlib.h>
#include <string.h>

#include "ult_a64.h"
#include "ult_article.h"
#include "ult_hash.h"
#include "ult_lua_int.h"
#include "ult_status.h"
#include "ult_work.h"
#include "sm_devenv.h"

enum {
    JF_DOYLE = 0x200000E1, JF_DOYLE_EXIST = 0x200000E2, JF_DOYLE_SUMMON = 0x200000E3, JF_DOYLE_END = 0x200000E4, JF_DOYLE_SUSPEND = 0x200000E7, JF_ADD_GAUGE = 0x200000E9,
    JF_MASK_EFFECT = 0x200000EC, JF_KNOCKOUT = 0x2000002C, JI_CUSTOMIZE_N = 0x1000004D, JI_WAIT_FRAME = 0x100000BE, JFL_GAUGE = 0x4D,
    JST_SUMMON = 0x1E1, JST_DISPATCH = 0x1E2
};

static bool jfl(UltExt *x, u32 id)
{
    bool b = false;
    (void)ult_wk_get_flag(x, id, &b);
    return b;
}
static void jfs(UltExt *x, u32 id, bool v) { (void)ult_wk_set_flag(x, id, v); }

static bool is_jack(World *w, Entity *e) { return !strcmp(ult_char(w, e)->base.name, "jack"); }

// The statuses the summon may interrupt at once (the mask 49153 = bits 0, 14, 15 of the lifted code)
static bool dispatch_status(s32 st) { return st == 0 || st == 14 || st == 15; }

// ref: FighterSpecializer_Jack::check_doyle_summon_dispatch(boma, bool, bool) -> the status to dispatch to, -1 for none
static s32 summon_dispatch(World *w, Entity *e, bool leave)
{
    UltExt *x = ult_ext(e);
    if (!jfl(x, JF_DOYLE_EXIST)) {
        if (!jfl(x, JF_DOYLE_SUMMON)) return -1;
        (void)ult_article_generate(w, e, ULT_JACK_ARTICLE_DOYLE);
        jfs(x, JF_DOYLE_EXIST, true);
        jfs(x, JF_DOYLE_END, false);
        jfs(x, JF_DOYLE_SUMMON, false);
        (void)ult_wk_set_int(x, JI_CUSTOMIZE_N, 1);   // (sub_b2f820(boma, 1): the specials' rows all become 1: the Arsene versions)
        x->cust_no = 0x55;
        return JST_SUMMON;
    }
    if (!jfl(x, JF_DOYLE_END)) return -1;
    if (leave) ult_article_change_status(w, e, ULT_JACK_ARTICLE_DOYLE, ULT_WS_DOYLE_LEAVE);
    jfs(x, JF_DOYLE_END, false);
    jfs(x, JF_MASK_EFFECT, false);
    (void)ult_wk_set_int(x, JI_CUSTOMIZE_N, 0);   // (sub_b2f820(boma, 0))
    x->cust_no = 0;
    return JST_DISPATCH;
}

int ult_n_jack_summon_dispatch(UltVm *vm)
{
    NEED_ENT(vm);
    vm->x[0] = (u64)(s64)summon_dispatch(W(vm), E(vm), vm->x[1] != 0);
    return 0;
}

// ref: FighterSpecializer_Jack::add_rebel_gauge(boma, entry, f32)
static void rebel_add_at(World *w, Entity *e, f32 v, bool now)
{
    UltExt *x = ult_ext(e);
    if (!jfl(x, JF_ADD_GAUGE)) return;
    s32 st = x->status;
    if ((st >= 0xB5 && st < 0xB7) || st == 470) return;
    s32 cn = 0;
    if (!jfl(x, JF_DOYLE_EXIST)) {
        (void)ult_wk_get_int(x, JI_CUSTOMIZE_N, &cn);
        if (cn) return;
    }
    if (jfl(x, JF_DOYLE_EXIST)) return;   // (the lifted code reaches nothing else with Arsene out but the gauge's own drain, which follows his life)
    if (jfl(x, JF_DOYLE_SUSPEND) || jfl(x, JF_DOYLE_SUMMON) || jfl(x, JF_KNOCKOUT)) return;
    f32 g = 0.0F;
    (void)ult_wk_get_float(x, JFL_GAUGE, &g);
    if (g + v >= 100.0F) {
        (void)ult_wk_set_float(x, JFL_GAUGE, 100.0F);
        jfs(x, JF_DOYLE_SUMMON, true);
        if (dispatch_status(x->status)) {
            s32 s = summon_dispatch(w, e, false);
            // (from the damage handler the change is made in the hit's own record: sp_jack_rebel_fill shows SUMMON in the record of the shot that fills the gauge, 1691)
            if (s >= 0 && now) ult_change_status(w, e, s);
            else if (s >= 0) ult_request_status(e, s);
        } else {
            (void)ult_wk_set_int(x, JI_WAIT_FRAME, (s32)ult_param_hash(w, e, ult_hash40("param_private"), ult_hash40("doyle_summon_wait_frame")));
        }
    } else {
        (void)ult_wk_set_float(x, JFL_GAUGE, g + v > 0.0F ? g + v : 0.0F);
    }
}

static void rebel_add(World *w, Entity *e, f32 v) { rebel_add_at(w, e, v, false); }

int ult_n_jack_add_rebel(UltVm *vm)
{
    NEED_ENT(vm);
    rebel_add(W(vm), E(vm), vm->v[0].f[0]);
    return 0;
}

// each tick of a Joker: the passive gain (the game's per-frame step), the pending summon, the end of Arsene
void ult_jack_frame(World *w, Entity *e)
{
    if (!is_jack(w, e)) return;
    UltExt *x = ult_ext(e);
    if (x->status < 0 || !x->in_play) return;
    jfs(x, JF_DOYLE, jfl(x, JF_DOYLE_EXIST));   // (FLAG_DOYLE, the one Joker's game scripts ask for the stronger boxes, is EXIST copied every frame; the statuses copy it too)
    if (!jfl(x, JF_DOYLE_EXIST) && !jfl(x, JF_DOYLE_SUMMON)) {
        f32 v = ult_param_hash(w, e, ult_hash40("param_private"), ult_hash40("rebel_gauge_add"));
        const char *fill = sm_dev_env(SM_DEV_ULT_REBEL_FILL);   // test only: replays the probe's @rebelfill (the first positive add of the recording became 100)
        if (fill && w->tick == (u32)atoi(fill)) v = 100.0F;
        if (v == 100.0F) rebel_add(w, e, v);   // (the passive add itself: ult_jack_after_main)
    }
    // the dismissal ends with its motion (the lifted DISPATCH loop asks Motion.is_end() only while Cancel.is_enable() is false; the motion list's cancel frame 50 turns it on in the sim, where the
    // game's DISPATCH is over at the motion's end: sp_jack_arsene_end 2031; claim ult.jack.dispatch-end)
    // the summon motion plays out, then the wait with the xlu frames the dispatch statuses give (param_private summon_dispatch_xlu_frame 3: the record shows intangible 2, 1, 0 from the wait's first tick)
    if (x->status == JST_SUMMON && x->next_status < 0) {
        const UltMotionDef *m = ult_motion_def(w, e, x->motion);
        if (m && x->frame + x->rate >= m->end) {
            // (a summon out of FALL / FALL_AERIAL -- the mask's 14 and 15: a revival platform's end, a jump -- ends in the air: FALL, not WAIT, whose ground pre snapped him 50 units down to
            // the floor in one tick; the air case is not recorded, claim ult.jack.summon-air)
            ult_request_status(e, e->situation == SM_AIR ? UST_FALL : 0);
            e->hit.body.intangible = (s32)ult_param_hash(w, e, ult_hash40("param_private"), ult_hash40("summon_dispatch_xlu_frame"));
            e->hit.body.timed = (u8)(SM_HURT_NORMAL + 2);
        }
    }
    if (x->status == JST_DISPATCH && x->next_status < 0) {
        const UltMotionDef *m = ult_motion_def(w, e, x->motion);
        if (m && x->frame + x->rate >= m->end) ult_request_status(e, 0);
    }
    // Wings of Rebellion in the air: gravity stands still for the start's first param_special_hi stop_y_frame (3, the Arsene row) updates, then falls at the row's accel_y (0.07)
    // (sp_jack_arsene_up 831 .. 840: 0, 0, 0, 0, -0.07, -0.14; the base row's air hop and fall are not it; claim ult.jack.doyle-hi2)
    if (x->status == 0x1DE && e->situation == SM_AIR && jfl(x, JF_DOYLE_EXIST)) {
        const UltMotionDef *m = ult_motion_def(w, e, x->motion);
        if (m && m->kind == ult_hash40("special_air_hi2")) {
            UltEnergy *g = &x->en[ULT_KE_GRAVITY];
            if (x->status_frame < (s32)ult_param_hash(w, e, ult_hash40("param_special_hi"), ult_hash40("stop_y_frame"))) g->speed[1] = g->accel[1] = 0.0F;
            else g->accel[1] = -ult_param_hash(w, e, ult_hash40("param_special_hi"), ult_hash40("accel_y"));
        }
    }
    // a summon that had to wait for a status that may dispatch
    if (jfl(x, JF_DOYLE_SUMMON) && !jfl(x, JF_DOYLE_EXIST) && dispatch_status(x->status) && x->next_status < 0) {
        s32 s = summon_dispatch(w, e, false);
        if (s >= 0) ult_request_status(e, s);
    }
    // Arsene has run out: the dispatch back
    if (jfl(x, JF_DOYLE_EXIST) && jfl(x, JF_DOYLE_END) && dispatch_status(x->status) && x->next_status < 0) {
        s32 s = summon_dispatch(w, e, true);
        if (s >= 0) {
            jfs(x, JF_DOYLE_EXIST, false);   // (the passive gain resumes at once: sp_jack_arsene_end 1961)
            (void)ult_wk_set_float(x, JFL_GAUGE, 0.0F);
            ult_request_status(e, s);
        }
    }
}

// The passive gain (main+0xb31654, once a frame): after the status's main (the first add after a revival is in the record that shows FALL, sp_jack_rebel_ko 964) and once the battle
// runs ([g+0xD2], like Kazuya's and Robin's steps: the probe's first call is at 217; sp_jack_rebel_fill 98.633 at 1690 where a gain from the end of the entrance gave 99.48). A summon it
// asks for shows in the same record (sp_jack_rebel_ko 2741).
void ult_jack_after_main(World *w, Entity *e)
{
    if (e->kind != SM_KIND_FIGHTER || !is_jack(w, e)) return;
    UltExt *x = ult_ext(e);
    if (x->status < 0 || !x->in_play || !x->input_enabled || jfl(x, JF_DOYLE_EXIST) || jfl(x, JF_DOYLE_SUMMON)) return;
    const char *fill = sm_dev_env(SM_DEV_ULT_REBEL_FILL);   // (the replayed @rebelfill tick adds in ult_jack_frame)
    if (fill && w->tick == (u32)atoi(fill)) return;
    rebel_add_at(w, e, ult_param_hash(w, e, ult_hash40("param_private"), ult_hash40("rebel_gauge_add")), true);
}

// his time is up (the article's life reached 0): the fighter's flag END sends him to DISPATCH from a status that may dispatch
void ult_jack_doyle_end(World *w, Entity *owner)
{
    (void)w;
    jfs(ult_ext(owner), JF_DOYLE_END, true);
}

// the fighter's set-up: the gauge may rise (FLAG_ADD_REBEL_GAUGE)
void ult_jack_setup(World *w, Entity *e)
{
    if (!is_jack(w, e)) return;
    jfs(ult_ext(e), JF_ADD_GAUGE, true);
}

// With Arsene out the waza-customize row of every special is 1 (sub_b2f820 above) and the game's motion module plays the row's clip of the motion a status asks for: the side special's
// special_s1 is special_s2, the up special's special_hi is special_hi2 (the 15-frame start of Wings of Rebellion), the down special's special_lw_start is special_lw (air likewise).
// ref: sp_jack_arsene_fire 561 / 771, _up 561 / 831, _guard 561 (the motions the recordings play where the lua asks for the first row's); claim ult.jack.doyle-motion
u64 ult_jack_arsene_motion(World *w, Entity *e, u64 h)
{
    if (e->kind != SM_KIND_FIGHTER || !is_jack(w, e) || !jfl(ult_ext(e), JF_DOYLE_EXIST)) return h;
    static const char *const kFrom[] = { "special_s1", "special_air_s1", "special_hi", "special_air_hi", "special_lw_start", "special_air_lw_start" };
    static const char *const kTo[] = { "special_s2", "special_air_s2", "special_hi2", "special_air_hi2", "special_lw", "special_air_lw" };
    for (u32 i = 0; i < sizeof kFrom / sizeof kFrom[0]; i++)
        if (h == ult_hash40(kFrom[i])) return ult_hash40(kTo[i]);
    return h;
}

// Tetrakarn / Makarakarn: Joker's down special with Arsene out (SPECIAL_LW, 0x1DF, and its SPECIAL_LW2_COUNTER 493 for the hit's stop; the customize row 1 of param_special_lw holds the shield, counter and reflector numbers; claim ult.jack.guard-counter)
bool ult_jack_guard(World *w, Entity *e)
{
    return e->kind == SM_KIND_FIGHTER && is_jack(w, e) && (ult_ext(e)->status == 0x1DF || ult_ext(e)->status == 493) && jfl(ult_ext(e), JF_DOYLE_EXIST);
}

// Makarakarn's turn-back: SPECIAL_LW2_REFLECTOR (494) with Arsene out; its motion script raises the same sphere at frame 1 (claim ult.jack.guard-reflect)
bool ult_jack_reflecting(World *w, Entity *e)
{
    return e->kind == SM_KIND_FIGHTER && is_jack(w, e) && ult_ext(e)->status == 494 && jfl(ult_ext(e), JF_DOYLE_EXIST);
}

// Tetrakarn / Makarakarn end at the motion's cancel frame (57, left from 56), not at the clip's end 62: the game's SPECIAL_LW with Arsene out goes to SQUAT (the stick down) or WAIT at anim frame
// 56 and the doyle back to FOLLOW; the base status would enter SPECIAL_LW_HOLD (490) at the clip's end (sp_jack_arsene_guard 857, claim ult.jack.guard-end). The transition groups are asked first;
// when none takes the fighter, Motion.is_end reads true and the redirect below sends the HOLD request to WAIT / FALL.
bool ult_jack_guard_is_end(World *w, Entity *e)
{
    if (!ult_jack_guard(w, e) || ult_ext(e)->status != 0x1DF) return false;
    const UltMotionDef *m = ult_motion_def(w, e, ult_ext(e)->motion);
    if (!m || m->cancel_frame <= 1 || ult_ext(e)->frame < (f32)m->cancel_frame - 1.5F) return false;
    if (e->situation == SM_GROUND && ult_ground_checks(w, e)) return false;   // (the lua loop goes on; the request is made)
    return true;
}

// Wings of Rebellion: the up special's 15-frame start (special_hi2, the Arsene row of special_hi) ends in SPECIAL_HI2_RUSH, where the base SPECIAL_HI loop asks for the wait (or the fall in the air):
// the game's status 478 plays the customize row's flow (sp_jack_arsene_up 561 .. 576, air 831 .. 846; claim ult.jack.doyle-hi2)
s32 ult_jack_status_redirect(World *w, Entity *e, s32 to)
{
    if (e->kind != SM_KIND_FIGHTER || !is_jack(w, e)) return to;
    UltExt *x = ult_ext(e);
    if (x->status == 0x1DF && jfl(x, JF_DOYLE_EXIST) && to == 490) return e->situation == SM_GROUND ? 0 : 0xE;   // (the guard's end: ult_jack_guard_is_end)
    if (x->status != 0x1DE || !jfl(x, JF_DOYLE_EXIST) || (to != 0 && to != 0x10)) return to;
    const UltMotionDef *m = ult_motion_def(w, e, x->motion);
    return m && (m->kind == ult_hash40("special_hi2") || m->kind == ult_hash40("special_air_hi2")) ? 0x1F3 : to;
}

// The handicap the gauge's damage and KO adds take (main+0xb36600, FighterSpecializer_Jack's helper): with more than three fighters a lerp from 1 toward param_private
// rebel_gauge_add_handi_mul (0.65) by (fighters - 3) / 4; then x lerp(1, handi, behind) for a fighter behind, handi the caller's param (rebel_gauge_damage_add_handi,
// rebel_gauge_add_dead_handi: 2.0). "Behind" outside the stamina rule is minus the fighter information's standing when it is negative (main+0xB368A0 .. +0xB368D4:
// -h; ult_meters.c ult_info_standing, the stock rule's), 0 in the recordings' timed match (sp_jack_rebel_ko: 20.0 after a self-destruct put him a point
// behind). The stamina rule's (HP left) is not modelled: the engine has no stamina rule (claim ult.jack.rebel-handi).
static f32 rebel_handi(World *w, Entity *e, const char *handi)
{
    f32 h = ult_info_standing(w, e), behind = h < 0.0F ? -h : 0.0F;
    f32 lean = behind != 0.0F ? (1.0F - behind) + behind * ult_param_hash(w, e, ult_hash40("param_private"), ult_hash40(handi)) : 1.0F;
    s32 n = 0;
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *o = &w->entities[i];
        n += (o->kind == SM_KIND_FIGHTER || o->kind == SM_KIND_DORMANT) && o->game == SM_GAME_ULTIMATE && o->fighter.role == SM_BODY_LEADER;
    }
    if (n < 3) return lean;
    f32 t = (f32)(n - 3) * 0.25F;
    return ((1.0F - t) + t * ult_param_hash(w, e, ult_hash40("param_private"), ult_hash40("rebel_gauge_add_handi_mul"))) * lean;
}

// The damage Joker takes fills the gauge (main+0xb35c60, the fighter's handler of the damage event; the thunk main+0xb36db8 passes the percent the hit added): taken x the handicap
// x rebel_gauge_damage_add (1.3), x param_special_lw guard_rebel_gauge (6.7368) in Rebel's Guard (SPECIAL_LW_ENDURE 489 / 491, or SPECIAL_LW 479 with its status flag 0x2100000D). A hit from
// his own team adds nothing; with Arsene out the damage takes his life instead (ult_ft_jack_art.inc). sp_jack_rebel_fill: 3.78 percent -> 4.914, 0.676078 in the guard -> 5.921 (claim
// ult.jack.rebel-damage-fill)
void ult_jack_damage_taken(World *w, Entity *e, const Entity *atk, f32 taken)
{
    if (e->kind != SM_KIND_FIGHTER || !is_jack(w, e) || taken <= 0.0F || atk == e) return;
    UltExt *x = ult_ext(e);
    s32 st = x->status, cn = 0;
    if ((st >= 0xB5 && st < 0xB7) || st == 470) return;
    if (jfl(x, JF_DOYLE_EXIST) && ult_wk_get_int(x, JI_CUSTOMIZE_N, &cn) && cn) return;
    f32 v = taken * rebel_handi(w, e, "rebel_gauge_damage_add_handi");
    if (st == 489 || st == 491 || (st == 0x1DF && jfl(x, 0x2100000Du))) v *= ult_vl(w, e, "param_special_lw", "guard_rebel_gauge");
    rebel_add_at(w, e, v * ult_param_hash(w, e, ult_hash40("param_private"), ult_hash40("rebel_gauge_damage_add")), true);
}

// A KO sets the gauge to param_private rebel_gauge_add_dead (20) x the handicap and takes back a pending summon (main+0xb36ee0, the handler of the dead event: set_float, not add_rebel_gauge;
// sp_jack_rebel_ko: 30.24 before the fall, 20.0 from the STANDBY record; claim ult.jack.rebel-rebirth)
void ult_jack_ko(World *w, Entity *e)
{
    if (e->kind != SM_KIND_FIGHTER || !is_jack(w, e)) return;
    UltExt *x = ult_ext(e);
    // the last stock's KO leaves the gauge at 0 (stock_jack_rebel: 0 from the Standby record 1402; the stock rules count this KO after the step, so the
    // stock it takes is still counted here)
    const s32 port = e->fighter.port;
    const bool last = w->rules.enabled && port >= 0 && port < SM_MAX_PORTS && w->rules.stocks[port] <= 1;
    (void)ult_wk_set_float(x, JFL_GAUGE, last ? 0.0F : ult_param_hash(w, e, ult_hash40("param_private"), ult_hash40("rebel_gauge_add_dead")) * rebel_handi(w, e, "rebel_gauge_add_dead_handi"));
    jfs(x, JF_DOYLE_SUMMON, false);
    (void)ult_wk_set_int(x, JI_WAIT_FRAME, 0);
}
