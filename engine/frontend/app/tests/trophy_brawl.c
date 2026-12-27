// app_trophy_brawl — Brawl's trophy provider through the registry (trophy.h): count, info, find, and a clean empty
// answer before the disc is open. No GL (load / draw are checked by the headless renders, brawltrophyshot).
// Skips (77) without the game folder.
#include <stdio.h>
#include <string.h>

#include "brawl_game.h"
#include "sm_imagepath.h"
#include "trophy.h"
#include "trophy_brawl.h"

static int fails;
#define CHECK(c, ...)                                  \
    do {                                               \
        if (!(c)) {                                    \
            fprintf(stderr, "FAIL line %d: ", __LINE__); \
            fprintf(stderr, __VA_ARGS__);              \
            fputc('\n', stderr);                       \
            fails++;                                   \
        }                                              \
    } while (0)

int main(void)
{
    trophy_brawl_register();
    const TrophyProvider *p = trophy_provider(MGAME_BRAWL);
    CHECK(p && p->count && p->info && p->load && p->draw, "provider registered");
    CHECK(trophy_count(MGAME_BRAWL) == 0, "no trophies before the disc is open");
    TrophyInfo t;
    CHECK(!trophy_info(MGAME_BRAWL, 0, &t), "no info without a disc");
    CHECK(p && !p->load(p->ctx, 0), "no load without a disc");
    char err[256];
    if (brawl_open(SM_IMAGE_BRAWL(), err, sizeof err)) {
        printf("SKIP (after the empty checks): no Brawl game folder (%s)\n", err);
        return fails ? 1 : 77;
    }
    CHECK(trophy_count(MGAME_BRAWL) == 544, "count %d", trophy_count(MGAME_BRAWL));
    CHECK(trophy_info(MGAME_BRAWL, 3, &t) && !strcmp(t.id, "Taruconga") && !strcmp(t.name, "Konga Beat") && t.game == MGAME_BRAWL && t.desc[0], "info 3: %s / %s", t.id, t.name);
    CHECK(trophy_info(MGAME_BRAWL, 543, &t) && !strcmp(t.id, "Zakogreen"), "last: %s", t.id);
    CHECK(!trophy_info(MGAME_BRAWL, 544, &t) && !trophy_info(MGAME_BRAWL, -1, &t), "out of range");
    CHECK(trophy_find(MGAME_BRAWL, "Arwing") == 199 && trophy_find(MGAME_BRAWL, "NoSuch") == -1, "find: %d", trophy_find(MGAME_BRAWL, "Arwing"));
    printf("app_trophy_brawl: %s\n", fails ? "FAILED" : "ok");
    return fails ? 1 : 0;
}
