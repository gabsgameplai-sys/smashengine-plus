// hudgame_ult_steve.c — Steve's material gauge on his Ultimate damage panel (hudgame_ult.c): the bar of his dirt, wood,
// stone and iron, the gold and diamond icons, and the blinking of what a craft would spend.
//
// What the game's files hold (the same layout.arc as the panels, ui/layout/info/info_melee/info_melee; claim ult.hud.pickel):
//   the panel layouts info_melee_lct_player_00 / _01 have a parts pane "pickel" (under set_info_alpha; shown by their
//   animation "pickel", frame 1) holding the layout p9_info_melee_lct_pickel (300 x 60): the frame pic_bg (202 x 34), the
//   group "normal" with five parts panes on one spot, drawn in this order: set_lct_bar_03 (layout ..._pickel_bar_01: iron,
//   p9_..._color_06, with the pieces' divisions color_07), set_lct_bar_02 (_bar_03: stone, color_05), set_lct_bar_01
//   (_bar_02: wood, color_04), set_lct_bar_00 (_bar_00: dirt, color_00; its animation line_00_color picks the stage's
//   other first-grade blocks: 1 ice, 2 wool, 3 sand) and set_lct_bar_03_hl (_bar_04: the craft's blinking cover); and the
//   group "rare" with the gold (item_r_01) and diamond (item_r_02) icons, placed by material_off / _pos_2 / _pos_3 /
//   _pos_2_3, each with a blinking cover (craft_anim_g_on / craft_anim_on) and a flash when one is got (last_material_2 /
//   _3). A bar (180 x 16) holds a line growing from its left end by line_00_size (frame = width in pixels), the line of
//   the change behind it by line_00_get_size (bar_00's also places the black division), a flash on a gain (get_anim,
//   8 frames) and a dimmed look of a loss (lose_anim); the cover (_bar_04) is right-aligned at line_00_size's frame,
//   craft_size's frame + 1 pieces of 12 wide.
// What the game's frames show (sp_pickel_steve_craft_mined at 330, 371, 385 and 680; counts from the sim, which equals the
//   game there): the bar is always full. Iron takes 12 pixels a piece at its right end (the divisions every 12 from the
//   end), at most 8 pieces (96 pixels with 9 and with 16 iron: Eden frames of a long dig, 2026-12-08), the black division at its start; dirt, wood and stone share the rest in that order by their counts, a present
//   one at least 7 pixels, their ends rounded to whole pixels (330: 36 / 18 / 0 / 3 -> dirt 96, wood to 144; 680:
//   40 / 23 / 4 / 7 -> 57, 89, 96; 385: 37 / 19 / 1 / 3 -> 91, 137, 144; 371: 37 / 19 / 0 / 3 -> 95). A gain flashes
//   the whole segment of that material (371: the wood two frames after it was dug, get_anim's peak; 385: the stone).
// Our reading (tier 4, the code that fills it is not read): the flash is get_anim from the gain, the segment shown by the
// get line while the line itself stops at the segment's start; a loss the same with lose_anim (not seen in a frame); the
// divisions are color_07 laid in 36-pixel pieces from the end (the layout's own under5 animation does not give them); the
// craft's cover blinks over the last pieces of iron a craft now would spend (ult_pickel_craft_preview), the icons' covers
// over gold / diamond.
// Not drawn: the stage's other first-grade blocks (ice, wool, sand: the sim keeps dirt), a Kirby with Steve's ability.
//
// Presentation only (render thread, the mesh pass up): reads the World, never writes it.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL_log.h>

#include "hudgame.h"
#include "hudgame_ult_steve.h"
#include "lytplay.h"
#include "ult_status.h"

enum { MAT_DIRT, MAT_WOOD, MAT_STONE, MAT_IRON, MAT_GOLD, MAT_REDSTONE, MAT_DIAMOND, MAT_N };   // FighterPickelMaterialKind

// the bar layouts, in draw order (bottom first)
enum { B_IRON, B_STONE, B_WOOD, B_DIRT, B_N };
static const s32 kBarMat[B_N] = { MAT_IRON, MAT_STONE, MAT_WOOD, MAT_DIRT };
static const char *const kBarLayout[B_N] = { "p9_info_melee_lct_pickel_bar_01", "p9_info_melee_lct_pickel_bar_03",
                                             "p9_info_melee_lct_pickel_bar_02", "p9_info_melee_lct_pickel_bar_00" };
static const char *const kBarPane[B_N] = { "set_lct_bar_03", "set_lct_bar_02", "set_lct_bar_01", "set_lct_bar_00" };
enum { BA_SIZE, BA_GETSIZE, BA_GET, BA_LOSE, BA_COLOR, BA_LINEON, BA_LINEOFF, BA_N };   // (BA_COLOR: dirt; BA_LINE*: iron)
static const char *const kBarAnims[B_N][BA_N] = {
    { "line_00_size", "line_00_get_size", "get_anim", "lose_anim", NULL, "line_on", "line_off" },
    { "line_00_size", "line_00_get_size", "get_anim", "lose_anim", NULL, NULL, NULL },
    { "line_00_size", "line_00_get_size", "get_anim", "lose_anim", NULL, NULL, NULL },
    { "line_00_size", "line_00_get_size", "get_anim", "lose_anim", "line_00_color", NULL, NULL },
};
#define CRAFT_LAYOUT "p9_info_melee_lct_pickel_bar_04"
enum { CA_ON, CA_OFF, CA_SIZE, CA_POS, CA_N };
static const char *const kCraftAnims[CA_N] = { "craft_anim_on", "craft_anim_off", "craft_size", "line_00_size" };
#define MAIN_LAYOUT "p9_info_melee_lct_pickel"
enum { MA_OFF, MA_POS2, MA_POS3, MA_POS23, MA_GON, MA_GOFF, MA_DON, MA_DOFF, MA_GLAST, MA_DLAST, MA_N };
static const char *const kMainAnims[MA_N] = { "material_off", "material_pos_2", "material_pos_3", "material_pos_2_3",
                                              "craft_anim_g_on", "craft_anim_g_off", "craft_anim_on", "craft_anim_off",
                                              "last_material_2", "last_material_3" };

#define BAR_W 180.0F       // a bar's length (the line_00_size frames)
#define IRON_PX 12.0F      // a piece of iron (the divisions of color_07; the cover's craft_size step)
#define IRON_MAX 8         // the most pieces of iron the bar shows (see ends())
#define MIN_PX 7.0F        // the least a present dirt / wood / stone takes (fitted, see the head)
#define FLASH 8u           // get_anim's frames
#define DIV_PX 36.0F       // color_07's width: three pieces' divisions

typedef struct Port {
    bool seen;
    u32 last_t;
    s32 m[MAT_N];             // the counts last drawn
    u32 ch_t[B_N];            // a bar's material's last change, and whether it was a gain
    bool ch_gain[B_N], ch_seen[B_N];
    u32 gold_t, diamond_t;    // when one was last got
} Port;

// The pictures of a bar drawn for one look of a segment (the rest of the bar's pictures hidden in that draw).
enum { L_STEADY, L_GAIN, L_LOSS, L_BLACK, L_DIV, L_N };
#define MAXPIC 4
typedef struct BarPics { s32 n, pic[L_N][MAXPIC], npic[L_N]; f32 px[L_N][MAXPIC]; } BarPics;

struct UltSteveGauge {
    bool failed;
    LytPlay *main, *bar[B_N], *craft;
    BarPics pics[B_N];   // per look, the pictures shown and their parents' x in the bar
    f32 bar_x, bar_y;    // the bars' centre in the main layout (layout pixels from its centre, y up)
    f32 craft_x, craft_y;
    Port port[HG_MAX_PLAYERS];
};

// A pane's place in its layout, from the layout's own values (parents' offsets and scales; no turns in these layouts).
static void pane_place(const UlLayout *l, s32 i, f32 *x, f32 *y, f32 *s)
{
    f32 px = 0.0F, py = 0.0F, ps = 1.0F;
    for (; i >= 0; i = l->pane[i].parent) {
        const UlPane *p = &l->pane[i];
        px = p->t[0] + px * p->s[0], py = p->t[1] + py * p->s[1], ps *= p->s[0];
    }
    *x = px, *y = py, *s = ps;
}

static LytPlay *load(const u8 *arc, u32 n, const char *name, const char *const *anims, u32 nanim)
{
    const char *list[16];
    u32 k = 0;
    for (u32 i = 0; i < nanim && k < 16; i++)
        if (anims[i]) list[k++] = anims[i];
    char err[256] = "";
    LytPlay *p = lytplay_load_mem(arc, n, "steve gauge", name, list, k, NULL, err, sizeof err);
    if (!p) SDL_Log("hud: Ultimate Steve's gauge: %s", err);
    return p;
}

// The index of animation `a` in what load() kept of `anims` (NULL entries dropped); -1 when absent.
static s32 anim_ix(const char *const *anims, u32 a)
{
    if (!anims[a]) return -1;
    s32 k = 0;
    for (u32 i = 0; i < a; i++) k += anims[i] != NULL;
    return k;
}

// Each look's pictures: steady the line; a gain the get line(s) with the flash; a loss the lose line (bar_00) or the get line
// dimmed; bar_00's black division; bar_01's divisions.
static const char *const kLook[B_N][L_N][MAXPIC] = {
    { { "line_color" }, { "line_get_hl" }, { "line_get_hl" }, { NULL }, { "line_under5_hl" } },
    { { "line_color" }, { "line_get_hl" }, { "line_get_hl" }, { NULL }, { NULL } },
    { { "line_color" }, { "line_get_hl" }, { "line_get_hl" }, { NULL }, { NULL } },
    { { "line_color" }, { "line_get_bgcolor", "line_get_hl" }, { "line_lose" }, { "black_line" }, { NULL } },
};

static bool create(UltSteveGauge *g, const u8 *arc, u32 n)
{
    g->main = load(arc, n, MAIN_LAYOUT, kMainAnims, MA_N);
    g->craft = load(arc, n, CRAFT_LAYOUT, kCraftAnims, CA_N);
    bool ok = g->main && g->craft;
    for (s32 b = 0; b < B_N; b++) ok = (g->bar[b] = load(arc, n, kBarLayout[b], kBarAnims[b], BA_N)) && ok;
    if (!ok) return false;
    for (s32 b = 0; b < B_N; b++) {
        const UlLayout *bl = lytplay_layout(g->bar[b]);
        BarPics *bp = &g->pics[b];
        for (s32 k = 0; k < L_N; k++)
            for (s32 j = 0; j < MAXPIC && kLook[b][k][j]; j++) {
                const s32 i = ul_find_pane(bl, kLook[b][k][j]);
                if (i < 0) return false;
                f32 y, sc;
                bp->pic[k][bp->npic[k]] = i;
                pane_place(bl, bl->pane[i].parent, &bp->px[k][bp->npic[k]], &y, &sc);
                bp->npic[k]++;
            }
    }
    const UlLayout *l = lytplay_layout(g->main);
    const s32 bi = ul_find_pane(l, kBarPane[0]), ci = ul_find_pane(l, "set_lct_bar_03_hl");
    if (bi < 0 || ci < 0) return false;
    f32 s;
    pane_place(l, bi, &g->bar_x, &g->bar_y, &s);
    pane_place(l, ci, &g->craft_x, &g->craft_y, &s);
    return true;
}

void ult_steve_gauge_destroy(UltSteveGauge *g)
{
    if (!g) return;
    lytplay_destroy(g->main);
    lytplay_destroy(g->craft);
    for (s32 b = 0; b < B_N; b++) lytplay_destroy(g->bar[b]);
    free(g);
}

// The edits after the animations: the dimming of an eliminated player's panel (hudgame_ult.c's set_info_alpha x 0.45), and
// for a bar one look's pictures alone over [x0, x0 + w) of the bar (bar pixels from its left end), the texture laid one
// texel a pixel from phase u0 (the game's frames: the textures repeat at their own width; our layout player stretches a
// picture's texture over the picture, so the bar is drawn in pieces of at most one texture's width).
typedef struct Edit {
    const BarPics *bp;
    f32 dim;
    s32 look;                // -1: no bar edit
    f32 x0, w, u0, texw;
} Edit;

static void edit(void *user, const UlLayout *l, UlState *s)
{
    const Edit *e = user;
    if (l->npane) s->pane[0].alpha *= e->dim;
    if (e->look < 0) return;
    for (u32 i = 0; i < l->npane; i++) {
        if (l->pane[i].mat < 0) continue;
        s32 j = -1;
        for (s32 k = 0; k < e->bp->npic[e->look]; k++)
            if (e->bp->pic[e->look][k] == (s32)i) j = k;
        if (j < 0) {
            s->pane[i].alpha = 0.0F;
            continue;
        }
        UlPaneState *p = &s->pane[i];
        if (e->look == L_BLACK) {   // (line_00_get_size's place for it, shown on 1 .. 179)
            p->t[0] = -90.0F + e->x0 - e->bp->px[e->look][j];
            p->alpha = e->x0 >= 1.0F && e->x0 < 180.0F ? 255.0F : 0.0F;
            continue;
        }
        p->t[0] = -90.0F + e->x0 - e->bp->px[e->look][j], p->size[0] = e->w;
        if (e->look == L_DIV) p->alpha = 255.0F;
        const s32 mi = l->pane[i].mat;   // u in [u0, u0 + w / texw]: nn::ui2d's SRT about the centre, u' = (u - 0.5) S + 0.5 + T
        const f32 sc = e->w / e->texw;
        s->mat[mi].srt[0].s[0] = sc, s->mat[mi].srt[0].t[0] = e->u0 - 0.5F + 0.5F * sc;
    }
}

// One look of bar b over [x0, x1) of the bar, in pieces cut at the texture's repeats (texw pixels from the bar's left, the
// texture starting at phase u0 there).
static void draw_tiled(UltSteveGauge *g, s32 b, s32 look, const LytFrame *f, u32 nf, Edit *ed, f32 x0, f32 x1, f32 texw, f32 u0,
                       const LytPlace *pl, s32 x, s32 y, s32 vw, s32 vh)
{
    ed->bp = &g->pics[b], ed->look = look, ed->texw = texw;
    for (f32 a = x0; a < x1 - 0.01F;) {
        const f32 rel = (a / texw + u0) - (f32)(s32)(a / texw + u0 + 1000.0F) + 1000.0F;   // the texture's phase at a, 0 .. 1
        f32 cut = a + (1.0F - rel) * texw;
        if (cut > x1) cut = x1;
        ed->x0 = a, ed->w = cut - a, ed->u0 = rel;
        lytplay_draw_place(g->bar[b], -1, f, nf, edit, ed, pl, x, y, vw, vh);
        a = cut;
    }
    ed->look = -1;
}

// The segments' ends from the left (dirt, wood, stone, then iron to the bar's end): see the head.
static void ends(const s32 *m, f32 out[B_N])
{
    // (iron shows at most IRON_MAX pieces: the game's frames with 9 and 16 iron both give it 96 pixels, 8 x 12, and share the other 84 between
    // dirt, wood and stone (Eden, 2026-12-08: 42 / 23 / 4 / 9 and 47 / 26 / 9 / 16 -> dirt 49, wood 26, stone 8); ours gave 12 a piece to the
    // bar's end, so from 15 iron the whole bar was iron (2026-12-08 playtest))
    f32 iron = (f32)(m[MAT_IRON] < IRON_MAX ? m[MAT_IRON] : IRON_MAX) * IRON_PX;
    if (iron > BAR_W) iron = BAR_W;
    const f32 room = BAR_W - iron;
    f32 w[3] = { 0 };
    bool fixed[3] = { false, false, false };
    for (int pass = 0; pass < 3; pass++) {   // the proportional share, a present one raised to MIN_PX (the rest shared again)
        f32 left = room, sum = 0.0F;
        for (int k = 0; k < 3; k++) {
            if (m[k] <= 0) continue;
            if (fixed[k]) left -= MIN_PX;
            else sum += (f32)m[k];
        }
        bool again = false;
        for (int k = 0; k < 3; k++) {
            if (m[k] <= 0) w[k] = 0.0F;
            else if (fixed[k]) w[k] = MIN_PX;
            else {
                w[k] = sum > 0.0F ? left * (f32)m[k] / sum : 0.0F;
                if (w[k] < MIN_PX && left > 3.0F * MIN_PX) fixed[k] = again = true;
            }
        }
        if (!again) break;
    }
    const bool any = m[0] > 0 || m[1] > 0 || m[2] > 0;
    f32 c = 0.0F;
    c += w[0], out[B_DIRT] = any ? (f32)(s32)(c + 0.5F) : 0.0F;
    c += w[1], out[B_WOOD] = any ? (f32)(s32)(c + 0.5F) : 0.0F;
    out[B_STONE] = any ? room : 0.0F;
    out[B_IRON] = m[MAT_IRON] > 0 ? BAR_W : out[B_STONE];
    if (!any) out[B_DIRT] = out[B_WOOD] = 0.0F;
}

void ult_steve_gauge_draw(UltSteveGauge **gp, const u8 *arc, u32 narc, const World *w, const Entity *e, s32 port, bool out,
                          const UlLayout *panel, const LytPlace *pl, u32 t, s32 x, s32 y, s32 vw, s32 vh)
{
    if (!gp || !w || !e || !panel || !pl || port < 0 || port >= HG_MAX_PLAYERS) return;
    World *mw = (World *)w;   // (the sim's readers take a non-const World; nothing is written)
    s32 m[MAT_N];
    for (s32 k = 0; k < MAT_N; k++) m[k] = ult_pickel_material(mw, e, k);
    if (m[MAT_DIRT] < 0) return;   // not Steve
    if (!*gp) {
        UltSteveGauge *g = calloc(1, sizeof *g);
        if (!g) return;
        *gp = g;
        if (!create(g, arc, narc)) g->failed = true;
    }
    UltSteveGauge *g = *gp;
    if (g->failed) return;
    const s32 pi = ul_find_pane(panel, "pickel");
    if (pi < 0) return;
    f32 ox, oy, os;
    pane_place(panel, pi, &ox, &oy, &os);
    const f32 s = pl->scale * os, cx = pl->cx + ox * pl->scale, cy = pl->cy + oy * pl->scale;

    Port *p = &g->port[port];
    if (!p->seen || t < p->last_t || t > p->last_t + 2u) {   // (first sight, a rewind or rollback, frames not drawn: nothing carried over)
        memset(p, 0, sizeof *p);
        p->seen = true;
        memcpy(p->m, m, sizeof p->m);
        p->gold_t = p->diamond_t = t - 1000u;
    }
    for (s32 b = 0; b < B_N; b++) {
        const s32 k = kBarMat[b];
        if (m[k] != p->m[k]) p->ch_t[b] = t, p->ch_gain[b] = m[k] > p->m[k], p->ch_seen[b] = true;
    }
    if (m[MAT_GOLD] > p->m[MAT_GOLD]) p->gold_t = t;
    if (m[MAT_DIAMOND] > p->m[MAT_DIAMOND]) p->diamond_t = t;
    memcpy(p->m, m, sizeof p->m);
    p->last_t = t;

    f32 end[B_N], start[B_N];
    ends(m, end);
    start[B_DIRT] = 0.0F, start[B_WOOD] = end[B_DIRT], start[B_STONE] = end[B_WOOD], start[B_IRON] = end[B_STONE];
    s32 cost[MAT_N];
    const bool can = ult_pickel_craft_preview(mw, e, cost);
    Edit ed = { NULL, out ? 0.45F : 1.0F, -1, 0.0F, 0.0F, 0.0F, 1.0F };

    // the frame and the rare icons
    LytFrame f[8];
    u32 nf = 0;
    const bool hg = m[MAT_GOLD] > 0, hd = m[MAT_DIAMOND] > 0;
    f[nf++] = (LytFrame){ hg && hd ? MA_POS23 : hg ? MA_POS2 : hd ? MA_POS3 : MA_OFF, 0.0F };
    f[nf++] = can && cost[MAT_GOLD] > 0 ? (LytFrame){ MA_GON, (f32)(t % 54u) } : (LytFrame){ MA_GOFF, 0.0F };
    f[nf++] = can && cost[MAT_DIAMOND] > 0 ? (LytFrame){ MA_DON, (f32)(t % 54u) } : (LytFrame){ MA_DOFF, 0.0F };
    if (t - p->gold_t < FLASH) f[nf++] = (LytFrame){ MA_GLAST, (f32)(t - p->gold_t) };
    if (t - p->diamond_t < FLASH) f[nf++] = (LytFrame){ MA_DLAST, (f32)(t - p->diamond_t) };
    const LytPlace mp = { cx, cy, s };
    lytplay_draw_place(g->main, -1, f, nf, edit, &ed, &mp, x, y, vw, vh);

    // the segments, each its own material's texture one texel a pixel; a changed material's segment flashes (get_anim) or
    // dims (lose_anim) for FLASH frames
    static const f32 kTexW[B_N] = { 90.0F, 48.0F, 48.0F, 48.0F };   // color_06 (iron), color_05 / _04 / _00 (the BNTX's sizes)
    // the texture's phase at the bar's left end (fitted on the game's frames 330 / 680: dirt and wood half a texture,
    // iron 87 of its 90 texels)
    static const f32 kPhase[B_N] = { 87.0F / 90.0F, 0.5F, 0.5F, 0.5F };
    const LytPlace bp = { cx + g->bar_x * s, cy + g->bar_y * s, s };
    for (s32 b = 0; b < B_N; b++) {
        if (end[b] <= start[b]) continue;
        const char *const *an = kBarAnims[b];
        const bool live = p->ch_seen[b] && t - p->ch_t[b] < FLASH;
        const s32 look = !live ? L_STEADY : p->ch_gain[b] ? L_GAIN : L_LOSS;
        nf = 0;
        if (anim_ix(an, BA_COLOR) >= 0) f[nf++] = (LytFrame){ (u32)anim_ix(an, BA_COLOR), 0.0F };   // dirt (the sim's only first grade)
        if (look == L_GAIN) f[nf++] = (LytFrame){ (u32)anim_ix(an, BA_GET), (f32)(t - p->ch_t[b]) };
        if (look == L_LOSS) f[nf++] = (LytFrame){ (u32)anim_ix(an, BA_LOSE), 0.0F };
        draw_tiled(g, b, look, f, nf, &ed, start[b], end[b], kTexW[b], kPhase[b], &bp, x, y, vw, vh);
    }
    // bar_00's black division at the iron's start; the iron's divisions (color_07, 36 wide: three pieces' marks)
    if (m[MAT_IRON] > 0) {   // (bar_01's divisions under bar_00's black line, as the layout's order draws them)
        f[0] = (LytFrame){ (u32)anim_ix(kBarAnims[B_IRON], BA_LINEON), 0.0F };
        draw_tiled(g, B_IRON, L_DIV, f, 1, &ed, end[B_STONE], BAR_W, DIV_PX, 0.0F, &bp, x, y, vw, vh);
        ed.bp = &g->pics[B_DIRT], ed.look = L_BLACK, ed.x0 = end[B_STONE];
        lytplay_draw_place(g->bar[B_DIRT], -1, NULL, 0, edit, &ed, &bp, x, y, vw, vh);
        ed.look = -1;
    }

    // the craft's cover: the last pieces of iron a craft now would spend
    if (can && cost[MAT_IRON] > 0 && m[MAT_IRON] > 0) {
        const s32 shown = m[MAT_IRON] < IRON_MAX ? m[MAT_IRON] : IRON_MAX;
        const s32 pieces = cost[MAT_IRON] < shown ? cost[MAT_IRON] : shown;
        nf = 0;
        f[nf++] = (LytFrame){ CA_SIZE, (f32)(pieces - 1) };
        f[nf++] = (LytFrame){ CA_POS, BAR_W };
        f[nf++] = (LytFrame){ CA_ON, (f32)(t % 60u) };
        const LytPlace hp = { cx + g->craft_x * s, cy + g->craft_y * s, s };
        lytplay_draw_place(g->craft, -1, f, nf, edit, &ed, &hp, x, y, vw, vh);
    }
}
