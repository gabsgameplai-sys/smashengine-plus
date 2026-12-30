// app_shellsong — the shell's song draw (shellsong.h), the flag background's draw and flag.params's round trip (flag.h):
//   1. the table parses (comments, bad lines, paths refused) and the shipped data/menu_music.txt reads as 90 % one song, 10 % three;
//   2. the shares over many draws: the main song 90 %, the others 10 % split evenly; a missing file is skipped and its group's
//      share goes to the rest; nothing present: no pick, the games' tracks stay;
//   3. flag_bg_pick: 90 / 5 / 5; $SM_FLAG_BG forces a mode; a headless roll is the banner;
//   4. flag.params: bg_mode is not written, an old file's bg_mode line is ignored without a complaint, the other keys round trip.
// Local presentation only: nothing here is sim or wire.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "flag.h"
#include "shell_colors.h"
#include "shellsong.h"

// flag.c asks shell.c (a whole screen) for the default colours: not needed here.
void shell_colors_default(ShellColors *c) { memset(c, 0, sizeof *c); }

static int s_fail;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); s_fail++; } } while (0)

static u64 s_rng = 0x1234567ull;
static u64 rnd(void)
{
    s_rng += 0x9E3779B97F4A7C15ull;
    u64 z = s_rng;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull, z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
}

#define N 200000
static void shares(const ShellSongs *t, u32 present, int *cnt)
{
    memset(cnt, 0, sizeof(int) * (SHELLSONG_MAX + 1));
    for (int i = 0; i < N; i++) {
        s32 k = shellsong_pick(t, present, rnd());
        cnt[k < 0 ? SHELLSONG_MAX : k]++;
    }
}

int main(int argc, char **argv)
{
    ShellSongs t;
    shellsong_parse(&t, "# the table\n90 main.ogg  # the song\n\n10 a.ogg b.ogg c.ogg\nbad line\n0 zero.ogg\n5 ../up.ogg\n");
    CHECK(t.n == 4 && t.ngroups == 2, "table: %d songs, %d groups", t.n, t.ngroups);
    CHECK(t.weight[0] == 90 && t.weight[1] == 10 && !strcmp(t.file[0], "main.ogg") && !strcmp(t.file[3], "c.ogg"), "table content");
    {   // info lines: "info <file> | title | artist | url | licence" (fields may be empty; a file no group lists is ignored)
        ShellSongs u;
        shellsong_parse(&u, "90 main.ogg\n10 a.ogg\ninfo main.ogg | Main Song | Some Band | https://example.org/m?x=1 | CC BY\ninfo a.ogg|Only Title\ninfo ghost.ogg | X\n");
        CHECK(u.n == 2 && u.ngroups == 2, "info lines add no songs or groups (%d, %d)", u.n, u.ngroups);
        CHECK(!strcmp(u.info[0].title, "Main Song") && !strcmp(u.info[0].artist, "Some Band") && !strcmp(u.info[0].url, "https://example.org/m?x=1") &&
              !strcmp(u.info[0].licence, "CC BY"), "info fields");
        CHECK(!strcmp(u.info[1].title, "Only Title") && !u.info[1].artist[0] && !u.info[1].url[0], "a short info line leaves the rest empty");
    }

    int c[SHELLSONG_MAX + 1];
    shares(&t, 0xF, c);
    CHECK(abs(c[0] - N * 90 / 100) < N / 100, "main %.2f%%", c[0] * 100.0 / N);
    for (int i = 1; i < 4; i++) CHECK(abs(c[i] - N * 10 / 300) < N / 200, "other %d %.2f%%", i, c[i] * 100.0 / N);
    printf("shares over %d draws: main %.2f%%, others %.2f%% %.2f%% %.2f%%\n", N, c[0] * 100.0 / N, c[1] * 100.0 / N, c[2] * 100.0 / N, c[3] * 100.0 / N);

    shares(&t, 0xE, c);   // the main one missing: the others share everything
    CHECK(c[0] == 0 && abs(c[1] - N / 3) < N / 100, "main missing: %d / %d", c[0], c[1]);
    shares(&t, 0x5, c);   // main and b missing... (bits 0 and 2 present: main, b)
    CHECK(c[1] == 0 && c[3] == 0 && abs(c[0] - N * 90 / 100) < N / 100 && abs(c[2] - N / 10) < N / 100, "partial: %d %d", c[0], c[2]);
    shares(&t, 0x1, c);   // only the main song
    CHECK(c[0] == N, "only the main song");
    shares(&t, 0x0, c);   // nothing installed
    CHECK(c[SHELLSONG_MAX] == N, "nothing present: no pick");
    {   // the "night" tag: a group drawn only in night mode
        ShellSongs u;
        shellsong_parse(&u, "90 main.ogg\n10 night a.ogg b.ogg\n5 nightly.ogg\n");
        CHECK(u.n == 4 && u.ngroups == 3 && !u.night[0] && u.night[1] && !u.night[2] && !strcmp(u.file[1], "a.ogg") && !strcmp(u.file[3], "nightly.ogg"),
              "night tag parse: %d songs, %d groups", u.n, u.ngroups);
        CHECK(shellsong_day_mask(&u) == 0x9, "day mask %x", shellsong_day_mask(&u));
        for (int k = 0; k < 1000; k++) {
            const s32 i = shellsong_pick(&u, 0xF & shellsong_day_mask(&u), rnd());
            if (i != 0 && i != 3) { CHECK(0, "a day draw took night song %d", i); break; }
        }
        // the "day" tag: drawn only in day mode, never at night nor as the first song
        shellsong_parse(&u, "90 main.ogg\n10 night a.ogg\n15 day d.ogg e.ogg\n");
        CHECK(u.n == 4 && u.ngroups == 3 && u.day[2] && !u.day[1] && !u.night[2], "day tag parse");
        CHECK(shellsong_day_mask(&u) == 0xD && shellsong_night_mask(&u) == 0x3 && shellsong_plain_mask(&u) == 0x1, "masks day %x night %x plain %x",
              shellsong_day_mask(&u), shellsong_night_mask(&u), shellsong_plain_mask(&u));
    }
    shellsong_parse(&t, NULL);
    CHECK(t.n == 0 && shellsong_pick(&t, ~0u, 5) == -1, "no table: no pick");
    shellsong_parse(&t, "garbage\n");
    CHECK(shellsong_pick(&t, ~0u, 5) == -1, "a table of garbage: no pick");

    if (argc > 1) {   // the shipped table
        FILE *f = fopen(argv[1], "rb");
        char buf[8192] = { 0 };
        if (f) fread(buf, 1, sizeof buf - 1, f), fclose(f);
        shellsong_parse(&t, buf);
        CHECK(t.ngroups == 3 && t.n == 6 && t.weight[0] == 1700 && t.weight[1] == 189 && t.weight[2] == 300 && !t.night[0] && !t.day[0] && t.night[1] &&
              t.day[2], "shipped table: %d songs in %d groups", t.n, t.ngroups);
        // the rare songs' shares with every file present: night 10 % of a night draw, day 15 % of a day draw
        const u32 all = (1u << t.n) - 1u;
        s32 cn = 0, cd = 0;
        for (int k = 0; k < N; k++) {
            const s32 a = shellsong_pick(&t, all & shellsong_night_mask(&t), rnd()), b = shellsong_pick(&t, all & shellsong_day_mask(&t), rnd());
            cn += a >= 1 && a <= 3, cd += b >= 4;
        }
        CHECK(abs(cn - N / 10) < N / 100 && abs(cd - N * 15 / 100) < N / 100, "rare shares: night %d, day %d of %d", cn, cd, N);
        for (int i = 0; i < t.n; i++) CHECK(strstr(t.file[i], ".ogg"), "song %d is not an ogg", i);
    }

    // the background's draw
    int m[3] = { 0, 0, 0 };
    for (int i = 0; i < N; i++) m[flag_bg_pick((u32)rnd())]++;
    CHECK(abs(m[0] - N * 90 / 100) < N / 100 && abs(m[1] - N / 20) < N / 200 && abs(m[2] - N / 20) < N / 200, "bg shares %d %d %d", m[0], m[1], m[2]);
    printf("bg_mode over %d draws: banner %.2f%%, disc %.2f%%, keys %.2f%%\n", N, m[0] * 100.0 / N, m[1] * 100.0 / N, m[2] * 100.0 / N);
    unsetenv("SM_FLAG_BG");
    flag_defaults(flag_params());
    flag_params()->bg_mode = 2;
    flag_bg_roll(false);
    CHECK(flag_params()->bg_mode == 0, "a headless roll is the banner");
    setenv("SM_FLAG_BG", "disc", 1);
    flag_bg_roll(true);
    CHECK(flag_params()->bg_mode == 1, "SM_FLAG_BG=disc");
    setenv("SM_FLAG_BG", "2", 1);
    flag_bg_roll(false);
    CHECK(flag_params()->bg_mode == 2, "SM_FLAG_BG=2");
    unsetenv("SM_FLAG_BG");
    int seen[3] = { 0, 0, 0 };
    for (int i = 0; i < 2000; i++) flag_bg_roll(true), seen[flag_params()->bg_mode]++;
    CHECK(seen[0] > 1500 && seen[0] < 2000, "the real draw: banner %d of 2000", seen[0]);

    // the album art beside a song
    {
        char art[SHELLSONG_NAME];
        CHECK(shellsong_art_name("launcher.ogg", art, sizeof art) && !strcmp(art, "launcher.jpg"), "art of launcher.ogg: %s", art);
        CHECK(shellsong_art_name("a.b.ogg", art, sizeof art) && !strcmp(art, "a.b.jpg"), "art of a.b.ogg: %s", art);
        CHECK(shellsong_art_name("noext", art, sizeof art) && !strcmp(art, "noext.jpg"), "art of noext: %s", art);
        CHECK(!shellsong_art_name("long.ogg", art, 8), "too long for 8 bytes");
    }

    // flag.params
    char path[256];
    snprintf(path, sizeof path, "%s/shellsong_flag_%d.params", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp", (int)(rnd() & 0xFFFF));
    setenv("SM_FLAG_PARAMS", path, 1);
    flag_defaults(flag_params());
    flag_params()->bg_mode = 2, flag_params()->zoom = 1.75F, flag_params()->hairs = 7;
    CHECK(flag_save(), "save");
    FILE *f = fopen(path, "r");
    char line[256];
    int bg_lines = 0, zoom_lines = 0;
    while (f && fgets(line, sizeof line, f)) bg_lines += !strncmp(line, "bg_mode", 7), zoom_lines += !strncmp(line, "zoom", 4);
    if (f) fclose(f);
    CHECK(bg_lines == 0 && zoom_lines == 1, "saved: %d bg_mode lines, %d zoom lines", bg_lines, zoom_lines);
    f = fopen(path, "a");
    fputs("bg_mode = 1\n", f), fclose(f);   // an older file
    flag_defaults(flag_params());
    flag_params()->bg_mode = 2;
    CHECK(flag_load(), "load");
    CHECK(flag_params()->bg_mode == 2, "the file's bg_mode line is ignored (%d)", flag_params()->bg_mode);
    CHECK(flag_params()->zoom == 1.75F && flag_params()->hairs == 7, "other keys round trip (%g, %d)", (double)flag_params()->zoom, flag_params()->hairs);
    remove(path);

    printf(s_fail ? "app_shellsong: %d FAILED\n" : "app_shellsong: ok\n", s_fail);
    return s_fail != 0;
}
