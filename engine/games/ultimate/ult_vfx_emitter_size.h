// Ultimate effects: the dust sets' size rule and the KO blast's star / confetti (presentation only, never sim state).
#ifndef ULT_VFX_EMITTER_SIZE_H
#define ULT_VFX_EMITTER_SIZE_H

#include <stdbool.h>
#include "sm_types.h"

// claim ult.eff.emitter-size-rule (extends ult.eff.emitter-kind): the one size rule for every effect emitter, by record word 0x8C4.
//   0x8C4 == 0: a plain sprite, key x 0x9C0 x request size WORLD units (smoke clouds, KO confetti, the KO smoke);
//   otherwise (27 / 19 / 51 / 59): a primitive plane, key x 0x9C0 x request size x ESIZE_PLANE units.
// ESIZE_PLANE is round 31b's 21 (the dust spike fans measure 20, the KO star 21 units: see the claim).
#define ESIZE_PLANE 21.0F
f32 esize_emitter_world(f32 key, f32 base, f32 size, u32 kind_8c4);

// The ground dust's cloud sprites (ef_cmn_smoke0n, 0x8C4 == 0) are the rule times ESIZE_PUFF: the clouds' billowing sheets fill about 1.4 x their quad.
// The smash cloud and the brake puff are smaller than their records say (0.64 and 0.4 of it): `fam` is 0 landing / dash / run / down, 1 smash, 2 brake.
#define ESIZE_PUFF 1.4F

// claim ult.vfx.ko-star (tier 4: ONE recording, ult30b/ko 553-557, Hero's smash KO of Fox, request size 1.19): the KO star (dead1 / dead1_Center on
// ef_cmn_dead02 and its glow deadflare1) is on screen five frames, from 6 after the request; width in world units for request size 1 (the record's keys
// 0.62 .. 1.24 over ages 9 .. 16 do not describe it: the game's frames show white 4 / 20 / 18 units, then yellow 12, then orange 9).
// `f` = frames since the star showed (0 = first); false when it is over. rgb is the star's colour, `aspect` its height / width.
bool esize_ko_star(int f, f32 *width, f32 rgb[3]);
#define ESIZE_KO_STAR_FIRST 6

#endif
