// assetcache.h — MatchAssets per match descriptor, built or received outside the tick
// (FRONTEND §2.2 #2, §3.1, §4 decision 2).
//
// A match's assets are a pure function of its descriptor: the stage and the distinct fighter
// kinds, in port order (MatchKey). Every peer derives the same key from the same MatchDesc and
// builds the same bytes from its own game data. Nothing here runs
// inside a session tick: the frontend session asks the cache only for assets it already holds
// (fsession.h, the LOADING window), and a rollback's load rebinds by the same lookup.
//
// Entries are kept for the life of the cache, up to ASSET_CACHE_MAX; past that the least recently
// used entry that no snapshot can still name (unused for ASSET_CACHE_KEEP_TICKS) is evicted.
#pragma once
#include "sm_assets.h"
#include "sm_types.h"

#define ASSET_CACHE_MAX 8
#define ASSET_CACHE_KEEP_TICKS 600   // far beyond the snapshot ring (16 ticks)
#define MATCH_KEY_CHARS 32   // eight players' fighters and the other bodies they bring (Nana, Zelda and Sheik: up to four each)
#define MATCH_KEY_ENEMIES 32   // Brawl's Subspace enemy kinds a match can hold (BEN_KINDS, checked where both are seen)

// What a match's assets are built from. Pointer-free, compared bytewise (always memset first).
// Games are the engine's (SmGame); a match of one game has every entry equal to stage_game.
typedef struct MatchKey {
    s32 stage_game;                  // SmGame of the stage
    s32 stage;                       // its id in that game: SSB64 ground kind, Melee stage index
                                     // (match_melee_stage), Brawl stage index (match_brawl_stage),
                                     // Smash 4 stage index (match_sm4sh_stage), Ultimate stage
                                     // index (match_ult_stage)
    s32 nchars;
    s32 games[MATCH_KEY_CHARS];      // each fighter's SmGame; rest 0
    s32 kinds[MATCH_KEY_CHARS];      // distinct (game, kind) fighters, first-port order; rest -1
    // A split match's side B stage (sm_split.h, research/crossgame.md §18): its SmGame and its id in that game (as
    // stage_game / stage name stage A). split_stage_game 0: not a split (keys built with a memset stay valid).
    s32 split_stage_game;
    s32 split_stage;
    // Subspace Emissary enemies in the match (the app's debug `--pve-enemy`, research/brawl/subspace.md): Brawl's kind list (brawl_enemy.h: a byte per kind, kind + 1 in
    // order, 23 the Primid; MATCH_KEY_ENEMIES == BEN_KINDS), all zero none (keys built with a memset stay valid). Brawl's module and the enemies' data join the match's
    // assets whatever game its fighters and stage are.
    u8 enemies[MATCH_KEY_ENEMIES];
    // A boss in the match (the app's `--boss melee:masterhand|crazyhand|hands`, research/melee/boss.md): its Melee fighter kind + 1 (MELEE_BOSS_HANDS + 1: both hands), 0 none (keys built with a memset stay valid). Melee's module and
    // the boss's data join the match's assets whatever game its fighters and stage are.
    s32 boss;
    // A stage cycle's other stages (sm_cycle.h): each one's SmGame and its id in that game (as stage_game / stage), the cycle's
    // second stage first; ncycle 0: none (keys built with a memset stay valid).
    s32 ncycle;
    s32 cycle_game[7];
    s32 cycle_stage[7];
} MatchKey;

typedef struct AssetEntry {
    MatchKey key;
    MatchAssets *assets;
    u64 hash;                        // match_assets_hash
    u64 last_use;
} AssetEntry;

// Background builds (the app's importer, FRONTEND §3.5 "Async import"): when installed, a missing
// entry that asset_cache_want asks for is handed to `submit` (which builds it off the main thread with
// asset_cache_build_detached and files the result with asset_cache_insert_built) instead of being
// built on the spot. `submit` may be called every frame for a key already in flight.
typedef struct AssetCacheAsync {
    void (*submit)(void *user, const MatchKey *k);
    void *user;
} AssetCacheAsync;

typedef struct AssetCache {
    AssetEntry e[ASSET_CACHE_MAX];
    s32 n;
    bool can_build;                  // game data is open: missing entries are built on request
                                     // (for the games whose data is open: SSB64's ROM, Melee's and
                                     // Brawl's discs, Smash 4's archive, Ultimate's data.arc)
    u64 clock;                       // ticks, for eviction (asset_cache_tick)
    u64 st_builds, st_loads;
    double last_build_ms;
    AssetCacheAsync async;           // zero: every build is synchronous
} AssetCache;

void asset_cache_init(AssetCache *c, bool can_build);
void asset_cache_free(AssetCache *c);
static inline void asset_cache_tick(AssetCache *c) { c->clock++; }

// The Melee stages a key can name, by the name melee_stage_load takes ("last" = Final
// Destination, ...); NULL past the end. MatchKey.stage indexes this for Melee.
const char *match_melee_stage(s32 id);
#define MATCH_MELEE_STAGES 10
// The Brawl stages a key can name, by their disc name (stage/melee/STG<name>.PAC: "FINAL" = Final
// Destination, ...; "adv/<LLSSPP>" a Subspace Emissary level file, brawl_stage_path); NULL past the end. MatchKey.stage indexes this for Brawl.
const char *match_brawl_stage(s32 id);
#define MATCH_BRAWL_STAGES 15
// Tabuu's arena (stage/adventure/420101.pac's 420101_2; research/brawl/tabuu.md section 12): a stage of the content that only his
// fight is played on (session_stage_event_only: never in the stage select, its strip, Random or a mix)
#define MATCH_BRAWL_STAGE_TABUU 14
// The Smash 4 stages a key can name, by their folder under stage/melee ("End_f" = Final Destination,
// "BattleField_f" = Battlefield) or, for an Omega form, "end/<Name>" (stage/end/<Name>: "end/Gw3" = Flat Zone X);
// NULL past the end. MatchKey.stage indexes this for Smash 4.
const char *match_sm4sh_stage(s32 id);
#define MATCH_SM4SH_STAGES 60
// The Ultimate stages a key can name, by the module's stage id ("fd" = Final Destination, "battlefield";
// ult_stage.h); NULL past the end. MatchKey.stage indexes this for Ultimate.
const char *match_ult_stage(s32 id);
#define MATCH_ULT_STAGES 75   // 13 stages, their Battlefield and Omega forms, the SSB64 / Melee stages, then Lylat Cruise and the Brawl / Smash 4 stages, then those stages' forms (assetcache.c)

bool match_key_eq(const MatchKey *a, const MatchKey *b);
u64 match_key_hash(const MatchKey *k);

// The entry for key, or NULL. With `build` and can_build, a missing entry is built from the game
// data first (ssb64_match_* / melee_match_* / brawl_match_*: every clip and script, before any tick
// reads them).
// A key mixing games is built when match_key_mixed_ok allows the mix (FRONTEND §3.7), else refused.
AssetEntry *asset_cache_get(AssetCache *c, const MatchKey *k, bool build);
// The mixes of games the engine runs (research/crossgame.md §8, M7a: a Melee stage with Melee and
// Brawl fighters); true for a key of one game.
bool match_key_mixed_ok(const MatchKey *k);
// The same, except that with background builds installed (AssetCache.async) a missing entry is
// submitted there and NULL returned until it has been filed: what a frame loop asks (LOADING's
// holding, netplay's gate). Without them, asset_cache_get.
AssetEntry *asset_cache_want(AssetCache *c, const MatchKey *k, bool build);
// Build a key's assets without touching any cache (any thread). Takes every game's lock the key names (asset_key_lock)
// (sm_lock.h) around the game's builder, since each game's match builder keeps loader state across
// its begin..end calls. *hash receives match_assets_hash, computed under the same lock. NULL on failure.
MatchAssets *asset_cache_build_detached(const MatchKey *k, u64 *hash, double *ms, char *err, size_t errlen);
// Take and release the locks of every game the key names (in SmGame order), as asset_cache_build_detached does:
// whatever reads a build's names (match_assets_save) holds them.
void asset_key_lock(const MatchKey *k);
void asset_key_unlock(const MatchKey *k);
// The first game (in SmGame order) whose lock asset_key_lock takes: the domain an importer job that builds the key runs in, so
// the job's own lock (the importer holds it for the whole job) comes first in that order too. A job in the stage game's domain
// took the stage's game first and the rest after: an Ultimate-stage build holding Ultimate waited for Melee while a Melee-stage
// build of the same fighters held Melee and waited for Ultimate, for good (the PC's netplay load, 2026-12-31). The stage game
// when the key names none.
s32 asset_key_first_game(const MatchKey *k);
// File assets built elsewhere under their key (the cache owns them from now on; freed if the key is
// already present or the cache is full). Main thread. Returns the entry, or NULL.
AssetEntry *asset_cache_insert_built(AssetCache *c, const MatchKey *k, MatchAssets *a, u64 hash, double build_ms);
// A match's CharId for a game's (SmGame) fighter kind, -1 if the assets lack it.
s32 asset_char_for(const MatchAssets *a, s32 game, s32 kind);
