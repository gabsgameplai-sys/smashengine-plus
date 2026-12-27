// Ultimate effects: movement / attack dust leftovers (presentation only, never sim state).
#ifndef ULT_VFX_ATK_SMOKE_H
#define ULT_VFX_ATK_SMOKE_H

#include <stdbool.h>

#define ATK_SMOKE_FAN_MAX 5

// claim ult.vfx.attack-smoke-fan: a smash attack's spike streak (SYS_ATK_SMOKE's ef_cmn_impact05_ani emitters) is a fan that rises from the back foot,
// not one long flat band. Copy j of atk_smoke_fan_count() is turned about the foot by *ang (radians, rising away from the fighter) and scaled by *len in length
// and *ht in thickness. `age` counts frames since the request; false when `j` is out of range.
int atk_smoke_fan_count(void);
bool atk_smoke_fan_copy(int j, float age, float *ang, float *len, float *ht);


#endif
