// ssb64_math.h — the game's own math, so sim code never touches libm.
#pragma once
#include "ssb64_common.h"

#define M_PI 3.14159265358979323846f        // decomp: src/libc/math.h (a float literal)
#define M_DTOR (M_PI / 180.0f)
#define M_RTOD (180.0f / M_PI)
#define M_PI_F ((f32)M_PI)
#define M_DTOR_F(x) ((f32)((x) * (f32)M_DTOR))

// libultra gu (double-precision internals, float result)
f32 __sinf(f32 x);
f32 __cosf(f32 x);
// sqrtf is the hardware sqrt.s on the N64: IEEE correctly rounded, like __builtin_sqrtf.
static inline f32 ssb64_sqrtf(f32 x) { return __builtin_sqrtf(x); }

// decomp: src/sys/utils.c
f32 syUtilsArcTan(f32 div);
f32 syUtilsArcTan2(f32 y, f32 x);
f32 syUtilsArcSin(f32 x);
f32 syUtilsArcCos(f32 x);
// The game's LCG, with the seed passed in (the game's global sSYUtilsRandomSeed). Gameplay
// draws go through rng_gameplay (sm_world.h); this is for tests of the game's own sequence.
u16 syUtilsRandUShort(s32 *seed);

// decomp: src/lb/lbcommon.c (1024-entry table lookups)
f32 lbCommonSin(f32 angle);
f32 lbCommonCos(f32 angle);
