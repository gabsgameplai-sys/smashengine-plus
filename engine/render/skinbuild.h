// skinbuild.h — the game-neutral half of a fighter's texture labels (FRONTEND §3.18): what a game's model gives
// the labeller (skinlabel.h), a fighter's labels built from its costumes, and a loaded costume's skin for the
// recolour. A game's module (brawl_skin.c, sm4sh_skin.c, melee_skin.c, ssb64_skin.c) only says what its models
// are: each texture's name, each draw's names and how it is coloured, each palette slot's body zone; the rest is
// here. CPU-only (library rmodel), render-side, never sim state.
//
// A costume model (SkbModelIn) is an RmModel with, per draw (SkbDraw):
//   - a texture draw: its albedo (map 0, through its UVs and texture matrix) is labelled in UV space as a
//     texture of the fighter's (sk_label_texture), grouped across costumes by the texture's name and UV
//     silhouette (sk_cover, IoU >= SKB_IOU);
//   - a flat draw (SkbDraw.flat names it): its colour comes from a material constant or its vertex colours (the
//     source rm_color_source picks: SSB64's primitive or environment colour, a GameCube TEV constant, the vertex
//     colour), measured as one colour per costume and labelled as one region (sk_label_flat), the same key across
//     costumes; the renderer recolours that source (mesh.h mesh_set_draw_regions), not the texture.
// A palette entry of a colour-indexed texture is part of the texture's colours: the costumes' palettes are
// decoded into their textures, and the texels an entry colours change together across them, so the colour
// clusters follow the entries.
#pragma once
#include "rmodel.h"
#include "skinlabel.h"

struct SmWriter;
struct Mat43;

#define SKB_IOU 0.85F

// --- a draw's colour source -------------------------------------------------------------------------------------
// What gives a draw its colour besides its textures (the one the recolour moves): the N64 combiner's primitive,
// then environment colour, then the vertex colour (unlit only); a stage program's first colour constant (KC), then
// the vertex colour (RM_CHAN_VTX / RM_CHAN_LIT_VTX). RM_CSRC_NONE: none (lit white, or textures only).
enum { RM_CSRC_NONE = -1, RM_CSRC_PRIM = 0, RM_CSRC_ENV = 1, RM_CSRC_VTX = 2, RM_CSRC_KONST = 16 };   // KONST + stage
s32 rm_color_source(const RmDraw *d);
// That source's colour (sRGB 0..255; the vertex colours' mean for RM_CSRC_VTX). False without one.
bool rm_draw_color(const RmModel *m, const RmDraw *d, f32 rgb[3]);
// Whether map k of a draw has a texture read through UVs (not a reflection, a projection or N64's texgen; N64: tiles
// 0 and 1), and a vertex's UV in it (the map's set and matrix for staged draws; N64: set 0 or 1 as given).
bool rm_draw_map_uv(const RmDraw *d, int k);
void rm_draw_uv_at(const RmDraw *d, const RmVertex *v, int k, f32 *u, f32 *w);
// Map 0: the albedo.
bool rm_draw_albedo_uv(const RmDraw *d);

// --- a costume model as the labeller sees it ---------------------------------------------------------------------
typedef struct SkbDraw {
    const char *mesh, *material;   // its names (keywords, overrides); NULL none
    const char *flat;              // a flat draw's key ("@..."); NULL: a texture draw (or neither)
    u8 flags;                      // SK_DRAW_*
    bool skip;                     // not labelled (a shadow, an effect)
} SkbDraw;

typedef struct SkbModelIn {
    const RmModel *rm;
    const char *const *texname;    // [rm->nt] each texture's name, the same across costumes (NULL: not labelled)
    const SkbDraw *draw;           // [rm->nd]
    // body zones: per palette slot (RmVertex.bone) from its bones' names, else by position at rest
    const u8 *slot_zone;           // [nslots] SK_ZONE_* (NULL: by position)
    u32 nslots;
    const struct Mat43 *rest;      // the palette at rest (zones by position, flats' areas); NULL: bone space
    u32 nrest;
    u8 layers;                     // the map slots that are colour layers, labelled each in its own UV space (bit per
                                   // map; 0: map 0 only): Smash 4's second diffuse layer (its eyes' white under the iris)
} SkbModelIn;

// Each palette slot's zone from its heaviest joint's name (a joint without a zone word takes its nearest
// ancestor's): slots of `skin` over joints named names[j] with parents parent[j] (-1 root). Caller frees.
u8 *skb_slot_zones(const RmSkin *skin, u32 njoints, const char *(*name)(void *user, u32 j), s32 (*parent)(void *user, u32 j), void *user);
// Zones by position (a nameless rig: Melee, SSB64): a model-space point's height and sideways reach within the
// model's rest bounds -> head (top fifth), feet, legs, hands and arms (far out), torso.
u8 skb_zone_at(f32 x, f32 y, const f32 bmin[3], const f32 bmax[3]);

// --- a fighter's labels --------------------------------------------------------------------------------------------
// Label a fighter from its costumes (official ones first, costume[0] the reference; mods after, mod[] set) and
// write them (sk_labels_write). Deterministic for the same inputs.
typedef struct SkbCostume { const SkbModelIn *in; s16 costume; u8 mod; } SkbCostume;
bool skb_build(const SkbCostume *c, u32 n, const SkTaxonomy *t, const SkOverrides *ov, SkSpecies sp, struct SmWriter *out);

// A fighter's labels from the import cache (<game>/skins/<fighter>), built by `build` when absent and `allow`;
// NULL with err. full: islands and clusters too (tools, the studio). Free with skb_labels_free.
typedef bool (*SkbBuildFn)(void *user, struct SmWriter *out, char *err, size_t errlen);
SkLabels *skb_fighter(const char *game, const char *fighter, u64 source, u32 version, bool allow, SkbBuildFn build, void *user, bool full,
                      char *err, size_t errlen);
void skb_labels_free(SkLabels *l);
// The cache key's common part: the labeller's version, the taxonomy, the fighter's overrides and species.
u64 skb_source(u32 version, const SkTaxonomy *t, const SkOverrides *ov, SkSpecies sp);

// --- a loaded costume's skin ----------------------------------------------------------------------------------------
typedef struct SkSkinMap {
    s32 tex;                       // the model's texture
    SkTexMap map;                  // region ids (the skin's numbering), w x h; island/cluster NULL
} SkSkinMap;
typedef struct SkSkin {
    SkLabels lab;                  // the regions (lab.tex unused)
    u32 nmaps;
    SkSkinMap *map;
    u32 ndraws;
    u8 *draw_region;               // [ndraws] a flat draw's region (0: none; mesh_set_draw_regions)
    f32 mean[SK_MAX_REGIONS + 1][3];   // this costume's colour per region (OKLab)
    u32 count[SK_MAX_REGIONS + 1];     // samples (0: not in this costume)
    u32 matched, alone, unlabelled;    // textures and flat keys: through the fighter's labels, labelled alone, neither
} SkSkin;
// A costume's skin: its textures matched to the fighter's labels `fl` (may be NULL) by name and silhouette, its flat
// draws by key; the rest labelled from this model alone (cached as <game>/skins-alone/<item> by their content when
// `build`). NULL when nothing could be labelled.
SkSkin *skb_attach(const SkbModelIn *in, const SkLabels *fl, const char *game, const char *item, const SkTaxonomy *t,
                   const SkOverrides *ov, SkSpecies sp, bool build, char *err, size_t errlen);
void skb_skin_free(SkSkin *s);

// --- tools ----------------------------------------------------------------------------------------------------------
// The summary a game's model tool prints for --labels (textures, labels with their profiles; regions with all).
void skb_report(const SkLabels *l, const char *fighter, bool regions, f64 ms, f64 *area_by_label);
// Per texture of the labels, <dir>/<texture>_labels.png: the texture of `rm` by that name (texname[rm->nt]) beside
// its labels (each region in its label's colour), and <dir>/<texture>_islands.png (islands shaded per cluster,
// with full labels). Returns the textures written.
u32 skb_write_overlays(const SkLabels *l, const RmModel *rm, const char *const *texname, const char *dir);
