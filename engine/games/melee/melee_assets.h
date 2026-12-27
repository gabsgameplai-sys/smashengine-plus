// melee_assets.h — Melee's asset catalogue (render side, library meleerender; research/assets.md): every model and effect
// on the disc grouped by what it is and does in the game, for the asset browser and the lookup API (engine/frontend/
// asset.h, whose Melee provider is app/asset_melee.c). GL-free: the indexer and the model loads only.
//
// What is catalogued, and how a piece's role is known:
//   stages     each Gr*.dat map GObj (map_head +8, 0x34 each: a joint tree with its animation sets) is an asset; where
//              the stage's code singles out a joint (a collision-linked platform, a moving or hidden joint) that joint's
//              subtree is an asset of its own. The roles come from data/assets/melee/<Stem>.roles (read from the stage's
//              code in the decomp: src/melee/gr/gr*.c, see research/assets.md), merged with what the data itself says
//              (animation sets, mesh count). A GObj the role file doesn't cover is "not yet understood".
//   effects    each EF_EffectDesc with a model in an effect bank (EfCoData.dat and the fighters' Ef*Data.dat; the bank
//              table is efAsync_DatEntries): its owner from the bank (traced) and, where the game's code spawns the id by
//              number, the spawning functions (data/assets/melee/effects.roles, generated from the decomp).
//   items      the common items, monsters and Pokemon of ItCo (itPublicData x4 / x8 / xC, ref: it/item.c:Item_80267978)
//              and each stage's own items and enemies (its itemdata root, ref: gr/ground.c), named by ItemKind
//              (data/assets/melee/items.roles, generated from the decomp's it/forward.h).
//   menus      the menu, HUD, result and cutscene files' scene models (SceneDesc.models: sc/types.h) and top-level joint
//              trees with their animations; their role is the game's own symbol name (inferred).
//   trophies   not here: the trophy provider (melee_trophy.h) through asset.h's trophy wrapper.
// Ids: "melee:<file>#<node>" with node "map/<gobj>", "map/<gobj>/j<joint>", "effect/<id hex>", "item/<kind hex>",
// "scene/<root>/<k>", "joint/<root>". Facts of the disc's data; never the catalogue's order.
//
// The catalogue is built once per disc (a few seconds: the archives' headers and joint trees, no model is decoded) and
// kept in the import cache (sm_cache "melee/assets/catalogue", keyed by the disc and the role files) as JSON.
#pragma once
#include "melee_model.h"

enum { MASSET_STAGE_GOBJ, MASSET_STAGE_JOINT, MASSET_EFFECT, MASSET_ITEM, MASSET_SCENE, MASSET_JOINT, MASSET_PTCL, MASSET_TYPES };
// How an effect asset replays (melee_vfx.h melee_vfx_play): an effect id through the game's dispatch, a model descriptor alone,
// a particle generator alone.
enum { MASSET_PLAY_NONE, MASSET_PLAY_GFX, MASSET_PLAY_MODEL, MASSET_PLAY_GEN };
#define MELEE_STAGE_PTCL_BANK 30   // a stage file's own particle bank (map_ptcl; psInitDataBankLoad(0x1E, ...))
enum { MASSET_EV_TRACED, MASSET_EV_INFERRED, MASSET_EV_UNKNOWN };   // asset.h's AssetEvidence order
enum { MASSET_KIND_MODEL, MASSET_KIND_ANIMATED, MASSET_KIND_EFFECT };   // asset.h's AssetKind order

typedef struct MeleeAsset {
    u8 type;               // MASSET_*: how to find it in its file
    u8 kind, evidence;     // MASSET_KIND_*, MASSET_EV_*
    char file[24];         // the archive ("GrIz.dat")
    char node[64];         // the id's node path
    char root[64];         // a root symbol (scene / joint types; items: the list root)
    s32 a, b;              // stage: gobj, joint (-1 the whole GObj); effect, ptcl: bank, index in its table; item: list (4, 8, 12 or -1 the stage's
                           // itemdata), slot; scene: model index
    u16 nsets;             // animation sets (clips)
    u8 play;               // an effect's replay: MASSET_PLAY_*, of play_id (an effect id, a descriptor or a generator id)
    u32 play_id;
    u32 ndobj;             // meshes (DObjs) it draws: the share statistics
    f32 scale;             // a stage piece: grGroundParam.y (the GObj's parent joint scales it)
    char role[32];         // "platform", "backdrop", ... ("" not yet understood)
    char name[96];
    char group[160];       // "Stages/Fountain of Dreams/platforms"
    char ref[192];
    char note[320];
} MeleeAsset;

typedef struct MeleeAssetCat {
    MeleeAsset *e;
    u32 n;
    // the share of the catalogued model data (meshes) whose role is traced / inferred / not yet understood, counting each
    // stage mesh once (a joint asset's meshes under its role, the rest of the GObj under the GObj's)
    u32 dobj_ev[3];
    bool from_cache;
    f32 build_ms;
} MeleeAssetCat;

// The catalogue of the open disc (melee_open), from the cache or built; roles_dir holds the .roles files (NULL:
// sm_data_dir()/assets/melee). False with err when no disc is open.
bool melee_assets_index(MeleeAssetCat *c, const char *roles_dir, bool use_cache, char *err, size_t errlen);
void melee_assets_free(MeleeAssetCat *c);
s32 melee_assets_find(const MeleeAssetCat *c, const char *node_id);   // by "<file>#<node>", -1 if absent

// Asset e's model, posed by melee_item_model_pose (state k = clip k), its root as the game places it. For a joint asset
// only the joint's subtree draws: *first / *count give the joint range (else 0 and every joint). The disc must be open.
bool melee_asset_model_load(const MeleeAsset *e, MeleeItemModel *m, u32 *first, u32 *count, char *err, size_t errlen);
// Clip k's length in frames and loop flag (after the load).
f32 melee_asset_clip_frames(const MeleeItemModel *m, u32 set, bool *loops);
