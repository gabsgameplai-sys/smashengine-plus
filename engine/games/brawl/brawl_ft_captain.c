// brawl_ft_captain.c — Captain Falcon's and Ganondorf's specials (brawl_uniq.h). The two share most of their special code:
// the classes are ft_captain.rel's (module 100 in our dumps, ftCaptainStatusUniqProcess*) and ft_ganon.rel's (module 109,
// ftGanonStatusUniqProcess*), and sora_melee.rel's soModuleAccesser::process_air / dir_decide (0x80A33A90 / 0x80A33C50 for
// Falcon, 0x80A60CF8 / 0x80A60EB8 for Ganondorf: the same code). Falcon Punch / Warlock Punch (0x112, turned 0x117), Raptor
// Boost (0x113 start, 0x118) / Flame Choke (0x113, the catches 0x118..0x11B), Falcon Dive / Dark Dive (0x114, the cling 0x119 /
// 0x11C, the throw 0x11A / 0x11D) and Falcon Kick / Wizard's Foot (0x115, its end 0x11B / 0x11E). The constants are IC-Basic
// 4000+ (kCaptainParams / kGanonParams, brawl_article.c). Read with tools/brawl_lift.py, checked against the Dolphin probe
// (tests/brawl/sp_captain_*, sp_ganon_*).
#include "brawl_uniq.h"

#include "brawl_article.h"
#include "brawl_damage.h"
#include "brawl_fighter.h"
#include "brawl_math.h"
#include "brawl_skel.h"
#include "brawl_status.h"

#define KIND_CAPTAIN 0x09
#define KIND_GANON 0x14

enum {
    CG_PUNCH = 0x112, CG_S_START = 0x113, CG_HI = 0x114, CG_LW = 0x115, CG_PUNCH_TURN = 0x117,
    // Falcon: the Raptor Boost
    CAP_S = 0x118, CAP_HI_CLING = 0x119, CAP_HI_THROW = 0x11A, CAP_LW_END = 0x11B,
    // Ganondorf: the Flame Choke's catches, the Dark Dive, the Wizard's Foot's end
    GAN_S_CATCH = 0x118, GAN_AIR_S_CATCH = 0x119, GAN_AIR_S_FALL = 0x11A, GAN_AIR_S_END = 0x11B, GAN_HI_CLING = 0x11C,
    GAN_HI_THROW = 0x11D, GAN_LW_END = 0x11F,   // (the class GanonKickEnd is on 0x11F; 0x11E, the kick's end, runs on its script alone: the probe's stop energy stays at rest)
};

static f32 icf(World *w, Entity *e, s32 ic) { return brawl_ic_basic_f(w, e, ic); }
static bool air(const Entity *e) { return e->situation == SM_AIR; }
static bool ganon(World *w, Entity *e) { return brawl_char(w, e)->base.kind == KIND_GANON; }
static bool ra_bit(const BrawlExt *x, int n) { return (x->ra_bit[n / 32] >> (n % 32)) & 1; }
static void ra_set(BrawlExt *x, int n, bool v)
{
    if (v) x->ra_bit[n / 32] |= 1u << (n % 32);
    else x->ra_bit[n / 32] &= ~(1u << (n % 32));
}
static void la_set(BrawlExt *x, int n, bool v)
{
    if (v) x->la_bit[n / 32] |= 1u << (n % 32);
    else x->la_bit[n / 32] &= ~(1u << (n % 32));
}
static void on(BrawlExt *x, int id) { x->en_on |= 1u << id; }
static void off(BrawlExt *x, int id) { x->en_on &= ~(1u << id); }

static void sum_speed(const BrawlExt *x, f32 out[2])
{
    out[0] = out[1] = 0.0F;
    for (int i = BRAWL_KE_MOTION; i <= BRAWL_KE_STOP; i++)
        if ((x->en_on >> i) & 1) {
            out[0] += x->en[i].speed[0];
            out[1] += x->en[i].speed[1];
        }
}

// --- Falcon Punch / Warlock Punch ----------------------------------------------------------------------------------

// ref: soModuleAccesser::dir_decide (0x80A33C50): once the script raises RA-Bit 18 (the punch's frame 50) the air punch
// takes its direction from the stick's y: the stick (past IC 4000, to IC 4001) maps to an angle up to IC 4002 degrees;
// the stop energy flies along its cos at IC 4003 (stable and limit too: nothing brakes it), the gravity energy takes the
// sin as its speed; the control energy goes off (RA-Bit 19: once).
static void dir_decide(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (!ra_bit(x, 18) || ra_bit(x, 19)) return;
    brawl_change_kinetic(w, e, 0);
    off(x, BRAWL_KE_CONTROL);
    f32 sy = x->pad.stick[1], a = sm_absf(sy);
    if (a > icf(w, e, 4001)) a = icf(w, e, 4001);
    a -= icf(w, e, 4000);
    if (a < 0.0F) a = 0.0F;
    if (sy < 0.0F) a = -a;
    f32 ang = a * icf(w, e, 4002) / (icf(w, e, 4001) - icf(w, e, 4000));   // degrees
    f32 sn, cs;
    brawl_sincos_fidx(BRAWL_DEG_TO_FIDX(ang), &sn, &cs);
    f32 sp = icf(w, e, 4003);
    BrawlEnergy *st = &x->en[BRAWL_KE_STOP];
    f32 vx = cs * sp * (f32)e->posture.facing;
    st->speed[0] = vx, st->speed[1] = 0.0F * sp;
    st->limit[0] = vx, st->limit[1] = 0.0F * sp;
    st->stable[0] = vx, st->stable[1] = 0.0F * sp;
    st->brake[0] = st->brake[1] = 0.0F;
    on(x, BRAWL_KE_STOP);
    x->en[BRAWL_KE_GRAVITY].speed[1] = sp * sn;
    ra_set(x, 19, true);
}

// ref: soModuleAccesser::process_air (0x80A33A90): dir_decide, then by RA-Basic 0 (the script's phase): 0 the air special's
// energies (kinetic type 10, once), 1 every speed times IC 4004 (the punch's active frames), 2 the air drift again (type 0).
static void process_air(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    dir_decide(w, e);
    switch (x->ra_int[0]) {
    case 0:
        if (!ra_bit(x, 20)) {
            brawl_change_kinetic(w, e, 10);
            ra_set(x, 20, true);
        }
        break;
    case 1: {
        f32 m = icf(w, e, 4004);
        for (int i = 0; i < BRAWL_KE_COUNT; i++) {
            if (!((x->en_on >> i) & 1)) continue;
            x->en[i].speed[0] *= m;
            x->en[i].speed[1] *= m;
        }
        break;
    }
    case 2:
        if (!ra_bit(x, 21)) {
            brawl_change_kinetic(w, e, 0);
            ra_set(x, 21, true);
        }
        break;
    default:
        break;
    }
}

// ref: ftCaptainStatusUniqProcessFalconPunch::initStatus (0x80A338C4): RA-Float 4 is the facing
static void punch_init(World *w, Entity *e)
{
    (void)w;
    brawl_ext(e)->ra_float[4] = (f32)e->posture.facing;
}

// ref: ...FalconPunchTurn::execStatus (0x80A33978): when the situation changes (RA-Basic 2 holds the last) and the facing
// isn't the one the punch began with (RA-Float 4), the motion energy's sign flips with its facing (not simulated: the
// motion energy is idle in the punch)
static void punch_turn_exec(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    s32 prev = x->ra_int[2];
    x->ra_int[2] = (s32)e->situation;
    // (the energy takes the punch's facing as its own, and its previous x flips with it: the root motion keeps going the
    // way the punch began; the probe, sp_captain_punch_turn_air)
    if ((s32)e->situation != prev && x->ra_float[4] != (f32)x->mo_lr) x->mo_lr = (s8)x->ra_float[4];
    if (air(e)) process_air(w, e);
}

// --- Raptor Boost / Flame Choke -------------------------------------------------------------------------------------

// ref: ftCaptainStatusUniqProcessFalconKnuckle::execStatus (0x81094478): SpecialS (0x118) before RA-Basic 0 moves on, the stop
// energy's speed times IC 4005 each frame
static void knuckle_exec(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (x->ra_int[0] != 0) return;
    BrawlEnergy *st = &x->en[BRAWL_KE_STOP];
    f32 m = icf(w, e, 4005);
    st->speed[0] = st->speed[0] * m;
    st->speed[1] = st->speed[1] * m;
}

// ref: ...FalconKnuckle::exitStatus (0x81094598): leaving the air Raptor Boost at its end (RA-Basic 0 = 2) sets the landing
// lag IC 4008 (the start's, 0x113) or IC 4009 (the strike's, 0x118) and no landing cancel (m100:d210)
static void knuckle_exit(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    if (x->ra_int[0] != 2) return;
    x->la_float[0] = icf(w, e, status == CAP_S ? 4009 : 4008);
    la_set(x, 3, true);
}

// --- Falcon Kick / Wizard's Foot -----------------------------------------------------------------------------------

// ref: ftCaptainStatusUniqProcessFalconKickEnd::initStatus (0x810948DC) / ftGanonStatusUniqProcessGanonKickEnd (0x810E1478):
// RA-Basic 0 = 0 (the ground kick's end) on the ground: the stop energy (mode 0) at the summed speed x; RA-Basic 0 = 2 (the
// air kick's end) in the air: every energy off, gravity from the summed speed y, the stop energy (mode 9) at its x
static void kick_end_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    f32 s[2];
    sum_speed(x, s);
    if (x->ra_int[0] == 0 && !air(e)) {
        // (a plain resetEnergy, which leaves the energy as off as it was: the probe's stop speed sits at the sum while its
        // flag stays down, and the motion energy goes on carrying the fighter)
        u32 keep = x->en_on;
        brawl_ke_reset(w, e, BRAWL_KE_STOP, 0, s[0], 0.0F);
        x->en_on = keep;
    } else if (x->ra_int[0] == 2 && air(e)) {
        x->en_on &= ~((1u << BRAWL_KE_MOTION) | (1u << BRAWL_KE_GRAVITY) | (1u << BRAWL_KE_CONTROL) | (1u << BRAWL_KE_STOP));
        brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, s[1]);
        brawl_ke_reset(w, e, BRAWL_KE_STOP, 9, s[0], 0.0F);
    }
}

// ref: ...FalconKickEnd::execStatus (0x81094B3C): the stop energy's brake: on the ground, with RA-Basic 0 = 0 IC 4023
// (Ganondorf's 4024) while RA-Bit 16 is up, else IC 3004; with RA-Basic 0 = 2 (landed from the air kick) IC 4024 (4025)
static void kick_end_exec(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (air(e)) return;
    bool g = ganon(w, e);
    s32 a = x->ra_int[0] == 0 ? (g ? 4024 : 4023) : x->ra_int[0] == 2 ? (g ? 4025 : 4024) : -1;
    if (a < 0) return;
    x->en[BRAWL_KE_STOP].brake[0] = ra_bit(x, 16) ? icf(w, e, a) : icf(w, e, 3004);
    x->en[BRAWL_KE_STOP].brake[1] = 0.0F;
}

// ref: ftCaptainStatusUniqProcessFalconKick's checkAttack (m100:d880 0x81094CCC; Ganondorf's m109:d7dc 0x810E18C8): a hit of
// the ground kick (RA-Basic 0 = 0), while RA-Basic 1 (IC 24000 of them) lasts, slows the motion energy's x by the kick block's
// second float (Falcon IC 4020, Ganondorf's first, IC 4021): RA-Float 4 holds the product so far. Claim brawl.captain.kick-slow.
static void cg_attack(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    // ref: m100:8a98 (0x8108FEE4) -> m100:d340 (0x8109478C): the Raptor Boost's start (0x113) touching someone while RA-Bit 17
    // is up (the script raises it a few frames in) raises RA-Bit 16, which its action script turns into the strike (0x118)
    if (status == CG_S_START && !ganon(w, e)) {
        if (ra_bit(x, 17)) ra_set(x, 16, true);
        return;
    }
    if (status != CG_LW || x->ra_int[0] != 0 || x->ra_int[1] < 1) return;
    f32 k = x->ra_float[4] * icf(w, e, ganon(w, e) ? 4021 : 4020);
    x->mo_xmul = k;
    x->ra_float[4] = k;
    x->ra_int[1]--;
}

// --- the fighter's own kinetic types ----------------------------------------------------------------------------------

// ref: Falcon's changeKinetic override (m100:c9a4 0x81093DF0: below 100 the common ones, 100 -> m100:cadc, 101 -> m100:cc94).
// 100 (Falcon Dive): the motion energy (mode 4) at rest, the control energy (mode 0) at the summed x speed with its brake
// IC 3143 and top speed IC 3029 x IC 4012, the stop energy (mode 22) at rest. 101: the fall type (19) with the motion energy
// off and gravity IC 4018.
static bool cap_kinetic(World *w, Entity *e, s32 type, const f32 sum[2], s32 prev)
{
    (void)prev;
    BrawlExt *x = brawl_ext(e);
    // ref: Ganondorf's changeKinetic (m109:e200 0x810E22EC; 100 -> m109:e304, 101 -> m109:e3b8): 100 is Falcon's without the stop
    // energy and the control energy's own brake and limit (its update sets them); 101 the fall type with gravity IC 4020
    if (type == 100 && ganon(w, e)) {
        brawl_ke_reset(w, e, BRAWL_KE_MOTION, 4, 0.0F, 0.0F);
        brawl_ke_reset(w, e, BRAWL_KE_CONTROL, 0, sum[0], 0.0F);
        // the motion energy's first update after its reset takes TransN's translation as it is, not its movement over the frame
        // (ftKineticEnergyMotion::updateEnergy 0x80868628: its +0x4c flag): the ground Dark Dive's take-off, changed to the air
        // type a dozen frames into the motion, jumps by all of it (the probe: -5.39, 11.82 on the first air frame)
        if (x->frame > 0.5F) x->transn = v3(0.0F, 0.0F, 0.0F);
        return true;
    }
    if (type == 101 && ganon(w, e)) {
        brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, sum[1]);
        brawl_ke_reset(w, e, BRAWL_KE_CONTROL, 0, sum[0], 0.0F);
        brawl_ke_reset(w, e, BRAWL_KE_MOTION, 4, 0.0F, 0.0F);
        off(x, BRAWL_KE_MOTION);
        x->en[BRAWL_KE_GRAVITY].accel[1] = -icf(w, e, 4020);
        return true;
    }
    if (type == 100) {
        brawl_ke_reset(w, e, BRAWL_KE_MOTION, 4, 0.0F, 0.0F);
        brawl_ke_reset(w, e, BRAWL_KE_CONTROL, 0, sum[0], 0.0F);
        BrawlEnergy *c = &x->en[BRAWL_KE_CONTROL];
        f32 t = icf(w, e, 3029) * icf(w, e, 4012);
        c->brake[0] = icf(w, e, 3143), c->brake[1] = 0.0F;
        c->stable[0] = t, c->stable[1] = 0.0F;
        c->limit[0] = t, c->limit[1] = 0.0F;
        brawl_ke_reset(w, e, BRAWL_KE_STOP, 22, 0.0F, 0.0F);
        return true;
    }
    if (type == 101) {
        brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, sum[1]);
        brawl_ke_reset(w, e, BRAWL_KE_CONTROL, 0, sum[0], 0.0F);
        brawl_ke_reset(w, e, BRAWL_KE_MOTION, 4, 0.0F, 0.0F);
        off(x, BRAWL_KE_MOTION);
        x->en[BRAWL_KE_GRAVITY].accel[1] = -icf(w, e, 4018);
        return true;
    }
    return false;
}

// ref: m100:cdb8 (0x81094204; Ganondorf's m109:d620 is the same), the control energy's update while the kinetic type is 100 (it
// replaces the base update, which runs from m100:cd4c otherwise): the summed speed past the control energy's limit leaves the
// acceleration alone, else its multiplier is IC 3027 x IC 4010 on the ground and IC 3027 x IC 4011 in the air (the control
// energy's +0x3c); after the update the stop energy takes what is over the limit (the clamped sum less the sum: the speed
// the animation's own motion adds past the top speed is taken off again, the probe's 0.1776 / 0.0672 on the dive's frames
// 33 / 34). Claim brawl.captain.dive-clamp.
static void cap_energy(World *w, Entity *e, int id, int post)
{
    BrawlExt *x = brawl_ext(e);
    if (id != BRAWL_KE_CONTROL || x->kinetic != 100) return;
    BrawlEnergy *c = &x->en[BRAWL_KE_CONTROL];
    if (ganon(w, e)) {
        // ref: m109:e470 (0x810E255C), before the base update: the control speed plus the motion speed past IC 3029 x IC 4014 takes
        // that as its stable speed and IC 4013 as its multiplier, else its stable speed is IC 3029 and the multiplier 1
        if (post) return;
        f32 lim = icf(w, e, 3029) * icf(w, e, 4014), stable = icf(w, e, 3029), mul = 1.0F;
        if (sm_absf(c->speed[0] + x->en[BRAWL_KE_MOTION].speed[0]) > lim) stable = lim, mul = icf(w, e, 4013);
        c->stable[0] = stable;
        x->ctrl_mul = mul;
        return;
    }
    f32 s[2];
    sum_speed(x, s);
    if (!post) {
        if (!(sm_absf(s[0]) > c->limit[0])) x->ctrl_mul = icf(w, e, 3027) * icf(w, e, air(e) ? 4011 : 4010);
        return;
    }
    f32 over = 0.0F;
    if (sm_absf(s[0]) > c->limit[0]) over = (s[0] > 0.0F ? c->limit[0] : -c->limit[0]) - s[0];
    x->en[BRAWL_KE_STOP].speed[0] = over;
    x->en[BRAWL_KE_STOP].speed[1] = 0.0F;
}

// --- Falcon Dive / Dark Dive: the cling and the throw ----------------------------------------------------------------------

// How far over the position the clinging fighter's hip is held (fitted to the probe: Falcon 6.934, Ganondorf 12.283; the game's own is the setNodes offset)
static const f32 kClingHipYCaptain = 6.934F, kClingHipYGanon = 12.283F;

static bool cling_status(World *w, Entity *e, s32 status)
{
    return status == (ganon(w, e) ? GAN_HI_CLING : CAP_HI_CLING);
}

static bool throw_status(World *w, Entity *e, s32 status)
{
    return status == (ganon(w, e) ? GAN_HI_THROW : CAP_HI_THROW);
}

// ref: ftCaptain::notifyEventLink case 8 (m100:8c7c 0x810900C8; Ganondorf's m109:86b8 0x810DC7A4): a catch into the victim's
// Clung_Captain (0xCF; Ganondorf's Clung_Ganon 0xE6) while in the Dive (0x114) is accepted: the grabber's status is the cling
static s32 cg_catch_status(World *w, Entity *g, s32 action)
{
    BrawlExt *x = brawl_ext(g);
    // Ganondorf's Flame Choke (0x113): the victim's action 231 / 232 (Catched_Ganon / Catched_Air_Ganon) -> SpecialSCatch / AirSCatch
    if (ganon(w, g) && x->status == CG_S_START) return action == 0xE7 ? GAN_S_CATCH : action == 0xE8 ? GAN_AIR_S_CATCH : -1;
    if (x->status != CG_HI) return -1;
    if (ganon(w, g)) return action == 0xE6 ? GAN_HI_CLING : -1;
    return action == 0xCF ? CAP_HI_CLING : -1;
}

// ref: soCatchModuleImpl::updatePosCling (0x8076FE4C), SpecialHiCling::execFixPos: the grabber's position follows the victim: the
// clung fighter's XRotN (the node the model constraint pins; Link.setModelConstraintPosOrt) plus a fixed offset and the way
// Falcon's own hip (node 301, HipN) moves in the cling animation (the TransN translation the pose keeps: its x along the facing
// turned round, its y as is). Fitted to the probe (sp_captain_dive_hit and the same against other victims: Fox, Mario, Pikachu,
// Ganondorf at one offset, x 8.28 and y -6.38 from their XRotN on the first frame); the game's own formula is the link module's
// constraint, which isn't simulated. Claim brawl.captain.cling-pos, divergence brawl.captain.cling-pos.
static void cling_fixpos(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    x->cling = 1;
    const BrawlChar *c = brawl_char(w, e);
    Vec2 target = x->pin_to;   // (the cling's last: the throw's first frame, whose Throw Applier has let the victim go, still has it)
    // the victim's own XRotN, in its rest pose (the clung fighter doesn't move); another game's fighter's hold anchor
    if (!brawl_cling_target(w, e, &target) && (e->sm.frame > 0 || (target.x == 0.0F && target.y == 0.0F))) {   // (Link.isLink(0): the link is cut once the throw let go)
        // the cut link takes its model constraint with it (Link.removeModelConstraint): the model is no longer carried to the place the victim was held at.
        // Left set, the model stayed where the cling ended (the explosion) while the position rose through the throw. Claim brawl.captain.throw-unpin
        x->pin_on = 0;
        x->cling = 0;   // (and the model plays as it is, not turned round: the probe's hurt capsules in the throw)
        return;
    }
    // Falcon's own model, turned round, as the animation poses it at the position he has now
    Mat43 m[SM_MAX_BONES];
    x->pin_on = 0;
    u32 nb = brawl_skel_pose(w, e, m);
    s16 b = c->bone_ref[1];
    if (b < 0 || (u32)b >= nb || c->xrotn < 0 || (u32)c->xrotn >= nb) return;
    Vec2 from = { e->posture.pos.x, e->posture.pos.y };
    // the model is carried so that its XRotN lies on the victim's, and the position goes under its hip
    e->posture.pos.x = target.x + (m[b].m[3][0] - m[c->xrotn].m[3][0]);
    e->posture.pos.y = target.y + (m[b].m[3][1] - m[c->xrotn].m[3][1]) - (ganon(w, e) ? kClingHipYGanon : kClingHipYCaptain);
    x->pin_to = target;
    x->pin_on = 1;
    x->fix_from = from;
    if (!x->fix_tele) x->tele_from = from;   // (kept while no correction has run since: the ground module's shape is the last correction's)
    x->fix_tele = 1;
}

// --- dispatch -------------------------------------------------------------------------------------------------------

static bool cg_init(World *w, Entity *e, s32 status)
{
    switch (status) {
    case CG_PUNCH: punch_init(w, e); return true;
    default: break;
    }
    if (status == (ganon(w, e) ? GAN_LW_END : CAP_LW_END)) {
        kick_end_init(w, e);
        return true;
    }
    // ref: ftGanonStatusUniqProcessSpecialAirSCatch::initStatus (m109): the kinetic type 0 (the air's own energies)
    if (ganon(w, e) && status == GAN_AIR_S_CATCH) brawl_change_kinetic(w, e, 0);
    // ref: ftGanonStatusUniqProcessSpecialAirSFall / SpecialAirSEnd::initStatus (m109): Link.sendEventNodes(33, motion 435 / 436, ...) to the
    // victim; Fighter::notifyEventLink case 33 (0x8083E...): 435 -> Catched_Air_Fall_Ganon (0xE9), 436 -> RA-Basic 0 = 436 and Catched_Air_End_Ganon
    // (0xEA). (433 / 434, the ground and air catches', change nothing: the victim is in its action already.)
    if (ganon(w, e) && (status == GAN_AIR_S_FALL || status == GAN_AIR_S_END)) {
        BrawlExt *x = brawl_ext(e);
        if (x->catch_victim >= 0 && x->catch_victim < w->nentities) {
            Entity *v = &w->entities[x->catch_victim];
            if (v->kind == SM_KIND_FIGHTER && v->game == e->game && brawl_ext(v)->captured_by == entity_index(w, e)) {
                if (status == GAN_AIR_S_END) brawl_ext(v)->ra_int[0] = 436;
                brawl_change_status(w, v, status == GAN_AIR_S_END ? 0xEA : 0xE9);
            }
        }
    }
    return false;
}

static bool cg_exec(World *w, Entity *e, s32 status)
{
    switch (status) {
    case CG_PUNCH:
        if (air(e)) process_air(w, e);
        return true;
    case CG_PUNCH_TURN:
        punch_turn_exec(w, e);
        return true;
    default: break;
    }
    if (!ganon(w, e) && status == CAP_S) {
        knuckle_exec(w, e);
        return true;
    }
    // ref: ftGanonStatusUniqProcessSpecialS::execStatus (m109:d00c): in the air once RA-Bit 17 is up the gravity energy has
    // acceleration -IC 4006 and limit IC 4007 (claim brawl.ganon.choke-gravity)
    if (ganon(w, e) && status == CG_S_START && air(e) && ra_bit(brawl_ext(e), 17)) {
        BrawlEnergy *g = &brawl_ext(e)->en[BRAWL_KE_GRAVITY];
        g->accel[1] = -icf(w, e, 4006);
        g->stable[1] = g->limit[1] = icf(w, e, 4007);
    }
    // ref: ftGanonStatusUniqProcessSpecialAirSCatch / AirSFall::execStatus (m109:cee0): when the script's RA-Basic 3 changes, 1 -> the
    // gravity energy reset with acceleration -IC 4009 and limit IC 4010, 2 -> IC 4011 / 4012 (the same reset as the start's, d00c)
    if (ganon(w, e) && (status == GAN_AIR_S_CATCH || status == GAN_AIR_S_FALL)) {
        BrawlExt *x = brawl_ext(e);
        if (x->ra_int[3] != x->ra_int[4]) {
            s32 k = x->ra_int[3];
            if (k == 1 || k == 2) {
                BrawlEnergy *g = &x->en[BRAWL_KE_GRAVITY];
                g->accel[1] = -icf(w, e, k == 1 ? 4009 : 4011);
                g->stable[1] = g->limit[1] = icf(w, e, k == 1 ? 4010 : 4012);
            }
            x->ra_int[4] = k;
        }
    }
    if (status == (ganon(w, e) ? GAN_LW_END : CAP_LW_END)) {
        kick_end_exec(w, e);
        return true;
    }
    return false;
}

// The Dive's turn to the stick (Posture 03) on the status's first frame comes before the kinetic type's reset takes effect (a
// frame's type change applies after its scripts), so the motion energy has the new facing (the probe: Ganondorf, whose loop turns
// him on frame 0, moves with it); Falcon's, a dozen frames in, keeps the one it was reset with. Claim brawl.captain.dive-turn.
static void cg_lr_changed(World *w, Entity *e, s32 status)
{
    (void)w;
    if (status == CG_HI && e->sm.frame == 0) brawl_ext(e)->mo_lr = (s8)e->posture.facing;
}

static bool cg_fixpos(World *w, Entity *e, s32 status)
{
    // ref: ftGanonStatusUniqProcessSpecialSCatch::execFixPos (m109:cb44, 0x810e0b44): once the script has raised RA-Bit 23 (frame 38 of the choke)
    // the victim is asked into Damage_Fall (0x49) once (RA-Bit 24); it was linked at RA-Basic 5 after the status's frame 2
    if (ganon(w, e) && status == GAN_S_CATCH) {
        BrawlExt *x = brawl_ext(e);
        if (ra_bit(x, 23) && !ra_bit(x, 24) && x->catch_victim >= 0 && x->catch_victim < w->nentities) {
            Entity *v = &w->entities[x->catch_victim];
            if (v->kind == SM_KIND_FIGHTER && v->game == e->game) brawl_change_status(w, v, 0x49);
            ra_set(x, 24, true);
        }
        return true;
    }
    if (!cling_status(w, e, status) && !throw_status(w, e, status)) return false;
    // (the cling begins from a link event, in the middle of the frame, after the fix position: its first frame has none; the
    // throw begins in the fix position and has it at once: the probe's Falcon is under the floor on the throw's first tick)
    if (!(cling_status(w, e, status) && e->sm.frame == 0)) cling_fixpos(w, e);
    return true;
}

static bool cg_exit(World *w, Entity *e, s32 status, s32 next)
{
    BrawlExt *x = brawl_ext(e);
    if (!ganon(w, e)) {
        if (status == CG_S_START || status == CAP_S) {
            knuckle_exit(w, e, status);
            return true;
        }
        if (status == CG_HI) {
            // ref: ftCaptainStatusUniqProcessSpecialHi::exitStatus (0x81094F50): the motion energy's fall speed is capped at IC 3024
            BrawlEnergy *mo = &x->en[BRAWL_KE_MOTION];
            f32 t = icf(w, e, 3024);
            if (mo->speed[1] < -t) mo->speed[1] = -t;
            return true;
        }
        return false;
    }
    // ref: the Flame Choke's exits (ft_ganon.rel: SpecialSCatch 0x81098808, SpecialAirSCatch 0x810988E4, SpecialAirSFall 0x81098998, SpecialAirSEnd
    // 0x81098AAC): Catch.catchCut(0, 0) unless the choke goes on into its next part. A victim still held then (Ganondorf hit, or KO'd with it under the
    // stage) takes the catch's use-1 power and Capture_Cut; one the choke has let go of is not held and is left alone
    if ((status == GAN_S_CATCH) || (status == GAN_AIR_S_CATCH && next != GAN_AIR_S_FALL && next != GAN_AIR_S_END) ||
        (status == GAN_AIR_S_FALL && next != GAN_AIR_S_END) || status == GAN_AIR_S_END)
        brawl_catch_cut(w, e);
    return false;
}

const BrawlUniq kBrawlUniqCaptain = { .kind = KIND_CAPTAIN, .init = cg_init, .exec = cg_exec, .exit = cg_exit, .kinetic = cap_kinetic,
                                         .energy = cap_energy, .attack = cg_attack, .fixpos = cg_fixpos, .catch_status = cg_catch_status,
                                         .lr_changed = cg_lr_changed };
const BrawlUniq kBrawlUniqGanon = { .kind = KIND_GANON, .init = cg_init, .exec = cg_exec, .exit = cg_exit, .attack = cg_attack, .fixpos = cg_fixpos, .catch_status = cg_catch_status,
                                        .kinetic = cap_kinetic, .energy = cap_energy, .lr_changed = cg_lr_changed };
