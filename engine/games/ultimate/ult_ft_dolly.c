// ult_ft_dolly.c — Terry's super special commands (Buster Wolf, Power Geyser): the command detector and the gauge flag.
//
// The game's native FighterControlModule keeps step counters for the commands (special_command_236236_step >= 6, _214214_step >= 6, _21416_step >= 5, _23634_step >= 5: the lifted
// ESCAPE main of lua2cpp_dolly reads them) and raises CAT4 flags SUPER_SPECIAL_COMMAND 0x100 (Power Geyser, status 505), SUPER_SPECIAL_R_COMMAND 0x200, SUPER_SPECIAL2_COMMAND 0x400
// (Buster Wolf, 506 -> 507) and SUPER_SPECIAL2_R_COMMAND 0x800 with the special button at the end of the motion. The lifted slot-0x3c function (fn_5bc0 of lua2cpp_dolly) turns the flags into
// the statuses on the ground when the instance flag FIGHTER_DOLLY_INSTANCE_WORK_ID_FLAG_ENABLE_SUPER_SPECIAL (0x200000E4) is on. Native code raises that flag; here it follows the damage
// (100 percent or more) as the recordings show (claim ult.dolly.super-command). Recognition is a step machine over the stick's direction codes (ult_cmd.c dir_code), not the game's counters.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ult_hash.h"
#include "ult_status.h"

#include "ult_cmd.h"
#include "ult_game.h"
#include "ult_lua_int.h"
#include "ult_work.h"

// the direction codes (ult_cmd.c: 1 forward, 2 back, 4 down) of the steps: down, down-forward, forward, down-back, back; OPT marks a step that may be skipped (the game takes the quarter circles with
// or without their diagonals: 2 6 2 6 + B is Buster Wolf, sp_dolly_w48a_buster_nodiag)
enum { D_DOWN = 4, D_DF = 5, D_FWD = 1, D_DB = 6, D_BACK = 2, OPT = 0x80 };
typedef struct SuperPat { u8 len; u8 step[6]; } SuperPat;
// the chains, one byte each in UltPad.cmd4: the steps matched (3 bits) and the ticks since the last one matched or was held (5 bits)
static const SuperPat kPat[6] = {
    { 6, { D_DOWN, D_DF | OPT, D_FWD, D_DOWN, D_DF | OPT, D_FWD } },     // 0: 236236 -> SUPER_SPECIAL2_COMMAND 0x400 (Buster Wolf)
    { 6, { D_DOWN, D_DB | OPT, D_BACK, D_DOWN, D_DF | OPT, D_FWD } },    // 1: 214236 -> SUPER_SPECIAL_COMMAND 0x100 (Power Geyser)
    { 6, { D_DOWN, D_DB | OPT, D_BACK, D_DOWN, D_DB | OPT, D_BACK } },   // 2: 214214 -> SUPER_SPECIAL2_R_COMMAND 0x800 (Buster Wolf behind)
    { 6, { D_DOWN, D_DF | OPT, D_FWD, D_DOWN, D_DB | OPT, D_BACK } },    // 3: 236214 -> SUPER_SPECIAL_R_COMMAND 0x200 (Power Geyser behind)
    { 5, { D_DOWN, D_DB, D_BACK, D_DB, D_FWD } },                        // 4: 21416 -> SUPER_SPECIAL_COMMAND 0x100 (the short form, sp_dolly_w48a_geyser_21416)
    { 5, { D_DOWN, D_DF, D_FWD, D_DF, D_BACK } },                        // 5: 23634 -> SUPER_SPECIAL_R_COMMAND 0x200
};
// ticks the stick may sit off the next step before the chain is lost / the button may come after the last step was let go: measured in Eden (cmd experiments of 2026-12-30, claim
// ult.dolly.super-command): 2, 17 neutral ticks, 6 2 6 + B is Buster Wolf, 18 are not; the button 14 ticks after the release still is, 15 not (the playtest's Power Geyser, 2 6 2 4 with up to ten
// neutral ticks between the steps and A eight after the last, needs both)
enum { W_GAP = 17, W_BUF = 15 };

static bool code_is(u8 h, u8 want) { return h == (want & 0x7F); }   // (dir_code's codes: one per sector)

// The motion's last two steps: the final direction's entry (this tick) at most W_SPAN ticks after the entry of the step two before it (the diagonals counted where they were made): Eden, cmd
// experiments of 2026-12-30 (claim ult.dolly.super-windows): 2 6(3) 2(3) 6 with 14 or 17 neutral ticks after the first 6: Buster Wolf (17, 20); the first 6 held 20, or both later steps held 12: the
// plain special (23, 24); 236236 at nine ticks a step: Buster Wolf (the 2 to the last 6: 18). Read from the direction history, as a stand-in for the native step counters. Only the Buster Wolf
// chains (236236, 214214): the playtest's Power Geyser (6 held 8, 9 neutral, 2 held 10, 6 neutral, 4: a span of 33) comes out in the game (cmd_dolly_raw2 446)
enum { W_SPAN = 20 };
static bool is_step(u8 c) { return c == D_DOWN || c == D_DF || c == D_FWD || c == D_DB || c == D_BACK; }
static bool span_ok(const UltPad *p)
{
    int i = 1;
    for (int run = 0; run < 2; run++) {
        while (i <= W_SPAN && !is_step(ult_cmd_dir_at(p, i))) i++;   // (neutrals and the up directions between the steps)
        if (i > W_SPAN) return false;
        const u8 c = ult_cmd_dir_at(p, i);
        while (i <= W_SPAN && ult_cmd_dir_at(p, i + 1) == c) i++;
        if (i > W_SPAN) return false;
        i++;   // (past the run's first tick)
    }
    return true;   // (the second run's first tick was found within W_SPAN)
}

// one tick of a chain
static void step_chain(u8 *b, const SuperPat *pt, const UltPad *p, u8 h, bool span)
{
    u32 st = *b & 7, age = *b >> 3;
    if (st > 0 && code_is(h, pt->step[st - 1])) { age = 0; goto done; }                    // (the step still held)
    if (st < pt->len && code_is(h, pt->step[st])) { st++; age = 0; goto check; }
    if (st < pt->len && (pt->step[st] & OPT) && st + 1 < pt->len && code_is(h, pt->step[st + 1])) { st += 2; age = 0; goto check; }   // (an optional diagonal skipped)
    if (st > 0 && ++age > W_GAP) { st = 0; age = 0; }
    if (st == 0 && code_is(h, pt->step[0])) { st = 1; age = 0; }
    goto done;
check:
    if (span && st == pt->len && !span_ok(p)) { st = 0; age = 0; }   // (too slow at the end: the chain is lost)
done:
    *b = (u8)(st | (age << 3));
}

// The Go! gauge / 100 percent condition of the supers: the flag native code keeps (claim ult.dolly.super-command)
bool ult_dolly_super_ready(const Entity *e)
{
    return e->fighter.percent >= 100.0F;
}

// every tick, after ult_cmd_update has pushed the direction history: advance the chains, raise the super flags with the attack or special button at a finished chain (slot 4 of the dolly's c4 map the
// Buster Wolf, slot 1 the Power Geyser, UltPad._pad0[0] bit 0 / 1 marking the forms behind: 0x200 / 0x800), keep the ENABLE flag. Returns true when a super command was made this tick (the ordinary
// commands of the same press are dropped).
bool ult_dolly_super_update(World *w, Entity *e)
{
    (void)w;
    UltPad *p = &ult_ext(e)->pad;
    const u8 h = ult_cmd_dir_now(p);
    for (int i = 0; i < 6; i++) step_chain(&p->cmd4[i], &kPat[i], p, h, i == 0 || i == 2);
    bool ok;
    static u32 flag;
    static bool tried;
    if (!tried) {
        tried = true;
        flag = ult_lua_cval("FIGHTER_DOLLY_INSTANCE_WORK_ID_FLAG_ENABLE_SUPER_SPECIAL", &ok);
        if (!ok) flag = 0;
    }
    const bool ready = ult_dolly_super_ready(e);
    if (flag) (void)ult_wk_set_flag(ult_ext(e), flag, ready);
    const bool a = (p->trigger & 0x1u) != 0, b = (p->trigger & 0x2u) != 0;
    if (!ready || a == b) return false;   // (the attack or the special button, not both: both together is the smash button)
    int hit = -1;
    for (int i = 0; i < 6 && hit < 0; i++)
        if ((p->cmd4[i] & 7) == kPat[i].len && (p->cmd4[i] >> 3) <= W_BUF) hit = i;
    if (hit < 0) return false;
    const bool geyser = hit == 1 || hit == 3 || hit == 4 || hit == 5, behind = hit == 2 || hit == 3 || hit == 5;
    p->cmd4_life[geyser ? 1 : 4] = 2;
    p->_pad0[0] = (u8)((p->_pad0[0] & ~(geyser ? 1 : 2)) | (behind ? (geyser ? 1 : 2) : 0));
    memset(p->cmd4, 0, sizeof p->cmd4);
    p->cmd4_life[0] = p->cmd4_life[2] = p->cmd4_life[3] = 0;
    return true;
}

// --- Buster Wolf's catch ----------------------------------------------------------------------------------------------------------------------------
// ref: lua2cpp_dolly SUPER_SPECIAL2 (506) / SUPER_SPECIAL2_BLOW (507) and lua2cpp_common status_DollySuperSpecial2Capture: the punch of super_special2_start (ATTACK, 5.0 damage) that hits a fighter
// takes it as a bare no-reaction hit (the probe logs a hit with no attacker) and catches it: the victim goes to DOLLY_SUPER_SPECIAL2_CAPTURE (430), Terry to BLOW (507) in the same tick, his
// work ints naming the target (STATUS_SUPER_SPECIAL2_WORK_INT_TARGET_OBJECT_CATEGORY / _ID / _SITUATION, which the native hit code writes). Claim ult.dolly.buster-catch
#include "ult_hit.h"
void ult_dolly_fire_hit(World *w, Entity *owner);   // ult_ft_dolly_art.inc
bool ult_dolly_buster_hit(World *w, Entity *atk, Entity *v, s32 vi)
{
    if (atk->kind != SM_KIND_FIGHTER || atk->game != SM_GAME_ULTIMATE || v->kind != SM_KIND_FIGHTER || ult_cext(atk)->status != 506 || strcmp(ult_char(w, atk)->base.name, "dolly")) return false;
    bool ok;
    u32 id_cat = ult_lua_cval("FIGHTER_DOLLY_STATUS_SUPER_SPECIAL2_WORK_INT_TARGET_OBJECT_CATEGORY", &ok), id_obj, id_sit;
    if (!ok) return false;
    id_obj = ult_lua_cval("FIGHTER_DOLLY_STATUS_SUPER_SPECIAL2_WORK_INT_TARGET_OBJECT_ID", &ok);
    if (!ok) return false;
    id_sit = ult_lua_cval("FIGHTER_DOLLY_STATUS_SUPER_SPECIAL2_WORK_INT_TARGET_SITUATION", &ok);
    if (!ok) return false;
    UltExt *x = ult_ext(atk);
    (void)ult_wk_set_int(x, id_cat, 0);   // BATTLE_OBJECT_CATEGORY_FIGHTER
    (void)ult_wk_set_int(x, id_obj, (s32)(0x50000001u + (u32)vi));
    (void)ult_wk_set_int(x, id_sit, v->situation == SM_GROUND ? 0 : 2);
    bool hit_ok;
    u32 id_hit = ult_lua_cval("FIGHTER_DOLLY_STATUS_SUPER_SPECIAL2_WORK_FLAG_HIT", &hit_ok);
    if (hit_ok) (void)ult_wk_set_flag(x, id_hit, true);
    if (!ult_special_catch(w, atk, vi, 0x1AEu)) return false;
    // ref: status_DollySuperSpecial2Capture: Link.set_attribute(LINK_NO_CAPTURE, REFERENCE_PARENT_STOP): the victim stops with Terry (BLOW's set_hit_stop_frame), and the stop shows no hitlag
    // (hitlag 0, state_frame 0, anim_rate 0 for 17 records: sp_dolly_w47f_buster 375 .. 392); its no-stop energy (the pull) goes on
    ult_dolly_fire_hit(w, atk);
    UltExt *xv = ult_ext(v);
    xv->stop_damage = x->stop_hit;
    xv->stop_quiet = 1;
    return true;
}
