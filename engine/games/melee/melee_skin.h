// melee_skin.h — Melee's side of the texture labels (engine/render/skinbuild.h, FRONTEND §3.18): what a Melee fighter
// model gives the labeller, the fighter's labels in the import cache, and a loaded costume's skin for the recolour.
// Render-side (library meleerender), run under Melee's lock; never sim.
//
// Names (claim melee.skins.names): an HSD fighter file names nothing (no joint, material or texture names), so the
// keys are positional: a texture is "d<NNN>" after the first DObj drawing it (the costume files of a fighter share
// one DObj order: PlMrNr.dat .. PlMrBu.dat), a costume TObj's frame "e<K>f<F>"; a DObj coloured by its material's
// diffuse colour or its vertex colours (no texture) is the flat source "@d<NNN>". Every draw is SK_DRAW_ANON: colour
// and the costumes' variance decide (a kept skin tone is skin), and the body zones come from the rest pose's shape
// (skb_zone_at). The low-detail and metal-only DObjs (visibility lookups 1 and 3) aren't labelled.
//
// A fighter's labels (its cache name, "mario") are built from its costume files on the disc, kept as
// "melee/skins/<name>", keyed by the disc, the taxonomy, the species table's entry and the overrides
// (data/skins/melee/<name>.toml), under MELEE_SKIN_VERSION.
#pragma once
#include "melee_model.h"
#include "skinbuild.h"

#define MELEE_SKIN_VERSION 3

typedef struct MeleeSkinIn {
    SkbModelIn in;
    SkbDraw *draw;
    const char **texname;
    char (*names)[12];
    char (*flat)[12];
    struct Mat43 *rest;
} MeleeSkinIn;
void melee_skin_in(const MeleeFighterModel *m, MeleeSkinIn *out);
void melee_skin_in_free(MeleeSkinIn *s);

// A fighter by its kind (kMeleeFighters' name the key).
SkLabels *melee_skin_fighter(s32 kind, bool build, bool full, char *err, size_t errlen);
// kind < 0: labelled alone.
SkSkin *melee_skin_attach(const MeleeFighterModel *m, s32 kind, u64 pack, s32 costume, bool build, char *err, size_t errlen);
const char *melee_skin_name(s32 kind);
