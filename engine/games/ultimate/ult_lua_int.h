// ult_lua_int.h — what the interpreter's natives share (ult_lua.c: the loader, the dispatch and the L2C runtime; ult_lua_nat.c: the engine
// modules' natives). Internal to the interpreter.
#pragma once
#include <stdint.h>
#include <string.h>

#include "ult_a64.h"
#include "ult_audit.h"
#include "ult_game.h"

// L2CValue types (main: lib::L2CValue)
enum { L2C_VOID = 0, L2C_BOOL = 1, L2C_INT = 2, L2C_NUM = 3, L2C_PTR = 4, L2C_TABLE = 5, L2C_FUNC = 6, L2C_HASH = 7, L2C_STR = 8 };
// status function lines (LUA_SCRIPT_STATUS_FUNC_*)
enum { LN_PRE = 0, LN_MAIN = 1, LN_END = 2, LN_INIT = 3, LN_EXEC = 4, LN_EXEC_STOP = 5, LN_EXEC_POST = 6, LN_EXIT = 7, LN_LEAVE_STOP = 14, LN_COUNT = 0x16 };
#define LUA_MAXST 0x400
#define MII_ST0 0x1dc   // the Miis' customize registrations: the statuses from SPECIAL_N (0x1dc) ...
#define MII_NST 0x30    // ... to the last follow-up (0x206 and a margin)
// The module accessors of the other entities (sv_battle_object::module_accessor): entity k's fake boma is boma + 0x200 * (1 + k), for k < LUA_NBOMA;
// a native called on one runs on that entity (ult_lua.c boma_hook). Object ids: 0x50000001 + the entity's index.
#define LUA_NBOMA 8
#define LUA_OBJID(k) (0x50000001u + (u32)(k))


typedef struct LuaFighter LuaFighter;

typedef struct LuaCtx {
    World *w;
    Entity *e;
    LuaFighter *f;
    UltLuaPod *pod;
    u64 agent, boma, bobj, lstate, gtobj;
    u64 enh;                          // the KineticEnergy* handles (16 bytes per energy id): ult_lua_nat.c
    Entity *art;                      // a weapon agent's call (ult_lua_wpn.c): the article it runs on (e is NULL then); the weapon natives are bound over the fighter's
    Entity *self_e;                   // while a native runs on another fighter's module accessor (ult_lua.c boma_hook): the caller's entity and pod
    UltLuaPod *self_pod;
    UltLuaVal ls[32];                 // the lua stack (index 1 = ls[0])
    int nls;
    bool setup;                       // inside the set-up call (registering)
    int tick;
    int line;                         // LuaModule::get_execute_line
    u32 last_fxh;                     // the handle the call's last effect request returned (ult_lua_fx.c emit_fx), 0 none: ult_lua.c n_w_set_int's UFX_KEEP_HANDLE
    u64 asked_playing;                // the label the call last asked SoundModule::is_playing(_status) about (answered no: ult_lua_fx.c); its play is marked USE_F_UNLESS_PLAYING
} LuaCtx;

#define CX(vm) ((LuaCtx *)(vm)->user)


#define CX(vm) ((LuaCtx *)(vm)->user)
#define NEED_ENT(vm) do { if (!CX(vm)->e) return a64_fault((vm), "native needs a fighter (called in the set-up code)"); } while (0)
#define E(vm) (CX(vm)->e)
#define W(vm) (CX(vm)->w)

// --- L2CValue access

static inline UltLuaVal rdv(UltVm *vm, u64 a)
{
    UltLuaVal v = { 0, 0, 0 };
    a64_rd(vm, a, &v, 16);
    return v;
}
static inline void wrv(UltVm *vm, u64 a, u32 type, u64 raw)
{
    UltLuaVal v = { type, 0, raw };
    a64_wr(vm, a, &v, 16);
}
static inline f32 f_of(f32 *dst, u64 raw)
{
    u32 b = (u32)raw;
    memcpy(dst, &b, 4);
    return *dst;
}
static inline u64 raw_f(f32 f)
{
    u32 b;
    memcpy(&b, &f, 4);
    return b;
}
static inline f32 as_num(UltLuaVal v)
{
    f32 f = 0.0F;
    if (v.type == L2C_NUM) f_of(&f, v.raw);
    else if (v.type == L2C_INT || v.type == L2C_HASH) f = (f32)(s64)v.raw;
    return f;
}
static inline s64 as_int(UltLuaVal v)
{
    if (v.type == L2C_INT || v.type == L2C_HASH) return (s64)v.raw;
    if (v.type == L2C_NUM) {
        f32 f;
        f_of(&f, v.raw);
        if (f != f) return 0;
        if (f >= 9.2233720368547758e18F) return INT64_MAX;
        if (f <= -9.2233720368547758e18F) return INT64_MIN;
        return (s64)f;
    }
    return 0;
}
static inline bool truthy(UltLuaVal v)
{
    switch (v.type) {
    case L2C_VOID: return false;
    case L2C_BOOL: return (s32)v.raw > 0;
    case L2C_INT: case L2C_HASH: return v.raw != 0;
    case L2C_NUM: { f32 f; f_of(&f, v.raw); return f != 0.0F; }
    default: return true;
    }
}

// main: operator== (see the header): returns the C++ bool
static inline bool v_eq(UltLuaVal a, UltLuaVal b)
{
    if (a.type == b.type) {
        switch (a.type) {
        case L2C_VOID: return true;
        case L2C_BOOL: return (u32)a.raw == (u32)b.raw;
        case L2C_NUM: { f32 x, y; f_of(&x, a.raw); f_of(&y, b.raw); return x == y; }
        case L2C_STR: return false;
        default: return a.raw == b.raw;
        }
    }
    bool ai = a.type == L2C_INT || a.type == L2C_HASH, bi = b.type == L2C_INT || b.type == L2C_HASH;
    if (a.type == L2C_VOID) return bi && b.raw == 0;
    if (b.type == L2C_VOID) return ai && a.raw == 0;
    if (ai && bi) return a.raw == b.raw;
    if (a.type == L2C_INT && b.type == L2C_NUM) { f32 y; f_of(&y, b.raw); return (f32)(s64)a.raw == y; }
    if (a.type == L2C_NUM && b.type == L2C_INT) { f32 x; f_of(&x, a.raw); return x == (f32)(s64)b.raw; }
    return false;
}


// The lua stack (sv_* natives read their arguments from it and leave their results on it)
static inline UltLuaVal sv_arg(const LuaCtx *c, int i) { UltLuaVal z = { 0, 0, 0 }; return i >= 1 && i <= c->nls ? c->ls[i - 1] : z; }
static inline void sv_ret(LuaCtx *c, UltLuaVal v) { c->nls = 0; c->ls[c->nls++] = v; }

// ult_lua.c
u32 ult_lua_cval(const char *name, bool *ok);     // a lua_const by name
void ult_tantan_check_reverse(UltExt *x);      // Min Min's FighterSpecializer_Tantan::check_attack_reverse (ult_lua_nat.c)
void ult_lua_trace_stack(UltVm *vm, const char *what);
// The missing-request audit (ult_audit.h): the native about to run (vm->last_stub) counted when it is of an effect, sound, visual or article
// family, by whether it is bound to a no-op (ult_lua_nat.c). Called only while g_ult_audit is set.
void ult_lua_audit_native(UltVm *vm);
bool ult_lua_wpn_is_nop(A64Native fn);    // the no-op natives of ult_lua_wpn.c / ult_lua.c (for the audit)
bool ult_lua_core_is_nop(A64Native fn);
u32 ult_lua_pad_flags(const Entity *e);
s32 ult_lua_exit_next(void);   // the status an end / exit line is leading to, -1 outside one     // ControlModule::get_pad_flag
u64 ult_lua_table_new(UltVm *vm, u32 cap);   // an L2CTable object in the arena
u64 ult_lua_rect_table(UltVm *vm, const f32 r[4]);   // lib::Rect::store_l2c_table: {left, right, top, bottom}
u64 ult_lua_attackdata_table(UltVm *vm, const f32 *offset);   // AttackData::store_l2c_table: {serial_hit_frame_, offset_ {x, y, z} when offset is given}
u64 ult_lua_rhombus_table(UltVm *vm, const f32 p[4][2]);   // Rhombus2::store_l2c_table: {up, down, left, right} of {x, y}
bool ult_lua_table_hash_get(UltVm *vm, u64 t, u64 key, UltLuaVal *out);   // a hash-keyed entry of an L2CTable
void ult_lua_table_set_bool(UltVm *vm, u64 t, u64 key, bool v);   // set a hash-keyed bool entry of an L2CTable (Kazap's link event answer)
u64 ult_lua_linkevent_table(UltVm *vm);      // a link event's table: its constructor callback (ult_lua_nat.c ult$linkevent_new)
extern FILE *g_ult_lua_trace;

// ult_lua_wpn.c: the natives of a weapon agent's lua (bound over the fighters' for a weapon's VM); ult_lua.c: a native run as the weapon's owner (the rider's controls)
typedef struct UltLuaNative UltLuaNative;
const UltLuaNative *ult_lua_wpn_table(size_t *n);
int ult_lua_as_owner(UltVm *vm, const char *mangled);

// ult_lua_nat.c: the natives of the engine modules, bound by mangled name
typedef struct UltLuaNative { const char *name; A64Native fn; } UltLuaNative;
const UltLuaNative *ult_lua_nat_table(size_t *n);
// ult_lua_fx.c: the status code's effect and sound requests as cosmetic events, bound before every other table (PB-MISS-AUDIT)
const UltLuaNative *ult_lua_fx_table(size_t *n);
