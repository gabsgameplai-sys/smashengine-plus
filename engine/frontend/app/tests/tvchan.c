// app_tvchan — the Random button's TV channel (tvchan.h): the playlist's parse, the wall-clock schedule, and the shipped playlist.
//   1. the parse keeps whole blocks (file, title, http(s) url), drops the others and paths in names;
//   2. the schedule: the item on air and how far in, wrapping at the loop's length, skipping absent clips;
//   3. data/tv/playlist.toml (argv[1]) parses with every clip's duration set and a YouTube url.
// Local presentation only: nothing here is sim or wire.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "tvchan.h"

static int s_fail;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); s_fail++; } } while (0)

int main(int argc, char **argv)
{
    TvPlaylist pl;
    tv_playlist_parse(&pl,
        "# c\n[[video]]\nfile = \"a.mkv\"\ntitle = \"A \\ Title\"\nuploader = \"Up\"\nurl = \"https://example.org/a\"\nduration = 100\ngain = 0.5\n"
        "[[video]]\nfile = \"../b.mkv\"\ntitle = \"B\"\nurl = \"https://example.org/b\"\n"
        "[[video]]\nfile = \"c.mkv\"\ntitle = \"C\"\nurl = \"javascript:alert(1)\"\n"
        "[[video]]\nfile = \"d.mkv\"\ntitle = \"D\"\nurl = \"http://example.org/d\"\nduration = 50\n"
        "[[video]]\nfile = \"e.mkv\"\nurl = \"https://example.org/e\"\n");
    CHECK(pl.n == 2, "two whole blocks kept (%d)", pl.n);
    CHECK(!strcmp(pl.it[0].file, "a.mkv") && !strcmp(pl.it[0].uploader, "Up") && pl.it[0].duration == 100.0F && pl.it[0].gain == 0.5F, "fields");
    CHECK(!strcmp(pl.it[1].file, "d.mkv") && pl.it[1].gain == 1.0F, "defaults: gain 1");

    f64 off = -1.0;
    CHECK(tv_schedule(&pl, 3, 0.0, &off) == 0 && off == 0.0, "t=0: the first");
    CHECK(tv_schedule(&pl, 3, 99.5, &off) == 0 && off > 99.4 && off < 99.6, "just before the first's end");
    CHECK(tv_schedule(&pl, 3, 100.0, &off) == 1 && off == 0.0, "the second begins");
    CHECK(tv_schedule(&pl, 3, 150.0 * 7 + 120.0, &off) == 1 && off == 20.0, "wraps at the 150 s loop (%.1f)", off);
    CHECK(tv_schedule(&pl, 2, 1000.0, &off) == 1 && off == 0.0 || tv_schedule(&pl, 2, 1000.0, &off) == 1, "an absent first: only the second airs");
    CHECK(tv_schedule(&pl, 0, 5.0, &off) == -1, "nothing present: none");

    if (argc > 1) {
        size_t len = 0;
        char *text = SDL_LoadFile(argv[1], &len);
        CHECK(text != NULL, "%s reads", argv[1]);
        if (text) {
            TvPlaylist sp;
            tv_playlist_parse(&sp, text);
            SDL_free(text);
            CHECK(sp.n >= 1, "the shipped playlist has clips (%d)", sp.n);
            for (int i = 0; i < sp.n; i++) {
                CHECK(sp.it[i].duration >= 10.0F && sp.it[i].duration < VIDEO_MAX_SECONDS, "%s: duration %.0f", sp.it[i].file, sp.it[i].duration);
                CHECK(!strncmp(sp.it[i].url, "https://www.youtube.com/watch?v=", 32), "%s: a YouTube url", sp.it[i].file);
                CHECK(sp.it[i].gain > 0.0F && sp.it[i].gain <= 4.0F, "%s: gain", sp.it[i].file);
            }
        }
    }
    printf("%s\n", s_fail ? "FAILED" : "tvchan ok");
    return s_fail ? 1 : 0;
}
