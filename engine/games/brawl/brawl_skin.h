// brawl_skin.h — Brawl's side of the texture labels (engine/render/skinbuild.h, FRONTEND §3.18): what a Brawl
// fighter model gives the labeller, the fighter's labels in the import cache, and a loaded costume's skin for the
// recolour. Render-side (library brawlrender), run on importer threads under Brawl's lock; never sim.
//
// Names (MDL0, claim brawl.skins.names): each texture is its TEX0's name, the same in every costume file of a
// fighter (FitMario00.pac .. FitMario06.pac: "MarioBody", "MarioEye..."); each draw names its material
// ("Mario_Hige", "lambert3"); the bones' names give the body zones ("HeadN", "LHandN", "LFootJ"). A draw without
// a UV-mapped albedo but with a TEV colour constant or vertex colours is a flat source keyed "@<material>".
//
// A fighter's labels (its cache name, "mario") are built from every costume file of the disc (Fit<Name><NN>.pac),
// kept as "brawl/skins/<name>", keyed by the disc, the taxonomy, the species table's entry and the fighter's
// overrides (data/skins/brawl/<name>.toml), under BRAWL_SKIN_VERSION. A costume whose textures no group covers is
// labelled alone when drawn.
#pragma once
#include "brawl_model.h"
#include "skinbuild.h"

#define BRAWL_SKIN_VERSION 3

// A model as the labeller sees it (the arrays it owns; in.rm points at m->rm).
typedef struct BrawlSkinIn {
    SkbModelIn in;
    SkbDraw *draw;
    const char **texname;
    char (*flat)[48];
    u8 *zone;
    struct Mat43 *rest;
} BrawlSkinIn;
void brawl_skin_in(const BrawlFighterModel *m, BrawlSkinIn *out);
void brawl_skin_in_free(BrawlSkinIn *s);

// The fighter's labels by its cache name ("mario"): from the import cache, else built when `build`; NULL with err.
// full: islands and clusters too (tools, the studio).
SkLabels *brawl_skin_fighter(const char *name, bool build, bool full, char *err, size_t errlen);
// A loaded costume's skin (its RmModel must still hold its textures): `name` the fighter's cache name (NULL or
// unknown: labelled alone), slot which costume it is (the alone labels' key).
SkSkin *brawl_skin_attach(const BrawlFighterModel *m, const char *name, s32 slot, bool build, char *err, size_t errlen);
