// ctlname.c — see ctlname.h.
#include "ctlname.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#define ctln_mkdir(p) _mkdir(p)
#define ctln_rmdir(p) _rmdir(p)
#else
#include <unistd.h>
#define ctln_mkdir(p) mkdir((p), 0755)
#define ctln_rmdir(p) rmdir(p)
#endif

static bool name_char(char c) { return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'); }

bool ctln_ok(const char *name)
{
    if (!name) return false;
    size_t n = strlen(name);
    if (!n || n >= CTLN_LEN) return false;
    for (size_t i = 0; i < n; i++)
        if (!name_char(name[i])) return false;
    return true;
}

void ctln_clean(const char *in, char out[CTLN_LEN])
{
    size_t k = 0;
    for (; in && *in && k + 1 < CTLN_LEN; in++) {
        char c = *in >= 'a' && *in <= 'z' ? (char)(*in - 32) : *in;
        if (name_char(c)) out[k++] = c;
    }
    out[k] = 0;
}

static void names_dir(const char *dir, char *out, size_t n) { snprintf(out, n, "%s/controls/names", dir); }
static void name_dir(const char *dir, const char *name, char *out, size_t n) { snprintf(out, n, "%s/controls/names/%s", dir, name); }
static void type_path(const char *dir, const char *name, CtlDevType t, char *out, size_t n)
{
    snprintf(out, n, "%s/controls/names/%s/%s.toml", dir, name, ctld_type_name(t));
}

static bool mk(const char *p, char *err, size_t errlen)
{
    if (ctln_mkdir(p) != 0 && errno != EEXIST) {
        snprintf(err, errlen, "can't make %s: %s", p, strerror(errno));
        return false;
    }
    return true;
}

static bool ensure(const char *dir, const char *name, char *err, size_t errlen)
{
    char p[CTLP_PATH_MAX];
    snprintf(p, sizeof p, "%s/controls", dir);
    if (!mk(p, err, errlen)) return false;
    names_dir(dir, p, sizeof p);
    if (!mk(p, err, errlen)) return false;
    if (!name) return true;
    name_dir(dir, name, p, sizeof p);
    return mk(p, err, errlen);
}

static int cmp_names(const void *a, const void *b) { return strcmp((const char *)a, (const char *)b); }

s32 ctln_list(const char *dir, char names[][CTLN_LEN], s32 max)
{
    char nd[CTLP_PATH_MAX];
    names_dir(dir, nd, sizeof nd);
    DIR *d = opendir(nd);
    if (!d) return 0;
    s32 n = 0;
    struct dirent *e;
    while ((e = readdir(d)) && n < max) {
        if (!ctln_ok(e->d_name)) continue;
        char p[CTLP_PATH_MAX + 64];
        struct stat st;
        snprintf(p, sizeof p, "%s/%s", nd, e->d_name);
        if (stat(p, &st) != 0 || !S_ISDIR(st.st_mode)) continue;
        snprintf(names[n++], CTLN_LEN, "%s", e->d_name);
    }
    closedir(d);
    qsort(names, (size_t)n, CTLN_LEN, cmp_names);
    return n;
}

bool ctln_exists(const char *dir, const char *name)
{
    if (!ctln_ok(name)) return false;
    char p[CTLP_PATH_MAX];
    struct stat st;
    name_dir(dir, name, p, sizeof p);
    return stat(p, &st) == 0 && S_ISDIR(st.st_mode);
}

int ctln_save(const char *dir, const char *name, CtlDevType t, const CtlProfile *p, char *err, size_t errlen)
{
    if (!ctln_ok(name) || (u32)t >= CTLD_TYPES) {
        snprintf(err, errlen, "'%s' is not a name (1 to 4 of A-Z, 0-9)", name ? name : "");
        return -1;
    }
    if (!ctln_exists(dir, name)) {
        snprintf(err, errlen, "no name '%s'", name);
        return -1;
    }
    CtlProfile q = *p;
    snprintf(q.name, sizeof q.name, "%s", name);
    char path[CTLP_PATH_MAX];
    type_path(dir, name, t, path, sizeof path);
    return ctlp_save_file(path, &q, err, errlen);
}

int ctln_load(const char *dir, const char *name, CtlDevType t, CtlProfile *p, char *err, size_t errlen)
{
    ctlp_init(p, ctln_ok(name) ? name : "");
    if (!ctln_exists(dir, name) || (u32)t >= CTLD_TYPES) {
        snprintf(err, errlen, "no name '%s'", name ? name : "");
        return -1;
    }
    char path[CTLP_PATH_MAX];
    type_path(dir, name, t, path, sizeof path);
    const int r = ctlp_load_file(path, p, err, errlen);
    if (r == 1 || r == -1) ctlp_init(p, name);   // (missing: the type's defaults; malformed: the defaults, err says why)
    else snprintf(p->name, sizeof p->name, "%s", name);
    return r < 0 ? -1 : 0;
}

int ctln_create(const char *dir, const char *name, const CtlProfile *from, char *err, size_t errlen)
{
    if (!ctln_ok(name)) {
        snprintf(err, errlen, "'%s' is not a name (1 to 4 of A-Z, 0-9)", name ? name : "");
        return -1;
    }
    if (ctln_exists(dir, name)) {
        snprintf(err, errlen, "%s exists", name);
        return -1;
    }
    if (!ensure(dir, name, err, errlen)) return -1;
    for (s32 t = 0; t < CTLD_TYPES && from; t++)
        if (ctln_save(dir, name, (CtlDevType)t, &from[t], err, errlen) != 0) return -1;
    return 0;
}

int ctln_delete(const char *dir, const char *name, char *err, size_t errlen)
{
    if (!ctln_exists(dir, name)) {
        snprintf(err, errlen, "no name '%s'", name ? name : "");
        return -1;
    }
    char p[CTLP_PATH_MAX];
    for (s32 t = 0; t < CTLD_TYPES; t++) {
        type_path(dir, name, (CtlDevType)t, p, sizeof p);
        remove(p);   // (a type never saved has no file)
        char tmp[CTLP_PATH_MAX + 8];
        snprintf(tmp, sizeof tmp, "%s.tmp", p);
        remove(tmp);
    }
    name_dir(dir, name, p, sizeof p);
    if (ctln_rmdir(p) != 0) {
        snprintf(err, errlen, "can't delete %s: %s (a file of someone else's in it?)", p, strerror(errno));
        return -1;
    }
    return 0;
}

// --- the move from the profiles ---

// A free name made from `want` (cleaned; a clash gets a digit at its end; nothing left: "P<n>"), not among the `n` made so far.
static void unique_name(const char *want, char made[][CTLN_LEN], s32 n, s32 idx, char out[CTLN_LEN])
{
    char base[CTLN_LEN];
    ctln_clean(want, base);
    if (!base[0]) snprintf(base, sizeof base, "P%d", (int)(idx + 1) % 1000);
    snprintf(out, CTLN_LEN, "%s", base);
    for (s32 k = 2; k < 100; k++) {
        bool taken = false;
        for (s32 i = 0; i < n; i++) taken |= !strcmp(made[i], out);
        if (!taken) return;
        const size_t keep = k < 10 ? 3 : 2;   // (room for the digits: 4 characters at most)
        snprintf(out, CTLN_LEN, "%.*s%d", (int)(strlen(base) < keep ? strlen(base) : keep), base, (int)k);
    }
}

static bool keys_custom(const s16 keys[CTLP_KEYS])
{
    for (s32 i = 0; i < CTLP_KEYS; i++)
        if (keys[i]) return true;
    return false;
}

s32 ctln_migrate_profiles(const char *dir, const s16 keys[2][CTLP_KEYS], s32 walk, CtlAssignments *as, char *err, size_t errlen)
{
    char nd[CTLP_PATH_MAX];
    struct stat st;
    names_dir(dir, nd, sizeof nd);
    if (stat(nd, &st) == 0) return 0;   // (moved already, or names made since)
    static char old[CTLP_MAX_PROFILES][CTLP_NAME_MAX];
    static char made[CTLP_MAX_PROFILES + 2][CTLN_LEN];
    const s32 n = ctlp_list(dir, old, CTLP_MAX_PROFILES, NULL);
    const bool walk_custom = walk > 0 && walk != CTL_WALK_DEFAULT;
    s32 nmade = 0, as_made[CTLP_MAX_PROFILES];
    for (s32 i = 0; i < n; i++) {
        CtlProfile p;
        as_made[i] = -1;
        if (ctlp_load(dir, old[i], &p, err, errlen) != 0) continue;   // (ctlp_list read it: a race only)
        unique_name(old[i], made, nmade, i, made[nmade]);
        as_made[i] = nmade;
        CtlProfile three[CTLD_TYPES] = { p, p, p };
        if (ctln_create(dir, made[nmade], three, err, errlen) != 0) return -1;
        nmade++;
    }
    // the ports' defaults onto the positions those ports read; the keyboard halves' keys into the keyboard layouts
    for (s32 port = 0; port < 4; port++) {
        char pname[CTLP_NAME_MAX];
        if (!ctlp_port_default(dir, port, pname, sizeof pname)) continue;
        s32 at = -1;
        for (s32 i = 0; i < n; i++)
            if (!strcmp(old[i], pname)) at = as_made[i];
        if (at < 0) continue;   // (a default whose profile is gone)
        const char *name = made[at];
        ctlpos_set_name(as, ctlpos_pad(port), name);
        ctlpos_set_name(as, ctlpos_gc(0, port), name);
        if (port < 2) ctlpos_set_name(as, ctlpos_keys(port), name);
    }
    for (s32 h = 0; h < 2; h++) {
        if (!keys_custom(keys[h]) && !walk_custom) continue;
        const char *on = ctlpos_name(as, ctlpos_keys(h));
        char name[CTLN_LEN];
        snprintf(name, sizeof name, "%s", on);
        if (!name[0]) {   // (custom keys on a half no profile was the default of: a name of its own)
            unique_name(h ? "P2" : "P1", made, nmade, h, name);
            if (ctln_create(dir, name, NULL, err, errlen) != 0) return -1;
            snprintf(made[nmade++], CTLN_LEN, "%s", name);
            ctlpos_set_name(as, ctlpos_keys(h), name);
        }
        CtlProfile k;
        if (ctln_load(dir, name, CTLD_KEYS, &k, err, errlen) != 0) return -1;
        memcpy(k.keys, keys[h], sizeof k.keys);
        if (walk_custom) ctlp_set(&k, CTLP_TAB_ALL, CTL_F_WALK, walk);
        if (ctln_save(dir, name, CTLD_KEYS, &k, err, errlen) != 0) return -1;
    }
    return nmade;
}
