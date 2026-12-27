// brawl_stage.h — Brawl stage collision (stage/melee/STG<NAME>.PAC) -> core Stage (sm_stage.h).
//
// The Pokemon Trainer's points (StagePoint.game_kind): BRAWL_PT_START | n (PokeTrainer<n>N: where player n's Trainer starts) and
// BRAWL_PT_AREA | area << 4 | end (end 0 / 1: the two ends of the walking area his model 101 names, PokeTrainer<area>0 and <area>E).
// Claim brawl.pokemon.trainer-area.
#define BRAWL_PT_START 0x7000
#define BRAWL_PT_AREA 0x7100
//
// File: STG<NAME>.PAC is an ARC whose child 1 is a compressed ARC ("2") holding the stage's
// models (type 2), its collision data (type 1 index 2, no magic), STPM parameters, SCLA
// materials, and more. The stage position model ("stagePosition", type 2 index 100 on most stages) places spawn/respawn points,
// the blast zone and the camera limits as bones.
//
// Collision data (tier 3: BrawlCrate BrawlLib/SSBB/Types/CollisionDef.cs; claim brawl.fmt.coll):
//   header 0x28: s16 points, s16 planes, s16 objects, s16 unk, s32 point/plane/object offsets
//   point: f32 x, y
//   plane (0x10): s16 point1, point2, s16 link1, link2 (the plane joined at point1 / point2, -1 none),
//     s32 -1, u16 type (low 4 bits: 1 floor, 2 ceiling, 4 right wall, 8 left wall; 0x10 characters,
//     0x20 items, 0x40 Pokemon Trainer, 0x80 Bucculus, 0x100 crush), u8 material flags (0x01 drop
//     through, 0x04 rotating (type from the angle), 0x08 super-soft, 0x20 left ledge, 0x40 right
//     ledge, 0x80 no wall jump), u8 material (terrain id)
//   object (0x6C): s16 first plane, s16 plane count, 3 x s32, u16 flags, s16, box min/max, s16 first
//     point, s16 point count, s16, s16 bone index, char model[32], char bone[32] (moving parts)
//
// Bone-bound objects (moving parts) keep their points in the bone's space; the loader places them by
// the named model's rest pose (the bone's world matrix). A bound object whose model has a looping CHR0 of
// its own name that moves the bone (Smashville's platform: StgVillageFuyuuAshiba) gets a motion
// (BrawlStageMotion): the bone's transform at every frame of the loop, baked relative to that rest
// placement as the object's offset / linear part (sm_stage.h), which the sim plays by world tick
// (brawl_ground_step, brawl_env.h). Bound objects without one stay at rest (Yoshi's Island's tilt, Lylat
// Cruise: their modules drive them; not simulated). The animation's frame at world tick 0 is a per-stage
// constant read off the Dolphin probe (claim brawl.stage.village-platform).
// Collision sets a stage's module switches on only at times are left out by a per-stage table
// (WarioWare's second set, "nodeIndex": a wide floor for some microgames, off in normal play; claim
// brawl.stage.madein-collision); info->skipped_collisions counts them.
// Only planes typed for characters (0x10) are kept (the rest are for items, Pokemon Trainer or
// Bucculus alone). Mapping: the k-th kept plane -> StageLine k (in stored order: the game's line ids
// on a stage whose planes are all kept, as Final Destination's are), each a 2-vertex polyline whose
// first vertex carries the surface. Kinds: floor/ceiling/right wall -> RWALL (faces +x, the
// right side of a solid)/left wall -> LWALL, checked against geometry (brawl_stage_load counts
// disagreements; a "rotating" plane or type 0 takes its kind from the segment's direction). Flags:
// drop through -> SM_SURF_PASS, left ledge -> SM_SURF_LEDGE_L (the ledge at the line's left end,
// grabbed facing right), right ledge -> SM_SURF_LEDGE_R, no wall jump -> SM_SURF_NO_WALLJUMP,
// super-soft -> SM_SURF_SUPERSOFT. material = the material byte; game_flags = type | material
// flags << 16. prev/next = the links at the line's low/high end (sm_stage.h).
// Points: the position model (the BRRES holding a model named "stagePosition", else type 2 index 100;
// WarioWare keeps it at index 200) has <Name>N bones (each has an <Name>E twin at the same place):
// Player<k>N -> SPAWN k, Rebirth<k>N -> RESPAWN k, Item<k>N -> ITEM, the rest (CamCntrN, Pikmin,
// Lucario, PokeTrainer, Iceclimber anchors) -> OTHER; game_kind = the bone index. k is the game's
// own 0-based number; which player gets which point is the game's business (in the probe's 2-player
// Final Destination match port 0 starts at Player1N, x = +60; claim brawl.stage.spawn-order). Blast zone: bones Dead0N (top-left) and Dead1N (bottom-right); camera: CamLimit0N / 1N
// (claim brawl.stage.position-bones).
#pragma once
#include "brawl_disc.h"
#include "sm_stage.h"

typedef struct BrawlStageInfo {
    char path[128];
    u32 ncollisions;           // collision data children merged
    u32 npoints, nplanes, nobjects;
    u32 kind_mismatch;         // planes whose stored type disagrees with their direction
    u32 typeless;              // planes with type 0 or the rotating flag (kind from geometry)
    u32 bound_objects;         // collision objects bound to a bone (moving parts)
    u32 unplaced_objects;      // bound objects whose model or bone wasn't found (left in bone space)
    u32 skipped_planes;        // planes that don't collide with characters (no type 0x10): not lines
    u32 rotated_positions;     // position bones under a rotated/scaled parent (positions then approximate)
    u32 skipped_collisions;    // collision sets left out (switched on by the stage's module at times)
    u32 moving_objects;        // bound objects with a motion (BrawlStageMotions)
    bool have_positions, have_blast, have_camera;
    // The first STPM entry's camera parameters (Stage::testStageInfoInit 0x8092D6B0 reads them at the entry): the floats at
    // entry + 0x28 .. 0x58, in order (fov degrees, min distance, max distance, tilt, tilt (mode 2), 0x3C, 0x40, 0x44, 0x48, 0x4C, 0x50, 0x54, 0x58).
    // Claim brawl.camera.stage-params.
    bool have_stpm_cam;
    f32 stpm_cam[13];
    char point_name[64][24];   // position-model bone name of Stage.points[i] (first 64)
    char obj_model[32][33];    // the model and bone a bound Stage.objects[i] names (first 32; "" static)
    char obj_bone[32][33];
    f32 obj_place[32][6];      // a bound object's rest placement of its bone-local points: world = L p + t, {L row-major 2x2, t.x, t.y}
    // The stage's STDT (type 1 index 20: {"STDT", u32, 8 bytes, u32 data offset}): the gimmick parameters its module reads (the
    // ground's param block, grGimmick vfa8), as words from the data offset (first 128). Claim brawl.stage.stdt.
    u32 nstdt;
    u32 stdt[128];
    // The stage's first TBRM (type 1, Hanenbow's index 21: {"TBRM", u32 count, 8 bytes, u32 offsets[count]}, a stDataContainer the
    // module reads entries of: Hanenbow's launch patterns), its bytes from the start (first 256; ntbrm 0 none).
    u32 ntbrm;
    u8 tbrm[256];
    // The stage's collision-attribute table (SCLA, stCollisionAttrParam): per floor material the effect the by-material PSA requests (11 1A / 1B / 1C =
    // dash-run / turn / landing-attack smoke) ask for first, and whether the script's own effect is still requested (claim brawl.fx.material-table);
    // and its floor friction (claim brawl.ke.floor-friction).
    u32 nmatfx;
    struct BrawlMatFx { s32 id; u8 keep[3]; u32 eff[3]; f32 friction; } matfx[32];
} BrawlStageInfo;

// A moving collision object: its transform at each frame of a loop, relative to its rest placement.
#define BRAWL_STAGE_MAX_MOTIONS 8
typedef struct BrawlStageMotion {
    s32 object;                // Stage.objects index
    u32 period;                // frames per loop (the CHR0's frame count)
    u32 phase;                 // the animation's frame at world tick 0
    f32 *xf;                   // [period][6]: offset x, y, then lin[4] (sm_stage.h StageObject)
} BrawlStageMotion;
typedef struct BrawlStageMotions {
    u32 n;
    BrawlStageMotion m[BRAWL_STAGE_MAX_MOTIONS];
} BrawlStageMotions;

// A stage's file: stage/melee/STG<name>.PAC for a versus stage (name as on the disc, e.g. "FINAL", "BATTLEFIELD"); a name
// "adv/<LLSSPP>" is a Subspace Emissary level file, stage/adventure/<LLSSPP>.pac, whose child 1 ("<LLSSPP>_2") is laid out as a
// versus stage's child 1 (models, collision, position model, STPM): Tabuu's arena, "adv/420101" (research/brawl/tabuu.md section 12).
#define BRAWL_STAGE_ADV_PREFIX "adv/"
void brawl_stage_path(const char *name, char *out, size_t n);
// Load the stage's file (brawl_stage_path). The Stage's arrays are heap-allocated; free with brawl_stage_free.
bool brawl_stage_load(const BrawlFs *fs, const char *name, Stage *out, BrawlStageInfo *info);
// The same with the moving objects' motions (motions may be NULL); free them with brawl_stage_motions_free.
bool brawl_stage_load_motions(const BrawlFs *fs, const char *name, Stage *out, BrawlStageInfo *info,
                              BrawlStageMotions *motions);
void brawl_stage_free(Stage *st);
void brawl_stage_motions_free(BrawlStageMotions *m);
// The stage's animation clock at world tick 0 (the motions' phase; 0 for stages without one): the render
// side poses the stage's models on the same clock (brawl_model.h brawl_stage_eval).
u32 brawl_stage_clock0(const char *name);
