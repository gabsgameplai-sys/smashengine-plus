// frontend_costname — costumes' own names (costname.h) and the session's labels with them (session_costume_label),
// read from the user's own Smash 4 and Ultimate data: Bowser Jr.'s second costume is Larry, Olimar's fifth Alph,
// Steve's second Alex and seventh Zombie; Hero's second (Ultimate gives all four the one name) and Mario's keep the
// fighter's name; the games without costume names have none. Each game SKIPs without its data.
#include <stdio.h>
#include <string.h>
#include "costname.h"
#include "fsession.h"
#include "gamedata.h"
#include "manifest.h"
#include "sm4sh_fighters.h"
#include "ult_fighters.h"

static int s_fail;
static Manifest s_manifest;
static SessionContent s_content;

static void check(bool ok, const char *what)
{
    printf("  %s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) s_fail++;
}

static s32 kind_of(const char *const *names, s32 n, const char *k)
{
    for (s32 i = 0; i < n; i++)
        if (!strcmp(names[i], k)) return i;
    return -1;
}

static bool is(const char *got, const char *want) { return want ? got && !strcmp(got, want) : got == NULL; }

// fighter `k` (the game's kind name), costume slot `slot`: costname_label gives `want` (NULL: none)
static void name_is(s32 game, const char *const *names, s32 n, const char *k, s32 slot, const char *want)
{
    char what[128];
    const char *got = costname_label(game, kind_of(names, n, k), slot);
    snprintf(what, sizeof what, "%s %s costume %d: %s (got %s)", kManifestGameKeys[game], k, (int)slot, want ? want : "the fighter's name",
             got ? got : "none");
    check(is(got, want), what);
}

int main(int argc, char **argv)
{
    GameDataPaths paths = { { 0 } };
    for (int i = 1; i < argc; i++) (void)gamedata_arg(&paths, argc, argv, &i);
    const u32 have = gamedata_open(&paths, (1u << MGAME_SM4SH) | (1u << MGAME_ULTIMATE) | (1u << MGAME_MELEE));
    if (have & (1u << MGAME_ULTIMATE)) {
        printf("Ultimate\n");
        static const struct { const char *k; s32 slot; const char *want; } kUlt[] = {
            { "koopajr", 0, NULL },  { "koopajr", 1, "LARRY" }, { "koopajr", 2, "ROY" },    { "koopajr", 7, "LUDWIG" },
            { "pikmin", 3, NULL },   { "pikmin", 4, "ALPH" },   { "pikmin", 7, "ALPH" },    { "pickel", 1, "ALEX" },
            { "pickel", 2, NULL },   { "pickel", 6, "ZOMBIE" }, { "pickel", 7, "ENDERMAN" }, { "brave", 1, NULL },
            { "mario", 1, NULL },    { "murabito", 1, NULL },  { "pzenigame", 1, NULL },   { "koopajr", 8, NULL },
        };
        for (u32 i = 0; i < sizeof kUlt / sizeof kUlt[0]; i++) name_is(MGAME_ULTIMATE, kUltKindNames, ULT_NKINDS, kUlt[i].k, kUlt[i].slot, kUlt[i].want);
    } else {
        printf("SKIP Ultimate: no data\n");
    }
    if (have & (1u << MGAME_SM4SH)) {
        printf("Smash 4\n");
        static const struct { const char *k; s32 slot; const char *want; } kS4[] = {
            { "koopajr", 0, NULL }, { "koopajr", 1, "LARRY" }, { "koopajr", 6, "LEMMY" }, { "koopajr", 7, "LUDWIG" },
            { "pikmin", 3, NULL },  { "pikmin", 4, "ALPH" },   { "murabito", 1, NULL },   { "mario", 1, NULL },
        };
        for (u32 i = 0; i < sizeof kS4 / sizeof kS4[0]; i++) name_is(MGAME_SM4SH, kSm4shKindNamesV117, SM4SH_NKINDS_V117, kS4[i].k, kS4[i].slot, kS4[i].want);
    } else {
        printf("SKIP Smash 4: no data\n");
    }
    printf("the other games\n");
    check(costname_label(MGAME_MELEE, 0, 1) == NULL && costname_label(MGAME_SSB64, 0, 1) == NULL, "SSB64 and Melee have no costume names");
    char err[256];
    if (have & ((1u << MGAME_SM4SH) | (1u << MGAME_ULTIMATE))) {
        if (manifest_load(&s_manifest, SM_SOURCE_DIR "/data/fighters.toml", err, sizeof err) ||
            session_content_load(&s_content, &s_manifest, have, err, sizeof err)) {
            printf("FAIL: content: %s\n", err);
            return 1;
        }
        printf("the session's labels\n");
        const s32 g = (have & (1u << MGAME_ULTIMATE)) ? MGAME_ULTIMATE : MGAME_SM4SH;
        const s32 kind = g == MGAME_ULTIMATE ? kind_of(kUltKindNames, ULT_NKINDS, "koopajr") : kind_of(kSm4shKindNamesV117, SM4SH_NKINDS_V117, "koopajr");
        const s32 r = session_roster_find(&s_content, g, kind);
        check(r >= 0, "Bowser Jr. is on the roster");
        if (r >= 0) {
            check(!strcmp(session_costume_label(&s_content, r, 0), s_content.roster[r].label), "costume 0: the fighter's label");
            const char *own = costname_label(g, kind, session_costume(&s_content, r, 1).slot);
            check(own && !strcmp(session_costume_label(&s_content, r, 1), own), "costume 1: its own name");
            MatchSlot sl = { 1, (u8)g, (s16)s_content.roster[r].fighter, (s16)kind, 1, 0 };
            check(own && !strcmp(session_slot_label(&s_content, &sl), own), "a match slot in costume 1: its own name");
        }
    }
    printf(s_fail ? "frontend_costname: %d FAILED\n" : "frontend_costname: all passed\n", s_fail);
    return s_fail ? 1 : 0;
}
