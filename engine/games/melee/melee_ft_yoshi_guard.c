// melee_ft_yoshi_guard.c — the egg shield's states live in melee_guard.c (they share the shield's helpers); this hands them to the row
#include "melee_ft_yoshi.h"
const MeleeStateDef *ys_guard_state_def(s32 msid) { return melee_yoshi_guard_state_def(msid); }
