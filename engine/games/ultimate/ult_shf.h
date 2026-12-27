// ult_shf.h — Ultimate's half of the shared fighter code (engine/games/shared/shf.h; research/crossgame.md
// §16): ShfOps on Ultimate's module state (UltExt), and the driver its status dispatch calls for a fighter
// whose specials are shared (ult_ft_fox.c).
//
// Ultimate's frame (ult_game.h) runs a status's set-up at the change (pre, init, then main's first part: the
// enter), its exec before the motion advances and its main loop after the move. So: enter = pre + init +
// main (whose hand-over to the loop is a no-op here: the loop runs from the main phase each frame, its first
// run in the same tick, as sub_shift_status_main does), exec = exec + substatus, main = loop, exit = end.
#pragma once
#include "shf.h"
#include "ult_game.h"

// The ops (for a ShfCtx with game = NULL).
extern const ShfOps kUltShfOps;

// The driver: false when the status isn't one of the fighter's (role -1).
bool ult_shf_enter(World *w, Entity *e, const ShfFighter *f, const void *def, s32 status);
bool ult_shf_exec(World *w, Entity *e, const ShfFighter *f, const void *def);
bool ult_shf_main(World *w, Entity *e, const ShfFighter *f, const void *def);
void ult_shf_exit(World *w, Entity *e, const ShfFighter *f, const void *def, s32 status);
