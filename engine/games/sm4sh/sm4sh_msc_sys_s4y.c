// sm4sh_msc_sys_s4y.c — rules of Yoshi's side special (Egg Roll), fitted to the Cemu recordings tests/sm4sh/sp_yoshi_s_roll*.txt
// (task R2-S4-YOSHIZELDA; claims sm4sh.yoshi.roll-*). Tried before the shared table, only for Yoshi. The statuses (his MSC, first 0x152):
// 0x153 the start (the hop, ground and air), 0x159 the roll, 0x15A its end, 0x15C the fall of the hop that lands into the roll.
#include <string.h>

#include "sm_env.h"

#include "sm4sh_fighters.h"
#include "sm4sh_msc.h"
#include "sm4sh_msc_fx.h"
#include "sm4sh_sound.h"
#include "sm4sh_status.h"

#define SYS(id, sel) (((u32)(id) << 16) | ((sel) & 0xFFFFu))

bool sm4sh_msc_s4y_fighter(const World *w, const Entity *e)
{
    if (!e || e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_SM4SH) return false;
    return !strcmp(sm4sh_char(w, e)->base.name, "yoshi");
}

// The egg shield's statuses (the guard's and the rolls out of it): GuardOn, Guard, GuardDamage, EscapeF, EscapeB
static bool egg_status(s32 s) { return s == S4ST_GUARD_ON || s == S4ST_GUARD || s == S4ST_GUARD_DAMAGE || s == S4ST_ESCAPE_F || s == S4ST_ESCAPE_B; }

void sm4sh_msc_s4y_guard_leave(World *w, Entity *e, s32 old, s32 status)
{
    if (!egg_status(old) || egg_status(status) || !sm4sh_msc_s4y_fighter(w, e)) return;
    // (the burst: his bank's 0x37, EffYoshiTamagoKakeraC, placed at TransN (joint 0) as the guard ends: mech_shield_yoshi 470, Guard -> GuardOff; the game
    // turns it by a random angle about y, not drawn here)
    u32 ev[12] = { 0 };
    const f32 one = 1.0F;
    ev[0] = S4CODE_PLACE, ev[1] = 0x03070037u, ev[2] = 0;
    memcpy(&ev[9], &one, 4);
    ev[11] = sm4sh_code_fx_handle((u32)w->tick, entity_index(w, e));
    sim_emit(w, e, S4_EV_CODE_FX, ev, 12);
}

// Yoshi Bomb's start (SpecialLw 0x155, ground correct kind 5): the floor is left from its second tick and the rise is the motion's TransN, as Pac-Man's
// Pac-Jump (sp_yoshi_lw_hit 390: in the air, 391 on the floor, 392 .. 417 in the air at the floor's height and rising to y 34.7 by 417; claim
// sm4sh.yoshi.bomb-liftoff).
bool sm4sh_msc_s4y_bomb(const World *w, const Entity *e)
{
    if (!sm4sh_msc_s4y_fighter(w, e) || !sm4sh_msc_approx(w, e)) return false;
    return sm4sh_cext(e)->status == sm4sh_char(w, e)->msc_first + 3;
}

// Yoshi Bomb's drop (0x15D) and its landing (0x15F): they end by the floor, not by the motion's end (the watchdog stands aside). So does the
// air Yoshi Bomb (SpecialAirLw 0x15E) once its main has put flag 0xE on at its motion's end (frame 19): the status drops on until the floor
// (sp_yoshi_lw_high 461 .. 474, 0x15F at 475; before, the sim's watchdog ended it into Fall at 466 and the landing's sound never played)
static bool air_bomb_dropping(const World *w, const Entity *e)
{
    return sm4sh_cext(e)->status == sm4sh_char(w, e)->msc_first + 12 && sm4sh_sflag(sm4sh_cext(e), 0xE);
}

bool sm4sh_msc_s4y_bomb_drop_status(const World *w, const Entity *e)
{
    if (!sm4sh_msc_s4y_fighter(w, e) || !sm4sh_msc_approx(w, e)) return false;
    return sm4sh_cext(e)->status == sm4sh_char(w, e)->msc_first + 11 || air_bomb_dropping(w, e);
}

// The roll's status of the fighter now (1 start, 7 roll, 8 end, 9 turn, 10 fall), or -1: only while its MSC runs the approximate special.
s32 sm4sh_msc_s4y_roll_status(const World *w, const Entity *e)
{
    if (!sm4sh_msc_s4y_fighter(w, e) || !sm4sh_msc_approx(w, e)) return -1;
    s32 r = sm4sh_cext(e)->status - sm4sh_char(w, e)->msc_first;
    return r == 1 || r == 7 || r == 8 || r == 9 || r == 10 ? r : -1;
}

// The roll's hit on a fighter slows it to the side special row's column 9 (2.1) in the hit's own tick, and it speeds up again by column 10 from the
// next (sp_yoshi_s_roll 451: 3.1 -> 2.1, 452: 2.2 .. 468: 3.1); the game's code, no native; claim sm4sh.yoshi.roll-hit
void sm4sh_msc_s4y_roll_hit(World *w, Entity *e)
{
    if (sm4sh_msc_s4y_roll_status(w, e) != 7) return;
    sm4sh_ext(e)->en[S4_KE_STOP].speed[0] = sm4sh_work_float(w, e, 0x08000009u) * (f32)e->posture.facing;
    sm4sh_work_int_set(w, e, 0x10FF0008u, 0);
}

// The roll's speed step (sm4sh_kinetics_update, and the first tick of a hit's stop, whose creep goes at the stepped speed: 452 shows 2.2 inside the stop
// the tick after the hit, 459 the stop's last tick still 2.2, 460 2.3): by the side special row's column 10 (0.1) to column 12 (3.1). The step the stop
// took is not taken again by the first tick after it (work int 0x10FF0007).
void sm4sh_msc_s4y_roll_ramp(World *w, Entity *e, bool in_stop)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (!in_stop && sm4sh_work_int(w, e, 0x10FF0007u)) {
        sm4sh_work_int_set(w, e, 0x10FF0007u, 0);
        return;
    }
    if (in_stop) sm4sh_work_int_set(w, e, 0x10FF0007u, 1);
    f32 *v = &x->en[S4_KE_STOP].speed[0];
    const f32 f = (f32)e->posture.facing, cap = sm4sh_work_float(w, e, 0x0800000Cu), step = sm4sh_work_float(w, e, 0x0800000Au);
    *v += f * step;
    if (*v * f > cap) {   // (a step past the cap is kept: the hitboxes' damage reads the ramp one step past it, roll_damage; one step only, the
        *v = cap * f;     // air's 8 off 2.8 a tick after a long capped roll, sp_yoshi_s_turn 458, R6-S4-YOSHI)
        sm4sh_work_int_set(w, e, 0x10FF0008u, 1);
    }
}

// The turn (0x15B, the game's code: its MSC asks for no change and calls no speed native). The stick held back past the turn's -0.25 on the floor turns the
// roll round on that tick, facing the new way at once, the roll's own step of that tick taken first (sp_yoshi_s_turn 418: 2.2 -> 2.3, status 0x15B,
// facing -1; no boxes through it). From the next tick the speed it began at, s0, brakes by a tenth of it a tick through 0 and back the other way
// until it is 0.8 of s0 the new way: that tick is the roll's again (0x159, its init, the boxes from its script's 4) at that speed, ramping on by
// 0.1 from the next (four recordings: s0 1.7, 2.3, 3.0, 3.1 back to 0x159 after 19, 18, 18, 19 frames at -1.53, -1.84, -2.40, -2.79, the f32
// steps of s0 - s0 x 0.1 deciding the 18 or 19; sp_yoshi_s_turn_412, _turn, _turn_425, _turn_fast).
// The roll's length runs on through it, a frame of the turn counting 0.66 of one of the roll's: sp_yoshi_s_turn_many's roll, turned five times
// and the sixth begun, ends at 579, 169 frames from the floor (73 of roll, 96 of turn), in the turn's frame 2; a roll left alone ends after 136
// (counting the turn's frames whole would end it at 546, not counting them at 642). Every step of the tick of a change (the roll's ramp into the
// turn, the turn's brake into the roll or the end) is the old status's: the sim's kinetic step runs before the main, as the game's. Claim sm4sh.yoshi.roll-turn (Tier 4, fitted).
#define ROLL_COUNT 0x10FF000Cu    // the roll's frames counted before this status, in hundredths
#define ROLL_KEEP 0x10FF000Du     // the roll comes back from its turn: its init keeps the speed (sm4sh_kinetic.c)
#define TURN_SHARE 66             // a turn frame's count, hundredths of a roll frame
#define TURN_BRAKE 0.1F
#define TURN_BACK 0.8F

static f32 turn_next(const Entity *e)
{
    const Sm4shExt *x = sm4sh_cext(e);
    const f32 d = x->roll_turn_v0 * TURN_BRAKE;
    return x->en[S4_KE_STOP].speed[0] + (f32)e->posture.facing * d;   // (braking the old way: the new facing's way)
}

void sm4sh_msc_s4y_roll_main(World *w, Entity *e)
{
    const s32 r = sm4sh_msc_s4y_roll_status(w, e);
    Sm4shExt *x = sm4sh_ext(e);
    if ((r != 7 && r != 9) || x->next_status >= 0 || e->situation != SM_GROUND) return;
    const s32 first = sm4sh_char(w, e)->msc_first;
    // (the roll ends by itself after 135 frames, the side special row's column 0 (180) x 0.75: sp_yoshi_s_roll 410 .. 545, the end from 546; no native
    // asks; a roll that bounced out of an air hop ends 5 ticks short: sp_yoshi_s_roll_air 561 where 135 would be 566; claim sm4sh.yoshi.roll-bounce)
    const f32 limit = (sm4sh_work_float(w, e, 0x08000000u) * 0.75F + 1.0F - (sm4sh_work_int(w, e, 0x10FF000Bu) ? 6.0F : 0.0F)) * 100.0F;
    const s32 count = sm4sh_work_int(w, e, ROLL_COUNT) + x->status_age * (r == 9 ? TURN_SHARE : 100);
    const f32 v = x->en[S4_KE_STOP].speed[0], f = (f32)e->posture.facing;
    if (r == 9) {   // (the tick's brake is taken: the kinetic step runs before the main)
        if (x->status_age < 1) return;
        const bool over = (f32)count >= limit;
        if (!over && v * f < TURN_BACK * x->roll_turn_v0) return;
        if (!over) {
            sm4sh_work_int_set(w, e, ROLL_COUNT, count);
            sm4sh_work_int_set(w, e, ROLL_KEEP, 1);
        }
        x->next_status = first + (over ? 8 : 7);
        return;
    }
    if ((f32)count >= limit) {
        x->next_status = first + 8;
        return;
    }
    if (sm4sh_work_int(w, e, 0x10FF0009u) == 3 || x->pad.stick[0] * f > sm4sh_cp(w, e, SM4SH_CP_TURN_STICK_X)) return;
    x->roll_turn_v0 = sm_absf(v);   // (the roll's ramp of the tick is taken)
    sm4sh_work_int_set(w, e, 0x10FF0008u, 0);   // (the step past the cap is the old way's: the roll back ramps from below it, sp_yoshi_s_turn_fast 452 .. 455: 8, 9 at the cap)
    sm4sh_work_int_set(w, e, ROLL_COUNT, count);
    e->posture.facing = (s8)-e->posture.facing;
    x->next_status = first + 9;
}

void sm4sh_msc_s4y_roll_turn_step(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (sm4sh_msc_s4y_roll_status(w, e) != 9 || e->situation != SM_GROUND || x->status_age < 1 || !((x->en_on >> S4_KE_STOP) & 1)) return;
    x->en[S4_KE_STOP].speed[0] = turn_next(e);
}

// The hitboxes' damage by the roll's speed: 6, 7 from 2.1, 8 from 2.63, 9 from 3.2 of the ramp (the cap's 3.1 and one step more), the integer the
// game sets on every box each tick (sp_yoshi_s_roll 411: 6, 416: 7, 422: 8, 427: 9; after the hit 452: 7, 464: 8, 469: 9; after a turn 2.63 is 8,
// sp_yoshi_s_turn_412 442, 2.6 is 7, sp_yoshi_s_roll 421); its first tick keeps the script's 4. Called after the speed's step. Claim sm4sh.yoshi.roll-damage
void sm4sh_msc_s4y_roll_damage(World *w, Entity *e, f32 speed)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (x->status_age < 1) return;
    const f32 u = sm_absf(speed) + 0.1F * (f32)sm4sh_work_int(w, e, 0x10FF0008u);
    const f32 d = u >= 3.15F ? 9.0F : u >= 2.615F ? 8.0F : u >= 2.05F ? 7.0F : u >= 1.48F ? 6.0F : 5.0F;
    for (u32 i = 0; i < SM_HITBOXES; i++)
        if (e->hit.hb[i].state != SM_HB_OFF) e->hit.hb[i].damage = d;
}

// The roll off the floor's end (the stick held on): the status goes on in the air with the air loop's motion (0x235, its own boxes: damage 4, bkb 43), the stop
// energy's speed on the control energy, at most column 15 (2.8) from the next tick, losing the air friction a tick, gravity from the tick after the floor is left
// to the column 9 (2.1) fall cap (sp_yoshi_s_roll_hold 468: energy 2 [3.1, 0], 469: [2.8, 0] and energy 1 [0, -0.13], 488: -2.1); claim sm4sh.yoshi.roll-air
void sm4sh_msc_s4y_roll_air(World *w, Entity *e, bool leaving)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (leaving) {   // (from the floor check, on the tick the end is passed: the record of that tick already shows the air motion and the control energy)
        if (sm4sh_work_int(w, e, 0x10FF0009u) != 0) return;
        const f32 v = x->en[S4_KE_STOP].speed[0];
        sm4sh_work_int_set(w, e, 0x10FF0009u, 1);
        sm4sh_change_motion_ex(w, e, 0x235, 0.0F, 0.0F, false);
        x->en_on &= 1u << S4_KE_DAMAGE | 1u << S4_KE_ENV_WIND | 1u << S4_KE_JOSTLE;
        for (int i = 0; i < S4_KE_COUNT; i++)
            if (i != S4_KE_JOSTLE) x->en[i].speed[0] = x->en[i].speed[1] = 0.0F;
        sm4sh_energy_reset(w, e, S4_KE_CONTROL, S4_ENERGY_OWN, v, 0.0F);
        x->en[S4_KE_CONTROL].speed[0] = v;
        sm4sh_energy_enable(e, S4_KE_CONTROL, true);
        sm4sh_energy_reset(w, e, S4_KE_GRAVITY, 0, 0.0F, 0.0F);
        sm4sh_gravity_accel(e, sm4sh_work_float(w, e, 0x08000008u));
        x->en[S4_KE_GRAVITY].stable[1] = sm4sh_work_float(w, e, 0x08000009u);
        x->en[S4_KE_GRAVITY].brake[1] = 100.0F;
        sm4sh_energy_enable(e, S4_KE_GRAVITY, true);
        return;
    }
    const s32 stage = sm4sh_work_int(w, e, 0x10FF0009u);
    if (stage == 3) {   // (the bounce: the damage of the speed it carries, 5 at 1.28 .. 1.15, sp_yoshi_s_roll_air 432)
        sm4sh_msc_s4y_roll_damage(w, e, x->en[S4_KE_CONTROL].speed[0]);
        return;
    }
    if (stage == 0) return;
    f32 *v = &x->en[S4_KE_CONTROL].speed[0];
    const f32 f = (f32)e->posture.facing;   // (the control energy brakes it by the air friction itself: 0.005 a tick)
    sm4sh_msc_s4y_roll_damage(w, e, *v);   // (in the air the boxes carry the damage of the speed of the tick before)
    if (stage == 1) {   // (the first free tick: the speed down to column 15 if it is above it; a slower roll keeps its own, braked by the air
        sm4sh_work_int_set(w, e, 0x10FF0009u, 2);   // friction: sp_yoshi_s_roll_left 421, 2.5 -> 2.495; _left12 419)
        const f32 cap = sm4sh_work_float(w, e, 0x0800000Fu);
        if (*v * f > cap) *v = cap * f;
    }
}

// The roll begun by a hop from the air lands out of its fall (0x15C) into the roll's status still in the air: the air loop's motion at once, up at 0.85 of
// the fall cap (1.785), the control energy at 0.85 of the start speed (1.275) braking by the air friction, gravity from the next tick; the floor comes
// again at the end of that arc, where the roll goes on on the ground at that speed (sp_yoshi_s_roll_air 431: energy 1 1.785, energy 2 1.28, motion 565,
// 458: on the floor, stop energy 1.15 ramping); claim sm4sh.yoshi.roll-bounce
void sm4sh_msc_s4y_roll_bounce(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    const f32 f = (f32)e->posture.facing, k = 0.85F;
    sm4sh_work_int_set(w, e, 0x10FF0009u, 3);
    sm4sh_work_int_set(w, e, 0x10FF000Au, 0);
    sm4sh_work_int_set(w, e, 0x10FF000Bu, 1);
    sm4sh_set_situation(w, e, SM_AIR);
    sm4sh_change_motion_ex(w, e, 0x235, 0.0F, 0.0F, false);
    x->en_on &= 1u << S4_KE_DAMAGE | 1u << S4_KE_ENV_WIND | 1u << S4_KE_JOSTLE;
    for (int i = 0; i < S4_KE_COUNT; i++)
        if (i != S4_KE_JOSTLE) x->en[i].speed[0] = x->en[i].speed[1] = 0.0F;
    sm4sh_energy_reset(w, e, S4_KE_CONTROL, S4_ENERGY_OWN, 0.0F, 0.0F);
    x->en[S4_KE_CONTROL].speed[0] = k * sm4sh_work_float(w, e, 0x08000006u) * f + 0.005F * f;
    sm4sh_energy_enable(e, S4_KE_CONTROL, true);
    sm4sh_energy_reset(w, e, S4_KE_GRAVITY, 0, 0.0F, 0.0F);
    sm4sh_gravity_accel(e, sm4sh_work_float(w, e, 0x08000008u));
    x->en[S4_KE_GRAVITY].speed[1] = k * sm4sh_work_float(w, e, 0x08000009u);
    x->en[S4_KE_GRAVITY].stable[1] = sm4sh_work_float(w, e, 0x08000009u);
    x->en[S4_KE_GRAVITY].brake[1] = 100.0F;
    sm4sh_energy_enable(e, S4_KE_GRAVITY, true);
}

// The bounce's end: the floor again, the roll goes on on it at the speed it carries (the stop energy, ramping from the next tick), the ground loop's motion
// (sp_yoshi_s_roll_air 458: situation 0, stop energy 1.15, motion 553, then 1.25 .. up to 3.1)
void sm4sh_msc_s4y_roll_bounce_land(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    const f32 v = x->en[S4_KE_CONTROL].speed[0] + 0.005F * (f32)e->posture.facing;   // (the landing tick's own braking not taken)
    sm4sh_work_int_set(w, e, 0x10FF0009u, 0);
    sm4sh_change_motion_ex(w, e, 0x229, 0.0F, 0.0F, false);
    x->rate = 0.0F;   // (the pose held, as the status's own)
    x->en_on &= 1u << S4_KE_DAMAGE | 1u << S4_KE_GROUND_MOVEMENT | 1u << S4_KE_ENV_WIND | 1u << S4_KE_JOSTLE;
    for (int i = 0; i < S4_KE_COUNT; i++)
        if (i != S4_KE_JOSTLE) x->en[i].speed[0] = x->en[i].speed[1] = 0.0F;
    sm4sh_energy_reset(w, e, S4_KE_STOP, S4_ENERGY_OWN, v, 0.0F);
    x->en[S4_KE_STOP].speed[0] = v;
    x->en[S4_KE_STOP].brake[0] = 0.0F;
    sm4sh_energy_enable(e, S4_KE_STOP, true);
}

// Yoshi Bomb's drop (SpecialAirLw 0x15D, kinetic 0x12): from its second tick gravity carries the fighter down at the down special row's column 0 (-5) a tick,
// the carried motion energy and the rest gone (sp_yoshi_lw_hit 418: energy 1 [0, -5], y 34.71 -> 29.71 .. ); claim sm4sh.yoshi.bomb-drop
// The air Yoshi Bomb's drop (0x15E with flag 0xE on): from the tick after the flag, its kinetic type reads 0 and gravity carries him down at the
// same -5 a tick, the rest gone (sp_yoshi_lw_high: the flag at 461, 462 y 69.04 -> 64.04, energy 1 [0, -5], kinetic type 18 -> 0); the game's code,
// no native; claim sm4sh.yoshi.bomb-air-drop
static void air_bomb_drop(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (x->kinetic_type == 0) return;   // (started)
    x->kinetic_type = 0;
    x->en_on &= 1u << S4_KE_DAMAGE | 1u << S4_KE_ENV_WIND | 1u << S4_KE_JOSTLE;
    for (int i = 0; i < S4_KE_COUNT; i++)
        if (i != S4_KE_JOSTLE) x->en[i].speed[0] = x->en[i].speed[1] = 0.0F;
    sm4sh_energy_reset(w, e, S4_KE_GRAVITY, S4_ENERGY_OWN, 0.0F, sm4sh_work_float(w, e, 0x08000000u));
    x->en[S4_KE_GRAVITY].speed[1] = sm4sh_work_float(w, e, 0x08000000u);
    sm4sh_gravity_accel(e, 0.0F);
    sm4sh_energy_enable(e, S4_KE_GRAVITY, true);
}

void sm4sh_msc_s4y_bomb_drop(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (!sm4sh_msc_s4y_fighter(w, e) || !sm4sh_msc_approx(w, e)) return;
    if (air_bomb_dropping(w, e)) {
        air_bomb_drop(w, e);
        return;
    }
    if (x->status != sm4sh_char(w, e)->msc_first + 11) return;
    // the drop that follows the ground Bomb's rise hits harder than the one begun in the air: 15 % at 60 base, 72 growth and 6.8 across where the script's box
    // has 12, 70, 68, 6.4 (sp_yoshi_lw_hit 417 against sp_yoshi_lw_air's); the game's code, no native; claim sm4sh.yoshi.bomb-ground-box
    if (x->prev_status == sm4sh_char(w, e)->msc_first + 3)
        for (u32 i = 0; i < SM_HITBOXES; i++) {
            Hitbox *hb = &e->hit.hb[i];
            if (hb->state != SM_HB_OFF && hb->damage == 12.0F) hb->damage = 15.0F, hb->bkb = 60.0F, hb->kbg = 72.0F, hb->radius = 6.8F;
        }
    if (x->status_age != 1) return;
    x->en_on &= 1u << S4_KE_DAMAGE | 1u << S4_KE_ENV_WIND | 1u << S4_KE_JOSTLE;
    for (int i = 0; i < S4_KE_COUNT; i++)
        if (i != S4_KE_JOSTLE) x->en[i].speed[0] = x->en[i].speed[1] = 0.0F;
    sm4sh_energy_reset(w, e, S4_KE_GRAVITY, S4_ENERGY_OWN, 0.0F, sm4sh_work_float(w, e, 0x08000000u));
    x->en[S4_KE_GRAVITY].speed[1] = sm4sh_work_float(w, e, 0x08000000u);
    sm4sh_gravity_accel(e, 0.0F);   // (constant: no fall speed to brake it to)
    sm4sh_energy_enable(e, S4_KE_GRAVITY, true);
}

bool sm4sh_msc_sys_s4y(Sm4shMscCtx *c, u32 id, const u32 *a, u32 n, u32 *ret)
{
    (void)ret;
    Entity *e = c->e;
    if (!sm4sh_msc_s4y_fighter(c->w, e)) return false;
    switch (SYS(id, n ? a[0] : 0)) {
    // init_settings of the roll's start (0x153: situation kept, kinetic 0x32, ground correct 7): from the ground Yoshi is in the air from that tick
    // (the probe's ground flag is down on its first record, his hop's rise at once: sp_yoshi_s_roll 380); claim sm4sh.yoshi.roll-hop
    case SYS(0x18, 5):
        if (n >= 9 && a[1] == 0xFFFFFFFFu && a[2] == 0x32 && a[3] == 7 && sm4sh_msc_s4y_roll_status(c->w, e) == 1) {
            sm4sh_work_int_set(c->w, e, 0x10FF000Au, e->situation == SM_AIR);
            sm4sh_work_int_set(c->w, e, 0x10FF000Bu, 0);   // (a hop begun in the air: its landing bounces, sm4sh_msc_s4y_roll_bounce)
            sm4sh_work_int_set(c->w, e, ROLL_COUNT, 0);
            sm4sh_work_int_set(c->w, e, ROLL_KEEP, 0);
            if (e->situation == SM_GROUND) sm4sh_set_situation(c->w, e, SM_AIR);
        }
        // the fall's init (0x15C) leaves the probe's shield size at 1 for good (it keeps its last value until a guard sets it again): the roll's
        // egg is the game's shield object, sp_yoshi_s_roll 399 (0 -> 1, still 1 at 696); claim sm4sh.yoshi.roll-shield
        if (n >= 9 && a[1] == 2 && a[2] == 0x32 && sm4sh_msc_s4y_roll_status(c->w, e) == 10) e->hit.shield.size = 1.0F;
        return false;
    // MotionModule set_frame (0x2713) of the drop's init (`12: 2713 20f`): the pose starts at frame 20 (sp_yoshi_lw_hit 417: anim_frame 20, then the motion's end 19).
    // The motion's scripts are not started again: a frame wait the jump passes is due at once (the game script's box at 19, the effect script's
    // hip drop at 19, sp_yoshi_lw_hit 417) and a relative wait counts on (the sound script's WAIT_REL 1 plays its drop sound once, at 417 as the game's
    // effect log has it; starting the scripts again at frame 20 played it twice and asked the hip drop's effect again; claim sm4sh.yoshi.bomb-set-frame)
    case SYS(0x12, 0x2713): {
        f32 fr;
        if (n < 2 || !sm4sh_msc_approx(c->w, e)) return false;
        memcpy(&fr, &a[1], sizeof fr);
        Sm4shExt *x = sm4sh_ext(e);
        const f32 d = fr - x->frame;
        x->frame = x->prev_frame = x->stop_frame0 = fr;
        x->trans = sm4sh_trans_at(c->w, e, x->motion, fr);
        static const int kThreads[] = { 0, 1, SM4SH_SOUND_THREAD };
        for (u32 k = 0; k < sizeof kThreads / sizeof kThreads[0]; k++) {
            ScriptThread *th = &e->scripts[kThreads[k]];
            if (!th->script) continue;
            if (!th->rel_wait && th->timer < 1.0e30F) th->timer -= d;
            script_step(c->w, e, th, 0.0F, fr);
        }
        sm4sh_msc_s4y_bomb_drop(c->w, e);   // (the box the motion's start made, patched at once)
        *ret = 0;
        return true;
    }
    // set_rate 0 of the roll's statuses (0x159, 0x15B, 0x15C: `12: 4 0`): the pose holds its first frame, anim_rate 0 (sp_yoshi_s_roll 410 .. 545);
    // the shared table ignores a rate that is not above 0. The egg is the pose; claim sm4sh.yoshi.roll-pose
    case SYS(0x12, 4): {
        f32 r;
        if (n < 2 || !sm4sh_msc_approx(c->w, e)) return false;
        memcpy(&r, &a[1], sizeof r);
        if (r > 0.0F) return false;
        sm4sh_ext(e)->rate = 0.0F;
        *ret = 0;
        return true;
    }
    default:
        return false;
    }
}
