// themelook.c — see themelook.h.
#include "themelook.h"

#include <stdio.h>
#include <string.h>

static const struct { const char *k; size_t off; } kStyleKeys[] = {
    { "trans_in_s", offsetof(CssStyle, trans_in_s) }, { "trans_out_s", offsetof(CssStyle, trans_out_s) },
    { "land_w", offsetof(CssStyle, land_w) }, { "lens_follow", offsetof(CssStyle, lens_follow) },
    { "lens_fade", offsetof(CssStyle, lens_fade) }, { "cell_gap", offsetof(CssStyle, cell_gap) },
    { "outline_w", offsetof(CssStyle, outline_w) }, { "empty_outline_w", offsetof(CssStyle, empty_outline_w) },
    { "outline_dim", offsetof(CssStyle, outline_dim) }, { "outline_lit", offsetof(CssStyle, outline_lit) },
    { "slice_tint", offsetof(CssStyle, slice_tint) }, { "name_scale", offsetof(CssStyle, name_scale) },
};
#define NSTYLE ((s32)(sizeof kStyleKeys / sizeof kStyleKeys[0]))

s32 css_style_key_count(void) { return NSTYLE; }
f32 *css_style_key_ptr(CssStyle *st, s32 i) { return (f32 *)((char *)st + kStyleKeys[i].off); }
const f32 *css_style_key_cptr(const CssStyle *st, s32 i) { return (const f32 *)((const char *)st + kStyleKeys[i].off); }

bool css_style_write_file(const CssStyle *st, u32 mask, const char *path, const char *what)
{
    FILE *f = fopen(path, "w");
    if (!f) return false;
    fprintf(f, "# %s (app/css/cssui.cpp \"Style\"; presentation only)\n", what);
    for (s32 i = 0; i < NSTYLE; i++)
        if (mask >> i & 1u) fprintf(f, "%s = %g\n", kStyleKeys[i].k, (double)*css_style_key_cptr(st, i));
    return fclose(f) == 0;
}

u32 css_style_read_file(CssStyle *st, const char *path)
{
    char line[256];
    u32 mask = 0;
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    while (fgets(line, sizeof line, f)) {
        char k[64];
        float v;
        if (line[0] == '#' || sscanf(line, " %63[a-z_] = %f", k, &v) != 2) continue;
        for (s32 i = 0; i < NSTYLE; i++)
            if (!strcmp(k, kStyleKeys[i].k)) *css_style_key_ptr(st, i) = (f32)v, mask |= 1u << i;
    }
    fclose(f);
    return mask;
}

static void apply(ThemeLook *t, CssLook *eff, CssStyle *est)
{
    *eff = t->glook;
    css_look_overlay(eff, &t->over);
    *est = t->gstyle;
    for (s32 i = 0; i < NSTYLE; i++)
        if (t->sset >> i & 1u) *css_style_key_ptr(est, i) = *css_style_key_cptr(&t->sover, i);
    t->snap_look = *eff;
    t->snap_style = *est;
}

static void read_theme(ThemeLook *t)
{
    char lp[560], sp[560], err[256];
    css_look_default(&t->over);
    css_style_default(&t->sover);
    t->sset = 0;
    if (!t->dir[0]) return;
    snprintf(lp, sizeof lp, "%s/look.toml", t->dir);
    snprintf(sp, sizeof sp, "%s/style.txt", t->dir);
    if (!css_look_load(&t->over, lp, err, sizeof err)) fprintf(stderr, "themelook: %s: %s (the rest applies)\n", lp, err);
    t->sset = css_style_read_file(&t->sover, sp);
}

static void read_global(ThemeLook *t)
{
    char err[256];
    if (!css_look_load(&t->glook, t->look_path, err, sizeof err)) fprintf(stderr, "themelook: %s: %s (the rest applies)\n", t->look_path, err);
    css_style_default(&t->gstyle);
    css_style_read_file(&t->gstyle, t->style_path);
}

void themelook_init(ThemeLook *t, const char *look_path, const char *style_path, CssLook *eff, CssStyle *est)
{
    memset(t, 0, sizeof *t);
    snprintf(t->look_path, sizeof t->look_path, "%s", look_path);
    snprintf(t->style_path, sizeof t->style_path, "%s", style_path);
    read_global(t);
    read_theme(t);
    apply(t, eff, est);
}

void themelook_set_theme(ThemeLook *t, const char *dir, const char *name, CssLook *eff, CssStyle *est)
{
    dir = dir ? dir : "";
    snprintf(t->dir, sizeof t->dir, "%s", dir);
    snprintf(t->name, sizeof t->name, "%s", dir[0] && name ? name : "");
    read_theme(t);
    apply(t, eff, est);
}

bool themelook_look_marked(const ThemeLook *t, s32 k) { return k >= 0 && css_look_is_set(&t->over, k); }
bool themelook_style_marked(const ThemeLook *t, s32 i) { return (t->sset >> i & 1u) != 0; }
bool themelook_look_differs(const ThemeLook *t, const CssLook *eff, s32 k) { return css_look_key_differs(eff, &t->glook, k); }
bool themelook_style_differs(const ThemeLook *t, const CssStyle *est, s32 i) { return *css_style_key_cptr(est, i) != *css_style_key_cptr(&t->gstyle, i); }

bool themelook_save_theme(ThemeLook *t, const CssLook *eff, const CssStyle *est, s32 which, char *err, size_t en)
{
    char lp[560], sp[560];
    if (!t->dir[0]) return snprintf(err, en, "no theme folder"), false;
    snprintf(lp, sizeof lp, "%s/look.toml", t->dir);
    snprintf(sp, sizeof sp, "%s/style.txt", t->dir);
    if (which & CSS_TH_LOOK) {
        CssLook d;
        css_look_diff(eff, &t->glook, &d);
        // (the game look tables aren't theme-specific: a theme file carries none)
        if (css_bits_any(&d.set)) {
            if (!css_look_save(&d, lp, err, en)) return false;
        } else {
            remove(lp);
        }
        t->over = d;
        t->snap_look = *eff;
    }
    if (which & CSS_TH_STYLE) {
        u32 m = 0;
        for (s32 i = 0; i < NSTYLE; i++)
            if (*css_style_key_cptr(est, i) != *css_style_key_cptr(&t->gstyle, i)) m |= 1u << i;
        if (m) {
            if (!css_style_write_file(est, m, sp, "this theme's style overrides")) return snprintf(err, en, "could not write %s", sp), false;
        } else {
            remove(sp);
        }
        t->sover = *est;
        t->sset = m;
        t->snap_style = *est;
    }
    return true;
}

bool themelook_save_global(ThemeLook *t, const CssLook *eff, const CssStyle *est, s32 which, char *err, size_t en)
{
    if (which & CSS_TH_LOOK) {
        CssLook ed;
        css_look_diff(eff, &t->snap_look, &ed);
        css_look_overlay(&t->glook, &ed);
        if (!css_look_save(&t->glook, t->look_path, err, en)) return false;
    }
    if (which & CSS_TH_STYLE) {
        for (s32 i = 0; i < NSTYLE; i++)
            if (*css_style_key_cptr(est, i) != *css_style_key_cptr(&t->snap_style, i)) *css_style_key_ptr(&t->gstyle, i) = *css_style_key_cptr(est, i);
        if (!css_style_write_file(&t->gstyle, (1u << NSTYLE) - 1u, t->style_path, "the character select view's style")) return snprintf(err, en, "could not save %s", t->style_path), false;
    }
    if (t->dir[0]) return themelook_save_theme(t, eff, est, which, err, en);
    if (which & CSS_TH_LOOK) t->snap_look = *eff;
    if (which & CSS_TH_STYLE) t->snap_style = *est;
    return true;
}

void themelook_reset(ThemeLook *t, s32 which, CssLook *eff, CssStyle *est)
{
    char lp[560], sp[560];
    if (t->dir[0]) {
        snprintf(lp, sizeof lp, "%s/look.toml", t->dir);
        snprintf(sp, sizeof sp, "%s/style.txt", t->dir);
        if (which & CSS_TH_LOOK) remove(lp);
        if (which & CSS_TH_STYLE) remove(sp);
    }
    read_theme(t);
    apply(t, eff, est);
}

void themelook_reload(ThemeLook *t, CssLook *eff, CssStyle *est)
{
    read_global(t);
    read_theme(t);
    apply(t, eff, est);
}
