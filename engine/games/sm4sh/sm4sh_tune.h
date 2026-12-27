// sm4sh_tune.h — what the lab panel and the recorder's chart ask of Smash 4's parameter key spaces (sm4sh_tune.c). The game's own
// side (the accessors every read goes through) is in sm4sh_game.h.
#pragma once
#include "sm_sim.h"

// A Smash 4 fighter entity's lab owner (its kind in the 1.1.7 table by name) and name; false for anything else.
bool sm4sh_fighter_info(const World *w, const Entity *e, u32 *owner, const char **name);
// The value the game's data holds for a recorded parameter (the one the accessor read before any commit or pack applied), as the
// recorder last saw it: what the editor shows as the default. Presentation only: not sim state, set only while the recorder is on.
bool sm4sh_tune_shipped(u32 key, u32 owner, f32 *shipped);
// The editor's slider range for a key of the three spaces, around its shipped value and inside the sim's floor; *whole: an integer.
bool sm4sh_tune_range(u32 key, f32 shipped, f32 *lo, f32 *hi, bool *whole);
