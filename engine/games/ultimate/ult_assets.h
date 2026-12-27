// ult_assets.h — Ultimate's asset catalogue (render side, library ultimaterender; research/assets.md "Ultimate"): the models
// and effects of data.arc grouped by what each piece is and does in the game, for the asset browser and the lookup API
// (engine/frontend/asset.h, whose Ultimate provider is app/asset_ult.c). GL-free: the indexer and the model loads only.
//
// What is catalogued, and how a piece's role is known (every piece records traced / inferred / not yet understood with
// its reference; research/assets.md has the rules and the coverage):
//   stages        each model set (stage/<folder>/<form>/model/<set>: the game's own unit, one folder of model files) is an
//                 asset, with its clip (stage/<folder>/<form>/motion/<set>). Its role comes from, in this order: the role
//                 files (data/assets/ultimate/<folder>.roles, our research), the stage's collision (<form>/param/*.lvd: an
//                 object whose dynamic name is the set follows it; ult_stage.h), the stage's param file (normal/param/
//                 <folder>.stdat: a key that names the set), and last the set's name and data (inferred, the note says why).
//                 A set the collision binds by instance (dynamic name "<set>__<Instance>__": one of several platforms the
//                 set carries) is split: each instance is an asset of its own (the bone subtree the platform follows).
//   stage effects each handle of the stage's effect package (effect/stage/<folder>/ef_<folder>.eff), with the places the
//                 stage's effect locators give it (normal/effect/effect_locator.xmb).
//   World of Light the adventure map's models (campaign/<area>/model/<name>), roled by the map's resource table (param/spirits/
//                 campaign/spirits_campaign_resource_param.prc: backdrops, spot objects by type, rides, the fog-of-war
//                 clouds, whose far model's meshes are split one per area), the boss stages and the spirit battle floors
//                 (stage/<folder>/normal/spirits_floor_model/<kind>, the floors ui_spirits_battle_db.prc's stage_attr asks for).
//   items         each item model (item/<name>/model/<part>/c<NN>), named and grouped by ui_item_db.prc (its item_kind and
//                 category); an item folder the list doesn't name is an item-like object of a fighter, boss or mode.
//   trophies      none in Ultimate (spirits are 2D art).
// Ids: "ultimate:<container>#<node>": container "stage/<folder>/<form>", "campaign/<area>", "item/<name>", "effect/stage/
// <folder>"; node "model/<set>", "model/<set>/inst/<instance>", "model/<model>/mesh/<mesh>", "spirits_floor_model/<kind>",
// "model/<part>/c00", "handle/<HANDLE>". All facts of data.arc's paths and the files' own names; never the catalogue's order.
//
// The archive is listed from the label list (cache/ultimate/labels/Hashes: its directory names), checked against the
// archive by fetching each model's small .numdlb (its mesh count) into a scratch folder that is removed afterwards; the
// catalogue is built once per data.arc and role files (a few tens of seconds) and kept in the import cache (sm_cache
// "ultimate/assets/catalogue"). No model is decoded until it is drawn.
#pragma once
#include "ult_model.h"

enum { UASSET_SET, UASSET_PIECE, UASSET_EFFECT, UASSET_TYPES };
enum { UASSET_EV_TRACED, UASSET_EV_INFERRED, UASSET_EV_UNKNOWN };            // asset.h's AssetEvidence order
enum { UASSET_KIND_MODEL, UASSET_KIND_ANIMATED, UASSET_KIND_EFFECT };       // asset.h's AssetKind order
enum { UASSET_PIECE_INST = 1, UASSET_PIECE_MESH = 2 };                       // UltAsset.piece

typedef struct UltAsset {
    u8 type;               // UASSET_*
    u8 kind, evidence;     // UASSET_KIND_*, UASSET_EV_*
    u8 piece;              // UASSET_PIECE_*: what `sub` names (a piece of a set)
    char source[64];       // the id's container ("stage/end/normal")
    char node[128];        // the id's node ("model/ring_set")
    char dir[128];         // the archive folder of its model files; an effect: its package's path
    char sub[64];          // a piece: the instance the collision names, or the mesh; an effect: its handle
    char clip[160];        // its clip (an .nuanmb's archive path), "" none
    u16 nclips;
    u32 nmesh;             // mesh entries its .numdlb lists (the share statistics; a piece counts its parent's)
    char role[32];         // "platform", "backdrop", ... ("" not yet understood)
    char name[96];
    char group[160];       // "Stages/Smashville/platforms"
    char ref[192];
    char note[320];
} UltAsset;

typedef struct UltAssetCat {
    UltAsset *e;
    u32 n;
    // the share of the catalogued model data (meshes) whose role is traced / inferred / not yet understood, each set's meshes
    // counted once (a set split into pieces under its pieces' evidence)
    u32 mesh_ev[3];
    bool from_cache;
    f32 build_ms;
    // the effect packages' index (a build, not the cache): packages read, handles listed, effect scripts read, their effect requests and
    // the requests whose script has a name (ult_assets_fx.h)
    struct { u32 packages, handles, scripts, spawn_calls, named_scripts; } fx;
} UltAssetCat;

// The catalogue of the opened data (ult_open), from the cache or built; roles_dir holds the .roles files (NULL:
// sm_data_dir()/assets/ultimate). False with err when Ultimate isn't open or its label list is missing.
bool ult_assets_index(UltAssetCat *c, const char *roles_dir, bool use_cache, char *err, size_t errlen);
void ult_assets_free(UltAssetCat *c);
s32 ult_assets_find(const UltAssetCat *c, const char *node_id);   // by "<source>#<node>", -1 if absent

// Asset e's model as the game places it (UltModel's rest pose); `keep` (may be NULL): for a piece, keep[mesh] says which of
// the model's meshes belong to it (malloc'd, m->nmesh entries; NULL with every mesh). The data must be open.
bool ult_asset_model_load(const UltAsset *e, UltModel *m, u8 **keep, char *err, size_t errlen);
