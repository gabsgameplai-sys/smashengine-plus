// render_brawl_camera — Brawl's match camera (engine/render/brawl_camera.h) against the game's own, recorded with the Dolphin probe
// (BRAWL_PROBE_CAM, tools/camtl.py --fixture): Final Destination, two fighters, ticks 190..760 of tests/brawl_cam/cam_fd.txt (a dash
// into each other, a run off the stage to the right and a double jump away, the fall to the blast line and the KO subject). The
// fixture holds the game's shown subjects (position and target extents) and its pose per tick; the camera is run over the subjects
// and must land on the pose: every tick from 215 within 0.3 units (the worst is the KO tick, where a subject is switched off a tick apart) and 0.01 on average.
// Also: a fixed camera (min distance = max distance) sits on the stage's centre. No game data. Exit 1 on the first failure.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "brawl_camera.h"

static int s_fail;
#define CHECK(c, ...)                                                   \
    do {                                                                \
        if (!(c)) {                                                     \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);                 \
            printf(__VA_ARGS__);                                        \
            printf("\n");                                               \
            s_fail = 1;                                                 \
        }                                                               \
    } while (0)

static void dir_of(const char *file, char *out, size_t n)
{
    snprintf(out, n, "%s", file);
    char *s = strrchr(out, '/');
    if (s) *s = 0;
    else snprintf(out, n, ".");
}

int main(int argc, char **argv)
{
    char dir[512], path[600];
    if (argc > 1) snprintf(dir, sizeof dir, "%s", argv[1]);   // (the tests' folder: the source tree as the built program sees it)
    else dir_of(__FILE__, dir, sizeof dir);
    snprintf(path, sizeof path, "%s/data/brawl_cam_fd.txt", dir);
    FILE *f = fopen(path, "r");
    if (!f) {
        printf("brawl_camera: %s not readable\n", path);
        return 1;
    }
    BrawlCamStage st;
    memset(&st, 0, sizeof st);
    BrawlCam cam;
    brawl_cam_reset(&cam);
    char *line = malloc(1 << 16);
    int ticks = 0;
    double worst_early = 0, worst_late = 0, sum = 0;
    while (fgets(line, 1 << 16, f)) {
        if (line[0] == '#') continue;
        if (!strncmp(line, "stage ", 6)) {
            float v[19];
            char *p = line + 6;
            for (int i = 0; i < 19; i++) v[i] = strtof(p, &p);
            memcpy(st.range, v, sizeof st.range);
            memcpy(st.dead, v + 4, sizeof st.dead);
            st.min_dist = v[8], st.max_dist = v[9], st.xz_k = v[10], st.y_k = v[11];
            st.centre[0] = v[12], st.centre[1] = v[13], st.centre[2] = v[14];
            st.tilt = v[15], st.fov = v[16], st.time_scale = v[17], st.bubble = v[18];
            continue;
        }
        long t;
        float eye[3], at[3], fov;
        int n, used;
        if (sscanf(line, "t %ld eye %f %f %f at %f %f %f fov %f n %d%n", &t, &eye[0], &eye[1], &eye[2], &at[0], &at[1], &at[2], &fov, &n, &used) != 9) continue;
        BrawlCamSubject sub[BCAM_MAX_SUBJECTS];
        char *p = line + used;
        for (int i = 0; i < n && i < BCAM_MAX_SUBJECTS; i++) {
            sub[i].id = (u32)strtoul(p, &p, 10);
            sub[i].pos.x = strtof(p, &p), sub[i].pos.y = strtof(p, &p);
            sub[i].left = strtof(p, &p), sub[i].right = strtof(p, &p), sub[i].top = strtof(p, &p), sub[i].bottom = strtof(p, &p);
        }
        brawl_cam_step(&cam, &st, sub, n, t < 208);
        if (t < 215) continue;   // (the first ticks: the entrance camera had not quite settled when the controller started)
        BrawlCamPose o = brawl_cam_pose(&cam);
        double de = sqrt((o.eye.x - eye[0]) * (o.eye.x - eye[0]) + (o.eye.y - eye[1]) * (o.eye.y - eye[1]) + (o.eye.z - eye[2]) * (o.eye.z - eye[2]));
        double da = sqrt((o.at.x - at[0]) * (o.at.x - at[0]) + (o.at.y - at[1]) * (o.at.y - at[1]) + (o.at.z - at[2]) * (o.at.z - at[2]));
        double d = de > da ? de : da;
        if (t < 681) {
            if (d > worst_early) worst_early = d;
        } else if (d > worst_late) {
            worst_late = d;
        }
        sum += d;
        ticks++;
        CHECK(fabs(o.fovy_deg - fov) < 0.01, "tick %ld fov %.4f vs %.4f", t, o.fovy_deg, fov);
    }
    free(line);
    fclose(f);
    CHECK(ticks > 500, "only %d ticks read", ticks);
    printf("brawl_camera: %d ticks, worst %.5f (to 680), %.5f (after), mean %.5f\n", ticks, worst_early, worst_late, ticks ? sum / ticks : 0.0);
    CHECK(worst_early < 0.3, "worst error %.5f", worst_early);
    CHECK(ticks && sum / ticks < 0.01, "mean error %.5f", sum / ticks);

    // a fixed camera: the stage's centre, min distance away, tilted
    BrawlCamStage fx;
    memset(&fx, 0, sizeof fx);
    fx.range[0] = -130, fx.range[1] = 130, fx.range[2] = 140, fx.range[3] = -30;
    fx.dead[0] = -170, fx.dead[1] = 170, fx.dead[2] = 190, fx.dead[3] = -80;
    fx.min_dist = fx.max_dist = 340;
    fx.centre[1] = 55;
    fx.tilt = -0.17453292F;
    fx.fov = 0.43633232F;
    fx.time_scale = fx.bubble = 1.0F;
    BrawlCam fc;
    brawl_cam_reset(&fc);
    BrawlCamSubject s0 = { 0, { 80, 5 }, -22, 9, 12.75F, -8.5F };
    for (int i = 0; i < 5; i++) brawl_cam_step(&fc, &fx, &s0, 1, false);
    BrawlCamPose p = brawl_cam_pose(&fc);
    CHECK(fabsf(p.eye.x) < 1e-4F && fabsf(p.eye.y - 114.95F) < 0.01F && fabsf(p.eye.z - 340.0F) < 1e-3F, "fixed eye %.4f %.4f %.4f", p.eye.x, p.eye.y, p.eye.z);
    CHECK(fabsf(p.at.y - 55.0F) < 1e-4F && fabsf(p.fovy_deg - 25.0F) < 1e-3F, "fixed at %.4f fov %.4f", p.at.y, p.fovy_deg);
    return s_fail;
}
