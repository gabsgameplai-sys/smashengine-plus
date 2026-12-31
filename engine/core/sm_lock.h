// sm_lock.h — process-wide lock hooks for importer-side state that threads share (FRONTEND §3.5
// "Async import"). The core has no threads of its own and no platform layer: the app's importer
// (engine/frontend/app/importer.c) installs a lock function backed by its mutexes, and until it does
// every call here is a no-op (the tools and tests are single-threaded).
//
// Domains: a game's (SmGame: its disc or archive handle, its loader singletons and scratch state),
// or SM_LOCK_CACHE for the import cache's own process-wide state (sm_cache.c). The installed lock
// must be recursive. Never sim code: nothing a tick runs takes a lock.
#pragma once
#include "sm_types.h"

#define SM_LOCK_CACHE 15
// The game library's (engine/frontend/library.c): its entry table (held briefly by any thread), and the
// domain its import jobs run in (the importer holds a job's domain for the whole job, so one at a time).
#define SM_LOCK_LIBRARY 14
#define SM_LOCK_LIBRARY_JOBS 13
// Smash 4's .wua reader (sm4sh_wua.c: its block cache, its decompression buffer and its file position), held for one
// block's read by whichever thread reads. Below the game's domain, not instead of it: the main thread reads the archive
// for the HUD, the signs, the names and the effects without taking SM_GAME_SM4SH, while importer jobs read it under it.
#define SM_LOCK_SM4SH_WUA 12

typedef enum SmLockOp { SM_LOCK_OP_UNLOCK, SM_LOCK_OP_LOCK, SM_LOCK_OP_TRY } SmLockOp;
// Returns whether the domain is held (SM_LOCK_OP_TRY; true for the others).
typedef bool (*SmLockFn)(void *user, s32 domain, SmLockOp op);
// Install (NULL: back to no-ops). Before any second thread exists.
void sm_lock_install(SmLockFn fn, void *user);
void sm_lock(s32 domain);
void sm_unlock(s32 domain);
// Take the domain only if it's free (or this thread holds it): true when taken (unlock it then). The main
// thread's way into a domain an importer job may hold for long.
bool sm_trylock(s32 domain);
