// melee_hair.h — secondary motion of hair, capes and skirts, render side only.
//
// Melee moves a fighter's hair, cape and tail joints with its bone dynamics (melee_dyn.h). The sim
// runs them only where a hurtbox or a trace needs them, in its fixed link budget, and leaves every
// motion with per-animation chain trees (ftData.x2C->x10: Marth's and Roy's capes, Mewtwo's tail,
// Peach's and Zelda's hair) animation-driven. What you see of those is this module's: a copy of the
// fighter's pose that the same chain step (melee_dyn_chain) runs on once a sim tick, with the game's
// own parameters, including the motions' first-link table. It reads the sim and never writes it:
// hurtboxes, hitboxes and every trace stay on the sim's bones (claims melee.hair.*).
//
// ref: melee src/melee/ft/ftdynamics.c (ftCo_8009E7B4: which chains run from which link in a motion),
//      src/melee/lb/lb_00F9.c (lb_8001044C: the step)
#pragma once
#include "melee_dyn.h"
#include "melee_skel.h"
#include "sm_data.h"

#define MELEE_HAIR_SETS MELEE_DYN_SETS
#define MELEE_HAIR_LINKS 64

typedef struct MeleeHairDesc MeleeHairDesc;   // a fighter's chains in full, loaded with its model
typedef struct MeleeHair MeleeHair;           // one fighter entity's chains, as drawn

// Load ftData.x2C of the fighter at `fd` (`nactions` its action table's length) for the render. NULL when the
// sim runs every chain itself (no chains, or all within its budget with no per-animation trees).
MeleeHairDesc *melee_hair_desc_load(const DataArena *a, DataAddr fd, s32 nactions);
void melee_hair_desc_free(MeleeHairDesc *d);

MeleeHair *melee_hair_new(void);
void melee_hair_free(MeleeHair *h);

// Bring `h` up to the world's tick for fighter `e` (a step when the tick advanced by one, a restart on any
// other jump or a teleport). False: this fighter shows the sim's own pose.
bool melee_hair_update(MeleeHair *h, const MeleeHairDesc *d, const World *w, const Entity *e);
// The chains' joints (and their children) in the world matrices `cur` (the sim's joint order); `old`, if not
// NULL, the same for the previous tick's matrices. Either may be NULL.
void melee_hair_apply(const MeleeHair *h, const Skeleton *sk, MeleeMtx *cur, MeleeMtx *old);

// A still pose's chains, with no World (the select screen's fighter and the baked portraits: melee_model.c melee_clip_pose).
// The game runs every fighter's dynamics on its results and select screens too, so hair, tails and capes hang from a demo
// motion's pose rather than holding the animation's own joint rotations (Bowser's hair jutting forward). load_pose: every chain
// (the per-action tables unread), NULL when the fighter has none. settle: the chains started from `pose` (the caller's local joint
// poses, written) and stepped `steps` times against it held still: gravity, the natural direction, the limits and the colliders.
MeleeHairDesc *melee_hair_desc_load_pose(const DataArena *a, DataAddr fd);
void melee_hair_settle(const MeleeHairDesc *d, const Skeleton *sk, BonePose *pose, u32 steps);
