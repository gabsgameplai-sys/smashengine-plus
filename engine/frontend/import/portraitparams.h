// portraitparams.h — the character select's portrait crops as data (FRONTEND §3.13 "Portrait crops"):
// data/css/portraits.toml, numbers only, edited by the portrait studio (app/portraitstudio.cpp,
// --portrait-studio). Presentation only: nothing here reaches the sim, the session or netplay.
//
// portrait.h finds each layer's crop in the game's full-body render (the game's own select portrait
// registered in it, or the head rule). These parameters move that found crop:
//
//   [global]                 every game                zoom = 1.0, offset_y = 0.0
//   [<game>]                 one game (melee, brawl, sm4sh, ultimate), composed with [global]:
//                            the zooms multiply, the offsets add
//   [<game>.<id>]            one fighter: the manifest's canonical id ("kirby"), or a pack fighter's id
//                            ([melee."ace:raichu"]: quoted)
//   [<game>.<id>.c<N>]       costume N only (its render differs: a remodel); its fields override the
//                            fighter's one by one
//
//   zoom       > 1 magnifies (the crop shrinks about its centre), < 1 shows more. Fighter: relative to
//              its anchor's rect; game and global: relative to the (fighter-corrected) face rect.
//   offset_y   (game, global) the crop's centre moved down by this many of the face rect's heights.
//   offset     (fighter) [x, y]: the anchor rect's centre moved by these fractions of its width and
//              height (render coordinates: +x right, +y down).
//   anchor     (fighter) "face" (default: the found crop), "head" (the head rule over the silhouette,
//              ignoring the registration), "body" (the whole silhouette, centred: round fighters such as
//              Kirby, Jigglypuff, Pac-Man).
//   rect       (fighter) [cx, cy, h]: an explicit crop, centre and height normalized in costume 0's
//              render (in a costume table: that costume's), the width from the cell's 45:43 aspect.
//              It wins over anchor, offset and zoom.
//   globals    (fighter) whether [global] and [<game>] apply: default true for "face" and "head", false
//              for "body" and an explicit rect.
//
// Composition for one layer: base = rect, else the anchor's rect; then the fighter's offset and zoom;
// then, if globals apply, the game's and global offset and zoom. A fighter's rect is carried to its other
// costumes as costume 0's crop is (portrait.h): relative to costume 0's found crop, applied to that
// costume's found crop (the same rect where the silhouettes agree). Defaults reproduce the found crops
// exactly; a layer whose adjustment is the identity hashes to 0 (its cache key is the old one).
#pragma once
#include <stdbool.h>
#include <stddef.h>

#include "manifest.h"
#include "rm_fit.h"

#define PORTRAIT_PARAMS_MAX 512         // fighter and costume tables
#define PORTRAIT_PARAMS_ID_MAX 48
#define PORTRAIT_ZOOM_MIN 0.1F
#define PORTRAIT_ZOOM_MAX 10.0F

typedef enum PortraitAnchor { PORTRAIT_ANCHOR_FACE, PORTRAIT_ANCHOR_HEAD, PORTRAIT_ANCHOR_BODY, PORTRAIT_ANCHOR_COUNT } PortraitAnchor;
extern const char *const kPortraitAnchorNames[PORTRAIT_ANCHOR_COUNT];   // "face", "head", "body"

// Which fields a table sets.
enum { PT_ZOOM = 1, PT_OFFSET = 2, PT_ANCHOR = 4, PT_RECT = 8, PT_GLOBALS = 16 };

typedef struct PortraitTweak {
    char id[PORTRAIT_PARAMS_ID_MAX];
    s8 game;                            // ManifestGame
    s8 costume;                         // -1: the fighter's table; else c<N>
    u8 set;                             // PT_*
    u8 anchor;                          // PortraitAnchor
    bool globals;
    f32 zoom, off[2], rect[3];
} PortraitTweak;

typedef struct PortraitParams {
    f32 zoom, offset_y;                 // [global]
    f32 game_zoom[MGAME_COUNT], game_offset_y[MGAME_COUNT];
    s32 n;
    PortraitTweak t[PORTRAIT_PARAMS_MAX];   // sorted by (game, id, costume) after a parse or portrait_params_sort
} PortraitParams;

// One layer's adjustment, resolved (portrait_params_resolve).
typedef struct PortraitAdjust {
    u8 anchor;                          // PortraitAnchor
    u8 rect;                            // 0 none; 1 the fighter's (in costume 0's render: carried); 2 this costume's own
    bool globals;                       // gzoom and gdy apply
    f32 zoom, dx, dy;                   // the fighter's, relative to the anchor's rect
    f32 r[3];                           // the rect: centre x, y, height
    f32 gzoom, gdy;                     // global x game (1 and 0 when they don't apply)
} PortraitAdjust;

void portrait_params_default(PortraitParams *p);
// Parse the TOML (a subset: the tables above, numbers, strings, booleans, number arrays). Returns 0, or -1
// with "line N: ..." in err (p is then the defaults). Values are quantized (portrait_q).
int portrait_params_parse(PortraitParams *p, const char *text, char *err, size_t errlen);
// Read a file; a missing file is the defaults (returns 0).
int portrait_params_load(PortraitParams *p, const char *path, char *err, size_t errlen);
// The sparse TOML: only what differs from the defaults, tables sorted, numbers in a fixed format, so a
// parse of it gives the same parameters. Heap (free).
char *portrait_params_write(const PortraitParams *p);
bool portrait_params_equal(const PortraitParams *a, const PortraitParams *b);
// Values on the file's grid (1e-4), the zoom clamped: an edit is quantized before it's used, so what the
// studio shows and hashes is what a reload of the saved file gives.
f32 portrait_q(f32 v);
void portrait_tweak_normalize(PortraitTweak *t);
// The table of (game, id, costume), NULL if none; _get adds an empty one (NULL if full).
const PortraitTweak *portrait_params_find(const PortraitParams *p, s32 game, const char *id, s32 costume);
PortraitTweak *portrait_params_get(PortraitParams *p, s32 game, const char *id, s32 costume);
// Drop tables that set nothing; sort.
void portrait_params_sort(PortraitParams *p);

// The adjustment of one layer. id may be NULL (no fighter tables: the globals only).
PortraitAdjust portrait_params_resolve(const PortraitParams *p, s32 game, const char *id, s32 costume);
bool portrait_adjust_identity(const PortraitAdjust *a);
// What the layer's cache key folds in: 0 for the identity, else a hash of the fields that apply.
u64 portrait_adjust_hash(const PortraitAdjust *a);

// --- rect math (normalized render coordinates) ----------------------------------------------------------
// The centre moved by (dx, dy) of the rect's own width and height, then its size divided by zoom.
RmFitRect portrait_rect_nudge(RmFitRect r, f32 dx, f32 dy, f32 zoom);
// The (dx, dy, zoom) that portrait_rect_nudge takes `from` to `to` (to's aspect assumed equal).
void portrait_rect_relative(RmFitRect from, RmFitRect to, f32 *dx, f32 *dy, f32 *zoom);
// A rect of the cell's aspect (in pixels of a w x h render) from a centre and a normalized height, and back.
RmFitRect portrait_rect_from(const f32 r[3], f32 aspect, u32 w, u32 h);
void portrait_rect_to(RmFitRect r, f32 out[3]);
// The cell-aspect rect that holds the whole of `box` (a silhouette's bounding box), centred on it.
RmFitRect portrait_rect_contain(RmFitRect box, f32 aspect, u32 w, u32 h);
