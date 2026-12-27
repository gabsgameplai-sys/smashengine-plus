// rf_sm4sh.c — the rhythm fight's Smash 4 table (rhythmfight_game.h; research/ui/rhythm_fight.md §16).
//
// Smash 4 by the canonical (GameCube-shaped) pad, as sm4sh_game.c's controller maps it (X jumps, L/R shield, Z grabs, the C-stick smashes on
// the ground and picks the aerial in the air, A, B and the stick as the game's own), so the conductor's scripts press Smash 4's normals
// unchanged. What Smash 4 has and doesn't:
// - a spot dodge (Escape), rolls (EscapeF / EscapeB) and an air dodge (EscapeAir): every contact kind;
// - its air dodge doesn't slide: the conductor's wavedash (a jump, L with the stick down and along) is a short hop's air dodge and its landing,
//   and its waveland (L and the stick down) an air dodge with a fast fall, no quicker to the floor than none. The table still says air_dodge:
//   an airborne defender's dodge is a real air dodge, and over four pairs it landed more targets than air_dodge false (the wavedash a 6-tick dash,
//   no air dodges: 220 against 212 of 252, research/ui/rhythm_fight.md §16.5);
// - no Turbo Mode on a connect. The act-out rules (rule.act.*), Turbo-always (World.rules.turbo & 4: the common normals' end lag) and the
//   knockback rule (rule.kb.mul) are the mode's own, read by Smash 4's sim since this table (sm4sh_status.c sm4sh_act_window /
//   sm4sh_act_cancel, sm4sh_damage.c knockback; off by default: the game's own). The pack is lab commits of fighter_param.bin fields
//   (SM_PK_SM4SH_FP, sm4sh_tune.c): the landing lags are the fighter's own fields (Smash 4 doesn't read rule.landing.lag_mul).
// Positions are Smash 4 units (unit 1); the stage-relative limits scale from the stage's main floor (Final Destination by default).
#include "rhythmfight_game.h"
#include "sm4sh_fighters.h"
#include "sm4sh_game.h"
#include "sm4sh_sound.h"
#include "sm4sh_status.h"
#include "sm4sh_tune.h"
#include "sm_param.h"

static s32 st(const Entity *e) { return sm4sh_cext(e)->status; }
static bool stopped(const Entity *e)
{
    const Sm4shExt *x = sm4sh_cext(e);
    return x->stopped || x->stop_victim > 0 || x->stop_attack > 0;
}

static bool s_free(const World *w, const Entity *e)
{
    (void)w;
    if (stopped(e) || e->situation != SM_GROUND) return false;
    switch (st(e)) {
    case S4ST_WAIT: case S4ST_WALK: case S4ST_SQUAT: case S4ST_SQUAT_WAIT: case S4ST_SQUAT_RV: return true;
    default: return false;
    }
}

// a lag status inside its act-out window or a common normal under Turbo-always (sm4sh_act_window), or a state whose main reads a new input at
// once (sm4sh_status.c: Wait, the walk, the dash and run, the turns, the squat, the jumps and falls: script_39 / 49's groups)
static bool s_can_act(const World *w, const Entity *e)
{
    if (stopped(e)) return false;
    if (sm4sh_act_window(w, e)) return true;
    switch (st(e)) {
    case S4ST_WAIT: case S4ST_WALK: case S4ST_WALK_BRAKE: case S4ST_DASH: case S4ST_RUN: case S4ST_RUN_BRAKE: case S4ST_TURN: case S4ST_TURN_DASH:
    case S4ST_TURN_RUN: case S4ST_SQUAT: case S4ST_SQUAT_WAIT: case S4ST_SQUAT_RV: case S4ST_JUMP: case S4ST_JUMP_AERIAL: case S4ST_FALL:
    case S4ST_FALL_AERIAL: return true;
    default: return false;
    }
}

// (Dead, Standby and the revival platform's Rebirth are out of play; so are the match's Entry and the slot before it)
static bool s_alive(const Entity *e)
{
    if (e->kind != SM_KIND_FIGHTER || e->game != SM_GAME_SM4SH) return false;
    const s32 s = st(e);
    return s >= 0 && s != S4ST_DEAD && s != S4ST_STANDBY && s != S4ST_REBIRTH && s != S4ST_ENTRY && s != S4ST_CREATED;
}
static bool s_dead(const Entity *e) { return st(e) == S4ST_DEAD; }
static bool s_tumble(const Entity *e) { return st(e) >= S4ST_DAMAGE_FLY && st(e) <= S4ST_DAMAGE_FLY_REFLECT_D; }   // (DamageFly from 80 knockback, its roll, its bounces)
// (Rebirth's platform once it is down: sm4sh_rebirth.c, flag 0x2100000D; a stick down drops it)
static bool s_rebirth_wait(const Entity *e) { return st(e) == S4ST_REBIRTH && sm4sh_rebirth_on_platform(e); }
static bool s_wait(const Entity *e) { return st(e) == S4ST_WAIT; }
static s32 s_dodge_seen(const Entity *d, s32 planned)
{
    return st(d) == S4ST_ESCAPE_AIR && (planned == RFK_SPOT || planned == RFK_ROLL) ? planned : st(d) == S4ST_ESCAPE ? RFK_SPOT : RFK_ROLL;
}

// The act-out rules, as Melee's (rf_melee.c kActRules: the same frames)
static const struct { u32 bit; u32 sym; f32 from; } kActRules[] = {
    { RFR_HITSTUN, SM_P_RULE_ACT_HITSTUN, 12.0F }, { RFR_SHIELD, SM_P_RULE_ACT_SHIELDSTUN, 0.0F }, { RFR_LANDING, SM_P_RULE_ACT_LANDING, 1.0F },
    { RFR_DODGE, SM_P_RULE_ACT_DODGE, 10.0F }, { RFR_GETUP, SM_P_RULE_ACT_GETUP, 0.0F }, { RFR_REBOUND, SM_P_RULE_ACT_REBOUND, 6.0F },
};

// The pack (Melee's groups, Smash 4's fighter_param fields): SPEED the walk, dash and run speeds x1.3-1.35; JUMPSQUAT the jump squat a frame
// shorter (at least 2); LANDING the light and heavy landings' and the five aerials' landing lags halved. The act-out rules and the knockback rule
// as Melee's. The air params: air speed and acceleration x RfConfig.air_speed, air friction x air_friction. Not the air jumps: Smash 4 reads the
// jump count once, as the fighter spawns (sm4sh_game.c; sm4sh_tune.c), so a commit at the first decision tick wouldn't reach it.
// Turbo-always (World.rules.turbo = 4: Smash 4's module has that bit only) with RFR_ENDLAG.
static void s_apply_pack(const RfConfig *cfg, World *w)
{
    if (cfg->pack_turbo && (cfg->rules & RFR_ENDLAG)) w->rules.turbo = 4;
    for (size_t i = 0; i < sizeof kActRules / sizeof kActRules[0]; i++)
        if (cfg->rules & kActRules[i].bit)
            sm_param_commit(&w->params, kActRules[i].sym, SM_PARAM_GAME_SM4SH,
                            kActRules[i].bit == RFR_HITSTUN && cfg->hitstun_from > 0 ? (f32)cfg->hitstun_from : kActRules[i].from);
    if (cfg->air & RFA_KB) sm_param_commit(&w->params, SM_P_RULE_KB_MUL, SM_PARAM_GAME_SM4SH, cfg->kb);
    static const struct { u32 field; f32 mul, add, min; u32 group, air; } kFp[] = {
        { SM4SH_FP_WALK_MAX, 1.35F, 0.0F, 0.0F, RFP_SPEED, 0 }, { SM4SH_FP_DASH_INITIAL, 1.3F, 0.0F, 0.0F, RFP_SPEED, 0 },
        { SM4SH_FP_RUN_MAX, 1.35F, 0.0F, 0.0F, RFP_SPEED, 0 }, { SM4SH_FP_JUMPSQUAT, 1.0F, -1.0F, 2.0F, RFP_JUMPSQUAT, 0 },
        { SM4SH_FP_LANDING_LIGHT, 0.5F, 0.0F, 1.0F, RFP_LANDING, 0 }, { SM4SH_FP_LANDING_HEAVY, 0.5F, 0.0F, 0.0F, RFP_LANDING, 0 },
        { SM4SH_FP_LANDING_NAIR, 0.5F, 0.0F, 1.0F, RFP_LANDING, 0 }, { SM4SH_FP_LANDING_FAIR, 0.5F, 0.0F, 1.0F, RFP_LANDING, 0 },
        { SM4SH_FP_LANDING_BAIR, 0.5F, 0.0F, 1.0F, RFP_LANDING, 0 }, { SM4SH_FP_LANDING_UAIR, 0.5F, 0.0F, 1.0F, RFP_LANDING, 0 },
        { SM4SH_FP_LANDING_DAIR, 0.5F, 0.0F, 1.0F, RFP_LANDING, 0 },
        { SM4SH_FP_AIR_SPEED, 0.0F, 0.0F, 0.0F, 0, RFA_SPEED }, { SM4SH_FP_AIR_ACCEL_MUL, 0.0F, 0.0F, 0.0F, 0, RFA_SPEED },
        { SM4SH_FP_AIR_ACCEL_ADD, 0.0F, 0.0F, 0.0F, 0, RFA_SPEED }, { SM4SH_FP_AIR_FRICTION, 0.0F, 0.0F, 0.0F, 0, RFA_FRICTION },
    };
    const u32 groups = cfg->pack_params ? (cfg->pack_groups ? cfg->pack_groups : RFP_ALL) : 0;
    for (s32 pt = 0; pt < 2; pt++) {
        const Entity *e = player_active_c(w, pt);
        u32 owner;
        const char *nm;
        if (!e || !sm4sh_fighter_info(w, e, &owner, &nm)) continue;
        for (size_t i = 0; i < sizeof kFp / sizeof kFp[0]; i++) {
            if (!(kFp[i].group & groups) && !(kFp[i].air & cfg->air)) continue;
            const f32 v0 = sm4sh_fp_plain(w, e, kFp[i].field);   // (the loaded value: nothing committed yet this match)
            f32 v = kFp[i].air == RFA_SPEED ? v0 * cfg->air_speed : kFp[i].air == RFA_FRICTION ? v0 * cfg->air_friction : v0 * kFp[i].mul + kFp[i].add;
            if (v < kFp[i].min) v = kFp[i].min;
            sm_param_commit(&w->params, SM_PK(SM_PK_SM4SH_FP, kFp[i].field), owner, v);
        }
    }
}

// S4_EV_SE: args[0] the sound id, args[1] its S4SE_F_* flags (S4SE_F_STEP: a footstep). The hit's sound S4_EV_HIT_SE (args[0] the box's sound
// type, args[1] its level: played by the fighter hit) and the game code's common sounds S4_EV_COMMON_SE (the clank, the KO's voice) get ids of
// their own above the sound ids' range. Smash 4's events don't say which sound is a voice (that's the bank's, sm4sh_audio.c snd_vc_*): only the
// KO's voice is flagged one. Not a sound start: the stops and the inhibits.
static bool s_sfx(u32 kind, const u32 *args, u32 nargs, u32 *id, u32 *flags)
{
    if (nargs < 1) return false;
    switch (kind) {
    case S4_EV_SE:
        *id = args[0];
        *flags = nargs > 1 && (args[1] & S4SE_F_STEP) ? RF_SFX_F_STEP : 0;
        return true;
    case S4_EV_HIT_SE:
        *id = 0xF0000000u | (args[0] & 0xFFFu) << 12 | (nargs > 1 ? args[1] & 0xFFFu : 0u);
        *flags = 0;
        return true;
    case S4_EV_COMMON_SE:
        *id = 0xE0000000u | (args[0] & 0xFFFFu);
        *flags = args[0] == S4_COMMON_KO_VOICE ? RF_SFX_F_VOICE : 0;
        return true;
    default: return false;
    }
}

const RfGameOps rf_game_sm4sh = {
    .name = "Smash 4", .id = "sm4sh", .game = SM_GAME_SM4SH, .mgame = MGAME_SM4SH, .stage = "fd", .stage_label = "Final Destination", .f1 = "mario", .f2 = "fox",
    .kinds = RFK_ALL, .air_dodge = true, .unit = 1.0F, .stage_k = 0.0F, .floor_y = 0.0F, .sfx_slot_ms = 0.0F,   // (the adapter's start not measured yet)
    .is_free = s_free, .can_act = s_can_act, .is_alive = s_alive, .is_dead = s_dead, .is_tumble = s_tumble, .is_rebirth_wait = s_rebirth_wait,
    .is_wait = s_wait, .dodge_seen = s_dodge_seen, .apply_pack = s_apply_pack, .cancels = sm4sh_act_cancels, .sfx = s_sfx,
};
