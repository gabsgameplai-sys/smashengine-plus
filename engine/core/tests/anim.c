// core_anim — sampled tracks, quaternion channels, poses and their MatchAssets round trip
// (no game data needed).
//
//   build/core_anim
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sm_anim.h"
#include "sm_assets.h"

static int s_fail;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); s_fail++; } } while (0)

// Angle between two unit quaternions (double, well conditioned near 0).
static double qangle(const f32 *a, const double *b)
{
    double dm = 0, dp = 0;
    for (int k = 0; k < 4; k++) dm += (a[k] - b[k]) * (a[k] - b[k]), dp += (a[k] + b[k]) * (a[k] + b[k]);
    return 4.0 * asin(sqrt(dm < dp ? dm : dp) * 0.5);
}

static void ref_euler_to_quat(const double e[3], double q[4])
{
    double cx = cos(e[0] / 2), sx = sin(e[0] / 2), cy = cos(e[1] / 2), sy = sin(e[1] / 2), cz = cos(e[2] / 2), sz = sin(e[2] / 2);
    q[0] = sx * cy * cz - cx * sy * sz, q[1] = cx * sy * cz + sx * cy * sz, q[2] = cx * cy * sz - sx * sy * cz, q[3] = cx * cy * cz + sx * sy * sz;
}

static void test_quat(void)
{
    // Euler -> quaternion (polynomial sin/cos) against libm, over several turns each way.
    double worst = 0;
    for (int i = -200; i <= 200; i++) {
        f32 e[3] = { (f32)i * 0.0731F, (f32)i * -0.0419F + 0.3F, (f32)i * 0.1013F - 1.0F }, q[4];
        double ed[3] = { e[0], e[1], e[2] }, r[4];
        anim_euler_to_quat(e, q);
        ref_euler_to_quat(ed, r);
        double a = qangle(q, r);
        if (a > worst) worst = a;
    }
    printf("  euler->quat worst %.3g rad\n", worst);
    CHECK(worst < 2e-6);

    // nlerp: halfway between identity and 90 deg about z is 45 deg; a negated key goes the short way.
    f32 a[4] = { 0, 0, 0, 1 }, b[4] = { 0, 0, 0.70710678F, 0.70710678F }, nb[4] = { 0, 0, -0.70710678F, -0.70710678F }, o[4], o2[4];
    anim_quat_nlerp(a, b, 0.5F, o);
    anim_quat_nlerp(a, nb, 0.5F, o2);
    double r45[4] = { 0, 0, sin(M_PI / 8), cos(M_PI / 8) };
    CHECK(qangle(o, r45) < 1e-6);
    CHECK(qangle(o2, r45) < 1e-6);
    f32 z[4] = { 0, 0, 0, 0 };
    anim_quat_normalize(z);
    CHECK(z[3] == 1.0F && z[0] == 0.0F);
}

static AnimTrack sampled(u16 joint, u8 ch, const f32 *v, u16 n)
{
    size_t w = ch == SM_CH_ROT_Q ? 4 : 1;
    f32 *k = malloc(sizeof *k * w * n);
    memcpy(k, v, sizeof *k * w * n);
    return (AnimTrack){ .joint = joint, .channel = ch, .form = SM_TRACK_SAMPLED, .nseg = n, .sample = k };
}

static Clip *make_clip(void)
{
    static const f32 tz[] = { 0.0F, 1.5F, 4.0F, 4.0F };
    static const f32 rq[] = { 0, 0, 0, 1, 0, 0, 0.70710678F, 0.70710678F, 0, 0, -1, 0 };   // 0, 90, 180 deg about z
    AnimTrack *t = calloc(3, sizeof *t);
    t[0] = sampled(1, SM_CH_TRA_Z, tz, 4);
    t[1] = sampled(1, SM_CH_ROT_Q, rq, 3);
    AnimSeg *s = calloc(1, sizeof *s);
    *s = (AnimSeg){ .value_base = 2.0F, .value_target = 2.0F, .kind = SM_SEG_STEP };
    t[2] = (AnimTrack){ .joint = 0, .channel = SM_CH_SCA_X, .nseg = 1, .seg = s };
    Clip *c = calloc(1, sizeof *c);
    char *nm = malloc(5);
    memcpy(nm, "test", 5);
    c->name = nm, c->length = 3, c->ntracks = 3, c->tracks = t;
    return c;
}

static void test_clip(const Clip *c)
{
    const AnimTrack *tz = anim_find_track(c, 1, SM_CH_TRA_Z), *rq = anim_find_track(c, 1, SM_CH_ROT_Q);
    CHECK(tz && rq && tz->form == SM_TRACK_SAMPLED);
    // The same value a LINEAR segment from key i gives: base + (t - i) * (next - base).
    CHECK(anim_track_eval(tz, 0.5F) == 0.0F + (0.5F * (1.5F - 0.0F)));
    CHECK(anim_track_eval(tz, 1.25F) == 1.5F + (0.25F * (4.0F - 1.5F)));
    CHECK(anim_track_eval(tz, 2.0F) == 4.0F);
    CHECK(anim_track_eval(tz, 9.0F) == 4.0F && anim_track_eval(tz, -1.0F) == 0.0F);   // held
    f32 q[4];
    anim_track_eval_quat(rq, 0.5F, q);
    double r45[4] = { 0, 0, sin(M_PI / 8), cos(M_PI / 8) }, r135[4] = { 0, 0, sin(3 * M_PI / 8), cos(3 * M_PI / 8) };
    CHECK(qangle(q, r45) < 1e-6);
    anim_track_eval_quat(rq, 1.5F, q);   // 90 -> 180 deg: (0,0,-1,0) is 180 deg, the short way is +90
    CHECK(qangle(q, r135) < 1e-6);
    anim_track_eval_quat(rq, 7.0F, q);
    CHECK(q[2] == -1.0F);
    CHECK(anim_clip_bytes(c) == sizeof *c + 3 * sizeof(AnimTrack) + 4 * 4 + 12 * 4 + sizeof(AnimSeg));

    // Poses: rest from quaternions, a clip applied, blending.
    static const s16 parent[2] = { -1, 0 };
    static const Vec3 rt[2] = { { 0, 0, 0 }, { 0, 1, 0 } }, rr[2] = { { 0, 0, 0 }, { 0, 0, 0 } }, rs[2] = { { 1, 1, 1 }, { 1, 1, 1 } };
    static const f32 rqt[2][4] = { { 0, 0, 0, 1 }, { 0, 0, 0, 1 } };
    Skeleton sk = { .njoints = 2, .parent = parent, .rest_translate = rt, .rest_rotate = rr, .rest_scale = rs, .rest_quat = rqt };
    BonePose a[2], b[2];
    memset(a, 0, sizeof a), memset(b, 0, sizeof b);
    anim_pose_rest(&sk, a);
    CHECK((a[1].flags & SM_BONE_QUAT) && a[1].r[3] == 1.0F);
    anim_pose_rest(&sk, b);
    anim_pose_apply(c, 1.0F, b, 2);
    CHECK(b[1].t.z == 1.5F && b[0].s.x == 2.0F && b[1].t.y == 1.0F);
    anim_pose_blend(a, b, 0.5F, 2);   // identity -> 90 deg: 45 deg
    CHECK(qangle(a[1].r, r45) < 1e-6 && a[1].t.z == 0.75F);
    // An Euler bone blended with a quaternion one becomes a quaternion.
    BonePose e = { .t = { 0, 0, 0 }, .s = { 1, 1, 1 }, .r = { 0, 0, 1.5707963F, 0 } }, i = { .s = { 1, 1, 1 }, .r = { 0, 0, 0, 1 }, .flags = SM_BONE_QUAT };
    anim_pose_blend(&e, &i, 0.5F, 1);
    CHECK((e.flags & SM_BONE_QUAT) && qangle(e.r, r45) < 1e-6);
}

static void test_save_hash(void)
{
    MatchAssets a, b;
    match_assets_init(&a);
    match_assets_add_clip(&a, make_clip());
    u8 *bytes;
    size_t len;
    char err[256];
    CHECK(match_assets_save(&a, &bytes, &len, err, sizeof err));
    CHECK(a.nclips == 2);
    test_clip(a.clips[1]);
    match_assets_init(&b);   // the same clip built again hashes the same
    match_assets_add_clip(&b, make_clip());
    CHECK(match_assets_hash(&a) == match_assets_hash(&b));
    CHECK(match_assets_hash(&a) == match_assets_hash_bytes(bytes, len));
    free(bytes);
    match_assets_free(&a);
    match_assets_free(&b);
}

int main(void)
{
    test_quat();
    Clip *c = make_clip();
    test_clip(c);
    for (u16 i = 0; i < c->ntracks; i++) free((void *)c->tracks[i].seg);
    free((void *)c->tracks), free((void *)c->name), free(c);
    test_save_hash();
    printf("%s: %d failures\n", s_fail ? "FAIL" : "PASS", s_fail);
    return s_fail ? 1 : 0;
}
