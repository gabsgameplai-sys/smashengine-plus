// sm_data.h — an arena for game data kept in its original format (importers, ARCHITECTURE §3).
//
// Files are copied in as-is (big-endian for every Nintendo console Smash shipped on) and
// pointers inside them are relocated to 32-bit arena addresses ("vaddr"), so structs keep the
// layout the game's own compiler gave them and generated accessors read them directly.
#pragma once
#include "sm_be.h"
#include "sm_types.h"

typedef u32 DataAddr;                 // 0 = NULL
#define SM_DATA_BASE 0x20000000u

typedef struct DataArena {
    u8 *mem;
    u32 used, cap;
    u32 base;                         // address of mem[0] (SM_DATA_BASE unless a game's loader uses its own)
} DataArena;

// Contents are immutable once a match starts (the arena belongs to its MatchAssets, sm_assets.h).
void data_arena_init(DataArena *a, u32 cap);
void data_arena_free(DataArena *a);
// Copy `size` bytes in (16-byte aligned); returns its address, 0 if full.
DataAddr data_arena_add(DataArena *a, const void *bytes, u32 size);
// Host pointer for an address (NULL for 0); aborts outside the arena.
// data_ptr_mut is for importers building an arena, never for sim code.
const u8 *data_ptr(const DataArena *a, DataAddr v);
u8 *data_ptr_mut(DataArena *a, DataAddr v);
