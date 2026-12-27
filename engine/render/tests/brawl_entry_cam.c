// render_brawl_entry_cam — Brawl's match-start camera (engine/render/brawl_camera.h brawl_entry_cam) against three recordings of the
// game's (Dolphin probe, BRAWL_PROBE_CAM, 2026-12-03; claim brawl.entry.camera): Final Destination with two players (Mario at x +60,
// Fox at -60) and three (Mario +60, Fox -20, Kirby -60), Battlefield with four (Mario on the top platform, Fox and Kirby on the side
// ones, Pikachu below). The game's random draws picked, in those runs: two players, no jump to the overview; three, the visit list
// P1, P3, P3 and no jump; four, the list P1, P1, P3, P4 (or P1, P1, P4, P4) and a jump to the overview at the third shot. Our draws
// come from a seed: the test finds a seed that makes the same picks (each is common) and checks the pose on the recorded ticks (the
// camera's moves, holds and handovers), to 0.25 units summed over the three. No game data. Exit 1 on the first failure.
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "brawl_camera.h"

static int s_fail;

typedef struct Rec { s32 tick; f32 at_x, at_y, eye_z; } Rec;

// the game's interest x, y and eye z on these ticks (the sidecar's gfCamera +0x60 / +0x6C)
static const Rec kFd2[] = {
    { 0, 60.0F, 10.64F, 140.0F },   { 66, 60.0F, 10.64F, 140.0F },  { 67, 1.44F, 10.64F, 140.0F },  { 68, -34.08F, 10.64F, 140.0F },
    { 69, -52.32F, 10.64F, 140.0F }, { 71, -60.0F, 10.64F, 140.0F }, { 146, -60.0F, 10.64F, 140.0F }, { 147, -59.8F, 10.64F, 140.1F },
    { 160, -33.0F, 10.70F, 156.6F }, { 176, 0.0F, 10.78F, 177.0F },  { 205, 0.0F, 10.78F, 177.0F },
};
static const Rec kFd3[] = {
    { 0, 60.0F, 10.64F, 140.0F },    { 58, 60.0F, 10.64F, 140.0F },   { 59, 1.44F, 10.64F, 140.0F },  { 60, -34.08F, 10.64F, 140.0F },
    { 63, -60.0F, 10.64F, 140.0F },  { 138, -60.0F, 10.64F, 140.0F }, { 139, -59.8F, 10.64F, 140.1F }, { 152, -33.0F, 10.60F, 155.0F },
    { 168, 0.0F, 10.45F, 173.4F },   { 205, 0.0F, 10.45F, 173.4F },
};
static const Rec kBf4[] = {
    { 0, 0.0F, 57.37F, 140.0F }, { 88, 0.0F, 57.37F, 140.0F }, { 100, 0.0F, 48.7F, 162.4F }, { 118, 0.0F, 32.64F, 203.76F }, { 205, 0.0F, 32.64F, 203.76F },
};

static BrawlEntryCam setup(s32 n, const f32 (*pos)[2], f32 ov_at_y, f32 ov_eye_y, f32 ov_eye_z)
{
    BrawlEntryCam c;
    memset(&c, 0, sizeof c);
    c.n = n;
    for (s32 i = 0; i < n; i++) c.point[i][0] = pos[i][0], c.point[i][1] = pos[i][1];
    c.overview = (BrawlCamPose){ { 0.0F, ov_eye_y, ov_eye_z }, { 0.0F, ov_at_y, 0.0F }, 30.0F };
    c.fovy_deg = 30.0F;
    return c;
}

static bool matches(BrawlEntryCam *c, const Rec *r, s32 nr, f32 tol, bool report)
{
    bool ok = true;
    for (s32 i = 0; i < nr; i++) {
        BrawlCamPose p = brawl_entry_cam(c, r[i].tick);
        f32 e = fabsf(p.at.x - r[i].at_x) + fabsf(p.at.y - r[i].at_y) + fabsf(p.eye.z - r[i].eye_z);
        if (e > tol) {
            ok = false;
            if (report) printf("FAIL tick %d: at %.3f %.3f eye z %.3f, the game's %.3f %.3f %.3f\n", r[i].tick, p.at.x, p.at.y, p.eye.z, r[i].at_x, r[i].at_y, r[i].eye_z);
        }
    }
    return ok;
}

static void check(const char *name, BrawlEntryCam c, const Rec *r, s32 nr)
{
    // a seed whose draws make the recording's picks: the first that matches every recorded tick
    for (u32 seed = 1; seed < 4000; seed++) {
        c.seed = seed;
        if (matches(&c, r, nr, 0.25F, false)) {
            printf("%s: seed %u reproduces the recording\n", name, seed);
            return;
        }
    }
    printf("FAIL %s: no seed reproduces the recording; with seed 1:\n", name);
    c.seed = 1;
    matches(&c, r, nr, 0.25F, true);
    s_fail = 1;
}

int main(void)
{
    // (the overview: the recordings' camera at 205, the VS camera's start target, given as ours would)
    static const f32 fd2[][2] = { { 60.0F, 0.64F }, { -60.0F, 0.64F } };
    check("fd 2 players", setup(2, fd2, 10.7774F, 22.9726F, 176.9777F), kFd2, (s32)(sizeof kFd2 / sizeof *kFd2));
    static const f32 fd3[][2] = { { 60.0F, 0.64F }, { -20.0F, 0.64F }, { -60.0F, 0.64F } };
    check("fd 3 players", setup(3, fd3, 10.4529F, 22.3668F, 173.4323F), kFd3, (s32)(sizeof kFd3 / sizeof *kFd3));
    static const f32 bf4[][2] = { { 0.0F, 47.37F }, { -40.0F, 24.4F }, { 40.0F, 24.4F }, { 0.0F, 0.2F } };
    check("battlefield 4 players", setup(4, bf4, 32.6413F, 49.6929F, 203.7573F), kBf4, (s32)(sizeof kBf4 / sizeof *kBf4));
    // a single player: one shot, the overview after its long hold, nothing past tick 209
    static const f32 one[][2] = { { 10.0F, 0.0F } };
    BrawlEntryCam c1 = setup(1, one, 10.0F, 20.0F, 150.0F);
    c1.seed = 7;
    BrawlCamPose p0 = brawl_entry_cam(&c1, 0), p1 = brawl_entry_cam(&c1, 205);
    if (fabsf(p0.at.x - 10.0F) > 1e-4F || fabsf(p1.at.x) > 1e-3F) printf("FAIL one player: %.3f -> %.3f\n", p0.at.x, p1.at.x), s_fail = 1;
    if (!s_fail) printf("render_brawl_entry_cam: ok\n");
    return s_fail;
}
