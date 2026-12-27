// brawl_slope.c — "slope contour": the leg IK that keeps grounded feet on the floor.
//
// soSlopeModuleImpl keeps a status mask (bit 2 the left leg's IK, 4 the right's; 1 tilts the model
// on slopes and 8 a part, neither simulated: the traced stages are flat) set by the 18 xx script
// ops, with per-leg blend counters that give each leg a weight. soPhysicsModuleImpl then runs
// Havok's two-joint solver on the chains [LLegJ LKneeJ LFootJ LToeN] and [RLegJ ...], after the
// frame's animation built the world matrices and before the hurtboxes read them: the heel goes to
// its animated position moved onto the floor, the knee bending within the fighter's limits and the
// thigh turning the heel onto the target. The solve keeps no state between frames.
// ref: soSlopeModuleImpl::update (0x807B7BA8), notifyEventAnimCmd (0x807B8944); phIkController,
// phIkTwoJointSolver::update (0x800986AC) -> hkTwoJointsIkSolver::solve (0x8032E138).
#include <string.h>

#include "brawl_env.h"
#include "brawl_hit.h"
#include "brawl_math.h"
#include "brawl_skel.h"

enum { SLOPE_L = 2, SLOPE_R = 4 };

static Vec3 row(const Mat43 *m, int i);
static f32 floor_y(const World *w, const Entity *e, f32 x);

// 18 00 mask: setStatus(mask, 0, false); 18 01 mask frames: blending over `frames` (the third
// argument's bool: false as GuardOn behaves). The entry is taken at the next update.
void brawl_psa_slope(World *w, Entity *e, u32 ev, const u32 *pr, u32 np)
{
    (void)w;
    BrawlExt *x = brawl_ext(e);
    u32 code = (ev >> 16) & 0xFF;
    if (code == 0x00 && np >= 1) {
        x->slope_next = (u8)pr[1];
        x->slope_next_frames = 0;
    } else if (code == 0x01 && np >= 2) {
        x->slope_next = (u8)pr[1];
        x->slope_next_frames = (u8)pr[3];
    }
}

// A status whose data word 3 has bit 1 turns the IK off at once (setStatus(0, 0, 0); the probe
// shows it on Dash). ref: soSlopeModuleImpl::notifyEventChangeStatus (0x807B8DD4)
void brawl_slope_status(World *w, Entity *e, s32 status)
{
    const BrawlChar *c = brawl_char(w, e);
    u32 d3 = (status >= 0 && (u32)status < c->nactions && c->status_data) ? c->status_data[status][3] : 0;
    if (!(d3 & 2u)) return;
    BrawlExt *x = brawl_ext(e);
    x->slope_next = 0;
    x->slope_next_frames = 0;
    // off at once: a fighter hit into hitlag (no fix-position phase until it ends) shows its bare
    // pose (the probe's legs), where the attacker's IK goes on
    x->ik_w[0] = x->ik_w[1] = 0.0F;
}

// The legs that are on get their targets: the animated heel moved onto the floor, and TransN's
// height (setIKTargetPos); a leg that's off keeps its last ones while its weight fades.
static void set_targets(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    if (e->situation != SM_GROUND) return;
    if (x->slope & (SLOPE_L | SLOPE_R)) {
        const BrawlChar *c = brawl_char(w, e);
        Mat43 m[SM_MAX_BONES];
        u32 nb = brawl_skel_pose_raw(w, e, m);
        f32 py = e->posture.pos.y;
        f32 tny = (c->transn >= 0 && (u32)c->transn < nb) ? m[c->transn].m[3][1] : py;
        for (int k = 0; k < 2; k++) {
            s16 heel = c->leg[k][2];
            if (!(x->slope & (k ? SLOPE_R : SLOPE_L)) || heel < 0 || (u32)heel >= nb) continue;
            Vec3 p3 = row(&m[heel], 3);
            x->ik_target[k] = v3(p3.x, floor_y(w, e, p3.x) + (p3.y - py), p3.z);
            x->ik_tny[k] = tny;
        }
    }
}

// The end of the fix-position phase: take the pushed status (a leg whose bit changes starts its
// counter), count down, and set each leg's weight: remaining / total, or 1 minus that for a leg
// that's on. Airborne, everything is off.
void brawl_slope_update(World *w, Entity *e)
{
    BrawlExt *x = brawl_ext(e);
    u8 changed = (u8)(x->slope ^ x->slope_next);
    for (int k = 0; k < 2; k++)
        if (changed & (k ? SLOPE_R : SLOPE_L)) x->slope_total[k] = x->slope_left[k] = x->slope_next_frames;
    x->slope = x->slope_next;
    for (int k = 0; k < 2; k++)
        if (x->slope_left[k] > 0 && --x->slope_left[k] <= 0) x->slope_total[k] = 0;
    if (e->situation != SM_GROUND) {
        memset(x->slope_left, 0, sizeof x->slope_left);
        memset(x->slope_total, 0, sizeof x->slope_total);
        x->ik_w[0] = x->ik_w[1] = 0.0F;
        return;
    }
    set_targets(w, e);
    for (int k = 0; k < 2; k++) {
        f32 wt = x->slope_total[k] > 0 ? (f32)x->slope_left[k] / (f32)x->slope_total[k] : 0.0F;
        if (x->slope & (k ? SLOPE_R : SLOPE_L)) wt = 1.0F - wt;
        x->ik_w[k] = wt;
    }
}

// --- the solver ---------------------------------------------------------------------------------------

static Vec3 vsub(Vec3 a, Vec3 b) { return v3(a.x - b.x, a.y - b.y, a.z - b.z); }
static Vec3 vadd(Vec3 a, Vec3 b) { return v3(a.x + b.x, a.y + b.y, a.z + b.z); }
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

// acos through the table atan2 (hkMath's acos isn't reproduced to the ulp; DESIGN §2.1)
static f32 acos_f(f32 c)
{
    if (c > 1.0F) c = 1.0F;
    if (c < -1.0F) c = -1.0F;
    f32 s2 = 1.0F - c * c;
    return BRAWL_FIDX_TO_RAD(brawl_atan2_fidx(s2 > 0.0F ? sm_sqrtf(s2) : 0.0F, c));
}

typedef struct Quat { f32 x, y, z, w; } Quat;

static Quat q_axis_angle(Vec3 axis, f32 a)
{
    f32 s, c;
    brawl_sincos_fidx(BRAWL_RAD_TO_FIDX(a * 0.5F), &s, &c);
    Vec3 n = vnorm(axis);
    return (Quat){ n.x * s, n.y * s, n.z * s, c };
}

static Vec3 q_rot(Quat q, Vec3 v)
{
    Vec3 u = v3(q.x, q.y, q.z);
    Vec3 t = vmul(vcross(u, v), 2.0F);
    return vadd(vadd(v, vmul(t, q.w)), vcross(u, t));
}

// Rotate bone matrices (world, row-vector) by q about `pivot`.
static void rotate_bones(Mat43 *m, const s16 *bones, int n, Quat q, Vec3 pivot)
{
    for (int k = 0; k < n; k++) {
        Mat43 *b = &m[bones[k]];
        for (int i = 0; i < 3; i++) set_row(b, i, q_rot(q, row(b, i)));
        set_row(b, 3, vadd(pivot, q_rot(q, vsub(row(b, 3), pivot))));
    }
}

// hkQuaternion::setShortestRotationDamped: toward `to` from `from` by gain w.
static bool shortest_damped(f32 wt, Vec3 from, Vec3 to, Quat *q)
{
    f32 d = vdot(from, to);
    f32 dd = wt * d + (1.0F - wt);
    if (dd > 0.99999F) return false;   // claim brawl.anim.leg-ik (the threshold's f32 edge)
    if (dd < -0.99999F) {
        // setFlippedRotation: half a turn about an axis across `from`
        Vec3 ax = sm_absf(from.x) < 0.9F ? vcross(from, v3(1.0F, 0.0F, 0.0F)) : vcross(from, v3(0.0F, 1.0F, 0.0F));
        ax = vnorm(ax);
        *q = (Quat){ ax.x, ax.y, ax.z, 0.0F };
        return true;
    }
    f32 c2 = sm_sqrtf((1.0F + dd) * 0.5F);
    Vec3 cr = vmul(vcross(from, to), 0.5F * wt / c2);
    f32 l = sm_sqrtf(vdot(cr, cr) + c2 * c2);
    *q = (Quat){ cr.x / l, cr.y / l, cr.z / l, c2 / l };
    return true;
}

// The floor's height under x: the fighter's floor line (soGroundModuleImpl::getDownCorrectPos),
// else the fighter's height.
static f32 floor_y(const World *w, const Entity *e, f32 x)
{
    f32 dist;
    Vec2 n;
    u32 fl;
    Vec2 p = { x, e->posture.pos.y };
    if (e->coll.floor_line >= 0 && env_floor_project(w, e->coll.floor_line, p, &dist, &n, &fl)) return p.y + dist;
    // (past the line's end: the floor line that goes on from it, a joint's too; claim brawl.env.ground-walk)
    f32 y;
    if (brawl_floor_y_follow(w, e->coll.floor_line, x, &y)) return y;
    return e->posture.pos.y;
}

// The toe: phIkTwoJointSolver::updateToeCurve (0x80098E14, run after the leg's solve for every leg the controller made: its byte +3
// is set in phIkController::createIKSolverInit) turns the foot with hkLookAtIkSolver so the foot -> toe direction points at the toe
// target, the animated toe moved onto the floor (soSlopeModuleImpl::update's second setIKTargetPos point) with its height over
// TransN at most attribute 0x2B4, within attribute 0x2BC's cone about the foot's direction square to the shin. Without it the foot
// kept the turn the knee and thigh gave the shin and the Ice Climbers' big boots stood on their heels (claim brawl.anim.leg-ik-toe).
static void solve_toe(const BrawlChar *c, const BrawlExt *x, Mat43 *m, const s16 *ch, int k, Vec3 toe_rel, f32 wt)
{
    Vec3 pk = row(&m[ch[1]], 3), pf = row(&m[ch[2]], 3), pt = row(&m[ch[3]], 3);
    // the target: the heel's target plus the animated heel -> toe offset (on a flat floor the same point as the game's own
    // toe target; the game's moves each onto the floor under its own x: divergence brawl.anim.leg-ik-toe)
    Vec3 t = vadd(x->ik_target[k], toe_rel);
    f32 d = sm_absf(t.y - x->ik_tny[k]);
    if (d >= c->ik_toe_height) t.y -= d - c->ik_toe_height;
    Vec3 cur = vsub(pt, pf), shin = vsub(pk, pf);
    f32 cl = vlen(cur);
    if (cl <= 0.0F || vlen(shin) <= 0.0F) return;
    cur = vmul(cur, 1.0F / cl);
    shin = vnorm(shin);
    Vec3 want = vnorm(vsub(t, pf));
    // the limit axis: the toe's direction made square to the shin (shin x (toe x shin))
    Vec3 axis = vnorm(vcross(shin, vcross(cur, shin)));
    f32 ca = vdot(want, axis), lim = c->ik_toe_limit;
    if (vlen(axis) > 0.0F && lim > 0.0F && acos_f(ca) > lim) {
        Vec3 perp = vnorm(vsub(want, vmul(axis, ca)));
        f32 s, co;
        brawl_sincos_fidx(BRAWL_RAD_TO_FIDX(lim), &s, &co);
        want = vadd(vmul(axis, co), vmul(perp, s));
    }
    Quat q;
    if (shortest_damped(wt, cur, want, &q)) rotate_bones(m, ch + 2, 2, q, pf);
}

static void solve_leg(const World *w, const Entity *e, Mat43 *m, u32 nb, int k, f32 wt)
{
    const BrawlChar *c = brawl_char(w, e);
    const s16 *ch = c->leg[k];
    for (int i = 0; i < 4; i++)
        if (ch[i] < 0 || (u32)ch[i] >= nb) return;
    Vec3 p1 = row(&m[ch[0]], 3), p2 = row(&m[ch[1]], 3), p3 = row(&m[ch[2]], 3);
    Vec3 toe_rel = vsub(row(&m[ch[3]], 3), p3);   // (the animated heel -> toe, before the solve)
    Vec3 t = brawl_cext(e)->ik_target[k];
    // the target's height against TransN's, at most IK height (attribute 0x2B0) * the scale
    f32 s = vlen(row(&m[ch[3]], 1));
    f32 tny = brawl_cext(e)->ik_tny[k];
    f32 d = sm_absf(t.y - tny), lim = c->ik_height * s;
    if (d >= lim) t.y -= d - lim;
    // the knee: its inner angle for the heel to reach the target, within the limits
    Vec3 v12 = vsub(p2, p1), v23 = vsub(p3, p2), v1t = vsub(t, p1);
    f32 l12 = vlen(v12), l23 = vlen(v23);
    f32 cd = ((vdot(v1t, v1t) - l12 * l12) - l23 * l23) / ((-2.0F * l12) * l23);
    if (cd < c->ik_cos_max) cd = c->ik_cos_max;
    if (cd > c->ik_cos_min) cd = c->ik_cos_min;
    f32 desired = acos_f(cd);
    f32 current = acos_f(vdot(vmul(vnorm(v12), -1.0F), vnorm(v23)));
    Vec3 hinge = vmul(vnorm(row(&m[ch[1]], 0)), -1.0F);
    rotate_bones(m, ch + 1, 3, q_axis_angle(hinge, (desired - current) * wt), p2);
    // the thigh: turn the heel onto the target
    Quat q;
    Vec3 p3n = row(&m[ch[2]], 3);
    if (shortest_damped(wt, vnorm(vsub(p3n, p1)), vnorm(vsub(t, p1)), &q)) rotate_bones(m, ch, 4, q, p1);
    solve_toe(c, brawl_cext(e), m, ch, k, toe_rel, wt);
}

void brawl_slope_ik(const World *w, const Entity *e, Mat43 *m, u32 nb)
{
    const BrawlExt *x = brawl_cext(e);
    // (a clung fighter, the Dive's victim, keeps the borrowed animation's legs: the probe's hurtboxes, brawl_skel.c thrown_pose)
    if (x->status == 0xCF || x->status == 0xE6 || (x->status >= 0xD6 && x->status <= 0xD8)) return;
    for (int k = 0; k < 2; k++)
        if (x->ik_w[k] > 0.0F) solve_leg(w, e, m, nb, k, x->ik_w[k]);
}
