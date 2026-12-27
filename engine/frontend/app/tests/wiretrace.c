// app_wiretrace: the wire close-up's traced lines (app/wiretrace.h) on a synthetic body: a sphere whose upper half has sixteen times
// the triangles of its lower half. The lines must come out near the asked count, spread by area (the two halves alike, not by their
// triangles), deterministic for one seed, and every line must be listed in the grid cell its middle is in. The walk (wiretrace_walk) on
// the same sphere (every corner its own copy, so the weld must join them): about the asked edges, none taken twice, on the sphere, and the
// taken edges forming no more strokes than the paths walked (a trail has at most two corners of odd degree).
#include "wiretrace.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails;
#define CHECK(c, ...)                                   \
    do {                                                \
        if (!(c)) {                                     \
            printf("FAIL %s:%d: ", __FILE__, __LINE__); \
            printf(__VA_ARGS__);                        \
            printf("\n");                               \
            fails++;                                    \
        }                                               \
    } while (0)

// A UV sphere of radius r: `nl` latitude bands above the equator split `fine` times finer than below.
static u32 sphere(f32 *t, u32 cap, f32 r, s32 nlon, s32 nlat, s32 fine)
{
    u32 n = 0;
    for (s32 half = 0; half < 2; half++) {
        const s32 lon = half ? nlon * fine : nlon, lat = half ? nlat * fine : nlat;
        for (s32 i = 0; i < lat; i++)
            for (s32 j = 0; j < lon; j++) {
                f32 th0 = (f32)i / (f32)lat * 1.5707963F, th1 = (f32)(i + 1) / (f32)lat * 1.5707963F;
                if (!half) th0 = -th0, th1 = -th1;
                const f32 ph0 = (f32)j / (f32)lon * 6.2831853F, ph1 = (f32)(j + 1) / (f32)lon * 6.2831853F;
                const f32 p[4][3] = { { r * cosf(th0) * cosf(ph0), r * sinf(th0), r * cosf(th0) * sinf(ph0) },
                                      { r * cosf(th0) * cosf(ph1), r * sinf(th0), r * cosf(th0) * sinf(ph1) },
                                      { r * cosf(th1) * cosf(ph1), r * sinf(th1), r * cosf(th1) * sinf(ph1) },
                                      { r * cosf(th1) * cosf(ph0), r * sinf(th1), r * cosf(th1) * sinf(ph0) } };
                const s32 q[2][3] = { { 0, 1, 2 }, { 0, 2, 3 } };
                for (s32 k = 0; k < 2 && n < cap; k++, n++)
                    for (s32 c = 0; c < 3; c++) memcpy(t + (size_t)n * 9u + (size_t)c * 3u, p[q[k][c]], sizeof(f32) * 3);
            }
    }
    return n;
}

int main(void)
{
    const u32 cap = 1u << 16;
    f32 *tri = malloc(sizeof(f32) * 9u * cap);
    f32 *tex = calloc(4u * 2048u * 64u, sizeof(f32)), *tex2 = calloc(4u * 2048u * 64u, sizeof(f32));
    if (!tri || !tex || !tex2) return 1;
    const u32 nt = sphere(tri, cap, 10.0F, 12, 6, 4);
    const WtrCfg c = { 240.0F, 1.35F, 0.85F, 0.15F, 0.30F, 0.5F, 0.6F, 0.12F, 0.05F, 1234u };
    WtrSet ws, ws2;
    const bool ok = wiretrace_build(tri, nt, NULL, NULL, 0, &c, tex, 16u, 2048u * 64u, &ws);
    CHECK(ok, "the set was not made (%u triangles)", (unsigned)nt);
    if (ok) {
        printf("%u triangles: %u lines, spacing %.3f, %u cells, %u texels\n", (unsigned)nt, (unsigned)ws.lines, (double)ws.spacing, (unsigned)ws.cells,
               (unsigned)ws.texels);
        CHECK(ws.lines > 200u && ws.lines < 280u, "%u lines for 240 asked", (unsigned)ws.lines);
        // by area: the upper half (16x the triangles) holds about half the lines' middles
        const s32 dm[3] = { (s32)ws.p[4], (s32)ws.p[5], (s32)ws.p[6] };
        const u32 ncell = (u32)(dm[0] * dm[1] * dm[2]);
        CHECK(ncell == ws.cells, "cells %u vs %u", (unsigned)ncell, (unsigned)ws.cells);
        u32 up = 0, down = 0, listed = 0, seen = 0;
        // every entry's line: find each distinct middle once (a line is listed in several cells)
        for (u32 ci = 0; ci < ncell; ci++) {
            const f32 *h = tex + 4u * (size_t)(16u + ci);
            const u32 st = (u32)h[0], n = (u32)h[1];
            const s32 cx = (s32)(ci % (u32)dm[0]), cy = (s32)(ci / (u32)dm[0] % (u32)dm[1]), cz = (s32)(ci / (u32)(dm[0] * dm[1]));
            for (u32 e = 0; e < n; e++) {
                const f32 *a = tex + 4u * (size_t)(st + 2u * e);
                const s32 mx = (s32)floorf((a[0] - ws.p[0]) / ws.p[3]), my = (s32)floorf((a[1] - ws.p[1]) / ws.p[3]), mz = (s32)floorf((a[2] - ws.p[2]) / ws.p[3]);
                seen++;
                if (mx == cx && my == cy && mz == cz) {   // (its own cell: counted once)
                    listed++;
                    if (a[1] > 0.0F) up++;
                    else down++;
                    const f32 *b = a + 4;
                    const f32 dl = sqrtf(b[0] * b[0] + b[1] * b[1] + b[2] * b[2]);
                    CHECK(fabsf(dl - 1.0F) < 1e-3F, "a direction of length %.4f", (double)dl);
                    const f32 rr = sqrtf(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
                    CHECK(rr > 9.5F && rr < 10.0F + 0.2F * ws.spacing, "a line's middle %.3f from the middle (radius 10)", (double)rr);
                }
            }
        }
        printf("lines in their own cells %u (entries %u): upper half %u, lower half %u\n", (unsigned)listed, (unsigned)seen, (unsigned)up, (unsigned)down);
        CHECK(listed == ws.lines, "%u lines listed in their own cell of %u", (unsigned)listed, (unsigned)ws.lines);
        const f32 ratio = (f32)up / (f32)(down ? down : 1u);
        CHECK(ratio > 0.75F && ratio < 1.33F, "the halves %u vs %u: the density follows the triangles, not the area", (unsigned)up, (unsigned)down);
        // the same seed: the same lines
        CHECK(wiretrace_build(tri, nt, NULL, NULL, 0, &c, tex2, 16u, 2048u * 64u, &ws2) && ws2.texels == ws.texels &&
                  memcmp(tex + 64, tex2 + 64, sizeof(f32) * 4u * ws.texels) == 0,
              "two builds with one seed differ");
    }
    CHECK(!wiretrace_build(tri, nt, NULL, NULL, 0, &c, tex, 0u, 100u, &ws), "a set that cannot fit was made");
    {   // the walk
        const WtrWalkCfg wc = { 3.0F, 0.2F, 0.5F, 0.0F, 0.0F, 0.05F, 0.5F, 0.35F, 0.05F, false, 2u, 99u };
        const bool wok = wiretrace_walk(tri, nt, &wc, tex, 16u, 2048u * 64u, &ws);
        CHECK(wok, "the walk was not made");
        if (wok) {
            printf("walk: %u of %u edges (%u corners) in %u path(s), mean edge %.3f, %u cells, %u texels, at most %u a cell\n", (unsigned)ws.lines,
                   (unsigned)ws.edges, (unsigned)ws.verts, (unsigned)ws.paths, (double)ws.spacing, (unsigned)ws.cells, (unsigned)ws.texels,
                   (unsigned)ws.most);
            CHECK(ws.paths == 3u, "%u paths for 3 seeds", (unsigned)ws.paths);
            CHECK(ws.lines > ws.edges / 10u && ws.lines <= ws.edges / 5u + 1u, "%u edges walked of %u (a fifth asked)", (unsigned)ws.lines, (unsigned)ws.edges);
            const s32 dm[3] = { (s32)ws.p[4], (s32)ws.p[5], (s32)ws.p[6] };
            const u32 ncell = (u32)(dm[0] * dm[1] * dm[2]);
            f32 (*ep)[2][3] = malloc(sizeof(f32[2][3]) * ws.lines);
            u32 ns = 0;
            for (u32 ci = 0; ci < ncell && ep; ci++) {
                const f32 *h = tex + 4u * (size_t)(16u + ci);
                const u32 st = (u32)h[0], n = (u32)h[1];
                const s32 cx = (s32)(ci % (u32)dm[0]), cy = (s32)(ci / (u32)dm[0] % (u32)dm[1]), cz = (s32)(ci / (u32)(dm[0] * dm[1]));
                for (u32 e = 0; e < n; e++) {
                    const f32 *a = tex + 4u * (size_t)(st + 2u * e), *b = a + 4;
                    if ((s32)floorf((a[0] - ws.p[0]) / ws.p[3]) != cx || (s32)floorf((a[1] - ws.p[1]) / ws.p[3]) != cy ||
                        (s32)floorf((a[2] - ws.p[2]) / ws.p[3]) != cz || ns >= ws.lines)
                        continue;
                    for (s32 k = 0; k < 3; k++) ep[ns][0][k] = a[k] - b[k] * a[3], ep[ns][1][k] = a[k] + b[k] * a[3];
                    for (s32 q = 0; q < 2; q++) {
                        const f32 rr = sqrtf(ep[ns][q][0] * ep[ns][q][0] + ep[ns][q][1] * ep[ns][q][1] + ep[ns][q][2] * ep[ns][q][2]);
                        CHECK(fabsf(rr - 10.0F) < 1e-3F, "a walked corner %.4f from the middle (radius 10)", (double)rr);
                    }
                    ns++;
                }
            }
            CHECK(ns == ws.lines, "%u walked edges found in their own cells of %u", (unsigned)ns, (unsigned)ws.lines);
            u32 dup = 0, odd = 0;
#define SAMEP(p, q) (fabsf((p)[0] - (q)[0]) + fabsf((p)[1] - (q)[1]) + fabsf((p)[2] - (q)[2]) < 1e-3F)
            for (u32 i = 0; i < ns; i++)
                for (u32 j = i + 1u; j < ns; j++)
                    dup += (SAMEP(ep[i][0], ep[j][0]) && SAMEP(ep[i][1], ep[j][1])) || (SAMEP(ep[i][0], ep[j][1]) && SAMEP(ep[i][1], ep[j][0]));
            for (u32 i = 0; i < ns; i++)   // (each distinct corner's degree: counted at its first appearance)
                for (s32 q = 0; q < 2; q++) {
                    bool first = true;
                    u32 deg = 0;
                    for (u32 j = 0; j < ns; j++)
                        for (s32 r = 0; r < 2; r++)
                            if (SAMEP(ep[i][q], ep[j][r])) {
                                if (j < i || (j == i && r < q)) first = false;
                                deg++;
                            }
                    if (first) odd += deg & 1u;
                }
#undef SAMEP
            CHECK(dup == 0u, "%u edges walked twice", (unsigned)dup);
            CHECK(odd <= 2u * ws.paths, "%u corners of odd degree for %u paths: the strokes are broken", (unsigned)odd, (unsigned)ws.paths);
            printf("walk: %u corners of odd degree\n", (unsigned)odd);
            free(ep);
            WtrSet w2;
            CHECK(wiretrace_walk(tri, nt, &wc, tex2, 16u, 2048u * 64u, &w2) && w2.texels == ws.texels &&
                      memcmp(tex + 64, tex2 + 64, sizeof(f32) * 4u * ws.texels) == 0,
                  "two walks with one seed differ");
        }
    }

    free(tri), free(tex), free(tex2);
    if (fails) printf("%d failure(s)\n", fails);
    else printf("app_wiretrace: ok\n");
    return fails ? 1 : 0;
}
