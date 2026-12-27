// tegra_swizzle.c — see tegra_swizzle.h.
#include "tegra_swizzle.h"

#include <string.h>

#define GOB_W 64u
#define GOB_H 8u
#define GOB_BYTES (GOB_W * GOB_H)

u32 tegra_block_height_mip0(u32 height_units)
{
    u32 h = height_units + height_units / 2;
    return h >= 128 ? 16 : h >= 64 ? 8 : h >= 32 ? 4 : h >= 16 ? 2 : 1;
}

size_t tegra_swizzled_size(u32 width_units, u32 height_units, u32 bytes_per_unit, u32 block_height)
{
    size_t gobs_w = (width_units * bytes_per_unit + GOB_W - 1) / GOB_W;
    size_t rows = (height_units + GOB_H * block_height - 1) / (GOB_H * block_height);
    return rows * gobs_w * GOB_BYTES * block_height;
}

// Offset of byte x of row y inside its GOB.
static inline u32 gob_offset(u32 x, u32 y)
{
    return (x % 64) / 32 * 256 + (y % 8) / 2 * 64 + (x % 32) / 16 * 32 + (y % 2) * 16 + x % 16;
}

bool tegra_deswizzle(const u8 *src, size_t avail, u32 width_units, u32 height_units, u32 bytes_per_unit,
                     u32 block_height, u8 *dst)
{
    if (!block_height || block_height > 32 || (block_height & (block_height - 1))) return false;
    if (tegra_swizzled_size(width_units, height_units, bytes_per_unit, block_height) > avail) return false;
    u32 row_bytes = width_units * bytes_per_unit;
    u32 gobs_w = (row_bytes + GOB_W - 1) / GOB_W;
    u32 block_bytes = GOB_BYTES * block_height;
    for (u32 y = 0; y < height_units; y++) {
        // the start of this row's block row and the GOB within the block
        u32 base_y = y / (GOB_H * block_height) * gobs_w * block_bytes + (y % (GOB_H * block_height)) / GOB_H * GOB_BYTES;
        u8 *out = dst + (size_t)y * row_bytes;
        // 16-byte runs are contiguous in a GOB: copy them whole
        for (u32 x = 0; x < row_bytes; x += 16) {
            u32 off = base_y + x / GOB_W * block_bytes + gob_offset(x, y);
            u32 n = row_bytes - x < 16 ? row_bytes - x : 16;
            memcpy(out + x, src + off, n);
        }
    }
    return true;
}
