// frontend_nightpack — the night pack's detection (sm_path.h; FRONTEND §3.10 "The night pack"), in folders of its own under the temp dir:
//   1. sm_night_pack_check: no folder, a folder without night.toml (absent, 0), a night.toml of another format or none (bad, -1), the
//      right format (present, 1) with its files counted at every depth;
//   2. the app's view of a present pack ($SM_NIGHT_PACK names the good folder before the first sm_night_pack()): found, its files
//      counted; sm_night_path takes the pack's copy of a file it has and data/'s otherwise; theme_night_dir is its themes/;
//      theme_shipped_folder finds a night-only theme there and a day one in data/themes; theme_lib_path takes the pack's content/ copy
//      of a library song the content folder lacks and the content folder's own when it has one.
// The app's half (HOME with and without it, a bad manifest, the setting kept) is tools/test_app_night_pack.py.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "sm_path.h"
#include "theme.h"

static int s_fail;

static void check(bool ok, const char *what)
{
    printf("  %s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) s_fail++;
}

static void put(const char *path, const char *text)
{
    FILE *f = fopen(path, "wb");
    if (f) fputs(text, f), fclose(f);
}

static void mk(const char *p) { mkdir(p, 0755); }

int main(void)
{
    char base[512];
    const char *tmp = getenv("TMPDIR");
    snprintf(base, sizeof base, "%s/frontend_nightpack.%d", tmp && tmp[0] ? tmp : "/tmp", (int)getpid());
    mk(base);
    char none[600], empty[600], bad[600], nofmt[600], good[600], p[800];
    snprintf(none, sizeof none, "%s/none", base);
    snprintf(empty, sizeof empty, "%s/empty", base);
    snprintf(bad, sizeof bad, "%s/bad", base);
    snprintf(nofmt, sizeof nofmt, "%s/nofmt", base);
    snprintf(good, sizeof good, "%s/good", base);
    mk(empty), mk(bad), mk(nofmt), mk(good);
    snprintf(p, sizeof p, "%s/night.toml", bad);
    put(p, "# a pack from a later build\nformat = 2\n");
    snprintf(p, sizeof p, "%s/night.toml", nofmt);
    put(p, "# no format line\nversion = \"0.3.1\"\n");
    snprintf(p, sizeof p, "%s/night.toml", good);
    put(p, "# the night pack\nformat = " SM_NIGHT_PACK_FORMAT_S "\n");
    snprintf(p, sizeof p, "%s/themes", good), mk(p);
    snprintf(p, sizeof p, "%s/themes/nighty", good), mk(p);
    snprintf(p, sizeof p, "%s/themes/nighty/theme.toml", good), put(p, "name = \"Nighty\"\nnight_only = true\n");
    snprintf(p, sizeof p, "%s/victory", good), mk(p);
    snprintf(p, sizeof p, "%s/victory/night", good), mk(p);
    snprintf(p, sizeof p, "%s/victory/night/variations.toml", good), put(p, "default = \"weights\"\n");
    snprintf(p, sizeof p, "%s/content", good), mk(p);
    snprintf(p, sizeof p, "%s/content/songs", good), mk(p);
    snprintf(p, sizeof p, "%s/content/songs/night_song.opus", good), put(p, "night");
    snprintf(p, sizeof p, "%s/content/songs/both.opus", good), put(p, "pack copy");

    printf("1. the check\n");
    s32 files = -1;
    check(sm_night_pack_check(none, &files) == 0 && files == 0, "no folder: absent");
    check(sm_night_pack_check(empty, &files) == 0 && files == 0, "a folder without night.toml: absent");
    check(sm_night_pack_check(bad, &files) == -1 && files == 0, "night.toml of another format: bad (not the pack)");
    check(sm_night_pack_check(nofmt, &files) == -1, "night.toml without a format line: bad");
    check(sm_night_pack_check(good, &files) == 1, "night.toml format " SM_NIGHT_PACK_FORMAT_S ": present");
    check(files == 5, "its files counted at every depth (night.toml, a theme, a table, two songs)");

    printf("2. a present pack as the app sees it\n");
    setenv("SM_NIGHT_PACK", good, 1);
    check(!strcmp(sm_night_dir(), good), "$SM_NIGHT_PACK names the folder");
    check(sm_night_pack() && sm_night_pack_files() == 5, "found, 5 files");
    char out[1200], want[1200];
    snprintf(want, sizeof want, "%s/victory/night/variations.toml", good);
    check(!strcmp(sm_night_path("victory/night/variations.toml", out, sizeof out), want), "sm_night_path: the pack's copy of a file it has");
    snprintf(want, sizeof want, "%s/fighters.toml", sm_data_dir());
    check(!strcmp(sm_night_path("fighters.toml", out, sizeof out), want), "and data/'s for one it lacks");
    snprintf(want, sizeof want, "%s/themes", good);
    check(!strcmp(theme_night_dir(out, sizeof out), want), "theme_night_dir: its themes/");
    snprintf(want, sizeof want, "%s/themes/nighty", good);
    check(theme_shipped_folder("nighty", out, sizeof out) && !strcmp(out, want), "theme_shipped_folder: a night-only theme in the pack");
    check(theme_shipped_folder("default", out, sizeof out) && strstr(out, "/data/themes/default"), "and a day theme in data/themes");
    check(!theme_shipped_folder("no_such_theme", out, sizeof out), "and none for a folder neither has");
    char lib[700];
    snprintf(lib, sizeof lib, "%s/content", base), mk(lib);
    snprintf(p, sizeof p, "%s/songs", lib), mk(p);
    snprintf(p, sizeof p, "%s/songs/both.opus", lib), put(p, "own copy");
    snprintf(want, sizeof want, "%s/content/songs/night_song.opus", good);
    check(!strcmp(theme_lib_path(lib, "songs/night_song.opus", out, sizeof out), want), "theme_lib_path: the pack's copy of a song the content folder lacks");
    snprintf(want, sizeof want, "%s/songs/both.opus", lib);
    check(!strcmp(theme_lib_path(lib, "songs/both.opus", out, sizeof out), want), "and the content folder's own when it has one");
    snprintf(want, sizeof want, "%s/songs/gone.opus", lib);
    check(!strcmp(theme_lib_path(lib, "songs/gone.opus", out, sizeof out), want), "and the content folder's path when neither has it");

    char cmd[700];
    snprintf(cmd, sizeof cmd, "rm -rf '%s'", base);
    if (system(cmd) != 0) printf("  (could not remove %s)\n", base);
    printf(s_fail ? "FAIL (%d)\n" : "ok\n", s_fail);
    return s_fail != 0;
}
