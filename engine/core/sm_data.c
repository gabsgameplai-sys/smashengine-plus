// sm_data.c — see sm_data.h.
#include "sm_data.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// The arena is allocated, not zeroed: a capacity is a generous bound (a Melee fighter model's is 24 MB for a few
// MB used), and zeroing it all would commit every page of it (glibc's calloc clears a heap chunk by hand, unlike
// the fresh pages the Mac's gets). data_arena_add zeroes what it skips (the alignment gaps: the bytes up to
// `used` are deterministic, they are hashed and streamed) and a little past what it adds (a reader that strays
// past the last file's end reads zeros, as it did from the cleared arena).
#define ARENA_TAIL 64u

void data_arena_init(DataArena *a, u32 cap)
{
    a->mem = malloc(cap ? cap : 1);
    if (a->mem) memset(a->mem, 0, cap < ARENA_TAIL ? cap : ARENA_TAIL);
    a->used = 0;
    a->cap = cap;
    a->base = SM_DATA_BASE;
}

void data_arena_free(DataArena *a)
{
    free(a->mem);
    memset(a, 0, sizeof *a);
}

DataAddr data_arena_add(DataArena *a, const void *bytes, u32 size)
{
    u32 at = (a->used + 15u) & ~15u;
    if (at + size > a->cap) return 0;
    memset(a->mem + a->used, 0, at - a->used);
    memcpy(a->mem + at, bytes, size);
    a->used = at + size;
    u32 tail = a->cap - a->used < ARENA_TAIL ? a->cap - a->used : ARENA_TAIL;
    memset(a->mem + a->used, 0, tail);
    return a->base + at;
}

u8 *data_ptr_mut(DataArena *a, DataAddr v)
{
    if (v == 0) return NULL;
    if (v < a->base || v - a->base >= a->used) {
        fprintf(stderr, "sm_data: address %08x outside the arena\n", v);
        abort();
    }
    return a->mem + (v - a->base);
}

const u8 *data_ptr(const DataArena *a, DataAddr v) { return data_ptr_mut((DataArena *)a, v); }
