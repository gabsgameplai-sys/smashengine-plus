// Ultimate effects: see ult_vfx_atk_smoke.h. Presentation only. Values are fitted by eye to Eden frames (ult27/smash 316-330), marked as such.
#include "ult_vfx_atk_smoke.h"

#include <stdlib.h>
#include <string.h>

static float envk(const char *n, float d)
{
    const char *v = getenv(n);
    return v ? (float)atof(v) : d;
}

int atk_smoke_fan_count(void)
{
    return ATK_SMOKE_FAN_MAX;
}

// (fit, not decoded: the game's spikes at ticks 318-323 span 0 to ~40 degrees above the ground, the longest the flattest; the fan opens over 3 frames)
bool atk_smoke_fan_copy(int j, float age, float *ang, float *len, float *ht)
{
    if (j < 0 || j >= ATK_SMOKE_FAN_MAX) return false;
    const float open = (age + 1.0F) / envk("SM_ULTFX_FANOPEN", 3.0F);
    const float g = open > 1.0F ? 1.0F : open;
    *ang = (float)j * envk("SM_ULTFX_FANSTEP", 0.2F) * g;
    *len = 1.0F - 0.13F * (float)j;
    *ht = envk("SM_ULTFX_FANHT", 0.7F);
    return true;
}

