// sm_filepack.h — file packs (.smpack): a folder's files in one file, stored as they are, and the one way the frontend opens a
// file that may be in one (smfile_*).
//
// Why: a shipped bundle is a zip, and Windows Explorer extracts thousands of small files very slowly. A theme whose media is a
// few thousand pictures (WEEB TRASH: its photos and cut-out masks) ships them as one pack instead (tools/ship/ship.py's slim
// step builds it; tools/ship/smpack.py builds or lists one by hand). A developer checkout keeps the loose files, which the
// tools write and read; nothing in the repo is ever a pack.
//
// Format (little-endian; tools/ship/smpack.py writes the same):
//   "SMPACK01"                       8 bytes
//   u32 count, u32 0                 the entries, a reserved word
//   u64 index_bytes                  the index's length, after this header (24 bytes)
//   count entries, sorted bytewise by name:
//     u64 offset                     the file's bytes from the start of the pack
//     u64 size
//     s64 mtime                      the loose file's modification time when packed (seconds): what smfile_stat says, so a cache
//                                    keyed by a file's size and time keys a packed file as it did the loose one it came from
//     u16 name_len, name bytes       relative to the folder the pack stands for, '/' between folders, no "..", no leading '/'
//   the files' bytes, as they were (no compression: pictures already are), each at its offset
//
// Where a pack is (smfile_*): a path's loose file comes first. When there is none, each folder above it in turn (at most
// SMFILE_DEPTH of them) may have a pack beside it named after it: "<theme>/media/img/1.jpg" is entry "img/1.jpg" of
// "<theme>/media.smpack", else entry "1.jpg" of "<theme>/media/img.smpack". So a folder and its pack are interchangeable, the
// loose file wins where both exist (a player's or a tool's new file over a shipped pack), and a checkout without a pack works
// as before. Packs are opened once and kept for the process (smfile_forget drops them).
//
// Threads: every call may come from any thread at once (the pictures are decoded on worker threads). A pack's index is read
// once at open; a file is read with one positional read (pread / ReadFile at an offset), with no shared file position.
// Presentation and loading only: nothing here reaches the sim.
#pragma once
#include <stddef.h>

#include "sm_types.h"

#define SMPACK_MAGIC "SMPACK01"
#define SMPACK_EXT ".smpack"
#define SMFILE_DEPTH 4

typedef struct SmPack SmPack;

// One pack: NULL when it can't be opened or isn't a well-formed pack (a bad header, an index past the end, an entry past the
// end, names out of order or unsafe).
SmPack *smpack_open(const char *path);
void smpack_close(SmPack *p);
s32 smpack_count(const SmPack *p);
const char *smpack_name(const SmPack *p, s32 i);
s32 smpack_find(const SmPack *p, const char *name);   // -1: not in it
void smpack_entry(const SmPack *p, s32 i, u64 *size, s64 *mtime);
// Entry i's bytes (malloc'd, one byte more, a 0 after them; free()), NULL on a read error. *len its size.
u8 *smpack_read(const SmPack *p, s32 i, size_t *len);
// A pack of n files (the tests; ship.py writes its own with smpack.py): names in any order (sorted here), each safe
// (smpack_name_ok), none twice. mtimes may be NULL (0 each). False on a bad name or a write error.
bool smpack_write(const char *path, s32 n, const char *const *names, const u8 *const *data, const size_t *sizes, const s64 *mtimes);
// A name a pack may hold: relative, '/' between parts, no empty part, no "." or "..", no '\\', under 1024 bytes.
bool smpack_name_ok(const char *name);

// The file at `path`, loose or in a pack: its size and time (the loose file's stat, else the entry's). False: neither.
bool smfile_stat(const char *path, u64 *size, s64 *mtime);
bool smfile_exists(const char *path);   // (a regular file or an entry, any size)
// Its bytes (malloc'd, a 0 after them; free()), NULL when it is in neither. *len its size.
u8 *smfile_read(const char *path, size_t *len);
// Whether the file came from a pack: the pack's path into `pack` (may be NULL). False for a loose file or none.
bool smfile_packed(const char *path, char *pack, size_t n);
// Every pack opened so far closed and every remembered absence forgotten (tests; a tool that rebuilt a pack). Not while
// another thread reads.
void smfile_forget(void);
// Counters since the start (or smfile_forget): files read loose, files read from packs, packs opened.
void smfile_counts(u64 *loose, u64 *packed, u64 *packs);
