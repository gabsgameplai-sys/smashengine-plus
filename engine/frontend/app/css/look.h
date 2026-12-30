// look.h — the character select's look (FRONTEND §3.13 "The look studio"; research/ui/look_studio.md): every knob
// between a fighter's baked layers and the pixels on the select screen that isn't synced, in one table, and the look
// file (data/css/look.toml) that sets them. Local presentation only: nothing here enters the session or netplay.
//
// A look is sparse. Each key is either set (in the file, or edited in the look studio) or not; a key that isn't set
// keeps what the select screen did before the look file existed: a constant in the code, the background preset's
// value (.bgp comp_*), the style's (data/css/style.txt, CssStyle) or a colour taken from the background's palette. So
// an empty or missing file is today's look exactly. css_look_resolve fills in the unset keys for a background and a
// style; the drawing code reads the resolved look.
//
// The pipeline, in the order it applies (the doc's diagram):
//   bake    the bake's layers lit and toned (app/bakedart.c's composite, once per light / look change, from the cache)
//   grade   the per-game saturation and exposure on top (bakeport_light_game's table)
//   tile    (bake-time part) the cell's own backdrop behind the figure, when the cell texture is made
//   composite  the select screen's shader over the background (css/draw.c): levels, brightness and contrast, the
//           grade onto the palette's tritone, the duotone, the inner shadow, the rim from the blurred background
//   tile    the hexagon: the slice tint, a fill under the art, the art's size, a glass sheen over it, the border
//   name    the cell's name: font, size, colour, blend mode, the shadow ring
//   panel   the players' hexagons and the Random button's fill, outline and glow
//
// Pure C, no GL: the parse and write are tested headless (app/tests/look.c).
#pragma once
#include <stdbool.h>
#include <stddef.h>

#include "meshlook.h"   // the per-game look ([game.<game>] tables)
#include "sm_types.h"

// One bit per key (kCssLookKeys order): CSS_LOOK_MAX_KEYS bits, four words (the table outgrew 128 keys on 2026-12-29).
#define CSS_LOOK_MAX_KEYS 256
typedef struct CssLookBits { unsigned long long w[CSS_LOOK_MAX_KEYS / 64]; } CssLookBits;
static inline bool css_bits_get(const CssLookBits *b, int k) { return (b->w[k >> 6] >> (k & 63) & 1u) != 0; }
static inline void css_bits_put(CssLookBits *b, int k, bool on)
{
    const unsigned long long m = 1ull << (k & 63);
    b->w[k >> 6] = on ? b->w[k >> 6] | m : b->w[k >> 6] & ~m;
}
static inline bool css_bits_any(const CssLookBits *b)
{
    unsigned long long a = 0;
    for (int i = 0; i < CSS_LOOK_MAX_KEYS / 64; i++) a |= b->w[i];
    return a != 0;
}
static inline bool css_bits_eq(const CssLookBits *a, const CssLookBits *b)
{
    for (int i = 0; i < CSS_LOOK_MAX_KEYS / 64; i++)
        if (a->w[i] != b->w[i]) return false;
    return true;
}
static inline int css_bits_count(const CssLookBits *b)
{
    int n = 0;
    for (int i = 0; i < CSS_LOOK_MAX_KEYS / 64; i++) n += __builtin_popcountll(b->w[i]);
    return n;
}

#ifdef __cplusplus
extern "C" {
#endif

struct BgParams;

// The view's local style knobs (cssui.cpp's "Style" section; saved to data/css/style.txt): presentation only,
// never synced. The lattice itself (cell aspect, lens size and lean, hover) is synced: csslattice.h. The look's
// tile and name keys that say "style" default to these.
typedef struct CssStyle {
    f32 trans_in_s, trans_out_s;   // the in / out transition, seconds
    f32 land_w;                    // how long each character's landing takes, in transition time (0..1)
    f32 lens_follow, lens_fade;    // the lens's easing rates (per second): following the cursor, growing/shrinking
    f32 cell_gap;                  // a cell's inset inside its hexagon (1 = no gap)
    f32 outline_w, empty_outline_w;// cell outlines, in 1080-line pixels
    f32 outline_dim, outline_lit;  // the outline's grey from an empty to a landed cell
    f32 slice_tint;                // the slices layout's per-game tint (alpha)
    f32 name_scale;                // the cell names' size
} CssStyle;

// The style's defaults (g_css_style's initial values, cssview.c).
void css_style_default(CssStyle *s);

#define CSS_LOOK_GAMES 5           // the per-game grade: SSB64, Melee, Brawl, Smash 4, Ultimate

enum { CSS_LOOK_FONT_BODY, CSS_LOOK_FONT_TITLE, CSS_LOOK_FONT_RAJDHANI, CSS_LOOK_FONT_ORBITRON, CSS_LOOK_FONT_RAJDHANI_BOLD, CSS_LOOK_FONT_COUNT };
enum {
    CSS_LOOK_BLEND_NORMAL,
    CSS_LOOK_BLEND_ADD,
    CSS_LOOK_BLEND_MULTIPLY,
    CSS_LOOK_BLEND_SCREEN,
    CSS_LOOK_BLEND_OVERLAY,
    CSS_LOOK_BLEND_SOFT_LIGHT,
    CSS_LOOK_BLEND_DIFFERENCE,
    CSS_LOOK_BLEND_CONTRAST,       // black or white, whichever is furthest from the luminance under the letter (no mid-grey dead zone)
    CSS_LOOK_BLEND_FURTHEST,       // per channel, the end (0 or 1) furthest from what is under the letter
    CSS_LOOK_BLEND_COUNT
};
// The roster region's blend modes ([roster] blend_mode; draw.c dr_blend_begin): the colour c over what is under it d, then mixed in by the
// strength (tint). normal: c (an alpha mix: the region's original tint); hue, color, luminosity: the separable-free modes of the W3C
// compositing spec (hue: c's hue at d's saturation and luminosity; color: c's hue and saturation at d's luminosity; luminosity: d's hue
// and saturation at c's luminosity); the rest per channel as in any editor. Modes past normal read the picture so far (SDL_GPU only;
// the GL backend draws them as normal).
enum {
    CSS_ROSTER_BM_NORMAL,
    CSS_ROSTER_BM_HUE,
    CSS_ROSTER_BM_COLOR,
    CSS_ROSTER_BM_LUMINOSITY,
    CSS_ROSTER_BM_SATURATION,
    CSS_ROSTER_BM_MULTIPLY,
    CSS_ROSTER_BM_SCREEN,
    CSS_ROSTER_BM_OVERLAY,
    CSS_ROSTER_BM_SOFT_LIGHT,
    CSS_ROSTER_BM_HARD_LIGHT,
    CSS_ROSTER_BM_ADD,
    CSS_ROSTER_BM_DIFFERENCE,
    CSS_ROSTER_BM_COUNT
};
// The player box's fill ([panel] box_fill): the background's paper at panel fill (the original), the palette's brightest at box_alpha, box_color at
// box_alpha, or none (the box's outline over whatever is under it).
enum { CSS_BOX_FILL_PAPER, CSS_BOX_FILL_LIGHT, CSS_BOX_FILL_COLOR, CSS_BOX_FILL_NONE, CSS_BOX_FILL_COUNT };
// The cursor's shape ([cursor] shape) and its token's text colour ([cursor] token_text).
enum { CSS_CURSOR_TRIANGLE, CSS_CURSOR_ARROW, CSS_CURSOR_COUNT };
enum { CSS_TOKEN_TEXT_BLACK, CSS_TOKEN_TEXT_WHITE, CSS_TOKEN_TEXT_AUTO, CSS_TOKEN_TEXT_COUNT };
// The masked background's extent ([roster] window): the cells holding a fighter (the original), the roster region's hexes (every cell in its
// rectangle, empty ones and the gaps between them included; with the region's rect shape, its rectangle), or none.
enum { CSS_ROSTER_WIN_CELLS, CSS_ROSTER_WIN_REGION, CSS_ROSTER_WIN_OFF, CSS_ROSTER_WIN_COUNT };

typedef struct CssLook {
    // [bake] relative to the light preset (--portrait-light): x or + on the preset's values
    f32 key, fill, ambient, rim, rim_power, wrap, ao, spec, outline, exposure, saturation, knee;
    f32 fill2, fill2_dir[3];       // a second fill (x the preset's fill colour; 0 none) and its direction
    f32 sky, ground;               // x the ambient's sky (above) and ground (below) halves, on top of ambient
    f32 key_turn, key_tilt;        // the key's direction turned about the vertical (+ toward the right) and tilted
    f32 fill_turn, fill_tilt;      // up (+), in degrees; the fill's the same (0 0: the preset's direction)
    // [grade] per game (CSS_LOOK_GAMES): the preset's saturation and exposure x these (presets with a knee)
    f32 game_sat[CSS_LOOK_GAMES], game_exp[CSS_LOOK_GAMES];
    // [grade] per game, the studio rig's light: x the key, fill, ambient and baked rim, on top of the [bake] factors
    f32 game_key[CSS_LOOK_GAMES], game_fill[CSS_LOOK_GAMES], game_amb[CSS_LOOK_GAMES], game_rim[CSS_LOOK_GAMES];
    // [grade] per game: x the outline, the highlight layer and the occlusion, + the wrap, the tone's contrast, the
    // skin's scattering
    f32 game_outline[CSS_LOOK_GAMES], game_spec[CSS_LOOK_GAMES], game_ao[CSS_LOOK_GAMES], game_wrap[CSS_LOOK_GAMES];
    f32 game_contrast[CSS_LOOK_GAMES], game_sss[CSS_LOOK_GAMES], game_skin[CSS_LOOK_GAMES], game_bounce[CSS_LOOK_GAMES];
    // [grade] per game: x the second fill, the face's softening (skin regions, BakeLight.face)
    f32 game_fill2[CSS_LOOK_GAMES], game_face[CSS_LOOK_GAMES];
    // [composite] (draw.c DrComposite): unset = the background preset's comp_*; colours unset = from the palette
    f32 black, white, gamma, brightness, contrast, grade, duotone, comp_rim, ishadow, ishadow_size, ishadow_tint;
    f32 ishadow_color[3], tone_dark[3], tone_mid[3], tone_bright[3];
    // [tile]
    f32 gap, outline_w, empty_outline_w, outline_dim, outline_lit, slice_tint, outline_series;
    f32 border_color[3], border_alpha;
    f32 fill_color[3], fill_alpha;
    f32 backdrop, backdrop_dim, backdrop_fall, backdrop_lift;   // the baked cell's own backdrop (bakedart's downsample)
    f32 art_zoom, glass;
    f32 top_pad;                   // the cells' top pulled in along their own up (up and left on tilted rows): room for the names, x the half height
    f32 pop_shadow, pop_shadow_size, pop_shadow_dx, pop_shadow_dy;   // a pop-out's shadow over the cells it stands on: strength, blur, drop (1080-line px)
    f32 pop_shadow_color[3];
    f32 pop_rim, pop_rim_size, pop_rim_color[3];   // the tight contour round a pop-out (opacity, width in 1080-line px, colour): it shows on a dark neighbour where the shadow cannot
    f32 outline_fade;              // the cells' outlines faded toward their top: transparent down to this much of a cell's height, then a ramp to opaque (0 none)
    f32 cell_backing, cell_backing_size, cell_backing_color[3];   // a solid hexagon behind each fighter's cell, wider than it: a border round the filled cells (opacity, width in 1080-line px, colour)
    // [name]
    f32 name_size;
    f32 name_radius;               // the names' ring, x the cell's radius (1.02 outside the hexagon; about 0.66 with the letters' tops on its outline)
    s32 name_font;                 // CSS_LOOK_FONT_*
    f32 name_color[3], name_alpha;
    s32 name_blend;                // CSS_LOOK_BLEND_*
    f32 shadow_color[3], shadow_alpha, shadow_offset;
    s32 shadow_ring;               // 0 none, 1 four diagonal offsets (today), 2 eight
    f32 shadow_blur, shadow_falloff;   // a soft shadow round each letter: its spread (x the cap height; 0 none) and how fast it fades (1 linear)
    f32 shadow_dx, shadow_dy;      // the shadow dropped (screen x and y, x the cap height; 0 0 centred)
    f32 backing, backing_pad;      // a solid band behind the name: a slice of its ring, the text's height and arc (opacity; 0 none) and its margin (x the cap height)
    f32 backing_color[3];
    s32 backing_mode;              // 0 a solid band, 1 a cut-out showing the background
    f32 backing_tint;              // the cut-out band's own tint (opacity; 0 none)
    s32 names;                     // 0: no names on the cells
    // [panel]
    f32 panel_fill, panel_outline, panel_glow, random_fill;
    // [roster]: one region behind the whole roster (every grid hex in a rectangle round the game columns, the gaps and the
    // margins), the background inside it tinted toward each game's colour (or one colour); cssview.c draw_roster
    s32 roster_on;                 // 0 off
    s32 roster_mode;               // 0 each game's colour across its columns (blended over the gaps), 1 one colour (roster_color)
    s32 roster_shape;              // 0 the hexes' own staircase outline, 1 a plain rectangle
    f32 roster_tint;               // the tint's strength (0 none, 1 the colour alone)
    f32 roster_color[3];           // mode 1's colour (default: the background's accent)
    f32 roster_margin, roster_pad; // the region past the roster's outermost cells: columns to the left and right, rows above and below
    f32 roster_blend;              // the games' colours blended over this many columns either side of a gap's middle (plus the gap)
    f32 roster_soft;               // the region's edge feathered over this many 1080-line pixels (0 hard)
    f32 roster_line, roster_line_alpha;   // a line along the region's edge: width in 1080-line pixels (0 none), opacity
    s32 roster_bmode;              // CSS_ROSTER_BM_*: how the colour meets what is under it (tint its strength); 0 normal, today's alpha over
    s32 roster_window;             // CSS_ROSTER_WIN_*: the extent of the masked background (theme.toml cell_window) shown through the grid
    s32 roster_layer;              // 0 the region over the masked background (its blend acts on it), 1 under it (the windows cover the tint)
    // [colors]: the select screen's own accent (the ready-to-fight bar, the TV, the Random button's "?" and stripes), in place of the
    // background preset's accent: a game's colour (css_game_accent) or a colour of its own
    s32 accent_game;               // 0 none, else 1 + the game (ssb64, melee, brawl, sm4sh, ultimate): that game's colour
    f32 accent[3];                 // with accent_game none: the accent (default: the background's)
    // [panel] (added after [colors]: the keys' bits keep their places): the chosen fighter's series emblem inside each player's box
    // (FRONTEND §3.13 "Series emblems"), tinted the port's colour
    f32 emblem, emblem_size, emblem_y;   // its opacity (0 none), its size (x the box's shorter side), its middle's offset down the box (x its height)
    // [panel] (2026-12-29): the player colour's glows (the box's, the hexes' hover and lock rings) and the series emblem blended onto what is
    // under them (CSS_ROSTER_BM_*, strength 0: the plain colour as before, 1: the blend alone); the box's fill
    s32 glow_blend, emblem_blend;
    f32 glow_strength, emblem_strength;
    f32 glow_gain;                 // x the player colour's glows' opacity (1: as they were)
    s32 box_fill;                  // CSS_BOX_FILL_*: the box's paper (panel_fill's alpha, today's), a light fill, box_color, none
    f32 box_color[3], box_alpha;   // the colour fill's colour, and the light and colour fills' opacity
    // [cursor] (2026-12-29): the players' cursors
    s32 cursor_shape;              // CSS_CURSOR_*: a filled triangle (the default) or the arrow it was
    f32 cursor_edge, cursor_edge_color[3];   // its contrasting edge: width (1080-line px; 0 none) and colour
    f32 cursor_locked;             // a locked player's cursor, x the free one's size (0.6 until 2026-12-29)
    s32 token_text;                // CSS_TOKEN_TEXT_*: the "P1" on the player's token: black, white, or by the background's brightness
    CssLookBits set;               // bit per key (kCssLookKeys order): set by the file or an edit
    GameLook game;                 // [game.<game>]: each game's fighters in the match and its portraits (meshlook.h)
} CssLook;

typedef enum { CSS_LK_F, CSS_LK_C, CSS_LK_E, CSS_LK_G } CssLookType;   // float, colour (3), enum (s32), per game (5)
// Where an unset key's value comes from.
typedef enum {
    CSS_LKS_CONST,                 // the table's default
    CSS_LKS_BG,                    // the background preset (BgParams, src_off)
    CSS_LKS_STYLE,                 // the style (CssStyle, src_off)
    CSS_LKS_PAL_DARK,              // the palette's darkest (the composite's tritone, as draw.c always took it)
    CSS_LKS_PAL_MID,               // its accent
    CSS_LKS_PAL_BRIGHT,            // its brightest
    CSS_LKS_PAL_FG,                // the CSS's lines and type colour (BgParams.fg)
    CSS_LKS_PAL_PAPER,             // its paper (BgParams.paper)
} CssLookSrc;

typedef struct CssLookKey {
    const char *group, *name;
    CssLookType type;
    size_t off;                    // in CssLook
    CssLookSrc src;
    size_t src_off;                // in BgParams or CssStyle
    f32 def[CSS_LOOK_GAMES];       // CSS_LKS_CONST: the default (an enum's as a float)
    f32 lo, hi;                    // the studio's slider range (an enum: 0 .. count - 1)
    const char *const *names;      // an enum's value names (NULL-terminated)
    bool bake;                     // applied when the portraits are composited (a change composites them again)
    const char *help;
} CssLookKey;

extern const CssLookKey kCssLookKeys[];
extern const s32 kCssLookKeyCount;
// A game's colour (0 ssb64 .. 4 ultimate; the games page, the slices layout's labels, the roster region, the game themes' accent):
// a hue per game at saturation 0.55, value 0.95. Out of range: SSB64's.
void css_game_accent(s32 game, f32 rgb[3]);
extern const char *const kCssLookGroups[];          // "bake", "grade", "composite", "tile", "name", "panel", "roster", "colors", "cursor", NULL
extern const char *const kCssLookGroupTitles[];     // the studio's headers, in that order
extern const char *const kCssLookFontNames[];       // "body", "title", "rajdhani", "orbitron", "rajdhani_bold", NULL
extern const char *const kCssLookBlendNames[];      // "normal", "add", "multiply", "screen", "overlay", "soft_light", "difference", "contrast", "furthest", NULL

// Every key unset (the constants in place; the other sources resolve later).
void css_look_default(CssLook *l);
void *css_look_ptr(CssLook *l, const CssLookKey *k);
const void *css_look_cptr(const CssLook *l, const CssLookKey *k);
s32 css_look_find(const char *group, const char *name);   // index in kCssLookKeys, -1
static inline bool css_look_is_set(const CssLook *l, s32 k) { return css_bits_get(&l->set, k); }
static inline void css_look_mark(CssLook *l, s32 k) { css_bits_put(&l->set, k, true); }   // key k counts as set (its value as it stands)
// Unset every key of a group (its values back to the constants): the studio's "reset to default".
void css_look_reset_group(CssLook *l, const char *group);
void css_look_reset_key(CssLook *l, s32 k);
// Whether two looks set the same keys to the same values (unset keys' values don't count).
bool css_look_equal(const CssLook *a, const CssLook *b);
// A theme's overrides (FRONTEND 3.13 "Per-theme look"): overlay copies the keys `over` sets onto `base` (the [game.*]
// tables stay base's); diff makes the sparse look of the keys `eff` sets that `base` doesn't set or sets differently;
// key_differs: whether key i is set differently in the two (set in one only, or two values).
void css_look_overlay(CssLook *base, const CssLook *over);
void css_look_diff(const CssLook *eff, const CssLook *base, CssLook *out);
bool css_look_key_differs(const CssLook *a, const CssLook *b, s32 i);
// Whether two looks agree on every key applied at composite time (the bake's light and grade, the cell's backdrop).
bool css_look_bake_equal(const CssLook *a, const CssLook *b);
// A hash of those keys' values (equal under css_look_bake_equal: the same hash), for the baked portraits' cell cache.
u64 css_look_bake_hash(const CssLook *l);

// The text (TOML: [group] tables of key = value; numbers, "#rrggbb" colours, quoted enum names, [a, b, ...] per
// game). Unknown keys and bad values are reported in err (the first) and skipped; the rest still applies. Returns
// the number of problems (0: clean). An empty text is the default look.
s32 css_look_parse(CssLook *l, const char *text, char *err, size_t errlen);
// The file as a save writes it: a header, then only the set keys, group by group in the table's order (malloc'd).
char *css_look_write(const CssLook *l);
// Read a file (missing: the default look, true); false and err on a problem (what parsed still applies).
bool css_look_load(CssLook *l, const char *path, char *err, size_t errlen);
bool css_look_save(const CssLook *l, const char *path, char *err, size_t errlen);

// The bake light the look asks for (app/bakedart.c's composite, portraitbake --look): on a preset
// (bakeport_light_preset), the game's grade from the look's [grade] table (presets with a knee), then the [bake]
// factors (all 1 and 0 by default: the preset as it is).
struct BakeLight;
void css_look_bake_light(const CssLook *k, struct BakeLight *l, s32 game);

// The palette the composite grades onto (draw.c's tritone): the darkest and brightest of the background's ground,
// ink and light colours, and its accent between. (cssview.c's composite_setup, as it always chose them.)
void css_look_palette(const struct BgParams *b, f32 dark[3], f32 mid[3], f32 bright[3]);
// Every key's value as the screen uses it: the set keys as they are, the others from their source (b and st; NULL
// leaves those as the constants).
void css_look_resolve(const CssLook *in, const struct BgParams *b, const CssStyle *st, CssLook *out);

#ifdef __cplusplus
}
#endif
