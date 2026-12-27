// rf_ultimate.c — the rhythm fight's Ultimate table (rhythmfight_game.h; research/ui/rhythm_fight.md §16).
//
// Ultimate by the canonical (GameCube-shaped) pad, as ult_game.c's controller maps it: A / B, X jumps, L / R shield, Z grabs, the C-stick
// smashes. It has every kind the conductor plays: the spot dodge (ESCAPE), the rolls (ESCAPE_F / _B) and the air dodge (ESCAPE_AIR and the
// directional ESCAPE_AIR_SLIDE: Ultimate's wavedash and waveland exist, with the air dodge's own landing lag). What it doesn't have:
// - no Turbo Mode on a connect (Melee's sim: melee_states.c). The act-out rules (rule.act.*), Turbo-always (World.rules.turbo & 4: the common
//   normals' end lag) and the knockback rule (rule.kb.mul) are the mode's own, read by Ultimate's sim since this table (ult_status.c
//   ult_act_window / ult_act_cancel, ult_damage.c knockback; off by default: the game's own);
// - no engine landing rule: Ultimate's landing lags are fighter_param values (landing_attack_air_frame_*, landing_frame*), so the pack halves
//   those as lab commits (ult_tune.h SM_PK_ULT_FP) instead of rule.landing.lag_mul.
// Positions are Ultimate units (unit_scale 1: Melee-sized); the stage-relative limits scale from the stage's main floor (measured).
#include <string.h>

#include "rhythmfight_game.h"
#include "sm_param.h"
#include "ult_game.h"
#include "ult_sound.h"
#include "ult_status.h"
#include "ult_tune.h"

static s32 st(const Entity *e) { return ult_cext(e)->status; }

static bool u_free(const World *w, const Entity *e)
{
    (void)w;
    if (ult_cext(e)->stopped || e->situation != SM_GROUND) return false;
    switch (st(e)) {
    case UST_WAIT: case UST_WALK: case UST_SQUAT: case UST_SQUAT_WAIT: case UST_SQUAT_RV: return true;
    default: return false;
    }
}

// a lag status inside its act-out window (rule.act.*, Turbo-always: ult_act_window), or a state whose main reads a new input at once (the
// wait / walk / dash / run / turn / squat groups, the jump's and fall's air group)
static bool u_can_act(const World *w, const Entity *e)
{
    if (ult_cext(e)->stopped) return false;
    if (ult_act_window(w, e)) return true;
    switch (st(e)) {
    case UST_WAIT: case UST_WALK: case UST_SQUAT: case UST_SQUAT_WAIT: case UST_SQUAT_RV: case UST_SQUAT_F: case UST_SQUAT_B:
    case UST_TURN: case UST_TURN_DASH: case UST_TURN_RUN: case UST_DASH: case UST_RUN:
    case UST_JUMP: case UST_JUMP_AERIAL: case UST_FLY: case UST_FALL: case UST_FALL_AERIAL: return true;
    default: return false;
    }
}

// (DEAD, then STANDBY off screen, then REBIRTH: the platform's descent and wait)
static bool u_alive(const Entity *e)
{
    const s32 s = st(e);
    return e->kind == SM_KIND_FIGHTER && s >= 0 && s != UST_DEAD && s != UST_STANDBY && s != UST_REBIRTH;
}
static bool u_dead(const Entity *e) { return st(e) == UST_DEAD || st(e) == UST_STANDBY; }
static bool u_tumble(const Entity *e) { return st(e) >= UST_DAMAGE_FLY && st(e) <= UST_DAMAGE_FLY_REFLECT_D; }   // (DAMAGE_FLY, _ROLL, _METEOR, the reflects)
static bool u_rebirth_wait(const Entity *e) { return st(e) == UST_REBIRTH && ult_cext(e)->rb_move_end; }   // (the platform down: a stick drops it)
static bool u_wait(const Entity *e) { return st(e) == UST_WAIT; }
// (an air dodge is either dodge: the one planned)
static s32 u_dodge_seen(const Entity *d, s32 planned)
{
    const s32 s = st(d);
    return (s == UST_ESCAPE_AIR || s == 0x23) && (planned == RFK_SPOT || planned == RFK_ROLL) ? planned : s == UST_ESCAPE ? RFK_SPOT : RFK_ROLL;
}

static bool fp_index(const char *name, u32 *idx)
{
    for (u32 i = 0; i < ult_tune_fp_count(); i++) {
        const char *nm;
        bool whole;
        f32 lo, hi;
        if (ult_tune_fp_info(i, &nm, &whole, &lo, &hi) && !strcmp(nm, name)) return *idx = i, true;
    }
    return false;
}

// The act-out rules, as Melee's (rf_melee.c kActRules: the same frames; Ultimate's status frame doesn't count the hit stop, Melee's does)
static const struct { u32 bit; u32 sym; f32 from; } kActRules[] = {
    { RFR_HITSTUN, SM_P_RULE_ACT_HITSTUN, 12.0F }, { RFR_SHIELD, SM_P_RULE_ACT_SHIELDSTUN, 0.0F }, { RFR_LANDING, SM_P_RULE_ACT_LANDING, 1.0F },
    { RFR_DODGE, SM_P_RULE_ACT_DODGE, 10.0F }, { RFR_GETUP, SM_P_RULE_ACT_GETUP, 0.0F }, { RFR_REBOUND, SM_P_RULE_ACT_REBOUND, 6.0F },
};

// The pack (Melee's groups, Ultimate's fighter_param): SPEED the walk, dash and run speeds x1.3-1.35; JUMPSQUAT the jump squat a frame
// shorter (at least 2); LANDING the landing lags halved (the aerials' landing frames, the plain and light landings, the air dodge's). The act-out
// rules and the knockback rule as Melee's. The air params: a mid-air jump more, air speed and acceleration x RfConfig.air_speed, air friction
// x air_friction. Turbo-always (World.rules.turbo = 4: Ultimate's module has that bit only) with RFR_ENDLAG.
static void u_apply_pack(const RfConfig *cfg, World *w)
{
    if (cfg->pack_turbo && (cfg->rules & RFR_ENDLAG)) w->rules.turbo = 4;
    for (size_t i = 0; i < sizeof kActRules / sizeof kActRules[0]; i++)
        if (cfg->rules & kActRules[i].bit)
            sm_param_commit(&w->params, kActRules[i].sym, SM_PARAM_GAME_ULTIMATE,
                            kActRules[i].bit == RFR_HITSTUN && cfg->hitstun_from > 0 ? (f32)cfg->hitstun_from : kActRules[i].from);
    if (cfg->air & RFA_KB) sm_param_commit(&w->params, SM_P_RULE_KB_MUL, SM_PARAM_GAME_ULTIMATE, cfg->kb);
    static const struct { const char *name; f32 mul, add, min; u32 group, air; } kAttr[] = {
        { "walk_speed_max", 1.35F, 0.0F, 0.0F, RFP_SPEED, 0 }, { "dash_speed", 1.3F, 0.0F, 0.0F, RFP_SPEED, 0 }, { "run_speed_max", 1.35F, 0.0F, 0.0F, RFP_SPEED, 0 },
        { "jump_squat_frame", 1.0F, -1.0F, 2.0F, RFP_JUMPSQUAT, 0 },
        { "landing_attack_air_frame_n", 0.5F, 0.0F, 1.0F, RFP_LANDING, 0 }, { "landing_attack_air_frame_f", 0.5F, 0.0F, 1.0F, RFP_LANDING, 0 },
        { "landing_attack_air_frame_b", 0.5F, 0.0F, 1.0F, RFP_LANDING, 0 }, { "landing_attack_air_frame_hi", 0.5F, 0.0F, 1.0F, RFP_LANDING, 0 },
        { "landing_attack_air_frame_lw", 0.5F, 0.0F, 1.0F, RFP_LANDING, 0 }, { "landing_frame_light", 0.5F, 0.0F, 1.0F, RFP_LANDING, 0 },
        { "landing_frame", 0.5F, 0.0F, 1.0F, RFP_LANDING, 0 }, { "escape_air_landing_frame", 0.5F, 0.0F, 1.0F, RFP_LANDING, 0 },
        { "jump_count_max", 1.0F, 0.0F, 0.0F, 0, RFA_JUMPS }, { "air_accel_x_mul", 0.0F, 0.0F, 0.0F, 0, RFA_SPEED }, { "air_speed_x_stable", 0.0F, 0.0F, 0.0F, 0, RFA_SPEED },
        { "air_brake_x", 0.0F, 0.0F, 0.0F, 0, RFA_FRICTION },
    };
    const u32 groups = cfg->pack_params ? (cfg->pack_groups ? cfg->pack_groups : RFP_ALL) : 0;
    for (s32 pt = 0; pt < 2; pt++) {
        const Entity *e = player_active_c(w, pt);
        u32 kind;
        const char *nm;
        if (!e || !ult_tune_fighter_info(w, e, &kind, &nm)) continue;
        for (size_t i = 0; i < sizeof kAttr / sizeof kAttr[0]; i++) {
            if (!(kAttr[i].group & groups) && !(kAttr[i].air & cfg->air)) continue;
            u32 idx;
            if (!fp_index(kAttr[i].name, &idx) || !ult_tune_fp_has(w, e, idx)) continue;
            const f32 v0 = ult_tune_fp_shipped(w, e, idx);
            f32 v = kAttr[i].air == RFA_JUMPS ? v0 + (f32)cfg->air_jumps
                  : kAttr[i].air == RFA_SPEED ? v0 * cfg->air_speed
                  : kAttr[i].air == RFA_FRICTION ? v0 * cfg->air_friction
                                                 : v0 * kAttr[i].mul + kAttr[i].add;
            if (v < kAttr[i].min) v = kAttr[i].min;
            sm_param_commit(&w->params, ult_tune_fp_key(idx), kind, v);
        }
    }
}

// ULT_EV_SE: args[USE_LABEL] the label's hash40 low word (its CRC-32), args[USE_FLAGS] USE_F_* (a sequence or PLAY_FLY_VOICE: the fighter's
// voice, its random-pick sequences; PLAY_STEP: a footstep). ULT_EV_HIT_SE: the hit's common sound by the hitbox's attribute and level, an id of
// its own (bit 31 set, a label's CRC can't be told from it otherwise: the attribute | the level << 8).
static bool u_sfx(u32 kind, const u32 *args, u32 nargs, u32 *id, u32 *flags)
{
    if (kind == ULT_EV_HIT_SE && nargs >= 2) {
        *id = 0x80000000u | (args[0] & 0xFFu) | (args[1] & 0xFFu) << 8;
        *flags = 0;
        return true;
    }
    if (kind != ULT_EV_SE || nargs < 1) return false;
    *id = args[USE_LABEL];
    const u32 f = nargs > USE_FLAGS ? args[USE_FLAGS] : 0;
    *flags = ((f & (USE_F_SEQUENCE | USE_F_FLY)) ? RF_SFX_F_VOICE : 0) | ((f & USE_F_STEP) ? RF_SFX_F_STEP : 0);
    return true;
}

// Ultimate's rollouts are ~0.1 ms a tick (5-10x Melee's): a plan's search is capped (RfGameOps.job_cap; research/ui/rhythm_fight.md §18)
#define RF_ULT_JOB_CAP 22000

const RfGameOps rf_game_ultimate = {
    .name = "Ultimate", .id = "ultimate", .game = SM_GAME_ULTIMATE, .mgame = MGAME_ULTIMATE, .stage = "fd", .stage_label = "Final Dest.", .f1 = "mario", .f2 = "fox",
    .kinds = RFK_ALL, .air_dodge = true, .unit = 1.0F, .stage_k = 0.0F, .floor_y = 0.0F, .sfx_slot_ms = 0.0F,   // (the adapter's start not measured yet)
    .job_cap = RF_ULT_JOB_CAP,
    .is_free = u_free, .can_act = u_can_act, .is_alive = u_alive, .is_dead = u_dead, .is_tumble = u_tumble, .is_rebirth_wait = u_rebirth_wait,
    .is_wait = u_wait, .dodge_seen = u_dodge_seen, .apply_pack = u_apply_pack, .cancels = ult_act_cancels, .sfx = u_sfx,
};
