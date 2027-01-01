#include "ult_work.h"
// ult_attack.c — the statuses a fighter acts in during the hit aspect: the jab (Attack), the forward
// smash (AttackS4Start / AttackS4Hold / AttackS4), guard (GuardOn, Guard, GuardDamage, GuardOff), the
// spot dodge (Escape), the grab and throw (Catch, CatchPull, CatchWait, Throw) and the rebound, read
// from lua2cpp_common.nro (L2CFighterCommon::status_*) and checked against the probe's traces.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ult_ft_pikmin_art_chain.h"
#include "ult_hit.h"
#include "ult_math.h"
#include "ult_status.h"

#define H(s) ult_h40(s)

static f32 fp(World *w, Entity *e, const char *n) { return ult_fp(w, e, n); }

// Status flags (FIGHTER_STATUS_ATTACK_FLAG_*: 0x21000000 | bit).
enum {
    AF_ENABLE_COMBO = 0x0D, AF_CONNECT_COMBO = 0x12, AF_ENABLE_RESTART = 0x13, AF_RELEASE_BUTTON = 0x19, AF_RESTART = 0x1A,
    AF_START_SMASH_HOLD = 0x1B,
};

static bool sflag(const UltExt *x, int b) { return ult_sflag(x, b); }

// CancelModule::is_enable_cancel: the motion reached its cancel frame (motion_list; 0 = none).
bool ult_cancel_enabled(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    const UltMotionDef *m = ult_motion_def(w, e, x->motion);
    if (x->cancel_forced) return true;
    if (!m || m->cancel_frame <= 0) return false;
    const f32 c = (f32)m->cancel_frame - (x->status == UST_ATTACK ? 1.0F : 0.0F);   // (the jab's cancel opens a tick before the list's frame: input buffer batch 2, claim ult.input.dodge-cancel)
    // (the game opens it once the frame is past c - 1: a whole frame reaches c, the frame a hit stop's resume left 0.0001 over a whole one (sflag_hi bit 29, claim ult.w48f.stop-resume-bias)
    //  opens it at c - 1 + 0.0001, a tick early: Robin's Levin smash after the 24-frame stop at 1031 is left for the next at 1097, sp_reflet_pt_swordout; claim ult.attack.cancel-stop-bias)
    //  (not the jab's early cancel, which still waits for its whole frame after a stop: Fox's jab 2 at 501 of sp_pikmin_cling_jabs, frame 16.0001)
    if (((x->sflag_hi >> 29) & 1u) && x->status != UST_ATTACK) return x->frame + 0.0001F > c - 1.0F;
    return x->frame >= c;
}

// The dodges' cancel (claim ult.input.dodge-cancel): the roll and the spot dodge can be left for the ground actions from the motion frame param_motion names (escape_f / _b /
// _n_cancel_frame; the spot dodge's attacks and specials from escape_attack_frame), the same frame convention as the motion list's cancel_frame.
static bool dodge_cancel(World *w, Entity *e, const char *param, f32 early)
{
    UltExt *x = ult_ext(e);
    f32 c = ult_pm(w, e, param);
    (void)x;
    return c > 0.0F && x->frame >= c - early;   // (not cancel_forced: the spot dodge's script opens that at the attack frame only)
}

// The dodges' and the shield drop's cancel for the interpreted statuses (their lua asks sub_wait_ground_check_common): `*handled` is set for those statuses, the result is whether a ground action started.
// Whether the dodge's or the shield drop's cancel is open this tick (the interpreted statuses ask CancelModule::is_enable_cancel; claim ult.input.dodge-cancel)
bool ult_dodge_cancel_open(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    switch (x->status) {
    case UST_ESCAPE_F: return dodge_cancel(w, e, "escape_f_cancel_frame", 1.0F);
    case UST_ESCAPE_B: return dodge_cancel(w, e, "escape_b_cancel_frame", 1.0F);
    case UST_ESCAPE: return dodge_cancel(w, e, "escape_n_cancel_frame", 1.0F);
    case UST_ESCAPE_AIR: {
        // the air dodge's stiffness ends (the motion rate goes back to 1) at escape_air_cancel_frame (escape_air_slide_cancel_frame for a slide): Fox's dodge out of hitstun runs at 1.1667 to
        // motion frame 40 and at 1 from there (tech2_hitstun 504)
        f32 c = x->sf[4];   // (EA_CANCEL, below; the interpreted dodge leaves it 0: the plain dodge's own)
        if (c <= 0.0F) c = ult_pm(w, e, ult_sflag(x, 0x12) ? "escape_air_slide_cancel_frame" : "escape_air_cancel_frame");   // (0x12: STATUS_ESCAPE_AIR_FLAG_SLIDE)
        return c > 0.0F && x->frame >= c;
    }
    case UST_GUARD_OFF: {
        const UltMotionDef *gm = ult_motion_def(w, e, x->motion);
        return gm && gm->cancel_frame > 0 && x->frame >= (f32)gm->cancel_frame - 1.5F;
    }
    default: return false;
    }
}

// The spot dodge's attacks and specials come before its other actions (escape_attack_frame); run after the interpreted main (claim ult.input.dodge-cancel).
bool ult_dodge_attack_cancel(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    return x->status == UST_ESCAPE && x->next_status < 0 && e->situation == SM_GROUND && (dodge_cancel(w, e, "escape_attack_frame", 1.0F) || x->cancel_forced) &&
           ult_attack_groups(w, e);
}

bool ult_dodge_cancel_checks(World *w, Entity *e, bool *handled)
{
    UltExt *x = ult_ext(e);
    *handled = false;
    switch (x->status) {
    case UST_ESCAPE_F: case UST_ESCAPE_B:
        *handled = true;
        return dodge_cancel(w, e, x->status == UST_ESCAPE_F ? "escape_f_cancel_frame" : "escape_b_cancel_frame", 1.0F) && ult_ground_checks(w, e);
    case UST_ESCAPE:
        *handled = true;
        return dodge_cancel(w, e, "escape_n_cancel_frame", 1.0F) && ult_ground_checks(w, e);
    case UST_GUARD_OFF: {
        *handled = true;
        if (ult_ground_jump(w, e)) return true;
        const UltMotionDef *gm = ult_motion_def(w, e, x->motion);
        return gm && gm->cancel_frame > 0 && x->frame >= (f32)gm->cancel_frame - 1.5F && ult_ground_checks(w, e);
    }
    default: return false;
    }
}

// --- Attack (the jab) ------------------------------------------------------------------------------
// ref: common status_pre_Attack (ground, MOTION kinetic), status_Attack (check_attack_mtrans: the
// combo's motion, attack_11 .. attack_1<attack_combo_max>), attack_combo_uniq_chk_button (the exec),
// status_Attack_Main_button (the main). A fighter of combo type HIT (Mario, Fox) connects the next jab
// when the attack button is on after the jab hit (is_infliction_status) with ENABLE_COMBO set, before
// combo_attack_1<n+1>_end (claim ult.attack.combo-window); holding the button restarts the jab once
// ENABLE_RESTART is set; the next Attack status then runs the connected combo's motion.
static void attack_enter(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    ult_change_kinetic(w, e, 16);
    bool connect = x->combo_connect && x->combo_count < (s32)fp(w, e, "attack_combo_max");
    x->combo_count = connect ? x->combo_count + 1 : 1;
    x->combo_connect = 0;
    static const char *const kMot[3] = { "attack_11", "attack_12", "attack_13" };
    s32 k = x->combo_count - 1;
    x->attack_instance++;
    x->inflicted = 0;
    ult_change_motion(w, e, H(kMot[k < 0 ? 0 : k > 2 ? 2 : k]), 0.0F, 1.0F);
}

static void attack_exec(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    // a jab that has not hit keeps no attack press older than this tick: an A pressed 2 .. 14 ticks before the cancel frame of a whiffed jab starts no second jab (input buffer batch 2: jab>jab); claim ult.input.dodge-cancel
    if (!x->inflicted && !(x->pad.trigger & 0x1) && (x->pad.cmd & ULT_CMD_ATTACK_N)) {
        x->pad.cmd &= ~(u32)ULT_CMD_ATTACK_N;
        for (int i = 0; i < ULT_NCMD; i++) if ((1u << i) == ULT_CMD_ATTACK_N) x->pad.life[i] = 0;
    }
    if (x->pad.button & 0x1) {
        char endn[32];
        snprintf(endn, sizeof endn, "combo_attack_1%d_end", x->combo_count + 1);
        f32 end = fp(w, e, endn);
        if (x->inflicted && sflag(x, AF_ENABLE_COMBO) && x->frame < end) {
            x->combo_connect = 1;
        } else if (sflag(x, AF_ENABLE_RESTART) && !sflag(x, AF_RELEASE_BUTTON)) {
            ult_sflag_set(x, AF_RESTART, true);
        }
    } else {
        ult_sflag_set(x, AF_RELEASE_BUTTON, true);
    }
}

static bool attack_main(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (ult_cancel_enabled(w, e) && ult_ground_checks(w, e)) return true;
    if (sflag(x, AF_RESTART)) { ult_request_status(e, UST_ATTACK); return true; }
    if (x->motion_ended) { ult_request_status(e, UST_WAIT); return true; }
    return true;
}

// --- the forward smash ---------------------------------------------------------------------------------
// ref: common status_AttackS4Start_Common (attack_s4_s from 0; the facing already set), 
// status_AttackS4Start_Main (the game script's START_SMASH_HOLD: with the attack button on ->
// AttackS4Hold, else -> AttackS4), status_AttackS4 / attack_s4_mtrans (the same motion, inherited at the
// frame it reached), status_AttackS4_Main (cancel -> the ground checks, the motion's end -> Wait).
// The hold (charge) isn't reached by the tests: AttackS4Hold is not implemented.
static void attack_s4_start_enter(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    // ATTACK_S4_START's status data carries FIGHTER_STATUS_ATTR_START_TURN (its pre's set_status_data, as the interpreted route reads it): the stick behind in the status's first frames
    // turns him round at frame 2's record (ult_start_turn_tick). Without it the forward smash went only the way he faced: the players' "Steve can forward smash in one direction only"
    // after the ledge getup (sp_pickel_steve_pt1231_fsmash_back 403, 523, 643 and _ledge_fsmash 683, 803, 923: the game turns, ours did not); claim ult.status.start-turn
    // (the turn at the start itself does not show: the stick pressed with A leaves him facing as he stood at 401, 521, 641, as on the interpreted route)
    x->keep_atk |= 0x10 | 0x80;   // (bit 7: the hand port's frame count, ult_start_turn_tick)
    ult_change_kinetic(w, e, 16);
    x->attack_instance++;
    x->inflicted = 0;
    ult_change_motion(w, e, H("attack_s4_s"), 0.0F, 1.0F);
}

static bool attack_s4_start_main(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (e->situation != SM_GROUND) { ult_request_status(e, UST_FALL); return true; }
    if (!sflag(x, AF_START_SMASH_HOLD)) return true;
    ult_request_status(e, (x->pad.button & 0x1) ? UST_ATTACK_S4_HOLD : UST_ATTACK_S4);
    return true;
}

static bool attack_s4_main(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (ult_cancel_enabled(w, e) && ult_ground_checks(w, e)) return true;
    if (e->situation != SM_GROUND) { ult_request_status(e, UST_FALL); return true; }
    if (x->motion_ended) ult_request_status(e, UST_WAIT);
    return true;
}

// --- guard ---------------------------------------------------------------------------------------------
// ref: common status_pre_GuardOn (GUARD_ON kinetic), sub_status_guard_on_common (guard_on, the min
// frames), sub_ftStatusUniqProcessGuardFunc_updateShield (the shield's scale from its health each
// frame: FighterStatusGuard__calc_shield_scale, on the "throw" node), status_guard_main_common
// (release after shield_min_frame -> GuardOff), status_GuardOn_Main (the motion's end -> Guard),
// sub_guard_cont (the escape commands). Shield health: shield_dec1 a frame while guarding; after the
// guard, shield_recovery1 a frame once guard_off_disable_shield_recovery frames have passed outside
// the guard statuses (claim ult.guard.shield-health).
enum { GF_MIN_FRAME = 0 };   // si[]: FIGHTER_STATUS_GUARD_ON_WORK_INT_MIN_FRAME

static bool guard_status(s32 s) { return s == UST_GUARD_ON || s == UST_GUARD || s == UST_GUARD_DAMAGE || s == UST_GUARD_OFF; }

// FighterStatusGuard__calc_shield_scale: (min + (1 - min) · health / max · shield_size · shield_scale)
// · shield_radius, times the model's scale (the node's world scale).
f32 ult_shield_scale(World *w, Entity *e, f32 health)
{
    f32 mn = ult_cp(w, e, "shield_scale_min"), sc = fp(w, e, "shield_scale");
    if (sc == 0.0F) sc = 1.0F;
    f32 k = mn + (1.0F - mn) * (health / ult_cp(w, e, "shield_max") * ult_cp(w, e, "shield_size") * sc);
    return k * fp(w, e, "shield_radius") * fp(w, e, "scale");
}

static void guard_shield_on(World *w, Entity *e)
{
    Hits *h = &e->hit;
    h->shield.active = 1;
    h->shield.radius = ult_shield_scale(w, e, h->shield.health);
}

// The guard's exec: the shield's scale from the health (before this frame's drain), then the drain.
static void guard_exec(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    Hits *h = &e->hit;
    h->shield.radius = ult_shield_scale(w, e, h->shield.health);
    if (x->status != UST_GUARD_DAMAGE) h->shield.health -= ult_cp(w, e, "shield_dec1");
    if (x->si[GF_MIN_FRAME] > 0) x->si[GF_MIN_FRAME]--;
}

// The shield model the game keeps in C++ (ShieldModule: the health drains a frame while the shield is held, the bubble's scale follows it) for the guard
// statuses run from lua2cpp_common, which only start and stop the shield (ShieldModule::set_status).
void ult_guard_engine(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (x->status == UST_GUARD_OFF) {   // the just-shield window runs out
        if (x->shield_just > 0 && --x->shield_just == 0) e->hit.shield.active = 0;
        return;
    }
    if (x->status != UST_GUARD_ON && x->status != UST_GUARD) return;   // (GuardDamage's scale is the hit code's: ult_damage.c)
    Hits *h = &e->hit;
    if (!h->shield.active) return;
    h->shield.radius = ult_shield_scale(w, e, h->shield.health);
    h->shield.health -= ult_cp(w, e, "shield_dec1");
}

// The guard statuses run from lua2cpp_common start: the guard-off's just-shield window shows the shield at full scale (the lua code scales the "throw" node
// itself, which the sim doesn't draw from; the size is the C++ shield's).
void ult_guard_engine_enter(World *w, Entity *e, s32 status)
{
    if (status == UST_GUARD_OFF && e->hit.shield.active) {
        e->hit.shield.radius = ult_shield_scale(w, e, ult_cp(w, e, "shield_max"));
        ult_ext(e)->shield_just = (s32)ult_cp(w, e, "shield_just_frame");
    }
}

// The roll command: the guard button held with the stick flicked sideways (CMD ESCAPE_F / ESCAPE_B), from a guard or straight out of anything that opens the ground actions
// (Input-buffer recordings, claim ult.input.dodge-cancel: out of a jab the roll starts without a GuardOn in between).
bool ult_escape_roll_check(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (!(x->pad.cmd & (ULT_CMD_ESCAPE_F | ULT_CMD_ESCAPE_B))) return false;   // (the command alone: a roll pressed in a dodge and released is still taken at its cancel)
    bool fwd = (x->pad.cmd & ULT_CMD_ESCAPE_F) != 0;
    const UltChar *c = ult_char(w, e);
    s32 mi = ult_motion_index(c, H(fwd ? "escape_f" : "escape_b"));
    if (mi < 0 || !c->motions[mi].clip) return false;
    ult_pad_clear_commands(e);
    ult_request_status(e, fwd ? UST_ESCAPE_F : UST_ESCAPE_B);
    return true;
}

// status_guard_main_common / sub_guard_cont: escape, release.
static bool guard_main_common(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if ((x->pad.button & 0x8) && x->pad.stick[1] <= ult_cp(w, e, "escape_stick_y") &&
        (f32)x->pad.flick[1] < ult_cp(w, e, "escape_flick_y")) {
        ult_request_status(e, UST_ESCAPE);
        return true;
    }
    // the rolls (frontend play; no trace flicks the stick sideways in a guard)
    if (ult_escape_roll_check(w, e)) return true;
    if (!(x->pad.button & 0x8) && x->si[GF_MIN_FRAME] <= 0) {
        ult_request_status(e, UST_GUARD_OFF);
        return true;
    }
    return false;
}

static void guard_off_enter(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    ult_change_kinetic(w, e, 16);
    // the motion's frames up to its cancel frame over guard_off_cancel_frame frames
    const UltMotionDef *m = ult_motion_def(w, e, ult_motion_index(ult_char(w, e), H("guard_off")));
    f32 n = ult_cp(w, e, "guard_off_cancel_frame");
    f32 rate = m && m->cancel_frame > 1 && n > 0.0F ? ((f32)m->cancel_frame - 1.0F) / n : 1.0F;
    ult_change_motion(w, e, H("guard_off"), 0.0F, rate);
    // the just-shield window: the shield stays up at full scale for shield_just_frame frames
    x->si[1] = (s32)ult_cp(w, e, "shield_just_frame");
    e->hit.shield.active = 1;
    e->hit.shield.radius = ult_shield_scale(w, e, ult_cp(w, e, "shield_max"));
}

// Shield health outside the guard: recovery after the delay the guard left.
void ult_shield_recover(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    Hits *h = &e->hit;
    // (the shield's re-entry lock is counted down in count_frame, ult_cliff.c: claims ult.guard.reentry-lock and ult.input.guard-lock)
    if (guard_status(x->status)) return;
    if (x->shield_recover_delay > 0 && --x->shield_recover_delay > 0) return;
    if (x->keep_atk & 4) return;   // (FIGHTER_STATUS_ATTR_DISABLE_SHIELD_RECOVERY: the shield-break statuses keep the shield at shield_reset; the delay runs out meanwhile: shield_break_donkey_mario 727)
    f32 mx = ult_cp(w, e, "shield_max");
    if (h->shield.health < mx) {
        h->shield.health += ult_cp(w, e, "shield_recovery1");
        if (h->shield.health > mx) h->shield.health = mx;
    }
}

// --- the dodges' staleness -------------------------------------------------------------------------------
// ref: FIGHTER_INSTANCE_WORK_ID_FLOAT_USED_ESCAPE / _F / _B / _AIR (0x2D .. 0x30), read by sub_escape_uniq_process_common_initStatus_common: the dodge's motion rate is
// 1 / (1 + <kind>_penalty_motion_rate x used) and its intangible window lerps (at the start, math_toint) from escape_<kind>_hit_xlu_frame / _hit_normal_frame to the _penalty_
// frames by used / escape_penalty_max_count. The counters are native: the dodge that ended raises them by one (to escape_penalty_max_count) and they are back to 0
// escape_penalty_frame (60) frames later; edges_roll_mario's second roll, 52 frames after the first ended (the F roll raised the B counter too), plays at 1 / 1.1 = 0.909 with 10
// intangible frames from the 5th; every other dodge of the traces (62 .. 112 frames after the last) is fresh. One count is shared by the four kinds; whether it falls one at a time
// (escape_penalty_recovry_frame, 120) when several are stacked is not seen (claim ult.escape.penalty-counter). Kept in the instance floats 0x2D .. 0x30 (what the interpreted statuses
// read) and a timer in the unused instance ints 269 / 270.
enum { ESC_TIMER = 270, ESC_RECOVER = 269, ESC_SERIAL = 268, ESC_XLU_S = 267, ESC_XLU_N = 266 };
// Two counts. The forward roll's (FLOAT_USED_ESCAPE_F) falls in steps and runs past the rate's cap: what the interpreted code reads (wf[0x2E]) stops at
// escape_penalty_max_count, the part above it is kept in wi[ESC_RECOVER] bits 9 .. 12. The others' (0x2D spot dodge, 0x2F back roll, 0x30 air dodge; one value) are 0
// escape_penalty_frame frames after the last dodge ended. Every dodge's end raises both. wi[ESC_TIMER] holds the window of the others in its low 16 bits and the forward
// roll's timer in the high 16; wi[ESC_RECOVER] bits 0 .. 1 the forward roll's drop stage (1: the first drop is next, 2: the second, 3: the periodic ones), and bits 9 .. 12 the part of the count above the cap.
static f32 esc_f_total(const UltExt *x) { return x->wf[0x2E] + 0.5F * (f32)((x->wi[ESC_RECOVER] >> 9) & 15); }   // (the part above the cap in halves: Jigglypuff's counts rise by halves)
static void esc_f_set(World *w, Entity *e, f32 total)
{
    UltExt *x = ult_ext(e);
    f32 mx = ult_cp(w, e, "escape_penalty_max_count");
    if (total < 0.0F) total = 0.0F;
    if (total > mx + 1.0F) total = mx + 1.0F;   // (the purin trace: five rolls in a row, then one a roll every 100 frames count 4 3 2 1 0: the count stops one above the rate's cap)
    f32 lo = total > mx ? mx : total;
    x->wf[0x2E] = lo;
    x->wi[ESC_RECOVER] = (x->wi[ESC_RECOVER] & ~(15 << 9)) | ((s32)((total - lo) * 2.0F + 0.25F) << 9);
}
// Jigglypuff keeps three counts that all fall like the forward roll's (claim ult.escape.penalty-purin): the spot dodge's (0x2D, overflow in wi[ESC_RECOVER] bits 13 .. 16), the back roll's
// (0x2F, bits 17 .. 20) and the forward roll's. The overflow above the rate's cap is kept in halves.
static f32 esc_p_get(const UltExt *x, int slot)   // slot 0 spot dodge (and the air dodge's 0x30), 1 back roll
{
    int sh = slot ? 17 : 13;
    return x->wf[slot ? 0x2F : 0x2D] + 0.5F * (f32)((x->wi[ESC_RECOVER] >> sh) & 15);
}
static void esc_p_set(World *w, Entity *e, int slot, f32 total)
{
    UltExt *x = ult_ext(e);
    f32 mx = ult_cp(w, e, "escape_penalty_max_count");
    int sh = slot ? 17 : 13;
    if (total < 0.0F) total = 0.0F;
    if (total > mx + 1.0F) total = mx + 1.0F;
    f32 lo = total > mx ? mx : total;
    x->wf[slot ? 0x2F : 0x2D] = lo;
    if (!slot) x->wf[0x30] = lo;
    x->wi[ESC_RECOVER] = (x->wi[ESC_RECOVER] & ~(15 << sh)) | ((s32)((total - lo) * 2.0F + 0.25F) << sh);
}
void ult_escape_used_add(World *w, Entity *e, s32 old)
{
    UltExt *x = ult_ext(e);
    f32 mx = ult_cp(w, e, "escape_penalty_max_count");
    s32 win = (s32)ult_cp(w, e, "escape_penalty_frame");
    if (!strcmp(ult_char(w, e)->base.name, "purin")) {
        // Jigglypuff's dodge adds a half to its own count and one to the others' (the spot dodge also a half to the forward roll's); input_buffer_purin_0 / _1, fitted over the combinations
        // that equal both recordings' rates (claim ult.escape.penalty-purin)
        bool spot = old == UST_ESCAPE || old == UST_ESCAPE_AIR, back = old == UST_ESCAPE_B;
        esc_p_set(w, e, 0, esc_p_get(x, 0) + (spot ? 0.5F : 1.0F));
        esc_p_set(w, e, 1, esc_p_get(x, 1) + (back ? 0.5F : 1.0F));
        esc_f_set(w, e, esc_f_total(x) + (back ? 1.0F : 0.5F));
        x->wi[ESC_TIMER] = win << 16;   // (no clear after the window: every count falls in steps)
        x->wi[ESC_RECOVER] = (x->wi[ESC_RECOVER] & ~3) | 1;
        return;
    }
    f32 c = x->wf[0x2D] + 1.0F;
    if (c > mx) c = mx;
    x->wf[0x2D] = x->wf[0x2F] = x->wf[0x30] = c;
    esc_f_set(w, e, esc_f_total(x) + 1.0F);   // (the count runs past the rate's cap: it takes longer to wear off, claim ult.escape.penalty-decay)
    x->wi[ESC_TIMER] = win | (win << 16);
    x->wi[ESC_RECOVER] = (x->wi[ESC_RECOVER] & ~3) | 1;
}
// Once a frame (ult_cliff.c count_frame; neither window runs in a dodge): 60 frames after the last dodge ended the others' count is 0; the forward roll's falls by one, by one more 11 frames later, then by one every escape_penalty_recovry_frame (120)
// frames. Fitted to the chains of input_buffer_dodge2_mario (the forward roll sees 3 4 5 4 3 2 1 1 1 0 for gaps 20 .. 220: the third drop falls between 190 and 220 frames, the period
// after it is not seen; the back roll after them is fresh: 0 at 298 .. 132 frames, edges_roll_mario's 52 sees one) and input_buffer_dodge_* (a spot dodge 168 frames after two rolls is
// fresh); claims ult.escape.penalty-decay, ult.escape.penalty-counter.
void ult_escape_used_tick(World *w, Entity *e, UltExt *x)
{
    if (x->status == UST_ESCAPE || x->status == UST_ESCAPE_F || x->status == UST_ESCAPE_B || x->status == UST_ESCAPE_AIR) return;
    s32 t = x->wi[ESC_TIMER], lo = t & 0xFFFF, hi = (t >> 16) & 0xFFFF;
    if (lo > 0 && --lo == 0) x->wf[0x2D] = x->wf[0x2F] = x->wf[0x30] = 0.0F;
    if (hi > 0 && --hi == 0) {
        s32 stage = x->wi[ESC_RECOVER] & 3;
        bool pu = !strcmp(ult_char(w, e)->base.name, "purin");
        if (pu)
            for (int sl = 0; sl < 2; sl++) {
                f32 t = esc_p_get(x, sl);
                esc_p_set(w, e, sl, t > 0.0F ? (f32)(s32)(t + 0.999F) - 1.0F : 0.0F);
            }
        f32 c = esc_f_total(x);
        c = (f32)(s32)(c + 0.999F) - 1.0F;   // (a drop takes the count to the integer below its ceiling: Jigglypuff's halves 4.5 -> 4 -> 3 where Mario's 4 -> 3 -> 2; claim ult.escape.penalty-purin)
        esc_f_set(w, e, c);
        x->wi[ESC_RECOVER] = (x->wi[ESC_RECOVER] & ~3) | 2 | (stage == 1 ? 0 : 1);   // stage 1 (first drop), 2 (second), 3 (the periodic ones; 2 | 1)
        if (c > 0.0F || (pu && (esc_p_get(x, 0) > 0.0F || esc_p_get(x, 1) > 0.0F))) hi = stage == 1 ? 11 : (s32)ult_cp(w, e, "escape_penalty_recovry_frame");
    }
    x->wi[ESC_TIMER] = lo | (hi << 16);
}
// The dodge kind's penalty: the motion rate (1 / (1 + rate x used)) and the lerp weight of its intangible window.
static f32 escape_count(UltExt *x, bool fwd)
{
    return fwd ? x->wf[0x2E] : x->wf[0x2D];
}
static f32 escape_rate(World *w, Entity *e, const char *rate_param)
{
    bool roll = rate_param[7] == 'f';   // ("escape_f_penalty_motion_rate"; the back roll and the others read the other count)
    f32 n = rate_param[7] == 'b' ? ult_ext(e)->wf[0x2F] : escape_count(ult_ext(e), roll), mx = ult_cp(w, e, "escape_penalty_max_count");   // (the back roll reads 0x2F: Jigglypuff's differs)
    return 1.0F / (1.0F + ult_cp(w, e, rate_param) * (n > mx ? mx : n));
}
static f32 escape_weight(World *w, Entity *e, bool roll, bool back)
{
    f32 u = (back ? ult_ext(e)->wf[0x2F] : escape_count(ult_ext(e), roll)) / ult_cp(w, e, "escape_penalty_max_count");
    return u < 0.0F ? 0.0F : u > 1.0F ? 1.0F : u;
}
// The window of this dodge, fixed when its status began (STATUS_ESCAPE_WORK_INT_HIT_XLU_FRAME / _HIT_NORMAL_FRAME): `which` the param_motion prefix.
static void escape_window(World *w, Entity *e, const char *which, f32 *s, f32 *n)
{
    UltExt *x = ult_ext(e);
    if (x->wi[ESC_SERIAL] != (s32)x->status_serial + 1) {
        char a[64], b[64], pa[64], pb[64];
        snprintf(a, sizeof a, "%s_hit_xlu_frame", which);
        snprintf(b, sizeof b, "%s_hit_normal_frame", which);
        snprintf(pa, sizeof pa, "%s_penalty_hit_xlu_frame", which);
        snprintf(pb, sizeof pb, "%s_penalty_hit_normal_frame", which);
        // (the lerp is of the frames less one -- the first status frame is 0 -- and the window counts status frames: sub_escape_uniq_process_common_initStatus_common)
        f32 u = escape_weight(w, e, which[7] == 'f', which[7] == 'b'), s0 = ult_pm(w, e, a) - 1.0F, n0 = ult_pm(w, e, b);
        x->wi[ESC_XLU_S] = (s32)(s0 + (ult_pm(w, e, pa) - 1.0F - s0) * u);
        x->wi[ESC_XLU_N] = (s32)(n0 + (ult_pm(w, e, pb) - n0) * u);
        x->wi[ESC_SERIAL] = (s32)x->status_serial + 1;
    }
    *s = (f32)x->wi[ESC_XLU_S], *n = (f32)x->wi[ESC_XLU_N];
}

// --- escape (the spot dodge) ------------------------------------------------------------------------------
// ref: common status_Escape_common (the motion "escape"), sub_escape_uniq_process_common_initStatus
// (param_motion escape_n_hit_xlu_frame / escape_n_hit_normal_frame: intangible from the first for the
// second's frames, as the whole-body status; Fox 3 and 12: motion frames 2..13), status_Escape_Main (the motion's end -> Wait).
static void escape_exec(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    f32 a, b;
    escape_window(w, e, "escape_n", &a, &b);
    bool xlu = (f32)x->status_frame >= a && (f32)x->status_frame < a + b;   // (status frames: the window is fixed at the start, escape_window)
    e->hit.body.state = (u8)(SM_HURT_NORMAL + (xlu ? 2 : 0));
}

// --- grab (the grabber) -------------------------------------------------------------------------------
// ref: common status_Catch (catch; the game script's CATCH boxes), status_CatchPull (catch_pull, its
// end -> CatchWait), status_CatchWait_Main / IsThrowStick (a stick past dash_stick_x throws forward or
// back, past attack_hi4_stick_y / attack_lw4_stick_y up or down), status_Throw_Sub (the throw's motion;
// its script's ATTACK_ABS / ATK_HIT_ABS deal the hit; its end -> Wait). Pummels, the grab's time
// limit (capture_cut_frame) and grab IK aren't reached.
u64 ult_throw_motion(World *w, Entity *e);
static u64 throw_motion(World *w, Entity *e) { return ult_throw_motion(w, e); }
// The throw the stick asks for (the held fighter's CatchWait: dash_stick_x forward / back by the facing, attack_hi4 / lw4_stick_y up / down)
u64 ult_throw_motion(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    f32 sx = x->pad.stick[0], sy = x->pad.stick[1];
    // (the C-stick's tick reads 0.8333 along its larger axis, short of dash_stick_x, and still throws to its side: hits_grab_cthrow_b 421, the C-stick away
    //  throws back where the main stick at 0.8333 would not; claim ult.grab.cstick-throw)
    if (sm_absf(sx) >= ult_cp(w, e, "dash_stick_x") || (x->pad.c_smash && sx != 0.0F)) return sx * (f32)e->posture.facing > 0.0F ? H("throw_f") : H("throw_b");
    if (sy >= ult_cp(w, e, "attack_hi4_stick_y")) return H("throw_hi");
    if (sy <= ult_cp(w, e, "attack_lw4_stick_y")) return H("throw_lw");
    return 0;
}

// --- the rest of the common moveset (frontend play) ---------------------------------------------------------
// Tilts, up/down smashes (with a charge hold, as the forward smash's), the dash attack, aerials and their
// landing lag, rolls and the air dodge, on the common motion kinds and each fighter's own ACMD (the
// hitboxes come from its game scripts as the traced moves' do). Their structure follows the traced ones
// and lua2cpp_common's statuses; none is trace-checked (claim ult.status.more-moves).

#define ULT_SMASH_HOLD_MAX 60.0F   // frames a smash charges at most

bool ult_has_motion(World *w, Entity *e, const char *name)
{
    const UltChar *c = ult_char(w, e);
    s32 i = ult_motion_index(c, H(name));
    return i >= 0 && c->motions[i].clip;
}

static void attack_begin(World *w, Entity *e, const char *motion)
{
    UltExt *x = ult_ext(e);
    ult_change_kinetic(w, e, 16);
    x->attack_instance++;
    x->inflicted = 0;
    ult_change_motion(w, e, H(motion), 0.0F, 1.0F);
}

static const char *s3_motion(World *w, Entity *e)
{
    f32 sy = ult_cext(e)->pad.stick[1];
    if (sy >= ult_cp(w, e, "attack_s3_stick_dir_hi") && ult_has_motion(w, e, "attack_s3_hi")) return "attack_s3_hi";
    if (sy <= ult_cp(w, e, "attack_s3_stick_dir_lw") && ult_has_motion(w, e, "attack_s3_lw")) return "attack_s3_lw";
    return "attack_s3_s";
}

static const char *const kAirMotion[5] = { "attack_air_n", "attack_air_f", "attack_air_b", "attack_air_hi", "attack_air_lw" };
static const char *const kAirLanding[5] = { "landing_air_n", "landing_air_f", "landing_air_b", "landing_air_hi", "landing_air_lw" };
static const char *const kAirLag[5] = { "landing_attack_air_frame_n", "landing_attack_air_frame_f", "landing_attack_air_frame_b",
                                        "landing_attack_air_frame_hi", "landing_attack_air_frame_lw" };

// The aerial the stick picks: outside attack_air_neutral_x / _y, the larger axis (forward / back by the
// facing, up / down); the neutral one where the fighter has no such motion.
s32 ult_attack_air_kind(World *w, Entity *e);
static s32 air_kind(World *w, Entity *e) { return ult_attack_air_kind(w, e); }
s32 ult_attack_air_kind(World *w, Entity *e)
{
    const UltExt *x = ult_cext(e);
    f32 sx = x->pad.stick[0] * (f32)e->posture.facing, sy = x->pad.stick[1];
    f32 nx = ult_cp(w, e, "attack_air_neutral_x"), ny = ult_cp(w, e, "attack_air_neutral_y");
    s32 k = 0;
    if (sm_absf(sy) > sm_absf(sx)) k = sy >= ny ? 3 : sy <= -ny ? 4 : 0;
    else k = sx >= nx ? 1 : sx <= -nx ? 2 : 0;
    // (Min Min has no attack_air_b clip: her back air is the behind arm punch her attack pre picks for kind B, so the kind stays; claim ult.tantan.bair-turn)
    if (k == 2 && !strcmp(ult_char(w, e)->base.name, "tantan")) return k;
    return ult_has_motion(w, e, kAirMotion[k]) ? k : 0;
}

bool ult_more_ground_attacks(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    static const struct { u32 cmd; s32 status; const char *motion; } kMore[] = {
        { ULT_CMD_ATTACK_HI4, UST_ATTACK_HI4_START, "attack_hi4" }, { ULT_CMD_ATTACK_LW4, UST_ATTACK_LW4_START, "attack_lw4" },
        { ULT_CMD_ATTACK_S3, UST_ATTACK_S3, "attack_s3_s" }, { ULT_CMD_ATTACK_HI3, UST_ATTACK_HI3, "attack_hi3" },
        { ULT_CMD_ATTACK_LW3, UST_ATTACK_LW3, "attack_lw3" },
    };
    for (u32 i = 0; i < SM_ARRAY_COUNT(kMore); i++)
        if ((x->pad.cmd & kMore[i].cmd) && ult_has_motion(w, e, kMore[i].motion)) {
            ult_pad_clear_commands(e);
            ult_request_status(e, kMore[i].status);
            return true;
        }
    return false;
}

bool ult_air_attack_group(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if ((x->pad.cmd & ULT_CMD_ATTACK_AIR) && (air_kind(w, e) == 2 && !strcmp(ult_char(w, e)->base.name, "tantan") ? true : ult_has_motion(w, e, kAirMotion[air_kind(w, e)]))) {
        ult_pad_clear_commands(e);
        ult_request_status(e, UST_ATTACK_AIR);
        return true;
    }
    if ((x->pad.cmd & ULT_CMD_AIR_ESCAPE) && ult_escape_air_allowed(e) && ult_has_motion(w, e, "escape_air")) {
        ult_pad_clear_commands(e);
        ult_request_status(e, UST_ESCAPE_AIR);
        return true;
    }
    return false;
}

bool ult_dash_attack_group(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    const u32 c = x->pad.cmd;
    if ((c & ULT_CMD_ATTACK_HI4) && ult_has_motion(w, e, "attack_hi4")) {
        ult_pad_clear_commands(e);
        ult_request_status(e, UST_ATTACK_HI4_START);
        return true;
    }
    if ((c & (ULT_CMD_ATTACK_N | ULT_CMD_ATTACK_S3 | ULT_CMD_ATTACK_HI3 | ULT_CMD_ATTACK_LW3 | ULT_CMD_ATTACK_S4 | ULT_CMD_ATTACK_LW4)) &&
        ult_has_motion(w, e, "attack_dash")) {
        ult_pad_clear_commands(e);
        ult_request_status(e, UST_ATTACK_DASH);
        return true;
    }
    return false;
}

bool ult_squat_attack_group(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if ((x->pad.cmd & (ULT_CMD_ATTACK_LW3 | ULT_CMD_ATTACK_N)) && ult_has_motion(w, e, "attack_lw3")) {
        ult_pad_clear_commands(e);
        ult_request_status(e, UST_ATTACK_LW3);
        return true;
    }
    return false;
}

static s32 smash_of_hold(s32 hold)
{
    return hold == UST_ATTACK_S4_HOLD ? UST_ATTACK_S4 : hold == UST_ATTACK_HI4_HOLD ? UST_ATTACK_HI4 : UST_ATTACK_LW4;
}

// --- the air dodge (EscapeAir) -------------------------------------------------------------------------------
// ref: common sub_escape_uniq_process_common_initStatus_common (the stick at least escape_air_slide_stick
// long makes it directional: FLAG_SLIDE), setup_escape_air_slide_common (the direction, the stiffness by
// its angle), sub_escape_air_uniq / exec_escape_air_slide (the slide's steps, the stiffness's motion rate),
// sub_escape_air_common_main (the ledge, the landing, the motion's end -> Fall), status_end_EscapeAir (the
// landing lag). The slide (claim ult.escape-air.slide, fitted to airdodge_mario): first a step back against
// the stick, escape_air_slide_back_distance over escape_air_slide_back_end_frame frames shaped by the
// Bezier (0.5, 0.8, 0.9, 1); then escape_air_slide_speed along it, braking evenly to
// escape_air_slide_end_speed over escape_air_slide_time frames (calc_escape_air_slide_param, native:
// 2 x escape_air_slide_distance / (speed + end speed), truncated); then gravity and air control from that
// speed. One air dodge per airtime (FIGHTER_INSTANCE_WORK_ID_FLAG_DISABLE_ESCAPE_AIR). The dodge's staleness
// (USED_ESCAPE_AIR, the penalty params) isn't kept: always fresh (divergence ult.escape.penalty).
enum {
    EA_FALL = 0xE, EA_KINE_FALL = 0xF, EA_SLIDE = 0x12, EA_STIFF = 0x15, EA_END_STIFF = 0x16,
    EA_CLIFF = 0x1E,   // (ours: the game script turned the ledge check on, GROUND_CLIFF_CHECK_KIND_ALWAYS_BOTH_SIDES)
};
enum { EA_DIR_X = 0, EA_DIR_Y = 1, EA_STIFF_START = 2, EA_STIFF_FRAME = 3, EA_CANCEL = 4, EA_BRAKE = 5 };   // sf[]
enum { EA_BACK_END = 0, EA_SLIDE_TIME = 1 };   // si[]
#define ULT_IF_DISABLE_ESCAPE_AIR 0x99

// sv_math::bezier_curve(0.5, 0.8, 0.9, 1.0, t): the back step's progress.
static f32 slide_back_curve(f32 t)
{
    f32 u = 1.0F - t;
    return 0.5F * u * u * u + 3.0F * 0.8F * u * u * t + 3.0F * 0.9F * u * t * t + t * t * t;
}

// The back step's speed on its frame k (0-based): the curve's progress since frame k-1 times the distance,
// against the direction.
static void slide_back_speed(World *w, Entity *e, s32 k, f32 out[2])
{
    UltExt *x = ult_ext(e);
    f32 n = (f32)(x->si[EA_BACK_END] - 1);
    f32 b1 = slide_back_curve(n > 0.0F ? (f32)k / n : 1.0F);
    f32 b0 = k > 0 ? slide_back_curve(n > 0.0F ? (f32)(k - 1) / n : 1.0F) : 0.0F;
    f32 d = (b1 - b0) * ult_pm(w, e, "escape_air_slide_back_distance");
    out[0] = -d * x->sf[EA_DIR_X];
    out[1] = -d * x->sf[EA_DIR_Y];
}

// The air dodge's slide speed after the staleness: lerp(speed, escape_air_slide_penalty_speed, used / escape_penalty_max_count); the slide's length in frames stays the fresh dodge's, 2 x distance /
// (speed + end speed), so the brake a frame is (speed - end speed) / that (mv_land_mario: 4.2, 3.92, 3.64, 3.36, 3.08, 2.8 at used 0 .. 5 all brake over 7 frames; the penalty distance does not
// reach this length). Claim ult.escape-air.slide-penalty.
void ult_escape_air_slide_params(World *w, Entity *e, f32 *speed, s32 *frames)
{
    f32 pen = ult_ext(e)->wf[0x30] / ult_cp(w, e, "escape_penalty_max_count");
    if (pen > 1.0F) pen = 1.0F;
    f32 v0 = ult_pm(w, e, "escape_air_slide_speed"), v1 = ult_pm(w, e, "escape_air_slide_end_speed"), d = ult_pm(w, e, "escape_air_slide_distance");
    *speed = v0 + (ult_pm(w, e, "escape_air_slide_penalty_speed") - v0) * pen;
    s32 n = v0 + v1 > 0.0F ? (s32)(2.0F * d / (v0 + v1)) : 1;
    *frames = n > 0 ? n : 1;
}

static void escape_air_enter(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    ult_change_kinetic(w, e, 20);   // MOTION_FALL (status_pre_EscapeAir)
    ult_iflag_set(x, ULT_IF_DISABLE_ESCAPE_AIR, true);
    f32 sx = x->pad.stick[0], sy = x->pad.stick[1];
    f32 len = sm_sqrtf(sx * sx + sy * sy);
    bool slide = len >= ult_cp(w, e, "escape_air_slide_stick") && len > 0.0F;
    ult_sflag_set(x, EA_SLIDE, slide);
    if (!slide) {
        x->sf[EA_STIFF_START] = ult_pm(w, e, "escape_air_stiff_start_frame");
        x->sf[EA_STIFF_FRAME] = ult_pm(w, e, "escape_air_stiff_frame");
        x->sf[EA_CANCEL] = ult_pm(w, e, "escape_air_cancel_frame");
        ult_change_motion(w, e, H("escape_air"), 0.0F, 1.0F);
        return;
    }
    f32 dx = sx / len, dy = sy / len;
    x->sf[EA_DIR_X] = dx, x->sf[EA_DIR_Y] = dy;
    // the stiffness: escape_air_slide_stiff_frame, toward _u_stiff_frame (straight up) or _d_stiff_frame
    // (straight down) with the direction's angle
    f32 deg = ult_atan2(dy, sm_absf(dx)) * (180.0F / 3.14159265F);
    f32 s0 = ult_pm(w, e, "escape_air_slide_stiff_frame");
    f32 s1 = deg >= 0.0F ? ult_pm(w, e, "escape_air_slide_u_stiff_frame") : ult_pm(w, e, "escape_air_slide_d_stiff_frame");
    x->sf[EA_STIFF_FRAME] = s0 + (s1 - s0) * (sm_absf(deg) / 90.0F);
    x->sf[EA_STIFF_START] = ult_pm(w, e, "escape_air_slide_stiff_start_frame");
    x->sf[EA_CANCEL] = ult_pm(w, e, "escape_air_slide_cancel_frame");
    x->si[EA_BACK_END] = (s32)ult_pm(w, e, "escape_air_slide_back_end_frame");
    f32 v0, v1 = ult_pm(w, e, "escape_air_slide_end_speed");
    s32 n;
    ult_escape_air_slide_params(w, e, &v0, &n);
    x->si[EA_SLIDE_TIME] = n > 0 ? n : 1;
    x->sf[EA_BRAKE] = (v0 - v1) / (f32)x->si[EA_SLIDE_TIME];
    ult_change_motion(w, e, H("escape_air_slide"), 0.0F, 1.0F);
    f32 b[2];
    slide_back_speed(w, e, 0, b);
    ult_escape_air_stop(w, e, b[0], b[1], 0.0F, 0.0F);
}

// The slide's steps, after the frame's move (status frame k): the back step's speeds, the slide's reset at
// the back step's end, the change to gravity and air control escape_air_slide_time frames later.
static void escape_air_slide(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (!ult_sflag(x, EA_SLIDE) || ult_sflag(x, EA_KINE_FALL)) return;
    s32 k = x->status_frame, back = x->si[EA_BACK_END];
    if (k < back) {
        f32 b[2];
        slide_back_speed(w, e, k, b);
        ult_escape_air_stop(w, e, b[0], b[1], 0.0F, 0.0F);
    } else if (k == back) {
        f32 dx = x->sf[EA_DIR_X], dy = x->sf[EA_DIR_Y], v = 0.0F, a = x->sf[EA_BRAKE];
        { s32 nn; ult_escape_air_slide_params(w, e, &v, &nn); }
        ult_escape_air_stop(w, e, v * dx, v * dy, a * sm_absf(dx), a * sm_absf(dy));
    } else if (k >= back + x->si[EA_SLIDE_TIME]) {
        ult_escape_air_kine_fall(w, e);
        ult_sflag_set(x, EA_KINE_FALL, true);
    }
}

// The stiffness (sub_escape_air_uniq): from the stiff start frame the motion plays to its cancel frame (its end
// when that is unset) by the stiff frame; once the motion's cancel frame is reached, at rate 1 again.
static void escape_air_stiff(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    const UltMotionDef *m = ult_motion_def(w, e, x->motion);
    if (!ult_sflag(x, EA_STIFF)) {
        f32 s = x->sf[EA_STIFF_START];
        if (s >= 0.0F && x->frame >= s) {
            f32 c = x->sf[EA_CANCEL];
            if (c < 0.0F) c = m ? m->end : x->frame;
            f32 sf = x->sf[EA_STIFF_FRAME];
            if (sf <= x->frame) sf = m ? m->end : x->frame + 1.0F;
            x->rate = x->rate * ((c - x->frame) / (sf - x->frame));
            ult_sflag_set(x, EA_STIFF, true);
        }
    } else if (!ult_sflag(x, EA_END_STIFF) && ult_cancel_enabled(w, e)) {
        x->rate = 1.0F;
        ult_sflag_set(x, EA_END_STIFF, true);
    }
}

// status_end_EscapeAir into a landing: the landing lag (instance FLOAT_LANDING_FRAME) — landing_frame_escape_air,
// or for a slide from landing_frame_escape_air_slide_max down to _slide by how far the motion got.
static void escape_air_landing(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (!ult_sflag(x, EA_SLIDE)) {
        x->landing_frame = ult_cp(w, e, "landing_frame_escape_air");
        return;
    }
    const UltMotionDef *m = ult_motion_def(w, e, x->motion);
    f32 t = m && m->end > 0.0F ? x->frame / m->end : 1.0F;
    f32 hi = ult_pm(w, e, "landing_frame_escape_air_slide_max"), lo = ult_pm(w, e, "landing_frame_escape_air_slide");
    x->landing_frame = hi + (lo - hi) * t;
    // landing during the slide carries its speed on along the floor (escape_air_slide_landing_speed_max;
    // claim ult.escape-air.landing-slide, not traced)
    if (((x->en_on >> ULT_KE_STOP) & 1) && !ult_sflag(x, EA_KINE_FALL)) {
        f32 v = x->en[ULT_KE_STOP].speed[0] * ult_pm(w, e, "landing_speed_mul_escape_air_slide");
        f32 mx = ult_cp(w, e, "escape_air_slide_landing_speed_max");
        x->landing_slide = v > mx ? mx : v < -mx ? -mx : v;
    }
}

bool ult_escape_air_allowed(const Entity *e) { return !ult_iflag(ult_cext(e), ULT_IF_DISABLE_ESCAPE_AIR); }

void ult_escape_air_restore(Entity *e) { ult_iflag_set(ult_ext(e), ULT_IF_DISABLE_ESCAPE_AIR, false); }

static void getup_xlu(World *w, Entity *e, bool enter)
{
    UltExt *x = ult_ext(e);
    const UltMotionDef *m = ult_motion_def(w, e, x->motion);
    if (x->xlu_carry && x->xlu_carry != x->motion + 1) x->xlu_carry = 0;
    if (!m || (!m->xlu_start && !m->xlu_end) || x->whole_lua) return;   // (a status that sets the whole-body status itself, Zelda's Farore's Wind: the lua's value stands)
    f32 f = x->frame + (enter ? 0.0F : x->rate * (x->rate_mul > 0.0F ? x->rate_mul : 1.0F)) + 1.0F;   // (the frame the next record shows: exec runs one tick ahead of it; the step is the motion's with its script's rate op: Kazuya's Demon Flip at 0.667, sp_demon_ground 485)
    if (!(m->flags & 0x2) && m->end > 0.0F && f > m->end + 1.0F) f = m->end + 1.0F;   // (an ended motion stays on its last frame, so its window goes on: Sheik's Vanish, special_hi_start xlu 14 .. 37 over an end of 35, sp_sheik_ground 797 .. 815; claim ult.hit.xlu-ended-motion)
    // Villager's and Isabelle's Pocket (482) takes over from their Search (481) in the same clip (xlu 1 .. 5): the body is normal from its first record (sp_murabito_pocket 327 .. 331,
    // sp_shizue_pocket; claim ult.murabito.pocket-whole). Not general: Sheik's Vanish keeps its window over the status change (sp_sheik_ground), so the rule is the Pocket's alone
    if (enter && x->status == 482 && m->xlu_start > 0 && f > (f32)m->xlu_start && (!strcmp(ult_char(w, e)->base.name, "murabito") || !strcmp(ult_char(w, e)->base.name, "shizue"))) x->xlu_carry = x->motion + 1;
    e->hit.body.state = f >= (f32)m->xlu_start && f < (f32)m->xlu_end && x->xlu_carry != x->motion + 1 ? SM_HURT_INTANGIBLE : SM_HURT_NORMAL;   // (Down_stand_u 1..23 shows 22 frames, passive 1..21 shows 20)
}

// A special's intangibility: the motion list's xlu frames as the get-ups' (Mario's up special: xlu [3, 7], intangible from the record showing frame 2.0; claim ult.hit.special-xlu).
void ult_special_xlu(World *w, Entity *e)
{
    getup_xlu(w, e, false);
}

// The dodges' intangibility: param_motion <escape>_hit_xlu_frame for _hit_normal_frame frames.
static void dodge_xlu(World *w, Entity *e, const char *which)
{
    UltExt *x = ult_ext(e);
    f32 s, n;
    escape_window(w, e, which, &s, &n);
    // the frame this tick's advance reaches (the air dodge's window: airdodge_mario intangible from status
    // frame 2 for 19 frames (the slide) and 27 (neutral), through its stiffness's rate)
    // (the rolls' window counts status frames, edges_roll_mario's penalised roll at rate 0.909: intangible from its 4th status frame for 10)
    f32 f = strncmp(which, "escape_air", 10) ? (f32)x->status_frame : x->frame + x->rate;
    bool xlu = n > 0.0F && f >= s && f < s + n;
    e->hit.body.state = (u8)(SM_HURT_NORMAL + (xlu ? 2 : 0));
}

static bool more_enter(World *w, Entity *e, s32 status)
{
    UltExt *x = ult_ext(e);
    switch (status) {
    case UST_ATTACK_S3: attack_begin(w, e, s3_motion(w, e)); return true;
    case UST_ATTACK_HI3: attack_begin(w, e, "attack_hi3"); return true;
    case UST_ATTACK_LW3: attack_begin(w, e, "attack_lw3"); return true;
    case UST_ATTACK_DASH: attack_begin(w, e, "attack_dash"); return true;
    case UST_ATTACK_HI4_START: attack_begin(w, e, "attack_hi4"); return true;
    case UST_ATTACK_LW4_START: attack_begin(w, e, "attack_lw4"); return true;
    case UST_ATTACK_S4_HOLD: case UST_ATTACK_HI4_HOLD: case UST_ATTACK_LW4_HOLD:
        ult_change_kinetic(w, e, 16);
        x->rate = 0.0F;   // the charge holds the motion (the game's hold motions aren't played)
        x->sf[0] = 0.0F;
        return true;
    case UST_ATTACK_HI4: case UST_ATTACK_LW4:
        ult_change_kinetic(w, e, 16);
        x->rate = 1.0F;
        return true;
    case UST_ATTACK_AIR: {
        s32 k = air_kind(w, e);
        if (k == 4 && ult_pickel_is(w, e)) {   // Steve's down air: the anvil (ult_ft_pickel.c)
            s32 pv = x->prev_status;
            ult_change_status(w, e, UST_PK_ATTACK_AIR_LW_START);
            x->prev_status = pv;   // (the game's START follows the fall itself: prev_state 11 in sp_pickel_steve_air 926 .. 945, not the ATTACK_AIR the sim goes through)
            return true;
        }
        ult_change_kinetic(w, e, 20);   // MOTION_FALL: the fall and the air control go on
        x->attack_instance++;
        x->inflicted = 0;
        x->air_kind = (u8)k;
        ult_change_motion(w, e, H(kAirMotion[k]), 0.0F, 1.0F);
        return true;
    }
    case UST_LANDING_ATTACK_AIR: {
        s32 k = x->air_kind <= 4 ? x->air_kind : 0;
        f32 lag = ult_fp(w, e, kAirLag[k]);
        const UltChar *c = ult_char(w, e);
        s32 mi = ult_motion_index(c, H(kAirLanding[k]));
        ult_change_kinetic(w, e, 16);
        // ref: common sub_get_adjust_rate_from_cancel_frame: the rate is the motion list's cancel frame less one over the lag (the clip runs on to its end after the lag; the ground actions open at the lag,
        // the landing's STIFF_CANCEL), else the clip's end over the lag. Steve's landing from his swing (sp_pickel_steve_air: 19 / 12 = 1.5833, 22 ticks)
        if (mi >= 0 && c->motions[mi].clip && lag > 0.0F) {
            const UltMotionDef *lm = &c->motions[mi];
            ult_change_motion(w, e, H(kAirLanding[k]), 0.0F, (lm->cancel_frame > 0 ? (f32)lm->cancel_frame - 1.0F : lm->end) / lag);
        }
        else ult_change_motion(w, e, H("landing_light"), 0.0F, 1.0F);
        return true;
    }
    case UST_ESCAPE_F: case UST_ESCAPE_B:
        ult_change_kinetic(w, e, 16);
        x->no_jostle = 1;
        ult_change_motion(w, e, H(status == UST_ESCAPE_F ? "escape_f" : "escape_b"), 0.0F,
                          escape_rate(w, e, status == UST_ESCAPE_F ? "escape_f_penalty_motion_rate" : "escape_b_penalty_motion_rate"));
        e->hit.shield.active = 0;
        return true;
    case UST_ESCAPE_AIR: escape_air_enter(w, e); return true;
    default: return false;
    }
}

static bool more_exec(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    switch (x->status) {
    case UST_ATTACK_S4_HOLD: case UST_ATTACK_HI4_HOLD: case UST_ATTACK_LW4_HOLD:
        x->rate = 0.0F;
        x->sf[0] += 1.0F;
        return true;
    case UST_ESCAPE_F: dodge_xlu(w, e, "escape_f"); return true;
    case UST_ESCAPE_B: dodge_xlu(w, e, "escape_b"); return true;
    case UST_ESCAPE_AIR: dodge_xlu(w, e, ult_sflag(x, EA_SLIDE) ? "escape_air_slide" : "escape_air"); return true;
    case UST_ATTACK_S3: case UST_ATTACK_HI3: case UST_ATTACK_LW3: case UST_ATTACK_DASH: case UST_ATTACK_HI4_START:
    case UST_ATTACK_LW4_START: case UST_ATTACK_HI4: case UST_ATTACK_LW4: case UST_ATTACK_AIR: case UST_LANDING_ATTACK_AIR:
        return true;
    default: return false;
    }
}

static bool more_main(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    bool air = e->situation != SM_GROUND;
    switch (x->status) {
    case UST_ATTACK_S3: case UST_ATTACK_HI3: case UST_ATTACK_DASH: case UST_ATTACK_HI4: case UST_ATTACK_LW4:
        if (air) { ult_request_status(e, UST_FALL); return true; }
        if (ult_cancel_enabled(w, e) && ult_ground_checks(w, e)) return true;
        if (x->motion_ended) ult_request_status(e, UST_WAIT);
        return true;
    case UST_ATTACK_LW3:
        if (air) { ult_request_status(e, UST_FALL); return true; }
        if (x->motion_ended) ult_request_status(e, x->pad.stick[1] <= ult_cp(w, e, "squat_stick_y") ? UST_SQUAT_WAIT : UST_WAIT);
        return true;
    case UST_ATTACK_HI4_START: case UST_ATTACK_LW4_START: {
        if (air) { ult_request_status(e, UST_FALL); return true; }
        bool hi = x->status == UST_ATTACK_HI4_START;
        if (sflag(x, AF_START_SMASH_HOLD))
            ult_request_status(e, (x->pad.button & 0x1) ? (hi ? UST_ATTACK_HI4_HOLD : UST_ATTACK_LW4_HOLD) : (hi ? UST_ATTACK_HI4 : UST_ATTACK_LW4));
        else if (x->motion_ended) ult_request_status(e, UST_WAIT);
        return true;
    }
    case UST_ATTACK_S4_HOLD: case UST_ATTACK_HI4_HOLD: case UST_ATTACK_LW4_HOLD:
        if (air) { ult_request_status(e, UST_FALL); return true; }
        if (!(x->pad.button & 0x1) || x->sf[0] >= ULT_SMASH_HOLD_MAX) ult_request_status(e, smash_of_hold(x->status));
        return true;
    case UST_ATTACK_AIR:
        if (!air) { ult_request_status(e, UST_LANDING_ATTACK_AIR); return true; }
        if (!ult_sflag(x, ULT_SF_DIVE) && ((x->en_on >> ULT_KE_CONTROL) & 1)) {   // the fast fall goes on in an aerial
            f32 s[2];
            ult_sum_speed(e, s);
            if (s[1] < 0.0F && x->pad.stick[1] <= ult_cp(w, e, "dive_cont_value") &&
                (f32)x->pad.flick[1] < ult_cp(w, e, "dive_flick_frame_value"))
                ult_sflag_set(x, ULT_SF_DIVE, true);
        }
        {   // ref: common status_AttackAir_Main_common: from the cancel (the motion's cancel frame less one as the main sees it) sub_air_check_fall_common; claim ult.attack-air.cancel-frame
            const UltMotionDef *m = ult_motion_def(w, e, x->motion);
            if (x->status_frame > 0 && m && m->cancel_frame > 0 && x->frame + 1.0F >= (f32)m->cancel_frame && ult_air_checks(w, e)) return true;
        }
        if (x->motion_ended) ult_request_status(e, UST_FALL);
        return true;
    case UST_LANDING_ATTACK_AIR:
        if (air) { ult_request_status(e, UST_FALL); return true; }
        // the ground actions open once the lag is up (sub_landing_uniq_check_attack_air: STATUS_LANDING_WORK_INT_FRAME >= the lag param, STIFF_CANCEL)
        if ((f32)x->status_frame >= ult_fp(w, e, kAirLag[x->air_kind <= 4 ? x->air_kind : 0]) && ult_ground_checks(w, e)) return true;
        if (x->motion_ended) ult_request_status(e, UST_WAIT);
        return true;
    case UST_ESCAPE_F: case UST_ESCAPE_B:   // ref: common sub_escape_fb_main (the forward roll's game script turns it)
        if (dodge_cancel(w, e, x->status == UST_ESCAPE_F ? "escape_f_cancel_frame" : "escape_b_cancel_frame", 1.0F) && ult_ground_checks(w, e)) return true;
        if (x->motion_ended) {
            x->en[ULT_KE_MOTION].speed[0] = x->en[ULT_KE_MOTION].speed[1] = 0.0F;   // (the roll's last step isn't carried into Wait: edges_roll_mario 515 shows 0)
            ult_request_status(e, UST_WAIT);
        }
        return true;
    case UST_ESCAPE_AIR:   // ref: common sub_escape_air_common_main
        escape_air_slide(w, e);
        escape_air_stiff(w, e);
        if (ult_sflag(x, EA_CLIFF) && ult_cliff_check(w, e)) return true;
        if (!air) {
            escape_air_landing(w, e);
            ult_request_status(e, UST_LANDING);
            return true;
        }
        if (x->motion_ended) ult_request_status(e, UST_FALL);
        return true;
    default: return false;
    }
}

// --- dispatch ------------------------------------------------------------------------------------------

bool ult_attack_enter(World *w, Entity *e, s32 status)
{
    UltExt *x = ult_ext(e);
    if (more_enter(w, e, status)) return true;
    switch (status) {
    case UST_ATTACK: attack_enter(w, e); return true;
    case UST_ATTACK_S4_START: attack_s4_start_enter(w, e); return true;
    case UST_ATTACK_S4:   // the motion continues (out of the charge: at rate 1 again; frontend play)
        ult_change_kinetic(w, e, 16);
        if (x->prev_status == UST_ATTACK_S4_HOLD) x->rate = 1.0F;
        return true;
    case UST_GUARD_ON:
        ult_change_kinetic(w, e, 85);
        ult_change_motion(w, e, H("guard_on"), 0.0F, 1.0F);
        x->si[GF_MIN_FRAME] = (s32)ult_cp(w, e, "shield_min_frame");
        x->shield_recover_delay = (s32)ult_cp(w, e, "guard_off_disable_shield_recovery");
        guard_shield_on(w, e);
        return true;
    case UST_GUARD:   // keeps the motion it comes from (guard_on / guard_damage at their end)
        ult_change_kinetic(w, e, 16);
        guard_shield_on(w, e);
        return true;
    case UST_GUARD_OFF: guard_off_enter(w, e); return true;
    case UST_CATCH:
        ult_change_kinetic(w, e, 16);
        x->catch_target = -1;
        ult_change_motion(w, e, H("catch"), 0.0F, 1.0F);
        return true;
    case UST_CATCH_PULL:
        ult_change_kinetic(w, e, 16);
        ult_change_motion(w, e, H("catch_pull"), 0.0F, 1.0F);
        return true;
    case UST_CATCH_DASH_PULL:   // (a mixed match's: the interpreter has the catch statuses in a match of Ultimate's fighters only, ult_lua.c xgame_grab)
        ult_change_kinetic(w, e, 76);   // (the dash's speed carried and braked: claim ult.kinetic.catch-dash-pull)
        ult_change_motion(w, e, ult_has_motion(w, e, "catch_dash_pull") ? H("catch_dash_pull") : H("catch_pull"), 0.0F, 1.0F);
        return true;
    case UST_CATCH_WAIT:
        ult_change_kinetic(w, e, 16);
        ult_change_motion(w, e, H("catch_wait"), 0.0F, 1.0F);
        return true;
    case UST_THROW:
        // ref: common status_Throw: the thrower is invincible (HitModule whole INVINCIBLE)
        ult_change_kinetic(w, e, 16);
        e->hit.body.state = SM_HURT_NORMAL + 1;
        x->throw_set = 0;
        x->attack_instance++;
        return true;   // the motion: CatchWait's choice
    case UST_ESCAPE:
        ult_change_kinetic(w, e, 16);
        x->no_jostle = 1;   // status_pre_Escape's init_settings: no jostle (claim ult.escape.no-jostle)
        ult_change_motion(w, e, H("escape"), 0.0F, escape_rate(w, e, "escape_penalty_motion_rate"));
        x->pad.flick[1] = 254;   // ControlModule::reset_flick_y
        return true;
    default: return false;
    }
}

bool ult_attack_exec(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (more_exec(w, e)) return true;
    switch (x->status) {
    case UST_ATTACK: attack_exec(w, e); return true;
    case UST_GUARD_ON: case UST_GUARD: guard_exec(w, e); return true;
    case UST_GUARD_OFF:
        if (x->si[1] > 0 && --x->si[1] == 0) e->hit.shield.active = 0;
        return true;
    case UST_THROW:
        // the invincibility lasts until the throw lets go
        if (x->catch_target < 0) e->hit.body.state = SM_HURT_NORMAL;
        return true;
    default: return false;
    }
}

// The ground statuses' mains change to Fall once the fighter is airborne (the floor gone from under it):
// sub_escape_fb_main, status_Escape_Main, status_Catch_Main, status_Throw_Main,
// sub_status_guard_on_main_air_common, status_Attack_Main's sub_air_check_fall_common. (Their ground
// correction stops them at a floor's end, ult_env.c; this is for a floor that goes.)
static bool ground_only(s32 s)
{
    switch (s) {
    case UST_ATTACK: case UST_ESCAPE: case UST_ESCAPE_F: case UST_ESCAPE_B: case UST_GUARD_ON: case UST_GUARD:
    case UST_GUARD_OFF: case UST_CATCH: case UST_CATCH_PULL: case UST_CATCH_DASH_PULL: case UST_CATCH_WAIT: case UST_THROW:
        return true;
    default:
        return false;
    }
}

bool ult_attack_main(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (e->situation == SM_AIR && ground_only(x->status)) {
        ult_request_status(e, UST_FALL);
        return true;
    }
    if (more_main(w, e)) return true;
    switch (x->status) {
    case UST_ATTACK: return attack_main(w, e);
    case UST_ATTACK_S4_START: return attack_s4_start_main(w, e);
    case UST_ATTACK_S4: return attack_s4_main(w, e);
    case UST_GUARD_ON:   // ref: common status_GuardOn_Main
        if (ult_pickel_guard(w, e)) return true;   // Steve: the table re-made (ult_ft_pickel.c)
        if (guard_main_common(w, e)) return true;
        if (x->motion_ended) ult_request_status(e, UST_GUARD);
        return true;
    case UST_GUARD:   // ref: common status_Guard_Main
        if (ult_pickel_guard(w, e)) return true;
        guard_main_common(w, e);
        return true;
    case UST_GUARD_OFF: {   // ref: common status_GuardOff_Main_common: the motion's end -> Wait
        if (ult_ground_jump(w, e)) return true;   // (a jump leaves the shield drop at once: batch 2, guardoff>jump)
        const UltMotionDef *gm = ult_motion_def(w, e, x->motion);
        if (gm && gm->cancel_frame > 0 && x->frame >= (f32)gm->cancel_frame - 1.5F && ult_ground_checks(w, e)) return true;   // (from the cancel frame less one: batch 2 of the input buffer audit, claim ult.input.dodge-cancel)
        if (x->motion_ended) ult_request_status(e, UST_WAIT);
        return true;
    }
    case UST_CATCH:
        if (x->motion_ended) ult_request_status(e, x->catch_target >= 0 ? UST_CATCH_WAIT : UST_WAIT);   // (Olimar's Chain holds while he stays in CATCH, ult_ft_pikmin_art_chain.inc)
        return true;
    case UST_CATCH_PULL:
    case UST_CATCH_DASH_PULL:
        if (x->motion_ended && !ult_pickel_reeling(w, e)) ult_request_status(e, UST_CATCH_WAIT);
        return true;
    case UST_CATCH_WAIT: {
        u64 k = throw_motion(w, e);
        if (k && x->catch_target >= 0) {
            ult_change_status(w, e, UST_THROW);
            ult_change_motion(w, e, k, 0.0F, 1.0F);
            // the held fighter: Thrown, its motion matching the throw (thrown_f / _b / _hi / _lw); another
            // game's takes its own thrown pose on the throw joint until the throw's hit (sm_xhit.h xg_hold_thrown); ours on a split's other side keeps its captured one
            Entity *v = &w->entities[x->catch_target];
            if (v->game != e->game) xg_hold_thrown(w, e, v, k == H("throw_f") ? XTHROW_F : k == H("throw_b") ? XTHROW_B : k == H("throw_hi") ? XTHROW_HI : XTHROW_LW);
            if (!entity_peer(v, e)) return true;
            ult_change_status(w, v, UST_THROWN);
            const char *sfx = k == H("throw_f") ? "thrown_f" : k == H("throw_b") ? "thrown_b" : k == H("throw_hi") ? "thrown_hi" : "thrown_lw";
            ult_change_motion(w, v, ult_thrown_motion(w, v, H(sfx)), 0.0F, 1.0F);
        }
        return true;
    }
    case UST_THROW:
        if (x->motion_ended) ult_request_status(e, UST_WAIT);
        return true;
    case UST_ESCAPE:
        escape_exec(w, e);
        if (dodge_cancel(w, e, "escape_attack_frame", 1.0F) && ult_attack_groups(w, e)) return true;   // (the attacks and specials first)
        if (dodge_cancel(w, e, "escape_n_cancel_frame", 1.0F) && ult_ground_checks(w, e)) return true;
        if (x->motion_ended) ult_request_status(e, UST_WAIT);
        return true;
    default: return false;
    }
}

// The get-ups' and the techs' intangibility (DOWN_STAND 0x57, _FB, _ATTACK, PASSIVE 0x67, _FB 0x68): the motion list's xlu frames (xlu_start..xlu_end,
// 1-based) on the motion frame the record shows, as the fighters' own statuses apply them (claim ult.hit.getup-xlu). `enter`: the status's first record.
void ult_getup_xlu_enter(World *w, Entity *e, s32 status)
{
    if (status == 0x57 || status == 0x58 || status == 0x59 || status == 0x67 || status == 0x68 || (status >= 134 && status <= 140)) getup_xlu(w, e, true);   // (134 .. 140: the trip statuses' motion-list xlu, claim ult.hit.slip-xlu)
    else if (status >= UST_SPECIAL_N && status < 0x300) getup_xlu(w, e, true);   // (a special's first record too: Luigi's missile, xlu 1..6, is intangible from its frame 0; claim ult.hit.special-xlu)
}

// The dodges' intangibility the game's motion module applies from the motion's xlu frames: the statuses run from lua2cpp_common don't set it.
void ult_dodge_engine(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    switch (x->status) {
    case 0x57: case 0x58: case 0x59: case 0x67: case 0x68: case 134: case 135: case 136: case 137: case 138: case 139: case 140: getup_xlu(w, e, false); break;
    case UST_ESCAPE_F: dodge_xlu(w, e, "escape_f"); break;
    case UST_ESCAPE_B: dodge_xlu(w, e, "escape_b"); break;
    case UST_ESCAPE_AIR:
        dodge_xlu(w, e, ult_sflag(x, EA_SLIDE) ? "escape_air_slide" : "escape_air");
        x->si[5]++;     // FIGHTER_STATUS_ESCAPE_WORK_INT_FRAME: the frames of the air dodge, counted by the game's C++ (sub_escape_air_uniq(true)); the tech on landing reads it (claim ult.escape-air.passive-frame)
        x->si[0xC]++;   // FIGHTER_STATUS_ESCAPE_AIR_SLIDE_WORK_INT_SLIDE_FRAME: the frames of the slide's step, counted by the game (the lua code resets it at a step's change)
        break;
    default: break;
    }
}


// The spot dodge's window is evaluated after the move (its status main), from the motion frame the advance reached.
void ult_dodge_engine_main(World *w, Entity *e)
{
    if (ult_ext(e)->status == UST_ESCAPE) escape_exec(w, e);
}
