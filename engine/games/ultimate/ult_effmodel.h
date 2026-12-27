// ult_effmodel.h — Smash Ultimate's effect models: the model folders an effect package's handles name beside (or instead of) an
// emitter set (claims ult.eff.handle-model, ult.vfx.effect-model). Render-side only (library ultimaterender), nothing here is sim state.
//
// A handle's model is the folder effect/<kind>/<owner>/model/<name lower-cased>/c00 next to its package: an ordinary model folder
// (model.numdlb / numshb / nusktb / numatb, the SFX_PBS materials of the fighters and stages) with one animation, model.nuanmb,
// that moves its bones, shows and hides its meshes and animates its materials. The effect plays it once from frame 0 on the
// request's matrix (ult_vfx.c), its life the clip's frame count.
//
// What is read: the bone transforms (a palette per frame, ult_model_clip_palettes), the visibility group (a mesh object hidden on a
// frame when its node's track says so, as a fighter's: claim ult.model.visibility), and the material group's CustomVector3 (the
// emission colour), CustomVector8 (the final colour and alpha: the fades) and CustomVector6 / 31 (the maps' uv transforms) per frame.
// Other animated vectors and the float / boolean tracks are not applied.
#pragma once
#include "rmodel.h"
#include "ult_model.h"
#include "ult_mdl.h"

struct Mat43;

// One part whose material the clip animates: its draw as imported and the tracks that rewrite it (an index into UltEffModel.track, ULT_NO_TRACK none).
typedef struct UltEffModelMat {
    s32 part;
    s16 emi, cv8;                 // the draw's emission stage / CustomVector8 stage (UltModelMesh), -1 none
    u32 t3, t8, t6, t31;          // the CustomVector3 / 8 / 6 / 31 tracks
    f32 base8[4];                 // UltModelMesh.cv8_base
    RmDraw tmpl;
} UltEffModelMat;

typedef struct UltEffModel {
    UltModel m;                   // the model; m.rm is kept (the adapter uploads one copy per live instance)
    u32 frames;                   // the clip's frame count (at least 1)
    u32 nslots;                   // palette entries (m.skin.nslots)
    struct Mat43 *pal;            // [frames][nslots] the posed palettes in model space; NULL: the rest pose (rest)
    struct Mat43 *rest;           // [nslots]
    u32 nparts;                   // m.rm.np
    u8 *def;                      // [nparts] shown by default (the mesh object's draw flag)
    u8 *vis;                      // [frames][nparts] shown on that frame; NULL: the defaults throughout
    u32 ntrack;
    UltMatTrack *track;
    u32 nmat;
    UltEffModelMat *mat;
    u32 vis_tracks, mat_tracks;   // tracks bound (tools)
} UltEffModel;

// Import the effect model folder `dir` ("effect/system/common/model/m_cmnflyingplate/c00") through the open loader (ult_open). False with err set.
bool ult_effmodel_load(const char *dir, UltEffModel *em, char *err, size_t errlen);
void ult_effmodel_free(UltEffModel *em);
// The folder of package `pkg`'s model `name` (ult_vfx's package names: "common", a fighter's folder, "stage/<n>", "<kind>/<owner>").
void ult_effmodel_dir(const char *pkg, const char *name, char *out, size_t cap);
// The frame `frame` (clamped to the clip, held at its last) placed by `place` (model space -> world): the palette in pal[*npal] (cap entries) and the
// parts shown in parts[] (returned count, pcap at most).
u32 ult_effmodel_pose(const UltEffModel *em, f32 frame, const struct Mat43 *place, struct Mat43 *pal, u32 cap, u32 *npal, u32 *parts, u32 pcap);
// The joints `names` of the folder `dir` over its clip, read from its skeleton and animation whether or not it has meshes (22 of the 54 folders are a
// skeleton only: the joints their handles' group sets ride, claim ult.eff.group-joint): ult_model_clip_joints's layout, NULL with no skeleton.
RmMtx34 *ult_effmodel_joints(const char *dir, const char *const *names, u32 nn, u32 *frames);
// Material i's draw at `frame` (its template with the animated vectors applied).
void ult_effmodel_material(const UltEffModel *em, u32 i, f32 frame, RmDraw *out);
