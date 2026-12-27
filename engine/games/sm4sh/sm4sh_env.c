// sm4sh_env.c — Smash 4's ground correction (GroundModule) on the core resolver.
//
// The fighter's ground shape is a rhombus built from bones (as Ultimate's), which the probe doesn't
// read yet; on the flat floors of the movement scenarios only its bottom point matters, and that is
// the fighter's position, so a fixed shape stands in (divergence sm4sh.ecb.fixed-shape). A grounded
// fighter stands 0.01 above its floor line (claim sm4sh.stage.standing-y; EnvRules.floor_offset).
// The correction runs after the energies move the fighter: grounded, the fighter follows its floor
// or at its end runs off it (the MSC's ground correct kind 3) or stops there (kind 2: JumpSquat,
// the squats, the rolls, the attacks...; cliff_stop below); airborne, a floor crossed lands it (main
// changes to Landing in the same tick).
#include <string.h>
#include "sm4sh_status.h"

#include "sm4sh_fighters.h"
#include "sm4sh_msc.h"

// Its sides stand 2 from the position, the least the airborne shape from the pose has (air_body; claim
// sm4sh.ecb.air-rhombus).
static const Diamond kBody = { .top = 16.0F, .bottom = 0.0F, .side_y = 8.0F, .left = -2.0F, .right = 2.0F };

#define CLIFF_STOP_INSET 0.11F      // a cliff stop stands this far in from the floor's end
#define CLIFF_RUN_OFF_STICK 0.75F   // the stick past this toward the end runs off it (fitted range: 0..1)
#define CLIFF_SLIDE_OFF_SPEED 1.0F  // a knockback slide this fast runs off it (fitted range: 0.444..1.316)
#define CLIFF_LEAVE_Y 0.01F
#define OTTOTTO_INSET 0.96F

void sm4sh_env_spawn(World *w, Entity *e)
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

// The jumps come back on landing; leaving the ground uses the first (the probe: 0 on the ground,
// 1 in the air after leaving it, 2 after the double jump).
void sm4sh_set_situation(World *w, Entity *e, Situation s)
{
    Sm4shExt *x = sm4sh_ext(e);
    (void)w;
    if (e->situation == s) return;
    e->situation = s;
    if (s == SM_GROUND) {
        // (a landing inside one of Sonic's specials gives no jump back: jumps_used reads 1 through the rest of the move and in the Wait after it,
        // sp_sonic_lw_air 377 .. 431; claim sm4sh.sonic.landing-jumps)
        if (!(sm4sh_msc_s4s_fighter(w, e) && sm4sh_msc_status(w, e, x->status))) x->jump_count = 0;
        e->coll.ignore_line = -1;   // a platform dropped through counts again
        x->air_frames = 0;          // (instance int 0x55; and flag 0x59 lets the next ledge catch be intangible)
        x->cliff_xlu_ok = 1;
    } else if (s == SM_LEDGE) {     // a ledge catch gives the jumps back
        x->jump_count = 0;
        x->speed_y_stable_frame = 0;
    } else if (s == SM_AIR) {
        if (x->jump_count < 1) x->jump_count = 1;
        x->speed_y_stable_frame = 0;
    }
}

// The end of the floor the fighter stands on in direction dir (±1), following linked floor lines.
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

// ref: msc script_686 calls it (sys 0x1A selector 0x2726, native): the floor ends less than d
// ahead of the fighter, with a reach past d (claim sm4sh.ground.ottotto: the MSC asks for 0.86;
// Mario teeters at 1.033 from the end and not at 1.062, Fox at 0.924 and not at 1.824). The native
// test likely measures from the ground shape (its rhombus from bones), which isn't simulated.
#define OTTOTTO_REACH 0.19F
bool sm4sh_is_ottotto(const World *w, const Entity *e, f32 d)
{
    f32 xe;
    if (e->situation != SM_GROUND || !floor_end(w, e, e->posture.facing, &xe)) return false;
    return (xe - e->posture.pos.x) * (f32)e->posture.facing < d + OTTOTTO_REACH;
}

// The airborne shape from the pose (GroundModule's rhombus, as Ultimate's map_coll_data: the jostle box's
// nodes, fighter_param_vl group 3): its top the highest node, its sides at half that height, reaching the
// nodes' horizontal extent but at least 2 either side, plus 0.01 (claim sm4sh.ecb.air-rhombus; Ultimate's
// ult.ecb.rhombus).
#include "sm4sh_hit.h"
static Diamond air_body(World *w, Entity *e)
{
    const Sm4shChar *c = sm4sh_char(w, e);
    Diamond d = kBody;
    if (!c->njostle) return d;
    Mat43 m[SM_MAX_BONES];
    u32 nb = sm4sh_pose_world_raw(w, e, m);   // (the jostle box is environment-side: unstretched, the wide rule leaves the ECB alone)
    f32 top = 0.0F, lo = -2.0F, hi = 2.0F;
    bool any = false;
    for (u32 k = 0; k < c->njostle; k++) {
        s16 j = c->jostle_node[k];
        if (j < 0 || (u32)j >= nb) continue;
        const f32 *o = c->jostle_off[k];
        f32 px = m[j].m[3][0] + o[0] * m[j].m[0][0] + o[1] * m[j].m[1][0] + o[2] * m[j].m[2][0] - e->posture.pos.x;
        f32 py = m[j].m[3][1] + o[0] * m[j].m[0][1] + o[1] * m[j].m[1][1] + o[2] * m[j].m[2][1] - e->posture.pos.y;
        if (!any || py > top) top = py;
        if (px < lo) lo = px;
        if (px > hi) hi = px;
        any = true;
    }
    if (!any || top <= 0.0F) return d;
    d.top = top;
    d.side_y = top * 0.5F;
    d.left = lo - 0.01F;
    d.right = hi + 0.01F;
    return d;
}

f32 sm4sh_env_air_top(World *w, Entity *e) { return air_body(w, e).top; }

static bool fed(World *w, Entity *e, Sm4shCollOracle *o)
{
    if (!oracle(w, e, "collide", o, sizeof *o)) return false;
    e->posture.pos = o->pos;
    return true;
}

// Frames ended in the air at the fall speed or faster (FIGHTER_INSTANCE_WORK_ID_INT_SPEED_Y_STABLE_FRAME
// in Ultimate); the landing is heavy from fighter_param 41 on (claim sm4sh.landing.heavy).
static void speed_y_stable(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (e->situation != SM_AIR) return;
    const Sm4shEnergy *g = &x->en[S4_KE_GRAVITY];
    // (a Mii's special that comes down on its root motion counts too: the energies' sum, the Brawler's air Feint Jump, mii_b_alw2 434 .. 443, Landing
    // at 444; claim sm4sh.mii.feint-jump)
    f32 sum[2];
    sm4sh_sum_speed(e, sum);
    if (sm4sh_msc_mii_fighter(w, e) && sum[1] <= -sm4sh_fp(w, e, SM4SH_FP_FALL_SPEED))
        x->speed_y_stable_frame++;
    else if (((x->en_on >> S4_KE_GRAVITY) & 1) && g->speed[1] <= -sm4sh_fp(w, e, SM4SH_FP_FALL_SPEED))
        x->speed_y_stable_frame++;
    else
        x->speed_y_stable_frame = 0;
}

// The status's ground correct kind stops the fighter at a floor's end (kinds 2 GROUND_CLIFF_STOP,
// 9 _FRONT, 10 _ATTACK; Ultimate's GROUND_CORRECT_KIND_* numbering, which the MSC's matches) rather than
// letting it run off (1 GROUND, 3 GROUND_OTTOTTO). An MSC status (the specials) sets its own (init_settings,
// set_correct: mw.ground_correct). Ours, by status: JumpSquat, the squats, the entrance and Pass; the
// dodges and rolls, the guard, the ground attacks, the grab and throw, the aerials' landing, Rebound and
// the taunts (Ultimate's status_pre_* kinds, claim sm4sh.ground.correct-kind: the rolls of
// edges_roll_mario stop 0.11 in from the edge as the squats' do).
static bool cliff_stop(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    if (sm4sh_msc_status(w, e, x->status)) {
        u8 k = x->mw.ground_correct;
        return k == 2 || k == 9 || k == 10;
    }
    switch (x->status) {
    case S4ST_JUMP_SQUAT: case S4ST_SQUAT: case S4ST_SQUAT_WAIT: case S4ST_SQUAT_RV: case S4ST_ENTRY: case S4ST_PASS:
    case S4ST_ESCAPE: case S4ST_ESCAPE_F: case S4ST_ESCAPE_B:
    case S4ST_GUARD_ON: case S4ST_GUARD: case S4ST_GUARD_OFF: case S4ST_GUARD_DAMAGE:
    case S4ST_ATTACK: case S4ST_ATTACK_100: case S4ST_ATTACK_DASH: case S4ST_ATTACK_S3: case S4ST_ATTACK_HI3: case S4ST_ATTACK_LW3:
    case S4ST_ATTACK_S4_START: case S4ST_ATTACK_S4_HOLD: case S4ST_ATTACK_S4:
    case S4ST_ATTACK_HI4_START: case S4ST_ATTACK_HI4_HOLD: case S4ST_ATTACK_HI4:
    case S4ST_ATTACK_LW4_START: case S4ST_ATTACK_LW4_HOLD: case S4ST_ATTACK_LW4:
    case S4ST_CATCH: case S4ST_CATCH_DASH: case S4ST_CATCH_TURN: case S4ST_CATCH_PULL: case S4ST_CATCH_DASH_PULL: case S4ST_CATCH_WAIT: case S4ST_THROW:
    case S4ST_LANDING_ATTACK_AIR: case S4ST_REBOUND: case S4ST_APPEAL: case S4ST_DOWN_STAND: case S4ST_DOWN_ROLL: case S4ST_DOWN_ATTACK: case S4ST_PASSIVE_FB:   // (the tech roll stops at the edge: mech_tech_roll_r 528, 86.79; DownStand: msc script_944 init_settings kind 2)
        return true;
    default:
        return false;
    }
}

// The grounded shape: the pose's height as the jostle box measured it (sm4sh_jostle_box), the side points at half of it
// (the ground module's collision object, probe: +0x98 = position y + top / 2 on every grounded tick of nrm_roy_down, Fox's
// wait / Roy's lying; claim sm4sh.ecb.ground-pose). The sides stay 2 out (the game's are not read).
static Diamond ground_body(const Sm4shExt *x)
{
    Diamond d = kBody;
    if (x->jtop > 0.0F && x->jtop != 16.0F) {
        d.top = x->jtop;
        d.side_y = x->jtop * 0.5F;
    }
    return d;
}

// The floor's end a running fighter leaves by: the Run with the stick held on toward it leaves the floor on the tick its position passes the
// end (Peach 0.047 past FD's left end at -86.947, mech_ceil_peach 320), inside the rules' 0.1 line slop that keeps every other fighter on
// (EnvRules.line_slop_run; Ultimate's run brake has the same, ult_run_off_slop). Claim sm4sh.ground.run-off-end
f32 sm4sh_run_off_slop(const World *w, const Entity *e)
{
    (void)w;
    const Sm4shExt *x = sm4sh_cext(e);
    return x->status == S4ST_RUN && x->pad.stick[0] * (f32)e->posture.facing > CLIFF_RUN_OFF_STICK ? 0.01F : 0.0F;
}

static void env_update(World *w, Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    const Diamond last = e->coll.diamond;
    const bool was_air = e->situation == SM_AIR;
    x->wall_touch = 0;
    e->coll.diamond_prev = e->coll.diamond = e->situation == SM_GROUND ? ground_body(x) : kBody;
    if (x->status == S4ST_CREATED) return;
    // on the ledge the fighter is placed by its status (sm4sh_cliff.c), which may land it
    sm4sh_cliff_env(w, e);
    if (e->situation == SM_LEDGE) return;
    Sm4shCollOracle o;
    if (fed(w, e, &o)) {
        Situation s = o.ground ? SM_GROUND : SM_AIR;
        if (s != e->situation) sm4sh_set_situation(w, e, s);
        if (s == SM_GROUND && world_stage(w)) {
            f32 d;
            s32 line = env_floor_below(w, (Vec2){ o.pos.x, o.pos.y + 1.0F }, &d);
            if (line >= 0) {
                e->coll.floor_line = line;
                e->coll.floor_flags = world_line_flags(w, world_stage(w), line, 0);   // (a platform's pass flag)
            }
        }
        return;
    }
    if (!world_stage(w)) return;
    if (e->situation == SM_GROUND) {
        // The MSC's ground correct kinds (init_settings): 2 (cliff_stop above) stops at the floor's
        // end; 3 (Wait, Walk, Dash, Run, RunBrake, the turns, Ottotto) stops there too unless the stick
        // pushes on past it: Mario's dash with the stick held runs off FD, Fox's RunBrake and his dash
        // with the stick let go stop at the edge (claim sm4sh.ground.cliff-stop). A stop stands the
        // fighter 0.11 in from the end.
        f32 dx = e->posture.pos.x - e->posture.pos_prev.x;
        f32 dir = dx >= 0.0F ? 1.0F : -1.0F;
        bool kind3 = !cliff_stop(w, e);
        // a fast knockback slide (the damage energy moving the fighter that way) runs off too: Fox's Landing
        // out of a shine's launch slides off FD at 1.316 a frame with the stick let go, while slides at
        // 0.444 (hits_smash_000) and 0.35 (hits_grab) stop (fitted; claim sm4sh.ground.cliff-stop)
        bool run_off = kind3 && (x->pad.stick[0] * dir >= CLIFF_RUN_OFF_STICK ||
                                 (((x->en_on >> S4_KE_DAMAGE) & 1) && x->en[S4_KE_DAMAGE].speed[0] * dir >= CLIFF_SLIDE_OFF_SPEED));
        // the knockdown (DownBound, DownWait: msc script_920 / 934, ground correct kind 1) never stops at the floor's end: it slides off
        if (x->status == S4ST_DOWN_BOUND || x->status == S4ST_DOWN_WAIT) {
            run_off = true;
            f32 xe;
            s32 to = dx >= 0.0F ? 1 : -1;
            if (dx != 0.0F && floor_end(w, e, to, &xe) && (e->posture.pos.x - xe) * (f32)to > 0.0F) {   // (past the end: air on that tick; nrm_peach_dash 422)
                sm4sh_set_situation(w, e, SM_AIR);
                e->posture.pos.y += CLIFF_LEAVE_Y;
                return;
            }
        }
        // Damage and SlipDamage (msc script_783 / 1934: ground correct kind 1) slide off the floor's end however slow, into MissFoot
        // (mech_trip_tl_edge_f326s360d410 438: 0.913 a frame; claim sm4sh.damage.miss-foot)
        if (x->status == S4ST_DAMAGE || x->status == S4ST_SLIP_DAMAGE) run_off = true;
        // an MSC special whose ground correct is kind 1 (GROUND: it runs off the floor, Jigglypuff's Rollout over FD's edge, sp_purin_n_*; Sonic's Spin Dash
        // slide, the sweep's sonic sp_s 406: claim sm4sh.sonic.dash-edge)
        // (and the Mii Brawler's Counter Throw dash, off FD's end into its air form: mii_b_lw3 444; claim sm4sh.mii.counter-throw)
        if (sm4sh_msc_status(w, e, x->status) && x->mw.ground_correct == 1 &&
            (sm4sh_msc_s4m_fighter(w, e) || sm4sh_msc_s4s_fighter(w, e) || sm4sh_msc_mii_fighter(w, e)))
            run_off = true;
        // Bowser Jr.'s Clown Kart drive (0x159: its init sets_correct kind 1) drives off the floor's end, into its hop off the ledge (sp_koopajr_s_dash 490;
        // claim sm4sh.koopajr.kart-kinetics)
        if (x->status == 0x159 && x->mw.ground_correct == 1 && sm4sh_msc_status(w, e, x->status) && !strcmp(sm4sh_char(w, e)->base.name, "koopajr")) run_off = true;
        // Pac-Man's Pac-Jump start (ground correct kind 0) and Fire Hydrant (kind 5) leave the floor from the status's second tick: the game's
        // ground module reads such a fighter as in the air (sp_pacman_hi 381, sp_pacman_lw 381; claim sm4sh.pacman.liftoff)
        // (the Fire Hydrant's only at its start: he lands on the hydrant later in the status and stays there, sp_pacman_lw 407 .. 426)
        if (sm4sh_msc_s4q_fighter(w, e) && x->status_frame >= 1.0F &&
            (x->status == sm4sh_char(w, e)->msc_first + 2 || (x->status == sm4sh_char(w, e)->msc_first + 3 && x->status_frame < 2.0F) ||
             (x->status == 0x15D && x->mw.ground_correct == 5))) {   // (and the Power Pellet's move, kind 5: sp_pacman_s_hold 421, s_tap 403)
            sm4sh_set_situation(w, e, SM_AIR);
            return;
        }
        if (!env_ground(w, e, run_off ? SM_EDGE_RUN_OFF : SM_EDGE_STOP)) {
            sm4sh_set_situation(w, e, SM_AIR);
            e->posture.pos.y += CLIFF_LEAVE_Y;   // the first airborne record stands 0.02 above FD (claim sm4sh.ground.leave-y)
            return;
        }
        // a stop holds the fighter 0.11 in from the floor's end: moving on toward it (a roll pushing into the
        // edge every frame) it stays exactly there (edges_roll_mario: -86.79 each frame of the roll's end)
        if (!run_off) {
            f32 xe, step = e->posture.pos.x - e->posture.pos_prev.x;
            u32 ms = e->coll.mask_stat;
            s32 to = (ms & SM_COLL_EDGESTOP_L) ? -1 : (ms & SM_COLL_EDGESTOP_R) ? 1 : step > 0.0F ? 1 : -1;
            if ((step != 0.0F || (ms & (SM_COLL_EDGESTOP_L | SM_COLL_EDGESTOP_R))) && floor_end(w, e, to, &xe)) {
                f32 lim = xe - (f32)to * CLIFF_STOP_INSET;
                if ((e->posture.pos.x - lim) * (f32)to > 0.0F) e->posture.pos.x = lim;
            }
        }
        if (x->status == S4ST_OTTOTTO || x->status == S4ST_OTTOTTO_WAIT) {
            // a teetering fighter stands 0.96 in from the end, from the tick after Ottotto begins
            // (claim sm4sh.ground.ottotto-snap: Mario and Fox at -85.94 on FD, -25.538 on
            // Battlefield's left platform)
            f32 xe;
            if (floor_end(w, e, e->posture.facing, &xe)) {
                f32 in = xe - (f32)e->posture.facing * OTTOTTO_INSET;
                if ((e->posture.pos.x - in) * (f32)e->posture.facing > 0.0F) e->posture.pos.x = in;
            }
        }
    } else {
        e->coll.diamond = air_body(w, e);
        // the sweeps start from the shape the body had last tick: from the fixed 16-unit shape a small fighter's head
        // started inside a slanted underside it was still below, and moved on through it (Pikachu's Quick Attack under
        // FD's edge; the fuzzer's ceil_through)
        // (the head only: with last tick's sides too, Kirby's Final Cutter under Yoshi's Story was put 63 units aside)
        if (was_air && last.top > 0.0F) e->coll.diamond_prev.top = last.top;
        // The side points sweep from where this tick's shape puts them at last tick's position (the shape's change is not
        // a move): the fixed shape's side height (8) against this tick's posed one (Mario's JumpAerial: 3.7) swept the side
        // point 4.3 down across a slope the body was rising through from below, and the slope's corner rule (sm_env.c
        // wall_test) put the body at the stage's far wall: SSB64's Yoshi's Story, 50 units in one tick (PB-S-CARRY).
        e->coll.diamond_prev.left = e->coll.diamond.left;
        e->coll.diamond_prev.right = e->coll.diamond.right;
        e->coll.diamond_prev.side_y = e->coll.diamond.side_y;
        u32 ev = env_air(w, e, 0);
        sm4sh_wall_touch(w, e, e->posture.pos_prev.y + last.side_y);   // (the walls this move touched: sm4sh_wall.c)
        if (ev & SM_ENV_LANDED) {
            // Drill Rush's rush (ground correct kind 5, in the air from its first tick at the floor's height): not landed while nothing moves it down
            // (sp_metaknight_s_miss 415 .. 463: the probe's ground flag stays down at y 0.01; claim sm4sh.s4p.drill-air; Pac-Man's Pac-Jump and Fire Hydrant leave the floor the same way, sp_pacman_hi 381)
            f32 sp[2];
            sm4sh_sum_speed(e, sp);
            bool hover = sm4sh_msc_status(w, e, x->status) && (x->mw.ground_correct == 5 || (x->mw.ground_correct == 0 && sm4sh_msc_s4q_fighter(w, e))) && (sm4sh_msc_s4p_fighter(w, e) || sm4sh_msc_s4q_fighter(w, e)) && sp[1] >= 0.0F;
            if (!hover) sm4sh_set_situation(w, e, SM_GROUND);
        }
    }
}

void sm4sh_env_update(World *w, Entity *e)
{
    env_update(w, e);
    sm4sh_air_frames(w, e);
    speed_y_stable(w, e);
}
