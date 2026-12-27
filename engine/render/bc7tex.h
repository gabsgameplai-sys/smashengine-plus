// bc7tex.h — BC6H and BC7 (BPTC) block decoding to straight RGBA8, render-side and GPU-free. The
// BC1-BC5 decoders are bctex.h's (bc_decode); these are the two block formats Ultimate adds (.nutexb,
// .bntx).
//
// Formats follow the D3D11 BC6H/BC7 specification (tier 3; the mode tables and partition sets as
// bcdec transcribes them, iOrange/bcdec and its Rust port bcdec_rs; claim ult.fmt.bptc):
//   - BC7: 8 modes (the first set bit of the block), 1-3 subsets over 64 partition shapes, 4-8 bit
//     endpoints with optional P-bits, 2-4 bit indices, a rotation and index-selection bit in modes 4/5.
//   - BC6H: 14 modes of half-float RGB, 1 or 2 subsets, delta-coded endpoints, unsigned or signed.
//     Decoded HDR values are clamped to [0, 1] for RGBA8 (alpha 255): our model pass has no HDR, so
//     a bright HDR texel saturates (tier 2 approximation).
// Blocks are 16 bytes and cover 4x4 texels; an image's blocks are stored row by row (already
// deswizzled; see tegra_swizzle.h).
#pragma once
#include <stdbool.h>
#include <stddef.h>

#include "sm_types.h"

enum { BPTC_BC6H_UF16, BPTC_BC6H_SF16, BPTC_BC7 };

// One block into out[4 * 4 * 4] (row-major RGBA8).
void bc7_block(const u8 *blk, u8 *out);
void bc6h_block(const u8 *blk, bool is_signed, u8 *out);
// The same block as float RGB (out[16 * 3], unclamped HDR: environment maps).
void bc6h_block_f(const u8 *blk, bool is_signed, f32 *out);
// A w x h image (ceil(w/4) * ceil(h/4) blocks at src, `avail` bytes) into dst (w * h * 4).
// False if the data is short or the format unknown.
bool bptc_decode(u32 fmt, u32 w, u32 h, const u8 *src, size_t avail, u8 *dst);
