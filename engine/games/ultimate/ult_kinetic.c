// ult_kinetic.c — Ultimate's kinetic energies (KineticModule and the fighter energies), read from
// main (13.0.2) and checked against the Switch probe's per-energy speeds.
//
// A fighter's velocity is the sum of eleven energies (FIGHTER_KINETIC_ENERGY_ID_*), each with its
// own speed and update rule; the status's kinetic type decides which are on and how each is reset.
// They live in UltExt.en and are mirrored into the core's Kinetics channels (ARCHITECTURE §2.3):
//   control -> KIN_SELF, control_no_stop -> KIN_SELF_GROUND, gravity -> KIN_GAME1,
//   motion -> KIN_GAME0, stop -> KIN_GAME2, stop_no_stop -> KIN_GAME3, damage -> KIN_KNOCKBACK,
//   damage_no_stop -> KIN_KNOCKBACK_GROUND, env_wind -> KIN_WIND,
//   ground_movement -> KIN_PLATFORM, jostle -> KIN_JOSTLE.
// Vtables (main): control 0x4F88760 (update 0x6D3630, init 0x6D4060, setup 0x6D4BC0), gravity
// 0x4F88810 (0x6D5030, 0x6D5580, 0x6D5A00), motion 0x4F888B8 (0x6D5CB0, 0x6D6420, 0x6D6480), stop
// 0x4F88968 (0x6D6650, 0x6D8100, 0x6D8560). A setup call takes (reset type, speed) and ends in init.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm_player.h"
#include "sm_mii.h"
#include "ult_work.h"
#include "ult_edge_owa.h"
#include "ult_hash.h"
#include "ult_math.h"
#include "ult_article.h"
#include "ult_lua.h"
#include "ult_status.h"
#include "ult_fighters.h"
#include "ult_hit.h"
#include "ult_stage.h"
u32 ult_lua_cval(const char *name, bool *ok);   // (ult_lua_int.h: a lua_const by name)

static const u8 kChannel[ULT_KE_COUNT] = {
    KIN_GAME0, KIN_GAME1, KIN_SELF, KIN_GAME2, KIN_KNOCKBACK, KIN_WIND, KIN_PLATFORM, KIN_JOSTLE,
    KIN_SELF_GROUND, KIN_KNOCKBACK_GROUND, KIN_GAME3,
};

// Reset types (ENERGY_*_RESET_TYPE_*).
enum { CTRL_FALL_ADJUST = 0, CTRL_FALL_ADJUST_NO_CAP = 1, CTRL_DASH = 5, CTRL_TURN = 10, CTRL_DASH_BACK = 22, CTRL_MAC_UPPERCUT_FALL = 0x4D /* (the sim's own marker: the fall that ends Little Mac's Rising Uppercut) */ };
enum { MOT_GROUND_TRANS_LOOP = 0, MOT_GROUND_TRANS = 2, MOT_AIR_TRANS = 4 };
enum { STOP_GROUND = 0, STOP_AIR = 7, STOP_RUN_BRAKE = 0x13, STOP_CATCH_DASH = 0x7C };
enum { GRAV_GRAVITY = 0, GRAV_BUOYANCY = 1, GRAV_JUMP_INITIAL = 9 };

static bool on(const UltExt *x, int id) { return (x->en_on >> id) & 1; }

bool ult_kin_explicit;

void ult_energy_enable(Entity *e, s32 id, bool v)
{
    UltExt *x = ult_ext(e);
    if (v) x->en_on |= 1u << id;
    else x->en_on &= ~(1u << id);
}

// KineticModule::get_sum_speed(KINETIC_ENERGY_RESERVE_ATTRIBUTE_MAIN): every enabled energy but jostle
// and the damage energies (their own attribute: the probe's sum stays 0 through a flinch's slide).
// The stage's wind (env_wind) is not in it either: the probe's sum stays 0 while Whispy's wind moves a standing Pikachu 0.2 a tick (PB-STAGE-DL cap1 650 .. 919).
static bool main_attr(int i)
{
    return i != ULT_KE_JOSTLE && i != ULT_KE_DAMAGE && i != ULT_KE_DAMAGE_NO_STOP && i != ULT_KE_STOP_NO_STOP && i != ULT_KE_ENV_WIND;
}

// The env_wind energy under a stage's wind (Dream Land's Whispy, claim ult.stage.dl-wind): inside the blowing area its speed eases toward the
// area's 0.2 by a fifth of the gap a tick (0.04, 0.072, 0.0976, ... in the game's trace, PB-STAGE-DL cap1 650 ..), outside it or once the blow
// ends it is 0 (the game shows one tick of 0.068 at the end, 920, not modelled). A fighter on the floor or in the air is moved by it; the floor's
// end holds a standing one as any stop does (62.928 at the right platform's end, the trace's). Returns the move.
static f32 wind_energy_update(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    UltEnergy *en = &x->en[ULT_KE_ENV_WIND];
    const f32 target = e->situation == SM_LEDGE ? 0.0F : ult_stage_wind_at(w, (u32)w->tick, e->posture.pos.x, e->posture.pos.y);
    if (target == 0.0F) {
        en->speed[0] = en->speed[1] = 0.0F;
        return 0.0F;
    }
    en->speed[0] += (target - en->speed[0]) * 0.2F;
    en->speed[1] = 0.0F;
    return en->speed[0];
}

void ult_sum_speed(const Entity *e, f32 out[2])
{
    const UltExt *x = ult_cext(e);
    out[0] = out[1] = 0.0F;
    for (int i = 0; i < ULT_KE_COUNT; i++)
        if (on(x, i) && main_attr(i)) {
            const f32 *v = ult_energy_shown(&x->en[i]);
            out[0] += v[0];
            out[1] += v[1];
        }
}

// the record's sum: ult_sum_speed with the energies as the record shows them (ult_energy_rec)
void ult_sum_speed_rec(const Entity *e, f32 out[2])
{
    const UltExt *x = ult_cext(e);
    out[0] = out[1] = 0.0F;
    for (int i = 0; i < ULT_KE_COUNT; i++)
        if (on(x, i) && main_attr(i)) {
            const f32 *v = ult_energy_rec(&x->en[i]);
            out[0] += v[0];
            out[1] += v[1];
        }
}

// KineticModule::get_sum_speed(KINETIC_ENERGY_RESERVE_ATTRIBUTE_ALL): every enabled energy but the jostle's, the damage ones with their stored speed (a hit stop leaves it in; claim ult.hit.meteor-reflect)
void ult_sum_speed_all(const Entity *e, f32 out[2])
{
    const UltExt *x = ult_cext(e);
    out[0] = out[1] = 0.0F;
    for (int i = 0; i < ULT_KE_COUNT; i++)
        if (on(x, i) && i != ULT_KE_JOSTLE) {
            const f32 *v = ult_energy_shown(&x->en[i]);
            out[0] += v[0];
            out[1] += v[1];
        }
}

// ref: main+0x47B460 app::KineticUtility::brake_speed_sub — past ±stable the acceleration becomes a
// brake of `brake` that stops at ±stable (stable < 0 or brake <= 0: unchanged).
static f32 brake_sub(f32 v, f32 a, f32 m, f32 b)
{
    if (m < 0.0F || !(b > 0.0F)) return a;
    if (v + a > m) {
        if (m == 0.0F || a > -b) a = -b;
        if (v + a < m) a = m - v;
    } else if (v + a < -m) {
        if (m == 0.0F || a < b) a = b;
        if (v + a > -m) a = -m - v;
    }
    return a;
}

// ref: main+0x47BF90 (KineticEnergyNormal's step): skipped when accel and speed are both zero;
// per axis the acceleration is braked to the stable speed, then the speed limited. (The ground
// friction multiplier and the floor-tangent projection are identities on flat ground.)
static void process(UltEnergy *en)
{
    if (en->accel[0] == 0.0F && en->accel[1] == 0.0F && en->speed[0] == 0.0F && en->speed[1] == 0.0F) return;
    for (int i = 0; i < 2; i++) {
        f32 v = en->speed[i];
        f32 a = brake_sub(v, en->accel[i], en->stable[i], en->brake[i]);
        v += a;
        f32 l = en->limit[i];
        if (l >= 0.0F && v != 0.0F && sm_absf(v) > l) v = v > 0.0F ? l : -l;
        en->speed[i] = v;
    }
}

// ref: KineticEnergy setup: accel, stable, brake zeroed, limits off, the speed given, lr kept.
static void setup(Entity *e, int id, s32 reset, f32 sx, f32 sy)
{
    UltEnergy *en = &ult_ext(e)->en[id];
    memset(en, 0, sizeof *en);
    en->speed[0] = sx;
    en->speed[1] = sy;
    en->limit[0] = en->limit[1] = -1.0F;
    en->reset = reset;
    en->lr = (f32)e->posture.facing;
}

static void control_setup(World *w, Entity *e, s32 reset, f32 sx, f32 sy);

// sv_kinetic_energy::reset_energy(id, reset type, speed): the energy reset by its type. The control energy's types set its accelerations and limits
// from the fighter's params (control_setup); the others start plain, the status code sets their accelerations and brakes after.
static void gravity_setup(World *w, Entity *e, s32 reset, f32 sy);
static void stop_setup(World *w, Entity *e, s32 reset, f32 sx);
void ult_energy_reset(World *w, Entity *e, s32 id, s32 reset, f32 sx, f32 sy)
{
    if (id == ULT_KE_CONTROL && (reset == 0 || reset == 1 || reset == 5 || reset == 10 || reset == 22)) {
        control_setup(w, e, reset, sx, sy);
        return;
    }
    if (id == ULT_KE_CONTROL && reset == 11) {   // the control energy's type 11 starts from rest whatever speed the call names (Marth's, Lucina's and Roy's up special fall: the record shows vel.control 0 with
        // (-0.092, 0) passed; claim ult.kinetic.control-reset-11)
        setup(e, id, reset, 0.0F, 0.0F);
        // ENERGY_CONTROLLER_RESET_TYPE_FREE: both axes follow the stick with the air's acceleration terms (Ike's Aether on the ground: stick up for a tick gives y 0.05 = add + mul, braking by air_brake_y; claim ult.kinetic.control-free)
        UltEnergy *en = &ult_ext(e)->en[id];
        en->mul_x = ult_fp(w, e, "air_accel_x_mul");
        en->add_x = ult_fp(w, e, "air_accel_x_add");
        en->brake[0] = ult_fp(w, e, "air_brake_x");
        en->brake[1] = ult_fp(w, e, "air_brake_y");
        return;
    }
    if (id == ULT_KE_STOP && reset == 0x1B) {   // ENERGY_STOP_RESET_TYPE_ESCAPE_AIR_SLIDE: (sx, sy) is the direction; the speed and the brake the slide's
        UltExt *x = ult_ext(e);
        f32 v;
        s32 nn;
        ult_escape_air_slide_params(w, e, &v, &nn);
        ult_escape_air_stop(w, e, v * sx, v * sy, x->ea_brake * sm_absf(sx), x->ea_brake * sm_absf(sy));
        return;
    }
    if (id == ULT_KE_GRAVITY && (reset == GRAV_GRAVITY || reset == GRAV_JUMP_INITIAL || reset == GRAV_BUOYANCY)) {   // ENERGY_GRAVITY_RESET_TYPE_GRAVITY: the game's accelerations and limits (BUOYANCY: the same start, the status then sets its own accel, stable and limit: Snake's Cypher hang; claim ult.kinetic.buoyancy-reset)
        gravity_setup(w, e, reset, sy);
        return;
    }
    if (id == ULT_KE_STOP && (reset == STOP_GROUND || reset == STOP_AIR || reset == STOP_RUN_BRAKE)) {   // (RUN_BRAKE: Pac-Man's Power Pellet return brakes by the run brake, sp_pacman_pellet_away 402, claim ult.pacman.pellet-return-brake) the stop energy's ground type brakes by ground_brake, the air type by air_brake_x (the game's init; claim ult.kinetic.stop-reset-brake: SPECIAL_S's init out of a walk, sp_samus_missile_n)
        stop_setup(w, e, reset, sx);
        ult_ext(e)->en[ULT_KE_STOP].speed[1] = sy;
        return;
    }
    if (id == ULT_KE_GRAVITY && reset == STOP_AIR) {   // the stop energy's air reset type on the gravity energy is the gravity reset (accel, stable speed and brake of the air): Banjo's Beak Bomb scales them by dash_gravity_mul 10 / _limit_mul 0.2 and the fall brakes from -1.265 to -0.352 by 0.14 a tick (sp_buddy_beak_edge 348 .. 355), its end by dash_end_gravity_mul (claim ult.buddy.beak-air-gravity)
        gravity_setup(w, e, GRAV_GRAVITY, sy);
        return;
    }
    setup(e, id, reset, sx, sy);
}

// ref: main+0x47B880 app::KineticUtility::get_jump_speed_y(h, g) = sqrt(2h/g)·g + g/2: the launch
// speed that climbs h under gravity g, a frame at a time.
f32 ult_jump_speed_y(f32 h, f32 g);
static f32 jump_speed_y(f32 h, f32 g) { return ult_jump_speed_y(h, g); }
f32 ult_jump_speed_y(f32 h, f32 g)
{
    f32 t = sm_sqrtf((h + h) / g);
    return t * g + g * 0.5F;
}

// The gravity a jump's launch speed is built from. Shulk's Monado arts scale the gravity the fall then runs on (Speed 1.2, Jump 1.4) but the launch is built from the table's own value
// (claim ult.shulk.art-launch-gravity); Hero's Speed Up scales the height and the gravity together and the launch follows both (ult.brave.speed-up).
static f32 launch_gravity(World *w, Entity *e)
{
    // (Sephiroth's wing (ult_edge_owa.c) likewise: the launch is the table's, the fall 1.03 x: sp_edge_owa_fx 424, 1.41245 = 1.5237 - 0.11124; claim ult.edge.owa-light-weight)
    s32 k = ult_char(w, e)->base.kind;
    return k == ULT_KIND_SHULK || k == 79 ? ult_fp_raw(w, e, "air_accel_y") : ult_fp(w, e, "air_accel_y");
}

// The jump launch params the game derives from fighter_param (built at main+0x85AE18; the
// formulas fitted to the traces, claim ult.kinetic.jump-derived): the initial phase covers
// jump_initial_y in jump_initial_frame frames of constant deceleration, ending at the speed that
// climbs the rest of jump_y under gravity.
static f32 jump_initial_accel(World *w, Entity *e, f32 *speed)
{
    f32 g = launch_gravity(w, e);
    f32 n = ult_cp(w, e, "jump_initial_frame");
    f32 ve = jump_speed_y(ult_fp(w, e, "jump_y") - ult_fp(w, e, "jump_initial_y"), g);
    f32 a = (ult_fp(w, e, "jump_initial_y") - n * ve) / (n * (n + 1.0F) * 0.5F);
    if (speed) *speed = ve + n * a;
    return a;
}

// --- control (FighterKineticEnergyController) --------------------------------------------------------------

// ref: main+0x6D4BC0 (setup) and main+0x6D4060 (init)
static void control_setup(World *w, Entity *e, s32 reset, f32 sx, f32 sy)
{
    UltExt *x = ult_ext(e);
    setup(e, ULT_KE_CONTROL, reset, sx, sy);
    UltEnergy *en = &x->en[ULT_KE_CONTROL];
    switch (reset) {
    case CTRL_DASH: case CTRL_DASH_BACK: {
        f32 s = reset == CTRL_DASH ? en->lr : -en->lr;
        f32 d = ult_fp(w, e, "dash_speed");
        en->speed[0] = s * sx < 0.0F ? sx + s * d : s * d;
        en->limit[0] = ult_cp(w, e, "ground_speed_limit");
        en->limit[1] = 0.0F;
        en->stable[0] = ult_fp(w, e, "run_speed_max");
        en->stable[1] = -1.0F;
        en->brake[0] = ult_fp(w, e, "ground_brake") * ult_cp(w, e, "run_brake_brake_mul");
        en->mul_x = ult_fp(w, e, "run_accel_mul");
        en->add_x = ult_fp(w, e, "run_accel_add");
        break;
    }
    case CTRL_FALL_ADJUST: case CTRL_FALL_ADJUST_NO_CAP: {
        f32 st = ult_fp(w, e, "air_speed_x_stable");
        if (reset == CTRL_FALL_ADJUST && sm_absf(en->speed[0]) > st) en->speed[0] = en->speed[0] < 0.0F ? -st : st;
        en->stable[0] = st;
        en->stable[1] = -1.0F;
        en->brake[0] = ult_fp(w, e, "air_brake_x");
        en->limit[0] = ult_cp(w, e, "air_speed_x_limit");
        en->limit[1] = 0.0F;
        en->mul_x = ult_fp(w, e, "air_accel_x_mul");
        en->add_x = ult_fp(w, e, "air_accel_x_add");
        break;
    }
    case CTRL_TURN:   // walk acceleration, capped at walk_speed_max (HDR control.rs, init)
        en->stable[0] = ult_fp(w, e, "walk_speed_max");
        en->stable[1] = -1.0F;
        en->limit[0] = ult_cp(w, e, "ground_speed_limit");
        en->limit[1] = 0.0F;
        en->brake[0] = ult_fp(w, e, "ground_brake") * ult_cp(w, e, "run_brake_brake_mul");
        en->mul_x = ult_fp(w, e, "walk_accel_mul");
        en->add_x = ult_fp(w, e, "walk_accel_add");
        break;
    default:
        if (sim_warn_once(w, ULT_WARN_KINETIC | 0x100000u | (u32)reset))
            fprintf(stderr, "ultimate: control reset %d not implemented\n", reset);
        break;
    }
}

void ult_control_reset(World *w, Entity *e, s32 reset, f32 sx)
{
    control_setup(w, e, reset, sx, 0.0F);
    ult_energy_enable(e, ULT_KE_CONTROL, true);
}

// ref: main+0x6D3630 (update; HDR fighters/common/src/function_hooks/energy/control.rs has the same
// structure): acceleration from the stick, the stable speed scaled by |stick| for this step; the
// dash holds its speed for dash_speed_keep_frame frames after its setup.
static bool fighter_is(World *w, const Entity *e, const char *a, const char *b);
static void control_update(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    UltEnergy *en = &x->en[ULT_KE_CONTROL];
    if (ult_wall_control_frozen(w, e)) return;   // (the wall jump's first frames: ult_wall.c)
    f32 sx = x->status == 0xF4 ? 0.0F : x->pad.stick[0];   // (Egg Lay's egg: the stick is the mash's, the air control reads none, sp_yoshi_egg_mash 412: the speed only brakes; claim ult.yoshi.egg-clatter)
    f32 stable0 = en->stable[0], brake0 = en->brake[0];
    // the fall that ends Little Mac's Rising Uppercut steers up to special_hi_fall_x_mul x air_speed_x_stable (0.7248; the plain special fall's 0.7 gave 0.8456), sp_littlemac_w42g_uppercut_ledge 475;
    // claim ult.littlemac.uppercut-fall
    if (en->reset == CTRL_MAC_UPPERCUT_FALL) {
        if (x->status != UST_FALL_SPECIAL) en->reset = CTRL_FALL_ADJUST;   // (a later fall of the same life, after the knock-out: the plain cap)
    }
    // the back dash's control energy of Ryu and Ken follows the stick only on the side the dash runs to (it holds the dash speed a tick or two longer while the stick is there) and ignores the stick toward the
    // facing: it slows by the same 0.11 a tick whether the stick is neutral or pushed forward (the sim's stick term made it 0.14: sp_ryu_w47a_slow41236 463 .. 466; claim ult.ryu.back-dash-steer)
    if (en->reset == CTRL_DASH_BACK && sx * (f32)e->posture.facing > 0.0F && fighter_is(w, e, "ryu", "ken")) sx = 0.0F;
    f32 add = sx != 0.0F ? en->add_x : 0.0F;
    f32 a = (sx > 0.0F ? add : sx < 0.0F ? -add : 0.0F) + sx * en->mul_x;
    // A dash energy with the stick against the facing does not accelerate: it brakes by its brake a frame (the speed stays signed; the trace's dash held, the stick flipped: -1.936, -1.834,
    // -1.732 .. 0.102 a frame, then +0.15378 a frame once the stick is back with the facing; claim ult.dash.reverse-brake)
    if (en->reset == CTRL_DASH && (x->status == UST_DASH || x->status == UST_TURN_DASH) && sx * (f32)e->posture.facing < 0.0F && en->brake[0] > 0.0F) {
        f32 v = en->speed[0], b = en->brake[0];
        a = sm_absf(v) <= b ? -v : v > 0.0F ? -b : b;
        en->stable[0] = -1.0F;   // (no stable-speed clamp on this step; restored below)
    }
    if (en->reset == CTRL_DASH || en->reset == CTRL_DASH_BACK) {
        // the dash count (FIGHTER_STATUS_DASH_WORK_INT_COUNT / TURN_DASH_FROM_DASH_COUNT): frames
        // since the setup
        // (the count is the Dash status's own work int: a special status that resets the control energy to this type every frame (Donkey Kong's Spinning Kong: the brake x_dcl_ground
        // from its second frame) is not held; claim ult.kinetic.dash-hold-dash-only)
        en->prev[0] += 1.0F;
        if (en->prev[0] < ult_cp(w, e, "dash_speed_keep_frame") && (x->status < UST_SPECIAL_N || en->reset == CTRL_DASH_BACK)) {   // (CTRL_DASH_BACK: Kazuya's DASH_BACK 489 is a status of the dash's own, ult.demon.dash-back-kinetic)
            en->stable[0] = 0.0F;
            en->brake[0] = 0.0F;
            a = 0.0F;
        }
    }
    if (en->reset == CTRL_TURN) {
        a *= ult_cp(w, e, "turn_speed_mul");
        // a landing turn's control accelerates only while TurnModule turns (7 frames: the traced
        // position moves one step less on the frame the turn ends)
        if ((x->status == UST_LANDING || x->status == UST_LANDING_LIGHT) && x->turn_frames <= 0) a = 0.0F;
    }
    en->accel[0] = a;
    en->accel[1] = en->add_y;   // (zero but for Villager's Balloon Trip, whose own type sets it: ult.kinetic.balloon-trip)
    f32 stable1 = en->stable[1];
    if (en->reset == 11) {   // FREE: the y axis follows the stick the same way
        f32 sy = x->pad.stick[1];
        en->accel[1] = (sy > 0.0F ? en->add_x : sy < 0.0F ? -en->add_x : 0.0F) + sy * en->mul_x;
        en->stable[1] = stable1 * sm_absf(sy);
    }
    // Ryu's and Ken's air control does not scale the stable speed by the stick: with the stick neutral the speed is under the stable one and nothing brakes it, a half stick accelerates
    // on toward air_speed_x_stable (mv_w43c_ken_drift_*: -0.425 held for 30 ticks, a half stick reaching -0.757; sp_ken_shoryuair, sp_ken_tatsuair); the jump squat's last step still scales it
    // (the carried -0.44 of a dash jump brakes once to -0.425 and holds). Only the JUMP status is traced: the special fall after the air Shoryuken (497) brakes with the stick neutral
    // (sp_ken_art 799); the aerials (ATTACK_AIR) keep it too (sp_ken_nrm_nair_fair 583: -0.0617 held where the sim braked to 0); claim ult.ryu.air-control-stable
    if (!((x->status == UST_JUMP || (x->status == UST_ATTACK_AIR && x->prev_status != UST_FALL && x->prev_status != UST_FALL_AERIAL) || x->status == UST_SPECIAL_N || x->status == 491) && (en->reset == CTRL_FALL_ADJUST || en->reset == CTRL_FALL_ADJUST_NO_CAP) && e->situation != SM_GROUND && fighter_is(w, e, "ryu", "ken")))
        en->stable[0] = en->stable[0] * sm_absf(sx);
    // ref: the Balloon Trip type table's hook (main+0xdc3240, kinetic types 100 / 101, claim ult.murabito.balloon-decel): before the control energy's step its x speed moves toward the other side of zero by decel_N
    // (N the balloons out; zero goes to +decel, a positive speed loses it), held to limit_speed_x_N; with the stick at rest the speed shows 0.01, 0, 0.01 .. (sp_murabito_balloon 341 ..)
    if ((x->kinetic_type == 100 || x->kinetic_type == 101) && (fighter_is(w, e, "murabito", NULL) || fighter_is(w, e, "shizue", NULL)) && en->reset == CTRL_FALL_ADJUST) {
        s32 nb = 0;
        (void)ult_wk_get_int(x, 0x100000bfu, &nb);
        const f32 dec = ult_vl(w, e, "param_special_hi", nb != 1 ? "decel_2" : "decel_1"), lim = ult_vl(w, e, "param_special_hi", nb != 1 ? "limit_speed_x_2" : "limit_speed_x_1");
        f32 v = en->speed[0];
        v = v > 0.0F ? v - dec : v + dec;
        en->speed[0] = v > lim ? lim : v < -lim ? -lim : v;
        en->brake[0] = 0.0F;   // (the hook is the brake: the game's x speed falls by decel_N alone, sp_shizue_up_hit 347 .. 350)
        // y: the speed less gravity_N, held to limit_speed_y_N above and limit_gravity_N below (Isabelle's 1.22 up, 1.2 down: sp_shizue_air 1074); the hook zeroes the energy's accelerations
        const char *ls = nb != 1 ? "limit_speed_y_2" : "limit_speed_y_1", *lg = nb != 1 ? "limit_gravity_2" : "limit_gravity_1", *gn = nb != 1 ? "gravity_2" : "gravity_1";
        const f32 up = ult_vl(w, e, "param_special_hi", ls), dn = ult_vl(w, e, "param_special_hi", lg);
        f32 vy = en->speed[1] - ult_vl(w, e, "param_special_hi", gn);
        vy = vy > up ? up : vy;
        en->speed[1] = vy < -dn ? -dn : vy;
        en->accel[1] = 0.0F;
        en->limit[1] = -1.0F;
    }
    process(en);
    if (en->reset == CTRL_MAC_UPPERCUT_FALL) {   // (the cap of ult.littlemac.uppercut-fall, applied to the stepped speed)
        const f32 cap = ult_vl(w, e, "param_special_hi", "special_hi_fall_x_mul") * ult_fp(w, e, "air_speed_x_stable");
        if (sm_absf(en->speed[0]) > cap) en->speed[0] = en->speed[0] < 0.0F ? -cap : cap;
    }
    en->stable[1] = stable1;
    if (e->situation == SM_GROUND) {
        f32 l = ult_cp(w, e, "ground_speed_limit");
        if (sm_absf(en->speed[0]) > l) en->speed[0] = en->speed[0] < 0.0F ? -l : l;
    }
    en->stable[0] = stable0;
    en->brake[0] = brake0;
}

// --- gravity (FighterKineticEnergyGravity) --------------------------------------------------------------

// ref: main+0x6D5A00 (setup) and main+0x6D5580 (init)
static void gravity_setup(World *w, Entity *e, s32 reset, f32 sy)
{
    UltExt *x = ult_ext(e);
    setup(e, ULT_KE_GRAVITY, reset, 0.0F, sy);
    UltEnergy *en = &x->en[ULT_KE_GRAVITY];
    x->grav_coef = 1.0F;
    x->grav_initial = 0;
    x->grav_done = 0.0F;
    x->grav_frames = 0;
    en->accel[1] = -ult_fp(w, e, "air_accel_y");
    en->stable[0] = -1.0F;
    en->stable[1] = ult_fp(w, e, "air_speed_y_stable");
    en->brake[1] = ult_fp(w, e, "air_brake_y");
    en->limit[1] = ult_cp(w, e, "air_speed_y_limit");
    if (reset == GRAV_JUMP_INITIAL) {
        f32 ja = jump_initial_accel(w, e, NULL);
        en->speed[1] = sy + sm_absf(ja);
        en->accel[1] = -ja;
        x->grav_frames = (s32)ult_cp(w, e, "jump_initial_frame");
        x->grav_initial = 1;
    }
}

// The spring jump's gravity (common status GIMMICK_SPRING_JUMP, claim ult.spring.jump): the plain gravity energy at the spring's speed, falling by the fighter's own air_accel_y, with no initial phase
void ult_spring_energies(World *w, Entity *e, f32 vy);
void ult_spring_energies(World *w, Entity *e, f32 vy)
{
    gravity_setup(w, e, GRAV_GRAVITY, vy);
    control_setup(w, e, CTRL_FALL_ADJUST, 0.0F, 0.0F);   // (the sideways speed starts from rest: sp_rockman_coil 409)
}

// The rest of the jump after its initial phase: the speed that climbs what is left of jump_y.
static void gravity_end_initial(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    UltEnergy *en = &x->en[ULT_KE_GRAVITY];
    f32 g = ult_fp(w, e, "air_accel_y");
    f32 h = ult_fp(w, e, "jump_y") - x->grav_done;
    if (h < 0.0F) h = 0.0F;
    en->speed[1] = jump_speed_y(h, g);
    en->accel[1] = -g;
    x->grav_initial = 0;
}

// ref: main+0x6D5030 (update)
static bool fighter_is(World *w, const Entity *e, const char *a, const char *b);
static void gravity_update(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    UltEnergy *en = &x->en[ULT_KE_GRAVITY];
    if (x->grav_initial && x->grav_frames <= 0) gravity_end_initial(w, e);
    f32 *v = &en->speed[1];
    if ((x->status == UST_DAMAGE_AIR || ULT_DFLY(x->status)) && x->in_hitstun && x->dlog.pull) {   // a pulled victim (angle 368) is carried, not dropped (claim ult.hit.vec-target)
        *v = 0.0F;
        return;
    }
    if (ult_sflag(x, ULT_SF_DIVE)) {
        *v = -ult_fp(w, e, "dive_speed_y") * x->grav_coef;
    } else {
        f32 a = en->accel[1] * x->grav_coef, stable = en->stable[1];
        // a set-weight hit's special gravity (the cone's or damage_fix_gravity_accel) lasts damage_fix_gravity_accel_frame status frames, then the plain air accel (claim ult.hit.fix-gravity-frames)
        bool fix_gravity_over = x->dlog.fixed && x->status_frame > (s32)ult_cp(w, e, "damage_fix_gravity_accel_frame");
        // DamageAir while the hitstun lasts, launched within battle_object.prc's fly_top_angle_lw..hi (70..110 degrees): the fighter's
        // damage_fly_top gravity (Fox: 0.067872 up to 1.8; claim ult.hit.damage-air-gravity)
        if ((x->status == UST_DAMAGE_AIR || ULT_DFLY(x->status)) && x->in_hitstun && !x->dlog.autolink && x->dlog.angle >= ult_bo(w, e, "fly_top_angle_lw") &&
            x->dlog.angle <= ult_bo(w, e, "fly_top_angle_hi") &&
            // a launch that had the balloon speed-up leaves the cone on the tick whose reaction count (after its step) is under the speed-up's minimum: the last speed-up tick and the rest of
            // the hitstun fall by the plain air accel (Bayonetta's kick, sp_bayonetta_abha 405: -1.1226 = two steps of 0.23 over the 1.32 multiplier; claim ult.hit.speed-up-end-gravity)
            // (the balloon speed-up rule holds for a strong speed-up only: Cross Chop's 1.2 keeps the cone, which ends a record before the plain fix-gravity frames, at status frame 10 of the record, 9 here:
            // sp_gaogaen_uphit 374 .. 381, claim ult.gaogaen.uphit-gravity)
            !(x->dlog.fixed && x->speed_up_max >= 1.5F && x->reaction_frame < ult_bo(w, e, "damage_fly_speed_up_reaction_frame_min")) && !fix_gravity_over &&
            !(x->dlog.fixed && x->speed_up_max > 0.0F && x->speed_up_max < 1.5F && x->status_frame + 1 >= (s32)ult_cp(w, e, "damage_fix_gravity_accel_frame"))) {
            a = -ult_fp(w, e, "damage_fly_top_air_accel_y") * x->grav_coef;
            stable = ult_fp(w, e, "damage_fly_top_speed_y_stable");
        }
        // a set-knockback hit (wkb != 0) falls by common's damage_fix_gravity_accel (0.087) while the hitstun lasts (Mario's up special's hits on Fox; claim ult.hit.damage-fix-gravity)
        if ((x->status == UST_DAMAGE_AIR || ULT_DFLY(x->status)) && x->in_hitstun && x->dlog.fixed && !x->dlog.autolink && !fix_gravity_over &&
            !(x->speed_up_max >= 1.5F && x->reaction_frame < ult_bo(w, e, "damage_fly_speed_up_reaction_frame_min")) &&
            !(x->dlog.angle >= ult_bo(w, e, "fly_top_angle_lw") && x->dlog.angle <= ult_bo(w, e, "fly_top_angle_hi"))) a = -ult_cp(w, e, "damage_fix_gravity_accel") * x->grav_coef;
        // Sephiroth's down air (game_attackairlw: SET_SPEED_EX y 1 at frame 0 and the flag RESERVE_GRAVITY_STABLE_UNABLE): the rise brakes by the air's acceleration to the first step under zero (-0.08) and the
        // gravity stays there until the script's -4.2 (sp_edge_aerials 935 .. 942); claim ult.edge.air-gravity. The rule is the flag's, for every fighter whose script raises it (Sonic's, Min Min's,
        // Kazuya's, Mr. Game & Watch's, Bayonetta's, Mega Man's, Lucario's down airs; claim ult.sonic.dair-dive)
        if (x->status == UST_ATTACK_AIR && ult_sflag(x, ULT_SF_GRAVITY_STABLE_UNABLE) && *v <= 0.0F) a = 0.0F;   // (Sora's down air: the -3.2 of frame 14 is held, sp_trail_nrm_dair 470; claim ult.trail.dair-speed)   // (Simon's and Richter's down air has the same script flag: the gravity holds at -0.08 from 460, sp_simon_m_air_d; claim ult.simon.air-gravity-hold; Banjo and Kazooie, sp_buddy_nrm_dair_bair 473, claim ult.buddy.dair-gravity-hold)
        if (x->status == 478 && x->status_frame >= 1 && fighter_is(w, e, "wario", NULL)) a = ult_vl(w, e, "param_special_hi", "start_y_acl");   // (Corkscrew's start: the drop eases by start_y_acl a tick, claim ult.wario.corkscrew-start)
        if (a * (*v + a) > 0.0F) a = brake_sub(*v, a, stable * x->grav_coef, en->brake[1]);
        *v += a;
        // FighterKineticEnergyGravity::set_limit_speed (a status's set_limit_speed(KE_GRAVITY, v)): Ryu's and Ken's air Tatsumaki falls by air_accel_y up to air_max_speed_y and stays there (sp_ryu_air
        // 563: -0.4 where the plain acceleration went on to -0.419); the limit the kinetic setup gives the energy (the fighter's air_speed_y_limit) is far above any speed it reaches
        // (limited to Ryu and Ken: the limit other fighters' setups leave on the gravity energy is not this cap: Duck Hunt, Incineroar, Steve, Jigglypuff, Wii Fit regress with it, 6 scenarios)
        if (en->limit[1] >= 0.0F && x->status != UST_DAMAGE_AIR && !ULT_DFLY(x->status) && sm_absf(*v) > en->limit[1] && (fighter_is(w, e, "ryu", "ken") || (x->status == 484 && fighter_is(w, e, "koopa", NULL)) || ((x->status == 476 || x->status == 478 || x->status == 479) && fighter_is(w, e, "edge", NULL)) || (x->status == 479 && fighter_is(w, e, "master", NULL)) || ((x->status == 485 || x->status == 489) && fighter_is(w, e, "kamui", NULL)))) *v = *v > 0.0F ? en->limit[1] : -en->limit[1];   // (Byleth's air Aymr: -1.6 in the first record, cut to the status's limit 1.28 in the next, sp_master_air 768; claim ult.master.axe-air-start; Corrin's wall attack 489 falls at the lunge's cut too, sp_kamui_w46d_wall_b420_atkf)
        // (Sephiroth's air Flare, SPECIAL_N 476: the status script sets the limit 1.012 with the speed it carries from a fast fall, -1.068, and the gravity is cut to -1.012 at once, sp_edge_air 328; claim ult.edge.flare-air-limit)
        // Ganondorf's air Flame Choke (SPECIAL_AIR_S_CATCH / _FALL, fn_74d0: set_limit_speed(GRAVITY, explosion_catch_y_max 1.0 / explosion_fall_y_max 5.0)): the fall is cut to the limit at once
        // (the -5 that SET_SPEED_EX gives the fall is -1.0 in the next record, sp_ganon_choke_air 378), the rise is not (2.0 falls by 0.1 a tick); claim ult.ganon.choke-air-fall
        if ((x->status == 483 || x->status == 484) && en->limit[1] > 0.0F && *v < -en->limit[1] && fighter_is(w, e, "ganon", NULL)) *v = -en->limit[1];
        // A limit the status's own code set (sv_kinetic_energy::set_limit_speed / FighterKineticEnergyGravity::set_limit_speed after the energy's reset) cuts a fall faster than it in the
        // next record, whoever the fighter: Bayonetta's air Witch Twist resets the gravity to half the fall it starts from (-0.885) and limits it to air_max_speed_y 0.4, -0.4 a record
        // later (upb_ledge_bayonetta_side 345); Hero's Woosh likewise (upb_ledge_brave_below 364). A rise is not cut (Flame Choke's, above). The setups' own limits stay as they were
        // (the fighters listed above). A limit of 0 cuts nothing: K. Rool's Propellerpack sets it and falls on, -0.63 then -0.39 (upb_ledge_krool_side 354 ..; claim
        // ult.kinetic.gravity-status-limit, EXT-LEDGE)
        if ((en->keep_accel & ULT_EN_LIMIT_SET) && en->limit[1] > 0.0F && x->status != UST_DAMAGE_AIR && !ULT_DFLY(x->status) && *v < -en->limit[1]) *v = -en->limit[1];
    }
    if (x->grav_initial) {
        x->grav_done += *v;
        x->grav_frames--;
    }
}

// ref: the gravity energy's next speed (accel added, held at the stable speed): where an airborne fighter will be when a weapon its script makes this tick is placed (the game places it after the
// fighter's move: Hero's Flash made in the air at sp_brave_airzoom 1004 stands at the next y; claim ult.brave.air-spawn-y)
f32 ult_gravity_next_step(const World *w, const Entity *e)
{
    const UltExt *x = ult_cext(e);
    const UltEnergy *en = &x->en[ULT_KE_GRAVITY];
    if (e->situation == SM_GROUND) return 0.0F;
    f32 v = en->speed[1] + en->accel[1] * x->grav_coef, st = en->stable[1] * x->grav_coef;
    if (st > 0.0F && v < -st) v = -st;
    (void)w;
    return v;
}

// --- motion (FighterKineticEnergyMotion) --------------------------------------------------------------------

static bool fighter_is(World *w, const Entity *e, const char *a, const char *b);
// ref: main+0x6D6480 (setup), main+0x6D6420 (init: the ground types brake by ground_brake)
static void motion_setup(World *w, Entity *e, s32 reset, f32 sx, f32 sy)
{
    UltExt *x = ult_ext(e);
    x->mot_muly_on = 0;
    x->mot_mul = 0.0F;   // (a standing speed multiplier belongs to the energy it was set on: a new setup drops it; Falcon Kick leaving the ground, sp_captain_ground 671)
    x->mot_extra[0] = x->mot_extra[1] = 0.0F;
    bool was_on = on(x, ULT_KE_MOTION);
    if (reset <= 3) sy = 0.0F;   // the ground types move along the floor
    setup(e, ULT_KE_MOTION, reset, sx, sy);
    UltEnergy *en = &x->en[ULT_KE_MOTION];
    en->prev[0] = sx;
    en->prev[1] = sy;
    // (a motion energy a landing sets up mid-status -- the air special's ground motion taken over at the same frame, Chrom's Double-Edge Dance, sp_chrom_air 340 -- starts from the Trans offset it is at: claim ult.kinetic.land-motion-origin)
    // (a status already travelling by its clip's Trans -- Splat Roller's run taking off the ledge into its air clip, taken over at the frame it was at -- goes on from the step it was at: the whole offset as one step was a 52-unit jump, fuzzer teleport special_s; claim ult.kinetic.motion-first-step-moving)
    const bool moving_on = x->status_frame > 0 && x->motion_changed && x->frame > 1.0F && reset > 3 && e->situation == SM_AIR;
    bool landed_mid = x->status_frame > 0 && reset <= 3 && e->situation == SM_GROUND && (x->status == 477 || x->status == 479) && !was_on && (fighter_is(w, e, "chrom", "lucina") || fighter_is(w, e, "marth", "roy"));
    // (the air 623 lands inside SPECIAL_HI_COMMAND (500) and its energy reset to the ground motion keeps the origin: the jump's first x step is the plain Trans step, -1.0245, not the whole offset; claim ult.ryu.air-hi-command)
    if (x->status == 500 && x->status_frame > 0 && reset <= 3 && e->situation == SM_GROUND && !was_on && fighter_is(w, e, "ryu", "ken")) landed_mid = true;
    if (x->status >= 0x1DC && ((x->status_frame == 0 && !x->creep_resumed) || (!was_on && sx == 0.0F && sy == 0.0F && !landed_mid && !moving_on))) en->abs_first = 1;   // (also a motion energy that was off and is enabled mid-status from rest: Fox's Illusion rush, sp_fox_ground 504; a carried speed (Dolphin Slash's -0.82 at frame 4) keeps the origin, sp_marth_ground 766; claim ult.kinetic.motion-first-step-mid)   // (a fighter's own special status: its first step is the Trans bone's offset itself; the attacks take the plain change, hits_di_*; ult.kinetic.motion-first-step)
    // Bayonetta's Bat Within out of a roll plays escape_batwithin from the roll's frame (inherited: 4.0): the energy's origin is the clip's offset there, the first step is the plain one
    // (1.2591 in the game, the whole offset 11.216 here; sp_bayonetta_wtroll_b 352; claim ult.bayonetta.batwithin-inherit)
    if (x->status == 482 && x->frame > 0.0F && fighter_is(w, e, "bayonetta", NULL)) en->abs_first = 0;
    if (reset <= 3) en->brake[0] = ult_fp(w, e, "ground_brake");
}

// ref: main+0x6D5CB0 (update; HDR energy/motion.rs): while the motion moves the fighter (its
// `move` flag), the speed is the Trans bone's movement this tick times the fighter's scale, forward
// along the facing (the carried speed on the status's first frame); otherwise it brakes to rest.
// The motion energy's scale: the fighter's, times the up special's pass_mul while its kinetic types run (claim ult.kinetic.super-jump-pass-mul).
static bool own_peach_kind(World *w, const Entity *e);
static bool fighter_is(World *w, const Entity *e, const char *a, const char *b);
static f32 motion_scale(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    f32 scale = ult_fp(w, e, "scale");
    // the sword fighters' air Dolphin Slash / Soaring Slash (MOTION_AIR_ANGLE, kinetic 19): the Trans step times param_special_hi's air_hi_pass_mul (1.1 for Marth, Lucina and Roy; sp_marth_air 992:
    // 14.524 over 13.204; claim ult.kinetic.air-hi-pass-mul)
    if (x->kinetic_type == 19 && x->status == 478 && x->air_start && (fighter_is(w, e, "marth", "lucina") || fighter_is(w, e, "roy", "chrom"))) {
        f32 pm = ult_vl(w, e, "param_special_hi", "air_hi_pass_mul");
        if (pm > 0.0F) scale *= pm;
    }
    if (x->kinetic_type == 15 && ult_cext(e)->status == UST_WALK) scale *= ult_walk_speed_mul(w, e);   // (the walk's motion step carries the multiplier too: Greninja's hold walk, 0.14625 = 0.75 x 0.195, sp_gekkouga_ground 482)
    if (x->kinetic_type == 0x68 && fighter_is(w, e, "metaknight", NULL)) scale *= ult_vl(w, e, "param_special_s", "rush_speed_mul");
    if (x->kinetic_type == 18 && x->status == 477 && fighter_is(w, e, "falco", "fox")) scale *= ult_vl(w, e, "param_special_s", "illusion_rush_speed_mul");   // (Phantasm in the air: the Trans step times 0.8, sp_falco_air 344: -7.728 for -9.66; claim ult.falco.phantasm-air-speed)
    if (x->kinetic_type == 0x66 && fighter_is(w, e, "metaknight", NULL)) scale *= ult_vl(w, e, "param_special_s", "start_speed_x_mul");   // (the Drill Rush's start walks at half the Trans step)
    if (x->kinetic_type == 0x65 && own_peach_kind(w, e)) {   // Peach's / Daisy's parasol start in the air (MOTION_AIR_ANGLE): the Trans step times special_hi_start_trans_speed_mul
        f32 m = ult_vl(w, e, "param_special_hi", "special_hi_start_trans_speed_mul");
        if (m > 0.0F) scale *= m;
    }
    if ((x->kinetic_type == 67 || x->kinetic_type == 68 || x->kinetic_type == 69) && e->situation != SM_GROUND) {   // (on the floor the step is the plain one: Kamui's Dragon Ascent 775 .. 779 moves by 0.99 x Trans, no pass_mul; claim ult.kinetic.super-jump-floor)
        bool air_start = x->kinetic_type == 68 || (x->kinetic_type == 69 && x->prev_kinetic == 68);   // (68 then 69: the up special started in the air)
        f32 pm = ult_vl(w, e, "param_special_hi", air_start ? "special_air_hi_pass_mul" : "special_hi_pass_mul");
        if (ult_char(w, e)->base.kind == ULT_KIND_CLOUD && ult_cloud_limit_special(e)) pm = ult_vl_at(w, e, "param_special_hi", 1, air_start ? "special_air_hi_pass_mul" : "special_hi_pass_mul");   // (the Limit Climhazzard: customize row 1, 1.6 / 1.85; claim ult.cloud.limit-rows)
        // (Zero Suit Samus's list names them pass_mul / air_pass_mul, 1.1 / 1: sp_szerosuit_ground 767, the Boost Kick's step 0.164 against 0.149; claim ult.kinetic.pass-mul-short)
        // (the first step of the ground start (status frame 1) is the plain Trans step there; the air start's Trans phase (type 69) uses the air multiplier: sp_szerosuit_air 773 .. 783, 1.0 and not 1.1; claim ult.kinetic.super-jump-punch-air)
        if (pm <= 0.0F) {
            pm = ult_vl(w, e, "param_special_hi", air_start ? "air_pass_mul" : "pass_mul");
            if (x->kinetic_type == 67 && x->status_frame == 1) pm = 0.0F;
        }
        if (pm > 0.0F) scale *= pm;
    }
    return scale;
}

static void motion_update(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    UltEnergy *en = &x->en[ULT_KE_MOTION];
    const UltMotionDef *m = ult_motion_def(w, e, x->motion);
    bool moves = m && (m->flags & 0x4);
    if (x->kinetic_type == 84 && x->motion2) {   // (JUMP_AERIAL_MOTION_2ND: the second layer's motion moves the fighter, ult_game.c motion_update)
        const UltMotionDef *m2 = ult_motion_def(w, e, ult_motion_index(ult_char(w, e), x->motion2));
        moves = m2 && (m2->flags & 0x4);
    }
    if (!moves) {
        en->accel[0] = en->accel[1] = 0.0F;
        en->stable[0] = en->stable[1] = 0.0F;
        process(en);
        en->prev[0] = en->prev[1] = 0.0F;
        return;
    }
    f32 scale = motion_scale(w, e);   // (the up special's step times param_special_hi's pass_mul: 1.1 from the ground, 1.08 in the air)
    f32 lr = en->reset == MOT_GROUND_TRANS_LOOP ? (f32)e->posture.facing : en->lr;
    f32 mx = x->trans_delta.z * lr * scale;
    f32 my = x->trans_delta.y * scale;
    if (x->status_frame == 0) { mx = en->prev[0]; if (x->kinetic_type == 100 && x->mot_muly_on == 2 && fighter_is(w, e, "ryu", "ken")) my = en->prev[1]; }   // (the air Shoryuken's first tick carries the fall speed, sp_ryu_air 775)
    else if (en->abs_first) {   // (the origin the game's step measures from is reset with the energy: the first step is Trans(f) itself)
        mx = x->trans.z * lr * scale;   // (x only: Peach's parasol start climbs by the plain step in the same tick)
        if (en->abs_first == 2) my = x->trans.y * scale;   // (the air up special's Trans phase, 68 then 69)
        if (x->kinetic_type == 18 || (x->status == UST_SPECIAL_HI && fighter_is(w, e, "samusd", NULL))) my = x->trans.y * scale;   // (Dark Samus's Screw Attack, kinetic 53, starts the same way: sp_samusd_uphit 335, 4.4275 x 0.96; claim ult.samusd.screw-first-step)
        // (MOTION_AIR resets the origin in both axes: Buddy's Flutter Jump rises by the whole Trans offset on its first step, sp_buddy_art 776; claim ult.kinetic.motion-air-first)
    }
    en->abs_first = 0;
    if (x->kinetic_type == 69 && x->status_frame == 6 && x->status == 478 && fighter_is(w, e, "pzenigame", NULL)) {   // Squirtle's Waterfall: the Trans phase's first step is Trans(f) itself in the air (-0.047, 0.121 at sp_pzenigame_air 773) and none on the floor (sp_pzenigame_uphit 333); claim ult.pzenigame.waterfall-step
        if (e->situation == SM_GROUND) mx = my = 0.0F;
        else mx = x->trans.z * lr * scale, my = x->trans.y * scale;
    }
    // Rising Uppercut (SPECIAL_HI_JUMP 493, kinetic 67, from the floor) shows no motion speed on its first two records and the rise starts on the third (sp_littlemac_uphit 325 .. 327: 0, 0, 1.698 where the
    // Trans slope gives -1.437 carried, 1.464, 1.698); claim ult.littlemac.uppercut-start
    if (x->kinetic_type == 67 && x->status == 493 && x->status_frame <= 1 && fighter_is(w, e, "littlemac", NULL)) mx = my = 0.0F;
    // Rising Uppercut in the air (kinetic 69, SPECIAL_HI_JUMP 493): the stick past special_hi_dir_stick_x turns the climb special_hi_dir_mul degrees toward it, from the second record (sp_littlemac_w42g_uppercut_ledge
    // 404: (0, 2.0026) is (-0.6188, 1.9046) with the stick back, 18 degrees; the first record's carried step is unturned). Tier 3, one witness; claim ult.littlemac.uppercut-turn
    // The rule is the super jump's for every fighter (the kinetic types SUPER_JUMP_PUNCH 67 / _AIR_TRANS 69 read the status's CONST_DIR_STICK_X 0x1000008 and CONST_DIR_MUL 0x1000009,
    // which super_jump_punch's callers set from their params): Mario's air Super Jump Punch with the stick held back after its turn climbs 12 degrees toward it from its first Trans
    // step (upb_ledge_mario_below 369: (-1.21, 8.211) is (-2.89, 7.781)), and so catches the ledge ten ticks sooner (397). EXT-LEDGE, claim ult.kinetic.sjp-dir
    f32 sjp_dx = 0.0F, sjp_dm = 0.0F;
    const bool sjp_dir = (x->kinetic_type == 67 || x->kinetic_type == 69) && x->status_frame >= (fighter_is(w, e, "littlemac", NULL) ? 2u : 1u) &&
                         ult_wk_get_float(x, 0x1000008u, &sjp_dx) && ult_wk_get_float(x, 0x1000009u, &sjp_dm) && sjp_dm != 0.0F && sm_absf(x->pad.stick[0]) >= sjp_dx;
    if (sjp_dir) {
        f32 sn, cs, phi = sjp_dm * (x->pad.stick[0] > 0.0F ? -1.0F : 1.0F) * (ULT_PI / 180.0F);
        ult_sincos(phi, &sn, &cs);
        f32 tx = mx * cs - my * sn;
        my = mx * sn + my * cs;
        mx = tx;
    }
    // Meta Knight's Drill Rush (SPECIAL_S_RUSH, kinetic 0x68): the rush goes along the body's pitch, PostureModule's rot x that the status's exec turns by the stick's y
    // (rush_rot_speed_max a frame): the motion's step turned up (or down) by it in the facing's plane (sp_metaknight_pt_drill_up 367 .. 379: 3, 12, 21, 30, 39 degrees with the stick up;
    // PT1219, claim ult.metaknight.rush-steer)
    if (x->kinetic_type == 0x68 && fighter_is(w, e, "metaknight", NULL) && x->rot[0] != 0.0F) {
        f32 sn, cs, phi = -x->rot[0] * (f32)e->posture.facing * (ULT_PI / 180.0F);
        ult_sincos(phi, &sn, &cs);
        f32 tx = mx * cs - my * sn;
        my = mx * sn + my * cs;
        mx = tx;
    }
    if (x->kinetic_type == 101 && fighter_is(w, e, "dolly", NULL)) mx *= ult_vl(w, e, "param_special_lw", "attack_air_speed_x_mul"), my *= ult_vl(w, e, "param_special_lw", "attack_air_speed_y_mul");
    if (x->kinetic_type == 100 && fighter_is(w, e, "dolly", NULL)) mx *= ult_vl(w, e, "param_special_hi", "speed_x_mul"), my *= (my > 0.0F || en->prev[1] > 0.0F) ? ult_vl(w, e, "param_special_hi", e->coll.floor_dist > 0.001F ? "air_speed_y_mul" : "speed_y_mul") : 1.0F;   // (the rise and the step after it: sp_dolly_art 831 .. 833; the fall back down is the animation's slope whole)
    if (x->kinetic_type == 100 && (fighter_is(w, e, "ryu", "ken"))) {   // Shoryuken's jump: x speed_x_mul_<strength>, the rise y speed_y_mul_<strength> (air_speed_y_mul_<strength> off the floor); claim ult.ryu.hi-jump
        s32 str = 2;
        (void)ult_wk_get_int(x, 0x11000005u, &str);
        static const char *const sk[3] = { "s", "m", "w" };
        if (str < 0 || str > 2) str = 2;
        char k1[28], k2[28];
        snprintf(k1, sizeof k1, "speed_x_mul_%s", sk[str]);
        snprintf(k2, sizeof k2, "speed_y_mul_%s", sk[str]);
        mx *= ult_vl(w, e, "param_special_hi", k1);
        // (the rise off the floor takes speed_y_mul_<strength> from its first step; in the air the first step is the animation's plain one (the carried fall speed is below 0) and the next ones take
        // air_speed_y_mul_<strength> while the speed before was up: sp_ryu_air 776 .. 782, 4.852 then 4.439 x 1.05)
        if (x->mot_muly_on != 2) {   // (from the floor: set at the status start from the situation the tick before, the status has put the situation in the air already)
            if (my > 0.0F || en->prev[1] > 0.0F) my *= ult_vl(w, e, "param_special_hi", k2);
        } else if (en->prev[1] > 0.0F || (en->prev[1] == 0.0F && x->status_frame == 1)) {   // (a first step of 0 from the floor takes the air multiplier on the second, aircmd 814: 5.0949 = 4.852 x 1.05)
            char k3[28];
            snprintf(k3, sizeof k3, "air_speed_y_mul_%s", sk[str]);
            // (Ken's air Shoryuken rises as Ryu's does, 1.05 for W, not by his own table's 0.75: sp_ken_air 777 .. 782; Ryu's values for M and S are taken for him too, untraced; fitted)
            static const f32 kRyuAir[3] = { 1.4F, 1.2F, 1.05F };
            my *= fighter_is(w, e, "ken", NULL) ? kRyuAir[str] : ult_vl(w, e, "param_special_hi", k3);
        }
    }
    // (no start_speed_y_mul on top: sp_dolly_art 771 .. 800 show the motion's y at the animation's slope x the model scale x 0.5 alone, in the stop and out of it; the earlier second 0.5 came from a stopped tick)
    if (x->kinetic_type == 0x65 && fighter_is(w, e, "bayonetta", NULL) && x->status_frame == 0) {
        mx = my = 0.0F;   // (the first record's motion speed is 0, sp_bayonetta_abu 366)
    } else if (x->kinetic_type == 0x65 && fighter_is(w, e, "bayonetta", NULL)) {   // After Burner Kick (the air special S, up / down; type table hook main+0x830070: the step turns by ab_u_rotate / ab_d_rotate degrees in the forward / up plane and takes ab_u / ab_d_motion_speed_mul; claim ult.bayonetta.afterburner-motion)
        bool ok = false;
        u32 su = ult_lua_cval("FIGHTER_BAYONETTA_STATUS_KIND_SPECIAL_AIR_S_U", &ok);
        bool up = ok && (u32)x->status == su;
        f32 f = mx * lr, ang = ult_vl(w, e, "param_special_s", up ? "ab_u_rotate" : "ab_d_rotate") * (ULT_PI / 180.0F), sn, cs;
        f32 mul = ult_vl(w, e, "param_special_s", up ? "ab_u_motion_speed_mul" : "ab_d_motion_speed_mul");
        ult_sincos(ang, &sn, &cs);
        mx = (f * cs - my * sn) * mul * lr;
        my = (f * sn + my * cs) * mul;
    }
    if (x->kinetic_type == 0x68 && fighter_is(w, e, "bayonetta", NULL) && en->speed[1] >= 0.0F)   // (the hook's multiplier, read off the energy's speed of the tick before)
        my *= ult_vl(w, e, "param_special_hi", !ult_sflag(x, 0xE) ? "speed_mul_y" : !ult_sflag(x, 0xF) ? "air_speed_mul_y" : "speed_mul_y_2nd");
    if (x->mot_mul != 0.0F && x->status_frame != 0) mx *= x->mot_mul, my *= x->mot_muly_on ? x->mot_muly : x->mot_mul;
    if (x->kinetic_type == 19 && x->status == 478 && (fighter_is(w, e, "marth", "lucina") || fighter_is(w, e, "roy", "chrom"))) {
        // the sword fighters' Dolphin Slash / Soaring Slash (MOTION_AIR_ANGLE): the Trans step turns by the work float 0x1000007 (radians, the lua's main sets it from the stick: +-20 degrees at full
        // tilt; sp_marth_back 506: (2.97, 13.20) -> (7.31, 11.39)); claim ult.marth.hi-angle. ref: lua2cpp_marth SPECIAL_HI main (set_float 0x1000007)
        f32 ang = 0.0F;
        if (ult_wk_get_float(x, 0x1000007u, &ang) && ang != 0.0F) {
            f32 sn, cs, ox = mx;
            ult_sincos(ang, &sn, &cs);
            mx = ox * cs - my * sn;   // (a plain turn of the world step: the float is signed against the stick, -20 degrees for stick x +1)
            my = ox * sn + my * cs;
        }
    }
    bool ground = en->reset <= 3;
    if (ground || (x->kinetic_type == 67 && (e->situation == SM_GROUND || fighter_is(w, e, "pzenigame", NULL)))) my = 0.0F;   // (the super jump's ground start moves along the floor: x only; its air-trans type 69 on the floor rises at the Trans step and the fighter leaves it: Shulk's Vault, sp_shulk_art 772; claim ult.kinetic.super-jump-floor)   // (the super jump's step along the floor: x only until it leaves)
    en->speed[0] = mx + x->mot_extra[0];
    en->speed[1] = my + x->mot_extra[1];
    en->prev[0] = mx;
    en->prev[1] = my;
    en->update_flag = 1;
}

// --- stop (FighterKineticEnergyStop) --------------------------------------------------------------------------

// ref: main+0x6D8560 (setup), main+0x6D8100 (init: RUN_BRAKE brakes by ground_brake ·
// run_brake_brake_mul to 0)
// The stop energy's init by reset type (main+0x6D8100's jump table at 0x44BEB9C): GROUND (0) brakes by
// ground_brake within common's ground_speed_limit, AIR (7) by air_brake_x within air_speed_x_limit,
// RUN_BRAKE (0x13) by ground_brake · run_brake_brake_mul.
static void stop_setup(World *w, Entity *e, s32 reset, f32 sx)
{
    UltExt *x = ult_ext(e);
    setup(e, ULT_KE_STOP, reset, sx, 0.0F);
    UltEnergy *en = &x->en[ULT_KE_STOP];
    en->stable[0] = en->stable[1] = 0.0F;
    if (reset == STOP_GROUND) {
        en->brake[0] = ult_fp(w, e, "ground_brake");
        en->limit[0] = ult_cp(w, e, "ground_speed_limit");
    } else if (reset == STOP_AIR) {
        en->brake[0] = ult_fp(w, e, "air_brake_x");
        en->limit[0] = ult_cp(w, e, "air_speed_x_limit");
    } else if (reset == STOP_CATCH_DASH) {
        // (the dash grab's pull: the carried dash slides out by ground_brake * catch_dash_brake_mul; claim ult.kinetic.catch-dash-pull)
        en->brake[0] = ult_fp(w, e, "ground_brake") * ult_cp(w, e, "catch_dash_brake_mul");
    } else {
        en->brake[0] = ult_fp(w, e, "ground_brake") * ult_cp(w, e, "run_brake_brake_mul");
    }
}

void ult_stop_reset(World *w, Entity *e, s32 reset, f32 sx) { stop_setup(w, e, reset, sx); }

// The reset a status's lua asks for (sv_kinetic_energy::reset_energy, KineticEnergy::reset_energy): as ult_energy_reset, and a ground stop started from a speed past the walk's maximum brakes at
// stop_over_speed_brake_mul x ground_brake (Ike's Quick Draw end: -1.14 against walk_speed_max 0.912 brakes by 0.224 a tick; the threshold is a fit from one point; claim ult.kinetic.stop-over-speed).
// Not the engine's own resets (Mewtwo's Shadow Ball recoil sets its own brake).
static void motion_setup(World *w, Entity *e, s32 reset, f32 sx, f32 sy);
void ult_energy_reset_lua(World *w, Entity *e, s32 id, s32 reset, f32 sx, f32 sy)
{
    // a status's reset of the motion energy is the energy's own setup (main+0x6D6480): the origin of its Trans steps is reset, so a fighter-own status's first step is the Trans offset itself (Kazuya's
    // Demon Flip, 477: reset_energy(KE_MOTION, AIR_TRANS) then enable; sp_demon_ground 482: +0.255 = the absolute Trans at frame 0.667 x scale; claim ult.kinetic.motion-first-step)
    if (id == ULT_KE_MOTION) {
        motion_setup(w, e, reset, sx, sy);
        return;
    }
    ult_energy_reset(w, e, id, reset, sx, sy);
    if (id == ULT_KE_STOP && reset == STOP_GROUND && sm_absf(sx) > ult_fp(w, e, "walk_speed_max"))
        ult_ext(e)->en[ULT_KE_STOP].brake[0] *= ult_cp(w, e, "stop_over_speed_brake_mul");
}

// The directional air dodge's stop energy (ref: common setup_escape_air_slide_common, exec_escape_air_slide:
// reset FREE / ESCAPE_AIR_SLIDE, stable 0, no limit): the speed (sx, sy), braking by (bx, by) a frame toward
// rest; gravity and control off with no speed (KineticUtility::clear_unable_energy).
void ult_escape_air_stop(World *w, Entity *e, f32 sx, f32 sy, f32 bx, f32 by)
{
    UltExt *x = ult_ext(e);
    (void)w;
    setup(e, ULT_KE_STOP, 0x17, sx, sy);   // ENERGY_STOP_RESET_TYPE_FREE
    UltEnergy *en = &x->en[ULT_KE_STOP];
    en->stable[0] = en->stable[1] = 0.0F;
    en->brake[0] = bx;
    en->brake[1] = by;
    ult_energy_enable(e, ULT_KE_STOP, true);
    ult_energy_enable(e, ULT_KE_GRAVITY, false);
    ult_energy_enable(e, ULT_KE_CONTROL, false);
    x->en[ULT_KE_GRAVITY].speed[0] = x->en[ULT_KE_GRAVITY].speed[1] = 0.0F;
    x->en[ULT_KE_CONTROL].speed[0] = x->en[ULT_KE_CONTROL].speed[1] = 0.0F;
}

// The slide's end (exec_escape_air_slide, step 1 at escape_air_slide_time): the stop energy's speed goes on as
// the air control's x (reset FALL_ADJUST_NO_CAP: kept past air_speed_x_stable) and gravity's y; the stop off.
void ult_escape_air_kine_fall(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    f32 sx = x->en[ULT_KE_STOP].speed[0], sy = x->en[ULT_KE_STOP].speed[1];
    control_setup(w, e, CTRL_FALL_ADJUST_NO_CAP, sx, 0.0F);
    gravity_setup(w, e, GRAV_GRAVITY, sy);
    ult_energy_enable(e, ULT_KE_CONTROL, true);
    ult_energy_enable(e, ULT_KE_GRAVITY, true);
    ult_energy_enable(e, ULT_KE_STOP, false);
    x->en[ULT_KE_STOP].speed[0] = x->en[ULT_KE_STOP].speed[1] = 0.0F;
}

// --- change_kinetic -------------------------------------------------------------------------------------------

// --- the fighters' own kinetic types (FIGHTER_KINETIC_TYPE_<FIGHTER>_*, numbered from 0x64 per fighter) --------------------------------------
// What the game's C++ sets up for each, read off the traces of the ground specials (sp_<fighter>_ground; claim ult.kinetic.fighter-own): the energies
// on, and the speeds the type itself gives. A status's lua sets the rest with the energy natives. The energies a type turns off keep their speed
// (the traces show the stale value in the probe's vel).
static bool fighter_is(World *w, const Entity *e, const char *a, const char *b)
{
    const UltChar *kd = ult_kirby_donor(w, e);   // (Kirby with a copy ability runs the donor's special N, whose kinetic type objects are the donor's: Ness's air PK Flash, sp_kirby_copy_ness 771; claim ult.kirby.copy-kinetic)
    const char *n = kd ? kd->base.name : ult_char(w, e)->base.name;
    return !strcmp(n, a) || (b && !strcmp(n, b));
}

static bool own_peach_kind(World *w, const Entity *e) { return fighter_is(w, e, "peach", "daisy"); }

// Peach and Daisy (one lua2cpp module's worth of code; the types 0x63 .. 0x6F). ref: lua2cpp_peach / _daisy status 0x1DD (SPECIAL_S) .. 0x1E3
static bool own_peach(World *w, Entity *e, s32 type, const f32 c[2])
{
    UltExt *x = ult_ext(e);
    f32 lr = (f32)e->posture.facing;
    switch (type) {
    case 0x67:   // SPECIAL_S_START (ground; the hop's wind-up): the air control energy backwards at the air stable speed, the motion's energy on
        motion_setup(w, e, MOT_AIR_TRANS, 0.0F, 0.0F);   // (nothing carried: the dash's brake speed is not the motion energy's, sp_peach_hit_smash 325)
        x->en[ULT_KE_MOTION].abs_first = 1;
        control_setup(w, e, CTRL_FALL_ADJUST_NO_CAP, -lr * ult_fp(w, e, "air_speed_x_stable"), 0.0F);
        ult_energy_enable(e, ULT_KE_MOTION, true);
        ult_energy_enable(e, ULT_KE_CONTROL, true);
        return true;
    case 0x68:   // SPECIAL_S_AIR_START (the Bomber's air wind-up): up at special_s_start_speed_y under the air's gravity, and the motion's energy (sp_peach_air 327: gravity 1.1, 1.03, .. and the Trans step from 333)
        motion_setup(w, e, MOT_AIR_TRANS, 0.0F, 0.0F);
        x->en[ULT_KE_MOTION].abs_first = 1;
        gravity_setup(w, e, GRAV_GRAVITY, ult_vl(w, e, "param_special_s", "special_s_start_speed_y"));
        ult_energy_enable(e, ULT_KE_MOTION, true);
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        return true;
    case 0x69: {   // SPECIAL_S_JUMP: up at special_s_jump_speed_y under special_s_jump_accel_y (special_s_jump_dec_accel_y once falling), forward at jump_speed_x (flick_x on a flick); the stop brakes from the 5th frame
        f32 sp = ult_sflag(x, 13) ? ult_vl(w, e, "param_special_s", "special_s_jump_speed_flick_x") : ult_vl(w, e, "param_special_s", "special_s_jump_speed_x");
        sp *= ult_vl(w, e, "param_special_s", "special_s_jump_speed_mul_x");
        gravity_setup(w, e, GRAV_GRAVITY, ult_vl(w, e, "param_special_s", "special_s_jump_speed_y"));
        x->en[ULT_KE_GRAVITY].accel[1] = -ult_vl(w, e, "param_special_s", "special_s_jump_accel_y");
        x->en[ULT_KE_GRAVITY].stable[1] = ult_vl(w, e, "param_special_s", "special_s_jump_stable_y");
        stop_setup(w, e, STOP_AIR, lr * sp);
        x->en[ULT_KE_STOP].brake[0] = 0.0F;
        x->en[ULT_KE_STOP].limit[0] = -1.0F;
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        ult_energy_enable(e, ULT_KE_STOP, true);
        return true;
    }
    case 0x64:   // SPECIAL_AIR_HI_START (the parasol's wind-up in the air): the air control energy from the carried x times special_hi_start_air_speed_x_mul, gravity from rest accelerating
        // by special_hi_start_air_accel_y a tick to the fall speed; the motion's energy is off until the script's change to 0x65 (sp_peach_air 987: control -0.0282 = -0.042 x 0.67,
        // gravity 0, -0.5, -1.0, -1.19; claim ult.peach.parasol-air-start)
        control_setup(w, e, CTRL_FALL_ADJUST, c[0] * ult_vl(w, e, "param_special_hi", "special_hi_start_air_speed_x_mul"), 0.0F);
        gravity_setup(w, e, GRAV_GRAVITY, 0.0F);
        x->en[ULT_KE_GRAVITY].accel[1] = -ult_vl(w, e, "param_special_hi", "special_hi_start_air_accel_y");
        ult_energy_enable(e, ULT_KE_CONTROL, true);
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        return true;
    case 0x65:   // SPECIAL_HI_MOTION_AIR_ANGLE / SPECIAL_AIR_HI_START / SPECIAL_HI_MOTION_AIR_ANGLE (the parasol's start: the Trans step times special_hi_start_trans_speed_mul, motion_scale): the motion's air energy
        motion_setup(w, e, MOT_AIR_TRANS, c[0], c[1]);
        x->en[ULT_KE_MOTION].abs_first = 1;
        ult_energy_enable(e, ULT_KE_MOTION, true);
        return true;
    case 0x66: {   // SPECIAL_HI_FALL (the parasol): the air control energy from the carried x, accelerating special_hi_fall_accel_x_mul times the air's; gravity from rest at special_hi_fall_accel_y_mul times the air's, to that times the stable fall speed
        f32 mx = ult_vl(w, e, "param_special_hi", "special_hi_fall_accel_x_mul"), my = ult_vl(w, e, "param_special_hi", "special_hi_fall_accel_y_mul");
        control_setup(w, e, CTRL_FALL_ADJUST_NO_CAP, c[0], 0.0F);
        x->en[ULT_KE_CONTROL].mul_x *= mx;
        x->en[ULT_KE_CONTROL].add_x *= mx;
        gravity_setup(w, e, GRAV_GRAVITY, 0.0F);
        x->en[ULT_KE_GRAVITY].accel[1] *= my;
        x->en[ULT_KE_GRAVITY].stable[1] *= my;
        ult_energy_enable(e, ULT_KE_CONTROL, true);
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        return true;
    }
    case 0x6C: {   // SPECIAL_AIR_N (Toad in the air): the fall goes on with the speed it had, the sideways speed it had becomes a stop energy braking by special_n_air_brake_x
        // (the carried x over special_n_start_speed_x_mul: sp_peach_air 327, 0.0667 -> 0.0333, then -0.0025 a tick; claim ult.peach.toad-air; a fit to the one sample)
        gravity_setup(w, e, GRAV_GRAVITY, c[1]);
        f32 mul = ult_vl(w, e, "param_special_n", "special_n_start_speed_x_mul");
        stop_setup(w, e, STOP_AIR, mul > 0.0F ? c[0] / mul : c[0]);
        x->en[ULT_KE_STOP].brake[0] = ult_vl(w, e, "param_special_n", "special_n_air_brake_x");
        x->en[ULT_KE_STOP].limit[0] = -1.0F;
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        ult_energy_enable(e, ULT_KE_STOP, true);
        return true;
    }
    case 0x6D:   // SPECIAL_AIR_N_RAISE (the script's change at the spores' frame): gravity restarts from special_n_attack_speed_y, special_n_attack_accel_y a tick down to special_n_attack_stable_y;
        // the stop energy goes on (sp_peach_air 335: -0.025 a tick; claim ult.peach.toad-air)
        gravity_setup(w, e, GRAV_GRAVITY, ult_vl(w, e, "param_special_n", "special_n_attack_speed_y"));
        x->en[ULT_KE_GRAVITY].accel[1] = -ult_vl(w, e, "param_special_n", "special_n_attack_accel_y");
        x->en[ULT_KE_GRAVITY].stable[1] = ult_vl(w, e, "param_special_n", "special_n_attack_stable_y");
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        ult_energy_enable(e, ULT_KE_STOP, true);
        return true;
    case 0x6B:   // SPECIAL_S_HIT_END (the Bomber's rebound off a hit): up at special_s_hit_speed_y (1.4, the air's gravity from there), back from the target at special_s_hit_speed_x on the control
        // energy (sp_peach_hit_smash 347: gravity +1.4 and control +0.95 facing left; claim ult.peach.bomber-hit-end)
        gravity_setup(w, e, GRAV_GRAVITY, ult_vl(w, e, "param_special_s", "special_s_hit_speed_y"));
        control_setup(w, e, CTRL_FALL_ADJUST_NO_CAP, lr * ult_vl(w, e, "param_special_s", "special_s_hit_speed_x"), 0.0F);
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        ult_energy_enable(e, ULT_KE_CONTROL, true);
        return true;
    case 0x6E:   // UNIQ_FLOAT (Peach's / Daisy's float, status 0x1E8 / 0x1E9): the air control energy alone (the air's acceleration and speed limit under the stick), no gravity, no motion step
        // (sp_peach_float 361 .. 470: the energies 756 = control + the damage, wind, ground, jostle ones; the speed grows by 0.0667 a tick to stick x air_speed_x_stable; claim ult.peach.float-energy)
        control_setup(w, e, CTRL_FALL_ADJUST, c[0], 0.0F);
        ult_energy_enable(e, ULT_KE_CONTROL, true);
        return true;
    case 0x6A:   // SPECIAL_S_BRAKE (ground): the stop energy goes on braking by special_s_jump_dec_accel_x; gravity is off with its speed left
        x->en[ULT_KE_STOP].brake[0] = ult_vl(w, e, "param_special_s", "special_s_jump_dec_accel_x");
        ult_energy_enable(e, ULT_KE_STOP, true);
        if (x->status == 0x1E3 && e->situation == SM_AIR) {   // AWAY_END in the air: the fall restarts at the carried speed over special_s_end_speed_mul_y (2.0), special_s_jump_dec_accel_y a tick down to
            // -special_s_jump_stable_y (sp_peach_bomber_air 363: -1.0 -> -0.5, -0.55, -0.6 ..; claim ult.peach.bomber-away-end)
            f32 my = ult_vl(w, e, "param_special_s", "special_s_end_speed_mul_y");
            gravity_setup(w, e, GRAV_GRAVITY, my > 0.0F ? c[1] / my : c[1]);
            x->en[ULT_KE_GRAVITY].accel[1] = -ult_vl(w, e, "param_special_s", "special_s_jump_dec_accel_y");
            x->en[ULT_KE_GRAVITY].stable[1] = ult_vl(w, e, "param_special_s", "special_s_jump_stable_y");
            ult_energy_enable(e, ULT_KE_GRAVITY, true);
            return true;
        }
        x->own_keep = 1u << ULT_KE_GRAVITY;
        return true;
    default:
        return false;
    }
}

// KineticModule::change_kinetic from a game script: Peach's / Daisy's brake type takes effect on the next tick's step (the jump: the script's frame 4 shows in the
// record of the frame after, as type 106, with the stop energy braking and the gravity energy still on, until the status's own change; claim
// ult.kinetic.script-deferred). The other types change at once (the air dodge's turn to FALL).
static void kinetics_step(World *w, Entity *e);
void ult_change_kinetic_script(World *w, Entity *e, s32 type)
{
    if (type == 0x6A && fighter_is(w, e, "peach", "daisy")) {
        ult_ext(e)->kin_pending = (u16)type;
        ult_ext(e)->kin_pending_tick = (u16)(w->tick & 0x7FFF);
        return;
    }
    UltExt *x = ult_ext(e);
    if (type == 0x6D && x->kinetic_type == 0x6C && fighter_is(w, e, "peach", "daisy")) {   // Toad's raise in the air: this tick's step is the old type's, the record shows the new one (sp_peach_air 335; claim ult.peach.toad-air)
        kinetics_step(w, e);
        ult_change_kinetic(w, e, type);
        x->kin_hold = 1;
        return;
    }
    if ((x->kinetic_type == 18 || x->kinetic_type == 19) && type < 100 && type != x->kinetic_type && on(x, ULT_KE_MOTION)) {
        // the game steps its energies before a script runs: this tick's step is the motion's, and the new type starts from the speed it left (no first step of its own;
        // Buddy's Flutter Jump turning to a fall at its frame 35: gravity shows 0.0105 = the motion's last step, not that minus the fall's accel; claim ult.kinetic.script-after-step)
        kinetics_step(w, e);
        ult_change_kinetic(w, e, type);
        x->kin_hold = 1;
        return;
    }
    ult_change_kinetic(w, e, type);
    if (type >= 100 && !(type == 0x6C && x->status == 486 && fighter_is(w, e, "metaknight", NULL))) ult_ext(e)->kin_hold = 1;   // (the cape's end is the status's init type: its brake steps from the second record, sp_metaknight_cape_hit 409 .. 410)
}

// KineticModule::add_speed(self, Vector3f) from a game script, on the motion types 18 / 19 (the main energy is the motion's): the game steps its energies before the script runs,
// so this tick's step is taken first; the vector joins the energy's speed, which the record shows at once and which stays on top of the Trans step (Pyra's Flare Jump dives by
// -7 a tick from its frame 32: vel.motion -4.6 -> -11.6 -> -13.4, sp_elight_art 801 .. 804; claim ult.kinetic.motion-add-speed)
bool ult_kinetic_add_speed(World *w, Entity *e, f32 sx, f32 sy)
{
    UltExt *x = ult_ext(e);
    if ((x->kinetic_type != 18 && x->kinetic_type != 19) || !on(x, ULT_KE_MOTION)) return false;
    kinetics_step(w, e);
    UltEnergy *en = &x->en[ULT_KE_MOTION];
    x->mot_extra[0] += sx;
    x->mot_extra[1] += sy;
    en->speed[0] += sx;
    en->speed[1] += sy;
    en->has_disp = 0;
    x->kin_hold = 1;
    return true;
}

static void kinetic_pending(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    s32 type = x->kin_pending;
    if (fighter_is(w, e, "peach", "daisy") && type == 0x6A && (x->kinetic_type == 0x69 || x->kin_pending_tick == 0xFFFFu)) {
        // (the record shows the type a tick before the stop energy's brake starts)
        if (x->kin_pending_tick != 0xFFFFu) {
            x->kinetic_type = (u8)type;
            x->kin_pending_tick = 0xFFFFu;
            return;
        }
        x->en[ULT_KE_STOP].brake[0] = ult_vl(w, e, "param_special_s", "special_s_jump_dec_accel_x");
        x->kin_pending = 0;
        return;
    }
    x->kin_pending = 0;
    ult_change_kinetic(w, e, type);
}

// Luigi (FIGHTER_KINETIC_TYPE_LUIGI_*, 0x63 ..). ref: lua2cpp_luigi status 0x1DD (SPECIAL_S) .. 0x1E7
static bool own_luigi(World *w, Entity *e, s32 type, const f32 c[2])
{
    UltExt *x = ult_ext(e);
    f32 lr = (f32)e->posture.facing;
    switch (type) {
    case 0x64:   // SPECIAL_S (the Green Missile's start): the stop energy on the ground from the carried speed
        // the carried speed is cut by speed_x_mul (0.8) and brakes by brake_x (0.02) from a run (sp_luigi_side_hit 333: -1.6255 -> -1.3005, -1.2805 ...; claim ult.luigi.missile-start-speed)
        stop_setup(w, e, STOP_GROUND, c[0] * ult_vl(w, e, "param_special_s", "speed_x_mul"));
        x->en[ULT_KE_STOP].brake[0] = ult_vl(w, e, "param_special_s", "brake_x");
        ult_energy_enable(e, ULT_KE_STOP, true);
        return true;
    case 0x66: {   // SPECIAL_S_RAM: the missile's flight, ram_speed_x / _y to their _charge values by the charge (the charge status's float / charge_frame), falling by ram_accel_y
        f32 ch = 0.0F;
        ult_wk_get_float(x, 0x1000007u, &ch);
        f32 u = ch / ult_vl(w, e, "param_special_s", "charge_frame");
        if (u > 1.0F) u = 1.0F;
        f32 sx = ult_vl(w, e, "param_special_s", "ram_speed_x"), sxc = ult_vl(w, e, "param_special_s", "ram_speed_x_charge");
        f32 sy = ult_vl(w, e, "param_special_s", "ram_speed_y"), syc = ult_vl(w, e, "param_special_s", "ram_speed_y_charge");
        stop_setup(w, e, STOP_AIR, lr * (sx + (sxc - sx) * u));
        x->en[ULT_KE_STOP].brake[0] = 0.0F;
        x->en[ULT_KE_STOP].limit[0] = -1.0F;
        gravity_setup(w, e, GRAV_GRAVITY, sy + (syc - sy) * u);
        x->en[ULT_KE_GRAVITY].accel[1] = -ult_vl(w, e, "param_special_s", "ram_accel_y");
        x->en[ULT_KE_GRAVITY].stable[1] = ult_vl(w, e, "param_special_s", "ram_speed_y_max");
        ult_energy_enable(e, ULT_KE_STOP, true);
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        return true;
    }
    case 0x67:   // SPECIAL_S_END (on the ground): the stop energy goes on, braking by end_brake_x
        x->en[ULT_KE_STOP].brake[0] = ult_vl(w, e, "param_special_s", "end_brake_x");
        ult_energy_enable(e, ULT_KE_STOP, true);
        return true;
    case 0x68:   // SPECIAL_S_END in the air (the missile's end after a hit or the flight): the stop energy goes on from the carried x braking by end_brake_x, the gravity energy from rest accelerating
        // by end_accel_y (sp_luigi_missile_series 526 .. 530: gravity 0, -0.1, -0.2; claim ult.luigi.missile-end-air)
        stop_setup(w, e, STOP_AIR, x->stopped ? 0.0F : c[0]);   // (begun in the hit's stop the speed it carries is gone: the place stays at the contact through the stop, 526 .. 539)
        x->en[ULT_KE_STOP].brake[0] = ult_vl(w, e, "param_special_s", "end_brake_x");
        gravity_setup(w, e, GRAV_GRAVITY, 0.0F);
        x->en[ULT_KE_GRAVITY].accel[1] = -ult_vl(w, e, "param_special_s", "end_accel_y");
        ult_energy_enable(e, ULT_KE_MOTION, false);
        ult_energy_enable(e, ULT_KE_STOP, true);
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        return true;
    case 0x69:   // SPECIAL_LW (the Cyclone, on the ground): the control energy alone
        control_setup(w, e, CTRL_FALL_ADJUST_NO_CAP, c[0], 0.0F);
        // on the floor the carried run speed is cut to limit_x on the second tick and brakes by ground_brake (sp_luigi_down_hit 333 .. 337: -1.531, -1.1, -1.004, -0.908; claim ult.luigi.cyclone-ground-brake)
        if (e->situation == SM_GROUND) {
            // (the brake first, then the cut to limit_x: -1.147 brakes to -1.051 and -1.531 to -1.1; sp_luigi_cyclone_mash 367 .. 369)
            x->en[ULT_KE_CONTROL].stable[0] = 0.0F;
            x->en[ULT_KE_CONTROL].limit[0] = ult_vl(w, e, "param_special_lw", "limit_x");
            x->en[ULT_KE_CONTROL].brake[0] = ult_fp(w, e, "ground_brake");
        }
        ult_energy_enable(e, ULT_KE_CONTROL, true);
        return true;
    case 0x6A: {   // SPECIAL_LW in the air (the Cyclone): started from the air it falls at once at air_speed_y_stable, in the gravity energy and (for the first record) in the control energy as well
        // (sum -2.64); started from the floor (the B that lifts it, the status's exec asks for the type before it sets the air situation) from rest, then lifted by RISE_Y in own_update; the carried
        // x on the air control energy, cut to air_limit_x and braking by air_brake_x; no motion energy (sp_luigi_cyclone_air 373 .. 412; claim ult.luigi.cyclone-rise)
        // Entered rising (or without the stick pulled down, the fast fall's input) the jump's y is kept and falls by the gravity: the first record shows it less air_accel_y in both
        // energies (pt_dair_lw_luigi 349: the jump's 1.771 -> 1.688 + 1.688, then 1.605, 1.522 .. to -1.32; 681: 1.83 + 1.83), the playtest 2026-12-19's "Cyclone falls too fast"
        const f32 carried = x->en[ULT_KE_GRAVITY].speed[1];
        const bool keep = e->situation != SM_GROUND && (carried > 0.0F || x->pad.stick[1] > -0.7F);
        f32 fall = e->situation == SM_GROUND ? 0.0F : keep ? carried : -ult_fp(w, e, "air_speed_y_stable");
        control_setup(w, e, CTRL_FALL_ADJUST_NO_CAP, c[0], fall);
        gravity_setup(w, e, GRAV_GRAVITY, fall);
        x->en[ULT_KE_GRAVITY].accel[1] = e->situation == SM_GROUND || keep ? -ult_fp(w, e, "air_accel_y") : 0.0F;
        x->en[ULT_KE_CONTROL].stable[0] = 0.0F;   // (the brake first, then the cut to air_limit_x: the carried 0.7175 brakes to 0.71, then is cut to 0.70; sp_luigi_cyclone_air 372 .. 375)
        x->en[ULT_KE_CONTROL].limit[0] = ult_vl(w, e, "param_special_lw", "air_limit_x");
        {   // (the B that lifts it set RISE_Y in this very exec, before the type's set-up ran)
            f32 rise = 0.0F;
            if (ult_wk_get_float(x, 0x1000008u, &rise) && rise > 0.0F) {
                x->en[ULT_KE_GRAVITY].speed[1] += rise;
                f32 mx = ult_vl(w, e, "param_special_lw", "buoyancy_max");
                if (x->en[ULT_KE_GRAVITY].speed[1] > mx) x->en[ULT_KE_GRAVITY].speed[1] = mx;
                x->en[ULT_KE_GRAVITY].accel[1] = -ult_fp(w, e, "air_accel_y");
                x->en[ULT_KE_CONTROL].speed[1] = x->en[ULT_KE_GRAVITY].speed[1] + x->en[ULT_KE_GRAVITY].accel[1];   // (the control energy shows the same y once: sum 1.134 = 2 x 0.567)
            }
        }
        ult_energy_enable(e, ULT_KE_MOTION, false);
        ult_energy_enable(e, ULT_KE_CONTROL, true);
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        return true;
    }
    case 0x6B:  // SPECIAL_HI_FALL (after the Super Jump Punch): the motion's energy, gravity from the carried y, the air control; the fall stops accelerating at air_speed_y_stable (sp_luigi_ground 819: 1.32, 1.403, 1.486, 1.5)
        motion_setup(w, e, MOT_AIR_TRANS, 0.0F, 0.0F);
        gravity_setup(w, e, GRAV_GRAVITY, c[1]);
        x->en[ULT_KE_GRAVITY].stable[1] = ult_vl(w, e, "param_special_hi", "fall_y_max");   // (claim ult.kinetic.luigi-fall-max)
        control_setup(w, e, CTRL_FALL_ADJUST_NO_CAP, c[0], 0.0F);
        ult_energy_enable(e, ULT_KE_MOTION, true);
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        ult_energy_enable(e, ULT_KE_CONTROL, true);
        return true;
    default:
        return false;
    }
}

// Meta Knight (FIGHTER_KINETIC_TYPE_METAKNIGHT_*, 0x63 ..). ref: lua2cpp_metaknight status 0x1DC (SPECIAL_N) .. 0x1E4
// Bayonetta's Witch Twist (SPECIAL_HI, type 0x68; the type table's set-up main+0x82FCF0 case 4, hook main+0x830070 case 4): the motion energy alone in the air; the hook sets the energy's
// per-axis speed multiplier to (1, param_special_hi's speed_mul_y) while the energy's y speed is not negative, (1, 1) while it falls (claim ult.bayonetta.twist-y-mul)
static bool own_bayonetta(World *w, Entity *e, s32 type, const f32 c[2])
{
    UltExt *x = ult_ext(e);
    if (type == 0x65) {   // After Burner Kick (SPECIAL_AIR_S_U / _D): the motion energy alone, starting at rest whatever the air speed was (the first record's motion speed is 0, sp_bayonetta_abu 366; claim ult.bayonetta.afterburner-motion)
        motion_setup(w, e, MOT_AIR_TRANS, 0.0F, 0.0F);
        ult_energy_enable(e, ULT_KE_MOTION, true);
        return true;
    }
    if (type == 0x66) {   // the hit after the down After Burner Kick (SPECIAL_AIR_S_D_HIT; hook case 2): up at ab_d_hit_after_speed_y falling by ab_d_hit_after_accel_y to -ab_d_hit_after_max_speed_y, the stop
        // energy backing away from the facing at ab_d_hit_after_speed_x with no brake (sp_bayonetta_abha 400 .. 433). The stick's control energy (from ab_d_hit_after_stick_control_start_frame,
        // min_stick_x, min / max_accel_x, front / back_max_speed_x) is not modelled: the recording holds the stick still; claim ult.bayonetta.afterburner-hit
        gravity_setup(w, e, GRAV_GRAVITY, ult_vl(w, e, "param_special_s", "ab_d_hit_after_speed_y"));
        x->en[ULT_KE_GRAVITY].accel[1] = -ult_vl(w, e, "param_special_s", "ab_d_hit_after_accel_y");
        x->en[ULT_KE_GRAVITY].stable[1] = ult_vl(w, e, "param_special_s", "ab_d_hit_after_max_speed_y");   // (the fall speed cap, a magnitude: the cap holds with a brake)
        x->en[ULT_KE_GRAVITY].brake[1] = ult_vl(w, e, "param_special_s", "ab_d_hit_after_accel_y");
        stop_setup(w, e, STOP_AIR, -(f32)e->posture.facing * ult_vl(w, e, "param_special_s", "ab_d_hit_after_speed_x"));
        x->en[ULT_KE_STOP].brake[0] = 0.0F;
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        ult_energy_enable(e, ULT_KE_STOP, true);
        return true;
    }
    if (type != 0x68) return false;
    motion_setup(w, e, MOT_AIR_TRANS, c[0], c[1]);
    x->en[ULT_KE_MOTION].abs_first = 0;
    stop_setup(w, e, STOP_AIR, 0.0F);   // (the stop energy stays on at rest: energy_enabled 761, sp_bayonetta_ground 771)
    ult_energy_enable(e, ULT_KE_STOP, true);
    ult_energy_enable(e, ULT_KE_MOTION, true);
    return true;
}

// Sheik's Bouncing Fish (SPECIAL_LW; kinetic types 0x6A .. 0x6C of the fighter's type table, set-up main+0x1124350 cases 6 .. 8, per-frame hook main+0x1124E90): 0x6A the jump (gravity up at
// jump_speed_y / jump_air_speed_y with its accel times jump_accel_y_mul, the stop energy at jump_speed_x / jump_air_speed_x along the facing without a brake), 0x6B the attack (the stop energy
// carried, the hook multiplies its speed by attack_speed_x_mul each tick down to attack_speed_x_min), 0x6C the somersault (somersault_speed_x / _y; the hook steers the stop energy by the stick).
// Also 0x64, the side special's ground start: the stop energy alone (claim ult.sheik.bouncing-fish)
// Mr. Game & Watch (FIGHTER_KINETIC_TYPE_GAMEWATCH_*, 0x63 ..; claim ult.gamewatch.air-kinetics). Read off sp_gamewatch_pt_judge_air and sp_gamewatch_pt_oil_air (PT1219):
static bool own_gamewatch(World *w, Entity *e, s32 type, const f32 c[2])
{
    UltExt *x = ult_ext(e);
    switch (type) {
    case 0x64:   // SPECIAL_AIR_S (Judge in the air): the stop energy with the carried x braking by start_air_accel_x a tick, the fall going on under the air's gravity; the status' init
                 // then sets the stop energy to the sum's x times start_air_speed_mul_x (341: stop -0.588 = 0.5 x -1.176, then -0.586, -0.583 ..; gravity 0.857, 0.777 .. down to -1.24)
        gravity_setup(w, e, GRAV_GRAVITY, c[1]);
        stop_setup(w, e, STOP_AIR, c[0]);
        x->en[ULT_KE_STOP].brake[0] = ult_vl(w, e, "param_special_s", "start_air_accel_x");
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        ult_energy_enable(e, ULT_KE_STOP, true);
        return true;
    case 0x65:   // SPECIAL_AIR_LW (Oil Panic in the air): the rise is cut, the fall starts from rest at air_accel_y (0.04) a tick to air_limit_speed_y (1.2); the stop energy with the carried x
                 // braking by air_accel_x (341 .. 359: gravity 0, -0.04 .. -0.72; the next statuses' UNIQ type keeps it)
        // (the stance's first status, WAIT_START 0x1E3, cuts the speed; the later ones' calls on a situation change keep it: unrecorded. The x is scaled by the WAIT status' init.)
        gravity_setup(w, e, GRAV_GRAVITY, x->status == 0x1E3 && x->status_frame == 0 ? 0.0F : c[1]);
        x->en[ULT_KE_GRAVITY].accel[1] = -ult_vl(w, e, "param_special_lw", "air_accel_y");
        x->en[ULT_KE_GRAVITY].stable[1] = ult_vl(w, e, "param_special_lw", "air_limit_speed_y");
        stop_setup(w, e, STOP_AIR, c[0]);
        x->en[ULT_KE_STOP].brake[0] = ult_vl(w, e, "param_special_lw", "air_accel_x");
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        ult_energy_enable(e, ULT_KE_STOP, true);
        return true;
    }
    return false;
}

static bool own_sheik(World *w, Entity *e, s32 type, const f32 c[2])
{
    UltExt *x = ult_ext(e);
    f32 lr = (f32)e->posture.facing;
    bool air = e->situation != SM_GROUND;
    switch (type) {
    case 0x64:
        stop_setup(w, e, STOP_GROUND, c[0] * ult_vl(w, e, "param_special_s", "ground_speed_mul_x"));   // (the dash's speed carried at a fifth: -1.754 -> -0.3508, sp_sheik_bomb_hit 333)
        x->no_jostle = 1;
        ult_energy_enable(e, ULT_KE_STOP, true);
        return true;
    case 0x65:   // KT_SHEIK_SPECIAL_AIR_S (the Burst Grenade in the air): gravity up at air_speed_y (1.0) falling by air_gravity (0.075) down to air_limit_gravity, the stop energy at air_speed_mul_x (0.5) times the carried x,
        // braking by the air brake; energy_enabled 602 (sp_sheik_air 547 .. 560, claim ult.sheik.grenade-air-kinetic)
        gravity_setup(w, e, GRAV_GRAVITY, ult_vl(w, e, "param_special_s", "air_speed_y"));
        x->en[ULT_KE_GRAVITY].accel[1] = -ult_vl(w, e, "param_special_s", "air_gravity");
        x->en[ULT_KE_GRAVITY].stable[1] = ult_vl(w, e, "param_special_s", "air_limit_gravity");
        stop_setup(w, e, STOP_AIR, c[0] * ult_vl(w, e, "param_special_s", "air_speed_mul_x"));
        x->no_jostle = 1;
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        ult_energy_enable(e, ULT_KE_STOP, true);
        return true;
    case 0x68:   // KT_SHEIK_SPECIAL_AIR_HI (Vanish started in the air): gravity up at speed_y (3.2) falling by accel_y (0.19), the carried x on the stop energy (braking by the air brake); energy_enabled 602 (sp_sheik_vanish_dir 547)
        gravity_setup(w, e, GRAV_GRAVITY, ult_vl(w, e, "param_special_hi", "speed_y"));
        x->en[ULT_KE_GRAVITY].accel[1] = -ult_vl(w, e, "param_special_hi", "accel_y");
        x->en[ULT_KE_GRAVITY].stable[1] = ult_vl(w, e, "param_special_hi", "speed_y_max");   // (the fall stops at -0.25: sp_sheik_vanish_dir 566)
        stop_setup(w, e, STOP_AIR, c[0]);
        x->no_jostle = 1;
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        ult_energy_enable(e, ULT_KE_STOP, true);
        return true;
    case 0x69:   // SPECIAL_HI (Vanish's flight): the stop energy alone, no brake, along the carried direction (the status sets the speed: 2.5 along the stick)
        stop_setup(w, e, STOP_AIR, c[0]);
        x->en[ULT_KE_STOP].speed[1] = c[1];
        x->en[ULT_KE_STOP].brake[0] = x->en[ULT_KE_STOP].brake[1] = 0.0F;
        x->no_jostle = 1;
        ult_energy_enable(e, ULT_KE_STOP, true);
        return true;
    case 0x6A: {
        gravity_setup(w, e, GRAV_GRAVITY, ult_vl(w, e, "param_special_lw", air ? "jump_air_speed_y" : "jump_speed_y"));
        x->en[ULT_KE_GRAVITY].accel[1] *= ult_vl(w, e, "param_special_lw", "jump_accel_y_mul");
        stop_setup(w, e, STOP_AIR, lr * ult_vl(w, e, "param_special_lw", air ? "jump_air_speed_x" : "jump_speed_x"));
        x->en[ULT_KE_STOP].brake[0] = 0.0F;
        x->no_jostle = 1;
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        ult_energy_enable(e, ULT_KE_STOP, true);
        return true;
    }
    case 0x6B:
        gravity_setup(w, e, GRAV_GRAVITY, c[1]);
        stop_setup(w, e, STOP_AIR, c[0]);
        x->en[ULT_KE_STOP].brake[0] = 0.0F;   // (the hook sets the speed itself and the energy takes no step: the air brake never acts)
        x->no_jostle = 1;
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        ult_energy_enable(e, ULT_KE_STOP, true);
        return true;
    case 0x6C: {
        bool wall = ult_sflag(x, 0xF);
        gravity_setup(w, e, GRAV_GRAVITY, ult_vl(w, e, "param_special_lw", wall ? "wall_somersault_speed_y" : "somersault_speed_y"));
        stop_setup(w, e, STOP_AIR, lr * ult_vl(w, e, "param_special_lw", wall ? "wall_somersault_speed_x" : "somersault_speed_x"));
        x->en[ULT_KE_STOP].brake[0] = 0.0F;
        x->no_jostle = 1;
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        ult_energy_enable(e, ULT_KE_STOP, true);
        return true;
    }
    default:
        return false;
    }
}

// The per-frame part of Sheik's types (the hook runs the stop energy's step itself for them: it sets the acceleration from the stick, steps, then clamps the speed's magnitude along the facing)
static void own_sheik_update(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    UltEnergy *st = &x->en[ULT_KE_STOP];
    f32 lr = (f32)e->posture.facing, stick = x->pad.stick[0];
    if (x->kinetic_type == 0x6B) {   // attack: speed = attack_speed_x_mul x speed, at least attack_speed_x_min in magnitude
        f32 m = ult_vl(w, e, "param_special_lw", "attack_speed_x_mul"), mn = ult_vl(w, e, "param_special_lw", "attack_speed_x_min"), v = m * st->speed[0];
        if (v < mn && v > -mn) v = v > 0.0F ? mn : -mn;
        st->speed[0] = v;
        st->accel[0] = 0.0F;
    } else if (x->kinetic_type == 0x6C) {   // somersault: the stick against the facing accelerates by somersault_accel_front (_back); the speed along -facing stays within _min .. _max
        f32 f = ult_vl(w, e, "param_special_lw", "somersault_accel_front"), b = ult_vl(w, e, "param_special_lw", "somersault_accel_back");
        f32 mn = ult_vl(w, e, "param_special_lw", "somersault_speed_min"), mx = ult_vl(w, e, "param_special_lw", "somersault_speed_max");
        f32 sl = stick * -lr, a = sl > 0.5F ? f : sl >= -0.5F ? 0.0F : b, v = st->speed[0] + a * -lr, d = v * -lr;
        if (d < mn) v = mn * -lr; else if (d > mx) v = mx * -lr;
        st->speed[0] = v;
        st->accel[0] = 0.0F;
    } else if (x->kinetic_type == 0x6A && ult_sflag(x, 0xD)) {   // jump with the stick active (flag 0x2100000D): jump_accel_front / _back by the stick along the facing, the speed within jump_speed_min .. _max
        f32 f = ult_vl(w, e, "param_special_lw", "jump_accel_front"), b = ult_vl(w, e, "param_special_lw", "jump_accel_back");
        f32 mn = ult_vl(w, e, "param_special_lw", "jump_speed_min"), mx = ult_vl(w, e, "param_special_lw", "jump_speed_max");
        f32 sl = lr * stick, a = sl > 0.5F ? f : sl >= -0.5F ? 0.0F : b, v = st->speed[0] + a * lr, d = v * lr;
        if (d < mn) v = mn * lr; else if (d > mx) v = mx * lr;
        st->speed[0] = v;
        st->accel[0] = 0.0F;
    }
}

// Mega Man's Rush Coil (SPECIAL_HI; kinetic types 0x64 / 0x65 of the fighter's type table, set-up main+0x1089800, hook main+0x1089B90): 0x65 the squat (the stop energy alone from rest; the coil's article lifts
// him by param_rushcoil.shoot_offset_y in one step on status frame 1, as Sonic's spring), 0x64 the jump (the type-1 energies: control from rest with jump_accel_x_mul / jump_stable_speed_x_mul on it,
// gravity up at jump_speed_y (times jump_air_speed_y_mul from the air) falling by jump_accel_y for jump_accel_recover_frame ticks, then the fighter's own gravity; claim ult.rockman.rush-coil)
static bool own_rockman(World *w, Entity *e, s32 type, const f32 c[2])
{
    UltExt *x = ult_ext(e);
    (void)c;
    if (type == 0x65) {
        ult_iflag_set(x, 255, e->situation != SM_GROUND);   // (STATUS_SPECIAL_HI_FLAG_INVOKE_AIR: the squat began in the air; the jump reads it as its SW_FLAG_RESERVE_TERM)
        stop_setup(w, e, STOP_AIR, 0.0F);
        x->en[ULT_KE_STOP].brake[0] = 0.0F;
        x->en[ULT_KE_STOP].limit[0] = -1.0F;
        ult_energy_enable(e, ULT_KE_STOP, true);
        return true;
    }
    if (type == 0x64) {
        f32 sy = ult_vl(w, e, "param_special_hi", "jump_speed_y");
        if (ult_iflag(x, 255)) sy *= ult_vl(w, e, "param_special_hi", "jump_air_speed_y_mul");
        gravity_setup(w, e, GRAV_GRAVITY, sy);
        x->en[ULT_KE_GRAVITY].accel[1] = ult_vl(w, e, "param_special_hi", "jump_accel_y");
        control_setup(w, e, CTRL_FALL_ADJUST_NO_CAP, 0.0F, 0.0F);
        f32 mx = ult_vl(w, e, "param_special_hi", "jump_accel_x_mul");
        x->en[ULT_KE_CONTROL].mul_x *= mx;
        x->en[ULT_KE_CONTROL].add_x *= mx;
        x->en[ULT_KE_CONTROL].stable[0] *= ult_vl(w, e, "param_special_hi", "jump_stable_speed_x_mul");
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        ult_energy_enable(e, ULT_KE_CONTROL, true);
        return true;
    }
    return false;
}

static bool own_metaknight(World *w, Entity *e, s32 type, const f32 c[2])
{
    UltExt *x = ult_ext(e);
    switch (type) {
    case 0x64:   // SPECIAL_N (the Mach Tornado on the ground, also where it lands): the control energy alone, stick x ground_accel_x_stick_max to ground_stable_speed_x
        control_setup(w, e, CTRL_FALL_ADJUST_NO_CAP, c[0], 0.0F);
        x->en[ULT_KE_CONTROL].mul_x = ult_vl(w, e, "param_special_n", "ground_accel_x_stick_max");
        x->en[ULT_KE_CONTROL].add_x = 0.0F;
        x->en[ULT_KE_CONTROL].stable[0] = ult_vl(w, e, "param_special_n", "ground_stable_speed_x");
        x->en[ULT_KE_CONTROL].brake[0] = ult_vl(w, e, "param_special_n", "brake_x");
        ult_energy_enable(e, ULT_KE_CONTROL, true);
        return true;
    case 0x66:   // SPECIAL_S (the Drill Rush's start): the motion's energy and the stop energy, the start's Trans step times start_speed_x_mul
        // (from a run the stop energy carries the speed times start_speed_x_mul, the motion's starts from rest: sp_metaknight_tornado_hit 377, -1.663 -> -0.783 with the brake's step in; claim ult.metaknight.rush-carry)
        motion_setup(w, e, e->situation == SM_GROUND ? MOT_GROUND_TRANS : MOT_AIR_TRANS, 0.0F, c[1]);
        x->en[ULT_KE_MOTION].abs_first = 1;
        stop_setup(w, e, e->situation == SM_GROUND ? STOP_GROUND : STOP_AIR, c[0] * ult_vl(w, e, "param_special_s", "start_speed_x_mul"));
        x->en[ULT_KE_STOP].brake[0] = 0.0F;   // (-0.783 held through the start, sp_metaknight_tornado_hit 377 .. 380)
        ult_energy_enable(e, ULT_KE_MOTION, true);
        ult_energy_enable(e, ULT_KE_STOP, true);
        return true;
    case 0x67:   // SPECIAL_AIR_S (the Drill Rush's start in the air): gravity up at start_air_speed_y falling by start_accel_y, the stop energy at the carried x times start_speed_x_mul, no motion
                 // energy (energy_enabled 762, sp_metaknight_air 547; claim ult.metaknight.rush-air-start)
        gravity_setup(w, e, GRAV_GRAVITY, ult_vl(w, e, "param_special_s", "start_air_speed_y"));
        x->en[ULT_KE_GRAVITY].accel[1] = ult_vl(w, e, "param_special_s", "start_accel_y");
        stop_setup(w, e, STOP_AIR, c[0] * ult_vl(w, e, "param_special_s", "start_speed_x_mul"));
        x->en[ULT_KE_STOP].brake[0] = 0.0F;
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        ult_energy_enable(e, ULT_KE_STOP, true);
        return true;
    case 0x68:   // SPECIAL_S_RUSH (the Drill Rush): the motion's energy alone, the Trans step times rush_speed_mul (from the air's start it begins at rest: sp_metaknight_air 572)
        motion_setup(w, e, e->situation == SM_GROUND ? MOT_GROUND_TRANS : MOT_AIR_TRANS, e->situation == SM_GROUND ? c[0] : 0.0F, e->situation == SM_GROUND ? c[1] : 0.0F);
        x->en[ULT_KE_MOTION].abs_first = 1;
        ult_energy_enable(e, ULT_KE_MOTION, true);
        return true;
    case 0x69:   // SPECIAL_LW (the Dimensional Cape's start): the stop energy alone, holding the carried x times start_speed_x_mul (the run's step in, no brake: sp_metaknight_cape_hit 381, -1.5256 -> -0.7143);
                 // in the air its y is start_speed_y_mul of the stable fall speed (sp_metaknight_air 787: -0.664 = 0.4 x -1.66; claim ult.metaknight.cape-start)
        stop_setup(w, e, e->situation == SM_GROUND ? STOP_GROUND : STOP_AIR, c[0] * ult_vl(w, e, "param_special_lw", "start_speed_x_mul"));
        x->en[ULT_KE_STOP].brake[0] = 0.0F;
        if (e->situation != SM_GROUND) x->en[ULT_KE_STOP].speed[1] = -ult_fp(w, e, "air_speed_y_stable") * ult_vl(w, e, "param_special_lw", "start_speed_y_mul");
        ult_energy_enable(e, ULT_KE_STOP, true);
        return true;
    case 0x6A:   // SPECIAL_LW (the cape's air part): the control energy alone with the carried speed (x within the stick's start_accel_x_stick_max), the fall braking up by deccel_x_on_air a tick
        control_setup(w, e, CTRL_FALL_ADJUST_NO_CAP, c[0], 0.0F);
        x->en[ULT_KE_CONTROL].speed[1] = c[1];
        x->en[ULT_KE_CONTROL].mul_x = ult_vl(w, e, "param_special_lw", "start_accel_x_stick_max");
        x->en[ULT_KE_CONTROL].add_x = 0.0F;
        x->en[ULT_KE_CONTROL].brake[1] = 0.012F;
        // (the stick's x speed goes up to start_stable_speed_x, 3.0, not the air's 1.04: sp_metaknight_pt_cape_fwd 344 .. 349, 0.5 a tick from 0 to 3.0 with the stick forward; PT1219,
        // claim ult.metaknight.cape-travel)
        x->en[ULT_KE_CONTROL].stable[0] = x->en[ULT_KE_CONTROL].limit[0] = ult_vl(w, e, "param_special_lw", "start_stable_speed_x");   // (the air's limit, 2.5, would hold it under)
        ult_energy_enable(e, ULT_KE_CONTROL, true);
        return true;
    case 0x6C: {   // SPECIAL_LW_END (the cape's end): the stop energy with the carried speed, braking by deccel_x_on_ground (deccel_x_on_air in the air) a tick (sp_metaknight_cape_hit 409: -0.5223, +0.13 a tick)
        bool gr = e->situation == SM_GROUND;
        // he comes out of a moved cape facing back the way he came: sp_metaknight_pt_cape_fwd 359, facing 1 -> -1 with the stick forward and 3.0 carried (the turn is not in the
        // status's lua nor its scripts: the C++ side's; Tier 3, one witness, claim ult.metaknight.cape-turn)
        if (x->prev_status == 479 && sm_absf(c[0]) > 0.5F) e->posture.facing = c[0] > 0.0F ? -1 : 1;
        if (!gr) gravity_setup(w, e, GRAV_GRAVITY, c[1]);
        stop_setup(w, e, gr ? STOP_GROUND : STOP_AIR, c[0]);
        x->en[ULT_KE_STOP].brake[0] = ult_vl(w, e, "param_special_lw", gr ? "deccel_x_on_ground" : "deccel_x_on_air");
        x->en[ULT_KE_STOP].limit[0] = -1.0F;
        if (!gr) ult_energy_enable(e, ULT_KE_GRAVITY, true);
        ult_energy_enable(e, ULT_KE_STOP, true);
        return true;
    }
    case 0x65: {   // SPECIAL_AIR_N (the Mach Tornado): gravity alone, up at start_speed_y_add on top of the carried speed when it starts, falling by accel_y (the second change in the next status keeps the speed)
        bool first = x->prev_kinetic != 0x65;   // (the next status's pre asks for the type again: the speed goes on, the energies of the type come back)
        gravity_setup(w, e, GRAV_GRAVITY, c[1] + (first ? ult_vl(w, e, "param_special_n", "start_speed_y_add") : 0.0F));
        x->en[ULT_KE_GRAVITY].accel[1] = ult_vl(w, e, "param_special_n", "accel_y");
        x->en[ULT_KE_GRAVITY].stable[1] = ult_vl(w, e, "param_special_n", "stable_speed_y");
        // (the air control energy, which the first status turns off again: stick x air_accel_x_stick_max, to air_stable_speed_x, braking by brake_x)
        control_setup(w, e, CTRL_FALL_ADJUST_NO_CAP, c[0], 0.0F);
        x->en[ULT_KE_CONTROL].mul_x = ult_vl(w, e, "param_special_n", "air_accel_x_stick_max");
        x->en[ULT_KE_CONTROL].add_x = 0.0F;
        x->en[ULT_KE_CONTROL].stable[0] = ult_vl(w, e, "param_special_n", "air_stable_speed_x");
        x->en[ULT_KE_CONTROL].brake[0] = ult_vl(w, e, "param_special_n", "brake_x");
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        ult_energy_enable(e, ULT_KE_CONTROL, true);
        return true;
    }
    default:
        return false;
    }
}

// Sonic (FIGHTER_KINETIC_TYPE_SONIC_*, 0x64 .. 0x74). ref: lua2cpp_sonic status 0x1DC (SPECIAL_N, the Homing Attack's start) .. 0x1F1; the energies are the fighter module's (C++), read off sp_sonic_ground
static bool own_sonic(World *w, Entity *e, s32 type, const f32 c[2])
{
    UltExt *x = ult_ext(e);
    f32 lr = (f32)e->posture.facing;
    switch (type) {
    case 0x64:   // SPECIAL_N (the Homing Attack's rise): the stop energy alone, up at special_n_start_speed_y (_air_ when it starts in the air), no brake (claim ult.kinetic.sonic-homing)
        stop_setup(w, e, STOP_AIR, 0.0F);
        x->en[ULT_KE_STOP].speed[1] = ult_vl(w, e, "param_special_n", e->situation == SM_GROUND ? "special_n_start_speed_y" : "special_n_start_air_speed_y");
        x->en[ULT_KE_STOP].brake[0] = 0.0F;
        x->en[ULT_KE_STOP].limit[0] = -1.0F;
        x->en[ULT_KE_STOP].speed[0] = c[0];   // (a run into the Homing Attack: the carried speed -- the run's, less one ground brake -- shows on the first tick, then it shrinks by the unnamed 0x233339e16c (0.78) a tick:
        // the hook in ult_kinetics_update; claim ult.sonic.homing-carried-speed)
        ult_energy_enable(e, ULT_KE_STOP, true);
        return true;
    case 0x65: {   // SPECIAL_N_HOMING (the dash; no target here, so the "fail" aim): special_n_fail_speed at special_n_fail_rot degrees from the facing (-50: down), braking by special_n_fail_x_brake / _y_brake from frame special_n_fail_brake_start_frame (own_update)
        f32 rot = ult_vl(w, e, "param_special_n", "special_n_fail_rot") * 0.017453292F, sn, cs;
        ult_sincos(rot, &sn, &cs);
        f32 sp = ult_vl(w, e, "param_special_n", "special_n_fail_speed");
        stop_setup(w, e, STOP_AIR, lr * sp * cs);
        x->en[ULT_KE_STOP].speed[1] = sp * sn;
        x->en[ULT_KE_STOP].brake[0] = 0.0F;
        x->en[ULT_KE_STOP].limit[0] = -1.0F;
        ult_energy_enable(e, ULT_KE_STOP, true);
        return true;
    }
    case 0x68: {   // SPECIAL_N_HOMING with a target (the aimed dash): speed special_n_homing_speed_max along a heading that turns toward the target each tick (ult_ft_sonic.c; claim ult.sonic.homing-aim)
        f32 v[2];
        ult_sonic_homing_setup(w, e, v);
        stop_setup(w, e, STOP_AIR, v[0]);
        x->en[ULT_KE_STOP].speed[1] = v[1];
        x->en[ULT_KE_STOP].brake[0] = 0.0F;
        x->en[ULT_KE_STOP].limit[0] = -1.0F;
        ult_energy_enable(e, ULT_KE_STOP, true);
        return true;
    }
    case 0x67: {   // SPECIAL_N_HIT (off the target after the Homing Attack's hit): gravity up at special_n_hit_speed_y (3.5) with special_n_hit_accel_y_mul x the air gravity for special_n_hit_accel_y_mul_frame
        // (7) ticks, then the fighter's own; the control energy starts from rest (its first step is the trace's 0.7) and wears off by the air brake (claim ult.sonic.homing-hit-kinetic)
        gravity_setup(w, e, GRAV_GRAVITY, ult_vl(w, e, "param_special_n", "special_n_hit_speed_y"));
        x->en[ULT_KE_GRAVITY].accel[1] *= ult_vl(w, e, "param_special_n", "special_n_hit_accel_y_mul");
        control_setup(w, e, CTRL_FALL_ADJUST_NO_CAP, 0.0F, 0.0F);   // (the control energy's own first step gives the trace's 0.7)
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        ult_energy_enable(e, ULT_KE_CONTROL, true);
        return true;
    }
    case 0x76:   // DASH (Sonic's own type for the common Dash status, lua2cpp_sonic): the dash's control energy, as type 29 (claim ult.sonic.dash-kinetic-type)
        control_setup(w, e, CTRL_DASH, c[0], 0.0F);
        ult_energy_enable(e, ULT_KE_CONTROL, true);
        return true;
    case 0x74:   // SPECIAL_HI_START (the Spring Jump's squat): the stop energy alone from rest, no brake (the status sets its speed on frame 1; claim ult.kinetic.sonic-spring)
        stop_setup(w, e, STOP_AIR, 0.0F);
        x->en[ULT_KE_STOP].brake[0] = 0.0F;
        x->en[ULT_KE_STOP].limit[0] = -1.0F;
        ult_energy_enable(e, ULT_KE_STOP, true);
        return true;
    case 0x73: {   // SPECIAL_HI_JUMP (the spring's flight): gravity up at special_hi_jump_speed_y (times special_hi_jump_air_speed_y_mul from the air), special_hi_jump_accel_y for special_hi_jump_accel_recover_frame ticks, then the fighter's own gravity (own_update)
        f32 sy = ult_vl(w, e, "param_special_hi", "special_hi_jump_speed_y");
        if (ult_sonic_spring_air(w, e)) sy *= ult_vl(w, e, "param_special_hi", "special_hi_jump_air_speed_y_mul");   // (off a spring made in the air: 7.79, sp_sonic_w53d_spring_air 332)
        gravity_setup(w, e, GRAV_GRAVITY, sy);
        x->en[ULT_KE_GRAVITY].accel[1] = ult_vl(w, e, "param_special_hi", "special_hi_jump_accel_y");
        // (the air control energy from the carried x: special_hi_jump_accel_x_mul times the air's acceleration, up to special_hi_jump_stable_speed_x_mul times air_speed_x_stable)
        control_setup(w, e, CTRL_FALL_ADJUST_NO_CAP, c[0], 0.0F);
        f32 mx = ult_vl(w, e, "param_special_hi", "special_hi_jump_accel_x_mul");
        x->en[ULT_KE_CONTROL].mul_x *= mx;
        x->en[ULT_KE_CONTROL].add_x *= mx;
        x->en[ULT_KE_CONTROL].stable[0] *= ult_vl(w, e, "param_special_hi", "special_hi_jump_stable_speed_x_mul");
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        ult_energy_enable(e, ULT_KE_CONTROL, true);
        return true;
    }
    // The Spin Dash (SPECIAL_S 477 .. 491; claims ult.sonic.spindash-types, ult.sonic.spindash-speed). 0x69 HOLD (the ground charge): the stop energy backs away at special_s_hold_speed_x, no brake
    // (Kinetic.unable_energy(STOP) past special_s_hold_frame_max is the lua's); 0x6B AIR_HOLD: the same with the fall carried; 0x6D AIR_DASH (the hop from the floor, also the dash in the air): up at
    // special_s_dash_speed_y falling by special_s_dash_hop_accel_y to special_s_dash_hop_max_y, and the control energy at the air speed (work float 0x1000009) braking by special_s_dash_air_brake,
    // the stick adding special_s_dash_air_stick_accel_x; 0x6C DASH (on the floor): the stop energy at the ground speed (work float 0x1000008) braking by special_s_dash_brake, special_s_dash_clear_attack_brake
    // once the dash's count (work int 0x11000007) has run out (own_update); 0x6F / 0x70 END: the stop energy braking by special_s_end_brake / special_s_end_air_brake (the air one with the fall)
    case 0x69:
        stop_setup(w, e, STOP_GROUND, lr * ult_vl(w, e, "param_special_s", "special_s_hold_speed_x"));
        x->en[ULT_KE_STOP].brake[0] = 0.0F;
        x->en[ULT_KE_STOP].limit[0] = -1.0F;
        ult_energy_enable(e, ULT_KE_STOP, true);
        return true;
    case 0x6B:
        gravity_setup(w, e, GRAV_GRAVITY, c[1]);
        stop_setup(w, e, STOP_AIR, lr * ult_vl(w, e, "param_special_s", "special_s_hold_speed_x"));
        x->en[ULT_KE_STOP].brake[0] = 0.0F;
        x->en[ULT_KE_STOP].limit[0] = -1.0F;
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        ult_energy_enable(e, ULT_KE_STOP, true);
        return true;
    case 0x6D: {
        f32 as = 0.0F;
        (void)ult_wk_get_float(x, 0x1000009u, &as);
        gravity_setup(w, e, GRAV_GRAVITY, ult_vl(w, e, "param_special_s", "special_s_dash_speed_y"));
        x->en[ULT_KE_GRAVITY].accel[1] = -ult_vl(w, e, "param_special_s", "special_s_dash_hop_accel_y");
        x->en[ULT_KE_GRAVITY].stable[1] = ult_vl(w, e, "param_special_s", "special_s_dash_hop_max_y");
        control_setup(w, e, CTRL_FALL_ADJUST_NO_CAP, lr * as, 0.0F);
        UltEnergy *ce = &x->en[ULT_KE_CONTROL];
        ce->speed[0] = lr * as;
        ce->mul_x = ult_vl(w, e, "param_special_s", "special_s_dash_air_stick_accel_x");
        ce->add_x = 0.0F;
        ce->brake[0] = ult_vl(w, e, "param_special_s", "special_s_dash_air_brake");
        ce->stable[0] = ult_vl(w, e, "param_special_s", "special_s_dash_air_limit_speed");
        ce->limit[0] = -1.0F;
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        ult_energy_enable(e, ULT_KE_CONTROL, true);
        ult_energy_enable(e, ULT_KE_DAMAGE, false);   // (energy_enabled 166: no damage, ground movement or damage_no_stop energies in the hop, sp_sonic_spindash_tap 337)
        ult_energy_enable(e, ULT_KE_GROUND_MOVEMENT, false);
        ult_energy_enable(e, ULT_KE_DAMAGE_NO_STOP, false);
        return true;
    }
    case 0x6C: {
        f32 gs = 0.0F;
        (void)ult_wk_get_float(x, 0x1000008u, &gs);
        stop_setup(w, e, STOP_GROUND, lr * gs);
        x->en[ULT_KE_STOP].brake[0] = ult_vl(w, e, "param_special_s", "special_s_dash_brake");
        x->en[ULT_KE_STOP].limit[0] = ult_vl(w, e, "param_special_s", "special_s_dash_limit_speed");
        ult_energy_enable(e, ULT_KE_STOP, true);
        return true;
    }
    case 0x6F:
    case 0x70:
        if (type == 0x70) gravity_setup(w, e, GRAV_GRAVITY, c[1]);
        stop_setup(w, e, type == 0x6F ? STOP_GROUND : STOP_AIR, c[0]);
        x->en[ULT_KE_STOP].brake[0] = ult_vl(w, e, "param_special_s", type == 0x6F ? "special_s_end_brake" : "special_s_end_air_brake");
        x->en[ULT_KE_STOP].limit[0] = -1.0F;
        if (type == 0x70) ult_energy_enable(e, ULT_KE_GRAVITY, true);
        ult_energy_enable(e, ULT_KE_STOP, true);
        return true;
    case 0x72:   // SPIN_JUMP (494, the jump out of the Spin Dash's / Spin Charge's roll): gravity up at spin_jump_speed_y_mul x the full hop's launch speed (KineticUtility::get_jump_speed_y(jump_y,
        // air_accel_y): 2.5545 x 1.1 = 2.81), falling by the fighter's air_accel_y to air_speed_y_stable; the control energy from the roll's carried x, capped at spin_jump_limit_speed_x from the
        // next tick and braking by spin_jump_brake_x down to spin_jump_stable_speed_x (sp_sonic_spinjump_lw 317: -2.947, -2.5, -2.48 ...; claim ult.sonic.spin-jump). It ran the motion
        // energy's fallback before, flat at the roll's speed with no rise (PB-U-BUG-MOVE)
        gravity_setup(w, e, GRAV_GRAVITY, jump_speed_y(ult_fp(w, e, "jump_y"), ult_fp(w, e, "air_accel_y")) * ult_vl(w, e, "param_special_s", "spin_jump_speed_y_mul"));
        control_setup(w, e, CTRL_FALL_ADJUST_NO_CAP, c[0], 0.0F);
        x->en[ULT_KE_CONTROL].stable[0] = ult_vl(w, e, "param_special_s", "spin_jump_stable_speed_x");
        x->en[ULT_KE_CONTROL].brake[0] = ult_vl(w, e, "param_special_s", "spin_jump_brake_x");
        x->en[ULT_KE_CONTROL].limit[0] = ult_vl(w, e, "param_special_s", "spin_jump_limit_speed_x");
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        ult_energy_enable(e, ULT_KE_CONTROL, true);
        return true;
    case 0x71:   // SPECIAL_S_JUMP_AERIAL (Sonic's JUMP_AERIAL out of the Spin Dash in the air): the air jump's gravity (jump_aerial_y's launch, 2.555), the control energy from the dash's carried x
        // times special_s_jump_aerial_speed_x_mul with the plain air brake (sp_sonic_spinjump_air 326: -1.828 x 0.5 = -0.914, then -0.01 a tick; claim ult.sonic.spin-jump). It ran the motion
        // energy's fallback before: a rise of 0.75 a tick for the whole status (PB-U-BUG-MOVE)
        gravity_setup(w, e, GRAV_GRAVITY, jump_speed_y(ult_fp(w, e, "jump_aerial_y"), ult_fp(w, e, "air_accel_y")));
        control_setup(w, e, CTRL_FALL_ADJUST_NO_CAP, c[0] * ult_vl(w, e, "param_special_s", "special_s_jump_aerial_speed_x_mul"), 0.0F);
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        ult_energy_enable(e, ULT_KE_CONTROL, true);
        return true;
    case 0x66: {   // SPECIAL_N_REBOUND (off the floor after the dash): up at |carried y| + special_n_rebound_speed_y_add within special_n_rebound_speed_y_limit, falling by special_n_rebound_accel_y; the stop energy keeps the carried x within special_n_rebound_speed_x_limit, braking by air_brake_x (sp_sonic_ground 433: 1.7 / -0.7)
        f32 lx = ult_vl(w, e, "param_special_n", "special_n_rebound_speed_x_limit"), ly = ult_vl(w, e, "param_special_n", "special_n_rebound_speed_y_limit");
        f32 sx = c[0] > lx ? lx : c[0] < -lx ? -lx : c[0];
        f32 sy = sm_absf(c[1]) + ult_vl(w, e, "param_special_n", "special_n_rebound_speed_y_add");
        if (sy > ly) sy = ly;
        gravity_setup(w, e, GRAV_GRAVITY, sy);
        x->en[ULT_KE_GRAVITY].accel[1] = -ult_vl(w, e, "param_special_n", "special_n_rebound_accel_y");
        stop_setup(w, e, STOP_AIR, sx);
        x->en[ULT_KE_STOP].limit[0] = -1.0F;
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        ult_energy_enable(e, ULT_KE_STOP, true);
        return true;
    }
    default:
        return false;
    }
}

// Captain Falcon's Falcon Kick and Ganondorf's Wizard's Foot (SPECIAL_LW, 0x1DF): each of the first hit_reduct_count hits multiplies the motion energy's speed by hit_reduct_coef (Captain: the status's
// float 0x1000007 starts at 1, its int 0x11000006 is the count left, param_special_lw hit_reduct_*; sp_captain_ground 633: -2.9664 -> -2.3731 on the hit's tick; claim ult.captain.kick-reduct. Ganondorf: the
// same with the int 0x11000007 and param_special_lw ganon_kick_hit_reduct_*, the count set by the status's main; sp_ganon_ground 637: -2.4132 -> -1.8099 at the first hit; claim ult.ganon.kick-reduct)
static bool kick_reduct_fighter(World *w, Entity *e, u32 *left_id, const char **coef)
{
    if (fighter_is(w, e, "captain", NULL)) { *left_id = 0x11000006u; *coef = "hit_reduct_coef"; return true; }
    if (fighter_is(w, e, "ganon", NULL)) { *left_id = 0x11000007u; *coef = "ganon_kick_hit_reduct_coef"; return true; }
    return false;
}

void ult_hit_reduct(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    u32 id;
    const char *coef;
    if (x->status == 0x1E3 && fighter_is(w, e, "yoshi", NULL)) {   // (a hit takes hit_life off the roll's life: STATUS_SPECIAL_S_WORK_FLOAT_LIFE; sp_yoshi_roll_turn 481, claim ult.yoshi.roll-hit-life)
        f32 life;
        if (ult_wk_get_float(x, 0x100000Cu, &life)) ult_wk_set_float(x, 0x100000Cu, life - ult_vl(w, e, "param_special_s", "hit_life") - 1.0F);   // (hit_life and one more: the hit's own tick counts the life down once in the game before the main reads it)
    }
    if (x->status == 0x1EA && fighter_is(w, e, "sonic", NULL)) {   // the Spin Dash's hit (claim ult.sonic.spindash-hit): special_s_inflict_dec_speed off the speed in the hit's own tick, special_s_inflict_dec_frame off the dash's count
        s32 left;
        if (ult_wk_get_int(x, 0x11000007u, &left)) ult_wk_set_int(x, 0x11000007u, left - (s32)ult_vl(w, e, "param_special_s", "special_s_inflict_dec_frame"));
        f32 d = ult_vl(w, e, "param_special_s", "special_s_inflict_dec_speed");
        UltEnergy *st = &x->en[x->kinetic_type == 0x6C ? ULT_KE_STOP : ULT_KE_CONTROL];
        if (x->kinetic_type == 0x6C || x->kinetic_type == 0x6D) {
            f32 v = st->speed[0];
            st->speed[0] = v > d ? v - d : v < -d ? v + d : 0.0F;
            e->kin.ch[kChannel[x->kinetic_type == 0x6C ? ULT_KE_STOP : ULT_KE_CONTROL]] = v3(st->speed[0], st->speed[1], 0.0F);
            if (x->kinetic_type == 0x6C) x->own_f0 = 1;
        }
    }
    if (x->status == 0x1E3 && x->kinetic_type == 0x64 && fighter_is(w, e, "yoshi", NULL)) {
        // The Egg Roll's hit on the ground: the stop energy's speed loses hit_x_brake (not past zero) in the hit's own tick (the record shows it at once), and the hit stop that follows is
        // one the energy keeps creeping through, as Squirtle's bounce (ult_kinetics_no_stop; sp_yoshi_ground 550: -2.3118 -> -1.3118; claim ult.yoshi.roll-hit)
        UltEnergy *st = &x->en[ULT_KE_STOP];
        f32 b = ult_vl(w, e, "param_special_s", "hit_x_brake"), v = st->speed[0];
        st->speed[0] = v > b ? v - b : v < -b ? v + b : 0.0F;
        e->kin.ch[kChannel[ULT_KE_STOP]] = v3(st->speed[0], st->speed[1], 0.0F);
        x->own_f0 = 1;
        return;
    }
    if (x->status != 0x1DF || !kick_reduct_fighter(w, e, &id, &coef)) return;
    x->reduct_pending = 1;   // (the game's record of the hit's own tick still shows the full speed; the reduction shows from the next: applied by hit_reduct_apply)
}

static void hit_reduct_apply(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (!x->reduct_pending) return;
    if (x->reduct_pending == 2) {   // (a shield contact: the tick after the stop's last, ult.ganon.kick-shield)
        if (x->stop_hit == 0) x->reduct_pending = 3;
        return;
    }
    x->reduct_pending = 0;
    u32 id;
    const char *coef;
    if (!kick_reduct_fighter(w, e, &id, &coef)) return;
    s32 left = 0;
    if (!ult_wk_get_int(x, id, &left) || left <= 0) return;
    ult_wk_set_int(x, id, left - 1);
    f32 c = ult_vl(w, e, "param_special_lw", coef);
    f32 m = x->mot_mul != 0.0F ? x->mot_mul : 1.0F;
    m *= c;
    x->mot_mul = m;
    x->en[ULT_KE_MOTION].speed[0] *= c;   // (the speed the stop shows is the reduced one at once)
    ult_wk_set_float(x, 0x1000007u, m);
}

// Captain Falcon (0x64: the Falcon Dive, SPECIAL_HI). ref: lua2cpp_captain status 0x1DE; the type turns the motion, control and stop energies on from rest (sp_captain_ground 761: energy_enabled 765, every speed 0)
static bool own_captain(World *w, Entity *e, s32 type, const f32 c[2])
{
    UltExt *x = ult_ext(e);
    (void)c;
    if (type == 0x65) {   // the throw's tail (KT_CAPTAIN_..., claim ult.captain.dive-tail): gravity and control from the speeds the status has set (c = 0.288, -0.0331), no motion energy
        control_setup(w, e, CTRL_FALL_ADJUST_NO_CAP, c[0], 0.0F);
        gravity_setup(w, e, GRAV_GRAVITY, c[1]);
        ult_ext(e)->en[ULT_KE_GRAVITY].accel[1] = -ult_vl(w, e, "param_special_hi", "accel_y");   // (0.103 against the fall's 0.12: sp_captain_dive_hit 389)
        ult_energy_enable(e, ULT_KE_MOTION, false);
        ult_energy_enable(e, ULT_KE_STOP, false);
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        ult_energy_enable(e, ULT_KE_CONTROL, true);
        return true;
    }
    if (type != 0x64) return false;
    bool ground = e->situation == SM_GROUND;
    motion_setup(w, e, ground ? MOT_GROUND_TRANS : MOT_AIR_TRANS, 0.0F, 0.0F);
    control_setup(w, e, CTRL_FALL_ADJUST_NO_CAP, 0.0F, 0.0F);
    stop_setup(w, e, ground ? STOP_GROUND : STOP_AIR, 0.0F);
    ult_energy_enable(e, ULT_KE_MOTION, true);
    ult_energy_enable(e, ULT_KE_CONTROL, true);
    ult_energy_enable(e, ULT_KE_STOP, true);
    (void)x;
    return true;
}

// Falcon Dive from the floor: the status's pre sets up the type on the floor (the ground trans, x along the floor) and its main's change_kinetic(0x64) at frame 12 is the same type
// again, which changes nothing (claim ult.kinetic.own-repeat); its set_situation(AIR) right after lets the motion energy go on with the clip's rise (pt_captain_dive_gr 355 .. 358:
// 5.31, 6.22, 4.76 up, as the air dive). The playtest 2026-12-19's "the ground Falcon Dive gains no height"; claim ult.captain.dive-ground-rise
void ult_kinetic_left_floor(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (x->kinetic_type != 0x64 || !fighter_is(w, e, "captain", NULL)) return;
    if (x->en[ULT_KE_MOTION].reset == MOT_GROUND_TRANS) x->en[ULT_KE_MOTION].reset = MOT_AIR_TRANS;
}

// Lucas (0x64: KT_LUCAS_AIR_STOP_SPECIAL_N, PK Freeze in the air and its hold / end). ref: lua2cpp_lucas SPECIAL_N main +0x9dd0 (clear_speed_ex gravity and motion; STOP_Y_TIME = param_special_n stop_y_time);
// the type is the gravity and stop energies (energy_enabled 762 = 0x2FA on the status's first record), the gravity energy falling by param_special_n accel_y (0.019) a tick once the first stop_y_time
// - 1 frames of SPECIAL_N are over (own_update); the speed it has gathered goes on through the hold and the end (sp_lucas_air 327 .. 345; claim ult.lucas.pkfreeze-air-gravity)
static bool own_lucas(World *w, Entity *e, s32 type, const f32 c[2])
{
    UltExt *x = ult_ext(e);
    if (type == 0x67 || type == 0x68) {   // PK Thunder 2 (SPECIAL_HI_ATTACK): KT_LUCAS_SPECIAL_HI_ATTACK / _AIR_HI_ATTACK
        // The status's init has put the launch (param_special_hi attack_speed along the head's direction) in the stop energy and the gravity energy at rest before the change; the type keeps that
        // speed with no brake or limit (the main sets attack_end_brake once the script raises ATTACK_END) and the gravity energy falls by param_special_hi accel_y once ATTACK_FALL_START lets
        // it on (fn_16280 holds it off before): energy_enabled 762 / 760, sp_lucas_thunder2_ground 405 .. 485, _air 431 ..; claim ult.lucas.thunder2-kinetic
        f32 sx = x->en[ULT_KE_STOP].speed[0], sy = x->en[ULT_KE_STOP].speed[1];
        gravity_setup(w, e, GRAV_GRAVITY, 0.0F);
        x->en[ULT_KE_GRAVITY].accel[1] = -ult_vl(w, e, "param_special_hi", "accel_y");
        setup(e, ULT_KE_STOP, STOP_AIR, sx, sy);
        x->en[ULT_KE_STOP].brake[0] = x->en[ULT_KE_STOP].brake[1] = ult_vl(w, e, "param_special_hi", "attack_brake");
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        ult_energy_enable(e, ULT_KE_STOP, true);
        return true;
    }
    if (type != 0x64 && type != 0x65 && type != 0x66 && type != 0x69) return false;
    UltEnergy keep = x->en[ULT_KE_GRAVITY];
    // the gravity energy falls by the special's accel_y once the status lets it (own_update, the natives); its first speed: 0 (PK Freeze), the carried one (PK Thunder, 0x65 / 0x66:
    // KT_LUCAS_SPECIAL_AIR_HI_START / _ATTACK, sp_lucas_air 987), the fall's stable speed (PSI Magnet, 0x69: KT_LUCAS_AIR_STOP_X_NORMAL_MAX_SPECIAL_LW, which the status main then halves with
    // mul_speed start_ymul: the 0.685 of sp_lucas_air 767); claim ult.lucas.air-special-gravity
    const char *prm = type == 0x64 ? "param_special_n" : type == 0x69 ? "param_special_lw" : "param_special_hi";
    f32 acc = -ult_vl(w, e, prm, "accel_y");
    gravity_setup(w, e, GRAV_GRAVITY, type == 0x69 ? -ult_fp(w, e, "air_speed_y_stable") : type == 0x64 || type == 0x66 ? 0.0F : c[1]);
    x->en[ULT_KE_GRAVITY].accel[1] = acc;
    if (keep.accel[1] == acc && type != 0x66) x->en[ULT_KE_GRAVITY] = keep;
    stop_setup(w, e, STOP_AIR, c[0]);
    ult_energy_enable(e, ULT_KE_GRAVITY, true);
    ult_energy_enable(e, ULT_KE_STOP, true);
    return true;
}

// Zelda (0x64: KT_ZELDA_SPECIAL_N_AIR, Nayru's Love in the air). ref: lua2cpp_zelda SPECIAL_N main (+0x4820: fn_13a90 each frame holds the gravity energy off, Kinetic.unable_energy, once it has
// fallen, for the first param_special_n stop_y frames, then lets it fall by accel_y again; the stick adds stick_speed_mul_x to the stop energy); the type is the gravity (speed 0, accel_y 0.048) and
// stop energies (energy_enabled 602 on the first record; sp_zelda_air 327 .. 345; claim ult.zelda.nayru-air-kinetic)
static bool own_zelda(World *w, Entity *e, s32 type, const f32 c[2])
{
    UltExt *x = ult_ext(e);
    if (type == 0x66 && e->situation != SM_GROUND) {   // KT_ZELDA_SPECIAL_HI_AIR (Farore's Wind's start in the air): the carried fall goes on, deepening by param_special_hi accel_y (0.03) a tick down to max_y (0.75); the stop energy carries x;
        // energy_enabled 602 (sp_zelda_air 987 .. 1000: -0.0987, -0.1287 ...; claim ult.zelda.farore-air-kinetic)
        gravity_setup(w, e, GRAV_GRAVITY, c[1] / ult_vl(w, e, "param_special_hi", "speed_div_y"));   // (the carried speeds over speed_div_y / _x: -0.19742 / 2)
        x->en[ULT_KE_GRAVITY].accel[1] = -ult_vl(w, e, "param_special_hi", "accel_y");
        x->en[ULT_KE_GRAVITY].stable[1] = ult_vl(w, e, "param_special_hi", "max_y");
        stop_setup(w, e, STOP_AIR, c[0] / ult_vl(w, e, "param_special_hi", "speed_div_x"));
        x->no_jostle = 1;
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        ult_energy_enable(e, ULT_KE_STOP, true);
        return true;
    }
    if (type == 0x67 && e->situation != SM_GROUND) {   // KT_ZELDA_SPECIAL_LW_AIR (Phantom Slash's start in the air): the fall starts at -air_speed_y_stable x air_speed_mul_y (-1.35 x 0.6 = -0.81) and goes on by the fighter's gravity, the carried x times
        // air_speed_mul_x (0.8) on the stop energy; energy_enabled 602 (sp_zelda_air 767 .. 777; claim ult.zelda.phantom-air-kinetic)
        gravity_setup(w, e, GRAV_GRAVITY, -ult_fp(w, e, "air_speed_y_stable") * ult_vl(w, e, "param_special_lw", "air_speed_mul_y"));
        stop_setup(w, e, STOP_AIR, c[0] * ult_vl(w, e, "param_special_lw", "air_speed_mul_x"));
        x->no_jostle = 1;
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        ult_energy_enable(e, ULT_KE_STOP, true);
        return true;
    }
    if (type == 0x65 && e->situation != SM_GROUND) {   // KT_ZELDA_SPECIAL_S_AIR (Din's Fire in the air): the stop energy alone (the status turns the gravity energy off, its accel_y 0.012 falls after stop_y frames), braking by brake_x; its first speed is the
        // start motion's x step times speed_mul_x (own_update; sp_zelda_air 547: -0.052 = 0.8 x 0.065, then 0.01 less a tick); claim ult.zelda.dein-air-kinetic
        bool start = x->status == 477;   // (the start: gravity off, then falling by accel_y; the loop and the end (481, 482) re-make the type with the fighter's own gravity from the speed the start gathered, sp_zelda_air 571 .. 580)
        f32 keepy = x->en[ULT_KE_GRAVITY].speed[1];
        gravity_setup(w, e, GRAV_GRAVITY, start ? 0.0F : keepy);
        if (start) x->en[ULT_KE_GRAVITY].accel[1] = -ult_vl(w, e, "param_special_s", "accel_y");
        stop_setup(w, e, STOP_AIR, start ? c[0] * ult_vl(w, e, "param_special_s", "speed_mul_x") : x->en[ULT_KE_STOP].speed[0]);   // (c[0] is the start motion's x step, -0.065: the game keeps 0.8 of it, -0.052)
        if (start) x->en[ULT_KE_STOP].brake[0] = ult_vl(w, e, "param_special_s", "brake_x");
        x->no_jostle = 1;
        ult_energy_enable(e, ULT_KE_GRAVITY, !start);   // (the status's SPECIAL_S_FLAG_DISABLE_GRAVITY: energy_enabled 600 from the first record; own_update turns it on after stop_y + 1 frames)
        ult_energy_enable(e, ULT_KE_STOP, true);
        return true;
    }
    if (type != 0x64 || e->situation == SM_GROUND) return false;
    gravity_setup(w, e, GRAV_GRAVITY, 0.0F);
    x->en[ULT_KE_GRAVITY].accel[1] = -ult_vl(w, e, "param_special_n", "accel_y");
    stop_setup(w, e, STOP_AIR, c[0]);
    x->en[ULT_KE_STOP].limit[0] = ult_vl(w, e, "param_special_n", "limit_speed_x");
    x->no_jostle = 1;
    ult_energy_enable(e, ULT_KE_GRAVITY, true);
    ult_energy_enable(e, ULT_KE_STOP, true);
    return true;
}

// Robin (0x65: Nosferatu, SPECIAL_LW). ref: lua2cpp_reflet SPECIAL_LW; the energy mask of the recordings is the stop energy alone on the floor (760, sp_reflet_ground 621) and gravity with it in the
// air (762, sp_reflet_air 767: the gravity energy keeps the fall's speed, -0.45); claim ult.reflet.nosferatu-kinetic
static bool own_reflet(World *w, Entity *e, s32 type, const f32 c[2])
{
    if (type == 0x64) {   // KT_REFLET_SPECIAL_AIR_LW (Nosferatu started in the air): gravity from air_speed_y_stable x start_y_speed_mul (-0.45) falling by air_accel_y x the unnamed 0x2b29cfb1ae of
        // param_special_lw (0.4: 0.0356 a tick, sp_reflet_air 767 .. 770), the stop energy from the carried x times start_x_speed_mul; claim ult.reflet.nosferatu-air-kinetic
        gravity_setup(w, e, GRAV_GRAVITY, (c[1] < 0.0F ? -ult_fp(w, e, "air_speed_y_stable") : c[1]) * ult_vl(w, e, "param_special_lw", "start_y_speed_mul"));   // (the carried y speed times start_y_speed_mul, a fall read as air_speed_y_stable (-0.45 in sp_reflet_air 767, as Duck Hunt's and Mewtwo's air specials), a rise as it is (0.309 gives 0.0927 in sp_reflet_nosf_air 349); claim ult.reflet.nosferatu-air-kinetic)
        ult_ext(e)->en[ULT_KE_GRAVITY].accel[1] = -ult_fp(w, e, "air_accel_y") * (f32)ult_param_hash(w, e, ult_hash40("param_special_lw"), 0x2b29cfb1aeULL);
        stop_setup(w, e, STOP_AIR, c[0] * ult_vl(w, e, "param_special_lw", "start_x_speed_mul"));
        ult_ext(e)->en[ULT_KE_STOP].brake[0] = 0.0F;   // (the carried x speed holds: -0.4795 for 0.5 x -0.959 through sp_reflet_nosf_air 349 .. 362, no air brake)
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        ult_energy_enable(e, ULT_KE_STOP, true);
        return true;
    }
    if (type == 0x66 && e->situation != SM_GROUND) {   // KT_REFLET_SPECIAL_LW_AIR_CAPTURE (the drain in the air): no speed but the one more step the gravity energy takes in the first record (-0.1743), then nothing for
        // ten records and a fall by special_lw_air_catch_fall_accel (own_reflet_update); sp_reflet_nosf_air2 / air3; claim ult.reflet.nosferatu-air-capture
        stop_setup(w, e, STOP_AIR, 0.0F);
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        ult_energy_enable(e, ULT_KE_STOP, true);
        return true;
    }
    if (type != 0x65) return false;
    if (e->situation == SM_GROUND) {
        stop_setup(w, e, STOP_GROUND, c[0] * ult_vl(w, e, "param_special_lw", "start_x_speed_mul"));   // (a Nosferatu out of the dash carries half the speed too and does not brake it: sp_reflet_nosf_hit 343 .. 361, claim ult.reflet.nosferatu-ground-carry)
        ult_ext(e)->en[ULT_KE_STOP].brake[0] = 0.0F;
    } else {
        gravity_setup(w, e, GRAV_GRAVITY, c[1]);
        stop_setup(w, e, STOP_AIR, c[0]);
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
    }
    ult_energy_enable(e, ULT_KE_STOP, true);
    return true;
}

// R.O.B. (FIGHTER_KINETIC_TYPE_ROBOT_*, 0x64 / 0x65: the Arm Rotor's SPECIAL_S_ATTACK, on the ground / in the air). ref: lua2cpp_robot SPECIAL_S_ATTACK main loop (+0x1c9b0: Kinetic.change) and SPECIAL_S
// main: the spin leaves the floor at once (attack_speed_y 0.5 up: the gravity energy, its acceleration the exec's air_accel_y x fall_accel_mul) and carries the fighter forward at
// attack_speed_x (1.2) x attack_air_mul_speed_x (1.0), held to air_speed_x_stable (1.134), braking by air_brake_x with the stick neutral (sp_robot_art 493 .. 517: control -1.134, -1.119 ...,
// gravity 0.5, 0.464 ...); claim ult.robot.armspin-kinetic
static bool own_robot(World *w, Entity *e, s32 type, const f32 c[2])
{
    UltExt *x = ult_ext(e);
    (void)c;
    if (type != 0x64 && type != 0x65) return false;
    bool air = type == 0x65;
    f32 sx = (f32)e->posture.facing * ult_vl(w, e, "param_special_s", "attack_speed_x") * ult_vl(w, e, air ? "param_special_s" : "param_special_s", air ? "attack_air_mul_speed_x" : "attack_ground_mul_speed_x");
    gravity_setup(w, e, GRAV_GRAVITY, ult_vl(w, e, "param_special_s", "attack_speed_y"));
    control_setup(w, e, CTRL_FALL_ADJUST, sx, 0.0F);
    ult_energy_enable(e, ULT_KE_GRAVITY, true);
    ult_energy_enable(e, ULT_KE_CONTROL, true);
    (void)x;
    return true;
}

// Yoshi (FIGHTER_KINETIC_TYPE_YOSHI_*, 0x64 / 0x65: the Egg Roll). ref: lua2cpp_yoshi status 0x1E3 (SPECIAL_S_ROLL) / 0x1E6 (the roll's air part); the status writes the speeds itself (get_energy(1) gravity,
// (2) control, (3) stop `set_speed` every frame), the type only chooses which energies are on
static bool own_yoshi(World *w, Entity *e, s32 type, const f32 c[2])
{
    UltExt *x = ult_ext(e);
    if (type != 0x64 && type != 0x65) return false;
    if (type == 0x64) {   // (0x64, on the ground: the stop energy from the carried x; its accel, stable speed and limit are the roll's params scaled each tick by the egg's angle, own_update; claim ult.yoshi.roll-energy)
        stop_setup(w, e, STOP_GROUND, c[0]);
        UltEnergy *se = &x->en[ULT_KE_STOP];
        se->brake[0] = ult_vl(w, e, "param_special_s", "x_brake");
        se->accel[0] = ult_vl(w, e, "param_special_s", "x_acl") * (f32)e->posture.facing;
        se->stable[0] = ult_vl(w, e, "param_special_s", "x_spd_min");
        se->limit[0] = ult_vl(w, e, "param_special_s", "x_spd_max");
        se->keep_accel = 1;
        ult_energy_enable(e, ULT_KE_STOP, true);
    } else {   // (0x65, in the air: the gravity energy keeps its speed and its acceleration from the hop (y_acl); the air control energy starts at dash_x_spd forward, braking by air_brake_x; the roll's air part, 0x1E6, writes its speed 0 itself: sp_yoshi_ground 511)
        UltEnergy keep = x->en[ULT_KE_GRAVITY];
        if (!on(x, ULT_KE_GRAVITY) && !keep.accel[1]) gravity_setup(w, e, GRAV_GRAVITY, c[1]);
        else x->en[ULT_KE_GRAVITY] = keep;
        control_setup(w, e, CTRL_FALL_ADJUST_NO_CAP, (f32)e->posture.facing * ult_vl(w, e, "param_special_s", "dash_x_spd"), 0.0F);
        // (the stick held through the hop, sp_yoshi_roll_a 361 .. 370, claim ult.yoshi.air-control: 0.43 = air_accel_x_add + fall_stick_speed x the stick on the first tick of SPECIAL_AIR_S_JUMP
        // (0x1E6), then held at air_x_spd_min 0.7; the loop's own air part (0x1E3) does not follow the stick at all: -0.9 braking by air_brake_x)
        UltEnergy *ce = &x->en[ULT_KE_CONTROL];
        // (wave 26f, sp_yoshi_roll_turn 381 .. 384: the loop's air part follows the stick too, but the energy only pulls toward the stable speed: a stick flicked against the roll adds
        // 0.43 a tick from -0.855 to 0.7, the stick held forward adds nothing past 0.7; claim ult.yoshi.air-turn)
        ce->mul_x = ult_vl(w, e, "param_special_s", "fall_stick_speed");
        ce->stable[0] = ult_vl(w, e, "param_special_s", "air_x_spd_min");
        ce->limit[0] = ult_vl(w, e, "param_special_s", "air_x_spd_max");   // (the roll's own limit 2.8, not the fighter's 2.5: 2.5199 off the ground brakes by 0.005 a tick, sp_yoshi_roll_edge 402; claim ult.yoshi.air-turn)
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        ult_energy_enable(e, ULT_KE_CONTROL, true);
    }
    return true;
}

// Balloon Trip's control energy takes its gravity and speed limit from the number of balloons out (_1 or _2). The type is set at the top of the status's main and the balloons are made after it,
// so the generate calls this again (ult_article_tier1.inc; claim ult.kinetic.balloon-trip)
void ult_kinetic_balloon_refresh(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (x->kinetic_type != 101 || (strcmp(ult_char(w, e)->base.name, "murabito") && strcmp(ult_char(w, e)->base.name, "shizue"))) return;   // (Isabelle shares the table: 0xdc3240)
    s32 nb = 0;
    (void)ult_wk_get_int(x, 0x100000bfu, &nb);
    const char *sg = nb >= 2 ? "gravity_2" : "gravity_1", *sl = nb >= 2 ? "limit_speed_y_2" : "limit_speed_y_1";
    x->en[ULT_KE_CONTROL].add_y = -ult_vl(w, e, "param_special_hi", sg);
    x->en[ULT_KE_CONTROL].limit[1] = ult_vl(w, e, "param_special_hi", sl);
}

// The own types of wave 3 (sp_<fighter>_ground, claim ult.kinetic.own-masks): what the traces show of each is the set of energies it turns on (energy_enabled), the
// speeds being the status code's own (reset_energy / set_speed in its main). The motion's energy stands for the Trans bone's movement in the air.
static void x_gravity_hang(Entity *e)
{
    UltEnergy *g = &ult_ext(e)->en[ULT_KE_GRAVITY];
    g->speed[1] = 0.0F;
    g->accel[1] = 0.0F;
}

static bool own_mask(World *w, Entity *e, s32 type, const f32 c[2])
{
    static const struct { const char *fighter; s32 type; u8 mot, grav, ctrl, stop; } kTab[] = {
        { "kamui", 101, 0, 1, 0, 1 },      // SPECIAL_S (the lance's hop): gravity and the stop energy
        { "popo", 105, 0, 0, 0, 2 },
        { "popo", 107, 0, 0, 0, 2 },       // SPECIAL_HI (Belay; 47g: the stop energy by the situation, the floor brake: sp_popo_belay_hit 341)
        { "popo", 111, 0, 1, 1, 0 },
        { "nana", 105, 0, 0, 0, 2 }, { "nana", 107, 0, 0, 0, 2 }, { "nana", 111, 0, 1, 1, 0 },
        { "murabito", 101, 0, 0, 1, 0 },   // SPECIAL_HI (Balloon Trip): the control energy
        { "shizue", 101, 0, 0, 1, 0 },     // Isabelle's (wave 20d)
        { "ganon", 100, 1, 1, 1, 0 },      // SPECIAL_HI (Dark Dive)
        // Bowser Jr. (sp_koopajr_ground; claim ult.kinetic.own-masks-w5): the Clown Cannon (100), Abandon Ship (102, 104: the stop energy alone on the floor, 107 in the air with gravity), 110 all three; stop 2: ground or air by the situation
        { "koopajr", 100, 0, 0, 0, 2 }, { "koopajr", 101, 0, 1, 0, 2 }, { "koopajr", 102, 0, 0, 0, 2 }, { "koopajr", 104, 0, 0, 0, 2 },
        { "koopajr", 107, 0, 1, 0, 2 }, { "koopajr", 110, 1, 1, 0, 2 },
        // Abandon Ship's start on the floor (113: the stop energy alone) and in the air (114: gravity and stop), claim ult.koopajr.abandon-start (sp_koopajr_uphit 371, sp_koopajr_airup 379)
        { "koopajr", 113, 0, 0, 0, 2 }, { "koopajr", 114, 0, 1, 0, 2 },
        { "koopajr", 115, 0, 1, 1, 0 }, { "koopajr", 116, 0, 1, 1, 0 },
        { "koopajr", 117, 0, 0, 0, 2 }, { "koopajr", 118, 0, 1, 0, 2 },
        { "koopajr", 103, 0, 1, 0, 2 }, { "koopajr", 105, 0, 1, 0, 2 }, { "koopajr", 106, 0, 1, 0, 2 },   // the Clown Kart Dash in the air: the wind-up (103), the dash (105), the hop off the floor (106)   // Mecha Koopa (SPECIAL_LW): the hop (118: gravity and stop) and the slide after it (117: the stop alone)   // the shoot and the fall (energy_enabled 758: gravity and control)
        { "pit", 100, 0, 1, 1, 0 }, { "pitb", 100, 0, 1, 1, 0 },   // Palutena Bow in the air (SPECIAL_N, sp_pit_air 327: energy_enabled 758, gravity and control, the fall goes on; claim ult.kinetic.own-masks-w20c)
        { "mewtwo", 100, 1, 1, 0, 1 },     // Teleport's start in the air (SPECIAL_HI, KT_MEWTWO_SPECIAL_HI_AIR; sp_mewtwo_teleport_ledge 351: energy_enabled 602, gravity and stop; claim ult.mewtwo.teleport-air-start)
        // Launch Star (SPECIAL_HI; claim ult.rosetta.launch-kinetic): the start on the floor (102: the control energy, 756), in the air (103: gravity and control, 758), the flight (104) and the end (105): the stop energy alone (760)
        { "rosetta", 102, 0, 0, 1, 0 }, { "rosetta", 103, 0, 1, 1, 0 }, { "rosetta", 104, 0, 0, 0, 2 }, { "rosetta", 105, 0, 0, 0, 2 },
        { "rosetta", 100, 0, 0, 0, 2 }, { "rosetta", 101, 0, 1, 0, 2 }, { "rosetta", 106, 0, 1, 0, 2 },   // Luma Shot (SPECIAL_N charge, sp_rosetta_ground 341: energy_enabled 760; claim ult.kinetic.own-masks-w6)
    };
    const char *n = ult_char(w, e)->base.name;
    if (type == 110 && (!strcmp(n, "popo") || !strcmp(n, "nana"))) {
        // The Belay's throw of Nana (SPECIAL_HI_JUMP_PARTNER, claim ult.nana.belay-flight): up at partner_jump_speed_base_xy x sin(partner_jump_rot) (7 x sin 60 = 6.062178) falling by
        // partner_jump_accel_y, and the control energy toward the other climber at 0.8715 whatever the distance (the ground throw: 4.2726 away, the air throw 4.3629 away, -0.8715 in both; claim ult.nana.belay-flight), braking by air_brake_x as ever
        UltExt *x = ult_ext(e);
        Entity *o = ult_nana_partner(w, e);
        f32 sn, cs;
        ult_sincos(ult_vl(w, e, "param_special_hi", "partner_jump_rot") * 0.017453292F, &sn, &cs);
        gravity_setup(w, e, GRAV_GRAVITY, ult_vl(w, e, "param_special_hi", "partner_jump_speed_base_xy") * sn);
        x->en[ULT_KE_GRAVITY].accel[1] = ult_vl(w, e, "param_special_hi", "partner_jump_accel_y");
        control_setup(w, e, CTRL_FALL_ADJUST_NO_CAP, !o ? 0.0F : o->posture.pos.x >= e->posture.pos.x ? 0.8715F : -0.8715F, 0.0F);
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        ult_energy_enable(e, ULT_KE_CONTROL, true);
        return true;
    }
    if ((type == 112 || type == 113) && (!strcmp(n, "popo") || !strcmp(n, "nana"))) {
        // the Belay's flights to a ledge (CLIFF_COMP_PARTNER 487 / CLIFF_COMP 489, KT_POPO_SPECIAL_HI_CLIFF_COMP_PARTNER 112 / _CLIFF_COMP 113): the stop energy alone, at rest on the
        // first record; its speed each tick is ult_kinetics_update's (claim ult.popo.belay-cliff)
        stop_setup(w, e, STOP_AIR, 0.0F);
        ult_ext(e)->en[ULT_KE_STOP].brake[0] = ult_ext(e)->en[ULT_KE_STOP].brake[1] = 0.0F;
        ult_energy_enable(e, ULT_KE_STOP, true);
        return true;
    }
    if (type == 109 && !strcmp(n, "koopajr")) {
        // the Clown Kart Dash's spin turn on the floor (KT_KOOPAJR_SPECIAL_S_SPIN_TURN, claim ult.koopajr.kart-turn; sp_koopajr_kart_turn 381 ..): the motion and stop energies (energy_enabled 761);
        // the stop energy takes the carried speed, held to param_special_s spin_turn_limit_speed (-2.695 at 381, -2.0 at 382) and braking by spin_turn_brake_ground (-1.975, -1.95 ..)
        UltEnergy *st = &ult_ext(e)->en[ULT_KE_STOP];
        stop_setup(w, e, STOP_GROUND, c[0]);
        st->brake[0] = st->brake[1] = ult_vl(w, e, "param_special_s", "spin_turn_brake_ground");
        st->limit[0] = ult_vl(w, e, "param_special_s", "spin_turn_limit_speed");
        ult_energy_enable(e, ULT_KE_MOTION, true);
        ult_energy_enable(e, ULT_KE_STOP, true);
        return true;
    }
    if (type == 111 && !strcmp(n, "popo")) {
        // Popo's pull to Nana after the throw (SPECIAL_HI_JUMP 486, claim ult.popo.belay-pull): toward the point (Nana + (jump_target_offset_x x facing, jump_target_offset_y)) at jump_speed_base_xy +
        // (distance to Nana's place) / jump_speed_scale_rate, falling by jump_accel_y; the x part goes on the control energy (braking by air_brake_x as ever)
        UltExt *x = ult_ext(e);
        Entity *o = ult_nana_partner(w, e);
        f32 vx = 0.0F, vy = 0.0F;
        if (o) {
            f32 dx = o->posture.pos.x - e->posture.pos.x, dy = o->posture.pos.y - e->posture.pos.y;
            f32 s = ult_vl(w, e, "param_special_hi", "jump_speed_base_xy") + sm_sqrtf(dx * dx + dy * dy) / ult_vl(w, e, "param_special_hi", "jump_speed_scale_rate");
            f32 tx = dx + ult_vl(w, e, "param_special_hi", "jump_target_offset_x") * (f32)e->posture.facing, ty = dy + ult_vl(w, e, "param_special_hi", "jump_target_offset_y");
            f32 len = sm_sqrtf(tx * tx + ty * ty);
            if (len > 0.0F) vx = s * tx / len, vy = s * ty / len;
        }
        gravity_setup(w, e, GRAV_GRAVITY, vy);
        x->en[ULT_KE_GRAVITY].accel[1] = ult_vl(w, e, "param_special_hi", "jump_accel_y");
        control_setup(w, e, CTRL_FALL_ADJUST_NO_CAP, vx, 0.0F);
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        ult_energy_enable(e, ULT_KE_CONTROL, true);
        return true;
    }
    if (type == 100 && (!strcmp(n, "murabito") || !strcmp(n, "shizue")) && e->situation != SM_GROUND) {
        // Balloon Trip's start in the air (SPECIAL_HI_START, claim ult.kinetic.balloon-start; sp_shizue_up_hit 346): the control energy takes the carried speed times air_speed_mul_x / _y (0.5, 0.3), the
        // motion energy is off
        UltExt *x = ult_ext(e);
        control_setup(w, e, CTRL_FALL_ADJUST, c[0] * ult_vl(w, e, "param_special_hi", "air_speed_mul_x"), 0.0F);
        x->en[ULT_KE_CONTROL].speed[1] = c[1] * ult_vl(w, e, "param_special_hi", "air_speed_mul_y");
        x->en[ULT_KE_CONTROL].limit[1] = ult_vl(w, e, "param_special_hi", "limit_speed_y_1");
        x->en[ULT_KE_CONTROL].add_y = -ult_vl(w, e, "param_special_hi", "gravity_1");   // (the y speed falls by gravity_1 (0.03) a tick through the start: 0.0981, 0.0681, 0.0381 ..)
        ult_energy_enable(e, ULT_KE_MOTION, false);
        ult_energy_enable(e, ULT_KE_CONTROL, true);
        return true;
    }
    if (type == 101 && (!strcmp(n, "murabito") || !strcmp(n, "shizue"))) {
        // Balloon Trip (SPECIAL_HI, claim ult.kinetic.balloon-trip; sp_murabito_art 768 .. 849): the control energy climbs from speed_y, losing gravity_N a tick, held to limit_speed_y_N (the first
        // step goes 2.0 -> 1.2, then 1.17, 1.14 .. -1.2); N is the number of balloons he has out (SPECIAL_HI_BALLOON_NUM, 0x100000bf: 1 or 2)
        UltExt *x = ult_ext(e);
        s32 nb = 0;
        (void)ult_wk_get_int(x, 0x100000bfu, &nb);
        (void)nb;
        control_setup(w, e, CTRL_FALL_ADJUST, 0.0F, 0.0F);   // (the climb begins at x 0 whatever the start carried: Isabelle -0.09, sp_shizue_up_hit 351; Villager -0.057, sp_murabito_uphit 351; claim ult.murabito.balloon-start-x)
        UltEnergy *en = &x->en[ULT_KE_CONTROL];
        en->speed[1] = ult_vl(w, e, "param_special_hi", "speed_y");
        ult_kinetic_balloon_refresh(w, e);
        ult_energy_enable(e, ULT_KE_CONTROL, true);
        return true;
    }
    if (type == 101 && !strcmp(n, "pikmin")) {
        // Hocotate Rocket's launch (SPECIAL_HI, sp_pikmin_uphit 346 .. 364; claim ult.pikmin.rocket-launch): the gravity energy starts up at speed_y (1.8) and falls by the fighter's gravity, the control
        // energy carries the jump's x (-0.5178) braking by air_brake_x (0.015 a tick), the stop energy is on at rest
        UltExt *x = ult_ext(e);
        gravity_setup(w, e, GRAV_GRAVITY, ult_vl(w, e, "param_special_hi", "speed_y"));
        control_setup(w, e, CTRL_FALL_ADJUST, c[0], 0.0F);
        stop_setup(w, e, STOP_AIR, 0.0F);
        (void)x;
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        ult_energy_enable(e, ULT_KE_CONTROL, true);
        ult_energy_enable(e, ULT_KE_STOP, true);
        return true;
    }
    if (type == 101 && !strcmp(n, "kamui")) {
        // Kamui's SPECIAL_S (the lance's hop, sp_kamui_ground 481 ..): up at special_s_jump_y (the air's: special_air_s_jump_y) falling by jump_accel_y, forward at special_s_jump_x
        // on a stop energy that does not brake; the stick forward / back changes it in own_update (claim ult.kamui.lance-hop)
        UltExt *x = ult_ext(e);
        bool air = e->coll.floor_dist > 0.001F;   // (the status's GroundModule::correct(AIR) has already put the engine's situation in the air: the floor under the feet tells)
        f32 lr = (f32)e->posture.facing;
        f32 jx = ult_vl(w, e, "param_special_s", air ? "special_air_s_jump_x" : "special_s_jump_x");
        f32 jy = ult_vl(w, e, "param_special_s", air ? "special_air_s_jump_y" : "special_s_jump_y");
        gravity_setup(w, e, GRAV_GRAVITY, jy);
        x->en[ULT_KE_GRAVITY].accel[1] = -ult_vl(w, e, "param_special_s", "jump_accel_y");
        stop_setup(w, e, STOP_AIR, lr * jx);
        x->en[ULT_KE_STOP].brake[0] = 0.0F;
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        ult_energy_enable(e, ULT_KE_STOP, true);
        return true;
    }
    if (type == 100 && (!strcmp(n, "ryu") || !strcmp(n, "ken"))) {
        // Shoryuken's SPECIAL_HI_JUMP (kinetic type 0x64, table hook main+0x9776c0 / 0x10da540): the motion's energy (air, Trans) alone, carrying the hop's last motion speed, the first step the
        // plain one (the status changes inside the motion: no origin reset); param_special_hi's multipliers by strength go on in motion_update (claim ult.ryu.hi-jump)
        f32 keep[2] = { ult_ext(e)->en[ULT_KE_MOTION].speed[0], ult_ext(e)->en[ULT_KE_MOTION].speed[1] };
        motion_setup(w, e, MOT_AIR_TRANS, 0.0F, 0.0F);
        ult_ext(e)->en[ULT_KE_MOTION].speed[0] = keep[0], ult_ext(e)->en[ULT_KE_MOTION].prev[0] = keep[0];
        // (the air command Shoryuken (623 in the air) lands inside SPECIAL_HI and jumps from the floor, and the game still applies the air multipliers there: the status started in the air, its motion is still
        // special_air_hi(_command); sp_ryu_w47a_aircmd 813: x -1.0245 and the rise 5.0949 where the floor's multipliers gave -2.169 and 2.426; claim ult.ryu.air-hi-command)
        const UltChar *uc = ult_char(w, e);
        s32 mi = ult_ext(e)->motion;
        bool air_motion = mi >= 0 && (mi == ult_motion_index(uc, ult_h40("special_air_hi")) || mi == ult_motion_index(uc, ult_h40("special_air_hi_command")));
        bool air_start = ult_ext(e)->prev_sit == SM_AIR || air_motion;
        if (air_start) {   // (the air one carries the fall speed as well, the gravity energy's next step: sp_ryu_air 775 -0.541 after -0.531)
            const UltEnergy *g = &ult_ext(e)->en[ULT_KE_GRAVITY];
            f32 gy = ult_ext(e)->prev_sit == SM_AIR ? g->speed[1] + g->accel[1] : 0.0F;   // (landed inside SPECIAL_HI: the ground's energies carry no fall, the first step's rise is 0, sp_ryu_w47a_aircmd 813)
            ult_ext(e)->en[ULT_KE_MOTION].speed[1] = gy, ult_ext(e)->en[ULT_KE_MOTION].prev[1] = gy;
        }
        ult_ext(e)->en[ULT_KE_MOTION].abs_first = 0;
        ult_ext(e)->mot_muly_on = air_start ? 2 : 0;   // (the Shoryuken started in the air: only read by the ryu / ken block of motion_update, its mot_mul stays 0)
        ult_energy_enable(e, ULT_KE_MOTION, true);
        return true;
    }
    if ((type == 101 || type == 100) && !strcmp(n, "dolly")) {   // (type 100: the Rising Tackle's SPECIAL_HI_JUMP, the same energy with param_special_hi's multipliers; claim ult.kinetic.dolly-hi-jump)
        // Terry's SPECIAL_LW_JUMP (Power Dunk's leap, sp_dolly_ground 626): the motion's energy alone from rest; its first step is the whole Trans offset in x and the plain step in y,
        // times param_special_lw attack_(air_)speed_x_mul / _y_mul (0.8 / 1.5; motion_update; claim ult.kinetic.dolly-lw-jump)
        f32 keep[2] = { ult_ext(e)->en[ULT_KE_MOTION].speed[0], ult_ext(e)->en[ULT_KE_MOTION].speed[1] };
        motion_setup(w, e, MOT_AIR_TRANS, 0.0F, 0.0F);
        if (type == 100) ult_ext(e)->en[ULT_KE_MOTION].speed[0] = keep[0], ult_ext(e)->en[ULT_KE_MOTION].prev[0] = keep[0];   // (the ground hop's last speed goes into the jump's first tick: sp_dolly_art 769)
        ult_ext(e)->en[ULT_KE_MOTION].abs_first = type == 101;   // (the Rising Tackle's first step is the plain one)
        ult_energy_enable(e, ULT_KE_MOTION, true);
        return true;
    }
    for (size_t i = 0; i < sizeof kTab / sizeof kTab[0]; i++) {
        if (type != kTab[i].type || strcmp(n, kTab[i].fighter)) continue;
        // Dark Dive started in the air with a stick push (sp_ganon_dive_edge 399 .. 412): the jump's fall is not carried (the motion energy starts from rest, as the gravity energy hangs) and the
        // control energy leaves at the stick's side of air_speed_x_stable (-0.83 for the stick back, then the air brake's 0.015 a tick); with the stick still it carries as before. Claim ult.ganon.dive-air-stick
        bool gdive = type == 100 && !strcmp(n, "ganon") && e->situation != SM_GROUND;
        f32 cx = c[0], cy = c[1];
        if (gdive) {
            cy = 0.0F;
            f32 sx = ult_ext(e)->pad.stick[0];
            if (sm_absf(sx) > 0.25F) cx = (sx > 0.0F ? 1.0F : -1.0F) * ult_fp(w, e, "air_speed_x_stable");
        }
        if (kTab[i].mot) { motion_setup(w, e, MOT_AIR_TRANS, cx, cy); ult_energy_enable(e, ULT_KE_MOTION, true); }
        if (kTab[i].grav) {
            gravity_setup(w, e, GRAV_GRAVITY, c[1]);
            ult_energy_enable(e, ULT_KE_GRAVITY, true);
            // FITTED (claim ult.ganon.dive-air-start): Dark Dive started in the air hangs at once (the gravity energy shows 0 and the sum 0 from its first record, the jump's speed is not
            // carried; sp_ganon_air 987); the ground start carries 0 anyway
            if (type == 100 && !strcmp(n, "ganon")) x_gravity_hang(e);
        }
        if (kTab[i].ctrl) { control_setup(w, e, CTRL_FALL_ADJUST, gdive ? cx : c[0], 0.0F); ult_energy_enable(e, ULT_KE_CONTROL, true); }
        if (kTab[i].stop) {
            f32 sx = c[0];
            // 47g, claim ult.popo.belay-ground-start: the Belay on the floor keeps 1 / start_speed_mul_x (param_special_hi, 2) of the braked run speed: -1.222 -> -0.5725 =
            // (-1.222 + 0.077) / 2 on its first tick (sp_popo_belay_hit 341)
            if (type == 107 && e->situation == SM_GROUND && sx != 0.0F && (!strcmp(n, "popo") || !strcmp(n, "nana"))) {
                f32 m = ult_vl(w, e, "param_special_hi", "start_speed_mul_x");
                if (m > 0.0F) sx /= m;
            }
            // 47g, claim ult.popo.hammer-end: the Squall Hammer's end on the floor (105) starts its stop energy from the control speed plus one more stick step (0.34 + 1 x 0.12 = 0.46) and
            // brakes it by the ground brake (sp_popo_hammer_turn 405)
            if (type == 105 && e->situation == SM_GROUND && (!strcmp(n, "popo") || !strcmp(n, "nana"))) sx += ult_ext(e)->pad.stick[0] * ult_vl(w, e, "param_special_s", "stick_accel_mul_x");
            if (type == 105 && e->situation == SM_GROUND && (!strcmp(n, "popo") || !strcmp(n, "nana"))) { f32 mx = ult_vl(w, e, "param_special_s", "stable_x"); if (sx > mx) sx = mx; else if (sx < -mx) sx = -mx; }   // (within stable_x: sp_popo_hammer_turn 573, 1.1 not 1.22)
            stop_setup(w, e, kTab[i].stop == 2 && e->situation == SM_GROUND ? STOP_GROUND : STOP_AIR, sx);
            ult_energy_enable(e, ULT_KE_STOP, true);
        }
        return true;
    }
    return false;
}

// The Ice Climbers' own types (FIGHTER_KINETIC_TYPE_POPO_*, 0x63 ..). SPECIAL_S_COUPLE (0x66, the Squall Hammer with the partner on the ground): the control energy alone, starting at
// param_special_s start_speed_x along the facing, accelerating by stick_accel_mul_x x the stick up to stable_x and braking by the ground brake (sp_popo_art 481 ..: -0.8, -0.92,
// then -0.077 a tick; claim ult.popo.couple-control)
static bool own_popo(World *w, Entity *e, s32 type, const f32 c[2])
{
    // (a change of the floor's kind in the middle of the move -- the landing -- carries the control speed over: sp_popo_s_air 405, -0.63 braked to -0.615 on the floor; claim ult.popo.air-hammer)
    bool carry = ult_ext(e)->status_frame > 0 && c[0] != 0.0F;
    // the air hammer (SPECIAL_AIR_S_SINGLE 0x67 / _COUPLE 0x68; claim ult.popo.air-hammer): the control energy leaves at start_air_speed_x along the facing, the stick moves it by
    // air_stick_accel_mul_x, the air brake takes it down, within air_stable_x; the gravity energy rises at start_air_speed_{single,couple}_y falling by accel_{single,couple}_y a tick
    if (type == 0x67 || type == 0x68) {
        UltExt *x = ult_ext(e);
        bool couple = type == 0x68;
        setup(e, ULT_KE_CONTROL, CTRL_FALL_ADJUST_NO_CAP, carry ? c[0] : (f32)e->posture.facing * ult_vl(w, e, "param_special_s", "start_air_speed_x"), 0.0F);
        UltEnergy *en = &x->en[ULT_KE_CONTROL];
        en->stable[0] = ult_vl(w, e, "param_special_s", "air_stable_x");
        en->stable[1] = -1.0F;
        en->brake[0] = ult_fp(w, e, "air_brake_x");
        en->limit[0] = ult_cp(w, e, "air_speed_x_limit");
        en->limit[1] = 0.0F;
        en->mul_x = ult_vl(w, e, "param_special_s", "air_stick_accel_mul_x");
        en->add_x = 0.0F;
        ult_energy_enable(e, ULT_KE_CONTROL, true);
        gravity_setup(w, e, GRAV_GRAVITY, ult_vl(w, e, "param_special_s", couple ? "start_air_speed_couple_y" : "start_air_speed_single_y"));
        UltEnergy *gr = &x->en[ULT_KE_GRAVITY];
        gr->accel[1] = -ult_vl(w, e, "param_special_s", couple ? "accel_couple_y" : "accel_single_y");
        gr->stable[1] = ult_vl(w, e, "param_special_s", couple ? "stable_couple_y" : "stable_single_y");
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        return true;
    }
    // the air Ice Shot (SPECIAL_AIR_N, own type 100; claim ult.popo.air-ice): a hop. The gravity energy restarts at param_special_n start_air_speed_y (1.4) with the fighter's own accel and
    // stable fall (0.082 a tick, -1.3), and the stop energy carries the sideways speed (sp_popo_air_neutral 366 .. 400: 1.4, 1.318, 1.236 .. -1.3)
    if (type == 100 && e->situation != SM_GROUND) {
        UltExt *x = ult_ext(e);
        gravity_setup(w, e, GRAV_GRAVITY, ult_vl(w, e, "param_special_n", "start_air_speed_y"));
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        stop_setup(w, e, STOP_AIR, c[0]);
        ult_energy_enable(e, ULT_KE_STOP, true);
        (void)x;
        return true;
    }
    // the Belay's start in the air (SPECIAL_AIR_HI_START 0x6C; claim ult.popo.air-belay-start): the gravity energy alone (and the stop energy at rest) carries 0.4 (start_stable_speed_y?) of the jump's
    // speed, then falls by start_accel_y (-0.045) a tick down to -start_stable_speed_y
    if (type == 0x6C) {
        UltExt *x = ult_ext(e);
        f32 st = ult_vl(w, e, "param_special_hi", "start_stable_speed_y"), a = ult_vl(w, e, "param_special_hi", "start_accel_y");
        gravity_setup(w, e, GRAV_GRAVITY, st * c[1]);
        UltEnergy *gr = &x->en[ULT_KE_GRAVITY];
        gr->accel[1] = a;
        gr->stable[1] = st;
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        // the stop energy keeps the control speed of the tick (its stick step taken) over param_special_hi start_speed_mul_x (2), with no brake (sp_popo_belay_cliff_hi 343:
        // (0.11 - 0.09) / 2 = 0.01; _far 347: (0.83 - 0.09) / 2 = 0.37; sp_popo_belay_ledge: (-0.52 - 0.09) / 2 = -0.305; claim ult.popo.belay-turn)
        f32 sx = 0.0F;
        if (e->situation != SM_GROUND && (fighter_is(w, e, "popo", NULL) || fighter_is(w, e, "nana", NULL))) {
            f32 m = ult_vl(w, e, "param_special_hi", "start_speed_mul_x");
            sx = c[0] / (m > 0.0F ? m : 1.0F);
        }
        stop_setup(w, e, STOP_AIR, sx);
        x->en[ULT_KE_STOP].brake[0] = 0.0F;
        ult_energy_enable(e, ULT_KE_STOP, true);
        return true;
    }
    if (type != 0x66) return false;
    UltExt *x = ult_ext(e);
    setup(e, ULT_KE_CONTROL, CTRL_FALL_ADJUST_NO_CAP, carry ? c[0] : (f32)e->posture.facing * ult_vl(w, e, "param_special_s", "start_speed_x"), 0.0F);
    UltEnergy *en = &x->en[ULT_KE_CONTROL];
    en->stable[0] = ult_vl(w, e, "param_special_s", "stable_x");
    en->stable[1] = -1.0F;
    en->brake[0] = ult_fp(w, e, "ground_brake");
    en->limit[0] = ult_cp(w, e, "ground_speed_limit");
    en->limit[1] = 0.0F;
    en->mul_x = ult_vl(w, e, "param_special_s", "stick_accel_mul_x");
    en->add_x = 0.0F;
    ult_energy_enable(e, ULT_KE_CONTROL, true);
    return true;
}

// Squirtle's Withdraw (FIGHTER_KINETIC_TYPE_PZENIGAME_SPECIAL_S 0x65 on the floor, _AIR_S 0x66, _S_HIT 0x69; claim ult.pzenigame.withdraw; sp_pzenigame_ground 502 .. 563). The roll is the stop
// energy alone (energy_enabled 600): speed_x (smash_speed_x when the stick was flicked, the status flag SPECIAL_S_FLAG_SMASH 0x2100000D) along the facing, braking by brake_x a tick
// (the air's: speed_x_air / smash_speed_x_air, untraced). The bounce off a hit (HIT, 602: gravity and stop) rises at hit_speed_y and drifts back at hit_speed_x, braking by the air's
// Ness's air PK Flash (SPECIAL_N, own type 100, sp_ness_air 327 .. 340; claim ult.ness.flash-air): the gravity and stop energies on with the gravity energy's accel -param_special_n accel_y (0.017) and no
// motion energy; the status's main puts the gravity away at its first loop (unable_energy) and back at the stop_y_time-th frame (enable_energy, 337), when the fall starts at 0.017 a tick. The ground
// type is the default.
static bool own_ness(World *w, Entity *e, s32 type, const f32 c[2])
{
    if (type == 0x69 && e->situation != SM_GROUND) {   // PSI Magnet in the air (claim ult.ness.magnet-air): the carried fall, held stop_y_time frames (own_update), then falling by param_special_lw accel_y
        UltExt *mx = ult_ext(e);
        gravity_setup(w, e, GRAV_GRAVITY, c[1]);
        mx->en[ULT_KE_GRAVITY].accel[1] = -ult_vl(w, e, "param_special_lw", "accel_y");
        stop_setup(w, e, STOP_AIR, c[0]);
        ult_energy_enable(e, ULT_KE_MOTION, false);
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        ult_energy_enable(e, ULT_KE_STOP, true);
        return true;
    }
    if (type == 101 && e->situation != SM_GROUND) {   // PK Thunder's start in the air (KT_NESS_SPECIAL_AIR_HI_START, claim ult.ness.thunder-air-start): the carried fall for one step, the carried x times param_special_hi
        // start_xmul in the stop energy, braking by the air's (sp_ness_w42g_pkthunder_air 343: -0.9845 -> -0.4923, then 0.0225 a tick); the status turns the gravity energy off after the first tick
        UltExt *tx = ult_ext(e);
        gravity_setup(w, e, GRAV_GRAVITY, c[1]);
        tx->en[ULT_KE_GRAVITY].accel[1] = -ult_fp(w, e, "air_accel_y");
        stop_setup(w, e, STOP_AIR, c[0] * ult_vl(w, e, "param_special_hi", "start_xmul"));
        ult_energy_enable(e, ULT_KE_MOTION, false);
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        ult_energy_enable(e, ULT_KE_STOP, true);
        return true;
    }
    if (type == 102 && e->situation != SM_GROUND) {   // PK Thunder's hold in the air (KT_NESS_SPECIAL_AIR_HI_HOLD): the gravity energy starts at rest and falls by param_special_hi accel_y once the status lets it, the stop energy goes on
        UltExt *tx = ult_ext(e);
        gravity_setup(w, e, GRAV_GRAVITY, 0.0F);
        tx->en[ULT_KE_GRAVITY].accel[1] = -ult_vl(w, e, "param_special_hi", "accel_y");
        stop_setup(w, e, STOP_AIR, c[0]);
        ult_energy_enable(e, ULT_KE_MOTION, false);
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        ult_energy_enable(e, ULT_KE_STOP, true);
        return true;
    }
    if (type == 0x67 || type == 0x68) {   // PK Thunder 2 (SPECIAL_HI_ATTACK, KT_NESS_SPECIAL_HI_ATTACK / _AIR_HI_ATTACK): Lucas's design (own_lucas, claim ult.lucas.thunder2-kinetic) with
        // Ness's numbers: the init's launch (attack_speed 3.7 along the head's direction) in the stop energy, braking by param_special_hi attack_brake (0.08) along it, the gravity energy at rest
        // falling by accel_y once the status lets it. Without the type the launch went into the motion energy and never braked: the playtest's Ness flew off the top (claim ult.ness.thunder2-brake)
        UltExt *tx = ult_ext(e);
        f32 sx = tx->en[ULT_KE_STOP].speed[0], sy = tx->en[ULT_KE_STOP].speed[1];
        gravity_setup(w, e, GRAV_GRAVITY, 0.0F);
        tx->en[ULT_KE_GRAVITY].accel[1] = -ult_vl(w, e, "param_special_hi", "accel_y");
        setup(e, ULT_KE_STOP, STOP_AIR, sx, sy);
        const f32 br = ult_vl(w, e, "param_special_hi", "attack_brake"), sp = sm_sqrtf(sx * sx + sy * sy);
        tx->en[ULT_KE_STOP].brake[0] = sp > 0.0F ? br * sm_absf(sx) / sp : br;   // (along the launch: the brake is a size per axis, claim ult.kinetic.brake-size)
        tx->en[ULT_KE_STOP].brake[1] = sp > 0.0F ? br * sm_absf(sy) / sp : br;
        ult_energy_enable(e, ULT_KE_MOTION, false);
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        ult_energy_enable(e, ULT_KE_STOP, true);
        return true;
    }
    if (type != 100 || e->situation == SM_GROUND) return false;
    UltExt *x = ult_ext(e);
    gravity_setup(w, e, GRAV_GRAVITY, c[1]);   // (the carried y: 0 at the start, the fall's speed when the end status asks for the type again, 338)
    x->en[ULT_KE_GRAVITY].accel[1] = -ult_vl(w, e, "param_special_n", "accel_y");
    stop_setup(w, e, STOP_AIR, c[0]);
    ult_energy_enable(e, ULT_KE_MOTION, false);
    ult_energy_enable(e, ULT_KE_GRAVITY, true);
    ult_energy_enable(e, ULT_KE_STOP, true);
    return true;
}

// Link's Spin Attack in the air (SPECIAL_HI, type 100): the gravity energy starts upward at rslash_air_start_spd_y and falls by the fighter's air_accel_y times rslash_air_gravity_y_mul (2.4,
// 2.3472, 2.2944 ... in sp_link_spin 531 .. 536); the air control energy (not the stop one) carries the x speed times rslash_air_init_spd_mul and steers by rslash_air_accel_x_mul of the
// air's acceleration up to rslash_air_max_x_mul of its stable speed (claim ult.link.spin-air)
static bool own_link(World *w, Entity *e, s32 type, const f32 c[2])
{
    if (type != 100 || e->situation == SM_GROUND) return false;
    UltExt *x = ult_ext(e);
    control_setup(w, e, CTRL_FALL_ADJUST_NO_CAP, c[0] * ult_vl(w, e, "param_special_hi", "rslash_air_init_spd_mul"), 0.0F);
    f32 mx = ult_vl(w, e, "param_special_hi", "rslash_air_accel_x_mul");
    x->en[ULT_KE_CONTROL].mul_x *= mx;
    x->en[ULT_KE_CONTROL].add_x *= mx;
    x->en[ULT_KE_CONTROL].stable[0] *= ult_vl(w, e, "param_special_hi", "rslash_air_max_x_mul");
    gravity_setup(w, e, GRAV_GRAVITY, ult_vl(w, e, "param_special_hi", "rslash_air_start_spd_y"));
    x->en[ULT_KE_GRAVITY].accel[1] = -ult_fp(w, e, "air_accel_y") * ult_vl(w, e, "param_special_hi", "rslash_air_gravity_y_mul");
    ult_energy_enable(e, ULT_KE_MOTION, false);
    ult_energy_enable(e, ULT_KE_CONTROL, true);
    ult_energy_enable(e, ULT_KE_GRAVITY, true);
    return true;
}

static bool own_pzenigame(World *w, Entity *e, s32 type, const f32 c[2])
{
    UltExt *x = ult_ext(e);
    f32 lr = (f32)e->posture.facing;
    if (type == 0x65 || type == 0x66) {
        bool air = type == 0x66, smash = ult_sflag(x, 0xD);
        f32 sp = ult_vl(w, e, "param_special_s", air ? (smash ? "smash_speed_x_air" : "speed_x_air") : (smash ? "smash_speed_x" : "speed_x"));
        stop_setup(w, e, air ? STOP_AIR : STOP_GROUND, lr * sp);
        x->en[ULT_KE_STOP].brake[0] = ult_vl(w, e, "param_special_s", "brake_x");
        x->en[ULT_KE_STOP].limit[0] = ult_vl(w, e, "param_special_s", "stable_speed_x");   // (3.3 passes the ground's 3.0 limit; the roll's own ceiling is stable_speed_x)
        x->no_jostle = 1;   // (no wind, no jostle: energy_enabled 600 and 602)
        ult_energy_enable(e, ULT_KE_STOP, true);
        return true;
    }
    if (type == 0x64 && e->situation != SM_GROUND) {   // Withdraw's start in the air: gravity (the fall carried) and the stop energy, no wind, no jostle (energy_enabled 602; sp_pzenigame_air 547; claim ult.pzenigame.withdraw-air)
        x->no_jostle = 1;
        gravity_setup(w, e, GRAV_GRAVITY, c[1]);
        stop_setup(w, e, STOP_AIR, c[0]);
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        ult_energy_enable(e, ULT_KE_STOP, true);
        return true;
    }
    if (type == 0x69) {
        x->no_jostle = 1;
        gravity_setup(w, e, GRAV_GRAVITY, ult_vl(w, e, "param_special_s", "hit_speed_y"));
        stop_setup(w, e, STOP_AIR, -lr * ult_vl(w, e, "param_special_s", "hit_speed_x"));
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        ult_energy_enable(e, ULT_KE_STOP, true);
        return true;
    }
    return false;
}

// Palutena's Warp in the air (SPECIAL_HI, type 0x64; sp_palutena_air 987 .. 1001: energy_enabled 602): the gravity energy keeps the fall's speed x 0.33 (1 / special_hi_speed_mul_y 3.0303) and
// then falls by special_hi_accel_y (0.03) a tick down to special_hi_max_y (0.75); the stop energy at rest. Claim ult.palutena.warp-air-start
static bool own_palutena(World *w, Entity *e, s32 type, const f32 c[2])
{
    UltExt *x = ult_ext(e);
    if (type != 0x64 || e->situation == SM_GROUND) return false;
    gravity_setup(w, e, GRAV_GRAVITY, c[1]);   // (the carried speed arrives already over special_hi_speed_mul_y: -0.782 / 3.0303 = -0.258)
    x->en[ULT_KE_GRAVITY].accel[1] = -ult_vl(w, e, "param_special_hi", "special_hi_accel_y");
    x->en[ULT_KE_GRAVITY].stable[1] = ult_vl(w, e, "param_special_hi", "special_hi_max_y");   // (a magnitude, as every gravity energy's stable: the fall is held at -0.75 from the tick it passes it, sp_palutena_ledge 490)
    // the stop energy takes the carried x (Warp tilted back in the air: -0.07705 = -(0.105 + 0.01) / 1.49254, the air control's step of the stick over special_hi_speed_mul_x), braking by
    // 0.01 (sp_palutena_ledge 481; claim ult.palutena.warp-air-stick)
    stop_setup(w, e, STOP_AIR, c[0]);
    x->no_jostle = 1;
    ult_energy_enable(e, ULT_KE_GRAVITY, true);
    ult_energy_enable(e, ULT_KE_STOP, true);
    return true;
}

static void own_rosetta_launch_start(World *w, Entity *e);
// The Miis' own kinetic types (FIGHTER_KINETIC_TYPE_MII*, lua_const; the game's C++, which no lua shows). Built from the variant's own params (the loadout's row of
// param_special_<x>, claim ult.mii.param-rows) by their names; no Mii recording exists (research section 60f), so the curves are guesses (claim ult.mii.own-kinetic).
static bool mii_kinetic(World *w, Entity *e, s32 type, const f32 c[2])
{
    s32 cls = sm_mii_class(ult_char(w, e)->base.name);
    if (cls < 0) return false;
    UltExt *x = ult_ext(e);
    UltEnergy *g = &x->en[ULT_KE_GRAVITY], *k = &x->en[ULT_KE_CONTROL];
    // a rise at a start speed, falling by the fighter's air_accel_y times a multiplier; the sideways control from the carried speed with its accel and top speed scaled
    #define MII_AIR(vy, gmul, vx, amul, smul) do { \
        gravity_setup(w, e, GRAV_GRAVITY, (vy)); g->accel[1] *= (gmul); \
        control_setup(w, e, CTRL_FALL_ADJUST_NO_CAP, (vx), 0.0F); k->mul_x *= (amul); k->add_x *= (amul); k->stable[0] *= (smul); \
        ult_energy_enable(e, ULT_KE_GRAVITY, true); ult_energy_enable(e, ULT_KE_CONTROL, true); } while (0)
    if (cls == SM_MII_BRAWLER && type == 100) {   // SPECIAL_AIR_HI2 (Helicopter Kick's spin, 0x1f8)
        MII_AIR(ult_vl(w, e, "param_special_hi", "hi2_air_start_spd_y"), ult_vl(w, e, "param_special_hi", "hi2_air_gravity_y_mul"), c[0] * ult_vl(w, e, "param_special_hi", "hi2_air_init_spd_mul"),
                ult_vl(w, e, "param_special_hi", "hi2_air_accel_x_mul"), ult_vl(w, e, "param_special_hi", "hi2_air_max_x_mul"));
        return true;
    }
    if (cls == SM_MII_SWORDFIGHTER && type == 100) {   // SPECIAL_AIR_HI3 (Hero's Spin in the air)
        MII_AIR(ult_vl(w, e, "param_special_hi", "hi3_air_start_spd_y"), ult_vl(w, e, "param_special_hi", "hi3_air_gravity_y_mul"),
                c[0] * ult_vl(w, e, "param_special_hi", "hi3_air_init_spd_mul") * ult_vl(w, e, "param_special_hi", "hi3_air_spd_x_mul"),
                ult_vl(w, e, "param_special_hi", "hi3_air_accel_x_mul"), ult_vl(w, e, "param_special_hi", "hi3_air_max_x_mul"));
        return true;
    }
    if (cls == SM_MII_SWORDFIGHTER && type == 101) {   // SPECIAL_AIR_N1 (Gale Strike in the air): the fall held near n1_air_speed_y, falling by n1_air_accel_y
        MII_AIR(ult_vl(w, e, "param_special_n", "n1_air_speed_y"), 1.0F, c[0], ult_vl(w, e, "param_special_n", "n1_air_accel_x_mul"), 1.0F);
        g->accel[1] = -ult_vl(w, e, "param_special_n", "n1_air_accel_y");
        return true;
    }
    if (cls == SM_MII_GUNNER && type == 100) {   // SPECIAL_HI2_JUMP (Cannon Jump Kick's rise): up at hi2_jump_speed_y (times hi2_jump_air_speed_y_mul in the air), falling by hi2_jump_accel_y
        f32 vy = ult_vl(w, e, "param_special_hi", "hi2_jump_speed_y") * (x->prev_sit == SM_AIR ? ult_vl(w, e, "param_special_hi", "hi2_jump_air_speed_y_mul") : 1.0F);
        MII_AIR(vy, 1.0F, c[0], ult_vl(w, e, "param_special_hi", "hi2_jump_accel_x_mul"), ult_vl(w, e, "param_special_hi", "hi2_jump_stable_speed_x_mul"));
        g->accel[1] = -ult_vl(w, e, "param_special_hi", "hi2_jump_accel_y");
        return true;
    }
    if (cls == SM_MII_GUNNER && type == 101) {   // SPECIAL_HI2_COMP (the kick after the rise): the plain fall from the carried speed
        MII_AIR(c[1], 1.0F, c[0], 1.0F, 1.0F);
        return true;
    }
    if (cls == SM_MII_GUNNER && type == 102) {   // AIR_STOP_X_NORMAL_MAX_SPECIAL_LW3 (Absorbing Vortex in the air): the carried speed times lw3_start_xmul / _ymul, falling by lw3_accel_y
        gravity_setup(w, e, GRAV_GRAVITY, c[1] * ult_vl(w, e, "param_special_lw", "lw3_start_ymul"));
        g->accel[1] = -ult_vl(w, e, "param_special_lw", "lw3_accel_y");
        stop_setup(w, e, STOP_AIR, c[0] * ult_vl(w, e, "param_special_lw", "lw3_start_xmul"));
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        ult_energy_enable(e, ULT_KE_STOP, true);
        return true;
    }
    if (cls == SM_MII_GUNNER && type == 103) {   // SPECIAL_S2_AIR (Stealth Burst in the air): held, falling from rest by s2_accel_y; the carried x braking
        gravity_setup(w, e, GRAV_GRAVITY, 0.0F);
        g->accel[1] = -ult_vl(w, e, "param_special_s", "s2_accel_y");
        stop_setup(w, e, STOP_AIR, c[0]);
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        ult_energy_enable(e, ULT_KE_STOP, true);
        return true;
    }
    #undef MII_AIR
    return false;
}

static bool own_kinetic(World *w, Entity *e, s32 type, const f32 c[2])
{
    if (mii_kinetic(w, e, type, c)) return true;
    if (own_mask(w, e, type, c)) {
        // Bowser Jr.'s Abandon Ship wind-up (SPECIAL_S, 102): the stop energy backs away from the facing at back_speed_ground (1.0: sp_koopajr_ground 481 .. 499, stop (+1, 0) facing left); claim ult.koopajr.back-speed
        if (type == 102 && fighter_is(w, e, "koopajr", NULL)) {
            ult_ext(e)->en[ULT_KE_STOP].speed[0] = -(f32)e->posture.facing * ult_vl(w, e, "param_special_s", "back_speed_ground");
            ult_ext(e)->en[ULT_KE_STOP].brake[0] = 0.0F;
        }
        // Abandon Ship's start (SPECIAL_HI): on the floor (113) the stop energy takes the carried speed times start_speed_x_mul_ground (0.7: -1.141 -> -0.7987) braking by start_brake_ground (0.02);
        // in the air (114) the stop energy takes its own speed times start_speed_x_mul_air braking by start_brake_air, and the gravity energy rises at 0.5 (a constant in every sample, whatever the
        // fall before: 0.262, -0.415) falling by air_accel_y x start_gravity_mul (0.092 x 0.5 = 0.046)
        if (type == 113 && fighter_is(w, e, "koopajr", NULL)) {
            ult_ext(e)->en[ULT_KE_STOP].speed[0] = c[0] * ult_vl(w, e, "param_special_hi", "start_speed_x_mul_ground");
            ult_ext(e)->en[ULT_KE_STOP].brake[0] = ult_vl(w, e, "param_special_hi", "start_brake_ground");
        }
        // Mewtwo's Teleport start in the air (type 100; sp_mewtwo_teleport_ledge 351 .. 365): the gravity energy rises from the carried y falling by param_special_hi accel_y (0.04) a tick, the stop
        // energy carries the x braking by air_brake_x (-0.5383, -0.5223 ..); claim ult.mewtwo.teleport-air-start
        if (type == 100 && fighter_is(w, e, "mewtwo", NULL)) {
            UltExt *mx = ult_ext(e);
            gravity_setup(w, e, GRAV_GRAVITY, c[1]);
            mx->en[ULT_KE_GRAVITY].accel[1] = -ult_vl(w, e, "param_special_hi", "accel_y");
            stop_setup(w, e, STOP_AIR, c[0]);
            mx->en[ULT_KE_STOP].brake[0] = ult_fp(w, e, "air_brake_x");
            mx->en[ULT_KE_MOTION].speed[0] = mx->en[ULT_KE_MOTION].speed[1] = 0.0F;   // (the game's mask has no motion energy; here it stays on, carrying nothing: with it off the clip's Trans offset (19.1 up) jumps the fighter)
            ult_energy_enable(e, ULT_KE_GRAVITY, true);
            ult_energy_enable(e, ULT_KE_STOP, true);
        }
        if (type == 114 && fighter_is(w, e, "koopajr", NULL)) {
            UltExt *kx = ult_ext(e);
            gravity_setup(w, e, GRAV_GRAVITY, 0.5F);
            kx->en[ULT_KE_GRAVITY].accel[1] = -ult_fp(w, e, "air_accel_y") * ult_vl(w, e, "param_special_hi", "start_gravity_mul");
            stop_setup(w, e, STOP_AIR, c[0] * ult_vl(w, e, "param_special_hi", "start_speed_x_mul_air"));
            kx->en[ULT_KE_STOP].brake[0] = ult_vl(w, e, "param_special_hi", "start_brake_air");
            ult_energy_enable(e, ULT_KE_GRAVITY, true);
            ult_energy_enable(e, ULT_KE_STOP, true);
        }
        // Abandon Ship's shoot (115): up at shoot_speed_y (3.0) for shoot_gravity_frame (10) frames, then shoot_gravity (0.1) a tick (the per-frame hook, kinetic_hooks); the fall (116): the gravity
        // energy carries on with air_accel_y x fall_air_accel_y_mul (0.0736) towards air_speed_y_stable x fall_air_speed_y_stable_mul (1.32; sp_koopajr_uphit 382 .. 440); claim ult.koopajr.abandon-shoot
        if (type == 115 && fighter_is(w, e, "koopajr", NULL)) {
            gravity_setup(w, e, GRAV_GRAVITY, ult_vl(w, e, "param_special_hi", "shoot_speed_y"));
            ult_ext(e)->en[ULT_KE_GRAVITY].accel[1] = 0.0F;
            ult_ext(e)->en[ULT_KE_CONTROL].speed[0] = ult_ext(e)->en[ULT_KE_CONTROL].speed[1] = 0.0F;   // (from the floor the control energy keeps the dash's -0.579; the game's is 0)
            ult_energy_enable(e, ULT_KE_GRAVITY, true);
        }
        if (type == 116 && fighter_is(w, e, "koopajr", NULL)) {
            UltExt *kx = ult_ext(e);
            gravity_setup(w, e, GRAV_GRAVITY, c[1]);
            kx->en[ULT_KE_GRAVITY].accel[1] = -ult_fp(w, e, "air_accel_y") * ult_vl(w, e, "param_special_hi", "fall_air_accel_y_mul");
            kx->en[ULT_KE_GRAVITY].stable[1] = ult_fp(w, e, "air_speed_y_stable") * ult_vl(w, e, "param_special_hi", "fall_air_speed_y_stable_mul");
            ult_energy_enable(e, ULT_KE_GRAVITY, true);
        }
        // the Clown Kart Dash in the air (SPECIAL_S; sp_koopajr_air 587 .. 653, claim ult.koopajr.kart-air): the wind-up (103) backs away at back_speed_x_air with the gravity energy held at -back_speed_y_air;
        // the dash (105) goes at dash_speed_x_air along the facing braking by dash_brake_air, up at dash_speed_y_air falling by dash_gravity; the hop off the floor (106) goes up at dash_hop_speed_y with
        // the carried x times dash_hop_speed_x_mul, falling by dash_gravity
        if (type == 103 && fighter_is(w, e, "koopajr", NULL)) {
            gravity_setup(w, e, GRAV_GRAVITY, -ult_vl(w, e, "param_special_s", "back_speed_y_air"));
            ult_ext(e)->en[ULT_KE_GRAVITY].accel[1] = 0.0F;
            stop_setup(w, e, STOP_AIR, -(f32)e->posture.facing * ult_vl(w, e, "param_special_s", "back_speed_x_air"));
            ult_ext(e)->en[ULT_KE_STOP].brake[0] = 0.0F;
            ult_energy_enable(e, ULT_KE_GRAVITY, true);
            ult_energy_enable(e, ULT_KE_STOP, true);
        }
        if ((type == 105 || type == 106) && fighter_is(w, e, "koopajr", NULL)) {
            UltExt *kx = ult_ext(e);
            gravity_setup(w, e, GRAV_GRAVITY, ult_vl(w, e, "param_special_s", type == 105 ? "dash_speed_y_air" : "dash_hop_speed_y"));
            kx->en[ULT_KE_GRAVITY].accel[1] = -ult_vl(w, e, "param_special_s", "dash_gravity");
            kx->en[ULT_KE_GRAVITY].stable[1] = ult_vl(w, e, "param_special_s", "dash_limit_gravity");
            stop_setup(w, e, STOP_AIR, type == 105 ? (f32)e->posture.facing * ult_vl(w, e, "param_special_s", "dash_speed_x_air") : c[0] * ult_vl(w, e, "param_special_s", "dash_hop_speed_x_mul"));
            kx->en[ULT_KE_STOP].brake[0] = ult_vl(w, e, "param_special_s", "dash_brake_air");
            ult_energy_enable(e, ULT_KE_GRAVITY, true);
            ult_energy_enable(e, ULT_KE_STOP, true);
        }
        // Mecha Koopa's hop (SPECIAL_LW, 118): the gravity energy up at speed_y_add (0.5) less, in the air, the fall speed air_speed_y_stable (1.65) times speed_y_mul_air (0.25): 0.5 - 0.4125 = 0.0875 whatever the carried y, sp_koopajr_airdwn 379), falling
        // by the air accel; the stop energy keeps the carried x with the air brake. The slide after it (117): the stop energy alone, braking by ground_brake (twice past walk_speed_max, as
        // GROUND_STOP: 0.17 a tick); claim ult.koopajr.mecha-hop
        if (type == 118 && fighter_is(w, e, "koopajr", NULL)) {
            gravity_setup(w, e, GRAV_GRAVITY, (!ult_cext(e)->air_start ? 0.0F : -ult_fp(w, e, "air_speed_y_stable") * ult_vl(w, e, "param_special_lw", "speed_y_mul_air")) + ult_vl(w, e, "param_special_lw", "speed_y_add"));
            stop_setup(w, e, STOP_AIR, c[0]);
            ult_energy_enable(e, ULT_KE_GRAVITY, true);
            ult_energy_enable(e, ULT_KE_STOP, true);
        }
        if (type == 117 && fighter_is(w, e, "koopajr", NULL)) {
            stop_setup(w, e, STOP_GROUND, c[0]);
            if (sm_absf(c[0]) > ult_fp(w, e, "walk_speed_max")) ult_ext(e)->en[ULT_KE_STOP].brake[0] *= ult_cp(w, e, "stop_over_speed_brake_mul");
            ult_energy_enable(e, ULT_KE_STOP, true);
        }
        // the Clown Cannon in the air (SPECIAL_N, 101): the gravity energy at the carried y times speed_y_mul plus speed_y_add (-0.415 x 0.8 + 0.7 = 0.368, sp_koopajr_air 367), the stop energy at the carried
        // x times speed_x_mul (the stop energy's own speed, as 113 / 114); claim ult.koopajr.cannon-air-start
        if (type == 101 && fighter_is(w, e, "koopajr", NULL)) {
            gravity_setup(w, e, GRAV_GRAVITY, c[1] * ult_vl(w, e, "param_special_n", "speed_y_mul") + ult_vl(w, e, "param_special_n", "speed_y_add"));
            stop_setup(w, e, STOP_AIR, c[0] * ult_vl(w, e, "param_special_n", "speed_x_mul"));
            ult_energy_enable(e, ULT_KE_GRAVITY, true);
            ult_energy_enable(e, ULT_KE_STOP, true);
        }
        // the Clown Cannon's start (SPECIAL_N, 100): the carried speed times param_special_n speed_x_mul (a dash's -1.141 -> -0.9128 = x 0.8 on the first tick, braking 0.085 after;
        // sp_koopajr_nhit 371; claim ult.koopajr.cannon-start-mul)
        if (type == 100 && fighter_is(w, e, "koopajr", NULL) && e->situation == SM_GROUND) ult_ext(e)->en[ULT_KE_STOP].speed[0] = c[0] * ult_vl(w, e, "param_special_n", "speed_x_mul");
        // Luma Shot's start on the floor (SPECIAL_N, 100): the carried speed times param_special_n start_speed_mul_x (a run's brake 1.30 -> 1.04, sp_rosetta_luma_hit 327; claim ult.rosetta.start-speed-mul)
        if (type == 100 && ult_cext(e)->status != 482 && fighter_is(w, e, "rosetta", NULL)) ult_ext(e)->en[ULT_KE_STOP].speed[0] = c[0] * ult_vl(w, e, "param_special_n", "start_speed_mul_x");
        // Luma Shot's start in the air (SPECIAL_AIR_N, 101): the stop energy at the carried x times start_speed_mul_x, the gravity energy at the carried y times start_speed_mul_y plus
        // start_air_speed_add_y (0.0928 x 0.7 + 0.7 = 0.765, sp_rosetta_luma_air 327; claim ult.rosetta.start-speed-mul)
        if (type == 101 && ult_cext(e)->status != 482 && fighter_is(w, e, "rosetta", NULL)) {
            gravity_setup(w, e, GRAV_GRAVITY, c[1] * ult_vl(w, e, "param_special_n", "start_speed_mul_y") + ult_vl(w, e, "param_special_n", "start_air_speed_add_y"));
            stop_setup(w, e, STOP_AIR, c[0] * ult_vl(w, e, "param_special_n", "start_speed_mul_x"));
            ult_energy_enable(e, ULT_KE_GRAVITY, true);
            ult_energy_enable(e, ULT_KE_STOP, true);
        }
        // Launch Star (SPECIAL_HI, claim ult.rosetta.launch-kinetic): the start on the floor (102) keeps the carried x times param_special_hi start_speed_mul_x on the control energy (no brake: -1.30 -> -0.858 for
        // the ten frames of the start, sp_rosetta_launch_hit 327); in the air (103) the gravity energy rises from the carried y and falls by start_gravity (0.5) a tick to the air's stable speed, the control energy
        // takes the carried x times the same factor (sp_rosetta_air 987); the flight (104) is the stop energy at jump_speed_{n,f,b} along the angle jump_angle (own_rosetta_update turns and slows it); the end (105) goes on from there
        if ((type == 102 || type == 103) && fighter_is(w, e, "rosetta", NULL)) {
            control_setup(w, e, CTRL_FALL_ADJUST_NO_CAP, c[0] * ult_vl(w, e, "param_special_hi", "start_speed_mul_x"), 0.0F);
            ult_ext(e)->en[ULT_KE_CONTROL].mul_x = ult_ext(e)->en[ULT_KE_CONTROL].add_x = 0.0F;   // (the stick does not steer the start: sp_rosetta_launch_fwd 331 holds -0.858)
            if (type == 102) ult_ext(e)->en[ULT_KE_CONTROL].brake[0] = 0.0F;
            ult_energy_enable(e, ULT_KE_CONTROL, true);
            if (type == 103) {
                gravity_setup(w, e, GRAV_GRAVITY, c[1]);
                ult_ext(e)->en[ULT_KE_GRAVITY].accel[1] = -ult_vl(w, e, "param_special_hi", "start_gravity");
                ult_energy_enable(e, ULT_KE_GRAVITY, true);
            }
        }
        if (type == 104 && fighter_is(w, e, "rosetta", NULL)) {
            UltEnergy *se;
            stop_setup(w, e, STOP_AIR, 0.0F);
            se = &ult_ext(e)->en[ULT_KE_STOP];
            se->brake[0] = se->brake[1] = 0.0F;
            se->limit[0] = se->limit[1] = -1.0F;   // (no cap: the forward flight passes the air speed limit, sp_rosetta_launch_fwd 348)
            own_rosetta_launch_start(w, e);
            ult_energy_enable(e, ULT_KE_STOP, true);
        }
        if (type == 105 && fighter_is(w, e, "rosetta", NULL)) {
            UltEnergy *se = &ult_ext(e)->en[ULT_KE_STOP];
            f32 vx = c[0], vy = c[1];   // (the carried sum: the flight's last step goes on)
            stop_setup(w, e, STOP_AIR, vx);
            se = &ult_ext(e)->en[ULT_KE_STOP];
            se->speed[1] = vy;
            se->limit[0] = se->limit[1] = -1.0F;
            se->brake[0] = ult_vl(w, e, "param_special_hi", "end_brake");
            se->brake[1] = 0.0F;
            se->accel[1] = -ult_fp(w, e, "air_accel_y") * ult_vl(w, e, "param_special_hi", "end_accel_y_mul");
            se->keep_accel = 1;
            ult_energy_enable(e, ULT_KE_STOP, true);
        }
        // Gravitational Pull in the air (SPECIAL_AIR_LW, 106): the stop energy at the carried x times param_special_lw start_speed_mul_x (braking by the air brake), the gravity energy at the carried y
        // times start_speed_mul_y falling by its gravity param (0.0928 x 0.5 = 0.0464, then -0.03 a tick: sp_rosetta_grav_air 327; claim ult.rosetta.start-speed-mul)
        if (type == 106 && fighter_is(w, e, "rosetta", NULL)) {
            gravity_setup(w, e, GRAV_GRAVITY, c[1] * ult_vl(w, e, "param_special_lw", "start_speed_mul_y"));
            ult_ext(e)->en[ULT_KE_GRAVITY].accel[1] = -ult_vl(w, e, "param_special_lw", "gravity");
            stop_setup(w, e, STOP_AIR, c[0] * ult_vl(w, e, "param_special_lw", "start_speed_mul_x"));
            ult_energy_enable(e, ULT_KE_GRAVITY, true);
            ult_energy_enable(e, ULT_KE_STOP, true);
        }
        // the Clown Car's ground dash (SPECIAL_S_DASH, 104): the stop energy at dash_speed_ground along the facing, braking by dash_brake_ground (2.8, 2.795 ...: sp_koopajr_ground 500 ..; claim ult.koopajr.dash-speed)
        if (type == 104 && fighter_is(w, e, "koopajr", NULL)) {
            // (landed out of the air dash, mid-status: the carried speed goes on, -1.99 braking 0.005, sp_koopajr_air 654; claim ult.koopajr.kart-air)
            ult_ext(e)->en[ULT_KE_STOP].speed[0] = ult_cext(e)->status_frame > 0 ? c[0] : (f32)e->posture.facing * ult_vl(w, e, "param_special_s", "dash_speed_ground");
            ult_ext(e)->en[ULT_KE_STOP].brake[0] = ult_vl(w, e, "param_special_s", "dash_brake_ground");
        }
        // off the floor's end (SPECIAL_S_CLIFF_JUMP, 107): the dash speed times dash_cliff_jump_speed_x_mul on the stop energy, braking by dash_brake_air, and up at dash_cliff_jump_speed_y falling by
        // dash_gravity to dash_limit_gravity (-2.032, +0.8 then -0.08 a tick: sp_koopajr_ground 552 ..; claim ult.koopajr.cliff-jump)
        if (type == 107 && fighter_is(w, e, "koopajr", NULL)) {
            UltExt *kx = ult_ext(e);
            f32 vx = c[0] * ult_vl(w, e, "param_special_s", "dash_cliff_jump_speed_x_mul");
            gravity_setup(w, e, GRAV_GRAVITY, ult_vl(w, e, "param_special_s", "dash_cliff_jump_speed_y"));
            kx->en[ULT_KE_GRAVITY].accel[1] = -ult_vl(w, e, "param_special_s", "dash_gravity");
            kx->en[ULT_KE_GRAVITY].stable[1] = ult_vl(w, e, "param_special_s", "dash_limit_gravity");
            stop_setup(w, e, STOP_AIR, vx);
            kx->en[ULT_KE_STOP].brake[0] = ult_vl(w, e, "param_special_s", "dash_brake_air");
            kx->en[ULT_KE_STOP].stable[0] = ult_param_hash(w, e, ult_hash40("param_special_s"), 0x15e07cdda3ull);   // (the air dash brakes down to this speed, 1.5 by an unlabelled param: sp_koopajr_ground 607)
            ult_energy_enable(e, ULT_KE_GRAVITY, true);
            ult_energy_enable(e, ULT_KE_STOP, true);
        }
        return true;
    }
    if ((fighter_is(w, e, "popo", NULL) || (type == 100 && fighter_is(w, e, "nana", NULL))) && own_popo(w, e, type, c)) return true;
    if (fighter_is(w, e, "peach", "daisy")) return own_peach(w, e, type, c);
    if (fighter_is(w, e, "luigi", NULL)) return own_luigi(w, e, type, c);
    // Dr. Mario's Dr. Tornado is Luigi's Cyclone: KT_MARIOD_SPECIAL_LW (100, the control energy alone) and KT_MARIOD_SPECIAL_AIR_LW (101, gravity and control, the fall at air_speed_y_stable;
    // sp_mariod_down_air 383: energy_enabled 758, sum -3.0 once, then -1.5; claim ult.mariod.tornado-energy)
    if (fighter_is(w, e, "mariod", NULL) && (type == 100 || type == 101)) return own_luigi(w, e, type == 100 ? 0x69 : 0x6A, c);
    if (fighter_is(w, e, "metaknight", NULL)) return own_metaknight(w, e, type, c);
    if (fighter_is(w, e, "bayonetta", NULL)) return own_bayonetta(w, e, type, c);
    if (fighter_is(w, e, "sheik", NULL)) return own_sheik(w, e, type, c);
    if (fighter_is(w, e, "gamewatch", NULL) && own_gamewatch(w, e, type, c)) return true;
    if (fighter_is(w, e, "rockman", NULL)) return own_rockman(w, e, type, c);
    if (fighter_is(w, e, "sonic", NULL)) return own_sonic(w, e, type, c);
    if (fighter_is(w, e, "yoshi", NULL)) return own_yoshi(w, e, type, c);
    if (fighter_is(w, e, "captain", NULL)) return own_captain(w, e, type, c);
    if (fighter_is(w, e, "pzenigame", NULL)) return own_pzenigame(w, e, type, c);
    if (fighter_is(w, e, "palutena", NULL) && own_palutena(w, e, type, c)) return true;
    if (fighter_is(w, e, "robot", NULL)) return own_robot(w, e, type, c);
    if (fighter_is(w, e, "ness", NULL)) return own_ness(w, e, type, c);
    if (fighter_is(w, e, "link", NULL)) return own_link(w, e, type, c);
    if (fighter_is(w, e, "lucas", NULL)) return own_lucas(w, e, type, c);
    if (fighter_is(w, e, "reflet", NULL)) return own_reflet(w, e, type, c);
    if (fighter_is(w, e, "zelda", NULL)) return own_zelda(w, e, type, c);
    return false;
}

// Luigi's Cyclone (type 0x6A) and Dr. Mario's Dr. Tornado (101) in the air
static bool cyclone_air(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    return (x->kinetic_type == 0x6A && fighter_is(w, e, "luigi", NULL)) || (x->kinetic_type == 101 && fighter_is(w, e, "mariod", NULL));
}

// Luigi's Cyclone rises by buoyancy on each B: the status's exec sets the work float RISE_Y (0x1000008) to param_special_lw buoyancy in the tick of the press; the gravity energy's speed gains it, up to
// buoyancy_max, and the fall accelerates by air_accel_y again from then (0.567 = 0.65 - 0.083 on the first tick, 0.719 on the second press, capped at 0.85 before the accel: sp_luigi_cyclone_air
// 393 .. 412; claim ult.luigi.cyclone-rise). Called by WorkModule::set_float
void ult_luigi_rise(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    f32 rise = 0.0F;
    if (!cyclone_air(w, e) || !ult_wk_get_float(x, 0x1000008u, &rise) || rise <= 0.0F) return;
    UltEnergy *g = &x->en[ULT_KE_GRAVITY];
    g->speed[1] += rise;
    f32 mx = ult_vl(w, e, "param_special_lw", "buoyancy_max");
    if (g->speed[1] > mx) g->speed[1] = mx;
    g->accel[1] = -ult_fp(w, e, "air_accel_y");
    if (x->air_floor_tick == w->tick + 1u) x->en[ULT_KE_CONTROL].speed[1] = g->speed[1] + g->accel[1];   // (lifted off the floor: the control energy shows the same y once, sum 1.134 = 2 x 0.567)
}

// The per-frame part of the types that change a brake or an acceleration as they go (called before the energies step).
// Rosalina's Launch Star flight (SPECIAL_HI_JUMP, kinetic type 104; claim ult.rosetta.launch-kinetic): the stop energy starts at jump_speed_n (_f / _b by the stick along the facing) at jump_angle
// degrees above the facing's horizontal; each later frame n the speed drops by jump_decel and the direction turns down by min(jump_rot_speed + jump_rot_accel x n, jump_rot_limit) degrees
// (sp_rosetta_launch_hit 337 .. 354: 2.9 at 75, then 74.7, 74.3, 73.8 .. 1 degree a frame)
static void own_rosetta_launch_start(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    f32 lr = (f32)e->posture.facing, sx = x->pad.stick[0] * lr, sp, ang, sn, cs;
    f32 thr = ult_vl(w, e, "param_special_hi", "stick_lr_threshold");
    if (sx > -thr && sx < thr) sx = 0.0F;   // (inside the threshold the stick counts as centred; the vertical stick is not read: sp_rosetta_launch_up / _down equal the neutral)
    sx = sx > 1.0F ? 1.0F : sx < -1.0F ? -1.0F : sx;
    sp = sx > 0.0F ? ult_vl(w, e, "param_special_hi", "jump_speed_f") : sx < 0.0F ? ult_vl(w, e, "param_special_hi", "jump_speed_b") : ult_vl(w, e, "param_special_hi", "jump_speed_n");
    ang = ult_vl(w, e, "param_special_hi", "jump_angle") - ult_vl(w, e, "param_special_hi", "jump_stick_angle") * sx;   // (from the facing: 75 neutral, 40 forward, 110 back)
    ult_sincos(ang * (ULT_PI / 180.0F), &sn, &cs);
    x->en[ULT_KE_STOP].speed[0] = lr * cs * sp;
    x->en[ULT_KE_STOP].speed[1] = sn * sp;
}

static void own_rosetta_update(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    UltEnergy *se = &x->en[ULT_KE_STOP];
    s32 n = (s32)x->status_frame;
    if (x->kinetic_type != 104 || n < 1) return;
    f32 lr = (f32)e->posture.facing, vx = se->speed[0] * lr, vy = se->speed[1], sp = sm_sqrtf(vx * vx + vy * vy), d, sn, cs;
    d = ult_vl(w, e, "param_special_hi", "jump_rot_speed") + ult_vl(w, e, "param_special_hi", "jump_rot_accel") * (f32)n;
    if (d > ult_vl(w, e, "param_special_hi", "jump_rot_limit")) d = ult_vl(w, e, "param_special_hi", "jump_rot_limit");
    ult_sincos(d * (ULT_PI / 180.0F), &sn, &cs);
    f32 nx = vx * cs + vy * sn, ny = vy * cs - vx * sn, k = sp > 0.0F ? (sp - ult_vl(w, e, "param_special_hi", "jump_decel")) / sp : 1.0F;
    se->speed[0] = nx * k * lr;
    se->speed[1] = ny * k;
}

static void own_update(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    // Sephiroth's Wing (SPECIAL_HI_RUSH, 0x1EA; AIR_BRAKE): the stop energy keeps the rush speed for rush_brake_frame ticks, then brakes along its direction by rush_brake
    // (sp_edge_ground: 13.5, 13.5, 11.78 ...; the brake is the game's, no native sets it: claim ult.edge.wing-brake)
    if (x->kinetic_type == 14 && x->status == 0x1EA && fighter_is(w, e, "edge", NULL) && (s32)x->status_frame >= (s32)ult_vl(w, e, "param_special_hi", "rush_brake_frame")) {
        UltEnergy *st = &x->en[ULT_KE_STOP];
        f32 vx = st->speed[0], vy = st->speed[1], len = sm_sqrtf(vx * vx + vy * vy);
        if (len > 0.0F) {
            f32 b = ult_vl(w, e, "param_special_hi", "rush_brake");
            st->brake[0] = b * sm_absf(vx) / len;
            st->brake[1] = b * sm_absf(vy) / len;
        }
    }
    // the Cyclone's lift shows its y on the control energy for the one record, without moving by it (the place follows the gravity energy alone: sp_luigi_cyclone_mash 377, sum 1.134 = 2 x 0.567)
    f32 rise_y = 0.0F;
    if (cyclone_air(w, e) && x->en[ULT_KE_CONTROL].speed[1] != 0.0F && ult_wk_get_float(x, 0x1000008u, &rise_y) && rise_y > 0.0F) {
        UltEnergy *ce = &x->en[ULT_KE_CONTROL];
        ce->disp[0] = ce->speed[0];
        ce->disp[1] = ce->speed[1];
        ce->speed[1] = 0.0F;
        ce->has_disp = 3;
    }
    if (x->kinetic_type < 100) return;
    if (x->kinetic_type == 104 && fighter_is(w, e, "rosetta", NULL)) own_rosetta_update(w, e);
    if (x->kinetic_type == 102 && x->status == 490 && e->situation != SM_GROUND && fighter_is(w, e, "reflet", NULL)) {   // Robin's drain in the air: the gravity energy off for the first ten records, then falling (claim ult.reflet.nosferatu-air-capture)
        UltEnergy *g = &x->en[ULT_KE_GRAVITY];
        s32 f = (s32)x->status_frame;
        if (f >= 1 && f < 11) {
            g->speed[1] = 0.0F;
            ult_energy_enable(e, ULT_KE_GRAVITY, false);
        } else if (f == 11) {
            g->accel[1] = -ult_vl(w, e, "param_special_lw", "special_lw_air_catch_fall_accel");
            g->speed[1] = -g->accel[1];   // (the record of frame 11 shows the energy on at speed 0: the step of that record brings this +0.03 to 0, the first fall is frame 12's -0.03)
            g->stable[1] = g->limit[1] = ult_vl(w, e, "param_special_lw", "special_lw_air_catch_fall_max");
            ult_energy_enable(e, ULT_KE_GRAVITY, true);
        }
    }
    if (x->kinetic_type == 105 && fighter_is(w, e, "rosetta", NULL)) {   // the end's fall stops at the air's fall speed (-1.2, sp_rosetta_launch_fwd 391)
        UltEnergy *se = &x->en[ULT_KE_STOP];
        f32 a = -ult_fp(w, e, "air_accel_y") * ult_vl(w, e, "param_special_hi", "end_accel_y_mul"), m = -ult_fp(w, e, "air_speed_y_stable");
        if (se->speed[1] + a < m) a = m - se->speed[1];
        se->accel[1] = a;
    }
    // Abandon Ship's shoot (115): the gravity pulls from the frame after shoot_gravity_frame (3.0 kept for frames 0 .. 10, 2.9 at 11; sp_koopajr_uphit 382 .. 393)
    if (x->kinetic_type == 115 && fighter_is(w, e, "koopajr", NULL))
        x->en[ULT_KE_GRAVITY].accel[1] = (s32)x->status_frame > (s32)ult_vl(w, e, "param_special_hi", "shoot_gravity_frame") ? -ult_vl(w, e, "param_special_hi", "shoot_gravity") : 0.0F;
    if (x->kinetic_type >= 0x6A && x->kinetic_type <= 0x6C && fighter_is(w, e, "sheik", NULL)) own_sheik_update(w, e);
    if (x->kinetic_type == 0x65 && fighter_is(w, e, "rockman", NULL))   // the squat: the coil lifts him on status frame 1 only
        x->en[ULT_KE_STOP].speed[1] = x->status_frame == 1 ? ult_vl(w, e, "param_rushcoil", "shoot_offset_y") : 0.0F;
    if (x->kinetic_type == 0x64 && fighter_is(w, e, "rockman", NULL) && (f32)x->status_frame >= ult_vl(w, e, "param_special_hi", "jump_accel_recover_frame"))
        x->en[ULT_KE_GRAVITY].accel[1] = -ult_fp(w, e, "air_accel_y");   // (the hook: the fighter's own gravity once the recover counter is spent)
    if (x->kinetic_type == 0x65 && x->status == 477 && fighter_is(w, e, "zelda", NULL) && e->situation != SM_GROUND && !on(x, ULT_KE_GRAVITY) && (s32)x->status_frame > (s32)ult_vl(w, e, "param_special_s", "stop_y")) {   // (the energy comes on one record before it falls: sp_zelda_air 558 shows 602 with the speed 0, 559 the first step)
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        x->en[ULT_KE_GRAVITY].accel[1] = 0.0F;
    }
    if (x->kinetic_type == 0x65 && x->status == 477 && fighter_is(w, e, "zelda", NULL) && e->situation != SM_GROUND && on(x, ULT_KE_GRAVITY) && (s32)x->status_frame > (s32)ult_vl(w, e, "param_special_s", "stop_y") + 1)
        x->en[ULT_KE_GRAVITY].accel[1] = -ult_vl(w, e, "param_special_s", "accel_y");
    if (x->kinetic_type == 0x64 && x->status == 476 && fighter_is(w, e, "lucas", NULL)) {   // the first stop_y_time - 1 frames after the first hold the gravity energy off (sp_lucas_air 328 .. 336)
        bool still = x->status_frame >= 1 && (s32)x->status_frame < (s32)ult_vl(w, e, "param_special_n", "stop_y_time");
        ult_energy_enable(e, ULT_KE_GRAVITY, !still);
        if (still) x->en[ULT_KE_GRAVITY].speed[1] = 0.0F;
    }
    if (x->kinetic_type == 0x69 && x->status == 479 && (fighter_is(w, e, "lucas", NULL) || fighter_is(w, e, "ness", NULL))) {   // SPECIAL_LW: the gravity energy off for the first stop_y_time frames (sp_lucas_air 767 .. 770)
        bool still = (s32)x->status_frame < (s32)ult_vl(w, e, "param_special_lw", "stop_y_time");
        ult_energy_enable(e, ULT_KE_GRAVITY, !still);
    }
    if (x->kinetic_type == 0x64 && fighter_is(w, e, "yoshi", NULL)) {
        // The Egg Roll on the ground (the type table's per-frame hook, main+0x12DFD00, run before the stop energy's step): the energy's accel, stable speed and limit are the
        // params x_acl (x the facing), x_spd_min, x_spd_max times a factor that follows the egg's angle (FLOAT_ANGLE 0x1000008, degrees) as a triangle wave: 1 at 0 and 180, speed_x_mul_on_side_angle
        // at 90 and 270. The brake (x_brake) is the stop energy's: past the stable speed the speed wears off by it, and a limit that shrinks cuts the speed down (the drops of
        // sp_yoshi_ground 541, 547 ...). ref: lua2cpp_yoshi SPECIAL_S_LOOP exec (the angle), claim ult.yoshi.roll-energy
        f32 ang = 0.0F, k = 1.0F;
        (void)ult_wk_get_float(x, 0x1000008u, &ang);
        f32 side = ult_vl(w, e, "param_special_s", "speed_x_mul_on_side_angle");
        if (ang >= 0.0F && ang < 90.0F) k = (side - 1.0F) * (ang / 90.0F) + 1.0F;
        else if (ang >= 90.0F && ang < 180.0F) k = side + (side - 1.0F) * ((ang - 90.0F) / -90.0F);
        else if (ang >= 180.0F && ang < 270.0F) k = (side - 1.0F) * ((ang - 180.0F) / 90.0F) + 1.0F;
        else if (ang >= 270.0F && ang < 360.0F) k = side + (side - 1.0F) * ((ang - 270.0F) / -90.0F);
        UltEnergy *se = &x->en[ULT_KE_STOP];
        se->accel[0] = ult_vl(w, e, "param_special_s", "x_acl") * (f32)e->posture.facing * k;
        se->stable[0] = ult_vl(w, e, "param_special_s", "x_spd_min") * k;
        se->limit[0] = ult_vl(w, e, "param_special_s", "x_spd_max") * k;
        se->brake[0] = ult_vl(w, e, "param_special_s", "x_brake");
        se->keep_accel = 1;
    }
    if (x->kinetic_type == 0x67 && x->status == 487 && fighter_is(w, e, "sonic", NULL) && (f32)x->status_frame >= ult_vl(w, e, "param_special_n", "special_n_hit_accel_y_mul_frame") + 1.0F)   // (the stop's first stopped step is the first of the frames)
        x->en[ULT_KE_GRAVITY].accel[1] = -ult_fp(w, e, "air_accel_y");   // (the hit's stronger gravity ends after its frames)
    if (x->kinetic_type == 0x68 && x->status == 482 && x->status_frame >= 1 && fighter_is(w, e, "sonic", NULL)) ult_sonic_homing_tick(w, e);   // (the aimed dash's heading, 50h)
    if (x->kinetic_type == 0x65 && fighter_is(w, e, "sonic", NULL) && (s32)x->status_frame >= (s32)ult_vl(w, e, "param_special_n", "special_n_fail_brake_start_frame")) {
        x->en[ULT_KE_STOP].brake[0] = ult_vl(w, e, "param_special_n", "special_n_fail_x_brake");
        x->en[ULT_KE_STOP].brake[1] = ult_vl(w, e, "param_special_n", "special_n_fail_y_brake");
    }
    if ((x->kinetic_type == 0x64 || x->kinetic_type == 0x65) && x->status == 0x1E3 && fighter_is(w, e, "yoshi", NULL)) {   // the Egg Roll's boxes hit for attack_base1 + attack_base2 x the speed the roll had when the tick began (the C++ status sets the power; sp_yoshi_ground 512: 10.9 at 0.9; claim ult.yoshi.roll-power)
        f32 c[2];
        ult_sum_speed(e, c);
        f32 pw = ult_vl(w, e, "param_special_s", "attack_base1") + ult_vl(w, e, "param_special_s", "attack_base2") * sm_absf(c[0]);
        for (int i = 0; i < SM_HITBOXES; i++)
            if (e->hit.hb[i].state != SM_HB_OFF) e->hit.hb[i].damage = pw;
    }
    if (x->kinetic_type == 0x65 && x->status == 481 && fighter_is(w, e, "metaknight", NULL)) {
        // The Mach Tornado's button hop (C++; the lua only raises STATUS_SPECIAL_N_SPIN_FLAG_BUTTON_SPECIAL_ON 0x2100000D on a press and counts BUTTON_HOP_COUNT 0x11000009 up): once the count has reached
        // button_hop_speed_y_interval and the flag is up (the first tick both are), the gravity energy's speed gains button_hop_speed_y up to button_hop_limit_y and the count and the flag start over (sp_metaknight_tornado_tap
        // 357, 366, 378: 0.8, 1.2, 1.2 after the step; claim ult.metaknight.tornado-hop)
        bool f = false;
        s32 cnt = 0;
        (void)ult_wk_get_flag(x, 0x2100000Du, &f);
        (void)ult_wk_get_int(x, 0x11000009u, &cnt);
        if (f && cnt >= (s32)ult_vl(w, e, "param_special_n", "button_hop_speed_y_interval")) {
            UltEnergy *g = &x->en[ULT_KE_GRAVITY];
            f32 lim = ult_vl(w, e, "param_special_n", "button_hop_limit_y");
            g->speed[1] += ult_vl(w, e, "param_special_n", "button_hop_speed_y");
            if (g->speed[1] > lim) g->speed[1] = lim;
            (void)ult_wk_set_flag(x, 0x2100000Du, false);
            (void)ult_wk_set_int(x, 0x11000009u, 0);
        }
    }
    if (x->kinetic_type == 0x6C && x->status == 0x1EA && fighter_is(w, e, "sonic", NULL)) {   // the Spin Dash's floor dash: the brake rises to the clear-attack brake once the count is out (ult.sonic.spindash-speed)
        s32 left = 0;
        if (ult_wk_get_int(x, 0x11000007u, &left) && left < 0)
            x->en[ULT_KE_STOP].brake[0] = ult_vl(w, e, "param_special_s", "special_s_dash_clear_attack_brake");
        // the boxes hit for special_s_dash_attack_power_min .. _max as the speed climbs from special_s_dash_lw_speed_x_threshold to special_s_dash_limit_speed (sp_sonic_spindash_tap 350: 8.0642 at 2.5348;
        // the first record of the dash shows the script's 7.0)
        bool lwh = false;   // (a dash out of the Spin Charge, STATUS_SPECIAL_S_DASH_FLAG_SPECIAL_LW_HOLD: the same with param_special_lw's numbers, 1.8639 at 2.9826: sp_sonic_charge_short 314)
        (void)ult_wk_get_flag(x, 0x2100000Cu, &lwh);
        f32 lo = lwh ? ult_vl(w, e, "param_special_lw", "special_lw_dash_lw_speed_x_threshold") : ult_vl(w, e, "param_special_s", "special_s_dash_lw_speed_x_threshold"), hi = ult_vl(w, e, "param_special_s", "special_s_dash_limit_speed");
        f32 pmin = lwh ? ult_vl(w, e, "param_special_lw", "special_lw_dash_attack_power_min") : ult_vl(w, e, "param_special_s", "special_s_dash_attack_power_min");
        f32 pmax = lwh ? ult_vl(w, e, "param_special_lw", "special_lw_dash_attack_power_max") : ult_vl(w, e, "param_special_s", "special_s_dash_attack_power_max");
        f32 sp = sm_absf(x->en[ULT_KE_STOP].speed[0]) - x->en[ULT_KE_STOP].brake[0];   // (the speed the record will show after this tick's brake)
        f32 t = (sp - lo) / (hi - lo);
        t = t < 0.0F ? 0.0F : t > 1.0F ? 1.0F : t;
        for (int i = 0; i < SM_HITBOXES; i++)
            if (e->hit.hb[i].state != SM_HB_OFF) e->hit.hb[i].damage = pmin + (pmax - pmin) * t;
        // below special_s_dash_lw_speed_x_threshold the dash plays its slow motion special_s_dash_lw from its first frame (sp_sonic_spindash_tap 397: speed 1.7908 after 1.8028)
        if (sp < lo && x->motion != ult_motion_index(ult_char(w, e), ult_h40("special_s_dash_lw"))) ult_change_motion(w, e, ult_h40("special_s_dash_lw"), 0.0F, 1.0F);
        if (x->motion == ult_motion_index(ult_char(w, e), ult_h40("special_s_dash_lw"))) x->rate = 50.0F * sp / lo;   // (the slow motion plays at 50 x speed / threshold: 49.745 at 1.7908, sp_sonic_spindash_tap 397)
    }
    if (x->kinetic_type == 0x74 && fighter_is(w, e, "sonic", NULL)) {   // the Spring Jump's squat: the spring (an article made on frame 0) lifts him by its shoot_offset_y in one step on frame 1, a stop speed that is gone on frame 2 (claim ult.kinetic.sonic-spring)
        if (x->status_frame == 1) x->en[ULT_KE_STOP].speed[1] = ult_vl(w, e, "param_gimmickjump", "shoot_offset_y");
        else x->en[ULT_KE_STOP].speed[1] = 0.0F;
    }
    if (x->kinetic_type == 0x73 && fighter_is(w, e, "sonic", NULL) && (f32)x->status_frame >= ult_vl(w, e, "param_special_hi", "special_hi_jump_accel_recover_frame"))
        x->en[ULT_KE_GRAVITY].accel[1] = -ult_fp(w, e, "air_accel_y");
    if (x->kinetic_type == 0x64 && x->status == 0x1DC && fighter_is(w, e, "sonic", NULL) && x->status_frame >= 1)   // the Homing Attack's rise: the carried run speed shrinks by 0.78 a tick (ult.sonic.homing-carried-speed)
        x->en[ULT_KE_STOP].speed[0] *= ult_vl(w, e, "param_special_n", "0x233339e16c");
    if (fighter_is(w, e, "luigi", NULL) && x->kinetic_type == 0x66) {   // the missile's brake flag (set by the motion's script on its frame 24): the stop brakes by end_brake_x, the fall quickens to end_accel_y
        UltEnergy *g = &x->en[ULT_KE_GRAVITY];
        // (the flag the script set this tick acts from the next: the game's energies step before its scripts)
        if (x->own_f0) {
            g->accel[1] = -ult_vl(w, e, "param_special_s", "end_accel_y");
            x->en[ULT_KE_STOP].brake[0] = ult_vl(w, e, "param_special_s", "end_brake_x");
        }
        x->own_f0 = ult_sflag(x, 0x10);
    }
    if (x->kinetic_type == 101 && fighter_is(w, e, "kamui", NULL) && x->status == 0x1DD) {   // the lance's hop: the stick forward adds jump_accel_x_forward to the stop energy's speed, back adds _backward, to jump_speed_max_x
        f32 lr = (f32)e->posture.facing, sx = x->pad.stick[0] * lr, thr = ult_vl(w, e, "param_special_s", "jump_stick_x_threshold");
        UltEnergy *st = &x->en[ULT_KE_STOP];
        f32 add = sx > thr ? ult_vl(w, e, "param_special_s", "jump_accel_x_forward") : sx < -thr ? ult_vl(w, e, "param_special_s", "jump_accel_x_backward") : 0.0F;
        f32 v = st->speed[0] + lr * add, mx = ult_vl(w, e, "param_special_s", "jump_speed_max_x");
        st->speed[0] = v > mx ? mx : v < -mx ? -mx : v;
    }
    if (fighter_is(w, e, "peach", "daisy") && (x->kinetic_type == 0x69 || (x->kinetic_type == 0x6A && on(x, ULT_KE_GRAVITY)))) {
        UltEnergy *g = &x->en[ULT_KE_GRAVITY];
        g->accel[1] = g->speed[1] > 0.0F ? -ult_vl(w, e, "param_special_s", "special_s_jump_accel_y") : -ult_vl(w, e, "param_special_s", "special_s_jump_dec_accel_y");
    }
}

// ref: main+0x6CDC60 (the transactor: pre 0x6D25D0, the per-type switch 0x6CDD20 with its jump
// table at 0x44BE758, post 0x6D2820)
// A tech out of a tumble that still moves (the floor bounce's end, tech3_bounce_tech 445): the damage energy keeps a tenth of its speed and the reaction count is over at once (hitstun 0.0, damage
// (-0.0232, 0.068) of (-0.2324, 0.680)); claim ult.tech.damage-cut
static void passive_damage_cut(UltExt *x)
{
    x->en[ULT_KE_DAMAGE].speed[0] *= 0.1F;
    x->en[ULT_KE_DAMAGE].speed[1] *= 0.1F;
    x->en[ULT_KE_DAMAGE].has_disp = 0;
    x->reaction_frame = 0.0F;
}

void ult_change_kinetic(World *w, Entity *e, s32 type)
{
    UltExt *x = ult_ext(e);
    // pre: the carried speed, the jump's initial phase finished early outside Jump, every energy
    // off (UNIQ keeps them), damage / damage_no_stop / ground_movement on, control_no_stop kept
    if (x->grav_initial && x->status != UST_JUMP) gravity_end_initial(w, e);
    if (x->en[ULT_KE_CONTROL].reset == CTRL_MAC_UPPERCUT_FALL) x->en[ULT_KE_CONTROL].reset = CTRL_FALL_ADJUST;   // (the marker lasts to the next kinetic change)
    f32 c[2];
    ult_sum_speed(e, c);
    // an aerial's own motion (its Trans steps) is not carried into the landing: the game shows the landing's motion energy at rest on its first frame (hits_air_bair 404, 540: the position
    // moved by the last step, the energy reads 0)
    // (nor into an air attack taken at an air attack's cancel: AttackAir's status data has STATUS_ATTR_CLEAR_MOTION_ENERGY; Mario's neutral air out of his back air shows 0 x speed, aircancel_mario_luigi
    // 644; claim ult.attack-air.cancel-frame)
    // (nor the air jump's motion an aerial out of it went on with, JUMP_AERIAL_MOTION_2ND, into the FALL after it: Ness's neutral air ends inside the jump's layer and FALL starts at rest,
    // pt_djair_ness 428; claim ult.kinetic.jump-aerial-motion-2nd)
    if ((type == 16 || (type == 20 && (x->status == UST_ATTACK_AIR || x->kinetic_type == 84))) && x->prev_status == UST_ATTACK_AIR && on(x, ULT_KE_MOTION)) {
        const f32 *mv = ult_energy_shown(&x->en[ULT_KE_MOTION]);
        c[0] -= mv[0], c[1] -= mv[1];
    }
    // The Super Jump Punch's ground type (67) holds the dash's carried speed in its motion energy only for the step of the tick it is made in: Ganondorf's Dark Dive asks GROUND_STOP right
    // after it, in the same record, and the stop energy starts at rest (sp_ganon_dive 327: sum 0, the fighter stays where the step left it; claim ult.ganon.dive-ground-carry)
    if (x->kinetic_type == 67 && type != 67 && x->status_frame == 0 && fighter_is(w, e, "ganon", NULL)) c[0] = c[1] = 0.0F;
    // Wario's Corkscrew (SPECIAL_HI 478; the lua's init_settings asks UNIQ and no lua sets an energy): the game's kinetic type is GROUND_STOP (6) / AIR_STOP (11) with the carried x halved
    // (param_special_hi start_x_spd_mul) and the gravity speed lowered by start_y_spd_add; the gravity then climbs back by start_y_acl from the second frame (sp_wario_w42g_corkscrew_hit 327,
    // _air 343; claim ult.wario.corkscrew-start)
    if (type == 53 && x->status == 478 && x->status_frame == 0 && fighter_is(w, e, "wario", NULL)) {
        ult_change_kinetic(w, e, e->situation == SM_GROUND ? 6 : 11);
        x->en[ULT_KE_STOP].speed[0] *= ult_vl(w, e, "param_special_hi", "start_x_spd_mul");
        x->en[ULT_KE_GRAVITY].speed[1] += ult_vl(w, e, "param_special_hi", "start_y_spd_add");
        return;
    }
    // ... and its jump (SPECIAL_HI_JUMP 505, UNIQ in the lua) is MOTION_AIR_ANGLE (19), the clip's translation with the speed carried in
    if (type == 53 && x->status == 505 && x->status_frame == 0 && fighter_is(w, e, "wario", NULL)) {
        ult_change_kinetic(w, e, 19);
        return;
    }
    x->prev_kinetic = x->kinetic_type;
    x->kinetic_type = (u8)type;
    // Palutena's Warp (SPECIAL_HI_WARP, 0x1E1; UNIQ): the game's C++ lifts her into the air and moves her through the stop energy alone, at special_hi_wrap_speed_multi for special_hi_move_time
    // ticks (sp_palutena_ground 776: energy_enabled 8, stop (0, 3.5), air, one jump used). The direction is up (the only one recorded: the stick was neutral by then); claim ult.palutena.warp
    if (type == 53 && x->status == 0x1E1 && fighter_is(w, e, "palutena", NULL)) {
        ult_set_situation(w, e, SM_AIR);
        x->en_on = 1u << ULT_KE_STOP;
        stop_setup(w, e, STOP_AIR, 0.0F);
        x->en[ULT_KE_STOP].brake[0] = x->en[ULT_KE_STOP].brake[1] = 0.0F;
        x->en[ULT_KE_STOP].speed[1] = ult_vl(w, e, "param_special_hi", "special_hi_wrap_speed_multi");
        return;
    }
    // Lucario's Double Team APPEAR (490; UNIQ): the C++ moves him through the stop energy alone, in the air with no fall, at the appear distance over move_time a frame (28 / 8 = 3.5 from
    // the attacker's far side through him, sp_lucario_pt_counter 344 .. 380; the hit's stop slows it). The distance is the init's offset_dst_min + (offset_dst_max - min) x the stick past
    // 0.18 (the lua's reading; only the neutral stick is recorded); claim ult.lucario.double-team
    if (type == 53 && x->status == 490 && fighter_is(w, e, "lucario", NULL)) {
        ult_set_situation(w, e, SM_AIR);
        ult_energy_enable(e, ULT_KE_STOP, true);   // (the common energies stay as SPLIT had them: energy_enabled 760 through)
        stop_setup(w, e, STOP_AIR, 0.0F);
        x->en[ULT_KE_STOP].brake[0] = x->en[ULT_KE_STOP].brake[1] = 0.0F;
        x->en[ULT_KE_STOP].limit[0] = x->en[ULT_KE_STOP].limit[1] = -1.0F;
        f32 st = sm_absf(x->pad.stick[0]), k = st > 0.18F ? (st > 1.0F ? 1.0F : st) : 0.0F;
        f32 dmin = ult_vl(w, e, "param_special_lw", "offset_dst_min"), dmax = ult_vl(w, e, "param_special_lw", "offset_dst_max"), mt = ult_vl(w, e, "param_special_lw", "move_time");
        // (toward the attacker from his far side: the init turns him after this, so the side is read off SPLIT_ATTACKER_POS_X, 0x1000009)
        f32 ax = e->posture.pos.x;
        (void)ult_wk_get_float(x, 0x01000009u, &ax);
        f32 lr = e->posture.pos.x > ax ? 1.0F : e->posture.pos.x < ax ? -1.0F : (f32)e->posture.facing;
        x->en[ULT_KE_STOP].speed[0] = lr * (dmin + (dmax - dmin) * k) / (mt > 0.0F ? mt : 1.0F);
        x->en[ULT_KE_STOP].speed[1] = 0.0F;
        return;
    }
    // Mewtwo's Teleport (SPECIAL_HI_2, 486; UNIQ): the C++ lifts him into the air and moves him through the stop energy alone, at wrap_speed_add + wrap_speed_multi (9.0) in the stick's
    // direction (up when the stick is under wrap_stick) for move_time ticks (sp_mewtwo_ground 774 .. 779: energy_enabled 8, stop (0, 9)). Only the neutral stick is recorded: a tilted one
    // goes the normalised stick the same distance (unverified); claim ult.mewtwo.teleport
    if (type == 53 && x->status == 486 && fighter_is(w, e, "mewtwo", NULL)) {
        ult_set_situation(w, e, SM_AIR);
        x->en_on = 1u << ULT_KE_STOP;
        stop_setup(w, e, STOP_AIR, 0.0F);
        x->en[ULT_KE_STOP].brake[0] = x->en[ULT_KE_STOP].brake[1] = 0.0F;
        f32 sx = x->pad.stick[0], sy = x->pad.stick[1], m2 = sx * sx + sy * sy, ws = ult_vl(w, e, "param_special_hi", "wrap_stick");
        f32 dx = 0.0F, dy = 1.0F;
        if (m2 >= ws * ws && m2 > 0.0F) {
            f32 inv = 1.0F / sm_sqrtf(m2);
            dx = sx * inv, dy = sy * inv;
        }
        f32 sp = ult_vl(w, e, "param_special_hi", "wrap_speed_add") + ult_vl(w, e, "param_special_hi", "wrap_speed_multi");
        x->en[ULT_KE_STOP].speed[0] = dx * sp * ult_vl(w, e, "param_special_hi", "speed_mul_x");
        x->en[ULT_KE_STOP].speed[1] = dy * sp * ult_vl(w, e, "param_special_hi", "speed_mul_y");
        // the aimed Teleport has no speed limit on x (the air stop's 2.5 would cut a 45 degree aim to 2.5: sp_mewtwo_air 1000 reads (6.364, 6.364)) and turns him to the aim's side (facing +1 at the first
        // record of the status for a stick to the right; claim ult.mewtwo.teleport-aim)
        x->en[ULT_KE_STOP].limit[0] = x->en[ULT_KE_STOP].limit[1] = -1.0F;
        if (dx > 0.0F) e->posture.facing = 1;
        else if (dx < 0.0F) e->posture.facing = -1;
        return;
    }
    // Little Mac's Jolting Haymaker hop (SPECIAL_S_JUMP, 488; UNIQ): the lua only reads special_s_jump_y_speed_ (1.4 from the floor, special_s_jump_y_speed_air_ 1.5 in the air) and never applies it; the game's
    // gravity energy is on from the first record with that speed and falls by air_accel_y (sp_littlemac_side_hit 319: gravity (0, 1.4), energy_enabled 762, then 1.31); claim ult.littlemac.haymaker-hop
    if (type == 53 && x->status == 488 && fighter_is(w, e, "littlemac", NULL)) {
        f32 vy = ult_vl(w, e, "param_special_s", e->situation == SM_GROUND ? "special_s_jump_y_speed_" : "special_s_jump_y_speed_air_");
        gravity_setup(w, e, GRAV_GRAVITY, vy);
        x->en_on |= 1u << ULT_KE_GRAVITY;
    }
    // ... and the hop's end (SPECIAL_S_END 490, UNIQ) shows the control energy the air jump left (off, -1.208) as 0 from its first record (sp_littlemac_w42g_sideair_hit 367; claim ult.littlemac.haymaker-hop)
    if (type == 53 && x->status == 490 && x->status_frame == 0 && !on(x, ULT_KE_CONTROL) && fighter_is(w, e, "littlemac", NULL)) {
        x->en[ULT_KE_CONTROL].speed[0] = x->en[ULT_KE_CONTROL].speed[1] = 0.0F;
        x->en[ULT_KE_CONTROL].has_disp = 0;
    }
    // Kazuya's air Demon Slayer (479; UNIQ): the lua reads sum_speed_y(MAIN) in its main and gives the gravity energy sum x start_speed_y_mul_air + start_speed_y_add_air (0.75, 0.3); the game's
    // first record is -0.975 = -1.7 x 0.75 + 0.3, so the sum it read was the fall speed (air_speed_y_stable), as in the AIR_STOP statuses of case 11 (sp_demon_air 767; claim ult.demon.air-slayer-fall)
    // (Sephiroth's air Scintilla, 479, the same: -1.84 = -air_speed_y_stable on its first record, then the status limit 0.46, sp_edge_air 767; claim ult.edge.scintilla-air-fall)
    if (type == 53 && x->status == 479 && e->situation == SM_AIR && x->status_frame == 0 && x->en[ULT_KE_GRAVITY].speed[1] < 0.0F && (fighter_is(w, e, "demon", NULL) || fighter_is(w, e, "edge", NULL))) x->en[ULT_KE_GRAVITY].speed[1] = -ult_fp(w, e, "air_speed_y_stable");   // (only from a fall: the rise of a jump started at once carries on, sp_demon_w37_air623b 355: 0.8999767 = 0.75 x 0.79997 + 0.3)
    if (type == 53) {   // UNIQ: the status sets its energies itself; the common ones come on (the RESET flag is the old status's: Steve's cart ride, RIDE 54 -> DRIVE 53: damage, wind and jostle on; claim ult.kinetic.uniq-common)
        x->no_jostle = 0;
        x->en_on |= 1u << ULT_KE_DAMAGE | 1u << ULT_KE_DAMAGE_NO_STOP | 1u << ULT_KE_GROUND_MOVEMENT | 1u << ULT_KE_ENV_WIND | 1u << ULT_KE_JOSTLE;
        // an energy that is off when the change comes keeps no speed (the same post as the other types; the stop energy a status turned off with its speed still shown goes at the next status's
        // change: Chrom's Double-Edge Dance 477 -> 487, sp_chrom_hit 347; claim ult.kinetic.uniq-off-clears)
        if (x->status_frame == 0)
            for (int i = 0; i < ULT_KE_COUNT; i++)
                if (!on(x, i) && (i == ULT_KE_STOP || (i == ULT_KE_GRAVITY && e->situation == SM_GROUND)) && !(x->own_keep >> i & 1)) x->en[i].speed[0] = x->en[i].speed[1] = 0.0F, x->en[i].has_disp = 0;
        return;
    }
    if (type == 0x6C && x->status != 478 && fighter_is(w, e, "popo", NULL)) return;   // (the Belay's main (483) changes to the air start's type again and the game keeps the energies: sp_popo_hi_air 374)
    if ((type == 100 || type == 101) && x->status == 482 && x->prev_sit == (u8)e->situation && fighter_is(w, e, "rosetta", NULL)) return;   // (Luma Shot's SHOOT asks for the type the start status already holds: the game keeps the energies; claim ult.rosetta.start-speed-mul)
    u32 keep = x->en_on & (1u << ULT_KE_CONTROL_NO_STOP);
    x->en_on = keep | 1u << ULT_KE_DAMAGE | 1u << ULT_KE_DAMAGE_NO_STOP | 1u << ULT_KE_GROUND_MOVEMENT;
    x->no_jostle = 0;
    x->own_keep = 0;
    x->own_f0 = 0;
    x->en_susp = 0;
    bool own = type >= 100 && own_kinetic(w, e, type, c);
    if (own) {
    } else switch (type) {
    case 54:   // RESET: no damage push, and (status flag 0x21000004) no wind or jostle
        // a stop energy no status has set up yet (the match's first special) is the game's unlimited one: the zeroed struct would clamp every speed the lua gives it to 0 (Steve's
        // cart ride as the first special never moved him in x; claim ult.pickel.ride-first-stuck)
        if (x->en[ULT_KE_STOP].limit[0] == 0.0F && x->en[ULT_KE_STOP].limit[1] == 0.0F) x->en[ULT_KE_STOP].limit[0] = x->en[ULT_KE_STOP].limit[1] = -1.0F;
        ult_energy_enable(e, ULT_KE_DAMAGE, false);
        x->no_jostle = ult_kin_explicit ? 2 : 1;   // (2: the status asked for it in its init: its own jostle energy is off but it still pushes the other fighter; Donkey Kong's Spinning Kong, sp_donkey_uphit 342)
        break;
    case 16:   // MOTION
        motion_setup(w, e, MOT_GROUND_TRANS, c[0], c[1]);
        ult_energy_enable(e, ULT_KE_MOTION, true);
        break;
    case 81:   // PASSIVE_GROUND (0x51): the tech in place: the carried speed slides out on the ground (claim ult.kinetic.passive, unverified)
        passive_damage_cut(x);
        stop_setup(w, e, STOP_GROUND, c[0]);
        ult_energy_enable(e, ULT_KE_STOP, true);
        break;
    case 82:   // PASSIVE_GROUND_MOTION (0x52): the tech roll: the motion's energy
        passive_damage_cut(x);
        motion_setup(w, e, MOT_GROUND_TRANS, 0.0F, 0.0F);
        ult_energy_enable(e, ULT_KE_MOTION, true);
        break;
    case 15:   // MOTION_LOOP
        motion_setup(w, e, MOT_GROUND_TRANS_LOOP, c[0], c[1]);
        ult_energy_enable(e, ULT_KE_MOTION, true);
        break;
    case 55:   // RESET_NORMAL: every energy off (Ottotto), wind and jostle stay
        break;
    case 56:   // TURN
        control_setup(w, e, CTRL_TURN, c[0], 0.0F);
        ult_energy_enable(e, ULT_KE_CONTROL, true);
        break;
    case 29:   // DASH
    case 33:   // TURN_RUN: the same control energy, restarted at dash_speed along the old facing; the stick the other way brakes it by run_accel_mul + run_accel_add
        // a frame (hits_grab_pivot: -1.936, -1.78222; claim ult.kinetic.turn-run)
        control_setup(w, e, CTRL_DASH, c[0], 0.0F);
        // (a dash holds its speed for dash_speed_keep_frame frames; the turn doesn't: the first update of the status already brakes,
        // hits_grab_pivot 328 -1.78222; claim ult.kinetic.turn-run-no-keep)
        if (type == 33) x->en[ULT_KE_CONTROL].prev[0] = ult_cp(w, e, "dash_speed_keep_frame");
        ult_energy_enable(e, ULT_KE_CONTROL, true);
        break;
    case 94:   // DASH_BACK (0x5E, KT_DASH_BACK: Kazuya's DASH_BACK 489, the Ryu family's back dash): the control energy of the dash against the facing (reset type 22), claim ult.demon.dash-back-kinetic
        control_setup(w, e, CTRL_DASH_BACK, c[0], 0.0F);
        ult_energy_enable(e, ULT_KE_CONTROL, true);
        break;
    case 51: {   // CAPTURE_JUMP: the hop out of a held state (Nosferatu's release): gravity from the status's work float Y, a stop slide backwards at the float X braking by air_brake_x, no air control
                 // (sp_reflet_nosf_hit 437: gravity 2.0 falling by air_accel_y, stop -1.0 braking 0.015 for a fighter facing right; claim ult.reflet.nosferatu-jump)
        bool okx = false, oky = false;
        u32 ix = ult_lua_cval("FIGHTER_INSTANCE_WORK_ID_FLOAT_CAPTURE_JUMP_SPEED_X", &okx), iy = ult_lua_cval("FIGHTER_INSTANCE_WORK_ID_FLOAT_CAPTURE_JUMP_SPEED_Y", &oky);
        f32 jx = 0.0F, jy = 0.0F;
        if (okx) (void)ult_wk_get_float(x, ix, &jx);
        if (oky) (void)ult_wk_get_float(x, iy, &jy);
        gravity_setup(w, e, GRAV_GRAVITY, jy);
        stop_setup(w, e, STOP_AIR, -(f32)e->posture.facing * jx);
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        ult_energy_enable(e, ULT_KE_STOP, true);
        break;
    }
    case 50:   // CAPTURE_CUT: the broken-free fighter's slide (the status sets the stop energy's speed)
        stop_setup(w, e, STOP_GROUND, 0.0F);
        x->en[ULT_KE_STOP].brake[0] *= ult_cp(w, e, "capture_cut_brake_mul") * ult_cp(w, e, "stop_over_speed_brake_mul");   // (0.23 a frame for Fox: twice ground_brake; claim ult.grab.cut-slide)
        ult_energy_enable(e, ULT_KE_STOP, true);
        break;
    case 76:   // CATCH_DASH_PULL (0x4C): the grabber's dash speed carried, braking by ground_brake * catch_dash_brake_mul
        stop_setup(w, e, STOP_CATCH_DASH, c[0]);
        ult_energy_enable(e, ULT_KE_STOP, true);
        break;
    case 7: {  // RUN_STOP (ref: 0x6CDD98): the carried speed within ±dash_speed. (The first frame
        // shows the run's own last speed: its exec already braked with the stick released.)
        f32 d = ult_fp(w, e, "dash_speed");
        f32 v = c[0] > d ? d : c[0] < -d ? -d : c[0];
        stop_setup(w, e, STOP_RUN_BRAKE, v);
        ult_energy_enable(e, ULT_KE_STOP, true);
        break;
    }
    case 8: {  // MOTION_RUN_STOP (a smash that starts out of TURN_RUN, status_pre_AttackS4Start): the motion's steps and the run's carried speed sliding out under them, both as the types 16 and 7
               // (mv_pivot_mario 1194: stop 1.78222 braking 0.102 a tick, the motion's -0.9375 .. step along; claim ult.kinetic.motion-run-stop)
        motion_setup(w, e, MOT_GROUND_TRANS, 0.0F, 0.0F);
        ult_energy_enable(e, ULT_KE_MOTION, true);
        f32 d = ult_fp(w, e, "dash_speed");
        f32 v = c[0] > d ? d : c[0] < -d ? -d : c[0];
        stop_setup(w, e, STOP_RUN_BRAKE, v);
        ult_energy_enable(e, ULT_KE_STOP, true);
        break;
    }
    case 20: {   // MOTION_FALL
        // (a fall that came from the motion energy's Trans steps brakes down to the stable speed by air_brake_y, Zero Suit Samus's Flip Jump into FALL_SPECIAL, -2.7619 -2.5619 .. -1.7 against 1.7,
        // sp_szerosuit_air 1026; one that came from the stop energy keeps its speed, below; claim ult.kinetic.fall-keeps-speed)
        const f32 *mv = ult_energy_shown(&x->en[ULT_KE_MOTION]);
        bool grav_own = -mv[1] > ult_fp(w, e, "air_speed_y_stable") && sm_absf(c[1] - mv[1]) < 0.001F;
        // (a fall the previous status's own gravity energy carried past the cap, an air attack under the Jump art, brakes too: sp_shulk_artw258 770 .. 788, -2.014 -> -2.005 ..; claim ult.shulk.jump-art-fall-cap)
        bool grav_prev = sm_absf(x->en[ULT_KE_GRAVITY].speed[1] - c[1]) < 0.001F && x->prev_status == UST_ATTACK_AIR && ult_char(w, e)->base.kind == ULT_KIND_SHULK;
        // the fall that ends Wario's Corkscrew starts at end_y_spd down and end_x_spd forward (sp_wario_w42g_corkscrew_hit 383; claim ult.wario.corkscrew-start)
        const bool wario_end = x->prev_status == 505 && x->status_frame == 0 && fighter_is(w, e, "wario", NULL);
        gravity_setup(w, e, GRAV_GRAVITY, wario_end ? ult_vl(w, e, "param_special_hi", "end_y_spd") : c[1]);
        if (!grav_own && !grav_prev && -c[1] > x->en[ULT_KE_GRAVITY].stable[1] && x->prev_status != UST_DAMAGE_AIR) x->en[ULT_KE_GRAVITY].stable[1] = -c[1];   // (the fall that ends a DAMAGE_AIR brakes down to the stable speed by air_brake_y: sp_toonlink_air 1120, 1.5067 -> 1.4967 .. ; claim ult.kinetic.damage-fall-brake)   // (a fall already past the stable speed keeps it, with no brake: Palutena's Warp fall at 2.0 into FALL_SPECIAL, sp_palutena_ground 829; claim ult.kinetic.fall-keeps-speed)
        control_setup(w, e, CTRL_FALL_ADJUST, wario_end ? (f32)e->posture.facing * ult_vl(w, e, "param_special_hi", "end_x_spd") : c[0], 0.0F);
        if (x->prev_status == 493 && x->status_frame == 0 && fighter_is(w, e, "littlemac", NULL)) x->en[ULT_KE_CONTROL].reset = CTRL_MAC_UPPERCUT_FALL;   // (ult_control_update caps its steering at special_hi_fall_x_mul)
        motion_setup(w, e, MOT_AIR_TRANS, 0.0F, 0.0F);
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        ult_energy_enable(e, ULT_KE_CONTROL, true);
        ult_energy_enable(e, ULT_KE_MOTION, true);
        break;
    }
    case 1: {  // JUMP (ref: 0x6CE63C)
        f32 vx = ult_fp(w, e, "jump_speed_x_mul") * c[0] + ult_fp(w, e, "jump_speed_x") * x->pad.stick[0];
        f32 m = ult_fp(w, e, "jump_speed_x_max");
        if (vx > m) vx = m;
        if (vx < -m) vx = -m;
        bool from_fall = x->status == UST_FALL || (x->status == UST_JUMP && x->prev_status == UST_FALL);
        // (param_adjust's move point scales the launch of a jump out of Fall, push and speed: escape_ledge_mariod 785, 0.8628 on the push and on jump_speed_y's term; claim ult.adjust.fall-jump)
        if (from_fall) vx *= ult_char(w, e)->adjust_jump;
        control_setup(w, e, CTRL_FALL_ADJUST, vx, 0.0F);
        f32 g = ult_fp(w, e, "air_accel_y");
        if (x->status == UST_JUMP && x->prev_status == 0xB8) {   // the jump out of a tread jump (SW_INT_RESERVE_JUMP_FROM = FIGHTER_STATUS_JUMP_FROM_TREAD): the fighter's tread_jump_speed_y, no initial phase (claim ult.tread-jump.speed)
            // the full tread jump is tread_jump_speed_y_mul x the full hop's launch, the short one (the jump button let go during the stomp: RESERVE_JUMP_MINI) tread_mini_jump_speed_y_mul of that: Shulk 3.3949 / 2.3764,
            // Mario 3.3251 / 2.3272 (sp_tread_mario_hold / _h360), five fighters equal (claim ult.tread-jump.speed); the table's own jump height and gravity, not the Monado art's
            f32 full = ult_fp_raw(w, e, "tread_jump_speed_y_mul") * jump_speed_y(ult_fp_raw(w, e, "jump_y"), ult_fp_raw(w, e, "air_accel_y"));
            // (Hero under Speed Up: x speed_up_tread_*_mul_mul, claim ult.brave.speedup-tread)
            const bool mini = ult_sflag(x, ULT_SF_JUMP_MINI);
            full *= ult_brave_tread_mul(w, e, mini);
            gravity_setup(w, e, GRAV_GRAVITY, mini ? full * ult_fp_raw(w, e, "tread_mini_jump_speed_y_mul") : full);
        } else if (from_fall) {   // (the status code's pre runs once the status has changed)
            // the jump out of Fall's first frames (common status_Fall_Main): no initial phase, and
            // jump_speed_y_mul of the falling speed kept (the probe: Mario 2.5577 - 0.3 x 0.261, Fox
            // 4.1274 - 0.3 x 0.69; claim ult.jump.from-fall)
            gravity_setup(w, e, GRAV_GRAVITY, jump_speed_y(ult_fp(w, e, "jump_y"), g) * ult_char(w, e)->adjust_jump + ult_cp(w, e, "jump_speed_y_mul") * c[1]);
        } else if (x->status == UST_ATTACK_AIR && fighter_is(w, e, "simon", "richter")) {
            // the bounce of Simon's and Richter's down air that hit (game_attackairlw's exec: RESERVE_JUMP_MINI and KT_JUMP): the speed the stop holds is 2.4318 (the game shows 2.5168 on the
            // stop's first record and steps the gravity once more on the second: the shared first-stop-tick gap) where the short hop's mini_jump_y gives 1.62 and the full hop 3.64; the source
            // of the number is not found (fitted, sp_simon_m_air_d 468 .. 477 and its Richter twin; claim ult.simon.air-lw-bounce)
            gravity_setup(w, e, GRAV_GRAVITY, 2.5167856F);
        } else if (x->status >= UST_SPECIAL_N && fighter_is(w, e, "sonic", NULL)) {
            // a fighter's own status on the jump's type (Sonic's SPECIAL_S_HOLD_JUMP 489, the jump out of the Spin Dash's charge): the full hop's launch with the plain air gravity, no initial
            // phase (sp_sonic_spinjump_hold 321: 2.555, 2.465 ..., where the JUMP status's initial phase gave 7.896 falling by 1.233: the playtest's "odd gravity" and the too high jump; claim
            // ult.sonic.spin-jump). Only Sonic is recorded; no other fighter's status runs this type in the traces
            gravity_setup(w, e, GRAV_GRAVITY, jump_speed_y(ult_fp(w, e, "jump_y"), g));
        } else if (ult_sflag(x, ULT_SF_JUMP_MINI)) {   // a short hop (RESERVE_JUMP_MINI): no initial phase
            gravity_setup(w, e, GRAV_GRAVITY, jump_speed_y(ult_fp(w, e, "mini_jump_y"), launch_gravity(w, e)) * ult_char(w, e)->adjust_jump);
              // (param_adjust's move point: claim ult.adjust.points)
        } else {
            f32 vy;
            jump_initial_accel(w, e, &vy);
            // the jump Byleth's Sword of the Creator ends in (OVERTAKE's motion end asks S_JUMP): the launch speed without the initial phase, the plain air gravity from the first record (sp_master_uhit 395
            // .. 400: 2.6, 2.511, 2.422 ..; claim ult.master.sword-catch)
            gravity_setup(w, e, x->status == UST_JUMP && x->prev_status == 491 && fighter_is(w, e, "master", NULL) ? GRAV_GRAVITY : GRAV_JUMP_INITIAL, vy);
        }
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        ult_energy_enable(e, ULT_KE_CONTROL, true);
        break;
    }
    case 3:    // FLY (Pit's air jump: the same energies, sp_pit_air 961: energy_enabled 758)
    case 2: {  // JUMP_AERIAL (ref: 0x6CE77C)
        f32 g = launch_gravity(w, e);
        f32 vy = jump_speed_y(ult_fp(w, e, "jump_aerial_y"), g) * ult_edge_owa_jump_mul(w, e);   // (Sephiroth's extra jump with the wing: ult_edge_owa.c)
        if (type == 3) {   // (the flap's speed is the vl.prc table fly_speed_y [2, 1.8, 1.6] by the air jump's number; the 2.0 of the first is exact, the others not recorded; claim ult.pit.fly)
            static const char *const kIdx[3] = { "0x0", "0x1", "0x2" };
            s32 n = x->jump_count - 1;   // (the status's init counted this jump first)
            vy = ult_vl(w, e, "fly_speed_y", kIdx[n < 1 ? 0 : n > 3 ? 2 : n - 1]);
            // ref: main 0x6ce8d0: for FIGHTER_KIND_PLIZARDON (0x26) alone the table is a height (Charizard's [28, 18]): the speed is the jump's from that height under the
            // fighter's gravity; read as a speed it lifted him 28 units a tick off the top of the screen (fuzz plizardon seed 1, tick 7671; claim ult.plizardon.fly-height)
            if (fighter_is(w, e, "plizardon", NULL)) vy = jump_speed_y(vy, g);
        }
        gravity_setup(w, e, GRAV_GRAVITY, vy * ult_char(w, e)->adjust_jump);   // (param_adjust's move point: claim ult.adjust.points)
        control_setup(w, e, CTRL_FALL_ADJUST, ult_fp(w, e, "jump_aerial_speed_x_mul") * x->pad.stick[0] * ult_char(w, e)->adjust_jump, 0.0F);   // (the air jump's push scales with its launch: claim ult.adjust.points)
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        ult_energy_enable(e, ULT_KE_CONTROL, true);
        break;
    }
    case 21:   // MOTION_CLIFF_MOVE (the catch's move to the ledge): the motion energy alone, no damage push,
               // wind or jostle (the status places the fighter; ult_cliff.c)
        ult_energy_enable(e, ULT_KE_DAMAGE, false);
        x->no_jostle = 1;
        x->en[ULT_KE_JOSTLE].speed[0] = x->en[ULT_KE_JOSTLE].speed[1] = 0.0F;
        x->j_e40 = x->j_e60 = 0.0F;
        motion_setup(w, e, MOT_AIR_TRANS, c[0], c[1]);
        ult_energy_enable(e, ULT_KE_MOTION, true);
        break;
    case 22:   // MOTION_CLIFF, MOTION_CLIFF_GROUND: the motion's energy (the ledge statuses place the fighter)
    case 23:
        motion_setup(w, e, MOT_AIR_TRANS, 0.0F, 0.0F);
        ult_energy_enable(e, ULT_KE_MOTION, true);
        break;
    case 24: { // MOTION_CLIFF_ROBBED: pushed off (common status_CliffRobbed's add_speed), falling
        f32 lr = (f32)e->posture.facing;
        bool lua = ult_lua_common_has(w, e, UST_CLIFF_ROBBED) && ult_lua_owns(w, e, UST_CLIFF_ROBBED);   // (interpreted: the status's own add_speed gives the push; Steve's hand port, out of the interpreter's scope, gets it here)
        gravity_setup(w, e, GRAV_GRAVITY, lua ? 0.0F : ult_cp(w, e, "cliff_robbed_speed_y") * ult_fp(w, e, "air_accel_y"));
        control_setup(w, e, CTRL_FALL_ADJUST, lua ? 0.0F : -lr * ult_cp(w, e, "cliff_robbed_speed_x"), 0.0F);
        motion_setup(w, e, MOT_AIR_TRANS, 0.0F, 0.0F);
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        ult_energy_enable(e, ULT_KE_CONTROL, true);
        ult_energy_enable(e, ULT_KE_MOTION, true);
        break;
    }
    case 4: {  // JUMP_CLIFF: the ledge jump (cliff_jump_y, cliff_jump_x_speed forward)
        control_setup(w, e, CTRL_FALL_ADJUST, (f32)e->posture.facing * ult_fp(w, e, "cliff_jump_x_speed"), 0.0F);
        gravity_setup(w, e, GRAV_GRAVITY, jump_speed_y(ult_fp(w, e, "cliff_jump_y"), ult_fp(w, e, "air_accel_y")));
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        ult_energy_enable(e, ULT_KE_CONTROL, true);
        break;
    }
    case 34:   // DAMAGE_GROUND: the damage energy alone (its speed set by the damage)
        break;
    case 86:   // SLIP (the trip statuses, claim ult.hit.slip-kinetic; sp_wario_w42g_waft_air energy_enabled 753): the motion energy on the floor, nothing else of its own
        // (the speed the fighter had goes on, worn by ground_brake: Fox rolling at 1.873 into the banana slides on, 1.873, 1.758, 1.643 ..; sp_diddy_banana_trip 506; claim ult.diddy.banana-lie)
        motion_setup(w, e, MOT_GROUND_TRANS, ult_ext(e)->status == 134 ? ult_ext(e)->en[ULT_KE_MOTION].speed[0] : 0.0F, 0.0F);
        ult_energy_enable(e, ULT_KE_MOTION, true);
        break;
    case 35:   // DAMAGE_AIR
    case 36:   // DAMAGE_FLY: gravity from rest and the damage energy (its speed set by the damage)
        gravity_setup(w, e, GRAV_GRAVITY, 0.0F);
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        break;
    case 71:   // FALL_ICE (sub_ice_mtrans in the air; claim ult.trail.ice-freeze): gravity from rest at air_accel_y x damage_ice_fall_y_mul (0.7: Fox 0.161), the damage energy (its speed set by the status)
        gravity_setup(w, e, GRAV_GRAVITY, 0.0F);
        x->en[ULT_KE_GRAVITY].accel[1] = -ult_fp(w, e, "air_accel_y") * ult_cp(w, e, "damage_ice_fall_y_mul");
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        break;
    case 72:   // JUMP_ICE (ICE_JUMP, the hop out of the block): gravity up at the full hop's speed (jump_y) x ice_jump_speed_y_mul (0.9: Fox 3.7147), the normal pull after it
        gravity_setup(w, e, GRAV_GRAVITY, jump_speed_y(ult_fp(w, e, "jump_y"), ult_fp(w, e, "air_accel_y")) * ult_fp(w, e, "ice_jump_speed_y_mul"));
        control_setup(w, e, CTRL_FALL_ADJUST, 0.0F, 0.0F);
        ult_energy_enable(e, ULT_KE_DAMAGE, false);   // (energy_enabled 742: gravity and control, no damage energy)
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        ult_energy_enable(e, ULT_KE_CONTROL, true);
        break;
    case 37:   // DAMAGE_AIR_S_BREAK (the shield-break fly, sp_purin_rest_shield 674): the gravity energy alone, launched up like a jump that climbs shield_break_y (Fox 58: speed 5.2803, air_accel_y 0.23 a tick; claim ult.shield.break-fly)
        gravity_setup(w, e, GRAV_GRAVITY, jump_speed_y(ult_fp(w, e, "shield_break_y"), ult_fp(w, e, "air_accel_y")));
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        break;
    case 38:   // DAMAGE_AIR_REFLECT_LR (0x26), 39: _U (0x27), 88: _D (0x58): the tumble's bounce off a wall, a ceiling, the floor: as DAMAGE_FLY, the
    case 39:   // status sets the reflected speed (claim ult.kinetic.reflect, unverified)
        gravity_setup(w, e, GRAV_GRAVITY, 0.0F);
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        break;
    case 88:
        {   // ref: claim ult.hit.meteor-reflect (tech2_meteor90_base 413): the bounce off the floor (DAMAGE_FLY_REFLECT_D, 88) takes the damage energy's speed with y flipped and the gravity energy's
            // speed flipped, each times damage_fly_reflect_d_speed_mul (0.9: damage (-0.8717, -2.5519) -> (-0.7845, +2.2967), gravity -1.2776 -> +1.1498); the walls and the ceiling (38, 39)
            // are not recorded (no stage with walls) and keep the plain start
            f32 m = ult_cp(w, e, "damage_fly_reflect_d_speed_mul");
            f32 dx = x->en[ULT_KE_DAMAGE].speed[0], dy = x->en[ULT_KE_DAMAGE].speed[1], gy = x->en[ULT_KE_GRAVITY].speed[1];
            // (the crash of Steve's glide: the glide's whole speed was in the damage energy (its main copies it there); the vertical part is flipped into the gravity energy, which the
            // status's main scales by 0.6: the game shows gravity +1.14943 = 0.6 x 0.9 x 2.1286 and the damage energy (-1, 0), sp_pickel_steve_elytra 448; claim ult.pickel.glide-crash)
            if (x->prev_status == UST_PK_HI_GLIDING && ult_pickel_is(w, e)) {
                gy = dy;
                // the automatic stick drift of a hit stop (FighterStatusUniqProcessDamage_hit_stop_delay with hit_stop_delay_auto_mul 0.65): a stick held past hit_stop_delay_stick moves the fighter by it
                // at the crash (the stick (-1, -0.725) shifts x by -0.65, sp_pickel_steve_elytra 448; the status's main then puts y on the rhombus's down corner, so only x shows)
                f32 sx = x->pad.stick[0], sy = x->pad.stick[1];
                if (sm_sqrtf(sx * sx + sy * sy) > ult_cp(w, e, "hit_stop_delay_stick")) e->posture.pos.x += sx * ult_cp(w, e, "hit_stop_delay_auto_mul");
            }
            gravity_setup(w, e, GRAV_GRAVITY, -gy * m);
            x->en[ULT_KE_DAMAGE].speed[0] = dx * m;
            x->en[ULT_KE_DAMAGE].speed[1] = -dy * m;
            x->en[ULT_KE_DAMAGE].has_disp = x->en[ULT_KE_GRAVITY].has_disp = 0;   // (the record shows the reflected speeds, not the stepped ones with the speed-up)
        }
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        break;
    case 0:    // FALL: gravity and air control from the carried speed (the damage energy stays)
        gravity_setup(w, e, GRAV_GRAVITY, c[1]);
        // A special's main that asks KT_FALL out of the UNIQ its pre started with (Villager's Timber failure in the air, Olimar's Pikmin Order in the air) drops at the stable speed from its first
        // record, not by the fall's accelerating (sp_murabito_air 767: -1.32, sp_pikmin_air 767: -1.35 = air_speed_y_stable, against -0.2685 / -0.1141; claim ult.kinetic.fall-from-uniq)
        // Only a fighter that is no longer rising does (the carried speed less this record's gravity at or under 0): Isabelle's air Lloid Trap pressed at the jump's top (sp_shizue_down_air 351,
        // 0.047 -> -1.3) drops at once, pressed early in the jump (sp_shizue_pt1231 1673, 0.887) rises on and falls by the plain gravity to the stable speed (the playtest of 2026-12-31: "down B in
        // the air makes her fall faster than it should"). The rule's line is between the two recordings (claim ult.kinetic.fall-from-uniq)
        if (x->prev_kinetic == 53 && x->prev_sit == SM_AIR && ((x->status == 497 && fighter_is(w, e, "murabito", "shizue")) || (x->status == 479 && fighter_is(w, e, "pikmin", NULL)) || (x->status == 502 && fighter_is(w, e, "snake", NULL)) || (x->status == 526 && fighter_is(w, e, "shizue", NULL)))   // (Isabelle's air Lloid Trap, SPECIAL_LW_FAILURE 526)
            && c[1] - ult_fp(w, e, "air_accel_y") <= 0.0F)
            x->en[ULT_KE_GRAVITY].speed[1] = -ult_fp(w, e, "air_speed_y_stable");
        control_setup(w, e, CTRL_FALL_ADJUST, c[0], 0.0F);
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        ult_energy_enable(e, ULT_KE_CONTROL, true);
        break;
    case 91:   // DAMAGE_FALL: as MOTION_FALL
        gravity_setup(w, e, GRAV_GRAVITY, c[1]);
        control_setup(w, e, CTRL_FALL_ADJUST, c[0], 0.0F);
        motion_setup(w, e, MOT_AIR_TRANS, 0.0F, 0.0F);
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        ult_energy_enable(e, ULT_KE_CONTROL, true);
        ult_energy_enable(e, ULT_KE_MOTION, true);
        break;
    case 49:   // CAPTURE: held by a grabber (the stop energies carry the pull), no damage push
        ult_energy_enable(e, ULT_KE_DAMAGE, false);
        setup(e, ULT_KE_STOP, 0, 0.0F, 0.0F);
        setup(e, ULT_KE_STOP_NO_STOP, 0, 0.0F, 0.0F);
        ult_energy_enable(e, ULT_KE_STOP, true);
        ult_energy_enable(e, ULT_KE_STOP_NO_STOP, x->status != 0xFE);   // (Nosferatu's CATCHED_REFLET pulls by the stop energy alone, energy_enabled 744: sp_reflet_nosf_hit 357)
        break;
    case 78:   // REBOUND_STOP: the stop energy (its speed set by the status)
        break;
    case 6:    // GROUND_STOP (ref: 0x6CDD74): the stop energy GROUND from the carried speed
        stop_setup(w, e, STOP_GROUND, c[0]);
        // (Inkling's Roller walk: with the Roller out the stop energy brakes at twice ground_brake, stop_over_speed_brake_mul; the status sets the speed every frame and the fighter moves 0.204 less than
        // it, ground_brake 0.102, sp_inkling_roller 352 .. 400; Samus's cshot, the same change_kinetic, keeps 1 x: sp_samus_cshot; claim ult.kinetic.roller-stop-brake)
        if (ult_article_exists(w, e, ULT_INKLING_ARTICLE_ROLLER)) x->en[ULT_KE_STOP].brake[0] *= ult_cp(w, e, "stop_over_speed_brake_mul");
        // the same change from a speed past walk_speed_max brakes at twice as well (Incineroar's Alolan Whip end: 0.758 against 0.62 brakes 0.228 a tick, sp_gaogaen_ground 518 .. 521; claim ult.kinetic.stop-over-speed-change)
        else if (sm_absf(c[0]) > ult_fp(w, e, "walk_speed_max")) x->en[ULT_KE_STOP].brake[0] *= ult_cp(w, e, "stop_over_speed_brake_mul");
        ult_energy_enable(e, ULT_KE_STOP, true);
        break;
    case 9:    // KINETIC_TYPE 9 (Steve's glide, SPECIAL_HI_GLIDING): the gravity and stop energies on, the speeds kept as they are; the status sets the stop speed every frame (claim ult.kinetic.type-9)
        // the gravity energy keeps the speed it has (the status's main reads it, moves it into the stop energy and zeroes it)
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        ult_energy_enable(e, ULT_KE_STOP, true);
        // the stop energy's speed cut does not apply: the firework drives the glide to 3.39 (the status sets 3.387 and the game keeps it, sp_pickel_steve_elytra_ground 369; the limit
        // the air control left on it was 3.0); claim ult.pickel.glide-limit
        x->en[ULT_KE_STOP].limit[0] = x->en[ULT_KE_STOP].limit[1] = -1.0F;
        break;
    case 11:   // AIR_STOP (ref: 0x6CEBE4): gravity from the carried y, the stop energy AIR from the carried x
        gravity_setup(w, e, GRAV_GRAVITY, c[1]);
        stop_setup(w, e, STOP_AIR, c[0]);
        // FITTED (claim ult.dk.air-slap-fall): Donkey Kong's Hand Slap in the air (SPECIAL_LW) drops at his fall speed from its first record, without accelerating (-1.63 = air_speed_y_stable,
        // sp_donkey_air 767 .. 777); the status code sets nothing, so the game's AIR_STOP for his table does it; its table is not read
        // (King Dedede's Jet Hammer in the air, his status 479, falls the same way: -1.95 = air_speed_y_stable at once, sp_dedede_air 807 .. 814; claim ult.dedede.jet-air-fall)
        // (Cloud's Limit Break in the air, his status 479, falls the same way: -1.68 at once, sp_cloud_air 987 .. 1000; claim ult.cloud.limit-air-fall)
        // Ridley's Skewer in the air is the same (-1.78 = air_speed_y_stable from the first record, sp_ridley_airdwn 379 .. 385; claim ult.ridley.skewer-air-fall)
        // Only past the jump's apex: R.O.B.'s Gyro started while still rising (vy 0.514 carried, 0.424 after this tick's gravity) rises on under gravity to its apex and falls as
        // usual (sp_robot_w52f_gyro_air 331 .. 345); Wario's Waft started at 0.008 carried (-0.099 after the step) drops at once (sp_wario_w42g_waft_air 343). Claim ult.kinetic.air-stop-apex
        if (x->status_frame == 0 && !(fighter_is(w, e, "wolf", NULL) && c[1] > 0.0F) && c[1] + x->en[ULT_KE_GRAVITY].accel[1] <= 0.0F && ((x->status == UST_SPECIAL_LW && (fighter_is(w, e, "donkey", "wolf") || fighter_is(w, e, "ridley", "younglink") || fighter_is(w, e, "toonlink", "toonlink"))) || (x->status == 479 && (fighter_is(w, e, "dedede", "diddy") || fighter_is(w, e, "mario", "mario") || fighter_is(w, e, "cloud", "cloud") || fighter_is(w, e, "robot", "wario"))))) {   // (Wario's Waft in the air falls at air_speed_y_stable from the first record, sp_wario_w42g_waft_air 343; claim ult.wario.waft-air-fall)   // (R.O.B.'s Gyro in the air falls at his air_speed_y_stable (-1.6) from its first record, sp_robot_air 767; claim ult.robot.gyro-air-fall)
            x->en[ULT_KE_GRAVITY].speed[1] = -ult_fp(w, e, "air_speed_y_stable");
            x->en[ULT_KE_GRAVITY].accel[1] = 0.0F;
        }
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        ult_energy_enable(e, ULT_KE_STOP, true);
        break;
    case 14:   // AIR_BRAKE: the stop energy alone, carrying both components of the speed (the status sets its brake; gravity is off): Fox's Fire Fox and Sephiroth's
        // Wing leave the ground this way (sp_fox_ground, sp_edge_ground: energies on 760, the rush speed in vel.stop; claim ult.kinetic.air-brake)
        stop_setup(w, e, STOP_AIR, c[0]);
        x->en[ULT_KE_STOP].speed[1] = c[1];
        x->en[ULT_KE_STOP].limit[0] = x->en[ULT_KE_STOP].limit[1] = -1.0F;   // (no limit: the status sets its speed and the energy only brakes it; Kazuya's Demon Flip hit brakes 6.6 by 0.65 a tick past the air's 2.5, sp_demon_ground 498; claim ult.kinetic.air-brake)
        ult_energy_enable(e, ULT_KE_STOP, true);
        break;
    case 18:   // MOTION_AIR: the Trans bone's movement in the air (up as well as forward)
    case 19:   // MOTION_AIR_ANGLE (the angle is the status's own; the motion's translation)
        motion_setup(w, e, MOT_AIR_TRANS, c[0], c[1]);
        ult_energy_enable(e, ULT_KE_MOTION, true);
        break;
    case 12:   // AIR_STOP_X_NORMAL_MAX (0xC): as AIR_STOP (the x speed's cap is the status's own; claim ult.kinetic.more, unverified)
        gravity_setup(w, e, GRAV_GRAVITY, c[1]);
        stop_setup(w, e, STOP_AIR, c[0]);
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        ult_energy_enable(e, ULT_KE_STOP, true);
        break;
    case 28:   // MOTION_BIND and the Saving Damage status (50h, energy_enabled 753, claim ult.ryu.focus-crumple) share type 28 (0x1C; the bind status, KT_MOTION_BIND): the motion's energy alone, the damage ones as in every type (sp_mewtwo_disable_hit 342: energy_enabled 753; claim ult.mewtwo.disable-bind)
        motion_setup(w, e, e->situation == SM_GROUND ? MOT_GROUND_TRANS : MOT_AIR_TRANS, c[0], c[1]);
        ult_energy_enable(e, ULT_KE_MOTION, true);
        break;
    case 17:   // MOTION_IGNORE_NORMAL (0x11): the motion's energy alone, in the situation's form
        motion_setup(w, e, e->situation == SM_GROUND ? MOT_GROUND_TRANS : MOT_AIR_TRANS, c[0], c[1]);
        ult_energy_enable(e, ULT_KE_MOTION, true);
        break;
    case 103: case 104: case 105: case 106: case 107: case 108: case 109: case 110:
    case 111: case 112: case 113: case 114: case 115: case 116: case 117: case 118: case 119: case 120:   // more fighter-own types (0x67 ..: the move's own energies; the motion's energy here, claim ult.kinetic.fighter-own, unverified)
    case 102:  // the other fighter-own type (0x66: Kamui's dragon jump, Sheik's fire, Dedede's wait ...): the motion's energy
        motion_setup(w, e, e->situation == SM_GROUND ? MOT_GROUND_TRANS : MOT_AIR_TRANS, c[0], c[1]);
        ult_energy_enable(e, ULT_KE_MOTION, true);
        break;
    case 100:  // the fighter's own types (FIGHTER_KINETIC_TYPE_<FIGHTER>_*): Dr. Mario's Dr. Tornado (SPECIAL_LW), Wolf's Wolf Flash (SPECIAL_S_RUSH): the motion
        if (x->status == UST_SPECIAL_HI && e->situation == SM_AIR && fighter_is(w, e, "younglink", "toonlink") && ult_vl_has(w, e, "param_special_hi", "rslash_air_start_spd_y")) {
            // KT_LINK_SPECIAL_AIR_HI (the Spin Attack in the air): the gravity energy starts up at rslash_air_start_spd_y and falls by air_accel_y x rslash_air_gravity_y_mul a tick (sp_younglink_air
            // 987: 2.4, 2.352, ..); Toon Link's twin lua is the same, untraced. Claim ult.younglink.spin-air.
            gravity_setup(w, e, GRAV_GRAVITY, c[1]);
            x->en[ULT_KE_GRAVITY].speed[1] = ult_vl(w, e, "param_special_hi", "rslash_air_start_spd_y") * ult_vl(w, e, "param_special_hi", "rslash_air_init_spd_mul");
            x->en[ULT_KE_GRAVITY].accel[1] = -ult_fp(w, e, "air_accel_y") * ult_vl(w, e, "param_special_hi", "rslash_air_gravity_y_mul");
            control_setup(w, e, CTRL_FALL_ADJUST, c[0], 0.0F);   // (the carried x stays whole in the control energy, braking 0.004 a tick: sp_younglink_air2 591 .. 604)
            ult_energy_enable(e, ULT_KE_GRAVITY, true);
            ult_energy_enable(e, ULT_KE_CONTROL, true);
            break;
        }
        if (fighter_is(w, e, "wario", NULL)) {   // Wario's side special started in the air (SPECIAL_S_START after correct AIR): as AIR_STOP, the carried x into the stop energy (-0.12, braking by air_brake_x) and gravity going on (claim ult.wario.airstart-kinetic)
            gravity_setup(w, e, GRAV_GRAVITY, c[1]);
            stop_setup(w, e, STOP_AIR, c[0]);
            ult_energy_enable(e, ULT_KE_GRAVITY, true);
            ult_energy_enable(e, ULT_KE_STOP, true);
            break;
        }
        /* fallthrough */
    case 101:  // Dr. Mario's air Dr. Tornado
        motion_setup(w, e, type == 101 ? MOT_AIR_TRANS : MOT_GROUND_TRANS, c[0], c[1]);
        ult_energy_enable(e, ULT_KE_MOTION, true);
        break;
    case 68:   // SUPER_JUMP_PUNCH_AIR (the up special started in the air, before its Trans phase): the gravity energy falls on at param_special_hi air_accel_y a tick up to the air's stable speed, the
        // stop energy carries air_start_x_mul of the carried x speed and brakes by air_brake_x (Zero Suit Samus's Boost Kick, sp_szerosuit_air 767 .. 771: gravity -0.5564 -1.0564 -1.5564 -1.7, stop
        // 0.0636 less 0.008 a tick; claim ult.kinetic.super-jump-punch-air)
        gravity_setup(w, e, GRAV_GRAVITY, c[1]);
        // (Simon's and Richter's list names it accel_y_air: their air Uppercut falls on at 0.09 a tick, sp_simon_air 988 .. 992)
        // (Charizard's Fly names them accel_y and start_x_mul: sp_plizardon_air 988, gravity -0.7426 -1.2426 -1.52)
        x->en[ULT_KE_GRAVITY].accel[1] = -ult_vl(w, e, "param_special_hi", ult_vl_has(w, e, "param_special_hi", "air_accel_y") ? "air_accel_y" : ult_vl_has(w, e, "param_special_hi", "special_air_hi_accel_y") ? "special_air_hi_accel_y" : ult_vl_has(w, e, "param_special_hi", "accel_y_air") ? "accel_y_air" : "accel_y");   // (Mario's list: special_air_hi_accel_y 0.5, special_air_hi_start_x_mul 0.67; claim ult.mario.up-air-start)
        {   // (Simon's and Richter's list names the multiplier start_x_mul_air (0.5): the speed they carry out of a drifting jump is the game's -0.46 with no further factor, sp_simon_airhit_u 339; claim ult.simon.up-air-start)
            bool simon_names = ult_vl_has(w, e, "param_special_hi", "start_x_mul_air");
            stop_setup(w, e, STOP_AIR, c[0] * (simon_names ? 1.0F : ult_vl(w, e, "param_special_hi", ult_vl_has(w, e, "param_special_hi", "air_start_x_mul") ? "air_start_x_mul" : ult_vl_has(w, e, "param_special_hi", "special_air_hi_start_x_mul") ? "special_air_hi_start_x_mul" : "start_x_mul")));
        }
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        ult_energy_enable(e, ULT_KE_STOP, true);
        break;
    case 67:   // SUPER_JUMP_PUNCH (Mario's / Dr. Mario's up special, ground start): the Trans bone's movement, up as well as forward, from the carried speed
    case 69:   // SUPER_JUMP_PUNCH_AIR_TRANS
        if (type == 67 && x->status == 478 && fighter_is(w, e, "metaknight", NULL)) {   // Shuttle Loop out of a run: the motion energy starts at rest (sp_metaknight_shuttle_hit 379: 0, then the Trans step -1.7258; claim ult.metaknight.shuttle-carry)
            motion_setup(w, e, MOT_AIR_TRANS, 0.0F, 0.0F);
            ult_energy_enable(e, ULT_KE_MOTION, true);
            break;
        }
        motion_setup(w, e, MOT_AIR_TRANS, c[0], c[1]);
        ult_energy_enable(e, ULT_KE_MOTION, true);
        if (type == 69 && x->prev_kinetic == 68 && x->status_frame > 0) x->en[ULT_KE_MOTION].abs_first = 2;   // (the air start's Trans phase begins at the MOVE_TRANS flag: its first step is the Trans offset itself in both axes, Cloud's Climhazzard sp_cloud_air 776: -5.308 for -0.342; claim ult.kinetic.sjp-air-trans-origin)
        break;
    case 83:   // JUMP_AERIAL_MOTION (Mewtwo's air jumps, claim ult.mewtwo.air-jump): no gravity energy; the motion's Trans lifts him (air trans), the control energy carries the push of jump_aerial_speed_x_mul x stick
        motion_setup(w, e, MOT_AIR_TRANS, 0.0F, 0.0F);
        control_setup(w, e, CTRL_FALL_ADJUST, ult_fp(w, e, "jump_aerial_speed_x_mul") * x->pad.stick[0] * ult_char(w, e)->adjust_jump, 0.0F);
        ult_energy_enable(e, ULT_KE_MOTION, true);
        ult_energy_enable(e, ULT_KE_CONTROL, true);
        break;
    case 84:   // JUMP_AERIAL_MOTION_2ND (an aerial out of the air jump of case 83, claim ult.kinetic.jump-aerial-motion-2nd): the same energies, the motion's Trans read from the second layer
               // the jump left in AttackAir's init (ult_game.c); the control energy goes on with the drift it had. The aerial's main changes to FALL's type when the layer ends (is_end_2nd).
        motion_setup(w, e, MOT_AIR_TRANS, 0.0F, 0.0F);
        control_setup(w, e, CTRL_FALL_ADJUST, x->en[ULT_KE_CONTROL].speed[0], 0.0F);
        ult_energy_enable(e, ULT_KE_MOTION, true);
        ult_energy_enable(e, ULT_KE_CONTROL, true);
        break;
    case 85: {   // GUARD_ON: the motion's energy, as MOTION
        // the carried slide is limited to the fighter's guard_speed_limit: a shield out of a dash or a run starts at 1.3 for Mario, not his 1.76 (dash_shield_mario 491 / 651 / 814),
        // braking by ground_brake from there; claim ult.guard.on-speed-limit
        f32 sx = c[0];
        const f32 lim = ult_fp(w, e, "guard_speed_limit");
        if (lim > 0.0F) sx = sx > lim ? lim : sx < -lim ? -lim : sx;
        motion_setup(w, e, MOT_GROUND_TRANS, sx, c[1]);
        ult_energy_enable(e, ULT_KE_MOTION, true);
        break;
    }
    case 44:   // WALL_JUMP (0x2C; claim ult.wall.jump-kinetic): gravity from passive_wall_jump_y_speed, the control energy at passive_wall_jump_x_speed x wall_jump_x_speed_dec along the
               // facing (away from the wall) that stands still for wall_jump_disable_cont_frame (ult_wall_control_frozen): sp_gekkouga_cling_off 318 (-1.17, 2.7 - 0.18) .. 321, the stick from 322
        gravity_setup(w, e, GRAV_GRAVITY, ult_fp(w, e, "passive_wall_jump_y_speed"));
        control_setup(w, e, CTRL_FALL_ADJUST, (f32)e->posture.facing * ult_fp(w, e, "passive_wall_jump_x_speed") * ult_cp(w, e, "wall_jump_x_speed_dec"), 0.0F);
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        ult_energy_enable(e, ULT_KE_CONTROL, true);
        break;
    case 46: {   // DETACH_WALL_JUMP (0x2E; claim ult.wall.detach-kinetic): the air jump's gravity (jump_aerial_y), the control energy at air_speed_x_stable x detach_wall_jump_x_mul along the
                 // facing, away from the wall (sp_gekkouga_cling_jump 341: -0.62 = 1.239 x 0.5)
        gravity_setup(w, e, GRAV_GRAVITY, jump_speed_y(ult_fp(w, e, "jump_aerial_y"), launch_gravity(w, e)) * ult_char(w, e)->adjust_jump);
        control_setup(w, e, CTRL_FALL_ADJUST, (f32)e->posture.facing * ult_fp(w, e, "air_speed_x_stable") * ult_cp(w, e, "detach_wall_jump_x_mul"), 0.0F);
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        ult_energy_enable(e, ULT_KE_CONTROL, true);
        break;
    }
    case 45:   // DETACH_WALL (0x2D, the stick held away from the wall; not recorded: as DETACH_WALL_FALL)
    case 47:   // DETACH_WALL_FALL (0x2F; claim ult.wall.detach-kinetic): gravity from rest, the control energy at passive_wall_x_speed along the facing, away from the wall, braking by air_brake_x
               // (sp_gekkouga_cling_down 341: -0.5, -0.485, -0.470 ..)
        gravity_setup(w, e, GRAV_GRAVITY, 0.0F);
        control_setup(w, e, CTRL_FALL_ADJUST, (f32)e->posture.facing * ult_fp(w, e, "passive_wall_x_speed"), 0.0F);
        ult_energy_enable(e, ULT_KE_GRAVITY, true);
        ult_energy_enable(e, ULT_KE_CONTROL, true);
        break;
    default:
        if (sim_warn_once(w, ULT_WARN_KINETIC | (u32)type))
            fprintf(stderr, "ultimate: kinetic type %d not implemented\n", type);
        break;
    }
    // post: wind and jostle unless the RESET flag
    if (!x->no_jostle) {
        ult_energy_enable(e, ULT_KE_ENV_WIND, true);
        ult_energy_enable(e, ULT_KE_JOSTLE, true);
    }
    // an energy turned off (KineticEnergy::unable, vt+0xb8) keeps no speed
    for (int i = 0; i < ULT_KE_COUNT; i++)
        if (!on(x, i) && (i != ULT_KE_JOSTLE || x->no_jostle) && !(x->own_keep >> i & 1)) x->en[i].speed[0] = x->en[i].speed[1] = 0.0F, x->en[i].has_disp = 0;
    // (a kinetic type without the jostle energy: its pushed leftovers go with it; Charizard's Rock Smash out of a teeter pushed by Fox, sp_plizardon_away 621; claim ult.jostle.reset-clears)
    if (x->no_jostle) x->j_e40 = x->j_e60 = 0.0F;
}

// --- jostle (JostleManager, the jostle energy) -------------------------------------------------------------

static bool on_ledge(const UltExt *x) { return x->status >= UST_CLIFF_CATCH_MOVE && x->status <= UST_CLIFF_WAIT; }

static f32 e_zero_depth(const Entity *e) { return e->posture.pos.z; }   // (the depth it stands at: no step)

static f32 lerpf(f32 a, f32 b, f32 u) { return a + (b - a) * u; }

// The weight term of a pair (ref: main+0x476640): the other's jostle_weight against one's own, over
// jostle_weight_max - jostle_weight_min, between jostle_weight_mid_speed and _max_speed (heavier
// other) or _min_speed (lighter).
static f32 weight_term(World *w, Entity *self, f32 d)
{
    f32 range = ult_bo(w, self, "jostle_weight_max") - ult_bo(w, self, "jostle_weight_min");
    f32 mid = ult_bo(w, self, "jostle_weight_mid_speed");
    f32 u = range > 0.0F ? sm_absf(d) / range : 0.0F;
    if (u > 1.0F && ult_fp(w, self, "jostle_weight") > ult_bo(w, self, "jostle_weight_max")) return 0.0F;   // (Giga Bowser's jostle_weight is 250, past the table's 1 .. 10: his weight blend is 0, f = 1, the pushed speed of what he walks into is his speed x fac; claim ult.w53c.heavy-pair, which replaces the fitted -0.34 of ult.koopag.jostle-weight)
    return d >= 0.0F ? lerpf(mid, ult_bo(w, self, "jostle_weight_max_speed"), u)
                     : lerpf(mid, ult_bo(w, self, "jostle_weight_min_speed"), u);
}

// The depth a fighter in contact steps toward (ref: main+0x4761A0, the entry's z update; claim ult.jostle.depth-rule): +0.5 when
// the other stands at negative z, -0.5 when at positive z, and when level by the sign of its own push (>= 0: toward +z; no push at
// all, as in a ground / air pair above the weight band: toward +z, so two level fighters step up together, then both back down:
// the game's z flickers 0, 0.1, 0 ..). It steps 0.1 a frame; out of contact it returns to 0.
static f32 jostle_depth_target(f32 other_z, f32 own_push)
{
    if (other_z < -1e-5F) return 0.5F;
    if (other_z > 1e-5F) return -0.5F;
    return own_push >= 0.0F ? 0.5F : -0.5F;
}

// Steve's TNT as a body of the solve (claim ult.pickel.tnt-jostle, ult_pickel_obj.c pk_tnt_jostle_body): a fighter overlapping its box is pushed out of it by the energy's own part, as by a
// fighter that does not move; the TNT is pushed by nothing and brakes nobody. A fighter pushed by a fighter the other way too (between the two) is not pushed at all (sp_pickel_steve_tnt_jab
// 406 .. 424: Fox between the TNT and Steve stands still while Steve is pushed). A falling TNT pushes a grounded fighter as the airborne half of the mixed pair does (limit 0.15).
bool pk_tnt_jostle_body(const World *w, s32 slot, f32 *lo, f32 *hi, f32 *ylo, f32 *yhi, bool *falling);
static void jostle_tnt_bodies(World *w)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *a = &w->entities[i];
        if (a->kind != SM_KIND_FIGHTER || a->game != SM_GAME_ULTIMATE) continue;
        UltExt *xa = ult_ext(a);
        if (xa->sit_none || xa->no_jostle == 1 || xa->jostle_script_off || !(on(xa, ULT_KE_JOSTLE) || xa->no_jostle == 2) || xa->jostle_ignore > 0 || xa->stop_damage > 0 || xa->stop_hit > 0 ||
            xa->captured || xa->catch_target >= 0)
            continue;
        for (s32 k = 0; k < SM_MAX_PIECES; k++) {
            f32 lo, hi, ylo, yhi;
            bool falling;
            if (!pk_tnt_jostle_body(w, k, &lo, &hi, &ylo, &yhi, &falling)) continue;
            f32 ya = a->posture.pos.y;
            if (ya + xa->jtop < ylo || yhi < ya + xa->jylo) continue;
            f32 pa = a->posture.pos.x, pb = 0.5F * (lo + hi);
            f32 ovl = pa <= pb ? (pa + xa->jbox[1]) - lo : hi - (pa + xa->jbox[0]);
            if (!(ovl > 0.0F)) continue;
            f32 push = pb >= pa ? -1.0F : 1.0F;
            f32 mfac = 1.0F, lim = falling ? 0.15F : 0.0F;
            if (a->situation != SM_GROUND) {   // (the mixed pair, the TNT standing: only while the fighter's feet are below the middle of its box, the overlap weighted and the push limited by 0.6 x that; sp_pickel_steve_tnt_plate 449)
                if (falling || on_ledge(xa) || ya + xa->jylo < ylo || ya + xa->jylo >= 0.5F * (ylo + yhi)) continue;
                mfac = 0.5F + 0.5F * (ovl < 1.0F ? ovl : 1.0F);
                ovl *= mfac;
                lim = 0.6F * mfac;
            }
            if (xa->j_push != 0.0F && xa->j_push != push) {   // (between a fighter and the TNT)
                xa->j_push = xa->j_ovl = xa->j_lim = 0.0F;   // (the brake-back and the target weight (the walk's attenuation) stay of walking into the fighter stays: sp_pickel_steve_tnt_fplate 529, 0.4885 - 0.3937 = 0.0948)
                continue;
            }
            if (xa->j_push == push && xa->j_ovl >= ovl) continue;
            xa->j_push = push;
            xa->j_ovl = ovl;
            xa->j_lim = lim;
            xa->j_z = jostle_depth_target(0.0F, push);
        }
    }
}

// The x the manager solves a fighter with. The game's entry is written before the status' own placement: the first free record of a fighter let go of a throw or a special catch (it is
// put on the throw node in that tick) is solved with the place it was held at, the start of the tick (claim ult.jostle.thrown-lag; sp_koopa_hit 464, sp_donkey_cargo_dthrow 488)
static f32 jostle_entry_x(const Entity *e)
{
    const UltExt *x = ult_cext(e);
    if (x->status_frame == 0 && (ULT_DFLY(x->status) || x->status == UST_DAMAGE_AIR) &&
        (x->prev_status == UST_THROWN || ult_special_shouldered(x->prev_status)))   // (a launch out of Thrown / the shoulder is a placement; Ridley's drag, CATCHED_RIDLEY, flies by its energies: sp_ridley_hit 425)
        return e->posture.pos_prev.x;
    return e->posture.pos.x;
}

// ref: main+0x477280 JostleManager::process_effect — once a frame, before the fighters, on the state
// the last tick left: every pair of grounded fighters whose boxes overlap pushes both apart (the
// jostle energy's own part, from the overlap), and a fighter moving into the other is braked back
// while the other is pushed (main+0x475C00, 0x476640, 0x476330). Ground/air and air/air pairs
// (main+0x475EF0, the jostle_weight_mul_* multipliers) are not reached by the movement aspect.
void ult_jostle_update(World *w)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_ULTIMATE) continue;
        UltExt *x = ult_ext(e);
        x->j_push = x->j_ovl = x->j_brake = x->j_tw = x->j_pushed = x->j_z = x->j_lim = 0.0F;
        // A fighter catching the ledge (CliffCatchMove, energy off) keeps its module's depth stepping to 0 a pass at a time while its own z stands (claim ult.jostle.cliff-box)
        if (x->status == UST_CLIFF_CATCH_MOVE && !on(x, ULT_KE_JOSTLE)) {
            if (!x->j_zv) x->j_zm = e->posture.pos.z, x->j_zv = 1;
            x->j_zm += x->j_zm > 0.1F ? -0.1F : x->j_zm < -0.1F ? 0.1F : -x->j_zm;
        }
    }
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *a = &w->entities[i];
        if (a->kind != SM_KIND_FIGHTER || a->game != SM_GAME_ULTIMATE) continue;
        UltExt *xa = ult_ext(a);
        if (xa->sit_none || xa->no_jostle == 1 || xa->jostle_script_off || !(on(xa, ULT_KE_JOSTLE) || xa->no_jostle == 2 || ult_brave_steel_pushes(w, a)) || xa->jostle_ignore > 0 || xa->stop_damage > 0 ||
            xa->stop_hit > 0)
            continue;
        for (s32 j = i + 1; j < w->nentities; j++) {
            Entity *b = &w->entities[j];
            if (b->kind != SM_KIND_FIGHTER || b->game != SM_GAME_ULTIMATE || b->side != a->side) continue;   // (the two sides of a split stand on two stages)
            UltExt *xb = ult_ext(b);
            if (xb->sit_none || xb->no_jostle == 1 || xb->jostle_script_off || !(on(xb, ULT_KE_JOSTLE) || xb->no_jostle == 2 || ult_brave_steel_pushes(w, b)) || xb->jostle_ignore > 0 || xb->stop_damage > 0 ||
                xb->stop_hit > 0)
                continue;
            // a grabber and the fighter it holds don't push each other
            if (xa->catch_target == j || xb->catch_target == i) continue;
            // a fighter in its throw status (THROW 0x40) is out of the solve, the released victim too close to it as well: Sephiroth's up throw leaves Fox landing 5.5 away, inside his box, and neither is pushed for
            // the 19 ticks the throw lasts; the push starts the tick after it ends (sp_edge_nrm_grab_u 658 .. 677; claim ult.w53c.throw-no-jostle)
            if (xa->status == UST_THROW || xb->status == UST_THROW) continue;
            if (xa->captured || xb->captured) continue;   // (a fighter in its holder's grip jostles nobody: Fox in Ridley's air catch, sp_ridley_airhit 401, where the sim sets the holder's target a record later)
            // a leader and its partner (Popo and Nana) don't push each other (claim ult.nana.jostle: the trace shows neither moved by the other)
            if (player_same(a, b) && (a->fighter.role == SM_BODY_PARTNER || b->fighter.role == SM_BODY_PARTNER)) continue;
            // the bodies must overlap in height too: off the ground (in the air, on a ledge) their
            // rhombus heights (claim ult.jostle.air), on the ground their boxes' (claim ult.jostle.height:
            // a fighter on a Battlefield platform and one on the floor under it don't push,
            // platforms_jostle_mario)
            f32 ya = a->posture.pos.y, yb = b->posture.pos.y;
            bool mixed = false;  // one on the ground, one in the air: the pair separates in depth only (claim ult.jostle.air-ground-depth)
            if (a->situation != SM_GROUND || b->situation != SM_GROUND) {
                if (a->situation == SM_GROUND || b->situation == SM_GROUND) {
                    mixed = true;
                    if (ya + xa->jtop < yb + xb->jylo || yb + xb->jtop < ya + xa->jylo) continue;
                } else if (ya + a->coll.diamond.top < yb || yb + b->coll.diamond.top < ya) {
                    continue;
                }
            } else if (ya + xa->jtop < yb + xb->jylo || yb + xb->jtop < ya + xa->jylo) {
                continue;
            }
            f32 pa = jostle_entry_x(a), pb = jostle_entry_x(b);
            f32 ovl = pa <= pb ? (pa + xa->jbox[1]) - (pb + xb->jbox[0]) : (pb + xb->jbox[1]) - (pa + xa->jbox[0]);
            if (!(ovl > 0.0F)) continue;
            f32 dx = sm_absf(pb - pa);
            f32 r = dx > 0.0F ? ovl / dx : 1.0F;
            f32 out = ult_bo(w, a, "jostle_area_outside_rate");
            f32 fac = r + (1.0F - r) * out;
            if (fac < out) fac = out;
            if (fac > 1.0F) fac = 1.0F;
            Entity *pair[2] = { a, b };
            for (int k = 0; k < 2; k++) {
                Entity *self = pair[k], *other = pair[1 - k];
                UltExt *xs = ult_ext(self), *xo = ult_ext(other);
                f32 ws = ult_fp(w, self, "jostle_weight"), wo = ult_fp(w, other, "jostle_weight");
                f32 f = 1.0F + weight_term(w, self, wo - ws) * fac;
                if (xs->no_jostle == 2) {   // (it pushes, it is not pushed: only the other's pushed speed)
                    f32 dir = jostle_entry_x(other) >= jostle_entry_x(self) ? 1.0F : -1.0F, sum[2];
                    ult_sum_speed(self, sum);
                    if (!mixed && a->situation == SM_GROUND && b->situation == SM_GROUND && sum[0] * dir > 0.0F) {
                        f32 pushed = sum[0] / f * fac, mx = ult_bo(w, self, "jostle_pushed_max_speed");
                        xo->j_pushed = pushed > mx ? mx : pushed < -mx ? -mx : pushed;
                    }
                    continue;
                }
                if (mixed) {   // (no brake-back and no pushed speed; hits_air_bair / uair, the airborne fighter's box meets the grounded one's)
                    // The airborne fighter's feet above the middle of the grounded one's box (claim ult.jostle.air-band): depth only, and with no push the depth goes by the other's side of z
                    // alone (both toward +z while level, then away from each other's side: claim ult.jostle.depth-rule). Below the middle the pair pushes too: the overlap is weighted by
                    // fac = 0.5 + 0.5 min(overlap, 1) and the speed limited to the pair table's value x fac (0.15 ground self / air other, 0.6 air self / ground other).
                    const Entity *gnd = a->situation == SM_GROUND ? a : b, *air = a->situation == SM_GROUND ? b : a;
                    const UltExt *xg = ult_cext(gnd);
                    // The band of a pair (claim ult.w53c.air-band-bottom): a shape's bottom is its fighter's y (the game's AABB min y equals the position in every dump: Wii Fit's down air with the Trans bone 0.27 up,
                    // sp_wiifit_nrm_dair_bair 615), and the pair pushes only while the bottom of the HIGHER shape is under the middle of the LOWER one's height (Donkey Kong falling off the stage below
                    // Fox's feet pushes at 654 and stops once Fox's bottom is above his middle at 655, sp_donkey_nrm_nair_fair). Only a thrown victim is cut below the grounded one's feet
                    // (a box fixed by the script, enable_fix_jostle_area_xy, has its own bottom about the rhombus' centre: Byleth's spear, sp_master_shit_air 367)
                    const UltExt *xr = ult_cext(air);
                    f32 jb_a = xr->jfix_son == 2 ? xr->jylo : 0.0F, jb_g = xg->jfix_son == 2 ? xg->jylo : 0.0F;
                    f32 bot_a = air->posture.pos.y + jb_a, bot_g = gnd->posture.pos.y + jb_g;
                    bool air_low = bot_a < bot_g;
                    f32 bot_hi = air_low ? bot_g : bot_a, mid_lo = air_low ? air->posture.pos.y + 0.5F * (jb_a + xr->jtop) : gnd->posture.pos.y + 0.5F * (jb_g + xg->jtop);
                    bool thrown_under = xr->status == UST_THROWN && air_low;
                    if (xg->status != UST_THROW && !thrown_under && bot_hi < mid_lo) {
                        f32 mfac = 0.5F + 0.5F * (ovl < 1.0F ? ovl : 1.0F);
                        xs->j_push = jostle_entry_x(other) >= jostle_entry_x(self) ? -1.0F : 1.0F;
                        // the heavy pair as in the ground branch: the body past the table's top is not pushed, the other's overlap and speed limit carry its multiplier (claim ult.w53c.heavy-pair; Giga Bowser's
                        // grab victim flung over him, sp_koopag_grabf 482: -0.5327 on Fox, 0 on Giga)
                        f32 hm = wo > ult_bo(w, self, "jostle_weight_max") ? wo * 0.01F : 1.0F;
                        xs->j_ovl = ovl * mfac * hm;
                        xs->j_lim = (self == gnd ? 0.15F : 0.6F) * mfac * hm;
                        xs->j_tw = wo * fac;
                        // An airborne fighter flying into the grounded one is braked back and the grounded one pushed along, as a ground pair (claim ult.jostle.air-into-ground:
                        // sp_robot_burner_hit 340, the Robo Burner's rise into Fox)
                        f32 dirm = jostle_entry_x(other) >= jostle_entry_x(self) ? 1.0F : -1.0F, sumx[2];
                        ult_sum_speed(self, sumx);
                        if (self == air && sumx[0] * dirm > 0.0F) {
                            f32 fm = fac * 0.6F, fb = 1.0F + weight_term(w, self, wo - ws) * fm;   // (the pair table's air-self value scales the weight blend)
                            xs->j_brake = -sumx[0] * (1.0F - 1.0F / fb);
                            f32 pushed = sumx[0] / fb * fm, mx = ult_bo(w, self, "jostle_pushed_max_speed");
                            xo->j_pushed = pushed > mx ? mx : pushed < -mx ? -mx : pushed;
                        }
                    }
                    xs->j_z = jostle_depth_target(other->posture.pos.z, xs->j_push);
                    if (ws > ult_bo(w, self, "jostle_weight_max")) xs->j_push = xs->j_ovl = xs->j_tw = xs->j_lim = 0.0F, xs->j_z = e_zero_depth(self);   // (the heavy body: no push, no depth)
                    continue;
                }
                if (a->situation != SM_GROUND && b->situation != SM_GROUND && !on_ledge(xa) && !on_ledge(xb)) {
                    // Two fighters in the air (claim ult.jostle.air-air): the pair table's 0.4 limits the push speed; with no overlap blend, no brake-back and
                    // no pushed speed (the table's air / air multiplier is 0)
                    f32 ba = ya + xa->jylo, bb = yb + xb->jylo, ta = ya + xa->jtop, tb = yb + xb->jtop;
                    bool a_low = ba <= bb;
                    f32 lo_t = a_low ? ta : tb, up_b = a_low ? bb : ba;
                    if (up_b < lo_t) {   // (the boxes overlap in height: the band of a ground / air pair does not cut the air / air pair, tech2_meteor90_base 421: the upper one stands 10 up and pushes at 0.3025)
                        xs->j_push = jostle_entry_x(other) >= jostle_entry_x(self) ? -1.0F : 1.0F;
                        xs->j_ovl = ovl;   // (no overlap blend: tech3_meteor_p60 421, 0.18979 = sqrt(0.045 x 0.8005) at the raw overlap)
                        xs->j_lim = 0.4F;
                        xs->j_tw = wo * fac;
                    }
                    xs->j_z = jostle_depth_target(other->posture.pos.z, xs->j_push);
                    continue;
                }
                xs->j_tw = wo * fac;
                // The overlap a body is pushed out by is the raw one times the OTHER body's multiplier, 1 except for a weight past the table's top, where it is the weight / 100 (Giga Bowser, 250: 2.5; the
                // module's weighted overlap of Fox is 2.5 x the raw one at every contact tick, sp_koopag_tilts 321 .. 331; claim ult.w53c.heavy-pair)
                xs->j_ovl = ovl * (wo > ult_bo(w, self, "jostle_weight_max") ? wo * 0.01F : 1.0F);
                f32 dir = jostle_entry_x(other) >= jostle_entry_x(self) ? 1.0F : -1.0F;
                // exactly level, both are pushed left; the tiebreak rule draws which one goes left
                // instead, so the pair parts (research/port_priority.md)
                if (pa == pb && sm_tiebreak_random(w)) dir = self == pair[sm_tiebreak_swap(w, i, j, SM_TIE_PUSH)] ? 1.0F : -1.0F;
                xs->j_push = -dir;   // away from the other (the exact-overlap coin flip isn't reached)
                // the pair also separates in depth: the one on the right toward +0.5, the other
                // toward -0.5 (claim ult.jostle.depth)
                xs->j_z = jostle_depth_target(other->posture.pos.z, xs->j_push);
                // A body heavier than the table's top (Giga Bowser, jostle_weight 250 against 1 .. 10) is not moved by the solve, neither away nor in depth; it still pushes what it walks into
                // (claim ult.koopag.jostle-weight)
                if (ws > ult_bo(w, self, "jostle_weight_max")) xs->j_push = xs->j_ovl = xs->j_tw = 0.0F, xs->j_z = e_zero_depth(self);   // (and no walk attenuation: its target weight is 0)
                f32 sum[2];
                ult_sum_speed(self, sum);
                // A ground pair's target weight (the weight of the fighter it pushes, which eases the walk / run rate) exists only while the fighter moves into the other: the first record of a walk from
                // rest (speed 0 at the solve) reads none, a walk that carries speed on (Falco out of a landing) does (claim ult.w52c.target-weight-moving)
                if (a->situation == SM_GROUND && b->situation == SM_GROUND && !(sum[0] * dir > 0.0F)) xs->j_tw = 0.0F;
                if (a->situation == SM_GROUND && b->situation == SM_GROUND && sum[0] * dir > 0.0F) {   // moving into the other (on the ground)
                    xs->j_brake = ws > ult_bo(w, self, "jostle_weight_max") ? 0.0F : -sum[0] * (1.0F - 1.0F / f);   // (the heavy body is not braked)
                    f32 pushed = sum[0] / f * fac, mx = ult_bo(w, self, "jostle_pushed_max_speed");
                    xo->j_pushed = pushed > mx ? mx : pushed < -mx ? -mx : pushed;
                }
            }
        }
        // other games' grounded bodies (research/crossgame.md §1.6): their extent through the boundary;
        // this side's own push from the overlap, as against a fighter of its own weight (the other game
        // pushes its own body by its own rule)
        if (a->situation != SM_GROUND || xa->catch_target >= 0) continue;
        for (s32 j = 0; j < w->nentities; j++) {
            XJostle J;
            if (!xg_jostle_other(w, a, &w->entities[j], &J) || !xg_floor_shared(w, a, &J)) continue;
            f32 pa = a->posture.pos.x, pb = (J.lo + J.hi) * 0.5F;
            f32 ovl = pa <= pb ? (pa + xa->jbox[1]) - J.lo : J.hi - (pa + xa->jbox[0]);
            if (!(ovl > 0.0F)) continue;
            f32 dx = sm_absf(pb - pa);
            f32 r = dx > 0.0F ? ovl / dx : 1.0F;
            f32 out = ult_bo(w, a, "jostle_area_outside_rate");
            f32 fac = r + (1.0F - r) * out;
            if (fac < out) fac = out;
            if (fac > 1.0F) fac = 1.0F;
            f32 ws = ult_fp(w, a, "jostle_weight");
            f32 f = 1.0F + weight_term(w, a, 0.0F) * fac;
            xa->j_tw = ws * fac;
            xa->j_ovl = ovl;
            f32 dir = pb >= pa ? 1.0F : -1.0F;
            xa->j_push = -dir;
            xa->j_z = jostle_depth_target(0.0F, xa->j_push);
            f32 sum[2];
            ult_sum_speed(a, sum);
            if (sum[0] * dir > 0.0F) xa->j_brake = -sum[0] * (1.0F - 1.0F / f);
        }
    }
    jostle_tnt_bodies(w);
}

// XgRules.jostle_box: the box other games' bodies meet, while this fighter takes part in the solve on
// the ground (the conditions ult_jostle_update reads).
bool ult_xg_jostle_box(const World *w, const Entity *e, f32 *lo, f32 *hi)
{
    (void)w;
    if (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_ULTIMATE || e->situation != SM_GROUND) return false;
    const UltExt *x = ult_cext(e);
    if (x->sit_none || x->no_jostle || x->jostle_script_off || !((x->en_on >> ULT_KE_JOSTLE) & 1) || x->jostle_ignore > 0 || x->stop_damage > 0 ||
        x->stop_hit > 0 || x->captured || x->catch_target >= 0)
        return false;
    *lo = e->posture.pos.x + x->jbox[0];
    *hi = e->posture.pos.x + x->jbox[1];
    return true;
}

// ref: main+0x47BBB0 (the jostle energy's update): its own part moves away at sqrt(overlap ·
// jostle_brake), then brakes by jostle_brake; the pushed part follows the push, then brakes by
// jostle_pushed_brake within ±jostle_pushed_limit_speed; plus the pusher's brake-back.
static bool g_first_free;   // (kinetics_step: this tick's step ends a hit stop's creep; claim ult.w50b.stop-depth)
static void jostle_energy_update_d(World *w, Entity *e, bool depth);
static void jostle_energy_update(World *w, Entity *e) { jostle_energy_update_d(w, e, true); }
static void jostle_energy_update_d(World *w, Entity *e, bool depth)
{
    UltExt *x = ult_ext(e);
    UltEnergy *en = &x->en[ULT_KE_JOSTLE];
    f32 brake = ult_cp(w, e, "jostle_brake");
    f32 a;
    if (x->j_push != 0.0F) {
        f32 mag = sm_sqrtf(brake * x->j_ovl);
        if (x->j_lim > 0.0F && mag > x->j_lim) mag = x->j_lim;   // (ult.jostle.air-band: a ground / air pair's push speed limits the energy's own part)
        a = (x->j_push > 0.0F ? 1.0F : -1.0F) * mag;
        x->j_e40 = a;
    } else if (sm_absf(x->j_e40) > brake) {
        x->j_e40 -= x->j_e40 > 0.0F ? brake : -brake;
        a = x->j_e40;
    } else {
        a = 0.0F;
    }
    f32 bpart;
    f32 pb = ult_cp(w, e, "jostle_pushed_brake"), pl = ult_cp(w, e, "jostle_pushed_limit_speed");
    if (x->j_pushed != 0.0F) {
        x->j_e60 = x->j_pushed;
        bpart = x->j_pushed;
    } else if (sm_absf(x->j_e60) > pb) {
        // this frame's speed is the braked one; what is kept for the next is limited to
        // ±jostle_pushed_limit_speed (the probe: a victim pushed at 0.89 shows 0.79, then 0.4)
        f32 v = x->j_e60 - (x->j_e60 > 0.0F ? pb : -pb);
        x->j_e60 = v > pl ? pl : v < -pl ? -pl : v;
        bpart = v;
    } else {
        bpart = 0.0F;
    }
    en->speed[0] = a + bpart + x->j_brake;
    en->speed[1] = 0.0F;
    if (!depth) return;   // (a stopped attacker's energy: the depth is the stop's own, ult_game.c)
    // depth: 0.1 a frame toward the pair's target, back to 0 out of contact (the energy's z,
    // J.pos_z - the ground's z; the probe logs only x and y)
    if (ult_is_nana(w, e)) return;   // (Nana's depth is the climbers' own rule: ult_nana.c)
    // Egg Lay's egg: the swallowed fighter let go of the constraint with the Rot joint's depth (1.35) in the record of the spit, and the egg state has none from the next (sp_yoshi_egg_lay 410)
    if (x->status == 0xF4 && e->posture.pos.z != 0.0F && x->status_frame >= 1) {
        e->posture.pos.z = 0.0F;
        return;
    }
    // a ground hit that launches its victim up drops the depth at once on its first frame in the air when it stood through a hit stop (a launch with no stop steps back 0.1 a frame: sp_inkling_ink_hit 393) (hits_tilt_f 395: -0.3 -> 0; a grounded flinch steps back 0.1 a frame)
    if (e->situation == SM_AIR && (x->status == UST_DAMAGE_AIR || ULT_DFLY(x->status)) && x->air_frame == 1 && x->dlog.hitstop > 1) {
        e->posture.pos.z = 0.0F;
        return;
    }
    // a ground flinch that stood through a hit stop drops the depth at once on its first free frame too (hits_clank 420: Mario's 0.4 -> 0 in a trade; claim ult.jostle.flinch-depth)
    if (e->situation == SM_GROUND && x->status == UST_DAMAGE && x->status_frame == 1 && x->dlog.hitstop > 1 && !x->stopped) {
        e->posture.pos.z = 0.0F;
        return;
    }
    // so does the fighter Sora's Counterattack sends into TRAIL_REBOUND out of its stop (sp_trail_counter 355: -0.3 -> 0, sp_trail_ctr_fsmash 358: -0.5 -> 0; claim ult.trail.counter)
    if (x->status_frame == 1 && x->status >= 0 && x->status == ult_trail_rebound_status()) {
        e->posture.pos.z = 0.0F;
        return;
    }
    if (x->j_zv) e->posture.pos.z = x->j_zm, x->j_zv = 0;   // (the depth the module reached while the energy was off)
    if (x->stop_hit_total > 0 && x->inflicted && (x->j_z == 0.0F || (e->situation == SM_AIR && g_first_free)) && ult_ryu_keeps_depth(w, e)) { e->posture.pos.z = 0.0F; return; }   // (Terry's aerials drop it at once too: sp_dolly_vs_ganon_nrm_bair 488)   // (Ryu's / Ken's normals hold the depth through the stop and drop it at once on the first free tick, jab sp_ryu_jab 356; an aerial holds the depth it had, sp_ken_nrm_nair_fair 588 .. 608: 0.5 and the drop comes at 609, 6 ticks after ours; claim ult.ryu.stop-depth; only for a status whose own attack made the contact: the stop's total outlives the stop, and the dash attack of sp_ken_w47a_speed632 574 stepped its depth back by 0.1 a tick in the game, not to 0 at once, claim ult.ryu.dashatk-depth)
    f32 dz = x->j_z - e->posture.pos.z;
    if (dz > 0.1F) dz = 0.1F;
    if (dz < -0.1F) dz = -0.1F;
    e->posture.pos.z += dz;
}

// A placed fighter's (a ledge status) jostle: the energy's update and its x (the status adds it to the
// hang position; the next frame's fix restores it, the probe's motion energy showing that).
f32 ult_jostle_placed(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (!on(x, ULT_KE_JOSTLE)) return 0.0F;
    jostle_energy_update(w, e);
    x->en[ULT_KE_JOSTLE].has_disp = 0;
    return x->en[ULT_KE_JOSTLE].speed[0];
}

// --- damage (FighterKineticEnergyDamage) ---------------------------------------------------------------------
// On the ground the launch brakes along the floor by the fighter's ground_brake (the probe: Fox's flinch
// slides -0.6152, -0.5002, -0.3852 ...; claim ult.hit.damage-ground-brake).
// In the air it slows by damage_air_brake along its own direction (claim ult.hit.damage-air-brake).
static void damage_update(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    UltEnergy *en = &x->en[ULT_KE_DAMAGE];
    if (x->dlog.hold && x->in_hitstun && e->situation != SM_GROUND) return;   // (the pull's speed holds: no air brake; claim ult.hit.vec-target)
    // an angle 366 / 367 launch (claim ult.hit.pull; ref: the damage energy's update, main+0x6D6700): from the second update on, the speed runs toward the attacker's speed (clamped when the
    // hit landed) in damage_pull_speed_intp_frame steps, each a 1/n of what is left; the air brake scales the result by the old speed's (len - brake) / len (sp_dolly_art 786, sp_reflet_thunder 479)
    UltDamageLog *dl = &x->dlog;
    f32 pre_len = -1.0F;
    if (dl->pull_n > 0) {
        pre_len = sm_sqrtf(en->speed[0] * en->speed[0] + en->speed[1] * en->speed[1]);
        en->speed[0] += (dl->pull_tgt[0] - en->speed[0]) / (f32)dl->pull_n;
        en->speed[1] += (dl->pull_tgt[1] - en->speed[1]) / (f32)dl->pull_n;
        dl->pull_n--;
    }
    if (dl->pull_arm) dl->pull_n = (s8)ult_cp(w, e, "damage_pull_speed_intp_frame"), dl->pull_arm = 0;
    // a flinchless hit that launches a fighter on the floor upward (the hydrant's water under Pac-Man) takes it off the floor: the damage energy moves it, in the air from then on
    // (sp_pacman_art 728: ground False, 1.92 up; Inkling's ink at 0.074 up leaves the dummy on the floor, sp_inkling_ink_hit 430: the threshold 0.5 is a fit between them; claim ult.hit.flinchless-lift)
    // (and a steep one: Dark Pit's Guardian Orbitars launch at 50 degrees 1.36 up and slide the grounded dummy, sp_pitb_art 627; the hydrant's water is 90 degrees; the cut at 70 degrees is a fit; claim ult.hit.flinchless-lift)
    if (e->situation == SM_GROUND && en->speed[1] > 0.5F && en->speed[1] > en->speed[0] * (en->speed[0] < 0.0F ? -2.75F : 2.75F) && !x->in_hitstun && (x->status < 0x45 || x->status >= 0x60)) ult_set_situation(w, e, SM_AIR);
    if (e->situation == SM_GROUND) {
        f32 b = ult_fp(w, e, "ground_brake") * (x->dmg_brake_mul > 0.0F ? x->dmg_brake_mul : 1.0F), v = en->speed[0];
        en->speed[0] = v > b ? v - b : v < -b ? v + b : 0.0F;
        en->speed[1] = 0.0F;
    } else {
        f32 vx = en->speed[0], vy = en->speed[1];
        f32 len = sm_sqrtf(vx * vx + vy * vy), b = ult_cp(w, e, x->status == 203 ? "damage_ice_damage_air_brake" : "damage_air_brake");   // (ICE: its own brake, claim ult.trail.ice-freeze)
        if (pre_len >= 0.0F) {
            if (pre_len <= b) en->speed[0] = en->speed[1] = 0.0F;
            else { f32 sc = (pre_len - b) / pre_len; en->speed[0] = vx * sc, en->speed[1] = vy * sc; }
        } else if (len <= b) {
            en->speed[0] = en->speed[1] = 0.0F;
        } else {
            en->speed[0] = vx - b * (vx / len);
            en->speed[1] = vy - b * (vy / len);
        }
    }
}

// The damage speed-up (DAMAGE_SPEED_UP_MAG m > 1): the energy runs int(m) steps this frame and a
// fraction of one more, and the frame moves by the sum of their speeds (ref: main+0x6D28E0, the
// fighter's energy update loop; claim ult.hit.speed-up-substeps).
static void substep(World *w, Entity *e, int id, void (*update)(World *, Entity *), f32 mag)
{
    UltEnergy *en = &ult_ext(e)->en[id];
    s32 n = (s32)mag;
    f32 rem = mag - (f32)n, d0 = 0.0F, d1 = 0.0F;
    for (s32 i = 0; i < n; i++) {
        update(w, e);
        d0 += en->speed[0];
        d1 += en->speed[1];
    }
    if (rem > 0.0F) {
        f32 p0 = en->speed[0], p1 = en->speed[1];
        update(w, e);
        d0 += en->speed[0] * rem;
        d1 += en->speed[1] * rem;
        en->speed[0] = p0 + (en->speed[0] - p0) * rem;
        en->speed[1] = p1 + (en->speed[1] - p1) * rem;
    }
    en->disp[0] = d0;
    en->disp[1] = d1;
    en->has_disp = ult_ext(e)->reaction_early == 2 && (id == ULT_KE_DAMAGE || id == ULT_KE_GRAVITY) ? 2 : 1;   // (2: moved by disp, recorded as stored: an early victim, claim ult.hit.early-victim-display)
}

// Terry's Power Dunk / Crack Shoot hop (SPECIAL_LW_JUMP, kinetic 101): the motion's steps are times param_special_lw attack_air_speed_x_mul / _y_mul in a hit stop's creep as out of it
// (sp_dolly_crack 341 .. 344: (-2.133, 5.643) = (-2.666 x 0.8, 3.762 x 1.5); claim ult.dolly.dunk-creep)
static f32 dunk_mul(World *w, Entity *e, bool y)
{
    UltExt *x = ult_ext(e);
    if (x->kinetic_type != 101 || !fighter_is(w, e, "dolly", NULL)) return 1.0F;
    return ult_vl(w, e, "param_special_lw", y ? "attack_air_speed_y_mul" : "attack_air_speed_x_mul");
}

// The motion's full step from where a hit stop began (what the motion energy shows through the
// creep and on the frame after it; the probe: -0.6666 while the fighter moves -0.0104 a frame).
static f32 creep_full_step(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    f32 fstep = x->rate * (x->rate_mul > 0.0F ? x->rate_mul : 1.0F);   // (the frame step of the motion, its update-rate multiplier included: Bayonetta's jab steps 10/7 a tick, sp_bayonetta_jab 357)
    if (x->creep_resumed && x->frame - x->stop_frame0 > fstep) fstep = x->frame - x->stop_frame0;   // (the step that ends the creep: the script may have reset the multiplier in it, as the jab's frame 10 does)
    f32 t0 = x->stop_frame0 == 0.0F ? 0.0F : ult_trans_at(w, e, x->motion, x->stop_frame0).z, t1 = ult_trans_at(w, e, x->motion, x->stop_frame0 + fstep).z;   // (a motion stopped at its frame 0 steps from zero: claim ult.motion.trans-creep-first)
    return (t1 - t0) * (f32)e->posture.facing * motion_scale(w, e) * (x->mot_mul != 0.0F ? x->mot_mul : 1.0F) * dunk_mul(w, e, false);   // (the standing speed multiplier goes on after the stop: Mythra's side special, sp_elight_art 513)
}

// Terry's Rising Tackle (kinetic type 100) carries param_special_hi's y multiplier through the stop as out of it (sp_dolly_art 771 .. 778: 4.11 = 8.22 x 0.5; claim ult.kinetic.dolly-hi-jump)
// (upward steps only: the fall back down in sp_dolly_art 833 on is the animation's slope whole, -0.4007 for -0.4007)
static f32 creep_ymul(World *w, Entity *e, f32 raw)
{
    UltExt *x = ult_ext(e);
    // (the standing speed multiplier the status set on the motion energy acts on y in the creep too: Mythra's air Ray of Punishment, speed_mul 1.5, 2.312 shown against the plain 1.542 through its 11 ticks of start stop, sp_elight_w42a_airup 351; claim ult.elight.air-ray-mul)
    f32 sm = x->mot_mul != 0.0F ? (x->mot_muly_on ? x->mot_muly : x->mot_mul) : 1.0F;
    return sm * (x->kinetic_type == 100 && raw > 0.0F && fighter_is(w, e, "dolly", NULL) ? ult_vl(w, e, "param_special_hi", e->coll.floor_dist > 0.001F ? "air_speed_y_mul" : "speed_y_mul") : 1.0F);
}

// The same full step's y (the air types' motion moves up as well).
static f32 creep_full_step_y(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    f32 t0 = x->stop_frame0 == 0.0F ? 0.0F : ult_trans_at(w, e, x->motion, x->stop_frame0).y, t1 = ult_trans_at(w, e, x->motion, x->stop_frame0 + x->rate).y;   // (the same: sp_kirby_cutter_hit 402, 10.233 shown for the stop's eight ticks)
    return (t1 - t0) * motion_scale(w, e) * creep_ymul(w, e, t1 - t0) * dunk_mul(w, e, true);
}

// An airborne attacker that has no motion energy (Mario's neutral air: gravity and control) is spread over its hit stop too: the first stopped tick steps the energies once (the gravity
// speed shows the next tick's), and every stopped tick moves the fighter by 1 / (4 (n + 1)) of their speed; the frame after the stop moves the rest and does not step again (ult_kinetic.c
// kinetics_step, creep_resumed). hits_air_nair 369 .. 378: gravity 1.3555 -> 1.2685 at 369, y +0.0317 (1.2685 / 40) a tick, 8.9263 at 378. claim ult.hit.air-creep
static bool stop_stepper(World *w, Entity *e);
// Space Pirate Rush's catch (SPECIAL_S_CATCH 485): the stop energy creeps through the five-tick stop as the rush's does (sp_ridley_hit 387 .. 391: -3.249 / 24 a tick); claim ult.ridley.rush
static bool ridley_rush_catch(const World *w, const Entity *e)
{
    return ult_cext(e)->status == 485 && e->game == SM_GAME_ULTIMATE && !strcmp(ult_char(w, e)->base.name, "ridley");
}

static bool stop_lunger(World *w, Entity *e);
static void air_creep(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    // a slide on the floor (the stop energy alone braking by ground_brake) steps once on the stop's first tick and holds there, without moving: Roy's Flare Blade hit at -0.105 shows 0 from
    // the next tick and slides no more, sp_roy_neutral 347 .. 352; claim ult.hit.ground-slide-step
    if (e->situation == SM_GROUND && x->stop_hit_total > 0 && x->stop_hit_total - x->stop_hit == 1 && on(x, ULT_KE_STOP) && !on(x, ULT_KE_MOTION) && !on(x, ULT_KE_CONTROL) && x->en[ULT_KE_STOP].brake[0] > 0.0F &&
        (fighter_is(w, e, "roy", "marth") || fighter_is(w, e, "chrom", "lucina") || fighter_is(w, e, "gaogaen", NULL))) {
        UltEnergy *en = &x->en[ULT_KE_STOP];
        en->accel[0] = en->accel[1] = 0.0F;
        process(en);
        return;
    }
    if (e->situation != SM_AIR || x->stop_hit_total <= 0) return;
    if (x->own_f0 && stop_stepper(w, e)) return;   // (a fighter-own creep: ult_kinetics_no_stop steps and moves it once; Squirtle's bounce in the air stepped its gravity twice, sp_pzenigame_ground 523: 1.744 for 1.872; claim ult.pzenigame.bounce-creep)
    if (x->stop_hit_total - x->stop_hit == 1) {
        if (on(x, ULT_KE_GRAVITY)) gravity_update(w, e);
        if (on(x, ULT_KE_CONTROL) && !((x->en_susp >> ULT_KE_CONTROL) & 1)) control_update(w, e);   // (a held control energy does not step in the stop's first tick: Min Min's down air hit at its frame 14, sp_tantan_nrm_w46b_dair 486, claim ult.tantan.dair-gravity)
    }
    f32 k = 1.0F / (4.0F * ((f32)x->stop_hit_total + 1.0F)), sx = 0.0F, sy = 0.0F;
    // Little Mac's Jolting Haymaker hop (the stop energy braking by special_s_jump_brake_x) in the air: the stop energy steps once on the stop's first tick and creeps too (sp_littlemac_side_hit
    // 343 .. 344: -1.34 -> -1.325; claim ult.littlemac.haymaker-hop)
    if (stop_lunger(w, e) && on(x, ULT_KE_STOP)) {   // (Mac's 490: the hit comes in the Haymaker's blow)
        if (x->stop_hit_total - x->stop_hit == 1) process(&x->en[ULT_KE_STOP]);
        sx += x->en[ULT_KE_STOP].speed[0];
        x->own_f0 = (u8)(x->stop_hit_total - x->stop_hit);   // (the creeping ticks so far, for the step after the stop: kinetics_step)
    }
    if (on(x, ULT_KE_GRAVITY)) sx += x->en[ULT_KE_GRAVITY].speed[0], sy += x->en[ULT_KE_GRAVITY].speed[1];
    if (on(x, ULT_KE_CONTROL)) sx += x->en[ULT_KE_CONTROL].speed[0], sy += x->en[ULT_KE_CONTROL].speed[1];
    // the stop energy of Fire Fox's rush (the AIR_BRAKE type, 3.8 up) creeps too: sp_fox_uphit 398 .. 413 rises 3.8 / 64 a tick through the 15-tick hit stop of the first frame
    // (claim ult.hit.air-creep-stop, 40c)
    if (x->kinetic_type == 14 && on(x, ULT_KE_STOP)) sx += x->en[ULT_KE_STOP].speed[0], sy += x->en[ULT_KE_STOP].speed[1];
    e->posture.pos.x += sx * k;
    e->posture.pos.y += sy * k;
}

// The fighters whose lunge is the stop energy alone (Little Mac's Straight Lunge and Jolting Haymaker, Terry's Burn Knuckle): in a hit stop it steps once on the stop's second tick and moves the
// fighter by speed / (4 (n + 1)) on every stopped tick; the step after the stop does not step it again and moves the rest (claims ult.littlemac.lunge-stop-creep, ult.dolly.knuckle-stop-creep)
static bool stop_lunger(World *w, Entity *e)
{
    const UltExt *x = ult_cext(e);
    if (fighter_is(w, e, "littlemac", NULL)) return e->situation == SM_GROUND || x->status == 488 || x->status == 490;
    if (ridley_rush_catch(w, e)) return e->situation == SM_AIR;   // (the air catch; Space Pirate Rush's catch stop: the stop energy steps once in its first tick and creeps, the step after it moves the rest; sp_ridley_airhit 400 .. 407)
    if (fighter_is(w, e, "pacman", NULL)) {   // (Power Pellet's chase and dash: the stop energy steps once more on the stop's first tick, sp_pacman_pellet 360: -1.70 -> -1.88; claim ult.pacman.pellet-stop-step)
        bool k1, k2;
        u32 mv = ult_lua_cval("FIGHTER_PACMAN_STATUS_KIND_SPECIAL_S_MOVE", &k1), ds = ult_lua_cval("FIGHTER_PACMAN_STATUS_KIND_SPECIAL_S_DASH", &k2);
        return (k1 && (u32)x->status == mv) || (k2 && (u32)x->status == ds);
    }
    return fighter_is(w, e, "dolly", NULL) && (x->status == 492 || x->status == 496);
}

// A creeping tick of Hero's Slow: the energies' speeds as the last real tick left them, a quarter of a step
void ult_kinetics_slow_creep(World *w, Entity *e, f32 mag)
{
    f32 s[2];
    ult_sum_speed(e, s);
    UltExt *x = ult_ext(e);
    // (Corrin's Counter Surge on the attacker, ult.kamui.counter: the damage energies' slide and the jostle creep too, and the record shows the energies as they stand; Greninja's
    // Substitute's quarter as well, sp_gekkouga_counter_hit 361 .. 368: Fox's damage slide -0.15 a real frame moves him 0.0376 a tick, claim ult.gekkouga.substitute)
    if (mag != 0.25F || (ult_slow_is_set(e) && on(x, ULT_KE_DAMAGE))) {
        if (on(x, ULT_KE_DAMAGE)) s[0] += ult_energy_shown(&x->en[ULT_KE_DAMAGE])[0], s[1] += ult_energy_shown(&x->en[ULT_KE_DAMAGE])[1];
        if (on(x, ULT_KE_DAMAGE_NO_STOP)) s[0] += x->en[ULT_KE_DAMAGE_NO_STOP].speed[0], s[1] += x->en[ULT_KE_DAMAGE_NO_STOP].speed[1];
        f32 jx = 0.0F;
        if (on(x, ULT_KE_JOSTLE)) {   // (the jostle is not slowed: its energy steps every tick and moves the fighter by its whole speed)
            jostle_energy_update(w, e);
            jx = x->en[ULT_KE_JOSTLE].speed[0];
        }
        for (int i = 0; i < ULT_KE_COUNT; i++) {
            const f32 *v = ult_energy_shown(&x->en[i]);
            e->kin.ch[kChannel[i]] = v3(v[0], v[1], 0.0F);
        }
        e->posture.pos.x += s[0] * mag + jx;
        e->posture.pos.y += s[1] * mag;
        return;
    }
    e->posture.pos.x += s[0] * mag;
    e->posture.pos.y += s[1] * mag;
}

// Little Mac's Straight Lunge (SPECIAL_N_MAX_DASH, the stop energy braking by ground_brake with the Trans motion on) in a hit stop: the stop energy steps once on the stop's first tick and then moves
// the fighter by speed / (4 (n + 1)) on every stopped tick, with the motion's creep (sp_littlemac_hit 439 .. 468: -3.346 -> -3.328, 0.032 a tick = 0.0277 + 0.004; claim ult.littlemac.lunge-stop-creep)
static void mac_stop_creep(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (e->situation != SM_GROUND || x->stop_hit_total <= 0 || x->stop_hit_total - x->stop_hit < 1 || !on(x, ULT_KE_STOP) || !stop_lunger(w, e)) return;
    UltEnergy *en = &x->en[ULT_KE_STOP];
    if (x->stop_hit_total - x->stop_hit == 1) process(en);
    e->posture.pos.x += en->speed[0] / (4.0F * ((f32)x->stop_hit_total + 1.0F));
    if (x->own_f0 < 255) x->own_f0 = (u8)(x->stop_hit_total - x->stop_hit);   // (the creeping ticks so far: the step after the stop moves the rest, kinetics_step)
}

// The jostle energy through the attacker's own hit stop. It is not held by the stop: it steps every tick and moves the fighter by its whole speed (Ridley's air side special on Fox,
// sp_ridley_airhit 400 .. 406: 1.0164, then 0.29017 and -0.045 a tick; Kazuya's Demon Slayer dive catch, sp_demon_dhit 354 .. 355: 0.388 then 0.10766). A hit clears the attacker's
// energy when it lands (ult_damage.c), so only a catch's stop, which clears none, shows it; the fighter is out of the solve through the stop, so no push is added. Claim ult.jostle.catch-stop
void ult_kinetics_stop_jostle(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    // The victim of an electric hit stands out of the solve through its electric stop and its jostle energy steps on with no push: the pushed part brakes by jostle_pushed_brake a tick and moves
    // the fighter (Fox hit by Pikachu's back air in contact, sp_pikachu_nrm_nair_fair 447 .. 449: -0.1086, -0.0636, -0.0186, 0); claim ult.w53c.elec-stop-jostle
    bool elec_victim = x->elec_stop != 0;
    if (!elec_victim && (x->stop_damage > 0 || x->stop_hit_total <= 0)) return;
    if (!on(x, ULT_KE_JOSTLE)) return;
    x->j_push = x->j_ovl = x->j_brake = x->j_pushed = x->j_lim = 0.0F;   // (out of the solve through the stop: nothing new pushes it)
    jostle_energy_update_d(w, e, elec_victim);   // (the electric victim's depth steps back to 0 by 0.1 a tick as well; an attacker's is the stop's own)
    e->posture.pos.x += x->en[ULT_KE_JOSTLE].speed[0];
}

// Whether the owner's motion moves it by its Trans joint this tick (the motion energy is on and the motion's list entry has the trans-move flag): a weapon that follows
// the owner stands without that move (PB-U-PROPS, claim ult.props.follow-place)
bool ult_trans_move_on(const World *w, const Entity *e)
{
    const UltExt *x = ult_cext(e);
    const UltMotionDef *m = ult_motion_def(w, e, x->motion);
    return on(x, ULT_KE_MOTION) && m && (m->flags & 0x4);
}

void ult_kinetics_creep(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    const UltMotionDef *m = ult_motion_def(w, e, x->motion);
    // the rapid jab's finisher (attack_100_end, status 40) hits with the rebound's leftover on its damage energy: the stop's first tick steps it once more (hits_jab_rapid 475: 0.1705 -> 0.044,
    // held after); the rebound hits themselves set the energy and take no such step. Claim ult.attack.rapid-rebound-end-step
    if (x->stop_age == 1 && x->status == 40 && on(x, ULT_KE_DAMAGE) && x->en[ULT_KE_DAMAGE].speed[0] != 0.0F && x->a100_hits > 0 &&
        x->motion == ult_motion_index(ult_char(w, e), ult_hash40("attack_100_end")))
        damage_update(w, e);
    if (!on(x, ULT_KE_MOTION) || !m || !(m->flags & 0x4)) { mac_stop_creep(w, e); air_creep(w, e); return; }
    hit_reduct_apply(w, e);
    mac_stop_creep(w, e);
    f32 mm = x->mot_mul != 0.0F ? x->mot_mul : 1.0F;   // (Falcon Kick's hit reduction goes on through the stop)
    f32 mx = x->trans_delta.z * (f32)e->posture.facing * motion_scale(w, e) * mm * dunk_mul(w, e, false);
    x->en[ULT_KE_MOTION].speed[0] = creep_full_step(w, e);   // (it carries the standing multiplier already)
    e->posture.pos.x += mx;
    // the creep took the motion's first step (Trans(f) from the energy's zero origin, the next measures from where the creep left it): the step after the stop is the rest, not Trans(f)
    // again (SPECIAL_S_FAILURE of Incineroar's Whip, stopped from its first tick: sp_gaogaen_whip_le 424, 1.739 = 2.2256 - 7 / 32 of it); claim ult.kinetic.abs-first-creep
    if (x->trans_delta.z != 0.0F || x->trans_delta.y != 0.0F) x->en[ULT_KE_MOTION].abs_first = 0;
    if (x->en[ULT_KE_MOTION].reset > 3) {   // (the air types)
        x->en[ULT_KE_MOTION].speed[1] = creep_full_step_y(w, e);
        e->posture.pos.y += x->trans_delta.y * motion_scale(w, e) * creep_ymul(w, e, x->trans_delta.y) * dunk_mul(w, e, true);
    }
}

// damage_no_stop (FighterKineticEnergyDamage on the NO_STOP id): the ground push of a hit that holds no reaction (the cape's), braking by ground_brake
// along the floor; it runs through the hit stop too (claim ult.hit.damage-no-stop).
// The knock back of a ground hit (ref: main+0x6D8560 FighterKineticEnergyDamage reset, mode 5; update main+0x6D6650 case 4; claim ult.hit.knock-back): a victim standing
// inside the attacker's jostle box is pushed to its edge by a cubic Bezier through the hit stop. Fields reused: limit[0] = the distance, accel[0] = frames, accel[1] = the count,
// prev[0] = the last position, mul_x = the first control point (damage_knock_back_speed_x_rate x 0.01); reset == 5 marks the mode.
void ult_knock_back_setup(World *w, Entity *e, f32 dist, s32 frames)
{
    ult_energy_reset(w, e, ULT_KE_DAMAGE_NO_STOP, 0, 0.0F, 0.0F);
    UltEnergy *en = &ult_ext(e)->en[ULT_KE_DAMAGE_NO_STOP];
    en->reset = 5;
    en->mul_x = ult_cp(w, e, "damage_knock_back_speed_x_rate") * 0.01F;
    en->limit[0] = dist;
    en->accel[0] = (f32)frames;
    en->accel[1] = 0.0F;
    en->prev[0] = 0.0F;
    en->speed[0] = dist * en->mul_x;
    ult_energy_enable(e, ULT_KE_DAMAGE_NO_STOP, true);
}

static void knock_back_update(World *w, Entity *e, UltEnergy *en)
{
    (void)w;
    f32 n = en->accel[0], c = en->accel[1];
    if (n <= 0.0F || c >= n || e->situation != SM_GROUND) {
        en->speed[0] = 0.0F;
        en->accel[0] = en->accel[1] = 0.0F;   // (done: the energy is not run again until the next hit sets it up; the game stops calling a resting energy)
        en->prev[0] = 0.0F;
        return;
    }
    f32 t = c / n, s = 1.0F - t, p0 = en->mul_x;
    f32 b = s * (s * s) * p0 + t * (t * t) + (s * (t * (t * 3.0F))) * 0.79F + (s * (t * 3.0F * s)) * 0.6F;
    f32 pos = en->limit[0] * b;
    en->speed[0] = pos - en->prev[0];
    en->prev[0] = pos;
    en->accel[1] = c + 1.0F;
}

static void damage_ns_update(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    UltEnergy *en = &x->en[ULT_KE_DAMAGE_NO_STOP];
    if (en->reset == 5) { knock_back_update(w, e, en); en->speed[1] = 0.0F; return; }
    f32 b = ult_fp(w, e, "ground_brake"), v = en->speed[0];
    en->speed[0] = v > b ? v - b : v < -b ? v + b : 0.0F;
    en->speed[1] = 0.0F;
}

// The statuses a stop catches in their first tick, whose energies step once in it and whose stopped ticks creep by speed / (4 (n + 1)): Squirtle's bounce (a hit made it), Yoshi's ground Egg Roll (0x64, wave 11f)
// and Charizard's blown status (its explosion article hits in the tick it began; claim ult.plizardon.blown-stop, sp_plizardon_art 519 .. 544). The stop sets own_f0 = 1.
static bool stop_stepper(World *w, Entity *e)
{
    const UltExt *x = ult_cext(e);
    if (x->kinetic_type == 0x69) return fighter_is(w, e, "pzenigame", NULL);
    if (x->kinetic_type == 0x64 && x->status == 0x1E3) return fighter_is(w, e, "yoshi", NULL);
    if (x->kinetic_type == 11 && x->status == 486) return fighter_is(w, e, "pikachu", "pichu");   // (the end of Skull Bash a hit made; claim ult.pikachu.skull-bash-hit)
    if (x->status == 487 && x->kinetic_type == 0x67) return fighter_is(w, e, "sonic", NULL);   // (the Homing Attack's hit, 50h)
    if ((x->status == 482 && fighter_is(w, e, "robot", NULL)) || (x->status == 488 && fighter_is(w, e, "master", NULL))) return true;   // (the Arm Rotor's end hit; Areadbhar's thrust)
    if (x->status == 487 || (x->status == 477 && e->situation == SM_AIR)) return fighter_is(w, e, "purin", NULL);   // (Rollout's bounce off a fighter, SPECIAL_N_HIT_END; claim ult.purin.rollout-hit-end)
    return x->kinetic_type == 53 && x->status == 485 && fighter_is(w, e, "plizardon", NULL);
}

// A stopped tick: only the energies the stop doesn't hold move the fighter.
void ult_kinetics_no_stop(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    hit_reduct_apply(w, e);
    if (on(x, ULT_KE_STOP_NO_STOP)) {   // (a held fighter's pummel stop: the pull goes on, hits_pummel_throw_f 427 on)
        UltEnergy *en = &x->en[ULT_KE_STOP_NO_STOP];
        ult_capture_pull(w, e, en->speed);
        e->posture.pos.x += en->speed[0];
        e->posture.pos.y += en->speed[1];
        e->kin.ch[kChannel[ULT_KE_STOP_NO_STOP]] = v3(en->speed[0], en->speed[1], 0.0F);
    }
    if (!x->own_f0 && x->status == 477 && e->situation == SM_AIR && x->stop_age == 1 && fighter_is(w, e, "purin", NULL)) {
        x->own_f0 = 1;   // (Pound in the air: the contact's stop; its first stopped tick steps the stop energy once; claim ult.purin.pound-air-stop)
    }
    if (!x->own_f0 && x->status == 487 && x->kinetic_type == 0x67 && x->stop_age == 2 && fighter_is(w, e, "sonic", NULL)) x->own_f0 = 1;   // (the Homing Attack's hit: the first stopped tick steps the gravity once and the fighter creeps 1 / (4 (n + 1)) of the speed, sp_sonic_homing_hit 406 .. 422; claim ult.sonic.homing-hit-kinetic)
    if (!x->own_f0 && x->stop_age == 1 && ((x->status == 482 && fighter_is(w, e, "robot", NULL)) || (x->status == 488 && fighter_is(w, e, "master", NULL)))) x->own_f0 = 1;   // (the first stopped tick of a hit made in the move's own tick brakes the stop energy once more and the fighter creeps a 4 (n + 1)th of it: the Arm Rotor's end hit, sp_robot_spin_hit 379 .. 396, claim ult.robot.armspin-end-stop; Byleth's Areadbhar thrust, sp_master_shit 359 .. 365, 2.66 -> 2.32 and the creep by a 32nd)
    if (x->own_f0 && stop_stepper(w, e)) {
        // Squirtle's bounce, the status a hit made (claim ult.pzenigame.withdraw; sp_pzenigame_ground 522 .. 537): its first stopped tick steps the energies once (the record shows 1.872 / 0.582),
        // and every stopped tick moves the fighter 1 / (4 (n + 1)) of their speed (n the stop's frames); own_f0 counts them (1 + the ticks done) for the step that ends the stop.
        // Yoshi's Egg Roll on the ground does the same after its hit (sp_yoshi_ground 551 .. 563: 0.02803 = 1.5700 / 56, then 1.2057 = 1.5700 x (1 - 13 / 56) at 564; claim ult.yoshi.roll-hit)
        if (x->own_f0 == 1) {
            if (x->kinetic_type == 0x64) {   // (the status ran its exec for the egg's angle on this tick with the reduced speed the hit left, 1.3118: +13.8 degrees, sp_yoshi_ground 551; the later stopped ticks add none)
                f32 ang = 0.0F;
                (void)ult_wk_get_float(x, 0x1000008u, &ang);
                ang += sm_absf(x->en[ULT_KE_STOP].speed[0]) / (2.0F * 3.14159265F * 6.0F) * 360.0F * ult_vl(w, e, "param_special_s", "slip_rate");
                if (ang > 360.0F) ang -= 360.0F;
                ult_wk_set_float(x, 0x1000008u, ang);
                own_update(w, e);
            }
            if (x->status == 477 && fighter_is(w, e, "purin", NULL)) (void)ult_lua_exec(w, e);   // (Pound's exec brakes the stop speed by its factor; the stopped tick runs it once more)
            if (x->kinetic_type == 11 && x->status == 486) (void)ult_lua_exec(w, e);   // (Skull Bash's end: its exec sets the hit acceleration before the stop's step)
            if (on(x, ULT_KE_GRAVITY)) gravity_update(w, e);
            if (x->kinetic_type == 0x67 && x->status == 487 && on(x, ULT_KE_CONTROL)) control_update(w, e);   // (Sonic's Homing Attack hit: the control energy steps too)
            if (on(x, ULT_KE_STOP) && x->status != 477) process(&x->en[ULT_KE_STOP]);   // (Pound's exec is the stop energy's step: sp_purin_pound_air 345)
        }
        f32 f = 1.0F / (4.0F * ((f32)x->stop_hit_total + 1.0F));
        e->posture.pos.x += x->en[ULT_KE_STOP].speed[0] * f;
        e->posture.pos.y += x->en[ULT_KE_GRAVITY].speed[1] * f;
        if (x->own_f0 < 255) x->own_f0++;
    }
    if (!on(x, ULT_KE_DAMAGE_NO_STOP)) return;
    damage_ns_update(w, e);
    e->posture.pos.x += x->en[ULT_KE_DAMAGE_NO_STOP].speed[0];
    e->kin.ch[kChannel[ULT_KE_DAMAGE_NO_STOP]] = v3(x->en[ULT_KE_DAMAGE_NO_STOP].speed[0], x->en[ULT_KE_DAMAGE_NO_STOP].speed[1], 0.0F);
}

// The energies in id order, then the position by their sum and jostle's.
static void kinetics_step(World *w, Entity *e);
// The Belay's flights to the ledge the other climber found or holds (kinetic types 112 / 113 of popo / nana; claim ult.popo.belay-cliff): toward the target, the ledge's point plus
// param_special_hi cliff_offset_x times the hanging lr (outward) and cliff_offset_y (-1, -10: 80.989, -10.0 for Final Destination's right ledge at 79.989 in every record). The partner's flight (112) closes
// 1 - partner_cliff_dist_mul (0.25) of the distance a tick (sp_popo_belay_cliff_hi 356 .. 357: -2.604 then -1.953; _far: -5.504, -4.128); the pull (113) goes straight at
// cliff_pull_speed (6: sp_popo_belay_cliff_far 379 .. 380, (-5.326, 2.763)). The first record of the status stands still.
static void belay_cliff_speed(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    Entity *o = ult_nana_partner(w, e);
    Vec2 p;
    if (!o || x->status_frame == 0 || !ult_cliff_point(w, o, &p)) {
        x->en[ULT_KE_STOP].speed[0] = x->en[ULT_KE_STOP].speed[1] = 0.0F;
        return;
    }
    f32 lr = (f32)ult_cext(o)->cliff_lr;
    f32 tx = p.x + ult_vl(w, e, "param_special_hi", "cliff_offset_x") * lr, ty = p.y + ult_vl(w, e, "param_special_hi", "cliff_offset_y");
    f32 dx = tx - e->posture.pos.x, dy = ty - e->posture.pos.y, vx, vy;
    if (x->kinetic_type == 112) {
        f32 k = 1.0F - ult_vl(w, e, "param_special_hi", "partner_cliff_dist_mul");
        vx = dx * k, vy = dy * k;
    } else {
        f32 s = ult_vl(w, e, "param_special_hi", "cliff_pull_speed"), d = sm_sqrtf(dx * dx + dy * dy);
        if (d > s && d > 0.0F) vx = dx * s / d, vy = dy * s / d;
        else vx = dx, vy = dy;
    }
    x->en[ULT_KE_STOP].speed[0] = vx;
    x->en[ULT_KE_STOP].speed[1] = vy;
    x->en[ULT_KE_STOP].limit[0] = x->en[ULT_KE_STOP].limit[1] = -1.0F;   // (no cap: 5.5 a tick in _far 360)
    x->en[ULT_KE_STOP].stable[0] = x->en[ULT_KE_STOP].stable[1] = -1.0F;
}

void ult_kinetics_update(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if ((x->kinetic_type == 112 || x->kinetic_type == 113) && e->kind == SM_KIND_FIGHTER && (fighter_is(w, e, "popo", NULL) || fighter_is(w, e, "nana", NULL))) belay_cliff_speed(w, e);
    if (!x->kin_hold) {
        kinetics_step(w, e);
        return;
    }
    // a fighter-own type a game script just set (ult_change_kinetic_script): the game's energies stepped before the script ran, so this tick's step
    // is not taken; the speeds the type gave show in the record and move the fighter from the next tick (Luigi's missile at its frame 4)
    x->kin_hold = 0;
    UltEnergy save[ULT_KE_COUNT];
    memcpy(save, x->en, sizeof save);
    Vec3 pos = e->posture.pos;
    kinetics_step(w, e);
    memcpy(x->en, save, sizeof save);
    e->posture.pos = pos;
    for (int i = 0; i < ULT_KE_COUNT; i++) {
        const f32 *v = ult_energy_shown(&x->en[i]);
        e->kin.ch[kChannel[i]] = v3(v[0], v[1], 0.0F);
    }
}

// ref: the status-start turn (main 13.0.2 0x62e490, the status change of a status whose data carries FIGHTER_STATUS_ATTR_START_TURN: INSTANCE_WORK_ID_INT_STATUS_START_TURN_FRAME =
// common status_start_turn_frame, 4): the B-reversal. Besides the turn to the stick at the start (n_fs_set_status_data), a stick pushed behind past status_start_turn_stick_x (0.3) in the
// status's frames 0 .. 2 turns the fighter round at frame 3, after that frame's move, and the horizontal speed of its stop and control energies with it (the drift turns: the wavebounce
// when the start already turned it). sp_mario_breverse 324 / 484 (ground, the stick behind at frame 0 or only at 2), 644 (at frame 3: no turn), 979 (the air cape: the stop energy
// -0.3765 -> +0.3765), 1339; sp_mario_breverse_n 339 (control -0.53 -> +0.53), 699 (after the start's turn), 879 (none). keep_atk bit 4: the status has the attribute, bit 5: a turn
// is pending. Claim ult.input.special-reverse
void ult_start_turn_tick(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (e->kind != SM_KIND_FIGHTER || !(x->keep_atk & 0x10)) return;
    const f32 lim = ult_cp(w, e, "status_start_turn_stick_x");
    // (status_frame runs a step ahead of the record's here: 1 .. 3 are the record's frames 0 .. 2, and the turn shows in the record of frame 3)
    // (a hand-ported status (keep_atk bit 7: the forward smash's start, ult_attack.c) counts its frames as the record shows them, a step behind the interpreted statuses' count here)
    const u32 sf = x->status_frame + ((x->keep_atk & 0x80) ? 1u : 0u);
    if (sf <= 3 && x->pad.stick[0] * (f32)e->posture.facing <= -lim) x->keep_atk |= 0x20;
    if (sf < 3) return;
    if (sf != 3 || !(x->keep_atk & 0x20)) return;
    x->keep_atk &= (u8)~0x20u;
    e->posture.facing = -e->posture.facing;
    static const int kTurned[2] = { ULT_KE_STOP, ULT_KE_CONTROL };
    for (int k = 0; k < 2; k++) {
        UltEnergy *en = &x->en[kTurned[k]];
        en->speed[0] = -en->speed[0];
        if (on(x, kTurned[k])) e->kin.ch[kChannel[kTurned[k]]].x = -e->kin.ch[kChannel[kTurned[k]]].x;
    }
}

// ref: KineticModule::add_speed(boma, Vector3f): x to the control energy, y to the gravity energy; where those are off, to the motion energy (Terry's jump, kinetic type 0x65, is the motion
// energy alone: the add_speed (5.0, -1.5) of its frame 22 is in the speed the dive's MOTION_FALL carries, sp_dolly_ground 647: -5.46 held to the air's stable 0.95, and -1.7188; claim
// ult.acmd.add-speed)
void ult_add_speed(Entity *e, f32 vx, f32 vy)
{
    UltExt *x = ult_ext(e);
    UltEnergy *cx = on(x, ULT_KE_CONTROL) ? &x->en[ULT_KE_CONTROL] : &x->en[ULT_KE_MOTION];
    UltEnergy *gy = on(x, ULT_KE_GRAVITY) ? &x->en[ULT_KE_GRAVITY] : &x->en[ULT_KE_MOTION];
    // (on the floor with only the stop energy running, the add goes into it: Lucas's PK Fire, game_specials frame 21, add_speed (-0.9, 0.1): vel.stop (0.9, 0.1) wearing off by the floor's
    // friction, sp_lucas_art 501 .. 509; claim ult.acmd.add-speed-stop)
    if (e->situation == SM_GROUND && !on(x, ULT_KE_CONTROL) && !on(x, ULT_KE_GRAVITY) && on(x, ULT_KE_STOP)) cx = gy = &x->en[ULT_KE_STOP];
    // (in the air with the stop energy and gravity running, no control and no motion energy: x goes into the stop energy, y into gravity: Marth / Lucina / Roy's air Shield Breaker end,
    // game_specialairnend frame 0, add_speed (0.5, 0): the stop's -0.5 braking by air_brake_x, sp_marth_air 558; claim ult.acmd.add-speed-stop-air)
    else if (e->situation != SM_GROUND && !on(x, ULT_KE_CONTROL) && !on(x, ULT_KE_MOTION) && on(x, ULT_KE_STOP) && on(x, ULT_KE_GRAVITY) && x->kinetic_type == 11 && x->status == 482) cx = &x->en[ULT_KE_STOP];
    cx->speed[0] += vx;
    gy->speed[1] += vy;
}

// ref: macros::SET_SPEED_EX(self, x, y, KINETIC_ENERGY_RESERVE_ATTRIBUTE_MAIN) in a game script: the fighter's main speed becomes (x, y) (x already along the facing): every main energy's speed is cleared and the
// pair goes where add_speed would put it (the control energy for x if it runs, else the motion's; the gravity energy for y, else the motion's). Terry's landing after the dive, game_speciallwend:
// SET_SPEED_EX(1, 0), so the slide starts at 1.0 and not at the 1.154 the dive's speed carries (sp_dolly_art 655; claim ult.acmd.set-speed-ex)
void ult_set_main_speed(Entity *e, f32 vx, f32 vy)
{
    UltExt *x = ult_ext(e);
    static const int kMain[4] = { ULT_KE_MOTION, ULT_KE_GRAVITY, ULT_KE_CONTROL, ULT_KE_STOP };
    for (int k = 0; k < 4; k++)
        if (on(x, kMain[k])) x->en[kMain[k]].speed[0] = x->en[kMain[k]].speed[1] = 0.0F;
    UltEnergy *cx = on(x, ULT_KE_CONTROL) ? &x->en[ULT_KE_CONTROL] : on(x, ULT_KE_MOTION) ? &x->en[ULT_KE_MOTION] : &x->en[ULT_KE_STOP];
    UltEnergy *gy = on(x, ULT_KE_GRAVITY) ? &x->en[ULT_KE_GRAVITY] : on(x, ULT_KE_MOTION) ? &x->en[ULT_KE_MOTION] : &x->en[ULT_KE_STOP];
    cx->speed[0] = vx;
    gy->speed[1] = vy;
}

static void kinetics_step(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (x->creep_resumed && x->own_f0 > 1 && stop_stepper(w, e)) {
        // the step that ends the bounce's stop: no energy step, the rest of the move the stop's ticks left (claim ult.pzenigame.withdraw)
        f32 k = (f32)(x->own_f0 - 1), rest = 1.0F - k / (4.0F * (k + 1.0F));
        x->creep_resumed = 0;
        x->own_f0 = 0;
        e->posture.pos.x += x->en[ULT_KE_STOP].speed[0] * rest;
        e->posture.pos.y += x->en[ULT_KE_GRAVITY].speed[1] * rest;
        return;
    }
    for (int i = 0; i < ULT_KE_COUNT; i++) x->en[i].has_disp = 0;
    const bool resumed0 = x->creep_resumed;   // (the airborne rest below clears it)
    hit_reduct_apply(w, e);
    if (x->kin_pending && (x->kin_pending_tick == 0xFFFFu || x->kin_pending_tick != (u16)(w->tick & 0x7FFF))) kinetic_pending(w, e);
    own_update(w, e);
    // (the tumble's speed-up belongs to the damage statuses: an air dodge or a jump out of the tumble goes on at the plain speed, where the leftover count stepped its gravity at the damage multiplier -- a
    // 50-unit step on the dodge's first tick, fuzzer teleport ESCAPE_AIR, PB-FUZZ-FIX)
    f32 mag = x->status >= UST_DAMAGE && x->status <= UST_DAMAGE_FALL ? x->speed_up_mag : 0.0F;
    if (on(x, ULT_KE_MOTION)) motion_update(w, e);
    // the frame after an airborne attacker's creep (air_creep): the energies stepped in the stop already, and the move is the rest of the frame
    f32 rest = 1.0F;
    const UltMotionDef *cm = ult_motion_def(w, e, x->motion);
    bool air_rest = x->creep_resumed && !(on(x, ULT_KE_MOTION) && cm && (cm->flags & 0x4)) && e->situation == SM_AIR && x->rate > 0.0F && x->frame > x->prev_frame;
    if (air_rest) {
        rest = (x->frame - x->prev_frame) / (x->rate * (x->rate_mul > 0.0F ? x->rate_mul : 1.0F));   // (the clip's own step: Bowser Jr's down air runs at a script multiplier of 4/3, so a stop of four ticks leaves 0.8 and not the 1.0667 / 1 capped; claim ult.hit.air-creep-rate-mul)
        if (rest > 1.0F) rest = 1.0F;
        x->creep_resumed = 0;
    }
    if (!air_rest && on(x, ULT_KE_GRAVITY) && !((x->en_susp >> ULT_KE_GRAVITY) & 1)) {
        if (mag > 1.0F) substep(w, e, ULT_KE_GRAVITY, gravity_update, mag);
        else gravity_update(w, e);
    }
    if (!air_rest && on(x, ULT_KE_CONTROL) && !((x->en_susp >> ULT_KE_CONTROL) & 1)) control_update(w, e);
    // Little Mac's lunge: the stop energy has moved n / (4 (n + 1)) of its step in the stop, the step after it does not step it again and moves the rest (ult.littlemac.lunge-stop-creep)
    f32 mac_rest = 1.0F;
    if (resumed0 && on(x, ULT_KE_STOP) && x->own_f0 > 0 && stop_lunger(w, e)) {
        f32 n = (f32)x->own_f0;
        mac_rest = 1.0F - n / (4.0F * (n + 1.0F));
        x->own_f0 = 0;
        if (air_rest) rest = mac_rest;   // (Terry's air Burn Knuckle: the gravity's rest is the same share; sp_dolly_airhit 377, 0.1147 = 0.15 x (1 - 16 / 68))
    }
    if (on(x, ULT_KE_STOP) && mac_rest == 1.0F) {
        UltEnergy *en = &x->en[ULT_KE_STOP];
        if (!(en->keep_accel & 1)) en->accel[0] = en->accel[1] = 0.0F;
        if (e->situation == SM_GROUND) en->speed[1] = 0.0F;   // (a speed up that a script added on the floor stays for the record of the add only: Lucas's PK Fire, sp_lucas_art 502)
        if (x->status == 486 && fighter_is(w, e, "lucario", NULL) && (en->brake[0] > 0.0F || en->brake[1] > 0.0F)) {
            // Lucario's Extreme Speed rush (SPECIAL_HI_RUSH): its exec sets the stop energy's brake to (brake_deaccel, brake_deaccel) from brake_start_frame and the speed (stable 10, so
            // the per-axis rule never acts) falls along its own direction by the brake's LENGTH, 0.17 x sqrt 2 = 0.2404 a tick (sp_lucario_uphit 363 .. 371; claim ult.lucario.rush-brake)
            f32 sx = en->speed[0], sy = en->speed[1], len = sm_sqrtf(sx * sx + sy * sy), b = sm_sqrtf(en->brake[0] * en->brake[0] + en->brake[1] * en->brake[1]);
            if (len > 0.0F) {
                f32 nl = len - b > 0.0F ? len - b : 0.0F, k = nl / len;
                en->speed[0] = sx * k;
                en->speed[1] = sy * k;
            }
        } else
        process(en);
    }
    if (on(x, ULT_KE_STOP_NO_STOP)) ult_capture_pull(w, e, x->en[ULT_KE_STOP_NO_STOP].speed);
    if (on(x, ULT_KE_DAMAGE)) {
        if (mag > 1.0F) substep(w, e, ULT_KE_DAMAGE, damage_update, mag);
        else damage_update(w, e);
    }
    if (on(x, ULT_KE_DAMAGE_NO_STOP) && x->en[ULT_KE_DAMAGE_NO_STOP].speed[0] != 0.0F) damage_ns_update(w, e);
    g_first_free = resumed0;
    if (on(x, ULT_KE_JOSTLE)) jostle_energy_update(w, e);
    g_first_free = false;
    f32 adj = 0.0F, adj_y = 0.0F;
    if (x->creep_resumed) {
        // the step that ends a creep moves the rest of the way, shows the full step
        x->creep_resumed = 0;
        if (on(x, ULT_KE_MOTION) && x->en[ULT_KE_MOTION].update_flag) {
            f32 full = creep_full_step(w, e);   // (it carries the standing set_speed_mul / hit reduction)
            adj = x->en[ULT_KE_MOTION].speed[0] - full;
            x->en[ULT_KE_MOTION].speed[0] = full;
            if (x->en[ULT_KE_MOTION].reset > 3) {   // (the air types: the same in y)
                f32 fy = creep_full_step_y(w, e);
                adj_y = x->en[ULT_KE_MOTION].speed[1] - fy;
                x->en[ULT_KE_MOTION].speed[1] = fy;
            }
        }
    }
    f32 s[2];
    ult_sum_speed(e, s);
    s[0] += adj;
    s[1] += adj_y;
    if (mac_rest != 1.0F) s[0] -= x->en[ULT_KE_STOP].speed[0] * (1.0F - mac_rest);
    f32 jx = on(x, ULT_KE_JOSTLE) ? x->en[ULT_KE_JOSTLE].speed[0] : 0.0F;
    // the up special's start (kinetic UNIQ) is not carried by the damage energy a flinchless push left running (Pac-Man's up special out of the hydrant's water, sp_pacman_art 761 .. 763: the
    // energy goes on showing and braking, the fighter does not move by it; its loop, 764 on, is carried; claim ult.kinetic.hi-start-no-push)
    if (on(x, ULT_KE_DAMAGE) && !(x->kinetic_type == 53 && x->status == UST_SPECIAL_HI && x->status_frame >= 1 && x->status_frame <= 2 && !x->in_hitstun)) {
        const f32 *d = ult_energy_shown(&x->en[ULT_KE_DAMAGE]);
        s[0] += d[0], s[1] += d[1];
    }
    if (on(x, ULT_KE_STOP_NO_STOP)) s[0] += x->en[ULT_KE_STOP_NO_STOP].speed[0], s[1] += x->en[ULT_KE_STOP_NO_STOP].speed[1];
    if (on(x, ULT_KE_DAMAGE_NO_STOP)) s[0] += x->en[ULT_KE_DAMAGE_NO_STOP].speed[0], s[1] += x->en[ULT_KE_DAMAGE_NO_STOP].speed[1];
    if (air_rest) {   // (what the stop's creep did not move: the energies' own part of the step)
        f32 g[2] = { 0.0F, 0.0F };
        if (on(x, ULT_KE_GRAVITY)) g[0] += x->en[ULT_KE_GRAVITY].speed[0], g[1] += x->en[ULT_KE_GRAVITY].speed[1];
        if (on(x, ULT_KE_CONTROL)) g[0] += x->en[ULT_KE_CONTROL].speed[0], g[1] += x->en[ULT_KE_CONTROL].speed[1];
        if (x->kinetic_type == 14 && on(x, ULT_KE_STOP)) g[0] += x->en[ULT_KE_STOP].speed[0], g[1] += x->en[ULT_KE_STOP].speed[1];   // (Fire Fox's rush: claim ult.hit.air-creep-stop; Ridley's catch is a stop_lunger: its rest is mac_rest above)
        s[0] += g[0] * (rest - 1.0F);
        s[1] += g[1] * (rest - 1.0F);
    }
    {   // Hero's Slow: the energies move a quarter of their speed (the root motion's step is the slowed motion's already; claim ult.brave.various-slow)
        f32 mag = ult_brave_slow_mag(w, e);
        if (mag != 1.0F) {
            s[0] *= mag;
            s[1] *= mag;
            jx *= mag;
        }
    }
    e->posture.pos.x += s[0] + jx + wind_energy_update(w, e);
    e->posture.pos.y += s[1];
    // the floor's own move (what the ground_movement energy carries: a moving part's, a runtime piece's, sm_piece.h);
    // a static floor adds nothing (and nothing is added, so the energies the traces read are untouched)
    Vec2 fs;
    if (e->situation == SM_GROUND && e->coll.floor_line >= 0 &&
        env_floor_carry(w, e->coll.floor_line, (Vec2){ e->posture.pos.x, e->posture.pos.y }, &fs) &&
        (fs.x != 0.0F || fs.y != 0.0F)) {
        e->posture.pos.x += fs.x;
        e->posture.pos.y += fs.y;
    }
    if (x->kadd[0] == -1.0e30F) {   // the same with a sideways speed (Simon's and Richter's down air, claim ult.simon.air-gravity-hold)
        ult_set_main_speed(e, x->sf[ULT_WK_SFLT - 1], x->kadd[1]);
        x->kadd[0] = x->kadd[1] = x->sf[ULT_WK_SFLT - 1] = 0.0F;
    }
    if (x->kadd[0] == 1.0e30F) {   // SET_SPEED_EX from a game script of the motion's update (Sephiroth's down air, frame 17: the -4.2 shows in the record and moves him from the next tick, sp_edge_aerials 943; claim ult.edge.air-gravity)
        ult_set_main_speed(e, 0.0F, x->kadd[1]);
        x->kadd[0] = x->kadd[1] = 0.0F;
    }
    if (x->kadd[0] != 0.0F || x->kadd[1] != 0.0F) {   // KineticModule::add_speed from a game script: after the move (Terry's dive, sp_dolly_ground 650: the +0.05 shows in the record and moves him from the next tick)
        ult_add_speed(e, x->kadd[0], x->kadd[1]);
        x->kadd[0] = x->kadd[1] = 0.0F;
    }
    for (int i = 0; i < ULT_KE_COUNT; i++) {
        const f32 *v = ult_energy_shown(&x->en[i]);
        e->kin.ch[kChannel[i]] = v3(v[0], v[1], 0.0F);
    }
    // the frame's di event reports the damage energy as it moved the fighter
    if (x->di_ev >= 0 && (u32)x->di_ev < w->hitlog.n) {
        const f32 *d = ult_energy_rec(&x->en[ULT_KE_DAMAGE]);   // (an early victim's shows the stored speed, as the record's vel does; claim ult.hit.early-victim-display)
        w->hitlog.ev[x->di_ev].launch = (Vec2){ d[0], d[1] };
    }
    x->di_ev = -1;
    e->kin.enabled = x->en_on;
}
