// brawl_env.h — Brawl's environment collision on the core resolver (ARCHITECTURE §2.7), with
// oracle feeding (§5.1).
//
// Brawl's ground shape (soGroundShapeImpl's "rhombus") is rebuilt every frame from the fighter's ECB
// bones (brawl_env.c rhombus: left and right apart, the bottom at the origin, the side points at
// mid-height; claim brawl.ecb.rhombus) and swept by the core resolver from last frame's shape. The map
// correction runs after the energies move the fighter (ref: StageObject::processMapCorrection):
// grounded, the fighter follows its floor and runs off its end; airborne, walls and ledge corners push
// it out sideways (0.01 past contact), a floor crossed lands it, and the ledge test runs (brawl_cliff.c);
// on a ledge the ledge statuses place it.
#pragma once
#include "sm_env.h"
#include "sm_world.h"

bool brawl_line_speed(const World *w, s32 line, Vec2 p, Vec2 *out);   // the stage's carry of a point (brawl_gimmick.h)
// The floor-end slop of a body sliding off with no edge stop (brawl_env.c): EPS where the other projections keep 0.1 (the probe: Popo 0.056 past
// Final Destination's end in Wait, sp_popo_nana_stray tick 318). Claim brawl.env.run-off-slop.
f32 brawl_line_slop_run(const World *w, const Entity *e);
// The Ottoto (teeter) test and Ottoto's place back from the edge (brawl_env.c; claim brawl.env.ottotto).
bool brawl_ottotto(const World *w, const Entity *e, f32 dist);
void brawl_ottotto_recover(World *w, Entity *e);

// What the harness serves for "collide": the traced end-of-tick result.
typedef struct BrawlCollOracle {
    Vec3 pos;
    s32 situation;     // x.brawl.situation: 0 ground, 1 ledge, 2 air (5 out of play)
} BrawlCollOracle;

// Final Destination's floor lines are at y 0.64 and fighters stand at 0.65: Brawl keeps grounded
// fighters this far above the line (claim brawl.env.floor-offset).
#define BRAWL_ENV_RULES                                                                             \
    {                                                                                               \
        .substep_max = 6.0F, .edge_teeter_inset = 0.0F, .edge_teeter_stick_away = 60,               \
        .edge_stop_wall_probe = 1.0F, .ledge_reach = 5.0F, .ceil_heavy_vel_y = 0.0F,                \
        .floor_follow_links = true, .ledge_occupancy = true, .diamond_substeps = false,             \
        .floor_offset = 0.01F, .line_slop = 0.1F, .land_origin = true, .leave_keeps_y = true, .leave_keeps_move = true,      \
        .wall_passes = 1, .ground_ceiling = false, .line_speed = brawl_line_speed, .line_slop_run = brawl_line_slop_run, .ground_cross_mid = true, .ground_cross_rising = true, \
    }

void brawl_env_spawn(World *w, Entity *e);
// The map-correction step: move through the stage from pos_prev to pos; changes the situation
// on landing or leaving the ground (brawl_set_situation).
void brawl_env_update(World *w, Entity *e);
// The height of the floor at x: on floor line `line`, else on the floor lines that go on from its ends (links and joints, as the
// ground walk follows them). False past the floor's end.
bool brawl_floor_y_follow(const World *w, s32 line, f32 x, f32 *y);
void brawl_env_ice_shape(World *w, Entity *e);
// ftUtil::adjustWall / adjustCeil's shape and correction: the shape remade (Min_LR: sides +-1, else Min_U) and, with fix, held; the
// fighter corrected from `from` to its place (brawl_env.c)
void brawl_env_adjust(World *w, Entity *e, Vec3 from, bool min_lr, bool fix);   // the Ice status's Ground.modifyRhombus (brawl_ice.c)

// The stage's moving collision (GameModule.stage_step): each motion of the stage (brawl_stage.h
// BrawlStageMotion) places its object at the animation frame (tick + phase) mod period, and sets the
// object's vel to this frame's displacement (the frame before to this one) for the ground movement
// energy (brawl_status.c). Descriptor: MatchAssets.game_words[SM_GAME_BRAWL][BRAWL_WORD_STAGE], big-endian
// words: count, then per motion object, period, phase, the DataAddr of its period x 6 f32 (offset x, y,
// lin[4]). A static stage has none and this does nothing.
void brawl_ground_step(World *w);
