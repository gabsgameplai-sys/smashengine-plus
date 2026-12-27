// ult_furafura.c — the dizzy state after a shield break (FURAFURA; research/ultimate/status_interpreter.md section 44c). The lifted status code only asks ControlModule::clatter_time;
// the time itself and the mashing are the game's C++, read off shield_furafura_idle / _stick / _slow / _button.
#include <string.h>

#include "ult_hit.h"
#include "ult_lua_int.h"
#include "ult_status.h"

enum { SI_MASH_WINDOW = 31 };   // status int 0x1100001F: ticks left of the doubled motion rate after a mash input (the dizzy status reads no status ints)

// ref: claim ult.shield.furafura-clatter. The clatter time starts at the common furafura_frame (400) when FURAFURA begins (status_FuraFura calls start_clatter_motion_rate), falls
// furafura_recovery_frame (1) a tick from the next tick on and furafura_clatter_frame (3) more for every stick input (the stick crossing its flick threshold: a swing from one side to the
// other every second tick shortens the 400 to 160 ticks, one every eighth tick to 289; a button mashed (A every eighth tick) does nothing); the status ends when it reaches 0
// (status_FuraFura_Main). The motion plays at double rate for 5 ticks from each input (Control.start_clatter_motion_rate).
void ult_furafura_begin(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (x->status == 102) {   // BIND (Mewtwo's Disable): the countdown is the clatter time (75.148) at most invalid_bind_frame (70) and the recovery tick: the status ends at 418 for a hit at 342, sp_mewtwo_disable_hit; claim ult.mewtwo.disable-bind
        f32 cap = ult_cp(w, e, "invalid_bind_frame");
        x->catch_clatter = (x->reaction_frame < cap ? x->reaction_frame : cap) + ult_cp(w, e, "damage_bind_recovery_frame");   // (+1: 71 ticks of countdown after the stop, fitted)
        x->si[SI_MASH_WINDOW] = 0;
        return;
    }
    if (x->status != 0x60) return;
    x->catch_clatter = ult_cp(w, e, "furafura_frame");
    x->si[SI_MASH_WINDOW] = 0;
}

void ult_furafura_tick(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if ((x->status != 0x60 && x->status != 102) || x->status_frame == 0 || x->stopped) return;
    bool input = x->pad.flick[0] == 0 || x->pad.flick[1] == 0;
    bool bind = x->status == 102;
    f32 t = x->catch_clatter - ult_cp(w, e, bind ? "damage_bind_recovery_frame" : "furafura_recovery_frame");
    if (input) {
        t -= ult_cp(w, e, bind ? "damage_bind_clatter_frame" : "furafura_clatter_frame");
        x->si[SI_MASH_WINDOW] = 5;
    } else if (x->si[SI_MASH_WINDOW] > 0) {
        x->si[SI_MASH_WINDOW]--;
    }
    x->catch_clatter = t > 0.0F ? t : 0.0F;
    x->rate = x->si[SI_MASH_WINDOW] > 0 ? 2.0F : 1.0F;
}
