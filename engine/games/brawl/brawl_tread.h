// brawl_tread.h — the footstool (brawl_tread.c): the treader's area meeting another fighter's, the CHK_AIR_TREAD_JUMP requirement,
// Tread_Jump (0x6D) and the trodden fighter's Tread_Damage (0x6E) / Tread_Damage_Air (0x70) / Tread_Fall (0x71). Claims brawl.tread.*.
#pragma once
#include "brawl_game.h"

enum { BST_TREAD_JUMP = 0x6D, BST_TREAD_DAMAGE = 0x6E, BST_TREAD_STAND = 0x6F, BST_TREAD_DAMAGE_AIR = 0x70, BST_TREAD_FALL = 0x71 };

// The fighter `e` whose area 1 (or the rectangle `act`, Zero Suit Samus's Flip Jump area: x0, y0, x1, y1 in the world) meets another
// fighter's area 2 that can be trodden on (Fighter::isTreadPassive): its entity index, or -1
s32 brawl_tread_find(const World *w, const Entity *e, const f32 *act);
// The requirement 0x2713 (ftUtil::checkTread): mode 0 the press (a jump press term), 1 the no-trigger contact (none here: only items and the
// stage give one). It records the target in LA-Basic 7 for Tread_Jump's init.
bool brawl_tread_check(World *w, Entity *e, s32 mode);
// Link.isLink(3): the tread link (Tread_Jump's, or Zero Suit Samus's Flip Jump step)
bool brawl_tread_linked(const Entity *e);
// The link's event 6 on the trodden fighter `v` (Fighter::notifyEventLink): Tread_Damage on the ground, Tread_Damage_Air in the air or on
// a ledge; false when its status takes no tread reaction (ftStatusData bits 29-30 = 1: no constraint either)
bool brawl_tread_link_event(World *w, Entity *v);
// IC-Basic 1034 (ftValueAccesser::getVariableFloatCore case 34): the speed a footstool jump would leave with, against IC 3227
f32 brawl_tread_jump_speed_ic(World *w, Entity *e);
// Where the treader's model is held in Tread_Jump (the model constraint on the trodden fighter's node 300, this frame's pose); false off it
bool brawl_tread_model_place(const World *w, const Entity *e, Vec3 *out);
bool brawl_tread_init(World *w, Entity *e, s32 status);
bool brawl_tread_exec(World *w, Entity *e, s32 status);
bool brawl_tread_exit(World *w, Entity *e, s32 status, s32 next);
