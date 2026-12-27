// brawl_ft_diddy.c — Diddy Kong's specials (brawl_uniq.h): Peanut Popgun (0x112 start, 0x117 charge, 0x118 shoot, 0x119 danger, 0x11A blow),
// Monkey Flip (0x113 start, 0x11B flip, 0x11C kick, 0x11D kick landing, 0x11E cling, 0x11F..0x122 throw, 0x123 landing, 0x124 fall), Rocketbarrel
// Boost (0x114 start, 0x125 charge, 0x127 flight, 0x129 damage, 0x12A end, 0x126 / 0x128 damage statuses) and Banana Peel (0x115).
// The classes are ft_diddy.rel's (module 115 in our dumps, ftDiddyStatusUniqProcess*) and sora_melee.rel's wnDiddy* / ftDiddyTransactor. Read with
// tools/brawl_lift.py (docs/porting/brawl.md step 4), checked against the Dolphin probe (tests/brawl/sp_diddy_*). The constants are IC-Basic 4000+ /
// 24000+ (kDiddyParams, brawl_article.c; claim brawl.diddy.params).
#include "brawl_uniq.h"

#include <string.h>

#include "brawl_article.h"
#include "brawl_article_int.h"
#include "brawl_damage.h"
#include "brawl_fighter.h"
#include "brawl_math.h"
#include "brawl_skel.h"
#include "brawl_sound.h"
#include "brawl_status.h"
#include "sm_hit.h"

enum {
    DD_N = 0x112, DD_S = 0x113, DD_HI = 0x114, DD_LW = 0x115, DD_FINAL = 0x116, DD_N_CHARGE = 0x117, DD_N_SHOOT = 0x118, DD_N_DANGER = 0x119,
    DD_N_BLOW = 0x11A, DD_S_FLIP = 0x11B, DD_S_KICK = 0x11C, DD_S_KICK_LAND = 0x11D, DD_S_CLING = 0x11E, DD_S_THROW = 0x11F,
    DD_HI_CHARGE = 0x125, DD_HI_DMG_A = 0x126, DD_HI_JUMP = 0x127, DD_HI_DMG_B = 0x128, DD_HI_DAMAGE = 0x129, DD_HI_END = 0x12A,
};

enum { DD_LHAVEN = 34 };   // the popgun's hand (his model's node 34)

static f32 icf(World *w, Entity *e, s32 ic) { return brawl_ic_basic_f(w, e, ic); }
static bool air(const Entity *e) { return e->situation == SM_AIR; }
static bool ra_bit(const BrawlExt *x, int n) { return (x->ra_bit[n / 32] >> (n % 32)) & 1; }
static void ra_set(BrawlExt *x, int n, bool v)
{
    if (v) x->ra_bit[n / 32] |= 1u << (n % 32);
    else x->ra_bit[n / 32] &= ~(1u << (n % 32));
}
static f32 side(const Entity *e) { return e->posture.facing > 0 ? 1.0F : -1.0F; }

// --- Peanut Popgun ----------------------------------------------------------------------------------------------------

// ref: ftDiddyStatusUniqProcessSpecialPopGun::execFixPos (0x8108BB8C), the shoot (0x118) on its first frame (RA-Bit 18 guards it): the peanut is made at the
// popgun's muzzle (LHaveN + (0, IC 4008, IC 4007)) and thrown along an angle and at a speed the charge gives: IC 4000 (45 degrees) falling by their difference
// to IC 4001 (3) over 60 frames of charge, the speed IC 4002 (1.6) rising to IC 4003 (4); an overcharged shot (the danger's RA-Bit 17) flies at IC 4003
// rising to IC 4005 (12) over 100 frames of the danger, at the least angle. Claim brawl.diddy.shot.
static void shoot_peanut(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    f32 ang = icf(w, e, 4000) - sm_absf(icf(w, e, 4000) - icf(w, e, 4001)) * (x->ra_float[4] / 60.0F), spd;
    if (ang < 0.0F) ang = 0.0F;
    if (ra_bit(x, 17)) {
        spd = icf(w, e, 4003) + sm_absf(icf(w, e, 4005) - icf(w, e, 4003)) * (x->ra_float[5] / 100.0F);
        ang = icf(w, e, 4001);
    } else {
        spd = icf(w, e, 4002) + sm_absf(icf(w, e, 4003) - icf(w, e, 4002)) * (x->ra_float[4] / 60.0F);
    }
    f32 s, c;
    brawl_sincos_rad(0.017453292F * ang, &s, &c);
    Mat43 m[SM_MAX_BONES];
    u32 nb = brawl_skel_pose(w, e, m);
    Vec3 muzzle = e->posture.pos;
    u32 hand = brawl_char(w, e)->base.kind == 0x05 ? 33u : (u32)DD_LHAVEN;   // (Kirby's copy: his LHaveN is bone 33; claim brawl.kirby.copy-diddy-hand)
    if (nb > hand) muzzle = mat43_apply(&m[hand], v3(0.0F, icf(w, e, 4008), icf(w, e, 4007)));
    brawl_diddy_peanut_make(w, e, muzzle, (Vec2){ side(e) * (spd * c), spd * s });
}

// ref: ftDiddyStatusUniqProcessSpecialPopGun::initStatus (0x8108B8B0): the charge starts its count (RA-Float 4) at 0; the shoot is thrown back by it (the stop
// energy: mode 0 on the ground, 6 in the air, IC 4004 per frame of charge against the facing)
static void popgun_init(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    if (status == DD_N_CHARGE) {
        x->ra_float[4] = 0.0F;
    } else if (status == DD_N_SHOOT) {
        f32 v = x->ra_float[4] * icf(w, e, 4004) * -side(e);
        brawl_ke_reset(w, e, BRAWL_KE_STOP, e->situation == SM_GROUND ? 0 : 6, v, 0.0F);
    }
}

// ref: ...::execStatus (0x8108BAB8): the charge counts its frames (RA-Float 4), the danger its own (RA-Float 5)
static void popgun_exec(World *w, Entity *e, s32 status)
{
    (void)w;
    BrawlExt *x = brawl_ext(e);
    if (status == DD_N_CHARGE) x->ra_float[4] += 1.0F;
    else if (status == DD_N_DANGER) x->ra_float[5] += 1.0F;
}

// --- Monkey Flip ----------------------------------------------------------------------------------------------------

// ref: ftDiddyStatusUniqProcessSpecialMonkeyFlip::initStatus (0x8108B50C): the flip (0x11B) starts its hop: gravity from IC 4010 up, the stop energy (mode 6)
// IC 4009 across (IC 4011 with RA-Bit 17, which the start's action script sets for a fast stick). Claim brawl.diddy.flip.
static void flip_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    f32 v = ra_bit(x, 17) ? icf(w, e, 4011) : icf(w, e, 4009);
    brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, icf(w, e, 4010));
    brawl_ke_reset(w, e, BRAWL_KE_STOP, 6, v * side(e), 0.0F);
}

// --- Rocketbarrel Boost ---------------------------------------------------------------------------------------------

enum { RA_SIT = 100, RA_POSE = 102 };   // (engine only: the situation changed this frame, Situation.isSituationChanged; the hook sets it, the next frame's exec clears it)

// The main energies' summed speed (soKineticModuleImpl::getSumSpeed(Attribute_Main))
static void sum_speed(const BrawlExt *x, f32 out[2])
{
    out[0] = out[1] = 0.0F;
    for (int i = BRAWL_KE_MOTION; i <= BRAWL_KE_STOP; i++)
        if ((x->en_on >> i) & 1) {
            out[0] += x->en[i].speed[0];
            out[1] += x->en[i].speed[1];
        }
}

// soKineticUtility::clearUnableEnergy: the energy's speed and acceleration cleared, the energy off
static void clear_unable(BrawlExt *x, int id)
{
    BrawlEnergy *en = &x->en[id];
    en->speed[0] = en->speed[1] = en->accel[0] = en->accel[1] = 0.0F;
    x->en_on &= ~(1u << id);
}

static f32 atan2r(f32 y, f32 x) { return BRAWL_FIDX_TO_RAD(brawl_atan2_fidx(y, x)); }

// ref: ft_diddy.rel m115:f0a8 (0x8108CB34), the air hold the start and the charge take in the air (and on running off an edge): the summed speed goes to the
// gravity energy's y (gravity as the fighter falls) and the stop energy's x (mode 6), the control and motion energies off
static void air_hold(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    f32 s[2];
    sum_speed(x, s);
    brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, s[1]);
    brawl_ke_reset(w, e, BRAWL_KE_STOP, 6, s[0], 0.0F);
    x->en_on &= ~(1u << BRAWL_KE_CONTROL | 1u << BRAWL_KE_MOTION);
    x->en[BRAWL_KE_CONTROL].speed[0] = x->en[BRAWL_KE_CONTROL].speed[1] = 0.0F;
    x->en[BRAWL_KE_MOTION].speed[0] = x->en[BRAWL_KE_MOTION].speed[1] = 0.0F;
}

// ref: ft_diddy.rel m115:103f0 (0x8108DE7C): the lean of his YRotN (node 5, rotation x) toward the direction of flight, at most `step` degrees a frame:
// the target is the summed speed's angle from the vertical times lr (the fighter's turning), RA-Float 13 the lean in force
static f32 lean_toward(World *w, Entity *e, f32 step)
{
    (void)w;
    BrawlExt *x = brawl_ext(e);
    f32 s[2], lr = side(e);
    sum_speed(x, s);
    f32 l = sm_sqrtf(s[0] * s[0] + s[1] * s[1]);
    if (l > 0.0F) s[0] /= l, s[1] /= l;
    f32 t4 = atan2r(s[0], s[1]);
    f32 t5 = x->ra_float[13];
    f32 t6 = sm_absf(lr * (57.29578F * t4)), t7 = sm_absf(t5);
    if (t5 == 0.0F && sm_absf(t7 - t6) == 180.0F) ra_set(x, 24, true);
    f32 f30 = lr * (57.29578F * t4);
    if (ra_bit(x, 24)) f30 = sm_absf(lr * (57.29578F * t4));
    if (sm_absf(t7 - t6) > step) f30 = t5 + step * (f30 < 0.0F ? -1.0F : 1.0F);
    const f32 one[3] = { 1.0F, 1.0F, 1.0F };
    brawl_node_override(e, 5, f30, one);
    return f30;
}

static void lean_set(Entity *e, f32 deg)
{
    const f32 one[3] = { 1.0F, 1.0F, 1.0F };
    brawl_node_override(e, 5, deg, one);
}

// ref: ftDiddyStatusUniqProcessSpecialBarrelJetCharge::execFixPos (0x8108CEE0): the aim. The stick (smoothed in RA-Float 4 by IC 4012 / IC 4013 a frame) picks
// the lean motion (forward or back of his facing; ground 488 / 490, air 489 / 491) as the 2nd animation, the charge's weight 1 - |lean| (Motion.setWeightRate),
// and the angle of the shot (RA-Float 5) is 90 degrees less (toward the facing) or plus (away) (1 - weight) x IC 4013. Claim brawl.diddy.hi-aim.
static void pose_restore(BrawlExt *x)
{
    if (!ra_bit(x, RA_POSE)) return;
    x->weight = x->ra_float[16];
    ra_set(x, RA_POSE, false);
}

static void charge_aim(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    f32 t8 = x->ra_float[4];
    f32 e1 = t8 + (x->pad.stick[0] - t8) * icf(w, e, 4012) / icf(w, e, 4013);
    f32 e2 = sm_absf(e1);
    x->ra_float[4] = e1;
    bool changed = ra_bit(x, RA_SIT);
    if (e2 < icf(w, e, 3147)) {
        x->motion2 = -1;
        x->weight_rate = 1.0F - e2 - x->ra_float[12];   // (Motion.getPrevWeight: the weight when this frame began, RA-Float 12 from execStatus)
        x->ra_int[1] = -1;
    } else {
        s32 fwd = air(e) ? 489 : 488, back = air(e) ? 491 : 490;
        s32 m = e1 * side(e) <= 0.0F ? back : fwd;
        if (x->ra_int[1] != m || x->motion2 == -1) {
            x->motion2 = m;
            x->frame2 = x->frame;
            x->rate2 = 1.0F;
            x->end2 = brawl_motion_end(w, e, m);
            x->loop2 = 1;
            if (changed) x->weight = x->ra_float[12];
            x->ra_int[1] = m;
        }
        if (!changed) x->weight_rate = 1.0F - e2 - x->ra_float[12];   // (Motion.getPrevWeight: the weight when this frame began, RA-Float 12 from execStatus)
    }
    f32 e5 = (1.0F - x->weight) * icf(w, e, 4013);
    x->ra_float[5] = e1 * side(e) > 0.0F ? 90.0F - e5 : 90.0F + e5;
    // The pose of this frame is blended at the weight the rate just set steps to (the probe's hurtboxes: with the weight the frame's update left they are
    // off by a ripple of up to 0.3 at the head, at this one exact): the weight is held there until the next exec, which gives the update its own back.
    x->ra_float[16] = x->weight;
    f32 nw = x->weight + x->weight_rate;
    x->weight = nw > 1.0F ? 1.0F : nw < 0.0F ? 0.0F : nw;
    ra_set(x, RA_POSE, true);
}

static void hi_init(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    switch (status) {
    case DD_HI:   // ref: SpecialBarrelJet::initStatus (0x8108C744): the aim starts straight up
        x->ra_float[5] = 90.0F;
        if (air(e)) air_hold(w, e);
        break;
    case DD_HI_CHARGE:   // ref: ...Charge::initStatus (0x8108CDC4)
        x->ra_int[1] = -1;
        x->ra_float[4] = 0.0F;
        if (air(e)) air_hold(w, e);
        break;
    case DD_HI_JUMP: {   // ref: ...Jump::initStatus (0x8108D47C): the flight leaves at IC 4016 (x IC 4018 in the air, which he is by now) plus IC 4017 a frame of the charge, along the aim
        f32 spd = icf(w, e, 4016) * icf(w, e, 4018) + (f32)x->ra_int[0] * icf(w, e, 4017);
        f32 ang = x->ra_float[5], s, c;
        brawl_sincos_rad(0.017453292F * ang, &s, &c);
        x->ra_float[6] = x->ra_float[5];
        brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, spd * s);
        brawl_ke_reset(w, e, BRAWL_KE_STOP, 6, spd * c * side(e), 0.0F);
        x->ra_float[13] = lean_toward(w, e, 12.0F);
        break;
    }
    case DD_HI_DAMAGE: {   // ref: ...Jump::initStatus (case 0x129, SpecialBarrelJetDamage's): the surface hit: 5% and thrown back along the surface's normal
        e->fighter.percent += icf(w, e, 4022);
        f32 s[2];
        sum_speed(x, s);
        brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, s[1] * icf(w, e, 4023) + x->ra_float[8]);
        brawl_ke_reset(w, e, BRAWL_KE_STOP, 6, s[0] * icf(w, e, 4023) + x->ra_float[7], 0.0F);
        break;
    }
    case DD_HI_DMG_A: case DD_HI_DMG_B: {   // ref: ftDiddyStatusUniqProcessSpecialBarrelJetDamage::initStatus (0x8108E1C8): hit out of the charge (0x126) or the flight (0x128)
        // The damage transactor (ftDiddyDamageTransactorImpl::onDamage 0x8108EC60) left the log's launch speed in RA-Float 9 / 10 and its hitstun frames in 11, and a hit of
        // more than IC 4019 knockback in the flight RA-Bit 19; the energies of the move are cleared, the gravity energy starts again (the game's), and the damage energy
        // takes the launch (type 2) or, for a weak hit in the flight, the summed speed the clearing left (none). Claim brawl.diddy.hi-damage.
        x->ra_float[9] = x->dmg.launch.x;
        x->ra_float[10] = x->dmg.launch.y;
        x->ra_float[11] = x->dmg.hitstun;
        if (status == DD_HI_DMG_B && x->dmg.knockback > icf(w, e, 4019)) ra_set(x, 19, true);
        x->la_bit[1] |= 1u << (61 - 32);
        clear_unable(x, BRAWL_KE_STOP);
        clear_unable(x, BRAWL_KE_GRAVITY);
        f32 sx = x->ra_float[9], sy = x->ra_float[10];
        if (status == DD_HI_DMG_B && !ra_bit(x, 19)) {
            f32 s[2];
            sum_speed(x, s);
            sx = s[0], sy = s[1];
        }
        brawl_ke_reset(w, e, BRAWL_KE_DAMAGE, 2, sx, sy);
        brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, 0.0F);
        break;
    }
    case DD_HI_END: {   // the end turns him over: RA-Float 13 (the lean, or 360 if upright) steps by 24 degrees a frame (RA-Float 14)
        f32 t2 = x->ra_float[13], f28 = t2 == 0.0F ? 360.0F : t2;
        lean_set(e, t2);
        x->ra_float[13] = f28;
        x->ra_float[14] = f28 < 0.0F ? -24.0F : 24.0F;
        break;
    }
    default: break;
    }
}

static void hi_exec(World *w, Entity *e, s32 status)
{
    (void)w;
    BrawlExt *x = brawl_ext(e);
    switch (status) {
    case DD_HI_CHARGE:
        pose_restore(x);
        x->ra_int[0] += 1;
        x->ra_float[12] = x->weight;
        break;
    case DD_HI_DMG_B:   // ref: ...BarrelJetDamage::execStatus (0x8108E484): once the hitstun (RA-Float 11) has run out the control energy takes the drift and the damage energy goes
        if (x->ra_float[11] > 0.0F) {
            x->ra_float[11] -= 1.0F;
            if (x->ra_float[11] <= 0.0F) {
                f32 s[2];
                sum_speed(x, s);
                brawl_ke_reset(w, e, BRAWL_KE_CONTROL, 0, s[0], 0.0F);
                clear_unable(x, BRAWL_KE_DAMAGE);
            }
        }
        break;
    case DD_HI_JUMP:
        if (ra_bit(x, 21)) x->ra_float[13] = lean_toward(w, e, 12.0F);
        else lean_set(e, x->ra_float[13]);
        break;
    case DD_HI_END: {
        f32 t2 = x->ra_float[13], t3 = x->ra_float[14], f30 = t2 + t3;
        if (sm_absf(f30) > 360.0F) f30 = 360.0F * (t3 < 0.0F ? -1.0F : 1.0F);
        lean_set(e, f30);
        x->ra_float[13] = f30;
        break;
    }
    default: break;
    }
}

// ref: ...Jump::execFixPos (0x8108DAAC): a surface touched (the ceiling, then a wall, then the floor) that the summed speed meets head on (more than 90 + IC 4021
// degrees from its normal) ends the flight in the damage; the fall (RA-Bit 20) is noted; once the script's RA-Bit 22 is up and the lean has turned 12 degrees the
// end begins; the end's turn over ends in the fall
static void hi_fixpos(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    f32 s[2];
    switch (status) {
    case DD_HI:
        if (ra_bit(x, RA_SIT) && air(e)) air_hold(w, e);
        break;
    case DD_HI_CHARGE:
        if (ra_bit(x, RA_SIT) && air(e)) air_hold(w, e);
        if (x->ra_int[0] > 0) charge_aim(w, e);   // (not on the status's first frame, which the status change runs the fix position for: the game's first aim is its second frame's)
        break;
    case DD_HI_JUMP: {
        sum_speed(x, s);
        u32 m = e->coll.mask_curr;
        Vec2 n = { 0.0F, 0.0F };
        bool touch = false;
        if (m & SM_COLL_CEIL) n = e->coll.ceil_normal, touch = true;
        else if (m & (SM_COLL_LWALL | SM_COLL_RWALL)) n = (m & SM_COLL_RWALL) ? e->coll.rwall_normal : e->coll.lwall_normal, touch = true;
        else if (m & SM_COLL_FLOOR) n = e->coll.floor_normal, touch = true;
        if (touch) {
            f32 ang = atan2r(sm_absf(s[0] * n.y - s[1] * n.x), s[0] * n.x + s[1] * n.y);
            if (ang - 1.5707964F >= 0.017453292F * icf(w, e, 4021)) {
                x->ra_float[7] = n.x * icf(w, e, 4024);
                x->ra_float[8] = n.y * icf(w, e, 4024);
                x->pending_status = DD_HI_DAMAGE;
                break;
            }
        }
        if (!ra_bit(x, 20) && s[1] < 0.0F) ra_set(x, 20, true);
        if (ra_bit(x, 22) && sm_absf(x->ra_float[13]) >= 12.0F) x->pending_status = DD_HI_END;
        break;
    }
    case DD_HI_END:
        if (sm_absf(x->ra_float[13]) == 360.0F) x->pending_status = 0x10;
        break;
    default: break;
    }
}

// --- Banana Peel ------------------------------------------------------------------------------------------------------

// ref: ftDiddyStatusUniqProcessSpecialBanana::initStatus (0x8108C1B0): RA-Bit 21 says a banana may be made (fewer than IC 24002 in the match); the action's script
// plays the pull with it and the laugh (SpecialLwLaugh) without. execStatus (0x8108C23C): RA-Bit 19 (the pull's frame 2) makes the banana and puts it in his hand
// (RA-Bit 20 holds it); execFixPos (0x8108C3D4): RA-Bit 18 (frame 19) throws it along IC 4025 degrees at IC 4026 (IC 4027 times that with RA-Bit 17, the stick's
// downward flick), his side in x. exitStatus (0x8108C600) removes a banana still in his hand. Claim brawl.diddy.banana.
static void banana_init(World *w, Entity *e)
{
    if (brawl_diddy_banana_count(w) < brawl_ic_basic_i(w, e, 24002)) ra_set(brawl_ext(e), 21, true);
}

static void banana_exec(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    // (one banana a move: a landing in the pull restarts the motion's script and RA-Bit 19 comes up again, but the probe makes no second banana; RA-Bit 104 is the
    // engine's note that this move made one)
    if (ra_bit(x, 21) && ra_bit(x, 19) && !ra_bit(x, 104)) {
        if (brawl_diddy_banana_make(w, e)) ra_set(x, 20, true);
        ra_set(x, 104, true);
        ra_set(x, 19, false);
    }
}

static void banana_fixpos(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (!ra_bit(x, 18)) return;
    if (ra_bit(x, 20)) {
        f32 f = icf(w, e, 4026), s, c;
        if (ra_bit(x, 17)) f *= icf(w, e, 4027);
        brawl_sincos_rad(0.017453292F * icf(w, e, 4025), &s, &c);
        brawl_diddy_banana_throw(w, e, (Vec2){ side(e) * (f * c), f * s });
        ra_set(x, 20, false);
    }
    ra_set(x, 18, false);
}


// --- Monkey Flip: the cling ---------------------------------------------------------------------------------------------

// ref: ftDiddy::notifyEventLink case 8 / the catch boxes of SpecialAirSJump (06 0A id 0 / 1, action 214 = Clung_Diddy 0xD6): a flip's catch box that touches a fighter puts
// the victim in Clung_Diddy and Diddy in SpecialSCling (0x11E). Claim brawl.diddy.cling.
static s32 dd_catch_status(World *w, Entity *g, s32 action)
{
    (void)w;
    return action == 0xD6 && brawl_ext(g)->status == DD_S_FLIP ? DD_S_CLING : -1;
}

// How far over the position his hip is held in the cling (fitted to the probe: 4.955 against a Fox; the game's own is the setNodes offset)
static const f32 kClingHipY = 4.955F;

// The cling's action script leaves for the attack (A or B pressed) or the jump (the third button, or the stick flicked up: IC-Basic 1018 over IC 3138 within IC 23035 frames)
static bool cling_leaving(World *w, Entity *e)
{
    const BrawlExt *x = brawl_cext(e);
    return (x->pad.trigger & (brawl_button_mask(0) | brawl_button_mask(1) | brawl_button_mask(2))) != 0 ||
           (x->pad.stick[1] >= icf(w, e, 3138) && (s32)x->pad.flick[1] < brawl_ic_basic_i(w, e, 23035));
}

// ref: soCatchModuleImpl::updatePosCling (0x8076FE4C), SpecialSCling::execFixPos (0x8108E6D4): the grabber's model is carried by the model constraint so that
// its XRotN lies on the clung fighter's (Link.setModelConstraintPosOrt), turned round as Falcon's Dive cling is (brawl_skel_pose_at, x->cling), and the position
// goes under his hip, which swings with the shared cling animation (SpecialSStick). The game's own formula is the link module's constraint, which isn't
// simulated; this is the Falcon cling's fit (brawl_ft_captain.c) with the hip 4.955 under the position. Claim brawl.diddy.cling-pos, divergence brawl.diddy.cling-pos.
static void cling_pin(World *w, Entity *e, bool move)
{
    BrawlExt *x = brawl_ext(e);
    const BrawlChar *c = brawl_char(w, e);
    Vec2 target = x->pin_to;
    if (!brawl_cling_target(w, e, &target) && !x->pin_on) return;   // (its victim's XRotN at rest; another game's fighter's hold anchor)
    x->cling = 1;
    x->pin_on = 0;
    Mat43 m[SM_MAX_BONES];
    u32 nb = brawl_skel_pose(w, e, m);
    s16 b = c->bone_ref[1];
    if (b < 0 || (u32)b >= nb || c->xrotn < 0 || (u32)c->xrotn >= nb) return;
    if (move) {
        e->posture.pos.x = target.x + (m[b].m[3][0] - m[c->xrotn].m[3][0]);
        e->posture.pos.y = target.y + (m[b].m[3][1] - m[c->xrotn].m[3][1]) - kClingHipY;
    }
    x->pin_to = target;
    x->pin_on = 1;
}

static void cling_unpin(BrawlExt *x)
{
    x->cling = 0;
    x->pin_on = 0;
}

// ref: ftDiddyStatusUniqProcessSpecialSThrow::initStatus (0x8108E7DC) / exitStatus (0x8108EB10): the attack and the jump off (0x11F, 0x121) tell the clung victim to
// go to Clung_Damage_Diddy (event 34); leaving 0x11F / 0x121 for 0x120 / 0x122 tells it to go to Clung_Thrown_Diddy (event 35); any other way out cuts the link
static void sthrow_init(World *w, Entity *e, s32 status)
{
    if (status == DD_S_THROW + 2) brawl_ext(e)->en_on |= 1u << BRAWL_KE_DAMAGE;   // (the kick-off: the damage energy flag the probe shows up through the jump)
    if (status == DD_S_THROW || status == DD_S_THROW + 2) brawl_cling_event(w, e, 34, status == DD_S_THROW ? 415 : 416);   // (the victim's motions, the probe's: 415 in the attack, 416 in the jump)
}

static bool sthrow_exit(World *w, Entity *e, s32 status, s32 next)
{
    if (status >= DD_S_THROW && status <= DD_S_THROW + 3) {
        if (next == DD_S_THROW + 1 || next == DD_S_THROW + 3) {
            // (Clung_Thrown_Diddy's initStatus removes the model constraint: Diddy's place is the victim's XRotN, at its rest pose, from then on; the probe: the throw's
            // first frame puts him at (+0.30, +7.99) of a Fox. Claim brawl.diddy.cling-pos)
            const Entity *v = brawl_ext(e)->catch_victim >= 0 && brawl_ext(e)->catch_victim < w->nentities ? &w->entities[brawl_ext(e)->catch_victim] : NULL;
            const BrawlChar *cv = v && v->kind == SM_KIND_FIGHTER && v->game == SM_GAME_BRAWL ? brawl_char(w, v) : NULL;
            if (cv && cv->xrotn >= 0) {
                Mat43 rest[SM_MAX_BONES], root;
                brawl_skel_root(w, v, &root);
                u32 n = brawl_skel_pose_clip(&cv->skel, NULL, 0.0F, cv->transn, false, &root, rest);
                if ((u32)cv->xrotn < n) e->posture.pos.x = rest[cv->xrotn].m[3][0], e->posture.pos.y = rest[cv->xrotn].m[3][1];
            }
            brawl_cling_event(w, e, 35, -1);
        }
        else brawl_cling_cut(w, e);
    } else if (status == DD_S_CLING && next != DD_S_THROW && next != DD_S_THROW + 2) {
        brawl_cling_cut(w, e);   // (ref: SpecialSCling::exitStatus 0x8108E6EC: Catch.clingCut)
    }
    return false;
}

// --- dispatch ---------------------------------------------------------------------------------------------------------

static void dd_situation(World *w, Entity *e, Situation s)
{
    (void)w, (void)s;
    ra_set(brawl_ext(e), RA_SIT, true);
}


static bool dd_init(World *w, Entity *e, s32 status)
{
    switch (status) {
    case DD_N_CHARGE: case DD_N_SHOOT: popgun_init(w, e, status); return true;
    case DD_S_FLIP: flip_init(w, e); return true;
    case DD_HI: case DD_HI_CHARGE: case DD_HI_JUMP: case DD_HI_DAMAGE: case DD_HI_END: case DD_HI_DMG_A: case DD_HI_DMG_B: hi_init(w, e, status); return true;
    case DD_LW: banana_init(w, e); return true;
    case DD_S_THROW: case DD_S_THROW + 1: case DD_S_THROW + 2: case DD_S_THROW + 3: sthrow_init(w, e, status); return true;
    default: return true;
    }
}

static bool dd_exec(World *w, Entity *e, s32 status)
{
    ra_set(brawl_ext(e), RA_SIT, false);
    switch (status) {
    case DD_N_CHARGE: case DD_N_DANGER: popgun_exec(w, e, status); return true;
    case DD_HI_CHARGE: case DD_HI_JUMP: case DD_HI_END: case DD_HI_DMG_B: hi_exec(w, e, status); return true;
    case DD_LW: banana_exec(w, e); return true;
    default: return true;
    }
}

// ref: ...::execFixPos (0x8108BB8C)
static bool dd_fixpos(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    if (status == DD_N_SHOOT && !ra_bit(x, 18)) {
        ra_set(x, 18, true);
        shoot_peanut(w, e);
        return true;
    }
    if (status == DD_HI || status == DD_HI_CHARGE || status == DD_HI_JUMP || status == DD_HI_END) {
        hi_fixpos(w, e, status);
        return true;
    }
    if (status == DD_LW) {
        banana_fixpos(w, e);
        return true;
    }
    // the cling (0x11E, its position pinned from the second frame on; not in the one the action leaves it) and the attack / jump off it (0x11F, 0x121: the model
    // stays carried, the position is the script's); the throw and the kick-off (0x120, 0x122) have let the link go
    if (status == DD_S_CLING) {
        cling_pin(w, e, e->sm.frame >= 1 && !cling_leaving(w, e));
        return true;
    }
    if (status == DD_S_THROW || status == DD_S_THROW + 2) {
        cling_pin(w, e, false);
        return true;
    }
    if (brawl_ext(e)->cling) cling_unpin(brawl_ext(e));
    return false;
}

// ref: ...::exitStatus (0x8108C034): the popgun goes with the move (article 0), unless the move goes on in the charge, the shoot, the danger or the blow
static bool dd_exit(World *w, Entity *e, s32 status, s32 next)
{
    sthrow_exit(w, e, status, next);
    pose_restore(brawl_ext(e));
    if (status == DD_LW && ra_bit(brawl_ext(e), 20)) brawl_diddy_banana_drop(w, e);
    if (status >= DD_N && status <= DD_N_BLOW && status != DD_S && status != DD_HI && status != DD_LW && status != DD_FINAL &&
        !(next >= DD_N_CHARGE && next <= DD_N_BLOW)) {
        Entity *gun = brawl_owner_article(w, e, 0);
        if (gun) brawl_art_remove(w, gun);
    }
    return false;
}

// ref: ftDiddyDamageTransactorImpl::onDamage (0x8108EC60): a hit that reaches the reaction (the charge's armor holds knockback up to IC 4014) in the charge takes him
// to 0x126, in the flight to 0x128; in any other status the common reaction. Claim brawl.diddy.hi-damage.
static s32 dd_react(World *w, Entity *e, const BrawlDamage *d)
{
    (void)w, (void)d;
    s32 st = brawl_ext(e)->status;
    return st == DD_HI_CHARGE ? DD_HI_DMG_A : st == DD_HI_JUMP ? DD_HI_DMG_B : -1;
}

const BrawlUniq kBrawlUniqDiddy = { .kind = 0x1B, .init = dd_init, .exec = dd_exec, .fixpos = dd_fixpos, .exit = dd_exit, .situation = dd_situation, .catch_status = dd_catch_status, .react = dd_react };
