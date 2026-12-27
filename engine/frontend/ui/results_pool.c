// results_pool.c — the victory screens' pool and its bag (results_pool.h). Sim code: integer only.
#include "results_pool.h"

// The pool. One line per screen; the bag deals among them (results_pool.h "Adding a screen").
const ResultsScreen kResultsScreens[] = {
    { "generic", results_generic_emit, RESULTS_GENERIC_START_TICK },
};
const s32 kResultsScreenCount = (s32)(sizeof kResultsScreens / sizeof kResultsScreens[0]);

static u32 mix(u32 h)
{
    h ^= h >> 16, h *= 0x7FEB352Du, h ^= h >> 15, h *= 0x846CA68Bu, h ^= h >> 16;
    return h;
}

s32 results_pool_deal(u32 seed, u32 match, s32 n)
{
    if (n <= 1) return 0;
    if (n > 64) n = 64;
    const u32 round = match / (u32)n, pos = match % (u32)n;
    u8 perm[64];
    for (s32 i = 0; i < n; i++) perm[i] = (u8)i;
    const u32 key = mix(seed * 0x9E3779B9u ^ mix(round + 0x52455355u));   // ("RESU")
    for (s32 i = n - 1; i > 0; i--) {   // Fisher-Yates
        const u32 j = mix(key + (u32)i * 0x85EBCA6Bu) % (u32)(i + 1);
        const u8 t = perm[i];
        perm[i] = perm[j];
        perm[j] = t;
    }
    return perm[pos];
}

const ResultsScreen *results_pool_screen(const FsState *st)
{
    const u32 match = st->match_count ? st->match_count - 1u : 0u;   // (match_count: matches begun; the last one's results)
    return &kResultsScreens[results_pool_deal(st->seed, match, kResultsScreenCount)];
}
