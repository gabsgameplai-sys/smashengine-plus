// ult_tex.h — Ultimate's texture containers (.nutexb for models, .bntx for the UI) decoded to straight
// RGBA8 (RmImage), render-side (library ultimaterender). Layer 0 only (cube maps and arrays keep their
// first face); a .nutexb with its mip chain, a .bntx level 0 alone.
//
// .nutexb (claim ult.fmt.nutexb; tier 3: ScanMountGoat/nutexb): the surface data from offset 0, then
// per layer 0x40 bytes of mip sizes, then a 112-byte footer: " XNT", name (0x40), u32 width, height,
// depth, format, unk, mip count, unk, layer count, data size, " XET", u16 version major, minor.
// Formats: 0x0100 R8, 0x0400/0x0405 RGBA8 (unorm/srgb), 0x0450/0x0455 BGRA8, 0x0434 RGBA32F,
// 0x0480/85 BC1, 0x0490/95 BC2, 0x04A0/A5 BC3, 0x0180/85 BC4, 0x0280/85 BC5 (unorm/snorm),
// 0x04D7/D8 BC6H (ufloat/sfloat), 0x04E0/E5 BC7. The data is block-linear (tegra_swizzle.h) with
// the block height tegra_block_height_mip0 derives from the height in blocks.
//
// .bntx (claim ult.fmt.bntx; tier 3: the NX texture container as Switch Toolbox and bntx readers
// describe it): "BNTX", "NX  " at 0x20 (u32 texture count, u64 offset of the BRTI pointer array),
// each BRTI: +0x12 u16 tile mode (0 block-linear), +0x16 u16 mip count, +0x1C u32 format (high
// byte the type: 0x02 R8, 0x0B RGBA8, 0x0C BGRA8, 0x1A..0x1E BC1..5, 0x1F BC6H, 0x20 BC7; low
// byte 1 unorm, 2 snorm, 5 float, 6 srgb), +0x24 width, +0x28 height, +0x34 texture layout (low
// 3 bits: log2 of the block height), +0x58 channel sources (R, G, B, A: 0 zero, 1 one, 2..5 the
// R, G, B, A channels), +0x70 u64 offset of the mip offset array (u64 file offsets).
// sRGB and unorm decode alike: the bytes are shown as stored (no linear light in the model pass).
#pragma once
#include <stdbool.h>

#include "rmodel.h"

typedef struct UltTexInfo { u32 w, h, fmt, layers, mips, levels; char name[64]; } UltTexInfo;   // levels: the ones decoded

// Decode a .nutexb: layer 0 with its mip chain (info->levels levels in out->rgba, RmTexture's layout; fewer than the file's when a
// level's data runs short). err gets the reason on failure.
bool ult_nutexb_decode(const u8 *d, u32 size, RmImage *out, UltTexInfo *info, char *err, size_t errlen);
// An environment cube map (.nutexb: 64 x 64 BC6H, six faces in the +X -X +Y -Y +Z -Z order, mips) as the atlas the
// mesh shaders sample (claim ult.stage.ibl-cube): ULT_IBL_W x ULT_IBL_H RGBA8, mip m's six faces side by side in a row
// band (mip 0 at y = 0, mip 1 at y = 64, mip 2 at 96 ...; face f at x = f * 64, each (64 >> m) square). Colour is
// sqrt(c / range) (HDR over *range, square-root encoded). False with err on a different layout.
enum { ULT_IBL_FACE = 64, ULT_IBL_MIPS = 5, ULT_IBL_W = 6 * 64, ULT_IBL_H = 128 };
bool ult_nutexb_cube_atlas(const u8 *d, u32 size, u8 *atlas, f32 *range, char *err, size_t errlen);
// Decode texture `index` of a .bntx.
bool ult_bntx_decode(const u8 *d, u32 size, u32 index, RmImage *out, UltTexInfo *info, char *err, size_t errlen);
// Texture `index` of a .bntx: its channel sources (R, G, B, A each 0 zero, 1 one, 2..5 the stored R G B A), false when there is no such texture.
bool ult_bntx_channels(const u8 *d, u32 size, u32 index, u8 src[4]);
// Decode a block-linear surface of a DXGI-like format kind (ULT_TF_*), shared by both containers.
enum {
    ULT_TF_R8, ULT_TF_RGBA8, ULT_TF_BGRA8, ULT_TF_RGBA32F, ULT_TF_BC1, ULT_TF_BC2, ULT_TF_BC3, ULT_TF_BC4, ULT_TF_BC4S,
    ULT_TF_BC5, ULT_TF_BC5S, ULT_TF_BC6U, ULT_TF_BC6S, ULT_TF_BC7, ULT_TF_RGB565, ULT_TF_UNKNOWN
};
bool ult_surface_decode(u32 tf, u32 w, u32 h, u32 block_height, const u8 *src, size_t avail, u8 *rgba);
const char *ult_tf_name(u32 tf);
// The UI art (claims ult.art.premultiplied, ult.art.linear) stores linear colour premultiplied by
// alpha in a unorm format: divide the alpha out, then encode sRGB, giving straight sRGB RGBA in place.
void ult_ui_art_to_srgb(RmImage *im);
