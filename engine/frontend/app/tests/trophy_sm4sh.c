// frontend_trophy_sm4sh — Smash 4's trophy provider (app/trophy_sm4sh.c, sm4sh_figure.h): the MSBT reader on a synthetic
// file (no game data), then, with the image, the registry's count / info and the model import of a few trophies and the stand. SKIPs
// (passes) the image part without game data. The GL part (load / draw) is covered by tools/sm4shtrophyshot.c.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "gamedata.h"
#include "sm4sh_figure.h"
#include "sm4sh_game.h"
#include "trophy.h"
#include "trophy_sm4sh.h"

static int s_fail;
static void check(bool ok, const char *what)
{
    printf("%s: %s\n", ok ? "ok" : "FAIL", what);
    if (!ok) s_fail++;
}

// A big-endian UTF-16 MSBT with labels "MfigI_A" -> "Hello\nWorld" and "Other" -> a string with a tag in it and a non-BMP letter.
static u8 buf[1024];
static u32 top;
static void p32(u32 v) { buf[top++] = (u8)(v >> 24), buf[top++] = (u8)(v >> 16), buf[top++] = (u8)(v >> 8), buf[top++] = (u8)v; }
static void p16(u32 v) { buf[top++] = (u8)(v >> 8), buf[top++] = (u8)v; }
static void pad16(void)
{
    while (top & 15) buf[top++] = 0xAB;
}

static void synthetic(void)
{
    memcpy(buf, "MsgStdBn", 8);
    top = 8;
    p16(0xFEFF), p16(0), p16(0x0103), p16(3), p16(0), p32(0);
    top = 0x20;
    // LBL1: one group, two labels
    u32 lbl = top;
    memcpy(buf + top, "LBL1", 4), top += 4, p32(0), p32(0), p32(0);
    u32 body = top;
    p32(1), p32(2), p32(12);
    buf[top++] = 7, memcpy(buf + top, "MfigI_A", 7), top += 7, p32(0);
    buf[top++] = 5, memcpy(buf + top, "Other", 5), top += 5, p32(1);
    u32 sz = top - body;
    buf[lbl + 4] = (u8)(sz >> 24), buf[lbl + 5] = (u8)(sz >> 16), buf[lbl + 6] = (u8)(sz >> 8), buf[lbl + 7] = (u8)sz;
    pad16();
    // TXT2
    u32 txt = top;
    memcpy(buf + top, "TXT2", 4), top += 4, p32(0), p32(0), p32(0);
    body = top;
    p32(2);
    u32 offs = top;
    p32(0), p32(0);
    u32 s0 = top - body;
    for (const char *c = "Hello\nWorld"; *c; c++) p16((u8)*c);
    p16(0);
    u32 s1 = top - body;
    p16('A'), p16(0x0E), p16(0), p16(3), p16(2), p16(0x1234), p16('B'), p16(0x0F), p16(0), p16(3), p16(0xD83C), p16(0xDF44), p16(0);
    sz = top - body;
    buf[txt + 4] = (u8)(sz >> 24), buf[txt + 5] = (u8)(sz >> 16), buf[txt + 6] = (u8)(sz >> 8), buf[txt + 7] = (u8)sz;
    buf[offs + 3] = (u8)s0, buf[offs + 7] = (u8)s1;
    pad16();
    Sm4shMsbt m;
    check(sm4sh_msbt_parse(buf, top, NULL, &m) && m.n == 2, "MSBT: two labels read");
    const char *a = sm4sh_msbt_find(&m, "MfigI_A"), *o = sm4sh_msbt_find(&m, "Other");
    check(a && !strcmp(a, "Hello\nWorld"), "MSBT: UTF-16 text as UTF-8");
    check(o && !strcmp(o, "AB\xF0\x9F\x8D\x84"), "MSBT: a tag skipped, a surrogate pair joined");
    check(!sm4sh_msbt_find(&m, "Nope"), "MSBT: a missing label");
    sm4sh_msbt_free(&m);
    check(sm4sh_msbt_parse(buf, top, "Mfig", &m) && m.n == 1, "MSBT: the prefix filter");
    sm4sh_msbt_free(&m);
    check(!sm4sh_msbt_parse(buf, 20, NULL, &m), "MSBT: a truncated file is refused");
}

int main(void)
{
    synthetic();
    check(trophy_count(MGAME_SM4SH) == 0, "no provider registered yet: no trophies");
    trophy_sm4sh_register();
    check(trophy_provider(MGAME_SM4SH) != NULL, "the provider registers");
    GameDataPaths paths;
    memset(&paths, 0, sizeof paths);
    u32 games = gamedata_open(&paths, 1u << MGAME_SM4SH);
    if (!(games & (1u << MGAME_SM4SH))) {
        check(trophy_count(MGAME_SM4SH) == 0, "without the image: no trophies, no crash");
        printf("SKIP: no Smash 4 data\n");
        return s_fail ? 1 : 0;
    }
    int n = trophy_count(MGAME_SM4SH);
    check(n >= 700, "the image lists its trophies");
    int mario = trophy_find(MGAME_SM4SH, "Mario");
    check(mario >= 0, "Mario is listed");
    TrophyInfo t;
    check(mario >= 0 && trophy_info(MGAME_SM4SH, mario, &t) && !strcmp(t.name, "Mario") && t.series[0] && strlen(t.desc) > 80 &&
              t.game == MGAME_SM4SH,
          "Mario's name, series and description are read from the game's text");
    bool named = true, described = true;
    for (int i = 0; i < n; i++) {
        named &= trophy_info(MGAME_SM4SH, i, &t) && t.name[0];
        described &= t.desc[0] != 0;
    }
    check(named && described, "every trophy has a name and a description");
    // sorted by name
    TrophyInfo a, b;
    check(trophy_info(MGAME_SM4SH, 0, &a) && trophy_info(MGAME_SM4SH, 1, &b) && strcasecmp(a.name, b.name) <= 0, "the list is in name order");
    // the model import: each trophy's own model (a skeleton for some), its textures, the stand
    char err[256];
    const char *ids[] = { "Mario", "Bayonetta_d", "Samus_v", "Manhole", "stand" };
    for (size_t i = 0; i < sizeof ids / sizeof *ids; i++) {
        Sm4shFighterModel m;
        bool ok = sm4sh_figure_import(sm4sh_loader_fs(), ids[i], &m, err, sizeof err);
        char what[128];
        snprintf(what, sizeof what, "%s imports (%s)", ids[i], ok ? "" : err);
        check(ok, what);
        if (!ok) continue;
        u32 groups[4096];
        snprintf(what, sizeof what, "%s: %u meshes, %u triangles, %u textures (%u failed), %u bones", ids[i], m.nmeshes, m.st.tris,
                 m.st.textures, m.st.tex_fail, m.nbones);
        check(m.nmeshes && m.st.tris > 100 && m.st.tex_fail == 0 && m.ngroups <= 4096 && sm4sh_model_groups(&m, groups) &&
                  m.rest_max.y > m.rest_min.y && (strcmp(ids[i], "Mario") || m.nbones > 1) && (strcmp(ids[i], "stand") || m.nbones == 1),
              what);
        sm4sh_fighter_model_free(&m);
    }
    Sm4shFighterModel m;
    check(!sm4sh_figure_import(sm4sh_loader_fs(), "NoSuchTrophy", &m, err, sizeof err), "an unknown trophy is refused");
    trophy_sm4sh_shutdown();
    return s_fail ? 1 : 0;
}
