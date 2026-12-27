// ult_assets_fx.h — the effect part of Ultimate's asset catalogue (ult_assets.h; research/assets.md "Ultimate", "Effects"): every
// handle of the effect packages that are not a stage's (ef_common, ef_item, each fighter's, the Assist Trophies', Poke Ball
// Pokemon's, bosses', enemies', the adventure map's, the credits' and the menus'), grouped by owner then by what asks for it.
// Internal to ult_assets.c (library ultimaterender, GL-free).
//
// Where a handle's role comes from, in this order:
//   the move scripts   the fighters' effect scripts (cache/ultimate/acmd/<module>.acmd, `ultx acmd`: the game's compiled lua2cpp
//                      code read mechanically): a script whose EFFECT* / FOOT_EFFECT / LANDING_EFFECT / EffectModule::req* call
//                      names the handle's hash40 asks for it; the script's name (effect_specialn, effect_attackairf ...) says
//                      which move, its agent (mario, mario_fireball) whether the fighter or one of its articles. Traced.
//   our effect layer   a handle ult_vfx asks for by name (data/assets/ultimate/effects_native.roles, generated from
//                      engine/games/ultimate/ult_vfx*: the hit sets by collision attribute, the status code's requests, the
//                      weapons' effects), each rule with its claim. Traced.
//   the handle's name  the game's own names (SYS_HIT_FIRE, SYS_LANDING_SMOKE, SYS_FIREFLOWER_SHOT): the kind (hit, dust, shield,
//                      trail, projectile ...) and, for ef_item, the item it belongs to (ui_item_db's item kinds). Inferred.
//   otherwise          not yet understood.
#pragma once
#include "ult_assets.h"
#include "ult_fighter.h"

typedef struct UltFxIn {
    const UltGame *g;
    const char *roles_dir;                 // data/assets/ultimate: fighters.roles, effects.roles, effects_native.roles
    const char *labels;                    // the archive label list (Hashes): the script names' candidates
    const char *const *pkgs;               // the package folders, "<kind>/<owner>" (effect/<kind>/<owner>), stages excluded
    u32 npkgs;
    const char *const *eff_names;          // the label list's package file names ("ef_mario.eff"): only these are fetched
    u32 neff_names;
    const char *const *item_kind, *const *item_name;   // ui_item_db.prc: each item kind ("bombhei") and its name id
    u32 nitems;
    UltAsset *(*push)(void *user);         // a zeroed entry to fill (ult_assets.c's push)
    void *user;
} UltFxIn;

typedef struct UltFxStats {
    u32 packages, handles, scripts, spawn_calls, named_scripts;
} UltFxStats;

void ult_assets_fx_index(const UltFxIn *in, UltFxStats *st);
