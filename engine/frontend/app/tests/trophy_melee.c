// app_trophy_melee — the trophy registry (trophy.h) and Melee's provider (trophy_melee.c): the registry with a stand-in
// provider (no game data), then the real one on a disc: its count, its info (the text decoded), its lookup by id, and a
// clean skip (a count of 0, no info) while no disc is open. The provider's load and draw need a GL context, so the
// screenshots do those (`smashengine --trophy melee:ID --screenshot`); the model import itself is melee_trophy's test.
//
//   app_trophy_melee [--iso melee.iso]
// SKIPs the disc part (passes) without the disc.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "melee_game.h"
#include "sm_imagepath.h"
#include "trophy.h"
#include "trophy_providers.h"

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

static int fake_count(void *ctx) { return *(int *)ctx; }
static bool fake_info(void *ctx, int i, TrophyInfo *out)
{
    (void)ctx;
    snprintf(out->id, sizeof out->id, "Fake%d", i);
    snprintf(out->name, sizeof out->name, "Fake %d", i);
    return true;
}

int main(int argc, char **argv)
{
    const char *iso = SM_IMAGE_MELEE();
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--iso") && i + 1 < argc) iso = argv[++i];

    // the registry: nothing registered, then a provider for Brawl's slot, then a second one replacing it
    CHECK(trophy_provider(MGAME_BRAWL) == NULL && trophy_count(MGAME_BRAWL) == 0, "an unregistered game has no trophies");
    TrophyInfo t;
    CHECK(!trophy_info(MGAME_BRAWL, 0, &t) && trophy_find(MGAME_BRAWL, "Fake0") == -1, "no info without a provider");
    CHECK(trophy_count(-1) == 0 && trophy_count(MGAME_COUNT) == 0, "out-of-range games");
    int n3 = 3, n5 = 5;
    TrophyProvider fake = { MGAME_BRAWL, &n3, fake_count, fake_info, NULL, NULL, NULL };
    trophy_register(&fake);
    CHECK(trophy_count(MGAME_BRAWL) == 3, "stand-in count");
    CHECK(trophy_info(MGAME_BRAWL, 2, &t) && !strcmp(t.id, "Fake2") && t.game == MGAME_BRAWL, "stand-in info");
    CHECK(!trophy_info(MGAME_BRAWL, 3, &t) && !trophy_info(MGAME_BRAWL, -1, &t), "info out of range");
    CHECK(trophy_find(MGAME_BRAWL, "Fake1") == 1 && trophy_find(MGAME_BRAWL, "Nope") == -1, "find");
    fake.ctx = &n5;
    trophy_register(&fake);
    CHECK(trophy_count(MGAME_BRAWL) == 5, "a second provider replaces the first");

    // Melee's provider: no disc open yet
    trophy_melee_register();
    CHECK(trophy_provider(MGAME_MELEE) != NULL, "Melee's provider registered");
    CHECK(trophy_count(MGAME_MELEE) == 0 && !trophy_info(MGAME_MELEE, 0, &t), "no disc: a clean skip");
    char err[256];
    if (melee_open(iso, err, sizeof err)) {
        printf("SKIP the disc part: %s\n", err);
        return s_fail ? 1 : 0;
    }
    CHECK(trophy_count(MGAME_MELEE) == 293, "Melee's trophy count %d", trophy_count(MGAME_MELEE));
    CHECK(trophy_info(MGAME_MELEE, 3, &t) && !strcmp(t.id, "TyDonkey") && !strcmp(t.name, "Donkey Kong") && t.game == MGAME_MELEE,
          "trophy 3: '%s' '%s'", t.id, t.name);
    CHECK(strlen(t.desc) > 80 && !strstr(t.desc, "<"), "trophy 3's description '%s'", t.desc);
    CHECK(trophy_find(MGAME_MELEE, "TyMario") == 0 && trophy_find(MGAME_MELEE, "TyGmCube") == 292 && trophy_find(MGAME_MELEE, "TyNope") == -1,
          "find by id");
    // the non-ASCII glyphs of the game's text come out as UTF-8
    int pk = trophy_find(MGAME_MELEE, "TyCerebi");
    CHECK(pk > 0 && trophy_info(MGAME_MELEE, pk, &t) && strstr(t.series, "Pok\xC3\xA9mon"), "Pokemon with its accent: '%s'", t.series);
    printf("app_trophy_melee: %s\n", s_fail ? "FAILED" : "ok");
    return s_fail ? 1 : 0;
}
