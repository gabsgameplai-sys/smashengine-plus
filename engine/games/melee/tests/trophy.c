// melee_trophy — Melee's trophies from the disc (melee_trophy.h): the list, the text, the placement and a model load of
// a sample, with the stand and the lights.
//
//   melee_trophy [--iso melee.iso] [--all]     (--all loads every trophy's model)
// SKIPs (passes) without the disc.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "melee_game.h"
#include "melee_trophy.h"
#include "sm_imagepath.h"

static int s_fail;
#define CHECK(c, ...)                                                                                                  \
    do {                                                                                                               \
        if (!(c)) {                                                                                                    \
            printf("FAIL: ");                                                                                          \
            printf(__VA_ARGS__);                                                                                       \
            printf("\n");                                                                                              \
            s_fail++;                                                                                                  \
        }                                                                                                              \
    } while (0)

int main(int argc, char **argv)
{
    const char *iso = SM_IMAGE_MELEE();
    bool all = false;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--iso") && i + 1 < argc) iso = argv[++i];
        else if (!strcmp(argv[i], "--all")) all = true;
    }
    CHECK(melee_trophy_count() == 0, "a count before any disc is open");
    char err[256];
    if (melee_open(iso, err, sizeof err)) {
        printf("SKIP: %s\n", err);
        return 0;
    }
    s32 n = melee_trophy_count();
    CHECK(n == 293, "trophy count %d", (int)n);
    char stem[48], name[96], series[96], desc[1600];
    CHECK(!melee_trophy_info(n, stem, sizeof stem, name, sizeof name, series, sizeof series, desc, sizeof desc), "info past the end");
    CHECK(!melee_trophy_info(-1, stem, sizeof stem, NULL, 0, NULL, 0, NULL, 0), "info before the start");
    // every trophy has a distinct model file stem, a name, and its own description
    static char stems[300][48];
    for (s32 i = 0; i < n; i++) {
        CHECK(melee_trophy_info(i, stems[i], sizeof stems[i], name, sizeof name, series, sizeof series, desc, sizeof desc), "info %d", (int)i);
        CHECK(!strncmp(stems[i], "Ty", 2), "stem %d '%s'", (int)i, stems[i]);
        CHECK(name[0], "no name for trophy %d (%s)", (int)i, stems[i]);
        CHECK(desc[0], "no description for trophy %d (%s)", (int)i, stems[i]);
        for (s32 j = 0; j < i; j++) CHECK(strcmp(stems[i], stems[j]), "trophies %d and %d share a model", (int)j, (int)i);
        MeleeTrophyParams p;
        CHECK(melee_trophy_params(i, &p) && p.scale > 0.0F && p.stand_scale > 0.0F, "placement of trophy %d", (int)i);
    }
    // the first trophies are Mario's three
    melee_trophy_info(0, stem, sizeof stem, name, sizeof name, series, sizeof series, desc, sizeof desc);
    CHECK(!strcmp(stem, "TyMario") && !strcmp(name, "Mario"), "trophy 0 is '%s' / '%s'", stem, name);
    CHECK(strstr(series, "Donkey Kong") && strstr(series, "1981"), "trophy 0's info lines '%s'", series);
    CHECK(strlen(desc) > 100 && !strchr(desc, '<') && !strstr(desc, "?"), "trophy 0's text '%s'", desc);
    // models: a sample (or every one) loads with parts and sane bounds; the stand and the lights too
    s32 step = all ? 1 : 29;
    s32 loaded = 0;
    for (s32 i = 0; i < n; i += step) {
        MeleeTrophyModel t;
        if (!melee_trophy_model_load(&t, i, err, sizeof err)) {
            CHECK(0, "trophy %d (%s): %s", (int)i, stems[i], err);
            continue;
        }
        loaded++;
        CHECK(t.im.nparts > 0 && t.im.rm.nv > 0, "trophy %d (%s) has no geometry", (int)i, stems[i]);
        CHECK(t.bmax.y > t.bmin.y, "trophy %d (%s) has no height", (int)i, stems[i]);
        melee_trophy_model_free(&t);
    }
    CHECK(loaded > 0, "no trophy loaded");
    MeleeItemModel st;
    CHECK(melee_trophy_stand_load(&st, err, sizeof err), "stand: %s", err);
    CHECK(st.nparts > 0, "the stand has no parts");
    melee_item_model_free(&st);
    MeleeLight lights[8];
    u32 nl = melee_trophy_lights(lights, 8);
    CHECK(nl == 4 && lights[0].type == 0 && lights[1].type == 1, "lights %u", (unsigned)nl);
    printf("melee_trophy: %d trophies, %d models loaded%s\n", (int)n, (int)loaded, s_fail ? " (FAILED)" : "");
    return s_fail ? 1 : 0;
}
