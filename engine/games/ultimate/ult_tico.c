// ult_tico.c — Rosalina's Luma as a companion body (ARCHITECTURE §2.9).
//
// A player of Rosalina brings Luma (GameModule.bodies: ULT_KIND_TICO, a character loaded from the
// article's own model, motion list and ACMD agent rosetta_tico: ult_match.c "rosetta/tico"). Luma is an
// ordinary fighter entity of the player's port with role COMPANION, so the core's hit phases place its
// hurtbox (vl.prc hit_data_tico) and its scripts' hitboxes, hit it, damage it and credit its hits to
// the port; its own frame is here instead of the common status machine:
//   - follow: it keeps SM_TICO_FRONT in front of Rosalina at her height, accelerating by param_tico
//     follow_accel up to follow_limit_speed (x follow_catch_speed_mul past follow_limit_speed_range),
//     standing on the floor under it, facing her way, with the follow_* motion for what she does;
//   - her attacks and specials: when her motion is one Luma has (attack_11 .. attack_air_lw,
//     special_hi*, special_lw, special_s), Luma plays it from her frame with its own game script;
//   - Luma Shot (her neutral special: charge, then special_n): it charges beside her, then flies
//     forward at special_n_speed_min..max by her charge, slowing by special_n_decel_min..max, for
//     special_n_frame_min..max frames (special_n_fly), then is free: it falls to the floor and keeps its own
//     distance in front of her there (free_step: claim ult.tico.free-move) until she calls it back;
//   - a hit: the damage code's launch (its damage log's speed) carries it, braking by
//     free_damage_air_brake and falling by free_air_gravity, for the reaction's frames;
//   - its KO: past the blast zone (the game's KO check, Dead) or its damage at param_tico hp: out of play
//     (SM_KIND_DORMANT) for rebirth_wait_frame (then _2 .. _7 for the next ones), counted from Rosalina's
//     frame, and back beside her; when she is KO'd it goes out with her and comes back on her platform.
//     A companion's KO costs no stock and scores for no one.
// Not simulated (divergence ult.tico.approx): the free Luma's jumps, flight, random strolls and push (ult.tico.free-walk),
// its warp back, jostle, ledges, its turn delay, its hit stop multiplier, Star Bits' shots, the Launch
// Star's pull, Gravitational Pull's effect, Luma Shot's damage scaling by charge and its reflect. The
// follow distance and the kinematic follow are ours (claim ult.tico.follow).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm_companion.h"
#include "sm_player.h"
#include "sm_sim.h"
#include "ult_article.h"
#include "ult_fighters.h"
#include "ult_hit.h"
#include "ult_lua.h"
#include "ult_status.h"

#define H(s) ult_h40(s)
#define SM_TICO_FRONT 6.7F   // Luma's first place in front of Rosalina, 5.4 up (claim ult.w53a.luma-place; it settles at 5.0 while she waits)
#define SM_TICO_UP 5.4F

// CO_FREE: apart from her after Luma Shot (the game's FREE_* statuses): co_timer is its phase, 0 the shot's end (special_n_end where the flight stopped), 1 the fall to the floor,
// 2 standing there until she calls it back (claim ult.tico.free)
enum { CO_FOLLOW, CO_ATTACK, CO_CHARGE, CO_SHOT, CO_HURT, CO_OUT, CO_OUT_LEADER, CO_FREE };
// CO_FREE standing on the floor, its own moves (free_step): FREE_WAIT, FREE_GROUND_MOVE to its target, FREE_BRAKE, FREE_TURN, FREE_GROUND_MOVE strolling
enum { FR_WAIT = 2, FR_MOVE = 3, FR_BRAKE = 4, FR_TURN = 5, FR_LOITER = 6 };
// The Luma's follow state in Steve's fields, unused on it (UltExt is full): the crouch's drop family (follow_target) and its turn (follow_turn)
#define TICO_CROUCHED pk_dig_len
#define TICO_TURN pk_dig_count   // her facing away from the Luma's: the ticks of it (1 ..), then TICO_TURNING + its turn clip's frame
#define TICO_TURNING 100
#define SM_TICO_FREE_FLOOR 3.01F  // the free Luma stands 3.0 over the floor (sp_rosetta_luma_long 406 on: 3.0103 on Final Destination's 0.0103; claim ult.tico.free)

static f32 tp(World *w, const Entity *e, const char *n) { return ult_vl(w, e, "param_tico", n); }

bool ult_is_tico(const World *w, const Entity *e)
{
    return (e->kind == SM_KIND_FIGHTER || e->kind == SM_KIND_DORMANT) && e->fighter.role == SM_BODY_COMPANION &&
           ult_char(w, e)->base.kind == ULT_KIND_TICO;
}

// Rosalina's motions Luma plays along with (its motion list has them under the same kinds)
static const char *const kMirror[] = {
    "attack_11", "attack_12", "attack_13", "attack_100", "attack_100_end", "attack_dash", "attack_s3_s", "attack_hi3",
    "attack_lw3", "attack_s4_hi", "attack_s4_s", "attack_s4_lw", "attack_s4_hold", "attack_hi4", "attack_hi4_hold",
    "attack_lw4", "attack_lw4_hold", "attack_air_n", "attack_air_f", "attack_air_b", "attack_air_hi", "attack_air_lw",
    "special_hi_start", "special_hi", "special_hi_end", "special_lw", "special_s", "special_air_s",   // (special_air_s: Star Bits in the air, sp_rosetta_starbit_air)
};

static bool mirrored(u64 kind)
{
    for (u32 i = 0; i < SM_ARRAY_COUNT(kMirror); i++)
        if (H(kMirror[i]) == kind) return true;
    return false;
}

static u64 motion_kind(World *w, const Entity *e)
{
    const UltMotionDef *m = ult_motion_def(w, e, ult_cext(e)->motion);
    return m ? m->kind : 0;
}

static bool in_entry(World *w, const Entity *e)
{
    u64 k = motion_kind(w, e);
    return k == H("entry_l") || k == H("entry_r");
}

static void play(World *w, Entity *e, const char *name, f32 frame)
{
    u64 k = H(name);
    if (motion_kind(w, e) == k && ult_ext(e)->motion >= 0) return;
    if (ult_motion_index(ult_char(w, e), k) < 0) return;
    ult_change_motion(w, e, k, frame, 1.0F);
}

// A motion the common status code asks of Luma that its own list (rosetta_tico) does not have: its damage clips for the damage statuses (damage_air_1,
// damage_fly_n ... are Rosalina's names; the reaction's own pick at its first frame after the stop follows, ult_tico_act), else 0: it keeps the motion it
// shows, as play() does. Without this the hit stop of every hit on it (and a Wait it was put in) drew its rest pose (the fuzzer's bind_pose rows; claim ult.tico.motion-alias).
u64 ult_tico_motion_alias(const Entity *e)
{
    s32 s = ult_cext(e)->status;
    if (ULT_DFLY(s)) return H("damage_fly");
    if (s == UST_DAMAGE || s == UST_DAMAGE_AIR) return H("damage");
    return 0;
}

// Luma's follow motion for what Rosalina is doing
static const char *follow_motion(const Entity *lead)
{
    switch (ult_cext(lead)->status) {
    case UST_WALK: case UST_WALK_BRAKE: return "follow_walk";
    case UST_DASH: case UST_TURN_DASH: return "follow_dash";
    case UST_RUN: case UST_TURN_RUN: return "follow_run";
    case UST_RUN_BRAKE: case UST_TURN_RUN_BRAKE: return "follow_run_brake";
    case UST_JUMP_SQUAT: return "follow_jump_squat";   // (UST_TURN: the Luma's own turn plays follow_turn when it turns, follow_turn())
    case UST_JUMP: case UST_JUMP_AERIAL: return "follow_jump";
    case UST_LANDING: case UST_LANDING_LIGHT: case UST_LANDING_FALL_SPECIAL: case UST_LANDING_ATTACK_AIR: return "follow_landing_light";
    case UST_GUARD_ON: case UST_GUARD: case UST_GUARD_DAMAGE: return "follow_guard";
    default: return lead->situation == SM_GROUND ? "follow_wait_1" : "follow_fall";
    }
}

static bool leader_down(const Entity *lead)
{
    s32 s = ult_cext(lead)->status;
    return lead->kind != SM_KIND_FIGHTER || s == UST_DEAD || s == UST_STANDBY;
}

static bool is_damage(s32 s) { return s == UST_DAMAGE || s == UST_DAMAGE_AIR || ULT_DFLY(s) || s == UST_DAMAGE_FLY_ROLL; }

// Out of play: after its own KO for the revival wait, or with Rosalina until her platform.
static void tico_out(World *w, Entity *e, bool with_leader)
{
    UltExt *x = ult_ext(e);
    ult_hit_clear_attacks(e);
    if (!with_leader) {
        static const char *const kWait[7] = { "rebirth_wait_frame", "rebirth_wait_frame_2", "rebirth_wait_frame_3", "rebirth_wait_frame_4",
                                              "rebirth_wait_frame_5", "rebirth_wait_frame_6", "rebirth_wait_frame_7" };
        s32 k = x->co_deaths < 7 ? x->co_deaths : 6;
        x->co_timer = (s32)tp(w, e, kWait[k]);
        if (x->co_timer <= 0) x->co_timer = 600;
        x->co_deaths++;
    } else {
        x->co_timer = 0;
    }
    x->co_mode = with_leader ? CO_OUT_LEADER : CO_OUT;
    x->pk_material[4] = 0;
    e->kind = SM_KIND_DORMANT;
}

// Back in play beside Rosalina: the spawn's state, its damage gone.
static void tico_revive(World *w, Entity *e, const Entity *lead)
{
    s32 deaths = ult_cext(e)->co_deaths;
    CharId chr = e->fighter.chr;
    s32 port = e->fighter.port;
    u8 role = e->fighter.role, body = e->fighter.body;
    world_reset_entity(w, entity_index(w, e), SM_KIND_FIGHTER, &kUltGame);
    e->fighter.chr = chr, e->fighter.port = port, e->fighter.role = role, e->fighter.body = body;
    e->posture.facing = lead->posture.facing;
    e->posture.pos = e->posture.pos_prev = v3(lead->posture.pos.x + SM_TICO_FRONT * (f32)lead->posture.facing, lead->posture.pos.y + SM_TICO_UP, 0.0F);
    ult_fighter_reinit(w, e);
    UltExt *x = ult_ext(e);
    ult_set_situation(w, e, lead->situation == SM_GROUND ? SM_GROUND : SM_AIR);
    ult_change_status(w, e, UST_WAIT);
    x->input_enabled = 1;
    x->no_jostle = 1;
    x->co_mode = CO_FOLLOW;
    x->co_src = -1;
    x->co_deaths = deaths;
    play(w, e, lead->situation == SM_GROUND ? "follow_wait_1" : "follow_fall", 0.0F);
}

// Rosalina's frame, first thing: Luma out with her, or its revival wait.
void ult_tico_owner(World *w, Entity *lead)
{
    s32 port = lead->fighter.port;
    if (port < 0 || port >= SM_MAX_PORTS || w->players[port].n < 2 || !player_is_active(w, lead)) return;
    for (s32 i = 0; i < w->players[port].n; i++) {
        Entity *b = player_body(w, port, i);
        if (!b || b == lead || !ult_is_tico(w, b)) continue;
        UltExt *x = ult_ext(b);
        if (b->kind == SM_KIND_FIGHTER) {
            if (leader_down(lead)) tico_out(w, b, true);
            continue;
        }
        if (x->co_mode == CO_OUT_LEADER) {
            if (ult_cext(lead)->status == UST_REBIRTH) tico_revive(w, b, lead);
            continue;
        }
        if (x->co_timer > 0) x->co_timer--;
        if (x->co_timer <= 0 && !leader_down(lead) && ult_cext(lead)->status != UST_REBIRTH) tico_revive(w, b, lead);
    }
}

// The first frame (sim_add_body spawned it where Rosalina stands): its place in front of her.
static void first_frame(World *w, Entity *e, const Entity *lead)
{
    UltExt *x = ult_ext(e);
    x->co_src = -1;
    x->no_jostle = 1;
    e->posture.pos = e->posture.pos_prev = v3(lead->posture.pos.x + SM_TICO_FRONT * (f32)lead->posture.facing, lead->posture.pos.y + SM_TICO_UP, 0.0F);
    e->posture.facing = lead->posture.facing;
    x->co_mode = CO_FOLLOW;
    x->co_timer = 1;
    play(w, e, e->posture.facing < 0 ? "entry_l" : "entry_r", 0.0F);   // (ENTRY, status 0: its entry clip, 119 frames, then FOLLOW)
}

// ref: lua2cpp_rosetta SPECIAL_N_SHOOT main loop: when her motion raises FLAG_SHOOT she sends the Luma the command 0x24ee994caf with the charge ratio (sv_battle_object::notify_event_msc_cmd
// 0x27b8f55c7f); it flies from beside her at special_n_speed_min .. max for special_n_frame_min .. max frames. Its place at that moment is a fit (6.7 in front of her, 4.26 up: sp_rosetta_luma_hit 336,
// where its fly status begins), the rest is the param_tico table (claim ult.tico.shot-command)
void ult_tico_command(World *w, Entity *lead, u64 cmd, f32 ratio)
{
    if (cmd != 0x24ee994cafull) return;
    for (u32 i = 0; i < 4; i++) {
        Entity *b = player_body(w, lead->fighter.port, i);
        if (!b || b == lead || !ult_is_tico(w, b) || b->kind != SM_KIND_FIGHTER) continue;
        UltExt *x = ult_ext(b);
        if (x->co_mode == CO_SHOT || x->pow_add_serial == ult_cext(lead)->status_serial + 1u) return;   // (once per status: the landing's motion raises her SHOOT flag again, the game's Luma ignores it; pow_add_serial is the Luma's own mark here)
        x->pow_add_serial = ult_cext(lead)->status_serial + 1u;
        f32 c = ratio < 0.0F ? 0.0F : ratio > 1.0F ? 1.0F : ratio;
        f32 sp = tp(w, b, "special_n_speed_min") + c * (tp(w, b, "special_n_speed_max") - tp(w, b, "special_n_speed_min"));
        x->co_shot[0] = sp;
        x->co_shot[1] = tp(w, b, "special_n_decel_min") + c * (tp(w, b, "special_n_decel_max") - tp(w, b, "special_n_decel_min"));
        x->co_shot[2] = tp(w, b, "special_n_frame_min") + c * (tp(w, b, "special_n_frame_max") - tp(w, b, "special_n_frame_min"));
        x->co_vel[0] = sp * (f32)lead->posture.facing;
        x->co_vel[1] = 0.0F;
        b->posture.facing = lead->posture.facing;
        b->posture.pos = b->posture.pos_prev = v3(lead->posture.pos.x + 6.7F * (f32)lead->posture.facing, lead->posture.pos.y + 4.26F, 0.0F);
        x->co_mode = CO_SHOT;
        x->co_timer = 0;
        x->co_src = ult_cext(lead)->motion;
        ult_hit_clear_attacks(b);
        play(w, b, "special_n_fly", 0.0F);
        return;
    }
}

f32 ult_tico_script_bias(World *w, Entity *e)
{
    if (e->fighter.role != SM_BODY_COMPANION || !ult_is_tico(w, e)) return 0.0F;
    return ult_cext(e)->co_mode == CO_ATTACK ? 1.0F : 0.0F;
}

void ult_tico_act(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    Entity *lead = player_active(w, e->fighter.port);
    e->posture.pos_prev = e->posture.pos;
    x->lr_prev = (s8)e->posture.facing;
    memset(x->rec_new, 0, sizeof x->rec_new);
    for (u32 i = 0; i < SM_HITBOXES; i++)
        if (x->clank_clear & (1u << i)) e->hit.hb[i].state = SM_HB_OFF;
    x->clank_clear = 0;
    if (lead && x->co_mode == CO_FOLLOW && x->co_timer == 0 && x->status_frame == 0) first_frame(w, e, lead);
    x->stopped = (u8)ult_hitstop_tick(w, e);
    if (x->stopped) return;
    x->status_frame++;
    e->sm.frame = x->status_frame;
    x->prev_sit = (u8)e->situation;
    // its KO: the blast zone (the game's check: Dead) or its damage at its hp
    if (x->status == UST_DEAD || x->status == UST_STANDBY || e->fighter.percent >= tp(w, e, "hp")) {
        tico_out(w, e, false);
        return;
    }
    // a hit: the reaction starts once its stop is over
    if (is_damage(x->status) && x->status_frame == 1) {
        x->pk_material[4] = x->co_mode == CO_FREE || x->pk_material[4] ? 2 : 0;   // (a free Luma stays free after its knockback; 2 marks that through CO_HURT)
        x->co_mode = CO_HURT;
        x->co_timer = (s32)x->dlog.reaction_frame;
        x->co_vel[0] = x->dlog.speed[0];
        x->co_vel[1] = x->dlog.speed[1];
        x->co_src = -1;
        e->posture.facing = x->dlog.lr < 0.0F ? -1 : 1;
        ult_hit_clear_attacks(e);
        play(w, e, x->dlog.level >= 2 ? "damage_fly" : "damage", 0.0F);
    }
    if (!lead || lead->kind != SM_KIND_FIGHTER || lead == e) {
        if (x->co_mode != CO_HURT) play(w, e, e->situation == SM_GROUND ? "follow_wait_1" : "follow_fall", 0.0F);
        ult_motion_advance(w, e);
        return;
    }
    switch (x->co_mode) {
    case CO_HURT:
        if (--x->co_timer <= 0) {
            if (x->pk_material[4]) {   // free: its fall from where the knockback left it
                x->pk_material[4] = 0;
                x->co_mode = CO_FREE;
                x->co_timer = 1;
                play(w, e, "free_fall", 0.0F);
            } else {
                x->co_mode = CO_FOLLOW, x->co_timer = 1;
            }
        }
        break;
    case CO_SHOT: {
        // its boxes hit with the script's 1.0 times special_n_attack_mul_min .. max by the charge (6.3 on Fox = 5 x 1.26: sp_rosetta_luma_hit 339; claim ult.tico.shot-power)
        f32 rng = tp(w, e, "special_n_speed_max") - tp(w, e, "special_n_speed_min");
        f32 c = rng > 0.0F ? (x->co_shot[0] - tp(w, e, "special_n_speed_min")) / rng : 0.0F;
        f32 mul = tp(w, e, "special_n_attack_mul_min") + c * (tp(w, e, "special_n_attack_mul_max") - tp(w, e, "special_n_attack_mul_min"));
        for (u32 i = 0; i < SM_HITBOXES; i++)
            if (e->hit.hb[i].state != SM_HB_OFF && e->hit.hb[i].damage == 1.0F) e->hit.hb[i].damage = mul;
    }
        if (++x->co_timer >= (s32)x->co_shot[2]) {   // the flight's frames are out: SPECIAL_N_END where it stopped, then it is free (sp_rosetta_luma_long 364: no way back to her)
            x->co_mode = CO_FREE;
            x->co_timer = 0;
            x->co_vel[0] = x->co_vel[1] = 0.0F;
            ult_hit_clear_attacks(e);
            play(w, e, "special_n_end", 0.0F);
        }
        break;
    case CO_FREE:
        if (x->co_timer == 0 && x->motion_ended) {   // the end's clip is over: FREE_FALL (397)
            x->co_timer = 1;
            play(w, e, "free_fall", 0.0F);
        }
        break;
    default:
        break;   // (her follow, charge, attack and Luma Shot start: lead_step, after her frame has run: ult_tico_collide)
    }
    // the game's Luma runs its attack scripts one tick behind its motion (ult_tico_script_bias: the dair's box is first listed at frame 14 where the clip's script has it at 13, the smash's at 16
    // for 15; claims ult.w53a.luma-script-clock, ult.w54a.luma-script-bias)
    ult_motion_advance(w, e);
    bool free_loop = x->co_mode == CO_FREE && (x->co_timer == FR_WAIT || x->co_timer == FR_MOVE || x->co_timer == FR_LOITER);   // (free_wait_1 goes round every 128 frames: sp_rosetta_luma_long 566)
    if ((x->co_mode == CO_FOLLOW || free_loop) && x->motion_ended && !in_entry(w, e) && !(x->pk_material[3] && motion_kind(w, e) == H("follow_walk"))) {   // (its follow clips go round: follow_wait_1 is 160 frames long, 57 at 340 after 123 in sp_rosetta_nrm_dair)
        const UltMotionDef *m = ult_motion_def(w, e, x->motion);
        if (m && m->end > 0.0F && x->frame >= m->end) {
            x->frame -= m->end;
            x->motion_ended = 0;
        }
    }
}

// --- the free Luma's own moves (FREE_WAIT 29, FREE_GROUND_MOVE 30, FREE_BRAKE 31, FREE_TURN 36; claim ult.tico.free-move) -------------------------------------------------------------
// The game's RosettaTico AI is native code that is not read; this is the law fitted on five Switch traces (sp_rosetta_luma_long, sp_rosetta_pt_freewalk, sp_rosetta_pt_lumaai_back /
// _away / _turn, R4-U-ARTICLES). Standing free on the floor, the Luma keeps FREE_FRONT in front of Rosalina (on her facing's side, held inside its floor's ends by FREE_EDGE):
//   - the target move: free_accel_min .. max a tick and free_limit_speed_min .. max, both by the distance left / free_speed_range; the walk clip turns into the run past
//     free_run_threshold; FREE_BRAKE (free_brake a tick, for |speed| / free_brake frames rounded up) once the braking distance reaches the target; it stops on the target if it gets there;
//   - at the brake's end: next to an opponent (FREE_JOSTLE_X) it waits free_jostle_wait_frame; else, still FREE_REMOVE off the target, it moves again; else it waits;
//   - waiting, it moves when Rosalina's place of the tick before is FREE_REMOVE from where she stood when it stopped, or once she has faced the other way for FREE_FACE_DELAY ticks;
//   - after FREE_WAIT_FIRST frames of waiting (FREE_WAIT_NEXT after a stroll) it strolls: free_loiter_speed toward a point FREE_LOITER_MIN .. FREE_FRONT in front of her.
// It turns first (FREE_TURN, 11 frames) whenever its way lies behind it. The stroll's point is random in the game (not read): ours picks it by a hash of the tick, with no draw from the
// match's RNG. Not modelled: its jumps (free_jump_*, free_range_y), flight, warp, and its push on the opponent (divergence ult.tico.free-walk).
#define FREE_FRONT 43.0F       // (free_range_x 46 less 3: it stops 43.000 from her, sp_rosetta_luma_long 434, sp_rosetta_pt_freewalk 749)
#define FREE_EDGE 3.0F         // (the target held at 76.9893 on Final Destination, whose floor ends at 79.9893: sp_rosetta_pt_lumaai_away 559)
#define FREE_REMOVE 3.2F       // (fitted: 3.04 did not move it, 3.33 did: sp_rosetta_pt_lumaai_turn 1014 / 1015; sp_rosetta_pt_freewalk 463 / 464)
#define FREE_FACE_DELAY 9      // (fitted: her turn was taken after 6 ticks in _lumaai_turn 467, 11 in _lumaai_turn 772, 10 in _lumaai_away 811)
#define FREE_WAIT_FIRST 257    // (two rounds of free_wait_1, 128 frames each, after a target move: _luma_long 438 .. 695, _lumaai_away 960 .. 1217; one in _freewalk 759 .. 888)
#define FREE_WAIT_NEXT 129     // (one round after a stroll: _luma_long 780 .. 909, 968 .. 1097)
#define FREE_LOITER_MIN 15.0F  // (strolls ended 16.4 .. 41 from her)
#define FREE_JOSTLE_X 7.5F     // (fitted, half free_jostle_wait_range: the 180-frame wait came 4.9, 6.0 and 7.0 from Fox, not at 9.5: _freewalk 525, _lumaai_turn 1099 / 1308, _lumaai_away 960)
// co_timer is the phase, pk_material[6] its frames. Waiting: co_shot[0] / [1] Rosalina's x and facing when it stopped, co_shot[2] the wait's length, pk_material[5] the ticks she has
// faced the other way (-1: the jostle wait). Turning: pk_material[5] the phase after it. Strolling (and turning for it): co_shot[0] the point, [1] / [2] her facing and x when it
// stopped. Braking: co_shot[2] the brake's frames.

static u32 free_hash(u32 v)
{
    v ^= v >> 16, v *= 0x7feb352dU, v ^= v >> 15, v *= 0x846ca68bU, v ^= v >> 16;
    return v;
}

// The floor's end on one side: the floor lines linked to this one (Final Destination's main line and its two lips, to 79.989)
static f32 free_floor_end(const World *w, s32 line, bool high)
{
    Vec2 p = { 0.0F, 0.0F };
    for (s32 n = 0; line >= 0 && n < 32; n++) {
        if (!env_line_end(w, line, high, &p)) break;
        s32 nx = env_line_link(w, line, high);
        if (nx < 0 || env_line_kind(w, nx) != SM_LINE_FLOOR) break;
        line = nx;
    }
    return p.x;
}

static f32 free_target(World *w, const Entity *e, f32 rx, f32 rf)
{
    f32 t = rx + FREE_FRONT * rf, d;
    s32 line = env_floor_below(w, (Vec2){ e->posture.pos.x, e->posture.pos.y }, &d);
    if (line >= 0 && env_line_kind(w, line) == SM_LINE_FLOOR) {
        f32 l = free_floor_end(w, line, false), r = free_floor_end(w, line, true);
        if (t > r - FREE_EDGE) t = r - FREE_EDGE;
        if (t < l + FREE_EDGE) t = l + FREE_EDGE;
    }
    return t;
}

static bool free_jostled(World *w, const Entity *e)
{
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *o = &w->entities[i];
        if (o->kind == SM_KIND_FIGHTER && o->fighter.port != e->fighter.port && o->fighter.role != SM_BODY_COMPANION &&
            sm_absf(o->posture.pos.x - e->posture.pos.x) < FREE_JOSTLE_X && sm_absf(o->posture.pos.y - e->posture.pos.y) < 20.0F)
            return true;
    }
    return false;
}

static void free_phase(World *w, Entity *e, s32 ph, const char *motion)
{
    UltExt *x = ult_ext(e);
    x->co_timer = ph;
    x->pk_material[6] = 0;
    x->co_vel[0] = x->co_vel[1] = 0.0F;
    if (motion) play(w, e, motion, 0.0F);
}

static void free_wait(World *w, Entity *e, f32 rx, f32 rf, s32 len)
{
    UltExt *x = ult_ext(e);
    free_phase(w, e, FR_WAIT, "free_wait_1");
    x->co_shot[0] = rx;
    x->co_shot[1] = rf;
    x->co_shot[2] = (f32)len;
    x->pk_material[5] = 0;
}

// Toward t in phase ph (FR_MOVE or FR_LOITER): a turn first when t lies behind it
static void free_go(World *w, Entity *e, f32 t, s32 ph)
{
    UltExt *x = ult_ext(e);
    s32 dir = t < e->posture.pos.x ? -1 : 1;
    if (ph == FR_LOITER) x->co_shot[0] = t;
    if (dir != e->posture.facing) {
        free_phase(w, e, FR_TURN, "free_turn");
        x->pk_material[5] = (s16)ph;
    } else {
        free_phase(w, e, ph, "free_walk");
    }
}

// The free Luma landed, ended its brake or its jostle wait: on to its target or a wait
static void free_settle(World *w, Entity *e, const Entity *lead, bool brake_end)
{
    if (brake_end && free_jostled(w, e)) {
        free_wait(w, e, lead->posture.pos.x, (f32)lead->posture.facing, (s32)tp(w, e, "free_jostle_wait_frame"));
        ult_ext(e)->pk_material[5] = -1;
        return;
    }
    f32 t = free_target(w, e, lead->posture.pos.x, (f32)lead->posture.facing);
    if (sm_absf(t - e->posture.pos.x) > FREE_REMOVE) free_go(w, e, t, FR_MOVE);
    else free_wait(w, e, lead->posture.pos.x, (f32)lead->posture.facing, FREE_WAIT_FIRST);
}

static s32 ceil_pos(f32 v)
{
    s32 n = (s32)v;
    return (f32)n < v ? n + 1 : n;
}

// One tick of the standing free Luma (its move phase, after Rosalina's: her place of this tick is the target move's target)
static void free_step(World *w, Entity *e, const Entity *lead)
{
    UltExt *x = ult_ext(e);
    x->pk_material[6]++;
    s32 f = x->pk_material[6];
    f32 vx = 0.0F;
    f32 lx = lead->posture.pos.x, lf = (f32)lead->posture.facing;
    switch (x->co_timer) {
    case FR_WAIT:
        if (x->pk_material[5] < 0) {   // the jostle wait: no moves until it is over
            if (f >= (s32)x->co_shot[2]) free_settle(w, e, lead, false);
            break;
        }
        x->pk_material[5] = lf != x->co_shot[1] ? (s16)(x->pk_material[5] + 1) : 0;
        if (sm_absf(lead->posture.pos_prev.x - x->co_shot[0]) > FREE_REMOVE || x->pk_material[5] >= FREE_FACE_DELAY) {
            free_go(w, e, free_target(w, e, lx, lf), FR_MOVE);
            break;
        }
        if (f >= (s32)x->co_shot[2]) {   // a stroll to a point FREE_LOITER_MIN .. FREE_FRONT in front of where she stood
            f32 rx = x->co_shot[0], rf = x->co_shot[1];
            u32 hsh = free_hash((u32)w->tick * 2654435761U ^ (u32)e->fighter.port);
            f32 p = rx + (FREE_LOITER_MIN + (FREE_FRONT - FREE_LOITER_MIN) * (f32)(hsh & 0xFFFFU) / 65535.0F) * rf, t = free_target(w, e, rx, rf);
            if ((rf > 0.0F && p > t) || (rf < 0.0F && p < t)) p = t;
            if (sm_absf(p - e->posture.pos.x) <= tp(w, e, "free_loiter_speed")) {
                x->pk_material[6] = 0;
                x->co_shot[2] = (f32)FREE_WAIT_NEXT;
                break;
            }
            free_go(w, e, p, FR_LOITER);
            x->co_shot[1] = rf, x->co_shot[2] = rx;
        }
        break;
    case FR_TURN:
        if (f >= 11) {   // (the turn's clip: sp_rosetta_luma_long 695 .. 705, the walk from 706)
            s32 next = x->pk_material[5];
            e->posture.facing = -e->posture.facing;
            x->pk_material[5] = 0;
            free_phase(w, e, next == FR_LOITER ? FR_LOITER : FR_MOVE, "free_walk");
            if (next == FR_LOITER) x->co_vel[0] = tp(w, e, "free_loiter_speed") * (f32)e->posture.facing;   // (the stroll shows its speed from its first frame: sp_rosetta_luma_long 706)
            return;
        }
        break;
    case FR_LOITER: {
        if (sm_absf(lead->posture.pos_prev.x - x->co_shot[2]) > FREE_REMOVE || lf != x->co_shot[1]) {   // she moved: to the target
            free_go(w, e, free_target(w, e, lx, lf), FR_MOVE);
            break;
        }
        f32 sp = tp(w, e, "free_loiter_speed");
        vx = sp * (f32)e->posture.facing;
        if (sm_absf(x->co_shot[0] - e->posture.pos.x) <= sp + 1e-4F) {   // there: it stops after this step (sp_rosetta_luma_long 780: 74 steps of 0.2 from -7.0)
            f32 rx = x->co_shot[2], rf = x->co_shot[1];
            e->posture.pos.x += vx;
            free_wait(w, e, rx, rf, FREE_WAIT_NEXT);
            return;
        }
        break;
    }
    case FR_MOVE: {
        f32 t = free_target(w, e, lx, lf), rem = t - e->posture.pos.x, ar = sm_absf(rem);
        f32 dir = rem < 0.0F ? -1.0F : 1.0F;
        if (dir != (f32)e->posture.facing && ar > FREE_REMOVE) {   // (its target went behind it: a turn first)
            free_go(w, e, t, FR_MOVE);
            break;
        }
        f32 k = sm_absf(free_target(w, e, lead->posture.pos_prev.x, lf) - e->posture.pos.x) / tp(w, e, "free_speed_range");   // (the speed-up by her place of the tick before, the brake by
        // this tick's: sp_rosetta_pt_freewalk 465 .. 480 and 480 / 481)
        if (k > 1.0F) k = 1.0F;
        f32 acc = tp(w, e, "free_accel_min") + (tp(w, e, "free_accel_max") - tp(w, e, "free_accel_min")) * k;
        f32 lim = tp(w, e, "free_limit_speed_min") + (tp(w, e, "free_limit_speed_max") - tp(w, e, "free_limit_speed_min")) * k;
        f32 s = sm_absf(x->co_vel[0]) + acc;
        if (s > lim) s = lim;
        vx = s * (f32)e->posture.facing;
        e->posture.pos.x += vx;
        x->co_vel[0] = vx;
        f32 brk = tp(w, e, "free_brake"), left = sm_absf(t - e->posture.pos.x);
        if (left <= s * s / (2.0F * brk)) {   // FREE_BRAKE: the braking distance reaches the target (sp_rosetta_luma_long 415, sp_rosetta_pt_freewalk 481); its clip by the one it plays
            bool run = motion_kind(w, e) == H("free_run");   // (the walk's brake at 0.512, past the run's threshold: sp_rosetta_pt_lumaai_turn 1023)
            free_phase(w, e, FR_BRAKE, NULL);
            x->co_vel[0] = vx;
            x->co_shot[2] = (f32)ceil_pos(s / brk);
            u64 bk = H(run ? "free_run_brake" : "free_walk_brake");   // (its clip stretched over the brake's frames: 49 frames in 23, sp_rosetta_luma_long 416 2.13; in 44, _pt_freewalk 482 1.114)
            s32 bi = ult_motion_index(ult_char(w, e), bk);
            const UltMotionDef *bm = bi >= 0 ? ult_motion_def(w, e, bi) : NULL;
            if (bm) ult_change_motion(w, e, bk, 0.0F, bm->end > 0.0F ? bm->end / x->co_shot[2] : 1.0F);
            return;
        }
        if (s > tp(w, e, "free_run_threshold") && motion_kind(w, e) == H("free_walk")) ult_change_motion(w, e, H("free_run"), x->frame, 1.0F);
        return;
    }
    case FR_BRAKE: {
        f32 brk = tp(w, e, "free_brake"), s = sm_absf(x->co_vel[0]) - brk;
        if (s < 0.0F) s = 0.0F;
        vx = x->co_vel[0] < 0.0F ? -s : s;
        f32 t = free_target(w, e, lx, lf), px = e->posture.pos.x, nx = px + vx;
        if ((vx < 0.0F && px > t && nx <= t) || (vx > 0.0F && px < t && nx >= t)) {   // it stops on its target (sp_rosetta_luma_long 434: -7.000)
            e->posture.pos.x = t;
            x->co_vel[0] = 0.0F;
        } else {
            e->posture.pos.x = nx;
            x->co_vel[0] = vx;
        }
        x->co_vel[1] = -0.02F * (f32)f;   // (the brake's kinetic type shows a fall of 0.02 a tick that the floor holds: sp_rosetta_luma_long 416 .. 437)
        if (f >= (s32)x->co_shot[2]) free_settle(w, e, lead, true);
        return;
    }
    default:
        break;
    }
    x->co_vel[0] = vx;
    e->posture.pos.x += vx;
}

// What her frame of this tick decided for it (her status and motion after her own status code ran, which is in her collide phase): its follow motion, her attacks and Luma Shot's start. The game's
// Luma is updated after her in the same tick: it starts her attack's motion in the tick her status begins (sp_rosetta_nrm_dair 458: both at frame 0).
static void lead_step(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    Entity *lead = player_active(w, e->fighter.port);
    if (!lead || lead->kind != SM_KIND_FIGHTER || lead == e || x->co_mode == CO_HURT || x->co_mode == CO_SHOT) return;
    const UltExt *lx = ult_cext(lead);
    if (x->co_mode == CO_FREE || (x->co_mode == CO_ATTACK && x->pk_material[4])) {
        // apart from her it still plays her attacks and her side and down specials where it stands (sp_rosetta_ground2 481: Star Bits from the free Luma at -7.0, 621 the down special),
        // not her up special (it jumps on its own there, FREE_JUMP, not modelled); pk_material[4] marks the attack as a free one, back to FREE_WAIT at its end
        u64 lk = motion_kind(w, lead);
        bool hi = lk == H("special_hi_start") || lk == H("special_hi") || lk == H("special_hi_end");
        if (x->co_mode == CO_FREE && (x->co_timer < 2 || !mirrored(lk) || hi)) goto starbits;
        if (x->co_mode == CO_FREE || x->co_src != lx->motion || (lx->frame < x->frame && lx->frame <= 1.0F)) {
            if (x->co_mode == CO_ATTACK && x->co_src == lx->motion && x->motion_ended) goto free_end;
            if (x->co_mode == CO_FREE || x->co_src != lx->motion || lx->frame <= 1.0F) {
                if (!mirrored(lk) || hi) goto free_end;
                x->attack_instance++;
                ult_hit_clear_attacks(e);
                ult_change_motion(w, e, lk, lx->frame, 1.0F);
                x->co_mode = CO_ATTACK;
                x->co_timer = 1;
                x->pk_material[4] = 1;
                x->co_src = lx->motion;
            }
            goto starbits;
        }
        if (!x->motion_ended) goto starbits;
    free_end:
        ult_hit_clear_attacks(e);
        x->co_mode = CO_FREE;
        x->pk_material[4] = 0;
        x->co_vel[0] = x->co_vel[1] = 0.0F;
        free_wait(w, e, lead->posture.pos.x, (f32)lead->posture.facing, FREE_WAIT_FIRST);
        goto starbits;
    }
    {
        u64 lk = motion_kind(w, lead);
        bool throw_ = lx->status == UST_SPECIAL_N && (lk == H("special_n") || lk == H("special_air_n"));
        bool charge = lx->status == UST_SPECIAL_N && !throw_;
        // (with her statuses interpreted the throw is the command of her SHOOT status, ult_tico_command; the hand port's single SPECIAL_N status throws by its motion, as before)
        bool shot = throw_ && x->co_src != lx->motion && !ult_lua_has(w, lead, UST_SPECIAL_N);
        if (shot) {
            // Luma Shot: by her charge (the template's, ult_ft_tmpl.c sf[2])
            f32 c = lx->sf[2] < 0.0F ? 0.0F : lx->sf[2] > 1.0F ? 1.0F : lx->sf[2];
            f32 sp = tp(w, e, "special_n_speed_min") + c * (tp(w, e, "special_n_speed_max") - tp(w, e, "special_n_speed_min"));
            x->co_shot[0] = sp;
            x->co_shot[1] = tp(w, e, "special_n_decel_min") + c * (tp(w, e, "special_n_decel_max") - tp(w, e, "special_n_decel_min"));
            x->co_shot[2] = tp(w, e, "special_n_frame_min") + c * (tp(w, e, "special_n_frame_max") - tp(w, e, "special_n_frame_min"));
            x->co_vel[0] = sp * (f32)lead->posture.facing;
            x->co_vel[1] = 0.0F;
            e->posture.facing = lead->posture.facing;
            x->co_mode = CO_SHOT;
            x->co_timer = 0;
            x->co_src = lx->motion;
            play(w, e, "special_n_fly", 0.0F);
            return;
        }
        // following, it turns by its own turn when she faces away (follow_turn: her turn is taken in her collide, after its move, so its count starts here)
        if (x->co_mode == CO_FOLLOW && !charge && !throw_ && !mirrored(lk) && (x->TICO_TURN || lead->posture.facing != e->posture.facing)) {
            if (!x->TICO_TURN) x->TICO_TURN = 1;
        } else {
            x->TICO_TURN = 0;
            e->posture.facing = lead->posture.facing;
        }
        if (charge) {
            x->co_mode = CO_CHARGE;
            x->co_src = -1;
            play(w, e, "special_n_charge", 0.0F);
        } else if (throw_) {
            // (back from the flight while she finishes the throw)
            x->co_mode = CO_FOLLOW;
            play(w, e, follow_motion(lead), 0.0F);
        } else if (mirrored(lk) && !(x->co_src == lx->motion && ((x->co_mode == CO_ATTACK && x->motion_ended) || x->co_mode == CO_FOLLOW))) {   // (its own clip's end ends its attack, whatever hers does: sp_rosetta_nrm_fsmash 519, claim ult.w54a.luma-clip-end)
            // her attack from her frame (again when she starts it over)
            if (x->co_src != lx->motion || x->co_mode != CO_ATTACK || (lx->frame < x->frame && lx->frame <= 1.0F)) {
                x->attack_instance++;
                x->co_timer = 1;
                ult_hit_clear_attacks(e);
                ult_change_motion(w, e, lk, lx->frame, 1.0F);
            }
            x->co_src = lx->motion;
            x->co_mode = CO_ATTACK;
        } else if (in_entry(w, e) && !x->motion_ended && !x->motion_looped) {
            // (its entry clip plays out first)
        } else if (x->co_mode != CO_ATTACK || x->motion_ended || x->motion < 0) {
            bool was_attack = x->co_mode == CO_ATTACK;
            if (was_attack) x->co_vel[0] = x->co_vel[1] = x->co_shot[2] = 0.0F;   // (the follow status starts with no speed, the attack's last clip step already taken: sp_rosetta_nrm_dashatk 463, speeds 0, 0.15 .. )
            bool own_end = (x->co_mode == CO_FOLLOW || x->motion_ended) && mirrored(lk) && x->co_src == lx->motion;   // (its clip ended under her still-running attack: it stays out of the attack until hers changes)
            if (x->co_mode == CO_ATTACK) ult_hit_clear_attacks(e);
            x->co_mode = CO_FOLLOW;
            x->co_src = own_end ? lx->motion : -1;
            // the plain follow clip after an attack: while she still moves it is follow_walk, played for its first 12 frames (pk_material[3]; the clip is 36 long, the game's Luma goes back to follow_wait_1 at 12), whatever she does meanwhile (sp_rosetta_nrm_dashatk 463 .. 474: her
            // dash attack slides 0.03 a tick; follow_wait_1 after the clip; claim ult.w54a.luma-after-attack-walk)
            const char *nm = x->TICO_TURN >= TICO_TURNING ? "follow_turn" : follow_motion(lead);
            bool plain = !strcmp(nm, "follow_wait_1");
            if (plain && x->pk_material[3] && x->frame < 12.0F && motion_kind(w, e) == H("follow_walk")) nm = "follow_walk";
            else if (plain && was_attack && sm_absf(lead->posture.pos.x - lead->posture.pos_prev.x) > 0.01F) nm = "follow_walk", x->pk_material[3] = 1;
            else x->pk_material[3] = 0;
            play(w, e, nm, 0.0F);
        }
    }
starbits:
    // Star Bits (SPECIAL_S 477, claim ult.rosetta.starbits): the Luma's special_s motion raises its SHOOT flag at frame 9 and goes on every special_s_interval_frame frames for three stars; each star is made at
    // the Luma with a random offset and the angle special_s_random_angle either side of the facing (ult_article_starbit). co_shot[0] / [1] hold the last frame made and the status it was in.
    if (x->co_mode == CO_ATTACK && lead->kind == SM_KIND_FIGHTER && ult_cext(lead)->status == 477) {
        const UltExt *sx = ult_cext(lead);
        s32 f = (s32)sx->frame, iv = (s32)tp(w, e, "special_s_interval_frame");
        if (iv > 0 && f >= 9 && f <= 9 + 2 * iv && (f - 9) % iv == 0 && !(x->co_shot[1] == (f32)sx->status_serial && x->co_shot[0] == (f32)f)) {
            x->co_shot[0] = (f32)f;
            x->co_shot[1] = (f32)sx->status_serial;
            ult_article_starbit(w, lead, e->posture.pos, (f32)lead->posture.facing, tp(w, e, "special_s_random_angle"));
        }
    }
    x->motion_changed = 0;   // (the motion it began here shows frame 0 now and advances at its next tick: the motion update that follows a change skips its step, and that was this tick's)
}

// The follow target relative to Rosalina: 5.0 in front while she waits (or charges Luma Shot), 6.7 otherwise, 5.4 up (fitted on sp_rosetta_*: the settled places, claim ult.w53a.luma-place)
// While she dashes and runs the height eases down to 1.8 along a smoothstep over 16 ticks (the dash's start: sp_rosetta_nrm_dair 381 .. 397 match to 1e-8); when she brakes it comes back at 1.2 a tick.
// While she crouches it eases down by 4.9 over 6 ticks and comes back at 0.5 a tick (sp_rosetta_luma_follow 801 .. 870, R4-LUMA: within 0.09; claim ult.tico.follow-crouch).
// The drop (units x 1000) and the ticks into the descent are kept in the Luma's unused Steve fields pk_material[1], [0] (UltExt is full), the crouch's family in pk_dig_len (TICO_CROUCHED).
static bool crouched(s32 s) { return s >= UST_SQUAT && s <= UST_SQUAT_B; }

static void follow_target(Entity *e, s32 s, s32 seen, f32 *ox, f32 *oy)
{
    UltExt *x = ult_ext(e);
    (void)seen;
    // the front distance: 6.7 at once, back to 5.0 in 6 ticks while she waits (sp_rosetta_nrm_dair 123 .. 129); pk_material[2] holds it above 5.0, x 1000
    f32 fx = 5.0F + (f32)x->pk_material[2] * 0.001F;
    if (s == 0 || s == 41 || s == 42 || s == 50 || s == 182) fx = fx - 1.7F / 6.0F > 5.0F ? fx - 1.7F / 6.0F : 5.0F;
    else fx = 6.7F;
    x->pk_material[2] = (s16)((fx - 5.0F) * 1000.0F + 0.5F);
    *ox = fx;
    f32 drop = (f32)x->pk_material[1] * 0.001F;
    if (s == 3 || s == 4 || s == 7) {   // (her dash, run and turn dash: sp_rosetta_nrm_usmash_dsmash_ftilt 1179 .., after its turn's delay)
        if (x->TICO_CROUCHED) x->TICO_CROUCHED = 0, x->pk_material[0] = 0;
        if (x->pk_material[0] < 16) x->pk_material[0]++;
        f32 u = (f32)x->pk_material[0] / 16.0F;
        drop = 3.6F * (3.0F * u * u - 2.0F * u * u * u);
    } else if (crouched(s)) {
        if (!x->TICO_CROUCHED) x->TICO_CROUCHED = 1, x->pk_material[0] = 0;
        if (x->pk_material[0] < 6) x->pk_material[0]++;
        f32 u = (f32)x->pk_material[0] / 6.0F, d = 4.9F * (3.0F * u * u - 2.0F * u * u * u);
        if (d > drop) drop = d;
    } else {
        x->pk_material[0] = 0;
        f32 back = x->TICO_CROUCHED ? 0.5F : 1.2F;
        drop = drop > back ? drop - back : 0.0F;
        if (drop == 0.0F) x->TICO_CROUCHED = 0;
    }
    x->pk_material[1] = (s16)(drop * 1000.0F + 0.5F);
    *oy = 5.4F - drop;
}

// The follow law (sm_companion_follow_law, the weapon kinetic update's follow types: claim ult.w53a.luma-follow) toward follow_target on `side` (her facing; the Luma's own
// while it has not turned yet: follow_turn), at param_tico's accel and limit times the damage factor: below follow_damage_speed_percent of its hp left, follow_damage_speed_mul
static void follow_law(World *w, Entity *e, const Entity *lead, s32 seen, f32 accel, f32 limit, s32 side)
{
    UltExt *x = ult_ext(e);
    f32 ox, oy;
    if (x->co_mode == CO_FOLLOW && x->TICO_TURN > 0 && x->TICO_TURN <= (s32)tp(w, e, "turn_delay_frame") + 1)   // (its turn's delay: the target held where it was, the front at 5.0 through her turn dash, sp_rosetta_nrm_usmash_dsmash_ftilt 1173 .. 1178)
        ox = 5.0F + (f32)x->pk_material[2] * 0.001F, oy = 5.4F - (f32)x->pk_material[1] * 0.001F;
    else follow_target(e, ult_cext(lead)->status, seen, &ox, &oy);
    f32 hp = tp(w, e, "hp"), pct = e->fighter.percent / hp * 100.0F, fdp = tp(w, e, "follow_damage_speed_percent");
    f32 df = 100.0F - pct >= fdp ? 1.0F : (100.0F - pct) / fdp + (1.0F - (100.0F - pct) / fdp) * tp(w, e, "follow_damage_speed_mul");
    SmFollowLaw p = { accel, limit, tp(w, e, "follow_limit_speed_range"), tp(w, e, "follow_sync_speed_range"), tp(w, e, "follow_speed"), df };
    sm_companion_follow_law(lead, e, ox, oy, side, &p, &x->co_shot[2], x->co_vel);
}

// Its turn (claim ult.tico.follow-turn; sp_rosetta_luma_follow 511 .. 529, R4-LUMA): when she faces away from it, it keeps following on its own side for turn_delay_frame + 1
// ticks, follows on hers for two (the second also starts FOLLOW_TURN), then the follow_turn clip carries it across by its Trans step, with her displacement and no
// law, its height held; the clip's last step is taken in the tick it faces her way again. Returns true when the turn moved it this tick.
static bool follow_turn(World *w, Entity *e, const Entity *lead, s32 seen)
{
    UltExt *x = ult_ext(e);
    if (x->TICO_TURN >= TICO_TURNING) {
        s32 m = ult_motion_index(ult_char(w, e), H("follow_turn"));
        const UltMotionDef *md = ult_motion_def(w, e, m);
        s32 f = x->TICO_TURN - TICO_TURNING + 1;
        f32 end = md && md->end > 0.0F ? md->end : 11.0F;
        Vec3 t1 = ult_trans_at(w, e, m, (f32)f), t0 = f > 1 ? ult_trans_at(w, e, m, (f32)(f - 1)) : v3(0.0F, 0.0F, 0.0F);   // (its first step from 0: the clip's frame 0 is 0.41 off)
        x->co_vel[0] = lead->posture.pos.x - lead->posture.pos_prev.x + (t1.z - t0.z) * (f32)e->posture.facing;
        x->co_vel[1] = 0.0F;
        e->posture.pos.x += x->co_vel[0];
        x->TICO_TURN++;
        if ((f32)f >= end) x->TICO_TURN = 0, e->posture.facing = lead->posture.facing, x->pk_material[2] = 0;   // (its front is 5.0 at once after the turn: 530 .. 540 ease to 5.0 by the law alone)
        x->co_vel[0] = 0.0F;   // (the game's record shows no speed through the turn)
        return true;
    }
    if (lead->posture.facing == e->posture.facing || x->co_mode != CO_FOLLOW) {
        x->TICO_TURN = 0;
        return false;
    }
    s32 delay = (s32)tp(w, e, "turn_delay_frame") + 1;
    x->TICO_TURN++;
    follow_law(w, e, lead, seen, tp(w, e, "follow_accel"), tp(w, e, "follow_limit_speed"), x->TICO_TURN <= delay ? e->posture.facing : lead->posture.facing);
    e->posture.pos.x += x->co_vel[0];
    e->posture.pos.y += x->co_vel[1];
    // (her turn dash, or any other turn of hers that is not TURN: no clip; it follows on her side by the law, facing its old way for 8 more
    // ticks, sp_rosetta_nrm_usmash_dsmash_ftilt 1179 .. 1186: fitted on that one record, claim ult.tico.follow-turn)
    if (x->TICO_TURN >= delay + 2 && seen != UST_TURN) {
        if (x->TICO_TURN >= delay + 9) x->TICO_TURN = 0, e->posture.facing = lead->posture.facing;
        return true;
    }
    if (x->TICO_TURN >= delay + 2) {
        x->TICO_TURN = TICO_TURNING;
        play(w, e, "follow_turn", 0.0F);
        x->co_vel[0] = x->co_vel[1] = 0.0F;
    }
    return true;
}

// Its place through its entrance (status ENTRY, the entry_l / entry_r clip's 119 frames): in front of her and up, by the clip's frame. The game's path is the follow law
// chasing a target this does not know (not the clip's Trans: fitted, 2.4 off), the same in every recording, so it is the record itself (sp_rosetta_* from 4 to 122,
// facing left; mirrored when she faces right: claim ult.tico.entry-path)
static const f32 kEntryPath[][2] = {
    { 6.7000F, 5.4000F }, { 6.5501F, 5.4040F }, { 6.2502F, 5.4126F }, { 5.8004F, 5.4266F }, { 5.2008F, 5.4474F }, { 4.4513F, 5.4763F },
    { 3.5522F, 5.5157F }, { 2.5035F, 5.5691F }, { 1.3058F, 5.6424F }, { 0.3104F, 5.7196F }, { -0.3455F, 5.7906F }, { -0.6882F, 5.8560F },
    { -0.7479F, 5.9161F }, { -0.5735F, 5.9715F }, { -0.2441F, 6.0205F }, { 0.2108F, 6.0674F }, { 0.7449F, 6.1107F }, { 1.3299F, 6.1504F },
    { 1.9413F, 6.1870F }, { 2.5582F, 6.2207F }, { 3.1626F, 6.2516F }, { 3.7397F, 6.2801F }, { 4.2774F, 6.3063F }, { 4.7616F, 6.3304F },
    { 5.1797F, 6.3526F }, { 5.5260F, 6.3730F }, { 5.8007F, 6.3918F }, { 6.0101F, 6.4091F }, { 6.1513F, 6.4249F }, { 6.2290F, 6.4396F },
    { 6.2766F, 6.4530F }, { 6.3204F, 6.4654F }, { 6.3607F, 6.4768F }, { 6.3977F, 6.4872F }, { 6.4318F, 6.4969F }, { 6.4632F, 6.5057F },
    { 6.4920F, 6.5139F }, { 6.5186F, 6.5214F }, { 6.5430F, 6.5283F }, { 6.5654F, 6.5347F }, { 6.5861F, 6.5405F }, { 6.6051F, 6.5459F },
    { 6.6226F, 6.5508F }, { 6.6387F, 6.5554F }, { 6.6535F, 6.5595F }, { 6.6671F, 6.5634F }, { 6.6797F, 6.5669F }, { 6.6912F, 6.5702F },
    { 6.7018F, 6.5732F }, { 6.7116F, 6.5760F }, { 6.7212F, 6.5787F }, { 6.7308F, 6.5814F }, { 6.7404F, 6.5841F }, { 6.7501F, 6.5868F },
    { 6.7597F, 6.5896F }, { 6.7693F, 6.5923F }, { 6.7789F, 6.5950F }, { 6.7886F, 6.5977F }, { 6.7986F, 6.5977F }, { 6.8086F, 6.5977F },
    { 6.8186F, 6.5977F }, { 6.8186F, 6.5977F }, { 6.8186F, 6.5977F }, { 6.8186F, 6.5977F }, { 6.8186F, 6.5977F }, { 6.8186F, 6.5977F },
    { 6.8186F, 6.5977F }, { 6.8186F, 6.5977F }, { 6.8186F, 6.5977F }, { 6.8186F, 6.5977F }, { 6.8186F, 6.5977F }, { 6.8186F, 6.5977F },
    { 6.8186F, 6.5977F }, { 6.8186F, 6.5977F }, { 6.8186F, 6.5977F }, { 6.8186F, 6.5977F }, { 6.8186F, 6.5977F }, { 6.8186F, 6.5977F },
    { 6.8186F, 6.5977F }, { 6.8186F, 6.5977F }, { 6.8186F, 6.5977F }, { 6.8186F, 6.5977F }, { 6.8186F, 6.5977F }, { 6.8186F, 6.5977F },
    { 6.8186F, 6.5977F }, { 6.8186F, 6.5977F }, { 6.8186F, 6.5977F }, { 6.8186F, 6.5977F }, { 6.8186F, 6.5977F }, { 6.8186F, 6.5977F },
    { 6.8186F, 6.5977F }, { 6.8186F, 6.5877F }, { 6.8186F, 6.5777F }, { 6.8168F, 6.5592F }, { 6.8139F, 6.5291F }, { 6.8097F, 6.4871F },
    { 6.8045F, 6.4341F }, { 6.7982F, 6.3723F }, { 6.7914F, 6.3045F }, { 6.7844F, 6.2349F }, { 6.7776F, 6.1681F }, { 6.7714F, 6.1066F },
    { 6.7657F, 6.0501F }, { 6.7604F, 5.9981F }, { 6.7556F, 5.9503F }, { 6.7512F, 5.9062F }, { 6.7471F, 5.8657F }, { 6.7433F, 5.8285F },
    { 6.7398F, 5.7942F }, { 6.7367F, 5.7627F }, { 6.7337F, 5.7336F }, { 6.7310F, 5.7070F }, { 6.7285F, 5.6824F }, { 6.7263F, 5.6598F },
    { 6.7242F, 5.6390F }, { 6.7222F, 5.6199F }, { 6.7204F, 5.6023F }, { 6.7188F, 5.5861F }, { 6.7173F, 5.5712F },
};

void ult_tico_move(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (w->tick < 3) return;   // (it appears at record 4, the game's first of it: the step of record r runs with w->tick r - 1)
    ult_tico_act(w, e);   // (its frame follows hers within the tick: the game's Luma reads her status and motion of the same tick)
    if (x->stopped) return;
    const Entity *lead = player_active(w, e->fighter.port);
    s32 seen = x->prev_status;   // her status of the tick before (the descent's return starts a tick after she leaves the run)
    if (lead && lead != e && lead->kind == SM_KIND_FIGHTER) x->prev_status = ult_cext(lead)->status;
    if (lead && lead != e && lead->kind == SM_KIND_FIGHTER && x->co_mode != CO_FOLLOW) x->TICO_TURN = 0;
    if (lead && lead != e && lead->kind == SM_KIND_FIGHTER && x->co_mode == CO_FOLLOW && in_entry(w, e) && !x->motion_ended) {
        // its entrance's path (kEntryPath, by the clip's frame), then the law from where it ends
        s32 f = (s32)x->frame, n = (s32)SM_ARRAY_COUNT(kEntryPath);
        f = f < 0 ? 0 : f >= n ? n - 1 : f;
        Vec3 p0 = e->posture.pos;
        e->posture.pos.x = lead->posture.pos.x + kEntryPath[f][0] * (f32)lead->posture.facing;
        e->posture.pos.y = lead->posture.pos.y + kEntryPath[f][1];
        x->co_vel[0] = e->posture.pos.x - p0.x, x->co_vel[1] = e->posture.pos.y - p0.y;
        x->co_shot[2] = sm_sqrtf(x->co_vel[0] * x->co_vel[0] + x->co_vel[1] * x->co_vel[1]);   // (the law's last speed, for the tick it takes over)
        return;
    }
    if (lead && lead != e && lead->kind == SM_KIND_FIGHTER && x->co_mode == CO_FOLLOW) {
        s32 ls = ult_cext(lead)->status;
        if (ls == UST_GUARD || seen == UST_GUARD) {   // FOLLOW_GUARD: it holds still while she shields, and in the tick she lets go (sp_rosetta_luma_follow 878 .. 911; claim ult.tico.follow-guard)
            x->co_vel[0] = x->co_vel[1] = 0.0F;
            x->TICO_TURN = 0;
            return;
        }
        if (follow_turn(w, e, lead, seen)) return;
    }
    if (lead && lead != e && lead->kind == SM_KIND_FIGHTER && (x->co_mode == CO_FOLLOW || x->co_mode == CO_CHARGE)) {
        follow_law(w, e, lead, seen, tp(w, e, "follow_accel"), tp(w, e, "follow_limit_speed"), lead->posture.facing);
        e->posture.pos.x += x->co_vel[0];
        e->posture.pos.y += x->co_vel[1];
        return;
    }
    if (lead && lead != e && lead->kind == SM_KIND_FIGHTER && x->co_mode == CO_ATTACK) {
        {   // (the follow target's ease and drop run through her attacks too: the dash's 3.6 drop is gone by the attack's end, sp_rosetta_nrm_dashatk 464; claim ult.w54a.luma-target-in-attack)
            f32 ox, oy;
            follow_target(e, ult_cext(lead)->status, seen, &ox, &oy);
        }
        // ref: the attack statuses' kinetic types WEAPON_KT_ROSETTA_TICO_MOTION_TRANS (33 ground: the energy holds the add-speed work floats, nothing in practice) and _FOLLOW / the air type 34 (main+0x34e9ba0
        // case 1: the parent's speed), plus the motion energy, the clip's Trans step (claim ult.w53a.luma-attack-move; the dash attack's 404 .. 406 are the clip's step alone)
        f32 a[2] = { 0.0F, 0.0F }, sc = ult_fp(w, e, "scale");
        u64 mk = motion_kind(w, e);
        s32 ls = ult_cext(lead)->status;
        if (!x->pk_material[4] && (ls == UST_ATTACK_S4_START || ls == UST_ATTACK_S4_HOLD || ls == UST_ATTACK_HI4_START || ls == UST_ATTACK_HI4_HOLD || ls == UST_ATTACK_LW4_START || ls == UST_ATTACK_LW4_HOLD)) {
            // ATTACK_4_START / _HOLD (status 13 / 14, kinetic FOLLOW): the follow law at the smash's own accel and limit (param_tico attack_s4_start_*, attack_hi4_start_*; the down smash's are the plain follow's)
            bool s4 = ls == UST_ATTACK_S4_START || ls == UST_ATTACK_S4_HOLD, hi = ls == UST_ATTACK_HI4_START || ls == UST_ATTACK_HI4_HOLD;
            follow_law(w, e, lead, x->prev_status, s4 ? tp(w, e, "attack_s4_start_accel") : hi ? tp(w, e, "attack_hi4_start_accel") : tp(w, e, "follow_accel"),
                       s4 ? tp(w, e, "attack_s4_start_limit_speed") : hi ? tp(w, e, "attack_hi4_start_limit_speed") : tp(w, e, "follow_limit_speed"), lead->posture.facing);
            e->posture.pos.x += x->co_vel[0];
            e->posture.pos.y += x->co_vel[1];
            return;
        }
        if (!x->pk_material[4] && (mk == H("attack_air_n") || mk == H("attack_air_f") || mk == H("attack_air_b") || mk == H("attack_air_hi") || mk == H("attack_air_lw")))
            a[0] = lead->posture.pos.x - lead->posture.pos_prev.x, a[1] = lead->posture.pos.y - lead->posture.pos_prev.y;
        x->co_vel[0] = a[0] + x->trans_delta.z * (f32)e->posture.facing * sc;
        x->co_vel[1] = a[1] + x->trans_delta.y * sc;
        e->posture.pos.x += x->co_vel[0];
        e->posture.pos.y += x->co_vel[1];
        return;
    }
    switch (x->co_mode) {
    case CO_HURT: {
        SmLaunchParams lp = { tp(w, e, "free_damage_air_brake"), tp(w, e, "free_air_gravity"), tp(w, e, "free_air_limit_gravity") };
        sm_companion_launched(x->co_vel, &lp);
        break;
    }
    case CO_SHOT:
        x->co_vel[0] = sm_approach(x->co_vel[0], 0.0F, x->co_shot[1]);
        x->co_vel[1] = 0.0F;
        break;
    case CO_FREE:   // FREE_FALL: free_air_gravity a frame to free_air_limit_gravity (397 .. 405: -0.06, -0.12 ..); the end stands still; on the floor its own moves (free_step)
        if (x->co_timer >= FR_WAIT && lead && lead != e && lead->kind == SM_KIND_FIGHTER) {
            x->co_vel[1] = 0.0F;
            free_step(w, e, lead);
            return;
        }
        x->co_vel[0] = 0.0F;
        if (x->co_timer == 1) {
            x->co_vel[1] -= tp(w, e, "free_air_gravity");
            if (x->co_vel[1] < -tp(w, e, "free_air_limit_gravity")) x->co_vel[1] = -tp(w, e, "free_air_limit_gravity");
        } else {
            x->co_vel[1] = 0.0F;
        }
        break;
    default:
        if (!lead || lead == e || lead->kind != SM_KIND_FIGHTER) {
            x->co_vel[0] = sm_approach(x->co_vel[0], 0.0F, 0.1F);
            break;
        }
        SmFollowParams fp = { SM_TICO_FRONT, tp(w, e, "follow_accel"), tp(w, e, "follow_limit_speed"), tp(w, e, "follow_limit_speed_range"),
                              tp(w, e, "follow_catch_speed_mul") };
        sm_companion_follow(lead, e, x->co_vel, &fp);
        break;
    }
    e->posture.pos.x += x->co_vel[0];
    e->posture.pos.y += x->co_vel[1];
}

void ult_tico_collide(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (w->tick < 3) return;
    if (x->stopped) return;
    s32 mode0 = x->co_mode;
    lead_step(w, e);
    const Entity *lead = player_active(w, e->fighter.port);
    if (x->co_mode == CO_ATTACK && mode0 != CO_ATTACK && lead && lead->situation != SM_GROUND) {
        // the tick her air attack begins it moves with her (the status's init: its speed is hers, and shows none): sp_rosetta_nrm_dair 458, both 0.498 over and 1.147 up; her ground attacks
        // start with the follow step of the tick (the ground ones' velocity shows it: sp_rosetta_nrm_dashatk 403, _dtilt_jab 449, _fsmash 445)
        e->posture.pos.x += lead->posture.pos.x - lead->posture.pos_prev.x - (e->posture.pos.x - e->posture.pos_prev.x);
        e->posture.pos.y += lead->posture.pos.y - lead->posture.pos_prev.y - (e->posture.pos.y - e->posture.pos_prev.y);
        x->co_vel[0] = x->co_vel[1] = 0.0F;
    }
    if (x->co_mode == CO_ATTACK && x->pk_material[4]) return;   // (a free Luma's attack keeps its place on the floor)
    if (x->co_mode == CO_FOLLOW || x->co_mode == CO_CHARGE || x->co_mode == CO_ATTACK) {   // (it floats || x->co_mode == CO_CHARGE || x->co_mode == CO_ATTACK) {   // (it floats: GC_AIR, no floor in the follow statuses)
        if (e->situation != SM_AIR) ult_set_situation(w, e, SM_AIR);
        return;
    }
    if (x->co_mode == CO_FREE) {   // the fall ends SM_TICO_FREE_FLOOR over the floor: FREE_WAIT from there (406)
        f32 d;
        if (x->co_timer == 1 && x->co_vel[1] <= 0.0F && env_floor_below(w, (Vec2){ e->posture.pos.x, e->posture.pos_prev.y }, &d) >= 0 &&
            e->posture.pos.y <= e->posture.pos_prev.y + d + SM_TICO_FREE_FLOOR) {
            e->posture.pos.y = e->posture.pos_prev.y + d + SM_TICO_FREE_FLOOR;
            x->co_vel[1] = 0.0F;
            if (e->situation != SM_GROUND) ult_set_situation(w, e, SM_GROUND);
            if (lead && lead != e && lead->kind == SM_KIND_FIGHTER) free_settle(w, e, lead, false);   // (on to its target in the landing's tick: sp_rosetta_luma_long 406)
            else free_wait(w, e, e->posture.pos.x, (f32)e->posture.facing, FREE_WAIT_FIRST);
        } else if (x->co_timer < 2 && e->situation != SM_AIR) {
            ult_set_situation(w, e, SM_AIR);
        }
        return;
    }
    s32 sit = sm_companion_floor(w, e, x->co_vel);
    if (sit >= 0 && (Situation)sit != e->situation) ult_set_situation(w, e, (Situation)sit);
}

// Rosalina's SPECIAL_N pre asks whether her Luma is with her: not while it is free (the answer false sends her to SPECIAL_N_RETURN, 483, which calls it back; claim ult.tico.free)
bool ult_tico_with(const World *w, const Entity *lead)
{
    for (u32 i = 0; i < 4; i++) {
        const Entity *b = player_body((World *)w, lead->fighter.port, i);
        if (b && b != lead && ult_is_tico(w, b) && b->kind == SM_KIND_FIGHTER) return ult_cext(b)->co_mode != CO_FREE && !ult_cext(b)->pk_material[4];
    }
    return true;
}

// SPECIAL_N_RETURN: the free Luma comes back to her (it follows again; the game's way back, its WARP status at param_tico warp_speed, is not modelled: divergence ult.tico.approx)
void ult_tico_recall(World *w, Entity *lead)
{
    for (u32 i = 0; i < 4; i++) {
        Entity *b = player_body(w, lead->fighter.port, i);
        if (!b || b == lead || !ult_is_tico(w, b) || b->kind != SM_KIND_FIGHTER) continue;
        UltExt *x = ult_ext(b);
        if (x->co_mode != CO_FREE && !x->pk_material[4]) return;
        x->pk_material[4] = 0;
        ult_hit_clear_attacks(b);
        x->co_mode = CO_FOLLOW;
        x->co_timer = 1;
        x->co_src = -1;
        x->co_vel[0] = x->co_vel[1] = x->co_shot[2] = 0.0F;
        x->pk_material[5] = x->pk_material[6] = 0;
        play(w, b, follow_motion(lead), 0.0F);
        return;
    }
}

// --- the trace: the Luma is an item of the game's record (kind 230, id 1000, listed first) ---------------------------------------------------------------------------------------------------

bool ult_tico_listed(const World *w)
{
    if (w->tick < 5) return false;   // (the game's first record of it is tick 4)
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *e = &w->entities[i];
        if (e->kind == SM_KIND_FIGHTER && e->fighter.role == SM_BODY_COMPANION && ult_is_tico(w, e)) return true;
    }
    return false;
}

// The game's status number of the Luma's current motion (its own status table: 7 ATTACK .. 15 ATTACK_4, 23 FOLLOW, 42 .. 49 the specials; claim ult.w53a.luma-place)
static s32 trace_status(const World *w, const Entity *e)
{
    const UltExt *x = ult_cext(e);
    u64 k = motion_kind((World *)w, e);
    if (k == H("entry_l") || k == H("entry_r")) return 0;
    if (x->co_mode == CO_ATTACK && (k == H("attack_s4_s") || k == H("attack_s4_hi") || k == H("attack_s4_lw") || k == H("attack_hi4") || k == H("attack_lw4"))) {   // a smash: 13 while hers starts, 14 held, 15 the swing
        const Entity *ld = player_active_c(w, e->fighter.port);
        s32 ls = ld ? ult_cext(ld)->status : -1;
        if (ls == UST_ATTACK_S4_START || ls == UST_ATTACK_HI4_START || ls == UST_ATTACK_LW4_START) return 13;
        if (ls == UST_ATTACK_S4_HOLD || ls == UST_ATTACK_HI4_HOLD || ls == UST_ATTACK_LW4_HOLD) return 14;
    }
    static const struct { const char *n; s32 st; } kT[] = {
        { "attack_11", 7 }, { "attack_12", 7 }, { "attack_13", 7 }, { "attack_100", 8 }, { "attack_100_end", 9 }, { "attack_dash", 10 },
        { "attack_air_n", 11 }, { "attack_air_f", 11 }, { "attack_air_b", 11 }, { "attack_air_hi", 11 }, { "attack_air_lw", 11 },
        { "attack_s3_s", 12 }, { "attack_hi3", 12 }, { "attack_lw3", 12 },
        { "attack_s4_hi", 15 }, { "attack_s4_s", 15 }, { "attack_s4_lw", 15 }, { "attack_hi4", 15 }, { "attack_lw4", 15 },
        { "attack_s4_hold", 14 }, { "attack_hi4_hold", 14 }, { "attack_lw4_hold", 14 },
        { "special_n_charge", 42 }, { "special_n_fly", 43 }, { "special_n_end", 44 }, { "special_s", 45 }, { "special_air_s", 45 },
        { "special_hi_start", 46 }, { "special_hi", 47 }, { "special_hi_end", 48 }, { "special_lw", 49 },
    };
    if (x->co_mode == CO_FREE) return x->co_timer == 0 ? 44 : x->co_timer == 1 ? 34 : x->co_timer == FR_MOVE || x->co_timer == FR_LOITER ? 30 : x->co_timer == FR_BRAKE ? 31 : x->co_timer == FR_TURN ? 36 : 29;   // SPECIAL_N_END, FREE_FALL, FREE_GROUND_MOVE, FREE_BRAKE, FREE_TURN, FREE_WAIT
    if (x->co_mode == CO_ATTACK || x->co_mode == CO_CHARGE || x->co_mode == CO_SHOT || k == H("special_n_end"))
        for (u32 i = 0; i < SM_ARRAY_COUNT(kT); i++)
            if (H(kT[i].n) == k) return kT[i].st;
    return 23;
}

void ult_tico_trace_row(const World *w, FILE *o)
{
    const Entity *e = NULL;
    for (s32 i = 0; i < w->nentities && !e; i++)
        if (w->entities[i].kind == SM_KIND_FIGHTER && w->entities[i].fighter.role == SM_BODY_COMPANION && ult_is_tico(w, &w->entities[i])) e = &w->entities[i];
    if (!e) return;
    const UltExt *x = ult_cext(e);
    const UltChar *c = ult_char(w, e);
    const UltMotionDef *m = ult_motion_def((World *)w, e, x->motion);
    s32 sd = x->elec_stop || x->stop_quiet ? 0 : x->stop_damage;
    s32 lag = sd > x->stop_hit ? sd : x->stop_hit;
    char b0[32], b1[32];
    fprintf(o, "{\"id\":1000,\"kind\":230,\"kind_name\":\"rosetta_tico\",\"owner\":%d,\"state\":%d,\"anim_frame\":%s", e->fighter.port, trace_status(w, e), ult_f32s(x->frame, b0, sizeof b0));
    fprintf(o, ",\"pos\":[%.9g,%.9g,%.9g],\"vel\":[%.9g,%.9g,0.0],\"facing\":%d,\"ground\":%s,\"lifetime\":0,\"hitlag\":%d", e->posture.pos.x, e->posture.pos.y, e->posture.pos.z,
            x->co_vel[0], x->co_vel[1], e->posture.facing, e->situation == SM_GROUND ? "true" : "false", lag);
    fputs(",\"hitboxes\":[", o);
    int n = 0;
    for (u32 i = 0; i < SM_HITBOXES; i++) {
        const Hitbox *hb = &e->hit.hb[i];
        if (hb->state == SM_HB_OFF || hb->state == SM_HB_NEW || x->atk_sleep) continue;
        fprintf(o, "%s{\"id\":%u,\"group\":%u,\"bone\":%llu", n++ ? "," : "", i, hb->group, (unsigned long long)(hb->bone == ULT_BONE_TOP ? H("top") : hb->bone >= 0 && (u32)hb->bone < c->skel.njoints ? c->bone_hash[hb->bone] : 0));
        fprintf(o, ",\"pos\":[%.9g,%.9g,%.9g]", hb->pos.x, hb->pos.y, hb->pos.z);
        Vec3 pp = hb->shape == SM_SHAPE_CAPSULE ? hb->pos : hb->pos_prev;
        fprintf(o, ",\"pos_prev\":[%.9g,%.9g,%.9g]", pp.x, pp.y, pp.z);
        fprintf(o, ",\"size\":%s,\"damage\":%s,\"angle\":%d,\"kbg\":%d,\"bkb\":%d,\"wkb\":%d,\"element\":%llu", ult_f32s(hb->radius, b0, sizeof b0), ult_f32s(hb->damage, b1, sizeof b1),
                hb->angle, (s32)hb->kbg, (s32)hb->bkb, (s32)hb->wkb, (unsigned long long)x->hb_attr[i]);
        fputs(",\"hit\":[", o);
        int k = 0;
        for (u32 r = 0; r < SM_HIT_RECORDS; r++)
            if (hb->rec[r].victim >= 0 && (hb->rec[r].flags & ~SM_REC_CLANK) && !(hb->rec[r].victim < 8 && (x->rec_new[i] >> hb->rec[r].victim & 1)))
                fprintf(o, "%s%d", k++ ? "," : "", w->entities[hb->rec[r].victim].fighter.port);
        fputs("]}", o);
    }
    fprintf(o, "],\"x\":{\"ultimate\":{\"motion\":\"0x%llx\"}}}", (unsigned long long)(m ? m->kind : 0x7fb997a80ull));
}
