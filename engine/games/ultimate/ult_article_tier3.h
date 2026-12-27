// ult_article_tier3.h — research/ultimate/status_interpreter.md section 22a; the code is ult_article_tier3.inc, included by ult_article.c: the kinds
// (WEAPON_KIND_*) and the FIGHTER_<KIND>_GENERATE_ARTICLE_* ids that make them. Included at the end of ult_article.h.
#pragma once

// K. Rool's cannonball (WEAPON_KIND_KROOL_IRONBALL 0x1A4; FIGHTER_KROOL_GENERATE_ARTICLE_IRONBALL 2): SHOOT 0, HOP 1 (after a hit: a hop and three bounds), END 2
enum { ULT_WK_KROOL_IRONBALL = 0x1A4, ULT_KROOL_ARTICLE_IRONBALL = 2, ULT_WS_IB_SHOOT = 0, ULT_WS_IB_HOP = 1, ULT_WS_IB_END = 2 };

// Koopa Jr.'s Clown Cannon ball (WEAPON_KIND_KOOPAJR_CANNONBALL 0x12F; FIGHTER_KOOPAJR_GENERATE_ARTICLE_CANNONBALL 3): SHOOT 0, HOP 1
enum { ULT_WK_KOOPAJR_CANNONBALL = 0x12F, ULT_KOOPAJR_ARTICLE_CANNONBALL = 3, ULT_WS_CB_SHOOT = 0, ULT_WS_CB_HOP = 1 };

// R.O.B.'s Robo Beam (WEAPON_KIND_ROBOT_BEAM 0xB9; FIGHTER_ROBOT_GENERATE_ARTICLE_BEAM 2): FLY 0, a straight piercing flight (the charged beam, FLAG_STRONG, is not modelled)
enum { ULT_WK_ROBOT_BEAM = 0xB9, ULT_ROBOT_ARTICLE_BEAM = 2, ULT_WS_RB_FLY = 0 };

// Simon's and Richter's axe (WEAPON_KIND_SIMON_AXE 0x1AE / RICHTER_AXE 0x1BF, article 5) and cross (0x1AF / 0x1C0, article 6): HAVED 0 in the hand, FLY 1, the cross's TURN 2 back
enum { ULT_WK_SIMON_AXE = 0x1AE, ULT_WK_SIMON_CROSS = 0x1AF, ULT_WK_RICHTER_AXE = 0x1BF, ULT_WK_RICHTER_CROSS = 0x1C0, ULT_SX_ARTICLE_AXE = 5, ULT_SX_ARTICLE_CROSS = 6 };
// The turn of a thrown axe or cross in the screen's plane (presentation reads it; PB-U-GLOW): the angle its flight has turned it (degrees, counter-
// clockwise in the world's x-y plane) and the world point it turns about (the axe: its pivot, the hitbox's; the cross: its centre). False for any
// other weapon, or one still in the hand.
bool ult_sx_roll(const Entity *e, f32 *deg, f32 pivot[3]);
