// uiart_bakecells — the baked portraits' cell cache (bakecells.h): the keys (every input moves exactly the pictures it
// affects: a fighter's crop its cell alone, the theme's rules the themed pictures, a game's light that game's pictures
// under the game-lit preset, the look every picture), the pack's round trip (pictures, meta, markers), the per-costume
// and age limits, a malformed pack refused, and the pack through the import cache (argv[1]: a scratch directory).
// No game data. Exit 1 on the first failure.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bakecells.h"

static int s_fail;
#define CHECK(c, ...)                                                   \
    do {                                                                \
        if (!(c)) {                                                     \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);                 \
            printf(__VA_ARGS__);                                        \
            printf("\n");                                               \
            s_fail = 1;                                                 \
        }                                                               \
    } while (0)

// A made-up select screen: fighters in several games, each with a cell and a full portrait, themed or not.
#define NF 6
typedef struct Screen {
    BakeSpec spec[NF];
    s32 game[NF];
    bool themed[NF];
    s32 light;
    u64 glight[5];
    u64 look;
    u64 rules;
} Screen;

static u64 bake_of(s32 f)
{
    char item[16];
    snprintf(item, sizeof item, "%d/0", (int)f);
    static const char *const kGames[5] = { "ssb64", "melee", "brawl", "sm4sh", "ultimate" };
    SmCacheKey k = { kGames[f % 5], "bakeport", item, 0x1234u + (u64)f, BAKEPORT_VERSION };
    return bakecells_bake_id(&k);
}

static void keys(const Screen *w, u64 out[NF * 2])
{
    for (s32 f = 0; f < NF; f++) {
        BakeCellInputs in = { bake_of(f), BAKECELL_CELL, 160, 152, &w->spec[f], w->light, w->glight[w->game[f]], w->look, w->themed[f], w->rules };
        out[2 * f] = bakecells_key(&in);
        in.what = BAKECELL_FULL, in.w = in.h = 512;
        out[2 * f + 1] = bakecells_key(&in);
    }
}

// The pictures (bit 2f: fighter f's cell, 2f + 1 its full portrait) whose keys differ between a and b.
static u32 moved(const Screen *a, const Screen *b)
{
    u64 ka[NF * 2], kb[NF * 2];
    keys(a, ka), keys(b, kb);
    u32 m = 0;
    for (s32 i = 0; i < NF * 2; i++) m |= (ka[i] != kb[i]) << i;
    return m;
}

static void keying(void)
{
    static BakeSpecs none;   // (no file: the defaults)
    Screen w;
    memset(&w, 0, sizeof w);
    for (s32 f = 0; f < NF; f++) {
        w.spec[f] = bake_spec_resolve(&none, f % 5, "mario", 0);
        w.game[f] = f % 5;
        w.themed[f] = f >= 3;   // fighters 3..5 show the theme costume
    }
    w.light = BAKE_LIGHT_PORTRAIT;
    w.look = 0xAAAA;
    w.rules = 0x5555;
    u64 k[NF * 2];
    keys(&w, k);
    for (s32 i = 0; i < NF * 2; i++)
        for (s32 j = i + 1; j < NF * 2; j++) CHECK(k[i] != k[j], "pictures %d and %d share a key", (int)i, (int)j);

    Screen x = w;
    CHECK(moved(&w, &x) == 0, "the same inputs, the same keys");
    x.spec[2].zoom = 1.3F;
    CHECK(moved(&w, &x) == 1u << 4, "a fighter's zoom: its cell alone (moved %#x)", moved(&w, &x));
    x = w, x.spec[2].off[1] = 0.05F;
    CHECK(moved(&w, &x) == 1u << 4, "a fighter's offset: its cell alone");
    x = w, x.spec[1].crop_zoom = 1.1F, x.spec[1].crop_off[0] = 0.02F;
    CHECK(moved(&w, &x) == 1u << 2, "the globals' crop (resolved into one fighter): its cell alone");
    x = w, x.spec[0].anchor = BAKE_ANCHOR_BODY;
    CHECK(moved(&w, &x) == 1u << 0, "the anchor: the cell alone");
    x = w, x.spec[0].has_head = true, x.spec[0].head[2] = 0.4F;
    CHECK(moved(&w, &x) == 1u << 0, "a head marked by hand: the cell alone");
    x = w, x.spec[0].head[2] = 0.4F;
    CHECK(moved(&w, &x) == 0, "a head mark that isn't in use moves nothing");
    x = w, x.spec[3].sil_outline = true;
    CHECK(moved(&w, &x) == 3u << 6, "the outline: the fighter's cell and full portrait");
    x = w, x.spec[2].npop = 1, snprintf(x.spec[2].pop[0], sizeof x.spec[2].pop[0], "HeadN");
    CHECK(moved(&w, &x) == 1u << 4, "a pop-out's bones: the cell alone (its window; moved %#x)", moved(&w, &x));
    {
        BakeCellInputs pi = { 1, BAKECELL_POP, 256, 244, &x.spec[2], w.light, 0, w.look, false, 0, 10.0F, 0.0F }, ci = pi;
        ci.what = BAKECELL_CELL;
        CHECK(bakecells_key(&pi) != bakecells_key(&ci), "the pop-out's picture: a key of its own");
        Screen x2 = x;
        snprintf(x2.spec[2].pop[0], sizeof x2.spec[2].pop[0], "NeckN");
        const BakeCellInputs pj = { 1, BAKECELL_POP, 256, 244, &x2.spec[2], w.light, 0, w.look, false, 0, 10.0F, 0.0F };
        CHECK(bakecells_key(&pj) != bakecells_key(&pi), "another bone, another pop-out picture");
    }
    x = w, x.spec[2].expand[0] = 0.3F;
    CHECK(moved(&w, &x) == 0, "an edge expansion that isn't switched on moves nothing (moved %#x)", moved(&w, &x));
    x.spec[2].expand_on = true;
    CHECK(moved(&w, &x) == 1u << 4, "switched on: the cell alone (moved %#x)", moved(&w, &x));
    x.spec[2].npop = 1, snprintf(x.spec[2].pop[0], sizeof x.spec[2].pop[0], "HeadN");
    CHECK(bake_spec_expands(&x.spec[2]) && !bake_spec_has_popout(&x.spec[2]), "the expansion stands in the pop-out's place");
    x.spec[2].expand[0] = 0.0F;
    CHECK(!bake_spec_expands(&x.spec[2]) && bake_spec_has_popout(&x.spec[2]), "no edge set: the pop-out stays");
    x = w, x.spec[2].flat_zoom = 0.8F, x.spec[2].flat_off[1] = 0.2F;
    CHECK(moved(&w, &x) == 0, "the flat framing's own keys move nothing (bakedart resolves them into the crop in the level layout)");
    x = w, x.spec[3].loop_speed[0] = 2.0F, x.spec[3].blend[0] = 4.0F;
    CHECK(moved(&w, &x) == 0, "the live panel's animation moves no picture");
    x = w, x.rules = 0x6666;
    CHECK(moved(&w, &x) == 0xFC0u, "the theme's rules: the themed fighters' pictures (moved %#x)", moved(&w, &x));
    x = w, x.rules = 0;
    Screen y = w;
    for (s32 f = 0; f < NF; f++) y.themed[f] = false;
    y.rules = 0;
    CHECK(moved(&x, &y) == 0, "themed without rules is costume 0 as it is: the same pictures");
    x = w, x.look = 0xBBBB;
    CHECK(moved(&w, &x) == 0xFFFu, "the look: every picture");
    x = w, x.light = BAKE_LIGHT_STUDIO;
    CHECK(moved(&w, &x) == 0xFFFu, "the light preset: every picture");
    x = w, x.glight[2] = 99;
    CHECK(moved(&w, &x) == 0, "a game's light under the portrait preset moves nothing");
    w.light = x.light = BAKE_LIGHT_GAME;
    x.glight[2] = 99;
    CHECK(moved(&w, &x) == 3u << 4, "a game's light, game-lit: that game's fighter alone (moved %#x)", moved(&w, &x));
    SmCacheKey a = { "brawl", "bakeport", "4/0", 7, BAKEPORT_VERSION }, b = a;
    b.source = 8;
    CHECK(bakecells_bake_id(&a) != bakecells_bake_id(&b), "a bake's source (the game image, pack, pose, taxonomy, quality) moves it");
    b = a, b.item = "4/1";
    CHECK(bakecells_bake_id(&a) != bakecells_bake_id(&b), "another costume, another bake");
    b = a, b.version = BAKEPORT_VERSION + 1;
    CHECK(bakecells_bake_id(&a) != bakecells_bake_id(&b), "BAKEPORT_VERSION moves it");
    CHECK(bakecells_missing_key(bakecells_bake_id(&a)) != bakecells_bake_id(&a), "the marker has a key of its own");
    SkRule r[2];
    memset(r, 0x77, sizeof r);   // (the padding's bytes aren't a rule's)
    r[0] = (SkRule){ 3, 0, false, { 0.5F, 0.1F, 0.0F }, 1, false };
    r[1] = r[0];
    const u64 h1 = bakecells_rules_hash(r, 2);
    SkRule q[2];
    memset(q, 0x11, sizeof q);
    q[0] = r[0], q[1] = r[1];
    CHECK(bakecells_rules_hash(q, 2) == h1, "the rules' hash: their fields, not their padding");
    q[1].lab[0] = 0.6F;
    CHECK(bakecells_rules_hash(q, 2) != h1, "a rule's colour moves it");
    CHECK(bakecells_rules_hash(r, 1) != h1 && bakecells_rules_hash(r, 0) == 0, "the count; none: 0");
}

static void picture(u8 *px, u32 w, u32 h, u32 seed)
{
    for (u32 i = 0; i < w * h; i++) {
        const u32 x = i % w, y = i / w;
        px[4 * i] = (u8)(x * 3 + seed), px[4 * i + 1] = (u8)(y * 5), px[4 * i + 2] = (u8)((x ^ y) + seed), px[4 * i + 3] = (u8)(x < w / 2 ? 255 : 128);
    }
}

static BakeCell cell(u64 key, u64 slot, u32 w, u32 h, u32 seed)
{
    BakeCell c;
    memset(&c, 0, sizeof c);
    c.key = key, c.slot = slot, c.w = w, c.h = h;
    c.meta.bake_w = c.meta.bake_h = 1152;
    c.meta.view[5] = 1.0F + (f32)seed, c.meta.cell[2] = 0.75F, c.meta.head_method = 1, c.meta.bake_stamp = 0xFEEDull + seed;
    c.meta.pop[1] = 0.125F, c.meta.pop[3] = 0.5F;
    snprintf(c.meta.pose, sizeof c.meta.pose, "win1@-1 yaw %u", (unsigned)seed);
    if (w) {
        u8 *px = malloc((size_t)w * h * 4);
        picture(px, w, h, seed);
        CHECK(bakecells_encode(px, w, h, &c.z, &c.zlen), "encode");
        free(px);
    }
    return c;
}

static void pack(void)
{
    BakeCells c;
    bakecells_init(&c);
    c.run = 5;
    for (u32 i = 0; i < 4; i++) {
        BakeCell e = cell(100 + i, 1000 + i, 160, 152, i);
        bakecells_put(&c, &e);
    }
    BakeCell full = cell(200, 2000, 512, 512, 9);
    bakecells_put(&c, &full);
    BakeCell marker = cell(300, 300, 0, 0, 0);
    bakecells_put(&c, &marker);
    CHECK(c.n == 6, "six entries (%d)", (int)c.n);
    BakeCell again = cell(101, 1001, 160, 152, 42);
    bakecells_put(&c, &again);
    CHECK(c.n == 6, "the same key replaced, not added");

    SmWriter w = { 0 };
    bakecells_write(&c, &w);
    BakeCells d;
    CHECK(bakecells_parse(&d, w.buf, w.len), "parse");
    CHECK(d.n == 6 && d.run == 6, "round trip: %d entries, run %u", (int)d.n, (unsigned)d.run);
    s32 i = bakecells_find(&d, 101);
    CHECK(i >= 0 && d.e[i].w == 160 && d.e[i].meta.view[5] == 43.0F && !strcmp(d.e[i].meta.pose, "win1@-1 yaw 42") &&
              d.e[i].meta.bake_stamp == 0xFEEDull + 42 && d.e[i].meta.cell[2] == 0.75F && d.e[i].meta.pop[1] == 0.125F && d.e[i].meta.pop[3] == 0.5F,
          "a picture's meta");
    u8 *px = malloc(160 * 152 * 4), *want = malloc(160 * 152 * 4);
    picture(want, 160, 152, 42);
    CHECK(i >= 0 && bakecells_decode(&d.e[i], px) && !memcmp(px, want, 160 * 152 * 4), "a picture's pixels, exactly");
    free(px), free(want);
    i = bakecells_find(&d, 200);
    u8 *fp = malloc(512 * 512 * 4), *fw = malloc(512 * 512 * 4);
    picture(fw, 512, 512, 9);
    CHECK(i >= 0 && bakecells_decode(&d.e[i], fp) && !memcmp(fp, fw, 512 * 512 * 4), "a full portrait's pixels");
    free(fp), free(fw);
    i = bakecells_find(&d, 300);
    CHECK(i >= 0 && d.e[i].w == 0 && !d.e[i].z, "the marker");
    CHECK(bakecells_find(&d, 999) < 0, "an absent key");
    CHECK(bakecells_remove(&d, 300) && bakecells_find(&d, 300) < 0 && d.n == 5, "remove");

    // a damaged pack: refused whole
    BakeCells bad;
    w.buf[12] ^= 0xFF;   // (the first entry's key: still parses) ...
    CHECK(bakecells_parse(&bad, w.buf, w.len), "a changed key parses");
    bakecells_free(&bad);
    CHECK(!bakecells_parse(&bad, w.buf, w.len / 2) && bad.n == 0, "a truncated pack is refused");
    u32 ver = BAKECELLS_VERSION + 1;
    memcpy(w.buf + 4, &ver, 4);
    CHECK(!bakecells_parse(&bad, w.buf, w.len), "another version is refused");
    free(w.buf);

    // the slot's limit: the least recently used past BAKECELLS_PER_SLOT go
    d.run = 7;
    for (u32 k = 0; k < BAKECELLS_PER_SLOT + 2; k++) {
        BakeCell e = cell(500 + k, 77, 160, 152, k);
        bakecells_put(&d, &e);
    }
    s32 inslot = 0;
    for (s32 k = 0; k < d.n; k++) inslot += d.e[k].slot == 77;
    CHECK(inslot == BAKECELLS_PER_SLOT, "a slot keeps %d (%d)", BAKECELLS_PER_SLOT, (int)inslot);
    CHECK(bakecells_find(&d, 500) < 0 && bakecells_find(&d, 501) < 0 && bakecells_find(&d, 500 + BAKECELLS_PER_SLOT + 1) >= 0,
          "the slot's oldest went");
    // touched: no longer the oldest
    d.run = 8;
    bakecells_touch(&d, bakecells_find(&d, 502));
    BakeCell e = cell(600, 77, 160, 152, 1);
    bakecells_put(&d, &e);
    CHECK(bakecells_find(&d, 502) >= 0 && bakecells_find(&d, 503) < 0, "a picture used this run outlives an older one");
    size_t sum = 0;
    for (s32 k = 0; k < d.n; k++) sum += d.e[k].zlen;
    CHECK(sum == d.bytes, "the bytes add up (%zu, %zu)", sum, d.bytes);
    bakecells_free(&d);
    bakecells_free(&c);
}

static void store(const char *dir)
{
    sm_cache_set_root(dir);
    sm_cache_set_enabled(true);
    BakeCells c;
    bakecells_load(&c);   // (whatever an earlier run left)
    bakecells_free(&c);
    bakecells_init(&c);
    c.run = 3;
    BakeCell e = cell(1, 10, 160, 152, 7);
    bakecells_put(&c, &e);
    CHECK(bakecells_save(&c), "save into the import cache");
    BakeCells d;
    CHECK(bakecells_load(&d) && d.n == 1 && d.run == 4 && bakecells_find(&d, 1) == 0, "load it back");
    bakecells_free(&d);
    bakecells_free(&c);
}

int main(int argc, char **argv)
{
    keying();
    pack();
    if (argc > 1) store(argv[1]);
    if (!s_fail) printf("uiart_bakecells: ok\n");
    return s_fail;
}
