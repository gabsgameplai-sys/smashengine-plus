// ult_special_command.c — the "special command user" fighters' look at the opponent (research/ultimate/status_interpreter.md section 51c).
//
// FighterSpecializer_Demon / _Dolly::update_opponent_lr_1on1(boma, status) (the WAIT / TURN / WALK / SQUAT_WAIT pre and main loops call it) finds the side of the one opponent and stores it in the
// instance float FIGHTER_SPECIAL_COMMAND_USER_INSTANCE_WORK_ID_FLOAT_OPPONENT_LR_1ON1 (0x4C, shared by Ryu, Ken, Terry and Kazuya); the lua then turns the fighter by himself (TURN_AUTO 484)
// when the float is not his facing. Claims ult.demon.turn-auto, ult.ryu.turn-auto.
// ref: lifted main FighterSpecializer_Demon::update_opponent_lr_1on1 (0x934990) and its search sub_69a6e0 (tools/ultimate_lift.py native)
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ult_a64.h"
#include "ult_cmd.h"
#include "ult_hash.h"
#include "ult_lua_int.h"
#include "ult_status.h"
#include "ult_work.h"

enum { OPP_LR_FLOAT = 0x4C };

// sub_69a6e0: the side (+1 right, -1 left, 0 none) of the single opponent in range, for a fighter on the floor whose status is not one of the listed ones.
static bool g_early_rebirth;   // (the per-frame refresh runs before the fighter manager revives a fighter whose Standby is at its last frame)
static f32 opponent_side(World *w, Entity *e, s32 status, bool no_search)
{
    // statuses 28 + {0, 52, 55 .. 58, 62, 117 .. 119, 127 .. 138} answer 0 (the switch's first arm); 30 does when its motion is just_shield_off
    s32 k = status - 0x1c;
    if (k >= 0 && k <= 138) {
        static const s32 kNone[] = { 0, 52, 55, 56, 57, 58, 62, 117, 118, 119 };
        for (size_t i = 0; i < sizeof kNone / sizeof kNone[0]; i++)
            if (k == kNone[i]) return 0.0F;
        if (k >= 127) return 0.0F;
        if (k == 2 && ({ const UltMotionDef *m = ult_motion_def(w, e, ult_cext(e)->motion); m && m->kind == ult_hash40("just_shield_off"); })) return 0.0F;
    }
    if (no_search || e->situation != SM_GROUND) return 0.0F;
    f32 range = ult_param_hash(w, e, ult_hash40("param_private"), 0x19996b81b6ull);
    f32 side = 0.0F;
    int count = 0;
    for (int i = 0; i < w->nentities; i++) {
        const Entity *o = &w->entities[i];
        if (o == e || o->kind != SM_KIND_FIGHTER || o->game != SM_GAME_ULTIMATE) continue;
        s32 os = ult_cext(o)->status;
        // (the revival request is the fighter manager's, ahead of every fighter's main: a fighter in STANDBY past dead_rebirth_wait_frame is already in REBIRTH when this one looks, sp_ryu_away 727)
        bool reborn = os == 470 && (f32)ult_cext(o)->status_frame + (g_early_rebirth ? 1.0F : 0.0F) > ult_cp(w, o, "dead_rebirth_wait_frame");
        if (reborn) {   // (its place is the rebirth's: above the stage's middle, x 0 on the stages recorded; the dead body's place is still the blast zone's)
            if (count > 0) return 0.0F;
            side = e->posture.pos.x < 0.0F ? 1.0F : -1.0F;
            count++;
            continue;
        }
        if (os == 470 || os == 181) {   // knocked out / waiting for the rebirth: counted, never the target
            if (count > 0) return 0.0F;
            count++;
            continue;
        }
        f32 dx = o->posture.pos.x - e->posture.pos.x, dy = o->posture.pos.y - e->posture.pos.y;
        if (dx * dx + dy * dy > range * range) continue;
        if (count > 0) return 0.0F;   // a second fighter near: no 1-on-1
        side = o->posture.pos.x > e->posture.pos.x ? 1.0F : -1.0F;
        count++;
    }
    return side;
}

// update_opponent_lr_1on1(boma, status)
int ult_n_opponent_lr_1on1(UltVm *vm)
{
    NEED_ENT(vm);
    World *w = W(vm);
    Entity *e = E(vm);
    UltExt *x = ult_ext(e);
    s32 status = (s32)vm->x[1];
    bool dolly = !strcmp(ult_char(w, e)->base.name, "dolly");
    bool no_search = status == 25 || (dolly && status >= 500 && status <= 507 && ((193u >> (status - 500)) & 1u));
    f32 dir = opponent_side(w, e, status, no_search);
    f32 v8 = dir;
    if (dir != 0.0F && (status & ~1) == 126 && (f32)e->posture.facing != dir) v8 = 0.0F;   // (the guard-off statuses: only while already facing it)
    (void)ult_wk_set_float(x, OPP_LR_FLOAT, v8);
    return 0;
}

// --- Ryu's and Ken's TURN_AUTO (484) -------------------------------------------------------------------------------------------------------------------------
// Their lua2cpp modules carry no WAIT / TURN_AUTO: the game decides in code not found (claim ult.ryu.turn-auto); the sim takes the Kazuya / Terry script's shape (lifted lua2cpp_demon
// WAIT.main.loop, TURN_AUTO): Wait's main, then OPPONENT_LR_1ON1 != the facing makes TURN_AUTO, which reverses the facing at once, plays `turn` and returns to Wait at the motion's end.
static bool turn_user(World *w, const Entity *e)
{
    const char *n = ult_char(w, e)->base.name;
    return !strcmp(n, "ryu") || !strcmp(n, "ken");
}

enum { ST_TURN_AUTO = 484 };

bool ult_spcmd_turn_auto_wait(World *w, Entity *e)
{
    // (Kazuya's interpreted WAIT loop turns by the float alone; the game refreshes it every frame, sp_demon_jab 553: Fox revives behind him; claim ult.demon.turn-auto-refresh)
    if ((!strcmp(ult_char(w, e)->base.name, "demon") || !strcmp(ult_char(w, e)->base.name, "dolly")) && e->situation == SM_GROUND) {   // (Terry's lifted WAIT loop has the same shape: sp_dolly_nrm_fsmash 649, claim ult.dolly.turn-auto-refresh)
        g_early_rebirth = true;
        (void)ult_wk_set_float(ult_ext(e), OPP_LR_FLOAT, opponent_side(w, e, UST_WAIT, false));
        g_early_rebirth = false;
        return false;
    }
    if (!turn_user(w, e) || e->situation != SM_GROUND) return false;
    f32 dir = opponent_side(w, e, UST_WAIT, false);
    (void)ult_wk_set_float(ult_ext(e), OPP_LR_FLOAT, dir);
    if (dir == 0.0F || dir == (f32)e->posture.facing) return false;
    if (ult_cext(e)->status_frame <= 1 && ult_cext(e)->prev_status == UST_WAIT) return false;   // (the place's Wait: its frame's main read the side from before, ult_spcmd_place_facing)
    ult_request_status(e, ST_TURN_AUTO);
    return true;
}

// Kazuya's and Terry's opponent side outside Wait. The search's status list (sub_69a6e0: the dodges, guard-offs, ...) only makes sense for a caller that passes whatever status the fighter is in,
// and their lua reads the float in statuses that never refresh it (Terry's WALK.main.loop.loop turns him by it): the game keeps it fresh every frame, as in Wait (ult.demon.turn-auto-refresh).
// Refreshed only there, a float left from before a back dodge round Fox made the walk toward him that followed turn Terry away, and the side special he pressed then went the wrong way
// (the player's terry-fox note 1); claim ult.dolly.opponent-lr-every-status
void ult_spcmd_opponent_refresh(World *w, Entity *e)
{
    const char *n = ult_char(w, e)->base.name;
    if ((strcmp(n, "demon") && strcmp(n, "dolly")) || e->situation != SM_GROUND) return;
    g_early_rebirth = true;
    (void)ult_wk_set_float(ult_ext(e), OPP_LR_FLOAT, opponent_side(w, e, ult_cext(e)->status, false));
    g_early_rebirth = false;
}

bool ult_spcmd_turn_auto_enter(World *w, Entity *e, s32 status)
{
    if (status != ST_TURN_AUTO || !turn_user(w, e)) return false;
    e->posture.facing = -e->posture.facing;
    ult_change_kinetic(w, e, 16);
    ult_change_motion(w, e, ult_hash40("turn"), 0.0F, 1.0F);
    return true;
}

// main of TURN_AUTO: true when it handled the tick (the caller returns)
bool ult_spcmd_turn_auto_main(World *w, Entity *e, bool (*wait_group)(World *, Entity *))
{
    UltExt *x = ult_ext(e);
    if (x->status != ST_TURN_AUTO || !turn_user(w, e)) return false;
    if (e->situation != SM_GROUND) { ult_request_status(e, UST_FALL); return true; }
    if (wait_group(w, e)) return true;
    if (x->motion_ended) ult_request_status(e, UST_WAIT);
    return true;
}

// The statuses whose end hands over to a Wait that turns at once (lifted lua2cpp_demon fn_108a0, the WAIT pre's "previous status" list): the dashes and brakes, the guard and dodge ends,
// the attacks, the catches and throws, the item uses, the get-ups and the damage ends. Ryu's and Ken's own statuses (their specials, from 0x1E0) are taken as in it: sp_ryu_away 829 turns
// out of the Shoryuken's landing (498) with PREV_STATUS_KIND 498.
static bool prev_in_list(s32 s)
{
    static const s32 kList[] = {   // (FIGHTER_STATUS_KIND_ numbers from lua_const)
        471, 39, 41, 43, 53, 50, 42, 47, 68, 55, 62, 57, 59, 120, 121, 122, 71, 101, 3, 87, 89, 88, 31, 33, 32, 480, 97, 30, 29, 141, 149, 154, 150, 152, 143, 144, 148, 24, 25, 103, 104, 5, 137,
        138, 140, 139, 479, 21, 64, 186, 9,
    };
    if (s >= 0x1E0) return true;
    for (size_t i = 0; i < sizeof kList / sizeof kList[0]; i++)
        if (kList[i] == s) return true;
    return false;
}

// WAIT's pre (ult_change_status, ahead of the new status's init): a fighter that was facing away from the single opponent interrupts into TURN_AUTO, the previous status kept
// the float WAIT's lua pre reads is the C++ update's, made before the status changes: refreshed ahead of the pre (the stale value from before a throw made a Ken that had thrown away from Fox turn
// back to it, sp_ken_nrm_grab_b 630); claim ult.ryu.opponent-lr-refresh
void ult_spcmd_wait_refresh(World *w, Entity *e, s32 old)
{
    if (!turn_user(w, e) || e->situation != SM_GROUND || !prev_in_list(old)) return;
    (void)ult_wk_set_float(ult_ext(e), OPP_LR_FLOAT, opponent_side(w, e, UST_WAIT, false));
}

void ult_spcmd_wait_pre(World *w, Entity *e, s32 old)
{
    if (!turn_user(w, e) || e->situation != SM_GROUND || !prev_in_list(old)) return;
    f32 dir = opponent_side(w, e, UST_WAIT, false);
    (void)ult_wk_set_float(ult_ext(e), OPP_LR_FLOAT, dir);
    if (dir == 0.0F || dir == (f32)e->posture.facing) return;
    ult_ext(e)->next_status = ST_TURN_AUTO;
    ult_ext(e)->next_interrupt = 1;
}

// The place (the probe's and the app's `place`: sim_place_fighter, ult_split.c wake) of a fighter standing in Wait. The game places in the fighter's own per-frame line and asks
// for Wait; Wait's main of that frame still runs and turns him when the opponent side it reads is not the mark's facing: the place record shows Wait at frame 0 facing that side,
// and the next record turns him to the opponent by TURN_AUTO. Kazuya's and Terry's main computes the side itself (update_opponent_lr_1on1), from his mark and the opponent
// where the opponent still stands (placed later in the frame); Ryu's and Ken's main reads the float the frame before left (the side from both old places). Read off the FX
// sweep's places (Ryu / Ken ub, ub_air, uthrow; Terry / Kazuya uthrow turn, Terry pummel and Kazuya ub / ub_air keep the mark). Claim ult.playtest.place-turn-user
s32 ult_spcmd_place_facing(World *w, Entity *e, s32 facing)
{
    const char *n = ult_char(w, e)->base.name;
    const bool demon = !strcmp(n, "demon") || !strcmp(n, "dolly");
    if ((!demon && !turn_user(w, e)) || ult_cext(e)->status != UST_WAIT || e->situation != SM_GROUND) return facing;
    f32 side = 0.0F;
    if (demon) side = opponent_side(w, e, UST_WAIT, false);
    else (void)ult_wk_get_float(ult_ext(e), OPP_LR_FLOAT, &side);
    return side > 0.0F ? 1 : side < 0.0F ? -1 : facing;
}

// --- the command natives Kazuya's scripts call (ATTACK_STEP and its followers; FighterControlModuleImpl) ---------------------------------------------------------------------------
// reset_special_command(boma, bool): every special command of the module starts over (the CAT4 flags are gone); delete_command(boma, cat, flag): that flag is used up (the pad's
// delete_command); the step counters (special_command_step, special_command_623_step) read 0 (the sim keeps no partial sequence), the lives are the detector's.
int ult_n_reset_special_command(UltVm *vm)
{
    NEED_ENT(vm);
    UltPad *p = &ult_ext(E(vm))->pad;
    for (int i = 0; i < 6; i++) p->cmd4_life[i] = 0;
    return 0;
}

int ult_n_delete_command(UltVm *vm)
{
    NEED_ENT(vm);
    ult_cmd_clear_flag(W(vm), E(vm), (int)vm->x[1], (u32)vm->x[2]);
    return 0;
}

int ult_n_cmd_step_zero(UltVm *vm)
{
    NEED_ENT(vm);
    vm->x[0] = 0;
    return 0;
}

// Kazuya's forward tilt and forward smash in the first frames of the run brake (param_attack_step dash_to_attack_stand1_frame, 7: the press at brake frame 4 of sp_demon_ftilt /
// sp_demon_fsmash 341; one at frame 44 of sp_demon_tilts 381 is the common ATTACK_S3) start ATTACK_STAND_1 (498, one 18 damage hit) where the common code makes ATTACK_S3 /
// ATTACK_S4_START. Claim ult.demon.run-brake-attack
void ult_spcmd_run_brake_attack(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (strcmp(ult_char(w, e)->base.name, "demon")) return;
    f32 lim = ult_vl(w, e, "param_attack_step", "dash_to_attack_stand1_frame");
    if (lim > 0.0F && (f32)x->status_frame <= lim && (x->next_status == UST_ATTACK_S3 || x->next_status == UST_ATTACK_S4_START)) x->next_status = 498;
}
