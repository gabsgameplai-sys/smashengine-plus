// loadtrace.c — see loadtrace.h.
#include "loadtrace.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#if defined(__APPLE__)
#include <sys/sysctl.h>
#include <sys/time.h>
#include <unistd.h>
#elif defined(__linux__)
#include <unistd.h>
#endif
#include <stdatomic.h>

// (a spin lock: marks are rare and short, and this stays free of any thread library)
static atomic_flag s_mu = ATOMIC_FLAG_INIT;
#define LOCK()                                                                                                         \
    do {                                                                                                               \
    } while (atomic_flag_test_and_set_explicit(&s_mu, memory_order_acquire))
#define UNLOCK() atomic_flag_clear_explicit(&s_mu, memory_order_release)

#define LT_MAX 64

typedef struct {
    char what[48];
    f64 ms;
} LtMark;

static LtMark s_marks[LT_MAX];
static s32 s_n;
static bool s_on, s_based;
static f64 s_base_mono;   // the monotonic clock (ms) at the process's start

static f64 mono_ms(void)
{
    struct timespec ts;
#if defined(_WIN32)
    timespec_get(&ts, TIME_UTC);   // (no monotonic clock in the C library there; a load's few seconds don't mind)
#else
    clock_gettime(CLOCK_MONOTONIC, &ts);
#endif
    return (f64)ts.tv_sec * 1e3 + (f64)ts.tv_nsec * 1e-6;
}

// How long ago (ms) the process started, by the OS's own record; negative when it gives none.
static f64 process_age_ms(void)
{
#if defined(__APPLE__)
    struct kinfo_proc kp;
    size_t len = sizeof kp;
    int mib[4] = { CTL_KERN, KERN_PROC, KERN_PROC_PID, (int)getpid() };
    if (sysctl(mib, 4, &kp, &len, NULL, 0) != 0 || len == 0) return -1.0;
    struct timeval now;
    gettimeofday(&now, NULL);
    const struct timeval st = kp.kp_proc.p_starttime;
    return (f64)(now.tv_sec - st.tv_sec) * 1e3 + (f64)(now.tv_usec - st.tv_usec) * 1e-3;
#elif defined(__linux__)
    FILE *f = fopen("/proc/self/stat", "r");
    if (!f) return -1.0;
    char buf[1024];
    size_t got = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[got] = 0;
    const char *p = strrchr(buf, ')');   // (the command name may hold spaces)
    if (!p) return -1.0;
    unsigned long long start = 0;
    s32 field = 2;
    for (p++; *p && field < 22; p++)
        if (*p == ' ') {
            field++;
            if (field == 22) start = strtoull(p + 1, NULL, 10);
        }
    struct timespec up;
    if (field != 22 || clock_gettime(CLOCK_BOOTTIME, &up) != 0) return -1.0;
    long hz = sysconf(_SC_CLK_TCK);
    if (hz <= 0) return -1.0;
    return ((f64)up.tv_sec * 1e3 + (f64)up.tv_nsec * 1e-6) - (f64)start * 1e3 / (f64)hz;
#else
    return -1.0;
#endif
}

static void base_locked(void)
{
    if (s_based) return;
    s_based = true;
    f64 age = process_age_ms();
    s_base_mono = mono_ms() - (age >= 0.0 && age < 600000.0 ? age : 0.0);
}

bool loadtrace_enabled(void)
{
    static s32 env = -1;
    if (env < 0) {
        const char *e = getenv("SM_LOADTRACE");
        env = e && *e && strcmp(e, "0") != 0;
    }
    return s_on || env;
}

f64 loadtrace_ms(void)
{
    LOCK();
    base_locked();
    f64 t = mono_ms() - s_base_mono;
    UNLOCK();
    return t;
}

static void add(const char *what, f64 t, f64 span_from)
{
    LOCK();
    f64 prev = s_n ? s_marks[s_n - 1].ms : 0.0;
    if (s_n < LT_MAX) {
        snprintf(s_marks[s_n].what, sizeof s_marks[s_n].what, "%s", what);
        s_marks[s_n].ms = t;
        s_n++;
    }
    UNLOCK();
    if (!loadtrace_enabled()) return;
    if (span_from >= 0.0)
        fprintf(stderr, "loadtrace: %8.1f ms  %s (%.1f ms, from %.1f)\n", t, what, t - span_from, span_from);
    else
        fprintf(stderr, "loadtrace: %8.1f ms  %s (+%.1f)\n", t, what, t - prev);
}

void loadtrace_mark(const char *what) { add(what, loadtrace_ms(), -1.0); }

void loadtrace_span(const char *what, f64 start_ms) { add(what, loadtrace_ms(), start_ms); }

void loadtrace_format(char *out, size_t n)
{
    if (!n) return;
    out[0] = 0;
    size_t at = 0;
    LOCK();
    for (s32 i = 0; i < s_n && at < n; i++) {
        int w = snprintf(out + at, n - at, "%s%s %.0f", i ? ", " : "", s_marks[i].what, s_marks[i].ms);
        if (w < 0) break;
        at += (size_t)w;
    }
    UNLOCK();
}

void loadtrace_summary(const char *tag)
{
    char line[2048];
    size_t at = 0;
    f64 now = loadtrace_ms();
    LOCK();
    f64 prev = 0.0;
    for (s32 i = 0; i < s_n && at < sizeof line; i++) {
        int w = snprintf(line + at, sizeof line - at, "%s%s +%.0f", i ? ", " : "", s_marks[i].what, s_marks[i].ms - prev);
        if (w < 0) break;
        at += (size_t)w;
        prev = s_marks[i].ms;
    }
    if (at >= sizeof line) line[sizeof line - 1] = 0;
    if (!s_n) line[0] = 0;
    s_n = 0;
    UNLOCK();
    fprintf(stderr, "load: %s %.0f ms after the process started | %s\n", tag, now, line);
}
