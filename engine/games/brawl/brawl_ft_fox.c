// brawl_ft_fox.c — Fox's, Falco's and Wolf's specials (Wolf: kBrawlUniqWolf at the end) (brawl_uniq.h). Falco has no uniq-process classes of his own: his
// status table holds Fox's (ftFoxStatusUniqProcess*; claim brawl.falco.uniq), read with his own constants, and
// his status ids are Fox's for SpecialN/S/Hi (0x112..0x114, 0x117..0x119). Their down specials differ: Fox's
// reflector is code (0x115, 0x11A..0x11C), Falco's SpecialLw (0x115) is scripts only (brawl_hit.c's 06 17).
// Their blasters are articles (brawl_article.c).
//
// There is no Brawl decomp: each rule below cites the function it was read from (tools/brawl_lift.py on a RAM
// dump, docs/porting/brawl.md step 4) and is checked against the Dolphin probe (tests/brawl/sp_fox_*,
// sp_falco_*, proj_*).
#include "brawl_uniq.h"

#include <string.h>

#include "brawl_fighter.h"
#include "brawl_math.h"
#include "brawl_status.h"

enum {
    FOX_SPECIAL_N = 0x112, FOX_SPECIAL_S = 0x113, FOX_SPECIAL_HI_HOLD = 0x114, FOX_SPECIAL_LW_START = 0x115,
    FOX_SPECIAL_HI = 0x117, FOX_SPECIAL_HI_LANDING = 0x118, FOX_SPECIAL_HI_BOUND = 0x119,
    FOX_SPECIAL_LW_LOOP = 0x11A, FOX_SPECIAL_LW_END = 0x11C,
};

static f32 icf(World *w, Entity *e, s32 ic) { return brawl_ic_basic_f(w, e, ic); }
static s32 ici(World *w, Entity *e, s32 ic) { return brawl_ic_basic_i(w, e, ic); }
static f32 lr(const Entity *e) { return (f32)e->posture.facing; }
static bool air(const Entity *e) { return e->situation == SM_AIR; }
static bool ra_bit(const BrawlExt *x, int n) { return (x->ra_bit[n / 32] >> (n % 32)) & 1; }
static void ra_on(BrawlExt *x, int n) { x->ra_bit[n / 32] |= 1u << (n % 32); }
static void la_on(BrawlExt *x, int n) { x->la_bit[n / 32] |= 1u << (n % 32); }
static void enable(BrawlExt *x, int id) { x->en_on |= 1u << id; }

// soKineticUtility::clearUnableEnergy: the energy's speed and acceleration cleared, the energy off.
static void clear_unable(BrawlExt *x, int id)
{
    BrawlEnergy *en = &x->en[id];
    en->speed[0] = en->speed[1] = en->accel[0] = en->accel[1] = 0.0F;
    x->en_on &= ~(1u << id);
}

// soKineticModuleImpl::getSumSpeed: the enabled energies' speeds added.
static void sum_speed(const BrawlExt *x, f32 out[2])
{
    out[0] = out[1] = 0.0F;
    for (int i = 0; i < BRAWL_KE_COUNT; i++)
        if ((x->en_on >> i) & 1) {
            out[0] += x->en[i].speed[0];
            out[1] += x->en[i].speed[1];
        }
}

static f32 vlen(f32 x, f32 y)
{
    f32 s = x * x + y * y;
    return s <= 1.17549435e-38F ? 0.0F : sm_sqrtf(s);
}

static f32 atan2r(f32 y, f32 x) { return BRAWL_FIDX_TO_RAD(brawl_atan2_fidx(y, x)); }

// Vec2f::angle: the angle between two vectors, 0..pi.
static f32 vangle(f32 ax, f32 ay, f32 bx, f32 by) { return atan2r(sm_absf(ax * by - ay * bx), ax * bx + ay * by); }

// ftUtil::setXAngle(360 - deg(a)): Fire's body pitched along its flight (brawl_uniq.h).
static void set_x_angle(Entity *e, f32 rad) { brawl_xangle_set(e, 360.0F - 57.29578F * rad); }

// --- the reflector (Fox) --------------------------------------------------------------------------------------

// ref: ftFoxStatusUniqProcessReflector::initStatus (0x80A1BDB4): SpecialLwStart (0x115) keeps the summed speed's
// x divided by IC 4026 in the stop energy, y 0, the control and motion energies off (the probe's -0.1448
// becomes -0.0724; the action script's 0E 00 6 / 10 then carries it over as the summed speed)
static void reflector_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    f32 s[2];
    sum_speed(x, s);
    BrawlEnergy *st = &x->en[BRAWL_KE_STOP];
    st->speed[0] = s[0] / icf(w, e, 4026);
    st->speed[1] = 0.0F;
    enable(x, BRAWL_KE_STOP);
    clear_unable(x, BRAWL_KE_CONTROL);
    clear_unable(x, BRAWL_KE_MOTION);
}

// ref: ftFoxStatusUniqProcessReflector::execStatus (0x80A1BF08), in the air: the gravity energy on; while
// RA-Basic 2 (IC 24010 at SpecialLwStart, kept by the loop's status data) counts above 1 it holds Fox still
// (speed and acceleration 0), after that he falls at IC 4027 per frame (the probe: 3 frames still, then
// -0.0267, -0.0533, ...). The uniq process is shared by 0x115, 0x11A, 0x11B and SpecialLwEnd (0x11C), so
// the rule keeps running through an air SpecialLwEnd (tests/brawl/proj_shine_air_end).
static void reflector_exec(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    // SpecialLwLoop: the stick back past IC 3121 (Turn Sensitivity) with no turn running starts one (the
    // Impl's vtable +0x40, m97:e824 in ft_fox.rel: Turn.set(the common turn table, 1, 0))
    if (status == FOX_SPECIAL_LW_LOOP && !x->turn_step && x->pad.stick[0] * lr(e) <= icf(w, e, 3121)) brawl_turn_set(e, 0);
    if (!air(e)) return;
    BrawlEnergy *g = &x->en[BRAWL_KE_GRAVITY];
    enable(x, BRAWL_KE_GRAVITY);
    s32 n = x->ra_int[2];
    if (n - 1 > 0) {
        g->speed[1] = 0.0F;
        g->accel[1] = 0.0F;
    } else {
        g->accel[1] = -icf(w, e, 4027);
    }
    x->ra_int[2] = n - 1;
}

// --- Fire Fox / Fire Bird (ftFoxStatusUniqProcessFire) ---------------------------------------------------------

// ref: ftFoxStatusUniqProcessFire::initStatus (0x80A1AEC4)
static void fire_init(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    switch (status) {
    case FOX_SPECIAL_HI_HOLD: {
        // the charge: the stop energy keeps the summed speed's x / IC 4015 (reset mode 6), gravity's speed 0, the
        // control and motion energies off
        f32 s[2];
        sum_speed(x, s);
        brawl_energy_reset(e, BRAWL_KE_STOP, 6, s[0] / icf(w, e, 4015), 0.0F, 0.0F);
        x->en[BRAWL_KE_GRAVITY].speed[1] = 0.0F;
        enable(x, BRAWL_KE_GRAVITY);
        clear_unable(x, BRAWL_KE_CONTROL);
        clear_unable(x, BRAWL_KE_MOTION);
        break;
    }
    case FOX_SPECIAL_HI: {
        // the launch: the stick past IC 4018 sideways turns him to it (Posture.setStickLR); on the ground a stick
        // more than 90 degrees from the floor's normal slides along the floor, else he leaves the ground
        // (Situation air, ground correct 5) and, as in the air, flies along the stick when it is past IC 4019
        // (|x| + |y|), else straight up; speed IC 4020 in the stop energy, gravity off
        f32 sx = x->pad.stick[0], sy = x->pad.stick[1];
        if (sm_absf(sx) > icf(w, e, 4018)) e->posture.facing = sx > 0.0F ? 1 : -1;
        f32 l = lr(e), ang = BRAWL_PI * 0.5F, vx = 0.0F, vy = 0.0F;
        f32 spd = icf(w, e, 4020);
        if (!air(e)) {
            Vec2 n = e->coll.floor_normal;
            bool up = true;
            if (sm_absf(sx) + sm_absf(sy) >= icf(w, e, 4019) && vangle(n.x, n.y, sx, sy) >= BRAWL_PI * 0.5F) up = false;
            if (!up) {
                ang = atan2r(-n.x * l, n.y);
                vx = spd * l;
                vy = 0.0F;
            } else {
                brawl_set_situation(w, e, SM_AIR);
                x->correct = 5;
            }
        }
        if (air(e)) {
            if (sm_absf(sx) + sm_absf(sy) >= icf(w, e, 4019)) ang = atan2r(sy, sx * l);
            f32 s, c;
            brawl_sincos_fidx(BRAWL_RAD_TO_FIDX(ang), &s, &c);
            x->en[BRAWL_KE_GRAVITY].accel[1] = 0.0F;
            x->en_on &= ~(1u << BRAWL_KE_GRAVITY);
            vy = spd * s;
            vx = l * (spd * c);
        }
        BrawlEnergy *st = &x->en[BRAWL_KE_STOP];
        st->speed[0] = vx;
        st->speed[1] = vy;
        enable(x, BRAWL_KE_STOP);
        set_x_angle(e, ang);
        x->ra_float[4] = ang;
        break;
    }
    case FOX_SPECIAL_HI_LANDING:
        if (!air(e)) {
            x->en[BRAWL_KE_STOP].brake[0] = icf(w, e, 4022);
            x->en[BRAWL_KE_STOP].brake[1] = 0.0F;
        }
        break;
    case FOX_SPECIAL_HI_BOUND: {
        // off a wall or the floor: the stop energy's speed, its length x lr x IC 4024, along x
        BrawlEnergy *st = &x->en[BRAWL_KE_STOP];
        f32 v = vlen(st->speed[0], st->speed[1]);
        st->speed[0] = v * lr(e) * icf(w, e, 4024);
        st->speed[1] = 0.0F;
        break;
    }
    default: break;
    }
}

// ref: ftFoxStatusUniqProcessFire::execStatus (0x80A1B614)
static void fire_exec(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    BrawlEnergy *st = &x->en[BRAWL_KE_STOP];
    switch (status) {
    case FOX_SPECIAL_HI_HOLD:
        // in the air: held while RA-Basic 0 (the action script's count) is above 0, then falling at IC 4017;
        // the stop energy brakes by IC 4016
        if (air(e)) {
            x->en[BRAWL_KE_GRAVITY].accel[1] = x->ra_int[0] <= 0 ? -icf(w, e, 4017) : 0.0F;
            st->brake[0] = icf(w, e, 4016);
            st->brake[1] = 0.0F;
        }
        break;
    case FOX_SPECIAL_HI: {
        // past RA-Basic 1 > IC 24007 (the script's frame count) the flight brakes by IC 4021; on the ground
        // the pitch follows the floor
        st->brake[0] = x->ra_int[1] > ici(w, e, 24007) ? icf(w, e, 4021) : 0.0F;
        st->brake[1] = 0.0F;
        f32 a = x->ra_float[4];
        if (!air(e)) {
            Vec2 n = e->coll.floor_normal;
            a = atan2r(-n.x * lr(e), n.y);
        }
        set_x_angle(e, a);
        x->ra_float[4] = a;
        break;
    }
    case FOX_SPECIAL_HI_BOUND:
        // airborne: the motion energy on (reset 6, still); grounded: off
        if (air(e)) {
            if (!((x->en_on >> BRAWL_KE_MOTION) & 1)) {
                brawl_energy_reset(e, BRAWL_KE_MOTION, 6, 0.0F, 0.0F, 0.0F);
                enable(x, BRAWL_KE_MOTION);
            }
        } else {
            clear_unable(x, BRAWL_KE_MOTION);
        }
        break;
    default: break;
    }
}

// ref: ftFoxStatusUniqProcessFire::exitStatus (0x80A1BC30): leaving the flight or the bounce in the air, the
// fall special that follows lands with IC 24008 frames of lag (LA-Float 0), drifts at IC 4025 x (LA-Float 1)
// and can't landing-cancel (LA-Bit 3)
static bool fire_exit(World *w, Entity *e, s32 status)
{
    if ((status != FOX_SPECIAL_HI && status != FOX_SPECIAL_HI_BOUND) || !air(e)) return false;
    BrawlExt *x = brawl_ext(e);
    x->la_float[0] = (f32)ici(w, e, 24008);
    x->la_float[1] = icf(w, e, 4025);
    la_on(x, 3);
    return true;
}

// ref: ftFoxStatusUniqProcessFire::execFixPos (0x80A1BAC4): flying along the ground (RA-Bit 17, the script's) with
// the speed turned more than 90 + IC 4023 degrees from the floor's normal: bounce off it (SpecialHiBound)
static bool fire_fixpos(World *w, Entity *e, s32 status)
{
    if (status != FOX_SPECIAL_HI) return false;
    BrawlExt *x = brawl_ext(e);
    if (!ra_bit(x, 17) || air(e)) return true;
    f32 s[2];
    sum_speed(x, s);
    Vec2 n = e->coll.floor_normal;
    if (vangle(n.x, n.y, s[0], s[1]) >= 0.017453292F * (90.0F + icf(w, e, 4023))) x->pending_status = FOX_SPECIAL_HI_BOUND;
    return true;
}

// --- Fox Illusion / Falco Phantasm (ftFoxStatusUniqProcessIllusion, one status 0x113 in steps) ------------------

// ref: ftFoxStatusUniqProcessIllusion::stepChanged (0x80A1A664): RA-Basic 0 is the step (the action script moves
// it on; RA-Basic 1 the one stepChanged last saw), RA-Basic 2 its frames (IC 24001 / 24002).
static void illusion_step(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    s32 step = x->ra_int[0];
    x->ra_int[1] = step;
    BrawlEnergy *st = &x->en[BRAWL_KE_STOP];
    if (step == 0) {
        // the start: the summed speed's x / IC 4006 kept (in the air: reset 6 braking by IC 4007, gravity still)
        x->ra_int[2] = ici(w, e, 24001);
        f32 s[2];
        sum_speed(x, s);
        if (air(e)) {
            brawl_energy_reset(e, BRAWL_KE_STOP, 6, s[0] / icf(w, e, 4006), 0.0F, icf(w, e, 4007));
            st->brake[1] = 0.0F;
            x->en[BRAWL_KE_GRAVITY].speed[1] = 0.0F;
            x->en[BRAWL_KE_GRAVITY].accel[1] = 0.0F;
            enable(x, BRAWL_KE_GRAVITY);
        } else {
            st->speed[0] = s[0] / icf(w, e, 4006);
            st->speed[1] = 0.0F;
        }
        clear_unable(x, BRAWL_KE_CONTROL);
        clear_unable(x, BRAWL_KE_MOTION);
    } else if (step == 2) {
        // the end: forward at IC 4009 braking by IC 4010 (air: 4011, 4012, gravity's acceleration 0)
        x->ra_int[2] = ici(w, e, 24002);
        bool a = air(e);
        st->brake[0] = icf(w, e, a ? 4012 : 4010);
        st->brake[1] = 0.0F;
        st->speed[0] = icf(w, e, a ? 4011 : 4009) * lr(e);
        st->speed[1] = 0.0F;
        enable(x, BRAWL_KE_STOP);
        if (a) x->en[BRAWL_KE_GRAVITY].accel[1] = 0.0F;
        clear_unable(x, BRAWL_KE_MOTION);
    }
}

// ref: ftFoxStatusUniqProcessIllusion::execStatus (0x80A1AB38)
static void illusion_exec(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    s32 step = x->ra_int[0];
    if (step != x->ra_int[1]) illusion_step(w, e);
    switch (step) {
    case 0: case 2:
        // in the air, once RA-Basic 2 has run out: gravity reset, falling at IC 4008 (start) / 4013 (end)
        if (air(e) && x->ra_int[2] == 0) {
            // (ftKineticEnergyGravity::resetEnergy mode 0: the gravity parameters too; a flash from the ground has had none yet)
            BrawlEnergy *g = &x->en[BRAWL_KE_GRAVITY];
            g->speed[0] = g->speed[1] = 0.0F;
            brawl_gravity_params(w, e);
            g->accel[1] = -icf(w, e, step == 0 ? 4008 : 4013);
            enable(x, BRAWL_KE_GRAVITY);
        }
        break;
    case 1:
        // the dash: B pressed stops it short (the next step, RA-Bits 17 and 16)
        if (x->pad.trigger & brawl_button_mask(1)) {
            x->ra_int[0]++;
            ra_on(x, 17);
            ra_on(x, 16);
            illusion_step(w, e);
        }
        break;
    default: break;
    }
}

// --- dispatch ---------------------------------------------------------------------------------------------------

// Fox and Wolf have a reflector uniq process (Wolf's ftWolfStatusUniqProcessReflectorImpl, 0x80A1BDB4 / 0x80A1BF08 in the dump, is
// Fox's line for line with IC 4026 / 4027); Falco's SpecialLw is scripts only.
static bool own_reflector(World *w, Entity *e)
{
    s32 k = brawl_char(w, e)->base.kind;
    return k == 0x06 || k == 0x2C;
}

static bool is_fire(s32 status) { return status == FOX_SPECIAL_HI_HOLD || (status >= FOX_SPECIAL_HI && status <= FOX_SPECIAL_HI_BOUND); }

static bool fox_init(World *w, Entity *e, s32 status)
{
    bool fox = own_reflector(w, e);
    if (is_fire(status)) fire_init(w, e, status);
    else if (fox && status == FOX_SPECIAL_LW_START) reflector_init(w, e);
    else return false;
    return true;
}

static bool fox_exec(World *w, Entity *e, s32 status)
{
    bool fox = own_reflector(w, e);
    if (status == FOX_SPECIAL_S) illusion_exec(w, e);
    else if (is_fire(status)) fire_exec(w, e, status);
    else if (fox && (status == FOX_SPECIAL_LW_START || (status >= FOX_SPECIAL_LW_LOOP && status <= FOX_SPECIAL_LW_END)))
        reflector_exec(w, e, status);
    else return false;   // SpecialN: ftFoxStatusUniqProcessBlaster has no exec (the action script runs it; the
                         // loop's B buffer RA-Bit 18 replays SpecialNLoop: tests/brawl/proj_laser_repeat)
    return true;
}

static bool fox_exit(World *w, Entity *e, s32 status, s32 next)
{
    (void)next;
    return fire_exit(w, e, status);
}

// ref: ftFoxStatusUniqProcessFire::execStop (0x80A1BA5C): the pitch holds through hitlag
static bool fox_exec_stop(World *w, Entity *e, s32 status)
{
    (void)w;
    if (!is_fire(status)) return false;
    set_x_angle(e, brawl_ext(e)->ra_float[4]);
    return true;
}

const BrawlUniq kBrawlUniqFox = { .kind = 0x06, .init = fox_init, .exec = fox_exec, .exit = fox_exit, .fixpos = fire_fixpos,
                                  .exec_stop = fox_exec_stop };
const BrawlUniq kBrawlUniqFalco = { .kind = 0x13, .init = fox_init, .exec = fox_exec, .exit = fox_exit,
                                    .fixpos = fire_fixpos, .exec_stop = fox_exec_stop };
// Wolf (ftKind 0x2C) runs Fox's classes too (ftFoxStatusUniqProcessBlaster / Illusion / Fire; his own ReflectorImpl), read with his
// constants (brawl_article.c kArtFighters).
const BrawlUniq kBrawlUniqWolf = { .kind = 0x2C, .init = fox_init, .exec = fox_exec, .exit = fox_exit, .fixpos = fire_fixpos,
                                   .exec_stop = fox_exec_stop };
