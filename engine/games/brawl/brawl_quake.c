#include "brawl_quake.h"
#include <stdlib.h>
#include <string.h>
#include "brawl_disc.h"
#include "brawl_game.h"

#define QK_MAX 24

typedef struct QKey { u8 fr; f32 v, t; } QKey;
typedef struct QCurve { u32 n; QKey k[QK_MAX]; } QCurve;
typedef struct QAnim { bool ok; u32 frames; QCurve c[2]; } QAnim;

static QAnim s_anim[4];   // l, m, s, s_loop (the file's order)
static int s_state;       // 0 not tried, 1 loaded, -1 failed

static u32 be32(const u8 *p) { return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]; }
static u32 be16(const u8 *p) { return (u32)p[0] << 8 | p[1]; }
static f32 bef(const u8 *p) { u32 u = be32(p); f32 f; memcpy(&f, &u, 4); return f; }

// ref: ogws g3d_resanmchr: an "interpolated 4" track: u16 keys, f32 frame scale, step, base, then {u8 frame, 12-bit value, 12-bit tangent (/32)}.
static bool read_track(const u8 *d, u32 size, u32 off, QCurve *c)
{
    if (off + 16 > size) return false;
    const u8 *t = d + off;
    u32 n = be16(t);
    f32 step = bef(t + 8), base = bef(t + 12);
    if (n == 0 || n > QK_MAX || off + 16 + 4 * n > size) return false;
    c->n = n;
    for (u32 i = 0; i < n; i++) {
        u32 w = be32(t + 16 + 4 * i);
        s32 tg = (s32)(w & 0xFFF);
        if (tg & 0x800) tg -= 0x1000;
        c->k[i] = (QKey){ (u8)(w >> 24), base + step * (f32)((w >> 12) & 0xFFF), (f32)tg / 32.0F };
    }
    return true;
}

static int slot_of(const char *nm)
{
    if (!strcmp(nm, "camera_quake_l")) return 0;
    if (!strcmp(nm, "camera_quake_m")) return 1;
    if (!strcmp(nm, "camera_quake_s")) return 2;
    if (!strcmp(nm, "camera_quake_s_loop")) return 3;
    return -1;
}

bool brawl_quake_load(void)
{
    if (s_state) return s_state > 0;
    s_state = -1;
    const BrawlFs *fs = brawl_fs();
    if (!fs) return false;
    u32 n = 0;
    u8 *d = brawl_fs_read(fs, "system/cam_quake.brres", &n);
    if (!d) return false;
    u32 found = 0;
    for (u32 p = 0; p + 0x40 < n; p += 4) {
        if (memcmp(d + p, "CHR0", 4)) continue;
        s32 no = (s32)be32(d + p + 0x14);
        if (no <= 0 || p + (u32)no + 24 > n) continue;
        int s = slot_of((const char *)d + p + no);
        if (s < 0) continue;
        u32 size = be32(d + p + 4), e = 0;
        for (u32 q = p; q + 4 <= p + size && q + 4 <= n; q += 4)
            if (be32(d + q) == 0x4127E039u) { e = q - 4; break; }   // the one node's entry: flags 0x4127E039 = translation X / Y animated
        if (!e) continue;
        QAnim *a = &s_anim[s];
        a->frames = be16(d + p + 0x1C);
        bool ok = e + 20 <= n;
        for (int k = 0; k < 2 && ok; k++) ok = read_track(d, n, e + be32(d + e + 8 + 4 * k), &a->c[k]);
        a->ok = ok;
        found += ok;
    }
    free(d);
    s_state = found == 4 ? 1 : -1;
    return s_state > 0;
}

static f32 sample(const QCurve *c, f32 f)
{
    if (!c->n) return 0.0F;
    if (f <= (f32)c->k[0].fr) return c->k[0].v;
    for (u32 i = 0; i + 1 < c->n; i++) {
        const QKey *a = &c->k[i], *b = &c->k[i + 1];
        if (f > (f32)b->fr) continue;
        f32 dt = (f32)(b->fr - a->fr), t = (f - (f32)a->fr) / dt, t2 = t * t, t3 = t2 * t;
        return (2 * t3 - 3 * t2 + 1) * a->v + (t3 - 2 * t2 + t) * dt * a->t + (-2 * t3 + 3 * t2) * b->v + (t3 - t2) * dt * b->t;
    }
    return c->k[c->n - 1].v;
}

// cmQuake's slots 0..4 = kinds 1..5 play {s_loop, s, s, m, l}
static const int kSlot[5] = { 3, 2, 2, 1, 0 };
static const f32 kThr[5] = { 0, 6, 6, 7, 11 };   // a kind restarts only once it has played this many frames (reqQuake)

void brawl_quake_req(BrawlQuake *q, u32 kind)
{
    if (kind < 1 || kind > 5 || !brawl_quake_load()) return;
    u32 i = kind - 1;
    if (kind == 1) {
        if (!(q->mask & 1)) q->loop = 0.0F;
        q->cnt[0] = 0.0F;
        q->mask |= 1;
        return;
    }
    if ((q->mask >> i & 1) && q->cnt[i] < kThr[i]) return;
    q->cnt[i] = 0.0F;
    q->mask |= (u8)(1u << i);
}

bool brawl_quake_peek(const BrawlQuake *q, f32 out[2])
{
    out[0] = out[1] = 0.0F;
    if (!(q->mask & 31) || s_state <= 0) return false;
    int k = 4;
    while (!(q->mask >> k & 1)) k--;
    const QAnim *a = &s_anim[kSlot[k]];
    f32 f = k == 0 ? q->loop : q->cnt[k];
    out[0] = sample(&a->c[0], f), out[1] = sample(&a->c[1], f);
    if (k == 1) out[0] *= 0.5F, out[1] *= 0.5F;
    return true;
}

bool brawl_quake_step(BrawlQuake *q, f32 out[2])
{
    bool on = brawl_quake_peek(q, out);
    if (!on) return false;
    if (q->mask & 1) {
        q->loop += 1.0F;
        f32 len = (f32)s_anim[3].frames;
        if (q->loop >= len) q->loop -= len;
    }
    for (u32 i = 0; i < 5; i++) {
        if (!(q->mask >> i & 1)) continue;
        q->cnt[i] += 1.0F;
        if (q->cnt[i] >= (f32)s_anim[kSlot[i]].frames) q->mask &= (u8)~(1u << i), q->cnt[i] = 0.0F;
    }
    return true;
}
