// melee_quake — the stage file's camera quake animations (melee_quake.h; ref: gr/grlib.c:grLib_801C9CEC).
//
//   melee_quake [--iso melee.iso] [-v]
// SKIPs (passes) without the disc.
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "melee_game.h"
#include "melee_quake.h"
#include "melee_specials.h"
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
    bool verbose = false;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--iso") && i + 1 < argc) iso = argv[++i];
        else if (!strcmp(argv[i], "-v")) verbose = true;
    }
    char err[256];
    if (melee_open(iso, err, sizeof err)) {
        printf("SKIP: %s\n", err);
        return 0;
    }
    const char *stages[] = { "battle", "last", "izumi", "story", "kongo", "pstadium", "pura" };
    for (int s = 0; s < (int)(sizeof stages / sizeof *stages); s++) {
        static MatchAssets a;
        match_assets_init(&a);
        if (melee_match_begin(&a, err, sizeof err)) return printf("FAIL: setup %s\n", err), 1;
        melee_match_add_char(&a, MELEE_FT_MARIO);
        if (melee_match_set_stage(&a, stages[s], err, sizeof err)) {
            printf("FAIL: %s: %s\n", stages[s], err);
            s_fail++;
            continue;
        }
        melee_match_end(&a);
        DataAddr q = a.game_words[SM_GAME_MELEE][MELEE_WORD_QUAKE];
        CHECK(q != 0, "%s: no quake_model_set", stages[s]);
        for (int k = MELEE_QUAKE_SMALL; k <= MELEE_QUAKE_LARGE; k++) {
            static MeleeQuakeTrack t;
            bool ok = melee_quake_track(&a.data[SM_GAME_MELEE], q, k, &t);
            CHECK(ok && t.n > 4, "%s: quake kind %d: %d frames", stages[s], k, t.n);
            if (verbose) {
                printf("%s kind %d: %d frames:", stages[s], k, t.n);
                for (int i = 0; i < t.n && i < 12; i++) printf(" (%.4f,%.4f)", (double)t.x[i], (double)t.y[i]);
                printf("\n");
            }
        }
    }
    printf(s_fail ? "melee_quake: %d FAILED\n" : "melee_quake: ok\n", s_fail);
    return s_fail != 0;
}
