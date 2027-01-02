// ult_lua.h — Ultimate's status code run from the game's own lua2cpp modules on the AArch64 interpreter
// (ult_a64.h), with the engine API they call (lua_bind modules, L2CValue, the lua stack) bound as native
// thunks onto the ult_* systems. The pilot of research/ultimate/status_interpreter.md.
//
// What runs where: the fighter's status functions (pre, init, exec, main, the loop its main shifts to,
// end) are looked up in the table its set-up code registers (sv_set_status_func) and called through the
// interpreter; everything they touch outside their own registers is the sim's: work variables, kinetic
// energies, motion, status, controls. The interpreter keeps nothing between calls except the loaded,
// read-only module images and the registered table (an asset, like Smash 4's Sm4shMscFile); the two things
// the generated code keeps in its agent object (the global table, a few pointers) are in the entity's
// UltLuaPod and copied in and out around each call, so snapshots and rollback see them.
//
// On by default since 2026-11-02 (claim ult.lua.default-on): ULT_LUA unset = "all" (Steve and the catches of a mixed match stay the hand port's),
// ULT_LUA=off (0, none) runs the hand ports alone (ult_ft_fox.c over the shared code, the fallback and the old reference), ULT_LUA=fox,... selects fighters. The modules are read from the
// game's data.arc (prebuilt:/nro/release; in a developer build, a dump's nro folder first when there is one: ULT_NRO_DIR,
// ult_lua.c nro_dir); labels from the import
// cache (ULT_LABELS_DIR).
#pragma once
#include "ult_game.h"

// Load a fighter's module ahead of its first status call (the app, during LOADING: docs/PLAYTEST.md "Our app's load"). It fills
// the same per-process cache of loaded modules the first call would (nothing a World or a snapshot holds), so the match runs the
// same; only its first tick is shorter (100-600 ms of module loading and set-up). The fighter by its kind name (kUltKindNames); one
// ULT_LUA leaves to its hand port loads nothing; its other forms (ult_bodies' FORM bodies) are loaded with it. Not thread-safe: the thread that runs the sim, between ticks.
void ult_lua_prewarm(const char *fighter);
// The fighter's weapons' agents (ult_article_fighter_agents) loaded now too, so a weapon's first appearance in the match (or in a
// rollback's resimulation) doesn't load one in its tick: 10-13 ms each on a fast machine (research/perf/rollback_pacing.md); its other
// forms' weapons too (Mythra's with Pyra's).
void ult_lua_prewarm_weapons(const char *fighter);
// The agent's module is loaded and set up now (tests: the cache keeps at most ULT_LUA_KEEP agents, unloading the least recently used).
bool ult_lua_loaded(const char *agent);
int ult_lua_agents(void);   // agents loaded now
// GroundModule::correct(kind): the status code's native and the game scripts' macros::CORRECT (ult_lua.c)
void ult_ground_correct(World *w, Entity *e, s32 kind);
// The status's lines for a fighter run from lua: false when its module registers none for the status.
bool ult_lua_has(World *w, const Entity *e, s32 status);
bool ult_lua_owns(World *w, const Entity *e, s32 status);   // in scope (a pre or init without a main counts)
// Whether the status is a common one the interpreter runs for this fighter (ult_status.c dispatches on it).
bool ult_lua_common_has(const World *w, const Entity *e, s32 status);
bool ult_lua_runs_dead(const World *w, const Entity *e);   // the Dead status's init runs interpreted for this fighter (its KO blast and sounds come from there)
// A status change: pre (keep masks into *keep_flags / *keep_ints), then (ult_lua_enter) init and main.
bool ult_lua_pre(World *w, Entity *e, s32 status, u32 *keep_flags, u32 *keep_ints, u32 *keep_floats);
s32 ult_lua_pre_cliff_kind(const Entity *e);
void ult_lua_pre_cliff_clear(Entity *e);
bool ult_lua_enter(World *w, Entity *e, s32 status);
bool ult_lua_exec(World *w, Entity *e);
bool ult_lua_main(World *w, Entity *e);
bool ult_lua_exec_stop(World *w, Entity *e);
void ult_lua_exit(World *w, Entity *e, s32 status, s32 next);
// A status line the engine drives around a hit stop: 5 (EXEC_STOP, each frame of the stop), 6 (EXEC_POST), 14 (LEAVE_STOP, the stop's end). False when the
// status has none (or is not interpreted).
bool ult_lua_stop_line(World *w, Entity *e, int line);
bool ult_lua_check_attack(World *w, Entity *e, bool shield);   // the status's CHECK_ATTACK line, once per contact (ult_damage.c resolve_attacker)
bool ult_lua_map_correction(World *w, Entity *e);   // the status's MAP_CORRECTION line (line 8), Kirby's Stone only (ult.kirby.stone-fall)
bool ult_lua_fix_camera(World *w, Entity *e);       // the status's FIX_CAMERA line (line 9), Fire Fox's charge only (ult.fox.firefox-decide)

// Weapon agents (ult_lua.c, natives in ult_lua_wpn.c; status_interpreter.md 26a): an article whose weapon agent is in its fighter's module (ULT_LUA selects the fighter) runs
// its own statuses' lines. has: the agent registers the status; pre (the keep masks in *keep) and enter (init + main) when the article changes status; loop each update
// after (exec, the substatus, the loop the main shifted to); exit when it leaves a status. The article model's hooks the natives call are in ult_article.h.
bool ult_lua_wpn_pre(World *w, Entity *art, s32 status, u32 *keep);
bool ult_lua_wpn_enter(World *w, Entity *art, s32 status);
bool ult_lua_wpn_loop(World *w, Entity *art);
void ult_lua_wpn_exit(World *w, Entity *art, s32 status, s32 next);

// Statistics for tools (ultimatesim --lua2cpp-stats): calls, instructions, natives, nanoseconds.
typedef struct UltLuaStats {
    u64 calls, insns, natives, ns;
    u64 max_insns;          // the largest single call
} UltLuaStats;
// The report: per status line instructions and time, the worst tick, the distinct natives reached (NATIVE <mangled> lines).
void ult_lua_stats_print(FILE *f, long ticks);
// Turn the statistics on (ultimatesim --lua2cpp-stats; the environment's ULT_LUA_STATS=1 too): the time per call, the distinct natives reached and the
// layout probe's field watch cost the interpreter a share of every call, so they are off unless asked for. Call it before the first fighter loads.
// Nothing the sim computes depends on them.
void ult_lua_stats_enable(bool on);
// Native-call trace (each tick's native calls, like sm4shsim --msc-trace); NULL off.
void ult_lua_set_trace(FILE *f);
// The natives' names an interpreted run reached and the engine binds (for the survey / the report).
void ult_lua_report_natives(FILE *f);
// A lua_const's name by prefix and value (NULL: none, or the constants not loaded yet). Presentation-safe: it never loads them.
const char *ult_lua_cname(const char *prefix, u32 val);
