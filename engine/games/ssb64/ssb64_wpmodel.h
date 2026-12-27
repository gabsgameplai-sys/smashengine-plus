// ssb64_wpmodel.h — SSB64's weapons (projectiles) as render models, presentation only (nothing here is read by
// the sim). The game draws a weapon from its WPAttributes (ref: src/wp/wpmanager.c wpManagerMakeWeapon): a
// display list (WPAttributes.data) under one DObj, or a DObjDesc tree (WEAPON_FLAG_DOBJDESC), whose matrix
// kinds come from the kind's WPDesc, with the MObjs of p_mobjsubs and, for an animated one, the material and
// joint animations of p_matanim_joints / anim_joints (gcAddAnimAll).
//
// ssb64_wpmodel_load imports one weapon kind's lists through the GBI interpreter (ssb64_gbi.h), once per
// (kind, owner) and per variant the game switches at run time: a palette (the Luigi/Mario fireball's colours, the
// bomb's blink). The renderer picks the part per frame and poses it with ssb64_wpmodel_pose from the weapon's
// sim state. The joint animations (anim_joints) are played from the weapon's first frame
// (`frame` counted by the renderer, not the sim: divergence ssb64.vfx.weapon-models).
#pragma once
#include "rmodel.h"
#include "sm_hit.h"
#include "ssb64_common.h"

#define SSB64_WPM_VARIANTS 4
#define SSB64_WPM_NODES 16
#define SSB64_WPM_FPARTS 16   // parts per animation frame (a weapon whose material or DObj flags animate)

// How the DObj's matrix is built (ref: WPDesc.transform_types; sys/objdisplay.c gcPrepDObjMatrix, lb/lbcommon.c).
enum {
    SSB64_WPM_NONE,
    SSB64_WPM_BILLBOARD,     // Tra + kind 46 (0x2E): a camera-facing sprite, rotate.z about the view axis, scale x/y
    SSB64_WPM_BILLBOARD_Z,   // Tra + kind 70 (0x46, func_ovl0_800CA194): model axes = the camera's, rotated by rotate.z
    SSB64_WPM_BILLBOARD_XY,  // Tra + kind 71 (0x47, func_ovl0_800CA5C8): model axes = the camera's, rotated by x then y
    SSB64_WPM_RPY_SCALE,     // TraRotRpyRSca: the model's own orientation (roll/pitch/yaw) and scale
};

typedef struct SSB64WpModel {
    RmModel rm;
    u8 mode;                          // SSB64_WPM_*
    u8 nvar;                          // variants imported
    u8 nnodes;                        // DObjDesc nodes (1: a single list)
    u8 _pad;
    s16 part[SSB64_WPM_VARIANTS];     // RmModel part per variant, -1 none
    s8 parent[SSB64_WPM_NODES];       // node parent, -1 the root
    Vec3 t[SSB64_WPM_NODES], r[SSB64_WPM_NODES], s[SSB64_WPM_NODES];   // the nodes' rest transforms (DObjDesc)
    // the nodes' joint animation (anim_joints), played from the weapon's start: per frame and node the pose
    f32 speed;                        // the DObjs' anim_speed: the table's steps are this many animation frames
    s16 fpart[SSB64_WPM_FPARTS];      // RmModel part per animation frame (nfpart > 0), else part[variant]
    u8 nfpart;
    u16 nframes;                      // 0: not animated
    u8 loops;                         // the streams run on past the table: it repeats
    u8 _pad2;
    struct SSB64WpFrame *anim;        // [nframes * nnodes]
    f32 load_ms;
} SSB64WpModel;
typedef struct SSB64WpFrame { Vec3 t, r, s; } SSB64WpFrame;

// The ROM must be open. Loads the weapon's files through the ROM loader's arena (leaves it empty: never call it
// while a match's assets are being built, as ssb64_fighter_model_load). owner_kind = nFTKind of the fighter whose
// files the weapon uses (-1: any). False (err) when the kind has no model here.
bool ssb64_wpmodel_load(SSB64WpModel *m, s32 wp_kind, s32 owner_kind, char *err, size_t errlen);
void ssb64_wpmodel_free(SSB64WpModel *m);
// Whether the kind has a display list here at all (without loading it).
bool ssb64_wpmodel_known(s32 wp_kind, s32 owner_kind);

// The bone matrix that draws a single-list model at `pos`. right/up/back: the camera's axes in world space (unit
// length; the mode's rotation is taken in them). rot/scale: the weapon's DObj rotate (radians) and scale.
Mat43 ssb64_wpmodel_pose(u8 mode, Vec3 pos, Vec3 rot, Vec3 scale, Vec3 right, Vec3 up, Vec3 back);
// The RmModel part to draw at animation frame `frame` (animation units, as pose_tree's) in palette variant `var`.
s32 ssb64_wpmodel_part(const SSB64WpModel *m, s32 var, f32 frame);
// A tree's bone palette (m->nnodes matrices): the root as ssb64_wpmodel_pose (its rest rotate and scale
// combined with the weapon's), the rest under their parents, at animation frame `frame`.
void ssb64_wpmodel_pose_tree(const SSB64WpModel *m, f32 frame, Vec3 pos, Vec3 rot, Vec3 scale, Vec3 right, Vec3 up, Vec3 back,
                             Mat43 *pal);
// A held item's palette (ref: itMainSetFighterHold): its DObjs under a holder whose matrix is the hand joint's world matrix
// without its scale (lbcommon.c func_ovl0_800C9A38, matrix kind 0x52), and, the holder having taken the first DObjDesc
// (gcSetDObjTransformsForGObj walks it first), each DObj with the next DObjDesc's transforms (the last keeps its own).
// `scale`: the item's own DObj scale (the fan's swell).
void ssb64_wpmodel_pose_held(const SSB64WpModel *m, const Mat43 *hand, Vec3 scale, Mat43 *pal);
