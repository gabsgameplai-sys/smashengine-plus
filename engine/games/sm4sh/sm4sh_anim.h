// sm4sh_anim.h — Smash 4 skeletons (model.vbn) and animations (.omo) as core Skeleton and Clip
// (ARCHITECTURE §2.6).
//
// VBN (claim sm4sh.fmt.vbn; tier 3: Smash Forge Filetypes/Models/VBN.cs): Wii U fighter
// skeletons are LITTLE-endian (" NBV" magic); stage models' are big-endian ("VBN ", the same
// layout; read for the render-side importer, sm4sh_model.h): u16 x2, u32 bone
// count, u32 x4 per-type counts, then per bone {char name[64], u32 type, u32 parent (0x0FFFFFFF
// = root), u32 id (the hash OMO nodes name it by)}, then per bone 9 f32: translation, rotation
// (Euler radians, R = Rz*Ry*Rx), scale.
//
// OMO (claim sm4sh.fmt.omo; tier 3: Smash Forge Filetypes/Animation/OMOOld.cs, checked on every
// Mario and Fox motion): big-endian "OMO ", u16 1, u16 3, u32 flags, u16 0, u16 node count, u16
// frame count, u16 frame size, u32 node table, u32 base-data offset, u32 frame-data offset.
// Node {u8 has (1 trans, 2 rot, 4 scale), u8 tflag, u8 rflag, u8 sflag, u32 bone id, u32 base
// offset (from base data), u32 key offset (within a frame)}. Base data and per-frame keys hold,
// in order, translation, rotation, scale of the components `has` names:
//   translation tflag 0x08: base min[3], range[3]; keys u16[3]: v = min + range * k/65535
//               tflag 0x20: base v[3] (constant);  tflag 0x04: keys f32[3]
//   rotation (quaternion xyz; w = sqrt(1 - x^2 - y^2 - z^2))
//               rflag&0xF0 0x50: base min[3], range[3]; keys u16[3], as translation
//                          0x60: base xyz[3], f32 step; keys u16: z += k * step/65535
//                          0x70: base xyz[3] (constant)
//                          0xA0: keys 8 bytes: three 20-bit components c/1048575*sqrt(2) -
//                                1/sqrt(2) and a 4-bit index of the component left out
//                                (0 x, 1 y, 2 z, 3 w), which is recomputed
//   scale       rflag&0x0F 2 or 3: base v[3] (constant); sflag&0xF0 0x80: min/range + u16[3]
// Each frame is a whole-frame sample; the game's end frame is frame count - 1 (the probe's
// motion end frame for every traced motion, claim sm4sh.anim.end-frame), and a looping motion
// wraps by that length (Run frame 21.3308 + rate 1.06654 -> 0.3973 with end frame 22).
//
// Clips: sampled tracks, one key per frame (one key for a channel that never changes). Values
// between whole frames interpolate linearly, which is what the Run root motion matches (claim
// sm4sh.anim.root-motion). Rotations stay the file's quaternions, an SM_CH_ROT_Q track played
// by normalised lerp the shorter way round (claim sm4sh.anim.frame-interp: the game's own blend
// is unread; Smash Forge slerps). A component the node doesn't animate has no track (the bone
// keeps its rest value). The skeleton's rest rotations are also given as quaternions
// (core.rest_quat, from the VBN's Euler angles).
#pragma once
#include "sm_anim.h"

typedef struct Sm4shBone {
    char name[64];
    u32 type, id;
    s32 parent;
    Vec3 t, r, s;
} Sm4shBone;

typedef struct Sm4shSkeleton {
    u32 nbones;
    Sm4shBone *bone;
    s32 trans_n;         // root-motion bone ("TransN"), -1 if absent
    s32 neck;            // the wide rule's neck (sm_wide.h): the bone named NeckN, else found from the rest pose's shape; -1 none
    u8 neck_named;       // 1 when it was the named bone
    Skeleton core;       // views of the arrays below
    s16 *parent;
    Vec3 *rt, *rr, *rs;
    f32 (*rq)[4];        // rest rotations as quaternions (core.rest_quat)
} Sm4shSkeleton;

// The wide rule's neck of a skeleton (sm_wide.h): the bone named NeckN (Smash 4 names its joints), else the shape rule on the rest pose
// (sm_wide_find_neck). Sets sk->neck and sk->neck_named; sm4sh_skeleton_load calls it.
void sm4sh_skeleton_find_neck(Sm4shSkeleton *sk);
bool sm4sh_skeleton_load(const u8 *vbn, u32 size, Sm4shSkeleton *out);
void sm4sh_skeleton_free(Sm4shSkeleton *sk);
s32 sm4sh_skeleton_find_id(const Sm4shSkeleton *sk, u32 id);
s32 sm4sh_skeleton_find(const Sm4shSkeleton *sk, const char *name);

typedef struct Sm4shClipInfo {
    u32 frames, nodes, frame_size, flags;
    u32 mapped, unmapped, bad;
    u32 fmt_trans[3], fmt_rot[4], fmt_scale[2];   // counts: t 08/20/04; r 50/60/70/A0; s const/interp
    bool root_moves;                              // TransN translation changes over the clip
} Sm4shClipInfo;

// Decode an .omo into a core Clip (joints = skeleton indices; NULL skeleton: node order).
// loops: whether the motion loops (vl flag, sm4sh_motion.h). NULL on a malformed file.
const Clip *sm4sh_clip_load(const u8 *omo, u32 size, const Sm4shSkeleton *sk, const char *name, bool loops,
                            Sm4shClipInfo *info);
void sm4sh_clip_free(const Clip *c);
// Add a part animation's tracks (a <fighter>pt1 / lhand / rhand pack's clip of the same name: the tail,
// the fingers) to a motion's clip: the part's joints take the part's tracks (main.pac holds the tail
// at rest). Takes both; returns the merged clip (claim sm4sh.anim.parts).
const Clip *sm4sh_clip_merge(const Clip *main, const Clip *part);

// How well a clip's rotation tracks play their keys: the largest angle (radians) between
// anim_track_eval_quat (f32) and a double-precision nlerp of the two keys around it, over every
// SM_CH_ROT_Q track at whole and half frames; the largest angle between consecutive keys; and
// the largest gap between nlerp and slerp of the same keys at quarter frames (what the choice
// between the two, claim sm4sh.anim.frame-interp, could change). Importer-side (libm).
typedef struct Sm4shRotError {
    f32 worst, whole, step, slerp_gap;
    u32 joint;
    f32 frame;
} Sm4shRotError;
