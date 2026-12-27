// ult_ik.c — the legs' IK: SlopeModule's status (which legs, how much) and the two-bone solver that
// turns a grounded leg so its ankle reaches the floor.
//
// Expression scripts switch the legs with slope!(cmd, status[, frames]) (claim ult.anim.slope): bit 2
// the left leg, 4 the right (1, the body's tilt on slopes, isn't simulated: the traced stages are
// flat). A leg whose bit changes blends over the command's frames. Every frame, after the animation
// built the joints' world matrices, each leg that is on (and grounded) runs ik.prc's two-bone operator
// (ikfootl / ikfootr, claim ult.anim.ik-prc) toward its ankle moved onto the floor (claim
// ult.anim.ik-target), in world space as the game does it (main+0x36C8310, claim ult.anim.leg-ik): the
// knee bends toward the target distance, the thigh turns the ankle toward the target, each by its
// weight (0.5) times the leg's slope weight. Working on the world matrices, the solve is the same
// whether the model is mirrored or turned for the facing.
#include "ult_status.h"
#include "ult_math.h"

enum { SLOPE_L = 2, SLOPE_R = 4 };
enum { MA_MSC_CMD_SLOPE_SLOPE = 0x2710, MA_MSC_CMD_SLOPE_SLOPE_INTP = 0x2711 };

void ult_slope_cmd(Entity *e, u32 cmd, u32 status, s32 frames)
{
    UltExt *x = ult_ext(e);
    if (cmd != MA_MSC_CMD_SLOPE_SLOPE && cmd != MA_MSC_CMD_SLOPE_SLOPE_INTP) return;   // TOE, TOP_UNLIMIT: the body's tilt
    x->slope_next = (u8)status;
    x->slope_next_frames = cmd == MA_MSC_CMD_SLOPE_SLOPE_INTP ? (u8)(frames < 0 ? 0 : frames > 120 ? 120 : frames) : 0;
}

// The command is taken once a frame: a leg whose bit changed starts its blend (n frames, the first
// counted at once: 1/n on the command's frame), and the blends count down. Airborne, nothing blends.
void ult_slope_update(World *w, Entity *e)
{
    (void)w;
    UltExt *x = ult_ext(e);
    u8 changed = (u8)(x->slope ^ x->slope_next);
    for (int k = 0; k < 2; k++)
        if (changed & (k ? SLOPE_R : SLOPE_L)) x->slope_left[k] = x->slope_total[k] = (s8)x->slope_next_frames;
    x->slope = x->slope_next;
    for (int k = 0; k < 2; k++)
        if (x->slope_left[k] > 0 && --x->slope_left[k] <= 0) x->slope_total[k] = 0;
    if (e->situation != SM_GROUND || x->sit_none) {
        x->slope_left[0] = x->slope_left[1] = 0;
        x->slope_total[0] = x->slope_total[1] = 0;
    }
}

// Some statuses turn the legs off at once as they start, with no script saying so (the probe: the
// SlopeModule's status, +0x10 / +0x14 / +0x40, goes 6 -> 0 on the first frame of Run, Ottotto and a
// hit's Damage; Damage's own expression script turns them back on; claim ult.anim.slope-status).
// Which statuses do it is read off the traces; the flag's source isn't read.
void ult_slope_status(Entity *e, s32 status)
{
    if (status != UST_RUN && status != UST_OTTOTTO && status != UST_DAMAGE && status != UST_DAMAGE_AIR &&
        !ULT_DFLY(status) && status != UST_DAMAGE_FLY_ROLL)
        return;
    UltExt *x = ult_ext(e);
    x->slope = x->slope_next = 0;
    x->slope_next_frames = 0;
    x->slope_left[0] = x->slope_left[1] = x->slope_total[0] = x->slope_total[1] = 0;
}

// The leg's weight (the operator's +0x80): 1 on, 0 off, and while a blend runs its progress, 1 - left /
// total, whichever way it goes: a leg turning off shows 1/n, 2/n, .. before it goes (the probe: Guard_On's
// INTP NONE 3 weighs 1, 1/3, 2/3, then off; claim ult.anim.slope).
static f32 leg_weight(const Entity *e, int k)
{
    const UltExt *x = ult_cext(e);
    if (e->situation != SM_GROUND || x->sit_none) return 0.0F;
    if (x->slope_total[k] > 0) return 1.0F - (f32)x->slope_left[k] / (f32)x->slope_total[k];
    return (x->slope & (k ? SLOPE_R : SLOPE_L)) ? 1.0F : 0.0F;
}

// --- vectors and rotations ------------------------------------------------------------------------------

static Vec3 vmul(Vec3 a, f32 k) { return v3(a.x * k, a.y * k, a.z * k); }
static f32 vdot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static Vec3 vcross(Vec3 a, Vec3 b) { return v3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x); }
static f32 vlen(Vec3 a) { return sm_sqrtf(vdot(a, a)); }
static Vec3 vnorm(Vec3 a)
{
    f32 l = vlen(a);
    return l > 0.0F ? vmul(a, 1.0F / l) : a;
}
static Vec3 row(const Mat43 *m, int i) { return v3(m->m[i][0], m->m[i][1], m->m[i][2]); }
static void set_row(Mat43 *m, int i, Vec3 v) { m->m[i][0] = v.x, m->m[i][1] = v.y, m->m[i][2] = v.z; }

// acos without libm: the angle whose cosine is c (clamped to [-1, 1])
static f32 acos_f(f32 c)
{
    if (c > 1.0F) c = 1.0F;
    if (c < -1.0F) c = -1.0F;
    f32 s2 = 1.0F - c * c;
    return ult_atan2(s2 > 0.0F ? sm_sqrtf(s2) : 0.0F, c);
}

typedef struct Quat { f32 x, y, z, w; } Quat;

static Quat q_axis_angle(Vec3 unit_axis, f32 a)
{
    f32 s, c;
    ult_sincos(a * 0.5F, &s, &c);
    return (Quat){ unit_axis.x * s, unit_axis.y * s, unit_axis.z * s, c };
}

static Vec3 q_rot(Quat q, Vec3 v)
{
    Vec3 u = v3(q.x, q.y, q.z);
    Vec3 t = vmul(vcross(u, v), 2.0F);
    return v3_add(v3_add(v, vmul(t, q.w)), vcross(u, t));
}

// Turn world matrices (Mat43 rows) by q about `pivot`.
static void turn(Mat43 *m, u32 nb, const s16 *bones, int n, Quat q, Vec3 pivot)
{
    for (int k = 0; k < n; k++) {
        if (bones[k] < 0 || (u32)bones[k] >= nb) continue;
        Mat43 *b = &m[bones[k]];
        for (int i = 0; i < 3; i++) set_row(b, i, q_rot(q, row(b, i)));
        set_row(b, 3, v3_add(pivot, q_rot(q, v3_sub(row(b, 3), pivot))));
    }
}

// --- the solver (main+0x36C8310) -------------------------------------------------------------------------

// The floor's height under x less the fighter's: the fighter's floor line, else the height it stands
// above its floor (claim ult.anim.ik-target).
static f32 floor_dy(const World *w, const Entity *e, f32 x)
{
    f32 dist;
    Vec2 n;
    u32 fl;
    Vec2 p = { x, e->posture.pos.y };
    if (e->coll.floor_line >= 0 && env_floor_project(w, e->coll.floor_line, p, &dist, &n, &fl)) return dist;
    return -kUltGame.env.floor_offset;
}

static void solve_leg(Mat43 *m, u32 nb, const UltLegIk *L, Vec3 target, f32 wt)
{
    for (int i = 0; i < 3; i++)
        if (L->joint[i] < 0 || (u32)L->joint[i] >= nb) return;
    Vec3 h = row(&m[L->joint[0]], 3), k = row(&m[L->joint[1]], 3), f = row(&m[L->joint[2]], 3);
    Vec3 ft = v3_sub(f, target);
    if (vdot(ft, ft) < 1e-6F) return;   // the ankle is there
    Vec3 u = v3_sub(k, h), v = v3_sub(f, k);
    f32 a = vlen(u), b = vlen(v);
    if (a < 1e-5F || b < 1e-5F) return;
    Vec3 un = vmul(u, 1.0F / a), vn = vmul(v, 1.0F / b);
    f32 c = vdot(un, vn);
    if (sm_absf(c) > 0.99F) {
        // a nearly straight leg: the bend is measured with the knee moved toward the pole
        Vec3 kp = v3_add(k, vmul(v3(L->pole[0], L->pole[1], L->pole[2]), 0.1F));
        u = v3_sub(kp, h), v = v3_sub(f, kp);
        a = vlen(u), b = vlen(v);
        if (a < 1e-5F || b < 1e-5F) return;
        un = vmul(u, 1.0F / a), vn = vmul(v, 1.0F / b);
        c = vdot(un, vn);
    }
    // the knee: the angle between thigh and shin for the ankle to be as far from the hip as the target
    f32 d = vlen(v3_sub(target, h));
    if (d >= a + b) d = a + b;
    else if (d < sm_absf(b - a)) d = sm_absf(b - a);
    f32 cd = ((d * d - a * a) - b * b) / ((a + a) * b);
    if (L->limit) {
        f32 r = cd > L->lim[0] ? L->lim[0] : cd;
        cd = cd < L->lim[1] ? L->lim[1] : r;
    }
    f32 bend = acos_f(cd) - acos_f(c);
    Vec3 hinge = vnorm(vcross(un, vn));
    // the thigh: from the ankle after the whole bend onto the target, unless they nearly agree
    Vec3 f_full = v3_add(k, q_rot(q_axis_angle(hinge, bend), v3_sub(f, k)));
    Vec3 p = vnorm(v3_sub(f_full, h)), q = vnorm(v3_sub(target, h));
    f32 dp = vdot(p, q);
    // each joint turns by its weight of its whole angle, the knee first
    turn(m, nb, L->sub[1], L->nsub[1], q_axis_angle(hinge, bend * L->weight[1] * wt), k);
    if (dp > 0.99999F) return;   // main+0x36C94A0 (claim ult.anim.leg-ik: the f32 edge is a divergence)
    Vec3 axis = vcross(p, q);
    f32 sn = vlen(axis);
    if (!(sn > 0.0F)) return;
    f32 aim = ult_atan2(sn, dp);
    turn(m, nb, L->sub[0], L->nsub[0], q_axis_angle(vmul(axis, 1.0F / sn), aim * L->weight[0] * wt), h);
}

bool ult_leg_ik_idle(const World *w, const Entity *e)
{
    const UltChar *c = ult_char(w, e);
    const u32 nb = c->skel.njoints;
    for (int k = 0; k < 2; k++) {
        const UltLegIk *L = &c->leg_ik[k];
        if (L->joint[0] < 0 || L->joint[2] < 0 || (u32)L->joint[2] >= nb) continue;
        if (leg_weight(e, k) > 0.0F) return false;
    }
    return true;
}

void ult_leg_ik(const World *w, const Entity *e, Mat43 *m, u32 nb)
{
    const UltChar *c = ult_char(w, e);
    for (int k = 0; k < 2; k++) {
        const UltLegIk *L = &c->leg_ik[k];
        if (L->joint[0] < 0 || L->joint[2] < 0 || (u32)L->joint[2] >= nb) continue;
        f32 wt = leg_weight(e, k);
        if (!(wt > 0.0F)) continue;
        Vec3 f = row(&m[L->joint[2]], 3);
        solve_leg(m, nb, L, v3(f.x, f.y + floor_dy(w, e, f.x), f.z), wt);
    }
}
