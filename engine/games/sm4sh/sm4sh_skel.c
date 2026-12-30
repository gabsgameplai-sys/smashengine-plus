// sm4sh_skel.c — the fighter's bones: the local pose (the motion at its frame, blended from the old
// motion) and the joints' world matrices (the model placed at the fighter's position, scaled by its
// size, turned or mirrored to its facing). The jostle box, the hurtboxes, the hitboxes, the grab
// boxes and the shield read them.
//
// Nothing here is read from the game's code (no symbols): the placement is fitted to the Cemu probe's
// hurtbox capsules (claims sm4sh.anim.flip, sm4sh.anim.pose, sm4sh.data.joint-numbers), with
// Ultimate's (engine/games/ultimate/ult_skel.c) as the pattern.
#include <string.h>

#include "sm4sh_anim.h"
#include "sm4sh_fighters.h"
#include "sm4sh_hit.h"
#include "sm4sh_msc.h"
#include "sm4sh_status.h"
#include "sm_wide.h"

// Mat43 rows are the images of the basis (sm_hit.h): the columns of the rotation matrix.
static void quat_rows(const f32 q[4], Vec3 sc, Mat43 *m)
{
    f32 x = q[0], y = q[1], z = q[2], w = q[3];
    f32 r[3][3] = {
        { 1.0F - 2.0F * (y * y + z * z), 2.0F * (x * y + z * w), 2.0F * (x * z - y * w) },
        { 2.0F * (x * y - z * w), 1.0F - 2.0F * (x * x + z * z), 2.0F * (y * z + x * w) },
        { 2.0F * (x * z + y * w), 2.0F * (y * z - x * w), 1.0F - 2.0F * (x * x + y * y) },
    };
    const f32 s[3] = { sc.x, sc.y, sc.z };
    for (int i = 0; i < 3; i++)
        for (int k = 0; k < 3; k++) m->m[i][k] = r[i][k] * s[i];
}

// One motion's pose at a frame with TransN's translation taken out: root motion is in the fighter's
// position (claim sm4sh.anim.pose, as Ultimate's ult_skel.c). Mario's WalkFast shows it: TransN z is
// -0.0926 at frame 0, and the probe's hurtboxes stand on the position, not 0.0926 behind it.
static void motion_pose(const World *w, const Entity *e, s32 motion, f32 frame, BonePose *b)
{
    const Sm4shChar *c = sm4sh_char(w, e);
    const Sm4shMotionDef *m = sm4sh_motion_def(w, e, motion);
    u16 n = c->skel.njoints;
    anim_pose_rest(&c->skel, b);
    if (!m || !m->clip) return;
    anim_pose_apply(world_clip(w, m->clip), frame, b, n);
    // (a floor motion of kinetic type 0xF whose TransN never moves along the floor keeps TransN's y in the pose: Bowser's up smash, AttackHi4,
    // lifts him by TransN y 1.17 .. 20.98 at frames 15 .. 33 with his place on the floor, the hurtboxes up with it, nrm_koopa_smash 396 .. 428;
    // the 2026-12-28 playtest's "he doesn't jump correctly in his up smash". One that moves along it drops the y as before: Cloud's dash
    // attack's 0.14 (meter_cloud_dealt 353), the specials' own kinetics too (Little Mac's SpecialNDash, the Super Jump Punches). Which of the
    // game's switches tells them apart is not read; claim sm4sh.anim.ground-trans-y)
    bool keep_y = false;
    if (e && e->situation == SM_GROUND && sm4sh_cext(e)->kinetic_type == S4KT_MOTION && m->trans_end[0] == 0.0F && m->trans_end[2] == 0.0F) keep_y = true;
    if (c->trans >= 0 && c->trans < (s16)n)
        b[c->trans].t = v3(0.0F, keep_y ? b[c->trans].t.y : 0.0F, 0.0F);
}

// Motions animated turning round (claim sm4sh.anim.turn-motion): placed at the facing the fighter turns
// from, the opposite of its facing (the status turned it as it began).
bool sm4sh_turn_motion(s32 motion) { return motion == S4M_TURN || motion == S4M_TURN_RUN; }

// A special's own turn motion is placed the same way: Dedede's SpecialLwTurn (the Jet Hammer's charge, 0x172, whose init reverses the facing
// on its first tick and whose animation turns him round: the hurtboxes stay on the old side until it ends, sp_dedede_lw_walk 451 .. 468;
// claim sm4sh.dedede.lw-turn-yaw).
static bool special_turn_motion(const World *w, const Entity *e)
{
    const Sm4shChar *c = sm4sh_char(w, e);
    const s32 m = sm4sh_cext(e)->motion;
    // (and Diddy's Monkey Flip cling, SpecialSStick, whose animation holds him turned round on the fighter's back: the hurtboxes 2 ahead of his place,
    // facing on, sp_diddy_s_flip 410 .. 470; with his facing's pose they stood 2 behind and the scratch box with them. Playtest 2026-12-20, S4P-G1)
    return c && m >= 0 && (u32)m < c->nmotions && (c->motions[m].hash == 0xA264DADBu || c->motions[m].hash == 0x93EB41DEu);   // (CRC-32 of
                                                                                                                         // "speciallwturn", "specialsstick")
}

// The item back throws (ItemLightThrowB / B4, the air B / B4: common kinds 0x116, 0x11A, 0x120, 0x124) turn the facing by their script's
// Reverse_Direction at frame 3 while their animation turns the body round: the model stays at the facing they began with (Link's air back smash
// throw lets the bomb go from his hand 10.6 ahead of his new facing at frame 8, sp_link_lw_throw_air_back 370; S4P-G1)
static bool item_back_throw_turned(const Sm4shExt *x)
{
    return (x->motion == 0x116 || x->motion == 0x11A || x->motion == 0x120 || x->motion == 0x124) && x->frame >= 3.0F;
}

s32 sm4sh_model_lr(const World *w, const Entity *e)
{
    const Sm4shExt *x = sm4sh_cext(e);
    return sm4sh_turn_motion(x->motion) || special_turn_motion(w, e) || item_back_throw_turned(x) ? -e->posture.facing : x->yaw_lr;
}

static void qmul(const f32 a[4], const f32 b[4], f32 o[4])
{
    f32 r[4];
    r[3] = a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2];
    r[0] = a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1];
    r[1] = a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0];
    r[2] = a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3];
    memcpy(o, r, sizeof r);
}

static Vec3 qrot(const f32 q[4], Vec3 v)
{
    f32 p[4] = { v.x, v.y, v.z, 0.0F }, c[4] = { -q[0], -q[1], -q[2], q[3] }, t[4];
    qmul(q, p, t);
    qmul(t, c, t);
    return v3(t[0], t[1], t[2]);
}

// A pose placed at the other facing, seen from this one: turned 180 degrees about y (claim
// sm4sh.anim.turn-blend). Smash 4's turn motions spin HipN, below RotN, so the turn is pushed down past
// the root children (RotN): their translation turns, their rotation stays, and their children take the
// turn conjugated into the root child's frame. (Turned at RotN itself, RotN and HipN would both swing
// through the blend: Fox's Turn -> Walk is off by up to 9 units that way.)
static void pose_turn(const Sm4shChar *c, BonePose *b)
{
    const f32 qy[4] = { 0.0F, 1.0F, 0.0F, 0.0F };
    for (u16 j = 0; j < c->skel.njoints; j++) {
        s16 p = c->skel.parent[j];
        if (c->trans >= 0 ? p != c->trans : p >= 0) continue;
        f32 qr[4];
        if (b[j].flags & SM_BONE_QUAT) memcpy(qr, b[j].r, sizeof qr);
        else anim_euler_to_quat(b[j].r, qr);
        anim_quat_normalize(qr);
        b[j].t.x = -b[j].t.x, b[j].t.z = -b[j].t.z;
        f32 cj[4] = { -qr[0], -qr[1], -qr[2], qr[3] }, qc[4];
        qmul(cj, qy, qc);
        qmul(qc, qr, qc);
        for (u16 k = 0; k < c->skel.njoints; k++) {
            if (c->skel.parent[k] != (s16)j) continue;
            f32 q[4];
            if (b[k].flags & SM_BONE_QUAT) memcpy(q, b[k].r, sizeof q);
            else anim_euler_to_quat(b[k].r, q);
            qmul(qc, q, q);
            memcpy(b[k].r, q, sizeof q);
            b[k].flags |= SM_BONE_QUAT;
            b[k].t = qrot(qc, b[k].t);
        }
    }
}

// The motion blend's interpolation (claim sm4sh.motion.blend-slerp): translation and scale linearly,
// rotation by spherical interpolation the shorter way (the probe's hurtboxes through Mario's Wait ->
// WalkSlow fit weights n/6 only with slerp: nlerp is off by up to 0.18 at 1/6, 2/6, 4/6, 5/6 and agrees
// at 1/2).
static void pose_slerp(BonePose *b, const BonePose *t, f32 w, u16 n)
{
    f32 wi = 1.0F - w;
    for (u16 j = 0; j < n; j++) {
        BonePose *p = &b[j];
        const BonePose *q = &t[j];
        p->t = v3((p->t.x * wi) + (q->t.x * w), (p->t.y * wi) + (q->t.y * w), (p->t.z * wi) + (q->t.z * w));
        p->s = v3((p->s.x * wi) + (q->s.x * w), (p->s.y * wi) + (q->s.y * w), (p->s.z * wi) + (q->s.z * w));
        f32 qa[4], qb[4];
        if (p->flags & SM_BONE_QUAT) memcpy(qa, p->r, sizeof qa);
        else anim_euler_to_quat(p->r, qa);
        if (q->flags & SM_BONE_QUAT) memcpy(qb, q->r, sizeof qb);
        else anim_euler_to_quat(q->r, qb);
        anim_quat_normalize(qa);
        anim_quat_normalize(qb);
        f32 d = qa[0] * qb[0] + qa[1] * qb[1] + qa[2] * qb[2] + qa[3] * qb[3];
        if (d < 0.0F) {
            d = -d;
            for (int k = 0; k < 4; k++) qb[k] = -qb[k];
        }
        f32 wa = wi, wb = w;
        if (d < 0.9995F) {
            f32 th = sm4sh_atan2(sm_sqrtf(1.0F - d * d), d), s0, c0, sa, ca, sb, cb;
            sm4sh_sincos(th, &s0, &c0);
            sm4sh_sincos(th * wi, &sa, &ca);
            sm4sh_sincos(th * w, &sb, &cb);
            wa = sa / s0, wb = sb / s0;
        }
        for (int k = 0; k < 4; k++) p->r[k] = qa[k] * wa + qb[k] * wb;
        anim_quat_normalize(p->r);
        p->flags |= SM_BONE_QUAT;
    }
}

// The body's turn (Sm4shExt.body_rot, sys 0xC 6): the first joint under TransN (RotN) turned about the model's x by the angle in degrees, nose
// down for a positive one, about its own place. Fire Bird's rush at 435.26 (the flight 75.26 degrees below ahead) puts the game's boxes and
// hurtboxes where ours stand turned by -75.26 about a point 8.9 above the position, Falco's RotN (8.481 x his size 1.05): claim sm4sh.fox.hi-lean.
static void body_turn(const Sm4shChar *c, BonePose *b, f32 deg)
{
    if (deg == 0.0F || c->trans < 0) return;
    s16 j = -1;
    for (u16 k = 0; k < c->skel.njoints; k++)
        if (c->skel.parent[k] == c->trans && k != (u16)c->trans) {
            j = (s16)k;
            break;
        }
    if (j < 0) return;
    while (deg > 180.0F) deg -= 360.0F;
    while (deg <= -180.0F) deg += 360.0F;
    f32 sn, cs, q[4], qr[4];
    sm4sh_sincos(deg * 0.5F * 0.017453292F, &sn, &cs);
    const f32 qx[4] = { sn, 0.0F, 0.0F, cs };
    if (b[j].flags & SM_BONE_QUAT) memcpy(qr, b[j].r, sizeof qr);
    else anim_euler_to_quat(b[j].r, qr);
    anim_quat_normalize(qr);
    qmul(qx, qr, q);
    memcpy(b[j].r, q, sizeof q);
    b[j].flags |= SM_BONE_QUAT;
}

// R.O.B.'s Arm Rotor (SpecialS 0x157, ground and air): his upper body's joint Waist6N turns about its own x by the turn kept in
// S4_ROBOT_SPIN_FLOAT, in place of the motion's slow 1 degree a frame (sm4sh_msc_sys.c sm4sh_msc_robot_charge; claim sm4sh.robot.arm-rotor-spin)
static void robot_rotor_pose(const Sm4shChar *c, const Sm4shExt *x, BonePose *b)
{
    if (c->spin_joint <= 0 || c->spin_joint >= (s16)c->skel.njoints || x->status != c->msc_first + 5) return;
    const u32 k = (S4_ROBOT_SPIN_FLOAT & 0xFFFFFFu) - 8u;
    f32 sn, cs;
    sm4sh_sincos(x->mw.sf_hi[k] * (0.017453292F * 0.5F), &sn, &cs);
    BonePose *p = &b[c->spin_joint];
    p->r[0] = sn, p->r[1] = 0.0F, p->r[2] = 0.0F, p->r[3] = cs;
    p->flags |= SM_BONE_QUAT;
}

bool sm4sh_pose_local(const World *w, const Entity *e, BonePose *b)
{
    const Sm4shExt *x = sm4sh_cext(e);
    const Sm4shChar *c = sm4sh_char(w, e);
    u16 n = c->skel.njoints;
    if (!n || n > SM_MAX_BONES) return false;
    // a KO's pose; a motion without an animation holds the pose captured when it started (sm4sh_change_motion_ex;
    // claim sm4sh.motion.no-anim-pose), once there is one (a zero scale: nothing captured yet)
    if (x->pose_frozen || (x->motion >= 0 && !sm4sh_motion_animated(w, e, x->motion) && e->pose.bone[0].s.x != 0.0F)) {
        memcpy(b, e->pose.bone, sizeof *b * n);
        return true;
    }
    // a smash's charge: the hold motion's own animation (the *Charge file) at the charge's frame, where the sim keeps the start motion at
    // rate 0 (claim sm4sh.smash.hold-motion: Fox's tail and body drift through AttackS4Charge's 61 frames, Cemu gfx_fox_smash_hold 412 .. 446)
    const s32 hm = e->kind == SM_KIND_FIGHTER ? sm4sh_smash_hold_motion(x->status) : -1;
    if (hm >= 0 && sm4sh_motion_animated(w, e, hm)) motion_pose(w, e, hm, (f32)sm4sh_smash_hold_frame(x), b);
    else motion_pose(w, e, x->motion, x->frame, b);
    // a fall's lean: its second motion (FallF / FallB ...) weighted by the stick it follows (claim
    // sm4sh.anim.fall-lean)
    if (x->lean_motion >= 0 && x->lean_w > 0.0F) {
        BonePose t[SM_MAX_BONES];
        const Sm4shMotionDef *lm = sm4sh_motion_def(w, e, x->lean_motion);
        f32 lf = x->frame;
        if (lm && lm->clip && lm->end > 0.0F)
            while (lf > lm->end) lf -= lm->end;
        motion_pose(w, e, x->lean_motion, lf, t);
        pose_slerp(b, t, x->lean_w > 1.0F ? 1.0F : x->lean_w, n);
    }
    // the motion blend (claim sm4sh.motion.blend): from the old motion's pose frozen at the change
    const Sm4shMotionDef *bm = sm4sh_motion_def(w, e, x->blend_motion);
    if (x->blend_n < x->blend_b && x->blend_motion == S4_BLEND_CAPTURED) {
        // from the pose shown when the change came during an earlier blend (Entity.pose.bone)
        BonePose s[SM_MAX_BONES];
        memcpy(s, e->pose.bone, sizeof(BonePose) * n);
        pose_slerp(s, b, (f32)x->blend_n / (f32)x->blend_b, n);
        memcpy(b, s, sizeof(BonePose) * n);
    } else if (x->blend_n < x->blend_b && bm && bm->clip && !(c->flip && x->blend_lr != x->model_lr)) {
        // (a mirroring fighter's source placed at the other facing is not blended from: its new motion shows its own pose at once. Blended,
        // Mario's Turn -> Wait swung his body round toward the camera and back, the playtest's turn flicker; claim sm4sh.anim.mirror-blend-none)
        BonePose s[SM_MAX_BONES];
        motion_pose(w, e, x->blend_motion, x->blend_frame, s);
        // a source placed at the other facing, for a fighter that turns rather than mirrors
        if (x->blend_lr != x->model_lr) pose_turn(c, s);
        pose_slerp(s, b, (f32)x->blend_n / (f32)x->blend_b, n);
        memcpy(b, s, sizeof(BonePose) * n);
    }
    // the body's turn on the pose as shown, blend and all (sp_falco_hi_air_back 396: the end's first blended pose turned 45 degrees whole)
    if (!x->body_rot_end || w->tick + 1u <= x->body_rot_end) body_turn(c, b, x->body_rot);
    robot_rotor_pose(c, x, b);
    if (x->mw.rl_spin != 0.0F && c->msc_first > 0 && x->status >= c->msc_first + 5 && x->status <= c->msc_first + 9) body_turn(c, b, x->mw.rl_spin);   // (Jigglypuff's Rollout: sm4sh_msc_s4m_roll_spin)
    return true;
}

// The model's placement: the facing (+1 model z along world +x), the fighter's size, the position. A
// fighter that mirrors (fighter_param 296) keeps its model's x side when it faces left; the others turn
// the model 180 degrees about y.
void sm4sh_pose_root(const World *w, const Entity *e, s32 facing, Mat43 *root)
{
    const Sm4shChar *c = sm4sh_char(w, e);
    f32 s = sm4sh_fp(w, e, SM4SH_FP_SIZE), lr = facing < 0 ? -1.0F : 1.0F;
    f32 side = c->flip ? 1.0F : lr;
    memset(root, 0, sizeof *root);
    root->m[0][2] = -side * s;
    root->m[1][1] = s;
    root->m[2][0] = lr * s;
    // a fighter held by an oriented capture link (Flying Slam, Chomp: sm4sh_inhale.c) has the link's axes, whatever its facing
    const Sm4shExt *x = sm4sh_cext(e);
    if (x->linked && (sm4sh_capture_victim(e) || (x->captured && x->status == S4ST_THROWN))) {
        for (int i = 0; i < 3; i++)
            for (int k = 0; k < 3; k++) root->m[i][k] = x->link_rot[i][k] * s;
        root->m[3][0] = e->posture.pos.x + x->link_off.x;
        root->m[3][1] = e->posture.pos.y + x->link_off.y;
        root->m[3][2] = e->posture.pos.z + x->link_off.z;
        return;
    }
    // a status's lean (Drill Rush: sm4sh_msc_s4p_rush_lean): the model's axes turned about the world's z
    if (e->kind == SM_KIND_FIGHTER) {
        const f32 lean = sm4sh_msc_s4p_rush_lean(w, e);
        if (lean != 0.0F) {
            f32 sn, cs;
            sm4sh_sincos(lean * lr * 0.017453292F, &sn, &cs);
            for (int i = 0; i < 3; i++) {
                const f32 ax = root->m[i][0], ay = root->m[i][1];
                root->m[i][0] = ax * cs - ay * sn;
                root->m[i][1] = ax * sn + ay * cs;
            }
        }
    }
    root->m[3][0] = e->posture.pos.x;
    root->m[3][1] = e->posture.pos.y;
    root->m[3][2] = e->posture.pos.z;
}

u32 sm4sh_pose_world_raw(const World *w, const Entity *e, Mat43 *out)
{
    const Sm4shChar *c = sm4sh_char(w, e);
    u16 n = c->skel.njoints;
    BonePose b[SM_MAX_BONES];
    if (!sm4sh_pose_local(w, e, b)) return 0;
    Mat43 root;
    sm4sh_pose_root(w, e, sm4sh_cext(e)->model_lr, &root);
    u16 order[SM_MAX_BONES];
    anim_joint_order(c->skel.parent, n, order);   // parents first (Zero Suit Samus's Paralyzer lists two joints before theirs)
    for (u16 k = 0; k < n; k++) {
        const u16 j = order[k];
        Mat43 l;
        f32 q[4] = { 0.0F, 0.0F, 0.0F, 1.0F };
        if (b[j].flags & SM_BONE_QUAT) memcpy(q, b[j].r, sizeof q);
        else anim_euler_to_quat(b[j].r, q);
        anim_quat_normalize(q);
        quat_rows(q, b[j].s, &l);
        l.m[3][0] = b[j].t.x, l.m[3][1] = b[j].t.y, l.m[3][2] = b[j].t.z;
        s16 p = c->skel.parent[j];
        mat43_mul(&out[j], p < 0 || p >= (s16)n || p == (s16)j ? &root : &out[p], &l);
    }
    // the legs' IK after the animation, on the world matrices (sm4sh_ik.c)
    sm4sh_leg_ik(w, e, out, n);
    return n;
}

void sm4sh_pose_chain(const Skeleton *sk, const BonePose *b, const Mat43 *root, Mat43 *out)
{
    u16 order[1024];
    if (sk->njoints > 1024) return;   // (none is near)
    anim_joint_order(sk->parent, sk->njoints, order);
    for (u16 k = 0; k < sk->njoints; k++) {
        const u16 j = order[k];
        Mat43 l;
        f32 q[4] = { 0.0F, 0.0F, 0.0F, 1.0F };
        if (b[j].flags & SM_BONE_QUAT) memcpy(q, b[j].r, sizeof q);
        else anim_euler_to_quat(b[j].r, q);
        anim_quat_normalize(q);
        quat_rows(q, b[j].s, &l);
        l.m[3][0] = b[j].t.x, l.m[3][1] = b[j].t.y, l.m[3][2] = b[j].t.z;
        s16 p = sk->parent[j];
        mat43_mul(&out[j], p < 0 || p >= (s16)sk->njoints || p == (s16)j ? root : &out[p], &l);
    }
}

void sm4sh_pose_capture(const World *w, Entity *e)
{
    const Sm4shChar *c = sm4sh_char(w, e);
    BonePose b[SM_MAX_BONES];
    if (!c->skel.njoints || c->skel.njoints > SM_MAX_BONES) return;
    memset(b, 0, sizeof *b * c->skel.njoints);   // every byte defined: the pose is sim state
    sm4sh_pose_local(w, e, b);
    memcpy(e->pose.bone, b, sizeof *b * c->skel.njoints);
}

s16 sm4sh_joint_bone(const Sm4shChar *c, s32 joint)
{
    if (joint == 512) return c->joint_std[25];   // (the held item's joint: its boxes ride the hand, RHaveN; claim sm4sh.item.swing-joint)
    if (joint >= 0 && joint < SM4SH_JOINT_STD) return c->joint_std[joint];
    if (joint >= 1000 && joint - 1000 < (s32)c->njoint_extra) return c->joint_extra[joint - 1000];
    return -1;
}

// ref: none (the wide rule is ours, research/ui/weeb_wide.md). The skeleton's neck: Smash 4 names its joints, so the bone called NeckN is
// the neck (every fighter checked has one); a skeleton without it takes the shape rule of sm_wide_find_neck on the rest pose.
void sm4sh_skeleton_find_neck(Sm4shSkeleton *sk)
{
    sk->neck = -1, sk->neck_named = 0;
    const u32 n = sk->nbones < SM_MAX_BONES ? sk->nbones : SM_MAX_BONES;
    for (u32 j = 0; j < n; j++)
        if (!strcmp(sk->bone[j].name, "NeckN")) {
            sk->neck = (s32)j, sk->neck_named = 1;
            return;
        }
    if (!n || n != sk->nbones) return;
    BonePose b[SM_MAX_BONES];
    Mat43 w[SM_MAX_BONES], root;
    f32 y[SM_MAX_BONES];
    memset(&root, 0, sizeof root);
    root.m[0][0] = root.m[1][1] = root.m[2][2] = 1.0F;
    anim_pose_rest(&sk->core, b);
    sm4sh_pose_chain(&sk->core, b, &root, w);
    for (u32 j = 0; j < n; j++) y[j] = w[j].m[3][1];
    sk->neck = sm_wide_find_neck(n, sk->parent, NULL, y);
}

// --- the wide rule (sm_wide.h) ---------------------------------------------------------------------------------

void sm4sh_wide_begin(const World *w, const Entity *e, const Mat43 *raw, u32 n, const Mat43 *root, S4Wide *out)
{
    out->on = 0;
    const f32 k = sm_wide_k_of(w->rules.wide);
    if (k == 1.0F || e->kind != SM_KIND_FIGHTER || n > SM_MAX_BONES) return;
    const Sm4shChar *c = sm4sh_char(w, e);
    if (!c || c->neck < 0 || (u32)c->neck >= n) return;
    out->on = 1;
    out->k = k;
    out->ox = root->m[3][0], out->oz = root->m[3][2];
    out->sx = sm_wide_shift(k, out->ox, raw[c->neck].m[3][0]);
    out->sz = sm_wide_shift(k, out->oz, raw[c->neck].m[3][2]);
    sm_wide_head_mask(n, c->skel.parent, NULL, c->neck, out->head);
}

void sm4sh_wide_mats(const S4Wide *wd, Mat43 *m, u32 n)
{
    if (!wd->on) return;
    for (u32 j = 0; j < n; j++) {
        if (wd->head[j]) sm_wide_mat43_head(&m[j], wd->sx, wd->sz);
        else sm_wide_mat43_body(&m[j], wd->k, wd->ox, wd->oz);
    }
}

void sm4sh_wide_point(const S4Wide *wd, s32 bone, Vec3 *p)
{
    if (!wd->on) return;
    if (bone >= 0 && bone < SM_MAX_BONES && wd->head[bone]) {
        p->x += wd->sx, p->z += wd->sz;
        return;
    }
    p->x = sm_wide_px(wd->k, wd->ox, p->x);
    p->z = sm_wide_px(wd->k, wd->oz, p->z);
}

u32 sm4sh_pose_world(const World *w, const Entity *e, Mat43 *out)
{
    const u32 n = sm4sh_pose_world_raw(w, e, out);
    if (!n || e->kind != SM_KIND_FIGHTER || sm_wide_k_of(w->rules.wide) == 1.0F) return n;
    Mat43 root;
    sm4sh_pose_root(w, e, sm4sh_cext(e)->model_lr, &root);
    S4Wide wd;
    sm4sh_wide_begin(w, e, out, n, &root, &wd);
    sm4sh_wide_mats(&wd, out, n);
    return n;
}

f32 sm4sh_wide_hit_mul(const World *w)
{
    const f32 k = sm_wide_k_of(w->rules.wide);
    return k == 1.0F ? 1.0F : sm_wide_radius(k, 1.0F);
}

f32 sm4sh_wide_hurt_mul(const World *w, const Entity *vic, const Hurtbox *hu)
{
    const f32 k = sm_wide_k_of(w->rules.wide);
    if (k == 1.0F || vic->kind != SM_KIND_FIGHTER) return 1.0F;
    const Sm4shChar *c = sm4sh_char(w, vic);
    if (!c || c->neck < 0) return sm_wide_radius(k, 1.0F);
    for (s32 a = hu->bone, g = 0; a >= 0 && g < c->skel.njoints; a = c->skel.parent[a], g++)
        if (a == c->neck) return 1.0F;   // (the head's hurt capsules keep their shape: their joints are only carried)
    return sm_wide_radius(k, 1.0F);
}
