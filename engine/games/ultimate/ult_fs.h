// ult_fs.h — Smash Ultimate files by archive path (the data.arc root).
//
// A read looks in two places, in order:
//   1. the extraction cache (cache/ultimate/arc/<path>);
//   2. data.arc itself, through the Rust tool ultx (tools/import/ultimate), which writes the file
//      into the cache first. Plain paths go to one `ultx extract-many` kept running (ult_fs_idle);
//      a batch gets a run of its own only when that one can't serve it.
//
// Why a separate Rust tool for step 2: data.arc's filesystem (hash-indexed tables, files shared
// between fighter slots, regional variants, zstd) is what the community crate smash-arc exists
// for, and it only matters at import time. Everything inside the files is parsed here in C.
// Linking the crate into the engine would add a Rust toolchain to every build; shelling out keeps
// it an importer-only dependency, and a cache works without it (or without the
// archive). ultx is found at $ULTX, else tools/import/ultimate/target/release/ultx.
//
// A request "dir/#0x<hash40 of the file name>" names a file the label lists don't have (ultx
// finds it by its parent directory and name hashes); it is cached as dir/0x<hash>.
// Version: 13.0.2 (the romfs in data.arc is the patched one; claim ult.version).
#pragma once
#include "sm_types.h"

typedef struct UltFs UltFs;

// arc: data.arc (may be NULL: cache only). cache: the extraction directory
// (created if missing).
UltFs *ult_fs_open(const char *arc, const char *cache, char *err, size_t errlen);
void ult_fs_close(UltFs *fs);
// Where ultx is: $ULTX, else next to the running program, else the source tree's cargo build (out).
const char *ult_ultx_path(char *out, size_t n);
// Make sure every path is available (extracting missing ones in one ultx run). Returns how many
// of them are now available.
u32 ult_fs_fetch(UltFs *fs, const char *const *paths, u32 n);
// ult_fs_fetch for a thread of its own that must not hold the game's lock through the ultx runs (seconds on a slow drive,
// and every reader of the game waits on that lock: sm_lock.h). `domain` is the lock (SM_GAME_ULTIMATE): held only to see
// what the cache lacks and to move what ultx wrote into a staging folder of its own into the cache (a rename each, so no
// reader sees a file half written); ultx itself runs without it. Returns how many of the paths are available now.
u32 ult_fs_fetch_aside(UltFs *fs, const char *const *paths, u32 n, s32 domain);
// The plain paths' extractions go through one ultx kept running (extract-many on its stdin: data.arc's tables read once), started at
// the first and stopped here once it has had no request for idle_s seconds (it holds ~250 MB while it runs). Any thread; a no-op
// while a request is in flight. ult_fs_close stops it too.
void ult_fs_idle(UltFs *fs, u32 idle_s);
// Read a file (malloc'd), NULL if it can't be found. Extracts on demand.
u8 *ult_fs_read(UltFs *fs, const char *path, u32 *size);
// The same from the cache only: NULL when the file isn't extracted yet (no ultx run). For the main thread's reads at play time
// (a sound's bank, a jingle): a miss there plays late or not at all instead of waiting out an extraction.
u8 *ult_fs_read_local(UltFs *fs, const char *path, u32 *size);
// Whether reading the path now would run no ultx: it is in the cache, or known to be missing from the archive (or there is no
// archive to extract from). A cheap check for the main thread (a stat).
bool ult_fs_settled(UltFs *fs, const char *path);
// Where a path would be read from (a cache file), for messages. "" if nowhere.
const char *ult_fs_where(UltFs *fs, const char *path, char *buf, size_t n);
// The archive it reads (data.arc), "" with the extraction cache only (tools that run ultx themselves: ult_assets.c).
const char *ult_fs_arc(const UltFs *fs);
// The file-name hashes of a directory of the archive (ultx ls), at most cap of them; 0 without the archive.
u32 ult_fs_list_names(UltFs *fs, const char *dir, u64 *out, u32 cap);
// Counters: files served from the cache, and extracted.
void ult_fs_stats(const UltFs *fs, u32 *cache, u32 *extracted);
