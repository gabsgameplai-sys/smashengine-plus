// sampler.c — a main-thread CPU sampling profiler, LD_PRELOADed into the app on the Linux machine (where
// there's no perf and ptrace is limited to ancestors). tools/linux/perf.sh builds it there and
// tools/linux/sampsum.py reads its output.
//
//   gcc -O2 -shared -fPIC -o sampler.so sampler.c -lrt
//   SAMPLER_OUT=out/x.samp LD_PRELOAD=./sampler.so app/smashengine ...
//
// A timer on the main thread's CPU clock (SAMPLER_HZ, default 1000 per CPU second) interrupts it; each
// sample is the wall time since launch (ms), its weight (the timer's expirations it stands for) and the call stack (glibc's backtrace, through the unwind
// tables). At exit: a text file, "maps" lines (the executable mappings, to resolve addresses) and one
// "s T W a0 a1 ..." line per sample.
//
// SIGUSR1 dumps every thread's stack now (a hang: no debugger there either) to $SAMPLER_OUT.stacks, in the
// same format with W the thread id (sampsum.py --stacks prints them).
#define _GNU_SOURCE
#include <dirent.h>
#include <execinfo.h>
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#define MAXS 200000
#define DEPTH 20

static struct { uint32_t ms; uint16_t w; uint8_t n; void *pc[DEPTH]; } *s_buf;
static volatile uint32_t s_n;
static struct timespec s_t0;
static timer_t s_timer;

static void on_prof(int sig, siginfo_t *si, void *uc)
{
    (void)sig, (void)uc;
    uint32_t i = s_n;
    if (i >= MAXS) return;
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    s_buf[i].ms = (uint32_t)((t.tv_sec - s_t0.tv_sec) * 1000 + (t.tv_nsec - s_t0.tv_nsec) / 1000000);
    // CPU-clock timers expire on the kernel's tick (CONFIG_HZ): the expirations a signal stands for
    s_buf[i].w = (uint16_t)(1 + (si->si_overrun > 1000 ? 1000 : si->si_overrun));
    s_buf[i].n = (uint8_t)backtrace(s_buf[i].pc, DEPTH);
    s_n = i + 1;
}

static int s_dump_fd = -1;

static void put(const char *s) { (void)!write(s_dump_fd, s, strlen(s)); }

static void hex(char *o, unsigned long v)
{
    char t[24];
    int n = 0;
    do t[n++] = "0123456789abcdef"[v & 15], v >>= 4; while (v);
    while (n) *o++ = t[--n];
    *o = 0;
}

static void on_dump_thread(int sig)   // SIGUSR2, in each thread: its stack as one line
{
    (void)sig;
    void *pc[64];
    int n = backtrace(pc, 64);
    char line[64 * 20 + 64], *o = line;
    strcpy(o, "s 0 "), o += 4;
    hex(o, (unsigned long)syscall(SYS_gettid)), o += strlen(o);
    for (int i = 0; i < n; i++) *o++ = ' ', hex(o, (unsigned long)(uintptr_t)pc[i]), o += strlen(o);
    *o++ = '\n', *o = 0;
    put(line);
}

static void on_dump(int sig)   // SIGUSR1: the maps, then SIGUSR2 to every thread
{
    (void)sig;
    char path[512];
    snprintf(path, sizeof path, "%s.stacks", getenv("SAMPLER_OUT"));
    s_dump_fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (s_dump_fd < 0) return;
    FILE *m = fopen("/proc/self/maps", "r");
    char line[1024];
    while (m && fgets(line, sizeof line, m))
        if (strstr(line, " r-xp ")) put("maps "), put(line);
    if (m) fclose(m);
    DIR *d = opendir("/proc/self/task");
    struct dirent *e;
    while (d && (e = readdir(d)))
        if (e->d_name[0] != '.') syscall(SYS_tgkill, getpid(), atoi(e->d_name), SIGUSR2);
    if (d) closedir(d);
}

__attribute__((constructor)) static void sampler_start(void)
{
    if (!getenv("SAMPLER_OUT")) return;
    s_buf = calloc(MAXS, sizeof *s_buf);
    if (!s_buf) return;
    clock_gettime(CLOCK_MONOTONIC, &s_t0);
    void *warm[2];
    backtrace(warm, 2);   // (loads libgcc's unwinder outside the signal handler)
    struct sigaction sa = { 0 };
    sa.sa_sigaction = on_prof;
    sa.sa_flags = SA_SIGINFO | SA_RESTART;
    sigaction(SIGPROF, &sa, NULL);
    signal(SIGUSR1, on_dump);
    signal(SIGUSR2, on_dump_thread);
    clockid_t clk = CLOCK_THREAD_CPUTIME_ID;   // this (the main) thread's CPU time
    struct sigevent ev = { 0 };
    ev.sigev_notify = SIGEV_THREAD_ID;
    ev.sigev_signo = SIGPROF;
    ev._sigev_un._tid = (pid_t)syscall(SYS_gettid);
    if (timer_create(clk, &ev, &s_timer) != 0) return;
    long hz = getenv("SAMPLER_HZ") ? atol(getenv("SAMPLER_HZ")) : 1000;
    struct itimerspec it = { { 0, 1000000000L / hz }, { 0, 1000000000L / hz } };
    timer_settime(s_timer, 0, &it, NULL);
}

__attribute__((destructor)) static void sampler_stop(void)
{
    const char *out = getenv("SAMPLER_OUT");
    if (!out || !s_buf) return;
    timer_delete(s_timer);
    FILE *f = fopen(out, "w");
    if (!f) return;
    FILE *m = fopen("/proc/self/maps", "r");
    char line[1024];
    while (m && fgets(line, sizeof line, m))
        if (strstr(line, " r-xp ")) fprintf(f, "maps %s", line);
    if (m) fclose(m);
    for (uint32_t i = 0; i < s_n; i++) {
        fprintf(f, "s %u %u", s_buf[i].ms, s_buf[i].w);
        for (int k = 0; k < s_buf[i].n; k++) fprintf(f, " %lx", (unsigned long)(uintptr_t)s_buf[i].pc[k]);
        fputc('\n', f);
    }
    fclose(f);
}
