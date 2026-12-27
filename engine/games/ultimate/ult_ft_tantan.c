// ult_ft_tantan.c — Min Min's right-arm swap (research/ultimate/status_interpreter.md section 64c).
#include <stdlib.h>
#include <string.h>

#include "ult_status.h"
#include "ult_work.h"

// Min Min's down special is not a status: the game has no SPECIAL_LW code in lua2cpp_tantan, the press (the special button with the stick down) makes the fighter crouch as for any
// down press (SQUAT, SQUAT_RV, WAIT on the same ticks as without it) and the C++ cycles the right arm's kind (INSTANCE_WORK_ID_INT_PUNCH_KIND_R 0x100000D0, FighterSpecializer_Tantan::
// set_punch_kind writes it) 2 -> 1 -> 0 -> 2: the Dragon, Megawatt and Ram Ram arms (the weapon made for the right arm is GENERATE_ARTICLE_PUNCH1 + kind). Recordings
// sp_tantan_w48c_side1 / _side2 / _side3 (the right fist made after one, two and three presses is tantan_punch2, tantan_punch1 and tantan_punch3 again) and sp_tantan_w48c_charge1 / _charge2;
// a press in the air (sp_tantan_air 766) is not traced for the kind. Claim ult.tantan.arm-swap.
// ref: lua2cpp_tantan PASS.main.loop (IW_FLAG_SPECIAL_LW_CHANGE_PUNCH_R keeps the fighter in SQUAT_WAIT instead of dropping through), FighterSpecializer_Tantan::set_punch_kind
// Min Min's arm attacks in the air hop once per air time: fn_506c0 of lua2cpp_tantan raises the speed of the gravity energy to param_attack hop_speed_y (1.2) when it is under
// hop_threshold_speed_y and sets FLAG_ATTACK_AIR_HOP (0x200000EF) so that the next one does not; no lua clears it, the fighter's C++ does on the ground (a fair, a neutral air and a back
// air in a row each from the ground: the back air's hop was missing, sp_tantan_w48c_air1 1167). Claim ult.tantan.air-hop-ground.
// PT1221 (claim ult.tantan.arm-swap-vis): the right arm's model follows its kind as FighterSpecializer_Tantan::set_punch_kind shows it: the visibility set punch_r picks punch_r_1 / _2 / _3
// for Ram Ram / Megawatt / Dragon (kind 0 / 1 / 2) and punch3_ring shows the Dragon's ring with kind 2 only (the pairs her win scripts set, expression_win1 .. 3). The kind starts at 2: the
// game's frames show the Dragon's red ring on her right arm before any swap and the Megawatt after one (sp_tantan_w48c_side1 330 / 500), where ours kept the sets' reset options
// (punch_r_2 with the ring hidden) whatever the kind: the swap changed the fists she threw and never the arm she held (the 2026-12-21 playtest's minmin-fox 3). Set as the status default, so a status
// change keeps it.
static void tantan_arm_vis(World *w, Entity *e)
{
    s32 k = 2;
    (void)ult_wk_get_int(ult_cext(e), 0x100000D0u, &k);
    static const char *const kPunch[3] = { "punch_r_1", "punch_r_2", "punch_r_3" };
    const u64 punch = ult_h40(kPunch[k >= 0 && k <= 2 ? k : 2]), ring = ult_h40(k == 2 ? "punch3_ring_normal" : "punch3_ring_hide");
    const u64 ps = ult_h40("punch_r"), rs = ult_h40("punch3_ring");
    const u64 pn = ult_vis_option(w, e, ps), rn = ult_vis_option(w, e, rs);
    if (pn && pn != punch && pn != ult_h40("punch_r_hide")) ult_vis_status_default(w, e, ps, punch, false);
    if (rn && rn != ring && (pn == ult_h40("punch_r_hide") ? false : true)) ult_vis_status_default(w, e, rs, ring, false);
}

void ult_tantan_tick(World *w, Entity *e)
{
    if (e->kind != SM_KIND_FIGHTER || strcmp(ult_char(w, e)->base.name, "tantan")) return;
    tantan_arm_vis(w, e);
    if (e->situation != SM_GROUND) return;
    (void)ult_wk_set_flag(ult_ext(e), 0x200000EFu, false);
}

void ult_tantan_special_lw(World *w, Entity *e)
{
    if (e->kind != SM_KIND_FIGHTER || strcmp(ult_char(w, e)->base.name, "tantan")) return;
    UltExt *x = ult_ext(e);
    // (recorded: a stand, a crouch, a pass, the landings (sp_tantan_w50a_swapair), a walk with the stick mostly down (_swapwalk2: SQUAT, no arm) and a short hop's air (_swapair2: JUMP; the press
    // changes no state in the air); a walk with the stick at 0.5 sideways takes the side special in the game, which the sim reads as the down special: ult.tantan.arm-swap-open)
    if (e->situation == SM_GROUND) {
        if (x->status != UST_WAIT && x->status != UST_SQUAT && x->status != UST_SQUAT_WAIT && x->status != UST_SQUAT_RV && x->status != UST_PASS && x->status != UST_LANDING && x->status != UST_LANDING_LIGHT &&
            x->status != UST_WALK) return;
    } else if (x->status != UST_JUMP && x->status != UST_JUMP_AERIAL && x->status != UST_FALL && x->status != UST_FALL_AERIAL) {
        return;
    }
    s32 k = 2;
    (void)ult_wk_get_int(x, 0x100000D0u, &k);
    (void)ult_wk_set_int(x, 0x100000D0u, (k + 2) % 3);
}
