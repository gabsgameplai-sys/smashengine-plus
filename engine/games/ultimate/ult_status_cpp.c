// ult_status_cpp.c — wave 11e fighter rules that live in the game's C++ beside the status code (research/ultimate/status_interpreter.md section 27e).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include "ult_lua_int.h"
#include "ult_status.h"
#include "ult_hash.h"
#include "ult_work.h"
#include "ult_game.h"
#include "ult_hit.h"

// Charizard's Flare Blitz (SPECIAL_S_RUSH, 483) asks for STATUS_SPECIAL_S_FLAG_IS_STATUS_CHANGE_BLOWN: the game's C++ raises it when the rush's hitbox makes contact with a fighter (not a shield),
// and the status's loop (lua2cpp_plizardon +0xd9e0) changes to SPECIAL_S_BLOWN (485) on the next tick when it is not in a hit stop (sp_plizardon_art 517: the contact; 518: the blown status and
// its explosion article; claim ult.plizardon.blown).
void ult_cpp_inflicted(World *w, Entity *e, bool shield)
{
    UltExt *x = ult_ext(e);
    // Bayonetta's After Burner Kick, down (SPECIAL_AIR_S_D): its attack's contact with a fighter raises SW_SPECIAL_AIR_S_D_FLAG_HIT (the game's check_attack C++), and the loop's sub status
    // (fn_289f0) changes to SPECIAL_AIR_S_D_HIT at once (sp_bayonetta_abha 399 -> 400; claim ult.bayonetta.afterburner-hit)
    if (!shield && !strcmp(ult_char(w, e)->base.name, "bayonetta")) {
        bool kok, fok;
        u32 sd = ult_lua_cval("FIGHTER_BAYONETTA_STATUS_KIND_SPECIAL_AIR_S_D", &kok);
        u32 fl = ult_lua_cval("FIGHTER_BAYONETTA_STATUS_WORK_ID_SPECIAL_AIR_S_D_FLAG_HIT", &fok);
        if (kok && fok && (u32)x->status == sd) (void)ult_wk_set_flag(x, fl, true);
        return;
    }
    // Captain Falcon's Raptor Boost (SPECIAL_S, the start): its box's contact raises FIGHTER_CAPTAIN_STATUS_WORK_ID_FLAG_FALCON_KNUCKLE_HIT (C++), and the loop changes to SPECIAL_S_END
    // (the uppercut) at once (sp_captain_raptor_hit 330 -> 331; claim ult.captain.knuckle-hit); a shield's contact raises it as well (sp_captain_w55c_raptor_shield 329 -> 330)
    if (!strcmp(ult_char(w, e)->base.name, "captain")) {
        bool kok, fok;
        u32 sk = ult_lua_cval("FIGHTER_STATUS_KIND_SPECIAL_S", &kok);
        u32 fl = ult_lua_cval("FIGHTER_CAPTAIN_STATUS_WORK_ID_FLAG_FALCON_KNUCKLE_HIT", &fok);
        if (kok && fok && (u32)x->status == sk) (void)ult_wk_set_flag(x, fl, true);
        return;
    }
    // Meta Knight's Drill Rush (SPECIAL_S_RUSH, 483): a contact raises STATUS_SPECIAL_S_WORK_FLAG_HIT; the end status (SPECIAL_S_END) then plays special_air_s_finish with the hop (claim
    // ult.metaknight.rush-hit-end)
    if (!shield && x->status == 483 && !strcmp(ult_char(w, e)->base.name, "metaknight")) {
        bool ok;
        u32 id = ult_lua_cval("FIGHTER_METAKNIGHT_STATUS_SPECIAL_S_WORK_FLAG_HIT", &ok);
        if (ok) (void)ult_wk_set_flag(x, id, true);
        return;
    }
    // Pit's and Dark Pit's Upperdash Arm (SPECIAL_S, the dash): its grab box (damage 0, angle 361) makes contact and the game's C++ changes to SPECIAL_S_END (485, the uppercut with 11% damage)
    // in the next tick (sp_pit_hit 347 -> 348; claim ult.pit.upperdash-catch)
    if (!strcmp(ult_char(w, e)->base.name, "pit") || !strcmp(ult_char(w, e)->base.name, "pitb")) {
        bool sok, eok;
        // the uppercut's own contact (hit or shield) slows its motion: the status's CHECK_ATTACK line (lua2cpp_pit fn 0x1f40) calls set_speed_mul(MOTION, param_special_s.hit_speed_mul)
        // (sp_pit_hit 350: the speed -4.264 -> -0.486 over the stop; claim ult.pit.upperdash-catch)
        u32 uc = ult_lua_cval("FIGHTER_PIT_STATUS_KIND_SPECIAL_S_END", &eok);
        if (eok && (u32)x->status == uc) {
            x->mot_mul = ult_param_hash(w, e, ult_hash40("param_special_s"), 0xda5cd407dull);
            return;
        }
        if (shield) return;
        u32 sk = ult_lua_cval("FIGHTER_STATUS_KIND_SPECIAL_S", &sok);
        u32 se = ult_lua_cval("FIGHTER_PIT_STATUS_KIND_SPECIAL_S_END", &eok);
        if (sok && eok && (u32)x->status == sk) x->next_status = (s32)se;   // (the next tick, as the game's C++ after its main)
        return;
    }
    // Jigglypuff's Rollout (SPECIAL_N_ROLL / ROLL_AIR): the game's C++ changes the status to SPECIAL_N_HIT_END (the bounce off the fighter) in the tick its box makes contact; the lua loop never
    // asks (sp_purin_roll_long 468: state 487, in the air, the hit's stop; claim ult.purin.rollout-hit-end)
    if (!strcmp(ult_char(w, e)->base.name, "purin")) {
        bool rok, aok, eok;
        u32 ro = ult_lua_cval("FIGHTER_PURIN_STATUS_KIND_SPECIAL_N_ROLL", &rok);
        u32 ra = ult_lua_cval("FIGHTER_PURIN_STATUS_KIND_SPECIAL_N_ROLL_AIR", &aok);
        u32 he = ult_lua_cval("FIGHTER_PURIN_STATUS_KIND_SPECIAL_N_HIT_END", &eok);
        // (a shield contact does not end the roll: the game's Rollout goes on in SPECIAL_N_ROLL through the shield's stop, the box still up, to the stage's edge: sp_purin_roll_shield 402 .. 429; claim ult.purin.rollout-shield)
        if (!shield && rok && aok && eok && ((u32)x->status == ro || (u32)x->status == ra)) {
            ult_change_status(w, e, (s32)he);
            x->own_f0 = 1, x->stop_frame0 = x->frame;   // (the bounce's first stopped tick steps its energies once: the air brake 0.52 -> 0.4825, as Squirtle's bounce)
        }
        // Pound in the air (SPECIAL_S, 477): the contact's stop catches the status; its first stopped tick steps the stop energy's brake once (-1.3311 -> -1.1314) and the fighter creeps by
        // speed / (4 (n + 1)), as the bounce above (sp_purin_pound_air 344 / 345; claim ult.purin.pound-air-stop)
        return;
    }
    // Pikachu's and Pichu's Skull Bash (SPECIAL_S_ATTACK, 485): the game's C++ raises FLAG_SKULL_BASH_HIT when the dash's box makes contact and changes the status to SPECIAL_S_END in the same
    // tick (the lua loop never asks; sp_pikachu_skull_hit 367: state 486, anim_frame 0, in the hit stop; claim ult.pikachu.skull-bash-hit)
    if (!strcmp(ult_char(w, e)->base.name, "pikachu") || !strcmp(ult_char(w, e)->base.name, "pichu")) {
        bool sok, fok, eok;
        u32 sa = ult_lua_cval("FIGHTER_PIKACHU_STATUS_KIND_SPECIAL_S_ATTACK", &sok);
        u32 se = ult_lua_cval("FIGHTER_PIKACHU_STATUS_KIND_SPECIAL_S_END", &eok);
        u32 fl = ult_lua_cval("FIGHTER_PIKACHU_STATUS_WORK_ID_FLAG_SKULL_BASH_HIT", &fok);
        if (sok && eok && fok && (u32)x->status == sa) {
            (void)ult_wk_set_flag(x, fl, true);
            ult_change_status(w, e, (s32)se);
            // (the end status's AIR_STOP type carries the dash's gravity speed on top of the hop and the game's gravity speed stops at the hop's: 1.3 after a rising dash (carried +0.1558),
            // 1.1763 after a falling one (-0.1237); sp_pikachu_skull_hit 367, sp_pikachu_ground 526; claim ult.pikachu.skull-bash-hit)
            f32 cap = ult_param_hash(w, e, ult_hash40("param_special_s"), 0x1b12dcf08bull);
            if (x->en[ULT_KE_GRAVITY].speed[1] > cap) x->en[ULT_KE_GRAVITY].speed[1] = cap;
            if (!shield) {   // (a shield's stop holds everything still: sp_pikachu_skull_shield 366 .. 374 keeps frame 0 and the hop's 1.3 / 0.3)
                x->own_f0 = 1;   // (the end status's first stopped tick steps its energies once, as Squirtle's bounce: ult_kinetics_no_stop)
                x->stop_frame0 = x->frame;
            }
        }
        return;
    }
    if (shield || x->status != 483 || strcmp(ult_char(w, e)->base.name, "plizardon")) return;
    bool ok;
    u32 id = ult_lua_cval("FIGHTER_PLIZARDON_STATUS_SPECIAL_S_FLAG_IS_STATUS_CHANGE_BLOWN", &ok);
    if (ok) (void)ult_wk_set_flag(x, id, true);
}

// Whether the interpreted loop of a status still at its frame 0 runs through the hit stop that began in its first tick (ult_lua_main): Charizard's blown status (485) does, its explosion hits in that tick
// and the loop's self-damage goes on five times (claim ult.lua.main-in-stop-first).
bool ult_cpp_stop_loop(World *w, Entity *e)
{
    return ult_ext(e)->status == 485 && !strcmp(ult_char(w, e)->base.name, "plizardon");
}

// ref: Duck Hunt's smash statuses (claim ult.w54b.duckhunt-smash-delay): the side / down / up smash (ATTACK_S4 47, ATTACK_LW4 50, ATTACK_HI4 53) run their script on a clock five frames behind
// the motion's (FIGHTER_DUCKHUNT_STATUS_ATTACK_INT_SMASH_DELAY_FRAME is 5; the scripts set it at the frame of their first box): the boxes of frame(12 / 18 / 24) and frame(7 / 15 / 23) come
// at the motion's frame 16 / 22 / 28 and 11 / 19 / 27 (sp_duckhunt_nrm_fsmash 444, _usmash_dsmash_ftilt 437 / 445 / 453 and, from the down smash's start at frame 2, 1074 / 1082 / 1090),
// and each lives two records. The other fighters' smash scripts follow the motion's frame. Keyed on the fighter and the three statuses.
bool ult_cpp_duck_smash(World *w, Entity *e)
{
    const UltExt *x = ult_cext(e);
    return (x->status == 47 || x->status == 50 || x->status == 53) && e->kind == SM_KIND_FIGHTER && !strcmp(ult_char(w, e)->base.name, "duckhunt");
}

// Bayonetta's After Burner Kick, up (SPECIAL_AIR_S_U, special_air_s_u): the script plays the motion at twice the speed (FT_MOTION_RATE 0.5), returns to 1 at its frame 12 and sets its boxes at
// the frames 15 / 18 / 20 and clears them at 25; the game's boxes come on the frames 15 / 18 / 20 and go at 25 (sp_bayonetta_abu 375 / 378 / 380 / 385), the sim's one frame earlier: the waits
// after the rate return are measured from one frame before the motion's (the other scripts' waits are not: a fit of this one script; claim ult.bayonetta.afterburner-script)
f32 ult_cpp_script_bias(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (ult_cpp_duck_smash(w, e)) return 5.0F;   // (the script's clock is the motion's frame less 5, see ult_cpp_duck_smash)
    if (x->kinetic_type != 0x65 || x->frame < 12.0F || strcmp(ult_char(w, e)->base.name, "bayonetta")) return 0.0F;
    bool ok;
    u32 su = ult_lua_cval("FIGHTER_BAYONETTA_STATUS_KIND_SPECIAL_AIR_S_U", &ok);
    return ok && (u32)x->status == su ? 1.0F : 0.0F;
}

// Pikachu's and Pichu's Thunder in the air (SPECIAL_LW, first tick), entered falling with the stick down: the fall starts at the fighter's terminal speed (sp_pikachu_thunder_air 327: the gravity energy -0.33 -> -1.55 =
// -air_speed_y_stable, Pichu's -1.9) and holds it to the ground. The statuses' lua does not say it (the LW_HIT exec's own air hop is +0.66, special_lw_air_yspd_); the game's C++ for the
// start status was not read: a fit, claim ult.pikachu.thunder-air-fall (Tier 4)
void ult_cpp_after_main(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (e->kind != SM_KIND_FIGHTER || x->status_frame != 0 || e->situation == SM_GROUND) return;
    const char *nm = ult_char(w, e)->base.name;
    // Palutena's Counter in the air: the fall starts at the terminal speed and loses 0.01 of it a tick (sp_palutena_air 767 .. 779: -1.55, -1.54 .. -1.43 to the floor); no param carries the 0.01:
    // a fit, claim ult.palutena.counter-air-fall (Tier 4)
    if (!strcmp(nm, "palutena")) {
        bool pok;
        u32 plw = ult_lua_cval("FIGHTER_STATUS_KIND_SPECIAL_LW", &pok);
        if (!pok || (u32)x->status != plw) return;
        UltEnergy *pg = &x->en[ULT_KE_GRAVITY];
        pg->speed[1] = -ult_fp(w, e, "air_speed_y_stable");
        pg->accel[1] = 0.01F;
        return;
    }
    if (strcmp(nm, "pikachu") && strcmp(nm, "pichu") && strcmp(nm, "purin")) return;   // (purin: Rest in the air, KT_AIR_STOP, -0.98 from the first tick; sp_purin_rest_air; claim ult.purin.rest-air-fall)
    bool ok;
    u32 lw = ult_lua_cval("FIGHTER_STATUS_KIND_SPECIAL_LW", &ok);
    if (!ok || (u32)x->status != lw) return;
    UltEnergy *g = &x->en[ULT_KE_GRAVITY];
    // (only a fall with the stick pulled down, the fast fall's input, which AIR_STOP holds at the terminal speed: entered while rising, Thunder keeps the jump's speed and falls by the
    // fighter's gravity to the terminal speed, pt_dair_lw_pikachu 349 .. 383: 1.695, 1.6, 1.505 .., -1.535; pt_dair_lw_pichu 1.942, 1.802 ..; the playtest 2026-12-19 "Thunder falls too fast")
    if (strcmp(nm, "purin") && (g->speed[1] > 0.0F || x->pad.stick[1] > -0.7F)) return;
    g->speed[1] = -ult_fp(w, e, "air_speed_y_stable");
}

// --- Dark Samus, Young Link, Banjo & Kazooie (39b) -------------------------------------------------------------------------------------------------
// wave 23b: rules of Dark Samus, Young Link and Banjo & Kazooie that live in the game's C++ beside the status code (research/ultimate/status_interpreter.md section 39b).
// Banjo's Beak Bomb (SPECIAL_S_DASH): the attack's contact with a fighter raises STATUS_SPECIAL_S_FLAG_HIT_FIGHTER and counts STATUS_SPECIAL_S_INT_HIT_FIGHTER_COUNT (C++); the status's exec
// then multiplies its stop energy by speed_x_mul_on_hit (0.8) ^ count and its power by attack_mul_on_hit (0.9) ^ count and drops the flag (sp_buddy_beakhit 343: -4.18 -> -3.184 =
// -4.18 x 0.8 + the dash's 0.16 brake; claim ult.buddy.beakbomb-hit).
void ult_cpp_contact(World *w, Entity *e, bool shield)
{
    if (shield || strcmp(ult_char(w, e)->base.name, "buddy")) return;
    UltExt *x = ult_ext(e);
    bool k1, k2, k3;
    u32 st = ult_lua_cval("FIGHTER_BUDDY_STATUS_KIND_SPECIAL_S_DASH", &k1);
    u32 fl = ult_lua_cval("FIGHTER_BUDDY_STATUS_SPECIAL_S_FLAG_HIT_FIGHTER", &k2);
    u32 cn = ult_lua_cval("FIGHTER_BUDDY_STATUS_SPECIAL_S_INT_HIT_FIGHTER_COUNT", &k3);
    if (!k1 || !k2 || !k3 || (u32)x->status != st) return;
    s32 n = 0;
    (void)ult_wk_get_int(x, cn, &n);
    (void)ult_wk_set_int(x, cn, n + 1);
    (void)ult_wk_set_flag(x, fl, true);
}

// The same exec's first run, in the hit stop the contact started: the game shows the multiplied speed one tick after the contact, inside the stop (sp_buddy_beakhit 343: the stop energy 4.18 x 0.8 less
// the 0.16 brake, held for the stop's 25 ticks: the sim keeps the 0.8 x alone through the stop and its brake after it, equal from the stop's end; the game's creep of the place in the stop is not made); the sim runs a status's main in a hit stop, not its exec, so the multiplication is made here and the flag dropped
void ult_cpp_hit_stop(World *w, Entity *e)
{
    if (strcmp(ult_char(w, e)->base.name, "buddy")) return;
    UltExt *x = ult_ext(e);
    bool k1, k2, k3;
    u32 st = ult_lua_cval("FIGHTER_BUDDY_STATUS_KIND_SPECIAL_S_DASH", &k1);
    u32 fl = ult_lua_cval("FIGHTER_BUDDY_STATUS_SPECIAL_S_FLAG_HIT_FIGHTER", &k2);
    u32 cn = ult_lua_cval("FIGHTER_BUDDY_STATUS_SPECIAL_S_INT_HIT_FIGHTER_COUNT", &k3);
    bool on = false;
    if (!k1 || !k2 || !k3 || (u32)x->status != st || !ult_wk_get_flag(x, fl, &on) || !on) return;
    s32 n = 0;
    (void)ult_wk_get_int(x, cn, &n);
    f32 m = 1.0F, mul = ult_vl(w, e, "param_special_s", e->situation == SM_GROUND ? "speed_x_mul_on_hit_on_ground" : "speed_x_mul_on_hit_on_air");
    for (s32 i = 0; i < n; i++) m *= mul;
    UltEnergy *en = &x->en[ULT_KE_STOP];
    en->speed[0] *= m;
    en->speed[1] *= m;
    // (the dash never slows under dash_speed_x_min: the Beak Bomb at its minimum 2.0 keeps it through a hit, sp_buddy_art 522)
    f32 mn = ult_vl(w, e, "param_special_s", e->situation == SM_GROUND ? "dash_speed_x_min_ground" : "dash_speed_x_min_air");
    if (en->speed[0] > -mn && en->speed[0] < mn) en->speed[0] = en->speed[0] < 0.0F ? -mn : mn;
    (void)ult_wk_set_flag(x, fl, false);
}

// --- Cloud, Ike, Simon / Richter, Corrin (49b) -----------------------------------------------------------------------------------------------------
// wave 33b fighter rules that live in the game's C++ beside the status code (research/ultimate/status_interpreter.md section 49b): Cloud, Ike, Simon / Richter, Corrin.
// Ike's Quick Draw (SPECIAL_S_DASH, 486): the dash status has no hitbox and its lua loop only counts DASH_COUNT down (lua2cpp_ike +0x1bad0), but its init (+0xd6e0) makes a SEARCH sphere
// (size param_special_s special_s_hit_size 7, on the joint "rot", y special_s_hit_offset_y -2, forward special_s_hit_offset_x 11, categories fighter / item / enemy, any hit status). The game
// hands over to SPECIAL_S_ATTACK (487, the slash) as soon as the sphere touches a hurtbox (sp_ike_quick 341: Ike at -15.87 facing left, Fox standing at -36, the sphere's centre at -26.87;
// the tick before, 3.8 further back, it did not). The search is tested as Peach's Bomber's (ult_peach_search): the hurtboxes of this tick, after the hit phases (claim ult.ike.quickdraw-sense).
static bool ike_sense(World *w, Entity *e)
{
    f32 lr = (f32)e->posture.facing;
    Vec3 rot = e->posture.pos;
    if (!ult_joint_world(w, e, ult_hash40("rot"), &rot)) rot = e->posture.pos;   // (the rot joint stands at the hips: y 11.05 on Ike; the sphere's centre 9.05 up)
    Vec3 c = v3(rot.x + lr * ult_vl(w, e, "param_special_s", "special_s_hit_offset_x"), rot.y + ult_vl(w, e, "param_special_s", "special_s_hit_offset_y"), e->posture.pos.z);
    f32 size = ult_vl(w, e, "param_special_s", "special_s_hit_size");
    for (s32 vi = 0; vi < w->nentities; vi++) {
        Entity *v = &w->entities[vi];
        if (v == e || v->kind != SM_KIND_FIGHTER || v->game != SM_GAME_ULTIMATE || v->fighter.port == e->fighter.port) continue;
        UltExt *xv = ult_ext(v);
        if (!xv->in_play || xv->captured || xv->sit_none) continue;
        f32 r = ult_fp(w, v, "scale");
        for (u32 h = 0; h < v->hit.body.nhurt; h++) {
            const Hurtbox *hu = &v->hit.hurt[h];
            if (hu->state != SM_HURT_NORMAL) continue;
            if (hit_test_capsules(c, c, size, hu->wa, hu->wb, hu->radius * r)) return true;
        }
    }
    return false;
}

// after the hit phases, as Peach's Bomber search: the slash's box is in this tick's record and hits in the next (sp_ike_quick 341 / 342)
void ult_cpp_late(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (e->kind != SM_KIND_FIGHTER || x->status != 486 || x->stopped) return;
    if (strcmp(ult_char(w, e)->base.name, "ike")) return;
    if (!ike_sense(w, e)) return;
    ult_change_status(w, e, 487);
    ult_hit_place(w, e);
}
