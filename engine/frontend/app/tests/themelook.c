// themelook.c — per-theme look and style overrides (app/css/themelook.h): a theme folder's look.toml / style.txt apply over the
// global files while it is active, switching restores the global values, the saves write only what differs. No GL.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "themelook.h"

static int fails;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "themelook.c:%d: %s\n", __LINE__, #c); fails++; } } while (0)

static void put(const char *path, const char *text)
{
    FILE *f = fopen(path, "w");
    if (f) fputs(text, f), fclose(f);
}
static bool exists(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0;
}

int main(int argc, char **argv)
{
    char root[512], gl[600], gs[600], da[600], db[600], p[700], err[200];
    snprintf(root, sizeof root, "%s/themelook_test", argc > 1 ? argv[1] : ".");
    mkdir(root, 0755);
    snprintf(da, sizeof da, "%s/a", root), snprintf(db, sizeof db, "%s/b", root);
    mkdir(da, 0755), mkdir(db, 0755);
    snprintf(gl, sizeof gl, "%s/look.toml", root), snprintf(gs, sizeof gs, "%s/style.txt", root);
    // global: fill_alpha 0.1; style missing (the defaults). Theme a: fill_alpha 0.42, a key the global leaves unset, outline_w 5.
    put(gl, "[tile]\nfill_alpha = 0.1\n");
    remove(gs);
    snprintf(p, sizeof p, "%s/look.toml", da);
    put(p, "[tile]\nfill_alpha = 0.42\n[name]\nalpha = 0.5\n");
    snprintf(p, sizeof p, "%s/style.txt", da);
    put(p, "# a\nouter = 1\ncell_gap = 0.8\noutline_w = 5\n");
    snprintf(p, sizeof p, "%s/look.toml", db);
    remove(p);
    snprintf(p, sizeof p, "%s/style.txt", db);
    remove(p);

    const s32 kfill = css_look_find("tile", "fill_alpha"), kalpha = css_look_find("name", "alpha");
    CssStyle def;
    css_style_default(&def);
    CssLook eff;
    CssStyle est;
    ThemeLook t;
    themelook_init(&t, gl, gs, &eff, &est);   // no theme: the global values (a missing style.txt is the defaults)
    CHECK(eff.fill_alpha == 0.1F && css_look_is_set(&eff, kfill) && !css_look_is_set(&eff, kalpha));
    CHECK(est.cell_gap == def.cell_gap && est.outline_w == def.outline_w);

    themelook_set_theme(&t, da, "A", &eff, &est);   // theme a: its keys on top
    CHECK(eff.fill_alpha == 0.42F && eff.name_alpha == 0.5F && css_look_is_set(&eff, kalpha));
    CHECK(est.cell_gap == 0.8F && est.outline_w == 5.0F && est.outline_dim == def.outline_dim);
    CHECK(themelook_look_marked(&t, kfill) && themelook_look_marked(&t, kalpha) && !themelook_look_marked(&t, css_look_find("tile", "gap")));
    CHECK(themelook_style_marked(&t, 5) && themelook_style_marked(&t, 6) && !themelook_style_marked(&t, 0));
    CHECK(themelook_look_differs(&t, &eff, kfill) && themelook_style_differs(&t, &est, 6));

    themelook_set_theme(&t, db, "B", &eff, &est);   // theme b has none: back to the global values, nothing left over
    CHECK(eff.fill_alpha == 0.1F && !css_look_is_set(&eff, kalpha) && est.cell_gap == def.cell_gap && est.outline_w == def.outline_w);
    CHECK(!themelook_look_marked(&t, kfill) && !themelook_look_differs(&t, &eff, kfill));

    themelook_set_theme(&t, da, "A", &eff, &est);   // and again: a's, then none at all
    CHECK(eff.fill_alpha == 0.42F && est.outline_w == 5.0F);
    themelook_set_theme(&t, "", "", &eff, &est);
    CHECK(eff.fill_alpha == 0.1F && est.outline_w == def.outline_w && !t.name[0]);

    // saving for theme b: only the edited keys, and the other theme is untouched
    themelook_set_theme(&t, db, "B", &eff, &est);
    eff.fill_alpha = 0.9F;
    est.name_scale = 1.5F;
    CHECK(themelook_look_differs(&t, &eff, kfill) && !themelook_look_marked(&t, kfill));
    CHECK(themelook_save_theme(&t, &eff, &est, CSS_TH_LOOK | CSS_TH_STYLE, err, sizeof err));
    CssLook r;
    snprintf(p, sizeof p, "%s/look.toml", db);
    CHECK(css_look_load(&r, p, err, sizeof err) && css_bits_count(&r.set) == 1 && css_look_is_set(&r, kfill) && r.fill_alpha == 0.9F);
    snprintf(p, sizeof p, "%s/style.txt", db);
    CssStyle rs = def;
    CHECK(css_style_read_file(&rs, p) == 1u << 11 && rs.name_scale == 1.5F);
    CHECK(themelook_look_marked(&t, kfill));
    themelook_set_theme(&t, da, "A", &eff, &est);
    CHECK(eff.fill_alpha == 0.42F && est.name_scale == def.name_scale);
    themelook_set_theme(&t, db, "B", &eff, &est);
    CHECK(eff.fill_alpha == 0.9F && est.name_scale == 1.5F);

    // saving for all themes writes only the keys edited since the theme was applied: b's overrides stay b's
    eff.name_alpha = 0.3F, css_look_mark(&eff, kalpha);
    CHECK(themelook_save_global(&t, &eff, &est, CSS_TH_LOOK, err, sizeof err));
    CssLook g;
    CHECK(css_look_load(&g, gl, err, sizeof err) && g.fill_alpha == 0.1F && g.name_alpha == 0.3F);
    snprintf(p, sizeof p, "%s/look.toml", db);
    CHECK(css_look_load(&r, p, err, sizeof err) && css_bits_count(&r.set) == 1 && css_look_is_set(&r, kfill));   // (name alpha now equals the global: not an override)
    themelook_set_theme(&t, "", "", &eff, &est);
    CHECK(eff.fill_alpha == 0.1F && eff.name_alpha == 0.3F);

    // reset: the theme's files go and its values with them
    themelook_set_theme(&t, db, "B", &eff, &est);
    themelook_reset(&t, CSS_TH_LOOK | CSS_TH_STYLE, &eff, &est);
    snprintf(p, sizeof p, "%s/look.toml", db);
    CHECK(!exists(p) && eff.fill_alpha == 0.1F && est.name_scale == def.name_scale);
    snprintf(p, sizeof p, "%s/style.txt", db);
    CHECK(!exists(p));
    // an edit back to the global value saves no override (and the file goes)
    themelook_set_theme(&t, da, "A", &eff, &est);
    eff.fill_alpha = 0.1F, eff.name_alpha = 0.3F;
    est.cell_gap = def.cell_gap, est.outline_w = def.outline_w;
    CHECK(themelook_save_theme(&t, &eff, &est, CSS_TH_LOOK | CSS_TH_STYLE, err, sizeof err));
    snprintf(p, sizeof p, "%s/look.toml", da);
    CHECK(!exists(p));
    snprintf(p, sizeof p, "%s/style.txt", da);
    CHECK(!exists(p));

    // a style file saved for all themes brings the global style.txt into being
    themelook_set_theme(&t, "", "", &eff, &est);
    est.cell_gap = 0.77F;
    CHECK(themelook_save_global(&t, &eff, &est, CSS_TH_STYLE, err, sizeof err) && exists(gs));
    themelook_init(&t, gl, gs, &eff, &est);
    CHECK(est.cell_gap == 0.77F);

    if (fails) return fprintf(stderr, "app_themelook: %d failures\n", fails), 1;
    printf("app_themelook: ok\n");
    return 0;
}
