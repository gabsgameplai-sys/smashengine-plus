// ult_cmd.c — ControlModule's command categories (FIGHTER_PAD_CMD_CAT1..4_FLAG_*) as the interpreted status code reads them.
//
// The game's ControlModule::exec_command (main) makes the four flag words each frame from the pad history; the engine already keeps the
// commands the movement statuses read as ULT_CMD_* bits with their lives (ult_game.c pad_commands: precede frames, hold callbacks). The
// category words are those, in the game's bit positions, plus the few the lua2cpp library derives its own checks from. Anything the
// engine doesn't generate reads 0: no taunts from a held smash, no ledge-wall-jump, none of the fighters' special command inputs.
//
// ref: FIGHTER_PAD_CMD_CAT1_FLAG_* (lua_const): ATTACK_N 0x1, ATTACK_S3 0x2, ATTACK_HI3 0x4, ATTACK_LW3 0x8, ATTACK_S4 0x10, ATTACK_HI4 0x20,
// ATTACK_LW4 0x40, ATTACK_AIR_N 0x80, _F 0x100, _B 0x200, _HI 0x400, _LW 0x800, SPECIAL_N 0x1000, _S 0x2000, _HI 0x4000, _LW 0x8000,
// WALK 0x10000, DASH 0x20000, TURN 0x40000, TURN_DASH 0x80000, JUMP 0x100000, JUMP_BUTTON 0x200000, AIR_ESCAPE 0x400000, SQUAT 0x800000,
// ESCAPE 0x1000000, ESCAPE_F 0x2000000, ESCAPE_B 0x4000000, CATCH 0x20000000.
#include "ult_cmd.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ult_article.h"
#include "ult_hash.h"
#include "ult_status.h"
#include "ult_work.h"

// The stick an air throw takes a direction from (pt_peach_item_air3: 0.375 any way is still the forward throw, 0.433 that way's; no parameter of common.prc or item.prc
// holds it, the middle is taken; claim ult.item.air-throw-press)
#define ULT_ITEM_AIR_STICK 0.4F

u64 ult_throw_motion(World *w, Entity *e);

static const struct { u32 eng, game; } kMap[] = {
    { ULT_CMD_ATTACK_N, 0x1 },       { ULT_CMD_ATTACK_S3, 0x2 },      { ULT_CMD_ATTACK_HI3, 0x4 },     { ULT_CMD_ATTACK_LW3, 0x8 },
    { ULT_CMD_ATTACK_S4, 0x10 },     { ULT_CMD_ATTACK_HI4, 0x20 },    { ULT_CMD_ATTACK_LW4, 0x40 },
    { ULT_CMD_SPECIAL_N, 0x1000 },   { ULT_CMD_SPECIAL_S, 0x2000 },   { ULT_CMD_SPECIAL_HI, 0x4000 },  { ULT_CMD_SPECIAL_LW, 0x8000 },
    { ULT_CMD_DASH, 0x20000 },       { ULT_CMD_TURN, 0x40000 },       { ULT_CMD_TURN_DASH, 0x80000 },  { ULT_CMD_JUMP, 0x100000 },
    { ULT_CMD_JUMP_BUTTON, 0x200000 }, { ULT_CMD_ESCAPE, 0x1000000 }, { ULT_CMD_ESCAPE_F, 0x2000000 }, { ULT_CMD_ESCAPE_B, 0x4000000 },
    { ULT_CMD_CATCH, 0x20000000 },   { ULT_CMD_AIR_ESCAPE, 0x400000 },
};

// The game flag of one engine command.
static u32 game_flag(World *w, Entity *e, u32 eng)
{
    for (size_t i = 0; i < sizeof kMap / sizeof kMap[0]; i++)
        if (kMap[i].eng == eng) return kMap[i].game;
    if (eng == ULT_CMD_ATTACK_AIR) {   // the aerial the stick picks (ult_attack.c: 0 n, 1 f, 2 b, 3 hi, 4 lw)
        static const u32 kAir[5] = { 0x80, 0x100, 0x200, 0x400, 0x800 };
        // (the lua2cpp air-attack check reads ATTACK_N alone and takes the kind from get_attack_air_kind: an aerial asked with the stick
        // tilted, which the ground rule above keeps out of ATTACK_N, still carries it in the air; claim ult.input.attack-air-n)
        return kAir[ult_attack_air_kind(w, e)] | (e->situation == SM_AIR ? 0x1u : 0u);
    }
    return 0;
}

// CAT2: the guard's escapes by the stick (FIGHTER_PAD_CMD_CAT2_FLAG_STICK_ESCAPE 0x40000, _F 0x10000, _B 0x20000) are the same inputs as CAT1's ESCAPE
// commands; the taunts (APPEAL_*), the throws and the squat-to-... pairs are made in ult_cmd_cat below, the rest not.

// The CAT4 flag each of the six command lives stands for (UltPad.cmd4_life): Ryu's / Ken's / Terry's SPECIAL_N 0x1, SPECIAL_S 0x4, SPECIAL_HI 0x8 and Kazuya's COMMAND_623STRICT 0x2000 as before;
// Kazuya's others (52g, claim ult.demon.command-inputs): slot 0 COMMAND_323CATCH, 1 COMMAND_623A, 2 COMMAND_6N6AB, 5 COMMAND_623NB (his set has no N / S commands)
static const u32 *c4_map(World *w, Entity *e)
{
    static const u32 kStd[6] = { 0x1, 0x2, 0x4, 0x8, 0x40, 0 };   // (Ryu / Ken: SPECIAL_N2_COMMAND 0x2, Ken's ATTACK_COMMAND1 0x40: claim ult.ryu.command-attack)
    static const u32 kDemon[6] = { 0x4000000, 0x10000, 0x2000000, 0x8, 0x2000, 0x1000 };
    static const u32 kDolly[6] = { 0x1, 0x300, 0x4, 0x8, 0xC00, 0 };   // (Terry's super specials: slot 1 SUPER_SPECIAL_COMMAND 0x100 = Power Geyser, slot 4 SUPER_SPECIAL2_COMMAND 0x400 = Buster Wolf: ult_ft_dolly.c)
    return !strcmp(ult_char(w, e)->base.name, "demon") ? kDemon : !strcmp(ult_char(w, e)->base.name, "dolly") ? kDolly : kStd;
}
u32 ult_cmd_cat(World *w, Entity *e, int cat)
{
    if (cat == 1) {
        u32 c = ult_cext(e)->pad.cmd, r = 0;
        if (c & ULT_CMD_ESCAPE) r |= 0x40000;
        if (c & ULT_CMD_ESCAPE_F) r |= 0x10000;
        if (c & ULT_CMD_ESCAPE_B) r |= 0x20000;
        if (c & ULT_CMD_SESC_F) r |= 0x10000;
        if (c & ULT_CMD_SESC_B) r |= 0x20000;
        // DASH_ATTACK_S4 (0x80): the smash command in a dash (status_Dash_Main_common starts ATTACK_S4_START on it while the dash's NO_S4 flag is off, dash_s4_frame frames in; mv_cstick_mario 404: a flick
        // and the attack button within the dash's first frames is the forward smash); the same input as CAT1's ATTACK_S4 (claim ult.dash.s4-command)
        // (the smash command's flick window is shorter than the dash's: an A pressed 4 or 5 ticks after the flick is the dash's smash as well, mv_cstick_mario 598 / 665; the dash itself shuts the term at
        //  dash_s4_frame; so the flag is the attack button with the stick at the smash's 0.85 whether or not the flick is recent)
        if ((ult_cext(e)->pad.cmd & ULT_CMD_ATTACK_S4) || ((ult_cext(e)->pad.cmd & ULT_CMD_ATTACK_S3) && sm_absf(ult_cext(e)->pad.stick[0]) >= 0.85F)) r |= 0x80;
        // AIR_LASSO (0x2000000): the catch command in the air (Samus's and Link's Z-air; sp_samus_zair 491: the grab press out of a jump is AIR_LASSO and no air dodge, the group's order puts the
        // lasso before the escape; the status needs a fighter whose air_lasso_type is not none, the lua checks); claim ult.samus.air-lasso
        // (with an item in the hand the press is the Z-drop's ITEM_LIGHT_DROP_AIR of CAT3 instead, below: item_zdrop_link 425, Link's bomb dropped and no hookshot; claim ult.item.zdrop)
        if ((ult_cext(e)->pad.cmd & ULT_CMD_CATCH) && e->situation != SM_GROUND && (!ult_item_held(w, e))) r |= 0x2000000;
        // SQUAT_TO_SQUAT_F 0x1000 / _B 0x2000: the stick held down (squat_stick_y) and toward the facing past squat_f_stick_x_min, or away past squat_b_stick_x_min; the crouch's statuses
        // (SquatWait, SquatF / SquatB of lua2cpp_common, for a fighter whose squat_walk_type is SQUAT_WALK) take the crawl on it (sp_pikachu_pbn2_crawl 381 / 421 / 451 / 491: x 0.49 to the side
        // is enough, claim ult.squat.crawl-command)
        {
            const UltExt *xs = ult_cext(e);
            if (e->situation == SM_GROUND && xs->pad.stick[1] <= ult_cp(w, e, "squat_stick_y")) {
                f32 sx = xs->pad.stick[0] * (f32)e->posture.facing;
                if (sx >= ult_cp(w, e, "squat_f_stick_x_min")) r |= 0x1000;
                if (sx <= ult_cp(w, e, "squat_b_stick_x_min")) r |= 0x2000;
            }
        }
        // APPEAL_S_L 0x1, APPEAL_S_R 0x2, APPEAL_HI 0x4, APPEAL_LW 0x8 (lua_const.rs): the D-pad's press as a buffered command (ult_game.c pad_commands), which the
        // lifted sub_transition_group_check_ground takes as APPEAL in any status running it (a landing after its lag: sp_edge_moves_fx 1379; claim ult.lua.appeal-cat2)
        {
            const u32 c2 = ult_cext(e)->pad.cmd;
            if (c2 & ULT_CMD_APPEAL_S_L) r |= 0x1;
            if (c2 & ULT_CMD_APPEAL_S_R) r |= 0x2;
            if (c2 & ULT_CMD_APPEAL_HI) r |= 0x4;
            if (c2 & ULT_CMD_APPEAL_LW) r |= 0x8;
        }
        if (ult_cext(e)->pad.trigger & 0x8) r |= 0x1000000;   // COMMON_GUARD: the guard button's press (the ledge's roll: claim ult.lua.cat2-guard)
        // DOWN_TO_DOWN_STAND_FB 0x200 / DOWN_TO_DOWN_STAND 0x400: the get-up by the stick of a fighter lying on the floor (DOWN, DOWN_WAIT, DOWN_WAIT_CONTINUE, DOWN_DAMAGE): the stick past
        // stand_fb_stick_x to a side rolls, past stand_stick_y UP (not down: down_ramp_dn stays lying) gets up in place (claim ult.down.getup-stick; down_stand / down_ramp_up / down_ramp_side)
        if (ult_cext(e)->status == 0x50 || ult_cext(e)->status == 0x53 || ult_cext(e)->status == 0x54 || ult_cext(e)->status == 0x5A) {
            f32 sx = ult_cext(e)->pad.stick[0], sy = ult_cext(e)->pad.stick[1];
            if (sx < 0.0F) sx = -sx;
            if (sx >= ult_cp(w, e, "stand_fb_stick_x")) r |= 0x200;
            if (sy >= ult_cp(w, e, "stand_stick_y")) r |= 0x400;
        }
        // THROW_F / _B / _HI / _LW (0x100000 .. 0x800000): the stick of a held fighter's throw (claim ult.grab.throw)
        // PB-W-UFX-SMOKE (claim ult.grab.throw-in-pull): CATCH_PULL's own main reads them too: a stick held through the pull throws as the pull ends, a record before
        // CATCH_WAIT would (fx sweep 2026-12-08, every fighter's four throws: the game's THROW right after the pull's last frame, ours two records later)
        // Donkey Kong's cargo hold (SHOULDER_START .. SHOULDER_PASS, 490 .. 499) reads them too (fn_22520: CAT2 THROW_* or IsThrowStick, with an attack): the C-stick
        // away throws back on the ground and in the air (sp_donkey_cargo_cbthrow 471, _air 463: THROW_F_B), which IsThrowStick's main stick alone does not give; claim ult.dk.cargo-cstick
        const s32 cst = ult_cext(e)->status;
        if (cst == UST_CATCH_WAIT || cst == UST_CATCH_PULL || (cst >= 490 && cst <= 499 && !strcmp(ult_char(w, e)->base.name, "donkey"))) {
            u64 t = ult_throw_motion(w, e);
            r |= t == ult_hash40("throw_f") ? 0x100000 : t == ult_hash40("throw_b") ? 0x200000 : t == ult_hash40("throw_hi") ? 0x400000 : t == ult_hash40("throw_lw") ? 0x800000 : 0;
        }
        return r;
    }
    if (cat == 2) {
        u32 r = ult_cext(e)->pad.smash_s_life ? 0x20000u : 0u;   // CAT3: the side special's smash input (Samus's super missile)
        // ITEM_LIGHT_THROW_* (FB4 0x1, HI4 0x2, LW4 0x4, HI 0x8, LW 0x10, FB 0x40): the attack commands while an item is in the hand (claim ult.item.throw-command; sp_link_bomb:
        // A with the stick flicked forward is FB4 and throws the bomb with item_light_throw_f4)
        if (ult_item_held(w, e)) {
            u32 c = ult_cext(e)->pad.cmd;
            if ((c & ULT_CMD_CATCH) && e->situation != SM_GROUND) r |= 0x2000;   // ITEM_LIGHT_DROP_AIR: the grab button in the air (the Z-drop, claim ult.item.zdrop)
            // (FB4 from the press whose flick a status's reset_flick_x cleared: the tilt command stands for it, ult_game.c pad_commands item_s4)
            const bool s4 = (c & ULT_CMD_ATTACK_S4) || ((c & ULT_CMD_ATTACK_S3) && ult_cext(e)->pad.item_s4);
            // HI4 / LW4 read the stick's flick without its resets too (get_flick_no_reset_y, as FB4's x): a stick flicked up on the floor starts the stick jump, whose squat resets
            // the flick, and A on the next frame is still the up smash throw out of the squat (pt_peach_item_ground 1111: item_light_throw_hi4); the window stays the smash's
            // (the player's slow stick, 4 frames from 0.25, is the tilt throw item_light_throw_hi there: 1621). Claim ult.item.air-throw-press
            const UltPad *gp = &ult_cext(e)->pad;
            const bool press = (c & ULT_CMD_ATTACK_AIR) && !s4;
            const bool hi4 = (c & ULT_CMD_ATTACK_HI4) || (press && gp->stick[1] >= ult_cp(w, e, "attack_hi4_stick_y") && (f32)gp->flick_nr[1] < ult_smash_flick(w, e, ULT_FLICK_HI4));
            const bool lw4 = (c & ULT_CMD_ATTACK_LW4) || (press && gp->stick[1] <= ult_cp(w, e, "attack_lw4_stick_y") && (f32)gp->flick_nr[1] < ult_smash_flick(w, e, ULT_FLICK_LW4));
            if (s4) r |= 0x1;
            if (hi4) r |= 0x2;
            if (lw4) r |= 0x4;
            if (c & ULT_CMD_ATTACK_HI3) r |= 0x8;
            if (c & ULT_CMD_ATTACK_LW3) r |= 0x10;
            if ((c & (ULT_CMD_ATTACK_S3 | ULT_CMD_ATTACK_N)) && !s4) r |= 0x40;
            // ITEM_LIGHT_THROW_AIR_FB 0x80 / _FB4 0x100 / _HI 0x200 / _HI4 0x400 / _LW 0x800 / _LW4 0x1000: in the air every attack press throws the held item (the air item
            // group, sub_transition_group_check_air_item_throw, tests ITEM_LIGHT_THROW_AIR_ALL 0x1F80 and not the ground bits), never an aerial: the stick past ULT_ITEM_AIR_STICK
            // along its larger axis picks up / down / forward-back (below it, and with the stick at rest, the forward throw), and a stick that crossed 0.25 within
            // item_air_throw_4_flick (8) frames makes it the smash throw. The C-stick's (its CAT1 smash bits are taken off in the air, ult_game.c pad_commands) is a fresh flick
            // along its larger axis. Recorded: pt_peach_item_cs 430 (the C-stick forward), pt_peach_item_air_r / _l (the C-stick and the flicked stick each way, the player's slow
            // stick up and down over 5 ticks: the smash throws; the stick held up 9 ticks: item_light_throw_air_hi), pt_peach_item_air2 / air3 (the stick held at 0.26 .. 0.375
            // any way and at rest: item_light_throw_air_f; at 0.433 and past: that way's throw). Before, only a smash command threw (the playtest 2026-12-30 daisy-fox note 3:
            // the stick up with A was the up air). Claim ult.item.air-throw-cstick, ult.item.air-throw-press
            if (e->situation != SM_GROUND && (c & ULT_CMD_ATTACK_AIR)) {
                const UltPad *pp = &ult_cext(e)->pad;
                const f32 ax = sm_absf(pp->stick[0]), ay = sm_absf(pp->stick[1]);
                if (pp->c_smash) {
                    r |= ay > ax ? (pp->stick[1] > 0.0F ? 0x400u : 0x1000u) : 0x100u;
                } else {
                    const f32 win = ult_cp(w, e, "item_air_throw_4_flick");
                    if (ay > ax && ay >= ULT_ITEM_AIR_STICK) {
                        const bool f4 = (f32)pp->flick_nr[1] < win;
                        r |= pp->stick[1] > 0.0F ? (f4 ? 0x400u : 0x200u) : (f4 ? 0x1000u : 0x800u);
                    } else if (ax >= ULT_ITEM_AIR_STICK && (f32)pp->flick_nr[0] < win) {
                        r |= 0x100u;
                    } else {
                        r |= 0x80u;
                    }
                }
            }
        }
        return r;
    }
    if (cat == 3) {   // CAT4: Ryu's / Ken's command inputs (ult_cmd_update): SPECIAL_N_COMMAND 0x1, SPECIAL_S_COMMAND 0x4, SPECIAL_HI_COMMAND 0x8
        const UltPad *p = &ult_cext(e)->pad;
        const u32 *kC4 = c4_map(w, e);   // (slot 4: Kazuya's COMMAND_623STRICT, 51c)
        u32 r = 0;
        for (int i = 0; i < 6; i++)
            if (p->cmd4_life[i]) r |= kC4[i];
        if (kC4[1] == 0x300) {   // Terry: the super commands, the forms behind him (UltPad._pad0[0] bit 0 Power Geyser, bit 1 Buster Wolf) with the R flags
            r &= ~0xF00u;
            if (p->cmd4_life[1]) r |= (p->_pad0[0] & 1) ? 0x200u : 0x100u;
            if (p->cmd4_life[4]) r |= (p->_pad0[0] & 2) ? 0x800u : 0x400u;
        }
        return r;
    }
    if (cat != 0) return 0;
    u32 c = ult_cext(e)->pad.cmd, r = 0;
    for (int i = 0; i < ULT_NCMD; i++)
        if (c >> i & 1) r |= game_flag(w, e, 1u << i);
    if (ult_cext(e)->pad._pad0b && !strcmp(ult_char(w, e)->base.name, "tantan")) r |= 0x10;   // ATTACK_S4 from the tick's start: the pre of her air attack reads G.CMD_CAT1 after the air-attack check cleared it (claim ult.tantan.long-air)
    // Donkey Kong carrying (SHOULDER_START .. SHOULDER_PASS, 490 .. 499): the attack button with the stick tilted is still ATTACK_N, what the throw's check asks for (fn_22520: ATTACK_N with the
    // stick's direction; sp_donkey_cargo_uthrow 470: A with the stick up throws up). Claim ult.dk.cargo
    if (ult_cext(e)->status >= 490 && ult_cext(e)->status <= 499 && !strcmp(ult_char(w, e)->base.name, "donkey") &&
        (c & (ULT_CMD_ATTACK_S3 | ULT_CMD_ATTACK_HI3 | ULT_CMD_ATTACK_LW3 | ULT_CMD_ATTACK_S4 | ULT_CMD_ATTACK_HI4 | ULT_CMD_ATTACK_LW4))) r |= 0x1;
    // the forward smash's second swing (status_AttackS4_Main: CAT1 ATTACK_N with ENABLE_COMBO, under s4_combo_max): the attack button with the stick still held forward, half forward
    // or flicked forward again is ATTACK_N too (sp_link_fsmash2_stick: Link's attack_s4_s2 follows all four presses in the game; the neutral-stick rule left only the stick-at-rest
    // press); claim ult.attack.s4-combo-press
    if (ult_cext(e)->status == UST_ATTACK_S4 && (c & (ULT_CMD_ATTACK_S3 | ULT_CMD_ATTACK_HI3 | ULT_CMD_ATTACK_LW3 | ULT_CMD_ATTACK_S4 | ULT_CMD_ATTACK_HI4 | ULT_CMD_ATTACK_LW4))) r |= 0x1;
    // a fighter lying on the floor: the attack button with the stick tilted is still ATTACK_N (the get-up attack; down_attack_up 560: A with the stick up is DOWN_STAND_ATTACK, not the stand-up; claim ult.down.getup-attack)
    if ((ult_cext(e)->status == 0x50 || ult_cext(e)->status == 0x53 || ult_cext(e)->status == 0x54) &&
        (c & (ULT_CMD_ATTACK_S3 | ULT_CMD_ATTACK_HI3 | ULT_CMD_ATTACK_LW3 | ULT_CMD_ATTACK_S4 | ULT_CMD_ATTACK_HI4 | ULT_CMD_ATTACK_LW4))) r |= 0x1;
    // a CPU's stick flick makes no air jump: a short hop's flick at its 14th frame and a flick in DamageFall (26 frames in, and 6) do nothing in the game while the jump button
    // double jumps out of the tumble (tumble2_flick / _flick_late / _flick_air, tumble2_xjump: the probe's port 2, a CPU; claim ult.input.air-flick-jump). A player's does: the
    // human port's flick 6 and 11 frames into a short hop's Jump is JUMP_AERIAL on the next record for Peach and Mario (pt_flick_peach / pt_flick_mario, pt_peach_item_air_r 1110)
    if (e->situation != SM_GROUND && ult_cext(e)->cpu && (ult_cext(e)->status == UST_JUMP || ult_cext(e)->status == UST_DAMAGE_FALL || ult_cext(e)->status == UST_FALL))
        r &= ~game_flag(w, e, ULT_CMD_JUMP);
    r |= ult_wall_jump_cmd(w, e);   // WALL_JUMP_LEFT 0x8000000 / _RIGHT 0x10000000 (ult_wall.c; claim ult.wall.jump-command)
    return r;
}

// ref: ControlModule::get_command_life(boma, cat, flag): the frames the command stays visible (0 when it isn't)
u32 ult_cmd_life(World *w, Entity *e, int cat, u32 flag)
{
    if (cat != 0) return 0;
    const UltExt *x = ult_cext(e);
    for (int i = 0; i < ULT_NCMD; i++)
        if ((x->pad.cmd >> i & 1) && (game_flag(w, e, 1u << i) & flag)) return ult_pad_cmd_life(&x->pad, i);
    return 0;
}

// ref: ControlModule::clear_command_one(boma, cat, flag): the command of that flag is used up
void ult_cmd_clear_flag(World *w, Entity *e, int cat, u32 flag)
{
    if (cat == 3) {
        UltPad *q = &ult_ext(e)->pad;
        const u32 *kC4 = c4_map(w, e);
        for (int i = 0; i < 6; i++)
            if (kC4[i] && (flag & kC4[i])) q->cmd4_life[i] = 0;
        return;
    }
    if (cat == 1) {   // (the taunts' commands)
        static const u32 kAp[4][2] = { { ULT_CMD_APPEAL_S_L, 0x1 }, { ULT_CMD_APPEAL_S_R, 0x2 }, { ULT_CMD_APPEAL_HI, 0x4 }, { ULT_CMD_APPEAL_LW, 0x8 } };
        UltPad *q = &ult_ext(e)->pad;
        for (int k = 0; k < 4; k++)
            if (flag & kAp[k][1]) {
                for (int i = 0; i < ULT_NCMD; i++)
                    if ((1u << i) == kAp[k][0]) q->life[i] = 0;
                q->cmd &= ~kAp[k][0], q->hold &= ~kAp[k][0];
            }
        return;
    }
    if (cat != 0) return;
    UltPad *p = &ult_ext(e)->pad;
    for (int i = 0; i < ULT_NCMD; i++)
        if ((p->cmd >> i & 1) && (game_flag(w, e, 1u << i) & flag)) {
            p->cmd &= ~(1u << i);
            p->life[i] = 0;
            p->hold &= ~(1u << i);
        }
}

// --- Ryu's, Ken's and Terry's command inputs ---------------------------------------------------------------------------------------------------------------
// The game's exec_command reads the stick history for the CAT4 flags of these fighters (native code, not read). Each tick the stick is classified as the native code's params lay it out
// (common.prc special_command_neutral_threshold 0.2, special_command_stick_range: forward within 32.5 degrees of the x axis, the diagonals to 57.5, down / up to 122.5, the back diagonals to
// 153.5, back beyond; facing-relative codes 1 forward, 2 back, 4 down, 8 up, combined for the diagonals, 0 neutral) into a 32-tick history (UltPad.dir_hist, a nibble a tick). The shapes
// were measured in Eden on Ryu, Ken and Terry (claim ult.cmd.motion-rules): see qc and dp below. The flag stays two ticks. Claims ult.ryu.command-input, ult.dolly.command-input.
enum { K_HIST = 32, K_LIFE = 10 };   // (the history's ticks; the ticks a finished motion stays good while its last direction is held: special_command_life_max 10)
static u8 dir_code(const UltPad *p, f32 facing)
{
    const f32 fx = p->stick[0] * facing, y = p->stick[1];
    if (fx * fx + y * y < 0.2F * 0.2F) return 0;   // (special_command_neutral_threshold)
    const f32 ax = sm_absf(fx), ay = sm_absf(y);
    const u8 h = fx >= 0.0F ? 1 : 2, v = y < 0.0F ? 4 : 8;
    // (the sectors' edges as slopes, no libm: tan 32.5 = 0.637070, tan 26.5 = 0.498582 (the back's 153.5), tan 57.5 = 1.569686)
    if (ay <= ax * (fx >= 0.0F ? 0.637070F : 0.498582F)) return h;
    if (ay <= ax * 1.569686F) return (u8)(h | v);
    return v;
}
static u8 hist_at(const UltPad *p, int i) { return (u8)((p->dir_hist[i >> 1] >> ((i & 1) * 4)) & 0xF); }
u8 ult_cmd_dir_now(const UltPad *p) { return hist_at(p, 0); }   // (ult_ft_dolly.c's super chains)
u8 ult_cmd_dir_at(const UltPad *p, int i) { return i >= 0 && i < K_HIST ? hist_at(p, i) : 0; }
static void hist_push(UltPad *p, u8 code)
{
    for (int i = K_HIST - 1; i > 0; i--) {
        const u8 c = hist_at(p, i - 1);
        p->dir_hist[i >> 1] = (u8)((p->dir_hist[i >> 1] & ~(0xF << ((i & 1) * 4))) | c << ((i & 1) * 4));
    }
    p->dir_hist[0] = (u8)((p->dir_hist[0] & 0xF0) | (code & 0xF));
}

// the three codes in order inside the last 16 ticks (hist[0] the latest): each step at the same tick as the one before or later; the last must be the latest tick (Ken's 632, Kazuya's shapes)
static bool seq3(const UltPad *p, bool (*s1)(u8), bool (*s2)(u8), bool (*s3)(u8))
{
    if (!s3(hist_at(p, 0))) return false;
    int i = 15;
    while (i >= 0 && !s1(hist_at(p, i))) i--;
    if (i < 0) return false;
    while (i >= 0 && !s2(hist_at(p, i))) i--;
    return i >= 0;
}
// the end of a run of the code c from index i (the index of the first tick that is not c)
static int run_end(const UltPad *p, int i, u8 c)
{
    while (i < K_HIST && hist_at(p, i) == c) i++;
    return i;
}
// The quarter circles 236 (fin 1, diag 5) and 214 (fin 2, diag 6), measured in Eden (cmd experiments of 2026-12-30, Terry, Ryu, Ken): the button on a tick the stick holds the last direction,
// at most K_LIFE ticks into it (9 in: the command; 11 in, or on the release tick: the plain special); right before that direction the diagonal or the down itself (2 6 + B is the command: the
// diagonal may be skipped), never a neutral (2 3 5 6 and 2 5 6 are the plain special, even one tick of it); between the diagonal and the down other directions may pass but no neutral (2 6 3 6
// and 2 1 3 6 are commands, 2 5 3 6 is not). How long the down is held does not matter (30 ticks: the command).
static bool qc(const UltPad *p, u8 fin, u8 diag)
{
    if (hist_at(p, 0) != fin) return false;
    int i = run_end(p, 0, fin);
    if (i > K_LIFE || i >= K_HIST) return false;
    u8 c = hist_at(p, i);
    if (c == 4) return true;
    if (c != diag) return false;
    i = run_end(p, i, diag);
    for (const int lim = i + K_LIFE; i < K_HIST && i < lim; i++) {
        c = hist_at(p, i);
        if (c == 4) return true;
        if (c == 0) return false;
    }
    return false;
}
// The dragon punch 623, measured the same way: the last direction down-forward or forward (6 2 6 + B is the command too), held at most K_LIFE ticks; before it the down (a neutral may sit
// between: 6 2 5 3), before that the forward, neutrals allowed between them (6 5 2 3); the forward's last tick at most 11 ticks before the last direction's first (seven neutrals after the
// forward: the command, eight: not; a down held 20 ticks between them: not). It is read ahead of the quarter circles (6 2 6 is 623, 2 6 is 236).
static bool dp(const UltPad *p)
{
    const u8 fin = hist_at(p, 0);
    if (fin != 5 && fin != 1) return false;
    int i = run_end(p, 0, fin);
    if (i > K_LIFE) return false;
    const int fin_first = i - 1;
    if (fin == 1) i = run_end(p, i, 5);   // (6 2 3 6: the down-forward on the way)
    i = run_end(p, i, 0);
    if (i >= K_HIST || hist_at(p, i) != 4) return false;
    i = run_end(p, i, 4);
    i = run_end(p, i, 0);
    return i < K_HIST && hist_at(p, i) == 1 && i - fin_first <= 11;
}
static bool k_down(u8 c) { return (c & 4) != 0; }   // (the codes: dir_code; 8 up never combines with 4)
static bool k_df(u8 c) { return c == 5; }
static bool k_fwd_only(u8 c) { return c == 1; }
static bool k_back_only(u8 c) { return c == 2; }
static bool k_down_only(u8 c);
// 41236 (back, down, forward in order, ending on the press tick): the half circle takes longer than the history holds (6 ticks a step, a span of 24, is recognized: sp_ken_w47a_slow41236), so
// the spare cmd4 bytes keep a chain: cmd4[0] the chain's age + 1 since its first back (0: none), cmd4[1] a down came after it. The window is 30 ticks (24 is the longest recorded). Claim ult.ryu.command-attack
enum { K_CHAIN_WINDOW = 30 };
static void chain41236(UltPad *p)
{
    const u8 h = hist_at(p, 0);
    if (p->cmd4[0]) {
        if (p->cmd4[0] > K_CHAIN_WINDOW) { p->cmd4[0] = 0; p->cmd4[1] = 0; }
        else p->cmd4[0]++;
    }
    if (!p->cmd4[0] && k_back_only(h)) { p->cmd4[0] = 1; p->cmd4[1] = 0; }
    else if (p->cmd4[0] && k_down(h)) p->cmd4[1] = 1;
}
static bool shape41236(const UltPad *p)
{
    return k_fwd_only(hist_at(p, 0)) && p->cmd4[0] && p->cmd4[1];
}

// --- Kazuya's command inputs (52g; claim ult.demon.command-inputs) ----------------------------------------------------------------------------------------------------------------
// Recorded (sp_demon_cmd_a / _b, sp_demon_cmdw_*): the 623 shape (forward, a neutral may sit between, down, down-forward) completes on the first tick of the down-forward. On that tick with no
// button it is COMMAND_623NB (ATTACK_STEP 491 the next tick: f N d df, wd 390); with the attack button COMMAND_623STRICT (ATTACK_STEP_2F 493 at once: a_fast 383), with the special button
// SPECIAL_HI_COMMAND (ATTACK_STEP_2S 495: b_stand 387). The attack button one tick later is still STRICT (a_late1: STEP 387, 2F 388); later ones (4 and 6 ticks on) are COMMAND_623A
// (ATTACK_STEP_2 492: a_late4 391, a_slow 399). Down-forward, down, down-forward with the grab button is COMMAND_323CATCH (CATCH_COMMAND 513: 323z 387); forward, neutral, forward with
// attack and special together COMMAND_6N6AB (the game starts ATTACK_STAND_1 498 at once: 6n6ab 387). The flags live two ticks (the status reads them the next tick).
static bool k_down_only(u8 c) { return c == 4; }
static bool k_neutral(u8 c) { return c == 0; }

// the 623 shape ending `off` ticks ago (hist[off] the down-forward): forward, then down, in order, a neutral allowed between them
static bool shape623_at(const UltPad *p, int off)
{
    if (off > 14 || !k_df(hist_at(p, off))) return false;
    int i = 15;
    while (i > off && !k_fwd_only(hist_at(p, i))) i--;
    if (i <= off) return false;
    while (i > off && !k_down_only(hist_at(p, i))) i--;
    return i > off;
}

static void demon_commands(UltPad *p)
{
    u8 h0 = hist_at(p, 0);
    u32 a = p->trigger & 0x1u, b = p->trigger & 0x2u, z = p->trigger & 0x10u;
    int held = 0;
    while (held < 15 && k_df(hist_at(p, held))) held++;   // ticks the down-forward has been held (1 on its first tick)
    if (held > 0 && shape623_at(p, held - 1) && !z) {
        int age = held - 1;
        if (age == 0) {
            if (b) p->cmd4_life[3] = 2;
            else if (a) p->cmd4_life[4] = 2;
            else p->cmd4_life[5] = 2;
        } else if (a && !b) {
            if (age == 1) p->cmd4_life[4] = 2;
            else p->cmd4_life[1] = 2;
        }
    }
    // 6 2 6 with the attack button is COMMAND_623A too (ATTACK_STEP_2 492 in Eden, cmd experiments of 2026-12-30: the forward on the end, its first tick; the strict 623's down-forward
    // never comes). Read like Terry's 6 2 6: dp() (claim ult.demon.command-inputs)
    else if (a && !b && k_fwd_only(h0) && dp(p)) p->cmd4_life[1] = 2;
    // 323: down-forward, down, down-forward with the grab button
    if (z && k_df(h0)) {
        int i = 1;
        while (i < 15 && k_df(hist_at(p, i))) i++;
        int j = i;
        while (j < 15 && k_down_only(hist_at(p, j))) j++;
        if (i < 15 && k_down_only(hist_at(p, i)) && j < 15 && k_df(hist_at(p, j))) p->cmd4_life[0] = 2;
    }
    // 6N6 with attack and special together
    if (a && (p->button & 0x20u) && k_fwd_only(h0)) {   // (a simultaneous A + B is the pad's smash button, buttons 0x28b21 in the game and here)
        int i = 1;
        while (i < 15 && k_fwd_only(hist_at(p, i))) i++;
        int j = i;
        while (j < 15 && k_neutral(hist_at(p, j))) j++;
        if (i < 15 && j > i && j < 15 && k_fwd_only(hist_at(p, j))) p->cmd4_life[2] = 2;
    }
}

void ult_cmd_update(World *w, Entity *e)
{
    const char *n = ult_char(w, e)->base.name;
    bool demon = !strcmp(n, "demon");   // (Kazuya's 623: ult_special_command.c, claim ult.demon.command-inputs)
    if (!demon && strcmp(n, "ryu") && strcmp(n, "ken") && strcmp(n, "dolly")) return;   // (Terry's quarter circles and dragon punch: the same shapes, other statuses; claim ult.dolly.command-input)
    UltPad *p = &ult_ext(e)->pad;
    hist_push(p, dir_code(p, (f32)e->posture.facing));
    for (int i = 0; i < 6; i++)
        if (p->cmd4_life[i]) p->cmd4_life[i]--;
    if (demon) {
        demon_commands(p);
    } else {
    if (!strcmp(n, "ryu") || !strcmp(n, "ken")) chain41236(p);
    // ref: the lua2cpp status code reads FIGHTER_PAD_CMD_CAT4_FLAG_SPECIAL_N / _S / _HI_COMMAND (ryu); the shapes are the Street Fighter motions
    // The half circle 41236 (SPECIAL_N2_COMMAND 0x2: Ryu's with A or B, Ken's with A only; the lifted slot-0x3c function of Ken turns it into ATTACK_COMMAND2 on the ground, sp_ken_w47a_c41236)
    // and Ken's 632 + A (ATTACK_COMMAND1 0x40, sp_ken_w47a_c632): the quarter circles take A as well as B (sp_*_w47a_a236). Claim ult.ryu.command-attack
    const bool ryu = !strcmp(n, "ryu"), ken = !strcmp(n, "ken");
    // (Terry's commands take A too: 236 / 214 / 623 + A start the same statuses as with B, Eden cmd experiments of 2026-12-30; claim ult.dolly.command-input)
    const bool btn_a = (p->trigger & 0x1u) && !(p->trigger & 0x2u), btn_b = (p->trigger & 0x2u) != 0;
    if ((ryu || ken) && (btn_a || btn_b) && shape41236(p) && (ryu || btn_a)) {
        p->cmd4_life[1] = 2;
        p->cmd4[0] = p->cmd4[1] = 0;   // (the chain is spent)
    } else if (ken && btn_a && seq3(p, k_fwd_only, k_df, k_down_only)) {
        p->cmd4_life[4] = 2;
    } else if (btn_a || btn_b) {
        if (dp(p)) p->cmd4_life[3] = 2;
        else if (qc(p, 1, 5)) p->cmd4_life[0] = 2;
        else if (qc(p, 2, 6)) p->cmd4_life[2] = 2;
    }
    }
    if (!strcmp(n, "dolly")) (void)ult_dolly_super_update(w, e);   // (Buster Wolf / Power Geyser: ult_ft_dolly.c, claim ult.dolly.super-command)
    // common sub_transition_group_check_special_command runs the fighter's command check (global slot 0x3c) when FIGHTER_INSTANCE_WORK_ID_FLAG_CAN_SPECIAL_COMMAND (0x20000085) is on;
    // the game's native code raises it with a recognized command (here: while a CAT4 flag is live)
    (void)ult_wk_set_flag(ult_ext(e), 0x20000085u, p->cmd4_life[0] || p->cmd4_life[1] || p->cmd4_life[2] || p->cmd4_life[3] || p->cmd4_life[4] || p->cmd4_life[5]);
}
