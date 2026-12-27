// tegra_swizzle.h — the Tegra X1 (Switch) GPU's block-linear texture layout, render-side and GPU-free:
// turns a swizzled surface into rows (linear, row-major), for Ultimate's .nutexb and .bntx textures.
//
// Layout (tier 3: the Tegra X1 TRM's block-linear description as ScanMountGoat/tegra_swizzle
// implements it; claim ult.fmt.tegra-swizzle): memory is a grid of GOBs, each 64 bytes wide and
// 8 rows tall (512 bytes). Inside a GOB, byte (x, y) sits at
//   (x % 64) / 32 * 256 + (y % 8) / 2 * 64 + (x % 32) / 16 * 32 + (y % 2) * 16 + x % 16.
// GOBs stack `block_height` tall (1, 2, 4, 8, 16) into a block; blocks run left to right, then
// down, a row of blocks being ceil(row bytes / 64) blocks wide. "x" counts bytes of the unit
// being laid out: a texel for plain formats, a 4x4 block for BCn (bytes_per_unit 8 or 16).
#pragma once
#include <stdbool.h>
#include <stddef.h>

#include "sm_types.h"

// The block height (in GOBs) a surface of `height_units` rows gets when its format doesn't store
// one (nutexb): the smallest that covers 1.5 times the height, capped at 16.
u32 tegra_block_height_mip0(u32 height_units);
// Bytes the swizzled level takes (whole blocks).
size_t tegra_swizzled_size(u32 width_units, u32 height_units, u32 bytes_per_unit, u32 block_height);
// Deswizzle one level: src (at least `avail` bytes) -> dst (width_units * height_units *
// bytes_per_unit, rows packed). False if src is too short or the block height isn't a power of
// two up to 32.
bool tegra_deswizzle(const u8 *src, size_t avail, u32 width_units, u32 height_units, u32 bytes_per_unit,
                     u32 block_height, u8 *dst);
