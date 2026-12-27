// ult_vfx_pbn2.h — Kirby's copy hats, his Stone's body and Yoshi's Egg Roll shell: which model or mesh shows, read from the sim's state
// (PB-NOTES2-B). Presentation only: nothing here writes sim state.
#pragma once
#include "sm_types.h"

struct Entity;
struct World;

// The model folder under fighter/kirby/model/ that Kirby wears while he has `donor`'s copy ability (the executable's copy table: a fighter
// kind's first copy model, claim ult.kirby.copy-hat-table), NULL for a donor without one (Kirby himself) or an unknown name. `donor` is the
// donor's fighter folder name ("captain"); Nana takes Popo's.
const char *ult_kirby_copy_hat(const char *donor);

// Kirby's Stone (claim ult.kirby.stone-model): -1 when his own body shows, else the stone kind whose body shows in its place (Kirby hidden):
// FIGHTER_KIRBY_INSTANCE_WORK_ID_INT_PREV_STONE, 0 .. 5. The SPECIAL_LW transform blinks between the two (lua2cpp_kirby SPECIAL_LW exec).
s32 ult_kirby_stone_shown(const struct World *w, const struct Entity *e);
// The mesh name prefix of stone kind `kind` in fighter/kirby/model/stone (its visibility option of group_stone), NULL out of range.
const char *ult_kirby_stone_mesh(s32 kind);

// Yoshi's Egg Roll (claim ult.yoshi.egg-roll-model): true while his model shows its "body_egg" option (the TamagoM shell alone) instead of
// "body_normal" (lua2cpp_yoshi SPECIAL_S family: Visibility.set("body", ...), the shell blinking in and out over a 14-step table).
bool ult_yoshi_egg_roll(const struct World *w, const struct Entity *e);
