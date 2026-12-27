// rf_melee.c — the rhythm fight's Melee table (rhythmfight_game.h): the first game it played; every other table follows this one's shape.
//
// Melee has what the conductor was built on: the act-out rules (rule.act.*, melee_states.c melee_act_window) and Project M's Turbo Mode
// (World.rules.turbo) as mode rules, the attribute keys of lab mode (melee.attr.*), a knockback rule (rule.kb.mul), the air dodge (wavedashes
// and wavelands), and every normal by the GameCube pad the conductor's scripts press. Positions are Melee units on Final Destination (unit 1,
// stage_k 1): the conductor's numbers are its own.
#include <string.h>

#include "melee_game.h"
#include "melee_sound.h"
#include "rhythmfight_game.h"
#include "sm_param.h"

static bool m_free(const World *w, const Entity *e)
{
    (void)w;
    if (e->fighter.hitlag > 0 || e->situation != SM_GROUND) return false;
    switch (e->sm.id) {
    case MS_WAIT: case MS_WALKSLOW: case MS_WALKMIDDLE: case MS_WALKFAST: case MS_SQUAT: case MS_SQUATWAIT: case MS_SQUATRV: return true;
    default: return false;
    }
}

// A free state, a lag status inside its act-out window (rule.act.*), or a move in progress under Turbo-always (World.rules.turbo & 4)
static bool m_can_act(const World *w, const Entity *e)
{
    if (e->fighter.hitlag > 0 || melee_cext(e)->h.in_hitlag) return false;
    if (melee_act_window(w, e)) return true;
    if ((w->rules.turbo & 4) && melee_cext(e)->h.attack_id > MOVE_DEFAULT) return true;
    switch (e->sm.id) {
    case MS_WAIT: case MS_WALKSLOW: case MS_WALKMIDDLE: case MS_WALKFAST: case MS_SQUAT: case MS_SQUATWAIT: case MS_SQUATRV: case MS_TURN: case MS_TURNRUN:
    case MS_DASH: case MS_RUN: case MS_RUNDIRECT: case MS_JUMPF: case MS_JUMPB: case MS_JUMPAERIALF: case MS_JUMPAERIALB: case MS_FALL: case MS_FALLF: case MS_FALLB:
    case MS_FALLAERIAL: case MS_FALLAERIALF: case MS_FALLAERIALB: return true;
    default: return false;
    }
}

static bool m_alive(const Entity *e)
{
    return e->kind == SM_KIND_FIGHTER && e->sm.id > MS_DEADUPFALLHITCAMERAICE && e->sm.id != MS_SLEEP && e->sm.id != MS_REBIRTH && e->sm.id != MS_REBIRTHWAIT;
}
static bool m_dead(const Entity *e) { return e->sm.id <= MS_DEADUPFALLHITCAMERAICE; }
static bool m_tumble(const Entity *e) { return e->sm.id >= MS_DAMAGEFLYHI && e->sm.id <= MS_DAMAGEFLYROLL; }   // (DamageFly: knockback past its threshold)
static bool m_rebirth_wait(const Entity *e) { return e->sm.id == MS_REBIRTHWAIT; }
static bool m_wait(const Entity *e) { return e->sm.id == MS_WAIT; }
// (an air dodge is either dodge: the one planned)
static s32 m_dodge_seen(const Entity *d, s32 planned)
{
    return d->sm.id == MS_ESCAPEAIR && (planned == RFK_SPOT || planned == RFK_ROLL) ? planned : d->sm.id == MS_ESCAPEN ? RFK_SPOT : RFK_ROLL;
}

static u32 attr_off(const char *name)
{
    for (u32 i = 0; i < melee_attr_tunable_count(); i++) {
        const char *nm;
        u32 off;
        bool cnt;
        if (melee_attr_tunable(i, &nm, &off, &cnt) && !strcmp(nm, name)) return off;
    }
    return 0xFFFFFFFFu;
}

// the mode's act-out rules (rule.act.*): the frame of each lag status from which a new input leaves it (RfConfig.rules picks which are on)
static const struct { u32 bit; u32 sym; f32 from; } kActRules[] = {
    { RFR_HITSTUN, SM_P_RULE_ACT_HITSTUN, 12.0F },     // (hitlag included: the victim still shows the hit and a few frames of its flinch)
    { RFR_SHIELD, SM_P_RULE_ACT_SHIELDSTUN, 0.0F },    // (shield stun, shield release, the shield held: any action at once)
    { RFR_LANDING, SM_P_RULE_ACT_LANDING, 1.0F },
    { RFR_DODGE, SM_P_RULE_ACT_DODGE, 10.0F },         // (past the dodge's start: it still reads as a dodge)
    { RFR_GETUP, SM_P_RULE_ACT_GETUP, 0.0F },
    { RFR_REBOUND, SM_P_RULE_ACT_REBOUND, 6.0F },      // (a clank's rebound shows its recoil first)
};

// The mode's parameter pack, as lab-mode commits on the live World (this match only): each fighter's dash, run and walk speeds up by a third,
// its jump squat a tick shorter (at least 2), its landing lags halved (the attribute and the engine's landing rule); the act-out rules; Turbo Mode.
static void m_apply_pack(const RfConfig *cfg, World *w)
{
    if (cfg->pack_turbo) w->rules.turbo = (u8)(1 | 2 | ((cfg->rules & RFR_ENDLAG) ? 4 : 0));
    for (size_t i = 0; i < sizeof kActRules / sizeof kActRules[0]; i++)
        if (cfg->rules & kActRules[i].bit)
            sm_param_commit(&w->params, kActRules[i].sym, SM_PARAM_GAME_MELEE,
                            kActRules[i].bit == RFR_HITSTUN && cfg->hitstun_from > 0 ? (f32)cfg->hitstun_from : kActRules[i].from);
    if (cfg->air & RFA_KB) sm_param_commit(&w->params, SM_P_RULE_KB_MUL, SM_PARAM_GAME_MELEE, cfg->kb);
    if (cfg->air & (RFA_JUMPS | RFA_SPEED | RFA_FRICTION))   // the air params: lab commits of each fighter's own attributes, scaled
        for (s32 pt = 0; pt < 2; pt++) {
            const Entity *e = player_active_c(w, pt);
            u32 kind;
            const char *nm;
            if (!e || !melee_fighter_info(w, e, &kind, &nm)) continue;
            const u8 *blk = melee_attr_shipped(w, e);
            static const struct { const char *name; u32 bit; bool count; } kAir[] = {
                { "max_jumps", RFA_JUMPS, true }, { "air_drift_max", RFA_SPEED, false }, { "air_drift_stick_mul", RFA_SPEED, false },
                { "aerial_drift_base", RFA_SPEED, false }, { "aerial_friction", RFA_FRICTION, false },
            };
            for (size_t i = 0; i < sizeof kAir / sizeof kAir[0]; i++) {
                if (!(cfg->air & kAir[i].bit)) continue;
                const u32 off = attr_off(kAir[i].name);
                if (off == 0xFFFFFFFFu) continue;
                const f32 v0 = melee_attr_read(blk, off, kAir[i].count);
                const f32 v = kAir[i].bit == RFA_JUMPS ? v0 + (f32)cfg->air_jumps : v0 * (kAir[i].bit == RFA_SPEED ? cfg->air_speed : cfg->air_friction);
                sm_param_commit(&w->params, SM_PK(SM_PK_MELEE_ATTR, off), kind, v);
            }
        }
    if (!cfg->pack_params) return;
    static const struct { const char *name; f32 mul, add, min; u32 group; } kAttr[] = {
        { "dash_initial_velocity", 1.3F, 0.0F, 0.0F, RFP_SPEED }, { "dash_max_velocity", 1.35F, 0.0F, 0.0F, RFP_SPEED },
        { "ground_max_horizontal_velocity", 1.35F, 0.0F, 0.0F, RFP_SPEED }, { "walk_max_vel", 1.35F, 0.0F, 0.0F, RFP_SPEED },
        { "walk_accel_base", 1.35F, 0.0F, 0.0F, RFP_SPEED }, { "jump_startup_time", 1.0F, -1.0F, 2.0F, RFP_JUMPSQUAT },
        { "normal_landing_lag", 0.5F, 0.0F, 1.0F, RFP_LANDING }, { "landingairn_lag", 0.5F, 0.0F, 1.0F, RFP_LANDING }, { "landingairf_lag", 0.5F, 0.0F, 1.0F, RFP_LANDING },
        { "landingairb_lag", 0.5F, 0.0F, 1.0F, RFP_LANDING }, { "landingairhi_lag", 0.5F, 0.0F, 1.0F, RFP_LANDING }, { "landingairlw_lag", 0.5F, 0.0F, 1.0F, RFP_LANDING },
    };
    const u32 groups = cfg->pack_groups ? cfg->pack_groups : RFP_ALL;
    for (s32 pt = 0; pt < 2; pt++) {
        const Entity *e = player_active_c(w, pt);
        u32 kind;
        const char *nm;
        if (!e || !melee_fighter_info(w, e, &kind, &nm)) continue;
        const u8 *blk = melee_attr_shipped(w, e);
        for (size_t i = 0; i < sizeof kAttr / sizeof kAttr[0]; i++) {
            if (!(kAttr[i].group & groups)) continue;
            const u32 off = attr_off(kAttr[i].name);
            if (off == 0xFFFFFFFFu) continue;
            f32 v = melee_attr_read(blk, off, false) * kAttr[i].mul + kAttr[i].add;
            if (v < kAttr[i].min) v = kAttr[i].min;
            sm_param_commit(&w->params, SM_PK(SM_PK_MELEE_ATTR, off), kind, v);
        }
    }
    if (groups & RFP_LANDING) sm_param_commit(&w->params, SM_P_RULE_LANDING_LAG_MUL, SM_PARAM_OWNER_ALL, 0.5F);
}

// MELEE_EV_SFX: args[MSFX_ID] the sound, args[MSFX_FLAGS] its flags (MSFX_F_VOICE, MSFX_F_STEP: the conductor's RF_SFX_F_* values)
_Static_assert(MSFX_F_VOICE == RF_SFX_F_VOICE && MSFX_F_STEP == RF_SFX_F_STEP, "the conductor's sound flags are Melee's");
static bool m_sfx(u32 kind, const u32 *args, u32 nargs, u32 *id, u32 *flags)
{
    if (kind != MELEE_EV_SFX || nargs < 1) return false;
    *id = args[MSFX_ID];
    *flags = nargs > MSFX_FLAGS ? args[MSFX_FLAGS] & (RF_SFX_F_VOICE | RF_SFX_F_STEP) : 0;
    return true;
}

const RfGameOps rf_game_melee = {
    .name = "Melee", .id = "melee", .game = SM_GAME_MELEE, .mgame = MGAME_MELEE, .stage = "fd", .stage_label = "Final Destination", .f1 = "fox", .f2 = "marth",
    .kinds = RFK_ALL, .air_dodge = true, .unit = 1.0F, .stage_k = 1.0F, .floor_y = 0.0F, .sfx_slot_ms = 5.0F,
    .is_free = m_free, .can_act = m_can_act, .is_alive = m_alive, .is_dead = m_dead, .is_tumble = m_tumble, .is_rebirth_wait = m_rebirth_wait,
    .is_wait = m_wait, .dodge_seen = m_dodge_seen, .apply_pack = m_apply_pack, .cancels = melee_turbo_cancels, .sfx = m_sfx,
};
