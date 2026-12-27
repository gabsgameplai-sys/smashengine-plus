// Ultimate effects: see ult_vfx_burn.h. Presentation only. Values marked "fit" are read off Eden frames / request logs, not decoded.
#include "ult_vfx_burn.h"

#include <stdlib.h>
#include <string.h>

#include "sm_world.h"
#include "ult_game.h"

f32 vburn_victim_stun(const struct World *w, s32 ent)
{
    if (!w || ent < 0 || ent >= (s32)w->nentities) return 0.0F;
    const Entity *e = &w->entities[ent];
    if (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_ULTIMATE) return 0.0F;
    return ult_cext(e)->reaction_frame;
}

// (fit: sp_edge_flare_hit's SYS_DAMAGE_FIRE requests at log ticks 377 381 385 389(fly) 393 401 409 417 425(1.2) 431 437 443 449: the hit's tick + 1 is dt 0)
int vburn_burn_due(u32 dt, f32 *size, bool *last)
{
    static const u8 at[] = { 0, 4, 8, 12, 16, 24, 32, 40, 48, 54, 60, 66, 72 };
    const u32 n = sizeof at / sizeof at[0];
    *size = 1.0F;
    *last = dt >= at[n - 1];
    for (u32 i = 0; i < n; i++) {
        if (dt != at[i]) continue;
        if (at[i] >= 48) *size = 1.2F;
        return at[i] == 12 ? 2 : 1;
    }
    return 0;
}

