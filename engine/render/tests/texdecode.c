// texdecode — the Switch texture pieces without game data: the Tegra block-linear deswizzle against a
// swizzle written straight from the layout's formula (tegra_swizzle.h), and hand-built BC7 / BC6H
// blocks whose texels follow from the specification's arithmetic (bc7tex.h; BC1-5 are bctex's test).
// Real textures are checked byte-identical to the community decoders separately (claim ult.fmt.bptc).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bc7tex.h"
#include "tegra_swizzle.h"

static int s_fail;
#define CHECK(c, ...)                                                                                                  \
    do {                                                                                                               \
        if (!(c)) {                                                                                                    \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);                                                                \
            printf(__VA_ARGS__);                                                                                       \
            printf("\n");                                                                                              \
            s_fail++;                                                                                                  \
        }                                                                                                              \
    } while (0)

// The layout as the formula states it, one byte at a time.
static void swizzle_ref(const u8 *lin, u32 wu, u32 hu, u32 bpu, u32 bh, u8 *out)
{
    u32 row = wu * bpu, gobs_w = (row + 63) / 64;
    for (u32 y = 0; y < hu; y++)
        for (u32 x = 0; x < row; x++) {
            u32 block_row = y / (8 * bh), gob_in_block = (y % (8 * bh)) / 8, block_x = x / 64;
            size_t off = (size_t)block_row * gobs_w * 512 * bh + (size_t)block_x * 512 * bh + gob_in_block * 512 +
                         (x % 64) / 32 * 256 + (y % 8) / 2 * 64 + (x % 32) / 16 * 32 + (y % 2) * 16 + x % 16;
            out[off] = lin[(size_t)y * row + x];
        }
}

static void test_tegra(void)
{
    static const u32 kCase[][4] = { { 32, 32, 16, 4 }, { 283, 303, 16, 0 }, { 64, 64, 4, 0 }, { 13, 7, 4, 1 }, { 100, 50, 8, 2 },
                                    { 1, 1, 16, 1 }, { 300, 17, 1, 16 } };
    for (size_t k = 0; k < sizeof kCase / sizeof kCase[0]; k++) {
        u32 wu = kCase[k][0], hu = kCase[k][1], bpu = kCase[k][2], bh = kCase[k][3];
        if (!bh) bh = tegra_block_height_mip0(hu);
        size_t lin = (size_t)wu * hu * bpu, sw = tegra_swizzled_size(wu, hu, bpu, bh);
        u8 *a = malloc(lin), *s = calloc(1, sw), *b = malloc(lin);
        for (size_t i = 0; i < lin; i++) a[i] = (u8)(i * 2654435761u >> 13);
        swizzle_ref(a, wu, hu, bpu, bh, s);
        CHECK(tegra_deswizzle(s, sw, wu, hu, bpu, bh, b), "deswizzle %ux%u", wu, hu);
        CHECK(!memcmp(a, b, lin), "%ux%u x%u bh %u: round trip differs", wu, hu, bpu, bh);
        CHECK(!tegra_deswizzle(s, sw - 1, wu, hu, bpu, bh, b), "short input accepted");
        free(a), free(s), free(b);
    }
    CHECK(tegra_block_height_mip0(256) == 16 && tegra_block_height_mip0(32) == 4 && tegra_block_height_mip0(10) == 1 &&
              tegra_block_height_mip0(12) == 2,
          "block height");
}

typedef struct { u8 b[16]; u32 bit; } Wr;
static void put(Wr *w, u32 v, u32 n)
{
    for (u32 i = 0; i < n; i++, w->bit++)
        if ((v >> i) & 1) w->b[w->bit / 8] |= (u8)(1u << (w->bit % 8));
}

static void test_bc7(void)
{
    // mode 6: endpoint 0 = 0x7F + P-bit 1 = 255 in every channel, endpoint 1 = 0 + P 0 = 0; texel t has
    // index t (texel 0, the anchor, 3 bits: 0): value = (255 (64 - w) + 32) >> 6 with 4-bit weights
    static const u8 kW4[16] = { 0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64 };
    Wr w;
    memset(&w, 0, sizeof w);
    put(&w, 1u << 6, 7);
    for (int c = 0; c < 4; c++) put(&w, 0x7F, 7), put(&w, 0, 7);
    put(&w, 1, 1), put(&w, 0, 1);
    put(&w, 0, 3);
    for (u32 t = 1; t < 16; t++) put(&w, t, 4);
    CHECK(w.bit == 128, "mode 6 block is %u bits", w.bit);
    u8 px[64];
    bc7_block(w.b, px);
    for (u32 t = 0; t < 16; t++) {
        u32 want = (255 * (64u - kW4[t]) + 32) >> 6;
        CHECK(px[t * 4] == want && px[t * 4 + 1] == want && px[t * 4 + 2] == want && px[t * 4 + 3] == want, "mode 6 texel %u: %u, want %u",
              t, px[t * 4], want);
    }
    // an all-zero block has no mode: transparent black
    u8 zero[16] = { 0 };
    bc7_block(zero, px);
    for (int i = 0; i < 64; i++) CHECK(px[i] == 0, "mode-less block byte %d", i);
    // the whole-image path: a 5x3 image over 2x1 blocks keeps only its texels
    u8 two[32];
    memcpy(two, w.b, 16), memcpy(two + 16, w.b, 16);
    u8 img[5 * 3 * 4];
    CHECK(bptc_decode(BPTC_BC7, 5, 3, two, sizeof two, img), "bptc_decode");
    CHECK(img[(2 * 5 + 4) * 4] == (u8)((255 * (64u - kW4[8]) + 32) >> 6), "second block, texel (0, 2)");
    CHECK(!bptc_decode(BPTC_BC7, 8, 8, two, sizeof two, img), "short input accepted");
}

static void test_bc6h(void)
{
    // mode 11 (code 00011): one region, 10-bit endpoints stored whole. Endpoint 0 = 1023 (unquantized to
    // 0xFFFF, finished to half 0x7BFF, above 1: saturates to 255), endpoint 1 = 0; index 15 is endpoint 1.
    Wr w;
    memset(&w, 0, sizeof w);
    put(&w, 0x03, 5);
    for (int c = 0; c < 3; c++) put(&w, 1023, 10);
    for (int c = 0; c < 3; c++) put(&w, 0, 10);
    put(&w, 0, 3);
    for (u32 t = 1; t < 16; t++) put(&w, t, 4);
    CHECK(w.bit == 128, "mode 11 block is %u bits", w.bit);
    u8 px[64];
    bc6h_block(w.b, false, px);
    CHECK(px[0] == 255 && px[1] == 255 && px[2] == 255 && px[3] == 255, "texel 0 (endpoint 0): %u", px[0]);
    CHECK(px[15 * 4] == 0 && px[15 * 4 + 3] == 255, "texel 15 (endpoint 1): %u", px[15 * 4]);
    // weight 34: (0xFFFF * 30 + 32) >> 6 = 30720, finished (x 31/64) to half 0x3A20 = 0.765625: 195
    CHECK(px[8 * 4] == 195, "texel 8: %u", px[8 * 4]);
}

int main(void)
{
    test_tegra();
    test_bc7();
    test_bc6h();
    printf("texdecode: %s\n", s_fail ? "FAILED" : "ok");
    return s_fail ? 1 : 0;
}
