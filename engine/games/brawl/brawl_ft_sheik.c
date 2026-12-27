// brawl_ft_sheik.c — Sheik's specials (brawl_uniq.h): Needle Storm (0x112 start, 0x117 the charge, 0x118 the throw, 0x119 the cancel), Chain (0x113 start,
// 0x11A the swing, 0x11B the retreat), Vanish (0x114 start, 0x11C the teleport, 0x11D the arrival) and Transform (0x115, then Zelda's body: brawl_players.c;
// the arrival 0x11E). The classes are ft_sheik.rel's (module 104 in our dumps, ftSheikStatusUniqProcess*; Sheik shares the module with Zelda and,
// as far as the probe shows, her kinetic types 100 / 101 / 103 are her own). Read with tools/brawl_lift.py (docs/porting/brawl.md step 4), checked against
// the Dolphin probe (tests/brawl/sp_sheik_*). The needles and the Chain are in brawl_art_sheik.c. Constants: brawl_article.c kSheikParams (claim
// brawl.sheik.params). The Final Smash (Light Arrow, 0x116) is not ported.
#include <stdio.h>
#include <stdlib.h>
#include "brawl_uniq.h"

#include "brawl_article.h"
#include "brawl_article_int.h"
#include "brawl_fighter.h"
#include "brawl_math.h"
#include "brawl_skel.h"
#include "brawl_status.h"
#include "gen/brawl_sheik_chain.h"
#include "sm_devenv.h"

enum {
    SH_N = 0x112, SH_S = 0x113, SH_HI_START = 0x114, SH_LW = 0x115, SH_N_LOOP = 0x117, SH_N_SHOOT = 0x118, SH_N_END = 0x119, SH_S_LOOP = 0x11A, SH_S_END = 0x11B,
    SH_HI_MOVE = 0x11C, SH_HI_END = 0x11D, SH_LW_IN = 0x11E
};

static f32 icf(World *w, Entity *e, s32 ic) { return brawl_ic_basic_f(w, e, ic); }
static bool air(const Entity *e) { return e->situation == SM_AIR; }
static bool ra_bit(const BrawlExt *x, int n) { return (x->ra_bit[n / 32] >> (n % 32)) & 1; }
static void ra_off(BrawlExt *x, int n) { x->ra_bit[n / 32] &= ~(1u << (n % 32)); }
static void enable(BrawlExt *x, int id) { x->en_on |= 1u << id; }
static void disable(BrawlExt *x, int id) { x->en_on &= ~(1u << id); }
static f32 atan2r(f32 y, f32 x) { return BRAWL_FIDX_TO_RAD(brawl_atan2_fidx(y, x)); }
static void chain_update(World *w, Entity *e, s32 status);
enum { CH_ARTICLE = 2 };
static bool needle_status(s32 st) { return st == SH_N || st == SH_N_LOOP || st == SH_N_SHOOT || st == SH_N_END; }

static void sum_speed(const BrawlExt *x, f32 out[2])
{
    out[0] = out[1] = 0.0F;
    for (int i = 0; i < BRAWL_KE_COUNT; i++)
        if ((x->en_on >> i) & 1) {
            out[0] += x->en[i].speed[0];
            out[1] += x->en[i].speed[1];
        }
}
static void clear_speed_all(BrawlExt *x)
{
    for (int i = 0; i < BRAWL_KE_COUNT; i++) x->en[i].speed[0] = x->en[i].speed[1] = 0.0F;
}
static f32 vangle(f32 ax, f32 ay, f32 bx, f32 by) { return atan2r(sm_absf(ax * by - ay * bx), ax * bx + ay * by); }

// --- kinetic types ------------------------------------------------------------------------------------------------

// Her own types (100 and up; the probe, claim brawl.sheik.kinetic): 100 the Chain's start in the air (gravity as it was, the stick's drift gone: the
// energies on are the root motion, gravity, the damage and the ground movement), 101 the Vanish's start in the air (gravity from the summed y at
// -IC 4007 with the floor -IC 4008, the stop energy from the summed x), 102 the teleport (as Zelda's 103), 103 Transform in the air (-IC 4020, floor -IC 4021)
static bool sheik_kinetic(World *w, Entity *e, s32 type, const f32 sum[2], s32 prev)
{
    (void)prev;
    BrawlExt *x = brawl_ext(e);
    if (type < 100 || type > 103) return false;
    if (type == 102) {   // the teleport: the summed speed is held in the stop energy (mode 22, no acceleration, stable and limit the speed itself)
        BrawlEnergy *st = &x->en[BRAWL_KE_STOP];
        brawl_ke_reset(w, e, BRAWL_KE_STOP, 22, sum[0], sum[1]);
        st->accel[0] = st->accel[1] = 0.0F;
        st->stable[0] = sum[0];
        st->stable[1] = sum[1];
        st->limit[0] = sum[0];
        st->limit[1] = sum[1];
        return true;
    }
    if (type == 100) {
        brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, sum[1]);
        x->en[BRAWL_KE_MOTION].speed[0] = sum[0];
        x->en[BRAWL_KE_MOTION].speed[1] = 0.0F;
        enable(x, BRAWL_KE_MOTION);
        disable(x, BRAWL_KE_CONTROL);
        disable(x, BRAWL_KE_STOP);
        return true;
    }
    brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, sum[1]);
    brawl_ke_reset(w, e, BRAWL_KE_STOP, 7, sum[0], 0.0F);
    BrawlEnergy *g = &x->en[BRAWL_KE_GRAVITY];
    if (type == 101) {
        g->accel[1] = -icf(w, e, 4007);
        g->stable[1] = icf(w, e, 4008);
        g->limit[1] = icf(w, e, 4008);
    } else {
        g->accel[1] = -icf(w, e, 4020);
        g->stable[1] = icf(w, e, 4021);
        g->limit[1] = icf(w, e, 4021);
    }
    return true;
}
static bool sheik_no_env(s32 type) { return type >= 100 && type <= 103; }

// --- the statuses ---------------------------------------------------------------------------------------------------

// ref: ftSheikStatusUniqProcessSpecialHiMove::initStatus (0x8108E6E8): the teleport's heading (Zelda's Farore's Wind has the same: brawl_ft_zelda.c)
// from the stick: its length (at most 1) against the dead zone (IC 4009) or the stick pointing out of the floor she stands on, or a platform: she
// leaves the ground; a short stick goes straight up at the full length; the speed is IC 4011 + IC 4010 x that length, along the stick (mirrored by
// her facing). On the ground with the stick into the floor she slides along it. The stop energy takes the speed alone.
static void himove_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    f32 sx = x->pad.stick[0], sy = x->pad.stick[1];
    f32 m2 = sx * sx + sy * sy;
    f32 len = m2 <= 1.17549435e-38F ? 0.0F : sm_sqrtf(m2);
    if (len > 1.0F) len = 1.0F;
    f32 dead = icf(w, e, 4009);
    bool lift = true;
    if (!(len < dead) && !air(e)) {
        Vec2 n = e->coll.floor_normal;
        lift = vangle(n.x, n.y, sx, sy) <= 1.5707964F || (e->coll.floor_flags & SM_SURF_PASS);   // (a stick along the floor lifts: the game's atan2 gives a hair under a right angle)
    }
    if (len > dead && sm_absf(sx) > 0.001F) {   // (Posture.setStickLR(0.0), updateRotYLr: she turns to the stick)
        if (sx > 0.0F) e->posture.facing = 1;
        else e->posture.facing = -1;
    } else if (!(len > dead)) {
        // (a short stick: the facing is kept)
    }
    f32 l = (f32)e->posture.facing;
    f32 vx, vy = 0.0F, ang, s, c;
    if (lift) {
        if (len > dead) {
            ang = atan2r(sy, sx * l);
        } else {
            ang = 1.5707964F;
            len = 1.0F;
        }
        brawl_sincos_fidx(BRAWL_RAD_TO_FIDX(ang), &s, &c);
        brawl_set_situation(w, e, SM_AIR);
        x->correct = 5;
        f32 spd = icf(w, e, 4011) + icf(w, e, 4010) * len;
        vy = spd * s;
        vx = spd * c * l;
    } else {
        ang = atan2r(sy, sx * l);
        brawl_sincos_fidx(BRAWL_RAD_TO_FIDX(ang), &s, &c);
        vx = (icf(w, e, 4011) + icf(w, e, 4010) * len) * c * l;
    }
    clear_speed_all(x);
    x->en[BRAWL_KE_STOP].speed[0] = vx;
    x->en[BRAWL_KE_STOP].speed[1] = vy;
    enable(x, BRAWL_KE_STOP);
}

static bool sheik_init(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    f32 s[2];
    switch (status) {
    case SH_S:   // ref: ftSheikStatusUniqProcessSpecialSStart::initStatus (0x8108D478)
        brawl_change_kinetic(w, e, air(e) ? 100 : 15);
        x->sh_ang = 0.0F;
        x->sh_off = x->sh_shot_hb = x->sh_snd = 0;
        x->sh_rehit = 0;
        x->ra_float[5] = 0.0F;
        return true;
    case SH_S_LOOP:   // ref: ftSheikStatusUniqProcessSpecialSLoop::initStatus (0x8108DA7C): RA-Basic 4 from the constants' +1 of word 32
        x->sh_rehit = brawl_ic_basic_i(w, e, 24001);
        x->sh_snd = 0;
        return true;
    case SH_HI_START:   // ref: ftSheikStatusUniqProcessSpecialHiStart::initStatus (0x8108E4FC): in the air the rise is the common data's first float (IC 4006)
        if (air(e)) {
            sum_speed(x, s);
            clear_speed_all(x);
            x->en[BRAWL_KE_GRAVITY].speed[1] = icf(w, e, 4006);
            enable(x, BRAWL_KE_GRAVITY);
            x->en[BRAWL_KE_STOP].speed[0] = s[0];
            x->en[BRAWL_KE_STOP].speed[1] = 0.0F;
            enable(x, BRAWL_KE_STOP);
        }
        return true;
    case SH_LW:   // ref: ftSheikStatusUniqProcessSpecialLw::initStatus (0x8108F340), the out-animation only
        sum_speed(x, s);
        clear_speed_all(x);
        x->en[BRAWL_KE_STOP].speed[0] = s[0] / icf(w, e, 4018);
        x->en[BRAWL_KE_STOP].speed[1] = 0.0F;
        enable(x, BRAWL_KE_STOP);
        if (air(e)) {
            x->en[BRAWL_KE_GRAVITY].speed[1] = s[1] / icf(w, e, 4019);
            enable(x, BRAWL_KE_GRAVITY);
        }
        return true;
    case SH_LW_IN:   // (no kinetic type in its script: the Wait the sleeping body had, the ground stop energy and the common ones; in the air the fall it was put in)
        if (!air(e)) brawl_change_kinetic(w, e, 6);
        return true;
    case SH_HI_MOVE:
        himove_init(w, e);
        return true;
    case SH_HI_END: {   // ref: ftSheikStatusUniqProcessSpecialHiEnd::initStatus (0x8108EF70): the speed is kept at IC 4013 of its length
        sum_speed(x, s);
        f32 k = icf(w, e, 4013);
        if (!air(e)) {
            brawl_change_kinetic(w, e, 6);
            x->en[BRAWL_KE_STOP].speed[0] = s[0] * k;
            x->en[BRAWL_KE_STOP].speed[1] = 0.0F;
        } else {
            brawl_change_kinetic(w, e, 10);
            x->en[BRAWL_KE_GRAVITY].speed[1] = s[1] * k;
            x->ra_float[8] = x->en[BRAWL_KE_GRAVITY].accel[1];
            x->en[BRAWL_KE_STOP].speed[0] = s[0] * k;
            x->en[BRAWL_KE_STOP].speed[1] = 0.0F;
        }
        x->hidden = 0;   // (as Zelda's arrival, ftZeldaStatusUniqProcessSpecialHi3::initStatus: Visibility.setWhole(1); the script turns it on only in its exit; claim brawl.sheik.vanish-visible)
        return true;
    }
    default: return true;
    }
}

// ref: ftSheikStatusUniqProcessSpecialN::exitStatus (0x80A47468): out of the needle statuses the needle in her hand goes; SpecialNShoot::exitStatus
// (0x80A4799C): the count is cleared
static bool sheik_exit(World *w, Entity *e, s32 status, s32 next)
{
    BrawlExt *x = brawl_ext(e);
    if (status == SH_N || status == SH_N_LOOP || status == SH_N_END) {
        if (next != SH_N && !(next >= SH_N_LOOP && next <= SH_N_END)) brawl_art_remove_index(w, e, 1);
        return true;
    }
    if (status == SH_N_SHOOT) {
        x->la_int[64] = 0;
        return true;
    }
    // (the teleport shows the body again when it ends anywhere but in the arrival, as Zelda's Hi2::exitStatus)
    if (status == SH_HI_MOVE && next != SH_HI_END) {
        x->hidden = 0;
        return true;
    }
    // ref: ftSheikStatusUniqProcessSpecialSStart::exitStatus (0x8108D904) and SpecialSLoop::exitStatus (0x8108E430): into the air tether (Air_Lasso_Reach, 0x80)
    // the Chain is made if it isn't out; into the swing or the tether's hang (0x11A, 0x81) and out of the swing into its end the article stays; anywhere else it goes
    if (status == SH_S || status == SH_S_LOOP) {
        if (status == SH_S && next == 0x80) {
            if (!brawl_owner_article(w, e, CH_ARTICLE)) brawl_art_make(w, e, CH_ARTICLE, NULL);
        } else if (!(next == 0x81 || (status == SH_S && next == SH_S_LOOP) || (status == SH_S_LOOP && next == SH_S_END))) {
            brawl_art_remove_index(w, e, CH_ARTICLE);
        }
        return true;
    }
    return false;
}

// ref: ftSheikStatusUniqProcessSpecialN(Shoot)::checkDamage (0x80A4756C, 0x80A47A28): hit, she drops the needles she has charged (made with RA-Bit 18
// up: they start as drops) and the one in her hand goes. The hit goes on
static bool sheik_hold(World *w, Entity *e, s32 status, f32 damage)
{
    (void)damage;
    BrawlExt *x = brawl_ext(e);
    if (!needle_status(status)) return false;
    x->ra_bit[0] |= 1u << 18;
    if (status != SH_N_SHOOT) brawl_art_remove_index(w, e, 1);
    for (s32 i = 0; i < x->la_int[64]; i++) {
        Entity *n = brawl_art_make(w, e, 0, NULL);
        if (n) brawl_art(n)->fresh = 0;   // (made while the hit resolves: it moves on the next frame)
    }
    x->la_int[64] = 0;
    x->la_bit[1] &= ~(1u << (61 - 32));
    return false;
}

// ref: ftSheikStatusUniqProcessSpecialSLoop::execStatus (0x8108DAE0): the aim. The stick's angle (atan2(y, x x lr) in degrees, at most 359) is followed by
// RA-Float 4 at IC 3250 of the difference a frame, its length (at most 1) by RA-Float 5 the same way. The pose is the Start's (the old animation, the 2nd one)
// at the frame 4 + 0.0556 x angle, blended at the weight 1 - the old RA-Float 5 (Motion.setWeightRate(1 - RA-Float 5 - Motion.getPrevWeight()),
// Motion.set2ndRate(4 + 0.0556 x angle - Motion.get2ndFrame())): the arm and the body turn to where the chain is aimed. Claim brawl.sheik.loop-aim
static void loop_aim(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    f32 lr = (f32)e->posture.facing;
    f32 sx = x->pad.stick[0], sy = x->pad.stick[1];
    f32 t = atan2r(sy, sx * lr);
    if (t < 0.0F) t += 6.2831855F;
    f32 target = 57.29578F * t;
    if (target > 359.0F) target = 359.0F;
    f32 diff = target - x->sh_ang;
    if (diff > 180.0F) diff -= 360.0F;
    else if (diff < -180.0F) diff += 360.0F;
    f32 ang = x->sh_ang + diff * icf(w, e, 3250);
    if (ang > 360.0F) ang -= 360.0F;
    else if (ang < 0.0F) ang += 360.0F;
    x->sh_ang = ang;
    f32 q = sx * sx + sy * sy, mag = q <= 1.17549435e-38F ? 0.0F : sm_sqrtf(q);
    if (mag > 1.0F) mag = 1.0F;
    f32 old = x->ra_float[5];
    x->ra_float[5] = old + icf(w, e, 3250) * (mag - old);
    if (x->motion2 >= 0) {
        x->weight_rate = 1.0F - old - x->weight;
        x->rate2 = 4.0F + 0.0556F * ang - x->frame2;
    }
}

static bool sheik_exec(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    if (status == SH_S_LOOP && e->sm.frame >= 1.0F) loop_aim(w, e);
    if (status == SH_LW || status == SH_LW_IN) {
        // Transform: at the end of the out-animation the player's other body (Zelda) takes over and plays her in-animation (brawl_players.c;
        // divergence brawl.forms.swap). Without another body (a match of Sheik alone) the move just ends
        if (status == SH_LW && brawl_form_exec(w, e)) return true;
        if (status == SH_LW_IN && brawl_form_in_exec(w, e)) return true;
        if (x->motion_ended && x->pending_status < 0) x->pending_status = air(e) ? BST_FALL : BST_WAIT;
        return true;
    }
    // ref: ftSheikStatusUniqProcessSpecialNShoot::execStatus (0x80A477B4): the script's RA-Bit 17 every third frame (the counter at 2)
    if (status == SH_N_SHOOT) {
        if (x->ra_int[0] % 3 == 2) x->ra_bit[0] |= 1u << 17;
        x->ra_int[0]++;
    }
    return true;
}

// ref: ftSheikStatusUniqProcessSpecialNShoot::execFixPosCounter (0x80A47850): with the bit up a needle leaves, while she has any
// SpecialHiMove::execFixPosCounter (0x8108EB6C): in the air a surface touched that the summed speed meets at more than 90 + IC 24008 degrees (head on)
// ends the teleport (RA-Bit 18); SpecialHiEnd::execFixPosCounter (0x8108F11C): in the air, with the script's RA-Bit 17 the stop energy's limit is
// IC 3032 x IC 4012 and gravity runs again, else gravity's speed falls off by a tenth a frame and stands still
static bool sheik_fixpos_pre(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    if (status == SH_N_SHOOT) {
        if (ra_bit(x, 17)) {
            ra_off(x, 17);
            if (x->la_int[64] > 0) {
                brawl_art_make(w, e, 0, NULL);
                x->la_int[64]--;
            }
        }
        return true;
    }
    if (status == SH_HI_MOVE) {
        if (!air(e)) return true;
        u32 m = e->coll.mask_curr;
        Vec2 n = { 0.0F, 0.0F };
        bool touch = false;
        if (m & SM_COLL_CEIL) n = e->coll.ceil_normal, touch = true;
        else if (m & (SM_COLL_LWALL | SM_COLL_RWALL)) n = (m & SM_COLL_RWALL) ? e->coll.rwall_normal : e->coll.lwall_normal, touch = true;
        else if (m & SM_COLL_FLOOR) n = e->coll.floor_normal, touch = true;
        if (touch) {
            f32 s[2];
            sum_speed(x, s);
            if (vangle(s[0], s[1], n.x, n.y) > 0.017453292F * (90.0F + (f32)brawl_ic_basic_i(w, e, 24008))) x->ra_bit[0] |= 1u << 18;
        }
        return true;
    }
    return false;
}

// ref: ftSheikStatusUniqProcessSpecialHiMove::execFixPos (0x8108EE28): the head-on touch goes on to the arrival
static bool sheik_fixpos(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    // The Chain never outlives her moves: out of the statuses it belongs to (the move's three, the air tether's four) a line still out is taken in at once
    // (claim brawl.sheik.chain-life; the exit hooks do the same on a change, this catches the paths they miss). The air tether's line is also taken in once it
    // has lasted longer than a tether can (its 180 ticks of hang and the rewind). The move's own statuses have no such limit: the swing goes on for as long as
    // B is held (claim brawl.sheik.chain-hold: the probe holds it 448 ticks). (The tether's test once read `status >= 0x80` alone, which the move's own statuses
    // 0x113..0x11B also pass: its count, stepped here and in chain_update, took the line away after 130 ticks of a held swing.)
    bool tether_st = status >= 0x80 && status <= 0x83;
    bool chain_st = status == SH_S || status == SH_S_LOOP || status == SH_S_END || tether_st;
    Entity *chain = brawl_owner_article(w, e, CH_ARTICLE);
    if (chain && !chain_st) brawl_art_remove_index(w, e, CH_ARTICLE);
    else if (chain && tether_st && ++brawl_art(chain)->ch_age > 260) brawl_art_remove_index(w, e, CH_ARTICLE);
    if (status == SH_HI_END) {   // (the probe sees the script's RA-Bit 17 in the frame it is raised: run after the scripts)
        if (!air(e)) return true;
        BrawlEnergy *g = &x->en[BRAWL_KE_GRAVITY];
        if (ra_bit(x, 17)) {
            BrawlEnergy *st = &x->en[BRAWL_KE_STOP];
            st->limit[0] = icf(w, e, 3032) * icf(w, e, 4012);
            st->limit[1] = 0.0F;
            g->accel[1] = x->ra_float[8];
        } else {
            g->speed[1] = g->speed[1] - g->speed[1] / 10.0F;
            g->accel[1] = 0.0F;
        }
        return true;
    }
    if (status == SH_S || status == SH_S_LOOP || status == SH_S_END) {
        chain_update(w, e, status);
        return true;
    }
    if (status != SH_HI_MOVE) return false;
    if (ra_bit(x, 18)) {
        ra_off(x, 18);
        x->pending_status = SH_HI_END;
    }
    return true;
}


// --- the Chain -------------------------------------------------------------------------------------------------------
// The game's rope is the Chain article's (wnSheikIronWire) secondary-physics line: seven nodes (her hand's, then six, 4.5 / 4 / 4 / 4 / 4 / 8 apart: the matrices 18..24
// of the model in the probe, tick by tick), and her four hitboxes ride on four points of it (the hand's, nodes 2 and 4, the middle of the last two) as they were
// a tick before (ftSheikStatusUniqProcessSpecialSStart / SpecialSLoop::execFixPosCounter, 0x8108D54C / 0x8108DD88: Attack.setOffset from
// Link.getParentModelNodeGlobalPosition(6, n, 1), which reads the model without refreshing it). The game's solver (ph2ndaryController / ph2ndaryWorld, a Havok-fed
// position solver with inertia terms) isn't ported (divergence brawl.sheik.chain-rope); the rope here is
//   the shot (article status 1): the tip goes out 3 a tick along her facing from her hand, each node behind it 8 / 12 / 16 / 20 / 24 / 28.5 back along the line (a node
//     that would still lie more than 2.5 behind her hand waits at it): the probe's shot to the unit;
//   the fall (3): the six free nodes follow the node before with the follow-through the probe shows (a part of their own last step, a part of the node before's
//     step now and before, of the hand's step), fall by a constant, are brought back to their length from the node before (the hand first), and lie on the floor
//     under them; a fit to ten recordings (tools/shkrope in the lessons), good to about one unit in the swing's first ticks;
//   the takeup (4): the same, with one more node a tick pulled into her hand from the second tick on.
// The hitboxes are up while a point of them moves faster than the constants' 0.75 (w32 +6, IC 4005) and for at most IC 24001 (20) ticks from when they were set up
// (SpecialSLoop::execFixPosCounter's RA-Basic 4 and RA-Bit 22).
enum { CH_NODES = 7, CH_SEGS = 6 };
static const f32 kChLen[CH_SEGS] = { 4.5F, 4.0F, 4.0F, 4.0F, 4.0F, 8.0F };
// the distance of each node from the tip along the straight line (the shot)
static const f32 kChBack[CH_NODES] = { 28.5F, 24.0F, 20.0F, 16.0F, 12.0F, 8.0F, 0.0F };

static bool chain_hand(World *w, Entity *e, f32 out[2], f32 axis[2])
{
    Mat43 m[SM_MAX_BONES];
    u32 nb = brawl_skel_pose(w, e, m);
    const BrawlChar *c = brawl_char(w, e);
    u32 bone = c->narticles > CH_ARTICLE && c->art[CH_ARTICLE].bone > 0 ? (u32)c->art[CH_ARTICLE].bone : 30;
    if (bone >= nb) return false;
    out[0] = m[bone].m[3][0];
    out[1] = m[bone].m[3][1];
    // (the model's HaveN, the first of her four points, sits 0.5 along the hand bone's own z axis: the probe, tick by tick)
    axis[0] = m[bone].m[2][0];
    axis[1] = m[bone].m[2][1];
    return true;
}

// the offset (in the bone's space, as brawl_hit.c's hitbox_centre reads it) that puts a hitbox at the world point p
static Vec3 hb_offset_for(const Mat43 *b, Vec3 p)
{
    Vec3 d = v3(p.x - b->m[3][0], p.y - b->m[3][1], p.z - b->m[3][2]);
    f32 o[3];
    for (int i = 0; i < 3; i++) {
        f32 l2 = b->m[i][0] * b->m[i][0] + b->m[i][1] * b->m[i][1] + b->m[i][2] * b->m[i][2];
        o[i] = l2 > 0.0F ? (d.x * b->m[i][0] + d.y * b->m[i][1] + d.z * b->m[i][2]) / sm_sqrtf(l2) : 0.0F;
    }
    return v3(o[0], o[1], o[2]);
}

// Attack.clear / Attack.set of her four parts (the part keeps its data; set makes it a new hitbox again)
static void chain_attacks(Entity *e, bool on)
{
    for (u32 i = 0; i < 4; i++) {
        Hitbox *hb = &e->hit.hb[i];
        if (on && hb->state == SM_HB_OFF && hb->damage > 0.0F) {
            hitbox_clear_records(hb);   // (Attack.set makes a new attack: a victim of the one before can be hit again)
            hb->state = SM_HB_NEW;
        } else if (!on && hb->state != SM_HB_OFF) hb->state = SM_HB_OFF;
    }
}

// The fall's fitted constants (the probe's ten recordings, tools/shkrope.py of the lessons): the part of a node's own last step it keeps, of the hand's step it
// takes, of the node before's step now and before it follows, the pull down a tick, how much of a step along the floor a node that touched it keeps (1 minus the
// friction), and how much of the way back to its length the node is brought (the other part moves the node before)
static const struct {
    f32 g, keep[CH_SEGS], pw[CH_SEGS], fric, wb[CH_SEGS], fol[CH_SEGS], fol2[CH_SEGS];
    s32 iters;
} kRope = {
    0.18F, { 0.772F, 0.91875F, 0.2275F, 0.5652F, 0.2297F, 0.0F }, { 0.286F, 0.14375F, 0.0F, 0.0231F, 0.0F, 0.0F }, 0.85625F,
    { 1.0F, 0.76875F, 0.9375F, 1.0F, 0.76875F, 0.2822F }, { 1.225F, 0.35875F, 0.387F, 0.3072F, 0.81047F, 0.5613F }, { 0.11F, -0.0569F, -0.1107F, 0.0F, -0.2391F, 0.2207F }, 6
};

// the floor under a node that was at (x, y) a tick ago: its height, or a very low one with none (the stage's surface plus the rope's own thickness, the probe: it lies
// 0.05 above)
static f32 rope_floor(World *w, f32 x, f32 y)
{
    f32 d;
    s32 ln = env_floor_below(w, (Vec2){ x, y }, &d);
    return ln >= 0 ? y + d + 0.05F : -1.0e9F;
}

// the rope after the shot: one tick of the fall / takeup. `nabs` nodes (the takeup's) are in her hand
static bool rope_fall(World *w, BrawlArtExt *x, const f32 H[2], s32 nabs, bool from_rest)
{
    f32 cur[CH_NODES][2], prv[CH_NODES][2], nw[CH_NODES][2];
    for (int k = 0; k < CH_NODES; k++) {
        cur[k][0] = x->ch_node[k][0];
        cur[k][1] = x->ch_node[k][1];
        prv[k][0] = x->ch_prev[k][0];
        prv[k][1] = x->ch_prev[k][1];
    }
    f32 dh0 = H[0] - cur[0][0], dh1 = H[1] - cur[0][1];
    if (from_rest)   // (the fall's first tick starts from rest in her hand's frame: the nodes keep the hand's own step, nothing of the shot's)
        for (int k = 0; k < CH_NODES; k++) {
            prv[k][0] = cur[k][0] - dh0;
            prv[k][1] = cur[k][1] - dh1;
        }
    nw[0][0] = H[0];
    nw[0][1] = H[1];
    bool touch = false;
    for (int k = 1; k < CH_NODES; k++) {
        const int j = k - 1;
        if (k <= nabs) {
            nw[k][0] = H[0];
            nw[k][1] = H[1];
            continue;
        }
        f32 pdx = nw[k - 1][0] - cur[k - 1][0], pdy = nw[k - 1][1] - cur[k - 1][1];
        f32 pd2x = cur[k - 1][0] - prv[k - 1][0], pd2y = cur[k - 1][1] - prv[k - 1][1];
        f32 vx = (cur[k][0] - prv[k][0]) * kRope.keep[j] + dh0 * kRope.pw[j] + pdx * kRope.fol[j] + pd2x * kRope.fol2[j];
        f32 vy = (cur[k][1] - prv[k][1]) * kRope.keep[j] + dh1 * kRope.pw[j] + pdy * kRope.fol[j] + pd2y * kRope.fol2[j];
        f32 nx = cur[k][0] + vx, ny = cur[k][1] + vy - kRope.g;
        f32 fl = rope_floor(w, nx, cur[k][1]);
        if (ny < fl) {
            ny = fl;
            nx = cur[k][0] + (nx - cur[k][0]) * (1.0F - kRope.fric);
            touch = true;
        }
        nw[k][0] = nx;
        nw[k][1] = ny;
    }
    for (int it = 0; it < kRope.iters; it++)
        for (int k = nabs + 1; k < CH_NODES; k++) {
            f32 *a = nw[k - 1], *b = nw[k];
            f32 dx = b[0] - a[0], dy = b[1] - a[1], d = sm_sqrtf(dx * dx + dy * dy);
            if (d < 1.0e-6F) continue;
            f32 f = (d - kChLen[k - 1]) / d, wb = kRope.wb[k - 1];
            b[0] -= dx * f * wb;
            b[1] -= dy * f * wb;
            if (k > nabs + 1 && k > 1) {
                a[0] += dx * f * (1.0F - wb);
                a[1] += dy * f * (1.0F - wb);
            }
        }
    for (int k = 1 + nabs; k < CH_NODES; k++) {
        f32 fl = rope_floor(w, nw[k][0], cur[k][1]);
        if (nw[k][1] < fl) {
            nw[k][1] = fl;
            touch = true;
        }
    }
    for (int k = 0; k < CH_NODES; k++) {
        x->ch_prev[k][0] = cur[k][0];
        x->ch_prev[k][1] = cur[k][1];
        x->ch_node[k][0] = nw[k][0];
        x->ch_node[k][1] = nw[k][1];
    }
    return touch;
}

// the shot: the tip `reach` out along her facing, the nodes behind it (see above)
static void rope_shot(BrawlArtExt *x, const f32 H[2], f32 lr, f32 reach)
{
    for (int k = 0; k < CH_NODES; k++) {
        x->ch_prev[k][0] = x->ch_node[k][0];
        x->ch_prev[k][1] = x->ch_node[k][1];
        f32 d = reach - kChBack[k];
        if (d < -2.5F) d = 0.0F;
        x->ch_node[k][0] = H[0] + lr * d;
        x->ch_node[k][1] = H[1];
    }
    x->ch_node[0][0] = H[0];
    x->ch_node[0][1] = H[1];
}

// the four points the hitboxes ride, from the rope as it was at the end of the tick before
static void rope_hb_points(const f32 (*n)[2], const f32 ha[2], f32 out[4][2])
{
    out[0][0] = n[0][0] + 0.5F * ha[0];
    out[0][1] = n[0][1] + 0.5F * ha[1];
    out[1][0] = n[2][0];
    out[1][1] = n[2][1];
    out[2][0] = n[4][0];
    out[2][1] = n[4][1];
    out[3][0] = 0.5F * (n[5][0] + n[6][0]);
    out[3][1] = 0.5F * (n[5][1] + n[6][1]);
}

// The fighter's part, in her fix-position phase (the game's execFixPosCounter): the rope is the article's, stepped later in the same tick (brawl_sheik_chain_step), so
// it is here as the last tick left it (the hitboxes ride the points a tick late, as the probe has them) and its tick before's
static void chain_update(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    Entity *a = brawl_owner_article(w, e, CH_ARTICLE);
    if (status == SH_S) {
        // ref: ftSheikStatusUniqProcessSpecialSStart::execFixPosCounter (0x8108D54C): with no line out (Link.isLink(6) false) the parts her script made are taken
        // down (RA-Bit 22 says so); once the line is made they are set up again, in the same tick when it is made first. The probe: the ground start makes them in the
        // tick before the line (they come up with it), the air start's later script (frame 21) in the line's own tick (they stay); claim brawl.sheik.chain-parts
        if (!a) {
            bool any = false;
            for (u32 i = 0; i < 4; i++) any = any || e->hit.hb[i].state != SM_HB_OFF;
            if (any) {
                chain_attacks(e, false);
                x->sh_off = 2;
            }
        } else if (x->sh_off == 2) {
            chain_attacks(e, true);
            x->sh_off = 0;
        }
    }
    if (!a) return;
    BrawlArtExt *ax = brawl_art(a);
    f32 H[2], HA[2];
    if (!chain_hand(w, e, H, HA)) return;
    // --- the four points her hitboxes ride: the rope as the last tick left it; their speeds against the tick before's
    f32 hb[4][2], hbp[4][2], spd[4];
    if (ax->ch_init) {
        rope_hb_points(ax->ch_node, ax->ch_ha, hb);
        rope_hb_points(ax->ch_prev, ax->ch_hap, hbp);
    } else {
        for (int i = 0; i < 4; i++) hb[i][0] = hbp[i][0] = H[0] + (i == 0 ? 0.5F * HA[0] : 0.0F), hb[i][1] = hbp[i][1] = H[1] + (i == 0 ? 0.5F * HA[1] : 0.0F);
    }
    for (int i = 0; i < 4; i++) {
        f32 dx = hb[i][0] - hbp[i][0], dy = hb[i][1] - hbp[i][1];
        spd[i] = sm_sqrtf(dx * dx + dy * dy);
    }
    if (sm_dev_env(SM_DEV_SHEIK_DBG)) fprintf(stderr, "SHDBG spd %u st %d %.3f %.3f %.3f %.3f rehit %d off %d\n", (unsigned)w->tick, status, spd[0], spd[1], spd[2], spd[3], x->sh_rehit, x->sh_off);
    if (status == SH_S_LOOP) {
        // ref: ftSheikStatusUniqProcessSpecialSLoop::execFixPosCounter (0x8108DD88): the parts are up while a point moves faster than IC 4005 (RA-Bit 22 says
        // they are down); at most IC 24001 ticks from when they were set up (RA-Basic 4), then down for a tick; none moving: down at once
        f32 thr = icf(w, e, 4005);
        bool fast = false;
        for (int i = 0; i < 4; i++)
            if (spd[i] > thr) fast = true;
        if (x->sh_rehit > 0) {
            x->sh_rehit--;
            if (x->sh_rehit <= 0) {
                chain_attacks(e, false);
                x->sh_off = 1;
            }
        }
        if (fast) {
            if (x->sh_rehit <= 0) {
                x->sh_rehit = brawl_ic_basic_i(w, e, 24001);
                if (x->sh_off == 1) {
                    chain_attacks(e, true);
                    x->sh_off = 0;
                }
            }
        } else {
            bool any = false;
            for (u32 i = 0; i < 4; i++) any = any || e->hit.hb[i].state != SM_HB_OFF;
            if (any) {
                chain_attacks(e, false);
                x->sh_off = 1;
                x->sh_rehit = 0;
            }
        }
        // the swing's sound: the hand's point's speed (RA-Basic 5 a rest of ten ticks): 0x1034 slow, 0x1035 over 3, 0x1036 over 8
        if (x->sh_snd > 0) x->sh_snd--;
        else if (spd[0] > 1.0F) {
            x->sh_snd = 10;
            brawl_sound_play(w, e, spd[0] > 8.0F ? 4150u : spd[0] > 3.0F ? 4149u : 4148u);
        }
    }
    // her four parts' places
    if (status != SH_S_END) {
        Mat43 m[SM_MAX_BONES];
        u32 nb = brawl_skel_pose(w, e, m);
        for (u32 i = 0; i < 4; i++) {
            Hitbox *hb_ = &e->hit.hb[i];
            if (hb_->state == SM_HB_OFF || hb_->bone < 0 || (u32)hb_->bone >= nb) continue;
            hb_->offset = hb_offset_for(&m[hb_->bone], v3(hb[i][0], hb[i][1], 0.0F));
        }
    }
    ax->ch_age++;
}

// --- the circled stick: the game's baked shapes ---------------------------------------------------------------------------------
// The fit above keeps the rope plausible but not the game's arc when the stick is circled: there the game's rope settles within a turn into a shape
// that repeats every turn (claim brawl.sheik.chain-circle), which the fit misses by 3 to 19 units at the tip. Those steady shapes are baked from the
// recordings (tools/brawl_sheik_chain_bake.py: for a stick circled every 6 .. 32 ticks either way, on the floor and in the air, the six free nodes'
// offsets from her hand at each stick angle of a turn) and the rope is blended toward them while the stick circles: the stick's turn a tick, smoothed,
// picks the two rows about it, each row's two samples about the stick's angle are turned to it and mixed. The blend comes up over about a turn of
// circling; once the stick lets go (or slows past a turn in about 50 ticks) the shape coasts round and fades out over five ticks (divergence
// brawl.sheik.chain-rope)

// (tuned on the recordings against the game's nodes: the part of a tick's stick turn the followed turn takes, the part of its turn the let-go rope
// keeps a tick, the blend lost a tick once the stick stops driving it)
static const f32 kCircleFollow = 0.12F, kCircleCoast = 0.97F, kCircleFade = 0.2F;

static f32 wrap_pi(f32 a)
{
    if (a > BRAWL_PI) a -= 2.0F * BRAWL_PI;
    else if (a <= -BRAWL_PI) a += 2.0F * BRAWL_PI;
    return a;
}

// a row's shape at the stick angle th (facing frame): its samples about th, each turned by its distance to it, mixed by the distances
static void chain_row_shape(const BrawlChainRow *r, f32 th, f32 out[CH_SEGS][2])
{
    const float (*s)[13] = kChainSamples + r->first;
    u32 n = r->count, j = 0;
    while (j < n && s[j][0] <= th) j++;
    u32 i = (j + n - 1) % n;
    j %= n;
    f32 di = wrap_pi(th - s[i][0]), dj = wrap_pi(s[j][0] - th);
    if (di < 0.0F) di += 2.0F * BRAWL_PI;
    if (dj < 0.0F) dj += 2.0F * BRAWL_PI;
    f32 f = di + dj > 1.0e-6F ? di / (di + dj) : 0.0F;
    f32 si, ci, sj, cj;
    brawl_sincos_fidx(BRAWL_RAD_TO_FIDX(di), &si, &ci);
    brawl_sincos_fidx(BRAWL_RAD_TO_FIDX(-dj), &sj, &cj);
    for (int k = 0; k < CH_SEGS; k++) {
        f32 ax = s[i][1 + 2 * k], ay = s[i][2 + 2 * k], bx = s[j][1 + 2 * k], by = s[j][2 + 2 * k];
        f32 px = ax * ci - ay * si, py = ax * si + ay * ci;
        f32 qx = bx * cj - by * sj, qy = bx * sj + by * cj;
        out[k][0] = px + (qx - px) * f;
        out[k][1] = py + (qy - py) * f;
    }
}

// the baked shape for the stick's turn om a tick at its angle th: the two rows of the same way about om (the slowest or the fastest past them)
static void chain_shape(bool in_air, f32 om, f32 th, f32 out[CH_SEGS][2])
{
    const BrawlChainRow *rows = in_air ? kChainRowsAir : kChainRowsGround;
    u32 n = in_air ? SM_ARRAY_COUNT(kChainRowsAir) : SM_ARRAY_COUNT(kChainRowsGround);
    // (rows ascend by their turn; the clockwise ones (< 0) come first)
    u32 lo = 0, hi = n - 1;
    if (om < 0.0F) {
        while (hi > 0 && rows[hi].omega > 0.0F) hi--;
    } else {
        while (lo < n - 1 && rows[lo].omega < 0.0F) lo++;
    }
    u32 a = lo, b = lo;
    if (om <= rows[lo].omega) a = b = lo;
    else if (om >= rows[hi].omega) a = b = hi;
    else {
        for (b = lo; b < hi && rows[b].omega < om; b++) {}
        a = b - 1;
    }
    f32 sa[CH_SEGS][2], sb[CH_SEGS][2];
    chain_row_shape(&rows[a], th, sa);
    if (a == b) {
        for (int k = 0; k < CH_SEGS; k++) out[k][0] = sa[k][0], out[k][1] = sa[k][1];
        return;
    }
    chain_row_shape(&rows[b], th, sb);
    // (mixed about her hand, by angle and distance: a straight mix of two shapes turned apart would draw the rope in)
    f32 f = (om - rows[a].omega) / (rows[b].omega - rows[a].omega);
    for (int k = 0; k < CH_SEGS; k++) {
        f32 ra = sm_sqrtf(sa[k][0] * sa[k][0] + sa[k][1] * sa[k][1]), rb = sm_sqrtf(sb[k][0] * sb[k][0] + sb[k][1] * sb[k][1]);
        f32 aa = BRAWL_FIDX_TO_RAD(brawl_atan2_fidx(sa[k][1], sa[k][0])), ab = BRAWL_FIDX_TO_RAD(brawl_atan2_fidx(sb[k][1], sb[k][0]));
        f32 ang = aa + wrap_pi(ab - aa) * f, r = ra + (rb - ra) * f, s, c;
        brawl_sincos_fidx(BRAWL_RAD_TO_FIDX(ang), &s, &c);
        out[k][0] = r * c;
        out[k][1] = r * s;
    }
}

// one tick of the circled stick, after the fall's step: the stick's turn followed, the blend brought up or down, the free nodes moved toward the shape
static void chain_circle(Entity *e, BrawlArtExt *ax, const f32 H[2], bool swing)
{
    const BrawlExt *x = brawl_ext(e);
    f32 lr = (f32)e->posture.facing, sx = x->pad.stick[0], sy = x->pad.stick[1];
    f32 q = sx * sx + sy * sy, mag = q > 1.0e-12F ? sm_sqrtf(q) : 0.0F;
    bool drive = swing && mag >= 0.6F;
    f32 th;
    if (drive) {
        th = BRAWL_FIDX_TO_RAD(brawl_atan2_fidx(sy, sx * lr));
        f32 step = ax->ch_thok ? wrap_pi(th - ax->ch_th) : 0.0F;
        ax->ch_om += kCircleFollow * (step - ax->ch_om);
    } else {   // (let go, the rope goes on round by itself a while)
        th = wrap_pi(ax->ch_th + ax->ch_om);
        ax->ch_om *= kCircleCoast;
    }
    ax->ch_thok = drive;
    ax->ch_th = th;
    // (a turn in 52 ticks or slower is left to the fit; from there to a turn in 32 the shape comes in)
    f32 aom = sm_absf(ax->ch_om), cap = (aom - 0.12F) / 0.06F;
    if (cap > 1.0F) cap = 1.0F;
    if (!drive || cap <= 0.0F) {
        ax->ch_mix -= kCircleFade;
        if (ax->ch_mix < 0.0F) ax->ch_mix = 0.0F;
    } else {
        ax->ch_mix += aom * (1.0F / (2.0F * BRAWL_PI));   // (about a turn to come in fully)
        if (ax->ch_mix > cap) ax->ch_mix = cap;
    }
    if (ax->ch_mix <= 0.0F) return;
    f32 sh[CH_SEGS][2];
    chain_shape(e->situation == SM_AIR, ax->ch_om, th, sh);
    for (int k = 1; k < CH_NODES; k++) {
        f32 tx = H[0] + lr * sh[k - 1][0], ty = H[1] + sh[k - 1][1];
        ax->ch_node[k][0] += (tx - ax->ch_node[k][0]) * ax->ch_mix;
        ax->ch_node[k][1] += (ty - ax->ch_node[k][1]) * ax->ch_mix;
    }
}

// The article's part: one tick of the rope (the Chain's own statuses: Shot 1, Fall 3, Takeup 4), in the article's collide phase, after her fix-position phase has read
// it. The article goes on in her hitlag, as the probe has it, but stands still for the last six ticks of it (the line of sp_sheik_chain_hit moves for the first four
// ticks of ten and is still for the other six)
void brawl_sheik_chain_step(World *w, Entity *a)
{
    BrawlArtExt *ax = brawl_art(a);
    Entity *e = article_owner(w, a);
    if (!e || ax->fresh || e->kind != SM_KIND_FIGHTER) return;
    f32 H[2], HA[2];
    if (!chain_hand(w, e, H, HA)) return;
    f32 lr = (f32)e->posture.facing;
    bool frozen = e->fighter.hitlag > 0 && e->fighter.hitlag <= 6;
    if (!ax->ch_init) {   // (the first update: the nodes are at her hand)
        ax->ch_init = 1;
        for (int k = 0; k < CH_NODES; k++) {
            ax->ch_node[k][0] = ax->ch_prev[k][0] = H[0];
            ax->ch_node[k][1] = ax->ch_prev[k][1] = H[1];
        }
        ax->ch_ha[0] = ax->ch_hap[0] = HA[0];
        ax->ch_ha[1] = ax->ch_hap[1] = HA[1];
    } else if (!frozen) {   // (the hand bone's turn, kept the way the nodes are: this tick's and the tick before's)
        ax->ch_hap[0] = ax->ch_ha[0];
        ax->ch_hap[1] = ax->ch_ha[1];
        ax->ch_ha[0] = HA[0];
        ax->ch_ha[1] = HA[1];
    }
    s32 ast = ax->status;
    if (ast != (s32)ax->ch_ast) {
        ax->ch_ast = (u8)ast;
        ax->ch_n = 0;
    }
    if (!frozen)
        switch (ast) {
        case 1: {
            // ref: wnSheikIronWireStatusUniqProcessShot::execStatus (0x81093BC4): once the line is out to its length (the tenth tick) the status is changed on the
            // next tick, which already runs the fall
            if (3.0F * (f32)ax->ch_n >= kChBack[0]) {
                brawl_art_change_status(w, a, 3);
                ax->ch_ast = 3;
                ax->ch_n = 1;
                ax->ch_touch = rope_fall(w, ax, H, 0, true);
                break;
            }
            ax->ch_n++;
            f32 reach = 3.0F * (f32)ax->ch_n;
            rope_shot(ax, H, lr, reach > kChBack[0] ? kChBack[0] : reach);
            break;
        }
        case 3: {
            ax->ch_n++;
            bool touch = rope_fall(w, ax, H, 0, false);
            chain_circle(e, ax, H, brawl_cext(e)->status == SH_S_LOOP);
            // ref: wnSheikIronWireStatusUniqProcessFall::execFixPos (0x81093EE8): the first tick the line touches something (situation 1), snd_se 0x1037
            if (touch && !ax->ch_touch) brawl_sound_play(w, e, 4151u);
            ax->ch_touch = touch;
            break;
        }
        case 4: {
            // the takeup winds her line in: from its second tick one more node a tick is in her hand
            ax->ch_n++;
            s32 nabs = ax->ch_n - 1;
            if (nabs > CH_SEGS) nabs = CH_SEGS;
            rope_fall(w, ax, H, nabs, false);
            break;
        }
        default:   // (no line out yet, or the tether's statuses: the nodes are in her hand)
            for (int k = 0; k < CH_NODES; k++) {
                ax->ch_prev[k][0] = ax->ch_node[k][0] = H[0];
                ax->ch_prev[k][1] = ax->ch_node[k][1] = H[1];
            }
            break;
        }
    if (sm_dev_env(SM_DEV_SHEIK_DBG)) {
        fprintf(stderr, "SHDBG rope %u", (unsigned)w->tick);
        for (int k = 0; k < CH_NODES; k++) fprintf(stderr, " %.3f,%.3f", ax->ch_node[k][0], ax->ch_node[k][1]);
        fprintf(stderr, " st %.6f %.6f %d %d\n", brawl_ext(e)->pad.stick[0], brawl_ext(e)->pad.stick[1], (int)e->posture.facing, (int)e->situation);
    }
}

const BrawlUniq kBrawlUniqSheik = { .kind = 0x0E, .init = sheik_init, .exec = sheik_exec, .exit = sheik_exit, .fixpos = sheik_fixpos, .fixpos_pre = sheik_fixpos_pre,
                                    .kinetic = sheik_kinetic, .kinetic_no_env = sheik_no_env, .hold = sheik_hold };
