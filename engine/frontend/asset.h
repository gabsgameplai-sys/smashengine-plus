// asset.h — every model and effect asset the games use, by a stable id, grouped by what each piece is and does in its
// game (a bonus feature: research/assets.md). The asset browser (app/assetscreen.h) lists them; other features (a stage
// builder, menu backdrops, the PvE mode) look one up by id and draw it at a transform (asset_draw_id).
//
// The data is the user's own: each game's providers read their catalogue from that game's image (gamedata.h) through the
// game's own importer; extracted assets may also be committed in the repo. A provider's manifest and thumbnails go to the import
// cache (sm_cache). Listing is cheap; a model is loaded when it is first drawn and kept until unloaded.
//
// Generalises trophy.h: several providers may serve one game (Melee's catalogue and its trophies), each listing its
// own assets; the registry flattens them. Trophies appear through a wrapper over the trophy registry (asset_trophy.c),
// not a second copy of them.
//
// Ids. "<game key>:<source>#<node>" (kManifestGameKeys: "melee:GrIz.dat#map/3/j2"): the container the asset comes from
// (a file of the game, or a provider's own namespace such as "trophy") and where it sits inside it (a node path in the
// container's own terms: a map GObj index, a joint index under it, a root symbol, an effect id). Both are properties of
// the game data, never of the order a provider lists things in, so an id survives a re-index, a new provider version
// and a regrouping. The role (what the asset IS) is a field, not part of the id: a role found later, or corrected,
// must not break a caller holding the id.
//
// Presentation only: assets are not sim state and nothing here runs inside a match.
#pragma once
#include "manifest.h"
#include "sm_types.h"

#define ASSET_ID_MAX 128
#define ASSET_NAME_MAX 96
#define ASSET_GROUP_MAX 160
#define ASSET_REF_MAX 192
#define ASSET_NOTE_MAX 320
#define ASSET_CLIP_NAME_MAX 48

typedef enum AssetKind {
    ASSET_KIND_MODEL,      // a model with no animation of its own
    ASSET_KIND_ANIMATED,   // a model with clips (joint, material or texture animation)
    ASSET_KIND_EFFECT,     // an effect: a model effect, a particle generator, or both (see AssetProvider.effect_replay)
    ASSET_KIND_TEXTURES,   // a set of textures with no geometry of its own
    ASSET_KIND_COUNT
} AssetKind;

// How the asset's role is known: the game's code or data says so (with the reference), it is reasoned from the code's
// shape or the data (the note says why), or not yet understood.
typedef enum AssetEvidence { ASSET_EV_TRACED, ASSET_EV_INFERRED, ASSET_EV_UNKNOWN, ASSET_EV_COUNT } AssetEvidence;

typedef struct AssetInfo {
    char id[ASSET_ID_MAX];            // stable (above); unique across every provider
    s32 game;                         // ManifestGame
    u8 kind;                          // AssetKind
    u8 evidence;                      // AssetEvidence
    char source[64];                  // the container: "GrIz.dat", "trophy"
    char node[64];                    // the node path inside it: "map/3/j2"
    char role[32];                    // what it is, a short key ("platform", "backdrop", "hazard", ...); "" unknown
    char name[ASSET_NAME_MAX];        // display name, the last element of its group path ("left platform (moves)")
    char group[ASSET_GROUP_MAX];      // the browser's tree: "Stages/Fountain of Dreams/platforms" ('/'-separated, no game)
    char ref[ASSET_REF_MAX];          // the evidence: "melee src/melee/gr/grizumi.c:grIzumi_801CC0D4", or why it is inferred
    char note[ASSET_NOTE_MAX];        // what it does, the ids it creates or is part of, effects it spawns (free text)
    u16 nclips;                       // animations the provider can play (AssetProvider.clip)
    bool has_bounds;                  // bmin / bmax known (after a load at the latest)
    f32 bmin[3], bmax[3];             // in the asset's own space, before AssetDraw.model
} AssetInfo;

typedef struct AssetClip {
    char name[ASSET_CLIP_NAME_MAX];   // "set 0", the game's own name where it has one
    f32 frames;                       // its length in frames (0: a pose)
    bool loops;
} AssetClip;

enum {
    ASSET_DRAW_WIRE = 1u << 0,        // edges over the shaded model
    ASSET_DRAW_BOUNDS = 1u << 1,      // its bounding box
    ASSET_DRAW_NO_SHADE = 1u << 2,    // only the overlays
};
enum { ASSET_LIGHT_GAME, ASSET_LIGHT_STUDIO, ASSET_LIGHT_FLAT, ASSET_LIGHT_BACK, ASSET_LIGHT_COUNT };   // lighting presets

// What a caller hands a provider to draw one asset.
typedef struct AssetDraw {
    f32 view[16], proj[16];           // column-major, the renderer's convention (engine/render)
    f32 model[16];                    // the asset's own space -> world (column-major); identity: as the game places it
    s32 clip;                         // -1 the rest pose
    f32 frame;                        // into the clip (wrapped or held by the provider as the clip says)
    u32 flags;                        // ASSET_DRAW_*
    u8 light;                         // ASSET_LIGHT_*
    // where the viewport sits in the render target, in the target's NDC (x0, y0, x1, y1), for the overlays (they are lines
    // drawn in target space, cut to this rectangle); all zero: the whole target
    f32 ndc_rect[4];
} AssetDraw;

typedef struct AssetProvider {
    s32 game;                                                       // ManifestGame
    const char *name;                                               // unique per game ("melee", "trophies")
    void *ctx;                                                      // the provider's own state
    // The assets the opened image has (0 if the game isn't open or has none). Cheap: no model loading.
    int (*count)(void *ctx);
    bool (*info)(void *ctx, int index, AssetInfo *out);
    // Prepare asset `index` for drawing (load / upload its model; false: it can't be drawn) and draw it. Both run on the
    // render thread with a current GL context (engine/frontend/app).
    bool (*load)(void *ctx, int index);
    void (*draw)(void *ctx, int index, const AssetDraw *d);
    void (*unload)(void *ctx, int index);                           // optional (NULL)
    // Its clips (after load; NULL: none): clip `c` of asset `index`.
    bool (*clip)(void *ctx, int index, int c, AssetClip *out);
    // The effect replay hook: play effect asset `index` as the game would, `frame` frames after it was spawned at
    // d->model, and draw it (particles included). A negative frame asks for the provider's representative frame, where
    // the effect is fully formed (the thumbnails'). A replay is the same picture for the same frame however it was
    // reached (scrubbing replays from the spawn). NULL for a provider whose game has no replay yet: the browser then
    // shows the effect's model alone through draw, if it has one.
    bool (*effect_replay)(void *ctx, int index, f32 frame, const AssetDraw *d);
    // The identity of the game data it lists (the import cache's source fingerprint: thumbnails are keyed by it); NULL or
    // 0: nothing of it is cached.
    u64 (*source)(void *ctx);
    // Optional (NULL): the part of load that reads and parses files, run on a worker thread (the asset browser's) so the render
    // thread only uploads: it takes its game's lock (sm_lock.h) and touches only asset `index`'s own state; load afterwards
    // finishes it, and load without it does all of it as before. Never called for an index the render thread is using.
    bool (*prepare)(void *ctx, int index);
} AssetProvider;

#define ASSET_PROVIDERS_MAX 16

// The registry: providers register once at start-up; a second one with the same game and name replaces the first.
void asset_register(const AssetProvider *p);
void asset_unregister_all(void);                    // (tests)
int asset_provider_count(void);
const AssetProvider *asset_provider_at(int slot);   // NULL past the end
// Every game's providers, flattened in registration order: the assets of `game` (ManifestGame), 0 without any.
int asset_count(s32 game);
// The provider and its index of the game's i-th asset; false out of range.
bool asset_locate(s32 game, int i, int *slot, int *index);
bool asset_info(s32 game, int i, AssetInfo *out);

// A resolved asset: its provider slot and index there. Resolve once, then draw every frame.
typedef struct AssetRef { s16 slot; s32 index; } AssetRef;
// Look an id up (any game; the id's game key picks the providers). False when no provider lists it (the game's data
// isn't open, or the id is from a newer catalogue).
bool asset_lookup(const char *id, AssetRef *out);
bool asset_ref_info(AssetRef r, AssetInfo *out);
u64 asset_ref_source(AssetRef r);                    // its provider's source (0 none)
// Load on first use and draw it (render thread, GL current). False if it can't be drawn.
bool asset_ref_draw(AssetRef r, const AssetDraw *d);
// The same in one call (a lookup each time: resolve with asset_lookup where it runs every frame).
bool asset_draw_id(const char *id, const AssetDraw *d);
void asset_ref_unload(AssetRef r);

// The id of a source and node in a game: "<key>:<source>#<node>" into out.
void asset_make_id(char *out, size_t n, s32 game, const char *source, const char *node);
// Split an id; false if malformed. Any output may be NULL.
bool asset_parse_id(const char *id, s32 *game, char *source, size_t nsource, char *node, size_t nnode);
// An AssetDraw with identity model, no clip, the game's lighting, and these camera matrices.
void asset_draw_init(AssetDraw *d, const f32 view[16], const f32 proj[16]);
const char *asset_kind_name(u8 kind);
const char *asset_evidence_name(u8 ev);

// The trophy registry's games as asset providers (asset_trophy.c): one "trophies" provider per game with a trophy
// provider, listing its trophies as "<game>:trophy#<trophy id>" under "Trophies/<series>". Call after the trophy
// providers registered.
void asset_register_trophies(void);
