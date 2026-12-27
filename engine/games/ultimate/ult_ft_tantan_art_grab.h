// ult_ft_tantan_art_grab.h — Min Min's grab arms (claim ult.tantan.catch-arms, research/ultimate/status_interpreter.md section 56f).
#pragma once
#include "ult_game.h"

// the grab phase found a victim for a tantan fighter: the pull's ropes and fists (no-op for the other fighters)
void ult_tantan_catch_arms(World *w, Entity *owner, Entity *victim);
void ult_tantan_reach_arms(World *w, Entity *owner);
void ult_tantan_catch_return(World *w, Entity *e);   // (a grab that caught nothing: catch_return's end stands for the rope's, PB-X-ULTSIM)
