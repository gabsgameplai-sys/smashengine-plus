// hudgame_ult_meters.c — the fighters' meters on their Ultimate damage panels (hudgame_ult.c), each the game's own layout in the
// panel's parts pane of that name, played by the layout player at frames read off the fighter's work variables.
//
// What the game's files hold (ui/layout/info/info_melee/info_melee/layout.arc, the same archive as the panels; claim ult.hud.meters):
//   the panels info_melee_lct_player_00 / _01 have parts panes under set_info_alpha, each shown by the panel's animation of its
//   name at frame 1 (the steady value 0 hides it): "ko" (layout info_melee_lct_ko), "limit" (_limit), "jack"
//   (p2_info_melee_lct_jack), "ink" (_ink), "magic" (_magic), "monad" (_monad), "demon" (p12_..._demon_00 / _01), "pickel"
//   (hudgame_ult_steve.c), "trail", "set_parts_villager", and under set_info_alpha_front "brave" (p4_info_melee_lct_brave). The
//   panel's own group "charge" (a rainbow bar under the name) is the Final Smash meter, not a fighter's.
//   - ko: ko_guage (frames 0 .. 100: the gauge's picture steps every 10, gauge_01 .. _10, from the base at 0 .. 9; at 100 it
//     hides for set_ko_max_01), ko_guage_max (15 frames looped: set_ko_max_00 / _01 blink in turn). The two max pictures are
//     the game's run-time ones, ui/replace/localize/localize_info_melee_lct_ko_max_00 / _01.bntx.
//   - limit: limit_guage (the bar's x scale 0 .. 1 over frames 0 .. 99; at 100 guage_max shows), limit_guage_max (8 frames
//     looped: guage_max's colours). Its plate set_bg is localize_info_melee_lct_limit_localize_bg_00.bntx ("LIMIT").
//   - jack: jack_guage / jack_guage_damage (the stripe's u offset over frames 0 .. 100), jack_bg (the window's colour: 0 red,
//     1 blue, 2 gold), jack_guage_color (0 / 1), jack_burst (8 frames: the window bursts and shakes) / jack_burst_off.
//   - ink: ink_guage (the column's y scale 0 .. 1 over 0 .. 99), ink_guage_max (180 looped: the full tank's shimmer), ink_bg
//     (frames 0 .. 7: the tank's colours), ink_sub_csr (the cursor's height 0 .. 100), ink_csr (frame 1 hides the cursor),
//     ink_all (frame 1 swaps the tank for the empty tank's picture), ink_empty (40 looped: the empty picture bobbing).
//   - magic: magic_icon (frames 0 .. 4: the Levin Sword, Thunder, Arcfire, Elwind, Nosferatu), magic_sword / _thunder /
//     _fire / _wind / _rizaia (the bar's width 0 .. 100 in 20 steps, frames 0 .. 20, in the weapon's colour), magic_charge (the
//     same in grey), magic_max_flash (10 frames: a star over the icon).
//   - monad: gauge_all_on / _off (the time bar shown / hidden), guage_00 .. _04 (the bar's width 0 .. 85 over frames 0 .. 100
//     in the art's colour: Jump, Speed, Shield, Buster, Smash), guage_empty (grey), mode_all_in (10 frames: the art's mark
//     grows in), mode_select_00 .. _04 (30 looped: the mark in the art's colour). The mark set_pic_mode_now is the game's
//     run-time picture ui/replace/localize/localize_info_melee_lct_monad_<jump|speed|shield|buster|smash>.bntx.
//   - brave: the group null_gauge holds Hero's MP: guage_00 / _01 (two bars' widths 1 .. 159 over frames 0 .. 100), window
//     panes for the gauge's back and frame and text panes for "MP" and the number; the rest is his command window.
// What the game's frames show (the Eden captures under the sidebyside cache: sp_littlemac_air 90, sp_cloud_hit 339,
//   sp_jack_tether 462, sp_inkling_ink_empty 1000): the KO meter's empty arrows over the portrait, the LIMIT plate with its
//   empty bar at the portrait's top-left, the Rebellion window (red) at its top-right, the ink tank at its left.
// Our reading (tier 4, the code that drives the layouts is not read): the frame is the meter's value in the animation's own
// range (the KO Meter and Limit 0 .. 100, the Rebellion Gauge 0 .. 100, ink and MP the fraction of the most); Joker's window
// and gauge take colour 1 while Arsene is out and jack_burst plays when he comes; the ink colour is the costume's (frame =
// costume & 7) and the cursor marks the Splat Bomb's cost (param_private sub_ink_special_lw); Robin's panel shows the weapon
// last used (INT_HUD_MAGIC_KIND, else INT_LAST_USED_MAGIC_KIND, else Thunder), its uses as a fraction of 20 steps, the
// revival's progress in grey when none are left, and the star when they come back; Shulk's mark and bar show while an art
// is active (the time left of its active_time); Hero's two bars are SP / MAX_SP.
// Text and window panes (ult_layout.c's txt1 / wnd1, drawn in pane order by lytplay_draw_place_text, the glyphs by lyttext.c in our
// font, not the game's Rodin: divergence ult.hud.meter-font): Hero's MP number, its "MP", the cost window, and the command menu
// (four rows of p4_info_melee_lct_brave_txt at the set_parts_cmd_0N places, his window state and cursor from ult_brave.c, all a
// frame late as the game shows them; claim ult.hud.brave-menu); Sora's spell list (p13_info_melee_lct_trail: the roll down to
// the next spell and the list's close, from INT_MAGIC_KIND; claim ult.hud.trail-list); Terry's GO! (the panel's own dolly /
// dolly_anim, ult_meters_go; claim ult.hud.dolly-go).
// Not drawn: Kazuya's Rage (the demon layouts' flash around a text; not done here), Shulk's cool-down (the sim keeps no
// unavailable time), the bars' "up / down / lose" transitions, Villager's pocket, the meters of a Kirby who copied one of these
// fighters. Banjo's Golden Feathers are not a panel meter: the game shows them over his head as an effect (BUDDY_SPECIAL_S_COUNT,
// divergence ult.vfx.buddy-feathers).
// $SM_HUD_METER_FILL=F (0 .. 1) draws every meter at that fraction instead of the sim's value (checking the layouts: empty, mid,
// full); presentation only, the World is not touched.
//
// Presentation only (render thread, the mesh pass up): reads the World, never writes it.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL_log.h>
#include <SDL3/SDL_stdinc.h>

#include "hudgame.h"
#include "hudgame_ult_meters.h"
#include "lytplay.h"
#include "lyttext.h"
#include "ult_fighter.h"
#include "ult_fs.h"
#include "ult_game.h"
#include "ult_tex.h"
#include "ult_work.h"
#include "ult_article.h"

#define LOC "ui/replace/localize/"

enum { M_KO, M_LIMIT, M_JACK, M_INK, M_MAGIC, M_MONAD, M_BRAVE, M_TRAIL, M_BRAVE_TXT, M_N };

#define MAXANIM 32
#define MAXEXTRA 6
typedef struct Def {
    const char *fighter, *part, *layout;
    const char *root;   // the subtree drawn (NULL: the whole layout)
    const char *anims[MAXANIM];
    const char *mats[MAXEXTRA];     // materials that take an extra picture (the pattern chosen per draw)
    const char *extras[MAXEXTRA];   // the pictures: ui/replace/localize/<name>.bntx (the names fit lytplay's 64-byte texture names)
} Def;

// the animations' indices in each Def's list
enum { KO_GAUGE, KO_MAX };
enum { LI_GAUGE, LI_MAX };
enum { JA_BG, JA_GAUGE, JA_COLOR, JA_DAMAGE, JA_BURST, JA_BURST_OFF };
enum { IN_ALL, IN_BG, IN_CSR, IN_EMPTY, IN_GAUGE, IN_MAX, IN_SUB_CSR };
enum { MG_ICON, MG_SWORD, MG_THUNDER, MG_FIRE, MG_WIND, MG_RIZAIA, MG_CHARGE, MG_FLASH };
enum { MO_ON, MO_GAUGE0, MO_EMPTY = MO_GAUGE0 + 5, MO_IN, MO_SELECT0 };
enum {
    BR_GAUGE0, BR_GAUGE1, BR_DECIDE, BR_HIDE_ARROW, BR_SHOW_ARROW, BR_LOOP_ARROW, BR_STOP_ARROW, BR_SELECT0,
    BR_SHOW_COST = BR_SELECT0 + 4, BR_HIDE_COST, BR_WND_HIDE, BR_WND_HOLD0, BR_WND_SELECT = BR_WND_HOLD0 + 4, BR_COL_DEFAULT,
    BR_COL_GRAY, BR_WND_SIZE0, BR_WND_SIZE1,
};
enum { BT_DISABLE, BT_ENABLE, BT_SIZE0, BT_SIZE1 };
// Sora's list: the type animations per slot (1: the next spell, 2: the one shown, 3: the one gone by) and colour (b blue, f
// yellow, s red), then the list's moves
enum { TR_TYPE = 0, TR_KEY = 9, TR_DOWN, TR_CLOSE };

static const Def kDefs[M_N] = {
    [M_KO] = { "littlemac", "ko", "info_melee_lct_ko", NULL, { "ko_guage", "ko_guage_max" }, { "set_ko_max_00", "set_ko_max_01" },
               { "localize_info_melee_lct_ko_max_00", "localize_info_melee_lct_ko_max_01" } },
    [M_LIMIT] = { "cloud", "limit", "info_melee_lct_limit", NULL, { "limit_guage", "limit_guage_max" }, { "set_bg" },
                  { "localize_info_melee_lct_limit_localize_bg_00" } },
    [M_JACK] = { "jack", "jack", "p2_info_melee_lct_jack", NULL,
                 { "jack_bg", "jack_guage", "jack_guage_color", "jack_guage_damage", "jack_burst", "jack_burst_off" }, { NULL }, { NULL } },
    [M_INK] = { "inkling", "ink", "info_melee_lct_ink", NULL,
                { "ink_all", "ink_bg", "ink_csr", "ink_empty", "ink_guage", "ink_guage_max", "ink_sub_csr" }, { NULL }, { NULL } },
    [M_MAGIC] = { "reflet", "magic", "info_melee_lct_magic", NULL,
                  { "magic_icon", "magic_sword", "magic_thunder", "magic_fire", "magic_wind", "magic_rizaia", "magic_charge", "magic_max_flash" },
                  { NULL }, { NULL } },
    [M_MONAD] = { "shulk", "monad", "info_melee_lct_monad", NULL,
                  { "gauge_all_on", "guage_00", "guage_01", "guage_02", "guage_03", "guage_04", "guage_empty", "mode_all_in",
                    "mode_select_00", "mode_select_01", "mode_select_02", "mode_select_03", "mode_select_04" },
                  { "set_pic_mode_now" },
                  { "localize_info_melee_lct_monad_jump", "localize_info_melee_lct_monad_speed",
                    "localize_info_melee_lct_monad_shield", "localize_info_melee_lct_monad_buster",
                    "localize_info_melee_lct_monad_smash" } },
    [M_BRAVE] = { "brave", "brave", "p4_info_melee_lct_brave", NULL,
                  { "guage_00", "guage_01", "anim_decide", "hide_arrow", "show_arrow", "loop_anim_arrow", "stop_anim_arrow",
                    "select_00", "select_01", "select_02", "select_03", "show_cost_mp", "hide_cost_mp", "view_wnd_hide",
                    "view_wnd_hold_00", "view_wnd_hold_01", "view_wnd_hold_02", "view_wnd_hold_03", "view_wnd_select",
                    "wnd_color_default", "wnd_color_gray_out", "wnd_size_00", "wnd_size_01" },
                  // (the windows' run-time pictures: ui/replace_patch/localize, decode())
                  { "wnd_open_00", "wnd_hold_00", "wnd_cost_00" },
                  { "localize_p4_rep_info_melee_lct_brave_wind_00", "localize_p4_rep_info_melee_lct_brave_wind_01",
                    "localize_p4_rep_info_melee_lct_brave_wind_02" } },
    [M_TRAIL] = { "trail", "trail", "p13_info_melee_lct_trail", NULL,
                  { "1_type_b", "1_type_f", "1_type_s", "2_type_b", "2_type_f", "2_type_s", "3_type_b", "3_type_f", "3_type_s",
                    "key_anim", "down", "close" },
                  { NULL }, { NULL } },
    // (a command's row in Hero's window: the parts panes set_parts_cmd_00 .. 03 of the brave layout)
    [M_BRAVE_TXT] = { NULL, NULL, "p4_info_melee_lct_brave_txt", NULL, { "disable", "enable", "wnd_size_00", "wnd_size_01" }, { NULL }, { NULL } },
};

// Hero's 21 commands by FighterBraveSpecialLwCommand (the instance ints COMMAND_LIST_01 .. 04 hold them; the internal names in
// ult_brave.c): the names the English menu shows (claim ult.hud.brave-commands)
static const char *const kBraveCmd[21] = {
    "Heal", "Sizz", "Sizzle", "Bang", "Kaboom", "Whack", "Thwack", "Magic Burst", "Kamikazee", "Kaclang", "Acceleratle",
    "Oomph", "Bounce", "Snooze", "Hocus Pocus", "Zoom", "Flame Slash", "Kacrackle Slash", "Metal Slash", "Hatchet Man", "Psyche Up",
};
// Sora's spells by FIGHTER_TRAIL_INSTANCE_WORK_ID_INT_MAGIC_KIND (0x100000BF; claim ult.trail.magic-cycle): the name and the list's
// colour (the type animations' b / f / s: 0 blue, 1 yellow, 2 red; claim ult.hud.trail-list)
static const char *const kTrailName[3] = { "Firaga", "Blizzaga", "Thundaga" };
static const u32 kTrailType[3] = { 2, 0, 1 };

// Robin's weapons in the icon's order (magic_icon's frames): the uses and the revival count (ult_meters.c kTomes; claim ult.reflet.tome-points-all)
static const struct { u32 uses, timer; bool fl; const char *max, *revival; } kTome[5] = {
    { 0x100000C6u, 0x100000C7u, false, "thunder_sword_usage_count_max", "thunder_sword_revival_time" },
    { 0x100000BDu, 0x100000BEu, false, "grimoire_thunder_usage_count_max", "grimoire_thunder_revival_time" },
    { 0x4Cu, 0x100000C8u, true, "grimoire_giga_fire_usage_count_max", "grimoire_giga_fire_revival_time" },
    { 0x100000C4u, 0x100000C5u, false, "grimoire_el_window_usage_count_max", "grimoire_el_window_revival_time" },
    { 0x100000C0u, 0x100000C1u, false, "grimoire_rizaia_usage_count_max", "grimoire_rizaia_revival_time" },
};

typedef struct Port {
    bool seen;
    u32 last_t;
    s32 kind;          // the meter last drawn (M_*; -1 none)
    bool full, doyle, art;
    u32 full_t, doyle_t, art_t, flash_t;
    s32 art_k, uses;
    s32 tome_uses[5], icon;   // (Robin: each weapon's uses seen last frame and the one last used, -1 none yet)
    s32 magic, magic_prev;    // (Sora: the spell seen last frame and the one before the last change; -1 none yet)
    u32 magic_t;
    s32 menu, menu_next;      // (Hero: the window shown (0 closed, 1 the menu up, 2 a command picked) and the state now, shown next frame;
    f32 sp_last;              //  the points last frame)
    u32 menu_t;
} Port;


typedef struct Lyt {
    LytPlay *lp;
    bool failed;
    s32 mat[MAXEXTRA];
    s32 root;
} Lyt;

struct UltMeters {
    Lyt lyt[M_N];
    Port port[HG_MAX_PLAYERS];
    bool go[HG_MAX_PLAYERS];          // (Terry's GO! shown last frame, since go_t)
    u32 go_t[HG_MAX_PLAYERS], go_last[HG_MAX_PLAYERS];
    bool go_seen[HG_MAX_PLAYERS];
};

// ---- loading ----

// a BNTX's first texture as straight sRGB (as hudgame_ult.c's: unorm art is linear and premultiplied)
static bool decode(void *user, const char *name, RmImage *out)
{
    (void)user;
    memset(out, 0, sizeof *out);
    const UltGame *g = ult_loader();
    u32 n = 0;
    char path[160];
    snprintf(path, sizeof path, LOC "%s.bntx", name);
    u8 *d = g && g->fs ? ult_fs_read(g->fs, path, &n) : NULL;
    if (!d && g && g->fs) {   // (Hero's windows are in the patch's folder)
        snprintf(path, sizeof path, "ui/replace_patch/localize/%s.bntx", name);
        d = ult_fs_read(g->fs, path, &n);
    }
    bool ok = false;
    if (d) {
        UltTexInfo info;
        char err[128];
        ok = ult_bntx_decode(d, n, 0, out, &info, err, sizeof err);
        free(d);
        if (ok && (info.fmt & 0xFF) != 0x06) ult_ui_art_to_srgb(out);
    }
    if (ok) return true;
    out->rgba = calloc(1, 4);   // (a missing picture draws nothing, not the model's white texel)
    out->w = out->h = 1;
    return out->rgba != NULL;
}

static Lyt *lyt_get(UltMeters *m, s32 k, const u8 *arc, u32 narc)
{
    Lyt *l = &m->lyt[k];
    if (l->lp || l->failed) return l->lp ? l : NULL;
    const Def *d = &kDefs[k];
    u32 na = 0, ne = 0;
    while (na < MAXANIM && d->anims[na]) na++;
    while (ne < MAXEXTRA && d->extras[ne]) ne++;
    const LytExtra ex = { d->extras, ne, decode, NULL };
    char err[256] = "";
    l->lp = lytplay_load_mem_ex(arc, narc, "meter", d->layout, d->anims, na, NULL, ne ? &ex : NULL, err, sizeof err);
    if (!l->lp) {
        l->failed = true;
        SDL_Log("hud: Ultimate meter %s: %s", d->layout, err);
        return NULL;
    }
    for (u32 i = 0; i < MAXEXTRA; i++) l->mat[i] = d->mats[i] ? ul_find_mat(lytplay_layout(l->lp), d->mats[i]) : -1;
    l->root = d->root ? ul_find_pane(lytplay_layout(l->lp), d->root) : -1;
    return l;
}

void ult_meters_destroy(UltMeters *m)
{
    if (!m) return;
    for (s32 k = 0; k < M_N; k++) lytplay_destroy(m->lyt[k].lp);
    lyttext_shutdown();   // (the meters are its only user)
    free(m);
}

// ---- the sim's values (read-only) ----

static f32 wf(const UltExt *x, u32 id)
{
    f32 v = 0.0F;
    return ult_wk_get_float(x, id, &v) ? v : 0.0F;
}
static s32 wi(const UltExt *x, u32 id)
{
    s32 v = 0;
    return ult_wk_get_int(x, id, &v) ? v : 0;
}
static bool wb(const UltExt *x, u32 id)
{
    bool v = false;
    return ult_wk_get_flag(x, id, &v) && v;
}
static f32 clamp01(f32 v) { return v < 0.0F ? 0.0F : v > 1.0F ? 1.0F : v; }

// $SM_HUD_METER_FILL: every meter at that fraction (-1: the sim's)
static f32 fill_override(void)
{
    const char *s = SDL_getenv("SM_HUD_METER_FILL");
    return s && *s ? clamp01((f32)SDL_atof(s)) : -1.0F;
}

static bool ult_fighter_named(const World *w, const Entity *e, const char *name)
{
    return w && e && e->kind == SM_KIND_FIGHTER && e->game == SM_GAME_ULTIMATE && !strcmp(ult_char(w, e)->base.name, name);
}

// Robin's weapon on the panel (magic_icon's frame): INT_HUD_MAGIC_KIND, else INT_LAST_USED_MAGIC_KIND, else Thunder
static s32 magic_icon(const UltExt *x)
{
    s32 k = 0;
    if (ult_wk_written(x, 0x100000D1u)) k = wi(x, 0x100000D1u);
    else if (ult_wk_written(x, 0x100000C9u)) k = wi(x, 0x100000C9u);
    // FIGHTER_REFLET_MAGIC_KIND_: THUNDER 0, EL_THUNDER 1, GIGA_THUNDER 2, TRON 3 (the Thunder tome), GIGA_FIRE 4, EL_WIND 5, RIZAIA 6, SWORD 7
    return k == 7 ? 0 : k == 4 ? 2 : k == 5 ? 3 : k == 6 ? 4 : 1;
}

// ---- drawing ----

typedef struct Edit {
    f32 dim;
    const Lyt *l;
    const UlAnim *extra;
    s32 pat[MAXEXTRA];   // per material of the Def, the extra picture it shows (-1: its own)
} Edit;

static void edit(void *user, const UlLayout *l, UlState *s)
{
    const Edit *e = user;
    if (l->npane) s->pane[0].alpha *= e->dim;
    if (!e->extra) return;
    for (u32 i = 0; i < MAXEXTRA; i++) {
        const s32 mi = e->l->mat[i];
        if (mi < 0 || e->pat[i] < 0) continue;
        s->mat[mi].pattern[0] = e->pat[i];
        s->mat[mi].pattern_of[0] = e->extra;
    }
}

// A pane's place in its layout from the layout's own values (parents' offsets and scales; no turns in the panels).
static void pane_place(const UlLayout *l, s32 i, f32 *x, f32 *y, f32 *s)
{
    f32 px = 0.0F, py = 0.0F, ps = 1.0F;
    for (; i >= 0; i = l->pane[i].parent) {
        const UlPane *p = &l->pane[i];
        px = p->t[0] + px * p->s[0], py = p->t[1] + py * p->s[1], ps *= p->s[0];
    }
    *x = px, *y = py, *s = ps;
}

// With Arsene out the Rebellion window shows his time left: the gauge runs down from 100 as his life (param_private doyle_frame,
// 1800 at the summon; the hits Joker takes take more off) runs out, and is empty when he leaves. The sim keeps the instance
// float at 100 while he is out (add_rebel_gauge adds nothing then), so the window reads the article's life
// (ult_ft_jack_art.inc pkf[1] / init_life; claim ult.jack.doyle-gauge-hud).
static f32 doyle_left(const World *w, const Entity *e)
{
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *a = &w->entities[i];
        if (a->kind != SM_KIND_ARTICLE || a->game != SM_GAME_ULTIMATE || a->art.kind != ULT_WK_JACK_DOYLE || world_entity((World *)w, a->art.spawner) != e) continue;
        const UltArticle *ar = ult_cart(a);
        if (ar->ended || ar->status == ULT_WS_DOYLE_LEAVE || ar->init_life <= 0) return 0.0F;
        return 100.0F * ar->pkf[1] / (f32)ar->init_life;
    }
    return 0.0F;
}

static s32 kind_of(const World *w, const Entity *e)
{
    for (s32 k = 0; k < M_N; k++)
        if (kDefs[k].fighter && ult_fighter_named(w, e, kDefs[k].fighter)) return k;
    return -1;
}

// ---- text panes ----
// The strings of a draw's text panes, by the panes' names (lytplay's LytTextFn): set in the app's face by lyttext.c (the game's
// font isn't read: claim ult.hud.font), at the pane's place, size and colour in that draw.
#define MAXSTR 6
typedef struct TextSet {
    const char *pane[MAXSTR];
    char str[MAXSTR][24];
    u32 n;
    f32 dim;
} TextSet;

static void text_set(TextSet *ts, const char *pane, const char *str)
{
    if (ts->n >= MAXSTR || !str || !*str) return;
    ts->pane[ts->n] = pane;
    snprintf(ts->str[ts->n++], sizeof ts->str[0], "%s", str);
}

// The glyphs' cap height over the text box's font height, and the font's dark edge (Rodin B64 as the HUD's layouts set it: Sora's
// "Firaga" capitals 14 pixels tall at 1080 lines for the font height 30, Hero's "MP" 15 for 31 and "100" 20 for 41.7, its black
// edge about 2 pixels; claim ult.hud.meter-text)
static const f32 kCap = 0.475F, kEdge = 0.06F;

// A material colour channel (linear, as the game's ui2d mixes it) encoded, as ult_layout.c ul_draw_state does for pictures (the
// text "Firaga", white 223, is 240 in the game's frames)
static f32 enc(f32 v)
{
    const f32 c = v <= 0.0F ? 0.0F : v >= 255.0F ? 1.0F : v / 255.0F;
    return c <= 0.0031308F ? 12.92F * c : 1.055F * SDL_powf(c, 1.0F / 2.4F) - 0.055F;
}

static void text_draw(void *user, const UlLayout *l, const UlState *st, s32 pi, f32 x, f32 y, f32 sx, f32 sy, f32 a, s32 gw, s32 gh)
{
    const TextSet *ts = user;
    const UlPane *pn = &l->pane[pi];
    const char *str = NULL;
    for (u32 i = 0; i < ts->n && !str; i++)
        if (!strcmp(pn->name, ts->pane[i])) str = ts->str[i];
    if (!str || pn->ext < 0) return;
    const UlText *tx = &l->text[pn->ext];
    f32 col[4] = { 255.0F, 255.0F, 255.0F, 255.0F };
    if (tx->mat >= 0)
        for (int c = 0; c < 4; c++) col[c] = st->mat[tx->mat].white[c];
    a *= ts->dim * col[3] / 255.0F * (f32)tx->top[3] / 255.0F;
    if (a <= 0.004F) return;
    if (a > 1.0F) a = 1.0F;
    // the anchor: the box (the pane's size, placed by its origin from the translate point) at the text's place in it
    const f32 w = st->pane[pi].size[0], h = st->pane[pi].size[1];
    const u32 ox = pn->origin & 3, oy = (pn->origin >> 2) & 3, tpx = tx->pos & 3, tpy = (tx->pos >> 2) & 3;
    const f32 x0 = ox == 1 ? 0.0F : ox == 2 ? -w : -0.5F * w, y1 = oy == 1 ? 0.0F : oy == 2 ? h : 0.5F * h;   // (left, top; y up)
    const f32 ax = x + (tpx == 1 ? x0 : tpx == 2 ? x0 + w : x0 + 0.5F * w) * sx;
    const f32 ay = y + (tpy == 1 ? y1 : tpy == 2 ? y1 - h : y1 - 0.5F * h) * sy;
    const f32 cap = tx->font[1] * kCap * sy, line = tx->font[1] * sy;
    if (tx->shadow) {
        const f32 sc[4] = { (f32)tx->shadow_col[0][0] / 255.0F, (f32)tx->shadow_col[0][1] / 255.0F, (f32)tx->shadow_col[0][2] / 255.0F,
                            (f32)tx->shadow_col[0][3] / 255.0F * a };
        lyttext_draw(str, ax + tx->shadow_off[0] * sx, ay + tx->shadow_off[1] * sy, cap, line, kEdge * line, tx->pos, sc, gw, gh);
    }
    const f32 tc[4] = { enc(col[0] * tx->top[0] / 255.0F), enc(col[1] * tx->top[1] / 255.0F), enc(col[2] * tx->top[2] / 255.0F), a };
    lyttext_draw(str, ax, ay, cap, line, kEdge * line, tx->pos, tc, gw, gh);
}

// ---- Sora's spell list (claim ult.hud.trail-list) ----
// The list shows the spell the next neutral special casts (row 2: its colour, its icon and its name). When the spell changes
// (change_magic at the end of a cast; dt counts from that tick) the other rows fade in (key_anim, frame dt) and, a frame later,
// the list rolls down (down, frame dt - 1): the new spell (row 1) into the middle, the old one (row 2) below and the one after the
// new (row 3) up to the top. The rows then stand at the layout's own places with the types moved on (row 2 the new spell, row 1
// the next, row 3 the old) until dt 10, when close draws rows 1 and 3 into the middle as they fade (5 frames). The game's frames:
// sp_trail_magic3 396 .. 412 (Eden).
#define TRAIL_CLOSE 10u
static const s32 kTrailNext[3] = { 2, 0, 1 };   // (the cycle 0 -> 2 -> 1 -> 0: Fire, Thunder, Blizzard)
enum { TRAIL_REST, TRAIL_DOWN, TRAIL_OPEN };
static s32 trail_phase(const Port *p, u32 t)
{
    const u32 dt = t - p->magic_t;
    if (p->magic_prev < 0 || dt >= TRAIL_CLOSE + 5u) return TRAIL_REST;
    return dt < 6u ? TRAIL_DOWN : TRAIL_OPEN;
}

static void trail_list(const Port *p, u32 t, LytFrame *f, u32 *nf)
{
    const u32 dt = t - p->magic_t;
    const s32 ph = trail_phase(p, t), cur = p->magic, nx = kTrailNext[cur];
    if (ph == TRAIL_DOWN) {
        f[(*nf)++] = (LytFrame){ TR_TYPE + 3u + kTrailType[p->magic_prev], 0.0F };   // row 2: the spell gone by
        f[(*nf)++] = (LytFrame){ TR_TYPE + kTrailType[cur], 0.0F };                  // row 1: the new one
        f[(*nf)++] = (LytFrame){ TR_TYPE + 6u + kTrailType[nx], 0.0F };              // row 3: the one after it
        f[(*nf)++] = (LytFrame){ TR_KEY, (f32)dt };
        f[(*nf)++] = (LytFrame){ TR_DOWN, dt ? (f32)(dt - 1u) : 0.0F };
        return;
    }
    f[(*nf)++] = (LytFrame){ TR_TYPE + 3u + kTrailType[cur], 0.0F };
    f[(*nf)++] = (LytFrame){ TR_TYPE + kTrailType[nx], 0.0F };
    if (ph == TRAIL_OPEN) {
        f[(*nf)++] = (LytFrame){ TR_TYPE + 6u + kTrailType[p->magic_prev], 0.0F };
        f[(*nf)++] = (LytFrame){ TR_KEY, 5.0F };
        if (dt >= TRAIL_CLOSE) f[(*nf)++] = (LytFrame){ TR_CLOSE, (f32)(dt - TRAIL_CLOSE) };
        return;
    }
    f[(*nf)++] = (LytFrame){ TR_KEY, 0.0F };   // (the other rows hidden)
}

static void trail_text(TextSet *ts, const Port *p, u32 t)
{
    const s32 ph = trail_phase(p, t), cur = p->magic, nx = kTrailNext[cur];
    const bool down = ph == TRAIL_DOWN;
    text_set(ts, "set_txt_2", kTrailName[down ? p->magic_prev : cur]);
    text_set(ts, "set_txt_1_1", kTrailName[down ? cur : nx]);
    text_set(ts, "set_txt_1_2", kTrailName[down ? cur : nx]);
    if (ph != TRAIL_REST) text_set(ts, "set_txt_3_1", kTrailName[down ? nx : p->magic_prev]);
}

// ---- Hero's command window (claim ult.hud.brave-menu) ----
// The window shows while the menu is up (SPECIAL_LW 479, SELECT / CANCEL / JUMP_CANCEL 493 .. 495, before a pick): view_wnd_select with the four commands
// (COMMAND_LIST_01 .. 04, 0x100000D4 .. D7) in the parts panes set_parts_cmd_00 .. 03 (each a p4_info_melee_lct_brave_txt, its name
// greyed by disable when the points are short of its cost), the cursor at SPECIAL_LW_SELECT_INDEX (0x100000C8; select_NN, the
// arrow's loop) and the cost window (its number greyed by wnd_color_gray_out when short). After the pick (WINDOW_STATE 0x100000D1
// = 2, DECIDED_TO_CLOSING) the picked row alone stays (view_wnd_hold_NN) with the arrow blinking (anim_decide), until the state
// goes back to 0.
static s32 brave_state(const Entity *e, const UltExt *x)
{
    const s32 st = ult_cext(e)->status;
    // (the menu's statuses only: SPECIAL_LW 479 and FIGHTER_BRAVE_STATUS_KIND_SPECIAL_LW_SELECT / _CANCEL / _JUMP_CANCEL 0x1ED .. 0x1EF. Hero's other statuses 0x1E0 .. 0x1EC lie
    // between them (the neutral special's hold, the side special, the up special): 479 .. 495 opened the window on every B press, the player's hero-fox note 1)
    return wi(x, 0x100000D1u) == 2 ? 2 : st == 479 || (st >= 0x1ED && st <= 0x1EF) ? 1 : 0;
}
// (the window shows the state a frame late: the menu's status begins at 301 of sp_brave_m16, the window is up at 302)

static f32 brave_cost(const World *w, const Entity *e, s32 cmd)
{
    return cmd >= 0 && cmd < 21 ? ult_vl_at(w, e, "param_special_lw_command_data", (u32)cmd, "sp") : 0.0F;
}

static void brave_menu(Port *p, const World *w, const Entity *e, const UltExt *x, f32 sp, u32 t, LytFrame *f, u32 *nf)
{
    const s32 ms = p->menu_next, cur = wi(x, 0x100000C8u) & 3;
    p->menu_next = brave_state(e, x);
    if (ms != p->menu) p->menu = ms, p->menu_t = t;
    const u32 dt = t - p->menu_t;
    if (ms == 1) {
        const s32 cmd = wi(x, 0x100000D4u + (u32)cur);
        f[(*nf)++] = (LytFrame){ BR_WND_SELECT, 0.0F };
        f[(*nf)++] = (LytFrame){ BR_WND_SIZE1, 0.0F };   // (the cost window beside the menu's, as the game's frames show it)
        f[(*nf)++] = (LytFrame){ (u32)(BR_SELECT0 + cur), 0.0F };
        f[(*nf)++] = (LytFrame){ BR_SHOW_ARROW, 0.0F };
        f[(*nf)++] = (LytFrame){ BR_LOOP_ARROW, (f32)(dt % 30u) };
        f[(*nf)++] = (LytFrame){ BR_SHOW_COST, 0.0F };
        f[(*nf)++] = (LytFrame){ brave_cost(w, e, cmd) <= sp ? BR_COL_DEFAULT : BR_COL_GRAY, 0.0F };
    } else if (ms == 2) {
        f[(*nf)++] = (LytFrame){ (u32)(BR_WND_HOLD0 + cur), 0.0F };
        f[(*nf)++] = (LytFrame){ (u32)(BR_SELECT0 + cur), 0.0F };
        f[(*nf)++] = (LytFrame){ BR_SHOW_ARROW, 0.0F };
        f[(*nf)++] = (LytFrame){ BR_STOP_ARROW, 0.0F };
        f[(*nf)++] = (LytFrame){ BR_DECIDE, dt < 16u ? (f32)dt : 16.0F };
        f[(*nf)++] = (LytFrame){ BR_HIDE_COST, 0.0F };
    } else {
        f[(*nf)++] = (LytFrame){ BR_WND_HIDE, 0.0F };
        f[(*nf)++] = (LytFrame){ BR_HIDE_COST, 0.0F };
    }
}

// Hero's numbers: the points (set_txt_mp) and, with the menu up, the cost of the command under the cursor (set_txt_cost_mp)
static void brave_text(TextSet *ts, const Port *p, const World *w, const Entity *e, const UltExt *x)
{
    char buf[16];
    const f32 sp = wf(x, 0x53u);
    snprintf(buf, sizeof buf, "%d", (int)(sp < 0.0F ? 0.0F : sp));
    text_set(ts, "set_txt_mp", buf);
    text_set(ts, "stxt_mp", "MP");   // (the message mel_info_fighter_brave_mp)
    if (p->menu != 1) return;
    snprintf(buf, sizeof buf, "%d", (int)brave_cost(w, e, wi(x, 0x100000D4u + (u32)(wi(x, 0x100000C8u) & 3))));
    text_set(ts, "set_txt_cost_mp", buf);
    text_set(ts, "txt_cost_mp", "MP");
}

// The window's rows: p4_info_melee_lct_brave_txt at each parts pane set_parts_cmd_00 .. 03 of the brave layout just drawn, at its
// place and alpha, the command's name greyed (disable) when the points are short of its cost
static void brave_rows(const Lyt *l, Lyt *row, const World *w, const Entity *e, const UltExt *x, f32 dim, s32 vx, s32 vy, s32 vw, s32 vh)
{
    if (!row) return;
    const UlLayout *ly = lytplay_layout(l->lp);
    const f32 sp = wf(x, 0x53u);
    for (s32 r = 0; r < 4; r++) {
        char pane[24];
        snprintf(pane, sizeof pane, "set_parts_cmd_%02d", (int)r);
        const s32 pi = ul_find_pane(ly, pane);
        f32 px, py, sx, sy, a;
        if (pi < 0 || !lytplay_pane_last(l->lp, pi, &px, &py, &sx, &sy, &a) || a <= 0.0F) continue;
        const s32 cmd = wi(x, 0x100000D4u + (u32)r);
        if (cmd < 0 || cmd >= 21) continue;
        const LytFrame rf[2] = { { brave_cost(w, e, cmd) <= sp ? BT_ENABLE : BT_DISABLE, 0.0F }, { BT_SIZE0, 0.0F } };
        Edit ed = { a * dim, row, NULL, { -1, -1, -1, -1, -1, -1 } };
        TextSet ts = { .dim = 1.0F };
        text_set(&ts, "set_txt_00", kBraveCmd[cmd]);
        const LytPlace rp = { px, py, sx };
        lytplay_draw_place_text(row->lp, -1, rf, 2, edit, &ed, text_draw, &ts, &rp, vx, vy, vw, vh);
    }
}

void ult_meters_draw(UltMeters **mp, const u8 *arc, u32 narc, const World *w, const Entity *e, s32 port, s32 costume, bool out,
                     const UlLayout *panel, const LytPlace *pl, u32 t, s32 x, s32 y, s32 vw, s32 vh)
{
    if (!mp || port < 0 || port >= HG_MAX_PLAYERS || !w || !e || !panel || !pl) return;
    const s32 k = kind_of(w, e);
    if (k < 0) return;
    if (!*mp && !(*mp = calloc(1, sizeof **mp))) return;
    UltMeters *m = *mp;
    Lyt *l = lyt_get(m, k, arc, narc);
    if (!l) return;
    const s32 pi = ul_find_pane(panel, kDefs[k].part);
    if (pi < 0) return;
    f32 ox, oy, os;
    pane_place(panel, pi, &ox, &oy, &os);
    const LytPlace mpl = { pl->cx + ox * pl->scale, pl->cy + oy * pl->scale, pl->scale * os };

    Port *p = &m->port[port];
    if (!p->seen || p->kind != k || t < p->last_t || t > p->last_t + 2u) {   // (first sight, another fighter, a rewind or rollback, frames not drawn)
        memset(p, 0, sizeof *p);
        p->seen = true, p->kind = k, p->uses = -1, p->art_k = -1, p->icon = -1, p->magic = p->magic_prev = -1;
        for (u32 i = 0; i < 5; i++) p->tome_uses[i] = -1;
        p->full_t = p->doyle_t = p->art_t = p->flash_t = p->magic_t = p->menu_t = t - 1000u;
    }
    p->last_t = t;

    const UltExt *ux = ult_cext(e);
    const f32 ov = fill_override();
    LytFrame f[24];
    u32 nf = 0;
    Edit ed = { out ? 0.45F : 1.0F, l, lytplay_extra(l->lp), { -1, -1, -1, -1, -1, -1 } };
    bool draw = true;
    switch (k) {
    case M_KO: {   // FIGHTER_LITTLEMAC_INSTANCE_WORK_ID_FLOAT_KO_GAGE (0x4C) of _KO_GAGE_MAX_VALUE (0x4F; claim ult.littlemac.ko-gage-max)
        const f32 mx = wf(ux, 0x4Fu) > 0.0F ? wf(ux, 0x4Fu) : 100.0F;
        const f32 v = 100.0F * (ov >= 0.0F ? ov : clamp01(wf(ux, 0x4Cu) / mx));
        const bool full = v >= 100.0F;
        if (full && !p->full) p->full_t = t;
        p->full = full;
        f[nf++] = (LytFrame){ KO_GAUGE, full ? 100.0F : (f32)(s32)v };
        if (full) f[nf++] = (LytFrame){ KO_MAX, (f32)((t - p->full_t) % 15u) };
        ed.pat[0] = 0, ed.pat[1] = 1;
        break;
    }
    case M_LIMIT: {   // FIGHTER_CLOUD_INSTANCE_WORK_ID_FLOAT_LIMIT_GAUGE (0x4C, 0 .. 100), FLAG_LIMIT_BREAK (0x200000E0)
        const f32 v = ov >= 0.0F ? 100.0F * ov : wb(ux, 0x200000E0u) ? 100.0F : wf(ux, 0x4Cu);
        const bool full = v >= 100.0F;
        if (full && !p->full) p->full_t = t;
        p->full = full;
        f[nf++] = (LytFrame){ LI_GAUGE, full ? 100.0F : v < 0.0F ? 0.0F : v > 99.0F ? 99.0F : v };
        if (full) f[nf++] = (LytFrame){ LI_MAX, (f32)((t - p->full_t) % 8u) };
        ed.pat[0] = 0;
        break;
    }
    case M_JACK: {   // FIGHTER_JACK_INSTANCE_WORK_ID_FLOAT_REBEL_GAUGE (0x4D, 0 .. 100), FLAG_DOYLE_EXIST (0x200000E2: Arsene out)
        f32 v = ov >= 0.0F ? 100.0F * ov : wf(ux, 0x4Du);
        const bool doyle = ov < 0.0F && wb(ux, 0x200000E2u);
        if (doyle) v = doyle_left(w, e);
        if (doyle && !p->doyle) p->doyle_t = t;
        p->doyle = doyle;
        const f32 fv = v < 0.0F ? 0.0F : v > 100.0F ? 100.0F : v;
        f[nf++] = (LytFrame){ JA_BG, doyle ? 1.0F : 0.0F };
        f[nf++] = (LytFrame){ JA_GAUGE, fv };
        f[nf++] = (LytFrame){ JA_COLOR, doyle ? 1.0F : 0.0F };
        f[nf++] = (LytFrame){ JA_DAMAGE, fv };
        f[nf++] = doyle && t - p->doyle_t < 8u ? (LytFrame){ JA_BURST, (f32)(t - p->doyle_t) } : (LytFrame){ JA_BURST_OFF, 0.0F };
        break;
    }
    case M_INK: {   // FIGHTER_INKLING_INSTANCE_WORK_ID_FLOAT_INK (0x52) of param_private ink_max (claim ult.inkling.ink)
        const f32 mx = ult_vl(w, e, "param_private", "ink_max");
        const f32 fr = ov >= 0.0F ? ov : mx > 0.0F ? clamp01(wf(ux, 0x52u) / mx) : 0.0F;
        const f32 sub = mx > 0.0F ? clamp01(ult_vl(w, e, "param_private", "sub_ink_special_lw") / mx) : 0.0F;
        f[nf++] = (LytFrame){ IN_BG, (f32)(costume & 7) };
        if (fr <= 0.0F) {
            f[nf++] = (LytFrame){ IN_ALL, 1.0F };
            f[nf++] = (LytFrame){ IN_EMPTY, (f32)(t % 40u) };
        } else {
            f[nf++] = (LytFrame){ IN_ALL, 0.0F };
            f[nf++] = (LytFrame){ IN_GAUGE, 99.0F * fr };
            if (fr >= 1.0F) f[nf++] = (LytFrame){ IN_MAX, (f32)(t % 180u) };
            f[nf++] = (LytFrame){ IN_CSR, 0.0F };
            f[nf++] = (LytFrame){ IN_SUB_CSR, 100.0F * sub };
        }
        break;
    }
    case M_MAGIC: {   // the weapon shown, its uses of usage_count_max, or the revival's progress (ult_meters.c kTomes)
        // the weapon shown is the one last used: the game's C++ keeps it in HUD_MAGIC_KIND (0x100000D1), which no status code the sim runs writes, so a use is read off the
        // uses that went down (the Levin Sword's smash attacks count it down in the lua: shown as Thunder before, playtest 2026-12-19 robin-fox 4)
        for (s32 i = 0; i < 5; i++) {
            const s32 u = kTome[i].fl ? (s32)wf(ux, kTome[i].uses) : wi(ux, kTome[i].uses);
            if (p->tome_uses[i] >= 0 && u < p->tome_uses[i]) p->icon = i;
            p->tome_uses[i] = u;
        }
        const s32 icon = ult_wk_written(ux, 0x100000D1u) || p->icon < 0 ? magic_icon(ux) : p->icon;
        const f32 mx = ult_vl(w, e, "param_private", kTome[icon].max);
        const s32 uses = kTome[icon].fl ? (s32)wf(ux, kTome[icon].uses) : wi(ux, kTome[icon].uses);
        f[nf++] = (LytFrame){ MG_ICON, (f32)icon };
        if (ov >= 0.0F) f[nf++] = (LytFrame){ (u32)(MG_SWORD + icon), (f32)(s32)(20.0F * ov + 0.5F) };
        else if (uses > 0) f[nf++] = (LytFrame){ (u32)(MG_SWORD + icon), mx > 0.0F ? (f32)(s32)(20.0F * clamp01((f32)uses / mx) + 0.5F) : 20.0F };
        else {
            const f32 rv = ult_vl(w, e, "param_private", kTome[icon].revival);
            f[nf++] = (LytFrame){ MG_CHARGE, rv > 0.0F ? (f32)(s32)(20.0F * clamp01(1.0F - (f32)wi(ux, kTome[icon].timer) / rv)) : 0.0F };
        }
        if (ov < 0.0F && p->uses == 0 && uses > 0) p->flash_t = t;   // (the weapon back: the star)
        p->uses = uses;
        if (t - p->flash_t < 10u) f[nf++] = (LytFrame){ MG_FLASH, (f32)(t - p->flash_t) };
        break;
    }
    case M_MONAD: {   // the active art: INT_SPECIAL_N_EFFECT_FRAME_JUMP (0x100000D5) .. _SMASH (0x100000D9), the frames left of its active_time
        static const char *const kActive[5] = { "active_time_jump", "active_time_speed", "active_time_shield", "active_time_buster", "active_time_smash" };
        s32 art = -1, left = 0;
        for (s32 a = 0; a < 5 && art < 0; a++)
            if ((left = wi(ux, 0x100000D5u + (u32)a)) > 0) art = a;
        f32 fr = 0.0F;
        if (art >= 0) {
            const f32 tot = ult_vl(w, e, "param_special_n", kActive[art]) * 60.0F;
            fr = tot > 0.0F ? clamp01((f32)left / tot) : 0.0F;
        }
        if (ov >= 0.0F) art = (s32)(t / 120u % 5u), fr = ov;   // (the check: each art in turn, two seconds each)
        if (art < 0 || (ov < 0.0F && fr <= 0.0F)) {
            draw = false;
            p->art = false;
            break;
        }
        if (!p->art || art != p->art_k) p->art_t = t;
        p->art = true, p->art_k = art;
        const u32 in = t - p->art_t;
        f[nf++] = (LytFrame){ MO_ON, 0.0F };
        f[nf++] = (LytFrame){ (u32)(MO_GAUGE0 + art), 100.0F * fr };
        f[nf++] = (LytFrame){ MO_IN, in < 10u ? (f32)in : 10.0F };
        f[nf++] = (LytFrame){ (u32)(MO_SELECT0 + art), (f32)(t % 30u) };
        ed.pat[0] = art;
        break;
    }
    case M_BRAVE: {   // FIGHTER_BRAVE_INSTANCE_WORK_ID_FLOAT_SP (0x53) of _MAX_SP (0x52; claim ult.brave.sp-start): both bars at it
        // (with the menu up, the front bar (blue) shows the points the command under the cursor leaves and the back one (green)
        // the points held, from the second frame of the window: sp_brave_m16 302 / 303)
        const f32 mx = wf(ux, 0x52u), sp = wf(ux, 0x53u);
        const f32 fr = ov >= 0.0F ? ov : mx > 0.0F ? clamp01(sp / mx) : 0.0F;
        brave_menu(p, w, e, ux, sp, t, f, &nf);
        ed.pat[0] = 0, ed.pat[1] = 1, ed.pat[2] = 2;
        f32 left = fr;
        // (not in the frame the pick took the points: sp_brave_m16 456, Whack's 10 taken with the pick, shows 90 alone; 786, Sizz's taken
        // later, 84 with 8 of it green)
        if (ov < 0.0F && p->menu == 1 && sp >= p->sp_last && t - p->menu_t >= 1u && mx > 0.0F) {
            const f32 c = brave_cost(w, e, wi(ux, 0x100000D4u + (u32)(wi(ux, 0x100000C8u) & 3)));
            if (c <= sp) left = clamp01((sp - c) / mx);
        }
        p->sp_last = sp;
        f[nf++] = (LytFrame){ BR_GAUGE1, 100.0F * fr };
        f[nf++] = (LytFrame){ BR_GAUGE0, 100.0F * left };
        break;
    }
    case M_TRAIL: {   // FIGHTER_TRAIL_INSTANCE_WORK_ID_INT_MAGIC_KIND (0x100000BF): the spell the next neutral special casts
        s32 mg = wi(ux, 0x100000BFu);
        if (ov >= 0.0F) mg = (s32)(t / 120u % 3u);   // (the check: each spell in turn, two seconds each)
        mg = mg < 0 || mg > 2 ? 0 : mg;
        if (p->magic >= 0 && mg != p->magic) p->magic_prev = p->magic, p->magic_t = t;
        p->magic = mg;
        trail_list(p, t, f, &nf);
        break;
    }
    default: draw = false;
    }
    if (!draw || (kDefs[k].root && l->root < 0)) return;
    TextSet ts = { .dim = ed.dim };
    if (k == M_TRAIL) trail_text(&ts, p, t);
    if (k == M_BRAVE) brave_text(&ts, p, w, e, ux);
    lytplay_draw_place_text(l->lp, l->root, f, nf, edit, &ed, ts.n ? text_draw : NULL, &ts, &mpl, x, y, vw, vh);
    if (k == M_BRAVE && p->menu) brave_rows(l, lyt_get(m, M_BRAVE_TXT, arc, narc), w, e, ux, ed.dim, x, y, vw, vh);
}

// ---- Terry's GO! (claim ult.hud.dolly-go) ----
// The panel's dolly_onoff (the GO! letters, dolly; their colour layers go_coloer_00 / _01) shows while
// FIGHTER_DOLLY_INSTANCE_WORK_ID_FLAG_ENABLE_SUPER_SPECIAL (0x200000E4, ult_ft_dolly.c: from 100 percent) is on; dolly_anim (20 frames
// looped: the letters at 1.2 and go_00 for 10 frames, then 1.0 and go_01 with the colours moving) plays from the frame it came on.
s32 ult_meters_go(UltMeters **mp, const World *w, const Entity *e, s32 port, u32 t)
{
    if (!mp || !ult_fighter_named(w, e, "dolly") || port < 0 || port >= HG_MAX_PLAYERS) return -1;
    if (!*mp && !(*mp = calloc(1, sizeof **mp))) return -1;
    UltMeters *m = *mp;
    const f32 ov = fill_override();
    const bool go = ov >= 0.0F ? ov >= 1.0F : wb(ult_cext(e), 0x200000E4u);
    // The loop (dolly_anim, 20 frames: half the large burst, half the plain word) runs from the frame after the flag's rise, from frame 9 at the
    // earliest: Terry at 100 percent from the start (sp_dolly_w48a_buster_p100) shows the burst at 308-317 in the game (ticks from 0). Without the frames before (the first
    // one drawn, a rewind, a gap) the flag is taken as up since the start (claim ult.hud.dolly-go).
    const bool seen = m->go_seen[port] && t >= m->go_last[port] && t <= m->go_last[port] + 2u;
    m->go_seen[port] = true;
    m->go_last[port] = t;
    if (go && (!seen || !m->go[port])) m->go_t[port] = seen && t > 8u ? t + 1u : 9u;   // (shown a frame late, as the menus are)
    m->go[port] = go;
    return go && t >= m->go_t[port] ? (s32)((t - m->go_t[port]) % 20u) : -1;
}
