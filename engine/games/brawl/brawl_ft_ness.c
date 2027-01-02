// brawl_ft_ness.c — Ness's and Lucas's specials (brawl_uniq.h): PK Flash / PK Freeze (0x112 start, 0x117 hold, 0x118 fire, 0x119 end),
// PK Fire (0x113), PK Thunder (0x114 start, 0x11A hold, 0x11B end, 0x11C PK Thunder 2, 0x11D the bounce off) and PSI Magnet (0x115
// start, 0x11E / 0x11F hold and hit, 0x120 end). The two fighters run the same code (ft_ness.rel m101, ft_lucas.rel m114: the
// ft<Name>StatusUniqProcess* classes are line for line the same; claim brawl.pk.same-code), with their own constants (IC-Basic 4000+,
// brawl_article.c kPkParams) and kinetic types 100..106 (ft<Name>KineticTransactor::changeKinetic, sora_melee.rel 0x80A34380 / 0x80A6C00C,
// the same). Their articles are in brawl_art_pk.c. Read with tools/brawl_lift.py from a RAM dump, checked against the Dolphin probe
// (tests/brawl/sp_ness_*, sp_lucas_*).
#include "brawl_uniq.h"

#include "brawl_article_int.h"
#include "brawl_fighter.h"
#include "brawl_fxevent.h"
#include "brawl_math.h"
#include "brawl_skel.h"
#include "brawl_status.h"

enum {
    PK_N_START = 0x112, PK_S = 0x113, PK_HI_START = 0x114, PK_LW_START = 0x115, PK_N_HOLD = 0x117, PK_N_FIRE = 0x118, PK_N_END = 0x119,
    PK_HI_HOLD = 0x11A, PK_HI_END = 0x11B, PK_HI_ATTACK = 0x11C, PK_HI_REFLECT = 0x11D, PK_LW_HOLD = 0x11E, PK_LW_HIT = 0x11F,
    PK_LW_END = 0x120,
};

static f32 icf(World *w, Entity *e, s32 ic) { return brawl_ic_basic_f(w, e, ic); }
static f32 vlen(f32 a, f32 b)
{
    f32 s = a * a + b * b;
    return s <= 1.17549435e-38F ? 0.0F : sm_sqrtf(s);
}
static f32 atan2r(f32 y, f32 x) { return BRAWL_FIDX_TO_RAD(brawl_atan2_fidx(y, x)); }
// Vec2f::angle: the angle between two vectors
static f32 vangle(f32 ax, f32 ay, f32 bx, f32 by)
{
    f32 la = vlen(ax, ay), lb = vlen(bx, by);
    if (la <= 0.0F || lb <= 0.0F) return 0.0F;
    return brawl_acosf((ax * bx + ay * by) / (la * lb));
}
static bool ra_bit(const BrawlExt *x, int n) { return (x->ra_bit[n / 32] >> (n % 32)) & 1; }
static void ra_set(BrawlExt *x, int n, bool v)
{
    if (v) x->ra_bit[n / 32] |= 1u << (n % 32);
    else x->ra_bit[n / 32] &= ~(1u << (n % 32));
}


// --- kinetic types -----------------------------------------------------------------------------------------------------------------

// ref: ftNessKineticTransactor::changeKinetic (0x80A34380; Lucas's 0x80A6C00C): `sum` is the main energies' speed
// (preHelpProcess); each type resets the gravity energy to the sum's y and the stop energy to its x (mode 6 for the first, 7 for the
// others), the gravity's acceleration -IC 4000 (type 100), -IC 4011 (101, 102) or -IC 4020 (105); 101 divides the speed by IC 4010.
static bool pk_kinetic(World *w, Entity *e, s32 type, const f32 sum[2], s32 prev)
{
    BrawlExt *x = brawl_ext(e);
    BrawlEnergy *gr = &x->en[BRAWL_KE_GRAVITY];
    (void)prev;
    switch (type) {
    case 100: case 101: case 102: case 105: {
        brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, sum[1]);
        brawl_ke_reset(w, e, BRAWL_KE_STOP, type == 100 ? 6 : 7, type == 101 ? sum[0] / icf(w, e, 4010) : sum[0], 0.0F);
        gr->accel[1] = type == 100 ? -icf(w, e, 4000) : type == 105 ? -icf(w, e, 4020) : -icf(w, e, 4011);
        return true;
    }
    case 103: {   // PK Thunder 2 along a floor: the stop energy (mode 22) at the speed's size, braking by IC 4013
        BrawlEnergy *st = &x->en[BRAWL_KE_STOP];
        f32 len = vlen(sum[0], sum[1]);
        brawl_ke_reset(w, e, BRAWL_KE_STOP, 22, sum[0] < 0.0F ? -len : len, 0.0F);
        st->accel[0] = icf(w, e, 4013) * (f32)e->posture.facing;
        st->accel[1] = 0.0F;
        st->brake[0] = icf(w, e, 4013);
        st->brake[1] = 0.0F;
        st->stable[0] = st->stable[1] = 0.0001F;
        return true;
    }
    case 104: {   // ... in the air (ftNessKineticTransactor::changeKineticSub 0x80A349AC): the stop energy (mode 10) keeps the vector, braking
                  // along it by IC 4013; gravity from its own speed, falling by IC 4011 up to IC 4012
        BrawlEnergy *st = &x->en[BRAWL_KE_STOP];
        brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, x->en[BRAWL_KE_GRAVITY].speed[1]);
        brawl_ke_reset(w, e, BRAWL_KE_STOP, 10, sum[0], sum[1]);
        gr->accel[1] = -icf(w, e, 4011);
        gr->brake[1] = 0.0F;
        gr->stable[1] = gr->limit[1] = icf(w, e, 4012);
        st->accel[0] = st->accel[1] = 0.0F;
        st->stable[0] = st->stable[1] = 0.0001F;
        st->limit[0] = sum[0];
        st->limit[1] = sum[1];
        f32 len = vlen(sum[0], sum[1]);
        f32 nx = len > 0.0F ? sum[0] * brawl_rsqrtf(len * len) : 0.0F, ny = len > 0.0F ? sum[1] * brawl_rsqrtf(len * len) : 0.0F;
        st->brake[0] = nx * (f32)e->posture.facing * icf(w, e, 4013);
        st->brake[1] = ny * icf(w, e, 4013);
        return true;
    }
    case 106:
        brawl_ke_reset(w, e, BRAWL_KE_GRAVITY, 0, 0.0F, -icf(w, e, 4028));
        gr->accel[1] = 0.0F;
        gr->brake[1] = 0.0F;
        gr->stable[1] = gr->limit[1] = icf(w, e, 4028);
        return true;
    default:
        return false;
    }
}

// --- exits -----------------------------------------------------------------------------------------------------------------------------

// ref: ftNessStatusUniqProcessSpecialN::exitStatus (0x80A34C00): leaving into Fall_Special sets the landing lag to IC 4001 if it is
// positive; SpecialS's (0x81081C38) and SpecialHiAttack's / SpecialHiReflect's: the fighter's common block's value (Landing_Fall_Special
// lag of the common data: not read here)
static s32 lw_shift(World *w, Entity *e) { return brawl_char(w, e)->base.kind == 0x1A ? 1 : 0; }   // (Lucas has SpecialAirHiBlend, 0x11E, before PSI Magnet's hold)

static bool pk_exit(World *w, Entity *e, s32 status, s32 next)
{
    // the Magnet ends (ref: ft_ness.rel m101:3520's pair; claim brawl.pk.effects): leaving Hold / Hit for anything else kills the dome
    const s32 sh = lw_shift(w, e);
    if ((status == PK_LW_HOLD + sh || status == PK_LW_HIT + sh) && next != PK_LW_HOLD + sh && next != PK_LW_HIT + sh) brawl_pk_magnet_end(w, e);
    if ((status == PK_N_START || status == PK_N_HOLD || status == PK_N_FIRE || status == PK_N_END) && next == 0x10) {
        f32 lag = icf(w, e, 4001);
        if (lag > 0.0F) brawl_ext(e)->la_float[0] = lag;
        return true;
    }
    // ref: ...SpecialHi::exitStatus (0x810821C0): the ball goes (Link 6 unlinked, Article.removeExist(2)); into Fall_Special the landing lag is IC 4017;
    // SpecialHiAttack's (0x81082FC0, into Landing_Fall_Special) and SpecialHiReflect's (0x81083128, Fall_Special) the same
    if (status == PK_HI_HOLD) {
        brawl_art_remove_index(w, e, 2);
        if (next == 0x10 && icf(w, e, 4017) > 0.0F) brawl_ext(e)->la_float[0] = icf(w, e, 4017);
        return true;
    }
    if ((status == PK_HI_ATTACK && next == 0x19) || (status == PK_HI_REFLECT && next == 0x10)) {
        if (icf(w, e, 4017) > 0.0F) brawl_ext(e)->la_float[0] = icf(w, e, 4017);
        return true;
    }
    // ref: ...SpecialS::exitStatus (0x81081C38): into Landing_Fall_Special (0x19) the landing lag is the common block's word 32 +0x18 (IC 4008)
    if (status == PK_S && next == 0x19) {
        f32 lag = icf(w, e, 4008);
        if (lag > 0.0F) brawl_ext(e)->la_float[0] = lag;
        return true;
    }
    return false;
}

// --- PK Thunder (claim brawl.pk.thunder2) ------------------------------------------------------------------------------------------------

// ref: ftNessStatusUniqProcessSpecialHi::initStatus (0x81081D44): RA-Basic 3 = 1 (the ball is on him)
static void hi_init(World *w, Entity *e)
{
    (void)w;
    brawl_ext(e)->ra_int[3] = 1;
}

// ref: ftNessStatusUniqProcessSpecialHi::execFixPosCounter (0x81081DA0): while the ball (the article linked, Link 6) is out, the fighter's
// body box - 8.333 either side of him and 12.333 about 5 above his feet, at his scale - holds it or not (RA-Basic 3: 1 it has been in the
// box since the start, 0 it has left it, 2 it has hit); a ball re-entering the box takes him: he faces away from it (Posture.setLr),
// RA-Float 4 is the angle of the vector from the ball to him, RA-Float 5 its up or down, and he goes to PK Thunder 2 (SpecialAirHi, 0x11C;
// RA-Bit 17 set when it leaves the floor, or when he is in the air), or, on the ground with the ball further than 90 + IC 4015 degrees from
// the floor's normal, to Down
static bool hi_fixpos(World *w, Entity *e, s32 status)
{
    (void)status;
    BrawlExt *x = brawl_ext(e);
    const Entity *h = brawl_owner_article(w, e, 2);
    if (!h) return true;
    f32 sc = brawl_char(w, e)->model_scale;
    f32 dx = e->posture.pos.x - h->posture.pos.x, dy = e->posture.pos.y + 5.0F * sc - h->posture.pos.y;
    bool in = sm_absf(dx) < 8.333333F * sc && sm_absf(dy) < 12.333333F * sc;
    s32 st = x->ra_int[3], out = st;
    if (st == 1) {
        out = in ? 1 : 0;
    } else if (st == 0) {
        if (in) {
            f32 f30 = dx >= 0.0F ? 1.0F : -1.0F, f31 = dy >= 0.0F ? 1.0F : -1.0F;
            e->posture.facing = f30 > 0.0F ? 1 : -1;
            x->ra_float[5] = f31;
            x->ra_float[4] = atan2r(dy, dx * f30);
            ra_set(x, 17, false);
            if (e->situation == SM_GROUND) {
                Vec2 n = e->coll.floor_normal;
                f32 ang = vangle(n.x, n.y, dx, dy);
                if (ang < 1.5707964F) ra_set(x, 17, true);
                x->pending_status = ang > 0.017453292F * (90.0F + icf(w, e, 4015)) ? 0x4A : PK_HI_ATTACK;
            } else {
                ra_set(x, 17, true);
                x->pending_status = PK_HI_ATTACK;
            }
            out = 2;
        }
    }
    x->ra_int[3] = out;
    return true;
}

// ref: ...SpecialHiAttack::initStatus (0x81082304): the stop energy gets IC 4012 along the angle RA-Float 4 (facing); in the air (RA-Bit 17)
// the situation is the air's, on the floor it stays on it and the speed is along it; kinetic type 104 in the air, 103 on the floor
static void hiatk_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    f32 a = x->ra_float[4], s, c, spd = icf(w, e, 4012), lr = (f32)e->posture.facing, sp8, spc;
    brawl_sincos_fidx(BRAWL_RAD_TO_FIDX(a), &s, &c);
    if (ra_bit(x, 17)) {
        x->correct = 5;
        brawl_set_situation(w, e, SM_AIR);
        sp8 = lr * (spd * c);
        spc = spd * s;
    } else {
        x->correct = 1;
        brawl_set_situation(w, e, SM_GROUND);
        sp8 = spd * lr;
        spc = 0.0F;
    }
    x->en[BRAWL_KE_STOP].speed[0] = sp8;
    x->en[BRAWL_KE_STOP].speed[1] = spc;
    x->en[BRAWL_KE_GRAVITY].speed[1] = 0.0F;
    x->ra_int[10] = (s32)e->situation + 1;
    brawl_change_kinetic(w, e, e->situation == SM_GROUND ? 103 : 104);
}

// A glancing contact turns the stop energy's vector along the surface (the normal n), keeping its length
static void follow_surface(BrawlExt *x, Vec2 n)
{
    BrawlEnergy *st = &x->en[BRAWL_KE_STOP];
    f32 vx = st->speed[0], vy = st->speed[1], len = vlen(vx, vy);
    f32 tx = -n.y, ty = n.x;
    if (tx * vx + ty * vy < 0.0F) tx = -tx, ty = -ty;
    st->speed[0] = tx * len;
    st->speed[1] = ty * len;
}

// ref: ...SpecialHiAttack::execFixPosCounter (0x81082690). In the air a floor, ceiling or wall met head on (more than 90 + IC 4016 degrees
// from the flight) bounces the flight off (the stop energy mirrored in the surface: 2 n (n . v) taken off) and puts him in SpecialHiReflect
// (0x11D); a glancing one turns the flight along the surface; landing on a floor the same two ways (Down, or on along it); leaving the
// floor onto a wall ends the move (SpecialHiEnd, 0x11B); on a floor any other contact is Down. A hit he made slows the flight by IC 4014.
static bool hiatk_fixpos(World *w, Entity *e, s32 status)
{
    (void)status;
    BrawlExt *x = brawl_ext(e);
    BrawlEnergy *st = &x->en[BRAWL_KE_STOP];
    f32 lim = 0.017453292F * (90.0F + icf(w, e, 4016));
    f32 vx = st->speed[0], vy = st->speed[1], vl = vlen(vx, vy);
    f32 ux = vl > 0.0F ? vx * brawl_rsqrtf(vl * vl) : 0.0F, uy = vl > 0.0F ? vy * brawl_rsqrtf(vl * vl) : 0.0F;
    u32 m = e->coll.mask_curr;
    bool changed = x->ra_int[10] - 1 != (s32)e->situation;
    x->ra_int[10] = (s32)e->situation + 1;
    bool common = true;
    if (changed) {
        if (e->situation == SM_GROUND) {
            Vec2 n = e->coll.floor_normal;
            if (vangle(ux, uy, n.x, n.y) > lim) {
                x->pending_status = 0x4A;
                common = false;
            } else {
                x->correct = 1;
                brawl_change_kinetic(w, e, 103);
            }
        } else {
            if (m & (SM_COLL_LWALL | SM_COLL_RWALL)) {
                x->pending_status = PK_HI_END;
                common = false;
            } else {
                x->correct = 5;
                brawl_change_kinetic(w, e, 104);
            }
        }
    }
    if (common) {
        if (e->situation == SM_GROUND) {
            if (m & (SM_COLL_CEIL | SM_COLL_LWALL | SM_COLL_RWALL)) x->pending_status = 0x4A;
            else {
                Vec2 n = e->coll.floor_normal;
                f32 len = vlen(st->speed[0], st->speed[1]), ang = atan2r(n.y, n.x) - 1.5707964F, s, c;
                if (st->speed[0] < 0.0F) len = -len;
                brawl_sincos_fidx(BRAWL_RAD_TO_FIDX(ang), &s, &c);
                st->speed[0] = len * c;
                st->speed[1] = len * s;
            }
        } else {
            Vec2 n = { 0.0F, 0.0F };
            bool touch = false;
            if (m & SM_COLL_CEIL) n = e->coll.ceil_normal, touch = true;
            else if (m & SM_COLL_RWALL) n = e->coll.rwall_normal, touch = true;
            else if (m & SM_COLL_LWALL) n = e->coll.lwall_normal, touch = true;
            else if (m & SM_COLL_FLOOR) n = e->coll.floor_normal, touch = true;
            if (touch) {
                if (vangle(ux, uy, n.x, n.y) > lim) {
                    f32 d = n.x * vx + n.y * vy;
                    st->speed[0] = vx - 2.0F * n.x * d;
                    st->speed[1] = vy - 2.0F * n.y * d;
                    x->pending_status = PK_HI_REFLECT;
                } else {
                    follow_surface(x, n);
                    brawl_change_kinetic(w, e, 104);
                }
            }
        }
        if (ra_bit(x, 30)) {   // (a hit this frame: PK Thunder 2's own hitbox)
            f32 len = vlen(st->speed[0], st->speed[1]) - icf(w, e, 4014);
            if (len < 0.0001F) len = 0.0001F;
            f32 ang = atan2r(uy, ux * (f32)e->posture.facing), s, c;
            brawl_sincos_fidx(BRAWL_RAD_TO_FIDX(ang), &s, &c);
            st->speed[0] = len * c * (f32)e->posture.facing;
            st->speed[1] = len * s;
        }
    }
    ra_set(x, 30, false);
    return true;
}

static void pk_attack(World *w, Entity *e, s32 status)
{
    (void)w;
    if (status == PK_HI_ATTACK) ra_set(brawl_ext(e), 30, true);
}

// ref: ftNessStatusUniqProcessSpecialLw::initStatus (0x81083234): in the air the gravity and motion energies' speeds are cleared (the stop
// energy's goes on, scaled by a common factor), RA-Basic 2 and 3 are -1 (the hold's sound and effect handles)
static void lw_init(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    (void)w;
    if (e->situation == SM_AIR) {
        x->en[BRAWL_KE_GRAVITY].speed[1] = 0.0F;
        x->en[BRAWL_KE_MOTION].speed[0] = x->en[BRAWL_KE_MOTION].speed[1] = 0.0F;
    }
    x->ra_int[2] = -1;
    x->ra_int[3] = -1;
}

static bool pk_init(World *w, Entity *e, s32 status)
{
    if (status == PK_LW_START) lw_init(w, e);
    else if (status == PK_HI_HOLD) hi_init(w, e);
    else if (status == PK_HI_ATTACK) hiatk_init(w, e);
    else if (status == PK_LW_HOLD + lw_shift(w, e)) brawl_pk_magnet_start(w, e);
    return true;
}

static bool pk_fixpos(World *w, Entity *e, s32 status)
{
    if (status == PK_HI_HOLD) return hi_fixpos(w, e, status);
    if (status == PK_HI_ATTACK) return hiatk_fixpos(w, e, status);
    return false;
}

// ref: ftNessStatusUniqProcessSpecialLwHold (0x81083440) and Fighter::notifyEventCollisionAbsorber: a projectile eaten by the absorber heals
// the fighter by its damage x IC 4021 (Ness 1.6, Lucas 2.5; the probe's lasers: 2.1 -> 3.36 and 5.25) and puts him in SpecialLwHit (0x11F;
// claim brawl.pk.magnet)
void brawl_ness_absorbed(World *w, Entity *vic, f32 damage, Vec3 at)
{
    // ref: ft_ness.rel m101:bab8 (0x8107c044, the absorber's callback; Lucas's 0x81081090; claim brawl.pk.absorb-fx): ef_common 122 (PtcCommonAbsorption, a beam model) at the
    // contact point, turned about z toward his node 37 and as long as that distance over 10 (the probe's lasers: 8.4 units, scale 0.841 at an angle of -0.328 rad). The node
    // is read as the pose he will have: his x offset flips when the callback turns him toward the shot (the posture's new lr, LA-Float 20)
    {
        Mat43 m[SM_MAX_BONES];
        u32 nb = brawl_skel_pose(w, vic, m);
        const s32 node = brawl_pk_fx(brawl_char(w, vic)->base.kind)->absorb_node;
        if ((u32)node < nb) {
            Vec3 t = mat43_apply(&m[node], v3(0.0F, 0.0F, 0.0F));
            f32 ox = t.x - vic->posture.pos.x;
            if ((vic->posture.pos.x > at.x ? -1.0F : 1.0F) != (f32)vic->posture.facing) ox = -ox;
            f32 dx = vic->posture.pos.x + ox - at.x, dy = t.y - at.y, dz = t.z - at.z;
            f32 deg = brawl_atan2_fidx(dy, dx) * (360.0F / 256.0F);
            brawl_gfx_world(w, vic, 122u, at, v3(0.0F, 0.0F, deg), sm_sqrtf(dx * dx + dy * dy + dz * dz) / 10.0F);
        }
    }
    // (at most IC 4022, 30 for both: the probe's Din's Fire, 14.7, heals Lucas 30 where x 2.5 is 36.75, Ness 23.52; claim brawl.pk.magnet-heal-cap)
    f32 heal = damage * icf(w, vic, 4021);
    if (heal > icf(w, vic, 4022) && icf(w, vic, 4022) > 0.0F) heal = icf(w, vic, 4022);
    vic->fighter.percent -= heal;
    if (vic->fighter.percent < 0.0F) vic->fighter.percent = 0.0F;
    brawl_change_status(w, vic, brawl_char(w, vic)->base.kind == 0x1A ? PK_LW_HIT + 1 : PK_LW_HIT);   // (Lucas has SpecialAirHiBlend, 0x11E, before his)
}

// ref: ftNessStatusUniqProcessAttackHi4Start::initStatus (0x810815C0): Attack_Hi4_Start and Attack_Lw4_Start make the yo-yo (two articles); his
// AttackHi4 / AttackLw4 (0x81081970) take it up
static bool pk_init_common(World *w, Entity *e, s32 status)
{
    brawl_inherit_jump_aerial_init(w, e, status);   // (Attack_Air / Escape_Air out of the air jump: both builders set the inherit processes, m101 Status.setUniqProc 51 / 33)
    if ((status == 0x35 || status == 0x37) && brawl_char(w, e)->base.kind == 0x1A) {   // Lucas's Catch_Pull: the snake pulls
        Entity *s = brawl_owner_article(w, e, 4);
        if (s) brawl_art_change_status(w, s, 4);
        return true;
    }
    if (status == 0x7F && brawl_char(w, e)->base.kind == 0x1A) {   // Lucas's AirCatch: motion 234 from his code (the script changes none), the motion energy on
        brawl_change_motion(w, e, 234, 0.0F, 1.0F);                  // (claim brawl.lucas.zair)
        brawl_ext(e)->en_on |= 1u << BRAWL_KE_MOTION;
        return true;
    }
    if (brawl_char(w, e)->base.kind != 0x0A) return false;
    if (status == 0x2D || status == 0x30) brawl_pk_yoyo_make(w, e, status == 0x2D);
    else if (status == 0x2F || status == 0x32) brawl_pk_yoyo_takeup(w, e);
    return true;
}

// ref: ftNessStatusUniqProcessAttackS4::execStatus (0x81081AA8; Lucas's 0x810CE7C0): the bat's reflector (word 37's sphere) goes up when the
// script sets RA-Bit 16 (Reflector.setStatus(0, 1, 2)) and down when it sets RA-Bit 17
static void pk_exec_common(World *w, Entity *e, s32 status)
{
    (void)w;
    BrawlExt *x = brawl_ext(e);
    if (status != 0x2C) return;
    if (ra_bit(x, 16)) {
        x->rfl_on = 1;
        ra_set(x, 16, false);
    }
    if (ra_bit(x, 17)) {
        x->rfl_on = 0;
        ra_set(x, 17, false);
    }
}

// ref: ...InheritJumpAerialM::execFixPos (0x8089D418 / 0x8089D670): the jump's animation over, the kinetic goes to 19
static bool pk_fixpos_common(World *w, Entity *e, s32 status)
{
    brawl_inherit_jump_aerial_fixpos(w, e, status);
    return false;
}

// ref: ftLucasStatusUniqProcessCatch::exitStatus (the Catch statuses 0x34 / 0x36 / 0x38 and the aerial's): Rope Snake (article 4) is removed
static void pk_exit_common(World *w, Entity *e, s32 status, s32 next)
{
    (void)next;
    if (brawl_char(w, e)->base.kind != 0x1A) return;
    // (a catch that took goes on to the pull, which ends with the snake)
    if ((status == 0x34 || status == 0x36 || status == 0x38) && next != 0x35 && next != 0x37) brawl_art_remove_index(w, e, 4);
    if (status == 0x35 || status == 0x37) brawl_art_remove_index(w, e, 4);
}

const BrawlUniq kBrawlUniqNess = { .kind = 0x0A, .init = pk_init, .exit = pk_exit, .fixpos = pk_fixpos, .kinetic = pk_kinetic, .attack = pk_attack, .init_common = pk_init_common, .fixpos_common = pk_fixpos_common, .exec_common = pk_exec_common };
const BrawlUniq kBrawlUniqLucas = { .kind = 0x1A, .init = pk_init, .exit = pk_exit, .fixpos = pk_fixpos, .kinetic = pk_kinetic, .attack = pk_attack,
                                    .init_common = pk_init_common, .fixpos_common = pk_fixpos_common, .exec_common = pk_exec_common, .exit_common = pk_exit_common };
