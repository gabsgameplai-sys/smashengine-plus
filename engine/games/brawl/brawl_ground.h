// brawl_ground.h — the logic of Brawl stages whose module moves their collision by its own rules (not a looping
// animation of the collision's model, which brawl_stage.h's motions cover): the state a stage's module keeps, stepped
// each frame as sim state (World.stage.game: BrawlGrState, so it rolls back), its collision objects placed and switched
// from it, and what the render side poses from it (brawl_gr_pose: the models' clips, offsets and visibility).
//
// Stages (research/brawl/stages.md has a section per stage):
//   Delfino Plaza (STGDOLPIC, module st_dolpic.rel): the platform tour. The town model (StgDolpic_Chikei) plays one of
//     16 legs (its CHR0s StgDolpic_Chikei__Cam<a>_<b>, location a to b, 1200 frames each) while the floating platform
//     (StgDolpicAshiba_Dodai1) and one of four sets of soft platforms (AshibaA..D) carry the fighters; at a stop the
//     platforms sink away (a sine over 240 frames and their Fade colour animation) and the fighters stand on the town's
//     own collision at that stop (collision sets 50..58, bound to StgDolpic_RantouPoint02..10), then the platforms rise
//     again and the next leg starts. The route is the module's table (stDolpic vf240 / vf244: each junction alternates
//     after a first random pick) and its timings are the stage's STDT parameters.
//   Luigi's Mansion (STGMANSION, st_mansion.rel) and PictoChat (STGPICTCHAT_en, st_pictchat.rel): see brawl_ground.c.
//
// Descriptor: MatchAssets.game_words[SM_GAME_BRAWL][BRAWL_WORD_GROUND], the address of big-endian words in the
// match's Brawl arena (BGD_*), 0 for a stage without logic.
#pragma once
#include "brawl_disc.h"
#include "sm_data.h"
#include "sm_stage.h"
#include "sm_world.h"

// BRAWL_GR_TABUU: Tabuu's arena ("adv/420101", the Subspace Emissary's 420101_2): no logic of its own; the kind tells his points (brawl_enemy_psa.c
// en_arena_map) that they are in their own arena's frame, not mapped onto a versus stage's floor.
enum { BRAWL_GR_NONE, BRAWL_GR_DOLPIC, BRAWL_GR_MANSION, BRAWL_GR_PICTCHAT, BRAWL_GR_TABUU };

// The stage's logic kind by its disc name (BRAWL_GR_NONE: none).
s32 brawl_gr_kind(const char *stage);
// The match's stage's logic kind (its descriptor's kind word; BRAWL_GR_NONE without one or on another game's stage).
s32 brawl_gr_world_kind(const World *w);

// Match setup: the stage's logic descriptor in `ar` (0 none), built from the stage's files (cached). `st` is the stage as
// brawl_stage_load made it: its objects' start flags are set here (the parts the stage starts without are off).
DataAddr brawl_gr_build(const BrawlFs *fs, const char *stage, Stage *st, DataArena *ar);

// The stage's frame (brawl_ground_step calls it after the looping motions): steps the logic, places and switches its
// collision objects.
void brawl_gr_step(World *w);

// --- render side -------------------------------------------------------------------------------------------------
// What the logic shows this frame, per model of the stage (by its MDL0 name): a clip of its own other than the one it
// plays on the stage clock (a CHR0 name in its BRRES, at a frame), its material animations' frame, an offset, and
// whether it is hidden; bones of the stage hidden by name; the scene (SCN0) to light it with, by name, at a frame.
#define BRAWL_GR_POSE_MODELS 32
#define BRAWL_GR_POSE_HIDE 8
typedef struct BrawlGrPoseModel {
    char model[40];           // (a name ending in '*': every model it starts)
    char clip[48];            // "" keeps the stage clock's
    f32 clip_frame;
    bool mat_frame_set;
    f32 mat_frame;            // the colour / texture animations' frame (with mat_frame_set)
    Vec3 offset;              // added to the model's root
    f32 scale;                // the model drawn at this size about the origin (0: 1)
    f32 scale_y;              // and then its height times this (0: 1), about the origin
    f32 rot_y, rot_z;         // and then turned (degrees) about y, then about z, about the origin (a node's XYZ order: Rz Ry)
    bool hidden;
    char follow_bone[40];     // "" none: the model is placed at this bone of follow_model (as posed this frame)
    char follow_model[40];
} BrawlGrPoseModel;
typedef struct BrawlGrPose {
    u32 n;
    BrawlGrPoseModel m[BRAWL_GR_POSE_MODELS];
    u32 nhide;
    char hide_bone[BRAWL_GR_POSE_HIDE][40];
    char scene[48];           // "" the stage's first scene
    f32 scene_frame;
} BrawlGrPose;

// False when the match's stage has no logic (out is cleared either way).
bool brawl_gr_pose(const World *w, BrawlGrPose *out);
