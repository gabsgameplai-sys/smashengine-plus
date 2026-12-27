// packlib.h — the param pack library (research/ui/modes_and_transitions.md "Param packs"): the packs on this machine, by
// where they live, and the cache of packs received from a room's host.
//
// A pack is a TOML file (core/sm_pack.h). The library scans folders (the shipped data/packs, and the packs/ folder of the
// user's content folder) for *.toml, reads each one's header and its hash, and lists them; it never writes the shipped
// ones. A pack's identity in a room is its HASH (sm_pack_hash: the entries only), so two files with the same values are the
// same pack. A pack received from a host is checked (it must parse, and its hash must be the one the room's host named)
// before it is kept, in a cache folder under its hash; it can be kept into the user's folder from there.
//
// Headless, no game data. Not sim code.
#pragma once
#include <stddef.h>

#include "sm_pack.h"

#define PACKLIB_ID 64
#define PACKLIB_PATH 1024

typedef struct PackEntry {
    char id[PACKLIB_ID];       // the file's name without ".toml": what a command line or a list names it by
    char path[PACKLIB_PATH];
    char name[64];             // the pack's own name (the id when it has none)
    char game[16];
    char description[160];
    u64 hash;                  // sm_pack_hash
    u32 n;                     // entries
    bool shipped;              // in a read-only folder (never overwritten or deleted)
    bool cached;               // a pack received from a room
} PackEntry;

typedef struct PackLib {
    PackEntry *e;
    u32 n, cap;
} PackLib;

void packlib_free(PackLib *l);
// Scan `dir` for *.toml and add each pack that parses (one that does not is skipped, and `skipped` counts it, if given).
// `shipped` marks the entries read-only, `cached` marks them as received. A hash already listed is not listed twice (the
// first folder scanned wins, so scan the user's folder before the shipped one).
void packlib_scan(PackLib *l, const char *dir, bool shipped, bool cached, u32 *skipped);

const PackEntry *packlib_find_hash(const PackLib *l, u64 hash);
const PackEntry *packlib_find_id(const PackLib *l, const char *id);

// Read a listed pack's file into *out. False with err.
bool packlib_load(const PackEntry *e, SmPack *out, char *err, size_t errlen);

// Write `p` to <dir>/<id>.toml (mkdir -p; a name taken by a different pack gets "-2", "-3"...; the same pack is not rewritten)
// and return the path in path_out (PACKLIB_PATH). `id_hint` may be NULL (derived from the pack's name). False with err.
bool packlib_save(const char *dir, const SmPack *p, const char *id_hint, char *path_out, char *err, size_t errlen);

// A pack received from a host as text: it must parse and hash to `want_hash`; it is then kept in `cache_dir` as <hash>.toml.
// Returns true when the pack is there afterwards (new or already). The parsed pack goes to *out when out is not NULL
// (the caller frees it with sm_pack_free).
bool packlib_cache_received(const char *cache_dir, const u8 *text, size_t len, u64 want_hash, SmPack *out, char *err, size_t errlen);

// A pack's text and back for a transfer: the bytes of the listed file (not re-serialized, so a host sends what it has).
u8 *packlib_read_text(const PackEntry *e, size_t *len);   // malloc'd; NULL on failure

// --- the store: what a machine holds -------------------------------------------------------------------------------------
// The packs on this machine (the library's folders and the cache of packs received from rooms) and the ones loaded for use.
// A match binds a pack by its hash through the store (fsession.h), so a machine that lacks it cannot start the match, and a
// room's host sends it (netplay.h). One store per machine; a test makes one per simulated machine.
typedef struct PackStore PackStore;

// Any folder may be NULL. The cache folder is where packs received from a room are kept (<hash>.toml).
PackStore *packstore_new(const char *user_dir, const char *shipped_dir, const char *cache_dir);
void packstore_free(PackStore *s);
void packstore_rescan(PackStore *s);
const PackLib *packstore_lib(const PackStore *s);   // the listing (user's folder first, then the shipped, then the cache)
const char *packstore_user_dir(const PackStore *s);
// A pack by hash, loaded (kept for the store's life: a bound pack's address stays valid). NULL when this machine lacks it.
const SmPack *packstore_get(PackStore *s, u64 hash);
bool packstore_has(PackStore *s, u64 hash);
// A pack received from a room: parsed, checked against the hash the room named, kept in the cache folder and listed.
bool packstore_receive(PackStore *s, const u8 *text, size_t len, u64 hash, char *err, size_t errlen);
// The text of a pack this machine holds, for sending it (malloc'd; the file's bytes). NULL when it has none.
u8 *packstore_text(PackStore *s, u64 hash, size_t *len);
