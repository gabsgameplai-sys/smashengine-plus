// sm_param.c — the parameter recorder (sm_param.h).
#include "sm_param.h"
#include "sm_devenv.h"

#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <process.h>
#define SM_GETPID() _getpid()
#else
#include <unistd.h>
#define SM_GETPID() getpid()
#endif

#define SLOTS 16384   // open addressing; a full table drops new ids (the census would show it as `dropped`)

bool sm_param_on;
static SmParamRec *g_slot;   // id 0 = empty (no real id is 0: game tags start at 1)
static u32 g_n, g_dropped;
static bool g_env_done;
static char g_census_path[1024];

static void census_at_exit(void)
{
    if (!g_census_path[0] || !g_n) return;
    FILE *f = fopen(g_census_path, "a");
    if (!f) return;
    sm_param_write(f);
    if (g_dropped) fprintf(f, "# dropped %u\n", g_dropped);
    fclose(f);
}

void sm_param_enable(bool on)
{
    sm_param_on = on || g_census_path[0];
}

void sm_param_init(void)
{
    if (g_env_done) return;
    g_env_done = true;
    const char *p = sm_dev_env(SM_DEV_PARAM_CENSUS);
    if (p && *p) {
        snprintf(g_census_path, sizeof g_census_path, "%s.%d", p, (int)SM_GETPID());
        sm_param_on = true;
        atexit(census_at_exit);
    }
}

// The grouped chart's tables (sm_param.h "lab mode's grouped chart"): actions entered, and (parameter, context) pairs.
#define ACT_SLOTS 2048
#define SEEN_SLOTS 32768
static SmParamAction *g_act;      // owner + action + player key; game 0 = empty
static u32 g_nact;
static u32 g_act_newest[SM_PARAM_PLAYERS];   // the newest tick an entry was recorded on, per player
static bool g_act_any[SM_PARAM_PLAYERS];
static SmParamSeen *g_seen;       // id 0 = empty
static u32 g_nseen;
static u32 intern(const char *s);

void sm_param_clear(void)
{
    if (g_slot) memset(g_slot, 0, SLOTS * sizeof *g_slot);
    if (g_act) memset(g_act, 0, ACT_SLOTS * sizeof *g_act);
    if (g_seen) memset(g_seen, 0, SEEN_SLOTS * sizeof *g_seen);
    memset(g_act_newest, 0, sizeof g_act_newest);
    memset(g_act_any, 0, sizeof g_act_any);
    g_n = g_dropped = g_nact = g_nseen = 0;
}

void sm_param_action_slow(u32 game, u32 player, u32 owner, u32 action, const char *name, u32 tick)
{
    if (!g_act && !(g_act = calloc(ACT_SLOTS, sizeof *g_act))) return;
    if (g_act_any[player] && tick < g_act_newest[player]) return;   // a resim replaying older ticks
    const u64 key = (u64)game << 48 ^ (u64)owner << 24 ^ (u64)action << 4 ^ player;
    u32 h = (u32)((key * 0x9E3779B97F4A7C15ull) >> 40) & (ACT_SLOTS - 1);
    for (u32 i = 0; i < ACT_SLOTS; i++, h = (h + 1) & (ACT_SLOTS - 1)) {
        SmParamAction *a = &g_act[h];
        if (a->game == game && a->owner == owner && a->action == action && a->player == player) {
            if (a->last_tick == tick && g_act_any[player]) return;   // already entered on this tick (the newest tick replayed)
            a->last_tick = tick, a->count++;
            break;
        }
        if (!a->game) {
            a->game = game, a->owner = owner, a->action = action, a->player = player, a->last_tick = tick, a->count = 1;
            a->name = name ? intern(name) : 0;
            g_nact++;
            break;
        }
    }
    g_act_newest[player] = tick, g_act_any[player] = true;
}

static int act_by_recent(const void *a, const void *b)
{
    const SmParamAction *x = a, *y = b;
    if (x->last_tick != y->last_tick) return x->last_tick < y->last_tick ? 1 : -1;
    if (x->player != y->player) return x->player < y->player ? -1 : 1;
    return x->action < y->action ? -1 : x->action > y->action;
}

u32 sm_param_actions(SmParamAction *out, u32 cap)
{
    static SmParamAction *tmp;   // (presentation only)
    if (!g_act || !cap || (!tmp && !(tmp = malloc(ACT_SLOTS * sizeof *tmp)))) return 0;
    u32 n = 0;
    for (u32 i = 0; i < ACT_SLOTS; i++)
        if (g_act[i].game) tmp[n++] = g_act[i];
    qsort(tmp, n, sizeof *tmp, act_by_recent);
    if (n > cap) n = cap;
    memcpy(out, tmp, n * sizeof *out);
    return n;
}

static void seen_note(SmParamId id, u32 tick, f32 value, u32 ctx)
{
    if (!g_seen && !(g_seen = calloc(SEEN_SLOTS, sizeof *g_seen))) return;
    u32 h = (u32)(((id ^ (u64)ctx << 13) * 0x9E3779B97F4A7C15ull) >> 40) & (SEEN_SLOTS - 1);
    for (u32 i = 0; i < SEEN_SLOTS; i++, h = (h + 1) & (SEEN_SLOTS - 1)) {
        SmParamSeen *s = &g_seen[h];
        if (s->id == id && s->ctx == ctx) {
            if (tick > s->last_tick) s->last_tick = tick, s->ticks++, s->last = value;
            else if (tick == s->last_tick) s->last = value;
            return;
        }
        if (!s->id) {
            s->id = id, s->ctx = ctx, s->last_tick = tick, s->ticks = 1, s->last = value;
            g_nseen++;
            return;
        }
    }
}

static int seen_by_recent(const void *a, const void *b)
{
    const SmParamSeen *x = a, *y = b;
    if (x->last_tick != y->last_tick) return x->last_tick < y->last_tick ? 1 : -1;
    if (x->id != y->id) return x->id < y->id ? -1 : 1;
    return x->ctx < y->ctx ? -1 : x->ctx > y->ctx;
}

u32 sm_param_seen(SmParamSeen *out, u32 cap)
{
    static SmParamSeen *tmp;   // (presentation only)
    if (!g_seen || !cap || (!tmp && !(tmp = malloc(SEEN_SLOTS * sizeof *tmp)))) return 0;
    u32 n = 0;
    for (u32 i = 0; i < SEEN_SLOTS; i++)
        if (g_seen[i].id) tmp[n++] = g_seen[i];
    qsort(tmp, n, sizeof *tmp, seen_by_recent);
    if (n > cap) n = cap;
    memcpy(out, tmp, n * sizeof *out);
    return n;
}

static SmParamRec *find_rec(SmParamId id);

void sm_param_note_in_slow(SmParamId id, u32 tick, f32 value, u32 ctx)
{
    sm_param_note_slow(id, tick, value);
    if (!ctx) return;
    SmParamRec *r = find_rec(id);
    if (r && tick >= r->last_tick) r->ctx = ctx;
    seen_note(id, tick, value, ctx);
}

void sm_param_note_slow(SmParamId id, u32 tick, f32 value)
{
    if (!g_slot) {
        g_slot = calloc(SLOTS, sizeof *g_slot);
        if (!g_slot) return;
    }
    u32 h = (u32)((id * 0x9E3779B97F4A7C15ull) >> 40) & (SLOTS - 1);
    for (u32 i = 0; i < SLOTS; i++, h = (h + 1) & (SLOTS - 1)) {
        SmParamRec *r = &g_slot[h];
        if (r->id == id) {
            r->count++;
            if (tick > r->last_tick) {   // a newer tick: one more tick read on, in its second's bucket
                u32 s = tick / SM_PARAM_SEC_TICKS;
                if (s - r->sec_base >= SM_PARAM_SECS) memset(r->sec, 0, sizeof r->sec);
                else
                    for (u32 k = r->sec_base + 1; k <= s; k++) r->sec[k % SM_PARAM_SECS] = 0;
                r->sec_base = s;
                if (r->sec[s % SM_PARAM_SECS] < 0xFFFF) r->sec[s % SM_PARAM_SECS]++;
                r->ticks++, r->last_tick = tick, r->last = value;
            } else if (tick == r->last_tick) {
                r->last = value;   // (read again on the same tick, or the newest tick replayed: its latest value)
            }
            return;
        }
        if (!r->id) {
            memset(r, 0, sizeof *r);
            r->id = id, r->count = 1, r->ticks = 1, r->last_tick = tick, r->last = value;
            r->sec_base = tick / SM_PARAM_SEC_TICKS;
            r->sec[r->sec_base % SM_PARAM_SECS] = 1;
            g_n++;
            return;
        }
    }
    g_dropped++;
}

u32 sm_param_count(void) { return g_n; }

static int by_recent(const void *a, const void *b)
{
    const SmParamRec *x = a, *y = b;
    if (x->last_tick != y->last_tick) return x->last_tick < y->last_tick ? 1 : -1;
    return x->id < y->id ? -1 : x->id > y->id;
}

u32 sm_param_recent(SmParamRec *out, u32 cap) { return sm_param_recent_window(out, cap, 0xFFFFFFFFu, 0xFFFFFFFFu); }

u32 sm_param_recent_window(SmParamRec *out, u32 cap, u32 now, u32 window)
{
    static SmParamRec *tmp;   // (presentation only: the panel's buffer, never touched by a step)
    if (!g_slot || !cap) return 0;
    if (!tmp && !(tmp = malloc(SLOTS * sizeof *tmp))) return 0;
    u32 n = 0;
    const u32 s_now = now / SM_PARAM_SEC_TICKS, s_lo = (window > now ? 0 : now - window + 1) / SM_PARAM_SEC_TICKS;
    for (u32 i = 0; i < SLOTS; i++) {
        const SmParamRec *r = &g_slot[i];
        if (!r->id || r->last_tick > now || (window != 0xFFFFFFFFu && now - r->last_tick >= window)) continue;
        SmParamRec *o = &tmp[n++];
        *o = *r;
        o->win = 0;
        for (u32 k = 0; k < SM_PARAM_SECS && k <= r->sec_base; k++) {   // the buckets still held: sec_base back to sec_base - 15
            u32 s = r->sec_base - k;
            if (s >= s_lo && s <= s_now) o->win += r->sec[s % SM_PARAM_SECS];
        }
    }
    qsort(tmp, n, sizeof *tmp, by_recent);
    if (n > cap) n = cap;
    memcpy(out, tmp, n * sizeof *out);
    return n;
}

void sm_param_write(FILE *f)
{
    for (u32 i = 0; g_slot && i < SLOTS; i++)
        if (g_slot[i].id) {
            fprintf(f, "%016llx %u %u %.9g", (unsigned long long)g_slot[i].id, g_slot[i].count, g_slot[i].last_tick, (double)g_slot[i].last);
            if (g_slot[i].label) fprintf(f, "\t%s", sm_param_label_text(g_slot[i].label));
            fputc('\n', f);
        }
}

// --- engine and cross-game parameters ---

const SmParamDef kSmParams[SM_P_COUNT] = {
#define SM_P(sym, name, group, label, def, min, max, when) { name, group, label, def, min, max, (u8)(when), {0} },
#include "sm_params.def"
#undef SM_P
};

u32 sm_param_name_hash(const char *name)
{
    u32 h = 2166136261u;
    for (; *name; name++) h = (h ^ (u8)*name) * 16777619u;
    return h;
}

static u32 g_hash[SM_P_COUNT];   // (a name's hash, computed on first use; 0 = not yet, no name hashes to 0 in the test)

SmParamId sm_param_engine_id(u32 sym, u32 owner)
{
    if (sym >= SM_P_COUNT) return 0;
    if (!g_hash[sym]) g_hash[sym] = sm_param_name_hash(kSmParams[sym].name);
    return sm_param_id(SM_PARAM_GAME_ENGINE, owner, 0, g_hash[sym]);
}

static u8 g_ovr_state;   // 0 = SM_PARAM_OVERRIDE not read yet, 1 = no overrides, 2 = some (developer override, below)
static f32 ovr_apply(u32 sym, u32 owner, f32 v);
static const ParamState *g_bound;   // the World's committed table for the tick in progress (sm_param_bind)

void sm_param_bind(const ParamState *p) { g_bound = p; }

#define SM_KEYSPACES SM_PK_SPACES
static SmParamKeySpace g_keyspace[SM_KEYSPACES];
void sm_param_keyspace_register(u32 space, const SmParamKeySpace *ks)
{
    if (space > 0 && space < SM_KEYSPACES) g_keyspace[space] = *ks;
}
const SmParamKeySpace *sm_param_keyspace(u32 space)
{
    return space > 0 && space < SM_KEYSPACES && g_keyspace[space].check ? &g_keyspace[space] : NULL;
}

SmParamCommitResult sm_param_validate(u32 sym, f32 *value)
{
    if (sym == 0) return SM_PC_BAD_SYM;
    if (!(*value == *value) || *value > 3.0e38F || *value < -3.0e38F) return SM_PC_BAD_VALUE;   // NaN, +-Inf
    if (sym < SM_P_COUNT) {
        const SmParamDef *d = &kSmParams[sym];
        if (*value < d->min) *value = d->min;
        if (*value > d->max) *value = d->max;
        return SM_PC_OK;
    }
    const SmParamKeySpace *ks = sm_param_keyspace(sym >> SM_PK_SHIFT);
    return ks && ks->check(sym & 0xFFFFFFu, value) ? SM_PC_OK : SM_PC_BAD_SYM;
}

// --- committed parameters (sm_param.h) ---
// Entries are sorted by (sym, owner); the first index whose key is not below the probe.
static u32 commit_lower(const ParamState *p, u32 sym, u32 owner)
{
    u32 lo = 0, hi = p->n;
    while (lo < hi) {
        u32 mid = lo + (hi - lo) / 2;
        const ParamCommit *c = &p->e[mid];
        if (c->sym < sym || (c->sym == sym && c->owner < owner)) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}

SmParamCommitResult sm_param_commit(ParamState *p, u32 sym, u32 owner, f32 value)
{
    SmParamCommitResult r = sm_param_validate(sym, &value);
    if (r != SM_PC_OK) return r;
    u32 i = commit_lower(p, sym, owner);
    if (i < p->n && p->e[i].sym == sym && p->e[i].owner == owner) {
        p->e[i].value = value;
        return SM_PC_OK;
    }
    if (p->n >= SM_PARAM_COMMIT_CAP) return SM_PC_FULL;
    for (u32 j = p->n; j > i; j--) p->e[j] = p->e[j - 1];
    p->e[i].sym = sym, p->e[i].owner = owner, p->e[i].value = value;
    p->n++;
    return SM_PC_OK;
}

bool sm_param_commit_clear(ParamState *p, u32 sym, u32 owner)
{
    u32 i = commit_lower(p, sym, owner);
    if (i >= p->n || p->e[i].sym != sym || p->e[i].owner != owner) return false;
    for (u32 j = i; j + 1 < p->n; j++) p->e[j] = p->e[j + 1];
    p->n--;
    memset(&p->e[p->n], 0, sizeof p->e[p->n]);   // a cleared tail, so equal tables are equal bytes
    return true;
}

bool sm_param_committed(const ParamState *p, u32 sym, u32 owner, f32 *out)
{
    for (int pass = 0; pass < 2; pass++) {
        u32 o = pass == 0 ? owner : SM_PARAM_OWNER_ALL;
        u32 i = commit_lower(p, sym, o);
        if (i < p->n && p->e[i].sym == sym && p->e[i].owner == o) {
            *out = p->e[i].value;
            return true;
        }
    }
    return false;
}

f32 sm_param_f(u32 sym, u32 owner, u32 tick)
{
    f32 v = sym < SM_P_COUNT ? kSmParams[sym].def : 0.0F;
    if (g_ovr_state != 1) v = ovr_apply(sym, owner, v);
    if (sm_pack_active && sym < SM_P_COUNT) {
        f32 pv;
        if (sm_pack_lookup_bound(sym, owner, &pv)) v = pv;
    }
    if (g_bound && g_bound->n) {
        f32 c;
        if (sym < SM_P_COUNT && sm_param_committed(g_bound, sym, owner, &c)) v = c;   // (a game's own keys: its accessor reads them)
    }
    if (sm_param_on) sm_param_note_slow(sm_param_engine_id(sym, owner), tick, v);
    return v;
}

// --- mechanic rules (sm_param.h) ---
static const char *const kRuleOwners[] = { NULL, "brawl", "melee", "ssb64", "sm4sh", "ultimate" };   // by SM_PARAM_GAME_*
_Static_assert(SM_PARAM_GAME_BRAWL == 1 && SM_PARAM_GAME_MELEE == 2 && SM_PARAM_GAME_SSB64 == 3 && SM_PARAM_GAME_SM4SH == 4 &&
               SM_PARAM_GAME_ULTIMATE == 5, "rule owner names");

const char *sm_rule_owner_name(u32 game) { return game > 0 && game < (u32)SM_ARRAY_COUNT(kRuleOwners) ? kRuleOwners[game] : NULL; }

bool sm_rule_owner_index(const char *text, u32 *game)
{
    for (u32 i = 1; i < (u32)SM_ARRAY_COUNT(kRuleOwners); i++)
        if (!strcmp(text, kRuleOwners[i])) return *game = i, true;
    return false;
}

bool sm_param_is_rule(u32 sym) { return sym > 0 && sym < SM_P_COUNT && !strncmp(kSmParams[sym].name, "rule.", 5); }

// --- developer override (sm_param.h) ---
// SM_PARAM_OVERRIDE="name=value,name@PAIR=value,...": a process-level table read once, the first time a parameter is read
// (or sm_param_override_set is called). With the variable unset g_ovr_state becomes 1 on that first read and sm_param_f
// pays one compare from then on. Not synced and not for netplay: peers with different values desync.
#define OVR_MAX 32
static struct {
    u32 sym;
    s32 owner;   // -1: every owner
    f32 value;
} g_ovr[OVR_MAX];
static u32 g_ovr_n;

static s32 ovr_find_sym(const char *name, size_t len)
{
    for (u32 i = 1; i < SM_P_COUNT; i++)
        if (strlen(kSmParams[i].name) == len && !memcmp(kSmParams[i].name, name, len)) return (s32)i;
    return -1;
}

static void ovr_add(u32 sym, s32 owner, f32 value)
{
    g_ovr_state = 2;
    for (u32 i = 0; i < g_ovr_n; i++)
        if (g_ovr[i].sym == sym && g_ovr[i].owner == owner) {
            g_ovr[i].value = value;
            return;
        }
    if (g_ovr_n < OVR_MAX) g_ovr[g_ovr_n].sym = sym, g_ovr[g_ovr_n].owner = owner, g_ovr[g_ovr_n].value = value, g_ovr_n++;
}

static void ovr_read_env(void)
{
    if (g_ovr_state) return;
    g_ovr_state = 1;
    const char *p = sm_dev_env(SM_DEV_PARAM_OVERRIDE);
    while (p && *p) {
        const char *end = strchr(p, ',');
        size_t n = end ? (size_t)(end - p) : strlen(p);
        const char *eq = memchr(p, '=', n);
        if (eq) {
            const char *at = memchr(p, '@', (size_t)(eq - p));
            size_t nl = (size_t)((at ? at : eq) - p);
            s32 sym = ovr_find_sym(p, nl);
            s32 owner = at ? (s32)strtoul(at + 1, NULL, 16) : -1;
            char *vend;
            f32 v = strtof(eq + 1, &vend);
            if (sym < 0) fprintf(stderr, "SM_PARAM_OVERRIDE: unknown parameter '%.*s'\n", (int)nl, p);
            else if (vend != eq + 1) ovr_add((u32)sym, owner, v);
        }
        p = end ? end + 1 : NULL;
    }
}

void sm_param_override_set(const char *name, s32 owner, f32 value)
{
    ovr_read_env();
    s32 sym = ovr_find_sym(name, strlen(name));
    if (sym >= 0) ovr_add((u32)sym, owner, value);
}

void sm_param_override_clear(void)
{
    g_ovr_n = 0;
    g_ovr_state = 1;   // (the environment is not read again)
}

// The value after a matching override (an exact owner's wins over a bare one), clamped into the parameter's range.
static f32 ovr_apply(u32 sym, u32 owner, f32 v)
{
    if (!g_ovr_state) ovr_read_env();
    if (g_ovr_state != 2 || sym >= SM_P_COUNT) return v;
    bool hit = false;
    for (u32 pass = 0; pass < 2 && !hit; pass++)
        for (u32 i = 0; i < g_ovr_n; i++)
            if (g_ovr[i].sym == sym && g_ovr[i].owner == (pass == 0 ? (s32)owner : -1)) {
                v = g_ovr[i].value;
                hit = true;
                break;
            }
    if (hit) {
        const SmParamDef *d = &kSmParams[sym];
        if (v < d->min) v = d->min;
        if (v > d->max) v = d->max;
    }
    return v;
}

// --- labels ---

// Interned strings (never freed: a few hundred per fighter), open addressing on the FNV hash of the text.
#define LABEL_SLOTS 65536
static char **g_lab;       // LABEL_SLOTS entries; the label number is the slot + 1
static SmParamRec *find_rec(SmParamId id)
{
    if (!g_slot) return NULL;
    u32 h = (u32)((id * 0x9E3779B97F4A7C15ull) >> 40) & (SLOTS - 1);
    for (u32 i = 0; i < SLOTS; i++, h = (h + 1) & (SLOTS - 1)) {
        if (g_slot[h].id == id) return &g_slot[h];
        if (!g_slot[h].id) return NULL;
    }
    return NULL;
}

static u32 intern(const char *s)
{
    if (!g_lab) {
        g_lab = calloc(LABEL_SLOTS, sizeof *g_lab);
        if (!g_lab) return 0;
    }
    u32 h = sm_param_name_hash(s) & (LABEL_SLOTS - 1);
    for (u32 i = 0; i < LABEL_SLOTS; i++, h = (h + 1) & (LABEL_SLOTS - 1)) {
        if (!g_lab[h]) {
            g_lab[h] = strdup(s);
            return g_lab[h] ? h + 1 : 0;
        }
        if (!strcmp(g_lab[h], s)) return h + 1;
    }
    return 0;
}

const char *sm_param_label_text(u32 label) { return g_lab && label && label <= LABEL_SLOTS ? g_lab[label - 1] : NULL; }

bool sm_param_has_label(SmParamId id)
{
    const SmParamRec *r = find_rec(id);
    return !r || r->label;   // (no record: nothing to label)
}

void sm_param_set_label(SmParamId id, const char *label)
{
    SmParamRec *r = find_rec(id);
    if (r && !r->label && label) r->label = intern(label);
}
