// sm4sh_skin.h — Smash 4's side of the texture labels (engine/render/skinbuild.h, FRONTEND §3.18): what a Smash 4
// fighter model gives the labeller, the fighter's labels in the import cache, and a loaded costume's skin for the
// recolour. Render-side (library sm4shrender), run on importer threads under Smash 4's lock; never sim.
//
// Names (claim sm4sh.skins.names): a NUT texture has no name, only its hash, 0x40 <fighter> <costume x 4> <index>
// (Mario's cap 0x4011000D in c00, 0x4011040D in c01), so a texture's key is "nut_<hash>" with the costume bits
// (0xFF00) cleared, the same in every costume; each draw names its NUD mesh ("Mario_Hathead_VIS_O_OBJ"); the VBN
// bones give the body zones ("HeadN", "LHandN"). The fighters' materials say nothing of skin (no scattering or soft-lighting
// setting), so the draws are SK_DRAW_ANON (a kept skin tone is skin); one lit softly would count as scattering. Colour layers: map 0 and the second diffuse layer, map 1 (the eyes: the iris over the white and skin).
//
// A fighter's labels (its folder name) are built from every costume folder (model/body/c00..),
// kept as "sm4sh/skins/<name>", keyed by the image, the taxonomy, the species table's entry and the overrides
// (data/skins/sm4sh/<name>.toml), under SM4SH_SKIN_VERSION.
#pragma once
#include "skinbuild.h"
#include "sm4sh_fs.h"
#include "sm4sh_model.h"

#define SM4SH_SKIN_VERSION 4

typedef struct Sm4shSkinIn {
    SkbModelIn in;
    SkbDraw *draw;
    const char **texname;
    char (*names)[16];
    u8 *zone;
    struct Mat43 *rest;
} Sm4shSkinIn;
void sm4sh_skin_in(const Sm4shFighterModel *m, Sm4shSkinIn *out);
void sm4sh_skin_in_free(Sm4shSkinIn *s);

SkLabels *sm4sh_skin_fighter(const char *name, bool build, bool full, char *err, size_t errlen);
SkSkin *sm4sh_skin_attach(const Sm4shFighterModel *m, const char *name, u64 pack, s32 slot, bool build, char *err, size_t errlen);
