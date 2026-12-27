// skinlabel.h — semantic labels for fighter textures and the theme recolour built on them (FRONTEND §3.18,
// research/ui/party_flow.md "Themes"). Game-neutral and CPU-only (library rmodel): a game's importer gathers
// its textures, draws and costumes into SkTexIn and gets SkLabels back; the renderer turns a theme's costume
// rules into per-region colour transforms (sk_transforms) that the mesh pass applies to the albedo
// (mesh.h mesh_set_recolor). Presentation only: nothing here is sim state.
//
// Labels live in each texture's UV space. A *label map* is a texture-sized grid of region ids (u8, 0 none);
// a *region* is one UV island's colour cluster (or several merged), carrying one label from the taxonomy
// (data/skins/labels.toml: `group.part`, e.g. "skin.skin", "clothing.top", "eye.iris"). One labelling covers
// every costume whose meshes put the texture in the same place (the UV layout; a palette swap), so a region's
// colour in any such costume, official or a mod's, is measured through the same map.
//
// The labeller (sk_label), deterministic for the same inputs (the cache keys it by them):
//   1. islands: the draws' triangles welded by UV position, connected, rasterized into the map; islands that
//      overlap in UV space (mirrored halves) are one;
//   2. colour clusters within each island: k-means in OKLab over each texel's colour in every costume of the
//      group (texels that change together cluster together: a shirt apart from its buttons);
//   3. a label per cluster from, in order: the overrides (data/skins/<game>/<fighter>.toml), the draw's names
//      (mesh, material, texture: the taxonomy's keywords), the texture's class (skin, alpha, metal, clothing,
//      body: the taxonomy's [classes]), the material (subsurface scattering, emission, PRM metalness), the
//      body zone its vertices are skinned to (head, hands, feet, legs, cape...), the cross-costume variance
//      (what the official alternates change and never change), colour (skin tones, mouths, whites) and the
//      fighter's species (data/skins/species.toml: a creature without skin has its "skin" as body.*);
//   4. regions merged across islands and textures by label and colour across the costumes (at most
//      SK_MAX_REGIONS);
//   5. variation profiles per region and per label, official costumes and mod costumes apart: the share of
//      costumes whose colour differs from the reference (costume 0) by more than SK_CHANGE_DE in OKLab, the
//      range of hue offsets, the median shift when changed, the share of exotic hues (> SK_EXOTIC_DEG off).
//
// The recolour (sk_transforms): per region an affine map of the pixel's OKLab (a, b) and lightness, chosen so
// the region's mean lands where the rule says while every pixel keeps its offset from the mean (its texture
// and shading) and, with keep_shading, its lightness. Modes: natural (within the region's observed official
// range and shift), bold (up to its extremes, the mods' included), force (the rule's colour, profiles
// ignored). Identity labels (eye.*, mark.*) change only under force.
#pragma once
#include <stdbool.h>
#include <stddef.h>

#include "sm_types.h"

#define SK_LABELLER_VERSION 14      // bump when sk_label_texture's output changes (the import cache keys by it)
#define SK_MAX_LABELS 64           // taxonomy entries (ids 1..63; 0 none)
#define SK_MAX_REGIONS 255         // region ids per model (u8 maps; 0 none)
#define SK_MAX_COSTUMES 64         // costumes compared in one group (official and mod)
#define SK_CHANGE_DE 0.04F         // OKLab distance that counts as a change
#define SK_EXOTIC_DEG 60.0F        // hue offset past which a change is exotic
#define SK_COVER 64                // coverage mask side (bits): the swap test's UV silhouette
#define SK_XF 8                    // floats per region transform (sk_transforms, mesh_set_recolor)
#define SK_MAX_CLUSTERS 6          // colour clusters per island (SkTexMap.cluster 0..5)

// --- colour -------------------------------------------------------------------------------------------
// sRGB-encoded 8-bit to OKLab (L 0..1, a, b about -0.4..0.4) and back (sRGB 0..1, unclamped).
void sk_srgb8_to_oklab(const u8 rgb[3], f32 lab[3]);
void sk_srgb_to_oklab(const f32 rgb[3], f32 lab[3]);
void sk_oklab_to_srgb(const f32 lab[3], f32 rgb[3]);
// Chroma and hue (degrees, 0..360) of (a, b).
f32 sk_chroma(f32 a, f32 b);
f32 sk_hue(f32 a, f32 b);
// a - b wrapped to (-180, 180].
f32 sk_hue_diff(f32 a, f32 b);
// The largest chroma at lightness L and hue h (degrees) inside the sRGB gamut.
f32 sk_max_chroma(f32 L, f32 h);
// "#rrggbb" -> OKLab. False if malformed.
bool sk_parse_hex(const char *s, f32 lab[3]);

// --- the taxonomy (data/skins/labels.toml) ------------------------------------------------------------
enum { SK_CLASS_NONE, SK_CLASS_SKIN, SK_CLASS_ALPHA, SK_CLASS_METAL, SK_CLASS_CLOTHING, SK_CLASS_BODY, SK_NCLASSES };
#define SK_MAX_KEYWORDS 512
typedef struct SkLabelDef {
    char name[32];                 // "clothing.top"
    char group[16];                // "clothing"
    bool identity;                 // kept unless a rule forces it (eye.*, mark.*)
} SkLabelDef;
typedef struct SkTaxonomy {
    s32 n;                         // labels 1..n-1 (0 is "none")
    SkLabelDef l[SK_MAX_LABELS];
    s32 nkw;
    struct { char word[24]; u8 label; u8 cls; } kw[SK_MAX_KEYWORDS];   // label 0: a class keyword
    u64 hash;                      // the file's bytes (cache keys)
} SkTaxonomy;
// Parse a labels.toml text. 0, or -1 with "line N: ..." in err.
int sk_taxonomy_parse(SkTaxonomy *t, const char *text, char *err, size_t errlen);
// The shipped one (sk_skins_dir()/labels.toml), loaded once; NULL (logged) if it can't be read.
const SkTaxonomy *sk_taxonomy(void);
// A label's id by name ("skin.skin"), 0 none.
u8 sk_label_id(const SkTaxonomy *t, const char *name);
const char *sk_label_name(const SkTaxonomy *t, u8 id);
// Whether label `id` is in group `group` ("skin").
bool sk_label_in(const SkTaxonomy *t, u8 id, const char *group);
// A label's overlay colour (tools: ultmodeltool --png, the skin studio): one hue family per group.
void sk_label_rgb(const SkTaxonomy *t, u8 id, u8 out[3]);

// The folder of labels.toml, species.toml and the overrides (<dir>/<game>/<fighter>.toml): sm_data_dir()/skins
// unless set (the skin studio's --skins-dir: a copy to try edits on). Set before anything loads the taxonomy.
void sk_set_skins_dir(const char *dir);
const char *sk_skins_dir(void);

// --- species (data/skins/species.toml) ----------------------------------------------------------------
enum { SK_HUMAN, SK_HUMANOID, SK_CREATURE, SK_ROBOT, SK_OBJECT, SK_NSPECIES };
extern const char *const kSkSpeciesNames[SK_NSPECIES];
typedef struct SkSpecies {
    u8 kind;                       // SK_HUMAN...
    bool skin;                     // has bare skin (humans: always; DK, Banjo, Bowser: beside their body)
    u8 body;                       // the label its body colour takes (body.fur, body.scales, ...); 0: body.main
} SkSpecies;
// A fighter's species: the table's entry for (game key, fighter), else the overrides' (sk_overrides), else
// human. Parses the shipped table once.
SkSpecies sk_species(const char *game, const char *fighter);
// One species value ("creature +skin body.fur": species.toml's grammar). 0, or -1 with err.
int sk_species_value(const char *s, SkSpecies *out, char *err, size_t errlen);
// Parse a species table text into a lookup (tests): the entry for (game, fighter). 0 found, 1 not listed,
// -1 with err on a syntax error.
int sk_species_parse(const char *text, const char *game, const char *fighter, SkSpecies *out, char *err, size_t errlen);

// --- manual overrides (data/skins/<game>/<fighter>.toml) -----------------------------------------------
// Sparse corrections applied over the auto labels; the format is in data/skins/README.md:
//   species = "creature"   skin = true   body = "body.fur"        the species table's entry, replaced
//   [[region]]  texture = "def_mario_001_col"  island = 12  [cluster = 1]  label = "clothing.headwear"
//   [[mesh]]    name = "Mario_Hathead"  label = "clothing.headwear"      (a mesh object's texels)
//   [[material]] name = "skin_mario_001"  label = "skin.skin"            (a material's texels)
//   [[texture]] name = "eye_mario_w_col"  label = "eye.sclera"           (a whole texture)
#define SK_MAX_OVERRIDES 128
enum { SK_OV_REGION, SK_OV_MESH, SK_OV_MATERIAL, SK_OV_TEXTURE };
typedef struct SkOverride {
    u8 kind;                       // SK_OV_*
    u8 label;
    s16 island, cluster;           // SK_OV_REGION: island id (as ultmodeltool --labels prints it), cluster or -1
    char name[96];                 // texture (region, texture), mesh or material name
} SkOverride;
typedef struct SkOverrides {
    bool has_species;
    SkSpecies species;
    s32 n;
    SkOverride o[SK_MAX_OVERRIDES];
    u64 hash;                      // the file's bytes, 0 none
} SkOverrides;
int sk_overrides_parse(SkOverrides *o, const SkTaxonomy *t, const char *text, char *err, size_t errlen);
// The shipped file for (game, fighter) if there is one (an empty set otherwise). False on a parse error (logged).
bool sk_overrides_load(SkOverrides *o, const SkTaxonomy *t, const char *game, const char *fighter);

// --- the labeller ---------------------------------------------------------------------------------------
// Body zones (the bone a triangle's vertices follow), from bone names: sk_zone_of_bone.
enum { SK_ZONE_NONE, SK_ZONE_HEAD, SK_ZONE_TORSO, SK_ZONE_ARM, SK_ZONE_HAND, SK_ZONE_LEG, SK_ZONE_FOOT, SK_ZONE_TAIL,
       SK_ZONE_WING, SK_ZONE_CAPE, SK_ZONE_PROP, SK_NZONES };
u8 sk_zone_of_bone(const char *bone);

// SK_DRAW_ANON: the draw's names say nothing (Melee's and SSB64's models have none): colour and the costumes'
// variance decide what it is, as a scattering material's would (a skin tone the costumes keep is skin).
// SK_DRAW_GLOW: the texture is drawn as an emission layer (Ultimate's Texture5 / Texture14): glow.emissive unless its
// name says it is an eye's (the highlight, eye.gloss).
enum { SK_DRAW_SSS = 1, SK_DRAW_EMISSIVE = 2, SK_DRAW_ALPHA = 4, SK_DRAW_ANON = 8, SK_DRAW_GLOW = 16 };
typedef struct SkDrawIn {           // one mesh draw sampling the texture as its albedo (the reference costume's)
    const char *mesh, *material;
    u32 ntri;
    const f32 *uv;                 // ntri x 3 x (u, v): the albedo's texture coordinates (its matrix applied)
    const u8 *zone;                // ntri: SK_ZONE_* (NULL: none)
    u8 flags;                      // SK_DRAW_*
} SkDrawIn;
typedef struct SkImage { u16 w, h; const u8 *rgba; } SkImage;
typedef struct SkTexIn {            // one albedo texture of one layout group
    const char *name;              // its file stem ("def_mario_001_col")
    u32 ndraws;
    const SkDrawIn *draws;
    u32 ncost;                     // costumes in the group: [0] the reference (costume 0 where it is in it)
    SkImage img[SK_MAX_COSTUMES];  // each costume's texture (any size: sampled in UV space)
    s16 costume[SK_MAX_COSTUMES];  // the costume number each is (for reports)
    u8 mod[SK_MAX_COSTUMES];       // 1: a costume with its own profile, 0 official (labels and profile)
    SkImage prm;                   // the reference's PRM (r metalness / scattering mask), w 0 none
    SkImage emi;                   // the reference's emissive map (the albedo's UVs), w 0 none
} SkTexIn;

// Variation of one region (or label) across a group's costumes against the reference.
typedef struct SkProfile {
    u8 n, changed, exotic;         // costumes compared (past the reference), changed (dE > SK_CHANGE_DE), exotic
    s8 hmin, hmax;                 // hue offset range (degrees / 2, so +-90 means +-180) of the changed chromatic ones
    u8 de_med, de_max;             // median and largest dE of the changed ones (x 1/256)
    u8 cmin, cmax;                 // chroma range seen (x 1/512), the reference's included
} SkProfile;
typedef struct SkRegion {
    u8 label;
    u8 zone;                       // the commonest body zone
    u16 tex;                       // the SkLabels.tex it came from (the first, when merged)
    u16 island;                    // island id in that texture (the first, when merged)
    u8 cluster;
    u8 flags;                      // SK_REG_*
    u32 area;                      // texels
    f32 lab[3];                    // mean OKLab in the reference costume
    SkProfile off, mod;            // official costumes, mod costumes
} SkRegion;
enum { SK_REG_MERGED = 1, SK_REG_SKINLIKE = 2, SK_REG_AUTO = 4, SK_REG_OVERRIDE = 8 };
typedef struct SkTexMap {
    char name[96];
    u16 w, h;                      // label map size (the texture's, halved until both are <= SK_MAP_MAX)
    u8 *ids;                       // w*h region ids, top row first (the texture's own row order)
    u16 *island;                   // w*h island ids (0 none; ultmodeltool's overlay and the overrides)
    u8 *cluster;                   // w*h cluster within the island
    u64 cover[SK_COVER];           // the UV silhouette (bit x of row y): the swap test
    u16 nislands;
    u32 *pid;                      // while labelling: each texel's pending region + 1 (sk_labels_finish makes ids)
} SkTexMap;
#define SK_MAP_MAX 1024
typedef struct SkLabelProfile {     // per label, the regions' area-weighted colour
    SkProfile off, mod;
    u32 area;
    s16 top[3];                    // the costumes differing most from the reference (official), -1 none
    u8 top_de[3];
} SkLabelProfile;
typedef struct SkLabels {
    SkSpecies species;
    u32 ntex;
    SkTexMap *tex;
    u32 nreg;                      // regions 1..nreg (reg[0] unused)
    SkRegion reg[SK_MAX_REGIONS + 1];
    SkLabelProfile lp[SK_MAX_LABELS];
    u32 ncost, nmod;               // costumes seen: official, mod
    // while labelling (sk_label_texture .. sk_labels_finish; not serialized): the costumes seen and each
    // region's colour sums per costume
    u32 ncid;
    s16 cid_costume[SK_MAX_COSTUMES];
    u8 cid_mod[SK_MAX_COSTUMES];
    u8 reg_ref[SK_MAX_REGIONS + 1];        // the reference costume (cid) of each region
    f64 (*acc)[SK_MAX_COSTUMES][4];        // [region][cid]: OKLab sums, texels
    void *pend;                            // the regions found, labelled together at the end (skinlabel.c)
    u32 npend, cappend;
} SkLabels;

// Label one fighter: its textures (each a layout group) with the fighter's species and overrides. Appends to
// `out` (sk_labels_init first): texture maps and regions; the profiles follow (sk_labels_finish).
void sk_labels_init(SkLabels *out, SkSpecies sp);
bool sk_label_texture(SkLabels *out, const SkTaxonomy *t, const SkOverrides *ov, const SkTexIn *in);
// A flat colour source: draws coloured by a material constant (SSB64's primitive colour, a GameCube material's
// diffuse), a palette entry or their vertex colours rather than by a texture. It is labelled like an island of
// one cluster, with its colour in each costume, and kept as a label map of one texel named `name` (by convention
// "@..."), so the overrides name it as a texture ([[texture]] name = "@...", or [[region]] island 1) and the
// renderer finds its region by that name (mesh.h mesh_set_draw_regions).
typedef struct SkFlatIn {
    const char *name;              // its key, the same in every costume ("@d12", "@dobj7", "@Mario_Body")
    const char *mesh, *material;   // the draws' names (keywords; NULL none)
    u8 zone, flags;                // its commonest body zone, SK_DRAW_*
    u32 area;                      // its weight beside the textures' texels (skbuild.h: by the model's texel density)
    u32 ncost;                     // costumes: [0] the reference
    f32 lab[SK_MAX_COSTUMES][3];   // its colour in each (OKLab)
    s16 costume[SK_MAX_COSTUMES];
    u8 mod[SK_MAX_COSTUMES];
} SkFlatIn;
bool sk_label_flat(SkLabels *out, const SkTaxonomy *t, const SkOverrides *ov, const SkFlatIn *in);
void sk_labels_finish(SkLabels *out);
void sk_labels_free(SkLabels *l);
// Serialize (the import cache) and read back. sk_labels_read: false if malformed; full: the islands and
// clusters too (tools), else only the region ids.
struct SmWriter;
void sk_labels_write(const SkLabels *l, struct SmWriter *w);
bool sk_labels_read(SkLabels *l, const u8 *p, size_t n, bool full);
// Rasterize a triangle (texel coordinates) into a w x h grid that wraps (the labeller's own rasterizer): fn(texel)
// for each texel whose centre it covers, and its centroid's texel always.
void sk_raster(f32 x0, f32 y0, f32 x1, f32 y1, f32 x2, f32 y2, u32 w, u32 h, void (*fn)(void *user, u32 texel), void *user);
// The UV silhouette of a set of triangles (6 floats each), as SkTexMap.cover; the overlap (IoU 0..1) of two.
void sk_cover(const f32 *uv, u32 ntri, u64 cover[SK_COVER]);
f32 sk_cover_iou(const u64 a[SK_COVER], const u64 b[SK_COVER]);
// A texture's mean OKLab per region of `map` (sum[r][0..2] weighted, sum[r][3] the weight, count[r] the texels:
// accumulated; subsampled by `step`; see-through texels weigh 0.001).
void sk_region_means(const SkTexMap *map, const SkImage *img, u32 step, f64 (*sum)[4], u32 *count);

// --- costume rules and the recolour ---------------------------------------------------------------------
enum { SK_MODE_NATURAL, SK_MODE_BOLD, SK_MODE_FORCE };
#define SK_RULE_TAGS 8
typedef struct SkRule {
    u64 targets, exclude;          // bit per label id
    bool skin_to_body;             // "skin" was targeted: a species without skin has its body.* take it
    f32 lab[3];                    // the colour (OKLab)
    u8 mode;                       // SK_MODE_*
    bool keep_shading;             // keep each pixel's lightness (else the region moves to the colour's)
} SkRule;
// A tag set ("skin", "clothing.*", "eye.iris") as label bits; unknown tags are reported in err (once) and
// ignored. Returns the bits.
u64 sk_tags(const SkTaxonomy *t, const char *const *tags, s32 n, bool *has_skin, char *err, size_t errlen);
// Each region's transform (SK_XF floats: m00 m01 m10 m11 (the (a, b) matrix), ta tb (offset), ls lo
// (lightness scale and offset)) for drawing a costume whose region means are mean[r] (OKLab; count 0: not
// present). Regions no rule takes get the identity. The last matching rule wins. Returns the number of regions
// changed.
u32 sk_transforms(const SkTaxonomy *t, const SkLabels *l, const f32 (*mean)[3], const u32 *count, const SkRule *rules, s32 nrules,
                  f32 *xf);
// A mode's name ("natural", "bold", "force") -> SK_MODE_*, -1 unknown.
int sk_mode_parse(const char *s);
// A rule from a theme's words (theme.h ThemeCostume): target and exclude tags, "#rrggbb", the mode. Unknown tags
// are ignored with a note in err (the rule still holds); false (err) when the colour or the mode is malformed.
bool sk_rule_make(const SkTaxonomy *t, const char *const *targets, s32 nt, const char *const *exclude, s32 ne, const char *color,
                  const char *mode, bool keep_shading, SkRule *out, char *err, size_t errlen);
// Apply one transform to an OKLab colour (the shader's arithmetic, for tests and tools).
void sk_apply(const f32 xf[SK_XF], const f32 in[3], f32 out[3]);
// The identity transform.
void sk_identity(f32 xf[SK_XF]);
