// ult_assets.c — Ultimate's asset catalogue: see ult_assets.h and research/assets.md "Ultimate". Render side (ultimaterender):
// libm allowed, never linked into the sim.
#include "ult_assets.h"
#include "ult_assets_fx.h"

#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#ifdef _WIN32
#include <direct.h>
#include <process.h>
#define getpid _getpid
#define popen _popen
#define pclose _pclose
#else
#include <unistd.h>
#endif

#include "sm_cache.h"
#include "sm_assets.h"
#include "sm_path.h"
#include "ult_eff.h"
#include "ult_fighter.h"
#include "ult_fs.h"
#include "ult_game.h"
#include "ult_hash.h"
#include "ult_mdl.h"
#include "ult_motion.h"
#include "ult_prc.h"
#include "ult_xmb.h"

#define CAT_VERSION 9u   // bump whenever what the indexer writes changes

static f64 now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (f64)ts.tv_sec * 1e3 + (f64)ts.tv_nsec * 1e-6;
}

static void trim(char *s)
{
    size_t n = strlen(s);
    while (n && (s[n - 1] == ' ' || s[n - 1] == '\n' || s[n - 1] == '\r' || s[n - 1] == '\t')) s[--n] = 0;
    size_t k = 0;
    while (s[k] == ' ' || s[k] == '\t') k++;
    if (k) memmove(s, s + k, n - k + 1);
}

// Split "a | b | c" into at most max fields (in place).
static int fields(char *line, char **f, int max)
{
    int n = 0;
    char *p = line;
    while (n < max) {
        char *bar = strstr(p, " | ");
        f[n++] = p;
        if (!bar || n == max) break;
        *bar = 0;
        p = bar + 3;
    }
    for (int i = 0; i < n; i++) trim(f[i]);
    return n;
}

static void append(char *dst, size_t n, const char *s)
{
    size_t l = strlen(dst);
    if (!s[0] || l + 3 >= n) return;
    snprintf(dst + l, n - l, "%s%s", l ? "; " : "", s);
}

static void lower(char *d, size_t n, const char *s)
{
    size_t k = 0;
    for (; s[k] && k + 1 < n; k++) d[k] = (char)tolower((unsigned char)s[k]);
    d[k] = 0;
}

static bool ends_with(const char *s, const char *t)
{
    size_t a = strlen(s), b = strlen(t);
    return a >= b && !strcmp(s + a - b, t);
}

static int cmp_str(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

// --- a hash40 -> string map (the label list's directories) ------------------------------------------------------------------

typedef struct StrMap { u64 *k; char **v; u32 cap, n; } StrMap;

static void map_put(StrMap *m, u64 k, const char *v)
{
    if ((m->n + 1) * 2 > m->cap) {
        StrMap o = *m;
        m->cap = o.cap ? o.cap * 2 : 4096;
        m->k = calloc(m->cap, sizeof *m->k), m->v = calloc(m->cap, sizeof *m->v), m->n = 0;
        for (u32 i = 0; i < o.cap; i++)
            if (o.v[i]) {
                u32 j = (u32)(o.k[i] * 0x9E3779B97F4A7C15ull >> 32) & (m->cap - 1);
                while (m->v[j]) j = (j + 1) & (m->cap - 1);
                m->k[j] = o.k[i], m->v[j] = o.v[i], m->n++;
            }
        free(o.k), free(o.v);
    }
    u32 j = (u32)(k * 0x9E3779B97F4A7C15ull >> 32) & (m->cap - 1);
    while (m->v[j]) {
        if (m->k[j] == k) return;   // (the first label of a hash stays)
        j = (j + 1) & (m->cap - 1);
    }
    m->k[j] = k, m->v[j] = strdup(v), m->n++;
}

static const char *map_get(const StrMap *m, u64 k)
{
    if (!m->cap) return NULL;
    u32 j = (u32)(k * 0x9E3779B97F4A7C15ull >> 32) & (m->cap - 1);
    while (m->v[j]) {
        if (m->k[j] == k) return m->v[j];
        j = (j + 1) & (m->cap - 1);
    }
    return NULL;
}

static void map_free(StrMap *m)
{
    for (u32 i = 0; i < m->cap; i++) free(m->v[i]);
    free(m->k), free(m->v);
    memset(m, 0, sizeof *m);
}

typedef struct StrList { char **s; u32 n, cap; } StrList;
static void list_add(StrList *l, const char *s)
{
    if (l->n == l->cap) l->cap = l->cap ? l->cap * 2 : 256, l->s = realloc(l->s, sizeof *l->s * l->cap);
    l->s[l->n++] = strdup(s);
}
static void list_free(StrList *l)
{
    for (u32 i = 0; i < l->n; i++) free(l->s[i]);
    free(l->s);
    memset(l, 0, sizeof *l);
}

// --- role files ----------------------------------------------------------------------------------------------------------

typedef struct RoleLine { char key[160], cat[24], name[96], ev[12], ref[192], note[320]; } RoleLine;
typedef struct StageName { char folder[32], name[64], kind[12]; } StageName;

// The browser's group for a role category (what a piece does), as Melee's (research/assets.md), plus Ultimate's own.
static const struct { const char *cat, *group, *role; } kCats[] = {
    { "geometry", "stage geometry", "geometry" },  { "platform", "platforms", "platform" },     { "backdrop", "backdrops", "backdrop" },
    { "sky", "skies", "sky" },                     { "prop", "props", "prop" },                  { "moving", "moving objects", "moving" },
    { "hazard", "hazards", "hazard" },             { "effect", "stage effects", "effect" },     { "enemy", "enemies", "enemy" },
    { "logic", "logic (no meshes)", "logic" },     { "reflection", "reflection", "reflection" }, { "unused", "unused by the game", "unused" },
    { "shadow", "shadows", "shadow" },             { "light", "lights and glows", "light" },    { "floor", "spirit battle floors", "floor" },
};
static const char *cat_group(const char *cat, const char **role)
{
    for (size_t i = 0; i < sizeof kCats / sizeof kCats[0]; i++)
        if (!strcmp(kCats[i].cat, cat)) {
            if (role) *role = kCats[i].role;
            return kCats[i].group;
        }
    if (role) *role = "";
    return "not yet understood";
}
static u8 ev_of(const char *ev)
{
    if (!strcmp(ev, "traced")) return UASSET_EV_TRACED;
    if (!strcmp(ev, "inferred")) return UASSET_EV_INFERRED;
    return UASSET_EV_UNKNOWN;
}

// --- the catalogue being built --------------------------------------------------------------------------------------------

typedef struct LvdFile { char path[160]; u8 *d; u32 n; } LvdFile;
typedef struct StdatRef { u64 h; char path[160]; } StdatRef;
typedef struct Loc { char id[48], effect[64], model[64], joint[64], type[8]; } Loc;
typedef struct ResRef { u64 h; char table[24], field[40], type[64], stage[40], far_mesh[64], extra[96], states[160]; } ResRef;

typedef struct Build {
    UltAssetCat *c;
    u32 cap;
    const UltGame *g;
    const char *roles_dir;
    char ultx[1024], arc[1024], tmp[1024], labels[1024];
    StrMap dirs;              // hash40("<dir>/") -> "<dir>" (the label list)
    StrMap motion;            // hash40 of a labelled motion folder -> it
    StrList lvd_names, stdat_names;
    StrList extracted;        // what the scratch folder holds (removed at the end)
    StrList models;           // every folder of the archive with a model.numdlb, sorted
    StrList locators;         // every folder with an effect_locator.xmb
    StrList effects;          // the stage effect folders the label list names (effect/stage/<folder>)
    StrList fxpkgs;           // the other effect package folders ("<kind>/<owner>" of effect/<kind>/<owner>; ult_assets_fx.h)
    StrList effnames;         // the label list's package file names ("ef_mario.eff")
    RoleLine *roles;
    u32 nroles, croles;
    StageName *names;
    u32 nnames, cnames;
    // global tables
    struct { char kind[48], category[40], name[48]; } *items;
    u32 nitems;
    struct { char folder[40], attr[32]; u32 count; } *floors;   // spirit battles asking for a floor on a stage
    u32 nfloors, cfloors;
    ResRef *res;              // the adventure map's resource table, by model name
    u32 nres, cres;
} Build;

static UltAsset *push(Build *b)
{
    UltAssetCat *c = b->c;
    if (c->n == b->cap) {
        b->cap = b->cap ? b->cap * 2 : 2048;
        c->e = realloc(c->e, sizeof *c->e * b->cap);
    }
    UltAsset *e = &c->e[c->n++];
    memset(e, 0, sizeof *e);
    e->evidence = UASSET_EV_UNKNOWN;
    return e;
}

static UltAsset *fx_push(void *user) { return push(user); }

static const RoleLine *role_find(const Build *b, const char *key)
{
    for (u32 i = 0; i < b->nroles; i++)
        if (!strcmp(b->roles[i].key, key)) return &b->roles[i];
    return NULL;
}

static const StageName *stage_name(const Build *b, const char *folder)
{
    for (u32 i = 0; i < b->nnames; i++)
        if (!strcmp(b->names[i].folder, folder)) return &b->names[i];
    return NULL;
}

// Every <dir>/*.roles: "stage <folder> | <name> | <kind>" lines and "<kw> <key words> | <cat> | <name> | <ev> | <ref> | <note>"
// lines (kw: set, inst, map, item; the key is "<kw> <words>" as written).
static void roles_load(Build *b)
{
    DIR *dd = opendir(b->roles_dir);
    if (!dd) return;
    StrList files = { 0 };
    struct dirent *de;
    while ((de = readdir(dd)))
        if (ends_with(de->d_name, ".roles")) list_add(&files, de->d_name);
    closedir(dd);
    if (files.n) qsort(files.s, files.n, sizeof *files.s, cmp_str);
    for (u32 fi = 0; fi < files.n; fi++) {
        char path[1200];
        snprintf(path, sizeof path, "%s/%s", b->roles_dir, files.s[fi]);
        FILE *f = fopen(path, "r");
        if (!f) continue;
        char line[1400];
        while (fgets(line, sizeof line, f)) {
            trim(line);
            if (!line[0] || line[0] == '#' || !strncmp(line, "fighter ", 8) || !strncmp(line, "fx", 2)) continue;   // (the effect catalogue's: ult_assets_fx.c)
            char *fv[8];
            int nf = fields(line, fv, 8);
            if (!strncmp(fv[0], "stage ", 6) && nf >= 2) {
                if (b->nnames == b->cnames) b->cnames = b->cnames ? b->cnames * 2 : 256, b->names = realloc(b->names, sizeof *b->names * b->cnames);
                StageName *s = &b->names[b->nnames++];
                memset(s, 0, sizeof *s);
                snprintf(s->folder, sizeof s->folder, "%s", fv[0] + 6);
                trim(s->folder);
                snprintf(s->name, sizeof s->name, "%s", fv[1]);
                snprintf(s->kind, sizeof s->kind, "%s", nf >= 3 ? fv[2] : "versus");
                continue;
            }
            if (nf < 5) continue;
            if (b->nroles == b->croles) b->croles = b->croles ? b->croles * 2 : 256, b->roles = realloc(b->roles, sizeof *b->roles * b->croles);
            RoleLine *r = &b->roles[b->nroles++];
            memset(r, 0, sizeof *r);
            snprintf(r->key, sizeof r->key, "%s", fv[0]);
            snprintf(r->cat, sizeof r->cat, "%s", fv[1]);
            snprintf(r->name, sizeof r->name, "%s", fv[2]);
            snprintf(r->ev, sizeof r->ev, "%s", fv[3]);
            snprintf(r->ref, sizeof r->ref, "%s", fv[4]);
            if (nf >= 6) snprintf(r->note, sizeof r->note, "%s", fv[5]);
        }
        fclose(f);
    }
    list_free(&files);
}

// The role files' identity (their names and contents), mixed into the cache key: an edited role file rebuilds.
static u64 roles_hash(const char *dir)
{
    u64 h = 0x756C745F726F6C65ull;
    DIR *dd = opendir(dir);
    if (!dd) return h;
    StrList files = { 0 };
    struct dirent *de;
    while ((de = readdir(dd)))
        if (ends_with(de->d_name, ".roles")) list_add(&files, de->d_name);
    closedir(dd);
    if (files.n) qsort(files.s, files.n, sizeof *files.s, cmp_str);
    for (u32 i = 0; i < files.n; i++) {
        char path[1200];
        snprintf(path, sizeof path, "%s/%s", dir, files.s[i]);
        FILE *f = fopen(path, "rb");
        if (!f) continue;
        fseek(f, 0, SEEK_END);
        long sz = ftell(f);
        fseek(f, 0, SEEK_SET);
        u8 *buf = malloc(sz > 0 ? (size_t)sz : 1);
        size_t got = fread(buf, 1, sz > 0 ? (size_t)sz : 0, f);
        fclose(f);
        h = sm_hash64(files.s[i], strlen(files.s[i]), h);
        h = sm_hash64(buf, got, h);
        free(buf);
    }
    list_free(&files);
    return h;
}

// --- the archive: ultx runs and a scratch folder --------------------------------------------------------------------------

static FILE *ultx_open(const Build *b, const char *sub, const char *arg, const char *input)
{
    char cmd[4400];
#ifdef _WIN32
    if (input) snprintf(cmd, sizeof cmd, "\"\"%s\" %s \"%s\" \"%s\" < \"%s\" 2>NUL\"", b->ultx, sub, b->arc, arg, input);
    else snprintf(cmd, sizeof cmd, "\"\"%s\" %s \"%s\" \"%s\" 2>NUL\"", b->ultx, sub, b->arc, arg);
#else
    if (input) snprintf(cmd, sizeof cmd, "'%s' %s '%s' '%s' < '%s' 2>/dev/null", b->ultx, sub, b->arc, arg, input);
    else snprintf(cmd, sizeof cmd, "'%s' %s '%s' '%s' 2>/dev/null", b->ultx, sub, b->arc, arg);
#endif
    return popen(cmd, "r");
}

// Every folder holding a file named `name` (ultx find: the archive's own file table), by the label list.
static void find_dirs(Build *b, const char *name, StrList *out)
{
    char h[32];
    snprintf(h, sizeof h, "0x%010llx", (unsigned long long)ult_hash40(name));
    FILE *p = ultx_open(b, "find", h, NULL);
    if (!p) return;
    char line[256];
    while (fgets(line, sizeof line, p)) {
        char *a = strstr(line, "0x"), *q = a ? strstr(a + 2, "0x") : NULL;
        if (!q) continue;
        const char *d = map_get(&b->dirs, strtoull(q, NULL, 16));
        if (d) list_add(out, d);
    }
    pclose(p);
    if (out->n) qsort(out->s, out->n, sizeof *out->s, cmp_str);
}

// Extract these archive paths into the scratch folder in one ultx run (the ones it lacks are skipped silently).
static void extract(Build *b, const StrList *paths)
{
    if (!paths->n) return;
    char req[1200];
    snprintf(req, sizeof req, "%s/.requests", b->tmp);
    FILE *f = fopen(req, "w");
    if (!f) return;
    for (u32 i = 0; i < paths->n; i++) fprintf(f, "%s\n", paths->s[i]);
    fclose(f);
    FILE *p = ultx_open(b, "extract-many", b->tmp, req);
    if (p) {
        char line[1200];
        while (fgets(line, sizeof line, p)) {
            if (strncmp(line, "ok ", 3)) continue;
            char *path = line + 3, *sp = strrchr(path, ' ');
            if (sp) *sp = 0;
            trim(path);
            list_add(&b->extracted, path);
        }
        pclose(p);
    }
    remove(req);
}

static u8 *tread(const Build *b, const char *path, u32 *size)
{
    char full[1400];
    snprintf(full, sizeof full, "%s/%s", b->tmp, path);
    FILE *f = fopen(full, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    u8 *d = malloc(n > 0 ? (size_t)n + 1 : 1);
    if (n < 0 || fread(d, 1, (size_t)n, f) != (size_t)n) {
        free(d);
        fclose(f);
        return NULL;
    }
    fclose(f);
    d[n] = 0;
    *size = (u32)n;
    return d;
}

static int cmp_len_desc(const void *a, const void *b)
{
    size_t x = strlen(*(char *const *)a), y = strlen(*(char *const *)b);
    return x < y ? 1 : x > y ? -1 : 0;
}

// The scratch folder removed: every file extracted, then their folders deepest first.
static void scratch_remove(Build *b)
{
    StrList dirs = { 0 };
    for (u32 i = 0; i < b->extracted.n; i++) {
        char full[1400];
        snprintf(full, sizeof full, "%s/%s", b->tmp, b->extracted.s[i]);
        remove(full);
        for (char *s = strrchr(full, '/'); s && (size_t)(s - full) > strlen(b->tmp); s = strrchr(full, '/')) {
            *s = 0;
            list_add(&dirs, full);
        }
    }
    if (dirs.n) qsort(dirs.s, dirs.n, sizeof *dirs.s, cmp_len_desc);
    for (u32 i = 0; i < dirs.n; i++)
#ifdef _WIN32
        _rmdir(dirs.s[i]);
    _rmdir(b->tmp);
#else
        rmdir(dirs.s[i]);
    rmdir(b->tmp);
#endif
    list_free(&dirs);
}

// The label list: its directories (by hash40 of "<dir>/", the parent hash the archive keeps), the labelled motion folders,
// and the file names of collision and param files.
static bool labels_load(Build *b)
{
    FILE *f = fopen(b->labels, "r");
    if (!f) return false;
    char line[600], key[608];
    while (fgets(line, sizeof line, f)) {
        trim(line);
        size_t n = strlen(line);
        if (!n) continue;
        if (!strchr(line, '/')) {
            if (ends_with(line, ".eff")) list_add(&b->effnames, line);
            if (ends_with(line, ".lvd")) list_add(&b->lvd_names, line);
            else if (ends_with(line, ".stdat")) list_add(&b->stdat_names, line);
            continue;
        }
        if (line[n - 1] == '/') line[--n] = 0;
        snprintf(key, sizeof key, "%s/", line);
        map_put(&b->dirs, ult_hash40(key), line);
        if (strstr(line, "/motion/")) map_put(&b->motion, ult_hash40(line), line);
        if (!strncmp(line, "effect/stage/", 13) && !strchr(line + 13, '/')) list_add(&b->effects, line + 13);
        else if (!strncmp(line, "effect/", 7)) {   // effect/<kind>/<owner>: another package's folder
            const char *k = line + 7, *o = strchr(k, '/');
            if (o && o[1] && !strchr(o + 1, '/') && (!b->fxpkgs.n || strcmp(b->fxpkgs.s[b->fxpkgs.n - 1], k))) list_add(&b->fxpkgs, k);
        }
    }
    fclose(f);
    return b->dirs.n > 0;
}

static bool has_name(const StrList *l, const char *s)
{
    for (u32 i = 0; i < l->n; i++)
        if (!strcmp(l->s[i], s)) return true;
    return false;
}

static u32 mesh_count(const Build *b, const char *dir)
{
    char p[300];
    snprintf(p, sizeof p, "%s/model.numdlb", dir);
    u32 n = 0;
    u8 *d = tread(b, p, &n);
    if (!d) return 0;
    UltModl m;
    char err[96];
    u32 k = 0;
    if (ult_modl_parse(d, n, &m, err, sizeof err)) k = m.n, ult_modl_free(&m);
    free(d);
    return k;
}

static const char *label_of(const Build *b, u64 h, char *buf, size_t n)
{
    const char *s = b->g && b->g->labels ? ult_label(b->g->labels, h) : NULL;
    if (s) return s;
    snprintf(buf, n, "0x%010llx", (unsigned long long)h);
    return buf;
}

// --- the global tables ----------------------------------------------------------------------------------------------------

static bool prc_read(const Build *b, const char *path, UltPrc *out)
{
    u32 n = 0;
    u8 *d = tread(b, path, &n);
    if (!d) return false;
    char err[128];
    bool ok = ult_prc_parse(d, n, out, err, sizeof err);
    free(d);
    return ok;
}

static const char *hstr(const Build *b, const UltParam *p, char *buf, size_t n)
{
    if (!p) return "";
    if (p->type == ULT_P_STR) return p->s ? p->s : "";
    if (p->type != ULT_P_HASH || !p->h) return "";
    return label_of(b, p->h, buf, n);
}

static void load_items(Build *b)
{
    UltPrc p;
    if (!prc_read(b, "ui/param/database/ui_item_db.prc", &p)) return;
    const UltParam *l = ult_prc_getn(&p.root, "db_root");
    if (l && l->type == ULT_P_LIST) {
        b->items = calloc(l->n ? l->n : 1, sizeof *b->items);
        for (u32 i = 0; i < l->n; i++) {
            const UltParam *s = ult_prc_at(l, i);
            char k[64], c[64];
            const char *kind = hstr(b, ult_prc_getn(s, "item_kind"), k, sizeof k), *cat = hstr(b, ult_prc_getn(s, "category"), c, sizeof c);
            const UltParam *nm = ult_prc_getn(s, "name_id");
            if (strncmp(kind, "item_kind_", 10)) continue;
            snprintf(b->items[b->nitems].kind, sizeof b->items[0].kind, "%s", kind + 10);
            snprintf(b->items[b->nitems].category, sizeof b->items[0].category, "%s", cat);
            snprintf(b->items[b->nitems].name, sizeof b->items[0].name, "%s", nm && nm->type == ULT_P_STR && nm->s ? nm->s : kind + 10);
            b->nitems++;
        }
    }
    ult_prc_free(&p);
}

// The spirit battles' floors (ui_spirits_battle_db.prc stage_attr) per stage folder (ui_stage_db.prc stage_place_id).
static void load_floors(Build *b)
{
    UltPrc sdb, bdb;
    if (!prc_read(b, "ui/param/database/ui_stage_db.prc", &sdb)) return;
    if (!prc_read(b, "ui/param/database/ui_spirits_battle_db.prc", &bdb)) {
        ult_prc_free(&sdb);
        return;
    }
    const UltParam *sl = ult_prc_getn(&sdb.root, "db_root"), *bl = ult_prc_getn(&bdb.root, "battle_data_tbl");
    for (u32 i = 0; bl && bl->type == ULT_P_LIST && i < bl->n; i++) {
        const UltParam *s = ult_prc_at(bl, i);
        const UltParam *st = ult_prc_getn(s, "ui_stage_id"), *at = ult_prc_getn(s, "stage_attr");
        if (!st || !at || st->type != ULT_P_HASH || at->type != ULT_P_HASH) continue;
        char ab[48];
        const char *attr = label_of(b, at->h, ab, sizeof ab);
        if (!strstr(attr, "_floor")) continue;
        const char *folder = NULL;
        char fb[48];
        for (u32 k = 0; sl && sl->type == ULT_P_LIST && k < sl->n && !folder; k++) {
            const UltParam *e = ult_prc_at(sl, k), *id = ult_prc_getn(e, "ui_stage_id");
            if (id && id->type == ULT_P_HASH && id->h == st->h) folder = hstr(b, ult_prc_getn(e, "stage_place_id"), fb, sizeof fb);
        }
        if (!folder || !folder[0]) continue;
        if (folder[0] == '_') folder++;   // ("_75m": the place id of the folder 75m)
        u32 j = 0;
        while (j < b->nfloors && (strcmp(b->floors[j].folder, folder) || strcmp(b->floors[j].attr, attr))) j++;
        if (j == b->nfloors) {
            if (b->nfloors == b->cfloors) b->cfloors = b->cfloors ? b->cfloors * 2 : 64, b->floors = realloc(b->floors, sizeof *b->floors * b->cfloors);
            memset(&b->floors[j], 0, sizeof b->floors[j]);
            snprintf(b->floors[j].folder, sizeof b->floors[0].folder, "%s", folder);
            snprintf(b->floors[j].attr, sizeof b->floors[0].attr, "%s", attr);
            b->nfloors++;
        }
        b->floors[j].count++;
    }
    ult_prc_free(&sdb);
    ult_prc_free(&bdb);
}

static void res_add(Build *b, u64 h, const char *table, const char *field, const UltParam *e)
{
    if (!h) return;
    if (b->nres == b->cres) b->cres = b->cres ? b->cres * 2 : 512, b->res = realloc(b->res, sizeof *b->res * b->cres);
    ResRef *r = &b->res[b->nres++];
    memset(r, 0, sizeof *r);
    r->h = h;
    char t[64];
    snprintf(r->table, sizeof r->table, "%s", table);
    snprintf(r->field, sizeof r->field, "%s", field);
    snprintf(r->type, sizeof r->type, "%s", hstr(b, ult_prc_getn(e, "type_sub"), t, sizeof t));
    if (!r->type[0]) snprintf(r->type, sizeof r->type, "%s", hstr(b, ult_prc_getn(e, "type"), t, sizeof t));
    snprintf(r->stage, sizeof r->stage, "%s", hstr(b, ult_prc_getn(e, "stage"), t, sizeof t));
    if (!strcmp(field, "model_resource_name_far")) snprintf(r->far_mesh, sizeof r->far_mesh, "%s", hstr(b, ult_prc_getn(e, "model_resource_name_far_mesh"), t, sizeof t));
    // the same entry's other models: the object's states (a gate and its open gate, a spot's object before and after it is cleared)
    static const char *const kStates[] = { "model_resource_name", "model_resource_name_clear", "obj_model_resource_name", "obj_model_resource_name_clear",
                                           "obj_model_resource_name_reset", "open_model_resource_name", "model_resource_name_far" };
    for (size_t k = 0; k < sizeof kStates / sizeof kStates[0]; k++) {
        const UltParam *v = ult_prc_getn(e, kStates[k]);
        if (!v || v->type != ULT_P_HASH || !v->h || v->h == h) continue;
        char one[120];
        snprintf(one, sizeof one, "%s %s", kStates[k], hstr(b, v, t, sizeof t));
        append(r->states, sizeof r->states, one);
    }
    const UltParam *lo = ult_prc_getn(e, "disp_range_min"), *hi = ult_prc_getn(e, "disp_range_max"), *dr = ult_prc_getn(e, "disp_range");
    if (lo && hi) snprintf(r->extra, sizeof r->extra, "shown from camera distance %g to %g", (double)ult_prc_num(lo), (double)ult_prc_num(hi));
    else if (dr) snprintf(r->extra, sizeof r->extra, "shown within camera distance %g", (double)ult_prc_num(dr));
}

// The adventure map's resource table (param/spirits/campaign/spirits_campaign_resource_param.prc): which model plays which part.
static void load_campaign(Build *b)
{
    UltPrc p;
    if (!prc_read(b, "param/spirits/campaign/spirits_campaign_resource_param.prc", &p)) return;
    static const char *const kTables[] = { "resource_tbl_bg", "resource_tbl_spot", "resource_tbl_ride", "resource_tbl_blind" };
    static const char *const kFields[] = { "model_resource_name",  "model_resource_name_clear", "obj_model_resource_name", "obj_model_resource_name_clear",
                                           "obj_model_resource_name_reset", "open_model_resource_name", "model_resource_name_far" };
    for (size_t t = 0; t < sizeof kTables / sizeof kTables[0]; t++) {
        const UltParam *l = ult_prc_getn(&p.root, kTables[t]);
        for (u32 i = 0; l && l->type == ULT_P_LIST && i < l->n; i++) {
            const UltParam *e = ult_prc_at(l, i);
            for (size_t f = 0; f < sizeof kFields / sizeof kFields[0]; f++) {
                const UltParam *v = ult_prc_getn(e, kFields[f]);
                if (v && v->type == ULT_P_HASH) res_add(b, v->h, kTables[t] + 13, kFields[f], e);
            }
        }
    }
    ult_prc_free(&p);
}

// --- a stage's own data ---------------------------------------------------------------------------------------------------

typedef struct StageData {
    const char *folder;
    const StageName *sn;
    char display[64];
    LvdFile lvd[6];
    u32 nlvd;
    StdatRef *ref;
    u32 nref, cref;
    char stdat[64];
    Loc loc[48];
    u32 nloc;
} StageData;

// Every hash value of the param tree with its key path; a value in a struct also takes the struct's labelled hash values (an entry's
// own name: Smashville's guest table names each guest's model beside its nid "st_animalvillage_guest__<name>") as its context.
static void stdat_walk(StageData *s, const Build *b, const UltParam *p, char *path, size_t plen, const char *ctx)
{
    if ((p->type == ULT_P_HASH && p->h) || (p->type == ULT_P_STR && p->s && p->s[0])) {   // (a name as a hash40, or as text: end.stdat's model_name)
        char lw[128];
        if (p->type == ULT_P_STR) lower(lw, sizeof lw, p->s);
        if (s->nref == s->cref) s->cref = s->cref ? s->cref * 2 : 64, s->ref = realloc(s->ref, sizeof *s->ref * s->cref);
        s->ref[s->nref].h = p->type == ULT_P_HASH ? p->h : ult_hash40(lw);
        snprintf(s->ref[s->nref].path, sizeof s->ref[0].path, "%s%s%s%s", path, ctx[0] ? " {" : "", ctx, ctx[0] ? "}" : "");
        s->nref++;
        return;
    }
    if (p->type != ULT_P_LIST && p->type != ULT_P_STRUCT) return;
    char own[48] = "";
    for (u32 i = 0; p->type == ULT_P_STRUCT && i < p->n && !own[0]; i++) {
        const char *l = p->kid[i].type == ULT_P_HASH && p->kid[i].h && b->g && b->g->labels ? ult_label(b->g->labels, p->kid[i].h) : NULL;
        if (l && strchr(l, '_')) snprintf(own, sizeof own, "%s", l);
    }
    size_t at = strlen(path);
    for (u32 i = 0; i < p->n; i++) {
        char kb[40];
        if (p->type == ULT_P_STRUCT) snprintf(path + at, plen - at, "%s%s", at ? "." : "", label_of(b, p->key[i], kb, sizeof kb));
        else snprintf(path + at, plen - at, "[%u]", (unsigned)i);
        stdat_walk(s, b, &p->kid[i], path, plen, own[0] ? own : ctx);
        path[at] = 0;
    }
}

static void stage_data_load(Build *b, StageData *s, const char *folder)
{
    memset(s, 0, sizeof *s);
    s->folder = folder;
    s->sn = stage_name(b, folder);
    snprintf(s->display, sizeof s->display, "%s", s->sn ? s->sn->name : folder);
    // collision: every lvd of the folder's forms the scratch folder got
    char pre[96];
    snprintf(pre, sizeof pre, "stage/%s/", folder);
    for (u32 i = 0; i < b->extracted.n && s->nlvd < 6; i++) {
        const char *x = b->extracted.s[i];
        if (strncmp(x, pre, strlen(pre)) || !ends_with(x, ".lvd")) continue;
        LvdFile *l = &s->lvd[s->nlvd];
        snprintf(l->path, sizeof l->path, "%s", x);
        if ((l->d = tread(b, x, &l->n))) s->nlvd++;
    }
    // the param file
    char path[200];
    snprintf(path, sizeof path, "stage/%s/normal/param/%s.stdat", folder, folder);
    UltPrc p;
    if (prc_read(b, path, &p)) {
        snprintf(s->stdat, sizeof s->stdat, "%s.stdat", folder);
        char kp[256] = "";
        stdat_walk(s, b, &p.root, kp, sizeof kp, "");
        ult_prc_free(&p);
    }
    // the effect locators
    snprintf(path, sizeof path, "stage/%s/normal/effect/effect_locator.xmb", folder);
    u32 n = 0;
    u8 *d = tread(b, path, &n);
    UltXmb x;
    if (d && ult_xmb_parse(d, n, &x)) {
        for (u32 i = 0; i < x.nentry && s->nloc < 48; i++) {
            const char *en = ult_xmb_get(&x, i, "effect_name");
            if (!en) continue;
            Loc *l = &s->loc[s->nloc++];
            const char *v;
            snprintf(l->effect, sizeof l->effect, "%s", en);
            snprintf(l->id, sizeof l->id, "%s", (v = ult_xmb_get(&x, i, "id")) ? v : "");
            snprintf(l->model, sizeof l->model, "%s", (v = ult_xmb_get(&x, i, "model")) ? v : "");
            snprintf(l->joint, sizeof l->joint, "%s", (v = ult_xmb_get(&x, i, "joint")) ? v : "");
            snprintf(l->type, sizeof l->type, "%s", (v = ult_xmb_get(&x, i, "type")) ? v : "");
        }
        ult_xmb_free(&x);
    } else free(d);
}

static void stage_data_free(StageData *s)
{
    for (u32 i = 0; i < s->nlvd; i++) free(s->lvd[i].d);
    free(s->ref);
    memset(s, 0, sizeof *s);
}

// The lvd objects whose dynamic name is this set (claim ult.stage.dynamic-collision; ult_stage.h's Base: a 56-byte name {u8 1, char[56]} then
// the 64-byte dynamic name {u8 1, char[64]}): each object's name, and the instance a "<set>__<Instance>__" dynamic name picks.
typedef struct LvdBind { char lvd[64], object[57], inst[48]; } LvdBind;
static u32 lvd_binds(const StageData *s, const char *form, const char *set, LvdBind *out, u32 max)
{
    u32 n = 0;
    const size_t sl = strlen(set);
    char fpre[64];
    snprintf(fpre, sizeof fpre, "stage/%s/%s/", s->folder, form);
    for (u32 f = 0; f < s->nlvd; f++) {
        const LvdFile *l = &s->lvd[f];
        if (strncmp(l->path, fpre, strlen(fpre))) continue;
        for (u32 at = 58; at + sl + 1 < l->n && n < max; at++) {
            if (l->d[at - 1] != 1 || l->d[at - 58] != 1) continue;
            u32 k = 0;
            while (k < sl && tolower(l->d[at + k]) == set[k]) k++;
            if (k < sl) continue;
            const u8 *t = l->d + at + sl;
            if (*t && strncmp((const char *)t, "__", 2)) continue;
            LvdBind *bd = &out[n];
            memset(bd, 0, sizeof *bd);
            const char *slash = strrchr(l->path, '/');
            snprintf(bd->lvd, sizeof bd->lvd, "%s", slash ? slash + 1 : l->path);
            memcpy(bd->object, l->d + at - 57, 56);
            bd->object[56] = 0;
            bool text = strlen(bd->object) >= 3;   // (a real object name: printable text; anything else is a chance match)
            for (const char *c = bd->object; *c && text; c++) text = *c > ' ' && *c < 127;
            if (!text) continue;
            if (*t) {   // "__<Instance>__"
                const char *e = strstr((const char *)t + 2, "__");
                size_t il = e ? (size_t)(e - (const char *)t - 2) : strlen((const char *)t + 2);
                snprintf(bd->inst, sizeof bd->inst, "%.*s", (int)(il < sizeof bd->inst - 1 ? il : sizeof bd->inst - 1), (const char *)t + 2);
            }
            bool dup = false;
            for (u32 q = 0; q < n; q++) dup |= !strcmp(out[q].object, bd->object) && !strcmp(out[q].inst, bd->inst);
            if (!dup && bd->object[0]) n++;
        }
    }
    return n;
}

// A param key path's meaning for the role (the stage's code reads the set through that key): the category it implies, or NULL. The
// path's context (" {<the entry's name>}") counts unless it is the set's own name.
static const char *stdat_cat(const char *path, const char *set)
{
    char p[192];
    lower(p, sizeof p, path);
    char *ctx = strstr(p, " {");
    if (ctx && !strncmp(ctx + 2, set, strlen(set)) && ctx[2 + strlen(set)] == '}') *ctx = 0;
    if (strstr(p, "landscape") || strstr(p, "background") || strstr(p, "bg_")) return "backdrop";
    if (strstr(p, "gimmick") || strstr(p, "damage") || strstr(p, "hazard")) return "hazard";
    if (strstr(p, "guest") || strstr(p, "visitor") || strstr(p, "audience")) return "moving";
    if (strstr(p, "floor") || strstr(p, "lift") || strstr(p, "platform") || strstr(p, "ashiba")) return "platform";
    if (strstr(p, "sky")) return "sky";
    return NULL;
}

// --- the role of a set from its name and data (inferred) ------------------------------------------------------------------

static bool tok_has(const char *set, const char *const *keys, size_t nk, bool sub)
{
    char s[128];
    lower(s, sizeof s, set);
    for (char *t = s; *t;) {   // each '_'-separated token
        char *u = strchr(t, '_');
        if (u) *u = 0;
        for (size_t k = 0; k < nk; k++)
            if (sub ? strstr(t, keys[k]) != NULL : !strcmp(t, keys[k])) return true;
        if (!u) break;
        t = u + 1;
    }
    return false;
}

// cat ("" none), a short role name and why.
static void infer_set(const char *set, bool battle, bool clip, const char **cat, char *rname, size_t rn, char *why, size_t wn)
{
    *cat = "";
    rname[0] = why[0] = 0;
#define K(...) (const char *const[]){ __VA_ARGS__ }, sizeof((const char *const[]){ __VA_ARGS__ }) / sizeof(const char *)
    if (!strncmp(set, "transition", 10) && strstr(set, "temporary")) {
        *cat = "unused", snprintf(rname, rn, "transition placeholder");
        snprintf(why, wn, "the name every stage folder carries (transition_temporary): no clip, nothing in the stage's data names it");
    } else if (tok_has(set, K("shadow", "kage"), true)) {
        *cat = "shadow", snprintf(rname, rn, "shadow"), snprintf(why, wn, "name: shadow");
    } else if (tok_has(set, K("effect", "effects", "eff"), false)) {
        *cat = "effect", snprintf(rname, rn, "effect meshes"), snprintf(why, wn, "name: effect");
    } else if (tok_has(set, K("sky", "skydome", "skybox", "sora", "star", "stars", "space", "cosmos"), false) || !strncmp(set, "sky", 3)) {
        *cat = "sky", snprintf(rname, rn, "sky"), snprintf(why, wn, "name: sky");
    } else if (tok_has(set, K("light", "hikari", "glow", "lamp"), true)) {
        *cat = "light", snprintf(rname, rn, "light / glow"), snprintf(why, wn, "name: light (hikari)");
    } else if (tok_has(set, K("bg", "background", "far", "landscape", "distant", "back", "farbg", "mountain", "mountains", "town", "city", "sea", "ocean"),
                       false)) {
        *cat = "backdrop", snprintf(rname, rn, "backdrop"), snprintf(why, wn, "name: bg / far / landscape");
    } else if (tok_has(set, K("ashiba", "lift", "floating", "plate", "floatingfloor", "float", "footing", "platform", "scaffold"), true)) {
        *cat = "platform", snprintf(rname, rn, "platform"), snprintf(why, wn, "name: ashiba (foothold) / floating / plate / lift");
    } else if (tok_has(set, K("decoration", "decorations", "deco", "flag", "plant", "plants", "grass", "tree", "trees"), false)) {
        *cat = "prop", snprintf(rname, rn, "decoration"), snprintf(why, wn, "name: decoration / plant / flag");
    } else if (tok_has(set, K("main", "mainstage", "ground", "ring", "stage", "base", "floor"), false)) {
        *cat = "geometry", snprintf(rname, rn, battle ? "battle form stage" : "main stage");
        snprintf(why, wn, battle ? "name: ring / main (the battle form's ring is its main stage: claim ult.stage.bf-models)" : "name: main / ground / stage");
    } else if (tok_has(set, K("gimmick"), true)) {
        *cat = "hazard", snprintf(rname, rn, "stage gimmick"), snprintf(why, wn, "name: gimmick (the game's word for a stage hazard)");
    } else if (tok_has(set, K("guest", "audience", "crowd", "people", "car", "taxi", "bus", "train", "ship", "bird", "birds", "plane", "boat"), false)) {
        *cat = clip ? "moving" : "prop", snprintf(rname, rn, clip ? "moving object" : "prop");
        snprintf(why, wn, "name: a vehicle, a creature or people%s", clip ? ", with a clip" : "");
    } else if (!strncmp(set, "ch_", 3)) {
        *cat = clip ? "moving" : "prop", snprintf(rname, rn, "cameo character");
        snprintf(why, wn, "ch_ prefix (character): a cameo%s", clip ? " with a clip" : "");
    } else if ((!strncmp(set, "dyr_", 4) || !strncmp(set, "dys_", 4) || !strncmp(set, "dye_", 4)) && clip) {
        *cat = "moving", snprintf(rname, rn, "animated object");
        snprintf(why, wn, "dyr_ / dys_ prefix (the game's dynamic sets: 93%% of them have a clip) and a clip of its own");
    } else if (!strncmp(set, "stc_", 4)) {
        snprintf(why, wn, "stc_ prefix: a static set (84%% of them have no clip); what it is not yet read");
    }
#undef K
}

// The set's own render description (<set>/model.xmb: named fields the game reads per set), the fields that say where it sits.
typedef struct SetXmb { bool ok; s32 caster, draw_range, trans, poison, ink; } SetXmb;
static SetXmb set_xmb(const Build *b, const char *dir)
{
    SetXmb r = { false, -1, -1, -1, -1, -1 };
    char p[300];
    snprintf(p, sizeof p, "%s/model.xmb", dir);
    u32 n = 0;
    u8 *d = tread(b, p, &n);
    UltXmb x;
    if (!d || !ult_xmb_parse(d, n, &x)) {
        free(d);
        return r;
    }
    r.ok = true;
    for (u32 i = 0; i < x.nentry; i++) {
        const char *nm = x.entry[i].name, *v = ult_xmb_get(&x, i, "number");
        if (!nm) continue;
        if (!strcmp(nm, "shadow") && (v = ult_xmb_get(&x, i, "caster"))) r.caster = atoi(v);
        else if (v && !strcmp(nm, "draw_range")) r.draw_range = atoi(v);
        else if (v && !strcmp(nm, "stage_transition_type")) r.trans = atoi(v);
        else if (v && !strcmp(nm, "poison")) r.poison = atoi(v);
        else if (v && !strcmp(nm, "stage_ink_type")) r.ink = atoi(v);
    }
    ult_xmb_free(&x);
    return r;
}

// What the set's model.xmb says of its place, for a set nothing else roles (the values' meaning: research/assets.md "Ultimate", checked
// against the sets the collision and the role files role): a far draw range or a Stage Morph background with no floor overlay is a
// backdrop; a Stage Morph stage part with the floor overlay is part of the playing field.
static void xmb_role(const SetXmb *x, bool clip, const char **cat, char *rname, size_t rn, char *why, size_t wn)
{
    if (!x->ok) return;
    if (x->poison == 0 && (x->draw_range >= 1 || x->trans == 2)) {   // (not "sky": Big Blue's battle form races its cars at draw_range 2)
        *cat = "backdrop";
        snprintf(rname, rn, clip ? "backdrop (animated)" : "backdrop");
        snprintf(why, wn, "model.xmb: draw_range %d, stage_transition_type %d, poison 0 (no spirit floor overlay): a far layer", (int)x->draw_range, (int)x->trans);
    } else if (x->poison == 1 && x->trans == 1) {
        *cat = "geometry", snprintf(rname, rn, "playing field part");
        snprintf(why, wn, "model.xmb: stage_transition_type 1 (the stage part in a Stage Morph) and poison 1 (takes the spirit floor overlay)");
    }
}

// --- stages ---------------------------------------------------------------------------------------------------------------

static void group_of(char *out, size_t n, const StageData *s, const char *form, const char *grp)
{
    const char *kind = s->sn ? s->sn->kind : "versus";
    const char *top = !strcmp(kind, "mode") ? "Mode stages" : !strcmp(kind, "wol") ? "World of Light/Boss and Spirits stages" : "Stages";
    if (!strcmp(form, "normal")) snprintf(out, n, "%s/%s/%s", top, s->display, grp);
    else snprintf(out, n, "%s/%s/%s form/%s", top, s->display, form, grp);
}

static void set_node(char *node, size_t n, const char *kind, const char *name, const char *tail)
{
    snprintf(node, n, "%s/%s%s%s", kind, name, tail && tail[0] ? "/" : "", tail ? tail : "");
}


#define ASSET_NOTE_U 320   // (UltAsset.note)

// An id that fits asset.h's ASSET_ID_MAX: a node too long for it keeps its kind and takes the hash40 of the rest (still a fact of the data).
static void fit_node(const char *source, char *node, size_t n)
{
    if (strlen("ultimate:") + strlen(source) + 1 + strlen(node) < 127) return;
    const char *slash = strchr(node, '/');
    char kind[32];
    snprintf(kind, sizeof kind, "%.*s", slash ? (int)(slash - node) : 0, node);
    const u64 h = ult_hash40(slash ? slash + 1 : node);
    snprintf(node, n, "%s/0x%010llx", kind[0] ? kind : "h", (unsigned long long)h);
}

static void fill_common(UltAsset *e, const char *source, const char *node, const char *dir)
{
    snprintf(e->source, sizeof e->source, "%s", source);
    snprintf(e->node, sizeof e->node, "%s", node);
    fit_node(e->source, e->node, sizeof e->node);
    snprintf(e->dir, sizeof e->dir, "%s", dir);
}

static void set_role(UltAsset *e, const char *cat, const char *base, const char *display_name)
{
    const char *role;
    const char *grp = cat_group(cat, &role);
    snprintf(e->role, sizeof e->role, "%s", role);
    snprintf(e->group, sizeof e->group, "%s/%s", base, grp);
    snprintf(e->name, sizeof e->name, "%s", display_name);
}

// One model set of a stage form: its role (role file, collision, param, name: in that order), what joins it (its clip, the effects placed on
// it, the collision that follows it, the param keys that name it), and its pieces (the platforms it carries, one per collision instance).
static void index_set(Build *b, StageData *s, const char *form, const char *set, const char *dir)
{
    const bool battle = strcmp(form, "normal") != 0;
    char mdir[200], cpath[200] = "";
    snprintf(mdir, sizeof mdir, "stage/%s/%s/motion/%s", s->folder, form, set);
    const bool clip = map_get(&b->motion, ult_hash40(mdir)) != NULL;
    if (clip) snprintf(cpath, sizeof cpath, "%s/%s_00.nuanmb", mdir, set);
    char lset[128];
    lower(lset, sizeof lset, set);
    LvdBind bind[16];
    const u32 nb = lvd_binds(s, form, lset, bind, 16);
    u32 ninst = 0, ncol = 0;
    const LvdBind *col = NULL;
    for (u32 k = 0; k < nb; k++) {
        if (bind[k].inst[0]) ninst++;
        else if (!strncmp(bind[k].object, "COL_", 4)) ncol++, col = col ? col : &bind[k];
    }
    // the param keys that name it
    const u64 h = ult_hash40(lset);
    const char *scat = NULL;
    char sref[192] = "", sall[200] = "";
    for (u32 r = 0; r < s->nref; r++) {
        if (s->ref[r].h != h) continue;
        if (!sref[0]) snprintf(sref, sizeof sref, "%s %s", s->stdat, s->ref[r].path);
        const char *c = stdat_cat(s->ref[r].path, lset);
        if (c && !scat) scat = c, snprintf(sref, sizeof sref, "%s %s", s->stdat, s->ref[r].path);
        append(sall, sizeof sall, s->ref[r].path);
    }
    char note[ASSET_NOTE_U] = "", t[256];
    // the effects placed on it
    for (u32 l = 0; l < s->nloc; l++) {
        char lm[64];
        lower(lm, sizeof lm, s->loc[l].model);
        if (strcmp(lm, lset)) continue;
        snprintf(t, sizeof t, "plays effect %s at locator %s%s%s", s->loc[l].effect, s->loc[l].id, s->loc[l].joint[0] ? " on joint " : "", s->loc[l].joint);
        append(note, sizeof note, t);
    }
    // the lvd objects that aren't its evidence
    for (u32 k = 0; k < nb; k++)
        if (!bind[k].inst[0] && strncmp(bind[k].object, "COL_", 4)) {
            snprintf(t, sizeof t, "%s: %s follows it", bind[k].lvd, bind[k].object);
            append(note, sizeof note, t);
        }
    const char *cat = "";
    char rname[96] = "", ref[192] = "", why[200] = "";
    u8 ev = UASSET_EV_UNKNOWN;
    char key[200];
    snprintf(key, sizeof key, "set %s/%s %s", s->folder, form, set);
    const RoleLine *rl = role_find(b, key);
    const SetXmb xmb = set_xmb(b, dir);
    if (rl) {
        cat = rl->cat, ev = ev_of(rl->ev);
        snprintf(rname, sizeof rname, "%s", rl->name), snprintf(ref, sizeof ref, "%s", rl->ref), snprintf(why, sizeof why, "%s", rl->note);
    } else if (ncol) {
        cat = "platform", ev = UASSET_EV_TRACED;
        snprintf(rname, sizeof rname, clip ? "moving platform" : "platform (collision bound to it)");
        snprintf(ref, sizeof ref, "%s: collision %s follows it", col->lvd, col->object);
        if (ncol > 1) snprintf(why, sizeof why, "%u collisions follow it", ncol);
    } else if (ninst) {
        cat = "moving", ev = UASSET_EV_TRACED;
        snprintf(rname, sizeof rname, "carrier of %u platforms", ninst);
        for (u32 k = 0; k < nb; k++)
            if (bind[k].inst[0]) {
                snprintf(ref, sizeof ref, "%s: %s follows %s__%s__", bind[k].lvd, bind[k].object, set, bind[k].inst);
                break;
            }
        snprintf(why, sizeof why, "the collision follows bones of it, one per platform (its pieces)");
    } else if (scat) {
        cat = scat, ev = UASSET_EV_TRACED;
        const char *key0 = sref + strlen(s->stdat) + 1;   // the param list that names it ("landscape_dark_models")
        const size_t kl = strcspn(key0, "[. {");
        snprintf(rname, sizeof rname, "%s, %.*s", scat, (int)(kl < 60 ? kl : 60), key0);
        snprintf(ref, sizeof ref, "%s", sref);
    } else {
        infer_set(set, battle, clip, &cat, rname, sizeof rname, why, sizeof why);
        if (!cat[0]) {
            char w2[200] = "";
            xmb_role(&xmb, clip, &cat, rname, sizeof rname, w2, sizeof w2);
            if (cat[0]) snprintf(why, sizeof why, "%s", w2);
        }
        ev = cat[0] ? UASSET_EV_INFERRED : UASSET_EV_UNKNOWN;
        snprintf(ref, sizeof ref, "%s", cat[0] ? "inferred from the set's name and data (note)" : "");
    }
    if (xmb.ok) {
        snprintf(t, sizeof t, "model.xmb: draw_range %d, stage_transition_type %d, poison %d%s", (int)xmb.draw_range, (int)xmb.trans, (int)xmb.poison,
                 xmb.caster == 1 ? ", casts shadow" : "");
        append(note, sizeof note, t);
    }
    if (sall[0] && strncmp(ref, s->stdat, strlen(s->stdat))) {
        snprintf(t, sizeof t, "the stage's param names it (%s %.150s)", s->stdat, sall);
        append(note, sizeof note, t);
    }
    if (clip) {
        snprintf(t, sizeof t, "clip motion/%s/%s_00.nuanmb", set, set);
        append(note, sizeof note, t);
    }
    char full[ASSET_NOTE_U * 2];
    snprintf(full, sizeof full, "%s%s%s", why, why[0] && note[0] ? "; " : "", note);
    char source[64], node[160], base[160], name[96];
    snprintf(source, sizeof source, "stage/%s/%s", s->folder, form);
    group_of(base, sizeof base, s, form, "");
    base[strlen(base) - 1] = 0;
    UltAsset *e = push(b);
    e->type = UASSET_SET, e->kind = clip ? UASSET_KIND_ANIMATED : UASSET_KIND_MODEL, e->evidence = ev;
    set_node(node, sizeof node, "model", set, NULL);
    fill_common(e, source, node, dir);
    snprintf(e->clip, sizeof e->clip, "%s", cpath);
    e->nclips = clip ? 1 : 0;
    e->nmesh = mesh_count(b, dir);
    if (rname[0]) snprintf(name, sizeof name, "%.40s (%.50s)", rname, set);
    else snprintf(name, sizeof name, "%s", set);
    set_role(e, cat, base, name);
    snprintf(e->ref, sizeof e->ref, "%s", ref);
    snprintf(e->note, sizeof e->note, "%s", full);
    // its pieces: one per collision instance (the platform the collision follows is that bone's subtree)
    for (u32 k = 0; k < nb; k++) {
        if (!bind[k].inst[0]) continue;
        bool dup = false;
        for (u32 q = 0; q < k; q++) dup |= !strcmp(bind[q].inst, bind[k].inst);
        if (dup) continue;
        UltAsset *pc = push(b);
        pc->type = UASSET_PIECE, pc->piece = UASSET_PIECE_INST, pc->kind = clip ? UASSET_KIND_ANIMATED : UASSET_KIND_MODEL, pc->evidence = UASSET_EV_TRACED;
        char tail[80];
        snprintf(tail, sizeof tail, "inst/%s", bind[k].inst);
        set_node(node, sizeof node, "model", set, tail);
        fill_common(pc, source, node, dir);
        snprintf(pc->sub, sizeof pc->sub, "%s", bind[k].inst);
        snprintf(pc->clip, sizeof pc->clip, "%s", cpath);
        pc->nclips = clip ? 1 : 0;
        snprintf(name, sizeof name, "platform %.30s (%.50s)", bind[k].inst, set);
        set_role(pc, "platform", base, name);
        snprintf(pc->ref, sizeof pc->ref, "%s: %s follows %s__%s__", bind[k].lvd, bind[k].object, set, bind[k].inst);
        snprintf(pc->note, sizeof pc->note, "one of the platforms %s carries: the subtree of its bone %s, which the collision follows (ult_stage_dyn.c)%s", set,
                 bind[k].inst, clip ? "; moves with the set's clip" : "");
    }
}

// A spirit battle floor (stage/<folder>/<form>/spirits_floor_model/<kind>): the floor ui_spirits_battle_db.prc's stage_attr lays on the stage.
static void index_floor(Build *b, StageData *s, const char *form, const char *kind, const char *dir)
{
    static const char *const kAttr[][3] = { { "damage", "damage_floor", "Damage floor (lava)" }, { "lightning", "elec_floor", "Electrified floor" },
                                            { "adhesion", "gum_floor", "Sticky floor" },        { "ice", "ice_floor", "Ice floor" },
                                            { "poison", "poison_floor", "Poison floor" },       { "sleep", "sleep_floor", "Sleep floor" } };
    const char *attr = NULL, *disp = kind;
    for (size_t i = 0; i < sizeof kAttr / sizeof kAttr[0]; i++)
        if (!strcmp(kind, kAttr[i][0])) attr = kAttr[i][1], disp = kAttr[i][2];
    u32 count = 0;
    for (u32 i = 0; attr && i < b->nfloors; i++)
        if (!strcmp(b->floors[i].folder, s->folder) && !strcmp(b->floors[i].attr, attr)) count += b->floors[i].count;
    UltAsset *e = push(b);
    e->type = UASSET_SET, e->kind = UASSET_KIND_MODEL;
    e->evidence = attr ? UASSET_EV_INFERRED : UASSET_EV_UNKNOWN;
    char source[64], node[160];
    snprintf(source, sizeof source, "stage/%s/%s", s->folder, form);
    set_node(node, sizeof node, "spirits_floor_model", kind, NULL);
    fill_common(e, source, node, dir);
    e->nmesh = mesh_count(b, dir);
    snprintf(e->role, sizeof e->role, "floor");
    snprintf(e->group, sizeof e->group, "World of Light/Spirit battle floors/%s", disp);
    snprintf(e->name, sizeof e->name, "%s%s%s", s->display, strcmp(form, "normal") ? ", " : "", strcmp(form, "normal") ? form : "");
    if (attr) {
        snprintf(e->ref, sizeof e->ref, "ui_spirits_battle_db.prc stage_attr %s (the folder name %s to the attr is ours)", attr, kind);
        snprintf(e->note, sizeof e->note, "the floor a spirit battle with stage_attr %s lays over this stage; %u spirit battle%s on the stage ask%s for it", attr,
                 count, count == 1 ? "" : "s", count == 1 ? "s" : "");
    } else snprintf(e->note, sizeof e->note, "a spirit battle floor kind no stage_attr name matches");
}

static void index_stage(Build *b, const char *folder)
{
    StageData s;
    stage_data_load(b, &s, folder);
    char pre[96];
    snprintf(pre, sizeof pre, "stage/%s/", folder);
    const size_t pl = strlen(pre);
    for (u32 i = 0; i < b->models.n; i++) {
        const char *d = b->models.s[i];
        if (strncmp(d, pre, pl)) continue;
        char form[32], kind[48], name[128];
        if (sscanf(d + pl, "%31[^/]/%47[^/]/%127s", form, kind, name) != 3 || strchr(name, '/')) continue;
        if (!strcmp(kind, "model")) index_set(b, &s, form, name, d);
        else if (!strcmp(kind, "spirits_floor_model")) index_floor(b, &s, form, name, d);
    }
    stage_data_free(&s);
}

// --- World of Light: the adventure map --------------------------------------------------------------------------------------

static void map_display(const char *stage, char *out, size_t n)
{
    static const char *const kSub[][2] = { { "001", "pipe" },       { "002", "woods" },      { "003", "koopa" },       { "004", "temple a" },
                                           { "005", "temple b" },   { "006", "base" },       { "007", "power plant" }, { "008", "log house" },
                                           { "009", "big bottle" }, { "010", "star" },       { "011", "magma base" },  { "012", "world tour" },
                                           { "013", "dark marx" },  { "014", "dark ganon" }, { "015", "dark dracula" } };
    if (!strcmp(stage, "stage_main_light")) snprintf(out, n, "Light realm");
    else if (!strcmp(stage, "stage_main_dark")) snprintf(out, n, "Dark realm");
    else if (!strncmp(stage, "stage_main_", 11)) snprintf(out, n, "Main map (%s)", stage + 11);
    else if (!strncmp(stage, "stage_sub_", 10)) {
        const char *nm = "";
        for (size_t i = 0; i < sizeof kSub / sizeof kSub[0]; i++)
            if (!strncmp(stage + 10, kSub[i][0], 3)) nm = kSub[i][1];
        snprintf(out, n, "Sub-area %.3s%s%s%s", stage + 10, nm[0] ? " (" : "", nm, nm[0] ? ")" : "");   // (the names: the map param files' own)
    } else snprintf(out, n, "%s", stage[0] ? stage : "every map");
}

static void index_campaign(Build *b)
{
    static const char *pre = "campaign/campaignmap/normal/model/";
    const size_t pl = strlen(pre);
    for (u32 i = 0; i < b->models.n; i++) {
        const char *d = b->models.s[i];
        if (strncmp(d, pre, pl) || strchr(d + pl, '/')) continue;
        const char *x = d + pl;
        char mdir[200], cpath[200] = "";
        snprintf(mdir, sizeof mdir, "campaign/campaignmap/normal/motion/%s", x);
        const bool clip = map_get(&b->motion, ult_hash40(mdir)) != NULL;
        if (clip) snprintf(cpath, sizeof cpath, "%s/%s_00.nuanmb", mdir, x);
        const u64 h = ult_hash40(x);
        const ResRef *r = NULL;
        u32 nrefs = 0;
        for (u32 k = 0; k < b->nres; k++)
            if (b->res[k].h == h) r = r ? r : &b->res[k], nrefs++;
        const u32 at = b->c->n;
        UltAsset *e = push(b);
        e->type = UASSET_SET, e->kind = clip ? UASSET_KIND_ANIMATED : UASSET_KIND_MODEL;
        char node[160], md[80];
        set_node(node, sizeof node, "model", x, NULL);
        fill_common(e, "campaign/campaignmap/normal", node, d);
        snprintf(e->clip, sizeof e->clip, "%s", cpath);
        e->nclips = clip ? 1 : 0;
        e->nmesh = mesh_count(b, d);
        snprintf(e->name, sizeof e->name, "%s", x);
        const char *cname = clip ? cpath + strlen(mdir) + 1 : "";
        if (r) {
            e->evidence = UASSET_EV_TRACED;
            map_display(r->stage, md, sizeof md);
            const char *role = "";
            if (!strcmp(r->table, "bg")) role = "backdrop", snprintf(e->group, sizeof e->group, "World of Light/Map/%s/backdrops", md);
            else if (!strcmp(r->table, "blind")) role = "fog", snprintf(e->group, sizeof e->group, "World of Light/Map/%s/fog of war", md);
            else if (!strcmp(r->table, "ride")) role = "ride", snprintf(e->group, sizeof e->group, "World of Light/Map/rides");
            else {   // a spot's object, grouped by the spot's kind (spot_<kind>_type_<what>: the table's own type names)
                static const char *const kSpot[][3] = { { "spot_barrier_", "barriers (gates, bridges, hidden areas)", "barrier" },
                                                        { "spot_switch_", "switches", "switch" },
                                                        { "spot_space_", "places (food, shops, dojos, searches)", "place" },
                                                        { "spot_obj_", "map objects", "map object" },
                                                        { "spot_map_", "ways to other maps", "map link" },
                                                        { "spot_teleport_", "teleporters", "teleporter" } };
                const char *g = "spot markers (fighters, spirits, items)";
                role = "spot marker";
                for (size_t q = 0; q < sizeof kSpot / sizeof kSpot[0]; q++)
                    if (!strncmp(r->type, kSpot[q][0], strlen(kSpot[q][0]))) g = kSpot[q][1], role = kSpot[q][2];
                snprintf(e->group, sizeof e->group, "World of Light/Map/%s", g);
                const char *what = strstr(r->type, "_type_");
                snprintf(e->name, sizeof e->name, "%.50s (%.40s)", x, what ? what + 6 : r->type);
            }
            snprintf(e->role, sizeof e->role, "%s", role);
            snprintf(e->ref, sizeof e->ref, "spirits_campaign_resource_param.prc resource_tbl_%s.%s%s%s", r->table, r->field, r->type[0] ? " " : "", r->type);
            snprintf(e->note, sizeof e->note, "%s%s%u entr%s of the map's resource table name it%s%s%s%.160s", r->extra, r->extra[0] ? "; " : "", nrefs,
                     nrefs == 1 ? "y" : "ies", clip ? "; clip " : "", cname, r->states[0] ? "; the entry's other states: " : "", r->states);
            // the far fog model's meshes, one per area the fog covers (model_resource_name_far_mesh)
            for (u32 k = 0; k < b->nres; k++) {
                const ResRef *q = &b->res[k];
                if (q->h != h || !q->far_mesh[0]) continue;
                bool dup = false;
                for (u32 j = 0; j < k; j++) dup |= b->res[j].h == h && !strcmp(b->res[j].far_mesh, q->far_mesh);
                if (dup) continue;
                UltAsset *pc = push(b);
                const UltAsset *pe = &b->c->e[at];
                pc->type = UASSET_PIECE, pc->piece = UASSET_PIECE_MESH, pc->kind = pe->kind, pc->evidence = UASSET_EV_TRACED;
                char tail[96];
                snprintf(tail, sizeof tail, "mesh/%s", q->far_mesh);
                set_node(node, sizeof node, "model", x, tail);
                fill_common(pc, "campaign/campaignmap/normal", node, d);
                snprintf(pc->sub, sizeof pc->sub, "%s", q->far_mesh);
                snprintf(pc->role, sizeof pc->role, "fog");
                snprintf(pc->group, sizeof pc->group, "%s", pe->group);
                snprintf(pc->name, sizeof pc->name, "%s (far)", q->far_mesh);
                snprintf(pc->ref, sizeof pc->ref, "spirits_campaign_resource_param.prc resource_tbl_blind.model_resource_name_far_mesh");
                snprintf(pc->note, sizeof pc->note, "the far view of one fog-of-war area: this mesh of %s, drawn while the area is still covered", x);
            }
        } else {
            static const char *const kPre[][3] = { { "gimmick_", "gimmicks (not in the resource table)", "map gimmick" },
                                                   { "point_", "spot markers", "spot marker" },
                                                   { "map_", "map transitions", "map transition" },
                                                   { "movement_", "rides", "ride" },
                                                   { "bg_", "backdrops (not in the resource table)", "backdrop" },
                                                   { "blind_", "fog of war (not in the resource table)", "fog" },
                                                   { "build_", "buildings", "building" },
                                                   { "teleport_", "teleporters", "teleporter" },
                                                   { "fighter_", "the player's marker", "marker" },
                                                   { "npc_", "the player's marker", "marker" } };
            const char *g = NULL, *ro = "";
            for (size_t k = 0; k < sizeof kPre / sizeof kPre[0] && !g; k++)
                if (!strncmp(x, kPre[k][0], strlen(kPre[k][0]))) g = kPre[k][1], ro = kPre[k][2];
            e->evidence = g ? UASSET_EV_INFERRED : UASSET_EV_UNKNOWN;
            snprintf(e->role, sizeof e->role, "%s", ro);
            snprintf(e->group, sizeof e->group, "World of Light/Map/%s", g ? g : "not yet understood");
            snprintf(e->ref, sizeof e->ref, "%s", g ? "inferred from the model's name (note)" : "");
            snprintf(e->note, sizeof e->note, "%s%s%s", g ? "name prefix; the map's resource table doesn't name it (the map params' spots may)" : "", clip ? "; clip " : "",
                     cname);
        }
    }
}

// --- items, assists, Pokemon, bosses, enemies -------------------------------------------------------------------------------

// An item's, Assist Trophy's, Pokemon's, boss's or enemy's model folder (<top>/<name>/model/<part>/<col>) -> its motion folder
// (<top>/<name>/motion/<part>/c00, where motion_list.bin lists its motions), "" when the label list has none.
static void motion_dir_of(const Build *b, const char *model_dir, char *out, size_t n)
{
    char top[24], name[64], part[64], col[16];
    out[0] = 0;
    if (sscanf(model_dir, "%23[^/]/%63[^/]/model/%63[^/]/%15s", top, name, part, col) != 4) return;
    char d[300];
    snprintf(d, sizeof d, "%s/%s/motion/%s/c00/", top, name, part);
    if (map_get(&b->dirs, ult_hash40(d))) snprintf(out, n, "%.*s", (int)strlen(d) - 1, d);
}

// Its motions (motion_list.bin, ult_motion.h): the distinct animation files, their count (0 none).
static u32 motion_count(const Build *b, const char *mdir)
{
    char p[400];
    snprintf(p, sizeof p, "%s/motion_list.bin", mdir);
    u32 n = 0, k = 0;
    u8 *d = tread(b, p, &n);
    if (!d) return 0;
    UltMotionList ml;
    char err[96];
    if (ult_motion_list_parse(d, n, &ml, err, sizeof err)) {
        u64 seen[512];
        for (u32 i = 0; i < ml.n; i++)
            for (u32 a = 0; a < ml.m[i].nanims && k < 512; a++) {
                bool dup = false;
                for (u32 j = 0; j < k && !dup; j++) dup = seen[j] == ml.m[i].anim[a];
                if (!dup) seen[k++] = ml.m[i].anim[a];
            }
        ult_motion_list_free(&ml);
    }
    free(d);
    return k;
}

static void index_items(Build *b)
{
    static const char *const kCat[][2] = { { "category_special", "Smash Ball" },     { "category_helper", "Containers of helpers" },
                                           { "category_fusion", "Assembled items" }, { "category_carrier", "Containers" },
                                           { "category_explosion", "Explosive" },    { "category_punch", "Sandbag" },
                                           { "category_recover", "Recovery" },       { "category_change", "Transforming" },
                                           { "category_strike", "Battering" },       { "category_shoot", "Shooting" },
                                           { "category_throw", "Throwing" },         { "category_equip", "Equipment" },
                                           { "category_effect", "Status effects" },  { "category_assist", "Assist Trophies" },
                                           { "category_pokemon", "Poke Ball Pokemon" } };
    static const char *const kTop[][3] = { { "item", "Items", "item" },
                                           { "assist", "Items/Assist Trophies", "assist trophy" },
                                           { "pokemon", "Items/Poke Ball Pokemon", "pokemon" },
                                           { "boss", "Bosses", "boss" },
                                           { "enemy", "Enemies", "enemy" },
                                           { "finalsmash", "Final Smash objects", "final smash object" } };
    for (u32 i = 0; i < b->models.n; i++) {   // the Final Smashes' own scenes (finalsmash/<fighter>/<form>/model/<set>)
        const char *d = b->models.s[i];
        char who[64], form[32], set[96];
        if (sscanf(d, "finalsmash/%63[^/]/%31[^/]/model/%95s", who, form, set) != 3 || strchr(set, '/')) continue;
        UltAsset *e = push(b);
        e->type = UASSET_SET, e->kind = UASSET_KIND_MODEL, e->evidence = UASSET_EV_INFERRED;
        char source[64], node[160];
        snprintf(source, sizeof source, "finalsmash/%s/%s", who, form);
        snprintf(node, sizeof node, "model/%s", set);
        fill_common(e, source, node, d);
        e->nmesh = mesh_count(b, d);
        snprintf(e->role, sizeof e->role, "final smash scene");
        snprintf(e->group, sizeof e->group, "Final Smash scenes/%s", who);
        snprintf(e->name, sizeof e->name, "%s", set);
        snprintf(e->ref, sizeof e->ref, "inferred from the archive folder finalsmash/%s (note)", who);
        snprintf(e->note, sizeof e->note, "a set of %s's Final Smash scene (the folder holds a stage-like scene: model, render, lens flare)", who);
    }
    for (u32 i = 0; i < b->models.n; i++) {   // the effects' own models (effect/<kind>/<owner>/model/<name>/c<NN>)
        const char *d = b->models.s[i];
        char kind[32], owner[64], name[96], col[16];
        if (sscanf(d, "effect/%31[^/]/%63[^/]/model/%95[^/]/%15s", kind, owner, name, col) != 4 || strchr(col, '/')) continue;
        UltAsset *e = push(b);
        e->type = UASSET_SET, e->kind = UASSET_KIND_MODEL, e->evidence = UASSET_EV_INFERRED;
        char source[64], node[160];
        snprintf(source, sizeof source, "effect/%s/%s", kind, owner);
        snprintf(node, sizeof node, "model/%s/%s", name, col);
        fill_common(e, source, node, d);
        e->nmesh = mesh_count(b, d);
        snprintf(e->role, sizeof e->role, "effect model");
        snprintf(e->group, sizeof e->group, "Effect models/%s/%s", kind, owner);
        snprintf(e->name, sizeof e->name, "%s", name);
        snprintf(e->ref, sizeof e->ref, "inferred from the archive folder effect/%s/%s (note)", kind, owner);
        snprintf(e->note, sizeof e->note, "a model an effect of %s draws (the effect package names it; which handle is not read here)", owner);
    }
    for (u32 i = 0; i < b->models.n; i++) {
        const char *d = b->models.s[i];
        char top[24], name[64], part[64], col[16];
        if (sscanf(d, "%23[^/]/%63[^/]/model/%63[^/]/%15s", top, name, part, col) != 4 || strchr(col, '/')) continue;
        s32 t = -1;
        for (size_t k = 0; k < sizeof kTop / sizeof kTop[0]; k++)
            if (!strcmp(top, kTop[k][0])) t = (s32)k;
        if (t < 0) continue;
        s32 db = -1;
        for (u32 k = 0; k < b->nitems; k++)
            if (!strcmp(b->items[k].kind, name)) db = (s32)k;
        UltAsset *e = push(b);
        e->type = UASSET_SET, e->kind = UASSET_KIND_MODEL;
        char source[64], node[160];
        snprintf(source, sizeof source, "%s/%s", top, name);
        snprintf(node, sizeof node, "model/%s/%s", part, col);
        fill_common(e, source, node, d);
        e->nmesh = mesh_count(b, d);
        snprintf(e->role, sizeof e->role, "%s", kTop[t][2]);
        char mdir[160];   // its motions (PB-ASSETS3-ULT): the clips are its motion list's animations
        motion_dir_of(b, d, mdir, sizeof mdir);
        const u32 nmot = mdir[0] ? motion_count(b, mdir) : 0;
        if (nmot) {
            snprintf(e->clip, sizeof e->clip, "%s/", mdir);   // (a folder: every animation its motion_list.bin names, asset_ult.c)
            e->nclips = (u16)(nmot < 0xFFFF ? nmot : 0xFFFF);
            e->kind = UASSET_KIND_ANIMATED;
        }
        snprintf(e->name, sizeof e->name, "%s %s%s%s", db >= 0 ? b->items[db].name : name, part, strcmp(col, "c00") ? " " : "", strcmp(col, "c00") ? col : "");
        if (db >= 0) {
            const char *cd = b->items[db].category;
            for (size_t k = 0; k < sizeof kCat / sizeof kCat[0]; k++)
                if (!strcmp(b->items[db].category, kCat[k][0])) cd = kCat[k][1];
            e->evidence = UASSET_EV_TRACED;
            if (t == 0) snprintf(e->group, sizeof e->group, "Items/%s/%s", cd, b->items[db].name);
            else snprintf(e->group, sizeof e->group, "%s/%s", kTop[t][1], name);
            snprintf(e->ref, sizeof e->ref, "ui_item_db.prc item_kind_%s (%s)", name, b->items[db].category);
            snprintf(e->note, sizeof e->note, "model part %s, colour %s", part, col);
        } else {
            e->evidence = UASSET_EV_INFERRED;
            if (t == 0) snprintf(e->group, sizeof e->group, "Items/not in the item list/%s", name);
            else snprintf(e->group, sizeof e->group, "%s/%s", kTop[t][1], name);
            snprintf(e->ref, sizeof e->ref, "inferred from the archive folder %s/ (note)", top);
            if (t == 0) snprintf(e->note, sizeof e->note, "an item folder ui_item_db.prc doesn't list: an item object of a fighter, a boss or a mode; part %s", part);
            else snprintf(e->note, sizeof e->note, "the archive's %s folder; part %s", top, part);
        }
    }
}

// --- stage effects --------------------------------------------------------------------------------------------------------

static void index_effects(Build *b)
{
    if (!b->effects.n) return;
    qsort(b->effects.s, b->effects.n, sizeof *b->effects.s, cmp_str);
    u32 w = 0;   // (the label list names a folder with and without its '/')
    for (u32 i = 0; i < b->effects.n; i++) {
        if (w && !strcmp(b->effects.s[w - 1], b->effects.s[i])) free(b->effects.s[i]);
        else b->effects.s[w++] = b->effects.s[i];
    }
    b->effects.n = w;
    char **paths = calloc(b->effects.n, sizeof *paths);
    for (u32 i = 0; i < b->effects.n; i++) {
        paths[i] = malloc(200);
        snprintf(paths[i], 200, "effect/stage/%s/ef_%s.eff", b->effects.s[i], b->effects.s[i]);
    }
    ult_fs_fetch(b->g->fs, (const char *const *)paths, b->effects.n);   // (the main extraction cache: the replay reads them there too)
    for (u32 i = 0; i < b->effects.n; i++) {
        const char *ef = b->effects.s[i];
        char wh[1400];
        if (!*ult_fs_where(b->g->fs, paths[i], wh, sizeof wh)) continue;   // (no package in that folder)
        u32 n = 0;
        u8 *d = ult_fs_read(b->g->fs, paths[i], &n);
        char err[160];
        UltEff *pk = d ? ult_eff_parse(d, n, err, sizeof err) : NULL;
        if (!pk) {
            free(d);
            continue;
        }
        const char *folder = !strcmp(ef, "stgcampaign") ? NULL : !strcmp(ef, "stgcommon") ? "common" : !strcmp(ef, "stgstaffroll") ? "staffroll" : ef;
        StageData s;
        memset(&s, 0, sizeof s);
        char base[160];
        if (folder) {
            stage_data_load(b, &s, folder);
            group_of(base, sizeof base, &s, "normal", "stage effects");
        } else snprintf(base, sizeof base, "World of Light/Map/effects");
        for (u32 k = 0; k < pk->nh; k++) {
            const UltEffHandle *hd = &pk->h[k];
            u32 twice = 0;   // (a name the package lists again: the game's lookup by name finds the first)
            for (u32 j = 0; j < k; j++) twice += !strcmp(pk->h[j].name, hd->name);
            if (twice) continue;
            UltAsset *e = push(b);
            e->type = UASSET_EFFECT, e->kind = UASSET_KIND_EFFECT, e->evidence = UASSET_EV_TRACED;
            char source[64], node[160];
            snprintf(source, sizeof source, "effect/stage/%s", ef);
            snprintf(node, sizeof node, "handle/%s", hd->name);
            fill_common(e, source, node, paths[i]);
            snprintf(e->sub, sizeof e->sub, "%s", hd->name);
            snprintf(e->role, sizeof e->role, "effect");
            snprintf(e->group, sizeof e->group, "%s", base);
            snprintf(e->name, sizeof e->name, "%s", hd->name);
            snprintf(e->ref, sizeof e->ref, "effect/stage/%s/ef_%s.eff: the stage's own effect package", ef, ef);
            char note[ASSET_NOTE_U] = "", t[200];
            u32 nl = 0;
            for (u32 l = 0; l < s.nloc; l++) {
                if (strcmp(s.loc[l].effect, hd->name)) continue;
                snprintf(t, sizeof t, "locator %s%s%s%s", s.loc[l].id, !strcmp(s.loc[l].type, "1") ? " (type 1: plays when the stage starts)" : "",
                         s.loc[l].model[0] ? " on " : "", s.loc[l].model);
                append(note, sizeof note, t);
                nl++;
            }
            if (!nl) append(note, sizeof note, "no effect locator names it: the stage's code places it");
            if (hd->set < 0) append(note, sizeof note, "a group handle (no emitter set of its own)");
            snprintf(e->note, sizeof e->note, "%s", note);
        }
        if (folder) stage_data_free(&s);
        ult_eff_free(pk);
    }
    for (u32 i = 0; i < b->effects.n; i++) free(paths[i]);
    free(paths);
}

// --- the cache (one tab-separated line per asset) ---------------------------------------------------------------------------

static void put_field(SmWriter *w, const char *s, bool last)
{
    char buf[512];
    size_t o = 0;
    for (const char *p = s; *p && o + 2 < sizeof buf; p++) buf[o++] = *p == '\t' || *p == '\n' || *p == '\r' ? ' ' : *p;
    buf[o++] = last ? '\n' : '\t';
    sm_put_bytes(w, buf, o);
}

static void cat_write(const UltAssetCat *c, SmWriter *w)
{
    char buf[160];
    int n = snprintf(buf, sizeof buf, "ultassets %u %u %u %u %u\n", CAT_VERSION, c->n, c->mesh_ev[0], c->mesh_ev[1], c->mesh_ev[2]);
    sm_put_bytes(w, buf, (size_t)n);
    for (u32 i = 0; i < c->n; i++) {
        const UltAsset *e = &c->e[i];
        n = snprintf(buf, sizeof buf, "%u\t%u\t%u\t%u\t%u\t%u\t", e->type, e->kind, e->evidence, e->piece, e->nclips, e->nmesh);
        sm_put_bytes(w, buf, (size_t)n);
        put_field(w, e->source, false), put_field(w, e->node, false), put_field(w, e->dir, false), put_field(w, e->sub, false);
        put_field(w, e->clip, false), put_field(w, e->role, false), put_field(w, e->name, false), put_field(w, e->group, false);
        put_field(w, e->ref, false), put_field(w, e->note, true);
    }
}

static bool cat_read(UltAssetCat *c, const u8 *bytes, size_t len)
{
    char *text = malloc(len + 1);
    memcpy(text, bytes, len);
    text[len] = 0;
    char *line = text, *nl = strchr(line, '\n');
    unsigned ver = 0, n = 0, ev[3] = { 0 };
    if (!nl || sscanf(line, "ultassets %u %u %u %u %u", &ver, &n, &ev[0], &ev[1], &ev[2]) != 5 || ver != CAT_VERSION) {
        free(text);
        return false;
    }
    c->e = calloc(n ? n : 1, sizeof *c->e);
    for (int k = 0; k < 3; k++) c->mesh_ev[k] = ev[k];
    line = nl + 1;
    while (c->n < n && (nl = strchr(line, '\n'))) {
        *nl = 0;
        char *f[16];
        int nf = 0;
        for (char *p = line; nf < 16;) {
            f[nf++] = p;
            char *tab = strchr(p, '\t');
            if (!tab) break;
            *tab = 0;
            p = tab + 1;
        }
        if (nf == 16) {
            UltAsset *e = &c->e[c->n++];
            e->type = (u8)atoi(f[0]), e->kind = (u8)atoi(f[1]), e->evidence = (u8)atoi(f[2]), e->piece = (u8)atoi(f[3]);
            e->nclips = (u16)atoi(f[4]), e->nmesh = (u32)strtoul(f[5], NULL, 10);
            snprintf(e->source, sizeof e->source, "%s", f[6]), snprintf(e->node, sizeof e->node, "%s", f[7]);
            snprintf(e->dir, sizeof e->dir, "%s", f[8]), snprintf(e->sub, sizeof e->sub, "%s", f[9]);
            snprintf(e->clip, sizeof e->clip, "%s", f[10]), snprintf(e->role, sizeof e->role, "%s", f[11]);
            snprintf(e->name, sizeof e->name, "%s", f[12]), snprintf(e->group, sizeof e->group, "%s", f[13]);
            snprintf(e->ref, sizeof e->ref, "%s", f[14]), snprintf(e->note, sizeof e->note, "%s", f[15]);
        }
        line = nl + 1;
    }
    free(text);
    return c->n == n;
}

static void stats(UltAssetCat *c)
{
    memset(c->mesh_ev, 0, sizeof c->mesh_ev);
    for (u32 i = 0; i < c->n; i++) c->mesh_ev[c->e[i].evidence < 3 ? c->e[i].evidence : 2] += c->e[i].nmesh;
}

// --- the index --------------------------------------------------------------------------------------------------------------

static void build(Build *b)
{
    roles_load(b);
    find_dirs(b, "model.numdlb", &b->models);
    find_dirs(b, "effect_locator.xmb", &b->locators);
    // the small files the roles read, in one ultx run: the meshes' lists, the stages' collision, params and effect locators, the tables
    StrList req = { 0 }, folders = { 0 };
    char p[400];
    for (u32 i = 0; i < b->models.n; i++) {
        const char *d = b->models.s[i];
        if (!strncmp(d, "fighter/", 8) || !strncmp(d, "miihat/", 7)) continue;   // (not catalogued: fighters and Mii costumes)
        snprintf(p, sizeof p, "%s/model.numdlb", d);
        list_add(&req, p);
        if (!strncmp(d, "stage/", 6) || !strncmp(d, "campaign/", 9)) {
            snprintf(p, sizeof p, "%s/model.xmb", d);
            list_add(&req, p);
        }
        char f[64];
        if (sscanf(d, "stage/%63[^/]/", f) == 1 && (!folders.n || strcmp(folders.s[folders.n - 1], f))) list_add(&folders, f);
    }
    for (u32 i = 0; i < folders.n; i++) {
        static const char *const kForms[] = { "normal", "battle", "shared" };
        for (size_t k = 0; k < sizeof kForms / sizeof kForms[0]; k++) {
            snprintf(p, sizeof p, "stage/%s/%s/param/", folders.s[i], kForms[k]);
            if (!map_get(&b->dirs, ult_hash40(p))) continue;
            for (u32 j = 0; j < b->lvd_names.n; j++) {
                snprintf(p, sizeof p, "stage/%s/%s/param/%s", folders.s[i], kForms[k], b->lvd_names.s[j]);
                list_add(&req, p);
            }
        }
        snprintf(p, sizeof p, "%s.stdat", folders.s[i]);
        if (has_name(&b->stdat_names, p)) {
            snprintf(p, sizeof p, "stage/%s/normal/param/%s.stdat", folders.s[i], folders.s[i]);
            list_add(&req, p);
        }
    }
    for (u32 i = 0; i < b->locators.n; i++) {
        snprintf(p, sizeof p, "%s/effect_locator.xmb", b->locators.s[i]);
        list_add(&req, p);
    }
    for (u32 i = 0; i < b->models.n; i++) {   // the items' and bosses' motion lists (index_items)
        static const char *const kTops[] = { "item/", "assist/", "pokemon/", "boss/", "enemy/" };
        bool want = false;
        for (size_t k = 0; k < sizeof kTops / sizeof kTops[0]; k++) want |= !strncmp(b->models.s[i], kTops[k], strlen(kTops[k]));
        char mdir[160];
        if (want) motion_dir_of(b, b->models.s[i], mdir, sizeof mdir);
        if (want && mdir[0]) {
            snprintf(p, sizeof p, "%s/motion_list.bin", mdir);
            if (!req.n || strcmp(req.s[req.n - 1], p)) list_add(&req, p);
        }
    }
    list_add(&req, "ui/param/database/ui_item_db.prc");
    list_add(&req, "ui/param/database/ui_stage_db.prc");
    list_add(&req, "ui/param/database/ui_spirits_battle_db.prc");
    list_add(&req, "param/spirits/campaign/spirits_campaign_resource_param.prc");
    extract(b, &req);
    list_free(&req);
    load_items(b);
    load_floors(b);
    load_campaign(b);
    for (u32 i = 0; i < folders.n; i++) index_stage(b, folders.s[i]);
    list_free(&folders);
    index_campaign(b);
    index_items(b);
    index_effects(b);
    // the other effect packages (ult_assets_fx.h)
    if (b->fxpkgs.n) qsort(b->fxpkgs.s, b->fxpkgs.n, sizeof *b->fxpkgs.s, cmp_str);
    u32 w = 0;   // (the label list names a folder more than once)
    for (u32 i = 0; i < b->fxpkgs.n; i++) {
        if (w && !strcmp(b->fxpkgs.s[w - 1], b->fxpkgs.s[i])) free(b->fxpkgs.s[i]);
        else b->fxpkgs.s[w++] = b->fxpkgs.s[i];
    }
    b->fxpkgs.n = w;
    const char **ik = calloc(b->nitems ? b->nitems : 1, sizeof *ik), **in = calloc(b->nitems ? b->nitems : 1, sizeof *in);
    for (u32 i = 0; i < b->nitems; i++) ik[i] = b->items[i].kind, in[i] = b->items[i].name;
    UltFxIn fx = { b->g, b->roles_dir, b->labels, (const char *const *)b->fxpkgs.s, b->fxpkgs.n, (const char *const *)b->effnames.s, b->effnames.n,
                   ik, in, b->nitems, fx_push, b };
    UltFxStats st;
    ult_assets_fx_index(&fx, &st);
    b->c->fx.packages = st.packages, b->c->fx.handles = st.handles, b->c->fx.scripts = st.scripts, b->c->fx.spawn_calls = st.spawn_calls;
    b->c->fx.named_scripts = st.named_scripts;
    free(ik), free(in);
}

bool ult_assets_index(UltAssetCat *c, const char *roles_dir, bool use_cache, char *err, size_t errlen)
{
    memset(c, 0, sizeof *c);
    const UltGame *g = ult_loader();
    if (!g || !g->fs) {
        snprintf(err, errlen, "Ultimate isn't open");
        return false;
    }
    f64 t0 = now_ms();
    char dir[1024];
    if (roles_dir) snprintf(dir, sizeof dir, "%s", roles_dir);
    else snprintf(dir, sizeof dir, "%s/assets/ultimate", sm_data_dir());
    SmCacheKey key = { "ultimate", "assets", "catalogue", sm_cache_mix(ult_source(), roles_hash(dir)), CAT_VERSION };
    u8 *bytes = NULL;
    size_t len = 0;
    if (use_cache && ult_source() && sm_cache_get(&key, &bytes, &len)) {
        bool ok = cat_read(c, bytes, len);
        free(bytes);
        if (ok) {
            c->from_cache = true;
            c->build_ms = (f32)(now_ms() - t0);
            return true;
        }
        ult_assets_free(c);
    }
    Build b;
    memset(&b, 0, sizeof b);
    b.c = c, b.g = g, b.roles_dir = dir;
    snprintf(b.arc, sizeof b.arc, "%s", ult_fs_arc(g->fs));
    const char *ld = ult_loader_labels_dir();
    snprintf(b.labels, sizeof b.labels, "%s/Hashes", ld ? ld : "");
    if (!b.arc[0]) {
        snprintf(err, errlen, "the catalogue lists data.arc itself: open Ultimate with its data.arc");
        return false;
    }
    if (!labels_load(&b)) {
        snprintf(err, errlen, "no archive label list at %s (data/ultimate_labels/README.md)", b.labels);
        map_free(&b.dirs), map_free(&b.motion);
        list_free(&b.lvd_names), list_free(&b.stdat_names), list_free(&b.effects), list_free(&b.fxpkgs), list_free(&b.effnames);
        return false;
    }
    ult_ultx_path(b.ultx, sizeof b.ultx);
    const char *tmp = getenv("TMPDIR");
#ifdef _WIN32
    if (!tmp || !*tmp) tmp = getenv("TEMP");
#endif
    char base[900];
    snprintf(base, sizeof base, "%s", tmp && *tmp ? tmp : "/tmp");
    while (strlen(base) > 1 && (base[strlen(base) - 1] == '/' || base[strlen(base) - 1] == '\\')) base[strlen(base) - 1] = 0;   // ($TMPDIR ends in '/' on macOS)
    snprintf(b.tmp, sizeof b.tmp, "%s/smashengine-ultassets-%d", base, (int)getpid());
    sm_cache_mkdirs(b.tmp);
    build(&b);
    scratch_remove(&b);
    map_free(&b.dirs), map_free(&b.motion);
    list_free(&b.lvd_names), list_free(&b.stdat_names), list_free(&b.extracted), list_free(&b.models), list_free(&b.locators), list_free(&b.effects), list_free(&b.fxpkgs), list_free(&b.effnames);
    free(b.roles), free(b.names), free(b.items), free(b.floors), free(b.res);
    stats(c);
    if (use_cache && ult_source()) {
        SmWriter w = { 0 };
        cat_write(c, &w);
        sm_cache_put(&key, w.buf, w.len);
        free(w.buf);
    }
    c->build_ms = (f32)(now_ms() - t0);
    return true;
}

void ult_assets_free(UltAssetCat *c)
{
    free(c->e);
    memset(c, 0, sizeof *c);
}

s32 ult_assets_find(const UltAssetCat *c, const char *node_id)
{
    const char *hash = strchr(node_id, '#');
    if (!hash) return -1;
    size_t fl = (size_t)(hash - node_id);
    for (u32 i = 0; i < c->n; i++)
        if (strlen(c->e[i].source) == fl && !strncmp(c->e[i].source, node_id, fl) && !strcmp(c->e[i].node, hash + 1)) return (s32)i;
    return -1;
}

// --- loading a model ------------------------------------------------------------------------------------------------------

// A bone or mesh name reduced for matching (as ult_stage_dyn.c's norm_bone): lower case, no "_o_obj..." tail, no underscores.
static void norm_name(char *d, size_t n, const char *s)
{
    char t[96];
    lower(t, sizeof t, s);
    char *cut = strstr(t, "_o_obj");
    if (cut) *cut = 0;
    size_t k = 0;
    for (size_t i = 0; t[i] && k + 1 < n; i++)
        if (t[i] != '_') d[k++] = t[i];
    d[k] = 0;
}

bool ult_asset_model_load(const UltAsset *e, UltModel *m, u8 **keep, char *err, size_t errlen)
{
    if (keep) *keep = NULL;
    const UltGame *g = ult_loader();
    if (!g || !g->fs) {
        snprintf(err, errlen, "Ultimate isn't open");
        return false;
    }
    if (e->type == UASSET_EFFECT) {
        snprintf(err, errlen, "an effect has no model of its own");
        return false;
    }
    if (!ult_stage_set_import(g->fs, e->dir, m, err, errlen)) return false;
    if (e->type != UASSET_PIECE || !keep || !m->nmesh) return true;
    u8 *k = calloc(m->nmesh, 1);
    u32 kept = 0;
    char want[96];
    norm_name(want, sizeof want, e->sub);
    if (e->piece == UASSET_PIECE_MESH) {
        for (u32 i = 0; i < m->nmesh; i++) {
            char a[96], v[96];
            norm_name(a, sizeof a, m->mesh[i].name), norm_name(v, sizeof v, m->mesh[i].vis);
            if (!strcmp(a, want) || !strcmp(v, want) || !strncmp(a, want, strlen(want))) k[i] = 1, kept++;
        }
    } else {
        // the bone the collision follows, and its subtree
        s32 bone = -1;
        for (u32 j = 0; j < m->nbones && bone < 0; j++) {
            char a[96];
            norm_name(a, sizeof a, m->bone[j].name);
            if (!strcmp(a, want)) bone = (s32)j;
        }
        if (bone >= 0) {
            u8 *in = calloc(m->nbones, 1);
            for (u32 j = 0; j < m->nbones; j++) in[j] = (s32)j == bone || (m->bone[j].parent >= 0 && in[m->bone[j].parent]);   // (parents come first)
            for (u32 i = 0; i < m->nmesh; i++) {
                const UltModelMesh *me = &m->mesh[i];
                if (me->part < 0 || (u32)me->part >= m->rm.np) continue;
                const RmPart *rp = &m->rm.p[me->part];
                u32 yes = 0, all = 0;
                for (u32 dd = rp->first_draw; dd < rp->first_draw + rp->ndraws && dd < m->rm.nd; dd++) {
                    const RmDraw *dr = &m->rm.d[dd];
                    for (u32 v = dr->first; v < dr->first + dr->count && v < m->rm.nv; v += 3) {
                        const u16 sl = m->rm.v[v].bone;
                        if (sl >= m->skin.nslots || !m->skin.slot[sl].n) continue;
                        const RmInfl *inf = &m->skin.infl[m->skin.slot[sl].first];
                        all++;
                        yes += inf->joint < m->nbones && in[inf->joint];
                    }
                }
                if (all && yes * 2 > all) k[i] = 1, kept++;
            }
            free(in);
        }
    }
    if (!kept) {   // (nothing matched: the whole model, so the piece still shows)
        free(k);
        snprintf(err, errlen, "%s: no mesh of %s matched; drawing the whole model", e->node, e->dir);
        return true;
    }
    *keep = k;
    return true;
}
