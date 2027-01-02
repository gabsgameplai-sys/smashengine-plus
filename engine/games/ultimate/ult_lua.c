// ult_lua.c — Ultimate's lua2cpp status code on the AArch64 interpreter (ult_lua.h, ult_a64.h).
//
// Layout of this file: the game's constants (lua_const names and values from the import cache's labels),
// loading a fighter (its module and lua2cpp_common into one interpreter; the set-up code runs once and
// registers the status table), the per-call context (the agent object and the lua stack in the call's arena,
// the entity's global table copied in and out), the natives (L2CValue and L2CAgent, then the lua_bind modules
// onto the ult_* systems, then the sv_* functions that read the lua stack), and the dispatch the status machine
// calls. Nothing translated is kept: the modules are read from the user's dump at run time.
//
// ref: each native cites the game function it stands for (main.bin's L2CValue methods were read for their
// semantics: ints are 64-bit, floats f32, mixed arithmetic is f32, division is always f32).
#include "ult_lua.h"
#include "sm_mii.h"
#include "ult_article.h"
#include "ult_work.h"
#include "ult_cmd.h"
#include "ult_motion.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "ult_a64.h"
#include "ult_hash.h"
#include "ult_hit.h"
#include "ult_math.h"
#include "ult_shf.h"
#include "ult_status.h"
#include "ult_lua_int.h"
#include "ult_fighters.h"
#include "ult_fxreq.h"
#include "ult_fighter.h"   // (ult_loader: the archive and label lists the match loader opened)
#include "sm_devenv.h"

// --- the game's constants ------------------------------------------------------------------------------------

typedef struct ConstDB {
    bool tried, ok;
    char *text;                 // the lua_const.rs file
    char **name;                // sorted
    u32 *val;
    int n;
    char **idx_name;            // const_value_table__ order (const_value_table.csv)
    u64 *idx_key;               // ... and its keys (what lib::lua_bind_get_value<int> is asked for)
    int nidx;
    s32 *table;                 // const_value_table__ values by index
} ConstDB;
static ConstDB g_c;

typedef struct NV { char *name; u32 val; } NV;
static int nv_cmp(const void *a, const void *b) { return strcmp(((const NV *)a)->name, ((const NV *)b)->name); }
static NV *g_nv;
// ult_lua_cval's index over g_nv: open addressing on the name's FNV-1a hash, each slot g_nv's index + 1 (0 empty). Each distinct name maps
// to the entry bsearch finds for it (the same answer as before the index, duplicates included). Built once, with the table; read-only after.
static int *g_nv_hash;
static u32 g_nv_hmask;
static u64 nv_fnv(const char *s)
{
    u64 h = 0xcbf29ce484222325ull;
    for (; *s; s++) h = (h ^ (u8)*s) * 0x100000001b3ull;
    return h;
}
static void nv_hash_build(int cnt)
{
    u32 cap = 1;
    while (cap < (u32)cnt * 2u + 2u) cap <<= 1;
    int *h = calloc(cap, sizeof *h);
    if (!h) return;
    for (int i = 0; i < cnt; i++) {
        if (i > 0 && !strcmp(g_nv[i].name, g_nv[i - 1].name)) continue;   // (a duplicate name: its first entry probed below stands for all)
        NV key = { g_nv[i].name, 0 };
        const NV *r = bsearch(&key, g_nv, (size_t)cnt, sizeof *g_nv, nv_cmp);
        if (!r) continue;
        u32 k = (u32)nv_fnv(g_nv[i].name) & (cap - 1);
        while (h[k]) k = (k + 1) & (cap - 1);
        h[k] = (int)(r - g_nv) + 1;
    }
    g_nv_hash = h;
    g_nv_hmask = cap - 1;
}
// n_get_value_int's index over const_value_table's keys: (key, table index) sorted by key then index, so the first match is the lowest index
// (what the linear scan found).
typedef struct KeyIx { u64 key; int ix; } KeyIx;
static KeyIx *g_idx_sorted;
static int keyix_cmp(const void *a, const void *b)
{
    const KeyIx *x = a, *y = b;
    return x->key < y->key ? -1 : x->key > y->key ? 1 : x->ix - y->ix;
}

static char *read_file(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *b = malloc((size_t)n + 1);
    if (!b || fread(b, 1, (size_t)n, f) != (size_t)n) {
        fclose(f);
        free(b);
        return NULL;
    }
    fclose(f);
    b[n] = 0;
    if (len) *len = (size_t)n;
    return b;
}

// The label lists: $ULT_LABELS_DIR, else the ones the match loader opened with (ult_open: the import cache's ultimate/labels,
// where the library's preparation puts them). (Until 2026-12-23 the fallback was a developer's drive.)
static const char *labels_dir(void)
{
    const char *d = getenv("ULT_LABELS_DIR");
    if (d && *d) return d;
    d = ult_loader_labels_dir();
    return d && *d ? d : "labels";
}
// A developer build's folder of the lua2cpp modules: $ULT_NRO_DIR, else an emulator dump's nro folder in the home folder
// (below). A module not there, and every module in a release build (NULL), is read
// from the data.arc the match loader opened (load_nro), where every copy of the game has them.
static const char *nro_dir(void)
{
#if defined(SM_DEV_TOOLS) && SM_DEV_TOOLS
    static char buf[512];
    const char *d = sm_dev_env(SM_DEV_ULT_NRO_DIR);
    if (d && *d) return d;
    const char *h = getenv("HOME");
    snprintf(buf, sizeof buf, "%s/emulator_codebases/dumps/ultimate_13.0.2/nro", h ? h : ".");
    return buf;
#else
    return NULL;
#endif
}

static u64 now_ns(void);
static u64 g_const_ns;
static bool consts_load(void)
{
    if (g_c.tried) return g_c.ok;
    g_c.tried = true;
    u64 t_start = now_ns();
    char path[600];
    snprintf(path, sizeof path, "%s/lua_const.rs", labels_dir());
    size_t n;
    char *txt = read_file(path, &n);
    if (!txt) {
        fprintf(stderr, "ult_lua: cannot read %s\n", path);
        return false;
    }
    // "    NAME: 0xHEX," or decimal, one per line, after "lua_consts!("
    int cap = 45000;
    g_nv = malloc((size_t)cap * sizeof *g_nv);
    int cnt = 0;
    char *p = strstr(txt, "lua_consts!(");
    p = p ? p + 12 : txt;
    while (*p) {
        char *eol = strchr(p, '\n');
        if (!eol) eol = p + strlen(p);
        char *s = p;
        while (*s == ' ') s++;
        char *colon = memchr(s, ':', (size_t)(eol - s));
        if (colon && colon > s && colon[1] == ' ') {
            char *v = colon + 2;
            char *end;
            u64 val;
            if (v[0] == '-') val = (u64)strtoll(v, &end, 10);
            else val = strtoull(v, &end, 0);
            if (end != v && cnt < cap) {
                *colon = 0;
                g_nv[cnt].name = s;
                g_nv[cnt].val = (u32)val;
                cnt++;
            }
        }
        p = *eol ? eol + 1 : eol;
    }
    qsort(g_nv, (size_t)cnt, sizeof *g_nv, nv_cmp);
    // Names the label set has no value for, which a native answers with and the status code compares against: the numbering is the engine's own, only
    // the native and the code's reads must agree (claim ult.lua.dead-area-consts). GroundUtility::check_dead_area2's results: OUTSIDE_UP keeps the 0 every
    // unknown name read before (Hero's Zoom, ult.brave.zoom-ceiling); the Dead status's init tells the four sides and NONE apart (ult.dead.area-out).
    static const struct { const char *name; u32 val; } kSupplement[] = {
        { "GROUND_DEAD_AREA_CHECK_RESULT_OUTSIDE_UP", 0 },
        { "GROUND_DEAD_AREA_CHECK_RESULT_OUTSIDE_DOWN", 1 },
        { "GROUND_DEAD_AREA_CHECK_RESULT_OUTSIDE_LEFT", 2 },
        { "GROUND_DEAD_AREA_CHECK_RESULT_OUTSIDE_RIGHT", 3 },
        { "GROUND_DEAD_AREA_CHECK_RESULT_NONE", 5 },
    };
    int nsup = 0;
    for (size_t k = 0; k < sizeof kSupplement / sizeof kSupplement[0]; k++) {
        NV key = { (char *)kSupplement[k].name, 0 };
        if (cnt + nsup < cap && !bsearch(&key, g_nv, (size_t)cnt, sizeof *g_nv, nv_cmp)) {
            g_nv[cnt + nsup].name = (char *)kSupplement[k].name;
            g_nv[cnt + nsup].val = kSupplement[k].val;
            nsup++;
        }
    }
    if (nsup) {
        cnt += nsup;
        qsort(g_nv, (size_t)cnt, sizeof *g_nv, nv_cmp);
    }
    g_c.text = txt;
    g_c.n = cnt;
    nv_hash_build(cnt);
    // const_value_table.csv: "0x<hash>,NAME" in table order
    snprintf(path, sizeof path, "%s/const_value_table.csv", labels_dir());
    char *csv = read_file(path, &n);
    if (!csv) {
        fprintf(stderr, "ult_lua: cannot read %s\n", path);
        return false;
    }
    g_c.idx_name = malloc(20000 * sizeof(char *));
    g_c.idx_key = malloc(20000 * sizeof(u64));
    int ni = 0;
    for (char *q = csv; *q && ni < 20000;) {
        char *eol = strchr(q, '\n');
        if (!eol) eol = q + strlen(q);
        char *comma = memchr(q, ',', (size_t)(eol - q));
        if (comma) {
            *eol = 0;
            if (eol > q && eol[-1] == '\r') eol[-1] = 0;
            g_c.idx_key[ni] = strtoull(q, NULL, 16);
            g_c.idx_name[ni++] = comma + 1;
        }
        q = eol + 1;
        if (!*eol && !*q) break;
    }
    g_c.nidx = ni;
    g_c.table = calloc((size_t)ni, sizeof(s32));
    if ((g_idx_sorted = malloc((size_t)(ni ? ni : 1) * sizeof *g_idx_sorted))) {
        for (int i = 0; i < ni; i++) g_idx_sorted[i] = (KeyIx){ g_c.idx_key[i], i };
        qsort(g_idx_sorted, (size_t)ni, sizeof *g_idx_sorted, keyix_cmp);
    }
    int missing = 0;
    for (int i = 0; i < ni; i++) {
        NV key = { g_c.idx_name[i], 0 };
        NV *r = bsearch(&key, g_nv, (size_t)cnt, sizeof *g_nv, nv_cmp);
        if (r) g_c.table[i] = (s32)r->val;
        else {
            missing++;
        }
    }
    if (missing) fprintf(stderr, "ult_lua: %d of %d const_value_table names have no value in lua_const.rs\n", missing, ni);
    g_c.ok = true;
    g_const_ns = now_ns() - t_start;
    return true;
}

// A named constant's value (ok false when unknown).
u32 ult_lua_cval(const char *name, bool *ok)
{
    if (g_nv_hash) {
        for (u32 k = (u32)nv_fnv(name) & g_nv_hmask; g_nv_hash[k]; k = (k + 1) & g_nv_hmask) {
            const NV *r = &g_nv[g_nv_hash[k] - 1];
            if (!strcmp(r->name, name)) {
                if (ok) *ok = true;
                return r->val;
            }
        }
        if (ok) *ok = false;
        return 0;
    }
    NV key = { (char *)name, 0 };
    NV *r = g_nv ? bsearch(&key, g_nv, (size_t)g_c.n, sizeof *g_nv, nv_cmp) : NULL;
    if (ok) *ok = r != NULL;
    return r ? r->val : 0;
}

// The name of a lua_const with that prefix and value (the first in name order), NULL when none or the table is not loaded yet (it loads with the first
// interpreted fighter; never loaded from here, so the presentation can call it from its own thread): COLLISION_SOUND_ATTR_ 0x3B -> COLLISION_SOUND_ATTR_RYU_PUNCH.
const char *ult_lua_cname(const char *prefix, u32 val)
{
    if (!g_c.ok || !g_nv) return NULL;
    const size_t pl = strlen(prefix);
    size_t lo = 0, hi = (size_t)g_c.n;
    while (lo < hi) {   // (the first name >= prefix)
        size_t mid = (lo + hi) / 2;
        if (strcmp(g_nv[mid].name, prefix) < 0) lo = mid + 1;
        else hi = mid;
    }
    for (size_t i = lo; i < (size_t)g_c.n && !strncmp(g_nv[i].name, prefix, pl); i++)
        if (g_nv[i].val == val) return g_nv[i].name;
    return NULL;
}

// --- a fighter's interpreter -------------------------------------------------------------------------------

typedef struct LuaFighter {
    char name[40];                    // the agent's name: the fighter's, or a weapon's ("wario_wariobike")
    char module[24];                  // the lua2cpp_<module>.nro that holds it (the fighter's)
    bool weapon;                      // a weapon agent (ult_lua_wpn.c): created in its fighter's module by the agent's name hash
    bool ok;
    UltVm *vm;
    u32 reg[LUA_MAXST][LN_COUNT];     // registered status functions (guest addresses), 0 none
    u32 nreg;
    // The Miis' special-move variants (claim ult.mii.loadout): the functions the module's customize-registration function (global key 61) sets
    // for each (special slot, variant 1..3), captured in the set-up; the game runs it per fighter with the chosen custom in two instance ints
    // (WAZA_CUSTOMIZE_ORG, _TO). It registers the lines past pre/main/end (init, exec, exit, check_attack ...) of the base special, of that
    // variant's own follow-up statuses and of a few shared ones: mii_reg[slot][variant][status - MII_ST0][line], 0 where the variant registers
    // nothing (the status initialiser's registration runs).
    u32 mii_reg[4][3][MII_NST][LN_COUNT];
    bool mii_ok;
    // the agent object graph the constructor built (arena image after the set-up), restored at the start of each call
    u8 *tmpl;
    u32 tmpl_size;
    u64 t_agent, t_boma, t_bobj, t_lstate, t_gt, t_enh;
    struct { u64 hash; u32 fn; } *fh; // the functions the set-up registered by hash (sv_set_function_hash): the statuses' uniq processes
    u32 nfh, cfh;
    u32 sys_status;                   // lua2cpp_common's sys_line_status_system_control: the per-frame status system line (calls the callbacks in the global table)
    int ntabs;                        // the agent's table members (L2CValues of type table; [0] is the global table at +0xc8)
    struct { u32 off; u64 tobj; bool uniq; } tabs[24];   // (uniq: the template's copy of the table holds no key twice, so its entry i is the only one of its key)
    int busy;                         // calls of this fighter's VM in progress (a native of one call can run another entity's status code: run_line)
    u64 used;                         // find_agent / lua_of's clock at its last use (the least recently used is the one unloaded, find_agent)
    u64 data_nil, data_consts;
    char errbuf[160];
} LuaFighter;

static UltLuaStats g_stats;
static int int_cmp(const void *a, const void *b) { const int x = *(const int *)a, y = *(const int *)b; return x < y ? -1 : x > y; }
static int g_stats_on = -1;   // (ult_lua_stats_enable; -1: not asked yet, the environment's ULT_LUA_STATS decides)
static bool stats_on(void)
{
    if (g_stats_on < 0) g_stats_on = sm_dev_env(SM_DEV_ULT_LUA_STATS) && strcmp(sm_dev_env(SM_DEV_ULT_LUA_STATS), "0") ? 1 : 0;
    return g_stats_on > 0;
}
void ult_lua_stats_enable(bool on) { g_stats_on = on ? 1 : 0; }
static int g_call_arg = -1;
static int g_call_kind;           // run_line: a CHECK_ATTACK call (line 12) with this contact kind in its collision table
static int g_call_nvals;          // run_line: L2CValue arguments for the function it calls, after the bool one (the damage statuses' leave_stop takes two)
static UltLuaVal g_call_vals[2];   // run_line: an L2CValue(bool) argument for the function it calls (-1 none)
FILE *g_ult_lua_trace;
#define g_trace g_ult_lua_trace
static void tv(FILE *f, const char *what, UltLuaVal a, UltLuaVal b, double r);
static char g_missing[64][400];       // natives a run asked for that aren't bound
// per status line (0 pre, 1 main, 2 end, 3 init, 4 exec; 8 the loop main shifted to, 9 the substatus): calls, instructions, time
typedef struct LineStat { u64 calls, insns, ns, max_insns; } LineStat;
static LineStat g_line[10];
static char *g_touched[400];           // distinct natives the runtime calls reached (mangled)
static int g_ntouched;
static u32 g_tick_id = 0xFFFFFFFFu;
static u64 g_tick_insns, g_tick_ns, g_tick_calls, g_max_tick_insns, g_max_tick_ns, g_max_tick_calls, g_ticks_active;
static int g_nmissing;

static void note_missing(const char *name)
{
    for (int i = 0; i < g_nmissing; i++)
        if (!strcmp(g_missing[i], name)) return;
    if (g_nmissing < 64) snprintf(g_missing[g_nmissing++], sizeof g_missing[0], "%s", name);
}

// A native called on another entity's module accessor (an address of the fake bomas past the caller's): runs on that entity, its work banks included.
static void boma_hook(UltVm *vm, int phase)
{
    LuaCtx *c = CX(vm);
    if (!c) return;
    if (phase == 0) {
        if (g_ult_audit) ult_lua_audit_native(vm);   // (the missing-request audit, ult_audit.h)
        c->self_e = NULL;
        u64 x0 = vm->x[0];
        if (!c->e || !c->boma || x0 < c->boma + 0x200 || x0 >= c->boma + 0x200 * (1 + LUA_NBOMA)) return;
        u32 k = (u32)((x0 - c->boma) / 0x200) - 1;
        if (k >= (u32)c->w->nentities) return;
        Entity *o = &c->w->entities[k];
        // Egg Lay's egg (YOSHI_EGG reads its param_special_n through the egg's accessor, IW_INT_YOSHI_EGG_OBJECT_ID): the params are the fighter's that made it (claim ult.yoshi.egg-lay-egg)
        if (o->kind == SM_KIND_ARTICLE && o->game == SM_GAME_ULTIMATE && o->art.kind == 0x39) {
            s32 by = ult_cart(o)->pkw[2] ? ult_cart(o)->pkw[3] - 1 : -1;   // (the spitter, kept by the egg: YOSHI_EGG's init cuts the capture)
            if (by < 0) by = ult_cext(c->e)->captured_by;
            if (by >= 0 && by < c->w->nentities) o = &c->w->entities[by];
        }
        if (o->kind != SM_KIND_FIGHTER || o->game != SM_GAME_ULTIMATE || o == c->e) return;
        c->self_e = c->e;
        c->self_pod = c->pod;
        c->e = o;
        c->pod = &ult_ext(o)->lua;
    } else if (c->self_e) {
        c->e = c->self_e;
        c->pod = c->self_pod;
        c->self_e = NULL;
    }
}

static void on_missing(UltVm *vm, const char *name)
{
    (void)vm;
    note_missing(name);
}

static u64 now_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (u64)ts.tv_sec * 1000000000ull + (u64)ts.tv_nsec;
}

// --- natives: L2CValue -----------------------------------------------------------------------------------------

static int n_v_int(UltVm *vm) { wrv(vm, vm->x[0], L2C_INT, (u64)(s64)(s32)vm->x[1]); return 0; }
static int n_v_bool(UltVm *vm) { wrv(vm, vm->x[0], L2C_BOOL, vm->x[1] & 1); return 0; }
static int n_v_float(UltVm *vm)
{
    u32 b;
    memcpy(&b, &vm->v[0].f[0], 4);
    wrv(vm, vm->x[0], L2C_NUM, b);
    return 0;
}
static int n_v_hash(UltVm *vm) { wrv(vm, vm->x[0], L2C_HASH, vm->x[1] & 0xFFFFFFFFFFull); return 0; }
static int n_v_ptr(UltVm *vm) { wrv(vm, vm->x[0], L2C_PTR, vm->x[1]); return 0; }
static int n_v_copy(UltVm *vm)
{
    UltLuaVal v = rdv(vm, vm->x[1]);
    a64_wr(vm, vm->x[0], &v, 16);
    return 0;
}
static int n_v_dtor(UltVm *vm) { (void)vm; return 0; }
static int n_v_as_int(UltVm *vm) { vm->x[0] = (u64)as_int(rdv(vm, vm->x[0])); return 0; }
static int n_v_as_num(UltVm *vm) { a64_retf(vm, as_num(rdv(vm, vm->x[0]))); return 0; }
static int n_v_as_bool(UltVm *vm) { vm->x[0] = truthy(rdv(vm, vm->x[0])); return 0; }
static int n_v_as_hash(UltVm *vm)
{
    UltLuaVal v = rdv(vm, vm->x[0]);
    vm->x[0] = v.type == L2C_HASH || v.type == L2C_INT ? v.raw : 0;
    return 0;
}
static int n_v_as_ptr(UltVm *vm)
{
    UltLuaVal v = rdv(vm, vm->x[0]);
    vm->x[0] = v.type == L2C_PTR ? v.raw : 0;
    return 0;
}
static int n_v_not(UltVm *vm) { wrv(vm, vm->x[8], L2C_BOOL, !truthy(rdv(vm, vm->x[0]))); return 0; }
static int n_v_eq(UltVm *vm)
{
    UltLuaVal a = rdv(vm, vm->x[0]), b = rdv(vm, vm->x[1]);
    vm->x[0] = v_eq(a, b);
    if (g_trace) tv(g_trace, "==", a, b, (double)vm->x[0]);
    return 0;
}

static u64 tab_slot(UltVm *vm, u64 t, u32 ktype, u64 key, bool create);
// A vector table (lua2cpp_common's Vector2 / Vector3: the fields x, y, z keyed by hash) with a number or another such table: the metatable's operator, element by element
// (Sephiroth's Wing multiplies its direction by rush_speed; claim ult.lua.vector-arith)
static bool arith_table(UltVm *vm, int op, UltLuaVal a, UltLuaVal b, u64 out)
{
    if (a.type != L2C_TABLE && b.type != L2C_TABLE) return false;
    UltLuaVal t = a.type == L2C_TABLE ? a : b;
    if (a64_rd32(vm, t.raw) != 0x31424154u) return false;
    u32 n = a64_rd32(vm, t.raw + 4);
    u64 ents = a64_rd64(vm, t.raw + 16);
    u64 nt = ult_lua_table_new(vm, n);
    if (!nt) return false;
    for (u32 i = 0; i < n; i++) {
        struct { u64 key; u32 ktype, pad; UltLuaVal v; } e;
        a64_rd(vm, ents + (u64)i * sizeof e, &e, sizeof e);
        UltLuaVal x = e.v, y = { L2C_VOID, 0, 0 };
        UltLuaVal o = a.type == L2C_TABLE ? b : a;   // the other operand
        if (o.type == L2C_TABLE) {
            u64 s = tab_slot(vm, o.raw, e.ktype, e.key, false);
            if (!s) continue;
            a64_rd(vm, s, &y, sizeof y);
        } else {
            y = o;
        }
        bool xn = x.type == L2C_NUM || x.type == L2C_INT, yn = y.type == L2C_NUM || y.type == L2C_INT;
        if (!xn || !yn) continue;
        f32 l = a.type == L2C_TABLE ? as_num(x) : as_num(y), r = a.type == L2C_TABLE ? as_num(y) : as_num(x), v;
        switch (op) {
        case 0: v = l + r; break;
        case 1: v = l - r; break;
        case 2: v = l * r; break;
        default: v = l / r; break;
        }
        u64 ns = tab_slot(vm, nt, e.ktype, e.key, true);
        UltLuaVal rv = { L2C_NUM, 0, raw_f(v) };
        a64_wr(vm, ns, &rv, sizeof rv);
    }
    wrv(vm, out, L2C_TABLE, nt);
    return true;
}
// arithmetic (main: operator+ - * /): same types int/int -> int, num/num -> f32, mixed -> f32, else void-ish zero
static int arith(UltVm *vm, int op)
{
    UltLuaVal a = rdv(vm, vm->x[0]), b = rdv(vm, vm->x[1]);
    u64 out = vm->x[8];
    if (arith_table(vm, op, a, b, out)) return 0;
    if (op != 3 && a.type == L2C_INT && b.type == L2C_INT) {
        u64 r = op == 0 ? a.raw + b.raw : op == 1 ? a.raw - b.raw : a.raw * b.raw;
        wrv(vm, out, L2C_INT, r);
        return 0;
    }
    bool an = a.type == L2C_NUM || a.type == L2C_INT || a.type == L2C_HASH;
    bool bn = b.type == L2C_NUM || b.type == L2C_INT || b.type == L2C_HASH;
    if (!(an && bn) || (op != 3 && a.type == b.type && a.type != L2C_NUM)) {
        // main returns int 0 for same-typed non-numbers and float 0 for the rest; neither is reached by the code surveyed
        wrv(vm, out, L2C_NUM, 0);
        return 0;
    }
    f32 x = as_num(a), y = as_num(b), r;
    switch (op) {
    case 0: r = x + y; break;
    case 1: r = x - y; break;
    case 2: r = x * y; break;
    default: r = x / y; break;
    }
    wrv(vm, out, L2C_NUM, raw_f(r));
    if (g_trace) tv(g_trace, op == 0 ? "+" : op == 1 ? "-" : op == 2 ? "*" : "/", a, b, (double)r);
    return 0;
}
static int n_v_add(UltVm *vm) { return arith(vm, 0); }
static int n_v_sub(UltVm *vm) { return arith(vm, 1); }
static int n_v_mul(UltVm *vm) { return arith(vm, 2); }
static int n_v_div(UltVm *vm) { return arith(vm, 3); }
static int n_v_neg(UltVm *vm)
{
    UltLuaVal a = rdv(vm, vm->x[0]);
    if (a.type == L2C_INT) wrv(vm, vm->x[8], L2C_INT, (u64)(-(s64)a.raw));
    else wrv(vm, vm->x[8], L2C_NUM, raw_f(-as_num(a)));
    return 0;
}
static int n_v_or(UltVm *vm)
{
    UltLuaVal a = rdv(vm, vm->x[0]), b = rdv(vm, vm->x[1]);
    wrv(vm, vm->x[8], L2C_INT, (u64)(as_int(a) | as_int(b)));
    return 0;
}
static int n_v_long(UltVm *vm) { wrv(vm, vm->x[0], L2C_INT, vm->x[1]); return 0; }
static int n_v_ulong(UltVm *vm) { wrv(vm, vm->x[0], L2C_INT, vm->x[1]); return 0; }   // (L2CValue(unsigned long))
// operator%: integers (C++ remainder; a zero divisor gives 0), another type is the float remainder cut to an int
static int n_v_mod(UltVm *vm)
{
    UltLuaVal a = rdv(vm, vm->x[0]), b = rdv(vm, vm->x[1]);
    s64 x = as_int(a), y = as_int(b);
    wrv(vm, vm->x[8], L2C_INT, (u64)(y ? x % y : 0));
    return 0;
}
static int n_v_uint(UltVm *vm) { wrv(vm, vm->x[0], L2C_INT, (u64)(u32)vm->x[1]); return 0; }
static int n_v_and(UltVm *vm)
{
    UltLuaVal a = rdv(vm, vm->x[0]), b = rdv(vm, vm->x[1]);
    wrv(vm, vm->x[8], L2C_INT, (u64)(as_int(a) & as_int(b)));
    return 0;
}
static void tv(FILE *f, const char *what, UltLuaVal a, UltLuaVal b, double r)
{
    fprintf(f, "  %s: t%u:%g  t%u:%g  -> %g\n", what, a.type, a.type == L2C_NUM ? (double)as_num(a) : (double)(s64)a.raw, b.type,
            b.type == L2C_NUM ? (double)as_num(b) : (double)(s64)b.raw, r);
}

static int cmp_lt(UltVm *vm, bool le)
{
    UltLuaVal a = rdv(vm, vm->x[0]), b = rdv(vm, vm->x[1]);
    bool r = false;
    if (a.type == L2C_INT && b.type == L2C_INT) r = le ? (s64)a.raw <= (s64)b.raw : (s64)a.raw < (s64)b.raw;
    else if ((a.type == L2C_NUM || a.type == L2C_INT) && (b.type == L2C_NUM || b.type == L2C_INT)) {
        f32 x = as_num(a), y = as_num(b);
        r = le ? x <= y : x < y;
    }
    if (g_trace) tv(g_trace, le ? "<=" : "<", a, b, r);
    vm->x[0] = r;
    return 0;
}
static int n_v_lt(UltVm *vm) { return cmp_lt(vm, false); }
static int n_v_le(UltVm *vm) { return cmp_lt(vm, true); }

// L2CTable: an object of the guest's own (operator new gave it 0x48 bytes): magic, count, capacity, entries (guest pointer).
// Entries are {key, key type, value}; keys are ints or hashes. The agent's global table is one of these, filled from the entity's
// UltLuaPod at the start of a call and read back at its end (top-level scalars only: nested tables don't persist).
#define TAB_MAGIC 0x31424154u
typedef struct GEnt { u64 key; u32 ktype, pad; UltLuaVal v; } GEnt;

static void tab_init(UltVm *vm, u64 t, u32 cap)
{
    if (cap < 4) cap = 4;
    a64_wr32(vm, t, TAB_MAGIC);
    a64_wr32(vm, t + 4, 0);
    a64_wr32(vm, t + 8, cap);
    a64_wr64(vm, t + 16, a64_alloc(vm, cap * (u32)sizeof(GEnt)));
}
u64 ult_lua_table_new(UltVm *vm, u32 cap)
{
    u64 t = a64_alloc(vm, 0x48);
    if (t) tab_init(vm, t, cap);
    return t;
}
// A link event's table (app::<Event>::new_l2c_table): the key Hash40 0x11f63699bf holds a pointer to the event's constructor, which the lua2cpp
// helper calls (blr) to make the LinkEvent object it then fills, sends and frees (claim ult.elight.change-event). The constructor and the
// object's destructor are engine natives ("ult$linkevent_new", "ult$linkevent_del").
u64 ult_lua_linkevent_table(UltVm *vm)
{
    u64 t = ult_lua_table_new(vm, 8);
    u64 s = t ? tab_slot(vm, t, L2C_HASH, 0x11f63699bfull, true) : 0;
    if (!s) return 0;
    UltLuaVal v = { L2C_PTR, 0, a64_stub_addr(vm, "ult$linkevent_new") };
    if (!a64_stub_addr(vm, "ult$linkevent_del")) return 0;   // (made before the guest can call it)
    a64_wr(vm, s, &v, sizeof v);
    return t;
}
void ult_lua_table_set_bool(UltVm *vm, u64 t, u64 key, bool v)
{
    u64 s = t ? tab_slot(vm, t, L2C_HASH, key & 0xFFFFFFFFFFull, true) : 0;
    if (!s) return;
    UltLuaVal b = { L2C_BOOL, 0, v ? 1u : 0u };
    a64_wr(vm, s, &b, sizeof b);
}
// A hash-keyed entry of a table (the link events' kind and motion: LinkEvent::load_from_l2c_table, claim ult.demon.dive-hold)
bool ult_lua_table_hash_get(UltVm *vm, u64 t, u64 key, UltLuaVal *out)
{
    u64 s = t ? tab_slot(vm, t, L2C_HASH, key & 0xFFFFFFFFFFull, false) : 0;
    if (!s) return false;
    *out = rdv(vm, s);
    return true;
}
// ref: lib::Rect::store_l2c_table: a table {left, right, top, bottom} of numbers (the Rect's four floats in memory order; Hero's Zoom reads "top" of the camera's and the death zone's rectangles;
// claim ult.brave.zoom-rects). r holds the four floats in that order.
u64 ult_lua_rect_table(UltVm *vm, const f32 r[4])
{
    static const char *const kNames[4] = { "left", "right", "top", "bottom" };
    u64 t = ult_lua_table_new(vm, 8);
    for (int i = 0; t && i < 4; i++) {
        u64 sp = tab_slot(vm, t, L2C_HASH, ult_hash40(kNames[i]), true);
        if (!sp) return 0;
        UltLuaVal v = { L2C_NUM, 0, raw_f(r[i]) };
        a64_wr(vm, sp, &v, sizeof v);
    }
    return t;
}
// ref: AttackData::store_l2c_table: a table of the attack's data; only serial_hit_frame_ is read (Meta Knight's Drill Rush loop, lua2cpp_metaknight +0x30b0, copies it to its HIT_FRAME and clears
// STATUS_SPECIAL_S_WORK_FLAG_HIT when it is not above the loop's frame count). The game's value is not known; the flag the contact raises (ult_cpp_inflicted) survives the loop to its end in
// every recording, so the table holds a count no loop reaches (claim ult.metaknight.rush-hit-end)
u64 ult_lua_attackdata_table(UltVm *vm, const f32 *offset)
{
    u64 t = ult_lua_table_new(vm, 8);
    u64 sp = t ? tab_slot(vm, t, L2C_HASH, ult_hash40("serial_hit_frame_"), true) : 0;
    if (!sp) return 0;
    UltLuaVal v = { L2C_INT, 0, 0x7fff };
    a64_wr(vm, sp, &v, sizeof v);
    if (offset) {   // offset_: the box's offset from its node as {x, y, z} (Pyra / Mythra's sword boxes read the first box's and their own to spread along the blade, claim ult.elight.attack-offset)
        u64 pt = ult_lua_table_new(vm, 4);
        u64 sx = pt ? tab_slot(vm, pt, L2C_HASH, 0x18cdc1683ull, true) : 0, sy = pt ? tab_slot(vm, pt, L2C_HASH, 0x1fbdb2615ull, true) : 0, sz = pt ? tab_slot(vm, pt, L2C_HASH, 0x162d277afull, true) : 0;
        u64 so = sx && sy && sz ? tab_slot(vm, t, L2C_HASH, 0x7af5c7bf6ull, true) : 0;
        if (!so) return 0;
        UltLuaVal vx = { L2C_NUM, 0, raw_f(offset[0]) }, vy = { L2C_NUM, 0, raw_f(offset[1]) }, vz = { L2C_NUM, 0, raw_f(offset[2]) }, vt = { L2C_TABLE, 0, pt };
        a64_wr(vm, sx, &vx, sizeof vx);
        a64_wr(vm, sy, &vy, sizeof vy);
        a64_wr(vm, sz, &vz, sizeof vz);
        a64_wr(vm, so, &vt, sizeof vt);
    }
    return t;
}
// ref: Rhombus2::store_l2c_table: a table {up, down, left, right}, each {x, y} (the fighter's rhombus points in the world; the keys are hash40 "up" "down" "left" "right" "x" "y"; claim
// ult.ground.rhombus-table). p holds the four points in that order.
u64 ult_lua_rhombus_table(UltVm *vm, const f32 p[4][2])
{
    static const u64 kKeys[4] = { 0x24394ee70ull, 0x41cff903bull, 0x47a67e768ull, 0x5b4ca7514ull };
    u64 t = ult_lua_table_new(vm, 8);
    for (int i = 0; t && i < 4; i++) {
        u64 pt = ult_lua_table_new(vm, 4);
        u64 sx = pt ? tab_slot(vm, pt, L2C_HASH, 0x18cdc1683ull, true) : 0, sy = pt ? tab_slot(vm, pt, L2C_HASH, 0x1fbdb2615ull, true) : 0;
        u64 sp = sx && sy ? tab_slot(vm, t, L2C_HASH, kKeys[i], true) : 0;
        if (!sp) return 0;
        UltLuaVal vx = { L2C_NUM, 0, raw_f(p[i][0]) }, vy = { L2C_NUM, 0, raw_f(p[i][1]) }, vt = { L2C_TABLE, 0, pt };
        a64_wr(vm, sx, &vx, sizeof vx);
        a64_wr(vm, sy, &vy, sizeof vy);
        a64_wr(vm, sp, &vt, sizeof vt);
    }
    return t;
}
// ref: lib::L2CAgent::pairs(const L2CValue& table) -> std::vector<L2CValue> at x8 (begin, end, capacity), two L2CValues (key, value) per entry: the array part first (int keys), then the hash part
// (hash keys), the order the table keeps them (main+0x3732260: the array part's non-nil slots with their index, the map's nodes with their 40-bit hash). A value that is not a table gives an empty vector.
static int n_pairs(UltVm *vm)
{
    UltLuaVal t = rdv(vm, vm->x[1]);
    u64 out = vm->x[8];
    a64_wr64(vm, out, 0);
    a64_wr64(vm, out + 8, 0);
    a64_wr64(vm, out + 16, 0);
    if (t.type != L2C_TABLE || a64_rd32(vm, t.raw) != TAB_MAGIC) return 0;
    u32 n = a64_rd32(vm, t.raw + 4);
    u64 ents = a64_rd64(vm, t.raw + 16);
    if (n == 0) return 0;
    u64 vec = a64_alloc(vm, n * 32u);
    if (!vec) return a64_fault(vm, "pairs: out of arena");
    u32 k = 0;
    for (int pass = 0; pass < 2; pass++) {
        for (u32 i = 0; i < n; i++) {
            GEnt e;
            a64_rd(vm, ents + (u64)i * sizeof e, &e, sizeof e);
            if ((e.ktype == L2C_INT) != (pass == 0)) continue;
            UltLuaVal key = { e.ktype, 0, e.key };
            a64_wr(vm, vec + (u64)k * 32, &key, sizeof key);
            a64_wr(vm, vec + (u64)k * 32 + 16, &e.v, sizeof e.v);
            k++;
        }
    }
    a64_wr64(vm, out, vec);
    a64_wr64(vm, out + 8, vec + (u64)k * 32);
    a64_wr64(vm, out + 16, vec + (u64)k * 32);
    return 0;
}
// ref: lib::L2CValue::length() const: a table's entry count (0 for anything else)
static int n_v_length(UltVm *vm)
{
    UltLuaVal v = rdv(vm, vm->x[0]);
    u64 t = v.type == L2C_TABLE ? v.raw : 0;
    vm->x[0] = t && a64_rd32(vm, t) == TAB_MAGIC ? a64_rd32(vm, t + 4) : 0;
    return 0;
}
static u64 tab_slot(UltVm *vm, u64 t, u32 ktype, u64 key, bool create)
{
    if (a64_rd32(vm, t) != TAB_MAGIC) return 0;
    u32 n = a64_rd32(vm, t + 4), cap = a64_rd32(vm, t + 8);
    u64 ents = a64_rd64(vm, t + 16);
    const u8 *he = n ? a64_host(vm, ents, n * (u32)sizeof(GEnt), false) : NULL;
    const u32 ch = (u32)(((t >> 4) * 0x9E3779B1u) ^ ((u32)key * 0x85EBCA77u) ^ (u32)(key >> 32) ^ ktype) & 255u;
    if (he) {   // (the entries all mapped: scanned in place, the reads below would all succeed)
        if (vm->tcache[ch].t == t && vm->tcache[ch].key == key && vm->tcache[ch].ktype == ktype && vm->tcache[ch].idx < n) {
            const u32 i = vm->tcache[ch].idx;
            u64 k;
            u32 kt;
            memcpy(&k, he + (size_t)i * sizeof(GEnt) + offsetof(GEnt, key), sizeof k);
            memcpy(&kt, he + (size_t)i * sizeof(GEnt) + offsetof(GEnt, ktype), sizeof kt);
            if (kt == ktype && k == key) return ents + (u64)i * sizeof(GEnt) + 16;
        }
        for (u32 i = 0; i < n; i++) {
            u64 k;
            u32 kt;
            memcpy(&k, he + (size_t)i * sizeof(GEnt) + offsetof(GEnt, key), sizeof k);
            memcpy(&kt, he + (size_t)i * sizeof(GEnt) + offsetof(GEnt, ktype), sizeof kt);
            if (kt == ktype && k == key) {
                vm->tcache[ch].t = t, vm->tcache[ch].key = key, vm->tcache[ch].ktype = ktype, vm->tcache[ch].idx = i;
                return ents + (u64)i * sizeof(GEnt) + 16;
            }
        }
    } else
        for (u32 i = 0; i < n; i++) {
            GEnt e;
            a64_rd(vm, ents + (u64)i * sizeof e, &e, sizeof e);
            if (e.ktype == ktype && e.key == key) return ents + (u64)i * sizeof e + 16;
        }
    if (!create) return 0;
    if (n == cap) {
        u64 ne = a64_alloc(vm, cap * 2 * (u32)sizeof(GEnt));
        if (!ne) return 0;
        for (u32 i = 0; i < n; i++) {
            GEnt e;
            a64_rd(vm, ents + (u64)i * sizeof e, &e, sizeof e);
            a64_wr(vm, ne + (u64)i * sizeof e, &e, sizeof e);
        }
        ents = ne;
        cap *= 2;
        a64_wr64(vm, t + 16, ents);
        a64_wr32(vm, t + 8, cap);
    }
    GEnt e = { key, ktype, 0, { L2C_VOID, 0, 0 } };
    a64_wr(vm, ents + (u64)n * sizeof e, &e, sizeof e);
    a64_wr32(vm, t + 4, n + 1);
    return ents + (u64)n * sizeof e + 16;
}
static int ix_common(UltVm *vm, u32 ktype, u64 key)
{
    UltLuaVal t = rdv(vm, vm->x[0]);
    if (t.type == L2C_TABLE) {
        u64 s = tab_slot(vm, t.raw, ktype, key, true);
        if (!s) return vm->fault ? 1 : a64_fault(vm, "table access failed");
        vm->x[0] = s;
        return 0;
    }
    vm->x[0] = a64_alloc(vm, 16);   // (indexing a non-table: a nil temporary)
    return vm->fault != NULL;
}
static int n_v_ix_int(UltVm *vm) { return ix_common(vm, L2C_INT, (u64)(s64)(s32)vm->x[1]); }
static int n_v_ix_hash(UltVm *vm) { return ix_common(vm, L2C_HASH, vm->x[1] & 0xFFFFFFFFFFull); }
static int n_v_ix_val(UltVm *vm)
{
    UltLuaVal k = rdv(vm, vm->x[1]);
    if (k.type == L2C_INT) return ix_common(vm, L2C_INT, k.raw);
    if (k.type == L2C_HASH) return ix_common(vm, L2C_HASH, k.raw);
    return a64_fault(vm, "L2CValue::operator[](L2CValue) with a key of type %u", k.type);
}
static int n_v_void(UltVm *vm) { wrv(vm, vm->x[0], L2C_VOID, 0); return 0; }
static int n_v_table(UltVm *vm) { wrv(vm, vm->x[0], L2C_TABLE, vm->x[1]); return 0; }
// ref: lib::L2CValue::L2CValue(L2CInnerFunctionBase*): a closure (Mr. Game & Watch's Judge sorts his number panel with one); kept as a pointer, nothing calls it
static int n_v_fnptr(UltVm *vm) { wrv(vm, vm->x[0], L2C_PTR, vm->x[1]); return 0; }
static int n_table_ctor(UltVm *vm)
{
    tab_init(vm, vm->x[0], (u32)vm->x[1]);
    return vm->fault != NULL;
}

// --- natives: L2CAgent (lua stack and math) -------------------------------------------------------------------

static int n_clear_lua_stack(UltVm *vm) { CX(vm)->nls = 0; return 0; }
static int n_push_lua_stack(UltVm *vm)
{
    LuaCtx *c = CX(vm);
    if (c->nls >= 32) return a64_fault(vm, "lua stack overflow");
    c->ls[c->nls++] = rdv(vm, vm->x[1]);
    return 0;
}
static int n_pop_lua_stack(UltVm *vm)
{
    LuaCtx *c = CX(vm);
    s32 idx = (s32)vm->x[1];
    UltLuaVal v = { 0, 0, 0 };
    if (idx >= 1 && idx <= c->nls) v = c->ls[idx - 1];
    else if (idx <= 0 && c->nls + idx >= 0 && c->nls > 0) v = c->ls[c->nls - 1 + idx];
    a64_wr(vm, vm->x[8], &v, 16);
    return 0;
}
static int math1(UltVm *vm, int which)
{
    f32 x = as_num(rdv(vm, vm->x[0])), r = 0.0F, s, c;
    switch (which) {
    case 0: r = x < 0.0F ? -x : x; break;                 // abs (ints stay ints in main; the code surveyed uses floats)
    case 1: ult_sincos(x, &s, &c); r = s; break;
    case 2: ult_sincos(x, &s, &c); r = c; break;
    case 3: r = x * (180.0F / ULT_PI); break;              // math_deg
    case 4: r = x * (ULT_PI / 180.0F); break;              // math_rad
    default: r = x >= 0.0F ? sm_sqrtf(x) : 0.0F; break;
    }
    UltLuaVal a = rdv(vm, vm->x[0]);
    if (which == 0 && a.type == L2C_INT) wrv(vm, vm->x[8], L2C_INT, (u64)((s64)a.raw < 0 ? -(s64)a.raw : (s64)a.raw));
    else wrv(vm, vm->x[8], L2C_NUM, raw_f(r));
    return 0;
}
static int n_math_abs(UltVm *vm) { return math1(vm, 0); }
static int n_math_sin(UltVm *vm) { return math1(vm, 1); }
static int n_math_cos(UltVm *vm) { return math1(vm, 2); }
static int n_math_deg(UltVm *vm) { return math1(vm, 3); }
static int n_math_rad(UltVm *vm) { return math1(vm, 4); }
static int n_math_sqrt(UltVm *vm) { return math1(vm, 5); }
static int n_math_atan(UltVm *vm)   // math_atan(y, x): atan2f
{
    f32 y = as_num(rdv(vm, vm->x[0])), x = as_num(rdv(vm, vm->x[1]));
    wrv(vm, vm->x[8], L2C_NUM, raw_f(ult_atan2(y, x)));
    return 0;
}
// math_acos / math_asin (Diddy's Rocketbarrel aims with one): by atan2, no libm in the sim (claim ult.lua.math-acos)
static int n_math_acos(UltVm *vm)
{
    f32 x = as_num(rdv(vm, vm->x[0]));
    x = x > 1.0F ? 1.0F : x < -1.0F ? -1.0F : x;
    wrv(vm, vm->x[8], L2C_NUM, raw_f(ult_atan2(sm_sqrtf(1.0F - x * x), x)));
    return 0;
}
static int n_math_asin(UltVm *vm)
{
    f32 x = as_num(rdv(vm, vm->x[0]));
    x = x > 1.0F ? 1.0F : x < -1.0F ? -1.0F : x;
    wrv(vm, vm->x[8], L2C_NUM, raw_f(ult_atan2(x, sm_sqrtf(1.0F - x * x))));
    return 0;
}
static int n_setmetatable(UltVm *vm)
{
    // tables with metatables are the code's own (vector helpers); the global table needs none. It returns the table (Vector2__create's result)
    UltLuaVal t = rdv(vm, vm->x[1]);
    wrv(vm, vm->x[8], t.type, t.raw);
    return 0;
}

// --- natives: the agent's registration and the base library -----------------------------------------------------

static int n_new(UltVm *vm)
{
    vm->x[0] = a64_alloc(vm, (u32)vm->x[0]);
    return vm->fault != NULL;
}
static int n_delete(UltVm *vm) { (void)vm; return 0; }
static int n_memcpy(UltVm *vm)   // (also memmove: the source is read whole first)
{
    u64 d = vm->x[0], s = vm->x[1], n = vm->x[2];
    if (n > 0x10000) return a64_fault(vm, "memcpy of %llu bytes", (unsigned long long)n);
    u8 tmp[0x10000];
    if (!a64_rd(vm, s, tmp, (u32)n) || !a64_wr(vm, d, tmp, (u32)n)) return 1;
    return 0;
}
static int n_memset(UltVm *vm)
{
    u64 d = vm->x[0], n = vm->x[2];
    if (n > 0x100000) return a64_fault(vm, "memset of %llu bytes", (unsigned long long)n);
    u8 tmp[1024];
    memset(tmp, (int)(vm->x[1] & 0xFF), sizeof tmp);
    for (u64 o = 0; o < n; o += sizeof tmp) {
        u32 k = n - o < sizeof tmp ? (u32)(n - o) : (u32)sizeof tmp;
        if (!a64_wr(vm, d + o, tmp, k)) return 1;
    }
    return 0;
}

// ref: lua2cpp::L2CAgentBase::sv_set_status_func(L2CValue const& status, L2CValue const& line, void* fn)
// The Mii customize capture (ult_lua_setup_mii): while on, every registration goes to mii_reg[slot][variant] instead of reg.
static struct { bool on; u32 org, to, org_id, to_id; s32 slot, variant; } g_mii;

static int n_sv_set_status_func(UltVm *vm)
{
    LuaCtx *c = CX(vm);
    UltLuaVal st = rdv(vm, vm->x[1]), ln = rdv(vm, vm->x[2]);
    s64 s = as_int(st), l = as_int(ln);
    if (g_mii.on) {
        if (s >= MII_ST0 && s < MII_ST0 + MII_NST && l >= 0 && l < LN_COUNT) c->f->mii_reg[g_mii.slot][g_mii.variant][s - MII_ST0][l] = (u32)vm->x[3];
        else fprintf(stderr, "ult_lua: %s: customize registration of status 0x%llx line %lld out of the Mii range\n", c->f->name, (long long)s, (long long)l);
        return 0;
    }
    if (g_trace) fprintf(g_trace ? g_trace : stderr, "  sv_set_status_func(status 0x%llx type %u, line %lld type %u, fn 0x%llx)\n", (long long)s, st.type, (long long)l, ln.type, (unsigned long long)vm->x[3]);
    if (s < 0 || s >= LUA_MAXST || l < 0 || l >= LN_COUNT) return 0;   // (statuses past the table aren't reached)
    c->f->reg[s][l] = (u32)vm->x[3];
    // R.O.B.'s Arm Rotor: the exec and exec_stop registered on SPECIAL_S (0x1dd) also run in its sub-statuses SPECIAL_S_ATTACK (0x1e1) and _END (0x1e2); the exec tests the status itself and counts
    // the spin's angular speed down, which ends the attack after 24 frames (sp_robot_art 518; claim ult.robot.armspin-exec)
    if (s == 0x1dd && (l == LN_EXEC || l == LN_EXEC_STOP) && !strcmp(c->f->module, "robot") && !c->f->weapon) c->f->reg[0x1e1][l] = c->f->reg[0x1e2][l] = (u32)vm->x[3];
    if ((u32)s + 1 > c->f->nreg) c->f->nreg = (u32)s + 1;
    return 0;
}
static int n_nop(UltVm *vm) { (void)vm; return 0; }
bool ult_lua_core_is_nop(A64Native fn) { return fn == n_nop; }   // (the missing-request audit, ult_lua_audit_native)
// ref: lib::L2CAgent::sv_set_function_hash(void* fn, Hash40 name): a function the C++ side finds by name (FighterStatusUniqProcess<Status>_<line>)
static int n_sv_set_function_hash(UltVm *vm)
{
    LuaCtx *c = CX(vm);
    LuaFighter *f = c->f;
    if (f->nfh == f->cfh) {
        f->cfh = f->cfh ? f->cfh * 2 : 256;
        f->fh = realloc(f->fh, (size_t)f->cfh * sizeof *f->fh);
    }
    for (u32 i = 0; i < f->nfh; i++)
        if (f->fh[i].hash == (vm->x[2] & 0xFFFFFFFFFFull)) { f->fh[i].fn = (u32)vm->x[1]; return 0; }
    f->fh[f->nfh].hash = vm->x[2] & 0xFFFFFFFFFFull;
    f->fh[f->nfh].fn = (u32)vm->x[1];
    f->nfh++;
    return 0;
}
// lib::L2CAgent::L2CAgent(lua_State*): the agent keeps its lua_State at +8 (the generated code passes [agent+8] to the sv_* functions)
static int n_l2cagent_ctor(UltVm *vm)
{
    a64_wr64(vm, vm->x[0] + 8, vm->x[1]);
    return 0;
}

// --- the engine side: shared helpers ---------------------------------------------------------------------------




// WorkModule: ids as the game numbers them (ult_work.c: the banks; an id outside them stops the call loudly)
static int n_w_is_flag(UltVm *vm)
{
    NEED_ENT(vm);
    bool b = false;
    if ((u32)vm->x[1] == 0) {   // a constant the label list has no name for reads 0 (Dolly's neutral and side specials test one in their pre): a flag nothing sets (claim ult.lua.unnamed-flag)
        vm->x[0] = 0;
        return 0;
    }
    if (!ult_wk_get_flag(ult_ext(E(vm)), (u32)vm->x[1], &b)) return a64_fault(vm, "WorkModule::is_flag id 0x%x", (u32)vm->x[1]);
    // Link's SPECIAL_LW_BLAST (SW_FLAG_BOMB_BLAST 0x2100000F, set by the motion's script): the main loop links the bomb by IW_INT_BOMB_OBJECT_ID and sends it a link event that sets it off;
    // the event's machinery (Lua tables, vtables) is not run: the bomb goes off here and the flag is read as clear (claim ult.link.bomb-blast)
    if (b && (u32)vm->x[1] == 0x2100000Fu && ult_cext(E(vm))->status == 485 && !strcmp(ult_char(W(vm), E(vm))->base.name, "link")) {
        s32 oid = 0;
        if (ult_wk_get_int(ult_ext(E(vm)), 0x100000C3u, &oid) && (u32)oid > 0x50000000u && (u32)oid - 0x50000001u < (u32)W(vm)->nentities) ult_article_detonate(W(vm), &W(vm)->entities[(u32)oid - 0x50000001u]);
        ult_wk_set_flag(ult_ext(E(vm)), 0x2100000Fu, false);
        b = false;
    }
    if (g_trace) fprintf(g_trace, "  [t%u e%d] is_flag(0x%x) = %d\n", W(vm)->tick, entity_index(W(vm), E(vm)), (u32)vm->x[1], b);
    vm->x[0] = b;
    return 0;
}
static int set_flag(UltVm *vm, u32 id, bool on)
{
    NEED_ENT(vm);
    if (g_trace) fprintf(g_trace, "  [t%u e%d] set_flag(0x%x, %d)\n", W(vm)->tick, entity_index(W(vm), E(vm)), id, on);
    if (on && id && id == ult_dolly_decide_flag()) ult_dolly_decide(W(vm), E(vm));   // (Terry: the strength of the move, by the special button: ult_dolly.c)
    if (on && id == 0x21000003u && !ult_jump_mini_allowed(W(vm), E(vm))) return 0;   // (RESERVE_JUMP_MINI: the short-hop macro option, ult_game.c)
    if (!ult_wk_set_flag(ult_ext(E(vm)), id, on)) return a64_fault(vm, "WorkModule flag id 0x%x", id);
    if (on) ult_flag_native(W(vm), E(vm), id);
    return 0;
}
static int n_w_on_flag(UltVm *vm) { return set_flag(vm, (u32)vm->x[1], true); }
static int n_w_off_flag(UltVm *vm) { return set_flag(vm, (u32)vm->x[1], false); }
static int n_w_set_flag(UltVm *vm) { return set_flag(vm, (u32)vm->x[2], (vm->x[1] & 1) != 0); }   // set_flag(boma, bool, id)
// ref: WorkModule::turn_off_flag(boma, id) -> bool: the flag was on (and is off now); Mewtwo's Confusion throw reads its HIT flag so (claim ult.mewtwo.confusion-catch)
static int n_w_turn_off_flag(UltVm *vm)
{
    NEED_ENT(vm);
    bool b = false;
    u32 id = (u32)vm->x[1];
    if (!ult_wk_get_flag(ult_ext(E(vm)), id, &b)) return a64_fault(vm, "WorkModule::turn_off_flag id 0x%x", id);
    if (b) ult_wk_set_flag(ult_ext(E(vm)), id, false);
    vm->x[0] = b;
    return 0;
}

static int n_w_get_int(UltVm *vm)
{
    if (g_mii.on) {   // the Mii customize capture (the set-up code asks which special is replaced and by which custom)
        vm->x[0] = (u64)(s64)((u32)vm->x[1] == g_mii.org_id ? g_mii.org : (u32)vm->x[1] == g_mii.to_id ? g_mii.to : 0);
        return 0;
    }
    NEED_ENT(vm);
    s32 v = 0;
    {   // a weapon's accessor (Steve's cart, read by his rider's main)
        LuaCtx *c = CX(vm);
        u64 b = vm->x[0];
        if (c->boma && b >= c->boma + 0x200 && b < c->boma + 0x200 * (1 + LUA_NBOMA)) {
            u32 k = (u32)((b - c->boma) / 0x200) - 1;
            if (k < (u32)c->w->nentities && c->w->entities[k].kind == SM_KIND_ARTICLE) {
                vm->x[0] = (u64)(s64)ult_pkobj_work_int(c->w, &c->w->entities[k], (u32)vm->x[1]);
                return 0;
            }
        }
    }
    // FIGHTER_INSTANCE_WORK_ID_INT_ATTACKER_COLOR (0x10000060): the player colour of whoever hit this fighter last, which the game's hit code writes and the
    // damage-fly status reads for its trail's colour (claim ult.vfx.effect-team-colour). Ours is the damage log's attacker's port (a weapon's: its owner's);
    // nothing writes the work, so it read 0 (the first player's red) for every launch. Teams and the CPU's grey are not modelled.
    if ((u32)vm->x[1] == 0x10000060u && E(vm)->kind == SM_KIND_FIGHTER) {
        const s32 a = ult_cext(E(vm))->dlog.attacker;
        const Entity *atk = a >= 0 && a < W(vm)->nentities ? &W(vm)->entities[a] : NULL;
        if (atk && atk->kind == SM_KIND_ARTICLE) atk = world_entity(W(vm), atk->link.owner);
        vm->x[0] = atk && atk->kind == SM_KIND_FIGHTER && atk->fighter.port >= 0 ? (u64)(s64)(atk->fighter.port % 8) : 0;
        return 0;
    }
    if (!ult_wk_get_int(ult_ext(E(vm)), (u32)vm->x[1], &v)) return a64_fault(vm, "WorkModule::get_int id 0x%x", (u32)vm->x[1]);
    vm->x[0] = (u64)(s64)v;
    return 0;
}
static int n_w_set_int(UltVm *vm)   // set_int(boma, value, id)
{
    NEED_ENT(vm);
    if (!ult_wk_set_int(ult_ext(E(vm)), (u32)vm->x[2], (s32)vm->x[1])) return a64_fault(vm, "WorkModule::set_int id 0x%x", (u32)vm->x[2]);
    // ULT-SAMUS2 (claim ult.vfx.instance-work-handle): the handle of the request just made, kept in an instance work int (0x100000xx), which no status change
    // clears: the effect is the fighter's until the code removes it by that handle. Samus's stored full charge, lua2cpp_samus fn_3cb0: SAMUS_CSHOT_MAX on armr,
    // its handle into INSTANCE_WORK_ID_INT_EFH_CHARGE_MAX, removed at the shot (the game's log of pt_samus_cshot_full: asked 464, removed 613 through four status
    // changes). A cosmetic event only (ult_fxreq.h)
    LuaCtx *c = CX(vm);
    if (c->last_fxh && ((u32)vm->x[2] >> 24) == 0x10u && (u32)vm->x[1] == c->last_fxh)
        ult_fxreq_emit(W(vm), E(vm), UFX_KEEP_HANDLE, 0, c->last_fxh, 0, NULL, NULL, 0.0F);
    c->last_fxh = 0;
    return 0;
}
static int add_int(UltVm *vm, s32 d)
{
    NEED_ENT(vm);
    s32 v = 0;
    u32 id = (u32)vm->x[1];
    if (!ult_wk_get_int(ult_ext(E(vm)), id, &v) || !ult_wk_set_int(ult_ext(E(vm)), id, v + d)) return a64_fault(vm, "WorkModule::inc/dec_int id 0x%x", id);
    vm->x[0] = (u64)(s64)(v + d);
    return 0;
}
static int n_w_inc_int(UltVm *vm) { return add_int(vm, 1); }
static int n_w_dec_int(UltVm *vm) { return add_int(vm, -1); }
static int n_w_get_float(UltVm *vm)
{
    NEED_ENT(vm);
    f32 v = 0.0F;
    {   // an article's accessor (the Fishing Rod's line length, read by Isabelle's REEL / HIT: ult_ft_shizue_art_rod.inc)
        LuaCtx *c = CX(vm);
        u64 b = vm->x[0];
        if (c->boma && b >= c->boma + 0x200 && b < c->boma + 0x200 * (1 + LUA_NBOMA)) {
            u32 k = (u32)((b - c->boma) / 0x200) - 1;
            if (k < (u32)c->w->nentities && c->w->entities[k].kind == SM_KIND_ARTICLE && ult_article_work_float(c->w, &c->w->entities[k], (u32)vm->x[1], &v)) {
                a64_retf(vm, v);
                return 0;
            }
        }
    }
    if ((u32)vm->x[1] == 0x6) v = E(vm)->hit.shield.health;   // FIGHTER_INSTANCE_WORK_ID_FLOAT_GUARD_SHIELD: the shield's health is the hit system's
    else if (!ult_wk_get_float(ult_ext(E(vm)), (u32)vm->x[1], &v)) return a64_fault(vm, "WorkModule::get_float id 0x%x", (u32)vm->x[1]);
    // Sephiroth's Wing (SPECIAL_HI): the direction the game's C++ decides at rot_decide_frame is up when the stick is neutral (sp_edge_ground; a held stick is not recorded:
    // claim ult.edge.wing-dir). FIGHTER_EDGE_STATUS_SPECIAL_HI_FLOAT_DECIDE_DIR_X / _Y are the status floats 7 / 8.
    if (((u32)vm->x[1] == 0x1000007u || (u32)vm->x[1] == 0x1000008u) && (ult_cext(E(vm))->status == 0x1DE || ult_cext(E(vm))->status == 0x1EA) && ult_ext(E(vm))->sf[7] == 0.0F && ult_ext(E(vm))->sf[8] == 0.0F &&
        !strcmp(ult_char(W(vm), E(vm))->base.name, "edge"))
        v = (u32)vm->x[1] == 0x1000008u ? 1.0F : 0.0F;
    // Olimar's Hocotate Rocket (FIGHTER_PIKMIN_STATUS_SPECIAL_HI_COMMON_FLOAT_PIKMIN_WEIGHT, the status float 8): the flight's gravity accel is the lua's -0.04 less 0.008 x it, and the recording's is
    // -0.064 a tick: the weight of the Pikmin that cling to him is 3.0 (the C++ sets it from his party at the launch; claim ult.pikmin.rocket-weight, fitted: one trace)
    if ((u32)vm->x[1] == 0x1000008u && ult_cext(E(vm))->status >= 0x1DE && ult_ext(E(vm))->sf[8] == 0.0F && !strcmp(ult_char(W(vm), E(vm))->base.name, "pikmin")) v = 3.0F;
    // FIGHTER_INSTANCE_WORK_ID_FLOAT_WALK_SPEED_MUL (0x20): 1, but Greninja's side special waits param_special_s hold_start_frame (5) ticks after its button went down (the C++ sets
    // IW_FLAG_SPECIAL_S_START_HOLD) and he walks at hold_x_speed (0.75) meanwhile: the first Walk's rate 0.75, its speed steps and its rate 0.75 times the plain ones (sp_gekkouga_ground
    // 481 .. 485; claim ult.gekkouga.hold-walk). The hold is held by the age of the special button's press (UltPad.trig_age[1])
    if ((u32)vm->x[1] == 0x20) v = ult_walk_speed_mul(W(vm), E(vm));
    a64_retf(vm, v);
    return 0;
}
void ult_luigi_rise(World *w, Entity *e);
static int n_w_set_float(UltVm *vm)   // set_float(boma, float, id)
{
    NEED_ENT(vm);
    if ((u32)vm->x[1] == 0x6) { E(vm)->hit.shield.health = vm->v[0].f[0]; return 0; }
    // Piranha Plant's stalk: the four neck joints each at JOINT_NECK_TRANS (FIGHTER_PACKUN_STATUS_SPECIAL_LW_WORK_FLOAT_JOINT_NECK_TRANS = 0x1000011) along x (claim ult.packun.stalk-neck)
    if ((u32)vm->x[1] == 0x1000011 && ult_char(W(vm), E(vm))->own_agent == ult_hash40("packun")) {
        static const char *const neck[4] = { "neck3", "neck5", "neck7", "neck9" };
        for (int i = 0; i < 4; i++) ult_joint_translate_set(W(vm), E(vm), ult_hash40(neck[i]), vm->v[0].f[0], 0.0F, 0.0F);
    }
    if (!ult_wk_set_float(ult_ext(E(vm)), (u32)vm->x[1], vm->v[0].f[0])) return a64_fault(vm, "WorkModule::set_float id 0x%x", (u32)vm->x[1]);
    if ((u32)vm->x[1] == 0x1000008u) ult_luigi_rise(W(vm), E(vm));   // (Luigi's Cyclone: the B that lifts it, ult_kinetic.c)
    return 0;
}

// transition terms (ult_work.c): the real bitset, the groups and the forbid set
static int n_w_enable_term(UltVm *vm)
{
    NEED_ENT(vm);
    if (!ult_term_enable(ult_ext(E(vm)), (u32)vm->x[1])) return a64_fault(vm, "enable_transition_term id 0x%x", (u32)vm->x[1]);
    return 0;
}
static bool lua_cancel_enabled(World *w, Entity *e);
static int n_w_is_enable_term(UltVm *vm)
{
    NEED_ENT(vm);
    // (a cancel frame (CancelModule::is_enable_cancel) opens the groups' terms: the engine's cancel checks never looked at a term; claim ult.work.cancel-terms)
    u32 id = (u32)vm->x[1];
    u32 tid = id & 0xFFFFFFu;
    // (the run brake's special and dash-attack terms: the lifted sub_run_brake_uniq_check shuts them from its second tick and opens the groups at its fourth; ult_lua.c uniq_counters)
    // the run brake's turn dash term (CONT_TURN_DASH 0x31) is open for the whole brake (CONT_DASH 0x2d is not: a dash command at brake frame 2 stays in the brake, sp_demon_shit 339): the stick flicked against the run turns it into a turn dash on the command's first tick,
    // at motion frame 14 .. 15 of 20 (ult_stick_sweep_fox / _mario 1141, 1173, 1205: the brake's lua never enables them; the hand port took the command at once); claim ult.status.run-brake-dash-terms
    if (ult_cext(E(vm))->status == UST_RUN_BRAKE && tid == 0x31u && !ult_term_is_forbidden(ult_cext(E(vm)), id) && !ult_term_turned_off(ult_cext(E(vm)), id)) {
        vm->x[0] = 1;
        return 0;
    }
    if (tid == 0x31u) {   // Kazuya's back dash: the term is shut in Wait facing the opponent and for WALK_BACK's first three frames (ult_ft_demon.c, claim ult.demon.walk-back-dash)
        int r = ult_demon_turn_dash_term(W(vm), E(vm));
        if (r >= 0) {
            vm->x[0] = (u64)r;
            return 0;
        }
    }
    // Steve's redstone walk and swings are the movement statuses plus an overlay here: the game's own statuses have no squat (CONT_SQUAT 0x34; ult_pickel_restrict, claim ult.pickel.lw-no-squat)
    if (tid == 0x34u && ult_pickel_restrict(E(vm))) {
        vm->x[0] = 0;
        return 0;
    }
    // a whiffed jab keeps the ground actions' terms shut until its cancel frame (the jab enables them at its start; the game takes the jump at the cancel, input buffer batch 2: jab>jump; claim ult.input.dodge-cancel)
    // (not CONT_ATTACK_100 (0x53), the jab's own way on to the rapid jab: status_Attack_Main_button asks it with ENABLE_100 and the press count, and Pit's, Captain Falcon's and Robin's
    // jabs into the air go 11, 12, ATTACK_100 on presses every 6 ticks, jab_whiff_pit / _captain / _reflet 314; claim ult.attack.jab-100-no-contact)
    if (ult_cext(E(vm))->status == UST_ATTACK && !ult_cext(E(vm))->inflicted && E(vm)->situation == SM_GROUND && !ult_cancel_enabled(W(vm), E(vm)) && tid != 0x53u && ult_term_in_cancel_groups(id, false)) {
        vm->x[0] = 0;
        return 0;
    }
    // Min Min's ATTACK_WALK entered from WALK keeps the walk's terms (its pre hands the walk's keep sets on, fn_70c20 of lua2cpp_tantan; the lifted loop asks CONT_SQUAT at once and the game squats into
    // ATTACK_SQUAT in the same tick, sp_tantan_w50a_swapwalk 361, sp_tantan_w52e_walk65; claim ult.w52e.attack-walk-terms): the squat term stays on as the walk had it
    if (tid == 0x34u && ult_cext(E(vm))->status == 482 && ult_cext(E(vm))->prev_status == UST_WALK && ult_cext(E(vm))->status_frame == 0 && !ult_term_is_forbidden(ult_cext(E(vm)), id) && !ult_term_turned_off(ult_cext(E(vm)), id) &&
        !strcmp(ult_char(W(vm), E(vm))->base.name, "tantan")) {
        vm->x[0] = 1;
        return 0;
    }
    vm->x[0] = ult_term_is(ult_cext(E(vm)), id) || (!ult_term_is_forbidden(ult_cext(E(vm)), id) && !ult_term_turned_off(ult_cext(E(vm)), id) && lua_cancel_enabled(W(vm), E(vm)) && ult_term_in_cancel_groups(id, E(vm)->situation != SM_GROUND));
    return 0;
}
static int n_w_unable_term(UltVm *vm)
{
    NEED_ENT(vm);
    if (!ult_term_unable(ult_ext(E(vm)), (u32)vm->x[1])) return a64_fault(vm, "unable_transition_term id 0x%x", (u32)vm->x[1]);
    return 0;
}
static int n_w_enable_term_forbid(UltVm *vm) { NEED_ENT(vm); ult_term_forbid(ult_ext(E(vm)), (u32)vm->x[1], true); return 0; }
static int n_w_unable_term_forbid(UltVm *vm) { NEED_ENT(vm); ult_term_forbid(ult_ext(E(vm)), (u32)vm->x[1], false); return 0; }
static int n_w_is_term_forbid(UltVm *vm) { NEED_ENT(vm); vm->x[0] = ult_term_is_forbidden(ult_cext(E(vm)), (u32)vm->x[1]); return 0; }
static int group_op(UltVm *vm, int op, bool skip_forbidden)
{
    NEED_ENT(vm);
    if (!ult_term_group_op(ult_ext(E(vm)), (u32)vm->x[1], op, skip_forbidden)) return a64_fault(vm, "transition term group 0x%x", (u32)vm->x[1]);
    return 0;
}
static int n_w_enable_group(UltVm *vm) { return group_op(vm, ULT_TG_ENABLE, false); }
static int n_w_unable_group(UltVm *vm) { return group_op(vm, ULT_TG_UNABLE, false); }
static int n_w_clear_group(UltVm *vm) { return group_op(vm, ULT_TG_CLEAR, false); }
static int n_w_enable_group_ex(UltVm *vm) { return group_op(vm, ULT_TG_ENABLE, true); }
static int n_w_unable_group_ex(UltVm *vm) { return group_op(vm, ULT_TG_UNABLE, true); }
static int n_w_is_group(UltVm *vm)
{
    NEED_ENT(vm);
    vm->x[0] = ult_term_group_is(ult_cext(E(vm)), (u32)vm->x[1]);
    return 0;
}

// WorkModule::get_param_float(boma, group hash, name hash): vl.prc (group set), else the fighter's fighter_param
// (group 0 in the game means the fighter_param_table / common param by the second hash)
extern f32 ult_param_hash(const World *w, const Entity *e, u64 group, u64 name);
extern f32 ult_param_hash_def(const World *w, const Entity *e, u64 group, u64 name, f32 absent);
f32 ult_jump_speed_y(f32 h, f32 g);   // ult_kinetic.c
static int n_w_get_param_float(UltVm *vm)
{
    NEED_ENT(vm);
    // A plain fighter_param float (the group hash alone, the name 0) that no fighter_param.prc entry has reads 1: the hang time's and the ledge
    // intangibility's multipliers (cliff_hang_wait_frame, cliff_hang_invincible_frame) and the revival's (rebirth_invincible_frame) are multiplied
    // into the common values, which the Switch traces show applied once (claim ult.lua.param-default).
    f32 v = ult_param_hash_def(W(vm), E(vm), vm->x[1], vm->x[2], 1.0F);
    // jump_speed_y (the fighter's derived full-hop launch speed, KineticUtility::get_jump_speed_y(jump_y, air_accel_y): 4.1286 for Fox, whose BURY_JUMP launches at 1.2 x it, sp_donkey_side 484;
    // claim ult.dk.headbutt-bury)
    if ((vm->x[1] & 0xFFFFFFFFFFull) == 0xcbed5c24cull && vm->x[2] == 0) v = ult_jump_speed_y(ult_fp(W(vm), E(vm), "jump_y"), ult_fp(W(vm), E(vm), "air_accel_y"));
    // Greninja's hold walk (walk speed mul 0.75): the walk's last step shows the brake as ground_brake / mul (the game's rate 0.6 = 0.1298 - 0.0579 x 8.344, where the
    // accelerated fraction is 0.1731 x 0.75 and the rate carries no second mul; the same numbers read as a brake of 0.0772 on the fraction the lifted code keeps): a fit,
    // claim ult.gekkouga.walk-last-step
    if ((vm->x[1] & 0xFFFFFFFFFFull) == 0xc8cc9db76ull && ult_cext(E(vm))->status == UST_WALK) {
        f32 m = ult_walk_speed_mul(W(vm), E(vm));
        if (m != 1.0F && m > 0.0F) v /= m;
    }
    if (g_trace) fprintf(g_trace, "  param_float(0x%llx, 0x%llx) = %g\n", (unsigned long long)vm->x[1], (unsigned long long)vm->x[2], (double)v);
    a64_retf(vm, v);
    return 0;
}
static int n_w_get_param_int(UltVm *vm)
{
    NEED_ENT(vm);
    vm->x[0] = (u64)(s64)(s32)ult_param_hash(W(vm), E(vm), vm->x[1], vm->x[2]);
    return 0;
}

// StatusModule
static s32 sit_to_lua(Situation s) { return s == SM_GROUND ? 0 : s == SM_LEDGE ? 1 : 2; }
static int n_s_situation_kind(UltVm *vm)
{
    NEED_ENT(vm);
    vm->x[0] = (u64)(s64)sit_to_lua(E(vm)->situation);
    return 0;
}
// ref: StatusModule::init_settings(situation, kinetic, ground_correct, cliff_check, jostle, keep_flag, keep_int, keep_float, arg10)
static int n_s_init_settings(UltVm *vm)
{
    NEED_ENT(vm);
    LuaCtx *c = CX(vm);
    s32 kinetic = (s32)vm->x[2];
    // the 7th..10th integer arguments come from the stack: the keep masks (flag, int in w6/w7 per the call; the rest on the stack)
    c->pod->keep_flags = (u32)vm->x[6];
    c->pod->keep_ints = (u32)vm->x[7];
    c->pod->keep_floats = a64_rd32(vm, vm->sp);   // (the ninth argument, on the stack)
    c->pod->cliff_kind = (u8)(((u32)vm->x[4] & 7u) + 1u);   // (the fourth: GROUND_CLIFF_CHECK_KIND_*, applied once the status work is reset: ult_game.c)
    u32 fs = a64_rd32(vm, vm->sp + 8);
    ult_ext(c->e)->keep_atk = (u8)(((fs & 2u) != 0) | (((fs & 0x20u) != 0) << 1) | (((fs & 0x8000u) != 0) << 3) | (((fs & 0x40u) != 0) << 6));   // (bit 6: FS_SUCCEEDS_KEEP_VISIBILITY 0x40, the visibility sets' picks carried over: ult_game.c ult_vis_keep)   // (bit 3: FS_SUCCEEDS_KEEP_TRANSITION 0x8000, the transition terms carried over: ult_game.c; claim ult.status.keep-transition)   // (the tenth: FS_KEEP_ATTACK is bit 1; Koopa's dive pre passes 2, Bayonetta's Witch Twist 0xE2; bit 0x20 FS_KEEP_HIT keeps the whole-body hit status: keep_atk bit 1, ult.shield.break-hit-keep)
    if (g_trace) {
        f32 s[2];
        ult_sum_speed(c->e, s);
        fprintf(g_trace, "  [tick %u] init_settings(keep %x %x %x arg10 %x; situation %d, kinetic %d, correct %d, cliff %d): sum speed before %g, y %g [", W(vm)->tick, c->pod->keep_flags, c->pod->keep_ints, c->pod->keep_floats, (unsigned)a64_rd32(vm, vm->sp + 8), (s32)vm->x[1], kinetic, (s32)vm->x[3], (s32)vm->x[4], (double)s[0], (double)s[1]);
        for (int i = 0; i < ULT_KE_COUNT; i++)
            if ((ult_cext(c->e)->en_on >> i) & 1) fprintf(g_trace, " %d:%g", i, (double)ult_cext(c->e)->en[i].speed[0]);
        fprintf(g_trace, " ]\n");
    }
    const bool prev_air_start = ult_cext(c->e)->air_start;   // (the status before started in the air)
    ult_ext(c->e)->air_start = c->e->situation != SM_GROUND;
    // the situation the status starts in (SITUATION_KIND_CLIFF for the ledge statuses: the catch's move put the fighter in the air)
    if ((s32)vm->x[3] != 8) ult_ext(c->e)->correct_air = (u8)((s32)vm->x[3] + 1);   // the kind asked for (GROUND_CORRECT_KIND_KEEP 8 keeps the status before's)
    ult_ext(c->e)->sit_none = (s32)vm->x[1] == 5;   // SITUATION_KIND_OUTFIELD: the dead and standby statuses (the trace's situation 5)
    if ((s32)vm->x[1] == 5) ult_ext(c->e)->jump_count = 0;   // (out of the field the jumps are not counted: claim ult.lua.init-situation)
    if ((s32)vm->x[1] == 1 && c->e->situation != SM_LEDGE) {
        ult_set_situation(c->w, c->e, SM_LEDGE);
        ult_ext(c->e)->jump_count = 0;   // (a ledge gives the jumps back)
    }
    if ((s32)vm->x[1] == 0 && c->e->situation != SM_GROUND) ult_set_situation(c->w, c->e, SM_GROUND);   // (a status that starts on the ground: Entry, after the demo)
    if ((s32)vm->x[1] == 2 && c->e->situation == SM_GROUND && kinetic == 88) ult_set_situation(c->w, c->e, SM_AIR);   // (the tumble's floor bounce, DamageFlyReflectD: it leaves the floor as it is made; claim ult.hit.meteor-reflect)
    else if ((s32)vm->x[1] == 2 && c->e->situation == SM_GROUND) {   // (a status that starts in the air from the ground: Steve's up special's jump; claim ult.lua.init-air). Not a landing's own bounce: a fighter pressing into the floor
        // (DamageFly's REFLECT_D asks for the air as it lands, sp_pacman_art 552: the game lands in DOWN; claim ult.lua.init-air-falling)
        f32 sp[2];
        ult_sum_speed(c->e, sp);
        // (a special status with no ground correction (GC_NONE) leaves the floor whatever its speed: Fox's Fire Fox driven into the floor bounces off it, SPECIAL_HI_BOUND
        // (SIT_AIR, GC_NONE); its loop then asks GC_AIR and the landing. Kept on the floor it slid there with its motion over and never ended: fuzzer stuck_status 483, PB-FZ-C;
        // claim ult.fox.firefox-bound, no trace)
        bool none_air = (s32)vm->x[3] == 0 && ult_cext(c->e)->status >= UST_SPECIAL_N;
        // (a special's next status that starts in the air while its first one, started in the air, came down onto the floor: Meta Knight's air Shuttle Loop landing in SPECIAL_HI goes on
        // to SPECIAL_HI_LOOP, whose super_jump_punch picks the air motion (MOTION_KIND_AIR) only in the air: kept on the floor it played no motion and never ended, the fuzzer's softlock 488,
        // PB-U-OBJECTS; claim ult.lua.init-air-special-chain, no trace)
        bool chain_air = ult_cext(c->e)->status >= UST_SPECIAL_N && ult_cext(c->e)->prev_status >= UST_SPECIAL_N && prev_air_start;
        if (sp[1] >= 0.0F || none_air || chain_air) { ult_set_situation(c->w, c->e, SM_AIR); if ((s32)vm->x[3] == 5) ult_ext(c->e)->init_air_tick = c->w->tick + 1u; }   // (the air correction only: Nana's Squall Hammer lands at once, sp_popo_art 481)
    }
    // Lucario's Extreme Speed rush starts in the air from the floor: the 478 loop's set_situation(AIR) calls of the ticks before it (motion frame 21 on) land again within their tick, so only the rush's
    // own init carries him up (sp_lucario_uphit 356: air with the speed, the place on the floor; claim ult.lucario.rush-air-tick)
    if (ult_cext(c->e)->status == 486 && ult_cext(c->e)->prev_status == 478 && c->e->situation == SM_GROUND && !strcmp(ult_char(c->w, c->e)->base.name, "lucario")) ult_set_situation(c->w, c->e, SM_AIR);
    // (Balloon Trip's 489 asks for the type 101 its 478 already has and keeps the control energy's speed: sp_murabito_art 781, 0.84 on; claim ult.kinetic.balloon-trip)
    bool keep_own = kinetic == 101 && ult_cext(c->e)->kinetic_type == 101 && (!strcmp(ult_char(c->w, c->e)->base.name, "murabito") || !strcmp(ult_char(c->w, c->e)->base.name, "shizue"));
    if (kinetic >= 0 && !keep_own) ult_change_kinetic(c->w, c->e, kinetic);
    if (kinetic >= 34 && kinetic <= 36) ult_damage_kinetic_init(c->w, c->e, kinetic);   // (the damage energy's start: C++ behind the kinetic type)
    if (!(vm->x[5] & 1)) ult_ext(c->e)->no_jostle = 1;   // the fifth argument: the status takes part in the jostle (the dodges don't; claim ult.escape.no-jostle)
    return 0;
}
// ref: StatusModule::set_keep_situation_air(boma, bool): asked in the tick a status put a fighter standing on the floor in the air, the records show the air for two ticks and the floor comes back at
// the ground update after unless the energies lift the fighter (Hero's Zoom start, sp_brave_m3 1651 .. 1653: claim ult.brave.zoom-start). Elsewhere it changes nothing here.
static int n_s_keep_situation_air(UltVm *vm)
{
    NEED_ENT(vm);
    UltExt *x = ult_ext(E(vm));
    if ((vm->x[1] & 1) && x->air_floor_tick == W(vm)->tick + 1u && E(vm)->situation == SM_AIR) x->flash_land = W(vm)->tick + 2u;
    return 0;
}
static int n_s_set_situation(UltVm *vm)
{
    NEED_ENT(vm);
    s32 s = (s32)vm->x[1];
    if (g_trace) fprintf(g_trace, "  set_situation_kind(%d) at tick %u (now %d)\n", s, W(vm)->tick, (s32)E(vm)->situation);
    // GROUND asked in the tick that init_settings put the fighter in the air from the floor (Mario's Super Jump Punch, sp_mario_up 383): the record shows the air, the floor
    // comes back at the next tick's ground update (UltExt.flash_land)
    if (s == 0 && ult_ext(E(vm))->init_air_tick == W(vm)->tick + 1u && E(vm)->situation == SM_AIR && ult_cext(E(vm))->status >= 0x1DC) {   // (a fighter's own special status; the damage statuses land at once)
        ult_ext(E(vm))->flash_land = W(vm)->tick + 1u;
        return 0;
    }
    // Greninja's Shadow Sneak asks for the ground as its hide ends (SPECIAL_S exec, the air flag 0x200000e9 off): in the air the game's fighter stays there and falls through the strike (SPECIAL_S 485), the
    // ground flag false and the gravity on until the floor (sp_gekkouga_air 569 .. 596); kept as asked it was put on the floor line below, even 48 units down (fuzzer: a Dedede inhale below caught a
    // Greninja that had been that far above it). Claim ult.gekkouga.sneak-air-end
    if (s == 0 && E(vm)->situation == SM_AIR && ult_cext(E(vm))->status == 477 && !strcmp(ult_char(W(vm), E(vm))->base.name, "gekkouga")) {
        f32 d;
        if (env_floor_below(W(vm), (Vec2){ E(vm)->posture.pos.x, E(vm)->posture.pos.y + 1.0F }, &d) < 0 || -d - 1.0F > 0.5F) return 0;
    }
    bool from_floor = s == 2 && E(vm)->situation == SM_GROUND;
    s32 jc_keep = (s32)ult_cext(E(vm))->jump_count;
    ult_set_situation(W(vm), E(vm), s == 0 ? SM_GROUND : s == 1 ? SM_LEDGE : SM_AIR);
    if (from_floor && ult_cext(E(vm))->status == 0x1EA && !strcmp(ult_char(W(vm), E(vm))->base.name, "sonic")) ult_ext(E(vm))->jump_count = (u8)jc_keep;   // (the Spin Dash's hop out of the floor uses no jump: jumps_used stays what it was, 0 in sp_sonic_spindash_tap 337, 1 after a jump in sp_sonic_spindash_air 342; claim ult.sonic.spindash-speed)
    if (s != 0 && s != 1) { ult_ext(E(vm))->air_set_tick = W(vm)->tick + 1u; ult_ext(E(vm))->flash_land = 0; }
    // ref: lua2cpp_lucario fn_1e710 (SPECIAL_HI: set_situation(AIR) and set_correct(AIR) every tick the rush direction flag is on and the stick points off the floor): the code after the call reads the
    // air (the rush vector), but only the first call (motion frame 20 -> 21) shows it in the record; the later ones land again within their tick, no speed having lifted the fighter (sp_lucario_uphit
    // 347 air, 348 .. 355 ground; claim ult.lucario.rush-air-tick)
    if (from_floor && ult_cext(E(vm))->status == 478 && !strcmp(ult_char(W(vm), E(vm))->base.name, "lucario"))
        ult_ext(E(vm))->flash_land = ult_cext(E(vm))->status_frame >= 21 ? W(vm)->tick : W(vm)->tick + 1u;
    if (from_floor) ult_kinetic_left_floor(W(vm), E(vm));
    if (from_floor) ult_ext(E(vm))->air_floor_tick = W(vm)->tick + 1u;   // (the status code's own air entry after a script's SA_SET(AIR) is no 'flash': Zero Suit Samus's Boost Kick, sp_szerosuit_ground 767, stays in the air)
    return 0;
}

// KineticModule
static int n_k_change_kinetic(UltVm *vm)
{
    NEED_ENT(vm);
    // a fighter-own type asked for again while it is the current one changes nothing (the game's transactor; Peach's parasol start asks every tick, Meta Knight's
    // first status asks in its main for the type its pre set: claim ult.kinetic.own-repeat). The status pre's init_settings does apply it again.
    if (vm->x[1] >= 100 && ult_cext(E(vm))->kinetic_type == (u8)vm->x[1]) return 0;
    ult_kin_explicit = true;
    ult_change_kinetic(W(vm), E(vm), (s32)vm->x[1]);
    ult_kin_explicit = false;
    // The Spin Dash's landing from the hop (KT_SONIC_SPECIAL_S_DASH 0x6C): the main executable's code plays the dash's own motion special_s_dash_hi from its first frame (claim ult.sonic.spindash-speed)
    if (vm->x[1] == 0x6C && ult_cext(E(vm))->status == 0x1EA && ult_cext(E(vm))->prev_kinetic == 0x6D && !strcmp(ult_char(W(vm), E(vm))->base.name, "sonic"))
        ult_change_motion(W(vm), E(vm), ult_h40("special_s_dash_hi"), 0.0F, 1.0F);
    // the Spin Charge's release (a floor dash with no hop): the motion 0x1cb5359b43 (the name is not in the hash list; sp_sonic_charge_short 313)
    if (vm->x[1] == 0x6C && ult_cext(E(vm))->status == 0x1EA && ult_cext(E(vm))->prev_status == 496 && !strcmp(ult_char(W(vm), E(vm))->base.name, "sonic"))
        ult_change_motion(W(vm), E(vm), 0x1cb5359b43ull, 0.0F, 1.0F);
    if (vm->x[1] >= 34 && vm->x[1] <= 36) ult_damage_kinetic_init(W(vm), E(vm), (s32)vm->x[1]);   // (DownDamage's init changes to DAMAGE_GROUND itself; claim ult.down.damage-hit)
    return 0;
}
// Sora's first cast of Fire in the air hops (claim ult.trail.air-hop): param_special_n hop_add_speed_x (-0.3, away from where he faces: the stop energy) and hop_add_speed_y (1.0 on the gravity
// energy), once per airtime. SPECIAL_N1_SHOOT's main enables the control energy last (id 2) (sp_trail_air 342: gravity -0.112 -> 0.888, stop 0.3)
static void trail_air_hop(World *w, Entity *e)
{
    if (e->situation == SM_GROUND || ult_cext(e)->status != 484 || strcmp(ult_char(w, e)->base.name, "trail")) return;
    UltExt *x = ult_ext(e);
    s32 v = 0;
    (void)ult_wk_get_int(x, 0x100000FEu, &v);
    if (v & 1) return;
    (void)ult_wk_set_int(x, 0x100000FEu, v | 1);
    x->en[ULT_KE_GRAVITY].speed[1] += ult_vl(w, e, "param_special_n", "hop_add_speed_y");
    x->en[ULT_KE_STOP].speed[0] += (f32)e->posture.facing * ult_vl(w, e, "param_special_n", "hop_add_speed_x");
}
static int n_k_enable_energy(UltVm *vm)
{
    NEED_ENT(vm);
    s32 id = (s32)vm->x[1];
    if (id >= 0 && id < ULT_KE_COUNT) ult_energy_enable(E(vm), id, true);
    if (id == ULT_KE_CONTROL) trail_air_hop(W(vm), E(vm));
    return 0;
}
static int n_k_unable_energy(UltVm *vm)
{
    NEED_ENT(vm);
    s32 id = (s32)vm->x[1];
    if (id >= 0 && id < ULT_KE_COUNT) ult_energy_enable(E(vm), id, false);
    return 0;
}
// ref: KineticUtility::clear_unable_energy(id, boma): off, its speed cleared
static int n_ku_clear_unable(UltVm *vm)
{
    NEED_ENT(vm);
    s32 id = (s32)vm->x[0];
    if (id >= 0 && id < ULT_KE_COUNT) {
        ult_energy_enable(E(vm), id, false);
        UltEnergy *g = &ult_ext(E(vm))->en[id];
        g->speed[0] = g->speed[1] = 0.0F;
    }
    return 0;
}
// (the argument is a KINETIC_ENERGY_RESERVE_ATTRIBUTE: DAMAGE 2 is the damage energies' sum alone, the floor bounce's test asks it of the landed tumble whose whole sum is zero; claim ult.hit.meteor-reflect)
static void sum_by_attribute(UltVm *vm, f32 s[2])
{
    // (KINETIC_ENERGY_RESERVE_ATTRIBUTE_GROUND is the moving ground's speed alone: none here, so Pac-Man's dots (SPECIAL_S_MOVE exec adds it to ESA_POS_X/Y_i every record) stand still; claim ult.pacman.pellet-dots)
    static s32 ground_attr = -2;
    if (ground_attr == -2) { bool ok = false; u32 g = ult_lua_cval("KINETIC_ENERGY_RESERVE_ATTRIBUTE_GROUND", &ok); ground_attr = ok ? (s32)g : -3; }
    if ((s32)vm->x[1] == ground_attr) {
        s[0] = s[1] = 0.0F;
    } else if ((s32)vm->x[1] == 2) {
        const UltExt *x = ult_cext(E(vm));
        s[0] = x->en[ULT_KE_DAMAGE].speed[0] + x->en[ULT_KE_DAMAGE_NO_STOP].speed[0];
        s[1] = x->en[ULT_KE_DAMAGE].speed[1] + x->en[ULT_KE_DAMAGE_NO_STOP].speed[1];
    } else if ((s32)vm->x[1] == -1 && ULT_DFLY(ult_cext(E(vm))->status)) {   // (the tumbles read the whole sum, the damage energy too: the meteor's roll, and the launch aura's
        // turn, sub_update_damage_fly_effect's atan(sum y, sum x) -> SYS_FLYROLL_AURA's z (claim ult.vfx.flyroll-aura-turn; with the main attribute alone it read gravity:
        // -90 degrees on every launch, the aura stood upright); other statuses keep the main attribute's
        ult_sum_speed_all(E(vm), s);
    } else {
        ult_sum_speed(E(vm), s);
    }
}
static int n_k_sum_speed_x(UltVm *vm)
{
    NEED_ENT(vm);
    f32 s[2];
    sum_by_attribute(vm, s);
    a64_retf(vm, s[0]);
    return 0;
}
static int n_k_sum_speed_y(UltVm *vm)
{
    NEED_ENT(vm);
    f32 s[2];
    sum_by_attribute(vm, s);
    // FITTED (claim ult.duckhunt.air-lw-start): Duck Hunt's Wild Gunman in the air reads the sum speed y at its init as his fall speed (-1.65: the start gravity is then -1.65 x
    // start_speed_mul_y + air_start_add_speed_y = -0.39, sp_duckhunt_air 767), as the Hand Slap and Wolf's reflector fall at their fall speed from the first record (ult.dk.air-slap-fall);
    // the energy the game reads is not found
    if (ult_cext(E(vm))->status == UST_SPECIAL_LW && ult_cext(E(vm))->status_frame == 0 && E(vm)->situation != SM_GROUND &&
        (ult_char(W(vm), E(vm))->own_agent == ult_hash40("duckhunt") || ult_char(W(vm), E(vm))->own_agent == ult_hash40("mewtwo") ||
         (s[1] < 0.0F && !strcmp(ult_char(W(vm), E(vm))->base.name, "master"))))   // (Byleth's air Aymr after a fall: gravity -1.6 = air_speed_y_stable in the first record, sp_master_air 767; claim ult.master.axe-air-start)   // (Mewtwo's air Disable reads it too: gravity -0.775 = 0.5 x -1.55 at sp_mewtwo_air 767; claim ult.mewtwo.air-disable-start)
        s[1] = -ult_fp(W(vm), E(vm), "air_speed_y_stable");
    a64_retf(vm, s[1]);
    return 0;
}
static int n_k_clear_speed_all(UltVm *vm)
{
    NEED_ENT(vm);
    UltExt *x = ult_ext(E(vm));
    for (int i = 0; i < ULT_KE_COUNT; i++) x->en[i].speed[0] = x->en[i].speed[1] = 0.0F;
    return 0;
}

// MotionModule
static int n_m_change_motion(UltVm *vm)   // (boma, hash, start_frame, rate, ...)
{
    NEED_ENT(vm);
    vm->x[1] = ult_jack_arsene_motion(W(vm), E(vm), vm->x[1] & 0xFFFFFFFFFFull);   // (Joker with Arsene: claim ult.jack.doyle-motion)
    {   // (the damage statuses' motions show the old pose blended in over the stop: FighterMotionModuleImpl::start_damage_stop_interpolation)
        s32 st = ult_cext(E(vm))->status;
        if (st >= UST_DAMAGE && st <= UST_DAMAGE_FALL) {
            ult_pose_capture(W(vm), E(vm));
            // (a restart of the motion it is already in shows no interpolation, 47c claim ult.hit.damage-intp-same-motion: blend_ease 2 is read by start_damage_stop_interpolation)
            UltExt *dx = ult_ext(E(vm));
            const UltMotionDef *odm = ult_motion_def(W(vm), E(vm), dx->motion);
            dx->blend_ease = ult_motion_index(ult_char(W(vm), E(vm)), vm->x[1] & 0xFFFFFFFFFFull) == dx->motion || (odm && (odm->flags & ULT_MF_TURN)) ? 2 : 0;
        }
    }
    {   // Joker's Gun: each shot is another motion of one status and another use of the move for the staleness (claim ult.jack.gun-stale-kind)
        UltExt *ux = ult_ext(E(vm));
        if (!strcmp(ult_char(W(vm), E(vm))->base.name, "jack") && ult_motion_index(ult_char(W(vm), E(vm)), vm->x[1] & 0xFFFFFFFFFFull) != ux->motion) ux->attack_instance++;
    }
    // Olimar's smash status asks for a second motion his model has no clip of (sp_pikmin_smash 333: 0xc727095c8 after the smash's 0xb78983dd2): the game keeps the motion it has
    // (claim ult.pikmin.change-motion-missing); every fighter's: Mario's down smash chained into itself asks attack_lw42, which his model has no clip of, and plays on in attack_lw4 from the
    // frame the start reached (mv_crouch_mario 1313; claim ult.motion.change-missing)
    if (E(vm)->kind == SM_KIND_FIGHTER && ult_cext(E(vm))->status >= UST_ATTACK_S4_START && ult_cext(E(vm))->status <= 0x35 && ult_motion_index(ult_char(W(vm), E(vm)), vm->x[1] & 0xFFFFFFFFFFull) < 0) return 0;   // (the smashes' statuses, 0x2D .. 0x35; the entries and the capture's `invalid` motion are motions of the game's)
    if (g_trace) fprintf(g_trace, "  change_motion(0x%llx, %g, %g)\n", (unsigned long long)(vm->x[1] & 0xFFFFFFFFFFull), (double)vm->v[0].f[0], (double)vm->v[1].f[0]);
    ult_change_motion(W(vm), E(vm), vm->x[1] & 0xFFFFFFFFFFull, vm->v[0].f[0], vm->v[1].f[0]);
    ult_cliff_adjust_apply(W(vm), E(vm));   // (a pending adjust_joint_pos_change_motion)
    return 0;
}
static int change_motion_inherit(UltVm *vm, bool skip_past);
static int n_m_change_motion_inherit(UltVm *vm) { return change_motion_inherit(vm, true); }
static int change_motion_inherit(UltVm *vm, bool skip_past)   // (boma, hash, frame, rate, blend): inherit this frame, rate 1
{
    NEED_ENT(vm);
    vm->x[1] = ult_jack_arsene_motion(W(vm), E(vm), vm->x[1] & 0xFFFFFFFFFFull);
    UltExt *x = ult_ext(E(vm));
    // (Byleth's SPECIAL_HI_HIT leave_stop names frame 0 of the hit motion, not the pose's: sp_master_uhit 378; the other callers pass -1 or inherit)
    f32 from = x->frame;
    if (x->status == 490 && vm->v[0].f[0] == 0.0F && !strcmp(ult_char(W(vm), E(vm))->base.name, "master")) from = 0.0F;
    // (Mega Man's SHOOT_WAIT enters from SHOOT_WALK with the arm motion's frame as the call's frame (MotionModule::frame_partial, read after that record's step in the game: the sim's arm clip has made
    // 1.0 of its 2 by now), sp_rockman_nrm_ftilt 434: 2.0 where the main clip's own frame was 1.656; claim ult.rockman.inherit-arg)
    if (x->status == 483 && vm->v[0].f[0] >= 0.0F && !strcmp(ult_char(W(vm), E(vm))->base.name, "rockman")) from = vm->v[0].f[0] + x->part_rate;
    // (Kirby's copy keeps the replay: his copied air bow that lands, sp_kirby_copy_link 775, changes to its shot a record early without the past's commands; claim ult.acmd.inherit-skip-landing)
    if (skip_past) ult_change_motion_inherit(W(vm), E(vm), vm->x[1] & 0xFFFFFFFFFFull, from, vm->v[1].f[0]);
    else ult_change_motion(W(vm), E(vm), vm->x[1] & 0xFFFFFFFFFFull, from, vm->v[1].f[0]);
    // (the frame it inherits can be the new clip's end: is_end answers at once, Diddy's air Popgun start landing on its 13th frame goes on to the shot in the same tick, sp_diddy_air 380; claim ult.motion.inherit-is-end)
    const UltMotionDef *md = ult_motion_def(W(vm), E(vm), x->motion);
    if (md && !(md->flags & 0x2) && md->end > 0.0F && x->frame >= md->end) x->motion_ended = 1;
    // (and the new clip's script does not run the commands of the frames it skips: K. Rool's Blunderbuss landing at 11.25 of the air start keeps the call's rate 1.0, not the 1.25 the
    // ground script's frame 0 sets, sp_krool_air 376; claim ult.motion.inherit-skips-script)
    if (x->frame > 0.0F) x->rate = vm->v[1].f[0];
    // Kazuya's ATTACK_STEP_2L entered by the hold out of 2F / 2 inherits the clip's frame and measures its first step from the new clip's place at that frame (-0.40, not the whole Trans offset -8.6, sp_demon_cmdw_a_hold 393); claim ult.demon.step-2l-inherit
    if (x->status == 494 && x->frame > 0.0F && !strcmp(ult_char(W(vm), E(vm))->base.name, "demon")) x->en[ULT_KE_MOTION].abs_first = 0;
    return 0;
}
static int n_m_change_motion_inherit_keep_rate(UltVm *vm)
{
    NEED_ENT(vm);
    vm->x[1] = ult_jack_arsene_motion(W(vm), E(vm), vm->x[1] & 0xFFFFFFFFFFull);
    UltExt *x = ult_ext(E(vm));
    f32 f = x->frame, r = x->rate;
    ult_change_motion(W(vm), E(vm), vm->x[1] & 0xFFFFFFFFFFull, f, r);
    x->motion_changed = 0;
    return 0;
}
// ref: FighterMotionModuleImpl::change_motion_kirby_copy(boma, hash, start, rate, ...) / change_motion_inherit_frame_kirby_copy: the motion of Kirby's copy line, "<donor>_<motion>" (the donor of his
// IW_INT_COPY_CHARA; mario_special_n = 0xf6f9db0d6). Claim ult.kirby.copy-motion
u64 ult_hash40_cat(u64 head, u64 tail);
u32 ult_fighter_kind(World *w, Entity *e);
u64 ult_kirby_copy_motion(UltVm *vm, u64 h)
{
    const World *w = W(vm);
    s32 kind = -1;
    if (!ult_wk_get_int(ult_cext(E(vm)), 0x100000FCu, &kind) || kind < 0) return h;
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *o = &w->entities[i];
        if (o->kind != SM_KIND_FIGHTER || o->game != SM_GAME_ULTIMATE || (s32)ult_fighter_kind((World *)w, (Entity *)o) != kind) continue;
        char pfx[64];
        snprintf(pfx, sizeof pfx, "%s_", ult_char(w, o)->base.name);
        return ult_hash40_cat(ult_hash40(pfx), h);
    }
    return h;
}
// ref: FighterMotionModuleImpl::motion_kind_kirby_copy_original(boma, hash) -> the copy line's motion as the donor names it: "<donor>_special_n" -> "special_n" (the copy
// statuses compare MotionModule::motion_kind through it: Terry's, the Hero's, Sephiroth's, Joker's, Sora's, Sheik's neutral B; lua2cpp_kirby). Kirby with no ability:
// the hash as given. PB-U-KIRBY, claim ult.kirby.copy-motion-original
u64 ult_hash40_uncat(u64 full, u64 head);
static int n_m_motion_kind_kirby_copy_original(UltVm *vm)
{
    NEED_ENT(vm);
    const u64 h = vm->x[1] & 0xFFFFFFFFFFull, pre = ult_kirby_copy_motion(vm, 0);   // (the prefix "<donor>_" alone: the copy motion of the empty name)
    const u64 o = pre ? ult_hash40_uncat(h, pre) : 0;
    vm->x[0] = o ? o : h;
    return 0;
}
static int n_m_change_motion_kirby_copy(UltVm *vm)
{
    NEED_ENT(vm);
    vm->x[1] = ult_kirby_copy_motion(vm, vm->x[1] & 0xFFFFFFFFFFull);
    return n_m_change_motion(vm);
}
static int n_m_change_motion_inherit_kirby_copy(UltVm *vm)
{
    NEED_ENT(vm);
    vm->x[1] = ult_kirby_copy_motion(vm, vm->x[1] & 0xFFFFFFFFFFull);
    return change_motion_inherit(vm, false);
}
static int n_m_change_motion_inherit_keep_rate_kirby_copy(UltVm *vm)
{
    NEED_ENT(vm);
    vm->x[1] = ult_kirby_copy_motion(vm, vm->x[1] & 0xFFFFFFFFFFull);
    return n_m_change_motion_inherit_keep_rate(vm);
}
static int n_m_frame(UltVm *vm)
{
    NEED_ENT(vm);
    a64_retf(vm, ult_cext(E(vm))->frame);
    return 0;
}
static int n_m_set_whole_rate(UltVm *vm)
{
    NEED_ENT(vm);
    ult_ext(E(vm))->rate = vm->v[0].f[0];
    return 0;
}

// PostureModule
static int n_p_lr(UltVm *vm)
{
    NEED_ENT(vm);
    a64_retf(vm, (f32)E(vm)->posture.facing);
    return 0;
}
static int n_p_set_lr(UltVm *vm)
{
    NEED_ENT(vm);
    E(vm)->posture.facing = vm->v[0].f[0] < 0.0F ? -1 : 1;
    return 0;
}
static int n_p_reverse_lr(UltVm *vm)
{
    NEED_ENT(vm);
    E(vm)->posture.facing = -E(vm)->posture.facing;
    return 0;
}

// ControlModule
static int n_c_reset_flick_x(UltVm *vm)
{
    NEED_ENT(vm);
    ult_ext(E(vm))->pad.flick[0] = 254;
    return 0;
}
static int n_c_reset_flick_y(UltVm *vm)
{
    NEED_ENT(vm);
    ult_ext(E(vm))->pad.flick[1] = 254;
    return 0;
}
// ControlModule::get_pad_flag: FIGHTER_PAD_FLAG_*_TRIGGER / _RELEASE of the buttons the engine tracks (attack, special, jump)
u32 ult_lua_pad_flags(const Entity *e)
{
    const UltPad *p = &ult_cext(e)->pad;
    u32 f = 0;
    // ATTACK_TRIGGER lives a few frames (claim ult.input.attack-flag-window: the pummel pressed in a hit stop restarts at its cancel frame)
    // (the press that started the status is used up with it: Simon's down tilt reads this flag for its second hit and, one tick after a single tap began it, went on into ATTACK_LW32
    // where the game stays: the press must be newer than the status' first frame; sp_simon_m_tilt_ud 510, claim ult.input.attack-flag-consumed)
    if ((p->trig_seen & 1) && p->trig_age[0] <= 9 && (s32)p->trig_age[0] < ult_cext(e)->status_frame) f |= 0x1;      // ATTACK_TRIGGER
    if (p->release & 0x1) f |= 0x2;      // ATTACK_RELEASE
    if (p->trigger & 0x2) f |= 0x4;      // SPECIAL_TRIGGER
    if (p->release & 0x2) f |= 0x8;      // SPECIAL_RELEASE
    if (p->trigger & 0x4) f |= 0x10;     // JUMP_TRIGGER
    if (p->release & 0x4) f |= 0x20;     // JUMP_RELEASE
    if (p->trigger & 0x8) f |= 0x40;     // GUARD_TRIGGER (Giant Punch's charge is cancelled by the shield button, sp_donkey_punch_store 400; claim ult.dk.punch-cancel)
    if (p->release & 0x8) f |= 0x80;     // GUARD_RELEASE
    return f;
}
#define pad_flags ult_lua_pad_flags
// ControlModule::check_button_on / _off / _trigger / _release(CONTROL_PAD_BUTTON_*): the button word is indexed by the button's id
// (ATTACK 0, SPECIAL 1, JUMP 2, GUARD 3, SMASH 4, APPEAL_* 5..8, CATCH 9 ...; claim ult.input.buttons)
// (bit 15 of the traced word is set with no button held, so id 0xF, SPECIAL_RAW, reads the special button's bit: its raw state without the remapping)
static u32 button_bit(u32 id) { return id == 0xF ? 1u << 1 : id == 5 ? 0x400u : id == 6 ? 0x1000u : id == 7 ? 0x2000u : id == 8 ? 0x4000u : id < 32 ? 1u << id : 0; }   // (APPEAL_HI / _LW / _S_L / _S_R read the D-pad's bits 0x400 / 0x1000 / 0x2000 / 0x4000: sp_wario_appeal, appeal_s_mario; claims ult.input.appeal-hi-bit, ult.input.appeal-bits)
// (the C-stick holds the attack bits for as long as it is out, ult_game.c controller_update: a C-stick smash's start and hold read the button word as it is; claim ult.input.cstick-hold,
// which replaced ult.w51c.smash-start-hold's one-record release)
// CONTROL_PAD_BUTTON_CSTICK_ON (0xB): the C-stick out of its neutral zone. The pad word keeps no bit for it, so it is the C-stick's own state: Robin's aerials pick the
// tome over the Levin Sword for a C-stick aerial although its stick reads as a fresh flick (sp_reflet_nrm_dair 467: the tome's 7.2 box; claim ult.input.cstick-on)
static bool button_is_on(const UltExt *x, u32 id)
{
    if (id == 0xB) return x->pad.c_smash || (x->cstick_out & 1);
    return (x->pad.button & button_bit(id)) != 0;
}
static int n_c_button_on(UltVm *vm)
{
    NEED_ENT(vm);
    vm->x[0] = button_is_on(ult_cext(E(vm)), (u32)vm->x[1]);
    return 0;
}
static int n_c_button_off(UltVm *vm)
{
    NEED_ENT(vm);
    vm->x[0] = !button_is_on(ult_cext(E(vm)), (u32)vm->x[1]);
    return 0;
}
static int n_c_button_trigger(UltVm *vm)
{
    NEED_ENT(vm);
    vm->x[0] = (ult_cext(E(vm))->pad.trigger & button_bit((u32)vm->x[1])) != 0;
    return 0;
}
static int n_c_button_release(UltVm *vm)
{
    NEED_ENT(vm);
    vm->x[0] = (ult_cext(E(vm))->pad.release & button_bit((u32)vm->x[1])) != 0;
    return 0;
}
static int n_c_get_pad_flag(UltVm *vm)
{
    NEED_ENT(vm);
    vm->x[0] = pad_flags(E(vm));
    return 0;
}
static int n_c_get_command_flag_cat(UltVm *vm)
{
    NEED_ENT(vm);
    vm->x[0] = ult_cmd_cat(W(vm), E(vm), (s32)vm->x[1]);
    return 0;
}
static int n_c_get_stick_x(UltVm *vm) { NEED_ENT(vm); a64_retf(vm, ult_cext(E(vm))->pad.stick[0]); return 0; }
static int n_c_get_stick_y(UltVm *vm) { NEED_ENT(vm); a64_retf(vm, ult_cext(E(vm))->pad.stick[1]); return 0; }
static int n_c_get_flick_x(UltVm *vm) { NEED_ENT(vm); vm->x[0] = ult_cext(E(vm))->pad.flick[0]; return 0; }
static int n_c_get_flick_y(UltVm *vm) { NEED_ENT(vm); vm->x[0] = ult_cext(E(vm))->pad.flick[1]; return 0; }
static int n_c_get_flick_y_dir(UltVm *vm) { NEED_ENT(vm); vm->x[0] = (u64)(s64)ult_cext(E(vm))->pad.flick_dir[1]; return 0; }
static int n_c_is_clear_command(UltVm *vm)
{
    NEED_ENT(vm);
    vm->x[0] = 0;
    return 0;
}
static int n_c_exec_command(UltVm *vm) { (void)vm; return 0; }   // (the engine executes the commands itself)

static int n_stop_is_stop(UltVm *vm)
{
    NEED_ENT(vm);
    vm->x[0] = ult_cext(E(vm))->stopped != 0;
    return 0;
}
static int n_attack_clear_all(UltVm *vm)
{
    NEED_ENT(vm);
    ult_hit_clear_attacks(E(vm));
    return 0;
}
// ref: FighterStatusModuleImpl::set_fighter_status_data(boma, ..., log mask, status attr, power-up bits): the log / attribute record
static int n_fs_set_status_data(UltVm *vm)
{
    if (g_trace) fprintf(g_trace, "  set_fighter_status_data(b1 %d, i %d, b2 %d, b3 %d, b4 %d, mask %llx, %x %x %x)\n", (int)(vm->x[1] & 1), (int)vm->x[2], (int)(vm->x[3] & 1), (int)(vm->x[4] & 1), (int)(vm->x[5] & 1), (unsigned long long)vm->x[6], (unsigned)vm->x[7], (unsigned)a64_rd32(vm, vm->sp), (unsigned)a64_rd32(vm, vm->sp + 8));
    // FIGHTER_STATUS_ATTR_DISABLE_SHIELD_RECOVERY (0x2000): the shield stays as it is through the status (the shield-break statuses; keep_atk bit 2, cleared by the next status change; claim ult.shield.break-regen)
    if ((vm->x[7] & 0x2000u) && CX(vm)->e && CX(vm)->e->kind == SM_KIND_FIGHTER) ult_ext(CX(vm)->e)->keep_atk |= 4;
    // FIGHTER_STATUS_ATTR_START_TURN (0x1000): the status turns the fighter to the stick when it starts (Sora's side special with the stick away from Fox: facing flips on the first tick,
    // sp_trail_side_b 341); the stick must be out of its dead zone (0.3, as the template fighters' TM_FACE_STICK); claim ult.status.start-turn
    // Kirby's Hammer Flip (SPECIAL_S 477) sets no attribute but turns to the stick as well (sp_kirby_air 547: the air Hammer with the stick away from his facing; the code that does it is not found, fitted;
    // claim ult.kirby.hammer-start-turn)
    // The same holds for every fighter's side special (SPECIAL_S 477) whatever its attribute: the game's answer to the side special with the stick behind, on the ground and in the air, is the
    // fighter turned round on the status's first ticks for 76 of the 86 recorded (research/ultimate/side_specials.toml, tools/side_sweep.py; Palutena, Greninja, Pac-Man, Bayonetta, Inkling,
    // Isabelle and Byleth have no attribute and no turn in their status code). Not Terry (his back side special is Crack Shoot, facing kept) nor Min Min (her arm is aimed, she keeps her
    // facing); the code that turns them is not found (claim ult.status.side-special-turn)
    bool kturn = false;
    if (CX(vm)->e && CX(vm)->e->kind == SM_KIND_FIGHTER && ult_cext(CX(vm)->e)->status == 477) {
        const char *fn = ult_char(W(vm), CX(vm)->e)->base.name;
        kturn = strcmp(fn, "dolly") && strcmp(fn, "tantan");
    }
    // Bayonetta's air side special: SPECIAL_S's pre hands the air over to After Burner Kick (SPECIAL_AIR_S_U 488, or _D 489) before it records anything, and the game turns her to
    // the stick there as on the ground (side_specials.toml air_b_r / air_b_l: 488 entered, facing flipped at 5 and 30 ticks, travelling back; the player's bayonetta-fox note of
    // 2026-12-31, tick 6543: "we can't do it backwards"). The kick's own change from up to down (489 out of 488) keeps her facing. Claim ult.status.side-special-turn
    if (CX(vm)->e && CX(vm)->e->kind == SM_KIND_FIGHTER && ult_char(W(vm), CX(vm)->e)->own_agent == ult_hash40("bayonetta")) {
        const UltExt *bx = ult_cext(CX(vm)->e);
        if (bx->status == 488 || (bx->status == 489 && bx->prev_status != 488)) kturn = true;
    }
    if ((vm->x[7] & 0x1000u) && CX(vm)->e && CX(vm)->e->kind == SM_KIND_FIGHTER) ult_ext(CX(vm)->e)->keep_atk |= 0x10;   // (and its window for the B-reversal: ult_start_turn_tick)
    if (((vm->x[7] & 0x1000u) || kturn) && CX(vm)->e && CX(vm)->e->kind == SM_KIND_FIGHTER) {
        Entity *fe = CX(vm)->e;
        f32 sx = ult_cext(fe)->pad.stick[0];
        if (sm_absf(sx) > 0.3F) fe->posture.facing = sx > 0.0F ? 1 : -1;
    }
    return 0;
}
// ref: LuaModule::get_execute_line(boma): the line (LUA_SCRIPT_LINE_*) being executed
static int n_lua_get_execute_line(UltVm *vm)
{
    vm->x[0] = (u64)(s64)CX(vm)->line;
    return 0;
}
static int n_art_is_exist(UltVm *vm)
{
    NEED_ENT(vm);
    vm->x[0] = ult_article_exists(W(vm), E(vm), (s32)vm->x[1]);   // (an article the engine models: Fox's / Wolf's bullet, the fireball, the capsule; the blaster gun is not)
    return 0;
}
// The lua side's CancelModule::is_enable_cancel (and the cancel groups' terms): CatchAttack's, CatchCut's (0x3E, sp_tantan_grab 476) and the specials' cancel comes a frame early in the game, cancel_frame - 1 as the main
// sees the frame (claims ult.attack.cancel-frame, ult.special.cancel-frame)
static bool lua_cancel_enabled(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    const UltMotionDef *m = ult_motion_def(w, e, x->motion);
    // (the first main of a status sees the cancel closed: the motion still in place is the old status's, claim ult.special.cancel-reset; sp_link_boomerang's B at the end of the catch)
    if (x->status_frame == 0 && !x->cancel_forced && x->status != UST_TURN_RUN_BRAKE) return false;   // (the turn-run brake's one-frame motion has its cancel frame 1: its first main already sees the cancel open and walks on, mv_pivot_mario 622; claim ult.turn-run-brake.cancel)
    // (the frame the motion reaches in this tick: a motion running faster than 1 reaches the cancel frame that much earlier, Dark Samus's bomb ball at rate 1.6667, sp_samusd_bomb 388; claim ult.special.cancel-frame-rate)
    f32 adv = x->rate > 1.0F ? x->rate : 1.0F;
    // (AIR_LASSO 0xF8 too: Luigi's air grab takes an A pressed on frame 51 of air_catch_l, cancel frame 53, into ATTACK_AIR in the next record, sp_luigi_tether_atk 501; PB-T-TETHER, claim ult.luigi.air-catch-motion)
    // (ATTACK_AIR too: the back air's cancel frame 48 takes a jump at its frame 47, sp_edge_owa_move 663; PB-U-AIRCANCEL, claim ult.attack-air.cancel-frame)
    // (LANDING_ATTACK_AIR too: its rate brings the landing motion to cancel_frame - 1 as the lag ends, and the ground actions open in that tick, Mario's neutral air landing's jab at 666,
    //  aircancel_mario_luigi; PB-U-INBUF, claim ult.landing.attack-air-cancel)
    // (GUARD_DAMAGE too: a parry's just_shield_off runs at cancel_frame / stiff frames, so its cancel opens as the stiffness ends: Fox's jab out of a parried jab at 408, shield_parry_act; claim ult.guard.parry)
    bool early = (x->status == 0x3D || x->status == 0x3E || x->status == UST_TURN_DASH || x->status == UST_TURN_RUN_BRAKE || x->status == UST_RUN_BRAKE || x->status >= UST_SPECIAL_N || x->status == 0x67 || x->status == 0x68 || (x->status >= 0x57 && x->status <= 0x59) || x->status == 0xF8 || x->status == UST_ATTACK_AIR || x->status == UST_LANDING_ATTACK_AIR || x->status == UST_GUARD_DAMAGE) &&   // (PASSIVE / PASSIVE_FB and the get-ups DOWN_STAND / _FB / _ATTACK: a held shield or stick goes straight on with the get-up as prev_state, tech_hold 539, down_hold_side 573; claim ult.passive.cancel-frame)
         m && m->cancel_frame > 0 && x->frame + adv + 0.001F >= (f32)m->cancel_frame;
    return ult_cancel_enabled(w, e) || early || ult_dodge_cancel_open(w, e);
}
static int n_cancel_is_enable(UltVm *vm)
{
    NEED_ENT(vm);
    vm->x[0] = lua_cancel_enabled(W(vm), E(vm));
    // (the jab's lua main tests the cancel and then the shield and the dashes only: the game's escape group, a buffered roll, is taken at its cancel (input_buffer_mario_3 3243); claim ult.input.roll-first)
    if (vm->x[0] && E(vm)->kind == SM_KIND_FIGHTER && E(vm)->situation == SM_GROUND && ult_cext(E(vm))->status == UST_ATTACK) (void)ult_escape_roll_check(W(vm), E(vm));
    return 0;
}
static int n_s_is_changing(UltVm *vm)
{
    NEED_ENT(vm);
    vm->x[0] = ult_cext(E(vm))->status_frame == 0;   // (the status's first main)
    return 0;
}
static int n_m_is_end(UltVm *vm)
{
    NEED_ENT(vm);
    vm->x[0] = ult_cext(E(vm))->motion_ended != 0 || ult_jack_guard_is_end(W(vm), E(vm));
    return 0;
}
// The common library's transition groups are the engine's (ult_status.c ports them): bound natively, as the hand port did.
// ref: L2CFighterCommon::sub_wait_ground_check_common / sub_air_check_fall_common (a bool result in x8)
int ult_n_tread_init_inner(UltVm *vm);
static int n_sub_wait_ground_check(UltVm *vm)
{
    NEED_ENT(vm);
    bool handled = false, r = false;
    if (E(vm)->situation == SM_GROUND) r = ult_dodge_cancel_checks(W(vm), E(vm), &handled);   // (the dodges and the shield drop: their own cancel frames, claim ult.input.dodge-cancel)
    if (!handled) r = ((ult_cext(E(vm))->status == UST_TURN_RUN_BRAKE || ult_cext(E(vm))->status == UST_RUN_BRAKE || ult_cext(E(vm))->status == UST_GUARD_DAMAGE) ? lua_cancel_enabled(W(vm), E(vm)) : ult_cancel_enabled(W(vm), E(vm))) && (E(vm)->situation == SM_GROUND ? ult_ground_checks(W(vm), E(vm)) : false);
    wrv(vm, vm->x[8], L2C_BOOL, r);
    return 0;
}
static int n_sub_air_check_fall(UltVm *vm)
{
    NEED_ENT(vm);
    bool r = ult_cancel_enabled(W(vm), E(vm)) && E(vm)->situation != SM_GROUND && ult_air_checks(W(vm), E(vm));
    wrv(vm, vm->x[8], L2C_BOOL, r);
    return 0;
}
// ref: sub_transition_group_check_ground_jump (a grounded jump-squat cancel behind the status's CONT_JUMP_SQUAT terms) and
// sub_transition_group_check_air_cliff
static int n_sub_ground_jump(UltVm *vm)
{
    NEED_ENT(vm);
    // (a jab that has not reached its cancel frame cannot be jumped out of: batch 2 of the input buffer audit, jab>jump; claim ult.input.dodge-cancel)
    bool r = E(vm)->situation == SM_GROUND && (ult_cext(E(vm))->status != UST_ATTACK || ult_cancel_enabled(W(vm), E(vm))) && ult_term_cont_jump(ult_cext(E(vm))) && ult_ground_jump(W(vm), E(vm));
    wrv(vm, vm->x[8], L2C_BOOL, r);
    return 0;
}
static int n_sub_air_cliff(UltVm *vm)
{
    NEED_ENT(vm);
    // (the lifted check asks is_enable_transition_term(TT_CLIFF_CATCH) before it catches: the term is the CHK_AIR_CLIFF group's, which sub_fighter_cliff_check enables and a cancel does not open; ult_game.c
    // turns it on for a new status except the air attacks and DamageAir (CLIFF_NONE in their pre); claim ult.w55d.air-cliff-term)
    // (the climbers' Belay start never catches the ledge: SPECIAL_HI's main unables CHK_AIR_CLIFF, sp_popo_belay_cliff_hi 343. Clearing the engine's per-status enable by
    // that group in general broke Wolf's Illusion, which catches a ledge after its own CLIFF_NONE (sp_wolf_hit 372), so the rule is kept to this status until the
    // set-up's enable is read; claim ult.popo.belay-cliff)
    const bool belay_start = ult_cext(E(vm))->status == 478 && (!strcmp(ult_char(W(vm), E(vm))->base.name, "popo") || !strcmp(ult_char(W(vm), E(vm))->base.name, "nana"));
    wrv(vm, vm->x[8], L2C_BOOL, !belay_start && (ult_term_is(ult_cext(E(vm)), 0x1E00001Fu)) && ult_cliff_check(W(vm), E(vm)));
    return 0;
}
// sub_transition_group_check_air_cliff_force: the catch with the term on and a ledge in the box, without the stick / drop conditions (Popo's SPECIAL_HI_CLIFF_COMP; claim ult.popo.belay-cliff)
static int n_sub_air_cliff_force(UltVm *vm)
{
    NEED_ENT(vm);
    wrv(vm, vm->x[8], L2C_BOOL, ult_term_is(ult_cext(E(vm)), 0x1E00001Fu) && ult_cliff_check_force(W(vm), E(vm)));
    return 0;
}
static int n_change_status(UltVm *vm)   // L2CFighterBase::change_status(L2CValue status, L2CValue clear_buffer)
{
    NEED_ENT(vm);
    UltLuaVal st = rdv(vm, vm->x[1]), clr = rdv(vm, vm->x[2]);
    // (a buffered roll (shield + a sideways flick: CMD ESCAPE_F / ESCAPE_B) comes before the shield and the dashes the common code asks for out of a landing or a jab's cancel: the game's escape
    // group is checked first; input_buffer_purin_2 4284, input_buffer_mario_3 2930; claim ult.input.roll-first)
    {
        Entity *e = E(vm);
        s32 to = (s32)as_int(st), cur = ult_cext(e)->status;
        if (e->kind == SM_KIND_FIGHTER && e->situation == SM_GROUND && (to == UST_GUARD_ON || to == UST_TURN_DASH || to == UST_DASH) &&
            (cur == UST_LANDING || cur == UST_LANDING_LIGHT || cur == UST_ATTACK) && (ult_ext(e)->next_status == UST_ESCAPE_F || ult_ext(e)->next_status == UST_ESCAPE_B || ult_escape_roll_check(W(vm), e)))
            return 0;
    }
    ult_ext(E(vm))->next_status = ult_jack_status_redirect(W(vm), E(vm), (s32)as_int(st));
    if (truthy(clr)) ult_pad_clear_commands(E(vm));
    return 0;
}
static int n_c_clear_command(UltVm *vm)
{
    NEED_ENT(vm);
    ult_pad_clear_commands(E(vm));
    return 0;
}
// ref: GroundModule::correct(boma, kind): the status's ground correction. The engine's own is per status (ult_special_cliff_stop); the AIR kind (5) asked for by a status on the ground puts the fighter in the air
// at once (Buddy's up special: ground False on its first record, a tick of fall, then the landing; claim ult.ground.correct-air)
static int n_g_correct(UltVm *vm)
{
    NEED_ENT(vm);
    if (g_trace) fprintf(g_trace, "  correct(%d) at tick %u (situation %d)\n", (s32)vm->x[1], W(vm)->tick, (s32)E(vm)->situation);
    // GROUND_CORRECT_KIND_AIR from the ground: asked on its own it only sets the correction: the fighter keeps the floor (situation GROUND, the ground flag of the record) until its energies carry it
    // off it, which ult_env.c sees as a rise (Ridley's Space Pirate Rush: sp_ridley_art 500 shows the ground, 501 the air). A status that has put the fighter in the air itself this tick
    // (StatusModule::set_situation_kind) keeps it there (Buddy's up special, sp_buddy_art 762). Claim ult.lua.correct-air-rise.
    ult_ground_correct(W(vm), E(vm), (s32)vm->x[1]);
    return 0;
}

void ult_ground_correct(World *w, Entity *e, s32 kind)
{
    if (kind >= 0 && kind <= 10 && kind != 8) ult_ext(e)->correct_air = (u8)(kind + 1);
    if (kind == 5 && e->situation == SM_GROUND) {
        if (ult_ext(e)->air_set_tick == w->tick + 1u) ult_set_situation(w, e, SM_AIR);
    }
}

// --- natives: sv_kinetic_energy (the lua stack) ------------------------------------------------------------------

// The arguments of an sv_* call: the pushed values, index 1 first.

void ult_lua_trace_stack(UltVm *vm, const char *what)
{
    LuaCtx *c = CX(vm);
    if (!g_trace) return;
    fprintf(g_trace, "  %s(", what);
    for (int i = 0; i < c->nls; i++) {
        UltLuaVal v = c->ls[i];
        if (v.type == L2C_NUM) {
            f32 f;
            f_of(&f, v.raw);
            fprintf(g_trace, "%s%g", i ? ", " : "", (double)f);
        } else fprintf(g_trace, "%st%u:%lld", i ? ", " : "", v.type, (long long)v.raw);
    }
    fprintf(g_trace, ")\n");
}

// ref: sv_kinetic_energy::reset_energy(energy id, reset type, x, y, z, boma)
static int n_sv_ke_reset(UltVm *vm)
{
    NEED_ENT(vm);
    LuaCtx *c = CX(vm);
    ult_lua_trace_stack(vm, "sv_kinetic_energy::reset_energy");
    s32 id = (s32)as_int(sv_arg(c, 1)), rt = (s32)as_int(sv_arg(c, 2));
    f32 sx = as_num(sv_arg(c, 3)), sy = as_num(sv_arg(c, 4));
    if (id < 0 || id >= ULT_KE_COUNT) return a64_fault(vm, "reset_energy id %d", id);
    ult_energy_reset_lua(W(vm), E(vm), id, rt, sx, sy);
    return 0;
}
static int ke_pair(UltVm *vm, const char *name, int which)
{
    NEED_ENT(vm);
    LuaCtx *c = CX(vm);
    ult_lua_trace_stack(vm, name);
    s32 id = (s32)as_int(sv_arg(c, 1));
    if (id < 0 || id >= ULT_KE_COUNT) return a64_fault(vm, "%s id %d", name, id);
    UltEnergy *g = &ult_ext(E(vm))->en[id];
    f32 x = as_num(sv_arg(c, 2)), y = as_num(sv_arg(c, 3));
    // (set_speed / set_accel (id, v, 0) on the gravity energy: the first value is its y, Inkling's Super Jump End set_speed(KE_GRAVITY, get_speed_y(KE_GRAVITY), 0), sp_inkling_ground 786; set_brake's (0, b) puts b in y: claim ult.kinetic.gravity-pair)
    if (id == ULT_KE_GRAVITY && (c->nls <= 2 || (which <= 1 && y == 0.0F))) {   // the gravity energy is one-dimensional: (id, y); a call with (id, x, y) sets both (Terry's SPECIAL_HI_FALL: set_brake(GRAVITY, 0, air_brake_y x fall_brake_y_mul), whose brake stops the fall at the stable speed 1.48: sp_dolly_art 850; claim ult.kinetic.gravity-pair)
        UltEnergy keep = *g;
        g->speed[0] = keep.speed[0];
        y = x;
        x = which == 0 ? keep.speed[0] : which == 1 ? keep.accel[0] : which == 2 ? keep.brake[0] : which == 3 ? keep.limit[0] : keep.stable[0];
    }
    switch (which) {
    case 0: g->speed[0] = x; g->speed[1] = y; break;    // set_speed
    case 1: g->accel[0] = x; g->accel[1] = y; g->keep_accel |= 1; break;    // set_accel
    // set_brake: the brake is a size (PK Thunder 2's end brake is attack_end_brake along its direction, x times the facing: (-0.0705, 0.0088) facing left brakes x by 0.0705 a tick,
    // sp_lucas_thunder2_ground 462 ..; claim ult.kinetic.brake-size)
    case 2: g->brake[0] = sm_absf(x); g->brake[1] = sm_absf(y); break;
    case 3: g->limit[0] = x; g->limit[1] = y; g->keep_accel |= ULT_EN_LIMIT_SET; break;    // set_limit_speed
    default: g->stable[0] = x; g->stable[1] = y; break; // set_stable_speed
    }
    return 0;
}
static int n_sv_ke_set_speed(UltVm *vm) { return ke_pair(vm, "sv_kinetic_energy::set_speed", 0); }
// ref: sv_kinetic_energy::set_damage_speed(lua, x, y): the damage energy's speed (DI's corrected launch)
static int n_sv_ke_set_damage_speed(UltVm *vm)
{
    NEED_ENT(vm);
    LuaCtx *c = CX(vm);
    ult_lua_trace_stack(vm, "sv_kinetic_energy::set_damage_speed");
    UltEnergy *g = &ult_ext(E(vm))->en[ULT_KE_DAMAGE];
    g->speed[0] = as_num(sv_arg(c, 1));
    g->speed[1] = as_num(sv_arg(c, 2));
    return 0;
}
static int n_sv_ke_set_accel(UltVm *vm) { return ke_pair(vm, "sv_kinetic_energy::set_accel", 1); }
static int n_sv_ke_set_brake(UltVm *vm) { return ke_pair(vm, "sv_kinetic_energy::set_brake", 2); }
static int n_sv_ke_set_limit(UltVm *vm) { return ke_pair(vm, "sv_kinetic_energy::set_limit_speed", 3); }
static int n_sv_ke_set_stable(UltVm *vm) { return ke_pair(vm, "sv_kinetic_energy::set_stable_speed", 4); }
static int n_sv_ke_get_speed_x(UltVm *vm)
{
    NEED_ENT(vm);
    LuaCtx *c = CX(vm);
    s32 id = (s32)as_int(sv_arg(c, 1));
    f32 v = id >= 0 && id < ULT_KE_COUNT ? ult_cext(E(vm))->en[id].speed[0] : 0.0F;
    c->nls = 0;
    c->ls[c->nls++] = (UltLuaVal){ L2C_NUM, 0, raw_f(v) };
    vm->x[0] = 1;
    a64_retf(vm, v);   // (the generated code reads the float result from s0; a pop_lua_stack reads the stack)
    return 0;
}
static int n_sv_ke_get_speed_y(UltVm *vm)
{
    NEED_ENT(vm);
    LuaCtx *c = CX(vm);
    s32 id = (s32)as_int(sv_arg(c, 1));
    f32 v = id >= 0 && id < ULT_KE_COUNT ? ult_cext(E(vm))->en[id].speed[1] : 0.0F;
    c->nls = 0;
    c->ls[c->nls++] = (UltLuaVal){ L2C_NUM, 0, raw_f(v) };
    vm->x[0] = 1;
    a64_retf(vm, v);   // (the generated code reads the float result from s0; a pop_lua_stack reads the stack)
    return 0;
}
// ref: sv_module_access::shield(MA_MSC_SHIELD_SET_STATUS, collision kind, shield kind, status, reflector group): the fighter's reflector
// (ReflectorModule). SHIELD_STATUS_NORMAL turns it on with param_reflector's size and multipliers (ult_shf.c's reflector_on: the shape is
// fitted, claim ult.fox.reflector-shape); any other status turns it off.
s32 ult_lua_exit_next(void);
static int n_sv_shield(UltVm *vm)
{
    NEED_ENT(vm);
    LuaCtx *c = CX(vm);
    ult_lua_trace_stack(vm, "sv_module_access::shield");
    bool ok;
    u32 normal = ult_lua_cval("SHIELD_STATUS_NORMAL", &ok);
    // collision kind 2 (COLLISION_KIND_SHIELD) is the shield module, not the reflector (3): Ike's and Palutena's Counter raise the counter's own shield through it (the
    // others' ShieldModule::set_status(0, ..) of n_shield_set_status; claim ult.counter.hit-roster)
    if (ok && as_int(sv_arg(c, 2)) == 2) {
        if (ult_ext(E(vm))->status == UST_SPECIAL_LW && ult_counter_hit_status(W(vm), E(vm))) E(vm)->hit.shield.counter = (u32)as_int(sv_arg(c, 4)) == normal ? 1 : 0;
        return 0;
    }
    ShfCtx sc = { &kUltShfOps, W(vm), E(vm), NULL, NULL };
    // (a status's exit line sets the reflector to NORMAL too -- Zelda's Nayru exit -- and leaves it off: the reflector stays off after the move, sp_zelda_reflect 518; claim ult.zelda.nayru-exit-reflector)
    if (ok && (u32)as_int(sv_arg(c, 4)) == normal && ult_lua_exit_next() < 0) kUltShfOps.reflector_on(&sc);
    else E(vm)->hit.reflect.mode = 0;
    return 0;
}
// (the model turns with the facing: ult_game.c)
// ref: status_AttackS4Start_Main calls it on the status's first frame. A forward smash with the stick against the facing: the energies set up by the status take the stick's side at once (the
// start step goes that way) and the facing follows at status frame 2 (mv_smashx_mario 404: pos -0.94 with facing still -1, the flip at 405 at every stick value 0.85 .. 1.0, Mario and Fox; the tilts
// turn on frame 0). Claim ult.attack.s4-turn.
static int n_p_update_rot_y_lr(UltVm *vm)
{
    NEED_ENT(vm);
    Entity *e = E(vm);
    UltExt *x = ult_ext(e);
    // (a smash out of TURN_RUN: the turn's exec has reversed the facing already in this tick; the game's status change comes before that reverse, mv_pivot_mario 1194: the facing is the run's until the smash's own turn)
    if (e->kind == SM_KIND_FIGHTER && x->status == UST_ATTACK_S4_START && x->status_frame == 0 && x->prev_status == UST_TURN_RUN) e->posture.facing = (s8)-e->posture.facing;
    f32 sx = x->pad.stick[0];
    if (sx == 0.0F && x->pad.flick_after[0] <= 10) sx = (f32)x->pad.stick_lr;   // (a smash buffered from a flick: the stick is let go by the time it starts, the side it chose stays; claim ult.input.stick-lr)
    if (e->kind == SM_KIND_FIGHTER && x->status == UST_ATTACK_S4_START && x->status_frame == 0 && sx * (f32)e->posture.facing < 0.0F) {
        f32 side = sx > 0.0F ? 1.0F : -1.0F;
        for (int k = 0; k < ULT_KE_COUNT; k++) x->en[k].lr = side;
        x->turn_wait = x->cpu ? 3 : 2;   // (the flip is three ticks after the attack button's tick in the record: the human's status begins a tick after the button, a CPU's in the same record; sp_purin_sing_mash 403)
    }
    return 0;
}
static int n_sv_vec2_angle(UltVm *vm)   // sv_math::vec2_angle(x1, y1, x2, y2) -> the angle between the vectors, radians
{
    f32 x1 = vm->v[0].f[0], y1 = vm->v[1].f[0], x2 = vm->v[2].f[0], y2 = vm->v[3].f[0];
    // unsigned, 0 .. pi (the lua multiplies it by a sign itself: Edge's rush degree = angle x sign(-dy); with a signed angle the right-facing and the left-facing Wing disagree; claim ult.lua.vec2-angle)
    f32 cr = x1 * y2 - y1 * x2;
    a64_retf(vm, ult_atan2(cr < 0.0F ? -cr : cr, x1 * x2 + y1 * y2));
    return 0;
}

// ref: lib::lua_bind_get_value<int>(unsigned long key, int& out): the game's constant by the key the table lists (the layout of the
// table is the importer's labels: const_value_table.csv, values from lua_const.rs)
static int n_get_value_int(UltVm *vm)
{
    u64 key = vm->x[0];
    if (g_idx_sorted) {   // (the lowest index with the key, as the scan below)
        int lo = 0, hi = g_c.nidx;
        while (lo < hi) {
            const int mid = (lo + hi) / 2;
            if (g_idx_sorted[mid].key < key) lo = mid + 1;
            else hi = mid;
        }
        if (lo < g_c.nidx && g_idx_sorted[lo].key == key) {
            a64_wr32(vm, vm->x[1], (u32)g_c.table[g_idx_sorted[lo].ix]);
            vm->x[0] = 1;
            return 0;
        }
        vm->x[0] = 0;
        return 0;
    }
    for (int i = 0; i < g_c.nidx; i++)
        if (g_c.idx_key[i] == key) {
            a64_wr32(vm, vm->x[1], (u32)g_c.table[i]);
            vm->x[0] = 1;
            return 0;
        }
    vm->x[0] = 0;
    return 0;
}

// --- the table of natives ------------------------------------------------------------------------------------------

typedef struct NativeDef { const char *name; A64Native fn; } NativeDef;

static const NativeDef kNatives[] = {
    // operator new / delete
    { "memcpy", n_memcpy }, { "memmove", n_memcpy }, { "memset", n_memset },
    { "_Znwm", n_new }, { "_Znam", n_new }, { "_ZdlPv", n_delete }, { "_ZdaPv", n_delete },
    // lib::L2CValue
    { "_ZN3lib8L2CValueC1Ei", n_v_int }, { "_ZN3lib8L2CValueC1Eb", n_v_bool }, { "_ZN3lib8L2CValueC1Ef", n_v_float },
    { "_ZN3lib8L2CValueC1EN3phx6Hash40E", n_v_hash }, { "_ZN3lib8L2CValueC1EPv", n_v_ptr }, { "_ZN3lib8L2CValueC1ERKS0_", n_v_copy },
    { "_ZN3lib8L2CValueaSERKS0_", n_v_copy }, { "_ZN3lib8L2CValueD1Ev", n_v_dtor },
    { "_ZNK3lib8L2CValue10as_integerEv", n_v_as_int }, { "_ZNK3lib8L2CValue9as_numberEv", n_v_as_num },
    { "_ZNK3lib8L2CValue7as_boolEv", n_v_as_bool }, { "_ZNK3lib8L2CValuecvbEv", n_v_as_bool },
    { "_ZNK3lib8L2CValue7as_hashEv", n_v_as_hash }, { "_ZNK3lib8L2CValue10as_pointerEv", n_v_as_ptr },
    { "_ZNK3lib8L2CValuentEv", n_v_not }, { "_ZNK3lib8L2CValueeqERKS0_", n_v_eq },
    { "_ZNK3lib8L2CValueplERKS0_", n_v_add }, { "_ZNK3lib8L2CValuemiERKS0_", n_v_sub }, { "_ZNK3lib8L2CValuemlERKS0_", n_v_mul },
    { "_ZNK3lib8L2CValuedvERKS0_", n_v_div }, { "_ZNK3lib8L2CValuengEv", n_v_neg }, { "_ZNK3lib8L2CValueanERKS0_", n_v_and },
    { "_ZNK3lib8L2CValueorERKS0_", n_v_or }, { "_ZN3lib8L2CValueC1Em", n_v_ulong }, { "_ZNK3lib8L2CValuermERKS0_", n_v_mod }, { "_ZN3lib8L2CValueC1Ej", n_v_uint }, { "_ZN3lib8L2CValueC1El", n_v_long },
    { "_ZNK3lib8L2CValue6lengthEv", n_v_length },
    { "_ZNK3lib8L2CValueltERKS0_", n_v_lt }, { "_ZNK3lib8L2CValueleERKS0_", n_v_le },
    { "_ZNK3lib8L2CValueixEi", n_v_ix_int }, { "_ZNK3lib8L2CValueixEN3phx6Hash40E", n_v_ix_hash }, { "_ZNK3lib8L2CValueixERKS0_", n_v_ix_val },
    { "_ZN3lib8L2CValueC1Ev", n_v_void }, { "_ZN3lib8L2CValueC1EPNS_8L2CTableE", n_v_table }, { "_ZN3lib8L2CValueC1EPNS_20L2CInnerFunctionBaseE", n_v_fnptr }, { "_ZN3lib8L2CTableC1Ei", n_table_ctor },
    // lib::L2CAgent
    { "_ZN3lib8L2CAgent15clear_lua_stackEv", n_clear_lua_stack }, { "_ZN3lib8L2CAgent14push_lua_stackERKNS_8L2CValueE", n_push_lua_stack },
    { "_ZN3lib8L2CAgent13pop_lua_stackEi", n_pop_lua_stack },
    { "_ZN3lib8L2CAgent8math_absERKNS_8L2CValueE", n_math_abs }, { "_ZN3lib8L2CAgent9math_atanERKNS_8L2CValueES3_", n_math_atan },
    { "_ZN3lib8L2CAgent8math_cosERKNS_8L2CValueE", n_math_cos }, { "_ZN3lib8L2CAgent9math_acosERKNS_8L2CValueE", n_math_acos }, { "_ZN3lib8L2CAgent9math_asinERKNS_8L2CValueE", n_math_asin }, { "_ZN3lib8L2CAgent8math_degERKNS_8L2CValueE", n_math_deg },
    { "_ZN3lib8L2CAgent8math_radERKNS_8L2CValueE", n_math_rad }, { "_ZN3lib8L2CAgent8math_sinERKNS_8L2CValueE", n_math_sin },
    { "_ZN3lib8L2CAgent9math_sqrtERKNS_8L2CValueE", n_math_sqrt }, { "_ZN3lib8L2CAgent12setmetatableENS_8L2CValueERKS1_", n_setmetatable },
    // lua2cpp base
    { "_ZN7lua2cpp12L2CAgentBase18sv_set_status_funcERKN3lib8L2CValueES4_Pv", n_sv_set_status_func },
    { "_ZN7lua2cpp12L2CAgentBase25reserve_status_data_arrayEj", n_nop },
    // pilot limit: the common table (system-line callbacks, damage tables: nested L2CTables) is not built; a status that reads a key it fills reads void
    // (ULT_LUA_NOCOMMON=1: the pilot's set-up without the common statuses' table)
    // lua_bind modules
    { "_ZN3app8lua_bind24WorkModule__is_flag_implEPNS_26BattleObjectModuleAccessorEi", n_w_is_flag },
    { "_ZN3app8lua_bind24WorkModule__on_flag_implEPNS_26BattleObjectModuleAccessorEi", n_w_on_flag },
    { "_ZN3app8lua_bind25WorkModule__off_flag_implEPNS_26BattleObjectModuleAccessorEi", n_w_off_flag },
    { "_ZN3app8lua_bind25WorkModule__set_flag_implEPNS_26BattleObjectModuleAccessorEbi", n_w_set_flag },
    { "_ZN3app8lua_bind30WorkModule__turn_off_flag_implEPNS_26BattleObjectModuleAccessorEi", n_w_turn_off_flag },   // (wave 31f: Mewtwo's Confusion throw clears a flag with it, claim ult.mewtwo.confusion-catch)
    { "_ZN3app8lua_bind29WorkModule__turn_on_flag_implEPNS_26BattleObjectModuleAccessorEi", n_w_on_flag },
    { "_ZN3app8lua_bind24WorkModule__get_int_implEPNS_26BattleObjectModuleAccessorEi", n_w_get_int },
    { "_ZN3app8lua_bind24WorkModule__set_int_implEPNS_26BattleObjectModuleAccessorEii", n_w_set_int },
    { "_ZN3app8lua_bind24WorkModule__inc_int_implEPNS_26BattleObjectModuleAccessorEi", n_w_inc_int },
    { "_ZN3app8lua_bind24WorkModule__dec_int_implEPNS_26BattleObjectModuleAccessorEi", n_w_dec_int },
    { "_ZN3app8lua_bind26WorkModule__get_float_implEPNS_26BattleObjectModuleAccessorEi", n_w_get_float },
    { "_ZN3app8lua_bind26WorkModule__set_float_implEPNS_26BattleObjectModuleAccessorEfi", n_w_set_float },
    { "_ZN3app8lua_bind39WorkModule__enable_transition_term_implEPNS_26BattleObjectModuleAccessorEi", n_w_enable_term },
    { "_ZN3app8lua_bind39WorkModule__unable_transition_term_implEPNS_26BattleObjectModuleAccessorEi", n_w_unable_term },
    { "_ZN3app8lua_bind46WorkModule__enable_transition_term_forbid_implEPNS_26BattleObjectModuleAccessorEi", n_w_enable_term_forbid },
    // (the individual forbid of Min Min's attack stance, claim ult.tantan.forbid-indivi: its walk, squat and jump terms stay shut for the stop frames of the arm; read as the plain forbid)
    { "_ZN3app8lua_bind53WorkModule__enable_transition_term_forbid_indivi_implEPNS_26BattleObjectModuleAccessorEi", n_w_enable_term_forbid },
    { "_ZN3app8lua_bind53WorkModule__unable_transition_term_forbid_indivi_implEPNS_26BattleObjectModuleAccessorEi", n_w_unable_term_forbid },
    { "_ZN3app8lua_bind46WorkModule__unable_transition_term_forbid_implEPNS_26BattleObjectModuleAccessorEi", n_w_unable_term_forbid },
    { "_ZN3app8lua_bind49WorkModule__is_enable_transition_term_forbid_implEPNS_26BattleObjectModuleAccessorEi", n_w_is_term_forbid },
    { "_ZN3app8lua_bind45WorkModule__enable_transition_term_group_implEPNS_26BattleObjectModuleAccessorEi", n_w_enable_group },
    { "_ZN3app8lua_bind45WorkModule__unable_transition_term_group_implEPNS_26BattleObjectModuleAccessorEi", n_w_unable_group },
    { "_ZN3app8lua_bind44WorkModule__clear_transition_term_group_implEPNS_26BattleObjectModuleAccessorEi", n_w_clear_group },
    { "_ZN3app8lua_bind48WorkModule__is_enable_transition_term_group_implEPNS_26BattleObjectModuleAccessorEi", n_w_is_group },
    { "_ZN3app8lua_bind48WorkModule__enable_transition_term_group_ex_implEPNS_26BattleObjectModuleAccessorEi", n_w_enable_group_ex },
    { "_ZN3app8lua_bind52WorkModule__enable_transition_term_group_ex_all_implEPNS_26BattleObjectModuleAccessorEi", n_w_enable_group_ex },
    { "_ZN3app8lua_bind48WorkModule__unable_transition_term_group_ex_implEPNS_26BattleObjectModuleAccessorEi", n_w_unable_group_ex },
    { "_ZN3app8lua_bind52WorkModule__unable_transition_term_group_ex_all_implEPNS_26BattleObjectModuleAccessorEi", n_w_unable_group_ex },
    { "_ZN3app8lua_bind32WorkModule__get_param_float_implEPNS_26BattleObjectModuleAccessorEmm", n_w_get_param_float },
    { "_ZN3app8lua_bind30WorkModule__get_param_int_implEPNS_26BattleObjectModuleAccessorEmm", n_w_get_param_int },
    { "_ZN3app8lua_bind33StatusModule__situation_kind_implEPNS_26BattleObjectModuleAccessorE", n_s_situation_kind },
    { "_ZN3app8lua_bind32StatusModule__init_settings_implEPNS_26BattleObjectModuleAccessorENS_13SituationKindEijNS_20GroundCliffCheckKindEbiiii", n_s_init_settings },
    { "_ZN3app8lua_bind37StatusModule__set_situation_kind_implEPNS_26BattleObjectModuleAccessorENS_13SituationKindEb", n_s_set_situation },
    { "_ZN3app8lua_bind41StatusModule__set_keep_situation_air_implEPNS_26BattleObjectModuleAccessorEb", n_s_keep_situation_air },
    { "_ZN3app8lua_bind34KineticModule__change_kinetic_implEPNS_26BattleObjectModuleAccessorEi", n_k_change_kinetic },
    { "_ZN3app8lua_bind33KineticModule__enable_energy_implEPNS_26BattleObjectModuleAccessorEi", n_k_enable_energy },
    { "_ZN3app8lua_bind33KineticModule__unable_energy_implEPNS_26BattleObjectModuleAccessorEi", n_k_unable_energy },
    { "_ZN3app14KineticUtility19clear_unable_energyEiRNS_26BattleObjectModuleAccessorE", n_ku_clear_unable },
    { "_ZN3app8lua_bind35KineticModule__get_sum_speed_x_implEPNS_26BattleObjectModuleAccessorEi", n_k_sum_speed_x },
    { "_ZN3app8lua_bind35KineticModule__get_sum_speed_y_implEPNS_26BattleObjectModuleAccessorEi", n_k_sum_speed_y },
    { "_ZN3app8lua_bind35KineticModule__clear_speed_all_implEPNS_26BattleObjectModuleAccessorE", n_k_clear_speed_all },
    { "_ZN3app8lua_bind32MotionModule__change_motion_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40Effbfbb", n_m_change_motion },
    { "_ZN3app8lua_bind46MotionModule__change_motion_inherit_frame_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40Efffbb", n_m_change_motion_inherit },
    { "_ZN3app8lua_bind56MotionModule__change_motion_inherit_frame_keep_rate_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40Efff", n_m_change_motion_inherit_keep_rate },
    { "_ZN3app8lua_bind54FighterMotionModuleImpl__change_motion_kirby_copy_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40Effbfbb", n_m_change_motion_kirby_copy },
    { "_ZN3app8lua_bind61FighterMotionModuleImpl__motion_kind_kirby_copy_original_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40E", n_m_motion_kind_kirby_copy_original },
    { "_ZN3app8lua_bind68FighterMotionModuleImpl__change_motion_inherit_frame_kirby_copy_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40Efffbb", n_m_change_motion_inherit_kirby_copy },
    { "_ZN3app8lua_bind78FighterMotionModuleImpl__change_motion_inherit_frame_keep_rate_kirby_copy_implEPNS_26BattleObjectModuleAccessorEN3phx6Hash40Efff", n_m_change_motion_inherit_keep_rate_kirby_copy },
    { "_ZN3app8lua_bind24MotionModule__frame_implEPNS_26BattleObjectModuleAccessorE", n_m_frame },
    { "_ZN3app8lua_bind33MotionModule__set_whole_rate_implEPNS_26BattleObjectModuleAccessorEf", n_m_set_whole_rate },
    { "_ZN3app8lua_bind22PostureModule__lr_implEPNS_26BattleObjectModuleAccessorE", n_p_lr },
    { "_ZN3app8lua_bind26PostureModule__set_lr_implEPNS_26BattleObjectModuleAccessorEf", n_p_set_lr },
    { "_ZN3app8lua_bind30PostureModule__reverse_lr_implEPNS_26BattleObjectModuleAccessorE", n_p_reverse_lr },
    { "_ZN3app8lua_bind33ControlModule__reset_flick_x_implEPNS_26BattleObjectModuleAccessorE", n_c_reset_flick_x },
    { "_ZN3app8lua_bind33ControlModule__reset_flick_y_implEPNS_26BattleObjectModuleAccessorE", n_c_reset_flick_y },
    { "_ZN3app8lua_bind32ControlModule__get_pad_flag_implEPNS_26BattleObjectModuleAccessorE", n_c_get_pad_flag },
    { "_ZN3app8lua_bind40ControlModule__get_command_flag_cat_implEPNS_26BattleObjectModuleAccessorEi", n_c_get_command_flag_cat },
    { "_ZN3app8lua_bind36ControlModule__is_clear_command_implEPNS_26BattleObjectModuleAccessorE", n_c_is_clear_command },
    { "_ZN3app8lua_bind32ControlModule__exec_command_implEPNS_26BattleObjectModuleAccessorEb", n_c_exec_command },
    { "_ZN3app8lua_bind24StopModule__is_stop_implEPNS_26BattleObjectModuleAccessorE", n_stop_is_stop },
    { "_ZN3app8lua_bind28AttackModule__clear_all_implEPNS_26BattleObjectModuleAccessorE", n_attack_clear_all },
    { "_ZN3app8lua_bind26GroundModule__correct_implEPNS_26BattleObjectModuleAccessorENS_17GroundCorrectKindE", n_g_correct },
    { "_ZN3app8lua_bind53FighterStatusModuleImpl__set_fighter_status_data_implEPNS_26BattleObjectModuleAccessorEbibbbmjjj", n_fs_set_status_data },
    { "_ZN3app8lua_bind32LuaModule__get_execute_line_implEPNS_26BattleObjectModuleAccessorE", n_lua_get_execute_line },
    { "_ZN3app8lua_bind35CancelModule__is_enable_cancel_implEPNS_26BattleObjectModuleAccessorE", n_cancel_is_enable },
    { "_ZN3app8lua_bind30StatusModule__is_changing_implEPNS_26BattleObjectModuleAccessorE", n_s_is_changing },
    { "_ZN3app8lua_bind25MotionModule__is_end_implEPNS_26BattleObjectModuleAccessorE", n_m_is_end },
    { "_ZN3lib8L2CAgent20sv_set_function_hashEPvN3phx6Hash40E", n_sv_set_function_hash },
    { "_ZN7lua2cpp16L2CFighterCommon28sub_wait_ground_check_commonEN3lib8L2CValueE", n_sub_wait_ground_check },
    { "_ZN7lua2cpp16L2CFighterCommon25sub_air_check_fall_commonEv", n_sub_air_check_fall },
    { "_ZN7lua2cpp14L2CFighterBase13change_statusEN3lib8L2CValueES2_", n_change_status },
    { "_ZN3lib8L2CAgent5pairsERKNS_8L2CValueE", n_pairs },
    { "_ZN7lua2cpp16L2CFighterCommon38sub_transition_group_check_ground_jumpEv", n_sub_ground_jump },
    { "_ZN7lua2cpp16L2CFighterCommon36sub_transition_group_check_air_cliffEv", n_sub_air_cliff },
    { "_ZN7lua2cpp16L2CFighterCommon42sub_transition_group_check_air_cliff_forceEv", n_sub_air_cliff_force },
    { "_ZN7lua2cpp16L2CFighterCommon40sub_tread_jump_unique_process_init_innerEv", ult_n_tread_init_inner },   // (ult_tread.c)
    { "_ZN3app8lua_bind33ControlModule__clear_command_implEPNS_26BattleObjectModuleAccessorEb", n_c_clear_command },
    { "_ZN3app8lua_bind42WorkModule__is_enable_transition_term_implEPNS_26BattleObjectModuleAccessorEi", n_w_is_enable_term },
    { "_ZN3app8lua_bind28ArticleModule__is_exist_implEPNS_26BattleObjectModuleAccessorEi", n_art_is_exist },
    { "_ZN3app16sv_module_access6shieldEP9lua_State", n_sv_shield },
    { "_ZN3app8lua_bind35PostureModule__update_rot_y_lr_implEPNS_26BattleObjectModuleAccessorE", n_p_update_rot_y_lr },
    { "_ZN3app8lua_bind35ControlModule__check_button_on_implEPNS_26BattleObjectModuleAccessorEi", n_c_button_on },
    { "_ZN3app8lua_bind36ControlModule__check_button_off_implEPNS_26BattleObjectModuleAccessorEi", n_c_button_off },
    { "_ZN3app8lua_bind40ControlModule__check_button_trigger_implEPNS_26BattleObjectModuleAccessorEi", n_c_button_trigger },
    { "_ZN3app8lua_bind43ControlModule__check_button_on_trriger_implEPNS_26BattleObjectModuleAccessorEi", n_c_button_trigger },   // (the game's own spelling; the press of the button this frame: Jack's Arsene; claim ult.lua.default-on)
    { "_ZN3app8lua_bind40ControlModule__check_button_release_implEPNS_26BattleObjectModuleAccessorEi", n_c_button_release },
    { "_ZN3app8lua_bind43ControlModule__check_button_on_release_implEPNS_26BattleObjectModuleAccessorEi", n_c_button_release },   // (the game's on_ pair, read by check_100_count_button while IS_STOP is set; Min Min's rapid jab, claim ult.tantan.jab-100-count)
    { "_ZN3app8lua_bind31ControlModule__get_stick_x_implEPNS_26BattleObjectModuleAccessorE", n_c_get_stick_x },
    { "_ZN3app8lua_bind31ControlModule__get_stick_y_implEPNS_26BattleObjectModuleAccessorE", n_c_get_stick_y },
    { "_ZN3app8lua_bind31ControlModule__get_flick_x_implEPNS_26BattleObjectModuleAccessorE", n_c_get_flick_x },
    { "_ZN3app8lua_bind31ControlModule__get_flick_y_implEPNS_26BattleObjectModuleAccessorE", n_c_get_flick_y },
    { "_ZN3app8lua_bind35ControlModule__get_flick_y_dir_implEPNS_26BattleObjectModuleAccessorE", n_c_get_flick_y_dir },
    // sv_*
    { "_ZN3app17sv_kinetic_energy12reset_energyEP9lua_State", n_sv_ke_reset },
    { "_ZN3app17sv_kinetic_energy9set_speedEP9lua_State", n_sv_ke_set_speed },
    { "_ZN3app17sv_kinetic_energy16set_damage_speedEP9lua_State", n_sv_ke_set_damage_speed },
    { "_ZN3app17sv_kinetic_energy9set_accelEP9lua_State", n_sv_ke_set_accel },
    { "_ZN3app17sv_kinetic_energy9set_brakeEP9lua_State", n_sv_ke_set_brake },
    { "_ZN3app17sv_kinetic_energy15set_limit_speedEP9lua_State", n_sv_ke_set_limit },
    { "_ZN3app17sv_kinetic_energy16set_stable_speedEP9lua_State", n_sv_ke_set_stable },
    { "_ZN3app17sv_kinetic_energy11get_speed_xEP9lua_State", n_sv_ke_get_speed_x },
    { "_ZN3app17sv_kinetic_energy11get_speed_yEP9lua_State", n_sv_ke_get_speed_y },
    { "_ZN3app7sv_math10vec2_angleEffff", n_sv_vec2_angle },
    { "_ZN3lib18lua_bind_get_valueIiEEbmRT_", n_get_value_int },
    { "_ZN3phx5FiberC1Ev", n_nop },
    // the agent object
    { "_ZN3lib8L2CAgentC1EP9lua_State", n_l2cagent_ctor },   // (C2 normalised to C1)
};

// A name table's index (the native tables below: an import's name to the table's first entry of that name, as a scan from the start finds).
// Open addressing on the name's FNV-1a hash, slots hold the entry's index + 1. Built at the table's first lookup (agents load on the sim's thread).
typedef struct NameIx { int *slot; u32 mask; bool built; } NameIx;
static void nameix_build(NameIx *h, const char *const *name0, size_t stride, size_t n)
{
    u32 cap = 1;
    while (cap < (u32)n * 2u + 2u) cap <<= 1;
    h->slot = calloc(cap, sizeof *h->slot);
    h->mask = cap - 1;
    h->built = true;
    for (size_t i = 0; h->slot && i < n; i++) {
        const char *nm = *(const char *const *)((const char *)name0 + i * stride);
        u32 k = (u32)nv_fnv(nm) & h->mask;
        bool dup = false;
        for (; h->slot[k]; k = (k + 1) & h->mask)
            if (!strcmp(*(const char *const *)((const char *)name0 + (size_t)(h->slot[k] - 1) * stride), nm)) { dup = true; break; }
        if (!dup) h->slot[k] = (int)i + 1;
    }
}
// The index of `name` in the table (-1 none); falls back to the scan when the index couldn't be built.
static long nameix_find(NameIx *h, const char *const *name0, size_t stride, size_t n, const char *name)
{
    if (!h->built) nameix_build(h, name0, stride, n);
    if (!h->slot) {
        for (size_t i = 0; i < n; i++)
            if (!strcmp(*(const char *const *)((const char *)name0 + i * stride), name)) return (long)i;
        return -1;
    }
    for (u32 k = (u32)nv_fnv(name) & h->mask; h->slot[k]; k = (k + 1) & h->mask)
        if (!strcmp(*(const char *const *)((const char *)name0 + (size_t)(h->slot[k] - 1) * stride), name)) return h->slot[k] - 1;
    return -1;
}

static A64Native find_native(const char *name, void *user)
{
    static NameIx ix_fx, ix_wpn, ix_def, ix_nat;
    {   // the status code's effect and sound requests (ult_lua_fx.c), the weapons' too
        size_t nf;
        const UltLuaNative *ft = ult_lua_fx_table(&nf);
        const long i = nf ? nameix_find(&ix_fx, &ft[0].name, sizeof ft[0], nf, name) : -1;
        if (i >= 0) return ft[i].fn;
    }
    if (user && ((LuaFighter *)user)->weapon) {   // a weapon agent's VM: its own natives first (ult_lua_wpn.c), the rest are the fighters'
        size_t nw;
        const UltLuaNative *wt = ult_lua_wpn_table(&nw);
        const long i = nw ? nameix_find(&ix_wpn, &wt[0].name, sizeof wt[0], nw, name) : -1;
        if (i >= 0) return wt[i].fn;
    }
    // the complete-object and base-object constructors / destructors (C1 / C2, D1 / D2) are one native
    char norm[400];
    snprintf(norm, sizeof norm, "%s", name);
    for (char *p = norm; *p; p++)
        if ((p[0] == 'C' || p[0] == 'D') && p[1] == '2' && (p[2] == 'E' || p[2] == 'v') && p > norm && (isdigit((unsigned char)p[-1]) || isalpha((unsigned char)p[-1]))) p[1] = '1';
    // the common library's transition groups run from lua2cpp_common too
    if (strstr(norm, "sub_wait_ground_check_common") || strstr(norm, "sub_air_check_fall_common") || strstr(norm, "sub_transition_group_check_ground_jump"))
        return NULL;
    {
        const long i = nameix_find(&ix_def, &kNatives[0].name, sizeof kNatives[0], sizeof kNatives / sizeof kNatives[0], norm);
        if (i >= 0) return kNatives[i].fn;
    }
    size_t nn;
    const UltLuaNative *nt = ult_lua_nat_table(&nn);
    const long i = nn ? nameix_find(&ix_nat, &nt[0].name, sizeof nt[0], nn, norm) : -1;
    return i >= 0 ? nt[i].fn : NULL;
}

// A native run as the weapon's owner: the fighter's own native with the owner's entity and pod for the call (the weapon reads its rider's controls). The names are the fighter table's.
int ult_lua_as_owner(UltVm *vm, const char *mangled)
{
    LuaCtx *c = CX(vm);
    Entity *own = c->art ? ult_wpn_owner(c->w, c->art) : NULL;
    A64Native fn = find_native(mangled, NULL);
    if (!own || !fn) return a64_fault(vm, "weapon native as owner: %s", own ? "no native" : "no owner");
    Entity *ke = c->e;
    UltLuaPod *kp = c->pod;
    c->e = own;
    c->pod = &ult_ext(own)->lua;
    int r = fn(vm);
    c->e = ke;
    c->pod = kp;
    return r;
}

// Data imports: the const table, NIL, the singletons' cells, vtables.
static bool find_data(UltVm *vm, const char *name, u64 *addr, void *user)
{
    LuaFighter *f = user;
    if (strstr(name, "const_value_table__")) { *addr = f->data_consts; return true; }
    if (!strcmp(name, "_ZN3lib8L2CValue3NILE")) { *addr = f->data_nil; return true; }
    if (strstr(name, "Singleton") && strstr(name, "instance_")) { *addr = a64_data_alloc(vm, 16); return true; }
    if (strstr(name, "L2CAgent") && strstr(name, "math_pi")) {   // lib::L2CAgent::math_pi, an L2CValue (a float): the flicker of Mewtwo's and Lucario's balls, Robin's thunder (read-only data: written to the region directly)
        u64 a = a64_data_alloc(vm, 16);
        f32 pi = 3.14159274F;
        UltLuaVal v = { L2C_NUM, 0, raw_f(pi) };
        memcpy(vm->reg[A64_R_DATA].mem + (a & (A64_REGION_SIZE - 1)), &v, sizeof v);
        *addr = a;
        return true;
    }
    if (strstr(name, "L2CAgent") && strstr(name, "math_FLT_MAX")) {   // lib::L2CAgent::math_FLT_MAX, an L2CValue (a float): Min Min's arm specials' reach test (claim ult.lua.math-flt-max)
        u64 a = a64_data_alloc(vm, 16);
        UltLuaVal v = { L2C_NUM, 0, raw_f(3.40282347e+38F) };
        memcpy(vm->reg[A64_R_DATA].mem + (a & (A64_REGION_SIZE - 1)), &v, sizeof v);
        *addr = a;
        return true;
    }
    if (strstr(name, "nn4util") && strstr(name, "Vector") && strstr(name, "ConstantZero")) { *addr = a64_data_alloc(vm, 16); return true; }   // nn::util::Vector3f::ConstantZero (zeros: the data region starts zeroed)
    if (!strncmp(name, "_ZTV", 4)) { *addr = a64_data_alloc(vm, 0x800); return true; }
    return false;
}

// --- loading ---------------------------------------------------------------------------------------------------------

// The loaded agents (fighters' and weapons'), in load order. A process that plays many matches (the app) loads more than it keeps: past ULT_LUA_KEEP the
// least recently used idle agent is unloaded to make room, and loaded again if it is needed again (an agent keeps no state between calls: its object
// graph is restored at each call's start and the changes live in the World's pod, so a reload runs the same). Until 2026-12-05 the table stopped at 16
// agents and every fighter loaded after that ran its hand port silently: the app's 7th match of a session (13 fighters before it, with their weapons)
// left the Pokemon Trainer's Ivysaur without his statuses, standing in his bind pose for good in SPECIAL_LW_OUT (playtest 153150 note 2).
#define ULT_LUA_KEEP 32
static LuaFighter **g_fighters;
static int g_nfighters, g_cfighters;
static u64 g_agent_clock;

static bool load_nro(UltVm *vm, int slot, const char *file, char *err, size_t errlen)
{
    char path[700];
    const char *dir = nro_dir();
    snprintf(path, sizeof path, "%s/%s", dir ? dir : "data.arc", file);
    size_t n = 0;
    char *b = dir ? read_file(path, &n) : NULL;
    if (!b) {   // not in a developer's dump: the archive's own (prebuilt:/nro/release/<file>, through the extraction cache)
        const UltGame *g = ult_loader();
        char ap[160];
        snprintf(ap, sizeof ap, "prebuilt:/nro/release/%s", file);
        u32 an = 0;
        // (a part's name, "rosetta/tico", is no module of the archive: not asked for, which would start an extraction each process)
        b = g && g->fs && !strchr(file, '/') ? (char *)ult_fs_read(g->fs, ap, &an) : NULL;
        n = an;
    }
    if (!b) {
        snprintf(err, errlen, "cannot read %s (nor %s in data.arc)", path, file);
        return false;
    }
    A64Mod *m = a64_load_nro(vm, slot, file, (const u8 *)b, (u32)n, err, errlen);
    free(b);
    return m != NULL;
}

// The set-up call's context: fresh objects in the arena (the constructor chain builds the agent graph around them).
u32 ult_fighter_kind(World *w, Entity *e);
static s32 sit_to_lua(Situation s);

static void ctx_setup(UltVm *vm, LuaCtx *c)
{
    a64_reset_arena(vm);
    vm->user = c;
    c->nls = 0;
    c->boma = a64_alloc(vm, 0x200 * (1 + LUA_NBOMA));
    c->enh = a64_alloc(vm, 16u * ULT_KE_COUNT);
    c->bobj = a64_alloc(vm, 0x100);
    c->lstate = a64_alloc(vm, 0x100);
}

// A runtime call's: the template (the agent graph the constructor built) copied back over the arena, so every call starts from the
// same bytes and nothing carries over but the entity's pod.
static void ctx_runtime(UltVm *vm, LuaCtx *c, LuaFighter *f)
{
    a64_undo_image(vm);
    vm->image_undo = true;
    // (the arena differs from the template only in the pages written since it was last laid over it: those are put back; else all of it)
    u8 *ar = vm->reg[A64_R_ARENA].mem;
    if (vm->tmpl_on == f->tmpl && f->tmpl_size <= (u32)A64_DIRTY_WORDS * 64u << A64_DIRTY_PAGE_SHIFT) {
        for (u32 wi = 0; wi < A64_DIRTY_WORDS; wi++)
            for (u64 bits = vm->dirty[wi]; bits; bits &= bits - 1) {
                const u32 o = (wi * 64u + (u32)__builtin_ctzll(bits)) << A64_DIRTY_PAGE_SHIFT;
                if (o >= f->tmpl_size) continue;
                const u32 len = f->tmpl_size - o < (1u << A64_DIRTY_PAGE_SHIFT) ? f->tmpl_size - o : (1u << A64_DIRTY_PAGE_SHIFT);
                memcpy(ar + o, f->tmpl + o, len);
            }
    } else
        memcpy(ar, f->tmpl, f->tmpl_size);
    memset(vm->dirty, 0, sizeof vm->dirty);
    vm->tmpl_on = f->tmpl;
    vm->track_top = f->tmpl_size;
    vm->arena_top = f->tmpl_size;
    vm->user = c;
    c->nls = 0;
    c->agent = f->t_agent;
    c->boma = f->t_boma;
    c->enh = f->t_enh;
    c->bobj = f->t_bobj;
    c->lstate = f->t_lstate;
    c->gtobj = f->t_gt;
}

// An entry of the template's copy of a table (the table object and its entries are at arena addresses in the saved image).
static bool tmpl_entry(const LuaFighter *f, u64 tobj, u32 ktype, u64 key, UltLuaVal *out)
{
    u64 base = A64_BASE(A64_R_ARENA);
    if (tobj < base || tobj - base + 24 > f->tmpl_size) return false;
    const u8 *t = f->tmpl + (tobj - base);
    u32 n;
    u64 ents;
    memcpy(&n, t + 4, 4);
    memcpy(&ents, t + 16, 8);
    if (ents < base || ents - base + (u64)n * sizeof(GEnt) > f->tmpl_size) return false;
    for (u32 i = 0; i < n; i++) {
        GEnt e;
        memcpy(&e, f->tmpl + (ents - base) + (u64)i * sizeof e, sizeof e);
        if (e.ktype == ktype && e.key == key) {
            *out = e.v;
            return true;
        }
    }
    return false;
}

// tmpl_entry with a hint: a table only grows (tab_slot appends; nothing removes or reorders an entry), and each call starts from the template's
// copy, so the runtime table's entry i is the template's entry i when i is inside it. With the template's keys all distinct (uniq), a match there
// is the entry the scan would find; anything else is the scan.
static bool tmpl_entry_at(const LuaFighter *f, u64 tobj, bool uniq, u32 hint, u32 ktype, u64 key, UltLuaVal *out)
{
    if (uniq) {
        const u64 base = A64_BASE(A64_R_ARENA);
        if (tobj >= base && tobj - base + 24 <= f->tmpl_size) {
            const u8 *t = f->tmpl + (tobj - base);
            u32 n;
            u64 ents;
            memcpy(&n, t + 4, 4);
            memcpy(&ents, t + 16, 8);
            if (hint < n && ents >= base && ents - base + (u64)n * sizeof(GEnt) <= f->tmpl_size) {
                GEnt e;
                memcpy(&e, f->tmpl + (ents - base) + (u64)hint * sizeof e, sizeof e);
                if (e.ktype == ktype && e.key == key) {
                    *out = e.v;
                    return true;
                }
            }
        }
    }
    return tmpl_entry(f, tobj, ktype, key, out);
}
// Whether the template's copy of a table holds each (key type, key) once (checked once, at the agent's load).
static bool tmpl_uniq(const LuaFighter *f, u64 tobj)
{
    const u64 base = A64_BASE(A64_R_ARENA);
    if (tobj < base || tobj - base + 24 > f->tmpl_size) return false;
    const u8 *t = f->tmpl + (tobj - base);
    u32 n;
    u64 ents;
    memcpy(&n, t + 4, 4);
    memcpy(&ents, t + 16, 8);
    if (ents < base || ents - base + (u64)n * sizeof(GEnt) > f->tmpl_size) return false;
    const GEnt *g = (const GEnt *)(const void *)(f->tmpl + (ents - base));
    for (u32 i = 0; i < n; i++)
        for (u32 j = 0; j < i; j++) {
            GEnt a, b;
            memcpy(&a, &g[i], sizeof a);
            memcpy(&b, &g[j], sizeof b);
            if (a.ktype == b.ktype && a.key == b.key) return false;
        }
    return true;
}

// keys the engine owns (refreshed each call from its state): the global table's
static bool engine_key(int mem, u64 key)
{
    return mem == 0 && (key == 2 || key == 4 || key == 5 || key == 9 || key == 0xa || key == 0xb || key == 0xe || (key >= 0x16 && key <= 0x17) ||
                        (key >= 0x1a && key <= 0x23));
}
// (a pointer into the fake bomas is stable: the template holds them at the same addresses every call; Isabelle's REEL keeps the rod's accessor in its agent, claim ult.shizue.rod-object)
static bool plain(const LuaCtx *c, UltLuaVal v) { return v.type != L2C_TABLE && v.type != L2C_FUNC && v.type != L2C_STR && !(v.type == L2C_PTR && (v.raw >> A64_REGION_SHIFT) == A64_R_ARENA && !(c->boma && v.raw >= c->boma && v.raw < c->boma + 0x200 * (1 + LUA_NBOMA))); }

// The changes a call made to the agent graph, as the pod keeps them: scalar entries of its tables and scalar members that differ from
// the template. Returns how many changes didn't fit or weren't scalars (nested tables, strings).
static int delta_collect(UltVm *vm, LuaCtx *c, UltLuaPod *pod)
{
    LuaFighter *f = c->f;
    int lost = 0;
    pod->nkv = 0;
    for (int ti = 0; ti < f->ntabs; ti++) {
        u64 tobj = f->tabs[ti].tobj;
        if (a64_rd32(vm, tobj) != TAB_MAGIC) continue;
        u32 n = a64_rd32(vm, tobj + 4);
        u64 ents = a64_rd64(vm, tobj + 16);
        for (u32 i = 0; i < n; i++) {
            GEnt e;
            a64_rd(vm, ents + (u64)i * sizeof e, &e, sizeof e);
            if (engine_key(ti, e.key) && e.ktype == L2C_INT) continue;
            UltLuaVal tv = { 0, 0, 0 };
            bool have = tmpl_entry_at(f, tobj, f->tabs[ti].uniq, i, e.ktype, e.key, &tv);
            if (have && tv.type == e.v.type && tv.raw == e.v.raw) continue;
            if (!have && e.v.type == L2C_VOID) continue;
            if (!plain(c, e.v)) { if (e.v.type != L2C_TABLE || !have) lost++; continue; }
            if (pod->nkv >= ULT_LUA_KV) { lost++; continue; }
            pod->kv[pod->nkv++] = (UltLuaKV){ e.key, e.v, (u8)ti, (u8)e.ktype, { 0 } };
        }
    }
    // scalar members (L2CValues in the agent that aren't tables)
    for (u32 off = 0xc8; off < 0x228; off += 16) {
        UltLuaVal cur = rdv(vm, c->agent + off), was;
        memcpy(&was, f->tmpl + (c->agent + off - A64_BASE(A64_R_ARENA)), 16);
        if (cur.type == L2C_TABLE || (cur.type == was.type && cur.raw == was.raw)) continue;
        if (!plain(c, cur)) { lost++; continue; }
        if (pod->nkv >= ULT_LUA_KV) { lost++; continue; }
        pod->kv[pod->nkv++] = (UltLuaKV){ off, cur, 0xFE, 0, { 0 } };
    }
    return lost;
}

static void delta_apply(UltVm *vm, LuaCtx *c, const UltLuaPod *pod)
{
    for (int i = 0; i < pod->nkv; i++) {
        const UltLuaKV *k = &pod->kv[i];
        if (k->mem == 0xFE) {
            a64_wr(vm, c->agent + k->key, &k->v, 16);
        } else if (k->mem < c->f->ntabs) {
            u64 s = tab_slot(vm, c->f->tabs[k->mem].tobj, k->ktype, k->key, true);
            if (s) a64_wr(vm, s, &k->v, 16);
        }
    }
}

// The engine's values in the global table, written over the template's each call.
static s32 g_exit_next = -1;   // the status an end function's change leads to (global key STATUS_KIND while it runs)
static int g_exec_line;        // the call is a status's own exec line: its STATUS_FRAME is the one before this tick's count (claim ult.lua.exec-status-frame)
s32 ult_lua_exit_next(void) { return g_exit_next; }   // (-1 outside an end / exit line)
static void sync_keys(UltVm *vm, LuaCtx *c, World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    struct { u64 key; UltLuaVal v; } kv[] = {
        { 2, { L2C_INT, 0, (u64)ult_fighter_kind(w, e) } },                               // FIGHTER_KIND (sv_system::battle_object_kind)
        { 3, { L2C_INT, 0, (u64)LUA_OBJID(entity_index(w, e)) } },                        // OBJECT_ID (sv_battle_object::kind(G.OBJECT_ID): the Ice Climbers' rebirth and flip code asks which of the two it is; claim ult.popo.rebirth-diff)
        { 4, { L2C_PTR, 0, c->bobj } },                                                   // the battle object
        { 5, { L2C_PTR, 0, c->boma } },                                                   // the module accessor
        { 0x16, { L2C_INT, 0, (u64)(s64)sit_to_lua(e->situation) } },                    // SITUATION_KIND
        { 0x17, { L2C_INT, 0, (u64)(s64)sit_to_lua((Situation)x->prev_sit) } },          // PREV_SITUATION_KIND
        // the keys sys_line_system_control_fighter fills from the modules each frame (read from its writer: claim ult.lua.global-keys)
        { 0x1a, { L2C_NUM, 0, raw_f(x->pad.stick[0]) } },                                 // STICK_X (ControlModule::get_stick_x)
        { 0x1b, { L2C_NUM, 0, raw_f(x->pad.stick[1]) } },                                 // STICK_Y
        { 0x1c, { L2C_INT, 0, x->pad.flick[0] } },                                        // FLICK_X (get_flick_x)
        { 0x1d, { L2C_INT, 0, x->pad.flick[1] } },                                        // FLICK_Y
        { 0x1e, { L2C_INT, 0, (u64)(s64)x->pad.flick_dir[1] } },                          // FLICK_Y_DIR
        { 0x1f, { L2C_INT, 0, ult_lua_pad_flags(e) } },                                   // PAD_FLAG (get_pad_flag)
        { 0x20, { L2C_INT, 0, ult_cmd_cat(w, e, 0) } },                                   // CMD_CAT1 (get_command_flag_cat)
        { 0x21, { L2C_INT, 0, ult_cmd_cat(w, e, 1) } },                                   // CMD_CAT2
        { 0x22, { L2C_INT, 0, ult_cmd_cat(w, e, 2) } },                                   // CMD_CAT3
        { 0x23, { L2C_INT, 0, ult_cmd_cat(w, e, 3) } },                                   // CMD_CAT4
        { 0xb, { L2C_INT, 0, (u64)(s64)(g_exit_next >= 0 ? g_exit_next : x->status) } },  // STATUS_KIND (the status being changed to while the old one's end runs)
        { 0xe, { L2C_INT, 0, g_exec_line && x->status_frame > 0 ? x->status_frame - 1 : x->status_frame } },   // STATUS_FRAME
        { 9, { L2C_INT, 0, (u64)(s64)x->status } },                                       // STATUS_KIND_INTERRUPT: the status being run
        { 0xa, { L2C_INT, 0, (u64)(s64)x->prev_status } },                                // PREV_STATUS_KIND
    };
    for (size_t i = 0; i < sizeof kv / sizeof kv[0]; i++) {
        u64 s = tab_slot(vm, c->gtobj, L2C_INT, kv[i].key, true);
        if (s) a64_wr(vm, s, &kv[i].v, 16);
    }
}

// The weapon agent's global table: the same engine-owned keys as the fighter's (a subset: the weapon has no pad), refreshed each call from the article.
static void sync_keys_wpn(UltVm *vm, LuaCtx *c, World *w, Entity *e)
{
    (void)w;
    const UltArticle *a = ult_cart(e);
    struct { u64 key; UltLuaVal v; } kv[] = {
        { 4, { L2C_PTR, 0, c->bobj } },                                                   // the battle object
        { 5, { L2C_PTR, 0, c->boma } },                                                   // the module accessor
        { 0x16, { L2C_INT, 0, (u64)(s64)sit_to_lua(e->situation) } },                    // SITUATION_KIND
        { 0x17, { L2C_INT, 0, (u64)(s64)sit_to_lua(a->prev_sit) } },                     // PREV_SITUATION_KIND
        { 0xb, { L2C_INT, 0, (u64)(s64)(g_exit_next >= 0 ? g_exit_next : a->status) } }, // STATUS_KIND
        { 0xe, { L2C_INT, 0, (u64)a->status_frame } },                                    // STATUS_FRAME
        { 9, { L2C_INT, 0, (u64)(s64)a->status } },                                       // STATUS_KIND_INTERRUPT
        { 0xa, { L2C_INT, 0, (u64)(s64)a->prev_status } },                                // PREV_STATUS_KIND
    };
    for (size_t i = 0; i < sizeof kv / sizeof kv[0]; i++) {
        u64 s = tab_slot(vm, c->gtobj, L2C_INT, kv[i].key, true);
        if (s) a64_wr(vm, s, &kv[i].v, 16);
    }
}

// A fighter's agent (module == agent), or a weapon's: the fighter's module also holds the weapons' agents, which its create_agent_fighter_status_script_<fighter>
// makes by the agent name's hash ("wario_wariobike"), and registers their statuses the same way (the lifter's `wario_wariobike` blocks).
static LuaFighter *agent_load(const char *name, const char *aname)
{
    if (!consts_load()) return NULL;
    LuaFighter *f = calloc(1, sizeof *f);
    snprintf(f->name, sizeof f->name, "%s", aname);
    snprintf(f->module, sizeof f->module, "%s", name);
    f->weapon = strcmp(name, aname) != 0;
    f->vm = a64_new();
    UltVm *vm = f->vm;
    vm->find_native = find_native;
    vm->find_data = find_data;
    vm->resolver_user = f;
    f->data_nil = a64_data_alloc(vm, 16);
    f->data_consts = a64_data_alloc(vm, (u32)g_c.nidx * 4u);
    memcpy(vm->reg[A64_R_DATA].mem + (f->data_consts & (A64_REGION_SIZE - 1)), g_c.table, (u32)g_c.nidx * 4u);   // (the data region is read-only to the guest)
    char err[200], file[80];
    // lua2cpp_common: loaded once per kind of agent (a weapon's VM binds some natives of its own, find_native) and laid into the
    // others (a64_mod0_apply): the same bytes, without its relocations each time. ULT_LUA_CLONE_CHECK=1 loads it every time
    // and compares (aborts on a difference).
    static A64Mod0Snap *common_snap[2];
    static int clone_check = -1;
    if (clone_check < 0) clone_check = getenv("ULT_LUA_CLONE_CHECK") && atoi(getenv("ULT_LUA_CLONE_CHECK")) > 0;
    A64Mod0Snap **cs0 = &common_snap[f->weapon ? 1 : 0];
    if (*cs0 && !clone_check) {
        if (!a64_mod0_apply(vm, *cs0)) {
            snprintf(err, sizeof err, "lua2cpp_common.nro: the loaded copy didn't apply");
            goto fail;
        }
    } else {
        if (!load_nro(vm, 0, "lua2cpp_common.nro", err, sizeof err)) goto fail;
        if (!*cs0) *cs0 = a64_mod0_take(vm);
        else {
            const char *d = a64_mod0_differs(vm, *cs0);
            if (d) {
                fprintf(stderr, "ult_lua: ULT_LUA_CLONE_CHECK: %s's lua2cpp_common differs from the kept copy in %s\n", aname, d);
                abort();
            }
        }
    }
    snprintf(file, sizeof file, "lua2cpp_%s.nro", name);
    if (!load_nro(vm, 1, file, err, sizeof err)) goto fail;
    // lua2cpp_common defines const_value_table__ (its set-up fills it from the game's lua constants through main): fill it here
    for (int i = 0; i < vm->mod[0].ndefined; i++)
        if (strstr(vm->mod[0].defined[i].name, "const_value_table__")) {
            const A64Sym *cs0 = &vm->mod[0].defined[i];
            u64 off = cs0->addr & (A64_REGION_SIZE - 1);
            if (off + (u64)g_c.nidx * 4 <= vm->mod[0].img_size) memcpy(vm->mod[0].img + off, g_c.table, (size_t)g_c.nidx * 4);
            break;
        }
    // the set-up: create_agent_fighter_status_script_<name>(hash40(name), 0, boma, L), then the agent's status
    // initialiser (vtable slot 9): it registers the status table through sv_set_status_func
    char sym[96];
    snprintf(sym, sizeof sym, "_ZN7lua2cpp40create_agent_fighter_status_script_%sEN3phx6Hash40EPN3app12BattleObjectEPNS3_26BattleObjectModuleAccessorEP9lua_State", name);
    // (the exported name is found by its prefix: the length digits depend on the fighter's name)
    const A64Sym *cs = NULL;
    const A64Mod *m = &vm->mod[1];
    char want[64];
    snprintf(want, sizeof want, "create_agent_fighter_status_script_%s", name);
    for (int i = 0; i < m->ndefined && !cs; i++)
        if (strstr(m->defined[i].name, want)) cs = &m->defined[i];
    if (!cs) {
        snprintf(err, sizeof err, "no %s in the module", want);
        goto fail;
    }
    LuaCtx c = { 0 };
    c.f = f;
    c.setup = true;
    LuaCtx *saved = vm->user;
    (void)saved;
    ctx_setup(vm, &c);
    UltLuaPod pod = { 0 };
    c.pod = &pod;
    vm->soft_missing = true;
    vm->image_writable = true;
    vm->on_missing = on_missing;
    vm->native_hook = boma_hook;
    u64 args[4] = { ult_hash40(aname), 0, c.boma, c.lstate };
    if (a64_call(vm, cs->addr, args, 4, 0) || !vm->x[0]) {
        snprintf(err, sizeof err, "set-up (create agent): %s (pc 0x%llx)", vm->fault ? vm->fault : "returned null", (unsigned long long)vm->fault_pc);
        goto fail;
    }
    u64 agent = vm->x[0];
    a64_wr64(vm, agent + 8, c.lstate);   // (the constructor chain sets the rest; the global table at +0xc8 is its own)
    a64_wr64(vm, agent + 0x40, c.boma);
    u64 vt = a64_rd64(vm, agent);
    u64 fn = vt ? a64_rd64(vm, vt + 9 * 8) : 0;
    if (!fn) {
        snprintf(err, sizeof err, "set-up: the agent has no vtable slot 9 (vtable 0x%llx)", (unsigned long long)vt);
        goto fail;
    }
    // the status initialiser registers some statuses by the agent's FIGHTER_KIND (global key 2: a module shared by two kinds, Wolf's Fire Wolf end
    // is registered for FIGHTER_KIND_WOLF only): the module's own fighter, as the game's agent has it from its construction
    if (!f->weapon) {
        UltLuaVal gtv = rdv(vm, agent + 0xc8);
        char kn[80];
        snprintf(kn, sizeof kn, "FIGHTER_KIND_%s", name);
        for (char *q = kn; *q; q++) *q = (char)toupper((unsigned char)*q);
        bool kok = false;
        u32 kv = ult_lua_cval(kn, &kok);
        u64 ks = gtv.type == L2C_TABLE && kok ? tab_slot(vm, gtv.raw, L2C_INT, 2, true) : 0;
        if (ks) {
            UltLuaVal kvv = { L2C_INT, 0, kv };
            a64_wr(vm, ks, &kvv, 16);
        }
    }
    u64 a2[1] = { agent };
    if (a64_call(vm, fn, a2, 1, a64_alloc(vm, 16))) {
        snprintf(err, sizeof err, "set-up (status initialiser): %s (pc 0x%llx, lr 0x%llx)", vm->fault ? vm->fault : "?", (unsigned long long)vm->fault_pc, (unsigned long long)vm->fault_lr);
        goto fail;
    }
    if (!f->weapon && sm_mii_class(name) >= 0) {
        // the customize registration (global key 61), once per (slot, variant) with the two instance ints it reads: ref: lua2cpp_miifighter
        // create_agent_fighter_status_script's key-61 function (read by its disassembly: it tests ORG against FIGHTER_STATUS_KIND_SPECIAL_{N,S,HI,LW}
        // and TO against FIGHTER_WAZA_CUSTOMIZE_TO_SPECIAL_<slot>_{1,2,3}, and registers the replacement pre/main/end of the base status)
        UltLuaVal gtv = rdv(vm, agent + 0xc8);
        u64 slot61 = gtv.type == L2C_TABLE ? tab_slot(vm, gtv.raw, L2C_INT, 61, false) : 0;
        UltLuaVal fv = slot61 ? rdv(vm, slot61) : (UltLuaVal){ 0 };
        bool ok1 = false, ok2 = false;
        g_mii.org_id = ult_lua_cval("FIGHTER_INSTANCE_WORK_ID_INT_WAZA_CUSTOMIZE_ORG", &ok1);
        g_mii.to_id = ult_lua_cval("FIGHTER_INSTANCE_WORK_ID_INT_WAZA_CUSTOMIZE_TO", &ok2);
        if (fv.raw && ok1 && ok2) {
            static const char *const kSl[4] = { "N", "S", "HI", "LW" };
            bool all = true;
            for (int sl = 0; sl < 4; sl++)
                for (int k = 0; k < 3; k++) {
                    char cn[80];
                    bool o3 = false, o4 = false;
                    snprintf(cn, sizeof cn, "FIGHTER_STATUS_KIND_SPECIAL_%s", kSl[sl]);
                    g_mii.org = ult_lua_cval(cn, &o3);
                    snprintf(cn, sizeof cn, "FIGHTER_WAZA_CUSTOMIZE_TO_SPECIAL_%s_%d", kSl[sl], k + 1);
                    g_mii.to = ult_lua_cval(cn, &o4);
                    if (!o3 || !o4) { all = false; continue; }
                    g_mii.slot = sl;
                    g_mii.variant = k;
                    g_mii.on = true;
                    u64 a4[1] = { agent };
                    int r = a64_call(vm, (u32)fv.raw, a4, 1, a64_alloc(vm, 16));
                    g_mii.on = false;
                    if (r) { all = false; fprintf(stderr, "ult_lua: %s: customize registration %s_%d: %s\n", name, kSl[sl], k + 1, vm->fault ? vm->fault : "?"); vm->fault = NULL; }
                }
            f->mii_ok = all;
        }
    }
    vm->soft_missing = false;
    vm->image_writable = false;
    // the template: the arena as the set-up left it (the agent object and everything it points to), and the agent's tables
    f->tmpl_size = vm->arena_top;
    f->tmpl = malloc(f->tmpl_size);
    memcpy(f->tmpl, vm->reg[A64_R_ARENA].mem, f->tmpl_size);
    f->t_agent = agent;
    f->t_boma = c.boma;
    f->t_enh = c.enh;
    f->t_bobj = c.bobj;
    f->t_lstate = c.lstate;
    for (u32 off = 0xc8; off < 0x2a8 && f->ntabs < 24; off += 16) {
        UltLuaVal mv = rdv(vm, agent + off);
        if (mv.type == L2C_TABLE && a64_rd32(vm, mv.raw) == TAB_MAGIC) {
            f->tabs[f->ntabs].off = off;
            f->tabs[f->ntabs].tobj = mv.raw;
            f->ntabs++;
        }
    }
    // the tables those tables hold (one level): their scalar entries are kept as well. Game & Watch's Judge writes its shuffled panel order into
    // agent+0x238[0xb34fc72d1][1 .. 9] in the side special's init and reads it in the main's loop; lost between the calls, the loop indexed with nil and
    // faulted every tick, the status never ended (fuzzer softlock SPECIAL_S, PB-FZ-C). Appended after the members, so a full pod drops these first.
    for (int ti = 0, nmem = f->ntabs; ti < nmem && f->ntabs < 24; ti++) {
        u64 tobj = f->tabs[ti].tobj;
        u32 n = a64_rd32(vm, tobj + 4);
        u64 ents = a64_rd64(vm, tobj + 16);
        for (u32 i = 0; i < n && f->ntabs < 24; i++) {
            GEnt e;
            a64_rd(vm, ents + (u64)i * sizeof e, &e, sizeof e);
            if (e.v.type != L2C_TABLE || a64_rd32(vm, e.v.raw) != TAB_MAGIC) continue;
            bool dup = false;
            for (int k = 0; k < f->ntabs && !dup; k++) dup = f->tabs[k].tobj == e.v.raw;
            if (dup) continue;
            f->tabs[f->ntabs].off = 0;
            f->tabs[f->ntabs].tobj = e.v.raw;
            f->ntabs++;
        }
    }
    for (int ti = 0; ti < f->ntabs; ti++) f->tabs[ti].uniq = tmpl_uniq(f, f->tabs[ti].tobj);
    if (!f->ntabs || f->tabs[0].off != 0xc8) {
        snprintf(err, sizeof err, "set-up: the agent has no global table at +0xc8");
        goto fail;
    }
    f->t_gt = f->tabs[0].tobj;
    for (int i = 0; i < vm->nstub; i++) vm->stub[i].calls = 0;   // (statistics start at the first runtime call)
    vm->nstub_hit = 0;
    vm->nwatch = stats_on() ? 3 : 0;   // layout probe (with the statistics only: it costs every load and store): which fields of the agent, the module accessor and the battle object the status code touches itself
    vm->watch[0].lo = f->t_agent;  vm->watch[0].hi = f->t_agent + 0x300;
    vm->watch[1].lo = f->t_boma;   vm->watch[1].hi = f->t_boma + 0x200;
    vm->watch[2].lo = f->t_bobj;   vm->watch[2].hi = f->t_bobj + 0x100;
    for (int i = 0; i < vm->mod[0].ndefined; i++)
        if (strstr(vm->mod[0].defined[i].name, "sys_line_status_system_controlEv")) f->sys_status = (u32)vm->mod[0].defined[i].addr;
    f->ok = true;
    (void)sym;
    return f;
fail:
    fprintf(stderr, "ult_lua: %s: %s\n", name, err);
    snprintf(f->errbuf, sizeof f->errbuf, "%s", err);
    for (int i = 0; i < vm->fault_nbt; i++) fprintf(stderr, "  from 0x%llx\n", (unsigned long long)vm->fault_bt[i]);
    f->ok = false;
    return f;
}

static u64 g_load_ns, g_tmpl_bytes, g_image_bytes;

// lua_of's cache of fighters by name (cleared of an agent that is unloaded)
static struct { char name[48]; LuaFighter *f; } g_of_cache[8];
static int g_of_next;

static void agent_free(LuaFighter *f)
{
    if (f->vm) free(f->vm->by_addr);
    a64_free(f->vm);
    free(f->tmpl);
    free(f->fh);
    free(f);
}

// Make room for one more agent: unload the least recently used one no call is running (busy), clearing lua_of's entries for it.
static void agent_evict(void)
{
    int lru = -1;
    for (int i = 0; i < g_nfighters; i++)
        if (!g_fighters[i]->busy && (lru < 0 || g_fighters[i]->used < g_fighters[lru]->used)) lru = i;
    if (lru < 0) return;
    LuaFighter *f = g_fighters[lru];
    for (int i = 0; i < 8; i++)
        if (g_of_cache[i].f == f) g_of_cache[i].name[0] = 0, g_of_cache[i].f = NULL;
    memmove(&g_fighters[lru], &g_fighters[lru + 1], (size_t)(g_nfighters - lru - 1) * sizeof *g_fighters);
    g_nfighters--;
    agent_free(f);
}

static LuaFighter *find_agent(const char *module, const char *agent)
{
    for (int i = 0; i < g_nfighters; i++)
        if (!strcmp(g_fighters[i]->name, agent)) {
            g_fighters[i]->used = ++g_agent_clock;
            return g_fighters[i];
        }
    while (g_nfighters >= ULT_LUA_KEEP) {
        const int n = g_nfighters;
        agent_evict();
        if (g_nfighters == n) break;   // (every agent busy: grow past the budget)
    }
    if (g_nfighters >= g_cfighters) {
        const int c = g_cfighters ? g_cfighters * 2 : ULT_LUA_KEEP;
        LuaFighter **nf = realloc(g_fighters, (size_t)c * sizeof *nf);
        if (!nf) return NULL;
        g_fighters = nf, g_cfighters = c;
    }
    u64 t0 = now_ns();
    LuaFighter *f = agent_load(module, agent);
    g_load_ns += now_ns() - t0;
    if (!f) return NULL;
    if (f->ok) {
        g_tmpl_bytes += f->tmpl_size;
        g_image_bytes += (u64)f->vm->mod[0].img_size + f->vm->mod[1].img_size;
    }
    f->used = ++g_agent_clock;
    g_fighters[g_nfighters++] = f;
    return f;
}
static LuaFighter *find_fighter(const char *name) { return find_agent(name, name); }

// --- running a status function ---------------------------------------------------------------------------------------

// ULT_LUA unset (the app): every fighter's module runs its statuses, except the fighters listed here, which stay the hand port's (claim ult.lua.default-on). Steve (pickel):
// his hand port is not a status port but an overlay on the common ones (a swing over the Wait / Walk / Jump of mining, ult_pickel_restrict / ult_pickel_attack_start in the
// action groups) and the interpreted common statuses do not call it: frontend_pickel (craft, minecart, elytra, TNT, anvil, the sword, fire and rod tools) fails with
// them. An explicit ULT_LUA=pickel / all (tools/suite.sh's sp_pickel_*, the interpreter's own tests) still runs him interpreted.
static const char *const kHandOnlyByDefault[] = { "pickel", NULL };

// Steve with ULT_LUA unset (what the game plays): his hand port stays the movement and attack statuses' overlay, but the statuses it does not keep (ult_pickel_hand_keeps: plain mining
// 0x1EE .. 0x1F0 and SPECIAL_N's pre, the side special and the cart's rider, the cart weapon) run on the interpreter, as in the suite's route where they equal the game (sp_pickel_ground
// 0 of 535 ticks, sp_pickel_mine 0 of 815); the common statuses stay native (claim ult.pickel.default-scope)
static bool pickel_default(const char *name) { return !strcmp(name, "pickel") && !sm_dev_env(SM_DEV_ULT_LUA); }
// Steve's damage, tumble, tech and down statuses (DAMAGE .. the lying and get-up ones) run the interpreter in play: his hand port is an overlay on Wait / Walk / Jump and has no tumble landing or
// DI of its own (claim ult.pickel.blast-self-early)
// The grab's release (CATCH_CUT 0x3E: the held fighter broke free) too: the hand port has the grab but no code for its release, so Steve stood in it for good (fuzzer
// softlock CATCH_CUT, PB-FZ-C). The landing out of a light flinch (LANDING_DAMAGE_LIGHT 0x1A) likewise: the hand port has no code for it and Steve stood in it for good (fuzzer frozen 26, PB-FUZZ-FIX)
static bool pickel_damage_scope(s32 status) { return (status >= UST_DAMAGE && status <= 0x5F) || status == UST_CATCH_CUT || status == 0x80 || status == 0x1A; }   // (and MISS_FOOT 0x80, pushed off a ledge by a hit's slide)

// ULT_LUA=off (or 0, none) is the old hand ports alone; ULT_LUA=<fighters or all> selects, as before.
static bool env_selected(const char *name)
{
    static bool tried, explicit_list;
    static char list[256];
    if (!tried) {
        tried = true;
        const char *e = sm_dev_env(SM_DEV_ULT_LUA);
        explicit_list = e != NULL;
        if (!e) e = "all";
        if (strcmp(e, "off") && strcmp(e, "0") && strcmp(e, "none")) snprintf(list, sizeof list, ",%s,", e);
    }
    if (!list[0]) return false;
    if (!explicit_list)
        for (int i = 0; kHandOnlyByDefault[i]; i++)
            if (!strcmp(name, kHandOnlyByDefault[i])) return false;
    if (strstr(list, ",all,")) return true;
    char key[40];
    snprintf(key, sizeof key, ",%s,", name);
    return strstr(list, key) != NULL;
}

// Fighters whose own special statuses ULT_LUA_SPECIALS (a list of fighter names, or "all") puts in scope: SPECIAL_N / S / HI / LW (0x1DC..0x1DF) and the
// fighter's own statuses (0x1E0 and on), whatever the module registers. Opt-in: no trace has checked them (claim ult.lua.specials-unverified).
static bool specials_selected(const char *fighter)
{
    static const char *list;
    static bool init;
    if (!init) {
        init = true;
        list = sm_dev_env(SM_DEV_ULT_LUA_SPECIALS);
        if (!list) list = "all";   // (on by default, see env_selected; ULT_LUA_SPECIALS=off for none)
    }
    if (!strcmp(list, "off") || !strcmp(list, "0") || !strcmp(list, "none")) return false;
    if (!strcmp(list, "all")) return true;
    size_t n = strlen(fighter);
    for (const char *p = list; *p;) {
        const char *q = strchr(p, ',');
        size_t len = q ? (size_t)(q - p) : strlen(p);
        if (len == n && !strncmp(p, fighter, n)) return true;
        if (!q) break;
        p = q + 1;
    }
    return false;
}

// The pilot's scope: the statuses of Fox's blaster and reflector (and Wolf's, the same code), and with ULT_LUA_SPECIALS a fighter's whole set.
static bool pilot_scope(const char *fighter, s32 status)
{
    if (!strcmp(fighter, "fox") || !strcmp(fighter, "wolf"))   // (Wolf's blaster and reflector share Fox's status ids)
        return status == UST_SPECIAL_N || status == UST_SPECIAL_LW || status == UST_FOX_SPECIAL_LW_LOOP ||
               status == UST_FOX_SPECIAL_LW_HIT || status == UST_FOX_SPECIAL_LW_END || (specials_selected(fighter) && status >= UST_SPECIAL_N && status < LUA_MAXST);
    return specials_selected(fighter) && status >= UST_SPECIAL_N && status < LUA_MAXST;
}

// The common statuses run from lua2cpp_common: the list the engine has verified against the hand port's traces (FIGHTER_STATUS_KIND_
// names without the prefix, or numbers).
static u8 g_common[LUA_MAXST];
static bool g_common_init;
static const char *const kVerifiedCommon[] = {
    "WAIT", "WALK", "TURN", "DASH", "TURN_DASH", "RUN", "TURN_RUN", "TURN_RUN_BRAKE", "RUN_BRAKE", "JUMP_SQUAT", "JUMP", "JUMP_AERIAL", "FALL", "FALL_AERIAL", "LANDING",
    "LANDING_LIGHT", "SQUAT", "SQUAT_WAIT", "SQUAT_RV", "SQUAT_F", "SQUAT_B",   /* (the crawl: PB-NOTES2-A, claim ult.squat.crawl) */
    "PASS", "OTTOTTO", "OTTOTTO_WAIT", "GUARD_ON", "GUARD", "GUARD_OFF", "ESCAPE",
    "ESCAPE_F", "ESCAPE_B", "ESCAPE_AIR", "CLIFF_CATCH_MOVE", "CLIFF_CATCH", "CLIFF_WAIT", "CLIFF_ATTACK", "CLIFF_CLIMB", "CLIFF_ESCAPE", "CLIFF_JUMP1",
    "CLIFF_JUMP2", "CLIFF_ROBBED", "DEAD", "STANDBY", "REBIRTH", "ENTRY", "DEMO", "ATTACK_S4_START", "ATTACK_S4", "DAMAGE", "DAMAGE_AIR", "DAMAGE_FLY", "DAMAGE_FALL", "GUARD_DAMAGE", "ATTACK",
    // phase 5: the rest of the attack statuses
    "ATTACK_100", "ATTACK_S3", "ATTACK_HI3", "ATTACK_LW3", "ATTACK_DASH", "ATTACK_AIR", "LANDING_ATTACK_AIR", "ATTACK_S4_HOLD", "ATTACK_HI4_START", "ATTACK_HI4_HOLD",
    "ATTACK_HI4", "ATTACK_LW4_START", "ATTACK_LW4_HOLD", "ATTACK_LW4",
    // the grabber's side (the held fighter's CAPTURE_* / THROWN stay the engine's: the link and the constraint are its own)
    "CATCH", "CATCH_PULL", "CATCH_DASH", "CATCH_DASH_PULL", "CATCH_TURN", "CATCH_WAIT", "CATCH_ATTACK", "CATCH_CUT", "THROW",
    // the tumble's landing and the lying statuses (no trace reaches them: claims ult.damage.* unverified)
    "DAMAGE_FLY_ROLL", "DAMAGE_FLY_METEOR", "DAMAGE_FLY_REFLECT_LR", "DAMAGE_FLY_REFLECT_U", "DAMAGE_FLY_REFLECT_D", "DOWN", "DOWN_SPOT", "DOWN_CONTINUE",
    "DOWN_WAIT", "DOWN_WAIT_CONTINUE", "DOWN_STAND", "DOWN_STAND_FB", "DOWN_STAND_ATTACK", "DOWN_DAMAGE", "DOWN_REFLECT_LR", "PASSIVE", "PASSIVE_FB",
    "PASSIVE_WALL", "PASSIVE_WALL_JUMP", "PASSIVE_CEIL", "LANDING_DAMAGE_LIGHT",
    // wave 23a (status_interpreter.md 39a): the victim statuses of the special catches (ult_catch_special.c)
    "CATCHED_GANON", "CATCHED_AIR_GANON", "CATCHED_AIR_FALL_GANON", "CATCHED_AIR_END_GANON", "CATCHED_CUT_GANON",
    "CLUNG_GANON", "CLUNG_CAPTAIN", "CLUNG_DIDDY", "CLUNG_DAMAGE_DIDDY", "CLUNG_THROWN_BLANK_DIDDY", "KOOPA_DIVED", "DEMON_DIVED", "CATCHED_RIDLEY", "DRAGGED_RIDLEY", "STABBED_RIDLEY",
    "STABBED_DAMAGE",   // (PB-OPEN-F: Skewer's release, the common crumple; ult.ridley.skewer-release)
    "SHOULDERED_DONKEY_START", "SHOULDERED_DONKEY", "SHOULDERED_DONKEY_THROWN",
    "SWALLOWED", "SWALLOWED_DRINK", "SWALLOWED_CAPTURE", "SWALLOWED_THROWN_STAR", "SWALLOWED_THROWN", "SWALLOWED_CANCEL", "BURY", "BURY_WAIT", "BURY_JUMP",
    // wave 28a (status_interpreter.md 44a): Egg Lay's victim (CAPTURE_YOSHI 0xF3, YOSHI_EGG 0xF4)
    "CAPTURE_YOSHI", "YOSHI_EGG",
    "MEWTWO_THROWN",   // wave 31f (47f): Confusion's victim (ult.mewtwo.confusion-catch)
    // wave 29a (45a): the air lasso (Samus / Dark Samus Z in the air, Link's and Toon Link's hookshot; status_AirLasso* of lua2cpp_common)
    "AIR_LASSO", "AIR_LASSO_REACH", "AIR_LASSO_HANG", "AIR_LASSO_REWIND", "AIR_LASSO_FAILURE", "AIR_LASSO_LANDING",
    // wave 28c (status_interpreter.md 44c): the shield break and the dizzy states (claims ult.shield.break-*)
    "SHIELD_BREAK_FLY", "SHIELD_BREAK_FALL", "SHIELD_BREAK_DOWN", "FURAFURA_STAND", "FURAFURA", "FURAFURA_END",
    "BIND",   // wave 34g (50g): Mewtwo's Disable victim (ult.mewtwo.disable-bind)
    "SAVING_DAMAGE",   // wave 34 (50h): the Focus Attack's level 2 / 3 victim (ult.ryu.focus-crumple)
    "SWING_GAOGAEN_CATCHED", "SWING_GAOGAEN_THROWN", "SWING_GAOGAEN_ATTACH_ROPE", "SWING_GAOGAEN_RETURN", "SWING_GAOGAEN_FAILURE", "SWING_GAOGAEN_LARIAT", "SWING_GAOGAEN_SHOULDER",   // wave 35 (37b: the follow-ups) (51f): Alolan Whip's victim (ult.gaogaen.whip-flow)
    "CAPTURE_PULLED_FISHINGROD",   // wave 37a (53a): Isabelle's Fishing Rod catch (ult.shizue.rod-pull)
    "FIST_DOWN",   // wave 37g (53g): Kazuya's Demon Flip victim (ult.demon.flip-hit)
    "CAPTURE_MASTER_SWORD",   // wave 39d (55d): the fighter held at the tip of Byleth's Sword of the Creator (ult.master.sword-catch)
    "CATCHED_REFLET", "CAPTURE_JUMP",   // wave 38d (54d): Nosferatu's victim and the hop it lets go with (ult.reflet.nosferatu-catch)
    "TREAD_JUMP", "TREAD_DAMAGE", "TREAD_DAMAGE_RV", "TREAD_DAMAGE_AIR", "TREAD_FALL",   // wave 38f (54f): the tread jump (ult_tread.c; ult.tread-jump.trigger)
    "ICE", "ICE_JUMP",   // wave 36d (52d): the freeze of an ice hit (Sora's Blizzard; ult.trail.ice-freeze)
    "TRAIL_REBOUND",   // PT1230b: the fighter whose hit Sora's Counterattack took (status_TrailRebound of lua2cpp_common; ult.trail.counter)
    "SLIP", "SLIP_DAMAGE", "SLIP_WAIT", "SLIP_STAND", "SLIP_STAND_ATTACK", "SLIP_STAND_F", "SLIP_STAND_B",   // wave 43a (59a): the trip hits' statuses (ult.hit.slip-attr)
    "THROW_KIRBY",   // wave 43f (59f): the special up throw of Charizard and Meta Knight (status_THROW_KIRBY of lua2cpp_common)
    "DOLLY_SUPER_SPECIAL2_CAPTURE",   // wave 48a (64a): Buster Wolf's victim (ult.dolly.buster-catch)
    "LAY_DOWN",   // wave 50d (66d): the victim of Snake's down throw (collision_attr_lay; ult.snake.throw-lay)
    "MISS_FOOT",   // wave 53f (69f): a ground DAMAGE pushed off the floor's end by its hit's slide (ult.w53f.damage-edge-slide)
    "BITTEN_WARIO_START", "BITTEN_WARIO", "BITTEN_WARIO_END",   // Chomp's victim: with no code it was held for good (PB-FZ-C, claim ult.wario.bite-release)
    "ITEM_LIGHT_PICKUP",   // PB-U-ITEMS: the pickup of a light item lying in reach (status_ItemLightPickup of lua2cpp_common; claim ult.item.pickup-status)
    "ITEM_THROW",   // the air throw only (hand_keeps: the ground one is the hand port's, ult_status.c)
    "ITEM_THROW_DASH",   // a held item thrown out of a dash (Link's, Toon Link's bomb, Peach's, Daisy's turnip): requested by the interpreted DASH's item group; with no code the fighter froze in it (PB-W-I1)
    "WALL_JUMP", "ATTACH_WALL", "ATTACH_WALL_WAIT", "DETACH_WALL", "DETACH_WALL_FALL", "DETACH_WALL_JUMP",   // PB-U-WALLCLING: the wall jump and the cling (the C++ halves in ult_wall.c; claims ult.wall.*)
    "KAMUI_PIERCE",   // PT1231b ULT-CORRIN: pinned by Corrin's lance (status_KamuiPierce of lua2cpp_common; the entry is native: ult_ft_kamui.c, claim ult.kamui.pierce)
    "0x6D",   // STOP_CEIL (no lua_const name): the common JUMP / JUMP_AERIAL rising into a ceiling; with no code the fighter hung in it (PB-FZ-C; no trace: unverified)
    NULL };
static void common_init(void)
{
    g_common_init = true;
    char list[4096];
    list[0] = 0;
    for (int i = 0; kVerifiedCommon[i]; i++) {
        strncat(list, kVerifiedCommon[i], sizeof list - strlen(list) - 2);
        strncat(list, ",", sizeof list - strlen(list) - 1);
    }
    for (char *tok = strtok(list, ","); tok; tok = strtok(NULL, ",")) {
        if (!*tok) continue;
        char nm[96];
        snprintf(nm, sizeof nm, "FIGHTER_STATUS_KIND_%s", tok);
        for (char *p = nm; *p; p++) *p = (char)toupper((unsigned char)*p);
        bool ok = false;
        u32 v = consts_load() ? ult_lua_cval(nm, &ok) : 0;
        if (!ok && isdigit((unsigned char)tok[0])) v = (u32)strtoul(tok, NULL, 0), ok = true;
        if (ok && v < LUA_MAXST) g_common[v] = 1;
        else fprintf(stderr, "ult_lua: common statuses: unknown status %s\n", tok);
    }
}
static bool common_status(s32 status)
{
    if (!g_common_init) common_init();
    return status >= 0 && status < LUA_MAXST && g_common[status];
}
// A common status the fighter's own module overrides. The game keeps one table of status functions per fighter agent: lua2cpp_common's
// set_status_func calls fill it first, then the fighter's module registers its own (status, line) pairs over them, line by line (sv_set_status_func,
// n_sv_set_status_func; reg[] is that table). A status the fighter touches at any line therefore runs its own lines and the common ones it leaves:
// Peach's and Daisy's FALL_SPECIAL main reopens the parasol on an up flick (sp_peach_parasol_reopen 495 .. 502; claim ult.peach.fall-special-reopen),
// Inkling's LANDING_FALL_SPECIAL pre and init play special_hi_landing after the Super Jump and its script makes the second splash (sp_inkling_ground
// 853 ..; claim ult.r7.own-common-line). The engine's own version of such a status (the hand port) does not know the fighter's lines.
// Which of them go to the interpreter: those whose pre is the fighter's (the status's setup is then the fighter's own: Inkling's landing, Diddy's and
// King Dedede's FALL_SPECIAL, ...) and FALL_SPECIAL with the fighter's main (Peach, Daisy). The overrides of later lines alone (Fox's LANDING_FALL_SPECIAL
// main, Sephiroth's init, Bayonetta's CAPTURE_PULLED main) stay on the hand port, and Steve keeps his hand port's commons: the interpreted common lines they would run with
// leave a tick late on an input cancel (sp_edge_wing 411, upb_land_fox 1029) or are not verified (divergence ult.r7.own-common-scope).
static bool own_common_override(const LuaFighter *f, s32 status)
{
    if (status < 0 || status >= UST_SPECIAL_N || status >= LUA_MAXST || !f->vm || f->weapon) return false;
    const u64 lo = A64_BASE(f->vm->mod[1].region), hi = lo + f->vm->mod[1].img_size;
    const bool pre = f->reg[status][LN_PRE] >= lo && f->reg[status][LN_PRE] < hi, main = f->reg[status][LN_MAIN] >= lo && f->reg[status][LN_MAIN] < hi;
    return pre || (status == UST_FALL_SPECIAL && main);
}
static bool in_scope_raw(const LuaFighter *f, s32 status) { return pilot_scope(f->name, status) || (common_status(status) && (!pickel_default(f->name) || pickel_damage_scope(status))) || (!pickel_default(f->name) && own_common_override(f, status)); }   // (Steve's hand port keeps his commons, his own pre lines too: R7)
// ... for this entity: an electric hit's damage status is the hand port's (UltExt.dmg_hand): the ones it has (ult_damage.c). The flag is still the hit's
// status's when the next status's pre is chosen, so the tumble's landing (DAMAGE_FLY_ROLL) and the bounces off a wall or the floor, which the hand port
// lacks, ran nothing after an electric launch (fuzzer stuck_status DAMAGE_FLY_ROLL of Pikachu, Pichu, Dark Samus, PB-FZ-C)
static bool dmg_hand_status(s32 s)
{
    return s == UST_DAMAGE || s == UST_DAMAGE_AIR || s == UST_DAMAGE_FLY || s == UST_DAMAGE_FLY_METEOR || s == UST_DAMAGE_FALL;
}
// A light item's throw (ITEM_THROW 0x8F) started in the air is status_ItemThrow of lua2cpp_common (with the fighter's own main ahead of it): the throw keeps
// the jump's fall and plays item_light_throw_air_*, to FALL at the motion's end (Peach's turnip thrown by her air down special, whose lua requests ITEM_THROW
// with the turnip in hand: fx sweep peach db_air 4371 .. 4424 equal; claim ult.item.air-throw). The hand port had the ground throw only and fell at once.
// One started on the floor stays the hand port's: the interpreted ground throw never changed its motion (sp_peach_veg 431: the work's ground motion set,
// no change_motion) and kept the item in hand. Decided at the status's entry by the situation, then by the motion it plays.
static bool item_throw_air(const World *w, const Entity *e)
{
    static const char *const kDir[8] = { "f", "b", "hi", "lw", "f4", "b4", "hi4", "lw4" };
    const UltExt *x = ult_cext(e);
    const UltMotionDef *m = x->status == UST_ITEM_THROW ? ult_motion_def(w, e, x->motion) : NULL;
    for (int i = 0; m && i < 8; i++) {   // (in the throw: the motion it plays tells which one began it)
        char nm[40];
        snprintf(nm, sizeof nm, "item_light_throw_air_%s", kDir[i]);
        if (m->kind == ult_hash40(nm)) return true;
        snprintf(nm, sizeof nm, "item_light_throw_%s", kDir[i]);
        if (m->kind == ult_hash40(nm)) return false;
    }
    return e->situation == SM_AIR;   // (its entry: the motion is still the status's before)
}
static bool hand_keeps(World *w, const Entity *e, const LuaFighter *f, s32 status)
{
    if (status == UST_ITEM_THROW) return !item_throw_air(w, e);
    return status >= UST_SPECIAL_N && !strcmp(f->name, "pickel") && ult_pickel_hand_keeps(w, (Entity *)e, status);   // (Steve's statuses the hand port keeps: ult_ft_pickel.c)
}
// The grabs of a mixed match stay the hand port's: with a fighter of another game in the match the catch statuses (CATCH 0x37 .. THROW 0x40) are the engine's, as the held fighter's
// side (a foreign victim's hold, pummel and throw) is written against them; the interpreted CATCH grabbed once and never threw (frontend_xgame). Claim ult.lua.default-on
// The dash and the turn grab (CATCH_DASH 0x39, CATCH_TURN 0x3B) stay interpreted: the hand port has neither, so a dash grab in a mixed match stood in
// CATCH_DASH for good (smfuzz --cross: Little Mac, Lucina, Chrom, Samus ... frozen at the motion's end); they only reach, and a catch goes to the
// engine's pulls (ult_damage.c: CATCH_DASH_PULL or CATCH_PULL), which are the hand port's.
static bool xgame_grab(const World *w, s32 status)
{
    if (status < 0x37 || status > 0x40 || status == 0x39 || status == 0x3B) return false;
    for (s32 i = 0; i < w->nentities; i++)
        if (w->entities[i].kind == SM_KIND_FIGHTER && w->entities[i].game != SM_GAME_ULTIMATE) return true;
    return false;
}
// Steve's glide ends in a crash into the floor (DAMAGE_FLY_REFLECT_D, 78, entered from SPECIAL_HI_GLIDING): his module's own copy of the status runs on the interpreter in play too (claim ult.pickel.glide-crash)
static bool pickel_glide_crash(const LuaFighter *f, const Entity *e, s32 status)
{
    return status == UST_DAMAGE_FLY_REFLECT_D && pickel_default(f->name) && !strcmp(f->name, "pickel") &&
           (ult_cext(e)->status == UST_PK_HI_GLIDING || ult_cext(e)->prev_status == UST_PK_HI_GLIDING);
}
#define in_scope(f, status) ((in_scope_raw((f), (status)) || pickel_glide_crash((f), e, (status))) && !(ult_cext(e)->dmg_hand && dmg_hand_status(status)) && !hand_keeps(w, e, (f), (status)) && !xgame_grab(w, (status)))

static LuaFighter *lua_of(const World *w, const Entity *e)
{
    // (the fighter by name, a few entries: the cache was keyed by the UltChar pointer, and a new match's character data can sit where the last match's other fighter's did: the frontend_ultimate_specials
    // run of 20 fighters in one process then ran the wrong fighter's module; claim ult.lua.default-on)
    if (!e || e->kind != SM_KIND_FIGHTER) return NULL;
    const UltChar *c = ult_char(w, e);
    for (int i = 0; i < 8; i++)
        if (g_of_cache[i].name[0] && !strcmp(g_of_cache[i].name, c->base.name)) {
            if (g_of_cache[i].f) g_of_cache[i].f->used = ++g_agent_clock;
            return g_of_cache[i].f;
        }
    LuaFighter *f = NULL;
    if (env_selected(c->base.name) || pickel_default(c->base.name)) {
        f = find_fighter(c->base.name);
        if (f && !f->ok) f = NULL;
    }
    snprintf(g_of_cache[g_of_next].name, sizeof g_of_cache[g_of_next].name, "%s", c->base.name);
    g_of_cache[g_of_next].f = f;
    g_of_next = (g_of_next + 1) & 7;
    return f;
}

void ult_lua_prewarm(const char *fighter)
{
    if (!fighter) return;
    if (env_selected(fighter) || pickel_default(fighter)) (void)find_fighter(fighter);   // (lua_of's choice)
    // the player's other forms too (the Pokemon Trainer's other two Pokemon, Mythra / Pyra), so a swap's first status doesn't load one mid-match
    for (s32 k = 0; k < ULT_NKINDS; k++) {
        if (strcmp(kUltKindNames[k], fighter)) continue;
        SmBodySpec b[4];
        const u32 n = ult_bodies(k, b, 4);
        for (u32 i = 0; i < n; i++) {
            const char *nm = b[i].role == SM_BODY_FORM && b[i].kind >= 0 && b[i].kind < ULT_NKINDS ? kUltKindNames[b[i].kind] : NULL;
            if (nm && (env_selected(nm) || pickel_default(nm))) (void)find_fighter(nm);
        }
        break;
    }
}

static void prewarm_weapons_of(const char *fighter)
{
    if (!fighter || !(env_selected(fighter) || pickel_default(fighter))) return;   // (wpn_of's choice)
    const char *ag[48];
    const u32 n = ult_article_fighter_agents(fighter, ag, 48);
    for (u32 i = 0; i < n; i++) {
        bool have = false;
        for (int k = 0; k < g_nfighters && !have; k++) have = !strcmp(g_fighters[k]->name, ag[i]);
        if (!have && g_nfighters >= ULT_LUA_KEEP) break;   // (never evicting for a weapon not yet used: a full cache loads the rest on use, as before)
        (void)find_agent(fighter, ag[i]);
    }
}

void ult_lua_prewarm_weapons(const char *fighter)
{
    if (!fighter) return;
    prewarm_weapons_of(fighter);
    // and the other forms' (ult_bodies' FORM bodies): Mythra's sword is made as she swaps in, so its agent loaded inside the swap's tick
    // (and inside every resimulation of it) when only Pyra's were warmed (research/perf/rollback_pacing.md NET-SOAK)
    for (s32 k = 0; k < ULT_NKINDS; k++) {
        if (strcmp(kUltKindNames[k], fighter)) continue;
        SmBodySpec b[4];
        const u32 n = ult_bodies(k, b, 4);
        for (u32 i = 0; i < n; i++)
            if (b[i].role == SM_BODY_FORM && b[i].kind >= 0 && b[i].kind < ULT_NKINDS) prewarm_weapons_of(kUltKindNames[b[i].kind]);
        break;
    }
}

bool ult_lua_loaded(const char *agent)
{
    for (int i = 0; i < g_nfighters; i++)
        if (!strcmp(g_fighters[i]->name, agent)) return g_fighters[i]->ok;
    return false;
}

int ult_lua_agents(void) { return g_nfighters; }

static void pod_init(UltLuaPod *pod)
{
    memset(pod, 0, sizeof *pod);
    pod->on = 1;
}

// FIGHTER_KIND_<NAME> of the entity's fighter (lua_const)
u32 ult_fighter_kind(World *w, Entity *e)
{
    char nm[64];
    snprintf(nm, sizeof nm, "FIGHTER_KIND_%s", ult_char(w, e)->base.name);
    for (char *p = nm; *p; p++) *p = (char)toupper((unsigned char)*p);
    bool ok;
    u32 v = ult_lua_cval(nm, &ok);
    return ok ? v : 0;
}

static const char *line_name(int l)
{
    static const char *const n[] = { "pre", "main", "end", "init", "exec", "exec_stop", "exec_post", "exit" };
    return l >= 0 && l < 8 ? n[l] : "?";
}

// Run the registered function for (status, line). Returns false if there is none (or it faulted).
// fn_override: FN_LOOP (the function the status's main shifted to: the agent's status table +0xd8 at the status line + 1), FN_SUB (the
// substatus main registered in global_table[0x14]), else the registered function for (status, line).
enum { FN_LOOP = 1, FN_SUB = 2, FN_UNIQ = 3 };   // FN_UNIQ: the uniq process in the global table (key 0x15), called with true (the game's C++ call)
#define LINE_STATUS 2   // LUA_SCRIPT_LINE_STATUS: the line a status's main and its loop run on
// A status line's registered function for this fighter: a Mii runs, for its specials and their follow-ups, what the module's customize
// registration set for the four variants the player's loadout names (sm_mii.h; LuaFighter.mii_reg), the default variant 1 too: the game runs
// that registration once per special slot, N, S, HI, LW, so a line two of them register is the later slot's. A line no chosen variant
// registers keeps the status initialiser's.
static u32 reg_fn(const World *w, const Entity *e, const LuaFighter *f, s32 st, int ln)
{
    if (f->mii_ok && st >= MII_ST0 && st < MII_ST0 + MII_NST && e && e->kind == SM_KIND_FIGHTER && ln >= 0 && ln < LN_COUNT) {
        u8 lo = sm_entity_loadout(w, e);
        u32 fn = 0;
        for (s32 sl = 0; sl < 4; sl++) {
            s32 k = sm_loadout_variant(lo, sl);
            k = k > 2 ? 0 : k;   // (as sm_loadout_string reads it)
            if ( f->mii_reg[sl][k][st - MII_ST0][ln]) fn = f->mii_reg[sl][k][st - MII_ST0][ln];
        }
        if (fn) return fn;
    }
    return f->reg[st][ln];
}

static bool run_line_once(World *w, Entity *e, LuaFighter *f, s32 status, int line, u64 fn_override, UltLuaVal *ret);
// A native of one call can change another entity's status (a throw's send_event_nodes_throw ends the victim's CAPTURE_PULLED_FISHINGROD, a victim's event
// ends its holder's hold), which runs that entity's status code at once. With the same fighter on both sides (a mirror match) that is the same VM: the
// inner call reset the arena and the stack under the outer one, whose rest then ran on the inner call's state and lost its own changes (Isabelle's
// SPECIAL_S_THROW never shifted to its loop: fuzzer softlock 522, PB-FZ-C). The outer call's registers, arena, stack and the call globals are kept
// around an inner call and put back after it.
static bool run_line(World *w, Entity *e, LuaFighter *f, s32 status, int line, u64 fn_override, UltLuaVal *ret)
{
    if (!f->busy) {
        f->busy = 1;
        bool r = run_line_once(w, e, f, status, line, fn_override, ret);
        f->busy = 0;
        return r;
    }
    UltVm *vm = f->vm;
    UltVm *keep = malloc(sizeof *vm);
    u32 atop = vm->arena_top;
    u8 *arena = malloc(atop ? atop : 1);
    u8 *stack = malloc(vm->reg[A64_R_STACK].size);
    if (!keep || !arena || !stack) {
        free(keep), free(arena), free(stack);
        return false;
    }
    memcpy(keep, vm, sizeof *vm);
    memcpy(arena, vm->reg[A64_R_ARENA].mem, atop);
    memcpy(stack, vm->reg[A64_R_STACK].mem, vm->reg[A64_R_STACK].size);
    s32 exit_next = g_exit_next;
    int exec_line = g_exec_line, call_arg = g_call_arg;
    f->busy++;
    bool r = run_line_once(w, e, f, status, line, fn_override, ret);
    f->busy--;
    memcpy(vm->reg[A64_R_ARENA].mem, arena, atop);
    memcpy(vm->reg[A64_R_STACK].mem, stack, vm->reg[A64_R_STACK].size);
    u64 total_insns = vm->total_insns, total_calls = vm->total_calls;
    // (the stub table as the inner call left it: a stub it added, a64_stub_addr, may have moved the table, and the outer call's copy of the pointers would be stale)
    A64Stub *stub = vm->stub;
    int nstub = vm->nstub, stub_cap = vm->stub_cap, nstub_hit = vm->nstub_hit, *stub_hash = vm->stub_hash, *stub_hit = vm->stub_hit;
    memcpy(vm, keep, sizeof *vm);
    vm->stub = stub, vm->nstub = nstub, vm->stub_cap = stub_cap, vm->stub_hash = stub_hash, vm->stub_hit = stub_hit, vm->nstub_hit = nstub_hit;
    vm->tmpl_on = NULL;   // (the arena put back by a raw copy: the template tracking starts over at the next call)
    vm->stack_low = 0;    // (the stack too: the next call zeroes the whole top)
    vm->total_insns = total_insns, vm->total_calls = total_calls;
    g_exit_next = exit_next, g_exec_line = exec_line, g_call_arg = call_arg;
    free(keep), free(arena), free(stack);
    return r;
}
static bool run_line_once(World *w, Entity *e, LuaFighter *f, s32 status, int line, u64 fn_override, UltLuaVal *ret)
{
    u32 fn = fn_override > FN_UNIQ ? (u32)fn_override : (status >= 0 && status < LUA_MAXST && fn_override == 0 ? reg_fn(w, e, f, status, line) : 0);
    if (fn_override == FN_SUB) fn = f->sys_status;
    if (fn_override != FN_LOOP && fn_override != FN_SUB && fn_override != FN_UNIQ && !fn) return false;
    if (fn_override == FN_SUB && !fn) return false;
    bool wp = f->weapon;   // a weapon agent: e is the article (UltArticle holds its pod; the weapon natives of ult_lua_wpn.c read c.art)
    UltLuaPod *pod = wp ? &ult_art(e)->lua : (UltLuaPod *)&ult_ext(e)->lua;
    if (!pod->on) pod_init(pod);
    UltVm *vm = f->vm;
    LuaCtx c = { 0 };
    c.w = w;
    c.e = wp ? NULL : e;
    c.art = wp ? e : NULL;
    c.f = f;
    c.pod = pod;
    c.tick = (int)w->tick;
    ctx_runtime(vm, &c, f);
    delta_apply(vm, &c, pod);
    g_exec_line = !wp && line == LN_EXEC && fn_override == 0 && status >= UST_SPECIAL_N;
    // Ryu's / Ken's Focus Attack: the uniq process sees STATUS_FRAME one lower too (claim ult.ryu.focus-release)
    if (!wp && fn_override == FN_UNIQ && status == UST_SPECIAL_LW && (!strcmp(ult_char(w, e)->base.name, "ryu") || !strcmp(ult_char(w, e)->base.name, "ken"))) g_exec_line = 1;
    if (wp) sync_keys_wpn(vm, &c, w, e);
    else sync_keys(vm, &c, w, e);
    g_exec_line = 0;
    c.line = line == LN_MAIN ? LINE_STATUS : 3;
    if (fn_override == FN_SUB) c.line = LINE_STATUS;
    if (fn_override == FN_UNIQ) {
        UltLuaVal fv = { 0, 0, 0 };
        u64 s = tab_slot(vm, c.gtobj, L2C_INT, 0x15, false);
        if (s) fv = rdv(vm, s);
        if (fv.type != L2C_PTR || !fv.raw) return false;
        fn = (u32)fv.raw;
        c.line = LINE_STATUS;
    }
    if (fn_override == FN_LOOP) {
        UltLuaVal fv = { 0, 0, 0 };
        u64 s = tab_slot(vm, f->tabs[1].tobj, L2C_INT, LINE_STATUS + 1, false);
        if (s) fv = rdv(vm, s);
        // a main that never shifted (no sub_shift_status_main) is the status's function on every frame, not only the first: Little Mac's Slip Counter hit (494) sets its recoil on the main's
        // second run (STATUS_FRAME >= 1; sp_littlemac_counter 328: the stop energy +1.5); claim ult.lua.main-every-frame
        if (fv.type != L2C_PTR || !fv.raw) {
            if (!(status >= 0 && status < LUA_MAXST && reg_fn(w, e, f, status, LN_MAIN) && !wp && strcmp(ult_char(w, e)->base.name, "littlemac") == 0 && status == 494)) return false;
            fn = reg_fn(w, e, f, status, LN_MAIN);
        } else
            fn = (u32)fv.raw;
        c.line = LINE_STATUS;
    }
    vm->soft_missing = false;   // (survey runs: unbound natives return 0 and are listed at the end)
    vm->on_missing = on_missing;
    vm->native_hook = boma_hook;
    vm->trace = NULL;
    if (g_trace) {
        fprintf(g_trace, "t=%u e=%d status=%d %s fn=0x%x\n", w->tick, (int)(e - w->entities), status, line_name(line), fn);
        vm->trace = g_trace;
        vm->trace_calls = sm_dev_env(SM_DEV_ULT_LUA_CALLTRACE) != NULL;
    }
    u64 res = a64_alloc(vm, 16);
    u64 args[4] = { c.agent, 0, 0, 0 };
    int nargs = 1;
    if (g_call_arg >= 0) {   // a module function taking one L2CValue (a bool): the C++ side's calls of the uniq processes
        args[1] = a64_alloc(vm, 16);
        wrv(vm, args[1], L2C_BOOL, (u64)g_call_arg);
        nargs = 2;
    }
    for (int k = 0; k < g_call_nvals; k++) {
        args[nargs] = a64_alloc(vm, 16);
        wrv(vm, args[nargs], g_call_vals[k].type, g_call_vals[k].raw);
        nargs++;
    }
    if (g_call_kind > 0) {   // CHECK_ATTACK (line 12): (a1, a2) with a2 the collision log's table, of which the lua reads kind_ (COLLISION_KIND_HIT 1, _SHIELD 2); claim ult.lua.check-attack
        u64 tb = ult_lua_table_new(vm, 4);
        u64 sp = tb ? tab_slot(vm, tb, L2C_HASH, ult_hash40("kind_"), true) : 0;
        if (sp) {
            UltLuaVal kv = { L2C_INT, 0, (u64)g_call_kind };
            a64_wr(vm, sp, &kv, sizeof kv);
        }
        args[nargs] = a64_alloc(vm, 16);
        wrv(vm, args[nargs], L2C_INT, 0);
        nargs++;
        args[nargs] = a64_alloc(vm, 16);
        wrv(vm, args[nargs], L2C_TABLE, tb);
        nargs++;
    }
    const bool st = stats_on();
    u64 t0 = st ? now_ns() : 0;
    int rc = a64_call(vm, fn, args, nargs, res);
    u64 dt = st ? now_ns() - t0 : 0;
    g_stats.calls++;
    g_stats.insns += vm->insns;
    if (vm->insns > g_stats.max_insns) g_stats.max_insns = vm->insns;
    g_stats.ns += dt;
    if (st && vm->nstub_hit > 1) qsort(vm->stub_hit, (size_t)vm->nstub_hit, sizeof *vm->stub_hit, int_cmp);   // (the stubs called, in stub order as the full walk was)
    for (int h = 0; st && h < vm->nstub_hit; h++) {
        const int i = vm->stub_hit[h];
        if (vm->stub[i].calls) {
            g_stats.natives += vm->stub[i].calls;
            bool seen = false;
            for (int k = 0; k < g_ntouched && !seen; k++) seen = !strcmp(g_touched[k], vm->stub[i].name);
            if (!seen && g_ntouched < 400) g_touched[g_ntouched++] = strdup(vm->stub[i].name);
        }
        vm->stub[i].calls = 0;
    }
    if (st) vm->nstub_hit = 0;
    {
        int li = fn_override == FN_LOOP ? 8 : fn_override == FN_SUB || fn_override == FN_UNIQ ? 9 : line;
        if (li >= 0 && li < 10) {
            g_line[li].calls++;
            g_line[li].insns += vm->insns;
            g_line[li].ns += dt;
            if (vm->insns > g_line[li].max_insns) g_line[li].max_insns = vm->insns;
        }
        if (w->tick != g_tick_id) {   // the largest interpreter load of one sim tick (all fighters in it)
            if (g_tick_insns > g_max_tick_insns) g_max_tick_insns = g_tick_insns;
            if (g_tick_ns > g_max_tick_ns) g_max_tick_ns = g_tick_ns;
            if (g_tick_calls > g_max_tick_calls) g_max_tick_calls = g_tick_calls;
            g_tick_id = w->tick;
            g_tick_insns = g_tick_ns = g_tick_calls = 0;
            g_ticks_active++;
        }
        g_tick_insns += vm->insns;
        g_tick_ns += dt;
        g_tick_calls++;
    }
    if (rc) {
        if (sim_warn_once(w, ULT_WARN_STATUS | 0x10000u | (u32)status))
            fprintf(stderr, "ult_lua: %s status %d %s: %s (pc 0x%llx, lr 0x%llx)\n", f->name, status, line_name(line), vm->fault ? vm->fault : "failed",
                    (unsigned long long)vm->fault_pc, (unsigned long long)vm->fault_lr);
        if (vm->fault && !strncmp(vm->fault, "missing native ", 15)) note_missing(vm->fault + 15);
        if (g_ult_audit && vm->fault && !strncmp(vm->fault, "missing native ", 15)) {   // (the missing-request audit: the call faulted the status function)
            const char *af;
            u64 actx;
            ult_audit_who(w, e, true, &af, &actx);
            ult_audit_note(UA_NATIVE, UA_UNBOUND, af, actx, vm->fault + 15, 0, "lua:missing");
        }
        return false;
    }
    {
        int lost = delta_collect(vm, &c, pod);
        if (g_trace)
            for (int i = 0; i < pod->nkv; i++)
                fprintf(g_trace, "  agent change: mem %u key 0x%llx (ktype %u) = type %u raw 0x%llx\n", pod->kv[i].mem, (unsigned long long)pod->kv[i].key, pod->kv[i].ktype, pod->kv[i].v.type, (unsigned long long)pod->kv[i].v.raw);
        if (lost && sim_warn_once(w, ULT_WARN_STATUS | 0x20000u | (u32)status)) fprintf(stderr, "ult_lua: %s status %d %s: %d agent changes not kept (nested tables, strings, a full delta list)\n", f->name, status, line_name(line), lost);
    }
    if (ret) *ret = rdv(vm, res);
    return true;
}

void ult_lua_stats_print(FILE *f, long ticks)
{
    if (g_tick_insns > g_max_tick_insns) g_max_tick_insns = g_tick_insns;
    if (g_tick_ns > g_max_tick_ns) g_max_tick_ns = g_tick_ns;
    if (g_tick_calls > g_max_tick_calls) g_max_tick_calls = g_tick_calls;
    fprintf(f, "lua2cpp: %llu calls, %llu instructions (max %llu in one call), %llu native calls, %.3f ms in the interpreter over %ld ticks (%llu with a call)\n",
            (unsigned long long)g_stats.calls, (unsigned long long)g_stats.insns, (unsigned long long)g_stats.max_insns,
            (unsigned long long)g_stats.natives, (double)g_stats.ns / 1e6, ticks, (unsigned long long)g_ticks_active);
    static const char *const kn[10] = { "pre", "main (first)", "end", "init", "exec", "exec_stop", "exec_post", "exit", "loop", "substatus" };
    for (int i = 0; i < 10; i++)
        if (g_line[i].calls)
            fprintf(f, "  %-13s %6llu calls  %9llu insns  avg %7.1f  max %5llu  %8.2f us/call\n", kn[i], (unsigned long long)g_line[i].calls,
                    (unsigned long long)g_line[i].insns, (double)g_line[i].insns / (double)g_line[i].calls, (unsigned long long)g_line[i].max_insns,
                    (double)g_line[i].ns / 1e3 / (double)g_line[i].calls);
    fprintf(f, "  worst tick: %llu calls, %llu instructions, %.1f us; ns per instruction %.2f\n", (unsigned long long)g_max_tick_calls,
            (unsigned long long)g_max_tick_insns, (double)g_max_tick_ns / 1e3, g_stats.insns ? (double)g_stats.ns / (double)g_stats.insns : 0.0);
    for (int i = 0; i < g_nfighters; i++) {
        static const char *const wn[3] = { "agent", "module accessor", "battle object" };
        UltVm *vm = g_fighters[i]->vm;
        for (int k = 0; k < vm->nwatch && k < 3; k++) {
            fprintf(f, "  %s: fields the status code reads/writes itself (offset:r/w):", wn[k]);
            int n = 0;
            for (u32 o = 0; o < sizeof vm->watch[k].seen; o++)
                if (vm->watch[k].seen[o]) {
                    fprintf(f, " 0x%x:%s", o * 8, vm->watch[k].seen[o] == 1 ? "r" : vm->watch[k].seen[o] == 2 ? "w" : "rw");
                    n++;
                }
            fprintf(f, "%s (%d slots)\n", n ? "" : " none", n);
        }
    }
    fprintf(f, "  load: %.1f ms for the module images and the set-up (+ %.1f ms for the constants); the images are %.1f MB, the agent template %.1f KB\n",
            (double)g_load_ns / 1e6, (double)g_const_ns / 1e6, (double)g_image_bytes / 1048576.0, (double)g_tmpl_bytes / 1024.0);
    fprintf(f, "  natives the status code called at run time: %d distinct\n", g_ntouched);
    for (int i = 0; i < g_ntouched; i++) fprintf(f, "    NATIVE %s\n", g_touched[i]);
}
void ult_lua_set_trace(FILE *f) { g_trace = f; }
void ult_lua_report_natives(FILE *f)
{
    for (int i = 0; i < g_nmissing; i++) fprintf(f, "missing native %s\n", g_missing[i]);
}

// The rebound (REBOUND_STOP 0x24, REBOUND 0x25) is the hand port's (ult_damage.c ult_hs_enter, which takes the status's entry ahead of the fighters' own code):
// a fighter whose module overrides only its pre (Byleth's and Min Min's REBOUND_STOP, Ike's REBOUND) runs that pre, then the hand port's init, exec and main.
// The interpreted main of lua2cpp_common, run without the init that sets its loop, ran nothing, and the fighter stood in REBOUND_STOP for good (fuzz, frozen
// master 36; claim ult.lua.rebound-hand)
static bool rebound_hand(s32 status) { return (status == UST_REBOUND_STOP || status == UST_REBOUND) && !common_status(status); }

bool ult_lua_has(World *w, const Entity *e, s32 status)
{
    LuaFighter *f = lua_of(w, e);
    return f && in_scope(f, status) && status < LUA_MAXST && !rebound_hand(status) && reg_fn(w, e, f, status, LN_MAIN);
}

// The interpreter runs this status of the fighter (its pre / init / main as registered, even if it registers no main): the hand ports step aside (Steve's, ult_ft_pickel.c).
bool ult_lua_owns(World *w, const Entity *e, s32 status)
{
    LuaFighter *f = lua_of(w, e);
    return f && in_scope(f, status) && status < LUA_MAXST;
}

bool ult_lua_pre(World *w, Entity *e, s32 status, u32 *keep_flags, u32 *keep_ints, u32 *keep_floats)
{
    LuaFighter *f = lua_of(w, e);
    if (!f || !in_scope(f, status)) return false;
    UltLuaPod *pod = (UltLuaPod *)&ult_ext(e)->lua;
    if (!pod->on) pod_init(pod);
    pod->keep_flags = pod->keep_ints = pod->keep_floats = 0;
    pod->cliff_kind = 0;
    // the new status starts without the last one's loop or its callbacks (keys 0x12..0x15 of the global table: the system line's, the uniq processes'; its main registers its own)
    {
        int k = 0;
        for (int i = 0; i < pod->nkv; i++)
            if (!((pod->kv[i].mem == 1 && pod->kv[i].key == LINE_STATUS + 1) || (pod->kv[i].mem == 0 && pod->kv[i].key >= 0x12 && pod->kv[i].key <= 0x15))) pod->kv[k++] = pod->kv[i];
        pod->nkv = (u8)k;
    }
    if (!run_line(w, e, f, status, LN_PRE, 0, NULL)) return false;
    *keep_flags |= pod->keep_flags;
    *keep_ints |= pod->keep_ints;
    *keep_floats |= pod->keep_floats;
    return true;
}

// The ledge check kind the last ult_lua_pre's init_settings asked for (GROUND_CLIFF_CHECK_KIND_*), -1 when it asked none
s32 ult_lua_pre_cliff_kind(const Entity *e)
{
    const UltLuaPod *pod = (const UltLuaPod *)&ult_cext(e)->lua;
    return pod->on && pod->cliff_kind ? (s32)pod->cliff_kind - 1 : -1;
}
// A status the interpreter does not run asks no kind (its pre is the engine's): the next status change sees none
void ult_lua_pre_cliff_clear(Entity *e)
{
    UltLuaPod *pod = (UltLuaPod *)&ult_ext(e)->lua;
    if (pod->cliff_kind) pod->cliff_kind = 0;
}

bool ult_lua_enter(World *w, Entity *e, s32 status)
{
    LuaFighter *f = lua_of(w, e);
    if (!f || !in_scope(f, status)) return false;
    // R.O.B.'s Robo Burner fuel (FIGHTER_ROBOT_INSTANCE_WORK_ID_FLOAT_BURNER_ENERGY_VALUE): a fresh fighter has energy_max_frame (160) of it, which the init reads to take the burner branch (the rise starts at
    // ground_start_speed_y, the exec's blow_accel_y); the C++ that refills it (recovery_energy a tick) is not modelled (sp_robot_art 761; claim ult.robot.burner-energy)
    if (status == UST_SPECIAL_HI && !strcmp(ult_char(w, e)->base.name, "robot")) {
        bool ok;
        u32 bid = ult_lua_cval("FIGHTER_ROBOT_INSTANCE_WORK_ID_FLOAT_BURNER_ENERGY_VALUE", &ok);
        if (ok && !ult_wk_written(ult_ext(e), bid)) (void)ult_wk_set_float(ult_ext(e), bid, ult_vl(w, e, "param_special_hi", "energy_max_frame") - 1.0F);   // (one less: the game's fuel check trips a tick earlier, sp_robot_burner_long 484; claim ult.robot.burner-energy)
    }
    // Ken's 632 + A recognized in a RUN: the run's group check takes the A press as the dash attack (its command term is shut there) and the dash attack's start cancel then finds no command to take: the
    // game stays in ATTACK_DASH (sp_ken_w47a_speed632 573), where in a DASH the same press makes ATTACK_COMMAND1; the command is spent with the press (claim ult.ryu.command-run)
    if (status == UST_ATTACK_DASH && ult_cext(e)->prev_status == UST_RUN && (!strcmp(ult_char(w, e)->base.name, "ryu") || !strcmp(ult_char(w, e)->base.name, "ken"))) {
        UltPad *pp = &ult_ext(e)->pad;
        for (int i = 0; i < 6; i++) pp->cmd4_life[i] = 0;
        (void)ult_wk_set_flag(ult_ext(e), 0x20000085u, false);
    }
    run_line(w, e, f, status, LN_INIT, 0, NULL);
    // Ryu's strength (FIGHTER_RYU_STATUS_WORK_ID_SPECIAL_COMMON_INT_STRENGTH, W 2 / M 1 / S 0) is set by native code that was not found, after the status's init has cleared the status ints; every special
    // of the recordings is a tap, which is W (sp_ryu_art: the Hadoken's speed_w / life_w, Tatsumaki's W boxes; claim ult.ryu.strength)
    // (not in the Focus Attack's statuses, SPECIAL_LW 0x1DF and 0x1F5 on, where the same int is the saving level SAVING_LV: LV_1 0, LV_2 1, LV_3 2, set by the lua)
    // (a status whose pre keeps the int, Shoryuken's jump out of the up special, carries the strength on: the 4-tick hold's M jump, sp_ken_w1231_uphold 350; claim ult.ken.shoryuken-fire)
    if (status >= UST_SPECIAL_N && status != UST_SPECIAL_LW && status < 0x1F5 && (!strcmp(ult_char(w, e)->base.name, "ryu") || !strcmp(ult_char(w, e)->base.name, "ken")) &&
        !(((UltLuaPod *)&ult_ext(e)->lua)->keep_ints & 1u << 5))
        (void)ult_wk_set_int(ult_ext(e), 0x11000005u, (ult_cext(e)->pad.button & 0x2u) ? 0 : 2);
    // R.O.B.'s beam energy (FIGHTER_ROBOT_INSTANCE_WORK_ID_FLOAT_BEAM_ENERGY_VALUE 0x4C): the neutral special's shot asks for more than miss_shoot_energy; the game's native code charges it from
    // start_energy while the button is down (not found; a tap shoots at the start energy: sp_robot_art 365; claim ult.robot.beam-energy)
    if (status == UST_SPECIAL_N && !strcmp(ult_char(w, e)->base.name, "robot")) (void)ult_wk_set_float(ult_ext(e), 0x4Cu, ult_vl(w, e, "param_special_n", "start_energy"));
    run_line(w, e, f, status, LN_MAIN, 0, NULL);
    return true;
}

// A function of lua2cpp_common by (a part of) its mangled name, the guest address; 0 none.
static u32 module_fn(LuaFighter *f, const char *part)
{
    const A64Mod *m = &f->vm->mod[0];
    for (int i = 0; i < m->ndefined; i++)
        if (strstr(m->defined[i].name, part)) return (u32)m->defined[i].addr;
    return 0;
}

// What the game's C++ calls around a status's lines, by name: the revival's check (frame count with true; the stick, attack and jump leaves with false).
static void rebirth_check(World *w, Entity *e, LuaFighter *f, bool count)
{
    static u32 fn;
    if (!fn) fn = module_fn(f, "16L2CFighterCommon22sub_rebirth_uniq_checkEN3lib8L2CValueE");
    if (!fn) return;
    g_call_arg = count ? 1 : 0;
    run_line(w, e, f, UST_REBIRTH, LN_EXEC, fn, NULL);
    g_call_arg = -1;
}

// The per-frame counters of the statuses with a uniq process (a function taking a bool: the DamageFall's sub_damage_fall_uniq, the GuardDamage's
// sub_GuardDamageUniq): the lua's own system line only ever calls it with false (the motion rate, the effects), so the game's C++ calls the true form
// once a frame, in the status's exec (the motion rate's counter, the transition lock, the shield stun's frames; fitted to the traces: the rate's ease starts
// with the first frame of the status, the stun's count ends in the frame its main reads zero; claim ult.lua.uniq-counters).
static const struct { s32 st; const char *part; } kUniqTrue[] = {
    { UST_DAMAGE_FALL, "20sub_damage_fall_uniqEN3lib8L2CValueE" }, { UST_GUARD_DAMAGE, "19sub_GuardDamageUniqEN3lib8L2CValueE" },
    // the lying statuses' down frames (the stand-up timer), the wall tech's stop frames (claim ult.lua.uniq-counters, unverified for these)
    { 0x53, "18sub_down_wait_uniqEN3lib8L2CValueE" }, { 0x54, "18sub_down_wait_uniqEN3lib8L2CValueE" },
    { 0x5A, "20sub_down_damage_uniqEN3lib8L2CValueE" },
    { UST_RUN_BRAKE, "24sub_run_brake_uniq_checkEN3lib8L2CValueE" },   // (counts the brake's frames, shuts the dash-attack and special terms from its second tick and opens the attack, item, escape and catch groups at run_brake_attack_escape_frame (4): claim ult.run-brake.uniq-true)
    { UST_TURN_RUN, "17sub_turn_run_uniqEN3lib8L2CValueE" },   // (the turn's frames and the facing flip; hits_grab_pivot)
    { 0x69, "14PassiveWallUniqEN3lib8L2CValueE" }, { 0x6A, "18PassiveWallJumpUniqEN3lib8L2CValueE" },
    { 203, "11sub_IceUniqEN3lib8L2CValueE" }, { 204, "15sub_IceJumpUniqEN3lib8L2CValueE" },   // (ICE / ICE_JUMP: STATUS_ICE_WORK_INT_FRAME, the hop's damage_ice_jump_stiff_frame (16) ends it; claim ult.trail.ice-freeze)
    { 136, "16sub_SlipWaitUniqEN3lib8L2CValueE" },   // (SLIP_WAIT: STATUS_SLIP_WORK_INT_DOWN_FRAME counts slip_damage_disable_frame (60) down; claim ult.hit.slip-wait)
    { 0xFA, "23sub_air_lasso_hang_uniqEN3lib8L2CValueE" },   // (AIR_LASSO_HANG: STATUS_AIR_LASSO_HANG_WORK_INT_FRAME counts air_lasso_data frame (120) down to the rewind, sp_samus_tether 454 -> 574; PB-T-TETHER)
    { 0xFB, "25sub_air_lasso_rewind_uniqEN3lib8L2CValueE" },   // (AIR_LASSO_REWIND: the body angle's blend)
    { 0x77, "19sub_cliff_wait_uniqEN3lib8L2CValueE" },   // (CLIFF_WAIT out of the tether's rewind: STATUS_CLIFF_WORK_INT_WAIT_FRAME counts air_lasso_cliff_wait_frame down, then the ledge options open; elsewhere it is 0)
    { 0x70, "25sub_attach_wall_wait_uniqEN3lib8L2CValueE" },   // (ATTACH_WALL_WAIT: STATUS_ATTACH_WALL_WORK_INT_FRAME counts the cling's time down, 180 then FALL, sp_gekkouga_cling_hold; PB-U-WALLCLING)
    { 0x6E, "18sub_wall_jump_uniqEN3lib8L2CValueE" },   // (WALL_JUMP: the stop's wall_jump_stop_frame (5), then KT_WALL_JUMP, and the control's wall_jump_disable_cont_frame (4), sp_gekkouga_cling_off 313 .. 321)
    { 0x5F, "23sub_furafura_stand_uniqEN3lib8L2CValueE" },   // (FURAFURA_STAND's whole-body invincibility counts furafura_stand_whole_hit_xlu_frame + 1 frames, then the body is normal: claim ult.shield.break-stand)
};
static bool uniq_has(s32 st)
{
    for (size_t i = 0; i < sizeof kUniqTrue / sizeof kUniqTrue[0]; i++)
        if (kUniqTrue[i].st == st) return true;
    return false;
}
static void uniq_counters(World *w, Entity *e, LuaFighter *f, s32 st)
{
    if (st < UST_SPECIAL_N) {   // the common statuses: the per-status table (the engine counts some of the rest itself: the air dodge's slide)
    for (size_t i = 0; i < sizeof kUniqTrue / sizeof kUniqTrue[0]; i++) {
        if (kUniqTrue[i].st != st) continue;
        static u32 cache[sizeof kUniqTrue / sizeof kUniqTrue[0]];   // (the common module loads at the same addresses in every VM)
        if (!cache[i]) cache[i] = module_fn(f, kUniqTrue[i].part);
        u32 fn = cache[i];
        if (!fn) return;
        g_call_arg = 1;
        s32 m0 = ult_cext(e)->motion;
        run_line(w, e, f, st, LN_EXEC, fn, NULL);
        g_call_arg = -1;
        // The brake's uniq check shuts the whole ground special group from its second tick, but the game starts the up special at once (sp_gaogaen_uphit 348 -> 349, the neutral, side and down specials
        // wait for the fourth tick, sp_gaogaen_hit, sp_falco_hit): the terms of the group but those three stay (fitted; the group's table may differ from the game's; claim ult.status.run-brake-special-frame)
        if (st == UST_RUN_BRAKE && ult_cext(e)->status == st && ult_cext(e)->status_frame < 4) {
            static const u32 kKeep[] = { 0x6a, 0x68, 0x67, 0x69, 0x65, 0x97, 0x9d, 0x9e, 0x9f, 0xa4 };
            for (size_t k = 0; k < sizeof kKeep / sizeof kKeep[0]; k++) (void)ult_term_enable(ult_ext(e), kKeep[k]);
        }
        // a motion the uniq process changes (walk_slow -> walk_middle) comes before the motion's update of the same tick: it advances this tick (claim ult.motion.exec-change;
        // sp_samus_missile_n tick 314: the new motion's frame 7.2433, not 6.3806, and the walk's speed unbroken)
        if (ult_cext(e)->status == st && ult_cext(e)->motion != m0 && ult_cext(e)->status_frame > 0) ult_ext(e)->motion_changed = 0;
        return;
    }
    return;
    }
    // the game's C++ calls the status's uniq process (global key 0x15, set by the status's init) with true once a frame, the lua's own system line with false
    g_call_arg = 1;
    run_line(w, e, f, st, LN_EXEC, FN_UNIQ, NULL);
    g_call_arg = -1;
}

// Ryu's and Ken's strength follows the special button's hold (FIGHTER_RYU_STATUS_WORK_ID_SPECIAL_COMMON_INT_STRENGTH 0x11000005; W 2, M 1, S 0): the strength is S for as long as the button
// stays down; a release within pad_release_w frames of the press makes it W, within the M limit M (the recordings: Hadoken tapped 2 ticks W, held 10 M, held 20 and 40 S, sp_ryu_strength; the
// native that writes it was not found, the M limit of the neutral special, 10, is read off that recording; claim ult.ryu.strength-hold). A script that reads the strength while the button is
// still down sees S: Shoryuken's frame-5 fire (KEN_SYORYUKEN_FIRE, S only) shows for an up special held 10 ticks and not for one held 4 (sp_ken_w1231_uphold; claim ult.ken.shoryuken-fire)
static void ryu_strength_hold(World *w, Entity *e, s32 st)
{
    if (st < UST_SPECIAL_N || st == UST_SPECIAL_LW || st >= 0x1F5) return;   // (the Focus Attack's int 5 is its saving level)
    const char *n = ult_char(w, e)->base.name;
    bool ryu = !strcmp(n, "ryu");
    if (!ryu && strcmp(n, "ken")) return;
    UltExt *x = ult_ext(e);
    // the half circle's status (SPECIAL_N2_COMMAND, the Shakunetsu Hadoken) writes STRENGTH_S at its start like the other commands' lua does and takes the hold's strength from either button: a tap is W,
    // a press held 10 ticks past the neutral special's pad_release_w is S (sp_ryu_w47a_c41236 / _b41236 / _c41236h; claim ult.ryu.shakunetsu)
    bool ok2 = false;
    bool n2 = st == (s32)ult_lua_cval("FIGHTER_RYU_STATUS_KIND_SPECIAL_N2_COMMAND", &ok2) && ok2;
    const u32 bm = n2 ? 0x3u : 0x2u;
    const UltPad *pd = &ult_cext(e)->pad;
    if (n2 && ult_cext(e)->status_frame <= 1 && !(pd->button & bm)) (void)ult_wk_set_int(x, 0x11000005u, 2);
    if (pd->button & bm) {   // (down: S until it is let go)
        (void)ult_wk_set_int(x, 0x11000005u, 0);
        return;
    }
    if (!(pd->release & bm)) return;   // (let go before: the strength stays)
    s32 age = pd->trig_age[n2 && (pd->release & 0x1u) ? 0 : 1] - 1;   // (the press's age on the last frame it was down)
    const char *pm = st == UST_SPECIAL_N || n2 ? "param_special_n" : st == UST_SPECIAL_S ? "param_special_s" : "param_special_hi";
    // (the jump and fall statuses of Shoryuken, 0x1F0 .. 0x1F3, are the up special's: its limits)
    if (st >= 0x1F0 && st <= 0x1F4) pm = "param_special_hi";
    if (st == 0x1ED || st == 0x1EE || st == 0x1EF) pm = "param_special_s";
    f32 lw = ult_vl(w, e, pm, "pad_release_w"), lm = !strcmp(pm, "param_special_hi") ? ult_vl(w, e, pm, "pad_release_m") : lw + 5.0F;
    (void)ult_wk_set_int(x, 0x11000005u, (f32)age > lm ? 0 : (f32)age > lw ? 1 : 2);
}

bool ult_lua_exec(World *w, Entity *e)
{
    LuaFighter *f = lua_of(w, e);
    s32 st = ult_cext(e)->status;
    if (!f || !in_scope(f, st)) return false;
    s32 m0 = ult_cext(e)->motion;
    ryu_strength_hold(w, e, st);
    run_line(w, e, f, st, LN_EXEC, 0, NULL);
    // Terry's back special (SPECIAL_B 494 / SPECIAL_B_COMMAND 495) has no start script that raises DECIDE_STRENGTH as the side special's does (frame 5 of special_f_start); the strength follows the
    // button the same way: a tap goes to special_b_attack_w (sp_dolly_air 547 .. 557; claim ult.dolly.b-strength)
    if ((st == 494 || st == 495) && ult_cext(e)->status_frame == 5) ult_dolly_decide(w, e);
    // a motion the status's exec changes (the walk's slow -> middle) comes before the motion's update of the same tick: it advances this tick (claim ult.motion.exec-change)
    if (ult_cext(e)->status == st && ult_cext(e)->motion != m0 && ult_cext(e)->status_frame > 0) ult_ext(e)->motion_changed = 0;
    if (st == UST_REBIRTH && ult_cext(e)->status == st) rebirth_check(w, e, f, true);
    if ((st >= UST_SPECIAL_N || uniq_has(st)) && ult_cext(e)->status == st) uniq_counters(w, e, f, st);
    // (Mario's FLUDD: the lua's own charge status counts FIGHTER_MARIO_INSTANCE_WORK_ID_INT_SPECIAL_LW_CHARGE once a frame, up to special_lw_charge_frame (80):
    // hits sp_mario_down's 80 frames; an earlier version added a second count for the pump weapon, claim ult.mario.fludd-charge)
    return true;
}

// The status's EXEC_STOP line (sv_set_status_func line 5): what runs in the frames of the fighter's own hit stop (claim ult.lua.exec-stop). false when it registers none.
bool ult_lua_exec_stop(World *w, Entity *e)
{
    LuaFighter *f = lua_of(w, e);
    s32 st = ult_cext(e)->status;
    if (!f || !in_scope(f, st) || st < 0 || st >= LUA_MAXST || !reg_fn(w, e, f, st, LN_EXEC_STOP)) return false;
    run_line(w, e, f, st, LN_EXEC_STOP, 0, NULL);
    return true;
}

bool ult_lua_main(World *w, Entity *e)
{
    LuaFighter *f = lua_of(w, e);
    s32 st = ult_cext(e)->status;
    if (!f || !in_scope(f, st)) return false;
    // the status system line's callbacks (the substatus, the jump's dive check ...), after the move; not on the tick the status began (its first frame
    // comes with the next act)
    if (ult_cext(e)->status_frame > 0) run_line(w, e, f, st, LN_EXEC, FN_SUB, NULL);
    if (st == UST_REBIRTH) rebirth_check(w, e, f, false);
    if (st == UST_REBIRTH && ult_cext(e)->next_status >= 0) return true;
    // (the status function ran the main once itself: sub_shift_status_main calls it; a hit stop that began in that tick keeps the status frame at 0 and the loop goes on in it: Charizard's
    // blown status adds its 1.2 five times through the stop, sp_plizardon_art 518 .. 522; claim ult.lua.main-in-stop-first; Squirtle's bounce, made by a hit after the main phase, does not: sp_pzenigame_ground 523)
    if (ult_cext(e)->status_frame == 0 && !(ult_cext(e)->stopped && ult_cext(e)->stop_age > 0 && (ult_cpp_stop_loop(w, e) || (ult_cext(e)->status == UST_ATTACK && ult_cext(e)->stopped_by_hit && ult_cext(e)->stop_damage == 0)))) return true;   // (the jab's main runs in the stop of a hit it made on its first frame too: check_100_count_button counts the edges there; claim ult.attack.jab-stop-count)
    run_line(w, e, f, st, LN_MAIN, FN_LOOP, NULL);
    // Ryu's / Ken's quarter circle out of the crouch: the game takes the command status from a Squat / SquatWait the lua mains do not ask (sp_ryu_cmd 487: SQUAT -> SPECIAL_S_COMMAND on the press);
    // the other statuses reach it through the common group's command check (global slot 0x3c). Claim ult.ryu.command-input
    if ((st == UST_SQUAT || st == UST_SQUAT_WAIT) && ult_cext(e)->status == st && ult_special_command(w, e)) return true;
    return true;
}

// ref: the status's MAP_CORRECTION line (LUA_SCRIPT_STATUS_FUNC_MAP_CORRECTION 8): the game calls it once a frame before the energies step. Only Kirby's Stone runs it so far: its air fall is set there
// (the gravity energy at -special_lw_stone_fall_max_speed, 4.5, the stop energy at rest; sp_kirby_air 1016, sp_kirby_stone_hit 420). Claim ult.kirby.stone-fall
bool ult_lua_map_correction(World *w, Entity *e)
{
    LuaFighter *f = lua_of(w, e);
    s32 st = ult_cext(e)->status;
    if (!f || st != 511 || strcmp(ult_char(w, e)->base.name, "kirby") || !in_scope(f, st) || !f->reg[st][8]) return false;
    bool ok = run_line(w, e, f, st, 8, 0, NULL);
    if (e->situation == SM_GROUND) ult_ext(e)->en[ULT_KE_GRAVITY].speed[1] = 0.0F;   // (the ground branch's event ends the fall: the gravity energy shows 0 from the tick after the landing, sp_kirby_air 1020)
    return ok;
}

// ref: the status's FIX_CAMERA line (LUA_SCRIPT_STATUS_FUNC_FIX_CAMERA 9), run once a frame by the game. Only Fire Fox's charge (SPECIAL_HI of Fox, Falco, Wolf: lua2cpp_fox fn_f3e0) runs it so far:
// at fire_rot_decide_frame it keeps the stick for the rush (IW_FLOAT_FIRE_DECIDE_STICK_X / _Y) and with |x| past 0.125 turns the fighter to it (Posture.set_stick_lr(0), update_rot_y_lr).
// Not run, the rush read a stick never kept and went the way he faced: pt_firefox_back_flat 370, the stick held back turns him (the game's facing 1 from status frame 29) and the ground
// rush goes that way (383: 3.8 to the right). The playtest 2026-12-19's "Fire Fox went left with the stick right"; claim ult.fox.firefox-decide
bool ult_lua_fix_camera(World *w, Entity *e)
{
    LuaFighter *f = lua_of(w, e);
    s32 st = ult_cext(e)->status;
    if (!f || st != UST_SPECIAL_HI) return false;
    const char *nm = ult_char(w, e)->base.name;
    if (strcmp(nm, "fox") && strcmp(nm, "falco") && strcmp(nm, "wolf")) return false;
    if (!in_scope(f, st) || !f->reg[st][9]) return false;
    return run_line(w, e, f, st, 9, 0, NULL);
}

// ref: the status's CHECK_ATTACK line (LUA_SCRIPT_STATUS_FUNC_CHECK_ATTACK 0xC): the game calls it for every contact of the fighter's attack (kind 1 a hit, 2 a shield); Cloud's Cross Slash raises
// STATUS_SPECIAL_S_FLAG_HIT_ATTACK in it, which its follow-up presses wait on (sp_cloud_hit 345). Claim ult.lua.check-attack
bool ult_lua_check_attack(World *w, Entity *e, bool shield)
{
    LuaFighter *f = lua_of(w, e);
    s32 st = ult_cext(e)->status;
    // Terry's Crack Shoot / Power Dunk (SPECIAL_LW_ATTACK 503): the game's C++ raises STATUS_SPECIAL_LW_WORK_FLAG_HIT on a hit (not a shield), which picks the longer landing (landing_frame_hit 28
    // where a miss has 20: sp_dolly_crack 396, the landing's rate 0.857); claim ult.dolly.lw-hit
    if (f && st == 503 && !shield && !strcmp(ult_char(w, e)->base.name, "dolly")) {
        bool ok;
        u32 id = ult_lua_cval("FIGHTER_DOLLY_STATUS_SPECIAL_LW_WORK_FLAG_HIT", &ok);
        if (ok) (void)ult_wk_set_flag(ult_ext(e), id, true);
    }
    if (!f || !in_scope(f, st) || st < 0 || st >= LUA_MAXST || !reg_fn(w, e, f, st, 12)) return false;
    g_call_kind = shield ? 2 : 1;
    bool ok = run_line(w, e, f, st, 12, 0, NULL);
    g_call_kind = 0;
    return ok;
}

void ult_lua_exit(World *w, Entity *e, s32 status, s32 next)
{
    LuaFighter *f = lua_of(w, e);
    if (!f || !in_scope(f, status)) return;
    g_exit_next = next;
    run_line(w, e, f, status, LN_END, 0, NULL);
    run_line(w, e, f, status, LN_EXIT, 0, NULL);   // (the status's exit line: the uniq process's exit, e.g. the ledge statuses' leave_cliff)
    g_exit_next = -1;
}

// --- weapon agents (research/ultimate/status_interpreter.md section 26a) --------------------------------------------------
// A weapon's own statuses are lua of its agent ("wario_wariobike"), compiled into its fighter's module and registered by the same set-up code; a weapon article
// runs them through its own LuaFighter (the module's images again, the agent made by the name's hash). The engine's article model supplies what the game's C++
// does around them (kinetic types, the ground, the rider: ult_lua_wpn.c's natives call the hooks of ult_article.h). The pod (the agent object's changes) is the article's.

// The agent of an article's weapon when its fighter is on the interpreter (ULT_LUA), else NULL.
static LuaFighter *wpn_of(World *w, const Entity *art)
{
    const char *module, *agent;
    if (!ult_article_agent(w, art, &module, &agent) || !(env_selected(module) || pickel_default(module))) return NULL;
    LuaFighter *f = find_agent(module, agent);
    return f && f->ok ? f : NULL;
}

// The status's pre line (init_settings: the keep masks into *keep), run when the article changes status.
bool ult_lua_wpn_pre(World *w, Entity *art, s32 status, u32 *keep)
{
    LuaFighter *f = wpn_of(w, art);
    if (!f) return false;
    UltLuaPod *pod = &ult_art(art)->lua;
    if (!pod->on) pod_init(pod);
    pod->keep_flags = pod->keep_ints = pod->keep_floats = 0;
    {   // (as the fighter's: the new status starts without the last one's loop or callbacks)
        int k = 0;
        for (int i = 0; i < pod->nkv; i++)
            if (!((pod->kv[i].mem == 1 && pod->kv[i].key == LINE_STATUS + 1) || (pod->kv[i].mem == 0 && pod->kv[i].key >= 0x12 && pod->kv[i].key <= 0x15))) pod->kv[k++] = pod->kv[i];
        pod->nkv = (u8)k;
    }
    if (!run_line(w, art, f, status, LN_PRE, 0, NULL)) return false;
    if (keep) *keep = pod->keep_flags | pod->keep_ints | pod->keep_floats;
    return true;
}

// The status's init and main lines (the main shifts to its loop: fastshift).
bool ult_lua_wpn_enter(World *w, Entity *art, s32 status)
{
    LuaFighter *f = wpn_of(w, art);
    if (!f) return false;
    run_line(w, art, f, status, LN_INIT, 0, NULL);
    run_line(w, art, f, status, LN_MAIN, 0, NULL);
    return true;
}

// Each update after the status's first: its exec line, the substatus callback and the loop the main shifted to.
bool ult_lua_wpn_loop(World *w, Entity *art)
{
    LuaFighter *f = wpn_of(w, art);
    if (!f) return false;
    s32 st = ult_cart(art)->status;
    run_line(w, art, f, st, LN_EXEC, 0, NULL);
    run_line(w, art, f, st, LN_EXEC, FN_SUB, NULL);
    run_line(w, art, f, st, LN_MAIN, FN_LOOP, NULL);
    return true;
}

void ult_lua_wpn_exit(World *w, Entity *art, s32 status, s32 next)
{
    LuaFighter *f = wpn_of(w, art);
    if (!f) return;
    g_exit_next = next;
    run_line(w, art, f, status, LN_END, 0, NULL);
    run_line(w, art, f, status, LN_EXIT, 0, NULL);
    g_exit_next = -1;
}

// --- the common statuses (ult_status.c's hooks) ---------------------------------------------------------------------

bool ult_lua_common_has(const World *w, const Entity *e, s32 status)
{
    LuaFighter *f = lua_of(w, e);
    if (ult_cext(e)->dmg_hand && dmg_hand_status(status)) return false;   // (an electric hit's status: the hand port's)
    return f && common_status(status) && status < LUA_MAXST && f->reg[status][LN_MAIN] && !xgame_grab(w, status);
}

// The Dead status's init runs interpreted for this fighter (ult_lua_enter's scope; Steve's common statuses stay his hand port's by default): its KO blast and
// sounds come from there, so the presentation's hand-made ones stand aside (claim ult.dead.area-out)
bool ult_lua_runs_dead(const World *w, const Entity *e)
{
    LuaFighter *f = lua_of(w, e);
    return f && ult_lua_common_has(w, e, UST_DEAD) && in_scope_raw(f, UST_DEAD);
}

// --- the damage statuses' lines the engine drives around a hit stop (phase 4) ---------------------------------------------------

// Line 5 (EXEC_STOP) on each frame of a stop, line 6 (EXEC_POST) after the frame's main, line 14 (LEAVE_STOP, two L2CValue arguments) on the stop's last frame.
bool ult_lua_stop_line(World *w, Entity *e, int line)
{
    LuaFighter *f = lua_of(w, e);
    s32 st = ult_cext(e)->status;
    if (!f || !in_scope(f, st) || st < 0 || st >= LUA_MAXST || !reg_fn(w, e, f, st, line)) return false;
    if (line == LN_LEAVE_STOP) {
        g_call_nvals = 2;
        g_call_vals[0].type = L2C_BOOL, g_call_vals[0].raw = 1;
        g_call_vals[1].type = L2C_BOOL, g_call_vals[1].raw = 1;   // (the wrapper at the registered address passes its second argument on as both of leave_stop's: true)
    }
    bool ok = run_line(w, e, f, st, line, 0, NULL);
    g_call_nvals = 0;
    return ok;
}
