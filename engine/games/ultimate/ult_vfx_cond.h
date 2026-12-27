// Ultimate effects: effect-script conditions (presentation only, never sim state).
#ifndef ULT_VFX_COND_H
#define ULT_VFX_COND_H

#include <stdbool.h>

#include "ult_game.h"

// claim ult.vfx.script-conditions: the fighters' effect scripts (ult_vfx.c's scan_script) branch on the fighter's facing (`if get_value_float(self, SO_VAR_FLOAT_LR) < 0`: 691 of
// the extracted effect scripts' 2900 non-guard conditions, 78 fighters), the costume colour, status flags / ints and a few fighter categories. The walk used to take every one as true
// (the first branch of every chain). ult_vcond_begin names the fighter whose script is walked; ult_vcond_if is called with a SOP_GAME ULT_SOP_IF op's words after the op id
// (crc, target, flags, argument pairs) and returns 1 (the then block runs), 0 (the else side runs: jump to the op's target) or -1 (the condition is not one we evaluate: taken as true,
// as before). The tests that were taken as true and are not any more are counted in vcond_stats (for the divergence's table).
void ult_vcond_begin(const World *w, const Entity *e);
int ult_vcond_if(const unsigned int *args, unsigned int nargs);
// PB-W-UFX-ENDS (claim ult.vfx.script-condition-once): the game tests a condition once, when its script reaches it; the walk re-reads the script from the top every tick and
// tested a past condition again on today's state (Pikachu's / Pichu's Thunder hit: the flag branch's EFFECT_OFF_KINDs, 7 and 30 frames on, were never reached once
// KAMINARI_ATTACK_HIT was off). ult_vcond_if_at tests it now when its time t lies in the frames this walk advanced over (t > lo) or when it has no answer kept, keeps the answer
// (per fighter, script and op), and gives the kept one for a time already past. A new instance of the motion passes the op in its window again first, replacing the answer.
int ult_vcond_if_at(const void *script, unsigned int pc, float t, float lo, const unsigned int *args, unsigned int nargs);

// claim ult.vfx.request-rotation: a script effect's rotation arguments (EFFECT / EFFECT_FOLLOW ..., degrees, the effect's own x / y / z turned in the order x, y, z about the
// effect's local axes) turn the effect's frame: `ax` (three world-space unit axes, the effect's x, y, z) is replaced by the turned axes. Camera-facing particles do not read the frame;
// the particles that lie in a plane of it (0x8AA kinds 4 and 6) do. Not for the hit requests (their rotation is radians and handled by their own code).
void ult_vfx_axes_turn(const float rot_deg[3], float ax[3][3]);

// claim ult.eff.emitter-size: the size of a camera-facing sprite of an emitter record `d` (key x, key y: the scale key's values at the particle's age; `size`: the request's size).
// The record's 0x8C4 word tells two kinds apart (ef_common: 0x8C4 = 0 with 0x8CC = -1 on 688 emitters, 27 / 19 / 51 / 59 with 0x8CC = 0 on the other 648): a plain
// sprite sized in world units, width = key x 0x9C0 x size x 1.67 (down smoke 9 x 1.67 = the 15 fitted, the landing / run / dash smokes' 5 .. 14), and a primitive-plane
// particle (flares, rings, flashes, crowns, the strips) where 0x9C0 is a multiplier of a primitive about 21 units across (the electric ring 0.8 -> 17, its star 0.9 -> 19: the
// game's 2.5 x the old 5 x key). Writes *w / *h and returns true when the record has the word set; sizes of 9C0 <= 0 count as 1. A guess for the constants, fitted by eye
// (round 31b), not a decoding of the record's shader.
bool ult_vfx_emitter_wh(const unsigned char *d, float key_x, float key_y, float size, float *w, float *h);

#endif
