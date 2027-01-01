// xgamesim_hits.h — the hit check's entry (xgamesim_hits.c) and what it borrows from xgamesim.c.
#pragma once
#include "gamedata.h"
#include "sm_types.h"

// "GAME:FIGHTER" -> SmGame and the game's fighter kind; false for an unknown one.
bool xgamesim_fighter(const char *name, s32 *game, s32 *kind);
// "GAME:STAGE" -> the MatchKey's stage game and index.
bool xgamesim_stage(const char *name, s32 *stage_game, s32 *stage_idx);
// SmGame -> ManifestGame.
u32 xgamesim_mgame(s32 game);
// xgamesim --hits ...: the cross-game hit check (its exit status).
int xgamesim_hits_main(int argc, char **argv, GameDataPaths *gp);
// xgamesim --camera ...: the mixed match's camera check, every host game (xgamesim_cam.c; its exit status).
int xgamesim_cam_main(int argc, char **argv, GameDataPaths *gp);
// xgamesim --stun ...: when a hit fighter can act again, same-game and cross-game (xgamesim_stun.c; its exit status).
int xgamesim_stun_main(int argc, char **argv, GameDataPaths *gp);
// xgamesim --throw ...: grabs and throws, same-game and cross-game, the held fighter's states (xgamesim_throw.c; its exit status).
int xgamesim_throw_main(int argc, char **argv, GameDataPaths *gp);
// xgamesim --bounce ...: projectiles and articles meeting the ground on every game's stages (xgamesim_bounce.c; its exit status).
int xgamesim_bounce_main(int argc, char **argv, GameDataPaths *gp);
