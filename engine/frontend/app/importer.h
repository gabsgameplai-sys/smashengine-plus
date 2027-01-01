// importer.h — the background importer (FRONTEND §3.5 "Async import"): worker threads that turn a
// game's files into CPU-side results (meshes, skins, decoded textures, images, a match's assets)
// while the main thread keeps drawing; the main thread only uploads what they produced.
//
// Threading model. Every game's importer code (its disc/archive handle, its loader singletons and
// scratch state: ult_loader, sm4sh_loader_fs, the Brawl and Melee discs, the SSB64 ROM) is guarded by
// that game's domain lock (one SDL mutex per ManifestGame). A worker runs a task with its domain's
// lock held, and the job table (importq.h) never starts two tasks of one domain, so a game's
// importers never run concurrently with themselves; different games' do. The main thread takes a
// domain lock only with importer_try_lock (a synchronous SSB64/Melee import, a draw-time lazy
// load): if a worker holds it, the caller draws its placeholder and tries again next frame, so the
// main thread never waits on an import. What games share (the import cache's state, sm_cache.h) has
// its own lock (installed by importer_create).
//
// Tasks. The caller embeds ImportTask first in its own payload. run() executes on a worker with the
// domain lock held; done() executes on the main thread (importer_pump) after it finished; drop()
// executes on the main thread instead of both when the job was dropped before it started (stale:
// importq.h). Exactly one of done() / drop() is called for every submitted task, and either one owns
// freeing the payload.
#pragma once
#include "importq.h"

typedef struct Importer Importer;

typedef struct ImportTask {
    void (*run)(struct ImportTask *t);    // worker, domain lock held
    void (*done)(struct ImportTask *t);   // main thread, after run
    void (*drop)(struct ImportTask *t);   // main thread, instead of run and done
    u64 key;
    s32 domain;
    f64 submit_ms, start_ms, end_ms;      // SDL clock (ms), for the stats
    char what[40];                        // what it imports, for importer_lock_report ("" : its key alone)
} ImportTask;

typedef struct ImporterStats {
    u32 queued, running, done_total, dropped_total;
    f64 last_run_ms, max_run_ms, total_run_ms;
    f64 last_wait_ms;                     // submit -> start of the last task
} ImporterStats;

// nthreads workers (0: none; tasks then run inline on the main thread in importer_pump, for tools
// that want the old synchronous behaviour).
Importer *importer_create(u32 nthreads);
void importer_destroy(Importer *im);   // waits for running tasks; drops queued ones
// Queue a task (t->key, t->domain set by the caller). False if the key already has a job (the task
// is not adopted; the caller frees it) or the table is full.
bool importer_submit(Importer *im, ImportTask *t, s32 prio, bool sticky);
// Keep a submitted key wanted this frame at `prio` (sticky: never dropped). False if it has no job
// (never submitted, dropped, or done and already delivered).
bool importer_touch(Importer *im, u64 key, s32 prio, bool sticky);
// Main thread, once a frame: deliver finished tasks (done), drop stale queued ones (keep: frames a
// non-sticky job may go unrequested). With no workers, runs queued tasks inline first, within
// `inline_budget_ms` (at least one).
void importer_pump(Importer *im, u64 keep, f64 inline_budget_ms);
// Block until nothing is queued or running (tools and tests; pumps meanwhile).
void importer_drain(Importer *im);
ImporterStats importer_stats(Importer *im);
// Main thread: the domains it holds right now (bit per domain). It takes them only inside one call, so a bit still set between two
// frames is a lock that was never released (it blocks every worker job of that domain for good).
u32 importer_main_held(Importer *im);
// Main thread: how long it waited for a domain another thread held (sm_lock) since the last call, in ms, and the domain it
// waited longest for (-1: none). For the stutter report: a frame that waited names the game whose lock it waited on.
f64 importer_main_waited(s32 *domain);

// Any thread: whether the app's importer has a job of `domain` queued or running (false without one). The victory sound
// extraction (victoryx_set_yield) waits on it before each fighter, so the select screen's imports never queue behind it.
bool importer_domain_wanted(s32 domain);

// Main thread: while `on`, no importer job of `domain` starts (the one running finishes), so a main-thread sm_trylock of that
// domain succeeds once it has, without the main thread blocking on it. The effects' and sound's adapters ask for it when a busy
// importer kept their game's lock for DEFER_BLOCK_NS (effects.c, audio.c): they used to block there instead, 13 and 15 s on the
// PC while a cold Ultimate stage built (42 s on a worker), and the room dropped it for "no input" (research/perf/rollback_pacing.md
// NET-SOAK). No-op without an importer.
void importer_hold_domain(s32 domain, bool on);

// A domain's lock for the main thread: true if taken (unlock after), false if a worker holds it.
bool importer_try_lock(Importer *im, s32 domain);
void importer_unlock(Importer *im, s32 domain);
// The same, blocking (tools; never the frame loop).
void importer_lock(Importer *im, s32 domain);

f64 importer_now_ms(void);

// Any thread: what holds the domain locks and what waits on them, one line into out: each held domain's thread (a worker's
// running job named, with how long it has run), each thread blocked on a domain and for how long, and a cycle of waits marked
// DEADLOCK. True when there is one. For the loading watchdog: a load that never finishes says which job holds it up.
bool importer_lock_report(char *out, size_t n);
// The calling thread's name in that report (a worker is "importer N", the main thread "main"; others "a thread" unless named).
void importer_name_thread(const char *name);
