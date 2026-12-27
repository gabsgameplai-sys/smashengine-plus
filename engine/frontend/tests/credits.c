// frontend_credits — attribution cards (credits.h): the registry's order, replace and caps; the [[credit]] declarations (a TOML text,
// and theme.toml's own); the image hooks keyed by file name; songs.toml's url and credit; URLs only open through the installed opener.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "credits.h"
#include "theme.h"

static int s_fail;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); s_fail++; } } while (0)

static CreditCard card(const char *title)
{
    CreditCard c;
    memset(&c, 0, sizeof c);
    snprintf(c.title, sizeof c.title, "%s", title);
    return c;
}

static int s_opened;
static char s_url[256];
static bool opener(const char *url) { s_opened++, snprintf(s_url, sizeof s_url, "%s", url); return true; }

int main(void)
{
    setenv("SM_CREDIT_NO_OPEN", "", 1);
    unsetenv("SM_CREDIT_NO_OPEN");
    // --- the registry: newest first, an update keeps its place, a cap on what shows, "now" outside the stack ---
    credit_reset();
    const CreditCard *v[CREDIT_SHOW + 8];
    for (int i = 0; i < 6; i++) {
        char id[8];
        snprintf(id, sizeof id, "c%d", i);
        CreditCard c = card(id);
        CHECK(credit_push("theme", id, &c), "push %d", i);
    }
    s32 total = credit_stack(v, CREDIT_SHOW);
    CHECK(total == 6, "six held (%d)", (int)total);
    CHECK(!strcmp(v[0]->title, "c5") && !strcmp(v[1]->title, "c4") && !strcmp(v[CREDIT_SHOW - 1]->title, "c2"), "newest first, %d shown, +%d", CREDIT_SHOW, (int)(total - CREDIT_SHOW));
    CreditCard upd = card("c1 again");
    credit_push("theme", "c1", &upd);
    credit_stack(v, CREDIT_SHOW + 8);
    CHECK(!strcmp(v[4]->title, "c1 again"), "an update keeps its place (%s)", v[4]->title);
    u32 rev = credit_revision();
    credit_push("theme", "c1", &upd);
    CHECK(credit_revision() == rev, "the same push again is no change");
    CreditCard now = card("Song");
    now.now = true;
    credit_push("music", "now", &now);
    CHECK(credit_stack(v, CREDIT_SHOW) == 6 && credit_now() && !strcmp(credit_now()->title, "Song"), "the now-playing card is not in the stack");
    credit_push("css", "x", &(CreditCard){ .title = "from css" });
    credit_clear("theme");
    CHECK(credit_stack(v, 8) == 1 && !strcmp(v[0]->title, "from css"), "credit_clear drops one owner's cards only");
    credit_remove("css", "x");
    CHECK(credit_stack(v, 8) == 0 && credit_now(), "remove");
    CreditCard none;
    memset(&none, 0, sizeof none);
    CHECK(!credit_push("theme", "t", &none) && !credit_push("", "t", &upd) && !credit_push("theme", "", &upd), "no title, owner or id: refused");
    credit_reset();
    for (int i = 0; i < CREDIT_MAX; i++) {
        char id[8];
        snprintf(id, sizeof id, "%d", i);
        CHECK(credit_push("o", id, &upd), "push %d under the cap", i);
    }
    CHECK(!credit_push("o", "over", &upd), "past the cap: refused");

    // --- declarations from a text ---
    static const char kText[] =
        "name = \"x\"\n[[credit]]\ntitle = \"Pack\"   # a static card\nartist = \"A\"\nurl = \"https://example.org/p\"\nlicence = \"CC0\"\nlines = [\"one\", \"two\"]\n"
        "[other]\nurl = \"nope\"\n[[credit]]\nfor = \"shirt.png\"\ntitle = \"Shirt\"\nimage = \"c/shirt.png\"\nurls = [\"https://a.example/1\", \"https://b.example/2\"]\nnotes = \"n\"\n";
    CreditDecl d[CREDIT_DECL_MAX];
    char err[200];
    s32 n = credit_decl_parse(kText, d, CREDIT_DECL_MAX, err, sizeof err);
    CHECK(n == 2, "two blocks (%d: %s)", (int)n, err);
    CHECK(!strcmp(d[0].card.title, "Pack") && d[0].card.nurl == 1 && d[0].card.nlines == 2 && !strcmp(d[0].card.licence, "CC0") && !d[0].key[0], "block 0");
    CHECK(!strcmp(d[1].key, "shirt.png") && d[1].card.nurl == 2 && !strcmp(d[1].card.url[1], "https://b.example/2") && !strcmp(d[1].card.notes, "n"), "block 1");
    CHECK(credit_decl_parse("[[credit]]\ntitle = \"T\"\nurl = \"ftp://x\"\n", d, 4, err, sizeof err) < 0 && strstr(err, "line 3"), "a non-http url: %s", err);
    CHECK(credit_decl_parse("[[credit]]\nartist = \"A\"\n", d, 4, err, sizeof err) < 0, "no title: %s", err);

    // --- theme.toml reads the same blocks ---
    ThemeDef *td = calloc(1, sizeof *td);
    CHECK(theme_parse(td, "name = \"T\"\n[[credit]]\ntitle = \"Static\"\nlines = [\"a\"]\n[[credit]]\nfor = \"s.png\"\ntitle = \"S\"\nimage = \"i/s.png\"\nurl = \"https://example.org/s\"\n",
                      err, sizeof err) == 0 && td->ncredit == 2 && !strcmp(td->credit[1].key, "s.png") && td->credit[0].card.nlines == 1, "theme.toml [[credit]]: %s", err);
    CHECK(theme_parse(td, "name = \"T\"\n[[credit]]\ntitle = \"S\"\nbogus = \"x\"\n", err, sizeof err) < 0 && strstr(err, "unknown key in [[credit]]"), "unknown credit key: %s", err);
    free(td);

    // --- the hooks: static cards with the theme, keyed ones while their image shows ---
    credit_reset();
    n = credit_decl_parse(kText, d, CREDIT_DECL_MAX, err, sizeof err);
    credit_theme_set("/tmp/themes/weeb", d, n);
    CHECK(credit_stack(v, 8) == 1 && !strcmp(v[0]->title, "Pack"), "only the static card at first");
    CHECK(credit_image_show("css:p0", "/anywhere/else/shirt.png") && credit_stack(v, 8) == 2, "the image showing pushes its card (matched by file name)");
    credit_stack(v, 8);
    CHECK(!strcmp(v[0]->title, "Shirt") && !strcmp(v[0]->image, "/tmp/themes/weeb/c/shirt.png"), "its image is the declaring folder's: %s", v[0]->image);
    CHECK(!credit_image_show("css:p0", "other.png") && credit_stack(v, 8) == 1, "another image: the slot's card goes");
    credit_image_show("match", "shirt.png");
    credit_image_hide("match");
    CHECK(credit_stack(v, 8) == 1, "hide");
    CreditDecl esc = { .key = "", .card = card("Esc") };
    snprintf(esc.card.image, sizeof esc.card.image, "../../etc/passwd");
    credit_theme_set("/tmp/themes/weeb", &esc, 1);
    credit_stack(v, 8);
    CHECK(!v[0]->image[0], "an image leaving the folder is dropped");
    credit_theme_clear();
    CHECK(credit_stack(v, 8) == 0, "theme cleared");

    // --- songs.toml: url and credit, and the credit card from them ---
    SongLib *lib = calloc(1, sizeof *lib);
    CHECK(theme_songlib_parse(lib, "version = 1\n[song.a]\nfile = \"songs/a.ogg\"\ntitle = \"Tune\"\nartist = \"Band\"\nurl = \"https://example.org/tune\"\ncredit = \"Arr. X\"\n"
                                   "[track.\"melee:menu01\"]\ntitle = \"Menu\"\nurl = \"https://example.org/m\"\n", err, sizeof err) == 0, "songs.toml url/credit: %s", err);
    CreditCard sc;
    memset(&sc, 0, sizeof sc);
    CHECK(theme_songlib_song_credit(lib, "TUNE", "BAND", &sc) && sc.nurl == 1 && sc.nlines == 1 && !strcmp(sc.title, "Tune"), "a library song's card, matched as the shell's capitals hold it");
    memset(&sc, 0, sizeof sc);
    CHECK(theme_songlib_track_credit(lib, 1, "menu01", &sc) && sc.nurl == 1, "a game track's card");
    CHECK(theme_songlib_parse(lib, "version = 1\n[song.a]\nfile = \"songs/a.ogg\"\nurl = \"javascript:x\"\n", err, sizeof err) < 0, "a non-http url is refused");
    free(lib);

    // --- opening: only through the installed opener, only http(s) ---
    CHECK(!credit_open_url("https://example.org/x") && s_opened == 0, "no opener: nothing opens");
    credit_set_url_opener(opener);
    CHECK(credit_open_url("https://example.org/x") && s_opened == 1 && !strcmp(s_url, "https://example.org/x"), "the opener is called");
    CHECK(!credit_open_url("file:///etc/passwd") && !credit_open_url("javascript:alert(1)") && s_opened == 1, "only http and https");
    setenv("SM_CREDIT_NO_OPEN", "1", 1);
    CHECK(!credit_open_url("https://example.org/y") && s_opened == 1, "$SM_CREDIT_NO_OPEN: nothing opens");

    printf(s_fail ? "frontend_credits: %d FAILED\n" : "frontend_credits: ok\n", s_fail);
    return s_fail ? 1 : 0;
}
