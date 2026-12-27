// bctex.c — see bctex.h. Render-side, GPU-free.
#include "bctex.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

// --- BC1..BC5 --------------------------------------------------------------------------------------

u32 bc_block_bytes(u32 fmt)
{
    switch (fmt) {
    case BC_FMT_BC1: case BC_FMT_BC4: case BC_FMT_BC4_SNORM: return 8;
    case BC_FMT_BC2: case BC_FMT_BC3: case BC_FMT_BC5: case BC_FMT_BC5_SNORM: return 16;
    default: return 0;
    }
}

size_t bc_size(u32 fmt, u32 w, u32 h) { return (size_t)((w + 3) / 4) * ((h + 3) / 4) * bc_block_bytes(fmt); }

static void rgb565(u16 c, u8 *o)
{
    u32 r = (c >> 11) & 31, g = (c >> 5) & 63, b = c & 31;
    o[0] = (u8)((r << 3) | (r >> 2));
    o[1] = (u8)((g << 2) | (g >> 4));
    o[2] = (u8)((b << 3) | (b >> 2));
    o[3] = 255;
}

// A BC1 colour block into 16 RGBA texels; `four` forces the 4-colour mode (BC2/BC3).
static void color_block(const u8 *b, u8 out[16][4], bool four)
{
    u16 c0 = (u16)(b[0] | b[1] << 8), c1 = (u16)(b[2] | b[3] << 8);
    u8 pal[4][4];
    rgb565(c0, pal[0]);
    rgb565(c1, pal[1]);
    if (four || c0 > c1) {
        for (int k = 0; k < 3; k++) {
            pal[2][k] = (u8)((2 * pal[0][k] + pal[1][k] + 1) / 3);
            pal[3][k] = (u8)((pal[0][k] + 2 * pal[1][k] + 1) / 3);
        }
        pal[2][3] = pal[3][3] = 255;
    } else {
        for (int k = 0; k < 3; k++) pal[2][k] = (u8)((pal[0][k] + pal[1][k]) / 2);
        pal[2][3] = 255;
        pal[3][0] = pal[3][1] = pal[3][2] = pal[3][3] = 0;
    }
    u32 idx = (u32)b[4] | (u32)b[5] << 8 | (u32)b[6] << 16 | (u32)b[7] << 24;
    for (int i = 0; i < 16; i++) memcpy(out[i], pal[(idx >> (2 * i)) & 3], 4);
}

// An interpolated 8-value channel block (BC3 alpha, BC4, BC5) into 16 values.
static void channel_block(const u8 *b, u8 out[16], bool snorm)
{
    s32 v[8], e0, e1;
    if (snorm) {
        s32 a = (s8)b[0], c = (s8)b[1];
        if (a < -127) a = -127;
        if (c < -127) c = -127;
        e0 = a, e1 = c;
    } else {
        e0 = b[0], e1 = b[1];
    }
    v[0] = e0, v[1] = e1;
    if (e0 > e1) {
        for (int k = 1; k < 7; k++) v[k + 1] = ((7 - k) * e0 + k * e1) / 7;
    } else {
        for (int k = 1; k < 5; k++) v[k + 1] = ((5 - k) * e0 + k * e1) / 5;
        v[6] = snorm ? -127 : 0;
        v[7] = snorm ? 127 : 255;
    }
    u64 idx = 0;
    for (int k = 0; k < 6; k++) idx |= (u64)b[2 + k] << (8 * k);
    for (int i = 0; i < 16; i++) {
        s32 x = v[(idx >> (3 * i)) & 7];
        out[i] = snorm ? (u8)((x + 127) * 255 / 254) : (u8)x;
    }
}

// --- BC3 encoding ---------------------------------------------------------------------------------

static u16 to565(const f32 c[3])
{
    s32 r = (s32)lroundf(fminf(fmaxf(c[0], 0.0F), 255.0F) * 31.0F / 255.0F), g = (s32)lroundf(fminf(fmaxf(c[1], 0.0F), 255.0F) * 63.0F / 255.0F),
        b = (s32)lroundf(fminf(fmaxf(c[2], 0.0F), 255.0F) * 31.0F / 255.0F);
    return (u16)(r << 11 | g << 5 | b);
}

static void from565(u16 v, s32 c[3])
{
    c[0] = (v >> 11 & 31) * 255 / 31, c[1] = (v >> 5 & 63) * 255 / 63, c[2] = (v & 31) * 255 / 31;
}

static void bc3_block(const u8 px[16][4], u8 *out)
{
    // alpha: max, min, 8-value mode
    u8 a0 = 0, a1 = 255;
    for (int i = 0; i < 16; i++) {
        if (px[i][3] > a0) a0 = px[i][3];
        if (px[i][3] < a1) a1 = px[i][3];
    }
    out[0] = a0, out[1] = a1;
    s32 pal[8] = { a0, a1 };
    for (int k = 1; k < 7; k++) pal[k + 1] = ((7 - k) * a0 + k * a1) / 7;
    u64 abits = 0;
    for (int i = 0; i < 16; i++) {
        int best = 0;
        s32 bd = 1 << 30;
        for (int k = 0; k < 8 && a0 != a1; k++) {
            s32 d = abs(pal[k] - px[i][3]);
            if (d < bd) bd = d, best = k;
        }
        abits |= (u64)best << (3 * i);
    }
    for (int k = 0; k < 6; k++) out[2 + k] = (u8)(abits >> (8 * k));
    // colour: the principal axis of the visible texels
    f32 mean[3] = { 0, 0, 0 }, n = 0;
    for (int i = 0; i < 16; i++)
        if (px[i][3]) {
            for (int c = 0; c < 3; c++) mean[c] += px[i][c];
            n += 1.0F;
        }
    u8 *cb = out + 8;
    memset(cb, 0, 8);
    if (n == 0.0F) return;   // all transparent: black (premultiplied art has no colour there)
    for (int c = 0; c < 3; c++) mean[c] /= n;
    f32 cov[6] = { 0 };
    for (int i = 0; i < 16; i++)
        if (px[i][3]) {
            f32 d[3] = { px[i][0] - mean[0], px[i][1] - mean[1], px[i][2] - mean[2] };
            cov[0] += d[0] * d[0], cov[1] += d[0] * d[1], cov[2] += d[0] * d[2];
            cov[3] += d[1] * d[1], cov[4] += d[1] * d[2], cov[5] += d[2] * d[2];
        }
    f32 ax[3] = { 1.0F, 1.0F, 1.0F };
    for (int it = 0; it < 6; it++) {
        f32 v[3] = { cov[0] * ax[0] + cov[1] * ax[1] + cov[2] * ax[2], cov[1] * ax[0] + cov[3] * ax[1] + cov[4] * ax[2],
                     cov[2] * ax[0] + cov[4] * ax[1] + cov[5] * ax[2] };
        f32 l = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
        if (l < 1e-6F) break;
        for (int c = 0; c < 3; c++) ax[c] = v[c] / l;
    }
    f32 lo = 1e9F, hi = -1e9F;
    for (int i = 0; i < 16; i++)
        if (px[i][3]) {
            f32 t = (px[i][0] - mean[0]) * ax[0] + (px[i][1] - mean[1]) * ax[1] + (px[i][2] - mean[2]) * ax[2];
            if (t < lo) lo = t;
            if (t > hi) hi = t;
        }
    f32 e0[3], e1[3];
    for (int c = 0; c < 3; c++) e0[c] = mean[c] + ax[c] * hi, e1[c] = mean[c] + ax[c] * lo;
    u16 c0 = to565(e0), c1 = to565(e1);
    if (c0 < c1) {
        u16 t = c0;
        c0 = c1, c1 = t;
    }
    cb[0] = (u8)c0, cb[1] = (u8)(c0 >> 8), cb[2] = (u8)c1, cb[3] = (u8)(c1 >> 8);
    if (c0 == c1) return;   // indices 0: c0
    s32 p[4][3];
    from565(c0, p[0]);
    from565(c1, p[1]);
    for (int c = 0; c < 3; c++) p[2][c] = (2 * p[0][c] + p[1][c]) / 3, p[3][c] = (p[0][c] + 2 * p[1][c]) / 3;
    u32 bits = 0;
    for (int i = 0; i < 16; i++) {
        int best = 0;
        s32 bd = 1 << 30;
        for (int k = 0; k < 4; k++) {
            s32 d = 0;
            for (int c = 0; c < 3; c++) d += (p[k][c] - px[i][c]) * (p[k][c] - px[i][c]);
            if (d < bd) bd = d, best = k;
        }
        bits |= (u32)best << (2 * i);
    }
    cb[4] = (u8)bits, cb[5] = (u8)(bits >> 8), cb[6] = (u8)(bits >> 16), cb[7] = (u8)(bits >> 24);
}

void bc3_encode(const u8 *rgba, u32 w, u32 h, u8 *out)
{
    u32 bw = (w + 3) / 4, bh = (h + 3) / 4;
    for (u32 by = 0; by < bh; by++)
        for (u32 bx = 0; bx < bw; bx++) {
            u8 px[16][4];
            for (u32 i = 0; i < 16; i++) {
                u32 x = bx * 4 + (i & 3), y = by * 4 + (i >> 2);
                if (x >= w) x = w - 1;
                if (y >= h) y = h - 1;
                memcpy(px[i], rgba + ((size_t)y * w + x) * 4, 4);
            }
            bc3_block((const u8(*)[4])px, out + ((size_t)by * bw + bx) * 16);
        }
}

bool bc_decode(u32 fmt, u32 w, u32 h, const u8 *src, u8 *dst)
{
    u32 bb = bc_block_bytes(fmt);
    if (!bb || !src || !dst) return false;
    u32 bw = (w + 3) / 4, bh = (h + 3) / 4;
    for (u32 by = 0; by < bh; by++)
        for (u32 bx = 0; bx < bw; bx++) {
            const u8 *b = src + ((size_t)by * bw + bx) * bb;
            u8 px[16][4];
            u8 ch[16];
            switch (fmt) {
            case BC_FMT_BC1: color_block(b, px, false); break;
            case BC_FMT_BC2:
                color_block(b + 8, px, true);
                for (int i = 0; i < 16; i++) {
                    u32 a = (b[i / 2] >> (4 * (i & 1))) & 15;
                    px[i][3] = (u8)(a * 17);
                }
                break;
            case BC_FMT_BC3:
                color_block(b + 8, px, true);
                channel_block(b, ch, false);
                for (int i = 0; i < 16; i++) px[i][3] = ch[i];
                break;
            case BC_FMT_BC4: case BC_FMT_BC4_SNORM:
                channel_block(b, ch, fmt == BC_FMT_BC4_SNORM);
                for (int i = 0; i < 16; i++) px[i][0] = ch[i], px[i][1] = 0, px[i][2] = 0, px[i][3] = 255;
                break;
            default:   // BC5
                channel_block(b, ch, fmt == BC_FMT_BC5_SNORM);
                for (int i = 0; i < 16; i++) px[i][0] = ch[i], px[i][2] = 0, px[i][3] = 255;
                channel_block(b + 8, ch, fmt == BC_FMT_BC5_SNORM);
                for (int i = 0; i < 16; i++) px[i][1] = ch[i];
                break;
            }
            for (u32 y = 0; y < 4; y++) {
                u32 py = by * 4 + y;
                if (py >= h) break;
                for (u32 x = 0; x < 4; x++) {
                    u32 pxx = bx * 4 + x;
                    if (pxx >= w) break;
                    memcpy(dst + ((size_t)py * w + pxx) * 4, px[y * 4 + x], 4);
                }
            }
        }
    return true;
}

// --- GX2 surfaces ------------------------------------------------------------------------------------

static u32 rd32(const u8 *p) { return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]; }

bool gx2_surface_read(const u8 *p, size_t avail, Gx2Surface *s)
{
    if (!p || avail < GX2_SURFACE_BYTES) return false;
    u32 *f = &s->dim;
    for (int i = 0; i < 16; i++) f[i] = rd32(p + 4 * i);
    for (int i = 0; i < 13; i++) s->mip_offset[i] = rd32(p + 0x40 + 4 * i);
    return s->width && s->height && s->width <= 16384 && s->height <= 16384;
}

u32 gx2_format_bits(u32 fmt)
{
    switch (fmt & 0x3F) {
    case 0x01: case 0x02: return 8;
    case 0x05: case 0x07: case 0x08: case 0x0A: case 0x0B: case 0x0C: return 16;
    case 0x19: case 0x1A: return 32;
    case 0x31: case 0x34: return 64;
    case 0x32: case 0x33: case 0x35: return 128;
    default: return 0;
    }
}

bool gx2_format_is_bc(u32 fmt)
{
    u32 h = fmt & 0x3F;
    return h >= 0x31 && h <= 0x35;
}

const char *gx2_format_name(u32 fmt)
{
    switch (fmt & 0x3F) {
    case 0x01: return "R8";
    case 0x02: return "R4G4";
    case 0x05: return "R16";
    case 0x07: return "R8G8";
    case 0x08: return "R5G6B5";
    case 0x0A: return "R5G5B5A1";
    case 0x0B: return "R4G4B4A4";
    case 0x0C: return "A1B5G5R5";
    case 0x19: return "R10G10B10A2";
    case 0x1A: return "R8G8B8A8";
    case 0x31: return "BC1";
    case 0x32: return "BC2";
    case 0x33: return "BC3";
    case 0x34: return "BC4";
    case 0x35: return "BC5";
    default: return "?";
    }
}

// The R600 address library, as Wii U GX2 configures it: 2 pipes, 4 banks, 256-byte pipe interleave,
// 2048-byte split size (ref: Cemu LatteAddrLib.h constants, LatteAddrLib_Coord.cpp).
enum { AL_BANKS = 4, AL_BANK_BITS = 2, AL_PIPES = 2, AL_PIPE_BITS = 1, AL_INTERLEAVE_BITS = 8, AL_SWAP = 256, AL_ROW = 2048,
       AL_SPLIT = 2048 };

static bool tm_thick(u32 tm) { return tm == 3 || tm == 7 || tm == 11 || tm == 13 || tm == 15; }
static bool tm_bank_swapped(u32 tm) { return tm >= 8 && tm <= 11; }   // 2B
static bool tm_macro(u32 tm) { return tm >= 4 && tm <= 15; }

// ref: _ComputePixelIndexWithinMicroTile (colour surfaces, micro tile type 0)
static u32 pixel_index(u32 x, u32 y, u32 bpp)
{
    u32 b0, b1, b2, b3, b4, b5;
    switch (bpp) {
    case 8: b0 = x & 1, b1 = (x >> 1) & 1, b2 = (x >> 2) & 1, b3 = (y >> 1) & 1, b4 = y & 1, b5 = (y >> 2) & 1; break;
    case 16: b0 = x & 1, b1 = (x >> 1) & 1, b2 = (x >> 2) & 1, b3 = y & 1, b4 = (y >> 1) & 1, b5 = (y >> 2) & 1; break;
    case 64: b0 = x & 1, b1 = y & 1, b2 = (x >> 1) & 1, b3 = (x >> 2) & 1, b4 = (y >> 1) & 1, b5 = (y >> 2) & 1; break;
    case 128: b0 = y & 1, b1 = x & 1, b2 = (x >> 1) & 1, b3 = (x >> 2) & 1, b4 = (y >> 1) & 1, b5 = (y >> 2) & 1; break;
    default: b0 = x & 1, b1 = (x >> 1) & 1, b2 = y & 1, b3 = (x >> 2) & 1, b4 = (y >> 1) & 1, b5 = (y >> 2) & 1; break;
    }
    return b5 << 5 | b4 << 4 | b3 << 3 | b2 << 2 | b1 << 1 | b0;
}

static u32 aspect(u32 tm)
{
    if (tm == 5 || tm == 9) return 2;
    if (tm == 6 || tm == 10) return 4;
    return 1;
}

// ref: ComputeSurfaceBankSwappedWidth (one sample, thin)
static u32 bank_swapped_width(u32 tm, u32 bpp, u32 pitch)
{
    if (!tm_bank_swapped(tm)) return 0;
    u32 ns = tm_thick(tm) ? 4 : 1;
    u32 bytes_per_sample = 8 * bpp, slices_per_tile = 1;
    u32 samples_per_tile = AL_SPLIT / bytes_per_sample;
    if (samples_per_tile && ns / samples_per_tile) slices_per_tile = ns / samples_per_tile;
    u32 bytes_per_tile_slice = ns * bytes_per_sample / slices_per_tile;
    u32 swap_tiles = (AL_SWAP >> 1) / bpp;
    if (swap_tiles < 1) swap_tiles = 1;
    u32 swap_width = swap_tiles * 8 * AL_BANKS;
    u32 height_bytes = ns * aspect(tm) * AL_PIPES * bpp / slices_per_tile;
    u32 swap_max = AL_PIPES * AL_BANKS * AL_ROW / height_bytes;
    u32 swap_min = (1u << AL_INTERLEAVE_BITS) * 8 * AL_BANKS / bytes_per_tile_slice;
    u32 v = swap_max >= swap_width ? (swap_width > swap_min ? swap_width : swap_min) : swap_max;
    while (v >= 2 * pitch) v >>= 1;
    return v;
}

// slice: a layer of an array or cube surface (thin tile modes: the slices one after another, each macro-tiled surface's banks
// rotated by the tile mode's rotation per slice; ref: ComputeSurfaceAddrFromCoordMacroTiled, ComputeSurfaceRotationFromTileMode)
static u32 element_offset(const Gx2Surface *s, u32 x, u32 y, u32 slice)
{
    u32 bpp = gx2_format_bits(s->format), tm = s->tile_mode, pitch = s->pitch ? s->pitch : 1;
    const u32 slice_bytes = s->depth > 1 && !tm_thick(tm) ? s->image_size / s->depth : 0, slice_off = slice * slice_bytes;
    if (tm <= 1) return slice_off + (x + pitch * y) * bpp / 8;   // linear
    u32 thick = tm_thick(tm) ? 4 : 1;
    u32 pix = pixel_index(x, y, bpp);
    if (!tm_macro(tm)) {   // 1D: micro tiles in rows
        u32 tile_bytes = thick * ((bpp * 64 + 7) >> 3);
        return slice_off + tile_bytes * ((x >> 3) + (pitch >> 3) * (y >> 3)) + (bpp * pix >> 3);
    }
    // ref: ComputeSurfaceAddrFromCoordMacroTiled (sample 0, slice 0, one sample)
    u32 elem = (bpp * pix) >> 3;
    u32 pipe = ((y >> 3) ^ (x >> 3)) & 1;
    u32 bank = (y >> 4) & 3;
    bank = ((bank >> 1) | (bank << 1)) ^ (x >> 3);
    bank &= 3;
    u32 swz = ((s->swizzle >> 8) & 1) + AL_PIPES * ((s->swizzle >> 9) & 3);
    u32 bank_pipe = pipe + AL_PIPES * bank;
    const u32 rotation = tm >= 4 && tm <= 11 ? AL_PIPES * ((AL_BANKS >> 1) - 1) : tm >= 12 ? 1 : 0;
    bank_pipe ^= swz + (tm_thick(tm) ? 0 : slice) * rotation;
    bank_pipe %= AL_PIPES * AL_BANKS;
    pipe = bank_pipe % AL_PIPES;
    bank = bank_pipe / AL_PIPES;
    u32 mt_pitch = 8 * AL_BANKS, mt_height = 8 * AL_PIPES;
    if (tm == 5 || tm == 9) mt_pitch >>= 1, mt_height <<= 1;
    if (tm == 6 || tm == 10) mt_pitch >>= 2, mt_height <<= 2;
    u32 mt_bytes = (thick * bpp * mt_height * mt_pitch + 7) >> 3;
    u32 mx = x / mt_pitch, my = y / mt_height;
    u32 mt_off = (mx + pitch / mt_pitch * my) * mt_bytes + slice_off;
    if (tm_bank_swapped(tm)) {
        static const u32 kSwapOrder[4] = { 0, 1, 3, 2 };
        u32 w = bank_swapped_width(tm, bpp, pitch);
        if (w) bank ^= kSwapOrder[(mt_pitch * mx / w) & (AL_BANKS - 1)];
    }
    u32 nswz = AL_BANK_BITS + AL_PIPE_BITS;
    u32 mso = (mt_off >> nswz) + elem;
    u32 lo_mask = (1u << AL_INTERLEAVE_BITS) - 1;
    u32 fin = ((mso & ~lo_mask) << nswz) | (mso & lo_mask);
    return fin | pipe << AL_INTERLEAVE_BITS | bank << (AL_PIPE_BITS + AL_INTERLEAVE_BITS);
}

static u32 next_pow2(u32 v)
{
    u32 p = 1;
    while (p < v && p < 0x80000000u) p <<= 1;
    return p;
}

static u32 align_up(u32 v, u32 a) { return a ? (v + a - 1) / a * a : v; }

bool gx2_mip_level(const Gx2Surface *s, u32 level, Gx2Surface *out, u32 *offset)
{
    const u32 bpp = gx2_format_bits(s->format);
    if (!bpp || !level || level >= 14 || s->aa || (s->dim != 1 && s->dim != 0) || tm_thick(s->tile_mode) || s->tile_mode > 11) return false;
    const bool bc = gx2_format_is_bc(s->format);
    const u32 w = s->width >> level ? s->width >> level : 1, h = s->height >> level ? s->height >> level : 1;
    // the level's padded size in elements (ComputeMipLevelDimensions: a power of two in texels, then blocks for BC)
    const u32 tw = next_pow2(w), th = next_pow2(h);
    u32 ew = bc ? (tw + 3) / 4 : tw, eh = bc ? (th + 3) / 4 : th;
    ew = ew ? ew : 1, eh = eh ? eh : 1;
    u32 tm = s->tile_mode;
    if (tm >= 8 && tm <= 11) tm -= 4;   // levels past 0: the bank-swapped modes as plain (ConvertTileModeToNonBankSwappedMode)
    if (tm == 0) tm = 1;
    if (tm >= 4) {   // macro tiled while the level is at least a macro tile (8 x banks / aspect wide, 8 x pipes x aspect tall)
        const u32 asp = aspect(tm), mtb = bpp * 64 / 8, waf = mtb >= (1u << AL_INTERLEAVE_BITS) ? 1 : (1u << AL_INTERLEAVE_BITS) / mtb;
        if (next_pow2(ew) < waf * (8 * AL_BANKS / asp) || next_pow2(eh) < 8 * AL_PIPES * asp) tm = 2;
    }
    u32 pitch;
    if (tm >= 4) {
        const u32 asp = aspect(tm), mw = 8 * AL_BANKS / asp;
        const u32 f = (1u << AL_INTERLEAVE_BITS) / bpp / 8;
        const u32 pa = mw > mw * f ? mw : mw * f;
        pitch = align_up(next_pow2(ew), pa);
    } else if (tm >= 2) {
        const u32 pa = (1u << AL_INTERLEAVE_BITS) / bpp > 8 ? (1u << AL_INTERLEAVE_BITS) / bpp : 8;
        pitch = align_up(next_pow2(ew), pa);
    } else {
        const u32 pa = 8 * (1u << AL_INTERLEAVE_BITS) / bpp > 64 ? 8 * (1u << AL_INTERLEAVE_BITS) / bpp : 64;
        pitch = align_up(next_pow2(ew), pa);
    }
    *out = *s;
    out->width = w, out->height = h, out->mips = 1, out->tile_mode = tm, out->pitch = pitch;
    *offset = level == 1 ? 0 : s->mip_offset[level - 1];
    return true;
}

u32 gx2_element_offset(const Gx2Surface *s, u32 x, u32 y) { return element_offset(s, x, y, 0); }

static u8 *untile(const Gx2Surface *s, const u8 *image, size_t n, size_t *out_size, u32 slice)
{
    u32 bpp = gx2_format_bits(s->format);
    if (!bpp || s->tile_mode > 15 || !image) return NULL;
    bool bc = gx2_format_is_bc(s->format);
    u32 ew = bc ? (s->width + 3) / 4 : s->width, eh = bc ? (s->height + 3) / 4 : s->height;
    u32 eb = bpp / 8;
    if (!s->pitch || s->pitch < ew) return NULL;
    size_t sz = (size_t)ew * eh * eb;
    u8 *out = malloc(sz ? sz : 1);
    for (u32 y = 0; y < eh; y++)
        for (u32 x = 0; x < ew; x++) {
            u32 o = element_offset(s, x, y, slice);
            if ((size_t)o + eb > n) {
                free(out);
                return NULL;
            }
            memcpy(out + ((size_t)y * ew + x) * eb, image + o, eb);
        }
    if (out_size) *out_size = sz;
    return out;
}

static u8 x5(u32 v) { return (u8)((v << 3) | (v >> 2)); }

u8 *gx2_untile(const Gx2Surface *s, const u8 *image, size_t n, size_t *out_size) { return untile(s, image, n, out_size, 0); }

u8 *gx2_decode_rgba(const Gx2Surface *s, const u8 *image, size_t n) { return gx2_decode_rgba_slice(s, image, n, 0); }

u8 *gx2_decode_rgba_slice(const Gx2Surface *s, const u8 *image, size_t n, u32 slice)
{
    size_t lin_n;
    u8 *lin = untile(s, image, n, &lin_n, slice);
    if (!lin) return NULL;
    u32 w = s->width, h = s->height;
    u8 *out = malloc((size_t)w * h * 4);
    u32 hw = s->format & 0x3F;
    bool ok = true;
    if (gx2_format_is_bc(s->format)) {
        bool sn = (s->format & 0x200) != 0;
        u32 f = hw == 0x31 ? BC_FMT_BC1 : hw == 0x32 ? BC_FMT_BC2 : hw == 0x33 ? BC_FMT_BC3
                : hw == 0x34 ? (sn ? BC_FMT_BC4_SNORM : BC_FMT_BC4) : (sn ? BC_FMT_BC5_SNORM : BC_FMT_BC5);
        ok = bc_decode(f, w, h, lin, out);
    } else {
        // Texel data is little-endian (the GPU's view; ref: Cemu LatteTextureLoader.h decoders).
        for (size_t i = 0; i < (size_t)w * h; i++) {
            u8 *o = out + i * 4;
            const u8 *p = lin + i * (gx2_format_bits(s->format) / 8);
            u32 v16 = (u32)p[0] | (u32)(gx2_format_bits(s->format) >= 16 ? p[1] : 0) << 8;
            switch (hw) {
            case 0x01: o[0] = o[1] = o[2] = p[0], o[3] = 255; break;
            case 0x02: o[0] = o[1] = o[2] = (u8)((p[0] & 15) * 17), o[3] = (u8)((p[0] >> 4) * 17); break;
            case 0x07: o[0] = o[1] = o[2] = p[0], o[3] = p[1]; break;   // luminance-alpha as UI art uses it
            case 0x08: o[0] = x5(v16 & 31), o[1] = (u8)(((v16 >> 5) & 63) << 2 | ((v16 >> 5) & 63) >> 4), o[2] = x5(v16 >> 11), o[3] = 255; break;
            case 0x0A: o[0] = x5(v16 & 31), o[1] = x5((v16 >> 5) & 31), o[2] = x5((v16 >> 10) & 31), o[3] = (v16 >> 15) ? 255 : 0; break;
            case 0x0B: o[0] = (u8)((v16 & 15) * 17), o[1] = (u8)(((v16 >> 4) & 15) * 17), o[2] = (u8)(((v16 >> 8) & 15) * 17), o[3] = (u8)((v16 >> 12) * 17); break;
            case 0x0C: o[0] = x5((v16 >> 11) & 31), o[1] = x5((v16 >> 6) & 31), o[2] = x5((v16 >> 1) & 31), o[3] = (v16 & 1) ? 255 : 0; break;
            case 0x1A: memcpy(o, p, 4); break;
            case 0x19: {
                u32 v = (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24;
                o[0] = (u8)((v & 1023) >> 2), o[1] = (u8)(((v >> 10) & 1023) >> 2), o[2] = (u8)(((v >> 20) & 1023) >> 2), o[3] = (u8)((v >> 30) * 85);
                break;
            }
            default: ok = false; break;
            }
            if (!ok) break;
        }
    }
    free(lin);
    if (!ok) {
        free(out);
        return NULL;
    }
    return out;
}
