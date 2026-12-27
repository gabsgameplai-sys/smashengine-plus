// brawl_arc.h — Brawl ARC archives (.pac) and Nintendo LZ77/RLE compression (.pcs, compressed
// children). Tier-3 format (BrawlCrate BrawlLib/SSBB/Types/ARC.cs, Wii/Compression/*.cs;
// brawllib_rs src/arc.rs, compression.rs); claims brawl.fmt.arc and brawl.fmt.lz77.
//
// ARC:  0x00 "ARC\0", u16 version 0x0101, u16 child count, 8 bytes 0, name[48] at 0x10.
//       Children follow from 0x40, each a 0x20-byte header
//         s16 type (1 misc/moveset, 2 model, 3 texture, 4 animation, 5 scene, 7 grouped, 8 effect)
//         s16 index, s32 size, u8 group, u8 pad, s16 redirect (-1 = data follows; else the index of
//         the child whose data this entry reuses), 20 bytes 0
//       then `size` bytes of data; the next header starts at the next 0x20 boundary.
// Compression header (4 bytes, little-endian): low byte = type<<4 | param (0x10 LZ77, 0x11 LZ77
// "extended" (LZ11), 0x30 run-length), bytes 1-3 = decompressed size; a size of 0 means a u32
// size follows. A .pcs file is a compressed .pac; children may also be compressed individually.
#pragma once
#include "sm_types.h"

typedef struct BrawlArcChild {
    s16 type, index, redirect;
    u8 group;
    u32 size;            // stored size (compressed size if compressed)
    const u8 *data;      // stored bytes (NULL for a redirect entry); points into BrawlArc.buf
    char tag[5];         // first four bytes of the (decompressed) data when printable ("bres", "ARC"...)
} BrawlArcChild;

typedef struct BrawlArc {
    char name[49];
    u16 nchildren;
    BrawlArcChild *child;
    u8 *buf;             // owned copy (decompressed if the file was compressed)
    u32 size;
    bool was_compressed;
} BrawlArc;

// Parse an ARC from file bytes (copied; decompressed first if compressed). false if it isn't one.
bool brawl_arc_parse(const u8 *file, u32 size, BrawlArc *out);
void brawl_arc_free(BrawlArc *a);

// Whether bytes start with a supported compression header whose output size is plausible.
bool brawl_is_compressed(const u8 *src, u32 size);
// Decompress; returns a malloc'd buffer and its size, or NULL on a bad or unsupported stream.
u8 *brawl_decompress(const u8 *src, u32 size, u32 *out_size);

// A child's bytes, decompressed if it was stored compressed. *owned is set when the result is a
// new buffer the caller must free. Redirect entries resolve to their target.
const u8 *brawl_arc_child_bytes(const BrawlArc *a, u32 i, u32 *size, u8 **owned);
// First child with this type/index (index -1 = any), or -1.
int brawl_arc_find(const BrawlArc *a, int type, int index);
