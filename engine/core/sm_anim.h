// sm_anim.h — skeletons and animation clips (ARCHITECTURE §2.6).
//
// A clip is a set of per-joint, per-channel tracks, in one of two forms:
// - Segments: a list of segments, each interpolating from (value_base, rate_base) to
//   (value_target, rate_target). That is the Hermite-segment form both SSB64's figatree streams
//   and Melee's HSD animation curves reduce to. Importers convert each game's stream into
//   segments by running the game's own parser.
// - Sampled: one key per whole frame, linear between them (quaternion nlerp for SM_CH_ROT_Q).
//   That is what Smash 4's .omo and Ultimate's .nuanmb store: 4 bytes a frame for a scalar
//   channel instead of a 32-byte segment, 16 for a rotation instead of three segments.
#pragma once
#include <stddef.h>

#include "sm_types.h"

typedef enum AnimChannel {
    SM_CH_ROT_X, SM_CH_ROT_Y, SM_CH_ROT_Z,
    SM_CH_TRA_X, SM_CH_TRA_Y, SM_CH_TRA_Z,
    SM_CH_SCA_X, SM_CH_SCA_Y, SM_CH_SCA_Z,
    SM_CH_ROT_Q,         // rotation as a quaternion (x, y, z, w); sampled tracks only
    SM_CH_COUNT
} AnimChannel;

typedef enum AnimSegKind { SM_SEG_NONE, SM_SEG_STEP, SM_SEG_LINEAR, SM_SEG_CUBIC } AnimSegKind;

typedef struct AnimSeg {
    f32 t_from;          // active from this time (frames from clip start)
    f32 t0;              // origin of the interpolation clock: local time = t - t0. Usually t_from,
                         // but a mid-segment edit (SSB64 SetTargetRate, length bumps) keeps the
                         // original origin.
    f32 length_inv;      // 1/duration for CUBIC; the switch time for STEP (game semantics)
    f32 value_base, value_target, rate_base, rate_target;
    u8 kind;             // AnimSegKind
} AnimSeg;

typedef enum AnimTrackForm { SM_TRACK_SEGS, SM_TRACK_SAMPLED } AnimTrackForm;

typedef struct AnimTrack {
    u16 joint;
    u8 channel;          // AnimChannel
    u8 form;             // AnimTrackForm (0: segments)
    u16 nseg;            // segments, or samples for SM_TRACK_SAMPLED (key k at frame k)
    union {
        const AnimSeg *seg;    // SM_TRACK_SEGS: sorted by t_from
        const f32 *sample;     // SM_TRACK_SAMPLED: nseg values, 4 each (x, y, z, w) for SM_CH_ROT_Q
    };
} AnimTrack;

// A clip in a match is named by its index in MatchAssets.clips (sm_assets.h), never by pointer,
// so sim state stays position-independent. 0 = no clip.
typedef u32 ClipId;

typedef struct Clip {
    const char *name;
    f32 length;          // frames until the end marker
    f32 loop_start;      // time to resume from when it loops
    bool loops;
    u32 game_flags;      // the game's per-clip flags (Melee: FigaTree.type)
    u16 ntracks;
    const AnimTrack *tracks;
} Clip;

typedef struct Skeleton {
    u16 njoints;
    const s16 *parent;   // -1 for the root; a parent precedes its children but in a few Smash 4 models (anim_joint_order)
    const Vec3 *rest_translate, *rest_rotate, *rest_scale;
    const f32 (*rest_quat)[4];   // rest rotations as quaternions (x, y, z, w), or NULL: games whose
                                 // clips rotate by SM_CH_ROT_Q (anim_pose_rest)
    const u32 *flags;    // the game's own joint flags (Melee: HSD JObj flags), may be NULL
} Skeleton;

// --- Pose: a skeleton's per-joint local transforms, which are sim state (§2.6) -----------
// Bone world positions feed hurtboxes, hitboxes, Melee's and Brawl's collision diamond and
// ledge boxes, so the pose lives in the entity. `bone` is the displayed pose. `target` is a
// second pose a game can animate and blend `bone` toward (Melee's animation skeleton).
// 200: Ultimate's largest skeleton is 193 bones (Sephiroth); Pit, Pyra/Mythra, Terry and others pass 140.
#define SM_MAX_BONES 200

enum {
    SM_BONE_QUAT = 1 << 0,        // r is a quaternion (x, y, z, w); otherwise Euler XYZ in r[0..2]
    SM_BONE_GAME0 = 1 << 8,       // bits from here up are the game's (Melee: JOBJ_CLASSICAL_SCALE)
};

// Rotations are radians. The Euler order is the game's: HSD (Melee) and NW4R (Brawl) both
// build R = Rz·Ry·Rx, i.e. rotate about X first, then Y, then Z (HSD mtx.c:HSD_MtxSRT).
typedef struct BonePose {
    Vec3 t, s;
    f32 r[4];
    u32 flags;                    // SM_BONE_*
} BonePose;

typedef struct Pose {
    BonePose bone[SM_MAX_BONES];
    BonePose target[SM_MAX_BONES];
} Pose;

// Value of one track at time t (frames). Out-of-range t clamps to the first/last segment.
// The cubic form is the one SSB64 uses (objanim.c gcGetInterpValueCubic); other games whose
// curves differ supply their own evaluator through the game module. A sampled track is linear
// between whole frames, v[i] + (t - i) * (v[i+1] - v[i]), held outside [0, nseg - 1]. (For an
// SM_CH_ROT_Q track this returns the x component, unnormalised; use anim_track_eval_quat.)
f32 anim_track_eval(const AnimTrack *tr, f32 t);

// Rotation of an SM_CH_ROT_Q track at time t: normalised lerp of the two keys around t, the
// second negated when their dot product is negative (the shorter way round), held outside the
// keys. The result is a unit quaternion (x, y, z, w). A track that isn't a sampled SM_CH_ROT_Q
// gives the identity.
void anim_track_eval_quat(const AnimTrack *tr, f32 t, f32 out[4]);

// Find a clip's track for (joint, channel), or NULL.
const AnimTrack *anim_find_track(const Clip *clip, u16 joint, u8 channel);

// Bytes a clip's tracks take (the Clip, its track array and their keys; not the name).
size_t anim_clip_bytes(const Clip *clip);

// --- quaternions (no libm: sm_sqrtf is the IEEE square root, polynomials for sin/cos) -------
// (x, y, z, w). Rotations compose as for R = Rz*Ry*Rx (Euler XYZ, the order above).
void anim_quat_normalize(f32 q[4]);          // the identity if q is zero
void anim_quat_nlerp(const f32 a[4], const f32 b[4], f32 u, f32 out[4]);   // shorter way round
void anim_euler_to_quat(const f32 e[3], f32 q[4]);                         // R = Rz*Ry*Rx

// A parent-first order of a skeleton's joints, for chaining their world matrices: index order, but a joint listed
// before its parent comes after it (Smash 4's Zero Suit Samus has her Paralyzer's cylinderLN / RN before their hinges,
// Robin, Ryu and Mega Lucario a helper or swing bone each; claim sm4sh.model.joint-order). A parent out of range, or a
// cycle, counts as no parent. Returns false when index order already is one (order[] is then 0 .. n - 1).
bool anim_joint_order(const s16 *parent, u16 n, u16 *order);

// --- poses for games that play clips as they are (Smash 4, Ultimate) -------------------------
// Rest pose: each joint's rest translation and scale, and its rotation as a quaternion when the
// skeleton has rest_quat (SM_BONE_QUAT set), else as Euler XYZ.
void anim_pose_rest(const Skeleton *sk, BonePose *b);
// Write a clip's tracks at time t into a pose: scalar channels into t/s/r, an SM_CH_ROT_Q track
// into r as a quaternion (setting SM_BONE_QUAT). Joints and channels without a track keep their
// values.
void anim_pose_apply(const Clip *clip, f32 t, BonePose *b, u16 njoints);
// The same for the joints `mask` marks (nonzero), the others untouched (NULL: every joint, anim_pose_apply). Each joint's value is
// its own tracks' alone, so the marked joints come out as anim_pose_apply leaves them.
void anim_pose_apply_mask(const Clip *clip, f32 t, BonePose *b, u16 njoints, const u8 *mask);
// Blend b toward t by w (0: b stays, 1: t): translation and scale linearly; rotation as a
// quaternion nlerp (the shorter way) when either bone holds a quaternion (an Euler one is
// converted first), else each Euler angle linearly. The result is a quaternion in that case.
void anim_pose_blend(BonePose *b, const BonePose *t, f32 w, u16 njoints);
