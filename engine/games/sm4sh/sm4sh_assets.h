// sm4sh_assets.h — Smash 4's asset catalogue (render side, library sm4shrender; research/assets.md "Smash 4"): every
// stage model, stage effect, item and menu model of the resource archive, grouped by what it is and does in the game,
// for the asset browser and the lookup API (engine/frontend/asset.h; the provider is app/asset_sm4sh.c). GL-free.
//
// Smash 4's stage code is native (not read), so a piece's role comes from the stage's own data:
//   stages   each model folder stage/<melee|end|other|final>/<Stage>/model/<set>/ is an asset, joined with its animation
//            (animation/<set>/<set>.omo, its clip). The stage's collision files (param/*.lvd) name the sets their
//            collisions, damage shapes, item spawners and points move with: a collision's subname is the set (or
//            "<set>__<n>__") and its bone field the VBN bone that carries it. That is a traced role (ground, platform,
//            moving platform, hazard), and a bone that carries its own collision (Orbital Gate Assault's three Arwings in one set,
//            Palutena's Temple's lifts) becomes an asset of its own (the bone's subtree). effect/effect_locator.xmb
//            names the set (and joint) each locator effect is spawned on: joined into the set's note. A set no file
//            names gets an inferred role from its data (its bounding sphere far from the playfield: a backdrop; its
//            bounds over a static collision's: the ground that collision belongs to; animated: a moving prop) with the
//            reason in its note, else "not yet understood". data/assets/sm4sh/<kind>_<Stage>.roles override and name.
//   effects  each emitter set of the stage's effect bank (effect/effect.*.ptcl, a Wii U "EFTF" file): traced where the
//            effect locator places it, else inferred (spawned by the stage's native code). No replay yet (Smash 4 has no
//            effect layer): they list, they do not draw.
//   items    item/<category>/<name>/model/<part>/c00: the category folder is the game's own (common, melee: items;
//            assist: Assist Trophies; pokemon: Poke Ball Pokemon; etc: fighters' articles), with the part's motion pack
//            (motion/<part>/main.pac) as its clips.
//   menus    ui/model/<screen>/<set>, ui/folders/<screen>/<set>, worldsmash/model/<set> (Smash Run's board) and
//            effect/common/model/<set>: their role is inferred from the folder's name.
//   trophies not here: the trophy provider (sm4sh_figure.h) through asset.h's trophy wrapper.
// Ids: "sm4sh:<source>#<node>": source the folder ("stage/melee/MarioU", "item/assist/andross", "ui/model/chara"),
// node "model/<set>", "model/<set>/<bone>" (or "model/<set>/bone<index>" when the name does not fit), "effect/<emitter
// set>", "model/<part>" (items), "<set>" (menus). Names of the archive's own files and data, never the catalogue's order.
//
// Built once per archive (the stage folders' collision, locator and effect files, every model's NUD header) and kept in
// the import cache (sm_cache "sm4sh/assets/catalogue", keyed by the archive and the role files) as JSON.
#pragma once
#include "sm4sh_model.h"

enum { S4ASSET_STAGE_SET, S4ASSET_STAGE_BONE, S4ASSET_EFFECT, S4ASSET_ITEM, S4ASSET_MODEL, S4ASSET_TYPES };
enum { S4ASSET_EV_TRACED, S4ASSET_EV_INFERRED, S4ASSET_EV_UNKNOWN };            // asset.h's AssetEvidence order
enum { S4ASSET_KIND_MODEL, S4ASSET_KIND_ANIMATED, S4ASSET_KIND_EFFECT };         // asset.h's AssetKind order

typedef struct Sm4shAsset {
    u8 type;               // S4ASSET_*
    u8 kind, evidence;     // S4ASSET_KIND_*, S4ASSET_EV_*
    char source[64];       // the id's container: the folder
    char node[64];         // the id's node path
    char dir[160];         // the model folder in the archive (model.nud lives there); an item: the importer's "item:<cat>/<name>/<part>"
    char omo[192];         // its animation ("" none): a stage set's .omo, an item's motion pack
    s32 bone;              // a bone piece: its VBN bone index (-1 the whole folder)
    u16 nclips;            // animations (clips)
    u32 nmesh;             // NUD meshes it draws: the share statistics
    char role[32];         // "platform", "backdrop", ... ("" not yet understood)
    char name[96];
    char group[160];       // "Stages/Mushroom Kingdom U/moving objects"
    char ref[192];
    char note[320];
} Sm4shAsset;

typedef struct Sm4shAssetCat {
    Sm4shAsset *e;
    u32 n;
    // the share of the catalogued model data (meshes) whose role is traced / inferred / not yet understood, each mesh
    // counted once (a bone piece's meshes under its role, the rest of the set under the set's)
    u32 mesh_ev[3];
    bool from_cache;
    f32 build_ms;
} Sm4shAssetCat;

// The catalogue of the open archive (sm4sh_loader_fs), from the cache or built; roles_dir holds the .roles files (NULL:
// sm_data_dir()/assets/sm4sh). False with err when no archive is open.
bool sm4sh_assets_index(Sm4shAssetCat *c, const char *roles_dir, bool use_cache, char *err, size_t errlen);
void sm4sh_assets_free(Sm4shAssetCat *c);
s32 sm4sh_assets_find(const Sm4shAssetCat *c, const char *node_id);   // by "<source>#<node>", -1 if absent

// The emitter sets of a Wii U effect bank (PTCL "EFTF"): names[k] (into d) and their emitter counts; returns the count
// (0: not an EFTF file it can read). At most max.
u32 sm4sh_ptcl_sets(const u8 *d, u32 n, const char **names, u32 *nemitters, u32 max);

// A stage's effect locators (effect/effect_locator.xmb, tier 3: the user's own files): where the stage module places an
// effect. `effect` names the emitter set in the stage's bank; `model` / `joint` the model folder (and its bone) the set
// follows ("" a fixed place in the stage's world; a model with no joint: its root bone); pos is in that bone's frame, rot in
// radians, scale per axis; `type` 0 or 1 (tier 4, claim sm4sh.stage.locator-type). Entries without an effect_name are left
// out. The caller frees *out.
typedef struct Sm4shLocator {
    char effect[64], model[64], joint[64], id[48];
    f32 pos[3], rot[3], scale[3];
    s32 type;
    u32 user_data;
} Sm4shLocator;
u32 sm4sh_locators_parse(const u8 *d, u32 n, Sm4shLocator **out);
