// ult_ft_demon.c — Kazuya's back walk and back dash, the sword hit's attacker stop (research/ultimate/status_interpreter.md section 54g).
#include <string.h>

#include "ult_a64.h"
#include "ult_hash.h"
#include "ult_hit.h"
#include "ult_status.h"
#include "ult_work.h"
#include "ult_lua_int.h"

// Kazuya in Wait with the single opponent on the side he faces: a stick pushed back does not turn him (TURN / TURN_DASH are shut); his own Wait loop
// (lifted lua2cpp_demon WAIT.main.loop) takes WALK_BACK (486, facing kept), whose loop takes DASH_BACK (489) from a flick inside turn_frame. The game's
// 4N4 traces (sp_demon_w37_4n4) show WALK_BACK at the first tick of the push and DASH_BACK three ticks later; the common ground group made TURN_DASH
// (whose pre interrupts to DASH_BACK at once, turning round). Claim ult.demon.walk-back
// ref: lua2cpp_demon WAIT.main.loop / WALK_BACK.main.loop / TURN_DASH pre (tools/ultimate_lift.py status)
bool ult_demon_shut_turn(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (x->status != UST_WAIT || strcmp(ult_char(w, e)->base.name, "demon")) return false;
    f32 side = 0.0F;
    if (!ult_wk_get_float(x, 0x4C, &side) || side == 0.0F) return false;
    return side == (f32)e->posture.facing;
}

// Kazuya's Rage state. The game's damage callback (main+0x934050 / 0x9341a0, FighterDemon) calls sub_931840: with the damage at or over param_private rage_damage (100) the fighter
// gets IW_FLAG_ENABLE_RAGE_SYSTEM (0x200000E3) and IW_INT_RAGE_SYSTEM_FRAME (0x100000C9) above 0, which is all the lifted lua reads (SPECIAL_LW's pre makes ATTACK_RAGE, 623 held long
// makes it from the step statuses; ATTACK_RAGE / _CATCH / _FALL / _GROUND are the Rage Drive). 130 percent after a jab: Rage Drive at once (sp_demon_w38_rage_lw 441); 97.3 percent: the
// plain Demon Slayer (sp_demon_w38_rage_p95). Claim ult.demon.rage-start
// The rage frame is a pool, not a clock (main+0x9325e0, the per-frame step; sp_demon_rage_end): sub_931ac0 starts it at rage_system_frame[fighters - 1] rage_cancel_frame (650) and sets
// IW_FLAG 0x200000E4 (once a stock); the damage he takes in Rage takes trunc(percent x rage_frame_damage_rate) off (17.6 in a 1v1: 3.78 -> 66); a whiffed grab (CATCH's end) and a whiffed
// Rage Drive grab (ATTACK_RAGE's end) take the row's 110 (FighterSpecializer_Demon::sub_rage_system, the lua's native); a landed Rage Drive's ground end sets it to 0. At or below
// rage_before_end_frame (240) the flag 0x200000E6 rises (the aura's warning), at or below 0 Rage ends (outside DEAD 181 and 509), each read a record after the change.
// Damage before the battle runs (the probe's starting percent) arms IW_FLAG 0x200000E5 and a count of 3 that runs down once the battle does (650 at 220 in the recordings).
// Claim ult.demon.rage-end
// ref: FighterDemon sub_931840 / sub_931ac0 / sub_9325e0, main+0x9341a0, FighterSpecializer_Demon::sub_rage_system (tools/ultimate_lift.py native)
enum { WK_RAGE_ON = 0x200000E3, WK_RAGE_USED = 0x200000E4, WK_RAGE_PEND = 0x200000E5, WK_RAGE_WARN = 0x200000E6, WK_RAGE_FRAME = 0x100000C9 };

static bool is_demon(World *w, const Entity *e) { return e->kind == SM_KIND_FIGHTER && e->game == SM_GAME_ULTIMATE && !strcmp(ult_char(w, e)->base.name, "demon"); }
static bool wflag(UltExt *x, u32 id)
{
    bool b = false;
    return ult_wk_get_flag(x, id, &b) && b;
}

// the row of rage_system_frame for the match's fighter count (the game's sub_9320f0, clamped to the list)
static u32 rage_row(World *w)
{
    s32 n = 0;
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *o = &w->entities[i];
        n += (o->kind == SM_KIND_FIGHTER || o->kind == SM_KIND_DORMANT) && o->game == SM_GAME_ULTIMATE && o->fighter.role == SM_BODY_LEADER;
    }
    return n < 1 ? 0u : n > 7 ? 6u : (u32)(n - 1);
}

static void rage_set(World *w, Entity *e, bool on)
{
    UltExt *x = ult_ext(e);
    (void)ult_wk_set_flag(x, WK_RAGE_ON, on);
    if (!on) return;
    (void)ult_wk_set_int(x, WK_RAGE_FRAME, (s32)ult_vl_at(w, e, "rage_system_frame", rage_row(w), "rage_cancel_frame"));
    (void)ult_wk_set_flag(x, WK_RAGE_USED, true);
    (void)ult_wk_set_flag(x, WK_RAGE_WARN, false);
}

void ult_demon_damage_taken(World *w, Entity *e)
{
    if (!is_demon(w, e)) return;
    UltExt *x = ult_ext(e);
    if (wflag(x, WK_RAGE_ON) || wflag(x, WK_RAGE_USED) || wflag(x, WK_RAGE_PEND)) return;
    if (e->fighter.percent < ult_vl(w, e, "param_private", "rage_damage")) return;
    rage_set(w, e, true);
}

// the damage he takes while in Rage (the handler's sub_int, before the start check)
void ult_demon_rage_damage(World *w, Entity *e, f32 taken)
{
    if (!is_demon(w, e) || taken <= 0.0F || !wflag(ult_ext(e), WK_RAGE_ON)) return;
    UltExt *x = ult_ext(e);
    s32 fr = 0;
    (void)ult_wk_get_int(x, WK_RAGE_FRAME, &fr);
    (void)ult_wk_set_int(x, WK_RAGE_FRAME, fr - (s32)(taken * ult_vl_at(w, e, "rage_system_frame", rage_row(w), "rage_frame_damage_rate")));
}

// FighterSpecializer_Demon::sub_rage_system(fighter, rage_drive): the row's 0x166df6c761 (true) or 0x15dfd4a045 (false), both 110, off the pool
void ult_demon_rage_whiff(World *w, Entity *e, bool rage_drive)
{
    if (!is_demon(w, e)) return;
    UltExt *x = ult_ext(e);
    s32 fr = 0;
    (void)ult_wk_get_int(x, WK_RAGE_FRAME, &fr);
    u64 h = ult_vl_row(ult_hash40("rage_system_frame"), rage_row(w));
    (void)ult_wk_set_int(x, WK_RAGE_FRAME, fr - (s32)ult_param_hash(w, e, h, rage_drive ? 0x166df6c761ull : 0x15dfd4a045ull));
}

// the probe's starting percent: damage before the battle runs (sub_931840 with [g+0xD2] clear)
void ult_demon_prematch_damage(World *w, Entity *e)
{
    if (!is_demon(w, e)) return;
    UltExt *x = ult_ext(e);
    if (wflag(x, WK_RAGE_ON) || wflag(x, WK_RAGE_USED) || e->fighter.percent < ult_vl(w, e, "param_private", "rage_damage")) return;
    (void)ult_wk_set_flag(x, WK_RAGE_PEND, true);
    (void)ult_wk_set_int(x, WK_RAGE_FRAME, 3);
}

// the per-frame step (before the tick's hits, so a change shows a record later)
void ult_demon_frame(World *w, Entity *e)
{
    if (!is_demon(w, e)) return;
    UltExt *x = ult_ext(e);
    s32 fr = 0;
    if (wflag(x, WK_RAGE_ON)) {
        (void)ult_wk_get_int(x, WK_RAGE_FRAME, &fr);
        if (!wflag(x, WK_RAGE_WARN) && fr <= (s32)ult_vl(w, e, "param_private", "rage_before_end_frame")) (void)ult_wk_set_flag(x, WK_RAGE_WARN, true);
        if (fr <= 0 && x->status != UST_DEAD && x->status != 509) rage_set(w, e, false);
    }
    if (wflag(x, WK_RAGE_PEND) && x->input_enabled) {
        (void)ult_wk_get_int(x, WK_RAGE_FRAME, &fr);
        (void)ult_wk_set_int(x, WK_RAGE_FRAME, --fr);
        if (fr <= 0) {
            (void)ult_wk_set_flag(x, WK_RAGE_PEND, false);
            rage_set(w, e, true);
        }
    }
}

// a KO: Rage ends and the next stock may have it again (unverified: the game's reset of 0x200000E4 was not read; claim ult.demon.rage-end)
void ult_demon_ko(World *w, Entity *e)
{
    if (!is_demon(w, e)) return;
    UltExt *x = ult_ext(e);
    (void)ult_wk_set_flag(x, WK_RAGE_ON, false);
    (void)ult_wk_set_flag(x, WK_RAGE_USED, false);
    (void)ult_wk_set_flag(x, WK_RAGE_PEND, false);
    (void)ult_wk_set_int(x, WK_RAGE_FRAME, 0);
}

// The Rage Drive's ground script sets ATTACK_RAGE_DRIVE_INT_TARGET_HIT_STATUS (0x11000011) to NORMAL on its first frame and makes the box in the same instant; the status's main
// loop (fn_28850) applies it to the fighter in the hold (HitModule::set_whole) in the game before the hit loop of that tick (sp_demon_w38_rage_lw 509: Fox is hit in the record the
// box appears), where the sim's script runs after the main. The ground status applies it at once. Claim ult.demon.rage-drive
// ref: lua2cpp_demon fn_28850 / ATTACK_RAGE_GROUND main loop
void ult_demon_target_hit_status(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (x->status != 512 || x->catch_target < 0 || x->catch_target >= w->nentities || strcmp(ult_char(w, e)->base.name, "demon")) return;
    s32 st = -1;
    if (!ult_wk_get_int(x, 0x11000011u, &st) || st < 0 || st > 3) return;
    ult_hit_clear_attacks(e);   // (the fall's box 0 goes with its hit list: the ground box that follows in the script is a new one, hit list empty in the record it appears: sp_demon_w38_rage_lw 509)
    Entity *v = &w->entities[x->catch_target];
    v->hit.body.state = (u8)(SM_HURT_NORMAL + st);
    (void)ult_wk_set_int(x, 0x11000011u, -1);
}

// --- Kazuya's back dash term (from 55l) ------------------------------------------------------------------------------------------------------------
// wave 39 task l (research/ultimate/status_interpreter.md section 55l): Kazuya's back dash term.
// Kazuya's CONT_TURN_DASH term (0x31) in the game's recordings (--wlog @dbg, sp_demon_w39l_4n4 / _back_hold / _4n4_long): shut in Wait while the single opponent is on the side he faces
// (his own Wait loop takes WALK_BACK first, 54g), shut in WALK_BACK (486) for its first three frames and open from the fourth, where the TURN_DASH command the push made (alive four
// ticks) is taken by the ground check and the TURN_DASH pre interrupts to DASH_BACK (489, the facing kept): WALK_BACK 381 .. 383, DASH_BACK 384 whether the stick is held, released at 383
// or pushed again at 391. The game's mechanism that opens the term on the fourth frame is not found; the lifted loop's own dash test (STATUS_FRAME <= turn_frame, flick under
// dash_flick_x) cannot make it. Claim ult.demon.walk-back-dash.
// ref: lua2cpp_demon WALK_BACK.main.loop / TURN_DASH pre; probes/switch/plugin/src/wlog.rs @dbg
// Returns -1 when the rule does not apply, else the term's answer.
int ult_demon_turn_dash_term(World *w, Entity *e)
{
    if (e->kind != SM_KIND_FIGHTER) return -1;
    UltExt *x = ult_ext(e);
    if (x->status != UST_WAIT && x->status != 486) return -1;
    const char *n = ult_char(w, e)->base.name;
    const bool rk = !strcmp(n, "ryu") || !strcmp(n, "ken");   // (Ryu and Ken: the same term answers, sp_ken_w47a_c41236 451 .. 454; claim ult.ryu.walk-back)
    if (strcmp(n, "demon") && !rk) return -1;
    if (x->status == UST_WAIT) {
        if (!rk) return ult_demon_shut_turn(w, e) ? 0 : -1;
        f32 side = 0.0F;
        return ult_wk_get_float(x, 0x4C, &side) && side != 0.0F && side == (f32)e->posture.facing ? 0 : -1;
    }
    // (Ryu / Ken: the stick down past squat_stick_y at the fourth frame goes to SQUAT, not DASH_BACK: sp_ken_w47a_c41236 454, one recording; claim ult.ryu.walk-back-squat)
    if (rk && x->pad.stick[1] <= ult_cp(w, e, "squat_stick_y")) return 0;
    return x->status_frame >= 3 ? 1 : 0;
}

// --- Kazuya's air specials given back on the floor (from 56g) --------------------------------------------------------------------------------------
// wave 40 task g (research/ultimate/status_interpreter.md section 56g): Kazuya and Sephiroth leftovers.
// Kazuya's Demon Flip (SPECIAL_S) and Wing (SPECIAL_HI) mains raise the instance flags DISABLE_AIR_SPECIAL_S and DISABLE_AIR_SPECIAL_HI (lua2cpp_demon), which shut his air side and up special
// for the rest of the air time; the game gives them back on the floor or the ledge (an air Wing after a Flip that landed in between starts at once: sp_demon_air 987, SPECIAL_HI 478 on the
// jump's frame 18). The flags are read by native code, so the lifted statuses never clear them; the floor, the ledge and a respawn do here (claim ult.demon.air-special-flags).
// ref: lua2cpp_demon SPECIAL_S main / SPECIAL_HI main
// The same for the other fighters whose air side special raises an instance flag that native code reads and clears on the floor (found by tools/side_sweep.py: the second air side special
// of the sweep never came in our sim, research/ultimate/side_specials.toml): Ridley's Space Pirate Rush (UNABLE_SPECIAL_S, ridley SPECIAL_S main in the air), Diddy Kong's Monkey Flip
// (SPECIAL_S_INPUT_UNABLE, SPECIAL_S_JUMP end into the fall) and Bayonetta's After Burner Kick (DISABLE_AIR_SPECIAL_S). Claim ult.status.air-side-flags
static const struct { const char *agent, *flag; } kAirFlags[] = {
    { "demon", "FIGHTER_DEMON_INSTANCE_WORK_ID_FLAG_DISABLE_AIR_SPECIAL_S" },
    { "demon", "FIGHTER_DEMON_INSTANCE_WORK_ID_FLAG_DISABLE_AIR_SPECIAL_HI" },
    { "ridley", "FIGHTER_RIDLEY_INSTANCE_WORK_ID_FLAG_UNABLE_SPECIAL_S" },
    { "diddy", "FIGHTER_DIDDY_INSTANCE_WORK_ID_FLAG_SPECIAL_S_INPUT_UNABLE" },
    { "bayonetta", "FIGHTER_BAYONETTA_INSTANCE_WORK_ID_FLAG_DISABLE_AIR_SPECIAL_S" },
};
enum { N_AIR_FLAGS = sizeof kAirFlags / sizeof kAirFlags[0] };
void ult_demon_ground_flags(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (!(e->situation == SM_GROUND || x->status == UST_CLIFF_CATCH || x->status == UST_CLIFF_WAIT || x->status == UST_DEAD || x->status == UST_REBIRTH)) return;
    static u64 s_agent[N_AIR_FLAGS];
    static u32 s_id[N_AIR_FLAGS];
    static bool s_init, s_ok[N_AIR_FLAGS];
    if (!s_init) {
        s_init = true;
        for (int i = 0; i < N_AIR_FLAGS; i++) {
            s_agent[i] = ult_hash40(kAirFlags[i].agent);
            s_id[i] = ult_lua_cval(kAirFlags[i].flag, &s_ok[i]);
        }
    }
    const u64 own = ult_char(w, e)->own_agent;
    for (int i = 0; i < N_AIR_FLAGS; i++)
        if (s_ok[i] && own == s_agent[i]) (void)ult_wk_set_flag(x, s_id[i], false);
}
