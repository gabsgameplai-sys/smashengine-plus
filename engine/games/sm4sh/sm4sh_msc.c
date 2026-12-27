// sm4sh_msc.c — the MSC interpreter (sm4sh_msc.h): loading a .mscsb, running its entry at load, and the
// VM that runs its scripts for an entity.
//
// Format (claim sm4sh.msc.format; tools/sm4sh_msc.py): a 0x30-byte header (little-endian u32s: +0x14 the
// entry script's offset, +0x18 the script count, +0x20 a string slot's size, +0x24 the string count),
// the code (offsets relative to its start, operands big-endian), the script table (little-endian u32
// offsets), the strings. An instruction is an opcode byte, bit 7 set when its result is pushed, then its
// operands.
//
// The VM (claim sm4sh.msc.vm, from the bytecode and the game's syscall trace): values are 32-bit words
// (ints, or floats by their bits); a script starts with `begin args, vars` (its locals, the arguments
// first); `try addr` before a call names where the call returns (its push flag: the callee's result is
// pushed there); `callFunc n` pops the function, then n arguments; `callFunc2` makes the function the
// running callback slot's without calling it (an entry naming its system line), `callFunc3` makes it
// the slot's and calls it (a status's main naming its per-frame loop). `if` jumps when the popped value
// is 0, `ifNot` when it isn't, `else` always; `intToFloat k` / `floatToInt k` convert the value k below
// the top in place; `sys n id` pops n arguments and calls a native (sm4sh_msc_sys.c).
#include "sm4sh_msc.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "sm_be.h"
#include "sm_mii.h"

void (*g_sm4sh_msc_profile)(u32 instructions, u32 syscalls, u64 ns);
FILE *g_sm4sh_msc_trace;

#define S4_WARN_MSC (15u << 24)

enum {
    OP_NOP = 0x00, OP_BEGIN = 0x02, OP_END = 0x03, OP_JUMP = 0x04, OP_JUMP5 = 0x05, OP_RET6 = 0x06, OP_RET7 = 0x07,
    OP_RET8 = 0x08, OP_RET9 = 0x09, OP_PUSHINT = 0x0A, OP_PUSHVAR = 0x0B, OP_PUSHSHORT = 0x0D, OP_ADDI = 0x0E,
    OP_SUBI, OP_MULTI, OP_DIVI, OP_MODI, OP_NEGI, OP_INC = 0x14, OP_DEC, OP_BITAND, OP_BITOR, OP_BITNOT, OP_BITXOR,
    OP_SHL, OP_SHR, OP_SETVAR = 0x1C, OP_IADD, OP_ISUB, OP_IMUL, OP_IDIV, OP_IMOD, OP_IAND, OP_IOR, OP_IXOR,
    OP_EQ = 0x25, OP_NE, OP_LT, OP_LE, OP_GT, OP_GE, OP_NOT = 0x2B, OP_PRINTF = 0x2C, OP_SYS = 0x2D, OP_TRY = 0x2E,
    OP_CALL = 0x2F, OP_CALL2 = 0x30, OP_CALL3 = 0x31, OP_PUSH = 0x32, OP_POP = 0x33, OP_IF = 0x34, OP_IFNOT = 0x35,
    OP_ELSE = 0x36, OP_ITOF = 0x38, OP_FTOI = 0x39, OP_ADDF = 0x3A, OP_SUBF, OP_MULF, OP_DIVF, OP_NEGF, OP_FINC,
    OP_FDEC, OP_FSET = 0x41, OP_FADD, OP_FSUB, OP_FMUL, OP_FDIV, OP_FEQ = 0x46, OP_FNE, OP_FLT, OP_FLE, OP_FGT, OP_FGE,
    OP_EXIT = 0x4D,
};

static u32 le32(const u8 *p) { return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }

static f32 asf(u32 u)
{
    f32 f;
    memcpy(&f, &u, sizeof f);
    return f;
}

static u32 asu(f32 f)
{
    u32 u;
    memcpy(&u, &f, sizeof u);
    return u;
}

// f32 -> s32 truncating, defined for every input (NaN and out-of-range saturate instead of UB).
static s32 f2i(f32 f)
{
    if (!(f == f)) return 0;
    if (f >= 2147483520.0F) return 0x7FFFFFFF;
    if (f <= -2147483648.0F) return (s32)0x80000000u;
    return (s32)f;
}

// --- the VM ------------------------------------------------------------------------------------------------

#define VM_STACK 512
#define VM_LOCALS 2048
#define VM_FRAMES 96
#define VM_TRIES 96
#define VM_BUDGET 2000000u
#define VM_RET_TOP 0xFFFFFFFFu

typedef struct Frame {
    u32 ret;                      // where the caller continues (VM_RET_TOP: the run ends)
    u32 lbase, nlocals;
    u8 push;                      // the caller wants the result pushed
    u8 _pad[3];
} Frame;

typedef struct Vm {
    Sm4shMscCtx *c;
    const u8 *code;
    u32 ncode;
    u32 st[VM_STACK];
    u32 sp;
    u32 loc[VM_LOCALS];
    u32 lp;
    Frame fr[VM_FRAMES];
    u32 nf;
    u32 tr[VM_TRIES];             // pending try targets | push flag << 31
    u32 ntr;
    u32 pend[16];                 // the arguments of the call being made, until its `begin`
    u32 npend;
    u32 ninsn, nsys;
    bool bad;
} Vm;

static void vm_fail(Vm *v, const char *why, u32 pc)
{
    v->bad = true;
    World *w = v->c->w;
    u32 key = S4_WARN_MSC | (pc & 0xFFFFFF);
    if (!w || sim_warn_once(w, key))
        fprintf(stderr, "sm4sh msc %s: %s at 0x%x\n", v->c->f ? v->c->f->name : "?", why, pc);
}

static void push(Vm *v, u32 x)
{
    if (v->sp >= VM_STACK) { v->bad = true; return; }
    v->st[v->sp++] = x;
}

static u32 pop(Vm *v)
{
    if (!v->sp) { v->bad = true; return 0; }
    return v->st[--v->sp];
}

static u32 *var(Vm *v, u8 scope, u16 idx)
{
    if (scope == 1) return idx < SM4SH_MSC_GLOBALS ? &v->c->s->glob[idx] : NULL;
    if (!v->nf) return NULL;
    const Frame *f = &v->fr[v->nf - 1];
    return idx < f->nlocals ? &v->loc[f->lbase + idx] : NULL;
}

// Enter the function at `fn` (the arguments are in v->pend) returning to `ret`.
static bool vm_enter(Vm *v, u32 fn, u32 ret, bool pushres)
{
    if (v->nf >= VM_FRAMES || fn >= v->ncode) return false;
    Frame *f = &v->fr[v->nf++];
    f->ret = ret;
    f->lbase = v->lp;
    f->nlocals = 0;
    f->push = pushres;
    return true;
}

// Returns from the innermost frame with value `x` (has: whether there is one); false when the run ended.
static bool vm_return(Vm *v, u32 x, u32 *pc, u32 *result)
{
    Frame f = v->fr[--v->nf];
    v->lp = f.lbase;
    if (f.ret == VM_RET_TOP) {
        *result = x;
        return false;
    }
    if (f.push) push(v, x);
    *pc = f.ret;
    return true;
}

static u32 vm_run(Vm *v, u32 fn, const u32 *args, u32 nargs)
{
    const u8 *code = v->code;
    u32 pc = fn, result = 0;
    v->npend = nargs < 16 ? nargs : 16;
    memcpy(v->pend, args, sizeof(u32) * v->npend);
    if (!vm_enter(v, fn, VM_RET_TOP, false)) { vm_fail(v, "bad entry", fn); return 0; }
    for (;;) {
        if (v->bad) { vm_fail(v, "stack", pc); return 0; }
        if (pc >= v->ncode) { vm_fail(v, "pc out of the code", pc); return 0; }
        if (++v->ninsn > VM_BUDGET) { vm_fail(v, "instruction budget", pc); return 0; }
        u8 b = code[pc];
        bool pu = (b & 0x80) != 0;
        u8 op = b & 0x7F;
        const u8 *o = code + pc + 1;
        // operands must lie in the code
        #define NEED(k) do { if (pc + 1 + (k) > v->ncode) { vm_fail(v, "operand past the code", pc); return 0; } } while (0)
        switch (op) {
        case OP_NOP:
            pc += 1;
            break;
        case OP_BEGIN: {
            NEED(4);
            u32 na = be_u16(o), nv = be_u16(o + 2);
            Frame *f = &v->fr[v->nf - 1];
            if (nv < na) nv = na;
            if (v->lp + nv > VM_LOCALS) { vm_fail(v, "locals", pc); return 0; }
            f->lbase = v->lp;
            f->nlocals = nv;
            memset(&v->loc[v->lp], 0, sizeof(u32) * nv);
            for (u32 i = 0; i < na && i < v->npend; i++) v->loc[v->lp + i] = v->pend[i];
            v->lp += nv;
            v->npend = 0;
            pc += 5;
            break;
        }
        case OP_END: case OP_RET7: case OP_RET9: case OP_EXIT:
            if (!vm_return(v, 0, &pc, &result)) return result;
            break;
        case OP_RET6: case OP_RET8: {
            u32 x = pop(v);
            if (!vm_return(v, x, &pc, &result)) return result;
            break;
        }
        case OP_JUMP: case OP_JUMP5: case OP_ELSE:
            NEED(4);
            pc = be_u32(o);
            break;
        case OP_IF: case OP_IFNOT: {
            NEED(4);
            u32 x = pop(v);
            bool jump = op == OP_IF ? x == 0 : x != 0;
            pc = jump ? be_u32(o) : pc + 5;
            break;
        }
        case OP_PUSHINT:
            NEED(4);
            push(v, be_u32(o));
            pc += 5;
            break;
        case OP_PUSHSHORT:
            NEED(2);
            push(v, be_u16(o));
            pc += 3;
            break;
        case OP_PUSHVAR: {
            NEED(3);
            u32 *p = var(v, o[0], be_u16(o + 1));
            if (!p) { vm_fail(v, "variable", pc); return 0; }
            push(v, *p);
            pc += 4;
            break;
        }
        case OP_SETVAR: case OP_FSET: {
            NEED(3);
            u32 *p = var(v, o[0], be_u16(o + 1));
            if (!p) { vm_fail(v, "variable", pc); return 0; }
            *p = pop(v);
            if (pu) push(v, *p);
            pc += 4;
            break;
        }
        case OP_INC: case OP_DEC: case OP_FINC: case OP_FDEC:
        case OP_IADD: case OP_ISUB: case OP_IMUL: case OP_IDIV: case OP_IMOD: case OP_IAND: case OP_IOR: case OP_IXOR:
        case OP_FADD: case OP_FSUB: case OP_FMUL: case OP_FDIV: {
            NEED(3);
            u32 *p = var(v, o[0], be_u16(o + 1));
            if (!p) { vm_fail(v, "variable", pc); return 0; }
            s32 a = (s32)*p;
            f32 fa = asf(*p);
            switch (op) {
            case OP_INC: *p = (u32)(a + 1); break;
            case OP_DEC: *p = (u32)(a - 1); break;
            case OP_FINC: *p = asu(fa + 1.0F); break;
            case OP_FDEC: *p = asu(fa - 1.0F); break;
            default: {
                u32 y = pop(v);
                s32 b2 = (s32)y;
                f32 fb = asf(y);
                switch (op) {
                case OP_IADD: *p = (u32)a + y; break;
                case OP_ISUB: *p = (u32)a - y; break;
                case OP_IMUL: *p = (u32)a * y; break;
                case OP_IDIV: *p = b2 == 0 || (a == (s32)0x80000000u && b2 == -1) ? 0u : (u32)(a / b2); break;
                case OP_IMOD: *p = b2 == 0 || (a == (s32)0x80000000u && b2 == -1) ? 0u : (u32)(a % b2); break;
                case OP_IAND: *p = (u32)a & y; break;
                case OP_IOR: *p = (u32)a | y; break;
                case OP_IXOR: *p = (u32)a ^ y; break;
                case OP_FADD: *p = asu(fa + fb); break;
                case OP_FSUB: *p = asu(fa - fb); break;
                case OP_FMUL: *p = asu(fa * fb); break;
                case OP_FDIV: *p = asu(fa / fb); break;
                default: break;
                }
                break;
            }
            }
            if (pu) push(v, *p);
            pc += 4;
            break;
        }
        case OP_ADDI: case OP_SUBI: case OP_MULTI: case OP_DIVI: case OP_MODI: case OP_BITAND: case OP_BITOR:
        case OP_BITXOR: case OP_SHL: case OP_SHR: case OP_EQ: case OP_NE: case OP_LT: case OP_LE: case OP_GT: case OP_GE:
        case OP_ADDF: case OP_SUBF: case OP_MULF: case OP_DIVF: case OP_FEQ: case OP_FNE: case OP_FLT: case OP_FLE:
        case OP_FGT: case OP_FGE: {
            u32 y = pop(v), x = pop(v), r = 0;
            s32 a = (s32)x, b2 = (s32)y;
            f32 fa = asf(x), fb = asf(y);
            switch (op) {
            case OP_ADDI: r = x + y; break;
            case OP_SUBI: r = x - y; break;
            case OP_MULTI: r = x * y; break;
            case OP_DIVI: r = b2 == 0 || (a == (s32)0x80000000u && b2 == -1) ? 0u : (u32)(a / b2); break;
            case OP_MODI: r = b2 == 0 || (a == (s32)0x80000000u && b2 == -1) ? 0u : (u32)(a % b2); break;
            case OP_BITAND: r = x & y; break;
            case OP_BITOR: r = x | y; break;
            case OP_BITXOR: r = x ^ y; break;
            case OP_SHL: r = y < 32 ? x << y : 0u; break;
            case OP_SHR: r = y < 32 ? x >> y : 0u; break;
            case OP_EQ: r = a == b2; break;
            case OP_NE: r = a != b2; break;
            case OP_LT: r = a < b2; break;
            case OP_LE: r = a <= b2; break;
            case OP_GT: r = a > b2; break;
            case OP_GE: r = a >= b2; break;
            case OP_ADDF: r = asu(fa + fb); break;
            case OP_SUBF: r = asu(fa - fb); break;
            case OP_MULF: r = asu(fa * fb); break;
            case OP_DIVF: r = asu(fa / fb); break;
            case OP_FEQ: r = fa == fb; break;
            case OP_FNE: r = fa != fb; break;
            case OP_FLT: r = fa < fb; break;
            case OP_FLE: r = fa <= fb; break;
            case OP_FGT: r = fa > fb; break;
            case OP_FGE: r = fa >= fb; break;
            default: break;
            }
            if (pu) push(v, r);
            pc += 1;
            break;
        }
        case OP_NEGI: case OP_NOT: case OP_BITNOT: case OP_NEGF: {
            u32 x = pop(v), r;
            if (op == OP_NEGI) r = 0u - x;
            else if (op == OP_NOT) r = x == 0;
            else if (op == OP_BITNOT) r = ~x;
            else r = asu(-asf(x));
            if (pu) push(v, r);
            pc += 1;
            break;
        }
        case OP_ITOF: case OP_FTOI: {
            NEED(1);
            u32 k = o[0];
            if (k >= v->sp) { vm_fail(v, "conversion depth", pc); return 0; }
            u32 *p = &v->st[v->sp - 1 - k];
            *p = op == OP_ITOF ? asu((f32)(s32)*p) : (u32)f2i(asf(*p));
            pc += 2;
            break;
        }
        case OP_PRINTF: {
            NEED(1);
            for (u32 k = 0; k < o[0]; k++) pop(v);
            pc += 2;
            break;
        }
        case OP_PUSH:
            if (!v->sp) { vm_fail(v, "push of an empty stack", pc); return 0; }
            push(v, v->st[v->sp - 1]);
            pc += 1;
            break;
        case OP_POP:
            pop(v);
            pc += 1;
            break;
        case OP_SYS: {
            NEED(2);
            u32 n = o[0], id = o[1], a[24];   // (24: Villager's Pocket sets its catch box with one 18-argument call, sys 0x31)
            if (n > 24 || n > v->sp) { vm_fail(v, "sys arguments", pc); return 0; }
            for (u32 k = n; k-- > 0;) a[k] = pop(v);
            v->nsys++;
            u32 r = sm4sh_msc_sys(v->c, id, a, n);
            if (g_sm4sh_msc_trace && v->c->w) {   // the probe's systrace= format (a debugging aid)
                fprintf(g_sm4sh_msc_trace, "%u %d %s %x %x:", v->c->w->tick, entity_index(v->c->w, v->c->e), v->c->f->name, pc, id);
                for (u32 k = 0; k < n; k++) fprintf(g_sm4sh_msc_trace, " %x", a[k]);
                fprintf(g_sm4sh_msc_trace, " -> %x\n", r);
            }
            if (pu) push(v, r);
            pc += 3;
            break;
        }
        case OP_TRY:
            NEED(4);
            if (v->ntr >= VM_TRIES) { vm_fail(v, "try depth", pc); return 0; }
            v->tr[v->ntr++] = be_u32(o) | (pu ? 0x80000000u : 0u);
            pc += 5;
            break;
        case OP_CALL: case OP_CALL2: case OP_CALL3: {
            NEED(1);
            u32 n = o[0];
            u32 f = pop(v);
            if (n > 16 || n > v->sp) { vm_fail(v, "call arguments", pc); return 0; }
            u32 a[16];
            for (u32 k = n; k-- > 0;) a[k] = pop(v);
            u32 next = pc + 2;
            if (op == OP_CALL2 || op == OP_CALL3) v->c->s->slot[v->c->slot % SM4SH_MSC_SLOTS] = f;
            if (op == OP_CALL2 || (op == OP_CALL3 && v->c->init)) {   // name it only (at load: nothing runs)
                pc = next;
                break;
            }
            u32 ret = next;
            bool pr = false;
            if (op == OP_CALL) {
                if (!v->ntr) { vm_fail(v, "call without try", pc); return 0; }
                u32 t = v->tr[--v->ntr];
                ret = t & 0x7FFFFFFFu;
                pr = (t & 0x80000000u) != 0;
            }
            u32 nr;
            if (!v->c->init && sm4sh_msc_native(v->c, f, &nr)) {   // a common script the C side runs
                if (pr) push(v, nr);
                pc = ret;
                break;
            }
            memcpy(v->pend, a, sizeof(u32) * n);
            v->npend = n;
            // callFunc3 hands the main over: once the new loop returns, the run ends, its callers' code after their calls never runs
            // (Link's bow at full charge, sp_link_n_full 353: script_2293's callFunc3(2294) leads to 2301's callFunc3(2296), whose
            // return ends the main; 2294's call of 2333 and 2293's callFunc3(2291) after it are not reached, the game's per-tick main
            // stays 2296 and lets the arrow go when B is let go at 380; claim sm4sh.msc.callfunc3-handover)
            if (op == OP_CALL3) ret = VM_RET_TOP, pr = false;
            if (!vm_enter(v, f, ret, pr)) { vm_fail(v, "call target", pc); return 0; }
            pc = f;
            break;
        }
        default:
            vm_fail(v, "unknown opcode", pc);
            return 0;
        }
        #undef NEED
    }
}

// The VM is large (its stacks); one per call, on the heap-free C stack of the caller would be ~12 KB:
// fine for the sim's call depth (a native may call back into the VM only through sm4sh_msc_run).
static u32 run_ctx(Sm4shMscCtx *c, u32 fn, const u32 *args, u32 nargs)
{
    Vm v;
    v.c = c;
    v.code = c->f->code;
    v.ncode = c->f->ncode;
    v.sp = v.lp = v.nf = v.ntr = v.npend = 0;
    v.ninsn = v.nsys = 0;
    v.bad = false;
    // (the hook's wall clock is a tool's measurement: nothing in the sim reads it)
    struct timespec t0, t1;
    if (g_sm4sh_msc_profile) clock_gettime(CLOCK_MONOTONIC, &t0);
    u32 r = vm_run(&v, fn, args, nargs);
    if (g_sm4sh_msc_profile) {
        clock_gettime(CLOCK_MONOTONIC, &t1);
        u64 ns = (u64)(t1.tv_sec - t0.tv_sec) * 1000000000u + (u64)t1.tv_nsec - (u64)t0.tv_nsec;
        g_sm4sh_msc_profile(v.ninsn, v.nsys, ns);
    }
    return r;
}

u32 sm4sh_msc_run(World *w, Entity *e, u32 slot, u32 fn, const u32 *args, u32 nargs)
{
    const Sm4shMscFile *f = sm4sh_msc_file_of(w, e);
    Sm4shMscState *s = sm4sh_msc_state_of(e);
    if (!f || !s || !fn || fn >= f->ncode) return 0;
    Sm4shMscCtx c = { .w = w, .e = e, .f = f, .s = s, .slot = slot };
    u32 r;
    if (f->shf && sm4sh_shf_call(&c, fn, &r)) return r;   // (a script the shared code runs: sm4sh_shf.c)
    return run_ctx(&c, fn, args, nargs);
}

u32 sm4sh_msc_call(Sm4shMscCtx *c, u32 fn, const u32 *args, u32 nargs)
{
    if (!fn || fn >= c->f->ncode) return 0;
    u32 r;
    if (!c->init && sm4sh_msc_native(c, fn, &r)) return r;   // (as OP_CALL: the scripts run natively, the shared code's)
    return run_ctx(c, fn, args, nargs);
}

bool sm4sh_msc_slot(World *w, Entity *e, u32 slot)
{
    Sm4shMscState *s = sm4sh_msc_state_of(e);
    if (!s || slot >= SM4SH_MSC_SLOTS || !s->slot[slot]) return false;
    sm4sh_msc_run(w, e, slot, s->slot[slot], NULL, 0);
    return true;
}

// --- the file ---------------------------------------------------------------------------------------------

u32 sm4sh_msc_line(const Sm4shMscFile *f, s32 status, u32 line)
{
    if (!f || !f->table || status < 0 || (u32)status >= f->nstatus || line >= SM4SH_MSC_LINES) return 0;
    return f->table[(u32)status * SM4SH_MSC_LINES + line];
}

u32 sm4sh_msc_line_of(const World *w, const Entity *e, const Sm4shMscFile *f, s32 status, u32 line)
{
    if (f && f->mii && w && e && e->kind == SM_KIND_FIGHTER) {
        const u8 lo = sm_entity_loadout(w, e);
        const s32 cls = sm_mii_class(f->name);
        for (s32 k = SM_MII_SLOTS - 1; k >= 0; k--) {   // (the last slot's registration wins)
            s32 v = sm_loadout_variant(lo, k);
            if (!sm_mii_variant_ok(SM_GAME_SM4SH, cls, k, v)) v = 0;   // (a variant the module doesn't run plays as the first: sm_mii.h)
            const Sm4shMscRegs *r = &f->mii_sets[k * SM_MII_VARIANTS + v];
            for (u32 i = r->n; i-- > 0;)
                if (r->v[i].status == (u32)status && r->v[i].line == line) return r->v[i].fn;
        }
    }
    return sm4sh_msc_line(f, status, line);
}

// A Mii's special variants (claim sm4sh.mii.variant-tables). When a Mii fighter is made the game's code calls its file's global 22 once per
// special slot, in slot order, with the slot's status (0x152 + slot) in instance int 0x10000046 and the chosen variant's id (4 x slot +
// variant: 0, 4, 8, 0xC for the default loadout) in 0x10000047. The callback clears the slot status's lines, registers the variant's pre,
// main and end there, and the variant's init and exec lines of its follow-up statuses (the game's systrace, every Mii recording at ticks 3
// and 10: sys 3 (1, line, status, fn) from the callback). Run here once per slot and variant at load, recorded per variant (sm4sh_msc_line_of).
static void mii_bind(Sm4shMscFile *f, s32 kind)
{
    const u32 fn = f->glob0[22];
    if (!fn || fn >= f->ncode) return;
    f->mii = 1;
    for (s32 k = 0; k < SM_MII_SLOTS; k++)
        for (s32 v = 0; v < SM_MII_VARIANTS; v++) {
            Sm4shMscState st;
            memset(&st, 0, sizeof st);
            memcpy(st.glob, f->glob0, sizeof st.glob);
            memcpy(st.slot, f->slot0, sizeof st.slot);
            Sm4shMscCtx c = { .w = NULL, .e = NULL, .f = f, .s = &st, .slot = S4MSC_SLOT_SYSTEM, .category = 0, .kind = kind, .init = true,
                              .fw = f, .ov = &f->mii_sets[k * SM_MII_VARIANTS + v], .mii_status = 0x152 + k, .mii_id = 4 * k + v };
            run_ctx(&c, fn, NULL, 0);
        }
}

void sm4sh_msc_state_init(Sm4shMscState *s, const Sm4shMscFile *f)
{
    memset(s, 0, sizeof *s);
    if (!f) return;
    memcpy(s->glob, f->glob0, sizeof s->glob);
    memcpy(s->slot, f->slot0, sizeof s->slot);
}

void sm4sh_msc_free(Sm4shMscFile *f)
{
    if (!f) return;
    for (u32 i = 0; i < SM4SH_MSC_MII_SETS; i++) free(f->mii_sets[i].v);
    free(f->code);
    free(f->script);
    free(f->table);
    free(f);
}

Sm4shMscFile *sm4sh_msc_load(const u8 *d, u32 size, const char *name, s32 category, s32 kind, char *err, size_t errlen)
{
    if (size < 0x30 || memcmp(d, "\xB2\xAC\xBC\xBA\xE6\x90\x32\x01\xFD\x02", 10)) {
        snprintf(err, errlen, "%s: not an MSC file", name);
        return NULL;
    }
    u32 entry = le32(d + 0x14), count = le32(d + 0x18), slotsz = le32(d + 0x20), nstr = le32(d + 0x24);
    if ((u64)slotsz * nstr > size || count > size / 4) {
        snprintf(err, errlen, "%s: bad header", name);
        return NULL;
    }
    // the script table sits 16-aligned before the strings, starting with the first script's offset (0x10)
    u32 str_start = size - slotsz * nstr;
    if (str_start < 0x30 + count * 4) {
        snprintf(err, errlen, "%s: bad layout", name);
        return NULL;
    }
    u32 tab = (str_start - count * 4) & ~0xFu;
    while (tab > 0x30 && le32(d + tab) != 0x10) tab -= 0x10;
    if (tab <= 0x30 || tab + count * 4 > size) {
        snprintf(err, errlen, "%s: no script table", name);
        return NULL;
    }
    Sm4shMscFile *f = calloc(1, sizeof *f);
    snprintf(f->name, sizeof f->name, "%s", name);
    f->ncode = tab - 0x30;
    f->code = malloc(f->ncode);
    memcpy(f->code, d + 0x30, f->ncode);
    f->nscripts = count;
    f->script = malloc(sizeof(u32) * (count ? count : 1));
    for (u32 i = 0; i < count; i++) f->script[i] = le32(d + tab + 4 * i);
    f->entry = entry;
    f->weapon = category != 0;
    // Run the entry as the game does when the object is made: it sets the globals up and registers the
    // callbacks and the status tables (the table size is its G7, the status count).
    Sm4shMscState st;
    memset(&st, 0, sizeof st);
    Sm4shMscCtx c = { .w = NULL, .e = NULL, .f = f, .s = &st, .slot = S4MSC_SLOT_SYSTEM, .category = category,
                      .kind = kind, .init = true, .fw = f };
    f->nstatus = 0x400;   // provisional: sys 3 grows nothing past it
    f->table = calloc((size_t)f->nstatus * SM4SH_MSC_LINES, sizeof(u32));
    run_ctx(&c, f->entry, NULL, 0);
    u32 n = st.glob[7];   // the status count the entry set (G7)
    if (n > 0 && n <= f->nstatus) f->nstatus = n;
    memcpy(f->glob0, st.glob, sizeof f->glob0);
    memcpy(f->slot0, st.slot, sizeof f->slot0);
    f->nglobals = SM4SH_MSC_GLOBALS;
    sm4sh_shf_attach(f, name, category);
    if (category == 0 && sm_mii_class(name) >= 0) mii_bind(f, kind);
    return f;
}
