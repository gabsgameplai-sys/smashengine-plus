// ult_status.c — Ultimate's movement statuses, read from lua2cpp_common.nro (L2CFighterCommon) and
// checked against the Switch probe's traces.
//
// Each status has a pre/init (ult_status_enter: situation, kinetic type, motion, work), an exec
// (its uniq process, before the motion advances) and a main (transition checks, after the move).
// The transitions follow the game's groups (sub_wait_ground_check_common,
// sub_transition_group_check_ground / _ground_jump, sub_air_check_fall_common) in the game's order,
// on the command flags ControlModule makes (ult_game.c) and the stick.
#include <stdlib.h>
#include "ult_status.h"
#include "ult_cmd.h"
#include "ult_article.h"
#include "ult_hit.h"
#include "ult_lua.h"
#include "ult_lua_int.h"
#include "ult_work.h"
#include "ult_fxreq.h"
#include "sm_param.h"

#include <stdio.h>
#include <string.h>

#define H(s) ult_h40(s)

static f32 fp(World *w, Entity *e, const char *n) { return ult_fp(w, e, n); }
static f32 cp(World *w, Entity *e, const char *n) { return ult_cp(w, e, n); }
static f32 lr(const Entity *e) { return (f32)e->posture.facing; }
static const UltMotionDef *cur_motion(World *w, Entity *e) { return ult_motion_def(w, e, ult_ext(e)->motion); }
static bool motion_is(World *w, Entity *e, const char *kind)
{
    const UltMotionDef *m = cur_motion(w, e);
    return m && m->kind == H(kind);
}

// change_status(kind, clear_buffer): processed at the end of this main (ult_game.c collide), the
// command buffer cleared when asked (ref: L2CFighterBase::change_status ->
// StatusModule::change_status_request_from_script).
static void change(Entity *e, s32 s, bool clear)
{
    ult_ext(e)->next_status = s;
    if (clear) ult_pad_clear_commands(e);
}

static bool cmd(const Entity *e, u32 c) { return (ult_cext(e)->pad.cmd & c) != 0; }

// --- walk and run speed (ref: common calc_walk_speed, set_speed_ratio, FL_get_walk_motion_rate) ----------
// Work: sf[0] the speed as a fraction of the max (FIGHTER_STATUS_WALK_WORK_FLOAT_SPEED /
// RUN_WORK_FLOAT_SPEED), sf[1..3] the slow/middle/fast (or run) speed ratios.
enum { WF_SPEED = 0, WF_SLOW = 1, WF_MIDDLE = 2, WF_FAST = 3 };

// ref: common set_speed_ratio — the motion rate at which a motion's root motion covers `speed` a
// frame: speed / (Trans end z · scale / end frame) (MotionModule::trans_tra_end_frame scales by the
// fighter's `scale`; Fox 1.08).
static f32 speed_ratio(World *w, Entity *e, u64 kind, f32 speed)
{
    const UltMotionDef *m = ult_motion_def(w, e, ult_motion_index(ult_char(w, e), kind));
    f32 z = m ? m->trans_end[2] * fp(w, e, "scale") : 0.0F;
    if (!m || m->end <= 0.0F || z == 0.0F) return 0.0F;
    return speed / (z / m->end);
}

// ref: common calc_walk_speed(cur, max, accel_mul, accel_add, min_scale, k, var, mul, flag): the
// speed fraction accelerates toward the stick, slower the closer it gets (factor max(1 - cur /
// target, min_scale) · k), braking by ground_brake when past it or with the stick neutral.
static f32 calc_walk_speed(World *w, Entity *e, f32 cur, f32 max, f32 amul, f32 aadd, f32 min_scale, f32 k, f32 mul)
{
    UltExt *x = ult_ext(e);
    f32 stick = x->pad.stick[0];
    f32 acc = stick * (amul / max) * mul;
    if (0.0F < stick) acc = acc + (aadd / max) * mul;
    else acc = acc + -(aadd / max) * mul;
    f32 target = stick * mul;
    f32 lim = cp(w, e, "ground_speed_x_limit");
    if (lim < target) target = lim;
    if (!(1e-5F < target) && !(target < -1e-5F)) {
        acc = 0.0F;
    } else {
        f32 r = cur / target;
        if (0.0F < r && r < 1.0F) {
            f32 f = 1.0F - r;
            if (f < min_scale) f = min_scale;
            acc = acc * (f * k);
        }
    }
    f32 brake = fp(w, e, "ground_brake") / max;
    if (target == 0.0F) {
        if (sm_absf(cur) < sm_absf(brake)) acc = -cur;
        else if (0.0F < cur) acc = -brake;
        else acc = brake;
    } else if (0.0F < acc) {
        if (target < cur + acc) {
            acc = -brake;
            if (cur + acc < target) acc = target - cur;
        }
    } else if (cur + acc < target) {
        acc = brake;
        if (target < cur + acc) acc = target - cur;
    }
    return cur + acc;
}

// ref: common calc_jostle_speed_attenuation_rate (0x2B4E30): while pushing, the walk/run rate eases
// toward a target set by the weight the fighter pushes (JostleModule::target_weight) against its
// own, by jostle_speed_attenuation_rate_comp_rate a frame, within [rate_min, 1]; without contact
// toward 1.
static f32 lerpf(f32 a, f32 b, f32 u) { return a + (b - a) * u; }
static void jostle_attenuation(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    f32 r = 1.0F;
    if (x->j_tw > 0.0F) {
        f32 lo = ult_cp_hash(w, e, 0x24caf1aaf8ull), hi = ult_cp_hash(w, e, 0x24ac5df24full);   // 0.55, 0.65
        f32 mid = lerpf(lo, hi, 0.5F);
        f32 d = x->j_tw - fp(w, e, "jostle_weight");
        f32 range = ult_bo(w, e, "jostle_weight_max") - ult_bo(w, e, "jostle_weight_min");
        f32 u = range > 0.0F ? sm_absf(d) / range : 0.0F;
        r = d < 0.0F ? lerpf(mid, hi, u) : lerpf(mid, lo, u);
    }
    f32 a = lerpf(x->jostle_rate, r, cp(w, e, "jostle_speed_attenuation_rate_comp_rate"));
    f32 mn = cp(w, e, "jostle_speed_attenuation_rate_min");
    x->jostle_rate = a < mn ? mn : a > 1.0F ? 1.0F : a;
}

// ref: common get_walk_motion_kind: fast from walk_fast_ratio, middle from walk_middle_ratio.
static u64 walk_motion_kind(World *w, Entity *e, f32 s)
{
    if (fp(w, e, "walk_fast_ratio") < s) return H("walk_fast");
    if (fp(w, e, "walk_middle_ratio") < s) return H("walk_middle");
    return H("walk_slow");
}

// FIGHTER_INSTANCE_WORK_ID_FLOAT_WALK_SPEED_MUL (0x20): 1, but while Greninja holds his side special (IW_FLAG_SPECIAL_S_START_HOLD, 0x200000e4: the special button went down with the
// stick tilted; fn_4cc0 of lua2cpp_gekkouga sets it) he walks at param_special_s hold_x_speed (0.75; claim ult.gekkouga.hold-walk). The interpreted code reads it through
// WorkModule::get_float (ult_lua.c) and the engine walk uses it as the `mul` of calc_walk_speed and in the motion rate.
enum { GEK_IW_FLAG_START_HOLD = 0x200000e4, GEK_IW_FLAG_NO_START = 0x200000e8, GEK_IW_FLOAT_HOLD_COUNT = 0x4d, GEK_IW_FLOAT_SHADOW_X = 78, GEK_IW_FLOAT_SHADOW_Y = 79, GEK_IW_FLOAT_OFFSET_X = 82, GEK_IW_FLOAT_OFFSET_LR = 83 };
static bool gek_hold_on(World *w, Entity *e)
{
    bool on = false;
    return ult_wk_get_flag(ult_ext(e), GEK_IW_FLAG_START_HOLD, &on) && on && !strcmp(ult_char(w, e)->base.name, "gekkouga");
}
f32 ult_walk_speed_mul(World *w, Entity *e)
{
    if (gek_hold_on(w, e)) return ult_vl(w, e, "param_special_s", "hold_x_speed");
    // ref: FighterSpecializer_Donkey::apply_lift_param(true) (SHOULDER_WALK's init) raises IW_FLAG 0x20000058: the cargo walk covers 1.1 x the ground per motion frame with Fox on the
    // shoulder (anim_rate 0.31706 against 0.28824 and the control speed 1.1354 against 1.0322, sp_donkey_cargo_walk 427 .. 456; the weight dependence, if any, is not known: claim ult.dk.cargo-walk)
    bool lift = false;
    if (ult_wk_get_flag(ult_ext(e), 0x20000058u, &lift) && lift && !strcmp(ult_char(w, e)->base.name, "donkey")) return 1.1F;
    return 1.0F;
}

// ref: Greninja's per-frame C++ (main+0xadca30), run after his status's main: while the side special is held (START_HOLD) the hold count runs down from param_special_s life; on its
// first tick the motion rate takes hold_x_speed (the first Walk record's rate 0.75, set after the status's init); in the air the control energy's speed limit is
// air_speed_x_stable x hold_air_x_speed. Once hold_start_frame ticks have passed the special starts as soon as its button is up (or the count is out): SPECIAL_S (477) at once, whatever
// the stick does (claim ult.gekkouga.hold-start). True when it asked for that status (x->next_status).
// Not modelled: IW_FLAG_LIGHT_WEIGHT (on for the hold, off at its start), the warp distance count (float 0x52) and the shadow effect.
// The shadow the warp ends at (floats 78 / 79, what SPECIAL_S's exec sets his place to): the hold's offset (float 82: x_offset 2 growing by warp_spd a tick to warp_distance_max) along
// the facing the hold chose (float 83), on the floor under it. The game also stops the offset at walls and the blast zone and slopes it by ground_touch_angle (not modelled: a flat floor).
static void gek_shadow(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    f32 off = 0.0F, dir = 0.0F;
    (void)ult_wk_get_float(x, GEK_IW_FLOAT_OFFSET_X, &off);
    (void)ult_wk_get_float(x, GEK_IW_FLOAT_OFFSET_LR, &dir);
    f32 sx = e->posture.pos.x + off * dir, sy = e->posture.pos.y, d = 0.0F;
    if (e->situation == SM_GROUND && env_floor_below(w, (Vec2){ sx, sy + 0.1F }, &d) >= 0) sy += 0.1F - d;
    (void)ult_wk_set_float(x, GEK_IW_FLOAT_SHADOW_X, sx);
    (void)ult_wk_set_float(x, GEK_IW_FLOAT_SHADOW_Y, sy);
}

// ref: main+0xadca30 (the same native): the shadow on the floor is an effect the C++ asks for itself, so no script or status code names it. While the hold runs it casts a
// ray 200 down from the shadow place; on a hit it requests gekkouga_kageuchi_shadow once (EffectModule::req at the origin, its handle kept in IW_INT 0x100000c0) and
// moves it to the hit every frame (set_pos; set_rot by the floor's slope: flat here), without a hit it removes it. When the hold gives way to SPECIAL_S it removes the
// shadow and requests gekkouga_kageuchi_shadowflash in its place (the game's log: the shadow at the hold's first frame, the flash at the warp, sp_gekkouga_shadow 326 /
// 356). Cosmetic events only (ult_fxreq.h), placed at the hit; nothing is kept: the request goes with the hold's first tick (claim ult.gekkouga.shadow-effect).
enum { GEK_SHADOW_REQ = 1, GEK_SHADOW_MOVE = 2, GEK_SHADOW_FLASH = 3 };
static void gek_shadow_fx(World *w, Entity *e, int what)
{
    const u64 sh = 0x184acc0a7aull, fl = 0x1de1328fa2ull;   // gekkouga_kageuchi_shadow, gekkouga_kageuchi_shadowflash
    UltExt *x = ult_ext(e);
    f32 p[3] = { 0.0F, 0.0F, e->posture.pos.z }, d = 0.0F;
    (void)ult_wk_get_float(x, GEK_IW_FLOAT_SHADOW_X, &p[0]);
    (void)ult_wk_get_float(x, GEK_IW_FLOAT_SHADOW_Y, &p[1]);
    const bool hit = env_floor_below(w, (Vec2){ p[0], p[1] + 0.1F }, &d) >= 0 && d <= 200.0F;
    if (hit) p[1] += 0.1F - d;
    if (what == GEK_SHADOW_FLASH) {
        ult_fxreq_emit(w, e, UFX_KILL_HANDLE, 0, ult_fxreq_handle(sh), 0, NULL, NULL, 0.0F);
        ult_fxreq_emit(w, e, UFX_REQ, UFX_F_WORLD, fl, 0, p, NULL, 1.0F);
        return;
    }
    if (!hit) {
        ult_fxreq_emit(w, e, UFX_KILL_HANDLE, 0, ult_fxreq_handle(sh), 0, NULL, NULL, 0.0F);
        return;
    }
    if (what == GEK_SHADOW_REQ) ult_fxreq_emit(w, e, UFX_REQ, UFX_F_WORLD, sh, 0, p, NULL, 1.0F);
    else ult_fxreq_emit(w, e, UFX_SET_POS, 0, ult_fxreq_handle(sh), 0, p, NULL, 0.0F);
}

bool ult_gekkouga_hold(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (strcmp(ult_char(w, e)->base.name, "gekkouga") != 0) return false;
    if (!gek_hold_on(w, e)) {
        if (x->status == 477) gek_shadow(w, e);   // (the shadow follows his place through the special too)
        return false;
    }
    f32 cnt = 0.0F;
    (void)ult_wk_get_float(x, GEK_IW_FLOAT_HOLD_COUNT, &cnt);
    f32 life = ult_vl(w, e, "param_special_s", "life"), hs = ult_vl(w, e, "param_special_s", "hold_start_frame");
    if (cnt == life) x->rate = ult_vl(w, e, "param_special_s", "hold_x_speed");   // (in the air too: the fall motion plays at 0.75 for the hold, sp_gekkouga_air 547 .. 551; claim ult.gekkouga.hold-air-rate)
    if (e->situation != SM_GROUND) {
        x->en[ULT_KE_CONTROL].limit[0] = ult_fp(w, e, "air_speed_x_stable") * ult_vl(w, e, "param_special_s", "hold_air_x_speed");
    }
    bool go = false;
    if (cnt <= life - hs && (cnt <= 0.0F || !(x->pad.button & 2u))) {
        bool no = false;
        (void)ult_wk_get_flag(x, GEK_IW_FLAG_NO_START, &no);
        if (!no) {
            (void)ult_wk_set_flag(x, GEK_IW_FLAG_START_HOLD, false);
            x->next_status = 477;
            go = true;
        }
    }
    f32 off = 0.0F, mx = ult_vl(w, e, "param_special_s", "warp_distance_max");
    (void)ult_wk_get_float(x, GEK_IW_FLOAT_OFFSET_X, &off);
    if (off < mx) {
        off += ult_vl(w, e, "param_special_s", "warp_spd");
        (void)ult_wk_set_float(x, GEK_IW_FLOAT_OFFSET_X, off > mx ? mx : off);
    }
    (void)ult_wk_set_float(x, GEK_IW_FLOAT_HOLD_COUNT, cnt - 1.0F);
    gek_shadow(w, e);
    gek_shadow_fx(w, e, go ? GEK_SHADOW_FLASH : cnt == life ? GEK_SHADOW_REQ : GEK_SHADOW_MOVE);
    return go;
}

// ref: common FL_get_walk_motion_rate: |speed| · the motion's ratio · walk_speed_mul · the jostle
// attenuation, within [0, walk_motion_rate_max].
static f32 walk_motion_rate(World *w, Entity *e, u64 kind, f32 s)
{
    UltExt *x = ult_ext(e);
    f32 r = s / 1.0F;
    if (kind == H("walk_slow")) r *= x->sf[WF_SLOW];
    else if (kind == H("walk_middle")) r *= x->sf[WF_MIDDLE];
    else r *= x->sf[WF_FAST];
    r *= ult_walk_speed_mul(w, e);   // FIGHTER_INSTANCE_WORK_ID_FLOAT_WALK_SPEED_MUL
    r *= x->jostle_rate;    // FIGHTER_INSTANCE_WORK_ID_FLOAT_JOSTLE_SPEED_ATTENUATION_RATE
    f32 mx = cp(w, e, "walk_motion_rate_max");
    if (mx < r) r = mx;
    if (r < 0.0F) r = 0.0F;
    return r;
}

// ref: common init_move_speed: the speed carried in, as a fraction of `max` (signed in world x, as
// calc_walk_speed keeps it: its target is the stick's x).
static f32 carried_fraction(Entity *e, f32 max)
{
    f32 s[2];
    ult_sum_speed(e, s);
    return max != 0.0F ? s[0] / max : 0.0F;
}

// A walk backwards (Steve's WALK_BACK statuses: ult_pickel_walk_back): the walk_*_b motion of a speed class.
static u64 walk_back_kind(u64 kind)
{
    return kind == H("walk_fast") ? H("walk_fast_b") : kind == H("walk_middle") ? H("walk_middle_b") : H("walk_slow_b");
}

// ref: common sub_walk_uniq_process_init_common_param (FighterStatusUniqProcessWalk_calc_param,
// init_walk_speed, init_walk_motion); backwards (status_WalkBack_common, reset_walk_speed_ratio(-max, .., the
// walk_*_b motions)) the back motions' ratios
static void walk_init(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    f32 max = fp(w, e, "walk_speed_max") * ult_pickel_walk_mul(w, e);
    bool back = ult_pickel_walk_back(e);
    x->sf[WF_FAST] = back ? speed_ratio(w, e, H("walk_fast_b"), -max) : speed_ratio(w, e, H("walk_fast"), max);
    x->sf[WF_MIDDLE] = back ? speed_ratio(w, e, H("walk_middle_b"), -max) : speed_ratio(w, e, H("walk_middle"), max);
    x->sf[WF_SLOW] = back ? speed_ratio(w, e, H("walk_slow_b"), -max) : speed_ratio(w, e, H("walk_slow"), max);
    x->sf[WF_SPEED] = carried_fraction(e, max);
    f32 as = sm_absf(x->sf[WF_SPEED]);
    u64 kind = walk_motion_kind(w, e, as);
    f32 rate = walk_motion_rate(w, e, kind, as);
    // (Greninja's hold walk: the first record's rate is the multiplier itself, 0.75, where every other walk starts at rate 0 from rest; a fit of sp_gekkouga_ground 481, claim ult.gekkouga.hold-walk)
    if (rate == 0.0F && ult_walk_speed_mul(w, e) != 1.0F) rate = ult_walk_speed_mul(w, e);
    ult_change_motion(w, e, back ? walk_back_kind(kind) : kind, 0.0F, rate);
}

// ref: common sub_walk_uniq_process_main_common_param: calc_walk_speed(speed, walk_speed_max,
// walk_accel_mul, walk_accel_add, 0, common walk_accel_mul, ...), then the rate (set_walk_motion:
// a change of speed class keeps the walk cycle's phase; not reached by the traces).
static void walk_exec(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    f32 max = fp(w, e, "walk_speed_max") * ult_pickel_walk_mul(w, e);
    x->sf[WF_SPEED] = calc_walk_speed(w, e, x->sf[WF_SPEED], max, fp(w, e, "walk_accel_mul"), fp(w, e, "walk_accel_add"),
                                      0.0F, cp(w, e, "walk_accel_mul"), ult_walk_speed_mul(w, e));
    jostle_attenuation(w, e);
    f32 as = sm_absf(x->sf[WF_SPEED]);
    u64 kind = walk_motion_kind(w, e, as);
    u64 shown = ult_pickel_walk_back(e) ? walk_back_kind(kind) : kind;
    const UltMotionDef *cur = cur_motion(w, e);
    if (cur && cur->kind != shown) {
        const UltMotionDef *nm = ult_motion_def(w, e, ult_motion_index(ult_char(w, e), shown));
        f32 frame = nm && cur->end > 0.0F ? nm->end * (x->frame / cur->end) : 0.0F;
        ult_change_motion(w, e, shown, frame, 0.0F);
        x->motion_changed = 0;
    }
    x->rate = walk_motion_rate(w, e, kind, as);
}

// ref: common sub_run_uniq_process_init (FighterStatusUniqProcessRun_calc_param)
static void run_init(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    ult_change_kinetic(w, e, 15);   // MOTION_LOOP: the carried speed shows on the first frame
    f32 max = fp(w, e, "run_speed_max");
    x->sf[WF_FAST] = speed_ratio(w, e, H("run"), max);
    x->sf[WF_SPEED] = carried_fraction(e, max);
    ult_change_motion(w, e, H("run"), 0.0F, 1.0F);
}

// ref: common sub_run_uniq_process_main: calc_walk_speed(speed, run_speed_max, run_accel_mul,
// run_accel_add, run_speed_ratio_min · 0.01, common run_accel_mul, ...), rate = speed · ratio ·
// the jostle attenuation.
static void run_exec(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    f32 max = fp(w, e, "run_speed_max");
    x->sf[WF_SPEED] = calc_walk_speed(w, e, x->sf[WF_SPEED], max, fp(w, e, "run_accel_mul"), fp(w, e, "run_accel_add"),
                                      cp(w, e, "run_speed_ratio_min") * 0.01F, cp(w, e, "run_accel_mul"), 1.0F);
    jostle_attenuation(w, e);
    f32 r = sm_absf(x->sf[WF_SPEED]) * x->sf[WF_FAST] * x->jostle_rate;
    f32 mx = cp(w, e, "run_motion_rate_max");
    x->rate = r > mx ? mx : r;
}

// ref: common check_run_brake_l_frame: `frame` in [start, end), the window wrapping when end < start.
static bool in_window(f32 start, f32 end, f32 frame)
{
    if (end < start) return frame < end || start <= frame;
    return start <= frame && frame < end;
}

// The run's current foot (param_motion run_left_* windows): run_brake_l / run_fall_l when the left
// foot leads (ref: common sub_status_RunBrake).
static bool run_left_foot(World *w, Entity *e)
{
    f32 f = ult_ext(e)->frame;
    if (in_window(ult_pm(w, e, "run_left_start_frame"), ult_pm(w, e, "run_left_end_frame"), f)) return true;
    f32 s2 = ult_pm(w, e, "run_left_start_frame2"), e2 = ult_pm(w, e, "run_left_end_frame2");
    return !(s2 == 0.0F && e2 == 0.0F) && in_window(s2, e2, f);
}

// ref: common sub_run_brake_uniq_process_main — until STOP_START the brake animation is timed to the
// stop: n = (speed - run_speed_max · 0.25) / (ground_brake · run_brake_brake_mul) frames to cover
// the motion up to its cancel frame (motion_list cancel_frame - 1); then the rate is 1.
enum { RB_STOP_START = 30 };   // RUN_BRAKE's STOP_START (kept in a bit no movement script sets)
static void run_brake_exec(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (ult_sflag(x, RB_STOP_START)) return;
    f32 s[2];
    ult_sum_speed(e, s);
    f32 v = sm_absf(s[0]);
    f32 stop = fp(w, e, "run_speed_max") * 0.25F;   // run_brake_stop_speed (claim ult.status.run-brake-rate)
    const UltMotionDef *m = cur_motion(w, e);
    f32 c = m ? (f32)m->cancel_frame - 1.0F : 19.0F;
    if (v > stop && x->frame < c) {
        s32 n = (s32)((v - stop) / (fp(w, e, "ground_brake") * cp(w, e, "run_brake_brake_mul") * 1.0F));
        x->rate = n > 0 ? (c - x->frame) / (f32)n : c - x->frame;
    } else {
        ult_sflag_set(x, RB_STOP_START, true);
        x->rate = 1.0F;
    }
}

// --- groups -------------------------------------------------------------------------------------------------
enum { G_NO_TURN = 1, G_NO_DASH = 2, G_NO_WALK = 4, G_NO_SQUAT = 8 };

// ref: common sub_transition_group_check_ground_jump: the jump button (CONT_JUMP_SQUAT_BUTTON) or
// the stick flick (CONT_JUMP_SQUAT, is_enable_flick_jump; tap jump on) -> JumpSquat.
bool ult_ground_jump(World *w, Entity *e);
static bool ground_jump(World *w, Entity *e) { return ult_ground_jump(w, e); }
bool ult_ground_jump(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    (void)w;
    if (cmd(e, ULT_CMD_JUMP_BUTTON)) {
        x->stick_jump_life = 0;
        change(e, UST_JUMP_SQUAT, true);
        return true;
    }
    if (cmd(e, ULT_CMD_JUMP)) {
        // FIGHTER_INSTANCE_WORK_ID_INT_STICK_JUMP_COMMAND_LIFE: the command's life (nonzero)
        x->stick_jump_life = ult_pad_cmd_life(&x->pad, 4) ? ult_pad_cmd_life(&x->pad, 4) : 1;
        change(e, UST_JUMP_SQUAT, true);
        return true;
    }
    return false;
}

void ult_request_status(Entity *e, s32 status) { change(e, status, false); }

// --- the taunts (frontend play: no trace presses the D-pad) ----------------------------------------------------
// ref: FIGHTER_STATUS_KIND_APPEAL: D-pad up, side and down (ControlModule's APPEAL_HI, APPEAL_S_L / _S_R,
// APPEAL_LW: 0x400, 0x2000 / 0x4000, 0x1000, ult_pad_buttons) play appeal_hi_r / _l, appeal_s_r / _l, appeal_lw_r /
// _l by the facing, to their end, then Wait; the scripts make the sounds and effects. Not simulated: the
// appeals' own statuses some fighters have (held taunts, Snake's box, Pac-Man's hydrant ...), the smash
// appeal (claim ult.status.appeal).
static u64 appeal_motion(World *w, Entity *e, u32 kind)
{
    static const char *const kR[3] = { "appeal_hi_r", "appeal_s_r", "appeal_lw_r" };
    static const char *const kL[3] = { "appeal_hi_l", "appeal_s_l", "appeal_lw_l" };
    if (kind < 1 || kind > 3) return 0;
    const char *m = e->posture.facing < 0 && ult_has_motion(w, e, kL[kind - 1]) ? kL[kind - 1] : kR[kind - 1];
    return ult_has_motion(w, e, m) ? H(m) : 0;
}

// the taunt the D-pad's buffered press asks for: 1 up, 2 a side, 3 down, 0 none (status_Appeal_common_uniq's order HI, LW, S)
static u32 appeal_kind(const UltExt *x)
{
    u32 c = x->pad.cmd;   // (the buffered D-pad commands, ult_game.c pad_commands)
    return (c & ULT_CMD_APPEAL_HI) ? 1u : (c & ULT_CMD_APPEAL_LW) ? 3u : (c & (ULT_CMD_APPEAL_S_L | ULT_CMD_APPEAL_S_R)) ? 2u : 0u;
}

static bool appeal_check(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    u32 kind = appeal_kind(x);
    if (!kind || !appeal_motion(w, e, kind)) return false;
    x->appeal = (u8)kind;
    change(e, UST_APPEAL, true);
    return true;
}

// ref: common sub_transition_group_check_ground_item: a held item and an attack command make ITEM_THROW; the motion is the light item's throw the stick picks
// (forward, back, up, down; the smash ones for a smash input; claim ult.item.throw-motion, read off sp_link_bomb: A with the stick flicked forward plays
// item_light_throw_f4 from the frame after, to its end, then Wait)
static const char *const kItemThrow[8] = { "item_light_throw_f", "item_light_throw_b", "item_light_throw_hi", "item_light_throw_lw",
                                           "item_light_throw_f4", "item_light_throw_b4", "item_light_throw_hi4", "item_light_throw_lw4" };

// which throw the commands ask for (1-based into kItemThrow), 0 none: CAT3's ITEM_LIGHT_THROW_* bits (ult_cmd.c, the same the interpreted group reads: HI4 0x2, LW4 0x4,
// FB4 0x1, HI 0x8, LW 0x10, FB 0x40), forward or back by the stick against the facing. (The hand port read CAT1's smash commands and missed the up smash throw out of a stick
// jump's squat, which CAT3 takes from the flick without its resets: pt_peach_item_ground 1111.)
static int item_throw_kind(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    const u32 c = ult_cmd_cat(w, e, 2);
    f32 s = x->pad.stick[0] * lr(e);
    if (c & 0x2) return 7;
    if (c & 0x4) return 8;
    if (c & 0x1) return s < 0.0F ? 6 : 5;
    if (c & 0x8) return 3;
    if (c & 0x10) return 4;
    if (c & 0x40) return (x->pad.cmd & ULT_CMD_ATTACK_S3) && s < 0.0F ? 2 : 1;
    return 0;
}

// (the engine's own check, for the hand-ported groups; the interpreted common library's sub_transition_group_check_ground_item reads the CAT3 flags ult_cmd.c makes and requests ITEM_THROW itself)
static bool item_throw_check(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (!ult_item_held(w, e)) return false;
    int k = item_throw_kind(w, e);
    if (!k || !ult_has_motion(w, e, kItemThrow[k - 1])) return false;
    x->appeal = (u8)k;
    change(e, UST_ITEM_THROW, true);
    return true;
}

// ref: common sub_transition_group_check_ground_catch / _escape / _guard / _attack: the catch command
// (CATCH), the escape command (while guarding), guard held (sub_check_command_guard), then the attack
// commands (ATTACK_S4 before ATTACK_N).
static bool item_throw_check(World *w, Entity *e);
static bool action_groups(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (e->situation != SM_GROUND) return false;
    if (ult_pickel_restrict(e)) return false;   // Steve mining (the N1 statuses): no actions
    if (item_throw_check(w, e)) return true;    // sub_transition_group_check_ground_item
    if (cmd(e, ULT_CMD_CATCH) && ult_has_motion(w, e, "catch")) { change(e, UST_CATCH, true); return true; }
    if (cmd(e, ULT_CMD_ESCAPE)) { change(e, UST_ESCAPE, true); return true; }
    if (ult_escape_roll_check(w, e)) return true;   // the roll out of anything but a guard: shield + a sideways flick together (claim ult.input.dodge-cancel)
    if (x->pad.button & 0x8) { change(e, UST_GUARD_ON, true); return true; }
    return ult_attack_groups(w, e);
}

// the special and attack groups of the ground actions (the spot dodge opens them at escape_attack_frame, before its other actions; claim ult.input.dodge-cancel)
bool ult_attack_groups(World *w, Entity *e)
{
    if (e->situation != SM_GROUND) return false;
    if (ult_pickel_restrict(e)) return false;
    if (ult_special_group(w, e)) return true;   // sub_transition_group_check_ground_special (ult_ft_fox.c)
    if (cmd(e, ULT_CMD_ATTACK_S4) && ult_has_motion(w, e, "attack_s4_s")) { change(e, UST_ATTACK_S4_START, true); return true; }
    if (ult_pickel_attack_start(w, e, false)) return true;   // Steve's jab and tilts: a swing over the movement (ult_ft_pickel.c)
    if (ult_more_ground_attacks(w, e)) return true;   // tilts, up/down smashes (frontend play)
    if (cmd(e, ULT_CMD_ATTACK_N) && ult_has_motion(w, e, "attack_11")) { change(e, UST_ATTACK, true); return true; }
    if (appeal_check(w, e)) return true;
    return false;
}

// ref: common sub_wait_ground_check_common (catch, escape, guard, attack, jump, then
// sub_transition_group_check_ground)
static bool ground_group(World *w, Entity *e, u32 off)
{
    UltExt *x = ult_ext(e);
    f32 s = x->pad.stick[0] * lr(e);
    if (action_groups(w, e)) return true;
    if (ground_jump(w, e)) return true;
    if (ult_pickel_restrict(e)) off |= G_NO_DASH | G_NO_SQUAT | G_NO_TURN;   // (mining: walks and jumps)
    if (!(off & G_NO_DASH) && cmd(e, ULT_CMD_TURN_DASH)) { change(e, UST_TURN_DASH, true); return true; }
    if (!(off & G_NO_DASH) && cmd(e, ULT_CMD_DASH)) { change(e, UST_DASH, true); return true; }
    if (!(off & G_NO_SQUAT) && x->pad.stick[1] <= cp(w, e, "squat_stick_y")) { change(e, UST_SQUAT, true); return true; }
    if (!(off & G_NO_TURN) && cmd(e, ULT_CMD_TURN)) { change(e, UST_TURN, true); return true; }
    if (!(off & G_NO_WALK) && s >= cp(w, e, "walk_stick_x")) {
        ult_pickel_walk_dir(e, false);
        change(e, UST_WALK, true);
        return true;
    }
    // Steve's N1 / ATTACK / LW_WAIT: the stick back (not down) walks backwards, still facing (WALK_BACK)
    if (!(off & G_NO_WALK) && ult_pickel_restrict(e) && -s >= cp(w, e, "walk_stick_x") && x->pad.stick[1] > cp(w, e, "squat_stick_y")) {
        ult_pickel_walk_dir(e, true);
        change(e, UST_WALK, true);
        return true;
    }
    return false;
}

bool ult_ground_checks(World *w, Entity *e) { return ground_group(w, e, 0); }

// ref: common sub_ground_check_ottotto: close to the edge, the stick not pushing on (|stick x| <
// 0.75), -> Ottotto.
static bool ground_ottotto(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (ult_is_ottotto(w, e, 0.86F) && sm_absf(x->pad.stick[0]) < 0.75F) {
        change(e, UST_OTTOTTO, false);
        return true;
    }
    return false;
}

// ref: common sub_is_dive / sub_air_check_dive (sub_fall_common_uniq): falling with the control energy
// on and the stick flicked down -> RESERVE_DIVE (the fast fall; the gravity energy reads it).
static void air_dive(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (ult_sflag(x, ULT_SF_DIVE) || !((x->en_on >> ULT_KE_CONTROL) & 1)) return;
    f32 s[2];
    ult_sum_speed(e, s);
    if (!(s[1] < 0.0F)) return;
    if (x->pad.stick[1] <= cp(w, e, "dive_cont_value") && (f32)x->pad.flick[1] < cp(w, e, "dive_flick_frame_value"))
        ult_sflag_set(x, ULT_SF_DIVE, true);
}

// ref: common sub_fall_uniq_process_exec: the fall leans toward the stick. The status float MOTION_VALUE (7) follows the stick (v += (stick - v) x fall_comp_mul); from fall_neutral
// on, the second layer is fall_f (fall_aerial_f) when v x lr > 0, else fall_b, weighing |v| (the main layer 1 - |v| - the fading previous motion's weight); the layer is mixed in
// ult_pose_local (claim ult.anim.second-layer). Not under the run_fall / walk_fall motions (FALL_FLAG_DISABLE_MOTION_INTP).
static void fall_lean(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (!(motion_is(w, e, "fall") || motion_is(w, e, "fall_aerial"))) return;
    if (x->status_frame == 0) return;   // (the status's exec starts the tick after it began: the first record shows no lean)
    bool aerial = x->status == UST_FALL_AERIAL;
    f32 v = x->sf[7];
    v = v + (x->pad.stick[0] - v) * cp(w, e, "fall_comp_mul");
    x->sf[7] = v;
    f32 a = sm_absf(v);
    if (a >= cp(w, e, "fall_neutral")) {
        u64 kind = v * lr(e) <= 0.0F ? (aerial ? H("fall_aerial_b") : H("fall_b")) : (aerial ? H("fall_aerial_f") : H("fall_f"));
        if (kind != x->motion2) {
            x->motion2 = kind;
            x->sf[ULT_SF_M2_FRAME] = x->frame;
            x->m2_rate = -1.0F;
        }
        x->sf[ULT_SF_M2_WEIGHT] = a > 1.0F ? 1.0F : a;
    } else {
        x->motion2 = 0;
        x->sf[ULT_SF_M2_WEIGHT] = 0.0F;
    }
}

// ref: common sub_air_check_fall_common: landing (Landing or LandingLight by
// SPEED_Y_STABLE_FRAME against landing_heavy_frame), then the aerial jump (a jump command with
// jumps left).
// Pit and Dark Pit's air jump is the FLY status (claim ult.pit.fly)
// The air jump is FLY (13) for a fighter whose aerial_type param is FIGHTER_JUMP_AERIAL_TYPE_FLY (2) or _FLY_BUTTON (3): Pit, Dark Pit, Kirby, Meta Knight,
// Jigglypuff, King Dedede, Charizard, Ridley, Banjo & Kazooie. The common sub_transition_group_check_air_jump_aerial reads it (the interpreted Jump / Fall
// mains send these fighters to FLY); the hand port's FLY then asked for JUMP_AERIAL at the next air jump, whose jump_aerial_f / _b they have no clip of
// (the rest pose to the motion's end: the fuzzer's bind_pose JUMP_AERIAL rows, Banjo and Charizard). Claims ult.pit.fly, ult.flier.aerial-type.
bool ult_flier(World *w, Entity *e)
{
    s32 t = (s32)ult_fp(w, e, "aerial_type");
    return t == 2 || t == 3;
}

static bool air_group(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (e->situation == SM_GROUND) {
        s32 heavy = (s32)fp(w, e, "landing_heavy_frame");
        change(e, ult_pickel_landing(w, e, x->speed_y_stable_frame < heavy ? UST_LANDING_LIGHT : UST_LANDING), false);
        return true;
    }
    if (ult_cliff_check(w, e)) return true;   // sub_transition_group_check_air_cliff (ult_cliff.c)
    if (!ult_pickel_restrict(e) && ult_special_group(w, e)) return true;   // sub_transition_group_check_air_special (ult_ft_fox.c)
    if (!ult_pickel_restrict(e) && ult_pickel_attack_start(w, e, true)) return true;   // Steve's neutral and up airs
    // ref: common sub_transition_group_check_air_item_throw: a held item and an air attack command (CAT3's ITEM_LIGHT_THROW_AIR_ALL, ult_cmd.c) make ITEM_THROW, whose
    // interpreted status_ItemThrow picks item_light_throw_air_* from the same flags. For the fliers' FLY (13), the one air status still on the hand port: Kirby's stick up
    // with A out of a flap is item_light_throw_air_hi (pt_kirby_item_hold 654, _flick 650: _hi4), never the up air (tools/item_throw_sweep.py: Kirby, King Dedede,
    // Meta Knight, Jigglypuff, Pit, Dark Pit, Charizard, Ridley, Banjo; claim ult.item.air-throw-press)
    // (the commands stay for the throw's main to read, as the interpreted group's change_status_request leaves them: cleared, every throw was _f)
    if (ult_item_held(w, e) && (ult_cmd_cat(w, e, 2) & 0x1F80u)) {
        change(e, UST_ITEM_THROW, false);
        return true;
    }
    if (!ult_pickel_restrict(e) && ult_air_attack_group(w, e)) return true;   // aerials, the air dodge (frontend play)
    // ref: sub_is_fly_next(STATUS_JUMP_FLAG_FLY_NEXT) / sub_is_fly_next_jump_trigger (metaknight's ATTACK_AIR main, TT_CONT_FLY_NEXT): out of a flap the next one waits for the flap's
    // game script to raise FIGHTER_STATUS_JUMP_FLY_NEXT (0x2100000D; Jigglypuff's at frame 29, Kirby's / Meta Knight's / Dedede's 25, Pit's 30, Charizard's 32) and takes a fresh jump
    // press, not the buffered command: pt_purin_jumpspam, the jump pressed every 3 ticks, flaps at 361, 391, 421 (the press of 387 still buffered at 389 / 390 is not taken), every 8
    // ticks at 661, 693 (the press of 684 is not taken when the flag comes on). The playtest 2026-12-19's "Jigglypuff's jumps can be spammed"; claim ult.flier.fly-next
    bool fly_wait = false;
    if (x->status == UST_FLY && ult_flier(w, e)) {
        bool nx = false;
        (void)ult_wk_get_flag(x, 0x2100000Du, &nx);
        const bool fresh = x->pad.trig_age[2] == 0 || x->pad.trig_age[6] == 0 || (x->pad.flick_dir[1] > 0 && x->pad.flick[1] <= 1);
        fly_wait = !nx || !fresh;
    }
    if (!fly_wait && x->jump_count < x->jump_count_max && (cmd(e, ULT_CMD_JUMP_BUTTON) || cmd(e, ULT_CMD_JUMP)) && !ult_pickel_jump_locked(e)) {
        change(e, ult_flier(w, e) ? UST_FLY : UST_JUMP_AERIAL, true);   // (Pit's and Dark Pit's air jumps are FLY, status 13: sp_pit_air 961; claim ult.pit.fly)
        return true;
    }
    return false;
}

bool ult_air_checks(World *w, Entity *e) { return air_group(w, e); }

// --- Acting out of lag (rule.act.*; the rhythm fight's mode, research/ui/rhythm_fight.md §16, research/rules/knobs.md part 3) ----------------
// Melee's rules (melee_states.c melee_act_cancel) on Ultimate's statuses: each names a frame of a lag status (the status frame) from which a
// NEW input (a button's trigger, or the stick crossing its flick threshold this tick) leaves it through the groups the status's own end
// leads to: Wait's on the ground (sub_wait_ground_check_common: ground_group), Fall's in the air (sub_air_check_fall_common: air_group). That
// is the game's own way out moved earlier: the damage statuses end in Wait or Fall (their CancelModule cancel runs the same groups), a
// landing in Wait. Every rule's default is -1 (the game's own: never), so without the mode's commits nothing changes. Not Ultimate
// behaviour: a mode rule.
static u32 act_rule(s32 s)
{
    if ((s >= UST_DAMAGE && s <= UST_DAMAGE_FALL) || s == 0x1A) return SM_P_RULE_ACT_HITSTUN;   // (DAMAGE .. DAMAGE_FALL, LANDING_DAMAGE_LIGHT)
    if (s >= UST_GUARD_ON && s <= UST_GUARD_DAMAGE) return SM_P_RULE_ACT_SHIELDSTUN;
    if (s >= UST_LANDING && s <= UST_LANDING_FALL_SPECIAL) return SM_P_RULE_ACT_LANDING;      // (LANDING, _LIGHT, _ATTACK_AIR, _FALL_SPECIAL)
    if (s >= UST_ESCAPE && s <= 0x23) return SM_P_RULE_ACT_DODGE;                              // (ESCAPE, _F, _B, _AIR, _AIR_SLIDE)
    if ((s >= 0x50 && s <= 0x5B && s != 0x55 && s != 0x59) || s == 0x67 || s == 0x68) return SM_P_RULE_ACT_GETUP;   // (DOWN .. DOWN_REFLECT_LR but DOWN_EAT and the get-up attack; PASSIVE, PASSIVE_FB)
    if (s == UST_REBOUND_STOP || s == UST_REBOUND) return SM_P_RULE_ACT_REBOUND;
    return SM_P_NONE;
}

// Turbo-always (World.rules.turbo & 4, the rhythm fight's end-lag rule; Melee's melee_turbo_cancel_always): one of the common normals
// (ATTACK .. ATTACK_AIR: the jab to the aerials, the smashes' start and hold) left at any frame for the action a new input asks. Ultimate's
// module has only this bit (no Turbo Mode on a connect).
static bool turbo_always(const World *w, const UltExt *x) { return (w->rules.turbo & 4) && x->status >= UST_ATTACK && x->status <= UST_ATTACK_AIR; }

bool ult_act_window(const World *w, const Entity *e)
{
    const UltExt *x = ult_cext(e);
    if (x->stopped || x->status < 0) return false;
    if (turbo_always(w, x)) return true;
    const u32 sym = act_rule(x->status);
    if (sym == SM_P_NONE) return false;
    f32 v = sm_rule_f(sym, SM_PARAM_GAME_ULTIMATE, (u32)w->tick), c;
    if (sm_param_committed(&w->params, sym, SM_PARAM_GAME_ULTIMATE, &c)) v = c;   // (the World's own edits, so a read outside a tick agrees)
    return v >= 0.0F && x->status_frame >= (u32)(s32)(v + 0.5F);
}

static u32 s_act_cancels;
u32 ult_act_cancels(void) { return s_act_cancels; }

bool ult_act_cancel(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (x->stopped || x->status < 0 || x->next_status >= 0 || (act_rule(x->status) == SM_P_NONE && !turbo_always(w, x))) return false;
    const bool fresh = x->pad.trigger != 0 || x->pad.flick[0] == 0 || x->pad.flick[1] == 0;
    if (!fresh || !ult_act_window(w, e)) return false;
    const bool went = e->situation == SM_GROUND ? ground_group(w, e, 0) : air_group(w, e);
    if (!went || x->next_status < 0 || (x->next_status == x->status && !turbo_always(w, x))) {   // (a status asking for itself: only an attack's restart under Turbo)
        x->next_status = -1;
        return false;
    }
    s_act_cancels++;
    return true;
}

// ref: sv_fighter_util::switch_wait_motion (main+0x227FC80) through common sub_wait_motion: when
// "wait" ends, r = sv_math::rand(state 0) % 100 walks the wait_anim_table's weights. The probe's
// state-0 stream doesn't reproduce the traced choices (claim ult.rng.wait-motion), so a harness
// feeds the choice (oracle point wait_motion: the table index); live play draws it.
// A variant's end (wait_2, wait_3, ...) goes back to "wait" with no draw: the traces never show two variants in a row (Fox 11525
// loop ends of "wait", 5925 variants, every one followed by "wait"; claim ult.rng.wait-after-variant).
// The motion the wait picks next (a draw, or the harness's table index).
u64 ult_wait_pick(World *w, Entity *e)
{
    const UltChar *c = ult_char(w, e);
    s32 idx = -1;
    const UltMotionDef *cur = ult_motion_def(w, e, ult_cext(e)->motion);
    if (!oracle(w, e, "wait_motion", &idx, sizeof idx) && !(cur && cur->kind != H("wait"))) {
        s32 total = 0;
        for (u32 i = 0; i < c->nwait; i++) total += c->wait_anims[i].weight;
        u32 r = rng_gameplay(w, entity_index(w, e), "wait_motion", 0);
        s32 v = total > 0 ? (s32)(r % (u32)total) : 0, acc = 0;
        for (u32 i = 0; i < c->nwait; i++) {
            acc += c->wait_anims[i].weight;
            if (v < acc) { idx = (s32)i; break; }
        }
    }
    return idx >= 0 && (u32)idx < c->nwait ? c->wait_anims[idx].kind : H("wait");
}
static void wait_next_motion(World *w, Entity *e) { ult_change_motion(w, e, ult_wait_pick(w, e), 0.0F, 1.0F); }

// --- status set-up (pre + init) -------------------------------------------------------------------------

static void landing_init(World *w, Entity *e, bool light)
{
    UltExt *x = ult_ext(e);
    ult_change_kinetic(w, e, 16);
    ult_change_motion(w, e, light ? H("landing_light") : H("landing_heavy"), 0.0F, 1.0F);
    // out of an air dodge (sub_landing_uniq_process_init_main_param): the motion over its FLOAT_LANDING_FRAME
    // (sub_calc_landing_motion_rate: (end + 0.01) / frames, claim ult.escape-air.slide), no early cancel
    // (FLAG_DISABLE_LANDING_CANCEL: sf[0] here); a slide's speed goes on along the floor
    if (x->prev_status == UST_ESCAPE_AIR && x->landing_frame > 0.0F) {
        const UltMotionDef *m = ult_motion_def(w, e, x->motion);
        if (m && m->end > 0.0F) x->rate = (m->end + 0.01F) / x->landing_frame;
        x->sf[0] = 1.0F;
        if (x->landing_slide != 0.0F) {
            ult_stop_reset(w, e, 0, x->landing_slide);   // STOP GROUND
            ult_energy_enable(e, ULT_KE_STOP, true);
        }
    }
    x->landing_frame = 0.0F;
    x->landing_slide = 0.0F;
    // ref: common sub_landing_uniq_process_init_main_param: landing with the stick against the
    // facing turns around (TurnModule "landing"), the control energy reset TURN; turn, walk and dash
    // wait for the turn to end
    if (x->pad.stick[0] * lr(e) < 0.0F) {
        e->posture.facing = -e->posture.facing;
        x->turn_frames = 8;   // the TurnModule turn's length (claim ult.landing.turn-frames)
        ult_control_reset(w, e, 10, 0.0F);
    }
    // a fall from Run/Dash/TurnDash lets a held stick dash without a new flick
    if (ult_iflag(x, ULT_IF_RUN_FALL)) {
        ult_sflag_set(x, ULT_SF_RUN_FALL, true);
        ult_iflag_set(x, ULT_IF_RUN_FALL, false);
    }
}

// --- dropping through a platform (Pass) -------------------------------------------------------------------
// si[] slots: FIGHTER_STATUS_SQUAT_WORK_INT_FRAME (the squats), FIGHTER_STATUS_PASS_WORK_INT_FRAME (Pass).
enum { SI_SQUAT_PASS_FRAME = 0, SI_PASS_FRAME = 0 };

// ref: common sub_squat_uniq_process_init_param(SQUAT, SQUAT_WAIT): SquatWait not reached from Squat (a
// landing that crouches at once) turns ENABLE_PASS on; Squat, or a squat with it, starts the pass count at -1
// (none armed). Claim ult.pass.squat.
static void squat_pass_init(Entity *e, s32 status, s32 prev)
{
    UltExt *x = ult_ext(e);
    if (status == UST_SQUAT_WAIT && prev != UST_SQUAT) ult_sflag_set(x, ULT_SF_SQUAT_ENABLE_PASS, true);
    if (status == UST_SQUAT || ult_sflag(x, ULT_SF_SQUAT_ENABLE_PASS)) x->si[SI_SQUAT_PASS_FRAME] = -1;
}

// ref: common sub_squat_uniq_process_main_param(SQUAT): the count runs down to 0 (where the squat's main takes
// Pass); it is armed once, with squat_pass_frame (+ ADD_SQUAT_PASS_FRAME, 0 here), when the stick is down past
// pass_stick_y within pass_flick_y frames of its flick on a drop-through floor (GroundModule::is_passable_ground).
static void squat_pass_exec(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (x->status != UST_SQUAT && !ult_sflag(x, ULT_SF_SQUAT_ENABLE_PASS)) return;
    s32 v = x->si[SI_SQUAT_PASS_FRAME];
    if (v > 0) x->si[SI_SQUAT_PASS_FRAME] = v - 1;
    if (v == -1 && x->pad.stick[1] <= cp(w, e, "pass_stick_y") && (f32)x->pad.flick[1] < cp(w, e, "pass_flick_y") &&
        e->situation == SM_GROUND && (e->coll.floor_flags & SM_SURF_PASS))
        x->si[SI_SQUAT_PASS_FRAME] = (s32)cp(w, e, "squat_pass_frame");
}

// ref: common end_pass_ground and sub_set_pass: off the platform: the flick y is reset, the floor is passed
// (GroundModule::pass_floor: its line is ignored until the body is clear of it, ult_env.c), the situation turns
// to air under MOTION_FALL and the speed y gets pass_speed_y (KineticModule::add_speed, the gravity energy's)
static void end_pass_ground(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    ult_sflag_set(x, ULT_SF_PASS_SET, true);
    ult_change_kinetic(w, e, 20);
    x->pad.flick[1] = 254;
    x->pad.flick_dir[1] = 0;
    if (e->coll.floor_line >= 0) e->coll.ignore_line = e->coll.floor_line;
    ult_set_situation(w, e, SM_AIR);
    x->en[ULT_KE_GRAVITY].speed[1] += cp(w, e, "pass_speed_y");
}

// ref: common status_DashCommon / sub_dash_uniq_process_main_internal: a dash (and a turn dash) opens the CONT_TURN_DASH transition term, closes it once TURN_DASH_FRAME (turn_dash_frame, 5)
// counted down below 0 and opens it again when RETRY_TURN_DASH_FRAME (retry_turn_dash_frame, 13) did: a reversal command takes the term on the status frames up to turn_dash_frame and again
// from retry_turn_dash_frame + 1 (the traces: frame 14 accepted, 13 not; claim ult.dash.turn-window). Counting the status frame, not the mains, keeps the window the same for a dash the
// Wait status starts (its first main is frame 0) and for one a change at the end of a tick starts (its first main is frame 1).
// The uniq process also forbids the dash-to-run term for the rest of the status once the stick (times the facing) has been under 0.5 on a main (SI_TD_NORUN; the traces' dash dance that
// turns the stick back inside the dash stays a dash; claim ult.dash.no-run).
enum { SI_TD_NORUN = 3 };
static void dash_window_init(World *w, Entity *e)
{
    (void)w;
    ult_ext(e)->si[SI_TD_NORUN] = 0;
}

static bool dash_turn_open(World *w, Entity *e)
{
    f32 f = (f32)ult_ext(e)->status_frame;
    return !(f > cp(w, e, "turn_dash_frame") && f <= cp(w, e, "retry_turn_dash_frame"));
}

static void dash_window_main(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (x->pad.stick[0] * (f32)e->posture.facing < ult_cp_hash(w, e, 0x206138766cull)) x->si[SI_TD_NORUN] = 1;
}

// The Spin Charge's rotation speed brakes by special_lw_rot_brake in the tick after the status's main (the main executable's per-frame code; claim ult.sonic.spincharge)
void ult_sonic_spin_charge_tick(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (x->status != 496 || x->stopped || strcmp(ult_char(w, e)->base.name, "sonic")) return;
    f32 rot = 0.0F;
    if (!ult_wk_get_float(x, 0x1000008u, &rot)) return;
    rot -= ult_vl(w, e, "param_special_lw", "special_lw_rot_brake");
    (void)ult_wk_set_float(x, 0x1000008u, rot < 0.0F ? 0.0F : rot);
    (void)ult_wk_set_float(x, 0x1000007u, rot < 0.0F ? 0.0F : rot);   // (FLOAT_HOLD_FRAME, which the dash keeps, carries it to the release)
    // the spin's motion plays at special_lw_motion_rate_min_mul + (max_mul - min_mul) x rot / special_lw_rot_speed_max (1.389 at the start's 25 less one brake, 1.353 a tick later: sp_sonic_charge_hit 312 .. 317)
    f32 mn = ult_vl(w, e, "param_special_lw", "special_lw_motion_rate_min_mul"), mx = ult_vl(w, e, "param_special_lw", "special_lw_motion_rate_max_mul");
    x->rate = mn + (mx - mn) * (rot < 0.0F ? 0.0F : rot) / ult_vl(w, e, "param_special_lw", "special_lw_rot_speed_max");
}

void ult_status_enter(World *w, Entity *e, s32 status)
{
    UltExt *x = ult_ext(e);
    s32 prev = x->prev_status;
    if (status == UST_REBIRTH && ult_lua_common_has(w, e, status)) ult_rebirth_prepare(w, e);
    if (status == UST_ENTRY) ult_article_entry(w, e);   // (the weapons the entrance makes: Inkling's squid)
    ult_article_squid_status(w, e, status);   // (Inkling's squid goes with a status it is not kept through; claim ult.r7.inkling-squid)
    if ((status == 476 || status == 481 || status == 482) && !strcmp(ult_char(w, e)->base.name, "sonic")) ult_sonic_homing_enter(w, e, status);   // (the Homing Attack's target search, 50h)
    if (status == 496 && !strcmp(ult_char(w, e)->base.name, "sonic")) {
        // ref: lua2cpp_sonic SPECIAL_LW_HOLD (the Spin Charge): the main executable's code gives the rotation speed (work float 0x1000008) param_special_lw special_lw_start_rot_speed and brakes it by
        // special_lw_rot_brake a tick after the status's main (ult_sonic_spin_charge_tick); the loop ends the charge once it is under special_lw_end_rot_speed (sp_sonic_charge_hit 336: 25 - 0.8 x 24 < 6; claim ult.sonic.spincharge)
        (void)ult_wk_set_float(ult_ext(e), 0x1000008u, ult_vl(w, e, "param_special_lw", "special_lw_start_rot_speed"));
    }
    if (status == 0x1EA && !strcmp(ult_char(w, e)->base.name, "sonic") && ult_ext(e)->prev_status == 496) {
        // the Spin Charge's release: a dash from the floor with no hop, at a speed that follows the rotation speed (2.9945755 at the start's 25: sp_sonic_charge_short 313; scaled by the rotation speed, the only
        // point recorded: claim ult.sonic.spincharge)
        UltExt *sx = ult_ext(e);
        f32 rot = 0.0F, st = ult_vl(w, e, "param_special_lw", "special_lw_start_rot_speed");
        (void)ult_wk_get_float(sx, 0x1000007u, &rot);   // (the float the dash keeps from the charge: ult_sonic_spin_charge_tick copies the rotation speed into it)
        rot += ult_vl(w, e, "param_special_lw", "special_lw_rot_brake");   // (the release in the charge's second frame is the full 25: the speed follows the rotation speed before the tick's brake)
        (void)ult_wk_set_flag(sx, 0x2100000Cu, true);
        (void)ult_wk_set_float(sx, 0x1000008u, 2.9945755F * rot / st);
        (void)ult_wk_set_float(sx, 0x1000009u, 0.8F * 2.9945755F * rot / st);
        (void)ult_wk_set_int(sx, 0x11000007u, (s32)(0.8F * ult_vl(w, e, "param_special_s", "special_s_dash_contine_frame")));
    } else
    if (status == 0x1EA && !strcmp(ult_char(w, e)->base.name, "sonic")) {
        // ref: lua2cpp_sonic SPECIAL_S_DASH main reads work the main executable's code sets before it (claim ult.sonic.spindash-speed): the hop flag (a dash out of the floor hops), the two speeds from the
        // charge (the hold's float 0x1000007, kept across the change) and the count the dash runs for
        UltExt *sx = ult_ext(e);
        f32 hold = 0.0F;
        (void)ult_wk_get_float(sx, 0x1000007u, &hold);
        f32 base = ult_vl(w, e, "param_special_s", "special_s_dash_speed") + ult_vl(w, e, "param_special_s", "special_s_dash_speed_hold_mul") * hold;
        (void)ult_wk_set_float(sx, 0x1000009u, base * ult_vl(w, e, "param_special_s", "special_s_dash_air_speed_mul"));
        (void)ult_wk_set_float(sx, 0x1000008u, base + 0.3968183F);   // (the floor's extra: sp_sonic_spindash_tap 349 / sp_sonic_spindash_air 363, unfound)
        (void)ult_wk_set_int(sx, 0x11000007u, (s32)(0.8F * ult_vl(w, e, "param_special_s", "special_s_dash_contine_frame")));
        if (e->situation == SM_GROUND) (void)ult_wk_set_flag(sx, 0x21000011u, true);
    }
    // Min Min's attack pre (jab, tilt, smash, aerial) interrupts into ATTACK_WAIT before the common status ever runs: its init and main are not run (claim ult.tantan.attack-interrupt)
    if (x->next_interrupt && x->next_status >= 0 && status < UST_SPECIAL_N && !strcmp(ult_char(w, e)->base.name, "tantan")) return;
    // A LANDING / LANDING_LIGHT whose pre interrupted (Bayonetta's after After Burner Kick or Witch Twist: IW_FLOAT_SPECIAL_LANDING_FRAME > 0 hands over to LANDING_FALL_SPECIAL) never begins
    // either: its init cleared the landing lag and its main took a side special pressed in the air into Heel Slide on the landing tick (sp_bayonetta_pt_abk2 453: the game lands into
    // LANDING_FALL_SPECIAL; claim ult.bayonetta.landing-interrupt)
    if (x->next_interrupt && x->next_status >= 0 && (status == UST_LANDING || status == UST_LANDING_LIGHT)) return;
    // Kazuya's TURN_DASH pre (opponent in front, not from a TURN) interrupts into DASH_BACK before the common init turns him round (the facing is kept, sp_demon_w37_4n4 384; claim ult.demon.walk-back-dash)
    // (its TURN pre does the same into WALK_BACK, and the facing is kept too: a jab cancelled by the stick flicked back with no dash alive, sp_demon_w41d_turn_394 403; claim ult.demon.turn-interrupt)
    // Terry's TURN / TURN_DASH pre are the same (lua2cpp_dolly @28e20 / @28fd0): without this his TURN's init reversed the facing before the pre's WALK_BACK, the walk back then faced away from the
    // opponent, TURN_AUTO turned him round and the stick held back started TURN again: a loop of three statuses a tick, stuck in place (the player's terry-fox notes 2 / 3; claim ult.dolly.turn-interrupt)
    if (x->next_interrupt && x->next_status >= 0 && (status == UST_TURN_DASH || status == UST_TURN) &&
        (!strcmp(ult_char(w, e)->base.name, "demon") || !strcmp(ult_char(w, e)->base.name, "dolly") || (status == UST_TURN_DASH && (!strcmp(ult_char(w, e)->base.name, "ryu") || !strcmp(ult_char(w, e)->base.name, "ken"))))) return;
    if (status == 484 && ult_spcmd_turn_auto_enter(w, e, status)) return;   // (Ryu's / Ken's TURN_AUTO, 51c)
    if (ult_lua_common_has(w, e, status) && ult_lua_enter(w, e, status)) {   // lua2cpp_common's own status
        ult_guard_engine_enter(w, e, status);
        ult_cliff_lua_entered(w, e, status);
        return;
    }
    // ref: FighterSpecializer_Jack::check_doyle_summon_dispatch answers 481; Joker's status is the game's native one: no energies (type 54), the motion `summon` (claim ult.jack.summon-status);
    // every fighter numbers its own statuses from 0x1E0, so only his
    if (status == ULT_ST_JACK_SUMMON && !strcmp(ult_char(w, e)->base.name, "jack")) {
        ult_change_kinetic(w, e, 54);
        ult_change_motion(w, e, H("summon"), 0.0F, 1.0F);
    } else switch (status) {
    case UST_DEMO:
        ult_change_kinetic(w, e, 54);
        x->motion = -1;
        break;
    case ULT_ST_TRAMP_HOLD:   // Pac-Man's trampoline, third contact: four records of a motion with the motion energy alone (claim ult.pacman.trampoline-third; sp_pacman_uphit_r 581 .. 584)
        ult_change_kinetic(w, e, 54);
        {   // (the motion is the fighter's own: Pac-Man's 0x144e8c9463, Fox's 0x9e9259b47 in sp_pacman_uphit 521; others fall back to a plain fall)
            u64 mo = 0x144e8c9463ull;
            if (ult_motion_index(ult_char(w, e), mo) < 0) mo = 0x9e9259b47ull;
            if (ult_motion_index(ult_char(w, e), mo) < 0) mo = H("fall");
            ult_change_motion(w, e, mo, 0.0F, 1.0F);
        }
        x->sit_none = 4;   // (the trace's situation 4 over 581 .. 584; sit_none 4 prints as 4, any other value as 5)
        break;
    case ULT_ST_SPRING_JUMP:   // ref: common GIMMICK_SPRING_JUMP (native; claim ult.spring.jump): the jump's energies from rest (the spring sets the speed), the motion jump_f
        ult_change_kinetic(w, e, 1);
        ult_change_motion(w, e, x->pad.stick[0] * -lr(e) >= cp(w, e, "jump_neutral_x") ? H("jump_b") : H("jump_f"), 0.0F, 1.0F);   // (the stick back: jump_b, sp_rockman_coil 409)
        break;
    case UST_ENTRY:
        ult_set_situation(w, e, SM_GROUND);
        ult_change_kinetic(w, e, 54);
        {
            u64 mo = e->posture.facing < 0 ? H(ult_is_nana(w, e) ? "entry_l_nana" : "entry_l") : H(ult_is_nana(w, e) ? "entry_r_nana" : "entry_r");
            // (Giga Bowser has entry_r only: the game plays it whichever way he faces, claim ult.entry.one-motion)
            if (ult_motion_index(ult_char(w, e), mo) < 0) mo = H("entry_r");
            ult_change_motion(w, e, mo, 0.0F, 1.0F);
        }
        break;
    case UST_WAIT:
        ult_change_kinetic(w, e, 16);
        ult_change_motion(w, e, H("wait"), 0.0F, 1.0F);
        break;
    case UST_APPEAL: {
        if (!x->appeal) x->appeal = (u8)appeal_kind(x);   // (asked by the lifted ground group from the CAT2 appeal flags: the kind from the same press; claim ult.lua.appeal-cat2)
        u64 m = appeal_motion(w, e, x->appeal);
        ult_change_kinetic(w, e, 16);
        ult_change_motion(w, e, m ? m : H("wait"), 0.0F, 1.0F);
        x->appeal = 0;
        break;
    }
    case UST_ITEM_THROW: {
        u32 k = x->appeal >= 1 && x->appeal <= 8 ? x->appeal : (u32)item_throw_kind(w, e);
        if (k < 1 || k > 8) k = 1;
        ult_change_kinetic(w, e, 16);
        // Robin's WAIT sends a spent tome here (THROWAWAY_TABLE): the book in his hand, thrown away by item_light_throw_drop (sp_reflet_pt_bookthrow 804; ult_article_throwaway.inc)
        if (ult_reflet_book_have(w, e)) ult_change_motion(w, e, H("item_light_throw_drop"), 0.0F, 1.0F);
        else ult_change_motion(w, e, H(kItemThrow[k - 1]), 0.0F, 1.0F);
        x->appeal = 0;
        break;
    }
    case UST_WALK:
        ult_change_kinetic(w, e, 15);
        walk_init(w, e);
        break;
    case UST_TURN:
        // ref: common sub_turn_uniq_process_init: the facing reverses at once
        e->posture.facing = -e->posture.facing;
        ult_change_kinetic(w, e, 56);
        ult_change_motion(w, e, H("turn"), 0.0F, 1.0F);
        break;
    case UST_DASH:
        ult_change_kinetic(w, e, 29);
        ult_change_motion(w, e, H("dash"), 0.0F, 1.0F);
        dash_window_init(w, e);
        break;
    case UST_TURN_DASH:
        e->posture.facing = -e->posture.facing;
        ult_change_kinetic(w, e, 16);
        ult_change_motion(w, e, H("turn_dash"), 0.0F, 1.0F);
        dash_window_init(w, e);
        break;
    case UST_RUN:
        ult_change_kinetic(w, e, 53);   // pre: UNIQ; the uniq init switches to MOTION_LOOP
        run_init(w, e);
        break;
    case UST_RUN_BRAKE: {
        bool left = motion_is(w, e, "run") && run_left_foot(w, e);
        ult_change_kinetic(w, e, 7);
        const char *brake = left ? "run_brake_l" : "run_brake_r";
        if (!ult_has_motion(w, e, brake)) brake = "run_brake";   // one brake for either foot (Inkling; frontend play)
        ult_change_motion(w, e, H(brake), 0.0F, 1.0F);
        x->jostle_rate = 1.0F;
        break;
    }
    case UST_JUMP_SQUAT: {
        // ref: common status_JumpSquat_common: a button jump unless a stick jump handed its command
        // life over (and the stick flicked up); the stick's flick y is reset
        ult_sflag_set(x, ULT_SF_0C, x->stick_jump_life == 0 || x->pad.flick_dir[1] <= 0);   // JUMP_FLAG_BUTTON
        x->stick_jump_life = 0;
        x->pad.flick[1] = 254;
        x->pad.flick_dir[1] = 0;
        // ref: common sub_jump_squat_uniq_process_init_param: the motion lasts jump_squat_frame frames
        ult_change_kinetic(w, e, 16);
        const UltMotionDef *m = ult_motion_def(w, e, ult_motion_index(ult_char(w, e), H("jump_squat")));
        f32 n = fp(w, e, "jump_squat_frame");
        f32 rate = m && n > 0.0F ? m->end / n : 1.0F;
        if (rate < 1.0F) rate += 0.001F;
        ult_change_motion(w, e, H("jump_squat"), 0.0F, rate);
        break;
    }
    case UST_JUMP: {
        // pre: UNIQ (JumpSquat's exec already set the JUMP energies up); out of Fall the JUMP type shows
        if (prev != UST_FALL) ult_change_kinetic(w, e, 53);
        bool back = x->pad.stick[0] * -lr(e) >= cp(w, e, "jump_neutral_x");
        bool mini = ult_sflag(x, ULT_SF_JUMP_MINI);
        ult_change_motion(w, e, back ? (mini ? H("jump_b_mini") : H("jump_b")) : (mini ? H("jump_f_mini") : H("jump_f")),
                          0.0F, 1.0F);
        break;
    }
    case UST_FLY: {
        // Pit / Dark Pit (jump_count_max 4): the aerial jump is FLY, kinetic type 3 (the JUMP_AERIAL energies), the motion jump_aerial_f<N> of the Nth air jump (f1 .. f3; claim ult.pit.fly)
        x->jump_count++;
        ult_change_kinetic(w, e, 3);
        // (the Nth air jump's jump_aerial_f<N>: each flier has jump_count_max - 1 of them, Kirby f1 .. f5)
        s32 n = x->jump_count - 1;
        char mn[24];
        do snprintf(mn, sizeof mn, "jump_aerial_f%d", (int)(n < 1 ? 1 : n));
        while (n-- > 1 && !ult_has_motion(w, e, mn));
        ult_change_motion(w, e, H(mn), 0.0F, 1.0F);
        break;
    }
    case UST_JUMP_AERIAL: {
        ult_change_kinetic(w, e, 2);
        x->jump_count++;
        bool back = x->pad.stick[0] * -lr(e) >= cp(w, e, "jump_neutral_x");
        ult_change_motion(w, e, back ? H("jump_aerial_b") : H("jump_aerial_f"), 0.0F, 1.0F);
        break;
    }
    case UST_FALL: {
        // ref: common status_FallSub_param: out of Run/Dash/TurnDash the run_fall motion, _l when the
        // run's frame (0 out of a dash) is in the first run_left window (RUN_FALL set); out of Walk
        // walk_fall
        bool from_run = prev == UST_RUN || prev == UST_DASH || prev == UST_TURN_DASH;
        f32 rf = prev == UST_RUN ? x->frame : 0.0F;
        bool left = in_window(ult_pm(w, e, "run_left_start_frame"), ult_pm(w, e, "run_left_end_frame"), rf);
        // ref: lua2cpp_pickel FALL pre 0x8b160 / main 0x755c0 (fn_6f790): out of Steve's air Create Block (N3_FALL, our SPECIAL_N) the fall keeps the cast's kinetic type (11) and
        // its fall motion's frame (sp_pickel_steve_blocklimit_bottom 481 .. 568; claim ult.pickel.block-fall-end)
        if (prev == UST_SPECIAL_N && e->situation != SM_GROUND && ult_pickel_is(w, e)) {
            ult_sflag_set(x, ULT_SF_FALL_FROM_GROUND, false);
            break;
        }
        ult_change_kinetic(w, e, 20);
        ult_sflag_set(x, ULT_SF_FALL_FROM_GROUND, x->air_frame == 0 && e->situation != SM_LEDGE && prev != UST_RUN_BRAKE);   // (a run brake that leaves the floor is no ground jump: the init's previous-status list is WALK, RUN, DASH .. only; sp_pickel_steve_blockedge 701, claim ult.run-brake.edge-stop)
        if (from_run) {
            ult_iflag_set(x, ULT_IF_RUN_FALL, true);
            ult_change_motion(w, e, left ? H("run_fall_l") : H("run_fall_r"), 0.0F, 1.0F);
        } else if (prev == UST_WALK) {
            ult_change_motion(w, e, H("walk_fall_r"), 0.0F, 1.0F);
        } else {
            ult_change_motion(w, e, H("fall"), 0.0F, 1.0F);
        }
        break;
    }
    case UST_FALL_AERIAL:
        ult_change_kinetic(w, e, 20);
        ult_change_motion(w, e, H("fall_aerial"), 0.0F, 1.0F);
        break;
    case UST_LANDING: landing_init(w, e, false); break;
    case UST_LANDING_LIGHT: landing_init(w, e, true); break;
    case UST_SQUAT:
        ult_change_kinetic(w, e, 16);
        ult_change_motion(w, e, H("squat"), 0.0F, 1.0F);
        squat_pass_init(e, status, prev);
        break;
    case UST_SQUAT_WAIT:
        // keeps the squat motion until it ends (then squat_wait)
        ult_change_kinetic(w, e, 16);
        if (!motion_is(w, e, "squat")) ult_change_motion(w, e, H("squat_wait"), 0.0F, 1.0F);
        squat_pass_init(e, status, prev);
        break;
    case UST_PASS:
        // ref: common status_pre_Pass (ground, kinetic UNIQ, correct KEEP), status_Pass_common (the pass motion),
        // sub_uniq_process_Pass_init: pass_to_ground_attack_frame frames on the platform first
        ult_change_kinetic(w, e, 53);
        ult_change_motion(w, e, H("pass"), 0.0F, 1.0F);
        x->si[SI_PASS_FRAME] = (s32)cp(w, e, "pass_to_ground_attack_frame");
        break;
    case UST_SQUAT_RV:
        ult_change_kinetic(w, e, 16);
        ult_change_motion(w, e, H("squat_rv"), 0.0F, 1.0F);
        break;
    case UST_OTTOTTO:
        ult_change_kinetic(w, e, 55);
        ult_change_motion(w, e, H("ottotto"), 0.0F, 1.0F);
        break;
    case UST_OTTOTTO_WAIT:
        ult_change_kinetic(w, e, 55);
        ult_change_motion(w, e, H("ottotto_wait"), 0.0F, 1.0F);
        break;
    default:
        if (ult_attack_enter(w, e, status) || ult_hs_enter(w, e, status) || ult_cliff_enter(w, e, status) ||
            ult_special_enter(w, e, status))
            break;
        if (sim_warn_once(w, ULT_WARN_STATUS | (u32)status))
            fprintf(stderr, "ultimate: status %d (%s) not implemented\n", status, ult_status_name(status) ? ult_status_name(status) : "?");
        break;
    }
}

void ult_status_exit(World *w, Entity *e, s32 status, s32 next)
{
    if (ult_lua_common_has(w, e, status) && !ult_lua_has(w, e, status)) ult_lua_exit(w, e, status, next);   // (a status both tables hold is exited once, by the special exit: Ryu's Dash end multiplied the speed by 0.67 twice, sp_ryu_cmd 347; claim ult.lua.exit-once)
    // ref: common sub_dash_uniq_process_exit_common: leaving a dash on the ground for anything but a dash attack, a jump, a smash start or the side special, the control energy's speed is
    // multiplied by dash_end_speed_mul (0.67): a dash dance's reversal carries two thirds of the old speed (claim ult.dash.end-speed-mul). The interpreted status (ULT_LUA) runs the same line itself.
    if ((status == UST_DASH || status == UST_TURN_DASH) && !ult_lua_common_has(w, e, status) && e->situation == SM_GROUND &&
        next != UST_RUN && next != UST_ATTACK_DASH && next != UST_JUMP_SQUAT && next != UST_ATTACK_S4_START && next != UST_SPECIAL_S && next != UST_ATTACK_HI4_START)
        ult_ext(e)->en[ULT_KE_CONTROL].speed[0] *= ult_cp(w, e, "dash_end_speed_mul");
    ult_hs_exit(w, e, status, next);
    ult_cliff_exit(w, e, status, next);
    ult_special_exit(w, e, status, next);
    ult_pickel_status_change(w, e, next);
    // the attenuation belongs to walking and running (Run -> RunBrake shows it back at 1)
    if (status == UST_WALK || status == UST_RUN) ult_ext(e)->jostle_rate = 1.0F;
}

// --- exec (the uniq processes) ---------------------------------------------------------------------------

// ref: common uniq_process_JumpSquat_exec_status_param / sub_jump_squat_uniq_check_sub
static void jump_squat_exec(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    // the short hop: a button jump released or the two jump buttons pressed together (is_jump_mini_button, claim ult.jump.mini-button), or a stick jump below jump_neutral_y
    if (ult_sflag(x, ULT_SF_0C) ? (!(x->pad.button & 0x4) || (x->pad.jump_mini)) : x->pad.stick[1] < cp(w, e, "jump_neutral_y"))
        ult_sflag_set(x, ULT_SF_JUMP_MINI, true);
    const UltMotionDef *m = cur_motion(w, e);
    if (m && m->end <= x->frame + x->rate * ult_brave_slow_mag(w, e)) {
        ult_set_situation(w, e, SM_AIR);
        ult_change_kinetic(w, e, 1);   // JUMP
        ult_change_status(w, e, UST_JUMP);
    }
}

#define ULT_BELAY_TURN_FRAME 11u
void ult_status_exec(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (x->turn_frames > 0) x->turn_frames--;
    // the climbers' air Belay started with the stick held against the facing turns round at its 11th frame (sp_popo_belay_ledge 407, sp_popo_belay_cliff_hi 354, _far 358:
    // the stick at -1 from before the start; the native is not read; the threshold is taken to be param_special_hi start_turn_cont_x, 0.3; claim ult.popo.belay-turn)
    if (x->status == 478 && x->status_frame == ULT_BELAY_TURN_FRAME && e->situation == SM_AIR && x->pad.stick[0] * e->posture.facing <= -ult_vl(w, e, "param_special_hi", "start_turn_cont_x") &&
        (!strcmp(ult_char(w, e)->base.name, "popo") || !strcmp(ult_char(w, e)->base.name, "nana")))
        e->posture.facing = -e->posture.facing;
    if (x->turn_frames == 4 && x->status == UST_ATTACK_LW4 && ult_is_nana(w, e)) {   // (the climbers' partner turn, start_partner_turn: the lr becomes Popo's past the half of the nine-frame turn, on the fifth record: sp_popo_dsmash 395 / 555; claim ult.nana.dsmash-turn)
        bool on = false;
        (void)ult_wk_get_flag(x, 0x21000022u, &on);
        Entity *o = on ? ult_nana_partner(w, e) : NULL;
        if (o) e->posture.facing = o->posture.facing;
    }
    // the tick a hit stop ends in Yoshi's ground Egg Roll runs no exec: the hitboxes keep their power and the egg's angle none of the step (sp_yoshi_ground 564: power 11.3118 held, the angle
    // moves once more at 565; claim ult.yoshi.roll-hit)
    if (x->stop_resume && x->own_f0 > 1 && x->status == 0x1E3 && x->kinetic_type == 0x64 && !strcmp(ult_char(w, e)->base.name, "yoshi")) return;
    // Jigglypuff's Pound in the air: the exec of the stop's first tick (ult_kinetics_no_stop) takes the step; the tick the stop ends runs none (sp_purin_pound_air 345 / 357; claim ult.purin.pound-air-stop)
    if (x->stop_resume && x->own_f0 > 1 && x->status == 477 && e->situation == SM_AIR && !strcmp(ult_char(w, e)->base.name, "purin")) return;
    if (x->status >= UST_SPECIAL_N && x->status < 0x300) ult_special_xlu(w, e);
    else if (x->status >= UST_ATTACK && x->status <= UST_ATTACK_AIR) ult_special_xlu(w, e);   // (a normal whose motion list carries an intangible window: Wii Fit's up smash, 466 .. 484 of sp_wiifit_nrm_usmash_dsmash_ftilt; claim ult.w50e.attack-xlu)
    s32 st0 = x->status;
    ult_pickel_tick(w, e);   // Steve's specials riding on the movement statuses (ult_ft_pickel.c)
    if (x->status != st0) return;   // (it changed the status: its set-up ran)
    if (x->status == 0xF4) ult_yoshi_egg_mash(w, e);   // (Egg Lay's egg: the mash comes before the exec reads the clatter, claim ult.yoshi.egg-clatter)
    if (ult_lua_common_has(w, e, x->status) && ult_lua_exec(w, e)) {
        if (x->status == UST_GUARD_DAMAGE) ult_hs_exec(w, e);   // (the shield's radius from its health: ShieldModule's C++)
        if (x->status == UST_GUARD_ON || x->status == UST_GUARD) {   // (the interpreted guard's MIN_FRAME counts down a tick: the C++ does it; the hand port's si[0] does in guard_exec; sp_samusd_store 478 -> 481 leaves the guard a tick after the release; claim ult.guard.min-frame-lua)
            s32 mf;
            if (ult_wk_get_int(x, 0x11000005u, &mf) && mf > 0) (void)ult_wk_set_int(x, 0x11000005u, mf - 1);
        }
        ult_guard_engine(w, e);
        ult_dodge_engine(w, e);
        return;
    }
    switch (x->status) {
    case UST_WALK: walk_exec(w, e); break;
    case UST_RUN: run_exec(w, e); break;
    case UST_RUN_BRAKE: run_brake_exec(w, e); break;
    case UST_JUMP_SQUAT: jump_squat_exec(w, e); break;
    case UST_SQUAT: case UST_SQUAT_WAIT:
        squat_pass_exec(w, e);
        if (!ult_attack_exec(w, e) && !ult_cliff_exec(w, e) && !ult_special_exec(w, e)) ult_hs_exec(w, e);
        break;
    case UST_PASS:   // ref: common sub_uniq_process_Pass_exec_status
        if (x->si[SI_PASS_FRAME] > 0) x->si[SI_PASS_FRAME]--;
        break;
    default:
        if (!ult_attack_exec(w, e) && !ult_cliff_exec(w, e) && !ult_special_exec(w, e)) ult_hs_exec(w, e);
        break;
    }
}

// --- main (transitions) -----------------------------------------------------------------------------------

// The Ice Climbers' mirrored turns (lua2cpp_popo TURN / TURN_DASH / TURN_RUN / ESCAPE_F main loops; claim ult.popo.flip-motion): a game script of the status raises
// FIGHTER_POPO_STATUS_<status>_FLAG_REVERSE_FLIP_STATUS (TURN_DASH's at frame 5) and the loop's next run turns the model over (MotionModule::set_flip) and changes to the "_l" motion
// from the same frame at the same rate (sp_popo_move 345: turn_dash -> turn_dash_l)
static void ic_flip_status(World *w, Entity *e)
{
    static const struct { s32 status; const char *flag; const char *motion; } kTab[] = {
        { UST_TURN, "FIGHTER_POPO_STATUS_TURN_FLAG_REVERSE_FLIP_STATUS", "turn_l" },
        { UST_TURN_DASH, "FIGHTER_POPO_STATUS_DASH_FLAG_REVERSE_FLIP_STATUS", "turn_dash_l" },
        { UST_TURN_RUN, "FIGHTER_POPO_STATUS_TURN_RUN_FLAG_REVERSE_FLIP_STATUS", "turn_run_l" },
        { UST_ESCAPE_F, "FIGHTER_POPO_STATUS_ESCAPE_FLAG_REVERSE_FLIP_STATUS", "escape_f_l" },
    };
    UltExt *x = ult_ext(e);
    const char *n = ult_char(w, e)->base.name;
    if (strcmp(n, "popo")) return;   // (fn_c300 acts for KIND_POPO only: Nana does not turn her model over)
    for (u32 i = 0; i < sizeof kTab / sizeof kTab[0]; i++) {
        if (x->status != kTab[i].status) continue;
        bool ok, on = false;
        u32 id = ult_lua_cval(kTab[i].flag, &ok);
        if (!ok || !ult_wk_get_flag(x, id, &on) || !on) return;
        (void)ult_wk_set_flag(x, id, false);
        // (change_motion_inherit_frame_keep_rate: the frame, the rate and the scripts' clocks go on -- the status' script does not run its earlier commands again; only the motion kind changes)
        s32 idx = ult_motion_index(ult_char(w, e), H(kTab[i].motion));
        // (the root motion goes on from the new clip's own Trans offset at that frame, as ult_change_motion rebases it: kept from the old clip, the next step was the difference of the two
        // clips' offsets, the whole roll again -- Popo's forward roll jumped 65 units at its frame 20, PB-W-I2)
        if (idx >= 0) x->motion = idx, x->trans = ult_trans_at(w, e, idx, x->frame);
        return;
    }
}

static bool wait_group_spcmd(World *w, Entity *e) { return ground_group(w, e, 0) || ground_ottotto(w, e); }

void ult_status_main(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    ic_flip_status(w, e);
    ult_ryu_exec(w, e);   // (Ryu / Ken: the C++ per-frame hook after the motion and the energies stepped: the light / strong branch and the near-opponent flag, ult_ft_ryu.c)
    f32 s = x->pad.stick[0] * lr(e);
    bool air = e->situation == SM_AIR;
    if (ult_lua_common_has(w, e, x->status)) {
        ult_dodge_engine_main(w, e);
        if (x->status == UST_GUARD_OFF && x->next_status < 0 && !air && x->status_frame > 0) {   // (the shield drop: the engine's cancel checks come before the lifted main's, which a released button blinds to a buffered dodge and which takes a held stick down for a squat; claim ult.input.dodge-cancel)
            bool handled;
            if (ult_dodge_cancel_checks(w, e, &handled)) { (void)ult_wk_set_int(x, 0x10000092u, 0); return; }   // (0x10000092: the shield's re-entry lock the lifted cancel clears)
        }
        if (x->status == UST_STANDBY) ult_cliff_main(w, e);   // (the revival request is the fighter manager's, not the status's: dead_rebirth_wait_frame, then Rebirth)
        s32 st_main = x->status, sf_main = x->status_frame;
        if (ult_lay_down_main(w, e)) return;
        if (ult_wall_main(w, e)) return;   // (the cling's flick away: WALL_JUMP ahead of the lua main, ult_wall.c)
        if (ult_lua_main(w, e)) {
            ult_tether_main(w, e);   // (the air tether's article stand-in: REACH -> HANG, the rewind's end; ult_cliff.c)
            ult_edge_fair_wall(w, e);   // (Sephiroth's forward air into the stage's side, ult_edge_wall.c)
            // ref: sub_turn_uniq_process_main counts STATUS_TURN_WORK_FLOAT_TURN_FRAME (turn_frame = 1) and sets STATUS_TURN_FLAG_TURN once it is out; a turn that goes on into TURN_DASH on its
            // second tick reverses the facing back in sub_exit_Turn only with that flag set, and the game does (mv_run_mario 1024: the dash faces the stick): the turn's uniq process has run once already
            // in the tick the status began (claim ult.turn.first-uniq)
            if (st_main == UST_TURN && sf_main == 0 && x->status == UST_TURN) (void)ult_lua_exec(w, e);
            // the taunts: the lifted ground group takes the CAT2 appeal flags itself (claim ult.lua.appeal-cat2); a Wait / Walk that asked for nothing else still takes a buffered D-pad press here (appeal_check, the fallback of before)
            if ((x->status == UST_WAIT || x->status == UST_WALK) && x->next_status < 0 && !air) appeal_check(w, e);
            if (x->status == UST_WAIT && x->next_status < 0 && !air && !x->next_interrupt) (void)ult_spcmd_turn_auto_wait(w, e);   // (Ryu / Ken turn to a fighter behind them, 51c)
            else if (!air) ult_spcmd_opponent_refresh(w, e);   // (Kazuya / Terry: the opponent side kept fresh in every status, not only Wait)
            if (x->status == UST_RUN_BRAKE && x->next_status >= 0) ult_spcmd_run_brake_attack(w, e);   // (Kazuya's forward tilt / smash out of the run brake, 51c)
            (void)ult_dodge_attack_cancel(w, e);   // (the spot dodge's attack frame, ult_attack.c)
            return;
        }
    }
    if (x->status == 484 && ult_spcmd_turn_auto_main(w, e, wait_group_spcmd)) return;   // (Ryu's / Ken's TURN_AUTO, 51c)
    switch (x->status) {
    case UST_ENTRY:
        if (x->motion_ended) change(e, UST_WAIT, false);
        break;
    case UST_APPEAL:   // the taunt: to its end (ult_status.c appeal_check)
        // ref: lua2cpp_common status_Appeal_Main: once CancelModule is enabled (the motion's cancel frame) the Wait's ground checks run (sub_wait_ground_check_common: another
        // taunt, an attack, a walk ...). Cloud's down taunt pressed at his up taunt's frame 90 starts at once in the game (sp_cloud_moves_fx 1321); ours waited for the
        // motion's end and lost the press (PB-E2-CL, claim ult.status.appeal-cancel; Lucario's side taunt at his down taunt's frame 90 the same, sp_lucario_moves_fx 1331, PB-X-ULTSIM)
        if (!air && ult_cancel_enabled(w, e) && ground_group(w, e, 0)) break;
        if (air) { change(e, UST_FALL, false); break; }
        if (x->motion_ended) change(e, UST_WAIT, false);
        break;
    case UST_ITEM_THROW:   // the throw: to its end (the motion's script lets the item go)
        if (air) { change(e, UST_FALL, false); break; }
        if (x->motion_ended) change(e, UST_WAIT, false);
        break;
    case UST_WAIT:   // ref: common status_Wait_Main, sub_wait_common_Main
        if (air) { change(e, UST_FALL, false); break; }
        if (ground_group(w, e, 0)) break;
        if (ground_ottotto(w, e)) break;
        if (x->motion_ended && motion_is(w, e, "wait")) wait_next_motion(w, e);
        else if (x->motion_ended) ult_change_motion(w, e, H("wait"), 0.0F, 1.0F);
        break;
    case UST_WALK:   // ref: common status_Walk_Main_common
        if (air) { change(e, UST_FALL, false); break; }
        if (ground_ottotto(w, e)) break;
        if (ground_group(w, e, G_NO_TURN | G_NO_WALK)) break;
        if (sm_absf(x->pad.stick[0]) < cp(w, e, "walk_stick_x") || (ult_pickel_walk_back(e) ? s > 0.0F : s < 0.0F)) change(e, UST_WAIT, false);
        break;
    case UST_TURN:   // ref: common status_TurnCommon
        if (air) { change(e, UST_FALL, false); break; }   // off a platform's edge while turning: a fall
        if (x->motion_ended) { change(e, UST_WAIT, false); break; }
        ground_group(w, e, G_NO_TURN | G_NO_DASH | G_NO_WALK);
        break;
    case UST_DASH: case UST_TURN_DASH:   // ref: common status_Dash_Main_common
        if (air) { change(e, UST_FALL, false); break; }
        if (x->status == UST_TURN_DASH && ult_sflag(x, ULT_SF_TURN_DASH) && x->kinetic_type != 29) {
            // game_turndash frame(3): the dash's speed starts
            ult_change_kinetic(w, e, 29);
        }
        {
            bool td = cmd(e, ULT_CMD_TURN_DASH) && dash_turn_open(w, e);
            dash_window_main(w, e);   // (the uniq process' main runs after the status main's check)
            if (td) { change(e, UST_TURN_DASH, true); break; }
        }
        if (cmd(e, ULT_CMD_DASH) && x->frame >= cp(w, e, "re_dash_frame")) { change(e, UST_DASH, true); break; }
        if (ult_special_group(w, e)) break;   // sub_transition_group_check_ground_special
        if (ult_dash_attack_group(w, e)) break;   // the dash attack, the up smash (frontend play)
        if (ground_jump(w, e)) break;
        if (ult_term_get(x, ULT_TERM_DASH_TO_RUN) && !x->si[SI_TD_NORUN] && s >= cp(w, e, "run_stick_x")) {
            // ref: common status_Dash_Main_common: IW_FLAG_DISABLE_RUN turns the dash's run into a WALK (Giga Bowser; claim ult.koopag.no-run)
            bool no_run = !strcmp(ult_char(w, e)->base.name, "koopag");
            change(e, no_run ? UST_WALK : UST_RUN, no_run);
            break;
        }
        if (x->motion_ended) change(e, UST_WAIT, false);
        break;
    case UST_RUN:   // ref: common status_Run_Main
        if (air) { change(e, UST_FALL, false); break; }
        if (ult_special_group(w, e)) break;   // sub_transition_group_check_ground_special
        if (ult_dash_attack_group(w, e)) break;   // (frontend play)
        if (ground_jump(w, e)) break;
        if (sm_absf(x->pad.stick[0]) < cp(w, e, "run_stick_x")) change(e, UST_RUN_BRAKE, false);
        break;
    case UST_RUN_BRAKE:   // ref: common status_RunBrake_Main
        if (air) { change(e, UST_FALL, false); break; }
        if (ult_special_group(w, e)) break;   // sub_transition_group_check_ground_special
        if (ground_jump(w, e)) break;
        if (cmd(e, ULT_CMD_TURN_DASH)) { change(e, UST_TURN_DASH, true); break; }
        if (cmd(e, ULT_CMD_DASH)) { change(e, UST_DASH, true); break; }
        if (x->motion_ended) change(e, UST_WAIT, false);
        break;
    case ULT_ST_TRAMP_HOLD: {   // the trampoline's place (sf[0] its y) held for four records, the clip's root dipping 1.18, 2.42 and 3.14 under it; then the helpless fall from rest with the jump the bounce took given back
        static const f32 kDip[4] = { 0.0F, -1.18425F, -2.41625F, -3.14475F };   // (sp_pacman_uphit_r 581 .. 584: 0.4183, -0.7660, -1.9980, -2.7265)
        s32 n = (s32)++x->sf[1];
        if (n >= 4) {
            x->sit_none = 0;
            e->posture.pos.y = x->sf[0];
            x->jump_count = 1;
            change(e, UST_FALL_SPECIAL, false);
        } else {
            e->posture.pos.y = x->sf[0] + kDip[n];
        }
        break;
    }
    case ULT_ST_SPRING_JUMP:   // the jump motion plays out, then a plain fall (the speed decays by the fighter's own gravity: sp_sonic_art 862 .. 900, sp_rockman_art 829 .. 869)
        if (x->motion_ended) {
            change(e, UST_FALL, false);
        }
        break;
    case UST_JUMP_SQUAT:
        break;
    case UST_JUMP: case UST_JUMP_AERIAL: case UST_FLY: case UST_FALL: case UST_FALL_AERIAL:
        // ref: common status_Fall_Main: fallen off the ground (FALL_FLAG_FROM_GROUND), the jump button (or a
        // stick jump past jump_run_stick_y) within jump_no_aerial_frame frames is still the ground jump
        if (x->status == UST_FALL && air && ult_sflag(x, ULT_SF_FALL_FROM_GROUND) &&
                   (f32)x->status_frame <= cp(w, e, "jump_no_aerial_frame") &&
                   (cmd(e, ULT_CMD_JUMP_BUTTON) || (cmd(e, ULT_CMD_JUMP) && cp(w, e, "jump_run_stick_y") <= x->pad.stick[1]))) {
            ult_change_kinetic(w, e, 1);   // JUMP (JumpSquat's exec does it on the ground)
            change(e, UST_JUMP, true);
            break;
        }
        if (x->status == UST_FALL || x->status == UST_FALL_AERIAL) fall_lean(w, e);
        air_dive(w, e);
        if (air_group(w, e)) break;
        // ref: common status_Fall_Main: a run_fall / walk_fall (FALL_FLAG_DISABLE_MOTION_INTP) ends into fall
        if (x->status == UST_FALL && x->motion_ended && !motion_is(w, e, "fall")) {
            ult_change_motion(w, e, H("fall"), 0.0F, 1.0F);
            // (the motion list blends it in)
        }
        if (x->motion_ended && x->status == UST_JUMP) change(e, UST_FALL, false);
        else if (x->motion_ended && x->status == UST_JUMP_AERIAL) change(e, UST_FALL_AERIAL, false);
        // ref: common status_Fly_Main: a flap that is not the last air jump ends in FALL, the last in FALL_AERIAL (Charizard's flap straight out of the jump squat, the
        // second of three jumps: FALL, sp_plizardon_fly 610; claim ult.plizardon.fly-height)
        else if (x->motion_ended && x->status == UST_FLY) change(e, x->jump_count != x->jump_count_max ? UST_FALL : UST_FALL_AERIAL, false);
        break;
    case UST_LANDING: case UST_LANDING_LIGHT: {   // ref: common status_Landing_MainSub
        if (air) { change(e, UST_FALL, false); break; }
        f32 stiff = fp(w, e, x->status == UST_LANDING ? "landing_frame" : "landing_frame_light");
        if (x->frame >= stiff && x->sf[0] == 0.0F) ult_sflag_set(x, ULT_SF_0C, true);   // STIFF_CANCEL
        if (ult_sflag(x, ULT_SF_0C)) {
            u32 off = x->turn_frames > 0 ? (G_NO_TURN | G_NO_WALK | G_NO_DASH) : 0;
            if (ground_group(w, e, off)) break;
        }
        if (x->motion_ended) change(e, UST_WAIT, false);
        break;
    }
    case UST_SQUAT:   // ref: common status_Squat_Main
        if (air) { change(e, UST_FALL, false); break; }
        if (ult_special_command(w, e)) break;   // (sub_transition_group_check_special_command: Ryu's / Ken's quarter circles out of the crouch)
        if (x->motion_ended || ult_sflag(x, ULT_SF_DLAY_MOTION)) { change(e, UST_SQUAT_WAIT, false); break; }
        if (x->si[SI_SQUAT_PASS_FRAME] == 0) change(e, UST_PASS, false);   // (the squat's common main first)
        break;
    case UST_SQUAT_WAIT:   // ref: common status_SquatWait_Main
        if (air) { change(e, UST_FALL, false); break; }
        if (ult_special_command(w, e)) break;
        if (ult_squat_attack_group(w, e)) break;   // the down tilt (frontend play)
        if (x->motion_ended && motion_is(w, e, "squat")) {
            const UltChar *c = ult_char(w, e);
            ult_change_motion(w, e, c->nsquat_wait ? c->squat_wait_anims[0].kind : H("squat_wait"), 0.0F, 1.0F);
        }
        if (x->pad.stick[1] > cp(w, e, "squat_stick_y")) { change(e, UST_SQUAT_RV, false); break; }
        if (ult_sflag(x, ULT_SF_SQUAT_ENABLE_PASS) && x->si[SI_SQUAT_PASS_FRAME] == 0) change(e, UST_PASS, false);
        break;
    case UST_PASS:   // ref: common status_Pass_Main_sub
        if (x->si[SI_PASS_FRAME] == 0) {
            if (!ult_sflag(x, ULT_SF_PASS_SET)) end_pass_ground(w, e);
            // sub_air_check_fall_common: the air group (the aerials, the air dodge, the jump, a ledge)
            if (air_group(w, e)) break;
            if (x->motion_ended) change(e, UST_FALL, false);
        }
        // (frames left on the platform: the down smash, down special and item throw out of it aren't simulated)
        break;
    case UST_SQUAT_RV:
        if (air) { change(e, UST_FALL, false); break; }
        if (x->pad.stick[1] <= cp(w, e, "squat_stick_y")) { change(e, UST_SQUAT, true); break; }
        if (x->motion_ended) change(e, UST_WAIT, false);
        break;
    case UST_OTTOTTO:   // ref: common status_Ottotto_Main
        if (air) { change(e, UST_FALL, false); break; }
        if (ground_group(w, e, G_NO_WALK)) break;
        if (x->motion_ended) change(e, UST_OTTOTTO_WAIT, false);
        break;
    case UST_OTTOTTO_WAIT:   // ref: common status_Ottotto_Wait_Main, sub_ottotto_uniq_process_exec_fix_pos
        if (air) { change(e, UST_FALL, false); break; }
        if (ground_group(w, e, G_NO_WALK)) break;
        if (!ult_is_ottotto(w, e, 0.86F) && (!ult_is_ottotto(w, e, 2.75F) || x->status_frame > 120)) change(e, UST_WAIT, false);
        break;
    default:
        if (!ult_cliff_main(w, e) && !ult_attack_main(w, e) && !ult_special_main(w, e)) ult_hs_main(w, e);
        break;
    }
}
