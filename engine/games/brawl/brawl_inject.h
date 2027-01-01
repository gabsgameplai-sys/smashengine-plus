// brawl_inject.h — the installed mod's P+Ex code injections ("injects/*.GCT") applied to the
// common moveset and a synthetic Wii-RAM block holding the injected scripts and argument tables.
//
// The mod's movesets and injected scripts refer to each other by absolute Wii addresses: the
// common moveset (Fighter.pac child 0) sits at 0x80F9FC20 and the injected scripts/data occupy
// fixed addresses around 0x80540000. We load the GCT writes into the arena (patching the common
// moveset's loaded bytes and a zeroed 0x50000-byte synthetic block) and expose the Wii -> arena
// mapping so the script translator can follow those pointers.
#pragma once
#include <stdbool.h>

#include "brawl_disc.h"
#include "brawl_fighter.h"
#include "sm_data.h"

#define BRAWL_COMMON_WII_BASE 0x80F9FC20u
#define BRAWL_INJ_WII_BASE 0x80540000u
#define BRAWL_INJ_WII_SIZE 0x00050000u

typedef struct BrawlInject {
    bool have;
    u32 common_wii;         // 0x80F9FC20
    DataAddr common_data;   // arena address of common moveset data[0]
    u32 common_size;        // its data_size
    DataAddr inj_data;      // arena address of the synthetic Wii block (0x80540000..0x805A0000)
    u32 inj_size;
    BrawlMoveset inj_ms;    // fake archive view over the synthetic block (no sections/externals)
    u32 nfiles, nwrites, ncommon, ninj, nskip;
} BrawlInject;

// Read the mod overlay's injects/*.GCT and apply direct writes (00/02/04/06) to `a`'s common
// moveset bytes and to a new synthetic arena block. No-op (have=false) without a mod / injects.
bool brawl_inject_load(BrawlDisc *disc, DataArena *a, const BrawlMoveset *common, BrawlInject *out);
void brawl_inject_free(BrawlInject *inj);

// Map a Wii address to its arena address. `bytes` is the size the caller needs at the target.
// Returns 1 for the common moveset, 2 for the injected block, 0 if unmapped (or too short).
int brawl_inject_lookup(const BrawlInject *inj, u32 wii, u32 bytes, DataAddr *out);
