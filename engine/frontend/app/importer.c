// importer.c — see importer.h. SDL3 threads over the job table of importq.h.
#include "importer.h"

#include <SDL3/SDL.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm_lock.h"

#if !defined(_WIN32)
#include <execinfo.h>
#include <unistd.h>
#endif

#define MAX_WORKERS 4

struct Importer {
    SDL_Mutex *mu;                    // guards q and the stats
    SDL_Condition *cv;                // a job queued or finished
    SDL_Thread *thr[MAX_WORKERS];
    u32 nthreads;
    bool quit;
    ImportQueue q;
    ImporterStats st;
};

f64 importer_now_ms(void) { return (f64)SDL_GetTicksNS() * 1e-6; }

// The domain locks (sm_lock.h): one per game plus SM_LOCK_CACHE, process-wide like the state they
// guard, and installed as the core's lock hook. SDL mutexes are recursive, as sm_lock.h requires.
static SDL_Mutex *s_dom[IQ_MAX_DOMAINS];
// How many times the MAIN thread holds each domain (it takes them briefly, inside one call: a count that is still above 0 when the
// frame ends is a leaked lock, which blocks every importer job of that domain for good: importer_main_held, main.c's frame check)
static SDL_ThreadID s_main_tid;
static int s_main_depth[IQ_MAX_DOMAINS];
static inline bool on_main(void) { return s_main_tid && SDL_GetCurrentThreadID() == s_main_tid; }
static u64 s_main_wait_ns[IQ_MAX_DOMAINS];   // (importer_main_waited: the main thread's blocking waits, timed only when the lock was busy)

// $SM_LOCK_TRACE (a diagnostic, not on in a normal run): every distinct call stack through which the MAIN thread takes a game's
// domain lock blocking (sm_lock, not a try) is printed once, with how long that call waited, so the frame's blocking sites can be
// listed (research/perf/ult_lock_css.md). Stacks only where the platform has backtrace() (macOS, Linux); elsewhere the domain alone.
static void trace_main_lock(s32 domain, u64 waited_ns)
{
    static int on = -1;
    if (on < 0) on = SDL_getenv("SM_LOCK_TRACE") != NULL;
    if (!on || domain <= 0 || domain > 5) return;
#if !defined(_WIN32)
    void *fr[24];
    const int n = backtrace(fr, 24);
    u64 h = 1469598103934665603ull ^ (u64)domain;
    for (int i = 2; i < n; i++) h = (h ^ (u64)(uintptr_t)fr[i]) * 1099511628211ull;
    static u64 seen[512];
    static u32 nseen;
    for (u32 i = 0; i < nseen; i++)
        if (seen[i] == h) {
            if (waited_ns > 4000000ull) SDL_Log("locktrace: main thread waited %.1f ms for domain %d (stack %016llx)", (double)waited_ns * 1e-6, (int)domain, (unsigned long long)h);
            return;
        }
    if (nseen < 512) seen[nseen++] = h;
    SDL_Log("locktrace: main thread takes domain %d blocking (waited %.1f ms), stack %016llx:", (int)domain, (double)waited_ns * 1e-6, (unsigned long long)h);
    backtrace_symbols_fd(fr + 2, n - 2, STDERR_FILENO);
#else
    SDL_Log("locktrace: main thread takes domain %d blocking (waited %.1f ms)", (int)domain, (double)waited_ns * 1e-6);
#endif
}

// ---- who holds and who waits: each domain lock's owner, each thread's wait, each worker's job ----
// A load that never finishes (a job waiting on a lock that never frees) is told by importer_lock_report (the loading watchdog's
// line): every thread that took or waited on a domain lock, what it holds, what it waits for and which job it runs.
#define LK_THREADS 64
typedef struct LkThread {
    SDL_ThreadID tid;
    char name[24];
    s32 waiting;                // the domain it blocks on (-1: none)
    u64 wait_since_ns;
    u32 holds;                  // the domains it holds (bit per domain)
    const ImportTask *job;      // a worker's running job (NULL: none)
    u64 job_since_ns;
} LkThread;
static LkThread s_lk[LK_THREADS];
static int s_nlk;
static SDL_SpinLock s_lk_reg;
static SDL_ThreadID s_owner[IQ_MAX_DOMAINS];   // (written only by the thread holding the domain's mutex)
static int s_owner_depth[IQ_MAX_DOMAINS];
static _Thread_local int t_lk = -1;

static LkThread *lk_self(void)
{
    if (t_lk >= 0) return &s_lk[t_lk];
    SDL_LockSpinlock(&s_lk_reg);
    if (s_nlk < LK_THREADS) {
        LkThread *t = &s_lk[s_nlk];
        t->tid = SDL_GetCurrentThreadID();
        t->waiting = -1;
        snprintf(t->name, sizeof t->name, "%s", s_main_tid && t->tid == s_main_tid ? "main" : "a thread");
        t_lk = s_nlk++;
    }
    SDL_UnlockSpinlock(&s_lk_reg);
    return t_lk >= 0 ? &s_lk[t_lk] : NULL;
}

void importer_name_thread(const char *name)
{
    LkThread *t = lk_self();
    if (t) snprintf(t->name, sizeof t->name, "%s", name);
}

static void lk_got(s32 d)
{
    const SDL_ThreadID me = SDL_GetCurrentThreadID();
    if (__atomic_load_n(&s_owner[d], __ATOMIC_RELAXED) != me) s_owner_depth[d] = 0, __atomic_store_n(&s_owner[d], me, __ATOMIC_RELAXED);
    s_owner_depth[d]++;
    LkThread *t = lk_self();
    if (t) __atomic_or_fetch(&t->holds, 1u << d, __ATOMIC_RELAXED);
}

static void lk_release(s32 d)
{
    if (__atomic_load_n(&s_owner[d], __ATOMIC_RELAXED) != SDL_GetCurrentThreadID() || --s_owner_depth[d] > 0) return;
    __atomic_store_n(&s_owner[d], 0, __ATOMIC_RELAXED);
    LkThread *t = lk_self();
    if (t) __atomic_and_fetch(&t->holds, ~(1u << d), __ATOMIC_RELAXED);
}

// The lock order: s_edge[a] has bit b once a thread holding domain a took b blocking. Two threads taking two domains in opposite
// orders can each hold one and wait for the other for good, so the first time an order is seen against one seen before, the log
// says so (with this thread's stack where the platform has backtrace()), whether or not the two ever met. $SM_LOCK_ORDER=1 also
// prints every new order the first time it is seen.
static u32 s_edge[IQ_MAX_DOMAINS];

static void lk_order(s32 d)
{
    LkThread *t = lk_self();
    const u32 holds = t ? __atomic_load_n(&t->holds, __ATOMIC_RELAXED) : 0, held = holds & ~(1u << d);
    if (!held || (holds >> d & 1u)) return;   // (none held, or this one already: a recursive take never waits)
    static int verbose = -1;
    if (verbose < 0) verbose = SDL_getenv("SM_LOCK_ORDER") != NULL;
    for (s32 a = 0; a < IQ_MAX_DOMAINS; a++) {
        if (!((held >> a) & 1u) || (__atomic_load_n(&s_edge[a], __ATOMIC_RELAXED) >> d & 1u)) continue;
        __atomic_or_fetch(&s_edge[a], 1u << d, __ATOMIC_RELAXED);
        const bool inverted = (__atomic_load_n(&s_edge[d], __ATOMIC_RELAXED) >> a & 1u) != 0;
        if (!inverted && !verbose) continue;
        const ImportTask *j = t ? __atomic_load_n(&t->job, __ATOMIC_RELAXED) : NULL;
        SDL_Log("importer: %s takes domain %d while holding domain %d (%s, job \"%s\")%s", inverted ? "LOCK ORDER INVERTED:" : "lock order:",
                (int)d, (int)a, t ? t->name : "?", j && j->what[0] ? j->what : "-",
                inverted ? ": another thread took them the other way round before, and the two can wait on each other for good" : "");
#if !defined(_WIN32)
        void *fr[32];
        const int n = backtrace(fr, 32);
        backtrace_symbols_fd(fr + 1, n - 1, STDERR_FILENO);
#endif
    }
}

static void wait_mark(s32 d, bool on);

// Blocking: the wait recorded while it lasts, and the domain marked waited on (wait_mark) so no new job of it starts meanwhile.
static void lk_lock(s32 d)
{
    lk_order(d);
    if (!SDL_TryLockMutex(s_dom[d])) {
        LkThread *t = lk_self();
        if (t) t->wait_since_ns = SDL_GetTicksNS(), __atomic_store_n(&t->waiting, d, __ATOMIC_RELAXED);
        wait_mark(d, true);
        SDL_LockMutex(s_dom[d]);
        wait_mark(d, false);
        if (t) __atomic_store_n(&t->waiting, -1, __ATOMIC_RELAXED);
    }
    lk_got(d);
}

static bool lk_try(s32 d)
{
    if (!SDL_TryLockMutex(s_dom[d])) return false;
    lk_got(d);
    return true;
}

static void lk_unlock(s32 d)
{
    lk_release(d);
    SDL_UnlockMutex(s_dom[d]);
}

static const LkThread *lk_owner_of(s32 d, int nt)
{
    const SDL_ThreadID o = __atomic_load_n(&s_owner[d], __ATOMIC_RELAXED);
    for (int i = 0; o && i < nt; i++)
        if (s_lk[i].tid == o) return &s_lk[i];
    return NULL;
}

static void lk_append(char *out, size_t n, size_t *at, const char *fmt, ...) __attribute__((format(printf, 4, 5)));
static void lk_append(char *out, size_t n, size_t *at, const char *fmt, ...)
{
    if (!n || *at + 1 >= n) return;
    va_list ap;
    va_start(ap, fmt);
    const int k = vsnprintf(out + *at, n - *at, fmt, ap);
    va_end(ap);
    if (k > 0) *at = *at + (size_t)k < n ? *at + (size_t)k : n - 1;
}

static void lk_who(char *out, size_t n, size_t *at, const LkThread *t, u64 now)
{
    lk_append(out, n, at, "%s", t->name);
    const ImportTask *j = __atomic_load_n(&t->job, __ATOMIC_RELAXED);
    if (j) lk_append(out, n, at, " (job \"%s\" of domain %d, %.1f s)", j->what[0] ? j->what : "?", (int)j->domain, (double)(now - t->job_since_ns) * 1e-9);
}

bool importer_lock_report(char *out, size_t n)
{
    size_t at = 0;
    if (n) out[0] = 0;
    const u64 now = SDL_GetTicksNS();
    bool dead = false;
    SDL_LockSpinlock(&s_lk_reg);
    const int nt = s_nlk < LK_THREADS ? s_nlk : LK_THREADS;
    for (s32 d = 0; d < IQ_MAX_DOMAINS; d++) {
        const LkThread *o = lk_owner_of(d, nt);
        if (!o) continue;
        lk_append(out, n, &at, "%sdomain %d held by ", at ? "; " : "", (int)d);
        lk_who(out, n, &at, o, now);
    }
    for (int i = 0; i < nt; i++) {
        const LkThread *t = &s_lk[i];
        const s32 w = __atomic_load_n(&t->waiting, __ATOMIC_RELAXED);
        if (w < 0) continue;
        lk_append(out, n, &at, "%s", at ? "; " : "");
        lk_who(out, n, &at, t, now);
        lk_append(out, n, &at, " WAITS for domain %d (%.1f s)", (int)w, (double)(now - t->wait_since_ns) * 1e-9);
        // a cycle: the owner of what it waits for waits, in the end, for what this one holds
        const LkThread *c = t;
        for (int hop = 0; hop < nt && c; hop++) {
            const s32 cw = __atomic_load_n(&c->waiting, __ATOMIC_RELAXED);
            c = cw >= 0 ? lk_owner_of(cw, nt) : NULL;
            if (c == t) {
                dead = true;
                lk_append(out, n, &at, " [DEADLOCK: a cycle of waits]");
                break;
            }
        }
    }
    SDL_UnlockSpinlock(&s_lk_reg);
    if (!at && n) snprintf(out, n, "no domain held");
    return dead;
}

static bool lock_hook(void *user, s32 domain, SmLockOp op)
{
    (void)user;
    if (domain < 0 || domain >= IQ_MAX_DOMAINS || !s_dom[domain]) return true;
    if (op == SM_LOCK_OP_TRY) {
        bool ok = lk_try(domain);
        if (ok && on_main()) s_main_depth[domain]++;
        return ok;
    }
    if (op == SM_LOCK_OP_LOCK && on_main()) {
        u64 w = 0;
        if (!lk_try(domain)) {
            const u64 t0 = SDL_GetTicksNS();
            lk_lock(domain);
            w = SDL_GetTicksNS() - t0;
            s_main_wait_ns[domain] += w;
        }
        if (s_main_depth[domain] == 0) trace_main_lock(domain, w);   // (the outermost take: an inner one never waits)
    } else if (op == SM_LOCK_OP_LOCK && !on_main()) lk_lock(domain);
    else if (op == SM_LOCK_OP_UNLOCK) lk_unlock(domain);
    if (on_main()) s_main_depth[domain] += op == SM_LOCK_OP_LOCK ? 1 : -1;
    return true;
}

static void run_task(Importer *im, IqJob *j)
{
    ImportTask *t = j->payload;
    (void)im;
    LkThread *me = lk_self();
    if (me) me->job_since_ns = SDL_GetTicksNS(), __atomic_store_n(&me->job, t, __ATOMIC_RELAXED);
    lk_lock(j->domain);
    t->start_ms = importer_now_ms();
    t->run(t);
    t->end_ms = importer_now_ms();
    lk_unlock(j->domain);
    if (me) __atomic_store_n(&me->job, NULL, __ATOMIC_RELAXED);
}

static void account(Importer *im, const ImportTask *t)
{
    f64 run = t->end_ms - t->start_ms;
    im->st.last_run_ms = run;
    im->st.total_run_ms += run;
    if (run > im->st.max_run_ms) im->st.max_run_ms = run;
    im->st.last_wait_ms = t->start_ms - t->submit_ms;
}

static SDL_AtomicInt s_nworker;

static int worker(void *arg)
{
    Importer *im = arg;
    char nm[24];
    snprintf(nm, sizeof nm, "importer %d", SDL_AddAtomicInt(&s_nworker, 1) + 1);
    importer_name_thread(nm);
    SDL_LockMutex(im->mu);
    for (;;) {
        IqJob *j = NULL;
        while (!im->quit && !(j = iq_next(&im->q))) SDL_WaitCondition(im->cv, im->mu);
        if (!j) break;   // quitting
        SDL_UnlockMutex(im->mu);
        run_task(im, j);
        SDL_LockMutex(im->mu);
        iq_finish(&im->q, j);
        account(im, j->payload);
        // Another worker may be waiting for this domain; importer_wait may be waiting for this key.
        SDL_BroadcastCondition(im->cv);
    }
    SDL_UnlockMutex(im->mu);
    return 0;
}

// The importer importer_domain_wanted asks (the app has one), behind a spinlock so a thread asking while it is destroyed is safe.
static SDL_SpinLock s_reg;
static Importer *s_im;

bool importer_domain_wanted(s32 domain)
{
    bool w = false;
    SDL_LockSpinlock(&s_reg);
    Importer *im = s_im;
    if (im && domain >= 0 && domain < IQ_MAX_DOMAINS) {
        SDL_LockMutex(im->mu);
        for (u32 i = 0; i < IQ_MAX_JOBS && !w; i++)
            w = im->q.job[i].domain == domain && (im->q.job[i].state == IQ_QUEUED || im->q.job[i].state == IQ_RUNNING);
        SDL_UnlockMutex(im->mu);
    }
    SDL_UnlockSpinlock(&s_reg);
    return w;
}

// A thread blocks on a domain's lock (lk_lock): while it waits no queued job of that domain starts (ImportQueue.waited), so the
// running one ends and the lock is the waiter's. Without it a cross-game build (the match's assets, holding its first game and
// taking its second: asset_key_lock) or an ahead fetch waited for as long as the other game's queue had jobs: a mutex isn't fair,
// and the worker that let go took the next job of the same game and the lock with it. The PC's Melee-stage build for an Ultimate
// fighter took 16.2 s that way behind his articles' imports, and the Mac's cold Ultimate motions' ahead fetch 18 s
// (research/perf/stage_prewarm.md).
static s32 s_waiters[IQ_MAX_DOMAINS];

static void wait_mark(s32 d, bool on)
{
    if (d < 0 || d >= IQ_MAX_DOMAINS || d >= 32) return;
    SDL_LockSpinlock(&s_reg);
    Importer *im = s_im;
    if (im) {
        SDL_LockMutex(im->mu);
        s_waiters[d] += on ? 1 : -1;
        if (s_waiters[d] < 0) s_waiters[d] = 0;
        const u32 was = im->q.waited;
        if (s_waiters[d]) im->q.waited |= 1u << d;
        else im->q.waited &= ~(1u << d);
        if (was != im->q.waited && !on) SDL_BroadcastCondition(im->cv);   // (the workers waiting for a job: that domain's may run again)
        SDL_UnlockMutex(im->mu);
    }
    SDL_UnlockSpinlock(&s_reg);
}

void importer_hold_domain(s32 domain, bool on)
{
    if (domain < 0 || domain >= IQ_MAX_DOMAINS || domain >= 32) return;
    SDL_LockSpinlock(&s_reg);
    Importer *im = s_im;
    if (im) {
        SDL_LockMutex(im->mu);
        const u32 was = im->q.held;
        if (on) im->q.held |= 1u << domain;
        else im->q.held &= ~(1u << domain);
        if (was != im->q.held && !on) SDL_BroadcastCondition(im->cv);   // (the workers waiting for a job: that domain's may run again)
        SDL_UnlockMutex(im->mu);
    }
    SDL_UnlockSpinlock(&s_reg);
}

Importer *importer_create(u32 nthreads)
{
    Importer *im = calloc(1, sizeof *im);
    s_main_tid = SDL_GetCurrentThreadID();   // (created by the main thread)
    im->mu = SDL_CreateMutex();
    im->cv = SDL_CreateCondition();
    iq_init(&im->q);
    if (!s_dom[0]) {
        for (s32 d = 0; d < IQ_MAX_DOMAINS; d++) s_dom[d] = SDL_CreateMutex();
        sm_lock_install(lock_hook, NULL);
    }
    if (nthreads > MAX_WORKERS) nthreads = MAX_WORKERS;
    for (u32 i = 0; i < nthreads; i++) {
        // The importers were written for the main thread's stack (8 MB): the same here, not the
        // platform's default for other threads (512 KB on macOS).
        SDL_PropertiesID p = SDL_CreateProperties();
        SDL_SetPointerProperty(p, SDL_PROP_THREAD_CREATE_ENTRY_FUNCTION_POINTER, (void *)worker);
        SDL_SetStringProperty(p, SDL_PROP_THREAD_CREATE_NAME_STRING, "importer");
        SDL_SetPointerProperty(p, SDL_PROP_THREAD_CREATE_USERDATA_POINTER, im);
        SDL_SetNumberProperty(p, SDL_PROP_THREAD_CREATE_STACKSIZE_NUMBER, 8 << 20);
        im->thr[im->nthreads] = SDL_CreateThreadWithProperties(p);
        SDL_DestroyProperties(p);
        if (im->thr[im->nthreads]) im->nthreads++;
        else SDL_Log("importer: thread %u: %s", i, SDL_GetError());
    }
    SDL_LockSpinlock(&s_reg);
    if (!s_im) s_im = im;
    SDL_UnlockSpinlock(&s_reg);
    return im;
}

static void drop_job(void *user, IqJob *j)
{
    // Called under im->mu from iq_end_frame: collect, the caller runs drop() after unlocking.
    ImportTask **list = user;
    ImportTask *t = j->payload;
    for (u32 i = 0; i < IQ_MAX_JOBS; i++)
        if (!list[i]) {
            list[i] = t;
            return;
        }
}

void importer_destroy(Importer *im)
{
    if (!im) return;
    SDL_LockSpinlock(&s_reg);
    if (s_im == im) s_im = NULL;
    SDL_UnlockSpinlock(&s_reg);
    SDL_LockMutex(im->mu);
    im->quit = true;
    SDL_BroadcastCondition(im->cv);
    SDL_UnlockMutex(im->mu);
    for (u32 i = 0; i < im->nthreads; i++) SDL_WaitThread(im->thr[i], NULL);
    // Deliver what finished, drop what never started.
    ImportTask *done[IQ_MAX_JOBS], *dropped[IQ_MAX_JOBS];
    u32 nd = 0, nq = 0;
    for (u32 i = 0; i < IQ_MAX_JOBS; i++) {
        IqJob *j = &im->q.job[i];
        if (j->state == IQ_DONE) done[nd++] = j->payload;
        else if (j->state == IQ_QUEUED) dropped[nq++] = j->payload;
    }
    for (u32 i = 0; i < nd; i++) done[i]->done(done[i]);
    for (u32 i = 0; i < nq; i++) dropped[i]->drop(dropped[i]);
    SDL_DestroyCondition(im->cv);
    SDL_DestroyMutex(im->mu);
    free(im);
}

bool importer_submit(Importer *im, ImportTask *t, s32 prio, bool sticky)
{
    SDL_LockMutex(im->mu);
    bool created = false;
    IqJob *j = iq_find(&im->q, t->key) ? NULL : iq_request(&im->q, t->key, t->domain, prio, sticky, &created);
    if (j && created) {
        t->submit_ms = importer_now_ms();
        t->domain = j->domain;
        j->payload = t;
        im->st.queued = im->q.nqueued;
        SDL_BroadcastCondition(im->cv);
    }
    SDL_UnlockMutex(im->mu);
    return j && created;
}

bool importer_touch(Importer *im, u64 key, s32 prio, bool sticky)
{
    SDL_LockMutex(im->mu);
    IqJob *j = iq_find(&im->q, key);
    if (j) iq_request(&im->q, key, j->domain, prio, sticky, NULL);
    SDL_UnlockMutex(im->mu);
    return j != NULL;
}

void importer_pump(Importer *im, u64 keep, f64 inline_budget_ms)
{
    if (!im) return;
    if (!im->nthreads) { // no workers: run queued tasks here, within the budget
        f64 t0 = importer_now_ms();
        for (IqJob *j; importer_now_ms() - t0 < inline_budget_ms || t0 == importer_now_ms();) {
            SDL_LockMutex(im->mu);
            j = iq_next(&im->q);
            SDL_UnlockMutex(im->mu);
            if (!j) break;
            run_task(im, j);
            SDL_LockMutex(im->mu);
            iq_finish(&im->q, j);
            account(im, j->payload);
            SDL_UnlockMutex(im->mu);
        }
    }
    ImportTask *done[IQ_MAX_JOBS], *dropped[IQ_MAX_JOBS];
    memset(dropped, 0, sizeof dropped);
    u32 nd = 0;
    SDL_LockMutex(im->mu);
    for (u32 i = 0; i < IQ_MAX_JOBS; i++) {
        IqJob *j = &im->q.job[i];
        if (j->state != IQ_DONE) continue;
        done[nd++] = j->payload;
        iq_release(&im->q, j);
    }
    u32 nq = iq_end_frame(&im->q, keep, drop_job, dropped);
    im->st.queued = im->q.nqueued;
    im->st.running = im->q.nrunning;
    im->st.done_total += nd;
    im->st.dropped_total += nq;
    SDL_UnlockMutex(im->mu);
    for (u32 i = 0; i < nd; i++) done[i]->done(done[i]);
    for (u32 i = 0; i < IQ_MAX_JOBS && dropped[i]; i++) dropped[i]->drop(dropped[i]);
}

void importer_drain(Importer *im)
{
    for (;;) {
        importer_pump(im, ~0ull, 1e9);
        SDL_LockMutex(im->mu);
        bool idle = !im->q.nqueued && !im->q.nrunning;
        for (u32 i = 0; idle && i < IQ_MAX_JOBS; i++) idle = im->q.job[i].state == IQ_FREE;
        if (!idle && im->nthreads) SDL_WaitConditionTimeout(im->cv, im->mu, 5);
        SDL_UnlockMutex(im->mu);
        if (idle) return;
    }
}

ImporterStats importer_stats(Importer *im)
{
    ImporterStats s;
    memset(&s, 0, sizeof s);
    if (!im) return s;
    SDL_LockMutex(im->mu);
    s = im->st;
    s.queued = im->q.nqueued;
    s.running = im->q.nrunning;
    SDL_UnlockMutex(im->mu);
    return s;
}

bool importer_try_lock(Importer *im, s32 domain)
{
    if (!im) return true;
    if (domain < 0 || domain >= IQ_MAX_DOMAINS || !lk_try(domain)) return false;
    if (on_main()) s_main_depth[domain]++;
    return true;
}

void importer_lock(Importer *im, s32 domain)
{
    if (im && domain >= 0 && domain < IQ_MAX_DOMAINS) lk_lock(domain);
    if (im && domain >= 0 && domain < IQ_MAX_DOMAINS && on_main()) s_main_depth[domain]++;
}

void importer_unlock(Importer *im, s32 domain)
{
    if (im && domain >= 0 && domain < IQ_MAX_DOMAINS) lk_unlock(domain);
    if (im && domain >= 0 && domain < IQ_MAX_DOMAINS && on_main()) s_main_depth[domain]--;
}

f64 importer_main_waited(s32 *domain)
{
    u64 all = 0, worst = 0;
    *domain = -1;
    for (s32 d = 0; d < IQ_MAX_DOMAINS; d++) {
        all += s_main_wait_ns[d];
        if (s_main_wait_ns[d] > worst) worst = s_main_wait_ns[d], *domain = d;
        s_main_wait_ns[d] = 0;
    }
    return (f64)all * 1e-6;
}

u32 importer_main_held(Importer *im)
{
    (void)im;
    u32 mask = 0;
    for (s32 d = 0; d < IQ_MAX_DOMAINS; d++)
        if (s_main_depth[d] > 0) mask |= 1u << d;
    return mask;
}
