// brawl_modfs.h — an installed Brawl mod's SD-card image (FAT32, e.g. Project REX's
// data/mods/project_rex/user/Wii/sd.raw). Files are looked up under the pack's pf/ tree
// (case-insensitively) and are read by BrawlDisc as a fallback when the disc lacks them.
#pragma once
#include <stdbool.h>
#include <stddef.h>

#include "sm_types.h"

typedef struct BrawlModFs BrawlModFs;

#define BRAWL_MODFS_NAME_MAX 256
typedef struct BrawlModEntry {
    char name[BRAWL_MODFS_NAME_MAX];
    bool dir;
} BrawlModEntry;

// Open an SD-card image (FAT32 bare or behind an MBR partition table). NULL on any failure.
BrawlModFs *brawl_modfs_open(const char *path, char *err, size_t errlen);
// Open the installed Project REX pack's sd.raw (or $SM_BRAWL_MOD_SD when set). NULL if absent/unusable.
BrawlModFs *brawl_modfs_open_default(void);
void brawl_modfs_close(BrawlModFs *m);

// Look up a file under the pack's pf/ root (e.g. "fighter/waluigi/FitWaluigi.pac"), case-insensitively.
// Its size, or -1 if absent (or a directory).
s64 brawl_modfs_file_size(BrawlModFs *m, const char *path);
// Read a whole file (caller frees). NULL if absent or unreadable.
u8 *brawl_modfs_read(BrawlModFs *m, const char *path, u32 *size);
// Read a whole file by a path from the card's root (e.g. "REX_/RSBE01.GCT", beside the pf/ tree). Caller frees.
u8 *brawl_modfs_read_root(BrawlModFs *m, const char *path, u32 *size);
// The name of the folder holding the pack's pf/ tree (e.g. "REX_"), or "" when pf/ is at the card root.
const char *brawl_modfs_pack_dir(const BrawlModFs *m);
// The image path opened (for diagnostics).
const char *brawl_modfs_path(const BrawlModFs *m);
// List a directory under pf/ ("" for the pf root): copies up to max entries to out and returns how
// many were copied. *total (if not NULL) receives the directory's full entry count.
u32 brawl_modfs_list(BrawlModFs *m, const char *dir, BrawlModEntry *out, u32 max, u32 *total);
