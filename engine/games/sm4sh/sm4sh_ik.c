// sm4sh_ik.c — the legs' IK: which legs (the expression scripts' SLOPE / Slope_Full), how much, and the
// two-bone solve that turns a grounded leg so its ankle reaches the floor.
//
// The chains are model.ik's (claim sm4sh.anim.leg-ik: "CRIK", two chains of thigh, knee, ankle, toe with
// two weights). Expression scripts switch the legs (claim sm4sh.anim.slope): SLOPE(status) at once,
// Slope_Full(status, frames) blending a leg whose bit changes over `frames`; bit 2 the left leg, 4 the
// right, as Ultimate's slope! (engine/games/ultimate/ult_ik.c, whose solver this is: the Smash 4 one isn't
// read, the traces fit it). Every tick, after the animation built the joints' world matrices, each leg
// that is on runs toward its ankle moved onto the floor (0.01 below the animated ankle on Final
// Destination): the knee bends toward the target distance, the thigh turns the ankle toward it, each by
// its weight times the leg's slope weight. A leg turning off over frames holds its ankle where it was
// last shown instead, less each frame (claim sm4sh.anim.slope-fade).
#include "sm4sh_hit.h"
#include "sm4sh_status.h"

enum { SLOPE_L = 2, SLOPE_R = 4 };

void sm4sh_slope_cmd(Entity *e, u32 status, s32 frames)
{
    Sm4shExt *x = sm4sh_ext(e);
    x->slope_next = (u8)status;
    x->slope_next_frames = (u8)(frames < 0 ? 0 : frames > 120 ? 120 : frames);
    x->slope_cmd = 1;
}

void sm4sh_slope_off(Entity *e)
{
    Sm4shExt *x = sm4sh_ext(e);
    x->slope = x->slope_next = 0;
    x->slope_next_frames = x->slope_cmd = 0;
    x->slope_left[0] = x->slope_left[1] = x->slope_total[0] = x->slope_total[1] = 0;
}

// The command is taken once a tick (after the status's main): a leg whose bit changed starts its blend
// (n frames, the first counted at once), and the blends count down. Airborne, nothing blends.
void sm4sh_slope_update(World *w, Entity *e)
{
    (void)w;
    Sm4shExt *x = sm4sh_ext(e);
    if (x->slope_cmd) {
        u8 changed = (u8)(x->slope ^ x->slope_next);
        for (int k = 0; k < 2; k++)
            if (changed & (k ? SLOPE_R : SLOPE_L)) x->slope_left[k] = x->slope_total[k] = (s8)x->slope_next_frames;
        // a leg turning off holds its ankle where the last placement showed it (claim sm4sh.anim.slope-fade)
        for (int k = 0; k < 2; k++)
            if (changed & ~x->slope_next & (k ? SLOPE_R : SLOPE_L)) x->ankle_hold[k] = x->ankle_shown[k];

        x->slope = x->slope_next;
        x->slope_cmd = 0;
    }
    for (int k = 0; k < 2; k++)
        if (x->slope_left[k] > 0 && --x->slope_left[k] <= 0) x->slope_total[k] = 0;
    if (e->situation != SM_GROUND) {
        x->slope_left[0] = x->slope_left[1] = 0;
        x->slope_total[0] = x->slope_total[1] = 0;
    }
}

// The leg's weight: 1 on, 0 off, and while a blend runs its progress, 1 - left / total, whichever way it
// goes.
static f32 leg_weight(const Entity *e, int k)
{
    const Sm4shExt *x = sm4sh_cext(e);
    if (e->situation != SM_GROUND) return 0.0F;
    if (x->slope_total[k] > 0) {
        f32 u = (f32)x->slope_left[k] / (f32)x->slope_total[k];
        return 1.0F - u;
    }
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
    return sm4sh_atan2(s2 > 0.0F ? sm_sqrtf(s2) : 0.0F, c);
}

typedef struct Quat { f32 x, y, z, w; } Quat;

static Quat q_axis_angle(Vec3 unit_axis, f32 a)
{
    f32 s, c;
    sm4sh_sincos(a * 0.5F, &s, &c);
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

static void solve_leg(Mat43 *m, u32 nb, const Sm4shLegIk *L, Vec3 target, f32 wt)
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
    // the knee: the angle between thigh and shin for the ankle to be as far from the hip as the target
    f32 d = vlen(v3_sub(target, h));
    if (d >= a + b) d = a + b;
    else if (d < sm_absf(b - a)) d = sm_absf(b - a);
    f32 cd = ((d * d - a * a) - b * b) / ((a + a) * b);
    f32 bend = acos_f(cd) - acos_f(c);
    Vec3 hinge = vnorm(vcross(un, vn));
    // the thigh: from the ankle after the whole bend onto the target, unless they nearly agree
    Vec3 f_full = v3_add(k, q_rot(q_axis_angle(hinge, bend), v3_sub(f, k)));
    Vec3 p = vnorm(v3_sub(f_full, h)), q = vnorm(v3_sub(target, h));
    f32 dp = vdot(p, q);
    // each joint turns by its weight of its whole angle, the knee first
    turn(m, nb, L->sub[1], L->nsub[1], q_axis_angle(hinge, bend * L->weight[1] * wt), k);
    if (dp > 0.99999F) return;
    Vec3 axis = vcross(p, q);
    f32 sn = vlen(axis);
    if (!(sn > 0.0F)) return;
    f32 aim = sm4sh_atan2(sn, dp);
    turn(m, nb, L->sub[0], L->nsub[0], q_axis_angle(vmul(axis, 1.0F / sn), aim * L->weight[0] * wt), h);
}

void sm4sh_leg_ik(const World *w, const Entity *e, Mat43 *m, u32 nb)
{
    const Sm4shChar *c = sm4sh_char(w, e);
    for (int k = 0; k < 2; k++) {
        const Sm4shLegIk *L = &c->leg_ik[k];
        if (L->joint[0] < 0 || L->joint[2] < 0 || (u32)L->joint[2] >= nb) continue;
        f32 wt = leg_weight(e, k);
        const Sm4shExt *x = sm4sh_cext(e);
        bool fading_out = x->slope_total[k] > 0 && !(x->slope & (k ? SLOPE_R : SLOPE_L));
        if (fading_out) {
            // a leg turning off over frames: its ankle held where it was last shown, by the frames left
            // (claim sm4sh.anim.slope-fade: Mario's forward smash out of RunBrake, SLOPE(6) then
            // Slope_Full(0, 3), matches the probe's leg capsules to 1e-3 on both fade ticks)
            f32 hw = (f32)x->slope_left[k] / (f32)x->slope_total[k];
            if (hw > 0.0F && e->situation == SM_GROUND) solve_leg(m, nb, L, x->ankle_hold[k], hw);
            continue;
        }
        if (!(wt > 0.0F)) continue;
        Vec3 f = row(&m[L->joint[2]], 3);
        // the floor under the fighter: its position stands 0.01 above it (claim sm4sh.stage.standing-y)
        solve_leg(m, nb, L, v3(f.x, f.y - kSm4shGame.env.floor_offset, f.z), wt);
    }
}
