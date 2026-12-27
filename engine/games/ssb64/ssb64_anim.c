// ssb64_anim.c — SSB64 fighter animations ("figatree" files) -> core Clips.
//
// A figatree file starts with a table of per-joint stream pointers (joint 1 = TransN first),
// followed by AObjEvent16 command streams. We run the game's own command semantics over each
// stream once (ref: ssb64 src/ft/ftanim.c:ftAnimParseDObjFigatree) and record every change to a
// track as a timed segment, so the core can evaluate the clip at any time.
//
// A TraI track (translation along a spline path; ref: src/sys/objanim.c gcPlayDObjAnimJoint) is a
// scalar segment track whose value, clamped to [0, 1], is a position along the SYInterpDesc curve
// the stream's SetTranslateInterp names. The core has no spline form, so it is baked here into
// sampled TraX/TraY/TraZ tracks: the game's curve evaluated at every whole frame (the sim then
// interpolates linearly between frames; exact at whole frames, which is all anim_speed 1 visits).
#include "ssb64_anim.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// ref: ssb64 src/ft/ftanim.c:ftAnimGetTargetValue (fixed-point scales per track family)
static f32 target_value(s16 arg, int track, int is_rate)
{
    static const f32 fracs[] = {
        1.0F / 512.0F, 1.0F / 4.0F, 1.0F / 4096.0F, 1.0F / 16384.0F - (3.0F / 1000000000000.0F),
        1.0F / 512.0F, 1.0F / 32.0F, 1.0F / 8192.0F, 1.0F / 16384.0F - (3.0F / 1000000000000.0F),
    };
    int id;
    if (track >= 1 && track <= 3) id = 0;        // rotation
    else if (track >= 5 && track <= 7) id = 1;   // translation
    else if (track >= 8 && track <= 10) id = 2;  // scale
    else id = 3;                                  // TraI
    if (is_rate) id += 4;
    f32 ret = arg;
    return ret * fracs[id];
}

// Figatree track numbering (nGCAnimTrack*): 1..3 rot, 4 TraI, 5..7 tra, 8..10 sca.
static int track_channel(int track)
{
    static const int map[11] = { -1, SM_CH_ROT_X, SM_CH_ROT_Y, SM_CH_ROT_Z, -1, SM_CH_TRA_X, SM_CH_TRA_Y,
                                 SM_CH_TRA_Z, SM_CH_SCA_X, SM_CH_SCA_Y, SM_CH_SCA_Z };
    return (track >= 1 && track <= 10) ? map[track] : -1;
}

enum { EV_END, EV_BLOCK, EV_SETVAL_BLOCK, EV_SETVAL, EV_SETVALRATE_BLOCK, EV_SETVALRATE, EV_SETTARGETRATE,
       EV_SETVAL0RATE_BLOCK, EV_SETVAL0RATE, EV_SETVALAFTER_BLOCK, EV_SETVALAFTER, EV_LENGTH_ADD,
       EV_SET_TRANSLATE_INTERP, EV_LOOP, EV_SET_FLAGS };

typedef struct TrackBuild {
    AnimSeg cur;          // the aobj's current interpolation state
    AnimSeg *segs;
    int n, cap;
    int used;
} TrackBuild;

static void push_seg(TrackBuild *tb, f32 t)
{
    if (tb->n == tb->cap) {
        tb->cap = tb->cap ? tb->cap * 2 : 8;
        tb->segs = realloc(tb->segs, sizeof *tb->segs * (size_t)tb->cap);
    }
    tb->cur.t_from = t;
    // A later command at the same instant replaces the segment rather than stacking.
    if (tb->n && tb->segs[tb->n - 1].t_from == t) tb->segs[tb->n - 1] = tb->cur;
    else tb->segs[tb->n++] = tb->cur;
    tb->used = 1;
}

// One track-setting command's effect on a track's interpolation state (shared by the two stream formats: the
// figatree's AObjEvent16 and the AObjEvent32 of the Appear motions; ref: ftanim.c ftAnimParseDObjFigatree and
// objanim.c gcParseDObjAnimJoint, which run the same cases). `value` and `rate` are the command's values already
// scaled (an op that takes none leaves them unused); `payload` is its wait.
static void apply_op(TrackBuild *tb, int op, f32 payload, f32 T, f32 value, f32 rate)
{
    AnimSeg *s = &tb->cur;
    switch (op) {
    case EV_SETVAL0RATE_BLOCK: case EV_SETVAL0RATE:
        s->value_base = s->value_target;
        s->value_target = value;
        s->rate_base = s->rate_target;
        s->rate_target = 0.0F;
        s->kind = SM_SEG_CUBIC;
        if (payload != 0.0F) s->length_inv = 1.0F / payload;
        s->t0 = T;
        break;
    case EV_SETVAL_BLOCK: case EV_SETVAL:
        s->value_base = s->value_target;
        s->value_target = value;
        s->kind = SM_SEG_LINEAR;
        if (payload != 0.0F) s->rate_base = (s->value_target - s->value_base) / payload;
        s->t0 = T;
        s->rate_target = 0.0F;
        break;
    case EV_SETVALRATE_BLOCK: case EV_SETVALRATE:
        s->value_base = s->value_target;
        s->value_target = value;
        s->rate_base = s->rate_target;
        s->rate_target = rate;
        s->kind = SM_SEG_CUBIC;
        if (payload != 0.0F) s->length_inv = 1.0F / payload;
        s->t0 = T;
        break;
    case EV_SETTARGETRATE:
        s->rate_target = rate;
        break;
    case EV_SETVALAFTER_BLOCK: case EV_SETVALAFTER:
        s->value_base = s->value_target;
        s->value_target = value;
        s->kind = SM_SEG_STEP;
        s->length_inv = payload;
        s->t0 = T;
        s->rate_target = 0.0F;
        break;
    case EV_LENGTH_ADD:
        s->t0 -= payload;   // aobj->length += payload
        break;
    }
    push_seg(tb, T);
}

static u16 rd_u16(DataPtr p) { return be_u16(p); }
static s16 rd_s16(DataPtr p) { return be_s16(p); }

// Time at which each stream position was first reached, for resolving loop targets.
enum { MAXPOS = 4096 };
typedef struct Seen { f32 t[MAXPOS]; DataPtr p[MAXPOS]; } Seen;

// SetTranslateInterp: from time t, the TraI track moves along the curve at `desc`.
enum { MAXINTERP = 16 };
typedef struct InterpSet { f32 t; DataPtr desc; } InterpSet;
typedef struct InterpList { InterpSet set[MAXINTERP]; int n; } InterpList;

// Parse one joint's stream. Returns the stream's end time; sets *loop_t (>=0) if it loops.
static f32 parse_joint(DataPtr stream, TrackBuild tracks[11], f32 *loop_t, bool *unsupported, Seen *seen,
                       InterpList *interp)
{
    f32 *seen_t = seen->t;
    DataPtr *seen_p = seen->p;
    int nseen = 0;

    f32 T = 0.0F;
    DataPtr cur = stream;
    *loop_t = -1.0F;

    for (int guard = 0; guard < 100000; guard++) {
        if (nseen < MAXPOS) { seen_p[nseen] = cur; seen_t[nseen] = T; nseen++; }
        u16 w = rd_u16(cur);
        int op = w >> 11;
        u32 flags = (w >> 1) & 0x3FF;
        f32 payload = 0.0F;

        switch (op) {
        case EV_SETVAL0RATE_BLOCK: case EV_SETVAL0RATE:
        case EV_SETVAL_BLOCK: case EV_SETVAL:
        case EV_SETVALRATE_BLOCK: case EV_SETVALRATE:
        case EV_SETVALAFTER_BLOCK: case EV_SETVALAFTER:
        case EV_SETTARGETRATE: case EV_LENGTH_ADD: {
            int toggle = w & 1;
            cur += 2;
            if (toggle) { payload = rd_u16(cur); cur += 2; }
            for (int i = 0; i < 10 && flags; i++, flags >>= 1) {
                if (!(flags & 1)) continue;
                int track = i + 1;
                TrackBuild *tb = &tracks[track];
                f32 value = 0.0F, rate = 0.0F;
                switch (op) {
                case EV_SETTARGETRATE:
                    rate = target_value(rd_s16(cur), track, 1); cur += 2;
                    break;
                case EV_LENGTH_ADD:
                    break;
                case EV_SETVALRATE_BLOCK: case EV_SETVALRATE:
                    value = target_value(rd_s16(cur), track, 0); cur += 2;
                    rate = target_value(rd_s16(cur), track, 1); cur += 2;
                    break;
                default:
                    value = target_value(rd_s16(cur), track, 0); cur += 2;
                    break;
                }
                apply_op(tb, op, payload, T, value, rate);
            }
            if (op == EV_SETVAL0RATE_BLOCK || op == EV_SETVAL_BLOCK || op == EV_SETVALRATE_BLOCK ||
                op == EV_SETVALAFTER_BLOCK)
                T += payload;
            break;
        }
        case EV_BLOCK:
            cur += 2;
            if (w & 1) { T += rd_u16(cur); cur += 2; }
            break;
        case EV_SET_FLAGS:
            cur += 2;
            if (w & 1) { T += rd_u16(cur); cur += 2; }
            break;
        case EV_SET_TRANSLATE_INTERP: {
            // interpolate = the offset word's address + its value in bytes (event16 + s / 2)
            cur += 2;
            DataPtr desc = cur + (rd_s16(cur) / 2) * 2;
            cur += 2;
            if (interp->n && interp->set[interp->n - 1].t == T) interp->set[interp->n - 1].desc = desc;
            else if (interp->n < MAXINTERP) interp->set[interp->n++] = (InterpSet){ T, desc };
            else *unsupported = true;
            break;
        }
        case EV_LOOP: {
            cur += 2;
            DataPtr target = cur + (rd_s16(cur) / 2) * 2;
            for (int k = 0; k < nseen; k++)
                if (seen_p[k] == target) { *loop_t = seen_t[k]; break; }
            if (*loop_t < 0.0F) *loop_t = 0.0F;
            return T;
        }
        case EV_END:
        default:
            return T;
        }
    }
    return T;
}

// --- the AObjEvent32 streams (the Appear motions) --------------------------------------------------
// ref: ssb64 src/sys/objanim.c:gcParseDObjAnimJoint. A command is one 32-bit word (opcode 7 bits, track flags 10
// bits, payload 15 bits) followed by one f32 per flagged track (two for the value-and-rate ops, and values are the
// track's own units: no fixed-point scale); Jump / SetAnim / SetInterp carry a pointer word.
enum { E32_END, E32_JUMP, E32_WAIT, E32_SETVAL_BLOCK, E32_SETVAL, E32_SETVALRATE_BLOCK, E32_SETVALRATE,
       E32_SETTARGETRATE, E32_SETVAL0RATE_BLOCK, E32_SETVAL0RATE, E32_SETVALAFTER_BLOCK, E32_SETVALAFTER,
       E32_LENGTH_ADD, E32_SETINTERP, E32_SETANIM, E32_SETFLAGS, E32_CALLBACK = 16, E32_CALLBACK_VALUES = 17 };

static f32 rd_f32(DataPtr p) { return be_f32(p); }

// What a parse met that a Clip can't hold (the importer's tool prints it): SetFlags (a DObj's hidden / no-texture
// bits) and the owner callbacks (16, 17).
typedef struct Skipped32 {
    u32 setflags, callbacks, setanim;
    int stream;                       // the stream being parsed
    int hide_stream, hide_t, show_t;  // the DObj hidden (flag 2) from frame hide_t, shown again at show_t (-1: not yet)
    int other_flags;                  // SetFlags that aren't that pattern
} Skipped32;

static f32 parse_joint32(DataPtr stream, TrackBuild tracks[11], f32 *loop_t, bool *unsupported, Seen *seen,
                         InterpList *interp, Skipped32 *skipped)
{
    static const u8 op16[] = {   // E32 opcode -> the EV_* the shared apply_op knows
        [E32_SETVAL_BLOCK] = EV_SETVAL_BLOCK, [E32_SETVAL] = EV_SETVAL, [E32_SETVALRATE_BLOCK] = EV_SETVALRATE_BLOCK,
        [E32_SETVALRATE] = EV_SETVALRATE, [E32_SETTARGETRATE] = EV_SETTARGETRATE,
        [E32_SETVAL0RATE_BLOCK] = EV_SETVAL0RATE_BLOCK, [E32_SETVAL0RATE] = EV_SETVAL0RATE,
        [E32_SETVALAFTER_BLOCK] = EV_SETVALAFTER_BLOCK, [E32_SETVALAFTER] = EV_SETVALAFTER, [E32_LENGTH_ADD] = EV_LENGTH_ADD,
    };
    int nseen = 0;
    f32 T = 0.0F;
    DataPtr cur = stream;
    *loop_t = -1.0F;

    for (int guard = 0; guard < 100000; guard++) {
        if (nseen < MAXPOS) { seen->p[nseen] = cur; seen->t[nseen] = T; nseen++; }
        u32 w = be_u32(cur);
        int op = (int)(w >> 25);
        u32 flags = (w >> 15) & 0x3FF;
        f32 payload = (f32)(w & 0x7FFF);
        cur += 4;

        switch (op) {
        case E32_SETVAL0RATE_BLOCK: case E32_SETVAL0RATE: case E32_SETVAL_BLOCK: case E32_SETVAL:
        case E32_SETVALRATE_BLOCK: case E32_SETVALRATE: case E32_SETVALAFTER_BLOCK: case E32_SETVALAFTER:
        case E32_SETTARGETRATE: case E32_LENGTH_ADD:
            for (int i = 0; i < 10 && flags; i++, flags >>= 1) {
                if (!(flags & 1)) continue;
                TrackBuild *tb = &tracks[i + 1];
                f32 value = 0.0F, rate = 0.0F;
                switch (op) {
                case E32_SETTARGETRATE: rate = rd_f32(cur); cur += 4; break;
                case E32_LENGTH_ADD: break;
                case E32_SETVALRATE_BLOCK: case E32_SETVALRATE:
                    value = rd_f32(cur); rate = rd_f32(cur + 4); cur += 8;
                    break;
                default: value = rd_f32(cur); cur += 4; break;
                }
                apply_op(tb, op16[op], payload, T, value, rate);
            }
            if (op == E32_SETVAL0RATE_BLOCK || op == E32_SETVAL_BLOCK || op == E32_SETVALRATE_BLOCK ||
                op == E32_SETVALAFTER_BLOCK)
                T += payload;
            break;
        case E32_WAIT:
            T += payload;
            break;
        case E32_SETFLAGS:
            skipped->setflags++;
            if ((flags & 2) && skipped->show_t < 0 && skipped->hide_stream < 0) skipped->hide_stream = skipped->stream, skipped->hide_t = (int)T;
            else if (!(flags & 2) && skipped->hide_stream == skipped->stream && skipped->show_t < 0) skipped->show_t = (int)T;
            else skipped->other_flags++;
            T += payload;
            break;
        case E32_CALLBACK:
            skipped->callbacks++;
            T += payload;
            break;
        case E32_CALLBACK_VALUES:
            skipped->callbacks++;
            T += payload;
            for (int i = 4; i < 14 && flags; i++, flags >>= 1)
                if (flags & 1) cur += 4;
            break;
        case E32_SETINTERP: {
            DataPtr desc = ssb64_data(be_u32(cur));
            cur += 4;
            if (interp->n && interp->set[interp->n - 1].t == T) interp->set[interp->n - 1].desc = desc;
            else if (interp->n < MAXINTERP) interp->set[interp->n++] = (InterpSet){ T, desc };
            else *unsupported = true;
            break;
        }
        case E32_JUMP: case E32_SETANIM: {
            // The stream carries on at the target (SetAnim also restarts the object's frame count: not a Clip's
            // business). Back to a place already passed it loops, and the clip ends at the first such jump.
            if (op == E32_SETANIM) skipped->setanim++;
            DataPtr target = ssb64_data(be_u32(cur));
            for (int k = 0; k < nseen; k++)
                if (seen->p[k] == target) { *loop_t = seen->t[k]; return T; }
            cur = target;
            break;
        }
        case E32_END:
        default:
            return T;
        }
    }
    return T;
}

// --- TraI: the game's spline path (ref: ssb64 src/sys/interp.c), evaluated at import ---------

enum { INTERP_LINEAR, INTERP_BEZIER_S3, INTERP_BEZIER, INTERP_CATROM };   // SYInterpKind

static Vec3f interp_point(DataPtr desc, int i)
{
    DataPtr p = ssb64_data(SYInterpDesc_points_v(desc)) + (u32)i * 12u;
    Vec3f v = { be_f32(p), be_f32(p + 4), be_f32(p + 8) };
    return v;
}

// The sum of four control points from index i, weighted by w[0..3].
static Vec3f interp_weigh(DataPtr desc, int i, const f32 w[4])
{
    Vec3f c[4], out;
    for (int k = 0; k < 4; k++) c[k] = interp_point(desc, i + k);
    out.x = c[0].x * w[0] + c[1].x * w[1] + c[2].x * w[2] + c[3].x * w[3];
    out.y = c[0].y * w[0] + c[1].y * w[1] + c[2].y * w[2] + c[3].y * w[3];
    out.z = c[0].z * w[0] + c[1].z * w[1] + c[2].z * w[2] + c[3].z * w[3];
    return out;
}

// ref: syInterpCubicSplineTimeFrac, with syInterpCubicBezierScale, syInterpBezier3Points and
// syInterpCatromCubicSpline. t outside [0, 1] leaves *out as it was.
static void interp_cubic_frac(Vec3f *out, DataPtr desc, f32 t)
{
    int kind = SYInterpDesc_kind(desc), last = SYInterpDesc_points_num(desc) - 1;
    f32 w[4];
    if (t < 0.0F || t > 1.0F) return;
    if (t < 1.0F) {
        t *= (f32)last;
        s16 frame = (s16)t;
        t -= frame;
        f32 sqt = t * t, cbt = sqt * t, subt = 1.0F - t, s = SYInterpDesc_unk04(desc);
        switch (kind) {
        case INTERP_LINEAR: {
            Vec3f a = interp_point(desc, frame), b = interp_point(desc, frame + 1);
            out->x = (b.x - a.x) * t + a.x;
            out->y = (b.y - a.y) * t + a.y;
            out->z = (b.z - a.z) * t + a.z;
            return;
        }
        case INTERP_BEZIER_S3:
            w[0] = (subt * subt) * subt;
            w[1] = 3.0F * t * (subt * subt);
            w[2] = 3.0F * sqt * subt;
            w[3] = sqt * t;
            *out = interp_weigh(desc, frame * 3, w);
            return;
        case INTERP_BEZIER:
            w[0] = (1.0F / 6.0F) * subt * subt * subt;
            w[1] = (1.0F / 6.0F) * (3.0F * cbt - 6.0F * sqt + 4.0F);
            w[2] = (1.0F / 6.0F) * (3.0F * (sqt - cbt + t) + 1.0F);
            w[3] = (1.0F / 6.0F) * cbt;
            *out = interp_weigh(desc, frame, w);
            return;
        case INTERP_CATROM:
            w[0] = (2.0F * sqt - cbt - t) * s;
            w[1] = (2.0F - s) * cbt + (s - 3.0F) * sqt + 1.0F;
            w[2] = (s - 2.0F) * cbt + (3.0F - 2.0F * s) * sqt + s * t;
            w[3] = (cbt - sqt) * s;
            *out = interp_weigh(desc, frame, w);
            return;
        }
        return;
    }
    switch (kind) {
    case INTERP_LINEAR: *out = interp_point(desc, last); return;
    case INTERP_BEZIER_S3: *out = interp_point(desc, last * 3); return;
    case INTERP_BEZIER:   // syInterpBezier3Points at t = 1
        w[0] = 0.0F;
        w[1] = (1.0F / 6.0F) * (3.0F - 6.0F + 4.0F);
        w[2] = (1.0F / 6.0F) * (3.0F * (1.0F - 1.0F + 1.0F) + 1.0F);
        w[3] = 1.0F / 6.0F;
        *out = interp_weigh(desc, last - 1, w);
        return;
    case INTERP_CATROM: *out = interp_point(desc, last + 1); return;
    }
}

// ref: syInterpGetQuartSum
static f32 quart_sum(f32 x, DataPtr cof)
{
    f32 sum = be_f32(cof) * (x * x * x * x) + be_f32(cof + 4) * (x * x * x) + be_f32(cof + 8) * (x * x) +
              be_f32(cof + 12) * x + be_f32(cof + 16);
    if (sum < 0.0F && sum > -0.001F) sum = 0.0F;
    return sm_sqrtf(sum);
}

// ref: syInterpGetCubicIntegralApprox (Simpson's rule over 8 intervals)
static f32 cubic_integral(f32 t, f32 f, DataPtr cof)
{
    f32 factor = (f - t) / 8, sum = 0.0F, ts = t + factor;
    for (int i = 2; i < 9; i++) {
        sum += ((i & 1) ? 2.0F : 4.0F) * quart_sum(ts, cof);
        ts += factor;
    }
    return ((quart_sum(t, cof) + sum + quart_sum(f, cof)) * factor) / 3.0F;
}

// ref: syInterpGetFracFrame (distance along the path -> curve parameter)
static f32 interp_frac_frame(DataPtr desc, f32 t)
{
    DataPtr kf = ssb64_data(SYInterpDesc_keyframes_v(desc));
    int n = SYInterpDesc_points_num(desc), id = 0;
    f32 frac = 0.0F, lo = 0.0F, hi = 1.0F, res, diff;
    while (id < n - 2 && be_f32(kf + (u32)(id + 1) * 4u) < t) id++;   // (the game has no bound)
    f32 k0 = be_f32(kf + (u32)id * 4u), k1 = be_f32(kf + (u32)(id + 1) * 4u);
    if (SYInterpDesc_kind(desc) == INTERP_LINEAR) {
        frac = (t - k0) / (k1 - k0);
    } else {
        DataPtr cof = ssb64_data(SYInterpDesc_quartics_v(desc)) + (u32)id * 20u;
        f32 ts = (t - k0) * SYInterpDesc_length(desc);
        do {
            frac = (lo + hi) / 2.0F;
            res = cubic_integral(lo, frac, cof);
            if (ts < (res + 0.00001F)) hi = frac;
            else { lo = frac; ts -= res; }
            diff = (lo < hi) ? -(lo - hi) : lo - hi;
            if (diff < 0.00001F) break;
        } while ((res + 0.00001F) < ts || ts < (res - 0.00001F));
    }
    return ((f32)id + frac) / ((f32)n - 1.0F);
}

// Bake a joint's TraI track into sampled TraX/TraY/TraZ tracks, one key per whole frame over
// [0, len] (the stream's end, after which the game stops playing the joint). Keys before the TraI
// track starts (kind None in the game, which writes nothing) hold its first position.
static int bake_trai(const TrackBuild *tb, const InterpList *interp, f32 len, u16 joint, AnimTrack *out)
{
    AnimTrack src = { .joint = joint, .form = SM_TRACK_SEGS, .nseg = (u16)tb->n, .seg = tb->segs };
    int nkeys = (int)len + 1;
    if (nkeys > U16_MAX) nkeys = U16_MAX;
    f32 *xyz[3];
    for (int c = 0; c < 3; c++) xyz[c] = malloc(sizeof(f32) * (size_t)nkeys);
    Vec3f pos = { 0.0F, 0.0F, 0.0F };
    for (int k = 0; k < nkeys; k++) {
        f32 t = (f32)k;
        int d = 0;
        for (int i = 1; i < interp->n; i++) if (interp->set[i].t <= t) d = i;
        f32 v = anim_track_eval(&src, t);
        if (v < 0.0F) v = 0.0F;
        else if (v > 1.0F) v = 1.0F;
        interp_cubic_frac(&pos, interp->set[d].desc, interp_frac_frame(interp->set[d].desc, v));
        xyz[0][k] = pos.x, xyz[1][k] = pos.y, xyz[2][k] = pos.z;
    }
    for (int c = 0; c < 3; c++)
        out[c] = (AnimTrack){ .joint = joint, .channel = (u8)(SM_CH_TRA_X + c), .form = SM_TRACK_SAMPLED,
                              .nseg = (u16)nkeys, .sample = xyz[c] };
    return 3;
}

// A clip from a header of per-joint stream pointers at `head` (vaddr), every stream inside [lo, lo + size). A figatree
// file's header is bounded by where its first stream begins (`bounded`); a table elsewhere has max_streams entries.
// `anim_file` names the file in messages.
static const Clip *clip_build(vaddr32 head, vaddr32 lo, uint32_t size, int max_streams, bool event32, bool bounded,
                              uint32_t anim_file)
{
    DataPtr base = ssb64_data(head);

    // Header: one stream pointer per joint of the fighter's tree, in tree order (ref:
    // lbcommon.c lbCommonAddFighterPartsFigatree), so at most max_streams of them. Other data
    // (a TraI curve's points, say) can sit between the header and the first stream, so where the
    // first stream begins only bounds the header.
    uint32_t first = bounded ? size : 0xFFFFFFFFu;
    int njoint = 0;
    for (uint32_t off = 0; off + 4 <= first && njoint < max_streams; off += 4, njoint++) {
        vaddr32 p = be_u32(base + off);
        if (p && (p < lo || p - lo >= size)) {
            fprintf(stderr, "ssb64: anim file %u: header entry %d (%08x) isn't in the file\n", anim_file, njoint, p);
            break;
        }
        if (bounded && p && p - lo < first) first = p - lo;
    }

    Clip *clip = calloc(1, sizeof *clip);
    AnimTrack *tracks = calloc((size_t)njoint * SM_CH_COUNT, sizeof *tracks);
    int ntracks = 0;
    f32 length = 0.0F, loop_t = -1.0F;
    bool unsupported = false;
    Skipped32 skipped = { .hide_stream = -1, .show_t = -1 };

    Seen *seen = malloc(sizeof *seen);
    for (int j = 0; j < njoint; j++) {
        vaddr32 p = be_u32(base + (uint32_t)j * 4);
        if (!p) continue;
        TrackBuild tb[11];
        memset(tb, 0, sizeof tb);
        for (int t = 0; t < 11; t++) tb[t].cur.length_inv = 1.0F;
        InterpList interp = { .n = 0 };
        f32 lt;
        skipped.stream = j;
        f32 len = event32 ? parse_joint32(ssb64_data(p), tb, &lt, &unsupported, seen, &interp, &skipped)
                          : parse_joint(ssb64_data(p), tb, &lt, &unsupported, seen, &interp);
        if (len > length) length = len;
        if (lt >= 0.0F) loop_t = lt;
        for (int t = 1; t <= 10; t++) {
            int ch = track_channel(t);
            if (!tb[t].used || ch < 0) continue;
            AnimTrack *tr = &tracks[ntracks++];
            tr->joint = (u16)j;       // entry j = fighter joint j+1 (entry 0 = TransN)
            tr->channel = (u8)ch;
            tr->nseg = (u16)tb[t].n;
            tr->seg = tb[t].segs;
            tb[t].segs = NULL;
        }
        if (tb[4].used) {
            // TraI with TraX/Y/Z on the same joint would have both write its translation, in the
            // joint's AObj order; no curve means the game would follow a NULL one. Neither is seen.
            if (!interp.n || tb[5].used || tb[6].used || tb[7].used) unsupported = true;
            else ntracks += bake_trai(&tb[4], &interp, len, (u16)j, &tracks[ntracks]);
        }
        for (int t = 0; t <= 10; t++) free(tb[t].segs);
    }
    free(seen);
    clip->length = length;
    clip->loops = loop_t >= 0.0F;
    clip->loop_start = clip->loops ? loop_t : 0.0F;
    clip->ntracks = (u16)ntracks;
    clip->tracks = tracks;
    // A DObj the stream hides at its first frame and shows later (Mario coming out of his pipe): the clip says which
    // stream and until when (ssb64_clip_hidden), the one pattern the Appear motions use
    if (event32 && skipped.hide_stream >= 0 && skipped.hide_t == 0 && skipped.show_t > 0 && skipped.show_t < 0x10000 && !skipped.other_flags)
        clip->game_flags = SSB64_CLIP_HIDDEN | (u32)skipped.hide_stream | ((u32)skipped.show_t << 8);
    else if (event32 && skipped.setflags)
        fprintf(stderr, "ssb64: anim file %u: SetFlags the importer doesn't handle\n", anim_file);
    if (unsupported) fprintf(stderr, "ssb64: anim file %u has TraI data the importer doesn't handle\n", anim_file);
    return clip;
}

static const Clip *clip_load(uint32_t anim_file, int max_streams, bool event32)
{
    vaddr32 base_v = ssb64_file_load(anim_file);
    if (!base_v) return NULL;
    return clip_build(base_v, base_v, ssb64_file_size(anim_file), max_streams, event32, true, anim_file);
}

const Clip *ssb64_clip_load(uint32_t anim_file, int max_streams) { return clip_load(anim_file, max_streams, false); }

// ref: ftparam.c:ftParamUpdateAnimKeys (a motion with is_anim_joint plays its streams with gcParseDObjAnimJoint)
const Clip *ssb64_clip_load_animjoint(uint32_t anim_file, int max_streams) { return clip_load(anim_file, max_streams, true); }

// (The streams may sit in another file the table's file references, already in the arena: the loader relocated the
// pointers, so any is taken.)
const Clip *ssb64_clip_load_table(vaddr32 table, uint32_t file, int nstreams)
{
    if (!table || !ssb64_file_load(file)) return NULL;
    return clip_build(table, 0, 0xFFFFFFFFu, nstreams, true, false, file);
}
