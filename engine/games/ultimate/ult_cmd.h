// ult_cmd.h — ControlModule's command categories for the interpreted status code (ult_cmd.c).
#pragma once
#include "ult_game.h"

// ControlModule::get_command_flag_cat(cat): the FIGHTER_PAD_CMD_CAT<cat + 1>_FLAG_* word the commands of this frame make.
u32 ult_cmd_cat(World *w, Entity *e, int cat);
u32 ult_cmd_life(World *w, Entity *e, int cat, u32 flag);   // ControlModule::get_command_life
void ult_cmd_clear_flag(World *w, Entity *e, int cat, u32 flag);   // ControlModule::clear_command_one
void ult_cmd_update(World *w, Entity *e);   // Ryu's and Ken's command inputs (CAT4: 236B, 214B, 623B), once a tick after the pad is read
bool ult_dolly_super_update(World *w, Entity *e);   // ult_ft_dolly.c: Terry's super special commands and the gauge flag
