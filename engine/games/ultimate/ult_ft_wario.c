// ult_ft_wario.c — Wario's frame code that is C++ in the game, not lua (PT1219):
//  - the Wario Waft's gas: the count, its level and its full-charge flag (claim ult.wario.gass-count);
//  - Chomp's bite: a press of A or B speeds the bite's motion up for motion_rate_frame frames (claim ult.wario.bite-rate);
//  - Chomp's heal: each bite on a fighter heals him bite_recover (claim ult.wario.bite-heal; ult_wario_bite_heal, called from the hit).
#include <string.h>

#include "ult_article.h"
#include "ult_game.h"
#include "ult_hash.h"
#include "ult_status.h"
#include "ult_work.h"

#define WGASS_COUNT 0x100000BFu        // FIGHTER_WARIO_INSTANCE_WORK_ID_INT_GASS_COUNT
#define WGASS_LEVEL 0x100000C0u        // FIGHTER_WARIO_INSTANCE_WORK_ID_INT_GASS_LEVEL (0 S, 1 M, 2 L, 3 FLY: the waft's motion, wario SPECIAL_LW main)
#define WGASS_SPEED 0x4Eu              // FIGHTER_WARIO_INSTANCE_WORK_ID_FLOAT_GAS_CHARGE_SPEED (0: the plain rate)
#define WGASS_RATIO 0x4Fu              // the count's share of the full charge in percent (the stomach's partial motion)
#define WGASS_MAX_FLAG 0x200000E2u     // FIGHTER_WARIO_INSTANCE_WORK_ID_FLAG_GASS_CHARGE_MAX
#define WGASS_STOP_FLAG 0x200000E3u    // FIGHTER_WARIO_INSTANCE_WORK_ID_FLAG_GASS_CHARGE_STOP
#define WGASS_IN_WAFT 0x100000F5u      // a work int of the sim's own: the waft was under way (none of Wario's ids is 0x100000F5)
#define WBITE_RATE_FRAME 0x11000012u   // the bite's status work int: the fast frames left
#define WST_SPECIAL_LW 479
#define WST_SPECIAL_N_BITE 0x1E4

static bool is_wario(const World *w, const Entity *e) { return e->kind == SM_KIND_FIGHTER && !strcmp(ult_char(w, e)->base.name, "wario"); }

// ref: main 13.0.2 sub_1286ae0 (Wario's frame): the gas counts a frame in every status but STANDBY (470), the waft itself (SPECIAL_LW 479, its landing 0x1FA) and DEAD / REBIRTH, out of
// hit stop and while FLAG_GASS_CHARGE_STOP is off; the full charge is gass_max_time seconds (110), scaled by the charge speed. The level: FLY at the full charge (the flag
// CHARGE_MAX raised the first time), L from gass_large_time (55 s), M from gass_middle_time (15 s), else S. The count is not written by the waft's lua: it starts again when the
// waft is over (fitted on sp_wario_pt_waft_charge: wafts at 1001 M, 1201 S, 4401 M; claim ult.wario.gass-count).
static void gass_frame(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    s32 n = 0;
    (void)ult_wk_get_int(x, WGASS_COUNT, &n);
    s32 in_waft = 0;
    (void)ult_wk_get_int(x, WGASS_IN_WAFT, &in_waft);
    if (x->status == WST_SPECIAL_LW) (void)ult_wk_set_int(x, WGASS_IN_WAFT, 1);
    else if (in_waft) n = 0, (void)ult_wk_set_int(x, WGASS_IN_WAFT, 0), (void)ult_wk_set_flag(x, WGASS_MAX_FLAG, false);   // (the waft is spent)
    bool stop = false;
    (void)ult_wk_get_flag(x, WGASS_STOP_FLAG, &stop);
    const s32 st = x->status;
    if (!x->stopped && !stop && st != 470 && st != WST_SPECIAL_LW && st != 0x1FA && st != UST_DEAD && st != UST_REBIRTH) n++;
    f32 sp = 0.0F;
    (void)ult_wk_get_float(x, WGASS_SPEED, &sp);
    if (sp <= 0.0F) sp = 1.0F;
    const f32 mx = ult_vl(w, e, "param_special_lw", "gass_max_time") * 60.0F / sp;
    s32 lv = 0;
    if ((f32)n >= mx) {
        n = (s32)mx;
        lv = 3;
        (void)ult_wk_set_flag(x, WGASS_MAX_FLAG, true);
    } else if ((f32)n >= ult_vl(w, e, "param_special_lw", "gass_large_time") * 60.0F / sp) {
        lv = 2;
    } else if ((f32)n >= ult_vl(w, e, "param_special_lw", "gass_middle_time") * 60.0F / sp) {
        lv = 1;
    }
    (void)ult_wk_set_int(x, WGASS_COUNT, n);
    (void)ult_wk_set_int(x, WGASS_LEVEL, lv);
    (void)ult_wk_set_float(x, WGASS_RATIO, mx > 0.0F ? (f32)n * 100.0F / mx : 0.0F);
}

// ref: main 13.0.2 sub_128bdb0 (the bite's frame code; nothing in BITE_START): an A or B press sets the motion's rate to param_special_n motion_rate (4) and the frames left to
// motion_rate_frame (5); each frame without one counts them down and the rate goes back to 1 at 0. Out of hit stop (sp_wario_pt_chomp_heal: the press at 350 brings the bite's
// box in at 354, frame 21, the rate back to 1 after 361; claim ult.wario.bite-rate).
static void bite_frame(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (x->status != WST_SPECIAL_N_BITE || x->stopped) return;
    // (a press made in the stop is not one: the game's pad goes on through the stop, ours waits, and its trigger would come on the stop's way out: the B held 360 .. 361 at the end of
    // the bite's stop leaves the rate to fall back at 361, sp_wario_pt_chomp_heal)
    if ((x->pad.trigger & 0x3u) && !x->stop_resume) {
        x->rate = ult_vl(w, e, "param_special_n", "motion_rate");
        const s32 fr = (s32)ult_vl(w, e, "param_special_n", "motion_rate_frame");
        if (fr > 0) (void)ult_wk_set_int(x, WBITE_RATE_FRAME, fr);
        return;
    }
    s32 left = 0;
    (void)ult_wk_get_int(x, WBITE_RATE_FRAME, &left);
    left--;
    if (left <= 0) x->rate = 1.0F;
    (void)ult_wk_set_int(x, WBITE_RATE_FRAME, left);
}

void ult_wario_frame(World *w, Entity *e)
{
    if (!is_wario(w, e)) return;
    gass_frame(w, e);
    bite_frame(w, e);
    ult_bike_owner_frame(w, e);   // (the interval before the next bike: ult_ft_wario_art.inc)
}

// ref: main 13.0.2 sub_128bf10 (Wario's attack-hit callback): a hit on the fighter his mouth holds (LinkModule's link 0) heals him param_special_n bite_recover (0.6), with the
// sound 0x1066bb3b8f and the effect sys_recovery at "top" (presentation). sp_wario_pt_chomp_heal: 30 -> 29.4 -> 28.8 -> 28.2 -> 27.6 with the four bites (claim ult.wario.bite-heal).
void ult_wario_bite_heal(World *w, Entity *atk, Entity *vic)
{
    if (!is_wario(w, atk) || vic->kind != SM_KIND_FIGHTER) return;
    const UltExt *xv = ult_cext(vic);
    if (xv->captured_by != (s8)entity_index(w, atk) || ult_cext(atk)->status != WST_SPECIAL_N_BITE) return;
    atk->fighter.percent -= ult_vl(w, atk, "param_special_n", "bite_recover");
    if (atk->fighter.percent < 0.0F) atk->fighter.percent = 0.0F;
}
