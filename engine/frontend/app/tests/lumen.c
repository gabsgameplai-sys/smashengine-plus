// tests/lumen.c — the Lumen player (app/lumen.h) on synthetic movies: a flx2 file with its texlist (sprites, keys,
// entries, transforms with their f16 shear, colours, labels, a stop frame, a child's frame from its birth, the image
// quads and their atlas) and an LMB file (symbols, colours, matrices, positions, a shape, place / remove / action), and
// truncated or foreign bytes refused cleanly. No game data.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lumen.h"

static int s_fail;
#define CHECK(c, ...) do { if (!(c)) { s_fail++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
static bool near(f32 a, f32 b) { return fabsf(a - b) < 1e-4F; }

typedef struct Buf { u8 b[8192]; u32 n; } Buf;
static void w8(Buf *o, u32 v) { o->b[o->n++] = (u8)v; }
static void w16(Buf *o, u32 v) { w8(o, v >> 8), w8(o, v); }
static void w32(Buf *o, u32 v) { w16(o, v >> 16), w16(o, v); }
static void wf(Buf *o, f32 f) { u32 u; memcpy(&u, &f, 4); w32(o, u); }
static void wstr(Buf *o, const char *s) { for (; *s; s++) w8(o, (u8)*s); w8(o, 0); }
static void pad4(Buf *o) { while (o->n & 3) w8(o, 0); }
static u32 table_begin(Buf *o) { u32 at = o->n; w32(o, 0); return at; }
static void table_end(Buf *o, u32 at)
{
    u32 sz = o->n - at - 4;
    o->b[at] = (u8)(sz >> 24), o->b[at + 1] = (u8)(sz >> 16), o->b[at + 2] = (u8)(sz >> 8), o->b[at + 3] = (u8)sz;
}

// ---- flx2 -------------------------------------------------------------------------------------------------------------
// Sprite 0 (the root): 4 frames, keys [0, 0, 1, 2], labels init 0 / in 2; key 1 shows sprite 1 at (100, 200); key 2 the
// same with a colour (multiply 50 % alpha, add 10 20 30) and the stop action.
// Sprite 1: 3 frames, one key each, a graphic entry (kind 1) of sprite 2 under scale 2 / scale 3 x 4 / a shear (f16
// b 0.5, c -1), blend 9 (added), the last key stops.
// Sprite 2: an image entry (kind 0): image 0 over bounds 0 (-10 -5, 20 x 10).
static void make_flx(Buf *o, Buf *tl, bool text)
{
    memset(o, 0, sizeof *o);
    w32(o, 0x666C7832u), w32(o, 0), w16(o, 60), w16(o, 1920), w16(o, 1080);
    const u16 H[16] = { 3, 4, 2, 1, text, text, 7, 6, 7, 2, 8, 1, 3, 0, 0, 0 };   // (text: one text field and its style)
    for (int i = 0; i < 16; i++) w16(o, H[i]);
    while (o->n < 0x68) w8(o, 0);
    u32 t = table_begin(o);   // sprites
    const u32 spr[3][6] = { { 4, 3, 2, 0, 0, 0 }, { 3, 3, 0, 4, 3, 0 }, { 1, 1, 0, 7, 6, 0 } };
    for (int i = 0; i < 3; i++) w32(o, 0), w16(o, spr[i][0]), w16(o, spr[i][1]), w16(o, spr[i][2]), w16(o, 1), w32(o, spr[i][3]), w32(o, spr[i][4]), w32(o, 2);
    table_end(o, t);
    t = table_begin(o);   // transforms: @0 translate, @9 scale 2, @14 scale 3 x 4, @23 the shear
    w8(o, 0x03), wf(o, 100.0F), wf(o, 200.0F);
    w8(o, 0x04), wf(o, 2.0F);
    w8(o, 0x0C), wf(o, 3.0F), wf(o, 4.0F);
    w8(o, 0x30), w16(o, 0x3800), w16(o, 0xBC00);
    pad4(o);
    table_end(o, t);
    t = table_begin(o);   // colours: multiply a r g b (percent), add a r g b
    w8(o, 50), w8(o, 100), w8(o, 100), w8(o, 100), w16(o, 0), w16(o, 10), w16(o, 20), w16(o, 30);
    w8(o, 100), w8(o, 100), w8(o, 100), w8(o, 100), w16(o, 0), w16(o, 0), w16(o, 0), w16(o, 0);
    table_end(o, t);
    t = table_begin(o);   // bounds
    w32(o, 0xFFFFFFFFu), wf(o, -10.0F), wf(o, -5.0F), wf(o, 20.0F), wf(o, 10.0F);
    table_end(o, t);
    if (text) {   // the text tables (dmg.flx's names): a field (name, width, height, 1, style) and a style (image, colour, two u16)
        t = table_begin(o);
        w32(o, 0), w16(o, 360), w16(o, 32), w32(o, 1), w32(o, 0);
        table_end(o, t);
        t = table_begin(o);
        w32(o, 0), w32(o, 0xFFFFFF1Cu), w16(o, 2), w16(o, 0x200);
        table_end(o, t);
    }
    t = table_begin(o);   // keys: action, count, index
    const s16 act[7] = { -1, -1, 0, -1, -1, 0, -1 };
    const u16 cnt[7] = { 0, 1, 1, 1, 1, 1, 1 };
    for (int i = 0; i < 7; i++) w16(o, (u16)act[i]), w16(o, cnt[i]), w32(o, (u32)i);
    table_end(o, t);
    t = table_begin(o);   // entries: kind, slot, character, id, blend, transform offset, colour, bounds
    const u16 ent[6][8] = {
        { 2, 0, 1, 5, 0, 0, 0xFFFF, 0xFFFF }, { 2, 0, 1, 4, 0, 0, 0, 0xFFFF },
        { 1, 0, 2, 3, 9, 9, 0xFFFF, 0xFFFF }, { 1, 0, 2, 2, 9, 14, 0xFFFF, 0xFFFF }, { 1, 0, 2, 1, 9, 23, 0xFFFF, 0xFFFF },
        { 0, 0, 0, 0, 0, 0xFFFF, 0xFFFF, 0 },
    };
    for (int i = 0; i < 6; i++)
        for (int k = 0; k < 8; k++) w16(o, ent[i][k]);
    table_end(o, t);
    t = table_begin(o);   // per key (unread)
    for (int i = 0; i < 7; i++) w32(o, 0);
    table_end(o, t);
    for (int k = 0; k < 7; k++) {   // each key's entries
        t = table_begin(o);
        if (k) w16(o, (u32)(k - 1));
        pad4(o);
        table_end(o, t);
    }
    t = table_begin(o);   // labels: frame, symbol
    w32(o, 0), w32(o, 1), w32(o, 2), w32(o, 2);
    table_end(o, t);
    t = table_begin(o);   // frame -> key
    const u16 fm[8] = { 0, 0, 1, 2, 0, 1, 2, 0 };
    for (int i = 0; i < 8; i++) w16(o, fm[i]);
    table_end(o, t);
    t = table_begin(o);
    w32(o, 0);
    table_end(o, t);
    t = table_begin(o);
    wstr(o, "img_a"), pad4(o);
    table_end(o, t);
    t = table_begin(o);
    for (int i = 0; i < 3; i++) w32(o, 0);
    table_end(o, t);
    const char *const syms[3] = { "undefined", "init", "in" };
    for (int i = 0; i < 3; i++) {
        t = table_begin(o);
        wstr(o, syms[i]), pad4(o);
        table_end(o, t);
    }
    // the texlist: version 2, one image, entries at 0x10, names at 0x30
    memset(tl, 0, sizeof *tl);
    w32(tl, 0x544C5354u), w32(tl, 2), w16(tl, 1), w16(tl, 0x10), w16(tl, 0x10), w16(tl, 0x30);
    w32(tl, 0), w32(tl, 0), wf(tl, 0.25F), wf(tl, 0.5F), wf(tl, 0.75F), wf(tl, 1.0F), w16(tl, 20), w16(tl, 10), w16(tl, 1), w16(tl, 0);
    wstr(tl, "img_a");
}

typedef struct Got { u32 n; f32 tri[6][4]; f32 cmul[4], cadd[4]; u16 blend; u32 atlas; } Got;
static void on_graphic(void *user, const LmMovie *m, const LmGraphic *g, const f32 mtx[6], const f32 cmul[4], const f32 cadd[4], u16 blend,
                       const f32 clip[4])
{
    (void)clip;
    Got *got = user;
    got->n++;
    lm_graphic_tris(m, g, mtx, &got->tri[0][0], 6);
    memcpy(got->cmul, cmul, sizeof got->cmul);
    memcpy(got->cadd, cadd, sizeof got->cadd);
    got->blend = blend, got->atlas = g->atlas;
}

typedef struct At { u32 calls; s32 parent, sprite; u32 index; } At;
static u32 skip_child(void *user, const LmMovie *m, s32 parent, u32 index, s32 sprite, u32 deflt)
{
    (void)m, (void)deflt;
    At *at = user;
    at->calls++, at->parent = parent, at->index = index, at->sprite = sprite;
    return LM_SKIP;
}
static void count_graphic(void *user, const LmMovie *m, const LmGraphic *g, const f32 mtx[6], const f32 cmul[4], const f32 cadd[4], u16 blend,
                          const f32 clip[4])
{
    (void)m, (void)g, (void)mtx, (void)cmul, (void)cadd, (void)blend, (void)clip;
    ((At *)user)->calls += 100;
}

static void test_flx(bool text)
{
    static Buf f, tl;
    make_flx(&f, &tl, text);
    LmMovie m;
    char err[256] = "";
    CHECK(lm_load_flx(&m, f.b, f.n, tl.b, tl.n, err, sizeof err), "flx2 loads: %s", err);
    if (s_fail) return;
    CHECK(m.fps == 60 && m.width == 1920 && m.height == 1080, "the header");
    CHECK(m.root == 0 && m.nsprites == 3 && m.natlas == 2, "root %d, %u sprites, %u atlases", (int)m.root, (unsigned)m.nsprites, (unsigned)m.natlas);
    CHECK(lm_label(&m, 0, "in") == 2 && lm_label(&m, 0, "init") == 0 && lm_label(&m, 0, "out") == -1, "labels");
    CHECK(lm_end_frame(&m, 0) == 3 && lm_end_frame(&m, 1) == 2 && lm_end_frame(&m, 2) == 0, "stop frames");
    CHECK(lm_playhead(&m, 1, 0) == 0 && lm_playhead(&m, 1, 1) == 1 && lm_playhead(&m, 1, 10) == 2, "the child's playhead stops");
    LmEntry e[4];
    CHECK(lm_display(&m, 0, 0, e, 4) == 0 && lm_display(&m, 0, 1, e, 4) == 0, "init frames empty");
    CHECK(lm_display(&m, 0, 2, e, 4) == 1 && e[0].chr == 1 && e[0].birth == 2 && near(e[0].m[4], 100.0F) && near(e[0].m[5], 200.0F), "frame 2: the child placed");
    CHECK(lm_display(&m, 0, 3, e, 4) == 1 && e[0].birth == 2, "frame 3: the same instance (born at 2)");
    CHECK(near(e[0].cmul[3], 0.5F) && near(e[0].cadd[0], 10.0F / 255.0F) && near(e[0].cadd[2], 30.0F / 255.0F), "the colour transform");
    CHECK(lm_display(&m, 1, 0, e, 4) == 1 && e[0].blend == LM_BLEND_ADD, "blend 9 is added");
    // the root at frame 3: the child one frame old (scale 3 x 4), its image quad under (100, 200)
    Got got = { 0 };
    const LmDrawCb cb = { &got, NULL, on_graphic, NULL };
    lm_draw(&m, 0, 3, NULL, NULL, NULL, 0, NULL, -1, &cb);
    CHECK(got.n == 1 && got.atlas == 1 && got.blend == LM_BLEND_ADD, "one graphic, atlas 1, added (n %u)", (unsigned)got.n);
    At at = { 0 };   // child_at: the root's child (sprite 1, entry 0) asked for, and skipped with all under it
    const LmDrawCb skip = { &at, NULL, count_graphic, skip_child };
    lm_draw(&m, 0, 3, NULL, NULL, NULL, 0, NULL, -1, &skip);
    CHECK(at.calls == 1 && at.parent == 0 && at.index == 0 && at.sprite == 1, "child_at: %u calls, parent %d, entry %u, sprite %d",
          (unsigned)at.calls, (int)at.parent, (unsigned)at.index, (int)at.sprite);
    CHECK(near(got.tri[0][0], 70.0F) && near(got.tri[0][1], 180.0F) && near(got.tri[0][2], 0.25F) && near(got.tri[0][3], 0.5F),
          "corner 0 at (70, 180) uv (0.25, 0.5): (%g, %g) (%g, %g)", got.tri[0][0], got.tri[0][1], got.tri[0][2], got.tri[0][3]);
    CHECK(near(got.tri[2][0], 130.0F) && near(got.tri[2][1], 220.0F) && near(got.tri[2][3], 1.0F), "corner 2 at (130, 220)");
    CHECK(near(got.cmul[3], 0.5F) && near(got.cadd[1], 20.0F / 255.0F), "the parent's colour on the graphic");
    got.n = 0;
    lm_draw(&m, 0, 2, NULL, NULL, NULL, 0, NULL, -1, &cb);
    CHECK(got.n == 1 && near(got.tri[0][0], 80.0F) && near(got.tri[0][1], 190.0F), "frame 2: the child's frame 0 (scale 2)");
    got.n = 0;
    lm_draw(&m, 1, 2, NULL, NULL, NULL, 0, NULL, -1, &cb);   // the shear: x' = x + c y, y' = b x + y
    CHECK(got.n == 1 && near(got.tri[0][0], -5.0F) && near(got.tri[0][1], -10.0F), "the f16 shear: (%g, %g)", got.tri[0][0], got.tri[0][1]);
    lm_free(&m);
    // refused cleanly: every truncation, a foreign magic, a texlist without the image
    for (u32 cut = 0; cut < f.n; cut += 7) {
        LmMovie t;
        if (lm_load_flx(&t, f.b, cut, tl.b, tl.n, err, sizeof err)) { CHECK(false, "a flx2 cut at %u loads", (unsigned)cut); lm_free(&t); }
    }
    f.b[0] = 'g';
    CHECK(!lm_load_flx(&m, f.b, f.n, tl.b, tl.n, err, sizeof err), "a foreign magic");
    f.b[0] = 'f';
    tl.b[tl.n - 2] = 'X';
    CHECK(!lm_load_flx(&m, f.b, f.n, tl.b, tl.n, err, sizeof err) && strstr(err, "img_a"), "an image missing from the texlist: %s", err);
}

// ---- LMB --------------------------------------------------------------------------------------------------------------
// Shape 1: a quad (-1 -1)..(1 1) on atlas 0. Sprite 2: frame 0 places shape 1 at depth 0; frame 1 carries an action.
// Sprite 3 (the root, the last): frame 0 places sprite 2 as "kid" at depth 1 under matrix 0 (scale 2, (5, 6)) with
// colour 0 (alpha 0.5); frame 1 moves it to position 0 (10, 20); frame 2 removes it.
static void tag(Buf *o, u32 t, u32 words) { w32(o, t), w32(o, words); }
static void place(Buf *o, s32 chr, s32 name, u16 flags, u16 depth, u16 pf, s16 pid, s32 cmul)
{
    tag(o, 0x0004, 12);
    w32(o, (u32)chr), w32(o, 0), w32(o, 0), w32(o, (u32)name), w16(o, flags), w16(o, 0), w16(o, depth), w16(o, 0), w32(o, 0), w16(o, pf), w16(o, (u16)pid);
    w32(o, (u32)cmul), w32(o, 0xFFFFFFFFu), w32(o, 0), w32(o, 0);
}

static void make_lmb(Buf *o)
{
    memset(o, 0, sizeof *o);
    w32(o, 0x4C4D4200u);
    while (o->n < 0x40) w8(o, 0);
    tag(o, 0xF001, 1 + 1 + 1 + 2);   // symbols: "", "kid"
    w32(o, 2), w32(o, 0), w32(o, 0), w32(o, 3), wstr(o, "kid");
    tag(o, 0xF002, 3), w32(o, 1), w16(o, 256), w16(o, 256), w16(o, 256), w16(o, 128);
    tag(o, 0xF003, 7), w32(o, 1), wf(o, 2), wf(o, 0), wf(o, 0), wf(o, 2), wf(o, 5), wf(o, 6);
    tag(o, 0xF103, 3), w32(o, 1), wf(o, 10), wf(o, 20);
    tag(o, 0xF004, 5), w32(o, 1), wf(o, -1), wf(o, -1), wf(o, 1), wf(o, 1);
    tag(o, 0xF022, 5), w32(o, 1), w32(o, 0), w32(o, 0), w32(o, 0), w32(o, 1);
    tag(o, 0xF024, 3 + 16 + 3), w32(o, 0), w16(o, 0), w16(o, 4), w32(o, 6);
    const f32 v[16] = { -1, -1, 0, 0, 1, -1, 1, 0, 1, 1, 1, 1, -1, 1, 0, 1 };
    for (int i = 0; i < 16; i++) wf(o, v[i]);
    const u16 ix[6] = { 0, 1, 2, 0, 2, 3 };
    for (int i = 0; i < 6; i++) w16(o, ix[i]);
    tag(o, 0x0027, 7), w32(o, 2), w32(o, 0), w32(o, 0), w32(o, 0), w32(o, 2), w32(o, 0), w32(o, 0);
    tag(o, 0x0001, 2), w32(o, 0), w32(o, 1), place(o, 1, -1, 1, 0, 0xFFFF, -1, -1);
    tag(o, 0x0001, 2), w32(o, 1), w32(o, 1), tag(o, 0x000C, 1), w32(o, 0);
    tag(o, 0x0027, 7), w32(o, 3), w32(o, 0), w32(o, 0), w32(o, 0), w32(o, 3), w32(o, 0), w32(o, 0);
    tag(o, 0x0001, 2), w32(o, 0), w32(o, 1), place(o, 2, 1, 1, 1, 0, 0, 0);
    tag(o, 0x0001, 2), w32(o, 1), w32(o, 1), place(o, 0, -1, 2, 1, 0x8000, 0, -1);
    tag(o, 0x0001, 2), w32(o, 2), w32(o, 1), tag(o, 0x0005, 2), w32(o, 0), w16(o, 1), w16(o, 0);
    tag(o, 0xFF00, 0);
}

static void test_lmb(void)
{
    static Buf b;
    make_lmb(&b);
    LmMovie m;
    char err[256] = "";
    CHECK(lm_load_lmb(&m, b.b, b.n, err, sizeof err), "LMB loads: %s", err);
    if (s_fail) return;
    CHECK(m.root == 3 && m.nshapes == 1 && m.natlas == 1, "root %d, %u shapes", (int)m.root, (unsigned)m.nshapes);
    CHECK(lm_end_frame(&m, 2) == 1 && lm_end_frame(&m, 3) == 2, "the action is the stop frame");
    f32 mt[6];
    CHECK(lm_child(&m, 3, 0, "kid", mt) == 2 && near(mt[0], 2.0F) && near(mt[4], 5.0F), "the named child and its matrix");
    LmEntry e[4];
    CHECK(lm_display(&m, 3, 1, e, 4) == 1 && e[0].birth == 0 && near(e[0].m[0], 1.0F) && near(e[0].m[4], 10.0F) && near(e[0].cmul[3], 0.5F),
          "frame 1: moved to a position, born at 0, its colour kept");
    CHECK(lm_display(&m, 3, 2, e, 4) == 0, "frame 2: removed");
    Got got = { 0 };
    const LmDrawCb cb = { &got, NULL, on_graphic, NULL };
    lm_draw(&m, 3, 0, NULL, NULL, NULL, 0, NULL, -1, &cb);
    CHECK(got.n == 1 && near(got.tri[0][0], 3.0F) && near(got.tri[0][1], 4.0F) && near(got.tri[2][0], 7.0F) && near(got.cmul[3], 0.5F),
          "the shape under scale 2 at (5, 6): (%g, %g)", got.tri[0][0], got.tri[0][1]);
    lm_free(&m);
    for (u32 cut = 0; cut < b.n; cut += 5) {
        LmMovie t;
        if (lm_load_lmb(&t, b.b, cut, err, sizeof err)) {   // (a cut that leaves whole tags may load: it must stay in bounds)
            LmEntry x[4];
            for (u32 f = 0; f < 4; f++) (void)lm_display(&t, t.root, f, x, 4);
            lm_free(&t);
        }
    }
    b.b[0] = 'X';
    CHECK(!lm_load_lmb(&m, b.b, b.n, err, sizeof err), "a foreign magic");
}

int main(void)
{
    test_flx(false);
    test_flx(true);   // (the same movie with text tables: dmg.flx)
    test_lmb();
    printf("%s (%d failed)\n", s_fail ? "FAIL" : "ok", s_fail);
    return s_fail ? 1 : 0;
}
