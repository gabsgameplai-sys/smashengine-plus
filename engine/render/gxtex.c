// gxtex.c — see gxtex.h. Render-side: no sim code reads this.
#include "gxtex.h"

#include <stdlib.h>
#include <string.h>

static u32 be16(const u8 *p) { return ((u32)p[0] << 8) | p[1]; }

// Tile width/height and bits per texel.
static bool tile_of(u32 fmt, u32 *tw, u32 *th, u32 *bpp)
{
    switch (fmt) {
    case GX_TF_I4: case GX_TF_C4: case GX_TF_CMPR: *tw = 8, *th = 8, *bpp = 4; return true;
    case GX_TF_I8: case GX_TF_IA4: case GX_TF_C8: *tw = 8, *th = 4, *bpp = 8; return true;
    case GX_TF_IA8: case GX_TF_RGB565: case GX_TF_RGB5A3: case GX_TF_C14X2: *tw = 4, *th = 4, *bpp = 16; return true;
    case GX_TF_RGBA8: *tw = 4, *th = 4, *bpp = 32; return true;
    default: return false;
    }
}

size_t gxtex_size(u32 fmt, u32 w, u32 h)
{
    u32 tw, th, bpp;
    if (!tile_of(fmt, &tw, &th, &bpp)) return 0;
    u32 nx = (w + tw - 1) / tw, ny = (h + th - 1) / th;
    return (size_t)nx * ny * tw * th * bpp / 8;
}

static void rgb565(u32 v, u8 *o)
{
    u32 r = (v >> 11) & 31, g = (v >> 5) & 63, b = v & 31;
    o[0] = (u8)((r << 3) | (r >> 2));
    o[1] = (u8)((g << 2) | (g >> 4));
    o[2] = (u8)((b << 3) | (b >> 2));
    o[3] = 255;
}

static void rgb5a3(u32 v, u8 *o)
{
    if (v & 0x8000) {
        u32 r = (v >> 10) & 31, g = (v >> 5) & 31, b = v & 31;
        o[0] = (u8)((r << 3) | (r >> 2));
        o[1] = (u8)((g << 3) | (g >> 2));
        o[2] = (u8)((b << 3) | (b >> 2));
        o[3] = 255;
    } else {
        u32 a = (v >> 12) & 7, r = (v >> 8) & 15, g = (v >> 4) & 15, b = v & 15;
        o[0] = (u8)(r * 17);
        o[1] = (u8)(g * 17);
        o[2] = (u8)(b * 17);
        o[3] = (u8)((a << 5) | (a << 2) | (a >> 1));
    }
}

static void tlut_entry(const u8 *tlut, u32 fmt, u32 n, u32 i, u8 *o)
{
    if (!tlut || i >= n) {
        o[0] = o[1] = o[2] = (u8)(i * 255 / (n ? n : 1)), o[3] = 255;
        return;
    }
    u32 v = be16(tlut + 2 * i);
    if (fmt == GX_TL_RGB565) rgb565(v, o);
    else if (fmt == GX_TL_RGB5A3) rgb5a3(v, o);
    else o[0] = o[1] = o[2] = (u8)(v & 0xFF), o[3] = (u8)(v >> 8);   // IA8: alpha high byte
}

// One CMPR (DXT1-like) 4x4 block into rgba at (x0, y0).
static void cmpr_block(const u8 *b, u8 *rgba, u32 w, u32 h, u32 x0, u32 y0)
{
    u8 pal[4][4];
    u32 c0 = be16(b), c1 = be16(b + 2);
    rgb565(c0, pal[0]);
    rgb565(c1, pal[1]);
    if (c0 > c1) {
        for (int k = 0; k < 3; k++) {
            pal[2][k] = (u8)((2 * pal[0][k] + pal[1][k]) / 3);
            pal[3][k] = (u8)((pal[0][k] + 2 * pal[1][k]) / 3);
        }
        pal[2][3] = pal[3][3] = 255;
    } else {
        for (int k = 0; k < 3; k++) pal[2][k] = (u8)((pal[0][k] + pal[1][k]) / 2), pal[3][k] = 0;
        pal[2][3] = 255;
        pal[3][3] = 0;
    }
    for (u32 y = 0; y < 4; y++) {
        u8 row = b[4 + y];
        for (u32 x = 0; x < 4; x++) {
            u32 idx = (row >> (6 - 2 * x)) & 3, px = x0 + x, py = y0 + y;
            if (px < w && py < h) memcpy(rgba + ((size_t)py * w + px) * 4, pal[idx], 4);
        }
    }
}

u8 *gxtex_decode(const u8 *src, size_t avail, u32 fmt, u32 w, u32 h, const u8 *tlut, u32 tlut_fmt, u32 tlut_n)
{
    u32 tw, th, bpp;
    if (!src || !w || !h || !tile_of(fmt, &tw, &th, &bpp) || gxtex_size(fmt, w, h) > avail) return NULL;
    u8 *out = calloc((size_t)w * h, 4);
    u32 nx = (w + tw - 1) / tw, ny = (h + th - 1) / th;
    const u8 *p = src;
    for (u32 ty = 0; ty < ny; ty++) {
        for (u32 tx = 0; tx < nx; tx++) {
            u32 x0 = tx * tw, y0 = ty * th;
            if (fmt == GX_TF_CMPR) {
                // An 8x8 tile is four 2x2-ordered 4x4 blocks of 8 bytes.
                for (u32 k = 0; k < 4; k++, p += 8) cmpr_block(p, out, w, h, x0 + (k & 1) * 4, y0 + (k >> 1) * 4);
                continue;
            }
            if (fmt == GX_TF_RGBA8) {
                // 32 bytes of AR pairs, then 32 of GB pairs.
                for (u32 i = 0; i < 16; i++) {
                    u32 px = x0 + (i & 3), py = y0 + (i >> 2);
                    if (px >= w || py >= h) continue;
                    u8 *o = out + ((size_t)py * w + px) * 4;
                    o[3] = p[2 * i];
                    o[0] = p[2 * i + 1];
                    o[1] = p[32 + 2 * i];
                    o[2] = p[32 + 2 * i + 1];
                }
                p += 64;
                continue;
            }
            for (u32 i = 0; i < tw * th; i++) {
                u32 px = x0 + i % tw, py = y0 + i / tw;
                u8 c[4];
                switch (fmt) {
                case GX_TF_I4: {
                    u32 v = (p[i / 2] >> ((i & 1) ? 0 : 4)) & 15;
                    c[0] = c[1] = c[2] = c[3] = (u8)(v * 17);
                    break;
                }
                case GX_TF_I8: c[0] = c[1] = c[2] = c[3] = p[i]; break;
                case GX_TF_IA4: {
                    u32 v = p[i];
                    c[0] = c[1] = c[2] = (u8)((v & 15) * 17);
                    c[3] = (u8)((v >> 4) * 17);
                    break;
                }
                case GX_TF_IA8: c[3] = p[2 * i], c[0] = c[1] = c[2] = p[2 * i + 1]; break;
                case GX_TF_RGB565: rgb565(be16(p + 2 * i), c); break;
                case GX_TF_RGB5A3: rgb5a3(be16(p + 2 * i), c); break;
                case GX_TF_C4: tlut_entry(tlut, tlut_fmt, tlut_n, (p[i / 2] >> ((i & 1) ? 0 : 4)) & 15, c); break;
                case GX_TF_C8: tlut_entry(tlut, tlut_fmt, tlut_n, p[i], c); break;
                case GX_TF_C14X2: tlut_entry(tlut, tlut_fmt, tlut_n, be16(p + 2 * i) & 0x3FFF, c); break;
                default: memset(c, 0, 4); break;
                }
                if (px < w && py < h) memcpy(out + ((size_t)py * w + px) * 4, c, 4);
            }
            p += tw * th * bpp / 8;
        }
    }
    return out;
}

u8 *gxtex_decode_chain(const u8 *src, size_t avail, u32 fmt, u32 w, u32 h, const u8 *tlut, u32 tlut_fmt, u32 tlut_n, u32 levels, u32 *got)
{
    *got = 0;
    if (!levels) levels = 1;
    size_t total = 0;
    for (u32 l = 0; l < levels; l++) {
        const u32 lw = w >> l ? w >> l : 1, lh = h >> l ? h >> l : 1;
        total += (size_t)lw * lh * 4;
    }
    u8 *out = malloc(total);
    if (!out) return NULL;
    size_t in = 0, o = 0;
    for (u32 l = 0; l < levels; l++) {
        const u32 lw = w >> l ? w >> l : 1, lh = h >> l ? h >> l : 1;
        const size_t need = gxtex_size(fmt, lw, lh);
        u8 *px = in + need <= avail ? gxtex_decode(src + in, avail - in, fmt, lw, lh, tlut, tlut_fmt, tlut_n) : NULL;
        if (!px) break;
        memcpy(out + o, px, (size_t)lw * lh * 4);
        free(px);
        o += (size_t)lw * lh * 4;
        in += need;
        *got = l + 1;
    }
    if (!*got) {
        free(out);
        return NULL;
    }
    return out;
}
