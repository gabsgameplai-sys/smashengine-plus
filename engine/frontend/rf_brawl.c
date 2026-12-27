// rf_brawl.c — the rhythm fight's Brawl table (rhythmfight_game.h; research/ui/rhythm_fight.md §16).
//
// Brawl by the canonical (GameCube) pad, as brawl_game.c's pad input maps it: A attack, B special, X / Y jump, L / R shield, Z grab (attack +
// shield), the C-stick smashes. So the conductor's scripts press Brawl's normals unchanged. Brawl has the spot dodge and the rolls; its air dodge
// stops the fighter where it is (no momentum: no wavedash, no waveland), so the table says no air dodge (the conductor's wavedash becomes a short
// dash, an airborne defender doesn't dodge). Brawl has no Turbo Mode. The act-out rules (rule.act.*), Turbo-always (World.rules.turbo & 4: the
// common normals' end lag) and the knockback rule (rule.kb.mul) are the mode's own, read by Brawl's sim since this table (brawl_psa.c
// brawl_act_window, brawl_damage.c brawl_knockback_weight; off by default: the game's own). The pack is attribute commits of each fighter's IC-Basic
// attributes (brawl_tune.c, SM_PK_BRAWL_IC_F / _I) and rule.landing.lag_mul. Positions are Brawl units (unit_scale 1, Melee's size); the
// stage-relative limits scale from the stage's main floor (Final Destination by default).
#include <string.h>

#include "brawl_cliff.h"
#include "brawl_damage.h"
#include "brawl_game.h"
#include "brawl_sound.h"
#include "rhythmfight_game.h"
#include "sm_param.h"

static s32 st(const Entity *e) { return brawl_cext(e)->status; }

static bool b_free(const World *w, const Entity *e)
{
    (void)w;
    if (e->fighter.hitlag > 0 || e->situation != SM_GROUND) return false;
    switch (st(e)) {
    case BST_WAIT: case BST_WALK: case BST_SQUAT: case BST_SQUAT_WAIT: case BST_SQUAT_RV: return true;
    default: return false;
    }
}

// a lag status inside its act-out window (rule.act.*, Turbo-always: brawl_act_window), a move past its interrupt frame (the action script's Allow
// Interrupt), or a state whose transition groups read a new input at once (the wait / walk / dash / run / turn / squat / jump / fall statuses)
static bool b_can_act(const World *w, const Entity *e)
{
    if (e->fighter.hitlag > 0) return false;
    if (brawl_act_window(w, e) || brawl_cext(e)->iasa) return true;
    switch (st(e)) {
    case BST_WAIT: case BST_WALK: case BST_WALK_BRAKE: case BST_DASH: case BST_RUN: case BST_TURN: case BST_TURN_DASH: case BST_TURN_RUN: case BST_JUMP:
    case BST_JUMP_AERIAL: case 0x0D: case BST_FALL: case BST_FALL_AERIAL: case BST_SQUAT: case BST_SQUAT_WAIT: case BST_SQUAT_F: case BST_SQUAT_B: case BST_SQUAT_RV:
        return true;   // (0x0D: Jump_Aerial_Multi)
    default: return false;
    }
}

// (Dead, Standby: the KO's wait; Rebirth: the revival platform's descent and wait; Entry: the match's start)
static bool b_alive(const Entity *e)
{
    if (e->kind != SM_KIND_FIGHTER) return false;
    const s32 s = st(e);
    return s != BST_DEAD && s != BST_STANDBY && s != BST_REBIRTH && s != BST_ENTRY;
}
static bool b_dead(const Entity *e) { return st(e) == BST_DEAD || st(e) == BST_STANDBY; }
static bool b_tumble(const Entity *e) { return st(e) == BST_DAMAGE_FLY || st(e) == BST_DAMAGE_FLY_ROLL; }   // (Damage_Fly: knockback past the launch threshold)
// on the platform, arrived (RA-Bit 16: ftStatusUniqProcessRebirth's descent is over and the action script's stick terms are on)
static bool b_rebirth_wait(const Entity *e) { return st(e) == BST_REBIRTH && ((brawl_cext(e)->ra_bit[0] >> 16) & 1); }
static bool b_wait(const Entity *e) { return st(e) == BST_WAIT; }
// (Escape: the spot dodge; Escape_F / _B: the rolls; an air dodge is either: the one planned)
static s32 b_dodge_seen(const Entity *d, s32 planned)
{
    const s32 s = st(d);
    return s == BST_ESCAPE_AIR && (planned == RFK_SPOT || planned == RFK_ROLL) ? planned : s == BST_ESCAPE ? RFK_SPOT : RFK_ROLL;
}

// (Brawl's HitBody states are the game's own: 0 normal, 1 invincible, 2 intangible, brawl_hit.c brawl_hit_set_body; timed alike)
static bool b_intangible(const Entity *e) { return e->hit.body.state == 2 || e->hit.body.timed == 2; }

// The act-out rules, as Melee's (rf_melee.c kActRules: the same frames)
static const struct { u32 bit; u32 sym; f32 from; } kActRules[] = {
    { RFR_HITSTUN, SM_P_RULE_ACT_HITSTUN, 12.0F }, { RFR_SHIELD, SM_P_RULE_ACT_SHIELDSTUN, 0.0F }, { RFR_LANDING, SM_P_RULE_ACT_LANDING, 1.0F },
    { RFR_DODGE, SM_P_RULE_ACT_DODGE, 10.0F }, { RFR_GETUP, SM_P_RULE_ACT_GETUP, 0.0F }, { RFR_REBOUND, SM_P_RULE_ACT_REBOUND, 6.0F },
};

// The pack (Melee's groups, Brawl's attributes): SPEED the walk's, the dash's and the run's speeds x1.3-1.35; JUMPSQUAT the jump squat a frame
// shorter (at least 2); LANDING rule.landing.lag_mul 0.5 (Brawl's has no per-fighter plain landing lag; the act-out landing rule does the rest).
// The act-out rules and the knockback rule as Melee's. The air params: a mid-air jump more, air speed and mobility x RfConfig.air_speed, the
// air's horizontal momentum decay x air_friction. Turbo-always (World.rules.turbo = 4: Brawl's module has that bit only) with RFR_ENDLAG.
static void b_apply_pack(const RfConfig *cfg, World *w)
{
    if (cfg->pack_turbo && (cfg->rules & RFR_ENDLAG)) w->rules.turbo = 4;
    for (size_t i = 0; i < sizeof kActRules / sizeof kActRules[0]; i++)
        if (cfg->rules & kActRules[i].bit)
            sm_param_commit(&w->params, kActRules[i].sym, SM_PARAM_GAME_BRAWL,
                            kActRules[i].bit == RFR_HITSTUN && cfg->hitstun_from > 0 ? (f32)cfg->hitstun_from : kActRules[i].from);
    if (cfg->air & RFA_KB) sm_param_commit(&w->params, SM_P_RULE_KB_MUL, SM_PARAM_GAME_BRAWL, cfg->kb);
    static const struct { const char *name; f32 mul, add, min; u32 group, air; } kAttr[] = {
        { "brawl.attr.walk_maximum_velocity", 1.35F, 0.0F, 0.0F, RFP_SPEED, 0 }, { "brawl.attr.dash_and_stopturn_initial_velocity", 1.3F, 0.0F, 0.0F, RFP_SPEED, 0 },
        { "brawl.attr.grounded_max_x_vel", 1.35F, 0.0F, 0.0F, RFP_SPEED, 0 }, { "brawl.attr.jump_startup_time", 1.0F, -1.0F, 2.0F, RFP_JUMPSQUAT, 0 },
        { "brawl.attr.jumps", 1.0F, 0.0F, 0.0F, 0, RFA_JUMPS }, { "brawl.attr.air_mobility", 0.0F, 0.0F, 0.0F, 0, RFA_SPEED },
        { "brawl.attr.maximum_h_air_velocity", 0.0F, 0.0F, 0.0F, 0, RFA_SPEED }, { "brawl.attr.horizontal_momentum_decay", 0.0F, 0.0F, 0.0F, 0, RFA_FRICTION },
    };
    const u32 groups = cfg->pack_params ? (cfg->pack_groups ? cfg->pack_groups : RFP_ALL) : 0;
    static BrawlTuneRow rows[512];
    for (s32 pt = 0; pt < 2; pt++) {
        const Entity *e = player_active_c(w, pt);
        u32 kind;
        const char *nm;
        if (!e || !brawl_tune_fighter(w, e, &kind, &nm)) continue;
        const u32 n = brawl_tune_rows(w, e, rows, 512);
        for (size_t i = 0; i < sizeof kAttr / sizeof kAttr[0]; i++) {
            if (!(kAttr[i].group & groups) && !(kAttr[i].air & cfg->air)) continue;
            const BrawlTuneRow *r = NULL;
            for (u32 k = 0; k < n && !r; k++)
                if (!strcmp(rows[k].name, kAttr[i].name)) r = &rows[k];
            if (!r) continue;
            const f32 v0 = r->shipped;
            f32 v = kAttr[i].air == RFA_JUMPS ? v0 + (f32)cfg->air_jumps
                  : kAttr[i].air == RFA_SPEED ? v0 * cfg->air_speed
                  : kAttr[i].air == RFA_FRICTION ? v0 * cfg->air_friction
                                                 : v0 * kAttr[i].mul + kAttr[i].add;
            if (v < kAttr[i].min) v = kAttr[i].min;
            sm_param_commit(&w->params, r->key, kind, v);
        }
    }
    if (groups & RFP_LANDING) sm_param_commit(&w->params, SM_P_RULE_LANDING_LAG_MUL, SM_PARAM_OWNER_ALL, 0.5F);
}

// BRAWL_EV_SFX: args[BSFX_ID] the brsar sound. BRAWL_EV_VOICE: a voice clip drawn from a Misc Sound List (args[0]; the id is the list's, in its
// own range). BRAWL_EV_HIT_SFX: the hit's sound by its hitbox's sound type and level (args[0], args[1]; the audio adapter picks the brsar sound),
// the id the pair in its own range. Brawl has no footstep flag.
enum { RF_BRAWL_VOICE_ID = 0x200000u, RF_BRAWL_HIT_ID = 0x100000u };
static bool b_sfx(u32 kind, const u32 *args, u32 nargs, u32 *id, u32 *flags)
{
    if (kind == BRAWL_EV_SFX && nargs > BSFX_ID) {
        *id = args[BSFX_ID], *flags = 0;
        return true;
    }
    if (kind == BRAWL_EV_HIT_SFX && nargs >= 2) {
        *id = RF_BRAWL_HIT_ID | (args[0] & 0xFFu) << 4 | (args[1] & 0xFu), *flags = 0;
        return true;
    }
    if (kind == BRAWL_EV_VOICE && nargs >= 1) {
        *id = RF_BRAWL_VOICE_ID | (args[0] & 0xFFFFu), *flags = RF_SFX_F_VOICE;
        return true;
    }
    return false;
}

const RfGameOps rf_game_brawl = {
    .name = "Brawl", .id = "brawl", .game = SM_GAME_BRAWL, .mgame = MGAME_BRAWL, .stage = "fd", .stage_label = "Final Dest.", .f1 = "mario", .f2 = "fox",
    .kinds = RFK_ALL, .air_dodge = false, .unit = 1.0F, .stage_k = 0.0F, .floor_y = 0.0F, .sfx_slot_ms = 0.0F,   // (the adapter's start not measured yet)
    .is_free = b_free, .can_act = b_can_act, .is_alive = b_alive, .is_dead = b_dead, .is_tumble = b_tumble, .is_rebirth_wait = b_rebirth_wait,
    .is_wait = b_wait, .dodge_seen = b_dodge_seen, .apply_pack = b_apply_pack, .cancels = brawl_act_cancels, .sfx = b_sfx,
    .is_intangible = b_intangible,
};
