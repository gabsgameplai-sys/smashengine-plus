// sm_envonce.h — SM_ENV_ONCE("NAME"): a developer switch's getenv, read once per call site and kept.
//
// The effects and model code test dozens of debugging switches ($SM_PBND_*, $SM_ULTFX_*, ...) per particle and per joint, every
// frame. getenv walks the environment each time: about 1 us on Windows' C runtime (0.05 us on macOS), so Ultimate's effects alone
// spent up to 17 ms a frame in it on the Windows PC (research/perf/rollback_pacing.md). A switch is set before the app starts; one
// set later in the process is not seen at a site that already read it. Only for literal names, never a data path (ULT_ARC, ULTX,
// ULT_LABELS_DIR: those stay plain getenv). Thread-safe: a race reads the variable twice and keeps the same value.
#pragma once
#include <stdint.h>
#include <stdlib.h>

#define SM_ENV_ONCE(name)                                                                       \
    (__extension__({                                                                            \
        static const char *sm_env_once_v_ = (const char *)(uintptr_t)1;                         \
        const char *sm_env_once_x_ = __atomic_load_n(&sm_env_once_v_, __ATOMIC_ACQUIRE);        \
        if (sm_env_once_x_ == (const char *)(uintptr_t)1) {                                     \
            sm_env_once_x_ = getenv(name);                                                      \
            __atomic_store_n(&sm_env_once_v_, sm_env_once_x_, __ATOMIC_RELEASE);                \
        }                                                                                       \
        sm_env_once_x_;                                                                         \
    }))
