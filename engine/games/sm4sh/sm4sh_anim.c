// sm4sh_anim.c — see sm4sh_anim.h. Importer code (sqrtf rebuilds a quaternion's dropped
// component; never in sim paths).
#include "sm4sh_anim.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "sm_be.h"

static u32 le32(const u8 *p) { return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }
static f32 lef32(const u8 *p) { u32 u = le32(p); f32 f; memcpy(&f, &u, 4); return f; }
static u32 be32(const u8 *p) { return be_u32(p); }
static f32 bef32(const u8 *p) { return be_f32(p); }

bool sm4sh_skeleton_load(const u8 *d, u32 size, Sm4shSkeleton *sk)
{
    memset(sk, 0, sizeof *sk);
    sk->trans_n = -1;
    sk->neck = -1;
    // " NBV": little-endian (fighters); "VBN ": the same layout big-endian (stage models).
    if (size < 0x1C || (memcmp(d, " NBV", 4) && memcmp(d, "VBN ", 4))) return false;
    bool big = !memcmp(d, "VBN ", 4);
    u32 (*r32)(const u8 *) = big ? be32 : le32;
    f32 (*rf32)(const u8 *) = big ? bef32 : lef32;
    u32 n = r32(d + 8);
    if (0x1C + (u64)n * (76 + 36) > size) return false;
    sk->nbones = n;
    sk->bone = calloc(n ? n : 1, sizeof *sk->bone);
    sk->parent = calloc(n ? n : 1, sizeof *sk->parent);
    sk->rt = calloc(n ? n : 1, sizeof *sk->rt);
    sk->rr = calloc(n ? n : 1, sizeof *sk->rr);
    sk->rs = calloc(n ? n : 1, sizeof *sk->rs);
    sk->rq = calloc(n ? n : 1, sizeof *sk->rq);
    const u8 *p = d + 0x1C;
    for (u32 i = 0; i < n; i++, p += 76) {
        Sm4shBone *b = &sk->bone[i];
        memcpy(b->name, p, 63);
        b->type = r32(p + 64);
        u32 par = r32(p + 68);
        b->parent = par == 0x0FFFFFFFu || par >= n ? -1 : (s32)par;
        b->id = r32(p + 72);
        if (!strcmp(b->name, "TransN")) sk->trans_n = (s32)i;
    }
    for (u32 i = 0; i < n; i++, p += 36) {
        Sm4shBone *b = &sk->bone[i];
        b->t = v3(rf32(p), rf32(p + 4), rf32(p + 8));
        b->r = v3(rf32(p + 12), rf32(p + 16), rf32(p + 20));
        b->s = v3(rf32(p + 24), rf32(p + 28), rf32(p + 32));
        sk->parent[i] = (s16)b->parent;
        sk->rt[i] = b->t, sk->rr[i] = b->r, sk->rs[i] = b->s;
        f32 e[3] = { b->r.x, b->r.y, b->r.z };
        anim_euler_to_quat(e, sk->rq[i]);
    }
    sk->core.njoints = (u16)n;
    sk->core.parent = sk->parent;
    sk->core.rest_translate = sk->rt;
    sk->core.rest_rotate = sk->rr;
    sk->core.rest_scale = sk->rs;
    sk->core.rest_quat = (const f32 (*)[4])sk->rq;
    sm4sh_skeleton_find_neck(sk);
    return true;
}

void sm4sh_skeleton_free(Sm4shSkeleton *sk)
{
    free(sk->bone);
    free(sk->parent);
    free(sk->rt);
    free(sk->rr);
    free(sk->rs);
    free(sk->rq);
    memset(sk, 0, sizeof *sk);
}

s32 sm4sh_skeleton_find_id(const Sm4shSkeleton *sk, u32 id)
{
    for (u32 i = 0; i < sk->nbones; i++)
        if (sk->bone[i].id == id) return (s32)i;
    return -1;
}

s32 sm4sh_skeleton_find(const Sm4shSkeleton *sk, const char *name)
{
    for (u32 i = 0; i < sk->nbones; i++)
        if (!strcmp(sk->bone[i].name, name)) return (s32)i;
    return -1;
}

// --- clips ----------------------------------------------------------------------------------

typedef struct Tracks { AnimTrack *t; int n, cap; } Tracks;

// A sampled track (sm_anim.h) from per-frame values, `width` floats a frame: one key a frame, or
// one key when every frame is the same.
static void track_sampled(Tracks *tr, u16 joint, int ch, const f32 *v, u32 width, u32 frames)
{
    bool constant = true;
    for (u32 i = 1; i < frames && constant; i++) constant = !memcmp(v + (size_t)i * width, v, sizeof *v * width);
    u32 n = constant ? 1 : frames;
    f32 *k = malloc(sizeof *k * width * n);
    memcpy(k, v, sizeof *k * width * n);
    if (tr->n == tr->cap) tr->t = realloc(tr->t, sizeof *tr->t * (size_t)(tr->cap = tr->cap ? tr->cap * 2 : 64));
    tr->t[tr->n++] = (AnimTrack){ .joint = joint, .channel = (u8)ch, .form = SM_TRACK_SAMPLED, .nseg = (u16)n, .sample = k };
}

static f32 quat_w(f32 x, f32 y, f32 z)
{
    f32 c = 1.0F - (x * x + y * y + z * z);
    return c > 0.0F ? sqrtf(c) : 0.0F;
}

const Clip *sm4sh_clip_load(const u8 *d, u32 size, const Sm4shSkeleton *sk, const char *name, bool loops,
                            Sm4shClipInfo *info)
{
    Sm4shClipInfo scratch;
    if (!info) info = &scratch;
    memset(info, 0, sizeof *info);
    if (size < 0x20 || memcmp(d, "OMO ", 4)) return NULL;
    info->flags = be_u32(d + 8);
    u32 nn = be_u16(d + 0x0E), nf = be_u16(d + 0x10), fs = be_u16(d + 0x12);
    u32 o1 = be_u32(d + 0x14), o2 = be_u32(d + 0x18), o3 = be_u32(d + 0x1C);
    info->nodes = nn, info->frames = nf, info->frame_size = fs;
    if (!nf || o1 + 16ull * nn > size || o3 + (u64)fs * nf > size) return NULL;
    Tracks tr = { 0 };
    f32 *buf = malloc(sizeof *buf * 10 * nf);
    for (u32 i = 0; i < nn; i++) {
        const u8 *nd = d + o1 + 16 * i;
        u8 has = nd[0], tf = nd[1], rf = nd[2], sf = nd[3];
        u32 id = be_u32(nd + 4), bo = o2 + be_u32(nd + 8), ko = be_u32(nd + 12);
        s32 joint = sk ? sm4sh_skeleton_find_id(sk, id) : (s32)i;
        if (joint < 0) { info->unmapped++; continue; }
        info->mapped++;
        const u8 *base = d + bo;
        u32 k = ko;   // key cursor within a frame
        bool ok = true;
#define NEED(p, n) do { if ((u64)((p) - d) + (n) > size) { ok = false; } } while (0)
#define KEY(f, off) (d + o3 + (u64)fs * (f) + (off))
        f32 *T = buf, *S = buf + 3 * nf, *R = buf + 6 * nf;   // R: quaternions, 4 floats a frame
        bool hasT = false, hasR = false, hasS = false;
        if (has & 1) {
            hasT = true;
            if (tf == 0x08) {
                NEED(base, 24);
                if (k + 6 > fs) ok = false;
                for (u32 f = 0; ok && f < nf; f++)
                    for (int a = 0; a < 3; a++)
                        T[a * nf + f] = be_f32(base + 4 * a) + be_f32(base + 12 + 4 * a) * ((f32)be_u16(KEY(f, k + 2 * a)) / 65535.0F);
                base += 24, k += 6, info->fmt_trans[0]++;
            } else if (tf == 0x20) {
                NEED(base, 12);
                for (u32 f = 0; ok && f < nf; f++)
                    for (int a = 0; a < 3; a++) T[a * nf + f] = be_f32(base + 4 * a);
                base += 12, info->fmt_trans[1]++;
            } else if (tf == 0x04) {
                if (k + 12 > fs) ok = false;
                for (u32 f = 0; ok && f < nf; f++)
                    for (int a = 0; a < 3; a++) T[a * nf + f] = be_f32(KEY(f, k + 4 * a));
                k += 12, info->fmt_trans[2]++;
            } else {
                ok = false;
            }
        }
        if (ok && (has & 2)) {
            hasR = true;
            u8 rt = rf & 0xF0;
            for (u32 f = 0; ok && f < nf; f++) {
                f32 *q = R + 4 * f;
                if (rt == 0x50) {
                    NEED(base, 24);
                    if (k + 6 > fs) { ok = false; break; }
                    for (int a = 0; a < 3; a++)
                        q[a] = be_f32(base + 4 * a) + be_f32(base + 12 + 4 * a) * ((f32)be_u16(KEY(f, k + 2 * a)) / 65535.0F);
                    q[3] = quat_w(q[0], q[1], q[2]);
                } else if (rt == 0x60) {
                    NEED(base, 16);
                    if (k + 2 > fs) { ok = false; break; }
                    q[0] = be_f32(base), q[1] = be_f32(base + 4);
                    q[2] = be_f32(base + 8) + (f32)be_u16(KEY(f, k)) * (be_f32(base + 12) / 65535.0F);
                    q[3] = quat_w(q[0], q[1], q[2]);
                } else if (rt == 0x70) {
                    NEED(base, 12);
                    q[0] = be_f32(base), q[1] = be_f32(base + 4), q[2] = be_f32(base + 8);
                    q[3] = quat_w(q[0], q[1], q[2]);
                } else if (rt == 0xA0) {
                    if (k + 8 > fs) { ok = false; break; }
                    const u8 *b = KEY(f, k);
                    u32 c[3] = { (u32)b[0] << 12 | (u32)b[1] << 4 | b[2] >> 4, (u32)(b[2] & 0xF) << 16 | (u32)b[3] << 8 | b[4],
                                 (u32)b[5] << 12 | (u32)b[6] << 4 | b[7] >> 4 };
                    int miss = b[7] & 0xF;
                    if (miss > 3) { ok = false; break; }
                    const f32 s1 = 0.70710678118654752F, s2 = 1.41421356237309505F / 1048575.0F;
                    f32 got[3] = { (f32)c[0] * s2 - s1, (f32)c[1] * s2 - s1, (f32)c[2] * s2 - s1 };
                    for (int a = 0, g = 0; a < 4; a++) q[a] = a == miss ? 0.0F : got[g++];
                    f32 ss = q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3];
                    q[miss] = ss < 1.0F ? sqrtf(1.0F - ss) : 0.0F;
                } else {
                    ok = false;
                    break;
                }
            }
            if (rt == 0x50) base += 24, k += 6, info->fmt_rot[0]++;
            else if (rt == 0x60) base += 16, k += 2, info->fmt_rot[1]++;
            else if (rt == 0x70) base += 12, info->fmt_rot[2]++;
            else if (rt == 0xA0) k += 8, info->fmt_rot[3]++;
        }
        if (ok && (has & 4)) {
            hasS = true;
            if ((rf & 0x0F) == 2 || (rf & 0x0F) == 3) {
                NEED(base, 12);
                for (u32 f = 0; ok && f < nf; f++)
                    for (int a = 0; a < 3; a++) S[a * nf + f] = be_f32(base + 4 * a);
                info->fmt_scale[0]++;
            } else if ((sf & 0xF0) == 0x80) {
                NEED(base, 24);
                if (k + 6 > fs) ok = false;
                for (u32 f = 0; ok && f < nf; f++)
                    for (int a = 0; a < 3; a++)
                        S[a * nf + f] = be_f32(base + 4 * a) + be_f32(base + 12 + 4 * a) * ((f32)be_u16(KEY(f, k + 2 * a)) / 65535.0F);
                info->fmt_scale[1]++;
            } else {
                ok = false;
            }
        }
#undef NEED
#undef KEY
        if (!ok) { info->bad++; continue; }
        for (int a = 0; a < 3; a++) {
            if (hasT) track_sampled(&tr, (u16)joint, SM_CH_TRA_X + a, T + a * nf, 1, nf);
            if (hasS) track_sampled(&tr, (u16)joint, SM_CH_SCA_X + a, S + a * nf, 1, nf);
        }
        if (hasR) track_sampled(&tr, (u16)joint, SM_CH_ROT_Q, R, 4, nf);
        if (hasT && sk && joint == sk->trans_n)
            for (int a = 0; a < 3; a++)
                for (u32 f = 1; f < nf; f++) info->root_moves |= T[a * nf + f] != T[a * nf];
    }
    free(buf);
    Clip *c = calloc(1, sizeof *c);
    c->name = strdup(name ? name : "");
    c->length = (f32)(nf - 1);   // the game's end frame (claim sm4sh.anim.end-frame)
    c->loop_start = 0.0F;
    c->loops = loops;
    c->ntracks = (u16)tr.n;
    c->tracks = tr.t;
    return c;
}

void sm4sh_clip_free(const Clip *c)
{
    if (!c) return;
    for (u16 i = 0; i < c->ntracks; i++) free((void *)c->tracks[i].seg);
    free((void *)c->tracks);
    free((void *)c->name);
    free((void *)c);
}

const Clip *sm4sh_clip_merge(const Clip *main, const Clip *part)
{
    if (!part) return main;
    if (!main) return part;
    AnimTrack *t = malloc(sizeof *t * ((size_t)main->ntracks + part->ntracks));
    u32 n = 0;
    for (u16 i = 0; i < main->ntracks; i++) {
        const AnimTrack *mt = &main->tracks[i];
        bool part_has = false;
        for (u16 k = 0; k < part->ntracks && !part_has; k++) part_has = part->tracks[k].joint == mt->joint;
        if (part_has) free((void *)mt->seg);
        else t[n++] = *mt;
    }
    for (u16 i = 0; i < part->ntracks; i++) t[n++] = part->tracks[i];
    Clip *c = calloc(1, sizeof *c);
    *c = *main;
    c->ntracks = (u16)n;
    c->tracks = t;
    free((void *)main->tracks);
    free((void *)main);
    free((void *)part->tracks);
    free((void *)part->name);
    free((void *)part);
    return c;
}

// --- checks -----------------------------------------------------------------------------------

