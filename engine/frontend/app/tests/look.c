// The character select's look (app/css/look.h, FRONTEND §3.13 "The look studio"): the defaults are today's look (the
// constants the drawing used, bakeport's per-game grade, the style's and the background's values), the look file's
// parse and write round trip, its errors, and the shipped data/css/look.toml (empty: the default look, exactly as a
// save of the default writes it). No GL, no game data.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bakeport.h"
#include "bg.h"
#include "look.h"

static int fails;
#define CHECK(c)                                                                 \
    do {                                                                         \
        if (!(c)) fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c), fails++; \
    } while (0)

static char *read_all(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *t = malloc((size_t)n + 1);
    size_t got = fread(t, 1, (size_t)n, f);
    fclose(f);
    t[got] = 0;
    return t;
}

static f32 key_f(const CssLook *l, const char *g, const char *n)
{
    s32 k = css_look_find(g, n);
    return k < 0 ? NAN : *(const f32 *)css_look_cptr(l, &kCssLookKeys[k]);
}

// Every key set to something other than its default (a float off the 1e-4 grid, a colour on the 8-bit one).
static void everything(CssLook *l)
{
    css_look_default(l);
    for (s32 i = 0; i < kCssLookKeyCount; i++) {
        const CssLookKey *k = &kCssLookKeys[i];
        void *p = css_look_ptr(l, k);
        switch (k->type) {
        case CSS_LK_F: *(f32 *)p = k->lo + (k->hi - k->lo) * (0.3137F + 0.011F * (f32)i); break;
        case CSS_LK_C:
            for (int j = 0; j < 3; j++) ((f32 *)p)[j] = (f32)((37 * i + 71 * j) % 256) / 255.0F;
            break;
        case CSS_LK_E: *(s32 *)p = (s32)k->hi; break;
        case CSS_LK_G:
            for (int j = 0; j < CSS_LOOK_GAMES; j++) ((f32 *)p)[j] = 0.123456F * (f32)(j + 1) + 0.1F;
            break;
        }
        css_look_mark(l, i);
    }
}

// The keys set.
static int popcount128(CssLookBits b) { return css_bits_count(&b); }

int main(int argc, char **argv)
{
    // --- the defaults: today's look ---
    CssLook d;
    css_look_default(&d);
    CHECK(!css_bits_any(&d.set));
    for (int g = 0; g < CSS_LOOK_GAMES; g++) CHECK(d.game_sat[g] == kBakeGameSat[g] && d.game_exp[g] == kBakeGameExp[g]);
    // the light preset untouched (x 1, + 0)
    CHECK(d.key == 1.0F && d.fill == 1.0F && d.ambient == 1.0F && d.rim == 1.0F && d.rim_power == 1.0F && d.ao == 1.0F && d.spec == 1.0F);
    CHECK(d.exposure == 1.0F && d.saturation == 1.0F && d.wrap == 0.0F && d.outline == 0.0F && d.knee == 0.0F);
    // the per-game light keys (outline, spec, ao, wrap, contrast, sss, skin, bounce) off: the default look's light is
    // the preset and bakeport's grade exactly, for every game and preset
    for (int g = 0; g < CSS_LOOK_GAMES; g++)
        for (int p = 0; p < BAKE_LIGHT_COUNT; p++) {
            BakeLight a, b;
            bakeport_light_preset(&a, p), bakeport_light_preset(&b, p);
            bakeport_light_game(&a, g);
            css_look_bake_light(&d, &b, g);
            CHECK(!memcmp(&a, &b, sizeof a));
            CHECK(b.contrast == 1.0F && b.sss == 0.0F && b.skin == 0.0F && b.bounce == 0.0F);
        }
    // the second fill and the face's softening: [bake] fill2 (x the preset's fill colour, its direction normalised), [grade] face
    {
        CssLook q;
        char err[128];
        css_look_default(&q);
        CHECK(q.fill2 == 0.0F && q.game_face[4] == 0.0F && q.game_fill2[4] == 1.0F);
        CHECK(css_look_parse(&q, "[bake]\nfill2 = 2\nfill2_x = 0\nfill2_y = 0\nfill2_z = -0.5\n[grade]\nface = [0, 0, 0, 0.5, 1]\n", err, sizeof err) == 0);
        BakeLight p0, l;
        bakeport_light_preset(&p0, BAKE_LIGHT_PORTRAIT), bakeport_light_preset(&l, BAKE_LIGHT_PORTRAIT);
        css_look_bake_light(&q, &l, 4);
        CHECK(l.face == 1.0F && fabsf(l.fill2_dir[2] + 1.0F) < 1e-6F && fabsf(l.fill2_col[1] - 2.0F * p0.fill_col[1]) < 1e-6F);
        bakeport_light_preset(&l, BAKE_LIGHT_PORTRAIT);
        css_look_bake_light(&q, &l, 3);
        CHECK(l.face == 0.5F);
    }
    // the ambient's halves and the key's and fill's turn and tilt ([bake] sky ground key_turn key_tilt fill_turn fill_tilt)
    {
        CssLook q;
        char err[128];
        css_look_default(&q);
        CHECK(q.sky == 1.0F && q.ground == 1.0F && q.key_turn == 0.0F && q.fill_tilt == 0.0F);
        CHECK(css_look_parse(&q, "[bake]\nsky = 0.5\nground = 2\nkey_turn = 180\nfill_tilt = 90\n", err, sizeof err) == 0);
        BakeLight p0, l;
        bakeport_light_preset(&p0, BAKE_LIGHT_PORTRAIT), bakeport_light_preset(&l, BAKE_LIGHT_PORTRAIT);
        css_look_bake_light(&q, &l, -1);
        CHECK(fabsf(l.sky[0] - 0.5F * p0.sky[0]) < 1e-6F && fabsf(l.ground[2] - 2.0F * p0.ground[2]) < 1e-6F);
        CHECK(fabsf(l.key_dir[0] + p0.key_dir[0]) < 1e-5F && fabsf(l.key_dir[1] - p0.key_dir[1]) < 1e-5F && fabsf(l.key_dir[2] + p0.key_dir[2]) < 1e-5F);
        CHECK(l.fill_dir[1] > 0.99F && l.fill_dir[1] < 1.0F);   // (straight up, held short of it)
        char *t = css_look_write(&q);
        CHECK(t && strstr(t, "\n[bake]\nsky = 0.5\nground = 2\nkey_turn = 180\nfill_tilt = 90\n"));
        free(t);
    }
    // the cell's backdrop (bakedart.c's downsample before the look), the tile's and the panels' constants (cssview.c)
    CHECK(d.backdrop == 1.0F && d.backdrop_dim == 0.78F && d.backdrop_fall == 0.30F && d.backdrop_lift == 0.05F);
    CHECK(d.fill_alpha == 0.0F && d.glass == 0.0F && d.art_zoom == 1.0F && d.border_alpha == 1.0F);
    CHECK(d.name_alpha == 0.9F && d.name_blend == CSS_LOOK_BLEND_CONTRAST && d.name_font == CSS_LOOK_FONT_RAJDHANI_BOLD && d.names == 1);
    CHECK(d.shadow_alpha == 0.8F && d.shadow_offset == 0.09F && d.shadow_ring == 1);
    CHECK(d.pop_shadow == 1.0F && d.pop_shadow_size == 20.0F && d.backing_mode == 1 && d.backing_tint == 0.0F && d.name_blend == CSS_LOOK_BLEND_CONTRAST);   // (the pop-out's shadow on by default, the band a cut-out, the ink by contrast)
    {
        CssLook q;
        char err[128];
        css_look_default(&q);
        CHECK(css_look_parse(&q, "[name]\nbacking_mode = \"cutout\"\nblend = \"contrast\"\n[tile]\npop_shadow = 0\n", err, sizeof err) == 0);
        CHECK(q.backing_mode == 1 && q.name_blend == CSS_LOOK_BLEND_CONTRAST && q.pop_shadow == 0.0F);
    }
    CHECK(d.panel_fill == 0.8F && d.panel_outline == 3.0F && d.panel_glow == 0.18F && d.random_fill == 0.82F);
    // the unset keys resolve to the background's and the style's values
    BgParams bg;
    bg_params_default(&bg);
    bg.comp_rim = 0.37F, bg.comp_grade = 0.61F, bg.comp_ishadow_size = 7.0F;   // (a preset's own)
    CssStyle st;
    css_style_default(&st);
    st.cell_gap = 0.9F, st.name_scale = 1.25F;
    CssLook r;
    css_look_resolve(&d, &bg, &st, &r);
    CHECK(r.comp_rim == 0.37F && r.grade == 0.61F && r.ishadow_size == 7.0F && r.black == bg.comp_black && r.white == bg.comp_white);
    CHECK(r.gamma == bg.comp_gamma && r.brightness == bg.comp_bright && r.contrast == bg.comp_contrast && r.duotone == bg.comp_duo);
    CHECK(r.ishadow == bg.comp_ishadow && r.ishadow_tint == bg.comp_ishadow_tint);
    CHECK(r.gap == 0.9F && r.name_size == 1.25F && r.outline_w == st.outline_w && r.empty_outline_w == st.empty_outline_w);
    CHECK(r.outline_dim == st.outline_dim && r.outline_lit == st.outline_lit && r.slice_tint == st.slice_tint);
    CHECK(!memcmp(r.border_color, bg.fg, sizeof bg.fg) && !memcmp(r.name_color, bg.fg, sizeof bg.fg));
    CHECK(!memcmp(r.fill_color, bg.paper, sizeof bg.paper) && !memcmp(r.shadow_color, bg.paper, sizeof bg.paper));
    f32 dark[3], mid[3], bright[3];
    css_look_palette(&bg, dark, mid, bright);
    CHECK(!memcmp(r.tone_dark, dark, sizeof dark) && !memcmp(r.tone_mid, bg.accent, sizeof mid) && !memcmp(r.tone_bright, bright, sizeof bright));
    CHECK(!memcmp(r.ishadow_color, dark, sizeof dark));   // (the shadow's colour was always the palette's darkest)
    CHECK(!memcmp(mid, bg.accent, sizeof mid));
    // the default palette (Abyss): darkest ink0 #020605, brightest light #d8fff0
    CHECK(fabsf(dark[0] - 2.0F / 255.0F) < 1e-6F && fabsf(bright[1] - 1.0F) < 1e-6F);
    // the table's fallbacks for BG and STYLE keys (no background or style to resolve against) are those defaults
    CssStyle sd;
    css_style_default(&sd);
    BgParams bd;
    bg_params_default(&bd);
    for (s32 i = 0; i < kCssLookKeyCount; i++) {
        const CssLookKey *k = &kCssLookKeys[i];
        if (k->src == CSS_LKS_BG) CHECK(k->def[0] == *(const f32 *)((const char *)&bd + k->src_off));
        if (k->src == CSS_LKS_STYLE) CHECK(k->def[0] == *(const f32 *)((const char *)&sd + k->src_off));
    }
    css_look_resolve(&d, NULL, NULL, &r);
    CHECK(r.comp_rim == bd.comp_rim && r.gap == sd.cell_gap && r.name_size == sd.name_scale);
    // a set key wins over its source
    CssLook s = d;
    s.comp_rim = 1.5F, css_look_mark(&s, css_look_find("composite", "rim"));
    css_look_resolve(&s, &bg, &st, &r);
    CHECK(r.comp_rim == 1.5F && r.grade == 0.61F);

    // --- the text: empty, round trips ---
    CssLook p;
    char err[256];
    css_look_default(&p);
    CHECK(css_look_parse(&p, "", err, sizeof err) == 0 && css_look_equal(&p, &d));
    char *t = css_look_write(&d);
    CHECK(t && !strstr(t, "\n["));   // (the header alone)
    css_look_default(&p);
    CHECK(css_look_parse(&p, t, err, sizeof err) == 0 && css_look_equal(&p, &d));
    CssLook all;
    everything(&all);
    char *ta = css_look_write(&all);
    css_look_default(&p);
    CHECK(css_look_parse(&p, ta, err, sizeof err) == 0);
    if (!css_look_equal(&p, &all)) fprintf(stderr, "round trip:\n%s\n(%s)\n", ta, err);
    CHECK(css_look_equal(&p, &all));
    char *tb = css_look_write(&p);
    CHECK(tb && !strcmp(ta, tb));   // written again, the same bytes
    free(tb);
    // a partial look: only what is set is written; the rest stays unset
    s = d;
    s.name_blend = CSS_LOOK_BLEND_SCREEN, css_look_mark(&s, css_look_find("name", "blend"));
    s.ishadow = 0.25F, css_look_mark(&s, css_look_find("composite", "inner_shadow"));
    char *tp = css_look_write(&s);
    CHECK(strstr(tp, "\n[name]\nblend = \"screen\"\n") && strstr(tp, "\n[composite]\ninner_shadow = 0.25\n") && !strstr(tp, "\n[tile]\n"));
    css_look_default(&p);
    CHECK(css_look_parse(&p, tp, err, sizeof err) == 0 && css_look_equal(&p, &s) && css_bits_eq(&p.set, &s.set));
    free(tp);
    // hand-written: comments, spacing, a colour as three floats, an enum as its number, the per-game array
    css_look_default(&p);
    CHECK(css_look_parse(&p,
                         "# a comment\n[bake]\n  exposure=1.25   # brighter\n[tile]\nfill_color = [0.5, 0.25, 1]\nfill_alpha = 0.4\n"
                         "[name]\nfont = 1\ncolor = \"#FF8000\"\n[grade]\nsaturation = [1, 1, 1, 1, 1]\n",
                         err, sizeof err) == 0);
    CHECK(p.exposure == 1.25F && p.fill_color[1] == 0.25F && p.fill_alpha == 0.4F && p.name_font == CSS_LOOK_FONT_TITLE);
    CHECK(p.name_color[0] == 1.0F && p.name_color[1] == 128.0F / 255.0F && p.name_color[2] == 0.0F && p.game_sat[4] == 1.0F);
    CHECK(key_f(&p, "bake", "exposure") == 1.25F && popcount128(p.set) == 6);

    // the roster region (the three game themes' [roster] table): enums by name, a round trip through the writer
    css_look_default(&p);
    CHECK(p.roster_on == 0 && p.roster_mode == 0 && p.roster_shape == 0 && p.roster_tint == 0.5F);
    CHECK(css_look_parse(&p, "[roster]\non = \"on\"\nmode = \"theme\"\nshape = \"rect\"\ntint = 0.4\nline = 2\ncolor = \"#FF0000\"\n", err, sizeof err) == 0);
    CHECK(p.roster_on == 1 && p.roster_mode == 1 && p.roster_shape == 1 && p.roster_tint == 0.4F && p.roster_line == 2.0F && p.roster_color[0] == 1.0F);
    {
        char *tr = css_look_write(&p);
        CssLook r;
        css_look_default(&r);
        CHECK(tr && strstr(tr, "\n[roster]\non = \"on\"\n") && css_look_parse(&r, tr, err, sizeof err) == 0 && css_look_equal(&r, &p));
        free(tr);
    }
    // its blend mode, the masked background's extent and the layer: defaults (normal, cells, over), names, a round trip, a bad name refused
    css_look_default(&p);
    CHECK(p.roster_bmode == CSS_ROSTER_BM_NORMAL && p.roster_window == CSS_ROSTER_WIN_CELLS && p.roster_layer == 0);
    CHECK(css_look_parse(&p, "[roster]\nblend_mode = \"soft_light\"\nwindow = \"region\"\nlayer = \"under\"\n", err, sizeof err) == 0);
    CHECK(p.roster_bmode == CSS_ROSTER_BM_SOFT_LIGHT && p.roster_window == CSS_ROSTER_WIN_REGION && p.roster_layer == 1);
    CHECK(css_look_parse(&p, "[roster]\nblend_mode = \"difference\"\nwindow = \"off\"\n", err, sizeof err) == 0);
    CHECK(p.roster_bmode == CSS_ROSTER_BM_DIFFERENCE && p.roster_window == CSS_ROSTER_WIN_OFF);
    {
        char *tr = css_look_write(&p);
        CssLook r;
        css_look_default(&r);
        CHECK(tr && strstr(tr, "blend_mode = \"difference\"") && strstr(tr, "window = \"off\"") && css_look_parse(&r, tr, err, sizeof err) == 0 && css_look_equal(&r, &p));
        free(tr);
    }
    {
        CssLook q;
        css_look_default(&q);
        CHECK(css_look_parse(&q, "[roster]\nblend_mode = \"sparkle\"\n", err, sizeof err) != 0 && q.roster_bmode == CSS_ROSTER_BM_NORMAL);
    }

    // [colors]: the select screen's accent as a game's colour (the games page's: SSB64 red, Melee violet)
    css_look_default(&p);
    CHECK(css_look_parse(&p, "[colors]\naccent_game = \"melee\"\n", err, sizeof err) == 0 && p.accent_game == 2);
    {
        f32 c0[3], c1[3];
        css_game_accent(0, c0), css_game_accent(1, c1);
        CHECK(c0[0] > 0.9F && c0[1] < 0.5F && c0[2] < 0.5F && c1[2] > c1[1] && c1[0] > c1[1]);
    }

    // the players' boxes and cursors (2026-12-29): the defaults keep the boxes and the glows as they were, the cursor a triangle and its locked
    // size up from 0.6; enums by name; keys past the 128th bit set, written and read back
    css_look_default(&p);
    CHECK(p.glow_blend == CSS_ROSTER_BM_NORMAL && p.glow_strength == 0.0F && p.glow_gain == 1.0F && p.emblem_blend == CSS_ROSTER_BM_NORMAL &&
          p.emblem_strength == 0.0F && p.box_fill == CSS_BOX_FILL_PAPER && p.box_alpha == 0.8F && p.box_color[0] == 1.0F && p.box_color[2] == 1.0F);
    CHECK(p.cursor_shape == CSS_CURSOR_TRIANGLE && p.cursor_locked == 0.8F && p.cursor_edge == 2.2F && p.cursor_edge_color[0] == 0.0F &&
          p.token_text == CSS_TOKEN_TEXT_BLACK);
    CHECK(kCssLookKeyCount > 128 && css_look_find("cursor", "token_text") >= 128);
    CHECK(css_look_parse(&p,
                         "[panel]\nglow_blend = \"screen\"\nglow_strength = 0.75\nglow_gain = 2\nemblem_blend = \"overlay\"\nemblem_strength = 0.5\n"
                         "box_fill = \"none\"\nbox_color = \"#FF8000\"\nbox_alpha = 0.3\n[cursor]\nshape = \"arrow\"\nedge = 1\nlocked_size = 1.2\n"
                         "token_text = \"auto\"\n",
                         err, sizeof err) == 0);
    CHECK(p.glow_blend == CSS_ROSTER_BM_SCREEN && p.glow_strength == 0.75F && p.glow_gain == 2.0F && p.emblem_blend == CSS_ROSTER_BM_OVERLAY &&
          p.emblem_strength == 0.5F && p.box_fill == CSS_BOX_FILL_NONE && p.box_color[0] == 1.0F && p.box_alpha == 0.3F);
    CHECK(p.cursor_shape == CSS_CURSOR_ARROW && p.cursor_edge == 1.0F && p.cursor_locked == 1.2F && p.token_text == CSS_TOKEN_TEXT_AUTO);
    CHECK(popcount128(p.set) == 12 && css_look_is_set(&p, css_look_find("cursor", "token_text")));
    {
        char *tw = css_look_write(&p);
        CssLook r;
        css_look_default(&r);
        CHECK(tw && strstr(tw, "\n[cursor]\nshape = \"arrow\"\n") && strstr(tw, "box_fill = \"none\"") && css_look_parse(&r, tw, err, sizeof err) == 0 &&
              css_look_equal(&r, &p) && css_bits_eq(&r.set, &p.set));
        free(tw);
        // the theme overrides past bit 128: a diff holds only them, an overlay puts them back, a reset clears the bit
        CssLook base, d;
        css_look_default(&base);
        css_look_diff(&p, &base, &d);
        CHECK(css_bits_eq(&d.set, &p.set) && d.token_text == CSS_TOKEN_TEXT_AUTO);
        css_look_overlay(&base, &d);
        CHECK(css_look_equal(&base, &p));
        const s32 kt = css_look_find("cursor", "token_text");
        css_look_reset_key(&base, kt);
        CHECK(!css_look_is_set(&base, kt) && base.token_text == CSS_TOKEN_TEXT_BLACK && css_look_key_differs(&base, &p, kt));
    }
    {
        CssLook q;
        css_look_default(&q);
        CHECK(css_look_parse(&q, "[cursor]\nshape = \"star\"\n[panel]\nbox_fill = \"glass\"\n", err, sizeof err) == 2 && q.cursor_shape == CSS_CURSOR_TRIANGLE &&
              q.box_fill == CSS_BOX_FILL_PAPER && !css_bits_any(&q.set));
    }

    // --- errors: reported, skipped, the rest applies ---
    css_look_default(&p);
    s32 bad = css_look_parse(&p,
                             "[bake]\nexposure = 2\nnope = 1\n[weird]\nkey = 1\n[name]\nblend = \"sparkle\"\nalpha = x\nsize = 1.5\n"
                             "[grade]\nexposure = [1, 2]\n[composite]\ntone_mid = \"#12345\"\nrim\n",
                             err, sizeof err);
    CHECK(bad == 8);
    CHECK(strstr(err, "line 3") && strstr(err, "bake.nope"));
    CHECK(p.exposure == 2.0F && p.name_size == 1.5F && p.name_blend == CSS_LOOK_BLEND_CONTRAST && p.game_exp[1] == kBakeGameExp[1]);
    CHECK(popcount128(p.set) == 2);

    // --- equality: the set keys; the bake part by what applies ---
    s = d;
    s.exposure = 1.0F, css_look_mark(&s, css_look_find("bake", "exposure"));   // set to its default
    CHECK(!css_look_equal(&s, &d) && css_look_bake_equal(&s, &d));
    s.exposure = 1.1F;
    CHECK(!css_look_bake_equal(&s, &d));
    s = d;
    s.glass = 0.5F, css_look_mark(&s, css_look_find("tile", "glass"));   // not a composite-time key
    CHECK(css_look_bake_equal(&s, &d));
    s = d;
    s.backdrop = 0.0F, css_look_mark(&s, css_look_find("tile", "backdrop"));
    CHECK(!css_look_bake_equal(&s, &d));
    // the reset: a group back to its defaults, unset
    s = all;
    css_look_reset_group(&s, "name");
    for (s32 i = 0; i < kCssLookKeyCount; i++)
        if (!strcmp(kCssLookKeys[i].group, "name")) CHECK(!css_look_is_set(&s, i));
    CHECK(s.name_alpha == 0.9F && s.name_blend == CSS_LOOK_BLEND_CONTRAST && css_look_is_set(&s, css_look_find("panel", "glow")));

    // --- the game look ([game.<game>], meshlook.h): defaults change nothing, round trips, errors ---
    {
        GameLookG gd;
        game_look_default_g(&gd);
        CHECK(gd.set == 0 && gd.exposure == 1.0F && gd.contrast == 1.0F && gd.gamma == 1.0F && gd.saturation == 1.0F);
        CHECK(gd.temperature == 0.0F && gd.tint == 0.0F && gd.black == 0.0F && gd.white == 1.0F && gd.key == 1.0F && gd.ambient == 1.0F);
        CHECK(gd.rim == 1.0F && gd.spec == 1.0F && gd.ao == 1.0F && gd.wrap == 0.0F && gd.lut == 1.0F && gd.lut_gain == 1.0F && gd.time == -1.0F);
        CHECK(gd.ambient_color[0] == 1.0F && gd.ambient_color[2] == 1.0F && gd.rim_color[1] == 1.0F);
        for (s32 g = 0; g < GAME_LOOK_GAMES; g++) CHECK(!memcmp(&d.game.g[g], &gd, sizeof gd));
        MeshLook ml;
        game_look_mesh(&gd, &ml);   // the shaders' side: off, and the identity if it were on
        CHECK(!ml.on && ml.grade[0] == 1.0F && ml.grade[2] == 1.0F && ml.grade2[0] == 1.0F && ml.grade2[1] == 1.0F);
        CHECK(ml.wb[0] == 1.0F && ml.wb[1] == 1.0F && ml.wb[2] == 1.0F && ml.light[0] == 1.0F && ml.light[3] == 0.0F && ml.lut[1] == 1.0F);
        GameLookG kc = gd;   // a light gain alone stays off the shader (models.c scales the lights)
        kc.key = 1.5F, kc.set |= 1u << game_look_find("key");
        game_look_mesh(&kc, &ml);
        CHECK(!ml.on);
        kc.set |= 1u << game_look_find("lut");
        game_look_mesh(&kc, &ml);
        CHECK(ml.on);
        // every key of every game set, written, read back: the same look, the same bytes
        CssLook gl;
        css_look_default(&gl);
        for (s32 g = 0; g < GAME_LOOK_GAMES; g++)
            for (s32 i = 0; i < kGameLookKeyCount; i++) {
                const GameLookKey *k = &kGameLookKeys[i];
                f32 *v = (f32 *)((char *)&gl.game.g[g] + k->off);
                if (k->type == GLK_C)
                    for (int j = 0; j < 3; j++) v[j] = (f32)((31 * i + 53 * j + 7 * g) % 256) / 255.0F;
                else
                    v[0] = k->lo + (k->hi - k->lo) * (0.2713F + 0.013F * (f32)i + 0.05F * (f32)g);
                gl.game.g[g].set |= 1u << i;
            }
        char *tg = css_look_write(&gl);
        CHECK(tg && strstr(tg, "\n[game.ssb64]\nexposure = ") && strstr(tg, "\n[game.ultimate]\n") && strstr(tg, "ambient_color = \"#"));
        css_look_default(&p);
        CHECK(css_look_parse(&p, tg, err, sizeof err) == 0 && css_look_equal(&p, &gl));
        char *tg2 = css_look_write(&p);
        CHECK(tg2 && !strcmp(tg, tg2));
        free(tg), free(tg2);
        // a look with a game key differs; the CSS composite-time keys alone are compared by bake_equal (bakedart restamps per game)
        CssLook one = d;
        one.game.g[4].lut = 0.5F, one.game.g[4].set |= 1u << game_look_find("lut");
        CHECK(!css_look_equal(&one, &d) && css_look_bake_equal(&one, &d));   // (bakedart restamps that game alone)
        // hand-written, with the CSS tables around it; errors in a game table reported, the rest applied
        css_look_default(&p);
        CHECK(css_look_parse(&p, "[game.sm4sh]\ntime = 1200\nrim_color = [1, 0.5, 0.25]\n[bake]\nexposure = 1.5\n[game.melee]\nkey = 2\n", err,
                             sizeof err) == 0);
        CHECK(p.game.g[3].time == 1200.0F && p.game.g[3].rim_color[1] == 0.5F && p.exposure == 1.5F && p.game.g[1].key == 2.0F);
        CHECK(p.game.g[3].set == ((1u << game_look_find("time")) | (1u << game_look_find("rim_color"))) && p.game.g[0].set == 0);
        css_look_default(&p);
        bad = css_look_parse(&p, "[game.brawl]\nexposure = 2\nsparkle = 1\nrim_color = \"#12\"\n[game.n64]\nkey = 1\n", err, sizeof err);
        CHECK(bad == 4 && p.game.g[2].exposure == 2.0F && p.game.g[2].set == 1u);
        CHECK(strstr(err, "game.brawl.sparkle") != NULL);
        // the current look (the match renderer's): set, its generation moves only on a change
        u64 g0 = game_look_gen();
        game_look_set_current(&gl.game);
        CHECK(game_look_gen() != g0 && game_look_equal(game_look_current(), &gl.game));
        u64 g1 = game_look_gen();
        game_look_set_current(&gl.game);
        CHECK(game_look_gen() == g1);
        game_look_set_current(NULL);
        CHECK(game_look_equal(game_look_current(), &d.game));
    }

    // --- the shipped file (the user's look, tuned in the look studio): it parses, and is exactly what a save of it writes ---
    if (argc > 1) {
        char *f = read_all(argv[1]);
        CHECK(f != NULL);
        if (f) {
            css_look_default(&p);
            CHECK(css_look_parse(&p, f, err, sizeof err) == 0);
            char *w = css_look_write(&p);
            if (w && strcmp(f, w)) fprintf(stderr, "the shipped %s isn't what a save of it writes:\n%s", argv[1], w);
            CHECK(w && !strcmp(f, w));
            free(w);
            CHECK(css_look_load(&p, argv[1], err, sizeof err));
            free(f);
        }
    }
    CHECK(css_look_load(&p, "/nonexistent/look.toml", err, sizeof err) && !css_bits_any(&p.set));   // missing: the default look
    free(t), free(ta);
    if (fails) return fprintf(stderr, "app_look: %d failures\n", fails), 1;
    printf("app_look: ok (%d keys)\n", (int)kCssLookKeyCount);
    return 0;
}
