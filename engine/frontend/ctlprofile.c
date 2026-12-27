// ctlprofile.c — see ctlprofile.h.
#include "ctlprofile.h"

#include <dirent.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#define ctlp_mkdir(p) _mkdir(p)
#else
#define ctlp_mkdir(p) mkdir((p), 0755)
#endif

#define CTLP_VERSION 1

static const char *const kLocalNames[CTL_F_COUNT - CTL_F_SIM_COUNT] = {
    "map_a", "map_b", "map_x", "map_y", "map_z", "map_l", "map_r", "map_dup", "map_ddown", "map_dleft", "map_dright", "map_cstick",
    "deadzone", "rumble", "light_shield", "brawl_shield", "walk",
};
static const char *const kKeyNames[CTLP_KEYS] = { "stick_left", "stick_right", "stick_down", "stick_up", "walk", "a", "b", "jump",
                                                  "shield", "grab", "c_left", "c_right", "c_down", "c_up", "start" };
static const char *const kBrawlShield[2] = { "default", "click" };
static const char *const kActs[CTL_ACT_COUNT] = { "default", "attack", "special", "jump", "shield", "grab", "taunt", "smash", "none" };
static const char *const kFlag[3] = { "default", "off", "on" };
static const char *const kTabs[CTLP_TABS] = { "all", "ssb64", "melee", "brawl", "sm4sh", "ultimate" };
_Static_assert(MGAME_SSB64 == 0 && MGAME_MELEE == 1 && MGAME_BRAWL == 2 && MGAME_SM4SH == 3 && MGAME_ULTIMATE == 4 && CTLP_TABS == 6,
               "the tab names follow ManifestGame");

// --- fields ---

bool ctlp_field_is_sim(CtlField f) { return (u32)f < CTL_F_SIM_COUNT; }

const char *ctlp_field_name(CtlField f)
{
    if (ctlp_field_is_sim(f)) return sm_inopt_name((SmInOpt)f);
    return (u32)f < CTL_F_COUNT ? kLocalNames[f - CTL_F_SIM_COUNT] : "?";
}

s32 ctlp_field_find(const char *name, size_t len)
{
    s32 o = sm_inopt_find(name, len);
    if (o >= 0) return o;
    for (s32 i = CTL_F_SIM_COUNT; i < CTL_F_COUNT; i++)
        if (strlen(kLocalNames[i - CTL_F_SIM_COUNT]) == len && !memcmp(kLocalNames[i - CTL_F_SIM_COUNT], name, len)) return i;
    return -1;
}

static bool is_map(CtlField f) { return f >= CTL_F_MAP_A && f <= CTL_F_MAP_CSTICK; }

s32 ctlp_field_max(CtlField f)
{
    if (ctlp_field_is_sim(f)) return sm_inopt_max((SmInOpt)f);
    if (is_map(f)) return CTL_ACT_COUNT - 1;
    if (f == CTL_F_DEADZONE) return CTL_DEADZONE_MAX;
    if (f == CTL_F_RUMBLE || f == CTL_F_LIGHT_SHIELD) return SM_INV_ON;
    if (f == CTL_F_BRAWL_SHIELD) return CTL_BRAWL_SHIELD_CLICK;
    if (f == CTL_F_WALK) return CTL_WALK_MAX;
    return -1;
}

const char *ctlp_value_name(CtlField f, s32 v, char *out, size_t n)
{
    if (ctlp_field_is_sim(f)) return sm_inopt_value_name((SmInOpt)f, v, out, n);
    if (is_map(f) && v >= 0 && v < CTL_ACT_COUNT) snprintf(out, n, "%s", kActs[v]);
    else if ((f == CTL_F_RUMBLE || f == CTL_F_LIGHT_SHIELD) && v >= 0 && v <= 2) snprintf(out, n, "%s", kFlag[v]);
    else if (f == CTL_F_BRAWL_SHIELD && v >= 0 && v <= 1) snprintf(out, n, "%s", kBrawlShield[v]);
    else snprintf(out, n, "%d", (int)v);
    return out;
}

static bool word_eq(const char *t, size_t len, const char *w) { return strlen(w) == len && !memcmp(t, w, len); }

static s32 parse_uint(const char *t, size_t len)
{
    if (!len || len > 6) return -1;
    s32 v = 0;
    for (size_t i = 0; i < len; i++) {
        if (t[i] < '0' || t[i] > '9') return -1;
        v = v * 10 + (t[i] - '0');
    }
    return v;
}

s32 ctlp_parse_value(CtlField f, const char *text, size_t len)
{
    if (ctlp_field_is_sim(f)) return sm_inopt_parse_value((SmInOpt)f, text, len);
    if ((u32)f >= CTL_F_COUNT) return -1;
    if (word_eq(text, len, "default")) return 0;
    if (is_map(f)) {
        for (s32 i = 0; i < CTL_ACT_COUNT; i++)
            if (word_eq(text, len, kActs[i])) return i;
    } else if (f == CTL_F_RUMBLE || f == CTL_F_LIGHT_SHIELD) {
        for (s32 i = 0; i < 3; i++)
            if (word_eq(text, len, kFlag[i])) return i;
    } else if (f == CTL_F_BRAWL_SHIELD) {
        for (s32 i = 0; i < 2; i++)
            if (word_eq(text, len, kBrawlShield[i])) return i;
    }
    s32 v = parse_uint(text, len);
    return v >= 0 && v <= ctlp_field_max(f) ? v : -1;
}

s32 ctlp_tab_find(const char *name, size_t len)
{
    for (s32 i = 0; i < CTLP_TABS; i++)
        if (word_eq(name, len, kTabs[i])) return i;
    return -1;
}

const char *ctlp_tab_name(s32 tab) { return tab >= 0 && tab < CTLP_TABS ? kTabs[tab] : "?"; }

// --- a profile in memory ---

void ctlp_init(CtlProfile *p, const char *name)
{
    memset(p, 0, sizeof *p);
    snprintf(p->name, sizeof p->name, "%s", name ? name : "");
}

static bool tab_ok(s32 tab) { return tab >= 0 && tab < CTLP_TABS; }

s32 ctlp_get(const CtlProfile *p, s32 tab, CtlField f)
{
    if (!tab_ok(tab) || (u32)f >= CTL_F_COUNT) return 0;
    if (tab != CTLP_TAB_ALL && ((p->tab[tab].set >> f) & 1u)) return p->tab[tab].v[f];
    return p->tab[CTLP_TAB_ALL].v[f];
}

bool ctlp_set(CtlProfile *p, s32 tab, CtlField f, s32 v)
{
    if (!tab_ok(tab) || (u32)f >= CTL_F_COUNT || v < 0 || v > ctlp_field_max(f)) return false;
    p->tab[tab].v[f] = (s16)v;
    if (tab != CTLP_TAB_ALL) p->tab[tab].set |= 1u << f;
    return true;
}

bool ctlp_overridden(const CtlProfile *p, s32 tab, CtlField f)
{
    return tab_ok(tab) && tab != CTLP_TAB_ALL && (u32)f < CTL_F_COUNT && ((p->tab[tab].set >> f) & 1u);
}

void ctlp_reset(CtlProfile *p, s32 tab, CtlField f)
{
    if (!tab_ok(tab) || (u32)f >= CTL_F_COUNT) return;
    p->tab[tab].v[f] = 0;
    p->tab[tab].set &= ~(1u << f);
}

void ctlp_reset_tab(CtlProfile *p, s32 tab)
{
    if (tab_ok(tab)) memset(&p->tab[tab], 0, sizeof p->tab[tab]);
}

void ctlp_copy_overrides(CtlProfile *p, s32 from_tab, s32 to_tab)
{
    if (!tab_ok(from_tab) || !tab_ok(to_tab) || from_tab == CTLP_TAB_ALL || to_tab == CTLP_TAB_ALL || from_tab == to_tab) return;
    p->tab[to_tab] = p->tab[from_tab];
}

s32 ctlp_resolve_field(const CtlProfile *p, s32 mgame, CtlField f)
{
    if (mgame < 0 || mgame >= MGAME_COUNT) return ctlp_get(p, CTLP_TAB_ALL, f);
    return ctlp_get(p, CTLP_TAB_GAME(mgame), f);
}

SmInputOpts ctlp_resolve(const CtlProfile *p, s32 mgame)
{
    SmInputOpts o;
    memset(&o, 0, sizeof o);
    for (s32 f = 0; f < CTL_F_SIM_COUNT; f++) sm_inopts_set(&o, (SmInOpt)f, ctlp_resolve_field(p, mgame, (CtlField)f));
    return o;
}

void ctlp_resolve_all(const CtlProfile *p, SmInputOpts out[MGAME_COUNT])
{
    for (s32 g = 0; g < MGAME_COUNT; g++) out[g] = ctlp_resolve(p, g);
}

// --- text ---

bool ctlp_name_ok(const char *name)
{
    if (!name) return false;
    size_t n = strlen(name);
    if (!n || n >= CTLP_NAME_MAX) return false;
    bool any = false;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)name[i];
        if (c < 0x20 || c == 0x7F || c == '"' || c == '\\') return false;
        if (c != ' ') any = true;
    }
    return any;
}

// One line's key = value: the value as text (a string's inside, or an integer's digits). False: not that shape.
static bool split_kv(const char *line, const char **k, size_t *kl, const char **v, size_t *vl, bool *quoted)
{
    const char *p = line;
    while (*p == ' ' || *p == '\t') p++;
    *k = p;
    while (*p && *p != '=' && *p != ' ' && *p != '\t') p++;
    *kl = (size_t)(p - *k);
    while (*p == ' ' || *p == '\t') p++;
    if (*p != '=' || !*kl) return false;
    p++;
    while (*p == ' ' || *p == '\t') p++;
    *quoted = *p == '"';
    if (*quoted) {
        p++;
        *v = p;
        while (*p && *p != '"') {
            if (*p == '\\') return false;   // (names never hold one: ctlp_name_ok)
            p++;
        }
        if (*p != '"') return false;
        *vl = (size_t)(p - *v);
        p++;
    } else {
        *v = p;
        while (*p && *p != ' ' && *p != '\t' && *p != '#') p++;
        *vl = (size_t)(p - *v);
        if (!*vl) return false;
    }
    while (*p == ' ' || *p == '\t') p++;
    return !*p || *p == '#';
}

#define KEYS_TABLE (-2)   // (ctlp_parse: the [keys] table)
int ctlp_parse(CtlProfile *p, const char *text, size_t len, char *err, size_t errlen)
{
    s32 tab = -1;   // -1: the top (version, name)
    s32 version = 0;
    bool named = false;
    s32 lineno = 0;
    size_t at = 0;
    while (at < len) {
        const char *nl = memchr(text + at, '\n', len - at);
        size_t ll = nl ? (size_t)(nl - (text + at)) : len - at;
        char line[512];
        lineno++;
        if (ll >= sizeof line) {
            snprintf(err, errlen, "line %d: too long", (int)lineno);
            return -1;
        }
        memcpy(line, text + at, ll);
        line[ll] = 0;
        at += ll + (nl ? 1 : 0);
        if (ll && line[ll - 1] == '\r') line[--ll] = 0;
        const char *q = line;
        while (*q == ' ' || *q == '\t') q++;
        if (!*q || *q == '#') continue;
        if (*q == '[') {
            const char *e = strchr(q, ']');
            const char *r = e ? e + 1 : NULL;
            while (r && (*r == ' ' || *r == '\t')) r++;
            s32 t = e ? ctlp_tab_find(q + 1, (size_t)(e - q - 1)) : -1;
            if (e && word_eq(q + 1, (size_t)(e - q - 1), "keys")) t = KEYS_TABLE;
            if (t == -1 || (r && *r && *r != '#')) {
                snprintf(err, errlen, "line %d: unknown table '%s' (all, ssb64, melee, brawl, sm4sh, ultimate, keys)", (int)lineno, q);
                return -1;
            }
            if (!version) {
                snprintf(err, errlen, "line %d: a table before the file's version", (int)lineno);
                return -1;
            }
            tab = t;
            continue;
        }
        const char *k, *v;
        size_t kl, vl;
        bool quoted;
        if (!split_kv(q, &k, &kl, &v, &vl, &quoted)) {
            snprintf(err, errlen, "line %d: expected key = \"value\" or key = integer", (int)lineno);
            return -1;
        }
        if (tab == -1) {
            if (word_eq(k, kl, "version") && !quoted) {
                version = parse_uint(v, vl);
                if (version != CTLP_VERSION) {
                    snprintf(err, errlen, "line %d: version %.*s (this build reads version %d)", (int)lineno, (int)vl, v, CTLP_VERSION);
                    return -1;
                }
            } else if (word_eq(k, kl, "name") && quoted && vl < CTLP_NAME_MAX) {
                memcpy(p->name, v, vl);
                p->name[vl] = 0;
                named = true;
            } else {
                snprintf(err, errlen, "line %d: unknown key '%.*s'", (int)lineno, (int)kl, k);
                return -1;
            }
            continue;
        }
        if (tab == KEYS_TABLE) {   // an action's key: a scancode (1..1023)
            s32 a = -1, code = quoted ? -1 : parse_uint(v, vl);
            for (s32 i = 0; i < CTLP_KEYS; i++)
                if (word_eq(k, kl, kKeyNames[i])) a = i;
            if (a < 0 || code < 0 || code > 1023) {
                snprintf(err, errlen, "line %d: %s '%.*s = %.*s'", (int)lineno, a < 0 ? "unknown key action" : "not a key code", (int)kl, k,
                         (int)vl, v);
                return -1;
            }
            p->keys[a] = (s16)code;
            continue;
        }
        s32 f = ctlp_field_find(k, kl);
        s32 val = f >= 0 ? ctlp_parse_value((CtlField)f, v, vl) : -1;
        if (f < 0 || val < 0) {
            snprintf(err, errlen, "line %d: %s '%.*s = %.*s'", (int)lineno, f < 0 ? "unknown field" : "not one of the field's values",
                     (int)kl, k, (int)vl, v);
            return -1;
        }
        ctlp_set(p, tab, (CtlField)f, val);
    }
    if (!version) {
        snprintf(err, errlen, "no version line");
        return -1;
    }
    if (!named || !ctlp_name_ok(p->name)) {
        snprintf(err, errlen, "no valid name line");
        return -1;
    }
    return 0;
}

typedef struct Out { char *buf; size_t cap, len; } Out;
static void put(Out *o, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void put(Out *o, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    char tmp[256];
    int w = vsnprintf(tmp, sizeof tmp, fmt, ap);
    va_end(ap);
    if (w < 0) return;
    if (o->len + (size_t)w < o->cap) memcpy(o->buf + o->len, tmp, (size_t)w), o->buf[o->len + (size_t)w] = 0;
    o->len += (size_t)w;
}

static void put_field(Out *o, CtlField f, s32 v)
{
    char vb[24];
    ctlp_value_name(f, v, vb, sizeof vb);
    bool num = f == CTL_F_DEADZONE || f == CTL_F_WALK || ((f == CTL_F_BUFFER || f == CTL_F_DELAY) && v != 0) || (f == CTL_F_PACK_BUFFER && v != 0 && v != SM_INOPT_PACKBUF_GAME);
    if (num) put(o, "%s = %d\n", ctlp_field_name(f), (int)v);
    else put(o, "%s = \"%s\"\n", ctlp_field_name(f), vb);
}

size_t ctlp_write(const CtlProfile *p, char *buf, size_t cap)
{
    Out o = { buf, cap, 0 };
    if (cap) buf[0] = 0;
    put(&o, "# smashengine controls profile (research/ui/controls_plan.md \xC2\xA7" "3): [all] is the All games tab, each game's table\n");
    put(&o, "# holds only what that game overrides. \"default\" (or 0) is the game's own default.\n");
    put(&o, "version = %d\n", CTLP_VERSION);
    put(&o, "name = \"%s\"\n", p->name);
    put(&o, "\n[all]\n");
    for (s32 f = 0; f < CTL_F_COUNT; f++) put_field(&o, (CtlField)f, p->tab[CTLP_TAB_ALL].v[f]);
    for (s32 t = 1; t < CTLP_TABS; t++) {
        if (!p->tab[t].set) continue;
        put(&o, "\n[%s]\n", kTabs[t]);
        for (s32 f = 0; f < CTL_F_COUNT; f++)
            if ((p->tab[t].set >> f) & 1u) put_field(&o, (CtlField)f, p->tab[t].v[f]);
    }
    bool keys = false;
    for (s32 i = 0; i < CTLP_KEYS; i++) keys |= p->keys[i] != 0;
    if (keys) {   // (a keyboard layout's keys: SDL scancodes, only the ones set)
        put(&o, "\n[keys]\n");
        for (s32 i = 0; i < CTLP_KEYS; i++)
            if (p->keys[i]) put(&o, "%s = %d\n", kKeyNames[i], (int)p->keys[i]);
    }
    return o.len;
}

// --- the store ---

static void file_stem(const char *name, char *out, size_t n)
{
    size_t j = 0;
    for (size_t i = 0; name[i] && j + 1 < n; i++) {
        char c = name[i];
        bool keep = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_';
        out[j++] = !keep ? '_' : (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;   // (lower case: one file per name on any file system)
    }
    out[j] = 0;
}

static void profiles_dir(const char *dir, char *out, size_t n) { snprintf(out, n, "%s/controls/profiles", dir); }

void ctlp_path(const char *dir, const char *name, char *out, size_t n)
{
    char stem[CTLP_NAME_MAX];
    file_stem(name, stem, sizeof stem);
    snprintf(out, n, "%s/controls/profiles/%s.toml", dir, stem);
}

static bool ensure_dirs(const char *dir, char *err, size_t errlen)
{
    char p[CTLP_PATH_MAX];
    snprintf(p, sizeof p, "%s/controls", dir);
    if (ctlp_mkdir(p) != 0 && errno != EEXIST) {
        snprintf(err, errlen, "can't make %s: %s", p, strerror(errno));
        return false;
    }
    profiles_dir(dir, p, sizeof p);
    if (ctlp_mkdir(p) != 0 && errno != EEXIST) {
        snprintf(err, errlen, "can't make %s: %s", p, strerror(errno));
        return false;
    }
    return true;
}

// The whole file, NUL-terminated (NULL: missing or unreadable; *missing says which).
static char *read_file(const char *path, size_t *len, bool *missing)
{
    FILE *f = fopen(path, "rb");
    *missing = !f && errno == ENOENT;
    if (!f) return NULL;
    char *buf = NULL;
    size_t n = 0, cap = 0;
    for (;;) {
        if (n + 4096 + 1 > cap) {
            cap = cap ? cap * 2 : 8192;
            if (cap > (1u << 20)) break;   // (a profile is a few KB)
            char *nb = realloc(buf, cap);
            if (!nb) break;
            buf = nb;
        }
        size_t r = fread(buf + n, 1, 4096, f);
        n += r;
        if (r < 4096) break;
    }
    fclose(f);
    if (!buf) return NULL;
    buf[n] = 0;
    *len = n;
    return buf;
}

static bool write_atomic(const char *path, const char *text, size_t len, char *err, size_t errlen)
{
    char tmp[CTLP_PATH_MAX + 8];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "wb");
    if (!f) {
        snprintf(err, errlen, "can't write %s: %s", tmp, strerror(errno));
        return false;
    }
    bool ok = fwrite(text, 1, len, f) == len;
    ok = (fclose(f) == 0) && ok;
#ifdef _WIN32
    if (ok) remove(path);   // (rename doesn't replace on Windows)
#endif
    if (ok) ok = rename(tmp, path) == 0;
    if (!ok) {
        snprintf(err, errlen, "can't write %s: %s", path, strerror(errno));
        remove(tmp);
    }
    return ok;
}

// Load the file at path. 0 ok, 1 missing, -1 malformed or unreadable (err).
static int load_path(const char *path, CtlProfile *p, char *err, size_t errlen)
{
    size_t len = 0;
    bool missing = false;
    char *text = read_file(path, &len, &missing);
    if (!text) {
        if (missing) return 1;
        snprintf(err, errlen, "can't read %s", path);
        return -1;
    }
    ctlp_init(p, NULL);
    char perr[200];
    int r = ctlp_parse(p, text, len, perr, sizeof perr);
    free(text);
    if (r != 0) {
        snprintf(err, errlen, "%s: %s", path, perr);
        return -1;
    }
    return 0;
}

int ctlp_load_file(const char *path, CtlProfile *p, char *err, size_t errlen) { return load_path(path, p, err, errlen); }

int ctlp_save_file(const char *path, const CtlProfile *p, char *err, size_t errlen)
{
    char buf[8192];
    size_t len = ctlp_write(p, buf, sizeof buf);
    if (len >= sizeof buf) {
        snprintf(err, errlen, "profile text too long");
        return -1;
    }
    return write_atomic(path, buf, len, err, errlen) ? 0 : -1;
}

int ctlp_load(const char *dir, const char *name, CtlProfile *p, char *err, size_t errlen)
{
    char path[CTLP_PATH_MAX];
    ctlp_path(dir, name, path, sizeof path);
    int r = load_path(path, p, err, errlen);
    if (r == 1) snprintf(err, errlen, "no profile '%s' (%s)", name, path);
    if (r == 0 && strcmp(p->name, name)) {
        snprintf(err, errlen, "%s holds profile '%s', not '%s'", path, p->name, name);
        r = -1;
    }
    return r == 0 ? 0 : -1;
}

bool ctlp_exists(const char *dir, const char *name)
{
    char path[CTLP_PATH_MAX];
    struct stat st;
    ctlp_path(dir, name, path, sizeof path);
    return stat(path, &st) == 0;
}

int ctlp_save(const char *dir, const CtlProfile *p, char *err, size_t errlen)
{
    if (!ctlp_name_ok(p->name)) {
        snprintf(err, errlen, "'%s' is not a profile name (1..%d printable characters, no quotes or backslashes)", p->name, CTLP_NAME_MAX - 1);
        return -1;
    }
    if (!ensure_dirs(dir, err, errlen)) return -1;
    char path[CTLP_PATH_MAX];
    ctlp_path(dir, p->name, path, sizeof path);
    CtlProfile old;
    char lerr[300];
    int r = load_path(path, &old, lerr, sizeof lerr);
    if (r < 0) {
        snprintf(err, errlen, "not overwriting a file that doesn't parse (fix or delete it first): %s", lerr);
        return -1;
    }
    if (r == 0 && strcmp(old.name, p->name)) {
        snprintf(err, errlen, "%s already holds profile '%s' (a name too like '%s')", path, old.name, p->name);
        return -1;
    }
    char buf[8192];
    size_t len = ctlp_write(p, buf, sizeof buf);
    if (len >= sizeof buf) {
        snprintf(err, errlen, "profile text too long");
        return -1;
    }
    return write_atomic(path, buf, len, err, errlen) ? 0 : -1;
}

static int cmp_names(const void *a, const void *b) { return strcmp((const char *)a, (const char *)b); }

s32 ctlp_list(const char *dir, char names[][CTLP_NAME_MAX], s32 max, s32 *bad)
{
    char pd[CTLP_PATH_MAX];
    profiles_dir(dir, pd, sizeof pd);
    if (bad) *bad = 0;
    DIR *d = opendir(pd);
    if (!d) return 0;
    s32 n = 0;
    struct dirent *e;
    while ((e = readdir(d)) && n < max) {
        size_t l = strlen(e->d_name);
        if (l < 6 || strcmp(e->d_name + l - 5, ".toml")) continue;
        char path[CTLP_PATH_MAX + 300];
        snprintf(path, sizeof path, "%s/%s", pd, e->d_name);
        CtlProfile p;
        char err[300];
        if (load_path(path, &p, err, sizeof err) != 0) {
            if (bad) (*bad)++;
            continue;
        }
        snprintf(names[n++], CTLP_NAME_MAX, "%s", p.name);
    }
    closedir(d);
    qsort(names, (size_t)n, CTLP_NAME_MAX, cmp_names);
    return n;
}

int ctlp_create(const char *dir, const char *name, char *err, size_t errlen)
{
    if (!ctlp_name_ok(name)) {
        snprintf(err, errlen, "'%s' is not a profile name", name ? name : "");
        return -1;
    }
    if (ctlp_exists(dir, name)) {
        snprintf(err, errlen, "a profile named '%s' (or one too like it) exists", name);
        return -1;
    }
    CtlProfile p;
    ctlp_init(&p, name);
    return ctlp_save(dir, &p, err, errlen);
}

int ctlp_copy(const char *dir, const char *from, const char *to, char *err, size_t errlen)
{
    CtlProfile p;
    if (ctlp_load(dir, from, &p, err, errlen) != 0) return -1;
    if (!ctlp_name_ok(to)) {
        snprintf(err, errlen, "'%s' is not a profile name", to ? to : "");
        return -1;
    }
    if (ctlp_exists(dir, to)) {
        snprintf(err, errlen, "a profile named '%s' (or one too like it) exists", to);
        return -1;
    }
    snprintf(p.name, sizeof p.name, "%s", to);
    return ctlp_save(dir, &p, err, errlen);
}

int ctlp_delete(const char *dir, const char *name, char *err, size_t errlen)
{
    char path[CTLP_PATH_MAX];
    ctlp_path(dir, name, path, sizeof path);
    if (remove(path) != 0) {
        snprintf(err, errlen, "can't delete %s: %s", path, strerror(errno));
        return -1;
    }
    return 0;
}

int ctlp_rename(const char *dir, const char *from, const char *to, char *err, size_t errlen)
{
    CtlProfile p;
    if (ctlp_load(dir, from, &p, err, errlen) != 0) return -1;
    if (!ctlp_name_ok(to)) {
        snprintf(err, errlen, "'%s' is not a profile name", to ? to : "");
        return -1;
    }
    char a[CTLP_PATH_MAX], b[CTLP_PATH_MAX];
    ctlp_path(dir, from, a, sizeof a);
    ctlp_path(dir, to, b, sizeof b);
    bool same_file = !strcmp(a, b);   // (only the display name changes: "fox" -> "Fox!")
    if (!same_file && ctlp_exists(dir, to)) {
        snprintf(err, errlen, "a profile named '%s' (or one too like it) exists", to);
        return -1;
    }
    snprintf(p.name, sizeof p.name, "%s", to);
    char buf[8192];
    size_t len = ctlp_write(&p, buf, sizeof buf);
    if (len >= sizeof buf || !write_atomic(b, buf, len, err, errlen)) return -1;
    if (!same_file && remove(a) != 0) {
        snprintf(err, errlen, "renamed, but can't delete the old %s: %s", a, strerror(errno));
        return -1;
    }
    // a port default that named it follows it
    for (s32 port = 0; port < 8; port++) {
        char cur[CTLP_NAME_MAX];
        if (ctlp_port_default(dir, port, cur, sizeof cur) && !strcmp(cur, from)) ctlp_set_port_default(dir, port, to, err, errlen);
    }
    return 0;
}

// --- the per-port defaults ---

#define CTLP_PORTS 8
typedef struct Ports { char name[CTLP_PORTS][CTLP_NAME_MAX]; } Ports;

static void ports_path(const char *dir, char *out, size_t n) { snprintf(out, n, "%s/controls/ports.toml", dir); }

// 0 ok (missing: all empty), -1 malformed.
static int ports_load(const char *dir, Ports *ps, char *err, size_t errlen)
{
    memset(ps, 0, sizeof *ps);
    char path[CTLP_PATH_MAX];
    ports_path(dir, path, sizeof path);
    size_t len = 0;
    bool missing = false;
    char *text = read_file(path, &len, &missing);
    if (!text) {
        if (missing) return 0;
        snprintf(err, errlen, "can't read %s", path);
        return -1;
    }
    s32 lineno = 0;
    bool in_ports = false, versioned = false;
    int r = 0;
    for (char *line = text; line && *line && r == 0;) {
        char *nl = strchr(line, '\n');
        if (nl) *nl = 0;
        lineno++;
        size_t ll = strlen(line);
        if (ll && line[ll - 1] == '\r') line[ll - 1] = 0;
        const char *q = line;
        while (*q == ' ' || *q == '\t') q++;
        const char *k, *v;
        size_t kl, vl;
        bool quoted;
        if (!*q || *q == '#') {
        } else if (!strncmp(q, "[ports]", 7) && versioned) {
            in_ports = true;
        } else if (split_kv(q, &k, &kl, &v, &vl, &quoted)) {
            if (!in_ports && word_eq(k, kl, "version") && !quoted && parse_uint(v, vl) == CTLP_VERSION) versioned = true;
            else if (in_ports && quoted && kl == 2 && (k[0] == 'p') && k[1] >= '1' && k[1] < '1' + CTLP_PORTS && vl < CTLP_NAME_MAX) {
                memcpy(ps->name[k[1] - '1'], v, vl);
                ps->name[k[1] - '1'][vl] = 0;
            } else r = -1;
        } else r = -1;
        line = nl ? nl + 1 : NULL;
    }
    free(text);
    if (r || !versioned) {
        snprintf(err, errlen, "%s: line %d: not a ports file (version = 1, [ports] p1 = \"NAME\")", path, (int)lineno);
        return -1;
    }
    return 0;
}

bool ctlp_port_default(const char *dir, s32 port, char *out, size_t n)
{
    Ports ps;
    char err[300];
    if (port < 0 || port >= CTLP_PORTS || ports_load(dir, &ps, err, sizeof err) != 0 || !ps.name[port][0]) return false;
    snprintf(out, n, "%s", ps.name[port]);
    return true;
}

int ctlp_set_port_default(const char *dir, s32 port, const char *name, char *err, size_t errlen)
{
    if (port < 0 || port >= CTLP_PORTS) {
        snprintf(err, errlen, "port %d out of range", (int)port);
        return -1;
    }
    if (name && *name && !ctlp_name_ok(name)) {
        snprintf(err, errlen, "'%s' is not a profile name", name);
        return -1;
    }
    Ports ps;
    char lerr[300];
    if (ports_load(dir, &ps, lerr, sizeof lerr) != 0) {
        snprintf(err, errlen, "not overwriting a file that doesn't parse: %s", lerr);
        return -1;
    }
    snprintf(ps.name[port], CTLP_NAME_MAX, "%s", name ? name : "");
    if (!ensure_dirs(dir, err, errlen)) return -1;
    char buf[1024];
    Out o = { buf, sizeof buf, 0 };
    put(&o, "# smashengine: the controls profile each port of this machine uses by default\nversion = %d\n\n[ports]\n", CTLP_VERSION);
    for (s32 i = 0; i < CTLP_PORTS; i++)
        if (ps.name[i][0]) put(&o, "p%d = \"%s\"\n", (int)i + 1, ps.name[i]);
    char path[CTLP_PATH_MAX];
    ports_path(dir, path, sizeof path);
    return o.len < sizeof buf && write_atomic(path, buf, o.len, err, errlen) ? 0 : -1;
}

bool ctlp_for_port(const char *dir, s32 port, CtlProfile *p, char *err, size_t errlen)
{
    char name[CTLP_NAME_MAX];
    char fallback[CTLP_NAME_MAX];
    snprintf(fallback, sizeof fallback, "P%d", (int)port + 1);
    if (!dir || !ctlp_port_default(dir, port, name, sizeof name)) {
        ctlp_init(p, fallback);
        return true;
    }
    if (ctlp_load(dir, name, p, err, errlen) == 0) return true;
    ctlp_init(p, fallback);
    return false;
}

int ctlp_port_adopt(const char *dir, s32 port, s32 tab, CtlField f, s32 v, char *err, size_t errlen)
{
    if (port < 0 || port >= CTLP_PORTS || tab <= CTLP_TAB_ALL || tab >= CTLP_TABS || f < 0 || f >= CTL_F_COUNT || v < 0 ||
        v > ctlp_field_max(f)) {
        snprintf(err, errlen, "port %d, tab %d, field %d = %d: not a port's game-tab value", (int)port, (int)tab, (int)f, (int)v);
        return -1;
    }
    char name[CTLP_NAME_MAX];
    bool had = ctlp_port_default(dir, port, name, sizeof name);
    if (!had) snprintf(name, sizeof name, "P%d", (int)port + 1);
    CtlProfile p;
    if (had || ctlp_exists(dir, name)) {
        if (ctlp_load(dir, name, &p, err, errlen) != 0) return -1;
    } else {
        ctlp_init(&p, name);
    }
    if (ctlp_overridden(&p, tab, f)) return 0;
    if (!ctlp_set(&p, tab, f, v) || ctlp_save(dir, &p, err, errlen) != 0) return -1;
    if (!had && ctlp_set_port_default(dir, port, p.name, err, errlen) != 0) return -1;
    return 1;
}
