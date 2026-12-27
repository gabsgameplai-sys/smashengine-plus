// brawl_ft_zelda.c — Zelda's specials (brawl_uniq.h): Nayru's Love (0x112), Din's Fire (0x113 start, 0x117 hold, 0x118 release), Farore's Wind
// (0x114 start, 0x119 the teleport, 0x11A the arrival) and Transform (0x115, then Sheik's body: brawl_players.c; the arrival 0x11B). The classes are
// ft_zelda.rel's (module 104 in our dumps, ftZeldaStatusUniqProcess*; the kinetic overrides ftZeldaKineticTransactor::changeKinetic, 0x80A439F4);
// Din's Fire is the weapon pair wnZeldaDein / wnZeldaDeinS (brawl_art_zelda.c). Read with tools/brawl_lift.py (docs/porting/brawl.md step 4),
// checked against the Dolphin probe (tests/brawl/sp_zelda_*). Constants: brawl_article.c kZeldaParams (claim brawl.zelda.params). The Final Smash
// (Light Arrow, 0x116) is not ported.
#include "brawl_uniq.h"

#include "brawl_article.h"
#include "brawl_article_int.h"
#include "brawl_fighter.h"
#include "brawl_math.h"
#include "brawl_status.h"

enum { ZELDA_N = 0x112, ZELDA_S = 0x113, ZELDA_HI_START = 0x114, ZELDA_LW = 0x115, ZELDA_HI = 0x119, ZELDA_HI_END = 0x11A, ZELDA_LW_IN = 0x11B };

static f32 icf(World *w, Entity *e, s32 ic) { return brawl_ic_basic_f(w, e, ic); }
static bool air(const Entity *e) { return e->situation == SM_AIR; }
static bool ra_bit(const BrawlExt *x, int n) { return (x->ra_bit[n / 32] >> (n % 32)) & 1; }
static void ra_off(BrawlExt *x, int n) { x->ra_bit[n / 32] &= ~(1u << (n % 32)); }
static void enable(BrawlExt *x, int id) { x->en_on |= 1u << id; }
static void disable(BrawlExt *x, int id) { x->en_on &= ~(1u << id); }
static f32 atan2r(f32 y, f32 x) { return BRAWL_FIDX_TO_RAD(brawl_atan2_fidx(y, x)); }

// soKineticModuleImpl::getSumSpeed (the enabled energies) and clearSpeedAll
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

// Vec2f::angle: the angle between two vectors, 0..pi
static f32 vangle(f32 ax, f32 ay, f32 bx, f32 by) { return atan2r(sm_absf(ax * by - ay * bx), ax * bx + ay * by); }

// --- kinetic types ------------------------------------------------------------------------------------------------

// ref: ftZeldaKineticTransactor::changeKinetic (0x80A439F4): types 100 and up are hers. All but 103 reset gravity from rest at the summed y and the stop
// energy (mode 7) at the summed x, then set gravity's acceleration (100 the air Nayru's Love -IC 4002, 101 Din's Fire in the air -IC 4005, 102 Farore's
// Wind's start -IC 4009 with the terminal speed and limit IC 4010, 104 Transform -IC 4021 with IC 4022); 103 (the teleport) holds the summed speed in
// the stop energy (mode 22, no acceleration, stable and limit the speed itself)
static bool zelda_kinetic(World *w, Entity *e, s32 type, const f32 sum[2], s32 prev)
{
    (void)prev;
    BrawlExt *x = brawl_ext(e);
    if (type < 100 || type > 104) return false;
    if (type == 103) {
        BrawlEnergy *st = &x->en[BRAWL_KE_STOP];
        brawl_ke_reset(w, e, BRAWL_KE_STOP, 22, sum[0], sum[1]);
        st->accel[0] = st->accel[1] = 0.0F;
        st->stable[0] = sum[0];
        st->stable[1] = sum[1];
        st->limit[0] = sum[0];
        st->limit[1] = sum[1];
        return true;
    }
    brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, sum[1]);
    brawl_ke_reset(w, e, BRAWL_KE_STOP, 7, sum[0], 0.0F);
    BrawlEnergy *g = &x->en[BRAWL_KE_GRAVITY];
    switch (type) {
    case 100: g->accel[1] = -icf(w, e, 4002); break;
    case 101: g->accel[1] = -icf(w, e, 4005); break;
    case 102:
        g->accel[1] = -icf(w, e, 4009);
        g->stable[1] = icf(w, e, 4010);
        g->limit[1] = icf(w, e, 4010);
        break;
    default:   // 104
        g->accel[1] = -icf(w, e, 4021);
        g->stable[1] = icf(w, e, 4022);
        g->limit[1] = icf(w, e, 4022);
        break;
    }
    return true;
}

// --- the statuses ---------------------------------------------------------------------------------------------------

// ref: ftZeldaStatusUniqProcessSpecialHi2::initStatus (0x8107D8D8): the teleport's heading. The stick's length (at most 1) under IC 4012 (or the stick
// pointing out of the floor she stands on, or a platform): she leaves the ground; a short stick goes straight up at the full length, a long one along
// the stick (mirrored by her facing, which the stick's side sets); the speed is IC 4014 + IC 4013 x that length. On the ground with the stick into the
// floor she slides along it. The stop energy takes the speed alone. (Hit.setWhole 2, intangible, is the action script's Body Collision 2.)
static void hi2_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    f32 sx = x->pad.stick[0], sy = x->pad.stick[1];
    f32 m2 = sx * sx + sy * sy;
    f32 len = m2 <= 1.17549435e-38F ? 0.0F : sm_sqrtf(m2);
    if (len > 1.0F) len = 1.0F;
    f32 dead = icf(w, e, 4012);
    bool lift = true;
    if (!(len < dead) && !air(e)) {
        Vec2 n = e->coll.floor_normal;
        lift = vangle(n.x, n.y, sx, sy) < 1.5707964F || (e->coll.floor_flags & SM_SURF_PASS);
    }
    if (sx > 1.1920929e-07F) e->posture.facing = 1;
    else if (sx < -1.1920929e-07F) e->posture.facing = -1;
    f32 l = (f32)e->posture.facing;
    f32 vx, vy = 0.0F, ang = atan2r(sy, sx * l), s, c;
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
        f32 spd = icf(w, e, 4014) + icf(w, e, 4013) * len;
        vy = spd * s;
        vx = spd * c * l;
    } else {
        brawl_sincos_fidx(BRAWL_RAD_TO_FIDX(ang), &s, &c);
        vx = (icf(w, e, 4014) + icf(w, e, 4013) * len) * c * l;
    }
    clear_speed_all(x);
    x->en[BRAWL_KE_STOP].speed[0] = vx;
    x->en[BRAWL_KE_STOP].speed[1] = vy;
    enable(x, BRAWL_KE_STOP);
}

static bool zelda_init(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    f32 s[2];
    switch (status) {
    case ZELDA_N:   // ref: ftZeldaStatusUniqProcessSpecialN::initStatus (0x80A43E80): in the air the stop energy keeps the summed x / IC 4001
        if (air(e)) {
            sum_speed(x, s);
            clear_speed_all(x);
            x->en[BRAWL_KE_STOP].speed[0] = s[0] / icf(w, e, 4001);
            x->en[BRAWL_KE_STOP].speed[1] = 0.0F;
            enable(x, BRAWL_KE_STOP);
        }
        return true;
    case ZELDA_S:   // ref: ftZeldaStatusUniqProcessSpecialS::initStatus (0x8107D560): in the air gravity's speed is cleared
        if (air(e)) x->en[BRAWL_KE_GRAVITY].speed[0] = x->en[BRAWL_KE_GRAVITY].speed[1] = 0.0F;
        return true;
    case ZELDA_HI_START:   // ref: ftZeldaStatusUniqProcessSpecialHi::initStatus (0x8107D6AC)
        sum_speed(x, s);
        if (!air(e)) {
            clear_speed_all(x);
        } else {
            clear_speed_all(x);
            x->en[BRAWL_KE_GRAVITY].speed[1] = s[1] / icf(w, e, 4008);
            enable(x, BRAWL_KE_GRAVITY);
            x->en[BRAWL_KE_STOP].speed[0] = s[0] / icf(w, e, 4007);
            x->en[BRAWL_KE_STOP].speed[1] = 0.0F;
            enable(x, BRAWL_KE_STOP);
        }
        return true;
    case ZELDA_LW:   // ref: ftZeldaStatusUniqProcessSpecialLw::initStatus (0x8107E474), the out-animation only
        sum_speed(x, s);
        clear_speed_all(x);
        x->en[BRAWL_KE_STOP].speed[0] = s[0] / icf(w, e, 4019);
        x->en[BRAWL_KE_STOP].speed[1] = 0.0F;
        enable(x, BRAWL_KE_STOP);
        if (air(e)) {
            x->en[BRAWL_KE_GRAVITY].speed[1] = s[1] / icf(w, e, 4020);
            enable(x, BRAWL_KE_GRAVITY);
        }
        return true;
    case ZELDA_HI:
        hi2_init(w, e);
        return true;
    case ZELDA_HI_END: {   // ref: ftZeldaStatusUniqProcessSpecialHi3::initStatus (0x8107E008): the speed is kept at IC 4016 of its length
        sum_speed(x, s);
        clear_speed_all(x);
        brawl_change_kinetic(w, e, air(e) ? 10 : 6);   // (the game asks 11 in the air: the engine has no such type; 10 is the stop energy with gravity, which is switched off below)
        f32 k = icf(w, e, 4016);
        BrawlEnergy *st = &x->en[BRAWL_KE_STOP];
        st->speed[0] = s[0] * k;
        st->speed[1] = air(e) ? s[1] * k : 0.0F;
        enable(x, BRAWL_KE_STOP);
        if (air(e)) disable(x, BRAWL_KE_GRAVITY);
        x->hidden = 0;   // ref: Visibility.setWhole(1) at the end of Hi3's initStatus: the body shows on the arrival's first tick (the script only turns it on in its exit)
        return true;
    }
    default: return false;
    }
}

// ref: ftZeldaStatusUniqProcessSpecialN::execStatus (0x80A43F98): the reflector goes up on the script's RA-Bit 17 and down on 18
static bool zelda_exec(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    if (status == ZELDA_LW || status == ZELDA_LW_IN) {
        // Transform: at the end of the out-animation the player's other body (Sheik) takes over and plays its own in-animation; its end is
        // Wait or Fall (brawl_players.c; divergence brawl.forms.swap). Without another body (a match of Zelda alone) the move just ends
        if (status == ZELDA_LW && brawl_form_exec(w, e)) return true;
        if (status == ZELDA_LW_IN && brawl_form_in_exec(w, e)) return true;
        if (x->motion_ended && x->pending_status < 0) x->pending_status = air(e) ? BST_FALL : BST_WAIT;
        return true;
    }
    if (status != ZELDA_N) return false;
    if (ra_bit(x, 17)) {
        x->rfl_on = 1;
        ra_off(x, 17);
    }
    if (ra_bit(x, 18)) {
        x->rfl_on = 0;
        ra_off(x, 18);
    }
    return true;
}

static bool zelda_no_env(s32 type) { return type >= 100 && type <= 104; }

// ref: ftZeldaStatusUniqProcessSpecialHi2::execFixPosCounter (0x8107DCF4): in the air a surface touched (the ceiling over a wall over the floor) that the
// summed speed meets at more than 90 + IC 24005 degrees (head on) ends the teleport (RA-Bit 18); SpecialHi3::execFixPosCounter (0x8107E1F8): in the air,
// with the script's RA-Bit 17 the fall is picked up (gravity at the main energies' y, the stop energy's x within IC 3029 x IC 4015), else the stop
// energy's y falls off by a tenth a frame
static bool zelda_fixpos_pre(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    if (status == ZELDA_HI) {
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
            if (vangle(s[0], s[1], n.x, n.y) > 0.017453292F * (90.0F + (f32)brawl_ic_basic_i(w, e, 24005))) x->ra_bit[0] |= 1u << 18;
        }
        return true;
    }
    return false;
}

// ref: ftZeldaStatusUniqProcessSpecialHi2::execFixPos (0x8107DEB4): the head-on touch goes on to the arrival
static bool zelda_fixpos(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    if (status == ZELDA_HI_END) {   // (the probe sees the script's RA-Bit 17 in the frame it is raised: run after the scripts)
        if (!air(e)) return true;
        BrawlEnergy *st = &x->en[BRAWL_KE_STOP];
        if (ra_bit(x, 17)) {
            f32 s[2] = { 0.0F, 0.0F };
            for (int i = BRAWL_KE_MOTION; i <= BRAWL_KE_STOP; i++)
                if ((x->en_on >> i) & 1) s[0] += x->en[i].speed[0], s[1] += x->en[i].speed[1];
            x->en[BRAWL_KE_GRAVITY].speed[1] = s[1];
            enable(x, BRAWL_KE_GRAVITY);
            f32 lim = icf(w, e, 3029) * icf(w, e, 4015);
            st->speed[0] = s[0] < -lim ? -lim : s[0] > lim ? lim : s[0];
            st->speed[1] = 0.0F;
        } else {
            st->speed[1] = st->speed[1] - st->speed[1] / 10.0F;
        }
        return true;
    }
    if (status != ZELDA_HI) return false;
    if (ra_bit(x, 18)) {
        ra_off(x, 18);
        x->pending_status = ZELDA_HI_END;
    }
    return true;
}

// ref: ftZeldaStatusUniqProcessSpecialHi2::exitStatus (0x8107DF48): out of the teleport into anything but the arrival the body is shown again
static bool zelda_exit(World *w, Entity *e, s32 status, s32 next)
{
    (void)w;
    if (status != ZELDA_HI || next == ZELDA_HI_END) return false;
    brawl_ext(e)->hidden = 0;
    return true;
}

const BrawlUniq kBrawlUniqZelda = { .kind = 0x0D, .init = zelda_init, .exit = zelda_exit, .exec = zelda_exec, .fixpos = zelda_fixpos, .fixpos_pre = zelda_fixpos_pre, .kinetic = zelda_kinetic, .kinetic_no_env = zelda_no_env };
