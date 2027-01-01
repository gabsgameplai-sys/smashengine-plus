// brawl_math.h — Brawl's trigonometry (NW4R's lookup tables; brawl_math.c).
#pragma once
#include "sm_types.h"

#define BRAWL_PI 3.14159265358979323846F
// Angle units: an FIdx is 1/256 of a turn.
#define BRAWL_DEG_TO_FIDX(d) ((d) * (256.0F / 360.0F))
#define BRAWL_RAD_TO_FIDX(r) ((r) * (128.0F / BRAWL_PI))
#define BRAWL_FIDX_TO_RAD(f) ((f) * (BRAWL_PI / 128.0F))

void brawl_sincos_fidx(f32 fidx, f32 *s, f32 *c);
f32 brawl_sin_fidx(f32 fidx);
f32 brawl_atan2_fidx(f32 y, f32 x);
f32 brawl_atan2_rad(f32 y, f32 x);   // the libm atan2 in single precision (radians)
// The game's 1 / sqrt (rsqrtf, 0x8003DB58): frsqrte and two Newton steps in single precision (Vec2f / Vec3f::normalize use it, so a
// normalized vector's length is within an ulp of 1, not exactly 1)
f32 brawl_rsqrtf(f32 v);
// acosf by atan2 on the table (the game's is libm's); for x within [-1, 1]
f32 brawl_acosf(f32 x);
// asin / pow for Project+Ex's maths work commands (12 52 / 12 56); no libm
f32 brawl_asinf(f32 x);
f32 brawl_powf(f32 base, f32 exp);
// The game's libm sin and cos of an angle in radians (not the NW4R table): the knockback's launch vector
void brawl_sincos_rad(f32 rad, f32 *s, f32 *c);
