// sm_wide.h — the "wide" match rule (research/ui/weeb_wide.md): every fighter's skeleton stretched along the
// stage's x axis about its own origin, the neck and everything above it carried along unstretched, so the head
// keeps its proportions. A deliberate mod rule: there is no original to match, rule off is the games' own behaviour.
//
// The stretch is a world-space affine map applied to a fighter's joint world matrices, after the game has built
// them and before anything reads them. Hurtboxes, hitboxes, the shield, bone-following articles and the drawn
// model all read those matrices, so they agree by construction. The ECB / environment collision is not touched.
//   body joint   p' = (ox + k (p.x - ox), p.y, oz + k (p.z - oz))   the x and z components of every axis of its frame are stretched too
//   head joint   the matrix keeps its shape; its origin moves to where the neck's origin went (neck at N:
//                the shift is (k - 1)(N - o) in x and z), so the head is attached, unstretched
// k comes from MatchRules.wide (hundredths, 0 = off); o is the fighter's own x, z position. f32 only, no libm.
#pragma once
#include "sm_hit.h"
#include "sm_types.h"

struct World;

#define SM_WIDE_MIN 101      // MatchRules.wide: 1.01 ..
#define SM_WIDE_MAX 250      // .. 2.50 (a value outside is read as off)

// The factor of a World (1.0 when the rule is off). `wide` is MatchRules.wide.
static inline f32 sm_wide_k_of(u8 wide) { return wide >= SM_WIDE_MIN && wide <= SM_WIDE_MAX ? (f32)wide * 0.01F : 1.0F; }

// A joint's x after the stretch about ox, and the shift the head carries.
static inline f32 sm_wide_px(f32 k, f32 ox, f32 x) { return ox + k * (x - ox); }
static inline f32 sm_wide_shift(f32 k, f32 ox, f32 neck_x) { return (k - 1.0F) * (neck_x - ox); }
// The radius a hit sphere is tested with: the mean of the three axis factors (k, 1, k), which approximates the elongated hit shape.
static inline f32 sm_wide_radius(f32 k, f32 r) { return r * ((2.0F * k + 1.0F) * (1.0F / 3.0F)); }

// Row-vector 4x3 (Mat43: rows 0..2 the basis, row 3 the translation) and column-vector 3x4 (a Melee MeleeMtx).
void sm_wide_mat43_body(Mat43 *m, f32 k, f32 ox, f32 oz);
void sm_wide_mat43_head(Mat43 *m, f32 shift_x, f32 shift_z);
void sm_wide_mtx34_body(f32 (*m)[4], f32 k, f32 ox, f32 oz);
void sm_wide_mtx34_head(f32 (*m)[4], f32 shift_x, f32 shift_z);

// The neck of a skeleton from its shape. `parent[j]` (-1 root), `present[j]` (NULL: all) and the joints' world
// heights `y` at a reference pose. The highest joint is the head's tip; along the path from the root to it, the
// last joint with two or more other branches (the shoulders' fork, or the hips' where nothing is higher) is the
// chest, and the next joint on the path is the neck. -1 when there is no joint or the tip is the root.
s32 sm_wide_find_neck(u32 n, const s16 *parent, const u8 *present, const f32 *y);
// The same, where only a branch reaching `limb` joints deep (the branch's joint, its child, ...) counts towards the fork: a limb, not a
// head's ring of single joints (eyes, mouth, hair) or a hub of them. limb <= 1: every branch counts (sm_wide_find_neck).
s32 sm_wide_find_neck_limbs(u32 n, const s16 *parent, const u8 *present, const f32 *y, u32 limb);
// mask[j] = 1 when joint j is the neck or below it in the tree (the head's joints), else 0.
void sm_wide_head_mask(u32 n, const s16 *parent, const u8 *present, s32 neck, u8 *mask);
