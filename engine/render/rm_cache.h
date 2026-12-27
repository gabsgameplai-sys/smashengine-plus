// rm_cache.h — the shared render model and UI images through the import cache (sm_cache.h).
// Render-side only (library rmodel): nothing here is sim state.
//
// Serialization: rm_model_save/_load, rm_image_save/_load and rm_skin_save/_load write and read the
// CPU-side structs (rmodel.h) into an SmWriter / from an SmReader, host layout (the cache is local
// to this machine; RM_CACHE_LAYOUT changes whenever a struct does, and it is folded into every key
// below, so a rebuilt engine never reads an old layout).
//
// Get-or-build: rm_cache_model / rm_cache_image look an entry up and, on a miss, run the importer's
// build function and store its result. The key is the importer's (sm_cache.h SmCacheKey: game, kind,
// item, source identity, the importer's own output version). A model entry can carry the importer's
// extra CPU-side data (skeleton, part tables, visibility...) as opaque bytes: the build function
// writes them to `extra`, and the caller gets them back on a hit or a miss alike, so it parses one
// code path.
//
// When is it worth it? Measure: a decoded model is much bigger than its source (RGBA textures,
// unindexed vertices), so it pays only where decoding is slow. Brawl's fighter models decode in ~2
// ms and its stages in ~10 ms from the (cached) disc files, while their decoded sizes (3-28 MB)
// take longer to read back from the external drive, so models.c caches only the UI art (FRONTEND
// §3.5 "Cache"). Smash 4 and Ultimate importers make the same call for their formats.
#pragma once
#include "rmodel.h"
#include "sm_cache.h"

// Changes whenever RmVertex, RmDraw, RmPart, RmTexture, RmSkin or the stream layout below changes.
#define RM_CACHE_LAYOUT (3u | (u32)(sizeof(RmVertex) << 8) | (u32)(sizeof(RmDraw) << 16))

void rm_model_save(SmWriter *w, const RmModel *m);
// Fills *m (rm_init first; freed and zeroed on failure). False on a malformed stream.
bool rm_model_load(SmReader *r, RmModel *m);
void rm_image_save(SmWriter *w, const RmImage *im);
bool rm_image_load(SmReader *r, RmImage *im);

// Build a model (rm_init'ed *m) and optionally write extra bytes. False on failure (err says why).
typedef bool (*RmModelBuildFn)(void *user, RmModel *m, SmWriter *extra, char *err, size_t errlen);

// Build an image (zeroed *out). False on failure.
typedef bool (*RmImageBuildFn)(void *user, RmImage *out);
// The image for key k: from the cache, else built (and stored). A failed build is not stored.
bool rm_cache_image(const SmCacheKey *k, RmImageBuildFn build, void *user, RmImage *out, bool *hit);
