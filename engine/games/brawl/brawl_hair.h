// brawl_hair.h — secondary motion of capes, hair, tails and the like, render side only.
//
// Brawl moves these bones with its own physics (soPhysicsModuleImpl "2nd" lines -> ph2ndaryController /
// ph2ndaryWorld, chains of rigid-body segments with ragdoll limits). The chains' definition is a Havok packfile
// in the fighter's Etc ARC (Fit<Name>MotionEtc.pac -> Fit<Name>Etc, children "W": hkRigidBody "ragdoll_<bone>"
// per segment, hkRagdollConstraintData per joint: pivot, twist limit, cone limit and plane limits).
//
// The sim keeps the animated pose; this module re-poses the chains over it for drawing, once a sim tick, with
// a position-based simulation of the tips of the segments under gravity, the data's limits and its one collision sphere
// per chain file (claim brawl.hair.body-sphere), the stage's lines (claim brawl.hair.ground) and the skirts' copied panels (claim
// brawl.hair.skirt-copy). It reads the sim and never writes it: hurtboxes, hitboxes and every trace stay on the animated bones.
// The game's solver is followed in part (claims brawl.hair.*, divergence brawl.hair.solver), with the fighters' wind areas (claim
// brawl.hair.wind) and the second step of the pre-collision lines (claim brawl.hair.pre-collision).
//
// ref: BrawlFuncMap ph2ndaryWorld::operationGravity / chCollisionGround2 / sameZelda / samePeach, ph2ndaryController::ph2ndaryMain,
//      ph2ndaryContainer::__ct (the data), soPhysicsModuleImpl::constructController (which files)
#pragma once
#include <stdio.h>
#include "brawl_brres.h"
#include "brawl_mdl0.h"
#include "brawl_wind.h"
#include "rmodel.h"

struct BrawlFs;
struct BrawlFighterFiles;
struct Stage;
typedef struct BrawlHairDesc BrawlHairDesc;   // a fighter's chains
typedef struct BrawlHair BrawlHair;           // one fighter entity's chains, as drawn

// Read the chains of a fighter (the Etc ARC's Havok children whose rigid bodies name bones of `mdl`). NULL: none.
BrawlHairDesc *brawl_hair_desc_load(const struct BrawlFs *fs, const struct BrawlFighterFiles *ff, const BrawlMdl *mdl);
// ... of one Havok file in memory (an item's own, e.g. the Rip Stick flower's stalk). NULL: none.
BrawlHairDesc *brawl_hair_desc_load_havok(const u8 *bytes, u32 size, const BrawlMdl *mdl);
void brawl_hair_desc_free(BrawlHairDesc *d);

BrawlHair *brawl_hair_new(void);
void brawl_hair_free(BrawlHair *h);

// Bring `h` to sim tick `tick` from the animated bones' world matrices `cw[nbones]` (the sim's pose, not
// interpolated). One step when the tick advanced by one (and `frozen`, a hitlag frame, is false); a restart on any
// other jump or when a bone moved further than `jump` in one tick. `ground` (NULL: none) is the stage as it is this tick, whose lines
// the chains' tips stay on the open side of, in units `ground_k` times the bones' (claim brawl.hair.ground).
// `wind[nwind]` (NULL: none) are the wind areas open this tick (brawl_wind_areas; claim brawl.hair.wind): a line whose root is in one is pushed.
void brawl_hair_update(BrawlHair *h, const BrawlHairDesc *d, const BrawlMdl *mdl, u32 tick, bool frozen, const RmMtx34 *cw,
                       const struct Stage *ground, f32 ground_k, const BrawlWindArea *wind, u32 nwind);
// The chains' bones in world[nbones]: the last tick's matrices blended toward this tick's by alpha (1: this tick's).
void brawl_hair_apply(const BrawlHair *h, const BrawlHairDesc *d, f32 alpha, RmMtx34 *world);
// A listing of the chains (brawlmodeltool --dump): each node's bone, whether it swings, its limits in degrees.
void brawl_hair_desc_dump(const BrawlHairDesc *d, const BrawlMdl *mdl, FILE *out);
