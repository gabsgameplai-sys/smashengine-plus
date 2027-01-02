// brawl_disc.c — see brawl_disc.h. Importer code: libc only.
#include "brawl_disc.h"

#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "brawl_modfs.h"
#include "sm_be.h"
#include "sm_cache.h"
#include "sm_assets.h"   // SM_GAME_*
#include "sm_gamefile.h"

#define WII_MAGIC 0x5D1C9EA3u

struct BrawlDisc {
    char *dir;         // the extracted game folder (files/ and sys/)
    char id[7];
    int rev;
    u64 source;        // identity for import-cache keys (0: unreadable)
    BrawlModFs *mod;   // an installed mod's SD overlay (Project REX), NULL without one
};

static FILE *open_ci(const char *root, const char *path);

static FILE *open_ci(const char *root, const char *path);

// --- an extracted game folder: <root>/files/... and <root>/sys/{boot.bin,main.dol} -------------------------
// The layout of an extracted Wii disc's game partition (<out>/files and <out>/sys, possibly inside a DATA folder).
// The folder itself, or the folder holding DATA, may be named.
static bool is_dir(const char *p) { struct stat st; return stat(p, &st) == 0 && S_ISDIR(st.st_mode); }

static char *dir_root(const char *path)
{
    static const char *sub[] = { "", "/DATA" };
    for (int i = 0; i < 2; i++) {
        char t[1100];
        snprintf(t, sizeof t, "%s%s/sys/boot.bin", path, sub[i]);
        FILE *f = fopen(t, "rb");
        if (!f) continue;
        fclose(f);
        snprintf(t, sizeof t, "%s%s/files", path, sub[i]);
        if (!is_dir(t)) continue;
        snprintf(t, sizeof t, "%s%s", path, sub[i]);
        return strdup(t);
    }
    return NULL;
}

static u8 *slurp(FILE *f, u32 *size)
{
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    u8 *buf = n >= 0 && n < 0x7FFFFFFFL ? malloc(n > 0 ? (size_t)n : 1) : NULL;
    bool ok = buf && fread(buf, 1, (size_t)n, f) == (size_t)n;
    fclose(f);
    if (!ok) { free(buf); return NULL; }
    if (size) *size = (u32)n;
    return buf;
}

static FILE *dir_open(const BrawlDisc *d, const char *sub, const char *path)
{
    char root[1100];
    snprintf(root, sizeof root, "%s/%s", d->dir, sub);
    while (*path == '/') path++;
    return open_ci(root, path);
}

static BrawlDisc *open_dir(const char *path, char *err, size_t errlen)
{
    char *root = dir_root(path);
    if (!root) { snprintf(err, errlen, "%s: not an extracted game folder (needs sys/boot.bin and files/)", path); return NULL; }
    BrawlDisc *d = calloc(1, sizeof *d);
    d->dir = root;
    u32 n = 0;
    u8 *boot = slurp(dir_open(d, "sys", "boot.bin"), &n);
    if (!boot || n < 8) { free(boot); snprintf(err, errlen, "%s: cannot read sys/boot.bin", path); brawl_disc_close(d); return NULL; }
    memcpy(d->id, boot, 6);
    d->id[6] = 0;
    d->rev = boot[7];
    free(boot);
    // Identity for the import caches: what the folder's file table and boot executable are. (Loose files are
    // not fingerprinted one by one; replacing a file's bytes without changing sys/fst.bin's table is not seen.)
    char a[1100], b[1100];
    snprintf(a, sizeof a, "%s/sys/fst.bin", root);
    snprintf(b, sizeof b, "%s/sys/main.dol", root);
    u64 fa = sm_cache_fingerprint_file(a), fb = sm_cache_fingerprint_file(b);
    d->source = fa && fb ? fa * 0x9E3779B97F4A7C15ull ^ fb : 0;
    // The installed Brawl mod (if any): its pf/ tree is read over the disc for files the disc lacks.
    d->mod = brawl_modfs_open_default();
    return d;
}

static void dir_walk(const char *root, char *prefix, size_t plen, void (*fn)(const char *, u32, bool, void *), void *user)
{
    char full[1100];
    snprintf(full, sizeof full, "%s/%s", root, prefix);
    DIR *dd = opendir(full);
    if (!dd) return;
    struct dirent *e;
    while ((e = readdir(dd))) {
        if (e->d_name[0] == '.') continue;
        size_t n = strlen(e->d_name);
        if (plen + n + 2 >= 1024) continue;
        memcpy(prefix + plen, e->d_name, n + 1);
        snprintf(full, sizeof full, "%s/%s", root, prefix);
        struct stat st;
        if (stat(full, &st) != 0) { prefix[plen] = 0; continue; }
        if (S_ISDIR(st.st_mode)) {
            fn(prefix, 0, true, user);
            prefix[plen + n] = '/';
            prefix[plen + n + 1] = 0;
            dir_walk(root, prefix, plen + n + 1, fn, user);
        } else {
            fn(prefix, (u32)st.st_size, false, user);
        }
        prefix[plen] = 0;
    }
    closedir(dd);
}

BrawlDisc *brawl_disc_open(const char *path, char *err, size_t errlen)
{
    if (is_dir(path)) return open_dir(path, err, errlen);
    FILE *f = fopen(path, "rb");
    if (!f) { snprintf(err, errlen, "cannot open %s", path); return NULL; }
    u8 hdr[0x20];
    size_t n = fread(hdr, 1, sizeof hdr, f);
    fclose(f);
    if (n == sizeof hdr && be_u32(hdr + 0x18) == WII_MAGIC)
        snprintf(err, errlen, "%s: this is an encrypted disc image, which the engine doesn't read; it reads an already-extracted "
                 "game folder (sys/ and files/)", path);
    else
        snprintf(err, errlen, "%s: not an extracted game folder (needs sys/boot.bin and files/)", path);
    return NULL;
}

void brawl_disc_close(BrawlDisc *d)
{
    if (!d) return;
    brawl_modfs_close(d->mod);
    free(d->dir);
    free(d);
}

const char *brawl_disc_game_id(const BrawlDisc *d) { return d->id; }
const char *brawl_disc_dir(const BrawlDisc *d) { return d->dir; }
int brawl_disc_revision(const BrawlDisc *d) { return d->rev; }

s64 brawl_disc_file_size(BrawlDisc *d, const char *path)
{
    FILE *f = dir_open(d, "files", path);
    if (f) {
        fseek(f, 0, SEEK_END);
        long n = ftell(f);
        fclose(f);
        return n;
    }
    return d->mod ? brawl_modfs_file_size(d->mod, path) : -1;
}

// A read that found nothing: the folder itself gone (its drive unplugged, moved or deleted) is a loss (sm_gamefile.h), said once;
// a file the folder simply lacks is not. A read that works while lost means the folder is back.
static void note_read(const BrawlDisc *d, bool ok)
{
    if (ok) {
        if (sm_gamefile_lost_now(SM_GAME_BRAWL)) sm_gamefile_found(SM_GAME_BRAWL);
        return;
    }
    char boot[1100];
    snprintf(boot, sizeof boot, "%s/sys/boot.bin", d->dir);
    if (!sm_gamefile_present(boot)) {   // (named by the folder the player added: the one holding DATA/ when that's the layout)
        char named[1100];
        snprintf(named, sizeof named, "%s", d->dir);
        const size_t n = strlen(named);
        if (n > 5 && !strcmp(named + n - 5, "/DATA")) named[n - 5] = 0;
        sm_gamefile_lost(SM_GAME_BRAWL, named, "the folder is gone");
    }
}

u8 *brawl_disc_read(BrawlDisc *d, const char *path, u32 *size)
{
    u8 *b = slurp(dir_open(d, "files", path), size);
    if (!b && d->mod) b = brawl_modfs_read(d->mod, path, size);
    note_read(d, b != NULL);
    return b;
}

u8 *brawl_disc_read_dol(BrawlDisc *d, u32 *size)
{
    u8 *b = slurp(dir_open(d, "sys", "main.dol"), size);
    note_read(d, b != NULL);
    return b;
}

u32 brawl_disc_mod_list(BrawlDisc *d, const char *dir, BrawlModEntry *out, u32 max, u32 *total)
{
    if (total) *total = 0;
    return d && d->mod ? brawl_modfs_list(d->mod, dir, out, max, total) : 0;
}

u8 *brawl_disc_mod_read_root(BrawlDisc *d, const char *path, u32 *size)
{
    if (size) *size = 0;
    return d && d->mod ? brawl_modfs_read_root(d->mod, path, size) : NULL;
}

const char *brawl_disc_mod_pack_dir(BrawlDisc *d)
{
    return d && d->mod ? brawl_modfs_pack_dir(d->mod) : "";
}

void brawl_disc_walk(BrawlDisc *d, void (*fn)(const char *path, u32 size, bool is_dir, void *user), void *user)
{
    char prefix[1024] = "";
    char root[1100];
    snprintf(root, sizeof root, "%s/files", d->dir);
    dir_walk(root, prefix, 0, fn, user);
}

// Open `path` under `root`, matching each component case-insensitively (the disc's names are case-insensitive).
static FILE *open_ci(const char *root, const char *path)
{
    char full[1024];
    snprintf(full, sizeof full, "%s/%s", root, path);
    FILE *f = fopen(full, "rb");
    if (f) return f;
    char dir[1024];
    snprintf(dir, sizeof dir, "%s", root);
    const char *p = path;
    while (*p) {
        const char *slash = strchr(p, '/');
        size_t len = slash ? (size_t)(slash - p) : strlen(p);
        DIR *d = opendir(dir);
        if (!d) return NULL;
        struct dirent *e;
        bool found = false;
        while ((e = readdir(d))) {
            if (strlen(e->d_name) == len && strncasecmp(e->d_name, p, len) == 0) {
                size_t n = strlen(dir);
                snprintf(dir + n, sizeof dir - n, "/%s", e->d_name);
                found = true;
                break;
            }
        }
        closedir(d);
        if (!found) return NULL;
        if (!slash) break;
        p = slash + 1;
    }
    return fopen(dir, "rb");
}

u64 brawl_fs_source(const BrawlFs *fs)
{
    return fs && fs->disc ? fs->disc->source : 0;
}

u8 *brawl_fs_read(const BrawlFs *fs, const char *path, u32 *size)
{
    while (*path == '/') path++;
    return fs->disc ? brawl_disc_read(fs->disc, path, size) : NULL;
}

bool brawl_fs_exists(const BrawlFs *fs, const char *path)
{
    while (*path == '/') path++;
    return fs->disc && brawl_disc_file_size(fs->disc, path) >= 0;
}

u8 *brawl_fs_read_dol(const BrawlFs *fs, u32 *size)
{
    return fs->disc ? brawl_disc_read_dol(fs->disc, size) : NULL;
}
