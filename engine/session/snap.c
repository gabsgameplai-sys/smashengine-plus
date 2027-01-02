// snap.c — the snapshot ring. See snap.h.
#include "snap.h"

#include <stdlib.h>

bool snap_init(SnapRing *r, u32 slots, size_t size) {
    memset(r, 0, sizeof(*r));
    r->slots = slots;
    r->size = size;
    r->tick = (u64 *)calloc(slots, sizeof(u64));
    r->sum = (u64 *)calloc(slots, sizeof(u64));
    r->summed = (u8 *)calloc(slots, 1);
    // calloc: a sim whose save() copies padding bytes then hashes them sees zeros, not heap garbage.
    r->buf = (u8 *)calloc(slots, size ? size : 1);
    if (!r->tick || !r->sum || !r->summed || !r->buf) {
        snap_free(r);
        return false;
    }
    for (u32 i = 0; i < slots; ++i) r->tick[i] = SS_TICK_NONE;
    return true;
}

void snap_free(SnapRing *r) {
    free(r->tick);
    free(r->sum);
    free(r->summed);
    free(r->buf);
    memset(r, 0, sizeof(*r));
}

u8 *snap_slot(SnapRing *r, u64 tick) {
    u32 i = (u32)(tick % r->slots);
    r->tick[i] = SS_TICK_NONE; // invalid until committed
    return r->buf + (size_t)i * r->size;
}

void snap_commit(SnapRing *r, u64 tick, u64 sum) {
    u32 i = (u32)(tick % r->slots);
    r->tick[i] = tick;
    r->sum[i] = sum;
    r->summed[i] = 1;
}

void snap_commit_lazy(SnapRing *r, u64 tick) {
    u32 i = (u32)(tick % r->slots);
    r->tick[i] = tick;
    r->sum[i] = 0;
    r->summed[i] = 0;
}

const u8 *snap_get(const SnapRing *r, u64 tick) {
    u32 i = (u32)(tick % r->slots);
    return r->tick[i] == tick ? r->buf + (size_t)i * r->size : NULL;
}

bool snap_sum(const SnapRing *r, u64 tick, u64 *sum) {
    u32 i = (u32)(tick % r->slots);
    if (r->tick[i] != tick) return false;
    if (!r->summed[i]) {
        r->sum[i] = r->hash(r->hash_user, r->buf + (size_t)i * r->size);
        r->summed[i] = 1;
    }
    *sum = r->sum[i];
    return true;
}
