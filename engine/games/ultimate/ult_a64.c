// ult_a64.c — see ult_a64.h. The NRO loader and the AArch64 interpreter (the integer, branch, load/store and
// scalar floating-point subset lua2cpp's generated code uses; anything else faults with the instruction word).
#include "ult_a64.h"

#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

// --- memory -----------------------------------------------------------------------------------------------

UltVm *a64_new(void)
{
    UltVm *vm = calloc(1, sizeof *vm);
    if (!vm) return NULL;
    struct { int r; u32 size; bool w; } rg[] = {
        { A64_R_DATA, 1u << 20, false }, { A64_R_STACK, 256u << 10, true }, { A64_R_ARENA, 4u << 20, true },
    };
    for (size_t i = 0; i < sizeof rg / sizeof rg[0]; i++) {
        vm->reg[rg[i].r].mem = calloc(1, rg[i].size);
        vm->reg[rg[i].r].size = rg[i].size;
        vm->reg[rg[i].r].writable = rg[i].w;
        if (!vm->reg[rg[i].r].mem) {
            a64_free(vm);
            return NULL;
        }
    }
    vm->data_top = 16;   // 0 is never an object
    return vm;
}

void a64_free(UltVm *vm)
{
    if (!vm) return;
    for (int i = 0; i < A64_NREGIONS; i++) free(vm->reg[i].mem);
    for (int i = 0; i < vm->nmod; i++) {
        for (int k = 0; k < vm->mod[i].ndefined; k++) free(vm->mod[i].defined[k].name);
        free(vm->mod[i].defined);
    }
    for (int i = 0; i < vm->nstub; i++) free(vm->stub[i].name);
    free(vm->stub);
    free(vm->stub_hash);
    free(vm->stub_hit);
    free(vm);
}

int a64_fault(UltVm *vm, const char *fmt, ...)
{
    if (vm->fault) return 1;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(vm->fault_buf, sizeof vm->fault_buf, fmt, ap);
    va_end(ap);
    vm->fault = vm->fault_buf;
    vm->fault_pc = vm->pc;
    vm->fault_lr = vm->x[30];
    // a short backtrace through the frame pointers (for diagnostics)
    u64 fp = vm->x[29];
    for (int i = 0; i < 6; i++) {
        u32 r = (u32)(fp >> A64_REGION_SHIFT);
        u64 off = fp & (A64_REGION_SIZE - 1);
        if (r >= A64_NREGIONS || !vm->reg[r].mem || off + 16 > vm->reg[r].size || (fp & 7)) break;
        u64 nfp, lr;
        memcpy(&nfp, vm->reg[r].mem + off, 8);
        memcpy(&lr, vm->reg[r].mem + off + 8, 8);
        vm->fault_bt[i] = lr;
        vm->fault_nbt = i + 1;
        if (nfp <= fp) break;
        fp = nfp;
    }
    return 1;
}

const char *a64_stub_name(const UltVm *vm, u64 addr)
{
    if ((addr >> A64_REGION_SHIFT) != A64_R_STUB) return NULL;
    u64 id = (addr & (A64_REGION_SIZE - 1)) / 4;
    return id < (u64)vm->nstub ? vm->stub[id].name : NULL;
}

void *a64_ptr_slow(UltVm *vm, u64 addr, u32 len, bool write)
{
    u32 r = (u32)(addr >> A64_REGION_SHIFT);
    u64 off = addr & (A64_REGION_SIZE - 1);
    if (r >= A64_NREGIONS || !vm->reg[r].mem || off + len > vm->reg[r].size) {
        const char *sn = a64_stub_name(vm, addr);
        a64_fault(vm, "%s of unmapped address 0x%llx%s%s", write ? "write" : "read", (unsigned long long)addr, sn ? " = import " : "", sn ? sn : "");
        return NULL;
    }
    if (write && !vm->reg[r].writable && !(vm->image_writable && (r == A64_R_COMMON || r == A64_R_FIGHTER))) {
        if (vm->image_undo && (r == A64_R_COMMON || r == A64_R_FIGHTER) && len <= 32 && vm->n_undo < 64) {
            vm->undo[vm->n_undo].addr = addr;
            vm->undo[vm->n_undo].len = (u8)len;
            memcpy(vm->undo[vm->n_undo].old, vm->reg[r].mem + off, len);
            vm->n_undo++;
            return vm->reg[r].mem + off;
        }
        a64_fault(vm, "write to read-only address 0x%llx (region %u)", (unsigned long long)addr, r);
        return NULL;
    }
    return vm->reg[r].mem + off;
}

bool a64_rd_slow(UltVm *vm, u64 addr, void *dst, u32 len)
{
    void *p = a64_ptr_slow(vm, addr, len, false);
    if (!p) return false;
    memcpy(dst, p, len);
    return true;
}

bool a64_wr_slow(UltVm *vm, u64 addr, const void *src, u32 len)
{
    void *p = a64_ptr_slow(vm, addr, len, true);
    if (!p) return false;
    memcpy(p, src, len);
    return true;
}

u64 a64_data_alloc(UltVm *vm, u32 n)
{
    n = (n + 15) & ~15u;
    if (vm->data_top + n > vm->reg[A64_R_DATA].size) return 0;
    u64 a = A64_BASE(A64_R_DATA) + vm->data_top;
    vm->data_top += n;
    return a;
}

u64 a64_alloc(UltVm *vm, u32 n)
{
    n = (n + 15) & ~15u;
    A64Region *r = &vm->reg[A64_R_ARENA];
    if (vm->arena_top + n > r->size) {
        a64_fault(vm, "arena full (%u bytes asked)", n);
        return 0;
    }
    u64 a = A64_BASE(A64_R_ARENA) + vm->arena_top;
    memset(r->mem + vm->arena_top, 0, n);
    if (n) a64_mark_arena(vm, vm->arena_top, n);   // (above the template at run time: nothing to mark)
    vm->arena_top += n;
    return a;
}

void a64_reset_arena(UltVm *vm) { vm->arena_top = 64, vm->tmpl_on = NULL; }
void a64_undo_image(UltVm *vm)
{
    for (int i = vm->n_undo - 1; i >= 0; i--) {
        u64 a = vm->undo[i].addr;
        memcpy(vm->reg[a >> A64_REGION_SHIFT].mem + (a & (A64_REGION_SIZE - 1)), vm->undo[i].old, vm->undo[i].len);
    }
    vm->n_undo = 0;
}

// --- loader -----------------------------------------------------------------------------------------------

static u32 rd32(const u8 *b, size_t o) { u32 v; memcpy(&v, b + o, 4); return v; }
static u64 rd64(const u8 *b, size_t o) { u64 v; memcpy(&v, b + o, 8); return v; }

static u32 name_hash(const char *s)
{
    u64 h = 0xcbf29ce484222325ull;
    for (; *s; s++) h = (h ^ (u8)*s) * 0x100000001b3ull;
    return (u32)h;
}

static int stub_for(UltVm *vm, const char *name)
{
    const u32 mask = (u32)vm->stub_cap * 2u - 1u;
    if (vm->stub_hash)
        for (u32 k = name_hash(name) & mask; vm->stub_hash[k]; k = (k + 1) & mask)
            if (!strcmp(vm->stub[vm->stub_hash[k] - 1].name, name)) return vm->stub_hash[k] - 1;
    if (vm->nstub == vm->stub_cap) {
        vm->stub_cap = vm->stub_cap ? vm->stub_cap * 2 : 512;
        vm->stub = realloc(vm->stub, (size_t)vm->stub_cap * sizeof *vm->stub);
        vm->stub_hit = realloc(vm->stub_hit, (size_t)vm->stub_cap * sizeof *vm->stub_hit);
        free(vm->stub_hash);   // (rebuilt at the new size)
        const u32 m2 = (u32)vm->stub_cap * 2u - 1u;
        vm->stub_hash = calloc((size_t)m2 + 1, sizeof *vm->stub_hash);
        for (int i = 0; vm->stub_hash && i < vm->nstub; i++) {
            u32 k = name_hash(vm->stub[i].name) & m2;
            while (vm->stub_hash[k]) k = (k + 1) & m2;
            vm->stub_hash[k] = i + 1;
        }
    }
    int id = vm->nstub++;
    if (vm->stub_hash) {
        const u32 m2 = (u32)vm->stub_cap * 2u - 1u;
        u32 k = name_hash(name) & m2;
        while (vm->stub_hash[k]) k = (k + 1) & m2;
        vm->stub_hash[k] = id + 1;
    }
    vm->stub[id].name = strdup(name);
    vm->stub[id].fn = vm->find_native ? vm->find_native(name, vm->resolver_user) : NULL;
    vm->stub[id].calls = 0;
    vm->stub[id].aud = 0;
    return id;
}

u64 a64_stub_addr(UltVm *vm, const char *name) { return A64_BASE(A64_R_STUB) + 4u * (u32)stub_for(vm, name); }

static int symcmp(const void *a, const void *b) { return strcmp(((const A64Sym *)a)->name, ((const A64Sym *)b)->name); }

const A64Sym *a64_find_sym(const A64Mod *m, const char *mangled)
{
    int lo = 0, hi = m->ndefined - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        int c = strcmp(m->defined[mid].name, mangled);
        if (!c) return &m->defined[mid];
        if (c < 0) lo = mid + 1;
        else hi = mid - 1;
    }
    return NULL;
}

#define LD_FAIL(...) do { snprintf(err, errlen, __VA_ARGS__); return NULL; } while (0)

A64Mod *a64_load_nro(UltVm *vm, int slot, const char *name, const u8 *b, u32 size, char *err, size_t errlen)
{
    if (size < 0x80 || memcmp(b + 0x10, "NRO0", 4)) LD_FAIL("%s: not an NRO", name);
    if (slot < 0 || slot > 2 || vm->nmod != slot) LD_FAIL("%s: bad module slot", name);
    u32 mod0 = rd32(b, 4);
    if (mod0 + 8 > size || memcmp(b + mod0, "MOD0", 4)) LD_FAIL("%s: no MOD0", name);
    u32 text_off = rd32(b, 0x20), text_size = rd32(b, 0x24);
    u32 data_end = rd32(b, 0x30) + rd32(b, 0x34), bss = rd32(b, 0x38);
    u32 img_size = (data_end > size ? data_end : size) + bss;
    img_size = (img_size + 0xFFF) & ~0xFFFu;
    if (img_size > A64_REGION_SIZE) LD_FAIL("%s: image too big", name);
    int region = slot + 1;
    u8 *img = calloc(1, img_size);
    if (!img) LD_FAIL("out of memory");
    memcpy(img, b, size);
    u64 base = A64_BASE(region);

    // dynamic section
    u64 dyn = (u64)mod0 + (u64)(s64)(s32)rd32(b, mod0 + 4);
    u64 d[64] = { 0 };
    bool have[64] = { 0 };
    for (;; dyn += 16) {
        if (dyn + 16 > size) { free(img); LD_FAIL("%s: bad dynamic section", name); }
        s64 tag = (s64)rd64(b, dyn);
        u64 val = rd64(b, dyn + 8);
        if (!tag) break;
        if (tag > 0 && tag < 64 && !have[tag]) d[tag] = val, have[tag] = true;
    }
    if (!have[5] || !have[6]) { free(img); LD_FAIL("%s: no symbol table", name); }
    u64 strtab = d[5], symtab = d[6];
    u64 nsym = have[4] ? rd32(b, d[4] + 4) : (strtab - symtab) / 24;
    if (symtab + nsym * 24 > size || strtab >= size) { free(img); LD_FAIL("%s: bad symbol table", name); }

    A64Mod *m = &vm->mod[slot];
    memset(m, 0, sizeof *m);
    snprintf(m->name, sizeof m->name, "%s", name);
    m->region = region;
    m->img = img;
    m->img_size = img_size;
    m->text_off = text_off;
    m->text_size = text_size;
    vm->reg[region].mem = img;
    vm->reg[region].size = img_size;
    vm->reg[region].writable = false;

    // defined symbols
    m->defined = calloc(nsym ? nsym : 1, sizeof *m->defined);
    for (u64 k = 0; k < nsym; k++) {
        u64 o = symtab + 24 * k;
        u32 nm = rd32(b, o);
        u16 shndx;
        memcpy(&shndx, b + o + 6, 2);
        u64 value = rd64(b, o + 8);
        u64 sz = rd64(b, o + 16);
        if (!shndx || !value || strtab + nm >= size) continue;
        const char *s = (const char *)b + strtab + nm;
        if (!*s) continue;
        A64Sym *ds = &m->defined[m->ndefined++];
        ds->name = strdup(s);
        ds->addr = base + value;
        ds->size = (u32)sz;
    }
    qsort(m->defined, (size_t)m->ndefined, sizeof *m->defined, symcmp);

    // relocations
    for (int pass = 0; pass < 2; pass++) {
        u64 off = pass ? (have[23] ? d[23] : 0) : (have[7] ? d[7] : 0);
        u64 sz = pass ? (have[2] ? d[2] : 0) : (have[8] ? d[8] : 0);
        if (!off) continue;
        for (u64 k = 0; k < sz / 24; k++) {
            u64 p = off + 24 * k;
            if (p + 24 > size) break;
            u64 o = rd64(b, p), info = rd64(b, p + 8);
            s64 add = (s64)rd64(b, p + 16);
            u32 typ = (u32)info;
            u64 si = info >> 32;
            if (o + 8 > img_size) continue;
            u64 val = 0;
            if (typ == 1027) {   // R_AARCH64_RELATIVE
                val = base + (u64)add;
            } else if (typ == 257 || typ == 1025 || typ == 1026) {
                if (si >= nsym) continue;
                u64 so = symtab + 24 * si;
                u32 nm = rd32(b, so);
                u16 shndx;
                memcpy(&shndx, b + so + 6, 2);
                u64 sv = rd64(b, so + 8);
                const char *s = (const char *)b + strtab + nm;
                if (shndx) {
                    val = base + sv + (u64)add;
                } else {
                    // an import: an earlier module's definition, a native, a data object, else a missing native
                    // (a native overrides an earlier module's definition of the same name: our stand-in for a game routine)
                    u64 target = 0;
                    A64Native nf = vm->find_native ? vm->find_native(s, vm->resolver_user) : NULL;
                    if (nf) target = A64_BASE(A64_R_STUB) + 4u * (u32)stub_for(vm, s);
                    for (int i = 0; i < slot && !target; i++) {
                        const A64Sym *ds = a64_find_sym(&vm->mod[i], s);
                        if (ds) target = ds->addr;
                    }
                    if (!target) {
                        u64 da = 0;
                        if (vm->find_data && vm->find_data(vm, s, &da, vm->resolver_user)) target = da;
                        else target = A64_BASE(A64_R_STUB) + 4u * (u32)stub_for(vm, s);
                    }
                    val = target + (u64)add;
                    m->nimports++;
                }
            } else {
                continue;
            }
            memcpy(img + o, &val, 8);
            m->nrelocs++;
        }
    }
    // A function this module defines that a native stands in for (L2CAgentBase::sv_set_status_func, the common groups the engine
    // owns): the module's own calls to it must reach the native too, so its first instructions become a jump to the stub
    // (movz x16, lo; movk x16, hi, lsl 16; br x16; the stub region sits below 4 GB).
    if (vm->find_native)
        for (int k = 0; k < m->ndefined; k++) {
            const A64Sym *ds = &m->defined[k];
            if (ds->size < 16 || strncmp(ds->name, "_ZN7lua2cpp", 11)) continue;
            if (!vm->find_native(ds->name, vm->resolver_user)) continue;
            u64 t = A64_BASE(A64_R_STUB) + 4u * (u32)stub_for(vm, ds->name);
            u32 code[3] = { 0xD2800010u | (u32)((t & 0xFFFF) << 5), 0xF2A00010u | (u32)(((t >> 16) & 0xFFFF) << 5), 0xD61F0200u };
            memcpy(img + (ds->addr - base), code, sizeof code);
        }
    vm->nmod = slot + 1;
    return m;
}

// --- a loaded first module, kept and laid into another VM ----------------------------------------------------------------

struct A64Mod0Snap {
    A64Mod mod;          // mod[0] as loaded: its own copies of the image and the symbols
    A64Stub *stub;       // the stubs the load made (their own names)
    int nstub, stub_cap;
    int *stub_hash;      // 2 x stub_cap slots
    u8 *data;            // the data region's bytes [0, data_top)
    u32 data_top;
};

static A64Sym *syms_dup(const A64Sym *s, int n)
{
    A64Sym *d = calloc(n ? (size_t)n : 1, sizeof *d);
    for (int k = 0; d && k < n; k++) d[k] = s[k], d[k].name = strdup(s[k].name);
    return d;
}

static A64Stub *stubs_dup(const A64Stub *s, int n, int cap)
{
    A64Stub *d = calloc(cap ? (size_t)cap : 1, sizeof *d);
    for (int k = 0; d && k < n; k++) d[k] = s[k], d[k].name = strdup(s[k].name);
    return d;
}

A64Mod0Snap *a64_mod0_take(const UltVm *vm)
{
    if (vm->nmod != 1 || vm->nstub_hit) return NULL;
    A64Mod0Snap *t = calloc(1, sizeof *t);
    if (!t) return NULL;
    t->mod = vm->mod[0];
    t->mod.img = malloc(vm->mod[0].img_size);
    t->mod.defined = syms_dup(vm->mod[0].defined, vm->mod[0].ndefined);
    t->stub = stubs_dup(vm->stub, vm->nstub, vm->stub_cap);
    t->nstub = vm->nstub, t->stub_cap = vm->stub_cap;
    t->stub_hash = calloc((size_t)vm->stub_cap * 2 + 1, sizeof *t->stub_hash);
    t->data_top = vm->data_top;
    t->data = malloc(vm->data_top);
    if (!t->mod.img || !t->mod.defined || !t->stub || !t->stub_hash || !t->data) {
        a64_mod0_free(t);
        return NULL;
    }
    memcpy(t->mod.img, vm->mod[0].img, vm->mod[0].img_size);
    if (vm->stub_hash) memcpy(t->stub_hash, vm->stub_hash, (size_t)vm->stub_cap * 2 * sizeof *t->stub_hash);
    memcpy(t->data, vm->reg[A64_R_DATA].mem, vm->data_top);
    return t;
}

void a64_mod0_free(A64Mod0Snap *t)
{
    if (!t) return;
    free(t->mod.img);
    for (int k = 0; t->mod.defined && k < t->mod.ndefined; k++) free(t->mod.defined[k].name);
    free(t->mod.defined);
    for (int k = 0; t->stub && k < t->nstub; k++) free(t->stub[k].name);
    free(t->stub);
    free(t->stub_hash);
    free(t->data);
    free(t);
}

bool a64_mod0_apply(UltVm *vm, const A64Mod0Snap *t)
{
    if (vm->nmod != 0 || vm->nstub || t->data_top > vm->reg[A64_R_DATA].size) return false;
    A64Mod *m = &vm->mod[0];
    *m = t->mod;
    m->img = malloc(t->mod.img_size);
    m->defined = syms_dup(t->mod.defined, t->mod.ndefined);
    A64Stub *st = stubs_dup(t->stub, t->nstub, t->stub_cap);
    int *sh = calloc((size_t)t->stub_cap * 2 + 1, sizeof *sh), *hit = calloc(t->stub_cap ? (size_t)t->stub_cap : 1, sizeof *hit);
    if (!m->img || !m->defined || !st || !sh || !hit) {
        free(m->img), free(st), free(sh), free(hit);
        if (m->defined)
            for (int k = 0; k < m->ndefined; k++) free(m->defined[k].name);
        free(m->defined);
        memset(m, 0, sizeof *m);
        return false;
    }
    memcpy(m->img, t->mod.img, t->mod.img_size);
    memcpy(sh, t->stub_hash, (size_t)t->stub_cap * 2 * sizeof *sh);
    vm->reg[m->region].mem = m->img;
    vm->reg[m->region].size = m->img_size;
    vm->reg[m->region].writable = false;
    free(vm->stub), free(vm->stub_hash), free(vm->stub_hit);
    vm->stub = st, vm->nstub = t->nstub, vm->stub_cap = t->stub_cap, vm->stub_hash = sh, vm->stub_hit = hit, vm->nstub_hit = 0;
    memcpy(vm->reg[A64_R_DATA].mem, t->data, t->data_top);
    vm->data_top = t->data_top;
    vm->nmod = 1;
    return true;
}

const char *a64_mod0_differs(const UltVm *vm, const A64Mod0Snap *t)
{
    const A64Mod *m = &vm->mod[0];
    if (vm->nmod != 1 || strcmp(m->name, t->mod.name) || m->region != t->mod.region || m->img_size != t->mod.img_size ||
        m->text_off != t->mod.text_off || m->text_size != t->mod.text_size || m->ndefined != t->mod.ndefined ||
        m->nimports != t->mod.nimports || m->nrelocs != t->mod.nrelocs)
        return "the module's header";
    if (memcmp(m->img, t->mod.img, m->img_size)) return "the image";
    for (int k = 0; k < m->ndefined; k++)
        if (strcmp(m->defined[k].name, t->mod.defined[k].name) || m->defined[k].addr != t->mod.defined[k].addr || m->defined[k].size != t->mod.defined[k].size)
            return "a defined symbol";
    if (vm->nstub != t->nstub || vm->stub_cap != t->stub_cap) return "the stub count";
    for (int k = 0; k < vm->nstub; k++)
        if (strcmp(vm->stub[k].name, t->stub[k].name) || vm->stub[k].fn != t->stub[k].fn || vm->stub[k].calls != t->stub[k].calls || vm->stub[k].aud != t->stub[k].aud)
            return "a stub";
    if (!vm->stub_hash || memcmp(vm->stub_hash, t->stub_hash, (size_t)t->stub_cap * 2 * sizeof *t->stub_hash)) return "the stub index";
    if (vm->data_top != t->data_top || memcmp(vm->reg[A64_R_DATA].mem, t->data, t->data_top)) return "the data region";
    if (vm->reg[m->region].mem != m->img || vm->reg[m->region].size != m->img_size || vm->reg[m->region].writable) return "the module's region";
    return NULL;
}

// --- registers ---------------------------------------------------------------------------------------------

static const char *sym_at(UltVm *vm, u64 addr);
#define X(r) ((r) == 31 ? 0 : vm->x[r])           // zero-register form
#define XS(r) ((r) == 31 ? vm->sp : vm->x[r])      // stack-pointer form
static inline void setx(UltVm *vm, unsigned r, u64 v) { if (r != 31) vm->x[r] = v; }
static inline void setxs(UltVm *vm, unsigned r, u64 v) { if (r == 31) vm->sp = v; else vm->x[r] = v; }

static inline u64 ror64(u64 v, unsigned r) { r &= 63; return r ? (v >> r) | (v << (64 - r)) : v; }
static inline u32 ror32(u32 v, unsigned r) { r &= 31; return r ? (v >> r) | (v << (32 - r)) : v; }

// DecodeBitMasks (immediate = true form for logical immediates; false for bitfield moves)
static bool decode_bitmasks(unsigned N, unsigned imms, unsigned immr, bool imm, unsigned datasize, u64 *wmask, u64 *tmask)
{
    unsigned x = (N << 6) | (~imms & 0x3F);
    if (!x) return false;
    int len = 31 - __builtin_clz(x);
    if (len < 1) return false;
    unsigned esize = 1u << len;
    if (esize > datasize) return false;
    unsigned levels = esize - 1;
    unsigned S = imms & levels, R = immr & levels;
    if (imm && S == levels) return false;
    unsigned diff = (S - R) & levels;
    unsigned d = diff & levels;
    // welem = ones(S+1), telem = ones(d+1)
    u64 welem = (S + 1 >= 64) ? ~0ull : ((1ull << (S + 1)) - 1);
    u64 telem = (d + 1 >= 64) ? ~0ull : ((1ull << (d + 1)) - 1);
    u64 emask = esize >= 64 ? ~0ull : ((1ull << esize) - 1);
    // rotate welem right by R within esize
    u64 w = R ? (((welem >> R) | (welem << (esize - R))) & emask) : welem;
    u64 wm = 0, tm = 0;
    for (unsigned i = 0; i < datasize; i += esize) {
        wm |= w << i;
        tm |= telem << i;
    }
    if (datasize == 32) {
        wm &= 0xFFFFFFFFull;
        tm &= 0xFFFFFFFFull;
    }
    *wmask = wm;
    *tmask = tm;
    return true;
}

static inline u64 add_flags(UltVm *vm, u64 a, u64 b, unsigned cin, bool is64, bool setf)
{
    u64 r;
    unsigned n, z, c, v;
    if (is64) {
        u64 s = a + b;
        r = s + cin;
        c = (s < a) | (r < s);
        v = (unsigned)((~(a ^ b) & (a ^ r)) >> 63);
        n = (unsigned)(r >> 63);
        z = r == 0;
    } else {
        u32 a32 = (u32)a, b32 = (u32)b;
        u32 s = a32 + b32;
        u32 r32 = s + cin;
        c = (s < a32) | (r32 < s);
        v = (~(a32 ^ b32) & (a32 ^ r32)) >> 31;
        n = r32 >> 31;
        z = r32 == 0;
        r = r32;
    }
    if (setf) vm->nzcv = (n << 31) | (z << 30) | (c << 29) | (v << 28);
    return r;
}

static bool cond_holds(const UltVm *vm, unsigned cond)
{
    bool n = vm->nzcv >> 31 & 1, z = vm->nzcv >> 30 & 1, c = vm->nzcv >> 29 & 1, v = vm->nzcv >> 28 & 1;
    bool r;
    switch (cond >> 1) {
    case 0: r = z; break;
    case 1: r = c; break;
    case 2: r = n; break;
    case 3: r = v; break;
    case 4: r = c && !z; break;
    case 5: r = n == v; break;
    case 6: r = n == v && !z; break;
    default: r = true; break;
    }
    if ((cond & 1) && cond != 15) r = !r;
    return r;
}

static inline u64 shift_val(u64 v, unsigned type, unsigned amt, bool is64)
{
    if (!is64) v &= 0xFFFFFFFFull;
    switch (type) {
    case 0: v = amt >= 64 ? 0 : v << amt; break;
    case 1: v = amt >= 64 ? 0 : v >> amt; break;
    case 2:
        if (is64) v = (u64)((s64)v >> (amt > 63 ? 63 : amt));
        else v = (u32)((s32)(u32)v >> (amt > 31 ? 31 : amt));
        break;
    default: v = is64 ? ror64(v, amt) : ror32((u32)v, amt); break;
    }
    return is64 ? v : v & 0xFFFFFFFFull;
}

static u64 extend_val(u64 v, unsigned opt, unsigned shift)
{
    switch (opt) {
    case 0: v = (u8)v; break;
    case 1: v = (u16)v; break;
    case 2: v = (u32)v; break;
    case 3: break;
    case 4: v = (u64)(s64)(s8)v; break;
    case 5: v = (u64)(s64)(s16)v; break;
    case 6: v = (u64)(s64)(s32)v; break;
    default: break;
    }
    return v << shift;
}

// --- floating point helpers ----------------------------------------------------------------------------------

static f32 bits_f(u32 b) { f32 f; memcpy(&f, &b, 4); return f; }
static f64 bits_d(u64 b) { f64 f; memcpy(&f, &b, 8); return f; }
static u32 f_bits(f32 f) { u32 b; memcpy(&b, &f, 4); return b; }
static u64 d_bits(f64 f) { u64 b; memcpy(&b, &f, 8); return b; }

static void fcmp_flags(UltVm *vm, f64 a, f64 b)
{
    if (a != a || b != b) vm->nzcv = 0x30000000u;       // unordered: C V
    else if (a == b) vm->nzcv = 0x60000000u;            // Z C
    else if (a < b) vm->nzcv = 0x80000000u;             // N
    else vm->nzcv = 0x20000000u;                        // C
}

// FCVTZS / FCVTZU with saturation (NaN -> 0)
static s64 cvtzs(f64 v, bool is64)
{
    if (v != v) return 0;
    f64 lim = is64 ? 9223372036854775808.0 : 2147483648.0;
    if (v >= lim) return is64 ? INT64_MAX : INT32_MAX;
    if (v < -lim) return is64 ? INT64_MIN : INT32_MIN;
    return (s64)v;
}
static u64 cvtzu(f64 v, bool is64)
{
    if (v != v || v <= -1.0) return 0;
    f64 lim = is64 ? 18446744073709551616.0 : 4294967296.0;
    if (v >= lim) return is64 ? UINT64_MAX : UINT32_MAX;
    return (u64)v;
}

static f32 vfp_imm32(unsigned imm8)
{
    u32 sign = imm8 >> 7 & 1, b6 = imm8 >> 6 & 1, exp = imm8 >> 4 & 3, frac = imm8 & 15;
    u32 e = (b6 ? 0x7C : 0x80) | exp;   // NOT(b6) : Replicate(b6,5) : exp  (8 bits)
    return bits_f(sign << 31 | e << 23 | frac << 19);
}
static f64 vfp_imm64(unsigned imm8)
{
    u64 sign = imm8 >> 7 & 1, b6 = imm8 >> 6 & 1, exp = imm8 >> 4 & 3, frac = imm8 & 15;
    u64 e = (b6 ? 0x3FC : 0x400) | exp;   // NOT(b6) : Replicate(b6,8) : exp (11 bits)
    return bits_d(sign << 63 | e << 52 | frac << 48);
}

// --- the interpreter -----------------------------------------------------------------------------------------

static int unimpl(UltVm *vm, u32 w) { return a64_fault(vm, "unimplemented instruction 0x%08x at 0x%llx", w, (unsigned long long)vm->pc); }

// A load or store of `size` bytes (1,2,4,8,16) at addr; fp selects the vector register file.
// memcpy of an access's size: each size a fixed-length copy the compiler inlines (a variable length is a library call)
static inline void cpy_n(void *d, const void *s, unsigned n)
{
    switch (n) {
    case 1: memcpy(d, s, 1); break;
    case 2: memcpy(d, s, 2); break;
    case 4: memcpy(d, s, 4); break;
    case 8: memcpy(d, s, 8); break;
    case 16: memcpy(d, s, 16); break;
    default: memcpy(d, s, n); break;
    }
}

static int ldst(UltVm *vm, bool load, bool fp, unsigned rt, u64 addr, unsigned size, bool sign, bool sext64)
{
    for (int i = 0; i < vm->nwatch; i++)
        if (addr >= vm->watch[i].lo && addr < vm->watch[i].hi) {
            u64 o = (addr - vm->watch[i].lo) >> 3;
            if (o < sizeof vm->watch[i].seen) vm->watch[i].seen[o] |= load ? 1 : 2;
        }
    if (load) {
        void *p = a64_ptr(vm, addr, size, false);
        if (!p) return 1;
        if (fp) {
            A64Vec *v = &vm->v[rt];
            v->d[0] = v->d[1] = 0;
            cpy_n(v->b, p, size);
        } else {
            u64 val = 0;
            cpy_n(&val, p, size);
            if (sign) {
                switch (size) {
                case 1: val = (u64)(s64)(s8)val; break;
                case 2: val = (u64)(s64)(s16)val; break;
                case 4: val = (u64)(s64)(s32)val; break;
                default: break;
                }
                if (!sext64) val &= 0xFFFFFFFFull;
            }
            setx(vm, rt, val);
        }
    } else {
        void *p = a64_ptr(vm, addr, size, true);
        if (!p) return 1;
        if (fp) cpy_n(p, vm->v[rt].b, size);
        else {
            u64 val = X(rt);
            cpy_n(p, &val, size);
        }
    }
    return 0;
}

// One instruction. Returns 0 to continue, 1 to stop (fault or return to the host).
static int step(UltVm *vm, u32 w)
{
    u64 pc = vm->pc;
    u64 next = pc + 4;
    unsigned rd = w & 31, rn = w >> 5 & 31, rm = w >> 16 & 31;
    bool sf = w >> 31;

    switch (w >> 25 & 15) {
    case 8: case 9: {   // data processing, immediate
        switch (w >> 23 & 7) {
        case 0: case 1: {   // PC-relative
            s64 imm = (s64)((w >> 5 & 0x7FFFF) << 2 | (w >> 29 & 3));
            imm = (s64)((u64)imm << 43) >> 43;   // sign-extend 21 bits (through u64: no shift into the sign bit)
            if (w >> 31) setx(vm, rd, (pc & ~0xFFFull) + ((u64)imm << 12));
            else setx(vm, rd, pc + (u64)imm);
            break;
        }
        case 2: case 3: {   // add/sub immediate
            u64 imm = (w >> 10 & 0xFFF) << ((w >> 22 & 1) ? 12 : 0);
            bool sub = w >> 30 & 1, S = w >> 29 & 1;
            u64 a = XS(rn);
            u64 r = add_flags(vm, sf ? a : (u32)a, sub ? ~imm : imm, sub, sf, S);
            if (!sf) r &= 0xFFFFFFFFull;
            if (S) setx(vm, rd, r);
            else setxs(vm, rd, r);
            break;
        }
        case 4: {   // logical immediate
            u64 wm, tm;
            if (!decode_bitmasks(w >> 22 & 1, w >> 10 & 0x3F, w >> 16 & 0x3F, true, sf ? 64 : 32, &wm, &tm)) return unimpl(vm, w);
            u64 a = X(rn), r;
            switch (w >> 29 & 3) {
            case 0: r = a & wm; break;
            case 1: r = a | wm; break;
            case 2: r = a ^ wm; break;
            default: r = a & wm; break;
            }
            if (!sf) r &= 0xFFFFFFFFull;
            if ((w >> 29 & 3) == 3) {
                vm->nzcv = ((unsigned)(sf ? r >> 63 : r >> 31 & 1) << 31) | ((r == 0) << 30);
                setx(vm, rd, r);
            } else {
                setxs(vm, rd, r);
            }
            break;
        }
        case 5: {   // move wide
            unsigned opc = w >> 29 & 3, hw = w >> 21 & 3;
            u64 imm = (u64)(w >> 5 & 0xFFFF) << (hw * 16);
            if (!sf && hw > 1) return unimpl(vm, w);
            u64 r;
            if (opc == 0) r = ~imm;
            else if (opc == 2) r = imm;
            else if (opc == 3) r = (X(rd) & ~(0xFFFFull << (hw * 16))) | imm;
            else return unimpl(vm, w);
            if (!sf) r &= 0xFFFFFFFFull;
            setx(vm, rd, r);
            break;
        }
        case 6: {   // bitfield
            unsigned opc = w >> 29 & 3, immr = w >> 16 & 0x3F, imms = w >> 10 & 0x3F;
            u64 wm, tm;
            if (!decode_bitmasks(w >> 22 & 1, imms, immr, false, sf ? 64 : 32, &wm, &tm) || opc == 3) return unimpl(vm, w);
            u64 src = X(rn), dst = X(rd);
            if (!sf) src &= 0xFFFFFFFFull;
            u64 rot = sf ? ror64(src, immr) : ror32((u32)src, immr);
            u64 bot;
            if (opc == 1) bot = (dst & ~wm) | (rot & wm);
            else bot = rot & wm;
            u64 r;
            if (opc == 0) {   // SBFM
                u64 top = (src >> imms & 1) ? ~0ull : 0;
                r = (top & ~tm) | (bot & tm);
            } else if (opc == 1) {
                r = (dst & ~tm) | (bot & tm);
            } else {
                r = bot & tm;
            }
            if (!sf) r &= 0xFFFFFFFFull;
            setx(vm, rd, r);
            break;
        }
        default: {   // extract
            unsigned imms = w >> 10 & 0x3F;
            u64 hi = X(rn), lo = X(rm), r;
            if (sf) r = imms ? (lo >> imms) | (hi << (64 - imms)) : lo;
            else r = (u32)(imms ? ((u32)lo >> imms) | ((u32)hi << (32 - imms)) : (u32)lo);
            setx(vm, rd, r);
            break;
        }
        }
        break;
    }
    case 10: case 11: {   // branches, system
        if ((w & 0x7C000000) == 0x14000000) {   // B / BL
            s64 imm = ((s64)((u64)(w & 0x3FFFFFF) << 38)) >> 36;
            if (w >> 31) vm->x[30] = pc + 4;
            next = pc + (u64)imm;
            if (vm->trace && vm->trace_calls) {
                const char *n = sym_at(vm, next);
                if (n) fprintf(vm->trace, "enter %s\n", n);
            }
        } else if ((w & 0xFF000010) == 0x54000000) {   // B.cond
            if (cond_holds(vm, w & 15)) next = pc + (u64)(((s64)((u64)(w >> 5 & 0x7FFFF) << 45)) >> 43);
        } else if ((w & 0x7E000000) == 0x34000000) {   // CBZ / CBNZ
            u64 v = X(rd);
            if (!sf) v &= 0xFFFFFFFFull;
            if ((v == 0) != (bool)(w >> 24 & 1)) next = pc + (u64)(((s64)((u64)(w >> 5 & 0x7FFFF) << 45)) >> 43);
        } else if ((w & 0x7E000000) == 0x36000000) {   // TBZ / TBNZ
            unsigned bit = (w >> 31 << 5) | (w >> 19 & 31);
            bool set = (X(rd) >> bit) & 1;
            if (set == (bool)(w >> 24 & 1)) next = pc + (u64)(((s64)((u64)(w >> 5 & 0x3FFF) << 50)) >> 48);
        } else if ((w & 0xFE000000) == 0xD6000000) {   // BR / BLR / RET
            unsigned opc = w >> 21 & 15;
            u64 t = X(rn);
            if (opc == 1) vm->x[30] = pc + 4;
            else if (opc != 0 && opc != 2) return unimpl(vm, w);
            next = t;
            if (vm->trace && vm->trace_calls) {
                const char *n = sym_at(vm, next);
                if (n) fprintf(vm->trace, "enter %s%s\n", n, opc == 1 ? " (indirect)" : "");
                else if (opc == 1) fprintf(vm->trace, "enter ? (indirect 0x%llx)\n", (unsigned long long)next);
            }
        } else if (w == 0xD503201F || (w & 0xFFFFF01F) == 0xD503201F) {   // NOP / hint
        } else {
            return unimpl(vm, w);
        }
        break;
    }
    case 4: case 6: case 12: case 14: {   // loads and stores
        bool fp = w >> 26 & 1;
        if ((w & 0x3F000000) == 0x08000000) {   // exclusive / acquire / release (single register): one thread, so a plain access
            if (w >> 21 & 1) return unimpl(vm, w);   // pairs
            unsigned bytes = 1u << (w >> 30);
            bool L = w >> 22 & 1;
            bool excl = !(w >> 23 & 1);   // o2 = 0: the exclusive forms (stxr writes its status register: 0, success)
            if (ldst(vm, L, false, rd, XS(rn), bytes, false, false)) return 1;
            if (!L && excl) setx(vm, rm, 0);
        } else if ((w & 0x3B000000) == 0x18000000) {   // literal
            unsigned opc = w >> 30;
            s64 imm = ((s64)((u64)(w >> 5 & 0x7FFFF) << 45)) >> 43;
            u64 addr = pc + (u64)imm;
            if (fp) {
                unsigned sz = opc == 0 ? 4 : opc == 1 ? 8 : 16;
                if (ldst(vm, true, true, rd, addr, sz, false, false)) return 1;
            } else if (opc == 2) {
                if (ldst(vm, true, false, rd, addr, 4, true, true)) return 1;   // ldrsw
            } else if (opc < 2) {
                if (ldst(vm, true, false, rd, addr, opc ? 8 : 4, false, false)) return 1;
            } else return unimpl(vm, w);
        } else if ((w & 0x3A000000) == 0x28000000) {   // pair
            unsigned opc = w >> 30, type = w >> 23 & 3;
            bool L = w >> 22 & 1;
            unsigned rt2 = w >> 10 & 31;
            unsigned size = fp ? (opc == 0 ? 4 : opc == 1 ? 8 : 16) : (opc == 2 ? 8 : 4);
            s64 imm = ((s64)((u64)(w >> 15 & 0x7F) << 57)) >> 57;
            imm *= (s64)size;
            u64 base = XS(rn);
            u64 addr = type == 1 ? base : base + (u64)imm;   // post: base; offset / pre: base+imm
            if (type == 0) return unimpl(vm, w);   // non-temporal pairs
            bool sgn = !fp && opc == 1;            // ldpsw
            if (ldst(vm, L, fp, rd, addr, size, sgn, true)) return 1;
            if (ldst(vm, L, fp, rt2, addr + size, size, sgn, true)) return 1;
            if (type == 1) setxs(vm, rn, base + (u64)imm);
            else if (type == 3) setxs(vm, rn, addr);
        } else if ((w & 0x3A000000) == 0x38000000) {   // register / immediate forms
            unsigned size = w >> 30, opc = w >> 22 & 3;
            unsigned bytes = 1u << size;
            bool load, sgn = false, sext64 = false;
            if (fp) {
                if (opc >= 2 && size == 0) bytes = 16;
                else if (size != 0 && opc >= 2) return unimpl(vm, w);
                load = opc & 1;
            } else {
                if (opc == 0) load = false;
                else if (opc == 1) load = true;
                else {
                    if (size == 3) return unimpl(vm, w);   // prfm
                    if (size == 2 && opc == 3) return unimpl(vm, w);
                    load = true;
                    sgn = true;
                    sext64 = opc == 2;
                }
            }
            u64 base = XS(rn), addr;
            int wb = 0;   // 1 post, 2 pre
            if (w >> 24 & 1) {   // unsigned offset
                addr = base + ((u64)(w >> 10 & 0xFFF) << (fp && bytes == 16 ? 4 : size));
            } else if (!(w >> 21 & 1)) {   // imm9
                s64 imm = ((s64)((u64)(w >> 12 & 0x1FF) << 55)) >> 55;
                unsigned t = w >> 10 & 3;
                if (t == 2) return unimpl(vm, w);   // unprivileged
                addr = t == 1 ? base : base + (u64)imm;
                wb = t == 1 ? 1 : t == 3 ? 2 : 0;
                if (wb) base += (u64)imm;
                if (wb == 2) base = addr;
            } else {   // register offset
                if ((w >> 10 & 3) != 2) return unimpl(vm, w);
                unsigned opt = w >> 13 & 7;
                if (!(opt & 2)) return unimpl(vm, w);
                u64 off = extend_val(X(rm), opt, (w >> 12 & 1) ? (fp && bytes == 16 ? 4 : size) : 0);
                addr = base + off;
            }
            if (ldst(vm, load, fp, rd, addr, bytes, sgn, sext64)) return 1;
            if (wb) setxs(vm, rn, base);
        } else {
            return unimpl(vm, w);
        }
        break;
    }
    case 5: case 13: {   // data processing, register
        if ((w & 0x1F000000) == 0x0A000000) {   // logical shifted register
            unsigned opc = w >> 29 & 3, sh = w >> 22 & 3, amt = w >> 10 & 63;
            bool N = w >> 21 & 1;
            if (!sf && amt > 31) return unimpl(vm, w);
            u64 b = shift_val(X(rm), sh, amt, sf);
            if (N) b = ~b;
            u64 a = X(rn), r;
            switch (opc) {
            case 0: case 3: r = a & b; break;
            case 1: r = a | b; break;
            default: r = a ^ b; break;
            }
            if (!sf) r &= 0xFFFFFFFFull;
            if (opc == 3) vm->nzcv = ((unsigned)(sf ? r >> 63 : r >> 31 & 1) << 31) | ((r == 0) << 30);
            setx(vm, rd, r);
        } else if ((w & 0x1F200000) == 0x0B000000) {   // add/sub shifted register
            bool sub = w >> 30 & 1, S = w >> 29 & 1;
            unsigned sh = w >> 22 & 3, amt = w >> 10 & 63;
            if (sh == 3 || (!sf && amt > 31)) return unimpl(vm, w);
            u64 b = shift_val(X(rm), sh, amt, sf);
            u64 a = X(rn);
            u64 r = add_flags(vm, sf ? a : (u32)a, sub ? ~b : b, sub, sf, S);
            if (!sf) r &= 0xFFFFFFFFull;
            setx(vm, rd, r);
        } else if ((w & 0x1F200000) == 0x0B200000) {   // add/sub extended register
            bool sub = w >> 30 & 1, S = w >> 29 & 1;
            unsigned opt = w >> 13 & 7, amt = w >> 10 & 7;
            if (amt > 4) return unimpl(vm, w);
            u64 b = extend_val(X(rm), opt, amt);
            if (!sf) b &= 0xFFFFFFFFull;
            u64 a = XS(rn);
            u64 r = add_flags(vm, sf ? a : (u32)a, sub ? ~b : b, sub, sf, S);
            if (!sf) r &= 0xFFFFFFFFull;
            if (S) setx(vm, rd, r);
            else setxs(vm, rd, r);
        } else if ((w & 0x1FE00000) == 0x1A000000) {   // add/sub with carry
            bool sub = w >> 30 & 1, S = w >> 29 & 1;
            u64 a = X(rn), b = X(rm);
            if (!sf) a &= 0xFFFFFFFFull, b &= 0xFFFFFFFFull;
            u64 r = add_flags(vm, a, sub ? ~b : b, vm->nzcv >> 29 & 1, sf, S);
            if (!sf) r &= 0xFFFFFFFFull;
            setx(vm, rd, r);
        } else if ((w & 0x1FE00400) == 0x1A400000) {   // conditional compare (register / immediate)
            bool sub = w >> 30 & 1;
            unsigned cond = w >> 12 & 15;
            if (cond_holds(vm, cond)) {
                u64 a = X(rn);
                u64 b = (w >> 11 & 1) ? (u64)(rm) : X(rm);
                if (!sf) a &= 0xFFFFFFFFull, b &= 0xFFFFFFFFull;
                add_flags(vm, a, sub ? ~b : b, sub, sf, true);
            } else {
                vm->nzcv = (w & 15) << 28;
            }
        } else if ((w & 0x1FE00000) == 0x1A800000) {   // conditional select
            unsigned op = w >> 30 & 1, op2 = w >> 10 & 3;
            u64 r;
            if (cond_holds(vm, w >> 12 & 15)) r = X(rn);
            else {
                u64 b = X(rm);
                if (op == 0) r = op2 ? b + 1 : b;
                else r = op2 ? -b : ~b;
            }
            if (!sf) r &= 0xFFFFFFFFull;
            setx(vm, rd, r);
        } else if ((w & 0x1F000000) == 0x1B000000) {   // 3-source
            unsigned ra = w >> 10 & 31, op = (w >> 21 & 7) << 1 | (w >> 15 & 1);
            u64 r;
            switch (op) {
            case 0: r = X(ra) + X(rn) * X(rm); break;                       // madd
            case 1: r = X(ra) - X(rn) * X(rm); break;                       // msub
            case 2: r = X(ra) + (u64)((s64)(s32)X(rn) * (s64)(s32)X(rm)); break;   // smaddl
            case 3: r = X(ra) - (u64)((s64)(s32)X(rn) * (s64)(s32)X(rm)); break;   // smsubl
            case 4: r = (u64)(((__int128)(s64)X(rn) * (__int128)(s64)X(rm)) >> 64); break;   // smulh
            case 10: r = X(ra) + (u64)(u32)X(rn) * (u64)(u32)X(rm); break;  // umaddl
            case 11: r = X(ra) - (u64)(u32)X(rn) * (u64)(u32)X(rm); break;  // umsubl
            case 12: r = (u64)(((unsigned __int128)X(rn) * (unsigned __int128)X(rm)) >> 64); break;   // umulh
            default: return unimpl(vm, w);
            }
            if (!sf && op < 2) r &= 0xFFFFFFFFull;
            setx(vm, rd, r);
        } else if ((w & 0x5FE00000) == 0x1AC00000) {   // 2-source
            unsigned op = w >> 10 & 63;
            u64 a = X(rn), b = X(rm), r;
            if (!sf) a &= 0xFFFFFFFFull, b &= 0xFFFFFFFFull;
            switch (op) {
            case 2: r = sf ? (b ? a / b : 0) : (u32)(b ? (u32)a / (u32)b : 0); break;   // udiv
            case 3:   // sdiv
                if (sf) r = b ? ((s64)b == -1 ? (u64)0 - a : (u64)((s64)a / (s64)b)) : 0;
                else r = (u32)((u32)b ? ((s32)b == -1 ? (u32)0 - (u32)a : (u32)((s32)a / (s32)b)) : 0);
                break;
            case 8: r = shift_val(a, 0, (unsigned)(b & (sf ? 63 : 31)), sf); break;
            case 9: r = shift_val(a, 1, (unsigned)(b & (sf ? 63 : 31)), sf); break;
            case 10: r = shift_val(a, 2, (unsigned)(b & (sf ? 63 : 31)), sf); break;
            case 11: r = shift_val(a, 3, (unsigned)(b & (sf ? 63 : 31)), sf); break;
            default: return unimpl(vm, w);
            }
            setx(vm, rd, r);
        } else if ((w & 0x5FE00000) == 0x5AC00000) {   // 1-source
            unsigned op = w >> 10 & 0x3F;
            u64 a = X(rn), r;
            if (!sf) a &= 0xFFFFFFFFull;
            switch (op) {
            case 0: r = 0; for (int i = 0; i < (sf ? 64 : 32); i++) r |= ((a >> i) & 1) << ((sf ? 63 : 31) - i); break;   // rbit
            case 2: r = sf ? ((u64)__builtin_bswap32((u32)(a >> 32)) << 32) | __builtin_bswap32((u32)a) : __builtin_bswap32((u32)a); break;   // rev (w) / rev32
            case 3: if (!sf) return unimpl(vm, w); r = __builtin_bswap64(a); break;   // rev (x)
            case 4: r = sf ? (a ? (u64)__builtin_clzll(a) : 64) : (u32)(a ? __builtin_clz((u32)a) : 32); break;   // clz
            default: return unimpl(vm, w);
            }
            if (!sf) r &= 0xFFFFFFFFull;
            setx(vm, rd, r);
        } else {
            return unimpl(vm, w);
        }
        break;
    }
    case 7: case 15: {   // scalar floating point and Advanced SIMD
        if ((w & 0x5F200000) == 0x1E200000) {   // scalar FP (M=0 S=0): types 0 single, 1 double
            unsigned ft = w >> 22 & 3;
            if (ft > 1) return unimpl(vm, w);
            bool dbl = ft == 1;
            if ((w & 0x00201FE0) == 0x00201000 && !sf) {   // FMOV (scalar, immediate)
                unsigned imm8 = w >> 13 & 0xFF;
                vm->v[rd].d[0] = vm->v[rd].d[1] = 0;
                if (dbl) vm->v[rd].d[0] = d_bits(vfp_imm64(imm8));
                else vm->v[rd].w[0] = f_bits(vfp_imm32(imm8));
            } else if ((w & 0x00200C00) == 0x00200800 && !sf) {   // 2-source
                unsigned op = w >> 12 & 15;
                if (dbl) {
                    f64 a = vm->v[rn].df[0], b = vm->v[rm].df[0], r;
                    switch (op) {
                    case 0: r = a * b; break;
                    case 1: r = a / b; break;
                    case 2: r = a + b; break;
                    case 3: r = a - b; break;
                    case 4: r = (a != a || b != b) ? a + b : (a > b ? a : b); break;
                    case 5: r = (a != a || b != b) ? a + b : (a < b ? a : b); break;
                    case 8: r = -(a * b); break;
                    default: return unimpl(vm, w);
                    }
                    vm->v[rd].d[0] = d_bits(r);
                    vm->v[rd].d[1] = 0;
                } else {
                    f32 a = vm->v[rn].f[0], b = vm->v[rm].f[0], r;
                    switch (op) {
                    case 0: r = a * b; break;
                    case 1: r = a / b; break;
                    case 2: r = a + b; break;
                    case 3: r = a - b; break;
                    case 4: r = (a != a || b != b) ? a + b : (a > b ? a : b); break;
                    case 5: r = (a != a || b != b) ? a + b : (a < b ? a : b); break;
                    case 8: r = -(a * b); break;
                    default: return unimpl(vm, w);
                    }
                    vm->v[rd].d[0] = f_bits(r);
                    vm->v[rd].d[1] = 0;
                }
            } else if ((w & 0x00207C00) == 0x00204000 && !sf) {   // 1-source
                unsigned op = w >> 15 & 63;
                switch (op) {
                case 0: if (dbl) { u64 a = vm->v[rn].d[0]; vm->v[rd].d[0] = a; } else { u32 a = vm->v[rn].w[0]; vm->v[rd].d[0] = a; } vm->v[rd].d[1] = 0; break;   // fmov
                case 1: if (dbl) { u64 a = vm->v[rn].d[0] & ~(1ull << 63); vm->v[rd].d[0] = a; } else { u32 a = vm->v[rn].w[0] & 0x7FFFFFFFu; vm->v[rd].d[0] = a; } vm->v[rd].d[1] = 0; break;   // fabs
                case 2: if (dbl) { u64 a = vm->v[rn].d[0] ^ (1ull << 63); vm->v[rd].d[0] = a; } else { u32 a = vm->v[rn].w[0] ^ 0x80000000u; vm->v[rd].d[0] = a; } vm->v[rd].d[1] = 0; break;   // fneg
                case 3: if (dbl) { f64 a = vm->v[rn].df[0]; vm->v[rd].d[0] = d_bits(__builtin_sqrt(a)); } else { f32 a = vm->v[rn].f[0]; vm->v[rd].d[0] = f_bits(__builtin_sqrtf(a)); } vm->v[rd].d[1] = 0; break;   // fsqrt (IEEE exact)
                case 4:   // fcvt Sd, Dn
                    if (!dbl) return unimpl(vm, w);
                    vm->v[rd].d[0] = f_bits((f32)vm->v[rn].df[0]);
                    vm->v[rd].d[1] = 0;
                    break;
                case 5:   // fcvt Dd, Sn
                    if (dbl) return unimpl(vm, w);
                    vm->v[rd].d[0] = d_bits((f64)vm->v[rn].f[0]);
                    vm->v[rd].d[1] = 0;
                    break;
                default:
                    return unimpl(vm, w);
                }
            } else if ((w & 0x00203C00) == 0x00202000 && !sf) {   // compare
                bool zero = w >> 3 & 1;
                if (dbl) fcmp_flags(vm, vm->v[rn].df[0], zero ? 0.0 : vm->v[rm].df[0]);
                else fcmp_flags(vm, vm->v[rn].f[0], zero ? 0.0 : vm->v[rm].f[0]);
            } else if ((w & 0x00200C00) == 0x00200C00 && !sf) {   // conditional select
                unsigned src = cond_holds(vm, w >> 12 & 15) ? rn : rm;
                A64Vec t = vm->v[src];
                vm->v[rd] = t;
                if (dbl) vm->v[rd].d[1] = 0;
                else { vm->v[rd].d[0] &= 0xFFFFFFFFull; vm->v[rd].d[1] = 0; }
            } else if (!(w & 0xFC00)) {   // between floating point and integer
                unsigned opc5 = w >> 16 & 31;
                if (opc5 == 2 || opc5 == 3) {   // scvtf / ucvtf
                    bool uns = opc5 == 3;
                    u64 a = X(rn);
                    if (dbl) vm->v[rd].d[0] = d_bits(sf ? (uns ? (f64)a : (f64)(s64)a) : (uns ? (f64)(u32)a : (f64)(s32)a));
                    else vm->v[rd].d[0] = f_bits(sf ? (uns ? (f32)a : (f32)(s64)a) : (uns ? (f32)(u32)a : (f32)(s32)a));
                    vm->v[rd].d[1] = 0;
                } else if (opc5 == 0x18 || opc5 == 0x19) {   // fcvtzs / fcvtzu
                    f64 a = dbl ? vm->v[rn].df[0] : (f64)vm->v[rn].f[0];
                    if (opc5 == 0x19) setx(vm, rd, sf ? cvtzu(a, true) : (u32)cvtzu(a, false));
                    else setx(vm, rd, sf ? (u64)cvtzs(a, true) : (u32)cvtzs(a, false));
                } else if (opc5 == 6) {   // fmov general <- fp
                    setx(vm, rd, (dbl || sf) ? vm->v[rn].d[0] : vm->v[rn].w[0]);
                } else if (opc5 == 7) {   // fmov fp <- general
                    vm->v[rd].d[0] = (dbl || sf) ? X(rn) : (u32)X(rn);
                    vm->v[rd].d[1] = 0;
                } else {
                    return unimpl(vm, w);
                }
            } else {
                return unimpl(vm, w);
            }
        } else if ((w & 0x1F000000) == 0x1F000000) {
            return unimpl(vm, w);   // fused multiply-add: lua2cpp's code has none; refuse rather than guess the rounding
        } else if ((w & 0xDFFFFC00) == 0x5E21D800) {   // SCVTF / UCVTF (vector, integer), scalar single: scvtf sd, sn (the Dead init's screen KO rotation draw)
            u32 a = vm->v[rn].w[0];
            A64Vec r;
            memset(&r, 0, sizeof r);
            r.d[0] = f_bits((w >> 29 & 1) ? (f32)a : (f32)(s32)a);
            vm->v[rd] = r;
        } else if ((w & 0xFFE0FC00) == 0x5E000400) {   // DUP (element), scalar: mov sd, vn.s[i]
            unsigned imm5 = w >> 16 & 31;
            if (!imm5) return unimpl(vm, w);
            unsigned sz = (unsigned)__builtin_ctz(imm5), si = imm5 >> (sz + 1), n = 1u << sz;
            A64Vec r;
            memset(&r, 0, sizeof r);
            memcpy(r.b, vm->v[rn].b + si * n, n);
            vm->v[rd] = r;
        } else if ((w & 0xFFE08400) == 0x6E000400) {   // INS (element): mov vd.T[i], vn.T[j]
            unsigned imm5 = w >> 16 & 31, imm4 = w >> 11 & 15;
            if (!imm5) return unimpl(vm, w);
            unsigned sz = (unsigned)__builtin_ctz(imm5);   // 0 B, 1 H, 2 S, 3 D
            unsigned di = imm5 >> (sz + 1), si = imm4 >> sz, n = 1u << sz;
            if ((di + 1) * n > 16 || (si + 1) * n > 16) return unimpl(vm, w);
            u8 t[16];
            memcpy(t, vm->v[rn].b + si * n, n);
            memcpy(vm->v[rd].b + di * n, t, n);
        } else if ((w & 0xFFE0FC00) == 0x4E001C00) {   // INS (general): mov vd.T[i], wn / xn
            unsigned imm5 = w >> 16 & 31;
            if (!imm5) return unimpl(vm, w);
            unsigned sz = (unsigned)__builtin_ctz(imm5), di = imm5 >> (sz + 1), n = 1u << sz;
            if ((di + 1) * n > 16) return unimpl(vm, w);
            u64 v = X(rn);
            memcpy(vm->v[rd].b + di * n, &v, n);
        } else if ((w & 0xBFE0FC00) == 0x0E000400) {   // DUP (element): dup vd.T, vn.T[i]
            unsigned imm5 = w >> 16 & 31;
            if (!imm5) return unimpl(vm, w);
            unsigned sz = (unsigned)__builtin_ctz(imm5), si = imm5 >> (sz + 1), n = 1u << sz;
            bool q = w >> 30 & 1;
            if (sz == 3 && !q) return unimpl(vm, w);
            u8 e[8];
            memcpy(e, vm->v[rn].b + si * n, n);
            A64Vec r;
            memset(&r, 0, sizeof r);
            for (unsigned o = 0; o + n <= (q ? 16u : 8u); o += n) memcpy(r.b + o, e, n);
            vm->v[rd] = r;
        } else if ((w & 0xBFE0FC00) == 0x0E000C00) {   // DUP (general): dup vd.T, wn / xn
            unsigned imm5 = w >> 16 & 31;
            if (!imm5) return unimpl(vm, w);
            unsigned sz = (unsigned)__builtin_ctz(imm5), n = 1u << sz;
            bool q = w >> 30 & 1;
            if (sz == 3 && !q) return unimpl(vm, w);
            u64 v = X(rn);
            A64Vec r;
            memset(&r, 0, sizeof r);
            for (unsigned o = 0; o + n <= (q ? 16u : 8u); o += n) memcpy(r.b + o, &v, n);
            vm->v[rd] = r;
        } else if ((w & 0xBFE0FC00) == 0x0E003C00) {   // UMOV: mov wd / xd, vn.T[i]
            unsigned imm5 = w >> 16 & 31;
            if (!imm5) return unimpl(vm, w);
            unsigned sz = (unsigned)__builtin_ctz(imm5), si = imm5 >> (sz + 1), n = 1u << sz;
            u64 v = 0;
            memcpy(&v, vm->v[rn].b + si * n, n);
            setx(vm, rd, v);
        } else if ((w & 0xBFE0FC00) == 0x0EA01C00) {   // ORR (vector, register) = MOV vd.16b, vn.16b
            A64Vec a = vm->v[rn], b = vm->v[rm], r;
            r.d[0] = a.d[0] | b.d[0];
            r.d[1] = a.d[1] | b.d[1];
            if (!(w >> 30 & 1)) r.d[1] = 0;
            vm->v[rd] = r;
        } else if ((w & 0xBFE0FC00) == 0x0E201C00) {   // AND (vector)
            A64Vec a = vm->v[rn], b = vm->v[rm], r;
            r.d[0] = a.d[0] & b.d[0];
            r.d[1] = a.d[1] & b.d[1];
            if (!(w >> 30 & 1)) r.d[1] = 0;
            vm->v[rd] = r;
        } else if ((w & 0xBFE0FC00) == 0x2E201C00) {   // EOR (vector)
            A64Vec a = vm->v[rn], b = vm->v[rm], r;
            r.d[0] = a.d[0] ^ b.d[0];
            r.d[1] = a.d[1] ^ b.d[1];
            if (!(w >> 30 & 1)) r.d[1] = 0;
            vm->v[rd] = r;
        } else if ((w & 0x9FF80400) == 0x0F000400) {   // MOVI / MVNI / FMOV (vector immediate) family
            unsigned cmode = w >> 12 & 15, op = w >> 29 & 1;
            u64 imm8 = ((w >> 16 & 7) << 5) | (w >> 5 & 31);
            bool q = w >> 30 & 1;
            u64 val;
            if (cmode == 14 && op == 0) {   // movi 8-bit
                val = imm8 * 0x0101010101010101ull;
            } else if (cmode == 14 && op == 1) {   // movi 64-bit (bytes of 0xFF)
                val = 0;
                for (int i = 0; i < 8; i++) if (imm8 >> i & 1) val |= 0xFFull << (i * 8);
            } else if ((cmode & 9) == 0 && op == 0) {   // 32-bit shifted
                val = (imm8 << (8 * (cmode >> 1 & 3))) * 0x100000001ull;
            } else return unimpl(vm, w);
            vm->v[rd].d[0] = val;
            vm->v[rd].d[1] = q ? val : 0;
        } else {
            return unimpl(vm, w);
        }
        break;
    }
    default:
        return unimpl(vm, w);
    }
    vm->pc = next;
    return 0;
}

static int sym_addr_cmp(const void *a, const void *b)
{
    u64 x = (*(const A64Sym *const *)a)->addr, y = (*(const A64Sym *const *)b)->addr;
    return x < y ? -1 : x > y;
}
// The defined symbol an address is in (the nearest one below it), for the call trace.
static const char *sym_at(UltVm *vm, u64 addr)
{
    if (!vm->by_addr) {
        int n = 0;
        for (int m = 0; m < vm->nmod; m++) n += vm->mod[m].ndefined;
        vm->by_addr = malloc((size_t)n * sizeof *vm->by_addr);
        for (int m = 0; m < vm->nmod; m++)
            for (int i = 0; i < vm->mod[m].ndefined; i++) vm->by_addr[vm->n_by_addr++] = &vm->mod[m].defined[i];
        qsort(vm->by_addr, (size_t)vm->n_by_addr, sizeof *vm->by_addr, sym_addr_cmp);
    }
    int lo = 0, hi = vm->n_by_addr - 1, best = -1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (vm->by_addr[mid]->addr <= addr) best = mid, lo = mid + 1;
        else hi = mid - 1;
    }
    return best >= 0 && addr == vm->by_addr[best]->addr ? vm->by_addr[best]->name : NULL;   // (exact: a function's entry)
}

static int run(UltVm *vm)
{
    for (;;) {
        u64 pc = vm->pc;
        u32 r = (u32)(pc >> A64_REGION_SHIFT);
        if (r == A64_R_STUB) {
            u64 id = (pc & (A64_REGION_SIZE - 1)) / 4;
            if (pc == A64_RET_MAGIC) return 0;
            if (id >= (u64)vm->nstub) return a64_fault(vm, "jump to bad stub 0x%llx", (unsigned long long)pc);
            A64Stub *s = &vm->stub[id];
            if (!s->calls++ && vm->stub_hit && vm->nstub_hit < vm->stub_cap) vm->stub_hit[vm->nstub_hit++] = (int)id;
            vm->last_stub = (int)id;
            if (!s->fn) {
                if (vm->soft_missing) {   // set-up code: note it, return 0 and go on
                    if (vm->on_missing) vm->on_missing(vm, s->name);
                    vm->x[0] = 0;
                    vm->pc = vm->x[30];
                    continue;
                }
                return a64_fault(vm, "missing native %s", s->name);
            }
            if (vm->trace) fprintf(vm->trace, "native %s x0=%llx x1=%llx x2=%llx lr=%llx\n", s->name, (unsigned long long)vm->x[0], (unsigned long long)vm->x[1], (unsigned long long)vm->x[2], (unsigned long long)vm->x[30]);
            if (vm->native_hook) vm->native_hook(vm, 0);
            int nres = s->fn(vm);
            if (vm->native_hook) vm->native_hook(vm, 1);
            if (nres) {
                if (!vm->fault) a64_fault(vm, "native %s failed", s->name);
                else if (vm->fault == vm->fault_buf && !strstr(vm->fault_buf, " in native ")) {
                    size_t l = strlen(vm->fault_buf);
                    snprintf(vm->fault_buf + l, sizeof vm->fault_buf - l, " in native %.60s", s->name);
                }
                return 1;
            }
            vm->pc = vm->x[30];
            continue;
        }
        if (r >= A64_NREGIONS || !vm->reg[r].mem || (pc & 3) || (pc & (A64_REGION_SIZE - 1)) + 4 > vm->reg[r].size)
            return a64_fault(vm, "jump to unmapped address 0x%llx", (unsigned long long)pc);
        u32 w;
        const u8 *code = vm->reg[r].mem + (pc & (A64_REGION_SIZE - 1));
        memcpy(&w, code, 4);
        // A PLT entry (adrp x16, page; ldr x17, [x16, #lo]; add x16, x16, #lo; br x17): every call of an import goes through one, and they
        // are a third of the guest's instructions. The four run here at once, with exactly their effects (x16, x17, the load's checks, pc,
        // four instructions counted); a budget, a trace or the layout probe's watch take the plain steps.
        if ((w & 0x9F00001Fu) == 0x90000010u && !vm->budget && !vm->trace && (pc & (A64_REGION_SIZE - 1)) + 16 <= vm->reg[r].size) {
            u32 w1, w2, w3;
            memcpy(&w1, code + 4, 4);
            memcpy(&w2, code + 8, 4);
            memcpy(&w3, code + 12, 4);
            if ((w1 & 0xFFC003FFu) == 0xF9400211u && (w2 & 0xFFC003FFu) == 0x91000210u && w3 == 0xD61F0220u) {
                s64 imm = (s64)((w >> 5 & 0x7FFFF) << 2 | (w >> 29 & 3));
                imm = (s64)((u64)imm << 43) >> 43;
                const u64 page = (pc & ~0xFFFull) + ((u64)imm << 12);
                vm->insns += 2;   // (adrp, ldr)
                vm->x[16] = page;
                vm->pc = pc + 4;   // (the ldr's own pc, should it fault)
                if (ldst(vm, true, false, 17, page + ((u64)(w1 >> 10 & 0xFFF) << 3), 8, false, false)) return 1;
                vm->insns += 2;   // (add, br)
                vm->x[16] = page + (u64)(w2 >> 10 & 0xFFF);
                vm->pc = vm->x[17];
                continue;
            }
        }
        vm->insns++;
        if (vm->budget && vm->insns > vm->budget) return a64_fault(vm, "instruction budget exceeded at 0x%llx", (unsigned long long)pc);
        // The commonest encodings first, each with exactly step's effect (a mapped access only: anything else, a trace or the layout probe's
        // watch, falls through to step, which does it all and faults as before)
        if (!vm->nwatch && !vm->trace) {
            const unsigned rt = w & 31, rn = w >> 5 & 31;
            switch (w >> 22) {
            case 0xF9400000u >> 22: {   // LDR Xt, [Xn|SP, #imm12 * 8]
                const u8 *p = a64_host(vm, XS(rn) + ((u64)(w >> 10 & 0xFFF) << 3), 8, false);
                if (!p) break;
                u64 v;
                memcpy(&v, p, 8);
                setx(vm, rt, v);
                vm->pc = pc + 4;
                continue;
            }
            case 0xF9000000u >> 22: {   // STR Xt, [Xn|SP, #imm12 * 8]
                u8 *p = a64_host(vm, XS(rn) + ((u64)(w >> 10 & 0xFFF) << 3), 8, true);
                if (!p) break;
                const u64 v = X(rt);
                memcpy(p, &v, 8);
                vm->pc = pc + 4;
                continue;
            }
            case 0xB9400000u >> 22: {   // LDR Wt, [Xn|SP, #imm12 * 4]
                const u8 *p = a64_host(vm, XS(rn) + ((u64)(w >> 10 & 0xFFF) << 2), 4, false);
                if (!p) break;
                u32 v;
                memcpy(&v, p, 4);
                setx(vm, rt, v);
                vm->pc = pc + 4;
                continue;
            }
            case 0xB9000000u >> 22: {   // STR Wt, [Xn|SP, #imm12 * 4]
                u8 *p = a64_host(vm, XS(rn) + ((u64)(w >> 10 & 0xFFF) << 2), 4, true);
                if (!p) break;
                const u32 v = (u32)X(rt);
                memcpy(p, &v, 4);
                vm->pc = pc + 4;
                continue;
            }
            case 0x91000000u >> 22: case 0x91400000u >> 22:   // ADD Xd|SP, Xn|SP, #imm12 (lsl 12)
                setxs(vm, rt, XS(rn) + ((u64)(w >> 10 & 0xFFF) << ((w >> 22 & 1) ? 12 : 0)));
                vm->pc = pc + 4;
                continue;
            case 0xD1000000u >> 22: case 0xD1400000u >> 22:   // SUB Xd|SP, Xn|SP, #imm12 (lsl 12)
                setxs(vm, rt, XS(rn) - ((u64)(w >> 10 & 0xFFF) << ((w >> 22 & 1) ? 12 : 0)));
                vm->pc = pc + 4;
                continue;
            case 0xA9400000u >> 22: case 0xA8C00000u >> 22:   // LDP Xt, Xt2, [Xn|SP, #imm7 * 8] (signed offset; post-index)
            case 0xA9000000u >> 22: case 0xA9800000u >> 22: {   // STP Xt, Xt2, [Xn|SP, #imm7 * 8] (signed offset; pre-index)
                const bool L = w >> 22 & 1;
                const unsigned type = w >> 23 & 3, rt2 = w >> 10 & 31;
                const s64 imm = (((s64)((u64)(w >> 15 & 0x7F) << 57)) >> 57) * 8;
                const u64 base = XS(rn), addr = type == 1 ? base : base + (u64)imm;
                u8 *p = a64_host(vm, addr, 16, !L);
                if (!p) break;
                if (L) {
                    u64 a, b;
                    memcpy(&a, p, 8);
                    memcpy(&b, p + 8, 8);
                    setx(vm, rt, a);
                    setx(vm, rt2, b);
                } else {
                    const u64 a = X(rt), b = X(rt2);
                    memcpy(p, &a, 8);
                    memcpy(p + 8, &b, 8);
                }
                if (type == 1) setxs(vm, rn, base + (u64)imm);
                else if (type == 3) setxs(vm, rn, addr);
                vm->pc = pc + 4;
                continue;
            }
            default: break;
            }
            if ((w & 0xFFE0FFE0u) == 0xAA0003E0u) {   // MOV Xd, Xm (ORR Xd, XZR, Xm)
                setx(vm, rt, X(w >> 16 & 31));
                vm->pc = pc + 4;
                continue;
            }
            if ((w & 0xFFE0FFE0u) == 0x2A0003E0u) {   // MOV Wd, Wm
                setx(vm, rt, (u32)X(w >> 16 & 31));
                vm->pc = pc + 4;
                continue;
            }
            if ((w & 0x7C000000u) == 0x14000000u) {   // B / BL
                const s64 imm = ((s64)((u64)(w & 0x3FFFFFF) << 38)) >> 36;
                if (w >> 31) vm->x[30] = pc + 4;
                vm->pc = pc + (u64)imm;
                continue;
            }
        }
        if (step(vm, w)) return 1;
    }
}

int a64_call(UltVm *vm, u64 fn, const u64 *args, int nargs, u64 x8)
{
    vm->fault = NULL;
    vm->insns = 0;
    u64 sp0 = A64_BASE(A64_R_STACK) + vm->reg[A64_R_STACK].size - 64;
    // each call starts on a fresh, zeroed stack top (no state between calls: a read of a local nobody wrote gives the same on a rollback)
    vm->sp = sp0;
    {   // (only what was written since the last call's zeroing: the rest of the top is still zero)
        const u32 size = vm->reg[A64_R_STACK].size, top = size - 0x4000, from = vm->stack_low > top ? vm->stack_low : top;
        if (from < size) memset(vm->reg[A64_R_STACK].mem + from, 0, size - from);
        vm->stack_low = size;
    }
    for (int i = 0; i < 8; i++) vm->x[i] = i < nargs ? args[i] : 0;
    vm->x[8] = x8;
    vm->x[30] = A64_RET_MAGIC;
    vm->x[29] = 0;
    vm->pc = fn;
    vm->nzcv = 0;
    vm->depth++;
    int rc = run(vm);
    if (!rc && vm->fault) rc = 1;   // (a native that noted a fault and returned)
    vm->total_insns += vm->insns;
    vm->total_calls++;
    return rc;
}

