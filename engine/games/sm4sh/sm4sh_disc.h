// sm4sh_disc.h — read files of a Smash 4 install: a Cemu archive (.wua: base game + update + DLC titles,
// sm4sh_wua.h) or a folder of extracted titles (Cemu's mlc01 tree usr/title/0005000{0,e,c}/<low id>,
// folders named "<title id>_v<version>" as in a .wua, or one title folder; each title's id and version
// from its code/app.xml, else its meta/meta.xml). Disc images (.wud/.wux) are not read (their contents are encrypted).
//
// Titles: the base game (00050000-xxxxxxxx), its update (0005000E-) and its DLC (0005000C-), each a
// folder "<title id>_v<version>" with code/, content/, meta/; Smash 4's base title is used (else the first one,
// as Cemu picks it: a tree holding other games opens Smash 4) and the update and DLC whose low title id matches it.
#pragma once
#include "sm_types.h"

typedef struct Sm4shDisc Sm4shDisc;

typedef enum { SM4SH_TITLE_GAME, SM4SH_TITLE_UPDATE, SM4SH_TITLE_DLC, SM4SH_NTITLES } Sm4shTitle;

// Open a .wua or a folder of titles. On failure returns NULL and writes a message to err.
Sm4shDisc *sm4sh_disc_open(const char *path, char *err, size_t errlen);
void sm4sh_disc_close(Sm4shDisc *d);

// The base title's folder name ("0005000010144f00_v16") and its version.
const char *sm4sh_disc_partition(const Sm4shDisc *d);
u32 sm4sh_disc_title_version(const Sm4shDisc *d);
bool sm4sh_disc_is_wua(const Sm4shDisc *d);
// A folder of titles' identity for the import cache (sm_cache.h: a .wua's is its own sm_cache_fingerprint_file): each
// title's id and version, the sampled content of the files read first (code/app.xml, the base game's content/ls and
// dt00/dt01, the update's content/patch/patchlist and resource) and every file's name and size, so it changes when a
// title's files change and stays the same when the folder moves or is copied. 0 for a .wua or with the cache off.
u64 sm4sh_disc_folder_fingerprint(Sm4shDisc *d);
// Titles present (GAME is always there), their title id and version.
bool sm4sh_disc_has_title(const Sm4shDisc *d, Sm4shTitle t);
u64 sm4sh_disc_title_id(const Sm4shDisc *d, Sm4shTitle t);
u32 sm4sh_disc_version(const Sm4shDisc *d, Sm4shTitle t);
// The version the game runs as: the update's if there is one, else the base game's.
u32 sm4sh_disc_effective_version(const Sm4shDisc *d);

// Files of a title (paths "content/...", case-insensitive like Cemu's lookup). The functions
// without a title argument read the base game.
s64 sm4sh_disc_tsize(Sm4shDisc *d, Sm4shTitle t, const char *path);
bool sm4sh_disc_tread(Sm4shDisc *d, Sm4shTitle t, const char *path, u64 off, void *out, u64 n);
u8 *sm4sh_disc_tread_all(Sm4shDisc *d, Sm4shTitle t, const char *path, u64 *size);
void sm4sh_disc_twalk(Sm4shDisc *d, Sm4shTitle t, void (*fn)(const char *path, u64 size, bool is_dir, void *user), void *user);

// Read [off, off+n) of a file into out. False on any error.
bool sm4sh_disc_read(Sm4shDisc *d, const char *path, u64 off, void *out, u64 n);
// Whole file (malloc'd, caller frees), NULL if absent. *size gets its length.
u8 *sm4sh_disc_read_all(Sm4shDisc *d, const char *path, u64 *size);
