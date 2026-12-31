// ult_cmd.h — ControlModule's command categories for the interpreted status code (ult_cmd.c).
#pragma once
#include "ult_game.h"

// ControlModule::get_command_flag_cat(cat): the FIGHTER_PAD_CMD_CAT<cat + 1>_FLAG_* word the commands of this frame make.
u32 ult_cmd_cat(World *w, Entity *e, int cat);
u32 ult_cmd_life(World *w, Entity *e, int cat, u32 flag);   // ControlModule::get_command_life
void ult_cmd_clear_flag(World *w, Entity *e, int cat, u32 flag);   // ControlModule::clear_command_one
void ult_cmd_update(World *w, Entity *e);   // Ryu's, Ken's, Terry's and Kazuya's command inputs (CAT4: 236, 214, 623 ...), once a tick after the pad is read
u8 ult_cmd_dir_now(const UltPad *p);        // this tick's stick direction code (ult_cmd.c dir_code: 1 forward, 2 back, 4 down, 8 up, 0 neutral)
u8 ult_cmd_dir_at(const UltPad *p, int i);  // the code i ticks ago (0 = this tick; 0 beyond the 32-tick history)
bool ult_dolly_super_update(World *w, Entity *e);   // ult_ft_dolly.c: Terry's super special commands and the gauge flag
