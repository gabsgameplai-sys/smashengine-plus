// ult_ft_reflet.c — wave 39d (research/ultimate/status_interpreter.md section 55d): Robin's Nosferatu heal.
//
// ref: FighterSpecializer_Reflet::special_lw_heal_damage(boma) (main+0x100C010): the drain's hits add the damage they deal to the work float 0x1000008 (the C++ hit callback); the
// function turns what has gathered into the heal in 0x1000009 and empties the gather:
//   heal = gathered x p1 x 0.01 + clamp(p2 x (Robin's percent - the held fighter's percent), 0, p3)
// with p1, p2, p3 the floats special_lw_damage_recovery_basic (60), _damage_recovery (0.028) and _damage_recovery_upper_limit (8.4) of param_special_lw; a fourth, special_lw_back_attack_recovery (1.25), scales
// the result when two values of the pair multiply to more than zero (read as both facing the same way: a catch from behind, never recorded). The lua then sends the heal to the engine (event 0x148e71ec03).
// sp_reflet_nosf_heal: 60 -> 57.13056 -> 54.412025 ... (2.86944, 2.718535, 2.571857 ...: the first is 2.1 x 0.6 + 0.028 x (60 - 2.52)). Claim ult.reflet.nosferatu-heal
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ult_fighters.h"
#include "ult_game.h"
#include "ult_hash.h"
#include "ult_hit.h"
#include "ult_lua.h"
#include "ult_lua_int.h"
#include "ult_status.h"
#include "ult_work.h"

#define REFLET_HEAL_GATHER 0x01000008u
#define REFLET_HEAL_AMOUNT 0x01000009u

// A hit of Robin's drain lands: its damage (before the 1v1 multiplier: 2.0 x 1.05 fresh = 2.1 where the percent takes 2.52) is gathered for the heal.
void ult_reflet_drain_note(World *w, Entity *victim, s32 attacker, f32 dealt)
{
    if (attacker < 0 || attacker >= w->nentities || dealt <= 0.0F) return;
    Entity *a = &w->entities[attacker];
    if (a->kind != SM_KIND_FIGHTER || a->game != SM_GAME_ULTIMATE) return;
    UltExt *ax = ult_ext(a);
    if (ax->status != 490 /* SPECIAL_LW_CAPTURE */ || ax->catch_target < 0 || &w->entities[ax->catch_target] != victim) return;
    if (strcmp(ult_char(w, a)->base.name, "reflet")) return;
    f32 g = 0.0F;
    (void)ult_wk_get_float(ax, REFLET_HEAL_GATHER, &g);
    (void)ult_wk_set_float(ax, REFLET_HEAL_GATHER, g + dealt);
}

// The native: the heal of what gathered (0 when nothing has).
void ult_reflet_heal_damage(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    f32 g = 0.0F, heal = 0.0F;
    (void)ult_wk_get_float(x, REFLET_HEAL_GATHER, &g);
    if (g > 0.0F) {
        f32 p1 = ult_vl(w, e, "param_special_lw", "special_lw_damage_recovery_basic");   // (60)
        f32 p2 = ult_vl(w, e, "param_special_lw", "special_lw_damage_recovery");   // (0.028)
        f32 p3 = ult_vl(w, e, "param_special_lw", "special_lw_damage_recovery_upper_limit");   // (8.4)
        f32 other = 0.0F;
        if (x->catch_target >= 0 && x->catch_target < w->nentities) other = w->entities[x->catch_target].fighter.percent;
        f32 b = p2 * (e->fighter.percent - other);
        if (b > p3) b = p3;
        if (b < 0.0F) b = 0.0F;
        heal = g * p1 * 0.01F + b;
        // a fighter caught from behind (both face the same way; the two virtual calls the function multiplies) gives special_lw_back_attack_recovery (1.25) times the heal: read off the code, not seen in a recording
        if (x->catch_target >= 0 && x->catch_target < w->nentities && (f32)w->entities[x->catch_target].posture.facing * (f32)e->posture.facing > 0.0F) heal *= ult_vl(w, e, "param_special_lw", "special_lw_back_attack_recovery");
        (void)ult_wk_set_float(x, REFLET_HEAL_GATHER, 0.0F);
    }
    (void)ult_wk_set_float(x, REFLET_HEAL_AMOUNT, heal);
}

// ref: sv_battle_object::notify_event_msc_cmd(0x148e71ec03, heal, 1, ...) from Robin's SPECIAL_LW_CAPTURE exec once the heal is above zero: the C++ takes the amount off Robin's percent (not below 0)
void ult_reflet_heal_apply(World *w, Entity *e, f32 heal)
{
    (void)w;
    if (heal <= 0.0F) return;
    e->fighter.percent -= heal;
    if (e->fighter.percent < 0.0F) e->fighter.percent = 0.0F;
}
