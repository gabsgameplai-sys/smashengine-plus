// brawl_disc.h — read files from an extracted Brawl (RSBE01) game folder.
//
// The engine reads the game from a folder holding sys/ (boot.bin, main.dol, fst.bin) and files/, the
// layout an emulator's game export writes. Export your own copy of the game to a folder with the
// emulator you use. Disc images are not read: an encrypted image is refused with a message saying so.
// Paths inside files/ match case-insensitively, as the game's own names do.
#pragma once
#include "sm_types.h"

#include "brawl_modfs.h"

typedef struct BrawlDisc BrawlDisc;

// Open an extracted game folder (sys/boot.bin + sys/main.dol + files/, either that folder or the one holding
// DATA/). On failure returns NULL and writes err.
BrawlDisc *brawl_disc_open(const char *path, char *err, size_t errlen);
void brawl_disc_close(BrawlDisc *d);
const char *brawl_disc_game_id(const BrawlDisc *d);   // "RSBE01"
const char *brawl_disc_dir(const BrawlDisc *d);       // an extracted game folder's root (holding sys/ and files/); NULL for a disc image
int brawl_disc_revision(const BrawlDisc *d);
// Read a whole file by its path in the data partition's FST ("fighter/FitFox.pac", leading '/'
// optional). Caller frees. NULL if absent.
u8 *brawl_disc_read(BrawlDisc *d, const char *path, u32 *size);
// The main executable (the boot DOL), for importers that read the game's tables from it. Caller
// frees. NULL if unreadable.
u8 *brawl_disc_read_dol(BrawlDisc *d, u32 *size);
// Size of a file, or -1 if absent.
s64 brawl_disc_file_size(BrawlDisc *d, const char *path);
// Iterate the FST: calls fn(path, size, is_dir, user) for every entry in depth-first order.
void brawl_disc_walk(BrawlDisc *d, void (*fn)(const char *path, u32 size, bool is_dir, void *user), void *user);
// List a directory in the installed mod's overlay (e.g. "injects"); 0 without a mod.
u32 brawl_disc_mod_list(BrawlDisc *d, const char *dir, BrawlModEntry *out, u32 max, u32 *total);
// Read a file by a path from the mod card's root (e.g. "REX_/RSBE01.GCT"); NULL without a mod / file.
u8 *brawl_disc_mod_read_root(BrawlDisc *d, const char *path, u32 *size);
// The mod card folder holding the pack's pf/ tree (e.g. "REX_"), or "" when unknown/at the card root.
const char *brawl_disc_mod_pack_dir(BrawlDisc *d);

// A file source: the disc (the user's extracted game folder or image).
typedef struct BrawlFs {
    BrawlDisc *disc;          // NULL: no files
} BrawlFs;

u8 *brawl_fs_read(const BrawlFs *fs, const char *path, u32 *size);
// Whether a file exists (its size, not its bytes, where the source can say).
bool brawl_fs_exists(const BrawlFs *fs, const char *path);
// The boot DOL (caller frees), NULL without one.
u8 *brawl_fs_read_dol(const BrawlFs *fs, u32 *size);
// The file source's identity for import-cache keys: the disc's fingerprint, 0 without a disc.
u64 brawl_fs_source(const BrawlFs *fs);
