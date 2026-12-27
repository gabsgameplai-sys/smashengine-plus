// Ultimate effects: stun, sleep and shield-stun effects. Presentation only (no sim state). See ult_vfx_stun.c and ult_vfx_wait_back.inc.
#ifndef ULT_VFX_STUN_H
#define ULT_VFX_STUN_H

#include <stdbool.h>
#include "sm_types.h"

// claim ult.vfx.hit-none (tier 4, sp_mewtwo_disable_hit 341): a hit whose collision attr (low word of its hash40) is one of these asks for NO SYS_HIT_* set at the
// contact (Mewtwo's Disable: the hitbox's attr is 0x9d57f593, its name is not known; the game's requests at the hit are the bind ball's MEWTWO_KANASIBARI only).
bool vstun_attr_none(u32 attr);

// claim ult.vfx.bind-star (tier 4, sp_mewtwo_disable_hit 341): the Disable ball asks MEWTWO_KANASIBARI (the green X star, size 1.0) on its own joint the tick it hits and
// detaches it at once: it plays where the ball was. Our ball never exists on a tick the presentation samples, so the hit with that attr starts the star at the contact.
typedef struct VstunBind {
    bool used;
    u32 tick;
    f32 pos[3];
    s32 ent;
} VstunBind;

struct World;
// claim ult.vfx.shield-break-hit (tier 4, shield_furafura_idle 541): the hit that breaks the shield (the victim is already in SHIELD_BREAK_FLY, status 0x5C) asks for
// SYS_GUARD_MARK, SYS_HIT_ELEC and the dizzy stars, but not the three SYS_SHIELD_DAMAGE sets a hit on a held shield asks for (461 asks them).
bool vstun_shield_broke(const struct World *w, s32 victim);

#endif
