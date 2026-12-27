// frontend_ult_layout — Ultimate's 2D layout reader and player (ult_layout.h) on synthetic files built here (no game data):
//   1. a SARC holding a BFLYT (lyt1, txl1, mat1 with two materials, a null pane with a bounding pane and two pictures under
//      it) and a BFLAN (pane SRT and size, alpha, visibility, material colour and texture SRT tracks, a texture pattern);
//   2. the parse: screen, textures, materials (wrap, blend, the second texture's combine), the pane tree, the pictures'
//      vertex colours and UVs;
//   3. curves: Hermite between keys, a step track, two keys on one frame (the later one), before and after the keys;
//   4. the state at frames: translate / scale / size / alpha / visibility / black / texture SRT / pattern;
//   5. world matrices: origins, the parent's translate and scale, a rotation; alpha passed down through a pane without
//      the flag (nn::ui2d's influenced alpha); a hidden parent hiding its subtree; a clipping ancestor;
//   6. the render model: one part per picture, palette slot = part, the pattern's textures added after the layout's, the
//      per-frame draw state (colours, the flipbook texture, the texture matrix).
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ult_layout.h"

static int s_fail;
#define CHECK(c)                                                                  \
    do {                                                                          \
        if (!(c)) {                                                               \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);          \
            s_fail++;                                                             \
        }                                                                         \
    } while (0)
#define NEAR(a, b) CHECK(fabsf((f32)(a) - (f32)(b)) < 1e-3F)

// ---- a little byte writer ----
typedef struct Buf { u8 *b; u32 n, cap; } Buf;
static void put(Buf *w, const void *p, u32 n)
{
    if (w->n + n > w->cap) {
        w->cap = (w->n + n) * 2 + 64;
        w->b = realloc(w->b, w->cap);
    }
    if (p) memcpy(w->b + w->n, p, n);
    else memset(w->b + w->n, 0, n);
    w->n += n;
}
static void u8_(Buf *w, u8 v) { put(w, &v, 1); }
static void u16_(Buf *w, u16 v) { u8 b[2] = { (u8)v, (u8)(v >> 8) }; put(w, b, 2); }
static void u32_(Buf *w, u32 v) { u8 b[4] = { (u8)v, (u8)(v >> 8), (u8)(v >> 16), (u8)(v >> 24) }; put(w, b, 4); }
static void f32_(Buf *w, f32 v) { u32 u; memcpy(&u, &v, 4); u32_(w, u); }
static void name_(Buf *w, const char *s, u32 n) { u8 z[32] = { 0 }; memcpy(z, s, strlen(s)); put(w, z, n); }
static void set32(Buf *w, u32 at, u32 v) { for (int k = 0; k < 4; k++) w->b[at + k] = (u8)(v >> (8 * k)); }
static void align4(Buf *w) { while (w->n & 3) u8_(w, 0); }

// A section: magic, size (patched by sec_end).
static u32 sec_begin(Buf *w, const char *m) { u32 at = w->n; put(w, m, 4); u32_(w, 0); return at; }
static void sec_end(Buf *w, u32 at) { align4(w); set32(w, at + 4, w->n - at); }

static void file_header(Buf *w, const char *magic, u32 version, u16 nsec)
{
    put(w, magic, 4);
    u16_(w, 0xFEFF), u16_(w, 0x14), u32_(w, version), u32_(w, 0), u16_(w, nsec), u16_(w, 0);
}

static u32 pane_head(Buf *w, const char *magic, const char *name, u8 flags, u8 origin, u8 alpha, f32 tx, f32 ty, f32 rz, f32 sx, f32 sy,
                     f32 width, f32 height)
{
    u32 at = sec_begin(w, magic);
    u8_(w, flags), u8_(w, origin), u8_(w, alpha), u8_(w, 0);
    name_(w, name, 24);
    put(w, NULL, 8);   // user info
    f32_(w, tx), f32_(w, ty), f32_(w, 0);
    f32_(w, 0), f32_(w, 0), f32_(w, rz);
    f32_(w, sx), f32_(w, sy), f32_(w, width), f32_(w, height);
    return at;
}

static void pane(Buf *w, const char *magic, const char *name, u8 flags, u8 origin, u8 alpha, f32 tx, f32 ty, f32 rz, f32 sx, f32 sy,
                 f32 width, f32 height)
{
    u32 at = sec_begin(w, magic);
    u8_(w, flags), u8_(w, origin), u8_(w, alpha), u8_(w, 0);
    name_(w, name, 24);
    put(w, NULL, 8);   // user info
    f32_(w, tx), f32_(w, ty), f32_(w, 0);
    f32_(w, 0), f32_(w, 0), f32_(w, rz);
    f32_(w, sx), f32_(w, sy), f32_(w, width), f32_(w, height);
    if (!strcmp(magic, "pic1")) {
        for (int c = 0; c < 4; c++) u32_(w, c == 3 ? 0x80FFFFFFu : 0xFFFFFFFFu);   // BR's alpha 128
        u16_(w, !strcmp(name, "pic_b") ? 1 : 0), u8_(w, 1), u8_(w, 0);
        const f32 uv[8] = { 0, 0, 1, 0, 0, 1, 1, 1 };
        for (int k = 0; k < 8; k++) f32_(w, uv[k]);
    }
    sec_end(w, at);
}
static void marker(Buf *w, const char *m) { u32 at = sec_begin(w, m); sec_end(w, at); }

static void build_flyt(Buf *w)
{
    file_header(w, "FLYT", 0x09000000u, 16);
    u32 s = sec_begin(w, "lyt1");
    u8_(w, 1), put(w, NULL, 3), f32_(w, 1920), f32_(w, 1080), f32_(w, 0), f32_(w, 0);
    sec_end(w, s);
    s = sec_begin(w, "txl1");   // two names: offsets from the offset table
    u16_(w, 2), u16_(w, 0), u32_(w, 8), u32_(w, 8 + 6);
    put(w, "tex_a\0", 6), put(w, "tex_b\0", 6);
    sec_end(w, s);
    s = sec_begin(w, "mat1");
    u16_(w, 2), u16_(w, 0);
    u32 offs = w->n;
    u32_(w, 0), u32_(w, 0);
    // material 0: one texture (wrap repeat / mirror, linear filters), one SRT, one coordinate generator (a pane-based
    // projection: its parameters after the blocks, translate (3, 0), scale 1, flag 4), no blend block
    set32(w, offs, w->n - s);
    name_(w, "mat_a", 28);
    u32_(w, 1u | (1u << 2) | (1u << 4) | (1u << 15)), u32_(w, 0);
    u8 black0[4] = { 10, 20, 30, 0 }, white0[4] = { 255, 255, 255, 255 };
    put(w, black0, 4), put(w, white0, 4);
    u16_(w, 0), u8_(w, 1 | 4), u8_(w, 2 | 4);
    f32_(w, 0.25F), f32_(w, 0), f32_(w, 0), f32_(w, 1), f32_(w, 1);
    u8_(w, 0), u8_(w, 4), put(w, NULL, 14);
    f32_(w, 3), f32_(w, 0), f32_(w, 1), f32_(w, 1), u8_(w, 4), put(w, NULL, 3);
    // material 1: two textures (modulate / modulate), two SRTs, two generators, one TEV stage, an additive blend
    set32(w, offs + 4, w->n - s);
    name_(w, "mat_b", 28);
    u32_(w, 2u | (2u << 2) | (2u << 4) | (1u << 6) | (1u << 10)), u32_(w, 0);
    u8 black1[4] = { 0, 0, 0, 0 }, white1[4] = { 200, 100, 50, 255 };
    put(w, black1, 4), put(w, white1, 4);
    u16_(w, 0), u8_(w, 4), u8_(w, 4);
    u16_(w, 1), u8_(w, 4), u8_(w, 4);
    for (int k = 0; k < 2; k++) f32_(w, 0), f32_(w, 0), f32_(w, 0), f32_(w, 1), f32_(w, 1);
    for (int k = 0; k < 2; k++) u8_(w, 0), u8_(w, (u8)k), put(w, NULL, 14);
    u8_(w, 1), u8_(w, 1), u16_(w, 0);   // TEV: modulate, modulate
    u8_(w, 1), u8_(w, 4), u8_(w, 1), u8_(w, 0);   // blend: add, source alpha, one
    sec_end(w, s);
    // the tree: root { group (passes alpha, 50%) { box (bounding, no flag) { pic_a, pic_b } } }
    pane(w, "pan1", "RootPane", 1, 0, 255, 0, 0, 0, 1, 1, 1920, 1080);
    marker(w, "pas1");
    pane(w, "pan1", "group", 3, 0, 128, 100, 50, 0, 2, 2, 10, 10);
    marker(w, "pas1");
    pane(w, "bnd1", "box", 1, 0x8, 255, 0, -40, 0, 1, 1, 80, 0);   // origin: y bottom
    marker(w, "pas1");
    pane(w, "pic1", "pic_a", 1, 0x1, 255, 10, 0, 0, 1, 1, 40, 20);    // origin: x left
    pane(w, "pic1", "pic_b", 1, 0, 200, 0, 0, 90, 1, 1, 10, 10);
    marker(w, "pae1");
    marker(w, "pae1");
    // a text box (txt1): material 1, the text at its left and bottom (0x9), a shadow, font 20 x 30, the string "Hi" and the
    // message label "lbl" (their offsets from the section's start)
    u32 t = pane_head(w, "txt1", "txt", 1, 0, 255, 0, 0, 0, 1, 1, 100, 40);
    const u32 so = 8 + 0x4C + 84;
    u16_(w, 6), u16_(w, 4), u16_(w, 1), u16_(w, 0), u8_(w, 0x9), u8_(w, 0), u8_(w, 1), u8_(w, 0), f32_(w, 0), u32_(w, so);
    u32_(w, 0xFF0000FFu), u32_(w, 0xFFFFFFFFu), f32_(w, 20), f32_(w, 30), f32_(w, 1), f32_(w, 0), u32_(w, so + 6);
    f32_(w, 1.5F), f32_(w, -2), f32_(w, 1), f32_(w, 1), u32_(w, 0x80000000u), u32_(w, 0x80000000u), f32_(w, 0), u32_(w, 0), u32_(w, 0);
    u16_(w, 'H'), u16_(w, 'i'), u16_(w, 0), put(w, "lbl\0", 4);
    sec_end(w, t);
    // a window (wnd1): 172 x 32, frames 24 / 24 / 32 / 32, one frame material (0, no flip), horizontal without content (flags
    // 0x0b), the content's material 1
    t = pane_head(w, "wnd1", "wnd", 1, 0, 255, 0, 0, 0, 1, 1, 172, 32);
    const u32 co = 8 + 0x4C + 28;
    u16_(w, 0), u16_(w, 0), u16_(w, 0), u16_(w, 0), u16_(w, 24), u16_(w, 24), u16_(w, 32), u16_(w, 32);
    u8_(w, 1), u8_(w, 0x0b), u16_(w, 0), u32_(w, co), u32_(w, co + 20);
    for (int c = 0; c < 4; c++) u32_(w, 0xFFFFFFFFu);
    u16_(w, 1), u8_(w, 0), u8_(w, 0);
    u32_(w, co + 24);
    u16_(w, 0), u8_(w, 0), u8_(w, 0);
    sec_end(w, t);
    marker(w, "pae1");
}

// One animation entry: name, kind byte, its tags. Each tag: magic, then its tracks (index, target, type, keys).
typedef struct TKey { f32 f, v, s; } TKey;
typedef struct TTrack { u8 index, target, type; u32 nkey; TKey key[6]; } TTrack;
typedef struct TTag { const char *magic; u32 ntr; TTrack tr[3]; } TTag;
typedef struct TEntry { const char *name; u8 kind; u32 ntag; TTag tag[3]; } TEntry;

static void build_flan(Buf *w, const TEntry *e, u32 ne)
{
    file_header(w, "FLAN", 0x09000000u, 1);
    u32 s = sec_begin(w, "pai1");
    u16_(w, 60), u8_(w, 0), u8_(w, 0), u16_(w, 2), u16_(w, (u16)ne);
    u32 eo_at = w->n;
    u32_(w, 0);
    u32 tl = w->n;   // texture names: offsets from tl
    u32_(w, 8), u32_(w, 8 + 8);
    put(w, "tex_b\0\0\0", 8), put(w, "tex_c\0\0\0", 8);
    align4(w);
    set32(w, eo_at, w->n - s);
    u32 etab = w->n;
    for (u32 i = 0; i < ne; i++) u32_(w, 0);
    (void)tl;
    for (u32 i = 0; i < ne; i++) {
        u32 eat = w->n;
        set32(w, etab + 4 * i, eat - s);
        name_(w, e[i].name, 28);
        u8_(w, (u8)e[i].ntag), u8_(w, e[i].kind), u16_(w, 0);
        u32 ttab = w->n;
        for (u32 t = 0; t < e[i].ntag; t++) u32_(w, 0);
        for (u32 t = 0; t < e[i].ntag; t++) {
            const TTag *tg = &e[i].tag[t];
            u32 tat = w->n;
            set32(w, ttab + 4 * t, tat - eat);
            put(w, tg->magic, 4), u8_(w, (u8)tg->ntr), put(w, NULL, 3);
            u32 rtab = w->n;
            for (u32 r = 0; r < tg->ntr; r++) u32_(w, 0);
            for (u32 r = 0; r < tg->ntr; r++) {
                const TTrack *tr = &tg->tr[r];
                u32 rat = w->n;
                set32(w, rtab + 4 * r, rat - tat);
                u8_(w, tr->index), u8_(w, tr->target), u8_(w, tr->type), u8_(w, 0);
                u16_(w, (u16)tr->nkey), u16_(w, 0), u32_(w, 12);
                for (u32 k = 0; k < tr->nkey; k++) {
                    f32_(w, tr->key[k].f);
                    if (tr->type == 2) f32_(w, tr->key[k].v), f32_(w, tr->key[k].s);
                    else u16_(w, (u16)tr->key[k].v), u16_(w, 0);
                }
            }
        }
    }
    sec_end(w, s);
}

static void build_sarc(Buf *w, const char *const *names, const Buf *files, u32 n)
{
    // header (0x14), SFAT (12 + 16 n), SFNT (8 + names, 4-aligned each), data
    Buf fnt = { 0 };
    u32 name_off[8];
    for (u32 i = 0; i < n; i++) {
        name_off[i] = fnt.n / 4;
        put(&fnt, names[i], (u32)strlen(names[i]) + 1);
        align4(&fnt);
    }
    const u32 data = 0x14 + 12 + 16 * n + 8 + fnt.n;
    put(w, "SARC", 4), u16_(w, 0x14), u16_(w, 0xFEFF), u32_(w, 0), u32_(w, data), u32_(w, 0x0100);
    put(w, "SFAT", 4), u16_(w, 12), u16_(w, (u16)n), u32_(w, 0x65);
    u32 at = 0;
    for (u32 i = 0; i < n; i++) {
        u32_(w, 0), u32_(w, 0x01000000u | name_off[i]), u32_(w, at), u32_(w, at + files[i].n);
        at += files[i].n;
    }
    put(w, "SFNT", 4), u16_(w, 8), u16_(w, 0);
    put(w, fnt.b, fnt.n);
    for (u32 i = 0; i < n; i++) put(w, files[i].b, files[i].n);
    set32(w, 8, w->n);
    free(fnt.b);
}

static bool fake_decode(void *user, const char *name, RmImage *out)
{
    (*(u32 *)user)++;
    if (!strcmp(name, "tex_c")) return false;   // (absent: drawn white, counted missing)
    out->w = 2, out->h = 1;
    out->rgba = calloc(8, 1);
    out->rgba[0] = (u8)name[4];
    return true;
}

int main(void)
{
    Buf flyt = { 0 }, flan = { 0 }, arc = { 0 };
    build_flyt(&flyt);
    static const TEntry kE[] = {
        { "group", 0, 2, {
            { "FLPA", 3, { { 0, 0, 2, 2, { { 0, 100, 0 }, { 10, 200, 0 } } },          // translate x 100 -> 200 (Hermite, flat)
                           { 0, 6, 2, 2, { { 0, 2, 0 }, { 10, 4, 0 } } },              // scale x 2 -> 4
                           { 0, 9, 2, 3, { { 0, 10, 0 }, { 5, 10, 0 }, { 5, 30, 0 } } } } }, // size y: a jump at 5
            { "FLVC", 1, { { 0, 16, 2, 2, { { 0, 0, 25.5F }, { 10, 255, 25.5F } } } } },   // alpha: linear 0 -> 255
        } },
        { "pic_b", 0, 1, { { "FLVI", 1, { { 0, 0, 1, 2, { { 0, 1, 0 }, { 20, 0, 0 } } } } } } },  // hidden from 20
        { "mat_a", 1, 2, {
            { "FLMC", 1, { { 0, 0, 2, 2, { { 0, 0, 0 }, { 10, 100, 0 } } } } },             // black red 0 -> 100
            { "FLTS", 1, { { 0, 0, 2, 2, { { 0, 0, 0.1F }, { 10, 1, 0.1F } } } } },         // translate S: linear 0 -> 1
        } },
        { "mat_b", 1, 1, { { "FLTP", 1, { { 0, 0, 1, 3, { { 0, 0, 0 }, { 4, 1, 0 }, { 8, 0, 0 } } } } } } },   // flipbook tex_b, tex_c, tex_b
        { "nobody", 0, 1, { { "FLVI", 1, { { 0, 0, 1, 1, { { 0, 1, 0 } } } } } } },                // unbound
    };
    build_flan(&flan, kE, sizeof kE / sizeof kE[0]);
    const char *names[2] = { "anim/t_a.bflan", "blyt/t.bflyt" };
    Buf files[2] = { flan, flyt };
    build_sarc(&arc, names, files, 2);

    // 1-2. the archive and the layout
    u32 n = 0;
    const u8 *ly = ul_sarc_find(arc.b, arc.n, "blyt/t.bflyt", &n);
    CHECK(ly && n == flyt.n);
    CHECK(!ul_sarc_find(arc.b, arc.n, "blyt/t.bfly", &n));
    UlLayout l;
    CHECK(ly && ul_layout_parse(ly, n, &l));
    if (s_fail) return 1;
    NEAR(l.w, 1920); NEAR(l.h, 1080);
    CHECK(l.ntex == 2 && !strcmp(l.tex[1], "tex_b"));
    {   // the text box and the window
        const s32 ti = ul_find_pane(&l, "txt"), wi = ul_find_pane(&l, "wnd");
        CHECK(ti >= 0 && l.pane[ti].kind == UL_PANE_TEXT && l.pane[ti].ext == 0 && l.ntext == 1);
        const UlText *tx = &l.text[0];
        CHECK(tx->mat == 1 && tx->pos == 0x9 && tx->shadow && !strcmp(tx->str, "Hi") && !strcmp(tx->id, "lbl"));
        NEAR(tx->font[1], 30); NEAR(tx->shadow_off[1], -2);
        CHECK(tx->top[0] == 0xFF && tx->top[1] == 0 && tx->shadow_col[0][3] == 0x80);
        CHECK(wi >= 0 && l.pane[wi].kind == UL_PANE_WINDOW && l.pane[wi].ext == 0 && l.nwin == 1 && l.pane[wi].mat == 1);
        const UlWindow *wd = &l.win[0];
        CHECK(wd->kind == UL_WND_HORIZONTAL_NO_CONTENT && wd->nframe == 1 && wd->vc_all && wd->fmat[0] == 0 && wd->frame[0] == 24 && wd->frame[2] == 32);
    }
    CHECK(l.nmat == 2 && !strcmp(l.mat[1].name, "mat_b"));
    CHECK(l.mat[0].ntex == 1 && l.mat[0].wrap[0][0] == RM_WRAP_REPEAT && l.mat[0].wrap[0][1] == RM_WRAP_MIRROR);
    NEAR(l.mat[0].srt[0].t[0], 0.25F);
    CHECK(l.mat[0].black[2] == 30 && l.mat[0].blend == UL_BLEND_DEFAULT);
    CHECK(l.mat[0].texcoord[0] == 0 && l.mat[0].proj[0] && l.mat[0].proj_flag[0] == UL_PROJ_ADJUST_SR && !l.mat[1].proj[0]);
    NEAR(l.mat[0].proj_t[0][0], 3); NEAR(l.mat[0].proj_s[0][1], 1);
    CHECK(l.mat[1].ntex == 2 && l.mat[1].tex[1] == 1 && l.mat[1].texcoord[1] == 1 && l.mat[1].blend == UL_BLEND_ADD);
    CHECK(l.mat[1].tev_c == UL_TEV_MODULATE && !l.mat[1].indirect);
    CHECK(l.npane == 7);
    const s32 root = ul_find_pane(&l, "RootPane"), grp = ul_find_pane(&l, "group"), box = ul_find_pane(&l, "box");
    const s32 pa = ul_find_pane(&l, "pic_a"), pb = ul_find_pane(&l, "pic_b");
    CHECK(root == 0 && l.pane[grp].parent == root && l.pane[box].parent == grp && l.pane[pa].parent == box && l.pane[pb].parent == box);
    CHECK(l.pane[box].kind == UL_PANE_BOUNDS && l.pane[pa].kind == UL_PANE_PIC && l.pane[pa].mat == 0 && l.pane[pb].mat == 1);
    CHECK(l.pane[pa].vc[3][3] == 0x80 && l.pane[pa].nuv == 1);
    NEAR(l.pane[pa].uv[0][3][0], 1); NEAR(l.pane[pa].uv[0][2][1], 1);

    // 3. curves
    const UlKey k3[3] = { { 0, 0, 0 }, { 10, 10, 1 }, { 10, 50, 0 } };
    NEAR(ul_curve_at(k3, 3, false, -5), 0);
    NEAR(ul_curve_at(k3, 3, false, 10), 50);   // (two keys on frame 10: the later one)
    NEAR(ul_curve_at(k3, 3, false, 99), 50);
    const UlKey lin[2] = { { 0, 0, 1 }, { 10, 10, 1 } };
    NEAR(ul_curve_at(lin, 2, false, 2.5F), 2.5F);   // (slopes 1: a straight line)
    const UlKey flat[2] = { { 0, 0, 0 }, { 10, 10, 0 } };
    NEAR(ul_curve_at(flat, 2, false, 5), 5);        // (smoothstep's midpoint)
    CHECK(ul_curve_at(flat, 2, false, 2) < 2.0F);
    NEAR(ul_curve_at(flat, 2, true, 9.9F), 0);

    // 4. the animation and the state
    u32 na = 0;
    const u8 *an = ul_sarc_find(arc.b, arc.n, "anim/t_a.bflan", &na);
    UlAnim a;
    CHECK(an && ul_anim_parse(an, na, &l, &a));
    if (s_fail) return 1;
    CHECK(a.frames == 60 && a.ntex == 2 && !strcmp(a.tex[1], "tex_c") && a.unbound == 1);
    UlState st;
    CHECK(ul_state_init(&l, &st));
    NEAR(st.pane[grp].t[0], 100); NEAR(st.pane[grp].alpha, 128);
    ul_anim_apply(&a, 5, &st);
    NEAR(st.pane[grp].t[0], 150); NEAR(st.pane[grp].s[0], 3); NEAR(st.pane[grp].size[1], 30);
    NEAR(st.pane[grp].alpha, 127.5F);
    NEAR(st.mat[0].black[0], 50); NEAR(st.mat[0].srt[0].t[0], 0.5F);
    CHECK(st.mat[1].pattern[0] == 1 && st.mat[1].pattern_of[0] == &a);
    CHECK(st.pane[pb].visible);
    ul_anim_apply(&a, 3.9F, &st);
    CHECK(st.mat[1].pattern[0] == 0);
    ul_state_reset(&l, &st);
    ul_anim_apply(&a, 30, &st);
    CHECK(!st.pane[pb].visible);
    NEAR(st.pane[grp].alpha, 255);

    // 5. world matrices, alpha, visibility, clipping
    ul_state_reset(&l, &st);
    Mat43 world[7];
    f32 alpha[7];
    bool vis[7];
    ul_world(&l, &st, world, alpha, vis);
    // group at (100, 50) scale 2: box at (0, -40) in it -> (100, -30); pic_a at (10, 0) in the box -> (120, -30)
    NEAR(world[box].m[3][0], 100); NEAR(world[box].m[3][1], -30);
    NEAR(world[pa].m[3][0], 120); NEAR(world[pa].m[3][1], -30);
    // alpha: group 128 passes through the box (no flag) to the pictures; the box's own 255 doesn't
    NEAR(alpha[grp], 128.0F / 255.0F); NEAR(alpha[pa], 128.0F / 255.0F); NEAR(alpha[pb], 200.0F / 255.0F * 128.0F / 255.0F);
    // pic_a: left origin, 40 x 20, under scale 2: its rectangle (120, -50) .. (200, -10)
    f32 r[4];
    ul_pane_rect(&l, &st, pa, world, r);
    NEAR(r[0], 120); NEAR(r[1], -50); NEAR(r[2], 200); NEAR(r[3], -10);
    // the box: origin bottom, 80 x 0 -> after a height of 10: (20, -30) .. (180, -10)
    st.pane[box].size[1] = 10;
    ul_pane_rect(&l, &st, box, world, r);
    NEAR(r[0], 20); NEAR(r[1], -30); NEAR(r[2], 180); NEAR(r[3], -10);
    st.pane[box].size[1] = 0;
    // pic_b turned 90 degrees: its x axis points up
    NEAR(world[pb].m[0][0], 0); NEAR(world[pb].m[0][1], 2);
    st.pane[grp].visible = false;
    ul_world(&l, &st, world, alpha, vis);
    CHECK(!vis[pa] && !vis[pb] && vis[root]);
    CHECK(ul_clip_of(&l, pa) == -1);
    l.pane[box].clip = true;
    CHECK(ul_clip_of(&l, pa) == box && ul_clip_of(&l, box) == -1);
    f32 m6[6];
    UlTexSrt srt = { { 0.25F, 0 }, 0, { 2, 1 } };
    ul_texsrt_mtx(&srt, m6);
    NEAR(m6[0], 2); NEAR(m6[2], 0.25F + 0.5F - 1.0F); NEAR(m6[4], 1); NEAR(m6[5], 0);

    // 6. the render model
    u32 calls = 0;
    const UlAnim *ap[1] = { &a };
    UlModel m;
    char err[128] = "";
    CHECK(ul_model_build(&l, ap, 1, fake_decode, &calls, &m, err, sizeof err));
    if (s_fail) return 1;
    // (and the window's two frames: no content, the left one reaching the right one, which is the same picture flipped)
    const s32 wp = ul_find_pane(&l, "wnd");
    CHECK(m.npic == 4 && m.pic_pane[0] == pa && m.pic_pane[1] == pb && m.part_of[pa] == 0 && m.part_of[grp] == -1);
    CHECK(m.pic_pane[2] == wp && m.pic_pane[3] == wp && m.part_piece[2] == 1 && m.part_piece[3] == 2 && m.part_mat[2] == 0);
    CHECK(m.rm.np == 4 && m.rm.nd == 4 && m.rm.nv == 24 && m.rm.v[6].bone == 1);
    {
        f32 r[4];
        CHECK(!ul_window_piece(&l, wp, 0, 172, 32, r));
        CHECK(ul_window_piece(&l, wp, 1, 172, 32, r) && r[0] == 0 && r[2] == 148 && r[3] == 32);
        CHECK(ul_window_piece(&l, wp, 2, 172, 32, r) && r[0] == 148 && r[2] == 24);
        // tex_a is 2 x 1 (fake_decode): the left frame's u runs 0 .. 74, the right one's 12 .. 0 (flipped)
        NEAR(m.rm.v[12 + 2].uv0[0], 74); NEAR(m.rm.v[18 + 2].uv0[0], 0); NEAR(m.rm.v[18 + 0].uv0[0], 12);
        CHECK(m.rm.d[2].wrap[0][0] == RM_WRAP_CLAMP);
    }
    CHECK(m.ntexname == 3 && ul_model_tex(&m, "tex_c") == 2 && m.missing == 1 && calls == 3);   // (tex_b of the pattern: the layout's)
    CHECK(m.rm.d[1].tex[0] == 0 && m.rm.d[1].tex[1] == 1 && m.rm.d[1].blend_dst == RM_BF_ONE && m.rm.d[0].blend_dst == RM_BF_INV_SRC_ALPHA);
    CHECK(m.rm.d[0].wrap[0][0] == RM_WRAP_REPEAT && m.rm.d[0].nstages == UL_STAGES);
    ul_state_reset(&l, &st);
    ul_anim_apply(&a, 5, &st);
    ul_world(&l, &st, world, alpha, vis);
    UlDrawState ds;
    ul_draw_state(&l, &m, &st, 1, alpha, &ds);
    CHECK(ds.tex[0] == 2 && ds.tex[1] == 1 && ds.white[0] == 229);   // (white 200 linear, encoded) the flipbook's tex_c on map 0
    CHECK(ds.pane[3] == (u8)(200.0F / 255.0F * 127.5F / 255.0F * 255.0F + 0.5F));
    ul_draw_state(&l, &m, &st, 0, alpha, &ds);
    CHECK(ds.black[0] == 122 && ds.tex[0] == 0);   // (black 50 linear, encoded)
    // pic_a's projection: tex_a (2 x 1) at its own size on the 40 x 20 rectangle (left origin: x 0..40, y -10..10 from
    // its point), centred 3 to the right of it, then the SRT's translate (0.5 at frame 5): s = 20 u - 0.5, t = 20 v - 9.5
    NEAR(ds.texmtx[0][0], 20); NEAR(ds.texmtx[0][1], 0); NEAR(ds.texmtx[0][2], -0.5F);
    NEAR(ds.texmtx[0][3], 0); NEAR(ds.texmtx[0][4], 20); NEAR(ds.texmtx[0][5], -9.5F);
    l.mat[0].proj_flag[0] = UL_PROJ_FIT_PANE;   // fitted to the pane: the plain UVs again (3 / 40 off), and the translate
    ul_draw_state(&l, &m, &st, 0, alpha, &ds);
    NEAR(ds.texmtx[0][0], 1); NEAR(ds.texmtx[0][2], 1.0F - 3.0F / 40.0F); NEAR(ds.texmtx[0][4], 1); NEAR(ds.texmtx[0][5], 0);

    ul_model_free(&m);
    ul_state_free(&st);
    ul_anim_free(&a);
    ul_layout_free(&l);
    free(flyt.b), free(flan.b), free(arc.b);
    printf("frontend_ult_layout: %s\n", s_fail ? "FAILED" : "ok");
    return s_fail ? 1 : 0;
}
