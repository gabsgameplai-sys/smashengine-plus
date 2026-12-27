// ult_swing.h — Ultimate's swing bones (capes, scarves, hair, tails, coats, aprons), render side only.
//
// The game moves a fighter's swing joints (the S_ chains) by its own physics over the animated pose, from two files in the
// fighter's motion folder (fighter/<name>/motion/body/c00):
//   swing.prc       swingbones: one entry per chain (start_bonename .. end_bonename) with a params struct per joint (airresistance,
//                   goalstrength, fallspeedscale, localgravity, inertialmass, the y / z angle limits, collisionsizeroot / tip,
//                   frictionrate, groundhit, windaffect, and the colliders it meets); the colliders on body joints (spheres, ovals,
//                   ellipsoids, capsules, planes); connections between the joints of neighbouring chains (skirts, aprons)
//   swingblend.prc  per motion (keyed by its animation file, "a02run.nuanmb") each joint's blend_rate between the animated pose (0)
//                   and the physics (1) and which forces apply (gravity, angle limit, collision ...); the win poses are 0
// The game's solver is native code of main (the parameter loader near 0x36b6d90 in 13.0.2; claim ult.swing.data) that is not lifted:
// this module is a position-based chain driven by the same data (claim ult.swing.solver, divergence ult.model.swing-physics).
//
// The sim keeps the animated pose (hurtboxes, hitboxes and traces stay on it); this module re-poses the chains over it for drawing,
// one step a sim tick, never writing the sim.
#pragma once
#include <stdbool.h>
#include "rmodel.h"
#include "sm_types.h"

struct UltFs;
struct UltModel;
typedef struct UltSwingDesc UltSwingDesc;   // a fighter's chains, colliders and per-motion blends
typedef struct UltSwing UltSwing;           // one fighter entity's chains, as drawn

// Read fighter `name`'s swing.prc / swingblend.prc against its model's bones. NULL: none (no file, or no chain names a bone).
UltSwingDesc *ult_swing_desc_load(struct UltFs *fs, const char *name, const struct UltModel *m);
void ult_swing_desc_free(UltSwingDesc *d);
u32 ult_swing_desc_nodes(const UltSwingDesc *d);   // simulated joints

UltSwing *ult_swing_new(void);
void ult_swing_free(UltSwing *h);

// Bring `h` to sim tick `tick` from the animated pose world[nbones] (the sim's, not interpolated; model bones). One step when
// the tick advanced by one and `frozen` (hit stop) is false; a restart on any other jump, a new fighter or `reset` (a rebirth).
// A chain whose anchor turns over (a mirroring fighter's facing change) or jumps carries its state with the anchor.
// `anim` is the motion's animation file hash (ult_fighter_model_motion_anim) for swingblend.prc.
void ult_swing_update(UltSwing *h, const UltSwingDesc *d, u32 tick, bool frozen, bool reset, const RmMtx34 *world, u32 nbones, u64 anim);
// The chains' joints (and everything under them) in world[nbones], drawn from the animated pose in world: the last tick's
// turns blended toward this tick's by alpha (1: this tick's).
void ult_swing_apply(const UltSwing *h, const UltSwingDesc *d, f32 alpha, RmMtx34 *world, u32 nbones);
