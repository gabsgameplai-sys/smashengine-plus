// snap.h — the snapshot ring (slosh src/snapshot.c, FRONTEND §2.3).
//
// A fixed ring of opaque state buffers, one per tick modulo the slot count. The session saves the
// sim after every simulated tick (first sim and resim alike) and restores tick rb-1 to roll back.
// The ring must outlast the deepest allowed rollback: slots > max_predict + 1.
#pragma once
#include "ss_base.h"

#define SNAP_DEFAULT_SLOTS 16

typedef struct SnapRing {
    u32 slots;
    size_t size; // bytes per state
    u64 *tick;   // SS_TICK_NONE = empty
    u64 *sum;    // checksum taken when the slot was saved (or, with `hash`, when first asked for)
    u8 *summed;  // per slot: `sum` holds the slot's checksum (a lazy commit leaves it 0 until snap_sum)
    u8 *buf;     // slots * size, zero-initialized
    // optional: a saved state's checksum from its bytes (snap_commit_lazy). A rollback resimulates and re-saves the same
    // ticks several times before they are confirmed, and only a confirmed tick's checksum is ever read: hashing at the
    // first snap_sum instead of at every save leaves each tick hashed once.
    u64 (*hash)(void *user, const void *state);
    void *hash_user;
} SnapRing;

bool snap_init(SnapRing *r, u32 slots, size_t size);
void snap_free(SnapRing *r);
// The slot for `tick`, to be filled by the sim's save(); records tick and checksum afterwards.
u8 *snap_slot(SnapRing *r, u64 tick);
void snap_commit(SnapRing *r, u64 tick, u64 sum);
// As snap_commit, the checksum left to `hash` at the first snap_sum (r->hash must be set).
void snap_commit_lazy(SnapRing *r, u64 tick);
// NULL when the tick was evicted or never saved.
const u8 *snap_get(const SnapRing *r, u64 tick);
// The slot's checksum; a lazy one is computed here, once (the ring's arrays are written through its const pointer).
bool snap_sum(const SnapRing *r, u64 tick, u64 *sum);
