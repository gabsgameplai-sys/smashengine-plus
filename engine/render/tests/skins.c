// render_skins — the texture labels and the theme recolour (skinlabel.h, FRONTEND §3.18) on synthetic fighters,
// no game data: the shipped taxonomy and species table parse; OKLab round trips; the labeller is deterministic
// (two runs, the same bytes) and labels a made-up fighter as expected (skin, clothing, a kept emblem, eyes); its
// serialization round trips; the transforms keep lightness and each pixel's offset, land the mean on the rule's
// colour, respect identity labels, natural mode's observed range and the species' "skin" -> body mapping.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "skinbuild.h"
#include "skinlabel.h"
#include "sm_assets.h"

static int s_fail;
static void check(bool ok, const char *what)
{
    printf("%s: %s\n", ok ? "ok" : "FAIL", what);
    if (!ok) s_fail++;
}

// --- a made-up fighter: two textures, four costumes ---------------------------------------------------------
#define TW 64
// "def" texture: the left half one island (a shirt: red, blue, green, yellow by costume, with a white emblem that
// never changes), the right half another (trousers: dark grey in every costume).
// "skin" texture: one island, a skin tone in every costume, with a dark red mouth corner.
static void paint(u8 *px, u32 x0, u32 y0, u32 x1, u32 y1, const u8 rgb[3])
{
    for (u32 y = y0; y < y1; y++)
        for (u32 x = x0; x < x1; x++) {
            u8 *p = px + ((size_t)y * TW + x) * 4;
            // a little texture: lightness ripples (the offsets the recolour must keep)
            int d = (int)((x * 7 + y * 13) % 9) - 4;
            for (int k = 0; k < 3; k++) {
                int v = rgb[k] + d * 2;
                p[k] = (u8)(v < 0 ? 0 : v > 255 ? 255 : v);
            }
            p[3] = 255;
        }
}

static const u8 kShirt[4][3] = { { 200, 30, 30 }, { 30, 60, 200 }, { 40, 170, 60 }, { 220, 200, 40 } };

static void make_def(u8 *px, int c)
{
    memset(px, 0, TW * TW * 4);
    paint(px, 0, 0, TW / 2, TW, kShirt[c]);
    static const u8 white[3] = { 240, 240, 235 }, grey[3] = { 60, 60, 64 };
    paint(px, 4, 4, 10, 10, white);       // the emblem: 36 of the shirt's 2048 texels
    paint(px, TW / 2, 0, TW, TW, grey);
}

static void make_skin(u8 *px)
{
    memset(px, 0, TW * TW * 4);
    static const u8 tone[3] = { 230, 180, 140 }, mouth[3] = { 110, 20, 30 };
    paint(px, 0, 0, TW, TW, tone);
    paint(px, 50, 50, 64, 64, mouth);
}

// Two triangles per rectangle (u0, v0)-(u1, v1).
static void quad(f32 *uv, f32 u0, f32 v0, f32 u1, f32 v1)
{
    const f32 q[12] = { u0, v0, u1, v0, u1, v1, u0, v0, u1, v1, u0, v1 };
    memcpy(uv, q, sizeof q);
}

static u8 *label_fighter(const SkTaxonomy *t, SkSpecies sp, size_t *len, SkLabels *keep)
{
    static u8 def[4][TW * TW * 4], skin[TW * TW * 4];
    for (int c = 0; c < 4; c++) make_def(def[c], c);
    make_skin(skin);
    f32 uv_shirt[12], uv_trou[12], uv_skin[12];
    quad(uv_shirt, 0.0F, 0.0F, 0.45F, 1.0F);   // (two islands: apart in UV space)
    quad(uv_trou, 0.55F, 0.0F, 1.0F, 1.0F);
    quad(uv_skin, 0.0F, 0.0F, 1.0F, 1.0F);
    u8 z_torso[2] = { SK_ZONE_TORSO, SK_ZONE_TORSO }, z_leg[2] = { SK_ZONE_LEG, SK_ZONE_LEG }, z_head[2] = { SK_ZONE_HEAD, SK_ZONE_HEAD };
    SkDrawIn ddef[2] = { { "Test_Body", "def_test_001", 2, uv_shirt, z_torso, 0 }, { "Test_Legs", "def_test_001", 2, uv_trou, z_leg, 0 } };
    SkDrawIn dskin[1] = { { "Test_FaceN", "skin_test_001", 2, uv_skin, z_head, SK_DRAW_SSS } };
    SkLabels l;
    sk_labels_init(&l, sp);
    static SkTexIn in;
    memset(&in, 0, sizeof in);
    in.name = "def_test_001_col", in.ndraws = 2, in.draws = ddef, in.ncost = 4;
    for (int c = 0; c < 4; c++) in.img[c] = (SkImage){ TW, TW, def[c] }, in.costume[c] = (s16)c;
    bool ok = sk_label_texture(&l, t, NULL, &in);
    memset(&in, 0, sizeof in);
    in.name = "skin_test_001_col", in.ndraws = 1, in.draws = dskin, in.ncost = 4;
    for (int c = 0; c < 4; c++) in.img[c] = (SkImage){ TW, TW, skin }, in.costume[c] = (s16)c;
    ok &= sk_label_texture(&l, t, NULL, &in);
    sk_labels_finish(&l);
    SmWriter w = { 0 };
    sk_labels_write(&l, &w);
    *len = w.len;
    if (keep) *keep = l;
    else sk_labels_free(&l);
    return ok ? w.buf : (free(w.buf), NULL);
}

static u8 label_at(const SkLabels *l, u32 tex, u32 x, u32 y)
{
    const SkTexMap *m = &l->tex[tex];
    u8 r = m->ids[(y * m->h / TW) * m->w + x * m->w / TW];
    return r ? l->reg[r].label : 0;
}

static u8 region_at(const SkLabels *l, u32 tex, u32 x, u32 y)
{
    const SkTexMap *m = &l->tex[tex];
    return m->ids[(y * m->h / TW) * m->w + x * m->w / TW];
}

// --- the other games' models through skinbuild.h -------------------------------------------------------------------
// Synthetic costume models shaped as each game's labeller sees them (skinbuild.h SkbModelIn): an N64 model (SSB64:
// a colour-indexed texture decoded through each costume's palette, a primitive-coloured draw, an unlit vertex-coloured
// draw), a GameCube one (Melee: a TEV colour constant), a Wii one (Brawl: named textures and materials) and a Wii U
// one (Smash 4: an iris layer, map 1, over the eye white, map 0). Three costumes each.

static RmVertex *quad_verts(RmModel *m, f32 x0, f32 y0, f32 x1, f32 y1, f32 u0, f32 v0, f32 u1, f32 v1, const u8 col[4])
{
    RmVertex *v = rm_push_verts(m, 6);
    const f32 p[6][4] = { { x0, y0, u0, v0 }, { x1, y0, u1, v0 }, { x1, y1, u1, v1 }, { x0, y0, u0, v0 }, { x1, y1, u1, v1 }, { x0, y1, u0, v1 } };
    for (int i = 0; i < 6; i++) {
        memset(&v[i], 0, sizeof v[i]);
        v[i].pos[0] = p[i][0], v[i].pos[1] = p[i][1];
        v[i].uv0[0] = v[i].uv1[0] = p[i][2], v[i].uv0[1] = v[i].uv1[1] = p[i][3];
        memcpy(v[i].color, col, 4);
    }
    return v;
}

static RmDraw *draw_of(RmModel *m, u32 first, u32 flags)
{
    RmDraw *d = rm_push_draw(m);
    memset(d, 0, sizeof *d);
    for (int k = 0; k < RM_MAPS; k++) d->tex[k] = -1, d->texmtx[k][0] = d->texmtx[k][4] = 1.0F;
    d->first = first, d->count = 6, d->flags = flags;
    return d;
}

static u8 *tex_rgba(u32 w, u32 h, const u8 left[3], const u8 right[3])
{
    u8 *px = malloc((size_t)w * h * 4);
    for (u32 y = 0; y < h; y++)
        for (u32 x = 0; x < w; x++) {
            const u8 *c = x < w / 2 ? left : right;
            u8 *p = px + ((size_t)y * w + x) * 4;
            p[0] = c[0], p[1] = c[1], p[2] = c[2], p[3] = 255;
        }
    return px;
}

// SSB64-like costume c: map "j06" (a CI texture: palette entry 0, the left half, recoloured per costume; entry 1, the
// right half, a kept skin tone), "@j08d0" a primitive colour (changes), "@j12d0" unlit vertex colours (a kept skin tone).
static void n64_model(RmModel *m, int c)
{
    static const u8 kEntry0[3][3] = { { 200, 30, 30 }, { 30, 60, 200 }, { 40, 170, 60 } }, kPrim[3][3] = { { 30, 40, 200 }, { 200, 40, 40 }, { 230, 200, 40 } };
    static const u8 kTone[3] = { 235, 185, 140 }, white[4] = { 255, 255, 255, 255 }, tone[4] = { 235, 185, 140, 255 };
    rm_init(m);
    rm_add_texture(m, 1, 32, 32, tex_rgba(32, 32, kEntry0[c], kTone));
    u32 f = rm_part_begin(m);
    quad_verts(m, -1, 0, 1, 4, 0, 0, 1, 1, white);                  // legs: the texture
    RmDraw *d = draw_of(m, 0, RM_LIT | RM_SHADE | RM_TWO_CYCLE);
    d->tex[0] = 0;
    d->cc[0] = (RmCombine){ { 1, 7, 4, 7 }, { 7, 7, 7, 6 } }, d->cc[1] = (RmCombine){ { 0, 7, 5, 7 }, { 7, 7, 7, 0 } };
    memset(d->env, 255, 4);
    quad_verts(m, -1, 4, 1, 7, 0, 0, 1, 1, white);                  // torso: the primitive colour
    d = draw_of(m, 6, RM_LIT | RM_SHADE);
    d->cc[0] = (RmCombine){ { 3, 7, 4, 7 }, { 7, 7, 7, 6 } };
    memcpy(d->prim, kPrim[c], 3), d->prim[3] = 255;
    quad_verts(m, -1, 7, 1, 10, 0, 0, 1, 1, tone);                  // head: vertex colours
    d = draw_of(m, 12, RM_SHADE);
    d->cc[0] = (RmCombine){ { 4, 7, 6, 7 }, { 7, 7, 7, 6 } };
    rm_part_end(m, f);
}

static const char *kN64Tex[1] = { "j06" };
static const SkbDraw kN64Draw[3] = { { NULL, NULL, NULL, SK_DRAW_ANON, false }, { NULL, NULL, "@j08d0", SK_DRAW_ANON, false },
                                     { NULL, NULL, "@j12d0", SK_DRAW_ANON, false } };

// Smash-4-like: map 0 the iris (opaque in the middle, see-through around), map 1 the eye white under it (UV set 1)
static void wiiu_model(RmModel *m, int c)
{
    static const u8 kIris[3][3] = { { 40, 90, 200 }, { 40, 90, 200 }, { 40, 90, 200 } }, white[3] = { 240, 240, 240 };
    rm_init(m);
    u8 *iris = tex_rgba(16, 16, kIris[c], kIris[c]);
    for (u32 i = 0; i < 16 * 16; i++)
        if ((i % 16) < 4 || (i % 16) > 11) iris[i * 4 + 3] = 0;
    rm_add_texture(m, 1, 16, 16, iris);
    rm_add_texture(m, 2, 16, 16, tex_rgba(16, 16, white, white));
    static const u8 shirt[3][3] = { { 200, 30, 30 }, { 30, 60, 200 }, { 40, 170, 60 } };
    rm_add_texture(m, 3, 64, 64, tex_rgba(64, 64, shirt[c], shirt[c]));
    static const u8 vc[4] = { 255, 255, 255, 255 };
    u32 f = rm_part_begin(m);
    quad_verts(m, -1, 8, 1, 10, 0, 0, 1, 1, vc);
    RmDraw *d = draw_of(m, 0, RM_STAGED);
    d->tex[0] = 0, d->tex[1] = 1, d->texgen[1] = RM_TG_UV1;
    quad_verts(m, -4, 0, 4, 8, 0, 0, 1, 1, vc);   // the body around them (the eyes a small share of the fighter)
    d = draw_of(m, 6, RM_STAGED);
    d->tex[0] = 2;
    rm_part_end(m, f);
}
static const char *kWiiuTex[3] = { "nut_40110007", "nut_40110006", "nut_40110002" };
static const SkbDraw kWiiuDraw[2] = { { "Mario_Eye_VIS_O_OBJ", NULL, NULL, SK_DRAW_ANON, false }, { "Mario_Body_VIS_O_OBJ", NULL, NULL, SK_DRAW_ANON, false } };

typedef void (*ModelFn)(RmModel *m, int c);
static u8 *build_game(const SkTaxonomy *t, ModelFn fn, const char *const *texname, const SkbDraw *draw, u8 layers, size_t *len)
{
    RmModel m[3];
    SkbModelIn in[3];
    SkbCostume cs[3];
    for (int c = 0; c < 3; c++) {
        fn(&m[c], c);
        memset(&in[c], 0, sizeof in[c]);
        in[c].rm = &m[c], in[c].texname = texname, in[c].draw = draw, in[c].layers = layers;
        cs[c] = (SkbCostume){ &in[c], (s16)c, 0 };
    }
    SmWriter w = { 0 };
    bool ok = skb_build(cs, 3, t, NULL, (SkSpecies){ SK_HUMAN, true, 0 }, &w);
    for (int c = 0; c < 3; c++) rm_free(&m[c]);
    *len = w.len;
    return ok ? w.buf : (free(w.buf), NULL);
}

static u8 map_label(const SkLabels *l, const char *name, u32 x, u32 y)
{
    for (u32 k = 0; k < l->ntex; k++)
        if (!strcmp(l->tex[k].name, name)) {
            const SkTexMap *mp = &l->tex[k];
            u8 r = mp->ids[(y % mp->h) * mp->w + (x % mp->w)];
            return r ? l->reg[r].label : 0;
        }
    return 0;
}

static void games(const SkTaxonomy *t)
{
    // SSB64-like: determinism, the palette entries' and the flats' labels
    size_t n1 = 0, n2 = 0;
    u8 *a = build_game(t, n64_model, kN64Tex, kN64Draw, 0, &n1), *b = build_game(t, n64_model, kN64Tex, kN64Draw, 0, &n2);
    check(a && b && n1 == n2 && !memcmp(a, b, n1), "skinbuild: an N64 (SSB64) model's labels are deterministic");
    SkLabels l;
    bool rd = a && sk_labels_read(&l, a, n1, true);
    check(rd, "skinbuild: they read back");
    if (rd) {
        u8 e0 = map_label(&l, "j06", 4, 10), e1 = map_label(&l, "j06", 28, 10);
        u8 prim = map_label(&l, "@j08d0", 0, 0), vtx = map_label(&l, "@j12d0", 0, 0);
        printf("  N64: palette entry 0 %s, entry 1 %s, primitive %s, vertex colours %s\n", sk_label_name(t, e0), sk_label_name(t, e1),
               sk_label_name(t, prim), sk_label_name(t, vtx));
        check(sk_label_in(t, e0, "clothing") && e1 == sk_label_id(t, "skin.skin"),
              "palette entries: the one the costumes recolour is clothing, the kept skin tone skin (a nameless draw)");
        check(sk_label_in(t, prim, "clothing") && vtx == sk_label_id(t, "skin.skin"),
              "flat sources: a changing primitive colour is clothing, kept vertex colours of a skin tone skin");
        // the costume's skin: its flat draws get regions, and the rule moves their colour sources
        RmModel m;
        n64_model(&m, 1);
        SkbModelIn in = { &m, kN64Tex, kN64Draw, NULL, 0, NULL, 0, 0 };
        char err[128] = "";
        SkSkin *s = skb_attach(&in, &l, "test", "n64", t, NULL, l.species, false, err, sizeof err);
        check(s && s->nmaps == 1 && s->draw_region[1] && s->draw_region[2] && !s->draw_region[0], "the costume: the texture's map, two flat draws");
        if (s) {
            check(rm_color_source(&m.d[1]) == RM_CSRC_PRIM && rm_color_source(&m.d[2]) == RM_CSRC_VTX && rm_color_source(&m.d[0]) == RM_CSRC_NONE,
                  "colour sources: the primitive colour, the vertex colours, none for a texture under a white environment");
            const char *tg[1] = { "clothing" }, *sk[1] = { "skin" };
            SkRule r[2];
            sk_rule_make(t, tg, 1, NULL, 0, "#2f6bff", "force", true, &r[0], err, sizeof err);
            sk_rule_make(t, sk, 1, NULL, 0, "#ff70c0", "force", true, &r[1], err, sizeof err);
            static f32 xf[(SK_MAX_REGIONS + 1) * SK_XF];
            sk_transforms(t, &s->lab, (const f32(*)[3])s->mean, s->count, r, 2, xf);
            // the primitive colour through its region's transform (the mesh pass's CPU side), then the palette entry
            f32 lab[3], out[3], blue[3];
            sk_parse_hex("#2f6bff", blue);
            sk_srgb8_to_oklab(m.d[1].prim, lab);
            sk_apply(xf + (size_t)s->draw_region[1] * SK_XF, lab, out);
            check(fabsf(sk_hue_diff(sk_hue(out[1], out[2]), sk_hue(blue[1], blue[2]))) < 3.0F && fabsf(out[0] - lab[0]) < 0.01F,
                  "the primitive colour takes the rule's hue and keeps its lightness");
            u8 pe = s->map[0].map.ids[10 * s->map[0].map.w + 4];
            const u8 entry0[3] = { 30, 60, 200 };
            sk_srgb8_to_oklab(entry0, lab);
            sk_apply(xf + (size_t)pe * SK_XF, lab, out);
            check(pe && fabsf(sk_hue_diff(sk_hue(out[1], out[2]), sk_hue(blue[1], blue[2]))) < 3.0F, "the palette entry's texels take the rule's hue");
            f32 pink[3];
            sk_parse_hex("#ff70c0", pink);
            sk_srgb8_to_oklab(m.v[m.d[2].first].color, lab);
            sk_apply(xf + (size_t)s->draw_region[2] * SK_XF, lab, out);
            check(fabsf(sk_hue_diff(sk_hue(out[1], out[2]), sk_hue(pink[1], pink[2]))) < 3.0F, "the vertex colours take the skin rule's hue");
        }
        skb_skin_free(s);
        rm_free(&m);
        sk_labels_free(&l);
    }
    free(a), free(b);
    // Smash-4-like: the iris layer (map 1's texture under it, map 0 over it) labelled each in its own UV space
    a = build_game(t, wiiu_model, kWiiuTex, kWiiuDraw, 3, &n1), b = build_game(t, wiiu_model, kWiiuTex, kWiiuDraw, 3, &n2);
    check(a && b && n1 == n2 && !memcmp(a, b, n1), "skinbuild: a two-layer (Smash 4) model's labels are deterministic");
    if (a && sk_labels_read(&l, a, n1, true)) {
        u8 iris = map_label(&l, "nut_40110007", 8, 8), white = map_label(&l, "nut_40110006", 8, 8);
        printf("  layers: map 0 %s, map 1 %s\n", sk_label_name(t, iris), sk_label_name(t, white));
        check(l.ntex == 3 && iris == sk_label_id(t, "eye.iris") && white == sk_label_id(t, "eye.sclera"), "both colour layers labelled: the iris over the white");
        sk_labels_free(&l);
    }
    free(a), free(b);
    // the eye layers by name (Ultimate's eye_<fighter>_b_col / _g_col)
    {
        static u8 px[16 * 16 * 4];
        const u8 dark[3] = { 20, 20, 24 }, white[3] = { 250, 250, 250 };
        u8 *iris = tex_rgba(16, 16, dark, dark), *gloss = tex_rgba(16, 16, white, white);
        f32 uv[12];
        quad(uv, 0, 0, 1, 1);
        u8 zh[2] = { SK_ZONE_HEAD, SK_ZONE_HEAD };
        SkDrawIn dr = { "Test_Eye", "EyeL", 2, uv, zh, 0 };
        SkLabels le;
        sk_labels_init(&le, (SkSpecies){ SK_HUMAN, true, 0 });
        SkTexIn in;
        memset(&in, 0, sizeof in);
        const u8 red[3] = { 200, 30, 30 };
        u8 *body = tex_rgba(64, 64, red, red);
        f32 uvb[12];
        quad(uvb, 0, 0, 1, 1);
        u8 zt[2] = { SK_ZONE_TORSO, SK_ZONE_TORSO };
        SkDrawIn db = { "Test_Body", "def_test", 2, uvb, zt, 0 };
        in.name = "def_test_col", in.ndraws = 1, in.draws = &db, in.ncost = 1, in.img[0] = (SkImage){ 64, 64, body };
        sk_label_texture(&le, t, NULL, &in);
        in.name = "eye_test_b_col", in.draws = &dr, in.img[0] = (SkImage){ 16, 16, iris };
        sk_label_texture(&le, t, NULL, &in);
        in.name = "eye_test_g_col", in.img[0] = (SkImage){ 16, 16, gloss };
        sk_label_texture(&le, t, NULL, &in);
        sk_labels_finish(&le);
        check(le.reg[le.tex[1].ids[0]].label == sk_label_id(t, "eye.pupil") && le.reg[le.tex[2].ids[0]].label == sk_label_id(t, "eye.gloss"),
              "eye layers by name: _b_ is the iris and pupil (a dark one the pupil), _g_ the gloss");
        sk_labels_free(&le);
        free(iris), free(gloss), free(body);
        (void)px;
    }
}

int main(void)
{
    const SkTaxonomy *t = sk_taxonomy();
    check(t != NULL, "data/skins/labels.toml parses");
    if (!t) return 1;
    check(sk_label_id(t, "skin.skin") && sk_label_id(t, "body.fur") && sk_label_id(t, "mark.emblem") && sk_label_id(t, "eye.iris"),
          "the taxonomy has the agreed labels");
    check(t->l[sk_label_id(t, "eye.iris")].identity && t->l[sk_label_id(t, "mark.logo")].identity && !t->l[sk_label_id(t, "skin.skin")].identity,
          "eyes and marks are identity labels, skin isn't");

    // --- colour
    {
        f32 worst = 0.0F;
        for (int r = 0; r < 256; r += 15)
            for (int g = 0; g < 256; g += 15)
                for (int b = 0; b < 256; b += 15) {
                    u8 c[3] = { (u8)r, (u8)g, (u8)b };
                    f32 lab[3], back[3];
                    sk_srgb8_to_oklab(c, lab);
                    sk_oklab_to_srgb(lab, back);
                    for (int k = 0; k < 3; k++) worst = fmaxf(worst, fabsf(back[k] * 255.0F - c[k]));
                }
        printf("  sRGB -> OKLab -> sRGB: worst %.4f of 255\n", (double)worst);
        check(worst < 0.05F, "OKLab round trips");
        f32 blue[3];
        check(sk_parse_hex("#2f6bff", blue) && blue[2] < -0.15F && !sk_parse_hex("#12345", blue) && !sk_parse_hex("2f6bff", blue), "#rrggbb parses");
        check(fabsf(sk_hue_diff(10.0F, 350.0F) - 20.0F) < 1e-4F && fabsf(sk_hue_diff(350.0F, 10.0F) + 20.0F) < 1e-4F, "hue differences wrap");
    }

    // --- species
    {
        const char *tab = "version = 1\n[ultimate]\ndonkey = \"creature +skin body.fur\"\nkirby = \"creature\"\ninkling = \"humanoid\"\n";
        SkSpecies sp;
        char err[160];
        check(sk_species_parse(tab, "ultimate", "donkey", &sp, err, sizeof err) == 0 && sp.kind == SK_CREATURE && sp.skin &&
                  sp.body == sk_label_id(t, "body.fur"),
              "a creature with skin and fur");
        check(sk_species_parse(tab, "ultimate", "kirby", &sp, err, sizeof err) == 0 && sp.kind == SK_CREATURE && !sp.skin && !sp.body,
              "a creature without skin");
        check(sk_species_parse(tab, "ultimate", "inkling", &sp, err, sizeof err) == 0 && sp.skin, "humanoids have skin");
        check(sk_species_parse(tab, "ultimate", "mario", &sp, err, sizeof err) == 1, "an unlisted fighter isn't in the table");
        check(sk_species_parse("version = 1\n[ultimate]\nx = \"dragon\"\n", "ultimate", "x", &sp, err, sizeof err) < 0 && strstr(err, "line 3"),
              "an unknown species fails at its line");
        SkSpecies d = sk_species("ultimate", "plizardon"), m = sk_species("ultimate", "mario"), k = sk_species("ultimate", "donkey");
        check(d.kind == SK_CREATURE && !d.skin && d.body == sk_label_id(t, "body.scales"), "the shipped table: Charizard is scales, no skin");
        check(m.kind == SK_HUMAN && m.skin, "the shipped table: Mario is human (the default)");
        check(k.kind == SK_CREATURE && k.skin && k.body == sk_label_id(t, "body.fur"), "the shipped table: Donkey Kong has skin and fur");
    }

    // --- overrides
    {
        SkOverrides ov;
        char err[160];
        const char *txt = "version = 1\nspecies = \"creature +skin body.fur\"\n[[region]]\ntexture = \"def_x_col\"\nisland = 3\ncluster = 1\nlabel = \"clothing.top\"\n"
                          "[[mesh]]\nname = \"X_Hat\"\nlabel = \"clothing.headwear\"\n";
        check(sk_overrides_parse(&ov, t, txt, err, sizeof err) == 0 && ov.n == 2 && ov.has_species && ov.species.skin && ov.o[0].island == 3 &&
                  ov.o[0].cluster == 1 && ov.o[0].label == sk_label_id(t, "clothing.top") && ov.o[1].kind == SK_OV_MESH,
              "an overrides file parses");
        check(sk_overrides_parse(&ov, t, "version = 1\n[[region]]\ntexture = \"a\"\nisland = 1\nlabel = \"clothing.cape\"\n", err, sizeof err) < 0,
              "an unknown label in an override fails");
        check(sk_overrides_parse(&ov, t, "version = 1\n[[region]]\ntexture = \"a\"\nlabel = \"skin.skin\"\n", err, sizeof err) < 0,
              "a region override needs an island");
    }

    // --- the labeller
    SkSpecies human = { SK_HUMAN, true, 0 };
    size_t n1 = 0, n2 = 0;
    u8 *b1 = label_fighter(t, human, &n1, NULL), *b2 = label_fighter(t, human, &n2, NULL);
    check(b1 && b2 && n1 == n2 && !memcmp(b1, b2, n1), "the labeller is deterministic (two runs, the same bytes)");
    SkLabels l;
    check(b1 && sk_labels_read(&l, b1, n1, true), "the labels read back");
    if (b1) {
        SmWriter w = { 0 };
        sk_labels_write(&l, &w);
        check(w.len == n1 && !memcmp(w.buf, b1, n1), "a read and a write give the same bytes");
        free(w.buf);
        printf("  %u regions, %u textures, %u costumes\n", l.nreg, l.ntex, l.ncost);
        for (u32 i = 1; i <= l.nreg; i++)
            printf("    region %u: %s, texture %u island %u cluster %u, %u texels, L %.2f\n", i, sk_label_name(t, l.reg[i].label), l.reg[i].tex,
                   l.reg[i].island, l.reg[i].cluster, l.reg[i].area, (double)l.reg[i].lab[0]);
        u8 shirt = label_at(&l, 0, 16, 30), emblem = label_at(&l, 0, 6, 6), trou = label_at(&l, 0, 48, 30);
        u8 skin = label_at(&l, 1, 20, 20), mouth = label_at(&l, 1, 58, 58);
        printf("  shirt %s, emblem %s, trousers %s, skin %s, mouth %s\n", sk_label_name(t, shirt), sk_label_name(t, emblem), sk_label_name(t, trou),
               sk_label_name(t, skin), sk_label_name(t, mouth));
        check(shirt == sk_label_id(t, "clothing.top"), "the shirt (torso, changes per costume) is clothing.top");
        check(emblem == sk_label_id(t, "mark.emblem"), "the emblem the costumes keep is mark.emblem");
        check(trou == sk_label_id(t, "clothing.bottom"), "the trousers (legs) are clothing.bottom");
        check(skin == sk_label_id(t, "skin.skin") && mouth == sk_label_id(t, "mouth.inside"), "the skin texture: skin, and the mouth's dark red");
        u8 rs = region_at(&l, 0, 16, 30);
        const SkProfile *p = &l.reg[rs].off;
        printf("  shirt profile: %u/%u changed, hue %+d..%+d, dE %.2f\n", p->changed, p->n, p->hmin * 2, p->hmax * 2, p->de_med / 256.0);
        check(p->n == 3 && p->changed == 3 && p->exotic >= 2, "the shirt's profile: every costume changed it, mostly to exotic hues");
        const SkProfile *ps = &l.reg[region_at(&l, 1, 20, 20)].off;
        check(ps->n == 3 && ps->changed == 0, "the skin's profile: never changed");

        // --- the transforms
        f32 blue[3];
        sk_parse_hex("#2f6bff", blue);
        const char *tg_skin[1] = { "skin" }, *tg_cloth[1] = { "clothing" }, *tg_eye[1] = { "eye" }, *ex_mark[1] = { "mark.*" };
        SkRule r;
        char err[160];
        check(sk_rule_make(t, tg_skin, 1, ex_mark, 1, "#2f6bff", "force", true, &r, err, sizeof err) && r.skin_to_body &&
                  ((r.targets >> sk_label_id(t, "skin.skin")) & 1) && ((r.exclude >> sk_label_id(t, "mark.emblem")) & 1),
              "a rule: skin targeted (and so a skinless creature's body), marks excluded");
        const char *bad[1] = { "skin.scalp" };
        SkRule rb;
        check(sk_rule_make(t, bad, 1, NULL, 0, "#000000", "natural", true, &rb, err, sizeof err) && strstr(err, "skin.scalp") && !rb.targets,
              "an unknown tag is reported and ignored");
        check(!sk_rule_make(t, tg_skin, 1, NULL, 0, "#000000", "loud", true, &rb, err, sizeof err), "an unknown mode is refused");
        static f32 xf[(SK_MAX_REGIONS + 1) * SK_XF];
        u32 nch = sk_transforms(t, &l, NULL, NULL, &r, 1, xf);
        u8 rsk = region_at(&l, 1, 20, 20);
        const f32 *x = xf + (size_t)rsk * SK_XF;
        // the region's mean lands on the colour's hue and chroma (gamut permitting), lightness kept, offsets kept
        f32 mean[3], out[3];
        sk_apply(x, l.reg[rsk].lab, mean);
        f32 hb = sk_hue(blue[1], blue[2]), hm = sk_hue(mean[1], mean[2]);
        printf("  skin forced blue: %u regions changed; mean L %.3f -> %.3f, hue %.1f (blue %.1f), chroma %.3f\n", nch, (double)l.reg[rsk].lab[0],
               (double)mean[0], (double)hm, (double)hb, (double)sk_chroma(mean[1], mean[2]));
        check(nch >= 1 && fabsf(sk_hue_diff(hm, hb)) < 1.0F, "force: the skin's mean takes the blue hue");
        f32 worstL = 0.0F;
        for (int i = 0; i < 64; i++) {
            u8 c[3] = { (u8)(200 + i % 30), (u8)(150 + i % 40), (u8)(110 + i % 50) };
            f32 lab[3];
            sk_srgb8_to_oklab(c, lab);
            sk_apply(x, lab, out);
            worstL = fmaxf(worstL, fabsf(out[0] - lab[0] - (mean[0] - l.reg[rsk].lab[0])));
        }
        check(worstL < 1e-6F, "keep_shading keeps every pixel's lightness offset (the shading); a pale region darkens only as the gamut needs");
        // a pixel's offset from the mean stays the same size or scales with the chroma (texture kept)
        f32 a[3] = { l.reg[rsk].lab[0], l.reg[rsk].lab[1] + 0.01F, l.reg[rsk].lab[2] }, ao[3];
        sk_apply(x, a, ao);
        f32 off = sk_chroma(ao[1] - mean[1], ao[2] - mean[2]);
        check(off > 0.002F && off < 0.05F, "a pixel's offset from its region's mean survives");
        u8 rem = region_at(&l, 0, 6, 6);
        const f32 *xe = xf + (size_t)rem * SK_XF;
        check(xe[0] == 1.0F && xe[1] == 0.0F && xe[4] == 0.0F && xe[7] == 0.0F, "the excluded emblem is untouched");
        // keep_shading false: the region moves to the colour's lightness
        SkRule r2 = r;
        r2.keep_shading = false;
        sk_transforms(t, &l, NULL, NULL, &r2, 1, xf);
        sk_apply(xf + (size_t)rsk * SK_XF, l.reg[rsk].lab, out);
        check(fabsf(out[0] - blue[0]) < 1e-5F, "without keep_shading the mean takes the colour's lightness");
        // natural: the skin never changed, so it stays; the shirt moves within its range
        SkRule nat;
        sk_rule_make(t, tg_skin, 1, NULL, 0, "#ff70c0", "natural", true, &nat, err, sizeof err);
        nch = sk_transforms(t, &l, NULL, NULL, &nat, 1, xf);
        const f32 *xs = xf + (size_t)rsk * SK_XF;
        check(nch == 0 && xs[0] == 1.0F && xs[4] == 0.0F, "natural: a region the costumes never change stays (the skin)");
        sk_rule_make(t, tg_cloth, 1, NULL, 0, "#ff70c0", "natural", true, &nat, err, sizeof err);
        nch = sk_transforms(t, &l, NULL, NULL, &nat, 1, xf);
        sk_apply(xf + (size_t)rs * SK_XF, l.reg[rs].lab, out);
        f32 pink[3];
        sk_parse_hex("#ff70c0", pink);
        printf("  shirt, natural pink: hue %.1f -> %.1f (pink %.1f)\n", (double)sk_hue(l.reg[rs].lab[1], l.reg[rs].lab[2]), (double)sk_hue(out[1], out[2]),
               (double)sk_hue(pink[1], pink[2]));
        check(nch >= 1 && fabsf(sk_hue_diff(sk_hue(out[1], out[2]), sk_hue(pink[1], pink[2]))) < 25.0F, "natural: the shirt moves toward pink");
        // identity labels: a rule targeting eyes changes them only when forced
        u64 eyebit = 0;
        bool d2;
        eyebit = sk_tags(t, tg_eye, 1, &d2, NULL, 0);
        check(eyebit && !d2, "\"eye\" is every eye label");
        u8 save = l.reg[rs].label;
        l.reg[rs].label = sk_label_id(t, "eye.iris");
        SkRule eye_nat, eye_force;
        sk_rule_make(t, tg_eye, 1, NULL, 0, "#2f6bff", "natural", true, &eye_nat, err, sizeof err);
        sk_rule_make(t, tg_eye, 1, NULL, 0, "#2f6bff", "force", true, &eye_force, err, sizeof err);
        u32 a1 = sk_transforms(t, &l, NULL, NULL, &eye_nat, 1, xf), a2 = sk_transforms(t, &l, NULL, NULL, &eye_force, 1, xf);
        check(a1 == 0 && a2 == 1, "identity labels change only under force");
        l.reg[rs].label = save;
        // species: "skin" takes a creature's body only where it has no skin
        u8 rr = rs;
        l.reg[rr].label = sk_label_id(t, "body.scales");
        l.species = (SkSpecies){ SK_CREATURE, false, sk_label_id(t, "body.scales") };
        nch = sk_transforms(t, &l, NULL, NULL, &r, 1, xf);
        const f32 *xb = xf + (size_t)rr * SK_XF;
        check(xb[4] != 0.0F || xb[5] != 0.0F || xb[0] != 1.0F, "Charizard-like: \"skin\" recolours the body");
        l.species = (SkSpecies){ SK_CREATURE, true, sk_label_id(t, "body.fur") };
        l.reg[rr].label = sk_label_id(t, "body.fur");
        sk_transforms(t, &l, NULL, NULL, &r, 1, xf);
        xb = xf + (size_t)rr * SK_XF;
        check(xb[0] == 1.0F && xb[4] == 0.0F && xb[5] == 0.0F, "Donkey-Kong-like: \"skin\" leaves the fur (it has skin)");
        // a region absent from the drawn costume (count 0) is left alone
        static u32 count[SK_MAX_REGIONS + 1];
        memset(count, 0, sizeof count);
        check(sk_transforms(t, &l, NULL, count, &r, 1, xf) == 0, "regions a costume lacks aren't touched");
        sk_labels_free(&l);
    }
    free(b1), free(b2);

    // --- a creature: its "skin" texture is its body (no skin)
    {
        SkSpecies cr = { SK_CREATURE, false, sk_label_id(t, "body.scales") };
        size_t n = 0;
        SkLabels lc;
        u8 *b = label_fighter(t, cr, &n, &lc);
        u8 skin = label_at(&lc, 1, 20, 20);
        printf("  creature: the skin texture's tone is %s\n", sk_label_name(t, skin));
        check(skin == sk_label_id(t, "body.scales"), "a creature without skin: its skin texture is its body");
        sk_labels_free(&lc);
        free(b);
    }
    games(t);
    printf("%s\n", s_fail ? "FAILED" : "all passed");
    return s_fail != 0;
}
