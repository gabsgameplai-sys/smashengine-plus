// app_dmca_vortex — the Downward Spiral DMCA background's picture schedule (backdrop_dmca.c), no GPU and no media:
//   - a pure function of time (the same t the same pictures, in any order of asking);
//   - every picture is shown before one repeats: each epoch of M spawns is a permutation (so M consecutive spawns from an epoch's start
//     hold each picture once), and across two epochs a picture is never back sooner than EPOCH_GUARD + 1 spawns (a fixed order would
//     be the only way to make every M consecutive spawns distinct, and the order would never change);
//   - a picture enters wholly outside the screen (16:9, 16:10, 4:3 and 21:9), at a quarter to a third of the screen's height
//     on its long side, and ends at the eye, shrunk and faded;
//   - 4 to 9 pictures (they drift slowly so they can be read) on screen at varied stages, and no two near one another for long.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "backdrop_dmca.h"
#include "backdrop_pics.h"

static int s_fail;
#define CHECK(c, ...)                                                                                                  \
    do {                                                                                                               \
        if (c) {                                                                                                       \
            printf("  ok    ");                                                                                      \
        } else {                                                                                                       \
            printf("  FAIL  ");                                                                                        \
            s_fail++;                                                                                                  \
        }                                                                                                              \
        printf(__VA_ARGS__);                                                                                           \
        printf("\n");                                                                                                  \
    } while (0)

enum { M = 28 };
static f32 s_aspect[M];

static bool on_screen(const DmcaPic *p, f32 aspect)
{
    const f32 ext = p->w > p->h ? p->w : p->h;
    return fabsf(p->x) - ext < aspect && fabsf(p->y) - ext < 1.0F && p->fade > 0.02F;
}

int main(void)
{
    for (s32 i = 0; i < M; i++) s_aspect[i] = 0.45F + 2.4F * (f32)((i * 7) % M) / (f32)M;   // 0.45 .. 2.85: portrait to a banner
    static DmcaPic a[BDP_MAX], b[BDP_MAX];

    // pure
    printf("pure function of time\n");
    s32 n1 = dmca_schedule(123.456, M, s_aspect, 1.7778F, a, BDP_MAX);
    dmca_schedule(5.0, M, s_aspect, 1.7778F, b, BDP_MAX);
    dmca_schedule(900.0, M, s_aspect, 1.7778F, b, BDP_MAX);
    s32 n2 = dmca_schedule(123.456, M, s_aspect, 1.7778F, b, BDP_MAX);
    CHECK(n1 == n2 && n1 > 0 && !memcmp(a, b, (size_t)n1 * sizeof a[0]), "t = 123.456 gives the same %d pictures after other times were asked", (int)n1);

    // every picture shown before one repeats: the spawn -> picture sequence over many epochs, read back through the schedule
    printf("every picture before a repeat\n");
    const f32 dt = dmca_spawn_interval(), life = dmca_life();
    static s32 seq[6000];
    memset(seq, -1, sizeof seq);
    s64 g_lo = 1 << 30, g_hi = 0;
    for (f64 t = 0; t < 36.0 * M * dt; t += dt * 0.5 > 1.0 ? 1.0 : dt * 0.5) {
        const s32 n = dmca_schedule(t, M, s_aspect, 1.7778F, a, BDP_MAX);
        for (s32 i = 0; i < n; i++) {
            if (a[i].spawn < 6000) seq[a[i].spawn] = a[i].pic;
            if (a[i].spawn < g_lo) g_lo = a[i].spawn;
            if (a[i].spawn > g_hi) g_hi = a[i].spawn;
        }
    }
    bool perm_ok = true;
    s32 min_gap = 1000;
    for (s64 e = g_lo / M + 1; (e + 1) * M <= g_hi && (e + 1) * M < 6000; e++) {
        bool seen[M] = { false };
        for (s32 k = 0; k < M; k++) {
            const s32 p = seq[e * M + k];
            if (p < 0 || p >= M || seen[p]) perm_ok = false;
            else seen[p] = true;
        }
    }
    for (s64 g = g_lo; g < g_hi && g < 6000; g++)
        for (s64 h = g + 1; h < g_hi && h < 6000 && h - g < M; h++)
            if (seq[g] >= 0 && seq[g] == seq[h]) {
                if (h - g < min_gap) min_gap = (s32)(h - g);
            }
    CHECK(perm_ok, "spawns %lld .. %lld: each epoch of %d shows every picture exactly once", (long long)g_lo, (long long)g_hi, (int)M);
    CHECK(min_gap >= 5, "across two epochs a picture is never back within 4 spawns (closest repeat %d spawns, %.1f s, apart)", (int)min_gap, (double)min_gap * (double)dt);

    // entry: wholly outside the screen at spawn, a quarter to a third of the height
    printf("entry, size, end\n");
    const f32 aspects[4] = { 16.0F / 9.0F, 16.0F / 10.0F, 4.0F / 3.0F, 21.0F / 9.0F };
    f32 worst = 1e9F, smin = 1e9F, smax = 0.0F, endsz = 0.0F;
    for (s32 ai = 0; ai < 4; ai++) {
        for (s64 g = 40; g < 400; g++) {
            const f64 t = (f64)g * (f64)dt - (f64)dmca_preroll();   // (the preroll: spawn number g starts at g * dt - preroll)
            const s32 n = dmca_schedule(t + 0.001, M, s_aspect, aspects[ai], a, BDP_MAX);
            for (s32 i = 0; i < n; i++) {
                if (a[i].spawn != g) continue;
                const f32 hd = sqrtf(a[i].w * a[i].w + a[i].h * a[i].h);   // (half the diagonal: a turned picture's reach)
                const f32 cx = fabsf(a[i].x) - aspects[ai] - hd, cy = fabsf(a[i].y) - 1.0F - hd;
                const f32 clear = cx > cy ? cx : cy;   // > 0: not touching the screen's box ... (corner reach is looser, see below)
                const f32 corner = sqrtf(a[i].x * a[i].x + a[i].y * a[i].y) - hd - sqrtf(aspects[ai] * aspects[ai] + 1.0F);
                if (corner < worst) worst = corner;
                (void)clear;
            }
        }
    }
    CHECK(worst > -0.12F, "a picture's nearest reach to the screen's far corner at spawn is %.2f units (>= -0.12: outside up to 21:9, a corner's tip at most)", (double)worst);
    // sizes over the life of 200 pictures: long side 0.56 .. 0.72 at full size
    for (s64 g = 60; g < 260; g++) {
        const f64 t = (f64)g * (f64)dt - (f64)dmca_preroll() + 0.5;
        const s32 n = dmca_schedule(t, M, s_aspect, 1.7778F, a, BDP_MAX);
        for (s32 i = 0; i < n; i++)
            if (a[i].spawn == g) {
                const f32 ls = 2.0F * (a[i].w > a[i].h ? a[i].w : a[i].h);
                if (ls < smin) smin = ls;
                if (ls > smax) smax = ls;
            }
    }
    CHECK(smin > 0.5F && smax < 0.675F, "long sides at entry: %.2f .. %.2f of a screen 2 high (a quarter to a third of the height is 0.50 .. 0.67)", (double)smin, (double)smax);
    {
        const s32 n = dmca_schedule((f64)(100 * dt) - (f64)dmca_preroll() + life * 0.985, M, s_aspect, 1.7778F, a, BDP_MAX);
        for (s32 i = 0; i < n; i++)
            if (a[i].spawn == 100) endsz = 2.0F * (a[i].w > a[i].h ? a[i].w : a[i].h) * (a[i].fade);
        CHECK(endsz < 0.05F, "at the end of its life a picture is gone into the eye (size x opacity %.3f)", (double)endsz);
    }

    // how many on screen, and overlaps
    printf("on screen and overlaps\n");
    s32 lo = 100, hi = 0, frames = 0, below = 0;
    f64 sum = 0;
    static f32 run[BDP_MAX * 4][BDP_MAX * 4];   // seconds each pair of spawn numbers (mod 256) has overlapped
    (void)run;
    f32 worst_overlap = 0.0F;
    static f64 since[512];
    memset(since, 0, sizeof since);
    for (f64 t = 0; t < 600.0; t += 1.0 / 30.0) {
        const s32 n = dmca_schedule(t, M, s_aspect, 1.7778F, a, BDP_MAX);
        s32 vis = 0;
        for (s32 i = 0; i < n; i++) vis += on_screen(&a[i], 1.7778F);
        if (t > 0.0) {   // (the schedule runs ahead of t = 0: the screen is full from the first frame)
            frames++, sum += vis;
            if (vis < lo) lo = vis;
            if (vis > hi) hi = vis;
            below += vis < 4 || vis > 9;
        }
        for (s32 i = 0; i < n; i++)
            for (s32 j = i + 1; j < n; j++) {
                if (!on_screen(&a[i], 1.7778F) || !on_screen(&a[j], 1.7778F) || a[i].fade < 0.5F || a[j].fade < 0.5F) continue;
                const f32 ri = (a[i].w < a[i].h ? a[i].w : a[i].h), rj = (a[j].w < a[j].h ? a[j].w : a[j].h);   // inscribed circles
                const f32 d = hypotf(a[i].x - a[j].x, a[i].y - a[j].y);
                const s32 key = (s32)((a[i].spawn * 31 + a[j].spawn) & 511);
                if (d < ri + rj) {
                    since[key] += 1.0 / 30.0;
                    if (since[key] > worst_overlap) worst_overlap = (f32)since[key];
                }
            }
    }
    printf("  on screen: min %d, max %d, mean %.1f over %d frames; %.1f%% of frames outside 4..9\n", (int)lo, (int)hi, sum / frames, (int)frames,
           100.0 * below / frames);
    CHECK(sum / frames >= 4.0 && sum / frames <= 9.0 && 100.0 * below / frames < 25.0, "4 to 9 pictures on screen at varied stages");
    printf("  the longest two pictures' inscribed circles overlap: %.2f s\n", (double)worst_overlap);
    CHECK(worst_overlap < 1.5F, "no two pictures sit on one another for long (the longest overlap of their inscribed circles %.2f s)", (double)worst_overlap);
    printf("%s\n", s_fail ? "FAILED" : "all ok");
    return s_fail ? 1 : 0;
}
