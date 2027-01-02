// importq.c — see importq.h. Bookkeeping only: no threads, no clock, no I/O.
#include "importq.h"

#include <string.h>

void iq_init(ImportQueue *q) { memset(q, 0, sizeof *q); }

IqJob *iq_find(ImportQueue *q, u64 key)
{
    for (u32 i = 0; i < IQ_MAX_JOBS; i++)
        if (q->job[i].state != IQ_FREE && q->job[i].key == key) return &q->job[i];
    return NULL;
}

IqJob *iq_request(ImportQueue *q, u64 key, s32 domain, s32 prio, bool sticky, bool *created)
{
    if (created) *created = false;
    q->st_requests++;
    IqJob *j = iq_find(q, key);
    if (j) {
        if (j->state == IQ_QUEUED) {
            // A newer request says how much it matters now: a hover that became a costume cycle
            // goes up, a fighter the cursor left goes down. Sticky (match) jobs only go up.
            if (!j->sticky || prio > j->prio) j->prio = prio;
            j->sticky |= sticky;
        }
        j->touched = q->frame;
        return j;
    }
    for (u32 i = 0; i < IQ_MAX_JOBS; i++) {
        j = &q->job[i];
        if (j->state != IQ_FREE) continue;
        memset(j, 0, sizeof *j);
        j->key = key;
        j->domain = domain >= 0 && domain < IQ_MAX_DOMAINS ? domain : 0;
        j->prio = prio;
        j->seq = q->seq++;
        j->touched = q->frame;
        j->state = IQ_QUEUED;
        j->sticky = sticky;
        q->nqueued++;
        if (created) *created = true;
        return j;
    }
    return NULL;
}

IqJob *iq_next(ImportQueue *q)
{
    IqJob *best = NULL;
    for (u32 i = 0; i < IQ_MAX_JOBS; i++) {
        IqJob *j = &q->job[i];
        if (j->state != IQ_QUEUED || ((q->busy | q->held | q->waited) & (1u << j->domain))) continue;
        if (!best || j->prio > best->prio || (j->prio == best->prio && j->seq < best->seq)) best = j;
    }
    if (!best) return NULL;
    best->state = IQ_RUNNING;
    q->busy |= 1u << best->domain;
    q->nqueued--;
    q->nrunning++;
    return best;
}

void iq_finish(ImportQueue *q, IqJob *j)
{
    if (j->state != IQ_RUNNING) return;
    j->state = IQ_DONE;
    q->busy &= ~(1u << j->domain);
    q->nrunning--;
}

void iq_release(ImportQueue *q, IqJob *j)
{
    if (j->state == IQ_RUNNING) return;
    if (j->state == IQ_QUEUED) q->nqueued--;
    memset(j, 0, sizeof *j);
}

u32 iq_end_frame(ImportQueue *q, u64 keep, void (*drop)(void *user, IqJob *j), void *user)
{
    u32 n = 0;
    for (u32 i = 0; i < IQ_MAX_JOBS; i++) {
        IqJob *j = &q->job[i];
        if (j->state != IQ_QUEUED || j->sticky || q->frame - j->touched <= keep) continue;
        if (drop) drop(user, j);
        iq_release(q, j);
        n++;
    }
    q->st_dropped += n;
    q->frame++;
    return n;
}

s32 iq_lru_victim(const IqLruItem *items, u32 n, size_t total, size_t budget, u64 now, u64 keep)
{
    if (total <= budget) return -1;
    s32 best = -1;
    for (u32 i = 0; i < n; i++) {
        const IqLruItem *it = &items[i];
        if (!it->live || it->pinned || it->last_use + keep >= now) continue;
        if (best < 0 || it->last_use < items[best].last_use) best = (s32)i;
    }
    return best;
}
