// ult_hitdir.h — the frame the game gives a hit's effect (SYS_HIT_CUT and its shock, SYS_HIT_NORMAL_SHOCK, the sting, hammer and scythe sets ...),
// kept apart as plain math so a test can check it on synthetic vectors (engine/games/ultimate/tests/hit_dir.c). Presentation only (libm).
//
// ref: main 13.0.2 sub_3fc9b0 (the hit-effect request's rotation, called from the hit-effect function sub_3fb290 for those attrs; claim ult.vfx.hit-dir):
//  - with no attack reference joint (AttackModule::set_attack_reference_joint_id never called in the status, axis 0 = ATTACK_DIRECTION_NONE) the
//    rotation is (0, -pi/2 lr, -a lr): the effect's z axis along the hitbox's angle a (361 -> 0), mirrored by the hit's side lr;
//  - with one: D = normalize(lerp(A, C, t)), A the joint's axis named by axis 0 (signed), C = normalize(contact - P) where P is the joint's world
//    position with x replaced by the attacker's x ((lr, 0, 0) when shorter than 0.001), t = battle_object.prc 0x239cfe6de5 (0.4). Unless the
//    victim stands on a passable floor, a D more than attack_direction_max_down_angle (105; _sting 135) from straight up is laid at that angle
//    (x = sign(U.x) cos(m - 90), y = -sin(m - 90), z kept) and U becomes D x V. The frame is X = U x D, Y = D x X, Z = D (rows normalized,
//    as the game does), read back as Euler angles for R = Rz Ry Rx; X == 0 takes U = (lr, 0, 0) (or (0, 0, 1) when lr is 0).
//    U, V are the joint's axes named by axis 1 / 2 ((0, 1, 0) for NONE).
#ifndef ULT_HITDIR_H
#define ULT_HITDIR_H

#include <math.h>
#include <stdbool.h>

typedef struct UltHitDirIn {
    bool ref;            // an attack reference joint is set (axis 0 not NONE) and its axes below are valid
    float a[3], u[3], v[3];   // the joint's world axes named by axis 0, 1, 2 (signed; unnormalized is fine)
    float ref_pos[3];    // the joint's world position
    float atk_x;         // the attacker's position x (replaces ref_pos's x)
    float contact[3];    // the hit's contact point
    float lr;            // the attacker's facing (+1 right), for the degenerate cases
    float side;          // the hit's side (the game's f2: -1 for a hit sending to the right, +1 to the left)
    float angle_deg;     // the hitbox's angle as the game stores it (361: Sakurai, taken as 0)
    float t;             // battle_object.prc 0x239cfe6de5 (0.4)
    float max_down_deg;  // attack_direction_max_down_angle (105) or its _sting value (135)
    bool passable;       // the victim stands on a passable floor: no clamp
} UltHitDirIn;

static inline void ult_hitdir_cross(const float a[3], const float b[3], float o[3])
{
    float x = a[1] * b[2] - a[2] * b[1], y = a[2] * b[0] - a[0] * b[2], z = a[0] * b[1] - a[1] * b[0];
    o[0] = x, o[1] = y, o[2] = z;
}

static inline void ult_hitdir_norm(float v[3])
{
    float l = v[0] * v[0] + v[1] * v[1] + v[2] * v[2];
    if (l > 0.0F) {
        l = 1.0F / sqrtf(l);
        v[0] *= l, v[1] *= l, v[2] *= l;
    }
}

// The request's rotation (x, y, z radians; R = Rz(z) Ry(y) Rx(x)).
static inline void ult_hitdir_rot(const UltHitDirIn *in, float out[3])
{
    const float pi2 = 1.5707964F;
    float ang = in->angle_deg == 361.0F ? 0.0F : in->angle_deg * 0.017453292F;
    out[0] = 0.0F, out[1] = in->side * -pi2, out[2] = -ang * in->side;
    if (!in->ref) return;
    float c[3] = { in->contact[0] - in->atk_x, in->contact[1] - in->ref_pos[1], in->contact[2] - in->ref_pos[2] };
    if (sqrtf(c[0] * c[0] + c[1] * c[1] + c[2] * c[2]) > 0.001F) ult_hitdir_norm(c);
    else c[0] = in->lr, c[1] = c[2] = 0.0F;
    float d[3], u[3] = { in->u[0], in->u[1], in->u[2] };
    for (int k = 0; k < 3; k++) d[k] = in->a[k] + (c[k] - in->a[k]) * in->t;
    ult_hitdir_norm(d);
    if (!in->passable) {
        float m = in->max_down_deg * 0.017453292F;
        if (atan2f(fabsf(d[0]), d[1]) >= m) {
            float s = m + -pi2, sg = in->u[0] >= 0.0F ? 1.0F : -1.0F;
            d[0] = sg * cosf(s), d[1] = -sinf(s);   // (z kept, not normalized again: the game's)
            ult_hitdir_cross(d, in->v, u);
        }
    }
    float x[3], y[3];
    ult_hitdir_cross(u, d, x);
    if (x[0] == 0.0F && x[1] == 0.0F && x[2] == 0.0F) {
        const float f[3] = { in->lr != 0.0F ? in->lr : 0.0F, 0.0F, in->lr != 0.0F ? 0.0F : 1.0F };
        ult_hitdir_cross(f, d, x);
    }
    ult_hitdir_cross(d, x, y);
    float r0[3] = { x[0], y[0], d[0] }, r1[3] = { x[1], y[1], d[1] }, r2[3] = { x[2], y[2], d[2] };
    ult_hitdir_norm(r0), ult_hitdir_norm(r1), ult_hitdir_norm(r2);
    float cy = sqrtf(r0[0] * r0[0] + r1[0] * r1[0]);
    if (cy > 0.0001F) {
        out[0] = atan2f(r2[1], r2[2]);
        out[1] = atan2f(-r2[0], cy);
        out[2] = atan2f(r1[0], r0[0]);
    } else {
        out[0] = atan2f(-r1[2], r1[1]);
        out[1] = atan2f(-r2[0], cy);
        out[2] = 0.0F;
    }
}

// The hit's side (the game's f2) from the launch and the hitbox angle: the launch's x sign, turned back for an angle whose x points backward
// (cos < 0: 180 sends toward the attacker); a vertical angle or no launch falls back to the attacker's facing (-lr).
static inline float ult_hitdir_side(float launch_x, float angle_deg, float lr)
{
    float a = angle_deg >= 361.0F ? 0.0F : angle_deg, c = cosf(a * 0.017453292F);
    if (launch_x == 0.0F || fabsf(c) < 1e-3F) return lr >= 0.0F ? -1.0F : 1.0F;
    float s = (launch_x > 0.0F ? 1.0F : -1.0F) * (c > 0.0F ? 1.0F : -1.0F);
    return -s;
}

#endif
