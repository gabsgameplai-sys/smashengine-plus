// melee_camera.c — Melee's match camera (see melee_camera.h).
#include "melee_camera.h"

#include <float.h>
#include <math.h>
#include <string.h>

// cm_803BCCA0 (.data, a table the decomp leaves as raw data; values read from the NTSC 1.02 DOL,
// research/melee/claims.toml melee.camera.globals) and the scene's CObj desc cm_803BCB64.
#define K_PITCH_BASE -30.0F    // x8: added to the framed box's biased centre height
#define K_PITCH_MAX 5.0F       // xC (degrees)
#define K_PITCH_MIN -7.0F      // x10
#define K_YAW_MAX 17.5F        // x14
#define K_YAW_MIN -17.5F       // x18
#define K_BIAS_LO 0.0F         // x1C: how far below the box's middle the interest sits, small box
#define K_BIAS_HI 0.0682F      // x20: ... large box
#define K_BIAS_SPREAD_LO 60.0F // x24
#define K_BIAS_SPREAD_HI 120.0F // x28
#define K_FOLLOW_LO 0.05F      // x2C: the interest's smoothing, small box
#define K_FOLLOW_HI 0.1F       // x30: ... large box
#define K_FOLLOW_SPREAD_LO 120.0F // x34
#define K_FOLLOW_SPREAD_HI 900.0F // x38
#define K_EYE_FOLLOW 0.15F     // x3C: the eye's smoothing
#define K_FOV_FOLLOW 0.1F      // x44
static const f32 kTrackWeight[5] = { 0.0F, 1.5F, 1.32F, 1.16F, 1.0F };   // cm_803BCB9C

static f32 rad(f32 deg) { return deg * 0.017453292F; }

// --- subjects (ft/ftcamera.c) ------------------------------------------------------------------

// ftCamera_UpdateCameraBox: the box on the fighter; its horizontal extents from its facing (the
// front one scaled by the stage's cam_fixed_zoom). The vertical ones are only set at the snap.
static void box_follow(MeleeCamSubject *s, const MeleeCamStage *st, const MeleeCamFighter *f)
{
    f32 k = f->scale;
    f32 yoff = f->data[0] * k, front = f->data[1] * k, back = f->data[2] * k;
    if (f->facing == 1.0F) {
        s->target[0] = back;
        s->target[1] = front * st->fixed_zoom;
    } else {
        s->target[0] = -front * st->fixed_zoom;
        s->target[1] = -back;
    }
    s->pos = (Vec2){ f->pos.x, f->pos.y + yoff };
}

// ftCamera_80076064 (Fighter_Spawn): active, the vertical extents, and no easing.
static void box_snap(MeleeCamSubject *s, const MeleeCamStage *st, const MeleeCamFighter *f)
{
    box_follow(s, st, f);
    s->active = true;
    for (int i = 0; i < 3; i++) s->target[2 + i] = f->data[3 + i] * f->scale;
    memcpy(s->ext, s->target, sizeof s->ext);
}

// Camera_80028F5C: a fresh subject (Camera_80029020 at Fighter_Create).
static void subject_reset(MeleeCamSubject *s)
{
    static const f32 kExt[5] = { -1.0F, 1.0F, 1.0F, -1.0F, 1.0F };
    memset(s, 0, sizeof *s);
    s->used = s->active = true;
    memcpy(s->ext, kExt, sizeof kExt);
    memcpy(s->target, kExt, sizeof kExt);
}

static void subjects_update(MeleeCam *c, const MeleeCamStage *st, const MeleeCamFighter *f, s32 n)
{
    for (s32 i = 0; i < MCAM_MAX_SUBJECTS; i++) {
        MeleeCamSubject *s = &c->sub[i];
        const MeleeCamFighter *in = i < n ? &f[i] : NULL;
        if (!in || in->box == MCAM_BOX_NONE) {
            s->used = s->active = false;
            continue;
        }
        if (!s->used) subject_reset(s);
        if (in->box == MCAM_BOX_FIXED) {
            // grPura_80212CD4 / 80212EF4: its place each tick, active while shown
            for (int k = 0; k < 4; k++) s->target[k] = in->data[k];
            if (in->spawn) memcpy(s->ext, s->target, sizeof s->ext);
            s->pos = in->pos;
            s->active = in->data[4] != 0.0F;
            continue;
        }
        if (in->spawn) box_snap(s, st, in);
        switch (in->box) {
        case MCAM_BOX_OFF: s->active = false; break;
        case MCAM_BOX_FOLLOW: box_follow(s, st, in); break;
        case MCAM_BOX_STAR: {
            // ftCamera_80076320: x scaled toward the centre as the top camera bound is to the top
            // blast line, y on the blast line (both relative to the camera's offset)
            box_follow(s, st, in);
            f32 up = st->blast_top - st->centre.y, cam = st->top - st->centre.y;
            if (up != 0.0F) s->pos.x = s->pos.x * cam / up;
            s->pos.y = st->blast_top;
            break;
        }
        case MCAM_BOX_AT: s->pos = (Vec2){ in->pos.x, in->pos.y + in->data[0] * in->scale }; break;
        default: break;   // KEEP
        }
    }
}

// Camera_800293E0: every framed subject's extents move 0.5 a tick toward their targets.
static void ext_ease(MeleeCam *c)
{
    for (s32 i = 0; i < MCAM_MAX_SUBJECTS; i++) {
        MeleeCamSubject *s = &c->sub[i];
        if (!s->used || !s->active) continue;
        for (int k = 0; k < 5; k++) {
            f32 d = s->target[k] - s->ext[k];
            if (d > 0.5F) s->ext[k] += 0.5F;
            else if (d < -0.5F) s->ext[k] -= 0.5F;
            else s->ext[k] = s->target[k];
        }
    }
}

// --- the framed box (Camera_80029124, Camera_8002958C) -------------------------------------------

static f32 clamp_x(const MeleeCamStage *st, f32 x) { return x < st->left ? st->left : x > st->right ? st->right : x; }
static f32 clamp_y(const MeleeCamStage *st, f32 y)
{
    f32 floor = st->floor + 1.0F, bottom = st->bottom > floor ? st->bottom : floor;
    return y > st->top ? st->top : y < bottom ? bottom : y;
}

static MeleeCamBounds frame_box(const MeleeCam *c, const MeleeCamStage *st, const MeleeCamXform *t)
{
    MeleeCamBounds b;
    s32 n = 0;
    for (s32 i = 0; i < MCAM_MAX_SUBJECTS; i++) n += c->sub[i].used && c->sub[i].active;
    if (n) {
        f32 mul = (n < 5 ? kTrackWeight[n] : 1.0F) * st->track_ratio;
        b.x_min = b.y_min = FLT_MAX;
        b.x_max = b.y_max = -FLT_MAX;
        for (s32 i = 0; i < MCAM_MAX_SUBJECTS; i++) {
            const MeleeCamSubject *s = &c->sub[i];
            if (!s->used || !s->active) continue;
            // the anchor and each extent's end, each kept inside the camera bounds
            Vec2 base = { clamp_x(st, s->pos.x), clamp_y(st, s->pos.y) };
            f32 xs[2] = { clamp_x(st, s->ext[0] * mul + base.x), clamp_x(st, s->ext[1] * mul + base.x) };
            f32 ys[2] = { clamp_y(st, s->ext[3] * mul + base.y), clamp_y(st, s->ext[2] * mul + base.y) };
            for (int k = 0; k < 2; k++) {
                if (xs[k] < b.x_min) b.x_min = xs[k];
                if (xs[k] > b.x_max) b.x_max = xs[k];
                if (ys[k] < b.y_min) b.y_min = ys[k];
                if (ys[k] > b.y_max) b.y_max = ys[k];
            }
        }
    } else {
        b.x_min = st->centre.x - 40.0F;
        b.y_min = st->centre.y - 40.0F;
        b.x_max = st->centre.x + 40.0F;
        b.y_max = st->centre.y + 40.0F;
    }
    // room below the box, more as the camera pulls back
    f32 z = fabsf(t->eye.z), zf = z < 80.0F ? 0.0F : z > 5000.0F ? 1.0F : (z - 80.0F) / 4920.0F;
    b.y_min -= 390.0F * zf + 10.0F;
    b.n = n;
    return b;
}

// --- targets (Camera_80029CF8, Camera_8002A768) ---------------------------------------------------

static f32 lerp_band(f32 v, f32 lo, f32 hi, f32 a, f32 b)
{
    return v > hi ? b : v < lo ? a : (v - lo) / (hi - lo) * (b - a) + a;
}

// Camera_80029CF8: the eye and interest that fit the box at the current fov, tilted (pitch from
// the box's height, yaw from its x) and panned by the stage.
static void aim(MeleeCamXform *t, const MeleeCamBounds *b, const MeleeCamStage *st)
{
    f32 dx = b->x_max - b->x_min, dy = b->y_max - b->y_min, spread = dx > dy ? dx : dy;
    f32 bias = lerp_band(spread, K_BIAS_SPREAD_LO, K_BIAS_SPREAD_HI, K_BIAS_LO, K_BIAS_HI);
    f32 mid = ((b->y_min - st->centre.y) + (b->y_max - st->centre.y)) * (0.5F - bias) + st->centre.y;
    f32 pitch = -rad((mid + K_PITCH_BASE) * st->pitch_k);
    if (pitch > rad(K_PITCH_MAX)) pitch = rad(K_PITCH_MAX);
    if (pitch < rad(K_PITCH_MIN)) pitch = rad(K_PITCH_MIN);
    pitch += rad(st->pan_deg);
    f32 half = 0.5F * rad(t->fov);
    f32 tan_u = tanf(half + pitch), tan_d = tanf(half - pitch);
    f32 dist_y = dy / (tan_u + tan_d);
    f32 y_off = dist_y * tanf(pitch);
    t->target_interest.y = y_off + (b->y_max - dist_y * tan_u);

    f32 yaw = -rad((0.5F * (b->x_min + b->x_max) - st->centre.x) * st->yaw_k);
    if (yaw > rad(K_YAW_MAX)) yaw = rad(K_YAW_MAX);
    if (yaw < rad(K_YAW_MIN)) yaw = rad(K_YAW_MIN);
    f32 tan_r = MCAM_ASPECT * tanf(half - yaw), tan_l = MCAM_ASPECT * tanf(half + yaw);
    f32 dist_x = dx / (tan_r + tan_l);
    f32 x_off = MCAM_ASPECT * (dist_x * tanf(yaw));
    t->target_interest.x = (b->x_max - dist_x * tan_r) - x_off;
    t->target_interest.z = 0.0F;
    f32 dist = dist_y > dist_x ? dist_y : dist_x;
    if (dist < st->zoom_min) dist = st->zoom_min;
    if (dist > st->zoom_max) dist = st->zoom_max;
    t->target_eye = (Vec3){ t->target_interest.x + x_off, t->target_interest.y - y_off, t->target_interest.z + dist };
}

// lb/lbvector.c lbvector_sin / lbvector_cos: the game's own polynomial sine (about 1% off near
// ±pi/2), which lbVector_Rotate uses. Ported as is: it moves the corner rays of keep_inside by
// that much, enough to decide whether the view touches the camera bounds.
static f32 lb_sin(f32 a)
{
    const f32 pi = 3.14159265358979F, tau = 6.28318530717959F;
    if (a > pi) a -= tau;
    else if (a < -pi) a += tau;
    return 0.9878619909286499F * a - 0.15527099370956421F * a * a * a + 0.0056429998949170113F * a * a * a * a * a;
}
static f32 lb_cos(f32 a) { return lb_sin(a + 1.57079632679490F); }

// lbVector_Rotate about x (axis 1) and y (axis 2)
static Vec3 rot_x(Vec3 v, f32 a)
{
    f32 s = lb_sin(a), c = lb_cos(a);
    return (Vec3){ v.x, v.y * c - v.z * s, v.y * s + v.z * c };
}
static Vec3 rot_y(Vec3 v, f32 a)
{
    f32 s = lb_sin(a), c = lb_cos(a);
    return (Vec3){ v.x * c + v.z * s, v.y, v.z * c - v.x * s };
}
static Vec3 norm(Vec3 v)
{
    f32 l = sqrtf(v.x * v.x + v.y * v.y + v.z * v.z);
    return l > 0.0F ? (Vec3){ v.x / l, v.y / l, v.z / l } : v;
}

// Camera_8002A768 (arg1 = 0): where the target view's four corner rays meet the z = 0 plane; any
// part of it past the camera bounds slides the target eye and interest back in (half each way
// when both sides overflow).
static void keep_inside(MeleeCamXform *t, const MeleeCamStage *st)
{
    f32 half = 0.5F * rad(t->target_fov);
    Vec3 d = norm((Vec3){ t->target_interest.x - t->target_eye.x, t->target_interest.y - t->target_eye.y,
                          t->target_interest.z - t->target_eye.z });
    f32 pitch = atan2f(d.y, -d.z), yaw = atan2f(-d.x, -d.z);
    // corners: top-left, top-right, bottom-right, bottom-left (signs of the x and y rotations)
    static const f32 kSx[4] = { 1, 1, -1, -1 }, kSy[4] = { 1, -1, 1, -1 };
    Vec3 p[4];
    bool miss[4];
    for (int i = 0; i < 4; i++) {
        Vec3 v = rot_y(rot_x((Vec3){ 0.0F, 0.0F, -1.0F }, kSx[i] * half), kSy[i] * half);
        v.x *= MCAM_ASPECT;
        v = rot_y(rot_x(norm(v), pitch), yaw);
        miss[i] = !(v.z < -0.001F);
        if (!miss[i]) {
            f32 k = -t->target_eye.z / v.z;
            p[i] = (Vec3){ v.x * k + t->target_eye.x, v.y * k + t->target_eye.y, v.z * k + t->target_eye.z };
        }
    }
    f32 lo = 0.0F, ro = 0.0F, to = 0.0F, bo = 0.0F;
    u32 hit = 0;   // 1 top, 2 bottom, 4 left, 8 right
    // rays 0 and 2 lean left (they test the left bound), 1 and 3 right; 0 and 1 up, 2 and 3 down
    // (the decomp names 2 and 3 bottom_right and bottom_left, but tests them this way round)
    if (!miss[0]) {
        if (p[0].x < st->left && st->left - p[0].x > lo) lo = st->left - p[0].x, hit |= 4;
        if (p[0].y > st->top && st->top - p[0].y < to) to = st->top - p[0].y, hit |= 1;
    }
    if (!miss[1]) {
        if (p[1].x > st->right && st->right - p[1].x < ro) ro = st->right - p[1].x, hit |= 8;
        if (p[1].y > st->top && st->top - p[1].y < to) to = st->top - p[1].y, hit |= 1;
    }
    if (!miss[2]) {
        if (p[2].x < st->left && st->left - p[2].x > lo) lo = st->left - p[2].x, hit |= 4;
        if (p[2].y < st->bottom && st->bottom - p[2].y > bo) bo = st->bottom - p[2].y, hit |= 2;
    }
    if (!miss[3]) {
        if (p[3].x > st->right && st->right - p[3].x < ro) ro = st->right - p[3].x, hit |= 8;
        if (p[3].y < st->bottom && st->bottom - p[3].y > bo) bo = st->bottom - p[3].y, hit |= 2;
    }
    if (!hit) return;
    f32 cx = (hit & 12) == 12 ? 0.5F * (lo + ro) : (hit & 4) ? lo : (hit & 8) ? ro : 0.0F;
    f32 cy = (hit & 3) == 3 ? 0.5F * (bo + to) : (hit & 1) ? to : (hit & 2) ? bo : 0.0F;
    t->target_eye.x += cx;
    t->target_eye.y += cy;
    t->target_interest.x += cx;
    t->target_interest.y += cy;
}

// --- the update (Camera_8002B3D4) ----------------------------------------------------------------

// Camera_8002DDC4 with Stage_80224CAC (its turns by lbvector.c's quintic sin / cos, lb_sin): the eye at the
// fixed point, the interest where (0, 0, -100) turned
// down by the vertical angle and across by the horizontal one meets z = 0. The game eases toward them
// (cm_803BCCA0 x74 / x78 / x7C); they never move, and the match-start snap takes them at once.
static void update_fixed(MeleeCam *c, const MeleeCamStage *st)
{
    MeleeCamXform *t = &c->t;
    ext_ease(c);
    f32 ax = 0.0174532923847F * st->fixed_vert, ay = 0.0174532923847F * st->fixed_horz;
    Vec3 d = { 0.0F, 0.0F, -100.0F };
    Vec3 r = { d.x, d.y * lb_cos(ax) - d.z * lb_sin(ax), d.y * lb_sin(ax) + d.z * lb_cos(ax) };   // about x
    d = (Vec3){ r.x * lb_cos(ay) + r.z * lb_sin(ay), r.y, r.z * lb_cos(ay) - r.x * lb_sin(ay) };    // about y
    Vec3 e = st->fixed_eye;
    f32 k = d.z != 0.0F ? e.z / -d.z : 0.0F;
    t->target_eye = e;
    t->target_interest = (Vec3){ d.x * k + e.x, d.y * k + e.y, 0.0F };
    t->target_fov = st->fixed_fov;
    t->eye = t->target_eye;
    t->interest = t->target_interest;
    t->fov = t->target_fov;
}

static void update(MeleeCam *c, const MeleeCamStage *st)
{
    MeleeCamXform *t = &c->t;
    if (st->fixed) {
        update_fixed(c, st);
        return;
    }
    ext_ease(c);
    // update_transform
    MeleeCamBounds b = frame_box(c, st, t);
    t->target_fov = st->fov;
    t->fov += (t->target_fov - t->fov) * K_FOV_FOLLOW;
    aim(t, &b, st);
    keep_inside(t, st);
    // update_bounds: the interest (x, y) and the eye follow their targets
    f32 spread = b.n ? (b.x_max - b.x_min > b.y_max - b.y_min ? b.x_max - b.x_min : b.y_max - b.y_min) : 99999.0F;
    f32 k = lerp_band(spread, K_FOLLOW_SPREAD_LO, K_FOLLOW_SPREAD_HI, K_FOLLOW_LO, K_FOLLOW_HI) * st->track_smooth;
    k = k > 1.0F ? 1.0F : k < 0.0001F ? 0.0001F : k;
    t->interest.x += (t->target_interest.x - t->interest.x) * k;
    t->interest.y += (t->target_interest.y - t->interest.y) * k;
    f32 e = K_EYE_FOLLOW * st->track_smooth;
    if (e > 1.0F) e = 1.0F;
    t->eye.x += (t->target_eye.x - t->eye.x) * e;
    t->eye.y += (t->target_eye.y - t->eye.y) * e;
    t->eye.z += (t->target_eye.z - t->eye.z) * e;
    c->bounds = b;
}

void mcam_init(MeleeCam *c)
{
    memset(c, 0, sizeof *c);
    c->t.interest = c->t.target_interest = (Vec3){ 0.0F, 10.0F, 0.0F };
    c->t.eye = c->t.target_eye = (Vec3){ 0.0F, 40.241425F, 300.241F };
    c->t.fov = c->t.target_fov = 30.0F;
}

void mcam_start(MeleeCam *c, const MeleeCamStage *st, const MeleeCamFighter *f, s32 n)
{
    // Camera_8002F3AC at the match's start (gm/gmvs.c, after the fighters spawned): one update,
    // then the targets taken at once
    subjects_update(c, st, f, n);
    update(c, st);
    c->t.eye = c->t.target_eye;
    c->t.interest = c->t.target_interest;
    c->t.fov = c->t.target_fov;
    c->started = true;
}

void mcam_step(MeleeCam *c, const MeleeCamStage *st, const MeleeCamFighter *f, s32 n)
{
    if (!c->started) mcam_start(c, st, f, n);
    subjects_update(c, st, f, n);
    update(c, st);
}

// ref: cm/camera.c:Camera_80029BC4 (the bounds' z_pos, which Camera_ApplyQuake reads): the distance at which the framed box fits
// the target field of view, kept between the stage's zoom limits.
f32 mcam_quake_depth(const MeleeCam *c, const MeleeCamStage *st)
{
    f32 tf = tanf(rad(c->t.target_fov));
    f32 dist = (c->bounds.y_max - c->bounds.y_min) / tf;
    f32 x_dist = (c->bounds.x_max - c->bounds.x_min) / (MCAM_ASPECT * tf);
    if (x_dist > dist) dist = x_dist;
    if (dist < st->zoom_min) dist = st->zoom_min;
    if (dist > st->zoom_max) dist = st->zoom_max;
    return dist;
}
