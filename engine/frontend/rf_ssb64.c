// rf_ssb64.c — the rhythm fight's SSB64 table (rhythmfight_game.h; research/ui/rhythm_fight.md §16).
//
// SSB64 by the canonical (GameCube-shaped) pad, as ssb64_game.c input_from_pad maps it on the GameCube layout, the default of a slot with no
// options: X jumps (C-up), L shields (the N64 Z), the C-stick smashes on the ground and picks the aerial in the air (cstick_smash), A and the
// stick as on the N64 pad. So the conductor's scripts press SSB64's normals unchanged. What SSB64 doesn't have:
// - no spot dodge (the shield and a stick to the side rolls; down does nothing): RFK_SPOT is left out of the kinds;
// - no air dodge: no wavedash, no waveland (L in the air is the Z-cancel's press; the conductor's waveland press is then a Z-cancel and a fast
//   fall's stick, which gets a fighter down sooner too);
// - no Turbo Mode on a connect (Melee's sim: melee_states.c). The act-out rules (rule.act.*), Turbo-always (World.rules.turbo & 4: the common
//   normals' end lag) and the knockback rule (rule.kb.mul) are the mode's own, read by SSB64's sim since this table (ssb64_states.c
//   ssb64_act_cancel, ssb64_hit.c ssb64_knockback; off by default: the game's own); the pack is attribute commits (ssb64_tune.h) and
//   rule.landing.lag_mul, which SSB64's aerial landings read (ssb64_attack.c).
// Positions are SSB64 units (unit_scale 1/30 to canonical); the stage-relative limits scale from the stage's main floor (Dream Land by default).
#include <string.h>

#include "rhythmfight_game.h"
#include "sm_param.h"
#include "ssb64_game.h"
#include "ssb64_sound.h"
#include "ssb64_tune.h"

static bool s_free(const World *w, const Entity *e)
{
    (void)w;
    if (e->fighter.hitlag > 0 || e->situation != SM_GROUND) return false;
    switch (e->sm.id) {
    case SSB64_ST_WAIT: case SSB64_ST_WALKSLOW: case SSB64_ST_WALKMIDDLE: case SSB64_ST_WALKFAST: case SSB64_ST_SQUAT: case SSB64_ST_SQUATWAIT: case SSB64_ST_SQUATRV:
        return true;
    default: return false;
    }
}

// a lag status inside its act-out window (rule.act.*: ssb64_act_window), or a state whose interrupt reads a new input at once (ssb64_states.c:
// the wait / walk / dash / run / turn / squat / air interrupts)
static bool s_can_act(const World *w, const Entity *e)
{
    if (e->fighter.hitlag > 0) return false;
    if (ssb64_act_window(w, e)) return true;
    switch (e->sm.id) {
    case SSB64_ST_WAIT: case SSB64_ST_WALKSLOW: case SSB64_ST_WALKMIDDLE: case SSB64_ST_WALKFAST: case SSB64_ST_SQUAT: case SSB64_ST_SQUATWAIT: case SSB64_ST_SQUATRV:
    case SSB64_ST_TURN: case SSB64_ST_TURNRUN: case SSB64_ST_DASH: case SSB64_ST_RUN: case SSB64_ST_JUMPF: case SSB64_ST_JUMPB: case SSB64_ST_JUMPAERIALF:
    case SSB64_ST_JUMPAERIALB: case SSB64_ST_FALL: case SSB64_ST_FALLAERIAL: return true;
    default: return false;
    }
}

// (4: Sleep, 5: Entry, 6: the entry's hidden wait; 7..9: the revival platform's descent, landing and wait)
static bool s_alive(const Entity *e)
{
    return e->kind == SM_KIND_FIGHTER && e->sm.id > SSB64_ST_DEADUPFALL && (e->sm.id < 4 || e->sm.id > SSB64_ST_REBIRTHWAIT);
}
static bool s_dead(const Entity *e) { return e->sm.id <= SSB64_ST_DEADUPFALL; }
static bool s_tumble(const Entity *e) { return e->sm.id >= SSB64_ST_DAMAGEFLYHI && e->sm.id <= SSB64_ST_DAMAGEFLYROLL; }
static bool s_rebirth_wait(const Entity *e) { return e->sm.id == SSB64_ST_REBIRTHWAIT; }
static bool s_wait(const Entity *e) { return e->sm.id == SSB64_ST_WAIT; }
static s32 s_dodge_seen(const Entity *d, s32 planned)
{
    (void)d, (void)planned;
    return RFK_ROLL;   // (EscapeF / EscapeB: SSB64's only dodges)
}

static bool attr_find(const char *name, u32 *off, u8 *kind)
{
    for (u32 i = 0; i < ssb64_attr_tunable_count(); i++) {
        const char *nm;
        bool spawn;
        if (ssb64_attr_tunable(i, &nm, off, kind, &spawn) && !strcmp(nm, name)) return true;
    }
    return false;
}

// The act-out rules, as Melee's (rf_melee.c kActRules: the same frames)
static const struct { u32 bit; u32 sym; f32 from; } kActRules[] = {
    { RFR_HITSTUN, SM_P_RULE_ACT_HITSTUN, 12.0F }, { RFR_SHIELD, SM_P_RULE_ACT_SHIELDSTUN, 0.0F }, { RFR_LANDING, SM_P_RULE_ACT_LANDING, 1.0F },
    { RFR_DODGE, SM_P_RULE_ACT_DODGE, 10.0F }, { RFR_GETUP, SM_P_RULE_ACT_GETUP, 0.0F }, { RFR_REBOUND, SM_P_RULE_ACT_REBOUND, 6.0F },
};

// The pack (Melee's groups, SSB64's attributes): SPEED the walk, dash and run speeds x1.3-1.35; JUMPSQUAT the knee bend a frame shorter (at
// least 2); LANDING rule.landing.lag_mul 0.5 (SSB64's aerial landings; its plain landing has no per-fighter lag). The act-out rules and the
// knockback rule as Melee's. The air params: a mid-air jump more, air speed and acceleration x RfConfig.air_speed, air friction x air_friction.
// Turbo-always (World.rules.turbo = 4: SSB64's module has that bit only) with RFR_ENDLAG.
static void s_apply_pack(const RfConfig *cfg, World *w)
{
    if (cfg->pack_turbo && (cfg->rules & RFR_ENDLAG)) w->rules.turbo = 4;
    for (size_t i = 0; i < sizeof kActRules / sizeof kActRules[0]; i++)
        if (cfg->rules & kActRules[i].bit)
            sm_param_commit(&w->params, kActRules[i].sym, SM_PARAM_GAME_SSB64,
                            kActRules[i].bit == RFR_HITSTUN && cfg->hitstun_from > 0 ? (f32)cfg->hitstun_from : kActRules[i].from);
    if (cfg->air & RFA_KB) sm_param_commit(&w->params, SM_P_RULE_KB_MUL, SM_PARAM_GAME_SSB64, cfg->kb);
    static const struct { const char *name; f32 mul, add, min; u32 group, air; } kAttr[] = {
        { "walk_speed_mul", 1.35F, 0.0F, 0.0F, RFP_SPEED, 0 }, { "dash_speed", 1.3F, 0.0F, 0.0F, RFP_SPEED, 0 }, { "run_speed", 1.35F, 0.0F, 0.0F, RFP_SPEED, 0 },
        { "kneebend_anim_length", 1.0F, -1.0F, 2.0F, RFP_JUMPSQUAT, 0 },
        { "jumps_max", 1.0F, 0.0F, 0.0F, 0, RFA_JUMPS }, { "air_accel", 0.0F, 0.0F, 0.0F, 0, RFA_SPEED }, { "air_speed_max_x", 0.0F, 0.0F, 0.0F, 0, RFA_SPEED },
        { "air_friction", 0.0F, 0.0F, 0.0F, 0, RFA_FRICTION },
    };
    const u32 groups = cfg->pack_params ? (cfg->pack_groups ? cfg->pack_groups : RFP_ALL) : 0;
    for (s32 pt = 0; pt < 2; pt++) {
        const Entity *e = player_active_c(w, pt);
        u32 kind;
        const char *nm;
        if (!e || !ssb64_fighter_info(w, e, &kind, &nm)) continue;
        const u8 *blk = ssb64_attr_shipped(w, e);
        for (size_t i = 0; i < sizeof kAttr / sizeof kAttr[0]; i++) {
            if (!(kAttr[i].group & groups) && !(kAttr[i].air & cfg->air)) continue;
            u32 off;
            u8 ak;
            if (!attr_find(kAttr[i].name, &off, &ak)) continue;
            const f32 v0 = ssb64_attr_read(blk, off, ak);
            f32 v = kAttr[i].air == RFA_JUMPS ? v0 + (f32)cfg->air_jumps
                  : kAttr[i].air == RFA_SPEED ? v0 * cfg->air_speed
                  : kAttr[i].air == RFA_FRICTION ? v0 * cfg->air_friction
                                                 : v0 * kAttr[i].mul + kAttr[i].add;
            if (v < kAttr[i].min) v = kAttr[i].min;
            sm_param_commit(&w->params, SM_PK(SM_PK_SSB64_ATTR, off), kind, v);
        }
    }
    if (groups & RFP_LANDING) sm_param_commit(&w->params, SM_P_RULE_LANDING_LAG_MUL, SM_PARAM_OWNER_ALL, 0.5F);
}

// SSB64_EV_SFX: args[SSB64_SFX_ID] the FGM script, args[SSB64_SFX_FLAGS] its flags (SSB64_SFX_F_VOICE: a voice clip; SSB64 has no footstep flag)
static bool s_sfx(u32 kind, const u32 *args, u32 nargs, u32 *id, u32 *flags)
{
    if (kind != SSB64_EV_SFX || nargs < 1) return false;
    *id = args[SSB64_SFX_ID];
    *flags = nargs > SSB64_SFX_FLAGS && (args[SSB64_SFX_FLAGS] & SSB64_SFX_F_VOICE) ? RF_SFX_F_VOICE : 0;
    return true;
}

const RfGameOps rf_game_ssb64 = {
    .name = "SSB64", .id = "ssb64", .game = SM_GAME_SSB64, .mgame = MGAME_SSB64, .stage = "dreamland", .stage_label = "Dream Land", .f1 = "mario", .f2 = "fox",
    .kinds = RFK_ALL & ~(1u << RFK_SPOT), .air_dodge = false, .unit = 1.0F / 30.0F, .stage_k = 0.0F, .floor_y = 0.0F, .sfx_slot_ms = 0.0F,   // (the adapter's start not measured yet)
   
    .is_free = s_free, .can_act = s_can_act, .is_alive = s_alive, .is_dead = s_dead, .is_tumble = s_tumble, .is_rebirth_wait = s_rebirth_wait,
    .is_wait = s_wait, .dodge_seen = s_dodge_seen, .apply_pack = s_apply_pack, .cancels = ssb64_act_cancels, .sfx = s_sfx,
};
