// crashlog.c — see crashlog.h.
#if defined(__linux__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE   // (REG_RIP and Dl_info, before any system header: the build does not always define it)
#endif
#include "crashlog.h"

#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "applog.h"

static const char *volatile s_where;
static volatile u64 s_tick;

void crashlog_where(const char *where, u64 tick)
{
    s_where = where;
    s_tick = tick;
}

static const char *base_name(const char *p)
{
    if (!p) return "?";
    const char *b = p;
    for (const char *q = p; *q; q++)
        if (*q == '/' || *q == '\\') b = q + 1;
    return b;
}

#ifdef _WIN32
// --- Windows ---------------------------------------------------------------------------------------------
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <fcntl.h>
#include <io.h>

static volatile LONG s_in;
static HANDLE s_file = INVALID_HANDLE_VALUE;
static void (*volatile s_hook)(int sig);
static HMODULE s_dbghelp;   // (loaded at install: LoadLibrary inside the handler takes the loader lock another thread may hold)

void crashlog_set_hook(void (*fn)(int sig)) { s_hook = fn; }

static void out(const char *s)
{
    const DWORD n = (DWORD)strlen(s);
    DWORD w;
    if (s_file != INVALID_HANDLE_VALUE) WriteFile(s_file, s, n, &w, NULL);
    HANDLE e = GetStdHandle(STD_ERROR_HANDLE);
    if (e && e != INVALID_HANDLE_VALUE) WriteFile(e, s, n, &w, NULL);
}

static void outf(const char *fmt, ...)
{
    char b[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    out(b);
}

static void open_log(void)
{
    const char *p = applog_path();
    if (p && *p) s_file = CreateFileA(p, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
}

static void frame_line(int i, void *pc)
{
    HMODULE m = NULL;
    char name[MAX_PATH] = "?";
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)pc, &m) && m)
        GetModuleFileNameA(m, name, sizeof name);
    outf("crash:   #%-2d %s+0x%llx (pc %p)\n", i, base_name(name), m ? (unsigned long long)((const char *)pc - (const char *)m) : 0ull, pc);
}

typedef BOOL(WINAPI *MiniDumpFn)(HANDLE, DWORD, HANDLE, int, void *, void *, void *);
typedef struct { DWORD tid; EXCEPTION_POINTERS *ep; BOOL client; } SmDumpExc;   // MINIDUMP_EXCEPTION_INFORMATION

static void write_dump(EXCEPTION_POINTERS *ep)
{
    const char *dir = applog_dir();
    if (!dir || !*dir) return;
    HMODULE dh = s_dbghelp;
    MiniDumpFn f = dh ? (MiniDumpFn)(void (*)(void))GetProcAddress(dh, "MiniDumpWriteDump") : NULL;
    if (!f) return;
    char stamp[40], path[APPLOG_PATH_MAX + 64];
    applog_stamp(stamp, sizeof stamp);
    snprintf(path, sizeof path, "%s/%s%s.dmp", dir, APPLOG_PREFIX, stamp);
    HANDLE h = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    SmDumpExc x = { GetCurrentThreadId(), ep, FALSE };
    // MiniDumpNormal | MiniDumpWithThreadInfo: the stacks and the threads, a few hundred KB
    const BOOL ok = f(GetCurrentProcess(), GetCurrentProcessId(), h, 0x00000000 | 0x00001000, ep ? &x : NULL, NULL, NULL);
    const DWORD err = ok ? 0 : GetLastError();   // (HRESULT-style: 0x8007xxxx is a Win32 error)
    CloseHandle(h);
    if (ok) outf("crash: a minidump: %s%s.dmp beside this log\n", APPLOG_PREFIX, stamp);
    else outf("crash: the minidump failed (error 0x%08lx): %s%s.dmp beside this log\n", (unsigned long)err, APPLOG_PREFIX, stamp);
    applog_rotate(dir, APPLOG_PREFIX, ".dmp", 3);
}

static void report(const char *what, DWORD code, void *addr, EXCEPTION_POINTERS *ep)
{
    open_log();
    outf("\ncrash: CRASH: %s (code 0x%08lx) at %p, thread %lu", what, (unsigned long)code, addr, (unsigned long)GetCurrentThreadId());
    {
        typedef HRESULT(WINAPI * GetDescFn)(HANDLE, PWSTR *);
        GetDescFn gd = (GetDescFn)(void (*)(void))GetProcAddress(GetModuleHandleA("kernel32.dll"), "GetThreadDescription");
        PWSTR wn = NULL;
        if (gd && SUCCEEDED(gd(GetCurrentThread(), &wn)) && wn) {
            char nm[128];
            WideCharToMultiByte(CP_UTF8, 0, wn, -1, nm, sizeof nm, NULL, NULL);
            if (nm[0]) outf(" (%s)", nm);
            LocalFree(wn);
        }
    }
    const char *w = s_where;
    outf("\ncrash: while [%s] at tick %llu; build %s (%s)\n", w ? w : "starting", (unsigned long long)s_tick, applog_build_short(), applog_git_rev());
    if (ep && ep->ExceptionRecord && ep->ExceptionRecord->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && ep->ExceptionRecord->NumberParameters >= 2)
        outf("crash: a %s of address 0x%llx\n", ep->ExceptionRecord->ExceptionInformation[0] == 0 ? "read" : ep->ExceptionRecord->ExceptionInformation[0] == 8 ? "execution" : "write",
             (unsigned long long)ep->ExceptionRecord->ExceptionInformation[1]);
    outf("crash: the main image at %p; its stack (module+offset):\n", (void *)GetModuleHandleA(NULL));
    void *fr[64];
    const USHORT n = RtlCaptureStackBackTrace(0, 64, fr, NULL);
    if (addr) frame_line(-1, addr);
    for (USHORT i = 0; i < n; i++) frame_line(i, fr[i]);
    write_dump(ep);
    out("crash: end\n");
    if (s_file != INVALID_HANDLE_VALUE) FlushFileBuffers(s_file), CloseHandle(s_file), s_file = INVALID_HANDLE_VALUE;
    void (*hook)(int) = s_hook;
    if (hook) hook(ep ? SIGSEGV : SIGABRT);   // (the import report's, when an import was running)
}

static LPTOP_LEVEL_EXCEPTION_FILTER s_prev_filter;

static LONG WINAPI on_exception(EXCEPTION_POINTERS *ep)
{
    if (InterlockedExchange(&s_in, 1) == 0) {
        const DWORD code = ep && ep->ExceptionRecord ? ep->ExceptionRecord->ExceptionCode : 0;
        const char *what = code == EXCEPTION_ACCESS_VIOLATION ? "an access violation"
                         : code == EXCEPTION_STACK_OVERFLOW ? "a stack overflow"
                         : code == EXCEPTION_ILLEGAL_INSTRUCTION ? "an illegal instruction"
                         : code == EXCEPTION_INT_DIVIDE_BY_ZERO ? "an integer divide by zero"
                         : code == EXCEPTION_BREAKPOINT ? "a breakpoint (a trap)"
                         : "an unhandled exception";
        report(what, code, ep && ep->ExceptionRecord ? ep->ExceptionRecord->ExceptionAddress : NULL, ep);
        if (s_prev_filter) return s_prev_filter(ep);
        TerminateProcess(GetCurrentProcess(), code ? code : 3);   // (at once: no exit() with the other threads still running)
    }
    return s_prev_filter ? s_prev_filter(ep) : EXCEPTION_CONTINUE_SEARCH;
}

static void (*s_prev_abrt)(int);

static void on_abort(int sig)
{
    if (InterlockedExchange(&s_in, 1) == 0) {
        report("abort", 0, NULL, NULL);
        if (!s_prev_abrt || s_prev_abrt == SIG_ERR || s_prev_abrt == SIG_DFL) TerminateProcess(GetCurrentProcess(), 3);
    }
    signal(sig, s_prev_abrt && s_prev_abrt != SIG_ERR ? s_prev_abrt : SIG_DFL);
    raise(sig);
}

void crashlog_install(void)
{
    static bool done;
    if (done) return;
    done = true;
    s_dbghelp = LoadLibraryA("dbghelp.dll");
    s_prev_filter = SetUnhandledExceptionFilter(on_exception);
    s_prev_abrt = signal(SIGABRT, on_abort);
    ULONG guarantee = 32 * 1024;   // room for the handler on a stack overflow (this thread; workers have the system's)
    SetThreadStackGuarantee(&guarantee);
}

#else
// --- macOS, Linux ----------------------------------------------------------------------------------------

void crashlog_set_hook(void (*fn)(int sig)) { (void)fn; }   // (the signal chain calls the import report's handler)
#include <dlfcn.h>
#include <execinfo.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#ifdef __APPLE__
#include <sys/ucontext.h>
#else
#include <ucontext.h>   // (REG_RIP: _GNU_SOURCE, the build's)
#endif
#include <unistd.h>
#ifdef __linux__
#include <sys/syscall.h>
#endif

static volatile sig_atomic_t s_in;
static int s_fd = -1;

static void out(const char *s)
{
    const size_t n = strlen(s);
    if (s_fd >= 0 && write(s_fd, s, n) < 0) { }
    // the console the app started from: stderr is the tee's pipe, which nobody may read again
    if (write(STDERR_FILENO, s, n) < 0) { }
}

static void outf(const char *fmt, ...)
{
    char b[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    out(b);
}

static const char *sig_name(int sig)
{
    switch (sig) {
    case SIGSEGV: return "SIGSEGV (a bad memory access)";
    case SIGBUS: return "SIGBUS (a bad memory access)";
    case SIGILL: return "SIGILL (an illegal instruction)";
    case SIGFPE: return "SIGFPE (an arithmetic fault)";
    case SIGTRAP: return "SIGTRAP (a trap: a compiler-inserted check or a breakpoint)";
    case SIGABRT: return "SIGABRT (abort: a failed check in a library, or a double free)";
    default: return "a signal";
    }
}

static void *fault_pc(void *ucv)
{
    ucontext_t *uc = ucv;
    if (!uc) return NULL;
#if defined(__APPLE__) && defined(__aarch64__)
    return uc->uc_mcontext ? (void *)uc->uc_mcontext->__ss.__pc : NULL;
#elif defined(__APPLE__) && defined(__x86_64__)
    return uc->uc_mcontext ? (void *)uc->uc_mcontext->__ss.__rip : NULL;
#elif defined(__linux__) && defined(__aarch64__)
    return (void *)uc->uc_mcontext.pc;
#elif defined(__linux__) && defined(__x86_64__)
    return (void *)uc->uc_mcontext.gregs[REG_RIP];
#else
    return NULL;
#endif
}

static void frame_line(int i, void *pc)
{
    Dl_info d;
    memset(&d, 0, sizeof d);
    if (pc && dladdr(pc, &d) && d.dli_fbase) {
        const unsigned long long off = (unsigned long long)((const char *)pc - (const char *)d.dli_fbase);
        if (d.dli_sname && d.dli_saddr)
            outf("crash:   #%-2d %s+0x%llx %s+%llu (pc %p)\n", i, base_name(d.dli_fname), off, d.dli_sname,
                 (unsigned long long)((const char *)pc - (const char *)d.dli_saddr), pc);
        else outf("crash:   #%-2d %s+0x%llx (pc %p)\n", i, base_name(d.dli_fname), off, pc);
    } else outf("crash:   #%-2d ? (pc %p)\n", i, pc);
}

static bool is_main(void)
{
#ifdef __APPLE__
    return pthread_main_np() != 0;
#else
    return getpid() == (pid_t)syscall(SYS_gettid);
#endif
}

static struct sigaction s_prev[32];
static const int kSig[] = { SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGTRAP, SIGABRT };

static void on_signal(int sig, siginfo_t *si, void *uc)
{
    if (!s_in) {
        s_in = 1;
        const char *p = applog_path();
        if (p && *p) s_fd = open(p, O_WRONLY | O_APPEND);
        char tn[64] = "";
        pthread_getname_np(pthread_self(), tn, sizeof tn);
        void *pc = fault_pc(uc);
        outf("\ncrash: CRASH: %s, fault address %p, pc %p, on %s%s%s\n", sig_name(sig), si ? si->si_addr : NULL, pc,
             is_main() ? "the main thread" : "a thread", tn[0] ? " " : "", tn[0] ? tn : "");
        const char *w = s_where;
        outf("crash: while [%s] at tick %llu; build %s (%s)\n", w ? w : "starting", (unsigned long long)s_tick, applog_build_short(), applog_git_rev());
        Dl_info d;
        if (dladdr((void *)&crashlog_install, &d) && d.dli_fbase) outf("crash: %s loaded at %p; the stack (module+offset):\n", base_name(d.dli_fname), d.dli_fbase);
        if (pc) frame_line(-1, pc);
        void *fr[64];
        const int n = backtrace(fr, 64);
        for (int i = 0; i < n; i++) frame_line(i, fr[i]);
        out("crash: end\n");
        if (s_fd >= 0) fsync(s_fd), close(s_fd), s_fd = -1;
    }
    // the previous handler (the import report's), then the default action: the system's crash report
    if (sig > 0 && sig < 32) {
        const struct sigaction *pv = &s_prev[sig];
        if (pv->sa_flags & SA_SIGINFO) {
            if (pv->sa_sigaction) { sigaction(sig, pv, NULL); pv->sa_sigaction(sig, si, uc); }
        } else if (pv->sa_handler != SIG_DFL && pv->sa_handler != SIG_IGN && pv->sa_handler) {
            sigaction(sig, pv, NULL);
            pv->sa_handler(sig);
        }
    }
    signal(sig, SIG_DFL);
    raise(sig);
}

void crashlog_install(void)
{
    static bool done;
    if (done) return;
    done = true;
    static char alt[64 * 1024];   // a stack overflow still reports (this thread's)
    stack_t ss = { .ss_sp = alt, .ss_size = sizeof alt, .ss_flags = 0 };
    sigaltstack(&ss, NULL);
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_sigaction = on_signal;
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
    sigemptyset(&sa.sa_mask);
    for (size_t i = 0; i < sizeof kSig / sizeof kSig[0]; i++) sigaction(kSig[i], &sa, &s_prev[kSig[i]]);
    void *warm[2];
    backtrace(warm, 2);   // (its first call loads libgcc on Linux: not inside a handler)
}
#endif
