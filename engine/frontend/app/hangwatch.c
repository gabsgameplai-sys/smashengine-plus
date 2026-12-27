// hangwatch.c — see hangwatch.h.
#include "hangwatch.h"

#include <stdio.h>
#include <stdlib.h>
#include <stddef.h>
#include <string.h>

#include <SDL3/SDL.h>

#define HW_MAX_SAMPLES 300   // a hang's samples (3 s at 10 ms; a longer one keeps its first 3 s)
#define HW_DEPTH 40          // frames a sample
#define HW_SHOW_STACKS 4     // stacks a report lists
#define HW_SHOW_FRAMES 18    // frames a listed stack shows
#define HW_PERIOD_NS 10000000ull
#define HW_LONG_NS 3000000000ull   // a frame still running after this is reported then as well

typedef struct Sample {
    u64 pc[HW_DEPTH];
    u32 n;
} Sample;

static struct {
    SDL_Thread *thr;
    SDL_AtomicInt quit;
    SDL_AtomicInt seq;              // frames begun on the watched thread
    volatile u64 start_ns;          // the current frame's start (written before seq moves)
    const char *volatile where;
    volatile u64 tick;
    u64 thresh_ns;
    bool ok;                        // the platform can sample
    Sample s[HW_MAX_SAMPLES];
    u32 ns;
} W;

static u64 hash_stack(const Sample *s)
{
    u64 h = 1469598103934665603ull;
    for (u32 i = 0; i < s->n; i++) h = (h ^ s->pc[i]) * 1099511628211ull;
    return h;
}

// ---- the platforms ----------------------------------------------------------------------------------------

#if defined(_WIN32) && defined(_M_X64) || defined(_WIN32) && defined(__x86_64__)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#define HW_COPY_MAX (512u * 1024u)
static HANDLE s_thread;
static DWORD64 s_stack_hi;
static u8 *s_copy;

static bool plat_init(void)
{
    if (!DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &s_thread,
                         THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, 0))
        return false;
    s_stack_hi = (DWORD64)(uintptr_t)((NT_TIB *)NtCurrentTeb())->StackBase;
    s_copy = malloc(HW_COPY_MAX);
    return s_copy != NULL;
}

static void rebase(DWORD64 *v, DWORD64 lo, DWORD64 hi, DWORD64 delta)
{
    if (*v >= lo && *v < hi) *v += delta;
}

static bool plat_sample(Sample *out)
{
    CONTEXT c;
    memset(&c, 0, sizeof c);
    c.ContextFlags = CONTEXT_FULL;
    if (SuspendThread(s_thread) == (DWORD)-1) return false;
    // (between the suspend and the resume: no allocation, no lock, no log; only the context and a copy of the stack)
    size_t len = 0;
    const bool got = GetThreadContext(s_thread, &c) != 0;
    if (got && c.Rsp < s_stack_hi && s_stack_hi - c.Rsp < (64u << 20)) {
        len = (size_t)(s_stack_hi - c.Rsp);
        if (len > HW_COPY_MAX) len = HW_COPY_MAX;
        memcpy(s_copy, (const void *)(uintptr_t)c.Rsp, len);
    }
    ResumeThread(s_thread);
    if (!got || !len) return false;
    // Unwind the copy: every pointer into the copied range (registers, saved frame pointers on the stack) moved onto it.
    const DWORD64 lo = c.Rsp, hi = c.Rsp + len, delta = (DWORD64)(uintptr_t)s_copy - c.Rsp;
    for (size_t i = 0; i + 8 <= len; i += 8) rebase((DWORD64 *)(void *)(s_copy + i), lo, hi, delta);
    DWORD64 *regs[] = { &c.Rax, &c.Rcx, &c.Rdx, &c.Rbx, &c.Rsp, &c.Rbp, &c.Rsi, &c.Rdi, &c.R8, &c.R9, &c.R10, &c.R11, &c.R12, &c.R13, &c.R14, &c.R15 };
    for (size_t i = 0; i < sizeof regs / sizeof regs[0]; i++) rebase(regs[i], lo, hi, delta);
    const DWORD64 clo = (DWORD64)(uintptr_t)s_copy, chi = clo + len;
    out->n = 0;
    while (out->n < HW_DEPTH && c.Rip) {
        out->pc[out->n++] = c.Rip;
        DWORD64 base = 0;
        PRUNTIME_FUNCTION f = RtlLookupFunctionEntry(c.Rip, &base, NULL);
        if (!f) {   // a leaf: its return address is at the stack's top
            if (c.Rsp < clo || c.Rsp + 8 > chi) break;
            c.Rip = *(const DWORD64 *)(uintptr_t)c.Rsp;
            c.Rsp += 8;
        } else {
            void *hd = NULL;
            DWORD64 ef = 0;
            RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, c.Rip, f, &c, &hd, &ef, NULL);
        }
        if (c.Rsp < clo || c.Rsp > chi) break;
    }
    return out->n > 0;
}

static void plat_name(u64 pc, char *buf, size_t n)
{
    HMODULE m = NULL;
    char path[MAX_PATH] = "?";
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)(uintptr_t)pc, &m) && m)
        GetModuleFileNameA(m, path, sizeof path);
    const char *b = path;
    for (const char *q = path; *q; q++)
        if (*q == '/' || *q == '\\') b = q + 1;
    snprintf(buf, n, "%s+0x%llx", b, m ? (unsigned long long)(pc - (u64)(uintptr_t)m) : (unsigned long long)pc);
}

#elif defined(__APPLE__)
#include <dlfcn.h>
#include <mach/mach.h>
#include <pthread.h>

static thread_act_t s_thread;
static uintptr_t s_stack_lo, s_stack_hi;

static bool plat_init(void)
{
    s_thread = mach_thread_self();
    pthread_t self = pthread_self();
    s_stack_hi = (uintptr_t)pthread_get_stackaddr_np(self);
    s_stack_lo = s_stack_hi - pthread_get_stacksize_np(self);
    return true;
}

static u64 strip(u64 p) { return p & 0x00007fffffffffffull; }   // (arm64e's pointer signatures)

static bool plat_sample(Sample *out)
{
    if (thread_suspend(s_thread) != KERN_SUCCESS) return false;
    // (suspended: plain reads of its own stack only)
    out->n = 0;
#if defined(__aarch64__)
    arm_thread_state64_t st;
    mach_msg_type_number_t cnt = ARM_THREAD_STATE64_COUNT;
    const bool got = thread_get_state(s_thread, ARM_THREAD_STATE64, (thread_state_t)&st, &cnt) == KERN_SUCCESS;
    u64 pc = got ? strip((u64)arm_thread_state64_get_pc(st)) : 0, lr = got ? strip((u64)arm_thread_state64_get_lr(st)) : 0;
    uintptr_t fp = got ? (uintptr_t)arm_thread_state64_get_fp(st) : 0;
    if (got) {
        out->pc[out->n++] = pc;
        if (lr && out->n < HW_DEPTH) out->pc[out->n++] = lr;   // (a leaf that hasn't pushed its frame: its caller; else the frame walk repeats it)
    }
#else
    x86_thread_state64_t st;
    mach_msg_type_number_t cnt = x86_THREAD_STATE64_COUNT;
    const bool got = thread_get_state(s_thread, x86_THREAD_STATE64, (thread_state_t)&st, &cnt) == KERN_SUCCESS;
    uintptr_t fp = got ? (uintptr_t)st.__rbp : 0;
    if (got) out->pc[out->n++] = st.__rip;
#endif
    while (got && out->n < HW_DEPTH && fp >= s_stack_lo && fp + 16 <= s_stack_hi && !(fp & 7)) {
        const uintptr_t next = ((const uintptr_t *)fp)[0];
        const u64 ret = strip((u64)((const uintptr_t *)fp)[1]);
        if (!ret) break;
        if (!(out->n == 2 && ret == out->pc[1])) out->pc[out->n++] = ret;
        if (next <= fp) break;
        fp = next;
    }
    thread_resume(s_thread);
    return out->n > 0;
}

static void plat_name(u64 pc, char *buf, size_t n)
{
    Dl_info di;
    if (dladdr((const void *)(uintptr_t)pc, &di) && di.dli_fname) {
        const char *b = strrchr(di.dli_fname, '/');
        b = b ? b + 1 : di.dli_fname;
        if (di.dli_sname)
            snprintf(buf, n, "%s+0x%llx %s+%llu", b, (unsigned long long)(pc - (u64)(uintptr_t)di.dli_fbase), di.dli_sname,
                     (unsigned long long)(pc - (u64)(uintptr_t)di.dli_saddr));
        else
            snprintf(buf, n, "%s+0x%llx", b, (unsigned long long)(pc - (u64)(uintptr_t)di.dli_fbase));
    } else {
        snprintf(buf, n, "0x%llx", (unsigned long long)pc);
    }
}

#else
static bool plat_init(void) { return false; }
static bool plat_sample(Sample *out) { (void)out; return false; }
static void plat_name(u64 pc, char *buf, size_t n) { snprintf(buf, n, "0x%llx", (unsigned long long)pc); }
#endif

// ---- the report -------------------------------------------------------------------------------------------

static char s_self[64];   // the app's own module's name as plat_name prints it ("smashengine+"), set by hangwatch_start

static void report(u64 ms, const char *where, u64 tick, bool ongoing)
{
    if (!W.ns) return;
    // group: each distinct stack once, with its count (W.ns is small: quadratic is fine)
    static u64 hs[HW_MAX_SAMPLES];
    static u32 cnt[HW_MAX_SAMPLES], first[HW_MAX_SAMPLES];
    u32 nd = 0;
    for (u32 i = 0; i < W.ns; i++) {
        const u64 h = hash_stack(&W.s[i]);
        u32 k = 0;
        while (k < nd && hs[k] != h) k++;
        if (k == nd) hs[nd] = h, cnt[nd] = 0, first[nd] = i, nd++;
        cnt[k]++;
    }
    SDL_Log("hang: frame of %llu ms%s at tick %llu [%s]: %u samples, %u stack%s", (unsigned long long)ms, ongoing ? " so far" : "",
            (unsigned long long)tick, where ? where : "?", (unsigned)W.ns, (unsigned)nd, nd == 1 ? "" : "s");
    for (u32 shown = 0; shown < HW_SHOW_STACKS && shown < nd; shown++) {
        u32 best = 0;
        for (u32 k = 1; k < nd; k++)
            if (cnt[k] > cnt[best]) best = k;
        if (!cnt[best]) break;
        const Sample *s = &W.s[first[best]];
        char line[2400];
        int o = snprintf(line, sizeof line, "hang:   %ux:", (unsigned)cnt[best]);
        // the innermost frames as they are (where it waits: a driver, the kernel), then the app's own only (a system library's frames
        // between two of ours read as "..."), so the budget goes to the frames that say which of our calls it was
        bool gap = false;
        for (u32 f = 0, shown_f = 0; f < s->n && shown_f < HW_SHOW_FRAMES && o > 0 && (size_t)o < sizeof line - 160; f++) {
            char nm[160];
            plat_name(s->pc[f], nm, sizeof nm);
            if (f >= 3 && s_self[0] && strncmp(nm, s_self, strlen(s_self))) {
                gap = true;
                continue;
            }
            o += snprintf(line + o, sizeof line - (size_t)o, "%s%s %s", f ? " <-" : "", gap ? " ... <-" : "", nm);
            gap = false, shown_f++;
        }
        SDL_Log("%s", line);
        cnt[best] = 0;
    }
}

static int watcher(void *unused)
{
    (void)unused;
    SDL_SetCurrentThreadPriority(SDL_THREAD_PRIORITY_HIGH);
    int seen = -1;           // the frame the samples are of
    bool long_said = false;
    u64 t0 = 0, tick = 0;
    const char *where = NULL;
    while (!SDL_GetAtomicInt(&W.quit)) {
        SDL_DelayNS(HW_PERIOD_NS);
        const int sq = SDL_GetAtomicInt(&W.seq);
        const u64 st = W.start_ns;
        if (sq != SDL_GetAtomicInt(&W.seq)) continue;   // (a frame began meanwhile)
        const u64 now = SDL_GetTicksNS();
        if (seen >= 0 && sq != seen) {   // the long frame ended
            report((now - t0) / 1000000ull, where, tick, false);
            W.ns = 0, seen = -1, long_said = false;
        }
        if (now - st < W.thresh_ns || st == 0) continue;
        if (seen < 0) seen = sq, t0 = st, where = W.where, tick = W.tick;
        if (W.ns < HW_MAX_SAMPLES && plat_sample(&W.s[W.ns])) W.ns++;
        if (!long_said && now - t0 > HW_LONG_NS) {
            report((now - t0) / 1000000ull, where, tick, true);
            long_said = true;
        }
    }
    return 0;
}

void hangwatch_start(void)
{
    if (W.thr) return;
    const char *e = SDL_getenv("SM_HANGWATCH");
    if (e && !strcmp(e, "0")) return;
    const char *ms = SDL_getenv("SM_HANGWATCH_MS");
    W.thresh_ns = (u64)(ms && atoi(ms) > 0 ? atoi(ms) : 100) * 1000000ull;
    W.ok = plat_init();
    if (!W.ok) {
        SDL_Log("hang: no stack sampling on this platform (long frames are logged by the stutter log only)");
        return;
    }
    {   // (the app's module: plat_name of a function of ours, up to its '+')
        char nm[160];
        plat_name((u64)(uintptr_t)&hangwatch_start, nm, sizeof nm);
        const char *plus = strchr(nm, '+');
        if (plus && plus - nm < (ptrdiff_t)sizeof s_self - 1) memcpy(s_self, nm, (size_t)(plus - nm + 1)), s_self[plus - nm + 1] = 0;
    }
    W.thr = SDL_CreateThread(watcher, "hangwatch", NULL);
}

void hangwatch_frame(const char *where, u64 tick)
{
    if (!W.thr) return;
    W.where = where, W.tick = tick;
    W.start_ns = SDL_GetTicksNS();
    SDL_AddAtomicInt(&W.seq, 1);   // (a full barrier: the watcher reading this seq sees the start above)
}

void hangwatch_stop(void)
{
    if (!W.thr) return;
    SDL_SetAtomicInt(&W.quit, 1);
    SDL_WaitThread(W.thr, NULL);
    W.thr = NULL;
}
