// sm_cache.c — see sm_cache.h. Importer-side I/O, never sim code.
#include "sm_cache.h"
#include "sm_path.h"

#include "sm_lock.h"
#include "sm_filepack.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#ifdef _WIN32
#include <direct.h>
#include <process.h>
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#define getpid _getpid
#define sm_mkdir(p) _mkdir(p)
#define lstat stat   // the cache holds no links of its own
#include <fcntl.h>
#include <io.h>
// rename() refuses an existing target on Windows. A POSIX-semantics rename (Windows 10 1709+, NTFS)
// replaces the entry even while readers have it open, as rename does elsewhere; otherwise (FAT/exFAT
// drives, older systems) MoveFileEx, retried briefly while another process holds the name. A write
// that still fails is dropped (logged once): a later run rebuilds the entry.
static int sm_replace(const char *from, const char *to)
{
    WCHAR wto[1300];
    int wn = MultiByteToWideChar(CP_ACP, 0, to, -1, wto, (int)(sizeof wto / sizeof wto[0]));
    if (wn > 0) {
        HANDLE h = CreateFileA(from, DELETE | SYNCHRONIZE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                               OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        if (h != INVALID_HANDLE_VALUE) {
            union { FILE_RENAME_INFO info; u8 bytes[sizeof(FILE_RENAME_INFO) + sizeof wto]; } r;
            memset(&r, 0, sizeof r);
            DWORD flags = 0x1u | 0x2u;   // FILE_RENAME_FLAG_REPLACE_IF_EXISTS | FILE_RENAME_FLAG_POSIX_SEMANTICS
            memcpy(&r.info, &flags, sizeof flags);
            r.info.FileNameLength = (DWORD)((wn - 1) * sizeof(WCHAR));
            memcpy(r.info.FileName, wto, (size_t)wn * sizeof(WCHAR));
            BOOL ok = SetFileInformationByHandle(h, (FILE_INFO_BY_HANDLE_CLASS)22 /* FileRenameInfoEx */, &r.info,
                                                 (DWORD)(sizeof r.info + (size_t)wn * sizeof(WCHAR)));
            CloseHandle(h);
            if (ok) return 0;
        }
    }
    for (int tries = 0; tries < 50; tries++) {
        if (MoveFileExA(from, to, MOVEFILE_REPLACE_EXISTING)) return 0;
        Sleep(2);
    }
    errno = EACCES;
    return -1;
}
// Entries are read with FILE_SHARE_DELETE, as POSIX readers behave: a writer may replace an entry
// another process is reading (that reader keeps the old bytes).
static FILE *open_entry(const char *path)
{
    HANDLE h = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return NULL;
    int fd = _open_osfhandle((intptr_t)h, _O_RDONLY | _O_BINARY);
    if (fd < 0) {
        CloseHandle(h);
        return NULL;
    }
    FILE *f = _fdopen(fd, "rb");
    if (!f) _close(fd);
    return f;
}
#define is_sep(c) ((c) == '/' || (c) == '\\')
#else
#include <unistd.h>
#define sm_mkdir(p) mkdir(p, 0755)
#define sm_replace(from, to) rename(from, to)
#define open_entry(path) fopen(path, "rb")
#define is_sep(c) ((c) == '/')
#endif

int sm_cache_rename(const char *from, const char *to) { return sm_replace(from, to); }


#ifndef SM_SOURCE_DIR
#define SM_SOURCE_DIR "."
#endif

#define SMC_MAGIC 0x31434D53u   // "SMC1"
#define SMC_FORMAT 1u
#define SMC_HEADER 48u
#define SMC_MAX_NAME 1024u

static double now_ms(void)
{
    struct timespec ts;
    timespec_get(&ts, TIME_UTC);
    return (double)ts.tv_sec * 1e3 + (double)ts.tv_nsec * 1e-6;
}

// --- root ------------------------------------------------------------------------------------------

static bool s_resolved;
static char s_root[1024];
static bool s_have_root;
static const char *s_set_root;
static int s_enabled = -1;   // -1: not decided ($SM_CACHE)
static SmCacheStats s_stats;
// The process-wide state here (root, enable flag, fingerprint memo, stats, temp-name counter) is
// shared by every game's importer thread: guarded by SM_LOCK_CACHE (sm_lock.h; a no-op single-threaded).
#define STAT(stmt) do { sm_lock(SM_LOCK_CACHE); stmt; sm_unlock(SM_LOCK_CACHE); } while (0)

static bool is_dir(const char *p)
{
    struct stat st;
    return stat(p, &st) == 0 && S_ISDIR(st.st_mode);
}

bool sm_cache_mkdirs(const char *dir)
{
    char p[1024];
    snprintf(p, sizeof p, "%s", dir);
    size_t n = strlen(p);
    while (n > 1 && is_sep(p[n - 1])) p[--n] = 0;
    char *from = p + 1;
#ifdef _WIN32
    // (a drive's letter is no folder to make: stat("D:") fails and _mkdir("D:") isn't EEXIST on every drive, which left a --cache-dir
    // on a second drive with the cache off)
    if (n >= 3 && p[1] == ':' && is_sep(p[2])) from = p + 3;
#endif
    for (char *s = from; *s; s++) {
        if (!is_sep(*s)) continue;
        char c = *s;
        *s = 0;
        if (!is_dir(p) && sm_mkdir(p) != 0 && errno != EEXIST) return false;
        *s = c;
    }
    return is_dir(p) || sm_mkdir(p) == 0 || is_dir(p);
}

// The platform's per-user cache folder: %LOCALAPPDATA%\smashengine\cache (Windows), ~/Library/Application
// Support/smashengine/cache (macOS), $XDG_CACHE_HOME/smashengine (else ~/.cache/smashengine) elsewhere.
static void platform_root(char *out, size_t n)
{
#ifdef _WIN32
    const char *lad = getenv("LOCALAPPDATA");
    snprintf(out, n, "%s/smashengine/cache", lad && *lad ? lad : ".");
#elif defined(__APPLE__)
    const char *home = getenv("HOME");
    snprintf(out, n, "%s/Library/Application Support/smashengine/cache", home && *home ? home : ".");
#else
    const char *xdg = getenv("XDG_CACHE_HOME"), *home = getenv("HOME");
    if (xdg && *xdg) snprintf(out, n, "%s/smashengine", xdg);
    else snprintf(out, n, "%s/.cache/smashengine", home && *home ? home : ".");
#endif
}

static bool try_root(const char *dir)
{
    if (!dir || !*dir || !sm_cache_mkdirs(dir)) return false;
    snprintf(s_root, sizeof s_root, "%s", dir);
    size_t n = strlen(s_root);
    while (n > 1 && is_sep(s_root[n - 1])) s_root[--n] = 0;
    return true;
}

static void resolve_locked(void);
static void resolve(void)
{
    sm_lock(SM_LOCK_CACHE);
    resolve_locked();
    sm_unlock(SM_LOCK_CACHE);
}

static void resolve_locked(void)
{
    if (s_resolved) return;
    s_resolved = true;
    const char *env = getenv("SM_CACHE_DIR");
    if (s_set_root) {
        s_have_root = try_root(s_set_root);
        if (!s_have_root) fprintf(stderr, "sm_cache: --cache-dir %s can't be created; cache off\n", s_set_root);
        return;
    }
    if (env && *env) {
        s_have_root = try_root(env);
        if (!s_have_root) fprintf(stderr, "sm_cache: $SM_CACHE_DIR %s can't be created; cache off\n", env);
        return;
    }
    // The platform's per-user cache folder: a packaged app always, and every Windows build. Never a path baked in from the
    // build machine (an old developer default resolved as C:\Volumes\... on a player's PC).
    if (sm_packaged()) {
        char dir[1024];
        platform_root(dir, sizeof dir);
        s_have_root = try_root(dir);
        if (!s_have_root) fprintf(stderr, "sm_cache: %s can't be created; cache off for this run\n", dir);
        return;
    }
#ifdef _WIN32
    {
        char dir[1024];
        platform_root(dir, sizeof dir);
        s_have_root = try_root(dir);
        if (!s_have_root) fprintf(stderr, "sm_cache: %s can't be created; cache off for this run\n", dir);
    }
#else
    // A build tree: the source tree's cache/ (gitignored). Developers point $SM_CACHE_DIR at a shared cache instead.
    const char *fallback = SM_SOURCE_DIR "/cache";
    s_have_root = try_root(fallback);
    if (s_have_root) fprintf(stderr, "sm_cache: $SM_CACHE_DIR not set; using %s\n", s_root);
    else fprintf(stderr, "sm_cache: %s is not usable; cache off for this run\n", fallback);
#endif
}

const char *sm_cache_root(void)
{
    resolve();
    sm_lock(SM_LOCK_CACHE);
    const char *r = s_have_root ? s_root : NULL;
    sm_unlock(SM_LOCK_CACHE);
    return r;
}

void sm_cache_set_root(const char *dir)
{
    sm_lock(SM_LOCK_CACHE);
    s_set_root = dir;
    s_resolved = false;
    sm_unlock(SM_LOCK_CACHE);
}

void sm_cache_set_enabled(bool on) { STAT(s_enabled = on); }

bool sm_cache_enabled(void)
{
    sm_lock(SM_LOCK_CACHE);
    if (s_enabled < 0) {
        const char *e = getenv("SM_CACHE");
        s_enabled = !(e && (!strcmp(e, "off") || !strcmp(e, "0")));
    }
    bool on = s_enabled;
    sm_unlock(SM_LOCK_CACHE);
    return on && sm_cache_root() != NULL;
}

const char *sm_cache_path(char *out, size_t n, const char *rel)
{
    const char *r = sm_cache_root();
    if (!r) return NULL;
    if (rel && *rel) snprintf(out, n, "%s/%s", r, rel);
    else snprintf(out, n, "%s", r);
    return out;
}

const char *sm_cache_default_dir(int k, const char *rel)
{
    static char buf[8][1024];
    char *out = buf[k & 7];
    if (!sm_cache_path(out, sizeof buf[0], rel)) snprintf(out, sizeof buf[0], "cache/%s", rel);
    return out;
}

bool sm_cache_arg(int argc, char **argv, int *i)
{
    const char *o = argv[*i];
    if (!strcmp(o, "--no-cache")) {
        sm_cache_set_enabled(false);
        return true;
    }
    if (!strcmp(o, "--cache-dir") && *i + 1 < argc) {
        sm_cache_set_root(argv[++*i]);
        return true;
    }
    return false;
}

// --- source identity -------------------------------------------------------------------------------

u64 sm_cache_mix_str(u64 source, const char *s) { return sm_hash64(s, s ? strlen(s) : 0, source ^ 0x534D4353ull); }

#define FP_MEMO 16
static struct { char path[512]; u64 id, fp; } s_fp[FP_MEMO];   // (id: the stat identity it was taken at)
static int s_nfp;

static bool read_at(FILE *f, u64 off, void *buf, size_t n)
{
#ifdef _WIN32
    if (_fseeki64(f, (long long)off, SEEK_SET)) return false;
#else
    if (fseeko(f, (off_t)off, SEEK_SET)) return false;
#endif
    return fread(buf, 1, n, f) == n;
}

static u64 fingerprint_content(const char *path, u64 size);

u64 sm_cache_fingerprint_content(const char *path)
{
    struct stat st;
    if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) return 0;
    return fingerprint_content(path, (u64)st.st_size);
}

// The fingerprint is remembered in the cache ("sources/fingerprint"), keyed by the file's path and
// its stat identity (size, modification time, device, inode), so a later run skips the sampled
// reads (dozens of random reads across a disc image, a few hundred ms on a USB drive when the
// OS hasn't cached them) unless the file was touched.
u64 sm_cache_fingerprint_file(const char *path)
{
    if (!sm_cache_enabled()) return 0;
    // The stat identity first, every call: a file replaced at the same path (another copy dropped over it while the program runs)
    // is fingerprinted again, never answered from the memo of the one it replaced.
    struct stat st;
    if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) return 0;
#if defined(__APPLE__)
    u64 mt[2] = { (u64)st.st_mtimespec.tv_sec, (u64)st.st_mtimespec.tv_nsec };
#elif defined(_WIN32)
    u64 mt[2] = { (u64)st.st_mtime, 0 };
#else
    u64 mt[2] = { (u64)st.st_mtim.tv_sec, (u64)st.st_mtim.tv_nsec };
#endif
    u64 id[5] = { (u64)st.st_size, mt[0], mt[1], (u64)st.st_dev, (u64)st.st_ino };
    const u64 idh = sm_hash64(id, sizeof id, 0x46505354ull);
    int slot = -1;
    sm_lock(SM_LOCK_CACHE);
    for (int i = 0; i < s_nfp; i++)
        if (!strcmp(s_fp[i].path, path)) {
            if (s_fp[i].id == idh) {
                u64 fp = s_fp[i].fp;
                sm_unlock(SM_LOCK_CACHE);
                return fp;
            }
            slot = i;   // (the path's file changed: its slot is taken again below)
        }
    sm_unlock(SM_LOCK_CACHE);
    SmCacheKey k = { "sources", "fingerprint", path, idh, 1 };
    u8 *b;
    size_t n;
    u64 h = 0;
    if (sm_cache_get(&k, &b, &n)) {
        if (n == 8) memcpy(&h, b, 8);
        free(b);
    }
    if (!h) {
        h = fingerprint_content(path, (u64)st.st_size);
        if (h) sm_cache_put(&k, &h, 8);
    }
    sm_lock(SM_LOCK_CACHE);
    if (h && slot < 0 && s_nfp < FP_MEMO) slot = s_nfp++, snprintf(s_fp[slot].path, sizeof s_fp[0].path, "%s", path);
    if (h && slot >= 0) s_fp[slot].id = idh, s_fp[slot].fp = h;
    sm_unlock(SM_LOCK_CACHE);
    return h;
}

// sm_cache_file_hash's memo: grown as needed (a theme library names some hundred files).
typedef struct FileHashMemo { char path[1024]; u64 seed, id, hash, size; } FileHashMemo;
static FileHashMemo *s_fh;
static int s_nfh, s_capfh;

static bool file_hash_read(const char *path, u64 seed, u64 *hash, u64 *size)
{
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    bool ok = fseek(f, 0, SEEK_END) == 0;
    const long n = ok ? ftell(f) : -1;
    ok = ok && n >= 0 && fseek(f, 0, SEEK_SET) == 0;
    u8 *b = ok ? malloc((size_t)n + 1) : NULL;
    ok = b && fread(b, 1, (size_t)n, f) == (size_t)n;
    fclose(f);
    if (ok) *hash = sm_hash64(b, (size_t)n, seed), *size = (u64)n;
    free(b);
    if (ok) STAT(s_stats.files_hashed++);
    return ok;
}

void sm_cache_file_hash_forget(void)
{
    sm_lock(SM_LOCK_CACHE);
    s_nfh = 0;
    sm_unlock(SM_LOCK_CACHE);
}

// A packed file's bytes hashed as file_hash_read hashes the loose file's: the same hash either way (a theme's file in a bundle's
// pack and in a checkout agree).
static bool packed_hash_read(const char *path, u64 seed, u64 *hash, u64 *size)
{
    size_t n = 0;
    u8 *b = smfile_read(path, &n);
    if (!b) return false;
    *hash = sm_hash64(b, n, seed), *size = (u64)n;
    free(b);
    STAT(s_stats.files_hashed++);
    return true;
}

bool sm_cache_file_hash(const char *path, u64 seed, u64 *hash, u64 *size)
{
    *hash = 0, *size = 0;
    struct stat st;
    char pack[1024];
    u64 esize = 0;
    s64 emtime = 0;
    bool packed = false;
    if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)) {   // (no loose file: one in a pack, sm_filepack.h, identified by the pack's stat and its entry)
        if (!smfile_packed(path, pack, sizeof pack) || stat(pack, &st) != 0 || !smfile_stat(path, &esize, &emtime)) return false;
        packed = true;
    }
    const u64 want = packed ? esize : (u64)st.st_size;
#if defined(__APPLE__)
    u64 mt[2] = { (u64)st.st_mtimespec.tv_sec, (u64)st.st_mtimespec.tv_nsec };
#elif defined(_WIN32)
    u64 mt[2] = { (u64)st.st_mtime, 0 };
#else
    u64 mt[2] = { (u64)st.st_mtim.tv_sec, (u64)st.st_mtim.tv_nsec };
#endif
    const u64 sid[6] = { (u64)st.st_size, mt[0], mt[1], (u64)st.st_dev, (u64)st.st_ino, seed };
    u64 id = sm_hash64(sid, sizeof sid, 0x46485354ull);
    if (packed) {
        const u64 e[2] = { esize, (u64)emtime };
        id = sm_hash64(e, sizeof e, id);
    }
    sm_lock(SM_LOCK_CACHE);
    for (int i = 0; i < s_nfh; i++)
        if (s_fh[i].id == id && s_fh[i].seed == seed && !strcmp(s_fh[i].path, path)) {
            *hash = s_fh[i].hash, *size = s_fh[i].size;
            sm_unlock(SM_LOCK_CACHE);
            return true;
        }
    sm_unlock(SM_LOCK_CACHE);
    bool ok = false;
    const bool cached = sm_cache_enabled();
    SmCacheKey k = { "sources", "filehash", path, id, 1 };
    if (cached) {
        u8 *b;
        size_t n;
        if (sm_cache_get(&k, &b, &n)) {
            if (n == 16) memcpy(hash, b, 8), memcpy(size, b + 8, 8), ok = *size == want;
            free(b);
        }
    }
    if (!ok) {
        ok = packed ? packed_hash_read(path, seed, hash, size) : file_hash_read(path, seed, hash, size);
        if (ok && cached && *size == want) {
            u8 v[16];
            memcpy(v, hash, 8), memcpy(v + 8, size, 8);
            sm_cache_put(&k, v, sizeof v);
        }
    }
    if (!ok) return *hash = 0, *size = 0, false;
    sm_lock(SM_LOCK_CACHE);
    if (s_nfh == s_capfh) {
        const int cap = s_capfh ? s_capfh * 2 : 64;
        FileHashMemo *g = realloc(s_fh, (size_t)cap * sizeof *g);
        if (g) s_fh = g, s_capfh = cap;
    }
    if (s_nfh < s_capfh && strlen(path) < sizeof s_fh[0].path) {
        FileHashMemo *e = &s_fh[s_nfh++];
        snprintf(e->path, sizeof e->path, "%s", path);
        e->seed = seed, e->id = id, e->hash = *hash, e->size = *size;
    }
    sm_unlock(SM_LOCK_CACHE);
    return true;
}

static u64 fingerprint_content(const char *path, u64 size)
{
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    u64 h = sm_hash64(&size, sizeof size, 0x46505254ull);
    const size_t head = 1u << 20, tail = 64u << 10, blk = 4096;
    u8 *buf = malloc(head);
    bool ok = buf != NULL;
    if (ok && size <= (64ull << 20)) {
        for (u64 off = 0; ok && off < size; off += head) {
            size_t n = size - off < head ? (size_t)(size - off) : head;
            ok = read_at(f, off, buf, n);
            if (ok) h = sm_hash64(buf, n, h);
        }
    } else if (ok) {
        ok = read_at(f, 0, buf, head);
        if (ok) h = sm_hash64(buf, head, h);
        for (u64 i = 0; ok && i < 64; i++) {
            u64 off = head + (size - head - tail - blk) / 63 * i;
            ok = read_at(f, off, buf, blk);
            if (ok) h = sm_hash64(buf, blk, h ^ off);
        }
        if (ok) ok = read_at(f, size - tail, buf, tail);
        if (ok) h = sm_hash64(buf, tail, h);
    }
    free(buf);
    fclose(f);
    if (!ok) return 0;
    return h ? h : 1;
}

// --- keyed blobs -----------------------------------------------------------------------------------

static void put32(u8 *p, u32 v) { for (int i = 0; i < 4; i++) p[i] = (u8)(v >> (8 * i)); }
static void put64(u8 *p, u64 v) { for (int i = 0; i < 8; i++) p[i] = (u8)(v >> (8 * i)); }
static u32 get32(const u8 *p) { u32 v = 0; for (int i = 0; i < 4; i++) v |= (u32)p[i] << (8 * i); return v; }
static u64 get64(const u8 *p) { u64 v = 0; for (int i = 0; i < 8; i++) v |= (u64)p[i] << (8 * i); return v; }

static size_t key_name(const SmCacheKey *k, char *out, size_t n)
{
    int w = snprintf(out, n, "%s/%s/%s", k->game ? k->game : "", k->kind ? k->kind : "", k->item ? k->item : "");
    return w < 0 ? 0 : (size_t)w < n ? (size_t)w : n - 1;
}

static u64 key_hash(const SmCacheKey *k)
{
    char name[SMC_MAX_NAME];
    size_t n = key_name(k, name, sizeof name);
    u64 h = sm_hash64(name, n, 0x534D434Bull);
    u64 v[3] = { k->source, k->version, SMC_FORMAT };
    return sm_hash64(v, sizeof v, h);
}

// A file-name-safe form of the item: [A-Za-z0-9._-] kept, the rest '_', at most 80 characters.
static void sanitize(const char *s, char *out, size_t n)
{
    size_t j = 0;
    for (; s && *s && j + 1 < n && j < 80; s++) {
        char c = *s;
        bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '-' || c == '_';
        out[j++] = ok ? c : '_';
    }
    if (!j) out[j++] = '_';
    out[j] = 0;
}

static bool dir_of(const SmCacheKey *k, char *out, size_t n)
{
    const char *r = sm_cache_root();
    if (!r) return false;
    char g[64], kd[64];
    sanitize(k->game, g, sizeof g);
    sanitize(k->kind, kd, sizeof kd);
    snprintf(out, n, "%s/%s/%s", r, g, kd);
    return true;
}

const char *sm_cache_entry_path(const SmCacheKey *k, char *out, size_t n)
{
    char dir[1024], item[96];
    if (!dir_of(k, dir, sizeof dir)) return NULL;
    sanitize(k->item, item, sizeof item);
    snprintf(out, n, "%s/%s.%016llx.smc", dir, item, (unsigned long long)key_hash(k));
    return out;
}

// Reads and checks the header and name; leaves f at the payload. 0 ok, else a reason.
static const char *read_header(FILE *f, u64 file_size, char *name, size_t namelen, u64 *khash, u64 *source, u32 *version,
                               u64 *plen, u64 *phash)
{
    u8 h[SMC_HEADER];
    if (fread(h, 1, sizeof h, f) != sizeof h) return "short header";
    if (get32(h) != SMC_MAGIC) return "not a cache entry";
    if (get32(h + 4) != SMC_FORMAT) return "other format version";
    *khash = get64(h + 8);
    *source = get64(h + 16);
    *version = get32(h + 24);
    u32 nl = get32(h + 28);
    *plen = get64(h + 32);
    *phash = get64(h + 40);
    if (nl >= SMC_MAX_NAME || nl >= namelen) return "bad name length";
    if (fread(name, 1, nl, f) != nl) return "short name";
    name[nl] = 0;
    if ((u64)SMC_HEADER + nl + *plen != file_size) return "truncated or padded";
    return NULL;
}

static u64 file_size_of(FILE *f)
{
    struct stat st;
    return fstat(fileno(f), &st) == 0 ? (u64)st.st_size : 0;
}

bool sm_cache_get(const SmCacheKey *k, u8 **bytes, size_t *len)
{
    *bytes = NULL;
    *len = 0;
    if (!sm_cache_enabled()) return false;
    char path[1200];
    if (!sm_cache_entry_path(k, path, sizeof path)) return false;
    double t0 = now_ms();
    FILE *f = open_entry(path);
    if (!f) {
        STAT(s_stats.misses++);
        return false;
    }
    char name[SMC_MAX_NAME], want[SMC_MAX_NAME];
    key_name(k, want, sizeof want);
    u64 kh, src, plen, ph;
    u32 ver;
    const char *why = read_header(f, file_size_of(f), name, sizeof name, &kh, &src, &ver, &plen, &ph);
    if (!why && (kh != key_hash(k) || src != k->source || ver != k->version || strcmp(name, want))) why = "key mismatch";
    u8 *p = NULL;
    if (!why && plen > (u64)SIZE_MAX - 1) why = "too large";
    if (!why) {
        p = malloc(plen ? (size_t)plen : 1);
        if (!p) why = "out of memory";
        else if (fread(p, 1, (size_t)plen, f) != plen) why = "short payload";
        else if (sm_hash64(p, (size_t)plen, 0x534D4350ull) != ph) why = "checksum mismatch";
    }
    fclose(f);
    if (why) {
        free(p);
        STAT(s_stats.rejected++);
        fprintf(stderr, "sm_cache: %s: %s; rebuilding\n", path, why);
        return false;
    }
    STAT(s_stats.hits++; s_stats.bytes_read += plen; s_stats.read_ms += now_ms() - t0);
    *bytes = p;
    *len = (size_t)plen;
    return true;
}

bool sm_cache_has(const SmCacheKey *k, size_t *len)
{
    if (len) *len = 0;
    if (!sm_cache_enabled()) return false;
    char path[1200];
    if (!sm_cache_entry_path(k, path, sizeof path)) return false;
    FILE *f = open_entry(path);
    if (!f) return false;
    char name[SMC_MAX_NAME], want[SMC_MAX_NAME];
    key_name(k, want, sizeof want);
    u64 kh, src, plen, ph;
    u32 ver;
    const char *why = read_header(f, file_size_of(f), name, sizeof name, &kh, &src, &ver, &plen, &ph);
    fclose(f);
    if (why || kh != key_hash(k) || src != k->source || ver != k->version || strcmp(name, want)) return false;
    if (len) *len = (size_t)plen;
    return true;
}

bool sm_cache_put(const SmCacheKey *k, const void *bytes, size_t len)
{
    if (!sm_cache_enabled()) return false;
    char dir[1024], path[1200], tmp[1300], name[SMC_MAX_NAME];
    if (!dir_of(k, dir, sizeof dir) || !sm_cache_entry_path(k, path, sizeof path)) return false;
    double t0 = now_ms();
    static bool s_warned;
    if (!sm_cache_mkdirs(dir)) {
        STAT(s_stats.write_failures++);
        if (!s_warned) fprintf(stderr, "sm_cache: can't create %s: %s\n", dir, strerror(errno));
        s_warned = true;
        return false;
    }
    static u32 s_counter;
    u32 counter;
    STAT(counter = s_counter++);
    snprintf(tmp, sizeof tmp, "%s.tmp.%ld.%u", path, (long)getpid(), counter);
    size_t nl = key_name(k, name, sizeof name);
    u8 h[SMC_HEADER];
    put32(h, SMC_MAGIC);
    put32(h + 4, SMC_FORMAT);
    put64(h + 8, key_hash(k));
    put64(h + 16, k->source);
    put32(h + 24, k->version);
    put32(h + 28, (u32)nl);
    put64(h + 32, (u64)len);
    put64(h + 40, sm_hash64(bytes, len, 0x534D4350ull));
    FILE *f = fopen(tmp, "wb");
    bool ok = f && fwrite(h, 1, sizeof h, f) == sizeof h && fwrite(name, 1, nl, f) == nl && (!len || fwrite(bytes, 1, len, f) == len);
    if (f && fclose(f) != 0) ok = false;
    if (ok && sm_replace(tmp, path) != 0) {
        // Some file systems refuse to rename over an existing file: remove it first. A reader that
        // already opened the old one keeps reading it; one that opens in between misses and rebuilds.
        remove(path);
        ok = sm_replace(tmp, path) == 0;
    }
    if (!ok) {
        if (!s_warned) fprintf(stderr, "sm_cache: can't write %s: %s\n", path, strerror(errno));
        s_warned = true;
        remove(tmp);
        STAT(s_stats.write_failures++);
        return false;
    }
    STAT(s_stats.writes++; s_stats.bytes_written += len; s_stats.write_ms += now_ms() - t0);
    return true;
}

bool sm_cache_get_or_build(const SmCacheKey *k, SmCacheBuildFn build, void *user, u8 **bytes, size_t *len, bool *hit,
                           char *err, size_t errlen)
{
    if (hit) *hit = false;
    if (sm_cache_get(k, bytes, len)) {
        if (hit) *hit = true;
        return true;
    }
    double t0 = now_ms();
    SmWriter w = { 0 };
    if (err && errlen) err[0] = 0;
    if (!build(user, &w, err, errlen)) {
        free(w.buf);
        STAT(s_stats.build_failures++);
        *bytes = NULL;
        *len = 0;
        return false;
    }
    STAT(s_stats.builds++; s_stats.build_ms += now_ms() - t0);
    sm_cache_put(k, w.buf, w.len);
    *bytes = w.buf ? w.buf : malloc(1);
    *len = w.len;
    return true;
}

bool sm_cache_remove(const SmCacheKey *k)
{
    char path[1200];
    return sm_cache_entry_path(k, path, sizeof path) && remove(path) == 0;
}

// The entry's stored name ("game/kind/item"), its size and modification time; false if it isn't a readable entry.
static bool entry_name(const char *path, char *name, size_t n, u64 *size, f64 *mtime)
{
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    struct stat st;
    const bool have = fstat(fileno(f), &st) == 0;
    u64 khash, source, plen, phash;
    u32 version;
    const bool ok = have && !read_header(f, (u64)st.st_size, name, n, &khash, &source, &version, &plen, &phash);
    fclose(f);
    if (ok) *size = (u64)st.st_size, *mtime = (f64)st.st_mtime;
    return ok;
}

// "<item>.<16 hex>.smc": the file names one sanitized item's entries take (sm_cache_entry_path).
static bool entry_file_of(const char *file, const char *item, size_t il)
{
    const size_t n = strlen(file);
    if (n != il + 1 + 16 + 4 || strncmp(file, item, il) || file[il] != '.' || strcmp(file + n - 4, ".smc")) return false;
    for (size_t i = il + 1; i < il + 17; i++)
        if (!((file[i] >= '0' && file[i] <= '9') || (file[i] >= 'a' && file[i] <= 'f'))) return false;
    return true;
}

bool sm_cache_put_sole(const SmCacheKey *k, const void *bytes, size_t len, u32 *removed)
{
    if (removed) *removed = 0;
    if (!sm_cache_put(k, bytes, len)) return false;
    char dir[1024], path[1200], item[96], name[SMC_MAX_NAME], want[SMC_MAX_NAME];
    if (!dir_of(k, dir, sizeof dir) || !sm_cache_entry_path(k, path, sizeof path)) return true;
    sanitize(k->item, item, sizeof item);
    key_name(k, want, sizeof want);
    const char *mine = strrchr(path, '/') + 1;
    const size_t il = strlen(item);
    DIR *d = opendir(dir);
    if (!d) return true;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (!entry_file_of(e->d_name, item, il) || !strcmp(e->d_name, mine)) continue;
        char p[1300];
        u64 size;
        f64 mtime;
        snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
        if (entry_name(p, name, sizeof name, &size, &mtime) && !strcmp(name, want) && remove(p) == 0 && removed) (*removed)++;
    }
    closedir(d);
    return true;
}

typedef struct PruneEnt {
    char name[SMC_MAX_NAME];
    char file[128];
    u64 size;
    f64 mtime;
} PruneEnt;

static int prune_cmp(const void *a, const void *b)
{
    const PruneEnt *x = a, *y = b;
    const int c = strcmp(x->name, y->name);
    return c ? c : x->mtime > y->mtime ? -1 : x->mtime < y->mtime ? 1 : strcmp(x->file, y->file);   // (newest first)
}

bool sm_cache_prune_kind(const char *game, const char *kind, u32 *removed, u64 *bytes)
{
    return sm_cache_prune_kind_ex(game, kind, false, removed, bytes);
}

bool sm_cache_prune_kind_ex(const char *game, const char *kind, bool dry, u32 *removed, u64 *bytes)
{
    if (removed) *removed = 0;
    if (bytes) *bytes = 0;
    char dir[1024];
    if (!dir_of(&(SmCacheKey){ game, kind, "", 0, 0 }, dir, sizeof dir)) return false;
    DIR *d = opendir(dir);
    if (!d) return false;
    PruneEnt *v = NULL;
    size_t n = 0, cap = 0;
    struct dirent *e;
    while ((e = readdir(d))) {
        const size_t fl = strlen(e->d_name);
        if (fl < 22 || fl >= sizeof v->file || strcmp(e->d_name + fl - 4, ".smc")) continue;
        if (n == cap) {
            cap = cap ? cap * 2 : 256;
            PruneEnt *nv = realloc(v, cap * sizeof *v);
            if (!nv) break;
            v = nv;
        }
        char p[1300];
        snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
        if (!entry_name(p, v[n].name, sizeof v[n].name, &v[n].size, &v[n].mtime)) continue;   // (not an entry, or a damaged one: left alone)
        snprintf(v[n].file, sizeof v[n].file, "%s", e->d_name);
        n++;
    }
    closedir(d);
    if (n) qsort(v, n, sizeof *v, prune_cmp);
    for (size_t i = 1; i < n; i++) {
        if (strcmp(v[i].name, v[i - 1].name)) continue;   // (the newest of each name is kept)
        char p[1300];
        snprintf(p, sizeof p, "%s/%s", dir, v[i].file);
        if (dry || remove(p) == 0) {
            if (removed) (*removed)++;
            if (bytes) *bytes += v[i].size;
        }
    }
    free(v);
    return true;
}

SmCacheStats sm_cache_stats(void)
{
    SmCacheStats st;
    STAT(st = s_stats);
    return st;
}
void sm_cache_stats_reset(void) { STAT(memset(&s_stats, 0, sizeof s_stats)); }

// --- walking -------------------------------------------------------------------------------------------

static bool key_file(const char *name)
{
    size_t n = strlen(name);
    if (!strcmp(name, "keys.txt")) return true;
    if (n >= 5 && !strcmp(name + n - 5, ".keys")) return true;
    if (n >= 4 && !strcmp(name + n - 4, ".key")) return true;
    return false;
}

static void walk(const char *dir, size_t rootlen, SmCacheWalkFn fn, void *user, int depth)
{
    if (depth > 32) return;
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        if (key_file(e->d_name)) continue;
        char p[2048];
        snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
        struct stat st;
        if (lstat(p, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) walk(p, rootlen, fn, user, depth + 1);
        else if (S_ISREG(st.st_mode)) fn(p, p + rootlen + 1, (u64)st.st_size, (f64)st.st_mtime, user);
    }
    closedir(d);
}

bool sm_cache_walk(const char *sub, SmCacheWalkFn fn, void *user)
{
    const char *r = sm_cache_root();
    if (!r) return false;
    char dir[1200];
    if (sub && *sub) snprintf(dir, sizeof dir, "%s/%s", r, sub);
    else snprintf(dir, sizeof dir, "%s", r);
    walk(dir, strlen(r), fn, user, 0);
    return true;
}

