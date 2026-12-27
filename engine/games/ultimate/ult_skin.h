// ult_skin.h — Ultimate's side of the texture labels (engine/render/skinlabel.h, FRONTEND §3.18): what a
// fighter's models give the labeller, the labels in the import cache, and a loaded model's skin for the
// recolour. Render-side (library ultimaterender), run on importer threads under Ultimate's lock; never sim.
//
// A fighter's labels are built from every costume (fighter/<name>/model/body/c00..c07): each albedo texture
// (by its file's name) is one layout group per UV silhouette (sk_cover: the costumes whose meshes put the
// texture in the same place, IoU >= ULT_SKIN_IOU; a remodel or another layout is its own group). They are kept in the import cache ("ultimate/skins/<fighter>"), keyed by the official costumes'
// material files (the same whether data.arc or only its extraction cache is open), the taxonomy, the species
// table, the fighter's overrides file, under
// ULT_SKIN_VERSION. Building one imports all of its costumes: a few seconds; `ultmodeltool --labels all` builds
// every fighter's ahead.
//
// A model's skin (ult_skin_attach): its albedo textures matched to the fighter's labels by name and silhouette;
// the ones without a match (a remodel) labelled from this model alone
// (names, islands, colours; no variance), cached per (fighter, pack, slot); and the model's own colour per
// region (the recolour moves each region from where this costume has it).
#pragma once
#include "skinlabel.h"
#include "ult_model.h"

struct UltFs;

#define ULT_SKIN_VERSION 4
#define ULT_SKIN_IOU 0.85F

typedef struct UltSkinMap {
    s32 tex;                       // the model's RmModel texture (its albedo)
    SkTexMap map;                  // region ids (the model's numbering), w x h; island/cluster NULL
} UltSkinMap;

typedef struct UltSkin {
    SkLabels lab;                  // the regions (lab.tex unused: the maps are below, per model texture)
    u32 nmaps;
    UltSkinMap *map;
    f32 mean[SK_MAX_REGIONS + 1][3];   // this costume's colour per region (OKLab)
    u32 count[SK_MAX_REGIONS + 1];     // its texels sampled (0: the region isn't in this costume)
    u32 matched, alone, unlabelled;    // albedo textures: through the fighter's labels, labelled alone, neither
} UltSkin;

// The fighter's labels (folder name): from the import cache, else built when `build`, else NULL (err says why).
// full: the islands and clusters too (tools). Free with ult_skin_labels_free.
SkLabels *ult_skin_fighter(const char *fighter, bool build, bool full, char *err, size_t errlen);
void ult_skin_labels_free(SkLabels *l);
// A loaded model's skin (its RmModel must still hold its textures and draws: before the upload frees them).
// slot, pack: which costume it is (the alone labels' cache key). NULL when nothing could be labelled.
UltSkin *ult_skin_attach(const UltModel *m, const char *fighter, s32 slot, u64 pack, bool build, char *err, size_t errlen);
void ult_skin_free(UltSkin *s);
