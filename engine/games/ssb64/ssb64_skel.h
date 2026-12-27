// ssb64_skel.h — an SSB64 fighter's skeleton as sim state (ARCHITECTURE §2.6): the joint tree,
// the joints' local transforms (Entity.pose) and their world matrices, which hitboxes and
// hurtboxes are placed with.
//
// The game keeps its joints as a DObj tree (ref: src/ft/ftmanager.c ftManagerMakeFighter,
// src/lb/lbcommon.c lbCommonSetupFighterPartsDObjs). fp->joints[] names them: 0 is TopN (the
// fighter's position, facing and model size), 1..3 TransN / XRotN / YRotN, and 4.. the model's
// joints from its DObjDesc list. TransN, XRotN, YRotN and a few model joints are "hidden parts"
// that each motion adds to or removes from the tree through its FTAnimDesc bits
// (ref: src/ft/ftmain.c ftMainSetStatus, ftMainUpdateHiddenPartID / AddHiddenPartID /
// EjectHiddenPartID). The tree's shape decides which animation stream drives which joint (streams
// are handed out in tree order, ref: lbcommon.c lbCommonAddFighterPartsFigatree) and each joint's
// parent in the world-matrix chain (ref: src/gm/gmcollision.c). The tree is small, so it lives
// in the entity as parent/child/sibling indices and follows the game's operations literally.
#pragma once
#include "sm_anim.h"
#include "sm_hit.h"
#include "ssb64_common.h"
#include "sm_data.h"
#include "gen/ssb64_tables.h"

#define SSB64_JOINTS 37          // FTPARTS_JOINT_NUM_MAX
#define SSB64_HIDDEN_MAX 27      // hidden-part bits in FTAnimDesc (3 named + 24 joint bits)
#define SSB64_DAMAGE_COLLS 11    // FTAttributes.damage_coll_descs
enum { SSB64_JOINT_TOPN, SSB64_JOINT_TRANSN, SSB64_JOINT_XROTN, SSB64_JOINT_YROTN, SSB64_JOINT_COMMON };

// FTAnimDesc bits (bitfield order, MSB first; ref: src/ft/fttypes.h FTAnimDesc)
#define SSB64_ANIM_XROTN 0x80000000u
#define SSB64_ANIM_YROTN 0x20000000u
#define SSB64_ANIM_ANIMJOINT 0x00000008u    // AObjEvent32 streams (gcParseDObjAnimJoint), not a figatree
#define SSB64_ANIM_TRANSLATE_SCALE 0x00000004u   // the motion's animation already fits the fighter: no translate_scales
#define SSB64_ANIM_SHIELDPOSE 0x00000002u
#define SSB64_ANIM_ANIMLOCKS 0x00000001u
#define SSB64_ANIM_LOW_MASK 0x0000001Fu   // flags that aren't hidden-part bits

// A character's skeleton data (read-only, per character, built at match setup).
typedef struct SSB64HurtDesc { s32 joint, placement, grabbable; Vec3 offset, size; } SSB64HurtDesc;
typedef struct SSB64Skel {
    s32 njoints;                           // 4 + DObjDesc entries
    Vec3 rest_t[SSB64_JOINTS], rest_r[SSB64_JOINTS], rest_s[SSB64_JOINTS];
    s8 depth[SSB64_JOINTS];                // DObjDesc id & 0xFFF (tree level), for joints >= 4
    u8 setup[SSB64_JOINTS];                // created when the fighter is made (setup_parts)
    u64 animlock;                          // bit j: joint j keeps its rest matrix (attr->animlock)
    s32 nhidden;
    struct { s32 root, parent, kind; } hidden[SSB64_HIDDEN_MAX];
    SSB64HurtDesc hurt[SSB64_DAMAGE_COLLS];
    s32 nhurt;
    s32 neck;                              // the wide rule's neck joint (sm_wide.h), from the rest tree's shape; -1 none
    f32 size;                              // attr->size (TopN's scale)
    Vec3 hit_detect_range;                 // attr->hit_detect_range
    // attr->translate_scales (Luigi's only): a per-joint factor on the animation's translation tracks, retargeting
    // Mario's shared animations onto his taller build. Off for motions flagged SSB64_ANIM_TRANSLATE_SCALE (his own).
    u8 has_translate_scales;
    Vec3 translate_scale[SSB64_JOINTS];
} SSB64Skel;

// Build from a fighter's attributes in the SSB64 data arena (`arena` NULL: the ROM loader's
// arena, during match setup). `motions` gives the hidden parts the character's motions use.
void ssb64_skel_build(SSB64Skel *sk, const DataArena *arena, vaddr32 attr, const SSB64MotionDesc *motions,
                      s32 nmotions);

// The joint tree (sim state, in the fighter's SSB64Ext). -1 = none.
typedef struct SSB64Tree {
    s8 parent[SSB64_JOINTS], child[SSB64_JOINTS], next[SSB64_JOINTS], prev[SSB64_JOINTS];
    u8 present[SSB64_JOINTS];
    s8 stream[SSB64_JOINTS];               // figatree stream (Clip track joint) driving each joint
    u8 _pad[2];                            // explicit padding: always zero (sm_entity.h)
    u32 anim_word;                         // FTAnimDesc of the current figatree
} SSB64Tree;

// The fighter's tree right after it is made (ref: ftManagerMakeFighter): TopN and the setup joints,
// every joint at its rest transform.
void ssb64_skel_init(const SSB64Skel *sk, SSB64Tree *t, BonePose *pose);
// A status change that loads a figatree with FTAnimDesc `word` (ref: ftMainSetStatus): add, move
// and remove hidden parts, reset every joint to its rest transform, hand out the animation streams,
// then detach TransN from the chain when the motion drives root motion with it.
void ssb64_skel_set_motion(const SSB64Skel *sk, SSB64Tree *t, BonePose *pose, u32 word);
// How many figatree streams a motion with FTAnimDesc `word` hands out: the joints of its tree
// below TopN, which is how many entries the figatree's header has for it.
s32 ssb64_skel_stream_count(const SSB64Skel *sk, u32 word);
// Apply a clip at `time` to the joints its streams drive (ref: ftParamUpdateAnimKeys).
void ssb64_skel_animate(const SSB64Skel *sk, const SSB64Tree *t, BonePose *pose, const Clip *c, f32 time);
// The factor on joint j's translation tracks under the current motion (ref: ftParamUpdateAnimKeys:
// fp->is_have_translate_scale, which ftMainSetStatus sets from the loaded motion's FTAnimDesc)
Vec3 ssb64_skel_translate_scale(const SSB64Skel *sk, const SSB64Tree *t, int joint);
// World matrices for every present joint: TopN from the fighter's position, model rotation and
// size; the rest down the tree (ref: gmcollision.c gmCollisionTransformMatrixAll and
// func_ovl2_800EDBA4). Animation-locked joints use their rest transform unless the motion
// unlocks them (FTAnimDesc animlocks bit; ref: ftparam.c ftParamSetAnimLocks).
void ssb64_skel_world(const SSB64Skel *sk, const SSB64Tree *t, const BonePose *pose, Vec3 pos, Vec3 rot, Mat43 *out);
// ... with TopN's scale given (a fighter's current joint scale: Kirby's air Final Cutter sets it to 1.0)
void ssb64_skel_world_sz(const SSB64Skel *sk, const SSB64Tree *t, const BonePose *pose, Vec3 pos, Vec3 rot, f32 size, Mat43 *out);
// The wide rule (sm_wide.h) over a tree's world matrices: stretched by k on x and z about (ox, oz), the neck and its joints carried
// along. Nothing when k is 1 or the skeleton has no neck. The sim's joints and the menu poses both go through this.
void ssb64_skel_wide(const SSB64Skel *sk, const SSB64Tree *t, Mat43 *world, f32 k, f32 ox, f32 oz);
// A point in a joint's space to world space, joint by joint up the tree, as the game places
// hitboxes (ref: gmcollision.c gmCollisionGetFighterPartsWorldPosition, before any matrix is cached).
Vec3 ssb64_skel_point(const SSB64Skel *sk, const SSB64Tree *t, const BonePose *pose, Vec3 pos, Vec3 rot, int joint, Vec3 p);
Vec3 ssb64_skel_point_sz(const SSB64Skel *sk, const SSB64Tree *t, const BonePose *pose, Vec3 pos, Vec3 rot, f32 size, int joint, Vec3 p);
// One joint's local matrix (ref: gmCollisionTransformMatrixAll).
void ssb64_joint_matrix(Mat43 *m, Vec3 t, Vec3 r, Vec3 s);
