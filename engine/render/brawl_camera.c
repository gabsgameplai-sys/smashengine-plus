// brawl_camera.c — Brawl's in-match camera (see brawl_camera.h). Presentation only.
#include "brawl_camera.h"

#include <math.h>
#include <string.h>

// The game's camera constants (the boot archive's block cmAIController::setCameraParam copies, gfBootTask::processDefault
// 0x80017FCC; read off the probe, claim brawl.camera.ai-params).
#define K_TILT_MAX 5.0F         // +0xC0: degrees the box's height can tilt the camera up
#define K_TILT_MIN (-7.0F)      // +0xC4: and down
#define K_TILT_BIAS (-30.0F)    // +0xBC
#define K_YAW_MAX 3.5F          // +0xC8: degrees
#define K_YAW_MIN (-3.5F)       // +0xCC
#define K_TILT_SIZE_LO 60.0F    // +0xD8 / +0xDC: the box size between which the tilt factor blends from +0xD0 (0) to +0xD4
#define K_TILT_SIZE_HI 120.0F
#define K_TILT_F_LO 0.0F
#define K_TILT_F_HI 0.0681999996F
#define K_AT_RATE_LO 0.05F      // +0xE0 / +0xE4: the interest's follow rate for a small / large box
#define K_AT_RATE_HI 0.1F
#define K_AT_SIZE_LO 120.0F     // +0xE8 / +0xEC
#define K_AT_SIZE_HI 900.0F
#define K_EYE_RATE 0.15F        // +0xF0
#define K_FOV_RATE 0.1F         // +0xF8
#define K_SHIFT_SLOW 0.2F       // +0x95 bit 7: the eye's follow slows to 0.2 of its rate when settled, and while zooming in
#define K_SHIFT_FRAMES 30
#define K_DEG 57.29578F
#define BCAM_FIXED_DIST 1.0F   // widescreen (4:3: 1.1666666)
#define K_RAD 0.017453292F
#define K_QUARTER_PI 0.7853982F

static f32 minf(f32 a, f32 b) { return a < b ? a : b; }
static f32 maxf(f32 a, f32 b) { return a > b ? a : b; }
static f32 clampf(f32 v, f32 lo, f32 hi) { return minf(maxf(v, lo), hi); }

typedef struct Rect { f32 minx, miny, maxx, maxy; f32 dist; s32 n; } Rect;

// The extra margin the bubble table gives with the number of subjects (tbl_80454D88).
static f32 bubble_scale(s32 n)
{
    static const f32 t[5] = { 0.0F, 1.5F, 1.32F, 1.16F, 1.0F };
    return (n >= 0 && n < 5) ? t[n] : 1.0F;
}

// cmSubject::shiftRange (dt = 1): the extents ease to their target by a tenth of the gap, whole when it is small.
static void ease(f32 *cur, f32 target)
{
    f32 d = target - *cur, s = d;
    if (fabsf(s) > 0.2F) s = d * 0.1F;
    *cur += s;
}

// cmCameraParam::getViewRangeNormal, with its tail (the priority-3 subjects' room). `range` is the clamp (left, right,
// top, bottom); `cur_dist` the current eye's z (cmCameraParam +0x20), `fov_deg` the current field of view.
static Rect view_range(const BrawlCamStage *st, const BrawlCam *c, const BrawlCamSubject *sub, s32 n, f32 cur_dist, f32 fov_deg, const f32 *range)
{
    Rect r;
    memset(&r, 0, sizeof r);
    r.n = n;
    if (n <= 0) {
        // no subject on: a box of 40 around the stage's start point
        r.maxy = st->centre[1] + 40.0F, r.maxx = st->centre[0] + 40.0F, r.miny = st->centre[1] - 40.0F, r.minx = st->centre[0] - 40.0F;
        return r;
    }
    f32 L = range[0], R = range[1], T = range[2], B = range[3];
    f32 scale = bubble_scale(n) * st->bubble;
    f32 minx = 3.4028235e38F, miny = 3.4028235e38F, maxx = -3.4028235e38F, maxy = -3.4028235e38F;
    f32 low = 3.4028235e38F, high = -3.4028235e38F;   // the bottom / top of the priority-3 subjects
    for (s32 i = 0; i < n; i++) {
        const BrawlCamSubject *s = &sub[i];
        f32 ex[4] = { s->left, s->right, s->top, s->bottom };
        for (s32 k = 0; k < BCAM_MAX_SUBJECTS; k++)
            if (c->sub[k].used && c->sub[k].id == s->id) {
                for (int q = 0; q < 4; q++) ex[q] = c->sub[k].cur[q];
                break;
            }
        f32 cx = clampf(s->pos.x, L, R), cy = clampf(s->pos.y, B, T);
        f32 left = clampf(cx + ex[0] * scale, L, R), right = clampf(cx + ex[1] * scale, L, R);
        f32 top = clampf(cy + ex[2] * scale, B, T), bottom = clampf(cy + ex[3] * scale, B, T);
        minx = minf(minx, left), miny = minf(miny, bottom), maxx = maxf(maxx, right), maxy = maxf(maxy, top);
        low = minf(low, bottom), high = maxf(high, top);
    }
    // the room above and below the fighters (every fighter is priority 3)
    f32 e25 = fabsf(cur_dist) * tanf(K_RAD * 0.5F * fov_deg);
    f32 e26 = low - 0.38F * e25, e27 = high + 0.1F * e25;
    f32 e28 = minf(e27, T) - maxy;
    f32 e29 = -(maxf(e26, B) - miny);
    f32 e30 = minf(e28, 10.0F), e31 = minf(e29, 40.0F);
    f32 e32 = 0.8F * e31, e33 = maxf(e32, e30);
    if (e33 > 0.0F) maxy = minf(maxy + e33, T);
    if (e31 > 0.0F) miny = maxf(miny - e31, B);
    r.minx = minx, r.miny = miny, r.maxx = maxx, r.maxy = maxy;
    return r;
}

// The aspect framed for: Brawl's, or another game's (BrawlCamStage.aspect)
static f32 st_aspect(const BrawlCamStage *st) { return st->aspect > 0.0F ? st->aspect : BCAM_ASPECT; }

// cmCameraParam::getDistNormal
static void dist_normal(const BrawlCamStage *st, Rect *r, f32 fov_deg)
{
    f32 t = tanf(K_RAD * (0.5F * fov_deg));
    f32 h = r->maxy - r->miny, w = r->maxx - r->minx;
    f32 d = maxf(w / (st_aspect(st) * (2.0F * t)), h / (2.0F * t));
    d = maxf(d, st->min_dist);
    r->dist = minf(d, st->max_dist);
}

// cmAIController::getYAngle
static f32 y_angle(const BrawlCamStage *st, const Rect *r)
{
    f32 w = r->maxx - r->minx, h = r->maxy - r->miny, e3 = maxf(w, h), f5;
    if (e3 >= K_TILT_SIZE_HI) f5 = K_TILT_F_HI;
    else if (e3 <= K_TILT_SIZE_LO) f5 = K_TILT_F_LO;
    else f5 = K_TILT_F_LO + (K_TILT_F_HI - K_TILT_F_LO) * ((e3 - K_TILT_SIZE_LO) / (K_TILT_SIZE_HI - K_TILT_SIZE_LO));
    f32 c = st->centre[1];
    f32 e5 = -(K_RAD * (st->y_k * (c + ((r->miny - c) + (r->maxy - c)) * (0.5F - f5) + K_TILT_BIAS)));
    f32 e6 = maxf(e5, K_RAD * K_TILT_MIN);
    return minf(e6, K_RAD * K_TILT_MAX) + st->tilt;
}

// cmAIController::getXZAngle
static f32 xz_angle(const BrawlCamStage *st, const Rect *r)
{
    f32 e1 = K_RAD * (st->xz_k * (0.5F * (r->minx + r->maxx) - st->centre[0]));
    return minf(maxf(-e1, K_RAD * K_YAW_MIN), K_RAD * K_YAW_MAX);
}

// cmAIController::getEyeAtTargetNormal (the stage block's own limits; no user minimum): the target interest and eye.
static void eye_at_target(const BrawlCamStage *st, const Rect *r, f32 fov_deg, const f32 *range, f32 at[3], f32 eye[3])
{
    f32 t2 = y_angle(st, r), hf = 0.5F * K_RAD * fov_deg;
    f32 t3 = tanf(hf + t2), t4 = tanf(hf - t2);
    f32 h = r->maxy - r->miny, w = r->maxx - r->minx;
    f32 e3 = BCAM_FRAME_Y * t3 + BCAM_FRAME_Y * t4;
    f32 e4 = (range[2] - range[3]) / e3;
    f32 dh = h / e3;
    f32 e5 = BCAM_FRAME_Y * (dh * tanf(t2));
    f32 aty = e5 + (r->maxy - dh * (BCAM_FRAME_Y * t3));
    f32 t6 = xz_angle(st, r);
    f32 A = st_aspect(st);
    f32 e7 = BCAM_FRAME_X * (A * tanf(hf - t6));
    f32 dw = w / (e7 + BCAM_FRAME_X * (A * tanf(hf + t6)));
    f32 e9 = BCAM_FRAME_X * (A * (dw * tanf(t6)));
    f32 atx = r->maxx - dw * e7 - e9;
    f32 d = maxf(dw, dh);
    d = maxf(d, st->min_dist);
    d = minf(d, st->max_dist);
    f32 f30 = e5;
    if (dh < d) {
        f30 = BCAM_FRAME_Y * (minf(d, e4) * tanf(t2));
        // (Ultimate) the vertical room the width leaves: the view rises by the stage's offset for the distance
        if (st->off_k > 0.0F && st->off_y[2] > st->off_y[0]) {
            f32 u = clampf((d - st->off_y[0]) / (st->off_y[2] - st->off_y[0]), 0.0F, 1.0F);
            aty += st->off_k * (st->off_y[1] + (st->off_y[3] - st->off_y[1]) * u) * d * tanf(hf);
        }
    }
    at[0] = atx, at[1] = aty, at[2] = 0.0F;
    eye[0] = atx + e9, eye[1] = aty - f30, eye[2] = d;
}

static void rot_x(f32 v[3], f32 a)
{
    f32 c = cosf(a), s = sinf(a), y = v[1] * c - v[2] * s, z = v[1] * s + v[2] * c;
    v[1] = y, v[2] = z;
}

static void rot_y(f32 v[3], f32 a)
{
    f32 c = cosf(a), s = sinf(a), x = v[0] * c + v[2] * s, z = -v[0] * s + v[2] * c;
    v[0] = x, v[2] = z;
}

// The shift that brings [mn, mx] into [lo, hi] (centred when it's wider).
static f32 shift_into(f32 lo, f32 hi, f32 mn, f32 mx)
{
    if (mx - mn >= hi - lo) return 0.5F * ((lo - mn) + (hi - mx));
    if (lo - mn > 0.0F) return lo - mn;
    if (hi - mx < 0.0F) return hi - mx;
    return 0.0F;
}

// cmAIController::correctRangeEyeAt: the four corner rays of the view meet the z = 0 plane in a quad; the eye and interest
// move together (x, y) so that the quad lies inside `range` (left, right, top, bottom). `fx`, `fy` scale the half-extents.
static void correct_range(f32 eye[3], f32 at[3], const f32 *range, f32 fov_rad, f32 aspect, f32 fx, f32 fy)
{
    f32 d[3] = { at[0] - eye[0], at[1] - eye[1], at[2] - eye[2] };
    if (d[0] * d[0] + d[1] * d[1] + d[2] * d[2] <= 1.1920929e-07F) return;
    f32 t1 = atan2f(d[1], -d[2]), t2 = atan2f(-d[0], -d[2]);
    if (fabsf(t1) > K_QUARTER_PI || fabsf(t2) > K_QUARTER_PI) return;
    f32 th = tanf(0.5F * fov_rad), hx = th * aspect * fx, hy = th * fy;
    const f32 cs[4][2] = { { -hx, hy }, { hx, hy }, { -hx, -hy }, { hx, -hy } };
    f32 minx = 0, miny = 0, maxx = 0, maxy = 0;
    for (int i = 0; i < 4; i++) {
        f32 v[3] = { cs[i][0], cs[i][1], -1.0F };
        rot_x(v, t1);
        rot_y(v, t2);
        if (v[2] > -0.0001F) return;
        f32 s = -eye[2] / v[2], px = v[0] * s + eye[0], py = v[1] * s + eye[1];
        if (i == 0) minx = maxx = px, miny = maxy = py;
        else minx = minf(minx, px), maxx = maxf(maxx, px), miny = minf(miny, py), maxy = maxf(maxy, py);
    }
    f32 sx = shift_into(range[0], range[1], minx, maxx), sy = shift_into(range[3], range[2], miny, maxy);
    eye[0] += sx, eye[1] += sy;
    at[0] += sx, at[1] += sy;
}

void brawl_cam_reset(BrawlCam *c) { memset(c, 0, sizeof *c); }

void brawl_cam_step(BrawlCam *c, const BrawlCamStage *st, const BrawlCamSubject *sub, s32 n, bool snap)
{
    if (n > BCAM_MAX_SUBJECTS) n = BCAM_MAX_SUBJECTS;
    // cmSubjectList::update: the shown subjects' extents ease to their targets; a subject new to the list (or one that
    // was off) starts on them
    for (int k = 0; k < BCAM_MAX_SUBJECTS; k++) c->sub[k].seen = false;
    for (s32 i = 0; i < n; i++) {
        int k = -1, free_k = -1;
        for (int q = 0; q < BCAM_MAX_SUBJECTS; q++) {
            if (c->sub[q].used && c->sub[q].id == sub[i].id) k = q;
            else if (!c->sub[q].used && free_k < 0) free_k = q;
        }
        f32 tgt[4] = { sub[i].left, sub[i].right, sub[i].top, sub[i].bottom };
        if (k < 0) {
            if (free_k < 0) continue;
            k = free_k;
            c->sub[k].used = true, c->sub[k].id = sub[i].id;
            memcpy(c->sub[k].cur, tgt, sizeof tgt);
        } else if (snap) {
            memcpy(c->sub[k].cur, tgt, sizeof tgt);
        } else {
            for (int q = 0; q < 4; q++) ease(&c->sub[k].cur[q], tgt[q]);
        }
        c->sub[k].seen = true;
    }
    // (a subject that was not shown this tick forgets its extents: it starts on its target when it is shown again)
    for (int k = 0; k < BCAM_MAX_SUBJECTS; k++)
        if (c->sub[k].used && !c->sub[k].seen) c->sub[k].used = false;

    f32 fov_t = st->fov * K_DEG;
    f32 range[4] = { st->range[0], st->range[1], st->range[2], st->range[3] };
    if (!c->init) {
        c->fov = fov_t;
        c->eye[2] = 100.0F;
        snap = true;
    }
    // updateFovyNormal
    c->fov += K_FOV_RATE * (fov_t - c->fov);
    Rect r = view_range(st, c, sub, n, c->eye[2], c->fov, range);
    dist_normal(st, &r, fov_t);
    f32 at_t[3], eye_t[3];
    eye_at_target(st, &r, fov_t, range, at_t, eye_t);
    correct_range(eye_t, at_t, range, K_RAD * fov_t, st_aspect(st), st->range_fx > 0.0F ? st->range_fx : BCAM_FRAME_X,
                  st->range_fy > 0.0F ? st->range_fy : BCAM_FRAME_Y);
    c->box[0] = r.minx, c->box[1] = r.miny, c->box[2] = r.maxx, c->box[3] = r.maxy;
    c->nshown = n;
    memcpy(c->at_target, at_t, sizeof at_t);
    memcpy(c->eye_target, eye_t, sizeof eye_t);

    if (st->min_dist > 0.0F && st->min_dist == st->max_dist) {
        // a fixed camera ([cmAIController + 8] >> 24 == 1: Jungle Japes, Mario Bros., Famicom; here told by the stage's one
        // distance): on the stage's centre from min_dist away, tilted by the stage's tilt, its own field of view; no smoothing
        f32 d = st->min_dist * BCAM_FIXED_DIST;
        c->at[0] = st->centre[0], c->at[1] = st->centre[1], c->at[2] = st->centre[2];
        c->eye[0] = st->centre[0], c->eye[1] = st->centre[1] - d * tanf(st->tilt), c->eye[2] = st->centre[2] + d;
        c->fov = fov_t;
        memcpy(c->at_target, c->at, sizeof c->at);
        memcpy(c->eye_target, c->eye, sizeof c->eye);
        c->shift_state = 1, c->shift_count = 0;
        c->init = true;
        return;
    }
    if (snap) {
        memcpy(c->at, at_t, sizeof at_t);
        memcpy(c->eye, eye_t, sizeof eye_t);
        c->fov = fov_t;
        c->shift_state = 1, c->shift_count = 0;
        c->init = true;
        return;
    }
    c->at[2] = 0.0F;
    f32 ts = st->time_scale > 0.0F ? st->time_scale : 1.0F;   // (the block's tick length, 1)
    // getAtShiftNormal
    f32 size = n ? maxf(r.maxx - r.minx, r.maxy - r.miny) : 99999.0F, rate;
    if (size > K_AT_SIZE_HI) rate = K_AT_RATE_HI;
    else if (size < K_AT_SIZE_LO) rate = K_AT_RATE_LO;
    else rate = K_AT_RATE_LO + (K_AT_RATE_HI - K_AT_RATE_LO) * ((size - K_AT_SIZE_LO) / (K_AT_SIZE_HI - K_AT_SIZE_LO));
    rate = clampf(rate * ts, 0.0001F, 1.0F);
    c->at[0] += (at_t[0] - c->at[0]) * rate;
    c->at[1] += (at_t[1] - c->at[1]) * rate;
    // getEyeShiftNormal
    f32 dz = eye_t[2] - c->eye[2];
    if (dz < st->zoom_still) {
        if (c->shift_state == 1) c->shift_state = 2, c->shift_count = 0;
        else if (c->shift_state == 2 && ++c->shift_count + 1 > K_SHIFT_FRAMES) c->shift_state = 0;
    } else {
        c->shift_state = 1;
    }
    if (c->shift_state != 2) {
        c->shift_count = 0;
        f32 k = minf(1.0F, K_EYE_RATE * (c->shift_state == 0 ? ts * K_SHIFT_SLOW : ts)), kxy = st->eye_xy_full ? minf(1.0F, K_EYE_RATE * ts) : k;
        c->eye[0] += (eye_t[0] - c->eye[0]) * kxy;
        c->eye[1] += (eye_t[1] - c->eye[1]) * kxy;
        c->eye[2] += (eye_t[2] - c->eye[2]) * k;
    } else {
        f32 k = minf(1.0F, K_EYE_RATE * (ts * K_SHIFT_SLOW)), zs = dz * k, kxy = st->eye_xy_full ? minf(1.0F, K_EYE_RATE * ts) : k;
        if (c->shift_count != K_SHIFT_FRAMES) zs *= 1.0F / (f32)(K_SHIFT_FRAMES - c->shift_count);
        c->eye[0] += (eye_t[0] - c->eye[0]) * kxy;
        c->eye[1] += (eye_t[1] - c->eye[1]) * kxy;
        c->eye[2] += zs;
    }
    // the current view stays inside the blast zone
    correct_range(c->eye, c->at, st->dead, K_RAD * c->fov, st_aspect(st), 1.0F, 1.0F);
}

BrawlCamPose brawl_cam_pose(const BrawlCam *c)
{
    BrawlCamPose p = { { c->eye[0], c->eye[1], c->eye[2] }, { c->at[0], c->at[1], c->at[2] }, c->fov };
    return p;
}

// --- the entrance camera ---------------------------------------------------------------------------------------------------------
// ref: stOperatorAppearanceFighter::__ct / startAppearance / isAppearance / processBegin (lifted, tools/brawl_lift.py); the constants
// are the .rodata at 0x80ADAB88 (55 the first shot's wait, 0.2 / 0.0833 the speeds, 25 / 205 / 75 / 35 / 25 the holds by count,
// the phase table at 0x80ADABE0).

#define EC_CLOSE_UP 10.0F       // +0x54: the eye above the interest (and the interest above the start position)
#define EC_CLOSE_DIST 140.0F    // +0x58: the eye in front of it
#define EC_FIRST_WAIT 55        // the first shot's still time before its move
#define EC_FIRST_TICK (-2)      // the first shot's choice (the first player's entrance is on tick -1, the operator's phase 2)
static const s32 kEcHold[5] = { 25, 205, 75, 35, 25 };   // by the number of shots (players)

static u32 ec_rand(u32 *s)
{
    // xorshift32 (a fixed stream from the seed: presentation)
    u32 x = *s;
    x ^= x << 13, x ^= x >> 17, x ^= x << 5;
    return *s = x;
}
static f32 ec_randf(u32 *s) { return (f32)(ec_rand(s) >> 8) * (1.0F / 16777216.0F); }

static void ec_bezier(const f32 p[4][3], f32 t, f32 out[3])
{
    f32 u = 1.0F - t, b0 = u * u * u, b1 = 3.0F * t * u * u, b2 = 3.0F * t * t * u, b3 = t * t * t;
    for (int i = 0; i < 3; i++) out[i] = b0 * p[0][i] + b1 * p[1][i] + b2 * p[2][i] + b3 * p[3][i];
}

// The operator's phase on tick t (processBegin): 2..4 the players coming in (a new shot may jump to the overview), 5 the one tick
// after the last step (an overview chosen then never moves), 6 the wait for GO, 7 over. Its clock is t + 1 (0 on tick -1).
static s32 ec_phase(s32 t, s32 n)
{
    s32 clk = t + 1;
    if (clk >= 210) return 7;                                                  // 3.5 s
    s32 last = n >= 2 ? 90 * n / (n - 1) : 120;                                // the step after the last entrance (2.0 s alone)
    if (clk < last) return 2;
    return clk == last ? 5 : 6;
}

BrawlCamPose brawl_entry_cam(const BrawlEntryCam *in, s32 tick)
{
    s32 n = in->n < 1 ? 1 : in->n > BCAM_ENTRY_MAX ? BCAM_ENTRY_MAX : in->n;
    u32 rs = in->seed ^ 0x9E3779B9u;
    if (!rs) rs = 1;
    // the shots' targets (startAppearance): each player's start position, 10 up
    f32 pt[BCAM_ENTRY_MAX][3];
    for (s32 i = 0; i < n; i++) pt[i][0] = in->point[i][0], pt[i][1] = in->point[i][1] + EC_CLOSE_UP, pt[i][2] = in->point[i][2];
    if (ec_randf(&rs) < 0.3F) {   // drop a visit or two
        if (n == 3) memcpy(pt[1], ec_randf(&rs) < 0.5F ? pt[0] : pt[2], sizeof pt[1]);
        else if (n == 4) {
            memcpy(pt[1], pt[0], sizeof pt[1]);
            if (ec_randf(&rs) < 0.5F) memcpy(pt[3], pt[2], sizeof pt[3]);
            else memcpy(pt[2], pt[3], sizeof pt[2]);
        }
    }
    const s32 hold = kEcHold[n < 5 ? n : 0];
    const f32 ov_at[3] = { in->overview.at.x, in->overview.at.y, in->overview.at.z };
    const f32 ov_eye[3] = { in->overview.eye.x, in->overview.eye.y, in->overview.eye.z };
    // the camera starts on the first player
    f32 at[3] = { pt[0][0], pt[0][1], pt[0][2] };
    f32 eye[3] = { pt[0][0], pt[0][1] + EC_CLOSE_UP, pt[0][2] + EC_CLOSE_DIST };
    f32 cat[4][3], ceye[4][3];
    s32 idx = 0, wait = 0;
    bool moving = false, skip = false, first = false;
    f32 u = 0.0F, speed = 0.0F;
    for (s32 t = EC_FIRST_TICK; t <= tick; t++) {
        s32 ph = t == EC_FIRST_TICK ? 1 : ec_phase(t, n);
        if (ph == 7) break;   // (the operator stops moving it; the VS camera takes over)
        if (!moving) {   // the next shot
            if (ph != 1 && ph != 6 && ec_randf(&rs) < 0.2F) skip = true;
            if (skip) idx = n + 1;
            bool ov = idx >= n;
            const f32 *ta = ov ? ov_at : pt[idx];
            idx++;
            first = idx == 1;
            memcpy(cat[0], at, sizeof at), memcpy(ceye[0], eye, sizeof eye);
            if (!ov) {   // to a player: every control point on the target
                f32 te[3] = { ta[0], ta[1] + EC_CLOSE_UP, ta[2] + EC_CLOSE_DIST };
                for (int k = 1; k < 4; k++) memcpy(cat[k], ta, sizeof cat[k]), memcpy(ceye[k], te, sizeof ceye[k]);
                speed = 0.2F;
            } else {     // to the overview: ease in and out
                memcpy(cat[1], at, sizeof at), memcpy(ceye[1], eye, sizeof eye);
                memcpy(cat[2], ov_at, sizeof ov_at), memcpy(cat[3], ov_at, sizeof ov_at);
                memcpy(ceye[2], ov_eye, sizeof ov_eye), memcpy(ceye[3], ov_eye, sizeof ov_eye);
                speed = (skip ? 6 : ph) == 5 ? 0.0F : 1.0F / 30.0F;
            }
            u = 0.0F, wait = 0, moving = true;
        } else {
            if (first) {
                if (++wait >= EC_FIRST_WAIT) u += speed;
            } else
                u += speed;
            if (u >= 1.0F && ++wait >= hold) moving = false;
        }
        f32 k = u < 1.0F ? u : 1.0F;
        ec_bezier(cat, k, at);
        ec_bezier(ceye, k, eye);
        if (!moving) u = 0.0F;
    }
    BrawlCamPose p = { { eye[0], eye[1], eye[2] }, { at[0], at[1], at[2] }, in->fovy_deg };
    return p;
}
