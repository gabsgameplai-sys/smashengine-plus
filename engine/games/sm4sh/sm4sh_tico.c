// sm4sh_tico.c — Rosalina's Luma as a companion body (ARCHITECTURE §2.9), as in Ultimate (ult_tico.c).
//
// A player of Rosalina brings Luma (GameModule.bodies: SM4SH_KIND_TICO, a character from the article's
// own files: model/tico, motion/tico/main.pac, script/animcmd/weapon/tico; sm4sh_match.c "rosetta/tico").
// Luma is a fighter entity of the player's port with role COMPANION: the core's hit phases place its
// hurtbox and its scripts' hitboxes, hit it and credit its hits to the port; its own frame is here:
//   - it follows SM_TICO_FRONT in front of Rosalina at her height (sm_companion.h), with the Follow*
//     motion for what she does, facing her way;
//   - her attacks and specials: when her motion is one Luma has (the same motion hash: Attack11 ..
//     AttackAirLw, SpecialS, SpecialHi*, SpecialLw), Luma plays it from her frame with its own script;
//   - Luma Shot: her neutral special (any of her SpecialN* motions: her approximate MSC, not knowing
//     of Luma, plays SpecialNReturn) starts its charge beside her while the special button is held (up
//     to kFullCharge frames), then it flies ahead (SpecialNFly) for its charge and comes back;
//   - a hit: its damage log's launch carries it, braking and falling, for the reaction's frames;
//   - its KO (the blast zone: the game's check, Dead; or its damage at its HP): out of play for its
//     revival wait, then back beside her; out with her when she is KO'd, back on her platform.
// Its parameters aren't read from Smash 4's files (fighter_param_vl_rosetta's groups are unlabeled):
// Ultimate's param_tico values stand in (claim sm4sh.tico.params, divergence sm4sh.tico.approx), as does
// its hurtbox (sm4sh_match.c).
#include <string.h>

#include "sm4sh_hit.h"
#include "sm4sh_motion.h"
#include "sm4sh_status.h"
#include "sm_companion.h"
#include "sm_player.h"
#include "sm4sh_fighters.h"

#define SM_TICO_FRONT 8.0F

enum { CO_FOLLOW, CO_ATTACK, CO_CHARGE, CO_SHOT, CO_HURT, CO_OUT, CO_OUT_LEADER, CO_FREE };

// Luma left where Luma Shot ends (CO_FREE): it falls, then walks back to her at the free walk's speed until it is at her side or
// her neutral special calls it back (claim sm4sh.tico.free; Cemu sc/rosa_shot, PT-S4-MISC: the flight ends at -13.13 (438), Luma
// is on the floor at 456 and still walking back, 0.2 a tick, at 756)
static const f32 kFreeWalk = 0.2F, kFreeAccel = 0.02F, kFreeReach = SM_TICO_FRONT + 2.0F;

// Ultimate's param_tico (claim sm4sh.tico.params)
static const f32 kHp = 40.0F, kFollowAccel = 0.15F, kFollowLimit = 2.4F, kCatchRange = 30.0F, kCatchMul = 3.0F;
static const f32 kBrake = 0.08F, kGravity = 0.06F, kMaxFall = 1.2F;
static const f32 kShotSpeed[2] = { 2.5F, 6.3F }, kShotDecel[2] = { 0.08F, 0.2F }, kShotFrames[2] = { 14.0F, 17.0F };
static const s32 kRevive[7] = { 600, 420, 300, 300, 300, 300, 300 };
static const s32 kFullCharge = 60;   // her charge's frames to a full shot (ours)

// GameModule.bodies: Rosalina brings Luma. (Smash 4 has no other: Zelda and Sheik, Samus and Zero Suit
// Samus, Charizard are fighters of their own; no Ice Climbers, no Pokemon Trainer.)
u32 sm4sh_bodies(s32 kind, SmBodySpec *out, u32 max)
{
    if (!max || kind < 0 || kind >= SM4SH_NKINDS_V117 || strcmp(kSm4shKindNamesV117[kind], "rosetta")) return 0;
    memset(out, 0, sizeof *out);
    out->kind = SM4SH_KIND_TICO;
    out->role = SM_BODY_COMPANION;
    return 1;
}

bool sm4sh_is_tico(const World *w, const Entity *e)
{
    return (e->kind == SM_KIND_FIGHTER || e->kind == SM_KIND_DORMANT) && e->fighter.role == SM_BODY_COMPANION &&
           sm4sh_char(w, e)->base.kind == SM4SH_KIND_TICO;
}

static const char *const kMirror[] = {
    "Attack11", "Attack12", "Attack13", "Attack100", "Attack100End", "AttackDash", "AttackS3", "AttackHi3", "AttackLw3",
    "AttackS4Hi", "AttackS4", "AttackS4Lw", "AttackS4Hold", "AttackHi4", "AttackHi4Hold", "AttackLw4", "AttackLw4Hold",
    "AttackAirN", "AttackAirF", "AttackAirB", "AttackAirHi", "AttackAirLw", "SpecialS", "SpecialHiStart", "SpecialHi",
    "SpecialHiEnd", "SpecialLw",
};

static bool mirrored(u32 hash)
{
    for (u32 i = 0; i < SM_ARRAY_COUNT(kMirror); i++)
        if (sm4sh_crc32_lower(kMirror[i]) == hash) return true;
    return false;
}

static u32 motion_hash(const World *w, const Entity *e)
{
    const Sm4shMotionDef *m = sm4sh_motion_def(w, e, sm4sh_cext(e)->motion);
    return m ? m->hash : 0;
}

static s32 motion_by_hash(const World *w, const Entity *e, u32 h)
{
    const Sm4shChar *c = sm4sh_char(w, e);
    for (u32 i = 0; h && i < c->nmotions; i++)
        if (c->motions[i].hash == h) return (s32)i;
    return -1;
}

static void play(World *w, Entity *e, const char *name, f32 frame)
{
    s32 k = motion_by_hash(w, e, sm4sh_crc32_lower(name));
    if (k < 0 || k == sm4sh_ext(e)->motion) return;
    sm4sh_change_motion(w, e, k, frame, 1.0F);
}

static const char *follow_motion(const Entity *lead)
{
    switch (sm4sh_cext(lead)->status) {
    case S4ST_WALK: case S4ST_WALK_BRAKE: return "FollowWalk";
    case S4ST_DASH: case S4ST_TURN_DASH: return "FollowDash";
    case S4ST_RUN: case S4ST_TURN_RUN: return "FollowRun";
    case S4ST_RUN_BRAKE: case S4ST_TURN_RUN_BRAKE: return "FollowRunBrake";
    case S4ST_TURN: return "FollowTurn";
    case S4ST_JUMP_SQUAT: return "FollowJumpSquat";
    case S4ST_JUMP: case S4ST_JUMP_AERIAL: case S4ST_FLY: return "FollowJump";
    case S4ST_LANDING: case S4ST_LANDING_LIGHT: case S4ST_LANDING_FALL_SPECIAL: case S4ST_LANDING_ATTACK_AIR: return "FollowLandingLight";
    case S4ST_GUARD_ON: case S4ST_GUARD: case S4ST_GUARD_DAMAGE: return "FollowGuard";
    default: return lead->situation == SM_GROUND ? "FollowWait1" : "FollowFall";
    }
}

static bool leader_down(const Entity *lead)
{
    s32 s = sm4sh_cext(lead)->status;
    return lead->kind != SM_KIND_FIGHTER || s == S4ST_DEAD || s == S4ST_STANDBY;
}

static bool is_damage(s32 s) { return s == S4ST_DAMAGE || s == S4ST_DAMAGE_AIR || s == S4ST_DAMAGE_FLY; }

static void tico_out(World *w, Entity *e, bool with_leader)
{
    (void)w;
    Sm4shExt *x = sm4sh_ext(e);
    sm4sh_hit_clear_attacks(e);
    x->co_timer = with_leader ? 0 : kRevive[x->co_deaths < 7 ? x->co_deaths : 6];
    if (!with_leader) x->co_deaths++;
    x->co_mode = with_leader ? CO_OUT_LEADER : CO_OUT;
    e->kind = SM_KIND_DORMANT;
}

static void tico_revive(World *w, Entity *e, const Entity *lead)
{
    s32 deaths = sm4sh_cext(e)->co_deaths;
    CharId chr = e->fighter.chr;
    s32 port = e->fighter.port;
    u8 role = e->fighter.role, body = e->fighter.body;
    world_reset_entity(w, entity_index(w, e), SM_KIND_FIGHTER, &kSm4shGame);
    e->fighter.chr = chr, e->fighter.port = port, e->fighter.role = role, e->fighter.body = body;
    e->posture.facing = lead->posture.facing;
    e->posture.pos = e->posture.pos_prev = v3(lead->posture.pos.x + SM_TICO_FRONT * (f32)lead->posture.facing, lead->posture.pos.y, 0.0F);
    sm4sh_fighter_reinit(w, e);
    Sm4shExt *x = sm4sh_ext(e);
    sm4sh_set_situation(w, e, lead->situation == SM_GROUND ? SM_GROUND : SM_AIR);
    sm4sh_change_status(w, e, S4ST_WAIT);
    x->input_enabled = 1;
    x->en_on = 0;   // (no jostle: it moves by its own velocity)
    x->co_mode = CO_FOLLOW;
    x->co_src = -1;
    x->co_deaths = deaths;
    play(w, e, lead->situation == SM_GROUND ? "FollowWait1" : "FollowFall", 0.0F);
}

void sm4sh_tico_owner(World *w, Entity *lead)
{
    s32 port = lead->fighter.port;
    if (port < 0 || port >= SM_MAX_PORTS || w->players[port].n < 2 || !player_is_active(w, lead)) return;
    for (s32 i = 0; i < w->players[port].n; i++) {
        Entity *b = player_body(w, port, i);
        if (!b || b == lead || !sm4sh_is_tico(w, b)) continue;
        Sm4shExt *x = sm4sh_ext(b);
        if (b->kind == SM_KIND_FIGHTER) {
            if (leader_down(lead)) tico_out(w, b, true);
            continue;
        }
        if (x->co_mode == CO_OUT_LEADER) {
            if (sm4sh_cext(lead)->status == S4ST_REBIRTH) tico_revive(w, b, lead);
            continue;
        }
        if (x->co_timer > 0) x->co_timer--;
        if (x->co_timer <= 0 && !leader_down(lead) && sm4sh_cext(lead)->status != S4ST_REBIRTH) tico_revive(w, b, lead);
    }
}

void sm4sh_tico_act(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    Entity *lead = player_active(w, e->fighter.port);
    e->posture.pos_prev = e->posture.pos;
    if (lead && x->co_mode == CO_FOLLOW && x->co_timer == 0 && x->status_frame == 0) {
        // the first frame (sim_add_body spawned it where she stands): its place in front of her
        e->posture.pos = e->posture.pos_prev = v3(lead->posture.pos.x + SM_TICO_FRONT * (f32)lead->posture.facing, lead->posture.pos.y, 0.0F);
        e->posture.facing = lead->posture.facing;
        x->en_on = 0;
        x->co_src = -1;
        x->co_timer = 1;
    }
    x->stopped = (u8)sm4sh_hitstop_tick(w, e);
    if (x->stopped) return;
    x->status_frame++;
    e->sm.frame = x->status_frame;
    if (x->status == S4ST_DEAD || x->status == S4ST_STANDBY || e->fighter.percent >= kHp) {
        tico_out(w, e, false);
        return;
    }
    if (is_damage(x->status) && x->status_frame == 1) {
        x->co_mode = CO_HURT;
        x->co_timer = (s32)x->dlog.hitstun_f;
        x->co_vel[0] = x->dlog.speed[0];
        x->co_vel[1] = x->dlog.speed[1];
        x->co_src = -1;
        if (x->dlog.speed[0] != 0.0F) e->posture.facing = x->dlog.speed[0] > 0.0F ? -1 : 1;
        sm4sh_hit_clear_attacks(e);
        play(w, e, x->dlog.level >= 2 || x->dlog.fly ? "DamageFly" : "Damage", 0.0F);
    }
    // grabbed (the common grab takes Luma as any fighter: CapturePulled, held, Thrown): its grabber holds it
    // (sm4sh_tico_move); let go without a throw (the grabber hit out of its hold, the hold's time-out: the
    // victim's CaptureCut) it goes back to following her at once. Without this the capture status stayed
    // as its label and the hold was never left (PB-SM4-FIX; divergence sm4sh.tico.capture)
    if (x->captured) {
        if (x->co_mode != CO_FOLLOW) sm4sh_hit_clear_attacks(e);   // (grabbed out of an attack or a shot)
        x->co_mode = CO_FOLLOW;
        x->co_src = -1;
        sm4sh_motion_advance(w, e);
        return;
    }
    if (x->status >= S4ST_CAPTURE_PULLED && x->status <= S4ST_THROWN) {
        sm4sh_change_status(w, e, S4ST_WAIT);
        x->co_mode = CO_FOLLOW;
        x->co_src = -1;
        x->co_vel[0] = x->co_vel[1] = 0.0F;
        play(w, e, lead && lead->kind == SM_KIND_FIGHTER && lead != e ? follow_motion(lead) : e->situation == SM_GROUND ? "FollowWait1" : "FollowFall", 0.0F);
    }
    if (!lead || lead->kind != SM_KIND_FIGHTER || lead == e) {
        if (x->co_mode != CO_HURT) play(w, e, e->situation == SM_GROUND ? "FollowWait1" : "FollowFall", 0.0F);
        sm4sh_motion_advance(w, e);
        return;
    }
    const Sm4shExt *lx = sm4sh_cext(lead);
    switch (x->co_mode) {
    case CO_HURT:
        if (--x->co_timer <= 0) {
            x->co_mode = CO_FOLLOW, x->co_timer = 1;
            // (the reaction's status ends with it: the Damage label stayed while Luma followed her again, the fuzzer's long_status)
            if (is_damage(x->status)) {
                sm4sh_change_status(w, e, S4ST_WAIT);
                play(w, e, follow_motion(lead), 0.0F);   // (Wait's own motion is not one of Luma's)
            }
        }
        break;
    case CO_SHOT:
        if (++x->co_timer >= (s32)x->co_shot[2]) {
            x->co_mode = CO_FREE;
            x->co_timer = 1;
            x->co_src = lx->motion;   // (the special that shot it does not call it back: a new press does)
            x->co_vel[0] = 0.0F;      // (it stops where the flight ends: rosa_shot 426 .. 438 at -13.13)
            sm4sh_hit_clear_attacks(e);
            play(w, e, "SpecialNEnd", 0.0F);
        }
        break;
    case CO_FREE: {
        u32 lh = motion_hash(w, lead);
        bool nspec = lh == sm4sh_crc32_lower("SpecialN") || lh == sm4sh_crc32_lower("SpecialAirN") || lh == sm4sh_crc32_lower("SpecialNReturn") ||
                     lh == sm4sh_crc32_lower("SpecialAirNReturn");
        if (!nspec) x->co_src = -1;
        bool recall = nspec && x->co_src != lx->motion;
        f32 dx = lead->posture.pos.x + SM_TICO_FRONT * (f32)lead->posture.facing - e->posture.pos.x;
        if (recall || (e->situation == SM_GROUND && dx < kFreeReach && dx > -kFreeReach)) {
            x->co_mode = CO_FOLLOW;
            x->co_src = recall ? lx->motion : -1;   // (her special's press calls it back: it does not charge from it)
            play(w, e, follow_motion(lead), 0.0F);
            break;
        }
        if (x->motion_ended || x->motion < 0 || e->situation == SM_AIR) play(w, e, e->situation == SM_GROUND ? "FollowWalk" : "FollowFall", 0.0F);
        if (e->situation == SM_GROUND && dx != 0.0F) e->posture.facing = dx > 0.0F ? 1 : -1;
        break;
    }
    default: {
        u32 lh = motion_hash(w, lead);
        // her neutral special (its statuses are her MSC's own: her motions tell it)
        static const char *const kN[] = { "SpecialN", "SpecialAirN", "SpecialNChargeStart", "SpecialNCharge", "SpecialAirNChargeStart",
                                          "SpecialAirNCharge", "SpecialNReturn", "SpecialAirNReturn" };
        bool nspec = false;
        for (u32 i = 0; i < SM_ARRAY_COUNT(kN); i++) nspec |= lh == sm4sh_crc32_lower(kN[i]);
        bool charge = x->co_mode == CO_CHARGE || (nspec && x->co_src != lx->motion);
        if (charge && x->co_mode != CO_CHARGE) x->co_timer = 0, x->co_src = lx->motion;
        bool release = charge && (x->co_timer >= kFullCharge || !nspec || !(lx->pad.button & 0x2));
        if (release) {
            // Luma Shot: by the frames she held it (co_timer in CHARGE)
            f32 c = (f32)x->co_timer / (f32)kFullCharge;
            c = c > 1.0F ? 1.0F : c;
            x->co_shot[0] = kShotSpeed[0] + c * (kShotSpeed[1] - kShotSpeed[0]);
            x->co_shot[1] = kShotDecel[0] + c * (kShotDecel[1] - kShotDecel[0]);
            x->co_shot[2] = kShotFrames[0] + c * (kShotFrames[1] - kShotFrames[0]);
            x->co_vel[0] = x->co_shot[0] * (f32)lead->posture.facing;
            x->co_vel[1] = 0.0F;
            e->posture.facing = lead->posture.facing;
            x->co_mode = CO_SHOT;
            x->co_timer = 0;
            x->attack_instance++;
            play(w, e, "SpecialNFly", 0.0F);
            break;
        }
        e->posture.facing = lead->posture.facing;
        if (charge) {
            x->co_mode = CO_CHARGE;
            x->co_timer++;
            play(w, e, "SpecialNCharge", 0.0F);
        } else if (nspec) {
            // (back from the flight while her move goes on: co_src keeps it from charging again)
            if (x->co_mode != CO_FOLLOW) x->co_mode = CO_FOLLOW;
            play(w, e, follow_motion(lead), 0.0F);
        } else if (mirrored(lh) && motion_by_hash(w, e, lh) >= 0) {
            if (x->co_src != lx->motion || x->co_mode != CO_ATTACK || lx->frame < x->frame) {
                x->attack_instance++;
                sm4sh_hit_clear_attacks(e);
                sm4sh_change_motion(w, e, motion_by_hash(w, e, lh), lx->frame, 1.0F);
            }
            x->co_src = lx->motion;
            x->co_mode = CO_ATTACK;
        } else if (x->co_mode != CO_ATTACK || x->motion_ended || x->motion < 0) {
            if (x->co_mode == CO_ATTACK) sm4sh_hit_clear_attacks(e);
            x->co_mode = CO_FOLLOW;
            x->co_src = -1;
            play(w, e, follow_motion(lead), 0.0F);
        }
        break;
    }
    }
    sm4sh_motion_advance(w, e);
}

void sm4sh_tico_move(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (x->stopped) return;
    if (x->captured) {   // (held at the grabber's ThrowN as any held fighter; let go if the grabber no longer holds it)
        sm4sh_capture_follow(w, e);
        return;
    }
    const Entity *lead = player_active(w, e->fighter.port);
    switch (x->co_mode) {
    case CO_HURT: {
        SmLaunchParams lp = { kBrake, kGravity, kMaxFall };
        sm_companion_launched(x->co_vel, &lp);
        break;
    }
    case CO_SHOT:
        x->co_vel[0] = sm_approach(x->co_vel[0], 0.0F, x->co_shot[1]);
        x->co_vel[1] = 0.0F;
        break;
    case CO_FREE:
        if (e->situation == SM_AIR) {
            SmLaunchParams lp = { kBrake, kGravity, kMaxFall };
            sm_companion_launched(x->co_vel, &lp);
        } else if (lead && lead != e && lead->kind == SM_KIND_FIGHTER) {
            f32 dx = lead->posture.pos.x + SM_TICO_FRONT * (f32)lead->posture.facing - e->posture.pos.x;
            x->co_vel[0] = sm_approach(x->co_vel[0], dx > 0.0F ? kFreeWalk : -kFreeWalk, kFreeAccel);
            x->co_vel[1] = 0.0F;
        }
        break;
    default:
        if (!lead || lead == e || lead->kind != SM_KIND_FIGHTER) {
            x->co_vel[0] = sm_approach(x->co_vel[0], 0.0F, 0.1F);
            break;
        }
        SmFollowParams fp = { SM_TICO_FRONT, kFollowAccel, kFollowLimit, kCatchRange, kCatchMul };
        sm_companion_follow(lead, e, x->co_vel, &fp);
        break;
    }
    e->posture.pos.x += x->co_vel[0];
    e->posture.pos.y += x->co_vel[1];
}

void sm4sh_tico_collide(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (x->stopped) return;
    s32 sit = sm_companion_floor(w, e, x->co_vel);
    if (sit >= 0 && (Situation)sit != e->situation) sm4sh_set_situation(w, e, (Situation)sit);
    x->motion_changed = 0;
}
