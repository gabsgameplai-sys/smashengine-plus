// sm_anim.c — clip evaluation, quaternions and poses.
#include "sm_anim.h"

// ref: ssb64 src/sys/objanim.c:gcPlayDObjAnimJoint (the cubic form and the step rule)
static f32 seg_eval(const AnimSeg *s, f32 length)
{
    f32 t2, li2, a, b, c, d, e;

    switch (s->kind) {
    case SM_SEG_LINEAR:
        return s->value_base + (length * s->rate_base);
    case SM_SEG_CUBIC:
        li2 = s->length_inv * s->length_inv;
        t2 = length * length;
        a = s->length_inv * t2;
        b = length * t2 * li2;
        c = 2.0F * b * s->length_inv;
        d = 3.0F * t2 * li2;
        e = b - a;
        return (s->value_base * ((c - d) + 1.0F)) + (s->value_target * (d - c)) +
               (s->rate_base * ((e - a) + length)) + (s->rate_target * e);
    case SM_SEG_STEP:
        return (s->length_inv <= length) ? s->value_target : s->value_base;
    default:
        return s->value_base;
    }
}

// Key index and fraction for time t on a sampled track (held outside the keys; NaN -> key 0).
static void sample_at(const AnimTrack *tr, f32 t, u32 *i, f32 *u)
{
    u32 last = (u32)tr->nseg - 1u;
    *i = 0, *u = 0.0F;
    if (!(t > 0.0F)) return;
    if (t >= (f32)last) { *i = last; return; }
    u32 k = (u32)t;   // floor, t in (0, last)
    *i = k;
    *u = t - (f32)k;
}

f32 anim_track_eval(const AnimTrack *tr, f32 t)
{
    if (!tr || tr->nseg == 0) return 0.0F;
    if (tr->form == SM_TRACK_SAMPLED) {
        u32 i, stride = tr->channel == SM_CH_ROT_Q ? 4u : 1u;
        f32 u;
        sample_at(tr, t, &i, &u);
        const f32 *v = tr->sample + (size_t)i * stride;
        if (i + 1u >= tr->nseg) return v[0];
        // The same arithmetic as a LINEAR segment from key i (base + length * rate).
        return v[0] + (u * (v[stride] - v[0]));
    }
    u16 i = 0;
    while (i + 1 < tr->nseg && tr->seg[i + 1].t_from <= t) i++;
    return seg_eval(&tr->seg[i], t - tr->seg[i].t0);
}

void anim_track_eval_quat(const AnimTrack *tr, f32 t, f32 out[4])
{
    if (!tr || tr->nseg == 0 || tr->form != SM_TRACK_SAMPLED || tr->channel != SM_CH_ROT_Q) {
        out[0] = out[1] = out[2] = 0.0F, out[3] = 1.0F;
        return;
    }
    u32 i;
    f32 u;
    sample_at(tr, t, &i, &u);
    const f32 *a = tr->sample + (size_t)i * 4u;
    if (i + 1u >= tr->nseg) {
        for (int k = 0; k < 4; k++) out[k] = a[k];
        anim_quat_normalize(out);
        return;
    }
    anim_quat_nlerp(a, a + 4, u, out);
}

const AnimTrack *anim_find_track(const Clip *clip, u16 joint, u8 channel)
{
    if (!clip) return 0;
    for (u16 i = 0; i < clip->ntracks; i++)
        if (clip->tracks[i].joint == joint && clip->tracks[i].channel == channel) return &clip->tracks[i];
    return 0;
}

size_t anim_clip_bytes(const Clip *clip)
{
    if (!clip) return 0;
    size_t n = sizeof *clip + (size_t)clip->ntracks * sizeof *clip->tracks;
    for (u16 i = 0; i < clip->ntracks; i++) {
        const AnimTrack *t = &clip->tracks[i];
        if (t->form == SM_TRACK_SAMPLED) n += (size_t)t->nseg * sizeof(f32) * (t->channel == SM_CH_ROT_Q ? 4u : 1u);
        else n += (size_t)t->nseg * sizeof(AnimSeg);
    }
    return n;
}

// --- quaternions ----------------------------------------------------------------------------

void anim_quat_normalize(f32 q[4])
{
    f32 n2 = (q[0] * q[0]) + (q[1] * q[1]) + (q[2] * q[2]) + (q[3] * q[3]);
    if (!(n2 > 0.0F)) {
        q[0] = q[1] = q[2] = 0.0F, q[3] = 1.0F;
        return;
    }
    f32 inv = 1.0F / sm_sqrtf(n2);
    for (int k = 0; k < 4; k++) q[k] *= inv;
}

// Normalised lerp, the form glam's Quat::lerp has (ssbh_wgpu plays Ultimate's .nuanmb with it;
// claim ult.anim.frame-interp): a*(1-u) + b'*u with b' = -b when a.b < 0, then normalised.
void anim_quat_nlerp(const f32 a[4], const f32 b[4], f32 u, f32 out[4])
{
    f32 dot = (a[0] * b[0]) + (a[1] * b[1]) + (a[2] * b[2]) + (a[3] * b[3]);
    f32 wb = dot < 0.0F ? -u : u, wa = 1.0F - u;
    for (int k = 0; k < 4; k++) out[k] = (a[k] * wa) + (b[k] * wb);
    anim_quat_normalize(out);
}

// sin and cos of x: quadrant reduction by pi/2 (two-part constant), then Taylor polynomials on
// [-pi/4, pi/4] (error < 1e-7 there, below f32 rounding).
static void sincos_poly(f32 x, f32 *s, f32 *c)
{
    f32 k = x * 0.636619772367581343F;
    if (!(k < 8388608.0F && k > -8388608.0F)) k = 0.0F;   // out of range (or NaN): no reduction
    s32 q = (s32)(k + (k >= 0.0F ? 0.5F : -0.5F));
    f32 r = (x - ((f32)q * 1.57079625129699707F)) - ((f32)q * 7.54978995489188216e-8F);
    f32 r2 = r * r;
    f32 sr = r + ((r * r2) * (-1.66666667e-1F + (r2 * (8.33333333e-3F + (r2 * (-1.98412698e-4F + (r2 * 2.75573192e-6F)))))));
    f32 cr = 1.0F + (r2 * (-0.5F + (r2 * (4.16666667e-2F + (r2 * (-1.38888889e-3F + (r2 * 2.48015873e-5F)))))));
    switch (q & 3) {
    case 0: *s = sr, *c = cr; break;
    case 1: *s = cr, *c = -sr; break;
    case 2: *s = -sr, *c = -cr; break;
    default: *s = -cr, *c = sr; break;
    }
}

void anim_euler_to_quat(const f32 e[3], f32 q[4])
{
    f32 sx, cx, sy, cy, sz, cz;
    sincos_poly(e[0] * 0.5F, &sx, &cx);
    sincos_poly(e[1] * 0.5F, &sy, &cy);
    sincos_poly(e[2] * 0.5F, &sz, &cz);
    // q = qz * qy * qx
    q[0] = (sx * cy * cz) - (cx * sy * sz);
    q[1] = (cx * sy * cz) + (sx * cy * sz);
    q[2] = (cx * cy * sz) - (sx * sy * cz);
    q[3] = (cx * cy * cz) + (sx * sy * sz);
}

// --- poses ----------------------------------------------------------------------------------

bool anim_joint_order(const s16 *parent, u16 n, u16 *order)
{
    bool late = false;
    for (u16 j = 0; j < n; j++) {
        order[j] = j;
        if (parent[j] >= (s16)j && parent[j] < (s32)n) late = true;
    }
    if (!late) return false;
    // passes in index order, each placing the joints whose parent is placed; what a pass can't place (a cycle) goes as a root
    u8 placed[1024] = { 0 };
    if (n > sizeof placed) return false;   // (no skeleton is near this; index order then)
    u16 k = 0;
    while (k < n) {
        const u16 before = k;
        for (u16 j = 0; j < n; j++) {
            const s16 p = parent[j];
            if (!placed[j] && (p < 0 || p >= (s32)n || p == (s16)j || placed[p])) placed[j] = 1, order[k++] = j;
        }
        if (k == before)
            for (u16 j = 0; j < n; j++)
                if (!placed[j]) {
                    placed[j] = 1, order[k++] = j;
                    break;
                }
    }
    return true;
}

void anim_pose_rest(const Skeleton *sk, BonePose *b)
{
    for (u16 j = 0; j < sk->njoints; j++) {
        BonePose *p = &b[j];
        p->t = sk->rest_translate[j];
        p->s = sk->rest_scale[j];
        if (sk->rest_quat) {
            for (int k = 0; k < 4; k++) p->r[k] = sk->rest_quat[j][k];
            p->flags = SM_BONE_QUAT;   // assigned, not or-ed: the caller's array may be uninitialized
        } else {
            p->r[0] = sk->rest_rotate[j].x, p->r[1] = sk->rest_rotate[j].y, p->r[2] = sk->rest_rotate[j].z, p->r[3] = 0.0F;
            p->flags = 0;
        }
    }
}

void anim_pose_apply(const Clip *clip, f32 t, BonePose *b, u16 njoints) { anim_pose_apply_mask(clip, t, b, njoints, NULL); }

void anim_pose_apply_mask(const Clip *clip, f32 t, BonePose *b, u16 njoints, const u8 *mask)
{
    if (!clip) return;
    for (u16 i = 0; i < clip->ntracks; i++) {
        const AnimTrack *tr = &clip->tracks[i];
        if (tr->joint >= njoints || (mask && !mask[tr->joint])) continue;
        BonePose *p = &b[tr->joint];
        if (tr->channel == SM_CH_ROT_Q) {
            anim_track_eval_quat(tr, t, p->r);
            p->flags |= SM_BONE_QUAT;
            continue;
        }
        f32 v = anim_track_eval(tr, t);
        switch (tr->channel) {
        case SM_CH_ROT_X: case SM_CH_ROT_Y: case SM_CH_ROT_Z:
            // An Euler channel on a quaternion bone starts it over as Euler (a joint's rotation
            // comes from Euler channels or an SM_CH_ROT_Q track, not both).
            if (p->flags & SM_BONE_QUAT) p->r[0] = p->r[1] = p->r[2] = p->r[3] = 0.0F;
            p->flags &= ~(u32)SM_BONE_QUAT;
            p->r[tr->channel - SM_CH_ROT_X] = v;
            break;
        case SM_CH_TRA_X: p->t.x = v; break;
        case SM_CH_TRA_Y: p->t.y = v; break;
        case SM_CH_TRA_Z: p->t.z = v; break;
        case SM_CH_SCA_X: p->s.x = v; break;
        case SM_CH_SCA_Y: p->s.y = v; break;
        case SM_CH_SCA_Z: p->s.z = v; break;
        default: break;
        }
    }
}

void anim_pose_blend(BonePose *b, const BonePose *t, f32 w, u16 njoints)
{
    f32 wi = 1.0F - w;
    for (u16 j = 0; j < njoints; j++) {
        BonePose *p = &b[j];
        const BonePose *q = &t[j];
        p->t = v3((p->t.x * wi) + (q->t.x * w), (p->t.y * wi) + (q->t.y * w), (p->t.z * wi) + (q->t.z * w));
        p->s = v3((p->s.x * wi) + (q->s.x * w), (p->s.y * wi) + (q->s.y * w), (p->s.z * wi) + (q->s.z * w));
        bool qa = p->flags & SM_BONE_QUAT, qb = q->flags & SM_BONE_QUAT;
        if (!qa && !qb) {
            for (int k = 0; k < 3; k++) p->r[k] = (p->r[k] * wi) + (q->r[k] * w);
            continue;
        }
        f32 ra[4], rb[4];
        if (qa) for (int k = 0; k < 4; k++) ra[k] = p->r[k];
        else anim_euler_to_quat(p->r, ra);
        if (qb) for (int k = 0; k < 4; k++) rb[k] = q->r[k];
        else anim_euler_to_quat(q->r, rb);
        anim_quat_nlerp(ra, rb, w, p->r);
        p->flags |= SM_BONE_QUAT;
    }
}
