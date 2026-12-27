// ult_fs.c — see ult_fs.h. Importer code (file I/O and a child process), never sim code.
#include "ult_fs.h"


#include <dirent.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "sm_cache.h"   // sm_cache_mkdirs
#include "sm_gamefile.h"
#include "sm_lock.h"
#include "sm_path.h"

#ifndef SM_SOURCE_DIR
#define SM_SOURCE_DIR "."
#endif

#ifdef _WIN32
#define ULTX_EXE "ultx.exe"
#else
#define ULTX_EXE "ultx"
#endif

struct UltFs {
    char arc[1024], cache[1024], ultx[1024];
    bool have_arc;
    u32 n_cache, n_extracted;
    // the paths an extraction found nothing at (hashed): asked for again they aren't, so a fighter whose motion list
    // names hundreds of files the archive lacks there (Ultimate Kirby's copy abilities: 780 motions) doesn't run
    // ultx once per file on every load (that was ~2 minutes a match). Kept across processes in the cache's miss
    // file (MISS_FILE), for this archive and this ultx only.
    u64 *miss;
    u32 nmiss, cap_miss;
    char miss_key[160];      // the miss file's first line for this archive and ultx ("" without an archive)
    char miss_path[1100];    // the miss file (MISS_FILE)
    bool miss_file_ok;       // the miss file on disk starts with that line (else the first new miss rewrites it)
    // each extracted file's size as ultx reported it (SIZE_FILE): a cached copy of another size (cut short by a run killed part
    // way, a full disk, or damage) is not trusted: it is deleted and extracted again. Open addressing on the path hash (0: free).
    u64 *size_key;
    u32 *size_val;
    u32 nsize, cap_size;
    char size_path[1100];
    atomic_flag size_lock;
};

// The misses of earlier processes (2026-11-21, docs/PLAYTEST.md "Our app's load"): each start of the app built every
// Ultimate stage for the content table and ran ultx once for each of the 28 stage files the archive lacks (about 160 ms
// a run: 4.2 s of a 7.7 s start), and Final Destination's model ten times more. The file is "<key>\n", then one
// 16-digit hex hash a line; the key holds data.arc's and ultx's sizes and modification times, so another archive or
// another ultx (which may find more files) has a file of its own, named by the key's hash. Each line is appended whole,
// so processes sharing a cache only add to it.
#define MISS_FILE ".ultx_missing_%016llx"

static bool miss_has(const UltFs *fs, const char *path)
{
    u64 h = sm_hash64(path, strlen(path), 0x4D495353ull);
    for (u32 i = 0; i < fs->nmiss; i++)
        if (fs->miss[i] == h) return true;
    return false;
}

static void miss_push(UltFs *fs, u64 h)
{
    if (fs->nmiss == fs->cap_miss) {
        u32 cap = fs->cap_miss ? fs->cap_miss * 2 : 256;
        u64 *m = realloc(fs->miss, sizeof *m * cap);
        if (!m) return;
        fs->miss = m, fs->cap_miss = cap;
    }
    fs->miss[fs->nmiss++] = h;
}

// The miss file's key: data.arc's and ultx's sizes and modification times (false: either can't be read).
static bool miss_key(const UltFs *fs, char *out, size_t n)
{
    struct stat a, u;
    if (stat(fs->arc, &a) != 0 || stat(fs->ultx, &u) != 0) return false;
    snprintf(out, n, "ultx-missing 1 arc %lld %lld ultx %lld %lld", (long long)a.st_size, (long long)a.st_mtime,
             (long long)u.st_size, (long long)u.st_mtime);
    return true;
}

static void miss_load(UltFs *fs)
{
    if (!fs->have_arc || !miss_key(fs, fs->miss_key, sizeof fs->miss_key)) {
        fs->miss_key[0] = 0;
        return;
    }
    char line[200];
    snprintf(fs->miss_path, sizeof fs->miss_path, "%s/" MISS_FILE, fs->cache,
             (unsigned long long)sm_hash64(fs->miss_key, strlen(fs->miss_key), 0x4D495353ull));
    FILE *f = fopen(fs->miss_path, "r");
    if (!f) return;
    const size_t kl = strlen(fs->miss_key);
    if (fgets(line, sizeof line, f) && !strncmp(line, fs->miss_key, kl) && line[kl] == '\n') {
        fs->miss_file_ok = true;
        while (fgets(line, sizeof line, f)) {
            char *end = NULL;
            u64 h = strtoull(line, &end, 16);
            if (end == line + 16 && *end == '\n') miss_push(fs, h);   // (a line cut short is left out)
        }
    }
    fclose(f);
}

// A miss kept for later processes too.
static void miss_save(UltFs *fs, u64 h)
{
    if (!fs->miss_key[0]) return;
    char line[40];
    FILE *f = fopen(fs->miss_path, fs->miss_file_ok ? "a" : "w");
    if (!f) return;
    if (!fs->miss_file_ok) fprintf(f, "%s\n", fs->miss_key);
    fs->miss_file_ok = true;
    snprintf(line, sizeof line, "%016llx\n", (unsigned long long)h);
    fputs(line, f);
    fclose(f);
}

// persist: an extraction's verdict on the file (a batch run that succeeded), kept for later processes too; a single
// file's failed extraction (a streamed file) stays this process's, as it may have been ultx failing.
// --- extracted sizes (2026-12-26, FRONTEND "Game files and cache files going missing") ---------------------------------------
// SIZE_FILE is "<key>\n" (the miss file's key), then "<16-digit path hash> <size in hex>" a line, appended whole. A file
// extracted before the list existed has no size in it: only an empty copy of it is refused.
#define SIZE_FILE ".ultx_sizes_%016llx"

static u64 size_hash(const char *path)
{
    const u64 h = sm_hash64(path, strlen(path), 0x53495A45ull);
    return h ? h : 1;
}

static void size_put_locked(UltFs *fs, u64 h, u32 v)
{
    if ((fs->nsize + 1) * 2 > fs->cap_size) {
        const u32 cap = fs->cap_size ? fs->cap_size * 2 : 4096;
        u64 *k = calloc(cap, sizeof *k);
        u32 *val = calloc(cap, sizeof *val);
        if (!k || !val) { free(k), free(val); return; }
        for (u32 i = 0; i < fs->cap_size; i++)
            if (fs->size_key[i]) {
                u32 j = (u32)fs->size_key[i] & (cap - 1);
                while (k[j]) j = (j + 1) & (cap - 1);
                k[j] = fs->size_key[i], val[j] = fs->size_val[i];
            }
        free(fs->size_key), free(fs->size_val);
        fs->size_key = k, fs->size_val = val, fs->cap_size = cap;
    }
    u32 j = (u32)h & (fs->cap_size - 1);
    while (fs->size_key[j] && fs->size_key[j] != h) j = (j + 1) & (fs->cap_size - 1);
    if (!fs->size_key[j]) fs->nsize++;
    fs->size_key[j] = h, fs->size_val[j] = v;
}

static bool size_get(UltFs *fs, const char *path, u32 *v)
{
    const u64 h = size_hash(path);
    bool got = false;
    while (atomic_flag_test_and_set_explicit(&fs->size_lock, memory_order_acquire)) {}
    if (fs->cap_size) {
        u32 j = (u32)h & (fs->cap_size - 1);
        while (fs->size_key[j] && fs->size_key[j] != h) j = (j + 1) & (fs->cap_size - 1);
        if (fs->size_key[j]) *v = fs->size_val[j], got = true;
    }
    atomic_flag_clear_explicit(&fs->size_lock, memory_order_release);
    return got;
}

// A size ultx just reported (or a file it just wrote), kept for later processes too.
static void size_note(UltFs *fs, const char *path, u64 size)
{
    if (size > 0xFFFFFFFFull) return;
    const u64 h = size_hash(path);
    u32 old = 0;
    if (size_get(fs, path, &old) && old == (u32)size) return;
    while (atomic_flag_test_and_set_explicit(&fs->size_lock, memory_order_acquire)) {}
    size_put_locked(fs, h, (u32)size);
    if (fs->size_path[0]) {
        FILE *f = fopen(fs->size_path, "a");
        if (f) {
            char line[40];
            snprintf(line, sizeof line, "%016llx %x\n", (unsigned long long)h, (unsigned)size);
            fputs(line, f);
            fclose(f);
        }
    }
    atomic_flag_clear_explicit(&fs->size_lock, memory_order_release);
}

static void size_load(UltFs *fs)
{
    if (!fs->miss_key[0]) return;
    snprintf(fs->size_path, sizeof fs->size_path, "%s/" SIZE_FILE, fs->cache,
             (unsigned long long)sm_hash64(fs->miss_key, strlen(fs->miss_key), 0x53495A45ull));
    char line[200];
    FILE *f = fopen(fs->size_path, "r");
    const size_t kl = strlen(fs->miss_key);
    if (f && fgets(line, sizeof line, f) && !strncmp(line, fs->miss_key, kl) && line[kl] == '\n') {
        while (fgets(line, sizeof line, f)) {
            char *end = NULL, *e2 = NULL;
            const u64 h = strtoull(line, &end, 16);
            if (end != line + 16 || *end != ' ') continue;
            const unsigned long v = strtoul(end + 1, &e2, 16);
            if (e2 > end + 1 && *e2 == '\n' && h) size_put_locked(fs, h, (u32)v);   // (a line cut short is left out)
        }
        fclose(f);
        return;
    }
    if (f) fclose(f);
    if ((f = fopen(fs->size_path, "w"))) fprintf(f, "%s\n", fs->miss_key), fclose(f);   // (new, or another key's: started again)
}

static void miss_add(UltFs *fs, const char *path, bool persist)
{
    if (miss_has(fs, path)) return;
    u64 h = sm_hash64(path, strlen(path), 0x4D495353ull);
    miss_push(fs, h);
    if (persist) miss_save(fs, h);
}

static bool exists(const char *p)
{
    struct stat st;
    return stat(p, &st) == 0 && S_ISREG(st.st_mode);
}

static void mkdir_p(const char *dir) { sm_cache_mkdirs(dir); }

// Whether data.arc is there to extract from. Gone (its drive unplugged, the folder moved or deleted) is a loss (sm_gamefile.h), said
// once: no ultx runs then (each would fail), and nothing it would have reported is remembered as missing from the archive. Back,
// the loss clears.
static bool arc_here(UltFs *fs)
{
    if (!fs->have_arc) return false;
    if (!exists(fs->arc)) {
        sm_gamefile_lost(SM_GAME_ULTIMATE, fs->arc, "data.arc is gone");
        return false;
    }
    if (sm_gamefile_lost_now(SM_GAME_ULTIMATE)) sm_gamefile_found(SM_GAME_ULTIMATE);
    return true;
}

const char *ult_ultx_path(char *out, size_t n)
{
    // $ULTX, else ultx next to the running program (a packaged build), else the source tree's cargo build.
    const char *u = getenv("ULTX");
    char exe[1024];
    out[0] = 0;
    if (u && *u) snprintf(out, n, "%s", u);
    else if (sm_exe_dir(exe, sizeof exe)) {
        snprintf(out, n, "%s/" ULTX_EXE, exe);
        if (!exists(out)) out[0] = 0;
    }
    if (!out[0]) snprintf(out, n, "%s", SM_SOURCE_DIR "/tools/import/ultimate/target/release/" ULTX_EXE);
    return out;
}

UltFs *ult_fs_open(const char *arc, const char *cache, char *err, size_t errlen)
{
    UltFs *fs = calloc(1, sizeof *fs);
    snprintf(fs->cache, sizeof fs->cache, "%s", cache);
    mkdir_p(fs->cache);
    if (arc && *arc) {
        if (!exists(arc)) {
            snprintf(err, errlen, "no archive at %s", arc);
            free(fs);
            return NULL;
        }
        snprintf(fs->arc, sizeof fs->arc, "%s", arc);
        fs->have_arc = true;
    }
    ult_ultx_path(fs->ultx, sizeof fs->ultx);
    if (fs->have_arc && !exists(fs->ultx)) {
        snprintf(err, errlen, "ultx not found at %s (build tools/import/ultimate with cargo, or set ULTX)", fs->ultx);
        free(fs);
        return NULL;
    }
    miss_load(fs);
    size_load(fs);
    return fs;
}

void ult_fs_close(UltFs *fs)
{
    if (fs) free(fs->miss), free(fs->size_key), free(fs->size_val);
    free(fs);
}

const char *ult_fs_arc(const UltFs *fs) { return fs->have_arc ? fs->arc : ""; }

void ult_fs_stats(const UltFs *fs, u32 *cache, u32 *extracted)
{
    *cache = fs->n_cache, *extracted = fs->n_extracted;
}

// The archive's path prefixes outside the plain tree: the streamed files (songs, movies) and the prebuilt modules
// (prebuilt:/nro/release/lua2cpp_*.nro). Their cache names drop the ':' (not allowed in Windows names), so a file of
// theirs is extracted one by one (ultx extract-many writes a request's own path).
static const char *scheme(const char *path)
{
    static const char *const k[] = { "stream:/", "prebuilt:/" };
    for (size_t i = 0; i < sizeof k / sizeof k[0]; i++)
        if (!strncmp(path, k[i], strlen(k[i]))) return k[i];
    return NULL;
}

// The cache name of a request under `root`: "dir/#0xH" is stored as "dir/0xH", "stream:/x" as "stream/x".
static void path_under(const char *root, const char *path, char *buf, size_t n)
{
    const char *h = strstr(path, "/#");
    const char *sc = scheme(path);
    if (h) snprintf(buf, n, "%s/%.*s/%s", root, (int)(h - path), path, h + 2);
    else if (sc) snprintf(buf, n, "%s/%.*s/%s", root, (int)(strlen(sc) - 2), sc, path + strlen(sc));
    else snprintf(buf, n, "%s/%s", root, path);
}

static void cache_path(const UltFs *fs, const char *path, char *buf, size_t n) { path_under(fs->cache, path, buf, n); }

// The cached copy of path, when it can be trusted: a copy of another size than ultx reported, or an empty one, is deleted (a run
// killed part way, a full disk, damage) and counts as not extracted, so it is extracted again.
static bool cached_ok(UltFs *fs, const char *path, const char *file)
{
    struct stat st;
    if (stat(file, &st) != 0 || !S_ISREG(st.st_mode)) return false;
    u32 want = 0;
    const bool known = size_get(fs, path, &want);
    if (known ? (u64)st.st_size == want : st.st_size > 0) return true;
    if (time(NULL) - st.st_mtime < 30) return false;   // (being written now, by another thread's ultx: not there yet, and not deleted)
    fprintf(stderr, "ultimate: the cache's copy of %s is %lld bytes, not %s: deleted, to be extracted again\n", path, (long long)st.st_size,
            known ? "the size it was extracted at" : "empty");
    remove(file);
    return false;
}

const char *ult_fs_where(UltFs *fs, const char *path, char *buf, size_t n)
{
    cache_path(fs, path, buf, n);
    if (cached_ok(fs, path, buf)) return buf;
    buf[0] = 0;
    return buf;
}

static bool is_safe(const char *p);

bool ult_fs_settled(UltFs *fs, const char *path)
{
    char buf[1400];
    return *ult_fs_where(fs, path, buf, sizeof buf) || !fs->have_arc || !is_safe(path) || miss_has(fs, path);
}

static bool is_safe(const char *p)
{
    // Archive paths are lowercase names, digits, _ . / # and 0x hashes; anything else never
    // reaches the shell.
    if (!*p || strstr(p, "..")) return false;
    if (scheme(p)) p += strlen(scheme(p));   // the streamed files, the prebuilt modules
    for (; *p; p++)
        if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || strchr("_./#-+", *p)))
            return false;
    return true;
}

// `ultx extract` of one file to its cache name (a streamed file's differs from its path).
static bool extract_one(UltFs *fs, const char *path)
{
    char out[1100], dir[1100], cmd[3400];
    if (!arc_here(fs)) return false;
    cache_path(fs, path, out, sizeof out);
    snprintf(dir, sizeof dir, "%s", out);
    char *slash = strrchr(dir, '/');
    if (slash) *slash = 0;
    sm_cache_mkdirs(dir);
#ifdef _WIN32
    snprintf(cmd, sizeof cmd, "\"\"%s\" extract \"%s\" \"%s\" \"%s\"\"", fs->ultx, fs->arc, path, out);
#else
    snprintf(cmd, sizeof cmd, "'%s' extract '%s' '%s' '%s'", fs->ultx, fs->arc, path, out);
#endif
    FILE *p = popen(cmd, "r");
    if (!p) return false;
    char line[256];
    while (fgets(line, sizeof line, p)) {}
    pclose(p);
    struct stat st;
    if (stat(out, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size == 0) return false;
    size_note(fs, path, (u64)st.st_size);
    fs->n_extracted++;
    return true;
}

u32 ult_fs_fetch(UltFs *fs, const char *const *paths, u32 n)
{
    char buf[1400], req[1100];
    u32 have = 0, want = 0;
    char tmp[1100];
    // (a list per call: two threads fetching at once each wrote this process's one list, and one's ultx then read the other's
    // paths: the first thread's files were never extracted, and were remembered as missing from the archive for good)
    static u32 s_req_seq;
    snprintf(tmp, sizeof tmp, "%s/.ultx_requests.%d.%u", fs->cache, (int)getpid(),
             (unsigned)__atomic_fetch_add(&s_req_seq, 1u, __ATOMIC_RELAXED));
    FILE *list = NULL;
    bool arc_checked = false;
    for (u32 i = 0; i < n; i++) {
        if (*ult_fs_where(fs, paths[i], buf, sizeof buf)) { have++; continue; }
        if (!fs->have_arc || !is_safe(paths[i]) || miss_has(fs, paths[i])) continue;   // (known missing: not again)
        if (!arc_checked) {   // (once a call: data.arc gone, nothing more is extracted)
            arc_checked = true;
            if (!arc_here(fs)) return have;
        }
        if (scheme(paths[i])) {   // one by one: its cache name isn't its path (cache_path)
            u32 got = extract_one(fs, paths[i]);
            if (!got) miss_add(fs, paths[i], false);
            have += got;
            continue;
        }
        if (!list && !(list = fopen(tmp, "w"))) {
            return have;
        }
        fprintf(list, "%s\n", paths[i]);
        want++;
    }
    if (!list) {
        return have;
    }
    fclose(list);
#ifdef _WIN32
    // cmd.exe: double quotes, and one more pair around the whole line (cmd /c strips the outer pair).
    snprintf(buf, sizeof buf, "\"\"%s\" extract-many \"%s\" \"%s\" < \"%s\"\"", fs->ultx, fs->arc, fs->cache, tmp);
    for (char *c = buf; *c; c++)
        if (*c == '/') *c = '\\';
#else
    snprintf(buf, sizeof buf, "'%s' extract-many '%s' '%s' < '%s'", fs->ultx, fs->arc, fs->cache, tmp);
#endif
    FILE *p = popen(buf, "r");
    bool ran = false;
    u64 *okh = want ? malloc(sizeof *okh * want) : NULL;   // (the paths this run reported written: never misses, whatever a stat sees)
    u32 nok = 0;
    if (p) {
        while (fgets(req, sizeof req, p))
            if (!strncmp(req, "ok ", 3)) {   // "ok <path> <size>"
                have++, fs->n_extracted++;
                char *sp = strrchr(req, ' ');
                if (sp && sp > req + 3) {
                    *sp = 0;
                    size_note(fs, req + 3, strtoull(sp + 1, NULL, 10));
                    if (okh && nok < want) okh[nok++] = size_hash(req + 3);
                }
            }
        ran = pclose(p) == 0;
    }
    remove(tmp);
    if (ran && !arc_here(fs)) ran = false;   // (data.arc went away during the run: what it didn't produce isn't known missing)
    if (!okh) ran = false;
    // what that extraction didn't produce is missing in the archive: remembered (a failed ultx run isn't a miss)
    for (u32 i = 0; ran && i < n; i++) {
        if (scheme(paths[i]) || !fs->have_arc || !is_safe(paths[i]) || *ult_fs_where(fs, paths[i], buf, sizeof buf)) continue;
        const u64 h = size_hash(paths[i]);
        bool ok = false;
        for (u32 k = 0; k < nok && !ok; k++) ok = okh[k] == h;
        if (!ok) miss_add(fs, paths[i], true);
    }
    free(okh);
    (void)want;
    return have;
}

// A folder and what is under it removed (the staging folder of ult_fs_fetch_aside: what ultx wrote that wasn't moved).
static void remove_tree(const char *dir)
{
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    char p[1400];
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
        struct stat st;
        if (stat(p, &st) == 0 && S_ISDIR(st.st_mode)) remove_tree(p);
        else remove(p);
    }
    closedir(d);
    rmdir(dir);
}

u32 ult_fs_fetch_aside(UltFs *fs, const char *const *paths, u32 n, s32 domain)
{
    static u32 s_seq;   // (a staging folder per call: two threads' calls never share one)
    char buf[1400], dst[1400], cmd[4400], line[1100];
    u32 have = 0, nw = 0;
    char (*want)[512] = n ? calloc(n, sizeof *want) : NULL;
    if (!want) return 0;
    sm_lock(domain);
    for (u32 i = 0; i < n; i++) {
        if (*ult_fs_where(fs, paths[i], buf, sizeof buf)) { have++; continue; }
        if (!fs->have_arc || !is_safe(paths[i]) || miss_has(fs, paths[i]) || strlen(paths[i]) >= sizeof want[0]) continue;
        snprintf(want[nw++], sizeof want[0], "%s", paths[i]);
    }
    const u32 seq = __atomic_fetch_add(&s_seq, 1u, __ATOMIC_RELAXED);
    char stage[1200], list[1300];
    snprintf(stage, sizeof stage, "%s/.aside.%d.%u", fs->cache, (int)getpid(), (unsigned)seq);
    snprintf(list, sizeof list, "%s.txt", stage);
    sm_unlock(domain);
    if (!nw || !arc_here(fs)) {
        free(want);
        return have;
    }
    // ultx, without the lock: the batch's plain paths in one run, each streamed one in a run of its own (extract_one), all
    // into the staging folder
    mkdir_p(stage);
    bool batch_ran = false, any_plain = false;
    FILE *lf = fopen(list, "w");
    for (u32 i = 0; lf && i < nw; i++)
        if (!scheme(want[i])) fprintf(lf, "%s\n", want[i]), any_plain = true;
    if (lf) fclose(lf);
    if (any_plain) {
#ifdef _WIN32
        snprintf(cmd, sizeof cmd, "\"\"%s\" extract-many \"%s\" \"%s\" < \"%s\"\"", fs->ultx, fs->arc, stage, list);
        for (char *c = cmd; *c; c++)
            if (*c == '/') *c = '\\';
#else
        snprintf(cmd, sizeof cmd, "'%s' extract-many '%s' '%s' < '%s'", fs->ultx, fs->arc, stage, list);
#endif
        FILE *p = popen(cmd, "r");
        if (p) {
            while (fgets(line, sizeof line, p))
                if (!strncmp(line, "ok ", 3)) {   // "ok <path> <size>"
                    char *sp = strrchr(line, ' ');
                    if (sp && sp > line + 3) *sp = 0, size_note(fs, line + 3, strtoull(sp + 1, NULL, 10));
                }
            batch_ran = pclose(p) == 0;
        }
    }
    remove(list);
    if (batch_ran && !arc_here(fs)) batch_ran = false;   // (data.arc went away during the run: no misses learnt from it)
    for (u32 i = 0; i < nw; i++) {
        if (!scheme(want[i])) continue;
        path_under(stage, want[i], buf, sizeof buf);
        snprintf(dst, sizeof dst, "%s", buf);
        char *slash = strrchr(dst, '/');
        if (slash) *slash = 0, mkdir_p(dst);
#ifdef _WIN32
        snprintf(cmd, sizeof cmd, "\"\"%s\" extract \"%s\" \"%s\" \"%s\"\"", fs->ultx, fs->arc, want[i], buf);
#else
        snprintf(cmd, sizeof cmd, "'%s' extract '%s' '%s' '%s'", fs->ultx, fs->arc, want[i], buf);
#endif
        FILE *p = popen(cmd, "r");
        if (p) {
            while (fgets(line, sizeof line, p)) {}
            pclose(p);
        }
    }
    // under the lock: each file ultx wrote moved into the cache (one another reader extracted meanwhile is kept), what a batch
    // that ran found nothing at remembered as missing
    sm_lock(domain);
    for (u32 i = 0; i < nw; i++) {
        path_under(stage, want[i], buf, sizeof buf);
        cache_path(fs, want[i], dst, sizeof dst);
        if (cached_ok(fs, want[i], dst)) { have++; continue; }
        if (exists(buf)) {
            char dir[1400];
            snprintf(dir, sizeof dir, "%s", dst);
            char *slash = strrchr(dir, '/');
            if (slash) *slash = 0, mkdir_p(dir);
            struct stat st;
            if (scheme(want[i]) && stat(buf, &st) == 0) size_note(fs, want[i], (u64)st.st_size);
            if (!rename(buf, dst)) have++, fs->n_extracted++;
        } else if (!scheme(want[i]) && batch_ran) {
            miss_add(fs, want[i], true);
        }
    }
    sm_unlock(domain);
    remove_tree(stage);
    free(want);
    return have;
}

static u8 *read_file(const char *p, u32 *size)
{
    FILE *f = fopen(p, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    u8 *b = n >= 0 && n < 0x7FFFFFFFL ? malloc((size_t)n + 1) : NULL;
    if (!b || fread(b, 1, (size_t)n, f) != (size_t)n) { free(b); fclose(f); return NULL; }
    fclose(f);
    *size = (u32)n;
    return b;
}

u8 *ult_fs_read_local(UltFs *fs, const char *path, u32 *size)
{
    char buf[1400];
    if (!*ult_fs_where(fs, path, buf, sizeof buf)) return NULL;
    u8 *b = read_file(buf, size);
    if (b) fs->n_cache++;
    return b;
}

u8 *ult_fs_read(UltFs *fs, const char *path, u32 *size)
{
    char buf[1400];
    u8 *b = *ult_fs_where(fs, path, buf, sizeof buf) ? read_file(buf, size) : NULL;
    if (b) { fs->n_cache++; return b; }
    cache_path(fs, path, buf, sizeof buf);
    const char *one[1] = { path };
    if (!ult_fs_fetch(fs, one, 1)) return NULL;
    return read_file(buf, size);
}

// The file-name hashes of an archive directory (ultx ls: "0x<path hash> 0x<name hash> <size>" a line). Kirby's copy animations live in fighter/kirby/motion/<donor>body/c00, a folder of
// a few files each (w26e, claim ult.kirby.copy-clip). Returns how many were stored (cap at most); 0 without the archive.
u32 ult_fs_list_names(UltFs *fs, const char *dir, u64 *out, u32 cap)
{
    if (!fs->have_arc || !is_safe(dir) || !arc_here(fs)) return 0;
    char cmd[3400];
#ifdef _WIN32
    snprintf(cmd, sizeof cmd, "\"\"%s\" ls \"%s\" \"%s\"\"", fs->ultx, fs->arc, dir);
#else
    snprintf(cmd, sizeof cmd, "'%s' ls '%s' '%s'", fs->ultx, fs->arc, dir);
#endif
    FILE *p = popen(cmd, "r");
    if (!p) return 0;
    char line[256];
    u32 n = 0;
    while (fgets(line, sizeof line, p)) {
        char *a = strstr(line, "0x");
        char *b = a ? strstr(a + 2, "0x") : NULL;
        if (b && n < cap) out[n++] = strtoull(b, NULL, 16);
    }
    pclose(p);
    return n;
}
