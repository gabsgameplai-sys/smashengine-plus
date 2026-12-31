// csslayout.h — the select screen's layout tunes by game set (csslattice.h CssTune), kept in data/css/layout.toml:
//
//   # one table per set of games: the game keys joined by "+", in ssb64, melee, brawl, sm4sh, ultimate order
//   [melee]
//   aspect = 0.62      # a cell's width over its height (0.875 by default)
//   r_max = 20         # the largest cell circumradius (UI units; 11.59 by default)
//   wing_h = 27        # the players' row of boxes' height (UI units; 32 with one or two games)
//   wing_view_h = 48   # the fighter render in each box: its square frame's side (UI units; 64 with one or two games),
//                      #   the feet on the box's bottom, the fighter standing up out of a shorter box
//   span0 = 0          # the roster's horizontal span (fractions of the width)
//   span1 = 1
//   area_h = 1         # the roster's share of the height above the players' row
//   center = 0         # 1: a narrower roster centred in its span
//   tilt = -1          # -1 automatic, 0 level, 10 tilted
//   mii_slow = 0.5     # a cursor over its Mii's four loadout boxes moves at this share of its speed (1: no slowing; synced)
//   frame_zoom = 0.85  # the portraits' framing in this layout, on top of portrait_bake.toml's crops (composite-time, presentation
//   frame_x = 0        #   only): the cell crop's zoom x this (< 1 shows more of the fighter), its offset + these (fractions of
//   frame_y = 0.05     #   the crop, y down: > 0 shows more below, the upper body moving up into the cell)
//
//   wing_frame = "hex" # the players' fighters (presentation only): "stand" (the default) standing out of their boxes, "hex" in a
//   hex_size = 0.625   #   hexagon window framed waist-up (csslattice.h css_hex_framing): its height over the standing frame's side
//   hex_zoom = 1.1     #   (css_wing_frame), and its framing's zoom-out x this on top of the figure rule's (1: head to hips)
//
//   [melee.mario]      # one fighter's framing in that layout, composed with the table's (zoom x, offsets +)
//   zoom = 0.9
//   y = 0.02
//   hex_zoom = 1.1     # ... and in the hexagon window: its zoom-out x this, moved by hex_x, hex_y (fractions of the window, y down)
//   hex_y = -0.05
//
//   [team.brawl]       # the 3D preview's team in one game (app/models.h "The team preview"): where the others of a group
//   poke_a_x = -0.45   #   sharing a cell stand while the picked one poses in front. Keys <place>_x, _y, _z (the group's unit:
//   trainer_z = -1.2   #   a grown-up's height; +z towards the camera) and <place>_yaw (degrees) for the places partner
//                      #   (Pyra's or Mythra's), poke_a, poke_b (the two Pokemon not picked) and trainer. Presentation only
//
// A key left out keeps its default. The table is handed to the lattice (css_tune_set) whenever it changes; a content built after
// that takes it. Presentation tooling (the pose studio's layout lab edits it), but the lattice is synced: peers must share the file.
#pragma once
#include <stdbool.h>
#include "sm_types.h"
#include "csslattice.h"

// Read the file (data/css/layout.toml when path is NULL); a missing file is an empty table. False on a parse error (logged).
bool csslayout_load(const char *path);
// Write the table back (to the path it was read from).
bool csslayout_save(void);
const char *csslayout_path(void);
// The override for exactly these games (bit per game): true and *out when there is one.
bool csslayout_get(u32 games, CssTune *out);
// Set or remove the override for these games (the lattice's table follows at once; not saved).
void csslayout_put(u32 games, const CssTune *t);
void csslayout_remove(u32 games);
// The portraits' framing (presentation only): a cell crop's zoom factor and offset added.
typedef struct CssFrame {
    f32 zoom, x, y;
} CssFrame;
#define CSS_FRAME_FIGHTERS 160
#define CSS_FRAME_FLAT_ZOOM 0.8F   // the default framing's zoom with one or two games (the level rows' taller cells)
// The framing a fighter's cell takes in the layout of these games: the table's (or the set's default: zoom CSS_FRAME_FLAT_ZOOM with
// one or two games, else none), composed with the fighter's.
void csslayout_frame(u32 games, const char *id, CssFrame *out);
// The table's own framing (id NULL) or one fighter's, as set: false (and the identity) when none is.
bool csslayout_frame_get(u32 games, const char *id, CssFrame *out);
// Set it (an identity framing removes a fighter's); the table is made if there is none. Not saved.
void csslayout_frame_put(u32 games, const char *id, const CssFrame *f);
// Bumped whenever a framing changes (bakedart crops its cells again).
u32 csslayout_frame_gen(void);

// The players' fighters in the wings (FRONTEND §3.13 "The wings' hexagon window"; presentation only, not synced): standing out of
// their boxes, or framed waist-up in a hexagon window. The table's keys wing_frame, hex_size, hex_zoom.
typedef struct CssWingHex {
    bool hex;    // wing_frame = "hex" (false: "stand")
    f32 size;    // the hexagon's height over css_wing_frame (the standing fighter's frame's side): CSS_WING_HEX_SIZE
    f32 zoom;    // the framing's zoom-out x this, on top of the figure rule's (css_hex_framing's zoom_mul; above 1 more of the fighter)
} CssWingHex;
#define CSS_WING_HEX_SIZE 0.625F   // (the standing fighter's height, BAKE_FRAME_FILL_H / 2: the window covers the roster no more than it did)
#define CSS_WING_HEX_ZOOM 1.0F
// The layout's for these games (the defaults when its table sets none). $SM_CSS_WING_FRAME = hex | stand overrides the mode (screenshots).
void csslayout_wing_hex(u32 games, CssWingHex *out);
// Set it (the table is made if there is none). Not saved.
void csslayout_wing_hex_put(u32 games, const CssWingHex *w);
// A fighter's own framing in the hexagon window (its table's hex_zoom, hex_x, hex_y: zoom x, offsets +): false (and the identity) when
// none is set; put: an identity removes it.
bool csslayout_hex_frame_get(u32 games, const char *id, CssFrame *out);
void csslayout_hex_frame_put(u32 games, const char *id, const CssFrame *f);

// The team places (the [team.<game>] tables): a game's, set ones into out (bit per place set; the others left as they are).
#define CSS_TEAM_PLACES 4   // partner, poke_a, poke_b, trainer (models.h MODELS_TEAM_*'s order)
extern const char *const kCssTeamPlaces[CSS_TEAM_PLACES];
u32 csslayout_team_get(s32 game, f32 out[CSS_TEAM_PLACES][4]);
// Set a place ({x, y, z, yaw}; NULL: back to the default). Not saved.
void csslayout_team_put(s32 game, s32 place, const f32 v[4]);

// A table name for a set of games ("melee", "ssb64+melee").
void csslayout_name(u32 games, char *out, size_t n);
