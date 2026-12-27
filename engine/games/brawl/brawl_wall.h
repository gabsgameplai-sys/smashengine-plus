// brawl_wall.h — Brawl's walls and ceilings for fighters: the ground module's touch queries, the wall jump and wall
// cling terms, and the statuses of ftStatusUniqProcessPassive (the techs, the wall jump, the cling, the wall and
// ceiling stops: 0x60..0x6C). brawl_wall.c.
#pragma once
#include "brawl_game.h"

enum {
    BST_PASSIVE = 0x60, BST_PASSIVE_FB = 0x61, BST_PASSIVE_WALL = 0x62, BST_PASSIVE_WALL_JUMP = 0x63, BST_PASSIVE_CEIL = 0x64,
    BST_STOP_WALL = 0x65, BST_STOP_CEIL = 0x66, BST_WALL_JUMP = 0x67, BST_ATTACH_WALL = 0x68, BST_ATTACH_WALL_WAIT = 0x69,
    BST_DETACH_WALL = 0x6A, BST_DETACH_WALL_FALL = 0x6B, BST_DETACH_WALL_JUMP = 0x6C,
};

// soGroundModuleImpl::isTouch(mask): Brawl's touch kinds by bit, 1 the ceiling, 2 a wall on the body's left (its face
// turned right), 4 a wall on its right, 8 the floor; a wall the fighter clings to counts as touched.
bool brawl_ground_touch(const World *w, const Entity *e, u32 mask);
// soGroundModuleImpl::isAttachable(mask): the touched line of that kind lacks the stage's no-wall-jump flag.
bool brawl_ground_attachable(const World *w, const Entity *e, u32 mask);
// soGroundModuleImpl::getTouchNormal(mask): the touched lines' normals summed and normalised ((0, 0) for none).
Vec2 brawl_ground_touch_normal(const World *w, const Entity *e, u32 mask);

// The general terms (ftGeneralTermDisideModuleImpl::checkEstablishSub): 10001 the wall jump (CHK_AIR_WALL_JUMP's
// Wall_Jump term), 10002 the wall cling (its Attach_Wall term).
bool brawl_wall_jump_term(World *w, Entity *e);
bool brawl_wall_cling_term(World *w, Entity *e);

// ftStatusUniqProcessPassive: initStatus, execStop, execFixPos (true if `status` is one of its), exitStatus.
void brawl_wall_init(World *w, Entity *e, s32 status);
void brawl_wall_exec_stop(World *w, Entity *e, s32 status);
bool brawl_wall_fixpos(World *w, Entity *e, s32 status);
void brawl_wall_exit(World *w, Entity *e, s32 status, s32 next);
// ftUtil::adjustWall / adjustCeil (fix: their first argument, the shape held after; brawl_wall.c), and the touch's effect
// (ftUtil::getAirGroundTouchInfo's point and normal) of an effect id on a touch kind
void brawl_adjust_wall(World *w, Entity *e, bool fix, f32 lr, f32 side, f32 mul);
void brawl_adjust_ceil(World *w, Entity *e, bool fix, f32 lr);
void brawl_wall_touch_effect(World *w, Entity *e, u32 id, u32 kind);
// Fighter::notifyEventChangeSituation: landing or catching a ledge resets the wall jump and cling counts.
void brawl_wall_situation(Entity *e, Situation s);
