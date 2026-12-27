// melee_skel.c — see melee_skel.h.
#include "melee_skel.h"
#include "melee_anim.h"

#include "melee_math.h"
#include "sm_wide.h"

// --- rest pose and animation -------------------------------------------------------------------

static void set_rest(const Skeleton *sk, BonePose *p, u16 j)
{
    p->t = sk->rest_translate[j];
    p->s = sk->rest_scale[j];
    p->r[0] = sk->rest_rotate[j].x;
    p->r[1] = sk->rest_rotate[j].y;
    p->r[2] = sk->rest_rotate[j].z;
    p->r[3] = 0.0F;
    p->flags &= ~(u32)SM_BONE_QUAT;
}

void mskel_init(const MeleeSkelInfo *si, BonePose *b)
{
    const Skeleton *sk = si->skel;
    for (u16 j = 0; j < sk->njoints; j++) {
        b[j].flags = (sk->flags && (sk->flags[j] & MELEE_JOBJ_CLASSICAL_SCALE)) ? MELEE_BONE_CLASSICAL : 0;
        set_rest(sk, &b[j], j);
    }
}

// ref: ftanim.c:ftAnim_8006FA58 (lb_8000B4FC per joint; for ftData.x8->x10, lb_8000B5DC then
// ftCommon_8007F6A4, i.e. rest rotation and translation with scale 1/model_scaling)
void mskel_reset(const MeleeSkelInfo *si, BonePose *b)
{
    const Skeleton *sk = si->skel;
    for (u16 j = 1; j < sk->njoints; j++) {
        if (b[j].flags & MELEE_BONE_DYN) {
            // lb_8000B6A4 / lb_8000B760: a dynamics joint keeps its rotation
            b[j].t = sk->rest_translate[j];
            if (j != si->inv_scale_joint) b[j].s = sk->rest_scale[j];
            continue;
        }
        set_rest(sk, &b[j], j);
        if (j == si->inv_scale_joint) {
            f32 v = 1.0F / si->model_scaling;
            b[j].s = v3(v, v, v);
        }
    }
}

// The joint a track drives: its own, or for a parts clip the fighter's joint of that part (-1: none).
static s32 track_joint(const MeleeAnimPlayer *p, const AnimTrack *tr, const Skeleton *sk, const s16 *part_joint)
{
    if (!p->parts) return tr->joint;
    u16 part = tr->joint & (u16)~MELEE_TRACK_ROT_DROP;
    if (!part_joint || part >= 0x36) return -1;   // MELEE_PARTS (melee_hit.h)
    s32 j = part_joint[part];
    if (j < 0 || (sk && j >= sk->njoints)) return -1;
    if (tr->joint & MELEE_TRACK_ROT_DROP) {
        // ref: ftanim.c:ftAnim_8006F628 / lbAnim_8001E7E8: only the full joints take these
        bool full = false;
        for (u32 k = 0; k < sizeof kMeleeFullParts; k++) full |= part_joint[kMeleeFullParts[k]] == j;
        if (!full) return -1;
    }
    return j;
}

bool mskel_drives(const MeleeAnimPlayer *p, const Clip *c, u16 joint, const s16 *part_joint)
{
    for (u16 i = 0; c && i < c->ntracks; i++)
        if (track_joint(p, &c->tracks[i], NULL, part_joint) == (s32)joint) return true;
    return false;
}

void mskel_attach(MeleeAnimPlayer *p, BonePose *b, const Skeleton *sk, ClipId id, const Clip *c, f32 frame,
                  f32 rate, bool force_loop, bool parts, const s16 *part_joint)
{
    p->clip = id;
    p->parts = parts ? 1 : 0;
    p->active = c && c->ntracks > 0;
    p->frame = frame;
    p->rate = rate;
    p->end = c ? c->length : 0.0F;
    p->first_play = 1;
    p->no_anim = 0;
    p->loop = (c && c->loops) || force_loop;
    p->classical = 0;
    if (!p->active) return;
    // lbAnim_8001E6D8: a joint that gets an AObj takes FigaTree.type bit 0 as its scale mode.
    p->classical = (c->game_flags & 1) != 0;
    for (u16 i = 0; i < c->ntracks; i++) {
        s32 j = track_joint(p, &c->tracks[i], sk, part_joint);
        if (j < 0) continue;
        BonePose *bp = &b[j];
        if (bp->flags & MELEE_BONE_DYN) continue;   // no AObj on a dynamics joint (flags_b0)
        if (p->classical) bp->flags |= MELEE_BONE_CLASSICAL;
        else bp->flags &= ~(u32)MELEE_BONE_CLASSICAL;
    }
}

static void write_channel(BonePose *bp, u8 ch, f32 v)
{
    switch (ch) {
    case SM_CH_ROT_X: bp->r[0] = v; break;
    case SM_CH_ROT_Y: bp->r[1] = v; break;
    case SM_CH_ROT_Z: bp->r[2] = v; break;
    case SM_CH_TRA_X: bp->t.x = v; break;
    case SM_CH_TRA_Y: bp->t.y = v; break;
    case SM_CH_TRA_Z: bp->t.z = v; break;
    // ref: jobj.c:JObjUpdateFunc clamps scale magnitudes below 1e-3 to +1e-3
    case SM_CH_SCA_X: bp->s.x = sm_absf(v) < 1e-3F ? 1e-3F : v; break;
    case SM_CH_SCA_Y: bp->s.y = sm_absf(v) < 1e-3F ? 1e-3F : v; break;
    case SM_CH_SCA_Z: bp->s.z = sm_absf(v) < 1e-3F ? 1e-3F : v; break;
    default: break;
    }
}

// ref: aobj.c:HSD_AObjInterpretAnim (with fmodf's exact remainder for the wrap)
void mskel_step(MeleeAnimPlayer *p, const Clip *c, BonePose *b, const s16 *part_joint)
{
    if (!p->active || p->no_anim) return;
    if (p->first_play) p->first_play = 0;
    else p->frame += p->rate;
    if (p->loop && p->end <= p->frame) {
        if (0.0F < p->end) {
            while (p->frame >= p->end) p->frame -= p->end;
        } else {
            p->frame = p->end;
        }
    }
    for (u16 i = 0; i < c->ntracks; i++) {
        const AnimTrack *tr = &c->tracks[i];
        s32 j = track_joint(p, tr, NULL, part_joint);
        if (j < 0 || (b[j].flags & MELEE_BONE_DYN)) continue;
        write_channel(&b[j], tr->channel, anim_track_eval(tr, p->frame));
    }
    if (!p->loop && p->end <= p->frame) p->no_anim = 1;
}

void mskel_resample(const MeleeAnimPlayer *p, const Clip *c, BonePose *b, const s16 *part_joint, const u8 *mask, u16 njoints)
{
    if (!p->active || !c) return;
    for (u16 i = 0; i < c->ntracks; i++) {
        const AnimTrack *tr = &c->tracks[i];
        s32 j = track_joint(p, tr, NULL, part_joint);
        if (j < 0 || j >= njoints || !mask[j] || (b[j].flags & MELEE_BONE_DYN)) continue;
        write_channel(&b[j], tr->channel, anim_track_eval(tr, p->frame));
    }
}

// --- blending ----------------------------------------------------------------------------------

// ref: quatlib.c:EulerToQuat
static void euler_to_quat(const f32 *e, f32 *q)
{
    f32 cx = melee_cosf(0.5F * e[0]), cy = melee_cosf(0.5F * e[1]), cz = melee_cosf(0.5F * e[2]);
    f32 sx = melee_sinf(0.5F * e[0]), sy = melee_sinf(0.5F * e[1]), sz = melee_sinf(0.5F * e[2]);
    f32 ss = sy * sz, cc = cy * cz;
    q[3] = cx * cc + sx * ss;
    q[0] = sx * cc - cx * ss;
    q[1] = cz * (cx * sy) + sz * (sx * cy);
    q[2] = sz * (cx * cy) - cz * (sx * sy);
}

// ref: quatlib.c:HSD_QuatLib_8037EF28 (slerp p -> q by t)
static void slerp(const f32 *p, const f32 *q, f32 *out, f32 t)
{
    f32 cosom = p[0] * q[0] + p[1] * q[1] + p[2] * q[2] + p[3] * q[3];
    f32 sp, sq;
    if ((1.0F + cosom) > 1e-10F) {
        if ((1.0F - cosom) > 1e-10F) {
            f32 theta = melee_acosf(cosom);
            f32 sinom = melee_sinf(theta);
            sp = melee_sinf((1.0F - t) * theta) / sinom;
            sq = melee_sinf(t * theta) / sinom;
        } else {
            sq = t;
            sp = 1.0F - t;
        }
        for (int i = 0; i < 4; i++) out[i] = sp * p[i] + sq * q[i];
        return;
    }
    f32 t2 = t < 0.5F ? 2.0F * t : 2.0F * (t - 0.5F);
    sp = melee_sinf((f32)(MELEE_PI_2 * (1.0F - t2)));
    sq = melee_sinf((f32)(MELEE_PI_2 * t2));
    for (int i = 0; i < 4; i++) out[i] = sp * p[i] + sq * q[i];
}

// ref: lb_00B0.c:lb_8000C490(j1 = t, j2 = b, out = b, w, winv)
static void blend_joint(BonePose *b, const BonePose *t, f32 w, f32 winv)
{
    b->t.x = (t->t.x * w) + (b->t.x * winv);
    b->t.y = (t->t.y * w) + (b->t.y * winv);
    b->t.z = (t->t.z * w) + (b->t.z * winv);
    b->s.x = (t->s.x * w) + (b->s.x * winv);
    b->s.y = (t->s.y * w) + (b->s.y * winv);
    b->s.z = (t->s.z * w) + (b->s.z * winv);
    bool q1 = t->flags & SM_BONE_QUAT, q2 = b->flags & SM_BONE_QUAT;
    if (!q1 && !q2) {
        f32 dx = t->r[0] - b->r[0], dy = t->r[1] - b->r[1], dz = t->r[2] - b->r[2];
        if (sm_absf(dx) <= 0.0001F && sm_absf(dy) <= 0.0001F && sm_absf(dz) <= 0.0001F) {
            for (int i = 0; i < 4; i++) b->r[i] = t->r[i];
            b->flags &= ~(u32)SM_BONE_QUAT;
            return;
        }
    }
    f32 qa[4], qb[4];
    if (q1) for (int i = 0; i < 4; i++) qa[i] = t->r[i];
    else euler_to_quat(t->r, qa);
    if (q2) for (int i = 0; i < 4; i++) qb[i] = b->r[i];
    else euler_to_quat(b->r, qb);
    f32 sums = 0.0F, difs = 0.0F;
    f32 s[4], d[4];
    for (int i = 0; i < 4; i++) {
        s[i] = (qa[i] + qb[i]) * (qa[i] + qb[i]);
        d[i] = (qa[i] - qb[i]) * (qa[i] - qb[i]);
    }
    sums = s[0] + s[1] + s[2] + s[3];
    difs = d[0] + d[1] + d[2] + d[3];
    if (difs > sums)
        for (int i = 0; i < 4; i++) qb[i] = -qb[i];
    slerp(qa, qb, b->r, winv);
    b->flags |= SM_BONE_QUAT;
}

static void copy_joint(BonePose *b, const BonePose *t)
{
    b->t = t->t;
    b->s = t->s;
    for (int i = 0; i < 4; i++) b->r[i] = t->r[i];
    b->flags = (b->flags & ~(u32)SM_BONE_QUAT) | (t->flags & SM_BONE_QUAT);
}

void mskel_blend(const MeleeSkelInfo *si, BonePose *b, const BonePose *t, f32 w, f32 winv)
{
    for (u16 j = 1; j < si->skel->njoints; j++) {
        if (b[j].flags & MELEE_BONE_DYN) continue;
        if (j == si->transn || j == si->transn2) copy_joint(&b[j], &t[j]);
        else blend_joint(&b[j], &t[j], w, winv);
    }
}

void mskel_copy(const MeleeSkelInfo *si, BonePose *b, const BonePose *t)
{
    for (u16 j = 1; j < si->skel->njoints; j++)
        if (!(b[j].flags & MELEE_BONE_DYN)) copy_joint(&b[j], &t[j]);
}

// A joint of a pose tree (HSD_Joint): rotation Euler, no flags.
static BonePose pose_joint(Vec3 t, Vec3 r, Vec3 s)
{
    BonePose p = { .t = t, .s = s, .r = { r.x, r.y, r.z, 0.0F }, .flags = 0 };
    return p;
}

void mskel_set_pose(const MeleeSkelInfo *si, BonePose *b, u16 first, u16 n, const Vec3 *t, const Vec3 *r,
                    const Vec3 *s)
{
    for (u16 k = 0; k < n; k++) {
        u16 j = (u16)(first + k);
        if (j >= si->skel->njoints) break;
        bool inv = j == si->inv_scale_joint;
        if (b[j].flags & MELEE_BONE_DYN) {
            b[j].t = t[k];                       // lb_8000B6A4 / lb_8000B760
            if (!inv) b[j].s = s[k];
            continue;
        }
        b[j].t = t[k];                           // lb_8000B4FC / lb_8000B5DC
        b[j].r[0] = r[k].x;
        b[j].r[1] = r[k].y;
        b[j].r[2] = r[k].z;
        b[j].r[3] = 0.0F;
        b[j].flags &= ~(u32)SM_BONE_QUAT;
        if (inv) {
            f32 v = 1.0F / si->model_scaling;    // ftCommon_8007F6A4
            b[j].s = v3(v, v, v);
        } else {
            b[j].s = s[k];
        }
    }
}

void mskel_blend_pose(const MeleeSkelInfo *si, BonePose *b, u16 first, u16 n, const Vec3 *t, const Vec3 *r,
                      const Vec3 *s, f32 w, f32 winv)
{
    for (u16 k = 0; k < n; k++) {
        u16 j = (u16)(first + k);
        if (j >= si->skel->njoints) break;
        if (b[j].flags & MELEE_BONE_DYN) continue;
        BonePose pj = pose_joint(t[k], r[k], s[k]);
        if (j == si->transn || j == si->transn2) {
            // lb_8000B4FC
            b[j].t = pj.t;
            b[j].s = pj.s;
            for (int i = 0; i < 4; i++) b[j].r[i] = pj.r[i];
            b[j].flags &= ~(u32)SM_BONE_QUAT;
        } else {
            blend_joint(&b[j], &pj, w, winv);   // lb_8000C868: the same blend from an HSD_Joint
        }
    }
}

// --- matrices ----------------------------------------------------------------------------------

typedef f32 Mtx34[3][4];

// ref: dolphin mtx.c:C_MTXConcat
static void mtx_concat(const Mtx34 a, const Mtx34 b, Mtx34 ab)
{
    Mtx34 m;
    for (int r = 0; r < 3; r++) {
        for (int c = 0; c < 4; c++) {
            f32 v = a[r][0] * b[0][c] + a[r][1] * b[1][c] + a[r][2] * b[2][c];
            m[r][c] = c == 3 ? v + a[r][3] : v;
        }
    }
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 4; c++) ab[r][c] = m[r][c];
}

static void mtx_scale(Mtx34 m, f32 x, f32 y, f32 z)
{
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 4; c++) m[r][c] = 0.0F;
    m[0][0] = x;
    m[1][1] = y;
    m[2][2] = z;
}

// ref: dolphin mtx.c:C_MTXQuat (the game uses the paired-single PSMTXQuat)
static void mtx_quat(Mtx34 m, const f32 *q)
{
    f32 s = 2.0F / ((q[0] * q[0]) + (q[1] * q[1]) + (q[2] * q[2]) + (q[3] * q[3]));
    f32 xs = q[0] * s, ys = q[1] * s, zs = q[2] * s;
    f32 wx = q[3] * xs, wy = q[3] * ys, wz = q[3] * zs;
    f32 xx = q[0] * xs, xy = q[0] * ys, xz = q[0] * zs;
    f32 yy = q[1] * ys, yz = q[1] * zs, zz = q[2] * zs;
    m[0][0] = 1.0F - (yy + zz); m[0][1] = xy - wz; m[0][2] = xz + wy; m[0][3] = 0.0F;
    m[1][0] = xy + wz; m[1][1] = 1.0F - (xx + zz); m[1][2] = yz - wx; m[1][3] = 0.0F;
    m[2][0] = xz - wy; m[2][1] = yz + wx; m[2][2] = 1.0F - (xx + yy); m[2][3] = 0.0F;
}

// ref: mtx.c:HSD_MtxSRT (pscl: the parent's accumulated scale for non-classical joints)
static void mtx_srt(Mtx34 m, Vec3 s, const f32 *r, Vec3 t, const Vec3 *pscl)
{
    f32 sinX = melee_sinf(r[0]), cosX = melee_cosf(r[0]);
    f32 sinY = melee_sinf(r[1]), cosY = melee_cosf(r[1]);
    f32 sinZ = melee_sinf(r[2]), cosZ = melee_cosf(r[2]);
    f32 x2 = s.x, x1 = s.x, x0 = s.x, y2 = s.y, y1 = s.y, y0 = s.y, z2 = s.z, z1 = s.z, z0 = s.z;
    if (pscl) {
        f32 i1 = 1.0F / pscl->x, i2 = 1.0F / pscl->y, i3 = 1.0F / pscl->z;
        y2 *= pscl->y * i1;
        z2 *= pscl->z * i1;
        x1 *= pscl->x * i2;
        z1 *= pscl->z * i2;
        x0 *= pscl->x * i3;
        y0 *= pscl->y * i3;
    }
    m[0][0] = cosZ * (x2 * cosY);
    m[1][0] = sinZ * (x1 * cosY);
    m[2][0] = -x0 * sinY;
    m[0][1] = y2 * ((cosZ * (sinX * sinY)) - (cosX * sinZ));
    m[1][1] = y1 * ((sinZ * (sinX * sinY)) + (cosX * cosZ));
    m[2][1] = cosY * (y0 * sinX);
    m[0][2] = z2 * ((cosZ * (cosX * sinY)) + (sinX * sinZ));
    m[1][2] = z1 * ((sinZ * (cosX * sinY)) - (sinX * cosZ));
    m[2][2] = cosY * (z0 * cosX);
    m[0][3] = t.x;
    m[1][3] = t.y;
    m[2][3] = t.z;
}

// ref: mtx.c:HSD_MtxSRTQuat
static void mtx_srt_quat(Mtx34 m, Vec3 s, const f32 *q, Vec3 t, const Vec3 *pscl)
{
    Mtx34 tmp;
    mtx_scale(m, s.x, s.y, s.z);
    if (pscl) {
        mtx_scale(tmp, pscl->x, pscl->y, pscl->z);
        mtx_concat(tmp, m, m);
    }
    mtx_quat(tmp, q);
    mtx_concat(tmp, m, m);
    if (pscl) {
        mtx_scale(tmp, 1.0F / pscl->x, 1.0F / pscl->y, 1.0F / pscl->z);
        mtx_concat(tmp, m, m);
    }
    mtx_scale(tmp, 1.0F, 1.0F, 1.0F);
    tmp[0][3] = t.x;
    tmp[1][3] = t.y;
    tmp[2][3] = t.z;
    mtx_concat(tmp, m, m);
}

// One joint's local matrix given its parent's accumulated scale; updates the accumulated scale
// for its children (jobj->scl: classical joints inherit the parent's, others accumulate their own).
static void joint_local(const BonePose *p, Vec3 *scl, bool *has_scl, Mtx34 local)
{
    Vec3 pscl = *scl;
    bool parent_has = *has_scl;
    if (p->flags & MELEE_BONE_CLASSICAL) {
        *has_scl = parent_has;
    } else {
        *scl = parent_has ? v3(p->s.x * pscl.x, p->s.y * pscl.y, p->s.z * pscl.z) : p->s;
        *has_scl = true;
    }
    if (p->flags & SM_BONE_QUAT) mtx_srt_quat(local, p->s, p->r, p->t, parent_has ? &pscl : NULL);
    else mtx_srt(local, p->s, p->r, p->t, parent_has ? &pscl : NULL);
}

// ref: jobj.c:HSD_JObjMakeMatrix, walked from the root down to `joint`. Joint `cj` (-1: none)
// has a position constraint (robj.c:HSD_RObjUpdateAll, JObjUpdateFunc 0x35): its world
// translation is `cp`.
static void world_mtx(const Skeleton *sk, const BonePose *b, u16 joint, s32 cj, Vec3 cp, Mtx34 world)
{
    u16 chain[SM_MAX_BONES];
    int n = 0;
    for (s32 j = joint; j >= 0 && n < SM_MAX_BONES; j = sk->parent[j]) chain[n++] = (u16)j;
    Mtx34 local;
    Vec3 scl = { 1.0F, 1.0F, 1.0F };
    bool has_scl = false;
    for (int i = n - 1; i >= 0; i--) {
        joint_local(&b[chain[i]], &scl, &has_scl, local);
        if (i == n - 1) {
            for (int r = 0; r < 3; r++)
                for (int c = 0; c < 4; c++) world[r][c] = local[r][c];
        } else {
            mtx_concat(world, local, world);
        }
        if ((s32)chain[i] == cj) {
            world[0][3] = cp.x;
            world[1][3] = cp.y;
            world[2][3] = cp.z;
        }
    }
}

Vec3 mskel_world_pos(const Skeleton *sk, const BonePose *b, u16 joint)
{
    Mtx34 world;
    world_mtx(sk, b, joint, -1, v3(0.0F, 0.0F, 0.0F), world);
    return v3(world[0][3], world[1][3], world[2][3]);
}

void mskel_world_mtx(const Skeleton *sk, const BonePose *b, u16 joint, MeleeMtx *out)
{
    world_mtx(sk, b, joint, -1, v3(0.0F, 0.0F, 0.0F), out->m);
}

void mskel_world_mtx_cns(const Skeleton *sk, const BonePose *b, u16 joint, s32 cj, Vec3 cp, MeleeMtx *out)
{
    world_mtx(sk, b, joint, cj, cp, out->m);
}

void mskel_world_all(const Skeleton *sk, const BonePose *b, MeleeMtx *out)
{
    mskel_world_all_cns(sk, b, -1, v3(0.0F, 0.0F, 0.0F), out);
}

void mskel_world_all_cns(const Skeleton *sk, const BonePose *b, s32 cj, Vec3 cp, MeleeMtx *out)
{
    Vec3 scl[SM_MAX_BONES];
    bool has[SM_MAX_BONES];
    Mtx34 local;
    for (u16 j = 0; j < sk->njoints && j < SM_MAX_BONES; j++) {
        s16 par = sk->parent[j];
        Vec3 s = par >= 0 ? scl[par] : v3(1.0F, 1.0F, 1.0F);
        bool h = par >= 0 ? has[par] : false;
        joint_local(&b[j], &s, &h, local);
        scl[j] = s;
        has[j] = h;
        if (par < 0) {
            for (int r = 0; r < 3; r++)
                for (int c = 0; c < 4; c++) out[j].m[r][c] = local[r][c];
        } else {
            mtx_concat(out[par].m, local, out[j].m);
        }
        if ((s32)j == cj) {
            out[j].m[0][3] = cp.x;
            out[j].m[1][3] = cp.y;
            out[j].m[2][3] = cp.z;
        }
    }
}

void mskel_world_tree(const s16 *parent, const BonePose *b, u32 n, MeleeMtx *out, Vec3 *scl, bool *has)
{
    Mtx34 local;
    for (u32 j = 0; j < n; j++) {
        s16 par = parent[j];
        Vec3 s = par >= 0 ? scl[par] : v3(1.0F, 1.0F, 1.0F);
        bool h = par >= 0 ? has[par] : false;
        joint_local(&b[j], &s, &h, local);
        scl[j] = s;
        has[j] = h;
        if (par < 0) {
            for (int r = 0; r < 3; r++)
                for (int c = 0; c < 4; c++) out[j].m[r][c] = local[r][c];
        } else {
            mtx_concat(out[par].m, local, out[j].m);
        }
    }
}

// ref: dolphin mtx.c:C_MTXMultVec (the game uses the paired-single PSMTXMultVec)
Vec3 mskel_mtx_point(const MeleeMtx *mt, Vec3 p)
{
    const f32(*m)[4] = mt->m;
    return v3(((m[0][0] * p.x + m[0][1] * p.y) + m[0][2] * p.z) + m[0][3],
              ((m[1][0] * p.x + m[1][1] * p.y) + m[1][2] * p.z) + m[1][3],
              ((m[2][0] * p.x + m[2][1] * p.y) + m[2][2] * p.z) + m[2][3]);
}

void mskel_srt_mtx(MeleeMtx *out, Vec3 s, Vec3 r, Vec3 t)
{
    f32 rr[4] = { r.x, r.y, r.z, 0.0F };
    mtx_srt(out->m, s, rr, t, NULL);
}

// ref: sysdolphin mtx.c:HSD_MtxInverse (HSD_CalcDeterminantMatrix3x4; singular gives the identity)
void mskel_mtx_inverse(const MeleeMtx *src, MeleeMtx *dst)
{
    const f32(*m)[4] = src->m;
    f32(*d)[4] = dst->m;
    f32 det = (((((m[0][0] * m[1][1] * m[2][2]) + (m[0][1] * m[1][2] * m[2][0])) + (m[0][2] * m[1][0] * m[2][1])) -
                (m[2][0] * m[1][1] * m[0][2])) -
               (m[1][0] * m[0][1] * m[2][2])) -
              (m[0][0] * m[2][1] * m[1][2]);
    if (sm_absf(det) < 1e-10F) {
        for (int r = 0; r < 3; r++)
            for (int c = 0; c < 4; c++) d[r][c] = r == c ? 1.0F : 0.0F;
        return;
    }
    det = 1.0F / det;
    d[0][0] = ((m[1][1] * m[2][2]) - (m[2][1] * m[1][2])) * det;
    d[0][1] = -((m[0][1] * m[2][2]) - (m[2][1] * m[0][2])) * det;
    d[0][2] = ((m[0][1] * m[1][2]) - (m[1][1] * m[0][2])) * det;
    d[1][0] = -((m[1][0] * m[2][2]) - (m[2][0] * m[1][2])) * det;
    d[1][1] = ((m[0][0] * m[2][2]) - (m[2][0] * m[0][2])) * det;
    d[1][2] = -((m[0][0] * m[1][2]) - (m[1][0] * m[0][2])) * det;
    d[2][0] = ((m[1][0] * m[2][1]) - (m[2][0] * m[1][1])) * det;
    d[2][1] = -((m[0][0] * m[2][1]) - (m[2][0] * m[0][1])) * det;
    d[2][2] = ((m[0][0] * m[1][1]) - (m[1][0] * m[0][1])) * det;
    d[0][3] = -((d[0][2] * m[2][3]) - ((-d[0][0] * m[0][3]) - (d[0][1] * m[1][3])));
    d[1][3] = -((d[1][2] * m[2][3]) - ((-d[1][0] * m[0][3]) - (d[1][1] * m[1][3])));
    d[2][3] = -((d[2][2] * m[2][3]) - ((-d[2][0] * m[0][3]) - (d[2][1] * m[1][3])));
}

void mskel_wide_all(const s16 *parent, s32 neck, MeleeMtx *out, u32 n, f32 k, f32 ox, f32 oz)
{
    if (k == 1.0F || neck < 0 || (u32)neck >= n) return;
    u8 head[SM_MAX_BONES];
    if (n > SM_MAX_BONES) n = SM_MAX_BONES;
    sm_wide_head_mask(n, parent, NULL, neck, head);
    const f32 sx = sm_wide_shift(k, ox, out[neck].m[0][3]), sz = sm_wide_shift(k, oz, out[neck].m[2][3]);
    for (u32 j = 0; j < n; j++) {
        if (head[j]) sm_wide_mtx34_head(out[j].m, sx, sz);
        else sm_wide_mtx34_body(out[j].m, k, ox, oz);
    }
}

s32 mskel_find_neck(const MeleeSkelInfo *si, s32 neckn)
{
    const Skeleton *sk = si->skel;
    if (neckn >= 0 && neckn < sk->njoints) return neckn;
    BonePose b[SM_MAX_BONES];
    MeleeMtx w[SM_MAX_BONES];
    f32 y[SM_MAX_BONES];
    const u32 n = sk->njoints < SM_MAX_BONES ? sk->njoints : SM_MAX_BONES;
    mskel_init(si, b);
    mskel_world_all(sk, b, w);
    for (u32 j = 0; j < n; j++) y[j] = w[j].m[1][3];
    return sm_wide_find_neck_limbs(n, sk->parent, NULL, y, 3);   // (a Melee head hangs a ring of single joints and hubs of them: eyes, mouth, hair)
}
