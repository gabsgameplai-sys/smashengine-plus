// ult_a64.h — a user-mode AArch64 interpreter and NRO loader for Ultimate's status code
// (research/ultimate/status_interpreter.md; the pilot). Our own code: it reads the user's lua2cpp_*.nro
// modules at run time and executes them over a flat guest address space; nothing translated is stored.
//
// Guest memory is a handful of regions (16 MB each, guest address = region << 24 | offset):
//   1, 2, 3 module images (common, the fighter's, spare), read-only after the relocations
//   4       data objects the imports name (const table, NIL, singleton cells): read-only
//   5       stack            6 arena (operator new, L2C temporaries, the agent object): per call
//   0xF     native stubs: a call or jump into it runs the host function bound to that import
// Nothing persists in the VM between calls except the loaded images: the caller resets the arena and
// stack each call, and every value the sim keeps lives in the entity's POD behind the natives.
//
// Determinism: scalar f32/f64 follow IEEE under -ffp-contract=off; no libm; no host-dependent ops.
#pragma once
#include <stdio.h>

#include "sm_types.h"

#define A64_REGION_SHIFT 24
#define A64_REGION_SIZE (1u << A64_REGION_SHIFT)
#define A64_NREGIONS 16
#define A64_R_COMMON 1
#define A64_R_FIGHTER 2
#define A64_R_DATA 4
#define A64_R_STACK 5
#define A64_R_ARENA 6
#define A64_R_STUB 0xF
#define A64_BASE(r) ((u64)(r) << A64_REGION_SHIFT)
#define A64_RET_MAGIC (A64_BASE(A64_R_STUB) | 0xFFFC0u)   // x30 on entry: returning here ends the call

typedef union A64Vec {
    u8 b[16];
    u32 w[4];
    u64 d[2];
    f32 f[4];
    f64 df[2];
} A64Vec;

typedef struct A64Region {
    u8 *mem;
    u32 size;
    bool writable;
} A64Region;

#define A64_DIRTY_PAGE_SHIFT 10
#define A64_DIRTY_WORDS 8   // (512 pages of 1 KB: a template past 512 KB is copied whole each call)

typedef struct UltVm UltVm;
// A native: runs with the guest registers as the call left them (x0..x7, v0..v7), leaves its result in x0 / v0
// (and x1 for a 128-bit result). Returns 0, or nonzero to stop the call (vm->fault is set).
typedef int (*A64Native)(UltVm *vm);

typedef struct A64Sym {
    char *name;      // mangled
    u64 addr;        // guest address
    u32 size;
} A64Sym;

typedef struct A64Mod {
    char name[40];
    int region;      // its image's region
    u8 *img;
    u32 img_size;
    u32 text_off, text_size;
    A64Sym *defined; // exported (defined) symbols, sorted by name
    int ndefined;
    u32 nimports;    // GOT slots naming an import
    u32 nrelocs;
} A64Mod;

typedef struct A64Stub {
    char *name;      // mangled import name
    A64Native fn;    // NULL: a missing native
    u32 calls;       // times called since the last reset (statistics)
    s16 aud;         // the missing-request audit's class of it (ult_lua_audit_native): 0 not yet, -1 a family it doesn't watch
} A64Stub;

struct UltVm {
    A64Region reg[A64_NREGIONS];
    A64Mod mod[3];
    int nmod;
    A64Stub *stub;
    int nstub, stub_cap;
    int *stub_hash;  // the stubs by name (open addressing, FNV-1a; a slot holds the stub's index + 1), 2 x stub_cap slots
    // the stubs called since the statistics last read them (their A64Stub.calls went from 0): the report's walk visits these, not every stub
    int *stub_hit;
    int nstub_hit;
    // data objects (region 4): bump allocated at load
    u32 data_top;
    u64 zero_vec;    // a zeroed 16-byte data object a native hands out (BattleObjectWorld::gravity_pos), 0 until first asked
    // symbol resolvers
    A64Native (*find_native)(const char *mangled, void *user);          // NULL: none
    bool (*find_data)(UltVm *vm, const char *mangled, u64 *addr, void *user);   // a data import's address
    void *resolver_user;
    // --- registers
    u64 x[32];
    u64 sp;
    u64 pc;
    A64Vec v[32];
    u32 nzcv;        // bits 31..28
    // the arena's template tracking (ult_lua.c ctx_runtime): while tmpl_on names the template last laid over the arena, every write into arena
    // bytes [0, track_top) marks its 1 KB page in `dirty`, so the next call puts back only those pages. A raw write to the arena past these
    // helpers (a nested call's restore) clears tmpl_on: the next call copies the whole template.
    const void *tmpl_on;
    u32 track_top;
    // the lowest stack offset written since a64_call last zeroed the stack's top (the next call zeroes only from there up); a raw write
    // to the stack (a nested call's restore) sets it to 0
    u32 stack_low;
    // ult_lua.c tab_slot's memo: (table, key type, key) -> the entry's index, checked against the entry itself at each use (a table's keys are
    // distinct and only appended, so an entry that matches is the one a scan would find)
    struct { u64 t, key; u32 ktype, idx; } tcache[256];
    u64 dirty[A64_DIRTY_WORDS];
    // --- per call
    u64 insns;       // instructions run this call
    u64 budget;      // 0: unlimited
    u64 total_insns, total_calls;
    u32 arena_top;   // bump allocator in region 6 (offset)
    const char *fault;
    char fault_buf[400];
    u64 fault_pc, fault_lr, fault_bt[6];
    int fault_nbt;
    int last_stub;   // the stub being run
    void *user;      // the caller's context for natives
    bool image_writable; // the module images' data may be written (set-up code only: lazily filled tables; nothing persists after)
    // runtime calls: a store into the module images' data (a status init filling a static table lazily, Mr. Game & Watch's Judge, claim ult.a64.image-undo) is allowed and logged, and
    // a64_undo_image puts the old bytes back at the next call's start, so nothing persists (the pointers such a static holds point into the call's arena)
    bool image_undo;
    int n_undo;
    struct { u64 addr; u8 len; u8 old[32]; } undo[64];
    bool soft_missing;   // a call of an unbound import returns 0 (set-up code) instead of stopping
    void (*on_missing)(UltVm *vm, const char *name);
    void (*native_hook)(UltVm *vm, int phase);   // around every native call: 0 before (arguments in x0..), 1 after
    // layout probes (a research aid): the guest's own loads and stores into these objects, by 8-byte slot (1 read, 2 written)
    struct { u64 lo, hi; u8 seen[0x80]; } watch[4];
    int nwatch;
    FILE *trace;     // every native call (name and first arguments) when set
    bool trace_calls;   // with trace: every call between guest functions too (bl / blr), by symbol
    const A64Sym **by_addr;   // the modules' defined symbols by address (built when the call trace first needs them)
    int n_by_addr;
    bool trace_mem;  // report the first access to an unmapped / unusual region
    u64 depth;       // calls in progress (statistics)
};

// A Virtual machine with its memory regions allocated (stack 256 KB, arena 4 MB, data 1 MB).
UltVm *a64_new(void);
void a64_free(UltVm *vm);

// Load an NRO file's bytes as module `slot` (0 common, 1 fighter) into region slot+1. Relocations are applied;
// imports bind in this order: a symbol an earlier module defines, then vm->find_native, then vm->find_data
// (a data import), else a stub that faults with "missing native NAME" when it is called. NULL with err.
A64Mod *a64_load_nro(UltVm *vm, int slot, const char *name, const u8 *bytes, u32 size, char *err, size_t errlen);
const A64Sym *a64_find_sym(const A64Mod *m, const char *mangled);
// The first module as a64_load_nro loaded it (slot 0) and all the load changed in the VM (the image, the defined symbols, the
// stubs and their index, the data region's objects): taken after the load, laid into another VM in the state the first was in
// before it (a64_new, then the same data objects allocated and filled), which then holds the same bytes as if it had loaded the
// module itself. ult_lua.c loads lua2cpp_common so (8.5 MB of relocations, about 7 ms) once per kind of agent instead of
// once per agent. a64_mod0_differs names the first part that differs (NULL: none), for the check mode.
typedef struct A64Mod0Snap A64Mod0Snap;
A64Mod0Snap *a64_mod0_take(const UltVm *vm);
void a64_mod0_free(A64Mod0Snap *t);
bool a64_mod0_apply(UltVm *vm, const A64Mod0Snap *t);
const char *a64_mod0_differs(const UltVm *vm, const A64Mod0Snap *t);
// Reverse lookup of a stub address: its import name (NULL if not a stub).
const char *a64_stub_name(const UltVm *vm, u64 addr);
// The address of the stub that runs the native `name` (a guest function pointer to engine code: a table's callback).
u64 a64_stub_addr(UltVm *vm, const char *name);

// Data objects for imports (region 4): allocate n zeroed bytes (aligned 16) and return the guest address (0: full).
u64 a64_data_alloc(UltVm *vm, u32 n);

// Memory access from natives (return false / do nothing on an unmapped address, setting vm->fault).
// The common case (the range inside one mapped region; a write to a writable one) is inline: a64_host. Everything else (an
// unmapped address, a write into a module image: allowed in the set-up code, logged for a64_undo_image at run time, else a
// fault) takes the out-of-line path, which does what it always did.
void *a64_ptr_slow(UltVm *vm, u64 addr, u32 len, bool write);
bool a64_rd_slow(UltVm *vm, u64 addr, void *dst, u32 len);
bool a64_wr_slow(UltVm *vm, u64 addr, const void *src, u32 len);
// Mark arena bytes [off, off + len) written (the template tracking above; len >= 1).
static inline void a64_mark_arena(UltVm *vm, u64 off, u32 len)
{
    if (off >= vm->track_top) return;
    u64 p0 = off >> A64_DIRTY_PAGE_SHIFT, p1 = (off + len - 1) >> A64_DIRTY_PAGE_SHIFT;
    if (p1 >= (u64)A64_DIRTY_WORDS * 64) p1 = (u64)A64_DIRTY_WORDS * 64 - 1;
    for (u64 p = p0; p <= p1; p++) vm->dirty[p >> 6] |= 1ull << (p & 63);
}
// The host bytes of guest [addr, addr + len) when they lie in one mapped region (a write: a writable one), else NULL. No fault.
// A write into the arena is marked for the template tracking.
static inline u8 *a64_host(UltVm *vm, u64 addr, u32 len, bool write)
{
    const u64 r = addr >> A64_REGION_SHIFT, off = addr & (A64_REGION_SIZE - 1);
    if (r >= A64_NREGIONS) return NULL;
    const A64Region *g = &vm->reg[r];
    if (!g->mem || off + len > g->size || (write && !g->writable)) return NULL;
    if (write) {
        if (r == A64_R_ARENA && len) a64_mark_arena(vm, off, len);
        else if (r == A64_R_STACK && off < vm->stack_low) vm->stack_low = (u32)off;
    }
    return g->mem + off;
}
static inline void *a64_ptr(UltVm *vm, u64 addr, u32 len, bool write)
{
    u8 *p = a64_host(vm, addr, len, write);
    return p ? (void *)p : a64_ptr_slow(vm, addr, len, write);
}
static inline bool a64_rd(UltVm *vm, u64 addr, void *dst, u32 len)
{
    const u8 *p = a64_host(vm, addr, len, false);
    if (!p) return a64_rd_slow(vm, addr, dst, len);
    __builtin_memcpy(dst, p, len);
    return true;
}
static inline bool a64_wr(UltVm *vm, u64 addr, const void *src, u32 len)
{
    u8 *p = a64_host(vm, addr, len, true);
    if (!p) return a64_wr_slow(vm, addr, src, len);
    __builtin_memcpy(p, src, len);
    return true;
}
static inline u64 a64_rd64(UltVm *vm, u64 addr)
{
    u64 v = 0;
    a64_rd(vm, addr, &v, 8);
    return v;
}
static inline u32 a64_rd32(UltVm *vm, u64 addr)
{
    u32 v = 0;
    a64_rd(vm, addr, &v, 4);
    return v;
}
static inline void a64_wr64(UltVm *vm, u64 addr, u64 v) { a64_wr(vm, addr, &v, 8); }
static inline void a64_wr32(UltVm *vm, u64 addr, u32 v) { a64_wr(vm, addr, &v, 4); }
// Arena (region 6): zero-initialised bump allocation, 16-byte aligned. 0 when full (fault set).
u64 a64_alloc(UltVm *vm, u32 n);
void a64_reset_arena(UltVm *vm);
void a64_undo_image(UltVm *vm);   // see image_undo

// Stop the call with a fault message (the first one wins).
int a64_fault(UltVm *vm, const char *fmt, ...) __attribute__((format(printf, 2, 3)));

// Call the guest function at `fn` with up to 8 integer arguments (x0..x7); x8 as given (the indirect result
// pointer: an L2CValue return). Returns 0 and the result in vm->x[0] / vm->v[0], or nonzero with vm->fault.
int a64_call(UltVm *vm, u64 fn, const u64 *args, int nargs, u64 x8);
// The registers a native reads: x(i) is the i-th integer argument, f(i) the i-th float argument.
static inline u64 a64_x(const UltVm *vm, int i) { return vm->x[i]; }
static inline f32 a64_f(const UltVm *vm, int i) { return vm->v[i].f[0]; }
static inline void a64_ret(UltVm *vm, u64 x) { vm->x[0] = x; }
static inline void a64_retf(UltVm *vm, f32 f) { vm->v[0].d[0] = 0; vm->v[0].d[1] = 0; vm->v[0].f[0] = f; }
