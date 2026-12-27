// render_skinedit — the skin studio's documents (skinedit.h), no game data: the override writer round-trips (parse ->
// write -> parse gives the same entries, writing again the same bytes), its output is sparse (one entry per key,
// the last written winning) and stably ordered (texture, material, mesh, region; then name, island, cluster),
// keeps the leading comment and the entries' comments, and the labeller reads it; setting and clearing entries
// (a whole island taking over its clusters, a texture its regions); species text; the undo history; the cells'
// labels under an edit; the review file.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "skinedit.h"

static int s_fail;
static void check(bool ok, const char *what)
{
    printf("%s: %s\n", ok ? "ok" : "FAIL", what);
    if (!ok) s_fail++;
}

static const char kMessy[] =
    "# Mario: corrections.\n"
    "# (a second header line)\n"
    "version = 1\n"
    "species = \"creature +skin body.fur\"\n"
    "\n"
    "# the cap's badge\n"
    "[[region]]\n"
    "texture = \"def_mario_001_col\"\n"
    "island = 12\n"
    "cluster = 1\n"
    "label = \"mark.emblem\"\n"
    "\n"
    "[[mesh]]\n"
    "name = \"Mario_Hathead_VIS_O_OBJShape\"\n"
    "label = \"clothing.headwear\"\n"
    "\n"
    "# written twice: the later one wins\n"
    "[[region]]\n"
    "texture = \"def_mario_001_col\"\n"
    "island = 3\n"
    "label = \"clothing.top\"\n"
    "\n"
    "[[texture]]\n"
    "name = \"eye_mario_w_col\"\n"
    "label = \"eye.sclera\"\n"
    "\n"
    "[[region]]\n"
    "texture = \"def_mario_001_col\"\n"
    "island = 3\n"
    "label = \"clothing.bottom\"\n"
    "\n"
    "[[material]]\n"
    "name = \"skin_mario_001\"\n"
    "label = \"skin.skin\"\n"
    "\n"
    "[[region]]\n"
    "texture = \"def_mario_001_col\"\n"
    "island = 12\n"
    "label = \"clothing.headwear\"\n";

static const char kExpected[] =
    "# Mario: corrections.\n"
    "# (a second header line)\n"
    "version = 1\n"
    "species = \"creature +skin body.fur\"\n"
    "\n"
    "[[texture]]\n"
    "name = \"eye_mario_w_col\"\n"
    "label = \"eye.sclera\"\n"
    "\n"
    "[[material]]\n"
    "name = \"skin_mario_001\"\n"
    "label = \"skin.skin\"\n"
    "\n"
    "[[mesh]]\n"
    "name = \"Mario_Hathead_VIS_O_OBJShape\"\n"
    "label = \"clothing.headwear\"\n"
    "\n"
    "# written twice: the later one wins\n"
    "[[region]]\n"
    "texture = \"def_mario_001_col\"\n"
    "island = 3\n"
    "label = \"clothing.bottom\"\n"
    "\n"
    "[[region]]\n"
    "texture = \"def_mario_001_col\"\n"
    "island = 12\n"
    "label = \"clothing.headwear\"\n"
    "\n"
    "# the cap's badge\n"
    "[[region]]\n"
    "texture = \"def_mario_001_col\"\n"
    "island = 12\n"
    "cluster = 1\n"
    "label = \"mark.emblem\"\n";

// A tiny labelled texture: 8 x 4, island 1 the left half (clusters 0 and 1 by row), island 2 the right half.
static void tiny_labels(SkLabels *l, const SkTaxonomy *t)
{
    memset(l, 0, sizeof *l);
    l->ntex = 1;
    l->tex = calloc(1, sizeof *l->tex);
    SkTexMap *m = &l->tex[0];
    snprintf(m->name, sizeof m->name, "def_x_col");
    m->w = 8, m->h = 4, m->nislands = 2;
    m->ids = calloc(32, 1), m->island = calloc(32, sizeof *m->island), m->cluster = calloc(32, 1);
    for (u32 y = 0; y < 4; y++)
        for (u32 x = 0; x < 8; x++) {
            u32 p = y * 8 + x;
            m->island[p] = x < 4 ? 1 : 2;
            m->cluster[p] = x < 4 && y >= 2 ? 1 : 0;
            m->ids[p] = x >= 4 ? 3 : y >= 2 ? 2 : 1;
        }
    l->nreg = 3;
    l->reg[1].label = sk_label_id(t, "clothing.top");
    l->reg[2].label = sk_label_id(t, "mark.emblem");
    l->reg[3].label = sk_label_id(t, "clothing.bottom");
    l->reg[3].flags = SK_REG_OVERRIDE;   // as if a saved file set it
}

int main(void)
{
    const SkTaxonomy *t = sk_taxonomy();
    check(t != NULL, "the shipped taxonomy loads");
    if (!t) return 1;
    char err[256] = "";

    // --- the writer ---
    SkEditDoc *d = malloc(sizeof *d), *d2 = malloc(sizeof *d2);
    check(sk_edit_parse(d, t, kMessy, err, sizeof err) == 0, "a messy override file parses");
    check(d->n == 7 && d->has_species, "its seven entries and the species");
    char *out = sk_edit_write(d, t, "Mario");
    check(out && !strcmp(out, kExpected), "written sparse (one per key, the last winning) and in the stable order, comments kept");
    if (out && strcmp(out, kExpected)) printf("--- got:\n%s--- want:\n%s---\n", out, kExpected);
    check(sk_edit_parse(d2, t, out, err, sizeof err) == 0, "the output parses");
    char *out2 = sk_edit_write(d2, t, "Mario");
    check(out2 && !strcmp(out, out2), "written again: the same bytes");
    check(d2->n == 6 && d2->o[0].kind == SK_OV_TEXTURE && d2->o[5].cluster == 1, "six entries back, in order");
    SkOverrides *ov = malloc(sizeof *ov);
    check(sk_overrides_parse(ov, t, out, err, sizeof err) == 0 && ov->n == 6, "the labeller reads it");
    check(ov->has_species && ov->species.kind == SK_CREATURE && ov->species.skin && ov->species.body == sk_label_id(t, "body.fur"),
          "with the species");
    free(ov), free(out), free(out2);

    // a document without a header gets one naming the fighter
    sk_edit_init(d);
    sk_edit_set(d, SK_OV_TEXTURE, "def_partner_001_col", -1, -1, sk_label_id(t, "body.feathers"));
    out = sk_edit_write(d, t, "Banjo & Kazooie");
    check(out && !strncmp(out, "# Banjo & Kazooie: corrections over the auto labels", 50) && strstr(out, "[[texture]]\nname = \"def_partner_001_col\"\nlabel = \"body.feathers\"\n"),
          "a new file: a header naming the fighter, the entry");
    free(out);

    // --- setting and clearing ---
    sk_edit_init(d);
    u8 top = sk_label_id(t, "clothing.top"), emb = sk_label_id(t, "mark.emblem"), hat = sk_label_id(t, "clothing.headwear");
    check(sk_edit_set(d, SK_OV_REGION, "def_a_col", 4, 1, emb), "a cluster set");
    check(sk_edit_set(d, SK_OV_REGION, "def_a_col", 4, 2, top), "another cluster set");
    check(!sk_edit_set(d, SK_OV_REGION, "def_a_col", 4, 2, top), "setting the same label again changes nothing");
    check(sk_edit_set(d, SK_OV_REGION, "def_a_col", 4, -1, hat) && d->n == 1 && d->o[0].cluster == -1, "the whole island takes over its clusters");
    sk_edit_set(d, SK_OV_REGION, "def_a_col", 4, 0, emb);
    sk_edit_set(d, SK_OV_REGION, "def_b_col", 1, -1, top);
    check(d->n == 3 && d->o[0].cluster == -1 && d->o[1].cluster == 0, "a cluster after its island");
    check(sk_edit_set(d, SK_OV_TEXTURE, "def_a_col", -1, -1, top) && d->n == 2 && d->o[0].kind == SK_OV_TEXTURE,
          "a whole texture takes over its regions, and comes first");
    check(sk_edit_set(d, SK_OV_TEXTURE, "def_a_col", -1, -1, 0) && d->n == 1, "label 0 clears an entry");
    check(sk_edit_find(d, SK_OV_REGION, "def_b_col", 1, -1) == 0, "found by its key");

    // --- species text ---
    char sp[96];
    SkSpecies s1 = { SK_CREATURE, true, sk_label_id(t, "body.scales") }, s2;
    sk_species_format(t, s1, sp, sizeof sp);
    check(!strcmp(sp, "creature +skin body.scales") && sk_species_value(sp, &s2, err, sizeof err) == 0 && s2.kind == s1.kind &&
              s2.skin == s1.skin && s2.body == s1.body,
          "species text round-trips");
    sk_species_format(t, (SkSpecies){ SK_HUMAN, true, 0 }, sp, sizeof sp);
    check(!strcmp(sp, "human"), "a human's is one word");

    // --- undo ---
    SkEditHistory h;
    memset(&h, 0, sizeof h);
    sk_edit_init(d);
    sk_hist_reset(&h, d);
    sk_edit_set(d, SK_OV_TEXTURE, "a", -1, -1, top), sk_hist_push(&h, d);
    sk_edit_set(d, SK_OV_TEXTURE, "b", -1, -1, top), sk_hist_push(&h, d);
    check(sk_hist_undo(&h, d) && d->n == 1, "undo");
    check(sk_hist_undo(&h, d) && d->n == 0 && !sk_hist_undo(&h, d), "undo to the start, and no further");
    check(sk_hist_redo(&h, d) && d->n == 1, "redo");
    sk_edit_set(d, SK_OV_TEXTURE, "c", -1, -1, top), sk_hist_push(&h, d);
    check(!sk_hist_redo(&h, d), "an edit drops the redo branch");
    sk_hist_free(&h);

    // --- cells ---
    SkLabels l;
    tiny_labels(&l, t);
    SkCells c;
    sk_cells_build(&c, &l);
    check(c.t[0].base[SK_CELL(1, 0)] == top && c.t[0].base[SK_CELL(1, 1)] == emb && c.t[0].area[SK_CELL(2, 0)] == 16, "cells from the maps");
    sk_edit_init(d);
    sk_cells_apply(&c, &l, d);
    check(c.t[0].src[SK_CELL(2, 0)] == SK_CELL_STALE && c.t[0].src[SK_CELL(1, 0)] == SK_CELL_AUTO,
          "a saved override the document no longer has reads stale");
    sk_edit_set(d, SK_OV_REGION, "def_x_col", 1, -1, hat);
    sk_edit_set(d, SK_OV_REGION, "def_x_col", 1, 1, emb);
    sk_cells_apply(&c, &l, d);
    check(c.t[0].eff[SK_CELL(1, 0)] == hat && c.t[0].eff[SK_CELL(1, 1)] == emb && c.t[0].src[SK_CELL(1, 0)] == SK_CELL_EDIT,
          "an island's entry, its cluster's after it");
    // the dominant draw: one quad over the left half, mesh "Hat"
    f32 uv[12] = { 0, 0, 0.5F, 0, 0.5F, 1, 0, 0, 0.5F, 1, 0, 1 };
    SkDrawIn dr = { "Hat", "mat_hat", 2, uv, NULL, 0 };
    sk_cells_dominant(&c, &l, 0, &dr, 1);
    sk_edit_init(d);
    sk_edit_set(d, SK_OV_MESH, "Hat", -1, -1, top);
    sk_cells_apply(&c, &l, d);
    check(c.t[0].mesh[1] && !strcmp(c.t[0].mesh[1], "Hat") && !c.t[0].mesh[2] && c.t[0].eff[SK_CELL(1, 1)] == top &&
              c.t[0].eff[SK_CELL(2, 0)] == sk_label_id(t, "clothing.bottom"),
          "a mesh entry takes the islands its draw covers most");
    u16 is;
    u8 cl;
    check(sk_cell_at(&l, 0, 1, 3, &is, &cl) && is == 1 && cl == 1, "the cell at a texel");
    sk_cells_free(&c);
    sk_labels_free(&l);

    // --- review ---
    SkReview *r = malloc(sizeof *r), *r2 = malloc(sizeof *r2);
    memset(r, 0, sizeof *r);
    sk_review_set(r, "mario", SK_REVIEW_OK);
    sk_review_set(r, "donkey", SK_REVIEW_FIX);
    sk_review_set(r, "rosetta/tico", SK_REVIEW_OK);
    char *rt = sk_review_write(r, "ultimate");
    check(rt && strstr(rt, "donkey = \"fix\"\nmario = \"ok\"\n\"rosetta/tico\" = \"ok\"\n"), "the review file, sorted");
    check(sk_review_parse(r2, rt, err, sizeof err) == 0 && r2->n == 3 && sk_review_get(r2, "rosetta/tico") == SK_REVIEW_OK &&
              sk_review_get(r2, "donkey") == SK_REVIEW_FIX && sk_review_get(r2, "link") == SK_REVIEW_NONE,
          "and read back");
    free(rt), free(r), free(r2);

    // --- the shipped override files are in the writer's form (the studio rewrites them byte for byte) ---
    {
        static const char *const kFiles[] = { "ultimate/buddy", "ultimate/donkey", "ultimate/koopa" };
        for (size_t i = 0; i < sizeof kFiles / sizeof kFiles[0]; i++) {
            char path[1024];
            snprintf(path, sizeof path, "%s/%s.toml", sk_skins_dir(), kFiles[i]);
            FILE *f = fopen(path, "rb");
            char *text = NULL;
            if (f) {
                fseek(f, 0, SEEK_END);
                long n = ftell(f);
                fseek(f, 0, SEEK_SET);
                text = calloc((size_t)n + 1, 1);
                if (fread(text, 1, (size_t)n, f) != (size_t)n) text[0] = 0;
                fclose(f);
            }
            char what[160];
            snprintf(what, sizeof what, "%s.toml parses and is in the writer's form", kFiles[i]);
            bool ok = text && sk_edit_parse(d, t, text, err, sizeof err) == 0;
            char *w = ok ? sk_edit_write(d, t, NULL) : NULL;
            check(ok && w && !strcmp(w, text), what);
            if (w && text && strcmp(w, text)) printf("--- written:\n%s---\n", w);
            free(w), free(text);
        }
    }
    free(d), free(d2);
    printf("%s\n", s_fail ? "FAILED" : "all ok");
    return s_fail ? 1 : 0;
}
