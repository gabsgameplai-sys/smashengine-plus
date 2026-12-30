// sm4sh_tico.c — Rosalina's Luma as a companion body (ARCHITECTURE §2.9), as in Ultimate (ult_tico.c).
//
// A player of Rosalina brings Luma (GameModule.bodies: SM4SH_KIND_TICO, a character from the article's
// own files: model/tico, motion/tico/main.pac, script/animcmd/weapon/tico; sm4sh_match.c "rosetta/tico").
// Luma is a fighter entity of the player's port with role COMPANION: the core's hit phases place its
// hurtbox and its scripts' hitboxes, hit it and credit its hits to the port; its own frame is here:
//   - it floats SM_TICO_FRONT in front of Rosalina and SM_TICO_UP above her place, by the follow law it shares
//     with Ultimate's Luma (sm_companion_follow_law, Smash 4's numbers: claims sm4sh.tico.follow-place,
//     sm4sh.tico.follow-law), lower while she dashes, runs or crouches, still while she shields, carried
//     across by its own turn clip when she turns (claim sm4sh.tico.follow-turn), with the Follow* motion for
//     what she does, facing her way;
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
#include <stdio.h>
#include <string.h>

#include "sm4sh_hit.h"
#include "sm4sh_motion.h"
#include "sm4sh_status.h"
#include "sm_companion.h"
#include "sm_player.h"
#include "sm4sh_fighters.h"

// Its follow place: 6.7 in front of her, 5.4 up (Cemu sp_rosetta_luma_follow, R4-LUMA: it rests 6.69 / 5.40 off her place, and every
// settled place of the run is within the law's 0.01 dead zone of these; the same as Ultimate's, ult.w53a.luma-place, without
// Ultimate's 5.0 while she waits). Claim sm4sh.tico.follow-place.
#define SM_TICO_FRONT 6.7F
#define SM_TICO_UP 5.4F

enum { CO_FOLLOW, CO_ATTACK, CO_CHARGE, CO_SHOT, CO_HURT, CO_OUT, CO_OUT_LEADER, CO_FREE };

// Luma left where Luma Shot ends (CO_FREE): it falls, then walks back to her at the free walk's speed until it is at her side or
// her neutral special calls it back (claim sm4sh.tico.free; Cemu sc/rosa_shot, PT-S4-MISC: the flight ends at -13.13 (438), Luma
// is on the floor at 456 and still walking back, 0.2 a tick, at 756)
// (its walk aims 8 in front of her, the follow place of before R4-LUMA: the free walk's fit was made with it)
static const f32 kFreeWalk = 0.2F, kFreeAccel = 0.02F, kFreeFront = 8.0F, kFreeReach = 10.0F;

// Ultimate's param_tico (claim sm4sh.tico.params)
static const f32 kHp = 40.0F;
static const f32 kBrake = 0.08F, kGravity = 0.06F, kMaxFall = 1.2F;
static const f32 kShotSpeed[2] = { 2.5F, 6.3F }, kShotDecel[2] = { 0.08F, 0.2F }, kShotFrames[2] = { 14.0F, 17.0F };
static const s32 kRevive[7] = { 600, 420, 300, 300, 300, 300, 300 };
static const s32 kFullCharge = 60;   // her charge's frames to a full shot (ours)
// The follow law's numbers (claim sm4sh.tico.follow-law): accel 0.15, limit 3.0 at range 30 (a tenth of the distance a tick: the
// landings' and the crouch's ease back, sp_rosetta_luma_follow 641 .. 662, 727 .. 760, where Ultimate's is 0.08), her displacement in
// full within 5 (sync range 50). fighter_param_vl_rosetta group 16 holds 0.15, 3, 3, 30 and 50 where Ultimate's param_tico has
// follow_accel, follow_limit_speed, follow_catch_speed_mul, follow_limit_speed_range and follow_sync_speed_range (read by their
// values; the group is unlabeled). Its damage factor is not read (1).
static const SmFollowLaw kFollowLaw = { 0.15F, 3.0F, 30.0F, 50.0F, 0.0F, 1.0F };
// The target's drop: her dash and run ease it down by 3.6 along a smoothstep of 16 ticks, back up at 1.2 a tick after (as
// Ultimate's, ult.w53a.luma-place); her crouch by 4.5 over 6 ticks, back at 0.4 a tick (fitted on sp_rosetta_luma_follow 360 .. 430,
// 460 .. 530 to 0.03, 720 .. 790 to 0.11). The Luma sees her status of the tick before (its drop starts a tick after her dash): her
// status changes after its move in our tick too.
static const f32 kDashDrop = 3.6F, kDashBack = 1.2F, kCrouchDrop = 4.5F, kCrouchBack = 0.4F;
static const s16 kDashEase = 16, kCrouchEase = 6;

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

// Her stand after her turn: Luma's FollowTurn goes on into FollowWaitTurn (motion 37, its animation TurnWait), not FollowWait1 (Cemu
// sp_rosetta_luma_follow 441 .. 459: the game's motion 37 from her turn's end to her dash; its frames show Luma higher, TurnWait's hip
// rising to 5.05 where Wait1's tops at 3.76). Once it ends, FollowWait1 (tier 4: no recording stands that long after a turn). Claim
// sm4sh.tico.wait-turn.
static const char *follow_motion_after(const World *w, const Entity *e, const Entity *lead)
{
    const char *m = follow_motion(lead);
    if (strcmp(m, "FollowWait1")) return m;
    const u32 h = motion_hash(w, e);
    if (h == sm4sh_crc32_lower("FollowTurn") || (h == sm4sh_crc32_lower("FollowWaitTurn") && !sm4sh_cext(e)->motion_ended)) return "FollowWaitTurn";
    return m;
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
    e->posture.pos = e->posture.pos_prev = v3(lead->posture.pos.x + SM_TICO_FRONT * (f32)lead->posture.facing, lead->posture.pos.y + SM_TICO_UP, 0.0F);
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
        e->posture.pos = e->posture.pos_prev = v3(lead->posture.pos.x + SM_TICO_FRONT * (f32)lead->posture.facing, lead->posture.pos.y + SM_TICO_UP, 0.0F);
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
        f32 dx = lead->posture.pos.x + kFreeFront * (f32)lead->posture.facing - e->posture.pos.x;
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
        // (following, it keeps its own facing through her turn: its turn clip turns it, sm4sh_tico_move)
        if (x->co_turn || (x->co_mode == CO_FOLLOW && !charge && !nspec && !mirrored(lh) && lx->status == S4ST_TURN)) {
        } else {
            e->posture.facing = lead->posture.facing;
        }
        if (charge) {
            x->co_mode = CO_CHARGE;
            x->co_timer++;
            play(w, e, "SpecialNCharge", 0.0F);
        } else if (nspec) {
            // (back from the flight while her move goes on: co_src keeps it from charging again)
            if (x->co_mode != CO_FOLLOW) x->co_mode = CO_FOLLOW;
            play(w, e, follow_motion(lead), 0.0F);
        } else if (mirrored(lh) && motion_by_hash(w, e, lh) >= 0) {
            // (again only when her motion starts again: not when her frame falls behind Luma's. Her forward air's frames run at 0.5 and 0.67 a
            // tick (its game script's frame speed) and Luma's at 1: restarted from her frame every few ticks, its sound script's swing played each
            // time (the 2026-12-28 playtest, Rosalina's note 6; snd_rosetta_fair: 14 swings for the game's one at 355; claim sm4sh.tico.attack-rate)
            if (x->co_src != lx->motion || x->co_mode != CO_ATTACK || lx->motion_changed) {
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
            play(w, e, follow_motion_after(w, e, lead), 0.0F);
        }
        break;
    }
    }
    sm4sh_motion_advance(w, e);
}

// Its place through her entrance, off her place (x along her facing), one row a tick from her entrance's first: the game's item 154 in
// Cemu's records (identical in sp_rosetta_luma_follow, sp_rosetta_lw, sp_rosetta_lw_laser, gfx_entry_rosetta_cloud and _pikmin, R4-LUMA),
// from the star's drop at 10.8 up, out 12 behind her and back to the follow place, where it rests from the 71st tick (6.694, 5.402) to the
// entrance's end. Its law (a chase of the entry clip's place, as Ultimate's) is not found; the table is the game's path (claim
// sm4sh.tico.entry-path; the Luma drawn there is the entrance's prop, models.c, its companion hidden: the table keeps the item's place right).
static const f32 kEntryPath[][2] = {
    {0.0037F, 10.8000F}, {-1.3386F, 10.6560F}, {-3.8708F, 10.3552F}, {-6.6749F, 9.9805F},
    {-8.8460F, 9.6432F}, {-10.4476F, 9.3396F}, {-11.5386F, 9.0664F}, {-12.1738F, 8.8205F},
    {-12.4041F, 8.5993F}, {-12.2775F, 8.4001F}, {-11.8385F, 8.2209F}, {-11.1177F, 8.0595F},
    {-10.1494F, 7.9143F}, {-8.9912F, 7.7837F}, {-7.7218F, 7.6661F}, {-6.4055F, 7.5602F},
    {-5.0763F, 7.4650F}, {-3.7629F, 7.3792F}, {-2.4893F, 7.3021F}, {-1.2753F, 7.2326F},
    {-0.1364F, 7.1701F}, {0.9148F, 7.1139F}, {1.8693F, 7.0633F}, {2.7153F, 7.0177F},
    {3.4427F, 6.9767F}, {4.0492F, 6.9398F}, {4.5402F, 6.9066F}, {4.9280F, 6.8767F},
    {5.2128F, 6.8498F}, {5.4037F, 6.8256F}, {5.5456F, 6.8038F}, {5.6730F, 6.7808F},
    {5.7868F, 6.7509F}, {5.8878F, 6.7105F}, {5.9770F, 6.6577F}, {6.0554F, 6.5923F},
    {6.1242F, 6.5156F}, {6.1844F, 6.4301F}, {6.2372F, 6.3397F}, {6.2838F, 6.2491F},
    {6.3254F, 6.1642F}, {6.3628F, 6.0878F}, {6.3965F, 6.0190F}, {6.4267F, 5.9571F},
    {6.4540F, 5.9014F}, {6.4786F, 5.8512F}, {6.5006F, 5.8061F}, {6.5205F, 5.7655F},
    {6.5384F, 5.7290F}, {6.5545F, 5.6961F}, {6.5690F, 5.6665F}, {6.5820F, 5.6398F},
    {6.5938F, 5.6158F}, {6.6043F, 5.5942F}, {6.6139F, 5.5748F}, {6.6224F, 5.5573F},
    {6.6301F, 5.5416F}, {6.6370F, 5.5274F}, {6.6433F, 5.5147F}, {6.6489F, 5.5032F},
    {6.6539F, 5.4929F}, {6.6585F, 5.4836F}, {6.6629F, 5.4746F}, {6.6673F, 5.4657F},
    {6.6717F, 5.4567F}, {6.6761F, 5.4477F}, {6.6805F, 5.4387F}, {6.6849F, 5.4297F},
    {6.6893F, 5.4207F}, {6.6937F, 5.4118F}, {6.6937F, 5.4018F},
};

static bool crouched(s32 s) { return s >= S4ST_SQUAT && s <= S4ST_SQUAT_B; }

// The follow target's height below SM_TICO_UP for her status of the tick before (kDashDrop .., above)
static f32 follow_drop(Sm4shExt *x, s32 s)
{
    if (s == S4ST_DASH || s == S4ST_RUN) {
        if (x->co_crouched) x->co_crouched = 0, x->co_ease = 0;
        if (x->co_ease < kDashEase) x->co_ease++;
        f32 u = (f32)x->co_ease / (f32)kDashEase;
        x->co_drop = kDashDrop * (3.0F * u * u - 2.0F * u * u * u);
    } else if (crouched(s)) {
        if (!x->co_crouched) x->co_crouched = 1, x->co_ease = 0;
        if (x->co_ease < kCrouchEase) x->co_ease++;
        f32 u = (f32)x->co_ease / (f32)kCrouchEase, d = kCrouchDrop * (3.0F * u * u - 2.0F * u * u * u);
        if (d > x->co_drop) x->co_drop = d;
    } else {
        x->co_ease = 0;
        f32 back = x->co_crouched ? kCrouchBack : kDashBack;
        x->co_drop = x->co_drop > back ? x->co_drop - back : 0.0F;
        if (x->co_drop == 0.0F) x->co_crouched = 0;
    }
    return x->co_drop;
}

// Following her (CO_FOLLOW, CO_CHARGE, CO_ATTACK): after her move, before her collide (sm_companion_follow_law)
static void follow(World *w, Entity *e, const Entity *lead)
{
    Sm4shExt *x = sm4sh_ext(e);
    const Sm4shExt *lx = sm4sh_cext(lead);
    s32 seen = x->co_lead_status;
    x->co_lead_status = lx->status;
    if (lx->status == S4ST_ENTRY && x->co_mode == CO_FOLLOW) {
        s32 n = (s32)SM_ARRAY_COUNT(kEntryPath), f = x->co_entry < n ? x->co_entry : n - 1;
        x->co_entry++;
        f32 fx = (f32)lead->posture.facing;
        Vec3 was = e->posture.pos;
        e->posture.pos.x = lead->posture.pos.x + kEntryPath[f][0] * fx;
        e->posture.pos.y = lead->posture.pos.y + kEntryPath[f][1];
        e->posture.facing = lead->posture.facing;
        x->co_vel[0] = e->posture.pos.x - was.x, x->co_vel[1] = e->posture.pos.y - was.y;
        return;
    }
    x->co_entry = 0;
    f32 drop = follow_drop(x, lx->status);   // (her status is set after this move in her tick: it reads the tick before's, as the game's Luma does)
    // her turn (claim sm4sh.tico.follow-turn; sp_rosetta_luma_follow 430 .. 441): from the tick after her turn begins (her status changes after
    // this move in her tick: our move sees it a tick late, as the game's Luma does) FollowTurn's TransN carries it across (its first step from 0,
    // the clip's frame 0 being 0.41 off), with her displacement and no law, its height held; the clip's last step is taken in the tick it faces
    // her way again
    if (x->co_mode == CO_FOLLOW && !x->co_turn && lx->status == S4ST_TURN && seen != S4ST_TURN) x->co_turn = 1;
    if (x->co_turn) {
        s32 m = motion_by_hash(w, e, sm4sh_crc32_lower("FollowTurn"));
        const Sm4shMotionDef *md = sm4sh_motion_def(w, e, m);
        s32 f = x->co_turn;
        f32 end = md && md->end > 0.0F ? md->end : 11.0F;
        Vec3 t1 = sm4sh_trans_at(w, e, m, (f32)f), t0 = f > 1 ? sm4sh_trans_at(w, e, m, (f32)(f - 1)) : v3(0.0F, 0.0F, 0.0F);
        e->posture.pos.x += lead->posture.pos.x - lead->posture.pos_prev.x + (t1.z - t0.z) * (f32)e->posture.facing;
        x->co_vel[0] = x->co_vel[1] = 0.0F;   // (the game's record shows no speed through the turn)
        if ((f32)f >= end || x->co_mode != CO_FOLLOW) x->co_turn = 0, e->posture.facing = lead->posture.facing;
        else x->co_turn++;
        return;
    }
    // her shield (FOLLOW_GUARD): it holds still while she shields and in the tick she lets go (sp_rosetta_luma_follow 800 .. 830)
    if (lx->status == S4ST_GUARD || seen == S4ST_GUARD) {
        x->co_vel[0] = x->co_vel[1] = 0.0F;
        return;
    }
    sm_companion_follow_law(lead, e, SM_TICO_FRONT, SM_TICO_UP - drop, lead->posture.facing, &kFollowLaw, &x->co_speed, x->co_vel);
    e->posture.pos.x += x->co_vel[0];
    e->posture.pos.y += x->co_vel[1];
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
            f32 dx = lead->posture.pos.x + kFreeFront * (f32)lead->posture.facing - e->posture.pos.x;
            x->co_vel[0] = sm_approach(x->co_vel[0], dx > 0.0F ? kFreeWalk : -kFreeWalk, kFreeAccel);
            x->co_vel[1] = 0.0F;
        }
        break;
    default:
        if (!lead || lead == e || lead->kind != SM_KIND_FIGHTER) {
            x->co_vel[0] = sm_approach(x->co_vel[0], 0.0F, 0.1F);
            break;
        }
        follow(w, e, lead);
        return;
    }
    e->posture.pos.x += x->co_vel[0];
    e->posture.pos.y += x->co_vel[1];
}

void sm4sh_tico_collide(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (x->stopped) return;
    if (x->co_mode == CO_FOLLOW || x->co_mode == CO_CHARGE || x->co_mode == CO_ATTACK) {   // (it floats while it follows her: the game's item is in the air, its record's ground false)
        if (e->situation != SM_AIR) sm4sh_set_situation(w, e, SM_AIR);
        e->coll.floor_line = -1;
        x->motion_changed = 0;
        return;
    }
    s32 sit = sm_companion_floor(w, e, x->co_vel);
    if (sit >= 0 && (Situation)sit != e->situation) sm4sh_set_situation(w, e, (Situation)sit);
    x->motion_changed = 0;
}

// --- the trace: the game's record lists the Luma as an item (kind 154, id 0), from its entrance on ---------------------------------------------------------
// sm4shsim with `bodies` writes ours the same way (its place, speed and facing; its state and motion are ours), for tools/luma_place.py: the
// suite leaves the items of Rosalina's scenarios out.

bool sm4sh_tico_listed(const World *w)
{
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *e = &w->entities[i];
        if (e->kind == SM_KIND_FIGHTER && e->fighter.role == SM_BODY_COMPANION && sm4sh_is_tico(w, e)) return true;
    }
    return false;
}

void sm4sh_tico_trace_row(const World *w, FILE *o)
{
    const Entity *e = NULL;
    for (s32 i = 0; i < w->nentities && !e; i++)
        if (w->entities[i].kind == SM_KIND_FIGHTER && w->entities[i].fighter.role == SM_BODY_COMPANION && sm4sh_is_tico(w, &w->entities[i])) e = &w->entities[i];
    if (!e) return;
    const Sm4shExt *x = sm4sh_cext(e);
    fprintf(o, "{\"id\":0,\"kind\":154,\"kind_name\":\"rosetta_tico\",\"owner\":%d,\"state\":%d,\"anim_frame\":%.9g", e->fighter.port, x->co_mode, x->frame < 0.0F ? 0.0F : x->frame);
    fprintf(o, ",\"pos\":[%.9g,%.9g,%.9g],\"vel\":[%.9g,%.9g],\"facing\":%d,\"ground\":%s,\"lifetime\":0,\"hitlag\":0,\"hitboxes\":[]", e->posture.pos.x, e->posture.pos.y,
            e->posture.pos.z, x->co_vel[0], x->co_vel[1], e->posture.facing, e->situation == SM_GROUND ? "true" : "false");
    fprintf(o, ",\"x\":{\"sm4sh.motion\":%d}}", x->motion);
}
