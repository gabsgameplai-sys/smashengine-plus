// csslattice.h — the character select's angled hex lattice (research/ui/css_prototypes/README.md, the
// the former cssmock mockup): which lattice cells hold the roster, the four players' 7-cell flowers, the
// roster's placement for each set of joined players, and the magnifier's geometry. Synced: everything
// here decides what a cursor points at, so it is sim code (ui.h rules): f32 under -ffp-contract=off,
// no libm (sm_sqrtf is the IEEE square root), no I/O, no libc sort. Built once per content
// (css_lattice_build, from the cells and the roster order compiled in from data/css/roster_order.txt)
// and kept in SessionContent; every peer builds the same bytes from the same content table.
//
// Space: UI units (uidl.h, 320x180, +y down). Pointy-top hexes of circumradius R, stretched to
// CSS_CELL_ASPECT (width over height, area kept) along rows tilted by CSS_LATTICE_DEG; lattice point
// (i, j) sits at origin + i a + j b. A slot is a roster cell when all six corners are inside the
// screen (above the players' row in the wings) and right of the players' strip; the renderer draws the rest
// of the lattice (the bleed past the edges) as empty slots. The fit is the largest R whose slots hold
// every cell with all four flowers reserved (stacked down the left edge, or in two interleaved columns
// when the cells are too big for one), so a join never changes the cell size: joining reserves
// that player's flower (its hexagon hangs off it) and places the roster again round it.
//
// Placement (FRONTEND §3.13 "Blobs"): each franchise is one compact, connected blob of hexes in its region (the
// merged layout's free slots; a game's band in the slices layout), placed from the order file's map: x
// (video-game popularity) runs high to low left to right, y (overlap with Nintendo's audience) high to low top to
// bottom at the same height in every band; the Mario series takes each region's top-left slot. The franchises
// grow in turn (Mario first, then by y, then x) from a seed nearest their target, a slot at a time, keeping the
// free slots connected so no blob is ever walled in; a franchise that must split anyway is re-seeded first and
// the region placed again (csslattice.c "placement"). Within a blob the franchise's first fighter is its top-left
// cell, the rest in reading order. A cell matches the file by canonical id, or by its display name in snake_case
// (Chun-Li is chun_li). Cells the file doesn't name go to a leftover area at the region's bottom,
// above the spare slots, which are its bottom-right corner.
//
// The Random button (FRONTEND §3.13 "Random"): its wide hexagon (CssLattice.rnd) at the bottom right is the roster's
// too: no slot overlaps it, and the fit holds the cells round it.
//
// The slices layout (FRONTEND §3.13, SessionCell.game >= 0): a cell is a fighter of one game, and each game
// takes a band of whole columns (column_of: half-cell buckets along the rows), left to right in game order
// (SSB64, Melee, Brawl, Smash 4, Ultimate), CSS_SLICE_GAP empty buckets between two bands (the seam),
// and its cells are placed in it as above. The fit holds every band. Its players' hexagons reserve nothing, so
// one placement serves every joined set.
//
// The poster layout (SESSION_CONTENT_CSS_POSTER; a theme's `character_select = "ultimate_launch"`), for a content that is
// one game's fighters: each cell is a tall rectangle, all one size, in four rows across the screen (the first and last
// full, the middle two split by a hole in the centre that holds the stock count along its top and the players' row), in
// the cells' order, reading left to right, top to bottom. The columns C and the hole's width (9, 10 when C is even)
// are the smallest that hold every cell: 23 columns hold the 74 fighters of the launch artwork this is after. Cursors
// are free as in the hex layout (the hover is the rectangle under the cursor); there is no lens.
//
// The train layout (SESSION_CONTENT_CSS_TRAIN; a theme's `character_select = "train"`), for any content (every game's fighters
// in the train theme): the fighters' full-body renders stand in rows across the screen like a team photo, as big as the
// screen lets them be. Each cell is a figure box pw wide and ph tall whose bottom edge is its row's baseline (the render's
// feet stand on it); the rows overlap downward, CssLattice.tpitch apart (less than ph), and each lower row is in front of
// the one above (its heads over the waists behind). Rows alternate tcols and tcols - 1 boxes, centred, so the rows are
// staggered by half a box; the last row holds what is left. The cells are in the slices' order (game, then the order file's
// blocks and franchises), reading left to right, top to bottom. The fit: for every row count, the largest figure whose
// boxes are CSS_TRAIN_ASPECT tall over wide, the rows at least CSS_TRAIN_SHOW figures apart, inside the screen above the
// wings' row of player boxes; the row count with the tallest figure wins, then the pitch opens up to CSS_TRAIN_SHOW_MAX
// figures if there is height to spare. A slot's home (x, y) is its box's middle across and the middle of the strip of
// it the row in front leaves visible (where a cursor sent to the cell goes). The hover is the box under the cursor, the
// front-most row winning (css_train_hit); there is no lens. The players' row, the Random button and the stock count are the wings'.
//
// The default layout ("the wings" in the code: every content but the poster's): the hex lattice of the slices (or the
// merged) layout, fitted to the screen above a row of eight rectangular player boxes along the bottom edge (ports 1 to 8, left to
// right; only the first four are playable for now, the rest wait as `ghost` outlines). No flowers (the roster never moves for a
// join), no Random button. The fit is the largest R whose slots above the row hold every cell. The row is short (CssTune.wing_h);
// each box's fighter is drawn in a taller frame (CssTune.wing_view_h, css_wing_frame) standing on the box's bottom, up out of it over the
// roster, its name and notes in front of its legs (cssview.c; FRONTEND §3.13 "The wings' standing fighters"); input stays the box's.
// There is no rules bar: the row sits on the screen's bottom margin, and the stock count (and the cross-game rules when the content
// shows them) is a box in the room the row keeps at its left end, the Random button's mirror (css.c rules_rect; CssLattice.rules).
//
// The magnifier (lens): each joined, unlocked player hovering a cell has a fisheye lens (the mockup's
// lens_profile 1, Sarkar-Brown) centred on that cell's home, leaning CSS_LENS_FOLLOW towards the cursor
// (at most a cell): a point at distance r < CSS_LENS_R cells moves to r (d + 1) / (d t + 1),
// t = r / radius, d = CSS_LENS_MAG - 1 (monotonic for any d, so it never folds). Lenses compose in
// player order (each centred as the ones before displaced it; players on one cell share one). Cells
// under them bend vertex by vertex (the mockup's lens_rigid 0); a cell's drawn size is the square root
// of its warped area over its area. The hover test is the mockup's: the nearest lensed cell centre in
// units of that size, the current one favoured (x0.8), within 1.2. The renderer animates the same lens
// towards this state.
#pragma once
#include "sm_types.h"

#define CSS_LAT_CELLS 1024         // SESSION_MAX_CELLS
#define CSS_LAT_SLOTS 2400         // roster slots and flower slots (the fit lands near the cell count, plus the seams)
#define CSS_LAT_GAMES 5            // MGAME_COUNT: the slices
#define CSS_SLICE_GAP 2            // empty column buckets (half a cell column each) between two slices: a column
#define CSS_ROW_PANEL_K 2.0F       // the slices layout: a player's hexagon in the bottom row, corner distance in cells
                                   // (about two cell rows tall; the flowers' are CSS_PANEL_SIZE, three rows)
#define CSS_SLICE_HEAD 7.0F        // the slices layout: the roster starts this far down (UI units; the slice labels)
#define CSS_RANDOM_K 1.6F          // the Random button: a hexagon's corner distance, in cells (the players' is CSS_ROW_PANEL_K)
#define CSS_RANDOM_E 2.9F          // ... widened by this many cells each way along the rows
#define CSS_WING_H 51.0F           // the wings layout: the row of boxes and its margins (UI units), from the screen's bottom edge
#define CSS_WING_VIEW_H 67.0F      // ... a box's fighter render: the side of its square frame (UI units; at least the box's width), the
                                   //     fighter's feet on the box's bottom, so it stands up out of a box shorter than it and its name
                                   //     is drawn over its legs (css_wing_frame; 34 with the rules bar and the feet above the name)
#define CSS_WING_M 2.0F            // ... the margin round a box
#define CSS_WING_GAP 1.5F          // ... between two boxes in the row
#define CSS_LAT_MASKS 16           // joined-player sets
#define CSS_LAT_PLAYERS 4
#define CSS_LATTICE_DEG 10.0F      // the rows' tilt with three games or more (CssLattice.tilt: level, 0, with one or two)
#define CSS_LAT_COS 0.98480775F    // cos 10 degrees
#define CSS_LAT_SIN 0.17364818F    // sin 10 degrees
#define CSS_LAT_FLAT_GAMES 2       // up to this many games with cells: the rows are level (clearer edges between the series)
#define CSS_LAT_R_MAX 11.59F       // the largest cell circumradius the fit tries (UI units): SSB64 + Melee + Brawl's (139/12)
#define CSS_CELL_ASPECT 0.875F     // width over height (the mockup's cell_aspect)
#define CSS_LAT_SX 0.93541435F     // sqrt(CSS_CELL_ASPECT): the stretch along the rows
#define CSS_LAT_SY 1.06904497F     // 1 / CSS_LAT_SX: across them
#define CSS_LENS_MAG 1.6F          // magnification at a lens's centre
#define CSS_LENS_R 4.0F            // a lens's radius, in cell circumradii
#define CSS_LENS_FOLLOW 0.4F       // the lens's centre, from the hovered cell towards the cursor
#define CSS_HOVER_KEEP 0.8F        // the hovered cell's distance is weighed by this (hysteresis)
#define CSS_PANEL_SIZE 2.4F       // a player's hexagon: corner distance, in cell circumradii
#define CSS_HOVER_MAX 1.2F         // in drawn cell radii: further off, nothing is hovered
#define CSS_ORDER_MAX_FR 96        // franchises in the order file
#define CSS_TRAIN_ASPECT 2.0F      // the train layout: a figure box's height over its width
#define CSS_TRAIN_SHOW 0.44F       // ... the least distance between two rows' baselines, in figure heights (a back row's visible strip)
#define CSS_TRAIN_SHOW_MAX 0.62F   // ... and the most, when the screen has height to spare
#define CSS_TRAIN_TOP 1.5F         // ... the top row's boxes start this far down (UI units)
#define CSS_TRAIN_FOOT 1.0F        // ... the last row's baseline this far above the players' row
#define CSS_TRAIN_MARGIN 1.5F      // ... the widest row's margin at each side
#define CSS_TRAIN_ROWS_MAX 16
#define CSS_TRAIN_R 5.0F           // ... the hex scale the players' row and the Random button are built at (no hexes are shown)
#define CSS_POSTER_RULES_H 5.0F    // the poster layout: the stock count's height along the top of the hole (UI units)

// The layout's tune (FRONTEND §3.13 "Layout tunes"): the hex lattice's shape and room for a set of games. The defaults are the constants
// above; data/css/layout.toml overrides them per game set (the app's csslayout.c reads it and hands the table over with
// css_tune_set; the pose studio's layout lab edits it). Synced like the rest of the lattice: every peer must build with the same table.
typedef struct CssTune {
    f32 aspect;     // a cell's width over its height (CSS_CELL_ASPECT): below it, taller portraits
    f32 r_max;      // the largest cell circumradius the fit tries (CSS_LAT_R_MAX, UI units)
    f32 wing_h;     // the players' row of boxes along the bottom, its height (CSS_WING_H, UI units): the roster's share of the screen
    f32 span0, span1;   // the roster's horizontal span, as fractions of the screen's usable width (0, 1)
    f32 area_h;     // the roster's height, as a fraction of the room above the players' row (1), the rest left above and below it
    f32 center;     // 1: a roster narrower than its span is centred in it (css_lattice_build's bisection); 0: it keeps the span's width
    f32 tilt;       // the rows' tilt: -1 automatic (level with CSS_LAT_FLAT_GAMES games or fewer), 0 level, 10 tilted
    f32 wing_view_h;   // the players' fighter renders: their square frame's side (CSS_WING_VIEW_H, UI units); presentation only (no slot moves)
    f32 labels;     // 1: the slices layout's game-name strip above the roster (CSS_SLICE_HEAD); 0 (the default): none, the roster starts at the top
    f32 bottom_h;   // a strip under the players' row (UI units, 0 none): padding between the boxes and the screen's bottom edge
    f32 spread;     // 1: level rows the height limits keep the whole width and share the spare column buckets among the bands; 0 (the default): centred
    f32 mii_slow;   // a cursor over its player's Mii loadout boxes (css_mii_rect) moves at this share of its speed (CSS_MII_SLOW; 1: no slowing), so
                    // the four small boxes are easier to land on (2026-12-29). Synced: the cursors are the select screen's shared state
} CssTune;
#define CSS_MII_SLOW 0.5F
#define CSS_TUNE_MAX 32
void css_tune_default(CssTune *t);
// The defaults for a set of games: with CSS_LAT_FLAT_GAMES games or fewer (the level rows) taller, bigger cells, a taller
// players' row and bigger fighter renders in it (CSS_TUNE_FLAT_*), else css_tune_default's.
#define CSS_TUNE_FLAT_ASPECT 0.7F
#define CSS_TUNE_FLAT_R_MAX 15.0F
#define CSS_TUNE_FLAT_WING_H 51.0F
#define CSS_TUNE_FLAT_WING_VIEW_H 67.0F
void css_tune_default_for(u32 games, CssTune *t);
// The table of overrides by game set (bit per game; ManifestGame order), copied; n 0 clears it. The lattice built for a content
// takes the entry whose games are exactly the content's, else the defaults.
void css_tune_set(const u32 *games, const CssTune *tunes, s32 n);
// The tune a set of games is built with (the table's entry, else the defaults); true when it is an override.
bool css_tune_for(u32 games, CssTune *out);

typedef struct CssLatSlot {
    f32 x, y;       // home (UI units)
    s16 i, j;       // lattice coordinates
    s8 owner;       // the player whose flower holds it, -1 none
    u8 _pad[3];
} CssLatSlot;

typedef struct CssLattice {
    bool ok;
    f32 R;                                  // cell circumradius
    f32 tilt, tc, ts;                       // the rows' tilt (degrees) and its cos and sin: CSS_LATTICE_DEG, or 0 with CSS_LAT_FLAT_GAMES games or fewer
    CssTune tune;                           // the tune it was built with (css_tune_for the content's games)
    u32 games;                              // the content's games with cells (bit per game)
    f32 sx, sy;                             // a cell's stretch along the rows and across them: sqrt(tune.aspect) and its inverse (CSS_LAT_SX, CSS_LAT_SY)
    f32 label_y;                            // the slices layout: the game labels' middle (UI units), above the roster
    f32 ox, oy, ax, ay, bx, by;             // origin and basis: point (i, j) = o + i a + j b
    s32 nslot;
    CssLatSlot slot[CSS_LAT_SLOTS];
    s16 flower[CSS_LAT_PLAYERS][7];         // centre, then neighbour k = 0..5; -1 none (the strip: none)
    // the slices layout: the players' hexagons in a row of their own centred along the bottom (the roster leaves
    // a notch for it), not on flowers, so the roster's placement is the same for every joined set
    bool strip;
    f32 panel[CSS_LAT_PLAYERS][2], panel_r;
    // the Random button (FRONTEND §3.13 "Random"): a wide hexagon at the bottom right above the rules bar, its corners
    // along the lattice's directions (the players' hexagons' six, the right three moved CSS_RANDOM_E cells along the
    // rows and the left three back); the roster leaves a notch round it, the players' row stays clear of it (moved left
    // when it can't be centred). Six corners (UI units), in the players' hexagons' order: right, lower right, lower
    // left, left, upper left, upper right.
    bool rnd_ok;
    f32 wing_rx, wing_ry, wing_rh, wing_rw0, wing_rw1, wing_slice;   // the wings layout: the Random button's right edge, middle and height, narrowest and widest (css_wing_random)
    f32 rnd[12];
    s16 cell_slot[CSS_LAT_MASKS][CSS_LAT_CELLS];   // per joined mask: each cell's slot, -1 not placed
    // the slices layout: per joined mask, each game's band of column buckets (css_lat_column), first and last;
    // -1 without that game (or in the merged layout)
    bool slices;
    s16 band[CSS_LAT_MASKS][CSS_LAT_GAMES][2];
    // presentation: each cell's franchise in the order (-1: not named) and its block
    s16 franchise[CSS_LAT_CELLS];
    u8 nintendo[CSS_LAT_CELLS];
    s32 nfranchise;
    char fr_name[CSS_ORDER_MAX_FR][24];
    // The poster layout (SESSION_CONTENT_CSS_POSTER, "The poster layout" above): slot i is cell i's rectangle's centre,
    // pw x ph (UI units), the same size for every cell; hole is the empty central block (x, y, w, h) the players' row,
    // the Random button and the title sit in. There are no lenses, flowers or hexes (R is only the players' hexagons' scale).
    bool poster;
    // the poster's reserved slots (a fighter the select shows but the engine can't offer yet: Olimar, Ryu, Ken, the Miis): where, and the name
    s32 nres;
    struct { s16 slot; s16 kind; char label[20]; } res[8];   // kind: its Ultimate kind (its render shows dimmed), -1 none
    f32 pw, ph;
    f32 hole[4];
    f32 panel_k;   // the poster's / wings' player boxes: height over width (1.6 panel_r wide, 1.8 in the wings); 0: square, as everywhere else
    bool rect;     // the players' boxes are rectangles (poster, wings), not hexagons
    bool wings;    // the wings layout
    f32 wing_cx, wing_pitch;   // the wings layout: the row's centre and the distance between two boxes' centres (the boxes of the joined players only, centred; css.c)
    f32 wing_h;    // the wings layout: the row of boxes' height from the screen's bottom (UI units)
    f32 rules[4];  // the stock count's box (x, y, w, h; css.c rules_rect): the wings', the Random button's mirror at the row's left end;
                   // the poster's, along the top of the hole above the players' boxes
    f32 ghost[4][2];   // the wings layout: the centres of the boxes of ports 5 to 8 (not playable yet)
    // The train layout ("The train layout" above; also wings): slot q (cell order, row by row) is a box pw x ph whose bottom edge
    // is row slot[q].j's baseline, tbase0 + j tpitch; slot[q].x its middle, slot[q].i its place in the row. trows rows, the
    // widest tcols boxes.
    bool train;
    bool profile;   // the profile layout (SESSION_CONTENT_CSS_PROFILE, ui/cssprofile.h): built as the train layout's slots (every cell placed) but drawn and steered as lists
    s32 trows, tcols;
    f32 tpitch, tbase0;
} CssLattice;

// The roster order (data/css/roster_order.txt; FRONTEND §3.13 "The order"): "Name (x, y): id id ..." a line, '#' comments, x the
// franchise's video-game popularity, y its Nintendo relevance (50 and up: the Nintendo block; also how far down its region the blob
// sits, (100 - y) / 100), its fighters by id, the first top-left of its blob.
#define CSS_ORDER_MAX_ID 512
typedef struct CssOrderId { char id[32]; s16 fr, rank; } CssOrderId;   // a fighter: its franchise (line) and place in it
typedef struct CssOrder {
    s32 nfr, nid;
    char name[CSS_ORDER_MAX_FR][24];
    bool nin[CSS_ORDER_MAX_FR];
    f32 x[CSS_ORDER_MAX_FR], y[CSS_ORDER_MAX_FR];   // the map: video-game popularity, overlap with Nintendo's audience
    CssOrderId id[CSS_ORDER_MAX_ID];
} CssOrder;
void css_order_parse(const char *text, CssOrder *o);
// The order the lattice places by: the compiled-in file (synced: every peer of one build places alike), unless a local preview
// overrides it. css_lattice_order_override(text) points the builds that follow at an edited order's text (kept alive by the caller),
// NULL back to the compiled one. Only the pose studio's layout lab sets it (its Roster graph, a mode with no session): never in a
// netplay session, whose peers must all place by the compiled order. A saved file takes effect for everyone at the next build.
void css_lattice_order_override(const char *text);
const char *css_lattice_order_text(void);       // the override, else the compiled-in text
const char *css_lattice_order_compiled(void);   // the compiled-in text

struct SessionContent;
// Build c->css from c's cells (and its manifest's ids; without one, the cells' order). It also sets each cell's
// game (SessionCell.game: in the slices layout the one game the cell has an entry in, else -1).
void css_lattice_build(struct SessionContent *c);

// Whether a point (UI units) is inside a convex polygon of n corners (either winding; the edge counts).
bool css_lat_in_convex(const f32 *poly, s32 n, f32 x, f32 y);
// The wings layout's Random button at width w: a hexagon with a corner at each end, right-aligned at wing_rx (the corners as css_random_poly's: right, lower right, lower left, left, upper left, upper right).
void css_wing_random(const CssLattice *L, f32 w, f32 out[12]);
f32 css_wing_slice(const CssLattice *L);
// The wings' fighter render (FRONTEND §3.13 "The wings' standing fighters"): the side of the square frame a player's fighter is laid out in
// (UI units), the tune's wing_view_h, at least the box's width; the baked still fills it as the portrait bake frames a hexagon's square.
f32 css_wing_frame(const CssLattice *L);   // its left part's width along the rows (the black with the "?"): all of the hexagon at the narrowest, the rest the theme's picture
// The wings' hexagon window (FRONTEND §3.13 "The wings' hexagon window"; presentation only, app/csslayout.h CssWingHex): a player's
// fighter framed waist-up in a hexagon of the lattice's own shape and tilt instead of standing out of its box. The hexagon h tall
// (untilted, its corner to corner height; any unit: the caller's), about x = cx, its lowest point on y = bottom: its corners
// (css_lat_hex's order) into out, its centre's y returned. Its untilted width is h * css_wing_hex_aspect(L).
f32 css_wing_hex(const CssLattice *L, f32 h, f32 cx, f32 bottom, f32 out[12]);
f32 css_wing_hex_aspect(const CssLattice *L);   // the hexagon's width over its height (its bounding box, untilted)
// The window's framing: the part of a fighter's picture (normalized u right, v down; img_aspect its width over its height in
// pixels) the hexagon's bounding box shows (out: u0, v0, u1, v1; win_aspect that box's width over its height). From the portrait's
// crop (the roster cell's: bakeport_cell_rect, the layout's framing on it) zoomed out about its top and its middle across, so the
// window shows head to hips instead of the portrait's head and shoulders. The zoom-out is the fighter's own (the figure rule): the
// window's bottom goes down to a cut line on the silhouette (body: its box) at a fraction of its height set by how much of the figure
// the crop already holds (the crop's height over the silhouette's: the crops are cut by hand to each fighter's upper body, so a tall
// fighter's is a small part of it and a squat one's nearly all): CSS_HEX_CUT_TALL of the height (the hips) at CSS_HEX_SHARE_TALL or
// less, all of it and a margin (CSS_HEX_CUT_SQUAT) at CSS_HEX_SHARE_SQUAT or more (Kirby, Jigglypuff, Pichu, Meta Knight: shown
// nearly whole and large), linear between. (The bakes' head boxes were tried first: they say 1.3 heads for Melee's Ganondorf and 10.6
// for Brawl's Kirby, no measure across the games.) The window's top is the crop's, but no higher than CSS_HEX_MARGIN of the figure
// over it (a squat fighter's crop is loose), with CSS_HEX_HEADROOM of the window over that; a squat fighter's window is also at least
// CSS_HEX_FIT_W of its silhouette's width wide (the hexagon is narrow: a round one would lose its sides), by as much as it is squat.
// The cut line never above the crop's bottom as far as the figure goes (a crop low in the picture keeps all of it). The window's
// centre across is the crop's. Never taller than zoom_max times the crop (a guard); then times zoom_mul about its top
// (the layout's zoom and the fighter's own) and moved by dx, dy (fractions of the window; y down). *zoom_out (may be NULL): the
// window's height over the crop's.
#define CSS_HEX_SHARE_TALL 0.5F
#define CSS_HEX_SHARE_SQUAT 1.1F
#define CSS_HEX_CUT_TALL 0.55F
#define CSS_HEX_CUT_SQUAT 1.04F
#define CSS_HEX_HEADROOM 0.04F
#define CSS_HEX_MARGIN 0.04F
#define CSS_HEX_FIT_W 0.85F
#define CSS_HEX_ZOOM_MAX 6.0F    // the zoom_max the view passes: a guard (the figure rule sets the zoom-out)
void css_hex_framing(const f32 crop[4], const f32 body[4], f32 img_aspect, f32 win_aspect, f32 zoom_max, f32 zoom_mul, f32 dx, f32 dy, f32 out[4],
                     f32 *zoom_out);
// A slot's six corners (x0 y0 .. x5 y5) for a radius scale k about centre (cx, cy) (k = 1: the cell).
void css_lat_hex(const CssLattice *L, f32 cx, f32 cy, f32 k, f32 out[12]);
// The slot of lattice point (i, j), -1 if it isn't a roster or flower slot.
s32 css_lat_find(const CssLattice *L, s32 i, s32 j);
// The column bucket of a point (UI units): where it lies along the rows, in half cell columns (the slices'
// bands are ranges of these; lattice point (i, j) is in bucket 2 i + j plus the origin's).
s32 css_lat_column(const CssLattice *L, f32 x, f32 y);
// The train layout: the slot whose figure box holds a point (UI units), the front-most row's when boxes overlap; -1 none.
s32 css_train_hit(const CssLattice *L, f32 x, f32 y);
// A train slot's figure box (UI units): left, top, right, bottom (its row's baseline).
void css_train_box(const CssLattice *L, s32 q, f32 out[4]);

// The lenses, as the synced state has them (css.c builds them from the menus).
typedef struct CssLens { f32 x, y, d, r; } CssLens;
void css_lens_prepare(CssLens *l, s32 n);                                  // composition: centres through the ones before
void css_lens_warp(const CssLens *l, s32 n, f32 x, f32 y, f32 *ox, f32 *oy);
// A point's image under the lenses and the drawn scale of a cell there: sqrt(warped area / area) of a
// hexagon of circumradius h around it.
void css_lens_tile(const CssLens *l, s32 n, f32 x, f32 y, f32 h, f32 *ox, f32 *oy, f32 *scale);
