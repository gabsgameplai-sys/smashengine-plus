// sm4sh_disc.c — see sm4sh_disc.h. Importer code: libc (+ sm4sh_wua.c for .wua archives).
#include "sm4sh_disc.h"

#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "sm4sh_wua.h"
#include "sm_be.h"
#include "sm_cache.h"
#include "sm_assets.h"   // SM_GAME_*
#include "sm_gamefile.h"
#include "sm_importreport.h"

struct Sm4shDisc {
    char part_name[48];
    u64 orphan;          // (open's error) the id of an update or DLC title of Smash 4 seen without its base game
    u32 title_version;
    // .wua archives
    Sm4shWua *wua;
    struct { bool have; u64 id; u32 version; char folder[40]; } title[SM4SH_NTITLES];
    // folders of extracted titles on disk (then wua is NULL): each title's root directory
    bool dir;
    char *root[SM4SH_NTITLES];
};

static bool file_read(FILE *f, u64 off, void *out, size_t n)
{
    return fseeko(f, (off_t)off, SEEK_SET) == 0 && fread(out, 1, n, f) == n;
}


static int hexval(int c)
{
    if (c >= '0' && c <= '9') return c - '0';
    c = tolower(c);
    return (c >= 'a' && c <= 'f') ? c - 'a' + 10 : -1;
}


// "<16 hex digits>_v<decimal>" (Cemu TitleInfo::ParseWuaTitleFolderName).
static bool parse_title_folder(const char *name, u64 *id, u32 *version)
{
    u64 v = 0;
    for (int i = 0; i < 16; i++) {
        int h = hexval((unsigned char)name[i]);
        if (h < 0) return false;
        v = v << 4 | (u64)h;
    }
    if (name[16] != '_' || name[17] != 'v' || !name[18]) return false;
    u32 ver = 0;
    for (const char *p = name + 18; *p; p++) {
        if (*p < '0' || *p > '9' || ver > 0xFFFF) return false;
        ver = ver * 10 + (u32)(*p - '0');
    }
    *id = v, *version = ver;
    return true;
}

// Smash 4's base title ids (US, Europe, Japan: the low half; claim sm4sh.fmt.wua): with several base titles in
// one place (an mlc01 tree holding other games), Smash 4's is the one opened, else the first, as Cemu picks it.
static bool is_smash_id(u64 id)
{
    u32 low = (u32)id;
    return low == 0x10144F00u || low == 0x10145000u || low == 0x10110E00u;
}

// Whether a base title found now replaces the one chosen (only a non-Smash 4 one, by a Smash 4 one).
static bool base_better(const Sm4shDisc *d, u64 id)
{
    return !d->title[SM4SH_TITLE_GAME].have || (!is_smash_id(d->title[SM4SH_TITLE_GAME].id) && is_smash_id(id));
}

static bool wua_open(Sm4shDisc *d, const char *path, char *err, size_t errlen)
{
    d->wua = sm4sh_wua_open(path, err, errlen);
    if (!d->wua) return false;
    u32 n = sm4sh_wua_count(d->wua, 0);
    // First the base title (the first one, as Cemu picks it), then its update and DLC.
    for (int pass = 0; pass < 2; pass++)
        for (u32 i = 0; i < n; i++) {
            char name[64];
            u64 id;
            u32 ver;
            if (sm4sh_wua_child(d->wua, 0, i, name, sizeof name) < 0) continue;
            bool parsed = parse_title_folder(name, &id, &ver);
            if (pass == 0) importreport_note("wua.root[%u] = %s%s", (unsigned)i, name, parsed ? "" : " (not a <title id>_v<version> name: skipped)");
            if (!parsed) continue;
            u32 hi = (u32)(id >> 32);
            int t = hi == 0x00050000u ? SM4SH_TITLE_GAME : hi == 0x0005000Eu ? SM4SH_TITLE_UPDATE
                  : hi == 0x0005000Cu ? SM4SH_TITLE_DLC : -1;
            if (t < 0 || (pass == 0) != (t == SM4SH_TITLE_GAME)) continue;
            if (t == SM4SH_TITLE_GAME ? !base_better(d, id) : d->title[t].have) continue;
            if (t != SM4SH_TITLE_GAME && (u32)id != (u32)d->title[SM4SH_TITLE_GAME].id) continue;
            d->title[t].have = true, d->title[t].id = id, d->title[t].version = ver;
            snprintf(d->title[t].folder, sizeof d->title[t].folder, "%s", name);
        }
    if (!d->title[SM4SH_TITLE_GAME].have) { snprintf(err, errlen, "the .wua holds no base game title (00050000-...)"); return false; }
    snprintf(d->part_name, sizeof d->part_name, "%s", d->title[SM4SH_TITLE_GAME].folder);
    d->title_version = d->title[SM4SH_TITLE_GAME].version;
    return true;
}

static s64 wua_node(const Sm4shDisc *d, Sm4shTitle t, const char *path)
{
    if (t >= SM4SH_NTITLES || !d->title[t].have) return -1;
    char p[1100];
    snprintf(p, sizeof p, "%s/%s", d->title[t].folder, path);
    return sm4sh_wua_lookup(d->wua, p);
}


// --- extracted title folders ----------------------------------------------------------------------
// A folder holding the extracted titles, as Cemu keeps them: its mlc01 tree (usr/title/0005000{0,e,c}/
// <low id>/{code,content,meta}), folders named like the .wua's ("<title id>_v<version>"), or one title
// folder itself. A title's id and version come from its code/app.xml, else its meta/meta.xml (title_meta).

static bool is_dir(const char *p)
{
    struct stat st;
    return stat(p, &st) == 0 && S_ISDIR(st.st_mode);
}

// <tag ...>value</tag> from a title's XML as text (first match), "" if absent; `hex` (when given) set to whether the
// tag says type="hexBinary".
static void xml_value(const char *x, const char *tag, char *out, size_t n, bool *hex)
{
    out[0] = 0;
    if (hex) *hex = false;
    char open[48];
    snprintf(open, sizeof open, "<%s", tag);
    const char *p = x;
    while ((p = strstr(p, open)) && p[strlen(open)] != '>' && p[strlen(open)] != ' ') p++;   // (the whole tag name)
    const char *a = p, *g = p ? strchr(p, '>') : NULL;
    if (!g) return;
    if (hex) {
        const char *t = strstr(a, "hexBinary");
        *hex = t && t < g;
    }
    p = g + 1;
    const char *e = strchr(p, '<');
    if (!e) return;
    size_t k = (size_t)(e - p) < n - 1 ? (size_t)(e - p) : n - 1;
    memcpy(out, p, k);
    out[k] = 0;
}

// A title id and version from one of a title's XML files (rel, under root): false if it has no 16-digit title id.
static bool title_xml(const char *root, const char *rel, u64 *id, u32 *version)
{
    char path[1100];
    snprintf(path, sizeof path, "%s/%s", root, rel);
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    char buf[16384];
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = 0;
    char v[64];
    bool hex;
    xml_value(buf, "title_id", v, sizeof v, NULL);
    if (strlen(v) != 16) return false;
    u64 x = 0;
    for (int i = 0; i < 16; i++) {
        int h = hexval((unsigned char)v[i]);
        if (h < 0) return false;
        x = x << 4 | (u64)h;
    }
    xml_value(buf, "title_version", v, sizeof v, &hex);   // (app.xml writes it in hex, "0130"; meta.xml in decimal, "304")
    *id = x;
    *version = (u32)strtoul(v, NULL, hex ? 16 : 10);
    return true;
}

// A title folder's id and version: from its code/app.xml, else its meta/meta.xml. app.xml is the one the system reads
// to run the title (with cos.xml beside it: the process's own config), and the one Cemu takes a title's id and version
// from (TitleInfo::GetAppTitleId, GetAppTitleVersion); meta.xml is the HOME Menu's (names, icons), and an update's
// copy of it can carry the base game's id (Smash 4's 1.1.7 update's does), which made the update look like a second
// base game.
static bool title_meta(const char *root, u64 *id, u32 *version)
{
    return title_xml(root, "code/app.xml", id, version) || title_xml(root, "meta/meta.xml", id, version);
}

static void dir_add_title(Sm4shDisc *d, const char *root, int pass)
{
    u64 id;
    u32 ver;
    if (!title_meta(root, &id, &ver)) return;
    u32 hi = (u32)(id >> 32);
    if (pass == 0 && importreport_active()) {   // (the folder's last part: never the path)
        const char *b = strrchr(root, '/');
        importreport_note("wiiu.title %s: id %016llx, version %u", b ? b + 1 : root, (unsigned long long)id, (unsigned)ver);
    }
    int t = hi == 0x00050000u ? SM4SH_TITLE_GAME : hi == 0x0005000Eu ? SM4SH_TITLE_UPDATE : hi == 0x0005000Cu ? SM4SH_TITLE_DLC : -1;
    if (t > SM4SH_TITLE_GAME && pass == 0 && is_smash_id(id) && !d->orphan) d->orphan = id;
    if (t < 0 || (pass == 0) != (t == SM4SH_TITLE_GAME)) return;
    if (t == SM4SH_TITLE_GAME ? !base_better(d, id) : d->title[t].have) return;
    if (t != SM4SH_TITLE_GAME && (u32)id != (u32)d->title[SM4SH_TITLE_GAME].id) return;
    d->title[t].have = true, d->title[t].id = id, d->title[t].version = ver;
    snprintf(d->title[t].folder, sizeof d->title[t].folder, "%016llx_v%u", (unsigned long long)id, ver);
    free(d->root[t]);
    d->root[t] = strdup(root);
}

// Every candidate title root under `path`, in the order they're tried.
static void dir_scan(Sm4shDisc *d, const char *path, int pass)
{
    char p[1100];
    static const char *const kMlc[] = { "usr/title", "mlc01/usr/title", "title", "." };   // (mlc01, its usr/, usr/title itself)
    static const char *const kHi[] = { "00050000", "0005000e", "0005000c" };
    for (int m = 0; m < 4; m++)
        for (int h = 0; h < 3; h++) {
            snprintf(p, sizeof p, "%s/%s/%s", path, kMlc[m], kHi[h]);
            DIR *dd = opendir(p);
            if (!dd) continue;
            for (struct dirent *e; (e = readdir(dd));) {
                if (e->d_name[0] == '.') continue;
                char r[2200];
                snprintf(r, sizeof r, "%s/%s", p, e->d_name);
                dir_add_title(d, r, pass);
            }
            closedir(dd);
        }
    DIR *dd = opendir(path);
    if (dd) {
        for (struct dirent *e; (e = readdir(dd));) {
            if (e->d_name[0] == '.') continue;
            char r[2200];
            snprintf(r, sizeof r, "%s/%s", path, e->d_name);
            if (is_dir(r)) dir_add_title(d, r, pass);
        }
        closedir(dd);
    }
    dir_add_title(d, path, pass);
}

static bool dir_open(Sm4shDisc *d, const char *path, char *err, size_t errlen)
{
    for (int pass = 0; pass < 2; pass++) dir_scan(d, path, pass);
    if (!d->title[SM4SH_TITLE_GAME].have && d->orphan) {
        snprintf(err, errlen, "Smash 4's %s title (%016llx) without its base game (00050000-%08x)",
                 (u32)(d->orphan >> 32) == 0x0005000Eu ? "update" : "DLC", (unsigned long long)d->orphan, (unsigned)(u32)d->orphan);
        return false;
    }
    if (!d->title[SM4SH_TITLE_GAME].have) {
        snprintf(err, errlen, "no Wii U base game title (meta/meta.xml with a 00050000-... title id) in this folder");
        return false;
    }
    d->dir = true;
    snprintf(d->part_name, sizeof d->part_name, "%s", d->title[SM4SH_TITLE_GAME].folder);
    d->title_version = d->title[SM4SH_TITLE_GAME].version;
    return true;
}

static bool dir_file(const Sm4shDisc *d, Sm4shTitle t, const char *path, char *out, size_t n)
{
    if (t >= SM4SH_NTITLES || !d->root[t] || strstr(path, "..")) return false;
    snprintf(out, n, "%s/%s", d->root[t], path);
    return true;
}

static void dir_walk(const char *abs, char *prefix, size_t plen, void (*fn)(const char *, u64, bool, void *), void *user)
{
    DIR *dd = opendir(abs);
    if (!dd) return;
    for (struct dirent *e; (e = readdir(dd));) {
        if (e->d_name[0] == '.') continue;
        size_t k = strlen(e->d_name);
        if (plen + k + 2 >= 1024) continue;
        if (plen) prefix[plen] = '/';
        memcpy(prefix + plen + (plen ? 1 : 0), e->d_name, k + 1);
        size_t l2 = plen + (plen ? 1 : 0) + k;
        char a[2200];
        snprintf(a, sizeof a, "%s/%s", abs, e->d_name);
        struct stat st;
        if (stat(a, &st) == 0 && S_ISDIR(st.st_mode)) {
            fn(prefix, 0, true, user);
            dir_walk(a, prefix, l2, fn, user);
        } else if (stat(a, &st) == 0) {
            fn(prefix, (u64)st.st_size, false, user);
        }
        prefix[plen] = 0;
    }
    closedir(dd);
}

// --- the titles' identity ------------------------------------------------------------------------------------

typedef struct { u64 sum, n; } TreeSum;

static void tree_sum(const char *path, u64 size, bool is_dir, void *user)
{
    TreeSum *t = user;
    u64 h = sm_hash64(path, strlen(path), size ^ (is_dir ? 0x444952ull : 0));
    t->sum += h, t->n++;   // (a sum: the same for any order the folder lists its files in)
}

u64 sm4sh_disc_folder_fingerprint(Sm4shDisc *d)
{
    if (!d->dir || !sm_cache_enabled()) return 0;
    // the files the engine reads first (sampled content, as a .wua's fingerprint is: the same bytes give the same
    // number wherever they are), then every file's name and size
    static const char *const kSampled[SM4SH_NTITLES][4] = {
        { "code/app.xml", "content/ls", "content/dt00", "content/dt01" },
        { "code/app.xml", "content/patch/patchlist", "content/patch/resource", NULL },
        { "code/app.xml", NULL, NULL, NULL },
    };
    u64 h = 0x5734464F4C444552ull;   // "W4FOLDER"
    for (int t = 0; t < SM4SH_NTITLES; t++) {
        if (!d->title[t].have || !d->root[t]) continue;
        h = sm_cache_mix(sm_cache_mix(sm_cache_mix(h, (u64)t), d->title[t].id), d->title[t].version);
        for (int i = 0; i < 4 && kSampled[t][i]; i++) {
            char a[2200];
            snprintf(a, sizeof a, "%s/%s", d->root[t], kSampled[t][i]);
            h = sm_cache_mix(h, sm_cache_fingerprint_file(a));   // (0 for a file the title lacks)
        }
        TreeSum ts = { 0, 0 };
        char prefix[1024] = { 0 };
        dir_walk(d->root[t], prefix, 0, tree_sum, &ts);
        h = sm_cache_mix(sm_cache_mix(h, ts.sum), ts.n);
    }
    return h ? h : 1;
}

// --- open -----------------------------------------------------------------------------------

static bool has_suffix(const char *s, const char *suf)
{
    size_t a = strlen(s), b = strlen(suf);
    if (a < b) return false;
    for (size_t i = 0; i < b; i++)
        if (tolower((unsigned char)s[a - b + i]) != suf[i]) return false;
    return true;
}

Sm4shDisc *sm4sh_disc_open(const char *path, char *err, size_t errlen)
{
    Sm4shDisc *d = calloc(1, sizeof *d);
    if (sm4sh_wua_probe(path)) return wua_open(d, path, err, errlen) ? d : (sm4sh_disc_close(d), NULL);
    if (is_dir(path)) return dir_open(d, path, err, errlen) ? d : (sm4sh_disc_close(d), NULL);
    if (has_suffix(path, ".wud") || has_suffix(path, ".wux"))
        snprintf(err, errlen, "%s: this is an encrypted disc image, which the engine doesn't read (it reads a .wua or folders of "
                 "already-extracted titles)", path);
    else
        snprintf(err, errlen, "%s: not a .wua or a folder of titles", path);
    free(d);
    return NULL;
}

void sm4sh_disc_close(Sm4shDisc *d)
{
    if (!d) return;
    sm4sh_wua_close(d->wua);
    for (int t = 0; t < SM4SH_NTITLES; t++) free(d->root[t]);
    free(d);
}

const char *sm4sh_disc_partition(const Sm4shDisc *d) { return d->part_name; }
u32 sm4sh_disc_title_version(const Sm4shDisc *d) { return d->title_version; }
bool sm4sh_disc_is_wua(const Sm4shDisc *d) { return d->wua != NULL; }
bool sm4sh_disc_has_title(const Sm4shDisc *d, Sm4shTitle t) { return t == SM4SH_TITLE_GAME || (t < SM4SH_NTITLES && d->title[t].have); }
u64 sm4sh_disc_title_id(const Sm4shDisc *d, Sm4shTitle t)
{
    return t < SM4SH_NTITLES ? d->title[t].id : 0;
}
u32 sm4sh_disc_version(const Sm4shDisc *d, Sm4shTitle t)
{
    if (t == SM4SH_TITLE_GAME) return d->title_version;
    return t < SM4SH_NTITLES && d->title[t].have ? d->title[t].version : 0;
}
u32 sm4sh_disc_effective_version(const Sm4shDisc *d)
{
    return d->title[SM4SH_TITLE_UPDATE].have ? d->title[SM4SH_TITLE_UPDATE].version : d->title_version;
}

s64 sm4sh_disc_tsize(Sm4shDisc *d, Sm4shTitle t, const char *path)
{
    if (d->dir) {
        char a[2200];
        struct stat st;
        return dir_file(d, t, path, a, sizeof a) && stat(a, &st) == 0 && S_ISREG(st.st_mode) ? (s64)st.st_size : -1;
    }
    if (d->wua) {
        s64 e = wua_node(d, t, path);
        return e < 0 || sm4sh_wua_is_dir(d->wua, (u32)e) ? -1 : (s64)sm4sh_wua_size(d->wua, (u32)e);
    }
    return -1;
}

bool sm4sh_disc_tread(Sm4shDisc *d, Sm4shTitle t, const char *path, u64 off, void *out, u64 n)
{
    if (d->dir) {
        char a[2200];
        if (!dir_file(d, t, path, a, sizeof a)) return false;
        FILE *f = fopen(a, "rb");
        if (!f) {   // (the title folder itself gone: a loss, sm_gamefile.h; a file it lacks is not)
            if (!is_dir(d->root[t])) sm_gamefile_lost(SM_GAME_SM4SH, d->root[t], "the folder is gone");
            return false;
        }
        bool ok = file_read(f, off, out, (size_t)n);
        fclose(f);
        if (ok && sm_gamefile_lost_now(SM_GAME_SM4SH)) sm_gamefile_found(SM_GAME_SM4SH);
        return ok;
    }
    if (d->wua) {
        s64 e = wua_node(d, t, path);
        return e >= 0 && sm4sh_wua_read(d->wua, (u32)e, off, out, n);
    }
    return false;
}

u8 *sm4sh_disc_tread_all(Sm4shDisc *d, Sm4shTitle t, const char *path, u64 *size)
{
    s64 n = sm4sh_disc_tsize(d, t, path);
    if (n < 0) return NULL;
    u8 *b = malloc((size_t)n + 1);
    if (!b || !sm4sh_disc_tread(d, t, path, 0, b, (u64)n)) { free(b); return NULL; }
    if (size) *size = (u64)n;
    return b;
}

bool sm4sh_disc_read(Sm4shDisc *d, const char *path, u64 off, void *out, u64 n)
{
    return sm4sh_disc_tread(d, SM4SH_TITLE_GAME, path, off, out, n);
}
u8 *sm4sh_disc_read_all(Sm4shDisc *d, const char *path, u64 *size) { return sm4sh_disc_tread_all(d, SM4SH_TITLE_GAME, path, size); }

static void wua_walk(const Sm4shWua *w, u32 dir, char *prefix, size_t plen, void (*fn)(const char *, u64, bool, void *), void *user)
{
    u32 n = sm4sh_wua_count(w, dir);
    for (u32 i = 0; i < n; i++) {
        char name[256];
        s64 c = sm4sh_wua_child(w, dir, i, name, sizeof name);
        if (c < 0) continue;
        size_t k = strlen(name);
        if (plen + k + 2 >= 1024) continue;
        if (plen) prefix[plen] = '/';
        memcpy(prefix + plen + (plen ? 1 : 0), name, k + 1);
        size_t l2 = plen + (plen ? 1 : 0) + k;
        if (sm4sh_wua_is_dir(w, (u32)c)) {
            fn(prefix, 0, true, user);
            wua_walk(w, (u32)c, prefix, l2, fn, user);
        } else {
            fn(prefix, sm4sh_wua_size(w, (u32)c), false, user);
        }
        prefix[plen] = 0;
    }
}

void sm4sh_disc_twalk(Sm4shDisc *d, Sm4shTitle t, void (*fn)(const char *path, u64 size, bool is_dir, void *user), void *user)
{
    char prefix[1024] = { 0 };
    if (d->dir) {
        if (t < SM4SH_NTITLES && d->root[t]) dir_walk(d->root[t], prefix, 0, fn, user);
        return;
    }
    if (d->wua) {
        s64 root = wua_node(d, t, "");
        if (root >= 0) wua_walk(d->wua, (u32)root, prefix, 0, fn, user);
        return;
    }
}

