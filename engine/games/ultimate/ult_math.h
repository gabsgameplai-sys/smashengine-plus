// ult_math.h — trigonometry for the Ultimate module's sim (no libm, DESIGN §2): sin/cos by quadrant
// reduction and Taylor polynomials (as the core's quaternion code), atan2 by octant reduction and a
// minimax polynomial. Errors are below 2e-7 rad, far inside the traces' tolerances.
#pragma once
#include "sm_types.h"

#define ULT_PI 3.14159265358979323846F
void ult_sincos(f32 rad, f32 *s, f32 *c);
f32 ult_atan2(f32 y, f32 x);
