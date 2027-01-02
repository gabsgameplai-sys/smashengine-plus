// ult_game.c — the Ultimate game module: controller, motion (animation and root motion), the
// per-frame phases, spawning and trace export. See ult_game.h for the frame order.
#include "ult_game.h"
#include "ult_tune.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm_param.h"
#include "sm_player.h"
#include "sm_sim.h"
#include "ult_acmd.h"
#include "ult_article.h"
#include "ult_hash.h"
#include "ult_stage.h"
#include "ult_edge_owa.h"
#include "ult_krool_crown.h"
#include "ult_krool_waist.h"
#include "ult_env.h"
#include "ult_hit.h"
#include "ult_sound.h"
#include "ult_sound_native.h"
#include "ult_lua.h"
#include "ult_lua_int.h"
#include "ult_motion.h"
#include "ult_status.h"
#include "ult_work.h"
#include "ult_ft_pikmin_art.h"
#include "ult_ft_pikmin_art_chain.h"
#include "sm_devenv.h"

u32 ult_fighter_kind(World *w, Entity *e);   // ult_lua.c: the fighter's FIGHTER_KIND_*

// --- controller -------------------------------------------------------------------------------------------
// InputRaw.stick_x/y carry the controller's axis as the game's pad mapping hands it over: a signed
// byte, 120 at full tilt (main+0x1751C04 scales the host axis by 127 after a curve the probe can't
// see; the traced sticks are k/120: 0.4 -> 45, 0.6 -> 73, 1 -> 120).

// ref: main+0x3F7240 (the pad's parse): v = i8 / stick_clamp_max (120), each axis clamped to ±1 and
// zero within stick_neutral (claim ult.input.stick).
// A CPU port's stick is the float the probe writes into its control block (the script's value, not a
// byte): raw / 120 rounds to it where raw * (1/120) can be an ulp off (0.4).
f32 ult_pad_stick_value_cpu(s16 raw)
{
    f32 v = (f32)raw / 120.0F;
    if (v > 1.0F) v = 1.0F;
    if (v < -1.0F) v = -1.0F;
    // (no neutral zone: the control block holds the script's float and the trace shows it, 0.1 and 0.2 in down_ramp_up 560 / 561, where the get-up by the stick fires at exactly stand_stick_y
    // 0.2; claim ult.input.cpu-stick-float)
    return v;
}

f32 ult_pad_stick_value(s16 raw)
{
    f32 v = (f32)raw * (1.0F / 120.0F);
    if (v > 1.0F) v = 1.0F;
    if (v < -1.0F) v = -1.0F;
    // (within stick_neutral, 0.2F: byte 24 is 24 * (1/120) = 0.20000002, an ulp over it, and passes: the Switch trace ult_stick_sweep_mario shows -0.20000002 and a walk for it;
    // sp_samus_missile_n's script value -0.2 is byte 17 on the game's curve and reads 0; claim ult.input.stick-curve)
    if (sm_absf(v) <= 0.2F) v = 0.0F;
    return v;
}

// Command bits as ControlModule::get_button reports them (probe `buttons`): 0x1 attack, 0x2
// special, 0x4 jump, 0x8 guard, 0x10 catch; 0x8000 is on from GO for a human player (the probe
// notes it, unidentified).
// A human player's A also sets 0x200 and its grab button (Z) reads as guard + catch (0x18); a CPU
// port's control block gives the plain bits (the probe's traces, claim ult.input.buttons).
u32 ult_pad_buttons(const InputRaw *raw, bool z_prev, bool enabled, bool cpu)
{
    if (!enabled) return 0;
    u32 b = cpu ? 0 : 0x8000, in = raw->buttons;
    if (in & SM_BTN_A) b |= cpu ? 0x1 : 0x201;
    // a human player's special also sets 0x800 and 0x20000 (the probe: 0x28802 while held)
    if (in & SM_BTN_B) b |= cpu ? 0x2 : 0x20802;
    if (in & (SM_BTN_X | SM_BTN_Y)) b |= 0x4;
    // both jump buttons held: a human player's word shows 0x40 (the probe: 0x8044 while X and Y are down, jump_mini_xy_mario 460), the short hop's pair (claim ult.jump.mini-button)
    if (!cpu && (in & SM_BTN_X) && (in & SM_BTN_Y)) b |= 0x40;
    if (in & (SM_BTN_L | SM_BTN_R)) b |= 0x8;
    // Z, the grab: guard and catch while held, with attack on the frame it is pressed (the probe:
    // 0x8219 then 0x8018)
    if (in & SM_BTN_Z) b |= cpu ? 0x10 : z_prev ? 0x18 : 0x219;
    // the D-pad, the taunts (claim ult.input.appeal-bits, traced): up 0x400, down 0x1000, left 0x2800, right 0x4800 (the word's bits 10 .. 14 are APPEAL_HI, APPEAL_S (either side),
    // APPEAL_LW, APPEAL_S_L, APPEAL_S_R: sp_wario_appeal 390, appeal_s_mario 300 / 440, appeal_lw_mario 300; lua_const.rs's 5 .. 8 are not the word's bits)
    // (a CPU port's control block gets no D-pad: the probe's port-1 presses read 0 and Luigi never taunts, input_buffer_sweep_mario_luigi 2036 ..; claim ult.lua.appeal-cat2)
    if (cpu) return b;
    if (in & SM_BTN_DU) b |= 0x400;
    if (in & SM_BTN_DD) b |= 0x1000;
    if (in & SM_BTN_DL) b |= 0x2800;
    if (in & SM_BTN_DR) b |= 0x4800;
    return b;
}

static inline void inc254(u8 *c)
{
    if (*c < 254) (*c)++;
}

// --- the player's controls options (research/ui/controls_plan.md §4.5; SmInputOpts, every field 0 the game's own, as the traces check) ---------------
// A fighter's options: its port's (a partner, Nana, shares its leader's); anything else reads the defaults.
static const SmInputOpts *fighter_opts(const World *w, const Entity *e)
{
    static const SmInputOpts kDefaults;
    return e && e->kind == SM_KIND_FIGHTER && e->game == SM_GAME_ULTIMATE ? sm_entity_input_opts(w, e) : &kDefaults;
}

// Tap jump (default on). exec_command makes CAT1 JUMP from the stick only while the setting allows it, and the status code asks
// ControlModule::is_enable_flick_jump before its own stick jumps (the air jump, the item-shoot jumps ...); the ledge's flick up does not ask
// (sub_cliff_common_input): claim ult.input.tap-jump-option.
bool ult_tap_jump_on(const World *w, const Entity *e) { return sm_inopts_flag(fighter_opts(w, e), SM_INF_TAP_JUMP, true); }

// A + B smash (default on: the recorded game makes the chord a smash, claim ult.input.smash-chord); off, A and B are two presses.
bool ult_ab_smash_on(const World *w, const Entity *e) { return sm_inopts_flag(fighter_opts(w, e), SM_INF_AB_SMASH, true); }

// Stick sensitivity: the smash commands' flick windows. exec_command and the FighterControlModuleImpl::get_param_* reads pick the
// common.prc entry by the controller's sensitivity: 2 the _easy one, 0 the _hard one, otherwise the plain one (main+0x6BAD84,
// +0x6BB544, +0x6BB968; get_param_dash_s4_frame / attack_hi4_flick_y / attack_lw4_flick_y): the forward smash's window is
// dash_s4_frame (6; easy 7, hard 5), the up smash's attack_hi4_flick_y (4; 5, 3), the down smash's attack_lw4_flick_y (4; 5, 3).
// High is the easy set, low the hard one, medium (and the default) the plain one (claim ult.input.stick-sensitivity).
f32 ult_smash_flick(const World *w, const Entity *e, UltSmashFlick which)
{
    static const char *const nm[3][3] = {
        { "dash_s4_frame", "dash_s4_frame_easy", "dash_s4_frame_hard" },
        { "attack_hi4_flick_y", "attack_hi4_flick_y_easy", "attack_hi4_flick_y_hard" },
        { "attack_lw4_flick_y", "attack_lw4_flick_y_easy", "attack_lw4_flick_y_hard" },
    };
    const u8 sens = fighter_opts(w, e)->sens;
    return ult_cp(w, e, nm[which][sens == SM_SENS_HIGH ? 1 : sens == SM_SENS_LOW ? 2 : 0]);
}

// ref: main+0x3F9140 (the controller's per-frame update): the flick counters count frames since the
// stick crossed ±0.25 (a hard-coded threshold), 254 while inside it.
static void pad_flicks(UltPad *p)
{
    for (int ax = 0; ax < 2; ax++) {
        inc254(&p->flick_after[ax]);
        f32 v = p->stick[ax], pv = p->prev[ax];
        if (v >= 0.25F || v <= -0.25F) {
            bool pos = v >= 0.25F;
            bool held = pos ? pv >= 0.25F : pv <= -0.25F;
            if (held) {
                inc254(&p->flick[ax]);
                inc254(&p->flick_nr[ax]);
            } else {
                p->flick[ax] = p->flick_nr[ax] = p->flick_after[ax] = 0;
                p->flick_dir[ax] = pos ? 1 : -1;
            }
            if (ax == 0) p->stick_lr = pos ? 1 : -1;
        } else {
            p->flick[ax] = 254;
            p->flick_dir[ax] = 0;
            p->flick_nr[ax] = 254;
        }
    }
}

// ref: main+0x6BAC10 (FighterControlModuleImpl::exec_command, vtable 0x4F85DE0 slot 0x388): the
// movement commands of category 1, each visible for precede + 1 frames from the frame it is set
// (8), the jump commands kept alive while the input is held (hold callbacks 0x6BE940/0x6BE950: at
// life 1 a held input stays at 2; on release life += precede_extension + 1 and the callback goes).
static void pad_commands(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    UltPad *p = &x->pad;
    f32 s = p->stick[0] * (f32)e->posture.facing;
    // (a C-stick smash's tick moves nothing: no dash or turn from it)
    bool gate = !p->c_smash && ((f32)p->flick[0] < ult_cp(w, e, "dash_flick_x") || ult_sflag(x, ULT_SF_RUN_FALL));
    f32 dash = ult_cp(w, e, "dash_stick_x");
    u32 set = 0;
    if (gate && s <= -dash) set |= ULT_CMD_TURN_DASH;
    if (gate && s >= dash) set |= ULT_CMD_DASH;
    if (s <= ult_cp(w, e, "turn_stick_x") && !p->c_smash) set |= ULT_CMD_TURN;
    if (set & ULT_CMD_TURN) { if (ult_demon_shut_turn(w, e)) set &= ~ULT_CMD_TURN; }   // (Kazuya facing the opponent walks and dashes back instead, 54g; the TURN_DASH command is made as in the game and its term is shut in Wait and for WALK_BACK's first three frames: ult_ft_demon.c, 55l)
    if (p->trigger & 0x4) set |= ULT_CMD_JUMP_BUTTON;
    // the stick jump: once per flick, while the stick is up past jump_stick_y within jump_flick_y
    // frames of crossing (ctl+0x658)
    f32 jy = ult_cp(w, e, "jump_stick_y");
    if (p->stick[1] < jy) p->jump_flick = ult_cp(w, e, "jump_flick_y");
    else if (p->jump_flick > (f32)p->flick[1]) {
        if (!p->c_smash && ult_tap_jump_on(w, e)) set |= ULT_CMD_JUMP;   // (tap jump off: no stick jump; the flick is used up all the same)
        p->jump_flick = (f32)p->flick[1];
    }
    // attacks, catch, escape (ref: main+0x6BAC10 exec_command; the thresholds as in the attack
    // groups: attack_s3_stick_x / attack_hi3_stick_y / attack_lw3_stick_y for a neutral attack, the
    // smash's flick as attack_hi4's (claim ult.input.attack-commands))
    // The grab is the catch button's press, or the attack button pressed with the guard button down (shield + A): the word stays 0x8209 with no catch bit, yet the game
    // grabs out of a guard, out of GUARD_ON, from Wait / Walk with both pressed in one tick, out of a dash (CATCH_DASH), and in the air it is Samus' AIR_LASSO, not an
    // aerial or an air dodge (shield_a_cmd_mario / _samus; claim ult.input.shield-attack-catch). Unlike Z's press it keeps the attack commands: Mario's
    // attack in the air with the shield held is his aerial (shield_a_air_mario 372), and on the ground the groups take the catch before the attacks.
    const bool catch_press = (p->trigger & 0x10) || ((p->trigger & 0x1) && (p->button & 0x8));
    if ((p->trigger & 0x1) && !(p->trigger & 0x10)) {   // (Z shows the attack bit on its first frame but is the grab alone: spot dodge + Z grabs at the escape frame, never a jab at the attack frame; claim ult.input.dodge-cancel)
        f32 ax = sm_absf(p->stick[0]);
        // CAT3 ITEM_LIGHT_THROW_FB4 reads get_flick_no_reset_x (exec_command main+0x6BCD24: ControlModule vtable +0x1B8, the slot the
        // lua_bind get_flick_no_reset_x calls), so a roll's reset_flick_x keeps the glide toss a smash throw (item_glide_link 403;
        // claim ult.item.throw-flick-no-reset). The window: item.prc's item_throw_4_flick (6), taken for the global the code reads.
        p->item_s4 = (ax >= 0.85F || p->c_smash) && (f32)p->flick_nr[0] < ult_cp(w, e, "item_throw_4_flick");
        if ((ax >= 0.85F || p->c_smash) && (f32)p->flick[0] < ult_smash_flick(w, e, ULT_FLICK_S4)) set |= ULT_CMD_ATTACK_S4;   // (the forward smash needs 0.85 (dash_stick_x), the up / down ones attack_hi4_stick_y's 0.72: mv_smashx_mario, mv_smashy_mario; claim ult.input.smash-x. Its flick window is dash_s4_frame's, not the up smash's: claim ult.input.stick-sensitivity)
        else if (ax < ult_cp(w, e, "attack_s3_stick_x") && p->stick[1] < ult_cp(w, e, "attack_hi3_stick_y") &&
                 p->stick[1] > ult_cp(w, e, "attack_lw3_stick_y"))
            set |= ULT_CMD_ATTACK_N;
    }
    if (catch_press) set |= ULT_CMD_CATCH;
    if (p->trigger & 0x2000) set |= ULT_CMD_APPEAL_S_L;   // (the D-pad: ult_pad_buttons, left 0x2000, right 0x4000, up 0x400, down 0x1000; claim ult.lua.appeal-cat2)
    if (p->trigger & 0x4000) set |= ULT_CMD_APPEAL_S_R;
    if (p->trigger & 0x400) set |= ULT_CMD_APPEAL_HI;
    if (p->trigger & 0x1000) set |= ULT_CMD_APPEAL_LW;
    if (p->trigger & 0x8) set |= ULT_CMD_AIR_ESCAPE;   // (the guard press: CAT1 AIR_ESCAPE in any situation, a status change's buffer clear drops it; claim ult.input.air-escape-buffer)
    if ((p->button & 0x8) && p->stick[1] <= ult_cp(w, e, "escape_stick_y") && (f32)p->flick[1] < ult_cp(w, e, "escape_flick_y"))
        set |= ULT_CMD_ESCAPE;
    // The rest of the attack commands (frontend play, claim ult.input.more-attacks: common.prc's thresholds
    // in exec_command's pattern; no trace presses the attack button with the stick tilted, or flicked up
    // or down, and none flicks it sideways in a guard). Set apart from the traced ones above, which stay
    // as they were.
    if ((p->trigger & 0x1) && !(p->trigger & 0x10)) {   // (Z shows the attack bit on its first frame but is the grab alone: spot dodge + Z grabs at the escape frame, never a jab at the attack frame; claim ult.input.dodge-cancel)
        f32 ax = sm_absf(p->stick[0]), sy = p->stick[1];
        set |= ULT_CMD_ATTACK_AIR;
        if (!(set & (ULT_CMD_ATTACK_S4 | ULT_CMD_ATTACK_N))) {
            if (sy >= ult_cp(w, e, "attack_hi4_stick_y") && (f32)p->flick[1] < ult_smash_flick(w, e, ULT_FLICK_HI4)) set |= ULT_CMD_ATTACK_HI4;
            else if (sy <= ult_cp(w, e, "attack_lw4_stick_y") && (f32)p->flick[1] < ult_smash_flick(w, e, ULT_FLICK_LW4))
                set |= ULT_CMD_ATTACK_LW4;
            else if (sm_absf(sy) > ax) set |= sy > 0.0F ? ULT_CMD_ATTACK_HI3 : ULT_CMD_ATTACK_LW3;
            else set |= ULT_CMD_ATTACK_S3;
        }
    }
    // a C-stick aerial is no smash command: Robin's aerials turn CAT1's smash bits into the Levin Sword (IW_FLAG_AIR_SMASH), and the game's C-stick down air is the tome's
    // (sp_reflet_nrm_dair 467: the 7.2 box). Claim ult.input.cstick-air-no-smash
    if (p->c_smash && e->situation == SM_AIR) set &= ~(u32)(ULT_CMD_ATTACK_S4 | ULT_CMD_ATTACK_HI4 | ULT_CMD_ATTACK_LW4);
    if ((p->button & 0x8) && sm_absf(p->stick[0]) >= ult_cp(w, e, "escape_fb_stick_x") &&
        (f32)p->flick[0] < ult_cp(w, e, "escape_fb_flick_x"))
        set |= s >= 0.0F ? ULT_CMD_ESCAPE_F : ULT_CMD_ESCAPE_B;
    // the stick escapes of CAT2 (a charged special's cancel by a flicked stick, Mewtwo's Shadow Ball: sp_mewtwo_ground 481): the same tests with the guard button up
    if (!(p->button & 0x8)) {
        if (sm_absf(p->stick[0]) >= ult_cp(w, e, "escape_fb_stick_x") && (f32)p->flick[0] < ult_cp(w, e, "escape_fb_flick_x"))
            set |= s >= 0.0F ? ULT_CMD_SESC_F : ULT_CMD_SESC_B;
    }
    // the specials (ref: main+0x6BB448.. in exec_command: the special button's trigger; |x| >=
    // special_stick_x -> SPECIAL_S, y >= special_stick_y -> SPECIAL_HI, y <= -special_stick_y ->
    // SPECIAL_LW, |x| and |y| under them -> SPECIAL_N; claim ult.input.special-commands)
    // A and B together are a smash attack (claim ult.input.smash-chord, 42a): the special button pressed with the attack button down and pressed this tick or the one before (and not used yet)
    // makes the smash the stick picks, up, down or forward (even with the stick neutral), and no special; the attack button pressed after the special does not (special first)
    const u32 a_cmds = ULT_CMD_ATTACK_N | ULT_CMD_ATTACK_S4 | ULT_CMD_ATTACK_S3 | ULT_CMD_ATTACK_HI3 | ULT_CMD_ATTACK_LW3 | ULT_CMD_ATTACK_HI4 | ULT_CMD_ATTACK_LW4;
    bool chord = p->_pad0[1] != 0;   // (decided with the buttons in controller_update: the special button's bit is replaced by the smash bits there)
    if (chord) {
        f32 sy = p->stick[1];
        set &= ~(ULT_CMD_ATTACK_N | ULT_CMD_ATTACK_S3 | ULT_CMD_ATTACK_HI3 | ULT_CMD_ATTACK_LW3);
        if (sy >= ult_cp(w, e, "attack_hi4_stick_y")) set |= ULT_CMD_ATTACK_HI4;
        else if (sy <= ult_cp(w, e, "attack_lw4_stick_y")) set |= ULT_CMD_ATTACK_LW4;
        else set |= ULT_CMD_ATTACK_S4;
        set |= ULT_CMD_ATTACK_AIR;
    } else if (p->trigger & 0x2) {
        f32 ax = sm_absf(p->stick[0]), sy = p->stick[1];
        f32 kx = ult_cp(w, e, "special_stick_x"), ky = ult_cp(w, e, "special_stick_y");
        if (ax >= kx) {
            set |= ULT_CMD_SPECIAL_S;
            if ((f32)p->flick[0] < ult_cp(w, e, "special_smash_flick_x")) p->smash_s_life = (u8)(ult_cp(w, e, "precede") + 1.0F);   // (claim ult.input.special-smash)
        }
        if (sy >= ky) set |= ULT_CMD_SPECIAL_HI;
        if (-sy >= ky) {
            // (Min Min's arm swap, claim ult.tantan.arm-swap: the swap is the press inside a cone about straight down; a stick 26 degrees off it (-0.49, -1) is the neutral arm, claim ult.w52e.special-stick,
            // sp_tantan_w52e_cal_d50 / _walk65 against _walk40; the cone's edge lies between 0.375 and 0.49 of the stick's y, the tangent of 22.5 degrees stands for it)
            if (!strcmp(ult_char(w, e)->base.name, "tantan") && ax > 0.41421356F * -sy) set |= ULT_CMD_SPECIAL_N;
            else set |= ULT_CMD_SPECIAL_LW, ult_tantan_special_lw(w, e);
        }
        if (ax < kx && sm_absf(sy) < ky && !(!strcmp(ult_char(w, e)->base.name, "duckhunt") && ult_article_exists(w, e, 2 /* FIGHTER_DUCKHUNT_GENERATE_ARTICLE_CAN */))) set |= ULT_CMD_SPECIAL_N;   // (Duck Hunt's second press shoots the can instead: the special is not entered while his can exists; claim ult.duckhunt.can-shot)
        // (while his clay exists a neutral or side special press shoots it and neither special is entered: a plain press stays in WAIT, a side press walks; the down special
        // is still entered and shoots nothing, sp_duckhunt_art 620; claim ult.duckhunt.clay-shot)
        if (!strcmp(ult_char(w, e)->base.name, "duckhunt") && ult_article_exists(w, e, 1 /* FIGHTER_DUCKHUNT_GENERATE_ARTICLE_CLAY */)) set &= ~(ULT_CMD_SPECIAL_N | ULT_CMD_SPECIAL_S);
    }
    // The player's controls options (research/ui/controls_plan.md §4.5; every field 0 the game's own, as the traces check). Buffer frames N: a press counts for the N
    // ticks from its own, so the counter starts at N + 1 (the game's 10 is the 11 below). The movement commands' shorter life (8) is the game's and is kept, only shortened
    // to N + 1 when N is smaller (a long dash or turn command would make stray dashes); the specials' extra tick the scripts read (ult_pad_cmd_life) follows the counter.
    // The hold buffer off: no command is kept alive by its button (Smash 4's rule, sm4sh.input.no-held-buffer); what reads a button's state (the smash charge, the held
    // shield: ult.input.held-guard, the full hop's height) is not a command and is untouched.
    const SmInputOpts *io = sm_entity_input_opts(w, e);
    const s32 nbuf = sm_inopts_buffer(io, 0);
    const bool hold_on = sm_inopts_flag(io, SM_INF_HOLD_BUFFER, true);
    u8 life = nbuf ? (u8)(nbuf + 1) : (u8)(ult_cp(w, e, "precede") + 4.0F);   // (11, counted down in the tick it is made: a press is alive 10 ticks, ages 0 .. 9; the input buffer recordings of the dodges' cancels show a press alive 9 ticks later; claim ult.input.buffer-life)
    if (p->smash_s_life && !(p->trigger & 0x2) && !x->stopped) p->smash_s_life--;
    for (int i = 0; i < ULT_NCMD; i++) {
        if (!(set >> i & 1)) continue;
        p->cmd |= 1u << i;
        p->life[i] = (i <= 2 || i == 21 || i == 22) ? (u8)(ult_cp(w, e, "precede") + 1.0F + (((1u << i) == ULT_CMD_TURN_DASH && x->status == UST_TURN_DASH) ? 1.0F : 0.0F)) : life;   // (TURN_DASH / DASH / TURN and the CAT2 stick escapes keep the 8 the walk and turn traces fitted, sp_ken_away's CPU, a TURN_DASH made in the TurnDash status 9; the others 11: claim ult.input.buffer-life)
        if (nbuf && (i <= 2 || i == 21 || i == 22) && p->life[i] > nbuf + 1) p->life[i] = (u8)(nbuf + 1);   // (a shorter buffer cuts the movement commands too)
        // (the jump commands and, from the input buffer wiki claims of 42a, the attack, catch and special ones stay alive while their button is held: a roll, a jab or a landing that ends
        // with the button still down takes it at the cancel; claim ult.input.held-buffer. The rolls renew themselves, the movement commands are not held. The air dodge's too: the guard held
        // through an air attack's cancel dodges there, input_buffer_sweep2_mario_luigi 1896 / 2034; claim ult.input.air-escape-buffer)
        if (hold_on && (i == 3 || i == 4 || ((1u << i) & (a_cmds | ULT_CMD_CATCH | ULT_CMD_SPECIAL_N | ULT_CMD_SPECIAL_S | ULT_CMD_SPECIAL_HI | ULT_CMD_SPECIAL_LW | ULT_CMD_AIR_ESCAPE)))) p->hold |= 1u << i;
        else p->hold &= ~(1u << i);
    }
    for (int i = 0; i < ULT_NCMD; i++) {
        if (!(p->cmd >> i & 1) || !p->life[i]) continue;
        if (p->hold >> i & 1) {
            u32 bit = 1u << i;
            bool held = i == 3 ? (p->button & 0x4) != 0 : i == 4 ? p->stick[1] >= jy
                      : (bit & a_cmds) ? (p->button & 0x1) != 0 : (bit & ULT_CMD_CATCH) ? ((p->button & 0x10) != 0 || (p->button & 0x9) == 0x9) : bit == ULT_CMD_AIR_ESCAPE ? (p->button & 0x8) != 0 : (p->button & 0x2) != 0;
            if (held) {
                if (p->life[i] == 1) p->life[i] = 2;
            } else {
                // (a command the hold kept at its last tick gets precede_extension + 1 more on the release, the hold callback's: visible in the release's tick and the two after, the guard
                //  released 2 ticks before Luigi's cancel dodges, 3 before Mario's does not, input_buffer_sweep2_mario_luigi 2034 / 1896; a press released before its life ran down keeps it
                //  as it was: a jump tapped for one tick or two is alive the same 10 ticks, batch 3. The air dodge's only: given to the attack press, Little Mac's CPU jab chain in
                //  sp_littlemac_ko3 ends 5 ticks late; claim ult.input.held-release)
                if (p->life[i] == 1 && bit == ULT_CMD_AIR_ESCAPE) p->life[i] = (u8)(p->life[i] + ult_cp(w, e, "precede_extension") + 1.0F);
                p->hold &= ~(1u << i);
            }
        }
        // (a hit stop pauses the buffer: Mario's jab pressed in the first jab's hitlag chains at once when the window opens, 9 ticks later; claim ult.input.buffer-stop)
        if (--p->life[i] == 0) p->cmd &= ~(1u << i);
    }
    p->_pad0b = (p->cmd & ULT_CMD_ATTACK_S4) != 0;   // (the tick's CAT1 smash flag as the game's global G.CMD_CAT1 holds it from the frame's start, though an air-attack check clears the command; Min Min's pre: claim ult.tantan.long-air)
}

// The command life the statuses read (get_command_life, the stick jump's life): the counter above holds the buffer's real length (11); the game's scripts were fitted against a life of 8
// (the special commands 9) counting down from it, so they read the counter less 3 (specials 2), at least 1 while the command is alive (claim ult.input.buffer-life).
u8 ult_pad_cmd_life(const UltPad *p, int i)
{
    int sub = (i <= 2 || i == 21 || i == 22) ? 0 : (i >= 17 && i <= 20) ? 2 : 3;
    return (u8)(p->life[i] > sub ? p->life[i] - sub : (p->life[i] ? 1 : 0));
}

// The jump squat's status code (common status_JumpSquat, interpreted) reserves a short hop for an attack pressed with the jump or during the squat: it raises
// JUMP_FLAG_RESERVE_ATTACK_BUTTON_ON (0x21000015, the aerial at the take-off) and RESERVE_JUMP_MINI (0x21000003) together, whatever the jump button does (claims
// ult.input.shorthop-macro-flags, ult.input.jumpsquat-keeps-attack). With the macro off the attack still comes out at the take-off, with its direction from the stick then (ult.input.squat-aerial-dir),
// but the short hop is the jump's own test (jump_squat_exec in ult_status.c: a button jump let go, a stick jump under jump_neutral_y), as in Smash 4 and Brawl. The
// write is refused while that test says full hop; the status code's own release check reserves it later if the button is let go within the squat.
bool ult_jump_mini_allowed(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (x->status != UST_JUMP_SQUAT || sm_inopts_flag(sm_entity_input_opts(w, e), SM_INF_SHORTHOP_MACRO, true)) return true;
    return ult_sflag(x, ULT_SF_0C) ? (!(x->pad.button & 0x4) || x->pad.jump_mini) : x->pad.stick[1] < ult_cp(w, e, "jump_neutral_y");
}

// ControlModule::clear_command (change_status with its clear-buffer argument).
void ult_pad_clear_commands(Entity *e)
{
    UltExt *x = ult_ext(e);
    UltPad *p = &x->pad;
    // the attack press survives the jump squat (A pressed with or before the jump button, or while a roll's cancel takes the jump: the aerial comes out of the take-off; claim ult.input.jumpsquat-keeps-attack, 42a)
    bool keep = x->next_status == UST_JUMP_SQUAT && (p->cmd & ULT_CMD_ATTACK_AIR);
    u8 life = p->life[14];
    u32 hold = p->hold & ULT_CMD_ATTACK_AIR;
    p->cmd = keep ? ULT_CMD_ATTACK_AIR : 0;
    memset(p->life, 0, sizeof p->life);
    p->hold = 0;
    if (keep) p->life[14] = life, p->hold = hold;
}

// The player's C-stick mode (SmInputOpts.cstick): the game's own (0) is smash. Ultimate's list is smash, tilt (its "Tilt
// Attack"; attack is the same), special, jump, shield and grab; off (no action) is kept as well. The C-buttons are SSB64's and
// read as smash here.
static u8 cstick_mode(const SmInputOpts *o)
{
    u8 m = o->cstick;
    return m == SM_CSTICK_DEFAULT || m == SM_CSTICK_CBUTTONS || m >= SM_CSTICK_COUNT ? (u8)SM_CSTICK_SMASH : m;
}

// The C-stick as a button (a mode other than smash): held while the stick is out, through the pad's own mapping
// (ult_pad_buttons). A tilt or special press also points the stick the C-stick's way on its first tick, along its larger axis:
// a special at the smash's reach (100 / 120), a tilt at ULT_CSTICK_TILT_REACH; either without a fresh flick (the previous
// reading is made the same), so it makes no smash, dash or stick jump. How the game itself words these modes is not recorded
// (only its default, smash: ult.input.cstick-hold); the behaviour is that of the button with the stick pointed.
static void cstick_button(UltPad *p, u8 mode, f32 cx, f32 cy, bool first)
{
    InputRaw c = { 0 };
    c.buttons = sm_cstick_button(mode);
    p->button |= ult_pad_buttons(&c, (p->button_prev & 0x10) != 0, true, false);
    if (!first || !(c.buttons & (SM_BTN_A | SM_BTN_B))) return;
    f32 reach = (c.buttons & SM_BTN_B) ? 100.0F / 120.0F : ULT_CSTICK_TILT_REACH;
    bool side = sm_absf(cx) >= sm_absf(cy);
    p->stick[0] = side ? (cx > 0.0F ? reach : -reach) : 0.0F;
    p->stick[1] = side ? 0.0F : (cy > 0.0F ? reach : -reach);
    p->prev[0] = p->stick[0];
    p->prev[1] = p->stick[1];
}

static void controller_update(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    UltPad *p = &x->pad;
    p->prev[0] = p->stick[0];
    p->prev[1] = p->stick[1];
    p->button_prev = p->button;
    bool en = x->input_enabled != 0;
    bool rebirth_mask = false;
    if (e->fighter.role == SM_BODY_PARTNER) {   // Nana's control is off while the pair is out and on the revival platform's first record; on the platform her pad shows no buttons (claim ult.nana.pad-standby)
        Entity *lead = player_active(w, e->fighter.port);
        bool lead_out = lead && lead != e && ult_ext(lead)->status == UST_STANDBY;
        if (x->status == UST_STANDBY || lead_out || (x->status == UST_REBIRTH && x->status_frame == 0)) en = false;
        rebirth_mask = x->status == UST_REBIRTH;
    }
    // a CPU's control block isn't rewritten while it waits to revive (the probe: through Standby the
    // stick it had stays)
    if (x->cpu && x->status == UST_STANDBY) return;
    f32 (*sv)(s16) = x->cpu || x->nana_ai ? ult_pad_stick_value_cpu : ult_pad_stick_value;   // (Nana's far AI writes the float: 0.75, not 90 * (1 / 120); claim ult.nana.far-ai)
    p->stick[0] = en ? sv(e->input.raw.stick_x) : 0.0F;
    p->stick[1] = en ? sv(e->input.raw.stick_y) : 0.0F;
    // the instance floats 0x5C / 0x5D are the stick (x, y) in the pad's frame, current every tick: Fox's Fire Fox takes its aim from them when the rush starts (the stick moved
    // 26 ticks into the start decides, sp_fox_firefox_chg; the vector is absolute, the rush turns to its x sign, sp_fox_firefox_back; claim ult.fox.firefox-aim, 40c)
    x->wf[0x5C] = p->stick[0];
    x->wf[0x5D] = p->stick[1];
    p->button = ult_pad_buttons(&e->input.raw, (p->button_prev & 0x10) != 0, en, x->cpu != 0);
    // A and B together are a smash attack (claim ult.input.smash-chord, 42a): the special button pressed while the attack button is down and was pressed this tick or the tick before
    // (and its command is not used yet) shows the smash bits 0x120 in place of the special bit 0x2, which stays out while the special button is held
    // (the player's A + B smash off: no chord, the two presses are an attack and a special; claim ult.input.ab-smash-option)
    p->_pad0[1] = 0;
    if (ult_ab_smash_on(w, e) && (p->button & 0x2) && !(p->button_prev & 0x2) && (p->button & 0x1) && !(p->button & 0x10) &&
        (!(p->button_prev & 0x1) || (p->trig_age[0] == 0 && (p->cmd & (ULT_CMD_ATTACK_N | ULT_CMD_ATTACK_S4 | ULT_CMD_ATTACK_S3 | ULT_CMD_ATTACK_HI3 | ULT_CMD_ATTACK_LW3 | ULT_CMD_ATTACK_HI4 | ULT_CMD_ATTACK_LW4))))) {
        p->_pad0[0] = p->_pad0[1] = 1;
        p->button = (p->button & ~0x2u) | 0x120u;
    } else if (p->_pad0[0]) {
        if (p->button & 0x2) p->button &= ~0x2u;
        else p->_pad0[0] = 0;
    }
    if (e->fighter.role == SM_BODY_PARTNER) {   // a partner's pad is the delayed one its step used (the record shows it as a CPU's is: claim ult.nana.pad)
        x->trace_stick[0] = p->stick[0];
        x->trace_stick[1] = p->stick[1];
        x->trace_buttons = rebirth_mask ? p->button & 0x8000u : p->button | (x->nana_z_shown ? 0x8u : 0u);
    }
    // The C-stick as the smash stick (the GC pad's default; claim ult.input.gc-pad): the tick it leaves
    // its neutral zone, the stick reads full tilt along its larger axis with the attack button, a fresh
    // flick, so the ground groups see a smash (forward, up or down) and the air one an aerial; it makes
    // no stick jump. (No trace script moves the C-stick.)
    f32 cx = en ? ult_pad_stick_value(e->input.raw.cstick_x) : 0.0F;
    f32 cy = en ? ult_pad_stick_value(e->input.raw.cstick_y) : 0.0F;
    // (mv_cstick_mario, Switch: the C-stick's smash starts between the pad bytes 59 (0.5, nothing) and 73 (0.6, smash); the stick then reads 100 / 120 = 0.8333334 along the C-stick's larger axis
    //  and the buttons 0x80A1 (0x8000, 0x80, 0x20 and the attack bit), at every value up to full tilt; claim ult.input.cstick-threshold)
    bool c_out = sm_absf(cx) >= 0.55F || sm_absf(cy) >= 0.55F;
    p->c_smash = 0;
    // The player's C-stick mode and smash hold (SmInputOpts, research/ui/controls_plan.md §4.5; a CPU plays the game's own).
    // Smash, the game's, is the code below; with no hold the attack bits show on its first tick only, as in the earlier games.
    // Any other mode makes the C-stick a button (cstick_button) and leaves the smash stick neutral.
    const SmInputOpts *cio = sm_entity_input_opts(w, e);
    u8 cmode = x->cpu ? (u8)SM_CSTICK_SMASH : cstick_mode(cio);
    bool chold = x->cpu || sm_inopts_flag(cio, SM_INF_CSTICK_HOLD, ULT_CSTICK_HOLD_DEFAULT);
    bool c_button = false;
    if (cmode != SM_CSTICK_SMASH) {
        if (c_out && en && cmode != SM_CSTICK_OFF) cstick_button(p, cmode, cx, cy, !(x->cstick_out & ULT_CSTICK_BUTTON_OUT));
        c_button = c_out;
        c_out = false;
    } else if (c_out && !(x->cstick_out & 1)) {
        bool side = sm_absf(cx) >= sm_absf(cy);
        p->stick[0] = side ? (cx > 0.0F ? 100.0F / 120.0F : -100.0F / 120.0F) : 0.0F;
        p->stick[1] = side ? 0.0F : (cy > 0.0F ? 100.0F / 120.0F : -100.0F / 120.0F);
        p->button |= x->cpu ? 0x1u : 0xA1u;
        p->prev[0] = p->prev[1] = 0.0F;   // a fresh flick, whatever the main stick held
        p->c_smash = 1;
    } else if (c_out && chold) {
        // the buttons keep the attack bits for as long as the C-stick stays out: a smash started by it charges until the stick goes back (or the attack button, held as
        // well, is let go), past the charge's max as with the button (mv_cstick_hold_mario 346 .. 380, 466 .. 600; claim ult.input.cstick-hold)
        p->button |= x->cpu ? 0x1u : 0xA1u;
    }
    // In the air the C-stick's stick reading steers the drift for the 4 ticks it shows (sp_chrom_nrm_air 457: the air control takes one more step of the C-stick's 0.8333 than the fresh tick's alone;
    // claim ult.input.cstick-air-drift). UltExt.cstick_out: bit 0 the C-stick is out, bits 1 .. 3 the shown ticks counted since it went out (air only)
    {
        u8 age = (u8)(x->cstick_out >> 1);
        if (e->situation == SM_AIR && !x->cpu && en) {
            if (p->c_smash) age = 1;
            else if (age > 0 && age < 4) {
                age++;
                if (c_out) {
                    bool side = sm_absf(cx) >= sm_absf(cy);
                    p->stick[0] = side ? (cx > 0.0F ? 100.0F / 120.0F : -100.0F / 120.0F) : 0.0F;
                    p->stick[1] = side ? 0.0F : (cy > 0.0F ? 100.0F / 120.0F : -100.0F / 120.0F);
                }
            } else age = 0;
        } else age = 0;
        x->cstick_out = (u8)((c_button ? ULT_CSTICK_BUTTON_OUT : 0) | (age << 1) | (c_out ? 1 : 0));
    }
    // A vertical C-stick held past its first 4 ticks reads 45 / 120 in y for as long as it stays out, and for the tick it goes back and the next (a forward smash charged
    // with the C-stick turned up is let go as the up-angled smash: mv_cstick_hold_mario 704 .. 731, 1110 .. 1136; the sideways stick has no such reading). Claim ult.input.cstick-hold
    if (c_out) p->c_age = p->c_smash ? 1 : (u8)(p->c_age < 255 ? p->c_age + 1 : 255);
    else p->c_age = 0;
    if (!x->cpu && en) {
        const f32 tail = 45.0F * (1.0F / 120.0F);
        if (c_out) {
            bool vert = sm_absf(cy) > sm_absf(cx);
            s8 n = (s8)(p->c_age < 2 ? 4 : 3);   // (the reading shows until the 4th tick from the stick's first, and at least the 2 ticks from its return: ult.input.cstick-release-tail)
            p->c_tail = vert ? (s8)(cy > 0.0F ? n : -n) : 0;
            if (vert && p->c_age > 4) p->stick[1] = cy > 0.0F ? tail : -tail;
        } else if (p->c_tail) {
            s8 m = (s8)((p->c_tail > 0 ? p->c_tail : -p->c_tail) - 1);
            p->c_tail = p->c_tail > 0 ? m : (s8)-m;
            if (m > 0) p->stick[1] = p->c_tail > 0 ? tail : -tail;
        }
    } else p->c_tail = 0;
    p->trigger = p->button & ~p->button_prev;
    p->release = p->button_prev & ~p->button;
    // the C-stick's first tick out is an attack press even with the attack button already down: Mario's held jab takes it as the next jab (mv_cstick_hold_mario 969; claim ult.input.cstick-hold)
    if (p->c_smash) p->trigger |= p->button & 0x1u;
    for (int b = 0; b < 8; b++) {
        if (p->trigger >> b & 1) {
            p->trig_gap[b] = p->trig_age[b];
            p->trig_age[b] = 0;
            p->trig_seen |= (u8)(1u << b);
        } else if (p->trig_age[b] < 255) {
            p->trig_age[b]++;
        }
    }
    // ref: main+0x6BBF58 / +0x6BD66C (exec_command): the two jump buttons held together (0x40) within jump_mini_button_frame (2) frames of the jump button's trigger turn
    // ControlModule::is_jump_mini_button on (life 2, the jump command's life first): JumpSquat reads it with the button still down and makes the hop short (jump_mini_xy_mario:
    // X and Y on one tick, Y a tick after X, Y let go at once: all three short hops); claim ult.jump.mini-button
    if (p->jump_mini && !p->life[3]) p->jump_mini--;
    if ((p->trigger & 0x40) && p->trig_age[2] <= (u8)ult_cp(w, e, "jump_mini_button_frame")) p->jump_mini = 2;
    pad_flicks(p);
    pad_commands(w, e);
    {
        extern void ult_cmd_update(World *w, Entity *e);   // (ult_cmd.c: Ryu's and Ken's command inputs)
        ult_cmd_update(w, e);
    }
    e->input.stick_prev_x = e->input.stick_x;
    e->input.stick_prev_y = e->input.stick_y;
    e->input.stick_x = e->input.raw.stick_x;
    e->input.stick_y = e->input.raw.stick_y;
    e->input.hold = p->button;
    e->input.tap = p->trigger;
    e->input.release = p->release;
}

// --- game scripts (ACMD) --------------------------------------------------------------------------------------
// The translated game script (ult_acmd.h) of the current motion runs on thread 0 on the motion's
// clock: frame(N) is SOP_WAIT_ABS N-1 (claim ult.acmd.frame). The movement motions' scripts only set
// status flags and transition terms (game_dash, game_turndash, game_squat, game_runbrake_l/r). The
// motion's expression script runs on thread 1 on the same clock; the sim reads its slope! (ult_ik.c).

static u32 arg_value(const u32 *args, u32 nargs, u32 k)
{
    // args after the op's four header words: (tag << 24 | high byte, low word) pairs
    u32 i = 3 + 2 * k;
    return i + 1 < nargs ? args[i + 1] : 0;
}

static u32 arg_tag(const u32 *args, u32 nargs, u32 k)
{
    u32 i = 3 + 2 * k;
    return i < nargs ? args[i] >> 24 : ULT_ARG_NONE;
}

static u32 crc(const char *s) { return ult_crc32(s, strlen(s)); }

// A `let` binds the result of the call that follows it (ULT_SOP_LOCAL, then the call): the slot waits here for that one call (claim ult.acmd.let-results). Only the calls that give a
// result the scripts use (WorkModule::get_int, ArticleModule::get_num) store one.
static u32 g_res_slot;

static void script_result(ScriptThread *th, u32 slot1, u32 bits)
{
    if (slot1) script_set_local(th, slot1 - 1, bits);
}

// Native code the game runs when a status flag goes on (a script or status code turned it on). Terry's DECIDE_STRENGTH (FIGHTER_DOLLY_STATUS_SPECIAL_COMMON_WORK_FLAG_DECIDE_STRENGTH
// 0x2100000D) is answered by writing the status int STRENGTH (0x11000005): W (1) for a tap, S (0) while the special button is still held at that frame (claim ult.dolly.strength;
// the held case has no trace)
void ult_flag_native(World *w, Entity *e, u32 id)
{
    UltExt *x = ult_ext(e);
    if (id == 0x2100000Du && !strcmp(ult_char(w, e)->base.name, "dolly") && x->status >= 0x1DC) (void)ult_wk_set_int(x, 0x11000005u, (x->pad.button & 0x2) ? 0 : 1);
    if ((id == 0x2100000Cu || id == 0x2100000Du) && x->status == UST_SPECIAL_HI && !strcmp(ult_char(w, e)->base.name, "yoshi")) {   // (Egg Throw's EGG_APPEAR / EGG_SHOOT, ult_ft_yoshi_art.inc)
        if (id == 0x2100000Cu) ult_yoshi_egg_appear(w, e);
        else ult_yoshi_egg_shoot(w, e);
    }
}

static int s_in_partial;   // set while partial_update steps the partial's scripts (transient, never across a tick)

// The frame the last frame() wait before the instruction the thread is at names (SOP_WAIT_ABS holds N-1: N), -1 when there is none or the last wait was a relative one.
static f32 script_gate_frame(const World *w, const ScriptThread *th)
{
    const Script *sc = world_script(w, th->script);
    f32 gate = -1.0F;
    for (u32 pc = 0; sc && pc < th->pc && pc < sc->nwords;) {
        u32 hdr = sc->words[pc], op = SM_SCRIPT_OP(hdr);
        if (op == SOP_WAIT_ABS && SM_SCRIPT_NARGS(hdr) >= 1) {
            f32 a;
            memcpy(&a, &sc->words[pc + 1], 4);
            gate = a + 1.0F;
        } else if (op == SOP_WAIT_REL) {
            gate = -1.0F;
        }
        pc += 1 + SM_SCRIPT_NARGS(hdr);
    }
    return gate;
}

// The thread's script from the instruction it is at: a REVERSE_LR comes before the end of the frame that holds an ATK_HIT_ABS (the back throws that turn their thrower in the hit's frame; the dry-run
// event of CHECK_FINISH_CAMERA launches the way that hit will, claim ult.grab.finish-camera-event)
static bool script_turn_before_hit(const World *w, const ScriptThread *th)
{
    const Script *sc = world_script(w, th->script);
    bool turn = false, hit = false;
    for (u32 pc = th->pc, n = 0; sc && pc < sc->nwords && n < 96; n++) {
        u32 hdr = sc->words[pc], op = SM_SCRIPT_OP(hdr), na = SM_SCRIPT_NARGS(hdr);
        if (op == SOP_GAME && na >= 2) {
            if (sc->words[pc + 2] == crc("macros::REVERSE_LR")) turn |= !hit;   // (a turn that follows the hit's call comes after it: Villager's back throw, ATK_HIT_ABS then REVERSE_LR in frame 11; claim ult.w55b.throw-lr-at-call)
            else if (sc->words[pc + 2] == crc("macros::ATK_HIT_ABS")) hit = true;
        } else if ((op == SOP_WAIT_ABS || op == SOP_WAIT_REL) && hit) {
            break;
        }
        pc += 1 + na;
    }
    return turn && hit;
}

// A work int a game script reads: FIGHTER_INSTANCE_WORK_ID_INT_KIND (0x10000001) is the fighter's own kind, which a donor's script asks to find out whether it runs on Kirby (Captain's Falcon
// Punch has its own boxes for him, sp_kirby_copy_captain 593; claim ult.kirby.copy-kind); the rest is the work bank
static bool script_get_int(World *w, Entity *e, u32 id, s32 *out)
{
    if (id == 0x10000001u) {
        *out = (s32)ult_fighter_kind(w, e);
        return true;
    }
    return ult_wk_get_int(ult_cext(e), id, out);
}

// Simon's and Richter's jump clips hold a Trans y of 3.0 (down to 1.82 on its way back) that lifts the place when any status leaves the jump, the whip aerials' included
// (claim ult.simon.air-trans-rebase; the same rule as the specials' in ult_change_motion, ult.motion.trans-rebase)
static bool simon_whip(World *w, Entity *e)
{
    const char *n = ult_char(w, e)->base.name;
    return !strcmp(n, "simon") || !strcmp(n, "richter") || !strcmp(n, "captain");   // (wave 55c: Captain's jump holds a Trans y too, his aerials step up by it: sp_captain_nrm_nair 464, claim ult.w55c.captain-air-rebase)
}

// The missing-request audit (ult_audit.h): a game or expression script's effect, sound, visual or article call, counted by name; whether anything
// handles it is decided offline (tools/fuzz/fuzz.py --audit looks for the name in the sources).
static void audit_script_op(World *w, Entity *e, ScriptThread *th, u32 op, const u32 *args, u32 nargs)
{
    if (nargs < 1 || (op != ULT_SOP_COSMETIC && op != ULT_SOP_ARTICLE && op != ULT_SOP_OTHER)) return;
    ptrdiff_t t = th - e->scripts;
    if ((e->kind == SM_KIND_FIGHTER || e->kind == SM_KIND_ARTICLE) && (t == ULT_SOUND_THREAD || t < 0 || t > 1)) return;   // (the sound thread has its own count, ult_sound.c)
    const char *nm = ult_acmd_names() ? ult_label(ult_acmd_names(), args[0]) : NULL, *f;
    u64 ctx;
    ult_audit_who(w, e, false, &f, &ctx);
    ult_audit_note(op == ULT_SOP_ARTICLE ? UA_ARTICLE : UA_VISUAL, UA_REQUESTED, f, ctx, nm ? nm : "?", 0,
                   e->kind == SM_KIND_ARTICLE ? "acmd:weapon" : t == 1 ? "acmd:expr" : "acmd:game");
}

static u32 script_flow(World *w, Entity *e, ScriptThread *th, u32 op, const u32 *args, u32 nargs)
{
    if (g_ult_audit) audit_script_op(w, e, th, op, args, nargs);
    if (e->kind == SM_KIND_ARTICLE && th == &e->scripts[ULT_SOUND_THREAD]) return ult_sound_script_op(w, e, op, args, nargs);   // (a weapon's sound script: ult_sound_weapon)
    if (e->kind == SM_KIND_ARTICLE) return ult_article_script_op(w, e, op, args, nargs);
    u32 res_slot = g_res_slot;
    g_res_slot = 0;
    if (op == ULT_SOP_LOCAL) {
        g_res_slot = nargs > 2 ? args[2] + 1 : 0;
        return SM_SOP_NEXT;
    }
    if (res_slot && nargs > 0 && (args[0] == crc("WorkModule::get_int64") || args[0] == crc("WorkModule::get_int"))) {
        s32 v = 0;
        u32 k0 = arg_tag(args, nargs, 0) == ULT_ARG_SELF ? 1 : 0;
        (void)script_get_int(w, e, arg_value(args, nargs, k0), &v);
        script_result(th, res_slot, (u32)v);
        return SM_SOP_NEXT;
    }
    if (res_slot && nargs > 0 && args[0] == crc("WorkModule::get_float") && !strcmp(ult_char(w, e)->base.name, "lucario")) {   // (Lucario's down air: SET_SPEED_EX(0, get_float(ATTACK_AIR_LW_SPEED)); claim ult.lucario.dair-speed)
        f32 v = 0.0F;
        u32 k0 = arg_tag(args, nargs, 0) == ULT_ARG_SELF ? 1 : 0;
        (void)ult_wk_get_float(ult_cext(e), arg_value(args, nargs, k0), &v);
        u32 bits;
        memcpy(&bits, &v, sizeof bits);
        script_result(th, res_slot, bits);
        return SM_SOP_NEXT;
    }
    // MotionModule::frame / rate (Inkling's squid sub-script hands her frame and rate to the squid: set_frame / set_rate of the results; claim ult.r7.inkling-squid)
    // get_value_float(self, SO_VAR_FLOAT_LR 0 / SO_VAR_FLOAT_MOTION_RATE 1) the same (Inkling's ink charge and dodges: SET_RATE_ARTICLE(SQUID, get_value_float(MOTION_RATE)))
    const u32 vk = nargs > 0 ? arg_value(args, nargs, arg_tag(args, nargs, 0) == ULT_ARG_SELF ? 1 : 0) : 99;
    const bool gvf = res_slot && nargs > 0 && args[0] == crc("get_value_float") && vk <= 1;
    if (res_slot && nargs > 0 && (args[0] == crc("MotionModule::frame") || args[0] == crc("MotionModule::rate") || gvf)) {
        const f32 v = gvf ? (vk == 0 ? (f32)e->posture.facing : ult_cext(e)->rate) : args[0] == crc("MotionModule::frame") ? ult_cext(e)->frame : ult_cext(e)->rate;
        u32 bits;
        memcpy(&bits, &v, sizeof bits);
        script_result(th, res_slot, bits);
        return SM_SOP_NEXT;
    }
    if (res_slot && nargs > 0 && args[0] == crc("ArticleModule::get_num")) {
        u32 k0 = arg_tag(args, nargs, 0) == ULT_ARG_SELF ? 1 : 0;
        script_result(th, res_slot, (u32)ult_article_count(w, e, (s32)arg_value(args, nargs, k0)));
        return SM_SOP_NEXT;
    }
    // if local(a) <cmp> local(b) / constant: the test of two results bound by `let` (Pyra / Mythra's side special asks whether it has made as many clones as slashes yet)
    if (op == ULT_SOP_IF && nargs >= 5 && args[0] == crc("local") && (args[3] >> 24) == ULT_ARG_LOCAL) {
        u32 flags = args[2], cmp = (flags >> 8) & 0xFF;
        s32 lhs = (s32)th->local[args[4] < SM_SCRIPT_LOCALS ? args[4] : 0], rhs = 0;
        if (nargs >= 7) rhs = (args[5] >> 24) == ULT_ARG_LOCAL ? (s32)th->local[args[6] < SM_SCRIPT_LOCALS ? args[6] : 0] : (s32)args[6];
        bool t = cmp == ULT_CMP_LT ? lhs < rhs : cmp == ULT_CMP_LE ? lhs <= rhs : cmp == ULT_CMP_GT ? lhs > rhs : cmp == ULT_CMP_GE ? lhs >= rhs :
                 cmp == ULT_CMP_EQ ? lhs == rhs : cmp == ULT_CMP_NE ? lhs != rhs : lhs != 0;
        if (flags & 1) t = !t;
        return t || args[1] == ULT_NO_TARGET ? SM_SOP_NEXT : args[1];
    }
    // the sound thread only emits; a game script's sound call emits too (ult_sound.h)
    // the catch-up of a motion change with an inherited frame plays no sound: the game's commands of the frames it skips are not "excute" (Lucario's Extreme Speed start
    // turning air / ground at frame 20 played its frame-4 se_lucario_special_h01 again, twice, where the game plays it once: sp_lucario_uphit 346 / 347, PB-E2-LU;
    // claim ult.audio.inherit-catchup; the game thread's own catch-up rule is ult.acmd.generate-catchup)
    if (th == &e->scripts[ULT_SOUND_THREAD] && op != ULT_SOP_IF && ult_ext(e)->motion_changed && ult_ext(e)->prev_frame > 0.0F && e->kind == SM_KIND_FIGHTER) return SM_SOP_NEXT;
    if (th == &e->scripts[ULT_SOUND_THREAD] || th == &e->scripts[ULT_ARM_THREAD + 1]) return ult_sound_script_op(w, e, op, args, nargs);
    if (ult_sound_game_op(w, e, op, args, nargs)) return SM_SOP_NEXT;
    u32 pk_next;
    if (ult_pickel_script(w, e, op, args, nargs, &pk_next)) return pk_next;   // Steve's tools and conditions
    UltExt *x = ult_ext(e);
    u32 name = nargs > 0 ? args[0] : 0;
    // ArticleModule::generate_article(self, article, ...): the fighter's weapon (ult_article.c)
    if (op == ULT_SOP_ARTICLE && (name == crc("ArticleModule::generate_article") || name == crc("ArticleModule::generate_article_enable"))) {
        u32 k = arg_tag(args, nargs, 0) == ULT_ARG_SELF ? 1 : 0;
        // the script a motion change with an inherited frame starts is caught up to that frame, and the catch-up makes no article: Wolf's blaster that lands after its shot (frame 15 of the
        // air motion) makes no second bullet from the ground motion's frame-15 event on the landing tick (sp_wolf_blasthit 356; claim ult.acmd.generate-catchup)
        if (x->motion_changed && x->prev_frame > 0.0F && th == &e->scripts[0] &&
            (!strcmp(ult_char(w, e)->base.name, "wolf") || !strcmp(ult_char(w, e)->base.name, "simon") || !strcmp(ult_char(w, e)->base.name, "richter")))
            return SM_SOP_NEXT;   // (Simon's and Richter's axe that lands in its throw: the ground motion makes no second axe at frame 19, sp_simon_air 346)
        // Hero's weapons are made once: his command's air motion makes the spell and the ground motion that follows the landing (change_motion_inherit_frame) asks again from its own frame
        // and the game makes no second one while the first stands (sp_brave_airsnz 1006, sp_brave_airzoom 1005; claim ult.brave.generate-once)
        if (!strcmp(ult_char(w, e)->base.name, "brave") && ult_article_exists(w, e, (s32)arg_value(args, nargs, k))) return SM_SOP_NEXT;
        Entity *made = ult_article_generate(w, e, (s32)arg_value(args, nargs, k));
        if (made && th == &e->scripts[0] && !ult_article_prompt_rate(made)) x->gen_seen = 1, x->gen_tick = (s32)w->tick;   // (ult.acmd.deferred; not after the wave 2 shots: ult.acmd.deferred-free-shot)
        return SM_SOP_NEXT;
    }
    // ArticleModule::remove_exist(self, article, ...): the owner's article of that id goes (Link's boomerang at the end of the catch, game_specials2 frame 18)
    if (op == ULT_SOP_ARTICLE && (name == crc("ArticleModule::remove_exist") || name == crc("ArticleModule::remove"))) {   // (remove: Kamui's entrance, game_entryl frame 52)
        u32 k = arg_tag(args, nargs, 0) == ULT_ARG_SELF ? 1 : 0;
        ult_article_remove(w, e, (s32)arg_value(args, nargs, k));
        return SM_SOP_NEXT;
    }
    // ArticleModule::change_motion(self, article, motion hash40, ..) / set_frame(self, article, frame): the owner's modelled article plays another motion (the wave 4 articles; ult_article_tier1.inc)
    if (op == ULT_SOP_ARTICLE && (name == crc("ArticleModule::change_motion") || name == crc("ArticleModule::set_frame"))) {
        u32 k = arg_tag(args, nargs, 0) == ULT_ARG_SELF ? 1 : 0;
        if (name == crc("ArticleModule::change_motion") && arg_tag(args, nargs, k + 1) == ULT_ARG_HASH40) {
            u32 i = 3 + 2 * (k + 1);
            ult_article_chm_inherit = false;
            ult_article_change_motion(w, e, (s32)arg_value(args, nargs, k), ((u64)(args[i] & 0xFFu) << 32) | args[i + 1]);
        } else if (name == crc("ArticleModule::change_motion") && arg_tag(args, nargs, k + 1) == ULT_ARG_LOCAL) {
            // a `let` motion: the scripts' one such call is Inkling's squid sub-script, change_motion(SQUID, MotionModule::motion_kind(self)): her own motion's kind
            // (the squid's list names its motions after hers: run 0x35076a4c0 in sp_inkling_m_* RUN; claim ult.r7.inkling-squid)
            const UltMotionDef *md = ult_motion_def(w, e, ult_cext(e)->motion);
            ult_article_chm_inherit = false;
            if (md) ult_article_change_motion(w, e, (s32)arg_value(args, nargs, k), md->kind);
        } else if (name == crc("ArticleModule::set_frame")) {
            f32 v = ult_arg_num(args, nargs, k + 1);
            if (arg_tag(args, nargs, k + 1) == ULT_ARG_LOCAL) {   // (a MotionModule::frame result: the float's bits in the slot)
                const u32 slot = arg_value(args, nargs, k + 1), bits = th->local[slot < SM_SCRIPT_LOCALS ? slot : 0];
                memcpy(&v, &bits, sizeof v);
            }
            ult_article_set_frame(w, e, (s32)arg_value(args, nargs, k), v);
        }
        return SM_SOP_NEXT;
    }
    // ArticleModule::set_rate(self, article, rate) and macros::SET_RATE_ARTICLE(self, article, rate): the article's motion rate (ult_article_tier1.inc ult_article_set_rate)
    if ((name == crc("ArticleModule::set_rate") || name == crc("macros::SET_RATE_ARTICLE")) && nargs >= 2) {
        u32 k = arg_tag(args, nargs, 0) == ULT_ARG_SELF ? 1 : 0;
        f32 v = ult_arg_num(args, nargs, k + 1);
        if (arg_tag(args, nargs, k + 1) == ULT_ARG_LOCAL) {   // (a MotionModule::rate result: the float's bits in the slot; claim ult.r7.inkling-squid)
            const u32 slot = arg_value(args, nargs, k + 1), bits = th->local[slot < SM_SCRIPT_LOCALS ? slot : 0];
            memcpy(&v, &bits, sizeof v);
        }
        ult_article_set_rate(w, e, (s32)arg_value(args, nargs, k), v);
        return SM_SOP_NEXT;
    }
    // ArticleModule::change_status(self, article, status, target): the owner's article takes another status (a prop's: ult_article_props.inc, claim ult.props.status-script)
    if (op == ULT_SOP_ARTICLE && (name == crc("ArticleModule::change_status") || name == crc("ArticleModule::change_status_exist"))) {
        u32 k = arg_tag(args, nargs, 0) == ULT_ARG_SELF ? 1 : 0;
        ult_article_change_status(w, e, (s32)arg_value(args, nargs, k), (s32)arg_value(args, nargs, k + 1));
        return SM_SOP_NEXT;
    }
    // ArticleModule::set_visibility_whole(self, article, bool, target): the owner's article shown or hidden (claim ult.article.visibility-whole)
    if (op == ULT_SOP_ARTICLE && name == crc("ArticleModule::set_visibility_whole")) {
        u32 k = arg_tag(args, nargs, 0) == ULT_ARG_SELF ? 1 : 0;
        if (3 + 2 * (k + 1) + 1 < nargs) ult_article_set_visibility_th(w, e, (s32)arg_value(args, nargs, k), arg_value(args, nargs, k + 1) != 0, ult_ext(e)->status == UST_ENTRY);   // (the entrance's script clock runs a tick ahead of the record: a prop shows the call a tick later, claim ult.props.follow-a)
        return SM_SOP_NEXT;
    }
    // ArticleModule::set_flag(self, article, bool, flag): a flag of the owner's article (Snake's launcher SHOOT makes its missile; ult_article_tier2.inc)
    if (op == ULT_SOP_ARTICLE && name == crc("ArticleModule::set_flag")) {
        u32 k = arg_tag(args, nargs, 0) == ULT_ARG_SELF ? 1 : 0;
        ult_article_set_flag(w, e, (s32)arg_value(args, nargs, k), arg_value(args, nargs, k + 1) != 0, arg_value(args, nargs, k + 2));
        return SM_SOP_NEXT;
    }
    // ArticleModule::shoot(self, article, ...): the held weapon is let go (ult_article.c)
    if (op == ULT_SOP_ARTICLE && (name == crc("ArticleModule::shoot") || name == crc("ArticleModule::shoot_exist"))) {
        u32 k = arg_tag(args, nargs, 0) == ULT_ARG_SELF ? 1 : 0;
        ult_article_shoot(w, e, (s32)arg_value(args, nargs, k), false);
        return SM_SOP_NEXT;
    }
    // ItemModule::pickup_item(self, size, have-item work, ...): the item lying in reach goes into the hand (game_itemlightget's frame 2; ult_article_pickup.inc, claim ult.item.pickup-status)
    if (op == ULT_SOP_ITEM && name == crc("ItemModule::pickup_item")) {
        (void)ult_item_pickup(w, e);
        return SM_SOP_NEXT;
    }
    // macros::THROW_ITEM_OFFSET(self, ox, oy, angle, speed, power): the held item is let go from (ox forward, oy up) of the fighter (ult_article.c; claim ult.link.bomb-throw)
    // macros::THROW_ITEM(self, angle, speed, power): the up smash throw of the bomb leaves from over the head, (0.221 forward, 23.046 up) of the fighter (sp_link_bomb_up 391: 35.779, 23.056; the other
    // throws that use the plain macro are not traced; claim ult.link.bomb-throw-kinds)
    // macros::THROW_ITEM_REFLET (Robin's game_itemlightthrowdrop, frame 7): the spent book leaves his hand (ult_article_throwaway.inc)
    if (name == crc("macros::THROW_ITEM_REFLET")) {
        if (e->kind == SM_KIND_FIGHTER) ult_reflet_book_throw(w, e);
        return SM_SOP_NEXT;
    }
    // The plain macro (no offset: 167 scripts, most of them the air throws, Peach's and Daisy's down ones among them) lets the item go from where it is in the hand: Peach's
    // turnip thrown down in the air leaves from 3.3 forward and 5.4 up of her (pt_peach_item_air_r 607), where the up smash throw's (0.221, 23.046) put it over her head and
    // it flew down through her. Ours lets it go from the held item's place, 8 off the game's (the hold place: divergence ult.item.throw-item-place). Claim ult.item.throw-data
    if (op == ULT_SOP_ITEM && name == crc("macros::THROW_ITEM")) {
        const Entity *held = e->kind == SM_KIND_FIGHTER ? ult_item_held(w, e) : NULL;
        if (held && held->art.kind != ULT_WK_LINK_BOMB)   // (Link's bomb keeps its traced up smash throw place: sp_link_bomb_up 391)
            (void)ult_item_throw(w, e, (held->posture.pos.x - e->posture.pos.x) * (f32)e->posture.facing, held->posture.pos.y - e->posture.pos.y);
        else (void)ult_item_throw(w, e, 0.221F, 23.046F);
        return SM_SOP_NEXT;
    }
    if (op == ULT_SOP_ITEM && (name == crc("macros::THROW_ITEM_OFFSET") || name == crc("macros::THROW_ITEM_arg3"))) {
        bool off = name == crc("macros::THROW_ITEM_OFFSET");
        (void)ult_item_throw(w, e, off ? ult_arg_num(args, nargs, 1) : 6.0F, off ? ult_arg_num(args, nargs, 2) : 10.0F);
        return SM_SOP_NEXT;
    }
    // the expression script's slope!(agent, cmd, status[, frames[, bool]]): the legs' IK (ult_ik.c)
    if (op == ULT_SOP_COSMETIC && name == crc("macros::CHECK_FINISH_CAMERA")) ult_finish_camera(w, e, script_turn_before_hit(w, th));   // (the dry-run throw event: ult_damage.c; claim ult.grab.finish-camera-event; no return: the sound / effect handlers still see it)
    // VisibilityModule::set_int64(self, set, option): Samus's Morph Ball (body / body_sphere), the rolls' and the down special's (claim ult.model.visibility-sets)
    if (op == ULT_SOP_COSMETIC && name == crc("VisibilityModule::set_int64")) {
        u32 k = arg_tag(args, nargs, 0) == ULT_ARG_SELF ? 1 : 0;
        if (arg_tag(args, nargs, k) == ULT_ARG_HASH40 && arg_tag(args, nargs, k + 1) == ULT_ARG_HASH40) {
            u32 a = 3 + 2 * k, b = 3 + 2 * (k + 1);
            ult_vis_set_int64(w, e, ((u64)(args[a] & 0xFFu) << 32) | args[a + 1], ((u64)(args[b] & 0xFFu) << 32) | args[b + 1]);
        }
        return SM_SOP_NEXT;
    }
    // VisibilityModule::set_status_default_int64(self, set, option) / set_default_int64(self, set) / reset_status_default_int64 (claim ult.model.visibility-status-default)
    if (op == ULT_SOP_COSMETIC && (name == crc("VisibilityModule::set_status_default_int64") || name == crc("VisibilityModule::set_default_int64"))) {
        u32 k = arg_tag(args, nargs, 0) == ULT_ARG_SELF ? 1 : 0;
        bool dflt = name == crc("VisibilityModule::set_default_int64");
        if (arg_tag(args, nargs, k) == ULT_ARG_HASH40 && (dflt || arg_tag(args, nargs, k + 1) == ULT_ARG_HASH40)) {
            u32 a = 3 + 2 * k, b = 3 + 2 * (k + 1);
            u64 set = ((u64)(args[a] & 0xFFu) << 32) | args[a + 1];
            if (dflt) ult_vis_apply_default(w, e, set, false);
            else ult_vis_status_default(w, e, set, ((u64)(args[b] & 0xFFu) << 32) | args[b + 1], false);
        }
        return SM_SOP_NEXT;
    }
    // VisibilityModule::set_whole(self, on) from a game / expression script (Little Mac's, Mr. Game & Watch's, Mega Man's expression scripts, Inkling's game scripts):
    // the same state as the status code's calls (ult_lua_nat.c n_vis_set_whole; claim ult.model.visibility-whole).
    if (op == ULT_SOP_COSMETIC && name == crc("VisibilityModule::set_whole")) {
        u32 k = arg_tag(args, nargs, 0) == ULT_ARG_SELF ? 1 : 0;
        // Inkling's squid scripts hide the body and show the squid article in its place (ArticleModule::set_visibility_whole(SQUID)); only the entrance's squid is made
        // (ult_article.c), so the others' hide would leave her unseen: it is left out (divergence ult.inkling.squid-form)
        const UltChar *ch = ult_char(w, e);
        if ((arg_tag(args, nargs, k) == ULT_ARG_BOOL || arg_tag(args, nargs, k) == ULT_ARG_INT) &&
            !(ch && ch->base.name && !strcmp(ch->base.name, "inkling") && arg_value(args, nargs, k) == 0))
            ult_vis_set_whole(e, arg_value(args, nargs, k) != 0);
        return SM_SOP_NEXT;
    }
    if (op == ULT_SOP_COSMETIC && name == crc("slope!")) {
        u32 k = arg_tag(args, nargs, 0) == ULT_ARG_SELF ? 1 : 0;
        ult_slope_cmd(e, arg_value(args, nargs, k), arg_value(args, nargs, k + 1),
                      arg_tag(args, nargs, k + 2) == ULT_ARG_INT ? (s32)arg_value(args, nargs, k + 2) : 0);
        return SM_SOP_NEXT;
    }
    // shield!(self, MA_MSC_CMD_SHIELD_ON (0x2710) / _OFF (0x2711) / _OFF_ALL (0x2714), COLLISION_KIND_REFLECTOR (3), the reflector's kind, its group): Mario's cape
    if (op == ULT_SOP_DAMAGE && name == crc("shield!")) {
        u32 k0 = arg_tag(args, nargs, 0) == ULT_ARG_SELF ? 1 : 0;
        u32 cmd = arg_value(args, nargs, k0), kind = arg_value(args, nargs, k0 + 1);
        if (kind == 2 && ult_toad_counter(w, e)) {   // COLLISION_KIND_SHIELD: Toad's guard (Peach / Daisy, game_specialn frames 9 .. 35; claim ult.peach.toad-counter)
            e->hit.shield.counter = cmd == 0x2710 ? 1 : 0;
        }
        // Sephiroth's Scintilla raises the counter's shield at frame 7 of game_speciallw (claim ult.edge.scintilla-counter)
        if (kind == 2 && !strcmp(ult_char(w, e)->base.name, "edge") && ult_cext(e)->status == UST_SPECIAL_LW && ult_counter_hit_status(w, e)) e->hit.shield.counter = cmd == 0x2710 ? 1 : 0;
        if (kind == 2 && ult_jack_guard(w, e) && ult_counter_hit_status(w, e)) e->hit.shield.counter = cmd == 0x2710 ? 1 : 0;   // (Tetrakarn: game_speciallw frames 4 .. 32, claim ult.jack.guard-counter)
        // Lucario's Double Team: game_speciallw raises FIGHTER_LUCARIO_SHIELD_KIND_SPLIT at frame 5 and drops it at 25 (the air one calls the same script; claim ult.lucario.double-team)
        if (kind == 2 && ult_lucario_split(w, e)) e->hit.shield.counter = cmd == 0x2710 ? 1 : 0;
        if (kind == 3) {
            if (cmd == 0x2710) ult_reflector_script(w, e, true);
            else if (cmd == 0x2711 || cmd == 0x2714) ult_reflector_script(w, e, false);
        }
        return SM_SOP_NEXT;
    }
    // damage!(self, MA_MSC_DAMAGE_DAMAGE_NO_REACTION, mode, value): the status's armour (DAMAGE_NO_REACTION_MODE_ALWAYS: super armour, Little Mac's smashes; _DAMAGE_POWER: heavy armour
    // that holds while the hit's damage is at most `value`, Bowser's and Kazuya's smashes; _NORMAL: off). The same mode as the status code's set_no_reaction_mode_status (claim ult.armor.modes)
    if (op == ULT_SOP_DAMAGE && name == crc("damage!")) {
        u32 k0 = arg_tag(args, nargs, 0) == ULT_ARG_SELF ? 1 : 0;
        bool ok = false;
        u32 cmd = ult_lua_cval("MA_MSC_DAMAGE_DAMAGE_NO_REACTION", &ok);
        if (ok && arg_tag(args, nargs, k0) == ULT_ARG_CONST && arg_value(args, nargs, k0) == cmd && arg_tag(args, nargs, k0 + 1) == ULT_ARG_CONST) {
            u32 mode = arg_value(args, nargs, k0 + 1);
            x->nr_mode = (u8)(mode <= 4 ? mode : 0);   // (NORMAL 0, ALWAYS 1, REACTION_VALUE 2, DAMAGE_POWER 3, DAMAGE_POWER_COUNT 4; NONE is -1)
            x->nr_value = ult_arg_num(args, nargs, k0 + 2);
        }
        return SM_SOP_NEXT;
    }
    // macros::FT_ADD_DAMAGE(self, d): the fighter hurts itself (Pichu's electric moves: special_n 0.7 at frame 18 shows as a hit event on the fighter with damage 0.7 x the 1v1 ratio and no
    // reaction; claim ult.pichu.self-damage)
    if (op == ULT_SOP_DAMAGE && name == crc("macros::FT_ADD_DAMAGE")) {
        f32 d = ult_arg_num(args, nargs, 1) * ult_damage_taken_mul(w);
        e->fighter.percent += d;
        HitEvent *ev = hitlog_add(w, SM_HEV_HIT, -1, (s8)entity_index(w, e));
        if (ev) ev->damage = d;
        return SM_SOP_NEXT;
    }
    // A catch box made behind a frame(N) wait of a loop motion (flag 0x80 clear) that a special status started from another special status's main appears on the motion's frame N, not N-1
    // as the script clock says: Wario's Chomp (frame(2): the game's box is in the record of frame 2.0, sp_wario_art 348); the same family as the rate op below (claim ult.acmd.catch-late)
    if (op == ULT_SOP_GRAB && name == crc("macros::CATCH") && x->from_special) {
        const UltMotionDef *cm = ult_motion_def(w, e, x->motion);
        f32 gate = cm && !(cm->flags & 0x80) ? script_gate_frame(w, th) : -1.0F;
        if (gate > 0.0F && x->frame + 0.001F < gate) {
            th->timer = gate - x->frame;
            return SM_SOP_STOP;   // (th->pc stays: the op runs again when the motion reaches its frame)
        }
    }
    // The same lateness for Peach's / Daisy's Bomber time-out (WorkModule::enable_transition_term on SPECIAL_S_JUMP_ID_TIME_OUT behind frame(25)): the status main sees the term one tick later
    // than the script clock says, as a rate op (sp_peach_bomber_air: AWAY_END at 363, the clock gives 362; claim ult.acmd.rate-late)
    if (op == ULT_SOP_TRANSITION && name == crc("WorkModule::enable_transition_term") && x->from_special && x->status == 0x1E1 &&
        (!strcmp(ult_char(w, e)->base.name, "peach") || !strcmp(ult_char(w, e)->base.name, "daisy"))) {
        f32 gate = script_gate_frame(w, th);
        if (gate > 0.0F && x->frame + 0.001F < gate) {
            th->timer = gate - x->frame;
            return SM_SOP_STOP;
        }
    }
    // AttackModule::add_power(self, id, p, bool) in a script (the value is a `let` result): Donkey Kong's Giant Punch adds its charge's WORK_INT_POWER_ADD to the three boxes (claim ult.attack.add-power-script)
    if (op == ULT_SOP_HITBOX_MOD && name == crc("AttackModule::add_power")) {
        f32 v = ult_arg_num(args, nargs, 2);
        if (arg_tag(args, nargs, 2) == ULT_ARG_LOCAL) {   // (a get_int result: the int in the slot, as a float)
            u32 slot = arg_value(args, nargs, 2);
            v = (f32)(s32)th->local[slot < SM_SCRIPT_LOCALS ? slot : 0];
        }
        ult_hit_add_power(e, arg_value(args, nargs, 1), v);
        return SM_SOP_NEXT;
    }
    if (ult_hit_script(w, e, op, args, nargs)) return SM_SOP_NEXT;
    // FT_MOTION_RATE(agent, r): the motion plays r times as long (rate 1/r; claim ult.acmd.motion-rate)
    if (op == ULT_SOP_MOTION && name == crc("macros::FT_MOTION_RATE")) {
        f32 r = ult_arg_num(args, nargs, 1);
        // A rate op behind a frame(N) wait of a loop motion (the motion list's bit 0x80 clear) that a special status started from another special status's main waits for the motion's frame N,
        // not N-1 as the script clock (one ahead of the motion's frame) says: Donkey Kong's special_lw_loop (frame(1), 0.75: the first step is 1.0, then 1.333), Sora's special_n1 (frame(1): 0.5,
        // frame(6): back to 1 after the step that reaches 6.0). The action motions (bit 0x80: Wolf's special_lw_end_l, Sora's start motions), the motions Wait starts, those of a status entered again
        // (Falco's blaster loop) and an op before any wait (Sora's special_n1_end: 2.5 at once) run on the clock; the cause is not found (claim ult.acmd.rate-late)
        const UltMotionDef *cm = ult_motion_def(w, e, x->motion);
        // (Kazuya's ATTACK_STEP_2 .. 2S scripts are compiled late already (ult.demon.step-late): the wait's N is the motion's frame, no further gate; sp_demon_cmdw_a_slow 399 .. 401)
        bool late_script = x->status >= 492 && x->status <= 495 && !strcmp(ult_char(w, e)->base.name, "demon");
        f32 gate = x->from_special && r > 0.0F && cm && !(cm->flags & 0x80) && !late_script ? script_gate_frame(w, th) : -1.0F;
        if (gate > 0.0F && x->frame + 0.001F < gate) {   // (the clock reads N-1 for frame(N): the op waits for the motion's frame N)
            x->rate_pend = 1.0F / r;
            x->rate_due = gate;
            x->rate_pend_on = 1;
            return SM_SOP_NEXT;
        }
        if (x->in_mu && x->gen_seen && x->gen_tick != (s32)w->tick && x->dq_n < 8) { x->dq_kind[x->dq_n] = 0; x->dq_f[x->dq_n++] = r; return SM_SOP_NEXT; }
        // (Min Min's arm thread steps before the legs' motion in this tick, the game's after it: its rate op takes hold for the next step, not this one; claim ult.tantan.behind-end-rate)
        if (s_in_partial && r > 0.0F) { x->rate_pend = 1.0F / r; x->rate_due = -1.0F; x->rate_pend_on = 1; return SM_SOP_NEXT; }
        if (r > 0.0F) x->rate_mul = 1.0F / r;
        return SM_SOP_NEXT;
    }
    // macros::FT_START_ADJUST_MOTION_FRAME_REVISED(self, r): the next step realigns the motion to the next whole frame plus 0.001, then it plays at 1 / r (Sora's special_n1_end:
    // frame(11) with 0.5 at 12.5 -> 13.001, then steps of 2.0, and frame(15) with 1: 16.001 and on at 1.0). The op waits for the motion's frame N, not N-1 (claim ult.acmd.adjust-frame)
    if (name == crc("macros::FT_START_ADJUST_MOTION_FRAME_REVISED") && nargs >= 6) {
        f32 r = ult_arg_num(args, nargs, 1);
        if (r > 0.0F) {
            f32 gate = script_gate_frame(w, th);
            x->rate_pend = 1.0F / r;
            if (gate > 0.0F && x->frame + 0.001F < gate) x->rate_due = gate, x->adj_wait_on = 1, x->adj_on = 0;
            else x->adj_on = 1, x->adj_wait_on = 0;
        }
        return SM_SOP_NEXT;
    }
    // macros::FT_START_ADJUST_MOTION_FRAME(self, r) (the plain one, FT_START_ADJUST_MOTION_FRAME_arg1 in the scripts): the rate multiplier becomes 1 / r from the next step on, with no realignment
    // (Bayonetta's special_hi at its frame(15), r = 1: the 0.7 rate of the start ends and the motion steps by 1.0, sp_bayonetta_ground 771 .. 772: 14.2857 -> 15.2857; claim ult.acmd.adjust-frame-plain)
    if (name == crc("macros::FT_START_ADJUST_MOTION_FRAME") && nargs >= 2) {
        f32 r = ult_arg_num(args, nargs, 1);
        // Kazuya's CATCH_COMMAND (game_catchcommand): the slow 1.6 of its first frames ends at the frame 3 with the realigning step (3.5 -> 4.001 and on at 1.0, sp_demon_cmdw_323z 392 .. 393), where
        // Bayonetta's plain return from the fast 0.7 does not realign; claim ult.demon.catch-command-adjust
        if (r > 0.0F && x->status == 513 && x->rate_mul > 0.0F && x->rate_mul < 1.0F && !strcmp(ult_char(w, e)->base.name, "demon")) { x->rate_pend = 1.0F / r; x->adj_on = 1; x->adj_wait_on = 0; return SM_SOP_NEXT; }
        if (r > 0.0F) x->rate_mul = 1.0F / r;
        return SM_SOP_NEXT;
    }
    // MotionModule::set_rate(self, r) in a game script: the motion's rate itself (Kamui's end of the Dragon Fang Shot: 1.4 from frame 1 to 8; claim ult.acmd.set-rate)
    if (op == ULT_SOP_MOTION && name == crc("MotionModule::set_rate") && nargs >= 2) {
        f32 r = ult_arg_num(args, nargs, arg_tag(args, nargs, 0) == ULT_ARG_SELF ? 1 : 0);
        if (r > 0.0F) x->rate = r;
        return SM_SOP_NEXT;
    }
    u32 target = nargs > 1 ? args[1] : ULT_NO_TARGET;
    // the first argument after `self`
    u32 v = arg_tag(args, nargs, 0) == ULT_ARG_SELF ? arg_value(args, nargs, 1) : arg_value(args, nargs, 0);
    if (op == ULT_SOP_VARIABLE && (name == crc("WorkModule::on_flag") || name == crc("WorkModule::off_flag"))) {
        bool on = name == crc("WorkModule::on_flag");
        if (on && v && v == ult_dolly_decide_flag()) ult_dolly_decide(w, e);   // (Terry: the strength of the move, by the special button)
        if (x->in_mu && x->gen_seen && x->gen_tick != (s32)w->tick && x->rate_mul > 0.0F && x->rate_mul != 1.0F && x->dq_n < 8) { x->dq_kind[x->dq_n] = on ? 1 : 2; x->dq_v[x->dq_n++] = v; return SM_SOP_NEXT; }
        if (on) ult_flag_native(w, e, v);
        if ((v >> 24) == 0x21 && (v & 0xFF) < 32) ult_sflag_set(x, (int)(v & 0xFF), on);
        else if ((v >> 24) == 0x21 && (v & 0xFF) < 64) (void)ult_wk_set_flag(x, v, on);   // (the flags 32 .. 63 live in sflag_hi: Kazuya's jab script raises ATTACK_COMBO_FLAG_FLASH_PUNCH, 0x21000023; claim ult.demon.flash-punch)
        else if ((v >> 24) == 0x20 && (v & 0xFFFF) < 256) ult_iflag_set(x, (int)(v & 0xFF), on);
        return SM_SOP_NEXT;
    }
    // WorkModule::set_int / set_float(self, value, id) in a game script (Sephiroth's flare charge: game_specialn sets CHARGE_KIND S / M / L on its
    // frames and the status's main reads it; claim ult.acmd.work-set)
    if (op == ULT_SOP_VARIABLE && (name == crc("WorkModule::set_int") || name == crc("WorkModule::set_float")) && nargs >= 5) {
        u32 k0 = arg_tag(args, nargs, 0) == ULT_ARG_SELF ? 1 : 0;
        u32 id = arg_value(args, nargs, k0 + 1);
        if (name == crc("WorkModule::set_int")) { ult_wk_set_int(x, id, (s32)arg_value(args, nargs, k0)); if (id == 0x11000011u) ult_demon_target_hit_status(w, e); }   // (Kazuya's Rage Drive, 54g)
        else ult_wk_set_float(x, id, ult_arg_num(args, nargs, k0));
        return SM_SOP_NEXT;
    }
    // WorkModule::inc_int / dec_int(self, id) in a game script (Pikachu's and Pichu's Quick Attack end: game_specialhiend raises QUICK_ATTACK_PHASE on its frame 9 and the status's exec
    // reads it in the same tick; claim ult.acmd.work-inc)
    if (op == ULT_SOP_VARIABLE && (name == crc("WorkModule::inc_int") || name == crc("WorkModule::dec_int")) && nargs >= 2) {
        u32 k0 = arg_tag(args, nargs, 0) == ULT_ARG_SELF ? 1 : 0;
        s32 cur = 0;
        (void)ult_wk_get_int(x, arg_value(args, nargs, k0), &cur);
        (void)ult_wk_set_int(x, arg_value(args, nargs, k0), name == crc("WorkModule::inc_int") ? cur + 1 : cur - 1);
        return SM_SOP_NEXT;
    }
    // macros::SA_SET(self, situation): StatusModule::set_situation_kind from a game script (Luigi's Green Missile leaves the ground on its frame 4;
    // SITUATION_KIND_GROUND 0, CLIFF 1, AIR 2; claim ult.acmd.sa-set)
    // GroundModule::select_cliff_hangdata(self, index) in a game script: the ledge catch box (vl.prc cliff_hang_data[index]). Byleth's up special picks AIR_LASSO (1) at frame(15),
    // Joker's and Min Min's up specials, Lucas's / Ness's / Diddy's / Mewtwo's up specials theirs; it was a no-op before PB-U-TETHER2, so Byleth's tether kept box 3 and missed the ledge
    // (sp_master_tether 461). It takes effect at the next record's start (ult_tether_frame_start: claim ult.tether.script-select).
    if (op == ULT_SOP_GROUND && name == crc("GroundModule::select_cliff_hangdata")) {
        s32 cw = 0;
        (void)ult_wk_get_int(x, ULT_WK_CLIFF, &cw);
        (void)ult_wk_set_int(x, ULT_WK_CLIFF, (cw & ~(0x7F << 10)) | ULT_CW_PENDING | (((s32)v & 0x7F) << 10));
        return SM_SOP_NEXT;
    }
    if (op == ULT_SOP_GROUND && name == crc("macros::SA_SET")) {
        // AIR from the floor: the record of that tick shows the air; the next tick's ground update puts the fighter back on the floor unless its energies
        // lift it (Kamui's Dragon Ascent: set on frame 3, the rise starts 17 ticks later, so 763 is air and 764 .. 779 are ground; Luigi's Green Missile
        // rises at once). ult_env.c lands it (UltExt.flash_land). Claim ult.acmd.sa-set-floor
        if (v >= 2 && e->situation == SM_GROUND) x->flash_land = w->tick + 1u;
        ult_set_situation(w, e, v == 0 ? SM_GROUND : v == 1 ? SM_LEDGE : SM_AIR);
        return SM_SOP_NEXT;
    }
    // macros::CORRECT(self, GROUND_CORRECT_KIND_*): GroundModule::correct from a game script, as the status code's (ult_lua.c ult_ground_correct): Luigi's Green Missile,
    // Bayonetta's rapid jab end, Ridley's and Mewtwo's air specials, Corrin's and Diddy Kong's side specials (claim ult.acmd.correct)
    if (name == crc("macros::CORRECT") && nargs >= 1) {
        ult_ground_correct(w, e, (s32)v);
        return SM_SOP_NEXT;
    }
    // macros::FT_LEAVE_NEAR_OTTOTTO(self, d, inset) in the throws' scripts: a thrower at a floor's end steps in from it (ult_env.c ult_leave_near_ottotto)
    if (name == crc("macros::FT_LEAVE_NEAR_OTTOTTO") && nargs >= 2) {
        u32 k0 = arg_tag(args, nargs, 0) == ULT_ARG_SELF ? 1 : 0;
        if (e->kind == SM_KIND_FIGHTER && e->situation == SM_GROUND) ult_leave_near_ottotto(w, e, ult_arg_num(args, nargs, k0), ult_arg_num(args, nargs, k0 + 1));
        return SM_SOP_NEXT;
    }
    // FighterSpecializer_Reflet::throwaway_sword(self, ...) in each Levin Sword attack's script (the forward smash at frame 38): the spent sword leaves his hand (ult_article_throwaway.inc)
    if (op == ULT_SOP_FIGHTER && name == crc("FighterSpecializer_Reflet::throwaway_sword")) {
        if (e->kind == SM_KIND_FIGHTER) ult_reflet_sword_throwaway(w, e);
        return SM_SOP_NEXT;
    }
    // FighterSpecializer_Brave::lot_critical(fighter) (main+0x855C70), called by Hero's three smash scripts a few frames before their boxes: the critical-hit flag
    // FIGHTER_BRAVE_INSTANCE_WORK_ID_FLAG_CRITICAL_HIT (0x200000E6) is cleared and then raised with the chance 1 / param_critical.rate (8: the game's xorshift word / 2^32 < 1/rate);
    // the script reads it to pick the critical boxes. The sim draws from the world's gameplay stream (claim ult.brave.critical-lot). The game's training-mode exemption and the critical
    // slow-motion / zoom (param_critical critical_frame ...) are not modelled
    if (op == ULT_SOP_FIGHTER && name == crc("FighterSpecializer_Brave::lot_critical")) {
        f32 rate = ult_param_hash(w, e, ult_hash40("param_critical"), ult_hash40("rate"));
        bool hit = rate >= 1.0F && rng_gameplay(w, entity_index(w, e), "brave_critical", (u32)rate) == 0;
        if (sm_dev_env(SM_DEV_ULT_CRIT_FORCE)) hit = true;   // (the recordings sp_brave_crit_* force the game's draw with the probe's @critforce; tests only)
        ult_iflag_set(x, 0xE6, hit);
        return SM_SOP_NEXT;
    }
    // FighterSpecializer_Edge::attack_lw4_ray_check(self) at frame 20 of Sephiroth's down smash: a ray from the sword's tip down raises ATTACK_LW4_WORK_FLAG_IS_HIT_FLOOR (0x21000021) when it meets
    // the floor, and the script takes the bigger plunge boxes (16.5 / 13.5 with the quake) instead of the 10.5 .. 13 sweep (sp_edge_smashes 681; claim ult.edge.lw4-floor). The ray's start and
    // length are guessed: 20 ahead, 10 up, 14 down (one sample, a flat floor).
    if (op == ULT_SOP_FIGHTER && name == crc("FighterSpecializer_Edge::attack_lw4_ray_check")) {
        const Stage *st = world_stage(w);
        f32 px = e->posture.pos.x + (f32)e->posture.facing * 20.0F, py = e->posture.pos.y + 10.0F;
        bool hit = false;
        for (s32 l = 0; st && l < st->nlines && !hit; l++) {
            if (stage_line_absent(st, l)) continue;
            for (s32 sgi = 0; sgi < stage_line_nsegs(st, l); sgi++) {
                Vec2 a = stage_line_vert(st, l, sgi), b = stage_line_vert(st, l, sgi + 1);
                f32 lo = a.x < b.x ? a.x : b.x, hi = a.x < b.x ? b.x : a.x;
                if (px < lo || px > hi || hi == lo) continue;
                f32 d = py - (a.y + (b.y - a.y) * (px - a.x) / (b.x - a.x));
                if (d >= -0.01F && d <= 14.0F) { hit = true; break; }
            }
        }
        (void)ult_wk_set_flag(x, 0x21000021u, hit);
        return SM_SOP_NEXT;
    }
    // JostleModule::set_status(self, bool): the fighter takes part in the jostle (the dashes turn it off: Fox's Illusion passes through; claim ult.acmd.jostle-status)
    if (op == ULT_SOP_FIGHTER && name == crc("JostleModule::set_status")) {
        x->jostle_script_off = v == 0;
        return SM_SOP_NEXT;
    }
    // FighterAreaModuleImpl::enable_fix_jostle_area(self, front, back): the jostle box's margins past the body's nodes (Inkling's Roller: claim ult.inkling.roller-jostle)
    if (op == ULT_SOP_FIGHTER && name == crc("FighterAreaModuleImpl::enable_fix_jostle_area")) {
        x->jfix[0] = ult_arg_num(args, nargs, 1), x->jfix[1] = ult_arg_num(args, nargs, 2), x->jfix_on = 1;
        return SM_SOP_NEXT;
    }
    // FighterAreaModuleImpl::enable_fix_jostle_area_xy(self, front, back, up, down): the same with the box's height too (Byleth's Areadbhar, claim ult.jostle.fix-box)
    if (op == ULT_SOP_FIGHTER && name == crc("FighterAreaModuleImpl::enable_fix_jostle_area_xy")) {
        for (int k = 0; k < 4; k++) x->jfix[k] = ult_arg_num(args, nargs, 1 + k);
        x->jfix_on = 2;
        return SM_SOP_NEXT;
    }
    // FighterAreaModuleImpl::disable_fix_jostle_area(self): the rhombus' own box again
    if (op == ULT_SOP_FIGHTER && name == crc("FighterAreaModuleImpl::disable_fix_jostle_area")) {
        x->jfix_on = 0;
        return SM_SOP_NEXT;
    }
    // macros::FT_CATCH_STOP(self, frames, ?): the catch's own stop of the holder (Kazuya's Demon Slayer: 2 ticks at the catch, 10 before the throw's hit); the holder stands frames - 1 ticks with its
    // motion creeping, as after a hit (sp_demon_dhit 354: hitlag 1 and a step of 1/8 at 355; 410 .. 419: hitlag 9 .. 0 and 1/40 a tick). Claim ult.demon.catch-stop
    if (op == ULT_SOP_FIGHTER && name == crc("macros::FT_CATCH_STOP")) {   // (every holder's throw script: the sword fighters' FT_CATCH_STOP(4, 1) stops them 3 ticks before the throw's hit, sp_marth_nrm_grab 412; claim ult.sword.throw-stop)
        s32 n = (s32)ult_arg_num(args, nargs, 1);
        if (n > 1) {
            x->stop_hit = x->stop_hit_total = n - 1;
            x->stop_frame0 = x->frame;
            x->stop_age = 0;
        }
        return SM_SOP_NEXT;
    }
    // REVERSE_LR: the facing turns (game_escapef on its frame 19: the forward roll faces back from there, the
    // probe's lr at motion frame 18 in edges_roll_mario; the item throws back)
    if (op == ULT_SOP_FIGHTER && name == crc("macros::REVERSE_LR")) {
        // (a hitbox made earlier in this frame's script is placed with the facing before the turn: the game's box for Pyra's and Mythra's back throw, frame 14, stands 11 in front of the turned fighter
        // at the pre-turn side, sp_elight_nrm_grab_b 535; the turn comes at the end of the placement, ult_hit_place; claim ult.w52a.turn-after-box)
        bool fresh = false;
        for (u32 hi = 0; hi < SM_HITBOXES; hi++) fresh |= e->hit.hb[hi].state == SM_HB_NEW;
        if (fresh) x->turn_late = 1;
        else e->posture.facing = -e->posture.facing;
        return SM_SOP_NEXT;
    }
    // KineticModule::change_kinetic(self, type): the air dodge's game_escapeair turns it to FALL on its frame 19
    // (the probe: kinetic type 20 -> 0, the motion energy off)
    if (op == ULT_SOP_KINETIC && name == crc("KineticModule::change_kinetic")) {
        ult_change_kinetic_script(w, e, (s32)v);
        return SM_SOP_NEXT;
    }
    // KineticModule::add_speed(self, &Vector3f{x, y, z}) in a game script (Terry's Power Dunk, game_specialairlw frames 0 .. 2 and 4 on): x to the control energy along the facing, y to the gravity
    // energy, as the lua binding does (claim ult.acmd.add-speed)
    if (op == ULT_SOP_KINETIC && name == crc("KineticModule::add_speed")) {
        f32 vx = 0.0F, vy = 0.0F;
        if (ult_acmd_vec(arg_value(args, nargs, arg_tag(args, nargs, 0) == ULT_ARG_SELF ? 1 : 0), &vx, &vy)) {
            // (a script the motion's update runs comes after the game's energy step of its tick, ours before it: the add waits for this tick's move, ult_kinetic.c kinetics_step; one that a
            // Motion.change runs comes after that step already)
            // (the motion types 18 / 19 take it on the motion energy: Pyra's Flare Jump, claim ult.kinetic.motion-add-speed)
            if (ult_kinetic_add_speed(w, e, vx, vy)) return SM_SOP_NEXT;
            if (x->in_mu) x->kadd[0] += vx * (f32)e->posture.facing, x->kadd[1] += vy;
            else ult_add_speed(e, vx * (f32)e->posture.facing, vy);
        }
        return SM_SOP_NEXT;
    }
    // KineticModule::clear_speed_all(self) and macros::ADD_SPEED_NO_LIMIT(self, x, y) in a game script (Ike's Aether dive, game_specialhi3 frame 0: every speed cleared, then 6 down; sp_ike_ground 821:
    // the dive starts at gravity -6.0; the add is KineticModule::add_speed with the limits left alone, x along the facing; claim ult.acmd.add-speed)
    if (op == ULT_SOP_KINETIC && name == crc("KineticModule::clear_speed_all")) {
        for (int i = 0; i < ULT_KE_COUNT; i++) x->en[i].speed[0] = x->en[i].speed[1] = 0.0F;
        return SM_SOP_NEXT;
    }
    // KineticModule::suspend_energy / resume_energy(self, id) in a game script (Simon's and Richter's down air, game_attackairlw frame 0: the control energy is held, so the sideways speed the
    // script sets at frame 14 (1.6) stays whole through the dive, sp_simon_m_air_d 463 .. 467; claim ult.simon.air-gravity-hold). The same energy-mask bit as the lua native's (ult_lua_nat.c)
    if (op == ULT_SOP_KINETIC && (name == crc("KineticModule::suspend_energy") || name == crc("KineticModule::resume_energy"))) {
        s32 id = (s32)v;
        if (id >= 0 && id < 8) {
            if (name == crc("KineticModule::suspend_energy")) x->en_susp |= (u8)(1u << id);
            else x->en_susp &= (u8)~(1u << id);
        }
        return SM_SOP_NEXT;
    }
    if (op == ULT_SOP_KINETIC && name == crc("macros::SET_SPEED_EX")) {
        f32 sy = ult_arg_num(args, nargs, 2);
        if (arg_tag(args, nargs, 2) == ULT_ARG_LOCAL) {   // (a get_float result: the float's bits in the slot)
            u32 slot = arg_value(args, nargs, 2), bits = th->local[slot < SM_SCRIPT_LOCALS ? slot : 0];
            memcpy(&sy, &bits, sizeof sy);
        }
        // (the game's motion update runs the script after the tick's energy step: the dive starts a tick later; claims ult.edge.air-gravity, ult.lucario.dair-speed, ult.ridley.dair-gravity)
        // (any fighter's down air dive: a SET_SPEED_EX under -1 in ATTACK_AIR; Sonic's (0.9, -4) at frame 16, sp_sonic_nrm_uair_dair 574: claim ult.sonic.dair-dive)
        if (x->in_mu && x->status == UST_ATTACK_AIR && (sy < -1.0F || ((!strcmp(ult_char(w, e)->base.name, "lucario") || !strcmp(ult_char(w, e)->base.name, "trail")) && ult_arg_num(args, nargs, 1) == 0.0F))) {   // (Sora's down air: the 1.2 of frame 2 shows at once, sp_trail_nrm_dair 457; claim ult.trail.dair-speed)
            x->kadd[0] = 1.0e30F;
            x->kadd[1] = sy;
            x->sf[ULT_WK_SFLT - 1] = 0.0F;
            // (Simon's and Richter's down air sets the sideways speed in the same call: it waits with the y, in the last status float, which no aerial of theirs reads)
            // (Min Min's down air sets 0.9 with its -4 at frame 14 the same way, sp_tantan_nrm_w46b_dair 484; claim ult.tantan.dair-gravity)
            if (simon_whip(w, e) || ult_arg_num(args, nargs, 1) != 0.0F) x->kadd[0] = -1.0e30F, x->sf[ULT_WK_SFLT - 1] = ult_arg_num(args, nargs, 1) * (f32)e->posture.facing;
            return SM_SOP_NEXT;
        }
        ult_set_main_speed(e, ult_arg_num(args, nargs, 1) * (f32)e->posture.facing, sy);
        return SM_SOP_NEXT;
    }
    // macros::SET_SPEED(self, x, y): the main speed as SET_SPEED_EX's, x along the facing (Diddy's Monkey Flip kick off, game_specialsstickattack2 frame 0: (-1.5, 2.5), so +1.5 facing left
    // and 2.5 up in sp_diddy_s_kick 612; the only user of the macro). Claim ult.diddy.cling-attack
    if (op == ULT_SOP_KINETIC && name == crc("macros::SET_SPEED")) {
        ult_set_main_speed(e, ult_arg_num(args, nargs, 1) * (f32)e->posture.facing, ult_arg_num(args, nargs, 2));
        return SM_SOP_NEXT;
    }
    if (op == ULT_SOP_KINETIC && name == crc("macros::ADD_SPEED_NO_LIMIT")) {
        f32 ax = ult_arg_num(args, nargs, 1) * (f32)e->posture.facing, ay = ult_arg_num(args, nargs, 2);
        if (x->in_mu) x->kadd[0] += ax, x->kadd[1] += ay;
        else ult_add_speed(e, ax, ay);
        return SM_SOP_NEXT;
    }
    // notify_event_msc_cmd!(self, 0x1f5b14bb65, FIGHTER_ROCKMAN_ARM_*, FIGHTER_ROCKMAN_ARMFORM_*, frames): Mega Man's arm form (ult_ft_rockman_art_buster.inc)
    if (op == ULT_SOP_FIGHTER && name == crc("notify_event_msc_cmd!") && v == 0x5b14bb65u && arg_tag(args, nargs, 1) == ULT_ARG_HASH40) {
        ult_rb_arm_notify(w, e, arg_value(args, nargs, 2), arg_value(args, nargs, 3), arg_value(args, nargs, 4));
        return SM_SOP_NEXT;
    }
    // notify_event_msc_cmd!(self, 0x2d51fcdb09 / 0x2b7cb92b79, FIGHTER_BAYONETTA_SHOOTING_SLOT_*, b, b, b, shots[, rounds, hold, tail, b]): Bayonetta's guns armed for Bullet Arts (ult_ft_bayonetta_guns.c)
    if (op == ULT_SOP_FIGHTER && name == crc("notify_event_msc_cmd!") && arg_tag(args, nargs, 1) == ULT_ARG_HASH40 && (v == 0x51fcdb09u || v == 0x7cb92b79u) &&
        ult_bayo_guns_notify(w, e, v, arg_value(args, nargs, 2), arg_value(args, nargs, 6), arg_value(args, nargs, 7), arg_value(args, nargs, 8), arg_value(args, nargs, 9)))
        return SM_SOP_NEXT;
    // notify_event_msc_cmd!(self, 0x25fd66ecef, frames, _, end): Bayonetta's suit to the Wicked Weave and back (her smashes' expression scripts; ult_ft_bayonetta_guns.c)
    if (op == ULT_SOP_FIGHTER && name == crc("notify_event_msc_cmd!") && arg_tag(args, nargs, 1) == ULT_ARG_HASH40 && v == 0xfd66ecefu &&
        ult_bayo_summon_notify(w, e, v, arg_value(args, nargs, 2), arg_value(args, nargs, 4)))
        return SM_SOP_NEXT;
    // notify_event_msc_cmd!(self, 0x2127e37c07, GROUND_CLIFF_CHECK_KIND_*): the slide's game_escapeairslide
    // turns the ledge check on (frame 24 for Mario); only the air dodge reads it (ult_attack.c EA_CLIFF)
    if (op == ULT_SOP_FIGHTER && name == crc("notify_event_msc_cmd!") && x->status == UST_ESCAPE_AIR &&
        arg_tag(args, nargs, 1) == ULT_ARG_HASH40 && v == 0x27e37c07u) {
        ult_sflag_set(x, 0x1E, true);
        return SM_SOP_NEXT;
    }
    // the same command in any other status sets the ledge check's kind for the status: ALWAYS (1), ALWAYS_BOTH_SIDES (2), ALWAYS_BACK (5) and _BOTH_SIDES_NEAR (6) catch a ledge without the fall
    // ON_DROP wants (Captain's Raptor Boost in the air, sp_captain_air 599: the status 117 at the ledge with the speed y 0; claim ult.cliff.check-kind). The kind rides a status work flag no script names.
    if (op == ULT_SOP_FIGHTER && name == crc("notify_event_msc_cmd!") && arg_tag(args, nargs, 1) == ULT_ARG_HASH40 && v == 0x27e37c07u) {
        u32 kind = arg_value(args, nargs, 2);
        s32 cw = 0;
        (void)ult_wk_get_int(x, ULT_WK_CLIFF, &cw);
        (void)ult_wk_set_int(x, ULT_WK_CLIFF, (cw & ~1) | ((kind == 1 || kind == 2 || kind == 5 || kind == 6) ? 1 : 0));
        return SM_SOP_NEXT;
    }
    if (op == ULT_SOP_TRANSITION && (name == crc("WorkModule::enable_transition_term") ||
                                     name == crc("WorkModule::unable_transition_term"))) {
        // FIGHTER_STATUS_TRANSITION_TERM_ID_* (0x1E000000 | n); a forbidden term stays off (the dash dance's DASH_TO_RUN after a flipped stick: the dash motion's script enables it at frame 12, claim ult.dash.no-run)
        if (name != crc("WorkModule::enable_transition_term") || !ult_term_script_blocked(x, v & 0xFFFFFF)) ult_term_set(x, v & 0xFFFFFF, name == crc("WorkModule::enable_transition_term"));
        return SM_SOP_NEXT;
    }
    // (Mario's / Dr. Mario's up special tests FLAG_CAPPY, which the game sets by an RNG draw whose result the trace shows and ours does not repeat: that condition
    // stays "taken as false", sp_mario_up; claim ult.acmd.is-flag)
    bool cappy = !strcmp(ult_char(w, e)->base.name, "mario") || !strcmp(ult_char(w, e)->base.name, "mariod");
    if (op == ULT_SOP_IF && name == crc("WorkModule::is_flag") && nargs >= 3 &&
        !(cappy && arg_value(args, nargs, arg_tag(args, nargs, 0) == ULT_ARG_SELF ? 1 : 0) == 0x21000012u)) {
        // if WorkModule::is_flag(self, flag) [== b], for FIGHTER_ROCKMAN_STATUS_SPECIAL_N_WORK_ID_FLAG_ALREADY_EXIST_METALBLADE (it gates the blade's generate); the other flags stay
        // untested (taken as false): Mario's up special tests FLAG_CAPPY, set by an RNG draw the traces' result of which ours does not repeat (claim ult.acmd.is-flag)
        u32 flags = args[2], cmp = (flags >> 8) & 0xFF, npairs = (nargs - 3) / 2;
        u32 k0 = arg_tag(args, nargs, 0) == ULT_ARG_SELF ? 1 : 0;
        bool fv = false, rhs = npairs >= 2 + k0 ? arg_value(args, nargs, npairs - 1) != 0 : false;
        (void)ult_wk_get_flag(x, arg_value(args, nargs, k0), &fv);
        bool t = cmp == ULT_CMP_NONE ? fv : cmp == ULT_CMP_EQ ? fv == rhs : cmp == ULT_CMP_NE ? fv != rhs : fv;
        if (flags & 1) t = !t;
        return t || target == ULT_NO_TARGET ? SM_SOP_NEXT : target;
    }
    // macros::IS_FIGHTER_STATUS_KIND(self, kind) and macros::IS_EXIST_ARTICLE(self, id): the fighter's status is that one / its article is out (claim ult.acmd.status-kind)
    // FighterSpecializer_Snake::is_constraint_article(self, article, target): the article is still in his hand (the throw's script lets the grenade go only then; ult_article_tier1.inc)
    if (op == ULT_SOP_IF && nargs >= 3 && (name == crc("macros::IS_FIGHTER_STATUS_KIND") || name == crc("macros::IS_EXIST_ARTICLE") || name == crc("macros::IS_GENERATABLE_ARTICLE") || name == crc("FighterSpecializer_Snake::is_constraint_article"))) {
        u32 flags = args[2], k0 = arg_tag(args, nargs, 0) == ULT_ARG_SELF ? 1 : 0, npairs = (nargs - 3) / 2;
        if (npairs >= 1 + k0) {
            u32 v = arg_value(args, nargs, k0);
            bool t = name == crc("macros::IS_FIGHTER_STATUS_KIND") ? (u32)ult_cext(e)->status == v
                     : name == crc("macros::IS_EXIST_ARTICLE") ? ult_article_exists(w, e, (s32)v) : name == crc("macros::IS_GENERATABLE_ARTICLE") ? !ult_article_exists(w, e, (s32)v) : ult_article_constrained(w, e, (s32)v);
            if (flags & 1) t = !t;
            return t || target == ULT_NO_TARGET ? SM_SOP_NEXT : target;
        }
    }
    // get_value_float(self, SO_VAR_FLOAT_LR) <cmp> k: the facing (Cloud's Cross Slash picks its box offsets by the side he faces: -1 left; claim ult.acmd.value-lr)
    if (op == ULT_SOP_IF && name == crc("get_value_float") && nargs >= 3) {
        u32 flags = args[2], cmp = (flags >> 8) & 0xFF, k0 = arg_tag(args, nargs, 0) == ULT_ARG_SELF ? 1 : 0, npairs = (nargs - 3) / 2;
        if (npairs >= 2 + k0 && arg_value(args, nargs, k0) == 0) {
            f32 lr = (f32)e->posture.facing, rhs = ult_arg_num(args, nargs, npairs - 1);
            bool t = cmp == ULT_CMP_LT ? lr < rhs : cmp == ULT_CMP_LE ? lr <= rhs : cmp == ULT_CMP_GT ? lr > rhs : cmp == ULT_CMP_GE ? lr >= rhs : cmp == ULT_CMP_EQ ? lr == rhs : cmp == ULT_CMP_NE ? lr != rhs : lr != 0.0F;
            if (flags & 1) t = !t;
            return t || target == ULT_NO_TARGET ? SM_SOP_NEXT : target;
        }
    }
    // WorkModule::get_int / get_int64(self, id) <cmp> k: a work int against a constant (Dolly's Fire Wave picks its rate by FIGHTER_DOLLY_STRENGTH_W; claim ult.acmd.work-int-test)
    if (op == ULT_SOP_IF && (name == crc("WorkModule::get_int64") || name == crc("WorkModule::get_int")) && nargs >= 3) {
        u32 flags = args[2], cmp = (flags >> 8) & 0xFF, k0 = arg_tag(args, nargs, 0) == ULT_ARG_SELF ? 1 : 0, npairs = (nargs - 3) / 2;
        s32 cur = 0;
        if (npairs >= 2 + k0 && script_get_int(w, e, arg_value(args, nargs, k0), &cur)) {
            s32 rhs = (s32)arg_value(args, nargs, npairs - 1);
            bool t = cmp == ULT_CMP_LT ? cur < rhs : cmp == ULT_CMP_LE ? cur <= rhs : cmp == ULT_CMP_GT ? cur > rhs : cmp == ULT_CMP_GE ? cur >= rhs : cmp == ULT_CMP_EQ ? cur == rhs : cmp == ULT_CMP_NE ? cur != rhs : cur != 0;
            if (flags & 1) t = !t;
            return t || target == ULT_NO_TARGET ? SM_SOP_NEXT : target;
        }
    }
    // WorkModule::get_float(self, id) <cmp> k: a work float against a constant (Robin's second jab opens its combo only while 0.1 < the Arcfire tome's points,
    // FIGHTER_REFLET_INSTANCE_WORK_ID_FLOAT_SPECIAL_S_CURRENT_POINT; with no test here the branch was never taken and the third jab never came, jab_whiff_reflet 442; claim ult.reflet.jab-tome)
    if (op == ULT_SOP_IF && name == crc("WorkModule::get_float") && nargs >= 3) {
        u32 flags = args[2], cmp = (flags >> 8) & 0xFF, k0 = arg_tag(args, nargs, 0) == ULT_ARG_SELF ? 1 : 0, npairs = (nargs - 3) / 2;
        f32 cur = 0.0F;
        if (npairs >= 2 + k0 && ult_wk_get_float(ult_cext(e), arg_value(args, nargs, k0), &cur)) {
            f32 rhs = ult_arg_num(args, nargs, npairs - 1);
            bool t = cmp == ULT_CMP_LT ? cur < rhs : cmp == ULT_CMP_LE ? cur <= rhs : cmp == ULT_CMP_GT ? cur > rhs : cmp == ULT_CMP_GE ? cur >= rhs : cmp == ULT_CMP_EQ ? cur == rhs : cmp == ULT_CMP_NE ? cur != rhs : cur != 0.0F;
            if (flags & 1) t = !t;
            return t || target == ULT_NO_TARGET ? SM_SOP_NEXT : target;
        }
    }
    // KineticModule::get_sum_speed_x / _y(self, attribute) <cmp> k: the summed speed of this record (Pyra's and Mythra's neutral specials pick their boxes by the fall speed in the air: <= -0.4 is the
    // diving set; claim ult.eflame.fall-boxes). ref: lua_bind KineticModule::get_sum_speed_y
    if (op == ULT_SOP_IF && nargs >= 3 && (name == crc("KineticModule::get_sum_speed_y") || name == crc("KineticModule::get_sum_speed_x"))) {
        u32 flags = args[2], cmp = (flags >> 8) & 0xFF, k0 = arg_tag(args, nargs, 0) == ULT_ARG_SELF ? 1 : 0, npairs = (nargs - 3) / 2;
        if (npairs >= 2 + k0) {
            f32 s[2], cur, rhs = ult_arg_num(args, nargs, npairs - 1);
            ult_sum_speed(e, s);
            cur = name == crc("KineticModule::get_sum_speed_y") ? s[1] : s[0];
            bool t = cmp == ULT_CMP_LT ? cur < rhs : cmp == ULT_CMP_LE ? cur <= rhs : cmp == ULT_CMP_GT ? cur > rhs : cmp == ULT_CMP_GE ? cur >= rhs : cmp == ULT_CMP_EQ ? cur == rhs : cmp == ULT_CMP_NE ? cur != rhs : cur != 0.0F;
            if (flags & 1) t = !t;
            return t || target == ULT_NO_TARGET ? SM_SOP_NEXT : target;
        }
    }
    // DamageModule::damage(self, 0) <cmp> k: the fighter's percent (Link's forward smash makes its sword beam only at 0 percent: game_attacks4 frame 15 asks `damage <= 0`; claim ult.w48f.link-swordbeam).
    // ref: lua_bind DamageModule::damage
    if (op == ULT_SOP_IF && nargs >= 3 && name == crc("DamageModule::damage")) {
        u32 flags = args[2], cmp = (flags >> 8) & 0xFF;
        f32 cur = e->fighter.percent, rhs = ult_arg_num(args, nargs, (nargs - 3) / 2 - 1);
        bool t = cmp == ULT_CMP_LT ? cur < rhs : cmp == ULT_CMP_LE ? cur <= rhs : cmp == ULT_CMP_GT ? cur > rhs : cmp == ULT_CMP_GE ? cur >= rhs : cmp == ULT_CMP_EQ ? cur == rhs : cmp == ULT_CMP_NE ? cur != rhs : cur != 0.0F;
        if (flags & 1) t = !t;
        return t || target == ULT_NO_TARGET ? SM_SOP_NEXT : target;
    }
    if (op == ULT_SOP_IF) {
        // a condition the movement aspect doesn't evaluate: taken as false
        if (sim_warn_once(w, (11u << 24) | (name & 0xFFFFFF)))
            fprintf(stderr, "ultimate: script condition %08x not evaluated\n", name);
        return target != ULT_NO_TARGET ? target : SM_SOP_NEXT;
    }
    return SM_SOP_NEXT;   // hitboxes, effects and the rest belong to later aspects
}

// --- motion -------------------------------------------------------------------------------------------------

// The fighter whose hit Sora's Counterattack took (TRAIL_REBOUND) plays the line its list leaves without an animation, trail_special_lw_backward (_air_), from Sora's list as a held
// fighter does its holder's (add_thrown_alts' rule): the clip's Trans is the slide back (Fox -10.9 in sp_trail_counter 355 .. 378; claim ult.trail.counter). The Sora is the one
// INT_TRAIL_REBOUND_OBJECT_ID names (status_TrailRebound's main links to it)
static s32 s_trail_rebound_st = -1;
static u32 s_trail_rebound_wid;
s32 ult_trail_rebound_status(void)
{
    if (s_trail_rebound_st < 0) {   // (the lua constants, once they are loaded)
        bool ok, ok2;
        const s32 s = (s32)ult_lua_cval("FIGHTER_STATUS_KIND_TRAIL_REBOUND", &ok);
        s_trail_rebound_wid = ult_lua_cval("FIGHTER_INSTANCE_WORK_ID_INT_TRAIL_REBOUND_OBJECT_ID", &ok2);
        if (ok && ok2) s_trail_rebound_st = s;
    }
    return s_trail_rebound_st;
}
static CharId trail_rebound_holder(const World *w, const UltExt *x)
{
    const s32 st = ult_trail_rebound_status();
    s32 id = 0;
    if (st < 0 || x->status != st || !ult_wk_get_int(x, s_trail_rebound_wid, &id)) return (CharId)0xFFFF;
    const s32 i = (s32)((u32)id - 0x50000001u);
    return i >= 0 && i < w->nentities && w->entities[i].kind == SM_KIND_FIGHTER ? w->entities[i].fighter.chr : (CharId)0xFFFF;
}

const UltMotionDef *ult_motion_def(const World *w, const Entity *e, s32 motion)
{
    const UltChar *c = ult_char(w, e);
    if (c->nalt) {
        const UltExt *x = (const UltExt *)e->game_ext;
        const CharId tr = trail_rebound_holder(w, x);
        if (tr != (CharId)0xFFFF)
            for (u32 i = 0; i < c->nalt; i++)
                if (c->alt[i].idx == motion && c->alt[i].thrower == tr) return &c->alt[i].def;
        if ((x->status == UST_THROWN || ult_special_victim(x->status) || x->status == UST_CAPTURE_PULLED || x->status == UST_CAPTURE_WAIT || x->status == UST_CAPTURE_DAMAGE) && x->captured_by >= 0 && x->captured_by < w->nentities) {
            CharId th = w->entities[x->captured_by].fighter.chr;
            for (u32 i = 0; i < c->nalt; i++)
                if (c->alt[i].idx == motion && c->alt[i].thrower == th) return &c->alt[i].def;
        }
    }
    return motion >= 0 && (u32)motion < c->nmotions ? &c->motions[motion] : NULL;
}

f32 ult_anim_snap(f32 frame)
{
    f32 nf = (f32)(s32)(frame + 0.5F);
    return frame >= 0.0F && frame - nf < 0.01F && nf - frame < 0.01F ? nf : frame;
}

Vec3 ult_trans_at(const World *w, const Entity *e, s32 motion, f32 frame)
{
    const UltChar *c = ult_char(w, e);
    const UltMotionDef *m = ult_motion_def(w, e, motion);
    Vec3 r = v3(0.0F, 0.0F, 0.0F);
    if (!m || !m->clip || c->trans < 0) return r;
    // The game samples the root motion at a whole frame when the frame is within 0.01 of one (claim ult.motion.trans-frame-snap): a run's step ends at 20.0 when the motion reached 20.0026,
    // the brake that follows starts from the whole frame, and its first stop speed is the whole step to the next one (sp_brave_crit_f 330 / 331, sp_younglink_spinhit 326 / 327)
    frame = ult_anim_snap(frame);
    const Clip *cl = world_clip(w, m->clip);
    const AnimTrack *t;
    if ((t = anim_find_track(cl, (u16)c->trans, SM_CH_TRA_X))) r.x = anim_track_eval(t, frame);
    if ((t = anim_find_track(cl, (u16)c->trans, SM_CH_TRA_Y))) r.y = anim_track_eval(t, frame);
    if ((t = anim_find_track(cl, (u16)c->trans, SM_CH_TRA_Z))) r.z = anim_track_eval(t, frame);
    return r;
}

// The thread stopped at pc is blocked on the script's first wait, and that wait is a relative one (the words before it are calls and flow ops, no other wait): the entry-tick rule of
// ult.acmd.entry-wait applies (a wait(1) first, or after the calls of a status's start such as Tatsumaki's xlu nodes).
static bool entry_first_wait_rel(const Script *sc, u32 pc)
{
    u32 i = 0;
    bool seen = false;
    while (i < pc && i < sc->nwords) {
        u32 hdr = sc->words[i];
        u32 op = SM_SCRIPT_OP(hdr);
        if (op == SOP_WAIT_ABS || op == SOP_WAIT_LOOP || op == SOP_YIELD) return false;
        if (op == SOP_WAIT_REL) {
            if (seen) return false;
            seen = true;
        }
        i += 1 + SM_SCRIPT_NARGS(hdr);
    }
    return seen && i == pc;
}

// ref: MotionAnimcmdModule::call_script_single(boma, category, hash40, frame): the fighter's own game script of that name, run once on a thread of its own from its first command
// (Piranha Plant's SPECIAL_LW_BITE makes the bite's hitbox so, claim ult.acmd.call-script-single). Only the game category (ANIMCMD_GAME) is run; a script that waits is cut off at the wait.
static s32 own_script_index(const UltChar *c, u32 category, u64 hash)
{
    for (u32 i = 0; c && i < c->nascripts; i++)
        if (c->ascripts[i].agent == c->own_agent && c->ascripts[i].name == hash && c->ascripts[i].category == category) return (s32)i;
    return -1;
}
static ScriptId own_script(const UltChar *c, u32 category, u64 hash)
{
    s32 i = own_script_index(c, category, hash);
    return i >= 0 ? c->ascripts[i].script : 0;
}

// The fighter's own effect script by name (the presentation's: Sephiroth's wing flare, ult_vfx.c), NULL none
const Script *ult_own_effect_script(const World *w, const Entity *e, u64 hash)
{
    s32 i = own_script_index(ult_char(w, e), ULT_CAT_EFFECT, hash);
    return i >= 0 ? ult_own_script_at(w, e, (u32)i + 1u) : NULL;
}

const Script *ult_own_script_at(const World *w, const Entity *e, u32 index1)
{
    const UltChar *c = ult_char(w, e);
    return c && index1 >= 1 && index1 <= c->nascripts ? world_script(w, c->ascripts[index1 - 1].script) : NULL;
}

// VisibilityModule::set_int64(set, option): the option index of the fighter's set (UltExt.vis_sel, 0 its reset option). Status changes do not reset it: the scripts
// set the reset option back themselves (Samus's game_escapef: body_sphere at 2, body_normal at 23).
void (*ult_vis_census_fn)(const World *w, const Entity *e, u64 set, u64 option, int found);

// A set's option changed (PT-U-UI): Shulk's Monado drawn or put away moves his art's colour with it (ult_shulk_sword). Reads the sets only.
static u64 vis_option(const UltChar *c, const UltExt *x, u32 k)
{
    const u32 o = x->vis_sel[k] ? x->vis_sel[k] - 1u : c->vis_reset[k];
    return o < c->vis_nopt[k] ? c->vis_opt[k][o] : 0;
}
// The option set `set` shows now (0: no such set)
u64 ult_vis_option(const World *w, const Entity *e, u64 set)
{
    const UltChar *c = ult_char(w, e);
    if (!c || e->kind != SM_KIND_FIGHTER) return 0;
    for (u32 k = 0; k < c->nvis; k++)
        if (c->vis_set[k] == set) return vis_option(c, ult_cext(e), k);
    return 0;
}
static void vis_changed(World *w, Entity *e, u32 k, u64 was)
{
    const UltChar *c = ult_char(w, e);
    if (strcmp(c->base.name, "shulk") || c->vis_set[k] != ult_h40("body")) return;
    const u64 now = vis_option(c, ult_cext(e), k);
    if (now == was) return;
    if (now == ult_h40("body_monad_hand")) ult_shulk_sword(w, e, true);
    else if (now == ult_h40("body_monad_behind")) ult_shulk_sword(w, e, false);
}

// Set `k` was picked: it now stands over every set that shares a node with it (UltExt.vis_late)
static void vis_late(const UltChar *c, UltExt *x, u32 k)
{
    x->vis_late = (u16)(x->vis_late | (1u << k));
    for (u32 j = 0; j < c->nvis; j++) {
        bool share = false;
        for (u32 a = c->vis_first[k][0]; j != k && !share && a < (u32)c->vis_first[k][c->vis_nopt[k] - 1] + c->vis_n[k][c->vis_nopt[k] - 1]; a++)
            for (u32 b = c->vis_first[j][0]; !share && b < (u32)c->vis_first[j][c->vis_nopt[j] - 1] + c->vis_n[j][c->vis_nopt[j] - 1]; b++)
                share = c->vis_node[a] == c->vis_node[b] && c->vis_node[a] != 0x07fb997a80ULL;   // ('invalid': the hide options' placeholder)
        if (share) x->vis_late = (u16)(x->vis_late & ~(1u << j));
    }
}

void ult_vis_set_int64(World *w, Entity *e, u64 set, u64 option)
{
    const UltChar *c = ult_char(w, e);
    if (!c || e->kind != SM_KIND_FIGHTER) return;
    for (u32 k = 0; k < c->nvis; k++) {
        if (c->vis_set[k] != set) continue;
        int found = 1;
        const u64 was = vis_option(c, ult_cext(e), k);
        for (u32 o = 0; o < c->vis_nopt[k]; o++)
            if (c->vis_opt[k][o] == option) ult_ext(e)->vis_sel[k] = (u8)(o + 1), found = 2;
        if (found == 2) vis_late(c, ult_ext(e), k);
        vis_changed(w, e, k, was);
        if (ult_vis_census_fn) ult_vis_census_fn(w, e, set, option, found);
        return;
    }
    if (ult_vis_census_fn) ult_vis_census_fn(w, e, set, option, 0);
}

// VisibilityModule::set_status_default_int64(set, option) / reset_status_default_int64(set): the option the set returns to when the status changes (the set's reset option
// by default; reset puts it back). The call picks the option now too: the scripts that make it (Pit's bow, Mr. Game & Watch's poses, the Villager's pocket item) are the
// status's own state. set_default_int64(set) / set_default_all: the set goes to its status default now.
void ult_vis_status_default(World *w, Entity *e, u64 set, u64 option, bool reset)
{
    const UltChar *c = ult_char(w, e);
    if (!c || e->kind != SM_KIND_FIGHTER) return;
    for (u32 k = 0; k < c->nvis; k++) {
        if (c->vis_set[k] != set) continue;
        if (reset) { ult_ext(e)->vis_def[k] = 0; return; }
        const u64 was = vis_option(c, ult_cext(e), k);
        for (u32 o = 0; o < c->vis_nopt[k]; o++)
            if (c->vis_opt[k][o] == option) ult_ext(e)->vis_def[k] = ult_ext(e)->vis_sel[k] = (u8)(o + 1);
        vis_changed(w, e, k, was);
        return;
    }
}

// The Links hold an item with the shield on the back: while one is in the hand the "shield" set's status default is shield_back, so a status change (the bomb's
// pull, an item pickup, into WAIT, WALK, a jump ...) keeps it there; once the hand is empty a status change brings the shield back to the arm. The item code that
// does it in the game is native (not lifted); lua2cpp_common's Roulette main shows the rule, set_status_default(shield, shield_back) for Link, Toon Link and Young
// Link right after its own Item::pickup, and the game holds the bomb in WAIT with the shield on the back (pt_link_bomb_look 420) while a hit out of the bow's
// draw (sword and shield on the back) stands in WAIT with both back in place (claim ult.link.item-shield-back). Called at every status change, before the defaults apply.
static void link_item_shield(World *w, Entity *e)
{
    const UltChar *c = ult_char(w, e);
    if (!c || e->kind != SM_KIND_FIGHTER || (strcmp(c->base.name, "link") && strcmp(c->base.name, "toonlink") && strcmp(c->base.name, "younglink"))) return;
    static u64 k_set, k_back;
    if (!k_set) k_set = ult_h40("shield"), k_back = ult_h40("shield_back");
    for (u32 k = 0; k < c->nvis; k++) {
        if (c->vis_set[k] != k_set) continue;
        for (u32 o = 0; o < c->vis_nopt[k]; o++) {
            if (c->vis_opt[k][o] != k_back) continue;
            UltExt *x = ult_ext(e);
            if (x->holds_item) x->vis_def[k] = (u8)(o + 1);
            else if (x->vis_def[k] == (u8)(o + 1)) x->vis_def[k] = 0;   // (the statuses that want it there set it again in their main: AIR_LASSO_*)
            return;
        }
        return;
    }
}

void ult_vis_keep(World *w, Entity *e, const u8 *sel, const u8 *def)
{
    const UltChar *c = ult_char(w, e);
    if (!c || e->kind != SM_KIND_FIGHTER) return;
    UltExt *x = ult_ext(e);
    for (u32 k = 0; k < c->nvis; k++)
        if (x->vis_def[k] == def[k]) {
            const u64 was = vis_option(c, x, k);
            x->vis_sel[k] = sel[k];
            vis_changed(w, e, k, was);
        }
}

void ult_vis_apply_default(World *w, Entity *e, u64 set, bool all)
{
    const UltChar *c = ult_char(w, e);
    if (!c || e->kind != SM_KIND_FIGHTER) return;
    UltExt *x = ult_ext(e);
    for (u32 k = 0; k < c->nvis; k++)
        if (all || c->vis_set[k] == set) {
            const u64 was = vis_option(c, x, k);
            x->vis_sel[k] = x->vis_def[k];
            vis_changed(w, e, k, was);
        }
}

// VisibilityModule::set_whole(on): the whole model off or on. The game keeps it across status changes; the code that hides a fighter shows it again itself, in the
// status's end or exit (Sheik's Vanish: SPECIAL_HI_MOVE main hides, its exit and SPECIAL_HI_END's end show; the common dead status hides, rebirth shows;
// lua2cpp_common's Standby, the gimmicks and the captures hide in their init and show in their end). Scripts' calls: see script_flow (SM_ULT_SCRIPTVIS).
void ult_vis_set_whole(Entity *e, bool on)
{
    if (e->kind == SM_KIND_FIGHTER) ult_ext(e)->vis_off = on ? 0 : 1;
}

void ult_call_script_single(World *w, Entity *e, u64 hash)
{
    ult_call_script_single_cat(w, e, 0, hash);
}

// The other categories (claim ult.acmd.call-script-single-categories): ANIMCMD_SOUND runs the fighter's sound script of that name once on the sound thread's rules (it only emits:
// ult_sound.h), the motion's own sound thread put back after; ANIMCMD_EFFECT is the presentation's (the sim never runs an effect script): its name and a count are kept for
// ult_vfx.c to run it. ANIMCMD_EXPRESSION (the face, the controller's rumble) is not run.
void ult_call_script_single_cat(World *w, Entity *e, s32 category, u64 hash)
{
    UltExt *x = ult_ext(e);
    if (category == ULT_CAT_EFFECT) {
        s32 i = own_script_index(ult_char(w, e), ULT_CAT_EFFECT, hash);
        if (i < 0 || i >= 0xFFFF) return;
        x->fx_call = (u16)(i + 1);
        x->fx_call_serial++;
        return;
    }
    if (category != ULT_CAT_GAME && category != ULT_CAT_SOUND) return;
    ScriptId s = own_script(ult_char(w, e), (u32)category, hash);
    if (!s) return;
    if (category == ULT_CAT_SOUND) {
        ScriptThread keep = e->scripts[ULT_SOUND_THREAD];
        script_start(&e->scripts[ULT_SOUND_THREAD], s, 1.0F, x->frame, false);
        script_step(w, e, &e->scripts[ULT_SOUND_THREAD], 1.0F, x->frame);
        e->scripts[ULT_SOUND_THREAD] = keep;
        return;
    }
    ScriptThread th;
    memset(&th, 0, sizeof th);
    script_start(&th, s, 1.0F, x->frame, false);
    script_step(w, e, &th, 1.0F, x->frame);
}

// ref: app::lua_bind::MotionModule__change_motion_impl — the motion from `frame` at `rate`, its game
// script started (and run up to that frame). A motion set during a tick's exec is not advanced
// in that tick (the probe shows frame 0 on its first record).
// Luigi's grab, facing left, plays its own motions (catch_l, catch_pull_l, catch_wait_l, catch_attack_l, throw_f_l / _b_l / _hi_l / _lw_l), whichever the status code names; the list flags them
// `turn`, but the game shows them at the facing (wave 53d, claim ult.w53d.luigi-grab-motions: sp_luigi_w53d_grab_f / _b / _u / _d record the _l names in all four throws; only the left
// facing is recorded and the game's selection rule is not known: facing right keeps the plain names). The air grab is the same (PB-T-TETHER: sp_luigi_tether_hi / _lo / _atk record
// air_catch_l for AIR_LASSO facing left; air_catch_landing_l, its landing, is listed beside it; claim ult.luigi.air-catch-motion)
static const char *const kLuigiGrab[] = { "catch", "catch_dash", "catch_pull", "catch_wait", "catch_attack", "throw_f", "throw_b", "throw_hi", "throw_lw", "air_catch", "air_catch_landing" };
#define LUIGI_GRAB_N ((u32)(sizeof kLuigiGrab / sizeof kLuigiGrab[0]))
static u64 luigi_grab_hash(u32 i, bool alias)
{
    static u64 base[LUIGI_GRAB_N], al[LUIGI_GRAB_N];
    static bool init;
    if (!init) {
        for (u32 k = 0; k < LUIGI_GRAB_N; k++) {
            char nm[32];
            snprintf(nm, sizeof nm, "%s_l", kLuigiGrab[k]);
            base[k] = ult_h40(kLuigiGrab[k]);
            al[k] = ult_h40(nm);
        }
        init = true;
    }
    return alias ? al[i] : base[i];
}
static u64 luigi_grab_motion(const UltChar *c, u64 kind, s32 facing)
{
    if (facing >= 0 || strcmp(c->base.name, "luigi")) return kind;
    for (u32 i = 0; i < LUIGI_GRAB_N; i++)
        if (kind == luigi_grab_hash(i, false) && ult_motion_index(c, luigi_grab_hash(i, true)) >= 0) return luigi_grab_hash(i, true);
    return kind;
}
bool ult_luigi_grab_alias(const UltChar *c, u64 kind)
{
    if (strcmp(c->base.name, "luigi")) return false;
    for (u32 i = 0; i < LUIGI_GRAB_N; i++)
        if (kind == luigi_grab_hash(i, true)) return true;
    return false;
}

// Set by ult_change_motion_inherit for the length of its call (no state: nothing reads it after the call returns): a swap of situation, and any inherit
static bool s_inherit_call, s_inherit_any;

void ult_change_motion_inherit(World *w, Entity *e, u64 kind, f32 frame, f32 rate)
{
    // (a swap between the situations only: the inherits inside one situation replay their past, sp_shulk_vision_hit_b 353. Both ways: Little Mac's KO Punch leaving the floor at its frame 10 keeps
    // the ground script's 35.0 box to frame 12 and skips the air script's frame-9 boxes, sp_littlemac_ko_keep 1710; claim ult.acmd.inherit-skip-takeoff)
    s_inherit_call = ult_cext(e)->prev_sit != (u8)e->situation;
    s_inherit_any = true;
    ult_change_motion(w, e, kind, frame, rate);
    s_inherit_call = s_inherit_any = false;
}

void ult_change_motion(World *w, Entity *e, u64 kind, f32 frame, f32 rate)
{
    UltExt *x = ult_ext(e);
    kind = luigi_grab_motion(ult_char(w, e), kind, e->posture.facing);
    if (ult_char(w, e)->base.kind == 58) kind = ult_cloud_limit_motion(e, kind);   // (Cloud, ULT_KIND_CLOUD; Limit Break: the specials' "_lb" motions, ult_meters.c)
    s32 idx = ult_motion_index(ult_char(w, e), kind);
    // Meta Knight's Mach Tornado: the start motions' effect scripts (effect_specialnstart / effect_specialairnstart) set SPECIAL_N_SPIN_WORK_INT_EFFECT_START_FRAME (0x1100000D) to 10
    // at their frame 0, and the status's main calls the tornado's effect script (0x133e36eb03: metaknight_tornado) at the status frame before it. The sim runs no effect scripts, so it
    // makes that set here: left at the main's -1, the tornado never showed (PT1219 playtest; claim ult.metaknight.tornado-effect)
    if (kind == ult_h40("special_n_start") || kind == ult_h40("special_air_n_start"))
        if (!strcmp(ult_char(w, e)->base.name, "metaknight")) (void)ult_wk_set_int(x, 0x1100000Du, 10);
    if (idx < 0 && e->fighter.role == SM_BODY_COMPANION && ult_is_tico(w, e)) {   // (Luma: the common statuses' motions under its own names, else it keeps its motion)
        kind = ult_tico_motion_alias(e);
        idx = kind ? ult_motion_index(ult_char(w, e), kind) : -1;
        if (idx < 0) return;
    }
    // the motion list's blend frames: the displayed pose fades out over them (claim ult.motion.blend)
    const UltMotionDef *nm = ult_motion_def(w, e, idx);
    const UltMotionDef *om = ult_motion_def(w, e, x->motion);
    // the motion this tick already started, again at the same frame (change_motion then change_motion_inherit_frame of the same kind, Kirby's Hammer Flip start: the
    // status main's pair at sp_kirby_hammer_charge 377): the sound thread that ran its frame-0 commands is kept, so they play once as in the game's sound log (one
    // se_kirby_special_s02; ours played it twice). The thread restarted and stepped to that frame would hold the same state: only the emits differ. Claim ult.audio.same-motion-once
    // The same for change_motion_inherit_frame of the motion playing, at its frame, on a later tick: Palutena's counter attack re-sets its motion every frame (SPECIAL_LW_ATTACK's main,
    // fn_13910); restarted, the thread's catch-up skipped frame 3's se_palutena_special_l03 and played seq_palutena_rnd_special_l01 twice, where the game plays each once (sp_palutena_counter
    // 349 / 350, PT-U-UI; the same claim)
    const bool sound_kept = x->motion == idx && x->frame == frame && x->rate == rate && (x->motion_changed || s_inherit_any);
    // (the damage statuses blend by their stop interpolation only: DamageFly -> DamageFall shows the new motion at once, hits_tumble_land 475 .. 482 where the list's 10 frames are 3.7 off; claim ult.motion.damage-no-list-blend)
    bool damage_st = x->status == UST_DAMAGE_FALL && om && (om->flags & ULT_MF_TURN);
    s32 xblend = nm ? (s32)nm->blend : 0;
    // a Dash entered out of a Landing blends 6 frames (the list says 0: Mario's and Fox's first 6 dash poses are exact with it, edges_mario 549 .. 554, edges_fox 525 .. 530; claim ult.motion.landing-dash-blend)
    if (nm && x->status == UST_DASH && (x->prev_status == UST_LANDING || x->prev_status == UST_LANDING_LIGHT) && kind == ult_h40("dash")) xblend = 6;
    if (nm && xblend > 1 && om && om->kind != nm->kind && !damage_st) {
        ult_pose_capture(w, e);
        // a pose placed at the other facing (a turn motion's end): a fighter that turns round blends from it turned 180 degrees (claim ult.anim.turn-blend);
        // a mirroring fighter's motion simply starts, no blend (claim ult.anim.flip-blend: Mario's TurnDash -> Run, Turn -> Wait / Walk)
        bool other_lr = ult_pose_lr_shown(w, e, x->motion, x->lr_prev) != ult_pose_lr(w, e, idx, e->posture.facing);
        if (other_lr && !ult_pose_flips(w, e)) ult_pose_capture_turn(w, e);
        x->blend_total = (f32)xblend;
        x->blend_left = (f32)xblend - 1.0F;
        x->blend_ease = 0;
        if (other_lr && ult_pose_flips(w, e)) x->blend_left = x->blend_total = 0.0F;
    } else {
        x->blend_left = x->blend_total = 0.0F;
    }
    x->blend_ease &= (u8)~4u;   // (MotionModule::set_reverse ends with the motion it was set for)
    ult_sound_native_motion(w, e, om ? om->kind : 0, nm ? nm->kind : 0);   // (emits only: a motion change's native sound, PB-NOTES-D)
    if (x->part_rm_change) {   // (Min Min: set_remove_change_motion_partial's partial goes with this change; ult_lua_nat.c)
        x->part_rm_change = 0;
        if (x->part_motion >= 0 && x->part_script == 2) ult_partial_remove(w, e);
    }
    x->motion = idx;
    x->motion2 = 0;
    x->rate_mul = 0.0F;
    x->frame = x->prev_frame = frame;
    x->rate = rate;
    x->motion_changed = 1;
    x->motion_ended = x->motion_looped = 0;
    x->rate_pend_on = 0;
    x->adj_on = x->adj_wait_on = 0;
    // the root motion's first step is the Trans bone's whole offset at the motion's frame 1: the game steps it from zero, not from the offset the motion holds at frame 0 (edges_roll_mario's
    // back roll, trans z -0.5469 from frame 0: its first step is 0.5469, not 0; hits_grab_dash's 0.7681 where the difference of the frames gives 0.8099; claim ult.motion.trans-origin)
    // a motion change in the air, with the motion energy off: the Trans offset the old motion holds (Captain's jump holds up to 2.3) goes into the place, scaled (his aerial jump into any special:
    // +1.8966 x scale 1.0297 = 1.9534 on the first tick, sp_captain_air 327 / 547 / 987; the ECB bottom of the jump stood that much over the place; claim ult.motion.trans-rebase)
    if (e->situation == SM_AIR && x->trans.y != 0.0F && ((x->status >= 0x1DC && !((x->en_on >> ULT_KE_MOTION) & 1u)) || (x->status == UST_ATTACK_AIR && simon_whip(w, e))) && x->status_frame == 0 &&
        (x->prev_status == UST_JUMP || x->prev_status == UST_JUMP_AERIAL || x->prev_status == UST_FALL || x->prev_status == UST_FALL_AERIAL) &&
        strcmp(ult_char(w, e)->base.name, "wiifit") &&   // (Wii Fit's jump holds a Trans y of 4.9 that does not lift his ECB: the place stays, sp_wiifit_sun_air 327; claim ult.motion.trans-rebase-wiifit)
        strcmp(ult_char(w, e)->base.name, "szerosuit") &&   // (Zero Suit Samus's jump holds 4.54 at its frame 48 and her air side special out of it keeps the place: sp_szerosuit_tether_s 453, PB-U-TETHER2)
        !(om && (om->flags & ULT_MF_MOVE)))   // (an old motion with the list's move flag spent its Trans as movement: Yoshi's double jump (jump_aerial_f 0x84) holds 16.5 at frame 19 and the up special
                                              // out of it keeps the place, sp_yoshi_pbn2_uphi 513; the playtest's "teleport at the flutter's apex"; claim ult.motion.trans-rebase-move)
        e->posture.pos.y += x->trans.y * ult_fp(w, e, "scale");   // (only a special's first motion, out of the free air: the other fighters' air motion changes keep the place)
    x->trans = frame == 0.0F ? v3(0.0F, 0.0F, 0.0F) : ult_trans_at(w, e, x->motion, frame);
    x->trans_delta = v3(0.0F, 0.0F, 0.0F);
    const UltMotionDef *m = ult_motion_def(w, e, x->motion);
    // a partial motion whose scripts run (set_part_animcmd_fix) keeps the game and sound threads
    bool part = x->part_motion >= 0 && x->part_script == 1;
    x->gen_seen = 0;
    if (!part) memset(&e->scripts[0], 0, sizeof e->scripts[0]);
    if (!part && m && m->game) {
        // a motion started at a frame past its first (change_motion_inherit_frame: the landing of an air special, Cloud's Blade Beam made in the air is not made again by the ground motion that
        // takes over at frame 38) replays the script's past silently: is_excute is false until the first wait it has not passed, so the guarded commands of the frames before are skipped
        // (sp_cloud_air 365; claim ult.acmd.inherit-skip). That holds for every fighter when the lua's change_motion_inherit_frame makes a landing's change (s_inherit_call): Yoshi's air
        // Egg Throw that lands after its throw made a second egg from the ground motion's frame-18 shoot (the playtest's "up B twice", upb_land_yoshi 477; claim ult.acmd.inherit-skip-landing).
        // The names below stay for the motion changes that are not that call (a status's own start at a frame; Koopa's, sp_koopa_ground 658, must replay its boxes).
        bool inh = frame > 1.0F && (s_inherit_call || (!strcmp(ult_char(w, e)->base.name, "trail") && (ult_cext(e)->status == 486 || ult_cext(e)->status == 487)) || !strcmp(ult_char(w, e)->base.name, "snake") || !strcmp(ult_char(w, e)->base.name, "cloud") || !strcmp(ult_char(w, e)->base.name, "pfushigisou") || !strcmp(ult_char(w, e)->base.name, "gekkouga") || !strcmp(ult_char(w, e)->base.name, "samusd") || !strcmp(ult_char(w, e)->base.name, "samus") || !strcmp(ult_char(w, e)->base.name, "link") || !strcmp(ult_char(w, e)->base.name, "younglink") || !strcmp(ult_char(w, e)->base.name, "toonlink") || !strcmp(ult_char(w, e)->base.name, "buddy") || !strcmp(ult_char(w, e)->base.name, "luigi") || !strcmp(ult_char(w, e)->base.name, "mario") || !strcmp(ult_char(w, e)->base.name, "elight") || (!strcmp(ult_char(w, e)->base.name, "falco") && ult_cext(e)->status == 476));   // (Falco: the air Blaster landing does not fire the shot again, sp_falco_w42e_blaster_air 337; claim ult.falco.blaster-landing)   // (Mythra: the air Lucent Star landing at its frame 6 keeps the air script's boxes, sp_elight_airs 337; claim ult.elight.air-landing-boxes) (Luigi: the Cyclone landing keeps the air script's boxes, sp_luigi_cyclone_air 387; Cloud and Ivysaur only: Koopa's landing scripts regress with it, sp_koopa_ground; Ivysaur's Bullet Seed made in the air is not made again by the ground motion at frame 5, sp_pfushigisou_air 344; fitted)
        const f32 sframe = ult_cpp_duck_smash(w, e) ? frame - 5.0F : frame;   // (Duck Hunt's smash: the script's clock runs five frames behind the motion's, ult.w54b.duckhunt-smash-delay)
        script_start(&e->scripts[0], m->game, rate, sframe, inh);
        script_step(w, e, &e->scripts[0], rate, sframe);
        if (inh) e->scripts[0].exec_on = 1;
        // a relative wait runs on the script's own clock, which ticks on the entry tick although the motion does not step: a script that starts with wait(1) runs its next command now (Ryu's
        // Hadoken: the rate change comes before the first step; frame() waits compare with the motion's frame and stay; claim ult.acmd.entry-wait)
        if (e->scripts[0].script && e->scripts[0].rel_wait && e->scripts[0].timer > 0.0F) {
            const Script *sc = world_script(w, e->scripts[0].script);
            // (blocked on the script's first command: Koopa's wait(2) after a frame(0) command is not shortened; and after calls only (Ryu's and Ken's Tatsumaki loop, whose wait(1) follows the xlu
            // calls) when the status follows another special status of Ryu or Ken (fitted: Ness's PSI Magnet hold and Buddy's scripts have the same shape and keep their wait); claim ult.acmd.entry-wait-calls)
            if ((e->scripts[0].pc == 2 && SM_SCRIPT_OP(sc->words[0]) == SOP_WAIT_REL) || (x->prev_status >= 0x1DC && x->status >= 0x1DC && entry_first_wait_rel(sc, e->scripts[0].pc) && (!strcmp(ult_char(w, e)->base.name, "ryu") || !strcmp(ult_char(w, e)->base.name, "ken"))) || (x->status == 492 && entry_first_wait_rel(sc, e->scripts[0].pc) && !strcmp(ult_char(w, e)->base.name, "pacman"))
                || (x->status == UST_AIR_LASSO && entry_first_wait_rel(sc, e->scripts[0].pc))) {   // (the air grab, AIR_LASSO: Lucas's calls then wait(7) turn the tether check on a record before frame(8) turns it off, the check seen at motion frame 6: sp_lucas_tether_a / _b; claim ult.tether.lasso-entry-wait)   // (Pac-Man's Pac-Jump loop, SPECIAL_HI_LOOP: calls then wait(9), the change at record 8; claim ult.pacman.hi-loop-wait)
                e->scripts[0].timer -= rate;
                script_step(w, e, &e->scripts[0], 0.0F, frame);
            }
        }
    }
    // the expression script on thread 1, on the same clock
    memset(&e->scripts[1], 0, sizeof e->scripts[1]);
    if (m && m->expr) {
        script_start(&e->scripts[1], m->expr, rate, frame, false);
        script_step(w, e, &e->scripts[1], rate, frame);
    }
    // the sound script on its own thread, on the same clock: it only emits (ult_sound.h)
    if (part || sound_kept) return;
    memset(&e->scripts[ULT_SOUND_THREAD], 0, sizeof e->scripts[ULT_SOUND_THREAD]);
    if (m && m->sound) {
        script_start(&e->scripts[ULT_SOUND_THREAD], m->sound, rate, frame, false);
        script_step(w, e, &e->scripts[ULT_SOUND_THREAD], rate, frame);
    }
}

// --- the partial motion (MotionModule's MOTION_PART_SET_KIND_UPPER_BODY) ----------------------------------------
// The partial plays its own motion at its own frame and rate, not looping (is_end_partial at its end frame), over the
// main motion's upper body (ult_skel.c ult_pose_local). With set_part_animcmd_fix its game script (thread 0) and
// sound script run on its clock in place of the main motion's; the expression script stays the main's.

static void partial_scripts(World *w, Entity *e, f32 frame)
{
    UltExt *x = ult_ext(e);
    const UltMotionDef *m = ult_motion_def(w, e, x->part_motion);
    int tg = x->part_script == 2 ? ULT_ARM_THREAD : 0, ts = x->part_script == 2 ? ULT_ARM_THREAD + 1 : ULT_SOUND_THREAD;   // (Min Min's arm: threads of its own beside the legs')
    memset(&e->scripts[tg], 0, sizeof e->scripts[tg]);
    memset(&e->scripts[ts], 0, sizeof e->scripts[ts]);
    if (m && m->game) {
        script_start(&e->scripts[tg], m->game, x->part_rate, frame, false);
        script_step(w, e, &e->scripts[tg], x->part_rate, frame);
    }
    if (m && m->sound) {
        script_start(&e->scripts[ts], m->sound, x->part_rate, frame, false);
        script_step(w, e, &e->scripts[ts], x->part_rate, frame);
    }
}

void ult_partial_add(World *w, Entity *e, u64 kind, f32 frame, f32 rate, bool script) { ult_partial_add_mode(w, e, kind, frame, rate, script ? 1 : 0); }

void ult_partial_add_mode(World *w, Entity *e, u64 kind, f32 frame, f32 rate, int mode)
{
    UltExt *x = ult_ext(e);
    s32 idx = ult_motion_index(ult_char(w, e), kind);
    if (idx < 0) { ult_partial_remove(w, e); return; }
    if (x->part_script == 2) {   // (the arm the new one replaces: its threads end)
        memset(&e->scripts[ULT_ARM_THREAD], 0, sizeof e->scripts[ULT_ARM_THREAD]);
        memset(&e->scripts[ULT_ARM_THREAD + 1], 0, sizeof e->scripts[ULT_ARM_THREAD + 1]);
    }
    x->part_motion = idx;
    x->part_frame = frame;
    x->part_rate = rate;
    x->part_ended = 0;
    x->part_changed = 1;
    x->part_rm_change = 0;
    x->part_script = (u8)mode;
    if (mode) partial_scripts(w, e, frame);
}

void ult_partial_remove(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    bool had = x->part_motion >= 0 && x->part_script == 1;
    if (x->part_script == 2) {
        memset(&e->scripts[ULT_ARM_THREAD], 0, sizeof e->scripts[ULT_ARM_THREAD]);
        memset(&e->scripts[ULT_ARM_THREAD + 1], 0, sizeof e->scripts[ULT_ARM_THREAD + 1]);
    }
    x->part_motion = -1;
    x->part_frame = 0.0F;
    x->part_rate = 1.0F;
    x->part_ended = x->part_script = x->part_changed = 0;
    x->part_slot = 0;
    if (!had) return;
    // the main motion's scripts back, at its frame (MotionAnimcmd's part fix off)
    const UltMotionDef *m = ult_motion_def(w, e, x->motion);
    memset(&e->scripts[0], 0, sizeof e->scripts[0]);
    memset(&e->scripts[ULT_SOUND_THREAD], 0, sizeof e->scripts[ULT_SOUND_THREAD]);
    if (m && m->game) {
        script_start(&e->scripts[0], m->game, x->rate, x->frame, false);
        script_step(w, e, &e->scripts[0], x->rate, x->frame);
    }
    if (m && m->sound) {
        script_start(&e->scripts[ULT_SOUND_THREAD], m->sound, x->rate, x->frame, false);
        script_step(w, e, &e->scripts[ULT_SOUND_THREAD], x->rate, x->frame);
    }
}

// The arm hold (claim ult.pickel.arm-hold): after Steve's swing is removed by a status change (the end function's remove_motion_partial and set_interpolate_move_attack_joint) his right arm
// keeps the swing's last pose on the Wait it goes to, 60 ticks after the status change, then it snaps to the plain pose (the mechanism is not read, the length is: four aerial
// landings, 60 each). The partial stays as a ghost: part_script 3, frozen at its last frame, no scripts, the countdown in part_changed; the natives answer "invalid" for it and
// ult_pose_local puts its right arm's joints over the motion's while the fighter is not in a landing.
void ult_partial_hold(World *w, Entity *e, int ticks)
{
    UltExt *x = ult_ext(e);
    s32 idx = x->part_motion;
    if (idx < 0 || x->part_script == 3) return;
    // (the hold is the neutral pose every swing ends on, the sword swing's last frame: the forward and back airs' own clips end elsewhere and the game's hold is the same pose,
    // sp_pickel_steve_air 540 against 392)
    s32 nidx = ult_motion_index(ult_char(w, e), ult_h40("attack_s3_s"));
    if (nidx >= 0) idx = nidx;
    const UltMotionDef *m = ult_motion_def(w, e, idx);
    ult_partial_remove(w, e);
    x->part_motion = idx;
    x->part_frame = m ? m->end : 0.0F;
    x->part_rate = 0.0F;
    x->part_ended = 1;
    x->part_script = 3;
    x->part_changed = (u8)ticks;
}

void ult_partial_restart(World *w, Entity *e, f32 frame)
{
    UltExt *x = ult_ext(e);
    if (x->part_motion < 0) return;
    x->part_frame = frame;
    x->part_ended = 0;
    x->part_changed = 1;
    if (x->part_script) partial_scripts(w, e, frame);
}

// MotionModule update of the partial: frame += rate, held at its end (is_end_partial); its scripts step with it.
static void partial_update(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    const UltMotionDef *m = ult_motion_def(w, e, x->part_motion);
    if (!m) return;
    if (x->part_script == 3) {   // (the arm hold's ghost: counts down, then goes)
        if (x->part_changed > 0) x->part_changed--;
        if (x->part_changed == 0) ult_partial_remove(w, e);
        return;
    }
    if (x->part_changed && x->part_script != 2) { x->part_changed = 0; return; }
    x->part_changed = 0;
    f32 pstep = x->part_rate;
    if (x->part_script == 2) pstep = x->nana_slow_n > 0 ? x->nana_slow_r : x->nana_slow_last > 0.0F ? x->nana_slow_last : pstep;   // (Min Min's arm creeps with him through a fist's hit stop, claim ult.tantan.fist-stop)
    // (Min Min's arm motion plays at the rate the script sets on the whole motion module, FT_MOTION_RATE in the arm's own thread: the behind arm's end runs 1.538 for 20 records and its frame(31) wait
    // is reached with the legs', sp_tantan_side 539 .. 540; claim ult.tantan.behind-end-rate)
    if (x->part_script == 2 && x->rate_mul > 0.0F && x->nana_slow_n <= 0) pstep *= x->rate_mul;
    f32 f = x->part_frame + pstep;
    bool loops = (m->flags & 0x2) != 0, wrapped = false;
    if (m->end > 0.0F && f >= m->end) {
        if (loops) f -= m->end, wrapped = true;
        else f = m->end;
    }
    x->part_frame = f;
    x->part_ended = !loops && f >= m->end;
    if (!x->part_script) return;
    int tg = x->part_script == 2 ? ULT_ARM_THREAD : 0, ts = x->part_script == 2 ? ULT_ARM_THREAD + 1 : ULT_SOUND_THREAD;
    if (wrapped) {
        script_anim_wrapped(&e->scripts[tg]);
        script_anim_wrapped(&e->scripts[ts]);
    }
    s_in_partial = x->part_script == 2;
    script_step(w, e, &e->scripts[tg], pstep, f);
    script_step(w, e, &e->scripts[ts], pstep, f);
    s_in_partial = 0;
}

// Mr. Game & Watch's Judge (SPECIAL_S 0x1DD): the panel's hammer is its game_specials<N>_sub script (the boxes, panel 1's self-damage, panel 5's multiple hits), which no
// status code or motion names (divergence ult.gamewatch.judge-panel: what starts it in the game is not found). It runs on a thread of its own from the record of
// motion frame 15 and its boxes are cleared at frame 23: the boxes of every Judge the probe recorded stand on frames 15 .. 22, on the ground and in the air (the air
// motions use the same _sub scripts: there are no game_specialairs<N>_sub), and panel 1's 12 x one_on_one_ratio lands in the record of frame 16 (claim
// ult.gamewatch.judge-sub; sp_gamewatch_judge, sp_gamewatch_pt_judge_near / _air). The thread is Min Min's arm's (ULT_ARM_THREAD), which no other fighter uses.
static void gw_judge_sub(World *w, Entity *e, f32 step)
{
    UltExt *x = ult_ext(e);
    const UltChar *c = ult_char(w, e);
    if (!c || c->own_agent != ult_hash40("gamewatch")) return;
    ScriptThread *th = &e->scripts[ULT_ARM_THREAD];
    if (x->status != UST_SPECIAL_S) {
        if (th->script) memset(th, 0, sizeof *th);
        return;
    }
    s32 panel = 0;
    for (s32 n = 1; n <= 9 && !panel; n++) {
        static const char *const kFmt[4] = { "special_s_%d", "special_s_%d_l", "special_air_s_%d", "special_air_s_%d_l" };
        for (u32 k = 0; k < 4 && !panel; k++) {
            char nm[24];
            snprintf(nm, sizeof nm, kFmt[k], (int)n);
            if (ult_motion_index(c, ult_hash40(nm)) == x->motion) panel = n;
        }
    }
    if (!panel) return;
    if (x->prev_frame < 15.0F && x->frame >= 15.0F) {
        char nm[32];
        snprintf(nm, sizeof nm, "game_specials%d_sub", (int)panel);
        ScriptId s = own_script(c, ULT_CAT_GAME, ult_hash40(nm));
        memset(th, 0, sizeof *th);
        if (s) {
            script_start(th, s, 1.0F, x->frame, false);
            script_step(w, e, th, 1.0F, x->frame);
        }
    } else if (th->script) {
        script_step(w, e, th, step, x->frame);
    }
    if (x->prev_frame < 23.0F && x->frame >= 23.0F) ult_hit_clear_attacks(e);
}

// The commands the previous tick's script step left (ult.acmd.deferred): applied after this tick's step, before the status's main.
static void deferred_flush(World *w, Entity *e)
{
    (void)w;
    UltExt *x = ult_ext(e);
    u32 n = x->dq_old;
    for (u32 i = 0; i < n; i++) {
        if (x->dq_kind[i] == 0) {
            if (x->dq_f[i] > 0.0F) x->rate_mul = 1.0F / x->dq_f[i];
        } else {
            u32 v = x->dq_v[i];
            bool on = x->dq_kind[i] == 1;
            if ((v >> 24) == 0x21 && (v & 0xFF) < 32) ult_sflag_set(x, (int)(v & 0xFF), on);
            else if ((v >> 24) == 0x20 && (v & 0xFFFF) < 256) ult_iflag_set(x, (int)(v & 0xFF), on);
        }
    }
    for (u32 i = n; i < x->dq_n; i++) { x->dq_kind[i - n] = x->dq_kind[i]; x->dq_v[i - n] = x->dq_v[i]; x->dq_f[i - n] = x->dq_f[i]; }
    x->dq_n = (u8)(x->dq_n - n);
    x->dq_old = 0;
}

// ref: MotionModule update — frame += rate; a looping motion wraps by its end frame, another
// holds there (is_end); root motion is the Trans bone's movement over the step.
static void motion_update(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    const UltMotionDef *m = ult_motion_def(w, e, x->motion);
    x->trans_delta = v3(0.0F, 0.0F, 0.0F);
    x->motion_looped = 0;
    ult_pickel_head_update(w, e);   // (Steve's mining head bow: ult_ft_pickel.c)
    if (x->part_motion >= 0) partial_update(w, e);
    if (!m) {
        // a motion the list does not have (hash40("invalid"): the swallowed fighter's CAPTURE and THROWN_STAR) still counts its frames (sp_kirby_copy_mario 409 .. 442: 0, 1, 2 ..); claim ult.kirby.capture-motion
        if (x->motion_changed) x->motion_changed = 0;
        else x->frame += x->rate;
        return;
    }
    if (!x->motion_changed && x->blend_left > 0.0F) x->blend_left -= 1.0F;
    if (x->motion_changed) {
        x->motion_changed = 0;
        return;
    }
    if (ult_bayo_guns_frozen(w, e)) return;   // (Bayonetta's Bullet Arts: the motion stands through the hold, ult_ft_bayonetta_guns.c)
    Vec3 t0 = x->trans;
    x->prev_frame = x->frame;
    f32 step = x->rate * (x->rate_mul > 0.0F ? x->rate_mul : 1.0F) * ult_brave_slow_mag(w, e);
    if (x->nana_slow_n > 0) {   // the leader's hit stop: the partner's motion creeps (ult_nana.c nana_slow_plan)
        step = x->nana_slow_r;
        if (x->status_frame > 0) x->status_frame--;   // (the status frame holds through the creep: sp_popo_throw_f 397 .. 400 stay at 42)
        if (--x->nana_slow_n == 0 && x->nana_slow_last <= 0.0F) x->nana_slow_last = 0.0F;
    } else if (x->nana_slow_last > 0.0F) {
        step = x->nana_slow_last;
        x->nana_slow_last = 0.0F;
    }
    f32 f = x->frame + step;
    if (x->adj_on) {   // (ult.acmd.adjust-frame: the realigning step)
        x->adj_on = 0;
        f = (f32)(s32)x->frame + 1.001F;   // (whole frames are positive: no libm)
        step = f - x->frame;
        x->rate_mul = x->rate_pend;
    }
    if (x->stop_resume) {
        f = x->stop_frame0 + step;   // (the rate's script multiplier too: Squirtle's bounce)
        x->sflag_hi |= 1u << 29;   // (the game's frame counter sits 0.0001 over the whole frame from here: 15.0001 and 14.000099 in sp_trail_nrm_dashatk 418 / sp_wolf_nrm_dashatk_fsmash 558; only the motion's end sees it: a script event at the whole frame still waits for the next step (sp_snake_nrm_nair_fair 477); sflag_hi bit 29, cleared with the status; claim ult.w48f.stop-resume-bias)
        x->stop_resume = 0;
        x->creep_resumed = 1;
        x->stop_hit_total = 0;
    }
    bool loops = (m->flags & 0x2) != 0;
    if (x->status == 458 && m->end <= 1.0F && x->frame < 1.0F) f = x->frame;   // (the held fighter's one-frame clip of Kazuya's ground impact stays on its frame 0: sp_demon_w38_rage_lw 509, claim ult.demon.dive-hold)
    bool wrapped = false;
    if (f + ((x->sflag_hi >> 29) & 1u ? 0.0001F : 0.0F) >= m->end && m->end > 0.0F) {
        if (loops) {
            f -= m->end;
            wrapped = true;
        } else {
            f = m->end;
        }
    }
    x->frame = f;
    f32 f2_old = -1.0F;   // (the second layer's frame before this step: JUMP_AERIAL_MOTION_2ND moves by its Trans, below)
    if (x->motion2) {   // (the second layer plays beside the main motion, ult_pose_local; looping on its own length)
        const UltMotionDef *m2 = ult_motion_def(w, e, ult_motion_index(ult_char(w, e), x->motion2));
        f2_old = x->sf[ULT_SF_M2_FRAME];
        // (its own rate when add_motion_2nd gave one, kept as a share of the main's: TRAIL_REBOUND's rebound layer at ground_frame / rebound_start_ground, 0.56 for Fox, sp_trail_counter 354; claim ult.trail.counter)
        f32 f2 = f2_old + (x->m2_rate >= 0.0F ? step * x->m2_rate : step);
        if (m2 && m2->end > 0.0F && f2 >= m2->end) f2 = (m2->flags & 0x2) ? f2 - m2->end : m2->end;
        x->sf[ULT_SF_M2_FRAME] = f2;
    }
    if (x->rate_pend_on && f + 0.001F >= x->rate_due) {   // (ult.acmd.rate-late: the rate op that waited for its frame)
        x->rate_pend_on = 0;
        x->rate_mul = x->rate_pend;
    }
    if (x->adj_wait_on && f + 0.001F >= x->rate_due) x->adj_on = 1, x->adj_wait_on = 0;
    x->motion_ended = !loops && f >= m->end;
    // K. Rool's Belly Armor strike (SPECIAL_LW_HIT 495) reads frame 63.000084 on its last tick in the game where the stop-slowed sum is 62.99998 here: it ends on the game's tick (sp_krool_lw_ctr 493; claim ult.krool.belly-end;
    // keyed to the strike: a 5e-4 tolerance for every motion ended other fighters' motions a tick early, sp_ridley_nhold 406)
    if (!loops && !x->motion_ended && x->status == 495 && f + 0.0005F >= m->end && !strcmp(ult_char(w, e)->base.name, "krool")) x->motion_ended = 1;
    x->motion_looped = wrapped;
    Vec3 t1 = ult_trans_at(w, e, x->motion, f);
    if (wrapped) {
        // the loop's wrap step is the rest of the clip plus the new frame's whole Trans offset: the motion energy's origin restarts at 0, not at the clip's first frame
        // (Luigi's run clip starts at z 0.44243: the step on the wrap tick is 2.068 against the 1.6256 of the others, sp_luigi_side_hit 330; claim ult.motion.loop-wrap-step)
        Vec3 te = ult_trans_at(w, e, x->motion, m->end);
        x->trans_delta = v3_add(v3_sub(te, t0), t1);
    } else {
        x->trans_delta = v3_sub(t1, t0);
    }
    // JUMP_AERIAL_MOTION_2ND (84): an aerial out of Mewtwo's, Ness's or Lucas's air jump keeps the jump's motion in the second layer (AttackAir's init: add_motion_2nd(jump_aerial_f, the jump's
    // frame), set_weight(1), change_kinetic 0x54) and the motion energy goes on with that layer's Trans, not the aerial's: the jump's rise carries on through the aerial until the layer ends
    // (pt_djair_mewtwo 381 .. 425: 0.721 .. 2.522 up as in the plain air jump; claim ult.kinetic.jump-aerial-motion-2nd)
    if (x->kinetic_type == 84 && x->motion2 && f2_old >= 0.0F) {
        const s32 i2 = ult_motion_index(ult_char(w, e), x->motion2);
        x->trans_delta = v3_sub(ult_trans_at(w, e, i2, x->sf[ULT_SF_M2_FRAME]), ult_trans_at(w, e, i2, f2_old));
    }
    {   // Hero's Slow: the root motion's speed is the full frame's, the move takes a quarter of it (ult_kinetics_update; claim ult.brave.various-slow)
        f32 sm = ult_brave_slow_mag(w, e);
        if (sm != 1.0F) x->trans_delta = v3(x->trans_delta.x / sm, x->trans_delta.y / sm, x->trans_delta.z / sm);
    }
    x->trans = t1;
    x->dq_old = x->dq_n;
    x->in_mu = 1;
    for (int t = 0; t <= ULT_SOUND_THREAD; t++) {
        if (x->part_motion >= 0 && x->part_script == 1 && (t == 0 || t == ULT_SOUND_THREAD)) continue;   // (the partial's clock)
        if (wrapped) script_anim_wrapped(&e->scripts[t]);
        // the wait's timer counts down from the commanded frames by f32 steps and ends a few ulps above zero where the motion's frame (summed up from zero) lands
        // on the target exactly (Sephiroth's flare: 10 frames at 1/1.9 is 19 steps; the game's command comes in the step that reaches frame 10.0, ours a step later);
        // a hair on a fractional step makes it come in the same step (claim ult.acmd.timer-ulp)
        script_step(w, e, &e->scripts[t], step != 1.0F || x->frame != (f32)(s32)x->frame ? step * 1.00001F : step, x->frame - ult_cpp_script_bias(w, e) - ult_tico_script_bias(w, e));   // (also a whole step from a frame that is a hair off a whole number: the flare's frame 13 after the rate returns to 1, sp_edge_art 381)
    }
    gw_judge_sub(w, e, step);
    x->in_mu = 0;
    deferred_flush(w, e);
}

void ult_motion_advance(World *w, Entity *e) { motion_update(w, e); }

// A hit stop's creep (ult_hitstop_tick): the motion advances by rate / (4 · (n + 1)) this frame, n the
// frames the stop began with; the root motion follows. The frame after the stop steps from where it
// began (x->stop_resume).
// A motion flagged no_stop_intp (its extra block's last byte) does not creep in its fighter's own hit stop: Meta Knight's special_s_drill stands still for the 3 ticks of the
// Drill Rush's hit (sp_metaknight_ground 527 .. 529; claim ult.hit.no-stop-intp)
bool ult_stop_creeps(World *w, Entity *e)
{
    const UltMotionDef *m = ult_motion_def(w, e, ult_ext(e)->motion);
    return !(m && m->no_stop_intp);
}

static void motion_creep(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    const UltMotionDef *m = ult_motion_def(w, e, x->motion);
    x->trans_delta = v3(0.0F, 0.0F, 0.0F);
    if (!m || m->no_stop_intp) return;
    Vec3 t0 = x->trans;
    f32 f0 = x->frame;
    x->frame = x->frame + x->rate * (x->rate_mul > 0.0F ? x->rate_mul : 1.0F) / (4.0F * ((f32)x->stop_hit_total + 1.0F));
    if (ult_brave_slow_mag(w, e) == 0.02F) x->frame = f0 + x->rate * (x->rate_mul > 0.0F ? x->rate_mul : 1.0F) * 0.02F;   // (Sephiroth's counter slows its attacker to 1/50 through the stop too: sp_edge_ctr_d 352 .. 362)   // (a script's FT_MOTION_RATE creeps too: Squirtle's bounce, 10/9 a frame)
    // (the one-frame stop's creep runs the motion's game script a quarter frame too: Sora's up tilt clears its weak boxes at 475 and makes them at 477, the integer frames 21 and 23 of an
    // absolute chain of waits, where a script that missed the creeps cleared a record late; sp_trail_nrm_utilt_dtilt_jab; claim ult.w52d.hitlag-one-script)
    if ((x->sflag_hi >> 28 & 1u) && x->frame > f0 && e->scripts[0].script) script_step(w, e, &e->scripts[0], x->frame - f0, x->frame);
    x->trans = ult_trans_at(w, e, x->motion, x->frame);
    // a motion that began inside a hit stop (Kirby's Final Cutter turned into its rise by the hit, sp_kirby_cutter_hit 402): the root motion is stepped from zero (claim ult.motion.trans-origin),
    // so its first frame interval runs from 0 to the offset at frame 1 and the creep moves by that slope (10.233 shown for the eight ticks, the step of the stop's last tick 0.778 of it;
    // the clip's own offset at frame 0, 5.16, was a jump at the first creep tick); claim ult.motion.trans-creep-first
    Vec3 tf = ult_trans_at(w, e, x->motion, 1.0F);
    if (f0 < 1.0F && x->frame < 1.0F && t0.x == tf.x * f0 && t0.y == tf.y * f0 && t0.z == tf.z * f0)
        x->trans = v3(tf.x * x->frame, tf.y * x->frame, tf.z * x->frame);
    x->trans_delta = v3_sub(x->trans, t0);
    if (x->stop_hit == 0 && ult_brave_slow_mag(w, e) != 0.02F && !(x->sflag_hi >> 28 & 1u)) x->stop_resume = 1;   // (a one-frame stop resumes from the creeped frame: 7.25, 8.25 in sp_trail_nrm_utilt_dtilt_jab 459 / 460)   // (the slow goes on from the creeped frame: sp_edge_ctr_d 364)
}

static void jostle_box(World *w, Entity *e);
// After the motion's advance (or none): the pose the jostle box is taken from.
static void motion_done(World *w, Entity *e) { jostle_box(w, e); }

// Held by another game's fighter (sm_xhit.h): only the captured motion runs.
void ult_xg_held(World *w, Entity *e)
{
    if (e->fighter.role == SM_BODY_COMPANION) return;
    motion_update(w, e);
}

// --- the jostle box (ref: main+0x6B4E80) ---------------------------------------------------------------
// The x extent of the jostle_map_coll_data nodes in the model (relative to the Trans bone, times the
// fighter's `scale`, along the facing; at least 2 either side), widened by jostle_front on the facing
// side and jostle_back on the other (not scaled). The pose is the motion's own: the motion list's
// blend frames aren't simulated (divergence ult.motion.blend). Kept as offsets from the position,
// computed from the pose right after the motion advances, which is the pose the next tick's solve
// uses (a status change in main doesn't move it).

static void quat_mat(const f32 q[4], f32 m[3][3])
{
    f32 x = q[0], y = q[1], z = q[2], w = q[3];
    m[0][0] = 1.0F - 2.0F * (y * y + z * z); m[0][1] = 2.0F * (x * y - z * w); m[0][2] = 2.0F * (x * z + y * w);
    m[1][0] = 2.0F * (x * y + z * w); m[1][1] = 1.0F - 2.0F * (x * x + z * z); m[1][2] = 2.0F * (y * z - x * w);
    m[2][0] = 2.0F * (x * z - y * w); m[2][1] = 2.0F * (y * z + x * w); m[2][2] = 1.0F - 2.0F * (x * x + y * y);
}

typedef struct { f32 r[3][3]; f32 t[3]; } Xf;   // affine (rotation·scale, translation)

// The box's height with no nodes to measure: the fixed ground shape's top (ult_env.c kBody).
#define JOSTLE_TOP 16.0F

static void jostle_box(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    const UltChar *c = ult_char(w, e);
    const UltMotionDef *m = ult_motion_def(w, e, x->motion);
    u16 n = c->skel.njoints;
    x->jylo = 0.0F;
    if (!c->njostle || !n || n > SM_MAX_BONES) { x->jbox[0] = x->jbox[1] = 0.0F; x->jtop = JOSTLE_TOP; return; }
    BonePose b[SM_MAX_BONES];
    Xf W[SM_MAX_BONES];
    // (only the joints the box reads, the nodes, the Trans bone and Terry's kneel, and their parents: each joint's matrix is its chain's alone)
    u8 need[SM_MAX_BONES];
    memset(need, 0, n);
    for (u32 k = 0; k < c->njostle; k++)
        if (c->jostle_node[k] >= 0) ult_joint_chain_mark(c, c->jostle_node[k], need);
    if (c->trans >= 0) ult_joint_chain_mark(c, c->trans, need);
    if (!strcmp(c->base.name, "dolly")) ult_joint_chain_mark(c, ult_bone_find(c, ult_h40("kneel")), need);
    ult_pose_local_jostle_mask(w, e, b, need);   // the displayed pose: the motion blended from the last one's
    for (u16 j = 0; j < n; j++) {
        if (!need[j]) continue;
        Xf L;
        f32 q[4] = { 0, 0, 0, 1 };
        if (b[j].flags & SM_BONE_QUAT) memcpy(q, b[j].r, sizeof q);
        else anim_euler_to_quat(b[j].r, q);
        anim_quat_normalize(q);
        quat_mat(q, L.r);
        f32 sc[3] = { b[j].s.x, b[j].s.y, b[j].s.z };
        for (int r = 0; r < 3; r++)
            for (int k = 0; k < 3; k++) L.r[r][k] *= sc[k];
        L.t[0] = b[j].t.x, L.t[1] = b[j].t.y, L.t[2] = b[j].t.z;
        s16 p = c->skel.parent[j];
        if (p < 0) {
            W[j] = L;
        } else {
            for (int r = 0; r < 3; r++) {
                for (int k = 0; k < 3; k++)
                    W[j].r[r][k] = W[p].r[r][0] * L.r[0][k] + W[p].r[r][1] * L.r[1][k] + W[p].r[r][2] * L.r[2][k];
                W[j].t[r] = W[p].r[r][0] * L.t[0] + W[p].r[r][1] * L.t[1] + W[p].r[r][2] * L.t[2] + W[p].t[r];
            }
        }
    }
    // the nodes stay in the model's space: the Trans bone's own offset is NOT taken off (the game's rhombus is built from the displayed pose as it stands: Terry's Burn Knuckle lunge reaches
    // the Trans bone's forward offset farther, Kazuya's rising down air lifts the rhombus' bottom by the bone's height; claim ult.jostle.box-model-space)
    bool strip = !m || (m->flags & ULT_MF_MOVE) != 0;   // a motion that moves its fighter has the Trans bone's translation in the position (claim ult.anim.trans-pose)
    f32 ty = c->trans >= 0 ? W[c->trans].t[1] : 0.0F;
    f32 tz = strip ? (c->trans >= 0 ? W[c->trans].t[2] : 0.0F) : 0.0F, tyo = strip ? ty : 0.0F;
    f32 mn = 0.0F, mx = 0.0F, top = 0.0F;
    bool any = false;
    for (u32 k = 0; k < c->njostle; k++) {
        s16 j = c->jostle_node[k];
        if (j == ULT_JOSTLE_ROOT) {   // a point at the model root (claim ult.jostle.root-node)
            const f32 *o = c->jostle_off[k];
            if (!any || o[2] < mn) mn = o[2];
            if (!any || o[2] > mx) mx = o[2];
            if (!any || o[1] > top) top = o[1];
            any = true;
            continue;
        }
        if (j < 0) continue;
        const f32 *o = c->jostle_off[k];
        f32 z = W[j].t[2] + W[j].r[2][0] * o[0] + W[j].r[2][1] * o[1] + W[j].r[2][2] * o[2] - tz;
        f32 y = W[j].t[1] + W[j].r[1][0] * o[0] + W[j].r[1][1] * o[1] + W[j].r[1][2] * o[2] - tyo;
        if (!any || z < mn) mn = z;
        if (!any || z > mx) mx = z;
        if (!any || y > top) top = y;
        any = true;
    }
    // at least 2 either side of the Trans bone (claim ult.jostle.box-min: the overlap the traces imply
    // while Mario's idle pose reaches less)
    f32 scale = ult_fp(w, e, "scale"), lr = (f32)e->posture.facing;
    x->jtop = any && top > 0.0F ? top * scale : JOSTLE_TOP;
    if (any) x->jylo = (strip ? 0.0F : ty) * scale;
    mn = mn * scale, mx = mx * scale;
    if (ult_pose_lr(w, e, x->motion, e->posture.facing) != e->posture.facing) {
        f32 t = mn;   // a turn motion is placed at the other facing (claim ult.anim.turn-motion)
        mn = -mx, mx = -t;
    }
    // Terry's Power Geyser (SUPER_SPECIAL 505) walks the rhombus' `kneel` node forward by param_super_special map_coll_offset_x over map_coll_offset_frame ticks (GroundModule::
    // set_shape_data_rhombus_modify_node_offset, called each tick by the status's loop with the step count in the status int MAP_COLL_COUNT): the box's front reaches that far (claim ult.dolly.geyser-rhombus)
    if (x->status == 505 && !strcmp(c->base.name, "dolly")) {
        bool ok1, ok2;
        s32 n = 0;
        u32 id = ult_lua_cval("FIGHTER_DOLLY_STATUS_SUPER_SPECIAL_WORK_INT_MAP_COLL_COUNT", &ok1);
        f32 fr = ult_vl(w, e, "param_super_special", "map_coll_offset_frame"), ox = ult_vl(w, e, "param_super_special", "map_coll_offset_x");
        ok2 = ok1 && ult_wk_get_int(x, id, &n) && fr > 0.0F;
        s16 kb = ok2 ? ult_bone_find(c, ult_h40("kneel")) : (s16)-1;
        if (kb >= 0) {
            f32 nn = (f32)n;
            f32 zk = (W[kb].t[2] - tz + W[kb].r[2][0] * ox * (nn > fr ? 1.0F : nn / fr)) * scale;   // (the offset is in the joint's own frame)
            if (zk > mx) mx = zk;
        }
    }
    // a fighter catching or hanging on the ledge: the front extent is a fixed 0.1, not the pose's (CliffWait's 0.7 .. 1.5, CliffCatchMove's 7; claim ult.jostle.cliff-box)
    if (x->status >= UST_CLIFF_CATCH_MOVE && x->status <= UST_CLIFF_WAIT) mx = 0.1F;
    if (mn > -2.0F) mn = -2.0F;
    if (mx < 2.0F && !(x->status >= UST_CLIFF_CATCH_MOVE && x->status <= UST_CLIFF_WAIT)) mx = 2.0F;
    f32 front = ult_fp(w, e, "jostle_front"), back = ult_fp(w, e, "jostle_back");
    if (x->jfix_son) {   // (the flag as the tick began: a status change that clears it takes effect a tick later, sp_packun_uphit 375)
        // enable_fix_jostle_area(front, back) / _xy(front, back, up, down) (ref: main+0x6B4E80): the box is the margins (unscaled in every recording) about the centre of the rhombus' bounding box, in place
        // of jostle_front / jostle_back; the _xy form also sets the height about the rhombus' vertical centre (claim ult.jostle.fix-box)
        f32 cxr = lr > 0.0F ? 0.5F * (mn + mx) : -0.5F * (mn + mx);
        f32 fr = x->jfix_s[0], bk = x->jfix_s[1];
        // (Inkling's Roller walk and run reach the side she faces with the SECOND value, her (3, 8): 8 ahead in the game's box at sp_inkling_roller 398 and sp_inkling_ground 563, the facing -1 of
        // the trace and the script's lr the other way round; every other fighter's first value is the front: Byleth, Isabelle, Piranha Plant. Cause unread)
        if (!strcmp(c->base.name, "inkling")) { f32 t = fr; fr = bk; bk = t; }
        x->jbox[0] = cxr - (lr > 0.0F ? bk : fr);
        x->jbox[1] = cxr + (lr > 0.0F ? fr : bk);
        if (x->jfix_son == 2) {
            f32 cy = 0.5F * x->jtop;   // (the middle of the rhombus from the position to its top: Ridley's side special with the Trans bone 0.94 up, sp_ridley_airhit 399)
            x->jylo = cy - x->jfix_s[3];
            x->jtop = cy + x->jfix_s[2];
        }
        return;
    }
    if (lr > 0.0F) {
        x->jbox[0] = mn - back;
        x->jbox[1] = mx + front;
    } else {
        x->jbox[0] = -mx - front;
        x->jbox[1] = -mn + back;
    }
}

// Once-per-air-time locks in a fighter's instance work. The fighter's status code raises them in the air and its native special check (the fighter's hook in global slots
// 0x38 .. 0x3b, or a status callback) reads them; the code that gives them back is native and not read. The game gives them back on a new air time: the floor, the ledge, death
// and the respawn (the cases the recordings below show are the floor and the ledge; death and the respawn by the same meaning). Kazuya's two flags are in ult_ft_demon.c (by name).
// - Falco's air Phantasm sets 0x200000E2 / E3 when it ends in the air (its landing then takes the special landing, status 481; sp_falco_air 832: the landing after the reflector is a
//   plain one, 35 ticks, after the Phantasm that ended in the air and grabbed the ledge at 454; claim ult.falco.air-flags); Wolf's Wolf Flash the same two (claim ult.wolf.air-flags).
// - Lucario's Extreme Speed is allowed by MACH_VALIDITY (FIGHTER_LUCARIO_INSTANCE_WORK_ID_FLAG_MACH_VALIDITY 0x200000E2: the up special's check reads it; the game's fighter start
//   raises it and the floor or the ledge gives it back, the status clears it in the air); without it the interpreted check never offers the status and the stick-up B jumps
//   (sp_lucario_uphit 327; claim ult.lucario.mach-validity).
// - Yoshi's Egg Throw boost (SPECIAL_HI's init: y_spd_add, then hop_y_spd_mul of the last for each use of the same air time, none past hop_max) counts its uses in
//   FIGHTER_YOSHI_INSTANCE_WORK_ID_INT_HOP_COUNT (0x100000BF) (sp_yoshi_pbn2_uphi: 2.6 again at 513 and 701 after landings, 0.968 = -1.29 x 0.8 + 2.0 at the second use in the air at
//   576; the playtest's "no vertical displacement"; claim ult.yoshi.egg-throw-hop).
// - Mr. Game & Watch's Fire main raises FIGHTER_GAMEWATCH_INSTANCE_WORK_ID_FLAG_SPECIAL_HI (0x200000E2) and a status callback of his (lua2cpp_gamewatch fn 0x3864) shuts
//   CONT_SPECIAL_HI while it is on; his SPECIAL_HI end clears it only when the next status is LANDING / LANDING_FALL_SPECIAL and GimmickTornado's main clears it, so the Fire that
//   falls into SPECIAL_HI_CLOSE (482) kept it for the rest of the match: the next air Fire stayed a jump (sp_gamewatch_fire_air 547: the game's SPECIAL_HI after a ground Fire, a
//   landing and a jump; PB-U-BUG-MOVE; claim ult.gamewatch.special-hi-flag).
// - The once-per-air specials whose lock a fighter callback (global slots 0x26 .. 0x2b: is_flag, then unable_transition_term CONT_SPECIAL_*) reads: Sheik's Bouncing Fish
//   (DISABLE_AIR_SPECIAL_LW 0x200000E5), Zero Suit Samus's Flip Jump (FLIP_JUMP 0x200000E0), Little Mac's Jolt Haymaker (DISABLE_SPECIAL_S 0x200000E8), Incineroar's air Alolan
//   Whip (INVALID_SPECIAL_AIR_S 0x200000E7) and Cross Chop (SPECIAL_HI_FALL 0x200000E9), Inkling's Splat Roller (DISABLE_SPECIAL_S 0x200000E5), Mega Man's Rush Coil
//   (SPECIAL_HI_FALL 0x200000E2), Banjo's Shock Spring Jump (the common DISABLE_SPECIAL_HI_CONTINUOUS 0x200000CD), Ryu's / Ken's Tatsumaki (DISABLE_AIR_SPECIAL_S 0x200000E6)
//   and Terry's air Burn Knuckle / Crack Shoot (DISABLE_AIR_SPECIAL_S / _LW 0x200000E7 / E8). Raised by the ground special that left the floor and never given back by the lifted
//   lua, they kept the next window's air special a plain jump (the FX sweep's recordings, 2026-12-08: sheik / szerosuit db_air, littlemac / gaogaen / inkling sb_air, rockman /
//   buddy ub_air start the special on the jump's frame 4 or 5 after a ground one and landings; the Ryu, Ken and Terry flags by the same name and meaning; claim ult.air-special-locks).
// ref: lua2cpp_falco / _wolf / _lucario / _yoshi / _gamewatch SPECIAL_HI statuses; lua2cpp_<fighter> global table slot 0x26 .. 0x2b callbacks
enum { ATW_FLAG_OFF, ATW_FLAG_ON, ATW_INT_ZERO };
// land: given back by the landing itself (ult_set_situation), the ledge, death and the respawn, not on every frame on the floor (a ground special that raises its lock on the
// floor and then leaves it keeps it: Inkling's Splat Roller rolled off an edge).
// land 2: as 1, and on every floor frame outside the fighter's specials (status below SPECIAL_N): Incineroar's SPECIAL_S main and Inkling's raise their lock on the floor too
// (lua2cpp_gaogaen SPECIAL_S main @4070, lua2cpp_inkling SPECIAL_S main @b500, no situation test) and the callback shuts CONT_SPECIAL_S whatever the situation, so a Whip or a
// Roller that stayed on the floor kept the next one from ever starting (the player's incineroar-fox note 2: the side special worked once a match). The roll off an edge keeps it.
// Claim ult.air-special-locks-ground
static const struct { const char *agent; u32 id; u8 op, land; } kAirTimeWork[] = {
    { "falco", 0x200000E2u, ATW_FLAG_OFF, 0 },   { "falco", 0x200000E3u, ATW_FLAG_OFF, 0 },   { "wolf", 0x200000E2u, ATW_FLAG_OFF, 0 },
    { "wolf", 0x200000E3u, ATW_FLAG_OFF, 0 },    { "lucario", 0x200000E2u, ATW_FLAG_ON, 0 },  { "yoshi", 0x100000BFu, ATW_INT_ZERO, 0 },
    { "gamewatch", 0x200000E2u, ATW_FLAG_OFF, 0 },
    { "sheik", 0x200000E5u, ATW_FLAG_OFF, 1 },   { "szerosuit", 0x200000E0u, ATW_FLAG_OFF, 1 }, { "littlemac", 0x200000E8u, ATW_FLAG_OFF, 1 },
    { "gaogaen", 0x200000E7u, ATW_FLAG_OFF, 2 }, { "gaogaen", 0x200000E9u, ATW_FLAG_OFF, 1 }, { "inkling", 0x200000E5u, ATW_FLAG_OFF, 2 },
    { "rockman", 0x200000E2u, ATW_FLAG_OFF, 1 }, { "buddy", 0x200000CDu, ATW_FLAG_OFF, 1 },   { "ryu", 0x200000E6u, ATW_FLAG_OFF, 1 },
    { "ken", 0x200000E6u, ATW_FLAG_OFF, 1 },     { "dolly", 0x200000E7u, ATW_FLAG_OFF, 1 },   { "dolly", 0x200000E8u, ATW_FLAG_OFF, 1 },
    // Peach's and Daisy's float: UNIQ_FLOAT_START's main raises FIGHTER_PEACH_INSTANCE_WORK_ID_FLAG_UNIQ_FLOAT (0x200000E1) and the air group's float check refuses while it is on
    // (lua2cpp_peach UNIQ_FLOAT_START main @add0, the check fn @d8c8); nothing in the lua lowers it. Never given back, the first float of the match was the only one (the player's peach
    // note 1); claim ult.peach.float-once-per-air
    { "peach", 0x200000E1u, ATW_FLAG_OFF, 1 },   { "daisy", 0x200000E1u, ATW_FLAG_OFF, 1 },
};

// landing: true from the landing (the situation's change to the floor), false from the per-frame check
static void air_time_apply(World *w, Entity *e, bool landing)
{
    UltExt *x = ult_ext(e);
    bool ledge_dead = x->status == UST_CLIFF_CATCH || x->status == UST_CLIFF_WAIT || x->status == UST_DEAD || x->status == UST_REBIRTH;
    if (!landing && !(e->situation == SM_GROUND || ledge_dead)) return;
    const u64 agent = ult_char(w, e)->own_agent;
    static u64 s_hash[sizeof kAirTimeWork / sizeof kAirTimeWork[0]];   // (the names' hashes, filled once: a constant table)
    for (size_t i = 0; i < sizeof kAirTimeWork / sizeof kAirTimeWork[0]; i++) {
        if (!s_hash[i]) s_hash[i] = ult_hash40(kAirTimeWork[i].agent);
        if (s_hash[i] != agent) continue;
        if (kAirTimeWork[i].land == 2 && !landing && e->situation == SM_GROUND && x->status < UST_SPECIAL_N) { /* (the floor frame outside the specials) */ }
        else if (kAirTimeWork[i].land ? !(landing || ledge_dead) : landing) continue;
        if (kAirTimeWork[i].op == ATW_INT_ZERO) (void)ult_wk_set_int(x, kAirTimeWork[i].id, 0);
        else (void)ult_wk_set_flag(x, kAirTimeWork[i].id, kAirTimeWork[i].op == ATW_FLAG_ON);
    }
}

static void air_time_work(World *w, Entity *e) { air_time_apply(w, e, false); }
void ult_air_time_landed(World *w, Entity *e) { air_time_apply(w, e, true); }

// --- phases --------------------------------------------------------------------------------------------------


static void act(World *w, Entity *e)
{
    if (e->kind == SM_KIND_ARTICLE) { ult_article_act(w, e); return; }
    if (e->kind != SM_KIND_FIGHTER) return;
    if (e->fighter.role == SM_BODY_COMPANION && ult_is_tico(w, e)) return;   // (its frame runs in the move phase, after hers: ult_tico_move)
    ult_tico_owner(w, e);   // (a player with Luma: its part of her frame)
    UltExt *x = ult_ext(e);
    // JostleManager::process_effect runs once a frame before the fighters (main+0x477280): every
    // fighter's state as the last tick left it
    bool first = true;
    for (s32 i = 0; i < entity_index(w, e); i++)
        if (w->entities[i].kind == SM_KIND_FIGHTER && w->entities[i].game == SM_GAME_ULTIMATE) first = false;
    if (first) {
        ult_match_rules_start(w);   // the start-of-match rules, once (the 1v1 multiplier)
        ult_jostle_update(w);
    }
    ult_sound_ptrainer(w, e);   // (the Trainer's ball and change sounds: PT1228)
    if (x->status < 0 && ult_element_limbo(w, e)) return;   // (a form the swap woke: no status yet)
    if (e->fighter.role == SM_BODY_PARTNER) ult_nana_act(w, e);
    e->posture.pos_prev = e->posture.pos;
    x->lr_prev = (s8)e->posture.facing;
    x->jfix_son = x->jfix_on;   // (the jostle box built at this tick's end reads the fixed margins as the tick began: a script's call shows a tick later, ult.jostle.fix-box)
    memcpy(x->jfix_s, x->jfix, sizeof x->jfix_s);
    ult_tether_frame_start(w, e);   // (a ledge box a game script selected in the last record takes effect: ult_cliff.c)
    ult_cliff_frame_start(w, e);
    ult_pickel_frame(w, e);   // Steve's materials and counters (ult_ft_pickel.c)
    ult_simon_cross_flag(w, e);   // (Simon's and Richter's FLAG_CROSS: ult_ft_simon_art.inc)
    memset(x->rec_new, 0, sizeof x->rec_new);
    for (u32 i = 0; i < SM_HITBOXES; i++)
        if (x->clank_clear & (1u << i)) e->hit.hb[i].state = SM_HB_OFF;
    x->clank_clear = 0;
    ult_jack_frame(w, e);   // (Joker's Rebellion Gauge and Arsene: ult_ft_jack.c)
    ult_meters_frame(w, e);   // (Kazuya's Rage end, the ink's fade: ult_meters.c)
    ult_edge_owa_frame(w, e);   // (Sephiroth's One-Winged Angel: ult_edge_owa.c)
    ult_krool_waist_frame(w, e);   // (K. Rool's belly armour: the life, the shield's requests, the break; ult_krool_waist.c)
    ult_krool_crown_frame(w, e);   // (K. Rool's crown: the pickup's motion skip; ult_krool_crown.c)
    ult_curse_frame(w, e);   // (Joker's curse counts through the stop too: sp_jack_hook_hit 391, 45 ticks after the burst's hit; ult_curse.c)
    // Lucario's Double Team: APPEAR's intangibility (its main's HitModule::set_whole XLU) is kept into END by its pre's keep and gone from END's second record (sp_lucario_pt_counter 381 / 382;
    // the C++ that ends it is not read; claim ult.lucario.double-team)
    if (x->status == 0x1EB && x->whole_lua && x->prev_status == 0x1EA && ult_char(w, e)->own_agent == ult_hash40("lucario")) {
        x->whole_lua = 0;
        e->hit.body.state = SM_HURT_NORMAL;
    }
    // a hit stop holds the status, its frame count and the motion (an attacker's creeps on)
    bool dmg_tick = x->stop_damage > 0;   // (a tick of the fighter's own damage stop, its last one too)
    f32 bl_before = x->blend_left;
    x->stopped = (u8)ult_hitstop_tick(w, e);
    // Diddy clinging with Monkey Flip runs through the stop of his own scratch: the count shows (hitlag 5 .. 1) but the stick's motion and script go on and the box is gone the next record
    // (sp_diddy_s_hit 402 .. 407; claim ult.diddy.cling-pose)
    // (the scratch of SPECIAL_S_STICK_ATTACK, 0x1E9, holds both as a pummel does: sp_diddy_s_kick 598 .. 609, frame 17; claim ult.diddy.cling-attack)
    if (x->stopped && x->stop_damage == 0 && ult_special_cling_turned(w, e) && !strcmp(ult_char(w, e)->base.name, "diddy") && (x->status != 0x1E9)) x->stopped = 0;
    if (ult_brave_freeze(w, e)) x->stopped = 1;   // (Hero's size change stands him still: ult.brave.various-size)
    if (!x->stopped && ult_rod_victim_held(w, e)) x->stopped = 1;   // (the fighter on Isabelle's Fishing Rod stands in her stop: ult_ft_shizue_art_rod_hook.inc)
    if (!x->stopped && ult_demon_held_stop(w, e)) x->stopped = 1;   // (the fighter in Kazuya's Demon Slayer stands in his catch stop, 55g)
    if (!x->stopped && ult_pickel_piston_holds(w, e)) x->stopped = 1;   // (Steve's throw stands in the stop of his piston's hit on the thrown fighter, claim ult.pickel.piston)
    if (!x->stopped && ult_brave_slow_skip(w, e)) {   // (Hero's Slow: a creeping tick, only the motion and the move; ult.brave.various-slow)
        controller_update(w, e);
        x->motion_changed = 0;
        motion_update(w, e);
        motion_done(w, e);
        return;
    }
    if (!x->stopped && x->stop_quiet) {   // (the cape's stop is over: its control_no_stop goes)
        x->stop_quiet = 0;
        ult_energy_enable(e, ULT_KE_CONTROL_NO_STOP, false);
    }
    if (x->turn_wait > 0 && --x->turn_wait == 0) e->posture.facing = -e->posture.facing;   // (the cape's turn, through the stop; claim ult.hit.turn)
    if (x->stopped && x->elec_stop) ult_elec_stop_frame(w, e);
    if (x->stopped) {
        controller_update(w, e);
        ult_capture_stop_tick(w, e);
        if (ult_lua_common_has(w, e, x->status)) ult_lua_stop_line(w, e, 5);   // (EXEC_STOP of the damage statuses)
        // Simon's and Richter's down air turns into its bounce (fall_leaning_c, a jump's kinetic type) from its exec on the first tick of the hit stop: the exec line runs in the stop
        // (sp_simon_m_air_d 468; claim ult.simon.air-lw-bounce)
        if (x->status == UST_ATTACK_AIR && x->stopped_by_hit && x->stop_damage == 0 && simon_whip(w, e) && ult_lua_common_has(w, e, x->status)) {
            s32 m0 = x->motion;
            (void)ult_lua_exec(w, e);
            if (x->motion != m0) x->stop_frame0 = x->frame, x->status_frame++;   // (the new motion resumes from its own first frame when the stop ends; the status counted a frame in this stop record)
        }
        if (x->stopped_by_hit) ult_shield_recover(w, e);   // (the shield recovers through its owner's own hit stop: Fox's jab out of a parry, the recovery's delay out at 418 in the stop, shield_parry_act; claim ult.guard.parry)
        ult_damage_stop_frame(w, e);   // (the stick kept for DI and the SDI move: the engine's model of FighterControlModuleImpl::check_hit_stop_delay_command, claim ult.hit.sdi)
        // a damage motion's interpolation goes on through the stop
        // (the stop's last tick steps a blend that was running too, but not the one its end starts: Luigi's fireball, hitlag 3, weighs 0.3, 0.7, 1 on its three ticks, sp_luigi_neutral 384 .. 386;
        // the tumble's air motion at the end of a long stop shows the old pose once more, hits_smash_100 420; claim ult.hit.damage-motion-intp)
        if (x->blend_left > 0.0F && (x->stop_damage > 0 || (dmg_tick && bl_before > 0.0F))) x->blend_left -= 1.0F;
        if ((x->stop_hit_total > 0 || (x->sflag_hi >> 28 & 1u) || ult_brave_slow_mag(w, e) == 0.02F) && x->stop_damage == 0) motion_creep(w, e);   // (Sephiroth's counter slows its attacker: it creeps through the shield's stop)
        ult_kinetics_no_stop(w, e);   // (the energies a stop doesn't hold)
        // PREV_SITUATION_KIND is the situation the frame starts in, a stopped frame too: a landing in the record of a hit (the Squall Hammer's at sp_popo_hammer_air_hit 379) is
        // not seen again by the status's situation check in the stop's first record, which changed the landed motion a second time, from frame 0 (PB-X-ULTSIM)
        if (x->stopped_by_hit) x->prev_sit = (u8)e->situation;   // (an attacker's own stop only: a victim's keeps it, sp_koopa_nhit 396)
        return;
    }
    x->stop_age = 0;
    ult_tick_hit_records(&e->hit);   // ATTACK's rehit rate: a record clears after that many frames out of a stop (Mario's up special: 395 then 402; claim ult.hit.rehit)
    if (ult_brave_slow_mag(w, e) == 1.0F) x->status_frame++;   // (under Hero's Slow the creeping ticks count it: ult_brave_slow_skip)
    e->sm.frame = x->status_frame;
    x->prev_sit = (u8)e->situation;   // PREV_SITUATION_KIND: the situation the frame starts in
    ult_demon_ground_flags(w, e);   // (Kazuya's DISABLE_AIR_SPECIAL_S / _HI come back on the floor)
    air_time_work(w, e);   // (the once-per-air-time locks the floor, the ledge, death and the respawn give back: Falco, Wolf, Lucario, Yoshi, Mr. Game & Watch)
    if (ult_char(w, e)->own_agent == ult_hash40("lucario")) {   // the aura power rides the instance float 0x4c (FIGHTER_INSTANCE_WORK_ID_FLOAT_AURAPOWER): Extreme Speed's rush speed is rush_speed + 3 x it (5.03 at 0%, sp_lucario_uphit 356; claim ult.lucario.aura-power)
        extern f32 ult_lucario_aurapower(const World *w, const Entity *owner);
        (void)ult_wk_set_float(x, 0x4Cu, ult_lucario_aurapower(w, e));
        // the sound scripts' aura thresholds (FIGHTER_LUCARIO_INSTANCE_WORK_ID_FLOAT_SE_MIDDLE_AURAPOWER 0x4F / _SE_HIGH_AURAPOWER 0x50, param_aurapower se_middle_aurapower 1 /
        // se_high_aurapower 1.25): his specials' and smashes' scripts pick the small / middle / large sound by aura <= middle, <= high, else (left at 0 every pick was the large one:
        // se_lucario_special_n01_l where the game plays _s at 0 %, PB-E2-LU; claim ult.lucario.se-aura)
        (void)ult_wk_set_float(x, 0x4Fu, ult_vl(w, e, "param_aurapower", "se_middle_aurapower"));
        (void)ult_wk_set_float(x, 0x50u, ult_vl(w, e, "param_aurapower", "se_high_aurapower"));
        // the shot's charge for his sound script (FIGHTER_LUCARIO_SPECIAL_N_STATUS_WORK_ID_FLOAT_CHARGE_RATE 0x1000007 in SPECIAL_N_SHOOT 0x1E3: sound_specialnshoot picks its voice
        // at frame 8 by <= 0.45, <= 0.9; left at 0 it was always the short one, vc_lucario_001 where the full charge plays vc_lucario_013, sp_lucario_aurasphere 478)
        if (x->status == 0x1E3) {
            extern f32 ult_lucario_ball_charge(World * w, const Entity *owner);
            const f32 cr = ult_lucario_ball_charge(w, e);
            if (cr >= 0.0F) (void)ult_wk_set_float(x, 0x1000007u, cr);
        }
        // the down air's start speed (FIGHTER_LUCARIO_INSTANCE_WORK_ID_FLOAT_ATTACK_AIR_LW_SPEED 0x4E): param_private attack_air_lw_speed from the start of the match and on every floor contact; its
        // script reads it at frame 2 (SET_SPEED_EX) and the ATTACK_AIR loop lowers it by attack_air_lw_speed_dec per use (sp_lucario_smash 988: the gravity speed is +0.1, then -0.084 a tick; claim ult.lucario.dair-speed)
        if (e->situation == SM_GROUND) (void)ult_wk_set_float(x, 0x4Eu, ult_vl(w, e, "param_private", "attack_air_lw_speed"));
    }
    if (x->jostle_ignore > 0) x->jostle_ignore--;
    ult_shield_recover(w, e);
    controller_update(w, e);
    ult_element_frame(w, e);   // (Pyra / Mythra: ENABLE_CHANGE while the other form can take over)
    ult_shulk_frame(w, e);     // (Shulk: the Monado Arts menu)
    ult_brave_frame(w, e);     // (Hero: the magic points' recovery)
    ult_wario_frame(w, e);     // (Wario: the waft's gas, the bite's rate; ult_ft_wario.c)
    ult_shulk_tick(w, e);
    // Wii Fit's Deep Breathing waza rate (INSTANCE_WORK_ID_FLOAT_SPECIAL_LW_WAZA_RATE 0x4C): the failure's lua sets it to 0.7 and the C++ gives it back over param_special_lw
    // param_special_lw 0x202e02971b (732) ticks: 0.3 / 732 a tick (sp_wiifit_breath_hit 571: the second breath's rate 0.79003 = 0.0633 + 0.9367 x 0.7758, 185 ticks after
    // the failure's set; claim ult.wiifit.waza-restore)
    if (!strcmp(ult_char(w, e)->base.name, "wiifit")) {
        f32 wr = 1.0F;
        if (ult_wk_get_float(x, 0x4Cu, &wr) && wr < 1.0F && !x->stopped) {
            wr += (1.0F - ult_vl(w, e, "param_special_lw", "0x1f2070f5cd")) / ult_vl(w, e, "param_special_lw", "0x202e02971b");
            (void)ult_wk_set_float(x, 0x4Cu, wr > 1.0F ? 1.0F : wr);
        }
    }
    // R.O.B.'s Robo Burner fuel (FLOAT_BURNER_ENERGY_VALUE 0x4E): the C++ gives it back at param_special_hi recovery_energy (0.5) a tick outside the burner's statuses (478 .. 483), up to
    // energy_max_frame (sp_robot_burner_long: the second burner at 900 rises, the first having run dry at 494; claim ult.robot.burner-refill)
    if (!strcmp(ult_char(w, e)->base.name, "robot") && x->status != 478 && x->status != 483 && !x->stopped) {
        f32 fuel = 0.0F, mx = ult_vl(w, e, "param_special_hi", "energy_max_frame");
        if (ult_wk_written(x, 0x4Eu) && ult_wk_get_float(x, 0x4Eu, &fuel) && fuel < mx) {
            fuel += ult_vl(w, e, "param_special_hi", "recovery_energy");
            (void)ult_wk_set_float(x, 0x4Eu, fuel > mx ? mx : fuel);
        }
    }
    // a motion set by the previous tick's status change advances now; one set during this
    // tick's exec (JumpSquat -> Jump) shows frame 0 (motion_update)
    x->motion_changed = 0;
    if (x->elec_stop) ult_elec_stop_end(w, e);   // (its motion shows frame 0 on this record)
    ult_slip_tick(w, e);   // (the no-slip count of SLIP_DAMAGE, claim ult.hit.slip-disable)
    // PB-U-LAUNCHFX2 (claim ult.vfx.fly-dist): the tumble's flight length, STATUS_DAMAGE_WORK_FLOAT_FLY_DIST (the status float 8), which the C++ keeps and the status code
    // reads to start the flight aura (FighterStatusDamage__is_enable_damage_fly_effect: from fly_effect_aura_frame on, when it is at least fly_effect_aura_length). Nothing
    // wrote it: 0 kept the aura off once effect.prc's params were read. Each frame out of the stop adds the length of the last frame's move (the whole speed sum).
    if ((x->status == UST_DAMAGE_FLY || x->status == UST_DAMAGE_FLY_ROLL || x->status == UST_DAMAGE_FLY_METEOR) && !x->stopped) {
        f32 sp[2], fd = 0.0F;
        ult_sum_speed_all(e, sp);
        (void)ult_wk_get_float(x, 0x1000008u, &fd);
        (void)ult_wk_set_float(x, 0x1000008u, fd + sm_sqrtf(sp[0] * sp[0] + sp[1] * sp[1]));
    }
    ult_sound_luigi_plunger(w, e);
    ult_sound_blowaway(w, e);   // (the blowaway sound, once the flight reaches its distance: claim ult.audio.blowaway-dist)
    ult_reaction_tick(w, e);
    ult_status_exec(w, e);
    ult_damage_frame(w, e);
    const f32 fr_was = x->frame;
    motion_update(w, e);
    ult_bayo_guns_tick(w, e);   // (Bayonetta's Bullet Arts: the hold frame's stop and the guns' shots, after the advance and its script)
    // Villager's slingshot lets its pellet go at its motion's frame 9 (forward air) / 12 (back air): the slingshot's own game_attackairf / _b (ArticleModule::shoot), its frame the fighter's
    // (sp_murabito_smash 796; claim ult.murabito.slingshot-bullet)
    if (x->status == UST_ATTACK_AIR && x->motion >= 0 && (ult_char(w, e)->own_agent == ult_hash40("murabito") || ult_char(w, e)->own_agent == ult_hash40("shizue"))) {   // (Isabelle's slingshot: the same scripts, sp_shizue_r6_sling_bf 409 / 572)
        const u64 mk = ult_motion_def(w, e, x->motion)->kind;
        const f32 at = mk == ult_hash40("attack_air_f") ? 9.0F : mk == ult_hash40("attack_air_b") ? 12.0F : -1.0F;
        if (at >= 0.0F && fr_was < at && x->frame >= at && !x->motion_changed) ult_article_sling_shot(w, e, at > 10.0F);
    }
    motion_done(w, e);
}

static void move(World *w, Entity *e)
{
    if (e->kind == SM_KIND_ARTICLE) { ult_article_move(w, e); return; }
    if (e->kind != SM_KIND_FIGHTER) return;
    if (e->fighter.role == SM_BODY_COMPANION && ult_is_tico(w, e)) { ult_tico_move(w, e); return; }
    UltExt *x = ult_ext(e);
    if (x->status < 0) return;   // (no status: the limbo of a form the swap woke)
    if (!x->stopped && ult_brave_slow_creeping(w, e)) {   // (Hero's Slow: the energies' speeds a quarter of a step)
        ult_kinetics_slow_creep(w, e, ult_brave_slow_mag(w, e));
        return;
    }
    if (x->stopped) {
        // an attacker's creeping motion moves it by its root motion; nothing else runs (but its
        // jostle depth, cleared by the hit, returning: claim ult.hit.stop-jostle)
        if ((x->stop_hit_total > 0 || (x->sflag_hi >> 28 & 1u)) && x->stop_damage == 0 && ult_stop_creeps(w, e)) ult_kinetics_creep(w, e);
        ult_kinetics_stop_jostle(w, e);
        if ((x->stop_hit > 0 || x->stopped_by_hit) && x->stop_damage == 0 && x->inflicted != 2 && !ult_ryu_keeps_depth(w, e)) {   // (a no_stop_intp motion keeps it: Ryu's / Ken's / Terry's normals, Roy's up smash, claims ult.ryu.stop-depth, ult.w51a.stop-depth-nsi; the last stop tick steps too: sp_roy_nrm_air2 352; a shield contact holds the depth through the stop: shield_jab_mario 412 .. 415, z 0.1 until the stop ends)
            f32 dz = -e->posture.pos.z;
            e->posture.pos.z += dz > 0.1F ? 0.1F : dz < -0.1F ? -0.1F : dz;
        }
        // a moving floor carries a fighter in a stop too (the floor moves, not the fighter; Melee's mpGetSpeed
        // carry runs through hitlag as well): research/crossgame.md §17, claim ult.ground.stop-carry. Ultimate's
        // own stages here don't move, so only another game's moving floors (and runtime pieces) do this.
        Vec2 fs;
        if (e->situation == SM_GROUND && e->coll.floor_line >= 0 &&
            env_floor_carry(w, e->coll.floor_line, (Vec2){ e->posture.pos.x, e->posture.pos.y }, &fs) && (fs.x != 0.0F || fs.y != 0.0F)) {
            e->posture.pos.x += fs.x;
            e->posture.pos.y += fs.y;
        }
        return;
    }
    if (ult_cliff_move(w, e)) return;   // the ledge statuses, the revival: placed, not moved (ult_cliff.c)
    ult_kinetics_update(w, e);
    ult_start_turn_tick(w, e);   // (the B-reversal at the status's frame 3, after its move)
}

// The statuses whose position the ledge (or the revival platform) gives: no ground correction.
static bool placed(s32 s)
{
    return s == UST_CLIFF_CATCH_MOVE || s == UST_CLIFF_CATCH || s == UST_CLIFF_WAIT || s == UST_CLIFF_ATTACK ||
           s == UST_CLIFF_CLIMB || s == UST_CLIFF_ESCAPE || s == UST_CLIFF_JUMP1 || s == UST_REBIRTH;
}

// Olimar's Winged Pikmin flight time (FIGHTER_PIKMIN_INSTANCE_WORK_ID_FLOAT_SPECIAL_HI_FRAME 0x4C): the lua only reads it (SPECIAL_HI_WAIT's fn_18de0: not above 0 -> SPECIAL_HI_END)
// and the C++ counts it down. Recorded (sp_pikmin_wing_long, the special button held: the flight climbs at its top speed): SPECIAL_HI at 351, SPECIAL_HI_WAIT at 370, SPECIAL_HI_END at
// 491, param_special_hi limit_frame (140) records after the launch; so it is limit_frame at the launch and one less after every record of SPECIAL_HI and SPECIAL_HI_WAIT. Not counted,
// the held flight climbed for good and was KO'd at the top (playtest 2026-12-19, 152202_ultimate_olimar-fox note 3). Claim ult.pikmin.wing-time.
static void pikmin_wing_frame(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if ((x->status != 478 && x->status != 485) || x->stopped || strcmp(ult_char(w, e)->base.name, "pikmin")) return;
    f32 v = 0.0F;
    if (x->status == 478 && x->status_frame == 0) v = ult_vl(w, e, "param_special_hi", "limit_frame");
    else (void)ult_wk_get_float(x, 0x4Cu, &v);
    (void)ult_wk_set_float(x, 0x4Cu, v - 1.0F);
}

// The status's main, a status change it asks for processed at once and the new status's main in the same tick (up to 4 deep; edges: Turn ends -> Wait -> Walk, one record).
// The special catches run it for the victim in the tick of the contact (ult_catch_special.c: the game's victim chain CATCHED_GANON -> CATCHED_AIR_END_GANON is one record).
void ult_status_chain(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    ult_tantan_tick(w, e);   // (Min Min's once-per-air-time hop, claim ult.tantan.air-hop-ground)
    for (int depth = 0; depth < 4 && !x->stopped; depth++) {
        s32 before = x->status;
        if (depth > 0 || !ult_act_cancel(w, e)) ult_status_main(w, e);   // (rule.act.* / Turbo-always: the rhythm fight's mode, off by default; ult_status.c)
        if (x->next_status >= 0) {
            s32 s = x->next_status, pp = x->prev_status;
            bool intr = x->next_interrupt;
            bool ran = x->status_frame > 0 && !strcmp(ult_char(w, e)->base.name, "tantan");   // (Min Min's ATTACK_WAIT is interrupted into WAIT after it ran: PREV_STATUS_KIND is the status it leaves, sp_tantan_side 414)
            x->next_status = -1;
            x->next_interrupt = 0;
            if (intr) x->chg_from = (s16)pp;
            ult_change_status(w, e, s);
            x->chg_from = -1;
            if (intr && !ran) x->prev_status = pp;   // (an interrupt: PREV_STATUS_KIND stays the status before the one it replaced; Samus's side special 0 -> 477 -> 493, sp_samus_missile)
        }
        ult_brave_after_exec(w, e);   // (Hero's Hocus Pocus drew Sleep: his start status hands over to SLEEP_START in the tick it began)
        ult_cpp_after_main(w, e);
        ult_element_after_exec(w, e);   // (a Pokemon's down special: its request, raised by the check's native, puts SPECIAL_LW over what the common code chose)
        if (x->status == before) break;
        // ref: claim ult.captain.raptor-fall-land: the reaction's end puts the fighter into DAMAGE_FALL and the game runs its main from the next tick (a fighter on the floor the same tick shows state 79 in the air for a record, then lands)
        if (ULT_DFLY(before) && x->status == UST_DAMAGE_FALL) break;
    }
    pikmin_wing_frame(w, e);
}

// The ground correction, then the status's main.
static void collide(World *w, Entity *e)
{
    if (e->kind == SM_KIND_ARTICLE) { ult_article_collide(w, e); return; }
    if (e->kind != SM_KIND_FIGHTER) return;
    if (e->fighter.role == SM_BODY_COMPANION && ult_is_tico(w, e)) { ult_tico_collide(w, e); return; }
    UltExt *x = ult_ext(e);
    if (x->status < 0) return;   // (the limbo)
    // A split match (sm_split.h): a fighter whose held fighter went to sleep on the other side lets go, to its Wait or Fall. The victim's side of the
    // link can be gone before the swap (a hold the victim left with captured_by cleared), and the holder kept pummelling, then threw the dormant body,
    // moving it while it slept (frontend_split, one game four players, 2427). The wake's release (ult_split.c wake_release) covers the other order.
    if (x->catch_target >= 0 && x->catch_target < w->nentities && w->entities[x->catch_target].kind == SM_KIND_DORMANT) {
        x->catch_target = -1;
        x->throw_pending = 0;
        if (x->status >= UST_CATCH && x->status <= UST_THROW) ult_change_status(w, e, e->situation == SM_GROUND ? UST_WAIT : UST_FALL);
    }
    bool place_air = false;
    if (e->fighter.role == SM_BODY_PARTNER) ult_nana_collide(w, e);
    if (x->status == 0xF4) ult_yoshi_egg_motion(w, e);   // (Egg Lay's egg state: the motion is the invalid one from its second record, claim ult.yoshi.egg-lay-egg)
    if (x->status == UST_SPECIAL_HI) (void)ult_lua_fix_camera(w, e);   // (Fire Fox's stick decision and turn, ult.fox.firefox-decide)
    if (x->status == 511) (void)ult_lua_map_correction(w, e);   // (also in a hit stop: sp_kirby_stone_hit 420)   // (Kirby's Stone sets its fall in the air before the ground correction: shown the tick it runs, falling from the next; the ground branch ends it the tick after the landing; ult.kirby.stone-fall)
    // a thrown fighter follows the thrower's model (its status set by the thrower's main this frame)
    if (x->status == UST_THROWN && x->captured_by >= 0 && x->captured_by < w->nentities && (ult_special_dive_thrown(w, &w->entities[x->captured_by]) || (x->prev_status == 0x1B4 && !strcmp(ult_char(w, &w->entities[x->captured_by])->base.name, "master")))) {}   // (Byleth overtake: the fighter on the whip stays at the tip, ult_ft_master.c; Falcon Dive's throw leaves the victim where he was clung: sp_captain_dive_hit 364 .. 365)
    else if (x->status == UST_THROWN || (ult_special_constrained(x->status) && x->captured_by >= 0)) { if (!ult_special_air_end_pending(w, e) && !ult_gaogaen_return_due(w, e)) ult_thrown_place(w, e); }
    else if (ult_yoshi_swallowed(e)) ult_yoshi_swallow_place(w, e);   // (Egg Lay's victim hangs from the tongue after the swallow, claim ult.yoshi.egg-swallow)
    else if ((x->status == UST_CAPTURE_PULLED || x->status == UST_CAPTURE_WAIT || x->status == UST_CAPTURE_DAMAGE) && x->captured_by >= 0 && x->captured_by < w->nentities &&
             (!strcmp(ult_char(w, &w->entities[x->captured_by])->base.name, "snake") || !strcmp(ult_char(w, &w->entities[x->captured_by])->base.name, "wiifit"))) {   // (Wii Fit's grab lifts the fighter the same way: pos y 7.36 and the air with one jump used in the pull's second record, sp_wiifit_nrm_grab_f_grab_d 479; claim ult.w51f.wiifit-lift)
        // Snake lifts the held fighter off the floor (the pull's first step is (-3.75, +3.74) and the rest follow his throw joint): no ground correction, the air from the pull's second
        // record with one jump used (claim ult.snake.capture-clip)
        if (x->status_frame >= 1 && e->situation == SM_GROUND) { e->situation = SM_AIR; x->jump_count = 1; }
    }
    else if ((x->status == UST_CAPTURE_PULLED || x->status == UST_CAPTURE_WAIT || x->status == UST_CAPTURE_DAMAGE) && x->captured_by >= 0 && x->captured_by < w->nentities &&
             !strcmp(ult_char(w, &w->entities[x->captured_by])->base.name, "rockman")) {
        // Mega Man holds the fighter up at his raised arm (the pull takes its Rot to his throw joint, y 8.2 over the floor) and it keeps the ground: no ground
        // correction, no air (sp_rockman_nrm_grab_f 460 .. 518: ground true, situation 0, y 1.4 .. 8.9; PT1231b, claim ult.rockman.capture-lift)
    }
    else if (ULT_DFLY(x->status) && e->situation == SM_AIR && x->stop_damage <= 0 && x->reaction_frame <= 0.0F && x->motion_ended) {
        // claim ult.captain.raptor-fall-land: the reaction's end this tick puts the fighter into DAMAGE_FALL, and the game lands it only from the next tick (the record keeps the air at the floor's height)
        s32 jc = x->jump_count, af = x->air_frame;
        ult_env_update(w, e);
        if (e->situation == SM_GROUND) {
            e->situation = SM_AIR;
            x->jump_count = jc;
            x->air_frame = af;
        }
    } else if (!placed(x->status) && !ult_pickel_uncorrected(w, e) && !(x->status >= 0xE6 && x->status <= 0xEA && x->captured_by >= 0)) {   // (a swallowed fighter is placed by its status's code, in the air: ult_catch_special.c)
        // an attacker airborne at the floor's height in its own hit stop stays in the air (nothing moves, so no landing: Mario's Super Jump Punch on a shield, shield_upb_mario_fox 404 .. 408,
        // the air from its second frame through the stop; claim ult.hit.stop-air)
        bool hold_air = x->stopped && x->stopped_by_hit && x->stop_damage == 0 && x->inflicted == 2 && e->situation == SM_AIR;   // (a body hit lands it again in the stop: sp_mario_up 384)
        s32 jc = x->jump_count, af = x->air_frame;
        // a place mark in the air (ult_split.c wake: WAIT on the ground with no floor line): the probe places after the frame's ground pass, so WAIT's first
        // update still sees the ground and the next tick's pass finds no floor (claim ult.playtest.place-air)
        place_air = x->status == UST_WAIT && x->status_frame <= 1 && e->situation == SM_GROUND && e->coll.floor_line < 0;
        if (!place_air) ult_env_update(w, e);
        if (hold_air && e->situation == SM_GROUND) {
            e->situation = SM_AIR;
            x->jump_count = jc;
            x->air_frame = af;
        }
    }
    ult_wall_tick(w, e);   // (the wall cling's counters and the clinging body kept on its wall, ult_wall.c)
    ult_tread_tick(w, e);
    ult_bury_offset(w, e);
    ult_special_catch_tick(w, e);
    ult_master_catch_tick(w, e);   // (Byleth's Sword of the Creator catches the fighter it has carried to its tip: ult_ft_master.c)
    ult_grapple_tick(w, e);
    ult_furafura_tick(w, e);
    ult_sonic_spin_charge_tick(w, e);
    ult_pikmin_chain_main(w, e);   // (Olimar's Chain: the CATCH status's motion rate, hold and end follow the Pikmin; ult_ft_pikmin_art_chain.inc)
    ult_kamui_lance_floor(w, e);   // (Corrin's air Dragon Lunge meeting the floor: SPECIAL_S_WALL, ult_ft_kamui.c)
    ult_rockman_leafshield_tick(w, e);   // (Mega Man's held Leaf Shield thrown by his frame code: ult_ft_rockman_art_leafshield.inc)
    ult_status_chain(w, e);
    ult_meters_after_main(w, e);   // (Robin's tome recharge: ult_meters.c)
    if (place_air && e->situation == SM_GROUND) {   // (the frame's ground pass, after WAIT's update: no floor, one jump spent)
        ult_set_situation(w, e, SM_AIR);
        if (x->jump_count < 1) x->jump_count = 1;
    }
    ult_pikmin_chain_late(w, e);   // (... and the throw's states, which the status's init has just chosen)
    ult_special_catch_after(w, e);
    ult_bury_exit(w, e);
    if (!x->stopped) ult_fighter_fx_frame(w, e);   // (Byleth's sword aura: his frame code reads the flags his scripts raise; ult_ft_fxnat.c)
    // Greninja's hold of the side special (his C++, after the status's main): its start is a status change like the main's, and the new status's main runs in the tick
    if (!x->stopped && ult_gekkouga_hold(w, e) && x->next_status >= 0) {
        s32 s = x->next_status;
        x->next_status = -1;
        ult_change_status(w, e, s);
        ult_status_main(w, e);
        if (x->next_status >= 0) {
            s = x->next_status;
            x->next_status = -1;
            ult_change_status(w, e, s);
        }
    }
    // an interpreted special's main goes on through its own attack's hit stop (the energies and the motion stand still): the Roller's walk keeps counting its speed down and sets the stop
    // energy's speed every frame of it (sp_inkling_roller 367 .. 375; claim ult.lua.main-in-hit-stop)
    if (x->stopped && x->stopped_by_hit && x->stop_damage == 0 && x->status > UST_ENTRY && ult_lua_has(w, e, x->status) && !ult_lua_exec_stop(w, e)) (void)ult_lua_main(w, e);   // (a status that registers an EXEC_STOP line runs that in the stop, else its main: Inkling's walk counts on, Meta Knight's Drill Rush stands; claim ult.lua.exec-stop)
    else if (x->stopped && x->stopped_by_hit && x->stop_damage == 0 && x->status == UST_ATTACK && ult_lua_common_has(w, e, x->status)) (void)ult_lua_main(w, e);   // (the jab runs its main in its own hit stop too: check_100_count_button counts the attack button's edges there (IS_STOP), so a tap in the stop starts the rapid jab; claim ult.attack.jab-stop-count)
    // Pac-Man's chase and dash run their main loop once more in the stop's first tick, after the energy's one step: the move's power follows the speed (sp_pacman_pellet 360: 4.409 -> 4.491; claim ult.pacman.pellet-stop-step)
    if (x->stopped && x->stopped_by_hit && x->stop_damage == 0 && x->stop_age == 1 && x->status > UST_ENTRY && !strcmp(ult_char(w, e)->base.name, "pacman") && ult_lua_has(w, e, x->status)) (void)ult_lua_main(w, e);
    // Luigi's Green Missile ends in the record after its hit, through the hit stop (SPECIAL_S_RAM's main asks for SPECIAL_S_END once the contact is flagged; sp_luigi_missile_series 526: the end
    // status begins in the first record of the stop). Claim ult.luigi.missile-hit-end
    if (x->stopped && x->stopped_by_hit && x->next_status >= 0 && ((x->status == 482 && (!strcmp(ult_char(w, e)->base.name, "luigi") || !strcmp(ult_char(w, e)->base.name, "sonic"))) || (x->status == 479 && !strcmp(ult_char(w, e)->base.name, "ridley")) || (x->status == 509 && !strcmp(ult_char(w, e)->base.name, "murabito")))) {   // (Villager's chop on the tree likewise: DEFOREST_HIT from the record after it, sp_murabito_timber 587, claim ult.murabito.deforest-hit; Ridley's Skewer likewise: SPECIAL_LW_FINISH from the record after the stab, sp_ridley_dwnhit 395; ult.ridley.skewer-catch)
        s32 s = x->next_status;
        x->next_status = -1;
        ult_change_status(w, e, s);
        x->stop_frame0 = x->frame;   // (the new status's motion resumes from its own first frame, not the old motion's frame the stop began at: Sonic's Homing Attack, sp_sonic_homing_hit 423)
        if (x->status == 510 && !strcmp(ult_char(w, e)->base.name, "murabito")) x->stop_frame0 -= 0.01656663F;   // (the chop's DEFOREST_HIT resumes at 0.98343337, not 1: the offset is the game's, fitted on sp_murabito_timber 601; claim ult.murabito.deforest-hit)
    }
    // a ground DAMAGE pushed past the floor's end by its hit's own slide (ult_env.c, claim ult.w53f.damage-edge-slide) is in the air in the stop's record: DAMAGE's main asks MISS_FOOT (128) there
    // while its reaction is still running (status_Damage_Main: the fall term on, situation air, END_REACTION off), and the status begins in that same stopped record (sp_ike_nrm_utilt_dtilt_jab 1039)
    if (x->stopped && x->status == UST_DAMAGE && x->status_frame == 0 && e->situation == SM_AIR && x->next_status < 0 && ult_lua_has(w, e, 128)) ult_change_status(w, e, 128);
    if (x->stopped && x->stopped_by_hit) ult_cpp_hit_stop(w, e);   // (Banjo's Beak Bomb: the exec's speed change shows in the stop, ult.buddy.beakbomb-hit)
    // Lucario's Extreme Speed (478): the loop's set_situation(AIR) calls after the first land again within their tick when no speed lifted him (flash_land == this tick; ult_lua.c n_s_set_situation,
    // claim ult.lucario.rush-air-tick)
    if (x->flash_land == w->tick && e->situation == SM_AIR && x->status == 478 && !strcmp(ult_char(w, e)->base.name, "lucario")) {
        f32 sp[2];
        ult_sum_speed(e, sp);
        if (sp[1] <= 0.0F) ult_set_situation(w, e, SM_GROUND);
        x->flash_land = 0;
    }
    // the frame's slope! commands taken, the legs' IK blends counted (the pose from now on)
    ult_slope_update(w, e);
    if (!x->stopped) ult_cliff_frame_end(w, e);
}

// Bayonetta's air specials given back (claim ult.bayonetta.air-give-back). Her own lines of the landings (LANDING_FALL_SPECIAL, LANDING, LANDING_LIGHT, LANDING_ATTACK_AIR,
// LANDING_DAMAGE_LIGHT init) and of the ledge, the down, the techs, the pull of a grab and the wall bounce (CLIFF_CATCH, DOWN, PASSIVE, PASSIVE_FB, CAPTURE_PULLED,
// DAMAGE_FLY_REFLECT_D, ITEM_SHOOT_LANDING, LADDER_CATCH, SWIM_DIVE, GIMMICK_TORNADO main) open with fn_d730: the air side special's use count and reuse frames to 0, its lock
// DISABLE_AIR_SPECIAL_S off, Witch Twist's use count to 0 and its DISABLE_AIR_SPECIAL_HI / SPECIAL_HI_AFTER_ACTION off, and the special landing's lag
// IW_FLOAT_SPECIAL_LANDING_FRAME (0x50) to 0; GIMMICK_BARREL / _SPRING_JUMP main the same without the float (fn_d7f0, fn_d920). Several of these statuses run on the hand
// port, which does not know her lines (LANDING_FALL_SPECIAL's pre is the common one: ult_lua.c own_common_override), so after her first side special or Witch Twist the lag
// stayed: every later landing was LANDING_FALL_SPECIAL (her LANDING pre interrupts into it while the float is above 0, ult_lua_nat.c) and the air side special never came back
// (the player's bayonetta-fox notes of 2026-12-31, tick 6543: "locked from pressing B for side B"). Death and the respawn by the same meaning.
// ref: lua2cpp_bayonetta fn_d730 / fn_d7f0 / fn_d920 and the lines above (tools/ultimate_lift.py status)
static void bayonetta_air_give_back(UltExt *x, s32 status)
{
    static s32 s_st[20];
    static u8 s_float[20];
    static u32 s_n;
    if (!s_n) {
        static const struct { const char *name; u8 flt; } kGive[] = {
            { "LANDING_FALL_SPECIAL", 1 }, { "LANDING", 1 }, { "LANDING_LIGHT", 1 }, { "LANDING_ATTACK_AIR", 1 }, { "LANDING_DAMAGE_LIGHT", 1 }, { "CAPTURE_PULLED", 1 },
            { "CLIFF_CATCH", 1 }, { "DAMAGE_FLY_REFLECT_D", 1 }, { "DOWN", 1 }, { "ITEM_SHOOT_LANDING", 1 }, { "LADDER_CATCH", 1 }, { "PASSIVE", 1 }, { "PASSIVE_FB", 1 },
            { "SWIM_DIVE", 1 }, { "GIMMICK_TORNADO", 1 }, { "GIMMICK_BARREL", 0 }, { "GIMMICK_SPRING_JUMP", 0 }, { "DEAD", 1 }, { "REBIRTH", 1 },
        };
        for (u32 i = 0; i < sizeof kGive / sizeof kGive[0] && s_n < sizeof s_st / sizeof s_st[0]; i++) {
            char nm[64];
            bool ok = false;
            snprintf(nm, sizeof nm, "FIGHTER_STATUS_KIND_%s", kGive[i].name);
            const u32 v = ult_lua_cval(nm, &ok);
            if (ok) s_st[s_n] = (s32)v, s_float[s_n] = kGive[i].flt, s_n++;
        }
        if (!s_n) s_n = 1, s_st[0] = -2;   // (no constants: nothing matches)
    }
    for (u32 i = 0; i < s_n; i++) {
        if (s_st[i] != status) continue;
        // (LANDING, LANDING_LIGHT and LANDING_ATTACK_AIR run her own pre, which hands over to LANDING_FALL_SPECIAL while the float is above 0: that one gives back)
        if ((status == UST_LANDING || status == UST_LANDING_LIGHT || status == UST_LANDING_ATTACK_AIR) && x->wf[0x50] > 0.0F) return;
        (void)ult_wk_set_int(x, 0x100000BDu, 0);   // (IW_INT_SPECIAL_AIR_S_USED_COUNT)
        (void)ult_wk_set_int(x, 0x100000BEu, 0);   // (IW_INT_SPECIAL_AIR_S_REUSE_FRAME)
        (void)ult_wk_set_flag(x, 0x200000E2u, false);   // (IW_FLAG_DISABLE_AIR_SPECIAL_S)
        (void)ult_wk_set_int(x, 0x100000C1u, 0);   // (IW_INT_SPECIAL_HI_USED_COUNT)
        (void)ult_wk_set_flag(x, 0x200000E4u, false);   // (IW_FLAG_DISABLE_AIR_SPECIAL_HI)
        (void)ult_wk_set_flag(x, 0x200000E5u, false);   // (IW_FLAG_SPECIAL_HI_AFTER_ACTION)
        if (s_float[i]) (void)ult_wk_set_float(x, 0x50u, 0.0F);   // (IW_FLOAT_SPECIAL_LANDING_FRAME)
        return;
    }
}

// ref: StatusModule::change_status — the old status's end/exit, then the new one's pre (situation,
// kinetic type) and init (motion, work); the status frame restarts at 0.
void ult_change_status(World *w, Entity *e, s32 status)
{
    UltExt *x = ult_ext(e);
    status = ult_ryu_turn_redirect(w, e, status);   // (Ryu / Ken: TURN's pre walks backward when the opponent is in front, ult_ft_ryu.c)
    status = ult_pickel_n3_redirect(w, e, status);
    if (status != UST_DEMO && status != UST_ENTRY) x->in_play = 1;
    s32 old = x->status;
    // a hit that puts the victim back on the ground on the tick its stop ends goes on to the landing before correctDamageVector is reached: the probe logs no di event for that tick
    // (sp_pitb_m_ftilt 446; claim ult.hit.landing-no-di)
    if (old == UST_DAMAGE_AIR && status == UST_LANDING)
        for (u32 hi = 0; hi < w->hitlog.n; hi++)
            if (w->hitlog.ev[hi].kind == ULT_HEV_DI && w->hitlog.ev[hi].victim == (s8)entity_index(w, e)) w->hitlog.ev[hi].mute = 1;
    s16 intr_from = x->chg_from;   // (the status an interrupting pre replaced: Min Min's ATTACK_WAIT asks PREV_STATUS_KIND, claim ult.tantan.attack-interrupt)
    x->st_lr = x->lr_prev;
    x->jfix_on = 0;   // (the fixed margins last the status; the next one's script or main sets them again)
    ult_status_exit(w, e, old, status);
    // ModelModule::set_joint_rotate holds only for the status that set it (Bowser's breath sets the head 45 degrees down every tick of SPECIAL_N and the next Wait shows it straight again,
    // sp_koopa_ground 388); claim ult.lua.joint-rotate-status
    // Piranha Plant's Long-Stem Strike keeps its pot's turn ("rot", "top") from the charge into the bite and the fall end: the game's first record of each shows the tilted pot, the
    // cleared one stood upright for that record (sp_packun_lw_tilt 407, 457, 627, 650; claim ult.packun.lw-hit-ground)
    if (e->kind == SM_KIND_FIGHTER && old != status && !(status >= 494 && status <= 497 && ult_char(w, e)->own_agent == ult_hash40("packun"))) ult_joint_rotate_clear_all(e);
    // ref: common sub_landing_uniq_process_init_main_param: a landing out of an air dodge past its cancel frame (the motion has a cancel frame and is in it) plays at rate 1, not stretched over
    // IW_FLOAT_LANDING_FRAME; the slide motion always is (tech2_hitstun 513: 30 ticks at rate 1, the sim's 10 at 3; claim ult.escape-air.landing-after-cancel)
    if (old == UST_ESCAPE_AIR && status == UST_LANDING && x->landing_frame > 0.0F && !ult_sflag(x, 0x12) && ult_dodge_cancel_open(w, e)) x->landing_frame = 0.0F;
    status = ult_brave_status_redirect(w, e, status);   // (Hero's Crash: the change to the crash end is his death)
    ult_tune_action(w, e, status);   // (lab mode's recorder: the action the reads that follow belong to)
    // ref: AttackModule / CatchModule / HitModule notify on a status change: attacks and catch
    // boxes go, the whole-body hit status returns to normal
    // (Steve's swing variants keep theirs: ult_pickel_keeps_attack)
    bool keep_attack = ult_pickel_keeps_attack(e, old, status);
    // Bowser's Bowser Bomb: the dive (484) takes over the first status' attack slot (its first record sweeps from the hitbox the status before left, sp_koopa_ground 658; claim ult.koopa.dive-slot)
    if (!keep_attack && old == 483 && status == 484 && e->kind == SM_KIND_FIGHTER &&
        (!strcmp(ult_char(w, e)->base.name, "koopa") || !strcmp(ult_char(w, e)->base.name, "koopag"))) keep_attack = true;   // (Giga Bowser's dive likewise: sp_koopag_art 684)
    x->keep_atk = 0;   // (init_settings' FS_KEEP_ATTACK, set by the new status's pre below: the attacks are cleared after it)
    ult_hit_clear_grabs(e);
    u8 body_kept = e->hit.body.state, whole_kept = x->whole_lua;   // (FS_KEEP_HIT, init_settings' last argument 0x20: the shield break's fall keeps the fly's invincibility; claim ult.shield.break-hit-keep)
    e->hit.body.state = SM_HURT_NORMAL;
    x->whole_lua = 0;
    if (status != 0xF4) x->xg_egg = 0;   // (another game's egg: only YOSHI_EGG, set before its init reads its params)
    ult_brave_status_entered(w, e, status);   // (Hero's Steel: invincible from the first record)
    ult_meters_status(w, e, old, status);   // (a KO: Joker's gauge, Kazuya's Rage; a revival: Banjo's feathers)
    x->from_special = (x->chg_from >= 0 ? x->chg_from : old) >= UST_SPECIAL_N && status >= UST_SPECIAL_N && ((x->chg_from >= 0 ? x->chg_from : old) != status ||
                                                                                                        (status == 510 && !strcmp(ult_char(w, e)->base.name, "donkey")));   // (Donkey Kong's Hand Slap enters its own loop status again on every press: the same late frame-1 rate op, claim ult.acmd.rate-late-restart)   // (ult.acmd.rate-late reads it; an interrupt (a special's pre sending the dispatcher on) counts as the status before it)
    x->chg_from = -1;
    for (u32 i = 0; i < e->hit.body.nhurt; i++) e->hit.hurt[i].state = (u8)(SM_HURT_NORMAL + (ult_char(w, e)->hurt[i].off ? 3 : 0));
    x->prev_inflicted = x->inflicted;
    if (status != UST_ATTACK) x->combo_connect = 0, x->combo_count = 0;
    {   // (ComboModule's count goes with the attack statuses 0x27..0x36 chained; the count outlives the attack's end by one status of up to 2 frames: Fox's jab ends the tick the next A is
        // pressed, the Wait of one tick and the next jab is attack_12; claim ult.input.jab-chain-whiff)
        bool new_atk = status >= UST_ATTACK && status <= 0x36, old_atk = old >= UST_ATTACK && old <= 0x36;
        if (new_atk ? (!old_atk && (x->status_frame > 2 || status == UST_ATTACK_S4_START)) : !old_atk) x->combo_n = 0, x->combo_kind = -1;   // (a smash starts at count 1 after a Wait of any length: sp_ryu_fsmash 501, the held smash's S4 asked for attack_s4_s2; claim ult.attack.smash-combo-reset)
    }
    if (status != UST_GUARD_ON && status != UST_GUARD && status != UST_GUARD_DAMAGE && status != UST_GUARD_OFF) e->hit.shield.active = 0;
    // the absorber goes with the status: no status turns it off and each that has one turns it on in its own init (PSI Magnet's hold and hit; claim ult.absorber.status-off).
    // Kept, a Ness hit out of his magnet ate the next projectile in any status and was put in SPECIAL_LW_HIT (fuzzer softlock special_lw_hold, PB-W-I1)
    if (e->kind == SM_KIND_FIGHTER) e->hit.reflect.mode &= (u8)~SM_RFL_ABSORB;
    // AttackModule::set_power_mul_status, which the game's C++ sets around these statuses (claim ult.attack.power-mul): a smash released
    // out of its hold hits for 1 + attack_*_smash_hold_attack_up x (frames held / hold frames); an aerial out of a short hop takes
    // mini_jump_attack_mul. The multiplier goes with the status.
    {
        f32 pm = 0.0F, dm = 0.0F;
        if ((status == UST_ATTACK_S4 && old == UST_ATTACK_S4_HOLD) || (status == UST_ATTACK_HI4 && old == UST_ATTACK_HI4_HOLD) ||
            (status == UST_ATTACK_LW4 && old == UST_ATTACK_LW4_HOLD)) {
            const char *up = status == UST_ATTACK_S4 ? "attack_s4_smash_hold_attack_up"
                             : status == UST_ATTACK_HI4 ? "attack_hi4_smash_hold_attack_up" : "attack_lw4_smash_hold_attack_up";
            const char *hf = status == UST_ATTACK_S4 ? "attack_s4_hold_frame" : status == UST_ATTACK_HI4 ? "attack_hi4_hold_frame" : "attack_lw4_hold_frame";
            f32 held = (f32)x->status_frame, total = ult_fp(w, e, hf);
            if (held > total) held = total;
            // (the param is the multiplier at a full charge, 1.4)
            if (total > 0.0F) pm = 1.0F + (ult_fp(w, e, up) - 1.0F) * held / total;
        } else if (status == UST_ATTACK_AIR && x->mini_jump) {
            dm = sm_param_f(SM_P_ULT_MINI_JUMP_ATTACK_MUL, SM_PARAM_COMMON, w->tick);   // (common.prc's mini_jump_attack_mul 0.85, the lab parameter's default)
        }
        x->power_mul = pm, x->dmg_mul = dm;
    }
    if (status == UST_JUMP_AERIAL) x->mini_jump = 0;
    // Bayonetta's double jump gives Witch Twist back: her up special raises FIGHTER_BAYONETTA_INSTANCE_WORK_ID_FLAG_DISABLE_AIR_SPECIAL_HI (0x200000E4, the status's set at its
    // frame 10) and her air special check reads it; the code that lowers it on the jump is native and not read. One twist before the double jump and one after (the player's
    // bayonetta-fox note 1: the second twist after a double jump came out in the game and was a plain fall here; SSBWiki, Witch Twist; claim ult.bayonetta.twist-after-jump)
    if (status == UST_JUMP_AERIAL && ult_char(w, e)->own_agent == ult_hash40("bayonetta")) (void)ult_wk_set_flag(x, 0x200000E4u, false);
    if (ult_char(w, e)->own_agent == ult_hash40("bayonetta")) {
        bayonetta_air_give_back(x, status);
        ult_bayo_guns_reset(w, e);   // (the guns' set ends with the status: sub_81b450's status-change reset)
        ult_bayo_summon_leave(w, e, x->status, status);   // (a smash cut short gives the suit back)
    }
    if (status == 0x1E3 && ult_char(w, e)->own_agent == ult_hash40("rosetta")) ult_tico_recall(w, e);   // (Rosalina's SPECIAL_N_RETURN: the free Luma comes back, claim ult.tico.free)
    if ((old == UST_ESCAPE || old == UST_ESCAPE_F || old == UST_ESCAPE_B || old == UST_ESCAPE_AIR) && (status != old || old != UST_ESCAPE_AIR)) ult_escape_used_add(w, e, old);   // (the dodges' staleness, ult_attack.c)
    x->prev_status = ult_pickel_prev_fix(e, old);
    if (intr_from >= 0 && status >= 481 && status <= 497 && !strcmp(ult_char(w, e)->base.name, "tantan")) x->prev_status = intr_from;   // (only into ATTACK_WAIT: the later interrupts (to WAIT at the end of the move) name the status they leave, sp_tantan_side 414)
    // Witch Twist is one use of the move through its start (478) and its loop (493): the loop's hits don't stale one another (sp_bayonetta_twisthit 362 .. 381: 0.252 each, the end hit 3.78
    // like the first; claim ult.bayonetta.twist-one-use), so the entry into the loop keeps the status serial the stale use is made of
    if (!(old == 478 && status == 493 && !strcmp(ult_char(w, e)->base.name, "bayonetta"))) x->status_serial++;
    x->a100_hits = 0;
    x->atk_sleep = 0;
    // Steve's glide script turns the jostle off (game_specialhigliding, JostleModule::set_status(false)); the game keeps it off through the crash (DAMAGE_FLY_REFLECT_D) and the FALL_SPECIAL after it
    // (sp_pickel_steve_elytra 449 .. 451: neither fighter is pushed by the other where the sim pushed 0.13; claim ult.pickel.glide-crash). 2 marks the carry into the crash, 1 through the fall
    x->jostle_script_off = (old == UST_PK_HI_GLIDING && status == UST_DAMAGE_FLY_REFLECT_D && x->jostle_script_off && ult_pickel_is(w, e)) ? 2 : (old == UST_DAMAGE_FLY_REFLECT_D && x->jostle_script_off == 2) ? 1 : 0;
    x->mot_mul = 0.0F;   // (the motion energy's multiplier goes with the status)
    x->mot_muly_on = 0;
    // the status's armour and defence go with it (set_no_reaction_mode_status, HitModule::set_defense_mul_status; a game script's damage! sets the same mode): the new
    // status's init and script set them again (claim ult.armor.modes)
    x->nr_mode = 0;
    x->nr_value = 0.0F;
    x->def_mul = 0.0F;
    x->react_mul2 = 0.0F;   // (set_reaction_mul_2nd: the Ice status's init sets the quarter and nothing in the status code sets it back)
    x->mot_extra[0] = x->mot_extra[1] = 0.0F;
    x->status = status;
    x->status_frame = 0;
    x->cancel_forced = 0;
    u8 vis_was[ULT_VIS_SETS], vdef_was[ULT_VIS_SETS];   // (the picks before the change: FS_SUCCEEDS_KEEP_VISIBILITY below)
    memcpy(vis_was, x->vis_sel, sizeof vis_was), memcpy(vdef_was, x->vis_def, sizeof vdef_was);
    static int no_item_shield = -1;
    if (no_item_shield < 0) no_item_shield = getenv("SM_ULT_NOITEMSHIELD") != NULL;
    if (!no_item_shield) link_item_shield(w, e);   // (the Links' shield on the back while an item is in the hand; claim ult.link.item-shield-back)
    ult_vis_apply_default(w, e, 0, true);   // (the visibility sets go back to their status default; claim ult.model.visibility-status-default)
    ult_pikmin_status_entered(w, e, status);   // (Olimar's Pikmin follow his statuses on the same record: ult_ft_pikmin_art.inc)
    // a special that starts has used its command up (the buffer holds 10 ticks now: Wario's START would still see the press; claim ult.input.buffer-life)
    if (status >= UST_SPECIAL_N && status < 0x300 && x->pad.cmd) {
        for (int i = 17; i <= 20; i++) { x->pad.cmd &= ~(1u << i); x->pad.life[i] = 0; x->pad.hold &= ~(1u << i); }
    }
    x->dmg_hand = x->dmg_hand_next, x->dmg_hand_next = 0;
    // a hit gives the air dodge back, as does a new stock (claim ult.escape-air.once)
    if (status == UST_DAMAGE || status == UST_DAMAGE_AIR || ULT_DFLY(status) || status == UST_DAMAGE_FLY_ROLL ||
        status == UST_DEAD || status == UST_REBIRTH)
        ult_escape_air_restore(e);
    e->sm.id = status;
    e->sm.frame = 0;
    // status work is cleared but for the flags the new status's pre keeps (init_settings keep
    // masks): the fall statuses keep the fast fall (RESERVE_DIVE, GRAVITY_STABLE_UNABLE), Jump its
    // short-hop reservation
    u32 keep = 0;
    u32 keep_ints = 0;   // status ints kept (bit n: 0x11000000 | n)
    u32 keep_floats = 0; // status floats kept (bit n: 0x01000000 | n)
    if (status == UST_FALL || status == UST_FALL_AERIAL) keep = 1u << ULT_SF_DIVE | 1u << ULT_SF_GRAVITY_STABLE_UNABLE;
    if (status == UST_ATTACK_AIR || status == UST_ESCAPE_AIR) keep = 1u << ULT_SF_DIVE;   // (frontend play)
    if (status == UST_JUMP) keep = 1u << ULT_SF_JUMP_MINI;
    if (status == UST_WAIT) ult_spcmd_wait_refresh(w, e, old);   // (Ryu / Ken: the opponent side the lua pre reads is the fresh one)
    const s32 cliff_was = ult_lua_pre_cliff_kind(e);   // (the ending status's ledge check kind, for the new status's first check: ult_cliff_pre_kind)
    const bool lua_pre = ult_lua_pre(w, e, status, &keep, &keep_ints, &keep_floats);
    if (!lua_pre) ult_special_keep(status, &keep, &keep_ints), ult_lua_pre_cliff_clear(e);   // (ULT_LUA: the status's own pre sets the masks)
    if (status == UST_WAIT) ult_spcmd_wait_pre(w, e, old);   // (Ryu / Ken: Wait's pre interrupts into TURN_AUTO, 51c)
    // FS_SUCCEEDS_KEEP_VISIBILITY (init_settings' last argument 0x40, keep_atk bit 6): the new status keeps the sets' picks of the one before (Bowser Jr.'s cannon, picked in
    // SPECIAL_N's main, stays out through SPECIAL_N_HOLD and _SHOOT: sp_koopajr_nhold 430; claim ult.model.visibility-keep). A set whose status default the new pre changed keeps the new pick.
    if (x->keep_atk & 0x40) ult_vis_keep(w, e, vis_was, vdef_was);
    u32 cap_air = (old == UST_CAPTURE_PULLED || old == UST_CAPTURE_WAIT || old == UST_CAPTURE_DAMAGE) && (status == UST_CAPTURE_PULLED || status == UST_CAPTURE_WAIT || status == UST_CAPTURE_DAMAGE) ? x->sflag_hi & (3u << 26) : 0;
    // FS_SUCCEEDS_KEEP_TRANSITION (init_settings' last argument 0x8000, keep_atk bit 3): the new status keeps the transition terms of the one before (Min Min's arm statuses: ATTACK_JUMP_AERIAL
    // out of JUMP_AERIAL keeps its landing terms, without which it went back to JUMP_AERIAL on the floor and stood there, fuzz stuck_status JUMP_AERIAL; PB-X-ULTSIM, claim ult.status.keep-transition)
    // (a status whose pre interrupted into another (StatusModule::set_status_kind_interrupt: Min Min's ATTACK_AIR -> her ATTACK_JUMP_AERIAL) never begins: its terms are not
    // cleared for it; the status it hands over to clears them unless it keeps them)
    const bool keep_terms = (x->keep_atk & 8) != 0, handed_on = x->next_interrupt && x->next_status >= 0;
    u32 kt[ULT_TERM_WORDS], kt_off[ULT_TERM_WORDS], kt_forbid[ULT_TERM_WORDS], kt_single[ULT_TERM_WORDS], kt_masked[ULT_TERM_WORDS];
    if (keep_terms || handed_on) memcpy(kt, x->term, sizeof kt), memcpy(kt_off, x->term_off, sizeof kt_off), memcpy(kt_forbid, x->term_forbid, sizeof kt_forbid), memcpy(kt_single, x->term_single, sizeof kt_single), memcpy(kt_masked, x->term_masked, sizeof kt_masked);
    ult_wk_status_change(x, keep, keep_ints, keep_floats);
    if (lua_pre) ult_cliff_pre_kind(e, ult_lua_pre_cliff_kind(e), cliff_was);   // (init_settings' GroundCliffCheckKind: K. Rool's Propellerpack catches a ledge on the way up, ult_cliff.c)
    if (keep_terms || handed_on) memcpy(x->term, kt, sizeof kt), memcpy(x->term_off, kt_off, sizeof kt_off), memcpy(x->term_forbid, kt_forbid, sizeof kt_forbid), memcpy(x->term_single, kt_single, sizeof kt_single), memcpy(x->term_masked, kt_masked, sizeof kt_masked);
    if (status != UST_ATTACK_AIR && status != UST_DAMAGE_AIR) (void)ult_term_enable(x, 0x1E00001Fu);   // (TT_CLIFF_CATCH: on unless the status's pre says CLIFF_NONE, which only the air attacks and DamageAir do among the common statuses; the lua's sub_fighter_cliff_check turns it on later; claim ult.w55d.air-cliff-term)
    ult_edge_owa_status_change(w, e);   // (Sephiroth's wing: the extra jump's flags, vtable slot 43; ult_edge_owa.c)
    ult_krool_waist_status_change(w, e);   // (K. Rool's belly: slot 43, ult_krool_waist.c)
    ult_krool_crown_status_change(w, e);   // (K. Rool's crown hidden while it is off his head, after the status defaults: slot 43, ult_krool_crown.c)
    x->sflag_hi |= cap_air;   // (the pull's AIR flag stays for the hold: CaptureWait keeps it, KEEP_CAPTURE_WAIT_FLAG; ult_env.c, claim ult.w53f.pulled-through-wall)
    ult_trail_status_row(w, e, status);   // (Sora's spell row of param_special_n, ult_ft_trail_art.inc)
    // SW_FLOAT_RESERVE_DAMAGE_LR (0x1000006): the C++ of the damage init reserves the hit's lr when the victim faces away from it; the interpreted DamageFly's getMotionKind then picks wall_damage (the
    // product with the facing under zero). The case the stop's end keeps the facing for (ult_damage_stop_end: a grounded victim blown flat), Wolf's down smash on Fox, sp_wolf_nrm_usmash_dsmash 899;
    // claim ult.w50d.wall-damage
    // (ult.w54d.stop-end-lr: the same holds for a plain hit's lr, and for every launch outside the top range: Sephiroth's up air at 48 degrees, sp_edge_nrm_uair_dair_bair 950)
    if (status == 73 && x->dlog.attacker >= 0 && ult_fly_keeps_facing(w, e, x)) {
        const s32 lrh = x->dlog.lrp ? x->dlog.lrp : (x->dlog.lr < 0.0F ? -1 : 1);
        if ((f32)lrh * e->posture.facing < 0.0F) (void)ult_wk_set_float(x, 0x1000006u, (f32)lrh);
    }
    // ref: claim ult.aerial.dair-after-fall-stick (tech2_meteor90_base 384): a fast fall the stick reserved on the tick an aerial takes over (the Jump's dive check ran just before; the gravity has not
    // reached the dive speed yet) is not applied: the aerial falls at the stable speed from its first record (-1.8, not -1.664 and then the dive's -2.88) and the reservation is gone
    if (status == UST_ATTACK_AIR && old != UST_ATTACK_AIR && ult_sflag(x, ULT_SF_DIVE) && x->en[ULT_KE_GRAVITY].speed[1] < 0.0F &&
        x->en[ULT_KE_GRAVITY].speed[1] > -ult_fp(w, e, "dive_speed_y") * x->grav_coef) {
        ult_sflag_set(x, ULT_SF_DIVE, false);
        f32 st = -ult_fp(w, e, "air_speed_y_stable") * x->grav_coef;
        if (x->en[ULT_KE_GRAVITY].speed[1] > st) x->en[ULT_KE_GRAVITY].speed[1] = st;
    }
    // an aerial out of a fast fall that Ryu or Ken had already reached (the dive speed in the gravity energy): the game's ATTACK_AIR shows the stable fall speed from its first record (the step of that tick is
    // still the dive's) and the dive is gone (sp_ken_w47a_speed632 717: -1.6 for -2.24); claim ult.ken.fastfall-aerial
    if (status == UST_ATTACK_AIR && (old == UST_FALL || old == UST_FALL_AERIAL) && ult_sflag(x, ULT_SF_DIVE) && (!strcmp(ult_char(w, e)->base.name, "ryu") || !strcmp(ult_char(w, e)->base.name, "ken")) &&
        x->en[ULT_KE_GRAVITY].speed[1] <= -ult_fp(w, e, "dive_speed_y") * x->grav_coef + 0.0001F) {
        ult_sflag_set(x, ULT_SF_DIVE, false);
        x->en[ULT_KE_GRAVITY].speed[1] = -ult_fp(w, e, "air_speed_y_stable") * x->grav_coef;
        x->en[ULT_KE_GRAVITY].stable[1] = ult_fp(w, e, "air_speed_y_stable");
    }
    if ((x->keep_atk & 2) && !x->whole_lua) e->hit.body.state = body_kept, x->whole_lua = whole_kept;   // (not over a status that set its own: Hero's Steel passes FS_KEEP_HIT too, sp_brave_steel 1130)
    if (!keep_attack && !(x->keep_atk & 1)) ult_hit_clear_attacks(e), x->inflicted = 0, memset(x->atk_ref_ax, 0, sizeof x->atk_ref_ax);   // (and the attack reference joint: AttackModule's slot 0x38 resets it to top / NONE; claim ult.vfx.hit-dir)   // (FS_KEEP_ATTACK, init_settings' last argument bit 1: the pre kept the hitboxes across the change, Bayonetta's Witch Twist 478 -> 493 and Bowser's dive; claim ult.status.keep-attack)
    if (status == UST_JUMP) x->mini_jump = ult_sflag(x, ULT_SF_JUMP_MINI) ? 1 : 0;
    // FIGHTER_STATUS_THROW_WORK_FLOAT_MOTION_RATE: the game's C++ gives the throw its rate (1.0 in hits_grab) after the change; no lua writes it
    if (status == UST_THROW) x->sf[7] = 1.0F;
    // leaving a dodge shows the body: a script's set_whole(false) in the dodge (Greninja's roll and spot dodge hidden from frame 5, shown at 13; Palutena's air dodge from
    // frame 6) has its show call in the motion's later frames, which a hit, a landing or the status's early end skips, and nothing else would show the body again (fuzz
    // finding unseen_free, tests/fuzz/ultimate/greninja_dodge_hit_hidden.txt and palutena_airdodge_land_hidden.txt; the game's own show is not read: divergence ult.visibility.dodge-exit-shows)
    if (x->mouth_held && !(status == UST_CAPTURE_PULLED || status == UST_CAPTURE_WAIT || status == UST_CAPTURE_DAMAGE || status == UST_THROWN)) x->mouth_held = 0;   // (out of Yoshi's mouth)
    if (x->vis_off && (old == UST_ESCAPE || old == UST_ESCAPE_F || old == UST_ESCAPE_B || old == UST_ESCAPE_AIR) &&
        !(status == UST_ESCAPE || status == UST_ESCAPE_F || status == UST_ESCAPE_B || status == UST_ESCAPE_AIR)) x->vis_off = 0;
    ult_sound_status(w, e, old, status);   // the old status's sounds end (ult_sound.h)
    ult_slope_status(e, status);
    ult_status_enter(w, e, status);
    if (x->status == status) ult_getup_xlu_enter(w, e, status);
    if (x->status == status) ult_pickel_entered(w, e, status);
    if (x->status == status) ult_element_entered(w, e, status);   // (Pyra <-> Mythra: the swap at SPECIAL_LW_STANDBY)
    if (x->status == status) ult_nana_entered(w, e, status);     // (Nana's couple form: the motion flag)
    if (x->status == status) ult_shulk_entered(w, e, status);    // (Shulk: the art begins)
    if (x->status == status) ult_article_status_entered(w, e, status);   // (the articles the status's native code makes: Wii Fit's ball at SPECIAL_S)
    if (x->status == status && status == UST_ENTRY && ult_is_nana(w, e))   // (Nana's entrance has motions of her own, entry_l_nana / _r_nana)
        ult_change_motion(w, e, ult_h40(e->posture.facing < 0 ? "entry_l_nana" : "entry_r_nana"), 0.0F, 1.0F);
}

// --- trace export (probes/switch plugin fields) ------------------------------------------------------------------

// The shortest decimal that reads back as the same f32, as the probe (Rust) prints its floats, so an
// exact field compares equal as text-parsed numbers.
const char *ult_f32s(f32 v, char *buf, size_t n)
{
    for (int p = 6; p <= 9; p++) {
        snprintf(buf, n, "%.*g", p, (double)v);
        if (strtof(buf, NULL) == v) break;
    }
    return buf;
}

static const char *const kEnergyName[ULT_KE_COUNT] = {
    "motion", "gravity", "control", "stop", "damage", "env_wind", "ground_movement", "jostle",
    "control_no_stop", "damage_no_stop", "stop_no_stop",
};

static void trace_fighter(const World *w, const Entity *e, FILE *o)
{
    const UltExt *x = ult_cext(e);
    const UltChar *c = ult_char(w, e);
    const UltMotionDef *m = ult_motion_def(w, e, x->motion);
    if (x->status < 0) {   // the limbo of a form the swap woke (ult_players.c): the probe lists a fighter object that has not been set up
        fprintf(o, "{\"port\":%d,\"char\":\"kind-1\",\"state\":-1,\"anim_frame\":0.0,\"anim_rate\":0.0,\"pos\":[0.0,0.0,0.0],\"facing\":1.0,\"ground\":false,", e->fighter.port);
        fputs("\"vel\":{\"motion\":[0.0,0.0],\"gravity\":[0.0,0.0],\"control\":[0.0,0.0],\"stop\":[0.0,0.0],\"damage\":[0.0,0.0],\"env_wind\":[0.0,0.0],"
              "\"ground_movement\":[0.0,0.0],\"jostle\":[0.0,0.0],\"control_no_stop\":[0.0,0.0],\"damage_no_stop\":[0.0,0.0],\"stop_no_stop\":[0.0,0.0],"
              "\"sum\":[0.0,0.0]},\"jumps_used\":0,\"percent\":0.0,\"hitlag\":0,\"hitstun\":0.0,\"stick\":[0.0,0.0],\"buttons\":0,", o);
        fputs("\"x\":{\"ultimate\":{\"situation\":-1,\"motion\":\"0x7fb997a80\",\"motion_end\":2.2e-44,\"kinetic_type\":-1,\"energy_enabled\":0,"
              "\"jumps_max\":0,\"prev_state\":-1}}", o);
        if (ult_trace_hit_fields)
            fputs(",\"body\":{\"state\":\"normal\",\"intangible\":0,\"invincible\":0,\"x\":{\"ultimate\":{\"whole\":0,\"timed\":0}}},"
                  "\"shield\":{\"active\":true,\"health\":0.0},\"hitboxes\":[],\"grabboxes\":[],\"hurtboxes\":[]", o);
        fputc('}', o);
        return;
    }
    s32 tr_state = x->status, tr_prev = x->prev_status, tr_kin = x->kinetic_type;
    u32 tr_en = x->en_on;
    ult_pickel_trace_lw(e, &tr_state, &tr_prev, &tr_kin, &tr_en);
    fprintf(o, "{\"port\":%d,\"char\":\"%s\",\"state\":%d", e->fighter.port, c->base.name, tr_state);
    const char *sn = ult_status_name(tr_state);
    if (sn) fprintf(o, ",\"state_name\":\"%s\"", sn);
    fprintf(o, ",\"state_frame\":%u,\"anim_frame\":%.9g,\"anim_rate\":%.9g", x->status_frame, x->frame, x->rate);
    fprintf(o, ",\"pos\":[%.9g,%.9g,%.9g],\"facing\":%d,\"ground\":%s", e->posture.pos.x, e->posture.pos.y,
            e->posture.pos.z, e->posture.facing, e->situation == SM_GROUND && !x->sit_none ? "true" : "false");
    fputs(",\"vel\":{", o);
    for (int i = 0; i < ULT_KE_COUNT; i++)
        fprintf(o, "\"%s\":[%.9g,%.9g],", kEnergyName[i], ult_energy_rec(&x->en[i])[0], ult_energy_rec(&x->en[i])[1]);
    f32 s[2];
    ult_sum_speed_rec(e, s);
    fprintf(o, "\"sum\":[%.9g,%.9g]}", s[0], s[1]);
    char b0[32], b1[32];
    s32 sd = x->elec_stop || x->stop_quiet ? 0 : x->stop_damage;   // (an electric stop isn't StopModule's; the cape's shows none)
    s32 lag = sd > x->stop_hit ? sd : x->stop_hit;
    if ((x->sflag_hi >> 28 & 1u) && sd <= x->stop_hit && x->stop_hit > 0) lag = x->stop_hit - 1;   // (a one-frame hit stop's record shows 0: ult.w48f.hitlag-one-stall)
    if (e->fighter.role == SM_BODY_PARTNER && x->status == 481 && x->stop_damage <= 0) lag = 0;   // (Nana held by Popo's stop in the couple form is her model's constraint, not StopModule's: the record shows 0; claim ult.nana.couple-stop)
    fprintf(o, ",\"jumps_used\":%d,\"percent\":%s,\"hitlag\":%d,\"hitstun\":%s", x->jump_count,
            ult_f32s(e->fighter.percent, b0, sizeof b0), lag, ult_f32s(x->reaction_frame, b1, sizeof b1));
    fprintf(o, ",\"stick\":[%s,%s],\"buttons\":%u", ult_f32s(x->trace_stick[0], b0, sizeof b0),
            ult_f32s(x->trace_stick[1], b1, sizeof b1), x->trace_buttons);
    fprintf(o, ",\"x\":{\"ultimate\":{\"situation\":%d,\"motion\":\"0x%llx\",\"motion_end\":%.9g,\"kinetic_type\":%d",
            x->sit_none ? (x->sit_none == 4 ? 4 : 5) : e->situation == SM_GROUND ? 0 : e->situation == SM_LEDGE ? 1 : 2,
            (unsigned long long)(m ? m->kind : 0x7fb997a80ull /* hash40("invalid"): no motion */), m ? m->end : 0.0F,
            x->kinetic_type == 29 && !strcmp(ult_char(w, e)->base.name, "sonic") ? 118 : tr_kin);   // (Sonic's Dash is his own type 0x76 in the game's record, the same energies as 29: sp_sonic_smash 301; claim ult.sonic.dash-kinetic-type)
    fprintf(o, ",\"energy_enabled\":%u,\"jumps_max\":%d,\"prev_state\":%d", tr_en, x->jump_count_max,
            tr_prev);
    if (w->rules.enabled && e->fighter.port >= 0 && e->fighter.port < SM_MAX_PORTS)   // (a stock match: the fighter information's stocks left and standing, as the probe writes them for a script's `stocks`)
        fprintf(o, ",\"stocks\":%d,\"standing\":%s", w->rules.stocks[e->fighter.port], ult_f32s(ult_info_standing(w, e), b0, sizeof b0));
    fputs("}}", o);
    if (ult_trace_hit_fields) ult_trace_hits(w, e, o);
    fputc('}', o);
}

static const StateDef *state_def(s32 id)
{
    (void)id;
    return NULL;   // Ultimate's statuses are code (ult_status.c), not StateDefs
}

// The game's curve from a Switch stick to the axis byte (claim ult.input.stick-curve): 140 x - 11 bytes for the axis x in 0 .. 1 (the Pro Controller's 32767 is 1), nothing below 11/140 = 0.079
// (an offset, not a gap: the byte grows from 0 there), 120 at most. The canonical pad axis is -127 .. 127 (SDL's axis / 258, or the keyboard's 127 and its walk key's fraction of it), so
// the byte is (140 |a| / 127) - 11 rounded: 50 (a 0.4 tilt) is 44 where the game shows 45, 63 (the half walk key) is 58, 127 and over is 120.
static s16 ult_pad_axis_byte(s8 a)
{
    s32 m = a < 0 ? -(s32)a : (s32)a;
    m = (m * 140 + 63) / 127 - 11;
    if (m < 0) m = 0;
    if (m > 120) m = 120;
    return (s16)(a < 0 ? -m : m);
}

// The canonical pad -> the game's pad bytes.
static void input_from_pad(const SmPad *p, const SmInputOpts *opts, InputRaw *out)
{
    (void)opts;   // no option reads the pad conversion yet
    memset(out, 0, sizeof *out);
    out->stick_x = ult_pad_axis_byte(p->sx);
    out->stick_y = ult_pad_axis_byte(p->sy);
    out->cstick_x = ult_pad_axis_byte(p->cx);
    out->cstick_y = ult_pad_axis_byte(p->cy);
    out->l_analog = p->l;
    out->r_analog = p->r;
    u32 b = 0, in = p->buttons;
    if (in & SM_PAD_A) b |= SM_BTN_A;
    if (in & SM_PAD_B) b |= SM_BTN_B;
    if (in & SM_PAD_X) b |= SM_BTN_X;
    if (in & SM_PAD_Y) b |= SM_BTN_Y;
    if (in & SM_PAD_Z) b |= SM_BTN_Z;
    // A GameCube pad with Ultimate's default controls (claim ult.input.gc-pad): L/R shield on the digital
    // click or the analog trigger past 30% of its travel (no light shield), Z grab (ult_pad_buttons),
    // the C-stick the smash stick (controller_update), tap jump on.
    if ((in & SM_PAD_L) || p->l >= 77) b |= SM_BTN_L;
    if ((in & SM_PAD_R) || p->r >= 77) b |= SM_BTN_R;
    if (in & SM_PAD_START) b |= SM_BTN_START;
    if (in & SM_PAD_DU) b |= SM_BTN_DU;   // the taunts (ult_pad_buttons)
    if (in & SM_PAD_DD) b |= SM_BTN_DD;
    if (in & SM_PAD_DL) b |= SM_BTN_DL;
    if (in & SM_PAD_DR) b |= SM_BTN_DR;
    out->buttons = b;
}

static void respawn(World *w, Entity *e, Vec3 pos, s32 facing);
void ult_char_free(CharData *cd);
void ult_char_save(const MatchAssets *a, const CharData *cd, SmWriter *w);

// The stock rules' KO (GameModule.ko): the game's own check put the fighter in Dead (hurtbox 0's end past
// the blast zone, ult_damage.c ko_check), which holds the position where it was.
//   The KO is Dead's first frame only, as Smash 4's (sm4sh_game.c ko): the stock rules ask every tick, and the star and screen KOs (a KO off
// the top) hold Dead through their own flights, so Dead as a whole took a stock a tick: a 3-stock match ended on one star KO, on every
// stage (the KO sweep, tools/ko_sweep.py; the player's report of 2026-12-31 from other games' stages).
static bool ko(const World *w, const Entity *e)
{
    (void)w;
    return e->kind == SM_KIND_FIGHTER && ult_cext(e)->status == UST_DEAD && ult_cext(e)->status_frame == 0;
}

// GameModule.reviving: Standby and Rebirth run the game's own revival (ult_cliff.c); the stock rules
// leave the fighter alone meanwhile.
static bool reviving(const World *w, const Entity *e)
{
    (void)w;
    return e->kind == SM_KIND_FIGHTER && ult_reviving(e);
}

// GameModule.last_stock_ending: the last stock's KO stays in the game's flow, Dead, then Standby with no revival (ult_cliff.c). The game shows
// GAME! as the fighter leaves Dead (ge_place: Dead at 201, the sign zooming in at 202; claim ult.rules.game-sequence), then runs the fighters
// at a quarter of their pace under it and hands over to the victory screen (every fighter DEMO) some 25 records later, which the frontend's
// own GAME!, lap (by day at the game's pace: ui/vtrans.h VTE_ULT) and results stand for (divergence ult.rules.last-stock-end). True while Dead, so the frontend decides on the step that
// writes the first Standby record; the body then stays in Standby through the lap.
static bool last_stock_ending(const World *w, const Entity *e)
{
    (void)w;
    return e->kind == SM_KIND_FIGHTER && ult_cext(e)->status == UST_DEAD;
}

// Bone world positions for the debug skeleton (drawing only, never reached by a trace): the
// hurtboxes' bone matrices (ult_pose_world).
// The hitbox display's armour (GameModule.armoured): the status's no-reaction mode while it is set (UltExt.nr_mode, ult_damage.c
// armor_holds). Presentation only.
static bool armoured(const World *w, const Entity *e)
{
    (void)w;
    return e->kind == SM_KIND_FIGHTER && ult_cext(e)->nr_mode != 0;
}

static u32 bones(const World *w, const Entity *e, Vec3 *pos, s16 *parent, u32 max)
{
    if (e->kind != SM_KIND_FIGHTER) return 0;
    const UltChar *c = ult_char(w, e);
    Mat43 m[SM_MAX_BONES];
    u32 n = ult_pose_world(w, e, m);
    if (n > max) n = max;
    for (u32 j = 0; j < n; j++) {
        pos[j] = v3(m[j].m[3][0], m[j].m[3][1], m[j].m[3][2]);
        parent[j] = j < c->skel.njoints ? c->skel.parent[j] : -1;
    }
    return n;
}

// GameModule.entry: the match start's entrance (sm_start.h), as the trace harness has it after DEMO: ENTRY (entry_r /
// entry_l by the facing, Wait at the motion's end), control off until GO (claim ult.entry.flow), on its port's tick
// (entry_delay below: the ports about 31 frames apart, claim ult.entry.stagger), with the entrance's props (presentation).
static void entry(World *w, Entity *e)
{
    ult_ext(e)->input_enabled = 0;
    // (a fighter without the entrance's animation stands: ENTRY ends with its motion)
    s32 mi = ult_motion_index(ult_char(w, e), ult_hash40(e->posture.facing < 0 ? "entry_l" : "entry_r"));
    if (mi < 0) mi = ult_motion_index(ult_char(w, e), ult_hash40("entry_r"));   // (Giga Bowser's one entrance: claim ult.entry.one-motion)
    const UltMotionDef *m = ult_motion_def(w, e, mi);
    if (m && (m->clip || m->end > 0.0F)) {
        ult_change_status(w, e, UST_ENTRY);
        ult_article_entry_props(w, e);   // (Mario's pipe, Fox's Arwing ...: presentation only, live play only; claim ult.entry.props)
    }
}

// GameModule.entering: in ENTRY
static bool entering(const World *w, const Entity *e)
{
    (void)w;
    return ult_cext(e)->status == UST_ENTRY;
}

// GameModule.entry_delay: the players come in one after another, the first on tick 4 and the next 31 ticks later (the Eden probe
// traces: ENTRY at 4 and 35; claim ult.entry.stagger). Past two players the same 31 is assumed (the probe's menu drives two).
static u32 entry_delay(const World *w, const Entity *e, s32 order, s32 count)
{
    (void)w, (void)e, (void)count;
    return 4u + 31u * (u32)(order > 0 ? order : 0);
}

// GameModule.match_hold: control on for every Ultimate fighter at GO.
static void match_hold(World *w, bool hold)
{
    for (s32 i = 0; i < w->nentities; i++) {
        Entity *e = &w->entities[i];
        if ((e->kind == SM_KIND_FIGHTER || e->kind == SM_KIND_DORMANT) && e->game == SM_GAME_ULTIMATE) {
            if (!hold && !ult_ext(e)->input_enabled) ult_meters_at_go(w, e);
            ult_ext(e)->input_enabled = !hold;
        }
    }
}

// GameModule.results_cancel: the taunt (UST_APPEAL) left for Wait through ult_change_status (the old status's PLAY_STATUS sounds end there; every
// other sound the owner holds, a taunt's voice or REMAIN sounds, is cut here: a real taunt can't be interrupted).
static void results_cancel(World *w, Entity *e)
{
    if (e->kind != SM_KIND_FIGHTER || ult_ext(e)->status != UST_APPEAL) return;
    ult_sound_stop_all(w, e);
    ult_change_status(w, e, UST_WAIT);
}

// GameModule.results_silence: every sound the entity holds cut (the results handoff puts it away).
static void results_silence(World *w, Entity *e) { ult_sound_stop_all(w, e); }

extern const SplitRules kUltSplitRules;   // (its split file)
// GameModule.start_point: a 1v1's two players start at spawns 1 and 0 (port 0 on the right of Final Destination, on the right
// platform of Battlefield: every Eden recording's tick 0; claim ult.stage.bf-spawns). Three or more: the port's (not recorded).
static s32 start_point(const World *w, s32 order, s32 count, s32 port)
{
    (void)w;
    return count == 2 ? order ^ 1 : port;
}

const GameModule kUltGame = {
    .name = "ultimate",
    .id = SM_GAME_ULTIMATE,
    .unit_scale = 1.0F,
    .env = {
        .substep_max = 6.0F, .edge_teeter_inset = 0.0F, .edge_teeter_stick_away = 60,
        .edge_stop_wall_probe = 1.0F, .ledge_reach = 5.0F, .ceil_heavy_vel_y = 0.0F,
        .floor_follow_links = true, .ledge_occupancy = true, .diamond_substeps = false,
        .floor_offset = 0.01F, .land_at_offset = true, .line_slop = 0.09F, .line_slop_run = ult_run_off_slop, .land_origin = true, .leave_keeps_y = true,   // (land_at_offset: claim ult.fall.land-margin)
        .wall_passes = 1, .ground_ceiling = false, .line_speed = ult_line_speed,
    },
    .state_def = state_def,
    .act = act,
    .stage_step = ult_stage_step,
    .move = move,
    .collide = collide,
    .script_flow = script_flow,
    .script_threads = 5,   // the motion's game script, its expression script, its sound script (cosmetic), Min Min's arm game and sound scripts
    .hit = &kUltHitRules,
    .article = &kUltArticleRules,
    .xg = &kUltXgRules,
    .split = &kUltSplitRules,   // split matches (sm_split.h)
    .piece = &kUltPieceRules,   // Steve's blocks (ult_ft_pickel.c)
    .trace_fighter = trace_fighter,
    .input_from_pad = input_from_pad,
    .follow_cpu = ult_nana_cpu,
    .spawn = ult_spawn_fighter,
    .respawn = respawn,
    .start_point = start_point,
    .bones = bones,
    .armoured = armoured,
    .ko = ko,
    // the top of the blast zone is the game's own (ult_damage.c ko_check: only a fighter flung up by a hit dies there, claim ult.dead.up-damage-speed); the
    // stock rules' plain position test KO'd Charizard's up throw (the throw's flight to y 233 over Final Destination's 180) with its victim, and every
    // recovery that climbs past the top (playtest 2026-12-19, 153148_ultimate_charizard-fox note 1)
    .ko_top_own = true,
    // every side is the game's own too (ULT-BLASTKO2, claim ult.dead.ko-own): the game KOs on the hip (ko_check), and its Dead init takes the blast zone's
    // blast (SYS_DEAD, the screen lines) only with the exit point ko_check marks (IW_FLAG_DEAD_AREA_OUT). The stock rules' test of the position (the feet)
    // went first on a slow fall past the bottom (a walk-off: the feet cross some ticks before the hip) and put the fighter in Dead unmarked, so a
    // self-destruct took the in-place death's small SYS_DEAD2 at virtualcenter, a few ticks early (playtest 2026-12-20_203036_ultimate_mario-fox 1645)
    .ko_own = true,
    .reviving = reviving,
    .last_stock_ending = last_stock_ending,
    .ko_predict = ult_ko_predict,
    .bodies = ult_bodies,
    .char_save = ult_char_save,
    .char_free = ult_char_free,
    .entry = entry,
    .entering = entering,
    .entry_delay = entry_delay,
    .match_hold = match_hold,
    .results_cancel = results_cancel,
    .results_silence = results_silence,
};

// --- spawning --------------------------------------------------------------------------------------------------

static void fighter_init(World *w, Entity *e, CharId chr, s32 port, Vec3 pos, s32 facing)
{
    UltExt *x = ult_ext(e);
    e->fighter.chr = chr;
    e->fighter.port = port;
    e->posture.pos = e->posture.pos_prev = pos;
    e->posture.facing = facing;
    x->lr_prev = (s8)facing;
    e->situation = SM_AIR;
    x->status = x->prev_status = -1;
    x->next_status = -1;
    x->motion = -1;
    x->part_motion = -1;
    x->jostle_rate = 1.0F;
    ult_wk_defaults(x);
    x->wf[0x8] = ult_cp(w, e, "shield_max");
    // the crawl's top speeds (FIGHTER_INSTANCE_WORK_ID_FLOAT_SQUAT_WALK_SPEED_FORWARD_MAX 0x1E / _BACK_MAX 0x1F, read by sub_squat_walk_uniq_process_*): vl.prc squat_walk_data
    // (Pikachu 0.7 / 0.5: sp_pikachu_pbn2_crawl tops at 0.6998 / 0.4983; claim ult.squat.crawl-speed)
    if (ult_vl_has(w, e, "squat_walk_data", "speed_forward")) {
        x->wf[0x1E] = ult_vl(w, e, "squat_walk_data", "speed_forward");
        x->wf[0x1F] = ult_vl(w, e, "squat_walk_data", "speed_back");
    } else {   // (no squat_walk_data: Yoshi's crawl tops at 0.7 forward and 0.5 back, sp_yoshi_pbn2_crawl; the game's default is taken for every such crawler)
        x->wf[0x1E] = 0.7F;
        x->wf[0x1F] = 0.5F;
    }   // FIGHTER_INSTANCE_WORK_ID_FLOAT_GUARD_SHIELD_MAX (_SHIELD, 6, is the hit system's health)
    // Inkling's ink (instance float 82) starts as full as the tank holds (param_private ink_max; claim ult.inkling.ink)
    if (!strcmp(ult_char(w, e)->base.name, "inkling")) {
        x->wf[82] = ult_param_hash(w, e, ult_hash40("param_private"), ult_hash40("ink_max"));
        // FIGHTER_INKLING_INSTANCE_WORK_ID_FLAG_CAN_SPECIAL_LW_BOMB from the start, not from the entrance: a match or a session without the entrance (the move
        // audit's snapshot, a replay's later start) made no Splat Bomb, so a held down B threw nothing at TO_THROW_OK (claim ult.inkling.splatbomb)
        ult_iflag_set(x, 0xE1, true);
    }
    // Buddy's Beakbomb uses left (FIGHTER_BUDDY_INSTANCE_WORK_ID_INT_SPECIAL_S_REMAIN, 0xBE): the status fails with it at 0; 5 a stock (ult_meters_spawn, claim ult.buddy.feather-count)
    // Robin's thunder tome starts full (param_private grimoire_thunder_usage_count_max, 20; INSTANCE_WORK_ID_INT_SPECIAL_N_CURRENT_POINT 0x100000BD: the hold shoots at once when it reads 0; claim ult.reflet.tome-points)
    if (!strcmp(ult_char(w, e)->base.name, "reflet")) {
        (void)ult_wk_set_int(x, 0x100000BDu, (s32)ult_param_hash(w, e, ult_hash40("param_private"), ult_hash40("grimoire_thunder_usage_count_max")));
        // the other tomes and the sword start full too (claim ult.reflet.tome-points-all; sp_reflet_ground 761: the Elwind's pre sends a fighter with 0 points to SPECIAL_HI_FAIL): Elwind
        // (SPECIAL_HI_CURRENT_POINT 0xC4, grimoire_el_window), Nosferatu (SPECIAL_LW_CURRENT_POINT 0xC0, grimoire_rizaia), Arcfire (FLOAT_SPECIAL_S_CURRENT_POINT 0x4C, grimoire_giga_fire), the sword (THUNDER_SWORD_CURRENT_POINT 0xC6)
        (void)ult_wk_set_int(x, 0x100000C4u, (s32)ult_param_hash(w, e, ult_hash40("param_private"), ult_hash40("grimoire_el_window_usage_count_max")));
        (void)ult_wk_set_int(x, 0x100000C0u, (s32)ult_param_hash(w, e, ult_hash40("param_private"), ult_hash40("grimoire_rizaia_usage_count_max")));
        (void)ult_wk_set_float(x, 0x4Cu, (f32)(s32)ult_param_hash(w, e, ult_hash40("param_private"), ult_hash40("grimoire_giga_fire_usage_count_max")));
        // the Levin Sword does not: the match starts with the bronze sword, THUNDER_SWORD_CURRENT_POINT 0, and the sword comes back at its revival count (thunder_sword_revival_time
        // 600 from the battle's start, less thunder_sword_smash_attack_revival_time 24 for each bronze smash attack): RESURRECTION_THUNDERSWORD at 818 with no smash
        // (jab_whiff_reflet, sp_reflet_nrm_dtilt_jab), 794 after one (sp_reflet_nrm_fsmash, sp_reflet_nrm_usmash_dsmash_ftilt), the bronze sword's 9.6 boxes before it
        // (sp_reflet_pt_swordout 356 .. 656, sp_reflet_nrm_fsmash 474). Claim ult.reflet.sword-start
        (void)ult_wk_set_int(x, 0x100000C6u, 0);
    }
    // Joker's customize special (FIGHTER_JACK_INSTANCE_WORK_ID_INT_CUSTOMIZE_TO, 0xC0): the specials' pre asks 0 <= it and switches to SPECIAL_CUSTOMIZE (501) when it holds; the
    // trace's side special stays in its own status, so the set-up leaves it negative (claim ult.jack.customize-to)
    if (!strcmp(ult_char(w, e)->base.name, "jack")) (void)ult_wk_set_int(x, 0x100000C0u, -1);
    ult_jack_setup(w, e);   // (Joker's gauge may rise: ult_ft_jack.c)
    // Mr. Game & Watch's Judge: no panel rolled and none before it (SPECIAL_S_KIND 0xC2, SPECIAL_S_PREV_KIND 0xC1 at -1): the first Judge draws from all nine panels (sp_gamewatch_judge 341:
    // the stream's first word % 9 = 3, panel 4), where 0 had it skip the draw and show panel 1 (claim ult.gamewatch.judge-draw)
    if (!strcmp(ult_char(w, e)->base.name, "gamewatch")) {
        (void)ult_wk_set_int(x, 0x100000C1u, -1);
        (void)ult_wk_set_int(x, 0x100000C2u, -1);
    }
    // Villager's Pocket: the object search (an event the C++ answers) leaves INT_SPECIAL_N_OBJECT_CATEGORY (0xC3) at BATTLE_OBJECT_CATEGORY_INVALID (6) when nothing is near, and the special
    // N status then goes to SPECIAL_N_SEARCH (claim ult.murabito.pocket-search)
    if (!strcmp(ult_char(w, e)->base.name, "murabito") || !strcmp(ult_char(w, e)->base.name, "shizue")) (void)ult_wk_set_int(x, 0x100000C3u, 6);
    // Little Mac's KO gauge (INSTANCE_WORK_ID_FLOAT_KO_GAGE 0x4C empty, _KO_GAGE_MAX_VALUE 0x4F full at 100): the neutral special's main goes to the KO Punch when the gauge is at its
    // maximum (0 <= 0 sent it there with both unset; claim ult.littlemac.ko-gage-max)
    // and INSTANCE_WORK_ID_FLOAT_AIR_ACCEL_Y (0x4E) holds the fighter's air_accel_y, which the Haymaker hop sets as its gravity (claim ult.littlemac.haymaker-hop)
    if (!strcmp(ult_char(w, e)->base.name, "littlemac")) {
        (void)ult_wk_set_float(x, 0x4Fu, 100.0F);
        (void)ult_wk_set_float(x, 0x4Eu, ult_fp(w, e, "air_accel_y"));
    }
    // Olimar's Hocotate Rocket flight time (FIGHTER_PIKMIN_INSTANCE_WORK_ID_FLOAT_SPECIAL_HI_FRAME 0x4C, param_special_hi limit_frame 140): the launch's main sends the fighter to the END status
    // when it is not above 0 and nothing in the lua sets it (claim ult.pikmin.rocket-frame; sp_pikmin_uphit 365)
    if (!strcmp(ult_char(w, e)->base.name, "pikmin")) (void)ult_wk_set_float(x, 0x4Cu, ult_vl(w, e, "param_special_hi", "limit_frame"));
    // Min Min's right arm (FIGHTER_TANTAN_INSTANCE_WORK_ID_INT_PUNCH_KIND_R 0x100000D0): the aerial scripts branch on it (1: 12% at 1.35, 2: 6% at 0.75, else 8.5%); the game's first match has the
    // second arm (sp_tantan_air 327: the forward air steps 1.3333 a record and its box deals 6; claim ult.tantan.punch-kind-default)
    if (!strcmp(ult_char(w, e)->base.name, "tantan")) (void)ult_wk_set_int(x, 0x100000D0u, 2), (void)ult_wk_set_int(x, 0x100000C8u, -1);   // (INT_ATTACK_CANCEL_STATUS_KIND starts at S_NONE: WAIT main re-enters WAIT after ATTACK_WAIT otherwise; claim ult.tantan.cancel-status-none)
    ult_brave_spawn(w, e);   // (Hero's magic points, ult_brave.c)
    ult_meters_spawn(w, e);   // (Robin's tome counts, Banjo's feathers: ult_meters.c)
    // Wii Fit's Deep Breathing (FIGHTER_WIIFIT_INSTANCE_WORK_ID_FLOAT_SPECIAL_LW_WAZA_RATE 0x4C): 1 when the fighter is made (the motion's rate is (1 - 38/600) x it + 38/600: 1.0 from the first breath, not
    // 0.0633; the C++ lowers it after a cancelled breath and restores it over breathing_waza_restore_frame; claim ult.wiifit.waza-rate)
    if (!strcmp(ult_char(w, e)->base.name, "wiifit")) (void)ult_wk_set_float(x, 0x4Cu, 1.0F);
    x->di_ev = -1;
    x->chg_from = -1;
    x->jump_count_max = (s32)ult_fp(w, e, "jump_count_max");
    ult_edge_owa_reset(w, e);   // (Sephiroth's form off, his wing hidden: ult_edge_owa.c)
    ult_krool_waist_reset(w, e);   // (K. Rool's belly: the life full, ult_krool_waist.c)
    ult_krool_crown_reset(w, e);   // (and the crown on his head: slot 7, ult_krool_crown.c)
    x->cliff_line = -1;
    x->grav_coef = 1.0F;   // (the gravity energy's multiplier is 1 from the spawn: a status that only sets the accel of an energy no reset has run, Duck Hunt's Duck Jump on the ground; claim ult.kinetic.gravity-coef-spawn)
    ult_env_spawn(w, e);
    ult_hit_spawn(w, e);
}

void ult_fighter_reinit(World *w, Entity *e)
{
    fighter_init(w, e, e->fighter.chr, e->fighter.port, e->posture.pos, e->posture.facing);
}

Entity *ult_spawn_fighter(World *w, CharId chr, s32 port, Vec3 pos, s32 facing)
{
    const CharData *cd = world_char(w, chr);
    if (!cd || cd->game != SM_GAME_ULTIMATE) return NULL;
    Entity *e = world_spawn(w, SM_KIND_FIGHTER, &kUltGame);
    if (!e) return NULL;
    fighter_init(w, e, chr, port, pos, facing);
    ult_set_situation(w, e, SM_GROUND);
    ult_change_status(w, e, UST_WAIT);
    ult_ext(e)->input_enabled = 1;   // standing, control on (the match start's entrance comes after: entry below); the harness spawns in DEMO
    return e;
}

// The match's start: DEMO (before the entrance) until the harness requests ENTRY. The status frame
// starts at -1 so the first tick's record shows 0.
Entity *ult_spawn_demo(World *w, CharId chr, s32 port, Vec3 pos, s32 facing)
{
    const CharData *cd = world_char(w, chr);
    if (!cd || cd->game != SM_GAME_ULTIMATE) return NULL;
    Entity *e = world_spawn(w, SM_KIND_FIGHTER, &kUltGame);
    if (!e) return NULL;
    fighter_init(w, e, chr, port, pos, facing);
    ult_make_demo(w, e);
    return e;
}

void ult_make_demo(World *w, Entity *e)
{
    ult_change_status(w, e, UST_DEMO);
    ult_ext(e)->status_frame = (u32)-1;
    ult_ext(e)->jump_count = 1;   // airborne before the entrance (the probe shows 1)
}

// GameModule.respawn: the stock rules counted a KO. The game's own flow revives the fighter (Dead ->
// Standby -> Rebirth on the stage's respawn point 0, ult_cliff.c), so a fighter already in it goes on;
// one the rules found outside the blast zone first is put in Dead.
static void respawn(World *w, Entity *e, Vec3 pos, s32 facing)
{
    (void)pos, (void)facing;
    s32 s = ult_ext(e)->status;
    if (s != UST_DEAD && s != UST_STANDBY && s != UST_REBIRTH) ult_change_status(w, e, UST_DEAD);
}

static const struct { s32 id; const char *name; } kNames[] = {
    { UST_WAIT, "WAIT" }, { UST_WALK, "WALK" }, { UST_WALK_BRAKE, "WALK_BRAKE" }, { UST_DASH, "DASH" },
    { UST_RUN, "RUN" }, { UST_RUN_BRAKE, "RUN_BRAKE" }, { UST_TURN, "TURN" }, { UST_TURN_DASH, "TURN_DASH" },
    { UST_TURN_RUN, "TURN_RUN" }, { UST_TURN_RUN_BRAKE, "TURN_RUN_BRAKE" }, { UST_JUMP_SQUAT, "JUMP_SQUAT" },
    { UST_JUMP, "JUMP" }, { UST_JUMP_AERIAL, "JUMP_AERIAL" }, { UST_FLY, "FLY" }, { UST_FALL, "FALL" },
    { UST_FALL_AERIAL, "FALL_AERIAL" }, { UST_FALL_SPECIAL, "FALL_SPECIAL" }, { UST_SQUAT, "SQUAT" },
    { UST_SQUAT_WAIT, "SQUAT_WAIT" }, { UST_SQUAT_F, "SQUAT_F" }, { UST_SQUAT_B, "SQUAT_B" },
    { UST_SQUAT_RV, "SQUAT_RV" }, { UST_LANDING, "LANDING" }, { UST_LANDING_LIGHT, "LANDING_LIGHT" },
    { UST_PASS, "PASS" }, { UST_OTTOTTO, "OTTOTTO" }, { UST_OTTOTTO_WAIT, "OTTOTTO_WAIT" }, { UST_DEMO, "DEMO" }, { UST_ENTRY, "ENTRY" },
    { UST_WALL_JUMP, "WALL_JUMP" }, { UST_ATTACH_WALL, "ATTACH_WALL" }, { UST_ATTACH_WALL_WAIT, "ATTACH_WALL_WAIT" }, { UST_DETACH_WALL, "DETACH_WALL" }, { UST_DETACH_WALL_FALL, "DETACH_WALL_FALL" }, { UST_DETACH_WALL_JUMP, "DETACH_WALL_JUMP" },
    { UST_CLIFF_CATCH_MOVE, "CLIFF_CATCH_MOVE" }, { UST_CLIFF_CATCH, "CLIFF_CATCH" }, { UST_CLIFF_WAIT, "CLIFF_WAIT" },
    { UST_CLIFF_ATTACK, "CLIFF_ATTACK" }, { UST_CLIFF_CLIMB, "CLIFF_CLIMB" }, { UST_CLIFF_ESCAPE, "CLIFF_ESCAPE" },
    { UST_CLIFF_JUMP1, "CLIFF_JUMP1" }, { UST_CLIFF_JUMP2, "CLIFF_JUMP2" }, { UST_CLIFF_JUMP3, "CLIFF_JUMP3" },
    { UST_CLIFF_ROBBED, "CLIFF_ROBBED" }, { UST_REBIRTH, "REBIRTH" },
};

const char *ult_status_name(s32 status)
{
    for (int i = 0; i < SM_ARRAY_COUNT(kNames); i++)
        if (kNames[i].id == status) return kNames[i].name;
    return NULL;
}

// The rest of the statuses' names, for the frontend's HUD (the trace export prints only kNames').
static const struct { s32 id; const char *name; } kUiNames[] = {
    { UST_GUARD_ON, "GUARD_ON" }, { UST_GUARD, "GUARD" }, { UST_GUARD_OFF, "GUARD_OFF" }, { UST_GUARD_DAMAGE, "GUARD_DAMAGE" },
    { UST_ESCAPE, "ESCAPE" }, { UST_REBOUND_STOP, "REBOUND_STOP" }, { UST_REBOUND, "REBOUND" }, { UST_ATTACK, "ATTACK" },
    { UST_APPEAL, "APPEAL" }, { UST_ITEM_THROW, "ITEM_THROW" }, { UST_ITEM_THROW_DASH, "ITEM_THROW_DASH" },
    { UST_ATTACK_S4_START, "ATTACK_S4_START" }, { UST_ATTACK_S4_HOLD, "ATTACK_S4_HOLD" }, { UST_ATTACK_S4, "ATTACK_S4" },
    { UST_CATCH, "CATCH" }, { UST_CATCH_PULL, "CATCH_PULL" }, { UST_CATCH_WAIT, "CATCH_WAIT" }, { UST_THROW, "THROW" },
    { UST_CAPTURE_PULLED, "CAPTURE_PULLED" }, { UST_CAPTURE_WAIT, "CAPTURE_WAIT" }, { UST_CAPTURE_DAMAGE, "CAPTURE_DAMAGE" }, { UST_CAPTURE_CUT, "CAPTURE_CUT" }, { UST_CATCH_CUT, "CATCH_CUT" }, { UST_THROWN, "THROWN" },
    { UST_DAMAGE, "DAMAGE" }, { UST_DAMAGE_AIR, "DAMAGE_AIR" }, { UST_DAMAGE_FLY, "DAMAGE_FLY" },
    { UST_DAMAGE_FLY_ROLL, "DAMAGE_FLY_ROLL" }, { UST_DAMAGE_FALL, "DAMAGE_FALL" }, { UST_SLEEP_START, "SLEEP_START" }, { UST_SLEEP, "SLEEP" }, { UST_SLEEP_END, "SLEEP_END" }, { UST_DAMAGE_SLEEP_START, "DAMAGE_SLEEP_START" }, { UST_DAMAGE_SLEEP, "DAMAGE_SLEEP" }, { UST_DAMAGE_SLEEP_END, "DAMAGE_SLEEP_END" }, { UST_DEAD, "DEAD" }, { UST_STANDBY, "STANDBY" },
    { UST_LANDING_ATTACK_AIR, "LANDING_ATTACK_AIR" }, { UST_ESCAPE_F, "ESCAPE_F" }, { UST_ESCAPE_B, "ESCAPE_B" },
    { UST_ESCAPE_AIR, "ESCAPE_AIR" }, { UST_ATTACK_DASH, "ATTACK_DASH" }, { UST_ATTACK_S3, "ATTACK_S3" }, { UST_ATTACK_HI3, "ATTACK_HI3" },
    { UST_ATTACK_LW3, "ATTACK_LW3" }, { UST_ATTACK_LW4_START, "ATTACK_LW4_START" }, { UST_ATTACK_LW4_HOLD, "ATTACK_LW4_HOLD" },
    { UST_ATTACK_LW4, "ATTACK_LW4" }, { UST_ATTACK_HI4_START, "ATTACK_HI4_START" }, { UST_ATTACK_HI4_HOLD, "ATTACK_HI4_HOLD" },
    { UST_ATTACK_HI4, "ATTACK_HI4" }, { UST_ATTACK_AIR, "ATTACK_AIR" },
    { UST_LANDING_FALL_SPECIAL, "LANDING_FALL_SPECIAL" }, { UST_SPECIAL_N, "SPECIAL_N" }, { UST_SPECIAL_S, "SPECIAL_S" },
    { UST_SPECIAL_HI, "SPECIAL_HI" }, { UST_SPECIAL_LW, "SPECIAL_LW" },
};

const char *ult_status_label(s32 status)
{
    const char *n = ult_status_name(status);
    for (int i = 0; !n && i < SM_ARRAY_COUNT(kUiNames); i++)
        if (kUiNames[i].id == status) n = kUiNames[i].name;
    if (!n) n = ult_pickel_status_label(status);
    return n;
}
