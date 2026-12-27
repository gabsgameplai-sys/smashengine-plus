// applog.c — see applog.h.
#include "applog.h"

#include <ctype.h>
#include <errno.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#include "netplay.h"
#include "sm_cache.h"
#include "sm_gitrev.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <fcntl.h>
#include <io.h>
#include <windows.h>
#define sm_pipe(fds) _pipe(fds, 1 << 16, _O_BINARY)
#define sm_dup _dup
#define sm_dup2 _dup2
#define sm_read _read
#define sm_write _write
#define sm_close _close
#else
#include <dirent.h>
#include <sys/utsname.h>
#include <unistd.h>
#define sm_pipe(fds) pipe(fds)
#define sm_dup dup
#define sm_dup2 dup2
#define sm_read read
#define sm_write write
#define sm_close close
#endif
#ifdef __APPLE__
#include <sys/sysctl.h>
#endif

// --- paths and names ---------------------------------------------------------------------------------

bool applog_default_dir(char *out, size_t n)
{
#ifdef _WIN32
    const char *lad = getenv("LOCALAPPDATA");
    if (!lad || !*lad) return false;
    return snprintf(out, n, "%s/smashengine/logs", lad) < (int)n;
#elif defined(__APPLE__)
    const char *home = getenv("HOME");
    if (!home || !*home) return false;
    return snprintf(out, n, "%s/Library/Application Support/smashengine/logs", home) < (int)n;
#else
    const char *xdg = getenv("XDG_DATA_HOME"), *home = getenv("HOME");
    if (xdg && *xdg) return snprintf(out, n, "%s/smashengine/logs", xdg) < (int)n;
    if (!home || !*home) return false;
    return snprintf(out, n, "%s/.local/share/smashengine/logs", home) < (int)n;
#endif
}

void applog_stamp(char *out, size_t n)
{
    time_t t = time(NULL);
    struct tm tm;
#ifdef _WIN32
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    strftime(out, n, "%Y-%m-%d_%H-%M-%S", &tm);
}

const char *applog_build_short(void)
{
    static char s[16];
    if (!s[0]) snprintf(s, sizeof s, "0x%02llx", (unsigned long long)(NETPLAY_BUILD_ID & 0xFFFFull));
    return s;
}

const char *applog_git_rev(void) { return SM_GIT_REV; }

void applog_os(char *out, size_t n)
{
#ifdef _WIN32
    // RtlGetVersion: GetVersionEx answers 6.2 to a program without a compatibility manifest
    typedef LONG(WINAPI * RtlGetVersionFn)(OSVERSIONINFOW *);
    OSVERSIONINFOW v;
    memset(&v, 0, sizeof v);
    v.dwOSVersionInfoSize = sizeof v;
    RtlGetVersionFn f = (RtlGetVersionFn)(void (*)(void))GetProcAddress(GetModuleHandleA("ntdll.dll"), "RtlGetVersion");
    if (f && f(&v) == 0)
        snprintf(out, n, "Windows %lu.%lu.%lu x64", (unsigned long)v.dwMajorVersion, (unsigned long)v.dwMinorVersion,
                 (unsigned long)v.dwBuildNumber);
    else snprintf(out, n, "Windows x64");
#else
    struct utsname u;
    if (uname(&u) != 0) {
        snprintf(out, n, "unknown");
        return;
    }
#ifdef __APPLE__
    char ver[64] = "";
    size_t vn = sizeof ver;
    if (sysctlbyname("kern.osproductversion", ver, &vn, NULL, 0) == 0 && ver[0]) {
        snprintf(out, n, "macOS %s %s", ver, u.machine);
        return;
    }
#endif
    snprintf(out, n, "%s %s %s", u.sysname, u.release, u.machine);
#endif
}

// --- scrubbing ---------------------------------------------------------------------------------------

#define MAX_NEEDLES 96
typedef struct Needle {
    char s[APPLOG_PATH_MAX];
    char tag[32];
    size_t n;
} Needle;

static pthread_mutex_t s_mu = PTHREAD_MUTEX_INITIALIZER;
static Needle s_nd[MAX_NEEDLES];
static s32 s_nn;

static bool is_sep(char c) { return c == '/' || c == '\\'; }
static char fold(char c) { return is_sep(c) ? '/' : (char)tolower((unsigned char)c); }

static void add_locked(const char *needle, const char *tag)
{
    char p[APPLOG_PATH_MAX];
    snprintf(p, sizeof p, "%s", needle);
    size_t n = strlen(p);
    while (n > 1 && is_sep(p[n - 1])) p[--n] = 0;   // (a folder with or without its trailing separator)
    if (n < 4) return;
    for (s32 i = 0; i < s_nn; i++) {
        if (s_nd[i].n != n) continue;
        bool same = true;
        for (size_t k = 0; k < n && same; k++) same = fold(s_nd[i].s[k]) == fold(p[k]);
        if (same) {
            snprintf(s_nd[i].tag, sizeof s_nd[i].tag, "%s", tag);
            return;
        }
    }
    if (s_nn == MAX_NEEDLES) return;
    // longest first: a game image under the home folder is named as the image, not as <home>/...
    s32 at = s_nn;
    while (at > 0 && s_nd[at - 1].n < n) at--;
    memmove(&s_nd[at + 1], &s_nd[at], sizeof *s_nd * (size_t)(s_nn - at));
    snprintf(s_nd[at].s, sizeof s_nd[at].s, "%s", p);
    snprintf(s_nd[at].tag, sizeof s_nd[at].tag, "%s", tag);
    s_nd[at].n = n;
    s_nn++;
}

void applog_scrub_add(const char *needle, const char *tag)
{
    if (!needle || !*needle) return;
    pthread_mutex_lock(&s_mu);
    add_locked(needle, tag);
    pthread_mutex_unlock(&s_mu);
}

void applog_scrub_clear(void)
{
    pthread_mutex_lock(&s_mu);
    s_nn = 0;
    pthread_mutex_unlock(&s_mu);
}

void applog_scrub_defaults(void)
{
    // the game images the variables name (gamedata.h)
    static const char *const kRomVars[][2] = { { "SSB64_ROM", "ssb64" }, { "MELEE_ISO", "melee" }, { "BRAWL_ISO", "brawl" },
                                               { "SM4SH_WUA", "sm4sh" }, { "ULT_ARC", "ultimate" } };
    for (size_t i = 0; i < sizeof kRomVars / sizeof *kRomVars; i++) {
        char tag[32];
        snprintf(tag, sizeof tag, "<rom:%s>", kRomVars[i][1]);
        applog_scrub_add(getenv(kRomVars[i][0]), tag);
    }
#ifdef _WIN32
    applog_scrub_add(getenv("USERPROFILE"), "<home>");
    const char *user = getenv("USERNAME");
    if (user && *user) {   // (a profile folder named after the account, wherever a path spells it out)
        char p[256];
        snprintf(p, sizeof p, "\\Users\\%s", user);
        applog_scrub_add(p, "\\Users\\<user>");
    }
#else
    applog_scrub_add(getenv("HOME"), "<home>");
#endif
}

void applog_scrub_library(const char *list_path)
{
    FILE *f = list_path ? fopen(list_path, "r") : NULL;
    char line[APPLOG_PATH_MAX + 32];
    while (f && fgets(line, sizeof line, f)) {
        char *tab = strchr(line, '\t');
        if (line[0] == '#' || !tab) continue;
        char *p = tab + 1;
        p[strcspn(p, "\r\n")] = 0;
        applog_scrub_add(p, "<rom>");
        char *slash = NULL;   // its folder too (the other files beside a dump)
        for (char *c = p; *c; c++)
            if (is_sep(*c)) slash = c;
        if (slash) {
            *slash = 0;
            applog_scrub_add(p, "<romdir>");
        }
    }
    if (f) fclose(f);
}

void applog_scrub_image(const char *game_key, const char *path)
{
    if (!path || !*path) return;
    char tag[40], p[APPLOG_PATH_MAX];
    snprintf(tag, sizeof tag, "<rom:%s>", game_key);
    applog_scrub_add(path, tag);
    snprintf(p, sizeof p, "%s", path);
    char *slash = NULL;
    for (char *c = p; *c; c++)
        if (is_sep(*c)) slash = c;
    if (slash) {
        *slash = 0;
        snprintf(tag, sizeof tag, "<romdir:%s>", game_key);
        applog_scrub_add(p, tag);
    }
}

// A needle at s? Its length, else 0.
static size_t match_at(const char *s, size_t left, const Needle *nd)
{
    if (nd->n > left) return 0;
    for (size_t k = 0; k < nd->n; k++)
        if (fold(s[k]) != fold(nd->s[k])) return 0;
    return nd->n;
}

static size_t scrub_locked(const char *in, size_t n, char *out, size_t cap)
{
    size_t o = 0;
#define PUT(str, len)                                       \
    do {                                                    \
        size_t l_ = (len);                                  \
        if (o + l_ >= cap) l_ = cap > o + 1 ? cap - o - 1 : 0; \
        memcpy(out + o, (str), l_);                         \
        o += l_;                                            \
    } while (0)
    for (size_t i = 0; i < n;) {
        size_t m = 0;
        s32 hit = -1;
        for (s32 k = 0; k < s_nn && !m; k++)
            if ((m = match_at(in + i, n - i, &s_nd[k]))) hit = k;
        if (m) {
            PUT(s_nd[hit].tag, strlen(s_nd[hit].tag));
            i += m;
            continue;
        }
        if (isxdigit((unsigned char)in[i]) && (i == 0 || !isxdigit((unsigned char)in[i - 1]))) {
            size_t r = i;
            while (r < n && isxdigit((unsigned char)in[r])) r++;
            if (r - i >= 32) {
                PUT("<hex>", 5);
                i = r;
                continue;
            }
        }
        PUT(in + i, 1);
        i++;
    }
#undef PUT
    if (cap) out[o < cap ? o : cap - 1] = 0;
    return o;
}

size_t applog_scrub(const char *in, size_t n, char *out, size_t cap)
{
    pthread_mutex_lock(&s_mu);
    size_t r = scrub_locked(in, n, out, cap);
    pthread_mutex_unlock(&s_mu);
    return r;
}

// --- the folder ----------------------------------------------------------------------------------------

static bool name_matches(const char *name, const char *prefix, const char *ext)
{
    size_t n = strlen(name), pn = strlen(prefix), en = strlen(ext);
    return n > pn + en && !strncmp(name, prefix, pn) && !strcmp(name + n - en, ext);
}

static int cmp_desc(const void *a, const void *b) { return strcmp((const char *)b, (const char *)a); }

// The matching names in dir, newest (largest) first; malloc'd, *count set.
static char (*list_names(const char *dir, const char *prefix, const char *ext, s32 *count))[256]
{
    s32 cap = 64, n = 0;
    char(*names)[256] = malloc(sizeof *names * (size_t)cap);
#ifdef _WIN32
    char pat[APPLOG_PATH_MAX + 8];
    snprintf(pat, sizeof pat, "%s/*", dir);
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pat, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            if (!name_matches(fd.cFileName, prefix, ext) || strlen(fd.cFileName) >= 256) continue;
            if (n == cap) names = realloc(names, sizeof *names * (size_t)(cap *= 2));
            snprintf(names[n++], 256, "%s", fd.cFileName);
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
#else
    DIR *d = opendir(dir);
    for (struct dirent *e; d && (e = readdir(d));) {
        if (!name_matches(e->d_name, prefix, ext) || strlen(e->d_name) >= 256) continue;
        if (n == cap) names = realloc(names, sizeof *names * (size_t)(cap *= 2));
        snprintf(names[n++], 256, "%s", e->d_name);
    }
    if (d) closedir(d);
#endif
    qsort(names, (size_t)n, sizeof *names, cmp_desc);
    *count = n;
    return names;
}

s32 applog_rotate(const char *dir, const char *prefix, const char *ext, s32 keep)
{
    s32 n, gone = 0;
    char(*names)[256] = list_names(dir, prefix, ext, &n);
    for (s32 i = keep < 0 ? 0 : keep; i < n; i++) {
        char p[APPLOG_PATH_MAX + 260];
        snprintf(p, sizeof p, "%s/%s", dir, names[i]);
        if (remove(p) == 0) gone++;
    }
    free(names);
    return gone;
}

s32 applog_list(const char *dir, const char *prefix, const char *ext, char (*out)[APPLOG_PATH_MAX], s32 cap)
{
    s32 n, k = 0;
    char(*names)[256] = list_names(dir, prefix, ext, &n);
    for (s32 i = 0; i < n && k < cap; i++)
        if (snprintf(out[k], APPLOG_PATH_MAX, "%s/%s", dir, names[i]) < APPLOG_PATH_MAX) k++;
    free(names);
    return k;
}

// --- the file -------------------------------------------------------------------------------------------

static FILE *s_f;
static char s_path[APPLOG_PATH_MAX], s_dir[APPLOG_PATH_MAX], s_stamp[40], s_rooms[48];
static s32 s_nrooms;
// a partial line per source: 0 applog_write, 1 stdout, 2 stderr (the tee)
static char s_part[3][4096];
static size_t s_npart[3];

const char *applog_path(void) { return s_path; }
const char *applog_dir(void) { return s_dir; }

s64 applog_tell(void)
{
    pthread_mutex_lock(&s_mu);
    s64 o = s_f ? (s64)ftello(s_f) : -1;
    pthread_mutex_unlock(&s_mu);
    return o;
}

static void emit_locked(const char *line, size_t n)
{
    if (!s_f) return;
    char out[8192];
    size_t m = scrub_locked(line, n, out, sizeof out);
    fwrite(out, 1, m, s_f);
}

static void write_locked(s32 src, const char *buf, size_t n)
{
    char *part = s_part[src];
    size_t *np = &s_npart[src];
    for (size_t i = 0; i < n; i++) {
        char c = buf[i];
        if (c == '\r') continue;   // (Windows' line ends, and a progress line's redraws)
        part[(*np)++] = c;
        if (c == '\n' || *np == sizeof s_part[src] - 1) {
            if (c != '\n') part[(*np)++] = '\n';
            emit_locked(part, *np);
            *np = 0;
        }
    }
    if (s_f) fflush(s_f);
}

void applog_write(const char *buf, size_t n)
{
    pthread_mutex_lock(&s_mu);
    write_locked(0, buf, n);
    pthread_mutex_unlock(&s_mu);
}

void applog_printf(const char *fmt, ...)
{
    char b[2048];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    if (n < 0) return;
    applog_write(b, (size_t)n < sizeof b ? (size_t)n : sizeof b - 1);
}

static void name_path(char *out, size_t n)
{
    snprintf(out, n, "%s/" APPLOG_PREFIX "%s%s.log", s_dir, s_stamp, s_rooms);
}

// The game-image flags (gamedata.h GAMEDATA_USAGE) and what their value is called once scrubbed.
static const char *arg_tag(const char *flag)
{
    static const char *const kFlags[][2] = { { "--rom", "<rom:ssb64>" },      { "--iso", "<rom:melee>" }, { "--brawl-iso", "<rom:brawl>" },
                                             { "--sm4sh-wua", "<rom:sm4sh>" }, { "--ult-arc", "<rom:ultimate>" } };
    for (size_t i = 0; i < sizeof kFlags / sizeof *kFlags; i++)
        if (!strcmp(flag, kFlags[i][0])) return kFlags[i][1];
    return NULL;
}

const char *applog_open(const char *dir, int argc, char **argv)
{
    char d[APPLOG_PATH_MAX];
    if (dir && *dir) snprintf(d, sizeof d, "%s", dir);
    else if (!applog_default_dir(d, sizeof d)) return NULL;
    if (!sm_cache_mkdirs(d)) return NULL;
    applog_scrub_defaults();
    for (int i = 1; i + 1 < argc; i++) {
        const char *t = arg_tag(argv[i]);
        if (t) applog_scrub_add(argv[i + 1], t);
    }
    pthread_mutex_lock(&s_mu);
    snprintf(s_dir, sizeof s_dir, "%s", d);
    applog_stamp(s_stamp, sizeof s_stamp);
    s_rooms[0] = 0;
    s_nrooms = 0;
    // two runs in one second (two app instances on one machine): the second gets a suffix
    for (int k = 2; k < 100; k++) {
        name_path(s_path, sizeof s_path);
        struct stat st;
        if (stat(s_path, &st) != 0) break;
        char base[40];
        snprintf(base, sizeof base, "%.19s-%d", s_stamp, k);
        snprintf(s_stamp, sizeof s_stamp, "%s", base);
    }
    s_f = fopen(s_path, "wb");
    if (!s_f) {
        s_path[0] = 0;
        pthread_mutex_unlock(&s_mu);
        return NULL;
    }
    pthread_mutex_unlock(&s_mu);
    // the newest APPLOG_KEEP, this one among them
    applog_rotate(d, APPLOG_PREFIX, ".log", APPLOG_KEEP);
    char os[96], when[40];
    applog_os(os, sizeof os);
    snprintf(when, sizeof when, "%s", s_stamp);
    applog_printf("smashengine log %s\n", when);
    applog_printf("build    netplay %s (%016llx)  git %s  compiled %s %s\n", applog_build_short(), (unsigned long long)NETPLAY_BUILD_ID,
                  applog_git_rev()[0] ? applog_git_rev() : "?", __DATE__, __TIME__);
    applog_printf("os       %s\n", os);
    char cmd[2048] = "";
    for (int i = 0; i < argc; i++) {
        const char *a = argv[i];
        if (i == 0) {   // (the program's own path: only its name)
            const char *s = a;
            for (const char *c = a; *c; c++)
                if (is_sep(*c)) s = c + 1;
            a = s;
        }
        size_t l = strlen(cmd);
        snprintf(cmd + l, sizeof cmd - l, "%s%s", i ? " " : "", a);
    }
    applog_printf("command  %s\n", cmd);
    return s_path;
}

void applog_room(const char *code)
{
    if (!code || !*code) return;
    pthread_mutex_lock(&s_mu);
    if (s_f && s_nrooms < 2 && !strstr(s_rooms, code) && strlen(s_rooms) + strlen(code) + 2 < sizeof s_rooms) {
        char old[APPLOG_PATH_MAX];
        snprintf(old, sizeof old, "%s", s_path);
        fclose(s_f);
        size_t l = strlen(s_rooms);
        snprintf(s_rooms + l, sizeof s_rooms - l, "_%s", code);
        s_nrooms++;
        name_path(s_path, sizeof s_path);
        if (rename(old, s_path) != 0) snprintf(s_path, sizeof s_path, "%s", old);   // (kept under its first name)
        s_f = fopen(s_path, "ab");
    }
    pthread_mutex_unlock(&s_mu);
}

void applog_close(void)
{
    applog_tee_stop();
    pthread_mutex_lock(&s_mu);
    for (s32 src = 0; src < 3; src++)
        if (s_npart[src]) {
            s_part[src][s_npart[src]++] = '\n';
            emit_locked(s_part[src], s_npart[src]);
            s_npart[src] = 0;
        }
    if (s_f) fclose(s_f);
    s_f = NULL;
    pthread_mutex_unlock(&s_mu);
}

// --- the tee --------------------------------------------------------------------------------------------

typedef struct Tee {
    int fd;          // 1 or 2
    int orig;        // where it went before (-1: nowhere)
    int rd;          // the pipe's read end
    pthread_t th;
    bool on;
} Tee;
static Tee s_tee[2];

static void *tee_main(void *user)
{
    Tee *t = user;
    char buf[4096];
    for (;;) {
        int n = (int)sm_read(t->rd, buf, sizeof buf);
        if (n <= 0) break;   // every write end closed (applog_tee_stop)
        if (t->orig >= 0) {
            for (int o = 0; o < n;) {
                int w = (int)sm_write(t->orig, buf + o, (unsigned)(n - o));
                if (w <= 0) break;
                o += w;
            }
        }
        pthread_mutex_lock(&s_mu);
        write_locked(t->fd, buf, (size_t)n);
        pthread_mutex_unlock(&s_mu);
    }
    sm_close(t->rd);
    return NULL;
}

bool applog_tee_start(void)
{
    if (s_tee[0].on || s_tee[1].on) return true;
    fflush(stdout);
    fflush(stderr);
    for (int k = 0; k < 2; k++) {
        Tee *t = &s_tee[k];
        int fds[2];
        if (sm_pipe(fds) != 0) return k > 0;
        t->fd = k + 1;
        t->orig = sm_dup(t->fd);
        t->rd = fds[0];
        if (sm_dup2(fds[1], t->fd) < 0) {
            sm_close(fds[0]);
            sm_close(fds[1]);
            if (t->orig >= 0) sm_close(t->orig);
            return k > 0;
        }
        sm_close(fds[1]);   // the fd itself is now the only write end
        if (pthread_create(&t->th, NULL, tee_main, t) != 0) {
            sm_dup2(t->orig, t->fd);
            return k > 0;
        }
        t->on = true;
    }
    // stdout into a pipe would be fully buffered: by line, so the log and the console see each line as printed
    // (Windows' C library has no line buffering: unbuffered there)
#ifdef _WIN32
    setvbuf(stdout, NULL, _IONBF, 0);
#else
    setvbuf(stdout, NULL, _IOLBF, 0);
#endif
    return true;
}

void applog_tee_stop(void)
{
    fflush(stdout);
    fflush(stderr);
    for (int k = 0; k < 2; k++) {
        Tee *t = &s_tee[k];
        if (!t->on) continue;
        // putting the fd back closes the pipe's write end: the thread reads what's left, then the end
        if (t->orig >= 0) sm_dup2(t->orig, t->fd), sm_close(t->orig);
        else sm_close(t->fd);
        pthread_join(t->th, NULL);
        t->on = false;
    }
}
