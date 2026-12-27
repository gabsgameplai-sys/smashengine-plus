// uiart_portrait — the select screen's portrait layers in the import cache (portrait.h): what the key
// folds in, and the entry's encoding (a layer, a layer without art, damaged entries). No game data;
// the cache round trip runs in a scratch root under $TMPDIR. Exit 1 on the first failure.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "portrait.h"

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

static void test_key(void)
{
    char item[32];
    SmCacheKey k;
    // no game open: no source identity, so nothing is cached, but the key still names the layer
    CHECK(!portrait_key(MGAME_ULTIMATE, 5, 3, item, sizeof item, &k), "no source without the game open");
    CHECK(!strcmp(item, "5/3") && !strcmp(k.kind, "portrait") && !strcmp(k.game, "ultimate"), "item %s kind %s game %s", item, k.kind, k.game);
    CHECK(k.version == PORTRAIT_VERSION, "version %u", k.version);
    portrait_key(MGAME_BRAWL, 0, 0, item, sizeof item, &k);
    CHECK(!strcmp(k.game, "brawl"), "brawl dir");
    portrait_key(MGAME_SM4SH, 0, 0, item, sizeof item, &k);
    CHECK(!strcmp(k.game, "sm4sh"), "sm4sh dir");
    // the source: the game image's identity mixed with the art version, the layer size and the entry
    // layout; deterministic, and a different image is a different source
    u64 a = portrait_key_source(MGAME_ULTIMATE, 0x1234), b = portrait_key_source(MGAME_ULTIMATE, 0x1235);
    CHECK(a == portrait_key_source(MGAME_ULTIMATE, 0x1234), "deterministic");
    CHECK(a != b && a != 0x1234, "a different image, a different source");
    // entries differ by costume, source and method version
    SmCacheKey k0 = { "ultimate", "portrait", "5/0", a, PORTRAIT_VERSION }, k1 = k0, k2 = k0, k3 = k0;
    k1.item = "5/1";
    k2.source = b;
    k3.version = PORTRAIT_VERSION + 1;
    char p0[1024], p1[1024], p2[1024], p3[1024];
    CHECK(sm_cache_entry_path(&k0, p0, sizeof p0) && sm_cache_entry_path(&k1, p1, sizeof p1) && sm_cache_entry_path(&k2, p2, sizeof p2) &&
              sm_cache_entry_path(&k3, p3, sizeof p3),
          "entry paths");
    CHECK(strcmp(p0, p1) && strcmp(p0, p2) && strcmp(p0, p3), "distinct entries:\n  %s\n  %s\n  %s\n  %s", p0, p1, p2, p3);
}

static void test_entry(void)
{
    RmImage layer = { PORTRAIT_W, PORTRAIT_H, malloc((size_t)PORTRAIT_W * PORTRAIT_H * 4) };
    for (size_t i = 0; i < (size_t)PORTRAIT_W * PORTRAIT_H * 4; i++) layer.rgba[i] = (u8)(i * 7);
    PortraitInfo pi;
    memset(&pi, 0, sizeof pi);
    pi.method = PORTRAIT_REGISTERED;
    pi.score = 0.97F;
    pi.crop = (RmFitRect){ 0.1F, 0.2F, 0.4F, 0.5F };
    SmWriter w = { 0 };
    portrait_entry_encode(&w, &pi, &layer);
    RmImage got;
    PortraitInfo gi;
    CHECK(portrait_entry_decode(w.buf, w.len, &got, &gi) == PORTRAIT_HIT, "decode");
    CHECK(got.w == PORTRAIT_W && got.h == PORTRAIT_H && !memcmp(got.rgba, layer.rgba, (size_t)PORTRAIT_W * PORTRAIT_H * 4), "layer bytes");
    CHECK(gi.method == PORTRAIT_REGISTERED && gi.score == 0.97F && gi.crop.x1 == 0.4F, "info");
    rm_image_free(&got);
    CHECK(portrait_entry_decode(w.buf, w.len - 1, &got, NULL) == PORTRAIT_MISS && !got.rgba, "truncated: a miss");
    u8 *longer = malloc(w.len + 1);
    memcpy(longer, w.buf, w.len);
    longer[w.len] = 0;
    CHECK(portrait_entry_decode(longer, w.len + 1, NULL, NULL) == PORTRAIT_MISS, "trailing bytes: a miss");
    w.buf[0] ^= 1;
    CHECK(portrait_entry_decode(w.buf, w.len, NULL, NULL) == PORTRAIT_MISS, "bad magic: a miss");
    free(longer);
    free(w.buf);
    // a layer of another size (an old PORTRAIT_W/H) is a miss
    RmImage small = { 8, 8, calloc(64, 4) };
    SmWriter ws = { 0 };
    portrait_entry_encode(&ws, &pi, &small);
    CHECK(portrait_entry_decode(ws.buf, ws.len, NULL, NULL) == PORTRAIT_MISS, "other size: a miss");
    free(ws.buf);
    rm_image_free(&small);
    // no art
    SmWriter wa = { 0 };
    portrait_entry_encode_absent(&wa);
    CHECK(portrait_entry_decode(wa.buf, wa.len, NULL, NULL) == PORTRAIT_ABSENT, "absent");
    free(wa.buf);
    // through a scratch cache: stored, read back, decoded
    char root[512];
    const char *tmp = getenv("TMPDIR");
    snprintf(root, sizeof root, "%s/uiart_portrait_XXXXXX", tmp && *tmp ? tmp : "/tmp");
    if (mkdtemp(root)) {
        sm_cache_set_root(root);
        SmCacheKey k = { "ultimate", "portrait", "7/2", portrait_key_source(MGAME_ULTIMATE, 42), PORTRAIT_VERSION };
        SmWriter wc = { 0 };
        portrait_entry_encode(&wc, &pi, &layer);
        CHECK(sm_cache_put(&k, wc.buf, wc.len), "put");
        u8 *bytes;
        size_t n;
        CHECK(sm_cache_get(&k, &bytes, &n) && portrait_entry_decode(bytes, n, NULL, NULL) == PORTRAIT_HIT, "get");
        if (n) free(bytes);
        sm_cache_remove(&k);
        free(wc.buf);
        char cmd[600];
        snprintf(cmd, sizeof cmd, "rm -rf '%s'", root);
        if (system(cmd)) printf("note: couldn't remove %s\n", root);
        sm_cache_set_root(NULL);
    }
    rm_image_free(&layer);
}

// --- the crop parameters (portraitparams.h) -------------------------------------------------------------------

static bool near(f32 a, f32 b, f32 eps) { return a - b < eps && b - a < eps; }
static bool rect_near(RmFitRect a, RmFitRect b, f32 eps)
{
    return near(a.x0, b.x0, eps) && near(a.y0, b.y0, eps) && near(a.x1, b.x1, eps) && near(a.y1, b.y1, eps);
}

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

static void test_params_parse(const char *shipped)
{
    static PortraitParams p, q, d;
    char err[256];
    const char *text = "# a comment\n"
                       "[global]\nzoom = 0.8   # out\noffset_y = 0.25\n"
                       "[ultimate]\nzoom = 1.25\n"
                       "[ultimate.kirby]\nanchor = \"body\"\nzoom = 1.1\n"
                       "[ultimate.mario]\noffset = [0.05, -0.1]\n"
                       "[ultimate.mario.c3]\nrect = [0.5, 0.3, 0.4]\nglobals = true\n"
                       "[melee.\"ace:raichu\"]\nanchor = \"head\"\n";
    CHECK(portrait_params_parse(&p, text, err, sizeof err) == 0, "parse: %s", err);
    CHECK(p.zoom == 0.8F && p.offset_y == 0.25F && p.game_zoom[MGAME_ULTIMATE] == 1.25F && p.game_zoom[MGAME_MELEE] == 1.0F, "globals");
    CHECK(p.n == 4, "tables %d", (int)p.n);
    const PortraitTweak *k = portrait_params_find(&p, MGAME_ULTIMATE, "kirby", -1);
    CHECK(k && k->anchor == PORTRAIT_ANCHOR_BODY && k->zoom == 1.1F && (k->set & PT_ANCHOR) && !(k->set & PT_RECT), "kirby");
    const PortraitTweak *m3 = portrait_params_find(&p, MGAME_ULTIMATE, "mario", 3);
    CHECK(m3 && m3->rect[2] == 0.4F && m3->globals && (m3->set & PT_GLOBALS), "mario c3");
    CHECK(portrait_params_find(&p, MGAME_MELEE, "ace:raichu", -1) != NULL, "a pack fighter by its quoted id");
    // the sparse file: a parse of what's written is the same parameters, and writing again the same text
    char *w1 = portrait_params_write(&p);
    CHECK(portrait_params_parse(&q, w1, err, sizeof err) == 0 && portrait_params_equal(&p, &q), "round trip: %s\n%s", err, w1);
    char *w2 = portrait_params_write(&q);
    CHECK(w1 && w2 && !strcmp(w1, w2), "the written file is stable");
    CHECK(strstr(w1, "[melee.\"ace:raichu\"]") && strstr(w1, "[ultimate.mario.c3]") && !strstr(w1, "[brawl]"), "tables written:\n%s", w1);
    free(w1), free(w2);
    // quantized onto the file's grid; zoom clamped
    CHECK(portrait_params_parse(&q, "[sm4sh]\nzoom = 0.123456\noffset_y = -0.00004\n", err, sizeof err) == 0 && q.game_zoom[MGAME_SM4SH] == portrait_q(0.1235F) &&
              q.game_offset_y[MGAME_SM4SH] == 0.0F,
          "quantized %.7f %.7f", (double)q.game_zoom[MGAME_SM4SH], (double)q.game_offset_y[MGAME_SM4SH]);
    CHECK(portrait_params_parse(&q, "[global]\nzoom = 0\n", err, sizeof err) == 0 && q.zoom == PORTRAIT_ZOOM_MIN, "zoom clamped");
    // errors: the line, and the defaults
    CHECK(portrait_params_parse(&q, "[global]\nzom = 1\n", err, sizeof err) && strstr(err, "line 2"), "unknown key: %s", err);
    CHECK(portrait_params_parse(&q, "[ultimate.kirby]\nanchor = \"round\"\n", err, sizeof err), "bad anchor");
    CHECK(portrait_params_parse(&q, "[ultimate.kirby]\n[ultimate.kirby]\n", err, sizeof err), "a table twice");
    CHECK(portrait_params_parse(&q, "[n64]\n", err, sizeof err), "unknown game");
    CHECK(portrait_params_parse(&q, "[ultimate.kirby.x3]\n", err, sizeof err), "bad costume table");
    portrait_params_default(&d);
    CHECK(portrait_params_equal(&q, &d), "a failed parse leaves the defaults");
    // edits through the API: an emptied table is dropped by the sort
    PortraitTweak *t = portrait_params_get(&q, MGAME_BRAWL, "pit", -1);
    CHECK(t && q.n == 1, "get adds");
    t->set = 0;
    portrait_params_sort(&q);
    CHECK(q.n == 0, "an empty table is dropped");
    // the shipped file (the user's crops, tuned in the studio) parses, and is exactly what the studio writes back
    if (shipped) {
        char *s = slurp(shipped);
        err[0] = 0;
        CHECK(s && portrait_params_parse(&q, s, err, sizeof err) == 0, "%s parses: %s", shipped, err);
        char *dw = portrait_params_write(&q);
        CHECK(s && dw && !strcmp(s, dw), "%s is what a save of it writes", shipped);
        free(dw), free(s);
    }
}

static void test_params_resolve(void)
{
    static PortraitParams p;
    char err[256];
    const char *text = "[global]\noffset_y = 0.2\n[ultimate]\nzoom = 0.8\n"
                       "[ultimate.kirby]\nanchor = \"body\"\n"
                       "[ultimate.mario]\noffset = [0.1, 0]\n[ultimate.mario.c2]\nzoom = 1.5\n"
                       "[ultimate.link]\nrect = [0.5, 0.25, 0.3]\n";
    CHECK(portrait_params_parse(&p, text, err, sizeof err) == 0, "parse: %s", err);
    PortraitAdjust a = portrait_params_resolve(&p, MGAME_ULTIMATE, "mario", 0);
    CHECK(a.anchor == PORTRAIT_ANCHOR_FACE && a.globals && a.gzoom == 0.8F && a.gdy == 0.2F && a.dx == 0.1F && a.zoom == 1.0F, "mario c0");
    a = portrait_params_resolve(&p, MGAME_ULTIMATE, "mario", 2);
    CHECK(a.dx == 0.1F && a.zoom == 1.5F, "a costume table's fields over the fighter's, one by one");
    a = portrait_params_resolve(&p, MGAME_ULTIMATE, "kirby", 0);
    CHECK(a.anchor == PORTRAIT_ANCHOR_BODY && !a.globals && a.gzoom == 1.0F && a.gdy == 0.0F, "body: no globals by default");
    a = portrait_params_resolve(&p, MGAME_ULTIMATE, "link", 4);
    CHECK(a.rect == 1 && !a.globals && a.r[1] == 0.25F, "the fighter's rect, carried (1)");
    a = portrait_params_resolve(&p, MGAME_BRAWL, "mario", 0);
    CHECK(a.globals && a.gzoom == 1.0F && a.gdy == 0.2F && a.dx == 0.0F, "another game: the global only");
    a = portrait_params_resolve(&p, MGAME_ULTIMATE, NULL, 0);
    CHECK(a.gzoom == 0.8F && !portrait_adjust_identity(&a), "an unbound kind: the globals");
    PortraitParams d;
    portrait_params_default(&d);
    a = portrait_params_resolve(&d, MGAME_ULTIMATE, "mario", 0);
    CHECK(portrait_adjust_identity(&a) && portrait_adjust_hash(&a) == 0, "the defaults: the identity, hash 0");
}

static void test_rect_math(void)
{
    RmFitRect r = { 0.2F, 0.1F, 0.6F, 0.5F };
    RmFitRect n = portrait_rect_nudge(r, 0.25F, -0.5F, 2.0F);
    CHECK(rect_near(n, (RmFitRect){ 0.4F, -0.0F, 0.6F, 0.2F }, 1e-5F), "nudge %f %f %f %f", (double)n.x0, (double)n.y0, (double)n.x1, (double)n.y1);
    f32 dx, dy, z;
    portrait_rect_relative(r, n, &dx, &dy, &z);
    CHECK(near(dx, 0.25F, 1e-5F) && near(dy, -0.5F, 1e-5F) && near(z, 2.0F, 1e-5F), "relative inverts nudge");
    f32 c[3] = { 0.5F, 0.3F, 0.4F }, back[3];
    RmFitRect fr = portrait_rect_from(c, PORTRAIT_ASPECT, 200, 100);   // a wide render: the width in pixels keeps 45:43
    CHECK(near((fr.x1 - fr.x0) * 200.0F / ((fr.y1 - fr.y0) * 100.0F), PORTRAIT_ASPECT, 1e-4F), "the cell's aspect in pixels");
    portrait_rect_to(fr, back);
    CHECK(near(back[0], 0.5F, 1e-6F) && near(back[1], 0.3F, 1e-6F) && near(back[2], 0.4F, 1e-6F), "from and to");
    RmFitRect box = { 0.3F, 0.2F, 0.7F, 0.9F }, cont = portrait_rect_contain(box, PORTRAIT_ASPECT, 100, 100);
    CHECK(cont.x0 <= box.x0 && cont.x1 >= box.x1 && cont.y0 <= box.y0 + 1e-6F && cont.y1 >= box.y1 - 1e-6F, "contain holds the box");
    CHECK(near((cont.x0 + cont.x1) * 0.5F, 0.5F, 1e-5F) && near((cont.y0 + cont.y1) * 0.5F, 0.55F, 1e-5F), "contain is centred");
}

static PortraitInfo found_at(RmFitRect crop, u16 w, u16 h)
{
    PortraitInfo f;
    memset(&f, 0, sizeof f);
    f.method = PORTRAIT_REGISTERED;
    f.crop = f.tmpl = crop;
    f.render_w = w, f.render_h = h;
    f.own = -1.0F;
    return f;
}

// A cell-aspect rect (as every found crop is) from its centre and height in a w x h render.
static RmFitRect cell(f32 cx, f32 cy, f32 h, u32 w, u32 hh)
{
    f32 c[3] = { cx, cy, h };
    return portrait_rect_from(c, PORTRAIT_ASPECT, w, hh);
}

static void test_adjusted_crop(void)
{
    const RmFitRect C = cell(0.5F, 0.2F, 0.2F, 100, 100);
    const f32 cw = C.x1 - C.x0;
    PortraitInfo f = found_at(C, 100, 100);
    PortraitAdjust id;
    memset(&id, 0, sizeof id);
    id.zoom = id.gzoom = 1.0F;
    bool icon = true;
    RmFitRect r = portrait_adjusted_crop(&id, &f, NULL, NULL, &icon);
    CHECK(!memcmp(&r, &C, sizeof r) && !icon, "the identity: the found crop, bit for bit");
    // "more upper body": zoomed out about the centre, then down by a fraction of the face rect
    PortraitAdjust g = id;
    g.globals = true, g.gzoom = 0.5F, g.gdy = 0.5F;
    r = portrait_adjusted_crop(&g, &f, NULL, NULL, &icon);
    // (down by half the face rect's height: 0.1)
    CHECK(rect_near(r, cell(0.5F, 0.3F, 0.4F, 100, 100), 1e-5F), "globals %f %f %f %f", (double)r.x0, (double)r.y0, (double)r.x1, (double)r.y1);
    // the fighter's offset first (in the face rect's units), then the globals over the corrected rect
    PortraitAdjust n = g;
    n.dx = 0.5F;
    r = portrait_adjusted_crop(&n, &f, NULL, NULL, &icon);
    CHECK(rect_near(r, cell(0.5F + 0.5F * cw, 0.3F, 0.4F, 100, 100), 1e-5F), "nudge then globals");
    // the anchors: the bases
    PortraitBases b = { true, true, { 0.45F, 0.0F, 0.55F, 0.1F }, { 0.1F, 0.2F, 0.9F, 1.0F } };
    PortraitAdjust body = id;
    body.anchor = PORTRAIT_ANCHOR_BODY;
    r = portrait_adjusted_crop(&body, &f, NULL, &b, &icon);
    CHECK(!memcmp(&r, &b.body, sizeof r), "body: the silhouette's rect");
    PortraitAdjust head = id;
    head.anchor = PORTRAIT_ANCHOR_HEAD;
    r = portrait_adjusted_crop(&head, &f, NULL, &b, &icon);
    CHECK(rect_near(r, b.head, 1e-6F), "head: the head rule's rect");
    // an explicit rect: absolute in costume 0 (and in a costume of its own); the globals off
    PortraitAdjust rc = id;
    rc.rect = 1, rc.r[0] = 0.5F, rc.r[1] = 0.5F, rc.r[2] = 0.4F;
    RmFitRect want = portrait_rect_from(rc.r, PORTRAIT_ASPECT, 100, 100);
    r = portrait_adjusted_crop(&rc, &f, NULL, NULL, &icon);
    CHECK(rect_near(r, want, 1e-6F), "rect in costume 0");
    // carried: a costume whose found crop sits 0.1 to the right of costume 0's takes the rect 0.1 to the right
    PortraitInfo f0 = f, f1 = found_at(cell(0.6F, 0.2F, 0.2F, 100, 100), 100, 100);
    r = portrait_adjusted_crop(&rc, &f1, &f0, NULL, &icon);
    CHECK(rect_near(r, (RmFitRect){ want.x0 + 0.1F, want.y0, want.x1 + 0.1F, want.y1 }, 1e-5F), "the rect carried with the crop");
    r = portrait_adjusted_crop(&rc, &f0, &f0, NULL, &icon);
    CHECK(rect_near(r, want, 1e-5F), "the same found crop (FROM_COSTUME0): the same rect");
    rc.rect = 2;   // a costume's own table: absolute in its render
    r = portrait_adjusted_crop(&rc, &f1, &f0, NULL, &icon);
    CHECK(rect_near(r, want, 1e-6F), "a costume table's rect isn't carried");
    rc.rect = 1;
    f1.flip = true;   // a mirrored silhouette map: the offset from the face mirrors too
    PortraitInfo f0n = found_at(cell(0.5F, 0.2F, 0.2F, 100, 100), 100, 100);
    PortraitAdjust off = rc;
    off.r[0] = 0.6F, off.r[1] = 0.2F, off.r[2] = 0.2F;   // costume 0: the rect 0.1 right of the face
    r = portrait_adjusted_crop(&off, &f1, &f0n, NULL, &icon);
    CHECK(near((r.x0 + r.x1) * 0.5F, 0.5F, 1e-4F), "mirrored: centre %f (0.6 unmirrored)", (double)((r.x0 + r.x1) * 0.5F));
    // Melee's icon layers: the globals leave them be; an anchor of the fighter's own crops the render
    PortraitInfo fi = f;
    fi.method = PORTRAIT_FROM_ICON;
    r = portrait_adjusted_crop(&g, &fi, NULL, &b, &icon);
    CHECK(icon && !memcmp(&r, &C, sizeof r), "icon layer: the globals don't move it");
    r = portrait_adjusted_crop(&body, &fi, NULL, &b, &icon);
    CHECK(!icon && !memcmp(&r, &b.body, sizeof r), "icon layer with a body anchor: the render");
}

// A made-up render: a body (a column) under a head (a square), opaque, on transparency; offset to the right by dx.
static RmImage figure(u32 dx)
{
    RmImage im = { 96, 96, calloc(96 * 96, 4) };
    for (u32 y = 0; y < 96; y++)
        for (u32 x = 0; x < 96; x++) {
            bool head = x >= 30 + dx && x < 50 + dx && y >= 8 && y < 28, body = x >= 26 + dx && x < 54 + dx && y >= 28 && y < 88;
            if (!head && !body) continue;
            u8 *p = im.rgba + ((size_t)y * 96 + x) * 4;
            p[0] = (u8)(head ? 230 : 40 + x), p[1] = (u8)(head ? 180 : 60), p[2] = (u8)(y * 2), p[3] = 255;
        }
    return im;
}

// A costume after costume 0 through the job (portrait_job_run): the fighter's rect carried as the crop is.
static void test_carry(void)
{
    const RmFitRect face0 = cell(0.42F, 0.185F, 0.25F, 96, 96);
    PortraitInfo i0 = found_at(face0, 96, 96);
    PortraitAdjust rc;
    memset(&rc, 0, sizeof rc);
    rc.zoom = rc.gzoom = 1.0F;
    rc.rect = 1, rc.r[0] = 0.42F, rc.r[1] = 0.40F, rc.r[2] = 0.6F;   // costume 0: more of the body
    RmFitRect want0 = portrait_rect_from(rc.r, PORTRAIT_ASPECT, 96, 96);
    // the same silhouette (a recolour): costume 0's crop, the same rect
    PortraitJob j;
    memset(&j, 0, sizeof j);
    j.game = MGAME_BRAWL, j.kind = 1, j.costume = 2;
    j.render = figure(0), j.render0 = figure(0);
    j.info0 = i0, j.have_info0 = true;
    j.adj = rc;
    portrait_job_run(&j);
    CHECK(j.ok && j.found.method == PORTRAIT_FROM_COSTUME0 && rect_near(j.info.crop, want0, 1e-5F) && (j.info.adjust & PORTRAIT_ADJ_ON),
          "a recolour takes the rect: method %s", portrait_method_name(j.found.method));
    CHECK(j.layer.w == PORTRAIT_W && j.layer.h == PORTRAIT_H, "the layer");
    portrait_job_free(&j);
    // another silhouette (Brawl: carried across a silhouette registration): the rect moves with the figure
    memset(&j, 0, sizeof j);
    j.game = MGAME_BRAWL, j.kind = 1, j.costume = 3;
    j.render = figure(12), j.render0 = figure(0);
    j.info0 = i0, j.have_info0 = true;
    j.adj = rc;
    portrait_job_run(&j);
    f32 sh = 12.0F / 96.0F;
    CHECK(j.ok && j.found.method == PORTRAIT_SILHOUETTE_MAP, "silhouette map: %s (%.3f)", portrait_method_name(j.found.method), (double)j.found.score);
    CHECK(near(j.found.crop.x0 + j.found.crop.x1, face0.x0 + face0.x1 + 2.0F * sh, 0.04F) && near(j.found.crop.y0 + j.found.crop.y1, face0.y0 + face0.y1, 0.04F),
          "the found crop moved (widened about its centre: 25 px of render): %f %f %f %f",
          (double)j.found.crop.x0, (double)j.found.crop.y0, (double)j.found.crop.x1, (double)j.found.crop.y1);
    CHECK(rect_near(j.info.crop, (RmFitRect){ want0.x0 + sh, want0.y0, want0.x1 + sh, want0.y1 }, 0.02F), "the rect moved with it: %f %f %f %f",
          (double)j.info.crop.x0, (double)j.info.crop.y0, (double)j.info.crop.x1, (double)j.info.crop.y1);
    // the found crop kept is before the adjustment (the fit entry), the layer's after
    CHECK(!(j.found.adjust & PORTRAIT_ADJ_ON), "found: unadjusted");
    portrait_job_free(&j);
    // a found crop from the cache: no registration, only the crop (the identity: the found crop exactly)
    memset(&j, 0, sizeof j);
    j.game = MGAME_ULTIMATE, j.kind = 1, j.costume = 0;
    j.render = figure(0);
    j.found = found_at(face0, 96, 96), j.have_found = true;
    j.adj = portrait_params_resolve(&(PortraitParams){ .zoom = 1.0F, .game_zoom = { 1, 1, 1, 1, 1 } }, MGAME_ULTIMATE, "x", 0);
    portrait_job_run(&j);
    CHECK(j.ok && !memcmp(&j.info.crop, &face0, sizeof face0) && j.info.adjust == 0, "cached found, identity: the same crop");
    portrait_job_free(&j);
}

// The layer keys: an edit changes the keys of the layers it moves and no others.
static void test_layer_keys(void)
{
    static PortraitParams p;
    char err[256];
    portrait_params_bind(MGAME_ULTIMATE, 1, "mario");
    portrait_params_bind(MGAME_ULTIMATE, 2, "kirby");
    portrait_params_bind(MGAME_ULTIMATE, 3, "link");
    portrait_params_bind(MGAME_BRAWL, 1, "mario");
    CHECK(!strcmp(portrait_params_id(MGAME_ULTIMATE, 2), "kirby") && !portrait_params_id(MGAME_ULTIMATE, 9), "bound ids");
    const u64 src = 0x1234;
    portrait_params_default(&p);
    portrait_params_set(&p);
    u64 base[4][2];
    for (s32 k = 1; k <= 3; k++)
        for (s32 c = 0; c < 2; c++) {
            PortraitAdjust a = portrait_adjust_for(MGAME_ULTIMATE, k, c);
            base[k][c] = portrait_layer_source(MGAME_ULTIMATE, src, &a);
            CHECK(base[k][c] == portrait_key_source(MGAME_ULTIMATE, src), "the defaults: the old keys");
        }
    // kirby's own table: kirby's layers alone
    CHECK(portrait_params_parse(&p, "[ultimate.kirby]\nanchor = \"body\"\n", err, sizeof err) == 0, "%s", err);
    portrait_params_set(&p);
    for (s32 k = 1; k <= 3; k++)
        for (s32 c = 0; c < 2; c++) {
            PortraitAdjust a = portrait_adjust_for(MGAME_ULTIMATE, k, c);
            u64 s = portrait_layer_source(MGAME_ULTIMATE, src, &a);
            CHECK((s != base[k][c]) == (k == 2), "a fighter's table: kind %d costume %d", (int)k, (int)c);
        }
    // a costume table: that layer alone
    CHECK(portrait_params_parse(&p, "[ultimate.kirby]\nanchor = \"body\"\n[ultimate.mario.c1]\nzoom = 1.2\n", err, sizeof err) == 0, "%s", err);
    portrait_params_set(&p);
    PortraitAdjust a0 = portrait_adjust_for(MGAME_ULTIMATE, 1, 0), a1 = portrait_adjust_for(MGAME_ULTIMATE, 1, 1);
    CHECK(portrait_layer_source(MGAME_ULTIMATE, src, &a0) == base[1][0] && portrait_layer_source(MGAME_ULTIMATE, src, &a1) != base[1][1], "costume table");
    // a game's globals: that game's face-anchored layers, not kirby's (body: no globals), not another game's
    PortraitAdjust ak0 = portrait_adjust_for(MGAME_ULTIMATE, 2, 0);
    u64 kirby = portrait_layer_source(MGAME_ULTIMATE, src, &ak0);
    PortraitAdjust ab = portrait_adjust_for(MGAME_BRAWL, 1, 0);
    u64 brawl = portrait_layer_source(MGAME_BRAWL, src, &ab);
    CHECK(portrait_params_parse(&p, "[ultimate]\nzoom = 0.75\noffset_y = 0.3\n[ultimate.kirby]\nanchor = \"body\"\n[ultimate.mario.c1]\nzoom = 1.2\n", err,
                                sizeof err) == 0,
          "%s", err);
    portrait_params_set(&p);
    PortraitAdjust ak = portrait_adjust_for(MGAME_ULTIMATE, 2, 0), al = portrait_adjust_for(MGAME_ULTIMATE, 3, 0);
    ab = portrait_adjust_for(MGAME_BRAWL, 1, 0);
    CHECK(portrait_layer_source(MGAME_ULTIMATE, src, &ak) == kirby, "the globals leave a body anchor alone");
    CHECK(portrait_layer_source(MGAME_ULTIMATE, src, &al) != base[3][0], "the globals move a face");
    CHECK(portrait_layer_source(MGAME_BRAWL, src, &ab) == brawl, "another game's layers stay");
    portrait_params_default(&p);
    portrait_params_set(&p);
}

int main(int argc, char **argv)
{
    test_key();
    test_entry();
    test_params_parse(argc > 1 ? argv[1] : NULL);
    test_params_resolve();
    test_rect_math();
    test_adjusted_crop();
    test_carry();
    test_layer_keys();
    if (!s_fail) printf("uiart_portrait: ok\n");
    return s_fail;
}
