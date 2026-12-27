// brawl_gimmick.h — the moving parts of Brawl stages whose module runs them (st_<name>.rel, read through the lifter:
// research/brawl/lift.md; research/brawl/stages.md has a section per stage).
//
// What is simulated (World.stage: the collision objects' transforms and SM_OBJ_OFF, plus BrawlGimmickState in
// StageState.game, all sim state that rolls back):
//   - Green Hill Zone (st_greenhill, grGreenhillBreak): the three crumbling pieces of the dip in the middle. Each has 125
//     points and a lifetime drawn in [5400, 9000) frames; when its points run out or its lifetime ends it crumbles (each piece
//     on its own), its collision goes 25 frames later and comes back 1200 frames after that with 60 frames of blinking, and its
//     cycle starts over. The fighters' hits (their hitboxes against the piece's three spheres of radius 10) take the points
//     away. A piece's ledge at a seam is there while the piece across the seam is crumbled. Claims brawl.stage.greenhill-*.
//   - Hanenbow (st_plankton, grPlanktonAshiba / grPlanktonAshibaLeft): the leaves turn about their stems when hit (8
//     degrees under 30 damage, 16 from 30 on, reversing at the limits +24 / -10; the big leaf at the bottom left starts at 52
//     and keeps to 25..60), carrying what stands on them, and come back toward rest 2 degrees (the left leaf 1) every 180
//     frames. Its creatures (grPlanktonHanenbou): launched from the left leaf by a scheduler (single launches, random patterns),
//     they fly and bounce off the leaves' lines, each bounce a note and a leafB flash, and splash into the water. A fighter
//     landing on a leaf plays its note and starts a water ring; the flower comes out while the tree's six leaves are at 14
//     hits. Claims brawl.stage.plankton-*.
//   - Lylat Cruise (st_starfox, stStarfox and stLoaderStageStarFox): the background's cycle (the asteroid field, then the others in
//     a shuffled order: deep space, Corneria, the battleship), each shown for its own time, the warps between them (the tunnel's three
//     models, the warps' scenes, the ship's Warp motion) and the ship's motion for each background, its sounds (the warps', each
//     background's own sequence) and the stage's ambient sound. Presentation only: nothing it does touches a fighter (the warps' and
//     Corneria's winds and the ship's tilt are left out, divergence brawl.stage.lylat-extras). Claim brawl.stage.lylat-cycle.
//   - Norfair (st_norfair): its lava (the rising floor, the waves, the side walls) and the escape capsule are left out (hazards
//     off; divergence brawl.stage.norfair-hazards); the capsule's collision is off, the platforms stay where the file puts them.
//
// Descriptor: MatchAssets.game_words[SM_GAME_BRAWL][BRAWL_WORD_GIMMICK] (0 none), big-endian words built at match setup from
// the stage file (its STDT parameters and the bound objects' placements): word 0 the BRAWL_GIMMICK_* kind, then the kind's
// block (brawl_gimmick.c).
#pragma once
#include <stdio.h>

#include "brawl_stage.h"
#include "sm_world.h"

enum { BRAWL_GIMMICK_NONE, BRAWL_GIMMICK_GREENHILL, BRAWL_GIMMICK_PLANKTON, BRAWL_GIMMICK_NORFAIR, BRAWL_GIMMICK_MANSION, BRAWL_GIMMICK_STARFOX };

// Match setup: the stage's descriptor words into out (at most cap words; returns the count, 0 for a stage without gimmicks),
// and the stage's own adjustments to its collision before it is used (Green Hill's seams lose their ledges). fs: the disc (the
// stage module's own tables: Lylat's sound sequences), NULL leaves them out.
struct BrawlFs;
u32 brawl_gimmick_build(const struct BrawlFs *fs, const char *stage, Stage *st, const BrawlStageInfo *info, u32 *out, u32 cap);

// The stage's frame (from GameModule.stage_step, after the moving objects' motions).
void brawl_gimmick_step(World *w);
// Hits on the stage's parts: entity e's hitboxes placed this frame against them (from the hit phase's Late, before e's
// own late work). Nothing for an entity of another game or a stage without hittable parts.
void brawl_gimmick_hits(World *w, Entity *e);
// The resolve phase (brawl_hit.c), after the fighters' own hits on e: the stage's own attacks on it (brawl_stage_attack_hit: Green Hill's
// post while it spins).
void brawl_gimmick_attack(World *w, Entity *e);

// EnvRules.line_speed: the carry of a point on one of the stage's floors this frame (a leaf's turn carries each point round its
// stem; every other object by its move).
bool brawl_line_speed(const World *w, s32 line, Vec2 p, Vec2 *out);

// Presentation (read-only): how the stage's models stand this frame. Each entry names a model of the stage file; the stage
// renderer (brawl_model.h brawl_stage_set_overrides) applies them.
typedef struct BrawlGimmickModel {
    const char *model;     // the model's name in the stage file
    bool hide;             // not drawn
    bool have_frame;       // its own animation (CHR0 / VIS0 of `clip`, "" the model's own) at `frame`, not the stage clock's
    const char *clip;
    f32 frame;
    bool have_rot;         // turned by `rot_deg` about z around (px, py) (world)
    f32 rot_deg, px, py;
    bool tint;             // the "leafA" material takes tev[0] / tev[1] as TEV colours 0 / 1 (RGBA bytes): a Hanenbow leaf by its hit count
    u8 tev[2][4];
    bool tint2;            // its "leafB" takes tev2 (a creature's touch flashes it white), else the file's own colours
    u8 tev2[2][4];
} BrawlGimmickModel;
u32 brawl_gimmick_present(const World *w, BrawlGimmickModel *out, u32 cap);

// Tests (engine/frontend/tests/brawl_gimmicks.c): a Green Hill piece's state (BRAWL_GIMMICK_GREENHILL; its step 0..4, -1 none) and
// points, a Hanenbow leaf's angle (-999 none), and a piece's lifetime cut short (what the probe's poke does in the game).
s32 brawl_gimmick_piece(const World *w, u32 k, f32 *hp);
f32 brawl_gimmick_leaf(const World *w, u32 k);
void brawl_gimmick_cut_life(World *w, u32 k, f32 frames);
// Green Hill's checkpoint post: its step (0 choosing, 1 waiting, 5 coming up, 9 standing, 8 spinning, 6 going down, 7 falling; -1 another
// stage) and its place (0..3), a hit on it as a fighter's would give (test hook), and a background runner's step (8 running, -1 none).
s32 brawl_gimmick_marker(const World *w, u32 *place);
void brawl_gimmick_hit_marker(World *w);
Vec2 brawl_gimmick_marker_pos(const World *w);   // (the place it stands on; the spin's attack is 25.8 above it)
s32 brawl_gimmick_runner(const World *w, u32 k);

// Diagnostics (brawlsim's trace rows): the gimmick state as a ,"stage":{...} member.
void brawl_gimmick_trace(const World *w, FILE *out);

// Luigi's Mansion's rooms, rubble and pillars for the stage logic's pose (brawl_ground.h): false for any other stage.
struct BrawlGrPose;
bool brawl_gimmick_pose_mansion(const World *w, struct BrawlGrPose *out);
// Green Hill's checkpoint post and the background's runners for the stage's pose: false for any other stage.
bool brawl_gimmick_pose_greenhill(const World *w, struct BrawlGrPose *out);
// Hanenbow's creatures, water rings and flower for the stage's pose: false for any other stage.
bool brawl_gimmick_pose_plankton(const World *w, struct BrawlGrPose *out);
// Lylat Cruise's background, warps, scene and ship motion for the stage's pose: false for any other stage.
bool brawl_gimmick_pose_starfox(const World *w, struct BrawlGrPose *out);
// Tests: a Mansion room's state byte (0 whole, 1 pillar broken, 2 collapsed, 3 all down, 4 rebuilding; -1 on another stage) and its pillar's points.
s32 brawl_gimmick_room(const World *w, u32 k, f32 *hp);
// A pillar broken as its last hit would (test hook; what a probe poke does in the game): its points 0, its room told to fall.
void brawl_gimmick_break_pillar(World *w, u32 k);
