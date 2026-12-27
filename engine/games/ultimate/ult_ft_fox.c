// ult_ft_fox.c — Fox's specials in Ultimate: the blaster (neutral special) and the reflector (down special) run
// the shared code (engine/games/shared/shf_fox.c, written once for Smash 4 and Ultimate; research/crossgame.md
// §16) on Ultimate's module ops (ult_shf.c), with Ultimate's data below. His status code in lua2cpp_fox.nro
// (13.0.2), registered from its agent "fox" (probes/switch/status_funcs.py lists the registrations;
// lua_status.py reads a function), makes the same module calls as Smash 4's MSC:
//
//   FIGHTER_STATUS_KIND_SPECIAL_N (0x1DC)  pre +0x240F0, main +0x15000 (loop +0x1E7B0, substatus +0x1E7A0),
//                                          end +0x13A30
//   FIGHTER_STATUS_KIND_SPECIAL_LW (0x1DF) pre +0x23D10, init +0x11780, exec +0xA3B0, main +0x14C60
//                                          (loop +0x20720), end +0x13A20
//   FIGHTER_FOX_STATUS_KIND_SPECIAL_LW_LOOP (0x1E4) pre +0x25930, init +0x11780, exec +0xA3B0,
//                                          main +0x16FB0 (loop +0x1A1B0), end +0x13BC0
//   FIGHTER_FOX_STATUS_KIND_SPECIAL_LW_HIT (0x1E5)  pre +0x25D20, init +0x11780, exec +0xA3B0,
//                                          main +0x17020 (loop +0x19610), end +0x13BD0
//   FIGHTER_FOX_STATUS_KIND_SPECIAL_LW_END (0x1E6)  pre +0x26110, init +0x11780, exec +0xA3B0,
//                                          main +0x17140 (loop +0x18AE0), end +0x13BE0
// Their game scripts are Fox's (fox.acmd: game_specialnloop makes the bullet at frame 4 through
// ArticleModule::generate_article; game_speciallwstart's ATTACK at frame 3); the bullet itself is
// ult_article.c's. The params are vl.prc's param_special_n, param_special_lw, param_reflector.
//
// What stays here, Ultimate's module rather than Fox's code: which fighters have which specials (the transition
// groups), the status work the reflector's follow-ups keep (their init_settings masks), the statuses that stop at
// edges, the motion list's intangible frames, the reflector going with its status, and the reflect hand-over.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "shf_fox.h"
#include "ult_ft_jack_art.h"
#include "ult_article.h"
#include "ult_cmd.h"
#include "ult_hit.h"
#include "ult_lua.h"
#include "ult_lua_int.h"
#include "ult_shf.h"
#include "ult_status.h"

static bool is_fox(World *w, const Entity *e) { return e->kind == SM_KIND_FIGHTER && !strcmp(ult_char(w, e)->base.name, "fox"); }
static bool ult_reflector_fighter(World *w, const Entity *e) { const char *n = ult_char(w, e)->base.name; return !strcmp(n, "falco") || !strcmp(n, "wolf") || !strcmp(n, "lucario"); }
static bool cmd(const Entity *e, u32 c) { return (ult_cext(e)->pad.cmd & c) != 0; }
static void change(Entity *e, s32 s, bool clear)
{
    ult_ext(e)->next_status = s;
    if (clear) ult_pad_clear_commands(e);
}

// Fox's data for the shared code (the hash40s of his motion kinds; status work as 0x21000000 | n flags and
// 0x11000000 | n ints, FIGHTER_FOX_*_STATUS_WORK_ID_*; the terms as the engine's ULT_TERM_* bits).
static const ShfFoxDef kFoxDef = {
    .status = { UST_SPECIAL_N, UST_SPECIAL_LW, UST_FOX_SPECIAL_LW_LOOP, UST_FOX_SPECIAL_LW_HIT, UST_FOX_SPECIAL_LW_END },
    .st_wait = UST_WAIT, .st_fall = UST_FALL, .st_escape = UST_ESCAPE, .st_escape_f = UST_ESCAPE_F,
    .st_escape_b = UST_ESCAPE_B,
    .motion = {
        [SHF_FOX_M_N_START] = { { 0x0F3A6AACE3ull, 0x0F3A6AACE3ull }, { 0x1331F32137ull, 0x1331F32137ull } },   // special_(air_)n_start
        [SHF_FOX_M_N_LOOP] = { { 0x0EB8131AC9ull, 0x0EB8131AC9ull }, { 0x12FA41EF06ull, 0x12FA41EF06ull } },    // special_(air_)n_loop
        [SHF_FOX_M_N_END] = { { 0x0D20CD6527ull, 0x0D20CD6527ull }, { 0x11C0A0C60Eull, 0x11C0A0C60Eull } },     // special_(air_)n_end
        [SHF_FOX_M_LW_START] = { { 0x10EF97F71Full, 0x12D67DF8A1ull }, { 0x146E22785Full, 0x165B03A8A0ull } },  // special_(air_)lw_start(_l)
        [SHF_FOX_M_LW_LOOP] = { { 0x0F250902EBull, 0x116B7A1015ull }, { 0x132E908F3Full, 0x151D27E40Aull } },   // special_(air_)lw_loop(_l)
        [SHF_FOX_M_LW_HIT] = { { 0x0EB28CFD52ull, 0x10737F7DECull }, { 0x12F0DE089Dull, 0x14F2CAF2ACull } },    // special_(air_)lw_hit(_l)
        [SHF_FOX_M_LW_END] = { { 0x0EE8A2E8A2ull, 0x100A1E2294ull }, { 0x12AAF01D6Dull, 0x148BABADD4ull } },    // special_(air_)lw_end(_l)
    },
    .kinetic_ground_stop = 6, .kinetic_air_stop = 11,   // FIGHTER_KINETIC_TYPE_GROUND_STOP, _AIR_STOP
    // FIGHTER_FOX_BLASTER_STATUS_WORK_ID_FLAG_CONTINUE, _LOOP_ACCEPT, _LOOP; INT_STEP, INT_STEP_PREV
    .bl_continue = 0x2100000C, .bl_loop_accept = 0x2100000D, .bl_loop = 0x2100000E,
    .bl_step = 0x11000005, .bl_step_prev = 0x11000006,
    .term_fall = ULT_TERM_FALL,
    .article_blaster = 0,   // FIGHTER_FOX_GENERATE_ARTICLE_BLASTER
    // FIGHTER_FOX_REFLECTOR_STATUS_WORK_ID_FLAG_CONTINUE, _HIT_TO_RESTART, _SET_ATTACK; INT_STOP_Y_FRAME
    .rf_continue = 0x2100000C, .rf_hit_to_restart = 0x2100000E, .rf_set_attack = 0x2100000F,
    .rf_stop_y_frame = 0x11000007,
    .rf_landing = 0x200000E3,   // FIGHTER_FOX_INSTANCE_WORK_ID_FLAG_REFLECTOR_LANDING
    .term_rf_wait = ULT_TERM_SPECIAL_WAIT, .term_rf_fall = ULT_TERM_SPECIAL_FALL,
    .rf_end_cancel = true,      // (+0x18AE0 checks is_enable_cancel)
    .air_start_x_mul = { 0, "param_special_lw", "reflector_air_start_x_mul" },
    .air_stop_y_frame = { 0, "param_special_lw", "reflector_air_stop_y_frame" },
    .air_accel_y = { 0, "param_special_lw", "reflector_air_accel_y" },
    .init_keep_frame = { 0, "param_special_lw", "reflector_init_keep_frame" },
    .attack_frame = { 0, "param_special_lw", "reflector_attack_frame" },
    .turn_stick_x = { 0, "common", "turn_stick_x" },
    .fighter_air_accel_y = { 0, "fighter", "air_accel_y" },
};

// --- which fighters have which specials ------------------------------------------------------------------

static bool has_status(World *w, Entity *e, s32 status)
{
    if (is_fox(w, e) && (status == UST_SPECIAL_N || status == UST_SPECIAL_LW)) return true;
    if (ult_lua_has(w, e, status) || (ult_pickel_is(w, e) && ult_lua_owns(w, e, status))) return true;   // ULT_LUA: a fighter whose specials the interpreter runs (Wolf's; Steve's SPECIAL_N / S have a pre that interrupts)
    if (ult_pickel_has(w, e, status)) return true;   // Steve's neutral special (ult_ft_pickel.c)
    return ult_tmpl_has(w, e, status);   // the approximate specials (ult_ft_tmpl.c)
}

// Ryu's and Ken's command inputs (the CAT4 flags of ult_cmd.c, SPECIAL_N / _S / _HI_COMMAND 0x1 / 0x4 / 0x8): the statuses SPECIAL_N_COMMAND 491, SPECIAL_S_COMMAND 495, SPECIAL_HI_COMMAND 500 of the
// recording sp_ryu_cmd, ahead of the plain specials (ref: common sub_transition_group_check_special_command; the lua path reads the flags itself, this one is for the hand-coded statuses; claim
// ult.ryu.command-input)
bool ult_special_command(World *w, Entity *e)
{
    const UltPad *p = &ult_cext(e)->pad;
    if (e->situation != SM_GROUND || !(p->cmd4_life[0] || p->cmd4_life[2] || p->cmd4_life[3] || p->cmd4_life[4] || p->cmd4_life[5])) return false;
    if (!strcmp(ult_char(w, e)->base.name, "demon")) {   // Kazuya (51c, 52g): 623 + B ATTACK_STEP_2S 0x1EF, 623 + A (COMMAND_623STRICT) ATTACK_STEP_2F 0x1ED, 623 alone (COMMAND_623NB) ATTACK_STEP 0x1EB,
        // 323 + grab CATCH_COMMAND 0x201, 6N6 + A + B ATTACK_STAND_1 0x1F2 (sp_demon_cmd_a 387 / 547, sp_demon_cmdw_*)
        s32 ds = p->cmd4_life[3] ? 0x1EF : p->cmd4_life[4] ? 0x1ED : p->cmd4_life[5] ? 0x1EB : p->cmd4_life[0] ? 0x201 : 0x1F2;
        u32 fl = p->cmd4_life[3] ? 0x8u : p->cmd4_life[4] ? 0x2000u : p->cmd4_life[5] ? 0x1000u : p->cmd4_life[0] ? 0x4000000u : 0x2000000u;
        if (!has_status(w, e, ds)) return false;
        ult_cmd_clear_flag(w, e, 3, fl);
        change(e, ds, true);
        return true;
    }
    if ((p->cmd4_life[1] || p->cmd4_life[4]) && !strcmp(ult_char(w, e)->base.name, "dolly")) return false;   // (Terry's super specials: the lua2cpp check reads the CAT4 flags itself, ult_ft_dolly.c)
    s32 cs = p->cmd4_life[3] ? 500 : p->cmd4_life[2] ? 495 : 491;
    if (!strcmp(ult_char(w, e)->base.name, "dolly") && p->cmd4_life[3]) cs = 502;   // Terry: 236B SPECIAL_S_COMMAND 491, 214B SPECIAL_B_COMMAND 495, 623B SPECIAL_LW_COMMAND 502 (sp_dolly_cmd 307 / 447 / 587)
    if (!has_status(w, e, cs)) return false;
    ult_cmd_clear_flag(w, e, 3, cs == 500 ? 0x8u : cs == 495 ? 0x4u : 0x1u);
    change(e, cs, true);
    return true;
}

// ref: common sub_transition_group_check_ground_special (HI, S, LW, N) and _air_special (HI, LW, S, N):
// a command whose CONT_SPECIAL_* term is on (every status that runs the group has them) and whose status
// the fighter has. (The fighters' own special checks, global table slots 0x38..0x3B, are unset for Fox.)
bool ult_special_group(World *w, Entity *e)
{
    static const u32 kGround[4] = { ULT_CMD_SPECIAL_HI, ULT_CMD_SPECIAL_S, ULT_CMD_SPECIAL_LW, ULT_CMD_SPECIAL_N };
    static const u32 kAir[4] = { ULT_CMD_SPECIAL_HI, ULT_CMD_SPECIAL_LW, ULT_CMD_SPECIAL_S, ULT_CMD_SPECIAL_N };
    const u32 *order = e->situation == SM_GROUND ? kGround : kAir;
    if (ult_special_command(w, e)) return true;
    for (int i = 0; i < 4; i++) {
        if (!cmd(e, order[i])) continue;
        s32 st = order[i] == ULT_CMD_SPECIAL_N ? UST_SPECIAL_N : order[i] == ULT_CMD_SPECIAL_S ? UST_SPECIAL_S
                 : order[i] == ULT_CMD_SPECIAL_HI ? UST_SPECIAL_HI : UST_SPECIAL_LW;
        if (!has_status(w, e, st)) continue;
        change(e, st, true);
        return true;
    }
    return false;
}

void ult_special_keep(s32 status, u32 *keep_flags, u32 *keep_ints)
{
    // pre +0x25930 / +0x25D20 / +0x26110: FIGHTER_STATUS_WORK_KEEP_FLAG_FOX_REFLECTOR_FLAG (0xC000:
    // HIT_TO_RESTART, SET_ATTACK) and _INT (0x80: STOP_Y_FRAME)
    if (status == UST_FOX_SPECIAL_LW_LOOP || status == UST_FOX_SPECIAL_LW_HIT || status == UST_FOX_SPECIAL_LW_END) {
        *keep_flags |= 0xC000u;
        *keep_ints |= 0x80u;
    }
    ult_tmpl_keep(status, keep_ints);
}

bool ult_special_cliff_stop(World *w, const Entity *e)
{
    // the blaster's and the reflector's main put the ground correction to GROUND_CLIFF_STOP(_ATTACK),
    // the reflector's hit to GROUND (it runs off)
    if (!is_fox(w, e)) return false;   // (the other fighters' specials set their own correction: Captain's Falcon Kick runs off the edge)
    s32 s = ult_cext(e)->status;
    return s == UST_SPECIAL_N || s == UST_SPECIAL_LW || s == UST_FOX_SPECIAL_LW_LOOP || s == UST_FOX_SPECIAL_LW_END;
}

static bool reflector_status(s32 s)
{
    return s == UST_SPECIAL_LW || s == UST_FOX_SPECIAL_LW_LOOP || s == UST_FOX_SPECIAL_LW_HIT || s == UST_FOX_SPECIAL_LW_END;
}

// The motion list's intangible frames (its extra block's xlu_start..xlu_end, 1-based: special_lw_start
// 2-4): the whole body intangible while the motion is in them (claim ult.fox.reflector-xlu).
static void motion_xlu(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    const UltMotionDef *m = ult_motion_def(w, e, x->motion);
    if (!m || !m->xlu_start) return;
    f32 f = x->frame + 1.0F;
    e->hit.body.state = f >= (f32)m->xlu_start && f <= (f32)m->xlu_end ? SM_HURT_INTANGIBLE : SM_HURT_NORMAL;
}

// The reflector turned a weapon (main's reflector handling, claim ult.fox.reflector-hit): the status
// restarts as SPECIAL_LW_HIT in the same frame (the probe's record of the reflect shows it at frame 0).
void ult_special_reflected(World *w, Entity *f, Entity *weapon)
{
    (void)weapon;
    // Joker's Makarakarn (SPECIAL_LW with Arsene out) turns a projectile back: SPECIAL_LW2_REFLECTOR (494) in the reflecting tick (sp_jack_arsene_makarakarn 848; claim ult.jack.guard-reflect)
    if (ult_jack_guard(w, f) && ult_ext(f)->status == 0x1DF) {
        ult_change_status(w, f, 494);
        return;
    }
    if (!is_fox(w, f)) return;
    UltExt *x = ult_ext(f);
    if (x->status == UST_FOX_SPECIAL_LW_LOOP || x->status == UST_FOX_SPECIAL_LW_HIT) ult_change_status(w, f, UST_FOX_SPECIAL_LW_HIT);
}

// --- dispatch ------------------------------------------------------------------------------------------------

bool ult_special_enter(World *w, Entity *e, s32 status)
{
    if (ult_pickel_enter(w, e, status)) return true;
    if (ult_ext(e)->next_interrupt && ult_ext(e)->next_status >= 0 && ult_lua_has(w, e, status)) return true;   // (the interpreted pre interrupted with another status, Bayonetta's SPECIAL_S in the air -> SPECIAL_AIR_S_U: the status that was replaced must not run its init and main; wave 15e)
    // Palutena's Explosive Flame in the air turns to the stick (sp_palutena_air 547: stick away from Fox, lr -1 -> +1 in the first tick; claim ult.palutena.flame-turn; Wii Fit's Header in the air does the same, sp_wiifit_air 547: claim ult.wiifit.header-turn)
    if (status == UST_SPECIAL_S && e->situation != SM_GROUND && (!strcmp(ult_char(w, e)->base.name, "palutena") || !strcmp(ult_char(w, e)->base.name, "wiifit") || !strcmp(ult_char(w, e)->base.name, "pacman")) && sm_absf(ult_ext(e)->pad.stick[0]) > 0.3F)
        e->posture.facing = ult_ext(e)->pad.stick[0] > 0.0F ? 1 : -1;
    if (ult_lua_has(w, e, status) && ult_lua_enter(w, e, status)) return true;   // ULT_LUA: his own status code
    if (ult_ext(e)->next_interrupt && ult_ext(e)->next_status >= 0) return true;   // (the pre ran and interrupted with another status, Min Min's neutral special: it is entered next, ult_game.c collide; the approximate special must not request its own)
    if (is_fox(w, e) && ult_shf_enter(w, e, &kShfFox, &kFoxDef, status)) return true;
    return ult_tmpl_enter(w, e, status);
}

bool ult_special_exec(World *w, Entity *e)
{
    if (ult_pickel_exec(w, e)) return true;   // Steve's (ult_ft_pickel.c), and a cart's catch on anyone
    ult_mewtwo_confusion_tick(w, e);   // (the lifted fighter rises: ult_catch_special.c)
    if (ult_thunder_main(w, e)) return true;   // (Pikachu's / Pichu's Thunder reaching its caster: ult_ft_pikachu.c)
    if (ult_master_axe_main(w, e)) return true;   // (Byleth's Aymr meeting the floor: ult_ft_master.c)
    if (ult_lua_has(w, e, ult_cext(e)->status) && ult_lua_exec(w, e)) return true;
    if (is_fox(w, e) && ult_shf_exec(w, e, &kShfFox, &kFoxDef)) return true;
    return ult_tmpl_exec(w, e);
}

bool ult_special_main(World *w, Entity *e)
{
    if (ult_pickel_main(w, e)) return true;
    if (is_fox(w, e) || ult_lua_has(w, e, ult_cext(e)->status)) {
        ult_article_native_status(w, e);
        if (reflector_status(ult_cext(e)->status) && (is_fox(w, e) || ult_reflector_fighter(w, e))) motion_xlu(w, e);   // (the counters (Marth, Lucina, Roy, Ike ...) share the status id: their xlu window is the specials' (ult_special_xlu), claim ult.hit.counter-xlu)
        if (ult_lua_has(w, e, ult_cext(e)->status) && ult_lua_main(w, e)) return true;
        if (is_fox(w, e) && ult_shf_main(w, e, &kShfFox, &kFoxDef)) return true;
    }
    return ult_tmpl_main(w, e);
}

void ult_special_exit(World *w, Entity *e, s32 status, s32 next)
{
    ult_pickel_exit(w, e, status, next);
    ult_tmpl_exit(w, e, status, next);
    // Pit's and Dark Pit's Guardian Orbitars: the hold's script turns the reflector on and no script turns it off; it goes with the move (the hold's exit into anything but the end, the end's exit;
    // sp_pit_reflect 517: the laser at 500 hits Pit idle; claim ult.pit.orbitar-reflector)
    if (ult_flier(w, e)) {
        bool hk, ek;
        u32 hold = ult_lua_cval("FIGHTER_PIT_STATUS_KIND_SPECIAL_LW_HOLD", &hk), end = ult_lua_cval("FIGHTER_PIT_STATUS_KIND_SPECIAL_LW_END", &ek);
        if (hk && ek && (((u32)status == hold && (u32)next != end) || (u32)status == end)) e->hit.reflect.mode = 0;
    }
    if (!is_fox(w, e) && !ult_lua_has(w, e, status)) return;
    // the reflector goes with the status (ReflectorModule's shields off on a status change; LOOP / HIT's
    // init turns it back on)
    if (reflector_status(status)) e->hit.reflect.mode = 0;
    if (status == UST_SPECIAL_LW || status == UST_SPECIAL_N) e->hit.shield.counter = 0;   // (a counter's own shield goes with the status: ult.counter.hit)
    if (ult_lua_has(w, e, status)) ult_lua_exit(w, e, status, next);
    else if (is_fox(w, e)) ult_shf_exit(w, e, &kShfFox, &kFoxDef, status);
}
