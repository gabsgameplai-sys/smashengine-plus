// look.c — the character select's look: the key table, the look file's parse and write, the resolution of unset
// keys (look.h). Pure C, no GL.
#include "look.h"

#include <errno.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bakeport.h"
#include "bg.h"

const char *const kCssLookGroups[] = { "bake", "grade", "composite", "tile", "name", "panel", "roster", "colors", "cursor", NULL };
const char *const kCssLookGroupTitles[] = { "Bake light (re-composites the portraits)",
                                            "Portrait grade per game (re-composites)",
                                            "CSS composite (shader over the background)",
                                            "Hex tile",
                                            "Name",
                                            "Panels (players' hexagons, Random)",
                                            "Roster region (the gradient behind the grid, the masked background's extent)",
                                            "Colours (the select screen's accent)",
                                            "Cursors (the players' pointers and their tokens)",
                                            NULL };
const char *const kCssLookFontNames[] = { "body", "title", "rajdhani", "orbitron", "rajdhani_bold", NULL };
const char *const kCssLookBlendNames[] = { "normal", "add", "multiply", "screen", "overlay", "soft_light", "difference", "contrast", "furthest", NULL };
static const char *const kBackingNames[] = { "solid", "cutout", NULL };
static const char *const kRingNames[] = { "none", "four", "eight", NULL };
static const char *const kOnOff[] = { "off", "on", NULL };
static const char *const kRosterModes[] = { "games", "theme", NULL };
static const char *const kRosterShapes[] = { "hex", "rect", NULL };
static const char *const kRosterBlends[] = { "normal", "hue", "color", "luminosity", "saturation", "multiply", "screen", "overlay", "soft_light", "hard_light", "add", "difference", NULL };
static const char *const kRosterWindows[] = { "cells", "region", "off", NULL };
static const char *const kRosterLayers[] = { "over", "under", NULL };
_Static_assert(sizeof kRosterBlends / sizeof kRosterBlends[0] == CSS_ROSTER_BM_COUNT + 1, "kRosterBlends: one name per CSS_ROSTER_BM_*");
_Static_assert(sizeof kRosterWindows / sizeof kRosterWindows[0] == CSS_ROSTER_WIN_COUNT + 1, "kRosterWindows: one name per CSS_ROSTER_WIN_*");
static const char *const kBoxFills[] = { "paper", "light", "color", "none", NULL };
static const char *const kCursorShapes[] = { "triangle", "arrow", NULL };
static const char *const kTokenTexts[] = { "black", "white", "auto", NULL };
_Static_assert(sizeof kBoxFills / sizeof kBoxFills[0] == CSS_BOX_FILL_COUNT + 1, "kBoxFills: one name per CSS_BOX_FILL_*");
_Static_assert(sizeof kCursorShapes / sizeof kCursorShapes[0] == CSS_CURSOR_COUNT + 1, "kCursorShapes: one name per CSS_CURSOR_*");
_Static_assert(sizeof kTokenTexts / sizeof kTokenTexts[0] == CSS_TOKEN_TEXT_COUNT + 1, "kTokenTexts: one name per CSS_TOKEN_TEXT_*");
static const char *const kAccentGames[] = { "none", "ssb64", "melee", "brawl", "sm4sh", "ultimate", NULL };

void css_game_accent(s32 game, f32 rgb[3])
{
    static const f32 kHue[CSS_LOOK_GAMES] = { 0.0F, 0.75F, 0.58F, 0.07F, 0.15F };   // red, violet, blue, orange, gold
    const f32 h = kHue[game >= 0 && game < CSS_LOOK_GAMES ? game : 0] * 6.0F, s = 0.55F, v = 0.95F;
    const s32 i = (s32)h % 6;
    const f32 f = h - (f32)(s32)h, p = v * (1.0F - s), q = v * (1.0F - s * f), t = v * (1.0F - s * (1.0F - f));
    const f32 c[6][3] = { { v, t, p }, { q, v, p }, { p, v, t }, { p, q, v }, { t, p, v }, { v, p, q } };
    rgb[0] = c[i][0], rgb[1] = c[i][1], rgb[2] = c[i][2];
}

#define O(f) offsetof(CssLook, f)
#define KF(g, n, f, d, lo, hi, bake, help) { g, n, CSS_LK_F, O(f), CSS_LKS_CONST, 0, { d }, lo, hi, NULL, bake, help }
#define KBG(g, n, f, bf, d, lo, hi, help) { g, n, CSS_LK_F, O(f), CSS_LKS_BG, offsetof(BgParams, bf), { d }, lo, hi, NULL, false, help }
#define KST(g, n, f, sf, d, lo, hi, help) { g, n, CSS_LK_F, O(f), CSS_LKS_STYLE, offsetof(CssStyle, sf), { d }, lo, hi, NULL, false, help }
#define KC(g, n, f, src, help) { g, n, CSS_LK_C, O(f), src, 0, { 0 }, 0, 1, NULL, false, help }
#define KE(g, n, f, d, names, cnt, help) { g, n, CSS_LK_E, O(f), CSS_LKS_CONST, 0, { d }, 0, (f32)((cnt) - 1), names, false, help }
#define KG(g, n, f, a, b, c, d, e, lo, hi, help) { g, n, CSS_LK_G, O(f), CSS_LKS_CONST, 0, { a, b, c, d, e }, lo, hi, NULL, true, help }

// The defaults are what the code did before the look file: the light preset untouched (x 1, + 0), bakeport.c's per-game
// table, draw.c's and cssview.c's constants, bg_params_default's comp_* and css_style_default's values (used only when
// there is no background or style to take them from).
const CssLookKey kCssLookKeys[] = {
    KF("bake", "key", key, 1.0F, 0.0F, 3.0F, true, "x the key light (upper left front)"),
    KF("bake", "fill", fill, 1.0F, 0.0F, 4.0F, true, "x the fill light (right)"),
    KF("bake", "ambient", ambient, 1.0F, 0.0F, 3.0F, true, "x the ambient (sky above, ground below, by the normal)"),
    KF("bake", "rim", rim, 1.0F, 0.0F, 4.0F, true, "x the baked rim light (from behind, by the normal)"),
    KF("bake", "rim_power", rim_power, 1.0F, 0.25F, 4.0F, true, "x the rim's falloff exponent (higher: a thinner rim)"),
    KF("bake", "wrap", wrap, 0.0F, -0.5F, 1.0F, true, "+ the diffuse wrap (softer shading round the terminator)"),
    KF("bake", "ao", ao, 1.0F, 0.0F, 1.5F, true, "x how much the baked ambient occlusion darkens"),
    KF("bake", "spec", spec, 1.0F, 0.0F, 4.0F, true, "x the baked highlight layer"),
    KF("bake", "outline", outline, 0.0F, 0.0F, 1.0F, true, "+ the outline's darkness at depth steps and the silhouette"),
    KF("bake", "exposure", exposure, 1.0F, 0.25F, 3.0F, true, "x the exposure before the tone curve"),
    KF("bake", "saturation", saturation, 1.0F, 0.0F, 2.5F, true, "x the saturation about the luminance (presets with a knee)"),
    KF("bake", "knee", knee, 0.0F, -0.75F, 0.19F, true, "+ where the tone's shoulder to white starts (the preset's 0.8; presets with a knee)"),
    KF("bake", "fill2", fill2, 0.0F, 0.0F, 4.0F, true, "a second fill, x the preset's fill (0 none; its direction fill2_x, _y, _z)"),
    KF("bake", "fill2_x", fill2_dir[0], -0.10F, -1.0F, 1.0F, true, "the second fill's direction: right (the default: low, in front)"),
    KF("bake", "fill2_y", fill2_dir[1], -0.55F, -1.0F, 1.0F, true, "the second fill's direction: up"),
    KF("bake", "fill2_z", fill2_dir[2], 0.83F, -1.0F, 1.0F, true, "the second fill's direction: toward the viewer (negative: from behind, a kicker)"),
    KF("bake", "sky", sky, 1.0F, 0.0F, 3.0F, true, "x the ambient's sky half (lights the up-facing surfaces; on top of ambient)"),
    KF("bake", "ground", ground, 1.0F, 0.0F, 3.0F, true, "x the ambient's ground half (lights the down-facing surfaces; on top of ambient)"),
    KF("bake", "key_turn", key_turn, 0.0F, -180.0F, 180.0F, true, "the key light turned about the vertical, degrees (+ toward the right; 180 behind)"),
    KF("bake", "key_tilt", key_tilt, 0.0F, -90.0F, 90.0F, true, "the key light tilted, degrees (+ higher, - lower)"),
    KF("bake", "fill_turn", fill_turn, 0.0F, -180.0F, 180.0F, true, "the fill light turned about the vertical, degrees (+ toward the right; 180 behind)"),
    KF("bake", "fill_tilt", fill_tilt, 0.0F, -90.0F, 90.0F, true, "the fill light tilted, degrees (+ higher, - lower)"),
    KG("grade", "saturation", game_sat, 1.00F, 1.10F, 0.95F, 1.10F, 1.20F, 0.0F, 2.5F,
       "per game (SSB64, Melee, Brawl, Smash 4, Ultimate): x saturation, matched to the official renders"),
    KG("grade", "exposure", game_exp, 1.00F, 1.00F, 0.80F, 1.00F, 1.25F, 0.25F, 2.5F, "per game: x exposure, matched to the official renders"),
    KG("grade", "key", game_key, 1.0F, 1.0F, 1.0F, 1.0F, 1.0F, 0.0F, 3.0F, "per game: x the key light (the studio rig; on top of [bake] key)"),
    KG("grade", "fill", game_fill, 1.0F, 1.0F, 1.0F, 1.0F, 1.0F, 0.0F, 4.0F, "per game: x the fill light"),
    KG("grade", "ambient", game_amb, 1.0F, 1.0F, 1.0F, 1.0F, 1.0F, 0.0F, 3.0F, "per game: x the ambient (sky and ground)"),
    KG("grade", "rim", game_rim, 1.0F, 1.0F, 1.0F, 1.0F, 1.0F, 0.0F, 4.0F, "per game: x the baked rim light"),
    KG("grade", "outline", game_outline, 1.0F, 1.0F, 1.0F, 1.0F, 1.0F, 0.0F, 2.0F, "per game: x the outline's darkness (after [bake] outline)"),
    KG("grade", "spec", game_spec, 1.0F, 1.0F, 1.0F, 1.0F, 1.0F, 0.0F, 4.0F, "per game: x the baked highlight layer"),
    KG("grade", "ao", game_ao, 1.0F, 1.0F, 1.0F, 1.0F, 1.0F, 0.0F, 2.0F, "per game: x how much the baked occlusion darkens (after [bake] ao)"),
    KG("grade", "wrap", game_wrap, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, -0.5F, 1.0F, "per game: + the diffuse wrap (a larger, softer key)"),
    KG("grade", "contrast", game_contrast, 1.0F, 1.0F, 1.0F, 1.0F, 1.0F, 0.5F, 2.0F,
       "per game: the tone's contrast about mid grey (a power on the luminance before the shoulder; presets with a knee)"),
    KG("grade", "sss", game_sss, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 2.0F,
       "per game: the skin's scattering (skin regions: red wraps past the terminator, softer occlusion; 0 off)"),
    KG("grade", "skin", game_skin, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 2.0F,
       "per game: the skin's colour (skin regions: green and blue absorbed at the same luminance, warmer; 0 off)"),
    KG("grade", "bounce", game_bounce, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 1.0F,
       "per game: the ambient tinted by the surface's own colour (light bounced inside the figure: coloured shadows; 0 off)"),
    KG("grade", "fill2", game_fill2, 1.0F, 1.0F, 1.0F, 1.0F, 1.0F, 0.0F, 4.0F, "per game: x the second fill ([bake] fill2)"),
    KG("grade", "face", game_face, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 1.0F,
       "per game: the face's softening (skin regions: less occlusion, more wrap, lifted shadows; 0 off)"),
    KBG("composite", "black", black, comp_black, 0.0F, 0.0F, 0.5F, "levels: the input black point"),
    KBG("composite", "white", white, comp_white, 1.0F, 0.5F, 1.0F, "levels: the input white point"),
    KBG("composite", "gamma", gamma, comp_gamma, 1.0F, 0.3F, 3.0F, "levels: gamma (> 1 lifts the mid tones)"),
    KBG("composite", "brightness", brightness, comp_bright, 0.0F, -0.5F, 0.5F, "+ brightness after the levels"),
    KBG("composite", "contrast", contrast, comp_contrast, 1.0F, 0.0F, 2.0F, "contrast about mid grey"),
    KBG("composite", "grade", grade, comp_grade, 0.2F, 0.0F, 1.0F, "how far the portrait is graded onto the palette's tritone (half its own colour kept)"),
    KBG("composite", "duotone", duotone, comp_duo, 0.0F, 0.0F, 1.0F, "the palette's duotone, all but where a lens or a player brings the colour back"),
    KBG("composite", "rim", comp_rim, comp_rim, 0.8F, 0.0F, 3.0F, "a rim on the art's inner edge lit by the blurred background behind it"),
    KBG("composite", "inner_shadow", ishadow, comp_ishadow, 0.6F, 0.0F, 1.0F, "the inner shadow's strength (inside the silhouette's and the cell's edge)"),
    KBG("composite", "inner_shadow_size", ishadow_size, comp_ishadow_size, 12.0F, 1.0F, 40.0F, "the inner shadow's depth (px of a 1080-line screen)"),
    KBG("composite", "inner_shadow_tint", ishadow_tint, comp_ishadow_tint, 0.5F, 0.0F, 1.0F, "the inner shadow's colour: 0 black .. 1 the shadow colour"),
    KC("composite", "inner_shadow_color", ishadow_color, CSS_LKS_PAL_DARK, "the inner shadow's colour (default: the palette's darkest)"),
    KC("composite", "tone_dark", tone_dark, CSS_LKS_PAL_DARK, "the tritone's dark end (default: the palette's darkest)"),
    KC("composite", "tone_mid", tone_mid, CSS_LKS_PAL_MID, "the tritone's middle (default: the background's accent)"),
    KC("composite", "tone_bright", tone_bright, CSS_LKS_PAL_BRIGHT, "the tritone's bright end (default: the palette's brightest)"),
    KST("tile", "gap", gap, cell_gap, 0.93F, 0.7F, 1.0F, "a cell's size inside its hexagon (1: no gap)"),
    KST("tile", "outline", outline_w, outline_w, 2.0F, 0.0F, 8.0F, "a filled cell's border width (px of a 1080-line screen)"),
    KST("tile", "empty_outline", empty_outline_w, empty_outline_w, 1.5F, 0.0F, 8.0F, "an empty cell's border width"),
    KST("tile", "outline_dim", outline_dim, outline_dim, 0.22F, 0.0F, 1.0F, "the border's alpha on an empty cell"),
    KST("tile", "outline_lit", outline_lit, outline_lit, 0.7F, 0.0F, 1.0F, "the border's alpha on a landed cell"),
    KC("tile", "border_color", border_color, CSS_LKS_PAL_FG, "the border's colour (default: the background's fg)"),
    KF("tile", "border_alpha", border_alpha, 1.0F, 0.0F, 1.0F, false, "x the border's alpha"),
    KST("tile", "slice_tint", slice_tint, slice_tint, 0.12F, 0.0F, 0.6F, "the slices layout's per-game tint under each cell (alpha)"),
    KF("tile", "outline_series", outline_series, 0.0F, 0.0F, 1.0F, false,
       "a landed cell's outline tinted by its series' colour (0 none, 1 all of it; cells of no known series stay plain)"),
    KC("tile", "fill_color", fill_color, CSS_LKS_PAL_PAPER, "a fill under the art (default: the background's paper)"),
    KF("tile", "fill_alpha", fill_alpha, 0.0F, 0.0F, 1.0F, false,
       "the fill's alpha (shows where the art is transparent: a baked cell with backdrop < 1, or official art)"),
    KF("tile", "backdrop", backdrop, 1.0F, 0.0F, 1.0F, true, "the baked cell's own backdrop (the figure's colours blurred): 0 leaves the figure alone"),
    KF("tile", "backdrop_dim", backdrop_dim, 0.78F, 0.0F, 1.5F, true, "the backdrop's brightness at the top"),
    KF("tile", "backdrop_fall", backdrop_fall, 0.30F, -0.5F, 1.0F, true, "how much darker the backdrop gets toward the bottom"),
    KF("tile", "backdrop_lift", backdrop_lift, 0.05F, 0.0F, 0.5F, true, "+ grey lifted into the backdrop"),
    KF("tile", "art_zoom", art_zoom, 1.0F, 0.5F, 2.0F, false, "x the art's size in its hexagon"),
    KF("tile", "glass", glass, 0.0F, 0.0F, 1.0F, false, "a glass sheen over the cell's top"),
    KF("tile", "top_pad", top_pad, 0.0F, 0.0F, 0.6F, false, "the cells' top half pulled in along their own up (up and left on tilted rows), x its height: room above each cell for its name"),
    KF("tile", "outline_fade", outline_fade, 0.0F, 0.0F, 0.95F, false, "the cells' outlines fade toward their top: transparent down to this share of a cell's height (0.5: its middle), a linear ramp to opaque at the bottom; 0 none"),
    KST("name", "size", name_size, name_scale, 1.0F, 0.3F, 2.0F, "x the cell names' size"),
    KF("name", "radius", name_radius, 1.02F, 0.5F, 1.4F, false, "the names' ring, x the cell's radius: 1.02 just outside the hexagon, about 0.66 with the letters' tops on its outline"),
    KE("name", "font", name_font, (f32)CSS_LOOK_FONT_RAJDHANI_BOLD, kCssLookFontNames, CSS_LOOK_FONT_COUNT,
       "the names' face (rajdhani_bold, the default: Rajdhani Bold; body: the UI face, Orbitron)"),
    KC("name", "color", name_color, CSS_LKS_PAL_FG, "the names' colour (default: the background's fg)"),
    KF("name", "alpha", name_alpha, 0.9F, 0.0F, 1.0F, false, "the names' alpha"),
    KE("name", "blend", name_blend, (f32)CSS_LOOK_BLEND_CONTRAST, kCssLookBlendNames, CSS_LOOK_BLEND_COUNT, "how the names' ink blends onto the art (the shadow stays normal)"),
    KC("name", "shadow_color", shadow_color, CSS_LKS_PAL_PAPER, "the names' shadow (default: the background's paper)"),
    KF("name", "shadow_alpha", shadow_alpha, 0.8F, 0.0F, 1.0F, false, "the shadow's alpha"),
    KF("name", "shadow_offset", shadow_offset, 0.09F, 0.0F, 0.4F, false, "the shadow's offset, x the cap height (at least a pixel)"),
    KE("name", "shadow_ring", shadow_ring, 1.0F, kRingNames, 3, "the shadow's copies: none, four diagonal, eight round"),
    KF("name", "shadow_blur", shadow_blur, 0.0F, 0.0F, 0.8F, false, "a soft shadow round each letter: its spread, x the cap height (0 none; shadow_alpha its strength)"),
    KF("name", "shadow_falloff", shadow_falloff, 1.5F, 0.3F, 4.0F, false, "how fast the soft shadow fades from the letter: 1 linear, higher a tighter core"),
    KF("name", "shadow_dx", shadow_dx, 0.0F, -0.5F, 0.5F, false, "the shadow dropped across the screen, x the cap height"),
    KF("name", "shadow_dy", shadow_dy, 0.0F, -0.5F, 0.5F, false, "the shadow dropped down the screen, x the cap height"),
    KF("name", "backing", backing, 0.0F, 0.0F, 1.0F, false, "a solid band behind each name: a slice of its ring as tall as the text and as long as its arc (its opacity; 0 none)"),
    KF("name", "backing_pad", backing_pad, 0.15F, 0.0F, 0.8F, false, "the band's margin round the text, x the cap height"),
    KC("name", "backing_color", backing_color, CSS_LKS_CONST, "the band's colour (default black)"),
    KE("name", "show", names, 1.0F, kOnOff, 2, "names on the cells"),
    KF("panel", "fill", panel_fill, 0.8F, 0.0F, 1.0F, false, "the players' hexagons' paper fill (alpha)"),
    KF("panel", "outline", panel_outline, 3.0F, 0.0F, 10.0F, false, "the players' hexagons' outline width"),
    KF("panel", "glow", panel_glow, 0.18F, 0.0F, 1.0F, false, "the players' hexagons' outer glow (alpha)"),
    KF("panel", "random_fill", random_fill, 0.82F, 0.0F, 1.0F, false, "the Random button's paper fill (alpha)"),
    // (added last: the keys' bits keep their places)
    KF("tile", "pop_shadow", pop_shadow, 1.0F, 0.0F, 1.0F, false, "a soft shadow under each pop-out's parts where they lie over other cells (the pop-out's own shape, blurred; none inside its own hexagon): its strength (0 none)"),
    KF("tile", "pop_shadow_size", pop_shadow_size, 20.0F, 2.0F, 60.0F, false, "the pop-out shadow's blur, in 1080-line pixels"),
    KF("tile", "pop_shadow_dx", pop_shadow_dx, 2.0F, -30.0F, 30.0F, false, "the pop-out shadow dropped across the screen, in 1080-line pixels"),
    KF("tile", "pop_shadow_dy", pop_shadow_dy, 7.0F, -30.0F, 30.0F, false, "the pop-out shadow dropped down the screen, in 1080-line pixels"),
    KC("tile", "pop_shadow_color", pop_shadow_color, CSS_LKS_CONST, "the pop-out shadow's colour (default black)"),
    KE("name", "backing_mode", backing_mode, 1.0F, kBackingNames, 2, "the band: a solid colour, or a cut-out of everything under it (portraits, pop-outs, shadows) showing the select screen's background, tinted by backing / backing_color when those are set"),
    KF("name", "backing_tint", backing_tint, 0.0F, 0.0F, 1.0F, false, "the cut-out band's tint, drawn over the background it shows (its opacity, in backing_color; 0 none). backing is the solid band's opacity alone, so a look written for the solid band does not tint the cut-out"),
    KF("tile", "pop_rim", pop_rim, 0.85F, 0.0F, 1.0F, false, "a tight light contour round each pop-out's parts (its opacity; 0 none): on a dark neighbour the shadow cannot show"),
    KF("tile", "pop_rim_size", pop_rim_size, 1.6F, 0.5F, 6.0F, false, "the contour's width, in 1080-line pixels"),
    KC("tile", "pop_rim_color", pop_rim_color, CSS_LKS_CONST, "the contour's colour (default white)"),
    KF("tile", "backing", cell_backing, 0.0F, 0.0F, 1.0F, false, "a solid hexagon behind each fighter's cell, wider than the cell, so the filled cells read as tiles on a busy background: its opacity (0 none)"),
    KF("tile", "backing_size", cell_backing_size, 8.0F, 0.0F, 40.0F, false, "how far the backing reaches past the cell's outline, in 1080-line pixels (x the cell's scale): wider than the gap between cells, it joins neighbours into one border"),
    KC("tile", "backing_color", cell_backing_color, CSS_LKS_CONST, "the backing's colour (default black)"),
    KE("roster", "on", roster_on, 0.0F, kOnOff, 2, "one region behind the whole roster: every grid hex (filled or empty) in a rectangle round the game columns, the gaps between them and the margins, the background inside it tinted"),
    KE("roster", "mode", roster_mode, 0.0F, kRosterModes, 2, "games: each game's columns toward that game's colour (the games page's), blended across the gaps; theme: the whole region toward one colour (color)"),
    KE("roster", "shape", roster_shape, 0.0F, kRosterShapes, 2, "hex: the region's outline follows the hexes (a staircase at the top and bottom); rect: a plain rectangle round the same cells"),
    KF("roster", "tint", roster_tint, 0.5F, 0.0F, 1.0F, false, "the region's strength: how far what is inside it goes toward the colour blended by blend_mode (0 none, 1 all of it)"),
    KC("roster", "color", roster_color, CSS_LKS_PAL_MID, "the theme mode's colour (default: the background's accent)"),
    KF("roster", "margin", roster_margin, 1.0F, 0.0F, 8.0F, false, "the region past the roster's leftmost and rightmost cells, in columns"),
    KF("roster", "pad", roster_pad, 0.0F, 0.0F, 4.0F, false, "the region past the roster's top and bottom cells, in rows"),
    KF("roster", "blend", roster_blend, 0.75F, 0.0F, 4.0F, false, "the games' colours blended over this many columns either side of the gap between two games (plus the gap itself)"),
    KF("roster", "soft", roster_soft, 0.0F, 0.0F, 80.0F, false, "the region's edge feathered outward over this many 1080-line pixels (0 hard)"),
    KF("roster", "line", roster_line, 0.0F, 0.0F, 12.0F, false, "a line along the region's edge, in the tint's colour: its width in 1080-line pixels (0 none)"),
    KF("roster", "line_alpha", roster_line_alpha, 0.8F, 0.0F, 1.0F, false, "the edge line's opacity"),
    KE("roster", "blend_mode", roster_bmode, 0.0F, kRosterBlends, CSS_ROSTER_BM_COUNT, "how the region's colour meets what is under it, mixed in by tint: normal (the colour over it, the original tint), hue (its hue only), color (hue and saturation), luminosity, saturation, multiply, screen, overlay, soft_light, hard_light, add, difference"),
    KE("roster", "window", roster_window, 0.0F, kRosterWindows, CSS_ROSTER_WIN_COUNT, "where the theme's masked background (theme.toml cell_window: Smash 4's, Ultimate's) shows through the grid: cells, the cells holding a fighter; region, every hex of this region (margin, pad; the rectangle with shape = rect), empty ones too, even with the region off; off, nowhere"),
    KE("roster", "layer", roster_layer, 0.0F, kRosterLayers, 2, "over: the region drawn over the masked background (its blend mode acts on it); under: under it (the windows cover the tint)"),
    KE("colors", "accent_game", accent_game, 0.0F, kAccentGames, 6, "the select screen's accent (the ready-to-fight bar, the TV, the Random button) as a game's own colour (the games page's); none: accent"),
    KC("colors", "accent", accent, CSS_LKS_PAL_MID, "the select screen's accent when accent_game is none (default: the background's accent)"),
    KF("panel", "emblem", emblem, 0.3F, 0.0F, 1.0F, false, "the chosen fighter's series emblem inside each player's box, in the port's colour: its opacity (0 none)"),
    KF("panel", "emblem_size", emblem_size, 1.0F, 0.2F, 1.5F, false, "the series emblem's size, x the box's shorter side"),
    KF("panel", "emblem_y", emblem_y, -0.08F, -0.5F, 0.5F, false, "the series emblem's middle moved down the box, x the box's height (negative: up)"),
    // (2026-12-29: the player colour's blend, the box's fill, the cursors)
    KE("panel", "glow_blend", glow_blend, 0.0F, kRosterBlends, CSS_ROSTER_BM_COUNT,
       "how the player colour's glows (the box's glow and lock glow, the hexes' hover glow and their hover and lock outlines) meet what is under them, mixed in by glow_strength: normal, hue, color, luminosity, saturation, multiply, screen, overlay, soft_light, hard_light, add, difference (screen and add light them up on a dark background; multiply, color or overlay deepen them over coloured parts of a light one)"),
    KF("panel", "glow_strength", glow_strength, 0.0F, 0.0F, 1.0F, false, "glow_blend's strength: 0 the plain player colour (the original), 1 the blend alone, between a mix of the two"),
    KF("panel", "glow_gain", glow_gain, 1.0F, 0.0F, 4.0F, false,
       "x the player colour's glows' opacity (the box's glow and lock glow, the hexes' hover glow and lock flash; 1 as they were): on a light background no blend mode can darken a faint glow, more opacity can"),
    KE("panel", "emblem_blend", emblem_blend, 0.0F, kRosterBlends, CSS_ROSTER_BM_COUNT, "how the series emblem meets the box under it, mixed in by emblem_strength (the same modes as glow_blend)"),
    KF("panel", "emblem_strength", emblem_strength, 0.0F, 0.0F, 1.0F, false, "emblem_blend's strength: 0 the plain tinted emblem (the original), 1 the blend alone"),
    KE("panel", "box_fill", box_fill, 0.0F, kBoxFills, CSS_BOX_FILL_COUNT,
       "the players' boxes' fill: paper, the background's paper at fill's opacity (the original); light, the background's brightest colour at box_alpha; color, box_color at box_alpha; none, no fill (the outline over what is under the box)"),
    { "panel", "box_color", CSS_LK_C, O(box_color), CSS_LKS_CONST, 0, { 1.0F, 1.0F, 1.0F }, 0, 1, NULL, false, "box_fill color's colour (default white)" },
    KF("panel", "box_alpha", box_alpha, 0.8F, 0.0F, 1.0F, false, "the light and color box fills' opacity"),
    KE("cursor", "shape", cursor_shape, (f32)CSS_CURSOR_TRIANGLE, kCursorShapes, CSS_CURSOR_COUNT,
       "the players' cursors: triangle, a plain filled triangle in the player's colour, its tip the point (2026-12-29); arrow, the arrow it was"),
    KF("cursor", "edge", cursor_edge, 2.2F, 0.0F, 6.0F, false, "the cursor's contrasting edge round its fill, in 1080-line pixels (0 none)"),
    KC("cursor", "edge_color", cursor_edge_color, CSS_LKS_CONST, "the cursor's edge colour (default black)"),
    KF("cursor", "locked_size", cursor_locked, 0.8F, 0.3F, 1.5F, false, "a player's cursor once their fighter is chosen, x its size before (0.6 until 2026-12-29: a small ghost)"),
    KE("cursor", "token_text", token_text, (f32)CSS_TOKEN_TEXT_BLACK, kTokenTexts, CSS_TOKEN_TEXT_COUNT,
       "the \"P1\" on the player's token (the disc on the cursor, the locked fighter's badge): black (the original), white, or auto, white on a light background and black on a dark one"),
};
const s32 kCssLookKeyCount = (s32)(sizeof kCssLookKeys / sizeof kCssLookKeys[0]);
_Static_assert(sizeof kCssLookKeys / sizeof kCssLookKeys[0] <= CSS_LOOK_MAX_KEYS, "CssLook.set holds a bit per key");

void css_style_default(CssStyle *st) { *st = (CssStyle){ 1.8F, 0.9F, 0.12F, 26.0F, 18.0F, 0.93F, 2.0F, 1.5F, 0.22F, 0.7F, 0.12F, 1.0F }; }

void *css_look_ptr(CssLook *l, const CssLookKey *k) { return (char *)l + k->off; }
const void *css_look_cptr(const CssLook *l, const CssLookKey *k) { return (const char *)l + k->off; }

static s32 key_floats(const CssLookKey *k) { return k->type == CSS_LK_C ? 3 : k->type == CSS_LK_G ? CSS_LOOK_GAMES : 1; }

static void key_default(CssLook *l, const CssLookKey *k)
{
    void *p = css_look_ptr(l, k);
    if (k->type == CSS_LK_E) *(s32 *)p = (s32)k->def[0];
    else memcpy(p, k->def, sizeof(f32) * (size_t)key_floats(k));
}

void css_look_default(CssLook *l)
{
    memset(l, 0, sizeof *l);
    for (s32 i = 0; i < kCssLookKeyCount; i++) key_default(l, &kCssLookKeys[i]);
    game_look_default(&l->game);
}

s32 css_look_find(const char *group, const char *name)
{
    for (s32 i = 0; i < kCssLookKeyCount; i++)
        if (!strcmp(kCssLookKeys[i].group, group) && !strcmp(kCssLookKeys[i].name, name)) return i;
    return -1;
}

void css_look_reset_key(CssLook *l, s32 k)
{
    if (k < 0 || k >= kCssLookKeyCount) return;
    key_default(l, &kCssLookKeys[k]);
    css_bits_put(&l->set, k, false);
}

void css_look_reset_group(CssLook *l, const char *group)
{
    for (s32 i = 0; i < kCssLookKeyCount; i++)
        if (!strcmp(kCssLookKeys[i].group, group)) css_look_reset_key(l, i);
}

static bool key_equal(const CssLook *a, const CssLook *b, const CssLookKey *k)
{
    return !memcmp(css_look_cptr(a, k), css_look_cptr(b, k), k->type == CSS_LK_E ? sizeof(s32) : sizeof(f32) * (size_t)key_floats(k));
}

bool css_look_equal(const CssLook *a, const CssLook *b)
{
    if (!css_bits_eq(&a->set, &b->set) || !game_look_equal(&a->game, &b->game)) return false;
    for (s32 i = 0; i < kCssLookKeyCount; i++)
        if (css_look_is_set(a, i) && !key_equal(a, b, &kCssLookKeys[i])) return false;
    return true;
}

void css_look_overlay(CssLook *base, const CssLook *over)
{
    for (s32 i = 0; i < kCssLookKeyCount; i++) {
        const CssLookKey *k = &kCssLookKeys[i];
        if (!css_look_is_set(over, i)) continue;
        memcpy(css_look_ptr(base, k), css_look_cptr(over, k), k->type == CSS_LK_E ? sizeof(s32) : sizeof(f32) * (size_t)key_floats(k));
        css_look_mark(base, i);
    }
}

void css_look_diff(const CssLook *eff, const CssLook *base, CssLook *out)
{
    css_look_default(out);
    for (s32 i = 0; i < kCssLookKeyCount; i++) {
        const CssLookKey *k = &kCssLookKeys[i];
        if (!css_look_is_set(eff, i)) continue;
        if (css_look_is_set(base, i) && key_equal(eff, base, k)) continue;
        memcpy(css_look_ptr(out, k), css_look_cptr(eff, k), k->type == CSS_LK_E ? sizeof(s32) : sizeof(f32) * (size_t)key_floats(k));
        css_look_mark(out, i);
    }
}

bool css_look_key_differs(const CssLook *a, const CssLook *b, s32 i)
{
    if (i < 0 || i >= kCssLookKeyCount) return false;
    if (css_look_is_set(a, i) != css_look_is_set(b, i)) return true;
    return css_look_is_set(a, i) && !key_equal(a, b, &kCssLookKeys[i]);
}

bool css_look_bake_equal(const CssLook *a, const CssLook *b)
{
    for (s32 i = 0; i < kCssLookKeyCount; i++) {
        const CssLookKey *k = &kCssLookKeys[i];
        if (!k->bake) continue;
        // (an unset key holds its constant: compare what applies)
        CssLook x, y;
        memcpy(css_look_ptr(&x, k), css_look_cptr(a, k), sizeof(f32) * (size_t)key_floats(k));
        memcpy(css_look_ptr(&y, k), css_look_cptr(b, k), sizeof(f32) * (size_t)key_floats(k));
        if (!css_look_is_set(a, i)) key_default(&x, k);
        if (!css_look_is_set(b, i)) key_default(&y, k);
        if (!key_equal(&x, &y, k)) return false;
    }
    return true;
}

u64 css_look_bake_hash(const CssLook *l)
{
    u64 h = 0xcbf29ce484222325ull;   // (FNV-1a over the values bake_equal compares)
    for (s32 i = 0; i < kCssLookKeyCount; i++) {
        const CssLookKey *k = &kCssLookKeys[i];
        if (!k->bake) continue;
        CssLook x;
        const size_t n = k->type == CSS_LK_E ? sizeof(s32) : sizeof(f32) * (size_t)key_floats(k);
        memcpy(css_look_ptr(&x, k), css_look_cptr(l, k), n);
        if (!css_look_is_set(l, i)) key_default(&x, k);
        const u8 *b = css_look_cptr(&x, k);
        h = (h ^ (u64)i) * 0x100000001b3ull;
        for (size_t j = 0; j < n; j++) h = (h ^ b[j]) * 0x100000001b3ull;
    }
    return h;
}

// --- the text ------------------------------------------------------------------------------------------------------

static void report(s32 *bad, char *err, size_t errlen, s32 line, const char *fmt, ...)
{
    if (!(*bad)++ && err && errlen) {
        char m[200];
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(m, sizeof m, fmt, ap);
        va_end(ap);
        snprintf(err, errlen, "line %d: %s", (int)line, m);
    }
}

static const char *skip_ws(const char *s)
{
    while (*s == ' ' || *s == '\t') s++;
    return s;
}

static bool parse_num(const char **s, f32 *out)
{
    char *e;
    errno = 0;
    float v = strtof(*s, &e);
    if (e == *s || errno) return false;
    *out = v;
    *s = e;
    return true;
}

static bool parse_hex(const char *s, size_t n, f32 c[3])
{
    if (n != 7 || s[0] != '#') return false;
    u32 v = 0;
    for (size_t i = 1; i < 7; i++) {
        char ch = s[i];
        u32 d = ch >= '0' && ch <= '9' ? (u32)(ch - '0') : ch >= 'a' && ch <= 'f' ? (u32)(ch - 'a' + 10) : ch >= 'A' && ch <= 'F' ? (u32)(ch - 'A' + 10) : 99;
        if (d > 15) return false;
        v = v << 4 | d;
    }
    c[0] = (f32)((v >> 16) & 255) / 255.0F, c[1] = (f32)((v >> 8) & 255) / 255.0F, c[2] = (f32)(v & 255) / 255.0F;
    return true;
}

// A value: true when it parsed for the key (written into l).
static bool parse_value(CssLook *l, const CssLookKey *k, const char *v)
{
    void *p = css_look_ptr(l, k);
    v = skip_ws(v);
    if (*v == '"') {   // a colour or an enum name
        const char *e = strchr(v + 1, '"');
        if (!e || *skip_ws(e + 1)) return false;
        size_t n = (size_t)(e - v - 1);
        if (k->type == CSS_LK_C) return parse_hex(v + 1, n, (f32 *)p);
        if (k->type != CSS_LK_E) return false;
        for (s32 i = 0; k->names[i]; i++)
            if (strlen(k->names[i]) == n && !strncmp(k->names[i], v + 1, n)) return *(s32 *)p = i, true;
        return false;
    }
    if (*v == '[') {   // per game, or a colour as three floats
        if (k->type != CSS_LK_G && k->type != CSS_LK_C) return false;
        const s32 want = key_floats(k);
        f32 t[CSS_LOOK_GAMES];
        const char *s = v + 1;
        for (s32 i = 0; i < want; i++) {
            s = skip_ws(s);
            if (!parse_num(&s, &t[i])) return false;
            s = skip_ws(s);
            if (i + 1 < want && *s++ != ',') return false;
        }
        s = skip_ws(s);
        if (*s == ',') s = skip_ws(s + 1);
        if (*s != ']' || *skip_ws(s + 1)) return false;
        memcpy(p, t, sizeof(f32) * (size_t)want);
        return true;
    }
    f32 x;
    const char *s = v;
    if (!parse_num(&s, &x) || *skip_ws(s)) return false;
    if (k->type == CSS_LK_F) return *(f32 *)p = x, true;
    if (k->type == CSS_LK_E && x == (f32)(s32)x && x >= k->lo && x <= k->hi) return *(s32 *)p = (s32)x, true;
    return false;
}

s32 css_look_parse(CssLook *l, const char *text, char *err, size_t errlen)
{
    s32 bad = 0, line = 0;
    const char *group = NULL;
    s32 game = -1;   // a [game.<game>] table's (meshlook.h)
    char gbuf[32];
    if (err && errlen) err[0] = 0;
    for (const char *s = text ? text : ""; *s;) {
        const char *eol = strchr(s, '\n');
        size_t n = eol ? (size_t)(eol - s) : strlen(s);
        char ln[512];
        line++;
        if (n >= sizeof ln) {
            report(&bad, err, errlen, line, "line too long");
            s += n + (eol ? 1 : 0);
            continue;
        }
        memcpy(ln, s, n);
        ln[n] = 0;
        s += n + (eol ? 1 : 0);
        // the comment (outside a quoted value), trailing space
        bool q = false;
        for (char *c = ln; *c; c++) {
            if (*c == '"') q = !q;
            else if (*c == '#' && !q) {
                *c = 0;
                break;
            }
        }
        for (size_t m = strlen(ln); m && (ln[m - 1] == ' ' || ln[m - 1] == '\t' || ln[m - 1] == '\r'); m--) ln[m - 1] = 0;
        const char *t = skip_ws(ln);
        if (!*t) continue;
        if (*t == '[') {
            const char *e = strchr(t, ']');
            size_t gn = e ? (size_t)(e - t - 1) : 0;
            group = NULL;
            if (!e || *skip_ws(e + 1) || gn >= sizeof gbuf) {
                report(&bad, err, errlen, line, "bad table header");
                continue;
            }
            memcpy(gbuf, t + 1, gn);
            gbuf[gn] = 0;
            game = game_look_game(gbuf);
            for (s32 g = 0; kCssLookGroups[g]; g++)
                if (!strcmp(kCssLookGroups[g], gbuf)) group = kCssLookGroups[g];
            if (!group && game < 0) report(&bad, err, errlen, line, "unknown table [%s]", gbuf);
            continue;
        }
        const char *eq = strchr(t, '=');
        if (!eq) {
            report(&bad, err, errlen, line, "expected key = value");
            continue;
        }
        char key[64];
        size_t kn = (size_t)(eq - t);
        while (kn && (t[kn - 1] == ' ' || t[kn - 1] == '\t')) kn--;
        if (!kn || kn >= sizeof key) {
            report(&bad, err, errlen, line, "bad key");
            continue;
        }
        memcpy(key, t, kn);
        key[kn] = 0;
        if (game >= 0) {
            if (game_look_find(key) < 0) report(&bad, err, errlen, line, "unknown key game.%s.%s", kGameLookGameKeys[game], key);
            else if (!game_look_parse_kv(&l->game, game, key, eq + 1)) report(&bad, err, errlen, line, "bad value for game.%s.%s", kGameLookGameKeys[game], key);
            continue;
        }
        if (!group) {
            report(&bad, err, errlen, line, "%s outside a known table", key);
            continue;
        }
        s32 k = css_look_find(group, key);
        if (k < 0) {
            if (!strcmp(group, "tile") && !strncmp(key, "face_", 5))   // (2026-10-03: moved to the pose studio)
                report(&bad, err, errlen, line, "tile.%s moved to portrait_bake.toml [global] crop_zoom / crop_offset (the pose studio)", key);
            else report(&bad, err, errlen, line, "unknown key %s.%s", group, key);
            continue;
        }
        if (!parse_value(l, &kCssLookKeys[k], eq + 1)) {
            report(&bad, err, errlen, line, "bad value for %s.%s", group, key);
            continue;
        }
        css_look_mark(l, k);
    }
    return bad;
}

typedef struct Buf { char *p; size_t n, cap; } Buf;
static void put(Buf *b, const char *fmt, ...)
{
    va_list ap, aq;
    va_start(ap, fmt);
    va_copy(aq, ap);
    int m = vsnprintf(NULL, 0, fmt, ap);
    va_end(ap);
    if (m >= 0 && b->n + (size_t)m + 1 > b->cap) {
        size_t c = b->cap ? b->cap * 2 : 1024;
        while (c < b->n + (size_t)m + 1) c *= 2;
        char *q = realloc(b->p, c);
        if (q) b->p = q, b->cap = c;
    }
    if (m >= 0 && b->n + (size_t)m + 1 <= b->cap) {
        vsnprintf(b->p + b->n, (size_t)m + 1, fmt, aq);
        b->n += (size_t)m;
    }
    va_end(aq);
}

// The shortest decimal that reads back as the same float.
// The shortest text that reads back as v, without an exponent where one isn't needed (180, not 1.8e+02).
static void num(char *t, size_t n, f32 v)
{
    for (int p = 1; p <= 9; p++) {
        snprintf(t, n, "%.*g", p, (double)v);
        if (strtof(t, NULL) == v && !strchr(t, 'e')) return;
    }
    snprintf(t, n, "%.9g", (double)v);
}

static u32 c8(f32 v) { return (u32)((v < 0.0F ? 0.0F : v > 1.0F ? 1.0F : v) * 255.0F + 0.5F); }

// The file's header (data/css/look.toml as shipped is it alone: the default look). (The [roster] table, added later, is in FRONTEND
// §3.13 "The roster region" and kCssLookKeys, not here: the header is the shipped file's text, which app_look checks.)
static const char kHeader[] =
    "# data/css/look.toml - the character select's look (FRONTEND 3.13 \"The look studio\", research/ui/look_studio.md).\n"
    "# Written by the look studio (smashengine --look-studio). A key left out keeps the select screen's own value: a\n"
    "# constant in the code, the background preset's (.bgp comp_*) or the style's; an empty file is the default look.\n"
    "#\n"
    "# Tables and keys (app/css/look.c kCssLookKeys has each one's range and meaning):\n"
    "#   [bake]       key fill ambient rim rim_power ao spec exposure saturation (x the light preset's), wrap outline knee (+)\n"
    "#   [grade]      saturation exposure key fill ambient rim outline spec ao wrap contrast sss skin bounce: [ssb64, melee, brawl, sm4sh, ultimate]\n"
    "#   [composite]  black white gamma brightness contrast grade duotone rim inner_shadow inner_shadow_size\n"
    "#                inner_shadow_tint inner_shadow_color tone_dark tone_mid tone_bright\n"
    "#   [tile]       gap outline empty_outline outline_dim outline_lit border_color border_alpha slice_tint outline_series fill_color\n"
    "#                fill_alpha backdrop backdrop_dim backdrop_fall backdrop_lift art_zoom glass top_pad outline_fade\n"
    "#   [name]       size radius font color alpha blend shadow_color shadow_alpha shadow_offset shadow_ring shadow_blur shadow_falloff\n"
    "#                shadow_dx shadow_dy backing backing_pad backing_color show\n"
    "#   [panel]      fill outline glow random_fill\n"
    "#   [game.ssb64] [game.melee] [game.brawl] [game.sm4sh] [game.ultimate]  each game's fighters, in the match and in\n"
    "#                its portraits (engine/render/meshlook.c kGameLookKeys): exposure contrast gamma saturation temperature\n"
    "#                tint black white key ambient ambient_color rim rim_color spec ao wrap lut lut_gain time\n"
    "# Values: numbers, \"#rrggbb\" colours, quoted names (font \"body\"|\"title\"|\"rajdhani\"|\"orbitron\"; blend \"normal\"|\"add\"|\n"
    "# \"multiply\"|\"screen\"|\"overlay\"|\"soft_light\"|\"difference\"; shadow_ring \"none\"|\"four\"|\"eight\"; show \"off\"|\"on\").\n";

char *css_look_write(const CssLook *l)
{
    Buf b = { 0 };
    put(&b, "%s", kHeader);
    for (s32 g = 0; kCssLookGroups[g]; g++) {
        bool head = false;
        for (s32 i = 0; i < kCssLookKeyCount; i++) {
            const CssLookKey *k = &kCssLookKeys[i];
            if (strcmp(k->group, kCssLookGroups[g]) || !css_look_is_set(l, i)) continue;
            if (!head) put(&b, "\n[%s]\n", k->group), head = true;
            const void *p = css_look_cptr(l, k);
            char t[32];
            switch (k->type) {
            case CSS_LK_F: num(t, sizeof t, *(const f32 *)p), put(&b, "%s = %s\n", k->name, t); break;
            case CSS_LK_C: {
                const f32 *c = p;
                put(&b, "%s = \"#%02x%02x%02x\"\n", k->name, c8(c[0]), c8(c[1]), c8(c[2]));
                break;
            }
            case CSS_LK_E: {
                s32 v = *(const s32 *)p;
                if (v >= 0 && v <= (s32)k->hi) put(&b, "%s = \"%s\"\n", k->name, k->names[v]);
                else put(&b, "%s = %d\n", k->name, (int)v);
                break;
            }
            case CSS_LK_G: {
                const f32 *v = p;
                put(&b, "%s = [", k->name);
                for (s32 j = 0; j < CSS_LOOK_GAMES; j++) num(t, sizeof t, v[j]), put(&b, "%s%s", j ? ", " : "", t);
                put(&b, "]\n");
                break;
            }
            }
        }
    }
    char *gt = game_look_write(&l->game);
    if (gt) put(&b, "%s", gt);
    free(gt);
    return b.p;
}

bool css_look_load(CssLook *l, const char *path, char *err, size_t errlen)
{
    css_look_default(l);
    if (err && errlen) err[0] = 0;
    FILE *f = fopen(path, "rb");
    if (!f) return true;   // no file: the default look
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *t = malloc((size_t)(n > 0 ? n : 0) + 1);
    size_t got = t && n > 0 ? fread(t, 1, (size_t)n, f) : 0;
    fclose(f);
    if (!t) return false;
    t[got] = 0;
    s32 bad = css_look_parse(l, t, err, errlen);
    free(t);
    return bad == 0;
}

bool css_look_save(const CssLook *l, const char *path, char *err, size_t errlen)
{
    char *t = css_look_write(l), tmp[1100];
    if (!t) return snprintf(err, errlen, "out of memory"), false;
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "wb");
    bool ok = f && fwrite(t, 1, strlen(t), f) == strlen(t);
    if (f) ok &= fclose(f) == 0;
    if (ok && rename(tmp, path) != 0) ok = false;
    if (!ok) snprintf(err, errlen, "%s: %s", path, strerror(errno)), remove(tmp);
    free(t);
    return ok;
}

// --- the resolution ------------------------------------------------------------------------------------------------

static f32 luma(const f32 *c) { return 0.2126F * c[0] + 0.7152F * c[1] + 0.0722F * c[2]; }

// A light's direction (x right, y up, z toward the viewer) turned about the vertical by `turn` degrees (+ toward the right)
// and tilted up by `tilt` (its elevation clamped short of straight up or down); 0 0 leaves it exactly as it is.
static void turn_dir(f32 d[3], f32 turn, f32 tilt)
{
    if (turn == 0.0F && tilt == 0.0F) return;
    const f32 rad = 3.14159265F / 180.0F;
    const f32 h = sqrtf(d[0] * d[0] + d[2] * d[2]);
    f32 az = atan2f(d[0], d[2]) + turn * rad, el = atan2f(d[1], h) + tilt * rad;
    const f32 lim = 89.0F * rad;
    el = el < -lim ? -lim : el > lim ? lim : el;
    const f32 len = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    d[0] = len * cosf(el) * sinf(az), d[1] = len * sinf(el), d[2] = len * cosf(el) * cosf(az);
}

void css_look_bake_light(const CssLook *k, BakeLight *l, s32 game)
{
    if (l->knee > 0.0F && game >= 0 && game < CSS_LOOK_GAMES) l->sat *= k->game_sat[game], l->exposure *= k->game_exp[game];
    const bool pg = game >= 0 && game < CSS_LOOK_GAMES;
    const f32 gk = pg ? k->game_key[game] : 1.0F, gf = pg ? k->game_fill[game] : 1.0F, ga = pg ? k->game_amb[game] : 1.0F,
              gr = pg ? k->game_rim[game] : 1.0F;
    if (k->fill2 > 0.0F) {   // the second fill: the preset's fill colour (before the look's x), its own direction
        const f32 g2 = pg ? k->game_fill2[game] : 1.0F;
        f32 d[3] = { k->fill2_dir[0], k->fill2_dir[1], k->fill2_dir[2] };
        const f32 dl = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        if (dl > 1e-4F)
            for (int i = 0; i < 3; i++) l->fill2_dir[i] = d[i] / dl, l->fill2_col[i] = l->fill_col[i] * k->fill2 * g2;
    }
    for (int i = 0; i < 3; i++) {
        l->key_col[i] *= k->key * gk, l->fill_col[i] *= k->fill * gf, l->rim_col[i] *= k->rim * gr;
        l->sky[i] *= k->ambient * k->sky * ga, l->ground[i] *= k->ambient * k->ground * ga;
    }
    turn_dir(l->key_dir, k->key_turn, k->key_tilt);
    turn_dir(l->fill_dir, k->fill_turn, k->fill_tilt);
    if (pg) l->face += k->game_face[game];
    l->rim_power *= k->rim_power;
    l->wrap += k->wrap;
    l->ao *= k->ao;
    l->spec *= k->spec;
    l->outline += k->outline;
    if (pg) {   // the game's own: x outline and spec, + wrap, the tone's contrast, the skin's scattering
        l->outline *= k->game_outline[game], l->spec *= k->game_spec[game], l->wrap += k->game_wrap[game];
        l->ao *= k->game_ao[game], l->bounce += k->game_bounce[game], l->skin += k->game_skin[game];
        l->sss += k->game_sss[game];
        if (l->knee > 0.0F) l->contrast *= k->game_contrast[game];
    }
    if (l->outline > 1.0F) l->outline = 1.0F;
    l->exposure *= k->exposure;
    l->sat *= k->saturation;
    if (l->knee > 0.0F && k->knee != 0.0F) {
        l->knee += k->knee;
        l->knee = l->knee < 0.05F ? 0.05F : l->knee > 0.99F ? 0.99F : l->knee;
    }
}

void css_look_palette(const BgParams *b, f32 dark[3], f32 mid[3], f32 bright[3])
{
    const f32 *cand[] = { b->bg0, b->bg1, b->ink0, b->ink1, b->ink2, b->light };
    const f32 *lo = cand[0], *hi = cand[0];
    for (size_t i = 0; i < sizeof cand / sizeof cand[0]; i++) {
        if (luma(cand[i]) < luma(lo)) lo = cand[i];
        if (luma(cand[i]) > luma(hi)) hi = cand[i];
    }
    memcpy(dark, lo, sizeof(f32) * 3), memcpy(mid, b->accent, sizeof(f32) * 3), memcpy(bright, hi, sizeof(f32) * 3);
}

void css_look_resolve(const CssLook *in, const BgParams *b, const CssStyle *st, CssLook *out)
{
    *out = *in;
    f32 pal[3][3];
    if (b) css_look_palette(b, pal[0], pal[1], pal[2]);
    for (s32 i = 0; i < kCssLookKeyCount; i++) {
        const CssLookKey *k = &kCssLookKeys[i];
        if (css_look_is_set(in, i)) continue;
        f32 *p = css_look_ptr(out, k);
        switch (k->src) {
        case CSS_LKS_CONST: key_default(out, k); break;
        case CSS_LKS_BG: *p = b ? *(const f32 *)((const char *)b + k->src_off) : k->def[0]; break;
        case CSS_LKS_STYLE: *p = st ? *(const f32 *)((const char *)st + k->src_off) : k->def[0]; break;
        case CSS_LKS_PAL_DARK: if (b) memcpy(p, pal[0], sizeof pal[0]); break;
        case CSS_LKS_PAL_MID: if (b) memcpy(p, pal[1], sizeof pal[1]); break;
        case CSS_LKS_PAL_BRIGHT: if (b) memcpy(p, pal[2], sizeof pal[2]); break;
        case CSS_LKS_PAL_FG: if (b) memcpy(p, b->fg, sizeof b->fg); break;
        case CSS_LKS_PAL_PAPER: if (b) memcpy(p, b->paper, sizeof b->paper); break;
        }
    }
}
