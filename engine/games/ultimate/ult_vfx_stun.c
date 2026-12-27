// Ultimate effects: see ult_vfx_stun.h. Presentation only.
#include "ult_vfx_stun.h"

#include "sm_world.h"
#include "ult_game.h"

bool vstun_attr_none(u32 attr)
{
    return attr == 0x9d57f593u;
}

bool vstun_shield_broke(const struct World *w, s32 victim)
{
    if (!w || victim < 0 || victim >= (s32)w->nentities) return false;
    const Entity *e = &w->entities[victim];
    return e->kind == SM_KIND_FIGHTER && e->game == SM_GAME_ULTIMATE && ult_cext(e)->status == 0x5C;
}
