// frontend_themeedit — the skin studio's theme writer (themeedit.h), no game data: rewriting a theme.toml's
// [[costume]] rules keeps every other byte (the name, the featured stages, sounds, props and their comments) and an
// unchanged rule's own text and comments; a changed rule is written plainly and parses back to what was set;
// rules reordered, removed and added; a theme without rules gets them at its end; a new theme's text parses.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "themeedit.h"

static int s_fail;
static void check(bool ok, const char *what)
{
    printf("%s: %s\n", ok ? "ok" : "FAIL", what);
    if (!ok) s_fail++;
}

static const char kTheme[] =
    "# Party: a test theme.\n"
    "name = \"Party\"\n"
    "background = \"rainbow\"\n"
    "\n"
    "[[featured]]\n"
    "stage = \"ssb64:dreamland\"\n"
    "\n"
    "# the clothes\n"
    "[[costume]]                     # pink clothes\n"
    "targets = [\"clothing\"]\n"
    "color = \"#ff70c0\"\n"
    "mode = \"natural\"\n"
    "\n"
    "[sounds]\n"
    "hit = \"boop.wav\"\n"
    "\n"
    "[[costume]]\n"
    "targets = [\"skin\", \"body\"]   # creatures too\n"
    "color = \"#2f6bff\"\n"
    "mode = \"force\"\n"
    "exclude = [\"mark.*\"]\n"
    "\n"
    "# props: stored\n"
    "[[props]]\n"
    "kind = \"sunglasses\"\n";

static ThemeDef s_a, s_b;

int main(void)
{
    char err[256];
    check(theme_parse(&s_a, kTheme, err, sizeof err) == 0 && s_a.ncostume == 2, "the test theme parses: two rules");
    // unchanged: the same rules in the same order keep the file's text (the rules gathered where the first was)
    s32 orig[2] = { 0, 1 };
    char *t = theme_costume_rewrite(kTheme, s_a.costume, orig, 2);
    check(t && strstr(t, "[[costume]]                     # pink clothes\n") && strstr(t, "# the clothes\n[[costume]]") &&
              strstr(t, "targets = [\"skin\", \"body\"]   # creatures too\n"),
          "unchanged rules keep their own text and comments");
    check(t && strstr(t, "# Party: a test theme.\nname = \"Party\"\nbackground = \"rainbow\"\n\n[[featured]]\nstage = \"ssb64:dreamland\"\n") &&
              strstr(t, "[sounds]\nhit = \"boop.wav\"\n") && strstr(t, "# props: stored\n[[props]]\nkind = \"sunglasses\"\n"),
          "everything else kept byte for byte");
    check(t && theme_parse(&s_b, t, err, sizeof err) == 0 && s_b.ncostume == 2 && theme_costume_equal(&s_b.costume[0], &s_a.costume[0]) &&
              theme_costume_equal(&s_b.costume[1], &s_a.costume[1]) && s_b.nfeatured == 1 && s_b.nsounds == 1 && s_b.nprops == 1,
          "and it parses to the same theme");
    char *t2 = t ? theme_costume_rewrite(t, s_b.costume, orig, 2) : NULL;
    check(t2 && !strcmp(t, t2), "rewriting the rewrite changes nothing");
    free(t), free(t2);

    // changed: the second rule's colour, then the two swapped
    ThemeCostume r[3];
    r[0] = s_a.costume[1], r[1] = s_a.costume[0];
    snprintf(r[0].color, sizeof r[0].color, "#00ff00");
    snprintf(r[0].mode, sizeof r[0].mode, "bold");
    r[0].keep_shading = false;
    s32 o2[2] = { -1, 0 };
    t = theme_costume_rewrite(kTheme, r, o2, 2);
    check(t && theme_parse(&s_b, t, err, sizeof err) == 0 && s_b.ncostume == 2 && !strcmp(s_b.costume[0].color, "#00ff00") &&
              !strcmp(s_b.costume[0].mode, "bold") && !s_b.costume[0].keep_shading && s_b.costume[0].nexclude == 1 &&
              theme_costume_equal(&s_b.costume[1], &s_a.costume[0]),
          "a changed rule written plainly, reordered, parses to what was set");
    check(t && strstr(t, "[[costume]]\ntargets = [\"skin\", \"body\"]\ncolor = \"#00ff00\"\nmode = \"bold\"\nkeep_shading = false\nexclude = [\"mark.*\"]\n"),
          "in the editor's form");
    check(t && !strstr(t, "# creatures too"), "(a rewritten rule's inline comment goes)");
    free(t);

    // removed: none left
    t = theme_costume_rewrite(kTheme, NULL, NULL, 0);
    check(t && !strstr(t, "costume") && !strstr(t, "# the clothes") && theme_parse(&s_b, t, err, sizeof err) == 0 && s_b.nprops == 1 &&
              s_b.nsounds == 1,
          "every rule removed (their comments with them), the rest kept");
    // added to a theme without rules: at its end
    ThemeCostume add = { 0 };
    add.ntargets = 1;
    snprintf(add.targets[0], 24, "hair");
    snprintf(add.color, sizeof add.color, "#ffd000");
    snprintf(add.mode, sizeof add.mode, "natural");
    add.keep_shading = true;
    char *t3 = t ? theme_costume_rewrite(t, &add, NULL, 1) : NULL;
    check(t3 && theme_parse(&s_b, t3, err, sizeof err) == 0 && s_b.ncostume == 1 && !strcmp(s_b.costume[0].targets[0], "hair") &&
              !strncmp(t3, t, strlen(t) - 1),
          "a rule added to a theme without any: after its text");
    free(t), free(t3);

    // a new theme
    t = theme_new_text("Studio Blue", &add, 1);
    check(t && theme_parse(&s_b, t, err, sizeof err) == 0 && !strcmp(s_b.name, "Studio Blue") && s_b.ncostume == 1, "a new theme's text parses");
    free(t);
    printf("%s\n", s_fail ? "FAILED" : "all ok");
    return s_fail ? 1 : 0;
}
