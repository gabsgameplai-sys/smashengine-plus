// ult_krool_crown.h — King K. Rool's crown: lost with a missed Crownerang, worn again (ult_krool_crown.c; the article and the item are ult_ft_krool_art.inc)
#pragma once
#include "sm_sim.h"

enum {
    ULT_KROOL_FLAG_DROP_CROWN = 0x200000EB,   // FIGHTER_KROOL_INSTANCE_WORK_ID_FLAG_DROP_CROWN: the crown is off his head (thrown and not caught, or an item)
    ULT_KROOL_INT_GET_SKIP = 0x100000C6,      // the frames the crown's pickup stays without its motion after the item came back (param_special_s special_s_get_motion_skip_frame)
    ULT_KROOL_ST_THROW = 486, ULT_KROOL_ST_CATCH = 487, ULT_KROOL_ST_FAILURE = 488, ULT_KROOL_ST_GET = 489,
    ULT_KROOL_ARTICLE_ITEM_CROWN = 6,         // FIGHTER_KROOL_GENERATE_ARTICLE_ITEM_CROWN
};

bool ult_krool_crown_dropped(const Entity *e);                 // DROP_CROWN is up
bool ult_krool_crown_motion_ok(const Entity *e);               // the status lets the catch / pickup play its motion (main+0xC06750)
// The crown is his again: DROP_CROWN off; with `motion` and a status that allows it, SPECIAL_S_CATCH / SPECIAL_S_GET (`status`), else the crown shows at once with its effect
// and sound (FLAG_SHOW_CROWN's path)
void ult_krool_crown_back(World *w, Entity *e, bool motion, s32 status);
void ult_krool_crown_reset(World *w, Entity *e);               // the start and each stock (vtable slot 7): the crown on his head
void ult_krool_crown_frame(World *w, Entity *e);               // each frame: the pickup's motion skip counts down
void ult_krool_crown_status_change(World *w, Entity *e);       // a new status (slot 43): the head's crown hidden while it is off; the dead status takes the crown back
