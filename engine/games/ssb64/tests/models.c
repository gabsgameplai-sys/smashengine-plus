// ssb64_models test — the fighter model import (ssb64_model.h) for the 12 kinds (SKIPs without the ROM).
//
//   ssb64_models [ROM]
//
// Claims:
//   - every joint that starts with model part 0 (its DObjDesc has a list) imports a part with draws: nothing
//     the game draws at spawn is missing. Yoshi's head once was: his parts use the two-list form
//     (FTCommonPart.flags 1) but his head's model parts are one-list ones (FTModelPart.flags 0), and the
//     import read every part's list as a two-list pair;
//   - Yoshi's head imports both of its model parts (0, and 1 his motion scripts set).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ssb64_game.h"
#include "ssb64_model.h"
#include "ssb64_rom.h"
#include "sm_imagepath.h"

static int s_fail;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); s_fail++; } } while (0)

int main(int argc, char **argv)
{
    const char *rom = argc > 1 ? argv[1] : SM_IMAGE_SSB64();
    char err[256];
    if (ssb64_rom_open(rom, err, sizeof err)) {
        printf("SKIP: %s\n", err);
        return 0;
    }
    enum { YOSHI = 6, YOSHI_HEAD = 7 };
    for (s32 k = 0; k < 12; k++) {
        SSB64FighterModel *m = malloc(sizeof *m);
        if (!ssb64_fighter_model_load(m, k, 0, err, sizeof err)) {
            CHECK(0, "kind %d: %s", (int)k, err);
            free(m);
            continue;
        }
        for (int j = SSB64_JOINT_COMMON; j < m->skel.njoints && j < SSB64_JOINTS; j++)
            CHECK(m->default_mp[j] != 0 || m->part[j][0][0] >= 0, "kind %d joint %d: model part 0 imported nothing", (int)k, j);
        if (k == YOSHI)
            for (int mp = 0; mp < 2; mp++)
                CHECK(m->part[YOSHI_HEAD][mp][0] >= 0, "Yoshi's head: model part %d imported nothing", mp);
        ssb64_fighter_model_free(m);
        free(m);
    }
    printf("%s (%d failures)\n", s_fail ? "FAIL" : "PASS", s_fail);
    return s_fail ? 1 : 0;
}
