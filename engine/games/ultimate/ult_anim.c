// ult_anim.c — see ult_anim.h. Importer code: libm is used for decomposition and quaternion ->
// Euler conversion (match setup, never a sim step).
#include "ult_anim.h"
#include "sm_wide.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static u16 le16(const u8 *p) { return (u16)(p[0] | p[1] << 8); }
static u32 le32(const u8 *p) { return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }
static u64 le64(const u8 *p) { return (u64)le32(p) | (u64)le32(p + 4) << 32; }
static f32 lef(const u8 *p) { u32 u = le32(p); f32 f; memcpy(&f, &u, 4); return f; }

// --- SSBH pointers ------------------------------------------------------------------------------

typedef struct Ss { const u8 *d; u32 size; bool bad; } Ss;

// Absolute position of the relative pointer at `at` (0 = null).
static u32 ptr(Ss *s, u32 at)
{
    if (at + 8 > s->size) { s->bad = true; return 0; }
    u64 v = le64(s->d + at);
    if (!v) return 0;
    if (at + v >= s->size) { s->bad = true; return 0; }
    return (u32)(at + v);
}

static u32 arr(Ss *s, u32 at, u32 elem, u32 *count)
{
    *count = 0;
    u32 p = ptr(s, at);
    if (at + 16 > s->size) { s->bad = true; return 0; }
    u64 n = le64(s->d + at + 8);
    if (!p) return 0;
    if (n > (s->size - p) / (elem ? elem : 1)) { s->bad = true; return 0; }
    *count = (u32)n;
    return p;
}

static void str(Ss *s, u32 at, char *out, size_t n)
{
    out[0] = 0;
    u32 p = ptr(s, at);
    if (!p) return;
    size_t k = 0;
    while (p + k < s->size && s->d[p + k] && k + 1 < n) out[k] = (char)s->d[p + k], k++;
    out[k] = 0;
}

static bool header(const u8 *d, u32 size, const char *magic, u16 *major, u16 *minor)
{
    if (size < 0x20 || memcmp(d, "HBSS", 4) || memcmp(d + 0x10, magic, 4)) return false;
    *major = le16(d + 0x14);
    *minor = le16(d + 0x16);
    return true;
}

// --- rotations ----------------------------------------------------------------------------------

// Through the rotation matrix, in double, R = Rz*Ry*Rx: y = asin(-R20), x = atan2(R21, R22),
// z = atan2(R10, R00); at gimbal lock (|R20| ~ 1) x and z share one angle, so z = 0 and x takes
// it from R01/R02. (The direct quaternion formulas turn into atan2(0, 0) there and lose the
// rotation: 863 of 7814 clips were off by up to 180 deg at whole frames before this.)
void ult_quat_to_euler(const f32 q[4], f32 out[3])
{
    double x = q[0], y = q[1], z = q[2], w = q[3];
    double n = sqrt(x * x + y * y + z * z + w * w);
    if (n > 0) x /= n, y /= n, z /= n, w /= n;
    double r00 = 1 - 2 * (y * y + z * z), r01 = 2 * (x * y - w * z), r02 = 2 * (x * z + w * y);
    double r10 = 2 * (x * y + w * z), r20 = 2 * (x * z - w * y), r21 = 2 * (y * z + w * x), r22 = 1 - 2 * (x * x + y * y);
    if (r20 > 1) r20 = 1;
    if (r20 < -1) r20 = -1;
    if (fabs(r20) < 0.9999995) {
        out[0] = (f32)atan2(r21, r22);
        out[1] = (f32)asin(-r20);
        out[2] = (f32)atan2(r10, r00);
    } else if (r20 < 0) {   // y = +90 deg: R01 = sin(x - z), R02 = cos(x - z)
        out[0] = (f32)atan2(r01, r02), out[1] = (f32)(M_PI / 2), out[2] = 0;
    } else {                // y = -90 deg: R01 = -sin(x + z), R02 = -cos(x + z)
        out[0] = (f32)atan2(-r01, -r02), out[1] = (f32)(-M_PI / 2), out[2] = 0;
    }
}

static void mat_to_quat(const f32 m[3][3], f32 q[4])   // m[row][col], column-vector convention
{
    f32 tr = m[0][0] + m[1][1] + m[2][2];
    if (tr > 0) {
        f32 s = sqrtf(tr + 1.0F) * 2.0F;
        q[3] = 0.25F * s, q[0] = (m[2][1] - m[1][2]) / s, q[1] = (m[0][2] - m[2][0]) / s, q[2] = (m[1][0] - m[0][1]) / s;
    } else if (m[0][0] > m[1][1] && m[0][0] > m[2][2]) {
        f32 s = sqrtf(1.0F + m[0][0] - m[1][1] - m[2][2]) * 2.0F;
        q[3] = (m[2][1] - m[1][2]) / s, q[0] = 0.25F * s, q[1] = (m[0][1] + m[1][0]) / s, q[2] = (m[0][2] + m[2][0]) / s;
    } else if (m[1][1] > m[2][2]) {
        f32 s = sqrtf(1.0F + m[1][1] - m[0][0] - m[2][2]) * 2.0F;
        q[3] = (m[0][2] - m[2][0]) / s, q[0] = (m[0][1] + m[1][0]) / s, q[1] = 0.25F * s, q[2] = (m[1][2] + m[2][1]) / s;
    } else {
        f32 s = sqrtf(1.0F + m[2][2] - m[0][0] - m[1][1]) * 2.0F;
        q[3] = (m[1][0] - m[0][1]) / s, q[0] = (m[0][2] + m[2][0]) / s, q[1] = (m[1][2] + m[2][1]) / s, q[2] = 0.25F * s;
    }
}

// --- skeleton -----------------------------------------------------------------------------------

bool ult_skeleton_load(const u8 *d, u32 size, UltSkeleton *sk, char *err, size_t errlen)
{
    char scratch[128];
    if (!err) err = scratch, errlen = sizeof scratch;
    memset(sk, 0, sizeof *sk);
    sk->trans = sk->top = -1;
    u16 maj, min;
    if (!header(d, size, "LEKS", &maj, &min) || maj != 1 || min != 0) { snprintf(err, errlen, "not a 1.0 skeleton"); return false; }
    Ss s = { d, size, false };
    u32 nb, nt;
    u32 bones = arr(&s, 0x18, 16, &nb), tf = arr(&s, 0x48, 64, &nt);
    if (s.bad || !nb || nt != nb) { snprintf(err, errlen, "bad bone arrays (%u bones, %u transforms)", nb, nt); return false; }
    // Decode in file order, then store parents first (the core's rule): 47 of 94 fighters' files
    // list some bone before its parent (Mario: bone 31's parent is 80). file_index keeps the
    // file's numbering; every index the importer hands out is the stored (parents-first) one.
    UltBone *fb = calloc(nb, sizeof *fb);
    for (u32 i = 0; i < nb; i++) {
        UltBone *b = &fb[i];
        u32 e = bones + 16 * i;
        str(&s, e, b->name, sizeof b->name);
        b->parent = (s16)le16(d + e + 10);
        b->file_index = (s32)i;
        b->billboard = d[e + 13];
        if (b->parent < -1 || b->parent >= (s32)nb || b->parent == (s32)i) {
            snprintf(err, errlen, "bone %u's parent %d is out of range", i, b->parent);
            free(fb);
            return false;
        }
        const u8 *m = d + tf + 64 * i;
        f32 row[4][4];
        for (int r = 0; r < 4; r++)
            for (int c = 0; c < 4; c++) row[r][c] = lef(m + 16 * r + 4 * c);
        b->t = v3(row[3][0], row[3][1], row[3][2]);
        f32 sc[3], rot[3][3];
        for (int c = 0; c < 3; c++) sc[c] = sqrtf(row[c][0] * row[c][0] + row[c][1] * row[c][1] + row[c][2] * row[c][2]);
        for (int r = 0; r < 3; r++)
            for (int c = 0; c < 3; c++) rot[r][c] = sc[c] > 0 ? row[c][r] / sc[c] : 0;
        b->s = v3(sc[0], sc[1], sc[2]);
        mat_to_quat(rot, b->q);
        f32 e3[3];
        ult_quat_to_euler(b->q, e3);
        b->r = v3(e3[0], e3[1], e3[2]);
    }
    s32 *order = malloc(sizeof *order * nb), *slot = malloc(sizeof *slot * nb);
    for (u32 i = 0; i < nb; i++) slot[i] = -1;
    u32 placed = 0;
    for (bool progress = true; placed < nb && progress;) {
        progress = false;
        for (u32 i = 0; i < nb; i++)
            if (slot[i] < 0 && (fb[i].parent < 0 || slot[fb[i].parent] >= 0)) {
                slot[i] = (s32)placed;
                order[placed++] = (s32)i;
                progress = true;
            }
    }
    if (placed < nb) {
        snprintf(err, errlen, "bone parents form a cycle");
        free(fb), free(order), free(slot);
        return false;
    }
    sk->nbones = nb;
    sk->bone = calloc(nb, sizeof *sk->bone);
    sk->parent = calloc(nb, sizeof *sk->parent);
    sk->rt = calloc(nb, sizeof *sk->rt);
    sk->rr = calloc(nb, sizeof *sk->rr);
    sk->rs = calloc(nb, sizeof *sk->rs);
    sk->rq = calloc(nb, sizeof *sk->rq);
    for (u32 k = 0; k < nb; k++) {
        UltBone *b = &sk->bone[k];
        *b = fb[order[k]];
        b->parent = b->parent < 0 ? -1 : slot[b->parent];
        sk->reordered |= b->file_index != (s32)k;
        sk->parent[k] = (s16)b->parent;
        sk->rt[k] = b->t, sk->rr[k] = b->r, sk->rs[k] = b->s;
        memcpy(sk->rq[k], b->q, sizeof sk->rq[k]);
        if (!strcmp(b->name, "Trans")) sk->trans = (s32)k;
        if (!strcmp(b->name, "Top")) sk->top = (s32)k;
    }
    free(fb), free(order), free(slot);
    sk->core = (Skeleton){ .njoints = (u16)nb, .parent = sk->parent, .rest_translate = sk->rt, .rest_rotate = sk->rr,
                           .rest_scale = sk->rs, .rest_quat = (const f32 (*)[4])sk->rq, .flags = NULL };
    return true;
}

void ult_skeleton_free(UltSkeleton *sk)
{
    free(sk->bone);
    free(sk->parent);
    free(sk->rt);
    free(sk->rr);
    free(sk->rs);
    free(sk->rq);
    memset(sk, 0, sizeof *sk);
    sk->trans = sk->top = -1;
}

s32 ult_skeleton_find(const UltSkeleton *sk, const char *name)
{
    for (u32 i = 0; i < sk->nbones; i++)
        if (!strcmp(sk->bone[i].name, name)) return (s32)i;
    return -1;
}

// --- animation ----------------------------------------------------------------------------------

typedef struct Bits { const u8 *d; u32 nbits, at; bool bad; } Bits;

static u32 bits(Bits *b, u32 n)
{
    if (b->at + n > b->nbits) { b->bad = true; b->at = b->nbits; return 0; }
    u32 v = 0;
    for (u32 k = 0; k < n; k++, b->at++) v |= (u32)((b->d[b->at >> 3] >> (b->at & 7)) & 1) << k;
    return v;
}

typedef struct Comp { f32 min, max; u64 nbits; } Comp;

static f32 comp_read(Bits *b, const Comp *c, f32 dflt)
{
    if (!c->nbits || c->min == c->max) return dflt;
    u32 k = bits(b, (u32)c->nbits);
    double scale = (double)((1ull << c->nbits) - 1ull), t = k / scale;
    return (f32)((double)c->min * (1.0 - t) + (double)c->max * t);
}

static u32 comp_bits(const Comp *c) { return c->min == c->max ? 0 : (u32)c->nbits; }

static bool decode_transform(const u8 *td, u32 tsize, u8 compression, u32 frames, UltTransformTrack *t)
{
    t->frames = frames ? frames : 1;
    t->v = calloc(t->frames, sizeof *t->v);
    if (compression != 4) {
        // direct / const transform / constant: 44-byte frames
        u32 have = tsize / 44;
        if (!have) return false;
        for (u32 f = 0; f < t->frames; f++) {
            const u8 *p = td + 44 * (f < have ? f : have - 1);
            for (int k = 0; k < 10; k++) t->v[f][k] = lef(p + 4 * k);
        }
        t->compensate = le32(td + 40) != 0;
        return true;
    }
    if (tsize < 16 + 144) return false;
    u16 flags = le16(td + 2), dflt = le16(td + 4), bpe = le16(td + 6);
    u32 stream = le32(td + 8);
    t->cflags = flags;
    Comp c[9];
    for (int k = 0; k < 9; k++) {
        const u8 *p = td + 16 + 16 * k;
        c[k] = (Comp){ lef(p), lef(p + 4), le64(p + 8) };
        if (c[k].nbits > 32) return false;
    }
    if ((u32)dflt + 44 > tsize || stream > tsize) return false;
    f32 dv[10];
    for (int k = 0; k < 10; k++) dv[k] = lef(td + dflt + 4 * k);
    t->compensate = le32(td + dflt + 40) != 0;
    bool has_s = flags & 1, uni = flags & 2, has_r = flags & 4, has_t = flags & 8;
    u32 expect = 0;
    if (has_t) expect += comp_bits(&c[6]) + comp_bits(&c[7]) + comp_bits(&c[8]);
    if (has_s) expect += uni ? comp_bits(&c[0]) : comp_bits(&c[0]) + comp_bits(&c[1]) + comp_bits(&c[2]);
    if (has_r) expect += comp_bits(&c[3]) + comp_bits(&c[4]) + comp_bits(&c[5]) + 1;
    if (expect != bpe) return false;
    Bits b = { td + stream, (tsize - stream) * 8, 0, false };
    for (u32 f = 0; f < t->frames; f++) {
        f32 *v = t->v[f];
        if (has_s && uni) v[0] = v[1] = v[2] = comp_read(&b, &c[0], dv[0]);
        else if (has_s) for (int k = 0; k < 3; k++) v[k] = comp_read(&b, &c[k], dv[k]);
        else if (uni) v[0] = v[1] = v[2] = dv[0];
        else for (int k = 0; k < 3; k++) v[k] = dv[k];
        for (int k = 0; k < 3; k++) v[3 + k] = has_r ? comp_read(&b, &c[3 + k], dv[3 + k]) : dv[3 + k];
        for (int k = 0; k < 3; k++) v[7 + k] = has_t ? comp_read(&b, &c[6 + k], dv[7 + k]) : dv[7 + k];
        if (has_r) {
            f32 w2 = 1.0F - (v[3] * v[3] + v[4] * v[4] + v[5] * v[5]);
            f32 w = w2 < 0.0F ? 0.0F : sqrtf(w2);
            v[6] = bits(&b, 1) ? -w : w;
        } else {
            v[6] = dv[6];
        }
    }
    return !b.bad;
}

bool ult_anim_parse(const u8 *d, u32 size, const UltSkeleton *sk, UltAnim *a, char *err, size_t errlen)
{
    char scratch[128];
    if (!err) err = scratch, errlen = sizeof scratch;
    memset(a, 0, sizeof *a);
    if (!header(d, size, "MINA", &a->major, &a->minor) || a->major != 2) { snprintf(err, errlen, "not a 2.x animation"); return false; }
    Ss s = { d, size, false };
    a->final_frame = lef(d + 0x18);
    str(&s, 0x20, a->name, sizeof a->name);
    u32 ng, bsize;
    u32 groups = arr(&s, 0x28, 24, &ng);
    u32 buf = arr(&s, 0x38, 1, &bsize);
    if (s.bad) { snprintf(err, errlen, "bad header pointers"); return false; }
    u32 cap = 0;
    for (u32 g = 0; g < ng; g++) {
        u32 ge = groups + 24 * g;
        u64 type = le64(d + ge);
        u32 nn, nodes = arr(&s, ge + 8, 24, &nn);
        for (u32 n = 0; n < nn && !s.bad; n++) {
            u32 ne = nodes + 24 * n;
            char node[64];
            str(&s, ne, node, sizeof node);
            u32 nt, tracks = arr(&s, ne + 8, 32, &nt);
            for (u32 k = 0; k < nt && !s.bad; k++) {
                u32 te = tracks + 32 * k;
                u8 ttype = d[te + 8], comp = d[te + 9];
                u32 frames = le32(d + te + 12), off = le32(d + te + 20);
                u64 tsz = le64(d + te + 24);
                if (type != 1 || ttype != 1) { a->nother++; continue; }
                if ((u64)off + tsz > bsize) { snprintf(err, errlen, "track %s past the buffer", node); ult_anim_free(a); return false; }
                if (a->ntracks == cap) a->t = realloc(a->t, sizeof *a->t * (cap = cap ? cap * 2 : 64));
                UltTransformTrack *t = &a->t[a->ntracks];
                memset(t, 0, sizeof *t);
                snprintf(t->node, sizeof t->node, "%s", node);
                t->compression = comp;
                t->tflags = le32(d + te + 16);
                t->joint = sk ? ult_skeleton_find(sk, node) : -1;
                if (!decode_transform(d + buf + off, (u32)tsz, comp, frames, t)) {
                    snprintf(err, errlen, "track %s: bad %s data", node, comp == 4 ? "compressed" : "uncompressed");
                    free(t->v);
                    ult_anim_free(a);
                    return false;
                }
                if (comp < 6) a->fmt[comp]++;
                a->ntracks++;
            }
        }
    }
    if (s.bad) { snprintf(err, errlen, "bad group/node/track arrays"); ult_anim_free(a); return false; }
    return true;
}

void ult_anim_free(UltAnim *a)
{
    for (u32 i = 0; i < a->ntracks; i++) free(a->t[i].v);
    free(a->t);
    memset(a, 0, sizeof *a);
}

// --- clips --------------------------------------------------------------------------------------

typedef struct Tracks { AnimTrack *t; u32 n, cap; } Tracks;

// A sampled track from per-frame values (stride floats apart, width floats a key): one key a
// frame, or a single key when every frame has the same value.
static void track_sampled(Tracks *tr, u16 joint, int ch, const f32 *v, u32 stride, u32 width, u32 frames)
{
    bool constant = true;
    for (u32 i = 1; i < frames && constant; i++) constant = !memcmp(v + (size_t)i * stride, v, sizeof *v * width);
    u32 n = constant ? 1 : frames;
    f32 *k = malloc(sizeof *k * width * n);
    for (u32 i = 0; i < n; i++) memcpy(k + (size_t)i * width, v + (size_t)i * stride, sizeof *k * width);
    if (tr->n == tr->cap) tr->t = realloc(tr->t, sizeof *tr->t * (tr->cap = tr->cap ? tr->cap * 2 : 64));
    tr->t[tr->n++] = (AnimTrack){ .joint = joint, .channel = (u8)ch, .form = SM_TRACK_SAMPLED, .nseg = (u16)n, .sample = k };
}

const Clip *ult_clip_build(const UltAnim *a, const char *name, bool loops, UltClipInfo *info)
{
    UltClipInfo scratch;
    if (!info) info = &scratch;
    memset(info, 0, sizeof *info);
    info->frames = (u32)(a->final_frame + 1.5F);
    memcpy(info->fmt, a->fmt, sizeof info->fmt);
    Tracks tr = { 0 };
    for (u32 i = 0; i < a->ntracks; i++) {
        const UltTransformTrack *t = &a->t[i];
        if (t->joint < 0) { info->unmapped++; continue; }
        if (t->frames > 0xFFFF) { info->unmapped++; continue; }
        info->mapped++;
        static const struct { int ch, src; } kMap[] = {
            { SM_CH_TRA_X, 7 }, { SM_CH_TRA_Y, 8 }, { SM_CH_TRA_Z, 9 }, { SM_CH_SCA_X, 0 }, { SM_CH_SCA_Y, 1 }, { SM_CH_SCA_Z, 2 },
        };
        for (int m = 0; m < SM_ARRAY_COUNT(kMap); m++) {
            // an overridden part keeps the skeleton's rest value (no track)
            if (t->tflags & (m < 3 ? 1u : 4u)) continue;
            track_sampled(&tr, (u16)t->joint, kMap[m].ch, &t->v[0][kMap[m].src], 10, 1, t->frames);
            if (m < 3 && t->node[0] && !strcmp(t->node, "Trans"))
                for (u32 f = 1; f < t->frames; f++) info->root_moves |= t->v[f][kMap[m].src] != t->v[0][kMap[m].src];
        }
        if (!(t->tflags & 2u)) track_sampled(&tr, (u16)t->joint, SM_CH_ROT_Q, &t->v[0][3], 10, 4, t->frames);
    }
    info->tracks = tr.n;
    if (!tr.n) { free(tr.t); return NULL; }
    Clip *c = calloc(1, sizeof *c);
    size_t nl = strlen(name) + 1;
    char *nm = malloc(nl);
    memcpy(nm, name, nl);
    c->name = nm;
    c->length = a->final_frame;
    c->loop_start = 0;
    c->loops = loops;
    c->ntracks = (u16)tr.n;
    c->tracks = tr.t;
    info->bytes = anim_clip_bytes(c);
    // What the same clip took as one linear segment a frame, rotations as three Euler channels
    // (the representation before sampled quaternion tracks), for comparison.
    for (u16 k = 0; k < c->ntracks; k++)
        info->bytes_segments += sizeof(AnimTrack) * (c->tracks[k].channel == SM_CH_ROT_Q ? 3u : 1u) +
                                sizeof(AnimSeg) * c->tracks[k].nseg * (c->tracks[k].channel == SM_CH_ROT_Q ? 3u : 1u);
    info->bytes_segments += sizeof *c;
    return c;
}

void ult_clip_free(const Clip *c)
{
    if (!c) return;
    for (u16 i = 0; i < c->ntracks; i++) free((void *)c->tracks[i].seg);
    free((void *)c->tracks);
    free((void *)c->name);
    free((void *)c);
}

// Angle (radians) between two unit quaternions, in double: 4 asin(|a -+ b| / 2), well
// conditioned near 0 where 2 acos(|a.b|) is not.
static double quat_angle(const double a[4], const double b[4])
{
    double dm = 0, dp = 0;
    for (int k = 0; k < 4; k++) dm += (a[k] - b[k]) * (a[k] - b[k]), dp += (a[k] + b[k]) * (a[k] + b[k]);
    double d = sqrt(dm < dp ? dm : dp) * 0.5;
    return 4.0 * asin(d > 1.0 ? 1.0 : d);
}

static void qnorm(double q[4])
{
    double n = sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    for (int k = 0; k < 4; k++) q[k] = n > 0 ? q[k] / n : (k == 3);
}

f32 ult_clip_quat_error(const UltAnim *a, const Clip *c, u32 *worst_joint, f32 *worst_frame, f32 *whole_worst, f32 *slerp_gap)
{
    double worst = 0, whole = 0, gap = 0;
    *worst_joint = 0, *worst_frame = 0;
    for (u32 i = 0; i < a->ntracks; i++) {
        const UltTransformTrack *t = &a->t[i];
        if (t->joint < 0 || t->frames > 0xFFFF) continue;
        const AnimTrack *rq = anim_find_track(c, (u16)t->joint, SM_CH_ROT_Q);
        for (u32 h = 0; h + 2 < 2 * t->frames || (t->frames == 1 && h == 0); h++) {
            u32 f = h / 2;
            double u = h & 1 ? 0.5 : 0.0;
            f32 tm = (f32)f + (f32)u, got[4];
            anim_track_eval_quat(rq, tm, got);
            // Reference: nlerp of the file's two keys in double (shorter way round).
            const f32 *q0 = &t->v[f][3], *q1 = &t->v[f + 1 < t->frames ? f + 1 : f][3];
            double a0[4], a1[4], ref[4], g[4], dot = 0;
            for (int k = 0; k < 4; k++) a0[k] = q0[k], a1[k] = q1[k], g[k] = got[k];
            qnorm(a0), qnorm(a1);
            for (int k = 0; k < 4; k++) dot += a0[k] * a1[k];
            double s1 = dot < 0 ? -u : u;
            for (int k = 0; k < 4; k++) ref[k] = a0[k] * (1.0 - u) + a1[k] * s1;
            qnorm(ref);
            double ang = quat_angle(g, ref);
            if (!(h & 1) && ang > whole) whole = ang;
            if (ang > worst) worst = ang, *worst_joint = (u32)t->joint, *worst_frame = tm;
            if (h & 1) {
                // slerp at the same point (quarter frames, where the two differ most, too)
                for (int qtr = 1; qtr <= 3; qtr += 2) {
                    double v = qtr * 0.25, ad = dot < 0 ? -dot : dot, sl[4], nl[4];
                    double om = acos(ad > 1 ? 1 : ad), so = sin(om);
                    double wa = so > 1e-12 ? sin((1 - v) * om) / so : 1 - v, wb = so > 1e-12 ? sin(v * om) / so : v;
                    if (dot < 0) wb = -wb;
                    for (int k = 0; k < 4; k++) sl[k] = a0[k] * wa + a1[k] * wb, nl[k] = a0[k] * (1 - v) + a1[k] * (dot < 0 ? -v : v);
                    qnorm(sl), qnorm(nl);
                    double d = quat_angle(sl, nl);
                    if (d > gap) gap = d;
                }
            }
        }
    }
    if (whole_worst) *whole_worst = (f32)whole;
    if (slerp_gap) *slerp_gap = (f32)gap;
    return (f32)worst;
}

// --- the wide rule's neck (sm_wide.h) ------------------------------------------------------------

static bool name_is_neck(const char *s) { return (s[0] == 'N' || s[0] == 'n') && !strcasecmp(s, "neck"); }

// ref: the joint every fighter's head hangs from is named "Neck" (the skeletons also have Neck-numbered chains on a few bodies: Piranha Plant's stalk is
// Neck1 .. Neck9, which this name does not take). Where there is none the skeleton's shape decides (sm_wide_find_neck).
s32 ult_skeleton_neck(const UltSkeleton *sk, bool *named)
{
    if (named) *named = false;
    const u32 n = sk->nbones;
    if (!n) return -1;
    for (u32 j = 0; j < n; j++)
        if (name_is_neck(sk->bone[j].name)) {
            if (named) *named = true;
            return (s32)j;
        }
    // the rest pose's heights: each bone's world translation, rows as the images of the local axes (the sim's own composition)
    f32 (*rot)[3][3] = malloc(sizeof *rot * n);
    f32 *y = malloc(sizeof *y * n), *px = malloc(sizeof *px * n), *pz = malloc(sizeof *pz * n);
    s16 *par = malloc(sizeof *par * n);
    s32 neck = -1;
    if (rot && y && px && pz && par) {
        for (u32 j = 0; j < n; j++) {
            const UltBone *b = &sk->bone[j];
            const f32 x = b->q[0], yy = b->q[1], z = b->q[2], w = b->q[3];
            const f32 s[3] = { b->s.x, b->s.y, b->s.z };
            const f32 r[3][3] = {
                { 1.0F - 2.0F * (yy * yy + z * z), 2.0F * (x * yy + z * w), 2.0F * (x * z - yy * w) },
                { 2.0F * (x * yy - z * w), 1.0F - 2.0F * (x * x + z * z), 2.0F * (yy * z + x * w) },
                { 2.0F * (x * z + yy * w), 2.0F * (yy * z - x * w), 1.0F - 2.0F * (x * x + yy * yy) },
            };
            f32 l[3][3];
            for (int a = 0; a < 3; a++)
                for (int c = 0; c < 3; c++) l[a][c] = r[a][c] * s[a];
            par[j] = (s16)b->parent;
            const f32 t[3] = { b->t.x, b->t.y, b->t.z };
            if (b->parent < 0 || (u32)b->parent >= j) {
                memcpy(rot[j], l, sizeof l);
                px[j] = t[0], y[j] = t[1], pz[j] = t[2];
            } else {
                const f32 (*pm)[3] = rot[b->parent];
                for (int a = 0; a < 3; a++)
                    for (int c = 0; c < 3; c++) rot[j][a][c] = l[a][0] * pm[0][c] + l[a][1] * pm[1][c] + l[a][2] * pm[2][c];
                px[j] = px[b->parent] + t[0] * pm[0][0] + t[1] * pm[1][0] + t[2] * pm[2][0];
                y[j] = y[b->parent] + t[0] * pm[0][1] + t[1] * pm[1][1] + t[2] * pm[2][1];
                pz[j] = pz[b->parent] + t[0] * pm[0][2] + t[1] * pm[1][2] + t[2] * pm[2][2];
            }
        }
        neck = sm_wide_find_neck(n, par, NULL, y);
    }
    free(rot), free(y), free(px), free(pz), free(par);
    return neck;
}
