// Weapon-trail strip geometry (brawl_trail.c): subdivision bands, arc midpoint, strip size and uv ranges.
#include <math.h>
#include <stdio.h>

#include "brawl_trail.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

// A blade (hilt at the pivot, tip 10 away) swung through `a` radians about the origin in the xy plane, one sample per `step`.
static BrawlTrailPt blade(f32 ang)
{
    BrawlTrailPt p = { { { 2 * cosf(ang), 2 * sinf(ang), 0 }, { 10 * cosf(ang), 10 * sinf(ang), 0 } } };
    return p;
}

int main(void)
{
    CHECK(brawl_trail_subdiv(0.0F) == 0);
    CHECK(brawl_trail_subdiv(0.05F) == 1);
    CHECK(brawl_trail_subdiv(0.1F) == 3);
    CHECK(brawl_trail_subdiv(0.3F) == 7);
    CHECK(brawl_trail_subdiv(1.0F) == 15);
    // the arc midpoint of a swing lies on the circle the tip travels (radius 10), not on the chord
    BrawlTrailPt a = blade(0.0F), b = blade(0.8F);
    f32 ang = brawl_trail_angle(&a, &b);
    CHECK(fabsf(ang - 0.8F) < 1e-4F);
    BrawlTrailPt m = brawl_trail_mid(&a, &b, ang);
    CHECK(fabsf(hypotf(m.p[1][0], m.p[1][1]) - 10.0F) < 0.02F);
    CHECK(fabsf(hypotf(m.p[0][0], m.p[0][1]) - 2.0F) < 0.02F);
    // a strip through 4 samples 0.05 rad apart (1 subdivision each): 3 segments, 4 + 3 stations -> 6 quads
    BrawlTrailPt pts[4];
    for (int i = 0; i < 4; i++) pts[i] = blade(0.2F - 0.06F * (f32)i);
    VfxVert v[600];
    u32 n = brawl_trail_tris(pts, 4, 1.0F, v, 600);
    CHECK(n == 6 * 6);
    CHECK(v[0].uv[0] == 1.0F && v[0].uv[1] == 1.0F && v[1].uv[1] == 0.0F);
    CHECK(fabsf(v[n - 4].uv[0]) < 1e-6F);   // the oldest edge u = 0
    CHECK(v[0].prim[0] == 255 && v[0].env[0] == 0);
    n = brawl_trail_tris(pts, 4, 0.5F, v, 600);
    CHECK(v[0].prim[3] == 127);
    CHECK(brawl_trail_tris(pts, 1, 1.0F, v, 600) == 0);
    printf(fails ? "brawl_trail: %d failures\n" : "brawl_trail: ok\n", fails);
    return fails != 0;
}
