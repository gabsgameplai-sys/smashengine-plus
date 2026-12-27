// ult_ft_ryu.c — Ryu's and Ken's light / strong normals (research/ultimate/status_interpreter.md section 62a).
//
// Their jab, tilts and smash start in a STRONG motion (attack_11_s / attack_11_near_s, attack_s3_s_s, attack_hi3_s, attack_lw3_s) and switch to the WEAK one (attack_11_w, attack_s3_s_w /
// attack_near_w, attack_hi3_w, attack_lw3_w) when no button is held a tick later (a tap is weak, a hold stays strong). The switch is C++, not lua: the fighter's per-frame hook
// (main+0x10d4df0, sub_10d5a80) and the msc event 0x265a5c1b6b that the status's first frame sends (fn_1ce10) both end in the same function. The same hook keeps the instance flag
// FIGHTER_RYU_INSTANCE_WORK_ID_FLAG_NEAR_OPPONENT (0x200000e7) up to date: the jab and the tilts start in their near motions when an opponent's area is within near_opponent_range_x.
// ref: lifted main 0x10d4df0 (the hook), 0x10d5a80 (the weak branch), 0x10d85f0 (the event dispatcher); lua2cpp_ryu fn_18050 / fn_1ce10 (the callers)
// Claims ult.ryu.weak-branch, ult.ryu.near-opponent.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ult_a64.h"
#include "ult_cmd.h"
#include "ult_hash.h"
#include "ult_lua_int.h"
#include "ult_status.h"
#include "ult_work.h"

enum { IW_FLAG_NEAR_OPPONENT = 0x200000e7, IW_FLAG_NEAR_FIX = 0x200000e8, SW_FLAG_WEAK = 0x21000022 };

static bool ryu_family(World *w, const Entity *e)
{
    const char *n = ult_char(w, e)->base.name;
    return !strcmp(n, "ryu") || !strcmp(n, "ken");
}

// the per-frame near test: another team's fighter whose area is within near_opponent_range_x in front of (or overlapping) this one's
static bool near_opponent(World *w, Entity *e)
{
    const UltExt *x = ult_cext(e);
    f32 rx = ult_param_hash(w, e, ult_hash40("param_private"), ult_hash40("near_opponent_range_x"));
    f32 lr = (f32)e->posture.facing;
    f32 px = e->posture.pos.x;
    f32 mn = px + x->jbox[0], mx = px + x->jbox[1];
    for (int i = 0; i < w->nentities; i++) {
        const Entity *o = &w->entities[i];
        if (o == e || o->kind != SM_KIND_FIGHTER || o->game != SM_GAME_ULTIMATE) continue;
        s32 os = ult_cext(o)->status;
        if (os == 470 || os == 181) continue;   // (dead / waiting to revive)
        f32 omn = o->posture.pos.x + ult_cext(o)->jbox[0], omx = o->posture.pos.x + ult_cext(o)->jbox[1];
        if (lr != 1.0F) {   // facing left
            if (mn - rx > omx) continue;
            if (omn - rx <= px) return true;
        } else {
            if (rx + mx < omn) continue;
            if (rx + omx >= px) return true;
        }
    }
    return false;
}

// sub_10d5a80(strong, weak): a strong normal whose buttons are all up changes to its weak motion at frame 0
void ult_ryu_weak_branch(World *w, Entity *e, u64 strong, u64 weak)
{
    UltExt *x = ult_ext(e);
    if (!ryu_family(w, e)) return;
    if (x->stopped) return;   // (Stop.is)
    bool on = false;
    (void)ult_wk_get_flag(x, SW_FLAG_WEAK, &on);
    if (on) return;
    const UltMotionDef *m = ult_motion_def(w, e, x->motion);
    if (!m || m->kind != strong) return;
    if (x->pad.button & 0x7FFFu) return;   // Control.button(): any button still down keeps the strong version
    if (ult_cmd_cat(w, e, 0) & 0x200000u) return;   // (a jump button command: the mini jump attack)
    s32 idx = ult_motion_index(ult_char(w, e), weak);
    if (idx < 0) return;
    (void)ult_wk_set_flag(x, 0x21000023u, false);
    (void)ult_wk_set_flag(x, 0x21000024u, false);
    (void)ult_wk_set_flag(x, 0x21000025u, false);
    ult_change_motion(w, e, weak, 0.0F, 1.0F);
    // the carried speed of the motion energy (the run brake's decay, fed by no root motion) is dropped with the motion (sp_ken_jab 348: the position still took the step, the energy reads 0); a
    // speed that the strong clip's Trans step made stays (sp_ken_ftilt 348: 0.1351, braked from there)
    if (!(m->flags & 0x4)) x->en[ULT_KE_MOTION].speed[0] = x->en[ULT_KE_MOTION].speed[1] = 0.0F;
    (void)ult_wk_set_flag(x, SW_FLAG_WEAK, true);
}

// the per-frame hook (main+0x10d4df0), run once a tick before the status's exec
void ult_ryu_exec(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (!ryu_family(w, e)) return;
    bool near_fixed = false;
    (void)ult_wk_get_flag(x, IW_FLAG_NEAR_FIX, &near_fixed);
    bool near = false;
    (void)ult_wk_get_flag(x, IW_FLAG_NEAR_OPPONENT, &near);
    // the flag keeps what the last tick before the attack found: the attack's own statuses do not refresh it (a back tilt faces away from the opponent and still takes the near motion, sp_ken_w46_cmd4
    // 387; the game's IW_FLAG 0x200000e8 gate, whose writer was not found); claim ult.ryu.near-opponent
    if (x->status == 39 || (x->status >= 42 && x->status <= 44) || x->status == 0x1E1) near_fixed = true;
    if (!near_fixed) {
        near = near_opponent(w, e);
        (void)ult_wk_set_flag(x, IW_FLAG_NEAR_OPPONENT, near);
    }
    u64 s = 0, wk = 0;
    switch (x->status) {
    case 39: s = ult_hash40(near ? "attack_11_near_s" : "attack_11_s"); wk = ult_hash40("attack_11_w"); break;
    case 42: s = ult_hash40("attack_s3_s_s"); wk = ult_hash40(near ? "attack_near_w" : "attack_s3_s_w"); break;
    case 43: s = ult_hash40("attack_hi3_s"); wk = ult_hash40("attack_hi3_w"); break;
    case 44: s = ult_hash40("attack_lw3_s"); wk = ult_hash40("attack_lw3_w"); break;
    case 0x1E1: s = ult_hash40("attack_near_s"); wk = ult_hash40("attack_11_w"); break;   // FIGHTER_RYU_STATUS_KIND_ATTACK_NEAR (0x1dc + 5)
    default: return;
    }
    ult_ryu_weak_branch(w, e, s, wk);
    // the second per-frame hook (main+0x10d5f30 -> sub_10d6430(strong motion, the status's w_frame)): while the strong motion plays and nothing decided, a counter (status int 0x11000012) counts
    // the ticks; past attack_11_w_frame / attack_s3_w_frame / attack_hi3_w_frame / attack_lw3_w_frame (5) the strong version is kept for good (flag 0x21000022 on: no weak switch from then on;
    // sp_ken_w46_jabhold, a release at the 28th tick leaves attack_11_near_s playing); claim ult.ryu.weak-window
    bool decided = false;
    (void)ult_wk_get_flag(x, SW_FLAG_WEAK, &decided);
    const UltMotionDef *m = ult_motion_def(w, e, x->motion);
    if (decided || !m || m->kind != s || x->stopped) return;
    const char *pn = x->status == 39 ? "attack_11_w_frame" : x->status == 42 ? "attack_s3_w_frame" : x->status == 43 ? "attack_hi3_w_frame" : x->status == 44 ? "attack_lw3_w_frame" : "attack_11_w_frame";
    s32 cnt = 0;
    (void)ult_wk_get_int(x, 0x11000012u, &cnt);
    cnt++;
    (void)ult_wk_set_int(x, 0x11000012u, cnt);
    if (cnt > (s32)ult_param_hash(w, e, ult_hash40("param_private"), ult_hash40(pn))) (void)ult_wk_set_flag(x, SW_FLAG_WEAK, true);
}

// An attacker's jostle depth (z) holds through the stop of its own hit when its motion carries the motion list's no_stop_intp flag (the one that also stops the motion's creep in the
// stop) and steps back 0.1 a tick when it creeps (claim ult.w51a.stop-depth-nsi; Ryu's, Ken's and Terry's motions all carry it, Roy's up smash does, his tilts do not).
// ref: the game's StopModule keeps such a stop in its +0x10 slot (the stopped branch of the fighter's per-frame update), the creeping ones in +0x48 (the running branch)
bool ult_ryu_keeps_depth(World *w, const Entity *e)   // (the name predates wave 51a: it tests the flag now, not a fighter list)
{
    const UltMotionDef *m = ult_motion_def(w, e, ult_cext(e)->motion);
    return m && m->no_stop_intp;
}

// lua2cpp_ryu fn_2c5c0 (TURN's pre): the opponent side float (SPECIAL_COMMAND_USER_IW_FLOAT_OPPONENT_LR_1ON1, 0x4C) not 0 and equal to the facing interrupts into WALK_BACK (FIGHTER_RYU_STATUS_KIND_WALK_BACK,
// 486): the fighter backs away facing the opponent instead of turning round (sp_ken_w46_cmd4 379: the stick back from a stand-off). The pre interrupts before the status starts, so the facing is
// not reversed; claim ult.ryu.walk-back
s32 ult_ryu_turn_redirect(World *w, Entity *e, s32 status)
{
    if (status != UST_TURN || !ryu_family(w, e)) return status;
    f32 side = 0.0F;
    (void)ult_wk_get_float(ult_ext(e), 0x4Cu, &side);
    return side != 0.0F && side == (f32)e->posture.facing ? 486 : status;
}
