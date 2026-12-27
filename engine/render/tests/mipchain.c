// mipchain — the model textures' mip chains without game data (FRONTEND §3.5 "Mip chains"): the chain's sizes and offsets,
// the box filter, a GX chain decoded level by level from hand-built I8 tiles, the import cache keeping the levels, and the
// GX2 mip level layout of a known surface (AddrLib's rules: power-of-two levels, macro tiling dropping to 1D).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bctex.h"
#include "gxtex.h"
#include "rm_cache.h"
#include "rmodel.h"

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

static void test_sizes(void)
{
    CHECK(rm_max_levels(1024, 1024) == 11, "1024^2 levels %u", rm_max_levels(1024, 1024));
    CHECK(rm_max_levels(1024, 512) == 11, "1024x512 levels %u", rm_max_levels(1024, 512));
    CHECK(rm_max_levels(1, 1) == 1, "1x1 levels");
    CHECK(rm_chain_bytes(4, 2, 3) == (4 * 2 + 2 * 1 + 1 * 1) * 4u, "4x2 chain bytes %zu", rm_chain_bytes(4, 2, 3));
    CHECK(rm_texture_level(8, 8, 2) == (64 + 16) * 4u, "level 2 offset %zu", rm_texture_level(8, 8, 2));
    CHECK(rm_level_dim(5, 1) == 2 && rm_level_dim(5, 3) == 1 && rm_level_dim(1, 4) == 1, "level dims");
}

static void test_box(void)
{
    u8 px[4 * 4 * 4];
    for (int i = 0; i < 16; i++) px[i * 4] = (u8)(i * 16), px[i * 4 + 1] = 0, px[i * 4 + 2] = 255, px[i * 4 + 3] = (u8)(i < 8 ? 0 : 255);
    u8 *c = rm_box_chain(px, 4, 4, 3);
    CHECK(c != NULL, "box chain");
    if (!c) return;
    CHECK(!memcmp(c, px, sizeof px), "level 0 copied");
    const u8 *l1 = c + rm_texture_level(4, 4, 1), *l2 = c + rm_texture_level(4, 4, 2);
    // level 1 texel 0: texels 0, 1, 4, 5 -> red (0 + 16 + 64 + 80) / 4 = 40, alpha 0
    CHECK(l1[0] == 40 && l1[3] == 0, "level 1 texel 0 %u %u", l1[0], l1[3]);
    CHECK(l1[2 * 4 + 3] == 255, "level 1 texel 2 alpha %u", l1[2 * 4 + 3]);
    // level 2: the mean of level 1 (40, 72, 168, 200 -> 120), alpha (0 + 0 + 255 + 255 + 2) / 4 = 128
    CHECK(l2[0] == 120 && l2[3] == 128, "level 2 %u %u", l2[0], l2[3]);
    free(c);
}

// I8: 8x4 texel tiles, a byte each; a level smaller than a tile takes a whole one.
static void test_gx_chain(void)
{
    const size_t s0 = gxtex_size(GX_TF_I8, 8, 8), s1 = gxtex_size(GX_TF_I8, 4, 4), s2 = gxtex_size(GX_TF_I8, 2, 2);
    CHECK(s0 == 64 && s1 == 32 && s2 == 32, "I8 sizes %zu %zu %zu", s0, s1, s2);
    u8 data[64 + 32 + 32];
    memset(data, 0, sizeof data);
    for (int y = 0; y < 8; y++)
        for (int x = 0; x < 8; x++) data[(y / 4) * 32 + (y % 4) * 8 + x] = (u8)(10 + y * 8 + x);
    for (int y = 0; y < 4; y++)
        for (int x = 0; x < 4; x++) data[64 + y * 8 + x] = (u8)(100 + y * 4 + x);
    for (int y = 0; y < 2; y++)
        for (int x = 0; x < 2; x++) data[96 + y * 8 + x] = (u8)(200 + y * 2 + x);
    u32 got = 0;
    u8 *c = gxtex_decode_chain(data, sizeof data, GX_TF_I8, 8, 8, NULL, 0, 0, 3, &got);
    CHECK(c && got == 3, "decoded %u levels", got);
    if (c) {
        CHECK(c[(3 * 8 + 5) * 4] == 10 + 3 * 8 + 5, "level 0 (5, 3)");
        CHECK(c[rm_texture_level(8, 8, 1) + (2 * 4 + 1) * 4] == 100 + 2 * 4 + 1, "level 1 (1, 2)");
        CHECK(c[rm_texture_level(8, 8, 2) + (1 * 2 + 1) * 4] == 203, "level 2 (1, 1)");
        free(c);
    }
    // a short buffer keeps the levels that fit
    c = gxtex_decode_chain(data, 64 + 32, GX_TF_I8, 8, 8, NULL, 0, 0, 3, &got);
    CHECK(c && got == 2, "short: %u levels", got);
    free(c);
}

static void test_cache(void)
{
    RmModel m;
    rm_init(&m);
    u8 *px = malloc(rm_chain_bytes(4, 4, 3));
    for (size_t i = 0; i < rm_chain_bytes(4, 4, 3); i++) px[i] = (u8)i;
    CHECK(rm_add_texture_levels(&m, 7, 4, 4, 3, px) == 0, "add");
    CHECK(rm_bytes(&m) == rm_chain_bytes(4, 4, 3), "bytes %zu", rm_bytes(&m));
    SmWriter w = { 0 };
    rm_model_save(&w, &m);
    SmReader r = { w.buf, w.len, 0, false };
    RmModel back;
    CHECK(rm_model_load(&r, &back), "load");
    CHECK(back.nt == 1 && rm_texture_levels(&back.t[0]) == 3, "levels kept %u", back.nt ? rm_texture_levels(&back.t[0]) : 0);
    CHECK(back.nt == 1 && back.t[0].rgba && !memcmp(back.t[0].rgba, m.t[0].rgba, rm_chain_bytes(4, 4, 3)), "chain kept");
    rm_free(&back);
    rm_free(&m);
    free(w.buf);
}

static void test_gx2(void)
{
    Gx2Surface s;
    memset(&s, 0, sizeof s);
    s.dim = 1, s.width = 256, s.height = 256, s.depth = 1, s.mips = 9, s.format = GX2_FMT_BC1, s.tile_mode = 4;
    s.mip_offset[2] = 0x1000;
    Gx2Surface l;
    u32 off = 99;
    CHECK(gx2_mip_level(&s, 1, &l, &off) && off == 0, "level 1 offset %u", off);
    // 128 texels: 32 BC1 blocks (64 bits): a macro tile wide (32) and tall (16): still 2D, pitch 32
    CHECK(l.width == 128 && l.tile_mode == 4 && l.pitch == 32, "level 1: %u tm %u pitch %u", l.width, l.tile_mode, l.pitch);
    CHECK(gx2_mip_level(&s, 3, &l, &off) && off == 0x1000, "level 3 offset %u", off);
    // 32 texels: 8 blocks, narrower than a macro tile: 1D, pitch aligned to 8
    CHECK(l.width == 32 && l.tile_mode == 2 && l.pitch == 8, "level 3: %u tm %u pitch %u", l.width, l.tile_mode, l.pitch);
    // RGBA8 (32 bits) at 1D: the pitch aligned to max(8, 256 / 32) = 8; a 5-texel-wide level pads to 8
    s.format = GX2_FMT_R8G8B8A8, s.width = 40, s.height = 40, s.tile_mode = 2;
    CHECK(gx2_mip_level(&s, 3, &l, &off) && l.width == 5 && l.pitch == 8 && l.tile_mode == 2, "rgba level 3: %u pitch %u", l.width, l.pitch);
}

int main(void)
{
    test_sizes();
    test_box();
    test_gx_chain();
    test_cache();
    test_gx2();
    if (s_fail) {
        printf("mipchain: %d failures\n", s_fail);
        return 1;
    }
    printf("mipchain: ok\n");
    return 0;
}
