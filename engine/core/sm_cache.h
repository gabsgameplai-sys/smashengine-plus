// sm_cache.h — the persistent import cache every game shares (ARCHITECTURE §3.1).
//
// Importing from the user's own already-extracted game files is deterministic but can be slow
// (decoded models, textures and art add up). This keeps what an importer produced on
// disk, keyed so that a different image or a changed importer never reads a stale entry, and
// rebuilds whatever is missing, stale or damaged. Importers and match setup use it; sim code never
// does (it runs outside the tick, like every other disc read).
//
// Root. Resolved once, on first use:
//   1. sm_cache_set_root (the tools' and the app's --cache-dir DIR);
//   2. $SM_CACHE_DIR;
//   3. a packaged app (sm_packaged), and every Windows build: the platform's per-user cache folder
//      (%LOCALAPPDATA%\smashengine\cache, ~/Library/Application Support/smashengine/cache, or
//      $XDG_CACHE_HOME/smashengine, else ~/.cache/smashengine);
//   4. otherwise (a build tree on macOS or Linux) the source tree's cache/ (gitignored), with a log line.
// There is no compiled-in developer location: a developer's shared cache is $SM_CACHE_DIR.
// If none can be created the cache is off for the run (logged): everything still works, it just
// rebuilds. --no-cache or $SM_CACHE=off turns the keyed blobs off on purpose (cold timings, tests);
// the root still resolves, so directory defaults (sm_cache_default_dir) keep working.
// Layout: <root>/<game>/<kind>/<item>.<16 hex>.smc for keyed blobs; importers that write a tree
// of their own (ultimateimport's arc/ and labels/, meleeimport's JSON) keep it under
// <root>/<game>/ too (sm_cache_path).
//
// Keys. An entry is named by (game, kind, item, source, version):
//   - source: the identity of what it was built from, normally sm_cache_fingerprint_file of the
//     game image (size plus sampled content), mixed with any other input's;
//   - version: the importer's output version. Bump it whenever the bytes an importer would store
//     change (a new field, a fix), and every old entry of that kind is ignored from then on.
// The file name carries a hash of the whole key and the header repeats it, so an entry is only
// read back for exactly its key.
//
// File format (little-endian): a 48-byte header
//   u32 magic "SMC1", u32 format version, u64 key hash, u64 source, u32 version, u32 name length,
//   u64 payload length, u64 payload hash (sm_hash64)
// then the name ("game/kind/item", for inspection), then the payload. A read checks every field
// and the payload hash; anything off is logged and treated as a miss, so the entry is rebuilt and
// rewritten, never trusted.
//
// Writes are atomic: a temp file next to the entry (its name carries the pid and a counter), then
// rename over the entry (Windows: MoveFileEx, with readers opening entries FILE_SHARE_DELETE so a
// replace never waits on them). Two processes building the same key (two app instances in a netplay
// test) each write their own temp file; readers only ever see a complete entry, and since builds
// are deterministic, whichever rename lands last holds the same bytes. There is no lock.
// Threads: the process-wide state (root, enable flag, fingerprint memo, stats) is guarded by
// SM_LOCK_CACHE (sm_lock.h), so every game's importer thread may use the cache at once; two threads
// building one key both build and write their own temp file, as two processes do.
#pragma once
#include "sm_assets.h"   // SmWriter / SmReader, sm_hash64
#include "sm_types.h"

// --- root ------------------------------------------------------------------------------------------
// The root directory (created on first use), or NULL if no candidate could be created.
const char *sm_cache_root(void);
// Use `dir` as the root (before first use; later calls re-resolve). NULL returns to the default order.
void sm_cache_set_root(const char *dir);
void sm_cache_set_enabled(bool on);
bool sm_cache_enabled(void);
// "<root>/<rel>" into out (rel may be ""), NULL without a root. The directory is not created.
const char *sm_cache_path(char *out, size_t n, const char *rel);
// A tool's default directory under the root: "<root>/<rel>", or "cache/<rel>" (relative to the
// working directory, the old behaviour) without a root. Returns a static buffer per slot k (0..7),
// so a tool can hold several.
const char *sm_cache_default_dir(int k, const char *rel);
// Command-line flags: --cache-dir DIR, --no-cache. If argv[*i] is one, applies it, advances *i past
// its value and returns true.
bool sm_cache_arg(int argc, char **argv, int *i);
#define SM_CACHE_USAGE "[--cache-dir DIR] [--no-cache]"
// mkdir -p. False on failure.
bool sm_cache_mkdirs(const char *dir);

// --- source identity -------------------------------------------------------------------------------
// A cheap fingerprint of a file: its size and a hash of its content, all of it up to 64 MB,
// else its first MB, its last 64 KB and 64 blocks of 4 KB spread evenly between. Remembered in
// the cache ("sources/fingerprint") by the file's path, size, modification time, device and inode,
// so later runs don't re-read it unless the file changed, and for the life of the process. 0 if the
// file can't be read or the cache is off (then nothing is keyed by it: every importer builds).
u64 sm_cache_fingerprint_file(const char *path);
// The same value computed from the file every time, whether or not the cache is on (the game library's
// version table works with --no-cache too).
u64 sm_cache_fingerprint_content(const char *path);
// The whole file's sm_hash64 (seeded with seed) and its size, remembered as the fingerprint is: by the file's path, seed and
// stat identity, for the life of the process and across runs in the cache ("sources/filehash"), so a later run reads the
// file again only if it changed (the theme library's file hashes at every launch: research/perf/launch.md). With the cache
// off it is computed from the file (the process memo still holds it). False (*hash and *size 0) if the file can't be read.
bool sm_cache_file_hash(const char *path, u64 seed, u64 *hash, u64 *size);
// Its process memo dropped (tests: the next call reads the cache's entry, or the file).
void sm_cache_file_hash_forget(void);
// Mix more input identity into a source (another file's fingerprint, an option).
static inline u64 sm_cache_mix(u64 source, u64 v) { return sm_hash64(&v, sizeof v, source ^ 0x534D4358ull); }
u64 sm_cache_mix_str(u64 source, const char *s);

// --- keyed blobs -----------------------------------------------------------------------------------
typedef struct SmCacheKey {
    const char *game;      // directory under the root: "ssb64", "melee", "brawl", "sm4sh", "ultimate"
    const char *kind;      // what the importer stores: "disc", "art", "model", "stage", "clips", ...
    const char *item;      // which one: "fighter/Fox/FitFox.pac", "fox/0", ... (any text; sanitized
                           // for the file name, and hashed as given, so case and '/' still count)
    u64 source;            // identity of the inputs (sm_cache_fingerprint_file, sm_cache_mix)
    u32 version;           // the importer's output version for this kind
} SmCacheKey;

// Build the payload into `out` (an empty writer). False on failure (err says why); nothing is stored.
typedef bool (*SmCacheBuildFn)(void *user, SmWriter *out, char *err, size_t errlen);

// A valid entry's payload (heap, caller frees; *len may be 0). False if the cache is off or the
// entry is absent, stale or damaged (the last two are logged).
bool sm_cache_get(const SmCacheKey *k, u8 **bytes, size_t *len);
// Whether a current entry exists (its header matches the key; the payload isn't read or checked). *len: its size.
bool sm_cache_has(const SmCacheKey *k, size_t *len);
// Store a payload atomically. False (logged) on an I/O failure; never fatal.
bool sm_cache_put(const SmCacheKey *k, const void *bytes, size_t len);
// sm_cache_get, else build and sm_cache_put. *hit (may be NULL) says which. False only if the build
// failed. With the cache off it always builds.
bool sm_cache_get_or_build(const SmCacheKey *k, SmCacheBuildFn build, void *user, u8 **bytes, size_t *len, bool *hit,
                           char *err, size_t errlen);
// The entry's path (whether or not it exists), NULL if the cache is off.
const char *sm_cache_entry_path(const SmCacheKey *k, char *out, size_t n);
// Delete one entry (tests, a known-bad import). True if a file was removed.
bool sm_cache_remove(const SmCacheKey *k);
// sm_cache_put, then remove the same item's older entries: the files beside it whose header names the same game, kind
// and item under another source or version (a re-bake after its inputs or format changed). For kinds where only the
// current entry is ever read (baked portraits), so the store doesn't keep every old copy. Returns sm_cache_put's result;
// nothing is removed if the put failed. The count removed goes to *removed (may be NULL).
bool sm_cache_put_sole(const SmCacheKey *k, const void *bytes, size_t len, u32 *removed);
// The same sweep without a put: every entry under <root>/<game>/<kind> that shares its game, kind and item with a newer
// one (by modification time) is removed. For a store that grew before sm_cache_put_sole. Counts and bytes may be NULL.
bool sm_cache_prune_kind(const char *game, const char *kind, u32 *removed, u64 *bytes);
// The same, saying what it would remove without removing it when `dry` (the storage page's "what a prune frees").
bool sm_cache_prune_kind_ex(const char *game, const char *kind, bool dry, u32 *removed, u64 *bytes);

// Counters since process start (or the last reset).
typedef struct SmCacheStats {
    u64 hits, misses, rejected, builds, build_failures, writes, write_failures;
    u64 bytes_read, bytes_written;
    f64 read_ms, build_ms, write_ms;
    u64 files_hashed;   // whole files read by sm_cache_file_hash (a warm launch reads none: research/perf/launch.md)
} SmCacheStats;
SmCacheStats sm_cache_stats(void);
void sm_cache_stats_reset(void);

// --- walking the store (smcache stats / clear) ------------------------------------------------------
// Calls fn for every regular file under <root>/<sub> (sub may be ""), depth first. Skips key files
// (keys.txt, *.keys, *.key) and never reads file contents.
typedef void (*SmCacheWalkFn)(const char *path, const char *rel, u64 size, f64 mtime, void *user);
bool sm_cache_walk(const char *sub, SmCacheWalkFn fn, void *user);

// rename() that replaces an existing target on every platform (on Windows plain rename refuses it): 0 on success.
int sm_cache_rename(const char *from, const char *to);


