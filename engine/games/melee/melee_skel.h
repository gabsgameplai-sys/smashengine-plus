// melee_skel.h — a Melee fighter's skeleton as sim state: its pose (core Pose), animation
// players, blending, and bone world positions (ARCHITECTURE §2.6).
//
// The game keeps two JObj trees per fighter (ref: melee src/melee/ft/ftanim.c): the displayed
// skeleton (Pose.bone) and an animation skeleton (Pose.target). With no blend the state's
// animation drives the displayed skeleton directly; with blend frames the animation drives the
// animation skeleton and the displayed one moves toward it each frame (translation and scale
// lerped, rotation slerped as quaternions), which is also how Fall blends in FallF/FallB. Only
// the joints' local SRT matters to the sim: bones feed the collision diamond (ECB) through
// their world positions.
//
// A pose is indexed by joint (the depth-first order of the fighter's model, fp->parts). Joint 0
// is TopN, whose transform the game sets itself (position, facing, model scale).
#pragma once
#include "sm_anim.h"

#define MELEE_BONE_CLASSICAL SM_BONE_GAME0   // JOBJ_CLASSICAL_SCALE (HSD JObj flag 1 << 3)
#define MELEE_JOBJ_CLASSICAL_SCALE (1u << 3)
// FighterBone.flags_b0: bone dynamics move the joint (melee_dyn.h); the animation, the reset's
// rotation and the blend leave it alone.
#define MELEE_BONE_DYN (SM_BONE_GAME0 << 1)

// An HSD AObj group: every joint the clip has tracks for shares one frame and rate.
typedef struct MeleeAnimPlayer {
    ClipId clip;              // the attached clip (a handle: this is sim state)
    f32 frame, rate;          // AObj curr_frame, framerate
    f32 end;                  // AObj end_frame
    u8 active;                // the clip is attached (some joint has an AObj)
    u8 first_play, no_anim, loop;
    u8 classical;             // FigaTree.type bit 0: animated joints use classical scale
    u8 parts;                 // the clip's tracks name generic parts (FtPart), not joints: another
                              // kind's thrown animation, remapped through the fighter's part_joint
    u8 _pad[2];               // explicit padding: always zero (sm_entity.h)
} MeleeAnimPlayer;

// Static description the pose code needs, per character.
typedef struct MeleeSkelInfo {
    const Skeleton *skel;
    s16 transn;               // joint of FtPart_TransN (root motion), -1 = none
    s16 transn2;              // joint of FtPart_TransN2 (copied, not slerped, when blending)
    s16 inv_scale_joint;      // ftData.x8->x10: reset with scale 1/model_scaling
    f32 model_scaling;        // ftCo_DatAttrs.model_scaling
} MeleeSkelInfo;

// Initial pose: every joint at its rest SRT with its model flags (HSD_JObjLoadJoint).
void mskel_init(const MeleeSkelInfo *si, BonePose *b);
// Reset joints from TransN on to their rest SRT (ref: ftanim.c:ftAnim_8006FA58 / 8006FB88).
void mskel_reset(const MeleeSkelInfo *si, BonePose *b);
// Attach a clip (ref: ftanim.c:ftAnim_8006F4C8 + lbanim.c:lbAnim_8001E6D8, then
// HSD_JObjReqAnimAll at `frame` and HSD_AObjSetRate): joints with tracks take the clip's
// classical-scale flag.
// `c` is the clip `id` names. part_joint (ftPartsTable[kind]->part_to_joint, -1 none) maps the tracks of
// a parts clip (`parts`: melee_anim_node_map_parts) onto the fighter's joints (ref: ftanim.c:
// ftAnim_8006FCE4, ftparts.c:ftPartsRemap); it is unused otherwise.
void mskel_attach(MeleeAnimPlayer *p, BonePose *b, const Skeleton *sk, ClipId id, const struct Clip *c, f32 frame,
                  f32 rate, bool force_loop, bool parts, const s16 *part_joint);
static inline void mskel_detach(MeleeAnimPlayer *p) { p->active = 0; }
// The attached clip has a track on `joint` (lb_8000B074: the joint has an AObj).
bool mskel_drives(const MeleeAnimPlayer *p, const struct Clip *c, u16 joint, const s16 *part_joint);
// One HSD_JObjAnimAll step: advance the frame (not on the first play), wrap or stop, and write
// the clip's channels at the new frame. `c` is the clip p->clip names.
void mskel_step(MeleeAnimPlayer *p, const struct Clip *c, BonePose *b, const s16 *part_joint);
// Write the attached clip's channels at its current frame (no step) on the joints `mask` marks (mask[joint] != 0):
// a part handed back to the animation in the middle of a tick (ref: ftanim.c:ftAnim_80070CC4's ftAnim_8006FA58).
void mskel_resample(const MeleeAnimPlayer *p, const struct Clip *c, BonePose *b, const s16 *part_joint, const u8 *mask, u16 njoints);
// Blend `b` toward `t` for joints from TransN on (ref: ftanim.c:ftAnim_8006FE9C with
// lb_00B0.c:lb_8000C490); w = weight of `t`, winv = 1 - w as the game passes it. TransN and
// TransN2 are copied instead (FighterBone.flags_b4).
void mskel_blend(const MeleeSkelInfo *si, BonePose *b, const BonePose *t, f32 w, f32 winv);
// Copy `t` into `b` from TransN on (ref: ftanim.c:ftAnim_8006FF74).
void mskel_copy(const MeleeSkelInfo *si, BonePose *b, const BonePose *t);

// Set joints first..first+n-1 from a pose tree's SRT (ref: ftanim.c:ftAnim_8006FA58 with a
// joint tree other than the model's: the shield pose).
void mskel_set_pose(const MeleeSkelInfo *si, BonePose *b, u16 first, u16 n, const Vec3 *t, const Vec3 *r,
                    const Vec3 *s);
// Blend joints first..first+n-1 toward a pose tree by w (winv for the joint's own), TransN and
// TransN2 copied (ref: ftanim.c:ftAnim_80070010 / 80070108 with lb_00B0.c:lb_8000C868).
void mskel_blend_pose(const MeleeSkelInfo *si, BonePose *b, u16 first, u16 n, const Vec3 *t, const Vec3 *r,
                      const Vec3 *s, f32 w, f32 winv);

// World position of a joint (the translation column of its HSD JObj matrix; ref:
// jobj.c:HSD_JObjMakeMatrix, mtx.c:HSD_MtxSRT / HSD_MtxSRTQuat).
Vec3 mskel_world_pos(const Skeleton *sk, const BonePose *b, u16 joint);

// A joint's world matrix (HSD Mtx: rows are x, y, z; column 3 the translation).
typedef struct MeleeMtx { f32 m[3][4]; } MeleeMtx;
void mskel_world_mtx(const Skeleton *sk, const BonePose *b, u16 joint, MeleeMtx *out);
// Every joint's world matrix (out[njoints]), the same arithmetic as mskel_world_mtx per joint.
void mskel_world_all(const Skeleton *sk, const BonePose *b, MeleeMtx *out);
// The wide rule (sm_wide.h) over n joints' world matrices: stretched by k on x and z about (ox, oz), the neck's subtree carried along (neck < 0: nothing).
void mskel_wide_all(const s16 *parent, s32 neck, MeleeMtx *out, u32 n, f32 k, f32 ox, f32 oz);
// The wide rule's neck: `neckn` (the fighter's parts table's FtPart_NeckN as a joint; Melee's joints have no names) when it has one, else the
// skeleton's shape at its rest pose, a fork counting only limbs (sm_wide_find_neck_limbs: Kirby's and Jigglypuff's body, Ganondorf's,
// Yoshi's neck). -1 none.
s32 mskel_find_neck(const MeleeSkelInfo *si, s32 neckn);
// The same with joint `cj`'s world translation constrained to `cp` (an HSD position constraint,
// lb_00B0.c:lb_8000C1C0: a thrown fighter's XRotN on the thrower's TransN2).
void mskel_world_mtx_cns(const Skeleton *sk, const BonePose *b, u16 joint, s32 cj, Vec3 cp, MeleeMtx *out);
void mskel_world_all_cns(const Skeleton *sk, const BonePose *b, s32 cj, Vec3 cp, MeleeMtx *out);
// Every joint's world matrix of an n-joint tree in one pass (parents before children), for trees of
// any size (render-side stage models); scl[n] and has[n] are scratch.
void mskel_world_tree(const s16 *parent, const BonePose *b, u32 n, MeleeMtx *out, Vec3 *scl, bool *has);
// A point in a joint's space to world space (ref: MTXMultVec; lb_00B0.c:lb_8000B1CC).
Vec3 mskel_mtx_point(const MeleeMtx *m, Vec3 p);
// A root joint's matrix from its scale, Euler rotation and translation (ref: mtx.c:HSD_MtxSRT with
// no parent): an item's JObj, whose hitboxes are points in it.
void mskel_srt_mtx(MeleeMtx *out, Vec3 s, Vec3 r, Vec3 t);
// ref: sysdolphin mtx.c:HSD_MtxInverse
void mskel_mtx_inverse(const MeleeMtx *m, MeleeMtx *out);
