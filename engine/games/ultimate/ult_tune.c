// ult_tune.c — lab-mode parameter commits for Ultimate (ult_tune.h; the model is melee_tune.c).
#include "ult_tune.h"

#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm_pack.h"
#include "sm_param.h"
#include "sm_script.h"
#include "sm_sim.h"
#include "ult_acmd.h"
#include "ult_fighters.h"
#include "ult_fighter.h"
#include "ult_hash.h"

// --- fighter_param: the allow-list -------------------------------------------------------------------------------------------
// The physics and timing values of fighter_param_table the sim reads through ult_fp. The index of a key is the position here: never
// reorder or remove, append at the end. A float runs through [lo, hi]; a count is a whole number. The sim floor is deliberately
// wide (the panel offers ranges around the shipped value); what is left out is a value the sim cannot take an edit of: scales and
// offsets baked into the model at spawn, enumerations, flags, camera, effect and sound values, and the combo counts.
typedef struct FpDef { const char *name; f32 lo, hi; bool whole; } FpDef;
static const FpDef kFp[] = {
    { "walk_accel_mul", 0, 10, false },          { "walk_accel_add", 0, 10, false },          { "walk_speed_max", 0, 20, false },
    { "walk_slow_speed_mul", 0, 10, false },     { "walk_middle_ratio", 0, 10, false },       { "walk_fast_ratio", 0, 10, false },
    { "ground_brake", 0, 10, false },            { "dash_speed", 0, 20, false },              { "run_accel_mul", 0, 10, false },
    { "run_accel_add", 0, 10, false },           { "run_speed_max", 0, 20, false },           { "jump_squat_frame", 1, 60, true },
    { "jump_speed_x", 0, 20, false },            { "jump_speed_x_mul", 0, 10, false },        { "jump_speed_x_max", 0, 20, false },
    { "jump_aerial_speed_x_mul", 0, 10, false }, { "jump_initial_y", 0, 200, false },         { "jump_y", 1, 300, false },
    { "mini_jump_y", 0, 300, false },            { "jump_aerial_y", 0, 300, false },          { "air_accel_x_mul", 0, 10, false },
    { "air_accel_x_add", 0, 10, false },         { "air_speed_x_stable", 0, 20, false },      { "air_brake_x", 0, 10, false },
    { "air_accel_y", 0.001F, 5, false },         { "air_speed_y_stable", 0, 30, false },      { "damage_fly_top_air_accel_y", 0, 5, false },
    { "damage_fly_top_speed_y_stable", 0, 30, false }, { "air_brake_y", 0, 10, false },       { "dive_speed_y", 0, 30, false },
    { "weight", 1, 1000, false },                { "air_ground_speed_brake", 0, 10, false },  { "landing_attack_air_frame_n", 0, 120, false },
    { "landing_attack_air_frame_f", 0, 120, false }, { "landing_attack_air_frame_b", 0, 120, false }, { "landing_attack_air_frame_hi", 0, 120, false },
    { "landing_attack_air_frame_lw", 0, 120, false }, { "landing_frame_light", 0, 120, false }, { "landing_frame", 0, 120, false },
    { "landing_heavy_frame", 0, 120, true },     { "shield_radius", 0, 60, false },           { "shield_break_y", 0, 300, false },
    { "guard_speed_limit", 0, 20, false },       { "jostle_front", 0, 30, false },            { "jostle_back", 0, 30, false },
    { "jostle_weight", 0, 100, false },          { "cliff_jump_x_speed", 0, 20, false },      { "cliff_jump_y", 0, 300, false },
    { "attack_s4_smash_hold_attack_up", 0, 10, false }, { "attack_s4_hold_frame", 1, 600, true },     { "attack_s4_hold_keep_frame", 1, 600, true },
    { "attack_hi4_smash_hold_attack_up", 0, 10, false }, { "attack_hi4_hold_frame", 1, 600, true },   { "attack_hi4_hold_keep_frame", 1, 600, true },
    { "attack_lw4_smash_hold_attack_up", 0, 10, false }, { "attack_lw4_hold_frame", 1, 600, true },   { "attack_lw4_hold_keep_frame", 1, 600, true },
    { "attack_4_hold_scale", 0, 10, false },     { "jump_count_max", 1, 8, true },            { "tread_jump_speed_y_mul", 0, 10, false },
    { "tread_mini_jump_speed_y_mul", 0, 10, false }, { "tread_fall_recovery_frame", 0, 240, true }, { "special_s_brake", 0, 10, false },
    { "wind_resistance", 0, 10, false },         { "passive_wall_x_speed", 0, 20, false },    { "passive_wall_jump_x_speed", 0, 20, false },
    { "passive_wall_jump_y_speed", 0, 20, false }, { "wall_jump_enable_x_speed", 0, 20, false }, { "passive_ceil_x_speed", 0, 20, false },
    { "fly_speed_y_mul", 0, 10, false },         { "escape_air_landing_frame", 0, 240, true },
};
enum { FP_N = (int)(sizeof kFp / sizeof kFp[0]) };

typedef struct FpHash { u64 hash; u32 idx; } FpHash;
static FpHash s_fph[FP_N];
static bool s_fph_ready;

static int fph_cmp(const void *a, const void *b)
{
    const FpHash *x = a, *y = b;
    return x->hash < y->hash ? -1 : x->hash > y->hash;
}

static void fp_init(void)
{
    if (s_fph_ready) return;
    for (u32 i = 0; i < FP_N; i++) s_fph[i] = (FpHash){ ult_hash40(kFp[i].name), i };
    qsort(s_fph, FP_N, sizeof s_fph[0], fph_cmp);
    s_fph_ready = true;
}

static bool fp_find(u64 hash, u32 *idx)
{
    fp_init();
    u32 lo = 0, hi = FP_N;
    while (lo < hi) {
        u32 mid = (lo + hi) / 2;
        if (s_fph[mid].hash < hash) lo = mid + 1;
        else hi = mid;
    }
    if (lo < FP_N && s_fph[lo].hash == hash) return *idx = s_fph[lo].idx, true;
    return false;
}

static f32 clamp_whole(f32 v, f32 lo, f32 hi, bool whole)
{
    if (v < lo) v = lo;
    if (v > hi) v = hi;
    if (whole) v = (f32)(s32)(v + (v < 0.0F ? -0.5F : 0.5F));
    return v;
}

static bool fp_check(u32 i, f32 *v)
{
    if (i >= FP_N) return false;
    *v = clamp_whole(*v, kFp[i].lo, kFp[i].hi, kFp[i].whole);
    return true;
}

static bool fp_name(u32 i, char *out, size_t cap)
{
    if (i >= FP_N) return false;
    snprintf(out, cap, "ult.fp.%s", kFp[i].name);
    return true;
}

static bool fp_index(const char *name, u32 *i)
{
    if (strncmp(name, "ult.fp.", 7)) return false;
    for (u32 k = 0; k < FP_N; k++)
        if (!strcmp(kFp[k].name, name + 7)) return *i = k, true;
    return false;
}

// --- owners: the fighter's kind -----------------------------------------------------------------------------------------------
static bool owner_name(u32 kind, char *out, size_t cap)
{
    if (kind >= ULT_NKINDS) return false;
    snprintf(out, cap, "%s", kUltKindNames[kind]);
    return true;
}

static bool owner_index(const char *text, u32 *kind)
{
    for (u32 i = 0; i < ULT_NKINDS; i++)
        if (!strcmp(kUltKindNames[i], text)) return *kind = i, true;
    return false;
}

// --- vl.prc: keys folded to 24 bits, and the registry of what each came from ---------------------------------------------------
// (the multiplier was picked so that no two of the 67237 vl.prc values of the 94 fighters of 13.0.2 share a fold within one fighter: the golden-ratio
// constant left five pairs, in Sonic, Alolan Whip's Incineroar, Min Min and Steve; another version's data may collide, which two edits then share)
static u32 vl_fold(u64 key) { return (u32)((key * 0x9E37D9B97F4A7EEFull) >> 40); }

static bool vl_check(u32 index, f32 *v)
{
    (void)index;
    *v = clamp_whole(*v, -1000.0F, 1000.0F, false);
    return true;
}

// Registry: the loader notes each vl entry's group, row and name as it builds a fighter's table (many fighters share names). It is
// presentation only (names for the panel and pack files): a step never reads it. Append-only and guarded by a spin lock (a loader
// thread writes while the panel reads).
typedef struct VlName { u64 group, name; u32 index, row; } VlName;
enum { VL_CAP = 1 << 17, VL_HASH = 1 << 18 };
static VlName *s_vln;   // allocated at first use
static u32 *s_vlh;      // open addressing: entry + 1
static u32 s_vln_n;
static atomic_flag s_vln_lock = ATOMIC_FLAG_INIT;

static void lock(void) { while (atomic_flag_test_and_set_explicit(&s_vln_lock, memory_order_acquire)) { } }
static void unlock(void) { atomic_flag_clear_explicit(&s_vln_lock, memory_order_release); }

static u64 vl_row_group(u64 group, u32 row) { return row ? group ^ ((u64)row * 0x9E3779B97F4A7C15ull) : group; }

void ult_tune_vl_note(u64 group, u32 row, u64 name, u64 key)
{
    lock();
    if (!s_vln) {
        s_vln = calloc(VL_CAP, sizeof *s_vln);
        s_vlh = calloc(VL_HASH, sizeof *s_vlh);
    }
    if (s_vln && s_vlh && s_vln_n < VL_CAP) {
        const u32 idx = vl_fold(key);   // (keyed by the fold: two keys that share one share a name, the first noted)
        u32 h = (idx * 2654435761u) & (VL_HASH - 1);
        bool seen = false;
        for (u32 n = 0; n < VL_HASH && s_vlh[h]; n++, h = (h + 1) & (VL_HASH - 1))
            if (s_vln[s_vlh[h] - 1].index == idx) {
                seen = true;
                break;
            }
        if (!seen) {
            s_vln[s_vln_n] = (VlName){ group, name, idx, row };
            s_vlh[h] = ++s_vln_n;
        }
    }
    unlock();
}

static const char *label_of(u64 h, char *buf, size_t n)
{
    const UltGame *g = ult_loader();
    const char *l = g && g->labels ? ult_label(g->labels, h) : NULL;
    if (l) return l;
    snprintf(buf, n, "0x%llx", (unsigned long long)h);
    return buf;
}

// A script's name for people: the module names the ones its labels lack "0x<hash40>".
static void script_label(const char *name, char *out, size_t cap)
{
    char tmp[24];
    if (name && name[0] == '0' && name[1] == 'x') {
        const UltGame *g = ult_loader();
        const char *l = g && g->labels ? ult_label(g->labels, strtoull(name, NULL, 16)) : NULL;
        if (l) return (void)snprintf(out, cap, "%s", l);
    }
    snprintf(out, cap, "%s", name ? name : (snprintf(tmp, sizeof tmp, "?"), tmp));
}

static bool vl_text(const VlName *p, char *out, size_t cap)
{
    char a[40], b[40];
    if (p->row) snprintf(out, cap, "ult.vl.%s.r%u.%s", label_of(p->group, a, sizeof a), (unsigned)p->row, label_of(p->name, b, sizeof b));
    else snprintf(out, cap, "ult.vl.%s.%s", label_of(p->group, a, sizeof a), label_of(p->name, b, sizeof b));
    return true;
}

static bool vl_name(u32 index, char *out, size_t cap)
{
    bool ok = false;
    lock();
    if (s_vln && s_vlh) {
        u32 h = (index * 2654435761u) & (VL_HASH - 1);
        for (u32 n = 0; n < VL_HASH && s_vlh[h] && !ok; n++, h = (h + 1) & (VL_HASH - 1))
            if (s_vln[s_vlh[h] - 1].index == index) ok = vl_text(&s_vln[s_vlh[h] - 1], out, cap);
    }
    unlock();
    return ok;
}

static u64 name_key(const char *s, size_t n)
{
    char tmp[96];
    if (n >= sizeof tmp) n = sizeof tmp - 1;
    memcpy(tmp, s, n), tmp[n] = 0;
    return tmp[0] == '0' && tmp[1] == 'x' ? strtoull(tmp, NULL, 16) : ult_hash40(tmp);
}

// "ult.vl.<group>[.r<row>].<name>" back to the key's fold.
static bool vl_index(const char *name, u32 *index)
{
    if (strncmp(name, "ult.vl.", 7)) return false;
    const char *g = name + 7, *d = strchr(g, '.');
    if (!d || d == g) return false;
    const char *rest = d + 1;
    u32 row = 0;
    if (rest[0] == 'r' && rest[1] >= '0' && rest[1] <= '9') {
        char *end;
        unsigned long r = strtoul(rest + 1, &end, 10);
        if (*end == '.' && r > 0 && r < 1000) row = (u32)r, rest = end + 1;
    }
    if (!*rest || strchr(rest, '.')) return false;
    u64 key = ult_vl_key(vl_row_group(name_key(g, (size_t)(d - g)), row), name_key(rest, strlen(rest)));
    return *index = vl_fold(key), true;
}

// --- ATTACK arguments ---------------------------------------------------------------------------------------------------------
typedef struct MvDef { const char *name; u8 arg; f32 lo, hi; bool whole; } MvDef;
// (macros::ATTACK's argument numbers: ult_hit.c ult_attack_op)
static const MvDef kMv[ULT_MV_SLOTS] = {
    { "damage", 4, 0, 999, false },   { "angle", 5, -720, 720, true },   { "kbg", 6, 0, 999, true },      { "wkb", 7, 0, 999, true },
    { "bkb", 8, 0, 999, true },       { "size", 9, 0, 200, false },      { "x", 10, -200, 200, false },   { "y", 11, -200, 200, false },
    { "z", 12, -200, 200, false },    { "x2", 13, -200, 200, false },    { "y2", 14, -200, 200, false },  { "z2", 15, -200, 200, false },
    { "hitlag", 16, 0, 10, false },   { "sdi", 17, 0, 10, false },       { "shield_damage", 21, -100, 100, true }, { "trip", 22, -1, 1, false },
};

const char *ult_tune_mv_name(u32 slot) { return slot < ULT_MV_SLOTS ? kMv[slot].name : "?"; }

bool ult_tune_mv_range(u32 slot, f32 *lo, f32 *hi, bool *whole)
{
    if (slot >= ULT_MV_SLOTS) return false;
    *lo = kMv[slot].lo, *hi = kMv[slot].hi, *whole = kMv[slot].whole;
    return true;
}

static bool mv_check(u32 index, f32 *v)
{
    u32 slot = index & 15u;
    if ((index >> 4) >= (1u << 20)) return false;
    *v = clamp_whole(*v, kMv[slot].lo, kMv[slot].hi, kMv[slot].whole);
    return true;
}

static bool mv_name(u32 index, char *out, size_t cap)
{
    snprintf(out, cap, "ult.move.%x.%s", (unsigned)(index >> 4), kMv[index & 15u].name);
    return true;
}

static bool mv_index(const char *name, u32 *index)
{
    if (strncmp(name, "ult.move.", 9)) return false;
    char *end;
    unsigned long ord = strtoul(name + 9, &end, 16);
    if (end == name + 9 || *end != '.' || ord >= (1ul << 20)) return false;
    for (u32 s = 0; s < ULT_MV_SLOTS; s++)
        if (!strcmp(end + 1, kMv[s].name)) return *index = (u32)ord << 4 | s, true;
    return false;
}

// A fighter's ATTACK events, built the first time something asks (the scripts never change in a match; the table is a function of
// the fighter's scripts alone, so every peer builds the same one).
typedef struct Ev {
    const Script *sc;
    const u32 *args;   // &words[pc + 2], the pointer the script op hands out
    u32 pc, sid;
    bool abs;          // ATTACK_ABS (a throw's hit: kind, id, damage, angle, kbg, fkb, bkb): the first five slots, its arguments one earlier
} Ev;

// The argument of an event's slot: -1 when the event has none (an ATTACK_ABS has only the damage and knockback)
static int ev_arg(const Ev *ev, u32 slot)
{
    if (slot >= ULT_MV_SLOTS) return -1;
    if (!ev->abs) return kMv[slot].arg;
    return slot <= ULT_MV_BKB ? kMv[slot].arg - 1 : -1;
}

static int ev_cmp(const void *a, const void *b)
{
    const Ev *x = a, *y = b;
    int c = strcmp(x->sc->name ? x->sc->name : "", y->sc->name ? y->sc->name : "");
    if (c) return c;
    if (x->sid != y->sid) return x->sid < y->sid ? -1 : 1;
    return x->pc < y->pc ? -1 : x->pc > y->pc;
}

typedef struct PtrOrd { const u32 *p; u32 ord; } PtrOrd;

static int po_cmp(const void *a, const void *b)
{
    const PtrOrd *x = a, *y = b;
    return x->p < y->p ? -1 : x->p > y->p;
}

typedef struct EvTab {
    u32 n;
    Ev *ev;           // by ordinal
    u32 *byptr;       // ordinals sorted by args pointer
} EvTab;

static u32 crc_s(const char *s) { return ult_crc32(s, strlen(s)); }

static void ev_scan(const World *w, ScriptId id, Ev **v, u32 *n, u32 *cap)
{
    const Script *sc = id ? world_script(w, id) : NULL;
    if (!sc) return;
    static u32 c_attack, c_ignore, c_abs;
    if (!c_attack) c_attack = crc_s("macros::ATTACK"), c_ignore = crc_s("macros::ATTACK_IGNORE_THROW"), c_abs = crc_s("macros::ATTACK_ABS");
    for (u32 p = 0; p < sc->nwords;) {
        u32 hdr = sc->words[p], na = SM_SCRIPT_NARGS(hdr);
        if (p + 1 + na > sc->nwords) break;
        if (SM_SCRIPT_OP(hdr) == SOP_GAME && na >= 2 + 3 && sc->words[p + 1] == ULT_SOP_HITBOX && (sc->words[p + 2] == c_attack || sc->words[p + 2] == c_ignore || sc->words[p + 2] == c_abs)) {
            if (*n == *cap) {
                *cap = *cap ? *cap * 2 : 256;
                *v = realloc(*v, *cap * sizeof **v);
            }
            (*v)[(*n)++] = (Ev){ sc, &sc->words[p + 2], p, id, sc->words[p + 2] == c_abs };
        }
        p += 1 + na;
    }
}

static const EvTab *ev_tab(const World *w, const UltChar *c)
{
    UltChar *m = (UltChar *)c;   // (a cache of immutable data, built once; not sim state. The sim and the panel may ask at the same time: one builds, under the lock)
    EvTab *have = __atomic_load_n((EvTab **)&m->tev, __ATOMIC_ACQUIRE);
    if (have) return have;
    lock();
    have = __atomic_load_n((EvTab **)&m->tev, __ATOMIC_ACQUIRE);
    if (have) return unlock(), have;
    EvTab *t = calloc(1, sizeof *t);
    u32 cap = 0, n = 0;
    Ev *v = NULL;
    for (u32 i = 0; i < c->nmotions; i++) ev_scan(w, c->motions[i].game, &v, &n, &cap);
    for (u32 i = 0; i < c->nascripts; i++)
        if (c->ascripts[i].category == ULT_CAT_GAME) ev_scan(w, c->ascripts[i].script, &v, &n, &cap);
    // the same script reached twice (two motions play it) is one set of events
    qsort(v, n, sizeof *v, ev_cmp);
    u32 k = 0;
    for (u32 i = 0; i < n; i++)
        if (!k || v[i].args != v[k - 1].args) v[k++] = v[i];
    t->n = k, t->ev = v;
    t->byptr = malloc((k ? k : 1) * sizeof *t->byptr);
    PtrOrd *po = malloc((k ? k : 1) * sizeof *po);   // the ordinals by args pointer, for the lookup from a script op
    for (u32 i = 0; i < k; i++) po[i] = (PtrOrd){ v[i].args, i };
    qsort(po, k, sizeof *po, po_cmp);
    for (u32 i = 0; i < k; i++) t->byptr[i] = po[i].ord;
    free(po);
    __atomic_store_n((EvTab **)&m->tev, t, __ATOMIC_RELEASE);
    unlock();
    return t;
}

static s32 ev_ord_of(const EvTab *t, const u32 *args)
{
    u32 lo = 0, hi = t->n;
    while (lo < hi) {
        u32 mid = (lo + hi) / 2;
        if (t->ev[t->byptr[mid]].args < args) lo = mid + 1;
        else hi = mid;
    }
    return lo < t->n && t->ev[t->byptr[lo]].args == args ? (s32)t->byptr[lo] : -1;
}

void ult_tune_free(UltChar *c)
{
    EvTab *t = (EvTab *)c->tev;
    if (!t) return;
    free(t->ev);
    free(t->byptr);
    free(t);
    c->tev = NULL;
}

// --- the lookup shared by the three accessors ---------------------------------------------------------------------------------
static inline bool any_edit(const World *w, const SmPack **pk)
{
    *pk = sim_ofc(w)->pack;
    return w->params.n || (*pk && (*pk)->n);
}

static bool find_value(const World *w, const SmPack *pk, u32 key, u32 kind, f32 *out)
{
    if (w->params.n && sm_param_committed(&w->params, key, kind, out)) return true;
    return pk && pk->n && sm_pack_find(pk, key, kind, out);
}

static u32 lab_ctx(const Entity *e)
{
    return e && e->kind == SM_KIND_FIGHTER && e->fighter.port >= 0 && e->fighter.port < SM_PARAM_PLAYERS
               ? sm_param_ctx((u32)e->fighter.port, (u32)ult_cext(e)->status)
               : 0;
}

static void note_label(SmParamId id, const char *text)
{
    if (sm_param_has_label(id)) return;
    sm_param_set_label(id, text);
}

f32 ult_tune_fp(const World *w, const Entity *e, const UltChar *c, u64 hash, f32 v)
{
    const SmPack *pk;
    const bool edit = any_edit(w, &pk);
    if (!edit && !sm_param_on) return v;
    u32 i;
    if (!fp_find(hash, &i)) return v;
    const u32 kind = (u32)c->base.kind, key = SM_PK(SM_PK_ULT_FP, i);
    f32 o;
    if (edit && find_value(w, pk, key, kind, &o)) {
        f32 q = o;
        if (fp_check(i, &q)) v = q;
    }
    if (sm_param_on) {
        SmParamId id = sm_param_id(SM_PARAM_GAME_ULTIMATE, kind, SM_PK_ULT_FP, i);
        sm_param_note_in(id, (u32)w->tick, v, lab_ctx(e));
        note_label(id, kFp[i].name);
    }
    return v;
}

f32 ult_tune_vl(const World *w, const Entity *e, const UltChar *c, u64 key, f32 v)
{
    const SmPack *pk;
    const bool edit = any_edit(w, &pk);
    if (!edit && !sm_param_on) return v;
    const u32 kind = (u32)c->base.kind, index = vl_fold(key), k = SM_PK(SM_PK_ULT_VL, index);
    f32 o;
    if (edit && find_value(w, pk, k, kind, &o)) {
        f32 q = o;
        if (vl_check(index, &q)) v = q;
    }
    if (sm_param_on) {
        SmParamId id = sm_param_id(SM_PARAM_GAME_ULTIMATE, kind, SM_PK_ULT_VL, index);
        sm_param_note_in(id, (u32)w->tick, v, lab_ctx(e));
        if (!sm_param_has_label(id)) {
            char nm[120];
            if (vl_name(index, nm, sizeof nm)) note_label(id, nm + 7);
        }
    }
    return v;
}

f32 ult_tune_move(const World *w, const Entity *e, const u32 *args, u32 slot, f32 base)
{
    const SmPack *pk;
    const bool edit = any_edit(w, &pk);
    if (!edit && !sm_param_on) return base;
    const UltChar *c = ult_char(w, e);
    const EvTab *t = ev_tab(w, c);
    s32 ord = ev_ord_of(t, args);
    if (ord < 0 || ev_arg(&t->ev[ord], slot) < 0) return base;
    const u32 kind = (u32)c->base.kind, index = (u32)ord << 4 | slot, key = SM_PK(SM_PK_ULT_MOVE, index);
    f32 v = base, o;
    if (edit && find_value(w, pk, key, kind, &o)) {
        f32 q = o;
        if (mv_check(index, &q)) v = q;
    }
    if (sm_param_on) {
        SmParamId id = sm_param_id(SM_PARAM_GAME_ULTIMATE, kind, SM_PK_ULT_MOVE, index);
        sm_param_note_in(id, (u32)w->tick, v, lab_ctx(e));
        if (!sm_param_has_label(id)) {
            char nm[80], label[128];
            script_label(t->ev[ord].sc->name, nm, sizeof nm);
            snprintf(label, sizeof label, "%s #%d %s", nm, (int)ord, kMv[slot].name);
            note_label(id, label);
        }
    }
    return v;
}

void ult_tune_action(const World *w, const Entity *e, s32 status)
{
    if (!sm_param_on || e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_ULTIMATE || e->fighter.port < 0) return;
    char tmp[24];
    const char *nm = ult_status_label(status);
    if (!nm) snprintf(tmp, sizeof tmp, "status 0x%x", (unsigned)status), nm = tmp;
    sm_param_action(SM_PARAM_GAME_ULTIMATE, (u32)e->fighter.port, (u32)ult_char(w, e)->base.kind, (u32)status, nm, (u32)w->tick);
}

void ult_tune_register(void)
{
    static const SmParamKeySpace fp = { fp_check, fp_name, fp_index, owner_name, owner_index };
    static const SmParamKeySpace vl = { vl_check, vl_name, vl_index, owner_name, owner_index };
    static const SmParamKeySpace mv = { mv_check, mv_name, mv_index, owner_name, owner_index };
    sm_param_keyspace_register(SM_PK_ULT_FP, &fp);
    sm_param_keyspace_register(SM_PK_ULT_VL, &vl);
    sm_param_keyspace_register(SM_PK_ULT_MOVE, &mv);
    fp_init();
}

// --- browsing -----------------------------------------------------------------------------------------------------------------
bool ult_tune_fighter_info(const World *w, const Entity *e, u32 *kind, const char **name)
{
    if (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_ULTIMATE) return false;
    s32 k = ult_char(w, e)->base.kind;
    if (k < 0 || k >= ULT_NKINDS) return false;
    *kind = (u32)k, *name = kUltKindNames[k];
    return true;
}

u32 ult_tune_fp_count(void) { return FP_N; }

bool ult_tune_fp_info(u32 i, const char **name, bool *whole, f32 *lo, f32 *hi)
{
    if (i >= FP_N) return false;
    *name = kFp[i].name, *whole = kFp[i].whole, *lo = kFp[i].lo, *hi = kFp[i].hi;
    return true;
}

static const UltParamKV *kv_get(const UltParamKV *t, u32 n, u64 h)
{
    u32 lo = 0, hi = n;
    while (lo < hi) {
        u32 mid = (lo + hi) / 2;
        if (t[mid].hash < h) lo = mid + 1;
        else hi = mid;
    }
    return lo < n && t[lo].hash == h ? &t[lo] : NULL;
}

bool ult_tune_fp_has(const World *w, const Entity *e, u32 i)
{
    const UltChar *c = ult_char(w, e);
    return i < FP_N && kv_get(c->fp, c->nfp, ult_hash40(kFp[i].name));
}

f32 ult_tune_fp_shipped(const World *w, const Entity *e, u32 i)
{
    const UltChar *c = ult_char(w, e);
    const UltParamKV *p = i < FP_N ? kv_get(c->fp, c->nfp, ult_hash40(kFp[i].name)) : NULL;
    return p ? p->value : 0.0F;
}

f32 ult_tune_fp_now(const World *w, const Entity *e, u32 i)
{
    const UltChar *c = ult_char(w, e);
    const UltParamKV *p = i < FP_N ? kv_get(c->fp, c->nfp, ult_hash40(kFp[i].name)) : NULL;
    if (!p) return 0.0F;
    bool on = sm_param_on;
    sm_param_on = false;   // (a look, not a read)
    f32 v = ult_tune_fp(w, e, c, p->hash, p->value);
    sm_param_on = on;
    return v;
}

u32 ult_tune_vl_count(const World *w, const Entity *e) { return ult_char(w, e)->nvl; }

bool ult_tune_vl_entry(const World *w, const Entity *e, u32 i, char *name, size_t cap, u32 *index, f32 *shipped, f32 *now)
{
    const UltChar *c = ult_char(w, e);
    if (i >= c->nvl) return false;
    const UltParamKV *p = &c->vl[i];
    *index = vl_fold(p->hash);
    if (!vl_name(*index, name, cap)) snprintf(name, cap, "ult.vl.0x%x", (unsigned)*index);
    *shipped = p->value;
    bool on = sm_param_on;
    sm_param_on = false;
    *now = ult_tune_vl(w, e, c, p->hash, p->value);
    sm_param_on = on;
    return true;
}

u32 ult_tune_ev_count(const World *w, const Entity *e) { return ev_tab(w, ult_char(w, e))->n; }

static bool ev_numeric(const u32 *args, int arg)
{
    u32 tag = args[3 + 2 * arg] >> 24;
    return tag == ULT_ARG_INT || tag == ULT_ARG_FLOAT || tag == ULT_ARG_CONST;
}

static f32 ev_literal(const u32 *args, int arg)
{
    u32 i = 3 + 2 * arg, tag = args[i] >> 24, lo = args[i + 1];
    f32 f;
    if (tag == ULT_ARG_FLOAT) return memcpy(&f, &lo, 4), f;
    return (f32)(s32)lo;
}

bool ult_tune_ev_info(const World *w, const Entity *e, u32 ordinal, UltTuneEv *out)
{
    const EvTab *t = ev_tab(w, ult_char(w, e));
    if (ordinal >= t->n) return false;
    const Ev *ev = &t->ev[ordinal];
    memset(out, 0, sizeof *out);
    out->script = ev->sc->name ? ev->sc->name : "?";
    script_label(out->script, out->label, sizeof out->label);
    out->pc = ev->pc;
    out->abs = ev->abs;
    out->hitbox = ev->args[3 + 2 * (ev->abs ? 2 : 1) + 1];
    const u32 nargs = SM_SCRIPT_NARGS(ev->sc->words[ev->pc]) - 1;   // (the op's words after the class word: the call's)
    for (u32 s = 0; s < ULT_MV_SLOTS; s++) {
        const int arg = ev_arg(ev, s);
        if (arg < 0 || 3 + 2 * (u32)arg + 1 >= nargs) continue;   // the event is shorter (an x2 the script does not give)
        if (!ev_numeric(ev->args, arg)) continue;
        out->has[s] = 1, out->base[s] = ev_literal(ev->args, arg);
    }
    return true;
}

f32 ult_tune_ev_now(const World *w, const Entity *e, u32 ordinal, u32 slot)
{
    UltTuneEv ev;
    if (slot >= ULT_MV_SLOTS || !ult_tune_ev_info(w, e, ordinal, &ev) || !ev.has[slot]) return 0.0F;
    const EvTab *t = ev_tab(w, ult_char(w, e));
    bool on = sm_param_on;
    sm_param_on = false;
    f32 v = ult_tune_move(w, e, t->ev[ordinal].args, slot, ev.base[slot]);
    sm_param_on = on;
    return v;
}

bool ult_tune_shipped(const World *w, u32 kind, u32 space, u32 index, f32 *out)
{
    const Entity *e = NULL;
    for (s32 i = 0; i < w->nentities && !e; i++) {
        u32 k;
        const char *nm;
        if (ult_tune_fighter_info(w, &w->entities[i], &k, &nm) && k == kind) e = &w->entities[i];
    }
    if (!e) return false;
    if (space == SM_PK_ULT_FP) return ult_tune_fp_has(w, e, index) && (*out = ult_tune_fp_shipped(w, e, index), true);
    if (space == SM_PK_ULT_VL) {
        const UltChar *c = ult_char(w, e);
        for (u32 i = 0; i < c->nvl; i++)
            if (vl_fold(c->vl[i].hash) == index) return *out = c->vl[i].value, true;
        return false;
    }
    UltTuneEv ev;
    if (space == SM_PK_ULT_MOVE && (index & 15u) < ULT_MV_SLOTS && ult_tune_ev_info(w, e, index >> 4, &ev) && ev.has[index & 15u]) return *out = ev.base[index & 15u], true;
    return false;
}

u32 ult_tune_fp_key(u32 i) { return SM_PK(SM_PK_ULT_FP, i); }
u32 ult_tune_move_key(u32 ordinal, u32 slot) { return SM_PK(SM_PK_ULT_MOVE, ordinal << 4 | slot); }
u32 ult_tune_vl_key(u32 index) { return SM_PK(SM_PK_ULT_VL, index); }
