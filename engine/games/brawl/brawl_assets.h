// brawl_assets.h — Brawl's asset catalogue (render side, library brawlrender; research/assets.md "Brawl"): the models on
// the disc grouped by what each piece is and does in the game, for the asset browser and the lookup API
// (engine/frontend/asset.h, whose Brawl provider is app/asset_brawl.c). GL-free: the indexer and the role files.
//
// A Brawl model is an MDL0 in a BRRES somewhere inside a (nested, often compressed) ARC archive. What is catalogued, and
// how a piece's role is known:
//   stages     every model of each stage/melee/STG*.PAC. The stage's module (module/st_<name>.rel) builds its grounds in
//              its createObj: grXxx::create(model data index, "<node>", "<task name>"); data/assets/brawl/st_<name>.roles
//              lists those calls (tools/assets/brawl_roles_gen.py finds them in the module, then checked by hand), so
//              each model the code creates by number is named by its task and its role guessed from the name (inferred)
//              unless the data proves it: the stage's collision data binds collision objects to a model's bone, which
//              makes that model (or bone) a platform or solid ground (traced). A bone the module or the collision names
//              that carries meshes of its own becomes an asset of its own (split). The stage file's effect archive's
//              models are its stage effects.
//   Subspace   the Subspace Emissary (group "Subspace Emissary"): each level file in stage/adventure (its terrain is model
//              data 0, the module's grAdventureMainBg; the gimmick models the level's placement data puts in are
//              grouped as level objects), the enemies (each level's and adventure_common.arc's Enm<Name>Brres pairs:
//              enemy kind k = child 2k + 1, research/brawl/subspace.md; listed once, the first file in path order that
//              holds it), and the enemies' effect banks (effect/enemy).
//   items      item/ItmCommonBrres.pac's children (child index = itKind, brawl_files.h) and each item folder's model files
//              (the Poke Ball Pokemon, the Assist Trophies, the other items with folders of their own).
//   effects    every entry of every effect bank's EFLS table (effect/**.pac: common, each fighter's, the Final Smashes', the
//              stages', the enemies', ...) as an effect "<bank>#efls/<index>", grouped by owner and by what spawns it (the
//              fighters' and enemies' scripts, our code: brawl_assets_fx.c), and the banks' models with the entries that draw them.
//   menus      the models of the menu archives (menu2/*.pac); their role is the model's own name (inferred).
//   trophies   not here: the trophy provider (brawl_trophy.h) through asset.h's trophy wrapper.
// Ids: "brawl:<path under files/>#<arc path>/<model>[/j<bone>]" ("brawl:stage/melee/STGBATTLEFIELD.PAC#1.1/2.11/
// StgBattleFieldAshiba01"): the ARC child path ("<type>.<index>" per level, brawl_model.h brawl_asset_model_load) and the
// MDL0's name are facts of the data, never the catalogue's order.
//
// The catalogue is built once per disc (every archive read and decompressed, the stage models imported without textures for
// their bounds: about 4 s) and kept in the import cache (sm_cache "brawl/assets/catalogue", keyed by the disc and the role
// files) as JSON.
#pragma once
#include "brawl_model.h"

enum { BASSET_MODEL, BASSET_BONE, BASSET_EFFECT };   // BASSET_EFFECT: an EFLS entry of an effect bank (brawl_assets_fx.c)
enum { BASSET_EV_TRACED, BASSET_EV_INFERRED, BASSET_EV_UNKNOWN };   // asset.h's AssetEvidence order
enum { BASSET_KIND_MODEL, BASSET_KIND_ANIMATED, BASSET_KIND_EFFECT };   // asset.h's AssetKind order

typedef struct BrawlAsset {
    u8 type;               // BASSET_*
    u8 kind, evidence;     // BASSET_KIND_*, BASSET_EV_*
    char file[64];         // the archive, its path under files/ ("stage/melee/STGBATTLEFIELD.PAC")
    char arcpath[40];      // the BRRES's child path ("1.1/2.11")
    char model[48];        // the MDL0's name
    s32 bone;              // BASSET_BONE: the node id whose subtree it is; -1 the whole model
    char node[64];         // the id's node: "<arcpath>/<model>" or "<arcpath>/<model>/j<bone>"
    u16 nclips;            // CHR0s it can play (brawl_asset_model_clip_count)
    u32 ndraw;             // draw calls it draws (meshes: the share statistics; a model's own exclude its bone assets')
    char role[32];         // "platform", "backdrop", ... ("" not yet understood)
    char name[96];
    char group[160];       // "Stages/Battlefield/platforms"
    char ref[192];
    char note[320];
} BrawlAsset;

typedef struct BrawlAssetCat {
    BrawlAsset *e;
    u32 n;
    u32 draw_ev[3];        // catalogued meshes (draw calls) whose role is traced / inferred / not yet understood
    u32 nfiles;            // archives read
    bool from_cache;
    f32 build_ms;
} BrawlAssetCat;

// The catalogue of the open disc (brawl_open), from the cache or built; roles_dir holds the .roles files (NULL:
// sm_data_dir()/assets/brawl). False with err when no disc is open.
bool brawl_assets_index(BrawlAssetCat *c, const char *roles_dir, bool use_cache, char *err, size_t errlen);
void brawl_assets_free(BrawlAssetCat *c);
s32 brawl_assets_find(const BrawlAssetCat *c, const char *file_node);   // by "<file>#<node>", -1 if absent

// The effect entries (brawl_assets_fx.c; brawl_assets_index calls it): every EFLS entry of the effect banks in `files` (the disc's
// paths), roles from roles_dir/effects.roles, the stages' display names as (stem, name) pairs. The banks' model assets already in
// the catalogue are regrouped under their owners.
void brawl_assets_fx_index(BrawlAssetCat *c, char *const *files, u32 nfiles, const char *roles_dir, const char *const *stage_names, u32 nstage);
// A bank's graphic file number (the scripts' file << 16 | index: 0 ef_common, ftKind + 1 a fighter's, 0xB2, 0x103), -1 where none is
// known; and a BASSET_EFFECT's EFLS index (-1 for another asset).
s32 brawl_assets_fx_file(const char *bank_path);
s32 brawl_assets_fx_index_of(const BrawlAsset *a);
