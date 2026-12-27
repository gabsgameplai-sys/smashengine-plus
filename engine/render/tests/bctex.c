// render_bctex — the BC1..BC5 decoders and the GX2 surface tiling (engine/render/bctex.h), on
// hand-built blocks and surfaces (no game data). Exit 1 on the first failure.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bctex.h"

static int s_fail;
#define CHECK(c, ...)                                                   \
    do {                                                                \
        if (!(c)) {                                                     \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);                 \
            printf(__VA_ARGS__);                                        \
            printf("\n");                                               \
            s_fail = 1;                                                 \
        }                                                               \
    } while (0)

static void px_eq(const u8 *img, u32 w, u32 x, u32 y, u8 r, u8 g, u8 b, u8 a, const char *what)
{
    const u8 *p = img + (y * w + x) * 4;
    CHECK(p[0] == r && p[1] == g && p[2] == b && p[3] == a, "%s (%u,%u) = %u %u %u %u, want %u %u %u %u", what, x, y, p[0], p[1], p[2],
          p[3], r, g, b, a);
}

static void test_bc1(void)
{
    // c0 = red (0xF800) > c1 = blue (0x001F): four colours; texel i's index = i & 3
    u8 blk[8] = { 0x00, 0xF8, 0x1F, 0x00, 0xE4, 0xE4, 0xE4, 0xE4 };   // 0b11100100: 0,1,2,3 per row
    u8 out[16 * 4];
    CHECK(bc_decode(BC_FMT_BC1, 4, 4, blk, out), "bc1 decode");
    px_eq(out, 4, 0, 0, 255, 0, 0, 255, "bc1 c0");
    px_eq(out, 4, 1, 0, 0, 0, 255, 255, "bc1 c1");
    px_eq(out, 4, 2, 0, 170, 0, 85, 255, "bc1 2/3 c0 + 1/3 c1");
    px_eq(out, 4, 3, 3, 85, 0, 170, 255, "bc1 1/3 c0 + 2/3 c1");
    // c0 <= c1: three colours and transparent black
    u8 blk3[8] = { 0x1F, 0x00, 0x00, 0xF8, 0xE4, 0xE4, 0xE4, 0xE4 };
    CHECK(bc_decode(BC_FMT_BC1, 4, 4, blk3, out), "bc1 decode");
    px_eq(out, 4, 2, 1, 127, 0, 127, 255, "bc1 midpoint");
    px_eq(out, 4, 3, 1, 0, 0, 0, 0, "bc1 transparent");
    // a partial image (3x2) clips the block
    u8 small[3 * 2 * 4];
    CHECK(bc_decode(BC_FMT_BC1, 3, 2, blk, small), "bc1 3x2");
    px_eq(small, 3, 2, 1, 170, 0, 85, 255, "bc1 clipped");
    CHECK(bc_size(BC_FMT_BC1, 5, 5) == 4 * 8, "bc_size rounds up to whole blocks");
}

static void test_bc3_bc4_bc5(void)
{
    // alpha end points 255, 0 (8-value mode); index k at texel k (3 bits each)
    u8 blk[16] = { 255, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00 };
    u64 idx = 0;
    for (u32 i = 0; i < 16; i++) idx |= (u64)(i & 7) << (3 * i);
    for (int k = 0; k < 6; k++) blk[2 + k] = (u8)(idx >> (8 * k));
    u8 out[16 * 4];
    CHECK(bc_decode(BC_FMT_BC3, 4, 4, blk, out), "bc3 decode");
    const u8 want[8] = { 255, 0, 218, 182, 145, 109, 72, 36 };
    for (u32 i = 0; i < 8; i++) CHECK(out[i * 4 + 3] == want[i], "bc3 alpha %u = %u, want %u", i, out[i * 4 + 3], want[i]);
    px_eq(out, 4, 0, 0, 255, 255, 255, 255, "bc3 colour (white, 4-colour mode)");
    // 6-value mode: a0 <= a1 adds 0 and 255
    u8 blk6[8] = { 0, 255 };
    for (int k = 0; k < 6; k++) blk6[2 + k] = (u8)(idx >> (8 * k));
    CHECK(bc_decode(BC_FMT_BC4, 4, 4, blk6, out), "bc4 decode");
    const u8 want6[8] = { 0, 255, 51, 102, 153, 204, 0, 255 };
    for (u32 i = 0; i < 8; i++) CHECK(out[i * 4] == want6[i] && out[i * 4 + 1] == 0 && out[i * 4 + 3] == 255, "bc4 %u = %u, want %u", i,
                                      out[i * 4], want6[i]);
    u8 blk5[16];
    memcpy(blk5, blk, 8);
    memcpy(blk5 + 8, blk6, 8);
    CHECK(bc_decode(BC_FMT_BC5, 4, 4, blk5, out), "bc5 decode");
    CHECK(out[2 * 4] == 218 && out[2 * 4 + 1] == 51 && out[2 * 4 + 2] == 0, "bc5 texel 2 = %u %u %u", out[8], out[9], out[10]);
    CHECK(!bc_decode(99, 4, 4, blk, out), "unknown format refused");
}

// Every element of a surface lands on its own element-aligned offset inside the surface, and
// untiling what was tiled through gx2_element_offset gives the image back.
static void test_gx2_bijective(u32 tile_mode, u32 fmt, u32 w, u32 h, u32 swizzle)
{
    Gx2Surface s;
    memset(&s, 0, sizeof s);
    s.dim = 1, s.width = w, s.height = h, s.depth = 1, s.mips = 1, s.format = fmt, s.tile_mode = tile_mode, s.swizzle = swizzle;
    bool bc = gx2_format_is_bc(fmt);
    u32 ew = bc ? (w + 3) / 4 : w, eh = bc ? (h + 3) / 4 : h, eb = gx2_format_bits(fmt) / 8;
    u32 align = tile_mode >= 4 ? 32 : tile_mode >= 2 ? 8 : 1;
    s.pitch = (ew + align - 1) / align * align;
    u32 hh = tile_mode >= 4 ? (eh + 63) / 64 * 64 : (eh + 7) / 8 * 8;   // whole macro tiles (THIN4: 64 rows)
    size_t size = (size_t)s.pitch * hh * eb;
    u8 *seen = calloc(size / eb, 1), *tiled = calloc(size, 1);
    u8 *img = malloc((size_t)ew * eh * eb);
    for (size_t i = 0; i < (size_t)ew * eh * eb; i++) img[i] = (u8)(i * 7 + i / 251);
    for (u32 y = 0; y < eh; y++)
        for (u32 x = 0; x < ew; x++) {
            u32 o = gx2_element_offset(&s, x, y);
            CHECK(o % eb == 0 && (size_t)o + eb <= size, "tm %u fmt %x: (%u,%u) -> %u out of %zu", tile_mode, fmt, x, y, o, size);
            if (o % eb || (size_t)o + eb > size) goto done;
            CHECK(!seen[o / eb], "tm %u fmt %x: (%u,%u) -> %u taken twice", tile_mode, fmt, x, y, o);
            seen[o / eb] = 1;
            memcpy(tiled + o, img + ((size_t)y * ew + x) * eb, eb);
        }
    size_t n;
    u8 *back = gx2_untile(&s, tiled, size, &n);
    CHECK(back && n == (size_t)ew * eh * eb && !memcmp(back, img, n), "tm %u fmt %x: untile(tile(img)) != img", tile_mode, fmt);
    free(back);
done:
    free(seen);
    free(tiled);
    free(img);
}

static void test_gx2(void)
{
    static const u32 kFmt[] = { GX2_FMT_R8, GX2_FMT_R5G6B5, GX2_FMT_R8G8B8A8, GX2_FMT_BC1, GX2_FMT_BC3 };
    static const u32 kTile[] = { 1, 2, 4, 5, 6, 8, 9, 10, 12 };
    for (size_t t = 0; t < sizeof kTile / sizeof *kTile; t++)
        for (size_t f = 0; f < sizeof kFmt / sizeof *kFmt; f++) {
            test_gx2_bijective(kTile[t], kFmt[f], 256, 128, 0);
            test_gx2_bijective(kTile[t], kFmt[f], 512, 256, 0x00030500);   // pipe 1, bank 2
        }
    // Known offsets of a 2D-tiled (mode 4) BC1 surface: within a micro tile the 64-bit order is x bit 0,
    // then y bit 0 (pixel index 1 is (1,0), 2 is (0,1)); the next micro tile along x is the other pipe
    // and the next bank (256 + 512 bytes on); the pipe swizzle bit flips the pipe.
    Gx2Surface s;
    memset(&s, 0, sizeof s);
    s.width = 128, s.height = 128, s.format = GX2_FMT_BC1, s.tile_mode = 4, s.pitch = 32;
    CHECK(gx2_element_offset(&s, 0, 0) == 0, "bc1 (0,0)");
    CHECK(gx2_element_offset(&s, 1, 0) == 8, "bc1 (1,0) = %u", gx2_element_offset(&s, 1, 0));
    CHECK(gx2_element_offset(&s, 0, 1) == 16, "bc1 (0,1) = %u", gx2_element_offset(&s, 0, 1));
    CHECK(gx2_element_offset(&s, 8, 0) == 768, "bc1 (8,0) = %u", gx2_element_offset(&s, 8, 0));
    s.swizzle = 0x100;
    CHECK(gx2_element_offset(&s, 0, 0) == 256, "bc1 pipe-swizzled (0,0) = %u", gx2_element_offset(&s, 0, 0));
    // linear
    s.tile_mode = 1, s.swizzle = 0;
    CHECK(gx2_element_offset(&s, 3, 2) == (2 * 32 + 3) * 8, "linear (3,2)");
}

// BC3 encode -> decode round trip on a smooth premultiplied image with a transparent border.
static void test_bc3_encode(void)
{
    const u32 w = 22, h = 13;   // partial edge blocks
    u8 img[22 * 13 * 4], out[22 * 13 * 4];
    for (u32 y = 0; y < h; y++)
        for (u32 x = 0; x < w; x++) {
            u8 *p = img + (y * w + x) * 4;
            u32 a = x < 2 ? 0 : x * 255 / (w - 1);
            p[0] = (u8)((x * 11) * a / 255), p[1] = (u8)((y * 19) * a / 255), p[2] = (u8)((128 + x * 5) * a / 255), p[3] = (u8)a;
        }
    u8 *blk = malloc(bc_size(BC_FMT_BC3, w, h));
    bc3_encode(img, w, h, blk);
    CHECK(bc_decode(BC_FMT_BC3, w, h, blk, out), "bc3 decode");
    int worst = 0;
    for (u32 i = 0; i < w * h * 4; i++) {
        int d = abs((int)img[i] - (int)out[i]);
        if (d > worst) worst = d;
    }
    // colour varies along two axes within a block (4 colours on one line): ~20 units of error is BC1-grade
    CHECK(worst <= 32, "bc3 round trip: worst channel error %d", worst);
    CHECK(out[3] == 0 && out[0] == 0, "bc3: a transparent texel stays transparent black");
    free(blk);
}

int main(void)
{
    test_bc3_encode();
    test_bc1();
    test_bc3_bc4_bc5();
    test_gx2();
    printf("render_bctex: %s\n", s_fail ? "FAIL" : "ok");
    return s_fail;
}
