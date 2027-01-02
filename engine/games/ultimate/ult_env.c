// ult_env.c — Ultimate's ground correction (GroundModule) on the core resolver.
//
// The fighter's ground shape is its "rhombus", built from bones like Melee's ECB (vl.prc
// map_coll_data); on the flat floor the movement aspect covers only its bottom point matters, and
// that is the fighter's position, so a fixed shape stands in (divergence ult.ecb.fixed-shape). A
// grounded fighter stands 0.01 above its floor line (FD: line y 0.000259508, fighters at
// 0.010259508; EnvRules.floor_offset). The correction runs after the energies move the fighter:
// grounded, the fighter follows its floor, or at its end runs off it (GROUND_CORRECT_KIND_
// GROUND_OTTOTTO: Dash leaves the stage) or stops (GROUND_CLIFF_STOP: cliff_stop below);
// airborne, a floor crossed lands it (the status changes to Landing in the same tick).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ult_env.h"
#include "ult_article.h"
#include "ult_math.h"

#include "ult_sound.h"
#include "ult_status.h"
#include "ult_lua.h"
#include "ult_work.h"
#include "ult_lua_int.h"

static const Diamond kBody = { .top = 16.0F, .bottom = 0.0F, .side_y = 8.0F, .left = -2.0F, .right = 2.0F };

void ult_env_spawn(World *w, Entity *e)
{
    e->coll.diamond = e->coll.diamond_prev = kBody;
    e->coll.floor_line = -1;
    e->coll.ignore_line = -1;
    e->coll.floor_normal = (Vec2){ 0.0F, 1.0F };
    if (world_stage(w)) {
        f32 d;
        s32 line = env_floor_below(w, (Vec2){ e->posture.pos.x, e->posture.pos.y + 1.0F }, &d);
        if (line >= 0 && d < 2.0F) e->coll.floor_line = line;
    }
}

#define ULT_SFH_CAPTURE_LEFT (1u << 26)   // (sflag_hi bit 26: the pull took the held fighter off the floor itself (a grounded fighter in the air); a fighter caught in the air keeps the ordinary landing, sp_samus_grapple_air1 409)
#define ULT_SFH_CAPTURE_AIR (1u << 27)   // (sflag_hi bit 27, cleared by every status change: the pull took the held fighter into the air; STATUS_CAPTURE_PULLED_WORK_FLAG_AIR)

// ref: StatusModule::set_situation_kind — the jumps come back on landing; leaving the ground uses
// the first (the probe: 0 on landing, 1 in Fall after running off and during a jump).
void ult_set_situation(World *w, Entity *e, Situation s)
{
    UltExt *x = ult_ext(e);
    x->sit_none = 0;
    if (e->situation == s) return;
    if (s == SM_AIR && e->situation == SM_GROUND && (x->status == UST_CAPTURE_PULLED || x->status == UST_CAPTURE_WAIT || x->status == UST_CAPTURE_DAMAGE) && x->status_frame >= 1) x->sflag_hi |= ULT_SFH_CAPTURE_LEFT;
    if (s == SM_GROUND && e->situation == SM_AIR) ult_sound_landing(w, e);   // (a REG_LANDING_SE label: cosmetic, an event only)
    e->situation = s;
    // a ledge caught: no collision step runs while it hangs and climbs, so the walls and ceilings the last air step met would stay this
    // tick's contacts until the next step (GroundModule::is_touch reads them): a CPU's dash out of its climb read the stage's face it had
    // jumped into before the catch and went to STOP_WALL (0x6C), which no code runs (fuzz, stuck_status 108 of Ness, Sheik, Incineroar, Terry)
    if (s == SM_LEDGE) {
        const u32 side = SM_COLL_LWALL | SM_COLL_RWALL | SM_COLL_LWALL_HUG | SM_COLL_RWALL_HUG | SM_COLL_CEIL | SM_COLL_CEIL_HUG | SM_COLL_CEIL_HEAVY;
        e->coll.mask_curr &= ~side;
        e->coll.mask_stat &= ~side;
    }
    // the ground and a ledge give the air dodge back (FLAG_DISABLE_ESCAPE_AIR off; claim ult.escape-air.once)
    if (s == SM_GROUND || s == SM_LEDGE) ult_escape_air_restore(e);
    // Ivysaur's air Vine Whip hops once per air time (lua2cpp_pfushigisou SPECIAL_HI main: param_special_hi air_hi_speed_y on the gravity energy unless
    // IW_FLAG_SPECIAL_AIR_HI_HOP 0x200000E0, which it raises); no lua clears the flag, the game gives the hop back on the ground and at a ledge as the air dodge.
    // Kept, the second recovery of a match had no hop and fell short of the ledge (playtest 2026-12-19, 153047_ultimate_ivysaur-fox note 1; claim ult.pfushigisou.vine-hop)
    if ((s == SM_GROUND || s == SM_LEDGE) && !strcmp(ult_char(w, e)->base.name, "pfushigisou")) (void)ult_wk_set_flag(x, 0x200000E0u, false);
    if (s == SM_GROUND) ult_air_time_landed(w, e);
    if (s == SM_GROUND && x->status == UST_CAPTURE_CUT && x->kinetic_type == 0) {
        // a fighter cut loose in the air (Donkey Kong's cargo) falls on the control energy until it lands; the landing hands its speed to the cut's stop energy (sp_donkey_cargo_mash 476: control
        // -0.945 becomes stop -0.945, claim ult.dk.cargo-cut)
        f32 cs = x->en[ULT_KE_CONTROL].speed[0];
        ult_change_kinetic(w, e, 50);
        x->en[ULT_KE_STOP].speed[0] = cs;
        x->en[ULT_KE_STOP].brake[0] = ult_fp(w, e, "ground_brake");   // (0.115 a tick: the plain ground brake, not the cut's doubled one)
    }
    if (s == SM_GROUND) {
        if (!((x->status == 488 || x->status == 490) && !strcmp(ult_char(w, e)->base.name, "sonic"))) x->jump_count = 0;   // (the Spin Dash's charge and dash keep the count through a landing; the dash's end gives it back: sp_sonic_spindash_air 342, claim ult.sonic.spindash-speed)
        e->coll.ignore_line = -1;   // a floor Pass passed counts again
        // the ground restores the ledge catches (CLIFF_COUNT, FLAG_CLIFF_XLU; claim ult.cliff.regrab)
        x->cliff_count = 0;
        ult_iflag_set(x, ULT_IF_CLIFF_XLU, true);
        x->air_frame = 0;
        x->mini_jump = 0;
        // Greninja's Hydro Pump is spent for the air until the ground is touched (FIGHTER_GEKKOUGA_INSTANCE_WORK_ID_FLAG_SPECIAL_HI_IS_DISABLE 0x200000EB: the lifted lua clears it in LANDING only, but the game gives
        // it back at any landing: the up special after a ground one and a jump works, sp_gekkouga_hydro 587; claim ult.gekkouga.hi-reset)
        if (!strcmp(ult_char(w, e)->base.name, "gekkouga")) (void)ult_wk_set_flag(x, 0x200000EBu, false);
    } else if (s == SM_AIR) {
        // (Sonic's jumps out of the Spin Dash's / Spin Charge's roll (SPIN_JUMP 494) and out of the Spin Dash's charge (SPECIAL_S_HOLD_JUMP 489) use no jump: jumps_used stays 0 through them and
        // what follows, sp_sonic_spinjump_lw 317 .. 472, sp_sonic_spinjump_hold 321 ..; claim ult.sonic.spin-jump)
        if (x->jump_count < 1 && !((x->status == 0x1EE || x->status == 0x1E9) && !strcmp(ult_char(w, e)->base.name, "sonic"))) x->jump_count = 1;
        x->speed_y_stable_frame = 0;
    }
}


// The end of the floor the fighter stands on, in the direction `dir` (±1), following the floor
// lines linked at that end (FD's main floor is three lines: the ledge pieces and the middle).
static bool floor_end(const World *w, const Entity *e, s32 dir, f32 *x_end)
{
    const Stage *st = world_stage(w);
    s32 line = e->coll.floor_line;
    if (!st || line < 0) return false;
    for (int guard = 0; guard < 64; guard++) {
        s32 nx = dir > 0 ? st->lines[line].next : st->lines[line].prev;
        if (nx < 0 || st->lines[nx].kind != SM_LINE_FLOOR) break;
        line = nx;
    }
    Vec2 p;
    if (!(dir > 0 ? env_floor_edge_r(w, line, &p) : env_floor_edge_l(w, line, &p))) return false;
    *x_end = p.x;
    return true;
}

// Fitted (claim ult.ground.ottotto-reach, 40c): a fighter standing the 0.96 inset from the end (a landing or a special's end at the edge,
// sp_fox_air 607) is teetering by the game's test: d = 0.86 plus a reach of 0.11 (the cliff stop's inset) accepts it.
#define OTTOTTO_REACH 0.11F

// ref: GroundModule::is_ottotto(d) (main; not read): the floor ends less than d ahead of the
// fighter. The traces bound it: teetering from 0.734 / 0.641 from the edge at d = 0.86, not at 1.44.
bool ult_is_ottotto_lr(const World *w, const Entity *e, f32 lr, f32 d)
{
    f32 xe;
    s32 dir = lr < 0.0F ? -1 : 1;
    if (e->situation != SM_GROUND || !floor_end(w, e, dir, &xe)) return false;
    f32 dist = (xe - e->posture.pos.x) * (f32)dir;
    return dist < d + OTTOTTO_REACH;
}

bool ult_is_ottotto(const World *w, const Entity *e, f32 d) { return ult_is_ottotto_lr(w, e, (f32)e->posture.facing, d); }

// ref: main 0x22B2C30 sv_animcmd::FT_LEAVE_NEAR_OTTOTTO(d, inset) (disassembled, PB-ACC-U-VIS): side = sign(d) x PostureModule::lr; when
// GroundModule::is_ottotto_lr(side, |d|) the fighter is put at x = (the floor's end on that side) - inset x side (PostureModule::set_pos_2d, y kept).
// The throws' scripts call it before the throw (FT_LEAVE_NEAR_OTTOTTO(-2.5, 2.5): a thrower with its back at a floor's end steps in to 2.5 from it).
// The end point is GroundModule's own (vtable +0x768, unbound in lua) read as the floor end ult_is_ottotto_lr measures to. Claim ult.acmd.leave-near-ottotto
void ult_leave_near_ottotto(World *w, Entity *e, f32 d, f32 inset)
{
    const f32 side = (d >= 0.0F ? 1.0F : -1.0F) * (f32)e->posture.facing;
    f32 xe;
    if (!ult_is_ottotto_lr(w, e, side, sm_absf(d)) || !floor_end(w, e, side < 0.0F ? -1 : 1, &xe)) return;
    e->posture.pos.x = xe - inset * side;
}

// Teetering fighters stand this far in from the edge (claim ult.ground.ottotto-snap: both Mario and
// Fox are placed at 79.0293 = 79.9893 - 0.96 the tick after Ottotto starts; the GroundModule code
// that does it was not read).
#define OTTOTTO_INSET 0.96F
#define CLIFF_STOP_INSET 0.11F   // a cliff stop stands this far in from the floor's end (as Smash 4's)

static bool fed(World *w, Entity *e, UltCollOracle *o)
{
    if (!oracle(w, e, "collide", o, sizeof *o)) return false;
    e->posture.pos = o->pos;
    return true;
}

// FIGHTER_INSTANCE_WORK_ID_INT_SPEED_Y_STABLE_FRAME (kept in main, not read): frames ended in the air
// falling at the fall speed or faster. The landing picks Landing over LandingLight from
// landing_heavy_frame on (claim ult.landing.speed-y-stable-frame: Mario's short hop lands after 3
// frames at -1.5 and Fox's after 3 at -2.1 -> LandingLight; 10 at -1.5 -> Landing).
// The launch's speed counts with the fall's: a tumble that ends into FALL while the damage energy still carries the victim up is not falling
// at the stable speed, and the count starts when the damage speed has died (the sweep's Mario after a throw or a smash: the gravity energy at
// -1.5 for 26 frames, the damage's y still +0.16, lands LandingLight, chrom bthrow 5098; 0 .. 3 frames of gravity + damage at -1.5 or below
// -> LandingLight, 5 and more -> Landing over the sweep's 70 landings out of DAMAGE_AIR > FALL; claim ult.landing.speed-y-stable-frame).
static void speed_y_stable(World *w, Entity *e)
{
    UltExt *x = ult_ext(e);
    if (e->situation != SM_AIR) return;
    const UltEnergy *g = &x->en[ULT_KE_GRAVITY];
    f32 vy = g->speed[1];
    if ((x->en_on >> ULT_KE_DAMAGE) & 1) vy += x->en[ULT_KE_DAMAGE].speed[1];
    if (((x->en_on >> ULT_KE_GRAVITY) & 1) && vy <= -ult_fp(w, e, "air_speed_y_stable") * x->grav_coef)
        x->speed_y_stable_frame++;
    else
        x->speed_y_stable_frame = 0;
}

static void env_update(World *w, Entity *e);

// The Pac-Jump (SPECIAL_HI_START, 478) out of the floor is airborne from its second record: the game's fighter rides the trampoline's squash 0.47 .. 0.50 under the floor for the
// records of the start (sp_pacman_uphit 338 .. 339: ground False, jumps_used 1) and is put on the floor again by the loop's first record; claim ult.pacman.jump-dip
static bool pacman_hi_start(const World *w, const Entity *e)
{
    return ult_cext(e)->status == 478 && !strcmp(ult_char(w, e)->base.name, "pacman");
}

// Pac-Man's Power Pellet chase (SPECIAL_S_MOVE) runs just over the floor in the air situation, and the dash that follows it (SPECIAL_S_DASH) stays in the air through its hit stop and lands
// when the stop ends (sp_pacman_pellet 355 .. 381; claim ult.pacman.pellet-air)
static bool pacman_move(const World *w, const Entity *e)
{
    if (strcmp(ult_char(w, e)->base.name, "pacman")) return false;
    bool ok = false;
    u32 mv = ult_lua_cval("FIGHTER_PACMAN_STATUS_KIND_SPECIAL_S_MOVE", &ok);
    if (ok && (u32)ult_cext(e)->status == mv) return true;
    u32 ds = ult_lua_cval("FIGHTER_PACMAN_STATUS_KIND_SPECIAL_S_DASH", &ok);
    return ok && (u32)ult_cext(e)->status == ds && ult_cext(e)->status_frame < 1;
}

// The status's ground correction at a floor's end (its status_pre_*'s init_settings, lua2cpp_common;
// claim ult.ground.correct-kind): GROUND_CLIFF_STOP (and _ATTACK) stops the fighter there: JumpSquat, the
// squats, TurnRun and TurnRunBrake, the dodges and rolls, the guard, the ground attacks, the grabs and
// throws, the aerials' landing, Rebound, the taunts, the entrance (and Fox's specials that set it:
// ult_ft_fox.c). GROUND_OTTOTTO (Wait, Walk, WalkBrake, Dash, Run, RunBrake, the turns, the landings,
// Ottotto) and GROUND (Damage, Down) run off it, as do the template specials (ult_ft_tmpl.c).
static bool cliff_stop(World *w, const Entity *e)
{
    switch (ult_cext(e)->status) {
    case UST_JUMP_SQUAT: case UST_SQUAT: case UST_SQUAT_WAIT: case UST_SQUAT_RV: case UST_TURN_RUN: case UST_TURN_RUN_BRAKE:
    case UST_ENTRY:
    case UST_ESCAPE: case UST_ESCAPE_F: case UST_ESCAPE_B:
    case UST_GUARD_ON: case UST_GUARD: case UST_GUARD_OFF: case UST_GUARD_DAMAGE:
    case UST_ATTACK: case UST_ATTACK_DASH: case UST_ATTACK_S3: case UST_ATTACK_HI3: case UST_ATTACK_LW3:
    case UST_ATTACK_S4_START: case UST_ATTACK_S4_HOLD: case UST_ATTACK_S4:
    case UST_ATTACK_HI4_START: case UST_ATTACK_HI4_HOLD: case UST_ATTACK_HI4:
    case UST_ATTACK_LW4_START: case UST_ATTACK_LW4_HOLD: case UST_ATTACK_LW4:
    case UST_CATCH: case UST_CATCH_PULL: case UST_CATCH_WAIT: case UST_THROW:
    case UST_LANDING_ATTACK_AIR: case UST_REBOUND: case UST_APPEAL: case UST_ITEM_THROW:
        return true;
    case UST_CAPTURE_PULLED: case UST_CAPTURE_WAIT: case UST_CAPTURE_DAMAGE:   // a held fighter that was in the air during the pull is back on the floor with GROUND_CLIFF_STOP (FighterStatusCaptrue_set_correct_ground: STATUS_CAPTURE_PULLED_WORK_FLAG_AIR); one that never left it runs off (claim ult.w53f.pulled-through-wall)
        return (ult_cext(e)->sflag_hi & ULT_SFH_CAPTURE_AIR) != 0;
    case UST_RUN_BRAKE:   // a run brake with the stick not held toward the floor's end is stopped by it (Steve sp_pickel_steve_blockedge 694: 79.8793; Jigglypuff sp_purin_roll_turn 523: -79.876); held toward it the brake runs off (ult_run_off_slop). Claim ult.run-brake.edge-stop
        if (ult_cext(e)->pad.stick[0] * (f32)e->posture.facing <= 0.5F) return true;
        return ult_lua_has(w, e, ult_cext(e)->status) && (ult_cext(e)->correct_air == 3 || ult_cext(e)->correct_air == 10 || ult_cext(e)->correct_air == 11);
    default:
        // the landing of a blown fighter (prev status DAMAGE_AIR .. DAMAGE_FALL, 0x48 .. 0x4F) slides on its damage energy and the floor's end stops it CLIFF_STOP_INSET in, where an ordinary landing
        // runs off (sp_shulk_artw42 480: x 79.879 against the sim's 80.228 and a fall; claim ult.hit.landing-slide-stop)
        if (ult_cext(e)->status == UST_LANDING && ult_cext(e)->prev_status >= 0x48 && ult_cext(e)->prev_status <= 0x4F) return true;
        // the interpreted code's own correction: GROUND_CLIFF_STOP / _FRONT / _ATTACK (2, 9, 10) from its init_settings or GroundModule::correct (a hand-ported status never asks, and keeps no stale ask)
        if (ult_lua_has(w, e, ult_cext(e)->status) && (ult_cext(e)->correct_air == 3 || ult_cext(e)->correct_air == 10 || ult_cext(e)->correct_air == 11)) return true;
        return ult_special_cliff_stop(w, e);
    }
}

void ult_env_update(World *w, Entity *e)
{
    env_update(w, e);
    // (the tick that ends the Pac-Jump's start: the loop's first record has the fighter back on the floor line, still airborne; sp_pacman_uphit 340, claim ult.pacman.jump-dip)
    if (pacman_hi_start(w, e) && ult_cext(e)->status_frame >= 3 && e->situation == SM_AIR) ult_env_push_to_floor(w, e, e->posture.pos.y);
    speed_y_stable(w, e);
}

// A fighter released inside the floor (a thrown one's place when the model constraint lets go) is put up on it at once: the game's ground sweep runs from a point of the
// thrower's body (`from_y` above it, 4.0 .. 7.9 over the grabber's feet by the throw) to the place and ends on the first floor (claim ult.grab.thrown-sweep; hits_grab 433:
// the place -0.39 under the floor of Final Destination becomes 0.0103; the down throw's -6.92 too).
void ult_env_push_to_floor(World *w, Entity *e, f32 from_y)
{
    if (!world_stage(w)) return;
    f32 d, py = e->posture.pos.y;
    if (from_y < py + 1.0F) from_y = py + 1.0F;
    s32 line = env_floor_below(w, (Vec2){ e->posture.pos.x, from_y }, &d);
    if (line < 0) return;
    f32 y = from_y + d + 0.01F;   // (d: the floor line less the point, negative; 0.01: the standing offset, env.floor_offset)
    if (y > py) e->posture.pos.y = y;
}

// The airborne rhombus from the pose (GroundModule's shape; vl.prc map_coll_data nodes, the jostle
// box's): its top the highest node, its side points at half that height, reaching the nodes'
// horizontal extent but at least 2 either side (claim ult.ecb.rhombus: the probe's rhombus points
// against the sim's nodes; Mario and Fox hang 2.01 off a wall in a fall, 3.64 in a tumble).
Diamond ult_air_rhombus(World *w, Entity *e)
{
    const UltChar *c = ult_char(w, e);
    Diamond d = kBody;
    if (!c->nmap) return d;
    Mat43 m[SM_MAX_BONES];
    u32 nb = ult_pose_world_raw(w, e, m);   // (the rhombus is environment collision: the wide rule leaves it)
    f32 top = 0.0F, lo = -2.0F, hi = 2.0F, bot = 0.0F, rlo = 0.0F, rhi = 0.0F;
    bool any = false;
    // ref: claim ult.pickel.glide-rhombus (sp_pickel_steve_elytra 410 .. 447: the traced ecb equals the nodes' box to 1e-3)
    bool modify = ult_pickel_glide_shape(w, e);
    for (u32 k = 0; k < c->nmap; k++) {   // (map_coll_data, the ground shape's own list, wave 54f)
        s16 j = c->map_node[k];
        if (j < 0 || (u32)j >= nb) continue;
        const f32 *o = c->map_off[k];
        f32 x = m[j].m[3][0] + o[0] * m[j].m[0][0] + o[1] * m[j].m[1][0] + o[2] * m[j].m[2][0] - e->posture.pos.x;
        f32 y = m[j].m[3][1] + o[0] * m[j].m[0][1] + o[1] * m[j].m[1][1] + o[2] * m[j].m[2][1] - e->posture.pos.y;
        if (!any || y > top) top = y;
        if (!any || y < bot) bot = y;
        if (!any || x < rlo) rlo = x;
        if (!any || x > rhi) rhi = x;
        if (x < lo) lo = x;
        if (x > hi) hi = x;
        any = true;
    }
    if (!any || top <= 0.0F) {
        if (!(any && modify)) return d;
    }
    if (modify) {   // Steve's glide (GroundModule::set_rhombus_modify(1) in SPECIAL_HI_GLIDING's init): the rhombus is the bounding box of the pose's nodes, bottom and sides included, no minimum
        d.top = top;
        d.bottom = bot;
        d.side_y = (top + bot) * 0.5F;
        d.left = rlo;
        d.right = rhi;
        return d;
    }
    d.top = top;
    d.side_y = top * 0.5F;
    d.left = lo - 0.01F;
    d.right = hi + 0.01F;
    return d;
}

// Wave 52b (claim ult.w52b.spawn-pos-prev): the rhombus centre height the game's weapons read when they are first updated is the one of the fighter's collide
// phase (the pose before the tick's last update: Link's arrow, made 15 ticks before its first box, sweeps from the centre of that tick's rhombus). It is kept in
// the fighter's free CollState bytes (game[0..3] the height, game[4..7] the tick + 1) for a fighter that owns a weapon whose first boxes are still to come.
// Wave 54f (claim ult.w54f.ink-lag): Inkling's ink is made and its box first updated inside one tick, before the founder's pose of that tick: the game's P is the rhombus of the tick before
// (the trace's ecb at t - 1: 5.4393 at 331 for the ink of 332, 5.5934 at 339 for 340). Her cache therefore runs every tick and keeps the previous tick's height too (game[8..15]).
static bool ult_env_ink_founder(const World *w, const Entity *e) { return !strcmp(ult_char(w, e)->base.name, "inkling"); }

static void ult_env_rhombus_cache(World *w, Entity *e)
{
    if (e->kind != SM_KIND_FIGHTER) return;
    bool ink = ult_env_ink_founder(w, e);
    if (!ink && !ult_art_pending_safe_pos(w, e)) return;
    f32 sy = ult_air_rhombus(w, e).side_y;
    u32 stamp = w->tick + 1u, old;
    memcpy(&old, &e->coll.game[4], sizeof old);
    if (ink) {   // (the height of the tick before, for the ink of the next tick)
        if (old == stamp - 1u) memcpy(&e->coll.game[8], &e->coll.game[0], sizeof sy), memcpy(&e->coll.game[12], &old, sizeof old);
        else memset(&e->coll.game[8], 0, 8);
    }
    memcpy(&e->coll.game[0], &sy, sizeof sy);
    memcpy(&e->coll.game[4], &stamp, sizeof stamp);
}

bool ult_env_rhombus_prev(const World *w, const Entity *e, f32 *side_y)
{
    u32 stamp, cur;
    memcpy(&stamp, &e->coll.game[12], sizeof stamp);
    memcpy(&cur, &e->coll.game[4], sizeof cur);
    if (!stamp || cur != w->tick + 1u || stamp != cur - 1u) return false;
    memcpy(side_y, &e->coll.game[8], sizeof *side_y);
    return true;
}

bool ult_env_rhombus_cached(const World *w, const Entity *e, f32 *side_y)
{
    u32 stamp;
    memcpy(&stamp, &e->coll.game[4], sizeof stamp);
    if (stamp != w->tick + 1u) return false;
    memcpy(side_y, &e->coll.game[0], sizeof *side_y);
    return true;
}

static void env_update(World *w, Entity *e)
{
    ult_env_rhombus_cache(w, e);
    e->coll.diamond_prev = e->coll.diamond = kBody;
    // (Steve's glide keeps its rhombus (set_rhombus_modify) for the tick or two it is on the floor before the crash status: the standing body would reach a ceiling over the landing)
    if ((e->situation == SM_AIR || ult_pickel_glide_shape(w, e)) && !ult_cext(e)->sit_none && ult_cext(e)->status != UST_DEMO) {
        Diamond d;
        if (!ult_tether_rhombus(w, e, &d)) d = ult_air_rhombus(w, e);   // (on the rope: the lasso's small rhombus, ult_cliff.c)
        e->coll.diamond_prev = e->coll.diamond = d;
    }
    UltExt *x = ult_ext(e);
    if (x->status == UST_DEMO || x->sit_none) return;
    if (ult_demon_hold_air(w, e)) {   // (Kazuya's Demon Slayer / Rage Drive on the floor: in the air until the hop, 55g)
        if (e->situation != SM_AIR) ult_set_situation(w, e, SM_AIR);
        return;
    }
    UltCollOracle o;
    if (fed(w, e, &o)) {
        Situation s = o.ground ? SM_GROUND : SM_AIR;
        if (s != e->situation) ult_set_situation(w, e, s);
        if (s == SM_GROUND && world_stage(w)) {
            f32 d;
            s32 line = env_floor_below(w, (Vec2){ o.pos.x, o.pos.y + 1.0F }, &d);
            if (line >= 0) e->coll.floor_line = line;
        }
        return;
    }
    if (!world_stage(w)) return;
    if (x->flash_land) {   // (a game script's SA_SET(AIR) from the floor, one tick ago: back on the floor unless something lifted the fighter; claim ult.acmd.sa-set-floor)
        if (x->flash_land == w->tick && e->situation == SM_AIR) {
            f32 sp[2];
            ult_sum_speed(e, sp);
            if (sp[1] <= 0.0F && !(e->posture.pos.y > e->posture.pos_prev.y + 0.0001F)) {
                ult_set_situation(w, e, SM_GROUND);
                x->correct_air = ULT_CK_AIR;
            }
        }
        if (x->flash_land <= w->tick) x->flash_land = 0;
    }
    if (e->situation == SM_GROUND) {
        // a status that asked for the air's ground correction lets the fighter rise off the floor (its energies carry it up; the next status starts it in the air)
        if (x->correct_air == ULT_CK_AIR && e->posture.pos.y > e->posture.pos_prev.y + 0.0001F) {
            ult_set_situation(w, e, SM_AIR);
            return;
        }
        // Pac-Man's SPECIAL_S_MOVE (Power Pellet chase; init_settings asks for the air's correction): airborne from its second tick although the steering only runs along the floor (sp_pacman_pellet 355; claim ult.pacman.pellet-air)
        if (x->status_frame >= 1 && pacman_hi_start(w, e) && ult_cext(e)->prev_sit == SM_GROUND) {
            ult_set_situation(w, e, SM_AIR);
            return;
        }
        if (x->correct_air == ULT_CK_AIR && x->status_frame >= 1 && pacman_move(w, e)) {
            ult_set_situation(w, e, SM_AIR);
            return;
        }
        // the same lift while a hit stop holds the position still: the energies' upward speed is the rise (Meta Knight's hop after a Drill Rush that hit: the finish status starts in the stop and
        // the record shows the air from its next tick, sp_metaknight_rush2 569; claim ult.metaknight.rush-hit-end)
        if (x->correct_air == ULT_CK_AIR && x->stop_hit > 0 && x->status_frame <= 2 && ult_lua_has(w, e, x->status)) {
            f32 sp[2];
            ult_sum_speed(e, sp);
            if (sp[1] > 0.0F) {
                ult_set_situation(w, e, SM_AIR);
                return;
            }
        }
        bool stop = cliff_stop(w, e);
        // a grounded victim at the floor's end moves off it by the hit stop's slide in the first record of the status (DAMAGE_AIR, DAMAGE_FLY, 72 and 73), whatever ground correction the status asked for:
        // the stop that holds it later does not hold the stop's own push (sp_wolf_nrm_dashatk_fsmash 542, sp_fox_nrm_dashatk_fsmash 533, sp_littlemac_nrm_utilt_dtilt 550; claim ult.hit.damage-edge-off)
        if (stop && (x->status == 72 || x->status == 73) && x->status_frame <= 1) stop = false;
        // the same for a ground DAMAGE (71) that the hit's own slide moves: a hit with a damage_no_stop push puts the fighter past the end in the stop's record and the status takes it as lost footing (DAMAGE_Main: in the air with
        // the fall term on -> MISS_FOOT); a hit without the push (the first of a jab chain, vel.damage -0.94 on the floor) leaves it held at the stop (sp_ike_nrm_utilt_dtilt_jab 1038), and so does the FIRST DAMAGE out of another status whatever push it carries (-0.107 held at 1302 .. 1307 of sp_eflame_nrm_utilt_dtilt_jab); claim ult.w53f.damage-edge-slide
        if (stop && x->status == 71 && x->prev_status == 71 && x->status_frame <= 1 && ((x->en_on >> ULT_KE_DAMAGE_NO_STOP) & 1) &&
            (x->en[ULT_KE_DAMAGE_NO_STOP].speed[0] > 0.375F || x->en[ULT_KE_DAMAGE_NO_STOP].speed[0] < -0.375F)) stop = false;   // (the push's size: 0.384 leaves the floor in sp_ike_nrm_utilt_dtilt_jab 1039, 0.369 stays in sp_mario_nrm_utilt_dtilt_jab 756: a fit, wave 53 merge)
        // the slide of a blown fighter's landing is stopped at the floor's end when its step is short and runs off it when the step is long: Shulk's slides of 0.896 (80.228) and 0.80 (80.681) stay on
        // (sp_shulk_artw42 480 / 481), Fox's 0.962 (-80.597, sp_fox_nrm_grab_f 600) and Little Mac's (x -81.354, sp_littlemac_nrm_ftilt 473) leave the floor, though Shulk's second step passes the end
        // by more than Fox's does: the criterion is the step, a bracket 0.896 .. 0.962 (0.93 taken). Claim ult.hit.landing-slide-limit
        if (stop && x->status == UST_LANDING && x->prev_status >= 0x48 && x->prev_status <= 0x4F) {
            f32 xe, step = e->posture.pos.x - e->posture.pos_prev.x;
            s32 to = step > 0.0F ? 1 : -1;
            if (step != 0.0F && floor_end(w, e, to, &xe) && (e->posture.pos.x - xe) * (f32)to > 0.0F && step * (f32)to > 0.93F) stop = false;
        }
        // GROUND_OTTOTTO (kind 3) of an interpreted status, pushed a little past the floor's end by the jostle alone (Charizard's LANDING_FALL_SPECIAL, sp_plizardon_away 587): the fighter is
        // put OTTOTTO_INSET in from the end, on the floor, whichever way it moves; a run past the end by more (Dash's 2.4 a tick) leaves the floor (claim ult.ground.ottotto-snap-pushed)
        if (!stop && x->correct_air == 4 && ult_lua_has(w, e, x->status)) {
            f32 xe, step = e->posture.pos.x - e->posture.pos_prev.x;
            s32 to = step > 0.0F ? 1 : -1;
            if (step != 0.0F && floor_end(w, e, to, &xe)) {
                f32 over = ((e->posture.pos.x - xe) * (f32)to);
                f32 jx = ((x->en_on >> ULT_KE_JOSTLE) & 1) ? x->en[ULT_KE_JOSTLE].speed[0] : 0.0F;   // (the jostle's part of the move; the status's own run past the end leaves the floor: Fox's Walk, sp_gekkouga_away 591)
                jx += x->en[ULT_KE_ENV_WIND].speed[0];   // (a stage's wind is held the same: Whispy's holds a standing Pikachu at 62.928, stage_dreamland_wind 740 ..)
                f32 over_own = ((e->posture.pos.x - jx - xe) * (f32)to);
                if (((over > 0.0F && over_own <= 0.0F) || (jx != 0.0F && over > -CLIFF_STOP_INSET && over_own <= 0.001F - CLIFF_STOP_INSET)) && (over < OTTOTTO_INSET || x->status_frame > 1))   // (a jostle push of 1.37 held at the stop's place too, sp_fox_nrm_dashatk_fsmash 527, claim ult.ground.ottotto-snap-pushed; in the status's first frame the snap; later the push is held at the stop's place: Fox's Wait, sp_samus_missile_n 613 .. 616)
                    e->posture.pos.x = xe - (f32)to * (x->status_frame <= 1 && x->prev_status != UST_OTTOTTO ? OTTOTTO_INSET : CLIFF_STOP_INSET);   // (OTTOTTO_WAIT after the teeter holds at the stop)
            }
        }
        if (!env_ground(w, e, stop ? SM_EDGE_STOP : SM_EDGE_RUN_OFF)) {
            ult_set_situation(w, e, SM_AIR);
            return;
        }
        // a stop holds the fighter CLIFF_STOP_INSET in from the floor's end, moving on toward it or not
        // (claim ult.ground.correct-kind: edges_roll_mario's rolls end at 79.8793 = 79.9893 - 0.11, every frame)
        if (stop) {
            f32 xe, step = e->posture.pos.x - e->posture.pos_prev.x;
            u32 ms = e->coll.mask_stat;
            s32 to = (ms & SM_COLL_EDGESTOP_L) ? -1 : (ms & SM_COLL_EDGESTOP_R) ? 1 : step > 0.0F ? 1 : -1;
            if ((step != 0.0F || (ms & (SM_COLL_EDGESTOP_L | SM_COLL_EDGESTOP_R))) && floor_end(w, e, to, &xe)) {
                f32 lim = xe - (f32)to * CLIFF_STOP_INSET;
                if ((e->posture.pos.x - lim) * (f32)to > 0.0F) e->posture.pos.x = lim;
            }
        }
        if (x->status == UST_OTTOTTO || x->status == UST_OTTOTTO_WAIT) {
            f32 xe;
            if (floor_end(w, e, e->posture.facing, &xe)) {
                // (only the status's first frame stands the fighter OTTOTTO_INSET in; after it the jostle may push it on toward the end, where the stop holds it CLIFF_STOP_INSET in: Charizard's teeter
                // pushed by Fox, sp_plizardon_away 588 / 589: -79.5714, then -79.8756; claim ult.ground.ottotto-pushed-stop)
                f32 in = xe - (f32)e->posture.facing * (x->status == UST_OTTOTTO && x->status_frame <= 1 ? OTTOTTO_INSET : CLIFF_STOP_INSET);
                if ((e->posture.pos.x - in) * (f32)e->posture.facing > 0.0F) e->posture.pos.x = in;
            }
        }
    } else if ((x->status == UST_CAPTURE_PULLED || x->status == UST_CAPTURE_WAIT || x->status == UST_CAPTURE_DAMAGE) && x->captured_by >= 0 && (x->sflag_hi & ULT_SFH_CAPTURE_LEFT)) {
        // a held fighter in the air (SIT_NONE / GC_KEEP, KT_CAPTURE: the grabber's link carries it, no wall or floor test of its own): a grab pulls Fox off the floor's end under the stage's edge
        // (x -83, 1.0 below the floor) and on along the pull straight through the stage's side wall back onto the floor, where he stands again in the record he is over it (sp_ike_nrm_grab_f_grab_d
        // 690 .. 694: the sim's wall held him at -80.29 for ever). Over a floor line and under it he is put on it (the release's sweep, ult_env_push_to_floor); anywhere else he stays as pulled.
        // Claim ult.w53f.pulled-through-wall
        x->sflag_hi |= ULT_SFH_CAPTURE_AIR;
        f32 d, py = e->posture.pos.y, fy = py + 6.0F;
        s32 line = env_floor_below(w, (Vec2){ e->posture.pos.x, fy }, &d);
        if (line >= 0 && fy + d > py + 0.5F) {   // (the floor line is above the fighter's place)
            bool was_on = sm_absf(e->posture.pos_prev.y - (fy + d + 0.01F)) < 0.001F;   // (put on this floor the tick before, the pull's step down under it again)
            ult_env_push_to_floor(w, e, fy);   // (the record shows the place on the floor and the air: the ground flag comes with the next)
            if (was_on) {
                ult_set_situation(w, e, SM_GROUND);
                e->coll.floor_line = line;
            }
        }
    } else {
        // a fall with the stick held down past -0.6 goes through a drop-through floor (mv_passair_mario: -0.55 lands, -0.608 passes; claim ult.pass.air-stick; the number is a bracket, not the game's constant)
        bool pass_air = (x->status == UST_JUMP || x->status == UST_JUMP_AERIAL || x->status == UST_FALL || x->status == UST_FALL_AERIAL || x->status == UST_ATTACK_AIR) &&
                        x->pad.stick[1] <= -0.6F;
        Vec3 dbg0 = e->posture.pos, dbgp = e->posture.pos_prev;
        // The air dodge that comes down to the floor by less than 0.001 under its standing height stays in the air for that tick (mv_land_mario 849: the game's record keeps ESCAPE_AIR with the feet
        // 0.0006 under it, the speeds going on; the next tick lands it, LANDING from the full step; 909 comes down by 1.2 and lands at once): the touch only projects, and a deeper one or the next
        // tick's puts the fighter on the floor; claim ult.escape-air.touch-tick
        const u32 kEaTouched = 1u << 30;   // (sflag_hi bit 30, cleared by every status change)
        bool ea = x->status == UST_ESCAPE_AIR;
        bool ea_wait = ea && !(x->sflag_hi & kEaTouched);
        bool ea_land = ea && (x->sflag_hi & kEaTouched) != 0;
        f32 depth = 0.0F;   // (how far under its standing height the move left the feet)
        if (ea_wait) {
            f32 d, py = e->posture.pos.y, fy = (e->posture.pos_prev.y > py ? e->posture.pos_prev.y : py) + 1.0F;   // (from above the floor: the move may have left the feet far under it)
            s32 line = env_floor_below(w, (Vec2){ e->posture.pos.x, fy }, &d);
            if (line >= 0) depth = (fy + d + 0.01F) - py;
        }
        ult_pickel_block_lift(w, e);
        u32 ev = env_air(w, e, (pass_air ? SM_AIR_DROP_PASS : 0) | (ea_wait ? SM_AIR_PROJECT : 0));
        if (ea_wait && (e->coll.mask_curr & SM_COLL_FLOOR)) {
            if (depth > 0.001F) ea_land = true;
            else x->sflag_hi |= kEaTouched;
        }
        if (ea_land) {
            // (only onto a floor still under the feet: a touch at a platform's end moved on past it in x, and the floor found below was the main one, 45 units down -- the landing then stood
            // the fighter in the air on the platform's line and the next tick's ground test took it down there; Corrin's and Charizard's air dodges onto Battlefield's top platform, PB-W-I2)
            f32 d, py = e->posture.pos.y;
            s32 line = env_floor_below(w, (Vec2){ e->posture.pos.x, py + 1.0F }, &d);
            if (line >= 0 && py + 1.0F + d >= py - 0.02F) {
                ult_env_push_to_floor(w, e, py + 1.0F);
                e->coll.floor_line = line;
                ev |= SM_ENV_LANDED;
            }
        }
        // ref: common ftStatusUniqProcessDamageFly_init_common: a launch with a speed component over damage_fly_reflect_speed (1.0) turns the ground's coll stop test on, and the floor then lets the fall
        // slide on along it by sub_FighterStatusDamage_get_coll_stop_slidable_length at most: damage_fly_coll_stop_slidable_length, but 0 when the launch points down (the angle atan(x, y) 130 degrees
        // or more from straight up). A meteor met the floor with the whole of its step to go: it stops at the contact point along the step (tech2_meteor90_base 413: x -39.047 where the
        // slide gives -39.874); an ordinary tumble's rest of the step is under the length and slides (sp_bayonetta_abha 443). Claim ult.hit.landing-coll-stop
        if ((ev & SM_ENV_LANDED) && (ULT_DFLY(x->status) || x->status == UST_DAMAGE_FLY_REFLECT_D) && !x->dlog.pull &&
            (sm_absf(x->dlog.speed[0]) > ult_cp(w, e, "damage_fly_reflect_speed") || sm_absf(x->dlog.speed[1]) > ult_cp(w, e, "damage_fly_reflect_speed")) && dbgp.y > e->posture.pos.y && dbg0.y < e->posture.pos.y) {
            f32 f = (dbgp.y - e->posture.pos.y) / (dbgp.y - dbg0.y);
            f32 cx = dbgp.x + f * (dbg0.x - dbgp.x);
            // (the lifted get_coll_stop_slidable_length says 3 for a launch under 130 degrees and 0 above, but every landing of a tumble in the recordings stops at the contact point: Fox's DamageFly
            // landing in sp_purin_roll_turn 438 steps -0.075 of its -1.40, the 90 tumble / down / meteor scenarios equal with the slide 0; claim ult.hit.landing-coll-stop, rewritten in 44c)
            f32 len = 0.0F;
            f32 slide = e->posture.pos.x - cx;
            if (slide > len) e->posture.pos.x = cx + len;
            else if (slide < -len) e->posture.pos.x = cx - len;
        }
        // an interpreted status that asked for the ground's correction (GROUND_CORRECT_KIND_GROUND, 1) in the air with the feet at the standing height on a floor, going nowhere down, is on it
        // in the next tick: Greninja's Substitute rush warps to its attacker's place in the air and its main asks correct(GROUND) in its second tick: ground from the third, its motion
        // the ground one (sp_gekkouga_counter_hit 376; claim ult.gekkouga.substitute)
        if (!(ev & SM_ENV_LANDED) && x->correct_air == 2 && ult_lua_has(w, e, x->status) && e->posture.pos.y <= e->posture.pos_prev.y + 0.0001F) {
            f32 d, py = e->posture.pos.y, sp[2];
            ult_sum_speed(e, sp);
            s32 line = env_floor_below(w, (Vec2){ e->posture.pos.x, py + 1.0F }, &d);
            const f32 depth = 1.0F + d + 0.01F;   // (how far under the standing height the feet are)
            if (sp[1] <= 0.0F && line >= 0 && depth > -0.005F && depth < 0.02F) {
                e->coll.floor_line = line;
                ev |= SM_ENV_LANDED;
            }
        }
        if ((ev & SM_ENV_LANDED) && x->flash_land != w->tick + 1u && !pacman_move(w, e) && !(pacman_hi_start(w, e) && x->status_frame >= 1)) {   // (the Power Pellet chase hovers on the floor: ult.pacman.pellet-air)
            ult_set_situation(w, e, SM_GROUND);
            // an aerial that reaches the floor in its hit stop (the creeping fall) lands on that tick, the status changing at once (sp_pitb_m_air_d 464; claim ult.attack.air-land-in-stop)
            if (x->stopped && x->status == UST_ATTACK_AIR && x->stop_hit > 0 && x->stop_damage == 0) { ult_change_status(w, e, UST_LANDING_ATTACK_AIR); x->stop_frame0 = x->frame; }
        }   // (not in the tick a status or script put the fighter in the air from the floor: its record shows the air; ult.acmd.sa-set-floor)
        // the floor Pass passed (GroundModule::pass_floor) counts again once the body no longer reaches it where
        // the fighter is (the native rule isn't read: Brawl's grCollisionTestRhombus::updateIgnoreLine, which the
        // engine descends from; claim ult.pass.pass-floor) or on landing
        else if (e->coll.ignore_line >= 0) {
            f32 up;
            if (env_floor_project(w, e->coll.ignore_line, (Vec2){ e->posture.pos.x, e->posture.pos.y }, &up, NULL, NULL) &&
                (up < e->coll.diamond.bottom || up > e->coll.diamond.top))
                e->coll.ignore_line = -1;
        }
    }
}

f32 ult_run_off_slop(const World *w, const Entity *e)
{
    (void)w;
    return ult_cext(e)->status == UST_RUN_BRAKE && ult_cext(e)->pad.stick[0] * (f32)e->posture.facing > 0.5F ? 0.01F : 0.0F;   // (a run brake with the stick held toward the end that carries the fighter past it leaves the floor, sp_pikachu_qa_edge 369: 0.0175 past it; with the stick neutral the Jolt stops at the end, sp_pikachu_jolt_edge)
}
