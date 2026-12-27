// brawl_skel.h — Brawl bone matrices: a fighter's model posed by its motion, in world space
// (ARCHITECTURE §2.6). Hurtboxes, hitboxes and grab boxes read them (brawl_hit.c).
//
// NW4R builds each bone's local matrix as T * Rz*Ry*Rx * S from its SRT (the CHR0 value where the
// motion animates it, else the MDL0 rest value), with the rotation's sines from NW4R's tables
// (MTX34RotXYZFIdx, brawl_math.c), and a bone's world matrix as its parent's times its local
// (classic scale; ref: doldecomp/ogws src/nw4r/g3d/g3d_calcworld.cpp). The model's root matrix is
// the fighter's placement (brawl_skel_root). Matrices are Mat43 (sm_hit.h): rows 0-2 the images of
// the x/y/z axes, row 3 the translation.
#pragma once
#include "brawl_game.h"
#include "sm_hit.h"

// Local matrix from Euler XYZ radians, scale and translation (NW4R MTX34RotXYZFIdx, then S and T).
void brawl_mtx_srt(Mat43 *m, Vec3 s, const f32 r[3], Vec3 t);

// The fighter's model root: its position, facing (a rotation of lr * 90 degrees about y: the
// models face +z) and model scale (attribute 0xB4). ref: see brawl_skel.c.
void brawl_skel_root(const World *w, const Entity *e, Mat43 *out);
// Nana's model place while Popo's hand holds it (brawl_ft_popo.c)
bool brawl_popo_held_place(const World *w, const Entity *nana, Vec3 *out);

// Every bone's world matrix for the fighter's current motion frame. `out` has room for
// SM_MAX_BONES. Returns the number of bones.
u32 brawl_skel_pose(const World *w, const Entity *e, Mat43 *out);
u32 brawl_skel_pose_own(const World *w, const Entity *e, Mat43 *out);   // the own motion's pose, also on the frame a throw let it go
// The same without the wide rule's stretch (the ledge catch's placement reads the body's own bones: the environment is not touched by the rule).
u32 brawl_skel_pose_unwide(const World *w, const Entity *e, Mat43 *out);
// The same for drawing: scale-compensated nodes (the model's, not the hurtboxes' matrices; claim brawl.skel.scale-compensate)
// The node flags a fighter's skeleton carries (ResNodeData's, brawl_skeleton_core) are marked: scale compensation applies to a drawn pose only
#define BRAWL_NODE_DRAWONLY 0x80000000u
// An article's compensated node placed as nw4r's CalcWorldMtx_Maya_SSC_Apply does: the child's translation scaled by its parent's own scale (only the
// parent's rotation and scale are taken out). A fighter's drawn pose keeps the older composition (translation unscaled; claim brawl.skel.scale-compensate)
#define BRAWL_NODE_SSC_TSCALE 0x40000000u
u32 brawl_skel_pose_draw(const World *w, const Entity *e, Mat43 *out);
// The fighter is drawn with its holder's animation (held, thrown, swallowed, egged, carried): its own clip isn't drawn. Read only.
bool brawl_skel_pose_borrowed(const World *w, const Entity *e);
// Motion.getNodeRotate(node).x: the animation's local rotation about x (degrees) at the current frame
f32 brawl_skel_node_rx(const World *w, const Entity *e, s16 node);
// ... all three of its Euler channels at a frame of the current motion (degrees; brawl_skel.c)
void brawl_skel_node_rot_chan(const World *w, const Entity *e, s16 node, f32 frame, f32 deg[3]);
// The same before the leg IK (brawl_slope.c): the animation (and blend) alone.
u32 brawl_skel_pose_raw(const World *w, const Entity *e, Mat43 *out);

// The same for a given subaction and frame, with the model root `root` (tools and tests).
u32 brawl_skel_pose_at(const World *w, const Entity *e, s32 sub, f32 frame, const Mat43 *root, Mat43 *out);

// The core of it: bones of `sk` posed by `cl` at `frame` (the rest pose where cl is NULL or doesn't
// animate a channel); TransN's translation kept at rest when keep_transn_rest (motions that move the
// character); parents precede children. Root bones sit under `root` (identity if NULL).
u32 brawl_skel_pose_clip(const Skeleton *sk, const Clip *cl, f32 frame, s16 transn, bool keep_transn_rest,
                         const Mat43 *root, Mat43 *out);
u32 brawl_skel_pose_clip2(const Skeleton *sk, const Clip *cl, f32 frame, s16 transn, bool keep_transn_rest, s16 hold,
                          const Mat43 *root, Mat43 *out);
// A node value the code sets over the motion's (an enemy's program nodes: Tabuu's SparkBit bits, brawl_enemy.c): its Euler rotation (radians), or its
// translation times v[0].
enum { BRAWL_NODESET_ROT = 1, BRAWL_NODESET_TMUL = 2 };
typedef struct BrawlNodeSet { s16 node; u8 what; f32 v[3]; } BrawlNodeSet;
u32 brawl_skel_pose_clip_set(const Skeleton *sk, const Clip *cl, f32 frame, s16 transn, bool keep_transn_rest, const BrawlNodeSet *set, u32 nset,
                             const Mat43 *root, Mat43 *out);
// The posed matrices of a motion that moves the character, with TransN's frame-0 translation on the model (brawl_skel.c; hit parts only).
void brawl_skel_transn_first(const World *w, const Entity *e, Mat43 *m, u32 n);

// The wide rule (sm_wide.h, research/ui/weeb_wide.md): world-space stretch of a posed skeleton along x and z about (ox, oz), the neck and every bone
// below it carried unstretched (shifted to where the stretched neck's origin went). `m` are n world matrices of `sk` (any root).
void brawl_skel_wide(const Skeleton *sk, s16 neck, Mat43 *m, u32 n, f32 k, f32 ox, f32 oz);
// True when bone j is the neck or below it (the head's bones keep their shape under the rule).
bool brawl_skel_in_head(const Skeleton *sk, s16 neck, u32 j);
// The neck of a skeleton: the joint named NeckN, else HeadN, else BodyBN (`names`: the bones' names, may be NULL), else the shape rule of sm_wide_find_neck on the rest pose. -1 none.
s16 brawl_skel_find_neck(const Skeleton *sk, s16 transn, const char (*names)[48]);
