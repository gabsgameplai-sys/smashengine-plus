// cachestore.h — the import cache as the player sees it (SETTINGS > FOLDERS > STORAGE, app/storage.h; FRONTEND "Storage"): how much
// space it uses per game and per kind in plain words, what each portrait size would take, and the player's three ways to give
// space back: a game's portraits re-rendered, a game's imported data cleared (made again on its next use), the old copies pruned.
// GPU-free and SDL-free (library smuiart) so the ctest reaches it without game data; app/storage.c runs it on a thread of its own.
//
// What is counted (sm_cache.h's layout): everything under each game's folder (<root>/ssb64, melee, brawl, sm4sh, ultimate), by its
// kind folder:
//   PORTRAITS        the select screen's bakes and their kin (bakeport, bakeport_rel, bakeport_rel_bounds, bakeport_v), the 2D
//                    portrait crops (portrait, portraitfit) and SSB64's cell art (cellart);
//   EXTRACTED FILES  Ultimate's files copied out of its archive (ultimate/arc: the importer's own tree);
//   GAME DATA        every other kind (models, stages, sounds, art, skins, ...) and the importers' own files under the folder;
// and OTHER: the shared entries outside the games' folders (ui, gpu, sources, themes: the cell cache's pictures, the shaders, the
// files' fingerprints), cache entries (*.smc) only. Nothing else under the root is the cache's (the player's recordings, logs,
// reports, themes and packs may live there): it is neither counted nor ever touched.
//
// What is removed: only cache entries (*.smc, and a write's stray *.smc.tmp.*) under a game's kind folders, never another file:
//   CS_CLEAR_PORTRAITS  the game's PORTRAITS kinds (gameprep makes the select screen's again in the background; the 2D crops are
//                       made again when shown; bakeport_rel and bakeport_v only by hand, portraitbake --relative / --theme-props);
//   CS_CLEAR_IMPORTED   the game's other kinds' entries (built again on next use, as a damaged entry is); the importers' own trees
//                       (Ultimate's extracted files, Melee's fighters JSON, ...) are kept;
//   CS_PRUNE            the old copies (sm_cache_prune_kind: an item's entries but its newest) of bakeport, bakeport_rel, bakeport_v.
//   CS_CLEAR_GAME       both of the game's own kinds above (portraits and imported data, extracted files included): the GAMES page's RESET.
#pragma once
#include <stdbool.h>

#include "sm_types.h"

#define CS_GAMES 5
enum { CS_PORTRAITS, CS_IMPORTED, CS_EXTRACTED, CS_KINDS };
extern const char *const kCacheGameDirs[CS_GAMES];    // "ssb64", "melee", "brawl", "sm4sh", "ultimate" (ManifestGame order)
extern const char *const kCacheGameNames[CS_GAMES];   // "SSB64", "MELEE", "BRAWL", "SMASH 4", "ULTIMATE"
extern const char *const kCacheKindNames[CS_KINDS];   // "PORTRAITS", "GAME DATA", "EXTRACTED FILES"

typedef struct CacheUsage {
    bool ok;                            // there was a root to measure
    u64 bytes[CS_GAMES][CS_KINDS];
    u64 files[CS_GAMES][CS_KINDS];
    u64 bakes[CS_GAMES];                // of the portraits: the select screen's bakes (bakeport), what the portrait size scales
    u64 other, other_files;             // the shared entries
    u64 stale, stale_files;             // what CS_PRUNE would free now
    u64 game_total[CS_GAMES], total;
} CacheUsage;

// The kind a root-relative path ("melee/bakeport/3_0.0123456789abcdef.smc") counts as: CS_* with *game its index, CS_KINDS with
// *game -1 for a shared entry (OTHER), -1 for a file that isn't counted.
s32 cachestore_classify(const char *rel, s32 *game);
// Whether a kind folder's entries are portraits (CS_CLEAR_PORTRAITS's).
bool cachestore_portrait_kind(const char *kind);
// The cache under sm_cache_root() measured (a walk of the games' folders and the shared ones, and a dry prune). False: no root.
bool cachestore_measure(CacheUsage *u);
// The bytes the select screen's bakes of `game` (-1: every game) would take at portrait size `res`, from those measured at `cur`
// (the size they were made at): bakeport_res's ratio, kBakeSizeDisk. The portraits' other kinds don't change with the size.
u64 cachestore_bakes_at(const CacheUsage *u, s32 game, u32 cur, u32 res);

enum { CS_CLEAR_PORTRAITS, CS_CLEAR_IMPORTED, CS_PRUNE, CS_CLEAR_GAME };
typedef struct CacheFreed { u64 files, bytes, failed; } CacheFreed;
// One of the actions above on a game (-1: every game). False: no root (nothing done). out's counts what went.
bool cachestore_clear(s32 what, s32 game, CacheFreed *out);
// "5.3 GB", "120 MB", "64 KB", "0 B".
const char *cachestore_bytes_text(u64 b, char *out, size_t n);
