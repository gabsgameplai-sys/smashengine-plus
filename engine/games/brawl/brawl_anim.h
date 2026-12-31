// brawl_anim.h — Brawl bone animations (CHR0 in Fit<Name>MotionEtc.pac) -> core Clips
// (ARCHITECTURE §2.6).
//
// Files: Fit<Name>MotionEtc.pac is an ARC holding two ARCs, Fit<Name>Etc and Fit<Name>Motion;
// the latter's only child is a BRRES whose "AnmChr(NW4R)" folder has one CHR0 per animation,
// named as the moveset's subaction table names them (subaction_flags[i].anim_name, e.g.
// "JumpSquat", "Wait1"). Bowser, Giga Bowser and the Alloys ship Fit<Name>Motion.pac instead.
// The skeleton is the MDL0 in the costume file Fit<Name>00.pac (or .pcs); bone i is MDL0 node id
// i, the index scripts, hitboxes and attributes use (claim brawl.anim.bone-index).
//
// CHR0 (ref: doldecomp/ogws src/nw4r/g3d/res/g3d_resanmchr.cpp, the NW4R g3d decomp; Brawl's
// NW4R reads the same formats; claim brawl.fmt.chr0):
//   header: 0x10 node dictionary, 0x14 name, 0x1C u16 frames, u16 nodes, 0x20 u32 policy
//   (1 = loop), 0x24 scaling rule. Each node, found by bone name: s32 name, u32 flags, then one
//   word per animated axis (scale: 1 if uniform else 3, then rotation 3, translation 3, each
//   present if FLAG_HAS_*): a constant f32 when the axis's CONST flag is set, else an offset
//   (from the node) to its key data.
//   FVS32/48/96 keys: {frame, value, slope}; the value between keys is the cubic Hermite through
//   the neighbouring keys with their slopes (per frame), exactly the core's CUBIC segment; before
//   the first key / after the last the end value holds. FVS32: u8 frame, 12-bit value
//   (scale*v + offset), 12-bit slope /32; FVS48: s16 frame /32, u16 value, s16 slope /256;
//   FVS96: f32 frame, value, slope.
//   CV8/16/32 (rotation only): one value per frame, linear between whole frames -> the core's
//   LINEAR segments.
// Clip.length is numFrame - 1, the frame Brawl's motion ends (or wraps, when looping) on, as the
// Dolphin probe shows (claim brawl.anim.end-frame); Clip.loops is the CHR0 policy.
// Rotations are Euler degrees in CHR0 (composed as NW4R MTX34RotXYZDeg); clips carry radians.
// Components a node doesn't animate: identity (scale 1, rotation/translation 0) unless the node's
// PATCH flag for that component says to keep the model's own value; identity components become
// constant tracks, patched ones get no track (= the skeleton's rest value).
// NW4R computes 1/(key span) with math::FInv; clips use an exact division (float-quirk divergence,
// DESIGN §2.1).
//
// CHR0 nodes without a bone in costume 00's model (shadow meshes such as ShdSayaM, other rigs'
// nodes such as LLegC, helpers such as cube9 / nw4r_root) are skipped and counted.
//
// Root motion: subactions with animation flag MovesCharacter (0x04) move the fighter by TransN's
// translation (brawllib_rs high_level_fighter.rs; claim brawl.anim.transn-root-motion).
#pragma once
#include "brawl_brres.h"
#include "sm_anim.h"

typedef struct BrawlClipInfo {
    char name[64];
    u32 version;           // CHR0 revision (4 in Brawl)
    u16 frames, nodes;
    u32 policy;            // 1 = loop
    u32 mapped, unmapped;  // nodes that found / didn't find their bone
    char first_unmapped[32];
    u32 fmt_count[8];      // rotation/translation/scale key formats seen: 0 const, 1 FVS32, 2 FVS48,
                           // 3 FVS96, 4 CV8, 5 CV16, 6 CV32
    u32 patched;           // components kept from the model (PATCH flags)
    u32 bad;               // key data outside the file / invalid formats
    bool trans_n_moves;    // the skeleton's TransN has a non-constant translation track
} BrawlClipInfo;

// Convert one CHR0 (bytes as found in the BRRES). With `skel`, node names map to bone indices;
// without, node k becomes joint k. NULL if it isn't a CHR0. The Clip owns its heap arrays.
// `bres` is the file the CHR0 came from (its node names live in the BRRES string table).
const Clip *brawl_clip_load(const BrawlBres *bres, const u8 *chr0, u32 size, const BrawlSkeleton *skel,
                            BrawlClipInfo *info);
void brawl_clip_free(const Clip *c);

// Animation flag 0x10 (byte 1 of the subaction's anim flags; tools label it "fixed rotation"): the bones under HipN keep the
// model's own translations, the CHR0's are ignored; HipN and its parents (XRotN, YRotN, TransN) still take the CHR0's. Drops
// those translation tracks from a clip brawl_clip_load just made (no track: the rest value). Most of Luigi's airborne CHR0s are
// keyed on Mario's skeleton (his nose, legs and arms at Mario's lengths) and carry the flag, and the Dolphin probe's hurtboxes
// and frames show Luigi's own proportions in them; LightThrowAirLw, Mario-keyed without the flag, is the game's stretched nose
// (claim brawl.anim.fixed-bone-trans). No HipN: unchanged.
void brawl_clip_rest_translation(const Clip *clip, const BrawlSkeleton *skel);
