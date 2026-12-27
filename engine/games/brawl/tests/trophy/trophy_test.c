// brawl_trophy_test — the trophy list, text and models (brawl_trophy.h) on the user's own Brawl files: count, info of
// a few, and a load of a few with sane bounds. Skips (77) without the game folder.
#include <stdio.h>
#include <string.h>

#include "brawl_game.h"
#include "brawl_trophy.h"
#include "sm_imagepath.h"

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
    char err[256];
    if (brawl_open(SM_IMAGE_BRAWL(), err, sizeof err)) {
        printf("SKIP: no Brawl game folder (%s)\n", err);
        return 77;
    }
    int n = brawl_trophy_count();
    CHECK(n == 544, "count %d", n);
    const BrawlTrophy *t0 = brawl_trophy(0);
    CHECK(t0 && !strcmp(t0->file, "MarioR1") && !strcmp(t0->name, "Mario"), "first trophy %s", t0 ? t0->name : "(none)");
    CHECK(t0 && strstr(t0->series, "Super Mario Bros.") && t0->desc && strlen(t0->desc) > 100 && !strchr(t0->desc, '\n'), "text of the first");
    CHECK(brawl_trophy(-1) == NULL && brawl_trophy(n) == NULL, "range");
    // every trophy has a file, a name and a description
    int bad = 0;
    for (int i = 0; i < n; i++) {
        const BrawlTrophy *t = brawl_trophy(i);
        if (!t || !t->file[0] || !t->name[0] || !t->desc || !t->desc[0]) bad++;
        for (const char *p = t ? t->name : ""; *p; p++)
            if ((unsigned char)*p < 0x20) bad++;
    }
    CHECK(bad == 0, "%d trophies without file / name / text", bad);
    // a few models (the first, a case-mismatched file name, a late one) and the stand
    const int pick[] = { 0, 1, 3, 100, 300, n - 1 };
    for (size_t k = 0; k < sizeof pick / sizeof pick[0]; k++) {
        const BrawlTrophy *t = brawl_trophy(pick[k]);
        BrawlArticleModel m;
        bool ok = t && brawl_trophy_model_load(&m, t->file);
        CHECK(ok, "load %s", t ? t->file : "?");
        if (!ok) continue;
        CHECK(m.mdl.ndraws > 0 && m.rm.nt > 0 && m.mdl.bmax.y > m.mdl.bmin.y, "%s: %u draws %u textures, height %.2f", t->file, m.mdl.ndraws, m.rm.nt,
              (double)(m.mdl.bmax.y - m.mdl.bmin.y));
        brawl_article_model_free(&m);
    }
    BrawlArticleModel st;
    // files the list doesn't name still load (the second-costume trophies)
    for (const char *const *o = (const char *const[]){ "MarioR2", "Luigi", "DreadKong", NULL }; *o; o++) {
        CHECK(brawl_trophy_model_load(&st, *o), "unlisted %s", *o);
        brawl_article_model_free(&st);
    }
    CHECK(brawl_trophy_model_load(&st, "Stand"), "stand");
    brawl_article_model_free(&st);
    CHECK(!brawl_trophy_model_load(&st, "../x") && !brawl_trophy_model_load(&st, "NoSuchTrophy"), "bad names load");
    printf("brawl_trophy_test: %s (%d trophies)\n", fails ? "FAILED" : "ok", n);
    return fails ? 1 : 0;
}
