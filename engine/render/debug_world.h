// debug_world.h — draws a World as debug shapes through ddraw (FRONTEND §3.5). Reads only.
//
// Stage: lines coloured by kind and surface flags, grabbable ledges, spawn points, blast zone
// and camera rectangle. Fighters: the collision diamond, the root with its facing, the
// ledge-grab probe and the floor line they stand on, the skeleton (GameModule.bones: bone world
// positions and their parents), hurtboxes (capsules; SSB64's joint-space boxes as their bone
// point), hitboxes (swept from their previous position; grab boxes apart) and the shield.
// Articles (projectiles, items: SM_KIND_ARTICLE / SM_KIND_ITEM): the root as a small diamond in the
// owner's port colour with the velocity, hurtboxes and hitboxes. The camera frames fighters only.
//
// Everything is converted to canonical units with the entity's GameModule.unit_scale (the stage
// with `stage_scale`, the scale of the game whose stage it is).
#pragma once
#include "camera.h"
#include "sm_world.h"

typedef struct DebugLayers {
    bool stage, ledges, points, blast, camera_rect;
    bool diamond, root, cliffcatch, floor_link, bones, hurtboxes, hitboxes;
} DebugLayers;

DebugLayers debug_layers_default(void);

// `w` is a Sim's World (sm_sim.h: handles resolve through its MatchAssets). prev (nullable) is a
// copy of the World one tick earlier, read for positions only; alpha in [0,1] blends from it.
void debug_draw_world(const World *w, const World *prev, f32 alpha, f32 stage_scale, const DebugLayers *l);
// The hitbox display (settings.debug_shapes, F4; FRONTEND §3.5 "The hitbox display"): the boxes alone, filled and see-through with
// a thin brighter outline, through ddraw's filled shapes, in layers: the fighters' hurtboxes (yellow; invincible green, intangible
// blue, armoured white: GameModule.armoured), the shields as their bubbles in the player's colour and the reflectors, then every
// entity's hitboxes over them (reds and oranges by slot, grab boxes purple; a swept one's volume since the last tick faint behind
// its sphere). l->hurtboxes / l->hitboxes pick the layers. line_px: the outline's width in pixels (ddraw_set_pixel first). The sim's
// own world positions moved by the root's interpolation, as debug_draw_world; reads only.
void debug_draw_boxes(const World *w, const World *prev, f32 alpha, const DebugLayers *l, f32 line_px);
// Only the articles of one game (its projectiles have no models: Brawl's bullets are effects), with their
// hitboxes, over a frame whose models are drawn.
void debug_draw_articles(const World *w, const World *prev, f32 alpha, GameId game);
// The runtime collision pieces (sm_piece.h: Steve's blocks) as hatched boxes, in canonical units: a stand-in for
// their models (the block's material picks the colour: dirt, wood, stone, iron; anything else grey).
void debug_draw_pieces(const World *w, bool modelled);   // modelled: over the models (those with models of their own skipped)

// Interpolated position of entity i in canonical units.
Vec2 debug_entity_pos(const World *w, const World *prev, f32 alpha, s32 i);
// Camera boxes for every fighter (their collision diamonds). Returns the count.
s32 debug_camera_targets(const World *w, const World *prev, f32 alpha, CameraBox *out, s32 max);
// The camera limit for a stage: its blast zone, canonical units.
CameraBox debug_camera_limit(const Stage *st, f32 stage_scale);

u32 debug_port_color(s32 port);
// The stage's own entities (SM_KIND_STAGE: its hazards) as their hitboxes and hurtboxes, with a small marker at the root (the SIMPLE
// graphics draw them instead of their models: app/simplegfx.h).
void debug_draw_stage_entities(const World *w, const World *prev, f32 alpha);
