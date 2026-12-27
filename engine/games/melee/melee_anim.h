// melee_anim.h — Melee fighter animations (FigaTree) -> core Clips (ARCHITECTURE §2.6).
//
// Pl<Xx>AJ.dat is a concatenation of small HSD archives, one per animation; the fighter's action
// table (ftData.xC, Fighter_WaitAnimData x4/x8) gives each one's offset and size. Each archive has
// one public root, "<...>_figatree", a FigaTree (ref: melee src/melee/lb/lbanim.h):
//   frames  the animation's end frame (AObj end_frame) -> Clip.length
//   flags   AObj flags (AOBJ_LOOP = 1<<29 -> Clip.loops, rewinding to frame 0)
//   nodes   s8[], terminated by -1: nodes[k] = number of FigaTracks for joint k
//   tracks  FigaTrack[], joint 0's tracks first, then joint 1's, ...
// Each FigaTrack is an HSD FObj descriptor: obj_type (HSD_A_J_*), value/slope fixed-point formats
// and a byte stream of keys (ref: melee src/sysdolphin/baselib/fobj.c).
//
// Joint numbering: AnimTrack.joint is the fighter's joint index, i.e. its index in fp->parts,
// the depth-first JObj order of the fighter model in Pl<Xx>Nr.dat; joint 0 is TopN.
// ref: melee src/melee/ft/ftparts.c:ftParts_SetupParts. Node k drives the k-th joint the action
// animates (ref: ftanim.c:ftAnim_8006F4C8): every joint, except optional parts (Link, Young Link,
// Kirby, and the generic "Taro" body; PlCo.dat pData[5][kind]) whose bit is clear in the action's
// flags. melee_anim_node_map builds that node -> joint map and melee_clip_load_mapped applies it;
// melee_clip_load uses node k = joint k, which is exact for fighters without optional parts.
// Generic parts (Fighter_Part) map to joint indices through PlCo.dat ftPartsTable[kind] (pData[4];
// `meleetool ISO parts KIND`). TransN, the root-motion joint whose translation the game reads into
// fp->x6A4_transNOffset (and strips from the pose) when the action flags' bit 31 (x594_b0) is set,
// is joint 1 for every fighter except Mewtwo and Mr. Game & Watch (joint 2). ref: ftanim.c:
// ftAnim_8006E054. States that use it take its per-frame z delta times facing as ground velocity
// (ref: ft_084E.c:ft_800850E0).
// The action flags' low 6 bits are the FigaTree's fighter kind (Fighter.x597_bits). Thrown-victim
// animations ("PlyTaro_...", kind 0x21) are numbered in Taro's joints; the game applies them to
// the victim through ftAnim_8006FCE4, which remaps joints through both kinds' ftPartsTable and
// drops translation tracks (and, via a loop quirk in lbanim.c:fn_8001E60C, every later track) of
// joints without parts flag b3. That remap is the consumer's job; it is not done here.
//
// Channels: HSD_A_J_ROTX..ROTZ (1..3) -> SM_CH_ROT_*, TRAX..TRAZ (5..7) -> SM_CH_TRA_*, SCAX..SCAZ
// (8..10) -> SM_CH_SCA_*. Rotations are Euler radians, translations model units. PATH (4) and the
// visibility/SETBYTE/SETFLOAT types are skipped and counted in MeleeClipInfo.
//
// Segments are the game's own: a key k with op CON/LIN/SPL0/SPL/SLP and wait w_k opens a segment
// of w_k frames from value p0 to p1 with slopes d0/d1, evaluated by the core's STEP/LINEAR/CUBIC
// forms, which are the same expressions as FObjUpdateAnim / splGetHelmite. After the last key the
// last segment keeps evaluating past its end (the game extrapolates it), which is what the core
// does with the last segment too. Melee's joint scale is clamped to |s| >= 1e-3 when applied
// (JObjUpdateFunc); that clamp is not in the clip and belongs to whoever applies scale.
#pragma once
// The visibility channels of a joint's animation (ref: jobj.c:JObjUpdateFunc): NODE sets the joint's
// JOBJ_HIDDEN (value <= 0.5 hides it), BRANCH the joint's and all its descendants'. Kept out of Clip
// (their channel is past SM_CH_COUNT): melee_clip_load_mapped collects them in MeleeClipInfo.vis on request.
enum { MELEE_CH_VIS_NODE = 11, MELEE_CH_VIS_BRANCH = 12 };
#include "sm_anim.h"
#include "sm_data.h"

typedef struct MeleeClipInfo {
    char root[96];           // the archive's root name
    s32 tree_type;           // FigaTree.type (bit 0: JOBJ_CLASSICAL_SCALE on every animated joint)
    u32 tree_flags;          // FigaTree.flags (AObj flags)
    f32 frames;              // FigaTree.frames
    u32 njoints;             // entries in nodes[]
    u32 nfobj;               // FigaTracks
    u32 op_count[8];         // opcode runs seen, by HSD_A_OP_* (0 and 7 are invalid)
    u32 unknown_ops;         // invalid opcodes (the FObj would stop there)
    bool want_vis;           // in: also keep the visibility tracks (NODE, BRANCH) in vis[] (caller frees)
    AnimTrack *vis;          // out: HSD_A_J_NODE / HSD_A_J_BRANCH tracks, channel MELEE_CH_VIS_*, in joint order
    u32 nvis;
    u32 skipped_tracks;      // obj_type not a rot/tra/sca channel (PATH, NODE, BRANCH, SET*)
    u64 skipped_types;       // bit n set: an HSD_A_J_ obj_type n (n < 64) was skipped
    u32 none_interp;         // updates with op_intrp == NONE (one-key streams; the game passes
                             // an uninitialised value); emitted as a constant of the key
    u32 key_flushes;         // KEY-op value flushes, emitted as steps
    u32 overruns;            // streams whose reads ran past the archive's data
    u32 unmapped_nodes;      // nodes beyond the joint map given to melee_clip_load_mapped
    s32 startframe_min, startframe_max;
    f32 track_end_min, track_end_max;  // clip time at which each track's last key is reached
} MeleeClipInfo;

// Same, with node k driving joint node_joint[k] (nodes past nmap keep joint = k and are counted in
// info->unmapped_nodes).
const Clip *melee_clip_load_mapped(DataArena *a, const u8 *aj_file_bytes, u32 offset, u32 size,
                                   const u16 *node_joint, u32 nmap, MeleeClipInfo *info);

// Node -> joint map of one of a fighter's own actions. opt_parts: the fighter's optional-parts
// record (PlCo.dat pData[5][kind], a Fighter_804D6540_t; 0 if none), parts_num: ftPartsTable
// [kind]->parts_num, anim_flags: the action's Fighter_WaitAnimData.x10. Joint i takes the next
// node unless it is optional part n and bit n of the flags' x594_bits (bits 9..21) is clear.
// ref: melee src/melee/ft/ftanim.c:ftAnim_8006F4C8, ftparts.c:ftParts_8007506C.
// Returns the number of entries written (the node count the FigaTree should have).
// A retargeted animation (FigaTree of another kind, the flags' low six bits: the thrown
// animations): nodes follow the source kind's parts and optional parts, land on the target's joint
// of the same part (ftPartsRemap), MELEE_NODE_SKIP where it has none, and all but the root joints
// take rotations only (ref: ftanim.c:ftAnim_8006F628).
#define MELEE_NODE_SKIP 0xFFFFu
#define MELEE_NODE_ROT_ONLY 0x8000u
u32 melee_anim_node_map_retarget(const DataArena *a, DataAddr src_parts, DataAddr src_opt, DataAddr tgt_parts,
                                 u32 anim_flags, u16 *node_joint, u32 max);
// The same for any target (a parts clip, MeleeAnimPlayer.parts): node -> the source kind's generic part
// (FtPart) | MELEE_NODE_PARTS. The loader keeps the tracks a rotation-only joint would drop and marks
// them MELEE_TRACK_ROT_DROP in AnimTrack.joint; the player drops them on a target joint that isn't one
// of the full ones (melee_skel.c), as melee_anim_node_map_retarget decides for a known target.
#define MELEE_NODE_PARTS 0x4000u
#define MELEE_TRACK_ROT_DROP 0x8000u
u32 melee_anim_node_map_parts(const DataArena *a, DataAddr src_parts, DataAddr src_opt, u32 anim_flags, u16 *node_joint,
                              u32 max);
// The parts whose joints take every track of a retargeted animation (FighterBone.flags_b3,
// ftParts_8007482C): TopN, TransN, XRotN, YRotN, HipN and part 52.
extern const u8 kMeleeFullParts[6];
u32 melee_anim_node_map(const DataArena *a, DataAddr opt_parts, u32 parts_num, u32 anim_flags,
                        u16 *node_joint, u32 max);

// Value at `frame` of one HSD_FObjDesc key stream (a texture, material or stage joint animation's
// track), run through the same FObj state machine as the clips. For render-side importers (menu
// art, material animations); no sim code calls it. False if the stream is empty or unreadable.
bool melee_fobj_eval(const DataArena *a, DataAddr fobjdesc, f32 frame, f32 *out);
// The same stream compiled once into a segment track (out->seg is heap-allocated; the caller frees
// it) for evaluation every frame (render-side animation players). *t_first: the first frame the
// track updates its target at (-startframe; the FObj applies nothing before). False if empty.
bool melee_fobj_compile(const DataArena *a, DataAddr fobjdesc, AnimTrack *out, f32 *t_first);
