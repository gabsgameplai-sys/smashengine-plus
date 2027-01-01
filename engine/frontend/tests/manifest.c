// frontend_manifest — data/fighters.toml covers every fighter kind the game modules know,
// each exactly once, and its relations resolve.
//
//   frontend_manifest [path/to/fighters.toml]
//
// Negative control: the same checker runs over a doctored manifest (one SSB64 fighter dropped,
// one Melee kind duplicated) and must report both.
#include <stdio.h>
#include <string.h>

#include "brawl_fighters.h"
#include "manifest.h"
#include "melee_fighters.h"
#include "sm4sh_fighters.h"
#include "ult_fighters.h"

#ifndef SM_SOURCE_DIR
#define SM_SOURCE_DIR "."
#endif

static const char *const kSSB64Kinds[] = { "mario", "fox", "donkey", "samus", "luigi", "link",
                                           "yoshi", "captain", "kirby", "pikachu", "purin", "ness" };

static int count_kind(const Manifest *m, int g, const char *kind)
{
    int n = 0;
    for (s32 i = 0; i < m->count; i++) n += !strcmp(m->f[i].kind[g], kind);
    return n;
}

// Returns the number of problems, printing each when verbose.
static int check(const Manifest *m, bool verbose)
{
    int bad = 0;
#define EXPECT_ONCE(g, kind)                                                                      \
    do {                                                                                          \
        int n_ = count_kind(m, g, kind);                                                          \
        if (n_ != 1) {                                                                            \
            bad++;                                                                                \
            if (verbose) printf("  %s kind %s appears %d times\n", kManifestGameKeys[g], kind, n_); \
        }                                                                                         \
    } while (0)
    for (int i = 0; i < SM_ARRAY_COUNT(kSSB64Kinds); i++) EXPECT_ONCE(MGAME_SSB64, kSSB64Kinds[i]);
    for (int i = 0; i < SM_ARRAY_COUNT(kMeleeFighters); i++) EXPECT_ONCE(MGAME_MELEE, kMeleeFighters[i].name);
    for (int i = 0; i < BRAWL_NTOTALFIGHTERS; i++) EXPECT_ONCE(MGAME_BRAWL, brawl_fighter_at(i)->name);
    for (int i = 0; i < SM4SH_NKINDS_V117; i++) EXPECT_ONCE(MGAME_SM4SH, kSm4shKindNamesV117[i]);
    for (int i = 0; i < ULT_NKINDS; i++) EXPECT_ONCE(MGAME_ULTIMATE, kUltKindNames[i]);
#undef EXPECT_ONCE
    // Every entry is in at least one game.
    for (s32 i = 0; i < m->count; i++) {
        bool any = false;
        for (int g = 0; g < MGAME_COUNT; g++) any |= m->f[i].kind[g][0] != 0;
        if (!any) {
            bad++;
            if (verbose) printf("  %s is in no game\n", m->f[i].id);
        }
    }
    return bad;
}

static Manifest s_m, s_bad;

int main(int argc, char **argv)
{
    const char *path = argc > 1 ? argv[1] : SM_SOURCE_DIR "/data/fighters.toml";
    char err[256];
    if (manifest_load(&s_m, path, err, sizeof err)) {
        printf("FAIL: %s: %s\n", path, err);
        return 1;
    }
    int bad = check(&s_m, true);
    printf("%s: %d fighters, %d problems\n", path, (int)s_m.count, bad);

    // Negative control.
    s_bad = s_m;
    s32 fox = manifest_find(&s_bad, "fox");
    s_bad.f[fox].kind[MGAME_SSB64][0] = 0;
    s32 roy = manifest_find(&s_bad, "roy");
    strcpy(s_bad.f[roy].kind[MGAME_MELEE], "mario");
    int ctl = check(&s_bad, false);
    // Missing SSB64 fox (1), mario twice + emblem missing in Melee (2).
    if (ctl != 3) {
        printf("FAIL: negative control reported %d problems, expected 3\n", ctl);
        return 1;
    }
    // Specials are stated only for fighters the game runs; Melee's Fox has all of his traced.
    for (s32 i = 0; i < s_m.count; i++)
        for (int g = 0; g < MGAME_COUNT; g++)
            if (s_m.f[i].specials[g] && (!s_m.f[i].kind[g][0] || s_m.f[i].status[g] == MSTATUS_BROKEN)) {
                printf("  %s: specials stated for a %s fighter that doesn't run\n", s_m.f[i].id, kManifestGameKeys[g]);
                bad++;
            }
    if (fox < 0 || s_m.f[fox].specials[MGAME_MELEE] != MSPECIALS_VERIFIED) {
        printf("FAIL: Melee Fox's specials are not verified in the manifest\n");
        return 1;
    }
    // Parser rejects an unknown key, a bad specials value and a dangling relation.
    if (!manifest_parse(&s_bad, "[fighter.a]\nname = \"A\"\nnmae = \"typo\"\n", err, sizeof err) ||
        !manifest_parse(&s_bad, "[fighter.a]\nname = \"A\"\nmelee = { kind = \"a\", specials = \"yes\" }\n", err, sizeof err) ||
        !manifest_parse(&s_bad, "[fighter.a]\nname = \"A\"\nforms_of = \"b\"\n", err, sizeof err)) {
        printf("FAIL: parser accepted a bad manifest\n");
        return 1;
    }
    if (manifest_parse(&s_bad, "[fighter.\"mod:remix:wolf\"]\nname = \"Wolf\" # c\nportrait_anchor = [0.5, 0.25]\n"
                               "ssb64 = { kind = \"wolf\", partner = \"x\", specials = \"partial\" }\n",
                       err, sizeof err) ||
        s_bad.f[0].anchor[1] != 0.25F || strcmp(s_bad.f[0].partner[MGAME_SSB64], "x") ||
        s_bad.f[0].specials[MGAME_SSB64] != MSPECIALS_PARTIAL) {
        printf("FAIL: parser rejected a good manifest: %s\n", err);
        return 1;
    }
    if (manifest_parse(&s_bad, "[fighter.a]\nname = \"A\"\nbrawl = { kind = \"a\", specials = \"approximate\" }\n", err,
                       sizeof err) ||
        s_bad.f[0].specials[MGAME_BRAWL] != MSPECIALS_APPROX) {
        printf("FAIL: parser rejected specials = approximate: %s\n", err);
        return 1;
    }
    printf(bad ? "FAIL\n" : "ok\n");
    return bad != 0;
}
