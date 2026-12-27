// frontend_crashlog — what a crash leaves in the run's log (crashlog.h).
//
//   frontend_crashlog
//
// Checks: a child opens a log, installs the handlers (and the import report's after them, as the app does), says
// where it is, and dies of a null read, a trap and an abort in turn. Each time the child dies of its own signal
// (the system's crash report still comes), and its log ends in a CRASH block that names the signal, the place
// and tick, the main image's load address and a stack frame in the function that crashed; no path in it.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "applog.h"
#include "crashlog.h"
#include "importreport.h"

static int s_fail;
#define CHECK(c, ...)                                                                                                  \
    do {                                                                                                               \
        if (!(c)) {                                                                                                    \
            s_fail++;                                                                                                  \
            fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__);                                                       \
            fprintf(stderr, __VA_ARGS__);                                                                              \
            fprintf(stderr, "\n");                                                                                     \
        }                                                                                                              \
    } while (0)

#ifdef _WIN32
int main(void)
{
    printf("SKIP: frontend_crashlog forks (POSIX); the Windows handler is checked by hand\n");
    return 0;
}
#else
#include <signal.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static char *slurp(const char *p)
{
    FILE *f = fopen(p, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *b = malloc((size_t)n + 1);
    if (b && fread(b, 1, (size_t)n, f) != (size_t)n) n = 0;
    if (b) b[n] = 0;
    fclose(f);
    return b;
}

static volatile int *volatile s_null;

__attribute__((noinline)) static void crash_here_null(void) { (void)*s_null; }
__attribute__((noinline)) static void crash_here_trap(void) { __builtin_trap(); }
__attribute__((noinline)) static void crash_here_abort(void) { abort(); }

static void one(const char *dir, int kind, int want_sig, const char *sig_word, const char *fn)
{
    char sub[512];
    snprintf(sub, sizeof sub, "%s/%d", dir, kind);
    mkdir(sub, 0755);
    char logp[1024] = "";
    int pfd[2];
    if (pipe(pfd) != 0) return;
    pid_t pid = fork();
    if (pid == 0) {
        close(pfd[0]);
        char *av[] = { "frontend_crashlog", NULL };
        const char *lp = applog_open(sub, 1, av);
        if (lp && write(pfd[1], lp, strlen(lp) + 1) < 0) _exit(3);
        close(pfd[1]);
        applog_tee_start();
        crashlog_install();
        importreport_install_crash_hook();   // (installed later, as libjobs does: it hands the crash on)
        crashlog_where("css", 5965);
        printf("a line before the crash\n");
        fflush(stdout);
        usleep(50000);   // (the tee copies it)
        if (kind == 0) crash_here_null();
        if (kind == 1) crash_here_trap();
        if (kind == 2) crash_here_abort();
        _exit(0);
    }
    close(pfd[1]);
    if (read(pfd[0], logp, sizeof logp - 1) < 0) logp[0] = 0;
    close(pfd[0]);
    int ws = 0;
    waitpid(pid, &ws, 0);
    CHECK(WIFSIGNALED(ws) && WTERMSIG(ws) == want_sig, "%s: the child died of its own signal (status %d)", sig_word, ws);
    char *t = logp[0] ? slurp(logp) : NULL;
    CHECK(t != NULL, "%s: the child's log %s", sig_word, logp);
    if (!t) return;
    const char *c = strstr(t, "crash: CRASH: ");
    CHECK(c && strstr(c, sig_word), "%s: the CRASH block names the signal:\n%s", sig_word, t);
    CHECK(c && strstr(c, "while [css] at tick 5965"), "%s: the place and tick:\n%s", sig_word, t);
    CHECK(c && strstr(c, "the main thread"), "%s: the thread:\n%s", sig_word, t);
    CHECK(c && strstr(c, "loaded at 0x"), "%s: the image's load address:\n%s", sig_word, t);
#ifdef __APPLE__
    // (macOS' dladdr names local symbols too; a function that only calls abort may be folded into another's cold code, so
    // its caller's frame counts as well)
    CHECK(c && (strstr(c, fn) || strstr(c, " one+")), "%s: a stack frame in %s or its caller:\n%s", sig_word, fn, t);
#else
    (void)fn;
    CHECK(c && strstr(c, "frontend_crashlog+0x"), "%s: stack frames as module+offset:\n%s", sig_word, t);   // (Linux names exported ones only)
#endif
    CHECK(c && strstr(c, "crash: end"), "%s: the block's end:\n%s", sig_word, t);
    CHECK(strstr(t, "a line before the crash") != NULL, "%s: the lines before it are kept:\n%s", sig_word, t);
    const char *home = getenv("HOME");
    CHECK(!home || strlen(home) < 4 || !strstr(t, home), "%s: no home path in the log", sig_word);
    free(t);
}

int main(void)
{
    char dir[] = "/tmp/frontend_crashlog_XXXXXX";
    if (!mkdtemp(dir)) {
        printf("FAIL: no temp dir\n");
        return 1;
    }
    one(dir, 0, SIGSEGV, "SIGSEGV", "crash_here_null");
    one(dir, 1, SIGTRAP, "SIGTRAP", "crash_here_trap");
    one(dir, 2, SIGABRT, "SIGABRT", "crash_here_abort");
    char cmd[600];
    snprintf(cmd, sizeof cmd, "rm -rf '%s'", dir);
    if (system(cmd) != 0) { }
    if (s_fail) {
        printf("frontend_crashlog: %d failures\n", s_fail);
        return 1;
    }
    printf("frontend_crashlog: ok\n");
    return 0;
}
#endif
