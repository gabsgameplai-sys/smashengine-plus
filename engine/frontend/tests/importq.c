// frontend_importq — the background importer's bookkeeping (importq.h): priorities and FIFO order,
// one running job per lock domain, re-requests raising and lowering priority, stale jobs dropped at
// the end of a frame (never sticky or running ones), slot reuse, and the LRU eviction policy.
// Headless, no game data.
#include <stdio.h>
#include <string.h>

#include "importq.h"

static int s_fail;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); s_fail++; } } while (0)

static ImportQueue s_q;
static u32 s_dropped;
static u64 s_dropped_key[IQ_MAX_JOBS];

static void on_drop(void *user, IqJob *j)
{
    (void)user;
    if (s_dropped < IQ_MAX_JOBS) s_dropped_key[s_dropped] = j->key;
    s_dropped++;
}

static void test_order(void)
{
    ImportQueue *q = &s_q;
    iq_init(q);
    bool created;
    CHECK(iq_request(q, 1, 0, IQ_PRIO_COSTUMES, false, &created) && created);
    CHECK(iq_request(q, 2, 1, IQ_PRIO_HOVER, false, &created) && created);
    CHECK(iq_request(q, 3, 2, IQ_PRIO_HOVER, false, &created) && created);
    CHECK(iq_request(q, 4, 3, IQ_PRIO_MATCH, true, &created) && created);
    CHECK(q->nqueued == 4);
    // Highest first, then request order.
    IqJob *a = iq_next(q), *b = iq_next(q), *c = iq_next(q), *d = iq_next(q);
    CHECK(a && a->key == 4);
    CHECK(b && b->key == 2);
    CHECK(c && c->key == 3);
    CHECK(d && d->key == 1);
    CHECK(!iq_next(q));
    CHECK(q->nrunning == 4 && q->nqueued == 0);
    iq_finish(q, a), iq_finish(q, b), iq_finish(q, c), iq_finish(q, d);
    CHECK(q->nrunning == 0 && q->busy == 0);
    CHECK(a->state == IQ_DONE);
    iq_release(q, a), iq_release(q, b), iq_release(q, c), iq_release(q, d);
    CHECK(!iq_find(q, 1) && !iq_find(q, 4));
}

static void test_domains(void)
{
    ImportQueue *q = &s_q;
    iq_init(q);
    // Two jobs of domain 5 and one of domain 6: the second of domain 5 waits for the first.
    iq_request(q, 10, 5, IQ_PRIO_HOVER, false, NULL);
    iq_request(q, 11, 5, IQ_PRIO_MATCH, false, NULL);
    iq_request(q, 12, 6, IQ_PRIO_IDLE, false, NULL);
    IqJob *a = iq_next(q);
    CHECK(a && a->key == 11);
    IqJob *b = iq_next(q);
    CHECK(b && b->key == 12);   // domain 5 is busy: the lower-priority job of domain 6 runs
    CHECK(!iq_next(q));
    // Held (importer_hold_domain: the main thread asks for the domain's lock): domain 5's next job waits after the running one ends.
    q->held = 1u << 5;
    iq_finish(q, a);
    CHECK(!iq_next(q));
    q->held = 0;
    // Waited on (a worker's cross-game build blocks on domain 5's lock, importer.c lk_lock): the same, so the lock goes to the
    // waiter and not to the next job of that domain (the PC's Melee-stage build that waited 16 s behind Ultimate's jobs)
    q->waited = 1u << 5;
    CHECK(!iq_next(q));
    q->waited = 0;
    IqJob *c = iq_next(q);
    CHECK(c && c->key == 10);
    // A request for a running job just touches it.
    bool created = true;
    CHECK(iq_request(q, 10, 5, IQ_PRIO_IDLE, false, &created) == c && !created && c->prio == IQ_PRIO_HOVER);
}

static void test_reprioritize(void)
{
    ImportQueue *q = &s_q;
    iq_init(q);
    iq_request(q, 1, 0, IQ_PRIO_HOVER, false, NULL);
    iq_request(q, 2, 0, IQ_PRIO_COSTUMES, false, NULL);
    // Cycling to costume 2 raises it past the hovered one; the cursor leaving 1 lowers it.
    iq_request(q, 2, 0, IQ_PRIO_COSTUME, false, NULL);
    iq_request(q, 1, 0, IQ_PRIO_IDLE, false, NULL);
    IqJob *a = iq_next(q);
    CHECK(a && a->key == 2);
    iq_finish(q, a);
    iq_release(q, a);
    // Sticky jobs only go up.
    iq_request(q, 3, 0, IQ_PRIO_MATCH, true, NULL);
    iq_request(q, 3, 0, IQ_PRIO_IDLE, false, NULL);
    CHECK(iq_find(q, 3)->prio == IQ_PRIO_MATCH);
    iq_request(q, 3, 0, IQ_PRIO_NOW, false, NULL);
    CHECK(iq_find(q, 3)->prio == IQ_PRIO_NOW);
}

static void test_stale(void)
{
    ImportQueue *q = &s_q;
    iq_init(q);
    s_dropped = 0;
    iq_request(q, 4, 3, IQ_PRIO_HOVER, false, NULL);    // running: never dropped
    IqJob *r = iq_next(q);
    CHECK(r && r->key == 4);
    iq_request(q, 1, 0, IQ_PRIO_HOVER, false, NULL);    // re-requested every frame
    iq_request(q, 2, 1, IQ_PRIO_HOVER, false, NULL);    // the cursor moves on after frame 0
    iq_request(q, 3, 2, IQ_PRIO_MATCH, true, NULL);     // sticky
    for (u64 f = 0; f < 5; f++) {
        iq_request(q, 1, 0, IQ_PRIO_HOVER, false, NULL);
        iq_end_frame(q, 2, on_drop, NULL);
    }
    CHECK(s_dropped == 1 && s_dropped_key[0] == 2);
    CHECK(iq_find(q, 1) && iq_find(q, 3) && iq_find(q, 4) && !iq_find(q, 2));
    CHECK(q->nqueued == 2);
    // The freed slot is reused.
    bool created;
    CHECK(iq_request(q, 5, 0, IQ_PRIO_IDLE, false, &created) && created);
}

static void test_full(void)
{
    ImportQueue *q = &s_q;
    iq_init(q);
    for (u64 k = 0; k < IQ_MAX_JOBS; k++) CHECK(iq_request(q, k + 100, 0, 0, false, NULL));
    CHECK(!iq_request(q, 99, 0, 0, false, NULL));
    CHECK(iq_request(q, 100, 0, 0, false, NULL));   // an existing key still resolves
}

static void test_lru(void)
{
    IqLruItem it[5] = {
        { 100, 10, false, true },   // old
        { 100, 5, true, true },     // older but pinned (the match)
        { 100, 50, false, true },   // recently used
        { 100, 1, false, false },   // not loaded
        { 100, 20, false, true },
    };
    CHECK(iq_lru_victim(it, 5, 400, 500, 60, 5) == -1);   // under budget
    CHECK(iq_lru_victim(it, 5, 400, 300, 60, 5) == 0);
    it[0].live = false;
    CHECK(iq_lru_victim(it, 5, 300, 200, 60, 5) == 4);
    it[4].live = false;
    // Only the recently used one is left: kept while it is within `keep` frames, evicted after.
    CHECK(iq_lru_victim(it, 5, 200, 100, 52, 5) == -1);
    CHECK(iq_lru_victim(it, 5, 200, 100, 56, 5) == 2);
    // Frame 0 edge: nothing used "after now - keep" underflows.
    IqLruItem z = { 10, 0, false, true };
    CHECK(iq_lru_victim(&z, 1, 10, 0, 0, 5) == -1);
    CHECK(iq_lru_victim(&z, 1, 10, 0, 6, 5) == 0);
}

int main(void)
{
    test_order();
    test_domains();
    test_reprioritize();
    test_stale();
    test_full();
    test_lru();
    if (s_fail) {
        printf("frontend_importq: %d failures\n", s_fail);
        return 1;
    }
    printf("frontend_importq: ok\n");
    return 0;
}
