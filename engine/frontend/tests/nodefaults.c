// frontend_nodefaults — no compiled-in developer location reaches a game or the import cache.
//
// With every game variable ($SSB64_ROM, $MELEE_ISO, $BRAWL_ISO, $SM4SH_WUA, $ULT_ARC), $SM_GAMEDATA_DIR and
// $SM_CACHE_DIR unset and no game library loaded:
//   A. gamedata_path is NULL and gamedata_origin GAMEDATA_FROM_NONE for every game, and gamedata_open opens none
//      (a game is simply absent: a player's app finds games only through its library, flags and variables).
//   B. the tests' and tools' resolver (sm_imagepath.h) gives "" for every game.
//   C. the import cache's root is the platform's per-user folder (a package, Windows) or the source tree's cache/
//      (a build tree), never a developer volume.
//   D. with $SM_GAMEDATA_DIR set, the tools' resolver takes the conventional names inside it (gamedata does not).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gamedata.h"
#include "sm_cache.h"
#include "sm_imagepath.h"
#include "sm_path.h"

static int s_fail;
#define CHECK(c, ...) \
    do { \
        if (!(c)) { \
            s_fail++; \
            printf("FAIL %s:%d: ", __FILE__, __LINE__); \
            printf(__VA_ARGS__); \
            printf("\n"); \
        } \
    } while (0)

static void env_unset(const char *k)
{
#ifdef _WIN32
    char b[64];
    snprintf(b, sizeof b, "%s=", k);
    _putenv(b);
#else
    unsetenv(k);
#endif
}

static void env_set(const char *k, const char *v)
{
#ifdef _WIN32
    char b[256];
    snprintf(b, sizeof b, "%s=%s", k, v);
    _putenv(b);
#else
    setenv(k, v, 1);
#endif
}

int main(void)
{
    static const char *const vars[] = { "SSB64_ROM", "MELEE_ISO", "BRAWL_ISO", "SM4SH_WUA", "ULT_ARC", "SM4SH_IMG",
                                        "SM_GAMEDATA_DIR", "SM_CACHE_DIR", "SMASHDATA" };
    for (size_t i = 0; i < sizeof vars / sizeof vars[0]; i++) env_unset(vars[i]);

    // A
    for (s32 g = 0; g < MGAME_COUNT; g++) {
        CHECK(gamedata_path(NULL, g) == NULL, "game %d: a path with nothing naming one: %s", (int)g, gamedata_path(NULL, g));
        CHECK(gamedata_origin(NULL, g) == GAMEDATA_FROM_NONE, "game %d: origin %d", (int)g, (int)gamedata_origin(NULL, g));
    }
    u32 got = gamedata_open(NULL, GAMEDATA_ALL_GAMES);
    CHECK(got == 0, "games opened with no source: 0x%x", (unsigned)got);
    gamedata_close();

    // B
    const char *img[] = { SM_IMAGE_DIR(), SM_IMAGE_SSB64(), SM_IMAGE_MELEE(), SM_IMAGE_BRAWL(), SM_IMAGE_SM4SH(), SM_IMAGE_ULT() };
    for (size_t i = 0; i < sizeof img / sizeof img[0]; i++) CHECK(img[i] && !*img[i], "image %zu: \"%s\"", i, img[i] ? img[i] : "(null)");

    // C
    sm_cache_set_root(NULL);
    const char *root = sm_cache_root();
    CHECK(root != NULL, "a cache root");
    if (root) {
        printf("cache root: %s\n", root);
        CHECK(!strstr(root, "/Volumes/"), "a developer volume: %s", root);
#ifndef _WIN32
        if (!sm_packaged()) CHECK(!strcmp(root, SM_SOURCE_DIR "/cache"), "a build tree's root: %s", root);
#endif
    }

    // D
    env_set("SM_GAMEDATA_DIR", "/nowhere/games");
    CHECK(!strcmp(SM_IMAGE_MELEE(), "/nowhere/games/melee_usa.iso"), "melee under SM_GAMEDATA_DIR: %s", SM_IMAGE_MELEE());
    CHECK(!strcmp(SM_IMAGE_SSB64(), "/nowhere/games/smash_64.z64"), "ssb64 under SM_GAMEDATA_DIR: %s", SM_IMAGE_SSB64());
    CHECK(gamedata_path(NULL, MGAME_MELEE) == NULL, "the app takes no folder convention: %s", gamedata_path(NULL, MGAME_MELEE));
    env_unset("SM_GAMEDATA_DIR");

    if (s_fail) {
        printf("frontend_nodefaults: %d failure(s)\n", s_fail);
        return 1;
    }
    printf("frontend_nodefaults: ok\n");
    return 0;
}
