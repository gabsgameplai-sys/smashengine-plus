// brawl_anim.c — see brawl_anim.h.
#include "brawl_anim.h"

#include <stdlib.h>
#include <string.h>

#include "sm_be.h"

#define DEG2RAD 0.0174532925199432958f

// ResAnmChrNodeData flags (ogws include/nw4r/g3d/res/g3d_resanmchr.h)
enum {
    F_SCALE_ONE = 1 << 3, F_SCALE_UNIFORM = 1 << 4, F_ROT_ZERO = 1 << 5, F_TRANS_ZERO = 1 << 6,
    F_PATCH_SCALE = 1 << 7, F_PATCH_ROT = 1 << 8, F_PATCH_TRANS = 1 << 9,
    F_SCALE_X_CONST = 1 << 13, F_ROT_X_CONST = 1 << 16, F_TRANS_X_CONST = 1 << 19,
    F_HAS_SCALE = 1 << 22, F_HAS_ROT = 1 << 23, F_HAS_TRANS = 1 << 24,
};

typedef struct Span { const u8 *lo, *hi; } Span;

static bool ok(const Span *s, const u8 *p, u32 n) { return p >= s->lo && p <= s->hi && n <= (u32)(s->hi - p); }

typedef struct Segs { AnimSeg *s; int n, cap; } Segs;

static void push(Segs *b, AnimSeg s)
{
    if (b->n == b->cap) {
        b->cap = b->cap ? b->cap * 2 : 8;
        b->s = realloc(b->s, sizeof *b->s * (size_t)b->cap);
    }
    b->s[b->n++] = s;
}

static AnimSeg konst(f32 t, f32 v)
{
    AnimSeg s = { .t_from = t, .t0 = t, .length_inv = 0.0F, .value_base = v, .value_target = v, .kind = SM_SEG_STEP };
    return s;
}

// FVS key k: frame, value, slope. ref: g3d_resanmchr.cpp CResAnmChrFrm<...>
static void fvs_key(const u8 *d, int fmt, u32 k, f32 *frame, f32 *value, f32 *slope)
{
    if (fmt == 1) {
        const u8 *e = d + 0x10 + 4 * k;
        u32 w = be_u32(e);
        *frame = (f32)e[0];
        *value = be_f32(d + 8) * (f32)((w >> 12) & 0xFFF) + be_f32(d + 12);
        *slope = (f32)((s32)(w << 20) >> 20) / 32.0F;
    } else if (fmt == 2) {
        const u8 *e = d + 0x10 + 6 * k;
        *frame = (f32)be_s16(e) / 32.0F;
        *value = be_f32(d + 8) * (f32)be_u16(e + 2) + be_f32(d + 12);
        *slope = (f32)be_s16(e + 4) / 256.0F;
    } else {
        const u8 *e = d + 8 + 12 * k;
        *frame = be_f32(e);
        *value = be_f32(e + 4);
        *slope = be_f32(e + 8);
    }
}

// ref: g3d_resanmchr.cpp CalcAnimationFVS
static bool fvs(const Span *sp, const u8 *d, int fmt, f32 mul, Segs *out)
{
    if (!ok(sp, d, 8)) return false;
    u32 n = be_u16(d);
    u32 stride = fmt == 1 ? 4 : fmt == 2 ? 6 : 12, hdr = fmt == 3 ? 8 : 16;
    if (n == 0 || !ok(sp, d, hdr + stride * n)) return false;
    f32 f0, v0, s0;
    fvs_key(d, fmt, 0, &f0, &v0, &s0);
    if (f0 > 0.0F) push(out, konst(0.0F, v0 * mul));
    for (u32 k = 0; k + 1 < n; k++) {
        f32 f1, v1, s1;
        fvs_key(d, fmt, k + 1, &f1, &v1, &s1);
        if (f1 > f0) {
            AnimSeg s = { .t_from = f0, .t0 = f0, .length_inv = 1.0F / (f1 - f0), .value_base = v0 * mul,
                          .value_target = v1 * mul, .rate_base = s0 * mul, .rate_target = s1 * mul,
                          .kind = SM_SEG_CUBIC };
            push(out, s);
        }
        f0 = f1, v0 = v1, s0 = s1;
    }
    push(out, konst(f0, v0 * mul));   // at and after the last key
    return true;
}

// ref: g3d_resanmchr.cpp CalcAnimationCV: per-frame values, linear between whole frames. NW4R reads
// values[numFrame] for frames >= numFrame; Brawl's motions end at numFrame - 1, so the arrays hold
// numFrame values (brawllib_rs reads that many) and the last one holds.
static bool cv(const Span *sp, const u8 *d, int fmt, u32 frames, f32 mul, Segs *out)
{
    u32 hdr = fmt == 6 ? 0 : 8, size = fmt == 4 ? 1 : fmt == 5 ? 2 : 4;
    if (frames == 0 || !ok(sp, d, hdr + size * frames)) return false;
    frames--;   // values[0..frames-1]; the game never samples past frames-1 (its end frame)
    f32 scale = fmt == 6 ? 1.0F : be_f32(d), off = fmt == 6 ? 0.0F : be_f32(d + 4);
    const u8 *v = d + hdr;
    f32 prev = 0.0F;
    for (u32 i = 0; i <= frames; i++) {
        f32 x = fmt == 4 ? (f32)v[i] * scale + off : fmt == 5 ? (f32)be_u16(v + 2 * i) * scale + off : be_f32(v + 4 * i);
        x *= mul;
        if (i > 0) {
            AnimSeg s = { .t_from = (f32)(i - 1), .t0 = (f32)(i - 1), .value_base = prev, .rate_base = x - prev,
                          .value_target = x, .kind = SM_SEG_LINEAR };
            push(out, s);
        }
        prev = x;
    }
    push(out, konst((f32)frames, prev));
    return true;
}

typedef struct Tracks { AnimTrack *t; int n, cap; } Tracks;

static void add_track(Tracks *tr, u16 joint, int ch, Segs *s)
{
    if (s->n == 0) return;
    if (tr->n == tr->cap) {
        tr->cap = tr->cap ? tr->cap * 2 : 32;
        tr->t = realloc(tr->t, sizeof *tr->t * (size_t)tr->cap);
    }
    AnimTrack *t = &tr->t[tr->n++];
    memset(t, 0, sizeof *t);   // form SM_TRACK_SEGS (realloc'd memory: an unset form read as sampled at random)
    t->joint = joint;
    t->channel = (u8)ch;
    t->nseg = (u16)s->n;
    t->seg = s->s;
    s->s = NULL;
    s->n = s->cap = 0;
}

static void const_track(Tracks *tr, u16 joint, int ch, f32 v)
{
    Segs s = { 0 };
    push(&s, konst(0.0F, v));
    add_track(tr, joint, ch, &s);
}

const Clip *brawl_clip_load(const BrawlBres *bres, const u8 *p, u32 size, const BrawlSkeleton *skel, BrawlClipInfo *info)
{
    BrawlClipInfo scratch;
    if (!info) info = &scratch;
    memset(info, 0, sizeof *info);
    if (size < 0x28 || memcmp(p, "CHR0", 4)) return NULL;
    Span sp = { p, p + size }, names = { bres ? bres->p : p, bres ? bres->p + bres->size : p + size };
    info->version = be_u32(p + 8);
    s32 ns = be_s32(p + 0x14);
    if (ok(&names, p + ns, 1)) strncpy(info->name, (const char *)p + ns, sizeof info->name - 1);
    info->frames = be_u16(p + 0x1C);
    info->nodes = be_u16(p + 0x1E);
    info->policy = be_u32(p + 0x20);
    const u8 *dict = p + be_s32(p + 0x10);
    if (!ok(&sp, dict, 8)) return NULL;
    u32 n = be_u32(dict + 4);

    Tracks tr = { 0 };
    s32 tn = skel ? skel->trans_n : -1;
    for (u32 i = 1; i <= n; i++) {
        const u8 *e = dict + 8 + 16 * i;
        if (!ok(&sp, e, 16)) { info->bad++; break; }
        s32 nameo = be_s32(e + 8), datao = be_s32(e + 12);
        const u8 *node = dict + datao;
        const char *bname = ok(&names, dict + nameo, 1) ? (const char *)dict + nameo : "";
        if (!ok(&sp, node, 8)) { info->bad++; continue; }
        s32 joint = skel ? brawl_skeleton_find(skel, bname) : (s32)(i - 1);
        if (joint < 0) {
            if (!info->unmapped) strncpy(info->first_unmapped, bname, sizeof info->first_unmapped - 1);
            info->unmapped++;
            continue;
        }
        info->mapped++;
        u32 fl = be_u32(node + 4);
        const u8 *w = node + 8;   // next AnmData word
        // Scale, rotation, translation in that order (GetAnmResult_SRT).
        for (int comp = 0; comp < 3; comp++) {
            u32 has = comp == 0 ? F_HAS_SCALE : comp == 1 ? F_HAS_ROT : F_HAS_TRANS;
            u32 patch = comp == 0 ? F_PATCH_SCALE : comp == 1 ? F_PATCH_ROT : F_PATCH_TRANS;
            u32 cflag = comp == 0 ? F_SCALE_X_CONST : comp == 1 ? F_ROT_X_CONST : F_TRANS_X_CONST;
            int ch0 = comp == 0 ? SM_CH_SCA_X : comp == 1 ? SM_CH_ROT_X : SM_CH_TRA_X;
            f32 ident = comp == 0 ? 1.0F : 0.0F, mul = comp == 1 ? DEG2RAD : 1.0F;
            int fmt = comp == 0 ? (int)((fl >> 25) & 3) : comp == 1 ? (int)((fl >> 27) & 7) : (int)((fl >> 30) & 3);
            if (!(fl & has)) {
                if (fl & patch) info->patched++;
                else for (int a = 0; a < 3; a++) const_track(&tr, (u16)joint, ch0 + a, ident);
                continue;
            }
            bool uniform = comp == 0 && (fl & F_SCALE_UNIFORM);
            Segs first = { 0 };
            for (int a = 0; a < (uniform ? 1 : 3); a++, w += 4) {
                Segs s = { 0 };
                if (!ok(&sp, w, 4)) { info->bad++; break; }
                if (fmt == 0 || (fl & (cflag << a))) {
                    info->fmt_count[0]++;
                    push(&s, konst(0.0F, be_f32(w) * mul));
                } else {
                    const u8 *d = node + be_s32(w);
                    bool good = comp == 1 && fmt >= 4 ? (fmt <= 6 && cv(&sp, d, fmt, info->frames, mul, &s))
                                                      : (fmt <= 3 && fvs(&sp, d, fmt, mul, &s));
                    if (!good) { info->bad++; free(s.s); continue; }
                    info->fmt_count[fmt]++;
                    if (comp == 2 && (s32)joint == tn && s.n > 1) info->trans_n_moves = true;
                }
                if (uniform) {
                    first = s;
                    for (int b = 0; b < 3; b++) {
                        Segs c = { 0 };
                        for (int k = 0; k < first.n; k++) push(&c, first.s[k]);
                        add_track(&tr, (u16)joint, ch0 + b, &c);
                    }
                    free(first.s);
                } else {
                    add_track(&tr, (u16)joint, ch0 + a, &s);
                }
            }
        }
    }
    Clip *c = calloc(1, sizeof *c);
    c->name = strdup(info->name);
    // Brawl's motion end frame is numFrame - 1: Fox's Wait1 (101) loops every 100 frames and Turn
    // (12) ends after 11, as the Dolphin probe logs them (claim brawl.anim.end-frame).
    c->length = info->frames ? (f32)(info->frames - 1) : 0.0F;
    c->loops = info->policy != 0;
    c->loop_start = 0.0F;
    c->ntracks = (u16)tr.n;
    c->tracks = tr.t;
    return c;
}

void brawl_clip_free(const Clip *c)
{
    if (!c) return;
    for (u16 i = 0; i < c->ntracks; i++) free((void *)c->tracks[i].seg);
    free((void *)c->tracks);
    free((void *)c->name);
    free((void *)c);
}

void brawl_clip_rest_translation(const Clip *clip, const BrawlSkeleton *skel)
{
    s32 hip = skel ? brawl_skeleton_find(skel, "HipN") : -1;
    if (!clip || hip < 0) return;
    Clip *c = (Clip *)clip;   // (the clip was just made by brawl_clip_load: its arrays are ours)
    AnimTrack *t = (AnimTrack *)c->tracks;
    u16 n = 0;
    for (u16 i = 0; i < c->ntracks; i++) {
        bool below = false;
        if (t[i].channel >= SM_CH_TRA_X && t[i].channel <= SM_CH_TRA_Z && t[i].joint < skel->nbones) {
            s32 a = skel->bone[t[i].joint].parent;
            for (u32 guard = 0; a >= 0 && (u32)a < skel->nbones && guard < skel->nbones; guard++, a = skel->bone[a].parent)
                if (a == hip) { below = true; break; }
        }
        if (below) {
            free((void *)t[i].seg);   // (no track: the bone's rest translation)
            continue;
        }
        t[n++] = t[i];
    }
    c->ntracks = n;
}
