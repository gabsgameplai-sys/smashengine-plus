// hudgame_ult.c — Ultimate's players' damage panels (hudgame.h): the info layout of the user's data.arc played by the layout
// player (lytplay.h), one panel per player, with the pictures and colours the game's code fills in.
//
// What the game's files hold (claims ult.hud.*):
//   ui/layout/info/info_melee/info_melee/layout.arc: the HUD layout info_melee, whose parts panes p1..p4 place the big
//   panel (layout info_melee_lct_player_00) for up to four players and p1_2, p2_2, p3_2, p4_2, p5..p8 the small one
//   (info_melee_lct_player_01) for five to eight; its animation "player" moves them by frame = the number of players
//   (frame 1 two, 3 three, 4 four, 5..8 five to eight). A panel: the player-coloured disc behind the portrait (face_bg,
//   its animation's frame = the port, 8 a CPU's grey) and its slow glow (face_bg_anim, 360 frames looped), the portrait
//   (set_rep_00: the fighter's chara_4 art, laid by the material's pane-based projection at its own pixel size, 162 or
//   224 square, centred: the 224 ones are the fighters that reach further; its second map com_player_mask cuts it to
//   the box, which the game turns off (animation mii_off: the map becomes com_white8) for all but the Miis, so ears,
//   hair and hands reach out of the box), the series emblem behind the percent tinted the player's colour (set_rep_01:
//   ui/replace/series/series_0/series_0_<series>.bntx by ui_chara_db / ui_series_db), the name plate, the percent's
//   digits (set_dmg_num_3 / 2 / 1, the tenth set_dmg_num_dec after the point set_dmg_num_p, "%" set_dmg_p:
//   ui/replace/localize/localize_info_melee_num_p.bntx), each a texture pattern by the digit (num_3 / num_2 / num_1 /
//   num_dec_01) and shown by count (dig: frame = digits - 1; dec: the tenths), the stocks (set_rep_stock_00..04: the
//   fighter's chara_2 stock icon; the animation stock's frame = stocks, 6 = one icon, "x" and the count).
//   ui/param/info/hud_param.prc: the percent's colour by damage (hud_damage_base_color_param: damage keys 12 / 35 / 50
//   / 75 / 100 / 170 / 200 with the digits' colour; interpolated between them here), and a hit's "rumble"
//   (hud_damage_rumble_param: the hit's damage ranks it low under middle_rank_damage_min (3), high over its max (15);
//   hud_damage_rumble_color_param_low / _middle / _high: the digits' colours frame by frame, 12 / 18 / 24 frames;
//   moving_width / height min..max 10..42 and angular_velocity 82: the shake).
// A hit's reaction: the change of the percent since the last frame drawn (render-side; a rollback redraws). The
// digits play dig_<n>_restore_<rank> (12 frames: squashed to 0.8 wide and stretched 2.2 .. 2.8 tall at frame 5, back at 8,
// a smaller bounce to 12) and take the rank's colours frame by frame; they shake along a direction turning
// angular_velocity degrees a frame, as far as moving_width / height by the damage between the middle rank's bounds,
// fading by 0.8 a frame (the param 0x1cfb1b8923's value: our reading of the unnamed params, claim ult.hud.rumble).
// The name: the game's own font isn't read (the text panes name FOT-RodinNTLGPro-B64 / -EB64, the data's ui/font/*.bfotf,
// which aren't plain font files; claim ult.hud.font). Instead the name as the user's game draws it, when tools/ult_hudnames.py
// has captured it into the cache (ultimate/hudnames/: one picture a fighter, placed on the text pane set_txt_00 as the game
// drew it, claim ult.hud.names); else the shell's body face fitted to the pane, in hud() (claim ult.hud.name-fit). Not
// drawn: the portrait's third map (the stripe wipe Joker's jack_mask_on / off slides), the KO's effects (set_fxui_*),
// the stamina / coin / spirits gauges, the Final Smash meter ("charge"), the stock lost
// animation. The fighters' meters: hudgame_ult_steve.c (Steve), hudgame_ult_meters.c (the others). An eliminated player's panel is
// dimmed with its percent hidden (ours: claim ult.hud.out).
// A fighter from another game: its own game's face (Brawl's in-match portrait, Smash 4's face icon, Melee's and SSB64's
// select-screen portraits) and stock icon (its face where it has none), through the session's UI art (ui_art.h).
//
// Presentation only (render thread, the mesh pass up): reads the World, never writes it.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL_log.h>

#include "gamedata.h"
#include "hud.h"
#include "hudgame.h"
#include "hudgame_ult_meters.h"
#include "hudgame_ult_steve.h"
#include "costname.h"
#include "lytplay.h"
#include "lyttext.h"
#include "mesh.h"
#include "sm_cache.h"
#include "stb_image.h"   // (app/css: cssview.c holds the implementation)
#include "ui_art.h"
#include "ui_render.h"
#include "ult_fighter.h"
#include "ult_fighters.h"
#include "ult_fs.h"
#include "ult_model.h"
#include "ult_prc.h"
#include "ult_tex.h"

#define INFO_ARC "ui/layout/info/info_melee/info_melee/layout.arc"
#define HUD_PARAM "ui/param/info/hud_param.prc"
#define PCT_TEX "ui/replace/localize/localize_info_melee_num_p.bntx"
static const char *const kPanelLayout[2] = { "info_melee_lct_player_00", "info_melee_lct_player_01" };   // big, small

enum {
    A_DIG, A_NUM1, A_NUM2, A_NUM3, A_NUMDEC, A_DEC, A_DMGP, A_FACEBG, A_FACEBG_ANIM, A_STOCK,
    A_MII_ON, A_MII_OFF,   // the portrait's mask on / off (set_rep_00's second map: com_player_mask / com_white8)
    A_DOLLY, A_DOLLY_ANIM,   // Terry's GO! (dolly_onoff shown; the letters' loop): hudgame_ult_meters.c ult_meters_go
    A_RESTORE,   // dig_<d>_restore_<r>: d = 0 ("%"), 1, 2, 3, then dig_dec_01 (the point and the tenth); r = 1..3
    A_N = A_RESTORE + 15,
};
static const char *const kAnims[A_N] = {
    "dig", "num_1", "num_2", "num_3", "num_dec_01", "dec", "set_dmg_p", "face_bg", "face_bg_anim", "stock", "mii_on", "mii_off", "dolly", "dolly_anim",
    "dig_0_restore_1", "dig_0_restore_2", "dig_0_restore_3", "dig_1_restore_1", "dig_1_restore_2", "dig_1_restore_3",
    "dig_2_restore_1", "dig_2_restore_2", "dig_2_restore_3", "dig_3_restore_1", "dig_3_restore_2", "dig_3_restore_3",
    "dig_dec_01_restore_1", "dig_dec_01_restore_2", "dig_dec_01_restore_3",
};
enum { X_FACE, X_STOCK, X_SERIES, X_PCT, X_N };
static const char *const kExtra[X_N] = { "hg_face", "hg_stock", "hg_series", "hg_pct" };
// the digits' materials (coloured by damage) and the panes that shake
static const char *const kDigitMats[] = { "set_dmg_num_1", "set_dmg_num_2", "set_dmg_num_3", "set_dmg_num_p", "set_dmg_num_dec", "set_dmg_p" };
#define NDIGMAT (sizeof kDigitMats / sizeof kDigitMats[0])
static const char *const kDigitPanes[] = { "dig_3", "dig_2", "dig_1_reach", "dig_dec", "dig_0_reach" };
#define NDIGPANE (sizeof kDigitPanes / sizeof kDigitPanes[0])

#define MAX_KEYS 16
#define MAX_SEQ 32
typedef struct Rgb2 { f32 mul[3], add[3]; } Rgb2;   // the digits' white (mul) and black (add) colours

// One panel's loaded layout: per player, made for its fighter's art.
typedef struct Panel {
    LytPlay *lp;
    s32 small, slot_game, kind, costume;
    bool failed;
    bool masked;   // the portrait cut to the panel's box (mii_on): a Mii, another game's face
    s32 mat_digit[NDIGMAT], mat_face, mat_series, mat_pct, mat_stock[5];
    s32 pane_digit[NDIGPANE], pane_alpha;
    // the name as the game drew it (tools/ult_hudnames.py's capture; NULL: the placeholder font): its size and its top-left
    // from the name pane's centre, layout pixels (y down)
    MeshImage *name_img;
    f32 name_w, name_h, name_ox, name_oy;
} Panel;

// One captured name (the cache's ultimate/hudnames/index.txt).
typedef struct NameShot {
    char kind[24];
    s32 costume;   // -1: the fighter's own name (not a costume's, costname.h)
    char file[48];
    f32 w, h, ox, oy;   // layout pixels
} NameShot;

// The damage reaction, per port (render-side: the change since the last frame drawn).
typedef struct React {
    bool seen, hit;
    f32 prev;
    u32 last_t, hit_t;
    f32 hit_d;
} React;

struct HgState {
    u8 *arc;
    u32 narc;
    // the panels' places by player count (1..8): the layout's centre-relative position and scale, and which panel
    f32 px[8][8], py[8][8], ps[8][8];
    // the colours
    u32 nbase;
    f32 base_dmg[MAX_KEYS];
    Rgb2 base[MAX_KEYS];
    u32 nseq[3];
    Rgb2 seq[3][MAX_SEQ];
    f32 rank_min, rank_max, move_w[2], move_h[2], ang0, ang_vel, fade;
    // ui_chara_db's ui name -> its series' name (ui_series_db)
    UltPrc chara_db, series_db;
    bool have_db;
    Panel pan[HG_MAX_PLAYERS][2];
    React re[HG_MAX_PLAYERS];
    UltSteveGauge *steve;   // Steve's material gauge (hudgame_ult_steve.c)
    UltMeters *meters;      // the other fighters' meters (hudgame_ult_meters.c)
    NameShot *names;        // the captured names (none: every name in the placeholder font)
    u32 nnames;
    // the players' tags over the fighters' heads (ult_tag): info_playercursor's part layout, loaded on first use
    LytPlay *tag;
    bool tag_failed;
    s32 tag_root, tag_txt;
};

static const f32 kLw = 1920.0F, kLh = 1080.0F;   // the layouts' screen
static const u32 kCrossFace = 162;   // another game's face: the size of most of Ultimate's chara_4 portraits

// ---- loading ----

static UltFs *fs_of(void)
{
    const UltGame *g = ult_loader();
    return g ? g->fs : NULL;
}

// a BNTX's first texture as straight sRGB (lytplay.c's colour handling: unorm art is linear and premultiplied)
static bool bntx_image(const char *path, RmImage *out)
{
    UltFs *fs = fs_of();
    u32 n = 0;
    u8 *d = fs ? ult_fs_read(fs, path, &n) : NULL;
    if (!d) return false;
    UltTexInfo info;
    char err[128];
    bool ok = ult_bntx_decode(d, n, 0, out, &info, err, sizeof err);
    free(d);
    if (ok && (info.fmt & 0xFF) != 0x06) ult_ui_art_to_srgb(out);
    return ok;
}

static bool transparent(RmImage *out)
{
    out->rgba = calloc(1, 4);
    out->w = out->h = 1;
    return out->rgba != NULL;
}

// a picture padded to a square, centred, then resampled (bilinear) to `side` pixels: another game's art at the size of
// Ultimate's own portraits, which the panel shows at their own pixel size (claim ult.hud.portrait)
static void fit_square(RmImage *im, u32 side)
{
    if (!im->rgba || !im->w || !im->h) return;
    const u32 s = im->w > im->h ? im->w : im->h;
    u8 *sq = calloc((size_t)s * s, 4), *px = calloc((size_t)side * side, 4);
    if (!sq || !px) {
        free(sq), free(px);
        return;
    }
    const u32 ox = (s - im->w) / 2, oy = (s - im->h) / 2;
    for (u32 y = 0; y < im->h; y++) memcpy(sq + ((size_t)(y + oy) * s + ox) * 4, im->rgba + (size_t)y * im->w * 4, (size_t)im->w * 4);
    const f32 k = (f32)s / (f32)side;
    for (u32 y = 0; y < side; y++)
        for (u32 x = 0; x < side; x++) {
            f32 fx = ((f32)x + 0.5F) * k - 0.5F, fy = ((f32)y + 0.5F) * k - 0.5F;
            fx = fx < 0.0F ? 0.0F : fx > (f32)(s - 1) ? (f32)(s - 1) : fx;
            fy = fy < 0.0F ? 0.0F : fy > (f32)(s - 1) ? (f32)(s - 1) : fy;
            const u32 x0 = (u32)fx, y0 = (u32)fy, x1 = x0 + 1 < s ? x0 + 1 : x0, y1 = y0 + 1 < s ? y0 + 1 : y0;
            const f32 ax = fx - (f32)x0, ay = fy - (f32)y0;
            for (int c = 0; c < 4; c++) {
                const f32 a = sq[((size_t)y0 * s + x0) * 4 + c], b = sq[((size_t)y0 * s + x1) * 4 + c];
                const f32 d = sq[((size_t)y1 * s + x0) * 4 + c], e = sq[((size_t)y1 * s + x1) * 4 + c];
                const f32 v = (a + (b - a) * ax) * (1.0F - ay) + (d + (e - d) * ax) * ay;
                px[((size_t)y * side + x) * 4 + c] = (u8)(v + 0.5F);
            }
        }
    free(sq);
    free(im->rgba);
    im->rgba = px;
    im->w = im->h = (u16)side;
}

static const char *ult_ui_of(s32 kind)
{
    const UltGame *g = ult_loader();
    const char *name = g && kind >= 0 ? ult_game_kind_name(g, (u32)kind) : NULL;
    return name ? ult_ui_name(name) : NULL;
}

// the series' name of a fighter's UI name (ui_chara_db's ui_series_id, ui_series_db's name_id)
static const char *series_of(const HgState *g, const char *ui)
{
    if (!g->have_db || !ui) return NULL;
    const UltParam *rows = ult_prc_getn(&g->chara_db.root, "db_root"), *srows = ult_prc_getn(&g->series_db.root, "db_root");
    if (!rows || !srows) return NULL;
    for (u32 i = 0; i < rows->n; i++) {
        const UltParam *r = ult_prc_at(rows, i), *nm = r ? ult_prc_getn(r, "name_id") : NULL, *se = r ? ult_prc_getn(r, "ui_series_id") : NULL;
        if (!nm || !se || !nm->s || strcmp(nm->s, ui)) continue;
        for (u32 k = 0; k < srows->n; k++) {
            const UltParam *s = ult_prc_at(srows, k), *id = s ? ult_prc_getn(s, "ui_series_id") : NULL, *sn = s ? ult_prc_getn(s, "name_id") : NULL;
            if (id && sn && sn->s && id->h == se->h) return sn->s;
        }
    }
    return NULL;
}

// The fighter's face / stock icon from its own game's art (uidl.h ids, the session's art importer): 0 none.
static u32 cross_art(s32 game, s32 kind, s32 costume, bool stock)
{
    if (kind < 0 || costume < 0) return 0;
    switch (game) {
    case MGAME_SSB64: return stock ? 0 : UI_IMG_PORTRAIT((u32)kind);
    case MGAME_MELEE: return stock ? UI_IMG_MELEE_STOCK((u32)kind, (u32)(costume & 7)) : UI_IMG_MELEE_PORTRAIT((u32)kind);
    case MGAME_BRAWL: return stock ? UI_IMG_BRAWL_STOCK((u32)kind, (u32)(costume & 15)) : UI_IMG_BRAWL_FACE((u32)kind, (u32)(costume & 15));
    case MGAME_SM4SH: return stock ? UI_IMG_SM4SH_STOCK((u32)kind, (u32)(costname_icon_costume(game, kind, costume) & 15)) : UI_IMG_SM4SH_ICON((u32)kind, (u32)(costname_icon_costume(game, kind, costume) & 15));
    default: return 0;
    }
}

typedef struct ArtCtx { const HgState *g; s32 game, kind, costume; } ArtCtx;

static bool cross_load(const ArtCtx *c, bool stock, RmImage *out)
{
    const bool rom = gamedata_is_open(MGAME_SSB64);
    u32 id = cross_art(c->game, c->kind, c->costume, stock);
    if (id && ui_art_load(id, rom, out, NULL)) return true;
    id = cross_art(c->game, c->kind, c->costume, false);   // (no stock icon: the face)
    return stock && id && ui_art_load(id, rom, out, NULL);
}

static bool art_decode(void *user, const char *name, RmImage *out)
{
    const ArtCtx *c = user;
    memset(out, 0, sizeof *out);
    char err[128], path[192];
    const bool ult = c->game == MGAME_ULTIMATE;
    const char *ui = ult ? ult_ui_of(c->kind) : NULL;
    bool ok = false;
    if (!strcmp(name, kExtra[X_FACE])) {
        // chara_4: the HUD's portrait (claim ult.hud.portrait)
        ok = ult ? ui && ult_art_load(ui, 4, costname_icon_costume(c->game, c->kind, c->costume) & 7, out, err, sizeof err) : cross_load(c, false, out);
    } else if (!strcmp(name, kExtra[X_STOCK])) {
        ok = ult ? ui && ult_art_load(ui, ULT_ART_STOCK, costname_icon_costume(c->game, c->kind, c->costume) & 7, out, err, sizeof err) : cross_load(c, true, out);
    } else if (!strcmp(name, kExtra[X_SERIES])) {
        const char *se = ult ? series_of(c->g, ui) : NULL;
        for (int k = 0; se && k < 2 && !ok; k++) {
            snprintf(path, sizeof path, "ui/%s/series/series_0/series_0_%s.bntx", k ? "replace_patch" : "replace", se);
            ok = bntx_image(path, out);
        }
    } else if (!strcmp(name, kExtra[X_PCT])) {
        ok = bntx_image(PCT_TEX, out);
    }
    if (ok && !ult && strcmp(name, kExtra[X_FACE]) == 0) fit_square(out, kCrossFace);
    else if (ok && !ult) fit_square(out, out->w > out->h ? out->w : out->h);
    return ok || transparent(out);   // (a missing picture draws nothing, not the model's white texel)
}

// The captured names' index (tools/ult_hudnames.py: the HUD's names as the user's own game draws them, pictures in the
// cache; none there is fine).
static void names_load(HgState *g)
{
    char path[1024];
    if (SDL_getenv("SM_ULT_NO_HUDNAMES")) return;   // (comparison hook: every name in the fallback face, as without a capture)
    if (!sm_cache_path(path, sizeof path, "ultimate/hudnames/index.txt")) return;
    FILE *f = fopen(path, "r");
    if (!f) return;
    char line[256];
    u32 cap = 0;
    while (fgets(line, sizeof line, f)) {
        NameShot n;
        f32 scale, pw, ph, fill;
        s32 w, h;
        if (line[0] == '#' || sscanf(line, "%23s %d %47s %d %d %f %f %f %f %f %f", n.kind, &n.costume, n.file, &w, &h, &scale, &n.ox,
                                     &n.oy, &pw, &ph, &fill) != 11 || scale <= 0.0F || w <= 0 || h <= 0)
            continue;
        n.w = (f32)w / scale, n.h = (f32)h / scale;
        if (g->nnames == cap) {
            cap = cap ? cap * 2 : 128;
            NameShot *nn = realloc(g->names, cap * sizeof *nn);
            if (!nn) break;
            g->names = nn;
        }
        g->names[g->nnames++] = n;
    }
    fclose(f);
}

// The panel's name picture: the costume's own when captured, else the fighter's unless the costume has a name of its own
// (costname.h: then the placeholder font shows that name). Ultimate's fighters only.
static void name_load(const HgState *g, Panel *pn, const HudPlayer *hp)
{
    const UltGame *ug = ult_loader();
    const char *kn = hp->slot_game == MGAME_ULTIMATE && ug && hp->kind >= 0 ? ult_game_kind_name(ug, (u32)hp->kind) : NULL;
    if (!kn || !g->nnames) return;
    const NameShot *pick = NULL;
    for (u32 i = 0; i < g->nnames; i++)
        if (!strcmp(g->names[i].kind, kn) && g->names[i].costume == hp->costume) pick = &g->names[i];
    if (!pick && !costname_label(MGAME_ULTIMATE, hp->kind, hp->costume))
        for (u32 i = 0; i < g->nnames; i++)
            if (!strcmp(g->names[i].kind, kn) && g->names[i].costume < 0) pick = &g->names[i];
    char rel[96], path[1024];
    if (!pick) return;
    snprintf(rel, sizeof rel, "ultimate/hudnames/%s", pick->file);
    if (!sm_cache_path(path, sizeof path, rel)) return;
    int w = 0, h = 0, ch = 0;
    u8 *px = stbi_load(path, &w, &h, &ch, 4);
    if (!px) return;
    const RmImage im = { .w = (u16)w, .h = (u16)h, .rgba = px };
    pn->name_img = mesh_image_upload(&im, true, false);
    stbi_image_free(px);
    pn->name_w = pick->w, pn->name_h = pick->h, pn->name_ox = pick->ox, pn->name_oy = pick->oy;
}

static void panel_free(Panel *p)
{
    lytplay_destroy(p->lp);
    mesh_image_destroy(p->name_img);
    memset(p, 0, sizeof *p);
}

static bool panel_load(HgState *g, Panel *pn, s32 small, const HudPlayer *hp)
{
    panel_free(pn);
    pn->small = small, pn->slot_game = hp->slot_game, pn->kind = hp->kind, pn->costume = hp->costume;
    // The game plays mii_off for a fighter's own chara_4 render, which then shows whole, out of the box where it reaches;
    // mii_on cuts a Mii's (claim ult.hud.portrait-mask). Another game's face is a rectangle: cut to the box as a Mii's.
    const char *ui = hp->slot_game == MGAME_ULTIMATE ? ult_ui_of(hp->kind) : NULL;
    pn->masked = !ui || strncmp(ui, "mii", 3) == 0;
    ArtCtx ctx = { g, hp->slot_game, hp->kind, hp->costume };
    LytExtra ex = { kExtra, X_N, art_decode, &ctx };
    char err[256] = "";
    pn->lp = lytplay_load_mem_ex(g->arc, g->narc, INFO_ARC, kPanelLayout[small], kAnims, A_N, NULL, &ex, err, sizeof err);
    if (!pn->lp) {
        pn->failed = true;
        SDL_Log("hud: Ultimate: %s", err);
        return false;
    }
    const UlLayout *l = lytplay_layout(pn->lp);
    for (u32 i = 0; i < NDIGMAT; i++) pn->mat_digit[i] = ul_find_mat(l, kDigitMats[i]);
    for (u32 i = 0; i < NDIGPANE; i++) pn->pane_digit[i] = ul_find_pane(l, kDigitPanes[i]);
    pn->mat_face = ul_find_mat(l, "set_rep_00");
    pn->mat_series = ul_find_mat(l, "set_rep_01");
    pn->mat_pct = ul_find_mat(l, "set_dmg_p");
    for (int k = 0; k < 5; k++) {
        char nm[32];
        snprintf(nm, sizeof nm, "set_rep_stock_%02d", k);
        pn->mat_stock[k] = ul_find_mat(l, nm);
    }
    pn->pane_alpha = ul_find_pane(l, "set_info_alpha");
    name_load(g, pn, hp);
    return true;
}

static Panel *panel_get(HgState *g, const HudPlayer *hp, s32 small)
{
    if (hp->port < 0 || hp->port >= HG_MAX_PLAYERS) return NULL;
    Panel *pn = &g->pan[hp->port][small];
    if (pn->lp && pn->slot_game == hp->slot_game && pn->kind == hp->kind && pn->costume == hp->costume) return pn;
    if (pn->failed && pn->slot_game == hp->slot_game && pn->kind == hp->kind && pn->costume == hp->costume) return NULL;
    return panel_load(g, pn, small, hp) ? pn : NULL;
}

// the panels' places: info_melee's parts panes under its "player" animation at frame = the number of players
static bool load_places(HgState *g, char *err, size_t errlen)
{
    u32 nl = 0, na = 0;
    const u8 *ly = ul_sarc_find(g->arc, g->narc, "blyt/info_melee.bflyt", &nl);
    const u8 *an = ul_sarc_find(g->arc, g->narc, "anim/info_melee_player.bflan", &na);
    UlLayout l;
    UlAnim a;
    UlState st;
    memset(&l, 0, sizeof l), memset(&a, 0, sizeof a), memset(&st, 0, sizeof st);
    bool ok = ly && an && ul_layout_parse(ly, nl, &l) && ul_anim_parse(an, na, &l, &a) && ul_state_init(&l, &st);
    for (s32 n = 1; ok && n <= 8; n++) {
        ul_state_reset(&l, &st);
        ul_anim_apply(&a, (f32)(n < 2 ? 1 : n), &st);
        for (s32 k = 0; k < n && ok; k++) {
            static const char *const kSmall[8] = { "p1_2", "p2_2", "p3_2", "p4_2", "p5", "p6", "p7", "p8" };
            char big[8];
            snprintf(big, sizeof big, "p%d", (int)k + 1);
            s32 pi = ul_find_pane(&l, n <= 4 ? big : kSmall[k]);
            if (pi < 0) {
                ok = false;
                break;
            }
            g->px[n - 1][k] = st.pane[pi].t[0], g->py[n - 1][k] = st.pane[pi].t[1], g->ps[n - 1][k] = st.pane[pi].s[0];
        }
    }
    if (!ok) snprintf(err, errlen, "%s: info_melee's panel places aren't readable", INFO_ARC);
    ul_state_free(&st);
    ul_anim_free(&a);
    ul_layout_free(&l);
    return ok;
}

static f32 pnum(const UltParam *st, const char *name, f32 def)
{
    const UltParam *p = st ? ult_prc_getn(st, name) : NULL;
    return p ? ult_prc_num(p) : def;
}

static f32 pnum_h(const UltParam *st, u64 hash, f32 def)
{
    const UltParam *p = st ? ult_prc_get(st, hash) : NULL;
    return p ? ult_prc_num(p) : def;
}

static void read_rgb2(const UltParam *e, Rgb2 *o)
{
    static const char *const kMul[3] = { "red_mul", "green_mul", "blue_mul" }, *const kAdd[3] = { "red_add", "green_add", "blue_add" };
    for (int c = 0; c < 3; c++) o->mul[c] = pnum(e, kMul[c], 255.0F), o->add[c] = pnum(e, kAdd[c], 0.0F);
}

// hud_param.prc: the percent's colours and a hit's rumble (claims ult.hud.colour, ult.hud.rumble)
static bool load_params(HgState *g, char *err, size_t errlen)
{
    UltFs *fs = fs_of();
    u32 n = 0;
    u8 *d = fs ? ult_fs_read(fs, HUD_PARAM, &n) : NULL;
    UltPrc prc;
    memset(&prc, 0, sizeof prc);
    if (!d || !ult_prc_parse(d, n, &prc, err, errlen)) {
        free(d);
        if (!err[0]) snprintf(err, errlen, "%s: not in the archive", HUD_PARAM);
        return false;
    }
    free(d);
    const UltParam *base = ult_prc_getn(&prc.root, "hud_damage_base_color_param");
    for (u32 i = 0; base && i < base->n && g->nbase < MAX_KEYS; i++) {
        const UltParam *e = ult_prc_at(base, i);
        g->base_dmg[g->nbase] = pnum(e, "damage", 0.0F);
        read_rgb2(e, &g->base[g->nbase++]);
    }
    static const char *const kSeq[3] = { "hud_damage_rumble_color_param_low", "hud_damage_rumble_color_param_middle",
                                         "hud_damage_rumble_color_param_high" };
    for (int r = 0; r < 3; r++) {
        const UltParam *s = ult_prc_getn(&prc.root, kSeq[r]);
        for (u32 i = 0; s && i < s->n && g->nseq[r] < MAX_SEQ; i++) read_rgb2(ult_prc_at(s, i), &g->seq[r][g->nseq[r]++]);
    }
    const UltParam *rp = ult_prc_getn(&prc.root, "hud_damage_rumble_param");
    g->rank_min = pnum(rp, "middle_rank_damage_min", 3.0F), g->rank_max = pnum(rp, "middle_rank_damage_max", 15.0F);
    g->move_w[0] = pnum(rp, "moving_width_min", 10.0F), g->move_w[1] = pnum(rp, "moving_width_max", 42.0F);
    g->move_h[0] = pnum(rp, "moving_height_min", 10.0F), g->move_h[1] = pnum(rp, "moving_height_max", 42.0F);
    g->ang0 = pnum(rp, "first_base_angle", 0.0F), g->ang_vel = pnum(rp, "angular_velocity", 82.0F);
    g->fade = pnum_h(rp, 0x1cfb1b8923ull, 0.8F);   // (unnamed: read as the shake's fade a frame, claim ult.hud.rumble)
    ult_prc_free(&prc);
    if (!g->nbase) {
        snprintf(err, errlen, "%s: no hud_damage_base_color_param", HUD_PARAM);
        return false;
    }
    return true;
}

static bool load_prc(const char *path, UltPrc *out)
{
    UltFs *fs = fs_of();
    u32 n = 0;
    u8 *d = fs ? ult_fs_read(fs, path, &n) : NULL;
    char err[128];
    bool ok = d && ult_prc_parse(d, n, out, err, sizeof err);
    free(d);
    return ok;
}

static void ult_destroy(HgState *g)
{
    if (!g) return;
    for (s32 i = 0; i < HG_MAX_PLAYERS; i++) panel_free(&g->pan[i][0]), panel_free(&g->pan[i][1]);
    if (g->have_db) ult_prc_free(&g->chara_db), ult_prc_free(&g->series_db);
    ult_steve_gauge_destroy(g->steve);
    ult_meters_destroy(g->meters);
    free(g->names);
    if (g->tag) lytplay_destroy(g->tag);
    free(g->arc);
    free(g);
}

static HgState *ult_create(char *err, size_t errlen)
{
    if (!gamedata_is_open(MGAME_ULTIMATE) || !fs_of()) {
        snprintf(err, errlen, "Ultimate's data is not open");
        return NULL;
    }
    HgState *g = calloc(1, sizeof *g);
    if (!g) return NULL;
    g->arc = ult_fs_read(fs_of(), INFO_ARC, &g->narc);
    if (!g->arc) {
        snprintf(err, errlen, "%s: not in the archive", INFO_ARC);
        ult_destroy(g);
        return NULL;
    }
    if (!load_places(g, err, errlen) || !load_params(g, err, errlen)) {
        ult_destroy(g);
        return NULL;
    }
    g->have_db = load_prc("ui/param/database/ui_chara_db.prc", &g->chara_db);
    if (g->have_db && !load_prc("ui/param/database/ui_series_db.prc", &g->series_db)) {
        ult_prc_free(&g->chara_db);
        g->have_db = false;
    }
    names_load(g);
    SDL_Log("hud: Ultimate: info_melee panels (%s), %u colour keys, rumble %u / %u / %u frames%s, %u captured names", INFO_ARC, g->nbase,
            g->nseq[0], g->nseq[1], g->nseq[2], g->have_db ? "" : ", no series emblems (ui_chara_db / ui_series_db unreadable)", g->nnames);
    return g;
}

// ---- drawing ----

// the percent's colour by damage: hud_damage_base_color_param's keys, linear between them
static Rgb2 base_colour(const HgState *g, f32 pct)
{
    if (pct <= g->base_dmg[0]) return g->base[0];
    for (u32 i = 1; i < g->nbase; i++)
        if (pct < g->base_dmg[i]) {
            const f32 k = (pct - g->base_dmg[i - 1]) / (g->base_dmg[i] - g->base_dmg[i - 1]);
            Rgb2 o;
            for (int c = 0; c < 3; c++) {
                o.mul[c] = g->base[i - 1].mul[c] + (g->base[i].mul[c] - g->base[i - 1].mul[c]) * k;
                o.add[c] = g->base[i - 1].add[c] + (g->base[i].add[c] - g->base[i - 1].add[c]) * k;
            }
            return o;
        }
    return g->base[g->nbase - 1];
}

static s32 rank_of(const HgState *g, f32 d) { return d < g->rank_min ? 0 : d <= g->rank_max ? 1 : 2; }

typedef struct Edit {
    const Panel *pn;
    const UlAnim *extra;
    Rgb2 col;
    f32 dx, dy;
    bool out;
} Edit;

static void set_pattern(UlState *s, s32 mat, s32 tex, const UlAnim *extra)
{
    if (mat < 0 || !extra) return;
    s->mat[mat].pattern[0] = tex;
    s->mat[mat].pattern_of[0] = extra;
}

static void edit_panel(void *user, const UlLayout *l, UlState *s)
{
    (void)l;
    const Edit *e = user;
    const Panel *pn = e->pn;
    for (u32 i = 0; i < NDIGMAT; i++) {
        const s32 m = pn->mat_digit[i];
        if (m < 0) continue;
        for (int c = 0; c < 3; c++) s->mat[m].white[c] = e->col.mul[c], s->mat[m].black[c] = e->col.add[c];
    }
    for (u32 i = 0; i < NDIGPANE; i++) {
        const s32 p = pn->pane_digit[i];
        if (p < 0) continue;
        s->pane[p].t[0] += e->dx, s->pane[p].t[1] += e->dy;
        if (e->out) s->pane[p].alpha = 0.0F;
    }
    if (e->out && pn->pane_alpha >= 0) s->pane[pn->pane_alpha].alpha *= 0.45F;
    set_pattern(s, pn->mat_face, X_FACE, e->extra);
    set_pattern(s, pn->mat_series, X_SERIES, e->extra);
    set_pattern(s, pn->mat_pct, X_PCT, e->extra);
    for (int k = 0; k < 5; k++) set_pattern(s, pn->mat_stock[k], X_STOCK, e->extra);
}

// The layout's screen fitted into the viewport (the whole of it visible at any aspect), standing on its bottom edge:
// `s` pixels a layout pixel, the layout's centre at (cx, cy) from the bottom-left.
static void fit(s32 w, s32 h, f32 *s, f32 *cx, f32 *cy)
{
    const f32 sw = (f32)w / kLw, sh = (f32)h / kLh;
    *s = sw < sh ? sw : sh;
    *cx = 0.5F * (f32)w, *cy = 0.5F * kLh * *s;
}

static void react_update(HgState *g, const HudPlayer *p, u32 t)
{
    React *r = &g->re[p->port];
    if (!r->seen || t < r->last_t) {   // (first sight, or a rewind / rollback: no reaction carried over)
        r->seen = true, r->hit = false, r->prev = p->percent, r->last_t = t;
        return;
    }
    if (p->percent > r->prev + 0.05F && !p->out) r->hit = true, r->hit_t = t, r->hit_d = p->percent - r->prev;
    r->prev = p->percent, r->last_t = t;
}

// The captured name on its pane (set_txt_00), placed as the game drew it; dimmed with the panel when the player is out.
static void name_draw(const Panel *pn, const LytPlace *pl, bool out, s32 x, s32 y, s32 vw, s32 vh)
{
    const UlLayout *l = pn->name_img ? lytplay_layout(pn->lp) : NULL;
    const s32 ti = l ? ul_find_pane(l, "set_txt_00") : -1;
    if (ti < 0 || vw <= 0 || vh <= 0) return;
    const UlPane *tp = &l->pane[ti];
    // viewport pixels from the bottom-left: the pane's centre, the picture's left / right and top / bottom edges
    const f32 cx = pl->cx + tp->t[0] * pl->scale, cy = pl->cy + tp->t[1] * pl->scale;
    const f32 x0 = cx + pn->name_ox * pl->scale, x1 = x0 + pn->name_w * pl->scale;
    const f32 y0 = cy - pn->name_oy * pl->scale, y1 = y0 - pn->name_h * pl->scale;
    const f32 clip[4] = { x0 / (f32)vw * 2.0F - 1.0F, y0 / (f32)vh * 2.0F - 1.0F, x1 / (f32)vw * 2.0F - 1.0F, y1 / (f32)vh * 2.0F - 1.0F };
    static const f32 uv[4] = { 0, 0, 1, 1 };
    const f32 k = out ? 115.0F / 255.0F : 1.0F, tint[4] = { k, k, k, hudgame_opacity() };
    s32 old[4];
    mesh_viewport_get(old);
    mesh_viewport(x, y, vw, vh, false);
    mesh_image_draw(pn->name_img, clip, uv, tint);
    mesh_viewport(old[0], old[1], old[2], old[3], false);
}

// The panel's fighter: the active body's kind where it is one of the slot's own Ultimate fighters (a Pokemon Trainer's Pokemon after a
// Pokemon Change, Mythra after Pyra's swap): the game's HUD turns its portrait, name and stock icons to the fighter in play (claim
// ult.hud.form-face). The slot's kind otherwise (a fighter of another game, a hybrid's donor).
static const HudPlayer *shown_body(const World *w, const HudPlayer *hp, HudPlayer *tmp)
{
    if (hp->slot_game != MGAME_ULTIMATE || hp->game != SM_GAME_ULTIMATE || !hp->e) return hp;
    const CharData *cd = entity_char(w, hp->e);
    if (!cd || cd->kind < 0 || cd->kind >= ULT_NKINDS || cd->kind == hp->kind) return hp;
    *tmp = *hp;
    tmp->kind = cd->kind;
    return tmp;
}

// A player's place in the layout: the layout's player count (`n`, past four the small panels) and the offset and scale of
// its panel (`per_unit`: a layout unit as a fraction of the viewport's width). A mixed row (hudgame.h) is the four-player layout, the panel between two of its places.
typedef struct Lay { s32 n; bool small; f32 px, py, ps; } Lay;
static Lay lay_of(const HgState *g, const HudPlayer *hp, s32 np, s32 i, f32 per_unit)
{
    Lay l;
    if (hp->mpos >= 0.0F) {
        const s32 a = (s32)hp->mpos, b = a < 3 ? a + 1 : 3;
        const f32 fr = hp->mpos - (f32)a;
        l.n = 4, l.small = false;
        l.px = g->px[3][a] + (g->px[3][b] - g->px[3][a]) * fr + hg_row_shift(hp->mpos, (g->px[3][1] - g->px[3][0]) * per_unit) / per_unit, l.py = g->py[3][a] + (g->py[3][b] - g->py[3][a]) * fr, l.ps = g->ps[3][a];
    } else {
        l.n = np > 8 ? 8 : np, l.small = l.n > 4;
        l.px = g->px[l.n - 1][i], l.py = g->py[l.n - 1][i], l.ps = g->ps[l.n - 1][i];
    }
    return l;
}

static void ult_present(HgState *g, const World *w, const HudPlayer *p, s32 np, u32 t, s32 x, s32 y, s32 vw, s32 vh)
{
    if (!g || np <= 0) return;
    f32 s, cx, cy;
    fit(vw, vh, &s, &cx, &cy);
    const s32 n = np > 8 ? 8 : np;
    for (s32 i = 0; i < n; i++) {
        HudPlayer sh;
        const HudPlayer *hp = shown_body(w, &p[i], &sh);
        if (hp->port < 0 || hp->port >= HG_MAX_PLAYERS) continue;
        react_update(g, hp, t);
        const Lay ly = lay_of(g, hp, np, i, s / (f32)vw);
        Panel *pn = panel_get(g, hp, ly.small);
        if (!pn) continue;
        const React *r = &g->re[hp->port];
        // the percent: digits truncated to tenths, as the game shows it
        f32 pct = hp->percent < 0.0F ? 0.0F : hp->percent > 999.9F ? 999.9F : hp->percent;
        const s32 tenths = (s32)(pct * 10.0F + 0.001F), whole = tenths / 10;
        const s32 ndig = whole >= 100 ? 3 : whole >= 10 ? 2 : 1;
        LytFrame f[20];
        u32 nf = 0;
        f[nf++] = (LytFrame){ A_DIG, (f32)(ndig - 1) };
        f[nf++] = (LytFrame){ A_NUM1, (f32)(whole % 10) };
        f[nf++] = (LytFrame){ A_NUM2, (f32)(whole / 10 % 10) };
        f[nf++] = (LytFrame){ A_NUM3, (f32)(whole / 100 % 10) };
        f[nf++] = (LytFrame){ A_NUMDEC, (f32)(tenths % 10) };
        f[nf++] = (LytFrame){ A_DEC, 1.0F };
        f[nf++] = (LytFrame){ A_DMGP, 0.0F };
        f[nf++] = (LytFrame){ A_FACEBG, hp->cpu || hp->out ? 8.0F : (f32)(hp->port & 7) };
        f[nf++] = (LytFrame){ A_FACEBG_ANIM, (f32)(t % 360u) };
        f[nf++] = (LytFrame){ A_STOCK, (f32)(hp->stocks < 0 ? 0 : hp->stocks > 6 ? 6 : hp->stocks) };
        f[nf++] = (LytFrame){ pn->masked ? A_MII_ON : A_MII_OFF, 0.0F };
        const s32 go = hp->out ? -1 : ult_meters_go(&g->meters, w, hp->e, hp->port, t);
        if (go >= 0) {
            f[nf++] = (LytFrame){ A_DOLLY, 1.0F };
            f[nf++] = (LytFrame){ A_DOLLY_ANIM, (f32)go };
        }
        Edit e = { pn, lytplay_extra(pn->lp), base_colour(g, pct), 0.0F, 0.0F, hp->out };
        if (r->hit && !hp->out) {
            const u32 fr = t - r->hit_t;
            const s32 rank = rank_of(g, r->hit_d);
            if (fr <= 12u)   // the digits' bounce, all of them at once
                for (s32 d = 0; d < 5; d++) f[nf++] = (LytFrame){ (u32)(A_RESTORE + d * 3 + rank), (f32)fr };
            if (fr < g->nseq[rank]) {
                e.col = g->seq[rank][fr];
                f32 k = (r->hit_d - g->rank_min) / (g->rank_max - g->rank_min);
                k = k < 0.0F ? 0.0F : k > 1.0F ? 1.0F : k;
                const f32 fade = powf(g->fade, (f32)fr), a = (g->ang0 + g->ang_vel * (f32)fr) * (3.14159265F / 180.0F);
                e.dx = (g->move_w[0] + (g->move_w[1] - g->move_w[0]) * k) * fade * cosf(a);
                e.dy = (g->move_h[0] + (g->move_h[1] - g->move_h[0]) * k) * fade * sinf(a);
            }
        }
        const f32 ps = ly.ps;
        const LytPlace pl = { cx + ly.px * s, cy + ly.py * s, s * ps };
        hudgame_player(hp->port);   // (its fade under the fighters, with the pause camera's: lytplay's opacity, hudgame_opacity)
        lytplay_draw_place(pn->lp, -1, f, nf, edit_panel, &e, &pl, x, y, vw, vh);
        f32 bb[4];
        if (lytplay_last_bounds(pn->lp, bb)) hudgame_note_px(hp->port, bb[0] + (f32)x, bb[1] + (f32)y, bb[2] + (f32)x, bb[3] + (f32)y, x, y, vw, vh);
        name_draw(pn, &pl, hp->out, x, y, vw, vh);   // (the name pane comes before the meters' parts panes: Hero's window covers it)
        ult_steve_gauge_draw(&g->steve, g->arc, g->narc, w, hp->e, hp->port, hp->out, lytplay_layout(pn->lp), &pl, t, x, y, vw, vh);
        ult_meters_draw(&g->meters, g->arc, g->narc, w, hp->e, hp->port, hp->costume, hp->out, lytplay_layout(pn->lp), &pl, t, x, y, vw, vh);
    }
    hudgame_player(-1);
}

// The name and the stock count (the layout's text panes, in the HUD's own text), over the panels drawn by ult_present.
// A name without a captured picture (none captured, a Mii, a costume's own name, a fighter from another game, a hybrid) is set
// in the shell's body face like the game's: the capitals 15 of the pane's 24 layout pixels tall, #DDDDDD, centred, squeezed
// to the pane's width (the captures: names up to the pane's width, fill 1.0, keep their height; claim ult.hud.name-fit).
// Past kNameMinSqueeze the height gives too (ui_text_fit).
static const f32 kNameCap = 15.0F / 24.0F, kNameMinSqueeze = 0.6F;
static const u32 kNameGrey = 221;
static bool ult_hud(HgState *g, const World *w, const HudPlayer *p, s32 np, u32 t, const HudView *v, Models *m, UiDrawList *dl)
{
    (void)w, (void)t, (void)m;
    if (!g || np <= 0) return false;
    const s32 n = np > 8 ? 8 : np;
    // the UI space's units a layout pixel (fit()'s scale over the UI's pixels), standing on the visible bottom
    const f32 uw = v->ui_x1 - v->ui_x0, uh = v->ui_y1 - v->ui_y0;
    const f32 k = uw / kLw < uh / kLh ? uw / kLw : uh / kLh, ucx = 0.5F * (v->ui_x0 + v->ui_x1);
    bool all = true;
    for (s32 i = 0; i < n; i++) {
        const HudPlayer *hp = &p[i];
        if (hp->port < 0 || hp->port >= HG_MAX_PLAYERS) continue;
        const Lay ly = lay_of(g, hp, np, i, k / uw);
        const Panel *pn = &g->pan[hp->port][ly.small];
        if (!pn->lp) {   // (not loaded: the placeholder panels instead)
            all = false;
            continue;
        }
        const UlLayout *l = lytplay_layout(pn->lp);
        const f32 ps = ly.ps, ox = ly.px, oy = ly.py;
        const u8 dim = hp->out ? 115 : 255;
        const s32 from = dl->count;
        s32 ti = ul_find_pane(l, "set_txt_00");
        if (ti >= 0 && hp->name && !pn->name_img) {   // (a captured name: ult_present drew it)   // the fighter's name, centred on the plate
            char name[48];
            u32 j = 0;
            for (; hp->name[j] && j + 1 < sizeof name; j++) name[j] = (char)(hp->name[j] >= 'a' && hp->name[j] <= 'z' ? hp->name[j] - 32 : hp->name[j]);
            name[j] = 0;
            // the shell's body face (UI_FACE_TEXT) at the game's cap height, centred on the pane and squeezed to its width
            // as the game squeezes a long name (claim ult.hud.name-fit)
            const UlPane *tp = &l->pane[ti];
            const f32 h0 = tp->size[1] * kNameCap * ps * k, room = tp->size[0] * ps * k;
            f32 sx, th;
            ui_text_fit(ui_text_w_face(UI_FACE_TEXT, name, h0), h0, room, kNameMinSqueeze, &sx, &th);
            const f32 tw = ui_text_w_face(UI_FACE_TEXT, name, th) * sx;
            const f32 tx = ucx + (ox + tp->t[0] * ps) * k, ty = v->ui_y1 - (0.5F * kLh + oy + tp->t[1] * ps) * k;
            const u8 grey = (u8)((u32)dim * kNameGrey / 255u);
            uidl_text_face_sx(dl, UI_FACE_TEXT, tx - 0.5F * tw, ty - 0.5F * th, th, ui_rgba(grey, grey, grey, 255), name, sx);
        }
        s32 si = ul_find_pane(l, "set_txt_stock_00");
        if (si >= 0 && hp->stocks > 5 && !hp->out) {   // past five: one icon, "x" and the count
            char buf[16];
            snprintf(buf, sizeof buf, "%d", (int)hp->stocks);
            const UlPane *tp = &l->pane[si];
            const f32 th = 24.0F * ps * k;
            const f32 tx = ucx + (ox + tp->t[0] * ps) * k, ty = v->ui_y1 - (0.5F * kLh + oy + tp->t[1] * ps) * k;
            // in the shell's body face as the names without a capture (the game's Rodin isn't read: claim ult.hud.font), not the stroke font
            uidl_text_face(dl, UI_FACE_TEXT, tx, ty - 0.5F * th, th, ui_rgba(255, 255, 255, 255), buf);
        }
        hudgame_note_dl(hp->port, dl, from);
    }
    return all;
}

// ---- the player's tag over the head (hudgame.h hudgame_tag; claim ult.hud.tag) ----
// ui/layout/info/info_playercursor/info_playercursor/layout.arc: the layout info_playercursor holds a part per player
// (set_cursor_p1..p8, placed by the game's code at the fighter's head), each the layout info_melee_lct_cursor_player: the
// arrow (pane cursor, 32 x 16 layout pixels, its tip on the part's origin) and above it the text pane set_txt_num (bottom
// centred on the origin, the glyph cell 45 x 80 at 1080 lines, font FOT-RodinNTLGPro-B64) that the game fills with "P1".."P8"
// or "CPU". Its animation "cursor" colours both by frame (the arrow's and the text's material white): 0..7 the ports' colours,
// 8 a CPU's grey, 9..12 the teams' red, blue, green and yellow (no team battles here), 13.. the named / amiibo variants (not
// used). The layout has one part per player, so a player's other bodies (Nana) get none. The name pane (set_txt_name), the amiibo FP and level-up pieces are not drawn. The text is set in the app's face
// (lyttext.h: the game's font isn't read, claim ult.hud.font), heavier and with a thinner, tinted edge than the meters' (below).
#define TAG_ARC "ui/layout/info/info_playercursor/info_playercursor/layout.arc"
static const char *const kTagAnims[] = { "cursor" };
#define TAG_CPU_FRAME 8.0F
// The arrow's tip over the top of the fighter's body (its highest hurtbox), in proportion to it: 1.176 times the top. The Eden frame of
// appeal_s_mario (tick 300, both on Dream Land's side platforms, 92 apart: 14.6 pixels a unit) puts Mario's tip 17.9 over his feet
// and Fox's 18.6; gfx_tag_heights (tick 400, its frame unprojected on the plane z 0 through its camera) Bowser's 27.6, Donkey Kong's
// 24.0, Fox's 19.5, Kirby's 11.5. The top times 1.176 fits all five within 0.5 (a fixed 3.0 over it put Bowser's 1.5 low and Kirby's
// 1.3 high; claim ult.hud.tag-height).
#define TAG_OVER 0.0F
#define TAG_MUL 1.176F
// The text's look (PT1231b, the playtest of 2026-12-31, bayonetta 2: "the stroke is slightly thicker than it should be; pick a bolder font"), against
// Eden's frame of appeal_s_mario (tick 300, 1080 lines): the capitals 36 pixels tall (0.45 of the 80-pixel cell), the stems 10 (0.28 of the cap
// height: Rodin B is heavier than any face of ours, so Exo 2 Bold grown by 0.017 of the cell), the edge 3 to 3.5 (0.045 of the cell; it was
// 0.06, 4.8 pixels, black) and of the tag's own hue: P1's (254, 49, 49) edged (91, 0, 0), the CPU's (173, 173, 173) edged (53, 49, 49), near
// a third of the text's colour (shade 0.32). The meters keep their face and black edge (hudgame_ult_meters.c).
static const f32 kTagCap = 0.45F, kTagEdge = 0.045F, kTagBold = 0.017F, kTagShade = 0.32F;

static bool tag_load(HgState *g)
{
    if (g->tag || g->tag_failed) return g->tag != NULL;
    u32 n = 0;
    u8 *d = fs_of() ? ult_fs_read(fs_of(), TAG_ARC, &n) : NULL;
    char err[256] = "";
    if (d) g->tag = lytplay_load_mem(d, n, TAG_ARC, "info_melee_lct_cursor_player", kTagAnims, 1, NULL, err, sizeof err);
    free(d);
    if (g->tag) {
        const UlLayout *l = lytplay_layout(g->tag);
        g->tag_root = ul_find_pane(l, "cursor_onoff");
        g->tag_txt = ul_find_pane(l, "set_txt_num");
        if (g->tag_root < 0 || g->tag_txt < 0 || l->pane[g->tag_txt].ext < 0) {
            snprintf(err, sizeof err, "no cursor_onoff / set_txt_num");
            lytplay_destroy(g->tag);
            g->tag = NULL;
        }
    }
    if (!g->tag) {
        g->tag_failed = true;
        SDL_Log("hud: Ultimate: no player tags (%s: %s); the placeholder tags instead", TAG_ARC, err[0] ? err : "not in the archive");
    }
    return g->tag != NULL;
}

// a material channel (linear, as ui2d mixes it) encoded for lyttext's straight sRGB (hudgame_ult_meters.c enc)
static f32 tag_enc(f32 v)
{
    const f32 c = v <= 0.0F ? 0.0F : v >= 255.0F ? 1.0F : v / 255.0F;
    return c <= 0.0031308F ? 12.92F * c : 1.055F * powf(c, 1.0F / 2.4F) - 0.055F;
}

typedef struct TagText { s32 pane; const char *str; } TagText;

static void tag_text(void *user, const UlLayout *l, const UlState *st, s32 pi, f32 x, f32 y, f32 sx, f32 sy, f32 a, s32 gw, s32 gh)
{
    const TagText *tt = user;
    const UlPane *pn = &l->pane[pi];
    if (pi != tt->pane || pn->ext < 0) return;
    const UlText *tx = &l->text[pn->ext];
    f32 col[4] = { 255.0F, 255.0F, 255.0F, 255.0F };
    if (tx->mat >= 0)
        for (int c = 0; c < 4; c++) col[c] = st->mat[tx->mat].white[c];
    a *= col[3] / 255.0F * (f32)tx->top[3] / 255.0F;
    if (a <= 0.004F) return;
    if (a > 1.0F) a = 1.0F;
    // the anchor: the box (the pane's size, placed by its origin from the translate point) at the text's place in it
    const f32 w = st->pane[pi].size[0], h = st->pane[pi].size[1];
    const u32 ox = pn->origin & 3, oy = (pn->origin >> 2) & 3, tpx = tx->pos & 3, tpy = (tx->pos >> 2) & 3;
    const f32 x0 = ox == 1 ? 0.0F : ox == 2 ? -w : -0.5F * w, y1 = oy == 1 ? 0.0F : oy == 2 ? h : 0.5F * h;   // (left, top; y up)
    const f32 ax = x + (tpx == 1 ? x0 : tpx == 2 ? x0 + w : x0 + 0.5F * w) * sx;
    const f32 ay = y + (tpy == 1 ? y1 : tpy == 2 ? y1 - h : y1 - 0.5F * h) * sy;
    const f32 line = tx->font[1] * sy;
    const f32 tc[4] = { tag_enc(col[0] * tx->top[0] / 255.0F), tag_enc(col[1] * tx->top[1] / 255.0F), tag_enc(col[2] * tx->top[2] / 255.0F), a };
    const f32 bold = kTagBold * line;
    const LytStyle ls = { LYT_FACE_BOLD, bold, kTagShade };
    lyttext_draw_style(tt->str, ax, ay, kTagCap * line - 2.0F * bold, line, kTagEdge * line, &ls, tx->pos, tc, gw, gh);
}

// Drawn at once through the mesh pass (hud_build runs on the render thread between the 3D HUD and the 2D list's draw), like the
// panels' 3D parts: under the HUD's 2D parts, over the match.
static bool ult_tag(HgState *g, const FSession *s, const HudView *v, const Entity *e, s32 port, bool cpu, f32 x, f32 y, UiDrawList *dl)
{
    (void)dl;
    if (!g || !v || !tag_load(g) || port < 0) return false;
    // one part per player (set_cursor_p1..p8): a player's other bodies (Nana) wear none
    if (s && !fsession_player_entity(&s->sim.world, e)) return true;
    const f32 uw = v->ui_x1 - v->ui_x0, uh = v->ui_y1 - v->ui_y0;
    if (uw <= 0.0F || uh <= 0.0F || !v->fb_w || !v->fb_h) return false;
    const s32 vw = (s32)v->fb_w, vh = (s32)v->fb_h;
    f32 sc, cx, cy;
    fit(vw, vh, &sc, &cx, &cy);
    (void)cx, (void)cy;
    // the arrow's tip at TAG_MUL times the body's top (the head's), not hud.c's point (claim ult.hud.tag-height)
    if (s && e) {
        const Vec2 hp = hudgame_head_point_mul(&s->sim.world, v, e, TAG_OVER, TAG_MUL);
        x = hp.x, y = hp.y;
    }
    // the head point in viewport pixels from the bottom-left: the arrow's tip there
    const LytPlace pl = { (x - v->ui_x0) / uw * (f32)vw, (v->ui_y1 - y) / uh * (f32)vh, sc };
    char str[8];
    if (cpu) snprintf(str, sizeof str, "CPU");
    else snprintf(str, sizeof str, "P%d", (int)(port + 1));
    const LytFrame f = { 0, cpu ? TAG_CPU_FRAME : (f32)(port & 7) };
    TagText tt = { g->tag_txt, str };
    lytplay_draw_place_text(g->tag, g->tag_root, &f, 1, NULL, NULL, tag_text, &tt, &pl, 0, 0, vw, vh);
    return true;
}

const HgDesc kHudGameUlt = { SM_GAME_ULTIMATE, ult_create, ult_destroy, ult_present, ult_hud, ult_tag };
