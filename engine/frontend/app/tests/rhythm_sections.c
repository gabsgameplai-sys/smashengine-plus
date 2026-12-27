// app_rhythm_sections — the rhythm studio's section notes file (rhythm_sections.h): save, load, edit and save again; the edge cases (empty
// text, overlapping notes, a note past the song's end, a point note, unicode and escapes); hand-edited files (TOML's other string kinds,
// comments, CRLF, unknown keys and tables); the errors; the file removed when the last note goes.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "rhythm_sections.h"

static int fails;
#define CHECK(c, msg) do { if (!(c)) { printf("FAIL: %s\n", msg); fails++; } else printf("ok: %s\n", msg); } while (0)

static bool same(const RhSections *a, const RhSections *b)
{
    if (a->n != b->n) return false;
    for (s32 i = 0; i < a->n; i++)   // (the file keeps ms to 1e-3 s)
        if (fabs(a->v[i].start_ms - b->v[i].start_ms) > 0.5 || fabs(a->v[i].end_ms - b->v[i].end_ms) > 0.5 || strcmp(a->v[i].text, b->v[i].text))
            return false;
    return true;
}

static bool exists(const char *p)
{
    struct stat st;
    return stat(p, &st) == 0;
}

// The text parsed: its notes in *s, rc returned, the error in err.
static int parse(RhSections *s, const char *t, char *err)
{
    err[0] = 0;
    return rh_sections_parse(s, t, err, 200);
}

int main(void)
{
    char dir[] = "/tmp/rhythm_sections_XXXXXX";
    if (!mkdtemp(dir)) return printf("FAIL: no temp dir\n"), 1;
    char path[512], tmp[600];
    snprintf(path, sizeof path, "%s/notes.toml", dir);
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    char err[200];

    // --- a missing file: no notes
    RhSections s = { 0 }, r = { 0 };
    CHECK(rh_sections_load(&r, path, err, sizeof err) == 0 && r.n == 0, "a missing file is no notes");
    CHECK(rh_sections_save(&s, path, err, sizeof err) && !exists(path), "saving no notes writes no file");

    // --- the edge cases round-trip
    const char *uni = "コーラス: ダブルキック \xF0\x9F\xA5\x81 (Ünïcödé) — 鼓";
    const char *esc = "fill at 2:31\ntry lane 4\t\"quoted\" back\\slash # not a comment\x01 end";
    rh_sections_add(&s, 30000.0, 45000.0, "chorus: double kicks here");
    rh_sections_add(&s, 40000.0, 50000.0, "overlaps the chorus");      // overlapping
    rh_sections_add(&s, 40000.0, 50000.0, "the very same span");       // overlapping exactly
    rh_sections_add(&s, 12000.0, 12000.0, "a point note");
    rh_sections_add(&s, 60000.0, 61500.0, "");                         // empty text
    rh_sections_add(&s, 151250.0, 158000.0, esc);
    rh_sections_add(&s, 9999000.0, 9999500.0, "past the song's end");  // past any song's end: kept as written
    rh_sections_add(&s, 2000.0, 1000.0, uni);                          // end before start: swapped on adding
    CHECK(s.v[7].start_ms == 1000.0 && s.v[7].end_ms == 2000.0, "an end before the start is swapped");
    rh_sections_sort(&s);
    CHECK(s.v[0].start_ms == 1000.0 && s.v[1].start_ms == 12000.0 && !strcmp(s.v[3].text, "overlaps the chorus") && s.v[7].start_ms == 9999000.0,
          "sorted by start, equal spans keep their order");
    CHECK(rh_sections_save(&s, path, err, sizeof err) && exists(path) && !exists(tmp), "saved atomically (no .tmp left)");
    CHECK(rh_sections_load(&r, path, err, sizeof err) == 0, "loads back");
    CHECK(same(&s, &r), "the same notes, texts and spans (empty, overlapping, point, past the end, unicode, escapes)");
    {
        char *t = rh_sections_text(&s);
        CHECK(t && strstr(t, "format = 1") && strstr(t, "\\u0001") && strstr(t, "start = 151.250") && strstr(t, "\xF0\x9F\xA5\x81") && !strstr(t, "\n\"\n"),
              "the text: format, seconds, a control character escaped, UTF-8 as is");
        free(t);
    }

    // --- an edit: a text changed, a note moved and deleted, one added; saved and read again
    free(r.v[2].text);
    r.v[2].text = strdup("chorus (edited)\nsecond line");
    r.v[1].start_ms = 13000.0, r.v[1].end_ms = 14000.0;
    free(r.v[4].text);
    memmove(&r.v[4], &r.v[5], (size_t)(r.n - 5) * sizeof r.v[0]);
    r.n--;
    rh_sections_add(&r, 0.0, 0.0, "the very start");
    rh_sections_sort(&r);
    CHECK(rh_sections_save(&r, path, err, sizeof err), "the edit saves");
    RhSections r2 = { 0 };
    CHECK(rh_sections_load(&r2, path, err, sizeof err) == 0 && same(&r, &r2) && r2.n == 8 && r2.v[0].start_ms == 0.0, "the edit reads back");
    rh_sections_free(&r2);

    // --- the last note deleted: the file goes
    RhSections none = { 0 };
    CHECK(rh_sections_save(&none, path, err, sizeof err) && !exists(path), "no notes left removes the file");
    CHECK(rh_sections_load(&r2, path, err, sizeof err) == 0 && r2.n == 0, "and reads as no notes");

    // --- a hand-edited file
    const char *hand =
        "# by hand\r\n"
        "format = 1\r\n"
        "someday = \"a later key\"\r\n"
        "[[section]]   # the intro\r\n"
        "start = 1.5\r\n"
        "text = 'literal \\n stays'\r\n"
        "colour = 3\r\n"
        "\n"
        "[[ section ]]\n"
        "end = 4\n"
        "start = 9.25   # after its end: swapped\n"
        "text = \"\"\"\n"
        "two\n"
        "lines \\u00e9\\U0001F941\"\"\"\n"
        "[later_table]\n"
        "start = \"not ours\"\n"
        "[[section]]\n"
        "start = 20\n"
        "end = 21\n"
        "text = '''raw\\ \"x\"'''\n";
    CHECK(parse(&r2, hand, err) == 0 && r2.n == 3, "a hand-edited file parses");
    if (r2.n == 3) {
        CHECK(r2.v[0].start_ms == 1500.0 && r2.v[0].end_ms == 1500.0 && !strcmp(r2.v[0].text, "literal \\n stays"), "a missing end is a point note; literal strings");
        CHECK(r2.v[1].start_ms == 4000.0 && r2.v[1].end_ms == 9250.0 && !strcmp(r2.v[1].text, "two\nlines \xC3\xA9\xF0\x9F\xA5\x81"), "end before start swapped; multi-line and \\u / \\U");
        CHECK(!strcmp(r2.v[2].text, "raw\\ \"x\""), "multi-line literal strings; unknown tables and keys read past");
    }

    // --- the errors
    struct { const char *t, *what; } bad[] = {
        { "[[section]]\nstart = 1\ntext = \"open\n", "an unclosed string" },
        { "format = 2\n", "a newer format" },
        { "[[section]]\nstart = \"1\"\n", "a start that isn't a number" },
        { "[[section]]\ntext = \"no start\"\n", "a section without a start" },
        { "[[section]]\nstart = 1\ntext = \"bad \\q escape\"\n", "an unknown escape" },
        { "[[section]]\nstart = 1 2\n", "text after a value" },
        { "[[section\nstart = 1\n", "an unclosed table header" },
        { "just words\n", "not key = value" },
    };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        char m[160];
        const int rc = parse(&r2, bad[i].t, err);
        snprintf(m, sizeof m, "refused: %s (%s)", bad[i].what, err);
        CHECK(rc == -1 && r2.n == 0 && !strncmp(err, "line ", 5), m);
    }

    rh_sections_free(&s), rh_sections_free(&r), rh_sections_free(&r2);
    remove(tmp), remove(path), rmdir(dir);
    printf(fails ? "%d FAILED\n" : "all ok\n", fails);
    return fails ? 1 : 0;
}
