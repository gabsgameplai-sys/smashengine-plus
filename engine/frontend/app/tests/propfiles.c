// The prop studio's files (FRONTEND.md "The prop studio"; app/decalbox.h, app/eyeline.h) without a GPU or game data:
// - the repo's data/anchors/*.toml and data/suits/decal_boxes.toml read and written back byte for byte (the studio's save leaves every
//   entry it didn't change as it was: key order, number formats, comments);
// - an anchor edited: only its block changes, a costume block keeps leaving out the tweaks it inherits;
// - a decal box edited: its notes and unknown keys kept, a key with nothing to say taken out, cut / keep lists written and read back,
//   a new block put in its sorted place with a blank line around it; the side's resolution as the build uses it;
// - the repo's data/suits/<game>.toml and sets.toml through the suit's writer (app/suitedit.h): parsed and put back byte for byte, every
//   block put with its own values unchanged; an edit (regions, hide, offset, a detail's tweak) rewriting only its lines, a costume block
//   made after its fighter's leaving out what it inherits, a set's colour and a [tuning] knob written and read back by suit_sets_load.
// - the glasses' two styles (eyeline.h eye_glasses_build_style): the round ones in the sunglasses' frame (lenses on x = +-0.5, about as
//   wide and deep), so one anchor places either; the style names parsed.
//     app_propfiles DATA_DIR OUT_DIR
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define STB_IMAGE_IMPLEMENTATION   // (suit.c reads the details' pictures)
#include "stb_image.h"

#include "decalbox.h"
#include "eyeline.h"
#include "suitedit.h"

static int fails;
#define CHECK(c)                                                                         \
    do {                                                                                 \
        if (!(c)) fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c), fails++; \
    } while (0)

static char *slurp(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *s = malloc((size_t)n + 1);
    size_t got = fread(s, 1, (size_t)n, f);
    s[got] = 0;
    fclose(f);
    return s;
}

static void spit(const char *path, const char *text)
{
    FILE *f = fopen(path, "wb");
    fputs(text, f);
    fclose(f);
}

static void test_anchor_files(const char *data, const char *out)
{
    static const char *const games[] = { "ssb64", "melee", "brawl", "sm4sh", "ultimate" };
    for (int g = 0; g < 5; g++) {
        char in[1024], o[1024];
        snprintf(in, sizeof in, "%s/anchors/%s.toml", data, games[g]);
        snprintf(o, sizeof o, "%s/propfiles_%s.toml", out, games[g]);
        char *a = slurp(in);
        if (!a) continue;
        EyeFile *f = eyefile_load(in);
        CHECK(eyefile_save(f, o));
        eyefile_free(f);
        char *b = slurp(o);
        CHECK(b && !strcmp(a, b));
        if (b && strcmp(a, b)) fprintf(stderr, "  %s changed on a load and save\n", in);
        free(a), free(b);
    }
}

static void test_anchor_edit(const char *out)
{
    const char *text = "# head\n\n[mario]\nslot = 12\npos = [1.5, 2, 3]\nfwd = [0, 0, 1]\nup = [0, 1, 0]\nwidth = 2\ndrift = 0.0500\neyes = 2\n"
                       "how = \"auto\"\noff = [0, 0, 0]\n# a note\nrot = [0, 0, 0]\nscale = 1\n\n[mario.c03]\nslot = 4\npos = [1, 1, 1]\nfwd = [0, 0, 1]\n"
                       "up = [0, 1, 0]\nwidth = 2\ndrift = 0.0100\neyes = 2\nhow = \"auto\"\n\n[luigi]\nscale = 0.80\nslot = 3\npos = [0, 0, 0]\n"
                       "fwd = [0, 0, 1]\nup = [0, 1, 0]\nwidth = 1\ndrift = 0\neyes = 0\nhow = \"none\"\n";
    char p[1024], q[1024];
    snprintf(p, sizeof p, "%s/propfiles_edit.toml", out);
    snprintf(q, sizeof q, "%s/propfiles_edit2.toml", out);
    spit(p, text);
    EyeFile *f = eyefile_load(p);
    CHECK(eyefile_save(f, q));
    char *b = slurp(q);
    CHECK(b && !strcmp(b, text));   // (luigi's scale first, the note inside mario's tweaks: kept as they were)
    free(b);
    EyeAnchor *m = eyefile_get(f, "mario", NULL);
    CHECK(m && m->slot == 12);
    m->off[1] = 0.25F, m->scale = 1.1F;
    snprintf(m->how, sizeof m->how, "manual");
    CHECK(eyefile_save(f, q));
    eyefile_free(f);
    b = slurp(q);
    CHECK(b && strstr(b, "[luigi]\nscale = 0.80\nslot = 3\n"));   // (untouched: verbatim)
    CHECK(b && strstr(b, "[mario]\nslot = 12\n") && strstr(b, "off = [0, 0.25, 0]") && strstr(b, "scale = 1.1\n") && strstr(b, "how = \"manual\""));
    CHECK(b && strstr(b, "# a note"));
    CHECK(b && strstr(b, "[mario.c03]\nslot = 4\n") && !strstr(strstr(b, "[mario.c03]"), "off ="));   // (the costume's block still inherits)
    free(b);
    f = eyefile_load(q);
    EyeAnchor r;
    bool own = false;
    CHECK(eyefile_resolve(f, "mario", "c03", &r, &own) && own && r.slot == 4 && fabsf(r.off[1] - 0.25F) < 1e-6F && fabsf(r.scale - 1.1F) < 1e-6F);
    eyefile_free(f);
}

static void test_box_file(const char *data, const char *out)
{
    char in[1024], o[1024];
    snprintf(in, sizeof in, "%s/suits/decal_boxes.toml", data);
    snprintf(o, sizeof o, "%s/propfiles_boxes.toml", out);
    char *a = slurp(in);
    if (!a) return;
    DecalBoxFile *f = decalbox_load(in);
    CHECK(decalbox_count(f) > 10);
    CHECK(decalbox_save(f, o));
    char *b = slurp(o);
    CHECK(b && !strcmp(a, b));
    free(b);
    // every block's values read back from an edit-free put (the same values: the same text)
    for (int i = 0; i < decalbox_count(f); i++) {
        char g[32], fi[64];
        const char *k = decalbox_key(f, i), *dot = strchr(k, '.');
        snprintf(g, sizeof g, "%.*s", (int)(dot - k), k), snprintf(fi, sizeof fi, "%s", dot + 1);
        DecalBox x;
        CHECK(decalbox_get(f, g, fi, &x));
        decalbox_put(f, g, fi, &x, NULL);
    }
    char *c = decalbox_text(f);
    CHECK(c && !strcmp(a, c));
    if (c && strcmp(a, c)) fprintf(stderr, "  a put of each block's own values changed the file\n");
    free(c), free(a);
    decalbox_free(f);
}

static void test_box_edit(void)
{
    const char *text = "# head\n\n[ssb64.fox]\n# anchor joint0\n# notes: the jacket\nside = \"front\"\nfront = [-1, 2, 3, 4]\nlook = \"later\"\n\n"
                       "[ssb64.mario]\nside = \"back\"\nback = [-1, 0, 1, 2.5]\n";
    DecalBoxFile *f = decalbox_parse(text);
    DecalBox b;
    CHECK(decalbox_get(f, "ssb64", "fox", &b) && b.has[0] && !b.has[1] && b.side == 'f' && fabsf(b.box[0][3] - 4.0F) < 1e-6F);
    CHECK(!decalbox_get(f, "ssb64", "ness", &b));
    // fox: a back box, both sides, a joint cut and one kept
    CHECK(decalbox_get(f, "ssb64", "fox", &b));
    b.has[1] = true, b.box[1][0] = -2.5F, b.box[1][1] = 1.0F, b.box[1][2] = 2.125F, b.box[1][3] = 5.0F, b.side = '2';
    b.ncut = 2, snprintf(b.cut[0], 32, "joint7"), snprintf(b.cut[1], 32, "Neck");
    b.nkeep = 1, snprintf(b.keep[0], 32, "joint3");
    decalbox_put(f, "ssb64", "fox", &b, NULL);
    // mario: skip, its box cleared
    CHECK(decalbox_get(f, "ssb64", "mario", &b));
    b.has[1] = false, b.skip = true;
    decalbox_put(f, "ssb64", "mario", &b, NULL);
    // a new one between them, another at the end
    DecalBox n;
    memset(&n, 0, sizeof n);
    n.side = 'f', n.has[0] = true, n.box[0][0] = -1, n.box[0][1] = 1, n.box[0][2] = 1, n.box[0][3] = 2;
    decalbox_put(f, "ssb64", "link", &n, "anchor joint0 at the bind pose (0, 0, 0); height 5");
    decalbox_put(f, "ultimate", "zelda", &n, NULL);
    char *t = decalbox_text(f);
    const char *want = "# head\n\n[ssb64.fox]\n# anchor joint0\n# notes: the jacket\nside = \"both\"\nfront = [-1, 2, 3, 4]\nlook = \"later\"\n"
                       "back = [-2.5, 1, 2.125, 5]\ncut = [\"joint7\", \"Neck\"]\nkeep = [\"joint3\"]\n\n"
                       "[ssb64.link]\n# anchor joint0 at the bind pose (0, 0, 0); height 5\nside = \"front\"\nfront = [-1, 1, 1, 2]\n\n"
                       "[ssb64.mario]\nskip = true\n\n[ultimate.zelda]\nside = \"front\"\nfront = [-1, 1, 1, 2]\n";
    CHECK(t && !strcmp(t, want));
    if (t && strcmp(t, want)) fprintf(stderr, "  got:\n%s\n  want:\n%s\n", t, want);
    DecalBoxFile *g = decalbox_parse(t);
    CHECK(decalbox_get(g, "ssb64", "fox", &b) && b.side == '2' && b.has[1] && fabsf(b.box[1][2] - 2.125F) < 1e-6F && b.ncut == 2 && !strcmp(b.cut[1], "Neck") &&
          b.nkeep == 1 && !strcmp(b.keep[0], "joint3"));
    CHECK(decalbox_get(g, "ssb64", "mario", &b) && b.skip && !b.has[0] && !b.has[1] && decalbox_side(&b) == 0);
    free(t);
    // the side's resolution: a side without its box takes the other's
    memset(&b, 0, sizeof b);
    b.side = 'f', b.has[1] = true;
    CHECK(decalbox_side(&b) == 'b');
    b.side = '2', b.has[0] = true, b.has[1] = false;
    CHECK(decalbox_side(&b) == 'f');
    char num[24];
    decalbox_num(num, sizeof num, 223.343506F);
    CHECK(!strcmp(num, "223.3435"));
    decalbox_num(num, sizeof num, -0.00001F);
    CHECK(!strcmp(num, "0"));
    decalbox_free(f), decalbox_free(g);
}


// --- the suit's files (app/suitedit.h) ----------------------------------------------------------------------------------------------

static const char *const kSuitGames[] = { "ssb64", "melee", "brawl", "sm4sh", "ultimate" };

static void test_suit_files(const char *data)
{
    for (int g = 0; g < 5; g++) {
        char in[1024];
        snprintf(in, sizeof in, "%s/suits/%s.toml", data, kSuitGames[g]);
        char *a = slurp(in);
        if (!a) continue;
        SuitText *t = suittext_parse(a);
        char *b = suittext_text(t);
        CHECK(b && !strcmp(a, b));
        free(b);
        // every block put with its own values (as the studio's save with nothing changed): no byte moves
        int blocks = 0;
        for (int i = 0; i < suittext_count(t); i++) {
            char key[96];
            snprintf(key, sizeof key, "%s", suittext_key(t, i));
            char *dot = strchr(key, '.');
            if (dot) *dot = 0;
            SuitEntry e;
            if (!suittext_entry(t, key, dot ? dot + 1 : NULL, &e)) continue;
            suittext_put_entry(t, key, dot ? dot + 1 : NULL, &e, &e, NULL);
            blocks++;
        }
        b = suittext_text(t);
        CHECK(b && !strcmp(a, b));
        if (b && strcmp(a, b)) fprintf(stderr, "  %s changed on putting its blocks back\n", in);
        CHECK(blocks > 0);
        // and as a match reads it: the same entries as suitfile_load's
        SuitFile *f = suitfile_load(in);
        for (int i = 0; i < suittext_count(t); i++) {
            char key[96];
            snprintf(key, sizeof key, "%s", suittext_key(t, i));
            char *dot = strchr(key, '.');
            if (dot) *dot = 0;
            SuitEntry x, y;
            bool hx = suittext_resolve(t, key, dot ? dot + 1 : NULL, &x, NULL), hy = suitfile_resolve(f, key, dot ? dot + 1 : NULL, &y, NULL);
            CHECK(hx == hy);
            if (hx && hy) {
                for (int k = 0; k < SUIT_ENTRY_KEYS; k++) {
                    char lx[1024], ly[1024];
                    suit_entry_line(&x, false, kSuitEntryKey[k], lx, sizeof lx);
                    suit_entry_line(&y, false, kSuitEntryKey[k], ly, sizeof ly);
                    CHECK(!strcmp(lx, ly));
                }
            }
        }
        suitfile_free(f);
        free(a), free(b);
        suittext_free(t);
    }
    char in[1024];
    snprintf(in, sizeof in, "%s/suits/sets.toml", data);
    char *a = slurp(in);
    if (a) {
        SuitText *t = suittext_parse(a);
        char *b = suittext_text(t);
        CHECK(b && !strcmp(a, b));
        free(a), free(b);
        suittext_free(t);
    }
}

static const char kSuitSample[] =
    "# head comment\n"
    "\n"
    "[mario]\n"
    "# humanoid: shirt and pants from the joints' names\n"
    "how = \"auto\"\n"
    "body = \"humanoid\"\n"
    "shirt = [\"joint6\"]\n"
    "pants = [\"joint1\"]\n"
    "none = [\"joint10\", \"joint11\"]\n"
    "hide = []\n"
    "bare = []\n"
    "cut_above = 0.000\n"
    "cut_below = 0.000\n"
    "tee_hem = 0.6\n"
    "mystery = 7   # a key this writer doesn't know\n"
    "\n"
    "[luigi]\n"
    "how = \"auto\"\n"
    "body = \"humanoid\"\n"
    "shirt = [\"joint6\"]\n"
    "\n";

static void test_suit_edit(const char *out)
{
    SuitText *t = suittext_parse(kSuitSample);
    SuitEntry was, now;
    CHECK(suittext_entry(t, "mario", NULL, &was));
    now = was;
    snprintf(now.how, sizeof now.how, "manual");
    snprintf(now.shirt[now.nshirt++], SUIT_NAME, "joint10");
    CHECK(!strcmp(now.none[0], "joint10"));
    memmove(now.none[0], now.none[1], sizeof now.none[0] * (size_t)(now.nnone - 1)), now.nnone--;
    snprintf(now.hide[now.nhide++], SUIT_NAME, "#3");
    now.offset = 0.02F;
    now.decal[SUIT_D_SHIRT_FRONT][0] = 0.1F, now.decal[SUIT_D_SHIRT_FRONT][1] = 0.05F, now.decal[SUIT_D_SHIRT_FRONT][2] = 1.1F;
    suittext_put_entry(t, "mario", NULL, &was, &now, NULL);
    char *b = suittext_text(t);
    static const char want[] =
        "# head comment\n"
        "\n"
        "[mario]\n"
        "# humanoid: shirt and pants from the joints' names\n"
        "how = \"manual\"\n"
        "body = \"humanoid\"\n"
        "shirt = [\"joint6\", \"joint10\"]\n"
        "pants = [\"joint1\"]\n"
        "none = [\"joint11\"]\n"
        "hide = [\"#3\"]\n"
        "bare = []\n"
        "cut_above = 0.000\n"
        "cut_below = 0.000\n"
        "offset = 0.0200\n"
        "shirt_front = [0.100, 0.050, 1.100]\n"
        "tee_hem = 0.6\n"
        "mystery = 7   # a key this writer doesn't know\n"
        "\n"
        "[luigi]\n"
        "how = \"auto\"\n"
        "body = \"humanoid\"\n"
        "shirt = [\"joint6\"]\n"
        "\n";
    CHECK(b && !strcmp(b, want));
    if (b && strcmp(b, want)) fprintf(stderr, "  the edit wrote:\n%s", b);
    free(b);
    // read back as a match reads it
    char path[1024];
    snprintf(path, sizeof path, "%s/propfiles_suit.toml", out);
    CHECK(suittext_save(t, path));
    SuitFile *f = suitfile_load(path);
    SuitEntry r;
    CHECK(suitfile_resolve(f, "mario", NULL, &r, NULL));
    CHECK(!strcmp(r.how, "manual") && r.nshirt == 2 && r.nnone == 1 && r.nhide == 1 && fabsf(r.offset - 0.02F) < 1e-6F);
    CHECK(fabsf(r.decal[SUIT_D_SHIRT_FRONT][2] - 1.1F) < 1e-6F);
    // a costume's own block: after the fighter's, before luigi; what it inherits left out
    SuitEntry c = r;
    c.offset = 0.03F;
    suittext_put_entry(t, "mario", "c02", NULL, &c, &r);
    b = suittext_text(t);
    const char *cb = b ? strstr(b, "[mario.c02]\n") : NULL;
    CHECK(cb && cb < strstr(b, "[luigi]") && cb > strstr(b, "mystery"));
    CHECK(cb && !strncmp(cb, "[mario.c02]\nhow = \"manual\"\nbody = \"humanoid\"\noffset = 0.0300\n\n[luigi]", 69));
    if (cb && strncmp(cb, "[mario.c02]\nhow = \"manual\"\nbody = \"humanoid\"\noffset = 0.0300\n\n[luigi]", 69)) fprintf(stderr, "  the new block:\n%s", cb);
    free(b);
    SuitEntry rc;
    bool own = false;
    CHECK(suittext_resolve(t, "mario", "c02", &rc, &own) && own && fabsf(rc.offset - 0.03F) < 1e-6F && rc.nshirt == 2 && rc.nhide == 1);
    // taken out again: the text as it was before
    suittext_remove(t, "mario.c02");
    CHECK(!suittext_has(t, "mario.c02"));
    b = suittext_text(t);
    CHECK(b && !strcmp(b, want));
    free(b);
    suitfile_free(f);
    suittext_free(t);
}

static void test_suit_sets(const char *data, const char *out)
{
    char in[1024], path[1024];
    snprintf(in, sizeof in, "%s/suits/sets.toml", data);
    snprintf(path, sizeof path, "%s/propfiles_sets.toml", out);
    char *a = slurp(in);
    if (!a) return;
    SuitSets s;
    suit_sets_load(&s, in);
    const SuitSet *biz = suit_sets_find(&s, "business");
    CHECK(biz != NULL);
    if (!biz) return free(a);
    SuitText *t = suittext_parse(a);
    SuitSet now = *biz;
    now.color[0] = 0x33, now.color[1] = 0x66, now.color[2] = 0x99;
    suittext_put_set(t, biz, &now);
    SuitTuning tw = s.tuning;
    tw.skirt_length = 0.7F, tw.skirt_gravity = 0.005F;
    suittext_put_tuning(t, &s.tuning, &tw);
    CHECK(suittext_save(t, path));
    SuitSets r;
    suit_sets_load(&r, path);
    const SuitSet *rb = suit_sets_find(&r, "business");
    CHECK(rb && rb->color[0] == 0x33 && rb->color[1] == 0x66 && rb->color[2] == 0x99 && !strcmp(rb->file[SUIT_D_SHIRT_FRONT], biz->file[SUIT_D_SHIRT_FRONT]));
    CHECK(fabsf(r.tuning.skirt_length - 0.7F) < 1e-6F && fabsf(r.tuning.skirt_gravity - 0.005F) < 1e-7F);
    CHECK(fabsf(r.tuning.skirt_damping - kSuitTuningDefault.skirt_damping) < 1e-7F && r.tuning.smooth == kSuitTuningDefault.smooth);
    // the other sets' blocks unchanged; the colour back to the default and the knobs too: the file as it was
    suittext_put_set(t, &now, biz);
    suittext_put_tuning(t, &tw, &s.tuning);
    char *b = suittext_text(t);
    CHECK(b && !strncmp(a, b, strlen(a)));   // ([tuning] stays, empty, at the end)
    free(a), free(b);
    suittext_free(t);
}

// The extent of a glasses mesh (min, max per axis) and its draws.
static void glasses_extent(int style, f32 lo[3], f32 hi[3], u32 *nd, u32 *nv)
{
    RmModel rm;
    eye_glasses_build_style(&rm, style);
    for (int k = 0; k < 3; k++) lo[k] = 1e9F, hi[k] = -1e9F;
    for (u32 i = 0; i < rm.nv; i++)
        for (int k = 0; k < 3; k++) lo[k] = fminf(lo[k], rm.v[i].pos[k]), hi[k] = fmaxf(hi[k], rm.v[i].pos[k]);
    *nd = rm.nd, *nv = rm.nv;
    rm_free(&rm);
}

static void test_glasses_styles(void)
{
    f32 sl[3], sh[3], rl[3], rh[3];
    u32 snd, snv, rnd, rnv;
    glasses_extent(EYE_GLASSES_SHADES, sl, sh, &snd, &snv);
    glasses_extent(EYE_GLASSES_ROUND, rl, rh, &rnd, &rnv);
    CHECK(snd == 2 && snv > 0);              // the sunglasses: frame and lenses
    CHECK(rnd == 3 && rnv > 0);              // the round ones: rims, lenses, highlight
    // the same frame: centred on x = 0, within 0.1 of the sunglasses' width, the temples as deep, the front as far out
    CHECK(fabsf(rl[0] + rh[0]) < 0.01F && fabsf((rh[0] - rl[0]) - (sh[0] - sl[0])) < 0.1F);
    CHECK(fabsf(rl[2] - sl[2]) < 0.1F && fabsf(rh[2] - sh[2]) < 0.05F);
    CHECK(rh[1] < 0.5F && rl[1] > -0.5F);   // the lens circles about the eye line
    CHECK(eye_glasses_style_parse("round") == EYE_GLASSES_ROUND && eye_glasses_style_parse("shades") == EYE_GLASSES_SHADES &&
          eye_glasses_style_parse("x") < 0 && eye_glasses_style_parse(NULL) < 0 && !strcmp(eye_glasses_style_name(EYE_GLASSES_ROUND), "round"));
}

int main(int argc, char **argv)
{
    const char *data = argc > 1 ? argv[1] : "data";
    const char *out = argc > 2 ? argv[2] : ".";
    test_anchor_files(data, out);
    test_anchor_edit(out);
    test_box_file(data, out);
    test_box_edit();
    test_suit_files(data);
    test_suit_edit(out);
    test_suit_sets(data, out);
    test_glasses_styles();
    if (fails) fprintf(stderr, "%d failed\n", fails);
    else printf("propfiles: ok\n");
    return fails ? 1 : 0;
}
