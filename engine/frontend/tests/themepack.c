// frontend_themepack — the sound pack's parser (themepack.h): the committed MLG pack, the format's every key, and its errors with their line.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "themepack.h"

static int s_fail;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); s_fail++; } } while (0)

static const char kOk[] =
    "# a pack\n"
    "[music]\ncinematic = \"media/music/c.ogg\"   # the final blow\nvictory = \"media/music/v.ogg\"\n"
    "[image]\nhit_marker = \"media/img/h.png\"\n"
    "[[cue]]\non = \"hit\"\nfiles = [\"a.ogg\", \"b.ogg\"]\nchance = 0.1\ngain_db = -3.5\nreplace = false\ncooldown = 0.5\n"
    "[[cue]]\non = \"menu_accept\"\nfiles = [\n  \"a.ogg\",   # shared with the first\n  \"c.ogg\",\n]\nreplace = true\n"
    "[[cue]]\non = \"quickscope\"\nfiles = [\"q.ogg\"]\n";

static int parse(const char *t, char *err) { ThemePack *p = calloc(1, sizeof *p); err[0] = 0; int r = themepack_parse(p, t, err, 200); free(p); return r; }

int main(void)
{
    char err[200];
    ThemePack *p = calloc(1, sizeof *p);
    CHECK(themepack_parse(p, kOk, err, sizeof err) == 0, "a good pack parses: %s", err);
    CHECK(!strcmp(p->music_cinematic, "media/music/c.ogg") && !strcmp(p->music_victory, "media/music/v.ogg") && !strcmp(p->hit_marker, "media/img/h.png"), "music and image");
    CHECK(p->ncues == 3 && p->cue[0].on == PK_HIT && p->cue[0].nfiles == 2 && p->cue[0].chance == 0.1F && p->cue[0].gain_db == -3.5F && p->cue[0].cooldown == 0.5F && !p->cue[0].replace, "cue 0");
    CHECK(p->cue[1].on == PK_MENU_ACCEPT && p->cue[1].replace && p->cue[1].nfiles == 2 && p->cue[1].chance == 1.0F && p->cue[1].gain_db == 0.0F, "cue 1 (a multi-line array, defaults)");
    CHECK(p->nclips == 4 && p->cue[1].clip[0] == p->cue[0].clip[0], "a file named twice is one clip (%u)", (unsigned)p->nclips);
    CHECK(themepack_has(p, PK_HIT) && !themepack_has(p, PK_JUMP) && themepack_replaces(p, PK_MENU_ACCEPT) && !themepack_replaces(p, PK_HIT), "has / replaces");
    CHECK(themepack_next_cue(p, PK_HIT, 0) == 0 && themepack_next_cue(p, PK_HIT, 1) < 0 && themepack_next_cue(p, PK_QUICKSCOPE, 0) == 2, "next_cue");
    // every event name is accepted
    for (s32 i = 0; i < PK_EVENT_COUNT; i++) {
        char t[200];
        snprintf(t, sizeof t, "[[cue]]\non = \"%s\"\nfiles = [\"x.ogg\"]\n", kPackEventNames[i]);
        CHECK(parse(t, err) == 0, "event %s: %s", kPackEventNames[i], err);
    }
    // errors, with their line
    CHECK(parse("[[cue]]\non = \"nope\"\nfiles = [\"x.ogg\"]\n", err) && strstr(err, "line 2") && strstr(err, "event"), "an unknown event: %s", err);
    CHECK(parse("[music]\ncinematic = \"a.ogg\"\nvolume = 3\n", err) && strstr(err, "line 3"), "an unknown key: %s", err);
    CHECK(parse("[[cue]]\non = \"hit\"\nfiles = [\"x.ogg\"]\nloud = 1\n", err) && strstr(err, "line 4"), "an unknown cue key: %s", err);
    CHECK(parse("[nothing]\n", err) && strstr(err, "line 1"), "an unknown table: %s", err);
    CHECK(parse("[[cue]]\non = \"hit\"\nfiles = [\"../x.ogg\"]\n", err) && strstr(err, "line 3"), "a path out of the folder: %s", err);
    CHECK(parse("[[cue]]\non = \"hit\"\nfiles = [\"/abs.ogg\"]\n", err) && strstr(err, "line 3"), "an absolute path: %s", err);
    CHECK(parse("[[cue]]\non = \"hit\"\nchance = 2\nfiles = [\"x.ogg\"]\n", err) && strstr(err, "line 3"), "chance out of range: %s", err);
    CHECK(parse("\n\n[[cue]]\non = \"hit\"\n", err) && strstr(err, "line 3") && strstr(err, "files"), "a cue without files (reported at its table): %s", err);
    CHECK(parse("[[cue]]\nfiles = [\"x.ogg\"]\n[[cue]]\non = \"hit\"\nfiles = [\"y.ogg\"]\n", err) && strstr(err, "line 1") && strstr(err, "on"), "a cue without on: %s", err);
    CHECK(parse("on = \"hit\"\n", err) && strstr(err, "line 1"), "a key outside a table: %s", err);
    CHECK(parse("[[cue]]\non = hit\n", err) && strstr(err, "line 2"), "an unquoted string: %s", err);
    CHECK(parse("[[cue]]\non = \"hit\"\nfiles = [\"x.ogg\"]\nreplace = maybe\n", err) && strstr(err, "line 4"), "a bad bool: %s", err);
    // the committed pack
    char path[512];
    snprintf(path, sizeof path, "%s/data_night/themes/mlg/pack.toml", SM_SOURCE_DIR);
    FILE *f = fopen(path, "rb");
    if (f) {
        char *txt = calloc(1, 1 << 20);
        fread(txt, 1, (1 << 20) - 1, f);
        fclose(f);
        CHECK(themepack_parse(p, txt, err, sizeof err) == 0, "the MLG pack parses: %s", err);
        CHECK(p->ncues >= 20 && p->nclips >= 30 && p->music_victory[0] && p->hit_marker[0] && themepack_replaces(p, PK_MENU_ACCEPT) && themepack_has(p, PK_HIT), "the MLG pack's contents (%u cues, %u clips)", (unsigned)p->ncues, (unsigned)p->nclips);
        free(txt);
    }
    free(p);
    if (s_fail) return 1;
    printf("frontend_themepack: ok\n");
    return 0;
}
