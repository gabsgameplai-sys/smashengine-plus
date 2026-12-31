// frontend_marks — the playtest marks file (marks.h, data/playtest/marks.toml), headless: the shipped file resolves for
// every game and stage it names, aliases and overrides work, and the --marks string round-trips.
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "marks.h"
#include "sm_path.h"

static int s_fails;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); s_fails++; } } while (0)

static bool near(f32 a, f32 b) { return fabsf(a - b) < 1e-4F; }

int main(void)
{
    static const char kText[] =
        "# a comment\n"
        "[alias.g]\nfd = \"last\"\n\n"
        "[g]   # default\nx = [ -30.0, 30, -10, 10 ]\ny = 1.5\n\n"
        "[g.last]\ny = 2.5\n"
        "[g.wide]\nx = [-50, 50, -20, 20]\nfacing = [-1, -1, 1, 1]\ny = [1, 2, 3, 4]\n";
    PtMark m[PT_MARK_PORTS];
    CHECK(ptmarks_resolve(kText, "g", NULL, m) && near(m[0].x, -30) && near(m[1].x, 30) && near(m[3].y, 1.5F), "the game's default");
    CHECK(m[0].facing == 1 && m[1].facing == -1 && m[2].facing == 1 && m[3].facing == -1, "facing toward the centre, from x");
    CHECK(ptmarks_resolve(kText, "g", "last", m) && near(m[0].y, 2.5F) && near(m[0].x, -30), "a stage overrides what it sets");
    CHECK(ptmarks_resolve(kText, "g", "FD", m) && near(m[0].y, 2.5F), "an alias, case ignored");
    CHECK(ptmarks_resolve(kText, "g", "Last", m) && near(m[1].y, 2.5F), "a stage name, case ignored");
    CHECK(ptmarks_resolve(kText, "g", "nowhere", m) && near(m[0].y, 1.5F), "an unknown stage: the default");
    CHECK(ptmarks_resolve(kText, "g", "wide", m) && near(m[0].x, -50) && near(m[3].y, 4) && m[0].facing == -1 && m[3].facing == 1,
          "explicit x, per-player y and facing");
    CHECK(!ptmarks_resolve(kText, "h", NULL, m), "a game with no table");
    char s[200];
    CHECK(ptmarks_format(m, PT_MARK_PORTS, s, sizeof s) > 0, "format");
    PtMark b[PT_MARK_PORTS];
    CHECK(ptmarks_parse(s, b) == PT_MARK_PORTS && near(b[0].x, -50) && near(b[3].y, 4) && b[0].facing == -1 && b[3].facing == 1,
          "the --marks string round-trips: %s", s);
    CHECK(ptmarks_parse("1,2", b) == 0 && ptmarks_parse("1,2,1;3,4,-1", b) == 2 && b[1].facing == -1, "parse: malformed and short");
    // the shipped file
    char path[1024];
    snprintf(path, sizeof path, "%s/playtest/marks.toml", sm_data_dir());
    static const struct { const char *game, *stage; f32 y; } want[] = {
        { "melee", "battlefield", 0.0F }, { "melee", "final_destination", 0.0F }, { "melee", NULL, 0.0F },
        { "brawl", "battlefield", 0.21F }, { "brawl", "final_destination", 0.65F }, { "brawl", "FINAL", 0.65F },
        { "ssb64", "dream_land", 0.0F }, { "ssb64", "castle", 124.0F }, { "ssb64", NULL, 0.0F },
        { "ultimate", "end", 0.01026F }, { "ultimate", "battlefield", 0.01026F }, { "ultimate", NULL, 0.01026F },
        // Smash 4: our app's stage names (the folders) and the probe's (2026-12-28: it had no table, so F8 / the launcher's Place
        // fighters placed nobody: "playtest: place: no marks for P1 (sm4sh on End_f)")
        { "sm4sh", "End_f", 0.01F }, { "sm4sh", "end", 0.01F }, { "sm4sh", "BattleField_f", 0.1213F }, { "sm4sh", "bf", 0.1213F },
        { "sm4sh", "MarioU", 0.01F },
    };
    // every game the app runs has a table, so a place never finds no marks for a whole game (the stage falls back to the default)
    static const char *const kGames[] = { "ssb64", "melee", "brawl", "sm4sh", "ultimate" };
    for (size_t i = 0; i < sizeof kGames / sizeof kGames[0]; i++)
        CHECK(ptmarks_resolve_file(path, kGames[i], "some_other_stage", m), "shipped marks: %s has a default table", kGames[i]);
    for (size_t i = 0; i < sizeof want / sizeof want[0]; i++) {
        bool ok = ptmarks_resolve_file(path, want[i].game, want[i].stage, m);
        CHECK(ok && near(m[0].y, want[i].y) && m[0].x < 0 && m[1].x > 0 && m[0].facing == 1 && m[1].facing == -1, "shipped marks: %s %s", want[i].game,
              want[i].stage ? want[i].stage : "(default)");
    }
    if (s_fails) {
        printf("frontend_marks: %d failures\n", s_fails);
        return 1;
    }
    printf("frontend_marks: ok\n");
    return 0;
}
