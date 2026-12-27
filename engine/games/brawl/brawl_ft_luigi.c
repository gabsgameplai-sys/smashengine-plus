// brawl_ft_luigi.c — Luigi's specials (brawl_uniq.h): Fireball (0x112; Mario's article class, brawl_article.c), Green
// Missile (0x113 start, 0x117 hold, 0x118 flight, 0x119 end, 0x11A wall), Super Jump Punch (0x114: Mario's classes and
// kinetic types 63-65, brawl_status.c) and Luigi Cyclone (0x115). The classes are ft_luigi.rel's (module 99 in our dumps) and
// sora_melee.rel's ftLuigiStatusUniqProcess*; his own kinetic types 100-107 are ftLuigiKineticTransactor's (m99:bbd0), the
// energy updates m99:c850 / m99:c914. The constants are IC-Basic 4000+ (kLuigiParams, brawl_article.c). Read with
// tools/brawl_lift.py, checked against the Dolphin probe (tests/brawl/sp_luigi_*).
#include "brawl_uniq.h"

#include "brawl_article.h"
#include "brawl_fighter.h"
#include "brawl_fxevent.h"
#include "brawl_math.h"
#include "brawl_status.h"

enum {
    LUIGI_N = 0x112, LUIGI_S_START = 0x113, LUIGI_HI = 0x114, LUIGI_LW = 0x115, LUIGI_S_HOLD = 0x117, LUIGI_S_RAM = 0x118,
    LUIGI_S_END = 0x119, LUIGI_S_WALL = 0x11A,
};

static f32 icf(World *w, Entity *e, s32 ic) { return brawl_ic_basic_f(w, e, ic); }
static bool air(const Entity *e) { return e->situation == SM_AIR; }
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

// --- the kinetic types (ref: ftLuigiKineticTransactor::changeKinetic m99:bbd0: below 100 the common ones) ---------------

// The base types the own ones call first (ftKineticTransactor::changeKineticImpl): 6 the ground special's stop energy
// (mode 0), 10 the air special's (gravity from the vertical speed, stop mode 6), 13 the stop energy alone (mode 9).
static void base(World *w, Entity *e, int type, const f32 sum[2])
{
    if (type == 6) {
        brawl_ke_reset(w, e, BRAWL_KE_STOP, 0, sum[0], 0.0F);
    } else if (type == 10) {
        brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, sum[1]);
        brawl_ke_reset(w, e, BRAWL_KE_STOP, 6, sum[0], 0.0F);
    } else {
        brawl_ke_reset(w, e, BRAWL_KE_STOP, 9, sum[0], sum[1]);
    }
}

static bool luigi_kinetic(World *w, Entity *e, s32 type, const f32 sum[2], s32 prev)
{
    (void)prev;
    BrawlExt *x = brawl_ext(e);
    BrawlEnergy *st = &x->en[BRAWL_KE_STOP], *gr = &x->en[BRAWL_KE_GRAVITY], *ctl = &x->en[BRAWL_KE_CONTROL];
    switch (type) {
    case 100: case 101:   // the Green Missile's start (ground 100: base 6, air 101: base 13): the first time the speed's x is
                          // divided by IC 4013, the stop energy braking by IC 4014
        base(w, e, type == 100 ? 6 : 13, sum);
        if (!ra_bit(x, 16)) st->speed[0] = st->speed[0] / icf(w, e, 4013);
        st->brake[0] = icf(w, e, 4014), st->brake[1] = 0.0F;
        return true;
    case 102: {           // the flight (base 10): the stop energy at the lr's speed IC 4016 + charge x IC 4017 (a misfire,
                          // RA-Bit 18: IC 4025) with no brake, gravity from IC 4018 + charge x IC 4019 (IC 4026) falling
                          // by IC 4020 to IC 4021
        base(w, e, 10, sum);
        f32 vx, vy;
        if (ra_bit(x, 18)) {
            vx = icf(w, e, 4025), vy = icf(w, e, 4026);
        } else {
            vx = icf(w, e, 4016) + (f32)x->ra_int[0] * icf(w, e, 4017);
            vy = icf(w, e, 4018) + (f32)x->ra_int[0] * icf(w, e, 4019);
        }
        st->speed[0] = vx * (f32)e->posture.facing, st->speed[1] = 0.0F;
        st->brake[0] = st->brake[1] = 0.0F;
        gr->speed[1] = vy;
        gr->accel[1] = -icf(w, e, 4020);
        gr->stable[1] = icf(w, e, 4021);
        return true;
    }
    case 103:             // the end on the ground (base 6): the stop energy stopped unless RA-Bit 20 (and RA-Bit 19), braking
                          // by IC 4023
        base(w, e, 6, sum);
        if (!ra_bit(x, 20) && ra_bit(x, 19)) st->speed[0] = st->speed[1] = 0.0F;
        st->brake[0] = icf(w, e, 4023), st->brake[1] = 0.0F;
        return true;
    case 104:             // ... in the air (base 10): gravity IC 4024, and stopped (and no rise) the same way
        base(w, e, 10, sum);
        st->brake[0] = icf(w, e, 4023), st->brake[1] = 0.0F;
        gr->accel[1] = -icf(w, e, 4024);
        if (!ra_bit(x, 20) && ra_bit(x, 19)) {
            st->speed[0] = st->speed[1] = 0.0F;
            if (gr->speed[1] > 0.0F) gr->speed[1] = 0.0F;
        }
        return true;
    case 105: case 106: { // Luigi Cyclone on the ground (105: the control energy in mode 17) and in the air (106: mode 18, gravity
                          // from the vertical speed): the stick's acceleration IC 4031 / 4036, the brake IC 3004 / 3030, the
                          // top speed IC 4030 / 4035 (execStatus ramps it)
        bool g = type == 105;
        brawl_ke_reset(w, e, BRAWL_KE_CONTROL, g ? 17 : 18, sum[0], 0.0F);
        if (!g) ctl->speed[1] = sum[1];   // (the air one starts with the vertical speed too; its first update zeroes it)
        x->ctrl_mul = icf(w, e, g ? 4031 : 4036);
        ctl->stable[0] = ctl->stable[1] = -1.0F;
        ctl->brake[0] = icf(w, e, g ? 3004 : 3030), ctl->brake[1] = 0.0F;
        ctl->limit[0] = icf(w, e, g ? 4030 : 4035), ctl->limit[1] = 0.0F;
        if (!g) brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, sum[1]);
        return true;
    }
    case 107:             // (base 10, gravity from rest falling by IC 4037 to IC 4038)
        base(w, e, 10, sum);
        gr->speed[1] = 0.0F;
        gr->accel[1] = -icf(w, e, 4037);
        gr->stable[1] = icf(w, e, 4038);
        return true;
    default: return false;
    }
}

// ref: m99:c850 (the stop energy) / m99:c914 (gravity), before the common update: the flight, once RA-Bit 20 is up, brakes by
// IC 4023 and falls by IC 4024; the air cyclone's rise: RA-Float 5 (execStatus's, on a B press) added to the fall, at most IC 4034
static void luigi_energy(World *w, Entity *e, int id, int post)
{
    if (post) return;
    BrawlExt *x = brawl_ext(e);
    BrawlEnergy *en = &x->en[id];
    if (id == BRAWL_KE_STOP && x->kinetic == 102 && ra_bit(x, 20)) {
        en->brake[0] = icf(w, e, 4023), en->brake[1] = 0.0F;
    } else if (id == BRAWL_KE_GRAVITY) {
        if (x->kinetic == 102 && ra_bit(x, 20)) {
            en->accel[1] = -icf(w, e, 4024);
        } else if (x->kinetic == 106 && x->ra_float[5] > 0.0F) {
            f32 v = en->speed[1] + x->ra_float[5];
            en->speed[1] = v > icf(w, e, 4034) ? icf(w, e, 4034) : v;
        }
    }
}

// --- the statuses ------------------------------------------------------------------------------------------------------

// ref: ftLuigiStatusUniqProcessSpecialLw::execStatus (0x810E2170): RA-Bit 17 (the spin's end) ramps the control energy's top
// speed down by IC 4032 a frame from IC 4030 (ground, kinetic 105) or IC 4035; with RA-Bit 18 on (the move's window) and the
// rise unused (LA-Bit 61) a press of B (the special button's trigger) is the rise, RA-Float 5 = IC 4033; on the ground it
// takes off first (kinetic 106, air, ground correct 5)
static void cyclone_exec(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    BrawlEnergy *ctl = &x->en[BRAWL_KE_CONTROL];
    if (ra_bit(x, 17)) {
        f32 t = x->ra_float[4];
        x->ra_float[4] = t + icf(w, e, 4032);
        f32 top = x->kinetic == 105 ? icf(w, e, 4030) : icf(w, e, 4035);
        ctl->limit[0] = top > t + icf(w, e, 4032) ? top - (t + icf(w, e, 4032)) : 0.0F;
        ctl->limit[1] = 0.0F;
    }
    f32 rise = 0.0F;
    bool la61 = (x->la_bit[61 / 32] >> (61 % 32)) & 1;
    if (!la61 && ra_bit(x, 18) && (x->pad.trigger & brawl_button_mask(1))) {
        rise = icf(w, e, 4033);
        if (!air(e)) {
            brawl_change_kinetic(w, e, 106);
            brawl_set_situation(w, e, SM_AIR);
            x->correct = 5;
        }
    }
    x->ra_float[5] = rise;
}

// ref: ftLuigiStatusUniqProcessSpecialSRam::execFixPos (0x810E2524): touching a wall ends the flight (SpecialSEnd; the
// SpecialSWall's attach to the wall, when fast enough and by a randf draw, isn't simulated: divergence
// brawl.luigi.wall-attach); else the first frame his hitbox is out the power is (int)(IC 4011 + charge x IC 4012), once
// (RA-Bit 21), unless it is a misfire (RA-Bit 18)
static bool ram_fixpos(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (e->coll.mask_curr & (SM_COLL_LWALL | SM_COLL_RWALL)) {
        x->pending_status = LUIGI_S_END;
        return true;
    }
    if (!ra_bit(x, 18) && !ra_bit(x, 21) && e->hit.hb[0].state != SM_HB_OFF) {
        e->hit.hb[0].damage = (f32)(s32)(icf(w, e, 4011) + (f32)x->ra_int[0] * icf(w, e, 4012));
        ra_set(x, 21, true);
    }
    return true;
}

// A side special turns to the stick as it starts (the probe: Luigi's SpecialSStart is facing the stick on its first frame;
// Posture.setStickLR(0) as Pikachu's Quick Attack; claim brawl.special.stick-turn)
static bool luigi_init(World *w, Entity *e, s32 status)
{
    if (status == LUIGI_S_RAM) {
        // a misfire (RA-Bit 18: an overcharge, or B released early) explodes with a camera quake: the probe's cmReqQuake on the flight's first tick, with
        // BombB (script); the frames are not read (a guess, divergence brawl.fx.missile-quake)
        if (ra_bit(brawl_ext(e), 18)) brawl_gfx_quake(w, e, 5);
        return false;
    }
    if (status != LUIGI_S_START) return false;
    f32 sx = brawl_ext(e)->pad.stick[0];
    if (sm_absf(sx) > 0.001F) e->posture.facing = sx > 0.0F ? 1 : -1;
    return true;
}

static bool luigi_exec(World *w, Entity *e, s32 status)
{
    if (status == LUIGI_HI) brawl_mario_hi_land(w, e);
    else if (status == LUIGI_LW) cyclone_exec(w, e);
    return true;
}

static bool luigi_fixpos(World *w, Entity *e, s32 status)
{
    return status == LUIGI_S_RAM && ram_fixpos(w, e);
}

// ref: ftLuigi::notifyEventChangeSituation (m99 0x810DD6F0): Fighter's, then LA-Bit 61 off on any situation but the air
static void luigi_situation(World *w, Entity *e, Situation s)
{
    (void)w;
    if (s != SM_AIR) la_set(brawl_ext(e), 61, false);
}

const BrawlUniq kBrawlUniqLuigi = { .kind = 0x08, .init = luigi_init, .exec = luigi_exec, .fixpos = luigi_fixpos, .kinetic = luigi_kinetic,
                                    .energy = luigi_energy, .situation = luigi_situation };
