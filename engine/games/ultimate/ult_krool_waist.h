// ult_krool_waist.h — King K. Rool's belly armour, the waist shield (ult_krool_waist.c)
#pragma once
#include "sm_sim.h"

bool ult_krool_is(const World *w, const Entity *e);                      // a K. Rool (Ultimate's krool)
void ult_krool_waist_reset(World *w, Entity *e);                         // the fighter's start and each new stock: the life full, the shield down (vtable slot 7)
void ult_krool_waist_frame(World *w, Entity *e);                         // each frame: the life's recovery, the shield's requests, the break (slots 10 and 13)
void ult_krool_waist_status_change(World *w, Entity *e);                 // a new status begins (slot 43)
// The pair filter: a hit by the attacker's box `hitbox` that meets the raised waist shield is marked for the belly (no reaction, the damage x param_waist
// damage_mul); true when it is
bool ult_krool_waist_take(World *w, Entity *e, Entity *atk, s8 hitbox);
// The belly's hit (slot 72, after the marked hit's damage): the life loses the damage, the cracks and the flash; the stop of both fighters in frames (0: the hit's own),
// a break's longer one when the life runs out
s32 ult_krool_waist_hit(World *w, Entity *e, Entity *atk, f32 damage, s32 plain_stop);
