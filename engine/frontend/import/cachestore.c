// cachestore.c — the import cache as the player sees it (cachestore.h).
#include "cachestore.h"

#include <stdio.h>
#include <string.h>

#include "bakeport.h"
#include "sm_cache.h"

const char *const kCacheGameDirs[CS_GAMES] = { "ssb64", "melee", "brawl", "sm4sh", "ultimate" };
const char *const kCacheGameNames[CS_GAMES] = { "SSB64", "MELEE", "BRAWL", "SMASH 4", "ULTIMATE" };
const char *const kCacheKindNames[CS_KINDS] = { "PORTRAITS", "GAME DATA", "EXTRACTED FILES" };

static const char *const kPortraitKinds[] = { "bakeport", "bakeport_rel", "bakeport_rel_bounds", "bakeport_v", "portrait", "portraitfit",
                                              "cellart" };
static const char *const kPruneKinds[] = { "bakeport", "bakeport_rel", "bakeport_v", "art", "cellart" };   // (smcache prune's: where old copies pile up)
static const char *const kSharedDirs[] = { "ui", "gpu", "sources", "themes" };          // (the entries outside the games' folders)

bool cachestore_portrait_kind(const char *kind)
{
    for (size_t i = 0; i < sizeof kPortraitKinds / sizeof *kPortraitKinds; i++)
        if (!strcmp(kind, kPortraitKinds[i])) return true;
    return false;
}

// A cache entry's file (or a write's stray temporary): the only files ever removed.
static bool entry_file(const char *name)
{
    const size_t n = strlen(name);
    return (n > 4 && !strcmp(name + n - 4, ".smc")) || strstr(name, ".smc.tmp.") != NULL;
}

// The path's first component into out (its length), and a pointer past its '/' (NULL: none).
static const char *first(const char *rel, char *out, size_t n)
{
    const char *s = strchr(rel, '/');
    const size_t k = s ? (size_t)(s - rel) : strlen(rel);
    snprintf(out, n, "%.*s", (int)(k < n ? k : n - 1), rel);
    return s ? s + 1 : NULL;
}

s32 cachestore_classify(const char *rel, s32 *game)
{
    *game = -1;
    if (!rel || strstr(rel, "..")) return -1;
    char top[64], kind[96];
    const char *rest = first(rel, top, sizeof top);
    for (s32 g = 0; g < CS_GAMES; g++) {
        if (strcmp(top, kCacheGameDirs[g])) continue;
        *game = g;
        if (!rest || !strchr(rest, '/')) return CS_IMPORTED;   // (a file directly in the game's folder: an importer's)
        first(rest, kind, sizeof kind);
        if (cachestore_portrait_kind(kind)) return CS_PORTRAITS;
        if (g == 4 && !strcmp(kind, "arc")) return CS_EXTRACTED;
        return CS_IMPORTED;
    }
    for (size_t i = 0; i < sizeof kSharedDirs / sizeof *kSharedDirs; i++) {
        const char *base = strrchr(rel, '/');
        if (!strcmp(top, kSharedDirs[i]) && rest && entry_file(base ? base + 1 : rel)) return CS_KINDS;
    }
    return -1;
}

static void measure_fn(const char *path, const char *rel, u64 size, f64 mtime, void *user)
{
    (void)path, (void)mtime;
    CacheUsage *u = user;
    s32 g;
    const s32 k = cachestore_classify(rel, &g);
    if (k < 0) return;
    if (k == CS_KINDS) {
        u->other += size, u->other_files++;
        return;
    }
    u->bytes[g][k] += size, u->files[g][k]++;
    if (k == CS_PORTRAITS && !strncmp(rel + strlen(kCacheGameDirs[g]), "/bakeport/", 10)) u->bakes[g] += size;
}

bool cachestore_measure(CacheUsage *u)
{
    memset(u, 0, sizeof *u);
    if (!sm_cache_root()) return false;
    u->ok = true;
    for (s32 g = 0; g < CS_GAMES; g++) sm_cache_walk(kCacheGameDirs[g], measure_fn, u);
    for (size_t i = 0; i < sizeof kSharedDirs / sizeof *kSharedDirs; i++) sm_cache_walk(kSharedDirs[i], measure_fn, u);
    for (s32 g = 0; g < CS_GAMES; g++)
        for (size_t i = 0; i < sizeof kPruneKinds / sizeof *kPruneKinds; i++) {
            u32 n = 0;
            u64 b = 0;
            if (sm_cache_prune_kind_ex(kCacheGameDirs[g], kPruneKinds[i], true, &n, &b)) u->stale += b, u->stale_files += n;
        }
    for (s32 g = 0; g < CS_GAMES; g++) {
        for (s32 k = 0; k < CS_KINDS; k++) u->game_total[g] += u->bytes[g][k];
        u->total += u->game_total[g];
    }
    u->total += u->other;
    return true;
}

u64 cachestore_bakes_at(const CacheUsage *u, s32 game, u32 cur, u32 res)
{
    u64 b = 0;
    for (s32 g = 0; g < CS_GAMES; g++)
        if (game < 0 || g == game) b += u->bakes[g];
    const s32 ic = bake_size_index(cur), ir = bake_size_index(res);
    if (ic < 0 || ir < 0 || ic == ir) return b;
    return (u64)((f64)b * (f64)kBakeSizeDisk[ir] / (f64)kBakeSizeDisk[ic] + 0.5);
}

typedef struct ClearCtx { s32 what; CacheFreed *out; } ClearCtx;

static void clear_fn(const char *path, const char *rel, u64 size, f64 mtime, void *user)
{
    (void)mtime;
    ClearCtx *c = user;
    const char *base = strrchr(rel, '/');
    s32 g;
    const s32 k = cachestore_classify(rel, &g);
    if (g < 0) return;
    // (the cache's own files: an entry's .smc, or Ultimate's extracted files, which only CS_CLEAR_GAME takes)
    const bool extracted = k == CS_EXTRACTED;
    if (!extracted && !entry_file(base ? base + 1 : rel)) return;
    const bool take = c->what == CS_CLEAR_PORTRAITS ? k == CS_PORTRAITS
                    : c->what == CS_CLEAR_IMPORTED ? k == CS_IMPORTED
                    : extracted || k == CS_PORTRAITS || k == CS_IMPORTED;
    if (!take) return;
    if (remove(path) == 0) c->out->files++, c->out->bytes += size;
    else c->out->failed++;
}

bool cachestore_clear(s32 what, s32 game, CacheFreed *out)
{
    memset(out, 0, sizeof *out);
    if (!sm_cache_root() || game < -1 || game >= CS_GAMES) return false;
    for (s32 g = 0; g < CS_GAMES; g++) {
        if (game >= 0 && g != game) continue;
        if (what == CS_PRUNE) {
            for (size_t i = 0; i < sizeof kPruneKinds / sizeof *kPruneKinds; i++) {
                u32 n = 0;
                u64 b = 0;
                if (sm_cache_prune_kind(kCacheGameDirs[g], kPruneKinds[i], &n, &b)) out->files += n, out->bytes += b;
            }
            continue;
        }
        ClearCtx c = { what, out };
        if (what == CS_CLEAR_PORTRAITS) {   // (the portraits' kind folders alone: the rest of the game's folder isn't walked)
            for (size_t i = 0; i < sizeof kPortraitKinds / sizeof *kPortraitKinds; i++) {
                char sub[128];
                snprintf(sub, sizeof sub, "%s/%s", kCacheGameDirs[g], kPortraitKinds[i]);
                sm_cache_walk(sub, clear_fn, &c);
            }
        } else {
            sm_cache_walk(kCacheGameDirs[g], clear_fn, &c);
        }
    }
    return true;
}

const char *cachestore_bytes_text(u64 b, char *out, size_t n)
{
    if (b >= 1000ull * 1048576ull) snprintf(out, n, "%.1f GB", (double)b / 1073741824.0);
    else if (b >= 1048576ull) snprintf(out, n, "%.0f MB", (double)b / 1048576.0);
    else if (b >= 1024ull) snprintf(out, n, "%.0f KB", (double)b / 1024.0);
    else snprintf(out, n, "%llu B", (unsigned long long)b);
    return out;
}
