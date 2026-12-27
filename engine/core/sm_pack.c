// sm_pack.c — param packs (sm_pack.h).
#include "sm_pack.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm_assets.h"   // sm_hash64
#include "sm_inopts.h"

#define PACK_HASH_SEED 0x5041434Bull   // "PACK"

void sm_pack_free(SmPack *p)
{
    free(p->e);
    memset(p, 0, sizeof *p);
}

bool sm_pack_copy(SmPack *dst, const SmPack *src)
{
    memset(dst, 0, sizeof *dst);
    if (!src) return true;
    *dst = *src;
    dst->e = NULL;
    if (src->n) {
        dst->e = malloc((size_t)src->n * sizeof *dst->e);
        if (!dst->e) return memset(dst, 0, sizeof *dst), false;
        memcpy(dst->e, src->e, (size_t)src->n * sizeof *dst->e);
    }
    return true;
}

// --- the bound pack ---
bool sm_pack_active;
static const SmPack *g_bound_pack;

void sm_pack_bind(const SmPack *p)
{
    g_bound_pack = p;
    sm_pack_active = p && p->n;
}

bool sm_pack_lookup_bound(u32 sym, u32 owner, f32 *out) { return g_bound_pack && sm_pack_find(g_bound_pack, sym, owner, out); }

// --- names ---------------------------------------------------------------------------------------------------------

// The key a name stands for: a registry name, else the first key space that knows it. False for an unknown name.
static bool key_from_name(const char *name, u32 *sym)
{
    for (u32 i = 1; i < SM_P_COUNT; i++)
        if (!strcmp(kSmParams[i].name, name)) return *sym = i, true;
    for (u32 space = 1; space < SM_PK_SPACES; space++) {
        const SmParamKeySpace *ks = sm_param_keyspace(space);
        u32 idx;
        if (ks && ks->index && ks->index(name, &idx)) return *sym = SM_PK(space, idx), true;
    }
    return false;
}

static bool key_name(u32 sym, char *out, size_t cap)
{
    if (sym < SM_P_COUNT) return snprintf(out, cap, "%s", kSmParams[sym].name), true;
    const SmParamKeySpace *ks = sm_param_keyspace(sym >> SM_PK_SHIFT);
    return ks && ks->name && ks->name(sym & 0xFFFFFFu, out, cap);
}

static bool owner_from_text(u32 sym, const char *text, u32 *owner)
{
    if (sym >= SM_P_COUNT) {
        const SmParamKeySpace *ks = sm_param_keyspace(sym >> SM_PK_SHIFT);
        if (ks && ks->owner_index && ks->owner_index(text, owner)) return true;
    }
    if (sm_param_is_rule(sym) && sm_rule_owner_index(text, owner)) return true;   // "rule.x@brawl"
    if (!strcmp(text, "common")) return *owner = SM_PARAM_COMMON, true;
    char *end;
    unsigned long v = strtoul(text, &end, 16);
    if (end == text || *end || v > 0xFFFFu) return false;
    return *owner = (u32)v, true;
}

static void owner_text(u32 sym, u32 owner, char *out, size_t cap)
{
    if (sym >= SM_P_COUNT) {
        const SmParamKeySpace *ks = sm_param_keyspace(sym >> SM_PK_SHIFT);
        if (ks && ks->owner_name && ks->owner_name(owner, out, cap)) return;
    }
    if (sm_param_is_rule(sym) && sm_rule_owner_name(owner)) snprintf(out, cap, "%s", sm_rule_owner_name(owner));
    else if (owner == SM_PARAM_COMMON) snprintf(out, cap, "common");
    else snprintf(out, cap, "%04X", (unsigned)owner);
}

// --- the table -----------------------------------------------------------------------------------------------------

static int entry_cmp(const void *a, const void *b)
{
    const ParamCommit *x = a, *y = b;
    if (x->sym != y->sym) return x->sym < y->sym ? -1 : 1;
    if (x->owner != y->owner) return x->owner < y->owner ? -1 : 1;
    return 0;
}

static u32 pack_lower(const SmPack *p, u32 sym, u32 owner)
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

bool sm_pack_find(const SmPack *p, u32 sym, u32 owner, f32 *out)
{
    for (int pass = 0; pass < 2; pass++) {
        u32 o = pass == 0 ? owner : SM_PARAM_OWNER_ALL;
        u32 i = pack_lower(p, sym, o);
        if (i < p->n && p->e[i].sym == sym && p->e[i].owner == o) return *out = p->e[i].value, true;
    }
    return false;
}

SmParamCommitResult sm_pack_set(SmPack *p, u32 sym, u32 owner, f32 value)
{
    SmParamCommitResult r = sm_param_validate(sym, &value);
    if (r != SM_PC_OK) return r;
    u32 i = pack_lower(p, sym, owner);
    if (i < p->n && p->e[i].sym == sym && p->e[i].owner == owner) return p->e[i].value = value, SM_PC_OK;
    if (p->n >= SM_PACK_MAX_ENTRIES) return SM_PC_FULL;
    ParamCommit *grown = realloc(p->e, ((size_t)p->n + 1) * sizeof *p->e);
    if (!grown) return SM_PC_FULL;
    p->e = grown;
    memmove(&p->e[i + 1], &p->e[i], (size_t)(p->n - i) * sizeof *p->e);
    p->e[i].sym = sym, p->e[i].owner = owner, p->e[i].value = value;
    p->n++;
    return SM_PC_OK;
}

bool sm_pack_unset(SmPack *p, u32 sym, u32 owner)
{
    u32 i = pack_lower(p, sym, owner);
    if (i >= p->n || p->e[i].sym != sym || p->e[i].owner != owner) return false;
    memmove(&p->e[i], &p->e[i + 1], (size_t)(p->n - i - 1) * sizeof *p->e);
    p->n--;
    return true;
}

u32 sm_pack_fold(SmPack *p, const ParamState *edits)
{
    u32 applied = 0;
    for (u32 i = 0; i < edits->n; i++)
        if (sm_pack_set(p, edits->e[i].sym, edits->e[i].owner, edits->e[i].value) == SM_PC_OK) applied++;
    return applied;
}

u64 sm_pack_hash(const SmPack *p)
{
    static const char none[1] = "";
    u64 h = sm_hash64(p->n ? (const void *)p->e : (const void *)none, (size_t)p->n * sizeof *p->e, PACK_HASH_SEED);
    h ^= (u64)p->n;
    if (p->controls) {   // (only when there are some: a pack without the section keeps its hash)
        u8 c[4] = { (u8)p->controls, (u8)(p->controls >> 8), (u8)(p->controls >> 16), (u8)(p->controls >> 24) };
        h = sm_hash64(c, sizeof c, h ^ PACK_HASH_SEED);
    }
    return h;
}

// --- text ----------------------------------------------------------------------------------------------------------

static char *trim(char *s)
{
    while (*s && isspace((unsigned char)*s)) s++;
    char *e = s + strlen(s);
    while (e > s && isspace((unsigned char)e[-1])) *--e = 0;
    return s;
}

// A bare or quoted token, the quotes taken off (false on an unterminated quote or trailing text after it).
static bool unquote(char *s, char **out)
{
    s = trim(s);
    if (*s == '"') {
        char *q = strchr(s + 1, '"');
        if (!q || *trim(q + 1)) return false;
        *q = 0;
        *out = s + 1;
        return true;
    }
    *out = s;
    return true;
}

static void set_str(char *dst, size_t cap, const char *src) { snprintf(dst, cap, "%s", src); }

int sm_pack_parse(SmPack *p, const char *text, size_t len, char *err, size_t errlen)
{
    memset(p, 0, sizeof *p);
    if (len > SM_PACK_MAX_FILE) return snprintf(err, errlen, "pack file is larger than %d bytes", SM_PACK_MAX_FILE), -1;
    char *buf = malloc(len + 1);
    if (!buf) return snprintf(err, errlen, "out of memory"), -1;
    memcpy(buf, text, len);
    buf[len] = 0;
    ParamCommit *ents = NULL;
    u32 n = 0, cap = 0;
    enum { TOP, VALUES, CONTROLS } sec = TOP;
    bool have_version = false;
    s32 line = 0;
    int rc = -1;
    for (char *next = buf; next && *next;) {   // line by line (strtok would skip blank lines and miscount them)
        char *ln = next;
        char *nl = strchr(ln, '\n');
        if (nl) *nl = 0, next = nl + 1;
        else next = NULL;
        line++;
        for (char *c = ln, q = 0; *c; c++) {   // a comment outside quotes
            if (*c == '"') q = !q;
            else if (*c == '#' && !q) {
                *c = 0;
                break;
            }
        }
        char *s = trim(ln);
        if (!*s) continue;
        if (*s == '[') {
            char *e = strchr(s, ']');
            if (!e) {
                snprintf(err, errlen, "line %d: unterminated table", (int)line);
                goto out;
            }
            *e = 0;
            const char *t = trim(s + 1);
            if (!strcmp(t, "values")) sec = VALUES;
            else if (!strcmp(t, "controls")) sec = CONTROLS;
            else {
                snprintf(err, errlen, "line %d: unknown table [%s] (values, controls)", (int)line, t);
                goto out;
            }
            continue;
        }
        char *eq = strchr(s, '=');
        char *k = NULL, *v = NULL;
        if (!eq || (*eq = 0, !unquote(s, &k)) || !unquote(eq + 1, &v) || !*k || !*v) {
            snprintf(err, errlen, "line %d: expected key = value", (int)line);
            goto out;
        }
        if (sec == TOP) {
            if (!strcmp(k, "version")) {
                if (atoi(v) != SM_PACK_VERSION) {
                    snprintf(err, errlen, "line %d: unsupported pack version '%s' (this build reads %d)", (int)line, v, SM_PACK_VERSION);
                    goto out;
                }
                have_version = true;
            } else if (!strcmp(k, "name")) set_str(p->name, sizeof p->name, v);
            else if (!strcmp(k, "game")) set_str(p->game, sizeof p->game, v);
            else if (!strcmp(k, "description")) set_str(p->description, sizeof p->description, v);
            else {
                snprintf(err, errlen, "line %d: unknown key '%s' (version, name, game, description)", (int)line, k);
                goto out;
            }
            continue;
        }
        if (sec == CONTROLS) {   // <option> = true | false
            bool take;
            if (!strcmp(v, "true")) take = true;
            else if (!strcmp(v, "false")) take = false;
            else {
                snprintf(err, errlen, "line %d: %s = %s: a controls entry is true or false", (int)line, k, v);
                goto out;
            }
            s32 opt = sm_inopt_find(k, strlen(k));
            if (opt < 0 || sm_inopt_pack_option((SmInOpt)opt) < 0) {   // (not an option a pack can take over in this build)
                p->skipped++;
                continue;
            }
            if (take) p->controls |= SM_INOPT_BIT(opt);
            else p->controls &= ~SM_INOPT_BIT(opt);
            continue;
        }
        // [values]: "<name>[@<owner>]" = <number>
        char *end;
        float val = strtof(v, &end);
        if (end == v || *end) {
            snprintf(err, errlen, "line %d: '%s' is not a number", (int)line, v);
            goto out;
        }
        char *at = strchr(k, '@');
        if (at) *at = 0;
        u32 sym;
        if (!key_from_name(k, &sym)) {
            p->skipped++;
            continue;
        }
        u32 owner = SM_PARAM_OWNER_ALL;
        if (at && !owner_from_text(sym, at + 1, &owner)) {
            snprintf(err, errlen, "line %d: '%s' is not an owner of %s", (int)line, at + 1, k);
            goto out;
        }
        f32 before = val;
        if (sm_param_validate(sym, &val) != SM_PC_OK) {
            snprintf(err, errlen, "line %d: %s = %s is not a usable value", (int)line, k, v);
            goto out;
        }
        if (val != before) p->clamped++;
        if (n >= SM_PACK_MAX_ENTRIES) {
            snprintf(err, errlen, "line %d: more than %d entries", (int)line, SM_PACK_MAX_ENTRIES);
            goto out;
        }
        if (n == cap) {
            cap = cap ? cap * 2 : 64;
            ParamCommit *grown = realloc(ents, (size_t)cap * sizeof *ents);
            if (!grown) {
                snprintf(err, errlen, "out of memory");
                goto out;
            }
            ents = grown;
        }
        ents[n].sym = sym, ents[n].owner = owner, ents[n].value = val;
        n++;
    }
    if (!have_version) {
        snprintf(err, errlen, "no version line (version = %d)", SM_PACK_VERSION);
        goto out;
    }
    if (n) qsort(ents, n, sizeof *ents, entry_cmp);
    for (u32 i = 1; i < n; i++)
        if (!entry_cmp(&ents[i - 1], &ents[i])) {
            char nm[96];
            snprintf(err, errlen, "%s is set twice", key_name(ents[i].sym, nm, sizeof nm) ? nm : "an entry");
            goto out;
        }
    p->e = ents, p->n = n;
    ents = NULL;
    rc = 0;
out:
    free(ents);
    free(buf);
    if (rc) {
        free(p->e);
        memset(p, 0, sizeof *p);
    }
    return rc;
}

// Append to buf[*at..cap) as snprintf does: *at counts what the text needs, whether or not it fit.
static void put(char *buf, size_t cap, size_t *at, const char *fmt, ...) __attribute__((format(printf, 4, 5)));
static void put(char *buf, size_t cap, size_t *at, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int w = vsnprintf(*at < cap ? buf + *at : NULL, *at < cap ? cap - *at : 0, fmt, ap);
    va_end(ap);
    if (w > 0) *at += (size_t)w;
}

// A string safe inside the format's quotes (it has no escapes): quotes and line breaks become harmless characters.
static void clean(char *dst, size_t cap, const char *src)
{
    size_t i = 0;
    for (; src[i] && i + 1 < cap; i++) dst[i] = src[i] == '"' ? '\'' : (src[i] == '\n' || src[i] == '\r') ? ' ' : src[i];
    dst[i] = 0;
}

size_t sm_pack_write(const SmPack *p, char *buf, size_t cap)
{
    size_t at = 0;
    char t[200];
    put(buf, cap, &at, "version = %d\n", SM_PACK_VERSION);
    if (p->name[0]) clean(t, sizeof t, p->name), put(buf, cap, &at, "name = \"%s\"\n", t);
    if (p->game[0]) clean(t, sizeof t, p->game), put(buf, cap, &at, "game = \"%s\"\n", t);
    if (p->description[0]) clean(t, sizeof t, p->description), put(buf, cap, &at, "description = \"%s\"\n", t);
    put(buf, cap, &at, "\n[values]\n");
    for (u32 i = 0; i < p->n; i++) {
        const ParamCommit *c = &p->e[i];
        char nm[96], ow[48], num[40];
        if (!key_name(c->sym, nm, sizeof nm)) continue;   // a key whose space is not registered in this build
        snprintf(num, sizeof num, "%.9g", (double)c->value);
        if (!strpbrk(num, ".en")) strcat(num, ".0");   // a float literal, as TOML reads it
        if (c->owner == SM_PARAM_OWNER_ALL) put(buf, cap, &at, "\"%s\" = %s\n", nm, num);
        else owner_text(c->sym, c->owner, ow, sizeof ow), put(buf, cap, &at, "\"%s@%s\" = %s\n", nm, ow, num);
    }
    if (p->controls) {
        put(buf, cap, &at, "\n[controls]\n");
        for (s32 i = 0; i < SM_INOPT_COUNT; i++)
            if (p->controls & SM_INOPT_BIT(i)) put(buf, cap, &at, "%s = true\n", sm_inopt_name((SmInOpt)i));
    }
    if (cap) buf[at < cap ? at : cap - 1] = 0;
    return at;
}
