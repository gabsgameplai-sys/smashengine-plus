// assetjobs.h — a match's MatchAssets built on the background importer (FRONTEND §3.5 "Async
// import"): installed as the asset cache's background builds (AssetCache.async), so asset_cache_want
// (the LOADING window's, netplay's gate, the select screen's prefetch) hands a missing key to an
// importer thread (asset_cache_build_detached, under the stage game's lock) and files the result on
// the main thread when importer_pump delivers it. The bytes are the synchronous build's: only where
// it runs changed, so the assets' hash, the sim and netplay are untouched. A key whose build failed
// is not resubmitted (logged once); one a full cache refused waits two seconds.
#pragma once
#include "assetcache.h"

typedef struct Importer Importer;

void asset_jobs_install(AssetCache *c, Importer *imp);
void asset_jobs_uninstall(AssetCache *c);
// Whether the key's build failed (not resubmitted; err: why). A game's files lost or found again (sm_gamefile.h) forgets the
// failures, so the key is built again when next wanted. False without background builds installed.
bool asset_jobs_failed(AssetCache *c, const MatchKey *k, char *err, size_t errlen);
