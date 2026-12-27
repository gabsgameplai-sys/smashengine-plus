// melee_trophy.h — Melee's trophies from the disc (render side, library meleerender; research/trophies.md): their list,
// their text, and each model with the placement the game's trophy screen gives it. Presentation only: nothing here
// is sim state and nothing is stored; the tables, the text and the models are read from the user's disc when asked
// (the disc must be open: melee_open).
//
// The data (ref: melee src/melee/ty/toy.c):
//   TyDataf.dat   tyModelFileTbl: per trophy id (0..292) the archive and joint symbol of its model ("TyMario.dat",
//                 "ToyMarioModel_TopN_joint"); tyModelFileUsTbl: the five a US disc swaps in (Toy_8030813C).
//   TyDatai.usd   tyInitModelTbl: per id the placement (X, Y, Z, model scale MS, stand scale SS, model yaw MD in
//                 degrees; Toy_803060BC fields 0..5), applied to the model's root joint by Toy_803087F4.
//   Ty<name>.dat  the trophy: one joint tree (ToyXModel_TopN_joint), rigid, textured, no animation.
//   TyStand.dat   the stand: ToyStandModel_TopN_joint, with its material animation action2 at frame 10 (the state the
//                 viewer leaves it in: _Toy_80307F64), at scale SS and 0.25 up (_Toy_80307BA0).
//   SdToy.usd     names (SIS_ToyData_E: string id + 3); SdToyExp.usd: descriptions (id + 3), the two info lines
//                 (id + 0x129 and id + 0x24F: the game and its release, or a fighter's special moves).
//   TyLight.dat   the lights (ScToyLightMaster0: ambient and three infinite lights).
//   TyMnView.usd  the camera (ScMenFigure_cam_int1_camera: eye (0, 0, 50) on the origin, fov 41.5, near 1, far 5000).
#pragma once
#include "melee_model.h"

typedef struct MeleeTrophyParams {
    s32 id;                 // the game's trophy number (0..292)
    char file[16];          // "TyMario.dat"
    f32 pos[3];             // X, Y, Z of the model's root
    f32 scale;              // MS
    f32 stand_scale;        // SS
    f32 yaw_deg;            // MD
} MeleeTrophyParams;

// A trophy's model: baked at its rest pose in the model's own space (the root at identity; the caller applies params).
typedef struct MeleeTrophyModel {
    MeleeTrophyParams p;
    MeleeItemModel im;      // rm (free it after upload with rm_free) and the parts to draw
    Vec3 bmin, bmax;        // the vertices' bounds, model space
} MeleeTrophyModel;

// The trophies on the disc (293 on a US disc), 0 when no disc is open or it has none. Cheap after the first call.
s32 melee_trophy_count(void);
// Trophy `index` (its position in the game's own order, which is the trophy number): any of the outputs may be NULL.
// `stem` is the model file without ".dat" ("TyMario"); name, series (the two info lines joined with " / ") and desc
// are the game's text as UTF-8 ("" when the disc has no US text). False for an index out of range.
bool melee_trophy_info(s32 index, char *stem, size_t nstem, char *name, size_t nname, char *series, size_t nseries, char *desc,
                       size_t ndesc);
bool melee_trophy_params(s32 index, MeleeTrophyParams *p);

// The bounds of a model's vertices (model space); zeros for none.
void melee_model_bounds(const RmModel *rm, Vec3 *mn, Vec3 *mx);
bool melee_trophy_model_load(MeleeTrophyModel *t, s32 index, char *err, size_t errlen);
void melee_trophy_model_free(MeleeTrophyModel *t);
// The stand (rm, parts): its model space as the game's, to be placed with MeleeTrophyParams.stand_scale and a 0.25 lift.
bool melee_trophy_stand_load(MeleeItemModel *m, char *err, size_t errlen);
// The lights of the trophy screen (TyLight.dat's set 0) for the app's mesh pass: at most `max` of them in `out`
// (MeleeLight, melee_model.h: type 0 ambient, 1 infinite with pos the direction toward the light), the count.
u32 melee_trophy_lights(MeleeLight *out, u32 max);
