// bctex.h — block-compressed (BC1..BC5, a.k.a. DXT1/3/5, ATI1/2 / RGTC) texture decoding to straight
// RGBA8, and the Wii U GPU's (GX2 / Latte, R600-family) surface tiling, render-side and GPU-free. Shared
// by the Smash 4 importer (NUT textures) and anything else that meets BC data (Ultimate's BNTX adds
// BC6H/BC7 in its own file on top of bc_decode).
//
// Block formats (the D3D10 / Khronos definitions): 4x4 texel blocks, rows of blocks top first, each
// block little-endian. BC1 8 bytes (two RGB565 end points, 2-bit indices; c0 <= c1 selects the
// 3-colour + transparent mode), BC2 16 (explicit 4-bit alpha, then a BC1 colour block in 4-colour
// mode), BC3 16 (an 8-byte interpolated alpha block, then the colour block), BC4 8 (one interpolated
// channel), BC5 16 (two). BC4/BC5 decode as a GPU samples them: BC4 -> (r, 0, 0, 1), BC5 -> (r, g, 0, 1);
// the SNORM variants map -1..1 to 0..255.
//
// GX2 surfaces (ref: Cemu src/Cafe/HW/Latte/LatteAddrLib/LatteAddrLib_Coord.cpp, the R600 AddrLib that
// GX2 uses; src/Cafe/OS/libs/gx2/GX2_Surface.h for the GX2Surface layout): an image's elements (texels,
// or 4x4 blocks of a BC format) are stored linear (tile modes 0, 1), micro-tiled (2, 3: 8x8 element
// tiles) or macro-tiled (4..15: micro tiles spread over 2 pipes x 4 banks, 256-byte pipe interleave,
// the surface's pipe/bank swizzle from GX2Surface.swizzle bits 8..10). A 2D surface's level 0, and its mip
// levels through gx2_mip_level (no slices or AA).
#pragma once
#include <stdbool.h>
#include <stddef.h>

#include "sm_types.h"

enum {
    BC_FMT_BC1 = 1,        // DXT1
    BC_FMT_BC2 = 2,        // DXT3
    BC_FMT_BC3 = 3,        // DXT5
    BC_FMT_BC4 = 4,        // ATI1 / RGTC1, unsigned
    BC_FMT_BC5 = 5,        // ATI2 / RGTC2, unsigned
    BC_FMT_BC4_SNORM = 6,
    BC_FMT_BC5_SNORM = 7,
};

// Bytes of one 4x4 block (0: not a BC1..BC5 format).
u32 bc_block_bytes(u32 fmt);
// Bytes a w x h image takes: ceil(w/4) * ceil(h/4) blocks.
size_t bc_size(u32 fmt, u32 w, u32 h);
// Decode tightly packed blocks (bc_size(fmt, w, h) bytes at src) into dst_rgba (w*h*4, top row first).
// False for a format this file doesn't decode.
bool bc_decode(u32 fmt, u32 w, u32 h, const u8 *src, u8 *dst_rgba);
// Encode RGBA8 (w*h*4) as BC3 (bc_size(BC_FMT_BC3, w, h) bytes at out): per block, colour end points
// along the principal axis of its visible texels (alpha > 0), 4-colour mode; alpha end points the
// block's max and min, 8-value mode. Edge blocks repeat the last row and column. Quick, not optimal:
// for derived UI layers (the select screen's portraits), not for game data.
void bc3_encode(const u8 *rgba, u32 w, u32 h, u8 *out);

// --- GX2 (Wii U) surfaces -----------------------------------------------------------------------------
// GX2SurfaceFormat values (the low 6 bits are the hardware format, 0x400 sRGB, 0x200 signed).
enum {
    GX2_FMT_R8 = 0x001, GX2_FMT_R4G4 = 0x002, GX2_FMT_R8G8 = 0x007, GX2_FMT_R5G6B5 = 0x008,
    GX2_FMT_R5G5B5A1 = 0x00A, GX2_FMT_R4G4B4A4 = 0x00B, GX2_FMT_A1B5G5R5 = 0x00C, GX2_FMT_R10G10B10A2 = 0x019,
    GX2_FMT_R8G8B8A8 = 0x01A, GX2_FMT_BC1 = 0x031, GX2_FMT_BC2 = 0x032, GX2_FMT_BC3 = 0x033, GX2_FMT_BC4 = 0x034,
    GX2_FMT_BC5 = 0x035,
};

typedef struct Gx2Surface {
    u32 dim, width, height, depth, mips, format, aa, use;
    u32 image_size, image_ptr, mip_size, mip_ptr;
    u32 tile_mode, swizzle, alignment, pitch;     // pitch in elements (blocks for BC formats)
    u32 mip_offset[13];                           // [0] level 1's offset from image_ptr, [l - 1] level l's from mip_ptr (l >= 2)
} Gx2Surface;

#define GX2_SURFACE_BYTES 0x74                   // the fields above plus mipOffset[13]
// Read a GX2Surface (big-endian, as GX2 keeps it in memory and in .gtx/.nut files).
bool gx2_surface_read(const u8 *p, size_t avail, Gx2Surface *s);
// Bits per element of a GX2 format (a 4x4 block for BC), 0 if unknown.
u32 gx2_format_bits(u32 fmt);
bool gx2_format_is_bc(u32 fmt);
const char *gx2_format_name(u32 fmt);
// The byte offset of element (x, y) of level 0 (elements = blocks for BC formats).
u32 gx2_element_offset(const Gx2Surface *s, u32 x, u32 y);
// Mip level `level` (>= 1) of a 2D surface as a surface of its own (width, height, tile mode and pitch as AddrLib lays the level
// out: the level's size rounded up to a power of two, a macro-tiled base dropping to 1D tiling once the level is narrower or
// shorter than a macro tile, the tile mode's pitch alignment; ref: Cemu LatteAddrLib.cpp ComputeMipLevelDimensions,
// _ComputeSurfaceMipLevelTileMode, _ComputeSurfaceInfoMacroTiled / MicroTiled / Linear), and the level's byte offset from the
// mip data (mip_ptr): 0 for level 1, mip_offset[level - 1] after it. False for what this doesn't lay out (thick, 3D, AA).
bool gx2_mip_level(const Gx2Surface *s, u32 level, Gx2Surface *out, u32 *offset);
// Level 0 untiled: ceil(w/4) x ceil(h/4) blocks (BC) or w x h texels, tightly packed, into a new buffer
// (caller frees; *out_size its length). NULL if the format or tile mode is unknown or `n` is short.
u8 *gx2_untile(const Gx2Surface *s, const u8 *image, size_t n, size_t *out_size);
// Level 0 as straight RGBA8 (w*h*4, caller frees), NULL if unsupported.
u8 *gx2_decode_rgba(const Gx2Surface *s, const u8 *image, size_t n);
// The same of one slice (a cube's face, an array's layer; thin tile modes), NULL past the surface.
u8 *gx2_decode_rgba_slice(const Gx2Surface *s, const u8 *image, size_t n, u32 slice);
