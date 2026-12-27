// ult_anim.h — Ultimate skeletons (.nusktb) and animations (.nuanmb) as core Skeleton and Clip
// (ARCHITECTURE §2.6).
//
// Both are SSBH files (claim ult.fmt.ssbh; tier 3: ultimate-research/ssbh_lib, ssbh_offsets.md):
// little-endian, "HBSS" at 0, the format magic at 0x10 ("LEKS" skeleton, "MINA" animation),
// u16 major, u16 minor at 0x14, the data from 0x18. Every pointer is a u64 relative to its own
// position (0 = null); an array is {u64 relative offset, u64 count}; a string is a u64 relative
// offset to a NUL-terminated name.
//
// Skeleton 1.0 (claim ult.fmt.nusktb): arrays at 0x18 bones {name, u16 index, s16 parent (-1 =
// root), u8, u8 billboard, u16 pad} (16 bytes), 0x28 world transforms, 0x38 their inverses,
// 0x48 local transforms (4x4 f32, rows are the matrix's columns: the fourth row is the
// translation), 0x58 their inverses. Bones are stored parents-first (the core's rule; half the
// fighters' files list a bone before its parent), with file_index keeping the file's numbering.
// The rest pose here is decomposed from the local
// transforms (translation, scale = column lengths, rotation as a quaternion: core.rest_quat, and
// as Euler XYZ with R = Rz*Ry*Rx for the Euler rest_rotate).
//
// Animation 2.0/2.1 (claim ult.fmt.nuanmb; tier 3: ssbh_data anim_data/v2/*.rs): at 0x18 f32
// final frame index (frame count - 1), u16, u16, name, groups[] {u64 type (1 transform,
// 2 visibility, 4 material, 5 camera), nodes[] {name (a bone name for transform groups),
// tracks[] {name, u8 track type (1 transform), u8 compression (1 direct, 2 const transform,
// 4 compressed, 5 constant), u16 pad, u32 frame count, u32 transform flags, u32 data offset,
// u64 data size}}}, then the data buffer (u64 offset, u64 size), into which tracks point.
//   Uncompressed transform: per frame {f32 scale[3], f32 rotation quaternion xyzw[4], f32
//   translation[3], u32 compensate scale} (44 bytes). Compensate scale (claim ult.anim.compensate-scale; tier 3: ssbh_data
//   TrackData::compensate_scale, read from the first frame or the compressed default): the joint's world transform undoes its
//   parent's own animated scale (rotation and scale only; its translation stays in the parent's scaled space).
//   Compressed: {u16 4, u16 flags (1 has scale, 2 uniform scale, 4 has rotation, 8 has
//   translation), u16 default-value offset, u16 bits per frame, u32 bit-stream offset, u32 frame
//   count} then 9 x {f32 min, f32 max, u64 bits} for scale xyz, rotation xyz, translation xyz,
//   then the default transform (44 bytes), then the bit stream. Each frame reads, LSB first:
//   scale (x only when uniform), rotation x y z, translation x y z, then one bit = w is
//   negative. A component with 0 bits or min == max takes the default value; otherwise
//   v = min + (max - min) * k / (2^bits - 1) (computed in double, as ssbh_data does). w =
//   sqrt(max(0, 1 - x^2 - y^2 - z^2)), negated by that bit.
//
// Clips: sampled tracks, one key per frame (a channel that never changes: one key). Translation
// and scale are linear between frames; the rotation is an SM_CH_ROT_Q track of the file's
// quaternions, normalised lerp between frames the shorter way round (claim
// ult.anim.frame-interp: ssbh_wgpu's playback, tier 3). The end frame is the file's final frame
// index (claim ult.anim.end-frame). Root motion: the bone "Trans" (Ultimate's TransN; claim
// ult.anim.root-bone).
#pragma once
#include "sm_anim.h"

typedef struct UltBone {
    char name[64];
    s32 parent;            // index in UltSkeleton.bone (parents first)
    s32 file_index;        // the bone's index in the .nusktb
    Vec3 t, r, s;          // rest pose: translation, Euler XYZ (R = Rz*Ry*Rx), scale
    f32 q[4];              // rest rotation as a quaternion (x, y, z, w)
    u8 billboard;          // the entry's billboard byte (+13): 0 none, 2 / 8 (ult_model.h ult_model_billboard)
} UltBone;

typedef struct UltSkeleton {
    u32 nbones;
    UltBone *bone;
    s32 trans;             // root-motion bone ("Trans"), -1 if absent
    s32 top;               // "Top" (the skeleton root), -1 if absent
    bool reordered;        // the file lists some bone before its parent (stored parents-first)
    Skeleton core;         // views of the arrays below
    s16 *parent;
    Vec3 *rt, *rr, *rs;
    f32 (*rq)[4];          // rest rotations as quaternions (core.rest_quat)
} UltSkeleton;

bool ult_skeleton_load(const u8 *d, u32 size, UltSkeleton *out, char *err, size_t errlen);
void ult_skeleton_free(UltSkeleton *sk);
s32 ult_skeleton_find(const UltSkeleton *sk, const char *name);
// The wide rule's neck (sm_wide.h): the joint named "Neck", else the skeleton's shape (sm_wide_find_neck at the rest pose); -1 none. *named: it was the name.
s32 ult_skeleton_neck(const UltSkeleton *sk, bool *named);

// A decoded transform track: per-frame values straight from the file.
typedef struct UltTransformTrack {
    char node[64];
    s32 joint;             // skeleton index, -1 if the node isn't a bone
    u32 frames;
    u8 compression;
    u16 cflags;            // compressed header flags (0 when uncompressed)
    u32 tflags;            // transform flags: 1 override translation, 2 rotation, 4 scale (the
                           // skeleton's rest value instead: a thrown motion takes the thrown
                           // fighter's own proportions; ssbh_data TransformFlags)
    f32 (*v)[10];          // per frame: scale xyz, quaternion xyzw, translation xyz
    u8 compensate;         // the transform's compensate scale (the first frame's, or the compressed default's): the joint does not inherit its parent's own
                           // scale (ult.anim.compensate-scale)
} UltTransformTrack;

typedef struct UltAnim {
    f32 final_frame;       // final frame index
    u16 major, minor;
    char name[64];
    u32 ntracks;
    UltTransformTrack *t;  // transform-group tracks only
    u32 nother;            // tracks in other groups (visibility, material, camera): not decoded
    u32 fmt[6];            // transform tracks by compression type (index = type)
} UltAnim;

// Decode an .nuanmb (sk may be NULL: joints stay -1).
bool ult_anim_parse(const u8 *d, u32 size, const UltSkeleton *sk, UltAnim *out, char *err, size_t errlen);
void ult_anim_free(UltAnim *a);

typedef struct UltClipInfo {
    u32 frames, tracks, mapped, unmapped;
    u32 fmt[6];
    bool root_moves;       // Trans translation changes over the clip
    size_t bytes;          // anim_clip_bytes of the clip
    size_t bytes_segments; // the same clip as one linear segment a frame, rotations as 3 Euler channels
} UltClipInfo;

// Build a core Clip from a decoded animation (tracks whose node is a bone). A channel that
// stays at one value is a single key. NULL if nothing maps.
const Clip *ult_clip_build(const UltAnim *a, const char *name, bool loops, UltClipInfo *info);
void ult_clip_free(const Clip *c);

// Largest angle (radians) between the clip's rotation (anim_track_eval_quat, f32) and a
// double-precision nlerp of the file's quaternions, over every mapped bone at every whole and
// half frame. whole_worst (optional) receives the worst at whole frames alone. slerp_gap
// (optional) receives the largest angle between nlerp and slerp of the same two keys at quarter
// frames: how much the choice between the two (ult.anim.frame-interp) could matter here.
f32 ult_clip_quat_error(const UltAnim *a, const Clip *c, u32 *worst_joint, f32 *worst_frame, f32 *whole_worst,
                        f32 *slerp_gap);

// Quaternion (x, y, z, w) -> Euler XYZ with R = Rz*Ry*Rx, and back. Importer-side (libm).
void ult_quat_to_euler(const f32 q[4], f32 out[3]);
