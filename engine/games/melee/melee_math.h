// melee_math.h — the trig Melee's sim uses, ported so the sim needs no libm (DESIGN §2).
//
// sinf/cosf are MSL's (melee src/MSL/trigf.c: a polynomial on x·4/π with quadrant tables);
// atanf/atan2f/acosf are the game's own (melee src/melee/lb/lbtrigf.c). The ports are the same
// expressions in f32 without PowerPC fused multiply-adds, so results can differ from the game
// in the last bit (research/melee/divergences.toml: melee.float.fma).
#pragma once
#include "sm_types.h"

#define MELEE_PI 3.14159265358979323846
#define MELEE_PI_2 1.57079632679489661923

f32 melee_sinf(f32 x);
f32 melee_cosf(f32 x);
f32 melee_atanf(f32 x);
f32 melee_atan2f(f32 y, f32 x);
f32 melee_acosf(f32 x);

// MSL's sqrtf (melee src/MSL/math_ppc.h): Newton on frsqrte for x > 0, and x itself otherwise, so a
// negative argument comes back negative instead of NaN (the dynamics' collider avoidance relies on
// it when a link starts inside a sphere's margin).
static inline f32 melee_sqrtf(f32 x) { return x > 0.0F ? sm_sqrtf(x) : x; }
