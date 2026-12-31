// sm4sh_status.c — Smash 4's movement statuses, read from the MSC status scripts (Mario's 1.1.7
// mario.mscsb through tools/sm4sh_msc.py; `// ref: msc script_N`) and checked against the Cemu
// probe's traces.
//
// Each status has a pre (situation, kinetic type: the MSC's init_settings), an init (motion,
// work), an exec (per-frame work before the motion advances) and a main (transition checks after
// the move). The MSC registers them per status (script_113 pre, 114 main, 115 end, 116 init,
// 117 exec, 119 exit); the ground groups are script_39 (sub_wait_ground_check_common: 40..47 in
// order, 46 the jumps, 47 turn dash, dash, squat, turn, walk), on the command flags ControlModule
// makes (the MSC's global 0x18, sm4sh_game.c).
#include "sm_mii.h"
#include "sm_param.h"
#include "sm4sh_status.h"

#include <stdio.h>
#include <string.h>

#include "sm4sh_fighters.h"
#include "sm4sh_hit.h"
#include "sm4sh_item.h"
#include "sm4sh_msc.h"
#include "sm4sh_weapon.h"

static f32 fp(World *w, Entity *e, u32 k) { return sm4sh_fp(w, e, k); }
static f32 cp(World *w, Entity *e, u32 k) { return sm4sh_cp(w, e, k); }
static f32 lr(const Entity *e) { return (f32)e->posture.facing; }
static bool cmd(const Entity *e, u32 c) { return (sm4sh_cext(e)->pad.cmd & c) != 0; }

// fighter_param fields read here only.
enum { CP_TURN_RUN_STICK_X = 0x14 };   // (-0.375: the stick back that turns the run, msc script_718)
enum { FP_TURN_FRAME = 79, FP_RUN_LEFT_START = 276, FP_RUN_LEFT_END = 277, FP_RUN_LEFT_START2 = 278, FP_RUN_LEFT_END2 = 279 };
// fighter_param_common fields read here only (claims sm4sh.cp.*).
enum { CP_WALK_MOTION_RATE_MAX = 4, CP_RUN_ACCEL_K = 15, CP_RUN_BRAKE_STOP = 17, CP_RUN_MOTION_RATE_MAX = 25,
       CP_PASS_STICK_Y = 102, CP_PASS_FLICK = 103, CP_PASS_SPEED_Y = 104, CP_PASS_DELAY = 105, CP_PASS_FRAMES = 161,
       CP_WALK_SPEED_LIMIT = 649 };

// change_status(kind, clear_buffer): processed at the end of this main (sm4sh_game.c collide), the
// command buffer cleared when asked (ref: msc script_16).
static void change(Entity *e, s32 s, bool clear)
{
    sm4sh_ext(e)->next_status = s;
    if (clear) sm4sh_pad_clear_commands(e);
}

static const Sm4shMotionDef *mdef(World *w, Entity *e, s32 kind) { return sm4sh_motion_def(w, e, kind); }
static void crawl_init(World *w, Entity *e);
static void turn_run_init(World *w, Entity *e);

// --- walk and run (ref: msc script_752 speed/ratio init, 754 calc_walk_speed, 765-767 walk motion) --
// Work: sf[0] the speed as a fraction of the max, sf[1] the fast motion's ratio (speed per TransN
// step: the motion rate that makes it cover the max speed).
enum { WF_SPEED = 0, WF_RATIO = 1, WF_HOLD = 2 };   // (WF_HOLD: ticks a class change still holds the class, walk_exec)

// ref: msc script_752 — the ratio: max / (TransN's end z · size / end frame) for the motion `kind`
// (WalkFast or Run); the carried speed as a fraction of max when it points along the facing.
static void speed_init(World *w, Entity *e, s32 kind, f32 max)
{
    Sm4shExt *x = sm4sh_ext(e);
    f32 s[2];
    sm4sh_sum_speed(e, s);
    x->sf[WF_SPEED] = s[0] * lr(e) > 0.0F ? s[0] / max : 0.0F;
    f32 lim = cp(w, e, CP_WALK_SPEED_LIMIT);
    f32 target = max > lim ? lim : max;
    const Sm4shMotionDef *m = mdef(w, e, kind);
    // TransN's z at the end frame itself, not its movement from frame 0 (Mario's WalkFast starts at
    // -0.0926: the traced walk rates are 28.6926 / 28.6 = 1.00324 over the movement's)
    f32 step = m && m->end > 0.0F ? sm4sh_trans_at(w, e, kind, m->end).z * fp(w, e, SM4SH_FP_SIZE) / m->end : 0.0F;
    if (step == 0.0F) step = 0.0001F;
    x->sf[WF_RATIO] = target / step;
}

// ref: msc script_754 (Ultimate's calc_walk_speed): the speed fraction accelerates toward the stick
// (add + mul · stick, over max), slower the closer it gets (by (1 - cur/target) · k), and brakes by
// the ground friction past it or with the stick neutral.
static f32 calc_walk_speed(World *w, Entity *e, f32 cur, f32 max, f32 amul, f32 aadd, f32 k)
{
    Sm4shExt *x = sm4sh_ext(e);
    f32 stick = x->pad.stick[0];
    f32 acc = stick * (amul / max);
    if (stick > 0.0F) acc = acc + aadd / max;
    else acc = acc + -(aadd / max);
    f32 target = stick;
    f32 lim = cp(w, e, CP_WALK_SPEED_LIMIT);
    if (target > lim) target = lim;
    if (target > 1e-5F || target < -1e-5F) {
        f32 r = cur / target;
        if (r > 0.0F && r < 1.0F) acc = acc * ((1.0F - r) * k);
    } else {
        acc = 0.0F;
    }
    f32 brake = fp(w, e, SM4SH_FP_GROUND_FRICTION) / max;
    if (target == 0.0F) {
        if (sm_absf(brake) > sm_absf(cur)) acc = -cur;
        else if (cur > 0.0F) acc = -brake;
        else acc = brake;
    } else if (acc > 0.0F) {
        if (cur + acc > target) {
            acc = -brake;
            if (cur + acc < target) acc = target - cur;
        }
    } else if (cur + acc < target) {
        acc = brake;
        if (cur + acc > target) acc = target - cur;
    }
    return cur + acc;
}

// ref: msc script_766: fast past WalkFast's threshold, middle from WalkMiddle's, else slow.
// The three walk motions slow, middle, fast: the common ones, or a status's own (the cargo walk's: script_768's arguments).
static const s32 kWalkMotions[3] = { S4M_WALK_SLOW, S4M_WALK_MIDDLE, S4M_WALK_FAST };

static s32 walk_motion_kind(World *w, Entity *e, f32 s, const s32 *k)
{
    if (s > fp(w, e, 6)) return k[2];
    if (s >= fp(w, e, 5)) return k[1];
    return k[0];
}

// A cubic Bézier from 0 to 1 with inner control values a, b, at t (the MSC's native sys 0xA
// selector 0xB, fitted: Mario's slow walk rates 0.0471, 0.1006, ... match it to 1e-6; claim
// sm4sh.walk.slow-rate-curve).
static f32 bezier01(f32 a, f32 b, f32 t)
{
    f32 u = 1.0F - t;
    return 3.0F * u * u * t * a + 3.0F * u * t * t * b + t * t * t;
}

// ref: msc script_767 (with 777 for the slow walk): the motion rate for speed fraction s.
static f32 walk_motion_rate(World *w, Entity *e, s32 kind, f32 s, const s32 *k)
{
    Sm4shExt *x = sm4sh_ext(e);
    f32 mid = fp(w, e, 5), r;
    if (kind == k[0]) {
        f32 th = fp(w, e, 4), v = s;
        if (th > 0.0F) v = bezier01(0.015F * th, 0.2F * th, s * 2.0F) * 0.5F * (0.5F / mid);
        r = v / (mid * 0.5F);
    } else if (kind == k[1]) {
        r = s / ((mid + fp(w, e, 6)) * 0.5F);
    } else {
        r = s;
    }
    r *= x->sf[WF_RATIO];
    f32 mx = cp(w, e, CP_WALK_MOTION_RATE_MAX);
    return r > mx ? mx : r;
}

// ref: msc script_768 (init) / 770 (exec). Under Greninja's Shadow Sneak hold his walk's params read 0.6 of themselves (the max, the
// acceleration's mul and add): the init's fraction and ratio come from 0.6 x the max, the exec's brake is the friction over it; the walk out of a
// turn under the hold then starts at the game's rate 1.573 (sp_gekkouga_s_hold_turn 403; ours was 0.618), claim sm4sh.gekkouga.sneak-turn-walk
static f32 gekkouga_sneak_run_mul(World *w, Entity *e);
void sm4sh_walk_init_with(World *w, Entity *e, const s32 *k)
{
    Sm4shExt *x = sm4sh_ext(e);
    speed_init(w, e, k[2], fp(w, e, SM4SH_FP_WALK_MAX) * gekkouga_sneak_run_mul(w, e));
    f32 s = sm_absf(x->sf[WF_SPEED]);
    s32 kind = walk_motion_kind(w, e, s, k);
    sm4sh_change_motion(w, e, kind, 0.0F, walk_motion_rate(w, e, kind, s, k));
}

// Mega Man's own Walk lines (rockman.mscsb status 1: script_2314 pre, 2315 init, 2316 exec): out of his walking buster 0x15A the init
// (script_769) is skipped, so the walk goes on in the buster's motion (AttackS3Fast ..) at its speed and ratio (0x15A's status floats
// 0x1000006 / 7, which its pre keeps) and its exec changes it to a walk motion of the speed's class, with the frame scaled, once the
// motion's blend is over: sp_rockman_jab_walk 413 (Walk, motion 591 frame 25.17), 415 (motion 12). Claim sm4sh.rockman.walk-carry.
bool sm4sh_walk_from_buster(const World *w, const Entity *e, s32 old)
{
    const Sm4shChar *ch = sm4sh_char(w, e);
    return ch && ch->msc_first > 0 && old == ch->msc_first + 8 && !strcmp(ch->base.name, "rockman");
}

static void walk_init(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (sm4sh_walk_from_buster(w, e, x->prev_status)) {
        x->sf[WF_SPEED] = x->sf[6], x->sf[WF_RATIO] = x->sf[7];
        x->sf[6] = x->sf[7] = 0.0F;
        x->sf[WF_HOLD] = 1.0F;   // (the buster motion's blend: the class change at 415, two ticks after the status's 413)
        return;
    }
    sm4sh_walk_init_with(w, e, kWalkMotions);
}

void sm4sh_walk_exec_with(World *w, Entity *e, const s32 *k)
{
    Sm4shExt *x = sm4sh_ext(e);
    const f32 hm = gekkouga_sneak_run_mul(w, e);   // (the Shadow Sneak hold's 0.6 on his walk's params, as in the init)
    x->sf[WF_SPEED] = calc_walk_speed(w, e, x->sf[WF_SPEED], fp(w, e, SM4SH_FP_WALK_MAX) * hm, fp(w, e, SM4SH_FP_WALK_ACCEL_MUL) * hm,
                                      fp(w, e, SM4SH_FP_WALK_ACCEL_ADD) * hm, cp(w, e, SM4SH_CP_WALK_ACCEL_K));
    f32 s = sm_absf(x->sf[WF_SPEED]);
    // ref: msc script_771: while the motion blend is under way the class stays (Mario's walk out of a
    // turn stays WalkSlow, at rates past 2, until the 6-frame blend ends)
    // ... and the class change's own second motion holds it for the new motion's blend frames the same way
    // (sys 0x12 selector 6: the game's walk reads 1 on the three ticks after the change at 623 in edges_roll_mario,
    // and calls no change though the speed falls back under the class: claim sm4sh.walk.class-hold)
    bool busy = x->blend_n < x->blend_b || x->sf[WF_HOLD] > 0.0F;
    if (x->sf[WF_HOLD] > 0.0F) x->sf[WF_HOLD] -= 1.0F;
    s32 kind = busy ? x->motion : walk_motion_kind(w, e, s, k);
    f32 rate = walk_motion_rate(w, e, kind, s, k);
    if (kind != x->motion) {
        // ref: msc script_771: a change of speed class keeps the cycle's phase
        const Sm4shMotionDef *cur = mdef(w, e, x->motion), *nm = mdef(w, e, kind);
        f32 frame = cur && nm && cur->end > 0.0F ? x->frame / cur->end * nm->end : 0.0F;
        // (the game keeps the old class on as a second motion that blends out: divergence
        // sm4sh.motion.walk-class-blend; here the change is outright. A blend of the old pose frozen at the change
        // was tried and was worse on movement_mario and edges_mario: the second motion's source is not known)
        sm4sh_change_motion_ex(w, e, kind, frame, rate, false);
        // (held blend - 2 ticks: WalkMiddle -> WalkFast at 414 after the change at 409, sp_gekkouga_s_hold_turn; claim sm4sh.walk.class-hold)
        x->sf[WF_HOLD] = nm && nm->blend > 2 ? (f32)(nm->blend - 2) : 0.0F;
        x->motion_changed = 0;
    }
    x->rate = rate;
}

static void walk_exec(World *w, Entity *e) { sm4sh_walk_exec_with(w, e, kWalkMotions); }

// The inhale's hold walk (Kirby's and King Dedede's 0x15E, their specializer's native: sm4sh_inhale.c): the common walk's speed (calc_walk_speed
// toward the stick) on the slow EatWalk motion, its rate the speed fraction times top / the motion's step, linear (no speed classes:
// kirby sp_n_hold_walk 471 .. 509, motion 0x265 throughout at 0.465, its step per frame the speed over the rate, 0.13681, every tick)
void sm4sh_walk_hold_init(World *w, Entity *e, s32 motion, f32 top)
{
    Sm4shExt *x = sm4sh_ext(e);
    speed_init(w, e, motion, top);
    f32 s = sm_absf(x->sf[WF_SPEED]);
    sm4sh_change_motion(w, e, motion, 0.0F, s * x->sf[WF_RATIO]);
}

void sm4sh_walk_hold_exec(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    x->sf[WF_SPEED] = calc_walk_speed(w, e, x->sf[WF_SPEED], fp(w, e, SM4SH_FP_WALK_MAX), fp(w, e, SM4SH_FP_WALK_ACCEL_MUL),
                                      fp(w, e, SM4SH_FP_WALK_ACCEL_ADD), cp(w, e, SM4SH_CP_WALK_ACCEL_K));
    f32 r = sm_absf(x->sf[WF_SPEED]) * x->sf[WF_RATIO], mx = cp(w, e, CP_WALK_MOTION_RATE_MAX);
    x->rate = r > mx ? mx : r;
}


// ref: msc script_751 (init: MOTION_LOOP, speed and ratio from Run), 753 (exec: calc_walk_speed with
// k = common 15), 750 (rate = |speed| · ratio, within common 25)
static void run_rate(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    f32 r = sm_absf(x->sf[WF_SPEED]) * x->sf[WF_RATIO];
    f32 mx = cp(w, e, CP_RUN_MOTION_RATE_MAX);
    x->rate = r > mx ? mx : r;
}

static void run_init(World *w, Entity *e)
{
    sm4sh_change_kinetic(w, e, S4KT_MOTION_LOOP);
    speed_init(w, e, S4M_RUN, fp(w, e, SM4SH_FP_RUN_MAX));
    sm4sh_change_motion(w, e, S4M_RUN, 0.0F, 1.0F);
    run_rate(w, e);
    sm4sh_ext(e)->rate = 1.0F;   // the first frame shows rate 1 (the motion starts before the rate is set)
}

static void run_exec(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    x->sf[WF_SPEED] = calc_walk_speed(w, e, x->sf[WF_SPEED], fp(w, e, SM4SH_FP_RUN_MAX), fp(w, e, SM4SH_FP_RUN_ACCEL_MUL),
                                      fp(w, e, SM4SH_FP_RUN_ACCEL_ADD), cp(w, e, CP_RUN_ACCEL_K));
    run_rate(w, e);
}

// ref: msc script_719: `frame` in [start, end), the window wrapping when end < start.
static bool in_window(f32 start, f32 end, f32 frame)
{
    if (start > end) return frame < end || frame >= start;
    return frame >= start && frame < end;
}

// ref: msc script_720: RunBrakeL when the run's frame is in the fighter's left-foot window
// (fighter_param 276/277, then 278/279 when set).
static s32 run_brake_motion(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    // A fighter whose motion table has no RunBrakeL (0x15) brakes with the one RunBrake, 0x13 (Meta Knight; script_720's first test)
    const Sm4shMotionDef *lm = mdef(w, e, S4M_RUN_BRAKE_L);
    if (!lm || !lm->clip) return S4M_RUN_BRAKE;
    // (script_720 reads the frame of whatever motion plays: a dash braked by Greninja's Shadow Sneak hold, frame 4 of 0x11 in the window 13 .. 5,
    // brakes on the left foot, sp_gekkouga_s_hold 380; claim sm4sh.gekkouga.shadow-sneak)
    if (x->motion != S4M_RUN && x->motion != S4M_DASH) return S4M_RUN_BRAKE_R;
    f32 f = x->frame;
    if (in_window(fp(w, e, FP_RUN_LEFT_START), fp(w, e, FP_RUN_LEFT_END), f)) return S4M_RUN_BRAKE_L;
    f32 s2 = fp(w, e, FP_RUN_LEFT_START2), e2 = fp(w, e, FP_RUN_LEFT_END2);
    if ((s2 != 0.0F || e2 != 0.0F) && in_window(s2, e2, f)) return S4M_RUN_BRAKE_L;
    return S4M_RUN_BRAKE_R;
}

// ref: msc script_757 — until the stop, the brake animation is timed to it: n = (speed - run max ·
// common 17) / (friction · common 16) frames cover the motion up to its cancel frame; then rate 1.
// The speed is KineticModule's sum of the main energies (sys 0x11 0 with attribute 1): a push's damage energy, the wind and the jostle
// are left out (Fox braking into Pit's Guardian Orbitars, whose zero-damage boxes push him 1.30 back: the game's rate stays 0.7308,
// sp_pit_lw_hit 353 .. 371; summed with the push the brake had ended at once, its frame jumping to 19)
// Greninja's Shadow Sneak hold (gekkouga_sneak, below). While its flag is up his run speed (param 0x300000B, 2.08) reads 1.248, six tenths of it, so a dash it brakes is timed on that
// (script_757: rate 19 / 24 on its first tick, sp_gekkouga_s_tap 381; the factor fitted), and the status the press starts or keeps plays at
// 0.75 on the press's tick (the walk's or the brake's first, 380 in each recording; his vl row's 0.75, assumed to be it).
#define GK_SNEAK_FLAG 0x2000007Cu
#define GK_SNEAK_TICK 0x10FF0050u
#define GK_SNEAK_WAY 0x36u
static bool gekkouga_sneak_on(World *w, Entity *e)
{
    const Sm4shChar *ch = sm4sh_char(w, e);
    return ch->msc && !strcmp(ch->base.name, "gekkouga") && sm4sh_work_flag(w, e, GK_SNEAK_FLAG);
}
static f32 gekkouga_sneak_run_mul(World *w, Entity *e) { return gekkouga_sneak_on(w, e) ? 0.6F : 1.0F; }
f32 sm4sh_gekkouga_sneak_walk_mul(World *w, Entity *e) { return gekkouga_sneak_on(w, e) ? 0.75F : 1.0F; }
f32 sm4sh_gekkouga_sneak_air_mul(World *w, Entity *e) { return gekkouga_sneak_on(w, e) ? 0.5F : 1.0F; }
f32 sm4sh_gekkouga_sneak_turn_mul(World *w, Entity *e) { return gekkouga_sneak_run_mul(w, e); }

static void run_brake_exec(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (sm4sh_sflag(x, S4_SF_STOP_START)) return;
    f32 stop = fp(w, e, SM4SH_FP_RUN_MAX) * cp(w, e, CP_RUN_BRAKE_STOP);
    stop *= gekkouga_sneak_run_mul(w, e);
    f32 s[2];
    sm4sh_sum_speed(e, s);
    if (((x->en_on >> S4_KE_DAMAGE) & 1u) && x->en[S4_KE_DAMAGE].reset != S4_ENERGY_SHOW) s[0] -= x->en[S4_KE_DAMAGE].speed[0];
    if (((x->en_on >> S4_KE_ENV_WIND) & 1u) && x->en[S4_KE_ENV_WIND].reset != S4_ENERGY_SHOW) s[0] -= x->en[S4_KE_ENV_WIND].speed[0];
    f32 v = sm_absf(s[0]);
    const Sm4shMotionDef *m = mdef(w, e, x->motion);
    f32 c = m ? (f32)m->cancel_frame - 1.0F : 0.0F;
    f32 rate;
    if (v > stop && c > x->frame) {
        f32 b = fp(w, e, SM4SH_FP_GROUND_FRICTION) * cp(w, e, SM4SH_CP_RUN_BRAKE_MUL);
        s32 n = (s32)((v - stop) / b);
        rate = n == 0 ? c - x->frame : (c - x->frame) / (f32)n;
    } else {
        rate = 1.0F;
        sm4sh_sflag_set(x, S4_SF_STOP_START, true);
    }
    x->rate = rate;
}

// --- groups --------------------------------------------------------------------------------------------------
enum { G_NO_TURN = 1, G_NO_DASH = 2, G_NO_WALK = 4, G_NO_SQUAT = 8, G_SQUAT_WAIT = 16, G_NO_ATTACK = 32 };

// ref: msc script_46: the jump button (0x200000) or the stick flick (0x100000, tap jump on) -> JumpSquat.
static bool ground_jump(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    (void)w;
    if (cmd(e, S4_CMD_JUMP_BUTTON)) {
        x->stick_jump_life = 0;
        change(e, S4ST_JUMP_SQUAT, true);
        return true;
    }
    if (cmd(e, S4_CMD_JUMP)) {
        x->stick_jump_life = x->pad.life[4] ? x->pad.life[4] : 1;
        change(e, S4ST_JUMP_SQUAT, true);
        return true;
    }
    return false;
}

// (the stick is against the facing: sm4sh_status.c's side-special turn)
static bool x_stick_back(const Entity *e) { return sm4sh_cext(e)->pad.stick[0] * (f32)e->posture.facing < 0.0F; }
// The fighters whose side special turns them to the stick as it starts (claims sm4sh.ryu.side-turn, sm4sh.luigi.side-turn). Both side starts' pre
// lines pass set_fighter_status_data the same attribute (0x1000) and power-up bit (0x200), likely the game's start turn for every side special;
// the others are unrecorded, so the list stays to the recorded fighters.
static bool side_turns(const World *w, const Entity *e)
{
    return sm4sh_msc_s4r_fighter(w, e) || !strcmp(sm4sh_char(w, e)->base.name, "luigi");
}

// The specials (ref: msc script_40 on the ground: S, Hi, Lw, then N; script_52 in the air: Hi, Lw, S, N):
// the special command the B press made (sm4sh_game.c pad_commands) starts SpecialN + k, a status the
// fighter's MSC runs (sm4sh_msc.h) when it has one for that special.
static bool special_group(World *w, Entity *e, bool air)
{
    static const u32 kGround[4] = { S4_CMD_SPECIAL_S, S4_CMD_SPECIAL_HI, S4_CMD_SPECIAL_LW, S4_CMD_SPECIAL_N };
    static const u32 kAir[4] = { S4_CMD_SPECIAL_HI, S4_CMD_SPECIAL_LW, S4_CMD_SPECIAL_S, S4_CMD_SPECIAL_N };
    const Sm4shChar *ch = sm4sh_char(w, e);
    if (!ch->msc) return false;
    for (int i = 0; i < 4; i++) {
        u32 c = air ? kAir[i] : kGround[i];
        if (!cmd(e, c)) continue;
        s32 k = c == S4_CMD_SPECIAL_N ? 0 : c == S4_CMD_SPECIAL_S ? 1 : c == S4_CMD_SPECIAL_HI ? 2 : 3;
        if (!(ch->msc_specials >> k & 1)) continue;
        // Shulk's neutral special is the Monado Arts' choice: no status (sm4sh_monado.c)
        if (k == 0 && sm4sh_monado_press(w, e)) {
            sm4sh_ext(e)->pad.cmd &= ~c;
            continue;
        }
        // Peach's Vegetable has no air version (no SpecialAirLw motion): B down in the air does nothing, the jump goes on
        // (sp_peach_lw_air_miss 390 .. 422; claim sm4sh.peach.lw-ground-only). Entered, its ground status put her on the floor below.
        if (air && k == 3 && !strcmp(ch->base.name, "peach")) continue;
        // Ryu's side special turns him to the stick: the Tatsumaki with the stick back starts facing it (sp_ryu_s_cmd 326, _s_cmd_air 330: PostureModule's
        // lr reads -1 in the status's first script, the dash of 12 then runs to the left; claim sm4sh.ryu.side-turn)
        // (Luigi's Green Missile too: sp_luigi_s_misfire 450, facing -1 on the start's first tick)
        if (k == 1 && side_turns(w, e) && x_stick_back(e)) e->posture.facing = -e->posture.facing;
        // the fighter's own check of a side, up or down special (globals G25 / G26 / G27: a script its file's entry registers, which the common
        // script_40 / 52 call through script_63 and skip the special on 0): Bayonetta's Witch Twist once until she lands (script_2253, flag
        // 0x2000007B); claim sm4sh.special.own-check. Only where the sim keeps what the check reads: Lucario's (G26, flag 0x2000007A) is set by
        // his own lines of common statuses the sim runs in C, so his would refuse every air Extreme Speed (sp_lucario_hi_air 404)
        // (Sonic's checks after Spring Jump, G35 / G23: sm4sh_msc_sys_s4s.c)
        if (sm4sh_msc_s4s_special_off(w, e, k)) continue;
        if (air && sm4sh_msc_air_use_off(w, e, k)) continue;   // (Sheik's, Zero Suit Samus's and Diddy Kong's once per air time: claim sm4sh.special.air-use)
        if (k >= 1 && !strcmp(ch->base.name, "bayonetta")) {
            u32 fn = sm4sh_ext(e)->msc.glob[24 + k];
            if (fn && !sm4sh_msc_run(w, e, S4MSC_SLOT_MAIN, fn, NULL, 0)) continue;
        }
        // (a Mii's chosen variant runs in the slot's own status: its file's lines for the variant, sm4sh_msc_line_of; claim sm4sh.mii.variant-tables)
        s32 entry = ch->msc_first + k;
        change(e, entry, true);
        return true;
    }
    return false;
}

// ref: msc script_39 -> 40 (the specials), 46 (jumps), 47: turn dash, dash, squat (script_66: Squat, or
// SquatWait when the caller asks), turn, walk (script_67: the stick past common 1 forward).
static bool ground_group(World *w, Entity *e, u32 off)
{
    Sm4shExt *x = sm4sh_ext(e);
    f32 s = x->pad.stick[0] * lr(e);
    if (!(off & G_NO_ATTACK) && special_group(w, e, false)) return true;
    if (!(off & G_NO_ATTACK) && sm4sh_ground_attack_group(w, e)) return true;
    if (ground_jump(w, e)) return true;
    if (!(off & G_NO_DASH) && cmd(e, S4_CMD_TURN_DASH)) { change(e, S4ST_TURN_DASH, true); return true; }
    if (!(off & G_NO_DASH) && cmd(e, S4_CMD_DASH)) { change(e, S4ST_DASH, true); return true; }
    if (!(off & G_NO_SQUAT) && x->pad.stick[1] <= cp(w, e, SM4SH_CP_SQUAT_STICK_Y)) {
        change(e, off & G_SQUAT_WAIT ? S4ST_SQUAT_WAIT : S4ST_SQUAT, true);
        return true;
    }
    if (!(off & G_NO_TURN) && cmd(e, S4_CMD_TURN)) { change(e, S4ST_TURN, true); return true; }
    if (!(off & G_NO_WALK) && s >= cp(w, e, SM4SH_CP_WALK_STICK_X)) { change(e, S4ST_WALK, true); return true; }
    return false;
}

// The squat's ground group (Squat and SquatWait; ref: msc script_602, claim sm4sh.squat.group): script_39's without 42 and 44: the specials (40),
// the attacks (41: the down tilt with the stick still down, 4 ticks after it went down, mech_trip_toonlink 404), the jumps (46), the turn dash and the
// dash (47); its squat, turn and walk terms are off in the squat's statuses (the crawl's stick is not a walk), the dash's in SquatWait too: the stick
// pushed down and fully forward at once out of SquatWait starts the crawl, whose first main dashes (mech_crawl_sheik_dtilt 420: Dash, its previous
// status SquatF)
static bool squat_group(World *w, Entity *e, u32 off)
{
    if (special_group(w, e, false)) return true;
    if (sm4sh_squat_attack_group(w, e) || sm4sh_ground_attack_group(w, e)) return true;
    return ground_group(w, e, off | G_NO_ATTACK | G_NO_SQUAT | G_NO_TURN | G_NO_WALK);
}

// ref: msc script_686: is_ottotto(0.86) with |stick x| < 0.75 -> Ottotto (0x7B).
static bool ground_ottotto(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (sm4sh_is_ottotto(w, e, 0.86F) && sm_absf(x->pad.stick[0]) < 0.75F) {
        change(e, S4ST_OTTOTTO, true);
        return true;
    }
    return false;
}

// The fast fall: falling with the stick flicked down past common 70 within common 71 frames.
static void air_dive(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (sm4sh_sflag(x, S4_SF_DIVE) || !((x->en_on >> S4_KE_CONTROL) & 1)) return;
    f32 s[2];
    sm4sh_sum_speed(e, s);
    if (!(s[1] < 0.0F)) return;
    if (x->pad.stick[1] <= cp(w, e, SM4SH_CP_DIVE_STICK_Y) && (f32)x->pad.flick[1] < cp(w, e, SM4SH_CP_DIVE_FLICK))
        sm4sh_sflag_set(x, S4_SF_DIVE, true);
}

// The air group past the landing: the ledge, the specials, the aerials and the air dodge, the jump.
static bool air_rest(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    // ref: msc script_49 -> 51: the ledge, right after the landing (sm4sh_cliff.c); not while Greninja holds a Shadow Sneak (he falls past the ledge
    // he walked off: gk_s_walkoff2 424, R10-S4-FIGHTLEFT)
    if (!gekkouga_sneak_on(w, e) && sm4sh_cliff_check(w, e)) return true;
    if (special_group(w, e, true)) return true;      // ref: msc script_52
    // a fighter's own item in the hand (Peach's turnip, Link's bomb: weapons of the item module) Z-drops as a match item does, no speed, and the grab
    // button still does what it does in the air: Link's Hookshot goes out on the same tick (item_link_bomb_zdrop 352: the bomb in state 5 and AirLasso
    // 0xF1), no air dodge (item_peach_turnip_zdrop 462: her jump goes on; claim sm4sh.item.zdrop-own)
    const bool dropped = (x->pad.cmd & S4_CMD_CATCH) && (sm4sh_artp_turnip_drop(w, e) || sm4sh_artl_bomb_drop(w, e));
    if (sm4sh_tether_air_check(w, e)) return true;   // ref: msc script_54: the air tether (sm4sh_tether.c)
    if (dropped) sm4sh_pad_clear_commands(e);
    if (sm4sh_air_attack_group(w, e)) return true;   // aerials, the air dodge (frontend play: sm4sh_attack.c)
    if (sm4sh_tread_check(w, e)) return true;        // ref: msc script_57: the footstool (sm4sh_tread.c)
    if (sm4sh_wall_check(w, e)) return true;         // ref: msc script_58: the wall cling and jump (sm4sh_wall.c)
    s32 fl = sm4sh_msc_s4m_float(w, e, false);   // ref: msc script_59 -> G43 (Peach's float, stick down)
    if (fl >= 0) { change(e, fl, true); return true; }
    const bool fly = fp(w, e, SM4SH_FP_MULTIJUMP) == 2.0F;
    // ref: msc script_70: a Fly fighter's third and later jumps (count 2 on) take the jump button pressed on this very tick (ControlModule 0x2712 2,
    // no buffered press) or the stick's jump, and out of Fly itself (or status 0xA4) the status flag 0x2100000E, which Fly's game script turns on
    // at its frame 28 (fly_purin_spam: the presses every 3 ticks jump at 312, 342, 372, 402; claim sm4sh.fly.jump-gate)
    const bool fly_gated = fly && x->jump_count >= 2 &&
                           ((!(x->pad.trigger & 0x4u) && !cmd(e, S4_CMD_JUMP)) ||
                            ((x->status == S4ST_FLY || x->status == 0xA4) && !sm4sh_sflag(x, S4_SF_0E)));
    // (Sonic's G43 after Spring Jump shuts the air jump: sm4sh_msc_sys_s4s.c)
    if (!fly_gated && x->jump_count < x->jump_count_max && (cmd(e, S4_CMD_JUMP_BUTTON) || cmd(e, S4_CMD_JUMP)) && !sm4sh_msc_s4s_jump_off(w, e)) {
        // ref: msc script_59: the multi-jump flag (fighter_param 268) 2 takes the air jump in Fly, 1 in JumpAerial
        change(e, fly ? S4ST_FLY : S4ST_JUMP_AERIAL, true);
        return true;
    }
    if ((fl = sm4sh_msc_s4m_float(w, e, true)) >= 0) { change(e, fl, true); return true; }   // ref: msc script_59 -> G44 (the button held, falling)
    return false;
}

// The fighters whose own JumpAerial pre asks kinetic 0x4F (msc: Mewtwo's script_2251, Ness's 2255, Lucas's 2272: sys18(5, 2, 0x4f, ..)); their
// AttackAir init (2253, 2269, 2286) is script_312(0), the common one without its motion pick (claim sm4sh.jump.aerial-motion)
bool sm4sh_jump_aerial_motion(const World *w, const Entity *e)
{
    const char *kn = sm4sh_kind_name(sm4sh_char((World *)w, e)->base.kind);
    return kn && (!strcmp(kn, "mewtwo") || !strcmp(kn, "ness") || !strcmp(kn, "lucas"));
}

// Landing (heavy from fighter_param 41 frames at the fall speed on), then the aerial jump.
static bool air_group(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (e->situation == SM_GROUND) {
        s32 heavy = (s32)fp(w, e, SM4SH_FP_LANDING_HEAVY_FRAME);
        // (a landing lag a special left in instance float 0x33 makes the fall's landing LandingFallSpecial: Bayonetta's Witch Twist,
        // its exit's script_2354 storing her group 0x17 lag, 18 for the first; sp_bayonetta_hi_ground 434: status 0x19 at 29 / 18;
        // claim sm4sh.bayonetta.twist-landing)
        if (sm4sh_msc_ifloat(e, 0x33u) > 0.0F) { change(e, S4ST_LANDING_FALL_SPECIAL, false); return true; }
        change(e, x->speed_y_stable_frame < heavy ? S4ST_LANDING_LIGHT : S4ST_LANDING, false);
        return true;
    }
    return air_rest(w, e);
}

// The ground group as the MSC's script_39 runs it from an MSC status (sm4sh_msc_sys.c): nothing off.
bool sm4sh_group_ground(World *w, Entity *e) { return ground_group(w, e, 0); }
// The down tilt's (ref: msc script_280, AttackLw3's init: the squat's term 0x34 and the turn's 0x2F made unable): Toon Link's down tilt held
// down to its end with the stick held down, mech_trip_toonlink 432 .. 448 (the cancel frame no way into Squat)
bool sm4sh_group_ground_lw3(World *w, Entity *e) { return ground_group(w, e, G_NO_SQUAT | G_NO_TURN); }
// The air group as script_49 runs it from an MSC status, in the air (its landing check is the terms',
// which the specials don't enable).
bool sm4sh_group_air(World *w, Entity *e) { return air_rest(w, e); }
// The jumps of script_46 (the jump button, the stick jump with tap jump on) and the ground specials of script_40, for the
// statuses outside this file that run them on their own (the guard's options, GuardOff: sm4sh_attack.c).
bool sm4sh_group_jump(World *w, Entity *e) { return ground_jump(w, e); }
bool sm4sh_group_special_ground(World *w, Entity *e) { return special_group(w, e, false); }

// --- Acting out of lag (rule.act.*; the rhythm fight's mode, research/ui/rhythm_fight.md §16, research/rules/knobs.md part 3) ----------------
// Melee's rules (melee_states.c melee_act_cancel) on Smash 4's statuses: each names a frame of a lag status (Sm4shExt.status_age: ticks since
// entering it, hitlag included) from which a NEW input (a button pressed this tick: ControlModule's trigger, or the stick crossing its flick
// threshold this tick) leaves it through the groups the status's own end leads to: Wait's on the ground (script_39, ground_group with nothing
// off), Fall's in the air (script_49 past the landing, air_rest). That is the game's own way out moved earlier: the damage statuses end in Wait
// or Fall, a landing in Wait. Every rule's default is -1 (the game's own: never), so without the mode's commits nothing changes. Not Smash 4
// behaviour: a mode rule.
static u32 act_rule(s32 id)
{
    if ((id >= S4ST_DAMAGE && id <= S4ST_DAMAGE_FALL)) return SM_P_RULE_ACT_HITSTUN;   // (Damage, DamageAir, DamageFly, its roll and bounces, DamageFall)
    if (id >= S4ST_GUARD_ON && id <= S4ST_GUARD_DAMAGE) return SM_P_RULE_ACT_SHIELDSTUN;
    if (id >= S4ST_LANDING && id <= S4ST_LANDING_FALL_SPECIAL) return SM_P_RULE_ACT_LANDING;   // (Landing, LandingLight, LandingAttackAir, LandingFallSpecial)
    if (id == S4ST_ESCAPE || id == S4ST_ESCAPE_F || id == S4ST_ESCAPE_B) return SM_P_RULE_ACT_DODGE;
    if ((id >= S4ST_DOWN_BOUND && id <= S4ST_DOWN_DAMAGE && id != S4ST_DOWN_ATTACK) || id == S4ST_PASSIVE || id == S4ST_PASSIVE_FB) return SM_P_RULE_ACT_GETUP;
    if (id == S4ST_REBOUND_STOP || id == S4ST_REBOUND) return SM_P_RULE_ACT_REBOUND;
    return SM_P_NONE;
}

// Turbo-always (World.rules.turbo & 4, the rhythm fight's end-lag rule; Melee's is melee_states.c melee_turbo_cancel_always): one of the common
// normals (Attack .. AttackAir: the jab, the dash attack, the tilts, the smashes with their starts and charges, the aerials) left at any frame for
// the action a new input asks. Smash 4's module has only this bit (no Turbo Mode on a connect: bits 0 and 1). A fighter's own MSC statuses (the
// specials) are not in it.
static bool turbo_always(const World *w, const Entity *e)
{
    const s32 id = sm4sh_cext(e)->status;
    return (w->rules.turbo & 4) && id >= S4ST_ATTACK && id <= S4ST_ATTACK_AIR;
}

static bool in_stop(const Entity *e)
{
    const Sm4shExt *x = sm4sh_cext(e);
    return x->stopped || x->stop_victim > 0 || x->stop_attack > 0;
}

bool sm4sh_act_window(const World *w, const Entity *e)
{
    if (e->kind != SM_KIND_FIGHTER || in_stop(e)) return false;
    if (turbo_always(w, e)) return true;
    const Sm4shExt *x = sm4sh_cext(e);
    const u32 sym = act_rule(x->status);
    if (sym == SM_P_NONE) return false;
    f32 v = sm_rule_f(sym, SM_PARAM_GAME_SM4SH, (u32)w->tick), c;
    if (sm_param_committed(&w->params, sym, SM_PARAM_GAME_SM4SH, &c)) v = c;   // (the World's own edits, so a read outside a tick agrees)
    return v >= 0.0F && x->status_age >= (u32)(s32)(v + 0.5F);
}

static u32 s_act_cancels;
u32 sm4sh_act_cancels(void) { return s_act_cancels; }

bool sm4sh_act_cancel(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (act_rule(x->status) == SM_P_NONE && !turbo_always(w, e)) return false;
    const bool fresh = x->pad.trigger != 0 || x->pad.flick[0] == 0 || x->pad.flick[1] == 0 || x->pad.c_smash;
    if (!fresh || !sm4sh_act_window(w, e)) return false;
    const bool ok = e->situation == SM_GROUND ? ground_group(w, e, 0) : air_rest(w, e);
    if (!ok || x->next_status < 0) return false;
    s_act_cancels++;
    return true;
}

// ref: msc script_674: when Wait's motion ends, a native draw (sys 0xC selector 0xD) picks the next idle motion. As the game
// plays it (claim sm4sh.rng.wait-motion; the Cemu recording idle_wait_fox_mario and the suite's traces): at the end of Wait1 a
// weighted draw over the fighter's table (fighter_param_vl group 1: Mario Wait1 70 / Wait2 15 / Wait3 15, Fox 50 / 25 / 25),
// and at the end of any other idle motion Wait1 again, never a second variant in a row. The draw's own RNG isn't simulated:
// a harness feeds the choice (oracle point wait_motion: the motion kind); live play draws from the gameplay RNG.
static void wait_next_motion(World *w, Entity *e)
{
    // holding an item (Link's bomb) Wait plays WaitItem (kind 5) again, no draw (sp_link_lw_pull 339 .. 459, its end 120, then frame 0; claim
    // sm4sh.link.bomb-wait)
    if (sm4sh_item_held(w, e) && !sm4sh_item_wait_plain(w, e)) {   // (a battering item, a gun: the plain Wait, item_bat_fox 1157, item_raygun_fox 1157)
        sm4sh_change_motion_ex(w, e, S4M_WAIT_ITEM, 0.0F, 1.0F, sm4sh_cext(e)->motion != S4M_WAIT_ITEM);
        return;
    }
    s32 kind = -1;
    if (!oracle(w, e, "wait_motion", &kind, sizeof kind)) {
        const Sm4shChar *c = sm4sh_char(w, e);
        kind = S4M_WAIT1;
        u32 total = 0;
        for (u32 i = 0; c && i < c->nwait; i++) total += c->wait_weight[i];
        if (sm4sh_cext(e)->motion == S4M_WAIT1 && total) {   // (a variant's end: Wait1, no draw)
            u32 r = rng_gameplay(w, entity_index(w, e), "wait_motion", total), acc = 0;
            for (u32 i = 0; i < c->nwait; i++) {
                acc += c->wait_weight[i];
                if (r < acc) { kind = c->wait_kind[i]; break; }
            }
        }
    }
    const Sm4shMotionDef *m = mdef(w, e, kind);
    if (!m || !m->clip) kind = S4M_WAIT1;
    // the same idle motion again restarts it without the blend (ref: msc script_674: the draw's -1 is
    // MotionModule selector 0x2711, a restart; the probe's hurtboxes show no blend there)
    sm4sh_change_motion_ex(w, e, kind, 0.0F, 1.0F, kind != sm4sh_cext(e)->motion);
}

// --- status set-up (pre + init) -------------------------------------------------------------------------

// A fall that began in Run, Dash or TurnDash lets the landing dash (or turn-dash) on a stick that is
// still held, without a new flick (Mario and Fox dash off FD, double-jump back holding the stick the
// other way and turn-dash out of the landing; Ultimate's FIGHTER_STATUS_*_FLAG_RUN_FALL).
static void landing_init(World *w, Entity *e, bool light)
{
    Sm4shExt *x = sm4sh_ext(e);
    sm4sh_change_kinetic(w, e, S4KT_MOTION);
    // the landing out of an air dodge plays at rate 0.99 (31 ticks, not 30: recordings nrm_kd_d_tech7 / tech10: anim_frame 1.98 two ticks in; claim sm4sh.damage.tech)
    sm4sh_change_motion(w, e, light ? S4M_LANDING_LIGHT : S4M_LANDING_HEAVY, 0.0F, x->prev_status == S4ST_ESCAPE_AIR ? 0.99F : 1.0F);
    if (x->iflag & S4_IF_RUN_FALL) {
        sm4sh_sflag_set(x, S4_SF_RUN_FALL, true);
        x->iflag &= ~(u32)S4_IF_RUN_FALL;
    }
}

void sm4sh_status_enter(World *w, Entity *e, s32 status)
{
    Sm4shExt *x = sm4sh_ext(e);
    s32 prev = x->prev_status;
    // (a game script's Disallow_Certain_Movements ends with its status, and the horizontal speed it was holding is not carried into
    // the next one: Sonic's down air lands with 0 from 0.9, sm4sh.acmd.momentum)
    if (x->air_ctrl_off) x->en[S4_KE_CONTROL].speed[0] = 0.0F;
    x->air_ctrl_off = 0;
    switch (status) {
    case S4ST_CREATED:
        sm4sh_change_kinetic(w, e, S4KT_RESET);
        x->motion = -1;
        break;
    case S4ST_ENTRY:
        sm4sh_set_situation(w, e, SM_GROUND);
        sm4sh_change_kinetic(w, e, S4KT_RESET);
        sm4sh_change_motion(w, e, e->posture.facing < 0 ? S4M_ENTRY_L : S4M_ENTRY_R, 0.0F, 1.0F);
        break;
    case S4ST_WAIT:   // ref: msc script_670 (pre), 672 (main setup: Wait1; WaitItem with an item in the hand)
        sm4sh_change_kinetic(w, e, S4KT_MOTION);
        if (!sm4sh_item_held(w, e) && sm4sh_bayonetta_wait4(w, e, prev, x->motion)) sm4sh_change_motion(w, e, 3, 0.0F, 1.0F);   // (her own Wait: sm4sh_slow.c)
        else sm4sh_change_motion(w, e, sm4sh_item_held(w, e) && !sm4sh_item_wait_plain(w, e) ? S4M_WAIT_ITEM : S4M_WAIT1, 0.0F, 1.0F);
        break;
    case S4ST_WALK:   // ref: msc script_698 (pre), 769 (init)
        sm4sh_change_kinetic(w, e, S4KT_MOTION_LOOP);
        walk_init(w, e);
        break;
    case S4ST_TURN: case S4ST_TURN_DASH:   // ref: msc script_705/706 (pre), 759 (init): the facing reverses at once
        x->sf[0] = (f32)e->posture.facing;   // the facing before the turn (var 0x1000006)
        e->posture.facing = -e->posture.facing;
        sm4sh_sflag_set(x, S4_SF_0D, status == S4ST_TURN_DASH);
        sm4sh_sflag_set(x, S4_SF_TURN_DASH_DUE, false);
        x->sf[1] = status == S4ST_TURN_DASH ? 0.0F : fp(w, e, FP_TURN_FRAME);
        sm4sh_change_kinetic(w, e, status == S4ST_TURN ? S4KT_TURN : S4KT_UNIQ);
        sm4sh_change_motion(w, e, S4M_TURN, 0.0F, 1.0F);
        break;
    case S4ST_DASH:   // ref: msc script_700 (pre: DASH), 714 (main setup: the Dash motion)
        sm4sh_change_kinetic(w, e, S4KT_DASH);
        sm4sh_change_motion(w, e, S4M_DASH, 0.0F, 1.0F);
        break;
    case S4ST_RUN:   // ref: msc script_701 (pre: UNIQ), 751 (init), 717
        sm4sh_change_kinetic(w, e, S4KT_UNIQ);
        run_init(w, e);
        break;
    case S4ST_TURN_RUN: turn_run_init(w, e); break;   // ref: msc script_707 (pre: kinetic 0x1F), 729, 762
    case S4ST_TURN_RUN_BRAKE:   // ref: msc script_708, 732: the brake's motion where the turn stopped
        sm4sh_change_kinetic(w, e, S4KT_MOTION);
        sm4sh_change_motion(w, e, S4M_TURN_RUN + 1, 0.0F, 1.0F);
        break;
    case S4ST_RUN_BRAKE: {   // ref: msc script_702 (pre: RUN_STOP), 720 (the foot)
        s32 kind = run_brake_motion(w, e);
        sm4sh_change_kinetic(w, e, S4KT_RUN_STOP);
        sm4sh_change_motion(w, e, kind, 0.0F, 1.0F);
        break;
    }
    case S4ST_JUMP_SQUAT: {   // ref: msc script_469 (pre), 584 (init: the motion lasts fighter_param 12 frames), 490
        // a button jump unless a stick jump handed its command life over (flag 0x2100000D)
        sm4sh_sflag_set(x, S4_SF_JUMP_BUTTON, x->stick_jump_life == 0);
        x->stick_jump_life = 0;
        sm4sh_change_kinetic(w, e, S4KT_MOTION);
        const Sm4shMotionDef *m = mdef(w, e, S4M_JUMP_SQUAT);
        f32 n = fp(w, e, SM4SH_FP_JUMPSQUAT);
        f32 rate = m && n > 0.0F ? m->end / n : 1.0F;
        if (rate < 1.0F) rate += 0.001F;
        sm4sh_change_motion(w, e, S4M_JUMP_SQUAT, 0.0F, rate);
        break;
    }
    case S4ST_JUMP: {   // JumpSquat's exec already set the jump's energies up
        bool back = x->pad.stick[0] * -lr(e) >= cp(w, e, SM4SH_CP_JUMP_NEUTRAL_X);
        bool mini = sm4sh_sflag(x, S4_SF_JUMP_MINI);
        if (prev == S4ST_TREAD_JUMP) {   // ref: msc script_471: out of the footstool the jump's kinetic type 1, its speed by fighter_param 54 / 55 (claim sm4sh.tread.jump)
            sm4sh_sflag_set(x, S4_SF_JUMP_MINI, false);
            sm4sh_change_kinetic(w, e, S4KT_JUMP);
            sm4sh_sflag_set(x, S4_SF_JUMP_MINI, mini);
            x->en[S4_KE_GRAVITY].speed[1] *= sm4sh_tread_jump_mul(w, e, mini);
            x->kinetic_type = S4KT_JUMP;   // (the probe reads type 1 through the footstool's jump, not UNIQ: mech_fs_g380 388)
        }
        sm4sh_change_motion(w, e, back ? (mini ? S4M_JUMP_B_MINI : S4M_JUMP_B) : (mini ? S4M_JUMP_F_MINI : S4M_JUMP_F), 0.0F, 1.0F);
        break;
    }
    case S4ST_JUMP_AERIAL: {
        // Mewtwo's, Ness's and Lucas's own JumpAerial pre (msc script_2251, 2255, 2272) ask kinetic 0x4F, the root-motion rise (claims
        // sm4sh.mewtwo.air-jump, sm4sh.jump.aerial-motion)
        const f32 hop_vx = x->en[S4_KE_CONTROL].speed[0];
        sm4sh_change_kinetic(w, e, sm4sh_jump_aerial_motion(w, e) ? 0x4F : S4KT_JUMP_AERIAL);
        x->jump_count++;
        // Sonic's own JumpAerial out of the Spin Dash's hop (his pre asks kinetic 0x71): the hop's speed across x his ground-to-air multiplier
        // (0.5) and no stick's share, his air control from there; and the jump takes his last (instance int 1 set to his jumps, 2) (sp_sonic_s_aturn
        // 404: 1.24 -> 0.62, s_hop_stick 407: 1.69 -> 0.845; claim sm4sh.sonic.hop-jump)
        if (sm4sh_msc_s4s_fighter(w, e) && prev == sm4sh_char(w, e)->msc_first + 14) {
            x->en[S4_KE_CONTROL].speed[0] = hop_vx * fp(w, e, SM4SH_FP_GROUND_TO_AIR_MUL);
            x->jump_count = (s32)fp(w, e, SM4SH_FP_JUMPS);
        }
        x->wall_nojump = (u8)cp(w, e, 0xAD);   // ref: msc script_504: no wall jump for common 0xAD frames (flag 0x2000006C)
        bool back = x->pad.stick[0] * -lr(e) >= cp(w, e, SM4SH_CP_JUMP_NEUTRAL_X);
        sm4sh_change_motion(w, e, back ? S4M_JUMP_AERIAL_B : S4M_JUMP_AERIAL_F, 0.0F, 1.0F);
        break;
    }
    case S4ST_FLY: {   // ref: msc script_508 / 509: the jump count + 1 picks the motion (0x1F for the second jump .. 0x22, then 0x23)
        sm4sh_change_kinetic(w, e, S4KT_FLY);
        x->jump_count++;
        s32 n = x->jump_count;
        sm4sh_change_motion(w, e, n >= 2 && n <= 5 ? 0x1D + n : 0x23, 0.0F, 1.0F);
        x->sf[7] = x->pad.stick[0] * (f32)e->posture.facing < 0.0F ? 1.0F : 0.0F;   // (the jump taken with the stick back: the turn below, claim sm4sh.fly.turn)
        break;
    }
    case S4ST_FALL: {
        bool from_run = prev == S4ST_RUN || prev == S4ST_DASH || prev == S4ST_TURN_DASH;
        f32 rf = prev == S4ST_RUN ? x->frame : 0.0F;
        bool left = in_window(fp(w, e, FP_RUN_LEFT_START), fp(w, e, FP_RUN_LEFT_END), rf);
        sm4sh_change_kinetic(w, e, S4KT_MOTION_FALL);
        if (from_run) {
            x->iflag |= S4_IF_RUN_FALL;
            sm4sh_change_motion(w, e, left ? S4M_RUN_FALL_L : S4M_RUN_FALL_R, 0.0F, 1.0F);
        } else if (prev == S4ST_WALK) {
            // WalkFallL when the walk's frame is in its motion's left-foot window (fighter_param 270 / 271 WalkSlow, 272 / 273 WalkMiddle,
            // 274 / 275 WalkFast, as the run's 276 / 277: Mario's WalkMiddle at frame 1, inside 32 .. 12, falls in WalkFallL, mech_edge_mario_j356 414;
            // claim sm4sh.walk.fall-foot)
            s32 k = x->motion == S4M_WALK_SLOW ? 0 : x->motion == S4M_WALK_MIDDLE ? 1 : x->motion == S4M_WALK_FAST ? 2 : -1;
            bool wl = k >= 0 && in_window(fp(w, e, 270 + 2 * (u32)k), fp(w, e, 271 + 2 * (u32)k), x->frame);
            sm4sh_change_motion(w, e, wl ? S4M_WALK_FALL_L : S4M_WALK_FALL_R, 0.0F, 1.0F);
        } else if (sm4sh_msc_s4s_fighter(w, e) && prev == sm4sh_char(w, e)->msc_first + 19) {   // (the fall out of Sonic's Spring Jump plays FallSpecial: sp_sonic_hi_spring 431)
            sm4sh_change_motion(w, e, S4M_FALL_SPECIAL, 0.0F, 1.0F);
        } else {
            sm4sh_change_motion(w, e, S4M_FALL, 0.0F, 1.0F);
        }
        break;
    }
    case S4ST_FALL_AERIAL:
        sm4sh_change_kinetic(w, e, S4KT_MOTION_FALL);
        sm4sh_change_motion(w, e, S4M_FALL_AERIAL, 0.0F, 1.0F);
        break;
    case S4ST_FALL_SPECIAL: {   // the helpless fall after an (approximate) special: drift, no jumps or attacks
        sm4sh_change_kinetic(w, e, S4KT_MOTION_FALL);
        // the fall's init (msc script_581, Fall / FallAerial / FallSpecial's line 3) scales the control energy's top x speed by instance float 1
        // when it isn't 1 (sys 0x10 selector 6, mul_x_speed_max): an up special leaves its FallSpecial factor there, Mario's Super Jump Punch
        // 0.6, so his drift tops out at 0.69 (es_mario_upb_hold 368 ..; claim sm4sh.fall-special.x-max-mul)
        {
            const f32 mul = sm4sh_msc_ifloat(e, 1);
            Sm4shEnergy *ce = &sm4sh_ext(e)->en[S4_KE_CONTROL];
            if (mul > 0.0F && mul != 1.0F && ce->stable[0] >= 0.0F) ce->stable[0] *= mul;
        }
        // Dedede's file has its own FallSpecial pre (script_2307: kinetic 0x65): he falls at 2.0, not his 1.95 (sp_dedede_hi_flick 448
        // .. 469 after SpecialAirHiTurn; claim sm4sh.dedede.fall-special-speed)
        const char *kn = sm4sh_kind_name(sm4sh_char(w, e)->base.kind);
        if (kn && !strcmp(kn, "dedede")) sm4sh_ext(e)->en[S4_KE_GRAVITY].stable[1] = 2.0F;
        // out of Rosalina's Launch Star drift (0x15B) the speed across goes on losing her up special row's column 14 (0.02) a tick, not her air
        // friction's 0.01 (sp_rosetta_hi 454 .. 463: 0.499, 0.479 ..; claim sm4sh.rosetta.launch-star)
        const Sm4shChar *fc = sm4sh_char(w, e);
        if (kn && !strcmp(kn, "rosetta") && prev == fc->msc_first + 9 && fc->nvl > 14 && fc->vl[14].per > 14)
            sm4sh_ext(e)->en[S4_KE_CONTROL].brake[0] = sm4sh_vl(w, e, fc, 14, 14);
        sm4sh_change_motion(w, e, S4M_FALL_SPECIAL, 0.0F, 1.0F);
        break;
    }
    case S4ST_LANDING_FALL_SPECIAL: {
        sm4sh_change_kinetic(w, e, S4KT_MOTION);
        // after an approximate up special the landing lasts the lag its script stored in the instance float 0 (Marth's
        // SpecialHi: the vl row's column 1, 19: the 30-frame animation runs at 30 / 19; claim sm4sh.special.landing-lag)
        f32 lag = sm4sh_msc_ifloat(e, 0x33u) > 0.0F ? sm4sh_msc_ifloat(e, 0x33u) : sm4sh_msc_ifloat(e, 0u), rate = 1.0F;   // (0x33: air_group)
        if (lag >= 2.0F && sm4sh_char(w, e)->msc) {
            // (the animation's own length: Marth's 30 frames, Little Mac's 29 at his lag of 30; claim sm4sh.special.landing-lag)
            const Sm4shMotionDef *lm = sm4sh_motion_def(w, e, S4M_LANDING_FALL_SPECIAL);
            f32 len = lm && lm->end > 1.0F ? lm->end : 30.0F;
            rate = len / lag;
        }
        sm4sh_change_motion(w, e, S4M_LANDING_FALL_SPECIAL, 0.0F, rate);
        break;
    }
    case S4ST_LANDING: landing_init(w, e, false); break;
    case S4ST_LANDING_LIGHT: landing_init(w, e, true); break;
    case S4ST_SQUAT:   // ref: msc script_593 (pre), 599, 622 (init: no drop through pending)
        sm4sh_change_kinetic(w, e, S4KT_MOTION);
        sm4sh_change_motion(w, e, S4M_SQUAT, 0.0F, 1.0F);
        x->pass_count = -1;
        break;
    case S4ST_PASS:   // ref: msc script_671 (pre: UNIQ), 678, 681 (init: common 161 frames on the platform)
        sm4sh_change_kinetic(w, e, S4KT_UNIQ);
        sm4sh_change_motion(w, e, S4M_PASS, 0.0F, 1.0F);
        x->pass_count = (s32)cp(w, e, CP_PASS_FRAMES);
        break;
    case S4ST_OTTOTTO:   // ref: msc script_1019 (pre: RESET_NORMAL), 1022
        sm4sh_change_kinetic(w, e, S4KT_RESET_NORMAL);
        sm4sh_change_motion(w, e, S4M_OTTOTTO, 0.0F, 1.0F);
        break;
    case S4ST_OTTOTTO_WAIT:   // ref: msc script_1024
        sm4sh_change_kinetic(w, e, S4KT_RESET_NORMAL);
        sm4sh_change_motion(w, e, S4M_OTTOTTO_WAIT, 0.0F, 1.0F);
        break;
    case S4ST_SQUAT_WAIT:
        sm4sh_change_kinetic(w, e, S4KT_MOTION);
        sm4sh_change_motion(w, e, S4M_SQUAT_WAIT, 0.0F, 1.0F);
        break;
    case S4ST_SQUAT_RV:
        sm4sh_change_kinetic(w, e, S4KT_MOTION);
        sm4sh_change_motion(w, e, S4M_SQUAT_RV, 0.0F, 1.0F);
        break;
    case S4ST_SQUAT_F: case S4ST_SQUAT_B:   // ref: msc script_595 / 596 (pre: kinetic 0xE, the root motion), 611 / 613, 626
        sm4sh_change_kinetic(w, e, S4KT_MOTION_LOOP);
        sm4sh_change_motion(w, e, status == S4ST_SQUAT_F ? S4M_SQUAT_F : S4M_SQUAT_B, 0.0F, 1.0F);
        crawl_init(w, e);
        break;
    case 0xC9:   // (Pac-Man's trampoline: its touch sets him up and its ride holds him, sm4sh_art_dhj.c sm4sh_artd_tramp_touch / _ride;
    case 0xCA:   // another fighter's jump off it the same, claim sm4sh.pacman.trampoline-other)
        break;
    default:
        if (sm4sh_cargo_enter(w, e, status)) break;
        if (sm4sh_tread_enter(w, e, status) || sm4sh_wall_enter(w, e, status) || sm4sh_tether_enter(w, e, status)) break;
        if (sm4sh_rebirth_enter(w, e, status) || sm4sh_cliff_enter(w, e, status)) break;
        if (sm4sh_attack_enter(w, e, status) || sm4sh_damage_enter(w, e, status)) break;
        if (sim_warn_once(w, S4_WARN_STATUS | (u32)status))
            fprintf(stderr, "sm4sh: status 0x%x (%s) not implemented\n", status,
                    sm4sh_status_name(status) ? sm4sh_status_name(status) : "?");
        break;
    }
    if (gekkouga_sneak_on(w, e) && sm4sh_work_int(w, e, GK_SNEAK_TICK) == (s32)w->tick) x->rate = 0.75F;   // (Shadow Sneak's press: below)
}

// --- exec ----------------------------------------------------------------------------------------------------

// ref: msc script_492 (with 493/562): the short hop — a button jump released, or a stick jump
// below common 34; then on the motion's last frame the fighter leaves the ground with the jump's
// energies and main changes to Jump (transition term 0x99).
static void jump_squat_exec(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (sm4sh_sflag(x, S4_SF_JUMP_BUTTON) ? !(x->pad.button & 0x4) : x->pad.stick[1] < cp(w, e, SM4SH_CP_JUMP_NEUTRAL_Y))
        sm4sh_sflag_set(x, S4_SF_JUMP_MINI, true);
    const Sm4shMotionDef *m = mdef(w, e, x->motion);
    if (m && x->frame + x->rate >= m->end) {
        sm4sh_set_situation(w, e, SM_AIR);
        sm4sh_change_kinetic(w, e, S4KT_JUMP);
        x->sf[7] = 1.0F;   // transition term 0x1E000099
    }
}

// ref: msc script_581 (init) / 582 (exec): a fall's lean. Its smoothed stick follows the stick's x by
// common 41 (0.1) of the difference a frame; past common 42 (0.05) the fall plays FallF (the stick along the
// facing) or FallB as a second motion weighted by it, the fall's own motion by the rest. Only on the fall's
// own motion (a run-off's or walk-off's plays alone: the probe). Claim sm4sh.anim.fall-lean.
enum { CP_FALL_LEAN_RATE = 41, CP_FALL_LEAN_MIN = 42 };
static void fall_lean(World *w, Entity *e, s32 base, s32 kf, s32 kb)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (x->motion != base) return;
    f32 l = x->lean;
    l = l + (x->pad.stick[0] - l) * cp(w, e, CP_FALL_LEAN_RATE);
    x->lean = l;
    f32 a = sm_absf(l);
    if (a < cp(w, e, CP_FALL_LEAN_MIN)) {
        x->lean_motion = -1;
        x->lean_w = 0.0F;
        return;
    }
    x->lean_motion = l * lr(e) > 0.0F ? kf : kb;
    x->lean_w = a;
}

// Ryu's own TurnDash main (script_2256, line 1 of status 7) holds the Dash until the status has run a fighter-specific number of
// frames (the group-4 float 8: 5.0 in the recording of S4-17, the Dash starting on the 5th tick; claim sm4sh.ryu.turndash-delay);
// the common script_727 starts it on the first tick the conditions hold.
static f32 turn_dash_delay(World *w, Entity *e)
{
    const char *kn = sm4sh_kind_name(sm4sh_char(w, e)->base.kind);
    return kn && !strcmp(kn, "ryu") ? 5.0F : 0.0F;
}

// The tick of Fly on which the facing follows the stick (claim sm4sh.fly.turn): 6 in the recordings of Meta Knight, Pit, Dedede,
// Charizard and Jigglypuff, 9 for Kirby (the first Fly jump, motion 0x1F; the later motions' ticks are not recorded).
static u32 fly_turn_age(World *w, Entity *e)
{
    const char *kn = sm4sh_kind_name(sm4sh_char(w, e)->base.kind);
    return kn && !strcmp(kn, "kirby") ? 9 : 6;
}

// ref: msc script_760: a countdown (turn frames) before the turn counts as done (flags E, F).
// --- the run's turn (TurnRun 8 / TurnRunBrake 9; ref: msc scripts 707, 729 .. 731, 762 .. 764; claim sm4sh.run.turn-run) ---
// Out of the Run with the stick pushed back past common 0x14 (-0.375). The dash's speed (fighter_param 8) goes on in the control energy, the
// fighter turned from the next tick; each tick the stick's acceleration (fighter_param 9 x the stick + 10 the way it is held: Mario's 0.1398 with the
// stick full back) or, the stick let go, the ground friction (fighter_param 7) to rest. The motion's ON_FLAG 0x2100000D (TurnRun's frame 14) holds
// it there until the speed has turned or stopped; then the Run with the stick held the new way (from the motion's end), the brake (TurnRunBrake)
// with it let go. A grab one tick in is the pivot grab (CatchTurn 0x39), the speed carried in the stop energy (mech_turnrun_mario, _rel, _z1).
enum { TR_OLD_LR = 7, TR_ATK_FROM = 0x17, TR_ATK_FOR = 0x18 };   // (status floats; common params)
static void turn_run_init(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    sm4sh_change_kinetic(w, e, S4KT_UNIQ);
    x->kinetic_type = 0x1F;
    x->sf[TR_OLD_LR] = lr(e);
    x->en_on = 1u << S4_KE_DAMAGE | 1u << S4_KE_GROUND_MOVEMENT;
    x->en[S4_KE_MOTION].speed[0] = x->en[S4_KE_MOTION].speed[1] = 0.0F;
    Sm4shEnergy *ce = &x->en[S4_KE_CONTROL];
    memset(ce, 0, sizeof *ce);
    ce->reset = S4_ENERGY_OWN;
    ce->lr = (s8)e->posture.facing;
    ce->speed[0] = fp(w, e, SM4SH_FP_DASH_INITIAL) * lr(e);   // (the dash speed, not the run's: Olimar 1.4 against his run's 1.47, pikmin_pivot_1 345)
    sm4sh_energy_enable(e, S4_KE_CONTROL, true);
    sm4sh_sflag_set(x, S4_SF_0D, false);
    sm4sh_sflag_set(x, S4_SF_0E, false);
    sm4sh_change_motion(w, e, S4M_TURN_RUN, 0.0F, 1.0F);
}

static void turn_run_exec(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (e->posture.facing == (s8)x->sf[TR_OLD_LR]) e->posture.facing = (s8)-e->posture.facing;   // (turned on its second tick: 346 after 345)
    Sm4shEnergy *ce = &x->en[S4_KE_CONTROL];
    // ref: msc script_763: the motion held from the ON_FLAG until the speed along the old facing is spent (read before this tick's step: the
    // speed reaching 0 at 379 lets the motion go at 380, mech_turnrun_mario_rel)
    if (sm4sh_sflag(x, S4_SF_0D)) {
        if (!sm4sh_sflag(x, S4_SF_0E)) {
            x->rate = 0.0F;
            sm4sh_sflag_set(x, S4_SF_0E, true);
        } else if (x->sf[TR_OLD_LR] * ce->speed[0] <= 0.0F) {
            x->rate = 1.0F;
            sm4sh_sflag_set(x, S4_SF_0D, false);
        }
    }
    const f32 sx = x->pad.stick[0];
    if (sx != 0.0F) {
        ce->speed[0] += (sx > 0.0F ? fp(w, e, 10) : -fp(w, e, 10)) + sx * fp(w, e, 9);
    } else {
        const f32 fr = fp(w, e, SM4SH_FP_GROUND_FRICTION), v = ce->speed[0];
        ce->speed[0] = v > fr ? v - fr : v < -fr ? v + fr : 0.0F;
    }
}

static void turn_exec(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    sm4sh_sflag_set(x, S4_SF_0E, false);
    if (x->sf[1] > 0.0F) {
        x->sf[1] -= 1.0F;
    } else if (!sm4sh_sflag(x, S4_SF_0F)) {
        sm4sh_sflag_set(x, S4_SF_0F, true);
        sm4sh_sflag_set(x, S4_SF_0E, true);
    }
    // ref: msc script_760 (the exec of Turn and TurnDash): the stick past the dash line (common 7) the new way within the dash flick (x flick count
    // under common 8) makes the dash due (flag 0x2100000D), which Turn's main (script_725) takes into Dash once the turn's frames are out (flag 0x0E).
    // A Turn begun with the stick at 0.3 and flicked on to full the next tick dashes on the tick after (mech_dash_lines_captain 460 / 540); without it
    // the turn ran to its end and walked (playtest 2026-12-28 18:36 "dash parsing"; claim sm4sh.turn.dash-due)
    if (x->pad.stick[0] * -x->sf[0] > cp(w, e, SM4SH_CP_DASH_STICK_X) && (f32)x->pad.flick[0] < cp(w, e, SM4SH_CP_DASH_FLICK_X))
        sm4sh_sflag_set(x, S4_SF_0D, true);
}

// ref: msc script_623 (Squat's exec): a drop through becomes due common 105 frames after the
// stick went down past common 102 within common 103 frames of its flick, on a drop-through floor.
// --- the crawl (SquatF 0x13 / SquatB 0x14; msc scripts 595 / 596, 611 .. 614, 626 .. 631; claim sm4sh.squat.crawl) ---
enum { FP_CAN_CRAWL = 283, CP_CRAWL_F_MIN = 27, CP_CRAWL_F_MAX = 28, CP_CRAWL_B_MIN = 29, CP_CRAWL_B_MAX = 30, CP_CRAWL_EASE = 2 };

// The crawl's top speeds, forward and back (sys 0x17 selector 0, ids 0x16 / 0x17: values the scripts read by a bare index; the native table they come
// from is not read): 0.7 and 0.5 for both recorded fighters (Sheik and Pikachu, mech_crawl_sheik / _pikachu 420, 480), taken for every crawler. The
// exec converts by the forward one in both directions (script_629), the init by its own (script_627).
#define CRAWL_SPEED_F 0.7F
#define CRAWL_SPEED_B 0.5F
static f32 crawl_speed(World *w, Entity *e, bool back) { (void)w, (void)e; return back ? CRAWL_SPEED_B : CRAWL_SPEED_F; }

// ref: msc script_630: the stick's share of the top speed: 0.5 under the crawl's first threshold, 1 past its second, between them linear
static f32 crawl_target(World *w, Entity *e)
{
    const Sm4shExt *x = sm4sh_cext(e);
    const bool fwd = x->status == S4ST_SQUAT_F;
    const f32 s = x->pad.stick[0] * (f32)e->posture.facing;
    const f32 lo = cp(w, e, fwd ? CP_CRAWL_F_MIN : CP_CRAWL_B_MIN), hi = cp(w, e, fwd ? CP_CRAWL_F_MAX : CP_CRAWL_B_MAX);
    if (fwd ? s < lo : s > lo) return 0.5F;
    if (fwd ? s > hi : s < hi) return 1.0F;
    const f32 d = hi - lo;
    return sm_absf(d) > 0.0F ? (s - lo) / d * 0.5F + 0.5F : 1.0F;
}

// ref: msc script_626 (the crawl's init): the share of the top speed from the speed now (0 against the facing), and the motion rate at the top speed:
// the top speed over the motion's root place per frame (its TransN at the end over the end frame, sys 0x13 / 0x12 selector 0; 20 under 0.5)
static void crawl_init(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    const f32 top = crawl_speed(w, e, x->status == S4ST_SQUAT_B);
    f32 v[2];
    sm4sh_sum_speed(e, v);
    x->sf[6] = v[0] * (f32)e->posture.facing < 0.0F ? 0.0F : v[0] / top;
    const s32 mk = x->status == S4ST_SQUAT_F ? S4M_SQUAT_F : S4M_SQUAT_B;
    const Sm4shMotionDef *m = mdef(w, e, mk);
    const f32 end = m && m->end > 0.0F ? m->end : 1.0F;
    // (the root's place at the end frame along the model's z, its forward: Pikachu's SquatF 9.672 at 16, which starts off 0; Sheik's 10.4 at 20)
    f32 len = sm4sh_trans_at(w, e, mk, end).z;
    if (sm_absf(len) < 0.5F) len = 20.0F;
    x->sf[7] = sm_absf(top / (len / end));
}

// ref: msc script_629 / 631 (the crawl's exec): the share moves toward the stick's (walk acceleration over the top speed, eased by common 2 as it
// nears it; the ground friction over the top speed toward 0), the motion's rate is the share x the rate at the top speed (the root motion carries it:
// mech_crawl_sheik 421 .. 468)
static void crawl_exec(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    const f32 top = crawl_speed(w, e, false), cur = x->sf[6], tgt = crawl_target(w, e);
    const f32 base = fp(w, e, 2) / top, mul = fp(w, e, 1) / top, fric = fp(w, e, SM4SH_FP_GROUND_FRICTION) / top;
    f32 d = tgt * mul;
    d = tgt > 0.0F ? d + base : d - base;
    f32 q = cur / tgt;
    if (q > 0.0F && q < 1.0F) d = (1.0F - q) * cp(w, e, CP_CRAWL_EASE) * d;
    if (tgt == 0.0F) {
        d = sm_absf(fric) > sm_absf(cur) ? -cur : cur > 0.0F ? -fric : fric;
    } else if (d > 0.0F) {   // (past the share: the friction back, not below it)
        if (cur + d > tgt) {
            d = -fric;
            if (cur + d < tgt) d = tgt - cur;
        }
    } else if (cur + d < tgt) {
        d = fric;
        if (cur + d > tgt) d = tgt - cur;
    }
    x->sf[6] = cur + d;
    x->rate = sm_absf(x->sf[6] * x->sf[7]);
}

static bool crawl_start(World *w, Entity *e, bool from_back)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (fp(w, e, FP_CAN_CRAWL) != 1.0F) return false;
    const f32 s = x->pad.stick[0] * (f32)e->posture.facing;
    // (G31 0x400 / 0x800, the stick held along / against the facing past the crawl's first thresholds: mech_crawl_sheik 420, 480)
    // (the stick's commands stay for the crawl's first main: the game's command word is latched again from the stick there, so a dash flick that
    // started the crawl dashes at once, mech_crawl_sheik_dtilt 420)
    if (!from_back && s <= cp(w, e, CP_CRAWL_B_MIN)) { change(e, S4ST_SQUAT_B, false); return true; }
    if (from_back && s >= cp(w, e, CP_CRAWL_F_MIN)) { change(e, S4ST_SQUAT_F, false); return true; }
    return false;
}

static void squat_exec(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    s32 v = x->pass_count;
    if (v > 0) x->pass_count--;
    if (v == -1 && x->pad.stick[1] <= cp(w, e, CP_PASS_STICK_Y) && (f32)x->pad.flick[1] < cp(w, e, CP_PASS_FLICK) &&
        (e->coll.floor_flags & SM_SURF_PASS))
        x->pass_count = (s32)cp(w, e, CP_PASS_DELAY);
}

void sm4sh_status_exec(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    sm4sh_msc_robot_tick(w, e);   // (R.O.B.'s Robo Beam charge: sm4sh_msc_sys.c)
    if (sm4sh_msc_status(w, e, x->status)) {   // a special: its MSC (the system line, the status's exec line)
        sm4sh_msc_robot_charge(w, e);   // (R.O.B.'s Gyro charge: the game's code, sm4sh_msc_sys.c)
        sm4sh_item_peel_tick(w, e);     // (Diddy Kong's Banana Peel: the game's code, sm4sh_item.c)
        sm4sh_msc_exec(w, e);
        return;
    }
    switch (x->status) {
    case S4ST_SQUAT: squat_exec(w, e); break;
    case S4ST_SQUAT_F: case S4ST_SQUAT_B: crawl_exec(w, e); break;
    case S4ST_PASS: if (x->pass_count > 0) x->pass_count--; break;   // ref: msc script_682
    case S4ST_WALK: walk_exec(w, e); break;
    case S4ST_RUN: run_exec(w, e); break;
    case S4ST_TURN_RUN: turn_run_exec(w, e); break;
    case S4ST_RUN_BRAKE: run_brake_exec(w, e); break;
    case S4ST_JUMP_SQUAT: jump_squat_exec(w, e); break;
    case S4ST_TURN: case S4ST_TURN_DASH: turn_exec(w, e); break;
    case S4ST_FALL: fall_lean(w, e, S4M_FALL, 37, 38); break;
    case S4ST_FALL_AERIAL: fall_lean(w, e, S4M_FALL_AERIAL, 40, 41); break;
    case S4ST_FALL_SPECIAL: fall_lean(w, e, S4M_FALL_SPECIAL, 43, 44); break;
    default:
        if (sm4sh_cargo_exec(w, e)) break;
        if (sm4sh_tread_exec(w, e) || sm4sh_wall_exec(w, e) || sm4sh_tether_exec(w, e)) break;
        if (sm4sh_rebirth_exec(w, e) || sm4sh_cliff_exec(w, e)) break;
        if (!sm4sh_attack_exec(w, e)) sm4sh_damage_exec(w, e);
        break;
    }
}

// --- main (transitions) -----------------------------------------------------------------------------------

// Greninja's Shadow Sneak on the ground (claim sm4sh.gekkouga.shadow-sneak). His G23 check (gekkouga.mscsb script_2378, run by his ground
// statuses' transition checks before their own) takes the side special command as the start of a hold: it raises his instance flag 0x2000007C,
// keeps the way the stick points (float 0x36: his facing, turned when the stick is back past his 0x6000003, which the systraces read 0.3),
// shuts his attacks', specials' and jumps' transition terms while the flag is up, and brakes a dash or a run (Dash, Run, TurnRun -> RunBrake)
// and drops a shield (-> GuardOff);
// a walk or a stand goes on (sp_gekkouga_s_wait_h12: Walk at 380, Wait from 381). The game's own code then starts the strike's first status
// (0x153) as B is let go, 5 ticks after the press at the soonest, and puts the shadow's end, where 0x15B puts him, in floats 0x31 / 0x32: the
// press's ticks n to that start make a travel of 3.2 + 1.2 n, at most 70 (his vl group 13 row 0: 5, ..., 1.2, 70, 90; the 3.2 fitted):
// sp_gekkouga_s_wait_tap (n 5: 9.2), _h12 (12: 17.6), _h30 (30: 39.2), sp_gekkouga_s_tap (5, out of a dash's brake: 9.2), sp_gekkouga_s_hold
// (60: 70). The press's tick is kept here (a native int of ours, 0x10FF0050). R10-S4-FIGHTLEFT's recordings: a hold past 90 starts it too (the
// row's 90: gk_s_h120, 0x153 at 470); the stick back past 0.3 sends the shadow behind him (gk_s_back_h12); a walk into the floor's end teeters
// (Ottotto, OttottoWait) and the hold goes on there (gk_s_walkoff); the shadow's end stops at the floor's end, 0.09 short of it (-86.9 on Final
// Destination's -86.99: gk_s_back_h60, gk_s_walkoff); his walk's motion energy reads 0.75 of itself while the flag is up (sm4sh_kinetic.c). In
// the air the press is a hold as well (gk_s_air_tap: B at 392, 0x153 at 397 as B was let go; gk_s_air_hold: the jump goes on with its drift, he
// lands (LandingLight) and the strike starts on the ground at the release, 430, by the same travel); there 0x15B keeps his height (set_pos,
// sm4sh_msc_sys.c). A walk off the floor keeps the hold in the fall, at half his air speed and with no ledge catch (gk_s_walkoff2; sm4sh_kinetic.c
// control_update, air_rest). Which other statuses end the hold (a hit, a grab) is unrecorded: anything but these ends it (assumed). Claim
// sm4sh.gekkouga.shadow-sneak.
static bool gekkouga_sneak(World *w, Entity *e)
{
    const Sm4shChar *ch = sm4sh_char(w, e);
    if (!ch->msc || !(ch->msc_specials & 2) || strcmp(ch->base.name, "gekkouga")) return false;
    Sm4shExt *x = sm4sh_ext(e);
    const s32 st = x->status;
    // (a jump status on the tick it lands, before its landing, still holds: gk_s_air_hold 416)
    const bool ground = x->next_status < 0 &&
                        (st <= S4ST_TURN_RUN_BRAKE || (st >= S4ST_SQUAT && st <= S4ST_SQUAT_RV) || (st >= S4ST_GUARD_ON && st <= S4ST_GUARD_DAMAGE) ||
                         st == S4ST_LANDING || st == S4ST_LANDING_LIGHT || st == S4ST_OTTOTTO || st == S4ST_OTTOTTO_WAIT);
    const bool air = x->next_status < 0 && st >= S4ST_JUMP && st <= S4ST_FALL_AERIAL && st != S4ST_FLY;
    const bool held = sm4sh_work_flag(w, e, GK_SNEAK_FLAG);
    if (!ground && !air) {
        if (held) sm4sh_work_flag_set(w, e, GK_SNEAK_FLAG, false);
        return false;
    }
    if (!held) {
        if (!(x->pad.cmd & S4_CMD_SPECIAL_S)) return false;
        sm4sh_work_flag_set(w, e, GK_SNEAK_FLAG, true);
        sm4sh_work_int_set(w, e, GK_SNEAK_TICK, (s32)w->tick);
        const f32 back = -x->pad.stick[0] * (f32)e->posture.facing;
        sm4sh_work_ifloat_set(w, e, GK_SNEAK_WAY, back > 0.3F ? (f32)-e->posture.facing : (f32)e->posture.facing);
        x->pad.cmd &= ~S4_CMD_SPECIAL_S;
        // (the motion goes on at 0.75 from the press: a status that sets its own rate each tick (Walk) takes it back the next tick, a jump
        // keeps it to its end, gk_s_air_hold 392 .. 415; R10-S4-FIGHTLEFT)
        x->rate = 0.75F;
        if (st == S4ST_DASH || st == S4ST_RUN || st == S4ST_TURN_RUN) { change(e, S4ST_RUN_BRAKE, false); return true; }
        if (st == S4ST_GUARD_ON || st == S4ST_GUARD || st == S4ST_GUARD_DAMAGE) { change(e, S4ST_GUARD_OFF, false); return true; }
    } else {
        const s32 n = (s32)w->tick - sm4sh_work_int(w, e, GK_SNEAK_TICK);   // (a tick's second main, after a change, counts once)
        if ((n >= 5 && !(x->pad.button & 0x2)) || n >= 90) {
            f32 travel = 3.2F + 1.2F * (f32)n;
            if (travel > 70.0F) travel = 70.0F;
            f32 way = 0.0F;
            for (u32 i = 0; i < 8; i++)
                if (x->mw.ifloat_id[i] == GK_SNEAK_WAY + 1) way = x->mw.ifloat[i];
            if (way == 0.0F) way = (f32)e->posture.facing;
            f32 to = e->posture.pos.x + way * travel, end;
            if (e->situation == SM_GROUND && sm4sh_floor_end(w, e, way > 0.0F ? 1 : -1, &end)) {
                end -= way * 0.09F;
                if ((to - end) * way > 0.0F) to = end;
            }
            sm4sh_work_ifloat_set(w, e, 0x31u, to);
            sm4sh_work_ifloat_set(w, e, 0x32u, 0.0F);
            sm4sh_work_flag_set(w, e, GK_SNEAK_FLAG, false);
            change(e, ch->msc_first + 1, true);
            return true;
        }
    }
    // (the terms its flag shuts: the attacks, the specials, the jumps, the dash; the walk, the turn and the squat stay)
    // ref: gekkouga.mscsb script_2378's tail, each tick the flag is up: in a Turn (status 6) or a Turn Dash (7) it takes flag 0x2100000D down, the
    // dash the turn's exec made due (script_760), so the turn's main (script_725 / 727) doesn't go on into a Dash: he turns and walks, never dashes,
    // while he holds the button (playtest 2026-12-30 15:24 note 3: our Turn dashed at 5679 and ran under the hold)
    if (st == S4ST_TURN || st == S4ST_TURN_DASH) sm4sh_sflag_set(x, S4_SF_0D, false);
    x->pad.cmd &= ~(u32)(S4_CMD_TURN_DASH | S4_CMD_DASH | S4_CMD_JUMP_BUTTON | S4_CMD_JUMP | S4_CMD_ATTACK_N | S4_CMD_ATTACK_S4 | S4_CMD_CATCH |
                         S4_CMD_ATTACK_S3 | S4_CMD_ATTACK_HI3 | S4_CMD_ATTACK_LW3 | S4_CMD_ATTACK_HI4 | S4_CMD_ATTACK_LW4 | S4_CMD_ATTACK_AIR |
                         S4_CMD_SPECIAL_N | S4_CMD_SPECIAL_S | S4_CMD_SPECIAL_HI | S4_CMD_SPECIAL_LW);
    return false;
}

void sm4sh_status_main(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (!sm4sh_msc_status(w, e, x->status) && gekkouga_sneak(w, e)) return;
    if (sm4sh_msc_status(w, e, x->status)) {   // a special: its MSC (the system control, the status's main)
        // Yoshi's Egg Roll hop comes down into the roll (0x15C -> 0x159) on the tick it meets the floor: the game's code, no MSC call
        // (sp_yoshi_s_roll 409 -> 410; claim sm4sh.yoshi.roll-land)
        if (sm4sh_msc_s4y_roll_status(w, e) == 7 && e->situation == SM_GROUND && sm4sh_work_int(w, e, 0x10FF0009u) == 3) sm4sh_msc_s4y_roll_bounce_land(w, e);
        if (sm4sh_msc_s4y_roll_status(w, e) == 10 && e->situation == SM_GROUND && x->next_status < 0) x->next_status = sm4sh_char(w, e)->msc_first + 7;
        sm4sh_msc_s4y_roll_main(w, e);   // (and the roll's own end after its length, its turn and the turn's end: sm4sh_msc_sys_s4y.c)
        // (and Yoshi Bomb's drop lands into its landing (0x15F) on the tick it meets the floor: sp_yoshi_lw_hit 429 -> 430)
        if (sm4sh_msc_s4y_bomb_drop_status(w, e) && e->situation == SM_GROUND && x->next_status < 0) x->next_status = sm4sh_char(w, e)->msc_first + 13;
        sm4sh_msc_main(w, e);
        sm4sh_artm_pump_step(w, e);   // (Mario's F.L.U.D.D. shooting: the pump's own work, after his main; sm4sh_art_more.c)
        sm4sh_msc_approx_watchdog(w, e);
        return;
    }
    f32 s = x->pad.stick[0] * lr(e);
    bool air = e->situation == SM_AIR;
    switch (x->status) {
    case S4ST_ENTRY:
        if (x->motion_ended) change(e, S4ST_WAIT, false);
        break;
    case S4ST_WAIT:   // ref: msc script_675/676/677
        if (air) { change(e, S4ST_FALL, false); break; }
        if (ground_group(w, e, 0)) break;
        if (ground_ottotto(w, e)) break;
        if (x->motion_ended || x->motion_looped) wait_next_motion(w, e);   // the idle motions loop
        break;
    case S4ST_WALK:   // ref: msc script_711
        if (air) { change(e, S4ST_FALL, false); break; }
        if (ground_group(w, e, G_NO_TURN | G_NO_WALK)) break;
        if (ground_ottotto(w, e)) break;
        if (s < cp(w, e, SM4SH_CP_WALK_STICK_X)) change(e, S4ST_WAIT, false);
        break;
    case S4ST_TURN:
        if (air) { change(e, S4ST_FALL, false); break; }
        if (x->motion_ended) { change(e, S4ST_WAIT, false); break; }
        if (ground_group(w, e, G_NO_TURN | G_NO_DASH | G_NO_WALK)) break;
        // ref: msc script_725: after the ground group, the dash made due by the exec (flags 0x0E and 0x0D, the stick still past the dash line the new
        // way) -> Dash (script_16(3, 1))
        if (sm4sh_sflag(x, S4_SF_0E) && sm4sh_sflag(x, S4_SF_0D) && x->pad.stick[0] * -x->sf[0] >= cp(w, e, SM4SH_CP_DASH_STICK_X))
            change(e, S4ST_DASH, true);
        break;
    case S4ST_TURN_DASH:   // ref: msc script_727: the stick still forward past the dash threshold -> Dash
        if (air) { change(e, S4ST_FALL, false); break; }
        // ref: msc script_727 / Ryu's script_2256 call script_704 first: the ground group (specials, attacks, jumps, squat; as the Turn's) and the stick to
        // the other way's Wait; sp_ryu_n_cmd_half 323: the stick down out of a Turn Dash squats; claim sm4sh.turndash.group
        if (ground_group(w, e, G_NO_TURN | G_NO_DASH | G_NO_WALK)) break;
        if (sm4sh_sflag(x, S4_SF_0E) && sm4sh_sflag(x, S4_SF_0D) &&
            x->pad.stick[0] * -x->sf[0] >= cp(w, e, SM4SH_CP_DASH_STICK_X)) {
            f32 delay = turn_dash_delay(w, e);
            if (delay <= 0.0F) {
                change(e, S4ST_DASH, true);
                break;
            }
            sm4sh_sflag_set(x, S4_SF_TURN_DASH_DUE, true);   // (flag 0x21000011: the dash is due, Ryu's script_2256)
        }
        if (sm4sh_sflag(x, S4_SF_TURN_DASH_DUE) && (f32)x->status_age >= turn_dash_delay(w, e)) {
            change(e, S4ST_DASH, true);
            break;
        }
        if (ground_jump(w, e)) break;
        if (x->motion_ended) change(e, S4ST_WAIT, false);
        break;
    case S4ST_DASH:   // ref: msc script_716
        if (air) { change(e, S4ST_FALL, false); break; }
        if (cmd(e, S4_CMD_TURN_DASH)) { change(e, S4ST_TURN_DASH, true); break; }
        if (cmd(e, S4_CMD_DASH) && x->frame >= cp(w, e, SM4SH_CP_RE_DASH_FRAME)) { change(e, S4ST_DASH, true); break; }
        // ref: msc script_716 (`G24 & 0x2000` with transition term 0x63 -> script_16(0x153, 1)): the side special command out of a Dash starts SpecialS
        // (sp_ryu_hi_cmd 326: the stick at (0.7, -0.7) with B in a Dash; claim sm4sh.dash.special-s)
        if (cmd(e, S4_CMD_SPECIAL_S) && sm4sh_char(w, e)->msc && (sm4sh_char(w, e)->msc_specials & 2)) {
            if (side_turns(w, e) && x_stick_back(e)) e->posture.facing = -e->posture.facing;
            change(e, sm4sh_char(w, e)->msc_first + 1, true);
            break;
        }
        if (sm4sh_dash_attack_group(w, e)) break;   // the dash attack, the up smash (frontend play)
        if (ground_jump(w, e)) break;
        if ((x->terms & S4_TERM_DASH_TO_RUN) && s >= cp(w, e, SM4SH_CP_RUN_STICK_X)) { change(e, S4ST_RUN, false); break; }
        // ref: msc script_695: the dash's teeter test waits for its motion's end (Fox's dash, let
        // go, stops at a platform's end and teeters when the Dash motion ends)
        if (x->motion_ended && ground_ottotto(w, e)) break;
        if (x->motion_ended) change(e, S4ST_WAIT, false);
        break;
    case S4ST_RUN:   // ref: msc script_718
        if (air) { change(e, S4ST_FALL, false); break; }
        if (special_group(w, e, false)) break;   // (script_718 -> 40)
        if (sm4sh_dash_attack_group(w, e)) break;   // (frontend play)
        if (ground_jump(w, e)) break;
        if (s <= cp(w, e, CP_TURN_RUN_STICK_X)) { change(e, S4ST_TURN_RUN, true); break; }   // ref: msc script_718 (term 0x1E000030)
        if (s < cp(w, e, SM4SH_CP_RUN_STICK_X)) change(e, S4ST_RUN_BRAKE, false);
        break;
    case S4ST_TURN_RUN:   // ref: msc script_730
        if (air) { change(e, S4ST_FALL, false); break; }
        if (special_group(w, e, false)) break;
        // the attack window (status int 0x10000056 within common params 0x17 .. 0x17 + 0x18, 5 .. 13; the stick the new way, script_89): an
        // attack with a light item in the hand throws it (terms 0x1E000084 / 0x88: the item throw 0x8C, run from the fighter's file as the ground
        // group's, sm4sh_attack.c); the forward smash (term 0x1E000059, command 0x10: AttackS4Start, mech_turnrun_mario_smash); the attack
        // button is the forward tilt (term 0x1E000055: Z 4 ticks in, AttackS3, mech_turnrun_mario_z4 349; Olimar's 6, pikmin_pivot_6). The
        // shooting and heavy items' throws (terms 0x7B, 0x7D, 0x74 -> 0x94, 0x93) have no status in the sim. Claims sm4sh.run.turn-run-smash,
        // sm4sh.run.turn-run-item
        {
            const f32 k = (f32)x->status_frame + 1.0F, k0 = cp(w, e, TR_ATK_FROM), k1 = k0 + cp(w, e, TR_ATK_FOR);
            if (k >= k0 && k <= k1 && s > 0.0F) {
                if (cmd(e, S4_CMD_ATTACK_S3 | S4_CMD_ATTACK_S4) && sm4sh_item_held(w, e) && sm4sh_msc_own(w, e, S4ST_ITEM_THROW)) {
                    // (the commands stay for the throw's direction, as the ground group's; out of the turn the tilt's word is the smash's,
                    // sm4sh_artl_item_cmd)
                    change(e, S4ST_ITEM_THROW, false);
                    break;
                }
                if (cmd(e, S4_CMD_ATTACK_S4) && mdef(w, e, S4M_ATTACK_S4) && mdef(w, e, S4M_ATTACK_S4)->clip) { change(e, S4ST_ATTACK_S4_START, true); break; }
                if (cmd(e, S4_CMD_ATTACK_N | S4_CMD_ATTACK_S3 | S4_CMD_CATCH)) { change(e, S4ST_ATTACK_S3, true); break; }
            }
        }
        if (x->status_frame <= 1 && cmd(e, S4_CMD_CATCH)) { change(e, S4ST_CATCH_TURN, true); break; }   // (term 0x1E00006F, its first ticks)
        if (x->motion_ended && s >= cp(w, e, SM4SH_CP_RUN_STICK_X)) { change(e, S4ST_RUN, true); break; }
        if (sm4sh_sflag(x, S4_SF_0E) && !sm4sh_sflag(x, S4_SF_0D) && sm_absf(x->pad.stick[0]) < cp(w, e, SM4SH_CP_RUN_STICK_X)) {
            change(e, S4ST_TURN_RUN_BRAKE, true);
            break;
        }
        if (x->motion_ended) change(e, S4ST_WAIT, false);
        break;
    case S4ST_TURN_RUN_BRAKE:   // ref: msc script_732
        if (air) { change(e, S4ST_FALL, false); break; }
        if (special_group(w, e, false)) break;
        if (x->motion_ended) change(e, S4ST_WAIT, false);
        break;
    case S4ST_RUN_BRAKE:   // ref: msc script_723
        if (air) { change(e, S4ST_FALL, false); break; }
        if (special_group(w, e, false)) break;   // (script_723 -> 40)
        {
            const Sm4shMotionDef *m = mdef(w, e, x->motion);
            // (the cancel frame as CancelModule reads it, the frame about to play: a turn at the brake's frame 19 of 20, mech_wj_rise_403 334,
            // mech_cling_sheik 331; claim sm4sh.run.brake-cancel)
            if (m && m->cancel_frame > 0 && x->frame + 1.0F >= (f32)m->cancel_frame && ground_group(w, e, 0)) break;
        }
        if (sm4sh_ground_attack_group(w, e)) break;
        if (ground_jump(w, e)) break;
        if (cmd(e, S4_CMD_TURN_DASH)) { change(e, S4ST_TURN_DASH, true); break; }
        if (cmd(e, S4_CMD_DASH)) { change(e, S4ST_DASH, true); break; }
        // ref: msc script_723 -> script_695: at the brake's end a foot past the floor's end teeters before the Wait (Ottotto's previous status is
        // RunBrake: mech_dash_lines_captain 1952)
        if (x->motion_ended && ground_ottotto(w, e)) break;
        if (x->motion_ended) change(e, S4ST_WAIT, false);
        break;
    case S4ST_JUMP_SQUAT:   // ref: msc script_491: term 0x99 (JumpSquat's exec) -> Jump
        if (x->sf[7] != 0.0F) { change(e, S4ST_JUMP, false); break; }
        // the up special out of the jump squat (term 0x64, G24 & 0x4000: the special-hi command; its ground status, mech_oos_upb 401: Fox's
        // SpecialHi 0x154 with the ground motion), then the up smash (category 1's 0x8, the attack with the stick up; claim sm4sh.guard.oos)
        if (cmd(e, S4_CMD_SPECIAL_HI) && sm4sh_char(w, e)->msc && (sm4sh_char(w, e)->msc_specials >> 2 & 1)) {
            change(e, sm4sh_char(w, e)->msc_first + 2, true);
            break;
        }
        if (cmd(e, S4_CMD_ATTACK_HI4) && sm4sh_motion_def(w, e, S4M_ATTACK_HI4) && sm4sh_motion_def(w, e, S4M_ATTACK_HI4)->clip) {
            change(e, S4ST_ATTACK_HI4_START, true);
            break;
        }
        break;
    case S4ST_JUMP: case S4ST_JUMP_AERIAL: case S4ST_WALL_CLING_JUMP: case S4ST_FLY: case S4ST_FALL: case S4ST_FALL_AERIAL:
        // (claim sm4sh.fly.turn: a jump taken with the stick back turns once, a few ticks in. A stick turned back only after the jump does not
        //  turn him: Meta Knight's back air from Fly's frames 2 .. 8 stays a back air, fly_bair_metaknight_a .. d)
        if (x->status == S4ST_FLY && x->status_age == fly_turn_age(w, e) && x->sf[7] != 0.0F && x->pad.stick[0] * (f32)e->posture.facing < 0.0F)
            e->posture.facing = -e->posture.facing;
        air_dive(w, e);
        if (air_group(w, e)) break;
        if (x->motion_ended && x->status == S4ST_JUMP) change(e, S4ST_FALL, false);
        else if (x->motion_ended && (x->status == S4ST_JUMP_AERIAL || x->status == S4ST_WALL_CLING_JUMP)) change(e, S4ST_FALL_AERIAL, false);
        // ref: msc script_511: Fly's end is Fall while jumps are left, FallAerial once the last one is used
        else if (x->motion_ended && x->status == S4ST_FLY) change(e, x->jump_count >= x->jump_count_max ? S4ST_FALL_AERIAL : S4ST_FALL, false);
        // a fall's run-off or walk-off motion goes on into the Fall loop at its end (the probe: Mario's
        // RunFall, 29 frames after he ran off Final Destination)
        else if (x->motion_ended && x->status == S4ST_FALL && x->motion != S4M_FALL)
            sm4sh_change_motion(w, e, S4M_FALL, 0.0F, 1.0F);
        break;
    case S4ST_LANDING: case S4ST_LANDING_LIGHT: {
        if (air) { change(e, S4ST_FALL, false); break; }
        // the landing lag (claim sm4sh.landing.lag): LandingLight past fighter_param 39 ("soft", 1),
        // Landing past 40 ("hard", 3): Mario and Fox turn out of LandingLight on its frame 2, Fox
        // squats out of Landing on frame 4
        f32 stiff = fp(w, e, x->status == S4ST_LANDING ? SM4SH_FP_LANDING_HEAVY : SM4SH_FP_LANDING_LIGHT);
        // the motion's end comes first (Mario's LandingLight ends into Wait, whose main then
        // squats); before it, past the stiff frame, the ground group with the squat going straight
        // to SquatWait (Fox's Landing -> SquatWait)
        if (x->motion_ended) { change(e, S4ST_WAIT, false); break; }
        if (x->frame > stiff) ground_group(w, e, G_SQUAT_WAIT);
        break;
    }
    case S4ST_FALL_SPECIAL:   // the ledge, else the landing (LandingFallSpecial)
        if (e->situation == SM_GROUND) { change(e, S4ST_LANDING_FALL_SPECIAL, false); break; }
        sm4sh_cliff_check(w, e);
        break;
    case S4ST_LANDING_FALL_SPECIAL:
        if (air) { change(e, S4ST_FALL, false); break; }
        if (x->motion_ended) change(e, S4ST_WAIT, false);
        break;
    case S4ST_SQUAT:   // ref: msc script_600
        if (air) { change(e, S4ST_FALL, false); break; }
        if (x->motion_ended) { change(e, S4ST_SQUAT_WAIT, false); break; }
        if (squat_group(w, e, G_NO_DASH)) break;   // ref: msc script_602
        if (x->pass_count == 0) change(e, S4ST_PASS, false);
        break;
    case S4ST_PASS:   // ref: msc script_679 / 680: when the count runs out, drop with common 104's speed
        if (x->pass_count == 0 && !sm4sh_sflag(x, S4_SF_0D)) {   // (flag 0x2100000D: dropped)
            sm4sh_sflag_set(x, S4_SF_0D, true);
            sm4sh_change_kinetic(w, e, S4KT_MOTION_FALL);
            x->en[S4_KE_GRAVITY].speed[1] = cp(w, e, CP_PASS_SPEED_Y);
            e->coll.ignore_line = e->coll.floor_line;
            sm4sh_set_situation(w, e, SM_AIR);
            break;
        }
        if (e->situation == SM_AIR || x->pass_count == 0) {
            if (air_group(w, e)) break;
            if (x->motion_ended) change(e, S4ST_FALL, false);
        }
        break;
    case S4ST_OTTOTTO: case S4ST_OTTOTTO_WAIT: {   // ref: msc script_1021 (with 1020: no walk from the group)
        if (air) { change(e, S4ST_FALL, false); break; }
        if (ground_group(w, e, G_NO_WALK)) break;
        if (s >= 0.75F) { change(e, S4ST_WALK, true); break; }
        if (x->status == S4ST_OTTOTTO) {
            if (x->motion_ended) change(e, S4ST_OTTOTTO_WAIT, false);
        } else if (!sm4sh_is_ottotto(w, e, 0.86F) && (!sm4sh_is_ottotto(w, e, 2.75F) || x->status_frame > 120)) {
            change(e, S4ST_WAIT, false);   // (Ultimate's rule; the traces don't reach it)
        }
        break;
    }
    case S4ST_SQUAT_WAIT:
        if (air) { change(e, S4ST_FALL, false); break; }
        // (a fighter that cannot crawl dashes out of SquatWait itself: Mario, mech_squat_mario_dash 410, prev_state 0x12)
        if (squat_group(w, e, fp(w, e, FP_CAN_CRAWL) == 1.0F ? G_NO_DASH : 0)) break;   // ref: msc script_607 -> 602
        if (crawl_start(w, e, true) || crawl_start(w, e, false)) break;   // ref: msc script_607 -> 608 / 609
        if (x->pad.stick[1] > cp(w, e, SM4SH_CP_SQUAT_STICK_Y)) change(e, S4ST_SQUAT_RV, false);
        // SquatWait1 stands on its end frame (claim sm4sh.motion.hold-end): staying, the main plays it again from frame 0, no blend
        // (movement_rockman 737 / 738: frame 10, its end, then 0)
        else if (x->motion_ended) sm4sh_change_motion_ex(w, e, S4M_SQUAT_WAIT, 0.0F, 1.0F, false);
        break;
    case S4ST_SQUAT_F: case S4ST_SQUAT_B: {   // ref: msc script_612 / 614: the other way's crawl; the stick back inside the thresholds, still down -> SquatWait;
                                              // the attack button -> the down tilt; the stick up -> SquatRv
        if (air) { change(e, S4ST_FALL, false); break; }
        if (squat_group(w, e, 0)) break;   // ref: msc script_612 -> 602
        const bool fwd = x->status == S4ST_SQUAT_F;
        if (crawl_start(w, e, !fwd)) break;
        const f32 s = x->pad.stick[0] * (f32)e->posture.facing;
        if (x->pad.stick[1] <= cp(w, e, SM4SH_CP_SQUAT_STICK_Y) && s < cp(w, e, CP_CRAWL_F_MIN) && s >= cp(w, e, CP_CRAWL_B_MIN)) { change(e, S4ST_SQUAT_WAIT, true); break; }
        if (sm4sh_squat_attack_group(w, e)) break;
        if (x->pad.stick[1] > cp(w, e, SM4SH_CP_SQUAT_STICK_Y)) change(e, S4ST_SQUAT_RV, true);
        break;
    }
    case S4ST_SQUAT_RV:
        if (air) { change(e, S4ST_FALL, false); break; }
        if (special_group(w, e, false)) break;   // ref: msc script_602 -> 40
        if (x->pad.stick[1] <= cp(w, e, SM4SH_CP_SQUAT_STICK_Y)) { change(e, S4ST_SQUAT, true); break; }
        if (x->motion_ended) change(e, S4ST_WAIT, false);
        break;
    case S4ST_CLIFF_JUMP2: case S4ST_CLIFF_JUMP3:
        // ref: msc script_178: the air group from its second frame, then Fall at the motion's end
        if (x->frame > 0.0F) {
            air_dive(w, e);
            if (air_group(w, e)) break;
        }
        if (x->motion_ended) change(e, S4ST_FALL, false);
        break;
    case S4ST_DAMAGE_FALL:   // ref: msc script_817 (the air group; the tumble landing isn't simulated: Landing)
        if (e->situation == SM_GROUND) { change(e, S4ST_DOWN_BOUND, false); break; }   // ref: msc script_817: the floor -> DownBound (0x4D; the tech's 0x22 needs the shield press)
        {   // ref: msc script_816: the motion's rate (status frame + 1) / P until 1 (P = common float 288)
            f32 ramp = (f32)(x->status_frame + 1) / cp(w, e, 288);
            if (x->prev_status >= S4ST_DAMAGE_FLY && x->prev_status <= S4ST_DAMAGE_FLY_REFLECT_D) x->rate = ramp < 1.0F ? ramp : 1.0F;   // (not after the ledge: rate 1)
        }
        air_dive(w, e);
        air_group(w, e);
        break;
    case S4ST_CLIFF_ROBBED:   // ref: msc script_183: Fall at the motion's end, else the air group
        if (x->motion_ended) { change(e, S4ST_FALL, false); break; }
        air_group(w, e);
        break;
    case S4ST_REBIRTH:   // ref: msc script_230 (sm4sh_rebirth.c), then the air group
        if (sm4sh_rebirth_main(w, e)) break;
        if (x->motion_ended || x->motion_looped) wait_next_motion(w, e);   // ref: msc script_677
        if (!sm4sh_rebirth_on_platform(e)) break;
        air_group(w, e);
        break;
    default:
        if (sm4sh_cargo_main(w, e)) break;
        if (sm4sh_tread_main(w, e) || sm4sh_wall_main(w, e) || sm4sh_tether_main(w, e)) break;
        if (sm4sh_cliff_main(w, e)) break;
        if (!sm4sh_attack_main(w, e)) sm4sh_damage_main(w, e);
        break;
    }
}
