// brawl_ft_sonic.c — Sonic's specials (brawl_uniq.h): Homing Attack (0x112 charge and search, 0x117 / 0x118 the flight, 0x119 rebound, 0x11A landing,
// 0x11B cancel, 0x11C hit), Spin Dash (0x113 start, 0x11D hold, 0x11E dash, 0x11F end, 0x120 turn, 0x121 wall, 0x122 jump), Spring Jump (0x114 start,
// 0x123 the leap) and Spin Charge (0x115 start, 0x124 hold, 0x125 end). Only four of the statuses have a uniq process of their own (sora_melee.rel's
// ftSonicStatusUniqProcessSpecialSDash / SpecialSWallEnd / SpecialLwHold / FinalEnd); the rest is the moveset's scripts and Sonic's own kinetic
// types 100..117 (ftSonicKineticTransactor, sora_melee.rel 0x80AC66A4 and its updateEnergySub methods, one per type) and his transactor's
// collision search (the Homing Attack's target). The spring is wnSonicGimmickJump (ft_sonic.rel, module 123 in our dumps; brawl_art_sonic.c).
// Read with tools/brawl_lift.py (docs/porting/brawl.md step 4), checked against the Dolphin probe (tests/brawl/sp_sonic_*). Constants:
// brawl_article.c kSonicParams (claim brawl.sonic.params). Final Smash (Super Sonic) not ported.
#include "brawl_uniq.h"

#include <string.h>

#include "brawl_damage.h"
#include "brawl_fighter.h"
#include "brawl_math.h"
#include "brawl_status.h"
#include "sm_hit.h"

enum {
    SN_N = 0x112, SN_S_START = 0x113, SN_HI = 0x114, SN_LW = 0x115, SN_FINAL = 0x116, SN_N_SPIN = 0x117, SN_N_SPIN_AIR = 0x118,
    SN_N_REBOUND = 0x119, SN_N_LAND = 0x11A, SN_N_CANCEL = 0x11B, SN_N_HIT = 0x11C, SN_S_HOLD = 0x11D, SN_S_DASH = 0x11E,
    SN_S_END = 0x11F, SN_S_TURN = 0x120, SN_S_WALL = 0x121, SN_S_SPIN = 0x122, SN_HI_JUMP = 0x123, SN_LW_HOLD = 0x124,
    SN_LW_END = 0x125, SN_FINAL_END = 0x126,
};

static f32 icf(World *w, Entity *e, s32 ic) { return brawl_ic_basic_f(w, e, ic); }
static s32 ici(World *w, Entity *e, s32 ic) { return brawl_ic_basic_i(w, e, ic); }
static bool air(const Entity *e) { return e->situation == SM_AIR; }
static bool ra_bit(const BrawlExt *x, int n) { return (x->ra_bit[n / 32] >> (n % 32)) & 1; }
static void ra_set(BrawlExt *x, int n, bool v)
{
    if (v) x->ra_bit[n / 32] |= 1u << (n % 32);
    else x->ra_bit[n / 32] &= ~(1u << (n % 32));
}
static f32 sgn(f32 v) { return v < 0.0F ? -1.0F : 1.0F; }

// Situation.setKind(2) with Ground.setCorrect(5): off the ground, the air correction
static void to_air(World *w, Entity *e)
{
    brawl_set_situation(w, e, SM_AIR);
    brawl_ext(e)->correct = 5;
}

// The stop energy as the kinetic types set it (resetEnableEnergy then the energy's fields): no acceleration, `stable` and `limit` both axes -1,
// the brake x/y kept (`bx`, `by`; NAN: the reset's)
static void stop_set(World *w, Entity *e, s32 mode, f32 sx, f32 sy, f32 stable_x, f32 bx, f32 by)
{
    BrawlExt *x = brawl_ext(e);
    BrawlEnergy *st = &x->en[BRAWL_KE_STOP];
    brawl_ke_reset(w, e, BRAWL_KE_STOP, mode, sx, sy);
    st->accel[0] = st->accel[1] = 0.0F;
    st->stable[0] = stable_x;
    st->stable[1] = -1.0F;
    if (bx == bx) st->brake[0] = bx;
    if (by == by) st->brake[1] = by;
    st->limit[0] = st->limit[1] = -1.0F;
}
#define KEEP (__builtin_nanf(""))

// ref: ftSonicKineticTransactor::changeKineticSpecialSDashCommon (0x80AC7A00): the dash's speeds, RA-Float 4 (on the ground) and 5 (in the air),
// from the charge (RA-Basic 2) unless the dash is already in force; the turn keeps the speed it had. (The air speed's cap compares IC 4027 and
// assigns IC 4026, as the game does.)
static void sdash_common(World *w, Entity *e, const f32 sum[2], s32 prev)
{
    BrawlExt *x = brawl_ext(e);
    if (prev == 107 || prev == 108) return;
    f32 f30;
    if (x->prev_status == SN_S_TURN) {
        f30 = sm_absf(sum[0]);
    } else {
        s32 r = x->ra_int[2];
        if (r < 0) r = 0;
        else if (x->prev_status != SN_LW_HOLD && r > ici(w, e, 24007)) r = ici(w, e, 24007);
        f30 = icf(w, e, 4019) + (f32)r * icf(w, e, 4020);
    }
    x->ra_float[4] = f30;
    if (x->ra_float[4] > icf(w, e, 4026)) x->ra_float[4] = icf(w, e, 4026);
    x->ra_float[5] = f30 * icf(w, e, 4021);
    if (x->ra_float[5] > icf(w, e, 4027)) x->ra_float[5] = icf(w, e, 4026);
}

// The base's Jump (type 1: ftKineticTransactor::changeKineticSub 0x8086B6FC, brawl_status.c case 1) from `sum`
static void sn_jump(World *w, Entity *e, const f32 sum[2])
{
    BrawlExt *x = brawl_ext(e);
    f32 vx = sum[0] * icf(w, e, 3014) + x->pad.stick[0] * icf(w, e, 3012);
    f32 m = icf(w, e, 3015);
    if (sm_absf(vx) > m) vx = vx < 0.0F ? -m : m;
    f32 vy = (ra_bit(x, 6) ? icf(w, e, 3016) : icf(w, e, 3013)) + sum[1] * icf(w, e, 3142);
    brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, vy);
    brawl_ke_reset(w, e, BRAWL_KE_CONTROL, ra_bit(x, 12) ? 1 : 0, vx, 0.0F);
}

// ref: ftSonicKineticTransactor::changeKinetic (0x80AC66A4). `sum` is the main energies' speed (preHelpProcess). Types 0..99 are the base's.
static bool sn_kinetic(World *w, Entity *e, s32 type, const f32 sum[2], s32 prev)
{
    BrawlExt *x = brawl_ext(e);
    f32 lr = (f32)e->posture.facing;
    BrawlEnergy *ctl = &x->en[BRAWL_KE_CONTROL], *gr = &x->en[BRAWL_KE_GRAVITY];
    switch (type) {
    case 100:   // the hop: the stop energy (mode 6) at the speed's x and IC 4000 (ground) / 4001 (air) up
        stop_set(w, e, 6, sum[0], air(e) ? icf(w, e, 4001) : icf(w, e, 4000), -1.0F, KEEP, KEEP);
        return true;
    case 101: {   // the launch: IC 4016 along IC 4015 degrees, forward
        f32 s, c;
        brawl_sincos_rad(0.017453292F * icf(w, e, 4015), &s, &c);
        f32 vx = c * icf(w, e, 4016);
        if (lr < 0.0F) vx = -(c * icf(w, e, 4016));
        stop_set(w, e, 6, vx, s * icf(w, e, 4016), -1.0F, KEEP, KEEP);
        return true;
    }
    case 102: {   // the rebound: the speed mirrored in the floor's normal (the speed's size again, each axis capped by IC 4009 / 4010), IC 4011 up
        f32 ux = -sum[0], uy = -sum[1], l = sm_sqrtf(ux * ux + uy * uy), mag = l;
        if (l > 1e-20F) ux /= l, uy /= l;
        Vec2 n = e->coll.floor_normal;
        f32 nl = sm_sqrtf(n.x * n.x + n.y * n.y);
        if (nl > 1e-20F) n.x /= nl, n.y /= nl;
        f32 e3 = 2.0F * (n.x * ux + n.y * uy);
        f32 vx = (n.x * e3 - ux) * mag, vy = (n.y * e3 - uy) * mag;
        if (sm_absf(vx) > icf(w, e, 4009)) vx = sgn(vx) * icf(w, e, 4009);
        if (sm_absf(vy) > icf(w, e, 4010)) vy = sgn(vy) * icf(w, e, 4010);
        stop_set(w, e, 6, vx, vy + icf(w, e, 4011), -1.0F, KEEP, KEEP);
        return true;
    }
    case 103:   // the air spin: the control energy from nothing (acceleration x IC 4012), gravity from IC 4013 up at IC 4014 of its pull
        brawl_ke_reset(w, e, BRAWL_KE_CONTROL, 0, 0.0F, 0.0F);
        x->ctrl_mul *= icf(w, e, 4012);
        brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, icf(w, e, 4013));
        gr->accel[1] *= icf(w, e, 4014);
        return true;
    case 104: {   // the homing flight: toward the target (RA-Float 4 / 5) at IC 4005, off by IC 4003..4004 degrees, for as many frames as it takes
        f32 dx = x->ra_float[4] - e->posture.pos.x, dy = x->ra_float[5] - e->posture.pos.y;
        f32 dl = sm_sqrtf(dx * dx + dy * dy);
        f32 ux = dl > 1e-20F ? dx / dl : 0.0F, uy = dl > 1e-20F ? dy / dl : 0.0F;
        f32 a = icf(w, e, 4003) + brawl_randf(w, e, "sonic_homing") * (icf(w, e, 4004) - icf(w, e, 4003));
        if (dx < 0.0F) a = -a;
        f32 s, c;
        brawl_sincos_rad(0.017453292F * a, &s, &c);
        f32 rx = ux * c - uy * s, ry = ux * s + uy * c;
        stop_set(w, e, 6, rx * icf(w, e, 4005), ry * icf(w, e, 4005), -1.0F, KEEP, KEEP);
        BrawlEnergy *st = &x->en[BRAWL_KE_STOP];
        f32 v = sm_sqrtf(st->speed[0] * st->speed[0] + st->speed[1] * st->speed[1]);
        f32 f1 = 1.0F;
        if (v > 0.0F) f1 = dl / v + 0.5F;
        x->ra_int[2] = (s32)f1;
        return true;
    }
    case 105: case 106:   // the dash's hold: the stop energy (mode 0) at IC 4018 forward (106: gravity from nothing too)
        stop_set(w, e, 0, icf(w, e, 4018) * lr, 0.0F, -1.0F, KEEP, KEEP);
        if (type == 106) brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, sum[1]);
        return true;
    case 107: case 108:
        sdash_common(w, e, sum, prev);
        if (type == 107) {   // the dash on the ground: the stop energy (mode 0) at RA-Float 4 forward, braking IC 4024 up to IC 4026; leaving the
                             // ground (a hop) unless it follows the charge or the turn
            stop_set(w, e, 0, x->ra_float[4] * lr, 0.0F, -1.0F, icf(w, e, 4024), -1.0F);
            x->en[BRAWL_KE_STOP].limit[0] = icf(w, e, 4026);
            if (prev != 107 && prev != 108 && x->prev_status != SN_LW_HOLD && x->prev_status != SN_S_TURN) {
                to_air(w, e);
                brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, icf(w, e, 4022));
            }
        } else {   // in the air: the control energy (mode 11) at RA-Float 5 forward, free in both axes up to IC 4027; gravity from IC 4023
                   // (the speed it had after the charge or the turn)
            x->en_on = 0;
            brawl_ke_reset(w, e, BRAWL_KE_CONTROL, 11, 0.0F, 0.0F);
            ctl->speed[0] = x->ra_float[5] * lr;
            ctl->speed[1] = 0.0F;
            x->ctrl_mul = icf(w, e, 4028), x->ctrl_add = 0.0F, x->ctrl_mul_y = icf(w, e, 4029);
            ctl->brake[0] = icf(w, e, 4025), ctl->brake[1] = 0.0F;
            ctl->stable[0] = ctl->stable[1] = icf(w, e, 4027);
            ctl->limit[0] = ctl->limit[1] = icf(w, e, 4027);
            f32 gy = sum[1];
            if (prev != 107 && prev != 108 && x->prev_status != SN_LW_HOLD && x->prev_status != SN_S_TURN) gy = icf(w, e, 4023);
            brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, gy);
        }
        return true;
    case 109: {   // the turn: the stop energy (mode 0) at the speed, braking to IC 4044 of it the other way over the motion
        f32 end = brawl_motion_end(w, e, x->motion);
        stop_set(w, e, 0, sum[0], 0.0F, -1.0F, KEEP, KEEP);
        x->en[BRAWL_KE_STOP].accel[0] = end > 0.0F ? -(sum[0] + sum[0] * icf(w, e, 4044)) / end : 0.0F;
        return true;
    }
    case 110:   // the dash's end on the ground: the ground special's stop energy (the base's type 6: mode 0 at the speed's x) braking by IC 4034
        stop_set(w, e, 0, sum[0], 0.0F, 0.0F, icf(w, e, 4034), -1.0F);
        return true;
    case 111:   // ... in the air: the stop energy (mode 6) from the speed's x braking by IC 4035, gravity from its y
        stop_set(w, e, 6, sum[0], 0.0F, 0.0F, icf(w, e, 4035), -1.0F);
        brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, sum[1]);
        return true;
    case 112:   // Jump_Aerial (the base's type 2); after the air dash or the charge the control speed follows the speed it had (IC 4045 of it)
        brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, icf(w, e, 3017) * icf(w, e, 3013));
        brawl_ke_reset(w, e, BRAWL_KE_CONTROL, 0, icf(w, e, 3018) * x->pad.stick[0], 0.0F);
        if (prev == 108 || prev == 106 || prev == 116) {
            ctl->speed[0] = sum[0] * icf(w, e, 4045);
            ctl->speed[1] = 0.0F;
            ctl->limit[0] = sum[0] * sum[0] * icf(w, e, 4045);
            ctl->limit[1] = 0.0F;
        }
        return true;
    case 113: case 114:   // the jump (the base's type 1) with the control speed kept (113: from the speed, braking IC 4065, top IC 4066, at most IC 4067;
                          // the rise IC 4064 of it) or none (114: the spring's leap, acceleration x IC 4053 and top speed x IC 4052; the rise IC 4048,
                          // IC 4049 of it while RA-Bit 16, falling with IC 4050)
        sn_jump(w, e, sum);
        if (type == 113) {
            ctl->speed[0] = sum[0];
            ctl->speed[1] = 0.0F;
            ctl->brake[0] = icf(w, e, 4065), ctl->brake[1] = -1.0F;
            ctl->stable[0] = icf(w, e, 4066), ctl->stable[1] = -1.0F;
            ctl->limit[0] = icf(w, e, 4067), ctl->limit[1] = -1.0F;
            gr->speed[1] *= icf(w, e, 4064);
        } else {
            ctl->speed[0] = ctl->speed[1] = 0.0F;
            brawl_control_mul_x(e, icf(w, e, 4053), icf(w, e, 4052));
            gr->speed[1] = ra_bit(x, 16) ? icf(w, e, 4048) * icf(w, e, 4049) : icf(w, e, 4048);
            gr->accel[1] = icf(w, e, 4050);
        }
        return true;
    case 116:   // the charge in the air: the control energy (mode 0) from the speed's x (acceleration x IC 4062), gravity from its y
        brawl_ke_reset(w, e, BRAWL_KE_CONTROL, 0, sum[0], 0.0F);
        x->ctrl_mul *= icf(w, e, 4062);
        brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, sum[1]);
        return true;
    case 117:   // the dash and the run: the base's type 25 (the control energy, mode 5)
        brawl_ke_reset(w, e, BRAWL_KE_CONTROL, 5, sum[0], 0.0F);
        return true;
    case 115:   // the arrival: the stop energy (mode 6) from nothing, set each frame by its update (toward the target in RA-Basic 3 frames)
        stop_set(w, e, 6, 0.0F, 0.0F, -1.0F, KEEP, KEEP);
        return true;
    default:
        return false;
    }
}

// ref: the transactor's updateEnergySub methods (0x80AC7FCC..0x80AC8F7C), by the type
static void sn_energy(World *w, Entity *e, int id, int post)
{
    BrawlExt *x = brawl_ext(e);
    BrawlEnergy *en = &x->en[id];
    s32 k = x->kinetic;
    if (id == BRAWL_KE_STOP && !post) {
        if (k == 100) {   // (0x80AC7FCC) the hop's speed x falls by IC 4002 a frame (its y is kept)
            en->speed[0] *= icf(w, e, 4002);
        } else if (k == 101) {   // (0x80AC80AC) until IC 24005 frames of the flight are counted, the speed loses IC 4017 a frame
            if (x->ra_int[2] <= ici(w, e, 24005)) {
                f32 m = sm_sqrtf(en->speed[0] * en->speed[0] + en->speed[1] * en->speed[1]);
                if (m <= icf(w, e, 4017)) {
                    en->speed[0] = en->speed[1] = 0.0F;
                } else {
                    f32 ux = en->speed[0], uy = en->speed[1];
                    f32 il = brawl_rsqrtf(ux * ux + uy * uy);
                    en->speed[0] = ux * il * (m - icf(w, e, 4017));
                    en->speed[1] = uy * il * (m - icf(w, e, 4017));
                }
            }
        } else if (k == 104) {   // (0x80AC8328) the flight steers toward the target: turning at most IC 4008 degrees a frame, within IC 4006
            f32 tx = x->ra_float[4], ty = x->ra_float[5];
            f32 dx = tx - e->posture.pos.x, dy = ty - e->posture.pos.y;
            f32 cx = en->speed[0], cy = en->speed[1];
            f32 a = brawl_atan2_fidx(cy, cx) * (BRAWL_PI / 128.0F);
            if (a < 0.0F) a += 6.2831855F;
            f32 b = brawl_atan2_fidx(dy, dx) * (BRAWL_PI / 128.0F);
            if (b < 0.0F) b += 6.2831855F;
            f32 diff = b - a;
            if (diff >= 3.1415927F) diff = b - a - 6.2831855F;
            f32 sp = sm_sqrtf(cx * cx + cy * cy);
            f32 f1 = 1.0F;
            if (sp > 0.0F) f1 = sm_sqrtf(dx * dx + dy * dy) / sp;
            if (f1 > 0.0F) diff = diff / f1;
            f32 vx = cx, vy = cy;
            if (x->ra_int[2] <= 0) {
                if (vx * vx + vy * vy > icf(w, e, 4006) * icf(w, e, 4006)) {
                    f32 il = brawl_rsqrtf(vx * vx + vy * vy);
                    vx = vx * il * icf(w, e, 4006), vy = vy * il * icf(w, e, 4006);
                }
                if (vx * vx + vy * vy <= icf(w, e, 4007) * icf(w, e, 4007)) {
                    vx = vy = 0.0F;
                } else {
                    f32 m = sm_sqrtf(vx * vx + vy * vy);
                    f32 il = brawl_rsqrtf(vx * vx + vy * vy);
                    vx = vx * il * (m - icf(w, e, 4007)), vy = vy * il * (m - icf(w, e, 4007));
                }
                if (sm_absf(diff) > 0.017453292F * icf(w, e, 4008)) diff = sgn(diff) * 0.017453292F * icf(w, e, 4008);
            }
            f32 s, c;
            brawl_sincos_rad(diff, &s, &c);
            en->speed[0] = vx * c - vy * s;
            en->speed[1] = vx * s + vy * c;
        } else if (k == 115) {   // (0x80AC8D78) the whole way to the target in RA-Basic 3 frames
            s32 n = x->ra_int[3];
            if (n <= 0) n = 1;
            f32 dx = x->ra_float[4] - e->posture.pos.x, dy = x->ra_float[5] - e->posture.pos.y;
            f32 dl = sm_sqrtf(dx * dx + dy * dy);
            f32 sx = dx, sy = dy;
            if (n > 1 && dl > 1e-20F) {
                f32 k2 = (dl / (f32)n) / dl;
                sx = dx * k2, sy = dy * k2;
            }
            en->speed[0] = sx, en->speed[1] = sy;
        } else if (k == 107) {   // (0x80AC8880) the slope pulls on the dash (accel x), its top speed rises or falls with the slope's steepness
            f32 sp60 = 0.0F, f31 = 0.0F;
            if (e->situation == SM_GROUND && e->coll.floor_line >= 0) {
                Vec2 n = e->coll.floor_normal;
                if (sgn(en->speed[0]) != sgn(n.x)) {
                    sp60 = n.x * icf(w, e, 4040);
                    f31 = sm_absf(n.x) * -icf(w, e, 4041);
                } else {
                    sp60 = n.x * icf(w, e, 4038);
                    f31 = sm_absf(n.x) * icf(w, e, 4039);
                }
            }
            en->accel[0] = sp60;
            en->accel[1] = 0.0F;
            en->limit[0] += f31;
            en->limit[1] = -1.0F;
        }
    } else if (id == BRAWL_KE_STOP && post && k == 107) {
        // (0x80AC8880, after the base update) the dash brakes by its own brake; its speed turns Sonic round when it reverses
        f32 t5 = en->speed[0];
        if (sm_absf(t5) <= en->brake[0]) {
            en->speed[0] = en->speed[1] = 0.0F;
        } else {
            en->speed[0] = t5 - en->brake[0] * sgn(t5);
            en->speed[1] = 0.0F;
        }
        if (sgn(en->speed[0]) != (f32)e->posture.facing) e->posture.facing = (s8)-e->posture.facing;
        x->ra_float[4] = sm_absf(en->speed[0]);
    } else if (id == BRAWL_KE_GRAVITY && !post && (k == 103 || k == 114)) {
        // (0x80AC8274 / 0x80AC8CC4) the pull is back to normal when RA-Basic 2 has run out
        if (x->ra_int[2] == 0) en->accel[1] = -icf(w, e, 3023);
    } else if (id == BRAWL_KE_CONTROL && post && k == 108) {
        // (0x80AC87C8) RA-Float 5 follows the air dash's speed
        x->ra_float[5] = sm_absf(en->speed[0]);
    } else if (id == BRAWL_KE_CONTROL && !post && k == 117) {
        // (0x80AC8F7C) RA-Bit 22 once: the braking is scaled by IC 4068
        if (ra_bit(x, 22)) {
            ra_set(x, 22, false);
            en->brake[0] *= icf(w, e, 4068);
            en->brake[1] *= icf(w, e, 4068);
        }
    }
}

// ref: ftSonicTransactor::notifyEventCollisionSearch (0x80AC6378) and processCollision (0x80AC62B0): in SpecialN (0x112) the parts of an opponent in the
// script's Inert Collision (radius 75, 10 up and 10 forward) are reported each frame, and the target (RA-Float 4 / 5, RA-Bit 16) is the centre of the
// first one reported (the probe: sp_sonic_homing_hit, the flight's heading is the centre of Fox's hurtbox 0 of the frame before; the game's "nearer one
// replaces it" test never gets to choose, claim brawl.sonic.search-first)
static void homing_search(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (!x->inert_on) return;
    f32 lr = (f32)e->posture.facing;
    Vec3 c = v3(e->posture.pos.x + x->inert_off.z * lr, e->posture.pos.y + x->inert_off.y, e->posture.pos.z - x->inert_off.x * lr);
    for (s32 i = 0; i < w->nentities; i++) {
        const Entity *f = &w->entities[i];
        if (f == e || f->kind != SM_KIND_FIGHTER || f->game != SM_GAME_BRAWL) continue;
        const HitBody *body = &f->hit.body;
        if (body->state >= 2 || body->timed >= 2) continue;
        for (u32 j = 0; j < body->nhurt && j < SM_HURTBOXES; j++) {
            const Hurtbox *hu = &f->hit.hurt[j];
            if (hu->state == SM_HURT_NONE) break;
            if (hu->state == SM_HURT_INTANGIBLE) continue;
            if (!hit_test_capsules(c, c, x->inert_size, hu->wa, hu->wb, hu->radius)) continue;
            x->ra_float[4] = 0.5F * (hu->wa.x + hu->wb.x);
            x->ra_float[5] = 0.5F * (hu->wa.y + hu->wb.y);
            ra_set(x, 16, true);
            return;
        }
    }
}

// --- Spin Dash (ftSonicStatusUniqProcessSpecialSDash, 0x11E) -------------------------------------------------------------------------------

// ref: m123:f2b4 (0x81092BC0): on the ground the dash's motion follows its speed (RA-Float 4 against IC 4030): SpecialSDashHi (472) above it, the slow
// roll (473) at or below it; the fast one takes correction 1. RA-Bit 18 (the hop's) ends on the ground.
static void sdash_motion(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (air(e)) return;
    ra_set(x, 18, false);
    bool lo = x->motion == 473 || x->motion == 484;
    if (!lo) {
        if (x->ra_float[4] <= icf(w, e, 4030)) brawl_change_motion(w, e, 473, 0.0F, 1.0F);
        return;
    }
    if (x->ra_float[4] > icf(w, e, 4030)) {
        brawl_change_motion(w, e, 472, 0.0F, 1.0F);
        x->correct = 1;
    }
}

// ref: m123:f664 (0x81092F70): in the slow roll the correction is 2 while the stick is held back past IC 3164, else 1
static void sdash_correct(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (air(e) || x->motion != 473) return;
    x->correct = x->pad.stick[0] * (f32)e->posture.facing <= icf(w, e, 3164) ? 2 : 1;
}

// ref: m123:f7d0 (0x810930DC): the slow roll plays at its speed's share of IC 4030, times IC 4031
static void sdash_rate(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (x->motion != 473) return;
    f32 f31 = sm_absf(air(e) ? x->ra_float[5] : x->ra_float[4]) / icf(w, e, 4030);
    if (f31 < 0.0F) f31 = 0.0F;
    else if (f31 > 1.0F) f31 = 1.0F;
    x->rate = f31 * icf(w, e, 4031);
}

// the speed m123:fbc0 reads: RA-Float 4 on the ground, 5 in the air
static f32 sdash_speed(const Entity *e) { return air(e) ? brawl_cext(e)->ra_float[5] : brawl_cext(e)->ra_float[4]; }

// ref: ftSonicStatusUniqProcessSpecialSDash::initStatus (0x810929BC)
static void sdash_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (x->prev_status != SN_S_TURN) x->ra_int[3] = ici(w, e, 24008);
    if (x->prev_status != SN_LW_HOLD && x->prev_status != SN_S_TURN) {
        ra_set(x, 18, true);
    } else {
        sdash_motion(w, e);
        sdash_correct(w, e);
        sdash_rate(w, e);
    }
}

// ref: ftSonicStatusUniqProcessSpecialSDash::execStatus (0x81092ADC), m123:f928: unless the hop is on (RA-Bit 18), the dash's hitbox lives while the speed
// is above IC 4030 (RA-Bit 16 asks the script to make it); RA-Bit 19 is set
static void sdash_exec(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (!ra_bit(x, 18)) {
        f32 t1 = sdash_speed(e);
        if (e->hit.hb[0].state != SM_HB_OFF) {
            if (t1 <= icf(w, e, 4030)) e->hit.hb[0].state = SM_HB_OFF;
        } else if (t1 > icf(w, e, 4030)) {
            ra_set(x, 16, true);
        }
    }
    ra_set(x, 19, true);
}

// ref: ftSonicStatusUniqProcessSpecialSDash::execFixPos (0x81092B64), m123:f9fc: the hitbox's power runs from IC 4032 to IC 4033 with the speed between
// IC 4030 and the top speed (IC 4026 on the ground, 4027 in the air)
static void sdash_power(World *w, Entity *e, bool in_air)
{
    if (e->hit.hb[0].state != SM_HB_OFF) {
        f32 t2 = in_air ? brawl_cext(e)->ra_float[5] : brawl_cext(e)->ra_float[4];
        f32 f30 = t2 - icf(w, e, 4030);
        if (f30 != 0.0F) f30 = f30 / ((in_air ? icf(w, e, 4027) : icf(w, e, 4026)) - icf(w, e, 4030));
        if (f30 > 1.0F) f30 = 1.0F;
        else if (f30 < 0.0F) f30 = 0.0F;
        e->hit.hb[0].damage = (f32)(s32)(f30 * (icf(w, e, 4033) - icf(w, e, 4032)) + icf(w, e, 4032));
    }
}

static void sdash_fixpos(World *w, Entity *e)
{
    sdash_power(w, e, air(e));
    sdash_motion(w, e);
    sdash_correct(w, e);
    sdash_rate(w, e);
}

// --- Spin Charge (ftSonicStatusUniqProcessSpecialLwHold, 0x124) -----------------------------------------------------------------------------

// ref: m123:1025c (0x81093B68): the charge is at most IC 4056
static void charge_cap(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (x->ra_float[4] > icf(w, e, 4056)) x->ra_float[4] = icf(w, e, 4056);
}

// ref: ftSonicStatusUniqProcessSpecialLwHold::initStatus (0x8109392C)
static void lwhold_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    x->ra_float[4] = air(e) ? icf(w, e, 4055) : icf(w, e, 4054);
    charge_cap(w, e);
}

// ref: ftSonicStatusUniqProcessSpecialLwHold::execStatus (0x810939F0): the charge falls by IC 4057 a frame; a press of A or B (once the wait of IC 24010
// frames, RA-Basic 3, is out) adds IC 4061; the motion plays faster with a fuller charge (m123:10300)
static void lwhold_exec(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    f32 t1 = x->ra_float[4], f31;
    if (x->ra_int[3] > 0) {
        x->ra_int[3]--;
        f31 = t1 - icf(w, e, 4057);
    } else {
        f31 = t1 - icf(w, e, 4057);
        if (x->pad.trigger & (brawl_button_mask(1) | brawl_button_mask(0))) {
            x->ra_int[3] = ici(w, e, 24010);
            f31 = t1 - icf(w, e, 4057) + icf(w, e, 4061);
        }
    }
    x->ra_float[4] = f31;
    charge_cap(w, e);
    f32 f30 = x->ra_float[4] / icf(w, e, 4056);
    if (f30 < 0.0F) f30 = 0.0F;
    else if (f30 > 1.0F) f30 = 1.0F;
    x->rate = icf(w, e, 4059) + f30 * (icf(w, e, 4058) - icf(w, e, 4059));
}

// ref: ftSonicStatusUniqProcessSpecialLwHold::exitStatus (0x81093D18): into the dash the charge becomes its length, RA-Basic 2: its share of IC 4056 times
// IC 4063 times IC 24007, at least IC 24006
static void lwhold_exit(World *w, Entity *e, s32 next)
{
    BrawlExt *x = brawl_ext(e);
    if (next != SN_S_DASH) return;
    f32 t1 = x->ra_float[4], f30;
    if (t1 / icf(w, e, 4056) < 0.0F) {
        f30 = 0.0F;
    } else {
        f30 = t1 / icf(w, e, 4056);
        if (f30 > 1.0F) f30 = 1.0F;
    }
    f30 = f30 * icf(w, e, 4063) * (f32)ici(w, e, 24007);
    if (f30 < (f32)ici(w, e, 24006)) f30 = (f32)ici(w, e, 24006);
    x->ra_int[2] = (s32)f30;
}

// --- Spin Dash's wall (ftSonicStatusUniqProcessSpecialSWallEnd, 0x121) ----------------------------------------------------------------------

// ref: ftSonicStatusUniqProcessSpecialSWallEnd::initStatus (0x81094194): the motion by the wall it met (475 with a wall to the right, else 476)
// (ftUtil::adjustWall's placement against the wall is not ported: divergence brawl.sonic.wall-adjust)
static void wall_init(World *w, Entity *e)
{
    bool right = (e->coll.mask_curr & SM_COLL_RWALL) != 0;
    brawl_change_motion(w, e, right ? 475 : 476, 0.0F, 1.0F);
}

// ref: ftSonic::notifyEventChangeStatus (m123:8eec) for SpecialHi: the spring's top node, its constants' offset (IC 4001 across, 4002 up) from his feet, is where he
// goes: RA-Float 4 / 5, which the arrival kinetic (type 115) walks him to in RA-Basic 3 frames
static void hi_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    const BrawlChar *c = brawl_char(w, e);
    f32 ox = 0.0F, oy = 0.0F;
    if (c->narticles > 0 && c->art[0].nblk > 2) {
        u32 wx = c->art[0].blk[1], wy = c->art[0].blk[2];
        memcpy(&ox, &wx, 4);
        memcpy(&oy, &wy, 4);
    }
    x->ra_float[4] = e->posture.pos.x + ox * (f32)e->posture.facing;
    x->ra_float[5] = e->posture.pos.y + oy;
}

static bool sn_init(World *w, Entity *e, s32 status)
{
    switch (status) {
    case SN_S_DASH: sdash_init(w, e); break;
    case SN_LW_HOLD: lwhold_init(w, e); break;
    case SN_S_WALL: wall_init(w, e); break;
    case SN_HI: hi_init(w, e); break;
    default: break;
    }
    return true;
}

static bool sn_exec(World *w, Entity *e, s32 status)
{
    switch (status) {
    case SN_N: homing_search(w, e); break;
    case SN_S_DASH: sdash_exec(w, e); break;
    case SN_LW_HOLD: lwhold_exec(w, e); break;
    default: break;
    }
    return true;
}

static bool sn_fixpos(World *w, Entity *e, s32 status)
{
    if (status == SN_S_DASH) sdash_fixpos(w, e);
    return true;
}

// ref: ftSonic::notifyEventCollisionAttack (m123:9110, RA-Bit 17 in SpecialSDash) and notifyEventCollisionAttackCheck (m123:91e4): a hit of the dash costs it IC 24009
// of the time it has (RA-Basic 3) and IC 4042 of its speeds (RA-Float 4 / 5 and the energy's: the stop energy on the ground, the control energy in the air)
static void sn_attack(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    if (status != SN_S_DASH) return;
    x->ra_int[3] -= ici(w, e, 24009);
    x->ra_float[5] -= icf(w, e, 4042);
    if (x->ra_float[5] < 0.0F) x->ra_float[5] = 0.0F;
    x->ra_float[4] -= icf(w, e, 4042);
    if (x->ra_float[4] < 0.0F) x->ra_float[4] = 0.0F;
    BrawlEnergy *en = &x->en[air(e) ? BRAWL_KE_CONTROL : BRAWL_KE_STOP];
    f32 t17 = en->speed[0];
    en->speed[0] = sm_absf(t17) <= icf(w, e, 4042) ? 0.0F : t17 - icf(w, e, 4042) * sgn(t17);
}

// the power follows the speed through the hitlag too (the probe: the hit's cost shows in the hitbox the frame after)
static bool sn_exec_stop(World *w, Entity *e, s32 status)
{
    if (status == SN_S_DASH) sdash_power(w, e, air(e));
    return true;
}

// ref: ftSonic::notifyEventChangeSituation (m123:9944): after the base's, the jump count is put back in the hold, dash, end, turn, jump, charge and charge-end statuses
// (the probe: jumps_used 0 through the whole Spin Dash, off the stage's edge and in the fall after it; claim brawl.sonic.keep-jumps)
static bool sn_keep_jumps(World *w, Entity *e, s32 status)
{
    (void)w; (void)e;
    return status == SN_S_HOLD || status == SN_S_DASH || status == SN_S_END || status == SN_S_TURN || status == SN_S_SPIN || status == SN_LW_HOLD || status == SN_LW_END;
}

static bool sn_exit(World *w, Entity *e, s32 status, s32 next)
{
    if (status == SN_LW_HOLD) lwhold_exit(w, e, next);
    return false;
}

// One Spring Jump an air time: SpecialHi's action script raises LA-Bit 61 (ground and air alike) and his Fall override, with it up, plays FallSpecial
// and turns the jumps' group (18) off. The game also starts none of his four specials while it is up in the air (the probes sp_sonic_spring_again,
// _n, _sl: up, neutral, side and down B in the fall after the leap all leave him falling; an air attack and an air dodge come out). The code that
// reads the bit for the specials' terms isn't found (as Zero Suit Samus's Flip Jump, claim brawl.zss.flip-once); the bit and the probes agree.
// It goes down in his Landing, Landing_Light, Landing_Attack_Air, Landing_Fall_Special, cliff and Dead overrides' scripts (0x16..0x19, 0x74,
// 0xBD: 12 0B LA-Bit 61), with a reacting hit (ftSonic::notifyEventOnDamage m123:9ac4; here the damage statuses' start) and his link event 6
// (m123:9888, not ported). (ftSonic::notifyEventChangeSituation m123:9944 also takes it down for situation kind 3, none of ours: a hook that
// cleared it on the landing itself ran before Landing's script reads it and changed the landing.) Claim brawl.sonic.spring-once.
static bool la61(const BrawlExt *x) { return (x->la_bit[61 / 32] >> (61 % 32)) & 1u; }
static void la61_off(BrawlExt *x) { x->la_bit[61 / 32] &= ~(1u << (61 % 32)); }

static bool sn_refuse(World *w, Entity *e, s32 action)
{
    (void)w;
    return action >= SN_N && action <= SN_LW && air(e) && la61(brawl_ext(e));
}

static bool sn_init_common(World *w, Entity *e, s32 status)
{
    (void)w;
    if (status >= 0x43 && status <= 0x46) la61_off(brawl_ext(e));   // Damage, Damage_Air, Damage_Fly, Damage_Fly_Roll
    return false;
}

const BrawlUniq kBrawlUniqSonic = { .kind = 0x2F, .init = sn_init, .exec = sn_exec, .exit = sn_exit, .fixpos = sn_fixpos, .attack = sn_attack, .exec_stop = sn_exec_stop, .keep_jumps = sn_keep_jumps, .kinetic = sn_kinetic, .energy = sn_energy,
                                    .refuse = sn_refuse, .init_common = sn_init_common };
