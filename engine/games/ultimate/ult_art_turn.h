// ult_art_turn.h — the turn a weapon's own code gives its model in flight (Ultimate).
//
// The game turns a flying weapon or item with its status code: PostureModule::set_rot, the ROT_NORMAL kinetic energy,
// ModelModule::set_joint_rotate on its top / rot joint, or the item code's roll. The sim keeps that turn in the
// entity's Posture rot z: radians in the screen's plane, counterclockwise as the camera sees it, about the weapon's
// place and over the facing's turn (0: the model as its facing lays it). The draw applies it (models.c,
// ult_draw_articles). It changes no place, hitbox or timing: the weapons whose hitbox follows a turn keep their own
// rules. Claims ult.art.turn and the per-weapon ones cited in ult_art_turn.c.
#ifndef ULT_ART_TURN_H
#define ULT_ART_TURN_H

#include "sm_world.h"

// After the weapon's move this tick (ult_article_move): dx is how far the move took it along x.
void ult_art_turn_step(World *w, Entity *e, f32 dx);

#endif
