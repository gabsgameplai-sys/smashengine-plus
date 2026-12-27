// sm4sh_wua.h — read Cemu's Wii U archive (.wua, ZArchive): already decrypted titles, zstd-compressed.
//
// Layout (ref: Cemu dependencies/ZArchive include/zarchive/zarchivecommon.h, src/zarchivereader.cpp;
// claim sm4sh.fmt.wua). Every integer is big-endian.
//   footer   the last 0x90 bytes: six {u64 offset, u64 size} sections (compressed data, offset
//            records, names, file tree, meta directory, meta data), u8 hash[32], u64 total size
//            (= the file size), u32 version 0x61BF3A01, u32 magic 0x169F52D6.
//   data     the concatenated file contents cut into 64 KiB blocks, each zstd-compressed on its
//            own (stored raw when the compressed size would be 64 KiB).
//   records  one per 16 blocks: {u64 offset of the first block in the data section, u16 size-1
//            of each of the 16 blocks}.
//   tree     16-byte nodes; node 0 is the root directory. {u32 name offset | 0x80000000 if a
//            file, then file: u32 offset low, u32 size low, u32 (size high << 16 | offset high);
//            directory: u32 first child node, u32 child count, u32 reserved}.
//   names    {u8 length (0x80 set: 15-bit length, low 7 bits here, high 8 bits in the next
//            byte)}, then the bytes. Lookups are case-insensitive, as in Cemu.
// A title is a root folder "<16 hex digit title id>_v<decimal version>" (Cemu TitleInfo::
// ParseWuaTitleFolderName) holding code/, content/, meta/.
#pragma once
#include "sm_types.h"

typedef struct Sm4shWua Sm4shWua;

// NULL (and a message in err) if path is not a readable ZArchive.
Sm4shWua *sm4sh_wua_open(const char *path, char *err, size_t errlen);
void sm4sh_wua_close(Sm4shWua *w);
// True if the file ends in a ZArchive footer (cheap; used to pick the image reader).
bool sm4sh_wua_probe(const char *path);

// Node of a path ("0005000010144f00_v16/content/ls"), -1 if absent.
s64 sm4sh_wua_lookup(const Sm4shWua *w, const char *path);
bool sm4sh_wua_is_dir(const Sm4shWua *w, u32 node);
u64 sm4sh_wua_size(const Sm4shWua *w, u32 node);
// Read [off, off+n) of a file node. False on any error or short file.
bool sm4sh_wua_read(Sm4shWua *w, u32 node, u64 off, void *out, u64 n);
// Children of a directory node: count, and the i-th child's node and name (NUL-terminated copy).
u32 sm4sh_wua_count(const Sm4shWua *w, u32 dir);
s64 sm4sh_wua_child(const Sm4shWua *w, u32 dir, u32 i, char *name, size_t namelen);
