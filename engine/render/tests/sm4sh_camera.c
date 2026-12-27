// render_sm4sh_camera — Smash 4's match camera (Brawl's controller, engine/render/brawl_camera.h, with Smash 4's stage block as
// engine/frontend/sm4cam.c fills it) against the game's own, recorded with the Cemu probe's camera block (cam=1) in eight
// scenarios on Final Destination, Battlefield, Kongo Jungle 64 and Jungle Hijinxs (data/sm4sh_cam.txt: two fighters still, then
// walking; running about; four players; KOs off the bottom, the top and the side and the revivals; platforms; a stage with a short
// distance range). The fixture holds the game's pose per tick and the subjects sm4cam.c's rules give from the game's trace of
// those ticks; the camera is run over them from the recording's first pose and must stay near the game's: the eye's distance
// within 0.5 % on average, the interest within 3 units and the eye within 2.5 units across (x) on average (measured 2026-12-22,
// SM4-CAM: 0.03 % / 1.06 / 0.49 over the eight; the worst runs the revivals' glide, 1.9 / 1.6, and Battlefield's rest 190 units
// out, 2.2: research/sm4sh/divergences.toml sm4sh.camera.revival, sm4sh.camera.offset-y); the field of view the stage's.
// Rule-level, not bit-exact. $SM4CAM_TEST_DEBUG prints every tenth tick. No game data. Exit 1 on a failure.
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

typedef struct Acc { char name[32]; int n; double dist_rel, at, eye_x, worst_rel; } Acc;
static int s_runs;
static double s_dist, s_at, s_ex;

static void report(const Acc *a)
{
    if (!a->n) return;
    double dr = a->dist_rel / a->n, at = a->at / a->n, ex = a->eye_x / a->n;
    s_runs++, s_dist += dr, s_at += at, s_ex += ex;
    printf("sm4sh_camera: %s: %d ticks, eye distance %.2f %% off on average (worst %.1f %%), interest %.2f, eye x %.2f units\n", a->name, a->n,
           100.0 * dr, 100.0 * a->worst_rel, at, ex);
    CHECK(a->n > 500, "%s: only %d ticks", a->name, a->n);
    CHECK(dr < 0.005, "%s: eye distance %.4f off on average", a->name, dr);
    CHECK(at < 3.0, "%s: interest %.3f off on average", a->name, at);
    CHECK(ex < 2.5, "%s: eye x %.3f off on average", a->name, ex);
}

int main(int argc, char **argv)
{
    char dir[512], path[600];
    if (argc > 1) snprintf(dir, sizeof dir, "%s", argv[1]);   // (the tests' folder: the source tree as the built program sees it)
    else dir_of(__FILE__, dir, sizeof dir);
    snprintf(path, sizeof path, "%s/data/sm4sh_cam.txt", dir);
    FILE *f = fopen(path, "r");
    if (!f) {
        printf("sm4sh_camera: %s not readable\n", path);
        return 1;
    }
    BrawlCamStage st;
    memset(&st, 0, sizeof st);
    BrawlCam cam;
    brawl_cam_reset(&cam);
    char *line = malloc(1 << 16);
    Acc acc;
    memset(&acc, 0, sizeof acc);
    bool started = false;
    while (fgets(line, 1 << 16, f)) {
        if (line[0] == '#') continue;
        if (!strncmp(line, "run ", 4)) {
            report(&acc);
            memset(&acc, 0, sizeof acc);
            sscanf(line + 4, "%31s", acc.name);
            brawl_cam_reset(&cam);
            started = false;
            continue;
        }
        if (!strncmp(line, "stage ", 6)) {
            float v[18] = { 0 };
            char *p = line + 6;
            for (int i = 0; i < 18; i++) v[i] = strtof(p, &p);
            memset(&st, 0, sizeof st);
            memcpy(st.range, v, sizeof st.range);
            memcpy(st.dead, v + 4, sizeof st.dead);
            st.min_dist = v[8], st.max_dist = v[9], st.xz_k = v[10], st.y_k = v[11];
            st.tilt = 0.017453292F * v[12], st.fov = 0.017453292F * v[13];
            st.time_scale = st.bubble = 1.0F;
            // Smash 4's variants (sm4cam.c sm4_cam_stage)
            st.aspect = 16.0F / 9.0F, st.range_fx = st.range_fy = 1.0F, st.eye_xy_full = false, st.zoom_still = 0.0F;
            memcpy(st.off_y, v + 14, sizeof st.off_y), st.off_k = BCAM_SM4_OFFSET_K;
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
        if (!started) {   // (from the recording's first pose: its first step snaps the subjects' extents, then the pose is the game's)
            brawl_cam_step(&cam, &st, sub, n, true);
            for (int i = 0; i < 3; i++) cam.eye[i] = eye[i], cam.at[i] = at[i];
            started = true;
            continue;
        }
        brawl_cam_step(&cam, &st, sub, n, false);
        BrawlCamPose o = brawl_cam_pose(&cam);
        double dg = sqrt((eye[0] - at[0]) * (eye[0] - at[0]) + (eye[1] - at[1]) * (eye[1] - at[1]) + (eye[2] - at[2]) * (eye[2] - at[2]));
        double d_o = sqrt((o.eye.x - o.at.x) * (o.eye.x - o.at.x) + (o.eye.y - o.at.y) * (o.eye.y - o.at.y) + (o.eye.z - o.at.z) * (o.eye.z - o.at.z));
        double rel = fabs(d_o - dg) / dg;
        acc.dist_rel += rel;
        if (rel > acc.worst_rel) acc.worst_rel = rel;
        acc.at += sqrt((o.at.x - at[0]) * (o.at.x - at[0]) + (o.at.y - at[1]) * (o.at.y - at[1]));
        acc.eye_x += fabs(o.eye.x - eye[0]);
        if (getenv("SM4CAM_TEST_DEBUG") && t % 10 == 0) printf("%ld at %.2f %.2f / %.2f %.2f eye.x %.2f / %.2f d %.1f / %.1f\n", t, o.at.x, o.at.y, at[0], at[1], o.eye.x, eye[0], d_o, dg);
        acc.n++;
        CHECK(fabs(o.fovy_deg - fov) < 0.01, "%s tick %ld fov %.4f vs %.4f", acc.name, t, o.fovy_deg, fov);
    }
    report(&acc);
    if (s_runs) printf("sm4sh_camera: %d runs: eye distance %.2f %% off, interest %.2f, eye x %.2f units (the runs' mean)\n", s_runs, 100.0 * s_dist / s_runs, s_at / s_runs, s_ex / s_runs);
    CHECK(s_runs >= 8, "only %d runs", s_runs);
    free(line);
    fclose(f);
    return s_fail;
}
