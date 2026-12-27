// sm_devenv.c — the developer build's environment switches, read once (sm_devenv.h).
#include "sm_devenv.h"

#if defined(SM_DEV_TOOLS) && SM_DEV_TOOLS
#include <stdbool.h>
#include <stdlib.h>

static const char *const kNames[SM_DEV_ENV_COUNT] = {
    [SM_DEV_ULT_LUA] = "ULT_LUA", [SM_DEV_ULT_LUA_SPECIALS] = "ULT_LUA_SPECIALS", [SM_DEV_ULT_REBEL_FILL] = "ULT_REBEL_FILL",
    [SM_DEV_ULT_CRIT_FORCE] = "ULT_CRIT_FORCE", [SM_DEV_ULT_WATCH] = "ULT_WATCH", [SM_DEV_ULT_LUA_CALLTRACE] = "ULT_LUA_CALLTRACE",
    [SM_DEV_ULT_LUA_STATS] = "ULT_LUA_STATS", [SM_DEV_ULT_AUDIT] = "SM_ULT_AUDIT", [SM_DEV_ULT_NRO_DIR] = "ULT_NRO_DIR",
    [SM_DEV_PARAM_OVERRIDE] = "SM_PARAM_OVERRIDE", [SM_DEV_PARAM_CENSUS] = "SM_PARAM_CENSUS",
    [SM_DEV_PARAM_CENSUS_VARS] = "SM_PARAM_CENSUS_VARS", [SM_DEV_TABUU_ATTACK] = "SM_TABUU_ATTACK", [SM_DEV_ENEMY_LOG] = "SM_ENEMY_LOG",
    [SM_DEV_SHEIK_DBG] = "SM_SHEIK_DBG", [SM_DEV_SM4SH_MSC_BYTECODE] = "SM4SH_MSC_BYTECODE", [SM_DEV_SM4SH_COMMON_MSC] = "SM4SH_COMMON_MSC",
};
static const char *s_val[SM_DEV_ENV_COUNT];
static bool s_read;

void sm_dev_env_refresh(void)
{
    for (int i = 0; i < SM_DEV_ENV_COUNT; i++) s_val[i] = getenv(kNames[i]);
    s_read = true;   // (two threads racing here store the same pointers)
}

const char *sm_dev_env(SmDevEnv v)
{
    if (!s_read) sm_dev_env_refresh();
    return (unsigned)v < SM_DEV_ENV_COUNT ? s_val[v] : NULL;
}
#endif
