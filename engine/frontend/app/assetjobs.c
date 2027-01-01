// assetjobs.c — see assetjobs.h.
#include "assetjobs.h"

#include <SDL3/SDL.h>
#include <stdlib.h>

#include "importer.h"
#include "sm_gamefile.h"

#include <stdio.h>

typedef struct AssetJobs {
    AssetCache *cache;
    Importer *imp;
    MatchKey failed[8];          // not resubmitted: its build failed (retry 0), or until retry (ms: the cache was full)
    f64 retry[8];
    char err[8][160];            // a failed build's reason ("" for a full cache)
    s32 nfailed;
    u32 gamefile_serial;         // sm_gamefile_serial when the list was last checked: a game's files back, its failures go
} AssetJobs;

static void submit(void *user, const MatchKey *k);

static void hold_back(AssetJobs *aj, const MatchKey *k, f64 retry, const char *err)
{
    s32 i = 0;
    while (i < aj->nfailed && !match_key_eq(&aj->failed[i], k)) i++;
    if (i == aj->nfailed) {
        if (aj->nfailed == (s32)SM_ARRAY_COUNT(aj->failed)) i = 0;   // (full: the oldest goes)
        else aj->nfailed++;
    }
    aj->failed[i] = *k;
    aj->retry[i] = retry;
    snprintf(aj->err[i], sizeof aj->err[i], "%s", err ? err : "");
}

// A game's files lost or found again (sm_gamefile.h) since the last look: the failed builds are tried again when next wanted (the
// drive is back, or the next failure says so again).
static void forget_on_change(AssetJobs *aj)
{
    const u32 serial = sm_gamefile_serial();
    if (serial == aj->gamefile_serial) return;
    aj->gamefile_serial = serial;
    aj->nfailed = 0;
}

bool asset_jobs_failed(AssetCache *c, const MatchKey *k, char *err, size_t errlen)
{
    if (err && errlen) err[0] = 0;
    if (!c || c->async.submit != submit) return false;
    AssetJobs *aj = c->async.user;
    forget_on_change(aj);
    for (s32 i = 0; i < aj->nfailed; i++)
        if (aj->retry[i] == 0.0 && match_key_eq(&aj->failed[i], k)) {
            if (err && errlen) snprintf(err, errlen, "%s", aj->err[i]);
            return true;
        }
    return false;
}

typedef struct MatchJob {
    ImportTask t;
    AssetJobs *aj;
    MatchKey key;
    MatchAssets *assets;
    u64 hash;
    double ms;
    char err[256];
} MatchJob;

static void job_run(ImportTask *t)
{
    MatchJob *j = (MatchJob *)t;
    j->assets = asset_cache_build_detached(&j->key, &j->hash, &j->ms, j->err, sizeof j->err);
}

static void job_done(ImportTask *t)
{
    MatchJob *j = (MatchJob *)t;
    AssetJobs *aj = j->aj;
    if (j->assets) {
        SDL_Log("assets: game %d stage %d built in %.1f ms on a worker (%.1f ms after the request)", (int)j->key.stage_game,
                (int)j->key.stage, j->ms, t->end_ms - t->submit_ms);
        // (a full cache, every entry still nameable by a snapshot: not again for two seconds)
        if (!asset_cache_insert_built(aj->cache, &j->key, j->assets, j->hash, j->ms)) hold_back(aj, &j->key, importer_now_ms() + 2000.0, NULL);
    } else {
        SDL_Log("assetcache: build failed (game %d stage %d): %s", (int)j->key.stage_game, (int)j->key.stage, j->err);
        hold_back(aj, &j->key, 0.0, j->err);
    }
    free(j);
}

static void job_drop(ImportTask *t) { free(t); }

// AssetCache.async.submit: wanted now or soon (LOADING, or everyone locked in): the top priority,
// sticky, so it finishes whoever asks next.
static void submit(void *user, const MatchKey *k)
{
    AssetJobs *aj = user;
    forget_on_change(aj);
    for (s32 i = 0; i < aj->nfailed; i++)
        if (match_key_eq(&aj->failed[i], k) && (aj->retry[i] == 0.0 || importer_now_ms() < aj->retry[i])) return;
    u64 key = match_key_hash(k) ^ 0x4D41544348ull;
    if (importer_touch(aj->imp, key, IQ_PRIO_NOW, true)) return;
    MatchJob *j = calloc(1, sizeof *j);
    j->aj = aj;
    j->key = *k;
    j->t.key = key;
    j->t.domain = asset_key_first_game(k);   // (the job's lock first in the order asset_key_lock takes the rest: assetcache.h)
    snprintf(j->t.what, sizeof j->t.what, "match assets, game %d stage %d", (int)k->stage_game, (int)k->stage);
    j->t.run = job_run, j->t.done = job_done, j->t.drop = job_drop;
    if (!importer_submit(aj->imp, &j->t, IQ_PRIO_NOW, true)) free(j);
}

void asset_jobs_install(AssetCache *c, Importer *imp)
{
    if (!c || !imp) return;
    AssetJobs *aj = calloc(1, sizeof *aj);
    aj->cache = c;
    aj->imp = imp;
    c->async = (AssetCacheAsync){ submit, aj };
}

void asset_jobs_uninstall(AssetCache *c)
{
    if (!c || !c->async.submit) return;
    free(c->async.user);
    c->async = (AssetCacheAsync){ NULL, NULL };
}
