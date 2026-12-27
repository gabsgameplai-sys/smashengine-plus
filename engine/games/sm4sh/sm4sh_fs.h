// sm4sh_fs.h — the game's resource archive: content/ls + content/dt00, dt01 (claims sm4sh.fmt.ls,
// sm4sh.fmt.rf, sm4sh.fmt.pack-dir). Everything the game loads (fighters, params, stages) lives
// here, not in the disc's own file system.
//
// Format (tier 3: Sammi-Husky Sm4sh-Tools DTLS/Types/LSFile.cs, RFFile.cs, ResourceManager.cs;
// checked against the v16 disc by resolving every entry):
//   ls   little-endian {u16 0x666F, u16 version (2 on Wii U), u32 count}, then count 16-byte
//        entries {u32 crc, u32 dt offset, u32 size, u16 dt index, u16 pad}. crc is CRC-32 (zlib
//        polynomial) of the path with its first 4 bytes bit-inverted (= CRC-32 with initial
//        value 0 instead of ~0).
//   "resource" (ls entry) = the RF file: a 0x80-byte little-endian header {"RF", u16, u32 header
//        length, u32, u32 entries offset, u32 entries length, u32 time, u32 compressed length,
//        u32 decompressed length, u32 strings offset, u32 strings length, u32 entry count},
//        then zlib data that decompresses to what follows the header.
//        entries chunk: {u32 n1, n1*8 bytes}, {u32 n2, n2 bytes}, then 0x18-byte entries
//        {u32 offset in pack, u32 name (bits 0-19 offset, bit 23 back-reference, 24-31
//        extension index), s32 compressed size, s32 size, u32 time, u32 flags (bits 0-7 depth,
//        0x200 directory, 0x400 packed, 0x800 not localized)}; offset 0xBBBBBBBB = unused.
//        strings chunk: {u32 n 0x2000-byte string segments}, strings, then {u32 count, s32
//        string offsets} = the extension table. Names are relative to strings + 4. A
//        back-referenced name is a u16 {len-4 in bits 0-4, back offset (bits 6-7) << 8 | high
//        byte} to a prefix, then the rest of the name at +2.
//        Paths are "data/" + one component per depth level (directories end in '/').
//   A directory (or file) flagged packed starts a pack: ls entry "<path>packed". Files after it
//        live at pack offset + their offset in pack, zlib-compressed when compressed size !=
//        size. Entries not under any pack have no data.
// Update (claim sm4sh.fmt.patch; ref Sm4shExplorer RFManager.cs): when the image has the update
//   title, its content/patch/resource replaces the base resource table and content/patch/patchlist
//   (0x80-byte header, u32 count at 4, then 0x80-byte paths) names what the update ships: packs
//   "<dir>/packed" (the entries under that directory read from the patch folder at their offset in
//   pack) and loose files. Other packs still come from the base ls/dt. An entry flagged 0x4000 is
//   a loose file in content/patch/data/, possibly zlib-compressed. DLC fighters and stages are in
//   the update too: the DLC title holds only placeholder files (buying it unlocks them).
// Localized partitions ("resource(us_en)", data(us_en)/...) are not read: nothing in the sim
// needs them.
#pragma once
#include "sm4sh_disc.h"

typedef struct Sm4shFs Sm4shFs;

// use_update: apply the image's update title if it has one (false reads the base game only).
Sm4shFs *sm4sh_fs_open(Sm4shDisc *disc, bool use_update, char *err, size_t errlen);
void sm4sh_fs_close(Sm4shFs *fs);
// Read a file by its path under data/ ("fighter/fox/motion/body/main.pac"). malloc'd, NULL if
// absent or unreadable. *size gets its length.
u8 *sm4sh_fs_read(Sm4shFs *fs, const char *path, u32 *size);
bool sm4sh_fs_exists(const Sm4shFs *fs, const char *path);
// Every entry of the resource tree (paths under data/, directories end in '/').
void sm4sh_fs_walk(const Sm4shFs *fs, void (*fn)(const char *path, u32 size, u32 flags, void *user), void *user);
// The entries under a path prefix: serialized (u32 size, u32 flags, u16 length, path; little-endian) as
// the host sends them (sm4sh_fs_list), and walked.
u8 *sm4sh_fs_list(const Sm4shFs *fs, const char *prefix, u32 *size);
void sm4sh_fs_walk_prefix(Sm4shFs *fs, const char *prefix, void (*fn)(const char *path, u32 size, u32 flags, void *user), void *user);
// Counts from the last open: entries, those resolved to a pack, ls entries.
void sm4sh_fs_stats(const Sm4shFs *fs, u32 *entries, u32 *in_pack, u32 *ls_entries);

// Whether the update was applied; file entries it supplies; patchlist entries.
bool sm4sh_fs_patched(const Sm4shFs *fs);
void sm4sh_fs_patch_stats(const Sm4shFs *fs, u32 *from_patch, u32 *patchlist);
// Where a path's bytes come from: "ls", "patch-pack", "patch-file", "none" or "absent".
const char *sm4sh_fs_source(const Sm4shFs *fs, const char *path);

// The ls crc of a name (exposed for tools).
u32 sm4sh_ls_crc(const char *name);
