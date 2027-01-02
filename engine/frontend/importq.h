// importq.h — the bookkeeping of the background importer (FRONTEND §3.5 "Async import"): a job table
// with priorities, lock domains, staleness-based cancelling, and the LRU eviction policy of the model
// cache. Pure data structures, no threads and no clock: the app's importer (engine/frontend/app/
// importer.c) wraps them in a mutex and runs the jobs on SDL threads; the tests drive them directly.
//
// Jobs. A job is named by the caller's 64-bit key (what it imports: a fighter costume, a stage, an
// image, a match's assets) and belongs to one lock domain (a game: its loader, disc handle and
// scratch state are not reentrant, so two jobs of one domain never run at once; jobs of different
// domains may). Requesting a key that already has a job returns that job, its priority raised or
// lowered to the new request's (a queued job only; a running one just runs), and marks it wanted
// this frame. iq_next hands out the queued job of highest priority, oldest first among equals, whose
// domain is idle.
//
// Cancelling. The menus re-request what they want every frame (the hovered fighter's costume at
// IQ_PRIO_HOVER, its other costumes lower); iq_end_frame drops the queued jobs nobody asked for in
// the last `keep` frames, so a cursor sweeping over the grid leaves no backlog. Sticky jobs (the
// match's) are never dropped. A running job is never interrupted: its result is still cached.
//
// LRU. iq_lru_victim picks what to evict to get under a byte budget: the least recently used item
// that is neither pinned (in the current match) nor used in the last `keep` frames.
#pragma once
#include "sm_types.h"

#define IQ_MAX_JOBS 256
#define IQ_MAX_DOMAINS 16

// Priorities (higher runs first). The menus' prefetch ladder, then the match.
enum {
    IQ_PRIO_IDLE = 0,       // speculative (other fighters)
    IQ_PRIO_COSTUMES = 10,  // the hovered fighter's other costumes
    IQ_PRIO_HOVER = 20,     // what a panel shows right now
    IQ_PRIO_COSTUME = 30,   // a costume just cycled to
    IQ_PRIO_MATCH = 40,     // the locked-in match (fighters, stage, assets)
    IQ_PRIO_NOW = 50,       // a match waiting on it (LOADING)
};

typedef enum IqState { IQ_FREE, IQ_QUEUED, IQ_RUNNING, IQ_DONE } IqState;

typedef struct IqJob {
    u64 key;
    s32 domain;
    s32 prio;
    u64 seq;                 // request order (FIFO among equal priorities)
    u64 touched;             // frame of the last request
    u8 state;                // IqState
    bool sticky;             // never dropped as stale
    void *payload;           // the caller's (what to run, where the result goes)
} IqJob;

typedef struct ImportQueue {
    IqJob job[IQ_MAX_JOBS];
    u32 busy;                // domains with a running job (bit per domain)
    u32 held;                // domains whose queued jobs wait for the main thread (importer_hold_domain): iq_next skips them
    u32 waited;              // domains another thread blocks on (a cross-game build taking its second game's lock, an ahead fetch):
                             // iq_next skips them too, so the job running there ends and the waiter gets the lock next
    u64 seq, frame;
    u32 nqueued, nrunning;
    u64 st_requests, st_dropped;
} ImportQueue;

void iq_init(ImportQueue *q);
// The job for key, NULL if there is none (any state but free).
IqJob *iq_find(ImportQueue *q, u64 key);
// Request key: its existing job (priority updated if queued, touched) or a new queued one (*created
// set; the caller fills payload). NULL when the table is full.
IqJob *iq_request(ImportQueue *q, u64 key, s32 domain, s32 prio, bool sticky, bool *created);
// The next job to run: the highest-priority queued job whose domain is idle, not held and not waited on (RUNNING from now on,
// its domain busy). NULL if none can run.
IqJob *iq_next(ImportQueue *q);
// A running job finished: DONE, its domain idle again. The caller collects DONE jobs and frees them.
void iq_finish(ImportQueue *q, IqJob *j);
// Release a job's slot (DONE, or QUEUED being cancelled by the caller). Not for a running job.
void iq_release(ImportQueue *q, IqJob *j);
// Advance the frame; queued non-sticky jobs untouched for more than `keep` frames are dropped: each
// one is passed to `drop` (to free its payload) and released. Returns how many were dropped.
u32 iq_end_frame(ImportQueue *q, u64 keep, void (*drop)(void *user, IqJob *j), void *user);

// --- LRU ---
typedef struct IqLruItem {
    size_t bytes;
    u64 last_use;            // frame
    bool pinned;             // in use by the current match: never evicted
    bool live;               // an evictable, loaded item (false: skip)
} IqLruItem;
// The item to evict while `total` exceeds `budget`: the least recently used live item that is not
// pinned and wasn't used after frame `now - keep`. -1 when under budget or nothing may go.
s32 iq_lru_victim(const IqLruItem *items, u32 n, size_t total, size_t budget, u64 now, u64 keep);
