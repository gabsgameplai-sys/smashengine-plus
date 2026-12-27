// ult_edge_owa.h — Sephiroth's One-Winged Angel (ult_edge_owa.c)
#pragma once
#include "sm_sim.h"

bool ult_edge_owa_is(const World *w, const Entity *e);                     // a Sephiroth (Ultimate's edge)
bool ult_edge_owa_on(const World *w, const Entity *e);                     // his wing is out
void ult_edge_owa_reset(World *w, Entity *e);                              // the fighter's start: the form off, the wing hidden
void ult_edge_owa_frame(World *w, Entity *e);                              // each frame: the activation and its end
void ult_edge_owa_hit(World *w, Entity *victim, Entity *attacker, f32 dealt, f32 taken);   // a hit landed (the end point)
f32 ult_edge_owa_power(const World *w, const Entity *e);                   // his attacks' power factor (1 without the form)
f32 ult_edge_owa_fp_mul(const World *w, const Entity *e, u64 h);           // the factor on a fighter_param while the form stands
f32 ult_edge_owa_jump_mul(const World *w, const Entity *e);                // the extra jump's launch factor
void ult_edge_owa_set_light_weight(World *w, Entity *e, bool jump);        // FighterSpecializer_Edge::set_one_winged_light_weight_data
void ult_edge_owa_status_change(World *w, Entity *e);                      // a new status begins (vtable slot 43: the extra jump's flags)
