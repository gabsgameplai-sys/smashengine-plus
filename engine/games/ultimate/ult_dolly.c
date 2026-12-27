// ult_dolly.c — Terry's (Dolly) move strength (research/ultimate/status_interpreter.md section 20c).
//
// His specials' game scripts raise FIGHTER_DOLLY_STATUS_SPECIAL_COMMON_WORK_FLAG_DECIDE_STRENGTH on a frame of the move (Power Wave: frame 6) and read
// FIGHTER_DOLLY_STATUS_SPECIAL_COMMON_WORK_INT_STRENGTH after it (STRENGTH_W 1: the weak one, the motion at rate 1.0; STRENGTH_S 0: the strong one, rate 0.83). The C++ answers
// the flag by looking at the special button: still held, the strong move; let go, the weak one (sp_dolly_art 346: the button was tapped at 340 .. 342 and the rate is
// 1.0; claim ult.dolly.strength).
#include <string.h>

#include "ult_lua_int.h"
#include "ult_status.h"
#include "ult_work.h"

// A game script of Terry's raised the DECIDE_STRENGTH flag: the status int takes the strength.
void ult_dolly_decide(World *w, Entity *e)
{
    if (strcmp(ult_char(w, e)->base.name, "dolly")) return;   // (status flag ids are each fighter's own numbering: another fighter's flag can have this value)
    if (ult_cext(e)->status < 0x1DC) return;   // (the common statuses number their flags too: THROW_F's init raises 0x2100000D, and the int 0x11000005 is its motion kind (a hash), not a strength: ult.dolly.throw-flag)
    bool ok;
    u32 id = ult_lua_cval("FIGHTER_DOLLY_STATUS_SPECIAL_COMMON_WORK_INT_STRENGTH", &ok);
    if (!ok) return;
    bool held = (ult_ext(e)->pad.button & 0x2u) != 0;   // (the special button)
    (void)ult_wk_set_int(ult_ext(e), id, held ? 0 : 1);   // STRENGTH_S 0, STRENGTH_W 1
}

// The id of that flag (0 when the labels have not got it).
u32 ult_dolly_decide_flag(void)
{
    static u32 id;
    static bool tried;
    if (!tried) {
        tried = true;
        bool ok;
        id = ult_lua_cval("FIGHTER_DOLLY_STATUS_SPECIAL_COMMON_WORK_FLAG_DECIDE_STRENGTH", &ok);
        if (!ok) id = 0;
    }
    return id;
}
