// frontend_weebart — the WEEB TRASH theme's art table (weebart.h): art.toml's entries kept only when their pictures are on disk, found by the
// fighter's id and game (a fighter of another game gets nothing) or by its kind, the attribution card (character, series, the character's link), and a
// missing table or folder meaning no art without error; the pictures read from a pack beside the folder (sm_filepack.h: a shipped
// bundle's) exactly as from loose files, the bake's hash the same either way.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utime.h>

#include "manifest.h"
#include "sm_filepack.h"
#include "weebart.h"
#include "weebcut.h"

static int s_fail;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); s_fail++; } } while (0)

static void put(const char *dir, const char *rel, const char *text)
{
    char p[512];
    snprintf(p, sizeof p, "%s/%s", dir, rel);
    FILE *f = fopen(p, "wb");
    if (f) fputs(text, f), fclose(f);
}

int main(void)
{
    char dir[] = "/tmp/weebart_test_XXXXXX";
    CHECK(mkdtemp(dir) != NULL, "mkdtemp");
    char sub[600];
    snprintf(sub, sizeof sub, "%s/ssb64", dir), mkdir(sub, 0755);
    snprintf(sub, sizeof sub, "%s/melee", dir), mkdir(sub, 0755);
    put(dir, "ssb64/captain_falcon.png", "x"), put(dir, "ssb64/captain_falcon_c1.png", "x");
    put(dir, "melee/mario.png", "x");
    
    const char *toml =
        "# a comment\n\n"
        "[[art]]\ngame = \"ssb64\"\nfighter = \"captain_falcon\"\nkind = \"captain\"\ncharacter = \"Iwakura Lain\"\ntag = \"iwakura_lain\"\n"
        "series = \"Serial Experiments Lain\"\nmal = 149786\nimage = \"ssb64/captain_falcon.png\"\n\n"
        "[[art]]\ngame = \"ssb64\"\nfighter = \"captain_falcon\"\nkind = \"captain\"\ncharacter = \"Second\"\ncostume = 1\nimage = \"ssb64/captain_falcon_c1.png\"\n\n"
        "[[art]]\ngame = \"melee\"\nfighter = \"mario\"\nkind = \"mario\"\ncharacter = \"Monkey D. Luffy\"\ntag = \"monkey_d._luffy\"\nseries = \"One Piece\"\n"
        "mal = 5930857\nimage = \"melee/mario.png\"\n\n"
        "[[art]]\ngame = \"ssb64\"\nfighter = \"ness\"\nkind = \"ness\"\ncharacter = \"Ikari Shinji\"\nimage = \"ssb64/ness.png\"\n\n"
        "[[art]]\ngame = \"ssb64\"\nfighter = \"fox\"\nkind = \"fox\"\ncharacter = \"Escapes\"\nimage = \"../../etc/passwd\"\n\n"
        "[[art]]\ngame = \"nogame\"\nfighter = \"link\"\nkind = \"link\"\nimage = \"ssb64/captain_falcon.png\"\n";
    WeebArt out[8];
    const int n = weebart_parse(toml, dir, out, 8);
    CHECK(n == 3, "three entries kept (a missing picture, a path out of the folder and an unknown game dropped), got %d", n);
    CHECK(!strcmp(out[0].fighter, "captain_falcon") && out[0].game == MGAME_SSB64 && !strcmp(out[0].kind, "captain") && out[0].mal == 149786, "first entry's fields");
    CHECK(out[2].game == MGAME_MELEE && !strcmp(out[2].character, "Monkey D. Luffy") && out[1].costume == 1, "second entry's fields");
    CHECK(strstr(out[0].image, "captain_falcon.png") && out[0].image[0] == '/', "paths are absolute: %s", out[0].image);

    // the face boxes (faces.toml): by the image's relative path; none found or not named: the centre; a box past the picture ignored
    CHECK(out[0].face[0] == 0.5f && out[0].face[1] == 0.5f && out[0].face[2] == 0.0f, "no faces file: the centre");
    const char *faces = "# x\n[faces]\n\"ssb64/captain_falcon.png\" = [0.25, 0.1, 0.5, 0.3]   # 1 face\n"
                        "\"ssb64/captain_falcon_c1.png\" = [0.5, 0.5, 0, 0]\n\"melee/mario.png\" = [0.8, 0.1, 0.5, 0.3]\n\"../x.png\" = [0.1, 0.1, 0.1, 0.1]\n";
    const int nf = weebart_parse_faces(faces, out, n);
    CHECK(nf == 2, "two boxes set (one out of the picture), got %d", nf);
    CHECK(out[0].face[0] == 0.25f && out[0].face[1] == 0.1f && out[0].face[2] == 0.5f && out[0].face[3] == 0.3f, "the first picture's box");
    CHECK(out[1].face[0] == 0.5f && out[1].face[2] == 0.0f, "no face: the centre");
    CHECK(out[2].face[0] == 0.5f && out[2].face[2] == 0.0f, "a box past the picture's edge: ignored (the centre)");

    // the cut-outs (cut.toml): by the image's relative path, only when the cut-out's file is there; "" (kept whole) or out of the folder: none
    snprintf(sub, sizeof sub, "%s/cut", dir), mkdir(sub, 0755);
    put(dir, "cut/falcon.png", "x");
    const char *cuts = "[cut]\n\"ssb64/captain_falcon.png\" = [\"cut/falcon.png\", 0.41]   # cut\n\"ssb64/captain_falcon_c1.png\" = [\"\", 0.01]\n"
                       "\"melee/mario.png\" = [\"cut/missing.png\", 0.5]\n\"melee/mario.png\" = [\"../x.png\", 0.5]\n";
    CHECK(out[0].cut[0] == 0, "no cut file: none");
    const int nc = weebart_parse_cuts(cuts, dir, out, n);
    CHECK(nc == 1 && strstr(out[0].cut, "/cut/falcon.png") && out[0].cut[0] == '/', "one cut-out set (absolute), got %d: %s", nc, out[0].cut);
    CHECK(!out[1].cut[0] && !out[2].cut[0], "kept whole, a missing file and a path out of the folder: none");

    // the table by folder: found by id and game, and by kind
    CHECK(weebart_set_dir(dir) == 0, "no art.toml yet: none");
    char path[640];
    snprintf(path, sizeof path, "%s/art.toml", dir);
    put(dir, "art.toml", toml);
    CHECK(weebart_set_dir("") == 0 && weebart_count() == 0, "no folder: none");
    CHECK(weebart_set_dir(dir) == 3, "table loaded");
    CHECK(weebart_find(MGAME_SSB64, "captain_falcon", 0) != NULL, "falcon has art in ssb64");
    CHECK(weebart_find(MGAME_SSB64, "captain_falcon", 1) && !strcmp(weebart_find(MGAME_SSB64, "captain_falcon", 1)->character, "Second"), "costume 1 has its own");
    CHECK(!strcmp(weebart_find(MGAME_SSB64, "captain_falcon", 2)->character, "Iwakura Lain"), "costume 2 of two entries wraps to the first");
    CHECK(weebart_find(MGAME_MELEE, "captain_falcon", 0) == NULL, "no art for falcon in melee: nothing borrowed from another game");
    CHECK(weebart_find(MGAME_MELEE, "mario", 0) && !weebart_find(MGAME_SSB64, "mario", 0), "mario has art in melee only");
    CHECK(weebart_find_kind("ssb64", "captain", 0) && !weebart_find_kind("melee", "captain", 0), "by kind (the studio's fighter name)");
    CHECK(weebart_find(MGAME_SSB64, NULL, 0) == NULL, "no id");

    CreditCard c;
    weebart_card(weebart_find(MGAME_SSB64, "captain_falcon", 0), &c);
    CHECK(!strcmp(c.title, "Iwakura Lain") && c.nurl == 1 && !strcmp(c.url[0], "https://myanimelist.net/character/149786"), "card: title and the character's link: %s", c.url[0]);
    CHECK(c.nlines == 1 && !strcmp(c.lines[0], "Serial Experiments Lain") && strstr(c.image, "captain_falcon.png"), "card: the series and the picture");
    CHECK(weebart_hash(MGAME_SSB64) != weebart_hash(MGAME_MELEE), "the bake's hash differs per game");
    const unsigned long long h0 = weebart_hash(MGAME_SSB64);
    put(dir, "cut.toml", cuts);
    weebart_set_dir("");
    CHECK(weebart_set_dir(dir) == 3 && weebart_find(MGAME_SSB64, "captain_falcon", 0)->cut[0], "cut.toml beside art.toml read");
    CHECK(weebart_hash(MGAME_SSB64) != h0 && weebart_hash(MGAME_MELEE) != 0, "a cut-out changes its game's bake hash");

    // a picture that disappears: the table drops it when reloaded
    unlink((snprintf(path, sizeof path, "%s/ssb64/captain_falcon.png", dir), path));
    weebart_set_dir("");
    CHECK(weebart_set_dir(dir) == 2 && weebart_find(MGAME_SSB64, "captain_falcon", 0)->costume == 1, "a missing image drops that costume: the other answers");

    // the roster (weebart_set_manifest): only playable fighters wear a picture; a form of a playable one (Nana) wears its fighter's, costume for costume
    put(dir, "melee/popo.png", "x"), put(dir, "melee/popo_c1.png", "x"), put(dir, "melee/nana.png", "x"), put(dir, "melee/mh.png", "x");
    put(dir, "art.toml",
        "[[art]]\ngame = \"melee\"\nfighter = \"ice_climbers\"\nkind = \"popo\"\ncharacter = \"Popo's\"\nimage = \"melee/popo.png\"\n\n"
        "[[art]]\ngame = \"melee\"\nfighter = \"ice_climbers\"\nkind = \"popo\"\ncostume = 1\ncharacter = \"Popo's 1\"\nimage = \"melee/popo_c1.png\"\n\n"
        "[[art]]\ngame = \"melee\"\nfighter = \"nana\"\nkind = \"nana\"\ncharacter = \"Nana's\"\nimage = \"melee/nana.png\"\n\n"
        "[[art]]\ngame = \"melee\"\nfighter = \"master_hand\"\nkind = \"masterhand\"\ncharacter = \"MH\"\nimage = \"melee/mh.png\"\n\n"
        "[[art]]\ngame = \"melee\"\nfighter = \"mario\"\nkind = \"mario\"\ncharacter = \"Mario's\"\nimage = \"melee/mario.png\"\n");
    static Manifest mf;
    char err[128];
    CHECK(manifest_parse(&mf,
                         "[fighter.mario]\nname = \"Mario\"\nmelee = { kind = \"mario\" }\n"
                         "[fighter.ice_climbers]\nname = \"IC\"\nmelee = { kind = \"popo\", partner = \"nana\" }\n"
                         "[fighter.nana]\nname = \"Nana\"\nforms_of = \"ice_climbers\"\nplayable = false\nmelee = { kind = \"nana\" }\n"
                         "[fighter.master_hand]\nname = \"MH\"\nplayable = false\nmelee = { kind = \"masterhand\" }\n",
                         err, sizeof err) == 0, "manifest: %s", err);
    weebart_set_dir("");
    CHECK(weebart_set_dir(dir) == 5, "the roster's table loaded");
    CHECK(!strcmp(weebart_find_kind("melee", "nana", 0)->character, "Nana's"), "no manifest: every entry its own fighter's");
    weebart_set_manifest(&mf);
    CHECK(!strcmp(weebart_find_kind("melee", "nana", 0)->character, "Popo's") && !strcmp(weebart_find_kind("melee", "nana", 1)->character, "Popo's 1"),
          "Nana wears Popo's picture, costume for costume");
    CHECK(!strcmp(weebart_find(MGAME_MELEE, "nana", 1)->character, "Popo's 1"), "by id too");
    CHECK(weebart_find_kind("melee", "masterhand", 0) == NULL && weebart_find(MGAME_MELEE, "master_hand", 0) == NULL, "a boss off the roster: none");
    CHECK(!strcmp(weebart_find_kind("melee", "mario", 0)->character, "Mario's") && !strcmp(weebart_find_kind("melee", "popo", 0)->character, "Popo's"), "the roster keeps its own");
    weebart_set_manifest(NULL);

    // a mask joined with its picture (weebcut.h): the matte as alpha, the picture's colour where it is at least half, under the rest the
    // solid texels' colour bled out (weeb_cutout.py's bleed()), the clear texels away from any alpha left alone
    {
        enum { W = 24, H = 12 };
        static unsigned char pic[W * H * 4], mask[W * H];
        for (int i = 0; i < W * H; i++) {
            const int x = i % W, y = i / W;
            pic[i * 4] = (unsigned char)(x * 10), pic[i * 4 + 1] = (unsigned char)(y * 20), pic[i * 4 + 2] = 77, pic[i * 4 + 3] = 255;
            mask[i] = x < 6 ? 255 : x == 6 ? 128 : x == 7 ? 127 : x == 8 ? 20 : 0;   // (solid to x 6, then half, faint, clear)
        }
        static unsigned char ref[W * H * 4];
        memcpy(ref, pic, sizeof pic);
        CHECK(weebcut_join(pic, mask, W, H) == 0, "every shown texel reached");
        int bad = 0;
        for (int i = 0; i < W * H; i++) bad += pic[i * 4 + 3] != mask[i] || (mask[i] >= 128 && memcmp(pic + i * 4, ref + i * 4, 3));
        CHECK(!bad, "alpha from the mask, the solid texels' colour kept (%d off)", bad);
        const unsigned char *t7 = pic + (5 * W + 7) * 4, *t9 = pic + (5 * W + 9) * 4, *t20 = pic + (5 * W + 20) * 4;
        CHECK(t7[0] < 70 && t7[0] >= 40 && t7[1] >= 95 && t7[1] <= 105 && t7[2] == 77, "a half-clear texel takes the solid ones' colour: %d %d %d", t7[0], t7[1], t7[2]);
        CHECK(t9[0] < 70 && t9[2] == 77, "a clear one beside a shown one too: %d", t9[0]);
        CHECK(!memcmp(t20, ref + (5 * W + 20) * 4, 3), "a clear one far off keeps the picture's");
        memset(mask, 0, sizeof mask), memcpy(pic, ref, sizeof pic);
        CHECK(weebcut_join(pic, mask, W, H) == 0 && pic[3] == 0 && pic[0] == ref[0], "an empty mask: all clear, the picture's colour");
        CHECK(weebcut_is_mask_name("/a/cut/img/1.mask.png") && !weebcut_is_mask_name("/a/cut/img/1.png") && !weebcut_is_mask_name(NULL), "a mask by its name");
    }

    // the pictures in a pack (a shipped bundle: <theme>/media.smpack beside media/, which keeps the tables): the same entries, cut-outs and
    // bake hash as the loose files they were packed from
    {
        char root[] = "/tmp/weebart_pack_XXXXXX";
        CHECK(mkdtemp(root) != NULL, "mkdtemp");
        char media[600], d[700], pk[700];
        snprintf(media, sizeof media, "%s/media", root), mkdir(media, 0755);
        snprintf(d, sizeof d, "%s/ssb64", media), mkdir(d, 0755);
        snprintf(d, sizeof d, "%s/cut", media), mkdir(d, 0755);
        const char *names[3] = { "ssb64/captain_falcon.png", "ssb64/captain_falcon_c1.png", "cut/falcon.mask.png" };
        const char *bytes[3] = { "picture zero", "picture one", "mask" };
        const unsigned char *data[3];
        size_t sizes[3];
        s64 mt[3];
        for (int i = 0; i < 3; i++) {
            put(media, names[i], bytes[i]);
            snprintf(d, sizeof d, "%s/%s", media, names[i]);
            struct utimbuf ut = { 1700000000 + i, 1700000000 + i };
            utime(d, &ut);
            data[i] = (const unsigned char *)bytes[i], sizes[i] = strlen(bytes[i]), mt[i] = 1700000000 + i;
        }
        put(media, "art.toml", toml);
        put(media, "cut.toml", "[cut]\n\"ssb64/captain_falcon.png\" = [\"cut/falcon.mask.png\", 0.4]\n");
        weebart_set_dir("");
        CHECK(weebart_set_dir(media) == 2 && weebart_find(MGAME_SSB64, "captain_falcon", 0)->cut[0], "loose: two entries, a cut-out");
        const unsigned long long hl = weebart_hash(MGAME_SSB64);
        snprintf(pk, sizeof pk, "%s/media" SMPACK_EXT, root);
        CHECK(smpack_write(pk, 3, names, data, sizes, mt), "pack written");
        for (int i = 0; i < 3; i++) unlink((snprintf(d, sizeof d, "%s/%s", media, names[i]), d));
        smfile_forget();
        weebart_set_dir("");
        CHECK(weebart_set_dir(media) == 2, "packed: the same two entries");
        const WeebArt *a = weebart_find(MGAME_SSB64, "captain_falcon", 0);
        CHECK(a && a->cut[0] && strstr(a->cut, "/media/cut/falcon.mask.png"), "packed: the cut-out found, named as its loose path");
        CHECK(weebart_hash(MGAME_SSB64) == hl, "packed: the bake's hash as the loose files'");
        size_t n = 0;
        unsigned char *b = a ? smfile_read(a->image, &n) : NULL;
        CHECK(b && n == strlen("picture zero") && !memcmp(b, "picture zero", n), "packed: the picture's bytes");
        free(b);
        put(media, names[0], "a new loose one");   // (a loose file over the pack: the loose one)
        b = a ? smfile_read(a->image, &n) : NULL;
        CHECK(b && !strcmp((const char *)b, "a new loose one"), "the loose file first");
        free(b);
        smfile_forget();
        unlink(pk);
    }
    printf(s_fail ? "frontend_weebart: %d failures\n" : "frontend_weebart: ok\n", s_fail);
    return s_fail ? 1 : 0;
}
