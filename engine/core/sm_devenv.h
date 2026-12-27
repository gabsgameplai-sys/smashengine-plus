// sm_devenv.h — the environment switches the sims read in a developer build (SM_DEV_TOOLS, CMakeLists.txt): the tests'
// fixtures, the tools' logs and a few diagnostics. A release build reads none of them: sm_dev_env is NULL there, so every
// switch takes its default branch and the sim reads no environment at all (a variable set on one machine can't desync a room).
//
// The data paths (ULT_ARC, ULTX, ULT_LABELS_DIR: where a file is, not how a rule runs) are not switches: they stay plain getenv
// in every build.
//
// Each value is read once, at the first query, and kept (the sim never walks the environment per tick); a test that sets
// one in-process calls sm_dev_env_refresh after its setenv.
//
// The switches, and why each is kept:
//   ULT_LUA, ULT_LUA_SPECIALS   which Ultimate statuses run the interpreter and which the hand ports: the suite's sp_* scenarios
//                               run with both "all", and "off" bisects a divergence between the two (ult_lua.c env_selected)
//   ULT_REBEL_FILL, ULT_CRIT_FORCE  the probe's forced draws replayed (Joker's gauge, Hero's critical): the suite's fixtures
//   ULT_WATCH                   prints chosen work values per tick, to compare with the probe's watch log (ult_meters.c)
//   ULT_LUA_CALLTRACE           the interpreter's call trace (where an interpreted status leaves the game's path)
//   ULT_LUA_STATS               the interpreter's statistics (tools/fuzz/simbench)
//   SM_ULT_AUDIT                the Ultimate audit dump at exit (ult_audit.c)
//   ULT_NRO_DIR                 a developer's folder of the lua2cpp modules (else the data.arc's)
//   SM_PARAM_OVERRIDE           a parameter's value replaced (sm_param.c; tools/test_ult_inopts.py)
//   SM_PARAM_CENSUS, SM_PARAM_CENSUS_VARS  the parameter reads counted (tools/param_census.py)
//   SM_TABUU_ATTACK             Tabuu starts that attack (the enemy test)
//   SM_ENEMY_LOG                the Subspace enemies' status log (tools/brawl_enemy_runs.py)
//   SM_SHEIK_DBG                Brawl Sheik's stick as the sim reads it (tools/brawl_sheik_chain_bake.py)
//   SM4SH_MSC_BYTECODE          Smash 4's fighters on their own bytecode (tests/sm4sh/shf/oracle.sh)
//   SM4SH_COMMON_MSC            Smash 4's common statuses on the bytecode (tools/sm4sh_common_shadow.py)
#pragma once

typedef enum SmDevEnv {
    SM_DEV_ULT_LUA, SM_DEV_ULT_LUA_SPECIALS, SM_DEV_ULT_REBEL_FILL, SM_DEV_ULT_CRIT_FORCE, SM_DEV_ULT_WATCH, SM_DEV_ULT_LUA_CALLTRACE,
    SM_DEV_ULT_LUA_STATS, SM_DEV_ULT_AUDIT, SM_DEV_ULT_NRO_DIR, SM_DEV_PARAM_OVERRIDE, SM_DEV_PARAM_CENSUS,
    SM_DEV_PARAM_CENSUS_VARS, SM_DEV_TABUU_ATTACK, SM_DEV_ENEMY_LOG, SM_DEV_SHEIK_DBG, SM_DEV_SM4SH_MSC_BYTECODE, SM_DEV_SM4SH_COMMON_MSC,
    SM_DEV_ENV_COUNT
} SmDevEnv;

#if defined(SM_DEV_TOOLS) && SM_DEV_TOOLS
// The switch's value (NULL: unset), as it was at the first query of any of them (or the last refresh).
const char *sm_dev_env(SmDevEnv v);
// Reads them all again (a test's setenv in process).
void sm_dev_env_refresh(void);
#else
static inline const char *sm_dev_env(SmDevEnv v) { (void)v; return (const char *)0; }
static inline void sm_dev_env_refresh(void) {}
#endif
