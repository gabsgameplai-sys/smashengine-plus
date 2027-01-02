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
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#include <windows.h>
#else
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <pthread.h>
#include <sys/wait.h>
extern char **environ;
#endif

#include "sm_cache.h"   // sm_cache_mkdirs
#include "sm_gamefile.h"
#include "sm_lock.h"
#include "sm_path.h"


#ifdef _WIN32
#define ULTX_EXE "ultx.exe"
#else
#define ULTX_EXE "ultx"
#endif

#define ULT_SRV_MAX 3
typedef struct UltSrv {
    atomic_flag lock;
    bool on;                 // running
    u64 last;                // its last request, time() seconds (ult_fs_idle)
    FILE *r;                 // its stdout
#ifdef _WIN32
    void *w, *proc;          // its stdin, the process (HANDLEs)
#else
    int w;
    int pid;
#endif
} UltSrv;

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
    // `ultx extract-many` kept running for the extractions (srv_*): the archive opened once, not once per file; a second or third
    // only while the others are answering another thread (the main thread's reads never wait behind a worker's batch)
    UltSrv srv[ULT_SRV_MAX];
    bool srv_off;            // not to be started again (they failed: ult_fs_fetch's one run a batch takes over)
    atomic_uint srv_fails;
};

// The misses of earlier processes (2026-11-21, docs/PLAYTEST.md "Our app's load"): each start of the app built every
// Ultimate stage for the content table and ran ultx once for each of the 28 stage files the archive lacks (about 160 ms
// a run: 4.2 s of a 7.7 s start), and Final Destination's model ten times more. The file is "<key>\n", then one
// 16-digit hex hash a line; the key holds data.arc's and ultx's sizes and modification times, so another archive or
// another ultx (which may find more files) has a file of its own, named by the key's hash. Each line is appended whole,
// so processes sharing a cache only add to it.
static void srv_stop(UltSrv *s);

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
    if (!out[0]) snprintf(out, n, "%s/tools/import/ultimate/target/release/" ULTX_EXE, sm_source_dir);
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
    if (fs)
        for (int i = 0; i < ULT_SRV_MAX; i++) {
            while (atomic_flag_test_and_set_explicit(&fs->srv[i].lock, memory_order_acquire)) {}   // (no request runs at close)
            srv_stop(&fs->srv[i]);
            atomic_flag_clear_explicit(&fs->srv[i].lock, memory_order_release);
        }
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

// ---- one ultx kept running (2027-01-01) ----
// `ultx extract-many` reads a request a line and answers a line each ("ok <path> <size>" or "missing <path>"), flushing after each,
// so one process serves every plain path's extraction of this UltFs: data.arc's tables are read once, not once per file. A file read
// that missed used to run ultx for that one file: about 57 ms each on the Mac (the archive's tables read every time) and several
// times that on Windows, so a cold Ultimate stage (Battlefield: 129 files) imported in 7.4 s on the Mac where one run of its 129
// paths takes 0.27 s (research/perf/stage_prewarm.md). If the process can't start or dies, the old one-run-a-batch path takes over
// (ult_fs_fetch). Closed when idle (ult_fs_idle) or with the UltFs. Any thread: a request holds its process (UltSrv.lock); a thread
// that finds every running one busy starts another, up to ULT_SRV_MAX (the PC, 2027-01-01: the main thread's HUD reads at LOADING
// waited behind a worker's stage batch).

// Requests written before their answers are read: at most SRV_CHUNK lines and SRV_CHUNK_BYTES bytes, so a chunk always fits in the
// request pipe's buffer (4 KB on Windows unless asked for more; 16 KB and up elsewhere) and this side never blocks writing while ultx
// blocks writing answers nobody reads yet (the PC, 2027-01-01: 48 requests of about 100 bytes filled Windows' default buffers both
// ways and the two waited on each other for good).
#define SRV_CHUNK 48
#define SRV_CHUNK_BYTES 2048
#define SRV_PIPE_BYTES 65536   // (the pipes' buffers asked for on Windows)

static bool srv_try(UltSrv *s) { return !atomic_flag_test_and_set_explicit(&s->lock, memory_order_acquire); }
static void srv_unlock(UltSrv *s) { atomic_flag_clear_explicit(&s->lock, memory_order_release); }
static void srv_yield(void)
{
#ifdef _WIN32
    Sleep(1);
#else
    usleep(200);
#endif
}

// (its lock held)
static void srv_stop(UltSrv *s)
{
    if (!s->on) return;
    s->on = false;
#ifdef _WIN32
    CloseHandle((HANDLE)s->w);   // (its stdin at its end: ultx's loop ends and it exits)
    if (s->r) fclose(s->r);
    if (WaitForSingleObject((HANDLE)s->proc, 2000) != WAIT_OBJECT_0) TerminateProcess((HANDLE)s->proc, 1);
    CloseHandle((HANDLE)s->proc);
#else
    close(s->w);
    if (s->r) fclose(s->r);
    int st = 0;
    if (waitpid(s->pid, &st, WNOHANG) == 0) {   // (not out yet: a moment, then stopped)
        for (int i = 0; i < 100 && waitpid(s->pid, &st, WNOHANG) == 0; i++) usleep(10000);
        if (waitpid(s->pid, &st, WNOHANG) == 0) kill(s->pid, SIGKILL), waitpid(s->pid, &st, 0);
    }
#endif
    s->r = NULL;
}

// (its lock held) Started if it isn't running and may be.
static bool srv_start(UltFs *fs, UltSrv *s)
{
    if (s->on) return true;
    if (fs->srv_off || getenv("SM_ULTX_ONESHOT")) return false;   // ($SM_ULTX_ONESHOT: a run per batch, as before: measuring)
#ifdef _WIN32
    // The pipes made uninheritable and only ultx's ends made inheritable: no other child started meanwhile (a one-shot ultx, smcache,
    // portraitbake) can hold this process's write end, which would keep ultx from seeing its input end. And ultx joins a job that
    // ends it when this process does, however it ends (the PC's first run left one waiting after the app quit).
    static HANDLE s_job;
    static atomic_flag s_job_once = ATOMIC_FLAG_INIT;
    if (!atomic_flag_test_and_set(&s_job_once)) {
        HANDLE j = CreateJobObjectA(NULL, NULL);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION li;
        memset(&li, 0, sizeof li);
        li.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (j && SetInformationJobObject(j, JobObjectExtendedLimitInformation, &li, sizeof li)) s_job = j;
        else if (j) CloseHandle(j);
    }
    SECURITY_ATTRIBUTES sa = { sizeof sa, NULL, FALSE };
    HANDLE in_r = NULL, in_w = NULL, out_r = NULL, out_w = NULL;
    if (!CreatePipe(&in_r, &in_w, &sa, SRV_PIPE_BYTES)) return false;
    if (!CreatePipe(&out_r, &out_w, &sa, SRV_PIPE_BYTES)) {
        CloseHandle(in_r), CloseHandle(in_w);
        return false;
    }
    SetHandleInformation(in_r, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);   // (ultx's ends)
    SetHandleInformation(out_w, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
    char cmd[3400];
    snprintf(cmd, sizeof cmd, "\"%s\" extract-many \"%s\" \"%s\"", fs->ultx, fs->arc, fs->cache);
    for (char *c = cmd; *c; c++)
        if (*c == '/') *c = '\\';
    // It inherits these three handles and no other: with every inheritable handle it kept the app's log pipe (applog's tee, this
    // process's stderr) open, and the app's exit waited for that pipe's end for as long as ultx ran (the PC, 2027-01-01). Its stderr
    // goes nowhere: extract-many answers on stdout.
    SECURITY_ATTRIBUTES nsa = { sizeof nsa, NULL, TRUE };
    HANDLE nul = CreateFileA("NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &nsa, OPEN_EXISTING, 0, NULL);
    HANDLE inherit[3] = { in_r, out_w, nul };
    SIZE_T asz = 0;
    InitializeProcThreadAttributeList(NULL, 1, 0, &asz);
    LPPROC_THREAD_ATTRIBUTE_LIST al = asz ? (LPPROC_THREAD_ATTRIBUTE_LIST)malloc(asz) : NULL;
    bool al_ok = al && nul != INVALID_HANDLE_VALUE && InitializeProcThreadAttributeList(al, 1, 0, &asz);
    if (al_ok && !UpdateProcThreadAttribute(al, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherit, sizeof inherit, NULL, NULL)) {
        DeleteProcThreadAttributeList(al);
        al_ok = false;
    }
    STARTUPINFOEXA si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof si), memset(&pi, 0, sizeof pi);
    si.StartupInfo.cb = sizeof si;
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    si.StartupInfo.hStdInput = in_r, si.StartupInfo.hStdOutput = out_w, si.StartupInfo.hStdError = nul;
    si.lpAttributeList = al;
    const BOOL ok = al_ok && CreateProcessA(NULL, cmd, NULL, NULL, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT,
                                            NULL, NULL, &si.StartupInfo, &pi);
    if (al_ok) DeleteProcThreadAttributeList(al);
    free(al);
    if (nul != INVALID_HANDLE_VALUE) CloseHandle(nul);
    CloseHandle(in_r), CloseHandle(out_w);
    if (!ok) {
        CloseHandle(in_w), CloseHandle(out_r);
        return false;
    }
    if (s_job) AssignProcessToJobObject(s_job, pi.hProcess);   // (a failure leaves it as before: it ends at its input's end)
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
    const int fd = _open_osfhandle((intptr_t)out_r, _O_RDONLY | _O_BINARY);
    s->r = fd >= 0 ? _fdopen(fd, "rb") : NULL;
    s->w = in_w, s->proc = pi.hProcess;
#else
    int in[2], out[2];
    if (pipe(in)) return false;
    if (pipe(out)) {
        close(in[0]), close(in[1]);
        return false;
    }
    for (int i = 0; i < 2; i++) fcntl(in[i], F_SETFD, FD_CLOEXEC), fcntl(out[i], F_SETFD, FD_CLOEXEC);   // (no other child keeps them)
#ifdef F_SETNOSIGPIPE
    fcntl(in[1], F_SETNOSIGPIPE, 1);   // (a write after ultx died fails with EPIPE, not a signal)
#endif
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_adddup2(&fa, in[0], 0);
    posix_spawn_file_actions_adddup2(&fa, out[1], 1);
    posix_spawn_file_actions_addopen(&fa, 2, "/dev/null", O_WRONLY, 0);   // (not the app's log pipe: as on Windows, above)
    char *av[] = { fs->ultx, "extract-many", fs->arc, fs->cache, NULL };
    pid_t pid = 0;
    const int rc = posix_spawn(&pid, fs->ultx, &fa, NULL, av, environ);
    posix_spawn_file_actions_destroy(&fa);
    close(in[0]), close(out[1]);
    if (rc != 0) {
        close(in[1]), close(out[0]);
        return false;
    }
    s->r = fdopen(out[0], "r");
    s->w = in[1], s->pid = (int)pid;
#endif
    s->on = true;
    if (!s->r) {
        srv_stop(s);
        return false;
    }
    return true;
}

static bool srv_write(UltSrv *s, const char *buf, size_t n)
{
#ifdef _WIN32
    while (n) {
        DWORD w = 0;
        if (!WriteFile((HANDLE)s->w, buf, (DWORD)n, &w, NULL) || !w) return false;
        buf += w, n -= w;
    }
    return true;
#else
#if !defined(F_SETNOSIGPIPE)
    // (Linux: no per-descriptor switch; SIGPIPE held back on this thread for the write, and taken if it came)
    sigset_t pipe_set, old;
    sigemptyset(&pipe_set), sigaddset(&pipe_set, SIGPIPE);
    pthread_sigmask(SIG_BLOCK, &pipe_set, &old);
#endif
    bool ok = true;
    while (n && ok) {
        const ssize_t w = write(s->w, buf, n);
        if (w < 0 && errno == EINTR) continue;
        if (w <= 0) ok = false;
        else buf += w, n -= (size_t)w;
    }
#if !defined(F_SETNOSIGPIPE)
    if (!ok) {
        const struct timespec zero = { 0, 0 };
        sigtimedwait(&pipe_set, NULL, &zero);
    }
    pthread_sigmask(SIG_SETMASK, &old, NULL);
#endif
    return ok;
#endif
}


// The plain paths through the kept process: each answer line to on_line. SRV_OK: all answered. SRV_NONE: it can't run (the caller's
// own run does them). SRV_DIED: it stopped part way after serving earlier requests (*answered of these were; the rest get a run of
// their own). SRV_FAILED: one just started ended without answering: that is a failed ultx run (as a run of its own would be), so
// nothing is learnt from it and nothing is run again for it.
enum { SRV_OK, SRV_NONE, SRV_DIED, SRV_FAILED };
static int srv_fetch(UltFs *fs, char (*want)[512], u32 n, void (*on_line)(UltFs *, const char *, void *), void *user, u32 *answered)
{
    *answered = 0;
    if (fs->srv_off || getenv("SM_ULTX_ONESHOT")) return SRV_NONE;
    // a running one that's free; else one started beside the busy ones; else wait for one
    UltSrv *s = NULL;
    while (!s) {
        for (int i = 0; i < ULT_SRV_MAX && !s; i++)
            if (fs->srv[i].on && srv_try(&fs->srv[i])) {
                if (fs->srv[i].on) s = &fs->srv[i];
                else srv_unlock(&fs->srv[i]);
            }
        for (int i = 0; i < ULT_SRV_MAX && !s; i++)
            if (!fs->srv[i].on && srv_try(&fs->srv[i])) s = &fs->srv[i];
        if (!s) srv_yield();
    }
    const bool fresh = !s->on;
    if (!srv_start(fs, s)) {
        srv_unlock(s);
        return SRV_NONE;
    }
    bool ok = true;
    char line[1200];
    for (u32 i = 0, k = 0; i < n && ok; i += k) {
        char buf[SRV_CHUNK_BYTES + 520];
        size_t bl = 0;
        for (k = 0; i + k < n && k < SRV_CHUNK; k++) {   // (one request at least, whatever its length: 511 bytes at most)
            const size_t l = strlen(want[i + k]) + 1;
            if (k && bl + l > SRV_CHUNK_BYTES) break;
            bl += (size_t)snprintf(buf + bl, sizeof buf - bl, "%s\n", want[i + k]);
        }
        if (!srv_write(s, buf, bl)) ok = false;
        for (u32 j = 0; j < k && ok; j++) {
            if (!fgets(line, sizeof line, s->r)) ok = false;
            else on_line(fs, line, user), (*answered)++;
        }
    }
    const bool failed = !ok && fresh && !*answered;
    if (!ok) {
        srv_stop(s);
        if (atomic_fetch_add(&fs->srv_fails, 1) + 1 >= 3) fs->srv_off = true;   // (ultx keeps dying: the run a batch from now on)
        if (!failed)
            fprintf(stderr, "ultimate: the kept ultx stopped answering after %u of %u requests%s\n", *answered, n,
                    fs->srv_off ? ": one ultx run a batch from now on" : ": started again at the next");
    }
    s->last = (u64)time(NULL);
    srv_unlock(s);
    return ok ? SRV_OK : failed ? SRV_FAILED : SRV_DIED;
}

void ult_fs_idle(UltFs *fs, u32 idle_s)
{
    for (int i = 0; fs && i < ULT_SRV_MAX; i++) {
        UltSrv *s = &fs->srv[i];
        if (!s->on || !srv_try(s)) continue;   // (in use: not now)
        if (s->on && (u64)time(NULL) - s->last >= idle_s) srv_stop(s);
        srv_unlock(s);
    }
}

typedef struct FetchRes {
    u32 have;
    u64 *okh;                // the paths a run reported written: never misses, whatever a stat sees
    u32 nok, cap;
} FetchRes;

static void fetch_line(UltFs *fs, const char *line, void *user)
{
    FetchRes *r = user;
    if (strncmp(line, "ok ", 3)) return;   // "ok <path> <size>"
    char req[1100];
    snprintf(req, sizeof req, "%s", line);
    r->have++, fs->n_extracted++;
    char *sp = strrchr(req, ' ');
    if (sp && sp > req + 3) {
        *sp = 0;
        size_note(fs, req + 3, strtoull(sp + 1, NULL, 10));
        if (r->okh && r->nok < r->cap) r->okh[r->nok++] = size_hash(req + 3);
    }
}

u32 ult_fs_fetch(UltFs *fs, const char *const *paths, u32 n)
{
    char buf[1400], req[1100];
    u32 want = 0;
    FetchRes r = { 0, NULL, 0, 0 };
    char (*wl)[512] = NULL, (*sl)[512] = NULL;   // (the plain paths; the scheme paths, each with its cache name after a tab)
    u32 nsl = 0;
    bool arc_checked = false;
    for (u32 i = 0; i < n; i++) {
        if (*ult_fs_where(fs, paths[i], buf, sizeof buf)) { r.have++; continue; }
        if (!fs->have_arc || !is_safe(paths[i]) || miss_has(fs, paths[i]) || strlen(paths[i]) >= sizeof wl[0]) continue;   // (known missing: not again)
        if (!arc_checked) {   // (once a call: data.arc gone, nothing more is extracted)
            arc_checked = true;
            if (!arc_here(fs)) break;
        }
        if (scheme(paths[i])) {   // its cache name isn't its path (cache_path): the kept ultx is told it after a tab
            char cp[1100];
            cache_path(fs, paths[i], cp, sizeof cp);
            const size_t cl = strlen(fs->cache);
            if (!sl && !(sl = malloc(sizeof *sl * n))) break;
            if (strncmp(cp, fs->cache, cl) || cp[cl] != '/' ||
                (size_t)snprintf(sl[nsl], sizeof sl[0], "%s\t%s", paths[i], cp + cl + 1) >= sizeof sl[0])
                snprintf(sl[nsl], sizeof sl[0], "%s", paths[i]);   // (no tab: answered missing, then the run of its own below)
            nsl++;
            continue;
        }
        if (!wl && !(wl = malloc(sizeof *wl * n))) break;
        snprintf(wl[want++], sizeof wl[0], "%s", paths[i]);
    }
    if (nsl) {   // the scheme paths: the kept ultx, then what it didn't write one by one as before (an older ultx has no tab form)
        FetchRes sr_ = { 0, NULL, 0, 0 };
        u32 sa = 0;
        (void)srv_fetch(fs, sl, nsl, fetch_line, &sr_, &sa);
        for (u32 i = 0; i < nsl; i++) {
            char *tab = strchr(sl[i], '\t');
            if (tab) *tab = 0;
            if (*ult_fs_where(fs, sl[i], buf, sizeof buf)) { r.have++; continue; }
            u32 got = extract_one(fs, sl[i]);
            if (!got) miss_add(fs, sl[i], false);
            r.have += got;
        }
    }
    free(sl);
    if (!want) {
        free(wl);
        return r.have;
    }
    r.okh = malloc(sizeof *r.okh * want), r.cap = want;
    // the kept ultx first (srv_fetch); what it didn't answer in one run of its own, as before
    u32 answered = 0;
    const int sr = srv_fetch(fs, wl, want, fetch_line, &r, &answered);
    bool ran = sr == SRV_OK;
    if (sr == SRV_NONE || sr == SRV_DIED) {
        // (a list per call: two threads fetching at once each wrote this process's one list, and one's ultx then read the other's
        // paths: the first thread's files were never extracted, and were remembered as missing from the archive for good)
        static u32 s_req_seq;
        char tmp[1100];
        snprintf(tmp, sizeof tmp, "%s/.ultx_requests.%d.%u", fs->cache, (int)getpid(),
                 (unsigned)__atomic_fetch_add(&s_req_seq, 1u, __ATOMIC_RELAXED));
        FILE *list = fopen(tmp, "w");
        if (list) {
            for (u32 i = answered; i < want; i++) fprintf(list, "%s\n", wl[i]);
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
            if (p) {
                while (fgets(req, sizeof req, p)) fetch_line(fs, req, &r);
                ran = pclose(p) == 0;
            }
            remove(tmp);
        }
    }
    if (ran && !arc_here(fs)) ran = false;   // (data.arc went away during the run: what it didn't produce isn't known missing)
    if (!r.okh) ran = false;
    // what that extraction didn't produce is missing in the archive: remembered (a failed ultx run isn't a miss)
    for (u32 i = 0; ran && i < want; i++) {
        if (*ult_fs_where(fs, wl[i], buf, sizeof buf)) continue;
        const u64 h = size_hash(wl[i]);
        bool ok = false;
        for (u32 k = 0; k < r.nok && !ok; k++) ok = r.okh[k] == h;
        if (!ok) miss_add(fs, wl[i], true);
    }
    free(r.okh);
    free(wl);
    return r.have;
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
