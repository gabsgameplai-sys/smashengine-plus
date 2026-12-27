// melee_ft_jumps.h — the fighters' own double jumps (melee_ft_jumps.c), for their rows.
#pragma once
#include "melee_specials.h"

// Kirby's and Jigglypuff's multi-jump (ref: ftCo_JumpAerialF1.c): the gate (MeleeSpecials.jump_aerial)
// and one of its states (JumpAerialF1..F5: the fighter's own msids, from its x2D0 table).
bool melee_multijump_gate(World *w, Entity *e, bool arg1);
void melee_multijump_anim(World *w, Entity *e);   // ftCo_JumpAerialF1_Anim
void melee_multijump_phys(World *w, Entity *e);   // ftCo_JumpAerialF1_Phys
void melee_multijump_coll(World *w, Entity *e);   // ftCo_JumpAerialF1_Coll
#define MELEE_MULTIJUMP_STATE(msid, name, anim_id) \
    [(msid) - MS_COUNT] = { { name, msid, -1, melee_multijump_anim, melee_jumpaerial_interrupt, melee_multijump_phys, \
                              melee_multijump_coll }, anim_id, MOVE_DEFAULT }

// Ness's double jump (ref: ftNs_JumpAerial_Enter) and Peach's and Mewtwo's (ftPe_JumpAerial_Enter,
// ftMt_JumpAerial_Enter): the gates, and the JumpAerialF/B physics they set (state_override).
bool melee_jump_aerial_ness(World *w, Entity *e, bool arg1);
bool melee_jump_aerial_rise(World *w, Entity *e, bool arg1);
const MeleeStateDef *melee_jumpaerial_override_ness(s32 msid);
const MeleeStateDef *melee_jumpaerial_override_rise(s32 msid);

// Yoshi's double jump (ref: ftYs_JumpAerial_Enter): the gate, and JumpAerialF with his turn (ftYs_JumpAerial_Anim_Cb) and
// the common JumpAerial physics (state_override).
bool melee_jump_aerial_yoshi(World *w, Entity *e, bool arg1);
const MeleeStateDef *melee_jumpaerial_override_yoshi(s32 msid);
