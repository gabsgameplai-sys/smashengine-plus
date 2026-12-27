// Presentation only: the body colour a fire or electric hit leaves on its victim (the game's fighter shader, not an effect package:
// Eden frames with SYS_DAMAGE_FIRE / SYS_HIT_FIRE_S suppressed still show the orange glowing body, claim ult.vfx.body-burn).
// The effect host records the hit, the model draw reads the tint. Never touches sim state.
#ifndef ULT_BODYFX_H
#define ULT_BODYFX_H
#include "sm_types.h"
// the same with the length of the hit's repeating damage effect in ticks (round 31c, claim ult.vfx.body-burn-length): the glow lasts that long plus a tail
void ult_bodyfx_hit_len(s32 ent, u64 tick, bool elec, u32 burn_ticks);
// rgb multiplies the fighter's colours; false: no tint
bool ult_bodyfx_tint(s32 ent, u64 tick, f32 rgb[3]);
// A held smash's shake (ShakeModule kind 0x516223d8b in the game, claim ult.vfx.charge-shake): the whole model's offset in x / y for this tick, from the hold's frame and its
// length; false: none. Deterministic in (tick, port), presentation only (the game's hurtboxes move with it: divergence ult.hit.charge-shake).
bool ult_charge_shake(u32 hold_frame, f32 hold_max, u64 tick, s32 port, f32 out[2]);
#endif
