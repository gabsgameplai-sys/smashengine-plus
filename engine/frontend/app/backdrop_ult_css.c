// backdrop_ult_css.c — Ultimate's whole character-select backdrop (backdrop.h, id "ultimate:css"): the full-screen background
// layer, the mode bar across the top and the dark band behind the grid, each where the game places it.
//
// What the game draws (research/ui_backdrops.md "Ultimate: the whole select backdrop"; Eden draw log of a select frame):
//   1. ui/layout/menu/select_bg/select_bg/layout.arc, the full 1920x1080 screen (16 draws): picture bg_00 (a colour field),
//      three warm flares and three additive flares (bg_flare_*, pulsed by the shine_s_* animations), the sunshaft (a rotating ray
//      texture, 5000-frame loop) and eight streaks (locus_NN: pos / rotate / transparence poses and a speed animation that
//      scrolls the streak across);
//   2. the chara_select layout's bg_mode_base (1920x64 at the top, the mode's texture under a mask; anim bg_melee);
//   3. the dark band: chara_select's black_base_com (opaque near-black) and black_base_def (an additive grunge), 1920x632 at y 180;
//      the game shows its grid's flame only inside the fighter cells, so it is not drawn here (a theme puts it in our cells with
//      `cell_window = "ultimate_flame"`);
//   4. bg_mask01, the shade under the top bar.
// 2-4 can be left out (backdrop_set_ult_band: a theme whose cells carry their own black backing, look.toml [tile] backing).
// All through the layout player (lytplay.h) from the user's own data.arc; nothing is stored in the repo. The game's code picks the
// streak and shine variants at run time (not known): here each cycle's variants come from a hash, the cycle lengths from the chosen
// speed / shine animations (approximated, claim ult.css.bg_variants).
//
// Presentation only. Deterministic in t (frame = t * 60).
#include "backdrop.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gamedata.h"
#include "lytplay.h"
#include "ult_fighter.h"
#include "ult_fs.h"

#define BG_ARC "ui/layout/menu/select_bg/select_bg/layout.arc"
#define CS_ARC "ui/layout/menu/chara_select/chara_select/layout.arc"
enum { NLOCUS = 8, MAXV = 12, NSHINE = 8 };

typedef struct Kind { u16 idx[MAXV]; u8 n; } Kind;   // animation indices of one kind of variant

struct Backdrop {
    LytPlay *bg, *cs;
    s32 sunshaft;
    u16 shine[NSHINE];
    Kind loc[NLOCUS][4];            // per streak: pos, rotate, speed, transparence
    s32 bar, shade, band[2];        // chara_select panes (band: black_base_com, black_base_def)
    s32 bar_anim;
    bool no_band;                   // backdrop_set_ult_band(false): no bar, band or shade (the background alone)
    f64 frame;
};

static u32 hash3(u32 a, u32 b, u32 c)
{
    u32 h = a * 0x9E3779B1u ^ (b + 0x7F4A7C15u) * 0x85EBCA6Bu ^ (c + 0x165667B1u) * 0xC2B2AE35u;
    h ^= h >> 15, h *= 0x2C1B3C6Du, h ^= h >> 12, h *= 0x297A2D39u, h ^= h >> 15;
    return h;
}

static const char *const kKind[4] = { "pos", "rotate", "speed", "transparence" };

static Backdrop *css_create(char *err, size_t errlen)
{
    const UltGame *g = ult_loader();
    if (!g || !g->fs) {
        snprintf(err, errlen, "Ultimate's data isn't open");
        return NULL;
    }
    Backdrop *b = calloc(1, sizeof *b);
    if (!b) return NULL;
    u32 n = 0;
    u8 *arc = ult_fs_read(g->fs, BG_ARC, &n);
    if (!arc) {
        snprintf(err, errlen, "%s: not in the archive", BG_ARC);
        goto fail;
    }
    // the animations the archive holds, as a list (names kept for the loader)
    static char names[400][40];
    const char *list[400];
    u32 na = 0;
    char path[96];
    u32 sz;
    snprintf(names[na], 40, "sunshaft"), b->sunshaft = (s32)na, list[na] = names[na], na++;
    for (u32 s = 0; s < NSHINE; s++) {
        snprintf(names[na], 40, "shine_s_%02u", s);
        snprintf(path, sizeof path, "anim/select_bg_%s.bflan", names[na]);
        if (!ul_sarc_find(arc, n, path, &sz)) continue;
        b->shine[s] = (u16)na, list[na] = names[na], na++;
    }
    for (u32 l = 0; l < NLOCUS; l++)
        for (u32 k = 0; k < 4; k++)
            for (u32 v = 0; v < MAXV; v++) {
                if (na >= 400) break;
                snprintf(names[na], 40, "locus_%02u_%s_%02u", l, kKind[k], v);
                snprintf(path, sizeof path, "anim/select_bg_%s.bflan", names[na]);
                if (!ul_sarc_find(arc, n, path, &sz)) continue;
                b->loc[l][k].idx[b->loc[l][k].n++] = (u16)na, list[na] = names[na], na++;
            }
    b->bg = lytplay_load_mem(arc, n, BG_ARC, "select_bg", list, na, NULL, err, errlen);
    free(arc);
    arc = NULL;
    if (!b->bg) goto fail;
    static const char *const cs_anims[] = { "bg_melee" };
    b->cs = lytplay_load(CS_ARC, "chara_select", cs_anims, 1, NULL, err, errlen);
    if (!b->cs) goto fail;
    b->bar = ul_find_pane(lytplay_layout(b->cs), "bg_mode_base");
    b->shade = ul_find_pane(lytplay_layout(b->cs), "bg_mask01");
    b->band[0] = ul_find_pane(lytplay_layout(b->cs), "black_base_com");
    b->band[1] = ul_find_pane(lytplay_layout(b->cs), "black_base_def");
    return b;
fail:
    free(arc);
    if (b->bg) lytplay_destroy(b->bg);
    if (b->cs) lytplay_destroy(b->cs);
    free(b);
    return NULL;
}

static void css_step(Backdrop *b, f64 t)
{
    b->frame = t * 60.0;
}

// A cycle chain: the animation (of `n` choices, at `idx`) running at frame f, cycles back to back, each picked by hash(seed, k).
// len(anim) in frames (min 1); returns the cycle's animation slot (0..n-1) and the frame inside it.
static bool chain(const LytPlay *p, const u16 *idx, u32 n, u32 seed, f64 f, u32 *slot, f64 *fr, u32 *cycle)
{
    if (!n) return false;
    f64 at = 0;
    for (u32 k = 0; k < 100000; k++) {
        const u32 s = hash3(seed, k, 1) % n;
        f64 len = (f64)lytplay_anim(p, idx[s])->frames;
        if (len < 20) len = 20;
        if (f < at + len) {
            *slot = s, *fr = f - at, *cycle = k;
            return true;
        }
        at += len;
    }
    return false;
}

static void css_draw(Backdrop *b, s32 x, s32 y, s32 w, s32 h, u8 mask, bool own_mask)
{
    if (w <= 0 || h <= 0) return;
    LytFrame fr[64];
    u32 nf = 0;
    const f64 f = b->frame;
    fr[nf++] = (LytFrame){ (u32)b->sunshaft, (f32)fmod(f, 5000.0) };
    u32 s, c;
    f64 ff;
    if (chain(b->bg, b->shine, NSHINE, 7, f, &s, &ff, &c)) fr[nf++] = (LytFrame){ b->shine[s], (f32)ff };
    for (u32 l = 0; l < NLOCUS; l++) {
        const Kind *k = b->loc[l];
        if (!k[2].n) continue;
        if (!chain(b->bg, k[2].idx, k[2].n, 100 + l, f, &s, &ff, &c)) continue;
        for (u32 q = 0; q < 4; q++) {
            if (q == 2) {
                fr[nf++] = (LytFrame){ k[2].idx[s], (f32)ff };
            } else if (k[q].n) {
                fr[nf++] = (LytFrame){ k[q].idx[hash3(200 + l, c, q) % k[q].n], 0 };
            }
        }
    }
    const f32 sc = fmaxf((f32)w / 1920.0F, (f32)h / 1080.0F);
    const LytPlace pl = { (f32)w * 0.5F, (f32)h * 0.5F, sc };
    lytplay_draw_place(b->bg, -1, fr, nf, NULL, NULL, &pl, x, y, w, h);
    (void)mask, (void)own_mask;
    if (b->no_band) return;
    const LytFrame bar = { 0, 0 };
    if (b->bar >= 0) lytplay_draw_place(b->cs, b->bar, &bar, 1, NULL, NULL, &pl, x, y, w, h);
    for (s32 i = 0; i < 2; i++)
        if (b->band[i] >= 0) lytplay_draw_place(b->cs, b->band[i], NULL, 0, NULL, NULL, &pl, x, y, w, h);
    if (b->shade >= 0) lytplay_draw_place(b->cs, b->shade, NULL, 0, NULL, NULL, &pl, x, y, w, h);
}

void backdrop_ult_css_set_band(Backdrop *b, bool band) { b->no_band = !band; }   // (backdrop.c's backdrop_set_ult_band)

static void css_destroy(Backdrop *b)
{
    if (!b) return;
    lytplay_destroy(b->bg);
    lytplay_destroy(b->cs);
    free(b);
}

const BackdropDesc backdrop_ult_css = {
    .id = "ultimate:css",
    .game = MGAME_ULTIMATE,
    .title = "Ultimate character select backdrop (background, mode bar and dark band)",
    .create = css_create,
    .step = css_step,
    .draw = css_draw,
    .destroy = css_destroy,
};
