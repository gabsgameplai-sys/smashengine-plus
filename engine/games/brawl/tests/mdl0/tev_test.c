// tev_test — brawl_mdl0.c's TEV import on a synthetic MDL0 (one node, one draw, one material and its shader).
//
// 1. Split destinations (claim brawl.model.tev-split-dest): a stage that sends its colour to C1 and its alpha to PREV
//    leaves PREV's colour to the stage before it. REX's Zero, Tails, Knuckles and Brawl's own Samus and Sonic do
//    this; taking the stage as the whole register's writer lost their main texture (grey Zero, white Samus).
// 2. Texture swap tables (claim brawl.model.tev-swap): a stage reading its texture through NW4R's table 1 (RRRA)
//    gets RmStage.tswap RM_SWAP(0, 0, 0, 3); an identity table gives 0 (REX's Master Chief tints mask channels).
//
//   build/brawl_mdl0_tev
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "brawl_mdl0.h"

static u8 s_buf[0x1000];
static int s_fail;

#define CHECK(c, ...)                                   \
    do {                                                \
        if (!(c)) {                                     \
            printf("FAIL %s:%d: ", __FILE__, __LINE__); \
            printf(__VA_ARGS__);                        \
            printf("\n");                               \
            s_fail++;                                   \
        }                                               \
    } while (0)

static void w32(u32 o, u32 v) { s_buf[o] = (u8)(v >> 24), s_buf[o + 1] = (u8)(v >> 16), s_buf[o + 2] = (u8)(v >> 8), s_buf[o + 3] = (u8)v; }

// A one-entry ResDic at `dict` naming `name` (a string at `str`) for the data at `data`.
static void dict1(u32 dict, u32 str, const char *name, u32 data)
{
    w32(dict, 8 + 2 * 16);
    w32(dict + 4, 1);
    w32(dict + 8 + 16 + 8, str - dict);
    w32(dict + 8 + 16 + 12, data - dict);
    strcpy((char *)s_buf + str, name);
}

static u32 s_pc;
static void bp(u32 reg, u32 v)
{
    s_buf[s_pc] = 0x61, s_buf[s_pc + 1] = (u8)reg;
    s_buf[s_pc + 2] = (u8)(v >> 16), s_buf[s_pc + 3] = (u8)(v >> 8), s_buf[s_pc + 4] = (u8)v;
    s_pc += 5;
}

// GX TEV colour/alpha environments (BP 0xC0 + 2s / 0xC1 + 2s).
static u32 cenv(u32 a, u32 b, u32 c, u32 d, u32 dst) { return d | c << 4 | b << 8 | a << 12 | 1u << 19 | dst << 22; }
static u32 aenv(u32 a, u32 b, u32 c, u32 d, u32 dst, u32 tswap) { return tswap << 2 | d << 4 | c << 7 | b << 10 | a << 13 | 1u << 19 | dst << 22; }
enum { CC_CPREV = 0, CC_APREV = 1, CC_TEXC = 8, CC_ZERO = 15, CA_APREV = 0, CA_TEXA = 4, CA_ZERO = 7 };
enum { R_PREV = 0, R_C1 = 2 };

int main(void)
{
    const u32 M = 0x40;   // the MDL0 within the buffer
    memcpy(s_buf + M, "MDL0", 4);
    w32(M + 4, sizeof s_buf - M);
    w32(M + 8, 9);
    w32(M + 0x10, 0x100);   // byte code
    w32(M + 0x14, 0x140);   // nodes
    w32(M + 0x28, 0x180);   // materials
    // node 0 (TopN), its world and inverse matrices identity
    dict1(M + 0x140, M + 0x1C0, "TopN", M + 0x200);
    w32(M + 0x200 + 0xC, 0), w32(M + 0x200 + 0x10, 0);
    for (int r = 0; r < 3; r++) w32(M + 0x200 + 0x70 + 4 * (r * 4 + r), 0x3F800000), w32(M + 0x200 + 0xA0 + 4 * (r * 4 + r), 0x3F800000);
    // DrawOpa: material 0, shape 0, visibility node 0
    dict1(M + 0x100, M + 0x1D0, "DrawOpa", M + 0x2E0);
    s_buf[M + 0x2E0] = 4, s_buf[M + 0x2E0 + 8] = 1;
    // material 0: 2 texgens, 1 channel, 3 TEV stages; channel 0 a white register colour, unlit
    const u32 MAT = M + 0x300;
    dict1(M + 0x180, M + 0x1E0, "Mat", MAT);
    strcpy((char *)s_buf + MAT + 0x418, "Mat");
    w32(MAT + 8, 0x418);
    w32(MAT + 0xC, 0);
    s_buf[MAT + 0x14] = 2, s_buf[MAT + 0x15] = 1, s_buf[MAT + 0x16] = 3;
    w32(MAT + 0x3EC + 4, 0xFFFFFFFF);
    w32(MAT + 0x3EC + 0x10, 0);   // alpha from the register too
    // the shader
    const u32 TEV = M + 0xC00;
    w32(MAT + 0x28, TEV - MAT);
    s_buf[TEV + 0xC] = 3;
    s_pc = TEV + 0x20;
    bp(0xF6, 0x4), bp(0xF7, 0xE);   // swap table 0: identity (RGBA)
    bp(0xF8, 0x0), bp(0xF9, 0xC);   // swap table 1: RRRA
    bp(0xFA, 0x5), bp(0xFB, 0xD);   // swap table 2: GGGA
    bp(0xFC, 0xA), bp(0xFD, 0xE);   // swap table 3: BBBA
    // stage 0: map 0, coord 0; stage 1: map 1, coord 1 (no colour channel: 7)
    bp(0x28, (0 | 0 << 3 | 1 << 6 | 7 << 7) | (1 | 1 << 3 | 1 << 6 | 7 << 7) << 12);
    bp(0x29, 7 << 7 | 7 << 19);
    // s0: PREV = TEX0 (rgb and a)
    bp(0xC0, cenv(CC_ZERO, CC_ZERO, CC_ZERO, CC_TEXC, R_PREV));
    bp(0xC1, aenv(CA_ZERO, CA_ZERO, CA_ZERO, CA_TEXA, R_PREV, 0));
    // s1: C1.rgb = TEX1 through swap table 1; PREV.a = PREV.a (PREV.rgb is still s0's)
    bp(0xC2, cenv(CC_ZERO, CC_ZERO, CC_ZERO, CC_TEXC, R_C1));
    bp(0xC3, aenv(CA_ZERO, CA_ZERO, CA_ZERO, CA_APREV, R_PREV, 1));
    // s2: PREV = PREV (colour) and PREV (alpha)
    bp(0xC4, cenv(CC_ZERO, CC_ZERO, CC_ZERO, CC_CPREV, R_PREV));
    bp(0xC5, aenv(CA_ZERO, CA_ZERO, CA_ZERO, CA_APREV, R_PREV, 0));

    BrawlBres file = { s_buf, sizeof s_buf };
    BrawlMdl md;
    char err[128];
    if (!brawl_mdl_open(&md, &file, s_buf + M, sizeof s_buf - M, err, sizeof err)) {
        printf("FAIL: open: %s\n", err);
        return 1;
    }
    CHECK(md.ndraws == 1, "draws %u", md.ndraws);
    RmModel rm;
    memset(&rm, 0, sizeof rm);
    RmDraw d;
    CHECK(brawl_mdl_material_at(&md, &rm, NULL, 0, 0.0F, &d), "material");
    CHECK(d.nstages == 3, "stages %u", d.nstages);
    if (d.nstages == 3) {
        const RmStage *s = d.stage;
        CHECK(s[0].map == 0 && s[1].map == 1, "maps %d %d", s[0].map, s[1].map);
        CHECK(s[0].cin[3] == RM_IN_TEXC && s[0].ain[3] == RM_IN_TEXA, "s0 d %u %u", s[0].cin[3], s[0].ain[3]);
        // s1's alpha reads PREV's alpha: stage 0's
        CHECK(s[1].ain[3] == RM_IN_STAGEA + 0, "s1 alpha d %u", s[1].ain[3]);
        // s2's colour reads PREV's colour: stage 0's (s1 wrote C1's), its alpha s1's
        CHECK(s[2].cin[3] == RM_IN_STAGEC + 0, "s2 colour d %u (want stage 0's colour, %u)", s[2].cin[3], RM_IN_STAGEC + 0);
        CHECK(s[2].ain[3] == RM_IN_STAGEA + 1, "s2 alpha d %u (want stage 1's alpha, %u)", s[2].ain[3], RM_IN_STAGEA + 1);
        CHECK(s[0].tswap == 0, "s0 swap %02x", s[0].tswap);
        CHECK(s[1].tswap == RM_SWAP(0, 0, 0, 3), "s1 swap %02x (want %02x)", s[1].tswap, RM_SWAP(0, 0, 0, 3));
        CHECK(s[2].tswap == 0, "s2 swap %02x (no texture)", s[2].tswap);
    }
    CHECK(RM_SWAP(0, 1, 2, 3) == 0, "identity swap %02x", RM_SWAP(0, 1, 2, 3));
    brawl_mdl_close(&md);
    rm_free(&rm);
    if (s_fail) return 1;
    printf("ok\n");
    return 0;
}
