// ctlpos.c — see ctlpos.h.
#include "ctlpos.h"

#include <stdio.h>
#include <string.h>

#include "ctlname.h"

CtlDevType ctlpos_type(CtlPos p)
{
    switch (p.kind) {
    case CPOS_KEYS: return CTLD_KEYS;
    case CPOS_GC: case CPOS_ROUTER: return CTLD_GC;
    default: return CTLD_PAD;
    }
}

const char *ctld_type_name(CtlDevType t)
{
    static const char *const k[CTLD_TYPES] = { "gamecube", "keyboard", "gamepad" };
    return (u32)t < CTLD_TYPES ? k[t] : "?";
}

const char *ctld_type_title(CtlDevType t)
{
    static const char *const k[CTLD_TYPES] = { "GAMECUBE", "KEYBOARD", "GAMEPAD" };
    return (u32)t < CTLD_TYPES ? k[t] : "?";
}

const char *ctlpos_key(CtlPos p, char *out, size_t n)
{
    switch (p.kind) {
    case CPOS_KEYS: snprintf(out, n, "keyboard.%d", (int)p.a + 1); break;
    case CPOS_PAD: snprintf(out, n, "gamepad.%d", (int)p.a + 1); break;
    case CPOS_GC: snprintf(out, n, "gamecube.%d.%d", (int)p.a + 1, (int)p.b + 1); break;
    case CPOS_ROUTER: snprintf(out, n, "router.%d", (int)p.a + 1); break;
    default: snprintf(out, n, "none"); break;
    }
    return out;
}

// "<word>.<n>[.<m>]" with n (and m) 1..255; true when the whole key is that shape.
static bool parse_nums(const char *s, const char *word, s32 count, s32 out[2])
{
    const size_t wl = strlen(word);
    if (strncmp(s, word, wl) || s[wl] != '.') return false;
    s += wl + 1;
    for (s32 i = 0; i < count; i++) {
        s32 v = 0, d = 0;
        while (*s >= '0' && *s <= '9' && d < 4) v = v * 10 + (*s++ - '0'), d++;
        if (!d || v < 1 || v > 255) return false;
        out[i] = v - 1;
        if (i + 1 < count) {
            if (*s != '.') return false;
            s++;
        }
    }
    return *s == 0;
}

bool ctlpos_parse(const char *key, CtlPos *out)
{
    s32 v[2] = { 0, 0 };
    if (!key) return false;
    if (parse_nums(key, "keyboard", 1, v) && v[0] < 2) *out = ctlpos_keys(v[0]);
    else if (parse_nums(key, "gamepad", 1, v)) *out = ctlpos_pad(v[0]);
    else if (parse_nums(key, "gamecube", 2, v) && v[1] < 4) *out = ctlpos_gc(v[0], v[1]);
    else if (parse_nums(key, "router", 1, v)) *out = ctlpos_router(v[0]);
    else return false;
    return true;
}

const char *ctlpos_title(CtlPos p, char *out, size_t n)
{
    switch (p.kind) {
    case CPOS_KEYS: snprintf(out, n, p.a ? "KEYBOARD (RIGHT)" : "KEYBOARD (LEFT)"); break;
    case CPOS_PAD: snprintf(out, n, "GAMEPAD %d", (int)p.a + 1); break;
    case CPOS_GC: snprintf(out, n, "GAMECUBE: ADAPTER %d, PORT %d", (int)p.a + 1, (int)p.b + 1); break;
    case CPOS_ROUTER: snprintf(out, n, "PAD ROUTER PORT %d", (int)p.a + 1); break;
    default: snprintf(out, n, "NO DEVICE"); break;
    }
    return out;
}

// --- the allocator ---

void ctlpos_alloc_init(CtlPosAlloc *al) { memset(al, 0, sizeof *al); }

s32 ctlpos_alloc_find(const CtlPosAlloc *al, u64 id)
{
    for (s32 i = 0; i < CTLPOS_ALLOC_MAX; i++)
        if (al->used[i] && al->id[i] == id) return i;
    return -1;
}

s32 ctlpos_alloc_connect(CtlPosAlloc *al, u64 id)
{
    s32 at = ctlpos_alloc_find(al, id);
    if (at >= 0) return at;
    for (s32 i = 0; i < CTLPOS_ALLOC_MAX; i++)
        if (!al->used[i]) {
            al->used[i] = true, al->id[i] = id;
            return i;
        }
    return -1;
}

void ctlpos_alloc_disconnect(CtlPosAlloc *al, u64 id)
{
    s32 at = ctlpos_alloc_find(al, id);
    if (at >= 0) al->used[at] = false, al->id[at] = 0;
}

// --- the names on positions ---

const char *ctlpos_name(const CtlAssignments *as, CtlPos p)
{
    for (s32 i = 0; i < CTLPOS_ASSIGN_MAX; i++)
        if (as->e[i].name[0] && ctlpos_eq(as->e[i].pos, p)) return as->e[i].name;
    return "";
}

bool ctlpos_set_name(CtlAssignments *as, CtlPos p, const char *name)
{
    const bool unset = !name || !name[0];
    if (!unset && !ctln_ok(name)) return false;
    s32 free_at = -1;
    for (s32 i = 0; i < CTLPOS_ASSIGN_MAX; i++) {
        CtlAssign *e = &as->e[i];
        if (e->name[0] && ctlpos_eq(e->pos, p)) {
            if (unset) memset(e, 0, sizeof *e);
            else snprintf(e->name, sizeof e->name, "%s", name);
            return true;
        }
        if (!e->name[0] && free_at < 0) free_at = i;
    }
    if (unset) return true;
    if (free_at < 0 || !ctlpos_valid(p)) return false;
    as->e[free_at].pos = p;
    snprintf(as->e[free_at].name, sizeof as->e[free_at].name, "%s", name);
    return true;
}

s32 ctlpos_rename_all(CtlAssignments *as, const char *from, const char *to)
{
    s32 n = 0;
    for (s32 i = 0; i < CTLPOS_ASSIGN_MAX && from && from[0]; i++) {
        CtlAssign *e = &as->e[i];
        if (!e->name[0] || strcmp(e->name, from)) continue;
        if (to && to[0]) snprintf(e->name, sizeof e->name, "%s", to);
        else memset(e, 0, sizeof *e);
        n++;
    }
    return n;
}

bool ctlpos_load_kv(CtlAssignments *as, const char *key, const char *val)
{
    if (strncmp(key, "name.", 5)) return false;
    CtlPos p;
    char v[16];
    snprintf(v, sizeof v, "%s", val ? val : "");
    v[strcspn(v, "\r\n")] = 0;
    if (ctlpos_parse(key + 5, &p) && ctln_ok(v)) ctlpos_set_name(as, p, v);
    return true;
}

void ctlpos_save_each(const CtlAssignments *as, void (*put)(void *user, const char *key, const char *val), void *user)
{
    for (s32 i = 0; i < CTLPOS_ASSIGN_MAX; i++) {
        if (!as->e[i].name[0]) continue;
        char k[CTLPOS_KEY_LEN + 8], pk[CTLPOS_KEY_LEN];
        snprintf(k, sizeof k, "name.%s", ctlpos_key(as->e[i].pos, pk, sizeof pk));
        put(user, k, as->e[i].name);
    }
}
