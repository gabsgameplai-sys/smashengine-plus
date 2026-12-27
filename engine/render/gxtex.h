// gxtex.h — GameCube/Wii (GX) texture decoding to straight RGBA8, render-side and GPU-free.
// Shared by the Melee importer (HSD TObj images, menu and HUD art) and, later, Brawl's TEX0/TPL.
//
// Formats are GXTexFmt values: I4 0, I8 1, IA4 2, IA8 3, RGB565 4, RGB5A3 5, RGBA8 6, C4 8, C8 9,
// C14X2 10, CMPR 14. Texels are stored in tiles (8x8 for 4-bit formats, 8x4 for 8-bit, 4x4 for
// 16-bit, 4x4 split into AR and GB halves for RGBA8, 8x8 of 2x2 DXT1 blocks for CMPR), rows of
// tiles padded to whole tiles. Palettes (TLUTs) are IA8 0, RGB565 1 or RGB5A3 2, big-endian u16.
// ref: melee src/dolphin/gx/GXTexture.c (GXGetTexBufferSize's tile sizes), the GX format tables.
#pragma once
#include <stdbool.h>
#include <stddef.h>

#include "sm_types.h"

enum {
    GX_TF_I4 = 0, GX_TF_I8 = 1, GX_TF_IA4 = 2, GX_TF_IA8 = 3, GX_TF_RGB565 = 4, GX_TF_RGB5A3 = 5,
    GX_TF_RGBA8 = 6, GX_TF_C4 = 8, GX_TF_C8 = 9, GX_TF_C14X2 = 10, GX_TF_CMPR = 14,
};
enum { GX_TL_IA8 = 0, GX_TL_RGB565 = 1, GX_TL_RGB5A3 = 2 };

// Bytes the level-0 image of a w x h texture takes (whole tiles).
size_t gxtex_size(u32 fmt, u32 w, u32 h);
// Whether the format needs a palette.
static inline bool gxtex_indexed(u32 fmt) { return fmt == GX_TF_C4 || fmt == GX_TF_C8 || fmt == GX_TF_C14X2; }
// Decode the level-0 image at src (at least `avail` bytes) into a new w*h*4 RGBA buffer (caller
// frees). Indexed formats read `tlut` (tlut_n big-endian entries of tlut_fmt; NULL gives grey).
// NULL if the format is unknown or the data is short.
u8 *gxtex_decode(const u8 *src, size_t avail, u32 fmt, u32 w, u32 h, const u8 *tlut, u32 tlut_fmt, u32 tlut_n);
// Level 0 and up to levels - 1 mip levels after it (GX stores them one after another, each max(1, w >> l) x max(1, h >> l) in
// whole tiles): their RGBA one after another (RmTexture's layout), *got the levels decoded (fewer when the data runs short).
u8 *gxtex_decode_chain(const u8 *src, size_t avail, u32 fmt, u32 w, u32 h, const u8 *tlut, u32 tlut_fmt, u32 tlut_n, u32 levels, u32 *got);
