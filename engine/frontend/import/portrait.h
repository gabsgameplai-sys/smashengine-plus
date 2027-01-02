// portrait.h — the character select's portraits for Melee, Brawl, Smash 4 and Ultimate, derived from each
// game's own full-body render: one layer per costume, all in one style, for the renderer's portrait
// arrays (models.c, UI_CMD_PORTRAIT). Render-side and GPU-free (library smuiart), like ui_art.h.
// SSB64 keeps its own cell art (models.c crops its baked-in name away).
//
// The crop. The game's select-screen portrait (the cell art our select screen shows) is a crop of the
// same art as its full-body render, so the crop is found, not tuned: the portrait of a costume is
// registered inside that costume's render (rm_fit.h: normalized cross-correlation, coarse to fine over
// scale, offset and a mirror), and that rect, widened to the select screen's cell aspect (45:43, css.c)
// keeping its area, is cut from the full-resolution render:
//   Brawl     cell  sc_selcharacter MenSelchrChrFace (UI_IMG_BRAWL_PORTRAIT: one per fighter, opaque,
//                   its own background: registered MASKED) in render char_bust_tex (UI_IMG_BRAWL_RENDER,
//                   per costume). The cell exists for costume 0 only: another costume whose render has
//                   the same silhouette takes costume 0's crop; one whose silhouette differs has costume
//                   0's render registered in it by silhouette and the crop carried across; failing that
//                   the head rule below.
//   Smash 4   chr_00 (UI_IMG_SM4SH_ICON) in chr_13 (UI_IMG_SM4SH_RENDER), per costume; chr_11 stands in
//                   for a render that doesn't exist (the Miis).
//   Ultimate  chara_0 (UI_IMG_ULT_ICON) in chara_3 (UI_IMG_ULT_RENDER), per costume.
//   Melee     MnSlChr's CSS icon (UI_IMG_MELEE_PORTRAIT: one per fighter, its name baked into a band
//                   along the bottom and a frame round it, both cut away before registering:
//                   portrait_melee_icon_inner) in the costume's CSP (UI_IMG_MELEE_RENDER), costume 0's
//                   crop carried to the others as Brawl's. The layers replace the icons, whose names
//                   showed behind the cells' own.
// A registration scoring under PORTRAIT_MIN_SCORE falls back to the head rule (rm_fit_head_rect):
// a cell-aspect rect over the top of the render's alpha silhouette, sized by constants measured from
// the registered crops of the same game (portrait.c). PortraitInfo says which way each layer went.
//
// The crop parameters (portraitparams.h, data/css/portraits.toml, FRONTEND §3.13 "Portrait crops") then move
// the found crop: a global and per-game zoom and vertical offset, per-fighter (and per-costume) anchors
// ("face": the found crop; "head"; "body": the whole silhouette, for Kirby and the like), offsets, zooms and
// explicit rects (portrait_adjusted_crop). A costume after costume 0 takes the fighter's adjustment on its own
// found crop, and a fighter's rect relative to costume 0's found crop, so overrides carry as the crops do.
//
// Layers are PORTRAIT_W x PORTRAIT_H, premultiplied alpha, cached in the import cache as
// "<game>/portrait/<kind>/<costume>" keyed by the game's image fingerprint, that game's art version,
// the layer size, PORTRAIT_VERSION (bump it when the crop method changes) and the layer's adjustment
// (portrait_adjust_hash: nothing for the identity, so the defaults keep the old keys, and an edit re-imports
// only the layers it moves). What was found before the adjustment is kept beside them
// ("<game>/portraitfit/...", or the unadjusted layer's entry), so a re-adjusted layer is only re-cropped,
// not registered again. They are derived from the user's game data: normally cached; may be committed in the repo.
#pragma once
#include <stddef.h>

#include "manifest.h"
#include "portraitparams.h"
#include "rm_fit.h"
#include "rmodel.h"
#include "sm_cache.h"

#define PORTRAIT_W 160
#define PORTRAIT_H 152              // 45:43 like the select screen's cells (css.c), in whole 4x4 blocks
#define PORTRAIT_ASPECT (45.0F / 43.0F)
#define PORTRAIT_VERSION 1u
#define PORTRAIT_MELEE_VERSION 2u   // Melee's layers alone (folded into their key's source: the other games' stay)
#define PORTRAIT_MAX_COSTUMES 16
#define PORTRAIT_MIN_SCORE 0.6F     // a registration under this falls back to the head rule
#define PORTRAIT_MIN_SRC 48         // px of the render a layer's crop spans at least (4x magnification at most)

typedef enum PortraitMethod {
    PORTRAIT_REGISTERED = 1,        // the costume's own portrait registered in its render
    PORTRAIT_FROM_COSTUME0,         // costume 0's crop, the renders' silhouettes agreeing (Brawl: always;
                                    // Smash 4 and Ultimate: when the costume's own portrait didn't register there)
    PORTRAIT_SILHOUETTE_MAP,        // Brawl: costume 0's crop carried across a silhouette registration
    PORTRAIT_HEAD_RULE,             // the head rule (no registration scored)
    PORTRAIT_FROM_ICON,             // Melee: the cell icon itself (its registration found only a small patch of the CSP)
} PortraitMethod;

enum {
    PORTRAIT_ADJ_ON = 1,            // PortraitInfo.adjust: the crop parameters moved this layer's crop
    PORTRAIT_ADJ_RENDER = 2,        // a FROM_ICON layer cropped from the render instead (its anchor or rect)
};

typedef struct PortraitInfo {
    u8 method;                      // PortraitMethod (how the crop was found)
    bool flip;                      // the portrait is the render mirrored (the layer is mirrored too)
    bool widened;                   // the crop was under PORTRAIT_MIN_SRC px of the render, widened to it
    u8 adjust;                      // PORTRAIT_ADJ_* (in what was padding: the layout, and so the keys, unchanged)
    RmFitMode mode;                // the registration's
    f32 score, coverage;            // the registration's (for FROM_COSTUME0: costume 0's; SILHOUETTE_MAP: the map's)
    f32 own;                        // FROM_COSTUME0 on Smash 4 / Ultimate: this costume's own portrait at
                                    // costume 0's place (it disagreed: under PORTRAIT_MIN_SCORE); else -1
    RmFitRect tmpl;                 // the game's portrait in the render (normalized)
    RmFitRect crop;                 // the layer's rect in the render (the cell aspect; after the adjustment)
    u16 render_w, render_h;         // the render's size
} PortraitInfo;
_Static_assert(offsetof(PortraitInfo, mode) == 4, "PortraitInfo.adjust must stay in the padding (the key folds the size in)");

// Whether a game's cells are derived portraits (Melee, Brawl, Smash 4, Ultimate).
static inline bool portrait_game(s32 game) { return game == MGAME_MELEE || game == MGAME_BRAWL || game == MGAME_SM4SH || game == MGAME_ULTIMATE; }
// Whether the game has one cell portrait per fighter (Melee, Brawl: costume 0's), not one per costume.
static inline bool portrait_one_cell(s32 game) { return game == MGAME_MELEE || game == MGAME_BRAWL; }
// How many layers a fighter has (its costumes, at most PORTRAIT_MAX_COSTUMES); 0 if none. The game's
// data must be open.
s32 portrait_costumes(s32 game, s32 kind);
// The layer's cache key for the open game (item receives "<kind>/<costume>"); false if the game's
// image has no source identity (nothing is cached then).
bool portrait_key(s32 game, s32 kind, s32 costume, char *item, size_t n, SmCacheKey *k);
// The key's source for a game source identity (portrait_key's; the tests check what it folds in).
u64 portrait_key_source(s32 game, u64 game_source);
// The same with a layer's adjustment folded in (portrait_key's, with portrait_adjust_for's; the identity
// folds in nothing).
u64 portrait_layer_source(s32 game, u64 game_source, const PortraitAdjust *a);

// --- the crop parameters (portraitparams.h) -----------------------------------------------------------
// The parameters the layers are built with: the defaults until set (the app loads data/css/portraits.toml
// at start; the portrait studio sets what it saves). Main thread; workers read a snapshot, which stays
// valid while in use (the last several are kept).
void portrait_params_set(const PortraitParams *p);
const PortraitParams *portrait_params_current(void);
// The fighter id the parameters name a game kind by (the manifest's canonical id, "kirby"): the app binds
// its content's roster (models.c). An unbound kind takes the globals only. Main thread.
void portrait_params_bind(s32 game, s32 kind, const char *id);
const char *portrait_params_id(s32 game, s32 kind);
// A layer's adjustment under the current parameters.
PortraitAdjust portrait_adjust_for(s32 game, s32 kind, s32 costume);

// The rects the head and body anchors start from, over a render's silhouette.
typedef struct PortraitBases { bool head_ok, body_ok; RmFitRect head, body; } PortraitBases;
void portrait_bases(s32 game, const RmImage *render, PortraitBases *b);
// A layer's crop: `found` adjusted by `a` (portraitparams.h, "Composition"). found0 is costume 0's found
// crop (NULL for costume 0): a fighter's rect is carried relative to it. b may be NULL for the face anchor.
// *icon: the layer stays a Melee FROM_ICON layer's icon art (found->crop, in the icon); the global zoom and
// offset leave those alone. The identity returns found->crop unchanged.
RmFitRect portrait_adjusted_crop(const PortraitAdjust *a, const PortraitInfo *found, const PortraitInfo *found0, const PortraitBases *b,
                                 bool *icon);
// What was found for a layer before its adjustment, from the cache: its fit entry, else its unadjusted
// layer's entry. Main thread. _store writes the fit entry.
bool portrait_found_cached(s32 game, s32 kind, s32 costume, PortraitInfo *found);
void portrait_store_found(s32 game, s32 kind, s32 costume, const PortraitInfo *found);
// Remove a layer's entries (under the current parameters, unadjusted, and its fit): the next build registers again.
void portrait_forget(s32 game, s32 kind, s32 costume);
// The layer from what was found (render_w/h the full render's: `render` may be a smaller copy) under an
// adjustment: the crop (portrait_adjusted_crop, widened to PORTRAIT_MIN_SRC px) cut from the render, or a Melee
// icon layer's from tmpl. bases may be NULL (made from the render when the anchor needs them). *info is
// `found` with the crop and PORTRAIT_ADJ_* of the layer. Any thread.
bool portrait_crop_layer(s32 game, const PortraitAdjust *a, const PortraitInfo *found, const PortraitInfo *found0, const RmImage *render,
                         const RmImage *tmpl, const PortraitBases *bases, RmImage *layer, PortraitInfo *info);

// --- building one layer, in steps (the app spreads them over frames and a worker thread) ---
typedef struct PortraitJob {
    s32 game, kind, costume;
    RmImage tmpl, render;           // the game's portrait and render of this costume
    RmImage render0, tmpl0;         // costume > 0: costume 0's render, and its portrait if its crop isn't cached
    PortraitInfo info0;             // costume 0's found crop (before its adjustment), if have_info0 (run fills it)
    bool have_info0;
    PortraitAdjust adj;             // the layer's adjustment (prepare: portrait_adjust_for)
    PortraitInfo found;             // this costume's found crop: in when have_found (from the cache: no
    bool have_found;                // registration, only the crop), else out
    RmImage layer;                  // the result
    PortraitInfo info;
    bool ok;
    bool no_art;                    // _read_art found no art (the app's worker: remembered as absent)
} PortraitJob;
// The layer from the cache, if it's there (layer may be NULL: the info only). Main thread.
typedef enum PortraitCached { PORTRAIT_MISS, PORTRAIT_HIT, PORTRAIT_ABSENT } PortraitCached;
// PORTRAIT_ABSENT: a build found no art for it (remembered, since looking for art that isn't there can
// take a while: Ultimate's extraction asks the archive each time).
PortraitCached portrait_cached(s32 game, s32 kind, s32 costume, RmImage *layer, PortraitInfo *info);
// Remember that a layer has no art (portrait_job_prepare failed).
void portrait_store_absent(s32 game, s32 kind, s32 costume);
// Read the job's source art (ui_art.h, through the import cache). Main thread; false if the art is missing.
bool portrait_job_prepare(PortraitJob *j, s32 game, s32 kind, s32 costume);
// The same in two steps: _begin (main thread: the layer's adjustment and what the cache found before; false for a layer that
// can't be), then _read_art (any thread, with the game's lock held: its reads go through the game's loader; an Ultimate or Smash
// 4 render read cold from the archive took 0.5-1 s of the select screen's frame on the PC); false if the art is missing.
bool portrait_job_begin(PortraitJob *j, s32 game, s32 kind, s32 costume);
bool portrait_job_read_art(PortraitJob *j);
// Registration and crop: CPU only, touches nothing but the job. Any thread.
void portrait_job_run(PortraitJob *j);
// Store a finished layer in the cache. Any thread (the import cache has its own lock).
void portrait_job_store(const PortraitJob *j);
void portrait_job_free(PortraitJob *j);
// All of it: the cached layer, else built and stored. *hit (may be NULL) says which.
bool portrait_load(s32 game, s32 kind, s32 costume, RmImage *layer, PortraitInfo *info, bool *hit);

const char *portrait_method_name(u8 method);

// Melee's CSS icon (64x56, MnSlChr or m-ex's mexSelectChr) cut to its art: the frame and the name band
// along the bottom removed (in place). Other sizes are scaled to it.
void portrait_melee_icon_inner(RmImage *icon);

// The cache entry: "PTRT", PortraitInfo (host layout: its size is folded into the key), the layer
// (rm_image_save); or "PTRX" alone for a layer without art. Decoding checks the layer's size and
// that nothing trails; anything else is a miss (the entry is then rebuilt).
// A fit entry ("<game>/portraitfit/<kind>/<costume>", keyed as the unadjusted layer): "PTRF", PortraitInfo.
#define PORTRAIT_FIT_MAGIC 0x46525450u     // "PTRF"
#define PORTRAIT_MAGIC 0x54525450u         // "PTRT"
#define PORTRAIT_ABSENT_MAGIC 0x58525450u  // "PTRX"
void portrait_entry_encode(SmWriter *w, const PortraitInfo *info, const RmImage *layer);
void portrait_entry_encode_absent(SmWriter *w);
PortraitCached portrait_entry_decode(const u8 *bytes, size_t n, RmImage *layer, PortraitInfo *info);
