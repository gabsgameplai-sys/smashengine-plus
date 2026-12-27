// brawl_ft_lucario.c — Lucario's own code (brawl_uniq.h): the Aura, Aura Sphere (0x112 start, 0x117 hold, 0x118 max, 0x119 shoot), Force Palm
// (0x113, its throw 0x11A), ExtremeSpeed (0x114 start, 0x11B rush, 0x11C end, 0x11D bound) and Double Team (0x115, its split 0x11E and appear 0x11F).
// The classes are ft_lucario.rel's (module 118 in our dumps; ftLucarioStatusUniqProcess*, ftLucarioTransactor, ftLucario::processUpdate 0x81092B74);
// the Aura Sphere is the weapon wnLucarioAuraBall (brawl_art_lucario.c). Read with tools/brawl_lift.py (docs/porting/brawl.md step 4), checked against
// the Dolphin probe (tests/brawl/sp_lucario_*, hits_lucario_*). Constants: brawl_article.c kLucarioParams. The Final Smash (0x116, 0x121..0x124) is not ported.
#include "brawl_uniq.h"

#include "brawl_article.h"
#include "brawl_article_int.h"
#include "brawl_damage.h"
#include "brawl_fxevent.h"
#include "brawl_fighter.h"
#include "brawl_math.h"
#include "brawl_status.h"

// The Aura: the multiplier of the power of the fighter's aura attacks (hitbox element 21) by its damage. ref: ftLucario::processUpdate (0x81092B74,
// m118:9068) keeps it in LA-Float 19 (the old value in 20) each frame; m118:95f0 (0x810930FC) computes it from the common data's table 33 at +0x84
// (a, b, d0, d1, d2, scale, hi, lo) = (0.7, 1.4, 20, 75, 170, 1.0, 1.8, 0.6): below d1 it rises from a at d0 to 1 at d1 (clamped), above it from 1 to b at
// d2; the result is scaled, divided by (1 + 0.5 x clamp(IC 3506)) and clamped to [lo, hi] (IC 3506 is 0 here). Claim brawl.lucario.aura.
static f32 clampf(f32 v, f32 lo, f32 hi) { return v < lo ? lo : v > hi ? hi : v; }

f32 brawl_lucario_aura(f32 percent)
{
    const f32 a = 0.7F, b = 1.4F, d0 = 20.0F, d1 = 75.0F, d2 = 170.0F, scale = 1.0F, hi = 1.8F, lo = 0.6F;
    f32 f;
    if (percent <= d1) f = a + (1.0F - a) * clampf((percent - d0) / (d1 - d0), 0.0F, 1.0F);
    else f = 1.0F + (b - 1.0F) * clampf((percent - d1) / (d2 - d1), 0.0F, 1.0F);
    return clampf(scale * (f / 1.0F), lo, hi);
}

// ref: ftLucario::processUpdate (every frame)
static void lucario_update(World *w, Entity *e)
{
    (void)w;
    BrawlExt *x = brawl_ext(e);
    x->la_float[20] = x->la_float[19];
    x->la_float[19] = brawl_lucario_aura(e->fighter.percent);
}

// --- Aura Sphere ------------------------------------------------------------------------------------------------------------------------------

enum { LU_N = 0x112, LU_N_HOLD = 0x117, LU_N_MAX = 0x118, LU_N_SHOOT = 0x119 };
enum { LU_HI = 0x114, LU_HI_RUSH = 0x11B, LU_HI_END = 0x11C, LU_HI_BOUND = 0x11D };
enum { LU_LW = 0x115, LU_LW_SPLIT = 0x11E, LU_LW_APPEAR = 0x11F };
static void rush_exit(World *w, Entity *e);

static f32 icf(World *w, Entity *e, s32 ic) { return brawl_ic_basic_f(w, e, ic); }

// ref: soModuleAccesser::set_recoil (0x80AA6268): the shot pushes him back by the level: the stop energy reset in mode 0 on the ground (IC 4000 a level) or mode 6 in
// the air (IC 4001 a level, the brake IC 4002)
void brawl_lucario_recoil(World *w, Entity *e, s32 level)
{
    bool ground = e->situation == SM_GROUND;
    f32 e1 = -(f32)e->posture.facing * ((ground ? icf(w, e, 4000) : icf(w, e, 4001)) * (f32)level);
    brawl_ke_reset(w, e, BRAWL_KE_STOP, ground ? 0 : 6, e1, 0.0F);
    if (!ground) {
        BrawlEnergy *st = &brawl_ext(e)->en[BRAWL_KE_STOP];
        st->brake[0] = icf(w, e, 4002);
        st->brake[1] = 0.0F;
    }
}

// ftLucarioTransactor::saveAuraBallStatus (0x80AA5E4C): LA-Bit 61, LA-Basic 64 (the charge frames), 65 (the level)
static void save_ball(BrawlExt *x, bool on, s32 frames, s32 level)
{
    if (on) x->la_bit[1] |= 1u << (61 - 32);
    else x->la_bit[1] &= ~(1u << (61 - 32));
    x->la_int[64] = frames;
    x->la_int[65] = level;
}

// ref: ftLucarioStatusUniqProcessSpecialN::exitStatus (0x80AA6408): the ball goes unless the move goes on (start to hold or shoot, hold to max or shoot, max
// to shoot); a charge left by the shield, the escapes or a catch (statuses 0x1A, 0x1E, 0x1F, 0x20, 0x21, 0x34 after the hold or the full charge) is put
// away: its frames are kept (LA-Bit 61, LA-Basic 64 / 65) for the next ball
static bool lucario_exit(World *w, Entity *e, s32 status, s32 next)
{
    BrawlExt *x = brawl_ext(e);
    if (status == LU_HI_RUSH || status == LU_HI_BOUND) {
        (void)next;
        rush_exit(w, e);
        return true;
    }
    if (status == 0x11C) {
        x->la_float[0] = 0.0F;
        x->la_float[1] = 1.0F;
        x->la_bit[0] |= 1u << 3;
        return true;
    }
    if (status < LU_N || (status != LU_N && status != LU_N_HOLD && status != LU_N_MAX && status != LU_N_SHOOT)) return false;
    bool goes_on = (status == LU_N && (next == LU_N_HOLD || next == LU_N_SHOOT)) || (status == LU_N_HOLD && (next == LU_N_MAX || next == LU_N_SHOOT)) ||
                   (status == LU_N_MAX && next == LU_N_SHOOT);
    Entity *ball = brawl_lucario_ball(w, e);   // (a shot ball is no longer in the article manager: Article.isExist is false)
    if (status == LU_N_SHOOT) {
        if (ball) goto remove;
        save_ball(x, false, 0, 0);
        return true;
    }
    if (goes_on) return true;
remove:
    save_ball(x, false, 0, 0);
    if (status == LU_N_HOLD || status == LU_N_MAX) {
        static const s32 kPutAway[6] = { 0x1A, 0x1E, 0x1F, 0x20, 0x21, 0x34 };
        bool keep = false;
        for (int i = 0; i < 6; i++) keep |= next == kPutAway[i];
        if (keep && ball) save_ball(x, true, brawl_cart(ball)->la_int[5], brawl_cart(ball)->la_int[6]);
    }
    if (ball) brawl_art_remove(w, ball);
    return true;
}

// --- Force Palm ----------------------------------------------------------------------------------------------------------------------------

enum { LU_S = 0x113, LU_S_THROW = 0x11A };

// ref: Fighter::notifyEventLink case 8 (the catch accepted): a catch box of SpecialS that caught a fighter into its action 61 (Capture_Pulled; the box's
// argument) takes him to SpecialSThrow (0x11A), whose script throws the held fighter (the Throw Applier) at frame 28
static s32 lucario_catch_status(World *w, Entity *g, s32 action)
{
    (void)w;
    return brawl_ext(g)->status == LU_S && action == 61 ? LU_S_THROW : -1;
}

// --- ExtremeSpeed -----------------------------------------------------------------------------------------------------------------------------

static s32 ici(World *w, Entity *e, s32 ic) { return brawl_ic_basic_i(w, e, ic); }
static bool air(const Entity *e) { return e->situation == SM_AIR; }
static void enable(BrawlExt *x, int id) { x->en_on |= 1u << id; }
static void disable(BrawlExt *x, int id) { x->en_on &= ~(1u << id); }
static f32 atan2r(f32 y, f32 x) { return BRAWL_FIDX_TO_RAD(brawl_atan2_fidx(y, x)); }
static bool ra_bit(const BrawlExt *x, int n);

// soKineticUtility::clearUnableEnergy: the energy's speed and acceleration cleared, the energy off
static void clear_unable(BrawlExt *x, int id)
{
    BrawlEnergy *en = &x->en[id];
    en->speed[0] = en->speed[1] = en->accel[0] = en->accel[1] = 0.0F;
    x->en_on &= ~(1u << id);
}

// soKineticModuleImpl::getSumSpeed with Attribute_Main (the enabled energies from the motion to the stop energy: the damage push, the wind, the ground
// movement and the jostle are not in it)
static void sum_speed(const BrawlExt *x, f32 out[2])
{
    out[0] = out[1] = 0.0F;
    for (int i = BRAWL_KE_MOTION; i <= BRAWL_KE_STOP; i++)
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

// Vec2f::angle: the angle between two vectors, 0..pi
static f32 vangle(f32 ax, f32 ay, f32 bx, f32 by) { return atan2r(sm_absf(ax * by - ay * bx), ax * bx + ay * by); }

// m118:100cc: the vector of an angle and a length
static void vec_of(f32 ang, f32 len, f32 out[2])
{
    f32 s, c;
    brawl_sincos_fidx(BRAWL_RAD_TO_FIDX(ang), &s, &c);
    out[0] = c * len;
    out[1] = s * len;
}

// ref: m118:fcd0 (0x810997DC): the rush turns the model by its heading (nodes 302 and 303 rotated by pi/2 less the heading, wrapped) and the fighter faces
// right, whatever way it flies (Posture.setLr(1) unless he is turning). The model's pose is presentation: only the pitch (node 302) is set here,
// claim brawl.lucario.rush-pose
static void rush_pose(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    f32 t1 = x->ra_float[5], f;
    if (sm_absf(sm_absf(t1) - 1.5707964F) > 1.1920929e-07F) {
        if (sm_absf(t1) < 1.5707964F) f = 1.5707964F - t1;
        else if (t1 > 0.0F) f = 1.5707964F - t1;
        else f = -t1 - 4.712389F;
    } else {
        f = t1 > 0.0F ? 0.0F : 3.1415927F;
    }
    brawl_xangle_set(e, 57.29578F * f);
    const f32 rot[3] = { 0.0F, 57.29578F * f, 0.0F }, one[3] = { 1.0F, 1.0F, 1.0F };
    s16 yrot = brawl_node(brawl_char(w, e), 303);
    if (yrot >= 0) brawl_node_override_ex(e, 0, yrot, BRAWL_NOV_RY, rot, one);
    e->posture.facing = 1;
}

// ref: ftLucarioStatusUniqProcessSpecialHi::initStatus (0x81097608): the stop energy keeps the summed speed's x / IC 4024 (reset mode 6), gravity's speed 0,
// the control and motion energies off; RA-Float 4 the facing
static void hi_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    f32 s[2];
    sum_speed(x, s);
    brawl_ke_reset(w, e, BRAWL_KE_STOP, 6, s[0] / icf(w, e, 4024), 0.0F);
    x->en[BRAWL_KE_GRAVITY].speed[1] = 0.0F;
    enable(x, BRAWL_KE_GRAVITY);
    clear_unable(x, BRAWL_KE_CONTROL);
    clear_unable(x, BRAWL_KE_MOTION);
    x->ra_float[4] = (f32)e->posture.facing;
    x->la_bit[1] &= ~(1u << (63 - 32));
}

// ref: ...SpecialHi::execStatus (0x810977C4): in the air gravity pulls (IC 4026) once the script's RA-Bit 17 is up, and the stop energy brakes by IC 4025
static void hi_exec(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (!air(e)) return;
    x->en[BRAWL_KE_GRAVITY].accel[1] = ra_bit(x, 17) ? -icf(w, e, 4026) : 0.0F;
    x->en[BRAWL_KE_STOP].brake[0] = icf(w, e, 4025);
    x->en[BRAWL_KE_STOP].brake[1] = 0.0F;
}

// ref: ...SpecialHiRush::initStatus (0x81097944): the heading from the stick (IC 4028 its least length; straight up without), the rush along it at IC 4029 in the
// stop energy; on the ground a stick that points into or along the floor (90 degrees or more from its normal) slides along the floor in his facing, else he
// leaves it; gravity off; kinetic type 13 (flight along the stop energy)
static void rush_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    f32 sx = x->pad.stick[0], sy = x->pad.stick[1];
    x->ra_bit[0] &= ~(1u << 20);
    x->ra_int[1] = -1;
    // (Posture.setStickLR: a stick past IC 4027 sideways turns him to it)
    if (sm_absf(sx) > icf(w, e, 4027)) e->posture.facing = sx > 0.0F ? 1 : -1;
    f32 heading = 1.5707964F, v[2] = { 0.0F, 0.0F };
    bool along = false;
    if (!air(e)) {
        Vec2 n = e->coll.floor_normal;
        bool up = true;
        if (sm_absf(sx) + sm_absf(sy) >= icf(w, e, 4028) && vangle(n.x, n.y, sx, sy) >= 1.5707964F) up = false;
        if (!up) {
            f32 ang = atan2r(n.y, n.x) + 1.5707964F * (e->posture.facing > 0 ? -1.0F : 1.0F);
            if (ang >= 3.1415927F) ang -= 6.2831855F;
            else if (ang <= -3.1415927F) ang += 6.2831855F;
            if (sm_absf(ang) <= 0.05F) ang = 0.0F;
            else if (sm_absf(3.1415927F - sm_absf(ang)) <= 0.05F) ang = 3.1415927F;
            heading = ang;
            vec_of(ang, icf(w, e, 4029), v);
            along = true;
        } else {
            brawl_set_situation(w, e, SM_AIR);
            x->correct = 5;
        }
    }
    x->en_on &= ~((1u << BRAWL_KE_GRAVITY) | (1u << BRAWL_KE_MOTION) | (1u << BRAWL_KE_CONTROL));
    if (air(e)) {
        if (sm_absf(sx) + sm_absf(sy) >= icf(w, e, 4028)) heading = atan2r(sy, sx);
        vec_of(heading, icf(w, e, 4029), v);
        BrawlEnergy *g = &x->en[BRAWL_KE_GRAVITY];
        g->speed[1] = 0.0F;
        g->accel[1] = 0.0F;
        disable(x, BRAWL_KE_GRAVITY);
    }
    x->correct = !air(e) && along ? 1 : 5;
    brawl_change_kinetic(w, e, 13);
    BrawlEnergy *st = &x->en[BRAWL_KE_STOP];
    st->limit[0] = st->limit[1] = 10.0F;
    st->stable[0] = st->stable[1] = 10.0F;
    BrawlEnergy *g = &x->en[BRAWL_KE_GRAVITY];
    g->limit[1] = 10.0F;
    g->stable[1] = 10.0F;
    st->speed[0] = v[0];
    st->speed[1] = v[1];
    enable(x, BRAWL_KE_STOP);
    x->ra_float[6] = v[0];
    x->ra_float[7] = v[1];
    x->ra_float[5] = heading;
    rush_pose(w, e);
}

// the kinetic scale of m118:ff04: every main energy's speed x f1 (y x f2)
static void scale_speeds(BrawlExt *x, f32 f1, f32 f2)
{
    for (int i = BRAWL_KE_MOTION; i <= BRAWL_KE_STOP; i++) {
        if (i != BRAWL_KE_GRAVITY) x->en[i].speed[0] *= f1;
        x->en[i].speed[1] *= f2;
    }
}

// ref: ...SpecialHiRush::execStatus (0x81097FA4): after the script's frame IC 24002 the rush slows (once x IC 4032, then braking by IC 4033); the stick's
// part across the first heading turns it, IC 4030 degrees a frame at most
static void rush_exec(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    BrawlEnergy *st = &x->en[BRAWL_KE_STOP];
    if (x->ra_int[0] > ici(w, e, 24002)) {
        if (!ra_bit(x, 19)) {
            scale_speeds(x, icf(w, e, 4032), icf(w, e, 4032));
            x->ra_bit[0] |= 1u << 19;
        }
        st->brake[0] = st->brake[1] = icf(w, e, 4033);
    } else {
        st->brake[0] = st->brake[1] = 0.0F;
    }
    f32 sx = x->pad.stick[0], sy = x->pad.stick[1];
    if (vlen(sx, sy) > 1.1920929e-07F) {
        f32 perp[2];
        vec_of(1.5707964F + atan2r(x->ra_float[7], x->ra_float[6]), 1.0F, perp);
        f32 dot = perp[0] * sx + perp[1] * sy, thr = icf(w, e, 3117);
        if (sm_absf(dot) >= thr) {
            f32 k = (sm_absf(dot) - thr) / (1.0F - thr);
            k = k - 0.0F >= 0.0F ? k : 0.0F;
            k = k - 1.0F >= 0.0F ? 1.0F : k;
            if (dot < 0.0F) k *= -1.0F;
            f32 old = x->ra_float[5], add = 0.017453292F * icf(w, e, 4030) * k;
            x->ra_float[5] = old + add;
            f32 nv[2];
            vec_of(old + add, vlen(st->speed[0], st->speed[1]), nv);
            st->speed[0] = nv[0];
            st->speed[1] = nv[1];
        }
    }
    if (sm_absf(sx) >= icf(w, e, 3117)) x->ra_float[8] = sx > 0.0F ? 1.0F : -1.0F;
}

// ref: ...SpecialHiRush::execFixPos (0x81098440): the motion's end ends the rush (SpecialHiRushEnd, 284); the flight stays on the stop energy; a surface met
// head-on (the speed 90 + IC 4031 degrees or more from its normal) bounds him (SpecialHiBound, 285), one met at a glance bends the heading along it
static bool rush_fixpos(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    s32 next = -1;
    if (x->motion_ended) next = LU_HI_END;
    BrawlEnergy *st = &x->en[BRAWL_KE_STOP];
    x->correct = e->situation == SM_GROUND ? 1 : 5;
    brawl_change_kinetic(w, e, 13);
    st->limit[0] = st->limit[1] = 10.0F;
    st->stable[0] = st->stable[1] = 10.0F;
    x->en[BRAWL_KE_GRAVITY].limit[1] = 10.0F;
    x->en[BRAWL_KE_GRAVITY].stable[1] = 10.0F;
    if (!air(e) && vlen(st->speed[0], st->speed[1]) > 1.1920929e-07F) {
        Vec2 n = e->coll.floor_normal;
        if (n.x * st->speed[0] + n.y * st->speed[1] > 1.1920929e-07F) brawl_set_situation(w, e, SM_AIR);   // (moving away from the floor: airborne)
    }
    if (next < 0) {
        u32 m = e->coll.mask_curr;
        struct { u32 bit; Vec2 n; } c[4] = { { SM_COLL_FLOOR, e->coll.floor_normal }, { SM_COLL_RWALL, e->coll.rwall_normal },
                                             { SM_COLL_LWALL, e->coll.lwall_normal }, { SM_COLL_CEIL, e->coll.ceil_normal } };
        f32 s[2];
        sum_speed(x, s);
        for (int i = 0; i < 4 && next < 0; i++) {
            if (!(m & c[i].bit)) continue;
            if (vangle(c[i].n.x, c[i].n.y, s[0], s[1]) >= 0.017453292F * (90.0F + icf(w, e, 4031))) next = LU_HI_BOUND;
        }
    }
    if (next >= 0) {
        x->pending_status = next;
        if (next == LU_HI_BOUND) scale_speeds(x, 1.0F, 0.0F);
    }
    return true;
}

// ref: ...SpecialHiRush::exitStatus (0x810983AC): leaving it in the air the fall special that follows lands with IC 24003 frames of lag (LA-Float 0) and drifts
// at x1 (LA-Float 1), and can't landing-cancel (LA-Bit 3)
static void rush_exit(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (!air(e)) return;
    x->la_float[0] = (f32)ici(w, e, 24003);
    x->la_float[1] = 1.0F;
    x->la_bit[0] |= 1u << 3;
}

// m118:f1e4 (0x81098CF0): the end of the rush faces the way the stick last leaned (RA-Float 8), else as he started (RA-Float 4)
static void end_face(BrawlExt *x, Entity *e)
{
    f32 t1 = x->ra_float[8], f = sm_absf(t1) <= 1.1920929e-07F ? x->ra_float[4] : t1 > 0.0F ? 1.0F : -1.0F;
    e->posture.facing = f > 0.0F ? 1 : -1;
}

// ref: ...SpecialHiRushEnd::initStatus (0x81098964): the stop energy brakes by IC 4033 along x; ...SpecialHiBound::initStatus (0x81098AEC): kinetic type 6 on the
// ground, 13 in the air, the speeds x IC 4036 (y x 1), braking by IC 4033
static void end_init(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    end_face(x, e);
    if (status == LU_HI_BOUND) {
        brawl_change_kinetic(w, e, e->situation == SM_GROUND ? 6 : 13);
        scale_speeds(x, icf(w, e, 4036), 1.0F);
    }
    x->en[BRAWL_KE_STOP].brake[0] = icf(w, e, 4033);
    x->en[BRAWL_KE_STOP].brake[1] = 0.0F;
    enable(x, BRAWL_KE_STOP);
}

// --- Double Team ---------------------------------------------------------------------------------------------------------------------------

// ref: ...SpecialLw::initStatus (0x81099E60): the stop energy keeps the summed speed's x x IC 4037 (reset mode 6), gravity from rest at -IC 4038 with the fall
// limit IC 4039, the control and motion energies off
static void lw_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    f32 s[2];
    sum_speed(x, s);
    brawl_ke_reset(w, e, BRAWL_KE_STOP, 6, s[0] * icf(w, e, 4037), 0.0F);
    BrawlEnergy *g = &x->en[BRAWL_KE_GRAVITY];
    g->speed[1] = 0.0F;
    g->accel[1] = -icf(w, e, 4038);
    g->limit[1] = icf(w, e, 4039);
    enable(x, BRAWL_KE_GRAVITY);
    clear_unable(x, BRAWL_KE_CONTROL);
    clear_unable(x, BRAWL_KE_MOTION);
}

// ref: ...SpecialLwAppear::initStatus (0x8109A040): he reappears IC 4040 + (the stick's x share) x (IC 4041 - IC 4040) in front of where he stood, turned round (a
// stick sideways puts him on the side away from it), and slides back over IC 24005 frames (the stop energy). The ray that shortens it at a wall is not read
// (claim brawl.lucario.appear; divergence brawl.lucario.appear-wall)
static void appear_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    f32 sx = x->pad.stick[0], thr = icf(w, e, 3117), f29, f31;
    if (sm_absf(sx) >= thr) {
        f32 k = (sm_absf(sx) - thr) / (1.0F - thr);
        k = k - 0.0F >= 0.0F ? k : 0.0F;
        k = k - 1.0F >= 0.0F ? 1.0F : k;
        f29 = sx > 0.0F ? -1.0F : 1.0F;
        f31 = k;
    } else {
        f29 = -1.0F * (f32)e->posture.facing;
        f31 = 0.0F;
    }
    x->ra_float[4] = f29;
    e->posture.facing = f29 > 0.0F ? 1 : -1;
    x->ra_float[5] = icf(w, e, 4040) + f31 * (icf(w, e, 4041) - icf(w, e, 4040));
    e->posture.pos.x = e->posture.pos.x + x->ra_float[5] * -x->ra_float[4];
    f32 sp = 0.0F;
    if (ici(w, e, 24005) != 0) sp = x->ra_float[4] * (x->ra_float[5] / (f32)ici(w, e, 24005));
    BrawlEnergy *st = &x->en[BRAWL_KE_STOP];
    st->limit[0] = sp;
    st->limit[1] = 0.0F;
    st->speed[0] = sp;
    st->brake[0] = st->brake[1] = 0.0F;
    clear_unable(x, BRAWL_KE_CONTROL);
    clear_unable(x, BRAWL_KE_MOTION);
}

// ref: Fighter::notifyEventCollisionShield for the counter part (collision kind 2) in SpecialLw: the contact raises RA-Bit 16, which the action's term
// (Change Action 286 when RA-Bit 16) takes to SpecialLwSplit on the next update
static void lucario_countered(World *w, Entity *e, Entity *atk, f32 damage)
{
    (void)w;
    (void)atk;
    (void)damage;
    BrawlExt *x = brawl_ext(e);
    if (x->status != LU_LW) return;
    x->ra_bit[0] |= 1u << 16;
}

// ref: ftLucarioTransactor::setAuraBallMaxEffect (0x80AA5FA8): the full charge asks for ef_lucario 8 and 9 (PtcLucarioHadoudanMaxL / R) on his hand
// bones 29 and 49, following him; they end with the status (probe sp_lucario_sphere_max: ecNew 334, ecEnd 447, two ticks after the shot). Claim brawl.lucario.max-effect
static void n_max_effect(World *w, Entity *e)
{
    for (int k = 0; k < 2; k++) {
        f32 f[10] = { 0 };
        s32 iv[16] = { 0 };
        iv[0] = (s32)((34u << 16) | (u32)(8 + k)), iv[1] = k ? 49 : 29, iv[9] = 1;
        f[8] = 1.0F;
        brawl_gfx_event(w, e, 0x11010000u, f, iv, 10);
    }
}

static bool lucario_init(World *w, Entity *e, s32 status)
{
    switch (status) {
    case LU_HI: hi_init(w, e); return true;
    case LU_HI_RUSH: rush_init(w, e); return true;
    case LU_HI_END: case LU_HI_BOUND: end_init(w, e, status); return true;
    case LU_LW: lw_init(w, e); return true;
    case LU_LW_APPEAR: appear_init(w, e); return true;
    case LU_N_MAX: n_max_effect(w, e); return false;
    default: return false;
    }
}

static bool lucario_exec(World *w, Entity *e, s32 status)
{
    switch (status) {
    case LU_HI: hi_exec(w, e); return true;
    case LU_HI_RUSH: rush_exec(w, e); return true;
    default: return false;
    }
}

static bool ra_bit(const BrawlExt *x, int n) { return (x->ra_bit[n / 32] >> (n % 32)) & 1; }

// ref: ftLucarioStatusUniqProcessSpecialSThrow::execFixPos (0x8109729C): once the script has raised RA-Bit 16 (frame 27) the held fighter is sent the link
// event 11 (Fighter::notifyEventLink: it goes to Capture_Thrown, motion 119 at its own pace) and RA-Bit 17 marks it done; the script's Throw Applier of the
// next frame hits it
static bool lucario_fixpos(World *w, Entity *e, s32 status)
{
    BrawlExt *x = brawl_ext(e);
    if (status == LU_HI_RUSH) return rush_fixpos(w, e);
    if (status != LU_S_THROW) return false;
    if (!ra_bit(x, 17) && ra_bit(x, 16)) {
        Entity *v = x->catch_victim >= 0 && x->catch_victim < w->nentities ? &w->entities[x->catch_victim] : NULL;
        if (v && v->kind == SM_KIND_FIGHTER && v->game == SM_GAME_BRAWL) {
            brawl_ext(v)->ra_int[0] = 119;
            brawl_change_status(w, v, BST_CAPTURE_THROWN);
            brawl_ext(v)->rate = 1.0F;
        }
        x->ra_bit[0] |= 1u << 17;
    }
    return false;
}

const BrawlUniq kBrawlUniqLucario = { .kind = 0x21, .update = lucario_update, .exit = lucario_exit, .catch_status = lucario_catch_status, .fixpos = lucario_fixpos,
                                       .init = lucario_init, .exec = lucario_exec, .countered = lucario_countered };
