#include <stdio.h>
#include "ssb64_math.h"
int main(void) {
    s32 seed = (s32)415139642u;
    for (int n = 1; n <= 100000; n++) {
        syUtilsRandUShort(&seed);
        if ((u32)seed == 3884216597u) { printf("reached tick-150 seed after %d draws\n", n); break; }
        if ((u32)seed == 3403800452u) { printf("reached tick-270 seed after %d draws\n", n); break; }
    }
    seed = (s32)3884216597u;
    for (int n = 1; n <= 100000; n++) { syUtilsRandUShort(&seed); if ((u32)seed == 3403800452u) { printf("150 -> 270 seed: %d draws\n", n); break; } }
    printf("sin(1)=%.9g cos(1)=%.9g atan2(1,2)=%.9g lbsin(1)=%.9g\n", __sinf(1.0f), __cosf(1.0f), syUtilsArcTan2(1, 2), lbCommonSin(1.0f));
    return 0;
}
